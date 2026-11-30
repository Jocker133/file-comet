#ifndef GREPOP_UI_H
#define GREPOP_UI_H

// RECHERCHE DANS LE CONTENU : le DESSIN du popup (app/grepop_ui.c). L'etat vivant et le modele
// sont dans grepop.h ; ici, l'etat propre au dessin que la procedure de fenetre lit aussi
// (molette, glisser, curseur de la souris, raccourcis) : il passe par les fonctions ci-dessous.

#include "grepop.h"
#include "scroll.h"
#include "dropdown.h"
#include "theme.h"

// --- Fonctions ---
// Le popup, dans la bande PETITE POLICE (celle des palettes) : rien a compter dans l'arene de frame.
void draw_grepop(const Theme *th, int w, int h);
int  mouse_over_grepop(void);
void grepop_press(int nclick);             // appui dans le popup (rang dans la rafale)
int  grepop_dragging(void);                // un glissement a commence : capturer la souris
void grepop_wheel(int x, int y, int delta, int shift);   // molette (x, y CLIENT du message)
int  grepop_hwheel(int x, int y, int delta);              // molette inclinee ; 1 = prise
void grepop_key(int vk, int ctrl, int shift, HWND hwnd);  // tout le clavier (popup MODAL)
int  grepop_char_eaten(unsigned c);        // 1 = caractere a avaler (Echap, Ctrl+Espace deja traites)
void grepop_char(unsigned c);              // caractere tape : au champ qui a le focus
int  grepop_split_at(int x, int y);        // (x, y) sur le separateur liste / apercu ?
void grepop_hist_toggle(void);             // deroule / replie l'historique
int  grepop_drag_end(void);                // bouton relache ; 1 = un glissement etait en cours
// Curseur de redimensionnement a afficher : 0 = aucun, 1 = haut-bas (apercu sous la liste),
// 2 = gauche-droite (apercu a cote).
int  grepop_split_hot(int x, int y);
int  grepop_take_tocol_req(void);          // Ctrl+Entree : ranger les resultats en collection
int  grepop_take_browse_req(void);         // "Choisir un dossier" clique

#endif
