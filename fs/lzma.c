// fs/lzma.c -- decompression LZMA / LZMA2 / .xz, ecrite maison. Cf. lzma.h.
//
// LZMA = un codeur d'INTERVALLE (range coder) binaire adaptatif sur un modele a etats : chaque
// symbole est soit un litteral (octet code bit a bit, contexte = octet precedent), soit une
// recopie (longueur, distance) dans la fenetre deja produite, avec quatre distances recentes
// ("reps") reutilisables a peu de frais. Les probabilites sont sur 11 bits et s'adaptent a chaque
// bit (decalage de 5). LZMA2 decoupe le flux en morceaux qui peuvent remettre a zero l'etat, le
// dictionnaire ou les proprietes ; .xz l'emballe avec des en-tetes, des filtres et des controles.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include "lzma.h"
#include "zipfmt.h"   // zip_crc32_update

// ============================== Entree ==============================

typedef struct {
    LzRefill             rf;
    void                *rctx;
    const unsigned char *buf;
    size_t               len, pos;
    unsigned long long   used;     // octets consommes depuis le debut
    unsigned long long   limit;    // octets encore permis (morceau LZMA2), LZ_SIZE_UNKNOWN = sans borne
    int                  eof;      // l'entree s'est tarie (ou la borne est atteinte) : flux tronque
} LzIn;

static int in_byte(LzIn *in) {
    if (in->limit != LZ_SIZE_UNKNOWN) {
        if (!in->limit) { in->eof = 1; return -1; }
    }
    if (in->pos >= in->len) {
        if (!in->rf || !in->rf(in->rctx, &in->buf, &in->len) || !in->len) { in->len = in->pos = 0; in->eof = 1; return -1; }
        in->pos = 0;
    }
    if (in->limit != LZ_SIZE_UNKNOWN) in->limit--;
    in->used++;
    return in->buf[in->pos++];
}

// ============================== Sortie : la fenetre ==============================

typedef struct {
    unsigned char     *buf;
    size_t             size;       // taille de la fenetre (>= 4096)
    size_t             pos;        // prochaine ecriture
    int                full;       // la fenetre a deja fait le tour
    size_t             fpos, pend; // premier octet pas encore rendu, et combien
    size_t             fmax;       // on rend la main des que `pend` atteint ceci
    unsigned long long upos;       // octets produits depuis la derniere remise a zero du dictionnaire
    LzFlush            fl;
    void              *fctx;
    int                stopped;    // le puits a refuse : on arrete
} LzOut;

static int out_init(LzOut *o, unsigned long long dict, unsigned long long hint, LzFlush fl, void *fctx) {
    memset(o, 0, sizeof(*o));
    unsigned long long sz = dict;
    if (hint != LZ_SIZE_UNKNOWN && hint < sz) sz = hint;   // une fenetre plus grande que la sortie ne sert a rien
    if (sz < 4096) sz = 4096;
    if (sz > ((unsigned long long)1 << 31)) return 0;     // au-dela de 2 Gio : on n'essaie pas
    o->size = (size_t)sz;
    o->buf = (unsigned char *)malloc(o->size);
    if (!o->buf) return 0;
    // Une recopie fait au plus 273 octets : il reste toujours de quoi ne pas ecraser ce qui
    // n'a pas encore ete rendu.
    o->fmax = o->size >= ((size_t)1 << 21) ? ((size_t)1 << 20) : o->size / 2;
    o->fl = fl; o->fctx = fctx;
    return 1;
}

static int out_drain(LzOut *o) {
    while (o->pend) {
        size_t k = o->pend;
        if (k > o->size - o->fpos) k = o->size - o->fpos;
        if (!o->fl(o->fctx, o->buf + o->fpos, k)) { o->stopped = 1; return 0; }
        o->fpos = (o->fpos + k) % o->size;
        o->pend -= k;
    }
    return 1;
}

static void out_dict_reset(LzOut *o) {
    // Ce qui n'est pas rendu le sera d'abord (la remise a zero ne perd rien de produit).
    out_drain(o);
    o->pos = 0; o->full = 0; o->fpos = 0; o->upos = 0;
}

#define OUT_PUT(o, b) do { (o)->buf[(o)->pos] = (unsigned char)(b); if (++(o)->pos == (o)->size) { (o)->pos = 0; (o)->full = 1; } (o)->pend++; (o)->upos++; } while (0)

