// fs/zipwrite.c -- ecriture dans une archive ZIP. Cf. zipwrite.h.
//
// Format : APPNOTE de PKWARE (en-tete local "PK\3\4", repertoire central "PK\1\2", fin de
// repertoire "PK\5\6"). Les noms ecrits sont en UTF-8 (bit 11 des flags) ; chaque fichier ajoute
// porte l'extra NTFS (0x000A) avec ses dates exactes, que l'Explorateur et 7-Zip relisent.
#include "zipwrite.h"
#include "zipfmt.h"
#include "arcpriv.h"
#include "deflate.h"
#include "pullstream.h"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define ZW_PATH  1024
#define ZW_BUF   (1u << 20)

// ZIP64. Une taille ou une position qui ne tient pas sur 32 bits (>= 0xFFFFFFFF, valeur qui sert
// de marqueur) est ecrite dans l'extra 0x0001 ; plus de 65 534 elements, ou un repertoire au-dela
// de 4 Gio, demandent la fin de repertoire 64 bits. Seulement QUAND IL LE FAUT : une archive
// ordinaire reste lisible par les outils qui ignorent Zip64. Les seuils sont des variables pour
// que les tests produisent ces structures sur de petites archives (zipw_test_z64).
static unsigned long long s_z64_at = 0xFFFFFFFFull;
static unsigned           s_z64_n  = 0xFFFFu;
void zipw_test_z64(unsigned long long at, unsigned entries) {
    s_z64_at = at ? at : 0xFFFFFFFFull;
    s_z64_n  = entries ? entries : 0xFFFFu;
}

static unsigned rd16(const unsigned char *p) { return (unsigned)p[0] | ((unsigned)p[1] << 8); }
static unsigned rd32(const unsigned char *p) { return (unsigned)p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24); }
static void wr16(unsigned char *p, unsigned v) { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); }
static void wr32(unsigned char *p, unsigned v) { wr16(p, v & 0xFFFF); wr16(p + 2, v >> 16); }
static void wr64(unsigned char *p, unsigned long long v) { wr32(p, (unsigned)v); wr32(p + 4, (unsigned)(v >> 32)); }
static unsigned long long rd64(const unsigned char *p) { return (unsigned long long)rd32(p) | ((unsigned long long)rd32(p + 4) << 32); }
static unsigned z32(unsigned long long v) { return v >= s_z64_at ? 0xFFFFFFFFu : (unsigned)v; }

// "\\?\" devant un chemin de lecteur : sans lui, rien au-dela de 260 caracteres.
static int wpath(const char *utf8, wchar_t *w, int cap) {
    int off = 0;
    if (utf8[0] && utf8[1] == ':') { wcscpy_s(w, (size_t)cap, L"\\\\?\\"); off = 4; }
    else if (utf8[0] == '\\' && utf8[1] == '\\') { wcscpy_s(w, (size_t)cap, L"\\\\?\\UNC\\"); off = 8; utf8 += 2; }
    int n = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, w + off, cap - off);
    if (n <= 0) return 0;
    for (wchar_t *p = w + off; *p; p++) if (*p == L'/') *p = L'\\';
    return 1;
}
#define WCAP 4200
int zw_wpath(const char *utf8, wchar_t *w, int cap) { return wpath(utf8, w, cap); }

// ============================== Sortie bufferisee ==============================

typedef struct {
    HANDLE             h;
    unsigned char     *buf;
    size_t             n;
    unsigned long long pos;    // position ABSOLUE de la prochaine ecriture
    int                fail;
} WOut;

static int wo_flush(WOut *o) {
    size_t done = 0;
    while (done < o->n && !o->fail) {
        DWORD k = 0;
        if (!WriteFile(o->h, o->buf + done, (DWORD)(o->n - done), &k, NULL) || k == 0) o->fail = 1;
        done += k;
    }
    o->n = 0;
    return !o->fail;
}

static int wo_write(WOut *o, const void *p, size_t n) {
    const unsigned char *s = (const unsigned char *)p;
    while (n && !o->fail) {
        size_t k = ZW_BUF - o->n;
        if (k > n) k = n;
        memcpy(o->buf + o->n, s, k);
        o->n += k; s += k; n -= k;
        o->pos += k;
        if (o->n == ZW_BUF) wo_flush(o);
    }
    return !o->fail;
}

// Recrit des octets DEJA emis (les champs d'un en-tete connus seulement apres les donnees).
static int wo_patch(WOut *o, unsigned long long off, const void *p, size_t n) {
    if (!wo_flush(o)) return 0;
    LARGE_INTEGER li; li.QuadPart = (LONGLONG)off;
    DWORD k = 0;
    if (!SetFilePointerEx(o->h, li, NULL, FILE_BEGIN) || !WriteFile(o->h, p, (DWORD)n, &k, NULL) || k != n) o->fail = 1;
    li.QuadPart = (LONGLONG)o->pos;
    if (!SetFilePointerEx(o->h, li, NULL, FILE_BEGIN)) o->fail = 1;
    return !o->fail;
}

// Revient en arriere : tout ce qui suit `off` est jete.
static int wo_truncate(WOut *o, unsigned long long off) {
    if (!wo_flush(o)) return 0;
    LARGE_INTEGER li; li.QuadPart = (LONGLONG)off;
    if (!SetFilePointerEx(o->h, li, NULL, FILE_BEGIN) || !SetEndOfFile(o->h)) o->fail = 1;
    o->pos = off;
    return !o->fail;
}

// ============================== Contexte ==============================

typedef struct {
    const ZipEdit     *e;
    HANDLE             src;            // archive d'origine (lecture)
    WOut               out;
    unsigned char     *cd;             // repertoire central EN CONSTRUCTION
    size_t             cdn, cdcap;
    unsigned           nent;
    unsigned long long done, total;
    unsigned char     *iobuf;          // tampon de copie
    int                err;
    char              *errpath;
    size_t             errcap;
} Z;

static int z_tick(Z *z) {
    if (z->e->tick && !z->e->tick(z->e->tick_ctx, z->done, z->total)) { z->err = ZW_ERR_ABORT; return 0; }
    return 1;
}

static int cd_add(Z *z, const void *p, size_t n) {
    if (z->cdn + n > z->cdcap) {
        size_t nc = z->cdcap ? z->cdcap * 2 : 65536;
        while (nc < z->cdn + n) nc *= 2;
        unsigned char *nb = (unsigned char *)realloc(z->cd, nc);
        if (!nb) { z->err = ZW_ERR_MEM; return 0; }
        z->cd = nb; z->cdcap = nc;
    }
    memcpy(z->cd + z->cdn, p, n);
    z->cdn += n;
    return 1;
}

static int read_at(HANDLE h, unsigned long long off, void *buf, DWORD len) {
    LARGE_INTEGER li; li.QuadPart = (LONGLONG)off;
    DWORD got = 0;
    return SetFilePointerEx(h, li, NULL, FILE_BEGIN) && ReadFile(h, buf, len, &got, NULL) && got == len;
}

// Copie brute de `len` octets d'une archive (`from` : l'origine, ou celle d'ou l'on copie)
// vers la sortie.
static int copy_raw(Z *z, HANDLE from, unsigned long long off, unsigned long long len) {
    while (len) {
        DWORD k = (DWORD)(len > ZW_BUF ? ZW_BUF : len);
        if (!read_at(from, off, z->iobuf, k)) { z->err = ZW_ERR_SRC; return 0; }
        if (!wo_write(&z->out, z->iobuf, k)) { z->err = ZW_ERR_WRITE; return 0; }
        off += k; len -= k;
        z->done += k;
        if (!z_tick(z)) return 0;
    }
    return 1;
}

// ============================== Archive d'origine ==============================

