// app/collections.c -- ensembles nommes d'elements. Voir collections.h pour le contrat.

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "collections.h"

#ifndef _WIN32
#define _stricmp strcasecmp
#endif

typedef struct Collection {
    int      id;
    char     name[COL_NAME_MAX];
    unsigned color;        // 0xFFRRGGBB : la couleur de l'etiquette
    char   **items;        // chemins absolus, un bloc par membre
    int      n, cap;
} Collection;

static Collection s_col[COL_MAX];
static int        s_n     = 0;
static int        s_next  = 1;   // numeros jamais reutilises : une adresse "::col:3" qui traine
                                 // dans un historique ne doit pas se mettre a designer une AUTRE
                                 // collection creee apres la suppression de la premiere.

// Douze teintes moyennes, dans l'ordre ou une nouvelle etiquette les prend (cf. pick_color) :
// les premieres sont les plus distinctes entre elles.
const unsigned col_palette[COL_PALETTE_N] = {
    0xFF3B82F6u,   // bleu
    0xFFE5484Du,   // rouge
    0xFF46A758u,   // vert
    0xFFF59E0Bu,   // ambre
    0xFF8E4EC6u,   // violet
    0xFF12A594u,   // sarcelle
    0xFFF76B15u,   // orange
    0xFFD6409Fu,   // rose
    0xFF00A2C7u,   // cyan
    0xFF978365u,   // bronze
    0xFF6E56CFu,   // indigo
    0xFF8B8D98u,   // gris
};

static unsigned s_gen = 1;

// --- Index chemin -> etiquettes ---------------------------------------------------------------
// Table a adressage ouvert, REBATIE a chaque modification : les modifications sont rares (un
// geste de l'utilisateur), les lectures constantes (chaque ligne visible, chaque image). Les cles
// pointent dans les membres eux-memes -- la table ne possede rien, et se rebatit justement des
// qu'un membre change.
typedef struct MaskSlot { const char *path; unsigned h; unsigned long long mask; } MaskSlot;
static MaskSlot *s_idx;
static unsigned  s_idx_cap;   // puissance de 2 ; 0 = pas de table (aucun membre)

static unsigned fold_ch(unsigned c) {
    if (c >= 'A' && c <= 'Z') c += 32;
    if (c == '/') c = '\\';
    return c;
}
static unsigned path_hash(const char *p) {
    unsigned h = 2166136261u;
    for (; *p; p++) { h ^= fold_ch((unsigned char)*p); h *= 16777619u; }
    return h;
}
static int path_eq(const char *a, const char *b);

static void idx_rebuild(void) {
    s_gen++;
    int total = 0;
    for (int i = 0; i < s_n; i++) total += s_col[i].n;
    unsigned cap = 0;
    if (total > 0) { cap = 64; while (cap < (unsigned)total * 2u) cap <<= 1; }
    if (cap != s_idx_cap) {
        free(s_idx);
        s_idx = cap ? (MaskSlot *)calloc(cap, sizeof(MaskSlot)) : NULL;
        s_idx_cap = s_idx ? cap : 0;
    } else if (s_idx) memset(s_idx, 0, cap * sizeof(MaskSlot));
    if (!s_idx_cap) return;
    for (int i = 0; i < s_n; i++) {
        for (int k = 0; k < s_col[i].n; k++) {
            const char *p = s_col[i].items[k];
            unsigned h = path_hash(p), j = h & (s_idx_cap - 1);
            while (s_idx[j].path && !(s_idx[j].h == h && path_eq(s_idx[j].path, p))) j = (j + 1) & (s_idx_cap - 1);
            if (!s_idx[j].path) { s_idx[j].path = p; s_idx[j].h = h; }
            s_idx[j].mask |= 1ull << i;
        }
    }
}

unsigned long long col_mask_of(const char *path) {
    if (!s_idx_cap || !path || !path[0]) return 0;
    unsigned h = path_hash(path), j = h & (s_idx_cap - 1);
    while (s_idx[j].path) {
        if (s_idx[j].h == h && path_eq(s_idx[j].path, path)) return s_idx[j].mask;
        j = (j + 1) & (s_idx_cap - 1);
    }
    return 0;
}

unsigned col_generation(void) { return s_gen; }

// Couleur d'une nouvelle etiquette : la premiere de la palette que personne ne porte encore ;
// toutes prises, on recommence au rang suivant -- deux voisines ne se ressemblent pas.
static unsigned pick_color(void) {
    for (int c = 0; c < COL_PALETTE_N; c++) {
        int used = 0;
        for (int i = 0; i < s_n && !used; i++) if (s_col[i].color == col_palette[c]) used = 1;
        if (!used) return col_palette[c];
    }
    return col_palette[s_n % COL_PALETTE_N];
}

