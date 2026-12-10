// fs/sizes.c — calcul recursif des tailles de dossiers (jobs) + cache (extrait de main.c).
// Code deplace VERBATIM ; voir sizes.h pour l'API.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winioctl.h>   // IOCTL_STORAGE_QUERY_PROPERTY (detection SSD / disque a plateaux)
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "sizes.h"
#include "zipfmt.h"   // zip_split_path (dossiers virtuels : pas de jobs de taille)
#include "app.h"
#include "ntdll_dir.h"
#include "files.h"
#include "pool.h"

// --- Tailles recursives de dossiers (jobs en arriere-plan) ---
typedef struct SizeRequest { char path[1024]; int index; int gen; int pane; } SizeRequest;
typedef struct SizeResult  { int gen; int index; unsigned long long size; unsigned nfolders, nfiles; int pane; } SizeResult;

#define SIZE_QUEUE_CAP 4096
static CRITICAL_SECTION g_size_lock;
static SizeResult g_size_queue[SIZE_QUEUE_CAP];
static int g_size_queue_count = 0;

// Concurrence LIMITEE des jobs de taille : sans ca, naviguer sur C:\ lance ~30 parcours
// recursifs EN PARALLELE (16 threads du pool) -> disque + CPU satures = ventilateur. On
// borne a SIZE_MAX_INFLIGHT parcours simultanes ; le reste attend dans g_size_pending et
// est lance au fur et a mesure. A la re-navigation, on abandonne les requetes en attente.
//
// Dans l'ORDRE de la liste (du haut vers le bas), et un parcours qui dure LIBERE sa place : il
// est compte a part des qu'il depasse SIZE_LONG_MS, et un autre demarre. Sans ca, sur C:\, les
// trois places allaient aux derniers dossiers de la liste -- Program Files, Users, Windows --
// pour des dizaines de secondes, et les petits dossiers du haut de l'ecran attendaient derriere
// (mesure : 15 a 25 s de ".." sur des dossiers de quelques Mo). Les longs restent bornes :
// SIZE_MAX_TOTAL parcours en tout.
#define SIZE_MAX_INFLIGHT 3
#define SIZE_MAX_TOTAL    6
#define SIZE_LONG_MS      300
static SizeRequest *g_size_pending[SIZE_QUEUE_CAP];
static int g_size_pending_count = 0, g_size_pending_head = 0;   // file : [head, count)
static int g_size_inflight = 0;
// Requetes en attente OU en cours, par panneau : ce que montre la roue de l'en-tete. Ecrit sous
// g_size_lock ; lu sans verrou par le rendu (une image de retard, sans consequence).
static volatile int g_size_busy[MAX_TABS];
static void busy_add(int pane, int d) { if (pane >= 0 && pane < MAX_TABS) g_size_busy[pane] += d; }
int sizes_busy(int pane_idx) { return pane_idx >= 0 && pane_idx < MAX_TABS && g_size_busy[pane_idx] > 0; }
static int g_size_long = 0;              // parmi les jobs en vol, ceux qui durent
static void size_pump(void);   // interne : lance la prochaine requete en attente
static __declspec(thread) ULONGLONG t_size_t0;
static __declspec(thread) int       t_size_long;

// Le parcours du thread courant vient de franchir SIZE_LONG_MS : il cede sa place.
static void size_went_long(void) {
    t_size_long = 1;
    EnterCriticalSection(&g_size_lock);
    g_size_long++;
    LeaveCriticalSection(&g_size_lock);
    size_pump();
}
static void size_pump(void);   // interne : lance la prochaine requete en attente

// PAUSE (cf. sizes_pause) : rien ne demarre, et les parcours en cours s'arretent a leur
// prochain lot. g_size_paused n'est ecrit que par le thread UI ; l'evenement (reinitialisation
// manuelle, signale = en marche) est ce que les parcours attendent.
static volatile LONG g_size_paused = 0;
static HANDLE        g_size_run_ev = NULL;

