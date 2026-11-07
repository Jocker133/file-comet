// fs/grepset.c -- l'ensemble de fichiers d'une recherche dans le contenu. Voir grepset.h.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "grepset.h"
#include "files.h"   // files_long_wpath, files_path_join

void grepset_init(GrepSet *s) {
    memset(s, 0, sizeof(*s));
    s->strs  = arena_create((size_t)1 << 30);                       // reserve : rien de commis
    s->files = arena_create((size_t)GREPSET_MAX * sizeof(GrepSetFile));
    s->f = (GrepSetFile *)s->files.base;
}

void grepset_free(GrepSet *s) {
    if (s->strs.base)  arena_destroy(&s->strs);
    if (s->files.base) arena_destroy(&s->files);
    memset(s, 0, sizeof(*s));
}

void grepset_seal(GrepSet *s) { MemoryBarrier(); s->complete = 1; }

static int push_str(GrepSet *s, const char *str) {
    size_t len = strlen(str) + 1;
    char *p = (char *)arena_push(&s->strs, len, 1);
    memcpy(p, str, len);
    return (int)(p - (char *)s->strs.base);
}

static int push_file(GrepSet *s, int dir_off, const char *name, unsigned long long size, unsigned long long mtime) {
    if (s->n >= GREPSET_MAX) { s->truncated = 1; return 0; }
    GrepSetFile *f = arena_push_struct(&s->files, GrepSetFile);
    f->name_off = push_str(s, name);
    f->dir_off  = dir_off;
    f->size     = size;
    f->mtime    = mtime;
    MemoryBarrier();   // l'entree entiere avant le compte : un lecteur ne voit jamais une moitie
    s->n = s->n + 1;
    return 1;
}

int grepset_add(GrepSet *s, const char *dir, const char *name, unsigned long long size, unsigned long long mtime) {
    if (s->n >= GREPSET_MAX) { s->truncated = 1; return 0; }
    return push_file(s, push_str(s, dir), name, size, mtime);
}

// ------------------------------------------------------------------------------------------------
// Le parcours, a PLUSIEURS. Lister un disque entier est borne par le disque, pas par le
// processeur : un seul thread attend le disque a chaque dossier, huit en font attendre huit a la
// fois -- mesure sur C:\ (2,1 M de fichiers, 439 000 dossiers) : 92 s seul, 20 s a huit. Les
// marcheurs partagent une FILE de
// dossiers (des chaines bout a bout dans une arene, un curseur de lecture) : chacun en prend un,
// le liste dans ses tampons a lui, pousse ses fichiers d'un coup sous le verrou, puis enfile
// ses sous-dossiers. Les fichiers d'un dossier precedent donc toujours ceux de ses enfants, et
// l'ensemble reste lisible pendant qu'il grandit : `n` n'avance que sous le verrou, apres
// l'entree ecrite.

#define WALKERS_MAX 8

typedef struct Walk {
    GrepSet *s;
    int      recursive;
    const char *skip;            // dossiers a ne pas ouvrir (masque de noms), NULL = aucun
    const char *skip_files;      // fichiers a ne pas retenir (masque de noms), NULL = aucun
    const char *keep_files;      // les seuls fichiers a retenir, NULL = tous
    int    (*aborted)(void *); void *ctx;
    CRITICAL_SECTION   lock;
    CONDITION_VARIABLE cv;
    Arena    q; size_t head;     // la file de dossiers
    int      active;             // marcheurs en train de lister : ils peuvent encore en produire
    int      abort;
} Walk;

// Tampons d'UN marcheur : les fichiers du dossier en cours, ses sous-dossiers, reutilises.
typedef struct Local {
    char   *names; size_t nlen, ncap;              // noms bout a bout
    unsigned long long *sizes, *mtimes; int count, cap;
    char   *subs;  size_t slen, scap;              // sous-dossiers (chemins complets) bout a bout
    int     nsubs;
} Local;

static int local_reserve(char **buf, size_t *cap, size_t need) {
    if (need <= *cap) return 1;
    size_t nc = *cap ? *cap : 4096;
    while (nc < need) nc *= 2;
    char *nb = (char *)realloc(*buf, nc);
    if (!nb) return 0;
    *buf = nb; *cap = nc;
    return 1;
}

static void queue_push(Walk *w, const char *path) {
    size_t len = strlen(path) + 1;
    char *p = (char *)arena_push(&w->q, len, 1);
    memcpy(p, path, len);
}