static unsigned char out_get(const LzOut *o, unsigned dist) {   // octet a la distance dist + 1
    size_t d = (size_t)dist + 1;
    return o->buf[o->pos >= d ? o->pos - d : o->pos + o->size - d];
}

// ============================== Decodeur LZMA ==============================

#define LZ_BITS   11
#define LZ_TOTAL  (1u << LZ_BITS)
#define LZ_MOVE   5
#define LZ_TOP    (1u << 24)

typedef struct { unsigned short choice, choice2, low[16][8], mid[16][8], high[256]; } LenDec;

typedef struct {
    unsigned        lc, lp, pb;
    unsigned        state, rep0, rep1, rep2, rep3;
    unsigned short *lit;
    size_t          nlit;
    unsigned short  is_match[12 << 4], is_rep[12], is_rep_g0[12], is_rep_g1[12], is_rep_g2[12], is_rep0_long[12 << 4];
    unsigned short  pos_slot[4][64], pos_spec[1 + 114], align_[16];
    LenDec          len, replen;
    unsigned        range, code;
    LzIn           *in;
} Lz;

static void probs_init(unsigned short *p, size_t n) { for (size_t i = 0; i < n; i++) p[i] = LZ_TOTAL / 2; }

static void lz_state_reset(Lz *d) {
    probs_init(d->lit, d->nlit);
    probs_init(d->is_match, sizeof(d->is_match) / 2);
    probs_init(d->is_rep, 12); probs_init(d->is_rep_g0, 12); probs_init(d->is_rep_g1, 12); probs_init(d->is_rep_g2, 12);
    probs_init(d->is_rep0_long, sizeof(d->is_rep0_long) / 2);
    probs_init(&d->pos_slot[0][0], sizeof(d->pos_slot) / 2);
    probs_init(d->pos_spec, sizeof(d->pos_spec) / 2);
    probs_init(d->align_, 16);
    probs_init((unsigned short *)&d->len, sizeof(LenDec) / 2);
    probs_init((unsigned short *)&d->replen, sizeof(LenDec) / 2);
    d->state = 0; d->rep0 = d->rep1 = d->rep2 = d->rep3 = 0;
}

// Proprietes lc/lp/pb. Reserve la table des litteraux (0x300 probabilites par contexte).
static int lz_props(Lz *d, unsigned lc, unsigned lp, unsigned pb) {
    if (lc > 8 || lp > 4 || pb > 4) return 0;
    size_t n = (size_t)0x300 << (lc + lp);
    if (n != d->nlit) {
        free(d->lit);
        d->lit = (unsigned short *)malloc(n * sizeof(unsigned short));
        if (!d->lit) { d->nlit = 0; return 0; }
        d->nlit = n;
    }
    d->lc = lc; d->lp = lp; d->pb = pb;
    return 1;
}

static int rc_init(Lz *d) {
    int b = in_byte(d->in);
    d->range = 0xFFFFFFFFu; d->code = 0;
    for (int i = 0; i < 4; i++) d->code = (d->code << 8) | (unsigned)(in_byte(d->in) & 0xFF);
    return b == 0 && d->code != d->range && !d->in->eof;
}

#define RC_NORM(d) do { if ((d)->range < LZ_TOP) { (d)->range <<= 8; (d)->code = ((d)->code << 8) | (unsigned)(in_byte((d)->in) & 0xFF); } } while (0)

static unsigned rc_bit(Lz *d, unsigned short *p) {
    unsigned v = *p, bound = (d->range >> LZ_BITS) * v, bit;
    if (d->code < bound) { v += (LZ_TOTAL - v) >> LZ_MOVE; d->range = bound; bit = 0; }
    else                 { v -= v >> LZ_MOVE; d->code -= bound; d->range -= bound; bit = 1; }
    *p = (unsigned short)v;
    RC_NORM(d);
    return bit;
}

static unsigned rc_direct(Lz *d, unsigned nbits) {
    unsigned res = 0;
    do {
        d->range >>= 1;
        d->code -= d->range;
        unsigned t = 0u - (d->code >> 31);
        d->code += d->range & t;
        RC_NORM(d);
        res = (res << 1) + (t + 1);
    } while (--nbits);
    return res;
}