// Le parcours du thread courant attend la reprise. Il sonde l'abandon (fermeture de l'app)
// pendant l'attente, et le temps passe en pause ne compte pas dans sa duree (cf. SIZE_LONG_MS).
static void size_wait_resume(void) {
    ULONGLONG t0 = GetTickCount64();
    while (g_size_paused && !pool_aborting())
        WaitForSingleObject(g_size_run_ev, 100);
    if (t_size_t0) t_size_t0 += GetTickCount64() - t0;
}

// =============================== § Tailles de dossiers ========================
// === Calcul recursif des tailles de dossiers (jobs threadpool) ===

// Parcourt recursivement `dir` (chemin wide) et somme la taille de tous les fichiers.
// Accumule taille + nombre de dossiers + nombre de fichiers (recursif) en une passe.
// Utilise NtQueryDirectoryFile (buffer 64 Ko -> ~700 entrees par syscall) au lieu de
// FindNextFileW (1 entree par syscall) : ~700x moins de transitions kernel -> bien moins
// de CPU, parcours beaucoup plus rapide (meme gain que pour la recherche). Le buffer est
// sur le HEAP (pas la pile) : la recursion en garde un par niveau, 64 Ko x profondeur ;
// sur la pile ca deborderait (cf. le bug de stack overflow corrige dans search_walk).
static void dir_stats_w(const wchar_t *dir, unsigned long long *size,
                        unsigned *nfold, unsigned *nfile) {
    if (!t_size_long && t_size_t0 && GetTickCount64() - t_size_t0 >= SIZE_LONG_MS) size_went_long();
    size_t dl = wcslen(dir);
    if (dl == 0 || dl + 1 >= MAX_PATH) return;

    // Racine de lecteur "X:" -> "X:\\" (sinon CreateFileW ouvre le CWD du lecteur).
    const wchar_t *openpath = dir;
    wchar_t rootbuf[4];
    if (dl == 2 && dir[1] == L':') {
        rootbuf[0] = dir[0]; rootbuf[1] = L':'; rootbuf[2] = L'\\'; rootbuf[3] = 0;
        openpath = rootbuf;
    }
    HANDLE h = CreateFileW(openpath, FILE_LIST_DIRECTORY,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (h == INVALID_HANDLE_VALUE) return;

    char *buffer = (char *)malloc(65536);
    if (!buffer) { CloseHandle(h); return; }

    IO_STATUS_BLOCK_LOCAL iosb;
    BOOLEAN restart = TRUE;
    for (;;) {
        // Sonde d'abandon : ce parcours peut durer des minutes (C:\Windows). A la fermeture,
        // l'attente du pool ne tiendra que si les longues boucles renoncent d'elles-memes.
        // Un lot de 64 Ko a la fois : la granularite est largement assez fine.
        if (g_size_paused) size_wait_resume();
        if (pool_aborting()) break;
        NTSTATUS st = pNtQueryDirectoryFile(h, NULL, NULL, NULL, &iosb,
                                            buffer, 65536, FileDirectoryInformation,
                                            FALSE, NULL, restart);
        if (!NT_SUCCESS(st)) break;   // STATUS_NO_MORE_FILES ou erreur -> fin
        restart = FALSE;

        FILE_DIRECTORY_INFORMATION_LOCAL *fdi = (FILE_DIRECTORY_INFORMATION_LOCAL *)buffer;
        for (;;) {
            int nchars = (int)(fdi->FileNameLength / sizeof(wchar_t));
            int skip = (nchars == 1 && fdi->FileName[0] == L'.') ||
                       (nchars == 2 && fdi->FileName[0] == L'.' && fdi->FileName[1] == L'.');
            if (!skip && nchars > 0) {
                if (fdi->FileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                    (*nfold)++;
                    // Compte le dossier mais ne descend PAS dans les reparse points
                    // (jonctions/liens : evite boucles et double-comptage).
                    if (!(fdi->FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
                        && dl + 1 + (size_t)nchars < MAX_PATH) {
                        wchar_t child[MAX_PATH];
                        memcpy(child, dir, dl * sizeof(wchar_t));
                        child[dl] = L'\\';
                        memcpy(child + dl + 1, fdi->FileName, (size_t)nchars * sizeof(wchar_t));
                        child[dl + 1 + (size_t)nchars] = 0;
                        dir_stats_w(child, size, nfold, nfile);
                    }
                } else {
                    (*nfile)++;
                    *size += (unsigned long long)fdi->EndOfFile.QuadPart;
                }
            }
            if (fdi->NextEntryOffset == 0) break;
            fdi = (FILE_DIRECTORY_INFORMATION_LOCAL *)((char *)fdi + fdi->NextEntryOffset);
        }
    }

    free(buffer);
    CloseHandle(h);
}

// Tourne sur un THREAD DU POOL. Ne touche JAMAIS P->files : il calcule depuis une
// copie du chemin, puis publie {gen, index, taille} dans la file de resultats.
static void CALLBACK size_work(PTP_CALLBACK_INSTANCE inst, void *ctx, PTP_WORK work) {
    (void)inst;
    SizeRequest *req = (SizeRequest *)ctx;

    wchar_t wdir[MAX_PATH];
    unsigned long long total = 0;
    unsigned nf = 0, nfi = 0;
    if (MultiByteToWideChar(CP_UTF8, 0, req->path, -1, wdir, MAX_PATH) != 0) {
        // Le calcul recursif de taille parcourt potentiellement TOUT un sous-arbre (ex.
        // C:\Windows = des centaines de milliers de fichiers). On le fait en MODE
        // BACKGROUND : Windows baisse la priorite CPU *et* I/O du thread -> calcul poli
        // qui ne sature plus le disque/CPU (fini le ventilateur). On RESTAURE la priorite
        // normale avant de rendre le thread au pool (sinon une recherche ulterieure sur ce
        // meme thread tournerait au ralenti).
        SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);
        t_size_t0 = GetTickCount64();
        t_size_long = 0;
        dir_stats_w(wdir, &total, &nf, &nfi);
        t_size_t0 = 0;
        SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_END);
    }

    EnterCriticalSection(&g_size_lock);
    if (g_size_queue_count < SIZE_QUEUE_CAP) {
        g_size_queue[g_size_queue_count].gen      = req->gen;
        g_size_queue[g_size_queue_count].index    = req->index;
        g_size_queue[g_size_queue_count].size     = total;
        g_size_queue[g_size_queue_count].nfolders = nf;
        g_size_queue[g_size_queue_count].nfiles   = nfi;
        g_size_queue[g_size_queue_count].pane     = req->pane;
        g_size_queue_count++;
    }
    LeaveCriticalSection(&g_size_lock);

    int rpane = req->pane;
    free(req);
    EnterCriticalSection(&g_size_lock);
    busy_add(rpane, -1);
    g_size_inflight--;
    if (t_size_long) { g_size_long--; t_size_long = 0; }
    LeaveCriticalSection(&g_size_lock);
    PostMessageA(g_hwnd, WM_APP, 0, 0);
    size_pump();   // lance la prochaine requete en attente (concurrence bornee)
    CloseThreadpoolWork(work);
}

