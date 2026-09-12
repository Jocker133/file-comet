// fs/sigindex.c -- signatures de contenu et index persistant. Voir sigindex.h.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "sigindex.h"
#include "search_match.h"   // smatch_fold_map : le meme repli que le grep
#include "files.h"          // files_long_wpath

// ------------------------------------------------------------------------------------------------
// Repli d'une ligne : minuscules ASCII par table, repli Unicode (accents) sur les lignes qui
// en ont besoin -- exactement la forme sur laquelle grep_buffer cherche.

static unsigned char s_low[256];
static int s_low_ready;
static void low_init(void) {
    if (s_low_ready) return;
    for (int i = 0; i < 256; i++) s_low[i] = (unsigned char)((i >= 'A' && i <= 'Z') ? i + 32 : i);
    s_low_ready = 1;
}

#define TRI(a, b, c) (((unsigned)(a) << 16) | ((unsigned)(b) << 8) | (unsigned)(c))

static unsigned hash_a(unsigned t) { return t * 0x9E3779B1u; }
static unsigned hash_b(unsigned t) { return (t * 0x85EBCA6Bu) | 1u; }

static int log2_pow2(unsigned m) { int k = 0; while ((1u << k) < m) k++; return k; }

// Ensemble des trigrammes distincts d'un fichier : table a adressage ouvert, locale au thread,
// dimensionnee sur la taille du texte (un texte de n octets a au plus n trigrammes).
static __declspec(thread) unsigned *t_tab;
static __declspec(thread) size_t    t_tabcap;

static int set_insert(unsigned *tab, size_t cap, unsigned t) {   // 1 si nouveau
    size_t i = (size_t)(hash_a(t) >> 8) & (cap - 1);
    for (;;) {
        if (tab[i] == 0xFFFFFFFFu) { tab[i] = t; return 1; }
        if (tab[i] == t) return 0;
        i = (i + 1) & (cap - 1);
    }
}

int sig_saturated(unsigned bits, unsigned distinct) {
    // Moins de quatre bits par trigramme : plus d'un tiers de faux positifs a trois hachages.
    return (unsigned long long)distinct * 4 > bits;
}

