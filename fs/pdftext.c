// fs/pdftext.c -- le texte d'un PDF, sans dependance. Voir pdftext.h.

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <math.h>
#include "pdftext.h"
#include "zipfmt.h"   // zip_inflate (le deflate de FlateDecode est celui du zip)

// ------------------------------------------------------------------------------------------------
// Objets. Un petit modele : ce qu'il faut pour lire des dictionnaires, des tableaux, des chaines
// et des references -- rien de plus. Tout est alloue dans un tas simple libere d'un bloc a la fin.

typedef enum { PO_NULL, PO_BOOL, PO_NUM, PO_STR, PO_NAME, PO_ARR, PO_DICT, PO_REF, PO_OP } PType;

typedef struct PObj PObj;
struct PObj {
    PType  t;
    double num;
    const unsigned char *s; int slen;        // STR (octets decodes), NAME (sans '/'), OP
    PObj **items; int n;                     // ARR
    PObj **keys, **vals; int nkv;            // DICT
    int    ref;                              // REF : numero d'objet
    const unsigned char *stream; int stream_len; int has_stream;   // flux brut (dans le fichier ou un ObjStm)
};

// Blocs de memoire a liberer d'un coup (objets, chaines, flux decodes).
typedef struct Block { struct Block *next; } Block;
// Tas de TRAVAIL : les jetons d'un flux de contenu, ses flux decodes, tout ce qui ne sert que le
// temps d'une page. Remis a zero apres chaque page -- sans cela, un livre de mille pages gardait
// chaque operande de chaque page jusqu'a la fin, et seize workers en parallele faisaient monter
// le processus a plus d'un giga-octet.
typedef struct Chunk { struct Chunk *next; size_t pos, cap; } Chunk;

typedef struct Loc { const unsigned char *p, *end; } Loc;

typedef struct FontDec FontDec;
struct FontDec {
    int       num;          // numero d'objet (-1 = dictionnaire direct)
    const PObj *dict;
    int       two_byte;     // Type0 : codes sur deux octets
    unsigned *map;          // 65536 : code -> point de code (0 = absent), bit 31 = multi
    unsigned *multi;        // sequences de plusieurs points de code, terminees par 0
    int       nmulti, capmulti;
    int       has_map;      // une ToUnicode a ete lue
    FontDec  *next;
};

typedef struct Doc {
    const unsigned char *buf; size_t len;
    Block  *blocks;
    Chunk  *scratch;             // tas de travail (cf. Chunk)
    int     use_scratch;         // 1 pendant une page : dalloc sert dans le tas de travail
    Loc    *locs; int nlocs;     // par numero d'objet
    PObj  **cache;               // objets deja analyses, par numero
    unsigned char *visited;      // noeuds de l'arbre des pages deja parcourus, par numero
    int     resolving;           // garde contre les references circulaires
    FontDec *fonts;
    // sortie
    char   *out; size_t out_len, out_cap;
    int     line_has_text;
    int     last_was_space;
    double  tm_y; int tm_y_valid;
    long    budget;              // octets de flux interpretes : borne le travail sur un fichier hostile
} Doc;

#define OUT_MAX   (16u << 20)    // texte au plus : au-dela on s'arrete, la passe cherche dedans
#define DEPTH_MAX 12             // formulaires imbriques, arbre des pages
#define BUDGET    (256L << 20)   // octets de contenu interpretes au plus

static void *dalloc(Doc *d, size_t n) {
    if (d->use_scratch) {
        n = (n + 15) & ~(size_t)15;
        Chunk *c = d->scratch;
        if (!c || c->pos + n > c->cap) {
            size_t cap = n > ((size_t)1 << 20) ? n : ((size_t)1 << 20);
            Chunk *nc = (Chunk *)malloc(sizeof(Chunk) + cap);
            if (!nc) return NULL;
            nc->next = d->scratch; nc->pos = 0; nc->cap = cap;
            d->scratch = nc; c = nc;
        }
        void *p = (char *)(c + 1) + c->pos;
        c->pos += n;
        memset(p, 0, n);
        return p;
    }
    Block *b = (Block *)calloc(1, sizeof(Block) + n);
    if (!b) return NULL;
    b->next = d->blocks; d->blocks = b;
    return b + 1;
}

static void scratch_reset(Doc *d) {
    for (Chunk *c = d->scratch; c; ) { Chunk *nx = c->next; free(c); c = nx; }
    d->scratch = NULL;
}

static PObj *newobj(Doc *d, PType t) {
    PObj *o = (PObj *)dalloc(d, sizeof(PObj));
    if (o) o->t = t;
    return o;
}

static int is_ws(unsigned char c)    { return c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == '\f' || c == 0; }
static int is_delim(unsigned char c) { return c == '(' || c == ')' || c == '<' || c == '>' || c == '[' || c == ']' ||
                                              c == '{' || c == '}' || c == '/' || c == '%'; }
