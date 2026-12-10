#include "watcher.h"
#include "files.h"    // files_path_gone : supprime ou seulement injoignable ?
#include <stdio.h>    // snprintf
#include <string.h>   // strcmp / memcpy
#include <stddef.h>   // offsetof : taille reelle d'un FILE_NOTIFY_INFORMATION

// Un dossier surveille : son handle, son evenement d'I/O et son tampon de changements
// (le tampon doit survivre a la lecture overlapped, donc un par entree).
typedef struct WatchEntry {
    char       dir[1024];
    HANDLE     handle;     // handle du dossier (INVALID si non ouvert)
    HANDLE     io;         // evenement (manual-reset) de l'overlapped
    OVERLAPPED ov;
    int        armed;      // une lecture est-elle en cours ?
    // 64 Ko, aligne DWORD (exige par ReadDirectoryChangesW ; 64 Ko est aussi le plafond sur un
    // partage reseau). A 4 Ko, une copie de quelques centaines de fichiers debordait a chaque
    // lecture : Windows ne disait plus QUOI avait change, et le dossier etait relu en entier.
    DWORD      buf[16384];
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
// ...et si ce changement touche la STRUCTURE (ajout, suppression, renommage, ou detail illisible) :
// sinon, que des modifications d'elements existants -- que l'UI peut reporter sans tout relire.
static unsigned char g_changed_struct[WATCH_MAX];
static char g_chfile[WATCH_FILES_MAX][1024];  // FICHIERS touches, chemin complet
static unsigned char g_chact[WATCH_FILES_MAX]; // ...et ce qui leur est arrive (WATCH_ACT_*)
static int  g_chfile_n;
static int  g_chfile_lost;             // detail non fiable (debordement) -> invalider large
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

// Une entree va changer de place dans le tableau : sa lecture en cours doit etre annulee avant.
// Le noyau tient l'ADRESSE de son OVERLAPPED et de son tampon ; deplacee armee, la lecture etait
// perdue (CancelIoEx ne la retrouvait plus a sa nouvelle adresse : la fermeture l'attendait sans
// fin), et le noyau ecrivait dans un emplacement que le tableau avait reutilise. Elle sera
// re-armee au tour suivant, a sa nouvelle place. Si elle s'etait terminee AVANT l'annulation, ce
// qu'elle avait vu est rendu : le dossier est signale comme change.
static void entry_quiesce(WatchEntry *e) {
    if (!e->armed || e->handle == INVALID_HANDLE_VALUE) return;
    CancelIoEx(e->handle, &e->ov);
    WaitForSingleObject(e->io, INFINITE);
    DWORD n = 0;
    if (GetOverlappedResult(e->handle, &e->ov, &n, FALSE)) {
        EnterCriticalSection(&g_lock);
        int dup = 0;
        for (int c = 0; c < g_changed_n; c++) if (strcmp(g_changed[c], e->dir) == 0) { dup = 1; break; }
        if (!dup && g_changed_n < WATCH_MAX) snprintf(g_changed[g_changed_n++], 1024, "%s", e->dir);
        g_chfile_lost = 1;   // le detail n'est pas relu : la fin du dossier vaut pour tout
        LeaveCriticalSection(&g_lock);
        PostMessageW(g_hwnd, g_msg, 0, 0);
    }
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
    // STATIQUE, pas sur la pile : 32 entrees de 64 Ko font 2 Mo, le double de la pile d'un fil.
    // Un seul fil de surveillance existe a la fois (watcher_start / watcher_stop le joignent).
    static WatchEntry ent[WATCH_MAX];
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
                entry_close(&ent[i]);
                if (i != nent - 1) { entry_quiesce(&ent[nent - 1]); ent[i] = ent[nent - 1]; }
                nent--;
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
            // Le DOSSIER, comme avant : c'est lui que le re-scan et l'index attendent.
            EnterCriticalSection(&g_lock);
            int ci = -1;
            for (int c = 0; c < g_changed_n; c++) if (strcmp(g_changed[c], ent[i].dir) == 0) { ci = c; break; }
            if (ci < 0 && g_changed_n < WATCH_MAX) {
                ci = g_changed_n++;
                snprintf(g_changed[ci], 1024, "%s", ent[i].dir);
                g_changed_struct[ci] = 0;
            }
            int structural = (n == 0);   // debordement : on ne sait pas quoi -> tout relire

            // Et maintenant le DETAIL, que l'on jetait. `n == 0` = tampon deborde : Windows ne
            // dit plus quoi a change, seulement que quelque chose a change. On le signale plutot
            // que de faire semblant -- une invalidation trop large coute du travail, une
            // invalidation manquee laisse une miniature perimee a l'ecran.
            if (n == 0) g_chfile_lost = 1;
            else {
                const unsigned char *base = (const unsigned char *)ent[i].buf;
                DWORD off = 0;
                for (;;) {
                    // La taille d'un enregistrement, c'est offsetof(FileName) + FileNameLength,
                    // PAS sizeof(FILE_NOTIFY_INFORMATION) : la structure declare FileName[1] et
                    // se fait aligner, donc sizeof compte quatre octets qui n'existent pas dans
                    // le flux. Avec sizeof, un nom de neuf caracteres depassait la fin du tampon
                    // et tout le detail partait a la poubelle.
                    const DWORD FNI_HDR = (DWORD)offsetof(FILE_NOTIFY_INFORMATION, FileName);
                    if (off + FNI_HDR > n) { g_chfile_lost = 1; structural = 1; break; }
                    const FILE_NOTIFY_INFORMATION *fni =
                        (const FILE_NOTIFY_INFORMATION *)(const void *)(base + off);
                    DWORD nl = fni->FileNameLength;                 // en OCTETS, pas en caracteres
                    if (off + FNI_HDR + nl > n) { g_chfile_lost = 1; structural = 1; break; }
                    if (fni->Action != FILE_ACTION_MODIFIED) structural = 1;   // ajout, suppression, renommage
                    wchar_t wrel[512];
                    int wn2 = (int)(nl / sizeof(WCHAR));
                    if (wn2 > 0 && wn2 < (int)(sizeof(wrel) / sizeof(wrel[0]))) {
                        memcpy(wrel, fni->FileName, (size_t)wn2 * sizeof(wchar_t));
                        wrel[wn2] = 0;
                        char rel[1024];
                        if (WideCharToMultiByte(CP_UTF8, 0, wrel, -1, rel, (int)sizeof(rel), NULL, NULL) > 0) {
                            if (g_chfile_n < WATCH_FILES_MAX) {
                                size_t dl = strlen(ent[i].dir);
                                int sep = (dl > 0 && ent[i].dir[dl - 1] != '\\');
                                snprintf(g_chfile[g_chfile_n], 1024, "%s%s%s",
                                         ent[i].dir, sep ? "\\" : "", rel);
                                unsigned char act =
                                    fni->Action == FILE_ACTION_ADDED            ? WATCH_ACT_ADD :
                                    fni->Action == FILE_ACTION_REMOVED          ? WATCH_ACT_REMOVE :
                                    fni->Action == FILE_ACTION_RENAMED_OLD_NAME ? WATCH_ACT_RENAME_OLD :
                                    fni->Action == FILE_ACTION_RENAMED_NEW_NAME ? WATCH_ACT_RENAME_NEW :
                                                                                  WATCH_ACT_MODIFY;
                                g_chact[g_chfile_n] = act;
                                // Doublon : une meme ecriture produit plusieurs notifications. Seule
                                // une MODIFICATION deja connue (sous quelque forme que ce soit) est
                                // redondante ; ajouts, suppressions et renommages gardent leur ordre.
                                int fdup = 0;
                                if (act == WATCH_ACT_MODIFY)
                                    for (int c = 0; c < g_chfile_n; c++)
                                        if (_stricmp(g_chfile[c], g_chfile[g_chfile_n]) == 0) { fdup = 1; break; }
                                if (!fdup) g_chfile_n++;
                            } else { g_chfile_lost = 1; structural = 1; }   // plus de place : detail partiel
                        } else structural = 1;   // nom non convertible : on ne saura pas lequel
                    } else if (wn2 > 0) { g_chfile_lost = 1; structural = 1; }   // nom plus long que notre tampon
                    if (fni->NextEntryOffset == 0) break;
                    off += fni->NextEntryOffset;
                }
            }
            if (ci >= 0 && structural) g_changed_struct[ci] = 1;
            else if (ci < 0) g_chfile_lost = 1;   // dossier non retenu (liste pleine) : rien de fiable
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
    g_chfile_n  = 0;
    g_chfile_lost = 0;
    InitializeCriticalSection(&g_lock);
    g_wake   = CreateEventW(NULL, FALSE, FALSE, NULL);   // auto-reset
    // Refuse (memoire epuisee) : plus de rafraichissement automatique, mais rien ne casse --
    // F5 rafraichit toujours, et watcher_stop ne doit pas attendre un fil qui n'existe pas.
    g_thread = g_wake ? CreateThread(NULL, 0, watcher_proc, NULL, 0, NULL) : NULL;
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

int watcher_take_files(char (*out)[1024], unsigned char *acts, int max, int *lost) {
    EnterCriticalSection(&g_lock);
    if (lost) *lost = g_chfile_lost;
    int n = g_chfile_n < max ? g_chfile_n : max;
    if (n < g_chfile_n && lost) *lost = 1;   // on n'emporte pas tout : le reste doit etre couvert
    for (int i = 0; i < n; i++) {
        snprintf(out[i], 1024, "%s", g_chfile[i]);
        if (acts) acts[i] = g_chact[i];
    }
    g_chfile_n = 0; g_chfile_lost = 0;
    LeaveCriticalSection(&g_lock);
    return n;
}

int watcher_take_changes(char (*out)[1024], unsigned char *structural, int max) {
    EnterCriticalSection(&g_lock);
    int n = g_changed_n < max ? g_changed_n : max;
    for (int i = 0; i < n; i++) {
        snprintf(out[i], 1024, "%s", g_changed[i]);
        if (structural) structural[i] = g_changed_struct[i];
    }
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
    if (g_wake) SetEvent(g_wake);
    if (g_thread) { WaitForSingleObject(g_thread, INFINITE); CloseHandle(g_thread); }
    if (g_wake) CloseHandle(g_wake);
    DeleteCriticalSection(&g_lock);
}
