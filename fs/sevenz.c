// fs/sevenz.c -- lecture des archives .7z (lecture seule). Cf. arcpriv.h.
//
// Structure : un en-tete de SIGNATURE (32 octets) pointe sur l'en-tete principal, a la fin du
// fichier, souvent lui-meme compresse ("en-tete encode"). Les donnees sont des flux EMBALLES
// (pack streams) ; un DOSSIER ("folder") decrit la chaine de codeurs qui les decompresse (LZMA,
// LZMA2, Deflate, filtre BCJ...) et produit un flux qui porte, a la suite, le contenu de plusieurs
// fichiers (archive "solide") : extraire le dixieme fichier d'un dossier demande de decompresser
// les neuf premiers. D'ou le CURSEUR, comme pour un tar compresse.
//
// Pris en charge : Copy, LZMA, LZMA2, Deflate, le filtre BCJ x86 en tete d'une chaine simple, et
// BCJ2 (quatre flux : celui du mode "ultra" de 7-Zip pour les executables).
// Non pris en charge (signale, pas extrait) : chiffrement AES, PPMd, BZip2, ARM...
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "arcpriv.h"
#include "lzma.h"
#include "pullstream.h"

enum { K_END = 0, K_HEADER, K_ARCPROPS, K_ADDSTREAMS, K_MAINSTREAMS, K_FILES, K_PACKINFO, K_UNPACKINFO,
       K_SUBSTREAMS, K_SIZE, K_CRC, K_FOLDER, K_UNPACKSIZE, K_NUMUNPACK, K_EMPTYSTREAM, K_EMPTYFILE,
       K_ANTI, K_NAME, K_CTIME, K_ATIME, K_MTIME, K_ATTRIB, K_COMMENT, K_ENCODED, K_STARTPOS, K_DUMMY };

#define SZ_MAXC 4   // codeurs par dossier
typedef struct { unsigned char id[8]; unsigned idlen, nin, nout; unsigned char props[16]; unsigned nprops; } SzCoder;
typedef struct {
    int                ncod;
    SzCoder            cod[SZ_MAXC];
    unsigned           nbind, bind_in[SZ_MAXC], bind_out[SZ_MAXC];
    unsigned           npacked, packed[SZ_MAXC];
    unsigned           nout_total;
    unsigned long long unpack[SZ_MAXC * 2];
    unsigned           first_pack;          // premier flux emballe de ce dossier
    unsigned           crc; int has_crc;
    unsigned           nsub;                // fichiers portes par ce dossier
} SzFolder;

typedef struct {
    unsigned long long pack_pos;            // depuis la fin de l'en-tete de signature
    unsigned           npack;
    unsigned long long *pack_size;
    unsigned           nfold;
    SzFolder          *fold;
    unsigned           nsubs;               // sous-flux (fichiers non vides), tous dossiers confondus
    unsigned long long *sub_size;
    unsigned           *sub_crc;
    unsigned char      *sub_has_crc;
} SzStreams;

// ---------------------------------------------------------------- lecture d'un tampon d'en-tete
typedef struct { const unsigned char *p; size_t n, pos; int bad; } SzBuf;
static unsigned sb_byte(SzBuf *b) { if (b->pos >= b->n) { b->bad = 1; return 0; } return b->p[b->pos++]; }
static unsigned long long sb_num(SzBuf *b) {
    unsigned first = sb_byte(b), mask = 0x80;
    unsigned long long v = 0;
    for (int i = 0; i < 8; i++) {
        if (!(first & mask)) { v |= (unsigned long long)(first & (mask - 1)) << (8 * i); return v; }
        v |= (unsigned long long)sb_byte(b) << (8 * i);
        mask >>= 1;
    }
    return v;
}
static unsigned sb_u32(SzBuf *b) { unsigned v = 0; for (int i = 0; i < 4; i++) v |= sb_byte(b) << (8 * i); return v; }
static unsigned long long sb_u64(SzBuf *b) { unsigned long long v = 0; for (int i = 0; i < 8; i++) v |= (unsigned long long)sb_byte(b) << (8 * i); return v; }
static void sb_skip(SzBuf *b, unsigned long long n) { if (n > b->n - b->pos) { b->bad = 1; b->pos = b->n; } else b->pos += (size_t)n; }

// Vecteur de bits (poids fort d'abord), precede ou non de l'octet "tous definis".
static unsigned char *sb_bits(SzBuf *b, unsigned n, int with_all) {
    unsigned char *v = (unsigned char *)calloc(n ? n : 1, 1);
    if (!v) { b->bad = 1; return NULL; }
    if (with_all && sb_byte(b)) { memset(v, 1, n); return v; }
    unsigned cur = 0, mask = 0;
    for (unsigned i = 0; i < n; i++) {
        if (!mask) { cur = sb_byte(b); mask = 0x80; }
        v[i] = (cur & mask) != 0;
        mask >>= 1;
    }
    return v;
}

