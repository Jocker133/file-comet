// core/fuzzy.c -- appariement flou des palettes. Voir fuzzy.h.

#include "fuzzy.h"
#include <string.h>

#define FZ_MAXLEN    1024        // caracteres pris en compte par texte
#define FZ_RECURSION 10          // appels par texte et par mot
#define FZ_POOL      (256 * 1024)
#define FZ_WORD_BONUS 100000     // par mot trouve, requete de plusieurs mots (cf. fuzzy_score_item)

typedef unsigned int u32;

// Tampons des alignements essayes : une pile d'entiers, videe a chaque texte. Un depassement
// (requete enorme) fait simplement echouer l'appariement.
static int s_pool[FZ_POOL];
static int s_top;

static int *pool_take(int n) {
    if (n < 1) n = 1;
    if (s_top + n > FZ_POOL) return NULL;
    int *p = &s_pool[s_top];
    s_top += n;
    memset(p, 0, sizeof(int) * (size_t)n);
    return p;
}

// --- Caracteres ---
static u32 fz_lower(u32 c) {
    if ((c >= 0x41 && c <= 0x5A) || (c >= 0xC0 && c <= 0xD6) || (c >= 0xD8 && c <= 0xDE) ||
        (c >= 0x410 && c <= 0x42F)) return c + 0x20;
    if (c >= 0x400 && c <= 0x40F) return c + 0x50;
    // Grec : majuscules simples (0x3A2 n'existe pas), puis celles a accent tonique.
    if (c >= 0x391 && c <= 0x3A9 && c != 0x3A2) return c + 0x20;
    if (c == 0x386) return 0x3AC;
    if (c >= 0x388 && c <= 0x38A) return c + 0x25;
    if (c == 0x38C) return 0x3CC;
    if (c == 0x38E || c == 0x38F) return c + 0x3F;
    // Paires (majuscule paire, minuscule impaire) : latin etendu A, s/t a virgule du roumain,
    // latin etendu additionnel (vietnamien), cyrillique etendu.
    if (!(c & 1) && ((c >= 0x100 && c < 0x180) || (c >= 0x218 && c < 0x21C) ||
                     (c >= 0x1E00 && c < 0x1E96) || (c >= 0x1EA0 && c < 0x1F00) ||   // 1E96-1E9F : hors paires
                     (c >= 0x460 && c < 0x530) ||
                     (c >= 0xA640 && c < 0xA66E) || (c >= 0xA680 && c < 0xA69C))) return c + 1;
    return c;
}
// Lettre de base d'une minuscule accentuee (latin-1 et latin etendu A) : "apercu" trouve le mot
// ecrit avec sa cedille.
static u32 fz_base(u32 c) {
    // 0xE0..0xFF ; '.' = sans equivalent (ae, division, thorn) : garde tel quel.
    static const char lat1[] = "aaaaaa.ceeeeiiii" "dnooooo.ouuuuy.y";
    if (c >= 0xE0 && c <= 0xFF && lat1[c - 0xE0] != '.') return (u32)(unsigned char)lat1[c - 0xE0];
    if (c >= 0x100 && c < 0x180) {   // paires (majuscule, minuscule) : la table suit l'ordre Unicode
        static const unsigned char ea[0x80] = {
            'a','a','a','a','a','a','c','c','c','c','c','c','c','c','d','d','d','d','e','e','e','e','e','e',
            'e','e','e','e','g','g','g','g','g','g','g','g','h','h','h','h','i','i','i','i','i','i','i','i',
            'i','i',  0,  0,'j','j','k','k','k','l','l','l','l','l','l','l','l','l','l','n','n','n','n','n',
            'n','n','n','n','o','o','o','o','o','o',  0,  0,'r','r','r','r','r','r','s','s','s','s','s','s',
            's','s','t','t','t','t','t','t','u','u','u','u','u','u','u','u','u','u','u','u','w','w','y','y',
            'y','z','z','z','z','z','z','s' };
        if (ea[c - 0x100]) return ea[c - 0x100];
    }
    return c;
}
static u32 fz_key(u32 c) { return fz_base(fz_lower(c)); }

static int fz_is_lower(u32 c) {
    if (c >= 0x61 && c <= 0x7A) return 1;
    if (c >= 0xE0 && c <= 0xFF && c != 0xF7) return 1;
    if (c >= 0x430 && c < 0x460) return 1;
    return (c & 1) && ((c >= 0x100 && c < 0x180) || (c >= 0x460 && c < 0x530) ||
                       (c >= 0xA640 && c < 0xA66E) || (c >= 0xA680 && c < 0xA69C));
}
static int fz_is_upper(u32 c) {
    if (c >= 0x41 && c <= 0x5A) return 1;
    if (c >= 0xC0 && c <= 0xDE && c != 0xD7) return 1;
    if (c >= 0x400 && c < 0x430) return 1;
    return !(c & 1) && ((c >= 0x100 && c < 0x180) || (c >= 0x460 && c < 0x530) ||
                        (c >= 0xA640 && c < 0xA66E) || (c >= 0xA680 && c < 0xA69C));
}