static unsigned rc_tree(Lz *d, unsigned short *p, unsigned nbits) {
    unsigned m = 1;
    for (unsigned i = 0; i < nbits; i++) m = (m << 1) + rc_bit(d, &p[m]);
    return m - (1u << nbits);
}

static unsigned rc_rtree(Lz *d, unsigned short *p, unsigned nbits) {
    unsigned m = 1, sym = 0;
    for (unsigned i = 0; i < nbits; i++) {
        unsigned b = rc_bit(d, &p[m]);
        m = (m << 1) + b;
        sym |= b << i;
    }
    return sym;
}

static unsigned len_decode(Lz *d, LenDec *l, unsigned ps) {
    if (!rc_bit(d, &l->choice))  return rc_tree(d, l->low[ps], 3);
    if (!rc_bit(d, &l->choice2)) return 8 + rc_tree(d, l->mid[ps], 3);
    return 16 + rc_tree(d, l->high, 8);
}

static unsigned dist_decode(Lz *d, unsigned len) {
    unsigned ls = len < 3 ? len : 3;
    unsigned slot = rc_tree(d, d->pos_slot[ls], 6);
    if (slot < 4) return slot;
    unsigned nd = (slot >> 1) - 1, dist = (2u | (slot & 1u)) << nd;
    if (slot < 14) dist += rc_rtree(d, d->pos_spec + dist - slot, nd);
    else {
        dist += rc_direct(d, nd - 4) << 4;
        dist += rc_rtree(d, d->align_, 4);
    }
    return dist;
}

// Decode jusqu'a avoir produit `want` octets (LZ_SIZE_UNKNOWN : jusqu'au marqueur de fin).
// *marker = 1 si le marqueur de fin a ete lu.
static int lz_run(Lz *d, LzOut *o, unsigned long long want, int *marker) {
    *marker = 0;
    unsigned long long left = want;
    unsigned pbmask = (1u << d->pb) - 1, lpmask = (1u << d->lp) - 1;
    while (want == LZ_SIZE_UNKNOWN || left > 0) {
        if (d->in->eof) return LZ_ERR_DATA;
        unsigned ps = (unsigned)o->upos & pbmask;
        unsigned st = d->state;
        if (!rc_bit(d, &d->is_match[(st << 4) + ps])) {
            // Litteral : contexte = position et octet precedent.
            unsigned prev = (o->upos || o->full) ? out_get(o, 0) : 0;
            unsigned short *p = d->lit + (size_t)0x300 * ((((unsigned)o->upos & lpmask) << d->lc) + (prev >> (8 - d->lc)));
            unsigned sym = 1;
            if (st >= 7) {   // apres une recopie : l'octet qui suivait la recopie guide le decodage
                unsigned mb = out_get(o, d->rep0);
                do {
                    unsigned mbit = (mb >> 7) & 1;
                    mb <<= 1;
                    unsigned bit = rc_bit(d, &p[((1 + mbit) << 8) + sym]);
                    sym = (sym << 1) | bit;
                    if (mbit != bit) break;
                } while (sym < 0x100);
            }
            while (sym < 0x100) sym = (sym << 1) | rc_bit(d, &p[sym]);
            OUT_PUT(o, sym - 0x100);
            d->state = st < 4 ? 0 : st < 10 ? st - 3 : st - 6;
            if (left != LZ_SIZE_UNKNOWN) left--;
        } else {
            unsigned len;
            if (rc_bit(d, &d->is_rep[st])) {
                if (!o->upos && !o->full) return LZ_ERR_DATA;
                if (!rc_bit(d, &d->is_rep_g0[st])) {
                    if (!rc_bit(d, &d->is_rep0_long[(st << 4) + ps])) {   // un seul octet, a la distance rep0
                        if (d->rep0 >= (o->full ? o->size : o->pos)) return LZ_ERR_DATA;
                        d->state = st < 7 ? 9 : 11;
                        OUT_PUT(o, out_get(o, d->rep0));
                        if (left != LZ_SIZE_UNKNOWN) left--;
                        goto next;
                    }
                } else {
                    unsigned dist;
                    if (!rc_bit(d, &d->is_rep_g1[st])) dist = d->rep1;
                    else {
                        if (!rc_bit(d, &d->is_rep_g2[st])) dist = d->rep2;
                        else { dist = d->rep3; d->rep3 = d->rep2; }
                        d->rep2 = d->rep1;
                    }
                    d->rep1 = d->rep0;
                    d->rep0 = dist;
                }
                len = len_decode(d, &d->replen, ps);
                d->state = st < 7 ? 8 : 11;
            } else {
                d->rep3 = d->rep2; d->rep2 = d->rep1; d->rep1 = d->rep0;
                len = len_decode(d, &d->len, ps);
                d->state = st < 7 ? 7 : 10;
                d->rep0 = dist_decode(d, len);
                if (d->rep0 == 0xFFFFFFFFu) { *marker = 1; return d->code == 0 ? LZ_OK : LZ_ERR_DATA; }   // marqueur de fin
            }
            // Une distance designe toujours un octet DEJA dans la fenetre (rep reutilisee comprise).
            if (d->rep0 >= (o->full ? o->size : o->pos)) return LZ_ERR_DATA;
            len += 2;
            if (left != LZ_SIZE_UNKNOWN && left < len) return LZ_ERR_DATA;   // la recopie deborde la taille annoncee
            for (unsigned k = 0; k < len; k++) OUT_PUT(o, out_get(o, d->rep0));
            if (left != LZ_SIZE_UNKNOWN) left -= len;
        }
    next:
        if (o->pend >= o->fmax && !out_drain(o)) return LZ_ERR_STOP;
    }
    return LZ_OK;
}