int col_count(void) { return s_n; }

int col_id_at(int idx) { return (idx >= 0 && idx < s_n) ? s_col[idx].id : -1; }

int col_index(int id) {
    for (int i = 0; i < s_n; i++) if (s_col[i].id == id) return i;
    return -1;
}

const char *col_name(int id) {
    int i = col_index(id);
    return (i >= 0) ? s_col[i].name : "";
}

int col_create(const char *name) {
    if (s_n >= COL_MAX) return -1;
    Collection *c = &s_col[s_n];
    c->id = s_next++;
    snprintf(c->name, sizeof(c->name), "%s", (name && name[0]) ? name : "");
    c->color = pick_color();
    c->items = NULL; c->n = 0; c->cap = 0;
    s_n++;
    idx_rebuild();
    return c->id;
}

unsigned col_color(int id) {
    int i = col_index(id);
    return (i >= 0) ? s_col[i].color : 0;
}

void col_set_color(int id, unsigned argb) {
    int i = col_index(id);
    if (i < 0 || !argb) return;
    s_col[i].color = 0xFF000000u | argb;
}

// Nom de requete : casse indifferente, et '_' tient lieu d'espace ("tag:Client_A" pour "Client A").
static int name_eq(const char *name, const char *q) {
    for (;; name++, q++) {
        unsigned a = (unsigned char)*name, b = (unsigned char)*q;
        if (a >= 'A' && a <= 'Z') a += 32;
        if (b >= 'A' && b <= 'Z') b += 32;
        if (a == '_') a = ' ';
        if (b == '_') b = ' ';
        if (a != b) return 0;
        if (!a) return 1;
    }
}

int col_find_name(const char *name) {
    if (!name || !name[0]) return -1;
    for (int i = 0; i < s_n; i++) if (name_eq(s_col[i].name, name)) return s_col[i].id;
    return -1;
}

void col_set_name(int id, const char *name) {
    int i = col_index(id);
    if (i < 0 || !name) return;
    snprintf(s_col[i].name, sizeof(s_col[i].name), "%s", name);
}

static void col_free_items(Collection *c) {
    for (int k = 0; k < c->n; k++) free(c->items[k]);
    free(c->items);
    c->items = NULL; c->n = 0; c->cap = 0;
}

void col_delete(int id) {
    int i = col_index(id);
    if (i < 0) return;
    col_free_items(&s_col[i]);
    // Tassement : l'ORDRE des collections est celui que voit l'utilisateur dans le panneau.
    // Echanger avec la derniere irait plus vite et melangerait sa liste sous ses yeux.
    for (int k = i; k < s_n - 1; k++) s_col[k] = s_col[k + 1];
    s_n--;
    idx_rebuild();   // les rangs suivants ont glisse d'un cran : les bits avec eux
}

int col_item_count(int id) {
    int i = col_index(id);
    return (i >= 0) ? s_col[i].n : 0;
}

const char *col_item(int id, int k) {
    int i = col_index(id);
    if (i < 0 || k < 0 || k >= s_col[i].n) return NULL;
    return s_col[i].items[k];
}

// Comparaison de chemins a la mode Windows : la casse ne distingue pas deux fichiers, et les
// deux barres obliques designent le meme separateur.
static int path_eq(const char *a, const char *b) {
    for (;; a++, b++) {
        unsigned ca = (unsigned char)*a, cb = (unsigned char)*b;
        if (ca >= 'A' && ca <= 'Z') ca += 32;
        if (cb >= 'A' && cb <= 'Z') cb += 32;
        if (ca == '/') ca = '\\';
        if (cb == '/') cb = '\\';
        if (ca != cb) return 0;
        if (!ca) return 1;
    }
}

static int col_find_item(const Collection *c, const char *path) {
    for (int k = 0; k < c->n; k++) if (path_eq(c->items[k], path)) return k;
    return -1;
}

int col_contains(int id, const char *path) {
    int i = col_index(id);
    if (i < 0 || !path || !path[0]) return 0;
    return col_find_item(&s_col[i], path) >= 0;
}

