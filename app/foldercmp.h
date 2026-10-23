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
// On la lance par une carte ou l'on designe les deux dossiers (prerenseignee avec le panneau actif
// et l'autre panneau visible ; "Parcourir..." fait choisir dans le panneau actif). Dans la vue, les
// lignes se recopient d'un cote a l'autre.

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

// --- Carte "Comparer des dossiers" ---
extern int g_fc_open;
void foldercmp_open(const char *left, const char *right, int content);
int  foldercmp_draw(const Theme *th, int w, int h);
int  foldercmp_key(unsigned vk, int ctrl, int shift, HWND hwnd);   // 1 = touche prise
int  foldercmp_char(unsigned cp);
int  foldercmp_over(void);
void foldercmp_close(void);
// "Parcourir..." : le panneau actif devient le selecteur (bandeau "Choisir ce dossier").
int   foldercmp_picking(void);
float foldercmp_pick_h(void);   // hauteur du bandeau (a reserver au-dessus de la liste du panneau actif)
int   foldercmp_pick_over(void);
int   foldercmp_pick_draw(const Theme *th, float x, float y, float w, int sw, int sh);

// --- Actions de la vue (panneau actif) ---
// La selection a-t-elle des elements presents a gauche / a droite ? (menu)
void foldercmp_sides(int *left, int *right);
void foldercmp_action(int act);   // ACT_CMP_*
// Etat des bascules de la vue active (menu de fond) : identiques montres, contenu verifie.
void foldercmp_flags(int *same, int *content);

#endif // FOLDERCMP_H
