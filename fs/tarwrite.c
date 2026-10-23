// fs/tarwrite.c -- ecriture des archives tar et tar.gz (meme ZipEdit que fs/zipwrite.c).
//
// Comme un zip, l'archive n'est jamais modifiee sur place : la nouvelle version s'ecrit a cote,
// puis la remplace d'un coup (zw_commit). Mais un tar n'a pas de repertoire : il se reecrit d'un
// bout a l'autre. Un element conserve y est recopie avec ses en-tetes BRUTS -- droits,
// proprietaire, liens symboliques, extensions PAX, meme ce que le listing ne montre pas. Seuls
// les elements renommes ou ajoutes recoivent un en-tete neuf : ustar, plus un en-tete PAX quand
// le nom est long ou non ASCII, ou la taille de 8 Gio ou plus.
//
// Un .tar.gz se recompresse au vol : le tar est produit sur un fil a part (fs/pullstream.c) et
// tire par le compresseur deflate (fs/deflate.c), qui l'emballe en gzip. Un .tar compresse sans
// le dire garde sa compression. Un .tar.xz reste en lecture seule (pas de compresseur xz).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "arcpriv.h"
#include "deflate.h"
#include "pullstream.h"

#define TW_BUF  (1u << 20)
#define TW_PATH 1024
#define TW_WCAP 4200

// ---------------------------------------------------------------- sortie fichier

typedef struct { HANDLE h; unsigned char *buf; size_t n; int fail; } TwOut;

static int two_flush(TwOut *o) {
    size_t done = 0;
    while (done < o->n && !o->fail) {
        DWORD k = 0;
        if (!WriteFile(o->h, o->buf + done, (DWORD)(o->n - done), &k, NULL) || k == 0) o->fail = 1;
        done += k;
    }
    o->n = 0;
    return !o->fail;
}

static int two_write(void *ctx, const void *p, size_t n) {
    TwOut *o = (TwOut *)ctx;
    const unsigned char *s = (const unsigned char *)p;
    while (n && !o->fail) {
        size_t k = TW_BUF - o->n;
        if (k > n) k = n;
        memcpy(o->buf + o->n, s, k);
        o->n += k; s += k; n -= k;
        if (o->n == TW_BUF) two_flush(o);
    }
    return !o->fail;
}
static int two_emit(void *ctx, const unsigned char *p, size_t n) { return two_write(ctx, p, n); }

// ---------------------------------------------------------------- en-tetes

typedef struct {
    const ZipEdit     *e;
    TarWalk           *src;          // archive d'origine (NULL a la creation)
    PullEmit           emit;         // le tar produit (non compresse)
    void              *ectx;
    unsigned long long out;          // octets de tar emis
    unsigned long long done, total;  // avancement
    unsigned char     *buf;          // tampon de copie, et des donnees PAX d'un en-tete neuf
    int                err;
    char              *errpath;
    size_t             errcap;
} T;

static void t_errpath(T *t, const char *p) { if (t->errpath && t->errcap) snprintf(t->errpath, t->errcap, "%s", p); }

static int t_put(T *t, const void *p, size_t n) {
    if (t->err) return 0;
    if (n && !t->emit(t->ectx, (const unsigned char *)p, n)) { t->err = ZW_ERR_WRITE; return 0; }
    t->out += n;
    return 1;
}

static const unsigned char s_zero[512] = { 0 };
static int t_pad(T *t, unsigned long long n) { unsigned r = (unsigned)(n & 511); return !r || t_put(t, s_zero, 512 - r); }

static int t_tick(T *t) {
    if (t->e->tick && !t->e->tick(t->e->tick_ctx, t->done, t->total)) { t->err = ZW_ERR_ABORT; return 0; }
    return 1;
}

// Champ octal de n octets : n-1 chiffres puis un NUL.
static void oct(unsigned char *p, int n, unsigned long long v) {
    p[n - 1] = 0;
    for (int i = n - 2; i >= 0; i--) { p[i] = (unsigned char)('0' + (v & 7)); v >>= 3; }
}

// Somme de controle : celle des 512 octets, le champ lui-meme compte comme 8 espaces.
static void seal(unsigned char *h) {
    memset(h + 148, ' ', 8);
    unsigned long long sum = 0;
    for (int i = 0; i < 512; i++) sum += h[i];
    oct(h + 148, 7, sum);
    h[155] = ' ';
}

static long long u64_unix(unsigned long long v) {
    return v > 116444736000000000ull ? (long long)((v - 116444736000000000ull) / 10000000ull) : 0;
}
static long long ft_unix(FILETIME ft) { return u64_unix(((unsigned long long)ft.dwHighDateTime << 32) | ft.dwLowDateTime); }