static int is_regular(unsigned char c) { return !is_ws(c) && !is_delim(c); }
static int hexval(unsigned char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

typedef struct Lexer { const unsigned char *p, *end; } Lexer;

static void skip_ws(Lexer *L) {
    for (;;) {
        while (L->p < L->end && is_ws(*L->p)) L->p++;
        if (L->p < L->end && *L->p == '%') { while (L->p < L->end && *L->p != '\n' && *L->p != '\r') L->p++; continue; }
        break;
    }
}

static PObj *parse_obj(Doc *d, Lexer *L, int depth);

// Chaine litterale (...) : parentheses imbriquees, sequences \n \r \t \b \f \( \) \\ \ddd, et le
// retour a la ligne echappe.
static PObj *parse_literal(Doc *d, Lexer *L) {
    L->p++;   // '('
    size_t cap = 64, n = 0;
    unsigned char *s = (unsigned char *)malloc(cap);
    if (!s) return NULL;
    int depth = 1;
    while (L->p < L->end) {
        unsigned char c = *L->p++;
        if (c == '\\') {
            if (L->p >= L->end) break;
            unsigned char e = *L->p++;
            if      (e == 'n') c = '\n'; else if (e == 'r') c = '\r'; else if (e == 't') c = '\t';
            else if (e == 'b') c = '\b'; else if (e == 'f') c = '\f';
            else if (e >= '0' && e <= '7') {
                int v = e - '0';
                for (int k = 0; k < 2 && L->p < L->end && *L->p >= '0' && *L->p <= '7'; k++) v = v * 8 + (*L->p++ - '0');
                c = (unsigned char)v;
            } else if (e == '\r') { if (L->p < L->end && *L->p == '\n') L->p++; continue; }
            else if (e == '\n') continue;
            else c = e;
        } else if (c == '(') depth++;
        else if (c == ')') { if (--depth == 0) break; }
        if (n + 1 >= cap) { cap *= 2; unsigned char *ns = (unsigned char *)realloc(s, cap); if (!ns) { free(s); return NULL; } s = ns; }
        s[n++] = c;
    }
    PObj *o = newobj(d, PO_STR);
    unsigned char *keep = (unsigned char *)dalloc(d, n + 1);
    if (!o || !keep) { free(s); return NULL; }
    memcpy(keep, s, n); keep[n] = 0;
    free(s);
    o->s = keep; o->slen = (int)n;
    return o;
}

static PObj *parse_hexstring(Doc *d, Lexer *L) {
    L->p++;   // '<'
    size_t cap = 64, n = 0;
    unsigned char *s = (unsigned char *)malloc(cap);
    if (!s) return NULL;
    int hi = -1;
    while (L->p < L->end && *L->p != '>') {
        int v = hexval(*L->p++);
        if (v < 0) continue;
        if (hi < 0) hi = v;
        else {
            if (n + 1 >= cap) { cap *= 2; unsigned char *ns = (unsigned char *)realloc(s, cap); if (!ns) { free(s); return NULL; } s = ns; }
            s[n++] = (unsigned char)(hi * 16 + v); hi = -1;
        }
    }
    if (hi >= 0) { if (n + 1 >= cap) { cap *= 2; unsigned char *ns = (unsigned char *)realloc(s, cap); if (!ns) { free(s); return NULL; } s = ns; } s[n++] = (unsigned char)(hi * 16); }
    if (L->p < L->end) L->p++;   // '>'
    PObj *o = newobj(d, PO_STR);
    unsigned char *keep = (unsigned char *)dalloc(d, n + 1);
    if (!o || !keep) { free(s); return NULL; }
    memcpy(keep, s, n); keep[n] = 0;
    free(s);
    o->s = keep; o->slen = (int)n;
    return o;
}

// Nom /Abc, avec les #xx decodes.
static PObj *parse_name(Doc *d, Lexer *L) {
    L->p++;   // '/'
    const unsigned char *s = L->p;
    while (L->p < L->end && is_regular(*L->p)) L->p++;
    size_t raw = (size_t)(L->p - s);
    unsigned char *keep = (unsigned char *)dalloc(d, raw + 1);
    PObj *o = newobj(d, PO_NAME);
    if (!keep || !o) return NULL;
    size_t n = 0;
    for (size_t i = 0; i < raw; i++) {
        if (s[i] == '#' && i + 2 < raw && hexval(s[i + 1]) >= 0 && hexval(s[i + 2]) >= 0) {
            keep[n++] = (unsigned char)(hexval(s[i + 1]) * 16 + hexval(s[i + 2])); i += 2;
        } else keep[n++] = s[i];
    }
    keep[n] = 0;
    o->s = keep; o->slen = (int)n;
    return o;
}

static PObj *parse_dict(Doc *d, Lexer *L, int depth) {
    L->p += 2;   // "<<"
    PObj *o = newobj(d, PO_DICT);
    if (!o) return NULL;
    int cap = 8;
    PObj **keys = (PObj **)malloc(sizeof(PObj *) * (size_t)cap), **vals = (PObj **)malloc(sizeof(PObj *) * (size_t)cap);
    if (!keys || !vals) { free(keys); free(vals); return NULL; }
    int n = 0;
    for (;;) {
        skip_ws(L);
        if (L->p >= L->end) break;
        if (L->p + 1 < L->end && L->p[0] == '>' && L->p[1] == '>') { L->p += 2; break; }
        if (*L->p != '/') {   // dictionnaire mal forme : on avale un objet et on continue
            PObj *junk = parse_obj(d, L, depth + 1);
            if (!junk) break;
            continue;
        }
        PObj *k = parse_name(d, L);
        if (!k) break;
        PObj *v = parse_obj(d, L, depth + 1);
        if (!v) break;
        if (n == cap) {
            cap *= 2;
            PObj **nk = (PObj **)realloc(keys, sizeof(PObj *) * (size_t)cap), **nv = (PObj **)realloc(vals, sizeof(PObj *) * (size_t)cap);
            if (!nk || !nv) { free(nk ? nk : keys); free(nv ? nv : vals); return NULL; }
            keys = nk; vals = nv;
        }
        keys[n] = k; vals[n] = v; n++;
    }
    o->keys = (PObj **)dalloc(d, sizeof(PObj *) * (size_t)(n > 0 ? n : 1));
    o->vals = (PObj **)dalloc(d, sizeof(PObj *) * (size_t)(n > 0 ? n : 1));
    if (o->keys && o->vals) { memcpy(o->keys, keys, sizeof(PObj *) * (size_t)n); memcpy(o->vals, vals, sizeof(PObj *) * (size_t)n); o->nkv = n; }
    free(keys); free(vals);
    return o;
}

static PObj *parse_array(Doc *d, Lexer *L, int depth) {
    L->p++;   // '['
    PObj *o = newobj(d, PO_ARR);
    if (!o) return NULL;
    int cap = 8, n = 0;
    PObj **items = (PObj **)malloc(sizeof(PObj *) * (size_t)cap);
    if (!items) return NULL;
    for (;;) {
        skip_ws(L);
        if (L->p >= L->end) break;
        if (*L->p == ']') { L->p++; break; }
        PObj *v = parse_obj(d, L, depth + 1);
        if (!v) break;
        if (n == cap) { cap *= 2; PObj **ni = (PObj **)realloc(items, sizeof(PObj *) * (size_t)cap); if (!ni) { free(items); return NULL; } items = ni; }
        items[n++] = v;
    }
    o->items = (PObj **)dalloc(d, sizeof(PObj *) * (size_t)(n > 0 ? n : 1));
    if (o->items) { memcpy(o->items, items, sizeof(PObj *) * (size_t)n); o->n = n; }
    free(items);
    return o;
}

// Un objet : dictionnaire, tableau, chaine, nom, nombre (ou reference "N G R"), mot-cle. Un
// mot-cle inconnu devient un OPERATEUR (c'est ainsi que les flux de contenu se lisent).
static PObj *parse_obj(Doc *d, Lexer *L, int depth) {
    if (depth > 64) return NULL;
    skip_ws(L);
    if (L->p >= L->end) return NULL;
    unsigned char c = *L->p;
    if (c == '<') {
        if (L->p + 1 < L->end && L->p[1] == '<') return parse_dict(d, L, depth);
        return parse_hexstring(d, L);
    }
    if (c == '(') return parse_literal(d, L);
    if (c == '/') return parse_name(d, L);
    if (c == '[') return parse_array(d, L, depth);
    if (c == ']' || c == '>' || c == ')' || c == '{' || c == '}') { L->p++; PObj *o = newobj(d, PO_NULL); return o; }
    if ((c >= '0' && c <= '9') || c == '+' || c == '-' || c == '.') {
        const unsigned char *s = L->p;
        while (L->p < L->end && is_regular(*L->p)) L->p++;
        char tmp[64]; size_t n = (size_t)(L->p - s); if (n > 63) n = 63;
        memcpy(tmp, s, n); tmp[n] = 0;
        PObj *o = newobj(d, PO_NUM);
        if (!o) return NULL;
        o->num = atof(tmp);
        // "N G R" : une reference. On regarde devant sans consommer si ce n'en est pas une.
        if (c >= '0' && c <= '9' && !strchr(tmp, '.')) {
            Lexer T = *L; skip_ws(&T);
            if (T.p < T.end && *T.p >= '0' && *T.p <= '9') {
                while (T.p < T.end && *T.p >= '0' && *T.p <= '9') T.p++;
                skip_ws(&T);
                if (T.p < T.end && *T.p == 'R' && (T.p + 1 >= T.end || !is_regular(T.p[1]))) {
                    T.p++;
                    o->t = PO_REF; o->ref = (int)o->num; *L = T;
                }
            }
        }
        return o;
    }
    // mot-cle / operateur
    const unsigned char *s = L->p;
    while (L->p < L->end && is_regular(*L->p)) L->p++;
    if (L->p == s) { L->p++; return newobj(d, PO_NULL); }
    int n = (int)(L->p - s);
    if (n == 4 && memcmp(s, "true", 4) == 0)  { PObj *o = newobj(d, PO_BOOL); if (o) o->num = 1; return o; }
    if (n == 5 && memcmp(s, "false", 5) == 0) { PObj *o = newobj(d, PO_BOOL); if (o) o->num = 0; return o; }
    if (n == 4 && memcmp(s, "null", 4) == 0)  return newobj(d, PO_NULL);
    PObj *o = newobj(d, PO_OP);
    if (o) { o->s = s; o->slen = n; }
    return o;
}

static PObj *dict_get(const PObj *dict, const char *key) {
    if (!dict || dict->t != PO_DICT) return NULL;
    size_t kl = strlen(key);
    for (int i = 0; i < dict->nkv; i++)
        if ((size_t)dict->keys[i]->slen == kl && memcmp(dict->keys[i]->s, key, kl) == 0) return dict->vals[i];
    return NULL;
}
static int name_is(const PObj *o, const char *name) {
    return o && o->t == PO_NAME && strlen(name) == (size_t)o->slen && memcmp(o->s, name, (size_t)o->slen) == 0;
}

static PObj *get_object(Doc *d, int num);

static PObj *resolve(Doc *d, PObj *o) {
    int hops = 0;
    while (o && o->t == PO_REF && hops++ < 32) o = get_object(d, o->ref);
    return o;
}
static double num_of(Doc *d, PObj *o, double dflt) {
    o = resolve(d, o);
    return (o && o->t == PO_NUM) ? o->num : dflt;
}

// Un objet indirect a son emplacement : l'objet, puis "stream" s'il en a un. La longueur vient
// de /Length quand elle est fiable ; sinon on cherche "endstream".
static PObj *parse_indirect(Doc *d, Loc loc) {
    Lexer L = { loc.p, loc.end };
    PObj *o = parse_obj(d, &L, 0);
    if (!o) return NULL;
    if (o->t == PO_DICT) {
        Lexer T = L; skip_ws(&T);
        if (T.p + 6 <= T.end && memcmp(T.p, "stream", 6) == 0) {
            const unsigned char *s = T.p + 6;
            if (s < T.end && *s == '\r') s++;
            if (s < T.end && *s == '\n') s++;
            long long len = -1;
            PObj *lo = dict_get(o, "Length");
            if (lo && !(lo->t == PO_REF && d->resolving > 4)) len = (long long)num_of(d, lo, -1);
            int ok = 0;
            if (len >= 0 && s + len <= T.end) {
                const unsigned char *e = s + len;
                while (e < T.end && is_ws(*e)) e++;
                if (e + 9 <= T.end && memcmp(e, "endstream", 9) == 0) ok = 1;
            }
            if (!ok) {   // /Length faux ou absent : "endstream" fait foi
                const unsigned char *e = s;
                len = -1;
                while (e + 9 <= T.end) {
                    if (*e == 'e' && memcmp(e, "endstream", 9) == 0) {
                        const unsigned char *x = e;
                        if (x > s && x[-1] == '\n') x--;
                        if (x > s && x[-1] == '\r') x--;
                        len = (long long)(x - s); break;
                    }
                    e++;
                }
            }
            if (len >= 0) { o->stream = s; o->stream_len = (int)len; o->has_stream = 1; }
        }
    }
    return o;
}

static PObj *get_object(Doc *d, int num) {
    if (num < 0 || num >= d->nlocs || !d->locs[num].p) return NULL;
    if (d->cache[num]) return d->cache[num];
    if (d->resolving > 48) return NULL;
    d->resolving++;
    int scratch = d->use_scratch; d->use_scratch = 0;   // un objet du document survit aux pages
    PObj *o = parse_indirect(d, d->locs[num]);
    d->use_scratch = scratch;
    d->resolving--;
    if (!o) o = newobj(d, PO_NULL);
    d->cache[num] = o;
    return o;
}

// ------------------------------------------------------------------------------------------------
// Flux : Flate (l'inflate du zip, en-tete zlib saute), predicteurs PNG. Le reste est ignore.

static int png_unpredict(unsigned char *data, size_t n, int colors, int bpc, int columns, size_t *out_n) {
    int bpp = (colors * bpc + 7) / 8; if (bpp < 1) bpp = 1;
    size_t rowlen = ((size_t)colors * (size_t)bpc * (size_t)columns + 7) / 8;
    if (rowlen == 0 || rowlen > n) return 0;
    size_t rows = n / (rowlen + 1);
    unsigned char *prev = (unsigned char *)calloc(rowlen, 1);
    if (!prev) return 0;
    size_t w = 0;
    for (size_t r = 0; r < rows; r++) {
        const unsigned char *src = data + r * (rowlen + 1);
        int tag = src[0];
        unsigned char *dst = data + w;
        memmove(dst, src + 1, rowlen);
        for (size_t i = 0; i < rowlen; i++) {
            int a = (i >= (size_t)bpp) ? dst[i - bpp] : 0, b = prev[i], c = (i >= (size_t)bpp) ? prev[i - bpp] : 0;
            int x = dst[i];
            switch (tag) {
                case 1: x += a; break;
                case 2: x += b; break;
                case 3: x += (a + b) / 2; break;
                case 4: { int p = a + b - c, pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);
                          x += (pa <= pb && pa <= pc) ? a : (pb <= pc ? b : c); break; }
                default: break;
            }
            dst[i] = (unsigned char)x;
        }
        memcpy(prev, dst, rowlen);
        w += rowlen;
    }
    free(prev);
    *out_n = w;
    return 1;
}