int sig_build(const char *text, size_t n, unsigned char **bloom, unsigned *bits, unsigned *distinct_out) {
    *bloom = NULL; *bits = 0;
    if (distinct_out) *distinct_out = 0;
    low_init();
    // La table des trigrammes distincts n'a pas a depasser ce qu'un filtre de 4 Ko peut porter :
    // au-dela de quelques dizaines de milliers, le filtre sature de toute facon. Seize workers
    // avec seize mega-octets chacun pesaient un quart de giga-octet pour rien.
    size_t want = 2 * (n < ((size_t)1 << 15) ? n : ((size_t)1 << 15));
    size_t cap = 1024; while (cap < want) cap *= 2;
    if (cap > t_tabcap) {
        unsigned *nt = (unsigned *)realloc(t_tab, cap * sizeof(unsigned));
        if (!nt) return 0;
        t_tab = nt; t_tabcap = cap;
    }
    memset(t_tab, 0xFF, cap * sizeof(unsigned));
    size_t distinct = 0;

    enum { FCAP = 8192 };
    static __declspec(thread) char fold[FCAP];
    static __declspec(thread) int  src0[FCAP], src1[FCAP];
    char stackbuf[2048];

    size_t pos = 0;
    while (pos < n) {
        const char *s = text + pos;
        const char *nl = (const char *)memchr(s, '\n', n - pos);
        size_t ln = nl ? (size_t)(nl - s) : n - pos;
        size_t l2 = ln;
        if (l2 > 0 && s[l2 - 1] == '\r') l2--;
        int ascii = 1;
        for (size_t i = 0; i < l2; i++) if ((unsigned char)s[i] >= 0x80) { ascii = 0; break; }
        const unsigned char *f; size_t fl;
        unsigned char lowbuf[2048]; unsigned char *lowdyn = NULL;
        if (ascii) {
            unsigned char *dst = lowbuf;
            if (l2 > sizeof(lowbuf)) { lowdyn = (unsigned char *)malloc(l2); if (!lowdyn) { pos += ln + (nl ? 1 : 0); continue; } dst = lowdyn; }
            for (size_t i = 0; i < l2; i++) dst[i] = s_low[(unsigned char)s[i]];
            f = dst; fl = l2;
        } else {
            char *tmp = stackbuf;
            if (l2 + 1 > sizeof(stackbuf)) { tmp = (char *)malloc(l2 + 1); if (!tmp) { pos += ln + (nl ? 1 : 0); continue; } }
            memcpy(tmp, s, l2); tmp[l2] = 0;
            int fn = smatch_fold_map(tmp, (int)l2, fold, FCAP, src0, src1);
            if (tmp != stackbuf) free(tmp);
            f = (const unsigned char *)fold; fl = fn > 0 ? (size_t)fn : 0;
        }
        for (size_t i = 0; i + 3 <= fl; i++) {
            if (distinct * 2 + 2 >= cap) { distinct++; break; }   // table pleine : au-dela, on ne compte plus (sature)
            distinct += (size_t)set_insert(t_tab, cap, TRI(f[i], f[i + 1], f[i + 2]));
        }
        free(lowdyn);
        pos += ln + (nl ? 1 : 0);
    }

    // Huit bits par trigramme distinct : ~3 % de faux positifs a trois hachages. Plancher pour
    // les tout petits fichiers, plafond de 4 Ko pour les gros : au-dela le filtre sature -- plus
    // de candidats, jamais de reponse fausse -- et c'est ce qui tient l'index d'un disque entier
    // dans un budget, les petits fichiers etant les plus nombreux de tres loin.
    unsigned m = 512;
    while ((size_t)m < distinct * 8 && m < (1u << 15)) m *= 2;
    unsigned char *b = (unsigned char *)calloc(m / 8, 1);
    if (!b) return 0;
    int shift = 32 - log2_pow2(m);
    for (size_t i = 0; i < cap; i++) {
        unsigned t = t_tab[i];
        if (t == 0xFFFFFFFFu) continue;
        unsigned ha = hash_a(t), hb = hash_b(t);
        for (unsigned k = 0; k < 3; k++) { unsigned p = (ha + k * hb) >> shift; b[p >> 3] |= (unsigned char)(1u << (p & 7)); }
    }
    *bloom = b; *bits = m;
    if (distinct_out) *distinct_out = (unsigned)(distinct > 0xFFFFFFFFu ? 0xFFFFFFFFu : distinct);
    return 1;
}

void sig_query(SigQuery *q, const char *folded_needle) {
    q->n = 0;
    if (!folded_needle) return;
    size_t len = strlen(folded_needle);
    const unsigned char *f = (const unsigned char *)folded_needle;
    for (size_t i = 0; i + 3 <= len && q->n < 512; i++) {
        unsigned t = TRI(f[i], f[i + 1], f[i + 2]);
        q->ha[q->n] = hash_a(t); q->hb[q->n] = hash_b(t); q->n++;
    }
}

int sig_may_contain(const unsigned char *bloom, unsigned bits, const SigQuery *q) {
    if (!bloom || bits < 8 || (bits & (bits - 1))) return 1;   // pas de signature exploitable : candidat
    int shift = 32 - log2_pow2(bits);
    for (int i = 0; i < q->n; i++) {
        for (unsigned k = 0; k < 3; k++) {
            unsigned p = (q->ha[i] + k * q->hb[i]) >> shift;
            if (!(bloom[p >> 3] & (1u << (p & 7)))) return 0;
        }
    }
    return 1;
}

// ------------------------------------------------------------------------------------------------
// Le fichier : "FCIX" + version, puis des enregistrements bout a bout :
//   u32 len | u8 kind | u8 pad[3] | u64 mtime | u64 size | u32 bits | u16 path_len | u16 pad |
//   path (UTF-8, sans 0) | bloom (bits/8 octets)

#define HDR_LEN 8
#define REC_FIXED 32

typedef struct Pending { struct Pending *next; size_t len; unsigned char *data; } Pending;

