// fs/gitstat.c -- statut Git des fichiers affiches, sans lancer git. Cf. gitstat.h.
//
// Deroule d'un calcul (compute_repo), dans l'ordre :
//   1. config et index ; table des chemins suivis (minuscules : le disque ignore la casse) ;
//   2. index contre HEAD : ce qui est indexe. Le cache-tree de l'index evite de relire les
//      arbres de HEAD la ou rien n'a ete indexe -- juste apres un commit, il n'y a rien a lire ;
//   3. parcours de la copie de travail : chaque fichier suivi est compare a son entree d'index,
//      chaque fichier inconnu est soit ignore (.gitignore), soit non suivi. Un dossier ignore
//      n'est pas parcouru ;
//   4. les fichiers suivis jamais rencontres sont supprimes (ou hors du parcours) ;
//   5. chaque changement remonte dans les compteurs de tous ses dossiers parents.
// Le resultat devient un instantane immuable que l'interface adopte d'un bloc.
#include "gitstat.h"
#include "gitfmt.h"
#include "zipfmt.h"   // zip_inflate : le deflate des objets Git est celui du zip
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define GS_PATH 1024
#define GS_MAX_FILE_HASH (64u << 20)   // au-dela, une date differente vaut "modifie" sans relire
#define GS_DEBOUNCE_MS   300
#define GS_DEBOUNCE_MAX  2000

// ============================== Table de chemins ==============================

// Table a adressage ouvert, cle = chemin relatif en minuscules avec '/'. Sert a la fois aux
// chemins suivis (pendant un calcul), aux instantanes et au cache des empreintes.
typedef struct { unsigned h, koff, klen, flags; int val; } PNode;
typedef struct {
    PNode     *n;
    unsigned   cap, count;
    char      *keys;
    size_t     kn, kcap;
    GitCounts *agg;
    int        nagg, aggcap;
    int        fail;
} PMap;

#define PM_EMPTY 0xFFFFFFFFu

static unsigned pm_hash(const char *k, size_t n) {
    unsigned h = 2166136261u;
    for (size_t i = 0; i < n; i++) { h ^= (unsigned char)k[i]; h *= 16777619u; }
    return h;
}

static int pm_init(PMap *m, unsigned cap) {
    memset(m, 0, sizeof(*m));
    unsigned c = 64;
    while (c < cap) c <<= 1;
    m->n = (PNode *)malloc((size_t)c * sizeof(PNode));
    if (!m->n) { m->fail = 1; return 0; }
    memset(m->n, 0xFF, (size_t)c * sizeof(PNode));
    m->cap = c;
    return 1;
}

static void pm_free(PMap *m) {
    free(m->n); free(m->keys); free(m->agg);
    memset(m, 0, sizeof(*m));
}

static int pm_find(const PMap *m, const char *k, size_t n) {
    if (!m->cap) return -1;
    unsigned h = pm_hash(k, n), mask = m->cap - 1;
    for (unsigned i = h & mask;; i = (i + 1) & mask) {
        const PNode *x = &m->n[i];
        if (x->koff == PM_EMPTY) return -1;
        if (x->h == h && x->klen == n && memcmp(m->keys + x->koff, k, n) == 0) return (int)i;
    }
}

static int pm_grow(PMap *m) {
    unsigned nc = m->cap * 2;
    PNode *nn = (PNode *)malloc((size_t)nc * sizeof(PNode));
    if (!nn) { m->fail = 1; return 0; }
    memset(nn, 0xFF, (size_t)nc * sizeof(PNode));
    for (unsigned i = 0; i < m->cap; i++) {
        PNode *x = &m->n[i];
        if (x->koff == PM_EMPTY) continue;
        unsigned j = x->h & (nc - 1);
        while (nn[j].koff != PM_EMPTY) j = (j + 1) & (nc - 1);
        nn[j] = *x;
    }
    free(m->n);
    m->n = nn; m->cap = nc;
    return 1;
}

// Indice du noeud (cree avec flags 0 et val -1 s'il manquait), ou -1 si la memoire manque.
// L'indice ne vaut que jusqu'a la prochaine insertion (la table peut grandir).
static int pm_insert(PMap *m, const char *k, size_t n) {
    if (!m->cap && !m->fail && !pm_init(m, 64)) return -1;
    if (m->fail) return -1;
    int f = pm_find(m, k, n);
    if (f >= 0) return f;
    if ((m->count + 1) * 10 > m->cap * 7 && !pm_grow(m)) return -1;
    if (m->kn + n + 1 > m->kcap) {
        size_t nc = m->kcap ? m->kcap * 2 : 8192;
        while (nc < m->kn + n + 1) nc *= 2;
        char *nk = (char *)realloc(m->keys, nc);
        if (!nk) { m->fail = 1; return -1; }
        m->keys = nk; m->kcap = nc;
    }
    unsigned h = pm_hash(k, n), mask = m->cap - 1, i = h & mask;
    while (m->n[i].koff != PM_EMPTY) i = (i + 1) & mask;
    memcpy(m->keys + m->kn, k, n);
    m->keys[m->kn + n] = 0;
    m->n[i].h = h;
    m->n[i].koff = (unsigned)m->kn;
    m->n[i].klen = (unsigned)n;
    m->n[i].flags = 0;
    m->n[i].val = -1;
    m->kn += n + 1;
    m->count++;
    return (int)i;
}

// Compteurs attaches a un noeud de dossier (crees a la demande).
static GitCounts *pm_counts(PMap *m, int node) {
    PNode *x = &m->n[node];
    if (x->val >= 0) return &m->agg[x->val];
    if (m->nagg == m->aggcap) {
        int nc = m->aggcap ? m->aggcap * 2 : 256;
        GitCounts *na = (GitCounts *)realloc(m->agg, (size_t)nc * sizeof(GitCounts));
        if (!na) { m->fail = 1; return NULL; }
        m->agg = na; m->aggcap = nc;
    }
    memset(&m->agg[m->nagg], 0, sizeof(GitCounts));
    x->val = m->nagg++;
    return &m->agg[x->val];
}

// Cle de table : minuscules ASCII, '\' -> '/'. Les noms non ASCII gardent leur casse : une
// difference de casse accentuee entre l'index et le disque est rarissime.
static size_t key_of(const char *s, size_t n, char *out, size_t cap) {
    if (n >= cap) n = cap - 1;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        else if (c == '\\') c = '/';
        out[i] = c;
    }
    out[n] = 0;
    return n;
}

// ============================== Fichiers ==============================

// "\\?\" devant un chemin de lecteur : sans lui, les API refusent tout au-dela de 260 caracteres,
// et un fichier suivi profond passerait pour supprime.
static int wpath(const char *utf8, wchar_t *w, int cap) {
    int off = 0;
    if (((utf8[0] >= 'A' && utf8[0] <= 'Z') || (utf8[0] >= 'a' && utf8[0] <= 'z')) && utf8[1] == ':') {
        wcscpy_s(w, (size_t)cap, L"\\\\?\\");
        off = 4;
    }
    int n = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, w + off, cap - off);
    if (n <= 0) return 0;
    for (wchar_t *p = w + off; *p; p++) if (*p == L'/') *p = L'\\';
    return 1;
}

#define WPATH_CAP 4200

static HANDLE open_read(const char *path) {
    wchar_t w[WPATH_CAP];
    if (!wpath(path, w, WPATH_CAP)) return INVALID_HANDLE_VALUE;
    // Tous les partages : git remplace l'index en RENOMMANT index.lock par-dessus ; un fichier
    // tenu sans FILE_SHARE_DELETE ferait echouer son commit.
    return CreateFileW(w, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                       NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
}

static unsigned char *read_whole(const char *path, size_t *outn, size_t maxn) {
    HANDLE h = open_read(path);
    if (h == INVALID_HANDLE_VALUE) return NULL;
    LARGE_INTEGER sz;
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart < 0 || (unsigned long long)sz.QuadPart > maxn) {
        CloseHandle(h);
        return NULL;
    }
    size_t n = (size_t)sz.QuadPart, got = 0;
    unsigned char *b = (unsigned char *)malloc(n + 1);
    if (!b) { CloseHandle(h); return NULL; }
    while (got < n) {
        DWORD chunk = (DWORD)((n - got) > (1u << 30) ? (1u << 30) : (n - got)), rd = 0;
        if (!ReadFile(h, b + got, chunk, &rd, NULL) || rd == 0) break;
        got += rd;
    }
    CloseHandle(h);
    if (got != n) { free(b); return NULL; }
    b[n] = 0;
    *outn = n;
    return b;
}

static int read_at(HANDLE h, unsigned long long off, void *buf, DWORD len, DWORD *got) {
    OVERLAPPED ov;
    memset(&ov, 0, sizeof(ov));
    ov.Offset = (DWORD)off;
    ov.OffsetHigh = (DWORD)(off >> 32);
    *got = 0;
    return ReadFile(h, buf, len, got, &ov) != 0;
}

static int attr_of(const char *path, WIN32_FILE_ATTRIBUTE_DATA *fa) {
    wchar_t w[WPATH_CAP];
    if (!wpath(path, w, WPATH_CAP)) return 0;
    return GetFileAttributesExW(w, GetFileExInfoStandard, fa) != 0;
}

