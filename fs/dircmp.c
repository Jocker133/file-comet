// fs/dircmp.c -- comparaison de deux dossiers. Cf. dircmp.h.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dircmp.h"
#include "files.h"   // files_long_wpath

#define DC_TOL   20000000ull   // 2 s, en unites de 100 ns (FILETIME)
#define DC_PATH  32768         // chemin long ("\\?\")
#define DC_BUF   (1u << 20)
#define DC_DEPTH 256

int dircmp_verdict(unsigned long long lsize, unsigned long long lmtime, unsigned long long rsize,
                   unsigned long long rmtime, int same_content) {
    int close = (lmtime > rmtime ? lmtime - rmtime : rmtime - lmtime) <= DC_TOL;
    if (same_content == 1) return DC_SAME;
    if (same_content == -1 && lsize == rsize && close) return DC_SAME;   // non relu : taille et date font foi
    if (close) return DC_DIFF;
    return lmtime > rmtime ? DC_LEFT_NEWER : DC_RIGHT_NEWER;
}

// ---------------------------------------------------------------- listage d'un niveau

typedef struct { wchar_t *name; DWORD attr; unsigned long long size, mtime; } DcEnt;
typedef struct { DcEnt *v; int n, cap; } DcList;

static void list_free(DcList *l) { for (int i = 0; i < l->n; i++) free(l->v[i].name); free(l->v); memset(l, 0, sizeof(*l)); }

static int ent_cmp(const void *a, const void *b) {
    return CompareStringOrdinal(((const DcEnt *)a)->name, -1, ((const DcEnt *)b)->name, -1, TRUE) - CSTR_EQUAL;
}

static unsigned long long ft64(FILETIME f) { return ((unsigned long long)f.dwHighDateTime << 32) | f.dwLowDateTime; }

