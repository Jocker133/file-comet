#ifndef OPTIONS_H
#define OPTIONS_H

// Popup OPTIONS (app/options.c) : table des reglages, lecture et ecriture de leur etat, dessin.
// Le clavier reste dans la procedure de fenetre (main.c).

#include "app.h"
#include "theme.h"
#include "scroll.h"
#include "dropdown.h"

// --- Etat lu par la procedure de fenetre (clavier, molette, clics hors dessin) ---
extern int        g_opt_open;
extern float      g_opt_open_t;         // animation d'ouverture (0 -> 1)
extern char       g_opt_search[96];     // filtre tape
extern int        g_opt_vis[96];        // lignes retenues par le filtre (indices dans la table)
extern int        g_opt_vn;             // combien -- g_opt_sel indexe CETTE liste, pas la table
extern int        g_opt_sel;
extern int        g_opt_page;           // lignes par page (PgUp / PgDn), pose au dessin
extern int        g_opt_drop;           // ligne dont la liste de valeurs est ouverte (-1 = aucune)
extern DropList   g_opt_dl;             // cette liste
extern int        g_opt_slide;          // ligne dont le curseur est saisi (-1 = aucune)
extern ScrollView g_opt_sv;
extern float      g_opt_scroll;
extern int        g_opt_scroll_to_sel;  // 1 = recaler le defilement sur la selection (clavier)

// --- Fonctions ---
void draw_options_popup(const Theme *th, int w, int h);
int  mouse_over_opt(void);
void opt_activate(int row, int dir);    // ligne -> reglage ; dir : +1 suivant, -1 precedent
void opt_capture_defaults(void);        // memorise les valeurs par defaut (au demarrage, avant lecture)
int  longpaths_read(void);              // chemins longs actives dans Windows ?
int  process_elevated(void);            // processus lance en administrateur ?

#endif
