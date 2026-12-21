#ifndef POPUP_H
#define POPUP_H

#include "arena.h"
#include "renderer.h"   // Shape (image gardee a la fermeture)

// COMPORTEMENT COMMUN DES POPUPS : menus, listes deroulantes, palettes, dialogues. Chacun
// recopiait sa facon de se fermer, de bloquer ce qui est dessous et de traiter Echap -- avec
// des variantes qui etaient autant de defauts (deux menus ouverts a la fois, Echap qui fermait
// le popup PUIS agissait derriere, molette qui faisait defiler la liste sous un menu).
//
// L'application DECRIT chaque popup une fois (Popup : son drapeau d'ouverture, son test de
// survol, sa fermeture) et appelle les fonctions ci-dessous depuis ses messages. Le kit en
// deduit la pile des popups ouverts et applique partout les memes regles :
//   - un popup qui s'ouvre ferme les autres ;
//   - clic GAUCHE hors des popups : ferme, et le clic s'arrete la (il ne fait pas deux choses) ;
//     sauf dans la BANDE DE TITRE, ou il passe -- la fenetre se deplace d'un seul geste -- et ne
//     ferme qu'au relachement, si la fenetre n'a pas bouge (c'etait un clic) ;
//   - clic DROIT ou du MILIEU hors des popups : ferme, et le clic agit la ou il tombe ;
//   - Echap qui ferme un popup n'agit pas une seconde fois derriere (le caractere qui suit la
//     touche est avale) ; un popup SIMPLE (petit menu) se ferme a Echap et avale les touches ;
//   - sous un popup, ni survol ni molette ; un popup MODAL les bloque dans toute la fenetre.
// Ce module ne connait ni la fenetre ni le systeme : l'application lui passe ce qu'il faut.

enum { POPUP_MODAL = 1,    // bloque survol et molette dans toute la fenetre (palette, dialogue)
       POPUP_SIMPLE = 2 }; // petit menu : Echap le ferme, toutes les touches sont avalees

typedef struct Popup {
    int  *open;              // drapeau d'ouverture, possede par l'application
    int (*over)(void);       // la souris (g_mouse_x/y) est-elle sur le popup ? (ancres comprises)
    void (*close)(void);     // fermeture propre (liberer, valider...) ; NULL = *open = 0
    int   flags;             // POPUP_MODAL | POPUP_SIMPLE
} Popup;

// Declare un popup (une fois, au demarrage). Le Popup doit vivre aussi longtemps que le kit.
void popup_register(Popup *p);

int  popup_any_open(void);
int  popup_over(void);           // la souris est sur un popup ouvert
int  popup_blocks(void);         // survol et molette bloques ici : sur un popup, ou un modal ouvert
int  popup_modal_open(void);
void popup_close_all(void);
// A appeler une fois par frame : met la pile a jour (ouvertures, exclusion mutuelle).
void popup_sync(void);

// Appui d'un bouton. `button` : 0 gauche, 1 droit, 2 milieu. `in_title` : l'appui tombe dans la
// bande de titre. (win_x, win_y) : position de la fenetre a l'ecran.
enum { POPUP_NONE,       // aucun popup ouvert : l'appui suit son cours
       POPUP_INSIDE,     // l'appui tombe sur un popup : a lui de le traiter
       POPUP_CLOSED,     // l'appui a ferme les popups et s'arrete la
       POPUP_PASS };     // l'appui a ferme (ou fermera) les popups et suit son cours
int  popup_button_down(int button, int in_title, int win_x, int win_y);
// Relachement apres un appui POPUP_PASS dans la bande de titre : ferme les popups ouverts lors
// de l'appui si la fenetre n'a pas bouge. Sans effet sinon ; peut etre appele plusieurs fois.
void popup_title_resolve(int win_x, int win_y);

// Touche enfoncee (code virtuel). Renvoie 1 si un popup SIMPLE au premier plan l'a consommee
// (Echap le ferme). `vk_escape` : le code de la touche Echap sur la plateforme.
int  popup_key_down(unsigned vk, unsigned vk_escape);
// Caractere recu. Renvoie 1 s'il faut l'avaler : le caractere Echap qui suit une touche Echap
// ayant trouve un popup ouvert, ou tout caractere quand un popup SIMPLE est au premier plan.
int  popup_char(unsigned c);

// PLACEMENT : un popup (w, h) qu'on voudrait en (*x, *y), dans une fenetre (win_w, win_h). Il
// recule pour ne deborder ni a droite ni en bas, sans jamais passer la marge (UI_POPUP_MARGIN) a
// gauche ou en haut. S'il ne tient pas SOUS son ancre, il s'ouvre AU-DESSUS : `above_y` = bord
// haut de l'ancre ; < 0 = pas de bascule, il remonte simplement.
void popup_place(float *x, float *y, float w, float h, float win_w, float win_h, float above_y);

// Animation d'OUVERTURE : fondu, et la carte (x, y, w, h) s'agrandit SUR PLACE de 92 a 100 %,
// depuis un point proche de son haut -- c'est surtout son bas qui s'etend. `*t` : progression, a
// remettre a 0 a l'ouverture. Renvoie l'opacite. Meme allure a toute cadence ; instantanee si les
// animations sont coupees. L'agrandissement s'applique APRES le dessin, a tout ce qu'il a emis :
// popup_open_apply(arene, position de l'arene avant le dessin).
float popup_open_anim(float *t, float x, float y, float w, float h);
void  popup_open_apply(Arena *a, size_t mark, int win_w, int win_h);
// Agrandit (facteur `s`, centre (ox, oy)) les formes [first, first + n) : rectangles, coins, ombres,
// decoupes, segments. Ce qui n'est pas une geometrie (coordonnees de vignette) n'est pas touche.
void  shapes_scale(Shape *first, int n, float s, float ox, float oy);

// FERMETURE : le popup est ferme tout de suite (clavier et souris repassent dessous), et sa
// derniere image s'efface en fondu par-dessus. A appeler a CHAQUE frame juste apres son dessin :
// `mark` = position de l'arene avant celui-ci. S'il a emis quelque chose, on en garde copie ; s'il
// n'emet plus rien, on rejoue la copie. `stamp` : numero de l'atlas de la police -- vide entre-temps,
// la copie viserait d'autres lettres, elle est jetee ; de meme si la fenetre change de taille.
typedef struct {
    Shape   *s;
    int      n, cap;
    float    t;          // opacite restante (1 -> 0)
    int      w, h;
    unsigned stamp;
} PopupGhost;
void popup_ghost(PopupGhost *g, Arena *a, size_t mark, int w, int h, unsigned stamp);

#endif // POPUP_H