int col_add(int id, const char *path) {
    int i = col_index(id);
    if (i < 0 || !path || !path[0]) return 0;
    Collection *c = &s_col[i];
    if (col_find_item(c, path) >= 0) return 0;    // deja range : ajouter deux fois ne veut rien dire
    if (c->n == c->cap) {
        int nc = c->cap ? c->cap * 2 : 8;
        char **nx = (char **)realloc(c->items, (size_t)nc * sizeof(char *));
        if (!nx) return 0;
        c->items = nx; c->cap = nc;
    }
    size_t len = strlen(path) + 1;
    char *cp = (char *)malloc(len);
    if (!cp) return 0;
    memcpy(cp, path, len);
    c->items[c->n++] = cp;
    idx_rebuild();
    return 1;
}

int col_remove(int id, const char *path) {
    int i = col_index(id);
    if (i < 0 || !path || !path[0]) return 0;
    Collection *c = &s_col[i];
    int k = col_find_item(c, path);
    if (k < 0) return 0;
    free(c->items[k]);
    // Tassement, pour la meme raison qu'a la suppression d'une collection : l'ordre des membres
    // est celui que l'utilisateur a compose en les deposant.
    for (int j = k; j < c->n - 1; j++) c->items[j] = c->items[j + 1];
    c->n--;
    idx_rebuild();
    return 1;
}

int col_toggle(int id, const char *const *paths, int n) {
    if (col_index(id) < 0 || !paths || n <= 0) return 0;
    int all = 1;
    for (int i = 0; i < n && all; i++) if (paths[i] && paths[i][0] && !col_contains(id, paths[i])) all = 0;
    int done = 0;
    for (int i = 0; i < n; i++) {
        if (!paths[i] || !paths[i][0]) continue;
        done |= all ? col_remove(id, paths[i]) : col_add(id, paths[i]);
    }
    return done ? (all ? -1 : 1) : 0;
}

int col_membership(const char *path) {
    if (!path || !path[0]) return 0;
    int k = 0;
    for (int i = 0; i < s_n; i++) if (col_find_item(&s_col[i], path) >= 0) k++;
    return k;
}

void collections_path_renamed(const char *old_path, const char *new_path) {
    if (!old_path || !new_path || !old_path[0] || !new_path[0]) return;
    size_t len = strlen(new_path) + 1;
    for (int i = 0; i < s_n; i++) {
        Collection *c = &s_col[i];
        int k = col_find_item(c, old_path);
        if (k < 0) continue;
        // Le nouveau nom est peut-etre DEJA range ici : renommer "a" en "b" alors que "b" y est
        // deja ne doit pas laisser deux lignes pour un seul fichier.
        if (col_find_item(c, new_path) >= 0) { col_remove(c->id, old_path); continue; }
        char *cp = (char *)malloc(len);
        if (!cp) continue;
        memcpy(cp, new_path, len);
        free(c->items[k]);
        c->items[k] = cp;
    }
    idx_rebuild();   // les cles pointaient sur les anciennes chaines
}

void collections_free_all(void) {
    for (int i = 0; i < s_n; i++) col_free_items(&s_col[i]);
    s_n = 0;
    idx_rebuild();
}

void col_path_for(int id, char *out, int cap) {
    if (!out || cap <= 0) return;
    snprintf(out, (size_t)cap, COL_PATH_PREFIX "%d", id);
}

int col_path_id(const char *path) {
    if (!path) return -1;
    size_t pl = strlen(COL_PATH_PREFIX);
    if (strncmp(path, COL_PATH_PREFIX, pl) != 0) return -1;
    const char *d = path + pl;
    if (!*d) return -1;
    int v = 0;
    for (; *d; d++) {
        if (*d < '0' || *d > '9') return -1;
        v = v * 10 + (*d - '0');
    }
    return v;
}

// --- Chargement : appele par settings.c, qui seul lit le JSON. -------------------------------
// La table est reconstruite telle qu'elle a ete ecrite, NUMEROS COMPRIS : ce sont eux que les
// onglets et l'historique enregistres designent.
void col_load_add(int id, const char *name, unsigned argb) {
    if (s_n >= COL_MAX || id <= 0) return;
    if (col_index(id) >= 0) return;
    // Une collection enregistree avant les couleurs n'en a pas : elle prend la suivante libre,
    // comme une etiquette neuve.
    unsigned color = argb ? (0xFF000000u | argb) : pick_color();
    Collection *c = &s_col[s_n];
    c->id = id;
    snprintf(c->name, sizeof(c->name), "%s", name ? name : "");
    c->color = color;
    c->items = NULL; c->n = 0; c->cap = 0;
    s_n++;
    if (id >= s_next) s_next = id + 1;
    idx_rebuild();
}