// Budget par racine : au-dela, la passe continue mais l'index n'apprend plus -- et ne signe
// plus, puisque signer coute. Un disque entier ne doit pas remplir l'AppData ni la memoire
// en silence (les ajouts vivent en tas jusqu'a la prochaine ouverture) ; ce sera un reglage.
// A l'echelle d'un projet, cent vingt-huit mega-octets tiennent des centaines de milliers de
// fichiers ; a l'echelle d'un disque, l'index ne couvre que le debut, et le dit.
#define SIGINDEX_MAX_BYTES ((size_t)128 << 20)
static size_t s_budget = SIGINDEX_MAX_BYTES;
size_t sigindex_budget(void)             { return s_budget; }
void   sigindex_set_budget(size_t bytes) { s_budget = bytes; }

struct SigIndex {
    char            path[1024];
    // Le fichier PROJETE en memoire, pas charge : ses pages sont du cache que le systeme rend
    // quand il en a besoin, et non de la memoire engagee par le processus. Un index de disque
    // entier ne pese ainsi rien tant qu'on ne le lit pas.
    HANDLE          hfile, hmap;
    const unsigned char *blob; size_t blob_len;
    // table : hachage du chemin -> pointeur sur l'enregistrement (dans blob ou dans un ajout)
    const unsigned char **slots; size_t cap, count;
    size_t live_bytes, dead_bytes;
    Pending *pending, *pending_tail;           // ajouts a ecrire, dans l'ordre
    Pending *added;                            // tous les ajouts (proprietaire de la memoire)
    CRITICAL_SECTION lock;                     // pending : ajout (thread UI) / vidage (job)
};

static unsigned long long fnv64(const char *s, size_t n) {
    unsigned long long h = 1469598103934665603ULL;
    for (size_t i = 0; i < n; i++) { h ^= (unsigned char)s[i]; h *= 1099511628211ULL; }
    return h;
}

static unsigned rd32(const unsigned char *p) { unsigned v; memcpy(&v, p, 4); return v; }
static unsigned long long rd64(const unsigned char *p) { unsigned long long v; memcpy(&v, p, 8); return v; }
static unsigned short rd16(const unsigned char *p) { unsigned short v; memcpy(&v, p, 2); return v; }

// Un enregistrement est-il bien forme dans `avail` octets ? Renvoie sa longueur, 0 sinon.
static size_t rec_check(const unsigned char *p, size_t avail) {
    if (avail < REC_FIXED) return 0;
    size_t len = rd32(p);
    if (len < REC_FIXED || len > avail) return 0;
    unsigned bits = rd32(p + 24); unsigned short pl = rd16(p + 28);
    if ((size_t)REC_FIXED + pl + bits / 8 != len) return 0;
    if (bits && (bits < 8 || (bits & (bits - 1)))) return 0;
    return len;
}
static const char *rec_path(const unsigned char *p, size_t *pl) { *pl = rd16(p + 28); return (const char *)p + REC_FIXED; }

static int table_grow(SigIndex *ix, size_t need) {
    size_t cap = 1024; while (cap < need * 2) cap *= 2;
    const unsigned char **ns = (const unsigned char **)calloc(cap, sizeof(void *));
    if (!ns) return 0;
    for (size_t i = 0; i < ix->cap; i++) {
        const unsigned char *r = ix->slots[i];
        if (!r) continue;
        size_t pl; const char *pth = rec_path(r, &pl);
        size_t j = (size_t)fnv64(pth, pl) & (cap - 1);
        while (ns[j]) j = (j + 1) & (cap - 1);
        ns[j] = r;
    }
    free(ix->slots); ix->slots = ns; ix->cap = cap;
    return 1;
}

// Insere (ou remplace) : renvoie l'ancien enregistrement, NULL s'il n'y en avait pas.
static const unsigned char *table_put(SigIndex *ix, const unsigned char *rec) {
    if ((ix->count + 1) * 2 > ix->cap && !table_grow(ix, ix->count + 1)) return NULL;
    size_t pl; const char *pth = rec_path(rec, &pl);
    size_t j = (size_t)fnv64(pth, pl) & (ix->cap - 1);
    for (;;) {
        const unsigned char *r = ix->slots[j];
        if (!r) { ix->slots[j] = rec; ix->count++; return NULL; }
        size_t ol; const char *op = rec_path(r, &ol);
        if (ol == pl && memcmp(op, pth, pl) == 0) { ix->slots[j] = rec; return r; }
        j = (j + 1) & (ix->cap - 1);
    }
}

