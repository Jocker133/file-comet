// fs/tarfmt.c -- lecture des archives tar, tar.gz, tar.xz. Cf. arcpriv.h.
//
// Un tar est une suite de blocs de 512 octets : un EN-TETE par element (nom, taille, date, type,
// somme de controle), suivi de ses donnees arrondies au bloc ; deux blocs nuls terminent. Les noms
// longs viennent d'un en-tete etendu qui precede l'element : PAX ("x", lignes "len cle=valeur") ou
// GNU ("L", le nom en donnees). Pas de CRC par fichier dans le format.
//
// Compresse (gzip, xz), il n'a pas d'acces direct : lister demande de tout decompresser, et
// extraire un fichier de decompresser jusqu'a lui. D'ou un CURSEUR (le flux reste ouvert et
// reprend la ou il s'etait arrete : une extraction dans l'ordre est lineaire) et un petit cache
// des listings (naviguer d'un sous-dossier a l'autre ne relit pas toute l'archive).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "arcpriv.h"
#include "lzma.h"
#include "pullstream.h"

enum { TC_NONE = 0, TC_GZ, TC_XZ };

// Lecture du fichier compresse, pour les decodeurs.
typedef struct { HANDLE h; unsigned long long off, size; unsigned char *buf; } TarFile;
static int tf_refill(void *ctx, const unsigned char **b, size_t *n) {
    TarFile *f = (TarFile *)ctx;
    *n = 0;
    if (f->off >= f->size) return 0;
    unsigned k = f->size - f->off < (1u << 18) ? (unsigned)(f->size - f->off) : (1u << 18);
    if (!zipf_read_at(f->h, f->off, f->buf, k)) return 0;
    f->off += k;
    *b = f->buf; *n = k;
    return 1;
}

typedef struct { HANDLE h; unsigned long long size; int comp; } TarProd;
static int tar_produce(void *ctx, PullEmit emit, void *ectx) {
    TarProd *p = (TarProd *)ctx;
    TarFile f = { p->h, 0, p->size, (unsigned char *)malloc(1u << 18) };
    if (!f.buf) return 0;
    int ok = p->comp == TC_GZ ? zip_gunzip(tf_refill, &f, emit, ectx)
                              : xz_decode(tf_refill, &f, emit, ectx) == LZ_OK;
    free(f.buf);
    return ok;
}

typedef struct {
    int                comp;
    unsigned long long fsize;
    TarProd            prod;
    PullStream        *ps;     // flux decompresse (curseur) ; NULL tant qu'on n'a rien lu
    unsigned long long pos;    // position du curseur dans le tar decompresse
} TarPriv;

// Lit exactement n octets du tar (decompresse) a la position du curseur. 1 = lus.
static int tp_read(TarPriv *t, HANDLE h, void *buf, size_t n) {
    if (t->comp == TC_NONE) {
        if (t->pos + n > t->fsize || !zipf_read_at(h, t->pos, buf, (unsigned)n)) return 0;
        t->pos += n;
        return 1;
    }
    if (!t->ps) { t->ps = pull_open(tar_produce, &t->prod); t->pos = 0; if (!t->ps) return 0; }
    size_t got = 0;
    while (got < n) {
        long long r = pull_read(t->ps, (unsigned char *)buf + got, n - got);
        if (r <= 0) return 0;
        got += (size_t)r;
    }
    t->pos += n;
    return 1;
}

static int tp_skip(TarPriv *t, unsigned long long n) {
    if (t->comp == TC_NONE) { t->pos += n; return t->pos <= t->fsize; }
    if (!t->ps) { t->ps = pull_open(tar_produce, &t->prod); t->pos = 0; if (!t->ps) return 0; }
    if (!pull_skip(t->ps, n)) return 0;
    t->pos += n;
    return 1;
}

static void tp_rewind(TarPriv *t) {
    if (t->ps) pull_close(t->ps);
    t->ps = NULL;
    t->pos = 0;
}

// Nombre octal (avec espaces / nuls), ou base 256 si le premier octet a son bit haut.
static unsigned long long tar_num(const unsigned char *p, int n) {
    unsigned long long v = 0;
    if (p[0] & 0x80) {
        v = p[0] & 0x7F;
        for (int i = 1; i < n; i++) v = (v << 8) | p[i];
        return v;
    }
    int i = 0;
    while (i < n && (p[i] == ' ' || p[i] == 0)) i++;
    for (; i < n && p[i] >= '0' && p[i] <= '7'; i++) v = v * 8 + (unsigned)(p[i] - '0');
    return v;
}

