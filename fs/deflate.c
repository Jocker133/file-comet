// fs/deflate.c -- compresseur DEFLATE (RFC 1951). Cf. deflate.h.
//
// Structure classique, decrite par la RFC et par la documentation des compresseurs de reference :
//   - une fenetre de 2 x 32 Kio ; quand la lecture atteint le haut, la moitie basse est jetee et
//     tout glisse de 32 Kio (positions, tetes et chaines de hachage comprises) ;
//   - chaque position est hachee sur 3 octets ; la tete de la chaine donne les positions
//     precedentes ou commencait le meme triplet, parcourues jusqu'a une limite (le niveau) ;
//   - evaluation PARESSEUSE : avant d'emettre une correspondance, on regarde si celle qui
//     commence a l'octet suivant est plus longue ; si oui, on emet un litteral et on la garde ;
//   - les symboles d'un bloc (au plus SYM_MAX) sont codes a la fin du bloc, avec le moins cher
//     de : Huffman dynamique, Huffman fixe, stockage brut.
#include "deflate.h"
#include <stdlib.h>
#include <string.h>

#define WSIZE         32768
#define WMASK         (WSIZE - 1)
#define MIN_MATCH     3
#define MAX_MATCH     258
#define MIN_LOOKAHEAD (MAX_MATCH + MIN_MATCH + 1)
#define MAX_DIST      (WSIZE - MIN_LOOKAHEAD)
#define HBITS         15
#define HSIZE         (1 << HBITS)
#define SYM_MAX       16384
#define OUT_CAP       65536
#define TOO_FAR       4096    // une correspondance de 3 octets aussi loin coute plus qu'elle ne rapporte

static const unsigned char  LEN_EXTRA[29]  = { 0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0 };
static const unsigned short LEN_BASE[29]   = { 3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,
                                               67,83,99,115,131,163,195,227,258 };
static const unsigned char  DIST_EXTRA[30] = { 0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13 };
static const unsigned short DIST_BASE[30]  = { 1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,
                                               1025,1537,2049,3073,4097,6145,8193,12289,16385,24577 };
static const unsigned char  CL_ORDER[19]   = { 16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15 };

// Reglages par niveau : longueur "suffisante" (on raccourcit alors la recherche), longueur au-dela
// de laquelle on ne tente plus l'evaluation paresseuse, longueur ou l'on s'arrete, et nombre de
// maillons de chaine parcourus.
typedef struct { unsigned short good, lazy, nice, chain; } Cfg;
static const Cfg CFG[10] = {
    { 4, 4, 8, 4 }, { 4, 4, 8, 4 }, { 4, 5, 16, 8 }, { 4, 6, 32, 32 }, { 4, 4, 16, 16 },
    { 8, 16, 32, 32 }, { 8, 16, 128, 128 }, { 8, 32, 128, 256 }, { 32, 128, 258, 1024 }, { 32, 258, 258, 4096 },
};

typedef struct {
    DeflateRead  rd;  void *rctx;
    DeflateWrite wr;  void *wctx;
    Cfg          cfg;
    int          eof, failed;
    // Fenetre et recherche
    unsigned char win[2 * WSIZE];
    int          head[HSIZE];
    int          prev[WSIZE];
    int          strstart, lookahead;
    int          match_start, match_length, prev_match, prev_length, match_available;
    // Bloc en cours : symboles, et plage d'octets bruts qu'ils couvrent (repli "stocke")
    unsigned short sym_lit[SYM_MAX];    // litteral, ou longueur d'une correspondance
    unsigned short sym_dist[SYM_MAX];   // 0 = litteral, sinon distance
    int          nsym;
    int          block_start, block_bytes;
    // Tables de correspondance longueur/distance -> code
    unsigned char len_sym[MAX_MATCH + 1];
    unsigned char dist_sym[WSIZE + 1];
    // Sortie
    unsigned char out[OUT_CAP + 16];
    size_t       outn;
    unsigned long long bitbuf;
    int          bitcnt;
} DState;

// ============================== Sortie bit a bit ==============================

