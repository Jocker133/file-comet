// app/collections.c -- ensembles nommes d'elements. Voir collections.h pour le contrat.

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "collections.h"

#ifndef _WIN32
#define _stricmp strcasecmp
#endif

typedef struct Collection {
    int    id;
    char   name[COL_NAME_MAX];
    char **items;          // chemins absolus, un bloc par membre
    int    n, cap;
} Collection;

static Collection s_col[COL_MAX];
static int        s_n     = 0;
static int        s_next  = 1;   // numeros jamais reutilises : une adresse "::col:3" qui traine
                                 // dans un historique ne doit pas se mettre a designer une AUTRE
                                 // collection creee apres la suppression de la premiere.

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
    c->items = NULL; c->n = 0; c->cap = 0;
    s_n++;
    return c->id;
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
    return 1;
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
}

void collections_free_all(void) {
    for (int i = 0; i < s_n; i++) col_free_items(&s_col[i]);
    s_n = 0;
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
void col_load_add(int id, const char *name) {
    if (s_n >= COL_MAX || id <= 0) return;
    if (col_index(id) >= 0) return;
    Collection *c = &s_col[s_n];
    c->id = id;
    snprintf(c->name, sizeof(c->name), "%s", name ? name : "");
    c->items = NULL; c->n = 0; c->cap = 0;
    s_n++;
    if (id >= s_next) s_next = id + 1;
}