void sizes_prioritize(int pane_idx, const int *idx, int n) {
    if (n <= 0) return;
    EnterCriticalSection(&g_size_lock);
    int h = g_size_pending_head, c = g_size_pending_count, w = h;
    // Partition STABLE : les demandes visibles de ce panneau, dans leur ordre, puis tout le reste
    // dans le sien. Deux passages, la seconde reecrit a partir de la fin des premieres.
    static SizeRequest *rest[SIZE_QUEUE_CAP];
    int nr = 0;
    for (int r = h; r < c; r++) {
        SizeRequest *q = g_size_pending[r];
        int vis = 0;
        if (q->pane == pane_idx)
            for (int k = 0; k < n; k++) if (idx[k] == q->index) { vis = 1; break; }
        if (vis) g_size_pending[w++] = q;
        else     rest[nr++] = q;
    }
    for (int k = 0; k < nr; k++) g_size_pending[w++] = rest[k];
    LeaveCriticalSection(&g_size_lock);
}

// Lance des requetes de taille en attente tant qu'on est sous le plafond de concurrence.
// Appele a la fin de chaque job (relais) et apres kick_size_jobs (amorcage).
static void size_pump(void) {
    for (;;) {
        SizeRequest *req = NULL;
        EnterCriticalSection(&g_size_lock);
        if (!g_size_paused && g_size_inflight - g_size_long < SIZE_MAX_INFLIGHT && g_size_inflight < SIZE_MAX_TOTAL &&
            g_size_pending_head < g_size_pending_count) {
            req = g_size_pending[g_size_pending_head++];   // dans l'ordre de la liste
            g_size_inflight++;
            if (g_size_pending_head == g_size_pending_count) g_size_pending_head = g_size_pending_count = 0;
        }
        LeaveCriticalSection(&g_size_lock);
        if (!req) break;
        pool_submit_view(size_work, req);   // jamais derriere une indexation (cf. pool.h)
    }
}