static void flush_out(DState *s) {
    if (s->outn && !s->failed && !s->wr(s->wctx, s->out, s->outn)) s->failed = 1;
    s->outn = 0;
}

// Les bits partent du poids FAIBLE (RFC 1951 3.1.1).
static void put_bits(DState *s, unsigned v, int n) {
    s->bitbuf |= (unsigned long long)v << s->bitcnt;
    s->bitcnt += n;
    while (s->bitcnt >= 8) {
        s->out[s->outn++] = (unsigned char)s->bitbuf;
        s->bitbuf >>= 8;
        s->bitcnt -= 8;
    }
    if (s->outn >= OUT_CAP) flush_out(s);
}

static void align_byte(DState *s) {
    if (s->bitcnt) put_bits(s, 0, 8 - s->bitcnt);
}

static void put_bytes(DState *s, const unsigned char *p, size_t n) {
    while (n) {
        size_t k = OUT_CAP - s->outn;
        if (k > n) k = n;
        memcpy(s->out + s->outn, p, k);
        s->outn += k; p += k; n -= k;
        if (s->outn >= OUT_CAP) flush_out(s);
    }
}

// ============================== Huffman ==============================

// Longueurs de codes de Huffman pour `n` symboles, bornees a `maxbits`. Arbre construit par la
// methode des deux files (feuilles triees, noeuds internes crees dans l'ordre croissant). S'il
// depasse la borne, les frequences sont divisees par deux et on recommence : l'arbre s'aplatit,
// au prix d'une perte infime sur des blocs qui de toute facon n'existent presque jamais.
static void huff_lengths(const unsigned *freq, int n, int maxbits, unsigned char *len) {
    unsigned f[288], w[576];
    int sym[288], par[576], depth[576];
    int nz = 0;
    for (int i = 0; i < n; i++) { f[i] = freq[i]; if (f[i]) nz++; len[i] = 0; }
    // Au moins deux codes : un code a un seul symbole n'a pas de forme canonique complete.
    for (int i = 0; i < n && nz < 2; i++) if (!f[i]) { f[i] = 1; nz++; }
    for (;;) {
        int m = 0;
        for (int i = 0; i < n; i++) if (f[i]) sym[m++] = i;
        for (int i = 1; i < m; i++) {   // tri par insertion (288 au plus), stable
            int k = sym[i], j = i - 1;
            while (j >= 0 && f[sym[j]] > f[k]) { sym[j + 1] = sym[j]; j--; }
            sym[j + 1] = k;
        }
        for (int i = 0; i < m; i++) w[i] = f[sym[i]];
        int li = 0, ii = m, next = m;
        while (next < 2 * m - 1) {
            int a, b;
            if (li < m && (ii >= next || w[li] <= w[ii])) a = li++; else a = ii++;
            if (li < m && (ii >= next || w[li] <= w[ii])) b = li++; else b = ii++;
            w[next] = w[a] + w[b];
            par[a] = par[b] = next;
            next++;
        }
        int root = 2 * m - 2, maxd = 0;
        depth[root] = 0;
        for (int k = root - 1; k >= 0; k--) {
            depth[k] = depth[par[k]] + 1;
            if (k < m && depth[k] > maxd) maxd = depth[k];
        }
        if (maxd <= maxbits) {
            for (int k = 0; k < m; k++) len[sym[k]] = (unsigned char)depth[k];
            return;
        }
        for (int i = 0; i < n; i++) if (f[i]) f[i] = (f[i] >> 1) | 1;
    }
}

// Codes canoniques (RFC 1951 3.2.2), deja RENVERSES : la sortie est en poids faible d'abord,
// alors qu'un code de Huffman se lit poids fort d'abord.
static void huff_codes(const unsigned char *len, int n, unsigned short *code) {
    int count[16] = { 0 }, next[16];
    for (int i = 0; i < n; i++) count[len[i]]++;
    count[0] = 0;
    int c = 0;
    for (int b = 1; b < 16; b++) { c = (c + count[b - 1]) << 1; next[b] = c; }
    for (int i = 0; i < n; i++) {
        if (!len[i]) { code[i] = 0; continue; }
        unsigned v = (unsigned)next[len[i]]++, r = 0;
        for (int k = 0; k < len[i]; k++) { r = (r << 1) | (v & 1); v >>= 1; }
        code[i] = (unsigned short)r;
    }
}

