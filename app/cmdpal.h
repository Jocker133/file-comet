#ifndef CMDPAL_H
#define CMDPAL_H

// PALETTE DE COMMANDES (app/cmdpal.c) : categories, liste, raccourcis, gestes de souris. Le
// clavier reste dans la procedure de fenetre (main.c).

#include "app.h"
#include "theme.h"
#include "scroll.h"

// Actions de la palette.
enum {
    CA_VIEW_XL = 1, CA_VIEW_L, CA_VIEW_M, CA_VIEW_COL, CA_VIEW_LIST, CA_VIEW_DET, CA_TREE, CA_SIDEBAR,
    CA_SORT_NAME, CA_SORT_TYPE, CA_SORT_DATE, CA_SORT_SIZE, CA_SORT_REV, CA_DIRORDER,
    CA_COPY, CA_CUT, CA_PASTE, CA_DELETE, CA_NEWDIR, CA_REFRESH, CA_SELECTALL, CA_RENAME, CA_BOOKMARK,
    CA_INSPECTOR, CA_UNDO, CA_REDO, CA_SPLITV, CA_SPLITH, CA_CLOSEPANEL, CA_SAVELAYOUT, CA_NEWTAB, CA_CLOSETAB,
    CA_BACK, CA_FORWARD, CA_UP, CA_GOTO, CA_THEME, CA_COPYTEXT, CA_TIMELINE, CA_TREEMAP,
    CA_COPYOTHER, CA_MOVEOTHER, CA_QUICKLOOK, CA_SAFERENAME, CA_COMPARE,
    CA_MEDIA_PLAY, CA_MEDIA_BACK, CA_MEDIA_FORWARD, CA_MEDIA_VOLUP, CA_MEDIA_VOLDOWN, CA_MEDIA_MUTE,
    CA_VIEW_MILLER, CA_SUBFOLDERS, CA_GREP, CA_WEBUI
};

// Categorie SOURIS de la palette. g_mpick >= 0 : on CHOISIT la commande du geste g_mousebinds[g_mpick]
// -- la palette se reutilise comme liste, un clic attribue au lieu d'executer. g_mcap : la ligne
// "Ajouter une combinaison..." attend un geste (bouton lateral ou molette inclinee).
enum { CMDROW_NONE = -1000, CMDROW_ADD = -1001, CMDROW_NIL = -100000 };   // lignes speciales (CmdRow.cmd)

// --- Etat lu par la procedure de fenetre (clavier, molette, clics hors dessin) ---
extern int           g_cmd_open;
extern char          g_cmd_query[128];
extern int           g_cmd_caret;
extern int           g_cmd_sel;            // index de la ligne focalisee
extern int           g_cmd_count;          // nb de lignes (pose au dessin)
extern int           g_cmd_sel_code;       // ligne focalisee (CmdRow.cmd), posee au dessin
extern int           g_cmd_sel_cat;        // en-tete focalise -> categorie a plier/deplier
extern unsigned char g_cmd_expanded[16];   // accordeon : 1 = categorie depliee
extern int           g_cmd_cat;            // (obsolete, conserve neutre)
extern int           g_cmd_dense;          // 0 = lignes hautes (defaut), 1 = compact
extern int           g_cmd_page;           // lignes par page (PgUp / PgDn), pose au dessin
extern ScrollView    g_cmd_sv;
extern float         g_cmd_scroll;
extern float         g_cmd_h;              // hauteur ANIMEE du popup
extern float         g_cmd_open_t;         // animation d'ouverture (0 -> 1)
extern int           g_cmd_fresh;          // juste ouvert
// Boutons du champ (poses au dessin, lus au clic AVANT le chrome qui le volerait) : bande y0..y1,
// densite a gauche, fermer (X) a droite.
extern float         g_cmd_btn_y0, g_cmd_btn_y1, g_cmd_densex0, g_cmd_densex1;
extern int           g_rebind_cmd;         // >= 0 : commande dont on CAPTURE le prochain raccourci
extern int           g_mpick, g_mcap;      // choix de la commande d'un geste (cf. CMDROW_*)

// --- Fonctions ---
int  draw_cmd_popup(const Theme *th, int w, int h);   // la palette + sa souris ; nb de formes
int  mouse_over_cmd(void);
void cmd_row_activate(int code, HWND hwnd);  // Entree ou clic sur une ligne (CMDROW_NIL = abandon)
int  mouse_gesture(int gesture, int mods, HWND hwnd);  // execute (ou attribue) un geste de souris

// Defini dans main.c : execute une action CA_*. Il pilote tout l'etat de l'application.
int  cmd_run(int action, HWND hwnd);

#endif