// ---------------------------------------------------------------- StreamsInfo
static int sz_folder(SzBuf *b, SzFolder *f) {
    memset(f, 0, sizeof(*f));
    unsigned long long nc = sb_num(b);
    if (nc < 1 || nc > SZ_MAXC) return 0;
    f->ncod = (int)nc;
    unsigned nin = 0, nout = 0;
    for (int i = 0; i < f->ncod; i++) {
        SzCoder *c = &f->cod[i];
        unsigned mb = sb_byte(b);
        c->idlen = mb & 0x0F;
        if (c->idlen > 8 || (mb & 0x80)) return 0;
        for (unsigned k = 0; k < c->idlen; k++) c->id[k] = (unsigned char)sb_byte(b);
        if (mb & 0x10) { c->nin = (unsigned)sb_num(b); c->nout = (unsigned)sb_num(b); } else { c->nin = 1; c->nout = 1; }
        if (c->nin > SZ_MAXC || c->nout > SZ_MAXC) return 0;
        if (mb & 0x20) {
            unsigned long long ps = sb_num(b);
            if (ps > sizeof(c->props)) { sb_skip(b, ps); c->nprops = 0xFFFF; }   // proprietes inconnues : codeur non pris en charge
            else { c->nprops = (unsigned)ps; for (unsigned k = 0; k < c->nprops; k++) c->props[k] = (unsigned char)sb_byte(b); }
        }
        nin += c->nin; nout += c->nout;
    }
    if (nout < 1 || nout > SZ_MAXC * 2 || nin > SZ_MAXC * 2) return 0;
    f->nout_total = nout;
    f->nbind = nout - 1;
    for (unsigned i = 0; i < f->nbind; i++) { f->bind_in[i] = (unsigned)sb_num(b); f->bind_out[i] = (unsigned)sb_num(b); }
    if (nin < f->nbind) return 0;
    f->npacked = nin - f->nbind;
    if (f->npacked > SZ_MAXC) return 0;
    if (f->npacked == 1) {
        for (unsigned i = 0; i < nin; i++) {
            int bound = 0;
            for (unsigned k = 0; k < f->nbind; k++) if (f->bind_in[k] == i) bound = 1;
            if (!bound) { f->packed[0] = i; break; }
        }
    } else for (unsigned i = 0; i < f->npacked; i++) f->packed[i] = (unsigned)sb_num(b);
    return !b->bad;
}

// Le flux de sortie "principal" du dossier (celui qu'aucun autre codeur ne consomme).
static unsigned sz_main_out(const SzFolder *f) {
    for (unsigned o = 0; o < f->nout_total; o++) {
        int bound = 0;
        for (unsigned k = 0; k < f->nbind; k++) if (f->bind_out[k] == o) bound = 1;
        if (!bound) return o;
    }
    return 0;
}
static unsigned long long sz_folder_size(const SzFolder *f) { return f->unpack[sz_main_out(f)]; }

static void sz_digests(SzBuf *b, unsigned n, unsigned *crc, unsigned char *has) {
    unsigned char *def = sb_bits(b, n, 1);
    for (unsigned i = 0; i < n && def; i++) { has[i] = def[i]; crc[i] = def[i] ? sb_u32(b) : 0; }
    free(def);
}