// ============================== Blocs ==============================

// Suite des longueurs de codes, compressee par repetitions (codes 16, 17, 18).
typedef struct { unsigned char sym[320], extra[320]; int n; } ClSeq;

static void cl_rle(const unsigned char *seq, int total, ClSeq *o) {
    o->n = 0;
    int i = 0;
    while (i < total) {
        unsigned char v = seq[i];
        int run = 1;
        while (i + run < total && seq[i + run] == v) run++;
        if (v == 0) {
            while (run >= 11) { int r = run > 138 ? 138 : run; o->sym[o->n] = 18; o->extra[o->n++] = (unsigned char)(r - 11); run -= r; i += r; }
            if (run >= 3)     { o->sym[o->n] = 17; o->extra[o->n++] = (unsigned char)(run - 3); i += run; run = 0; }
            while (run > 0)   { o->sym[o->n] = 0; o->extra[o->n++] = 0; i++; run--; }
        } else {
            o->sym[o->n] = v; o->extra[o->n++] = 0; i++; run--;
            while (run >= 3)  { int r = run > 6 ? 6 : run; o->sym[o->n] = 16; o->extra[o->n++] = (unsigned char)(r - 3); run -= r; i += r; }
            while (run > 0)   { o->sym[o->n] = v; o->extra[o->n++] = 0; i++; run--; }
        }
    }
}

static unsigned long long data_bits(const DState *s, const unsigned char *ll, const unsigned char *dl) {
    unsigned long long b = ll[256];
    for (int i = 0; i < s->nsym; i++) {
        if (!s->sym_dist[i]) { b += ll[s->sym_lit[i]]; continue; }
        int lc = s->len_sym[s->sym_lit[i]], dc = s->dist_sym[s->sym_dist[i]];
        b += ll[257 + lc] + LEN_EXTRA[lc] + dl[dc] + DIST_EXTRA[dc];
    }
    return b;
}

static void emit_symbols(DState *s, const unsigned char *ll, const unsigned short *lcode,
                         const unsigned char *dl, const unsigned short *dcode) {
    for (int i = 0; i < s->nsym; i++) {
        unsigned lit = s->sym_lit[i], dist = s->sym_dist[i];
        if (!dist) { put_bits(s, lcode[lit], ll[lit]); continue; }
        int lc = s->len_sym[lit], dc = s->dist_sym[dist];
        put_bits(s, lcode[257 + lc], ll[257 + lc]);
        if (LEN_EXTRA[lc]) put_bits(s, lit - LEN_BASE[lc], LEN_EXTRA[lc]);
        put_bits(s, dcode[dc], dl[dc]);
        if (DIST_EXTRA[dc]) put_bits(s, dist - DIST_BASE[dc], DIST_EXTRA[dc]);
    }
    put_bits(s, lcode[256], ll[256]);   // fin de bloc
}