// Le flux decode (dans le tas du document), ou NULL. Sans filtre : les octets tels quels.
static const unsigned char *stream_data(Doc *d, PObj *o, size_t *out_n) {
    *out_n = 0;
    if (!o || !o->has_stream) return NULL;
    PObj *filter = resolve(d, dict_get(o, "Filter"));
    PObj *parms  = resolve(d, dict_get(o, "DecodeParms"));
    int nfilters = 0; PObj *f0 = NULL;
    if (filter && filter->t == PO_NAME) { nfilters = 1; f0 = filter; }
    else if (filter && filter->t == PO_ARR) { nfilters = filter->n; if (nfilters > 0) f0 = resolve(d, filter->items[0]); if (parms && parms->t == PO_ARR) parms = parms->n > 0 ? resolve(d, parms->items[0]) : NULL; }
    if (nfilters == 0) {
        unsigned char *raw = (unsigned char *)dalloc(d, (size_t)o->stream_len + 1);
        if (!raw) return NULL;
        memcpy(raw, o->stream, (size_t)o->stream_len);
        *out_n = (size_t)o->stream_len;
        return raw;
    }
    if (nfilters > 1 || !(name_is(f0, "FlateDecode") || name_is(f0, "Fl"))) return NULL;   // LZW, DCT... : pas du texte pour nous
    const unsigned char *src = o->stream; size_t sn = (size_t)o->stream_len;
    if (sn >= 2 && (src[0] & 0x0F) == 8 && ((src[0] << 8) | src[1]) % 31 == 0) { src += 2; sn -= 2; }   // en-tete zlib
    size_t cap = sn * 4 + 4096; if (cap < 65536) cap = 65536;
    unsigned char *dst = NULL; long long got = -1;
    for (int attempt = 0; attempt < 8 && cap <= (64u << 20); attempt++, cap *= 2) {
        unsigned char *nd = (unsigned char *)realloc(dst, cap);
        if (!nd) { free(dst); return NULL; }
        dst = nd;
        got = zip_inflate(src, sn, dst, cap);
        if (got >= 0) break;
    }
    if (got < 0) { free(dst); return NULL; }
    size_t n = (size_t)got;
    if (parms && parms->t == PO_DICT) {
        int pred = (int)num_of(d, dict_get(parms, "Predictor"), 1);
        if (pred >= 10) {
            int colors = (int)num_of(d, dict_get(parms, "Colors"), 1), bpc = (int)num_of(d, dict_get(parms, "BitsPerComponent"), 8);
            int columns = (int)num_of(d, dict_get(parms, "Columns"), 1);
            size_t un = 0;
            if (colors > 0 && bpc > 0 && columns > 0 && png_unpredict(dst, n, colors, bpc, columns, &un)) n = un;
        }
    }
    unsigned char *keep = (unsigned char *)dalloc(d, n + 1);
    if (!keep) { free(dst); return NULL; }
    memcpy(keep, dst, n); keep[n] = 0;
    free(dst);
    *out_n = n;
    return keep;
}