typedef struct {
    const unsigned char *rec;      // enregistrement central (dans le tampon cd source)
    unsigned             nlen, xlen, clen, flags;
    unsigned long long   csize, usize, lho;   // vraies valeurs (extra Zip64 compris)
    char                 name[ZW_PATH];   // UTF-8, sans '/' final
    int                  is_dir;
} SrcEnt;

typedef struct {
    unsigned char *cd;
    SrcEnt        *ent;
    int            n;
    unsigned char *comment;
    unsigned       clen;
} SrcDir;

static void srcdir_free(SrcDir *d) { free(d->cd); free(d->ent); free(d->comment); memset(d, 0, sizeof(*d)); }

// Repertoire central BRUT : les enregistrements sont recopies tels quels, il faut donc garder
// leurs octets et pas seulement ce que la navigation en retient.
static int read_srcdir(HANDLE h, SrcDir *d) {
    memset(d, 0, sizeof(*d));
    LARGE_INTEGER fsz;
    if (!GetFileSizeEx(h, &fsz) || fsz.QuadPart < 22) return 0;
    unsigned tail = fsz.QuadPart < 65557 ? (unsigned)fsz.QuadPart : 65557u;
    unsigned char *tb = (unsigned char *)malloc(tail);
    if (!tb || !read_at(h, (unsigned long long)fsz.QuadPart - tail, tb, tail)) { free(tb); return 0; }
    long long ep = -1;
    for (long long i = (long long)tail - 22; i >= 0; i--)
        if (tb[i] == 0x50 && tb[i + 1] == 0x4B && tb[i + 2] == 0x05 && tb[i + 3] == 0x06) { ep = i; break; }
    if (ep < 0) { free(tb); return 0; }
    unsigned long long nent = rd16(tb + ep + 10), cdsz = rd32(tb + ep + 12), cdoff = rd32(tb + ep + 16);
    unsigned cl = rd16(tb + ep + 20);
    int z64 = 0;
    if (ep >= 20 && rd32(tb + ep - 20) == 0x07064b50u) {   // fin de repertoire Zip64
        unsigned char r[56];
        if (read_at(h, rd64(tb + ep - 20 + 8), r, 56) && rd32(r) == 0x06064b50u) {
            nent = rd64(r + 32); cdsz = rd64(r + 40); cdoff = rd64(r + 48);
            z64 = 1;
        }
    }
    if ((!z64 && (nent == 0xFFFFu || cdsz == 0xFFFFFFFFu || cdoff == 0xFFFFFFFFu)) || rd16(tb + ep + 4) != 0 ||
        cdsz > (unsigned long long)fsz.QuadPart || cdsz > (1ull << 30) || nent > cdsz / 46 + 1) { free(tb); return 0; }
    if ((unsigned long long)ep + 22 + cl <= tail && cl) {
        d->comment = (unsigned char *)malloc(cl);
        if (d->comment) { memcpy(d->comment, tb + ep + 22, cl); d->clen = cl; }
    }
    free(tb);
    d->cd = (unsigned char *)malloc(cdsz ? (size_t)cdsz : 1);
    d->ent = (SrcEnt *)calloc(nent ? (size_t)nent : 1, sizeof(SrcEnt));
    if (!d->cd || !d->ent || !read_at(h, cdoff, d->cd, (DWORD)cdsz)) { srcdir_free(d); return 0; }
    unsigned long long p = 0;
    for (unsigned long long i = 0; i < nent; i++) {
        if (p + 46 > cdsz || rd32(d->cd + p) != 0x02014b50u) { srcdir_free(d); return 0; }
        SrcEnt *s = &d->ent[d->n];
        s->rec   = d->cd + p;
        s->flags = rd16(s->rec + 8);
        s->csize = rd32(s->rec + 20);
        s->usize = rd32(s->rec + 24);
        s->nlen  = rd16(s->rec + 28);
        s->xlen  = rd16(s->rec + 30);
        s->clen  = rd16(s->rec + 32);
        s->lho   = rd32(s->rec + 42);
        if (p + 46 + s->nlen + s->xlen + s->clen > cdsz) { srcdir_free(d); return 0; }
        {   // Zip64 : les champs a 0xFFFFFFFF sont dans l'extra 0x0001, dans cet ordre.
            const unsigned char *x = s->rec + 46 + s->nlen, *xe = x + s->xlen;
            while (xe - x >= 4) {
                unsigned tag = rd16(x), sz = rd16(x + 2);
                const unsigned char *q = x + 4, *qe = q + sz;
                if (qe > xe) break;
                if (tag == 0x0001) {
                    if (s->usize == 0xFFFFFFFFu && qe - q >= 8) { s->usize = rd64(q); q += 8; }
                    if (s->csize == 0xFFFFFFFFu && qe - q >= 8) { s->csize = rd64(q); q += 8; }
                    if (s->lho   == 0xFFFFFFFFu && qe - q >= 8) { s->lho   = rd64(q); q += 8; }
                }
                x = x + 4 + sz;
            }
        }
        zip_name_utf8(s->rec + 46, s->nlen, s->flags, s->name, sizeof(s->name));
        size_t l = strlen(s->name);
        if (l && s->name[l - 1] == '/') { s->is_dir = 1; s->name[l - 1] = 0; }
        d->n++;
        p += 46 + s->nlen + s->xlen + s->clen;
    }
    return 1;
}

// `name` est-il `path` ou dedans ? (insensible a la casse ASCII, comme la navigation)
size_t zw_under(const char *name, const char *path) {
    size_t pl = strlen(path);
    if (!pl) return 0;
    if (_strnicmp(name, path, pl) != 0) return 0;
    return (name[pl] == 0 || name[pl] == '/') ? pl : 0;
}

