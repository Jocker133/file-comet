#ifndef FOLDERCMP_H
#define FOLDERCMP_H

// COMPARAISON DE DEUX DOSSIERS : le choix des deux dossiers et la popup du resultat (moteur :
// fs/dircmp.c).
//
// Le choix passe par le menu contextuel : "Comparer avec..." sur un premier dossier le retient (un
// encart en bas de la fenetre le montre), "Comparer avec << premier >>" sur un second le pose a
// cote, et le bouton Comparer de l'encart ouvre la popup. Deux dossiers selectionnes ensemble se
// comparent d'un coup.
//
// La popup : le premier dossier a gauche, le second a droite, l'etat de chaque element entre les
// deux. Au survol d'une ligne, des fleches recopient d'un cote a l'autre ; le clic droit ouvre ou
// montre un cote. Le calcul tourne sur un fil a lui ; la popup se relit apres une recopie.

#include <windows.h>
#include "theme.h"

// --- Anciennes adresses d'onglet ("::cmp:<options>|gauche|droite", sessions enregistrees) ---
#define CMP_PATH_PREFIX "::cmp:"
int foldercmp_is(const char *dir);
int foldercmp_left_of(const char *dir, char *out, int cap);   // le dossier de gauche d'une telle adresse

// --- Choix des deux dossiers (menu contextuel + encart en bas de la fenetre) ---
int         foldercmp_can_pick(const char *path);   // un vrai dossier du disque
const char *foldercmp_first(void);                  // premier dossier retenu ("" = aucun)
// Retient `path` : premier dossier, ou second si un premier (different) est deja retenu.
void        foldercmp_pick(const char *path);
void        foldercmp_pick_both(const char *a, const char *b);   // deux dossiers d'un coup : popup
void        foldercmp_cancel(void);
int         foldercmp_tray_draw(const Theme *th, int w, int h);
int         foldercmp_tray_over(void);
float       foldercmp_tray_h(void);                 // place prise en bas (0 sans encart)

// --- Popup du resultat ---
extern int g_fcp_open;
void foldercmp_show(const char *left, const char *right);
int  foldercmp_draw(const Theme *th, int w, int h);
int  foldercmp_key(unsigned vk);                    // 1 = touche prise (modale)
void foldercmp_wheel(int delta);
int  foldercmp_over(void);
void foldercmp_close(void);
void foldercmp_rclick(void);                        // clic droit dedans : le menu d'une ligne
void foldercmp_click_outside(void);                 // un clic a cote ne la ferme pas
// Une operation de fichiers vient de finir dans `dir` : la popup se relit si c'est l'un des deux cotes.
void foldercmp_after_op(const char *dir);
void foldercmp_shutdown(void);

#endif // FOLDERCMP_H
