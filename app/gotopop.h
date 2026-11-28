#ifndef GOTOPOP_H
#define GOTOPOP_H

// Popup ALLER A (app/gotopop.c) : emplacements (recents, marque-pages, lecteurs, dossiers) et
// recherche dans l'index des noms. Etat prive ; la procedure de fenetre lui passe clavier
// et molette (gotopop_key / _char / _wheel).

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

extern int g_goto_open;   // la pile des popups le lit (survol, clic dehors, Echap)

// --- Fonctions ---
int  draw_goto_popup(const Theme *th, int w, int h);   // le popup + sa souris ; nb de formes
int  mouse_over_goto(void);
void gotopop_open(void);                     // ouvre sur un champ vide, liste en tete
void gotopop_key(int vk, int ctrl);          // touche (popup MODAL : l'appelant avale le reste)
void gotopop_char(unsigned c);               // caractere tape (filtre)
int  gotopop_wheel(int delta);               // molette ; 1 = la liste a bouge

// Liste en sections, construite sur la requete `q` + les jetons des pastilles `tags`. Partagee
// avec la liste du fil d'Ariane. `hl` (peut etre NULL) recoit le terme a surligner.
int  goto_build(GotoRow *out, int cap, const char *q, const char *tags, char *hl, int hlcap);
void goto_section_toggle(int sec);           // plie / deplie une section (GS_*)
int  goto_section_collapsed(int sec);
int  goto_is_file(int kind, const char *path);   // fichier ou dossier, au moment de l'ACTIVER
int  goto_dir_hint(const GotoRow *r);        // pour l'icone : dossier vraisemblable ?
int  goto_ci_contains(const char *hay, const char *needle);   // sous-chaine, casse ASCII ignoree

#endif