// === Cache des tailles de dossiers (par chemin) ===
// Evite de RECALCULER la taille d'un dossier deja calcule quand on y re-navigue (gros
// gain : plus de pics CPU redondants). Accede UNIQUEMENT depuis le thread UI
// (kick_size_jobs / consume_size_results) -> aucun lock. Table de hachage a sondage
// lineaire (capacite puissance de 2), avec un TTL pour la fraicheur.
typedef struct SizeCacheEntry {
    char     path[1024];
    unsigned long long size;
    unsigned nfolders, nfiles;
    unsigned long long stamp;   // GetTickCount64 au moment du calcul (pour l'eviction LRU)
    int      used;
} SizeCacheEntry;
#define SIZE_CACHE_CAP    4096                 // puissance de 2 (masque & (CAP-1))
static SizeCacheEntry g_size_cache[SIZE_CACHE_CAP];

static unsigned size_cache_hash(const char *s) {
    unsigned h = 2166136261u;                  // FNV-1a
    for (; *s; s++) { h ^= (unsigned char)*s; h *= 16777619u; }
    return h;
}
static int size_cache_find(const char *path) {
    unsigned base = size_cache_hash(path);
    for (unsigned i = 0; i < SIZE_CACHE_CAP; i++) {
        int s = (int)((base + i) & (SIZE_CACHE_CAP - 1));
        if (!g_size_cache[s].used) return -1;
        if (strcmp(g_size_cache[s].path, path) == 0) return s;
    }
    return -1;
}
static void size_cache_put(const char *path, unsigned long long size, unsigned nf, unsigned nfi) {
    unsigned base = size_cache_hash(path);
    int slot = -1, oldest = -1; unsigned long long oldest_stamp = ~0ULL;
    for (unsigned i = 0; i < SIZE_CACHE_CAP; i++) {
        int s = (int)((base + i) & (SIZE_CACHE_CAP - 1));
        if (!g_size_cache[s].used || strcmp(g_size_cache[s].path, path) == 0) { slot = s; break; }
        if (g_size_cache[s].stamp < oldest_stamp) { oldest_stamp = g_size_cache[s].stamp; oldest = s; }
    }
    if (slot < 0) slot = oldest;               // sondage plein -> evince le plus vieux
    SizeCacheEntry *e = &g_size_cache[slot];
    snprintf(e->path, sizeof(e->path), "%s", path);
    e->size = size; e->nfolders = nf; e->nfiles = nfi;
    e->stamp = GetTickCount64(); e->used = 1;
}

// Persistance du cache de tailles sur DISQUE (fichier binaire, dans le dossier des reglages).
// Sauve a la fermeture, recharge au demarrage -> les tailles s'affichent instantanement
// meme apres avoir ferme/rouvert l'app (comportement vise). On n'ecrit que les
// entrees occupees. Magic en tete pour ignorer un fichier d'un ancien format.
//
// Il vivait dans le dossier COURANT du processus : lancee par un raccourci qui en pose un autre
// ("Demarrer dans"), depuis un terminal ou par une autre application, l'app perdait son cache ou
// en semait des copies. Le dossier est donne au demarrage (size_cache_set_dir) ; l'ancien fichier
// du dossier courant est relu une fois s'il n'existe rien au nouvel endroit, et laisse en place.
#define SIZE_CACHE_FILE  "fc_sizecache.dat"
static wchar_t g_size_cache_path[1100] = L"";   // vide = dossier courant (comportement d'origine)