static int sz_streams(SzBuf *b, SzStreams *s) {
    memset(s, 0, sizeof(*s));
    unsigned id = sb_byte(b);
    if (id == K_PACKINFO) {
        s->pack_pos = sb_num(b);
        unsigned long long np = sb_num(b);
        if (np > 1000000) return 0;
        s->npack = (unsigned)np;
        s->pack_size = (unsigned long long *)calloc(s->npack + 1, sizeof(unsigned long long));
        if (!s->pack_size) return 0;
        for (;;) {
            unsigned t = sb_byte(b);
            if (t == K_END || b->bad) break;
            if (t == K_SIZE) for (unsigned i = 0; i < s->npack; i++) s->pack_size[i] = sb_num(b);
            else if (t == K_CRC) {
                unsigned *c = (unsigned *)calloc(s->npack + 1, sizeof(unsigned));
                unsigned char *h = (unsigned char *)calloc(s->npack + 1, 1);
                if (c && h) sz_digests(b, s->npack, c, h);
                free(c); free(h);
            } else return 0;
        }
        id = sb_byte(b);
    }
    if (id == K_UNPACKINFO) {
        if (sb_byte(b) != K_FOLDER) return 0;
        unsigned long long nf = sb_num(b);
        if (nf > 1000000 || sb_byte(b) != 0) return 0;   // dossiers "externes" : jamais vus en pratique
        s->nfold = (unsigned)nf;
        s->fold = (SzFolder *)calloc(s->nfold + 1, sizeof(SzFolder));
        if (!s->fold) return 0;
        unsigned pk = 0;
        for (unsigned i = 0; i < s->nfold; i++) {
            if (!sz_folder(b, &s->fold[i])) return 0;
            s->fold[i].first_pack = pk;
            pk += s->fold[i].npacked;
            s->fold[i].nsub = 1;
        }
        if (sb_byte(b) != K_UNPACKSIZE) return 0;
        for (unsigned i = 0; i < s->nfold; i++)
            for (unsigned o = 0; o < s->fold[i].nout_total; o++) s->fold[i].unpack[o] = sb_num(b);
        for (;;) {
            unsigned t = sb_byte(b);
            if (t == K_END || b->bad) break;
            if (t == K_CRC) {
                unsigned *c = (unsigned *)calloc(s->nfold + 1, sizeof(unsigned));
                unsigned char *h = (unsigned char *)calloc(s->nfold + 1, 1);
                if (c && h) {
                    sz_digests(b, s->nfold, c, h);
                    for (unsigned i = 0; i < s->nfold; i++) { s->fold[i].crc = c[i]; s->fold[i].has_crc = h[i]; }
                }
                free(c); free(h);
            } else return 0;
        }
        id = sb_byte(b);
    }
    // Sous-flux : combien de fichiers par dossier, leurs tailles, leurs CRC.
    if (id == K_SUBSTREAMS) {
        unsigned t;
        for (;;) {
            t = sb_byte(b);
            if (t == K_NUMUNPACK) { for (unsigned i = 0; i < s->nfold; i++) s->fold[i].nsub = (unsigned)sb_num(b); continue; }
            if (t == K_CRC || t == K_SIZE || t == K_END || b->bad) break;
            sb_skip(b, sb_num(b));
        }
        unsigned total = 0;
        for (unsigned i = 0; i < s->nfold; i++) { if (s->fold[i].nsub > 1000000) return 0; total += s->fold[i].nsub; }
        s->nsubs = total;
        s->sub_size = (unsigned long long *)calloc(total + 1, sizeof(unsigned long long));
        s->sub_crc = (unsigned *)calloc(total + 1, sizeof(unsigned));
        s->sub_has_crc = (unsigned char *)calloc(total + 1, 1);
        if (!s->sub_size || !s->sub_crc || !s->sub_has_crc) return 0;
        unsigned k = 0;
        for (unsigned i = 0; i < s->nfold; i++) {
            unsigned ns = s->fold[i].nsub;
            if (!ns) continue;
            unsigned long long sum = 0;
            if (t == K_SIZE) for (unsigned j = 1; j < ns; j++) { unsigned long long z = sb_num(b); s->sub_size[k++] = z; sum += z; }
            unsigned long long fs = sz_folder_size(&s->fold[i]);
            if (sum > fs) return 0;
            s->sub_size[k++] = fs - sum;
        }
        if (t == K_SIZE) t = sb_byte(b);
        // CRC : ceux des dossiers a un seul fichier dont le CRC est deja connu ne sont pas repetes.
        unsigned need = 0;
        for (unsigned i = 0; i < s->nfold; i++) if (s->fold[i].nsub != 1 || !s->fold[i].has_crc) need += s->fold[i].nsub;
        for (;;) {
            if (t == K_END || b->bad) break;
            if (t == K_CRC) {
                unsigned *c = (unsigned *)calloc(need + 1, sizeof(unsigned));
                unsigned char *h = (unsigned char *)calloc(need + 1, 1);
                if (!c || !h) { free(c); free(h); return 0; }
                sz_digests(b, need, c, h);
                unsigned q = 0, kk = 0;
                for (unsigned i = 0; i < s->nfold; i++) {
                    if (s->fold[i].nsub == 1 && s->fold[i].has_crc) { s->sub_crc[kk] = s->fold[i].crc; s->sub_has_crc[kk] = 1; kk++; }
                    else for (unsigned j = 0; j < s->fold[i].nsub; j++, kk++, q++) { s->sub_crc[kk] = c[q]; s->sub_has_crc[kk] = h[q]; }
                }
                free(c); free(h);
            } else sb_skip(b, sb_num(b));
            t = sb_byte(b);
        }
        id = sb_byte(b);
    } else {
        // Pas de sous-flux decrits : un fichier par dossier.
        s->nsubs = s->nfold;
        s->sub_size = (unsigned long long *)calloc(s->nfold + 1, sizeof(unsigned long long));
        s->sub_crc = (unsigned *)calloc(s->nfold + 1, sizeof(unsigned));
        s->sub_has_crc = (unsigned char *)calloc(s->nfold + 1, 1);
        if (!s->sub_size || !s->sub_crc || !s->sub_has_crc) return 0;
        for (unsigned i = 0; i < s->nfold; i++) {
            s->sub_size[i] = sz_folder_size(&s->fold[i]);
            s->sub_crc[i] = s->fold[i].crc; s->sub_has_crc[i] = (unsigned char)s->fold[i].has_crc;
        }
    }
    if (id != K_END) return 0;
    return !b->bad;
}

static void sz_streams_free(SzStreams *s) {
    free(s->pack_size); free(s->fold); free(s->sub_size); free(s->sub_crc); free(s->sub_has_crc);
    memset(s, 0, sizeof(*s));
}