// ------------------------------------------------------------------------------------------------
// Table des objets par balayage : chaque "N G obj" du fichier, le dernier l'emporte (mise a jour
// par ajout). Puis les flux d'objets, qui en cachent d'autres.

static void register_loc(Doc *d, int num, const unsigned char *p, const unsigned char *end, int only_if_missing) {
    if (num < 0 || num > 4000000) return;
    if (num >= d->nlocs) {
        int nn = d->nlocs ? d->nlocs : 256;
        while (nn <= num) nn *= 2;
        Loc *nl = (Loc *)realloc(d->locs, sizeof(Loc) * (size_t)nn);
        PObj **nc = (PObj **)realloc(d->cache, sizeof(PObj *) * (size_t)nn);
        if (!nl || !nc) { if (nl) d->locs = nl; if (nc) d->cache = nc; return; }
        memset(nl + d->nlocs, 0, sizeof(Loc) * (size_t)(nn - d->nlocs));
        memset(nc + d->nlocs, 0, sizeof(PObj *) * (size_t)(nn - d->nlocs));
        d->locs = nl; d->cache = nc; d->nlocs = nn;
    }
    if (only_if_missing && d->locs[num].p) return;
    d->locs[num].p = p; d->locs[num].end = end;
    d->cache[num] = NULL;
}

static void scan_objects(Doc *d) {
    const unsigned char *b = d->buf, *end = d->buf + d->len;
    for (const unsigned char *p = b; p + 3 <= end; p++) {
        if (p[0] != 'o' || p[1] != 'b' || p[2] != 'j') continue;
        if (p + 3 < end && is_regular(p[3])) continue;
        // en arriere : blancs, generation, blancs, numero, puis un delimiteur ou le debut
        const unsigned char *q = p;
        while (q > b && (q[-1] == ' ' || q[-1] == '\r' || q[-1] == '\n' || q[-1] == '\t')) q--;
        const unsigned char *g1 = q;
        while (q > b && q[-1] >= '0' && q[-1] <= '9') q--;
        if (q == g1) continue;
        const unsigned char *g0 = q;
        if (q == b || !(q[-1] == ' ' || q[-1] == '\r' || q[-1] == '\n' || q[-1] == '\t')) continue;
        while (q > b && (q[-1] == ' ' || q[-1] == '\r' || q[-1] == '\n' || q[-1] == '\t')) q--;
        const unsigned char *n1 = q;
        while (q > b && q[-1] >= '0' && q[-1] <= '9') q--;
        if (q == n1 || n1 - q > 9) continue;
        if (q > b && is_regular(q[-1])) continue;
        (void)g0;
        int num = atoi((const char *)q);   // s'arrete au premier blanc
        register_loc(d, num, p + 3, end, 0);
        p += 2;
    }
}

// Les flux d'objets : un test textuel bon marche ("/ObjStm" dans l'en-tete) avant d'analyser.
static void expand_objstms(Doc *d) {
    int n = d->nlocs;
    for (int num = 0; num < n; num++) {
        Loc l = d->locs[num];
        if (!l.p) continue;
        const unsigned char *p = l.p; while (p < l.end && is_ws(*p)) p++;
        if (p + 2 > l.end || p[0] != '<' || p[1] != '<') continue;
        size_t look = (size_t)(l.end - p); if (look > 400) look = 400;
        int hit = 0;
        for (size_t i = 0; i + 7 <= look; i++) if (memcmp(p + i, "/ObjStm", 7) == 0) { hit = 1; break; }
        if (!hit) continue;
        PObj *o = get_object(d, num);
        if (!o || !name_is(resolve(d, dict_get(o, "Type")), "ObjStm")) continue;
        size_t dn = 0;
        const unsigned char *data = stream_data(d, o, &dn);
        if (!data) continue;
        int count = (int)num_of(d, dict_get(o, "N"), 0);
        long first = (long)num_of(d, dict_get(o, "First"), 0);
        if (count <= 0 || first <= 0 || (size_t)first > dn) continue;
        Lexer H = { data, data + first };
        for (int k = 0; k < count; k++) {
            skip_ws(&H); if (H.p >= H.end) break;
            long onum = strtol((const char *)H.p, NULL, 10);
            while (H.p < H.end && !is_ws(*H.p)) H.p++;
            skip_ws(&H); if (H.p >= H.end) break;
            long off = strtol((const char *)H.p, NULL, 10);
            while (H.p < H.end && !is_ws(*H.p)) H.p++;
            if (onum < 0 || off < 0 || (size_t)(first + off) > dn) continue;
            register_loc(d, (int)onum, data + first + off, data + dn, 1);
        }
    }
}

