#ifndef WEBUI_H
#define WEBUI_H

// VERSION WEB de l'interface : une seconde presentation, a cote de l'explorateur de fichiers
// (le design d'origine), et non a sa place. On passe de l'une a l'autre par un bouton qui porte
// le nom de l'AUTRE design, au meme endroit dans les deux : en haut a droite, juste avant les
// boutons de la fenetre.
//
// Ce que la version web change : une barre d'application en haut de la fenetre (logo, grande
// recherche, Nouveau / Diviser / Options), une palette a elle (claire ou sombre selon le theme
// choisi), des lignes plus hautes et une liste posee dans une carte. Les onglets, les panneaux
// divises, l'inspecteur et le reste restent ceux de l'explorateur.

#include "theme.h"

extern int g_web_ui;   // 0 = explorateur de fichiers, 1 = version web (persiste : "ui_web")

// Hauteur de la barre d'application (0 dans l'explorateur de fichiers).
float webui_bar_h(void);
// Hauteur de la BANDE DU HAUT de la fenetre : celle qui porte les boutons de fenetre et le
// burger, qu'on saisit pour deplacer la fenetre. La rangee d'onglets dans l'explorateur, la
// barre d'application dans la version web.
float top_band_h(void);

// Palette de la version web, claire ou sombre selon le theme choisi dans les Options (la
// luminance de son panneau).
const Theme *webui_theme(const Theme *base);

// Barre d'application : dessinee entre x0 (apres le burger et la bascule de barre laterale) et
// x1 (avant le bouton d'historique). Renvoie le nombre de formes posees dans l'arene de frame.
int  webui_draw_bar(const Theme *th, int w, int h, float x0, float x1);
enum { WEBHIT_NONE = 0, WEBHIT_SEARCH, WEBHIT_NEW, WEBHIT_SPLIT, WEBHIT_OPTIONS, WEBHIT_SWITCH };
int  webui_bar_hit(float x, float y);   // ce qu'il y a sous (x, y) dans la barre (WEBHIT_*)

// Menu du bouton "Nouveau" : une carte deroulante a la maniere d'un site (grandes lignes, icone
// dans une pastille, une phrase sous le titre). Popup simple : Echap ou un clic a cote le ferme.
extern int g_webnew_open;
int  webui_new_over(void);   // la souris est sur la carte (ou sur le bouton qui l'ouvre)
// Dessin (police des menus, bande des popups). *pick : 1 dossier, 2 fichier, 0 rien choisi.
int  webui_draw_new(const Theme *th, int w, int h, int *pick);

// Bouton "Version web" de la rangee d'onglets de l'explorateur. Sa largeur (reservee a droite,
// comme les boutons de fenetre) ; son dessin en (x, y) sur une hauteur bh ; son clic.
float webui_switch_w(void);
int   webui_draw_switch(const Theme *th, float x, float y, float bh, int w, int h);
int   webui_switch_hit(float x, float y);

#endif // WEBUI_H