// ---------------------------------------------------------------- decodage d'un dossier
typedef struct { HANDLE h; unsigned long long off, left; unsigned char *buf; } SzIn;
static int szin_refill(void *ctx, const unsigned char **b, size_t *n) {
    SzIn *in = (SzIn *)ctx;
    *n = 0;
    if (!in->left) return 0;
    unsigned k = in->left < (1u << 18) ? (unsigned)in->left : (1u << 18);
    if (!zipf_read_at(in->h, in->off, in->buf, k)) return 0;
    in->off += k; in->left -= k;
    *b = in->buf; *n = k;
    return 1;
}

static int coder_is(const SzCoder *c, const unsigned char *id, unsigned n) { return c->idlen == n && memcmp(c->id, id, n) == 0; }
static const unsigned char ID_COPY[1] = { 0x00 }, ID_LZMA[3] = { 3, 1, 1 }, ID_LZMA2[1] = { 0x21 },
                           ID_DEFLATE[3] = { 4, 1, 8 }, ID_BCJ[4] = { 3, 3, 1, 3 }, ID_AES[4] = { 6, 0xF1, 7, 1 },
                           ID_BCJ2[4] = { 3, 3, 1, 0x1B };

static int is_decoder(const SzCoder *c) {
    return coder_is(c, ID_COPY, 1) || coder_is(c, ID_LZMA, 3) || coder_is(c, ID_LZMA2, 1) || coder_is(c, ID_DEFLATE, 3);
}

// Indice du codeur qui PRODUIT le flux de sortie `out`, et position de ce flux dans ses sorties.
static int coder_of_out(const SzFolder *f, unsigned out) {
    unsigned base = 0;
    for (int i = 0; i < f->ncod; i++) { if (out < base + f->cod[i].nout) return i; base += f->cod[i].nout; }
    return -1;
}
static unsigned first_in(const SzFolder *f, int c) { unsigned b = 0; for (int i = 0; i < c; i++) b += f->cod[i].nin; return b; }

// BCJ2 : le codeur principal a 4 entrees ; chacune est soit la sortie d'un decompresseur dont
// l'entree est un flux emballe, soit un flux emballe directement (le flux d'intervalle).
static int sz_bcj2_ok(const SzFolder *f) {
    int m = coder_of_out(f, sz_main_out(f));
    if (m < 0 || !coder_is(&f->cod[m], ID_BCJ2, 4) || f->cod[m].nin != 4 || f->cod[m].nout != 1) return 0;
    for (int i = 0; i < f->ncod; i++) if (i != m && (f->cod[i].nin != 1 || f->cod[i].nout != 1 || !is_decoder(&f->cod[i]) || f->cod[i].nprops == 0xFFFF)) return 0;
    return 1;
}

// Chaine prise en charge : un decompresseur sur le flux emballe, eventuellement suivi d'un BCJ.
// Rend l'indice du decompresseur (et du BCJ, ou -1), ou -1 si la chaine n'est pas prise en charge.
static int sz_chain(const SzFolder *f, int *bcj, int *encrypted) {
    *bcj = -1; *encrypted = 0;
    for (int i = 0; i < f->ncod; i++) if (coder_is(&f->cod[i], ID_AES, 4)) *encrypted = 1;
    if (sz_bcj2_ok(f)) { *bcj = -2; return coder_of_out(f, sz_main_out(f)); }
    if (f->npacked != 1) return -1;
    for (int i = 0; i < f->ncod; i++) if (f->cod[i].nin != 1 || f->cod[i].nout != 1 || f->cod[i].nprops == 0xFFFF) return -1;
    if (f->ncod == 1) {
        const SzCoder *c = &f->cod[0];
        return (coder_is(c, ID_COPY, 1) || coder_is(c, ID_LZMA, 3) || coder_is(c, ID_LZMA2, 1) || coder_is(c, ID_DEFLATE, 3)) ? 0 : -1;
    }
    if (f->ncod == 2) {
        // Avec un seul flux par codeur, les indices d'entree et de sortie sont ceux des codeurs :
        // le BCJ consomme la sortie du decompresseur.
        int m = (int)sz_main_out(f), d = 1 - m;
        if (!coder_is(&f->cod[m], ID_BCJ, 4) || f->nbind != 1 || f->bind_in[0] != (unsigned)m || f->bind_out[0] != (unsigned)d) return -1;
        const SzCoder *c = &f->cod[d];
        if (!(coder_is(c, ID_COPY, 1) || coder_is(c, ID_LZMA, 3) || coder_is(c, ID_LZMA2, 1) || coder_is(c, ID_DEFLATE, 3))) return -1;
        *bcj = m;
        return d;
    }
    return -1;
}

// Un flux d'ENTREE de BCJ2 : un decompresseur (sur son flux emballe), ou le flux emballe brut.
typedef struct { HANDLE h; unsigned long long off, size; const SzCoder *c; unsigned long long usize; } SzSub;
static int sz_sub_produce(void *ctx, PullEmit emit, void *ectx) {
    SzSub *u = (SzSub *)ctx;
    SzIn in = { u->h, u->off, u->size, (unsigned char *)malloc(1u << 18) };
    if (!in.buf) return 0;
    int ok;
    if (!u->c || coder_is(u->c, ID_COPY, 1)) {
        ok = 1;
        const unsigned char *b; size_t n;
        while (ok && szin_refill(&in, &b, &n)) if (!emit(ectx, b, n)) ok = 0;
    } else if (coder_is(u->c, ID_LZMA, 3))   ok = u->c->nprops >= 5 && lzma_decode(u->c->props, u->usize, szin_refill, &in, emit, ectx) == LZ_OK;
    else if (coder_is(u->c, ID_LZMA2, 1))    ok = u->c->nprops >= 1 && lzma2_decode(u->c->props[0], u->usize, szin_refill, &in, emit, ectx) == LZ_OK;
    else                                      ok = zip_inflate_stream(szin_refill, &in, emit, ectx);
    free(in.buf);
    return ok;
}