// UTF-8 -> code points (au plus `cap`). Renvoie le nombre.
static int utf8_to_u32(const char *s, int slen, u32 *out, int cap) {
    int n = 0;
    const unsigned char *p = (const unsigned char *)s, *e = p + slen;
    while (p < e && n < cap) {
        u32 c = *p++;
        int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
        if (more) c &= (0x3Fu >> more);
        while (more-- > 0 && p < e && (*p & 0xC0) == 0x80) c = (c << 6) | (*p++ & 0x3F);
        out[n++] = c;
    }
    return n;
}

// --- Appariement d'un mot sur un texte ---
// `orig` : le texte entier ; la recherche se fait dans orig[sidx .. sidx+slen). `src` : les lettres
// deja placees par l'appelant (`next` d'entre elles), recopiees au premier appariement. Renvoie le
// nombre de lettres placees par CE niveau (0 = pas de correspondance), *score si correspondance.
static int fz_rec(const u32 *pat, int plen, const u32 *orig, int sidx, int slen, int *score,
                  const int *src, int *matches, int maxm, int next, int *calls) {
    if (++*calls >= FZ_RECURSION || plen == 0 || slen == 0) return 0;
    int *best = pool_take(maxm);
    if (!best) return 0;
    int rec_match = 0, best_score = 0, first = 1;
    int pi = 0, si = 0;
    while (pi < plen && si < slen) {
        if (fz_key(orig[sidx + si]) == fz_key(pat[pi])) {
            if (next >= maxm) return 0;
            if (first && src) {
                if (matches != src && next) memcpy(matches, src, sizeof(int) * (size_t)next);
                first = 0;
            }
            // L'alignement ou CETTE lettre serait prise plus loin : essaye, garde s'il fait mieux.
            int *rm = pool_take(maxm);
            if (!rm) return 0;
            int rs = 0;
            if (fz_rec(pat + pi, plen - pi, orig, sidx + si + 1, slen - si - 1, &rs, matches, rm, maxm, next, calls)) {
                if (!rec_match || best_score < rs) { memcpy(best, rm, sizeof(int) * (size_t)maxm); best_score = rs; }
                rec_match = 1;
            }
            matches[next++] = sidx + si;
            pi++;
        }
        si++;
    }
    int matched = (pi == plen);
    if (matched) {
        int len = sidx + slen, s = 100 + (next - len) * 3 - matches[0];
        for (int i = 0; i < next; i++) {
            int cur = matches[i];
            if (i > 0) {
                int prev = matches[i - 1], gap = cur - prev;
                if (gap > 5) s += (5 - gap) * 50;
                if (cur == prev + 1) s += 200;
            }
            if (cur == 0) s += 50;
            else {
                u32 p = orig[cur - 1], c = orig[cur];
                if (fz_is_lower(p) && fz_is_upper(c)) s += 30;
                if (p == '_' || p == ' ') s += 25;
            }
        }
        *score = s;
    }
    if (rec_match) {
        if (matched && best_score <= *score) return next;
        memcpy(matches, best, sizeof(int) * (size_t)maxm);
        *score = best_score;
        return next;
    }
    return matched ? next : 0;
}

// Un mot sur un texte : nombre de lettres placees (0 = non), *score, positions ajoutees a `mk`.
static int fz_word(const u32 *w, int wl, const u32 *t, int tl, int maxm, int *score, FuzzyMarks *mk) {
    *score = 0;
    int base = s_top;
    int *m = pool_take(maxm);
    int calls = 0, n = 0;
    if (m) n = fz_rec(w, wl, t, 0, tl, score, NULL, m, maxm, 0, &calls);
    if (n && mk)
        for (int i = 0; i < n && mk->n < FUZZY_MARKS; i++) mk->pos[mk->n++] = m[i];
    s_top = base;
    return n;
}

static u32 s_t[FZ_MAXLEN], s_d[FZ_MAXLEN], s_w[FZ_MAXLEN];

// Titre (+ description) pour tous les mots de la requete : totaux du titre et de la description.
// `hit` (peut etre NULL) : bit k = le k-ieme mot de la requete a trouve une correspondance ici.
static int fz_fields(const char *query, const u32 *t, int tl, const u32 *d, int dl,
                     int *ts, int *ds, FuzzyMarks *tm, FuzzyMarks *dm, unsigned *hit) {
    int maxm = tl > dl ? tl : dl, any = 0, k = 0;
    *ts = *ds = 0;
    if (hit) *hit = 0;
    for (const char *q = query; *q; k++) {
        while (*q == ' ') q++;
        const char *e = q;
        while (*e && *e != ' ') e++;
        if (e == q) break;
        int wl = utf8_to_u32(q, (int)(e - q), s_w, FZ_MAXLEN), sc, found = 0;
        if (fz_word(s_w, wl, t, tl, maxm, &sc, tm)) any = found = 1;
        *ts += sc;
        if (fz_word(s_w, wl, d, dl, maxm, &sc, dm)) any = found = 1;
        if (found && hit && k < 32) *hit |= 1u << k;
        float v = (float)sc * 0.75f;               // la description compte pour 3/4
        *ds += (int)(v < 0.0f ? v - 0.5f : v + 0.5f);
        q = e;
    }
    return any;
}

