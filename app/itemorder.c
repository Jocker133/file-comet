#include "itemorder.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// Un dossier range : les noms concatenes dans `blob` (separes par des NUL), et leurs offsets.
// Deux allocations par dossier plutot qu'une par nom -- l'ordre se lit et se reecrit en entier,
// jamais nom par nom.
typedef struct {
    char  dir[1024];
    char *blob;
    int  *off;
    int   n;
} DirOrder;

static DirOrder g_ord[ITEMORDER_MAX_DIRS];
static int      g_ord_n;

// Comparaison de chemins facon Windows : casse repliee, separateurs equivalents, barre finale
// indifferente ("C:\test" et "c:/test/" sont le meme dossier).
static int dir_eq(const char *a, const char *b) {
    size_t la = strlen(a), lb = strlen(b);
    while (la > 1 && (a[la - 1] == '\\' || a[la - 1] == '/')) la--;
    while (lb > 1 && (b[lb - 1] == '\\' || b[lb - 1] == '/')) lb--;
    if (la != lb) return 0;
    for (size_t i = 0; i < la; i++) {
        unsigned ca = (unsigned char)a[i], cb = (unsigned char)b[i];
        if (ca >= 'A' && ca <= 'Z') ca += 32;
        if (cb >= 'A' && cb <= 'Z') cb += 32;
        if (ca == '/') ca = '\\';
        if (cb == '/') cb = '\\';
        if (ca != cb) return 0;
    }
    return 1;
}

// Comparaison de NOMS d'entrees : casse repliee seulement (un nom ne contient pas de separateur).
// Definies ici parce que le rangement, l'elagage et le tri s'en servent tous les trois.
static unsigned name_hash(const char *s) {
    unsigned h = 2166136261u;
    for (; *s; s++) {
        unsigned c = (unsigned char)*s;
        if (c >= 'A' && c <= 'Z') c += 32;
        h = (h ^ c) * 16777619u;
    }
    return h;
}
static int name_eq(const char *a, const char *b) {
    for (;; a++, b++) {
        unsigned ca = (unsigned char)*a, cb = (unsigned char)*b;
        if (ca >= 'A' && ca <= 'Z') ca += 32;
        if (cb >= 'A' && cb <= 'Z') cb += 32;
        if (ca != cb) return 0;
        if (!ca) return 1;
    }
}

static int ord_find(const char *dir) {
    if (!dir || !dir[0]) return -1;
    for (int i = 0; i < g_ord_n; i++)
        if (dir_eq(g_ord[i].dir, dir)) return i;
    return -1;
}

static void ord_free(int i) {
    free(g_ord[i].blob); free(g_ord[i].off);
    g_ord[i].blob = NULL; g_ord[i].off = NULL; g_ord[i].n = 0;
}

int itemorder_has(const char *dir) { return ord_find(dir) >= 0; }

void itemorder_clear(const char *dir) {
    int i = ord_find(dir);
    if (i < 0) return;
    ord_free(i);
    g_ord[i] = g_ord[--g_ord_n];          // trou comble par la derniere : l'ordre des dossiers
    memset(&g_ord[g_ord_n], 0, sizeof(g_ord[0]));   // entre eux n'a aucun sens
}

void itemorder_set(const char *dir, const char *const *names, int n) {
    if (!dir || !dir[0]) return;
    if (n <= 0) { itemorder_clear(dir); return; }

    size_t total = 0;
    for (int i = 0; i < n; i++) total += strlen(names[i]) + 1;
    char *blob = (char *)malloc(total);
    int  *off  = (int *)malloc(sizeof(int) * (size_t)n);
    if (!blob || !off) { free(blob); free(off); return; }
    size_t w = 0;
    for (int i = 0; i < n; i++) {
        off[i] = (int)w;
        size_t l = strlen(names[i]) + 1;
        memcpy(blob + w, names[i], l);
        w += l;
    }

    int i = ord_find(dir);
    if (i < 0) {
        if (g_ord_n >= ITEMORDER_MAX_DIRS) { free(blob); free(off); return; }
        i = g_ord_n++;
        snprintf(g_ord[i].dir, sizeof(g_ord[i].dir), "%s", dir);
    } else {
        ord_free(i);
    }
    g_ord[i].blob = blob; g_ord[i].off = off; g_ord[i].n = n;
}

