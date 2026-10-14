#ifndef DROPDOWN_H
#define DROPDOWN_H

// LISTE DEROULANTE : un declencheur qui montre la valeur courante, et la liste des valeurs qu'il
// deroule. Les deux sont independants : un declencheur peut derouler autre chose (une liste a
// cocher, par exemple), et l'application decide quand la liste est ouverte.

#include "arena.h"
#include "font.h"
#include "theme.h"
#include "scroll.h"

// --- DECLENCHEUR ---------------------------------------------------------------------------------
// Deux roles, un seul comportement :
//   DROP_PILL : une valeur dans une liste de reglages -- pilule grise, rayon plein ;
//   DROP_BOX  : pose a cote d'autres champs -- meme cadre qu'un champ.
// Survol : fond de survol. Ouvert : bordure accent. Chevron au meme endroit dans les deux.
typedef enum { DROP_PILL, DROP_BOX } DropStyle;

enum { DROP_OPEN = 1,      // la liste est deroulee
       DROP_FAINT = 2,     // le texte est une invite (aucune valeur), pas une valeur
       DROP_INERT = 4 };   // ni survol ni clic (quelque chose le recouvre, ligne indisponible)

// Dessine le declencheur sur (x, y, w, h) : fond, bordure, texte (coupe avant le chevron),
// chevron. `opacity` multiplie tout. Renvoie BTN_HOVERED | BTN_CLICKED (widgets.h) ; le clic
// n'est pas consomme, comme pour button_frame.
int dropdown_button(Arena *a, Font *f, const Theme *th, DropStyle st,
                    float x, float y, float w, float h, const char *text, int flags, float opacity,
                    float clx, float cly, float clw, float clh, int *cnt);
// Largeur qui montre `text` en entier (pilule qui s'ajuste a sa valeur).
float dropdown_fit_w(Font *f, DropStyle st, const char *text);

// --- LISTE DE VALEURS ----------------------------------------------------------------------------
// Une carte sous le declencheur, alignee sur son bord droit, aussi large que lui ou que la plus
// longue valeur ; au-dessus s'il n'y a pas la place dessous. Lignes de menu (menu_row) : la valeur
// COURANTE est allumee, le survol reste discret. Au-dela de 55 % de la hauteur de la fenetre, la
// liste defile (barre CARTE) et s'ouvre centree sur la valeur courante.
typedef struct DropList {
    float      scroll;        // decalage ; < 0 : a caler sur la valeur courante (droplist_open)
    ScrollView sv;
    float      x, y, w, h;    // rect dessine a la derniere frame (molette, survol, clic dehors)
    int        shown;         // dessinee a la derniere frame
} DropList;

enum { DROP_NONE = -1, DROP_CLOSE = -2 };

// A l'ouverture : la liste se calera sur la valeur courante.
void droplist_open(DropList *d);
// Dessine la liste de `n` valeurs (libelle de la valeur i : label(ud, i)) sous le declencheur
// (bx, by, bw, bh), dans une fenetre de W x H. `cur` : valeur courante (-1 : aucune). Un clic
// pendant qu'elle est ouverte est TOUJOURS pris : sur une valeur -> son indice ; ailleurs ->
// DROP_CLOSE (l'appelant referme). Sinon DROP_NONE. Les clics sur la barre de defilement restent
// a la barre.
int droplist(Arena *a, Font *f, const Theme *th, DropList *d,
             float bx, float by, float bw, float bh,
             int n, const char *(*label)(void *ud, int i), void *ud, int cur,
             float opacity, float W, float H, int *cnt);
// La souris est-elle sur la liste dessinee ? (survol bloque dessous, clic "dedans")
int  droplist_over(const DropList *d);
// Molette sur la liste (`delta` en unites WM_MOUSEWHEEL) : 1 si elle l'a prise.
int  droplist_wheel(DropList *d, int delta);
// La liste n'est plus dessinee (fermeture) : plus de survol ni de molette.
void droplist_close(DropList *d);

#endif // DROPDOWN_H