void size_cache_set_dir(const char *dir_utf8) {
    wchar_t wd[1024];
    if (!dir_utf8 || !dir_utf8[0] || !MultiByteToWideChar(CP_UTF8, 0, dir_utf8, -1, wd, 1024)) {
        g_size_cache_path[0] = 0;
        return;
    }
    _snwprintf_s(g_size_cache_path, 1100, _TRUNCATE, L"%ls\\%hs", wd, SIZE_CACHE_FILE);
}
// Chemin LARGE : un dossier de reglages accentue (C:\Users\Elodie...) ne s'ouvre pas en ANSI.
static FILE *size_cache_open(const char *mode_ansi, const wchar_t *mode_w) {
    FILE *f = NULL;
    if (g_size_cache_path[0]) { if (_wfopen_s(&f, g_size_cache_path, mode_w) != 0) f = NULL; }
    else if (fopen_s(&f, SIZE_CACHE_FILE, mode_ansi) != 0) f = NULL;
    return f;
}
#define SIZE_CACHE_MAGIC 0xFC517E01u
void size_cache_save(void) {
    FILE *f = size_cache_open("wb", L"wb");
    if (!f) return;
    unsigned magic = SIZE_CACHE_MAGIC;
    fwrite(&magic, sizeof(magic), 1, f);
    for (int i = 0; i < SIZE_CACHE_CAP; i++)
        if (g_size_cache[i].used) fwrite(&g_size_cache[i], sizeof(SizeCacheEntry), 1, f);
    fclose(f);
}
void size_cache_load(void) {
    FILE *f = size_cache_open("rb", L"rb");
    if (!f && g_size_cache_path[0] && fopen_s(&f, SIZE_CACHE_FILE, "rb") != 0) f = NULL;   // ancien emplacement
    if (!f) return;
    unsigned magic = 0;
    if (fread(&magic, sizeof(magic), 1, f) == 1 && magic == SIZE_CACHE_MAGIC) {
        SizeCacheEntry e;
        while (fread(&e, sizeof(e), 1, f) == 1) {
            if (!e.used || !e.path[0]) continue;
            // Pas de verification d'existence ici : elle coutait un GetFileAttributes par entree,
            // AU DEMARRAGE, sur le thread d'interface -- et une entree sur un disque a plateaux
            // endormi ou sur un partage mort bloquait le lancement jusqu'au reveil ou au delai.
            // Un orphelin (dossier supprime depuis) ne nuit pas : le cache n'est lu que pour les
            // dossiers d'un listing, donc qui existent, et sa place est reprise par l'eviction du
            // plus ancien. Le fichier reste borne par la capacite de la table.
            size_cache_put(e.path, e.size, e.nfolders, e.nfiles);
        }
    }
    fclose(f);
}

// Sur le thread UI : pour chaque dossier du listing, applique la taille DEPUIS LE CACHE si
// elle est fraiche (affichage instantane, aucun job), sinon enfile un job de calcul.
// `force` = 1 (refresh F5 / watcher) -> ignore le cache et recalcule tout.
// --- Politique "ou calcule-t-on les tailles de dossiers ?" -------------------------------
// Le calcul recursif est cher : sur un disque a plateaux ou surtout un partage reseau, il peut
// durer et saturer le lien. D'ou des interrupteurs par TYPE de support. La detection SSD passe
// par la penalite de deplacement rapportee par le pilote de stockage (un SSD n'en a pas).
// Le resultat est mis en cache par lettre de lecteur : l'IOCTL ouvre le volume, on ne veut pas
// le refaire a chaque navigation.
enum { MEDIA_UNKNOWN = 0, MEDIA_SSD, MEDIA_HDD, MEDIA_NET };

