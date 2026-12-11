#ifndef CMDPAL_H
#define CMDPAL_H

// PALETTE DE COMMANDES (app/cmdpal.c) : categories, liste, raccourcis, gestes de souris. Etat
// prive ; la procedure de fenetre lui passe clavier, molette et clics (cmdpal_*).

#include "app.h"
#include "theme.h"
#include "scroll.h"

// Actions de la palette.
enum {
    CA_VIEW_XL = 1, CA_VIEW_L, CA_VIEW_M, CA_VIEW_COL, CA_VIEW_LIST, CA_VIEW_DET, CA_TREE, CA_SIDEBAR,
    CA_SORT_NAME, CA_SORT_TYPE, CA_SORT_DATE, CA_SORT_SIZE, CA_SORT_REV, CA_DIRORDER,
    CA_COPY, CA_CUT, CA_PASTE, CA_DELETE, CA_NEWDIR, CA_REFRESH, CA_SELECTALL, CA_RENAME, CA_BOOKMARK,
    CA_INSPECTOR, CA_UNDO, CA_REDO, CA_SPLITV, CA_SPLITH, CA_CLOSEPANEL, CA_NEWTAB, CA_CLOSETAB,
    CA_BACK, CA_FORWARD, CA_UP, CA_GOTO, CA_THEME, CA_COPYTEXT, CA_TIMELINE, CA_TREEMAP,
    CA_COPYOTHER, CA_MOVEOTHER, CA_QUICKLOOK, CA_SAFERENAME, CA_COMPARE,
    CA_MEDIA_PLAY, CA_MEDIA_BACK, CA_MEDIA_FORWARD, CA_MEDIA_VOLUP, CA_MEDIA_VOLDOWN, CA_MEDIA_MUTE,
    CA_VIEW_MILLER, CA_SUBFOLDERS, CA_GREP, CA_WEBUI
};
// Action de palette qui RELAIE une commande d'application (CMDA_*) : pas de CA_* ni de case a
// ajouter, l'id stable et le raccourci viennent de la table des commandes.
#define CA_APP(cmda) (1000 + (cmda))

// Categorie SOURIS de la palette. g_mpick >= 0 : on CHOISIT la commande du geste g_mousebinds[g_mpick]
// -- la palette se reutilise comme liste, un clic attribue au lieu d'executer. g_mcap : la ligne
// "Ajouter une combinaison..." attend un geste (bouton lateral ou molette inclinee).
enum { CMDROW_NONE = -1000, CMDROW_ADD = -1001, CMDROW_NIL = -100000 };   // lignes speciales (CmdRow.cmd)

extern int g_cmd_open;   // la pile des popups le lit (survol, clic dehors, Echap)

// --- Fonctions ---
int  draw_cmd_popup(const Theme *th, int w, int h);   // la palette + sa souris ; nb de formes
int  mouse_over_cmd(void);
void cmdpal_open(void);
void cmdpal_key(int vk, HWND hwnd);          // touche (palette MODALE : l'appelant avale le reste)
void cmdpal_char(unsigned c);                // caractere tape (filtre)
int  cmdpal_wheel(int delta);                // molette ; 1 = la liste a bouge
int  cmdpal_click_density(void);             // appui : 1 = le bouton de densite l'a pris
int  cmdpal_capturing(void);                 // un raccourci est en cours de capture ?
int  cmdpal_capture_key(int vk, int mods);   // 1 = touche consommee par la capture
void cmd_row_activate(int code, HWND hwnd);  // Entree ou clic sur une ligne (CMDROW_NIL = abandon)
int  mouse_gesture(int gesture, int mods, HWND hwnd);  // execute (ou attribue) un geste de souris

// Defini dans main.c : execute une action CA_*. Il pilote tout l'etat de l'application.
int  cmd_run(int action, HWND hwnd);

#endif
