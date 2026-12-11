#ifndef OPTIONS_H
#define OPTIONS_H

// Popup OPTIONS (app/options.c) : table des reglages, lecture et ecriture de leur etat, dessin.
// Etat prive ; la procedure de fenetre lui passe clavier, molette et relachement (options_*).

#include "app.h"
#include "theme.h"
#include "scroll.h"
#include "dropdown.h"

extern int g_opt_open;   // la pile des popups le lit

// --- Fonctions ---
void draw_options_popup(const Theme *th, int w, int h);
int  mouse_over_opt(void);
void options_open(void);
void options_close(void);
int  options_over(void);                // survol du popup OU de sa liste de valeurs ouverte
void options_key(int vk);               // touche (popup MODAL : l'appelant avale le reste)
void options_char(unsigned c);          // caractere tape (filtre)
int  options_wheel(int delta);          // molette ; 1 = quelque chose a bouge
int  options_slider_release(void);      // bouton relache ; 1 = un curseur etait saisi
void opt_activate(int row, int dir);    // ligne -> reglage ; dir : +1 suivant, -1 precedent
void opt_capture_defaults(void);        // memorise les valeurs par defaut (au demarrage, avant lecture)
// Taille du texte / espacement des lignes depuis une commande : un pas (dir = +1 / -1) ou retour
// a la valeur d'usine (dir = 0), par le meme chemin que les fleches du popup.
enum { OPTNUDGE_FONT = 0, OPTNUDGE_SPACING };
void options_nudge(int which, int dir);
int  longpaths_read(void);              // chemins longs actives dans Windows ?
int  process_elevated(void);            // processus lance en administrateur ?

#endif