int lzma_decode(const unsigned char props[5], unsigned long long unpack,
                LzRefill rf, void *rctx, LzFlush fl, void *fctx) {
    unsigned p0 = props[0];
    if (p0 >= 9 * 5 * 5) return LZ_ERR_DATA;
    unsigned dict = (unsigned)props[1] | ((unsigned)props[2] << 8) | ((unsigned)props[3] << 16) | ((unsigned)props[4] << 24);
    LzIn in;
    memset(&in, 0, sizeof(in));
    in.rf = rf; in.rctx = rctx; in.limit = LZ_SIZE_UNKNOWN;
    Lz *d = (Lz *)calloc(1, sizeof(Lz));
    LzOut o;
    if (!d) return LZ_ERR_MEM;
    if (!out_init(&o, dict, unpack, fl, fctx) || !lz_props(d, p0 % 9, (p0 / 9) % 5, p0 / 45)) {
        free(o.buf); free(d->lit); free(d); return LZ_ERR_MEM;
    }
    d->in = &in;
    lz_state_reset(d);
    int r = rc_init(d) ? LZ_OK : LZ_ERR_DATA, marker = 0;
    if (r == LZ_OK) r = lz_run(d, &o, unpack, &marker);
    if (r == LZ_OK && !out_drain(&o)) r = LZ_ERR_STOP;
    if (o.stopped) r = LZ_ERR_STOP;
    free(o.buf); free(d->lit); free(d);
    return r;
}

// ============================== LZMA2 ==============================

