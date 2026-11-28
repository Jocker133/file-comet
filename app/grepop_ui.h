#ifndef GREPOP_UI_H
#define GREPOP_UI_H

// RECHERCHE DANS LE CONTENU : le DESSIN du popup (app/grepop_ui.c). L'etat vivant et le modele
// sont dans grepop.h ; ici, l'etat propre au dessin que la procedure de fenetre lit aussi
// (molette, glisser, curseur de la souris, raccourcis).

#include "grepop.h"
#include "scroll.h"
#include "dropdown.h"
#include "theme.h"

// --- Etat du dessin lu par la procedure de fenetre ---
extern ScrollView g_grepop_sv;             // barre des resultats
extern ScrollView g_grepop_pv_sv;          // barre verticale de l'apercu
extern ScrollView g_grepop_pv_hsv;         // ... et horizontale
extern float      g_grepop_pv_y, g_grepop_pv_h;   // rect de l'apercu (molette)
extern DropList   g_grepop_hist_dl;        // liste de l'historique
extern int        g_grepop_split_drag;     // separateur liste / apercu saisi
extern int        g_grepop_ps_drag;        // selection en cours dans l'apercu (glisser)
extern int        g_grepop_nclick;         // rang du dernier appui dans sa rafale (3 = triple-clic)
extern int        g_grepop_pf_go;          // recherche dans l'apercu : +1 suivante, -1 precedente, 2 = depuis la selection
extern int        g_grepop_tocol_req;      // Ctrl+Entree : ranger les fichiers trouves dans une collection
extern int        g_grepop_browse_req;     // "Choisir un dossier" clique : fenetre ouverte apres l'image

// --- Fonctions ---
int  draw_grepop(const Theme *th, int w, int h);   // le popup ; renvoie le nombre de formes
int  grepop_split_at(int x, int y);        // (x, y) sur le separateur liste / apercu ?
void grepop_hist_toggle(void);             // deroule / replie l'historique
void grepop_root_commit(void);             // Entree dans le champ du dossier de la recherche
void grepop_ps_select_all(void);           // Ctrl+A dans l'apercu
void grepop_ps_copy(HWND hwnd);            // Ctrl+C dans l'apercu
void grepop_pf_show(void);                 // Ctrl+F : ouvre la recherche dans l'apercu

#endif