static int tar_checksum_ok(const unsigned char *h) {
    unsigned long long want = tar_num(h + 148, 8);
    unsigned long long su = 0;
    long long ss = 0;
    for (int i = 0; i < 512; i++) {
        unsigned char c = (i >= 148 && i < 156) ? ' ' : h[i];
        su += c;
        ss += (signed char)c;
    }
    return want == su || (long long)want == ss;
}

static int tar_sniff(const unsigned char *sig) {
    return (sig[0] == 0x1F && sig[1] == 0x8B) ? TC_GZ
         : (sig[0] == 0xFD && sig[1] == '7' && sig[2] == 'z' && sig[3] == 'X' && sig[4] == 'Z') ? TC_XZ : TC_NONE;
}

static int is_zero_block(const unsigned char *h) { for (int i = 0; i < 512; i++) if (h[i]) return 0; return 1; }

// Nom en UTF-8 : tel quel s'il l'est deja (cas courant), sinon lu dans la page de code locale.
static void tar_name_utf8(const char *raw, char *out, size_t cap) {
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, raw, -1, NULL, 0) > 0) { snprintf(out, cap, "%s", raw); return; }
    wchar_t w[1100];
    if (MultiByteToWideChar(CP_ACP, 0, raw, -1, w, 1100) > 0 && WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)cap, NULL, NULL) > 0) return;
    snprintf(out, cap, "%s", raw);
}

// Nom d'archive -> nom d'element : separateurs '/', ni "./" ni '/' de tete, ni '/' final.
static int tar_clean_name(char *s) {
    for (char *q = s; *q; q++) if (*q == '\\') *q = '/';
    char *p = s;
    while (p[0] == '.' && p[1] == '/') p += 2;
    while (*p == '/') p++;
    memmove(s, p, strlen(p) + 1);
    size_t l = strlen(s);
    int dir = 0;
    while (l > 0 && s[l - 1] == '/') { s[--l] = 0; dir = 1; }
    return dir;
}

// Enregistrements PAX ("len cle=valeur\n") : chemin, taille, date.
static void pax_parse(const char *d, size_t n, char *path, size_t pcap, unsigned long long *size, int *has_size, long long *mtime, int *has_mtime) {
    size_t i = 0;
    while (i < n) {
        size_t j = i, len = 0;
        while (j < n && d[j] >= '0' && d[j] <= '9') len = len * 10 + (size_t)(d[j++] - '0');
        if (j >= n || d[j] != ' ' || len == 0 || i + len > n) break;
        const char *kv = d + j + 1, *end = d + i + len - 1;   // sans le '\n' final
        const char *eq = memchr(kv, '=', (size_t)(end - kv));
        if (eq) {
            size_t kl = (size_t)(eq - kv), vl = (size_t)(end - eq - 1);
            if (kl == 4 && memcmp(kv, "path", 4) == 0 && vl < pcap) { memcpy(path, eq + 1, vl); path[vl] = 0; }
            else if (kl == 4 && memcmp(kv, "size", 4) == 0) { *size = _strtoui64(eq + 1, NULL, 10); *has_size = 1; }
            else if (kl == 5 && memcmp(kv, "mtime", 5) == 0) { *mtime = _strtoi64(eq + 1, NULL, 10); *has_mtime = 1; }
        }
        i += len;
    }
}

// ---------------------------------------------------------------- cache des listings
// Lister un tar compresse = le decompresser en entier. On garde les derniers listings, cles par
// chemin + taille + date : naviguer dans l'archive ne refait pas ce travail a chaque dossier.
#define TAR_CACHE 4
typedef struct { char path[1024]; unsigned long long size, mtime; ZipEntry *ents; int n; ULONGLONG used; } TarCacheSlot;
static TarCacheSlot     s_tc[TAR_CACHE];
static CRITICAL_SECTION s_tc_lock;
static INIT_ONCE        s_tc_once = INIT_ONCE_STATIC_INIT;
static BOOL CALLBACK tc_init(PINIT_ONCE io, void *p, void **c) { (void)io; (void)p; (void)c; InitializeCriticalSection(&s_tc_lock); return TRUE; }

