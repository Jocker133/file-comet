#ifndef TABSW_H
#define TABSW_H

#include "app.h"       // MAX_TABS, Pane
#include "theme.h"     // Theme
#include "editfield.h" // EditField (curseur + selection du champ de recherche)
#include "tabs.h"      // TAB_CLOSED_MAX, onglets fermes recemment

// Popup SELECTEUR D'ONGLET (4e bouton en haut a droite) : champ de recherche + liste de TOUS les
// onglets ouverts, avec activation au clic/Entree. L'etat est POSSEDE par tabsw.c et expose en
// `extern` ici pour que le routage d'evenements (WM_* dans main.c) puisse le lire/ecrire, comme tfpop.
extern int      g_tabsw_open;           // popup ouvert ?
extern char     g_tabsw_query[128];     // champ de recherche (le buffer ; l'edition vit dans g_tabsw_ef)
extern EditField g_tabsw_ef;            // curseur + selection + glissement du champ de recherche
extern int      g_tabsw_sel;            // ligne selectionnee (liste filtree)
extern int      g_tabsw_count;          // nb de lignes AFFICHEES, donc selectionnables (pose a la frame)
// Ligne r -> onglet : >= 0 = indice (pool) d'un onglet ouvert ; < 0 = onglet FERME recemment
// numero -(code + 1) de tab_closed_at (0 = le plus recent). Ordre affiche.
extern int      g_tabsw_idx[MAX_TABS + TAB_CLOSED_MAX];
extern float    g_tabsw_clrx0, g_tabsw_clrx1;       // plage X de la croix (efface / ferme)
extern float    g_tabsw_textx, g_tabsw_fy0, g_tabsw_fy1;   // origine X du texte + bornes Y du champ
extern float    g_tabsw_listy, g_tabsw_rowh;        // y 1re ligne + hauteur de ligne (hit-test clic)

int  mouse_over_tabsw(void);         // la souris est-elle sur le popup ?
void tabsw_activate(int code);       // bascule sur l'onglet (ou rouvre le ferme) `code` + ferme le popup
int  tabsw_row_at(float y);          // ligne affichee sous l'ordonnee y, -1 si aucune (en-tete, vide)

// Dessine le popup (petite police). `right_x` = bord droit voulu (aligne sur la pastille du chevron).
void tabsw_draw(const Theme *th, int w, int h, float right_x);

#endif // TABSW_H