// Cache par LETTRE, donc pas par support : une lettre liberee par une carte SD et reprise par
// une cle USB garderait la classification de la carte pour toute la session. D'ou la remise a
// zero publique, appelee quand l'ensemble des lecteurs change.
static int g_media_cache[26];   // 0 = pas encore sonde

void sizes_forget_media(void) { memset(g_media_cache, 0, sizeof(g_media_cache)); }

static int media_probe(const char *dir) {
    if (!dir || !dir[0]) return MEDIA_UNKNOWN;
    if (dir[0] == '\\' && dir[1] == '\\') return MEDIA_NET;   // chemin UNC : \\serveur\partage
    if (!dir[1] || dir[1] != ':')         return MEDIA_UNKNOWN;

    int letter = (unsigned char)dir[0];
    if (letter >= 'a' && letter <= 'z') letter -= 32;
    if (letter < 'A' || letter > 'Z')   return MEDIA_UNKNOWN;

    int ci = letter - 'A';
    if (g_media_cache[ci]) return g_media_cache[ci];

    wchar_t root[8] = { (wchar_t)letter, L':', L'\\', 0 };
    UINT dt = GetDriveTypeW(root);
    if (dt == DRIVE_REMOTE) { g_media_cache[ci] = MEDIA_NET; return MEDIA_NET; }

    int r = MEDIA_UNKNOWN;
    wchar_t vol[8] = { L'\\', L'\\', L'.', L'\\', (wchar_t)letter, L':', 0 };
    // Aucun droit d'acces demande (0) : suffisant pour interroger les proprietes du
    // peripherique, et evite d'exiger l'elevation.
    HANDLE h = CreateFileW(vol, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        STORAGE_PROPERTY_QUERY q;
        memset(&q, 0, sizeof(q));
        q.PropertyId = StorageDeviceSeekPenaltyProperty;
        q.QueryType  = PropertyStandardQuery;
        DEVICE_SEEK_PENALTY_DESCRIPTOR d;
        memset(&d, 0, sizeof(d));
        DWORD br = 0;
        if (DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, &q, sizeof(q), &d, sizeof(d), &br, NULL))
            r = d.IncursSeekPenalty ? MEDIA_HDD : MEDIA_SSD;
        CloseHandle(h);
    }
    // Support non identifie (cle USB, lecteur virtuel, pilote muet) : on le traite comme un
    // SSD, c'est-a-dire on calcule -- ne rien afficher serait plus surprenant que d'attendre.
    if (r == MEDIA_UNKNOWN) r = MEDIA_SSD;
    g_media_cache[ci] = r;
    return r;
}

int sizes_media_hdd(const char *dir) { return media_probe(dir) == MEDIA_HDD; }
int sizes_media_net(const char *dir) { return media_probe(dir) == MEDIA_NET; }

// Le calcul de taille est-il autorise pour ce dossier, vu les reglages ?
static int sizes_allowed(const char *dir) {
    if (!g_calc_sizes) return 0;
    switch (media_probe(dir)) {
        case MEDIA_NET: return g_calc_net;
        case MEDIA_HDD: return g_calc_hdd;
        default:        return g_calc_ssd;
    }
}

// Dossiers dont la taille a ete DEMANDEE d'un clic alors que le calcul est coupe : empreintes
// de leurs chemins (sans casse). Sans elles, le prochain rafraichissement du listing (fichier
// ajoute, retour dans le dossier) effacerait le resultat, le calcul restant coupe pour les
// autres. Thread UI seulement. Pleine, les demandes suivantes valent pour l'affichage en cours.
#define DEMAND_CAP 1024
static unsigned long long g_demand[DEMAND_CAP];
static int g_demand_n;
static unsigned long long demand_hash(const char *p) {
    unsigned long long h = 1469598103934665603ULL;
    for (; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c + 32);
        if (c == '/') c = '\\';
        h = (h ^ c) * 1099511628211ULL;
    }
    return h ? h : 1;   // 0 = case vide
}
static int demand_has(unsigned long long h) {
    for (int i = (int)(h % DEMAND_CAP), k = 0; k < DEMAND_CAP && g_demand[i]; k++, i = (i + 1) % DEMAND_CAP)
        if (g_demand[i] == h) return 1;
    return 0;
}
static void demand_add(unsigned long long h) {
    if (demand_has(h) || g_demand_n >= DEMAND_CAP * 3 / 4) return;
    int i = (int)(h % DEMAND_CAP);
    while (g_demand[i]) i = (i + 1) % DEMAND_CAP;
    g_demand[i] = h; g_demand_n++;
}