static int tc_find(const char *path, unsigned long long size, unsigned long long mtime, ZipArchive *za) {
    InitOnceExecuteOnce(&s_tc_once, tc_init, NULL, NULL);
    int hit = 0;
    EnterCriticalSection(&s_tc_lock);
    for (int k = 0; k < TAR_CACHE && !hit; k++) {
        TarCacheSlot *c = &s_tc[k];
        if (!c->ents || c->size != size || c->mtime != mtime || _stricmp(c->path, path) != 0) continue;
        za->entries = (ZipEntry *)malloc(sizeof(ZipEntry) * (size_t)(c->n ? c->n : 1));
        if (za->entries) { memcpy(za->entries, c->ents, sizeof(ZipEntry) * (size_t)c->n); za->count = c->n; c->used = GetTickCount64(); hit = 1; }
    }
    LeaveCriticalSection(&s_tc_lock);
    return hit;
}

static void tc_put(const char *path, unsigned long long size, unsigned long long mtime, const ZipArchive *za) {
    if (za->count > 20000) return;   // un listing enorme couterait plus en memoire qu'il ne rapporte
    InitOnceExecuteOnce(&s_tc_once, tc_init, NULL, NULL);
    ZipEntry *copy = (ZipEntry *)malloc(sizeof(ZipEntry) * (size_t)(za->count ? za->count : 1));
    if (!copy) return;
    memcpy(copy, za->entries, sizeof(ZipEntry) * (size_t)za->count);
    EnterCriticalSection(&s_tc_lock);
    int k = 0;
    for (int j = 1; j < TAR_CACHE; j++) if (s_tc[j].used < s_tc[k].used) k = j;
    free(s_tc[k].ents);
    snprintf(s_tc[k].path, sizeof(s_tc[k].path), "%s", path);
    s_tc[k].size = size; s_tc[k].mtime = mtime; s_tc[k].ents = copy; s_tc[k].n = za->count; s_tc[k].used = GetTickCount64();
    LeaveCriticalSection(&s_tc_lock);
}

// ---------------------------------------------------------------- parcours
// Element par element, avec ses en-tetes BRUTS : le listing n'en garde que le nom, la taille et
// la date ; la reecriture (fs/tarwrite.c) recopie le reste tel quel.
typedef struct {
    unsigned char     *raw;  size_t rawn, rawcap;   // en-tetes de l'element courant
    char              *pax;  size_t paxn, paxcap;   // donnees 'x' de l'element courant
    size_t             kat, kn;                     // en-tete 'K' (lien long) dans raw
    unsigned long long left, pad;                   // donnees non lues, puis bourrage
    int                blocks;
} TarWalkState;

static int grow(void *pp, size_t *cap, size_t need) {
    if (need <= *cap) return 1;
    size_t nc = *cap ? *cap : 4096;
    while (nc < need) nc *= 2;
    void *nb = realloc(*(void **)pp, nc);
    if (!nb) return 0;
    *(void **)pp = nb; *cap = nc;
    return 1;
}

static void tws_free(TarWalkState *ws) { free(ws->raw); free(ws->pax); memset(ws, 0, sizeof(*ws)); }

