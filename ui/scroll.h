#ifndef SCROLL_H
#define SCROLL_H

// ZONE DEFILANTE : decalage borne, molette, barre (dessin, glisser du curseur, clic sur la
// piste) et "garder visible". Treize listes recopiaient chacune une partie de ce travail, avec
// six largeurs de barre, cinq couleurs, et des barres affichees qu'on ne pouvait pas saisir.
//
// Mode immediat, comme le reste du kit. Le DECALAGE reste a l'application (un float qu'elle
// lit deja partout) ; la ScrollView ne fait que le pointer, avec la geometrie de la frame et
// l'etat du glisser. Chaque frame, dans cet ordre :
//   scroll_layout  -> borne le decalage, place la barre ;
//   scroll_input   -> glisser en cours, clic sur la barre (il consomme g_click) ;
//   ... le contenu, decale de *off, sur la largeur moins scroll_gutter si has_bar ...
//   scroll_draw    -> la barre, par-dessus.
// La molette (scroll_wheel) et la fin du glisser (scroll_release, au relachement du bouton ou a
// la perte de la capture) viennent des messages de l'application.

#include "arena.h"
#include "theme.h"

// Deux roles. PANNEAU : liste qui occupe un panneau (piste visible, barre collee au bord).
// CARTE : liste dans un popup, un menu ou la barre laterale (barre fine, sans piste, en retrait).
typedef struct ScrollStyle {
    float width;        // largeur de la barre (px a 96 dpi)
    float inset;        // retrait depuis le bord droit de la zone, et de chaque cote de la gouttiere
    float pad;          // retrait du curseur dans la barre
    float min_thumb;    // longueur minimale du curseur
    float hit_left;     // la zone de prise deborde de la barre a gauche...
    float hit_right;    // ...et a droite (une barre fine se rate facilement)
    int   track;        // 1 = piste dessinee (Theme.scroll_track)
    int   hot_thumb;    // 1 = seul le survol du CURSEUR l'allume ; 0 = toute la barre
    int   dim_hot;      // 1 = curseur text_faint, text_dim allume ; 0 = text_faint a alpha/alpha_hot
    float alpha, alpha_hot;
} ScrollStyle;

extern const ScrollStyle SCROLL_PANE;
extern const ScrollStyle SCROLL_CARD;

typedef struct ScrollView {
    float *off;                   // decalage (px), possede par l'application
    float  x, y, w, h;            // zone visible ; la barre est contre son bord droit
    float  content;               // longueur du contenu le long de l'axe
    int    has_bar;               // le contenu deborde : barre affichee, gouttiere reservee
    int    horiz;                 // 1 = defilement HORIZONTAL (scroll_layout_h) : barre en bas
    float  bar_x, bar_y;          // abscisse de la barre verticale ; ordonnee de l'horizontale
    float  thumb_y, thumb_h;      // curseur LE LONG DE L'AXE : y/hauteur, ou x/largeur si horiz
    int    hot;                   // survol (ou glisser) : curseur allume
    float  grab;                  // prise dans le curseur au debut du glisser
} ScrollView;

// Pose la zone et la hauteur du contenu, borne *off dans [0, contenu - zone], place la barre.
void  scroll_layout(ScrollView *s, const ScrollStyle *st, float *off,
                    float x, float y, float w, float h, float content_h);
// La meme, a l'HORIZONTALE : la barre court le long du bord BAS de la zone, et l'appelant lui
// reserve scroll_gutter en hauteur (la prise deborde vers le contenu, comme hit_left a droite).
void  scroll_layout_h(ScrollView *s, const ScrollStyle *st, float *off,
                      float x, float y, float w, float h, float content_w);
// Glisser en cours (le decalage suit la souris), ou clic sur la barre : sur le curseur, le
// glisser commence ; sur la piste, une page vers le clic. Renvoie 1 si le clic a ete pris
// (g_click remis a 0 : le contenu dessous ne le recoit pas).
int   scroll_input(ScrollView *s, const ScrollStyle *st);
int   scroll_bar_at(const ScrollView *s, const ScrollStyle *st, float px, float py);
int   scroll_draw(Arena *a, const Theme *th, const ScrollStyle *st, const ScrollView *s,
                  float opacity, float clx, float cly, float clw, float clh, int *cnt);
// Molette : `delta` en multiples de 120 (une encoche), `step` = pixels par encoche.
void  scroll_wheel(ScrollView *s, int delta, float step);
// Largeur a laisser a la barre, quand elle est affichee.
float scroll_gutter(const ScrollStyle *st);
// Decalage minimal qui rend visible la bande [top, top + h] dans une zone de hauteur vh.
float scroll_reveal(float off, float vh, float top, float h);

int   scroll_dragging(void);                   // un glisser est en cours (capturer la souris)
int   scroll_is_dragging(const ScrollView *s);
void  scroll_release(void);                    // fin du glisser

// --- Defilement GLISSE ---
// Page Haut/Bas, Debut, Fin : la liste glisse vers sa nouvelle place au lieu d'y sauter, l'oeil garde
// le fil. `y` reste LA position de la liste, celle que tout le monde lit ; le glissement ne fait que
// la faire avancer (au pixel entier : pas de texte flou en route). Des que quelqu'un d'autre la
// modifie -- molette, barre, changement de dossier --, il s'efface.
typedef struct {
    float pos, to;       // position exacte, arrivee
    float set;           // derniere valeur ecrite dans `y` : differente = quelqu'un l'a changee
    int   on;            // 0 = arrete, 2 = vient de partir, 1 = en cours
} ScrollGlide;
// D'ou calculer un nouveau deplacement : l'arrivee prevue si la liste glisse, sinon `y`.
float scroll_glide_base(const ScrollGlide *g, float y);
// Va vers `target`. `smooth` = 0 : saut, sauf si la liste glisse deja. Un long trajet ne parcourt que
// ses derniers ecrans : le reste ne se lirait pas, et chaque ligne traversee chargerait son icone.
void scroll_glide_to(ScrollGlide *g, float *y, float target, float view_h, int smooth);
// Un pas, une fois par frame, avant de borner `y`.
void scroll_glide_step(ScrollGlide *g, float *y, float content_h, float view_h);

#endif // SCROLL_H
