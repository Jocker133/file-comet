#ifndef FOLDERCMP_H
#define FOLDERCMP_H

// COMPARAISON DE DEUX DOSSIERS, vue de panneau (moteur : fs/dircmp.c).
//
// La comparaison est une ADRESSE de panneau, "::cmp:<options>|<gauche>|<droite>" : elle prend
// place dans l'historique, les onglets et la session comme n'importe quel dossier, et F5 la
// relance. Son listing est une liste ordinaire -- une ligne par element qui differe (ou par
// element tout court, sur demande), nommee par son chemin relatif -- dont chaque entree porte en
// plus ses deux cotes (FileList.cmp) : trois colonnes propres a la vue, Gauche | Etat | Droite,
// remplacent le jeu de colonnes global.
//
// On la lance par le menu contextuel : un premier dossier est retenu (un encart le montre), un
// second le rejoint, et Comparer. Dans la vue, les lignes se recopient d'un cote a l'autre.

#include <windows.h>
#include "files.h"
#include "theme.h"
#include "arena.h"

#define CMP_PATH_PREFIX "::cmp:"

// --- Adresse ---
int  foldercmp_is(const char *dir);
// Decompose une adresse. 1 = valide.
int  foldercmp_parse(const char *dir, char *left, int lcap, char *right, int rcap, int *content, int *same);
// "projet <-> sauvegarde" (onglet, pastille du fil d'Ariane).
void foldercmp_label(const char *dir, char *out, int cap);
// `dir` est-il dans l'un des deux cotes de la comparaison `addr` ? (relire apres une operation)
int  foldercmp_touches(const char *addr, const char *dir);

// --- Listing (fil de fond, appele par scan_work) ---
// `pane` / `gen` : le panneau et la generation de la demande -- une demande perimee (on a navigue
// ailleurs) s'arrete en route.
FileList foldercmp_scan(Arena *ea, Arena *sa, const char *addr, int pane, int gen);
// Message d'attente du panneau `pane` ("Comparaison en cours... 1 234 elements").
void foldercmp_loading(int pane, char *out, int cap);

// --- Colonnes de la vue ---
const char *foldercmp_header(int col);   // COL_CMP_*
// Texte de la cellule `col` de l'entree `ei`. Rend un TON (0 normal, 1 seul d'un cote, 2 plus
// recent, 3 different), que foldercmp_tone traduit en couleur.
int   foldercmp_cell(const FileList *fl, int ei, int col, char *out, int cap);
Color foldercmp_tone(int tone, Color normal);

// --- Choix des deux dossiers (menu contextuel + encart en bas de la fenetre) ---
int         foldercmp_can_pick(const char *path);   // un vrai dossier du disque
const char *foldercmp_first(void);                  // premier dossier retenu ("" = aucun)
// Retient `path` : premier dossier, ou second si un premier (different) est deja retenu.
void        foldercmp_pick(const char *path);
void        foldercmp_pick_both(const char *a, const char *b);   // deux dossiers d'un coup : lance
void        foldercmp_cancel(void);
int         foldercmp_tray_draw(const Theme *th, int w, int h);
int         foldercmp_tray_over(void);
float       foldercmp_tray_h(void);                 // place prise en bas (0 sans encart)

// --- Actions de la vue (panneau actif) ---
// La selection a-t-elle des elements presents a gauche / a droite ? (menu)
void foldercmp_sides(int *left, int *right);
void foldercmp_action(int act);   // ACT_CMP_*
// Etat des bascules de la vue active (menu de fond) : identiques montres, contenu verifie.
void foldercmp_flags(int *same, int *content);

#endif // FOLDERCMP_H