// 1 = element, 0 = fin (blocs nuls, ou archive sans fin explicite : on garde ce qui est lu),
// -1 = archive illisible.
static int walk_next(TarPriv *t, HANDLE h, TarWalkState *ws, TarItem *it) {
    if (ws->left + ws->pad) {
        if (!tp_skip(t, ws->left + ws->pad)) return ws->blocks > 1 ? 0 : -1;
        ws->left = ws->pad = 0;
    }
    ws->rawn = ws->paxn = ws->kn = 0;
    memset(it, 0, sizeof(*it));
    char longname[1024] = "";
    unsigned long long pax_size = 0;
    long long pax_mtime = 0;
    int has_psize = 0, has_pmtime = 0;
    for (;;) {
        unsigned char hb[512];
        if (!tp_read(t, h, hb, 512)) return ws->blocks > 0 ? 0 : -1;
        if (is_zero_block(hb)) return 0;
        if (!tar_checksum_ok(hb)) return ws->blocks > 0 ? 0 : -1;
        ws->blocks++;
        unsigned char type = hb[156];
        unsigned long long size = tar_num(hb + 124, 12);
        unsigned long long padded = (size + 511) & ~511ull;
        if (type == 'x' || type == 'L' || type == 'g' || type == 'K') {
            // En-tete etendu : ses donnees decrivent l'element SUIVANT ('g' : tous les suivants).
            if (size > (1u << 20)) return -1;
            size_t at = ws->rawn;
            if (!grow(&ws->raw, &ws->rawcap, at + 512 + (size_t)padded + 1)) return -1;
            memcpy(ws->raw + at, hb, 512);
            if (!tp_read(t, h, ws->raw + at + 512, (size_t)padded)) return -1;
            ws->rawn = at + 512 + (size_t)padded;
            const char *d = (const char *)ws->raw + at + 512;
            if (type == 'g' && at == 0) {
                // Isole : rendu comme un element a part, que la reecriture garde toujours.
                it->raw = ws->raw; it->rawn = ws->rawn;
                it->hdr = ws->raw;
                it->global = 1;
                return 1;
            }
            if (type == 'x') {
                if (!grow(&ws->pax, &ws->paxcap, ws->paxn + (size_t)size + 1)) return -1;
                memcpy(ws->pax + ws->paxn, d, (size_t)size);
                ws->paxn += (size_t)size;
                pax_parse(d, (size_t)size, longname, sizeof(longname), &pax_size, &has_psize, &pax_mtime, &has_pmtime);
            } else if (type == 'L') {
                size_t l = (size_t)size < sizeof(longname) - 1 ? (size_t)size : sizeof(longname) - 1;
                memcpy(longname, d, l); longname[l] = 0;
            } else if (type == 'K') { ws->kat = at; ws->kn = 512 + (size_t)padded; }
            continue;
        }
        if (has_psize) size = pax_size;
        padded = (size + 511) & ~511ull;
        size_t at = ws->rawn;
        if (!grow(&ws->raw, &ws->rawcap, at + 512)) return -1;
        memcpy(ws->raw + at, hb, 512);
        ws->rawn = at + 512;
        char raw[1024];
        if (longname[0]) snprintf(raw, sizeof(raw), "%s", longname);
        else {
            char nm[101], pf[156];
            memcpy(nm, hb, 100); nm[100] = 0;
            memcpy(pf, hb + 345, 155); pf[155] = 0;
            if (memcmp(hb + 257, "ustar\0", 6) == 0 && pf[0]) snprintf(raw, sizeof(raw), "%s/%s", pf, nm);
            else snprintf(raw, sizeof(raw), "%s", nm);
        }
        tar_name_utf8(raw, it->name, sizeof(it->name));
        int dir = tar_clean_name(it->name);
        // Fichiers ('0', NUL, '7') et dossiers ('5') ; liens et peripheriques ne s'extraient pas.
        int is_file = type == '0' || type == 0 || type == '7';
        it->is_dir = type == '5' || (is_file && dir);
        it->listed = (is_file || it->is_dir) && it->name[0];
        it->raw = ws->raw; it->rawn = ws->rawn;
        it->hdr = ws->raw + at;
        if (ws->paxn) { it->pax = ws->pax; it->paxn = ws->paxn; }
        if (ws->kn) { it->klink = ws->raw + ws->kat; it->klinkn = ws->kn; }
        it->size = size;
        it->data_pos = t->pos;
        it->mtime = has_pmtime ? pax_mtime : (long long)tar_num(hb + 136, 12);
        ws->left = size;
        ws->pad = padded - size;
        return 1;
    }
}

struct TarWalk { TarPriv t; HANDLE h; TarWalkState ws; };

TarWalk *tar_walk_open(HANDLE h) {
    LARGE_INTEGER fsz;
    if (!GetFileSizeEx(h, &fsz)) return NULL;
    TarWalk *w = (TarWalk *)calloc(1, sizeof(TarWalk));
    if (!w) return NULL;
    unsigned char sig[6] = { 0 };
    zipf_read_at(h, 0, sig, fsz.QuadPart >= 6 ? 6 : (unsigned)fsz.QuadPart);
    w->t.comp = tar_sniff(sig);
    w->t.fsize = (unsigned long long)fsz.QuadPart;
    w->t.prod.h = h; w->t.prod.size = w->t.fsize; w->t.prod.comp = w->t.comp;
    w->h = h;
    return w;
}
int tar_walk_kind(const TarWalk *w) { return w->t.comp == TC_GZ ? ARC_TGZ : w->t.comp == TC_XZ ? ARC_TXZ : ARC_TAR; }
int tar_walk_next(TarWalk *w, TarItem *it) { return walk_next(&w->t, w->h, &w->ws, it); }
int tar_walk_data(TarWalk *w, void *buf, size_t n) {
    if (n > w->ws.left || !tp_read(&w->t, w->h, buf, n)) return 0;
    w->ws.left -= n;
    return 1;
}
void tar_walk_close(TarWalk *w) {
    if (!w) return;
    tp_rewind(&w->t);
    tws_free(&w->ws);
    free(w);
}