static const unsigned char *table_get(const SigIndex *ix, const char *pth, size_t pl) {
    if (!ix->cap) return NULL;
    size_t j = (size_t)fnv64(pth, pl) & (ix->cap - 1);
    for (;;) {
        const unsigned char *r = ix->slots[j];
        if (!r) return NULL;
        size_t ol; const char *op = rec_path(r, &ol);
        if (ol == pl && memcmp(op, pth, pl) == 0) return r;
        j = (j + 1) & (ix->cap - 1);
    }
}

static HANDLE open_w(const char *path, DWORD access, DWORD disp) {
    wchar_t w[1024];
    if (!files_long_wpath(path, w, 1024)) return INVALID_HANDLE_VALUE;
    return CreateFileW(w, access, FILE_SHARE_READ, NULL, disp, FILE_ATTRIBUTE_NORMAL, NULL);
}

static int write_all(HANDLE h, const void *p, size_t n) {
    const unsigned char *s = (const unsigned char *)p;
    while (n > 0) {
        DWORD want = n > (1u << 20) ? (1u << 20) : (DWORD)n, wr = 0;
        if (!WriteFile(h, s, want, &wr, NULL) || wr == 0) return 0;
        s += wr; n -= wr;
    }
    return 1;
}

// Reecrit le fichier avec les seuls vivants (compaction). 1 = OK.
static int compact(SigIndex *ix) {
    char tmp[1100]; snprintf(tmp, sizeof(tmp), "%s.tmp", ix->path);
    HANDLE h = open_w(tmp, GENERIC_WRITE, CREATE_ALWAYS);
    if (h == INVALID_HANDLE_VALUE) return 0;
    unsigned char hdr[HDR_LEN] = { 'F', 'C', 'I', 'X', 1, 0, 0, 0 };
    int ok = write_all(h, hdr, HDR_LEN);
    for (size_t i = 0; ok && i < ix->cap; i++) {
        const unsigned char *r = ix->slots[i];
        if (r) ok = write_all(h, r, rd32(r));
    }
    CloseHandle(h);
    // Le remplacement exige que la projection soit fermee : l'appelant la ferme puis remplace
    // (replace_with_tmp). Ici on n'a fait qu'ecrire le temporaire depuis la projection.
    return ok;
}

static int replace_with_tmp(SigIndex *ix) {
    char tmp[1100]; snprintf(tmp, sizeof(tmp), "%s.tmp", ix->path);
    wchar_t wt[1024], wp[1024];
    if (!files_long_wpath(tmp, wt, 1024) || !files_long_wpath(ix->path, wp, 1024)) return 0;
    return MoveFileExW(wt, wp, MOVEFILE_REPLACE_EXISTING) ? 1 : 0;
}

static void unmap(SigIndex *ix) {
    if (ix->blob) UnmapViewOfFile(ix->blob);
    if (ix->hmap)  CloseHandle(ix->hmap);
    if (ix->hfile != INVALID_HANDLE_VALUE && ix->hfile) CloseHandle(ix->hfile);
    ix->blob = NULL; ix->blob_len = 0; ix->hmap = NULL; ix->hfile = INVALID_HANDLE_VALUE;
}

