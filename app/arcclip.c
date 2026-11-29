// app/arcclip.c -- elements d'archive vers les autres applications. Cf. arcclip.h.
//
// Publication : FileGroupDescriptorW (la liste, dossiers avant leur contenu) + FileContents (un
// IStream par fichier, a la demande). Les flux vivent dans l'appartement MULTITHREAD : la cible
// les lit depuis son fil de copie, et ses lectures arrivent chez nous sur des fils RPC -- jamais
// sur le fil de l'interface, qui reste libre pendant qu'une grosse extraction s'ecoule. L'objet
// lui-meme reste sur le fil de l'interface (le presse-papier l'exige) et n'y fait que du rapide.
//
// Couper : effet prefere DEPLACER. Une cible qui ne sait que copier un fichier virtuel le dit
// apres coup (Paste Succeeded = deplacer) : c'est la que les elements quittent l'archive.
//
// Pour nous-memes, un format prive porte les chemins : un collage dans File Comet reprend son
// chemin habituel (extraction, copie d'archive a archive), sans passer par les flux.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <ole2.h>
#include <shlobj.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wctype.h>
#include "arcclip.h"
#include "zipfmt.h"
#include "zipwrite.h"     // zipw_name_safe : les noms d'une archive ne sont pas surs
#include "pullstream.h"
#include "zipops.h"
#include "fileops.h"
#include "files.h"        // files_long_wpath
#include "app.h"          // app_toast, g_hwnd
#include "ui_frame.h"     // g_dirty
#include "i18n.h"

#ifndef FD_UNICODE
#define FD_UNICODE 0x80000000
#endif

static CLIPFORMAT s_cf_fgd, s_cf_contents, s_cf_pref, s_cf_priv, s_cf_pasted, s_cf_performed;

static void ac_formats(void) {
    if (s_cf_fgd) return;
    s_cf_fgd      = (CLIPFORMAT)RegisterClipboardFormatW(L"FileGroupDescriptorW");
    s_cf_contents = (CLIPFORMAT)RegisterClipboardFormatW(L"FileContents");
    s_cf_pref     = (CLIPFORMAT)RegisterClipboardFormatW(L"Preferred DropEffect");
    s_cf_priv     = (CLIPFORMAT)RegisterClipboardFormatW(FOP_CF_ARCHIVE_ITEMS);
    s_cf_pasted   = (CLIPFORMAT)RegisterClipboardFormatW(L"Paste Succeeded");
    s_cf_performed = (CLIPFORMAT)RegisterClipboardFormatW(L"Performed DropEffect");
}

// ============================== L'archive, partagee par les flux ==============================
// Une seule ouverture pour tout le lot : un .tar.gz ou un bloc solide de 7z se lit alors d'un
// bout a l'autre, au lieu de repartir du debut pour chaque fichier. Ouverte tant qu'un flux la
// lit, refermee ensuite (rien ne garde le fichier ouvert pendant que le presse-papier attend).
typedef struct {
    volatile LONG    refs;
    volatile LONG    readers;   // flux en cours de lecture
    CRITICAL_SECTION lock;      // tenu pendant une extraction
    char             zip[1024];
    ZipArchive       za;
    int              open;
} ArcSrc;

static ArcSrc *arcsrc_new(const char *zip) {
    ArcSrc *a = (ArcSrc *)calloc(1, sizeof(ArcSrc));
    if (!a) return NULL;
    a->refs = 1;
    InitializeCriticalSection(&a->lock);
    snprintf(a->zip, sizeof(a->zip), "%s", zip);
    return a;
}
static void arcsrc_unref(ArcSrc *a) {
    if (!a || InterlockedDecrement(&a->refs)) return;
    if (a->open) zip_close(&a->za);
    DeleteCriticalSection(&a->lock);
    free(a);
}
static void arcsrc_reader_done(ArcSrc *a) {
    if (InterlockedDecrement(&a->readers)) return;
    EnterCriticalSection(&a->lock);
    if (a->open && !a->readers) { zip_close(&a->za); a->open = 0; }
    LeaveCriticalSection(&a->lock);
}

// ============================== Les elements publies ==============================

typedef struct {
    wchar_t            rel[MAX_PATH];   // nom publie, relatif ("dossier\a.txt")
    char              *src;             // nom DANS l'archive, ou chemin disque ; NULL = dossier
    int                disk, dir, idx;  // fichier du disque ? dossier ? indice dans l'archive
    unsigned long long size, mtime;     // mtime : FILETIME 64 bits, 0 = inconnue
} AcItem;

typedef struct {
    AcItem   *v;
    int       n, cap, skipped;
    int      *ht;                       // dossiers deja publies (indice dans v, -1 = libre)
    unsigned  hcap;
} AcList;