// Enregistrement PAX "len cle=valeur\n" -- `len` compte ses propres chiffres.
static int pax_add(char *d, size_t *n, size_t cap, const char *key, const char *val) {
    size_t body = strlen(key) + strlen(val) + 3;
    size_t len = body + 1;
    for (;;) {
        char dg[24];
        size_t l = body + (size_t)snprintf(dg, sizeof(dg), "%zu", len);
        if (l == len) break;
        len = l;
    }
    if (*n + len + 1 > cap) return 0;
    if (snprintf(d + *n, cap - *n, "%zu %s=%s\n", len, key, val) != (int)len) return 0;
    *n += len;
    return 1;
}

// Enregistrements PAX d'un element renomme : tous reportes, sauf le nom et la taille (refaits).
static size_t pax_keep(const char *src, size_t sn, char *d, size_t cap) {
    size_t i = 0, n = 0;
    while (i < sn) {
        size_t j = i, len = 0;
        while (j < sn && src[j] >= '0' && src[j] <= '9') len = len * 10 + (size_t)(src[j++] - '0');
        if (j >= sn || src[j] != ' ' || len == 0 || i + len > sn) break;
        const char *kv = src + j + 1, *end = src + i + len;
        size_t kl = 0;
        while (kv + kl < end && kv[kl] != '=') kl++;
        int drop = kl == 4 && (memcmp(kv, "path", 4) == 0 || memcmp(kv, "size", 4) == 0);
        if (!drop && n + len <= cap) { memcpy(d + n, src + i, len); n += len; }
        i += len;
    }
    return n;
}

// En-tete NEUF pour `name` (un dossier prend son '/' final). `orig` : l'element d'origine d'un
// renommage -- son en-tete sert de modele (droits, proprietaire, type, cible d'un lien, date), ses
// extensions PAX et son lien long GNU sont reportes. NULL : element ajoute (droits `mode`).
static int t_entry(T *t, const char *name, int dir, unsigned long long size, long long mtime, unsigned mode, const TarItem *orig) {
    char full[TW_PATH + 2];
    snprintf(full, sizeof(full), dir ? "%s/" : "%s", name);
    size_t fl = strlen(full);
    unsigned char h[512];
    if (orig) memcpy(h, orig->hdr, 512);
    else {
        memset(h, 0, 512);
        oct(h + 100, 8, mode); oct(h + 108, 8, 0); oct(h + 116, 8, 0);
        oct(h + 136, 12, mtime > 0 ? (unsigned long long)mtime : 0);
        h[156] = dir ? '5' : '0';
        memcpy(h + 257, "ustar\0" "00", 8);
    }
    // Le champ "prefixe" n'en est un qu'en ustar POSIX : le format GNU y range autre chose.
    int posix = memcmp(h + 257, "ustar\0", 6) == 0;
    memset(h, 0, 100);
    if (posix) memset(h + 345, 0, 155);
    int ascii = 1;
    for (size_t i = 0; i < fl; i++) if ((unsigned char)full[i] >= 0x80) ascii = 0;
    char *pax = (char *)t->buf;
    size_t pn = orig && orig->pax ? pax_keep(orig->pax, orig->paxn, pax, TW_BUF) : 0;
    int named = 0;
    if (ascii && fl <= 100) { memcpy(h, full, fl); named = 1; }
    else if (ascii && posix && fl <= 256) {
        // prefixe (155 au plus) '/' nom (100 au plus)
        for (size_t k = 1; k < fl && k <= 155 && !named; k++) {
            if (full[k] != '/' || fl - k - 1 > 100 || fl - k - 1 == 0) continue;
            memcpy(h + 345, full, k);
            memcpy(h, full + k + 1, fl - k - 1);
            named = 1;
        }
    }
    if (!named) {
        // Le vrai nom part en PAX (UTF-8) ; le champ garde un debut lisible pour les vieux outils.
        size_t l = fl < 100 ? fl : 99;
        while (l > 0 && l < fl && ((unsigned char)full[l] & 0xC0) == 0x80) l--;
        memcpy(h, full, l);
        if (!pax_add(pax, &pn, TW_BUF, "path", full)) { t->err = ZW_ERR_BIG; t_errpath(t, name); return 0; }
    }
    if (size > 077777777777ull) {
        // 8 Gio et plus : PAX pour les lecteurs POSIX, base 256 dans le champ pour les autres.
        char v[24];
        snprintf(v, sizeof(v), "%llu", size);
        if (!pax_add(pax, &pn, TW_BUF, "size", v)) { t->err = ZW_ERR_BIG; t_errpath(t, name); return 0; }
        memset(h + 124, 0, 12);
        h[124] = 0x80;
        for (int i = 0; i < 8; i++) h[135 - i] = (unsigned char)(size >> (8 * i));
    } else oct(h + 124, 12, size);
    if (pn) {
        unsigned char x[512];
        memset(x, 0, 512);
        memcpy(x, "././@PaxHeader", 14);
        oct(x + 100, 8, 0644); oct(x + 108, 8, 0); oct(x + 116, 8, 0);
        oct(x + 124, 12, pn);
        oct(x + 136, 12, mtime > 0 ? (unsigned long long)mtime : 0);
        x[156] = 'x';
        memcpy(x + 257, "ustar\0" "00", 8);
        seal(x);
        if (!t_put(t, x, 512) || !t_put(t, pax, pn) || !t_pad(t, pn)) return 0;
    }
    if (orig && orig->klink && !t_put(t, orig->klink, orig->klinkn)) return 0;
    seal(h);
    return t_put(t, h, 512);
}

