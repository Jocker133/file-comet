#include "watcher.h"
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

static DWORD WINAPI watcher_proc(LPVOID arg) {
    (void)arg;
    WatchEntry ent[WATCH_MAX];
    int        nent = 0;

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
            if (!present && nent < WATCH_MAX) entry_open(&ent[nent++], want[j]);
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

        // Si des dossiers sont voulus mais qu'AUCUN n'est arme, c'est que leur ouverture vient
        // d'echouer (partage reseau qui repond mal, dossier momentanement verrouille). Une
        // attente infinie les condamnerait jusqu'au prochain reveil ; on repasse donc dans une
        // seconde pour retenter. Cas normal (tout est arme) : attente infinie, 0% de CPU.
        DWORD tmo = (k == 0 && wn > 0) ? 1000 : INFINITE;
        DWORD r = WaitForMultipleObjects((DWORD)(k + 1), waits, FALSE, tmo);
        if (r == WAIT_TIMEOUT) continue;
        if (r == (DWORD)(WAIT_OBJECT_0 + k)) {
            continue;   // reveil : reboucle pour resync (et test g_stop)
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

void watcher_stop(void) {
    g_stop = 1;
    SetEvent(g_wake);
    WaitForSingleObject(g_thread, INFINITE);
    CloseHandle(g_thread);
    CloseHandle(g_wake);
    DeleteCriticalSection(&g_lock);
}