static unsigned ac_hash(const wchar_t *s) {
    unsigned h = 2166136261u;
    for (; *s; s++) h = (h ^ (unsigned)towlower(*s)) * 16777619u;
    return h;
}
static int ac_find_dir(const AcList *l, const wchar_t *rel) {
    if (!l->hcap) return -1;
    for (unsigned s = ac_hash(rel) & (l->hcap - 1); l->ht[s] >= 0; s = (s + 1) & (l->hcap - 1))
        if (_wcsicmp(l->v[l->ht[s]].rel, rel) == 0) return l->ht[s];
    return -1;
}
static int ac_push(AcList *l, const wchar_t *rel, const char *src, int disk, int dir, int idx,
                   unsigned long long size, unsigned long long mtime) {
    if (l->n == l->cap) {
        int nc = l->cap ? l->cap * 2 : 64;
        AcItem *nv = (AcItem *)realloc(l->v, sizeof(AcItem) * (size_t)nc);
        if (!nv) return 0;
        l->v = nv; l->cap = nc;
    }
    if (dir && (unsigned)(l->n + 1) * 2 > l->hcap) {   // table des dossiers : moitie pleine au plus
        unsigned nc = l->hcap ? l->hcap * 2 : 64;
        int *nh = (int *)malloc(sizeof(int) * nc);
        if (!nh) return 0;
        for (unsigned k = 0; k < nc; k++) nh[k] = -1;
        for (unsigned k = 0; k < l->hcap; k++) {
            if (l->ht[k] < 0) continue;
            unsigned s = ac_hash(l->v[l->ht[k]].rel) & (nc - 1);
            while (nh[s] >= 0) s = (s + 1) & (nc - 1);
            nh[s] = l->ht[k];
        }
        free(l->ht);
        l->ht = nh; l->hcap = nc;
    }
    AcItem *it = &l->v[l->n];
    memset(it, 0, sizeof(*it));
    wcscpy_s(it->rel, MAX_PATH, rel);
    it->src = src ? _strdup(src) : NULL;
    if (src && !it->src) return 0;
    it->disk = disk; it->dir = dir; it->idx = idx; it->size = size; it->mtime = mtime;
    if (dir) {
        unsigned s = ac_hash(rel) & (l->hcap - 1);
        while (l->ht[s] >= 0) s = (s + 1) & (l->hcap - 1);
        l->ht[s] = l->n;
    }
    l->n++;
    return 1;
}
// Les dossiers qui contiennent `rel`, publies avant lui (la cible cree ce qu'elle lit dans l'ordre).
static void ac_parents(AcList *l, const wchar_t *rel) {
    wchar_t p[MAX_PATH];
    wcscpy_s(p, MAX_PATH, rel);
    for (wchar_t *q = p; *q; q++) {
        if (*q != L'\\') continue;
        *q = 0;
        if (ac_find_dir(l, p) < 0) ac_push(l, p, NULL, 0, 1, -1, 0, 0);
        *q = L'\\';
    }
}
static void ac_free(AcList *l) {
    for (int i = 0; i < l->n; i++) free(l->v[i].src);
    free(l->v); free(l->ht);
    memset(l, 0, sizeof(*l));
}

// Chemin relatif UTF-8 ('/') -> nom publie. 0 = a ecarter : un composant dangereux ("..", "C:",
// "CON"...) ecrirait hors du dossier vise ou ailleurs que prevu ; trop long pour la cible.
static int ac_rel(const char *rel8, wchar_t *out) {
    for (const char *c = rel8;;) {
        const char *sl = strchr(c, '/');
        size_t l = sl ? (size_t)(sl - c) : strlen(c);
        if (!zipw_name_safe(c, l)) return 0;
        if (!sl) break;
        c = sl + 1;
    }
    if (MultiByteToWideChar(CP_UTF8, 0, rel8, -1, out, MAX_PATH) <= 0) return 0;
    for (wchar_t *q = out; *q; q++) if (*q == L'/') *q = L'\\';
    return 1;
}

static const char *ac_leaf(const char *p) {
    const char *l = p;
    for (const char *q = p; *q; q++) if ((*q == '\\' || *q == '/') && q[1]) l = q + 1;
    return l;
}

// Un element (fichier ou dossier) de l'archive ouverte, avec tout son contenu.
static void ac_from_archive(AcList *l, const ZipArchive *za, const char *inner) {
    size_t il = strlen(inner);
    const char *leaf = ac_leaf(inner);
    int any = 0;
    for (int i = 0; i < za->count; i++) {
        const ZipEntry *e = &za->entries[i];
        if (_strnicmp(e->name, inner, il) != 0 || (e->name[il] && e->name[il] != '/')) continue;
        any = 1;
        char rel8[1200];
        wchar_t rel[MAX_PATH];
        snprintf(rel8, sizeof(rel8), "%s%s", leaf, e->name + il);
        if (!ac_rel(rel8, rel)) { l->skipped++; continue; }
        ac_parents(l, rel);
        if (e->is_dir) {
            int d = ac_find_dir(l, rel);
            if (d < 0) ac_push(l, rel, NULL, 0, 1, -1, 0, e->mtime);
            else if (!l->v[d].mtime) l->v[d].mtime = e->mtime;   // explicite apres son contenu
        } else ac_push(l, rel, e->name, 0, 0, i, e->usize, e->mtime);
    }
    if (!any) l->skipped++;
}

static unsigned long long ft64(FILETIME f) { return ((unsigned long long)f.dwHighDateTime << 32) | f.dwLowDateTime; }