// Liste `dir` dans les tampons locaux, publie ses fichiers, enfile ses sous-dossiers.
static void walk_dir(Walk *w, Local *lc, const char *dir) {
    GrepSet *s = w->s;
    wchar_t wp[1024 + 8];
    int wl = files_long_wpath(dir, wp, 1024);
    if (wl <= 0) return;
    if (wp[wl - 1] != L'\\') wp[wl++] = L'\\';
    wp[wl++] = L'*'; wp[wl] = 0;

    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW(wp, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL,
                                FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) return;   // refuse ou disparu : on continue ailleurs
    lc->nlen = 0; lc->count = 0; lc->slen = 0; lc->nsubs = 0;
    char name[768], child[1024];
    do {
        if (w->aborted && w->aborted(w->ctx)) { w->abort = 1; break; }
        if (fd.cFileName[0] == L'.' &&
            (fd.cFileName[1] == 0 || (fd.cFileName[1] == L'.' && fd.cFileName[2] == 0))) continue;
        if (WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, name, sizeof(name), NULL, NULL) <= 0) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (w->recursive && !(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
                !(w->skip && w->skip[0] && grepset_mask_match(name, w->skip))) {
                files_path_join(child, sizeof(child), dir, name);
                size_t cl = strlen(child) + 1;
                if (local_reserve(&lc->subs, &lc->scap, lc->slen + cl)) { memcpy(lc->subs + lc->slen, child, cl); lc->slen += cl; lc->nsubs++; }
            }
            continue;
        }
        // Un fichier EN LIGNE SEULEMENT (cloud) : le lire le telechargerait, et une recherche
        // dans un dossier synchronise rapatrierait tout le compte. Il n'entre pas dans l'ensemble.
        if (fd.dwFileAttributes & (0x00400000u | 0x00001000u)) continue;   // RECALL_ON_DATA_ACCESS, OFFLINE
        // Un type de fichier qu'aucune recherche de texte ne lit (images, archives...) n'entre
        // pas dans l'ensemble : il n'occupe ni memoire ni passe.
        if (w->skip_files && w->skip_files[0] && grepset_mask_match(name, w->skip_files)) continue;
        if (w->keep_files && !(w->keep_files[0] && grepset_mask_match(name, w->keep_files))) continue;
        size_t nl = strlen(name) + 1;
        if (!local_reserve(&lc->names, &lc->ncap, lc->nlen + nl)) break;
        if (lc->count == lc->cap) {
            int nc = lc->cap ? lc->cap * 2 : 256;
            unsigned long long *ns = (unsigned long long *)realloc(lc->sizes, sizeof(unsigned long long) * (size_t)nc);
            unsigned long long *nm = (unsigned long long *)realloc(lc->mtimes, sizeof(unsigned long long) * (size_t)nc);
            if (ns) lc->sizes = ns;
            if (nm) lc->mtimes = nm;
            if (!ns || !nm) break;
            lc->cap = nc;
        }
        memcpy(lc->names + lc->nlen, name, nl); lc->nlen += nl;
        lc->sizes[lc->count]  = ((unsigned long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
        lc->mtimes[lc->count] = ((unsigned long long)fd.ftLastWriteTime.dwHighDateTime << 32) | fd.ftLastWriteTime.dwLowDateTime;
        lc->count++;
    } while (FindNextFileW(h, &fd));
    FindClose(h);

    EnterCriticalSection(&w->lock);
    s->dirs++;
    if (lc->count > 0 && !s->truncated) {
        int dir_off = push_str(s, dir);
        const char *p = lc->names;
        for (int i = 0; i < lc->count; i++) {
            if (!push_file(s, dir_off, p, lc->sizes[i], lc->mtimes[i])) { w->abort = 1; break; }   // plein : fin
            p += strlen(p) + 1;
        }
    }
    if (!w->abort) {
        const char *p = lc->subs;
        for (int i = 0; i < lc->nsubs; i++) { queue_push(w, p); p += strlen(p) + 1; }
        if (lc->nsubs > 0) WakeAllConditionVariable(&w->cv);
    }
    LeaveCriticalSection(&w->lock);
}

static void walker_loop(Walk *w) {
    Local lc; memset(&lc, 0, sizeof(lc));
    char dir[1024];
    for (;;) {
        EnterCriticalSection(&w->lock);
        while (w->head >= w->q.pos && w->active > 0 && !w->abort)
            SleepConditionVariableCS(&w->cv, &w->lock, INFINITE);
        if (w->head >= w->q.pos || w->abort) { LeaveCriticalSection(&w->lock); break; }   // vide, et plus personne pour la remplir
        const char *d = (const char *)w->q.base + w->head;
        snprintf(dir, sizeof(dir), "%s", d);
        w->head += strlen(d) + 1;
        w->active++;
        LeaveCriticalSection(&w->lock);

        walk_dir(w, &lc, dir);

        EnterCriticalSection(&w->lock);
        w->active--;
        if (w->active == 0 || w->abort) WakeAllConditionVariable(&w->cv);   // fin possible : que chacun la constate
        LeaveCriticalSection(&w->lock);
    }
    free(lc.names); free(lc.sizes); free(lc.mtimes); free(lc.subs);
}

// Les marcheurs aussi passent en arriere-plan : lister un disque entier est une charge de
// disque comme une autre, et l'utilisateur n'a pas a attendre derriere elle (cf. grepsearch.c).
static DWORD WINAPI walker_thread(LPVOID arg) {
    int bg = SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);
    walker_loop((Walk *)arg);
    if (bg) SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_END);
    return 0;
}

