#include "watcher.h"
#include "files.h"    // files_path_gone : supprime ou seulement injoignable ?
#include <stdio.h>    // snprintf
#include <string.h>   // strcmp / memcpy

// Un dossier surveille : son handle, son evenement d'I/O et son tampon de changements
// (le tampon doit survivre a la lecture overlapped, donc un par entree).
typedef struct WatchEntry {
    char       dir[1024];
    HANDLE     handle;     // handle du dossier (INVALID si non ouvert)
    HANDLE     io;         // evenement (manual-reset) de l'overlapped
    OVERLAPPED ov;
    int        armed;      // une lecture est-elle en cours ?
    DWORD      buf[1024];  // 4 Ko, aligne DWORD (exige par ReadDirectoryChangesW)
} WatchEntry;

static HANDLE           g_thread;
static HANDLE           g_wake;        // auto-reset : "l'ensemble a change / il faut s'arreter"
static volatile LONG    g_stop;
static CRITICAL_SECTION g_lock;        // protege g_want* et g_changed*
static HWND             g_hwnd;
static UINT             g_msg;

static char g_want[WATCH_MAX][1024];   // ensemble voulu (ecrit par l'UI)
static int  g_want_n;
static char g_changed[WATCH_MAX][1024];// dossiers ayant change (lus par l'UI)
static int  g_changed_n;
static char g_gone[WATCH_MAX][1024];   // dossiers DISPARUS (lus par l'UI)
static int  g_gone_n;
// Deja signales comme disparus. Le tableau des entrees ne peut pas porter ce drapeau : une
// entree dont la poignee est morte est JETEE puis rouverte a chaque tour, elle repartirait
// donc vierge et republierait a chaque retentative. L'oubli se fait sur changement de
// l'ensemble voulu -- quitter le dossier puis y revenir redemande legitimement un verdict.
static char g_gone_sent[WATCH_MAX][1024];
static int  g_gone_sent_n;

#define WATCH_FLAGS (FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |   \
                     FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_LAST_WRITE |      \
                     FILE_NOTIFY_CHANGE_ATTRIBUTES)

static void entry_open(WatchEntry *e, const char *dir) {
    memset(e, 0, sizeof(*e));
    snprintf(e->dir, sizeof(e->dir), "%s", dir);
    e->io = CreateEventW(NULL, TRUE, FALSE, NULL);   // manual-reset
    e->handle = INVALID_HANDLE_VALUE;
    wchar_t wdir[1024];
    if (MultiByteToWideChar(CP_UTF8, 0, e->dir, -1, wdir, 1024) > 0)
        e->handle = CreateFileW(wdir, FILE_LIST_DIRECTORY,
                                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                NULL, OPEN_EXISTING,
                                FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, NULL);
}

static void entry_close(WatchEntry *e) {
    if (e->handle != INVALID_HANDLE_VALUE) {
        if (e->armed) { CancelIoEx(e->handle, &e->ov); WaitForSingleObject(e->io, INFINITE); }
        CloseHandle(e->handle);
        e->handle = INVALID_HANDLE_VALUE;
    }
    if (e->io) { CloseHandle(e->io); e->io = NULL; }
    e->armed = 0;
}

// Signale une disparition a l'UI, une seule fois par dossier.
static void gone_report(const char *dir) {
    EnterCriticalSection(&g_lock);
    int dup = 0;
    for (int i = 0; i < g_gone_sent_n; i++) if (strcmp(g_gone_sent[i], dir) == 0) { dup = 1; break; }
    if (!dup) {
        if (g_gone_sent_n < WATCH_MAX) snprintf(g_gone_sent[g_gone_sent_n++], 1024, "%s", dir);
        if (g_gone_n      < WATCH_MAX) snprintf(g_gone[g_gone_n++],           1024, "%s", dir);
    }
    LeaveCriticalSection(&g_lock);
    if (!dup) PostMessageW(g_hwnd, g_msg, 0, 0);
}