static int lzma2_run(unsigned char prop, unsigned long long hint, LzIn *in, LzFlush fl, void *fctx) {
    if (prop > 40) return LZ_ERR_DATA;
    unsigned long long dict = prop == 40 ? 0xFFFFFFFFull : (unsigned long long)(2u | (prop & 1u)) << (prop / 2 + 11);
    Lz *d = (Lz *)calloc(1, sizeof(Lz));
    LzOut o;
    if (!d) return LZ_ERR_MEM;
    if (!out_init(&o, dict, hint, fl, fctx)) { free(d); return LZ_ERR_MEM; }
    d->in = in;
    int r = LZ_OK, need_dict = 1, need_props = 1;
    for (;;) {
        int c = in_byte(in);
        if (c < 0) { r = LZ_ERR_DATA; break; }
        if (c == 0) break;                                      // fin du flux LZMA2
        if (c == 1 || c == 2) {                                 // morceau NON compresse
            if (c == 1) { out_dict_reset(&o); need_dict = 0; }
            else if (need_dict) { r = LZ_ERR_DATA; break; }
            int a = in_byte(in), b = in_byte(in);
            if (a < 0 || b < 0) { r = LZ_ERR_DATA; break; }
            unsigned n = (((unsigned)a << 8) | (unsigned)b) + 1;
            for (unsigned k = 0; k < n; k++) {
                int x = in_byte(in);
                if (x < 0) { r = LZ_ERR_DATA; break; }
                OUT_PUT(&o, x);
                if (o.pend >= o.fmax && !out_drain(&o)) { r = LZ_ERR_STOP; break; }
            }
            if (r) break;
            continue;
        }
        if (c < 0x80) { r = LZ_ERR_DATA; break; }
        int b1 = in_byte(in), b2 = in_byte(in), b3 = in_byte(in), b4 = in_byte(in);
        if (b4 < 0) { r = LZ_ERR_DATA; break; }
        unsigned long long usz = ((unsigned long long)(c & 0x1F) << 16) + ((unsigned)b1 << 8) + (unsigned)b2 + 1;
        unsigned long long psz = ((unsigned)b3 << 8) + (unsigned)b4 + 1;
        unsigned reset = ((unsigned)c >> 5) & 3;
        if (reset == 3) { out_dict_reset(&o); need_dict = 0; }
        else if (need_dict) { r = LZ_ERR_DATA; break; }
        if (reset >= 2) {
            int pr = in_byte(in);
            if (pr < 0 || pr >= 9 * 5 * 5) { r = LZ_ERR_DATA; break; }
            unsigned lc = (unsigned)pr % 9, lp = ((unsigned)pr / 9) % 5, pb = (unsigned)pr / 45;
            if (lc + lp > 4 || !lz_props(d, lc, lp, pb)) { r = LZ_ERR_DATA; break; }
            need_props = 0;
        } else if (need_props) { r = LZ_ERR_DATA; break; }
        if (reset >= 1) lz_state_reset(d);
        // Le morceau : un flux LZMA borne a `psz` octets, sans marqueur de fin.
        in->limit = psz;
        int marker = 0;
        r = rc_init(d) ? lz_run(d, &o, usz, &marker) : LZ_ERR_DATA;
        if (r == LZ_OK && (marker || d->code != 0)) r = LZ_ERR_DATA;
        while (r == LZ_OK && in->limit) if (in_byte(in) < 0) r = LZ_ERR_DATA;
        in->limit = LZ_SIZE_UNKNOWN;
        in->eof = 0;
        if (r) break;
    }
    if (r == LZ_OK && !out_drain(&o)) r = LZ_ERR_STOP;
    if (o.stopped) r = LZ_ERR_STOP;
    free(o.buf); free(d->lit); free(d);
    return r;
}

int lzma2_decode(unsigned char prop, unsigned long long size_hint, LzRefill rf, void *rctx, LzFlush fl, void *fctx) {
    LzIn in;
    memset(&in, 0, sizeof(in));
    in.rf = rf; in.rctx = rctx; in.limit = LZ_SIZE_UNKNOWN;
    return lzma2_run(prop, size_hint, &in, fl, fctx);
}

// ============================== Filtres ==============================
// BCJ x86 (en decodage) : les appels et sauts relatifs E8/E9 ont ete rendus absolus a la
// compression ; on refait le calcul a l'envers. L'algorithme suit celui du kit LZMA (Bra86).

#define T86(b) ((b) == 0 || (b) == 0xFF)

static size_t x86_decode(unsigned char *data, size_t size, unsigned ip, unsigned *state) {
    static const unsigned char allowed[8] = { 1, 1, 1, 0, 1, 0, 0, 0 };
    static const unsigned char bitnum[8] = { 0, 1, 2, 2, 3, 3, 3, 3 };
    size_t pos = 0, prev = (size_t)0 - 1;
    unsigned mask = *state & 7;
    if (size < 5) return 0;
    ip += 5;
    for (;;) {
        unsigned char *p = data + pos, *limit = data + size - 4;
        for (; p < limit; p++) if ((*p & 0xFE) == 0xE8) break;
        pos = (size_t)(p - data);
        if (p >= limit) break;
        prev = pos - prev;
        if (prev > 3) mask = 0;
        else {
            mask = (mask << ((int)prev - 1)) & 7;
            if (mask != 0) {
                unsigned char b = p[4 - bitnum[mask]];
                if (!allowed[mask] || T86(b)) {
                    prev = pos;
                    mask = ((mask << 1) & 7) | 1;
                    pos++;
                    continue;
                }
            }
        }
        prev = pos;
        if (T86(p[4])) {
            unsigned src = ((unsigned)p[4] << 24) | ((unsigned)p[3] << 16) | ((unsigned)p[2] << 8) | (unsigned)p[1];
            unsigned dest;
            for (;;) {
                dest = src - (ip + (unsigned)pos);
                if (mask == 0) break;
                int idx = bitnum[mask] * 8;
                unsigned char b = (unsigned char)(dest >> (24 - idx));
                if (!T86(b)) break;
                src = dest ^ ((1u << (32 - idx)) - 1);
            }
            p[4] = (unsigned char)(~(((dest >> 24) & 1) - 1));
            p[3] = (unsigned char)(dest >> 16);
            p[2] = (unsigned char)(dest >> 8);
            p[1] = (unsigned char)dest;
            pos += 5;
        } else {
            mask = ((mask << 1) & 7) | 1;
            pos++;
        }
    }
    prev = pos - prev;
    *state = prev > 3 ? 0 : ((mask << ((int)prev - 1)) & 7);
    return pos;
}

