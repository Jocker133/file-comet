#ifndef CTXEDIT_H
#define CTXEDIT_H

// EDITEUR DU MENU D'UN ELEMENT : une carte au centre, la disposition a gauche (barre d'icones,
// menu, sous-menu "Plus"), un apercu a droite qui suit chaque changement. On glisse une entree
// pour la deplacer, la case l'affiche ou la masque, la croix d'un separateur le retire.
//
// On travaille sur une COPIE de la disposition : "Enregistrer" la met en vigueur, "Annuler" et
// Echap la jettent. Un clic a cote de la carte ne ferme rien tant qu'un changement est en cours.
//
// Tout s'appelle du thread UI, dans la frame (mode immediat).

#include <windows.h>
#include "theme.h"

extern int g_cme_open;                 // la carte est ouverte (table des popups)

void ctxedit_open(void);
// Dessin + souris. Dessine dans la bande petite police (g_small_arena), comme les Options.
void ctxedit_draw(const Theme *th, int w, int h);
int  ctxedit_key(unsigned vk);         // 1 = pris (toutes les touches le sont, carte ouverte)
int  ctxedit_char(unsigned c);
void ctxedit_wheel(int delta);
int  ctxedit_over(void);               // souris sur la carte
int  ctxedit_dragging(void);           // un glisser est en cours (garder la souris capturee)
// Fermeture demandee de l'EXTERIEUR (clic a cote) : refusee si la disposition a change.
void ctxedit_close_request(void);

#endif // CTXEDIT_H
