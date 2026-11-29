// core/strlist.c -- liste de chaines a liberation groupee (cf. strlist.h).

#include "strlist.h"
#include <stdlib.h>
#include <string.h>

#define STRLIST_BLOCK 16384   // taille d'un bloc ordinaire ; une chaine plus longue a le sien

struct StrBlock {
    StrBlock *next;
    size_t    used, cap;
    // les octets suivent la structure (meme allocation)
};

static char *blk_data(StrBlock *b) { return (char *)(b + 1); }

// Reserve `need` octets dans le bloc courant, ou dans un nouveau. NULL = memoire refusee.
static char *strlist_room(StrList *l, size_t need) {
    StrBlock *b = l->blk;
    if (!b || b->cap - b->used < need) {
        size_t cap = need > STRLIST_BLOCK ? need : STRLIST_BLOCK;
        StrBlock *nb = (StrBlock *)malloc(sizeof(StrBlock) + cap);
        if (!nb) return NULL;
        nb->used = 0; nb->cap = cap;
        // Une grande chaine a son bloc a elle : on le glisse DERRIERE le courant, pour que la
        // place qui reste dans celui-ci serve encore aux suivantes.
        if (b && need > STRLIST_BLOCK) { nb->next = b->next; b->next = nb; }
        else { nb->next = b; l->blk = nb; }
        b = nb;
    }
    char *p = blk_data(b) + b->used;
    b->used += need;
    return p;
}

// Une place de plus dans le tableau des pointeurs. 0 = memoire refusee.
static int strlist_slot(StrList *l) {
    if (l->n < l->cap) return 1;
    int nc = l->cap ? l->cap * 2 : 16;
    char **nv = (char **)realloc(l->v, sizeof(char *) * (size_t)nc);
    if (!nv) return 0;
    l->v = nv; l->cap = nc;
    return 1;
}

int strlist_add_n(StrList *l, const char *s, size_t len) {
    if (!strlist_slot(l)) return 0;
    char *c = strlist_room(l, len + 1);
    if (!c) return 0;
    memcpy(c, s, len);
    c[len] = 0;
    l->v[l->n++] = c;
    return 1;
}

int strlist_add(StrList *l, const char *s) {
    if (!s) {
        if (!strlist_slot(l)) return 0;
        l->v[l->n++] = NULL;
        return 1;
    }
    return strlist_add_n(l, s, strlen(s));
}

// Point de code suivant d'une chaine large. Avec un wchar_t de 16 bits (Windows), recolle les
// paires de substitution ; une moitie isolee rend U+FFFD.
static unsigned wide_next(const wchar_t **pw) {
    unsigned c = (unsigned)*(*pw)++;
    if (sizeof(wchar_t) == 2 && c >= 0xD800 && c <= 0xDFFF) {
        unsigned d = (unsigned)**pw;
        if (c <= 0xDBFF && d >= 0xDC00 && d <= 0xDFFF) {
            (*pw)++;
            return 0x10000 + ((c - 0xD800) << 10) + (d - 0xDC00);
        }
        return 0xFFFD;
    }
    return c > 0x10FFFF ? 0xFFFD : c;
}

static size_t utf8_put(unsigned c, char *o) {
    if (c < 0x80)    { if (o) o[0] = (char)c; return 1; }
    if (c < 0x800)   { if (o) { o[0] = (char)(0xC0 | (c >> 6)); o[1] = (char)(0x80 | (c & 0x3F)); } return 2; }
    if (c < 0x10000) { if (o) { o[0] = (char)(0xE0 | (c >> 12)); o[1] = (char)(0x80 | ((c >> 6) & 0x3F));
                                o[2] = (char)(0x80 | (c & 0x3F)); } return 3; }
    if (o) { o[0] = (char)(0xF0 | (c >> 18)); o[1] = (char)(0x80 | ((c >> 12) & 0x3F));
             o[2] = (char)(0x80 | ((c >> 6) & 0x3F)); o[3] = (char)(0x80 | (c & 0x3F)); }
    return 4;
}

int strlist_add_w(StrList *l, const wchar_t *w) {
    if (!w) return strlist_add(l, NULL);
    size_t len = 0;
    for (const wchar_t *p = w; *p; ) len += utf8_put(wide_next(&p), NULL);
    if (!strlist_slot(l)) return 0;
    char *c = strlist_room(l, len + 1);
    if (!c) return 0;
    char *o = c;
    for (const wchar_t *p = w; *p; ) o += utf8_put(wide_next(&p), o);
    *o = 0;
    l->v[l->n++] = c;
    return 1;
}

int strlist_add_all(StrList *l, const char *const *v, int n) {
    int n0 = l->n;
    for (int i = 0; i < n; i++)
        if (!strlist_add(l, v[i])) { l->n = n0; return 0; }   // la place prise reste aux blocs
    return 1;
}

void strlist_free(StrList *l) {
    for (StrBlock *b = l->blk; b; ) { StrBlock *nx = b->next; free(b); b = nx; }
    free(l->v);
    memset(l, 0, sizeof(*l));
}

StrList strlist_take(StrList *l) {
    StrList r = *l;
    memset(l, 0, sizeof(*l));
    return r;
}