// ------------------------------------------------------------------------------------------------
// Sortie UTF-8.

static void out_byte(Doc *d, char c) {
    if (d->out_len + 1 >= d->out_cap) {
        if (d->out_cap >= OUT_MAX) return;
        size_t nc = d->out_cap ? d->out_cap * 2 : 65536;
        char *no = (char *)realloc(d->out, nc);
        if (!no) return;
        d->out = no; d->out_cap = nc;
    }
    d->out[d->out_len++] = c;
}

static void emit_cp(Doc *d, unsigned cp) {
    if (cp == 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return;
    if (cp == '\n' || cp == '\r') cp = ' ';
    if (cp == '\t') cp = ' ';
    if (cp == 0xA0) cp = ' ';
    if (cp == ' ') {
        if (!d->line_has_text || d->last_was_space) return;   // pas d'espaces en tete ni doubles
        d->last_was_space = 1;
        out_byte(d, ' ');
        return;
    }
    if (cp < 0x20) return;
    d->last_was_space = 0;
    d->line_has_text = 1;
    if (cp < 0x80) out_byte(d, (char)cp);
    else if (cp < 0x800) { out_byte(d, (char)(0xC0 | (cp >> 6))); out_byte(d, (char)(0x80 | (cp & 0x3F))); }
    else if (cp < 0x10000) { out_byte(d, (char)(0xE0 | (cp >> 12))); out_byte(d, (char)(0x80 | ((cp >> 6) & 0x3F))); out_byte(d, (char)(0x80 | (cp & 0x3F))); }
    else { out_byte(d, (char)(0xF0 | (cp >> 18))); out_byte(d, (char)(0x80 | ((cp >> 12) & 0x3F))); out_byte(d, (char)(0x80 | ((cp >> 6) & 0x3F))); out_byte(d, (char)(0x80 | (cp & 0x3F))); }
}

static void emit_newline(Doc *d) {
    if (!d->line_has_text) return;
    if (d->last_was_space && d->out_len > 0) d->out_len--;   // pas d'espace en fin de ligne
    out_byte(d, '\n');
    d->line_has_text = 0; d->last_was_space = 0;
}
static void emit_space(Doc *d) { emit_cp(d, ' '); }

// ------------------------------------------------------------------------------------------------
// Polices : de l'octet (ou du couple d'octets) au point de code.

// Windows-1252, pour les polices simples sans ToUnicode : le haut de la table.
static const unsigned short cp1252_hi[32] = {
    0x20AC, 0, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0, 0x017D, 0,
    0, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0, 0x017E, 0x0178 };

static unsigned winansi(unsigned code) {
    if (code < 0x80) return code;
    if (code < 0xA0) return cp1252_hi[code - 0x80];
    return code;   // Latin-1
}

// Noms de glyphes courants (Adobe Glyph List, la partie qu'on rencontre) : /Differences les
// emploie pour re-encoder une police ; sans eux, "é" d'un PDF TeX serait illisible.
typedef struct GlyphName { const char *name; unsigned short cp; } GlyphName;
static const GlyphName s_glyphs[] = {
    {"space",32},{"exclam",33},{"quotedbl",34},{"numbersign",35},{"dollar",36},{"percent",37},{"ampersand",38},
    {"quotesingle",39},{"quoteright",0x2019},{"quoteleft",0x2018},{"parenleft",40},{"parenright",41},{"asterisk",42},
    {"plus",43},{"comma",44},{"hyphen",45},{"minus",0x2212},{"period",46},{"slash",47},{"zero",48},{"one",49},{"two",50},
    {"three",51},{"four",52},{"five",53},{"six",54},{"seven",55},{"eight",56},{"nine",57},{"colon",58},{"semicolon",59},
    {"less",60},{"equal",61},{"greater",62},{"question",63},{"at",64},{"bracketleft",91},{"backslash",92},
    {"bracketright",93},{"asciicircum",94},{"underscore",95},{"grave",96},{"braceleft",123},{"bar",124},
    {"braceright",125},{"asciitilde",126},{"bullet",0x2022},{"endash",0x2013},{"emdash",0x2014},{"ellipsis",0x2026},
    {"quotedblleft",0x201C},{"quotedblright",0x201D},{"quotedblbase",0x201E},{"guillemotleft",0xAB},
    {"guillemotright",0xBB},{"euro",0x20AC},{"degree",0xB0},{"section",0xA7},{"copyright",0xA9},{"registered",0xAE},
    {"trademark",0x2122},{"fi",0xFB01},{"fl",0xFB02},{"ff",0xFB00},{"ffi",0xFB03},{"ffl",0xFB04},{"oe",0x153},{"OE",0x152},
    {"ae",0xE6},{"AE",0xC6},{"germandbls",0xDF},{"ccedilla",0xE7},{"Ccedilla",0xC7},{"eacute",0xE9},{"Eacute",0xC9},
    {"egrave",0xE8},{"Egrave",0xC8},{"ecircumflex",0xEA},{"Ecircumflex",0xCA},{"edieresis",0xEB},{"agrave",0xE0},
    {"Agrave",0xC0},{"acircumflex",0xE2},{"Acircumflex",0xC2},{"aacute",0xE1},{"adieresis",0xE4},{"Adieresis",0xC4},
    {"icircumflex",0xEE},{"idieresis",0xEF},{"iacute",0xED},{"igrave",0xEC},{"ocircumflex",0xF4},{"Ocircumflex",0xD4},
    {"odieresis",0xF6},{"Odieresis",0xD6},{"oacute",0xF3},{"ograve",0xF2},{"ucircumflex",0xFB},{"udieresis",0xFC},
    {"Udieresis",0xDC},{"ugrave",0xF9},{"uacute",0xFA},{"ntilde",0xF1},{"Ntilde",0xD1},{"atilde",0xE3},{"otilde",0xF5},
    {"aring",0xE5},{"Aring",0xC5},{"oslash",0xF8},{"Oslash",0xD8},{"ydieresis",0xFF},{"scaron",0x161},{"Scaron",0x160},
    {"zcaron",0x17E},{"Zcaron",0x17D},{"dotlessi",0x131},{"exclamdown",0xA1},{"questiondown",0xBF},{"periodcentered",0xB7},
    {"multiply",0xD7},{"divide",0xF7},{"plusminus",0xB1},{"onehalf",0xBD},{"onequarter",0xBC},{"threequarters",0xBE},
    {"ordfeminine",0xAA},{"ordmasculine",0xBA},{"cent",0xA2},{"sterling",0xA3},{"yen",0xA5},{"currency",0xA4},
    {"paragraph",0xB6},{"dagger",0x2020},{"daggerdbl",0x2021},{"perthousand",0x2030},{"macron",0xAF},{"tilde",0x2DC},
    {"circumflex",0x2C6},{"dieresis",0xA8},{"acute",0xB4},{"cedilla",0xB8},{"nbspace",0xA0},
};

static unsigned glyph_name_cp(const unsigned char *s, int n) {
    if (n == 1) return s[0];   // /a, /Z, /1
    for (size_t i = 0; i < sizeof(s_glyphs) / sizeof(s_glyphs[0]); i++)
        if ((int)strlen(s_glyphs[i].name) == n && memcmp(s_glyphs[i].name, s, (size_t)n) == 0) return s_glyphs[i].cp;
    // uniXXXX, uXXXX[X], gXX/cidXX (rien a en tirer)
    if (n >= 7 && memcmp(s, "uni", 3) == 0) { unsigned v = 0; for (int i = 3; i < 7; i++) { int h = hexval(s[i]); if (h < 0) return 0; v = v * 16 + (unsigned)h; } return v; }
    if (n >= 5 && n <= 7 && s[0] == 'u') { unsigned v = 0; for (int i = 1; i < n; i++) { int h = hexval(s[i]); if (h < 0) return 0; v = v * 16 + (unsigned)h; } return v; }
    return 0;
}

static void map_set(FontDec *f, unsigned code, const unsigned *cps, int ncp) {
    if (code >= 65536 || ncp <= 0) return;
    if (ncp == 1) { f->map[code] = cps[0]; return; }
    if (f->nmulti + ncp + 1 > f->capmulti) {
        int nc = f->capmulti ? f->capmulti * 2 : 256;
        while (nc < f->nmulti + ncp + 1) nc *= 2;
        unsigned *nm = (unsigned *)realloc(f->multi, sizeof(unsigned) * (size_t)nc);
        if (!nm) return;
        f->multi = nm; f->capmulti = nc;
    }
    f->map[code] = 0x80000000u | (unsigned)f->nmulti;
    for (int i = 0; i < ncp; i++) f->multi[f->nmulti++] = cps[i];
    f->multi[f->nmulti++] = 0;
}

static unsigned bytes_to_code(const unsigned char *s, int n) {
    unsigned v = 0;
    for (int i = 0; i < n && i < 4; i++) v = (v << 8) | s[i];
    return v;
}

// UTF-16BE -> points de code (surrogates recombines).
static int utf16be_to_cps(const unsigned char *s, int n, unsigned *out, int cap) {
    int k = 0;
    for (int i = 0; i + 1 < n && k < cap; i += 2) {
        unsigned u = ((unsigned)s[i] << 8) | s[i + 1];
        if (u >= 0xD800 && u <= 0xDBFF && i + 3 < n) {
            unsigned lo = ((unsigned)s[i + 2] << 8) | s[i + 3];
            if (lo >= 0xDC00 && lo <= 0xDFFF) { u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00); i += 2; }
        }
        out[k++] = u;
    }
    return k;
}

