#include "labelcolor.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

const unsigned labelcolor_palette[LABELCOLOR_PALETTE_N] = {
    0xFFE0544F,   // rouge
    0xFFE08A3C,   // orange
    0xFFD9BE3B,   // jaune
    0xFF57B85C,   // vert
    0xFF4E9BE8,   // bleu
    0xFFB07BE0,   // violet
};

typedef struct { char path[1024]; unsigned argb; } LabelSlot;
static LabelSlot g_lc[LABELCOLOR_CAP];
static int       g_lc_n;   // occupation (pour ne jamais saturer la table)

// Empreinte FNV-1a, casse repliee et separateurs normalises : sous Windows "C:\A\b.TXT" et
// "c:/a/B.txt" designent le meme fichier, ils doivent tomber dans le meme seau.
static unsigned lc_hash(const char *s) {
    unsigned h = 2166136261u;
    for (; *s; s++) {
        unsigned c = (unsigned char)*s;
        if (c >= 'A' && c <= 'Z') c += 32;
        if (c == '/') c = '\\';
        h = (h ^ c) * 16777619u;
    }
    return h;
}

static int lc_eq(const char *a, const char *b) {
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

// Emplacement de `path` : celui qui le contient, ou le premier libre de sa sonde.
static int lc_slot(const char *path, int *found) {
    unsigned m = LABELCOLOR_CAP - 1, i = lc_hash(path) & m;
    for (unsigned n = 0; n < LABELCOLOR_CAP; n++) {
        if (!g_lc[i].path[0]) { *found = 0; return (int)i; }
        if (lc_eq(g_lc[i].path, path)) { *found = 1; return (int)i; }
        i = (i + 1) & m;
    }
    *found = 0;
    return -1;   // table pleine (ne peut pas arriver : on s'arrete bien avant)
}

unsigned labelcolor_get(const char *path) {
    if (!path || !path[0] || g_lc_n == 0) return 0;   // rien de pose : pas meme une empreinte
    int found = 0;
    int s = lc_slot(path, &found);
    return (s >= 0 && found) ? g_lc[s].argb : 0;
}

void labelcolor_set(const char *path, unsigned argb) {
    if (!path || !path[0]) return;
    int found = 0;
    int s = lc_slot(path, &found);
    if (s < 0) return;
    if (argb == 0) {
        if (!found) return;
        // Retrait dans une table a adressage ouvert : vider la case couperait la chaine de
        // sondage des entrees suivantes, qui deviendraient introuvables. On REINSERE donc la
        // grappe qui suit.
        g_lc[s].path[0] = 0; g_lc[s].argb = 0; g_lc_n--;
        unsigned m = LABELCOLOR_CAP - 1, i = ((unsigned)s + 1) & m;
        while (g_lc[i].path[0]) {
            LabelSlot tmp = g_lc[i];
            g_lc[i].path[0] = 0; g_lc[i].argb = 0; g_lc_n--;
            labelcolor_set(tmp.path, tmp.argb);
            i = (i + 1) & m;
        }
        return;
    }
    // Marge de securite : au-dela des trois quarts, l'adressage ouvert degenere.
    if (!found && g_lc_n >= (LABELCOLOR_CAP * 3) / 4) return;
    if (!found) { snprintf(g_lc[s].path, sizeof(g_lc[s].path), "%s", path); g_lc_n++; }
    g_lc[s].argb = argb;
}

void labelcolor_rename(const char *old_path, const char *new_path) {
    if (!old_path || !new_path || !old_path[0] || !new_path[0]) return;
    unsigned argb = labelcolor_get(old_path);
    if (!argb) return;
    labelcolor_set(old_path, 0);
    labelcolor_set(new_path, argb);
}

// `path` est-il DIRECTEMENT dans `dir` ? Si oui, renvoie son nom de feuille, sinon NULL. Le test
// porte sur la frontiere de segment : "C:\testX\a" n'est pas dans "C:\test".
static const char *leaf_in_dir(const char *path, const char *dir, size_t dlen) {
    for (size_t i = 0; i < dlen; i++) {
        unsigned ca = (unsigned char)path[i], cb = (unsigned char)dir[i];
        if (!ca) return NULL;
        if (ca >= 'A' && ca <= 'Z') ca += 32;
        if (cb >= 'A' && cb <= 'Z') cb += 32;
        if (ca == '/') ca = '\\';
        if (cb == '/') cb = '\\';
        if (ca != cb) return NULL;
    }
    const char *rest = path + dlen;
    if (*rest == '\\' || *rest == '/') rest++;   // "C:\" porte deja son separateur
    else if (rest != path && path[dlen - 1] != '\\' && path[dlen - 1] != '/') return NULL;
    if (!*rest) return NULL;
    for (const char *p = rest; *p; p++) if (*p == '\\' || *p == '/') return NULL;   // petit-enfant
    return rest;
}

int labelcolor_dir_has(const char *dir) {
    if (!dir || !dir[0] || g_lc_n == 0) return 0;
    size_t dlen = strlen(dir);
    while (dlen > 1 && (dir[dlen - 1] == '\\' || dir[dlen - 1] == '/')) dlen--;
    for (int i = 0; i < LABELCOLOR_CAP; i++)
        if (g_lc[i].path[0] && leaf_in_dir(g_lc[i].path, dir, dlen)) return 1;
    return 0;
}

int labelcolor_prune_dir(const char *dir, const char *const *names, int n) {
    if (!dir || !dir[0] || g_lc_n == 0) return 0;
    size_t dlen = strlen(dir);
    while (dlen > 1 && (dir[dlen - 1] == '\\' || dir[dlen - 1] == '/')) dlen--;

    // Sonde d'abord, sans rien allouer : la plupart des dossiers n'ont aucune couleur posee, et
    // ce cas-la doit rester gratuit -- l'elagage tourne a CHAQUE scan de CHAQUE dossier.
    int nslot = 0;
    for (int i = 0; i < LABELCOLOR_CAP; i++)
        if (g_lc[i].path[0] && leaf_in_dir(g_lc[i].path, dir, dlen)) nslot++;
    if (nslot == 0) return 0;

    // Il y en a : on paie alors un ensemble des noms du listing, pour ne le parcourir qu'une
    // fois quel que soit le nombre de couleurs.
    int cap = 8;
    while (cap < (n > 0 ? n * 2 : 2)) cap <<= 1;
    const char **set = (const char **)calloc((size_t)cap, sizeof(char *));
    char (*doomed)[1024] = (char (*)[1024])malloc(sizeof(char[1024]) * (size_t)nslot);
    if (!set || !doomed) { free(doomed); free(set); return 0; }
    unsigned mask = (unsigned)cap - 1;
    for (int k = 0; k < n; k++) {
        unsigned h = lc_hash(names[k]) & mask;
        while (set[h]) h = (h + 1) & mask;
        set[h] = names[k];
    }

    int nd = 0;
    for (int i = 0; i < LABELCOLOR_CAP; i++) {
        if (!g_lc[i].path[0]) continue;
        const char *lf = leaf_in_dir(g_lc[i].path, dir, dlen);
        if (!lf) continue;
        int found = 0;
        for (unsigned h = lc_hash(lf) & mask; set[h]; h = (h + 1) & mask)
            if (lc_eq(set[h], lf)) { found = 1; break; }
        if (!found) snprintf(doomed[nd++], 1024, "%s", g_lc[i].path);
    }
    // Retrait APRES la collecte : labelcolor_set(0) reinsere la grappe qui suit, donc les
    // emplacements bougent pendant l'operation. On retire par CHEMIN, jamais par emplacement.
    for (int d = 0; d < nd; d++) labelcolor_set(doomed[d], 0);

    free(doomed); free(set);
    return nd;
}

int         labelcolor_slots(void)          { return LABELCOLOR_CAP; }
const char *labelcolor_path_at(int slot)    { return (slot >= 0 && slot < LABELCOLOR_CAP && g_lc[slot].path[0]) ? g_lc[slot].path : NULL; }
unsigned    labelcolor_argb_at(int slot)    { return (slot >= 0 && slot < LABELCOLOR_CAP) ? g_lc[slot].argb : 0; }