#define BCJ_WORK 65536

void lz_bcj_init(LzBcj *b, unsigned start, LzFlush fl, void *fctx) {
    memset(b, 0, sizeof(*b));
    b->ip = start; b->fl = fl; b->fctx = fctx;
}

int lz_bcj_flush(void *ctx, const unsigned char *p, size_t n) {
    LzBcj *b = (LzBcj *)ctx;
    static __declspec(thread) unsigned char work[BCJ_WORK + 16];
    while (n) {
        size_t k = n > BCJ_WORK ? BCJ_WORK : n;
        memcpy(work, b->hold, b->nhold);
        memcpy(work + b->nhold, p, k);
        size_t tot = b->nhold + k;
        p += k; n -= k;
        size_t done = x86_decode(work, tot, b->ip, &b->state);
        // Rien de traitable (moins de 5 octets en main) : on garde tout pour la suite.
        if (done == 0 && tot < 5) { memcpy(b->hold, work, tot); b->nhold = (unsigned)tot; continue; }
        if (done > tot) done = tot;
        if (done && !b->fl(b->fctx, work, done)) return 0;
        b->ip += (unsigned)done;
        b->nhold = (unsigned)(tot - done);
        if (b->nhold > sizeof(b->hold)) {   // ne devrait pas arriver (le filtre laisse au plus 4 octets)
            if (!b->fl(b->fctx, work + done, b->nhold - 4)) return 0;
            b->ip += b->nhold - 4;
            done += b->nhold - 4;
            b->nhold = 4;
        }
        memcpy(b->hold, work + done, b->nhold);
    }
    return 1;
}

int lz_bcj_end(LzBcj *b) {
    if (!b->nhold) return 1;
    unsigned char t[8];
    memcpy(t, b->hold, b->nhold);
    unsigned n = b->nhold;
    b->nhold = 0;
    return b->fl(b->fctx, t, n);   // la queue (moins de 5 octets) n'est jamais convertie
}

// Delta (.xz) : chaque octet est la somme de lui-meme et de celui `dist` positions avant.
typedef struct { unsigned dist; unsigned char hist[256]; unsigned pos; LzFlush fl; void *fctx; } LzDelta;

static int delta_flush(void *ctx, const unsigned char *p, size_t n) {
    LzDelta *d = (LzDelta *)ctx;
    unsigned char t[4096];
    while (n) {
        size_t k = n > sizeof(t) ? sizeof(t) : n;
        for (size_t i = 0; i < k; i++) {
            unsigned char v = (unsigned char)(p[i] + d->hist[(d->pos - d->dist) & 255]);
            d->hist[d->pos & 255] = v;
            d->pos++;
            t[i] = v;
        }
        if (!d->fl(d->fctx, t, k)) return 0;
        p += k; n -= k;
    }
    return 1;
}

// ============================== CRC-64 (controle .xz) ==============================

static unsigned long long s_crc64[256];
static INIT_ONCE s_crc64_once = INIT_ONCE_STATIC_INIT;
static BOOL CALLBACK crc64_init(PINIT_ONCE io, void *p, void **c) {
    (void)io; (void)p; (void)c;
    for (unsigned i = 0; i < 256; i++) {
        unsigned long long v = i;
        for (int k = 0; k < 8; k++) v = (v & 1) ? (v >> 1) ^ 0xC96C5795D7870F42ull : v >> 1;
        s_crc64[i] = v;
    }
    return TRUE;
}

