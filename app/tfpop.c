// app/tfpop.c — filtre par type de fichier + modele du popup. Extrait de main.c (VERBATIM).
// L'input (WndProc) et le rendu (build_frame_ui) restent dans main.c et lisent cet etat via tfpop.h.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string.h>
#include <stdio.h>
#include "tfpop.h"
#include "app.h"
#include "files.h"    // files_type_label
#include "filter.h"   // filter_match

// --- Etat vivant du popup ---
TFType g_tfpop[TFPOP_MAX];     // liste des types (batie a l'ouverture)
int    g_tfpop_n = 0;
int    g_tfpop_open = 0;
int    g_tfpop_pane = -1;      // index d'onglet (g_tabs) auquel le popup est attache
float  g_tfpop_ax = 0, g_tfpop_ay = 0;   // ancre (sous l'entonnoir)
float  g_tfpop_scroll = 0;
char   g_tfpop_search[64] = "";          // champ de saisie du popup
float  g_tfpop_rx = 0, g_tfpop_ry = 0, g_tfpop_rw = 0, g_tfpop_rh = 0;  // rect dessine (molette)
// Edition du champ de recherche du popup : curseur + selection + glissement, via le widget
// partage EditField (voir editfield.h). Le buffer reste g_tfpop_search.
EditField g_tfpop_ef = {0};

// Le libelle `label` est-il dans le set d'inclusion (= coche / affiche) ?
int type_label_shown(Pane *p, const char *label) {
    for (int i = 0; i < p->tfilter_shown_n; i++)
        if (strcmp(p->tfilter_shown[i], label) == 0) return 1;
    return 0;
}
// L'entree `e` doit-elle etre CACHEE ? Set vide = aucun filtre (rien de cache) ; sinon on
// cache tout ce qui n'est PAS dans le set d'inclusion.
int type_is_hidden(Pane *p, const FileEntry *e) {
    if (p->tfilter_shown_n == 0) return 0;
    char lbl[48]; files_type_label(e, lbl, sizeof(lbl));
    return !type_label_shown(p, lbl);
}

// POINT DE PASSAGE UNIQUE de la visibilite d'une entree : filtre par type (ci-dessus) OU
// attributs cache/systeme (reglages "Fichiers caches" / "Fichiers systeme"). Vit ici, a cote de
// type_is_hidden, pour que TOUS les constructeurs de la liste filtree y accedent -- ceux de
// main.c comme reset_view_to_all (fs/scan.c), qui ne filtrait rien du tout et laissait donc
// passer les fichiers caches a chaque navigation.
int entry_attr_hidden(Pane *p, const FileEntry *e) {
    (void)p;
    if (!g_show_hidden && e->is_hidden) return 1;
    if (!g_show_system && e->is_system) return 1;
    return 0;
}

int entry_hidden(Pane *p, const FileEntry *e) {
    if (type_is_hidden(p, e)) return 1;
    return entry_attr_hidden(p, e);
}
// Ajoute (show=1) ou retire (show=0) un libelle de type du set d'inclusion.
void type_label_set_shown(Pane *p, const char *label, int show) {
    int idx = -1;
    for (int i = 0; i < p->tfilter_shown_n; i++)
        if (strcmp(p->tfilter_shown[i], label) == 0) { idx = i; break; }
    if (show) {
        if (idx < 0 && p->tfilter_shown_n < 64)
            snprintf(p->tfilter_shown[p->tfilter_shown_n++], 48, "%s", label);
    } else if (idx >= 0) {
        for (int k = idx; k < p->tfilter_shown_n - 1; k++)
            memcpy(p->tfilter_shown[k], p->tfilter_shown[k + 1], 48);
        p->tfilter_shown_n--;
    }
}
// Vide le filtre par type (au changement de dossier ou "tout decocher").
void tfilter_reset(Pane *p) { p->tfilter_shown_n = 0; }

// === Popup "filtre par type" : helpers (etat global declare plus haut) ===

// Construit la liste des types presents dans le listing NORMAL du pane (libelle, compteur,
// nom representatif pour l'icone), triee par compteur decroissant puis libelle.
void tfpop_build_list(Pane *p) {
    g_tfpop_n = 0;
    for (int i = 0; i < p->files.count; i++) {
        FileEntry *e = &p->files.entries[i];
        char lbl[48]; files_type_label(e, lbl, sizeof(lbl));
        int f = -1;
        for (int k = 0; k < g_tfpop_n; k++) if (strcmp(g_tfpop[k].label, lbl) == 0) { f = k; break; }
        if (f < 0) {
            if (g_tfpop_n >= TFPOP_MAX) continue;
            f = g_tfpop_n++;
            snprintf(g_tfpop[f].label, sizeof(g_tfpop[f].label), "%s", lbl);
            g_tfpop[f].count  = 0;
            g_tfpop[f].is_dir = e->is_dir;
            snprintf(g_tfpop[f].repr, sizeof(g_tfpop[f].repr), "%s", e->name);
        }
        g_tfpop[f].count++;
    }
    for (int a = 1; a < g_tfpop_n; a++) {   // tri par insertion (n petit)
        TFType key = g_tfpop[a];
        int b = a - 1;
        while (b >= 0 && (g_tfpop[b].count < key.count ||
              (g_tfpop[b].count == key.count && strcmp(g_tfpop[b].label, key.label) > 0))) {
            g_tfpop[b + 1] = g_tfpop[b]; b--;
        }
        g_tfpop[b + 1] = key;
    }
}

void tfpop_open(Pane *p, float ax, float ay) {
    g_tfpop_open   = 1;
    g_tfpop_pane   = (int)(p - g_tabs);
    g_tfpop_ax     = ax;
    g_tfpop_ay     = ay;
    g_tfpop_scroll = 0;
    g_tfpop_search[0] = 0;
    ef_reset(&g_tfpop_ef);
    tfpop_build_list(p);
}

// Remplit `vis` avec les indices de g_tfpop dont le libelle matche le champ de recherche.
int tfpop_visible(int *vis, int cap) {
    int n = 0;
    for (int i = 0; i < g_tfpop_n && n < cap; i++)
        if (g_tfpop_search[0] == 0 || filter_match(g_tfpop[i].label, g_tfpop_search))
            vis[n++] = i;
    return n;
}

// Geometrie du popup (clampee a la fenetre w x h), + nb de types visibles.
void tfpop_geom(int w, int h, int *visN, float *px, float *py, float *pw, float *ph) {
    int tmp[TFPOP_MAX];
    int n = tfpop_visible(tmp, TFPOP_MAX);
    if (visN) *visN = n;
    int rows = n < TFPOP_VIS_MAX ? n : TFPOP_VIS_MAX;
    if (rows < 1) rows = 1;
    float width  = TFPOP_W;
    float height = TFPOP_PAD + TFPOP_HDR_H + (float)rows * TFPOP_ROW_H + TFPOP_PAD;
    float x = g_tfpop_ax, y = g_tfpop_ay;
    if (x + width  > (float)w) x = (float)w - width;
    if (y + height > (float)h) y = (float)h - height;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    *px = x; *py = y; *pw = width; *ph = height;
}
