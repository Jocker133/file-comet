// fs/zipfmt.c — lecture d'archives ZIP + inflate RFC 1951 ecrit MAISON (zero dependance).
//
// L'inflate est une adaptation du decodage canonique de reference ("puff" de Mark Adler,
// domaine public) : decodage des codes de Huffman bit a bit, sans tables accelerees.
// C'est ~3-5x plus lent que zlib, largement suffisant pour ouvrir un fichier d'archive
// (quelques Mo -> quelques ms) et surtout LISIBLE : chaque etape suit la RFC.
//
// Format ZIP (lecture) : on ne lit QUE le repertoire central (a la fin du fichier), la
// source de verite -- les local headers ne servent qu'a retrouver le debut des donnees
// (leur champ "extra" peut differer de celui du central directory).

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "zipfmt.h"
#include "arcpriv.h" // lecteurs tar et 7z
#include "files.h"   // files_long_wpath

// ============================ § inflate (RFC 1951) ============================

// Deux usages. A PLAT : tout le flux compresse est en memoire et la sortie aussi, qui sert
// elle-meme de fenetre LZ77 (zip_inflate, et les objets git). En FLUX : l'entree arrive par
// morceaux (`refill`) et la sortie tourne dans un ANNEAU de 128 Kio, vide vers `flush` au fil
// de l'eau -- de quoi extraire un fichier de plusieurs Gio sans le tenir en memoire. Deflate ne
// regarde jamais a plus de 32 Kio en arriere : l'anneau garde ces 32 Kio d'historique plus ce
// qui attend d'etre vide (au plus INF_FLUSH + une copie de 258 octets).
#define INF_RING  (1u << 17)
#define INF_FLUSH (1u << 16)

typedef struct {
    const unsigned char *src; size_t srclen, pos;   // tampon d'entree courant
    int (*refill)(void *ctx, const unsigned char **buf, size_t *len);   // NULL = tout est la
    void *rctx;
    unsigned int bitbuf; int bitcnt;                // reservoir de bits (LSB-first)
    unsigned char *dst; size_t dstcap, out;         // sortie ; dstcap borne la sortie TOTALE
    size_t mask;                                    // SIZE_MAX a plat, INF_RING - 1 en anneau
    size_t flushed;                                 // anneau : sortie deja rendue a `flush`
    int (*flush)(void *ctx, const unsigned char *p, size_t n);   // NULL = a plat
    void *fctx;
} InfState;

// Octet suivant du flux compresse, en rechargeant le tampon si besoin. -1 si epuise.
static int inf_byte(InfState *s) {
    if (s->pos >= s->srclen) {
        if (!s->refill || !s->refill(s->rctx, &s->src, &s->srclen) || !s->srclen) return -1;
        s->pos = 0;
    }
    return s->src[s->pos++];
}

// Anneau : rend a `flush` tout ce qui n'a pas encore ete rendu (en deux fois s'il fait le tour).
static int inf_drain(InfState *s) {
    while (s->flushed < s->out) {
        size_t at = s->flushed & s->mask, n = s->out - s->flushed;
        if (n > INF_RING - at) n = INF_RING - at;
        if (!s->flush(s->fctx, s->dst + at, n)) return -1;
        s->flushed += n;
    }
    return 0;
}

// Lit `need` bits (0..25), poids faible d'abord. -1 si le flux est epuise.
static int inf_bits(InfState *s, int need) {
    unsigned int val = s->bitbuf;
    while (s->bitcnt < need) {
        int b = inf_byte(s);
        if (b < 0) return -1;
        val |= (unsigned int)b << s->bitcnt;
        s->bitcnt += 8;
    }
    s->bitbuf = val >> need;
    s->bitcnt -= need;
    return (int)(val & (((unsigned int)1 << need) - 1));
}

#define MAXBITS   15    // longueur max d'un code de Huffman
#define MAXLCODES 286   // codes litteraux/longueurs
#define MAXDCODES 30    // codes de distance
#define MAXCODES  (MAXLCODES + MAXDCODES)
#define FIXLCODES 288   // table litterale des blocs a Huffman FIXE

// Table de Huffman CANONIQUE : count[l] = nb de codes de longueur l ; symbol[] = symboles
// tries par (longueur, ordre d'apparition). Suffit a decoder bit a bit.
typedef struct { short count[MAXBITS + 1]; short symbol[FIXLCODES]; } Huff;

// Construit la table depuis les longueurs de codes. 0 = complet, >0 = incomplet (tolere
// pour un code unique), <0 = sur-souscrit (flux invalide).
static int huf_build(Huff *h, const short *length, int n) {
    short offs[MAXBITS + 1];
    for (int len = 0; len <= MAXBITS; len++) h->count[len] = 0;
    for (int sym = 0; sym < n; sym++) h->count[length[sym]]++;
    if (h->count[0] == n) return 0;                  // aucun code
    int left = 1;                                    // codes restants possibles
    for (int len = 1; len <= MAXBITS; len++) {
        left <<= 1;
        left -= h->count[len];
        if (left < 0) return left;                   // plus de codes que de place
    }
    offs[1] = 0;
    for (int len = 1; len < MAXBITS; len++) offs[len + 1] = (short)(offs[len] + h->count[len]);
    for (int sym = 0; sym < n; sym++)
        if (length[sym] != 0) h->symbol[offs[length[sym]]++] = (short)sym;
    return left;
}