// Lecteur tamponne sur un PullStream (octet a octet sans aller-retour par octet).
typedef struct { PullStream *ps; unsigned char buf[65536]; size_t n, pos; } SzRd;
static int rd_byte(SzRd *r) {
    if (r->pos >= r->n) {
        long long g = pull_read(r->ps, r->buf, sizeof(r->buf));
        if (g <= 0) return -1;
        r->n = (size_t)g; r->pos = 0;
    }
    return r->buf[r->pos++];
}

// BCJ2 en decodage (format du kit LZMA, Bcj2) : le flux principal porte le code sans les
// adresses des E8 (call), E9 (jmp) et 0F 8x (jcc) ; un bit code par intervalle dit, pour chacun,
// si son adresse a ete convertie -- elle se lit alors (absolue, poids fort d'abord) dans le flux
// des appels ou celui des sauts, et redevient relative.
#define B2_IsJ(b0, b1) (((b1) & 0xFE) == 0xE8 || ((b0) == 0x0F && ((b1) & 0xF0) == 0x80))
static int sz_bcj2(SzRd *in4, unsigned long long out_size, ZipFlush fl, void *fctx) {
    unsigned short prob[2 + 256];
    for (int i = 0; i < 258; i++) prob[i] = 1024;
    unsigned range = 0xFFFFFFFFu, code = 0;
    for (int i = 0; i < 5; i++) { int b = rd_byte(&in4[3]); if (b < 0) return 0; code = (code << 8) | (unsigned)b; }
    unsigned char out[65536];
    size_t on = 0;
    unsigned long long pos = 0;
    unsigned prev = 0;
#define B2_PUT(x) do { out[on++] = (unsigned char)(x); pos++; if (on == sizeof(out)) { if (!fl(fctx, out, on)) return 0; on = 0; } } while (0)
    while (pos < out_size) {
        int b = rd_byte(&in4[0]);
        if (b < 0) return 0;
        B2_PUT(b);
        if (!B2_IsJ(prev, (unsigned)b)) { prev = (unsigned)b; continue; }
        if (pos == out_size) break;
        unsigned short *p = b == 0xE8 ? &prob[prev] : b == 0xE9 ? &prob[256] : &prob[257];
        unsigned bound = (range >> 11) * *p;
        int bit;
        if (code < bound) { range = bound; *p = (unsigned short)(*p + ((2048 - *p) >> 5)); bit = 0; }
        else              { range -= bound; code -= bound; *p = (unsigned short)(*p - (*p >> 5)); bit = 1; }
        if (range < (1u << 24)) { int c = rd_byte(&in4[3]); if (c < 0) return 0; range <<= 8; code = (code << 8) | (unsigned)c; }
        if (!bit) { prev = (unsigned)b; continue; }
        SzRd *src = b == 0xE8 ? &in4[1] : &in4[2];
        unsigned v = 0;
        for (int k = 0; k < 4; k++) { int c = rd_byte(src); if (c < 0) return 0; v = (v << 8) | (unsigned)c; }
        unsigned dest = v - (unsigned)(pos + 4);
        B2_PUT(dest); if (pos == out_size) break;
        B2_PUT(dest >> 8); if (pos == out_size) break;
        B2_PUT(dest >> 16); if (pos == out_size) break;
        B2_PUT(dest >> 24);
        prev = (dest >> 24) & 0xFF;
    }
#undef B2_PUT
    return on == 0 || fl(fctx, out, on);
}

static unsigned long long sz_pack_off(const SzStreams *s, unsigned k) {
    unsigned long long off = 32 + s->pack_pos;
    for (unsigned j = 0; j < k && j < s->npack; j++) off += s->pack_size[j];
    return off;
}

