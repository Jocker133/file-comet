#ifndef BCPOP_H
#define BCPOP_H

// Liste DEROULANTE du fil d'Ariane (app/bcpop.c) : contenu d'un dossier, completion d'un chemin
// tape. Le clavier reste dans la procedure de fenetre (main.c).

#include "app.h"
#include "theme.h"
#include "scroll.h"
#include "editfield.h"
#include "gotopop.h"   // GotoRow

// Dropdown du FIL D'ARIANE (clic sur un chevron) : liste le contenu du dossier a GAUCHE du
// chevron avec un champ de filtre (menu deroulant de navigation).
#define BCPOP_MAX 512

// --- Etat lu par la procedure de fenetre (clavier, molette, clics hors dessin) ---
extern int           g_bcpop_open;
extern int           g_bcpop_path_mode;   // 1 = segment actif : champ chemin + boutons nav + pied
extern char          g_bcpop_dir[1024];   // dossier liste
extern char          g_bcpop_query[1024]; // filtre (chevron) OU chemin complet (segment actif)
extern EditField     g_bcpop_ef;
extern int           g_bcpop_sel;         // ligne selectionnee (liste filtree)
extern int           g_bcpop_vis[BCPOP_MAX];   // indices filtres (poses au dessin)
extern int           g_bcpop_visn;
extern unsigned char g_bcpop_isdir[BCPOP_MAX];
extern int           g_bcpop_gmode;       // 1 = la liste montre le contenu d'Aller a
extern GotoRow       g_bcpop_grows[BOOKMARK_MAX + 128];   // ... ses lignes (posees au dessin)
extern int           g_bcpop_gn;          // ... leur nombre
extern ScrollView    g_bcpop_sv;
extern float         g_bcpop_scroll;
// Geometrie posee au dessin, lue au clic : liste, hauteur de ligne, champ, bouton d'effacement.
extern float         g_bcpop_listy, g_bcpop_rowh, g_bcpop_listh;
extern float         g_bcpop_clrx0, g_bcpop_clrx1, g_bcpop_textx, g_bcpop_fy0, g_bcpop_fy1;

// --- Fonctions ---
void draw_bcpop(const Theme *th, int w, int h);
int  mouse_over_bcpop(void);
void bcpop_open_for(const char *dir, float ax, float ay);    // chevron : contenu de `dir`
void bcpop_open_path(const char *dir, float ax, float ay);   // segment actif : chemin a completer
void bcpop_activate(int idx);                                 // ouvre / navigue l'entree (index brut)
void bcpop_entry_path(int idx, char *out, size_t cap);       // chemin complet de l'entree

#endif
