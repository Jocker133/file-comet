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

static int push_file(GrepSet *s, int dir_off, const char *name, unsigned long long size) {
    if (s->n >= GREPSET_MAX) { s->truncated = 1; return 0; }
    GrepSetFile *f = arena_push_struct(&s->files, GrepSetFile);
    f->name_off = push_str(s, name);
    f->dir_off  = dir_off;
    f->size     = size;
    MemoryBarrier();   // l'entree entiere avant le compte : un lecteur ne voit jamais une moitie
    s->n = s->n + 1;
    return 1;
}

int grepset_add(GrepSet *s, const char *dir, const char *name, unsigned long long size) {
    if (s->n >= GREPSET_MAX) { s->truncated = 1; return 0; }
    return push_file(s, push_str(s, dir), name, size);
}

// File d'attente des dossiers a parcourir : des chaines UTF-8 posees bout a bout dans une arene,
// et un curseur de lecture. Le parcours d'un dossier y pousse ses enfants ; on lit jusqu'a la fin.
typedef struct DirQueue { Arena a; size_t head; } DirQueue;

static void queue_push(DirQueue *q, const char *path) {
    size_t len = strlen(path) + 1;
    char *p = (char *)arena_push(&q->a, len, 1);
    memcpy(p, path, len);
}

static int walk_one(GrepSet *s, DirQueue *q, const char *dir, int recursive,
                    int (*aborted)(void *), void *ctx) {
    wchar_t w[1024 + 8];
    int wl = files_long_wpath(dir, w, 1024);
    if (wl <= 0) return 1;
    if (w[wl - 1] != L'\\') w[wl++] = L'\\';
    w[wl++] = L'*'; w[wl] = 0;

    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW(w, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL,
                                FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) return 1;   // refuse ou disparu : on continue ailleurs
    s->dirs++;
    int dir_off = -1;   // pose au premier fichier seulement : un dossier sans fichier ne coute rien
    char name[768], child[1024];
    do {
        if (aborted && aborted(ctx)) { FindClose(h); return 0; }
        if (fd.cFileName[0] == L'.' &&
            (fd.cFileName[1] == 0 || (fd.cFileName[1] == L'.' && fd.cFileName[2] == 0))) continue;
        if (WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, name, sizeof(name), NULL, NULL) <= 0) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (recursive && !(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
                files_path_join(child, sizeof(child), dir, name);
                queue_push(q, child);
            }
            continue;
        }
        if (dir_off < 0) dir_off = push_str(s, dir);
        unsigned long long size = ((unsigned long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
        if (!push_file(s, dir_off, name, size)) { FindClose(h); return 1; }   // plein : fin
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return 1;
}

int grepset_walk(GrepSet *s, const char *dir, int recursive, int (*aborted)(void *), void *ctx) {
    DirQueue q; q.a = arena_create((size_t)256 << 20); q.head = 0;
    queue_push(&q, dir);
    int ok = 1;
    while (q.head < q.a.pos && ok && !s->truncated) {
        const char *d = (const char *)q.a.base + q.head;
        q.head += strlen(d) + 1;
        ok = walk_one(s, &q, d, recursive, aborted, ctx);
    }
    arena_destroy(&q.a);
    return ok;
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
    const char *p = mask;
    int any = 0;
    for (;;) {
        while (*p == ' ' || *p == ',' || *p == ';' || *p == '\t') p++;
        if (!*p) break;
        const char *e = p;
        while (*e && *e != ' ' && *e != ',' && *e != ';' && *e != '\t') e++;
        any = 1;
        if (pat_match(name, p, e)) return 1;
        p = e;
    }
    return !any;   // masque vide (ou fait de separateurs) : tout passe
}