static int sz_decode_bcj2(HANDLE h, const SzStreams *s, const SzFolder *f, int m, ZipFlush fl, void *fctx) {
    SzSub sub[4];
    SzRd *rd = (SzRd *)calloc(4, sizeof(SzRd));
    if (!rd) return 0;
    int ok = 1;
    unsigned in0 = first_in(f, m);
    for (unsigned j = 0; j < 4 && ok; j++) {
        unsigned in = in0 + j;
        memset(&sub[j], 0, sizeof(sub[j]));
        sub[j].h = h;
        // Lie a la sortie d'un decompresseur ?
        int bound = -1;
        for (unsigned k = 0; k < f->nbind; k++) if (f->bind_in[k] == in) bound = (int)f->bind_out[k];
        unsigned pin = in;
        if (bound >= 0) {
            int c = coder_of_out(f, (unsigned)bound);
            if (c < 0) { ok = 0; break; }
            sub[j].c = &f->cod[c];
            sub[j].usize = f->unpack[bound];
            pin = first_in(f, c);
        }
        int pk = -1;
        for (unsigned k = 0; k < f->npacked; k++) if (f->packed[k] == pin) pk = (int)k;
        if (pk < 0 || f->first_pack + (unsigned)pk >= s->npack) { ok = 0; break; }
        sub[j].off = sz_pack_off(s, f->first_pack + (unsigned)pk);
        sub[j].size = s->pack_size[f->first_pack + (unsigned)pk];
        rd[j].ps = pull_open(sz_sub_produce, &sub[j]);
        if (!rd[j].ps) ok = 0;
    }
    if (ok) ok = sz_bcj2(rd, f->unpack[sz_main_out(f)], fl, fctx);
    for (unsigned j = 0; j < 4; j++) if (rd[j].ps) pull_close(rd[j].ps);
    free(rd);
    return ok;
}

// Decompresse le dossier `fi` et pousse sa sortie a `fl`. 1 = flux complet.
static int sz_decode_folder(HANDLE h, const SzStreams *s, unsigned fi, ZipFlush fl, void *fctx) {
    const SzFolder *f = &s->fold[fi];
    int bcj, enc;
    int d = sz_chain(f, &bcj, &enc);
    if (d < 0) return 0;
    if (bcj == -2) return sz_decode_bcj2(h, s, f, d, fl, fctx);
    unsigned long long off = 32 + s->pack_pos;
    for (unsigned k = 0; k < f->first_pack && k < s->npack; k++) off += s->pack_size[k];
    SzIn in = { h, off, f->first_pack < s->npack ? s->pack_size[f->first_pack] : 0, (unsigned char *)malloc(1u << 18) };
    if (!in.buf) return 0;
    LzBcj bc;
    ZipFlush out = fl;
    void *octx = fctx;
    if (bcj >= 0) { lz_bcj_init(&bc, 0, fl, fctx); out = lz_bcj_flush; octx = &bc; }
    const SzCoder *c = &f->cod[d];
    unsigned long long usz = f->unpack[d];
    int ok;
    if (coder_is(c, ID_LZMA, 3))         ok = c->nprops >= 5 && lzma_decode(c->props, usz, szin_refill, &in, out, octx) == LZ_OK;
    else if (coder_is(c, ID_LZMA2, 1))   ok = c->nprops >= 1 && lzma2_decode(c->props[0], usz, szin_refill, &in, out, octx) == LZ_OK;
    else if (coder_is(c, ID_DEFLATE, 3)) ok = zip_inflate_stream(szin_refill, &in, out, octx);
    else {                                // Copy
        ok = 1;
        const unsigned char *b; size_t n;
        while (ok && szin_refill(&in, &b, &n)) if (!out(octx, b, n)) ok = 0;
    }
    if (ok && bcj >= 0) ok = lz_bcj_end(&bc);
    free(in.buf);
    return ok;
}

typedef struct { unsigned char *p; size_t n, cap; } SzMem;
static int szmem_flush(void *ctx, const unsigned char *p, size_t n) {
    SzMem *m = (SzMem *)ctx;
    if (n > m->cap - m->n) return 0;
    memcpy(m->p + m->n, p, n);
    m->n += n;
    return 1;
}

// ---------------------------------------------------------------- etat de l'archive ouverte
typedef struct { HANDLE h; const SzStreams *s; unsigned folder; } SzProd;
static int sz_produce(void *ctx, PullEmit emit, void *ectx) {
    SzProd *p = (SzProd *)ctx;
    return sz_decode_folder(p->h, p->s, p->folder, emit, ectx);
}

typedef struct {
    SzStreams          s;
    SzProd             prod;
    PullStream        *ps;
    int                cur;      // dossier du curseur (-1 = aucun)
    unsigned long long pos;      // position dans la sortie de ce dossier
} SzPriv;