// La CMap ToUnicode : bfchar (code -> texte) et bfrange (plage -> texte(s)).
static void parse_tounicode(Doc *d, FontDec *f, const unsigned char *data, size_t n) {
    Lexer L = { data, data + n };
    PObj *st[8]; int sn = 0;
    int guard = 0;
    for (;;) {
        if (++guard > 400000) break;
        PObj *o = parse_obj(d, &L, 0);
        if (!o) break;
        if (o->t != PO_OP) { if (sn < 8) st[sn++] = o; else { memmove(st, st + 1, sizeof(PObj *) * 7); st[7] = o; } continue; }
        if (o->slen == 11 && memcmp(o->s, "beginbfchar", 11) == 0) {
            for (;;) {
                PObj *src = parse_obj(d, &L, 0); if (!src || src->t != PO_STR) break;
                PObj *dst = parse_obj(d, &L, 0); if (!dst) break;
                if (dst->t == PO_STR) { unsigned cps[8]; int k = utf16be_to_cps(dst->s, dst->slen, cps, 8); map_set(f, bytes_to_code(src->s, src->slen), cps, k); }
                else if (dst->t == PO_NAME) { unsigned cp = glyph_name_cp(dst->s, dst->slen); if (cp) map_set(f, bytes_to_code(src->s, src->slen), &cp, 1); }
            }
            f->has_map = 1;
        } else if (o->slen == 12 && memcmp(o->s, "beginbfrange", 12) == 0) {
            for (;;) {
                PObj *lo = parse_obj(d, &L, 0); if (!lo || lo->t != PO_STR) break;
                PObj *hi = parse_obj(d, &L, 0); if (!hi || hi->t != PO_STR) break;
                PObj *dst = parse_obj(d, &L, 0); if (!dst) break;
                unsigned a = bytes_to_code(lo->s, lo->slen), b = bytes_to_code(hi->s, hi->slen);
                if (b < a) { unsigned t = a; a = b; b = t; }
                if (b - a > 65535) b = a + 65535;
                if (dst->t == PO_STR) {
                    unsigned cps[8]; int k = utf16be_to_cps(dst->s, dst->slen, cps, 8);
                    if (k <= 0) continue;
                    for (unsigned c = a; c <= b && c < 65536; c++) { map_set(f, c, cps, k); cps[k - 1]++; if (c == 0xFFFFFFFFu) break; }
                } else if (dst->t == PO_ARR) {
                    for (int i = 0; i < dst->n && a + (unsigned)i <= b; i++) {
                        PObj *e = dst->items[i];
                        if (e->t != PO_STR) continue;
                        unsigned cps[8]; int k = utf16be_to_cps(e->s, e->slen, cps, 8);
                        map_set(f, a + (unsigned)i, cps, k);
                    }
                }
            }
            f->has_map = 1;
        } else if (o->slen == 6 && memcmp(o->s, "endcmap", 6) == 0) break;
        sn = 0;
    }
}