// ---------------------------------------------------------------- lecture

int tar_open(const char *path, HANDLE h, ZipArchive *za) {
    LARGE_INTEGER fsz;
    BY_HANDLE_FILE_INFORMATION bi;
    if (!GetFileSizeEx(h, &fsz) || !GetFileInformationByHandle(h, &bi)) return 0;
    unsigned char sig[6] = { 0 };
    zipf_read_at(h, 0, sig, fsz.QuadPart >= 6 ? 6 : (unsigned)fsz.QuadPart);
    int comp = tar_sniff(sig);
    TarPriv *t = (TarPriv *)calloc(1, sizeof(TarPriv));
    if (!t) return 0;
    t->comp = comp;
    t->fsize = (unsigned long long)fsz.QuadPart;
    t->prod.h = h; t->prod.size = t->fsize; t->prod.comp = comp;
    za->priv = t;
    za->kind = comp == TC_GZ ? ARC_TGZ : comp == TC_XZ ? ARC_TXZ : ARC_TAR;
    unsigned long long mt = ((unsigned long long)bi.ftLastWriteTime.dwHighDateTime << 32) | bi.ftLastWriteTime.dwLowDateTime;
    if (comp != TC_NONE && tc_find(path, t->fsize, mt, za)) return 1;

    int cap = 64, n = 0, r = 0;
    ZipEntry *ents = (ZipEntry *)malloc(sizeof(ZipEntry) * (size_t)cap);
    TarWalkState ws;
    TarItem it;
    memset(&ws, 0, sizeof(ws));
    while (ents && (r = walk_next(t, h, &ws, &it)) == 1) {
        if (!it.listed) continue;
        if (n == cap) {
            ZipEntry *ne = (ZipEntry *)realloc(ents, sizeof(ZipEntry) * (size_t)cap * 2);
            if (!ne) { r = -1; break; }
            ents = ne; cap *= 2;
        }
        ZipEntry *e = &ents[n++];
        memset(e, 0, sizeof(*e));
        snprintf(e->name, sizeof(e->name), "%s", it.name);
        e->is_dir = (unsigned char)it.is_dir;
        e->usize = e->csize = it.is_dir ? 0 : it.size;
        e->lho = it.data_pos;
        e->mtime = it.mtime > 0 ? arc_unix_to_ft(it.mtime) : 0;
        e->folder = -1;
    }
    tws_free(&ws);
    tp_rewind(t);   // le curseur repartira du debut a la premiere extraction
    if (!ents || r < 0) { free(ents); return 0; }
    za->entries = ents;
    za->count = n;
    if (comp != TC_NONE) tc_put(path, t->fsize, mt, za);
    return 1;
}

int tar_extract(ZipArchive *za, int i, ZipFlush fl, void *fctx) {
    TarPriv *t = (TarPriv *)za->priv;
    ZipEntry *e = &za->entries[i];
    if (!t) return ZIPX_ERR_CORRUPT;
    if (t->comp != TC_NONE) {
        // Curseur : on ne revient pas en arriere dans un flux compresse -- on le rouvre.
        if (t->ps && t->pos > e->lho) tp_rewind(t);
        if (!tp_skip(t, e->lho - t->pos)) { tp_rewind(t); return ZIPX_ERR_CORRUPT; }
    } else t->pos = e->lho;
    unsigned char *buf = (unsigned char *)malloc(1u << 18);
    if (!buf) return ZIPX_ERR_MEM;
    unsigned long long left = e->usize;
    int r = ZIPX_OK;
    while (left && r == ZIPX_OK) {
        size_t k = left < (1u << 18) ? (size_t)left : (1u << 18);
        if (!tp_read(t, za->h, buf, k)) { r = t->comp ? ZIPX_ERR_CORRUPT : ZIPX_ERR_READ; tp_rewind(t); break; }
        if (!fl(fctx, buf, k)) r = ZIPX_ERR_SINK;
        left -= k;
    }
    free(buf);
    return r;
}

void tar_close(ZipArchive *za) {
    TarPriv *t = (TarPriv *)za->priv;
    if (!t) return;
    if (t->ps) pull_close(t->ps);
    free(t);
    za->priv = NULL;
}