// ---------------------------------------------------------------- donnees

// Donnees de l'element courant de l'archive d'origine, puis son bourrage.
static int t_copy(T *t, const TarItem *it) {
    unsigned long long left = it->size;
    while (left) {
        size_t k = left < TW_BUF ? (size_t)left : TW_BUF;
        if (!tar_walk_data(t->src, t->buf, k)) { t->err = ZW_ERR_SRC; t_errpath(t, it->name); return 0; }
        if (!t_put(t, t->buf, k)) return 0;
        left -= k;
        t->done += k;
        if (!t_tick(t)) return 0;
    }
    return t_pad(t, it->size);
}

// Un element pris sur le disque.
static int t_visit(void *ctx, const char *disk, const char *dest, const WIN32_FILE_ATTRIBUTE_DATA *fa) {
    T *t = (T *)ctx;
    long long mt = ft_unix(fa->ftLastWriteTime);
    if (fa->dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return t_entry(t, dest, 1, 0, mt, 0755, NULL);
    wchar_t w[TW_WCAP];
    HANDLE h = zw_wpath(disk, w, TW_WCAP)
             ? CreateFileW(w, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                           OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL)
             : INVALID_HANDLE_VALUE;
    LARGE_INTEGER sz;
    if (h == INVALID_HANDLE_VALUE || !GetFileSizeEx(h, &sz)) {
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        t->err = ZW_ERR_READ; t_errpath(t, disk); return 0;
    }
    // La taille precede les donnees, et un .tar.gz ne revient pas en arriere : on lit exactement
    // ce qu'annonce l'en-tete. Un fichier qui grossit pendant la lecture est pris tel qu'il etait ;
    // un fichier qui raccourcit est une erreur (l'en-tete mentirait).
    unsigned long long size = (unsigned long long)sz.QuadPart, left = size;
    int ok = t_entry(t, dest, 0, size, mt, (fa->dwFileAttributes & FILE_ATTRIBUTE_READONLY) ? 0444 : 0644, NULL);
    while (ok && left) {
        DWORD k = 0, want = left < TW_BUF ? (DWORD)left : TW_BUF;
        if (!ReadFile(h, t->buf, want, &k, NULL) || k == 0) { t->err = ZW_ERR_READ; t_errpath(t, disk); ok = 0; break; }
        ok = t_put(t, t->buf, k);
        left -= k;
        t->done += k;
        if (ok) ok = t_tick(t);
    }
    CloseHandle(h);
    return ok && t_pad(t, size);
}

// Un element recopie d'une archive (celle-ci, ou une autre de n'importe quel format).
typedef struct { T *t; unsigned long long n, want; int over; } TwX;
static int twx_sink(void *ctx, const unsigned char *p, size_t n) {
    TwX *x = (TwX *)ctx;
    if (x->n + n > x->want) { x->over = 1; return 0; }
    x->n += n;
    x->t->done += n;
    return t_put(x->t, p, n) && t_tick(x->t);
}

static int t_xentry(T *t, ZipArchive *za, int i, const char *dest) {
    const ZipEntry *ze = &za->entries[i];
    long long mt = u64_unix(ze->mtime);
    if (ze->is_dir) return t_entry(t, dest, 1, 0, mt, 0755, NULL);
    if (!t_entry(t, dest, 0, ze->usize, mt, 0644, NULL)) return 0;
    TwX x = { t, 0, ze->usize, 0 };
    int xr = zip_extract_stream(za, i, twx_sink, &x);
    if (xr != ZIPX_OK || x.n != x.want) {
        if (!t->err) {
            t->err = x.over || xr == ZIPX_OK ? ZW_ERR_CORRUPT : xr == ZIPX_ERR_UNSUPPORTED ? ZW_ERR_UNSUPPORTED
                   : xr == ZIPX_ERR_MEM ? ZW_ERR_MEM : xr == ZIPX_ERR_READ ? ZW_ERR_SRC : ZW_ERR_CORRUPT;
            t_errpath(t, ze->name);
        }
        return 0;
    }
    return t_pad(t, ze->usize);
}

// ---------------------------------------------------------------- assemblage

static int t_generate(T *t) {
    const ZipEdit *e = t->e;
    // 1. Elements conserves, dans leur ordre, renommes au passage.
    if (t->src) {
        TarItem it;
        int r = 0;
        while (!t->err && (r = tar_walk_next(t->src, &it)) == 1) {
            if (it.global) { t_put(t, it.raw, it.rawn); continue; }
            int gone = 0;
            for (int k = 0; k < e->ndel && !gone; k++) if (zw_under(it.name, e->del[k])) gone = 1;
            if (gone) continue;   // ses donnees sont sautees par le parcours
            char nb[TW_PATH * 2];
            const char *nn = NULL;
            for (int k = 0; k < e->nren; k++) {
                size_t pl = zw_under(it.name, e->ren_from[k]);
                if (!pl) continue;
                snprintf(nb, sizeof(nb), "%s%s", e->ren_to[k], it.name + pl);
                if (strlen(nb) >= TW_PATH) { t->err = ZW_ERR_BIG; t_errpath(t, it.name); }
                nn = nb;
                break;
            }
            if (t->err) break;
            if (nn ? !t_entry(t, nn, it.is_dir, it.size, it.mtime, 0, &it) : !t_put(t, it.raw, it.rawn)) break;
            t_copy(t, &it);
        }
        if (!t->err && r < 0) t->err = ZW_ERR_SRC;
    }
    // 2. Elements ajoutes.
    for (int k = 0; k < e->nadd && !t->err; k++) {
        if (!e->add[k].src) {
            FILETIME now;
            GetSystemTimeAsFileTime(&now);
            t_entry(t, e->add[k].dest, 1, 0, ft_unix(now), 0755, NULL);
        } else zw_walk(e->add[k].src, e->add[k].dest, e->zip, t_visit, t, &t->err, t->errpath, t->errcap);
    }
    // 3. Elements recopies d'une archive. La source est lue telle qu'elle etait AVANT ce passage :
    // copier un dossier dans lui-meme ne boucle pas.
    if (e->nx > 0 && !t->err) {
        ZipArchive xa;
        if (!e->xzip || !zip_open(e->xzip, &xa)) { t->err = ZW_ERR_SRC; t_errpath(t, e->xzip ? e->xzip : ""); }
        else {
            for (int k = 0; k < e->nx; k++)
                for (int i = 0; i < xa.count; i++) if (zw_under(xa.entries[i].name, e->xfrom[k])) t->total += xa.entries[i].usize;
            for (int k = 0; k < e->nx && !t->err; k++) {
                int found = 0;
                for (int i = 0; i < xa.count && !t->err; i++) {
                    size_t pl = zw_under(xa.entries[i].name, e->xfrom[k]);
                    if (!pl) continue;
                    char nb[TW_PATH * 2];
                    snprintf(nb, sizeof(nb), "%s%s", e->xto[k], xa.entries[i].name + pl);
                    if (strlen(nb) >= TW_PATH) { t->err = ZW_ERR_BIG; t_errpath(t, xa.entries[i].name); break; }
                    found = 1;
                    t_xentry(t, &xa, i, nb);
                }
                if (!found && !t->err) { t->err = ZW_ERR_SRC; t_errpath(t, e->xfrom[k]); }
            }
            zip_close(&xa);
        }
    }
    // 4. Fin : deux blocs nuls, puis un enregistrement entier (10 Kio), comme les outils tar.
    if (!t->err && t_put(t, s_zero, 512) && t_put(t, s_zero, 512))
        while (t->out % 10240 && t_put(t, s_zero, 512)) {}
    return !t->err;
}

static int t_produce(void *ctx, PullEmit emit, void *ectx) {
    T *t = (T *)ctx;
    t->emit = emit; t->ectx = ectx;
    return t_generate(t);
}

// gzip (RFC 1952) autour du flux deflate : CRC-32 et taille du tar, calcules en le tirant.
typedef struct { PullStream *ps; unsigned crc; unsigned long long n; } GzIn;
static int gz_read(void *ctx, void *buf, size_t cap, size_t *got) {
    GzIn *g = (GzIn *)ctx;
    *got = 0;
    long long r = pull_read(g->ps, buf, cap);
    if (r < 0) return 0;
    g->crc = zip_crc32_update(g->crc, buf, (size_t)r);
    g->n += (unsigned long long)r;
    *got = (size_t)r;
    return 1;
}

static void wr32le(unsigned char *p, unsigned v) { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24); }

