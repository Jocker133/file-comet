#ifndef SAFERENAME_H
#define SAFERENAME_H

// RENOMMAGE MULTIPLE SECURISE : les noms pris, un par ligne, dans une carte au centre. A gauche
// le nom ACTUEL, a droite le NOUVEAU, qu'on edite comme une ligne de texte ; ce qui change se
// surligne, ce que le disque refuserait se marque en rouge pendant la frappe. Ctrl+Entree ouvre
// un RECAPITULATIF (ancien -> nouveau, lignes changees seulement) : rien ne touche le disque
// avant "Renommer" la-dedans.
//
// Contrairement a F2 (une meme frappe pour tous), chaque nom s'ecrit ici a la main -- le cas des
// noms tous differents ("Plage_aube", "Plage_midi"...). Coller une colonne de noms remplit les
// lignes une a une.
//
// Tout s'appelle du thread UI. La validation passe par rename_lines_commit (fileactions.c) : les
// memes refus et le meme renommage en deux temps que F2.

#include <windows.h>
#include "theme.h"

extern int g_sr_open;                         // la carte est ouverte (table des popups)

// Ouvre la carte sur ces elements (chemins absolus UTF-8). n >= 1.
void saferename_open(const char *const *paths, const int *is_dir, int n);
// Dessin + souris (mode immediat), dans la frame. Renvoie le nombre de formes.
int  saferename_draw(const Theme *th, int w, int h);
// Clavier : 1 = pris (toute touche l'est tant que la carte est ouverte).
int  saferename_key(unsigned vk, int ctrl, int shift, HWND hwnd);
int  saferename_char(unsigned c);
void saferename_wheel(int delta);
int  saferename_over(void);                   // souris sur la carte
// Fermeture demandee de l'EXTERIEUR (clic a cote) : refusee des qu'un nom a change -- un clic de
// travers ne doit pas jeter une saisie. Echap, Annuler et la croix, eux, ferment.
void saferename_close_request(void);

#endif // SAFERENAME_H