// Contenu de `dir` (longueur `dl` dans un tampon de DC_PATH), trie. 0 = illisible.
static int list_dir(wchar_t *dir, size_t dl, DcList *l) {
    memset(l, 0, sizeof(*l));
    if (dl + 3 >= DC_PATH) return 0;
    wcscpy_s(dir + dl, DC_PATH - dl, L"\\*");
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW(dir, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
    dir[dl] = 0;
    if (h == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND;   // dossier vide
    int ok = 1;
    do {
        if (fd.cFileName[0] == L'.' && (!fd.cFileName[1] || (fd.cFileName[1] == L'.' && !fd.cFileName[2]))) continue;
        if (l->n == l->cap) {
            int nc = l->cap ? l->cap * 2 : 64;
            DcEnt *nv = (DcEnt *)realloc(l->v, sizeof(DcEnt) * (size_t)nc);
            if (!nv) { ok = 0; break; }
            l->v = nv; l->cap = nc;
        }
        DcEnt *e = &l->v[l->n];
        e->name = _wcsdup(fd.cFileName);
        if (!e->name) { ok = 0; break; }
        e->attr = fd.dwFileAttributes;
        e->size = ((unsigned long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
        e->mtime = ft64(fd.ftLastWriteTime);
        l->n++;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    if (!ok) { list_free(l); return 0; }
    if (l->n > 1) qsort(l->v, (size_t)l->n, sizeof(DcEnt), ent_cmp);
    return 1;
}

// ---------------------------------------------------------------- parcours commun

typedef struct {
    const DcOptions *o;
    DcResult        *r;
    wchar_t         *L, *R;        // chemins courants
    unsigned char   *b1, *b2;      // relecture du contenu
    ULONGLONG        last;
    int              oom;
} Dc;

static int dc_stop(Dc *c) { return c->o->cancel && *c->o->cancel; }

static void dc_tick(Dc *c) {
    ULONGLONG now = GetTickCount64();
    if (c->o->tick && now - c->last >= 100) { c->last = now; c->o->tick(c->o->tick_ctx, c->r->files, c->r->bytes); }
}

static int dc_row(Dc *c, const char *rel, int is_dir, int depth) {
    DcResult *r = c->r;
    size_t l = strlen(rel) + 1;
    if (r->n == r->cap) {
        int nc = r->cap ? r->cap * 2 : 256;
        DcRow *nv = (DcRow *)realloc(r->rows, sizeof(DcRow) * (size_t)nc);
        if (!nv) { c->oom = 1; return -1; }
        r->rows = nv; r->cap = nc;
    }
    if (r->nn + l > r->ncap) {
        size_t nc = r->ncap ? r->ncap * 2 : 65536;
        while (nc < r->nn + l) nc *= 2;
        char *nb = (char *)realloc(r->names, nc);
        if (!nb) { c->oom = 1; return -1; }
        r->names = nb; r->ncap = nc;
    }
    DcRow *w = &r->rows[r->n];
    memset(w, 0, sizeof(*w));
    w->rel = r->nn;
    memcpy(r->names + r->nn, rel, l);
    r->nn += l;
    w->is_dir = (unsigned char)is_dir;
    w->depth = (unsigned short)depth;
    return r->n++;
}

// Taille totale et nombre d'elements d'un dossier present d'un seul cote.
static void dc_total(Dc *c, wchar_t *dir, size_t dl, int depth, unsigned long long *size, unsigned *items) {
    if (depth > DC_DEPTH || dc_stop(c)) return;
    DcList l;
    if (!list_dir(dir, dl, &l)) return;
    for (int i = 0; i < l.n && !dc_stop(c); i++) {
        (*items)++;
        if (!(l.v[i].attr & FILE_ATTRIBUTE_DIRECTORY)) { *size += l.v[i].size; c->r->files++; continue; }
        if (l.v[i].attr & FILE_ATTRIBUTE_REPARSE_POINT) continue;
        size_t nl = wcslen(l.v[i].name);
        if (dl + 1 + nl >= DC_PATH) continue;
        dir[dl] = L'\\';
        wcscpy_s(dir + dl + 1, DC_PATH - dl - 1, l.v[i].name);
        dc_total(c, dir, dl + 1 + nl, depth + 1, size, items);
        dir[dl] = 0;
    }
    list_free(&l);
    dc_tick(c);
}

// Meme contenu ? 1 oui, 0 non, -1 illisible (ou abandon).
static int dc_same_content(Dc *c, const wchar_t *a, const wchar_t *b) {
    HANDLE ha = CreateFileW(a, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    HANDLE hb = CreateFileW(b, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    int r = (ha == INVALID_HANDLE_VALUE || hb == INVALID_HANDLE_VALUE) ? -1 : 1;
    while (r == 1) {
        if (dc_stop(c)) { r = -1; break; }
        DWORD na = 0, nb = 0;
        if (!ReadFile(ha, c->b1, DC_BUF, &na, NULL) || !ReadFile(hb, c->b2, DC_BUF, &nb, NULL)) { r = -1; break; }
        if (na != nb || memcmp(c->b1, c->b2, na) != 0) { r = 0; break; }
        c->r->bytes += (unsigned long long)na * 2;
        dc_tick(c);
        if (!na) break;
    }
    if (ha != INVALID_HANDLE_VALUE) CloseHandle(ha);
    if (hb != INVALID_HANDLE_VALUE) CloseHandle(hb);
    return r;
}

static size_t dc_push_name(wchar_t *p, size_t pl, const wchar_t *name) {
    size_t nl = wcslen(name);
    if (pl + 1 + nl >= DC_PATH) return 0;
    p[pl] = L'\\';
    wcscpy_s(p + pl + 1, DC_PATH - pl - 1, name);
    return pl + 1 + nl;
}

// Un niveau des deux cotes. 0 = identique, 1 = quelque chose differe, 2 = illisible, -1 = abandon.
static int dc_level(Dc *c, size_t ll, size_t rl, const char *rel, int depth) {
    DcList a, b;
    int oka = list_dir(c->L, ll, &a), okb = list_dir(c->R, rl, &b);
    if (!oka || !okb) { list_free(&a); list_free(&b); return 2; }
    int i = 0, j = 0, differs = 0;
    char *crel = (char *)malloc(DC_PATH * 3);
    if (!crel) { c->oom = 1; list_free(&a); list_free(&b); return -1; }
    while ((i < a.n || j < b.n) && !c->oom) {
        if (dc_stop(c)) { differs = -1; break; }
        int k = i >= a.n ? 1 : j >= b.n ? -1 : CompareStringOrdinal(a.v[i].name, -1, b.v[j].name, -1, TRUE) - CSTR_EQUAL;
        DcEnt *x = k <= 0 ? &a.v[i] : NULL, *y = k >= 0 ? &b.v[j] : NULL;
        const wchar_t *nm = x ? x->name : y->name;
        int at = rel[0] ? snprintf(crel, DC_PATH * 3, "%s\\", rel) : 0;
        if (WideCharToMultiByte(CP_UTF8, 0, nm, -1, crel + at, DC_PATH * 3 - at, NULL, NULL) <= 0) crel[at] = 0;
        size_t nll = x ? dc_push_name(c->L, ll, nm) : 0, nrl = y ? dc_push_name(c->R, rl, nm) : 0;
        int xd = x && (x->attr & FILE_ATTRIBUTE_DIRECTORY), yd = y && (y->attr & FILE_ATTRIBUTE_DIRECTORY);
        int row;
        if ((x && !nll) || (y && !nrl)) {                       // chemin trop long
            row = dc_row(c, crel, xd || yd, depth);
            if (row >= 0) c->r->rows[row].state = DC_ERROR;
            differs = 1; c->r->ndiff++;
        } else if (x && y && xd && yd) {
            row = dc_row(c, crel, 1, depth);
            int st = DC_SAME;
            if (!((x->attr | y->attr) & FILE_ATTRIBUTE_REPARSE_POINT) && depth < DC_DEPTH) {
                int d = dc_level(c, nll, nrl, crel, depth + 1);
                if (d < 0) { differs = -1; }
                st = d == 2 ? DC_ERROR : d == 1 ? DC_DIFF : DC_SAME;
                if (d == 2) c->r->ndiff++;
            }
            if (row >= 0) { DcRow *w = &c->r->rows[row]; w->state = (unsigned char)st; w->lmtime = x->mtime; w->rmtime = y->mtime; w->ldir = w->rdir = 1; }
            if (st != DC_SAME) differs = differs < 0 ? differs : 1;
        } else if (x && y && xd != yd) {
            row = dc_row(c, crel, 0, depth);
            if (row >= 0) {
                DcRow *w = &c->r->rows[row];
                w->state = DC_KIND;
                w->ldir = (unsigned char)xd; w->rdir = (unsigned char)yd;
                w->lsize = xd ? 0 : x->size; w->rsize = yd ? 0 : y->size;
                w->lmtime = x->mtime; w->rmtime = y->mtime;
            }
            differs = 1; c->r->ndiff++;
        } else if (x && y) {
            c->r->files += 2;
            int same = -1;
            if (c->o->content && x->size == y->size) same = x->size ? dc_same_content(c, c->L, c->R) : 1;
            int st = (c->o->content && x->size == y->size && same < 0) ? DC_ERROR
                   : dircmp_verdict(x->size, x->mtime, y->size, y->mtime, same);
            if (dc_stop(c)) { differs = -1; break; }
            row = dc_row(c, crel, 0, depth);
            if (row >= 0) {
                DcRow *w = &c->r->rows[row];
                w->state = (unsigned char)st;
                w->lsize = x->size; w->rsize = y->size; w->lmtime = x->mtime; w->rmtime = y->mtime;
            }
            if (st != DC_SAME) { differs = 1; c->r->ndiff++; }
        } else {
            const DcEnt *e = x ? x : y;
            int isd = (e->attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
            unsigned long long sz = isd ? 0 : e->size;
            unsigned items = 0;
            if (isd && !(e->attr & FILE_ATTRIBUTE_REPARSE_POINT)) dc_total(c, x ? c->L : c->R, x ? nll : nrl, depth + 1, &sz, &items);
            else c->r->files++;
            row = dc_row(c, crel, isd, depth);
            if (row >= 0) {
                DcRow *w = &c->r->rows[row];
                w->state = x ? DC_LEFT_ONLY : DC_RIGHT_ONLY;
                if (x) w->ldir = (unsigned char)isd; else w->rdir = (unsigned char)isd;
                if (x) { w->lsize = sz; w->lmtime = e->mtime; w->litems = items; }
                else   { w->rsize = sz; w->rmtime = e->mtime; w->ritems = items; }
            }
            differs = 1; c->r->ndiff++;
        }
        c->L[ll] = 0; c->R[rl] = 0;
        if (differs < 0) break;
        if (x) i++;
        if (y) j++;
        dc_tick(c);
    }
    free(crel);
    list_free(&a); list_free(&b);
    return c->oom ? -1 : differs;
}

int dircmp_run(const char *left, const char *right, const DcOptions *o, DcResult *out) {
    memset(out, 0, sizeof(*out));
    Dc c;
    memset(&c, 0, sizeof(c));
    c.o = o; c.r = out;
    c.L = (wchar_t *)malloc(sizeof(wchar_t) * DC_PATH);
    c.R = (wchar_t *)malloc(sizeof(wchar_t) * DC_PATH);
    c.b1 = (unsigned char *)malloc(DC_BUF);
    c.b2 = (unsigned char *)malloc(DC_BUF);
    int ok = 0;
    if (c.L && c.R && c.b1 && c.b2) {
        int ll = files_long_wpath(left, c.L, DC_PATH), rl = files_long_wpath(right, c.R, DC_PATH);
        // Sans separateur final ("C:\" -> "\\?\C:") : chaque niveau ajoute "\nom".
        while (ll > 0 && c.L[ll - 1] == L'\\') c.L[--ll] = 0;
        while (rl > 0 && c.R[rl - 1] == L'\\') c.R[--rl] = 0;
        DWORD la = ll > 0 ? GetFileAttributesW(c.L) : INVALID_FILE_ATTRIBUTES;
        DWORD ra = rl > 0 ? GetFileAttributesW(c.R) : INVALID_FILE_ATTRIBUTES;
        // Une racine de lecteur ("\\?\C:") n'a pas d'attributs sans son separateur.
        if (la == INVALID_FILE_ATTRIBUTES && ll > 0) { c.L[ll] = L'\\'; c.L[ll + 1] = 0; la = GetFileAttributesW(c.L); c.L[ll] = 0; }
        if (ra == INVALID_FILE_ATTRIBUTES && rl > 0) { c.R[rl] = L'\\'; c.R[rl + 1] = 0; ra = GetFileAttributesW(c.R); c.R[rl] = 0; }
        if (la != INVALID_FILE_ATTRIBUTES && ra != INVALID_FILE_ATTRIBUTES &&
            (la & FILE_ATTRIBUTE_DIRECTORY) && (ra & FILE_ATTRIBUTE_DIRECTORY)) {
            int d = dc_level(&c, (size_t)ll, (size_t)rl, "", 0);
            ok = d >= 0 && d != 2;
        }
    }
    if (o->tick) o->tick(o->tick_ctx, out->files, out->bytes);
    free(c.L); free(c.R); free(c.b1); free(c.b2);
    if (!ok) { dircmp_free(out); return 0; }
    return 1;
}

void dircmp_free(DcResult *r) {
    free(r->rows); free(r->names);
    memset(r, 0, sizeof(*r));
}