// Reecrit l'ordre de `dir` a partir de pointeurs qui visent le blob COURANT. C'est licite parce
// qu'itemorder_set alloue et recopie AVANT de liberer l'ancien blob -- invariant load-bearing,
// les deux appelants ci-dessous en dependent.
static void ord_rewrite(int oi, const char **names, int n) {
    char dir[1024];
    snprintf(dir, sizeof(dir), "%s", g_ord[oi].dir);
    itemorder_set(dir, names, n);
}

void itemorder_rename(const char *dir, const char *old_name, const char *new_name) {
    int oi = ord_find(dir);
    if (oi < 0 || !old_name || !new_name || !new_name[0]) return;
    const DirOrder *o = &g_ord[oi];
    const char **names = (const char **)malloc(sizeof(char *) * (size_t)o->n);
    if (!names) return;
    int hit = 0;
    for (int k = 0; k < o->n; k++) {
        const char *nm = o->blob + o->off[k];
        if (!hit && name_eq(nm, old_name)) { names[k] = new_name; hit = 1; }
        else                                names[k] = nm;
    }
    if (hit) ord_rewrite(oi, names, o->n);
    free(names);
}

int itemorder_prune(const char *dir, const char *const *names, int n) {
    int oi = ord_find(dir);
    if (oi < 0) return 0;   // rien de range ici : l'elagage ne coute rien sur les autres dossiers
    const DirOrder *o = &g_ord[oi];

    int cap = 8;
    while (cap < (n > 0 ? n * 2 : 2)) cap <<= 1;
    const char **set = (const char **)calloc((size_t)cap, sizeof(char *));
    const char **keep = (const char **)malloc(sizeof(char *) * (size_t)(o->n > 0 ? o->n : 1));
    if (!set || !keep) { free(keep); free(set); return 0; }
    unsigned mask = (unsigned)cap - 1;
    for (int k = 0; k < n; k++) {
        unsigned h = name_hash(names[k]) & mask;
        while (set[h]) h = (h + 1) & mask;
        set[h] = names[k];
    }

    int w = 0;
    for (int k = 0; k < o->n; k++) {
        const char *nm = o->blob + o->off[k];
        for (unsigned h = name_hash(nm) & mask; set[h]; h = (h + 1) & mask)
            if (name_eq(set[h], nm)) { keep[w++] = nm; break; }
    }
    int removed = o->n - w;
    if (removed > 0) {
        if (w > 0) ord_rewrite(oi, keep, w);
        else       itemorder_clear(dir);   // plus rien de ce qui etait range : l'ordre n'a plus d'objet
    }
    free(keep); free(set);
    return removed;
}

int         itemorder_dirs(void)             { return g_ord_n; }
const char *itemorder_dir_at(int i)          { return (i >= 0 && i < g_ord_n) ? g_ord[i].dir : NULL; }
int         itemorder_count_at(int i)        { return (i >= 0 && i < g_ord_n) ? g_ord[i].n : 0; }
const char *itemorder_name_at(int i, int k) {
    if (i < 0 || i >= g_ord_n || k < 0 || k >= g_ord[i].n) return NULL;
    return g_ord[i].blob + g_ord[i].off[k];
}

// --- Tri ---

// Table nom -> rang, adressage ouvert, construite le temps d'un tri. Sans elle, retrouver le rang
// de chaque entree serait un parcours de la liste rangee -- soit n^2 sur un gros dossier.
typedef struct { const char *name; int rank; } RankSlot;

static int  g_rank_mask;
static RankSlot *g_rank;