static DWORD WINAPI watcher_proc(LPVOID arg) {
    (void)arg;
    WatchEntry ent[WATCH_MAX];
    int        nent = 0;
    DWORD      retry = 1000;   // delai avant la prochaine tentative sur un dossier non arme

    for (;;) {
        if (g_stop) break;

        // 1) Synchroniser les entrees ouvertes avec l'ensemble voulu.
        char want[WATCH_MAX][1024]; int wn;
        EnterCriticalSection(&g_lock);
        wn = g_want_n;
        memcpy(want, g_want, sizeof(want));
        LeaveCriticalSection(&g_lock);

        for (int i = 0; i < nent; ) {              // fermer ce qui n'est plus voulu
            int keep = 0;
            for (int j = 0; j < wn; j++) if (strcmp(ent[i].dir, want[j]) == 0) { keep = 1; break; }
            // Une entree dont la poignee est morte (ouverture ratee, ou lecture refusee a
            // l'etape 2 : dossier supprime/demonte, reseau coupe) DOIT etre jetee ici. Sinon
            // elle reste dans ent[] et, comme le test de presence ci-dessous ne compare que
            // les CHEMINS, elle passe pour "deja surveillee" : plus jamais rouverte, alors
            // que l'etape 2 la saute faute de poignee valide. Resultat : ce dossier cesse
            // definitivement de se rafraichir tout seul. entry_close libere aussi son
            // evenement, qui fuyait au passage.
            if (!keep || ent[i].handle == INVALID_HANDLE_VALUE) {
                entry_close(&ent[i]); ent[i] = ent[nent - 1]; nent--;
            }
            else i++;
        }
        for (int j = 0; j < wn; j++) {             // ouvrir ce qui manque
            int present = 0;
            for (int i = 0; i < nent; i++) if (strcmp(ent[i].dir, want[j]) == 0) { present = 1; break; }
            if (!present && nent < WATCH_MAX) {
                WatchEntry *e = &ent[nent++];
                entry_open(e, want[j]);
                // Ouverture ratee : SUPPRESSION ou simple indisponibilite ? Le recul
                // exponentiel plus bas est fait pour la seconde (carte retiree, partage qui
                // tousse) et reste inchange -- elle se resout souvent d'elle-meme. La premiere,
                // elle, ne se resoudra jamais : sans ce signal, le panneau resterait
                // indefiniment dans un dossier qui n'existe plus, en le montrant vide.
                // Le cout (quelques GetFileAttributes) ne se paie que sur un echec, sur un
                // thread qui vient deja de bloquer sur CreateFileW.
                if (e->handle == INVALID_HANDLE_VALUE && files_path_gone(e->dir))
                    gone_report(e->dir);
            }
        }

        // 2) Armer une lecture sur chaque entree ouverte non encore armee.
        for (int i = 0; i < nent; i++) {
            if (ent[i].handle != INVALID_HANDLE_VALUE && !ent[i].armed) {
                memset(&ent[i].ov, 0, sizeof(ent[i].ov));
                ent[i].ov.hEvent = ent[i].io;
                ResetEvent(ent[i].io);
                if (ReadDirectoryChangesW(ent[i].handle, ent[i].buf, sizeof(ent[i].buf),
                                          FALSE, WATCH_FLAGS, NULL, &ent[i].ov, NULL))
                    ent[i].armed = 1;
                else { CloseHandle(ent[i].handle); ent[i].handle = INVALID_HANDLE_VALUE; }
            }
        }

        // 3) Attendre : un changement sur une entree OU le reveil (resync / arret).
        HANDLE waits[WATCH_MAX + 1];
        int    map[WATCH_MAX];
        int    k = 0;
        for (int i = 0; i < nent; i++)
            if (ent[i].armed) { waits[k] = ent[i].io; map[k] = i; k++; }
        waits[k] = g_wake;

        // Si un dossier voulu n'est pas arme, c'est que son ouverture vient d'echouer (support
        // amovible retire, partage reseau qui repond mal, dossier momentanement verrouille).
        // Une attente infinie le condamnerait jusqu'au prochain reveil ; on repasse donc dans
        // une seconde pour retenter. Cas normal (tout est arme) : attente infinie, 0% de CPU.
        //
        // La comparaison porte sur k < wn, et non sur k == 0 : avec plusieurs dossiers
        // surveilles, il suffisait qu'UN SEUL soit vivant pour que l'attente redevienne
        // infinie et que les morts ne soient plus jamais retentes. C'est exactement le cas de
        // la carte SD retiree puis remise pendant qu'un autre onglet regarde le disque
        // systeme : cet onglet-la cessait de se rafraichir tout seul pour le reste de la
        // session, alors que le mecanisme de reprise existait juste a cote.
        //
        // Le delai s'allonge tant que ca echoue (1 s, 2, 4... plafonne a 30 s). Sans ce recul,
        // un partage reseau tombe couterait une tentative d'ouverture PAR SECONDE, et chacune
        // peut bloquer ce thread une vingtaine de secondes le temps d'expirer : les dossiers
        // SAINS cesseraient d'etre surveilles pendant que le thread s'acharne sur le mort. Une
        // carte SD, elle, repond tout de suite -- le recul ne se paie que la ou il est merite.
        DWORD tmo;
        if (k < wn) { tmo = retry; if (retry < 30000) retry *= 2; }
        else        { tmo = INFINITE; retry = 1000; }
        DWORD r = WaitForMultipleObjects((DWORD)(k + 1), waits, FALSE, tmo);
        if (r == WAIT_TIMEOUT) continue;
        if (r == (DWORD)(WAIT_OBJECT_0 + k)) {
            retry = 1000;   // l'ensemble voulu a change : un dossier NEUF ne doit pas heriter
            continue;       // du recul accumule par un autre. Reboucle pour resync (et g_stop).
        }
        if (r >= WAIT_OBJECT_0 && r < (DWORD)(WAIT_OBJECT_0 + k)) {
            int i = map[r - WAIT_OBJECT_0];
            DWORD n = 0;
            GetOverlappedResult(ent[i].handle, &ent[i].ov, &n, FALSE);
            // On ne lit pas le detail : un changement quelconque => on signale le dossier,
            // l'UI re-scanne tout (rattrape aussi un buffer en overflow).
            EnterCriticalSection(&g_lock);
            int dup = 0;
            for (int c = 0; c < g_changed_n; c++) if (strcmp(g_changed[c], ent[i].dir) == 0) { dup = 1; break; }
            if (!dup && g_changed_n < WATCH_MAX) snprintf(g_changed[g_changed_n++], 1024, "%s", ent[i].dir);
            LeaveCriticalSection(&g_lock);
            PostMessageW(g_hwnd, g_msg, 0, 0);
            ent[i].armed = 0;   // sera re-armee au tour suivant
        }
    }

    for (int i = 0; i < nent; i++) entry_close(&ent[i]);
    return 0;
}