// Recopie une entree, renommee ou non, depuis l'archive `from` (l'origine, ou une autre archive
// pour une copie d'archive a archive) : en-tete, extras et donnees compressees a l'identique.
static int keep_entry(Z *z, HANDLE from, const SrcEnt *s, const char *newname) {
    unsigned char lh[30];
    if (!read_at(from, s->lho, lh, 30) || rd32(lh) != 0x04034b50u) { z->err = ZW_ERR_SRC; return 0; }
    unsigned lnlen = rd16(lh + 26), lxlen = rd16(lh + 28);
    unsigned long long data = (unsigned long long)s->lho + 30 + lnlen + lxlen;
    // Descripteur de donnees (bit 3) : CRC + deux tailles, sur 4 octets -- ou 8 pour une entree
    // Zip64 (son en-tete local porte l'extra 0x0001) --, plus une signature facultative.
    unsigned desc = 0;
    if (s->flags & 8u) {
        int l64 = 0;
        unsigned char lx[512];
        if (lxlen && lxlen <= sizeof(lx) && read_at(from, s->lho + 30 + lnlen, lx, lxlen))
            for (unsigned k = 0; k + 4 <= lxlen; k += 4u + rd16(lx + k + 2)) if (rd16(lx + k) == 0x0001) l64 = 1;
        unsigned char dd[4];
        desc = (l64 ? 20u : 12u) + ((read_at(from, data + s->csize, dd, 4) && rd32(dd) == 0x08074b50u) ? 4u : 0u);
    }
    unsigned long long lho = z->out.pos;
    if (!newname) {
        if (!copy_raw(z, from, s->lho, (data - s->lho) + s->csize + desc)) return 0;
    } else {
        // Nom change : nouvel en-tete local (le reste a l'identique), puis les donnees brutes.
        char nm[ZW_PATH + 2];
        snprintf(nm, sizeof(nm), "%s%s", newname, s->is_dir ? "/" : "");
        size_t nl = strlen(nm);
        wr16(lh + 6, rd16(lh + 6) | 0x800u);
        wr16(lh + 26, (unsigned)nl);
        if (!wo_write(&z->out, lh, 30) || !wo_write(&z->out, nm, nl)) { z->err = ZW_ERR_WRITE; return 0; }
        if (!copy_raw(z, from, s->lho + 30 + lnlen, lxlen)) return 0;
        if (!copy_raw(z, from, data, (unsigned long long)s->csize + desc)) return 0;
    }
    // Enregistrement central recopie ; position (et nom) mis a jour. Son extra Zip64 est REFAIT :
    // la position a change, et une entree qui n'en avait pas besoin peut en avoir besoin
    // maintenant (archive qui a grossi au-dela de 4 Gio) -- ou plus besoin du tout.
    unsigned char rec[46];
    memcpy(rec, s->rec, 46);
    char nm[ZW_PATH + 2];
    size_t nl;
    if (newname) {
        snprintf(nm, sizeof(nm), "%s%s", newname, s->is_dir ? "/" : "");
        nl = strlen(nm);
        wr16(rec + 8, rd16(rec + 8) | 0x800u);
    } else {
        nl = s->nlen < sizeof(nm) ? s->nlen : sizeof(nm) - 1;
        memcpy(nm, s->rec + 46, nl);
    }
    unsigned char x64[28];
    unsigned nx = 0;
    if (s->usize >= s_z64_at) { wr64(x64 + 4 + nx, s->usize); nx += 8; }
    if (s->csize >= s_z64_at) { wr64(x64 + 4 + nx, s->csize); nx += 8; }
    if (lho      >= s_z64_at) { wr64(x64 + 4 + nx, lho);      nx += 8; }
    wr32(rec + 20, z32(s->csize));
    wr32(rec + 24, z32(s->usize));
    wr32(rec + 42, z32(lho));
    if (nx) { wr16(x64, 0x0001); wr16(x64 + 2, nx); nx += 4; if (rd16(rec + 6) < 45) wr16(rec + 6, 45); }
    // Les autres extras restent, l'ancien 0x0001 part.
    unsigned char keep[65536];
    unsigned kn = 0;
    const unsigned char *x = s->rec + 46 + s->nlen, *xe = x + s->xlen;
    while (xe - x >= 4) {
        unsigned tag = rd16(x), sz = rd16(x + 2);
        if (x + 4 + sz > xe) break;
        if (tag != 0x0001) { memcpy(keep + kn, x, 4 + sz); kn += 4 + sz; }
        x += 4 + sz;
    }
    if (kn + nx > 0xFFFFu) { z->err = ZW_ERR_BIG; return 0; }
    wr16(rec + 28, (unsigned)nl);
    wr16(rec + 30, kn + nx);
    if (!cd_add(z, rec, 46) || !cd_add(z, nm, nl) || (nx && !cd_add(z, x64, nx)) || (kn && !cd_add(z, keep, kn)) ||
        !cd_add(z, s->rec + 46 + s->nlen + s->xlen, s->clen)) return 0;
    z->nent++;
    return 1;
}

// ============================== Nouveaux elements ==============================

// Deja compresses : les recompresser couterait du temps pour rien.
static int precompressed(const char *name) {
    static const char *const ext[] = {
        "jpg", "jpeg", "png", "gif", "webp", "avif", "heic", "heif", "jxl", "mp3", "mp4", "m4a", "m4v",
        "mkv", "webm", "avi", "mov", "wmv", "flac", "ogg", "opus", "aac", "wma", "zip", "7z", "rar", "gz",
        "tgz", "bz2", "xz", "zst", "lz4", "cab", "jar", "apk", "docx", "xlsx", "pptx", "odt", "ods",
        "odp", "epub", "woff", "woff2", "msi", "nupkg", NULL };
    const char *dot = strrchr(name, '.'), *sl = strrchr(name, '/');
    if (!dot || (sl && dot < sl)) return 0;
    for (int i = 0; ext[i]; i++) if (_stricmp(dot + 1, ext[i]) == 0) return 1;
    return 0;
}

static void dos_time(FILETIME ft, unsigned *date, unsigned *tim) {
    FILETIME lt;
    WORD d = 0x21, t = 0;   // 1er janvier 1980 : le plus ancien instant du format
    if (FileTimeToLocalFileTime(&ft, &lt)) FileTimeToDosDateTime(&lt, &d, &t);
    if (d < 0x21) { d = 0x21; t = 0; }
    *date = d; *tim = t;
}

// En-tete local + enregistrement central d'un element neuf. Les champs CRC/tailles/methode de
// l'en-tete local sont recrits apres les donnees (wo_patch).
typedef struct {
    char               name[ZW_PATH + 2];   // avec '/' final pour un dossier
    size_t             nlen;
    unsigned           method, crc, date, tim, attr;
    unsigned long long csize, usize, lho;
    FILETIME           mt, at, ct;
    int                z64local;            // l'en-tete local porte les tailles en Zip64
} NewEnt;

static void ntfs_extra(unsigned char *x, const NewEnt *n) {
    wr16(x, 0x000A); wr16(x + 2, 32);
    wr32(x + 4, 0);                       // reserve
    wr16(x + 8, 0x0001); wr16(x + 10, 24);
    wr64(x + 12, ((unsigned long long)n->mt.dwHighDateTime << 32) | n->mt.dwLowDateTime);
    wr64(x + 20, ((unsigned long long)n->at.dwHighDateTime << 32) | n->at.dwLowDateTime);
    wr64(x + 28, ((unsigned long long)n->ct.dwHighDateTime << 32) | n->ct.dwLowDateTime);
}

// En-tete local. Un fichier de 4 Gio ou plus y porte ses tailles en Zip64 (extra 0x0001 :
// taille, puis taille compressee), recrites apres les donnees comme les champs 32 bits.
static int write_local(Z *z, NewEnt *n) {
    n->lho = z->out.pos;
    n->z64local = n->usize >= s_z64_at;
    unsigned char h[30], x[56];
    unsigned xl = 36;
    wr32(h, 0x04034b50u);
    wr16(h + 4, n->z64local ? 45 : n->method == 8 || n->name[n->nlen - 1] == '/' ? 20 : 10);
    wr16(h + 6, 0x800);
    wr16(h + 8, n->method);
    wr16(h + 10, n->tim); wr16(h + 12, n->date);
    wr32(h + 14, n->crc);
    wr32(h + 18, n->z64local ? 0xFFFFFFFFu : (unsigned)n->csize);
    wr32(h + 22, n->z64local ? 0xFFFFFFFFu : (unsigned)n->usize);
    ntfs_extra(x, n);
    if (n->z64local) { wr16(x + 36, 0x0001); wr16(x + 38, 16); wr64(x + 40, n->usize); wr64(x + 48, n->csize); xl = 56; }
    wr16(h + 26, (unsigned)n->nlen); wr16(h + 28, xl);
    if (!wo_write(&z->out, h, 30) || !wo_write(&z->out, n->name, n->nlen) || !wo_write(&z->out, x, xl)) {
        z->err = ZW_ERR_WRITE; return 0;
    }
    return 1;
}

static int write_central(Z *z, const NewEnt *n) {
    unsigned char c[46], x[64];
    unsigned nx = 0;   // extra Zip64 : seulement les champs qui ne tiennent pas, dans cet ordre
    if (n->usize >= s_z64_at) { wr64(x + 40 + nx, n->usize); nx += 8; }
    if (n->csize >= s_z64_at) { wr64(x + 40 + nx, n->csize); nx += 8; }
    if (n->lho   >= s_z64_at) { wr64(x + 40 + nx, n->lho);   nx += 8; }
    wr32(c, 0x02014b50u);
    wr16(c + 4, nx ? 45 : 20);   // cree par : MS-DOS (attributs Windows dans les attributs externes), 2.0 ou 4.5 (Zip64)
    wr16(c + 6, nx ? 45 : n->method == 8 || n->name[n->nlen - 1] == '/' ? 20 : 10);
    wr16(c + 8, 0x800);
    wr16(c + 10, n->method);
    wr16(c + 12, n->tim); wr16(c + 14, n->date);
    wr32(c + 16, n->crc); wr32(c + 20, z32(n->csize)); wr32(c + 24, z32(n->usize));
    ntfs_extra(x, n);
    if (nx) { wr16(x + 36, 0x0001); wr16(x + 38, nx); nx += 4; }
    wr16(c + 28, (unsigned)n->nlen); wr16(c + 30, 36 + nx); wr16(c + 32, 0);
    wr16(c + 34, 0); wr16(c + 36, 0);
    wr32(c + 38, n->attr);
    wr32(c + 42, z32(n->lho));
    if (!cd_add(z, c, 46) || !cd_add(z, n->name, n->nlen) || !cd_add(z, x, 36 + nx)) return 0;
    z->nent++;
    return 1;
}