static int rank_of(const char *name) {
    unsigned i = name_hash(name) & (unsigned)g_rank_mask;
    for (;;) {
        if (!g_rank[i].name) return -1;
        if (name_eq(g_rank[i].name, name)) return g_rank[i].rank;
        i = (i + 1) & (unsigned)g_rank_mask;
    }
}

void itemorder_sort(const char *dir, const FileList *list, int *indices, int count,
                    SortCol fallback_col, int fallback_desc) {
    int oi = ord_find(dir);
    if (oi < 0 || count <= 0) return;
    const DirOrder *o = &g_ord[oi];

    int cap = 8;
    while (cap < o->n * 2) cap <<= 1;
    g_rank = (RankSlot *)calloc((size_t)cap, sizeof(RankSlot));
    int *byrank = (int *)malloc(sizeof(int) * (size_t)(o->n > 0 ? o->n : 1));
    int *tail   = (int *)malloc(sizeof(int) * (size_t)count);
    if (!g_rank || !byrank || !tail) { free(tail); free(byrank); free(g_rank); g_rank = NULL; return; }

    g_rank_mask = cap - 1;
    for (int k = 0; k < o->n; k++) {
        const char *nm = o->blob + o->off[k];
        unsigned i = name_hash(nm) & (unsigned)g_rank_mask;
        while (g_rank[i].name) {
            if (name_eq(g_rank[i].name, nm)) break;   // doublon (fichier de reglages edite a la main)
            i = (i + 1) & (unsigned)g_rank_mask;
        }
        if (!g_rank[i].name) { g_rank[i].name = nm; g_rank[i].rank = k; }
    }

    // Aucun tri a faire : l'ordre range EST le resultat. On range chaque entree a son rang, puis
    // on relit les rangs dans l'ordre -- les rangs absents (fichiers effaces) se sautent d'eux-memes.
    for (int k = 0; k < o->n; k++) byrank[k] = -1;
    int nt = 0;
    for (int i = 0; i < count; i++) {
        int e = indices[i];
        int r = rank_of(list->entries[e].name);
        if (r >= 0) byrank[r] = e;
        else        tail[nt++] = e;
    }
    int w = 0;
    for (int k = 0; k < o->n; k++) if (byrank[k] >= 0) indices[w++] = byrank[k];
    for (int k = 0; k < nt; k++) indices[w++] = tail[k];
    // La queue (les nouveaux venus) se range selon le tri normal du panneau.
    if (nt > 1) files_sort_indices(list, indices + (count - nt), nt, fallback_col, fallback_desc);

    free(tail); free(byrank);
    free(g_rank); g_rank = NULL;
}

// --- Deplacement ---

int itemorder_shift(int *idx, const unsigned char *sel, int n, int dir) {
    if (!idx || !sel || n <= 0 || (dir != -1 && dir != 1)) return 0;

    int moved = 0;
    if (dir > 0) {
        // On descend : les blocs du BAS d'abord, sinon un bloc deja descendu se ferait rattraper
        // par le suivant et deux blocs distincts fusionneraient.
        int i = n - 1;
        while (i >= 0) {
            if (!sel[idx[i]]) { i--; continue; }
            int end = i;                                   // fin du bloc
            while (i >= 0 && sel[idx[i]]) i--;
            int start = i + 1;                             // debut du bloc
            if (end + 1 < n && !sel[idx[end + 1]]) {       // il y a un voisin a enjamber
                int hop = idx[end + 1];
                memmove(&idx[start + 1], &idx[start], sizeof(int) * (size_t)(end - start + 1));
                idx[start] = hop;
                moved = 1;
            }
        }
    } else {
        int i = 0;
        while (i < n) {
            if (!sel[idx[i]]) { i++; continue; }
            int start = i;
            while (i < n && sel[idx[i]]) i++;
            int end = i - 1;
            if (start - 1 >= 0 && !sel[idx[start - 1]]) {
                int hop = idx[start - 1];
                memmove(&idx[start - 1], &idx[start], sizeof(int) * (size_t)(end - start + 1));
                idx[end] = hop;
                moved = 1;
            }
        }
    }
    return moved;
}