int grepset_walk(GrepSet *s, const char *dir, int recursive, int (*aborted)(void *), void *ctx,
                 const char *skip_dirs, const char *skip_files, const char *keep_files) {
    Walk w; memset(&w, 0, sizeof(w));
    w.s = s; w.recursive = recursive; w.aborted = aborted; w.ctx = ctx; w.skip = skip_dirs;
    w.skip_files = skip_files; w.keep_files = keep_files;
    InitializeCriticalSection(&w.lock);
    InitializeConditionVariable(&w.cv);
    w.q = arena_create((size_t)256 << 20);
    queue_push(&w, dir);

    int walkers = 1;
    if (recursive) {
        SYSTEM_INFO si; GetSystemInfo(&si);
        walkers = (int)si.dwNumberOfProcessors;
        if (walkers > WALKERS_MAX) walkers = WALKERS_MAX;
        if (walkers < 1) walkers = 1;
    }
    HANDLE th[WALKERS_MAX]; int nth = 0;
    for (int i = 1; i < walkers; i++) {
        HANDLE t = CreateThread(NULL, 0, walker_thread, &w, 0, NULL);
        if (t) th[nth++] = t;
    }
    int bg = SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);
    walker_loop(&w);   // le thread appelant marche aussi
    if (bg) SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_END);
    if (nth > 0) WaitForMultipleObjects((DWORD)nth, th, TRUE, INFINITE);
    for (int i = 0; i < nth; i++) CloseHandle(th[i]);

    arena_destroy(&w.q);
    DeleteCriticalSection(&w.lock);
    return !w.abort || s->truncated;   // plein n'est pas un abandon : le parcours a fait son travail
}

// ------------------------------------------------------------------------------------------------
// Masque de noms.

static int lower_ascii(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

// Un motif contre un nom, sans retour arriere exponentiel : le classique a deux curseurs, ou
// l'on memorise la derniere etoile et l'on y revient d'un cran quand la suite echoue.
static int pat_match(const char *name, const char *p, const char *pend) {
    const char *n = name, *star = NULL, *nstar = NULL;
    while (*n) {
        if (p < pend && *p == '*')        { star = ++p; nstar = n; continue; }
        if (p < pend && (*p == '?' || lower_ascii((unsigned char)*p) == lower_ascii((unsigned char)*n))) { p++; n++; continue; }
        if (star)                          { p = star; n = ++nstar; continue; }
        return 0;
    }
    while (p < pend && *p == '*') p++;
    return p == pend;
}

int grepset_mask_match(const char *name, const char *mask) {
    if (!mask) return 1;
    // Des virgules dans le masque : elles seules separent, et un motif peut contenir des espaces
    // ("System Volume Information", "Program Files"). Sans virgule, les espaces separent.
    int comma = strchr(mask, ',') != NULL || strchr(mask, ';') != NULL;
    const char *p = mask;
    int any = 0;
    for (;;) {
        while (*p == ' ' || *p == ',' || *p == ';' || *p == '\t') p++;
        if (!*p) break;
        const char *e = p;
        if (comma) { while (*e && *e != ',' && *e != ';') e++; }
        else       { while (*e && *e != ' ' && *e != '\t') e++; }
        const char *t = e;
        while (t > p && (t[-1] == ' ' || t[-1] == '\t')) t--;   // espaces de fin d'un motif
        any = 1;
        if (pat_match(name, p, t)) return 1;
        p = e;
    }
    return !any;   // masque vide (ou fait de separateurs) : tout passe
}