// Projette le fichier et bati la table. Renvoie 1 si le fichier doit etre reecrit (queue mal
// formee, ou trop de morts) -- l'appelant compacte puis recommence.
static int load(SigIndex *ix) {
    ix->hfile = INVALID_HANDLE_VALUE;
    free(ix->slots); ix->slots = NULL; ix->cap = ix->count = 0;
    ix->live_bytes = ix->dead_bytes = 0;
    wchar_t w[1024];
    if (!files_long_wpath(ix->path, w, 1024)) return 0;
    // Partage complet : notre propre vidage AJOUTE a ce fichier pendant qu'il est projete (la
    // projection a une taille fixe, le fichier peut grandir derriere elle).
    HANDLE h = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    LARGE_INTEGER sz;
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart < HDR_LEN || sz.QuadPart >= (LONGLONG)4 << 30) { CloseHandle(h); return 0; }
    HANDLE m = CreateFileMappingW(h, NULL, PAGE_READONLY, 0, 0, NULL);
    if (!m) { CloseHandle(h); return 0; }
    const unsigned char *v = (const unsigned char *)MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0);
    if (!v) { CloseHandle(m); CloseHandle(h); return 0; }
    ix->hfile = h; ix->hmap = m; ix->blob = v; ix->blob_len = (size_t)sz.QuadPart;
    if (memcmp(v, "FCIX", 4) != 0 || v[4] != 1) { unmap(ix); return 0; }   // pas a nous, ou une autre version

    // Les enregistrements, dans l'ordre : le plus recent d'un chemin remplace l'ancien.
    size_t off = HDR_LEN;
    while (off < ix->blob_len) {
        size_t len = rec_check(v + off, ix->blob_len - off);
        if (!len) break;
        const unsigned char *old = table_put(ix, v + off);
        ix->live_bytes += len;
        if (old) { ix->dead_bytes += rd32(old); ix->live_bytes -= rd32(old); }
        off += len;
    }
    // Une queue mal formee (ecriture interrompue) ne peut pas rester : les ajouts suivants
    // iraient s'ecrire derriere elle, et la relecture, qui s'arrete a la premiere faute, ne les
    // verrait plus jamais. On reecrit avec les vivants -- comme quand les morts pesent plus qu'eux.
    int torn = off < ix->blob_len;
    if (torn) ix->dead_bytes += ix->blob_len - off;
    return torn || (ix->dead_bytes > ix->live_bytes && ix->dead_bytes > (1u << 20));
}

SigIndex *sigindex_open(const char *path) {
    SigIndex *ix = (SigIndex *)calloc(1, sizeof(SigIndex));
    if (!ix) return NULL;
    snprintf(ix->path, sizeof(ix->path), "%s", path);
    ix->hfile = INVALID_HANDLE_VALUE;
    InitializeCriticalSection(&ix->lock);
    if (load(ix)) {
        // Compaction : ecrite depuis la projection (encore valable), puis remplacee, puis rechargee.
        int ok = compact(ix);
        unmap(ix);
        if (ok && replace_with_tmp(ix)) load(ix);
    }
    return ix;
}

void sigindex_close(SigIndex *ix) {
    if (!ix) return;
    for (Pending *p = ix->added; p; ) { Pending *nx = p->next; free(p->data); free(p); p = nx; }
    unmap(ix);
    free(ix->slots);
    DeleteCriticalSection(&ix->lock);
    free(ix);
}

int sigindex_lookup(const SigIndex *ix, const char *abs_path, unsigned long long mtime,
                    unsigned long long size, SigRec *out) {
    if (!ix || !abs_path) return 0;
    const unsigned char *r = table_get(ix, abs_path, strlen(abs_path));
    if (!r) return 0;
    if (rd64(r + 8) != mtime || rd64(r + 16) != size) return 0;
    out->mtime = mtime; out->size = size;
    out->kind = r[4];
    out->bits = rd32(r + 24);
    size_t pl = rd16(r + 28);
    out->bloom = out->bits ? r + REC_FIXED + pl : NULL;
    return 1;
}

unsigned char *sigrec_make(const char *abs_path, unsigned long long mtime, unsigned long long size,
                           int kind, const unsigned char *bloom, unsigned bits, size_t *out_len) {
    size_t pl = strlen(abs_path);
    if (pl > 65535) return NULL;
    if (!bloom) bits = 0;
    size_t len = REC_FIXED + pl + bits / 8;
    unsigned char *r = (unsigned char *)calloc(len, 1);
    if (!r) return NULL;
    unsigned l32 = (unsigned)len; memcpy(r, &l32, 4);
    r[4] = (unsigned char)kind;
    memcpy(r + 8, &mtime, 8); memcpy(r + 16, &size, 8);
    memcpy(r + 24, &bits, 4);
    unsigned short p16 = (unsigned short)pl; memcpy(r + 28, &p16, 2);
    memcpy(r + REC_FIXED, abs_path, pl);
    if (bits) memcpy(r + REC_FIXED + pl, bloom, bits / 8);
    *out_len = len;
    return r;
}