// Decode UN symbole (bit a bit, codes canoniques : a chaque longueur, les codes valides
// forment une plage contigue -- si le code lu est dans la plage, c'est notre symbole).
static int huf_decode(InfState *s, const Huff *h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len <= MAXBITS; len++) {
        int b = inf_bits(s, 1);
        if (b < 0) return -1;
        code |= b;
        int count = h->count[len];
        if (code - count < first) return h->symbol[index + (code - first)];
        index += count;
        first = (first + count) << 1;
        code <<= 1;
    }
    return -1;   // aucun code de cette longueur : flux invalide
}

// Boucle de decodage d'un bloc compresse : litteraux + paires (longueur, distance).
static int inf_codes(InfState *s, const Huff *lencode, const Huff *distcode) {
    static const short lens_base[29] = {
        3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
        35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
    static const short lens_extra[29] = {
        0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
        3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
    static const short dist_base[30] = {
        1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
        257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
    static const short dist_extra[30] = {
        0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
        7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };
    for (;;) {
        int sym = huf_decode(s, lencode);
        if (sym < 0) return -1;
        if (sym < 256) {                             // litteral
            if (s->out >= s->dstcap) return -1;
            s->dst[s->out & s->mask] = (unsigned char)sym;
            s->out++;
        } else if (sym == 256) {                     // fin de bloc
            return 0;
        } else {                                     // paire (longueur, distance)
            sym -= 257;
            if (sym >= 29) return -1;
            int eb = lens_extra[sym], ev = 0;
            if (eb) { ev = inf_bits(s, eb); if (ev < 0) return -1; }
            int len = lens_base[sym] + ev;
            int dsym = huf_decode(s, distcode);
            if (dsym < 0 || dsym >= 30) return -1;
            eb = dist_extra[dsym]; ev = 0;
            if (eb) { ev = inf_bits(s, eb); if (ev < 0) return -1; }
            size_t dist = (size_t)dist_base[dsym] + (size_t)ev;
            if (dist > s->out) return -1;            // reference AVANT le debut de la sortie
            if (s->out + (size_t)len > s->dstcap) return -1;
            size_t m = s->mask;
            for (int k = 0; k < len; k++) {          // copie octet par octet : dist peut
                s->dst[s->out & m] = s->dst[(s->out - dist) & m];   // chevaucher la zone ecrite (RLE)
                s->out++;
            }
        }
        if (s->flush && s->out - s->flushed >= INF_FLUSH && inf_drain(s)) return -1;
    }
}

// Bloc STORED (btype 00) : realigne a l'octet, LEN/~LEN, copie brute.
static int inf_stored(InfState *s) {
    s->bitbuf = 0; s->bitcnt = 0;
    int b[4];
    for (int k = 0; k < 4; k++) if ((b[k] = inf_byte(s)) < 0) return -1;
    unsigned int len  = (unsigned int)b[0] | ((unsigned int)b[1] << 8);
    unsigned int nlen = (unsigned int)b[2] | ((unsigned int)b[3] << 8);
    if ((len ^ 0xFFFFu) != nlen) return -1;
    if (s->out + len > s->dstcap) return -1;
    if (!s->flush) {                                 // a plat : tout est deja en memoire
        if (s->pos + len > s->srclen) return -1;
        memcpy(s->dst + s->out, s->src + s->pos, len);
        s->pos += len;
        s->out += len;
        return 0;
    }
    while (len) {                                    // en flux : par morceaux du tampon d'entree
        if (s->pos >= s->srclen) {
            int c = inf_byte(s);
            if (c < 0) return -1;
            s->pos--;                                // l'octet relu reste a copier
        }
        // Borne : jusqu'au bout de l'anneau, et pas plus que ce qui reste avant le prochain
        // vidage -- au-dela, on ecraserait l'historique de 32 Kio.
        size_t n = s->srclen - s->pos, room = INF_RING - (s->out & s->mask);
        size_t lim = INF_FLUSH - (s->out - s->flushed);
        if (n > len) n = len;
        if (n > room) n = room;
        if (n > lim) n = lim;
        memcpy(s->dst + (s->out & s->mask), s->src + s->pos, n);
        s->pos += n; s->out += n; len -= (unsigned int)n;
        if (s->out - s->flushed >= INF_FLUSH && inf_drain(s)) return -1;
    }
    return 0;
}

// Bloc a Huffman FIXE (btype 01) : tables imposees par la RFC (construites a la volee,
// c'est trois boucles -- pas de static lazy-init, donc pas de course entre threads).
static int inf_fixed(InfState *s) {
    Huff lencode, distcode;
    short lengths[FIXLCODES];
    int sym = 0;
    for (; sym < 144; sym++) lengths[sym] = 8;
    for (; sym < 256; sym++) lengths[sym] = 9;
    for (; sym < 280; sym++) lengths[sym] = 7;
    for (; sym < FIXLCODES; sym++) lengths[sym] = 8;
    huf_build(&lencode, lengths, FIXLCODES);
    for (sym = 0; sym < MAXDCODES; sym++) lengths[sym] = 5;
    huf_build(&distcode, lengths, MAXDCODES);
    return inf_codes(s, &lencode, &distcode);
}

// Bloc a Huffman DYNAMIQUE (btype 10) : les tables sont transmises... compressees par un
// troisieme code de Huffman (le "code des longueurs de codes"), avec repetitions 16/17/18.
static int inf_dynamic(InfState *s) {
    static const short ord[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
    short lengths[MAXCODES];
    Huff lencode, distcode;
    int nlen  = inf_bits(s, 5); if (nlen  < 0) return -1; nlen  += 257;
    int ndist = inf_bits(s, 5); if (ndist < 0) return -1; ndist += 1;
    int ncode = inf_bits(s, 4); if (ncode < 0) return -1; ncode += 4;
    if (nlen > MAXLCODES || ndist > MAXDCODES) return -1;

    for (int i = 0; i < ncode; i++) {
        int b = inf_bits(s, 3);
        if (b < 0) return -1;
        lengths[ord[i]] = (short)b;
    }
    for (int i = ncode; i < 19; i++) lengths[ord[i]] = 0;
    if (huf_build(&lencode, lengths, 19) != 0) return -1;   // ce code-la doit etre complet

    int index = 0;
    while (index < nlen + ndist) {
        int sym = huf_decode(s, &lencode);
        if (sym < 0) return -1;
        if (sym < 16) {
            lengths[index++] = (short)sym;
        } else {
            int len = 0, rep, b;
            if (sym == 16) {
                if (index == 0) return -1;               // rien a repeter
                len = lengths[index - 1];
                b = inf_bits(s, 2); if (b < 0) return -1; rep = 3 + b;
            } else if (sym == 17) {
                b = inf_bits(s, 3); if (b < 0) return -1; rep = 3 + b;
            } else {
                b = inf_bits(s, 7); if (b < 0) return -1; rep = 11 + b;
            }
            if (index + rep > nlen + ndist) return -1;
            while (rep--) lengths[index++] = (short)len;
        }
    }
    if (lengths[256] == 0) return -1;                    // il FAUT un code de fin de bloc

    int e = huf_build(&lencode, lengths, nlen);
    if (e < 0 || (e > 0 && nlen - lencode.count[0] != 1)) return -1;   // incomplet tolere si 1 code
    e = huf_build(&distcode, lengths + nlen, ndist);
    if (e < 0 || (e > 0 && ndist - distcode.count[0] != 1)) return -1;
    return inf_codes(s, &lencode, &distcode);
}

static long long inf_run(InfState *s) {
    int last, type, err;
    do {
        last = inf_bits(s, 1);        // 1 = dernier bloc
        type = inf_bits(s, 2);        // 00 stored / 01 fixe / 10 dynamique
        if (last < 0 || type < 0) return -1;
        err = (type == 0) ? inf_stored(s)
            : (type == 1) ? inf_fixed(s)
            : (type == 2) ? inf_dynamic(s) : -1;
        if (err) return -1;
    } while (!last);
    if (s->flush && inf_drain(s)) return -1;
    return (long long)s->out;
}

long long zip_inflate(const unsigned char *src, size_t srclen, unsigned char *dst, size_t dstcap) {
    InfState s = {0};
    s.src = src; s.srclen = srclen;
    s.dst = dst; s.dstcap = dstcap;
    s.mask = (size_t)-1;
    return inf_run(&s);
}

// Flux deflate sans taille connue, sortie dans l'anneau (cf. InfState) puis rendue a `fl`.
static int inf_stream_init(InfState *s, ZipRefill rf, void *rctx, ZipFlush fl, void *fctx) {
    memset(s, 0, sizeof(*s));
    s->refill = rf; s->rctx = rctx;
    s->dst = (unsigned char *)malloc(INF_RING);
    if (!s->dst) return 0;
    s->dstcap = (size_t)-1; s->mask = INF_RING - 1;
    s->flush = fl; s->fctx = fctx;
    return 1;
}

int zip_inflate_stream(ZipRefill rf, void *rctx, ZipFlush fl, void *fctx) {
    InfState s;
    if (!inf_stream_init(&s, rf, rctx, fl, fctx)) return 0;
    long long r = inf_run(&s);
    free(s.dst);
    return r >= 0;
}

// gzip (RFC 1952) : en-tete, flux deflate, CRC32 + taille. Plusieurs membres a la suite (ce que
// produit `cat a.gz b.gz`) donnent le contenu de l'un puis de l'autre.
static unsigned rd32le_(const unsigned char *p) { return (unsigned)p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24); }
typedef struct { ZipFlush fl; void *fctx; unsigned crc; unsigned long long n; } GzMember;
static int gz_member_flush(void *ctx, const unsigned char *p, size_t n) {
    GzMember *m = (GzMember *)ctx;
    m->crc = zip_crc32_update(m->crc, p, n);
    m->n += n;
    return m->fl(m->fctx, p, n);
}

int zip_gunzip(ZipRefill rf, void *rctx, ZipFlush fl, void *fctx) {
    GzMember m = { fl, fctx, 0, 0 };
    InfState s;
    if (!inf_stream_init(&s, rf, rctx, gz_member_flush, &m)) return 0;
    int ok = 1, first = 1;
    for (;;) {
        int b0 = inf_byte(&s);
        if (b0 < 0) { ok = !first; break; }                 // fin : au moins un membre lu
        int b1 = inf_byte(&s);
        if (b0 == 0 && !first) {                            // bourrage de zeros apres le dernier membre
            while (inf_byte(&s) == 0) {}
            break;
        }
        int cm = inf_byte(&s), flg = inf_byte(&s);
        if (b0 != 0x1F || b1 != 0x8B || cm != 8 || flg < 0 || (flg & 0xE0)) { ok = 0; break; }
        for (int k = 0; k < 6; k++) if (inf_byte(&s) < 0) { ok = 0; break; }   // date, XFL, OS
        if (!ok) break;
        if (flg & 4) {                                      // FEXTRA
            int a = inf_byte(&s), b = inf_byte(&s);
            if (a < 0 || b < 0) { ok = 0; break; }
            for (int k = a | (b << 8); k > 0; k--) if (inf_byte(&s) < 0) { ok = 0; break; }
        }
        if (ok && (flg & 8))  { int c; do { c = inf_byte(&s); } while (c > 0); if (c < 0) ok = 0; }   // FNAME
        if (ok && (flg & 16)) { int c; do { c = inf_byte(&s); } while (c > 0); if (c < 0) ok = 0; }   // FCOMMENT
        if (ok && (flg & 2))  { if (inf_byte(&s) < 0 || inf_byte(&s) < 0) ok = 0; }                  // FHCRC
        if (!ok) break;
        m.crc = 0; m.n = 0;
        s.bitbuf = 0; s.bitcnt = 0;
        if (inf_run(&s) < 0) { ok = 0; break; }
        s.bitbuf = 0; s.bitcnt = 0;                         // le pied commence a l'octet suivant
        unsigned char t[8];
        for (int k = 0; k < 8; k++) { int c = inf_byte(&s); if (c < 0) { ok = 0; break; } t[k] = (unsigned char)c; }
        if (!ok) break;
        if (rd32le_(t) != m.crc || rd32le_(t + 4) != (unsigned)(m.n & 0xFFFFFFFFu)) { ok = 0; break; }
        first = 0;
    }
    free(s.dst);
    return ok;
}

// ============================ § format ZIP ============================

static unsigned int rd16(const unsigned char *p) { return (unsigned int)p[0] | ((unsigned int)p[1] << 8); }
static unsigned int rd32(const unsigned char *p) {
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8) | ((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24);
}
static unsigned long long rd64(const unsigned char *p) { return (unsigned long long)rd32(p) | ((unsigned long long)rd32(p + 4) << 32); }

// Lecture positionnelle : l'offset voyage dans l'OVERLAPPED (handle synchrone), sans toucher au
// pointeur de fichier partage -- plusieurs threads lisent le meme handle (flux BCJ2 de 7z).
int zipf_read_at(HANDLE h, unsigned long long off, void *buf, unsigned int len) {
    OVERLAPPED ov;
    memset(&ov, 0, sizeof(ov));
    ov.Offset = (DWORD)off; ov.OffsetHigh = (DWORD)(off >> 32);
    DWORD got = 0;
    return ReadFile(h, buf, len, &got, &ov) && got == len;
}

static int zip_read_at(HANDLE h, unsigned long long off, void *buf, unsigned int len) { return zipf_read_at(h, off, buf, len); }

// Nom : bit 11 des flags = UTF-8 ; sinon encodage OEM historique (CP437 de fait).
void zip_name_utf8(const unsigned char *rawp, unsigned int nlen, unsigned int flags, char *out, size_t cap) {
    char raw[520];
    unsigned int cp = (nlen < sizeof(raw) - 1) ? nlen : (unsigned int)sizeof(raw) - 1;
    memcpy(raw, rawp, cp);
    raw[cp] = 0;
    if (flags & (1u << 11)) {
        snprintf(out, cap, "%s", raw);
    } else {
        wchar_t wn[520];
        int wl = MultiByteToWideChar(437, 0, raw, -1, wn, 520);
        if (wl <= 0) wl = MultiByteToWideChar(CP_OEMCP, 0, raw, -1, wn, 520);
        if (wl > 0) WideCharToMultiByte(CP_UTF8, 0, wn, -1, out, (int)cap, NULL, NULL);
        else snprintf(out, cap, "%s", raw);
    }
    for (char *q = out; *q; q++) if (*q == '\\') *q = '/';   // separateur unique
}

static int zip_open_zip(HANDLE h, ZipArchive *za);

int zip_open(const char *path_utf8, ZipArchive *za) {
    memset(za, 0, sizeof(*za));
    wchar_t wp[1024];
    if (files_long_wpath(path_utf8, wp, 1024) <= 0) return 0;
    HANDLE h = CreateFileW(wp, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    // Le type vient du NOM ; le contenu tranche pour la compression d'un tar. Tout ce qui n'est
    // ni tar ni 7z passe par le lecteur zip -- y compris les .docx, .xlsx (des zip).
    int kind = zip_archive_kind(path_utf8);
    unsigned char sig[8] = { 0 };
    zip_read_at(h, 0, sig, 6);
    int ok;
    if (kind == ARC_7Z || (sig[0] == '7' && sig[1] == 'z' && sig[2] == 0xBC && sig[3] == 0xAF)) ok = sz_open(path_utf8, h, za);
    else if (kind == ARC_TAR || kind == ARC_TGZ || kind == ARC_TXZ) ok = tar_open(path_utf8, h, za);
    else ok = zip_open_zip(h, za);
    if (!ok) { zip_close(za); memset(za, 0, sizeof(*za)); CloseHandle(h); return 0; }
    za->h = h;
    return 1;
}

static int zip_open_zip(HANDLE h, ZipArchive *za) {
    za->kind = ARC_ZIP;
    LARGE_INTEGER fsz;
    if (!GetFileSizeEx(h, &fsz) || fsz.QuadPart < 22) { return 0; }

    // EOCD ("PK\5\6") : dans les 22 + 65535 derniers octets (le commentaire est borne a 64 Ko).
    unsigned int tail = (fsz.QuadPart < 65557) ? (unsigned int)fsz.QuadPart : 65557u;
    unsigned char *tb = (unsigned char *)malloc(tail);
    if (!tb || !zip_read_at(h, (unsigned long long)fsz.QuadPart - tail, tb, tail)) {
        free(tb); return 0;
    }
    long long ep = -1;
    for (long long i = (long long)tail - 22; i >= 0; i--)
        if (tb[i] == 0x50 && tb[i + 1] == 0x4B && tb[i + 2] == 0x05 && tb[i + 3] == 0x06) { ep = i; break; }
    if (ep < 0) { free(tb); return 0; }
    unsigned long long n_entries = rd16(tb + ep + 10);
    unsigned long long cd_size   = rd32(tb + ep + 12);
    unsigned long long cd_off    = rd32(tb + ep + 16);
    // ZIP64 : un LOCALISATEUR ("PK\6\7") juste avant la fin de repertoire classique designe la
    // fin de repertoire 64 bits, qui porte les vrais nombres (plus de 65 535 elements, repertoire
    // au-dela de 4 Gio). Sans lui, des marqueurs 0xFFFF/0xFFFFFFFF ne se lisent pas : refus.
    int z64 = 0;
    if (ep >= 20 && rd32(tb + ep - 20) == 0x07064b50u) {
        unsigned char r[56];
        if (zip_read_at(h, rd64(tb + ep - 20 + 8), r, 56) && rd32(r) == 0x06064b50u) {
            n_entries = rd64(r + 32); cd_size = rd64(r + 40); cd_off = rd64(r + 48);
            z64 = 1;
        }
    }
    free(tb);
    if (!z64 && (n_entries == 0xFFFFu || cd_off == 0xFFFFFFFFu || cd_size == 0xFFFFFFFFu)) { return 0; }
    // Garde-fous : un repertoire plus grand que le fichier, ou plus d'entrees qu'il n'en tient
    // (46 octets au moins chacune), ne decrit pas une vraie archive.
    if (cd_size > (unsigned long long)fsz.QuadPart || cd_size > (1ull << 30) || n_entries > cd_size / 46 + 1) { return 0; }

    unsigned char *cd = (unsigned char *)malloc(cd_size ? (size_t)cd_size : 1);
    if (!cd || !zip_read_at(h, cd_off, cd, (unsigned int)cd_size)) { free(cd); return 0; }

    ZipEntry *ents = (ZipEntry *)calloc(n_entries ? (size_t)n_entries : 1, sizeof(ZipEntry));
    if (!ents) { free(cd); return 0; }
    int n = 0;
    unsigned long long p = 0;
    while ((unsigned long long)n < n_entries && p + 46 <= cd_size) {
        if (!(cd[p] == 0x50 && cd[p + 1] == 0x4B && cd[p + 2] == 0x01 && cd[p + 3] == 0x02)) break;
        unsigned int flags  = rd16(cd + p + 8);
        unsigned int method = rd16(cd + p + 10);
        unsigned int dtime  = rd16(cd + p + 12);
        unsigned int ddate  = rd16(cd + p + 14);
        unsigned int csize  = rd32(cd + p + 20);
        unsigned int usize  = rd32(cd + p + 24);
        unsigned int nlen   = rd16(cd + p + 28);
        unsigned int xlen   = rd16(cd + p + 30);
        unsigned int clen   = rd16(cd + p + 32);
        unsigned int lho    = rd32(cd + p + 42);
        if (p + 46 + nlen > cd_size) break;
        ZipEntry *e = &ents[n];

        zip_name_utf8(cd + p + 46, nlen, flags, e->name, sizeof(e->name));
        size_t el = strlen(e->name);
        e->is_dir = (el > 0 && e->name[el - 1] == '/');
        if (e->is_dir) e->name[el - 1] = 0;

        e->usize  = usize;
        e->csize  = csize;
        e->lho    = lho;
        e->method = (unsigned short)method;
        e->encrypted = (flags & 1u) ? 1 : 0;
        e->crc32 = rd32(cd + p + 16);
        {
            // L'heure DOS est une heure LOCALE (celle de la machine qui a ecrit l'archive) : la
            // prendre pour de l'UTC decalait tout de l'ecart horaire. Mieux encore, l'heure exacte
            // en UTC quand un extra la porte : NTFS (0x000A, celui de l'Explorateur et du notre)
            // ou "UT" (0x5455, secondes Unix, celui d'Info-ZIP et de 7-Zip).
            FILETIME ft, utc;
            if (DosDateTimeToFileTime((WORD)ddate, (WORD)dtime, &ft) && LocalFileTimeToFileTime(&ft, &utc))
                e->mtime = ((unsigned long long)utc.dwHighDateTime << 32) | utc.dwLowDateTime;
            const unsigned char *x = cd + p + 46 + nlen, *xe = x + xlen;
            int ntfs = 0;
            if (p + 46 + nlen + xlen <= cd_size) {
                while (xe - x >= 4) {
                    unsigned int tag = rd16(x), sz = rd16(x + 2);
                    const unsigned char *d = x + 4;
                    if ((unsigned long long)(xe - d) < sz) break;
                    if (tag == 0x000A && sz >= 32 && rd16(d + 4) == 0x0001 && rd16(d + 6) >= 24) {
                        unsigned long long t = rd64(d + 8);
                        if (t) { e->mtime = t; ntfs = 1; }
                    }
                    if (tag == 0x5455 && sz >= 5 && (d[0] & 1) && !ntfs) {
                        unsigned long long t = (unsigned long long)rd32(d + 1);
                        e->mtime = t * 10000000ull + 116444736000000000ull;
                    }
                    // ZIP64 : les champs a 0xFFFFFFFF de l'enregistrement sont ici, sur 64 bits,
                    // dans cet ordre et seulement eux.
                    if (tag == 0x0001) {
                        const unsigned char *q = d, *qe = d + sz;
                        if (usize == 0xFFFFFFFFu && qe - q >= 8) { e->usize = rd64(q); q += 8; }
                        if (csize == 0xFFFFFFFFu && qe - q >= 8) { e->csize = rd64(q); q += 8; }
                        if (lho   == 0xFFFFFFFFu && qe - q >= 8) { e->lho   = rd64(q); q += 8; }
                    }
                    x = d + sz;
                }
            }
        }
        if (e->name[0]) n++;   // entree sans nom : ignoree
        p += 46 + nlen + xlen + clen;
    }
    free(cd);
    za->h = h;
    za->entries = ents;
    za->count = n;
    return 1;
}

void zip_close(ZipArchive *za) {
    if (!za) return;
    if (za->priv) { if (za->kind == ARC_7Z) sz_close(za); else tar_close(za); }
    if (za->h && za->h != INVALID_HANDLE_VALUE) CloseHandle(za->h);
    free(za->entries);
    memset(za, 0, sizeof(*za));
}

// CRC-32 zip (reflechi, polynome 0xEDB88320). La table est construite LOCALEMENT a
// chaque appel (2k operations, negligeable devant la boucle de donnees) : appelable de
// n'importe quel thread sans lazy-init a proteger.
unsigned int zip_crc32(const void *data, size_t n) { return zip_crc32_update(0, data, n); }

unsigned int zip_crc32_update(unsigned int crc0, const void *data, size_t n) {
    unsigned int table[256];
    for (unsigned int i = 0; i < 256; i++) {
        unsigned int c = i;
        for (int k = 0; k < 8; k++) c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        table[i] = c;
    }
    unsigned int crc = crc0 ^ 0xFFFFFFFFu;
    const unsigned char *q = (const unsigned char *)data;
    for (size_t i = 0; i < n; i++) crc = table[(crc ^ q[i]) & 0xFFu] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFFu;
}

// --- Extraction en flux : l'archive est lue par blocs, la sortie rendue au puits au fil de
// l'inflate. Rien n'est tenu en memoire au-dela de l'anneau et du tampon de lecture.
#define ZX_IN (1u << 18)

typedef struct { HANDLE h; unsigned long long off, left; unsigned char *buf; } ZxIn;
static int zx_refill(void *ctx, const unsigned char **b, size_t *n) {
    ZxIn *r = (ZxIn *)ctx;
    *n = 0;
    if (!r->left) return 0;
    unsigned int want = r->left < ZX_IN ? (unsigned int)r->left : ZX_IN;
    if (!zip_read_at(r->h, r->off, r->buf, want)) return 0;
    r->off += want; r->left -= want;
    *b = r->buf; *n = want;
    return 1;
}

typedef struct { ZipSink sink; void *ctx; unsigned int crc; unsigned long long n; int failed; } ZxOut;
static int zx_flush(void *ctx, const unsigned char *p, size_t n) {
    ZxOut *o = (ZxOut *)ctx;
    o->crc = zip_crc32_update(o->crc, p, n);
    o->n += n;
    if (!o->sink(o->ctx, p, n)) { o->failed = 1; return 0; }
    return 1;
}

int zip_extract_stream(ZipArchive *za, int i, ZipSink sink, void *ctx) {
    if (!za || !sink || i < 0 || i >= za->count) return ZIPX_ERR_CORRUPT;
    ZipEntry *e = &za->entries[i];
    if (e->is_dir) return ZIPX_OK;
    if (za->kind != ARC_ZIP) {
        // tar / 7z : leur lecteur rend les donnees ; taille et CRC (quand il y en a un) verifies ici.
        ZxOut out = { sink, ctx, 0, 0, 0 };
        int r = za->kind == ARC_7Z ? sz_extract(za, i, zx_flush, &out) : tar_extract(za, i, zx_flush, &out);
        if (r == ZIPX_OK && (out.n != e->usize || (e->crc32 != 0 && out.crc != e->crc32))) r = ZIPX_ERR_CORRUPT;
        if (r != ZIPX_OK && out.failed) r = ZIPX_ERR_SINK;
        return r;
    }
    if (e->encrypted || (e->method != 0 && e->method != 8)) return ZIPX_ERR_UNSUPPORTED;

    // Le local header peut avoir un champ "extra" DIFFERENT du central directory : on le
    // relit pour trouver le vrai debut des donnees.
    unsigned char lh[30];
    if (!zip_read_at(za->h, e->lho, lh, 30)) return ZIPX_ERR_READ;
    if (!(lh[0] == 0x50 && lh[1] == 0x4B && lh[2] == 0x03 && lh[3] == 0x04)) return ZIPX_ERR_CORRUPT;
    unsigned int lnlen = rd16(lh + 26), lxlen = rd16(lh + 28);

    ZxIn  in  = { za->h, (unsigned long long)e->lho + 30 + lnlen + lxlen, e->csize, NULL };
    ZxOut out = { sink, ctx, 0, 0, 0 };
    in.buf = (unsigned char *)malloc(ZX_IN);
    if (!in.buf) return ZIPX_ERR_MEM;
    int r = ZIPX_OK;
    if (e->method == 0) {
        if (e->csize != e->usize) r = ZIPX_ERR_CORRUPT;
        while (r == ZIPX_OK && in.left) {
            const unsigned char *b; size_t n;
            if (!zx_refill(&in, &b, &n)) r = ZIPX_ERR_READ;
            else if (!zx_flush(&out, b, n)) r = ZIPX_ERR_SINK;
        }
    } else {
        unsigned char *ring = (unsigned char *)malloc(INF_RING);
        if (!ring) r = ZIPX_ERR_MEM;
        else {
            InfState s = {0};
            s.refill = zx_refill; s.rctx = &in;
            s.dst = ring; s.dstcap = (size_t)e->usize; s.mask = INF_RING - 1;
            s.flush = zx_flush; s.fctx = &out;
            long long got = inf_run(&s);
            if (out.failed) r = ZIPX_ERR_SINK;
            else if (got != (long long)e->usize) r = ZIPX_ERR_CORRUPT;
            free(ring);
        }
    }
    free(in.buf);
    // Verification d'integrite (CRC 0 tolere : certains ecrivains laissent le champ vide).
    if (r == ZIPX_OK && (out.n != e->usize || (e->crc32 != 0 && out.crc != e->crc32))) r = ZIPX_ERR_CORRUPT;
    return r;
}

typedef struct { unsigned char *p; size_t n, cap; } MemSink;
static int mem_sink(void *ctx, const unsigned char *p, size_t n) {
    MemSink *m = (MemSink *)ctx;
    if (n > m->cap - m->n) return 0;
    memcpy(m->p + m->n, p, n);
    m->n += n;
    return 1;
}

int zip_extract(ZipArchive *za, int i, void **out) {
    if (out) *out = NULL;
    if (!za || !out || i < 0 || i >= za->count) return 0;
    ZipEntry *e = &za->entries[i];
    if (e->is_dir || e->encrypted) return 0;
    if (e->method != 0 && e->method != 8) return 0;
    if (e->usize > (1ull << 31)) return 0;   // en memoire : 2 Go max (sinon, zip_extract_stream)
    MemSink m = { (unsigned char *)malloc(e->usize ? (size_t)e->usize : 1), 0, (size_t)e->usize };
    if (!m.p) return 0;
    if (zip_extract_stream(za, i, mem_sink, &m) != ZIPX_OK || m.n != (size_t)e->usize) { free(m.p); return 0; }
    *out = m.p;
    return 1;
}

// ============================ § navigation virtuelle ============================

static const struct { const char *ext; int kind; } s_arc_ext[] = {
    { ".tar.gz", ARC_TGZ }, { ".tar.xz", ARC_TXZ }, { ".tgz", ARC_TGZ }, { ".txz", ARC_TXZ },
    { ".tar", ARC_TAR }, { ".zip", ARC_ZIP }, { ".7z", ARC_7Z },
};

static int arc_ext_len(const char *name, int *kind) {
    size_t l = strlen(name);
    for (size_t k = 0; k < sizeof(s_arc_ext) / sizeof(s_arc_ext[0]); k++) {
        size_t el = strlen(s_arc_ext[k].ext);
        if (l > el && _stricmp(name + l - el, s_arc_ext[k].ext) == 0) { if (kind) *kind = s_arc_ext[k].kind; return (int)el; }
    }
    return 0;
}

int zip_archive_kind(const char *name) { int k = ARC_NONE; return arc_ext_len(name, &k) ? k : ARC_NONE; }
int zip_is_archive_name(const char *name) { return zip_archive_kind(name) != ARC_NONE; }
int zip_archive_writable(const char *name) { int k = zip_archive_kind(name); return k == ARC_ZIP || k == ARC_TAR || k == ARC_TGZ; }

void zip_archive_stem(const char *name, char *out, size_t cap) {
    const char *lf = name;
    for (const char *q = name; *q; q++) if ((*q == '\\' || *q == '/') && q[1]) lf = q + 1;
    snprintf(out, cap, "%s", lf);
    int el = arc_ext_len(out, NULL);
    size_t l = strlen(out);
    if (el && (size_t)el < l) out[l - (size_t)el] = 0;
}

int zip_split_path(const char *path, char *zippath, int zcap, char *inner, int icap) {
    size_t n = strlen(path);
    for (size_t i = 1; i <= n; i++) {
        if (i < n && path[i] != '\\') continue;      // frontiere de composant (ou fin)
        char cand[1024];
        if (i >= sizeof(cand)) return 0;
        memcpy(cand, path, i);
        cand[i] = 0;
        if (!arc_ext_len(cand, NULL)) continue;         // composant qui ne porte pas un nom d'archive
        wchar_t wp[1200];
        if (files_long_wpath(cand, wp, 1200) <= 0) continue;
        DWORD at = GetFileAttributesW(wp);
        if (at == INVALID_FILE_ATTRIBUTES || (at & FILE_ATTRIBUTE_DIRECTORY)) continue;
        snprintf(zippath, (size_t)zcap, "%s", cand);   // FICHIER .zip reel : chemin virtuel
        const char *rest = path + i;
        while (*rest == '\\') rest++;
        snprintf(inner, (size_t)icap, "%s", rest);
        for (char *q = inner; *q; q++) if (*q == '\\') *q = '/';
        size_t il = strlen(inner);
        while (il > 0 && inner[il - 1] == '/') inner[--il] = 0;
        return 1;
    }
    return 0;
}

FileList zip_scan(Arena *entries_arena, Arena *str_arena, const char *zippath, const char *inner) {
    FileList fl = {0};
    ZipArchive za;
    if (!zip_open(zippath, &za)) return fl;
    size_t il = strlen(inner);

    // Dedup des enfants directs par table de hachage ouverte (FNV du nom, casse ASCII
    // ignoree) : de nombreuses entrees partagent le meme premier composant.
    unsigned int cap = 64;
    while (cap < (unsigned int)za.count * 2 + 16) cap <<= 1;
    int *ht = (int *)malloc((size_t)cap * sizeof(int));
    if (!ht) { zip_close(&za); return fl; }
    for (unsigned int k = 0; k < cap; k++) ht[k] = -1;

    FileEntry *base = NULL;
    int count = 0;
    for (int i = 0; i < za.count; i++) {
        ZipEntry *e = &za.entries[i];
        const char *nm = e->name;
        if (il) {                                      // ne garder que le sous-arbre `inner`
            if (_strnicmp(nm, inner, il) != 0 || nm[il] != '/') continue;
            nm += il + 1;
        }
        if (!nm[0]) continue;                          // l'entree du dossier lui-meme
        const char *slash = strchr(nm, '/');
        size_t cl = slash ? (size_t)(slash - nm) : strlen(nm);
        if (cl == 0) continue;
        int child_is_dir = (slash != NULL) || e->is_dir;

        unsigned int hv = 2166136261u;
        for (size_t k = 0; k < cl; k++) {
            unsigned char c = (unsigned char)nm[k];
            if (c >= 'A' && c <= 'Z') c = (unsigned char)(c + 32);
            hv = (hv ^ c) * 16777619u;
        }
        unsigned int slot = hv & (cap - 1);
        int found = -1;
        while (ht[slot] >= 0) {
            const FileEntry *fe = &base[ht[slot]];
            if (strlen(fe->name) == cl && _strnicmp(fe->name, nm, cl) == 0) { found = ht[slot]; break; }
            slot = (slot + 1) & (cap - 1);
        }
        if (found >= 0) {
            FileEntry *fe = &base[found];
            if (child_is_dir) {                        // complete un dossier deja synthetise
                fe->is_dir = 1;
                if (!fe->mtime) fe->mtime = e->mtime;
            }
            if (slash) {                               // descendant : compteurs + taille recursive
                if (e->is_dir) fe->nfolders++;
                else { fe->nfiles++; fe->size += e->usize; }
            }
            continue;
        }
        char *ns = (char *)arena_push(str_arena, cl + 1, 1);
        memcpy(ns, nm, cl);
        ns[cl] = 0;
        FileEntry *fe = arena_push_struct(entries_arena, FileEntry);
        if (count == 0) base = fe;
        memset(fe, 0, sizeof(*fe));
        fe->name       = ns;
        fe->is_dir     = child_is_dir;
        fe->size       = child_is_dir ? 0 : e->usize;
        fe->mtime      = e->mtime;
        fe->size_ready = 1;   // taille/compteurs recursifs accumules pendant CE parcours
        if (slash) {                                   // 1re entree vue de ce dossier synthetise
            if (e->is_dir) fe->nfolders++;
            else { fe->nfiles++; fe->size += e->usize; }
        }
        ht[slot] = count;
        count++;
    }
    free(ht);
    zip_close(&za);
    fl.entries = base;
    fl.count = count;
    return fl;
}

// Extrait l'entree d'un chemin virtuel vers %TEMP%\FileComet-Zip\<nom de base> (ecrase).
// Utilise par fileops_open (ouvrir avec l'app par defaut) ET par l'Inspector (preview).
int zip_materialize(const char *path, char *out, int cap) {
    char zpath[1024], inner[1024];
    if (!zip_split_path(path, zpath, sizeof(zpath), inner, sizeof(inner))) return 0;
    if (!inner[0]) return 0;
    ZipArchive za;
    if (!zip_open(zpath, &za)) return 0;
    int ok = 0;
    int idx = -1;
    for (int i = 0; i < za.count; i++)
        if (!za.entries[i].is_dir && _stricmp(za.entries[i].name, inner) == 0) { idx = i; break; }
    void *data = NULL;
    if (idx >= 0 && zip_extract(&za, idx, &data)) {
        const char *bn = strrchr(inner, '/');
        bn = bn ? bn + 1 : inner;
        wchar_t wdir[MAX_PATH];
        GetTempPathW(MAX_PATH, wdir);
        wcscat_s(wdir, MAX_PATH, L"FileComet-Zip");
        CreateDirectoryW(wdir, NULL);
        char dir8[1024];
        WideCharToMultiByte(CP_UTF8, 0, wdir, -1, dir8, sizeof(dir8), NULL, NULL);
        snprintf(out, (size_t)cap, "%s\\%s", dir8, bn);
        wchar_t wout[1024];
        if (MultiByteToWideChar(CP_UTF8, 0, out, -1, wout, 1024) > 0) {
            HANDLE h = CreateFileW(wout, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
            if (h != INVALID_HANDLE_VALUE) {
                DWORD wr = 0;
                WriteFile(h, data, (DWORD)za.entries[idx].usize, &wr, NULL);
                CloseHandle(h);
                ok = (wr == (DWORD)za.entries[idx].usize);
            }
        }
    }
    free(data);
    zip_close(&za);
    return ok;
}