// Un element du disque (resultats de recherche mixtes), dossiers parcourus.
static void ac_from_disk(AcList *l, const char *path, const wchar_t *rel, int depth) {
    wchar_t w[1100];
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (depth > 64 || !files_long_wpath(path, w, 1100) || !GetFileAttributesExW(w, GetFileExInfoStandard, &fa)) { l->skipped++; return; }
    if (!(fa.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
        ac_push(l, rel, path, 1, 0, -1, ((unsigned long long)fa.nFileSizeHigh << 32) | fa.nFileSizeLow, ft64(fa.ftLastWriteTime));
        return;
    }
    if (ac_find_dir(l, rel) < 0) ac_push(l, rel, NULL, 0, 1, -1, 0, ft64(fa.ftLastWriteTime));
    if (fa.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) return;   // un lien de dossier n'est pas suivi
    wcscat_s(w, 1100, L"\\*");
    WIN32_FIND_DATAW fd;
    HANDLE fh = FindFirstFileExW(w, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL, 0);
    if (fh == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.cFileName[0] == L'.' && (!fd.cFileName[1] || (fd.cFileName[1] == L'.' && !fd.cFileName[2]))) continue;
        char nm[800], child[1400];
        wchar_t crel[MAX_PATH];
        if (WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, nm, sizeof(nm), NULL, NULL) <= 0) continue;
        if (wcslen(rel) + 1 + wcslen(fd.cFileName) >= MAX_PATH) { l->skipped++; continue; }
        swprintf(crel, MAX_PATH, L"%ls\\%ls", rel, fd.cFileName);
        snprintf(child, sizeof(child), "%s\\%s", path, nm);
        ac_from_disk(l, child, crel, depth + 1);
    } while (FindNextFileW(fh, &fd));
    FindClose(fh);
}

// ============================== Le flux d'un fichier ==============================

typedef struct {
    IStream            is;
    volatile LONG      refs;
    CRITICAL_SECTION   lock;
    ArcSrc            *arc;          // NULL : fichier du disque
    char              *name;         // nom dans l'archive, ou chemin disque
    int                idx;          // indice probable dans l'archive
    unsigned long long size, mtime;
    unsigned long long pos, want;    // position atteinte ; position demandee (Seek), appliquee a la lecture
    PullStream        *ps;
    HANDLE             fh;
    int                reading, eof_seen;
} AcStream;

#define AS(p) ((AcStream *)(p))

// Le producteur : extrait l'entree dans le flux. Il prend l'archive partagee ; si un autre flux
// la garde trop longtemps (cible qui lit deux fichiers a la fois), il en ouvre une a lui.
static int as_produce(void *ctx, PullEmit emit, void *ectx) {
    AcStream *s = (AcStream *)ctx;
    ArcSrc *a = s->arc;
    int locked = 0;
    for (int k = 0; k < 300 && !(locked = TryEnterCriticalSection(&a->lock)); k++) Sleep(10);
    ZipArchive own, *za = NULL;
    if (locked) {
        if (!a->open) a->open = zip_open(a->zip, &a->za);
        if (a->open) za = &a->za;
    } else if (zip_open(a->zip, &own)) za = &own;
    int ok = 0;
    if (za) {
        int i = s->idx >= 0 && s->idx < za->count && strcmp(za->entries[s->idx].name, s->name) == 0 ? s->idx : -1;
        for (int k = 0; k < za->count && i < 0; k++) if (strcmp(za->entries[k].name, s->name) == 0) i = k;
        ok = i >= 0 && zip_extract_stream(za, i, emit, ectx) == ZIPX_OK;
    }
    if (za == &own) zip_close(&own);
    if (locked) LeaveCriticalSection(&a->lock);
    return ok;
}

static void as_stop(AcStream *s) {
    if (s->ps) { pull_close(s->ps); s->ps = NULL; }
    if (s->reading) { s->reading = 0; arcsrc_reader_done(s->arc); }
}

// Source ouverte et placee a `want`. Revenir en arriere dans un flux d'archive = le rouvrir.
static int as_position(AcStream *s) {
    if (!s->arc) {
        if (!s->fh) {
            wchar_t w[1100];
            s->fh = files_long_wpath(s->name, w, 1100)
                  ? CreateFileW(w, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                                OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL) : INVALID_HANDLE_VALUE;
            if (s->fh == INVALID_HANDLE_VALUE) { s->fh = NULL; return 0; }
            s->pos = 0;
        }
        if (s->want != s->pos) {
            LARGE_INTEGER li; li.QuadPart = (LONGLONG)s->want;
            if (!SetFilePointerEx(s->fh, li, NULL, FILE_BEGIN)) return 0;
            s->pos = s->want;
        }
        return 1;
    }
    if (s->ps && s->want < s->pos) as_stop(s);
    if (!s->ps) {
        if (!s->reading) { InterlockedIncrement(&s->arc->readers); s->reading = 1; }
        s->ps = pull_open(as_produce, s);
        s->pos = 0; s->eof_seen = 0;
        if (!s->ps) return 0;
    }
    if (s->want > s->pos) {
        unsigned long long k = s->want > s->size ? s->size - s->pos : s->want - s->pos;
        if (k && !pull_skip(s->ps, k)) return 0;
        s->pos += k;
    }
    return 1;
}

