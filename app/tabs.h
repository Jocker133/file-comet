#ifndef TABS_H
#define TABS_H

// Onglets + arbre de panneaux (layout). L'UI peut etre scindee en plusieurs panneaux (splits
// horizontaux/verticaux) ; chaque panneau-feuille (NODE_LEAF) porte une barre d'onglets, chaque
// noeud interne (NODE_SPLIT) un separateur deplacable. Les onglets vivent dans un pool a indices
// stables (g_tabs/g_tab_used) ; l'arbre ne stocke que des indices. Ce module = les PRIMITIVES de
// manipulation de l'arbre (creation/fermeture/split/detach/focus) + le hit-testing geometrique.
// node_alloc/node_free/leftmost_leaf/tab_alloc sont declares dans app.h (partages avec settings.c).
// Extrait de main.c dans app/tabs.c. Le rendu de l'arbre (layout_node/emit_node) reste dans main.c.

#include "app.h"   // Pane, PaneNode, SplitDir

void  tab_label(const char *dir, char *out, int cap);   // libelle d'onglet (dernier segment)
// Onglet HOMONYME d'un autre onglet ouvert (meme nom, dossier different) : le plus proche dossier
// parent qui le distingue de tous ("disney" pour ...\disney\app\output face a ...\ups\app\output).
// 1 si une precision existe. tab_label_full = "nom · precision", ou le nom seul.
int   tab_label_hint(int idx, char *hint, int cap);
void  tab_label_full(int idx, char *out, int cap);
// Nom donne a la main, s'il vaut pour le dossier courant de l'onglet ; NULL sinon.
const char *tab_custom_name(int idx);
// Libelle affiche : le nom donne s'il vaut ici, sinon le libelle automatique (tab_label).
void  tab_display_label(int idx, char *out, int cap);
// Pose le nom de l'onglet pour son dossier courant et ses sous-dossiers. Un nom vide, ou egal
// au nom automatique, rend le nom automatique.
void  tab_set_name(int idx, const char *name);
void  tab_free(int idx);                                 // libere un onglet du pool (+ scan/recherche)

PaneNode *leaf_with_tab(PaneNode *n, int tab);           // feuille contenant l'onglet `tab`
PaneNode *leaf_at(PaneNode *n, int mx, int my);          // feuille sous (mx,my)
PaneNode *leaf_strip_at(PaneNode *n, int mx, int my);    // feuille dont la barre d'onglets contient (mx,my)
PaneNode *divider_at(PaneNode *n, int mx, int my);       // split dont le separateur contient (mx,my)

void  focus_leaf_set(PaneNode *leaf);                    // donne le focus a une feuille (recale P/g_active)
PaneNode *leaf_split_into(PaneNode *leaf, SplitDir dir, int new_first, int one_tab); // scinde
void  leaf_close(PaneNode *leaf);                        // ferme un panneau (libere ses onglets)
void  detach_leaf_keep(PaneNode *leaf);                  // sort une feuille de l'arbre sans rien liberer
void  leaf_detach_tab(PaneNode *leaf, int tab);          // retire un onglet d'une feuille sans le liberer

void  focus_split(SplitDir dir);                         // scinde le focus en clonant le dossier courant
// Dossier d'ouverture d'un nouvel onglet selon le reglage (courant / personnel / Ce PC).
void  newtab_start_dir(const char *current, char *out, int cap);
void  leaf_new_tab(PaneNode *leaf);                      // ouvre un nouvel onglet (clone) dans `leaf`
// Ouvre `dir` dans un nouvel onglet de `leaf` SANS y aller : ni l'onglet actif ni le focus ne
// bougent. C'est ce que fait le clic milieu -- le geste sert a mettre de cote, pas a naviguer ;
// basculer dessus ferait perdre sa place dans la liste qu'on est en train de parcourir.
void  leaf_new_tab_bg(PaneNode *leaf, const char *dir);
void  leaf_activate_tab(PaneNode *leaf, int pos);        // active l'onglet `pos` de `leaf`
void  leaf_close_tab(PaneNode *leaf, int pos);           // ferme l'onglet `pos` de `leaf`
Pane *pane_at(int mx, int my);                           // panneau sous la souris (sinon le focus)

#endif // TABS_H