static void set_errpath(Z *z, const char *p) { if (z->errpath && z->errcap) snprintf(z->errpath, z->errcap, "%s", p); }

typedef struct { Z *z; HANDLE h; unsigned crc; unsigned long long n; } FileIn;

// Apres les donnees d'un element neuf : methode, CRC et tailles recrits dans l'en-tete local,
// puis l'enregistrement central.
static int finish_new(Z *z, NewEnt *n, unsigned long long data, unsigned crc, unsigned long long usize, const char *errname) {
    n->usize = usize;
    n->csize = z->out.pos - data;
    n->crc = crc;
    // En-tete local ecrit en 32 bits, mais le fichier a grossi pendant la lecture au-dela de ce
    // qu'il peut dire : refus plutot qu'une entree fausse.
    if (!n->z64local && (n->csize >= s_z64_at || n->usize >= s_z64_at)) { z->err = ZW_ERR_BIG; set_errpath(z, errname); return 0; }
    unsigned char fix[16];
    wr16(fix, n->method);
    if (!wo_patch(&z->out, n->lho + 8, fix, 2)) { z->err = ZW_ERR_WRITE; return 0; }
    wr32(fix, n->crc);
    wr32(fix + 4, n->z64local ? 0xFFFFFFFFu : (unsigned)n->csize);
    wr32(fix + 8, n->z64local ? 0xFFFFFFFFu : (unsigned)n->usize);
    if (!wo_patch(&z->out, n->lho + 14, fix, 12)) { z->err = ZW_ERR_WRITE; return 0; }
    if (n->z64local) {
        wr64(fix, n->usize); wr64(fix + 8, n->csize);
        if (!wo_patch(&z->out, n->lho + 30 + n->nlen + 36 + 4, fix, 16)) { z->err = ZW_ERR_WRITE; return 0; }
    }
    return write_central(z, n);
}

static int file_read(void *ctx, void *buf, size_t cap, size_t *got) {
    FileIn *f = (FileIn *)ctx;
    DWORD k = 0;
    *got = 0;
    if (!ReadFile(f->h, buf, (DWORD)(cap > ZW_BUF ? ZW_BUF : cap), &k, NULL)) { f->z->err = ZW_ERR_READ; return 0; }
    f->crc = zip_crc32_update(f->crc, buf, k);
    f->n += k;
    f->z->done += k;
    *got = k;
    return z_tick(f->z);
}

static int out_write(void *ctx, const void *buf, size_t n) {
    Z *z = (Z *)ctx;
    if (!wo_write(&z->out, buf, n)) { z->err = ZW_ERR_WRITE; return 0; }
    return 1;
}

// Donnees stockees telles quelles (depuis le debut du fichier).
static int store_file(Z *z, FileIn *f) {
    LARGE_INTEGER zero; zero.QuadPart = 0;
    if (!SetFilePointerEx(f->h, zero, NULL, FILE_BEGIN)) { z->err = ZW_ERR_READ; return 0; }
    f->crc = 0; f->n = 0;
    for (;;) {
        size_t got;
        if (!file_read(f, z->iobuf, ZW_BUF, &got)) return 0;
        if (!got) return 1;
        if (!wo_write(&z->out, z->iobuf, got)) { z->err = ZW_ERR_WRITE; return 0; }
    }
}

static int add_file(Z *z, const char *disk, const char *dest, const WIN32_FILE_ATTRIBUTE_DATA *fa) {
    wchar_t w[WCAP];
    if (!wpath(disk, w, WCAP)) { z->err = ZW_ERR_READ; set_errpath(z, disk); return 0; }
    HANDLE h = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                           OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (h == INVALID_HANDLE_VALUE) { z->err = ZW_ERR_READ; set_errpath(z, disk); return 0; }
    LARGE_INTEGER sz;
    if (!GetFileSizeEx(h, &sz)) { CloseHandle(h); z->err = ZW_ERR_READ; set_errpath(z, disk); return 0; }
    NewEnt n;
    memset(&n, 0, sizeof(n));
    snprintf(n.name, sizeof(n.name), "%s", dest);
    n.nlen = strlen(n.name);
    n.usize = (unsigned long long)sz.QuadPart;
    n.mt = fa->ftLastWriteTime; n.at = fa->ftLastAccessTime; n.ct = fa->ftCreationTime;
    n.attr = fa->dwFileAttributes & 0xFFu;
    dos_time(n.mt, &n.date, &n.tim);
    n.method = (n.usize == 0 || precompressed(dest)) ? 0 : 8;
    int ok = write_local(z, &n);
    unsigned long long data = z->out.pos;
    FileIn f = { z, h, 0, 0 };
    if (ok && n.method == 8) {
        ok = deflate_stream(DEFLATE_DEFAULT_LEVEL, file_read, &f, out_write, z);
        if (!ok && !z->err) z->err = ZW_ERR_MEM;
        // Rien de gagne (deja compresse sans le dire) : on recommence en stockant.
        if (ok && z->out.pos - data >= n.usize) {
            z->done -= f.n;
            ok = wo_truncate(&z->out, data) && store_file(z, &f);
            n.method = 0;
            if (!ok && !z->err) z->err = ZW_ERR_WRITE;
        }
    } else if (ok) {
        ok = store_file(z, &f);
    }
    CloseHandle(h);
    if (!ok) { if (z->err == ZW_ERR_READ) set_errpath(z, disk); return 0; }
    // Le fichier a pu changer de taille pendant la lecture : on ecrit ce qui a ete LU.
    return finish_new(z, &n, data, f.crc, f.n, disk);
}

static int add_dir_entry(Z *z, const char *dest, const WIN32_FILE_ATTRIBUTE_DATA *fa) {
    NewEnt n;
    memset(&n, 0, sizeof(n));
    snprintf(n.name, sizeof(n.name), "%s/", dest);
    n.nlen = strlen(n.name);
    if (fa) {
        n.mt = fa->ftLastWriteTime; n.at = fa->ftLastAccessTime; n.ct = fa->ftCreationTime;
        n.attr = fa->dwFileAttributes & 0xFFu;
    } else {
        GetSystemTimeAsFileTime(&n.mt);
        n.at = n.ct = n.mt;
        n.attr = FILE_ATTRIBUTE_DIRECTORY;
    }
    n.attr |= FILE_ATTRIBUTE_DIRECTORY;
    dos_time(n.mt, &n.date, &n.tim);
    return write_local(z, &n) && write_central(z, &n);
}