// ---------------------------------------------------------------- en-tete principal
static int sz_files(SzBuf *b, const SzStreams *s, ZipArchive *za) {
    unsigned long long nf64 = sb_num(b);
    if (nf64 > 2000000) return 0;
    unsigned nf = (unsigned)nf64;
    unsigned char *empty = NULL, *emptyfile = NULL;
    unsigned nempty = 0;
    wchar_t *names = NULL;
    size_t names_len = 0;
    unsigned long long *mtime = (unsigned long long *)calloc(nf + 1, sizeof(unsigned long long));
    unsigned *attr = (unsigned *)calloc(nf + 1, sizeof(unsigned));
    unsigned char *has_attr = (unsigned char *)calloc(nf + 1, 1);
    if (!mtime || !attr || !has_attr) { free(mtime); free(attr); free(has_attr); return 0; }
    for (;;) {
        unsigned long long type = sb_num(b);
        if (type == K_END || b->bad) break;
        unsigned long long size = sb_num(b);
        size_t start = b->pos;
        if (size > b->n - b->pos) { b->bad = 1; break; }
        SzBuf sub = { b->p + start, (size_t)size, 0, 0 };
        if (type == K_EMPTYSTREAM) {
            free(empty);
            empty = sb_bits(&sub, nf, 0);
            nempty = 0;
            for (unsigned i = 0; empty && i < nf; i++) nempty += empty[i];
        } else if (type == K_EMPTYFILE && nempty) {
            free(emptyfile);
            emptyfile = sb_bits(&sub, nempty, 0);
        } else if (type == K_NAME) {
            if (sb_byte(&sub) == 0) { names = (wchar_t *)(sub.p + 1); names_len = (size - 1) / 2; }
        } else if (type == K_MTIME) {
            unsigned char *def = sb_bits(&sub, nf, 1);
            if (def && sb_byte(&sub) == 0) for (unsigned i = 0; i < nf; i++) if (def[i]) mtime[i] = sb_u64(&sub);
            free(def);
        } else if (type == K_ATTRIB) {
            unsigned char *def = sb_bits(&sub, nf, 1);
            if (def && sb_byte(&sub) == 0) for (unsigned i = 0; i < nf; i++) if (def[i]) { attr[i] = sb_u32(&sub); has_attr[i] = 1; }
            free(def);
        }
        b->pos = start + (size_t)size;
    }
    int ok = !b->bad;
    ZipEntry *ents = (ZipEntry *)calloc(nf + 1, sizeof(ZipEntry));
    if (!ents) ok = 0;
    // Un fichier NON vide prend le sous-flux suivant, dans l'ordre des dossiers.
    unsigned fold = 0, sub = 0, sub_in_fold = 0, ei = 0, n = 0;
    unsigned long long foff = 0;
    size_t np = 0;
    for (unsigned i = 0; ok && i < nf; i++) {
        ZipEntry *e = &ents[n];
        memset(e, 0, sizeof(*e));
        // Nom (UTF-16, termine par un zero).
        wchar_t wn[520];
        size_t k = 0;
        while (names && np < names_len && names[np] && k < 519) { wchar_t c = names[np++]; wn[k++] = c == L'\\' ? L'/' : c; }
        while (names && np < names_len && names[np]) np++;
        np++;
        wn[k] = 0;
        WideCharToMultiByte(CP_UTF8, 0, wn, -1, e->name, sizeof(e->name), NULL, NULL);
        e->mtime = mtime[i];
        e->folder = -1;
        int is_empty = empty && empty[i];
        if (is_empty) {
            int efile = emptyfile && emptyfile[ei];
            ei++;
            e->is_dir = (unsigned char)(!efile || (has_attr[i] && (attr[i] & FILE_ATTRIBUTE_DIRECTORY)));
        } else {
            while (fold < s->nfold && sub_in_fold >= s->fold[fold].nsub) { fold++; sub_in_fold = 0; foff = 0; }
            if (fold >= s->nfold || sub >= s->nsubs) { ok = 0; break; }
            int bcj, enc;
            e->folder = (int)fold;
            e->lho = foff;
            e->usize = e->csize = s->sub_size[sub];
            e->crc32 = s->sub_has_crc[sub] ? s->sub_crc[sub] : 0;
            e->method = sz_chain(&s->fold[fold], &bcj, &enc) < 0 ? 0xFFFF : 0;
            e->encrypted = (unsigned char)enc;
            foff += e->usize;
            sub++; sub_in_fold++;
        }
        size_t l = strlen(e->name);
        while (l && e->name[l - 1] == '/') { e->name[--l] = 0; e->is_dir = 1; }
        if (e->name[0]) n++;
    }
    free(empty); free(emptyfile); free(mtime); free(attr); free(has_attr);
    if (!ok) { free(ents); return 0; }
    za->entries = ents;
    za->count = (int)n;
    return 1;
}