static FontDec *font_for(Doc *d, PObj *fref) {
    int num = (fref && fref->t == PO_REF) ? fref->ref : -1;
    PObj *fd = resolve(d, fref);
    if (!fd || fd->t != PO_DICT) return NULL;
    for (FontDec *f = d->fonts; f; f = f->next)
        if ((num >= 0 && f->num == num) || (num < 0 && f->dict == fd)) return f;
    FontDec *f = (FontDec *)calloc(1, sizeof(FontDec));
    if (!f) return NULL;
    f->map = (unsigned *)calloc(65536, sizeof(unsigned));
    if (!f->map) { free(f); return NULL; }
    f->num = num; f->dict = fd;
    f->next = d->fonts; d->fonts = f;
    PObj *subtype = resolve(d, dict_get(fd, "Subtype"));
    f->two_byte = name_is(subtype, "Type0");
    PObj *tu = resolve(d, dict_get(fd, "ToUnicode"));
    if (tu && tu->has_stream) {
        size_t n = 0;
        const unsigned char *data = stream_data(d, tu, &n);
        if (data) parse_tounicode(d, f, data, n);
    }
    if (!f->has_map && !f->two_byte) {
        // Police simple sans ToUnicode : WinAnsi, corrige par /Differences.
        for (unsigned c = 32; c < 256; c++) { unsigned cp = winansi(c); if (cp) f->map[c] = cp; }
        PObj *enc = resolve(d, dict_get(fd, "Encoding"));
        if (enc && enc->t == PO_DICT) {
            PObj *diff = resolve(d, dict_get(enc, "Differences"));
            if (diff && diff->t == PO_ARR) {
                unsigned code = 0;
                for (int i = 0; i < diff->n; i++) {
                    PObj *e = diff->items[i];
                    if (e->t == PO_NUM) code = (unsigned)e->num;
                    else if (e->t == PO_NAME) { unsigned cp = glyph_name_cp(e->s, e->slen); if (code < 256) f->map[code] = cp; code++; }
                }
            }
        }
        f->has_map = 1;
    }
    return f;
}

static void emit_code(Doc *d, FontDec *f, unsigned code) {
    unsigned v = f ? f->map[code & 0xFFFF] : winansi(code & 0xFF);
    if (!v) { if (!f || !f->two_byte) { if (code == 32) emit_space(d); } return; }
    if (v & 0x80000000u) { for (unsigned k = v & 0x7FFFFFFFu; k < (unsigned)f->nmulti && f->multi[k]; k++) emit_cp(d, f->multi[k]); }
    else emit_cp(d, v);
}

static void emit_string(Doc *d, FontDec *f, const unsigned char *s, int n) {
    if (f && f->two_byte) { for (int i = 0; i + 1 < n; i += 2) emit_code(d, f, ((unsigned)s[i] << 8) | s[i + 1]); }
    else for (int i = 0; i < n; i++) emit_code(d, f, s[i]);
}

// ------------------------------------------------------------------------------------------------
// Flux de contenu : on lit les operateurs, on ne garde que ceux qui posent du texte ou changent
// de ligne. Les formulaires (XObject /Form) sont suivis avec leurs propres ressources.

static PObj *inherited(Doc *d, PObj *node, const char *key) {
    for (int hops = 0; node && hops < 64; hops++) {
        PObj *v = resolve(d, dict_get(node, key));
        if (v) return v;
        node = resolve(d, dict_get(node, "Parent"));
    }
    return NULL;
}

static void run_content(Doc *d, const unsigned char *data, size_t n, PObj *resources, int depth) {
    if (depth > DEPTH_MAX || !data) return;
    d->budget -= (long)n;
    if (d->budget < 0) return;
    Lexer L = { data, data + n };
    PObj *st[32]; int sn = 0;
    FontDec *font = NULL;
    PObj *fonts = resources ? resolve(d, dict_get(resources, "Font")) : NULL;
    PObj *xobjs = resources ? resolve(d, dict_get(resources, "XObject")) : NULL;
    int guard = 0;
    for (;;) {
        if (++guard > 4000000 || d->out_len >= OUT_MAX) break;
        PObj *o = parse_obj(d, &L, 0);
        if (!o) break;
        if (o->t != PO_OP) {
            if (sn < 32) st[sn++] = o; else { memmove(st, st + 1, sizeof(PObj *) * 31); st[31] = o; }
            continue;
        }
        const unsigned char *op = o->s; int ol = o->slen;
        if (ol == 2 && op[0] == 'B' && op[1] == 'I') {   // image en ligne : sauter jusqu'a EI
            while (L.p + 2 <= L.end) {
                if (L.p[0] == 'E' && L.p[1] == 'I' && (L.p + 2 >= L.end || is_ws(L.p[2])) && is_ws(L.p[-1])) { L.p += 2; break; }
                L.p++;
            }
        } else if (ol == 2 && op[0] == 'T' && op[1] == 'f') {
            if (sn >= 2 && st[sn - 2]->t == PO_NAME && fonts) {
                char key[128]; int kl = st[sn - 2]->slen < 127 ? st[sn - 2]->slen : 127;
                memcpy(key, st[sn - 2]->s, (size_t)kl); key[kl] = 0;
                font = font_for(d, dict_get(fonts, key));
            }
        } else if (ol == 2 && op[0] == 'T' && op[1] == 'j') {
            if (sn >= 1 && st[sn - 1]->t == PO_STR) emit_string(d, font, st[sn - 1]->s, st[sn - 1]->slen);
        } else if (ol == 1 && (op[0] == '\'' || op[0] == '"')) {
            emit_newline(d);
            if (sn >= 1 && st[sn - 1]->t == PO_STR) emit_string(d, font, st[sn - 1]->s, st[sn - 1]->slen);
        } else if (ol == 2 && op[0] == 'T' && op[1] == 'J') {
            if (sn >= 1 && st[sn - 1]->t == PO_ARR) {
                PObj *arr = st[sn - 1];
                for (int i = 0; i < arr->n; i++) {
                    PObj *e = arr->items[i];
                    if (e->t == PO_STR) emit_string(d, font, e->s, e->slen);
                    // Un recul d'un quart de cadratin -- la largeur d'une espace -- separe deux
                    // mots ; en deca c'est du crenage (un "T" suivi d'un "a"), pas une espace.
                    else if (e->t == PO_NUM && e->num < -230.0) emit_space(d);
                }
            }
        } else if (ol == 2 && op[0] == 'T' && (op[1] == 'd' || op[1] == 'D')) {
            if (sn >= 2 && st[sn - 1]->t == PO_NUM) {
                if (fabs(st[sn - 1]->num) > 0.01) emit_newline(d);
                else if (st[sn - 2]->t == PO_NUM && st[sn - 2]->num > 0.0) emit_space(d);
            }
        } else if (ol == 2 && op[0] == 'T' && op[1] == '*') {
            emit_newline(d);
        } else if (ol == 2 && op[0] == 'T' && op[1] == 'm') {
            if (sn >= 6 && st[sn - 1]->t == PO_NUM) {
                double y = st[sn - 1]->num;
                if (d->tm_y_valid && fabs(y - d->tm_y) > 0.01) emit_newline(d);
                else if (d->tm_y_valid) emit_space(d);
                d->tm_y = y; d->tm_y_valid = 1;
            }
        } else if (ol == 2 && op[0] == 'B' && op[1] == 'T') {
            d->tm_y_valid = 0;
        } else if (ol == 2 && op[0] == 'E' && op[1] == 'T') {
            emit_newline(d);
        } else if (ol == 2 && op[0] == 'D' && op[1] == 'o') {
            if (sn >= 1 && st[sn - 1]->t == PO_NAME && xobjs) {
                char key[128]; int kl = st[sn - 1]->slen < 127 ? st[sn - 1]->slen : 127;
                memcpy(key, st[sn - 1]->s, (size_t)kl); key[kl] = 0;
                PObj *xo = resolve(d, dict_get(xobjs, key));
                if (xo && xo->has_stream && name_is(resolve(d, dict_get(xo, "Subtype")), "Form")) {
                    size_t xn = 0;
                    const unsigned char *xd = stream_data(d, xo, &xn);
                    PObj *xres = resolve(d, dict_get(xo, "Resources"));
                    if (xd) run_content(d, xd, xn, xres ? xres : resources, depth + 1);
                }
            }
        }
        sn = 0;
    }
}

