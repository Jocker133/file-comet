#ifndef WIDGETS_H
#define WIDGETS_H

// Widgets de dessin immediate-mode de plus haut niveau que les primitives de ui.c (push_rect...).
// Ils emettent des Shapes dans une arene et, pour certains, lisent l'etat de frame (souris) pour
// le survol/clic. Le rendu reste immediate : aucun widget persistant. Extrait de main.c.

#include "arena.h"
#include "theme.h"
#include "font.h"    // Font (police de la coche)   // Theme, Color

// Bouton de barre d'outils (fond au survol + glyphe centre). Ajoute ses shapes a *pcount,
// renvoie 1 s'il est clique cette frame (seulement si `enabled`). clx..clh = rect de clip.
int toolbar_button(const Theme *th, float x, float y, float bw, float bh,
                   unsigned int icon_cp, int enabled,
                   float clx, float cly, float clw, float clh, int *pcount);

// Case a cocher de cote `sz` : cochee -> fond accent + coche ; sinon -> anneau fin. Renvoie le nb de shapes.
// `f` : police d'ou vient le glyphe de COCHE. Elle doit etre celle de la PASSE DE RENDU qui
// dessinera la shape (g_font pour le contenu de frame, g_menu_font pour les menus) -- une
// coche prise dans l'autre atlas sort en glyphe arbitraire, les UV ne s'y rapportant pas.
int push_checkbox(Font *f, float x, float y, float sz, int checked, const Theme *th,
                  float clx, float cly, float clw, float clh);

// Tronque `src` (UTF-8) pour tenir dans `maxw` px ; ajoute "..." si coupe. Ecrit dans out (cap octets).
void name_ellide(char *out, int cap, const char *src, float maxw);

// Icone "loupe" (recherche) dessinee a la main (anneau + manche). Renvoie le nb de shapes.
int push_search_icon(Arena *a, float x, float y, float sz, Color c, Color bg,
                     float cx, float cy, float cw, float ch);

// Icone "arborescence" (recherche recursive) dessinee a la main. Renvoie le nb de shapes.
int push_tree_icon(Arena *a, float x, float y, float sz, Color c,
                   float cx, float cy, float cw, float ch);

// Fleche de navigation FINE (tige 2px + tete chevron a 45 deg).
// dir : 0 = gauche, 1 = droite, 2 = haut. (cx, cy) = centre. Renvoie le nb de shapes.
int draw_nav_arrow(Arena *a, float cx, float cy, int dir, Color ink,
                   float clx, float cly, float clw, float clh);

// Croix fine (2 diagonales ~9x9, trait ~1.3px). Renvoie le nb de shapes.
int draw_cross_icon(Arena *a, float cx, float cy, Color ink,
                    float clx, float cly, float clw, float clh);

// Spinner anime "chase dots" (8 points tournants). `tick` = millisecondes. Renvoie le nb de shapes.
int push_spinner(Arena *a, float cx_, float cy_, float radius, Color c, unsigned tick,
                 float clx, float cly, float clw, float clh);

#endif // WIDGETS_H