// Parcours d'un element disque (recursif). Les jonctions et liens de dossier ne sont pas suivis :
// un lien qui pointe vers un parent ferait tourner la copie sans fin.
static int walk_r(const char *disk, const char *dest, const wchar_t *wself, ZwVisit v, void *ctx,
                  int *err, char *errpath, size_t errcap, int depth) {
    if (depth > 200) return 1;
    wchar_t w[WCAP];
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (!wpath(disk, w, WCAP) || !GetFileAttributesExW(w, GetFileExInfoStandard, &fa)) {
        *err = ZW_ERR_READ; if (errpath && errcap) snprintf(errpath, errcap, "%s", disk); return 0;
    }
    if (!(fa.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
        // L'archive elle-meme (glissee dans son propre dossier) : sa version d'avant n'a rien a y faire.
        if (wself && _wcsicmp(wself, w) == 0) return 1;
        return v(ctx, disk, dest, &fa);
    }
    if (!v(ctx, disk, dest, &fa)) return 0;
    if (fa.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) return 1;
    size_t wl = wcslen(w);
    if (wl + 3 >= WCAP) return 1;
    wcscpy_s(w + wl, WCAP - wl, L"\\*");
    WIN32_FIND_DATAW fd;
    HANDLE fh = FindFirstFileExW(w, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
    if (fh == INVALID_HANDLE_VALUE) return 1;   // dossier vide (ou illisible : on garde l'entree)
    // Noms enfants recopies d'abord : la recursion ne garde pas de poignee ouverte par niveau.
    char *names = NULL; size_t nn = 0, ncap = 0;
    do {
        if (fd.cFileName[0] == L'.' && (fd.cFileName[1] == 0 || (fd.cFileName[1] == L'.' && fd.cFileName[2] == 0))) continue;
        char nm[800];
        int l = WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, nm, sizeof(nm), NULL, NULL);
        if (l <= 1) continue;
        if (nn + (size_t)l > ncap) {
            size_t nc = ncap ? ncap * 2 : 8192;
            while (nc < nn + (size_t)l) nc *= 2;
            char *nb = (char *)realloc(names, nc);
            if (!nb) { free(names); FindClose(fh); *err = ZW_ERR_MEM; return 0; }
            names = nb; ncap = nc;
        }
        memcpy(names + nn, nm, (size_t)l);
        nn += (size_t)l;
    } while (FindNextFileW(fh, &fd));
    FindClose(fh);
    int ok = 1;
    char *cdisk = (char *)malloc(ZW_PATH * 2), *cdest = (char *)malloc(ZW_PATH * 2);
    if (!cdisk || !cdest) { *err = ZW_ERR_MEM; ok = 0; }
    for (size_t p = 0; ok && p < nn; p += strlen(names + p) + 1) {
        snprintf(cdisk, ZW_PATH * 2, "%s\\%s", disk, names + p);
        snprintf(cdest, ZW_PATH * 2, "%s/%s", dest, names + p);
        if (strlen(cdest) >= ZW_PATH) { *err = ZW_ERR_BIG; if (errpath && errcap) snprintf(errpath, errcap, "%s", cdisk); ok = 0; break; }
        ok = walk_r(cdisk, cdest, wself, v, ctx, err, errpath, errcap, depth + 1);
    }
    free(cdisk); free(cdest); free(names);
    return ok;
}

int zw_walk(const char *disk, const char *dest, const char *self, ZwVisit v, void *ctx, int *err, char *errpath, size_t errcap) {
    wchar_t *wself = NULL;
    if (self) {
        wself = (wchar_t *)malloc(sizeof(wchar_t) * WCAP);
        if (wself && !wpath(self, wself, WCAP)) { free(wself); wself = NULL; }
    }
    int ok = walk_r(disk, dest, wself, v, ctx, err, errpath, errcap, 0);
    free(wself);
    return ok;
}

static int z_visit(void *ctx, const char *disk, const char *dest, const WIN32_FILE_ATTRIBUTE_DATA *fa) {
    Z *z = (Z *)ctx;
    return (fa->dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? add_dir_entry(z, dest, fa) : add_file(z, disk, dest, fa);
}

// Element venu d'une archive d'un AUTRE format (tar, 7z) : pas de recopie brute possible, les
// donnees sont decompressees au vol (sur un fil a part) et recompressees en deflate.
typedef struct { ZipArchive *za; int i; int xr; } XProd;
static int xprod(void *ctx, PullEmit emit, void *ectx) {
    XProd *p = (XProd *)ctx;
    p->xr = zip_extract_stream(p->za, p->i, emit, ectx);
    return p->xr == ZIPX_OK;
}
typedef struct { Z *z; PullStream *ps; unsigned crc; unsigned long long n; } XIn;
static int xin_read(void *ctx, void *buf, size_t cap, size_t *got) {
    XIn *x = (XIn *)ctx;
    *got = 0;
    long long r = pull_read(x->ps, buf, cap);
    if (r < 0) return 0;
    x->crc = zip_crc32_update(x->crc, buf, (size_t)r);
    x->n += (unsigned long long)r;
    x->z->done += (unsigned long long)r;
    *got = (size_t)r;
    return z_tick(x->z);
}

static int add_foreign(Z *z, ZipArchive *za, int i, const char *dest) {
    const ZipEntry *ze = &za->entries[i];
    WIN32_FILE_ATTRIBUTE_DATA fa;
    memset(&fa, 0, sizeof(fa));
    if (ze->mtime) { fa.ftLastWriteTime.dwLowDateTime = (DWORD)ze->mtime; fa.ftLastWriteTime.dwHighDateTime = (DWORD)(ze->mtime >> 32); }
    else GetSystemTimeAsFileTime(&fa.ftLastWriteTime);
    fa.ftLastAccessTime = fa.ftCreationTime = fa.ftLastWriteTime;
    if (ze->is_dir) { fa.dwFileAttributes = FILE_ATTRIBUTE_DIRECTORY; return add_dir_entry(z, dest, &fa); }
    NewEnt n;
    memset(&n, 0, sizeof(n));
    snprintf(n.name, sizeof(n.name), "%s", dest);
    n.nlen = strlen(n.name);
    n.usize = ze->usize;
    n.mt = n.at = n.ct = fa.ftLastWriteTime;
    n.attr = FILE_ATTRIBUTE_ARCHIVE;
    dos_time(n.mt, &n.date, &n.tim);
    n.method = n.usize ? 8 : 0;
    if (!write_local(z, &n)) return 0;
    unsigned long long data = z->out.pos;
    XProd p = { za, i, ZIPX_OK };
    XIn x = { z, NULL, 0, 0 };
    if (n.method == 8) {
        x.ps = pull_open(xprod, &p);
        int ok = x.ps && deflate_stream(DEFLATE_DEFAULT_LEVEL, xin_read, &x, out_write, z);
        int pok = x.ps ? pull_close(x.ps) : 0;
        if (!ok || !pok) {
            if (!z->err) z->err = !x.ps || p.xr == ZIPX_ERR_MEM ? ZW_ERR_MEM : p.xr == ZIPX_ERR_UNSUPPORTED ? ZW_ERR_UNSUPPORTED
                               : p.xr == ZIPX_ERR_READ ? ZW_ERR_SRC : ZW_ERR_CORRUPT;
            if (z->err != ZW_ERR_ABORT && z->err != ZW_ERR_WRITE) set_errpath(z, ze->name);
            return 0;
        }
    }
    return finish_new(z, &n, data, x.crc, x.n, ze->name);
}

// Total a traiter, pour l'avancement : tailles des fichiers a ajouter (parcours a part, sans lire).
static unsigned long long tree_size(const char *disk, int depth) {
    wchar_t w[WCAP];
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (depth > 200 || !wpath(disk, w, WCAP) || !GetFileAttributesExW(w, GetFileExInfoStandard, &fa)) return 0;
    if (!(fa.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
        return ((unsigned long long)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
    if (fa.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) return 0;
    size_t wl = wcslen(w);
    if (wl + 3 >= WCAP) return 0;
    wcscpy_s(w + wl, WCAP - wl, L"\\*");
    WIN32_FIND_DATAW fd;
    HANDLE fh = FindFirstFileExW(w, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
    if (fh == INVALID_HANDLE_VALUE) return 0;
    unsigned long long t = 0;
    char *child = (char *)malloc(ZW_PATH * 2);
    do {
        if (fd.cFileName[0] == L'.' && (fd.cFileName[1] == 0 || (fd.cFileName[1] == L'.' && fd.cFileName[2] == 0))) continue;
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) { t += ((unsigned long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow; continue; }
        char nm[800];
        if (!child || WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, nm, sizeof(nm), NULL, NULL) <= 1) continue;
        snprintf(child, ZW_PATH * 2, "%s\\%s", disk, nm);
        t += tree_size(child, depth + 1);
    } while (FindNextFileW(fh, &fd));
    FindClose(fh);
    free(child);
    return t;
}
unsigned long long zw_tree_size(const char *disk) { return tree_size(disk, 0); }

// ============================== Assemblage ==============================

// 4. Remplacement d'un coup : la nouvelle version (`wtmp`, a cote de l'archive) prend sa place.
int zw_commit(const ZipEdit *e, const wchar_t *wzip, const wchar_t *wtmp) {
    wchar_t wbak[WCAP];
    if (e->create) {
        if (!MoveFileExW(wtmp, wzip, MOVEFILE_WRITE_THROUGH)) { DeleteFileW(wtmp); return ZW_ERR_REPLACE; }
        SetFileAttributesW(wzip, FILE_ATTRIBUTE_ARCHIVE);
        return ZW_OK;
    }
    // L'ancienne version devient une copie cachee a cote (meme volume : ReplaceFileW l'exige),
    // puis part la ou l'annulation la retrouvera.
    char bak[ZW_PATH + 16];
    snprintf(bak, sizeof(bak), "%s.fcundo", e->zip);
    if (!wpath(bak, wbak, WCAP)) { DeleteFileW(wtmp); return ZW_ERR_REPLACE; }
    DeleteFileW(wbak);
    if (!ReplaceFileW(wzip, wtmp, wbak, REPLACEFILE_IGNORE_MERGE_ERRORS, NULL, NULL)) {
        DeleteFileW(wtmp);
        return ZW_ERR_REPLACE;
    }
    int moved = 0;
    if (e->backup) {
        wchar_t wdst[WCAP];
        if (wpath(e->backup, wdst, WCAP)) {
            SetFileAttributesW(wbak, FILE_ATTRIBUTE_NORMAL);
            moved = MoveFileExW(wbak, wdst, MOVEFILE_COPY_ALLOWED | MOVEFILE_REPLACE_EXISTING) != 0;
        }
    }
    // Sauvegarde non deplacee : l'archive est bien remplacee, seule l'annulation est perdue
    // (l'appelant le voit : le fichier de sauvegarde n'existe pas).
    if (!moved) { SetFileAttributesW(wbak, FILE_ATTRIBUTE_NORMAL); DeleteFileW(wbak); }
    return ZW_OK;
}


int zipw_apply(const ZipEdit *e, char *errpath, size_t errcap) {
    int kind = zip_archive_kind(e->zip);
    if (kind == ARC_TAR || kind == ARC_TGZ) return tarw_apply(e, errpath, errcap);
    if (kind == ARC_TXZ || kind == ARC_7Z) return ZW_ERR_UNSUPPORTED;   // lecture seule
    Z z;
    memset(&z, 0, sizeof(z));
    z.e = e; z.errpath = errpath; z.errcap = errcap;
    z.src = INVALID_HANDLE_VALUE;
    if (errpath && errcap) errpath[0] = 0;
    SrcDir sd;
    memset(&sd, 0, sizeof(sd));
    wchar_t wzip[WCAP], wtmp[WCAP];
    char tmp[ZW_PATH + 16];
    if (!wpath(e->zip, wzip, WCAP)) return ZW_ERR_SRC;
    snprintf(tmp, sizeof(tmp), "%s.fctmp", e->zip);
    if (!wpath(tmp, wtmp, WCAP)) return ZW_ERR_WRITE;

    if (!e->create) {
        z.src = CreateFileW(wzip, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                            OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
        if (z.src == INVALID_HANDLE_VALUE || !read_srcdir(z.src, &sd)) {
            if (z.src != INVALID_HANDLE_VALUE) CloseHandle(z.src);
            return ZW_ERR_SRC;
        }
    } else if (GetFileAttributesW(wzip) != INVALID_FILE_ATTRIBUTES) {
        return ZW_ERR_REPLACE;   // ne jamais ecraser une archive existante en "creant"
    }

    z.iobuf = (unsigned char *)malloc(ZW_BUF);
    z.out.buf = (unsigned char *)malloc(ZW_BUF);
    if (!z.iobuf || !z.out.buf) { z.err = ZW_ERR_MEM; goto done; }
    // Fichier temporaire CACHE dans le dossier de l'archive : meme volume, donc remplacement
    // atomique ; cache, pour ne pas clignoter dans une liste qui montre ce dossier.
    z.out.h = CreateFileW(wtmp, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                          FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_TEMPORARY, NULL);
    if (z.out.h == INVALID_HANDLE_VALUE) { z.err = ZW_ERR_WRITE; z.out.h = NULL; goto done; }

    for (int i = 0; i < sd.n; i++) {
        const SrcEnt *s = &sd.ent[i];
        int gone = 0;
        for (int k = 0; k < e->ndel && !gone; k++) if (zw_under(s->name, e->del[k])) gone = 1;
        if (!gone) z.total += s->csize;
    }
    for (int k = 0; k < e->nadd; k++) if (e->add[k].src) z.total += tree_size(e->add[k].src, 0);

    // 1. Entrees conservees (dans leur ordre d'origine), renommees au passage.
    for (int i = 0; i < sd.n && !z.err; i++) {
        const SrcEnt *s = &sd.ent[i];
        int gone = 0;
        for (int k = 0; k < e->ndel && !gone; k++) if (zw_under(s->name, e->del[k])) gone = 1;
        if (gone) continue;
        char nn[ZW_PATH * 2];
        const char *newname = NULL;
        for (int k = 0; k < e->nren; k++) {
            size_t pl = zw_under(s->name, e->ren_from[k]);
            if (!pl) continue;
            snprintf(nn, sizeof(nn), "%s%s", e->ren_to[k], s->name + pl);
            if (strlen(nn) >= ZW_PATH) { z.err = ZW_ERR_BIG; break; }
            newname = nn;
            break;
        }
        if (!z.err) keep_entry(&z, z.src, s, newname);
    }
    // 2. Elements ajoutes.
    for (int k = 0; k < e->nadd && !z.err; k++) {
        if (!e->add[k].src) add_dir_entry(&z, e->add[k].dest, NULL);
        else zw_walk(e->add[k].src, e->add[k].dest, e->zip, z_visit, &z, &z.err, z.errpath, z.errcap);
    }
    // 2b. Elements recopies d'une archive (celle-ci ou une autre), donnees brutes. La source est
    // lue telle qu'elle etait AVANT ce passage : copier un dossier dans lui-meme ne boucle pas.
    int xk = e->xzip ? zip_archive_kind(e->xzip) : ARC_NONE;
    if (e->nx > 0 && !z.err && xk != ARC_NONE && xk != ARC_ZIP) {
        ZipArchive xa;
        if (!zip_open(e->xzip, &xa)) { z.err = ZW_ERR_SRC; set_errpath(&z, e->xzip); }
        else {
            for (int k = 0; k < e->nx; k++)
                for (int i = 0; i < xa.count; i++) if (zw_under(xa.entries[i].name, e->xfrom[k])) z.total += xa.entries[i].usize;
            for (int k = 0; k < e->nx && !z.err; k++) {
                int found = 0;
                for (int i = 0; i < xa.count && !z.err; i++) {
                    size_t pl = zw_under(xa.entries[i].name, e->xfrom[k]);
                    if (!pl) continue;
                    char nn[ZW_PATH * 2];
                    snprintf(nn, sizeof(nn), "%s%s", e->xto[k], xa.entries[i].name + pl);
                    if (strlen(nn) >= ZW_PATH) { z.err = ZW_ERR_BIG; break; }
                    found = 1;
                    add_foreign(&z, &xa, i, nn);
                }
                if (!found && !z.err) { z.err = ZW_ERR_SRC; set_errpath(&z, e->xfrom[k]); }
            }
            zip_close(&xa);
        }
    } else if (e->nx > 0 && !z.err) {
        HANDLE xh = z.src;
        SrcDir xd;
        const SrcDir *xs = &sd;
        int own = 0;
        wchar_t wx[WCAP];
        memset(&xd, 0, sizeof(xd));
        if (!e->xzip || !wpath(e->xzip, wx, WCAP)) z.err = ZW_ERR_SRC;
        else if (e->create || _wcsicmp(wx, wzip) != 0) {
            xh = CreateFileW(wx, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                             OPEN_EXISTING, 0, NULL);
            if (xh == INVALID_HANDLE_VALUE || !read_srcdir(xh, &xd)) {
                if (xh != INVALID_HANDLE_VALUE) CloseHandle(xh);
                z.err = ZW_ERR_SRC;
                set_errpath(&z, e->xzip);
            } else { xs = &xd; own = 1; }
        }
        for (int k = 0; k < e->nx; k++)   // ce qui va etre recopie compte dans l'avancement
            for (int i = 0; i < xs->n; i++) if (zw_under(xs->ent[i].name, e->xfrom[k])) z.total += xs->ent[i].csize;
        for (int k = 0; k < e->nx && !z.err; k++) {
            int found = 0;
            for (int i = 0; i < xs->n && !z.err; i++) {
                const SrcEnt *s = &xs->ent[i];
                size_t pl = zw_under(s->name, e->xfrom[k]);
                if (!pl) continue;
                char nn[ZW_PATH * 2];
                snprintf(nn, sizeof(nn), "%s%s", e->xto[k], s->name + pl);
                if (strlen(nn) >= ZW_PATH) { z.err = ZW_ERR_BIG; break; }
                found = 1;
                keep_entry(&z, xh, s, nn);
            }
            if (!found && !z.err) { z.err = ZW_ERR_SRC; set_errpath(&z, e->xfrom[k]); }
        }
        if (own) { CloseHandle(xh); srcdir_free(&xd); }
    }
    // 3. Repertoire central et fin de repertoire (commentaire d'origine conserve).
    if (!z.err) {
        unsigned long long cdoff = z.out.pos;
        // Fin de repertoire Zip64 (+ son localisateur) quand un nombre ne tient pas dans la
        // classique ; celle-ci porte alors des marqueurs, comme le veut le format.
        int z64 = z.nent >= s_z64_n || cdoff >= s_z64_at || z.cdn >= s_z64_at;
        unsigned char eocd[22], e64[56 + 20];
        if (z64) {
            unsigned long long at = cdoff + z.cdn;
            wr32(e64, 0x06064b50u); wr64(e64 + 4, 44);
            wr16(e64 + 12, 45); wr16(e64 + 14, 45);
            wr32(e64 + 16, 0); wr32(e64 + 20, 0);
            wr64(e64 + 24, z.nent); wr64(e64 + 32, z.nent);
            wr64(e64 + 40, z.cdn); wr64(e64 + 48, cdoff);
            wr32(e64 + 56, 0x07064b50u); wr32(e64 + 60, 0); wr64(e64 + 64, at); wr32(e64 + 72, 1);
        }
        wr32(eocd, 0x06054b50u);
        wr16(eocd + 4, 0); wr16(eocd + 6, 0);
        wr16(eocd + 8, z64 ? 0xFFFFu : z.nent); wr16(eocd + 10, z64 ? 0xFFFFu : z.nent);
        wr32(eocd + 12, z64 ? 0xFFFFFFFFu : (unsigned)z.cdn); wr32(eocd + 16, z64 ? 0xFFFFFFFFu : (unsigned)cdoff);
        wr16(eocd + 20, sd.clen);
        if (!wo_write(&z.out, z.cd, z.cdn) || (z64 && !wo_write(&z.out, e64, sizeof(e64))) || !wo_write(&z.out, eocd, 22) ||
            (sd.clen && !wo_write(&z.out, sd.comment, sd.clen)) || !wo_flush(&z.out) ||
            !FlushFileBuffers(z.out.h))
            z.err = ZW_ERR_WRITE;
    }
done:
    if (z.out.h) CloseHandle(z.out.h);
    if (z.src != INVALID_HANDLE_VALUE) CloseHandle(z.src);
    srcdir_free(&sd);
    free(z.iobuf); free(z.out.buf); free(z.cd);
    if (z.err) { DeleteFileW(wtmp); return z.err; }
    return zw_commit(e, wzip, wtmp);
}

int zipw_exists(const char *zip, const char *inner, int *is_dir) {
    ZipArchive za;
    if (!zip_open(zip, &za)) return 0;
    size_t il = strlen(inner);
    int found = 0;
    for (int i = 0; i < za.count && !found; i++) {
        const char *nm = za.entries[i].name;
        if (_strnicmp(nm, inner, il) != 0) continue;
        if (nm[il] == 0) { found = 1; if (is_dir) *is_dir = za.entries[i].is_dir; }
        else if (nm[il] == '/') { found = 1; if (is_dir) *is_dir = 1; }
    }
    zip_close(&za);
    return found;
}

// ============================== Extraction ==============================
// Le contenu d'une archive vient d'ailleurs : ses noms ne sont pas surs. Un nom "../../x", ou
// "C:/Windows/x", ecrirait hors du dossier vise (la "zip slip") ; "a:flux" ouvrirait un flux
// NTFS cache ; "CON" ou "nul.txt" designe un peripherique ; un point ou une espace finale sont
// replies par Windows et feraient se confondre deux noms. Chaque composant passe donc ce filtre,
// et ce qui echoue est ecarte (compte dans `skipped`), jamais "repare" en silence.
int zipw_name_safe(const char *c, size_t len) {
    if (len == 0 || (len == 1 && c[0] == '.') || (len == 2 && c[0] == '.' && c[1] == '.')) return 0;
    for (size_t i = 0; i < len; i++) {
        unsigned char ch = (unsigned char)c[i];
        if (ch < 32 || strchr("\\/:*?\"<>|", ch)) return 0;
    }
    if (c[len - 1] == '.' || c[len - 1] == ' ') return 0;
    // Peripheriques : le nom avant le premier point (extension comprise : "nul.txt" aussi).
    size_t stem = 0;
    while (stem < len && c[stem] != '.') stem++;
    while (stem > 0 && c[stem - 1] == ' ') stem--;
    static const char *const dev[] = { "CON", "PRN", "AUX", "NUL" };
    for (int k = 0; k < 4; k++) if (stem == 3 && _strnicmp(c, dev[k], 3) == 0) return 0;
    if (stem == 4 && (_strnicmp(c, "COM", 3) == 0 || _strnicmp(c, "LPT", 3) == 0) && c[3] >= '0' && c[3] <= '9') return 0;
    return 1;
}

static void set_err(char *ep, size_t cap, const char *p) { if (ep && cap) snprintf(ep, cap, "%s", p); }

// Tous les composants d'un chemin interne relatif ("a/b/c.txt").
static int rel_safe(const char *rel) {
    for (;;) {
        const char *sl = strchr(rel, '/');
        size_t l = sl ? (size_t)(sl - rel) : strlen(rel);
        if (!zipw_name_safe(rel, l)) return 0;
        if (!sl) return 1;
        rel = sl + 1;
    }
}

typedef struct {
    HANDLE             h;
    const ZipExtract  *x;
    unsigned long long done, total;
    int                abort;
} XFile;

static int xfile_sink(void *ctx, const unsigned char *p, size_t n) {
    XFile *f = (XFile *)ctx;
    while (n) {
        DWORD k = 0;
        if (!WriteFile(f->h, p, (DWORD)n, &k, NULL) || k == 0) return 0;
        p += k; n -= k;
        f->done += k;
    }
    if (f->x->tick && !f->x->tick(f->x->tick_ctx, f->done, f->total)) { f->abort = 1; return 0; }
    return 1;
}

// Cree les dossiers de `w` jusqu'au dernier composant exclu, a partir de la position `from`
// (ce qui precede existe deja). `last` : 1 = le dernier composant est lui-meme un dossier.
static void mkdirs_w(wchar_t *w, size_t from, int last) {
    size_t n = wcslen(w);
    for (size_t i = from; i <= n; i++) {
        if (i < n && w[i] != L'\\') continue;
        if (i == n && !last) break;
        wchar_t c = w[i];
        w[i] = 0;
        CreateDirectoryW(w, NULL);
        w[i] = c;
    }
}

// Table des elements demandes, indexee par leur chemin interne (casse ASCII ignoree) : chaque
// entree de l'archive cherche a quel element elle appartient en essayant ses prefixes, plutot
// que de comparer chaque entree a chaque element.
static unsigned zx_hash(const char *s, size_t n) {
    unsigned h = 2166136261u;
    for (size_t i = 0; i < n; i++) {
        unsigned c = (unsigned char)s[i];
        if (c >= 'A' && c <= 'Z') c += 32;
        h = (h ^ c) * 16777619u;
    }
    return h;
}

int zipw_extract(ZipExtract *x, char *errpath, size_t errcap) {
    if (errpath && errcap) errpath[0] = 0;
    x->skipped = 0;
    if (x->n <= 0) return ZW_OK;
    ZipArchive za;
    if (!zip_open(x->zip, &za)) return ZW_ERR_SRC;

    unsigned cap = 16;
    while (cap < (unsigned)x->n * 2) cap <<= 1;
    int *ht = (int *)malloc(sizeof(int) * cap);
    int *own = (int *)malloc(sizeof(int) * ((size_t)za.count + 1));   // element de chaque entree
    unsigned char *seen = (unsigned char *)calloc((size_t)x->n, 1);
    wchar_t *w = (wchar_t *)malloc(sizeof(wchar_t) * WCAP * 2), *w2 = w ? w + WCAP : NULL;
    char *disk = (char *)malloc(ZW_PATH * 4);
    int r = ZW_OK;
    if (!ht || !own || !seen || !w || !disk) { r = ZW_ERR_MEM; goto done; }
    for (unsigned k = 0; k < cap; k++) ht[k] = -1;
    int all = -1;                                        // element "" : toute l'archive
    for (int i = 0; i < x->n; i++) {
        size_t l = strlen(x->inner[i]);
        if (!l) all = i;
        unsigned s = zx_hash(x->inner[i], l) & (cap - 1);
        while (ht[s] >= 0) s = (s + 1) & (cap - 1);
        ht[s] = i;
    }

    // 1) A quel element appartient chaque entree ; total a ecrire (avancement).
    unsigned long long total = 0;
    for (int e = 0; e < za.count; e++) {
        const char *nm = za.entries[e].name;
        size_t nl = strlen(nm);
        own[e] = -1;
        for (size_t l = 1; l <= nl && own[e] < 0; l++) {
            if (l < nl && nm[l] != '/') continue;
            unsigned s = zx_hash(nm, l) & (cap - 1);
            for (; ht[s] >= 0; s = (s + 1) & (cap - 1)) {
                const char *t = x->inner[ht[s]];
                if (strlen(t) == l && _strnicmp(t, nm, l) == 0) { own[e] = ht[s]; break; }
            }
        }
        if (own[e] < 0) own[e] = all;
        if (own[e] >= 0 && !za.entries[e].is_dir) total += za.entries[e].usize;
    }
    if (all >= 0 && wpath(x->out[all], w, WCAP)) { CreateDirectoryW(w, NULL); seen[all] = 1; }   // meme vide

    // 2) Ecriture, dans l'ordre de l'archive.
    XFile f = { INVALID_HANDLE_VALUE, x, 0, total, 0 };
    for (int e = 0; e < za.count && r == ZW_OK; e++) {
        int it = own[e];
        if (it < 0) continue;
        const ZipEntry *ze = &za.entries[e];
        size_t tl = strlen(x->inner[it]);
        const char *rel = ze->name + tl;                 // "" (l'element lui-meme) ou "/reste"
        if (*rel == '/') rel++;
        seen[it] = 1;
        if (*rel && !rel_safe(rel)) {
            // Ecartee -- mais le dossier qui la contenait existe bien, meme s'il reste vide.
            x->skipped++;
            if (wpath(x->out[it], w, WCAP)) CreateDirectoryW(w, NULL);
            continue;
        }
        if (*rel) snprintf(disk, ZW_PATH * 4, "%s\\%s", x->out[it], rel);
        else      snprintf(disk, ZW_PATH * 4, "%s", x->out[it]);
        if (!wpath(disk, w, WCAP)) { r = ZW_ERR_WRITE; set_err(errpath, errcap, disk); break; }
        size_t root = 0;                                 // ce qui precede out[it] existe deja
        if (wpath(x->out[it], w2, WCAP)) {
            wchar_t *bs = wcsrchr(w2, L'\\');
            root = bs ? (size_t)(bs - w2) + 1 : 0;
        }
        if (ze->is_dir) { mkdirs_w(w, root, 1); continue; }
        mkdirs_w(w, root, 0);
        f.h = CreateFileW(w, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (f.h == INVALID_HANDLE_VALUE) { r = ZW_ERR_WRITE; set_err(errpath, errcap, disk); break; }
        int xr = zip_extract_stream(&za, e, xfile_sink, &f);
        if (xr == ZIPX_OK && ze->mtime) {
            FILETIME ft;
            ft.dwLowDateTime = (DWORD)ze->mtime; ft.dwHighDateTime = (DWORD)(ze->mtime >> 32);
            SetFileTime(f.h, NULL, NULL, &ft);
        }
        CloseHandle(f.h);
        f.h = INVALID_HANDLE_VALUE;
        if (xr != ZIPX_OK) {
            DeleteFileW(w);                              // jamais un fichier a moitie juste
            r = f.abort ? ZW_ERR_ABORT : xr == ZIPX_ERR_SINK ? ZW_ERR_WRITE :
                xr == ZIPX_ERR_UNSUPPORTED ? ZW_ERR_UNSUPPORTED : xr == ZIPX_ERR_MEM ? ZW_ERR_MEM :
                xr == ZIPX_ERR_READ ? ZW_ERR_SRC : ZW_ERR_CORRUPT;
            set_err(errpath, errcap, r == ZW_ERR_WRITE ? disk : ze->name);
        }
    }
    // Dates des dossiers, en dernier : chaque fichier ecrit dans un dossier remet la sienne a
    // l'heure courante. (Un dossier seulement deduit des chemins n'a pas de date a rendre.)
    for (int e = 0; e < za.count && r == ZW_OK; e++) {
        const ZipEntry *ze = &za.entries[e];
        if (own[e] < 0 || !ze->is_dir || !ze->mtime) continue;
        const char *rel = ze->name + strlen(x->inner[own[e]]);
        if (*rel == '/') rel++;
        if (*rel && !rel_safe(rel)) continue;
        if (*rel) snprintf(disk, ZW_PATH * 4, "%s\\%s", x->out[own[e]], rel);
        else      snprintf(disk, ZW_PATH * 4, "%s", x->out[own[e]]);
        if (!wpath(disk, w, WCAP)) continue;
        HANDLE h = CreateFileW(w, FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
        if (h == INVALID_HANDLE_VALUE) continue;
        FILETIME ft;
        ft.dwLowDateTime = (DWORD)ze->mtime; ft.dwHighDateTime = (DWORD)(ze->mtime >> 32);
        SetFileTime(h, NULL, NULL, &ft);
        CloseHandle(h);
    }
    // Un element demande que l'archive ne contient pas (ou plus) : on le dit.
    for (int i = 0; i < x->n && r == ZW_OK; i++)
        if (!seen[i]) { r = ZW_ERR_SRC; set_err(errpath, errcap, x->inner[i]); }

done:
    free(ht); free(own); free(seen); free(w); free(disk);
    zip_close(&za);
    return r;
}
