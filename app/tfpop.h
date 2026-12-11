#ifndef TFPOP_H
#define TFPOP_H

// Filtre par TYPE de fichier + son popup. Le popup liste les types presents dans le dossier
// (avec un compteur), chacun cochable ; le "set d'inclusion" par panneau (Pane.tfilter_shown)
// decide ce qui reste visible. L'etat ci-dessous est l'etat VIVANT du popup (un seul ouvert a
// la fois) ; l'edition de son champ de recherche reprend le modele du champ de filtre principal.
// Logique + modele extraits de main.c dans app/tfpop.c ; input (WndProc) et rendu
// (build_frame_ui) restent dans main.c et LISENT cet etat.

#include "app.h"       // Pane, FileEntry
#include "editfield.h" // EditField (curseur + selection du champ de recherche)

#define TFPOP_W       (280.0f * g_dpi_scale)
#define TFPOP_HDR_H   (34.0f * g_dpi_scale)    // ligne du haut : champ de recherche + boutons
#define TFPOP_ROW_H   (28.0f * g_dpi_scale)    // hauteur d'une ligne de type
#define TFPOP_VIS_MAX 12       // lignes visibles avant defilement
#define TFPOP_PAD     (6.0f * g_dpi_scale)
#define TFPOP_MAX     256      // types distincts max

typedef struct { char label[48]; int count; int is_dir; char repr[80]; } TFType;

// --- Etat vivant du popup (defini dans tfpop.c) ---
extern TFType g_tfpop[TFPOP_MAX];   // liste des types (batie a l'ouverture)
extern int    g_tfpop_n;
extern int    g_tfpop_open;
extern int    g_tfpop_pane;         // index d'onglet (g_tabs) auquel le popup est attache
extern float  g_tfpop_ax, g_tfpop_ay;     // ancre (sous l'entonnoir)
extern float  g_tfpop_scroll;
extern char   g_tfpop_search[64];         // champ de saisie du popup
extern float  g_tfpop_rx, g_tfpop_ry, g_tfpop_rw, g_tfpop_rh;  // rect dessine (molette)
extern EditField g_tfpop_ef;        // curseur + selection + glissement du champ de recherche

// --- Set d'inclusion par panneau (logique du filtre par type) ---
int  type_label_shown(Pane *p, const char *label);          // `label` est-il coche/affiche ?
int  type_is_hidden(Pane *p, const FileEntry *e);           // cachee par le filtre par TYPE ?
// Visibilite COMPLETE d'une entree : filtre par type OU attributs cache/systeme. A utiliser
// par tout code qui construit la liste filtree (main.c, fs/scan.c) -- ne pas appeler
// type_is_hidden seul, il ne connait que la moitie de la regle.
int  entry_hidden(Pane *p, const FileEntry *e);
// Moitie ATTRIBUTS de la regle ci-dessus (reglages "Fichiers caches" / "Fichiers systeme"),
// isolee parce qu'elle ne se comporte pas comme l'autre : en vue arbre, le filtre par TYPE
// devient tri-etat (un dossier ecarte reste affiche s'il mene a une correspondance) alors
// qu'un fichier cache, lui, reste cache -- il n'est pas un resultat qu'on aurait rate.
int  entry_attr_hidden(Pane *p, const FileEntry *e);
// Rebatit p->filtered depuis p->files (filtre texte + entry_hidden), puis re-trie. A appeler
// apres tout changement qui modifie la VISIBILITE des entrees. Definie dans main.c.
void tfilter_rebuild(Pane *p);
// Caches / systeme ont change : rebatit la liste filtree de TOUS les onglets ouverts (pas
// seulement l'actif, sinon les autres garderaient l'ancienne jusqu'a leur prochain listage).
void visibility_refilter_all(void);
// Bascule "fichiers caches" (Options, menu du chemin, Ctrl+H : un seul reglage) + refiltrage
// + sauvegarde.
void hidden_files_toggle(void);
void type_label_set_shown(Pane *p, const char *label, int show); // coche/decoche un type
void tfilter_reset(Pane *p);                                // vide le filtre (set vide)

// --- Modele du popup ---
void tfpop_build_list(Pane *p);             // (re)construit g_tfpop depuis le listing du pane
void tfpop_open(Pane *p, float ax, float ay);
int  tfpop_visible(int *vis, int cap);      // indices de g_tfpop matchant le champ de recherche
void tfpop_geom(int w, int h, int *visN, float *px, float *py, float *pw, float *ph);

#endif // TFPOP_H