static int is_dir_path(const char *path) {
    WIN32_FILE_ATTRIBUTE_DATA fa;
    return attr_of(path, &fa) && (fa.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
}

static int exists_path(const char *path) {
    WIN32_FILE_ATTRIBUTE_DATA fa;
    return attr_of(path, &fa);
}

// Chemin "a\b" ; renvoie 0 si trop long.
static int join(char *out, size_t cap, const char *a, const char *b) {
    int n = snprintf(out, cap, "%s\\%s", a, b);
    return n > 0 && (size_t)n < cap;
}

// Remplace les '/' d'un chemin lu dans un fichier Git, et retire la fin de ligne.
static void tidy_path(char *s) {
    size_t n = strlen(s);
    while (n && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ')) s[--n] = 0;
    for (char *p = s; *p; p++) if (*p == '/') *p = '\\';
    while (n > 3 && s[n - 1] == '\\') s[--n] = 0;
}

static int is_abs(const char *p) {
    return (p[0] && p[1] == ':') || (p[0] == '\\' && p[1] == '\\');
}

// ============================== Depot ==============================

typedef struct {
    char root[GS_PATH];       // racine de la copie de travail
    char gitdir[GS_PATH];     // .git (ou le dossier pointe par un fichier .git : worktree, sous-module)
    char commondir[GS_PATH];  // objets et branches (= gitdir, sauf pour un worktree)
} RepoLoc;

// Remonte depuis `dir` jusqu'au premier dossier qui contient un .git. 1 = trouve.
static int find_repo(const char *dir, RepoLoc *loc) {
    char cur[GS_PATH], probe[GS_PATH];
    if (snprintf(cur, sizeof(cur), "%s", dir) >= (int)sizeof(cur)) return 0;
    tidy_path(cur);
    // A l'interieur de .git lui-meme : rien a marquer.
    {
        char low[GS_PATH];
        key_of(cur, strlen(cur), low, sizeof(low));
        size_t ln = strlen(low);
        if (strstr(low, "/.git/") || (ln >= 5 && strcmp(low + ln - 5, "/.git") == 0)) return 0;
    }
    for (int guard = 0; guard < 128; guard++) {
        if (!join(probe, sizeof(probe), cur, ".git")) return 0;
        WIN32_FILE_ATTRIBUTE_DATA fa;
        if (attr_of(probe, &fa)) {
            if (fa.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                snprintf(loc->gitdir, sizeof(loc->gitdir), "%s", probe);
            } else {
                // Fichier ".git" : "gitdir: <chemin>" (worktree, sous-module).
                size_t n = 0;
                unsigned char *t = read_whole(probe, &n, 4096);
                if (!t) return 0;
                char *g = strstr((char *)t, "gitdir:");
                if (!g) { free(t); return 0; }
                g += 7;
                while (*g == ' ') g++;
                char tmp[GS_PATH];
                snprintf(tmp, sizeof(tmp), "%s", g);
                free(t);
                tidy_path(tmp);
                if (is_abs(tmp)) snprintf(loc->gitdir, sizeof(loc->gitdir), "%s", tmp);
                else if (!join(loc->gitdir, sizeof(loc->gitdir), cur, tmp)) return 0;
            }
            snprintf(loc->root, sizeof(loc->root), "%s", cur);
            char head[GS_PATH];
            if (!join(head, sizeof(head), loc->gitdir, "HEAD") || !exists_path(head)) return 0;
            // Worktree : les objets et les branches sont dans le depot principal.
            char cd[GS_PATH];
            snprintf(loc->commondir, sizeof(loc->commondir), "%s", loc->gitdir);
            if (join(cd, sizeof(cd), loc->gitdir, "commondir")) {
                size_t n = 0;
                unsigned char *t = read_whole(cd, &n, 4096);
                if (t) {
                    char tmp[GS_PATH];
                    snprintf(tmp, sizeof(tmp), "%s", (char *)t);
                    free(t);
                    tidy_path(tmp);
                    if (is_abs(tmp)) snprintf(loc->commondir, sizeof(loc->commondir), "%s", tmp);
                    else join(loc->commondir, sizeof(loc->commondir), loc->gitdir, tmp);
                }
            }
            return 1;
        }
        // Dossier parent ; "C:\x" devient "C:", ce qui teste encore "C:\.git".
        char *bs = strrchr(cur, '\\');
        if (!bs) return 0;
        *bs = 0;
        if (!cur[0]) return 0;
    }
    return 0;
}

// Seuls les depots sur un disque LOCAL sont suivis (cf. gitstat.h).
static int local_path(const char *dir) {
    if (!dir[0] || dir[1] != ':') return 0;
    wchar_t r[4] = { (wchar_t)dir[0], L':', L'\\', 0 };
    UINT t = GetDriveTypeW(r);
    return t == DRIVE_FIXED || t == DRIVE_REMOVABLE || t == DRIVE_RAMDISK;
}

// ============================== Objets ==============================

typedef struct {
    char               path[GS_PATH];   // .idx
    unsigned long long size, mtime;
    unsigned char     *idx;
    size_t             idxn;
    HANDLE             hpack;           // ouvert le temps d'un calcul seulement (cf. store_close)
    unsigned long long packsize;
    int                seen;
} Pack;

typedef struct { int pack; unsigned long long off; int type; unsigned char *data; size_t n; } CacheSlot;
#define GS_CACHE_SLOTS 256

typedef struct {
    char      objdir[4][GS_PATH];
    int       nobj;
    Pack     *packs;
    int       npacks, packcap;
    CacheSlot cache[GS_CACHE_SLOTS];
    size_t    cache_bytes;
} Store;

static void store_drop_cache(Store *s) {
    for (int i = 0; i < GS_CACHE_SLOTS; i++) { free(s->cache[i].data); s->cache[i].data = NULL; }
    s->cache_bytes = 0;
}

// Ferme les paquets et vide le cache des deltas. Appele a la FIN de chaque calcul : un paquet
// tenu ouvert entre deux calculs empecherait `git gc` de le supprimer -- et Git pour Windows
// demande alors a l'utilisateur s'il faut reessayer.
static void store_close(Store *s) {
    for (int i = 0; i < s->npacks; i++)
        if (s->packs[i].hpack && s->packs[i].hpack != INVALID_HANDLE_VALUE) {
            CloseHandle(s->packs[i].hpack);
            s->packs[i].hpack = NULL;
        }
    store_drop_cache(s);
}

static void store_free(Store *s) {
    store_close(s);
    for (int i = 0; i < s->npacks; i++) free(s->packs[i].idx);
    free(s->packs);
    memset(s, 0, sizeof(*s));
}

// Liste les paquets (les .idx ne changent jamais une fois ecrits : on garde ceux deja lus).
static void store_refresh(Store *s, const char *commondir) {
    s->nobj = 0;
    if (!join(s->objdir[0], GS_PATH, commondir, "objects")) return;
    s->nobj = 1;
    // Depots "alternates" : des objets partages avec un autre depot.
    char alt[GS_PATH];
    if (join(alt, sizeof(alt), s->objdir[0], "info\\alternates")) {
        size_t n = 0;
        unsigned char *t = read_whole(alt, &n, 65536);
        if (t) {
            char *line = (char *)t;
            while (line && *line && s->nobj < 4) {
                char *nl = strchr(line, '\n');
                if (nl) *nl = 0;
                if (line[0] && line[0] != '#') {
                    char tmp[GS_PATH];
                    snprintf(tmp, sizeof(tmp), "%s", line);
                    tidy_path(tmp);
                    if (is_abs(tmp)) snprintf(s->objdir[s->nobj], GS_PATH, "%s", tmp);
                    else join(s->objdir[s->nobj], GS_PATH, s->objdir[0], tmp);
                    s->nobj++;
                }
                line = nl ? nl + 1 : NULL;
            }
            free(t);
        }
    }
    for (int i = 0; i < s->npacks; i++) s->packs[i].seen = 0;
    for (int d = 0; d < s->nobj; d++) {
        char pat[GS_PATH];
        if (!join(pat, sizeof(pat), s->objdir[d], "pack\\*.idx")) continue;
        wchar_t w[WPATH_CAP];
        if (!wpath(pat, w, WPATH_CAP)) continue;
        WIN32_FIND_DATAW fd;
        HANDLE fh = FindFirstFileExW(w, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL, 0);
        if (fh == INVALID_HANDLE_VALUE) continue;
        do {
            char name[600], full[GS_PATH];
            if (WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, name, sizeof(name), NULL, NULL) <= 0) continue;
            snprintf(full, sizeof(full), "%s\\pack\\%s", s->objdir[d], name);
            unsigned long long sz = ((unsigned long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
            unsigned long long mt = ((unsigned long long)fd.ftLastWriteTime.dwHighDateTime << 32) | fd.ftLastWriteTime.dwLowDateTime;
            int k = -1;
            for (int i = 0; i < s->npacks; i++)
                if (strcmp(s->packs[i].path, full) == 0) { k = i; break; }
            if (k >= 0 && s->packs[k].size == sz && s->packs[k].mtime == mt) { s->packs[k].seen = 1; continue; }
            size_t n = 0;
            unsigned char *idx = read_whole(full, &n, (size_t)1 << 31);
            if (!idx) continue;
            if (k < 0) {
                if (s->npacks == s->packcap) {
                    int nc = s->packcap ? s->packcap * 2 : 8;
                    Pack *np = (Pack *)realloc(s->packs, (size_t)nc * sizeof(Pack));
                    if (!np) { free(idx); continue; }
                    s->packs = np; s->packcap = nc;
                }
                k = s->npacks++;
                memset(&s->packs[k], 0, sizeof(Pack));
                snprintf(s->packs[k].path, GS_PATH, "%s", full);
            } else free(s->packs[k].idx);
            s->packs[k].idx = idx;
            s->packs[k].idxn = n;
            s->packs[k].size = sz;
            s->packs[k].mtime = mt;
            s->packs[k].seen = 1;
        } while (FindNextFileW(fh, &fd));
        FindClose(fh);
    }
    // Paquets disparus (git gc) : oublies.
    for (int i = 0; i < s->npacks;) {
        if (!s->packs[i].seen) {
            free(s->packs[i].idx);
            s->packs[i] = s->packs[--s->npacks];
        } else i++;
    }
}

static int pack_open(Pack *p) {
    if (p->hpack == INVALID_HANDLE_VALUE) return 0;
    if (p->hpack) return 1;
    char pk[GS_PATH];
    size_t n = strlen(p->path);
    if (n < 4 || n >= sizeof(pk)) return 0;
    memcpy(pk, p->path, n - 4);
    memcpy(pk + n - 4, ".pack", 6);
    p->hpack = open_read(pk);
    if (p->hpack == INVALID_HANDLE_VALUE) return 0;
    LARGE_INTEGER sz;
    if (!GetFileSizeEx(p->hpack, &sz)) { CloseHandle(p->hpack); p->hpack = INVALID_HANDLE_VALUE; return 0; }
    p->packsize = (unsigned long long)sz.QuadPart;
    return 1;
}

// Flux zlib : en-tete de 2 octets, puis deflate brut.
static int zlib_ok(const unsigned char *p, size_t n) {
    return n >= 2 && (p[0] & 0x0F) == 8 && (((unsigned)p[0] << 8) | p[1]) % 31 == 0;
}

// Decompresse `size` octets depuis la position `pos` du paquet.
static unsigned char *pack_inflate(Pack *p, unsigned long long pos, unsigned long long size) {
    if (size > (512ull << 20) || pos >= p->packsize) return NULL;
    unsigned long long room = p->packsize - pos;
    unsigned long long guess = size + size / 8 + 1024;
    unsigned char *dst = (unsigned char *)malloc(size ? (size_t)size : 1);
    if (!dst) return NULL;
    for (int attempt = 0; attempt < 2; attempt++) {
        if (guess > room) guess = room;
        unsigned char *src = (unsigned char *)malloc((size_t)guess);
        if (!src) break;
        DWORD got = 0;
        int ok = read_at(p->hpack, pos, src, (DWORD)guess, &got) && got == guess;
        long long r = -1;
        if (ok && zlib_ok(src, got)) r = zip_inflate(src + 2, got - 2, dst, (size_t)size);
        free(src);
        if (r == (long long)size) return dst;
        if (guess >= room) break;
        guess = size * 2 + 65536;   // flux plus long que prevu : on relit plus large, une fois
    }
    free(dst);
    return NULL;
}

static int store_read(Store *s, const unsigned char sha[20], int depth, int *type,
                      unsigned char **data, size_t *size);

static int pack_read(Store *s, int pi, unsigned long long off, int depth, int *type,
                     unsigned char **data, size_t *size) {
    if (depth > 64) return 0;
    Pack *p = &s->packs[pi];
    // Cache des objets reconstruits : une chaine de deltas repasse sans cesse par les memes bases.
    unsigned slot = (unsigned)((off * 2654435761u) ^ (unsigned)pi) % GS_CACHE_SLOTS;
    CacheSlot *cs = &s->cache[slot];
    if (cs->data && cs->pack == pi && cs->off == off) {
        *data = (unsigned char *)malloc(cs->n ? cs->n : 1);
        if (!*data) return 0;
        memcpy(*data, cs->data, cs->n);
        *size = cs->n; *type = cs->type;
        return 1;
    }
    if (!pack_open(p)) return 0;
    unsigned char hdr[64];
    DWORD got = 0;
    if (!read_at(p->hpack, off, hdr, sizeof(hdr), &got) || got < 2) return 0;
    int t; unsigned long long sz; size_t hl;
    if (!gitpack_entry(hdr, got, &t, &sz, &hl)) return 0;
    unsigned long long pos = off + hl, base_off = 0;
    unsigned char base_sha[20];
    if (t == GIT_OBJ_OFS_DELTA) {
        unsigned long long ofs; size_t ol;
        if (!gitpack_ofs(hdr + hl, got - hl, &ofs, &ol) || ofs == 0 || ofs > off) return 0;
        base_off = off - ofs;
        pos += ol;
    } else if (t == GIT_OBJ_REF_DELTA) {
        if (got - hl < 20) return 0;
        memcpy(base_sha, hdr + hl, 20);
        pos += 20;
    } else if (t < GIT_OBJ_COMMIT || t > GIT_OBJ_TAG) return 0;
    unsigned char *raw = pack_inflate(p, pos, sz);
    if (!raw) return 0;
    if (t == GIT_OBJ_OFS_DELTA || t == GIT_OBJ_REF_DELTA) {
        int bt; unsigned char *b; size_t bn;
        int ok = (t == GIT_OBJ_OFS_DELTA) ? pack_read(s, pi, base_off, depth + 1, &bt, &b, &bn)
                                          : store_read(s, base_sha, depth + 1, &bt, &b, &bn);
        if (!ok) { free(raw); return 0; }
        unsigned char *r;
        long long rn = gitdelta_apply(b, bn, raw, (size_t)sz, &r);
        free(b); free(raw);
        if (rn < 0) return 0;
        raw = r; sz = (unsigned long long)rn; t = bt;
    }
    *data = raw; *size = (size_t)sz; *type = t;
    // On garde une copie des petits objets (les arbres et les bases de delta).
    if (sz <= (1u << 20) && s->cache_bytes + sz <= (48u << 20)) {
        unsigned char *c = (unsigned char *)malloc(sz ? (size_t)sz : 1);
        if (c) {
            if (cs->data) s->cache_bytes -= cs->n;
            free(cs->data);
            memcpy(c, raw, (size_t)sz);
            cs->data = c; cs->n = (size_t)sz; cs->pack = pi; cs->off = off; cs->type = t;
            s->cache_bytes += (size_t)sz;
        }
    }
    return 1;
}

static int loose_read(const char *objdir, const unsigned char sha[20], int *type,
                      unsigned char **data, size_t *size) {
    char hex[41], path[GS_PATH];
    gitsha_to_hex(sha, hex);
    if (snprintf(path, sizeof(path), "%s\\%.2s\\%s", objdir, hex, hex + 2) >= (int)sizeof(path)) return 0;
    size_t n = 0;
    unsigned char *z = read_whole(path, &n, 256u << 20);
    if (!z) return 0;
    if (!zlib_ok(z, n)) { free(z); return 0; }
    // Taille decompressee inconnue avant lecture : on agrandit jusqu'a ce que ca tienne.
    size_t cap = n * 4 + 4096;
    for (int i = 0; i < 12; i++, cap *= 4) {
        unsigned char *d = (unsigned char *)malloc(cap);
        if (!d) break;
        long long r = zip_inflate(z + 2, n - 2, d, cap);
        if (r >= 0) {
            size_t hl, sz; int t;
            if (!gitobj_header(d, (size_t)r, &t, &sz, &hl) || hl + sz != (size_t)r) { free(d); break; }
            memmove(d, d + hl, sz);
            free(z);
            *data = d; *size = sz; *type = t;
            return 1;
        }
        free(d);
        if (cap > (256u << 20)) break;
    }
    free(z);
    return 0;
}

static int store_read(Store *s, const unsigned char sha[20], int depth, int *type,
                      unsigned char **data, size_t *size) {
    for (int i = 0; i < s->npacks; i++) {
        unsigned long long off;
        if (gitpack_idx_find(s->packs[i].idx, s->packs[i].idxn, sha, &off) == 1)
            return pack_read(s, i, off, depth, type, data, size);
    }
    for (int d = 0; d < s->nobj; d++)
        if (loose_read(s->objdir[d], sha, type, data, size)) return 1;
    return 0;
}

// ============================== HEAD ==============================

enum { HEAD_UNKNOWN = 0, HEAD_OK, HEAD_UNBORN };

// Resout une reference ("refs/heads/main") en empreinte : fichier libre, puis packed-refs.
static int resolve_ref(const RepoLoc *loc, const char *ref, unsigned char sha[20], int depth) {
    if (depth > 5) return 0;
    const char *bases[2] = { loc->gitdir, loc->commondir };
    for (int b = 0; b < 2; b++) {
        char p[GS_PATH], rr[GS_PATH];
        snprintf(rr, sizeof(rr), "%s", ref);
        for (char *c = rr; *c; c++) if (*c == '/') *c = '\\';
        if (!join(p, sizeof(p), bases[b], rr)) continue;
        size_t n = 0;
        unsigned char *t = read_whole(p, &n, 4096);
        if (!t) continue;
        int ok = 0;
        if (n >= 40 && githex_to_sha((char *)t, sha)) ok = 1;
        else if (strncmp((char *)t, "ref:", 4) == 0) {
            char nx[GS_PATH];
            const char *q = (char *)t + 4;
            while (*q == ' ') q++;
            snprintf(nx, sizeof(nx), "%s", q);
            size_t l = strlen(nx);
            while (l && (nx[l - 1] == '\n' || nx[l - 1] == '\r' || nx[l - 1] == ' ')) nx[--l] = 0;
            ok = resolve_ref(loc, nx, sha, depth + 1);
        }
        free(t);
        if (ok) return 1;
    }
    char pr[GS_PATH];
    if (!join(pr, sizeof(pr), loc->commondir, "packed-refs")) return 0;
    size_t n = 0;
    unsigned char *t = read_whole(pr, &n, 64u << 20);
    if (!t) return 0;
    size_t rl = strlen(ref);
    int ok = 0;
    char *line = (char *)t;
    while (line && *line) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        size_t ll = strlen(line);
        if (ll && line[ll - 1] == '\r') line[--ll] = 0;
        if (ll >= 41 + rl && line[40] == ' ' && strcmp(line + 41, ref) == 0 && githex_to_sha(line, sha)) { ok = 1; break; }
        line = nl ? nl + 1 : NULL;
    }
    free(t);
    return ok;
}

// Lit HEAD : nom de branche (ou empreinte courte) et commit. Renvoie HEAD_*.
static int read_head(const RepoLoc *loc, char *branch, size_t bcap, int *detached, unsigned char commit[20]) {
    char p[GS_PATH];
    branch[0] = 0;
    *detached = 0;
    if (!join(p, sizeof(p), loc->gitdir, "HEAD")) return HEAD_UNKNOWN;
    size_t n = 0;
    unsigned char *t = read_whole(p, &n, 4096);
    if (!t) return HEAD_UNKNOWN;
    int st = HEAD_UNKNOWN;
    if (strncmp((char *)t, "ref:", 4) == 0) {
        char ref[GS_PATH];
        const char *q = (char *)t + 4;
        while (*q == ' ') q++;
        snprintf(ref, sizeof(ref), "%s", q);
        size_t l = strlen(ref);
        while (l && (ref[l - 1] == '\n' || ref[l - 1] == '\r' || ref[l - 1] == ' ')) ref[--l] = 0;
        snprintf(branch, bcap, "%s", strncmp(ref, "refs/heads/", 11) == 0 ? ref + 11 : ref);
        // Branche sans aucun commit (depot neuf) : tout ce qui est indexe est nouveau.
        st = resolve_ref(loc, ref, commit, 0) ? HEAD_OK : HEAD_UNBORN;
    } else if (n >= 40 && githex_to_sha((char *)t, commit)) {
        char hex[41];
        gitsha_to_hex(commit, hex);
        snprintf(branch, bcap, "%.7s", hex);
        *detached = 1;
        st = HEAD_OK;
    }
    free(t);
    return st;
}

// ============================== Calcul ==============================

#define ES_SEEN      0x01   // rencontre pendant le parcours
#define ES_HEAD_SAME 0x02
#define ES_HEAD_MOD  0x04
#define ES_WT_MOD    0x08
#define ES_WT_DEL    0x10

typedef struct { unsigned long long ft, size; int clean; } Verdict;

typedef struct {
    PMap     map;       // chemin -> indice dans v
    Verdict *v;
    int      n, cap;
} VerdictCache;

typedef struct {
    const RepoLoc  *loc;
    Store          *store;
    VerdictCache   *vc;
    volatile LONG  *stop;
    GitIndex        ix;
    unsigned char  *es;          // etat par entree d'index (ES_*)
    PMap            tracked;     // chemins suivis (fichiers ; dossiers avec GSF_DIR)
    PMap            out;         // resultat
    unsigned        index_mtime_s;
    int             icase;
    GitIgnoreList  *ign;         // pile des regles : [0] global, [1] info/exclude, puis .gitignore
    int             nign, igncap;
    char            rel[4096];   // chemin relatif courant (parcours), separateurs '/'
    size_t          rel_len;
    char            key[4096];   // tampons de travail du parcours (cf. walk_dir)
    char            abs[GS_PATH * 4];
    int             failed;
} Compute;

static int out_flag(Compute *c, const char *path, size_t len, unsigned flags) {
    char k[4096];
    size_t kl = key_of(path, len, k, sizeof(k));
    int i = pm_insert(&c->out, k, kl);
    if (i < 0) { c->failed = 1; return -1; }
    c->out.n[i].flags |= flags;
    return i;
}

// Index contre HEAD, dossier par dossier.
static int head_walk(Compute *c, const unsigned char tree[20], char *prefix, size_t plen, int depth) {
    if (depth > 200 || *c->stop) return 0;
    const GitCacheTree *ct = gitidx_tree_find(&c->ix, prefix, plen);
    if (ct && ct->entry_count >= 0 && memcmp(ct->sha, tree, 20) == 0) {
        // Rien d'indexe sous ce dossier depuis HEAD : inutile d'en lire l'arbre.
        int lo, hi;
        gitidx_prefix_range(&c->ix, prefix, plen, &lo, &hi);
        for (int i = lo; i < hi; i++) c->es[i] |= ES_HEAD_SAME;
        return 1;
    }
    int type; unsigned char *data; size_t n;
    if (!store_read(c->store, tree, 0, &type, &data, &n)) return 0;
    if (type != GIT_OBJ_TREE) { free(data); return 0; }
    const unsigned char *p = data, *end = data + n;
    GitTreeEnt te;
    int r, ok = 1;
    while ((r = gittree_next(&p, end, &te)) == 1) {
        if (plen + te.name_len + 2 >= 4096) { ok = 0; break; }
        memcpy(prefix + plen, te.name, te.name_len);
        size_t l = plen + te.name_len;
        if (te.mode == 040000) {
            prefix[l] = '/';
            prefix[l + 1] = 0;
            if (!head_walk(c, te.sha, prefix, l + 1, depth + 1)) { ok = 0; break; }
        } else {
            prefix[l] = 0;
            int i = gitidx_find(&c->ix, prefix, l);
            if (i < 0) {
                out_flag(c, prefix, l, GSF_IX_DEL);   // dans HEAD, plus dans l'index
            } else {
                for (; i < c->ix.count && c->ix.e[i].path_len == l && memcmp(c->ix.e[i].path, prefix, l) == 0; i++) {
                    if (c->ix.e[i].stage != 0) continue;   // conflit : traite a part
                    int same = memcmp(c->ix.e[i].sha, te.sha, 20) == 0 && c->ix.e[i].mode == te.mode;
                    c->es[i] |= same ? ES_HEAD_SAME : ES_HEAD_MOD;
                }
            }
        }
        prefix[plen] = 0;
    }
    if (r < 0) ok = 0;
    free(data);
    return ok;
}

static unsigned long long ft_u64(FILETIME ft) {
    return ((unsigned long long)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
}

// Le contenu a-t-il change ? Empreinte du fichier, brute puis avec fins de ligne normalisees.
static int content_differs(Compute *c, const GitIndexEntry *e, const char *abs, const char *key,
                           size_t kl, unsigned long long ft, unsigned long long size) {
    VerdictCache *vc = c->vc;
    int vi = pm_find(&vc->map, key, kl);
    if (vi >= 0) {
        Verdict *v = &vc->v[vc->map.n[vi].val];
        if (v->ft == ft && v->size == size) return !v->clean;
    }
    int differs = 1;
    if (size <= GS_MAX_FILE_HASH) {
        size_t n = 0;
        unsigned char *b = read_whole(abs, &n, GS_MAX_FILE_HASH);
        if (b) {
            unsigned char h[20];
            gitblob_sha1(b, n, h);
            if (memcmp(h, e->sha, 20) == 0) differs = 0;
            else if (memchr(b, '\r', n)) {
                gitblob_sha1_lf(b, n, h);
                if (memcmp(h, e->sha, 20) == 0) differs = 0;
            }
            free(b);
        } else return 1;   // illisible (verrouille ?) : pas de verdict a retenir
    }
    // Verdict retenu pour cette date et cette taille : le prochain calcul ne relira pas.
    int ni = pm_insert(&vc->map, key, kl);
    if (ni >= 0) {
        if (vc->map.n[ni].val < 0) {
            if (vc->n == vc->cap) {
                int nc = vc->cap ? vc->cap * 2 : 256;
                Verdict *nv = (Verdict *)realloc(vc->v, (size_t)nc * sizeof(Verdict));
                if (!nv) return differs;
                vc->v = nv; vc->cap = nc;
            }
            vc->map.n[ni].val = vc->n++;
        }
        Verdict *v = &vc->v[vc->map.n[ni].val];
        v->ft = ft; v->size = size; v->clean = !differs;
    }
    return differs;
}

// Compare un fichier suivi a son entree d'index (meme logique que git : date et taille d'abord).
static void check_tracked(Compute *c, int ei, const char *abs, const char *key, size_t kl,
                          unsigned attr, FILETIME mt, unsigned long long size) {
    const GitIndexEntry *e = &c->ix.e[ei];
    if (e->flags & (GIX_ASSUME_VALID | GIX_SKIP_WORKTREE)) return;
    if (e->mode == 0160000) return;   // sous-module : son propre depot
    if ((attr & FILE_ATTRIBUTE_DIRECTORY) && !(attr & FILE_ATTRIBUTE_REPARSE_POINT)) {
        c->es[ei] |= ES_WT_MOD;   // un fichier devenu dossier
        return;
    }
    unsigned long long ft = ft_u64(mt);
    unsigned long long u = ft >= 116444736000000000ull ? ft - 116444736000000000ull : 0;
    unsigned sec = (unsigned)(u / 10000000ull), ns = (unsigned)(u % 10000000ull) * 100u;
    unsigned sz32 = (unsigned)size;
    int same_time = e->mtime_s == sec && (e->mtime_ns == 0 || e->mtime_ns == ns);
    if (same_time && e->size == sz32) {
        // "Racy git" : un fichier modifie dans la meme seconde que l'ecriture de l'index garde
        // la meme date. On ne fait confiance a la date que si elle precede l'index.
        if (e->mtime_s < c->index_mtime_s) return;
    } else if (e->size != sz32 && e->size != 0) {
        c->es[ei] |= ES_WT_MOD;   // taille differente : modifie, sans relire (comme git)
        return;
    }
    if (content_differs(c, e, abs, key, kl, ft, size)) c->es[ei] |= ES_WT_MOD;
}

typedef struct { size_t name; unsigned attr; FILETIME mt; unsigned long long size; } DEnt;

// Regles .gitignore applicables a `rel` : la liste la plus PROFONDE decide, puis les
// .gitignore parents, puis info/exclude, puis le fichier global.
static int is_ignored(Compute *c, const char *rel, int is_dir) {
    for (int i = c->nign - 1; i >= 0; i--) {
        int r = gitign_match_list(&c->ign[i], rel, is_dir, c->icase);
        if (r >= 0) return r;
    }
    return 0;
}

static int push_ignore(Compute *c, const char *text, size_t n, const char *base) {
    if (c->nign == c->igncap) {
        int nc = c->igncap ? c->igncap * 2 : 16;
        GitIgnoreList *nl = (GitIgnoreList *)realloc(c->ign, (size_t)nc * sizeof(GitIgnoreList));
        if (!nl) return 0;
        c->ign = nl; c->igncap = nc;
    }
    GitIgnoreList *l = &c->ign[c->nign];
    memset(l, 0, sizeof(*l));
    gitign_parse(l, text, n, base);
    c->nign++;
    return 1;
}

// Liste le dossier courant (c->rel) en entier, poignee fermee ensuite : on ne garde pas une
// poignee ouverte par niveau pendant la descente. Fonction a part pour que ses gros tampons ne
// restent pas sur la pile pendant la recursion. 1 = OK (*ents et *names a liberer).
static int list_dir(Compute *c, DEnt **pents, int *pne, char **pnames, int *has_gitignore) {
    char abs[GS_PATH * 4];
    if (c->rel_len) {
        if (snprintf(abs, sizeof(abs), "%s\\%s\\*", c->loc->root, c->rel) >= (int)sizeof(abs)) return 0;
    } else if (snprintf(abs, sizeof(abs), "%s\\*", c->loc->root) >= (int)sizeof(abs)) return 0;
    wchar_t w[WPATH_CAP];
    if (!wpath(abs, w, WPATH_CAP)) return 0;
    DEnt *ents = NULL; int ne = 0, ecap = 0;
    char *names = NULL; size_t nn = 0, ncap = 0;
    *has_gitignore = 0;
    WIN32_FIND_DATAW fd;
    HANDLE fh = FindFirstFileExW(w, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
    if (fh == INVALID_HANDLE_VALUE) return 0;
    do {
        const wchar_t *fn = fd.cFileName;
        if (fn[0] == L'.' && (fn[1] == 0 || (fn[1] == L'.' && fn[2] == 0))) continue;
        char name[800];
        int l = WideCharToMultiByte(CP_UTF8, 0, fn, -1, name, sizeof(name), NULL, NULL);
        if (l <= 1) continue;
        if (ne == ecap) {
            int nc = ecap ? ecap * 2 : 64;
            DEnt *nd = (DEnt *)realloc(ents, (size_t)nc * sizeof(DEnt));
            if (!nd) { c->failed = 1; break; }
            ents = nd; ecap = nc;
        }
        if (nn + (size_t)l > ncap) {
            size_t nc = ncap ? ncap * 2 : 8192;
            while (nc < nn + (size_t)l) nc *= 2;
            char *nb = (char *)realloc(names, nc);
            if (!nb) { c->failed = 1; break; }
            names = nb; ncap = nc;
        }
        memcpy(names + nn, name, (size_t)l);
        ents[ne].name = nn;
        ents[ne].attr = fd.dwFileAttributes;
        ents[ne].mt = fd.ftLastWriteTime;
        ents[ne].size = ((unsigned long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
        if (strcmp(name, ".gitignore") == 0 && !(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) *has_gitignore = 1;
        nn += (size_t)l;
        ne++;
    } while (FindNextFileW(fh, &fd));
    FindClose(fh);
    *pents = ents; *pne = ne; *pnames = names;
    return 1;
}

// Regles du .gitignore du dossier courant, empilees. 1 = une liste a ete empilee.
static int push_dir_gitignore(Compute *c) {
    char gp[GS_PATH * 4];
    if (snprintf(gp, sizeof(gp), "%s\\%s%s.gitignore", c->loc->root, c->rel, c->rel_len ? "\\" : "") >= (int)sizeof(gp))
        return 0;
    size_t n = 0;
    unsigned char *t = read_whole(gp, &n, 4u << 20);
    if (!t) return 0;
    char base[1024];
    // La base se compare aux chemins passes a is_ignored : minuscules si la casse est ignoree.
    if (c->icase) key_of(c->rel, c->rel_len, base, sizeof(base));
    else snprintf(base, sizeof(base), "%s", c->rel);
    int ok = push_ignore(c, (const char *)t, n, base);
    free(t);
    return ok;
}

// Chemin absolu de l'element courant dans c->abs (tampon de travail, pas sur la pile).
static const char *cur_abs(Compute *c, const char *suffix) {
    snprintf(c->abs, sizeof(c->abs), "%s\\%s%s", c->loc->root, c->rel, suffix);
    return c->abs;
}

// Parcours recursif. Le cadre de pile reste PETIT : les tampons vivent dans Compute (c->key,
// c->abs), valables jusqu'a l'appel recursif suivant, jamais apres.
static void walk_dir(Compute *c, int ign_region, int depth) {
    if (depth > 300 || *c->stop || c->failed) return;
    DEnt *ents = NULL; int ne = 0;
    char *names = NULL;
    int has_gitignore = 0;
    if (!list_dir(c, &ents, &ne, &names, &has_gitignore)) { free(ents); free(names); return; }
    int pushed = (has_gitignore && !ign_region) ? push_dir_gitignore(c) : 0;

    size_t save = c->rel_len;
    for (int i = 0; i < ne && !c->failed && !*c->stop; i++) {
        const char *name = names + ents[i].name;
        size_t nl = strlen(name);
        if (save + nl + 2 >= sizeof(c->rel)) continue;
        if (save) c->rel[save] = '/';
        memcpy(c->rel + save + (save ? 1 : 0), name, nl + 1);
        c->rel_len = save + (save ? 1 : 0) + nl;
        int is_dir = (ents[i].attr & FILE_ATTRIBUTE_DIRECTORY) && !(ents[i].attr & FILE_ATTRIBUTE_REPARSE_POINT);
        // Le .git de la racine n'est pas du contenu.
        if (!(save == 0 && is_dir && _stricmp(name, ".git") == 0)) {
            size_t kl = key_of(c->rel, c->rel_len, c->key, sizeof(c->key));
            int tn = pm_find(&c->tracked, c->key, kl);
            // Les regles comparent avec ou sans casse selon core.ignorecase ; la cle, elle, est
            // toujours en minuscules -- d'ou un chemin a la casse d'origine pour les regles.
            const char *mrel = c->icase ? c->key : c->rel;
            if (tn >= 0 && (c->tracked.n[tn].flags & GSF_DIR)) {
                if (is_dir) {
                    int ig = ign_region || is_ignored(c, mrel, 1);
                    walk_dir(c, ig, depth + 1);
                } else if (!ign_region && !is_ignored(c, mrel, 0)) {
                    // Un dossier suivi remplace par un fichier : ses fichiers passent pour
                    // supprimes (passe des "jamais vus"), le fichier est nouveau.
                    out_flag(c, c->rel, c->rel_len, GSF_UNTRACKED);
                }
            } else if (tn >= 0) {
                int ei = c->tracked.n[tn].val;
                const GitIndexEntry *e0 = &c->ix.e[ei];
                for (int k = ei; k < c->ix.count && c->ix.e[k].path_len == e0->path_len &&
                                 _strnicmp(c->ix.e[k].path, e0->path, e0->path_len) == 0; k++)
                    c->es[k] |= ES_SEEN;
                if (e0->stage == 0)
                    check_tracked(c, ei, cur_abs(c, ""), c->key, kl, ents[i].attr, ents[i].mt, ents[i].size);
            } else if (is_dir) {
                if (ign_region || is_ignored(c, mrel, 1)) {
                    out_flag(c, c->rel, c->rel_len, GSF_IGNORED | GSF_DIR);
                } else if (exists_path(cur_abs(c, "\\.git"))) {
                    // Un depot dans le depot : git le montre comme UN element non suivi, sans
                    // regarder dedans.
                    out_flag(c, c->rel, c->rel_len, GSF_UNTRACKED | GSF_DIR);
                } else {
                    walk_dir(c, 0, depth + 1);
                }
            } else {
                out_flag(c, c->rel, c->rel_len,
                         (ign_region || is_ignored(c, mrel, 0)) ? GSF_IGNORED : GSF_UNTRACKED);
            }
        }
        c->rel_len = save;
        c->rel[save] = 0;
    }
    if (pushed) { c->nign--; gitign_free(&c->ign[c->nign]); }
    free(ents);
    free(names);
}

static void load_ignore_file(Compute *c, const char *path) {
    size_t n = 0;
    unsigned char *t = read_whole(path, &n, 4u << 20);
    push_ignore(c, t ? (const char *)t : "", t ? n : 0, "");
    free(t);
}

// Dossier personnel de l'utilisateur, tel que git le cherche (HOME d'abord).
static int home_dir(char *out, size_t cap) {
    wchar_t w[GS_PATH];
    DWORD n = GetEnvironmentVariableW(L"HOME", w, GS_PATH);
    if (n == 0 || n >= GS_PATH) n = GetEnvironmentVariableW(L"USERPROFILE", w, GS_PATH);
    if (n == 0 || n >= GS_PATH) return 0;
    return WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)cap, NULL, NULL) > 0;
}

static unsigned char *read_global_config(size_t *n) {
    char home[GS_PATH], p[GS_PATH];
    if (!home_dir(home, sizeof(home)) || !join(p, sizeof(p), home, ".gitconfig")) return NULL;
    return read_whole(p, n, 1u << 20);
}

typedef struct {
    PMap      map;
    char      root[GS_PATH];
    size_t    root_len;
    char      branch[128];
    int       detached, busy, unsupported;
    GitCounts total;
} Snap;

static void snap_free(Snap *s) {
    if (!s) return;
    pm_free(&s->map);
    free(s);
}

// Le calcul complet d'un depot. Renvoie un instantane (a liberer par snap_free) ou NULL.
static Snap *compute_repo(const RepoLoc *loc, Store *store, VerdictCache *vc, volatile LONG *stop) {
    Snap *snap = (Snap *)calloc(1, sizeof(Snap));
    if (!snap) return NULL;
    snprintf(snap->root, sizeof(snap->root), "%s", loc->root);
    snap->root_len = strlen(snap->root);
    unsigned char commit[20];
    int hs = read_head(loc, snap->branch, sizeof(snap->branch), &snap->detached, commit);

    Compute c;
    memset(&c, 0, sizeof(c));
    c.loc = loc; c.store = store; c.vc = vc; c.stop = stop;
    c.icase = 1;   // Windows : core.ignorecase vaut true dans tout depot cree ici

    // --- Config ---
    char excl[GS_PATH] = "";
    {
        char cp[GS_PATH], v[GS_PATH];
        size_t n = 0;
        unsigned char *g = read_global_config(&n);
        if (g) {
            if (gitcfg_get((char *)g, n, "core", NULL, "excludesfile", v, sizeof(v))) snprintf(excl, sizeof(excl), "%s", v);
            free(g);
        }
        if (join(cp, sizeof(cp), loc->commondir, "config")) {
            unsigned char *t = read_whole(cp, &n, 1u << 20);
            if (t) {
                if (gitcfg_get((char *)t, n, "core", NULL, "ignorecase", v, sizeof(v))) c.icase = gitcfg_bool(v, 1);
                if (gitcfg_get((char *)t, n, "core", NULL, "excludesfile", v, sizeof(v))) snprintf(excl, sizeof(excl), "%s", v);
                if (gitcfg_get((char *)t, n, "extensions", NULL, "objectformat", v, sizeof(v)) && _stricmp(v, "sha1") != 0)
                    snap->unsupported = 1;
                free(t);
            }
        }
    }
    if (snap->unsupported) return snap;

    // --- Index ---
    {
        char ip[GS_PATH];
        join(ip, sizeof(ip), loc->gitdir, "index");
        WIN32_FILE_ATTRIBUTE_DATA fa;
        if (attr_of(ip, &fa)) {
            unsigned long long u = ft_u64(fa.ftLastWriteTime);
            c.index_mtime_s = u >= 116444736000000000ull ? (unsigned)((u - 116444736000000000ull) / 10000000ull) : 0;
            int ok = 0;
            // Somme de controle fausse = lu pendant une reecriture : on laisse finir, et on relit.
            for (int attempt = 0; attempt < 4 && !ok; attempt++) {
                size_t n = 0;
                unsigned char *b = read_whole(ip, &n, 1u << 30);
                if (b) { ok = gitidx_parse(b, n, &c.ix); free(b); }
                if (!ok) Sleep(40);
            }
            if (!ok || c.ix.unsupported) { gitidx_free(&c.ix); snap->unsupported = 1; return snap; }
        }
    }
    if (!pm_init(&c.tracked, (unsigned)c.ix.count * 2 + 64) || !pm_init(&c.out, 1024)) goto fail;
    c.es = (unsigned char *)calloc((size_t)c.ix.count + 1, 1);
    if (!c.es) goto fail;

    // Chemins suivis, et chacun de leurs dossiers.
    for (int i = 0; i < c.ix.count; i++) {
        const GitIndexEntry *e = &c.ix.e[i];
        char k[4096];
        size_t kl = key_of(e->path, e->path_len, k, sizeof(k));
        int t = pm_insert(&c.tracked, k, kl);
        if (t < 0) goto fail;
        if (c.tracked.n[t].val < 0) c.tracked.n[t].val = i;
        c.tracked.n[t].flags |= GSF_TRACKED;
        for (size_t j = kl; j-- > 0;) {
            if (k[j] != '/') continue;
            int d = pm_insert(&c.tracked, k, j);
            if (d < 0) goto fail;
            if (c.tracked.n[d].flags & GSF_DIR) break;   // ses parents y sont deja
            c.tracked.n[d].flags |= GSF_DIR | GSF_TRACKED;
        }
    }

    // --- Index contre HEAD ---
    if (hs == HEAD_OK) {
        int type; unsigned char *data; size_t n;
        unsigned char tree[20];
        store_refresh(store, loc->commondir);
        int ok = store_read(store, commit, 0, &type, &data, &n);
        if (ok) {
            ok = type == GIT_OBJ_COMMIT && gitcommit_tree(data, n, tree);
            free(data);
        }
        if (ok) {
            char prefix[4096];
            prefix[0] = 0;
            ok = head_walk(&c, tree, prefix, 0, 0);
        }
        if (!ok) {
            // Arbre illisible (objet manquant, clone partiel) : on renonce a dire ce qui est
            // indexe plutot que d'annoncer tout le depot comme nouveau.
            pm_free(&c.out);
            if (!pm_init(&c.out, 1024)) goto fail;
            for (int i = 0; i < c.ix.count; i++) c.es[i] = (unsigned char)((c.es[i] & ~ES_HEAD_MOD) | ES_HEAD_SAME);
        }
        store_close(store);
    } else if (hs == HEAD_UNKNOWN) {
        for (int i = 0; i < c.ix.count; i++) c.es[i] |= ES_HEAD_SAME;
    }
    if (*stop) goto fail;

    // --- Copie de travail ---
    {
        char p[GS_PATH], home[GS_PATH];
        if (excl[0]) {
            char x[GS_PATH];
            snprintf(x, sizeof(x), "%s", excl);
            if (x[0] == '~' && (x[1] == '/' || x[1] == '\\') && home_dir(home, sizeof(home)))
                snprintf(p, sizeof(p), "%s\\%s", home, x + 2);
            else snprintf(p, sizeof(p), "%s", x);
            tidy_path(p);
            load_ignore_file(&c, p);
        } else {
            wchar_t xw[GS_PATH];
            DWORD xn = GetEnvironmentVariableW(L"XDG_CONFIG_HOME", xw, GS_PATH);
            char xdg[GS_PATH];
            if (xn && xn < GS_PATH && WideCharToMultiByte(CP_UTF8, 0, xw, -1, xdg, sizeof(xdg), NULL, NULL) > 0)
                snprintf(p, sizeof(p), "%s\\git\\ignore", xdg);
            else if (home_dir(home, sizeof(home))) snprintf(p, sizeof(p), "%s\\.config\\git\\ignore", home);
            else p[0] = 0;
            load_ignore_file(&c, p);
        }
        join(p, sizeof(p), loc->commondir, "info\\exclude");
        load_ignore_file(&c, p);
    }
    c.rel[0] = 0; c.rel_len = 0;
    walk_dir(&c, 0, 0);
    if (c.failed || *stop) goto fail;

    // --- Fichiers suivis jamais rencontres : supprimes, ou hors du parcours ---
    for (int i = 0; i < c.ix.count; i++) {
        const GitIndexEntry *e = &c.ix.e[i];
        if ((c.es[i] & ES_SEEN) || e->stage != 0 || (e->flags & GIX_SKIP_WORKTREE) || e->mode == 0160000) continue;
        char fa[GS_PATH * 4];
        if (snprintf(fa, sizeof(fa), "%s\\%s", loc->root, e->path) >= (int)sizeof(fa)) continue;
        WIN32_FILE_ATTRIBUTE_DATA ad;
        if (attr_of(fa, &ad)) {
            char k[4096];
            size_t kl = key_of(e->path, e->path_len, k, sizeof(k));
            check_tracked(&c, i, fa, k, kl, ad.dwFileAttributes, ad.ftLastWriteTime,
                          ((unsigned long long)ad.nFileSizeHigh << 32) | ad.nFileSizeLow);
        } else if (GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND) {
            c.es[i] |= ES_WT_DEL;
        }
    }

    // --- Entrees d'index -> resultat ---
    for (int i = 0; i < c.ix.count; i++) {
        const GitIndexEntry *e = &c.ix.e[i];
        unsigned f = 0;
        if (e->stage != 0) f = GSF_CONFLICT;
        else {
            if (c.es[i] & ES_WT_MOD) f |= GSF_WT_MOD;
            if (c.es[i] & ES_WT_DEL) f |= GSF_WT_DEL;
            if (c.es[i] & ES_HEAD_MOD) f |= GSF_IX_MOD;
            else if (!(c.es[i] & ES_HEAD_SAME)) f |= GSF_IX_ADD;
            if (e->flags & GIX_INTENT_TO_ADD) f |= GSF_IX_ADD;
        }
        if (f && out_flag(&c, e->path, e->path_len, f | GSF_TRACKED) < 0) goto fail;
    }

    // --- Compteurs des dossiers ---
    {
        // On note d'abord les noeuds de changement : creer les dossiers fait grandir la table.
        int *list = (int *)malloc(((size_t)c.out.count + 1) * sizeof(int));
        int nl = 0;
        if (!list) goto fail;
        for (unsigned i = 0; i < c.out.cap; i++) {
            const PNode *x = &c.out.n[i];
            if (x->koff == PM_EMPTY) continue;
            if (x->flags & (GSF_WT_MOD | GSF_WT_DEL | GSF_IX_ADD | GSF_IX_MOD | GSF_IX_DEL | GSF_UNTRACKED | GSF_CONFLICT))
                list[nl++] = (int)x->koff;
        }
        // Les cles sont recopiees : le tampon des cles peut lui aussi etre deplace.
        for (int li = 0; li < nl && !c.out.fail; li++) {
            char k[4096];
            snprintf(k, sizeof(k), "%s", c.out.keys + list[li]);
            size_t kl = strlen(k);
            int self = pm_find(&c.out, k, kl);
            if (self < 0) continue;
            unsigned f = c.out.n[self].flags;
            // Chaque dossier parent, jusqu'a la racine (cle vide) : coupures aux '/'.
            for (size_t j = kl + 1; j-- > 0;) {
                if (!(j == 0 || k[j] == '/')) continue;
                int d = pm_insert(&c.out, k, j);
                if (d < 0) break;
                c.out.n[d].flags |= GSF_DIR;
                GitCounts *g = pm_counts(&c.out, d);
                if (!g) break;
                g->n_any++;
                if (f & GSF_CONFLICT) g->n_conflict++;
                if (f & GSF_WT_MOD) g->n_mod++;
                if (f & (GSF_WT_DEL)) g->n_del++;
                if (f & (GSF_IX_ADD | GSF_IX_MOD | GSF_IX_DEL)) g->n_staged++;
                if (f & GSF_UNTRACKED) g->n_untracked++;
                if (j == 0) break;
            }
        }
        free(list);
        if (c.out.fail) goto fail;
        int root = pm_find(&c.out, "", 0);
        if (root >= 0 && c.out.n[root].val >= 0) snap->total = c.out.agg[c.out.n[root].val];
    }

    snap->map = c.out;
    c.out.n = NULL; c.out.keys = NULL; c.out.agg = NULL;
    pm_free(&c.tracked);
    free(c.es);
    gitidx_free(&c.ix);
    for (int i = 0; i < c.nign; i++) gitign_free(&c.ign[i]);
    free(c.ign);
    return snap;

fail:
    pm_free(&c.tracked);
    pm_free(&c.out);
    free(c.es);
    gitidx_free(&c.ix);
    for (int i = 0; i < c.nign; i++) gitign_free(&c.ign[i]);
    free(c.ign);
    store_close(store);
    snap_free(snap);
    return NULL;
}

// ============================== Lecture d'un instantane ==============================

static void mark_from(const Snap *s, int node, int is_dir, GitMark *m) {
    const PNode *x = &s->map.n[node];
    unsigned f = x->flags;
    memset(m, 0, sizeof(*m));
    m->flags = f;
    if (is_dir) {
        if (x->val >= 0) m->counts = s->map.agg[x->val];
        if (f & GSF_UNTRACKED) {   // depot imbrique : un seul element non suivi
            m->kind = GM_DIR; m->color = GC_UNTRACKED;
            m->counts.n_any = m->counts.n_untracked = 1;
            return;
        }
        if (f & GSF_IGNORED) { m->kind = GM_IGNORED; return; }
        const GitCounts *g = &m->counts;
        if (!g->n_any) return;
        m->kind = GM_DIR;
        m->color = g->n_conflict ? GC_CONFLICT : (g->n_mod || g->n_del) ? GC_MODIFIED
                 : g->n_staged ? GC_STAGED : GC_UNTRACKED;
        return;
    }
    m->kind = GM_FILE;
    if      (f & GSF_CONFLICT)                    { m->letter = '!'; m->color = GC_CONFLICT; }
    else if (f & (GSF_WT_MOD | GSF_WT_DEL))       { m->letter = (f & GSF_IX_ADD) ? 'A' : (f & GSF_WT_DEL) ? 'D' : 'M'; m->color = GC_MODIFIED; }
    else if (f & GSF_IX_ADD)                      { m->letter = 'A'; m->color = GC_STAGED; }
    else if (f & GSF_IX_MOD)                      { m->letter = 'M'; m->color = GC_STAGED; }
    else if (f & GSF_UNTRACKED)                   { m->letter = '?'; m->color = GC_UNTRACKED; }
    else if (f & GSF_IX_DEL)                      { m->letter = 'D'; m->color = GC_STAGED; }
    else if (f & GSF_IGNORED)                     { m->kind = GM_IGNORED; }
    else m->kind = GM_NONE;
}

// Cle relative de `abs` dans le depot de `s`, ou -1 si le chemin n'y est pas.
static int rel_key(const Snap *s, const char *abs, char *key, size_t cap) {
    size_t rl = s->root_len;
    if (_strnicmp(abs, s->root, rl) != 0) return -1;
    if (abs[rl] == 0) { key[0] = 0; return 0; }
    if (abs[rl] != '\\' && abs[rl] != '/') return -1;
    return (int)key_of(abs + rl + 1, strlen(abs + rl + 1), key, cap);
}

static int snap_mark(const Snap *s, const char *abs, int is_dir, GitMark *out) {
    char key[4096];
    int kl = rel_key(s, abs, key, sizeof(key));
    memset(out, 0, sizeof(*out));
    if (kl <= 0) return 0;
    int node = pm_find(&s->map, key, (size_t)kl);
    if (node >= 0) {
        mark_from(s, node, is_dir, out);
        if (out->kind != GM_NONE) return 1;
    }
    // Sous un dossier ignore : ignore aussi (le parcours ne l'a pas visite).
    for (int j = kl; j-- > 0;) {
        if (key[j] != '/') continue;
        int a = pm_find(&s->map, key, (size_t)j);
        if (a >= 0 && (s->map.n[a].flags & GSF_IGNORED)) { out->kind = GM_IGNORED; return 1; }
    }
    return 0;
}

// ============================== Fil de travail ==============================

typedef struct {
    int           used;
    RepoLoc       loc;
    Store         store;
    VerdictCache  vc;
    PMap          ignset;           // chemins ignores (filtre des notifications)
    HANDLE        hdir;             // surveillance de la racine (recursive)
    HANDLE        hev;
    OVERLAPPED    ov;
    unsigned char wbuf[32768];
    int           watching;
    HANDLE        hgdir, hgev;      // .git hors de la racine (worktree)
    OVERLAPPED    gov;
    unsigned char gbuf[4096];
    int           gwatching;
    int           dirty;
    unsigned long long due, first, next_ok;
    int           published;
} Repo;

static Repo             g_repos[GITSTAT_MAX_REPOS];
static HANDLE           g_thread, g_wake;
static volatile LONG    g_stop;
static volatile LONG    g_enabled = 1;
static CRITICAL_SECTION g_lock;
static int              g_lock_ok;
static HWND             g_hwnd_n;
static UINT             g_msg_n;
// Demandes de l'interface (sous g_lock).
static char             g_req[32][GS_PATH];
static int              g_req_n, g_req_gen, g_poke;
// Publication (sous g_lock) : un emplacement par depot, adopte par l'interface.
static Snap            *g_pending[GITSTAT_MAX_REPOS];
static int              g_pending_set[GITSTAT_MAX_REPOS];
// Cote interface seulement.
static Snap            *g_cur[GITSTAT_MAX_REPOS];

static unsigned long long now_ms64(void) { return GetTickCount64(); }

static void publish(int slot, Snap *s) {
    EnterCriticalSection(&g_lock);
    if (g_pending_set[slot]) snap_free(g_pending[slot]);   // jamais adopte : il est encore a nous
    g_pending[slot] = s;
    g_pending_set[slot] = 1;
    LeaveCriticalSection(&g_lock);
    if (g_hwnd_n) PostMessageW(g_hwnd_n, g_msg_n, 0, 0);
}

static void watch_arm(Repo *r) {
    if (r->hdir == INVALID_HANDLE_VALUE || !r->hdir) return;
    memset(&r->ov, 0, sizeof(r->ov));
    r->ov.hEvent = r->hev;
    r->watching = ReadDirectoryChangesW(r->hdir, r->wbuf, sizeof(r->wbuf), TRUE,
                    FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
                    FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE, NULL, &r->ov, NULL) != 0;
}

static void gwatch_arm(Repo *r) {
    if (r->hgdir == INVALID_HANDLE_VALUE || !r->hgdir) return;
    memset(&r->gov, 0, sizeof(r->gov));
    r->gov.hEvent = r->hgev;
    r->gwatching = ReadDirectoryChangesW(r->hgdir, r->gbuf, sizeof(r->gbuf), FALSE,
                    FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE, NULL, &r->gov, NULL) != 0;
}

static HANDLE open_dir_watch(const char *path) {
    wchar_t w[WPATH_CAP];
    if (!wpath(path, w, WPATH_CAP)) return INVALID_HANDLE_VALUE;
    return CreateFileW(w, FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                       NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, NULL);
}

static void repo_close(Repo *r) {
    if (r->hdir && r->hdir != INVALID_HANDLE_VALUE) {
        CancelIoEx(r->hdir, &r->ov);
        DWORD tmp; GetOverlappedResult(r->hdir, &r->ov, &tmp, TRUE);
        CloseHandle(r->hdir);
    }
    if (r->hgdir && r->hgdir != INVALID_HANDLE_VALUE) {
        CancelIoEx(r->hgdir, &r->gov);
        DWORD tmp; GetOverlappedResult(r->hgdir, &r->gov, &tmp, TRUE);
        CloseHandle(r->hgdir);
    }
    if (r->hev) CloseHandle(r->hev);
    if (r->hgev) CloseHandle(r->hgev);
    store_free(&r->store);
    pm_free(&r->vc.map);
    free(r->vc.v);
    pm_free(&r->ignset);
    memset(r, 0, sizeof(*r));
}

static void repo_open(Repo *r, const RepoLoc *loc) {
    memset(r, 0, sizeof(*r));
    r->used = 1;
    r->loc = *loc;
    pm_init(&r->vc.map, 1024);
    pm_init(&r->ignset, 64);
    r->hev = CreateEventW(NULL, TRUE, FALSE, NULL);
    r->hdir = open_dir_watch(loc->root);
    if (r->hev && r->hdir != INVALID_HANDLE_VALUE) watch_arm(r);
    // .git en dehors de la racine (worktree, sous-module) : surveille a part.
    size_t rl = strlen(loc->root);
    if (_strnicmp(loc->gitdir, loc->root, rl) != 0 || loc->gitdir[rl] != '\\') {
        r->hgev = CreateEventW(NULL, TRUE, FALSE, NULL);
        r->hgdir = open_dir_watch(loc->gitdir);
        if (r->hgev && r->hgdir != INVALID_HANDLE_VALUE) gwatch_arm(r);
    }
    r->dirty = 1;
    r->due = r->first = now_ms64();
}

static void mark_dirty(Repo *r) {
    unsigned long long t = now_ms64();
    if (!r->dirty) { r->dirty = 1; r->first = t; }
    r->due = t + GS_DEBOUNCE_MS;
    if (r->due > r->first + GS_DEBOUNCE_MAX) r->due = r->first + GS_DEBOUNCE_MAX;
}

// Une notification concerne-t-elle le statut ? Les ecritures de compilation dans un dossier
// ignore, et le va-et-vient des objets dans .git, n'ont pas a relancer un calcul.
static int relevant(Repo *r, const char *rel) {
    char k[4096];
    size_t kl = key_of(rel, strlen(rel), k, sizeof(k));
    if (kl >= 5 && memcmp(k, ".git/", 5) == 0) {
        const char *g = k + 5;
        return strcmp(g, "index") == 0 || strcmp(g, "head") == 0 || strcmp(g, "packed-refs") == 0 ||
               strncmp(g, "refs/", 5) == 0 || strcmp(g, "info/exclude") == 0 || strcmp(g, "config") == 0 ||
               strcmp(g, "merge_head") == 0;
    }
    for (size_t j = kl + 1; j-- > 0;) {
        if (j != kl && k[j] != '/') continue;
        if (pm_find(&r->ignset, k, j) >= 0) return 0;
    }
    return 1;
}

static void drain_notify(Repo *r, unsigned char *buf, DWORD got, int is_git) {
    if (got == 0) { mark_dirty(r); return; }   // tampon deborde : Windows ne dit plus quoi
    unsigned char *p = buf;
    for (;;) {
        FILE_NOTIFY_INFORMATION *fi = (FILE_NOTIFY_INFORMATION *)p;
        char rel[2048];
        int n = WideCharToMultiByte(CP_UTF8, 0, fi->FileName, (int)(fi->FileNameLength / sizeof(WCHAR)),
                                    rel + (is_git ? 5 : 0), (int)sizeof(rel) - 6, NULL, NULL);
        if (n > 0) {
            if (is_git) memcpy(rel, ".git\\", 5);
            rel[n + (is_git ? 5 : 0)] = 0;
            if (relevant(r, rel)) { mark_dirty(r); return; }
        }
        if (!fi->NextEntryOffset) break;
        p += fi->NextEntryOffset;
    }
}

static void run_compute(int slot) {
    Repo *r = &g_repos[slot];
    unsigned long long t0 = now_ms64();
    r->dirty = 0;
    Snap *s = compute_repo(&r->loc, &r->store, &r->vc, &g_stop);
    unsigned long long dt = now_ms64() - t0;
    // Un depot dont le calcul coute cher ne se recalcule pas a chaque sauvegarde.
    r->next_ok = now_ms64() + (dt * 2 > GS_DEBOUNCE_MS ? dt * 2 : GS_DEBOUNCE_MS);
    if (!s) return;
    // Ignores retenus pour filtrer les notifications suivantes.
    pm_free(&r->ignset);
    if (pm_init(&r->ignset, 64)) {
        for (unsigned i = 0; i < s->map.cap; i++) {
            const PNode *x = &s->map.n[i];
            if (x->koff != PM_EMPTY && (x->flags & GSF_IGNORED))
                pm_insert(&r->ignset, s->map.keys + x->koff, x->klen);
        }
    }
    r->published = 1;
    publish(slot, s);
}

// Dossier -> depot, memorise : la decouverte remonte l'arborescence a coups d'attributs.
typedef struct { char dir[GS_PATH]; int found; RepoLoc loc; } Disc;
static Disc g_disc[48];
static int  g_ndisc;

static int discover(const char *dir, RepoLoc *loc) {
    for (int i = 0; i < g_ndisc; i++)
        if (_stricmp(g_disc[i].dir, dir) == 0) { *loc = g_disc[i].loc; return g_disc[i].found; }
    int f = local_path(dir) && find_repo(dir, loc);
    int k = g_ndisc < (int)(sizeof(g_disc) / sizeof(g_disc[0])) ? g_ndisc++ : (int)(GetTickCount64() % g_ndisc);
    snprintf(g_disc[k].dir, GS_PATH, "%s", dir);
    g_disc[k].found = f;
    if (f) g_disc[k].loc = *loc;
    return f;
}

static void apply_requests(void) {
    char dirs[32][GS_PATH];
    int n, poke;
    EnterCriticalSection(&g_lock);
    n = g_req_n;
    memcpy(dirs, g_req, sizeof(dirs[0]) * (size_t)n);
    poke = g_poke;
    g_poke = 0;
    LeaveCriticalSection(&g_lock);
    if (poke) g_ndisc = 0;   // un `git init` a peut-etre eu lieu
    RepoLoc want[GITSTAT_MAX_REPOS];
    int nw = 0;
    if (g_enabled) {
        for (int i = 0; i < n && nw < GITSTAT_MAX_REPOS; i++) {
            RepoLoc l;
            if (!discover(dirs[i], &l)) continue;
            int dup = 0;
            for (int j = 0; j < nw; j++) if (_stricmp(want[j].gitdir, l.gitdir) == 0) dup = 1;
            if (!dup) want[nw++] = l;
        }
    }
    // Depots qui ne sont plus affiches : fermes, leur instantane retire.
    for (int s = 0; s < GITSTAT_MAX_REPOS; s++) {
        if (!g_repos[s].used) continue;
        int keep = 0;
        for (int j = 0; j < nw; j++) if (_stricmp(want[j].gitdir, g_repos[s].loc.gitdir) == 0) keep = 1;
        if (!keep) {
            repo_close(&g_repos[s]);
            publish(s, NULL);
        } else if (poke && !g_repos[s].watching) mark_dirty(&g_repos[s]);
    }
    for (int j = 0; j < nw; j++) {
        int have = 0, free_slot = -1;
        for (int s = 0; s < GITSTAT_MAX_REPOS; s++) {
            if (g_repos[s].used && _stricmp(want[j].gitdir, g_repos[s].loc.gitdir) == 0) have = 1;
            if (!g_repos[s].used && free_slot < 0) free_slot = s;
        }
        if (have || free_slot < 0) continue;
        repo_open(&g_repos[free_slot], &want[j]);
        // La branche s'affiche tout de suite ; les marques suivront le calcul complet.
        Snap *q = (Snap *)calloc(1, sizeof(Snap));
        if (q) {
            unsigned char cm[20];
            snprintf(q->root, sizeof(q->root), "%s", want[j].root);
            q->root_len = strlen(q->root);
            read_head(&want[j], q->branch, sizeof(q->branch), &q->detached, cm);
            q->busy = 1;
            publish(free_slot, q);
        }
    }
}

static DWORD WINAPI gs_thread(LPVOID arg) {
    (void)arg;
    while (!g_stop) {
        HANDLE hs[1 + 2 * GITSTAT_MAX_REPOS];
        int who[1 + 2 * GITSTAT_MAX_REPOS];
        int nh = 0;
        hs[nh] = g_wake; who[nh++] = -1;
        unsigned long long now = now_ms64(), wake_at = ~0ull;
        for (int s = 0; s < GITSTAT_MAX_REPOS; s++) {
            Repo *r = &g_repos[s];
            if (!r->used) continue;
            if (r->watching) { hs[nh] = r->hev; who[nh++] = s; }
            if (r->gwatching) { hs[nh] = r->hgev; who[nh++] = s + 100; }
            if (r->dirty) {
                unsigned long long at = r->due > r->next_ok ? r->due : r->next_ok;
                if (at < wake_at) wake_at = at;
            }
        }
        DWORD timeout = wake_at == ~0ull ? INFINITE : (wake_at <= now ? 0 : (DWORD)(wake_at - now));
        DWORD w = WaitForMultipleObjects((DWORD)nh, hs, FALSE, timeout);
        if (g_stop) break;
        if (w >= WAIT_OBJECT_0 && w < WAIT_OBJECT_0 + (DWORD)nh) {
            int k = (int)(w - WAIT_OBJECT_0);
            if (who[k] == -1) {
                // Remis a zero AVANT de lire les demandes : une demande arrivee entre-temps
                // re-signale l'evenement, rien n'est perdu.
                ResetEvent(g_wake);
                apply_requests();
            } else if (who[k] >= 100) {
                Repo *r = &g_repos[who[k] - 100];
                DWORD got = 0;
                if (GetOverlappedResult(r->hgdir, &r->gov, &got, FALSE)) drain_notify(r, r->gbuf, got, 1);
                else mark_dirty(r);
                ResetEvent(r->hgev);
                gwatch_arm(r);
            } else {
                Repo *r = &g_repos[who[k]];
                DWORD got = 0;
                if (GetOverlappedResult(r->hdir, &r->ov, &got, FALSE)) drain_notify(r, r->wbuf, got, 0);
                else { mark_dirty(r); r->watching = 0; }   // racine disparue : on se rabat sur le reveil au focus
                ResetEvent(r->hev);
                if (r->watching || got) watch_arm(r);
            }
        }
        now = now_ms64();
        for (int s = 0; s < GITSTAT_MAX_REPOS && !g_stop; s++) {
            Repo *r = &g_repos[s];
            if (r->used && r->dirty && now >= r->due && now >= r->next_ok) run_compute(s);
        }
    }
    return 0;
}

void gitstat_start(HWND hwnd, UINT msg) {
    if (g_thread) return;
    InitializeCriticalSection(&g_lock);
    g_lock_ok = 1;
    g_hwnd_n = hwnd;
    g_msg_n = msg;
    g_wake = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!g_wake) return;
    g_thread = CreateThread(NULL, 1u << 20, gs_thread, NULL, 0, NULL);
    // Fil refuse : la fonction est simplement absente, l'application continue sans.
    if (!g_thread) { CloseHandle(g_wake); g_wake = NULL; }
}

void gitstat_stop(void) {
    if (!g_thread) return;
    InterlockedExchange(&g_stop, 1);
    SetEvent(g_wake);
    if (WaitForSingleObject(g_thread, 3000) != WAIT_OBJECT_0) return;   // fil coince : fuir plutot que detruire sous lui
    CloseHandle(g_thread);
    g_thread = NULL;
    for (int s = 0; s < GITSTAT_MAX_REPOS; s++) {
        if (g_repos[s].used) repo_close(&g_repos[s]);
        if (g_pending_set[s]) snap_free(g_pending[s]);
        g_pending[s] = NULL; g_pending_set[s] = 0;
        snap_free(g_cur[s]);
        g_cur[s] = NULL;
    }
    CloseHandle(g_wake);
    g_wake = NULL;
}

void gitstat_enable(int on) {
    InterlockedExchange(&g_enabled, on ? 1 : 0);
    if (!g_thread) return;
    EnterCriticalSection(&g_lock);
    g_req_gen++;
    LeaveCriticalSection(&g_lock);
    SetEvent(g_wake);
}

void gitstat_set_dirs(const char *const *dirs, int n) {
    if (!g_thread) return;
    EnterCriticalSection(&g_lock);
    g_req_n = 0;
    for (int i = 0; i < n && g_req_n < 32; i++) snprintf(g_req[g_req_n++], GS_PATH, "%s", dirs[i]);
    g_req_gen++;
    LeaveCriticalSection(&g_lock);
    SetEvent(g_wake);
}

void gitstat_poke(void) {
    if (!g_thread) return;
    EnterCriticalSection(&g_lock);
    g_poke = 1;
    g_req_gen++;
    LeaveCriticalSection(&g_lock);
    SetEvent(g_wake);
}

int gitstat_pump(void) {
    if (!g_thread) return 0;
    Snap *old[GITSTAT_MAX_REPOS];
    int changed = 0;
    EnterCriticalSection(&g_lock);
    for (int s = 0; s < GITSTAT_MAX_REPOS; s++) {
        old[s] = NULL;
        if (!g_pending_set[s]) continue;
        old[s] = g_cur[s];
        g_cur[s] = g_pending[s];
        g_pending[s] = NULL;
        g_pending_set[s] = 0;
        changed = 1;
    }
    LeaveCriticalSection(&g_lock);
    for (int s = 0; s < GITSTAT_MAX_REPOS; s++) snap_free(old[s]);
    return changed;
}

static const Snap *snap_for(const char *path) {
    const Snap *best = NULL;
    for (int s = 0; s < GITSTAT_MAX_REPOS; s++) {
        const Snap *q = g_cur[s];
        if (!q) continue;
        size_t rl = q->root_len;
        if (_strnicmp(path, q->root, rl) != 0 || (path[rl] != 0 && path[rl] != '\\')) continue;
        if (!best || rl > best->root_len) best = q;   // depot imbrique : le plus profond gagne
    }
    return best;
}

int gitstat_mark(const char *abs_path, int is_dir, GitMark *out) {
    if (!g_enabled || !abs_path || !abs_path[0]) return 0;
    const Snap *s = snap_for(abs_path);
    if (!s || s->busy || s->unsupported) return 0;
    return snap_mark(s, abs_path, is_dir, out);
}

int gitstat_repo(const char *dir, GitRepoInfo *out) {
    memset(out, 0, sizeof(*out));
    if (!g_enabled || !dir || !dir[0]) return 0;
    const Snap *s = snap_for(dir);
    if (!s) return 0;
    snprintf(out->branch, sizeof(out->branch), "%s", s->branch);
    out->detached = s->detached;
    out->busy = s->busy;
    out->unsupported = s->unsupported;
    out->counts = s->total;
    return 1;
}

int gitstat_compute_sync(const char *dir, GitStatVisit visit, void *ctx, GitRepoInfo *info) {
    RepoLoc loc;
    if (!find_repo(dir, &loc)) return 0;
    Store st;
    memset(&st, 0, sizeof(st));
    VerdictCache vc;
    memset(&vc, 0, sizeof(vc));
    pm_init(&vc.map, 256);
    volatile LONG stop = 0;
    Snap *s = compute_repo(&loc, &st, &vc, &stop);
    store_free(&st);
    pm_free(&vc.map);
    free(vc.v);
    if (!s) return 0;
    if (info) {
        memset(info, 0, sizeof(*info));
        snprintf(info->branch, sizeof(info->branch), "%s", s->branch);
        info->detached = s->detached;
        info->unsupported = s->unsupported;
        info->counts = s->total;
    }
    if (visit)
        for (unsigned i = 0; i < s->map.cap; i++) {
            const PNode *x = &s->map.n[i];
            if (x->koff == PM_EMPTY) continue;
            visit(s->map.keys + x->koff, x->flags, x->val >= 0 ? &s->map.agg[x->val] : NULL, ctx);
        }
    snap_free(s);
    return 1;
}
