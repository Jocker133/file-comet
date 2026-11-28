#ifndef GOTOPOP_H
#define GOTOPOP_H

// Popup ALLER A (app/gotopop.c) : emplacements (recents, marque-pages, lecteurs, dossiers) et
// recherche dans l'index des noms. Le clavier reste dans la procedure de fenetre (main.c).

#include "app.h"
#include "theme.h"
#include "scroll.h"
#include "bookmarks.h"   // BOOKMARK_MAX

// Ligne du popup Go To (aussi utilisee par le popup du fil d'Ariane en mode chemin quand le
// champ ne contient PAS de '\' : sections si vide, recherche filtree sinon --).
typedef struct {
    const char *label, *path;
    float u0, v0, u1, v1;
    int is_thispc, is_header;
    int sec;            // en-tete : index de section (pour replier au clic) ; -1 sinon
    unsigned glyph;     // en-tete : icone (codepoint) ; 0 si item
    int is_file;        // 1 = FICHIER indexe (activer = OUVRIR, pas naviguer) ; 0 = dossier ;
                        // GOTO_KIND_UNKNOWN = membre d'etiquette, tranche au clic (goto_is_file)
    int is_drive;       // 1 = lecteur (Stockage) -> barre de remplissage sous le nom
    float fill;         // taux de remplissage 0..1 (lecteur) ; <0 = inconnu
    int dim;            // en-tete de section VIDE -> grisee mais affichee
} GotoRow;

#define GOTO_KIND_UNKNOWN 2

// Sections du popup Go To : Marque-pages, Stockage (lecteurs), Emplacements
// (Ce PC + dossiers). Etat de pli par section (persiste tant que l'app tourne).
enum { GS_RECENTS = 0, GS_BOOKMARKS, GS_STORAGE, GS_PLACES, GS_COUNT };

// --- Etat lu par la procedure de fenetre (clavier, molette, clics hors dessin) ---
extern int           g_goto_open;
extern char          g_goto_query[128];
extern char          g_goto_lastq[128];      // derniere recherche non vide (Fleche haut la rend)
extern char          g_goto_ftags[96];       // jetons poses par les pastilles de filtre
extern int           g_goto_caret;           // curseur dans le champ (offset d'octet)
extern int           g_goto_sel;             // index selectionne (dans la liste filtree)
extern int           g_goto_count;           // nb d'entrees filtrees (pose a la frame)
extern unsigned char g_goto_hdr[BOOKMARK_MAX + 128];   // 1 = la ligne k est un en-tete de section
extern signed char   g_goto_sec[BOOKMARK_MAX + 128];   // section de la ligne k (en-tete) ; -1 = item
extern unsigned char g_goto_collapsed[GS_COUNT];       // pli de chaque section
extern char          g_goto_sel_path[1024];  // chemin de l'entree selectionnee (pose a la frame)
extern int           g_goto_sel_isfile;      // 1 = l'entree selectionnee est un FICHIER (Entree = ouvrir)
extern char          g_goto_newtab[1024];    // Ctrl+Entree : ouvrir ce chemin dans un NOUVEL onglet
extern ScrollView    g_goto_sv;
extern float         g_goto_scroll;
extern int           g_goto_page;            // lignes par page (PgUp / PgDn)
extern float         g_goto_h;               // hauteur ANIMEE du popup (0 = a reinitialiser)
extern float         g_goto_open_t;          // animation d'ouverture (0 -> 1)
extern int           g_goto_fresh;           // juste ouvert : focus sur le 1er ITEM, pas un en-tete

// --- Fonctions ---
int  draw_goto_popup(const Theme *th, int w, int h);   // le popup + sa souris ; nb de formes
int  mouse_over_goto(void);
int  goto_build(GotoRow *out, int cap);      // liste filtree, groupee en sections ; nb de lignes
int  goto_is_file(int kind, const char *path);   // fichier ou dossier, au moment de l'ACTIVER
int  goto_dir_hint(const GotoRow *r);        // pour l'icone : dossier vraisemblable ?
int  goto_ci_contains(const char *hay, const char *needle);   // sous-chaine, casse ASCII ignoree

#endif