static void run_page(Doc *d, PObj *page) {
    PObj *res = inherited(d, page, "Resources");
    PObj *contents = resolve(d, dict_get(page, "Contents"));
    d->tm_y_valid = 0;
    d->use_scratch = 1;   // tout ce qui suit ne sert que cette page
    if (contents && contents->has_stream) {
        size_t n = 0; const unsigned char *data = stream_data(d, contents, &n);
        if (data) run_content(d, data, n, res, 0);
    } else if (contents && contents->t == PO_ARR) {
        // Plusieurs flux : un seul texte, bout a bout -- un operateur peut etre a cheval.
        size_t total = 0; const unsigned char **parts = (const unsigned char **)calloc((size_t)(contents->n > 0 ? contents->n : 1), sizeof(void *));
        size_t *lens = (size_t *)calloc((size_t)(contents->n > 0 ? contents->n : 1), sizeof(size_t));
        if (parts && lens) {
            for (int i = 0; i < contents->n; i++) {
                PObj *c = resolve(d, contents->items[i]);
                if (c && c->has_stream) { parts[i] = stream_data(d, c, &lens[i]); if (parts[i]) total += lens[i] + 1; }
            }
            unsigned char *all = (unsigned char *)dalloc(d, total + 1);
            if (all) {
                size_t w = 0;
                for (int i = 0; i < contents->n; i++) if (parts[i]) { memcpy(all + w, parts[i], lens[i]); w += lens[i]; all[w++] = '\n'; }
                run_content(d, all, w, res, 0);
            }
        }
        free(parts); free(lens);
    }
    d->use_scratch = 0;
    scratch_reset(d);
    emit_newline(d);
    if (d->out_len > 0 && d->out[d->out_len - 1] == '\n') {   // une ligne vide entre deux pages
        if (d->out_len < 2 || d->out[d->out_len - 2] != '\n') out_byte(d, '\n');
    }
}

// L'arbre des pages depuis le catalogue (/Root du dernier trailer), dans l'ordre de lecture.
// Chaque noeud n'est parcouru qu'UNE fois : un fichier abime peut faire d'un noeud son propre
// enfant, deux fois, et une borne de profondeur seule laissait alors 2^48 descentes -- le
// fuzzer a mis vingt minutes a ne pas finir.
static void walk_pages(Doc *d, PObj *node, int depth, int *count) {
    if (node && node->t == PO_REF) {
        int num = node->ref;
        if (num < 0 || num >= d->nlocs || !d->visited) return;
        if (d->visited[num]) return;
        d->visited[num] = 1;
    }
    node = resolve(d, node);
    if (!node || node->t != PO_DICT || depth > DEPTH_MAX * 4 || *count > 20000) return;
    (*count)++;   // tout noeud compte, pas seulement les pages : la borne tient meme sans page
    PObj *type = resolve(d, dict_get(node, "Type"));
    PObj *kids = resolve(d, dict_get(node, "Kids"));
    if (name_is(type, "Page") || (!kids && dict_get(node, "Contents"))) { run_page(d, node); return; }
    if (kids && kids->t == PO_ARR) for (int i = 0; i < kids->n; i++) walk_pages(d, kids->items[i], depth + 1, count);
}

static PObj *find_root(Doc *d) {
    // Le dernier "/Root N G R" du fichier : trailer classique ou dictionnaire de flux xref.
    const unsigned char *b = d->buf, *end = d->buf + d->len;
    for (size_t i = d->len - 5; ; i--) {
        const unsigned char *p = b + i;
        if (memcmp(p, "/Root", 5) == 0 && !(p + 5 < end && is_regular(p[5]))) {
            Lexer L = { p + 5, end };
            PObj *r = parse_obj(d, &L, 0);
            if (r && r->t == PO_REF) return resolve(d, r);
        }
        if (i == 0) break;
    }
    return NULL;
}

char *pdftext_extract(const unsigned char *buf, size_t len, size_t *out_len) {
    *out_len = 0;
    if (!buf || len < 8 || memcmp(buf, "%PDF-", 5) != 0) return NULL;
    Doc d; memset(&d, 0, sizeof(d));
    d.buf = buf; d.len = len; d.budget = BUDGET;

    scan_objects(&d);
    expand_objstms(&d);
    d.visited = (unsigned char *)calloc((size_t)(d.nlocs > 0 ? d.nlocs : 1), 1);

    PObj *root = find_root(&d);
    PObj *pages = root ? resolve(&d, dict_get(root, "Pages")) : NULL;
    int count = 0;
    if (pages) walk_pages(&d, pages, 0, &count);
    if (count == 0) {
        // Pas de catalogue lisible : toutes les pages que l'on trouve, par numero d'objet.
        for (int num = 0; num < d.nlocs && count < 20000; num++) {
            Loc l = d.locs[num];
            if (!l.p) continue;
            const unsigned char *p = l.p; while (p < l.end && is_ws(*p)) p++;
            size_t look = (size_t)(l.end - p); if (look > 400) look = 400;
            int hit = 0;
            for (size_t i = 0; i + 5 <= look; i++) if (memcmp(p + i, "/Page", 5) == 0 && (i + 5 >= look || !is_regular(p[i + 5]))) { hit = 1; break; }
            if (!hit) continue;
            PObj *o = get_object(&d, num);
            if (o && name_is(resolve(&d, dict_get(o, "Type")), "Page")) { count++; run_page(&d, o); }
        }
    }

    // Menage : polices, objets, flux decodes.
    for (FontDec *f = d.fonts; f; ) { FontDec *nx = f->next; free(f->map); free(f->multi); free(f); f = nx; }
    for (Block *b = d.blocks; b; ) { Block *nx = b->next; free(b); b = nx; }
    scratch_reset(&d);
    free(d.locs); free(d.cache); free(d.visited);

    if (d.out_len == 0) { free(d.out); return NULL; }
    while (d.out_len > 0 && (d.out[d.out_len - 1] == '\n' || d.out[d.out_len - 1] == ' ')) d.out_len--;
    if (d.out_len == 0) { free(d.out); return NULL; }
    char *keep = (char *)realloc(d.out, d.out_len + 1);
    if (!keep) keep = d.out;
    keep[d.out_len] = 0;
    *out_len = d.out_len;
    return keep;
}