static void flush_block(DState *s, int final) {
    if (!s->nsym && !final) return;
    unsigned lf[286] = { 0 }, df[30] = { 0 };
    for (int i = 0; i < s->nsym; i++) {
        if (!s->sym_dist[i]) lf[s->sym_lit[i]]++;
        else { lf[257 + s->len_sym[s->sym_lit[i]]]++; df[s->dist_sym[s->sym_dist[i]]]++; }
    }
    lf[256] = 1;
    unsigned char ll[286], dl[30];
    huff_lengths(lf, 286, 15, ll);
    huff_lengths(df, 30, 15, dl);
    int hlit = 286, hdist = 30;
    while (hlit > 257 && !ll[hlit - 1]) hlit--;
    while (hdist > 1 && !dl[hdist - 1]) hdist--;
    unsigned char seq[316];
    memcpy(seq, ll, (size_t)hlit);
    memcpy(seq + hlit, dl, (size_t)hdist);
    ClSeq cs;
    cl_rle(seq, hlit + hdist, &cs);
    unsigned clf[19] = { 0 };
    for (int i = 0; i < cs.n; i++) clf[cs.sym[i]]++;
    unsigned char cll[19];
    huff_lengths(clf, 19, 7, cll);
    int hclen = 19;
    while (hclen > 4 && !cll[CL_ORDER[hclen - 1]]) hclen--;

    // Couts en bits des trois codages.
    unsigned long long dyn = 3 + 5 + 5 + 4 + 3ull * (unsigned)hclen;
    for (int i = 0; i < cs.n; i++) dyn += cll[cs.sym[i]] + (cs.sym[i] == 16 ? 2 : cs.sym[i] == 17 ? 3 : cs.sym[i] == 18 ? 7 : 0);
    dyn += data_bits(s, ll, dl);
    unsigned char fl[288], fdl[30];
    for (int i = 0; i < 288; i++) fl[i] = (unsigned char)(i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8);
    for (int i = 0; i < 30; i++) fdl[i] = 5;
    unsigned long long fix = 3 + data_bits(s, fl, fdl);
    unsigned long long chunks = s->block_bytes ? ((unsigned long long)s->block_bytes + 65534) / 65535 : 1;
    unsigned long long sto = chunks * (3 + 7 + 32) + 8ull * (unsigned)s->block_bytes;

    if (sto <= dyn && sto <= fix) {
        // Stocke : les octets bruts, par tranches de 65 535.
        const unsigned char *p = s->win + s->block_start;
        int left = s->block_bytes;
        do {
            int k = left > 65535 ? 65535 : left;
            left -= k;
            put_bits(s, (final && left == 0) ? 1u : 0u, 1);
            put_bits(s, 0, 2);
            align_byte(s);
            unsigned char hdr[4] = { (unsigned char)k, (unsigned char)(k >> 8), (unsigned char)~k, (unsigned char)(~k >> 8) };
            put_bytes(s, hdr, 4);
            put_bytes(s, p, (size_t)k);
            p += k;
        } while (left > 0);
    } else if (fix <= dyn) {
        unsigned short fc[288], fdc[30];
        huff_codes(fl, 288, fc);
        huff_codes(fdl, 30, fdc);
        put_bits(s, final ? 1u : 0u, 1);
        put_bits(s, 1, 2);
        emit_symbols(s, fl, fc, fdl, fdc);
    } else {
        unsigned short lc[286], dc[30], clc[19];
        huff_codes(ll, 286, lc);
        huff_codes(dl, 30, dc);
        huff_codes(cll, 19, clc);
        put_bits(s, final ? 1u : 0u, 1);
        put_bits(s, 2, 2);
        put_bits(s, (unsigned)(hlit - 257), 5);
        put_bits(s, (unsigned)(hdist - 1), 5);
        put_bits(s, (unsigned)(hclen - 4), 4);
        for (int i = 0; i < hclen; i++) put_bits(s, cll[CL_ORDER[i]], 3);
        for (int i = 0; i < cs.n; i++) {
            put_bits(s, clc[cs.sym[i]], cll[cs.sym[i]]);
            if (cs.sym[i] == 16) put_bits(s, cs.extra[i], 2);
            else if (cs.sym[i] == 17) put_bits(s, cs.extra[i], 3);
            else if (cs.sym[i] == 18) put_bits(s, cs.extra[i], 7);
        }
        emit_symbols(s, ll, lc, dl, dc);
    }
    s->block_start += s->block_bytes;
    s->block_bytes = 0;
    s->nsym = 0;
}

static void tally_lit(DState *s, unsigned c) {
    s->sym_lit[s->nsym] = (unsigned short)c;
    s->sym_dist[s->nsym++] = 0;
    s->block_bytes++;
}