void watcher_start(HWND hwnd, UINT notify_msg) {
    g_hwnd      = hwnd;
    g_msg       = notify_msg;
    g_stop      = 0;
    g_want_n    = 0;
    g_changed_n = 0;
    InitializeCriticalSection(&g_lock);
    g_wake   = CreateEventW(NULL, FALSE, FALSE, NULL);   // auto-reset
    g_thread = CreateThread(NULL, 0, watcher_proc, NULL, 0, NULL);
}

void watcher_set_dirs(const char *const *dirs, int n) {
    if (n > WATCH_MAX) n = WATCH_MAX;
    EnterCriticalSection(&g_lock);
    g_want_n = n;
    for (int i = 0; i < n; i++) snprintf(g_want[i], 1024, "%s", dirs[i]);
    g_gone_sent_n = 0;   // l'ensemble change : chaque dossier a droit a un verdict neuf
    LeaveCriticalSection(&g_lock);
    SetEvent(g_wake);   // reveille le thread pour resync
}

int watcher_take_changes(char (*out)[1024], int max) {
    EnterCriticalSection(&g_lock);
    int n = g_changed_n < max ? g_changed_n : max;
    for (int i = 0; i < n; i++) snprintf(out[i], 1024, "%s", g_changed[i]);
    g_changed_n = 0;
    LeaveCriticalSection(&g_lock);
    return n;
}

int watcher_take_gone(char (*out)[1024], int max) {
    EnterCriticalSection(&g_lock);
    int n = g_gone_n < max ? g_gone_n : max;
    for (int i = 0; i < n; i++) snprintf(out[i], 1024, "%s", g_gone[i]);
    g_gone_n = 0;
    LeaveCriticalSection(&g_lock);
    return n;
}

void watcher_stop(void) {
    g_stop = 1;
    SetEvent(g_wake);
    WaitForSingleObject(g_thread, INFINITE);
    CloseHandle(g_thread);
    CloseHandle(g_wake);
    DeleteCriticalSection(&g_lock);
}