// Enfile le calcul du dossier `i` (verrou TENU par l'appelant). 0 = file pleine / plus de memoire.
static int size_enqueue(Pane *pane, int pane_idx, int i, const char *fpath) {
    if (g_size_pending_count >= SIZE_QUEUE_CAP) return 0;
    SizeRequest *req = (SizeRequest *)malloc(sizeof(SizeRequest));
    if (!req) return 0;   // plus de memoire : les tailles restantes s'afficheront "--"
    snprintf(req->path, sizeof(req->path), "%s", fpath);
    req->index = i;
    req->gen   = pane->size_gen;
    req->pane  = pane_idx;
    g_size_pending[g_size_pending_count++] = req;
    busy_add(pane_idx, +1);
    return 1;
}

void size_demand(Pane *pane, int pane_idx, int index) {
    if (index < 0 || index >= pane->files.count || !pane->files.entries[index].is_dir) return;
    char zp[1024], zi[1024];
    if (zip_split_path(pane->dir, zp, sizeof(zp), zi, sizeof(zi))) return;   // deja connu (cf. kick)
    char fpath[1024];
    files_path_join(fpath, sizeof(fpath), pane->dir, pane->files.entries[index].name);
    demand_add(demand_hash(fpath));
    pane->files.entries[index].size_wanted = 1;
    EnterCriticalSection(&g_size_lock);
    size_enqueue(pane, pane_idx, index, fpath);
    LeaveCriticalSection(&g_size_lock);
    size_pump();
}

void kick_size_jobs(Pane *pane, int pane_idx, int force) {
    {   // Dossier VIRTUEL (dans une archive .zip) : zip_scan a DEJA rempli tailles et
        // compteurs exacts ; un job disque sur un chemin virtuel echouerait puis
        // ecraserait ces valeurs a zero via consume_size_results. Rien a faire.
        char zp[1024], zi[1024];
        if (zip_split_path(pane->dir, zp, sizeof(zp), zi, sizeof(zi))) return;
    }
    pane->size_gen++;   // invalide les resultats des jobs precedents de ce panneau
    // Reglages "Calculer la taille des dossiers" (+ par type de support). L'increment de
    // size_gen ci-dessus reste FAIT : desactiver le calcul doit aussi annuler les jobs deja
    // en vol, sinon leurs resultats continueraient d'arriver apres coup.
    pane->sizes_off = !sizes_allowed(pane->dir);
    if (pane->sizes_off && !g_demand_n) return;   // coupe, et rien de demande : rien a faire

    EnterCriticalSection(&g_size_lock);
    // Abandonner les requetes EN ATTENTE de ce panneau (re-navigation -> obsoletes).
    // Les jobs deja EN VOL finiront mais leurs resultats seront jetes (gen perimee).
    int w = 0;
    for (int r = g_size_pending_head; r < g_size_pending_count; r++) {
        if (g_size_pending[r]->pane == pane_idx) { busy_add(pane_idx, -1); free(g_size_pending[r]); }
        else                                     g_size_pending[w++] = g_size_pending[r];
    }
    g_size_pending_count = w;
    g_size_pending_head = 0;

    for (int i = 0; i < pane->files.count; i++) {
        if (!pane->files.entries[i].is_dir) continue;
        char fpath[1024];
        files_path_join(fpath, sizeof(fpath), pane->dir, pane->files.entries[i].name);
        if (pane->sizes_off) {   // coupe : seuls les dossiers demandes d'un clic (size_demand)
            if (!demand_has(demand_hash(fpath))) continue;
            pane->files.entries[i].size_wanted = 1;
        }

        // Mode SIZES_KEEP : la taille a ete reportee du listing precedent (sous-dossier dont la
        // date n'a pas bouge) -- rien a recalculer. Les autres ont change : recalcul, sans cache.
        if (force == SIZES_KEEP && pane->files.entries[i].size_ready) continue;

        // Cache hit (et pas de recalcul force) -> on AFFICHE la valeur en cache IMMEDIATEMENT
        // (pas de "...", meme apres fermeture/reouverture grace a la persistance disque)...
        if (force == SIZES_NAV) {
            int cs = size_cache_find(fpath);
            if (cs >= 0) {
                pane->files.entries[i].size       = g_size_cache[cs].size;
                pane->files.entries[i].nfolders   = g_size_cache[cs].nfolders;
                pane->files.entries[i].nfiles     = g_size_cache[cs].nfiles;
                pane->files.entries[i].size_ready = 1;
            }
        }
        // ... MAIS on enfile QUAND MEME un recalcul de fond (par prudence) : si le
        // dossier a change (notamment pendant que l'app etait fermee), la valeur affichee
        // se corrige toute seule quand le job finit. Le calcul reste gentil (3 simultanes,
        // priorite background, NtQuery) et invisible (la valeur en cache est deja affichee).
        if (!size_enqueue(pane, pane_idx, i, fpath)) break;
    }
    LeaveCriticalSection(&g_size_lock);

    size_pump();
}

