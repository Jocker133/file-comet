// fs/gitfmt.c -- formats d'un depot Git, sans lancer git. Cf. gitfmt.h.
//
// References : la documentation des formats que git publie avec ses sources
// (Documentation/gitformat-index.txt, gitformat-pack.txt, gitignore.txt). Rien ici ne touche
// le disque.
#include "gitfmt.h"
#include "sha1.h"
#include <stdio.h>    // snprintf
#include <stdlib.h>
#include <string.h>

static unsigned int be32(const unsigned char *p) {
    return ((unsigned int)p[0] << 24) | ((unsigned int)p[1] << 16) | ((unsigned int)p[2] << 8) | p[3];
}
static unsigned int be16(const unsigned char *p) { return ((unsigned int)p[0] << 8) | p[1]; }

static int lower_c(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

// ============================== Index ==============================

// Pool de chemins qui grandit. On y range des DECALAGES pendant l'analyse : un realloc deplace
// le bloc, les pointeurs ne sont poses qu'a la fin.
typedef struct { char *b; size_t n, cap; int fail; } Pool;

static size_t pool_add(Pool *p, const char *s, size_t len) {
    if (p->fail) return 0;
    if (p->n + len + 1 > p->cap) {
        size_t nc = p->cap ? p->cap * 2 : 4096;
        while (nc < p->n + len + 1) nc *= 2;
        char *nb = (char *)realloc(p->b, nc);
        if (!nb) { p->fail = 1; return 0; }
        p->b = nb; p->cap = nc;
    }
    size_t off = p->n;
    memcpy(p->b + off, s, len);
    p->b[off + len] = 0;
    p->n += len + 1;
    return off;
}

// Entier a longueur variable de l'index v4 et des OFS_DELTA : chaque octet suivant AJOUTE 1
// avant de decaler -- ce qui rend l'encodage sans redondance (cf. gitformat-pack).
static int read_ofs_varint(const unsigned char *p, size_t n, unsigned long long *val, size_t *len) {
    if (n == 0) return 0;
    size_t i = 0;
    unsigned int c = p[i++];
    unsigned long long v = c & 127;
    while (c & 128) {
        if (i >= n || v > (~0ull >> 8)) return 0;
        c = p[i++];
        v = ((v + 1) << 7) | (c & 127);
    }
    *val = v; *len = i;
    return 1;
}

typedef struct { size_t off; unsigned int len; int count; unsigned char sha[20]; } TreeTmp;
typedef struct { TreeTmp *t; int n, cap; int fail; } TreeVec;

// Extension TREE : une entree par dossier, en PRE-ORDRE ; chacune annonce combien de
// sous-dossiers la suivent. Le chemin complet se reconstruit en descendant.
// `path` est un tampon PARTAGE par tous les niveaux (GITFMT_PATH octets) : `plen` premiers octets
// = chemin du parent. Un tampon par niveau couterait 4 Kio de pile par dossier de profondeur.
#define GITFMT_PATH 4096
static int parse_tree_ext(const unsigned char **pp, const unsigned char *end, char *path,
                          size_t plen, Pool *pool, TreeVec *tv, int depth) {
    const unsigned char *p = *pp;
    if (depth > 256) return 0;
    const unsigned char *nul = memchr(p, 0, (size_t)(end - p));
    if (!nul) return 0;
    size_t nlen = (size_t)(nul - p);
    if (plen + nlen + 2 > GITFMT_PATH) return 0;
    memcpy(path + plen, p, nlen);
    size_t full = plen + nlen;
    if (nlen) path[full++] = '/';
    path[full] = 0;
    p = nul + 1;
    // "<entry_count> <subtrees>\n"
    int neg = 0; long long cnt = 0, sub = 0;
    if (p < end && *p == '-') { neg = 1; p++; }
    while (p < end && *p >= '0' && *p <= '9') { cnt = cnt * 10 + (*p - '0'); if (cnt > 1 << 30) return 0; p++; }
    if (p >= end || *p != ' ') return 0;
    p++;
    while (p < end && *p >= '0' && *p <= '9') { sub = sub * 10 + (*p - '0'); if (sub > 1 << 30) return 0; p++; }
    if (p >= end || *p != '\n') return 0;
    p++;
    TreeTmp t;
    t.count = neg ? -1 : (int)cnt;
    if (!neg) {
        if (end - p < 20) return 0;
        memcpy(t.sha, p, 20);
        p += 20;
    } else memset(t.sha, 0, 20);
    t.off = pool_add(pool, path, full);
    t.len = (unsigned int)full;
    if (tv->n == tv->cap) {
        int nc = tv->cap ? tv->cap * 2 : 64;
        TreeTmp *nt = (TreeTmp *)realloc(tv->t, (size_t)nc * sizeof(TreeTmp));
        if (!nt) { tv->fail = 1; return 0; }
        tv->t = nt; tv->cap = nc;
    }
    tv->t[tv->n++] = t;
    for (long long i = 0; i < sub; i++)
        if (!parse_tree_ext(&p, end, path, full, pool, tv, depth + 1)) return 0;
    *pp = p;
    return 1;
}

static int cmp_tree_tmp(const void *a, const void *b, const char *pool) {
    const TreeTmp *x = (const TreeTmp *)a, *y = (const TreeTmp *)b;
    return strcmp(pool + x->off, pool + y->off);
}

// Tri par insertion-fusion maison : qsort n'a pas de contexte en C11 portable, et le pool est
// le contexte. Les entrees du cache-tree sont deja presque triees (pre-ordre), un tri par
// insertion y est lineaire en pratique.
static void sort_tree_tmp(TreeTmp *t, int n, const char *pool) {
    for (int i = 1; i < n; i++) {
        TreeTmp k = t[i];
        int j = i - 1;
        while (j >= 0 && cmp_tree_tmp(&t[j], &k, pool) > 0) { t[j + 1] = t[j]; j--; }
        t[j + 1] = k;
    }
}

int gitidx_parse(const unsigned char *buf, size_t n, GitIndex *out) {
    memset(out, 0, sizeof(*out));
    if (n < 12 + 20 || memcmp(buf, "DIRC", 4) != 0) return 0;
    unsigned int ver = be32(buf + 4), cnt = be32(buf + 8);
    if (ver < 2 || ver > 4) return 0;
    // Somme de controle : SHA-1 de tout ce qui precede. Une lecture pendant que git REECRIT
    // l'index (il ecrit index.lock puis le renomme, mais un outil tiers peut ecrire en place)
    // donnerait un melange ; la somme le detecte. Vingt zeros = somme desactivee (index.skipHash).
    {
        static const unsigned char zero[20] = {0};
        const unsigned char *trail = buf + n - 20;
        if (memcmp(trail, zero, 20) != 0) {
            unsigned char h[20];
            sha1(buf, n - 20, h);
            if (memcmp(h, trail, 20) != 0) return 0;
        }
    }
    if (cnt > (n / 62) + 1) return 0;
    const unsigned char *p = buf + 12, *end = buf + n - 20;
    Pool pool = {0};
    GitIndexEntry *e = (GitIndexEntry *)calloc(cnt ? cnt : 1, sizeof(GitIndexEntry));
    size_t *offs = (size_t *)malloc((cnt ? cnt : 1) * sizeof(size_t));
    char prev[8192]; size_t prev_len = 0;
    if (!e || !offs) goto fail;
    for (unsigned int i = 0; i < cnt; i++) {
        if (end - p < 62) goto fail;
        GitIndexEntry *x = &e[i];
        x->mtime_s  = be32(p + 8);
        x->mtime_ns = be32(p + 12);
        x->mode     = be32(p + 24);
        x->size     = be32(p + 36);
        memcpy(x->sha, p + 40, 20);
        unsigned int fl = be16(p + 60);
        x->stage = (unsigned char)((fl >> 12) & 3);
        if (fl & 0x8000) x->flags |= GIX_ASSUME_VALID;
        size_t hdr = 62;
        if (fl & 0x4000) {
            if (ver < 3 || end - p < 64) goto fail;
            unsigned int ext = be16(p + 62);
            if (ext & 0x4000) x->flags |= GIX_SKIP_WORKTREE;
            if (ext & 0x2000) x->flags |= GIX_INTENT_TO_ADD;
            hdr = 64;
        }
        const unsigned char *q = p + hdr;
        if (ver == 4) {
            // Chemin compresse : on retire N octets a la fin du chemin PRECEDENT, puis on ajoute
            // le suffixe stocke ici.
            unsigned long long strip; size_t vl;
            if (!read_ofs_varint(q, (size_t)(end - q), &strip, &vl) || strip > prev_len) goto fail;
            q += vl;
            const unsigned char *nul = memchr(q, 0, (size_t)(end - q));
            if (!nul) goto fail;
            size_t keep = prev_len - (size_t)strip, sl = (size_t)(nul - q);
            if (keep + sl >= sizeof(prev)) goto fail;
            memcpy(prev + keep, q, sl);
            prev_len = keep + sl;
            prev[prev_len] = 0;
            p = nul + 1;
        } else {
            const unsigned char *nul = memchr(q, 0, (size_t)(end - q));
            if (!nul) goto fail;
            size_t sl = (size_t)(nul - q);
            if (sl >= sizeof(prev)) goto fail;
            memcpy(prev, q, sl);
            prev_len = sl;
            prev[sl] = 0;
            // Entree completee par 1 a 8 NUL jusqu'au multiple de 8.
            size_t elen = (hdr + sl + 8) & ~(size_t)7;
            if ((size_t)(end - p) < elen) goto fail;
            p += elen;
        }
        offs[i] = pool_add(&pool, prev, prev_len);
        x->path_len = (unsigned int)prev_len;
    }
    // Extensions : "<sig 4><taille 4><donnees>" jusqu'a la somme de controle.
    TreeVec tv = {0};
    while (end - p >= 8) {
        unsigned int sz = be32(p + 4);
        const unsigned char *d = p + 8;
        if ((size_t)(end - d) < sz) break;
        if (memcmp(p, "TREE", 4) == 0) {
            const unsigned char *tp = d, *te = d + sz;
            char tpath[GITFMT_PATH];
            tpath[0] = 0;
            if (sz && !parse_tree_ext(&tp, te, tpath, 0, &pool, &tv, 0)) { tv.n = 0; }   // cache-tree illisible : on s'en passe
        } else if (memcmp(p, "link", 4) == 0) {
            out->unsupported = 1;
        } else if (p[0] < 'A' || p[0] > 'Z') {
            // Extension OBLIGATOIRE inconnue (minuscule) : git lui-meme refuserait l'index.
            out->unsupported = 1;
        }
        p = d + sz;
    }
    if (pool.fail || tv.fail) { free(tv.t); goto fail; }
    for (unsigned int i = 0; i < cnt; i++) e[i].path = pool.b + offs[i];
    free(offs);
    out->version = (int)ver;
    out->count = (int)cnt;
    out->e = e;
    out->pool = pool.b;
    if (tv.n) {
        sort_tree_tmp(tv.t, tv.n, pool.b);
        out->tree = (GitCacheTree *)malloc((size_t)tv.n * sizeof(GitCacheTree));
        if (out->tree) {
            for (int i = 0; i < tv.n; i++) {
                out->tree[i].path = pool.b + tv.t[i].off;
                out->tree[i].path_len = tv.t[i].len;
                out->tree[i].entry_count = tv.t[i].count;
                memcpy(out->tree[i].sha, tv.t[i].sha, 20);
            }
            out->ntree = tv.n;
        }
    }
    free(tv.t);
    return 1;
fail:
    free(e); free(offs); free(pool.b);
    memset(out, 0, sizeof(*out));
    return 0;
}

void gitidx_free(GitIndex *ix) {
    free(ix->e); free(ix->tree); free(ix->pool);
    memset(ix, 0, sizeof(*ix));
}

// Ordre de l'index : octets du chemin, le plus court d'abord a prefixe egal.
static int path_cmp(const char *a, size_t al, const char *b, size_t bl) {
    size_t m = al < bl ? al : bl;
    int c = memcmp(a, b, m);
    if (c) return c;
    return al < bl ? -1 : al > bl ? 1 : 0;
}

static int lower_bound(const GitIndex *ix, const char *path, size_t len) {
    int lo = 0, hi = ix->count;
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        if (path_cmp(ix->e[mid].path, ix->e[mid].path_len, path, len) < 0) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

int gitidx_find(const GitIndex *ix, const char *path, size_t len) {
    int i = lower_bound(ix, path, len);
    if (i < ix->count && ix->e[i].path_len == len && memcmp(ix->e[i].path, path, len) == 0) return i;
    return -1;
}

void gitidx_prefix_range(const GitIndex *ix, const char *prefix, size_t len, int *lo, int *hi) {
    *lo = lower_bound(ix, prefix, len);
    int a = *lo, b = ix->count;
    // Borne haute : premiere entree qui ne commence plus par le prefixe.
    while (a < b) {
        int mid = a + (b - a) / 2;
        const GitIndexEntry *x = &ix->e[mid];
        if (x->path_len >= len && memcmp(x->path, prefix, len) == 0) a = mid + 1;
        else b = mid;
    }
    *hi = a;
}

const GitCacheTree *gitidx_tree_find(const GitIndex *ix, const char *prefix, size_t len) {
    int lo = 0, hi = ix->ntree;
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        int c = path_cmp(ix->tree[mid].path, ix->tree[mid].path_len, prefix, len);
        if (c == 0) return &ix->tree[mid];
        if (c < 0) lo = mid + 1; else hi = mid;
    }
    return NULL;
}

// ============================== Objets ==============================

int gitobj_header(const unsigned char *buf, size_t n, int *type, size_t *size, size_t *hdrlen) {
    const unsigned char *sp = memchr(buf, ' ', n < 16 ? n : 16);
    if (!sp) return 0;
    size_t tl = (size_t)(sp - buf);
    if      (tl == 4 && memcmp(buf, "blob", 4) == 0)   *type = GIT_OBJ_BLOB;
    else if (tl == 4 && memcmp(buf, "tree", 4) == 0)   *type = GIT_OBJ_TREE;
    else if (tl == 6 && memcmp(buf, "commit", 6) == 0) *type = GIT_OBJ_COMMIT;
    else if (tl == 3 && memcmp(buf, "tag", 3) == 0)    *type = GIT_OBJ_TAG;
    else return 0;
    size_t i = tl + 1, v = 0;
    if (i >= n || buf[i] < '0' || buf[i] > '9') return 0;
    while (i < n && buf[i] >= '0' && buf[i] <= '9') {
        if (v > ((size_t)-1) / 10 - 10) return 0;
        v = v * 10 + (size_t)(buf[i] - '0');
        i++;
    }
    if (i >= n || buf[i] != 0) return 0;
    *size = v;
    *hdrlen = i + 1;
    return 1;
}

int gittree_next(const unsigned char **pp, const unsigned char *end, GitTreeEnt *out) {
    const unsigned char *p = *pp;
    if (p >= end) return 0;
    unsigned int mode = 0;
    int digits = 0;
    while (p < end && *p >= '0' && *p <= '7') { mode = (mode << 3) | (unsigned int)(*p - '0'); p++; digits++; }
    if (!digits || digits > 7 || p >= end || *p != ' ') return -1;
    p++;
    const unsigned char *nul = memchr(p, 0, (size_t)(end - p));
    if (!nul || nul == p || end - nul < 21) return -1;
    out->mode = mode;
    out->name = (const char *)p;
    out->name_len = (size_t)(nul - p);
    out->sha = nul + 1;
    *pp = nul + 21;
    return 1;
}

int gitcommit_tree(const unsigned char *body, size_t n, unsigned char sha[20]) {
    if (n < 45 || memcmp(body, "tree ", 5) != 0) return 0;
    char hex[41];
    memcpy(hex, body + 5, 40);
    hex[40] = 0;
    return githex_to_sha(hex, sha);
}

// Taille en tete de delta : LEB128 (7 bits, petit-boutiste).
static int delta_size(const unsigned char **pp, const unsigned char *end, unsigned long long *v) {
    const unsigned char *p = *pp;
    unsigned long long r = 0;
    int shift = 0;
    for (;;) {
        if (p >= end || shift > 56) return 0;
        unsigned int c = *p++;
        r |= (unsigned long long)(c & 127) << shift;
        shift += 7;
        if (!(c & 128)) break;
    }
    *v = r; *pp = p;
    return 1;
}

long long gitdelta_apply(const unsigned char *base, size_t bn,
                         const unsigned char *delta, size_t dn, unsigned char **out) {
    const unsigned char *p = delta, *end = delta + dn;
    unsigned long long sb, sr;
    *out = NULL;
    if (!delta_size(&p, end, &sb) || !delta_size(&p, end, &sr)) return -1;
    if (sb != bn || sr > (1ull << 32)) return -1;
    unsigned char *r = (unsigned char *)malloc(sr ? (size_t)sr : 1);
    if (!r) return -1;
    size_t o = 0;
    while (p < end) {
        unsigned int c = *p++;
        if (c & 0x80) {
            // COPIE depuis la base : les bits 0-3 disent quels octets de position suivent,
            // les bits 4-6 lesquels de longueur. Longueur nulle = 64 Kio.
            unsigned long long off = 0, sz = 0;
            for (int b = 0; b < 4; b++) if (c & (1u << b)) { if (p >= end) goto bad; off |= (unsigned long long)*p++ << (8 * b); }
            for (int b = 0; b < 3; b++) if (c & (0x10u << b)) { if (p >= end) goto bad; sz |= (unsigned long long)*p++ << (8 * b); }
            if (sz == 0) sz = 0x10000;
            if (off + sz > bn || o + sz > sr) goto bad;
            memcpy(r + o, base + off, (size_t)sz);
            o += (size_t)sz;
        } else if (c) {
            // INSERTION de c octets litteraux.
            if ((size_t)(end - p) < c || o + c > sr) goto bad;
            memcpy(r + o, p, c);
            p += c; o += c;
        } else goto bad;   // code 0 reserve
    }
    if (o != sr) goto bad;
    *out = r;
    return (long long)sr;
bad:
    free(r);
    return -1;
}

int gitpack_idx_find(const unsigned char *idx, size_t n, const unsigned char sha[20],
                     unsigned long long *off) {
    int v2 = n >= 8 && idx[0] == 0xFF && idx[1] == 't' && idx[2] == 'O' && idx[3] == 'c';
    const unsigned char *fan;
    if (v2) {
        if (be32(idx + 4) != 2 || n < 8 + 1024) return -1;
        fan = idx + 8;
    } else {
        if (n < 1024) return -1;
        fan = idx;
    }
    unsigned int total = be32(fan + 255 * 4);
    unsigned int lo = sha[0] ? be32(fan + (sha[0] - 1) * 4) : 0;
    unsigned int hi = be32(fan + sha[0] * 4);
    if (lo > hi || hi > total) return -1;
    if (v2) {
        // Tables : empreintes (20*N), CRC (4*N), positions 32 bits (4*N), positions 64 bits.
        size_t shas = 8 + 1024, crcs = shas + (size_t)total * 20, offs = crcs + (size_t)total * 4;
        size_t big = offs + (size_t)total * 4;
        if (n < big + 40) return -1;
        while (lo < hi) {
            unsigned int mid = lo + (hi - lo) / 2;
            int c = memcmp(idx + shas + (size_t)mid * 20, sha, 20);
            if (c == 0) {
                unsigned int o = be32(idx + offs + (size_t)mid * 4);
                if (o & 0x80000000u) {
                    size_t k = big + (size_t)(o & 0x7FFFFFFFu) * 8;
                    if (k + 8 > n - 40) return -1;
                    *off = ((unsigned long long)be32(idx + k) << 32) | be32(idx + k + 4);
                } else *off = o;
                return 1;
            }
            if (c < 0) lo = mid + 1; else hi = mid;
        }
        return 0;
    }
    // Version 1 : N * (position 4 + empreinte 20) apres l'eventail.
    if (n < 1024 + (size_t)total * 24) return -1;
    while (lo < hi) {
        unsigned int mid = lo + (hi - lo) / 2;
        const unsigned char *ent = idx + 1024 + (size_t)mid * 24;
        int c = memcmp(ent + 4, sha, 20);
        if (c == 0) { *off = be32(ent); return 1; }
        if (c < 0) lo = mid + 1; else hi = mid;
    }
    return 0;
}

int gitpack_entry(const unsigned char *p, size_t n, int *type, unsigned long long *size, size_t *hdrlen) {
    if (n == 0) return 0;
    size_t i = 0;
    unsigned int c = p[i++];
    *type = (int)((c >> 4) & 7);
    unsigned long long sz = c & 15;
    int shift = 4;
    while (c & 0x80) {
        if (i >= n || shift > 56) return 0;
        c = p[i++];
        sz |= (unsigned long long)(c & 0x7F) << shift;
        shift += 7;
    }
    *size = sz;
    *hdrlen = i;
    return 1;
}

int gitpack_ofs(const unsigned char *p, size_t n, unsigned long long *ofs, size_t *len) {
    return read_ofs_varint(p, n, ofs, len);
}

// ============================== Empreintes ==============================

static void blob_header(Sha1 *s, unsigned long long n) {
    char hdr[32];
    int k = 0;
    char dig[24]; int nd = 0;
    do { dig[nd++] = (char)('0' + (int)(n % 10)); n /= 10; } while (n);
    memcpy(hdr, "blob ", 5); k = 5;
    while (nd) hdr[k++] = dig[--nd];
    hdr[k++] = 0;
    sha1_update(s, hdr, (size_t)k);
}

void gitblob_sha1(const void *data, size_t n, unsigned char out[20]) {
    Sha1 s;
    sha1_init(&s);
    blob_header(&s, n);
    sha1_update(&s, data, n);
    sha1_final(&s, out);
}

void gitblob_sha1_lf(const void *data, size_t n, unsigned char out[20]) {
    const unsigned char *p = (const unsigned char *)data;
    size_t crlf = 0;
    for (size_t i = 0; i + 1 < n; i++) if (p[i] == '\r' && p[i + 1] == '\n') crlf++;
    Sha1 s;
    sha1_init(&s);
    blob_header(&s, n - crlf);
    // On saute chaque '\r' suivi de '\n', par segments contigus.
    size_t start = 0;
    for (size_t i = 0; i + 1 < n; i++) {
        if (p[i] == '\r' && p[i + 1] == '\n') {
            if (i > start) sha1_update(&s, p + start, i - start);
            start = i + 1;
        }
    }
    if (n > start) sha1_update(&s, p + start, n - start);
    sha1_final(&s, out);
}

static int hexv(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

int githex_to_sha(const char *hex, unsigned char sha[20]) {
    for (int i = 0; i < 20; i++) {
        int a = hexv((unsigned char)hex[2 * i]), b = a < 0 ? -1 : hexv((unsigned char)hex[2 * i + 1]);
        if (a < 0 || b < 0) return 0;
        sha[i] = (unsigned char)((a << 4) | b);
    }
    return 1;
}

void gitsha_to_hex(const unsigned char sha[20], char hex[41]) {
    static const char d[] = "0123456789abcdef";
    for (int i = 0; i < 20; i++) { hex[2 * i] = d[sha[i] >> 4]; hex[2 * i + 1] = d[sha[i] & 15]; }
    hex[40] = 0;
}

// ============================== .gitignore ==============================

static int wm_posix_class(const char *name, size_t len, int c) {
#define WMC(s) (len == sizeof(s) - 1 && memcmp(name, s, len) == 0)
    if (WMC("alnum"))  return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    if (WMC("alpha"))  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    if (WMC("digit"))  return c >= '0' && c <= '9';
    if (WMC("lower"))  return c >= 'a' && c <= 'z';
    if (WMC("upper"))  return c >= 'A' && c <= 'Z';
    if (WMC("space"))  return c == ' ' || (c >= '\t' && c <= '\r');
    if (WMC("blank"))  return c == ' ' || c == '\t';
    if (WMC("xdigit")) return hexv(c) >= 0;
    if (WMC("punct"))  return c > 32 && c < 127 && !((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'));
    if (WMC("cntrl"))  return c < 32 || c == 127;
    if (WMC("graph"))  return c > 32 && c < 127;
    if (WMC("print"))  return c >= 32 && c < 127;
#undef WMC
    return -1;   // classe inconnue
}

// Classe "[...]" ; p pointe APRES le '['. Renvoie la position apres le ']' (NULL = classe non
// fermee ou malformee : le motif ne correspond alors a rien, comme chez git).
static const char *wm_class(const char *p, int c, int icase, int *matched) {
    int neg = 0, ok = 0, first = 1;
    if (*p == '!' || *p == '^') { neg = 1; p++; }
    for (;;) {
        int pc = (unsigned char)*p;
        if (!pc) return NULL;
        if (pc == ']' && !first) { p++; break; }
        first = 0;
        if (pc == '[' && p[1] == ':') {
            const char *q = strstr(p + 2, ":]");
            if (!q) return NULL;
            int r = wm_posix_class(p + 2, (size_t)(q - p - 2), c);
            if (r < 0) return NULL;
            if (r || (icase && wm_posix_class(p + 2, (size_t)(q - p - 2), lower_c(c)) > 0)) ok = 1;
            p = q + 2;
            continue;
        }
        if (pc == '\\') { p++; pc = (unsigned char)*p; if (!pc) return NULL; }
        int lo = pc, hi = pc;
        p++;
        if (*p == '-' && p[1] && p[1] != ']') {
            p++;
            hi = (unsigned char)*p;
            if (hi == '\\') { p++; hi = (unsigned char)*p; if (!hi) return NULL; }
            p++;
        }
        if (c >= lo && c <= hi) ok = 1;
        else if (icase) {
            int lc = lower_c(c), uc = (c >= 'a' && c <= 'z') ? c - 32 : c;
            if ((lc >= lo && lc <= hi) || (uc >= lo && uc <= hi)) ok = 1;
        }
    }
    *matched = neg ? !ok : ok;
    return p;
}

static int wm(const char *ps, const char *p, const char *t, int icase) {
    for (;;) {
        int pc = (unsigned char)*p;
        if (!pc) return *t == 0;
        if (pc == '*') {
            const char *q = p;
            while (*q == '*') q++;
            // "**" n'a son sens special que s'il occupe un composant ENTIER du chemin.
            if (q - p >= 2 && (p == ps || p[-1] == '/') && (*q == 0 || *q == '/')) {
                if (*q == 0) return 1;            // "**" final : tout le reste, '/' compris
                q++;                               // "**/" : zero, un ou plusieurs dossiers
                for (const char *s = t;;) {
                    if (wm(ps, q, s, icase)) return 1;
                    s = strchr(s, '/');
                    if (!s) return 0;
                    s++;
                }
            }
            // Etoile ordinaire : n'importe quelle suite SANS '/'.
            if (*q == 0) return strchr(t, '/') == NULL;
            for (const char *s = t;; s++) {
                if (wm(ps, q, s, icase)) return 1;
                if (*s == 0 || *s == '/') return 0;
            }
        }
        int tc = (unsigned char)*t;
        if (!tc) return 0;
        if (pc == '?') {
            if (tc == '/') return 0;
            p++; t++;
            continue;
        }
        if (pc == '[') {
            int m = 0;
            const char *np = wm_class(p + 1, tc, icase, &m);
            if (!np || tc == '/' || !m) return 0;
            p = np; t++;
            continue;
        }
        if (pc == '\\' && p[1]) { p++; pc = (unsigned char)*p; }
        if (icase ? lower_c(pc) != lower_c(tc) : pc != tc) return 0;
        p++; t++;
    }
}

int gitwildmatch(const char *pat, const char *text, int icase) {
    return wm(pat, pat, text, icase);
}

void gitign_parse(GitIgnoreList *l, const char *text, size_t n, const char *base) {
    if (base) {
        size_t bl = strlen(base);
        if (bl >= sizeof(l->base)) return;
        memcpy(l->base, base, bl + 1);
        l->base_len = bl;
    }
    size_t i = 0;
    // Marque d'ordre d'octets UTF-8 en tete : des editeurs l'ajoutent, git l'ignore.
    if (n >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF) i = 3;
    while (i < n) {
        size_t s = i;
        while (i < n && text[i] != '\n') i++;
        size_t e = i;
        if (i < n) i++;
        if (e > s && text[e - 1] == '\r') e--;
        // Espaces finaux retires, sauf s'ils sont proteges par '\'.
        while (e > s && text[e - 1] == ' ' && !(e - s >= 2 && text[e - 2] == '\\')) e--;
        if (e == s || text[s] == '#') continue;
        unsigned int fl = 0;
        if (text[s] == '!') { fl |= GIGN_NEGATE; s++; }
        if (e > s && text[e - 1] == '/') { fl |= GIGN_DIRONLY; e--; }
        if (e == s) continue;
        // Un '/' ailleurs qu'a la fin ancre le motif au dossier du .gitignore ; sans '/', il
        // vise un nom a n'importe quelle profondeur.
        if (!memchr(text + s, '/', e - s)) fl |= GIGN_BASENAME;
        else if (text[s] == '/') s++;
        if (e == s) continue;
        if (l->n == l->cap) {
            int nc = l->cap ? l->cap * 2 : 32;
            GitPat *np = (GitPat *)realloc(l->p, (size_t)nc * sizeof(GitPat));
            if (!np) return;
            l->p = np; l->cap = nc;
        }
        char *pat = (char *)malloc(e - s + 1);
        if (!pat) return;
        memcpy(pat, text + s, e - s);
        pat[e - s] = 0;
        l->p[l->n].pat = pat;
        l->p[l->n].flags = fl;
        l->n++;
    }
}

void gitign_free(GitIgnoreList *l) {
    for (int i = 0; i < l->n; i++) free(l->p[i].pat);
    free(l->p);
    l->p = NULL; l->n = l->cap = 0;
}

int gitign_match_list(const GitIgnoreList *l, const char *relpath, int is_dir, int icase) {
    const char *rel = relpath;
    if (l->base_len) {
        size_t bl = l->base_len;
        for (size_t k = 0; k < bl; k++) {
            int a = (unsigned char)relpath[k], b = (unsigned char)l->base[k];
            if (!a || (icase ? lower_c(a) != lower_c(b) : a != b)) return -1;
        }
        if (relpath[bl] != '/') return -1;
        rel = relpath + bl + 1;
    }
    const char *bn = strrchr(rel, '/');
    bn = bn ? bn + 1 : rel;
    // La DERNIERE regle qui correspond decide : on remonte depuis la fin.
    for (int i = l->n - 1; i >= 0; i--) {
        const GitPat *g = &l->p[i];
        if ((g->flags & GIGN_DIRONLY) && !is_dir) continue;
        int m = (g->flags & GIGN_BASENAME) ? gitwildmatch(g->pat, bn, icase)
                                           : gitwildmatch(g->pat, rel, icase);
        if (m) return (g->flags & GIGN_NEGATE) ? 0 : 1;
    }
    return -1;
}

// ============================== Config ==============================

static int ieq(const char *a, size_t al, const char *b) {
    size_t bl = strlen(b);
    if (al != bl) return 0;
    for (size_t i = 0; i < al; i++) if (lower_c((unsigned char)a[i]) != lower_c((unsigned char)b[i])) return 0;
    return 1;
}

int gitcfg_get(const char *text, size_t n, const char *section, const char *sub, const char *key,
               char *out, size_t cap) {
    int in = 0, found = 0;
    size_t i = 0;
    while (i < n) {
        size_t s = i;
        while (i < n && text[i] != '\n') i++;
        size_t e = i;
        if (i < n) i++;
        while (s < e && (text[s] == ' ' || text[s] == '\t')) s++;
        while (e > s && (text[e - 1] == '\r' || text[e - 1] == ' ' || text[e - 1] == '\t')) e--;
        if (s == e || text[s] == '#' || text[s] == ';') continue;
        if (text[s] == '[') {
            // [section], [section "sous"] ou l'ancienne forme [section.sous]
            size_t c = s + 1;
            while (c < e && text[c] != ']' && text[c] != ' ' && text[c] != '"' && text[c] != '.') c++;
            int sec_ok = ieq(text + s + 1, c - s - 1, section);
            const char *sb = NULL; size_t sbl = 0;
            if (c < e && text[c] == '.') {
                size_t d = c + 1;
                while (d < e && text[d] != ']') d++;
                sb = text + c + 1; sbl = d - c - 1;
            } else {
                while (c < e && text[c] == ' ') c++;
                if (c < e && text[c] == '"') {
                    size_t d = c + 1;
                    while (d < e && text[d] != '"') d++;
                    sb = text + c + 1; sbl = d - c - 1;
                }
            }
            if (!sub) in = sec_ok && !sb;
            else      in = sec_ok && sb && sbl == strlen(sub) && memcmp(sb, sub, sbl) == 0;
            continue;
        }
        if (!in) continue;
        size_t k = s;
        while (k < e && text[k] != '=' && text[k] != ' ' && text[k] != '\t') k++;
        if (!ieq(text + s, k - s, key)) continue;
        while (k < e && (text[k] == ' ' || text[k] == '\t')) k++;
        if (k >= e) {   // cle seule : booleen vrai
            if (cap) { snprintf(out, cap, "true"); }
            found = 1;
            continue;
        }
        if (text[k] != '=') continue;
        k++;
        while (k < e && (text[k] == ' ' || text[k] == '\t')) k++;
        // Valeur : guillemets retires, commentaire final (hors guillemets) coupe, echappements.
        size_t o = 0;
        int q = 0;
        for (size_t c = k; c < e; c++) {
            char ch = text[c];
            if (ch == '"') { q = !q; continue; }
            if (!q && (ch == '#' || ch == ';')) break;
            if (ch == '\\' && c + 1 < e) {
                char nx = text[++c];
                ch = nx == 'n' ? '\n' : nx == 't' ? '\t' : nx;
            }
            if (o + 1 < cap) out[o++] = ch;
        }
        while (o > 0 && !q && (out[o - 1] == ' ' || out[o - 1] == '\t')) o--;
        if (cap) out[o] = 0;
        found = 1;
    }
    return found;
}

int gitcfg_bool(const char *v, int def) {
    if (!v) return def;
    size_t n = strlen(v);
    if (ieq(v, n, "true") || ieq(v, n, "yes") || ieq(v, n, "on") || ieq(v, n, "1")) return 1;
    if (ieq(v, n, "false") || ieq(v, n, "no") || ieq(v, n, "off") || ieq(v, n, "0") || n == 0) return 0;
    return def;
}