static void tally_match(DState *s, int dist, int len) {
    s->sym_lit[s->nsym] = (unsigned short)len;
    s->sym_dist[s->nsym++] = (unsigned short)dist;
    s->block_bytes += len;
}

// ============================== Recherche ==============================

static int insert_pos(DState *s, int pos) {
    const unsigned char *p = s->win + pos;
    unsigned h = (((unsigned)p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16)) * 2654435761u) >> (32 - HBITS);
    int old = s->head[h];
    s->prev[pos & WMASK] = old;
    s->head[h] = pos;
    return old;
}

static int longest_match(DState *s, int cur) {
    int chain = s->cfg.chain, best = s->prev_length, nice = s->cfg.nice;
    int maxlen = s->lookahead < MAX_MATCH ? s->lookahead : MAX_MATCH;
    if (best >= maxlen) return best;
    if (nice > maxlen) nice = maxlen;
    if (s->prev_length >= s->cfg.good) chain >>= 2;
    if (chain < 1) chain = 1;
    int limit = s->strstart > MAX_DIST ? s->strstart - MAX_DIST : 0;
    const unsigned char *scan = s->win + s->strstart;
    for (;;) {
        const unsigned char *m = s->win + cur;
        // Tests rapides d'abord : la fin de la meilleure longueur actuelle, puis le debut.
        if (m[best] == scan[best] && m[best - 1] == scan[best - 1] && m[0] == scan[0] && m[1] == scan[1]) {
            int len = 2;
            while (len < maxlen && m[len] == scan[len]) len++;
            if (len > best) {
                s->match_start = cur;
                best = len;
                if (len >= nice) break;
            }
        }
        int nx = s->prev[cur & WMASK];
        if (nx <= limit || nx >= cur || --chain == 0) break;
        cur = nx;
    }
    return best;
}

static void fill_window(DState *s) {
    do {
        if (s->strstart >= WSIZE + MAX_DIST) {
            // Glissement de 32 Kio. Le bloc en cours est ecrit avant si ses octets bruts (repli
            // "stocke") commencent dans la moitie qui va disparaitre.
            if (s->block_start < WSIZE) flush_block(s, 0);
            memmove(s->win, s->win + WSIZE, WSIZE);
            s->strstart -= WSIZE;
            s->block_start -= WSIZE;
            s->match_start -= WSIZE;
            s->prev_match -= WSIZE;
            for (int i = 0; i < HSIZE; i++) s->head[i] = s->head[i] >= WSIZE ? s->head[i] - WSIZE : -1;
            for (int i = 0; i < WSIZE; i++) s->prev[i] = s->prev[i] >= WSIZE ? s->prev[i] - WSIZE : -1;
        }
        if (s->eof) break;
        int more = 2 * WSIZE - s->lookahead - s->strstart;
        if (more <= 0) break;
        size_t got = 0;
        if (!s->rd(s->rctx, s->win + s->strstart + s->lookahead, (size_t)more, &got)) { s->failed = 1; s->eof = 1; break; }
        if (got == 0) s->eof = 1;
        s->lookahead += (int)got;
    } while (s->lookahead < MIN_LOOKAHEAD && !s->eof);
}