// Sur le thread UI : applique les tailles arrivees, chacune routee vers SON panneau. Renvoie
// un MASQUE des panneaux effectivement modifies (bit `p` = panneau p) : l'appelant peut ainsi
// re-trier ceux tries par taille (une taille qui arrive apres coup changeait l'ordre voulu mais
// laissait la ligne a sa place -> liste mal triee jusqu'a un re-tri manuel).
unsigned consume_size_results(void) {
    unsigned changed = 0;
    EnterCriticalSection(&g_size_lock);
    for (int i = 0; i < g_size_queue_count; i++) {
        SizeResult r = g_size_queue[i];
        if (r.pane < 0 || r.pane >= MAX_TABS || !g_tab_used[r.pane]) continue;
        Pane *pn = &g_tabs[r.pane];
        if (r.gen == pn->size_gen && r.index >= 0 && r.index < pn->files.count) {
            pn->files.entries[r.index].size       = r.size;
            pn->files.entries[r.index].nfolders   = r.nfolders;
            pn->files.entries[r.index].nfiles     = r.nfiles;
            pn->files.entries[r.index].size_ready = 1;
            changed |= (1u << r.pane);
            // Memoriser dans le cache (chemin reconstruit) -> re-navigation instantanee.
            char fpath[1024];
            files_path_join(fpath, sizeof(fpath), pn->dir, pn->files.entries[r.index].name);
            size_cache_put(fpath, r.size, r.nfolders, r.nfiles);
        }
    }
    g_size_queue_count = 0;
    LeaveCriticalSection(&g_size_lock);
    return changed;
}


// Init/teardown de la section critique du module (appeles par main()).
void sizes_init(void) {
    InitializeCriticalSection(&g_size_lock);
    g_size_run_ev = CreateEventW(NULL, TRUE, TRUE, NULL);   // manuel, signale : en marche
}
void sizes_shutdown(void) {
    DeleteCriticalSection(&g_size_lock);
    if (g_size_run_ev) { CloseHandle(g_size_run_ev); g_size_run_ev = NULL; }
}

void sizes_pause(int on) {
    on = on ? 1 : 0;
    if (on == g_size_paused || !g_size_run_ev) return;
    g_size_paused = on;
    if (on) ResetEvent(g_size_run_ev);
    else  { SetEvent(g_size_run_ev); size_pump(); }   // reprise : relancer ce qui attendait
    LOG("tailles: %s", on ? "en pause (recherche en cours)" : "reprise");
}
