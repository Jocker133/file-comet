#ifndef BCPOP_H
#define BCPOP_H

// Liste DEROULANTE du fil d'Ariane (app/bcpop.c) : contenu d'un dossier, completion d'un chemin
// tape. Etat prive ; la procedure de fenetre lui passe souris, clavier et frappe (bcpop_*).

#include "app.h"
#include "theme.h"
#include "scroll.h"
#include "editfield.h"
#include "gotopop.h"   // GotoRow

// Dropdown du FIL D'ARIANE (clic sur un chevron) : liste le contenu du dossier a GAUCHE du
// chevron avec un champ de filtre (menu deroulant de navigation).
#define BCPOP_MAX 512

extern int g_bcpop_open;   // la pile des popups le lit

// Retours de bcpop_click : ou l'appui est tombe.
enum { BCPOP_CLICK_NONE = 0, BCPOP_CLICK_DONE, BCPOP_CLICK_SCROLL, BCPOP_CLICK_FIELD };

// --- Fonctions ---
void draw_bcpop(const Theme *th, int w, int h);
int  mouse_over_bcpop(void);
void bcpop_open_for(const char *dir, float ax, float ay);    // chevron : contenu de `dir`
void bcpop_open_path(const char *dir, float ax, float ay);   // segment actif : chemin a completer
const char *bcpop_dir(void);                                  // dossier liste
int  bcpop_path_mode(void);                                   // 1 = segment actif (chemin a completer)
int  bcpop_wheel(int delta);                                  // molette ; 1 = la liste a bouge
int  bcpop_click(int is_dbl, int ctrl);                       // appui ; BCPOP_CLICK_*
int  bcpop_field_drag_end(void);                              // 1 = un glissement etait en cours
void bcpop_key(int vk, int ctrl, int shift, HWND hwnd);       // touche (popup MODAL)
void bcpop_char(unsigned c);                                  // caractere tape
void bcpop_activate(int idx);                                 // ouvre / navigue l'entree (index brut)
void bcpop_entry_path(int idx, char *out, size_t cap);       // chemin complet de l'entree

#endif