static void compress(DState *s) {
    s->match_length = s->prev_length = MIN_MATCH - 1;
    s->match_available = 0;
    for (;;) {
        if (s->lookahead < MIN_LOOKAHEAD) {
            fill_window(s);
            if (s->failed) return;
            if (s->lookahead == 0) break;
        }
        int hash_head = -1;
        if (s->lookahead >= MIN_MATCH) hash_head = insert_pos(s, s->strstart);
        s->prev_length = s->match_length;
        s->prev_match = s->match_start;
        s->match_length = MIN_MATCH - 1;
        if (hash_head >= 0 && s->prev_length < s->cfg.lazy && s->strstart - hash_head <= MAX_DIST) {
            s->match_length = longest_match(s, hash_head);
            if (s->match_length == MIN_MATCH && s->strstart - s->match_start > TOO_FAR)
                s->match_length = MIN_MATCH - 1;
        }
        if (s->prev_length >= MIN_MATCH && s->match_length <= s->prev_length) {
            // La correspondance de la position PRECEDENTE l'emporte : on l'emet, et chaque position
            // qu'elle couvre entre quand meme dans les chaines de hachage.
            int max_insert = s->strstart + s->lookahead - MIN_MATCH;
            tally_match(s, s->strstart - 1 - s->prev_match, s->prev_length);
            s->lookahead -= s->prev_length - 1;
            s->prev_length -= 2;
            do { if (++s->strstart <= max_insert) insert_pos(s, s->strstart); } while (--s->prev_length != 0);
            s->match_available = 0;
            s->match_length = MIN_MATCH - 1;
            s->strstart++;
        } else if (s->match_available) {
            tally_lit(s, s->win[s->strstart - 1]);
            s->strstart++;
            s->lookahead--;
        } else {
            s->match_available = 1;
            s->strstart++;
            s->lookahead--;
        }
        if (s->nsym >= SYM_MAX - 2) flush_block(s, 0);
        if (s->failed) return;
    }
    if (s->match_available) tally_lit(s, s->win[s->strstart - 1]);
    flush_block(s, 1);
    align_byte(s);
    flush_out(s);
}

int deflate_stream(int level, DeflateRead rd, void *rctx, DeflateWrite wr, void *wctx) {
    DState *s = (DState *)calloc(1, sizeof(DState));
    if (!s) return 0;
    if (level < 1) level = 1;
    if (level > 9) level = 9;
    s->cfg = CFG[level];
    s->rd = rd; s->rctx = rctx; s->wr = wr; s->wctx = wctx;
    for (int i = 0; i < HSIZE; i++) s->head[i] = -1;
    for (int i = 0; i < WSIZE; i++) s->prev[i] = -1;
    for (int c = 0; c < 29; c++) {
        int top = c + 1 < 29 ? LEN_BASE[c + 1] : MAX_MATCH + 1;
        for (int l = LEN_BASE[c]; l < top && l <= MAX_MATCH; l++) s->len_sym[l] = (unsigned char)c;
    }
    s->len_sym[MAX_MATCH] = 28;   // 258 a son propre code (285), distinct de 227..257
    for (int c = 0; c < 30; c++) {
        int top = c + 1 < 30 ? DIST_BASE[c + 1] : WSIZE + 1;
        for (int d = DIST_BASE[c]; d < top; d++) s->dist_sym[d] = (unsigned char)c;
    }
    compress(s);
    int ok = !s->failed;
    free(s);
    return ok;
}

// ============================== En memoire ==============================

typedef struct { const unsigned char *p; size_t n, pos; } MemIn;
typedef struct { unsigned char *b; size_t n, cap; int fail; } MemOut;

static int mem_read(void *ctx, void *buf, size_t cap, size_t *got) {
    MemIn *m = (MemIn *)ctx;
    size_t k = m->n - m->pos;
    if (k > cap) k = cap;
    memcpy(buf, m->p + m->pos, k);
    m->pos += k;
    *got = k;
    return 1;
}

static int mem_write(void *ctx, const void *buf, size_t n) {
    MemOut *m = (MemOut *)ctx;
    if (m->n + n > m->cap) {
        size_t nc = m->cap ? m->cap * 2 : 4096;
        while (nc < m->n + n) nc *= 2;
        unsigned char *nb = (unsigned char *)realloc(m->b, nc);
        if (!nb) return 0;
        m->b = nb; m->cap = nc;
    }
    memcpy(m->b + m->n, buf, n);
    m->n += n;
    return 1;
}

int deflate_mem(const void *src, size_t n, int level, unsigned char **out, size_t *outn) {
    MemIn in = { (const unsigned char *)src, n, 0 };
    MemOut o = { 0 };
    *out = NULL; *outn = 0;
    if (!deflate_stream(level, mem_read, &in, mem_write, &o)) { free(o.b); return 0; }
    *out = o.b ? o.b : (unsigned char *)malloc(1);
    *outn = o.n;
    return *out != NULL;
}