int tarw_apply(const ZipEdit *e, char *errpath, size_t errcap) {
    T t;
    memset(&t, 0, sizeof(t));
    t.e = e; t.errpath = errpath; t.errcap = errcap;
    if (errpath && errcap) errpath[0] = 0;
    wchar_t *wzip = (wchar_t *)malloc(sizeof(wchar_t) * TW_WCAP * 2), *wtmp = wzip ? wzip + TW_WCAP : NULL;
    char tmp[TW_PATH + 16];
    if (!wzip) return ZW_ERR_MEM;
    snprintf(tmp, sizeof(tmp), "%s.fctmp", e->zip);
    if (!zw_wpath(e->zip, wzip, TW_WCAP) || !zw_wpath(tmp, wtmp, TW_WCAP)) { free(wzip); return ZW_ERR_SRC; }

    int gz = zip_archive_kind(e->zip) == ARC_TGZ;
    HANDLE src = INVALID_HANDLE_VALUE;
    TwOut o;
    memset(&o, 0, sizeof(o));
    if (!e->create) {
        src = CreateFileW(wzip, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                          OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
        if (src == INVALID_HANDLE_VALUE || !(t.src = tar_walk_open(src))) { t.err = ZW_ERR_SRC; goto done; }
        int k = tar_walk_kind(t.src);
        if (k == ARC_TXZ) { t.err = ZW_ERR_UNSUPPORTED; goto done; }
        gz = k == ARC_TGZ;   // sa compression reelle, quel que soit son nom
        ZipArchive za;       // avancement : ce qui sera recopie (listing deja en cache, d'habitude)
        if (zip_open(e->zip, &za)) {
            for (int i = 0; i < za.count; i++) {
                int gone = 0;
                for (int d = 0; d < e->ndel && !gone; d++) if (zw_under(za.entries[i].name, e->del[d])) gone = 1;
                if (!gone) t.total += za.entries[i].usize;
            }
            zip_close(&za);
        }
    } else if (GetFileAttributesW(wzip) != INVALID_FILE_ATTRIBUTES) {
        free(wzip);
        return ZW_ERR_REPLACE;   // ne jamais ecraser une archive existante en "creant"
    }
    for (int k = 0; k < e->nadd; k++) if (e->add[k].src) t.total += zw_tree_size(e->add[k].src);

    t.buf = (unsigned char *)malloc(TW_BUF);
    o.buf = (unsigned char *)malloc(TW_BUF);
    if (!t.buf || !o.buf) { t.err = ZW_ERR_MEM; goto done; }
    o.h = CreateFileW(wtmp, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                      FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_TEMPORARY, NULL);
    if (o.h == INVALID_HANDLE_VALUE) { o.h = NULL; t.err = ZW_ERR_WRITE; goto done; }

    if (!gz) {
        t.emit = two_emit; t.ectx = &o;
        t_generate(&t);
    } else {
        FILETIME now;
        GetSystemTimeAsFileTime(&now);
        unsigned char hd[10] = { 0x1F, 0x8B, 8, 0, 0, 0, 0, 0, 0, 11 };   // deflate, sans options, NTFS
        wr32le(hd + 4, (unsigned)ft_unix(now));
        two_write(&o, hd, 10);
        PullStream *ps = pull_open(t_produce, &t);
        GzIn g = { ps, 0, 0 };
        int dok = ps && deflate_stream(DEFLATE_DEFAULT_LEVEL, gz_read, &g, two_write, &o);
        int pok = ps ? pull_close(ps) : 0;
        if (!o.fail && !t.err && (!dok || !pok)) t.err = ZW_ERR_MEM;
        unsigned char tr[8];
        wr32le(tr, g.crc); wr32le(tr + 4, (unsigned)g.n);
        two_write(&o, tr, 8);
    }
    if (!two_flush(&o) || !FlushFileBuffers(o.h)) o.fail = 1;
    if (o.fail) t.err = ZW_ERR_WRITE;

done:
    if (o.h) CloseHandle(o.h);
    tar_walk_close(t.src);
    if (src != INVALID_HANDLE_VALUE) CloseHandle(src);
    free(t.buf); free(o.buf);
    int r = t.err;
    if (r) DeleteFileW(wtmp);
    else r = zw_commit(e, wzip, wtmp);
    free(wzip);
    return r;
}