static HRESULT STDMETHODCALLTYPE as_QueryInterface(IStream *self, REFIID riid, void **out) {
    if (!out) return E_POINTER;
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_ISequentialStream) || IsEqualIID(riid, &IID_IStream)) {
        *out = self;
        InterlockedIncrement(&AS(self)->refs);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE as_AddRef(IStream *self) { return (ULONG)InterlockedIncrement(&AS(self)->refs); }
static ULONG STDMETHODCALLTYPE as_Release(IStream *self) {
    AcStream *s = AS(self);
    LONG r = InterlockedDecrement(&s->refs);
    if (r) return (ULONG)r;
    if (s->arc) { as_stop(s); arcsrc_unref(s->arc); }
    if (s->fh) CloseHandle(s->fh);
    DeleteCriticalSection(&s->lock);
    free(s->name);
    free(s);
    return 0;
}

static HRESULT STDMETHODCALLTYPE as_Read(IStream *self, void *pv, ULONG cb, ULONG *got) {
    AcStream *s = AS(self);
    ULONG n = 0;
    HRESULT hr = S_OK;
    EnterCriticalSection(&s->lock);
    if (s->want < s->size && !as_position(s)) hr = STG_E_READFAULT;
    while (hr == S_OK && n < cb && s->pos < s->size && s->want < s->size) {
        long long k;
        if (s->fh) { DWORD d = 0; k = ReadFile(s->fh, (char *)pv + n, cb - n, &d, NULL) ? (long long)d : -1; }
        else k = pull_read(s->ps, (char *)pv + n, cb - n);
        if (k < 0) { hr = STG_E_READFAULT; break; }
        if (k == 0) break;
        n += (ULONG)k; s->pos += (unsigned long long)k;
    }
    // Tout est lu : le verdict de l'extraction (CRC, taille) ne tombe qu'apres les dernieres donnees.
    // Une archive abimee doit faire echouer la copie, pas laisser un fichier faux chez la cible.
    if (hr == S_OK && s->ps && s->pos >= s->size && !s->eof_seen) {
        unsigned char x;
        long long k = pull_read(s->ps, &x, 1);
        if (k != 0) hr = STG_E_READFAULT;
        else s->eof_seen = 1;
    }
    s->want = s->pos;
    LeaveCriticalSection(&s->lock);
    if (got) *got = n;
    return hr;
}
static HRESULT STDMETHODCALLTYPE as_Write(IStream *self, const void *pv, ULONG cb, ULONG *put) {
    (void)self; (void)pv; (void)cb;
    if (put) *put = 0;
    return STG_E_ACCESSDENIED;
}
static HRESULT STDMETHODCALLTYPE as_Seek(IStream *self, LARGE_INTEGER mv, DWORD origin, ULARGE_INTEGER *np) {
    AcStream *s = AS(self);
    EnterCriticalSection(&s->lock);
    long long base = origin == STREAM_SEEK_SET ? 0 : origin == STREAM_SEEK_CUR ? (long long)s->want
                   : origin == STREAM_SEEK_END ? (long long)s->size : -1;
    HRESULT hr = S_OK;
    if (base < 0 || base + mv.QuadPart < 0) hr = STG_E_INVALIDFUNCTION;
    else s->want = (unsigned long long)(base + mv.QuadPart);
    if (np) np->QuadPart = s->want;
    LeaveCriticalSection(&s->lock);
    return hr;
}
static HRESULT STDMETHODCALLTYPE as_SetSize(IStream *self, ULARGE_INTEGER sz) { (void)self; (void)sz; return STG_E_ACCESSDENIED; }
static HRESULT STDMETHODCALLTYPE as_CopyTo(IStream *self, IStream *dst, ULARGE_INTEGER cb, ULARGE_INTEGER *rd, ULARGE_INTEGER *wr) {
    unsigned char *buf = (unsigned char *)malloc(1u << 16);
    if (!buf) return E_OUTOFMEMORY;
    unsigned long long left = cb.QuadPart, tr = 0, tw = 0;
    HRESULT hr = S_OK;
    while (left && hr == S_OK) {
        ULONG want = left < (1u << 16) ? (ULONG)left : (1u << 16), got = 0, put = 0;
        hr = as_Read(self, buf, want, &got);
        if (hr != S_OK || !got) break;
        tr += got;
        hr = dst->lpVtbl->Write(dst, buf, got, &put);
        tw += put;
        left -= got;
    }
    free(buf);
    if (rd) rd->QuadPart = tr;
    if (wr) wr->QuadPart = tw;
    return hr;
}
static HRESULT STDMETHODCALLTYPE as_Commit(IStream *self, DWORD f) { (void)self; (void)f; return S_OK; }
static HRESULT STDMETHODCALLTYPE as_Revert(IStream *self) { (void)self; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE as_LockRegion(IStream *self, ULARGE_INTEGER o, ULARGE_INTEGER n, DWORD t) {
    (void)self; (void)o; (void)n; (void)t; return STG_E_INVALIDFUNCTION;
}
static HRESULT STDMETHODCALLTYPE as_UnlockRegion(IStream *self, ULARGE_INTEGER o, ULARGE_INTEGER n, DWORD t) {
    (void)self; (void)o; (void)n; (void)t; return STG_E_INVALIDFUNCTION;
}
static HRESULT STDMETHODCALLTYPE as_Stat(IStream *self, STATSTG *st, DWORD flags) {
    AcStream *s = AS(self);
    if (!st) return E_POINTER;
    memset(st, 0, sizeof(*st));
    st->type = STGTY_STREAM;
    st->cbSize.QuadPart = s->size;
    st->mtime.dwLowDateTime = (DWORD)s->mtime; st->mtime.dwHighDateTime = (DWORD)(s->mtime >> 32);
    st->grfMode = STGM_READ;
    if (!(flags & STATFLAG_NONAME)) {
        const char *lf = ac_leaf(s->name);
        int n = MultiByteToWideChar(CP_UTF8, 0, lf, -1, NULL, 0);
        st->pwcsName = n > 0 ? (LPOLESTR)CoTaskMemAlloc(sizeof(wchar_t) * (size_t)n) : NULL;
        if (st->pwcsName) MultiByteToWideChar(CP_UTF8, 0, lf, -1, st->pwcsName, n);
    }
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE as_Clone(IStream *self, IStream **out) { (void)self; if (out) *out = NULL; return E_NOTIMPL; }

static IStreamVtbl g_as_vtbl = {
    as_QueryInterface, as_AddRef, as_Release, as_Read, as_Write, as_Seek, as_SetSize, as_CopyTo,
    as_Commit, as_Revert, as_LockRegion, as_UnlockRegion, as_Stat, as_Clone,
};

// L'appartement multithread, garde vivant par un fil qui ne fait que l'habiter : sans lui, le
// dernier fil MTA qui sort l'emporterait, et avec lui les flux deja publies.
static HANDLE s_mta_quit;
static DWORD WINAPI mta_keeper(void *p) {
    (void)p;
    HRESULT co = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    WaitForSingleObject(s_mta_quit, INFINITE);
    if (SUCCEEDED(co)) CoUninitialize();
    return 0;
}
typedef struct { IStream *in; IStream *wire; HRESULT hr; } MtaReq;
static DWORD WINAPI mta_marshal(void *p) {
    MtaReq *r = (MtaReq *)p;
    HRESULT co = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    r->hr = CoMarshalInterThreadInterfaceInStream(&IID_IStream, (IUnknown *)r->in, &r->wire);
    if (SUCCEEDED(co)) CoUninitialize();
    return 0;
}
// Rend un mandataire vers `s` publie depuis le MTA (la cible lira sur des fils RPC). Prend la
// reference de `s`. Echec : `s` lui-meme (lu alors sur le fil de l'interface, mais lu).
static IStream *mta_publish(IStream *s) {
    if (!s_mta_quit) {
        s_mta_quit = CreateEventW(NULL, TRUE, FALSE, NULL);
        HANDLE t = s_mta_quit ? CreateThread(NULL, 64 * 1024, mta_keeper, NULL, 0, NULL) : NULL;
        if (t) CloseHandle(t);
    }
    MtaReq r = { s, NULL, E_FAIL };
    HANDLE t = CreateThread(NULL, 64 * 1024, mta_marshal, &r, 0, NULL);
    if (!t) return s;
    WaitForSingleObject(t, INFINITE);
    CloseHandle(t);
    IStream *px = NULL;
    if (FAILED(r.hr) || FAILED(CoGetInterfaceAndReleaseStream(r.wire, &IID_IStream, (void **)&px)) || !px) return s;
    s->lpVtbl->Release(s);
    return px;
}

// ============================== L'objet publie ==============================

typedef struct { FORMATETC fe; STGMEDIUM sm; } AcStored;

typedef struct {
    IDataObject   ido;
    volatile LONG refs;
    ArcSrc       *arc;          // l'archive des elements (une par lot)
    AcList        l;
    StrList       paths;        // chemins publies (format prive, suites d'un couper)
    int           cut;
    AcStored     *st;           // formats poses par d'autres (image du fantome du glisser...)
    int           nst;
} AcObj;

#define AO(p) ((AcObj *)(p))

static HGLOBAL hg_dup(HGLOBAL h) {
    SIZE_T n = GlobalSize(h);
    HGLOBAL d = GlobalAlloc(GMEM_MOVEABLE, n ? n : 1);
    void *s = GlobalLock(h), *t = d ? GlobalLock(d) : NULL;
    if (s && t) memcpy(t, s, n);
    if (s) GlobalUnlock(h);
    if (t) GlobalUnlock(d);
    if (!s || !t) { if (d) GlobalFree(d); return NULL; }
    return d;
}

static HGLOBAL ao_descriptor(const AcObj *o) {
    size_t bytes = offsetof(FILEGROUPDESCRIPTORW, fgd) + sizeof(FILEDESCRIPTORW) * (size_t)(o->l.n ? o->l.n : 1);
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, bytes);
    FILEGROUPDESCRIPTORW *g = h ? (FILEGROUPDESCRIPTORW *)GlobalLock(h) : NULL;
    if (!g) { if (h) GlobalFree(h); return NULL; }
    g->cItems = (UINT)o->l.n;
    for (int i = 0; i < o->l.n; i++) {
        const AcItem *it = &o->l.v[i];
        FILEDESCRIPTORW *d = &g->fgd[i];
        d->dwFlags = FD_ATTRIBUTES | FD_UNICODE | FD_PROGRESSUI | (it->dir ? 0 : FD_FILESIZE) | (it->mtime ? FD_WRITESTIME : 0);
        d->dwFileAttributes = it->dir ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
        d->ftLastWriteTime.dwLowDateTime = (DWORD)it->mtime; d->ftLastWriteTime.dwHighDateTime = (DWORD)(it->mtime >> 32);
        d->nFileSizeLow = (DWORD)it->size; d->nFileSizeHigh = (DWORD)(it->size >> 32);
        wcscpy_s(d->cFileName, MAX_PATH, it->rel);
    }
    GlobalUnlock(h);
    return h;
}

// Format prive : la meme forme qu'un CF_HDROP (DROPFILES + chemins), relu par fileops_clipboard_get.
static HGLOBAL ao_private(const AcObj *o) {
    size_t total = 1;
    for (int i = 0; i < o->paths.n; i++) total += (size_t)MultiByteToWideChar(CP_UTF8, 0, o->paths.v[i], -1, NULL, 0);
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(DROPFILES) + total * sizeof(wchar_t));
    BYTE *p = h ? (BYTE *)GlobalLock(h) : NULL;
    if (!p) { if (h) GlobalFree(h); return NULL; }
    DROPFILES *df = (DROPFILES *)p;
    df->pFiles = sizeof(DROPFILES);
    df->fWide = TRUE;
    wchar_t *w = (wchar_t *)(p + sizeof(DROPFILES));
    size_t at = 0;
    for (int i = 0; i < o->paths.n; i++) at += (size_t)MultiByteToWideChar(CP_UTF8, 0, o->paths.v[i], -1, w + at, (int)(total - at));
    GlobalUnlock(h);
    return h;
}

static AcStream *ao_stream(AcObj *o, int i) {
    const AcItem *it = &o->l.v[i];
    AcStream *s = (AcStream *)calloc(1, sizeof(AcStream));
    if (!s) return NULL;
    s->is.lpVtbl = &g_as_vtbl;
    s->refs = 1;
    InitializeCriticalSection(&s->lock);
    s->name = _strdup(it->src);
    s->idx = it->idx;
    s->size = it->size; s->mtime = it->mtime;
    if (!it->disk) { s->arc = o->arc; InterlockedIncrement(&o->arc->refs); }
    if (!s->name) { as_Release(&s->is); return NULL; }
    return s;
}

// Petit fichier demande en memoire (cibles qui ne lisent pas de flux) : extrait d'un coup.
static HGLOBAL ao_contents_hglobal(AcObj *o, int i) {
    const AcItem *it = &o->l.v[i];
    if (it->size > (256ull << 20)) return NULL;
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, it->size ? (SIZE_T)it->size : 1);
    unsigned char *p = h ? (unsigned char *)GlobalLock(h) : NULL;
    AcStream *s = p ? ao_stream(o, i) : NULL;
    ULONG got = 0;
    int ok = s && (!it->size || (as_Read(&s->is, p, (ULONG)it->size, &got) == S_OK && got == it->size));
    if (s) as_Release(&s->is);
    if (p) GlobalUnlock(h);
    if (!ok) { if (h) GlobalFree(h); return NULL; }
    return h;
}