int sz_open(const char *path, HANDLE h, ZipArchive *za) {
    (void)path;
    LARGE_INTEGER fsz;
    if (!GetFileSizeEx(h, &fsz) || fsz.QuadPart < 32) return 0;
    unsigned char sh[32];
    if (!zipf_read_at(h, 0, sh, 32)) return 0;
    static const unsigned char magic[6] = { '7', 'z', 0xBC, 0xAF, 0x27, 0x1C };
    if (memcmp(sh, magic, 6) != 0) return 0;
    SzBuf sb = { sh + 12, 20, 0, 0 };
    unsigned long long noff = sb_u64(&sb), nsize = sb_u64(&sb);
    unsigned ncrc = sb_u32(&sb);
    if (zip_crc32(sh + 12, 20) != (unsigned)(sh[8] | (sh[9] << 8) | (sh[10] << 16) | ((unsigned)sh[11] << 24))) return 0;
    if (nsize == 0) {   // archive vide
        za->kind = ARC_7Z;
        za->entries = (ZipEntry *)calloc(1, sizeof(ZipEntry));
        za->priv = calloc(1, sizeof(SzPriv));
        if (za->priv) ((SzPriv *)za->priv)->cur = -1;
        return za->entries && za->priv;
    }
    if (nsize > (64u << 20) || 32 + noff + nsize > (unsigned long long)fsz.QuadPart) return 0;
    unsigned char *hdr = (unsigned char *)malloc((size_t)nsize);
    if (!hdr || !zipf_read_at(h, 32 + noff, hdr, (unsigned)nsize) || zip_crc32(hdr, (size_t)nsize) != ncrc) { free(hdr); return 0; }
    size_t hlen = (size_t)nsize;
    // En-tete ENCODE : il est lui-meme dans un dossier compresse ; on le decompresse d'abord.
    for (int depth = 0; depth < 4 && hlen && hdr[0] == K_ENCODED; depth++) {
        SzBuf b = { hdr + 1, hlen - 1, 0, 0 };
        SzStreams hs;
        if (!sz_streams(&b, &hs) || hs.nfold < 1) { sz_streams_free(&hs); free(hdr); return 0; }
        unsigned long long us = sz_folder_size(&hs.fold[0]);
        SzMem m = { (unsigned char *)malloc(us ? (size_t)us : 1), 0, (size_t)us };
        int ok = m.p && us < (256u << 20) && sz_decode_folder(h, &hs, 0, szmem_flush, &m) && m.n == us &&
                 (!hs.fold[0].has_crc || zip_crc32(m.p, m.n) == hs.fold[0].crc);
        sz_streams_free(&hs);
        free(hdr);
        if (!ok) { free(m.p); return 0; }
        hdr = m.p; hlen = m.n;
    }
    SzBuf b = { hdr, hlen, 0, 0 };
    SzPriv *pv = (SzPriv *)calloc(1, sizeof(SzPriv));
    int ok = pv && sb_byte(&b) == K_HEADER;
    unsigned id = ok ? sb_byte(&b) : 0;
    if (ok && id == K_ARCPROPS) {
        for (;;) { unsigned t = sb_byte(&b); if (t == K_END || b.bad) break; sb_skip(&b, sb_num(&b)); }
        id = sb_byte(&b);
    }
    if (ok && id == K_ADDSTREAMS) {
        SzStreams tmp;
        ok = sz_streams(&b, &tmp);
        sz_streams_free(&tmp);
        id = sb_byte(&b);
    }
    if (ok && id == K_MAINSTREAMS) { ok = sz_streams(&b, &pv->s); id = sb_byte(&b); }
    if (ok && id == K_FILES) ok = sz_files(&b, &pv->s, za);
    else if (ok) { za->entries = (ZipEntry *)calloc(1, sizeof(ZipEntry)); za->count = 0; ok = za->entries != NULL; }
    free(hdr);
    if (!ok) { if (pv) sz_streams_free(&pv->s); free(pv); free(za->entries); za->entries = NULL; return 0; }
    pv->cur = -1;
    pv->prod.h = h;
    pv->prod.s = &pv->s;
    za->priv = pv;
    za->kind = ARC_7Z;
    return 1;
}

int sz_extract(ZipArchive *za, int i, ZipFlush fl, void *fctx) {
    SzPriv *pv = (SzPriv *)za->priv;
    ZipEntry *e = &za->entries[i];
    if (!pv) return ZIPX_ERR_CORRUPT;
    if (e->folder < 0 || e->usize == 0) return ZIPX_OK;
    if (e->encrypted || e->method == 0xFFFF) return ZIPX_ERR_UNSUPPORTED;
    // Curseur : meme dossier, plus loin -> on continue ; sinon on repart du debut du dossier.
    if (!pv->ps || pv->cur != e->folder || pv->pos > e->lho) {
        if (pv->ps) pull_close(pv->ps);
        pv->prod.folder = (unsigned)e->folder;
        pv->ps = pull_open(sz_produce, &pv->prod);
        pv->cur = e->folder;
        pv->pos = 0;
        if (!pv->ps) return ZIPX_ERR_MEM;
    }
    if (!pull_skip(pv->ps, e->lho - pv->pos)) { pull_close(pv->ps); pv->ps = NULL; return ZIPX_ERR_CORRUPT; }
    pv->pos = e->lho;
    unsigned char *buf = (unsigned char *)malloc(1u << 18);
    if (!buf) return ZIPX_ERR_MEM;
    unsigned long long left = e->usize;
    int r = ZIPX_OK;
    while (left && r == ZIPX_OK) {
        long long got = pull_read(pv->ps, buf, left < (1u << 18) ? (size_t)left : (1u << 18));
        if (got <= 0) { r = ZIPX_ERR_CORRUPT; pull_close(pv->ps); pv->ps = NULL; break; }
        if (!fl(fctx, buf, (size_t)got)) r = ZIPX_ERR_SINK;
        left -= (unsigned long long)got;
        pv->pos += (unsigned long long)got;
    }
    free(buf);
    return r;
}

void sz_close(ZipArchive *za) {
    SzPriv *pv = (SzPriv *)za->priv;
    if (!pv) return;
    if (pv->ps) pull_close(pv->ps);
    sz_streams_free(&pv->s);
    free(pv);
    za->priv = NULL;
}