int fuzzy_score_item(const char *query, const char *title, const char *desc, const char *keywords,
                     int *score, FuzzyMarks *tm, FuzzyMarks *dm) {
    if (tm) tm->n = 0;
    if (dm) dm->n = 0;
    *score = 0;
    if (!query || !query[0]) return 0;
    s_top = 0;
    int tl = utf8_to_u32(title ? title : "", (int)strlen(title ? title : ""), s_t, FZ_MAXLEN);
    int dl = utf8_to_u32(desc ? desc : "", (int)strlen(desc ? desc : ""), s_d, FZ_MAXLEN);
    int ts, ds;
    unsigned hit = 0, khit = 0;
    int any = fz_fields(query, s_t, tl, s_d, dl, &ts, &ds, tm, dm, &hit);
    int total = ts + ds;
    // Mots-cles : chacun se note comme un titre, sans description ; ne compte que s'il a servi,
    // et seulement en bien. Un mot-cle est invisible : s'il pouvait faire BAISSER une option
    // (lettres eparpillees, gros ecarts), le classement deviendrait inexplicable a l'ecran.
    for (const char *k = keywords; k && *k; ) {
        const char *e = k;
        while (*e && *e != ',') e++;
        if (e > k) {
            int kl = utf8_to_u32(k, (int)(e - k), s_t, FZ_MAXLEN), kts, kds;
            if (fz_fields(query, s_t, kl, s_d, 0, &kts, &kds, NULL, NULL, &khit) && kts > 0) {
                total += kts; any = 1; hit |= khit;
            }
        }
        k = *e ? e + 1 : e;
    }
    // Requete de PLUSIEURS mots : une option qui les contient tous passe devant une option a qui
    // il en manque, quel que soit l'ecart de score. Un mot absent ne coutait rien : "taille max"
    // classait "Taille de police" (titre court, mot en tete) avant "Recherche de texte : taille
    // maximale". Le bonus par mot trouve depasse tout score atteignable par un mot seul.
    int words = 0;
    for (const char *q = query; *q; ) {
        while (*q == ' ') q++;
        if (!*q) break;
        words++;
        while (*q && *q != ' ') q++;
    }
    if (words > 1 && total > 0) {
        int found = 0;
        for (unsigned h = hit; h; h &= h - 1) found++;
        total += found * FZ_WORD_BONUS;
    }
    *score = total;
    return any;
}

// --- Classement ---
static int rank_cmp(const FuzzyRank *a, const FuzzyRank *b) { return b->score - a->score; }
static void rank_swap(FuzzyRank *a, FuzzyRank *b) { FuzzyRank t = *a; *a = *b; *b = t; }

void fuzzy_rank_sort(FuzzyRank *a, int n) {
    if (n <= 1) return;
    long stk[256], *sp = stk + 2;   // la premiere paire reste au fond : c'est la fin
    long lo = 0, hi = n - 1;
    do {
        if (lo + 10 < hi) {
            long mid = (lo + hi) / 2;
            if (rank_cmp(&a[mid], &a[lo]) < 0) rank_swap(&a[mid], &a[lo]);
            if (rank_cmp(&a[hi], &a[mid]) < 0) {
                rank_swap(&a[hi], &a[mid]);
                if (rank_cmp(&a[mid], &a[lo]) < 0) rank_swap(&a[mid], &a[lo]);
            }
            long i = lo, j = hi + 1;   // pivot : a[lo]
            for (;;) {
                i++;
                while (rank_cmp(&a[i], &a[lo]) < 0 && i != hi) i++;
                j--;
                while (rank_cmp(&a[lo], &a[j]) < 0 && j != lo) j--;
                if (j <= i) break;
                rank_swap(&a[i], &a[j]);
            }
            rank_swap(&a[lo], &a[j]);
            if (sp + 4 > stk + 256) return;   // inatteignable sous ~10^30 elements
            if (mid < j) { sp[0] = lo; sp[1] = j - 1; sp[2] = j + 1; sp[3] = hi; }
            else         { sp[0] = j + 1; sp[1] = hi; sp[2] = lo; sp[3] = j - 1; }
            sp += 4;
        } else {
            for (long k0 = lo + 1; k0 <= hi; k0++)
                for (long k = k0; k > 0 && rank_cmp(&a[k], &a[k - 1]) < 0; k--) rank_swap(&a[k], &a[k - 1]);
        }
        lo = sp[-2]; hi = sp[-1]; sp -= 2;
    } while (sp > stk);
}