unsigned long long lz_crc64(unsigned long long crc, const void *p, size_t n) {
    InitOnceExecuteOnce(&s_crc64_once, crc64_init, NULL, NULL);
    const unsigned char *q = (const unsigned char *)p;
    crc = ~crc;
    for (size_t i = 0; i < n; i++) crc = s_crc64[(crc ^ q[i]) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

// ============================== Conteneur .xz ==============================

typedef struct {
    int                type;     // 0 aucun, 1 CRC32, 4 CRC64, 10 SHA-256
    unsigned           crc32;
    unsigned long long crc64;
    unsigned long long n;        // octets du bloc (apres filtres)
    LzFlush            fl;
    void              *fctx;
} XzCheck;

static int check_flush(void *ctx, const unsigned char *p, size_t n) {
    XzCheck *c = (XzCheck *)ctx;
    if (c->type == 1) c->crc32 = zip_crc32_update(c->crc32, p, n);
    else if (c->type == 4) c->crc64 = lz_crc64(c->crc64, p, n);
    c->n += n;
    return c->fl(c->fctx, p, n);
}

// Entier xz (7 bits par octet, poids faible d'abord). 1 = lu.
static int xz_varint(LzIn *in, unsigned long long *out, unsigned char *raw, size_t *nraw, size_t cap) {
    unsigned long long v = 0;
    for (int i = 0; i < 9; i++) {
        int b = in_byte(in);
        if (b < 0) return 0;
        if (raw && *nraw < cap) raw[(*nraw)++] = (unsigned char)b;
        v |= (unsigned long long)(b & 0x7F) << (7 * i);
        if (!(b & 0x80)) { *out = v; return 1; }
    }
    return 0;
}

static int read_n(LzIn *in, unsigned char *p, size_t n) {
    for (size_t i = 0; i < n; i++) { int b = in_byte(in); if (b < 0) return 0; p[i] = (unsigned char)b; }
    return 1;
}

static unsigned rd32le(const unsigned char *p) { return (unsigned)p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24); }

static int xz_stream(LzIn *in, LzFlush fl, void *fctx, int first) {
    unsigned char h[12];
    static const unsigned char magic[6] = { 0xFD, '7', 'z', 'X', 'Z', 0 };
    if (first) { if (!read_n(in, h, 12)) return LZ_ERR_DATA; }
    else {
        // Entre deux flux : du bourrage (zeros par 4). Fin de fichier = fin propre.
        int b;
        do { b = in_byte(in); } while (b == 0);
        if (b < 0) return 1;   // 1 = plus rien (pas une erreur)
        h[0] = (unsigned char)b;
        if (!read_n(in, h + 1, 11)) return LZ_ERR_DATA;
    }
    if (memcmp(h, magic, 6) != 0 || h[6] != 0 || zip_crc32_update(0, h + 6, 2) != rd32le(h + 8)) return LZ_ERR_DATA;
    int ctype = h[7] & 0x0F;
    static const int csize[16] = { 0, 4, 4, 4, 8, 8, 8, 16, 16, 16, 32, 32, 32, 64, 64, 64 };
    for (;;) {
        unsigned long long bstart = in->used;
        int b0 = in_byte(in);
        if (b0 < 0) return LZ_ERR_DATA;
        if (b0 == 0) break;                                    // l'index commence : fin des blocs
        // En-tete de bloc : (b0 + 1) * 4 octets, CRC32 compris.
        size_t hs = ((size_t)b0 + 1) * 4;
        unsigned char bh[1024];
        bh[0] = (unsigned char)b0;
        if (!read_n(in, bh + 1, hs - 1)) return LZ_ERR_DATA;
        if (zip_crc32_update(0, bh, hs - 4) != rd32le(bh + hs - 4)) return LZ_ERR_DATA;
        // On relit l'en-tete depuis le tampon.
        LzIn hin;
        memset(&hin, 0, sizeof(hin));
        hin.buf = bh + 1; hin.len = hs - 5; hin.limit = LZ_SIZE_UNKNOWN;
        int flags = in_byte(&hin);
        unsigned nf = ((unsigned)flags & 3) + 1;
        unsigned long long tmp, usize_hint = LZ_SIZE_UNKNOWN;
        if (flags & 0x40) { if (!xz_varint(&hin, &tmp, NULL, NULL, 0)) return LZ_ERR_DATA; }
        if (flags & 0x80) { if (!xz_varint(&hin, &usize_hint, NULL, NULL, 0)) return LZ_ERR_DATA; }
        unsigned long long fid[4];
        unsigned char fprop[4][8];
        unsigned fplen[4];
        for (unsigned i = 0; i < nf; i++) {
            unsigned long long ps;
            if (!xz_varint(&hin, &fid[i], NULL, NULL, 0) || !xz_varint(&hin, &ps, NULL, NULL, 0) || ps > 8) return LZ_ERR_DATA;
            fplen[i] = (unsigned)ps;
            if (!read_n(&hin, fprop[i], (size_t)ps)) return LZ_ERR_DATA;
        }
        if (fid[nf - 1] != 0x21 || fplen[nf - 1] != 1) return LZ_ERR_UNSUPPORTED;   // le dernier doit etre LZMA2
        // Chaine de sortie : LZMA2 -> filtres (du dernier au premier) -> controle -> appelant.
        XzCheck ck = { ctype, 0, 0, 0, fl, fctx };
        LzFlush cur = check_flush;
        void *cctx = &ck;
        LzBcj bcj[3];
        LzDelta dl[3];
        int nbcj = 0;
        for (int i = 0; i < (int)nf - 1; i++) {
            if (fid[i] == 0x04) {
                unsigned start = fplen[i] == 4 ? rd32le(fprop[i]) : 0;
                lz_bcj_init(&bcj[i], start, cur, cctx);
                cur = lz_bcj_flush; cctx = &bcj[i];
                nbcj = i + 1;
            } else if (fid[i] == 0x03 && fplen[i] == 1) {
                memset(&dl[i], 0, sizeof(dl[i]));
                dl[i].dist = (unsigned)fprop[i][0] + 1; dl[i].fl = cur; dl[i].fctx = cctx;
                cur = delta_flush; cctx = &dl[i];
            } else return LZ_ERR_UNSUPPORTED;
        }
        int r = lzma2_run(fprop[nf - 1][0], usize_hint, in, cur, cctx);
        if (r != LZ_OK) return r;
        // Les queues des filtres BCJ, du plus proche de LZMA2 au plus proche de l'appelant.
        for (int i = (int)nf - 2; i >= 0; i--)
            if (fid[i] == 0x04 && !lz_bcj_end(&bcj[i])) return LZ_ERR_STOP;
        (void)nbcj;
        // Bourrage du bloc jusqu'a un multiple de 4, puis le controle.
        while ((in->used - bstart) & 3) { int z = in_byte(in); if (z != 0) return LZ_ERR_DATA; }
        unsigned char cv[64];
        if (!read_n(in, cv, (size_t)csize[ctype])) return LZ_ERR_DATA;
        if (ctype == 1 && rd32le(cv) != ck.crc32) return LZ_ERR_CHECK;
        if (ctype == 4 && ((unsigned long long)rd32le(cv) | ((unsigned long long)rd32le(cv + 4) << 32)) != ck.crc64) return LZ_ERR_CHECK;
    }
    // Index : nombre d'enregistrements, puis (taille, taille decompressee) par bloc, bourrage, CRC32.
    unsigned long long istart = in->used - 1, nrec;
    if (!xz_varint(in, &nrec, NULL, NULL, 0)) return LZ_ERR_DATA;
    for (unsigned long long i = 0; i < nrec; i++) {
        unsigned long long a, b;
        if (!xz_varint(in, &a, NULL, NULL, 0) || !xz_varint(in, &b, NULL, NULL, 0)) return LZ_ERR_DATA;
    }
    while ((in->used - istart) & 3) if (in_byte(in) < 0) return LZ_ERR_DATA;
    unsigned char tail[4 + 12];
    if (!read_n(in, tail, 16)) return LZ_ERR_DATA;   // CRC de l'index, puis pied de flux
    if (tail[14] != 'Y' || tail[15] != 'Z') return LZ_ERR_DATA;
    return LZ_OK;
}

int xz_decode(LzRefill rf, void *rctx, LzFlush fl, void *fctx) {
    LzIn in;
    memset(&in, 0, sizeof(in));
    in.rf = rf; in.rctx = rctx; in.limit = LZ_SIZE_UNKNOWN;
    int r = xz_stream(&in, fl, fctx, 1);
    while (r == LZ_OK) {
        r = xz_stream(&in, fl, fctx, 0);   // flux concatenes
        if (r == 1) return LZ_OK;
    }
    return r;
}