void sigindex_add(SigIndex *ix, unsigned char *rec, size_t len) {
    if (!ix || !rec) return;
    if (rec_check(rec, len) != len) { free(rec); return; }
    if (ix->live_bytes + len > s_budget) { free(rec); return; }   // budget atteint : on n'apprend plus
    Pending *p = (Pending *)calloc(1, sizeof(Pending));
    if (!p) { free(rec); return; }
    p->data = rec; p->len = len;
    const unsigned char *old = table_put(ix, rec);
    if (old) { ix->dead_bytes += rd32(old); ix->live_bytes -= rd32(old); }
    ix->live_bytes += len;
    // proprietaire : la liste `added` ; a ecrire : la file `pending` (meme noeud, deux chainages
    // seraient un de trop -- on met le noeud dans `added` et un second noeud leger dans pending)
    p->next = ix->added; ix->added = p;
    Pending *q = (Pending *)calloc(1, sizeof(Pending));
    if (!q) return;
    q->data = rec; q->len = len;
    EnterCriticalSection(&ix->lock);
    if (ix->pending_tail) ix->pending_tail->next = q; else ix->pending = q;
    ix->pending_tail = q;
    LeaveCriticalSection(&ix->lock);
}

int sigindex_flush(SigIndex *ix) {
    if (!ix) return 0;
    EnterCriticalSection(&ix->lock);
    Pending *list = ix->pending; ix->pending = ix->pending_tail = NULL;
    LeaveCriticalSection(&ix->lock);
    if (!list) return 1;
    HANDLE h = open_w(ix->path, FILE_APPEND_DATA | GENERIC_WRITE, OPEN_ALWAYS);
    int ok = (h != INVALID_HANDLE_VALUE);
    if (ok) {
        LARGE_INTEGER end; end.QuadPart = 0;
        SetFilePointerEx(h, end, &end, FILE_END);
        if (end.QuadPart == 0) { unsigned char hdr[HDR_LEN] = { 'F', 'C', 'I', 'X', 1, 0, 0, 0 }; ok = write_all(h, hdr, HDR_LEN); }
        for (Pending *p = list; ok && p; p = p->next) ok = write_all(h, p->data, p->len);
        CloseHandle(h);
    }
    for (Pending *p = list; p; ) { Pending *nx = p->next; free(p); p = nx; }   // les donnees restent a `added`
    return ok;
}

// Binaires d'abord (kind NOTEXT), puis par taille croissante : c'est l'ordre du rendement.
typedef struct RecRef { unsigned char *rec; size_t len; } RecRef;
static int recref_cmp(const void *a, const void *b) {
    const RecRef *x = (const RecRef *)a, *y = (const RecRef *)b;
    int kx = x->rec[4] == SIG_NOTEXT ? 0 : 1, ky = y->rec[4] == SIG_NOTEXT ? 0 : 1;
    if (kx != ky) return kx - ky;
    return (x->len > y->len) - (x->len < y->len);
}

int sigindex_add_sorted(SigIndex *ix, unsigned char **recs, size_t *lens, int n) {
    if (n <= 0) return 0;
    RecRef *refs = (RecRef *)malloc(sizeof(RecRef) * (size_t)n);
    if (!refs) { for (int i = 0; i < n; i++) free(recs[i]); return 0; }
    for (int i = 0; i < n; i++) { refs[i].rec = recs[i]; refs[i].len = lens[i]; }
    qsort(refs, (size_t)n, sizeof(RecRef), recref_cmp);
    int added = 0;
    for (int i = 0; i < n; i++) {
        if (!ix) { free(refs[i].rec); continue; }
        size_t before = ix->count;
        size_t live = ix->live_bytes;
        sigindex_add(ix, refs[i].rec, refs[i].len);
        if (ix->count > before || ix->live_bytes != live) added++;
    }
    free(refs);
    return added;
}

int    sigindex_full(const SigIndex *ix)  { return ix ? (ix->live_bytes + 4096 >= s_budget) : 1; }
int    sigindex_count(const SigIndex *ix) { return ix ? (int)ix->count : 0; }
size_t sigindex_bytes(const SigIndex *ix) { return ix ? ix->live_bytes + ix->dead_bytes : 0; }