static int ao_find_stored(const AcObj *o, CLIPFORMAT cf) {
    for (int i = 0; i < o->nst; i++) if (o->st[i].fe.cfFormat == cf) return i;
    return -1;
}

static HRESULT STDMETHODCALLTYPE ao_QueryInterface(IDataObject *self, REFIID riid, void **out) {
    if (!out) return E_POINTER;
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_IDataObject)) {
        *out = self;
        InterlockedIncrement(&AO(self)->refs);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE ao_AddRef(IDataObject *self) { return (ULONG)InterlockedIncrement(&AO(self)->refs); }
static ULONG STDMETHODCALLTYPE ao_Release(IDataObject *self) {
    AcObj *o = AO(self);
    LONG r = InterlockedDecrement(&o->refs);
    if (r) return (ULONG)r;
    for (int i = 0; i < o->nst; i++) ReleaseStgMedium(&o->st[i].sm);
    free(o->st);
    strlist_free(&o->paths);
    ac_free(&o->l);
    arcsrc_unref(o->arc);
    free(o);
    return 0;
}

static HRESULT STDMETHODCALLTYPE ao_QueryGetData(IDataObject *self, FORMATETC *f) {
    AcObj *o = AO(self);
    if (!f) return E_POINTER;
    if (f->dwAspect != DVASPECT_CONTENT) return DV_E_DVASPECT;
    if (f->cfFormat == s_cf_contents) return (f->tymed & (TYMED_ISTREAM | TYMED_HGLOBAL)) ? S_OK : DV_E_TYMED;
    if (f->cfFormat == s_cf_fgd || f->cfFormat == s_cf_pref || f->cfFormat == s_cf_priv)
        return (f->tymed & TYMED_HGLOBAL) ? S_OK : DV_E_TYMED;
    int k = ao_find_stored(o, f->cfFormat);
    if (k < 0) return DV_E_FORMATETC;
    return (f->tymed & o->st[k].sm.tymed) ? S_OK : DV_E_TYMED;
}

static HRESULT STDMETHODCALLTYPE ao_GetData(IDataObject *self, FORMATETC *f, STGMEDIUM *m) {
    AcObj *o = AO(self);
    if (!f || !m) return E_POINTER;
    memset(m, 0, sizeof(*m));
    HRESULT q = ao_QueryGetData(self, f);
    if (q != S_OK) return q;
    if (f->cfFormat == s_cf_contents) {
        if (f->lindex < 0 || f->lindex >= o->l.n || o->l.v[f->lindex].dir) return DV_E_LINDEX;
        if (f->tymed & TYMED_ISTREAM) {
            AcStream *s = ao_stream(o, f->lindex);
            if (!s) return E_OUTOFMEMORY;
            m->tymed = TYMED_ISTREAM;
            m->pstm = mta_publish(&s->is);
            return S_OK;
        }
        m->tymed = TYMED_HGLOBAL;
        m->hGlobal = ao_contents_hglobal(o, f->lindex);
        return m->hGlobal ? S_OK : STG_E_MEDIUMFULL;
    }
    m->tymed = TYMED_HGLOBAL;
    if (f->cfFormat == s_cf_fgd) m->hGlobal = ao_descriptor(o);
    else if (f->cfFormat == s_cf_priv) m->hGlobal = ao_private(o);
    else if (f->cfFormat == s_cf_pref) {
        m->hGlobal = GlobalAlloc(GMEM_MOVEABLE, sizeof(DWORD));
        DWORD *e = m->hGlobal ? (DWORD *)GlobalLock(m->hGlobal) : NULL;
        if (e) { *e = o->cut ? DROPEFFECT_MOVE : DROPEFFECT_COPY; GlobalUnlock(m->hGlobal); }
    } else {
        const AcStored *st = &o->st[ao_find_stored(o, f->cfFormat)];
        if (st->sm.tymed == TYMED_HGLOBAL) m->hGlobal = hg_dup(st->sm.hGlobal);
        else if (st->sm.tymed == TYMED_ISTREAM) {
            m->tymed = TYMED_ISTREAM;
            m->pstm = st->sm.pstm;
            m->pstm->lpVtbl->AddRef(m->pstm);
            return S_OK;
        } else return DV_E_TYMED;
    }
    return m->hGlobal ? S_OK : E_OUTOFMEMORY;
}
static HRESULT STDMETHODCALLTYPE ao_GetDataHere(IDataObject *self, FORMATETC *f, STGMEDIUM *m) {
    (void)self; (void)f; (void)m; return E_NOTIMPL;
}
static HRESULT STDMETHODCALLTYPE ao_GetCanonicalFormatEtc(IDataObject *self, FORMATETC *in, FORMATETC *out) {
    (void)self; (void)in;
    if (out) out->ptd = NULL;
    return E_NOTIMPL;
}

typedef struct { StrList paths; } AcMove;   // originaux a retirer apres un couper colle
static AcMove s_moves[8];
static int    s_nmoves;

static HRESULT STDMETHODCALLTYPE ao_SetData(IDataObject *self, FORMATETC *f, STGMEDIUM *m, BOOL release) {
    AcObj *o = AO(self);
    if (!f || !m) return E_POINTER;
    // La cible a colle un COUPER sans pouvoir deplacer (fichiers virtuels) : a nous de retirer.
    // Deux facons de le dire. "Paste Succeeded" = DEPLACER (suppression au collage). Mais
    // l'Explorateur ne l'envoie pas pour des fichiers virtuels : il pose seulement "Performed
    // DropEffect" = DEPLACER -- un deplacement NON optimise, fait par copie, dont la source doit
    // retirer l'original (mesure : TargetCLSID, Performed et Logical Performed DropEffect, jamais
    // Paste Succeeded). Seul un objet COUPE est concerne : un glisser a son propre objet, sans
    // couper, et le premier des deux signaux remet o->cut a 0 -- jamais deux retraits.
    if ((f->cfFormat == s_cf_pasted || f->cfFormat == s_cf_performed) &&
        m->tymed == TYMED_HGLOBAL && o->cut && s_nmoves < 8) {
        DWORD *e = (DWORD *)GlobalLock(m->hGlobal);
        if (e && (*e & DROPEFFECT_MOVE) && o->paths.n) {
            AcMove *mv = &s_moves[s_nmoves];
            // Tout ou rien : sans la liste entiere, on ne retire rien (le couper devient une copie).
            memset(mv, 0, sizeof(*mv));
            if (strlist_add_all(&mv->paths, (const char *const *)o->paths.v, o->paths.n)) {
                s_nmoves++; o->cut = 0; g_dirty = 1;   // une seule fois par couper
                LOG("arcclip : couper colle ailleurs (%d element(s)) -> retrait de l'archive", mv->paths.n);
                if (g_hwnd) PostMessageW(g_hwnd, WM_APP, 0, 0);   // reveiller : arcclip_pump retire
            } else strlist_free(&mv->paths);
        }
        if (e) GlobalUnlock(m->hGlobal);
    }
    STGMEDIUM keep;
    memset(&keep, 0, sizeof(keep));
    if (release) keep = *m;
    else if (m->tymed == TYMED_HGLOBAL) { keep.tymed = TYMED_HGLOBAL; keep.hGlobal = hg_dup(m->hGlobal); if (!keep.hGlobal) return E_OUTOFMEMORY; }
    else if (m->tymed == TYMED_ISTREAM && m->pstm) { keep = *m; keep.pUnkForRelease = NULL; keep.pstm->lpVtbl->AddRef(keep.pstm); }
    else return DV_E_TYMED;
    int k = ao_find_stored(o, f->cfFormat);
    if (k >= 0) ReleaseStgMedium(&o->st[k].sm);
    else {
        AcStored *ns = (AcStored *)realloc(o->st, sizeof(AcStored) * (size_t)(o->nst + 1));
        if (!ns) { ReleaseStgMedium(&keep); return E_OUTOFMEMORY; }
        o->st = ns;
        k = o->nst++;
    }
    o->st[k].fe = *f;
    o->st[k].fe.ptd = NULL;
    o->st[k].sm = keep;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE ao_EnumFormatEtc(IDataObject *self, DWORD dir, IEnumFORMATETC **out) {
    AcObj *o = AO(self);
    if (!out) return E_POINTER;
    *out = NULL;
    if (dir != DATADIR_GET) return E_NOTIMPL;
    FORMATETC *fe = (FORMATETC *)calloc((size_t)o->nst + 4, sizeof(FORMATETC));
    if (!fe) return E_OUTOFMEMORY;
    int n = 0;
    FORMATETC base = { 0, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    base.cfFormat = s_cf_fgd;      fe[n++] = base;
    base.cfFormat = s_cf_contents; base.tymed = TYMED_ISTREAM | TYMED_HGLOBAL; fe[n++] = base;
    base.cfFormat = s_cf_pref;     base.tymed = TYMED_HGLOBAL; fe[n++] = base;
    base.cfFormat = s_cf_priv;     fe[n++] = base;
    for (int i = 0; i < o->nst; i++) { fe[n] = o->st[i].fe; fe[n].tymed = o->st[i].sm.tymed; n++; }
    HRESULT hr = SHCreateStdEnumFmtEtc((UINT)n, fe, out);
    free(fe);
    return hr;
}
static HRESULT STDMETHODCALLTYPE ao_DAdvise(IDataObject *self, FORMATETC *f, DWORD a, IAdviseSink *s, DWORD *c) {
    (void)self; (void)f; (void)a; (void)s; (void)c; return OLE_E_ADVISENOTSUPPORTED;
}
static HRESULT STDMETHODCALLTYPE ao_DUnadvise(IDataObject *self, DWORD c) { (void)self; (void)c; return OLE_E_ADVISENOTSUPPORTED; }
static HRESULT STDMETHODCALLTYPE ao_EnumDAdvise(IDataObject *self, IEnumSTATDATA **e) { (void)self; (void)e; return OLE_E_ADVISENOTSUPPORTED; }

static IDataObjectVtbl g_ao_vtbl = {
    ao_QueryInterface, ao_AddRef, ao_Release, ao_GetData, ao_GetDataHere, ao_QueryGetData,
    ao_GetCanonicalFormatEtc, ao_SetData, ao_EnumFormatEtc, ao_DAdvise, ao_DUnadvise, ao_EnumDAdvise,
};

// ============================== API ==============================

int arcclip_wanted(const char *const *paths, int n) {
    char zp[1024], in[1024];
    for (int i = 0; i < n; i++) if (zipops_item(paths[i], zp, sizeof(zp), in, sizeof(in))) return 1;
    return 0;
}

static AcObj *ao_new(const char *const *paths, int n, int cut) {
    ac_formats();
    AcObj *o = (AcObj *)calloc(1, sizeof(AcObj));
    if (!o) return NULL;
    o->ido.lpVtbl = &g_ao_vtbl;
    o->refs = 1;
    o->cut = cut;
    char zp[1024], in[1024];
    ZipArchive za;
    int zopen = 0, other = 0;
    for (int i = 0; i < n; i++) {
        if (zipops_item(paths[i], zp, sizeof(zp), in, sizeof(in))) {
            // Un lot vient d'UNE archive (celle du premier element), comme partout ailleurs.
            if (!o->arc) { o->arc = arcsrc_new(zp); zopen = o->arc && zip_open(zp, &za); }
            if (!o->arc || _stricmp(o->arc->zip, zp) != 0) { other++; continue; }
            if (zopen) ac_from_archive(&o->l, &za, in);
        } else {
            wchar_t rel[MAX_PATH];
            if (MultiByteToWideChar(CP_UTF8, 0, ac_leaf(paths[i]), -1, rel, MAX_PATH) <= 0) { o->l.skipped++; continue; }
            ac_from_disk(&o->l, paths[i], rel, 0);
        }
        strlist_add(&o->paths, paths[i]);   // refuse : l'element n'est pas publie (rien ne sera retire)
    }
    if (zopen) zip_close(&za);
    if (other && o->arc) app_toast(tr(STR_ZIP_MULTI), other, ac_leaf(o->arc->zip));
    if (o->l.skipped) app_toast(tr(STR_ZIPX_SKIPPED), o->l.skipped);
    if (!o->l.n) { ao_Release(&o->ido); return NULL; }
    return o;
}

static AcObj *s_clip;   // notre objet sur le presse-papier (reference gardee)

int arcclip_set(const char *const *paths, int n, int cut) {
    AcObj *o = ao_new(paths, n, cut);
    if (!o) return 0;
    if (FAILED(OleSetClipboard(&o->ido))) { ao_Release(&o->ido); return 0; }
    if (s_clip) ao_Release(&s_clip->ido);
    s_clip = o;
    return 1;
}

IDataObject *arcclip_dataobject(const char *const *paths, int n) {
    AcObj *o = ao_new(paths, n, 0);
    return o ? &o->ido : NULL;
}

void arcclip_pump(void) {
    while (s_nmoves > 0) {
        AcMove mv = s_moves[--s_nmoves];
        char zp[1024], in[1024];
        int nv = 0, nd = 0;
        int mn = mv.paths.n;
        char **v = (char **)calloc((size_t)mn, sizeof(char *)), **d = (char **)calloc((size_t)mn, sizeof(char *));
        for (int i = 0; v && d && i < mn; i++) {
            if (zipops_item(mv.paths.v[i], zp, sizeof(zp), in, sizeof(in))) v[nv++] = mv.paths.v[i];
            else d[nd++] = mv.paths.v[i];
        }
        if (nv) zipops_delete((const char *const *)v, nv);   // annulable, comme tout retrait d'archive
        if (nd) {
            FopCtx c;
            memset(&c, 0, sizeof(c));
            c.pane = -1;
            fileops_delete((const char *const *)d, nd, g_hwnd, &c, NULL, 0);   // a la Corbeille
        }
        free(v); free(d);
        strlist_free(&mv.paths);
        // Un couper ne se colle qu'une fois : le presse-papier ne garde pas ce qui est parti.
        if (s_clip && OleIsCurrentClipboard(&s_clip->ido) == S_OK) OleSetClipboard(NULL);
    }
}

void arcclip_shutdown(void) {
    if (s_clip) {
        if (OleIsCurrentClipboard(&s_clip->ido) == S_OK) OleSetClipboard(NULL);
        ao_Release(&s_clip->ido);
        s_clip = NULL;
    }
    if (s_mta_quit) SetEvent(s_mta_quit);
}
