#ifndef COLUMNS_H
#define COLUMNS_H

// Modele de COLONNES configurable : liste ordonnee de colonnes, chacune
// visible ou non, avec une largeur. Le rendu (main.c) itere les colonnes VISIBLES dans
// l'ordre ; le menu clic-droit d'en-tete (menu d'options) reordonne / masque / restaure.
// v1 : un seul jeu global (pas encore par-dossier). Persiste dans le JSON de reglages.

#include "files.h"   // SortCol

// Colonnes disponibles. L'ordre de l'enum = ordre "usine". Les 6 premieres (Nom..Taille)
// sont nos colonnes historiques (visibles par defaut) ; les suivantes sont des ajouts,
// masquees par defaut (proposees dans la checklist du popup).
typedef enum {
    COL_NAME = 0,       // toujours VISIBLE (non masquable) ; DEPLACABLE comme les autres.
                        // C'est la colonne FLEXIBLE : elle absorbe l'espace restant, ou qu'elle soit.
    COL_TYPE,
    COL_DATEMODIFIED,
    COL_TOTALITEMS,     // colonne COMBINEE "Dossiers | Fichiers" (2 sous-colonnes a l'affichage).
                        // Dans le popup elle s'appelle "Total d'elements", comme le "Total Items" : UNE case a cocher qui pilote la paire.
    COL_SIZE,
    COL_DATECREATED,
    COL_DATEACCESSED,
    COL_VOLUMEUSAGE,
    COL_FOLDERUSAGE,
    COL_PATH,           // dossier PARENT de l'element. Masquee par defaut : dans un dossier,
                        // c'est le dossier courant, et la colonne repeterait le fil d'Ariane.
                        // Elle prend son sens des que le listing rassemble des elements de
                        // plusieurs endroits -- une collection l'affiche d'office.
    COL_EMPTY1, COL_EMPTY2, COL_EMPTY3, COL_EMPTY4,
    COL_COUNT,
    // Colonnes PROPRES a la comparaison de dossiers, HORS du modele (ni popup, ni JSON) : la vue
    // les impose a la place du jeu global (cf. app/foldercmp.c).
    COL_CMP_LEFT = COL_COUNT + 1, COL_CMP_STATE, COL_CMP_RIGHT
} ColId;

typedef struct {
    ColId         id;
    unsigned char visible;
    float         frac;     // largeur en FRACTION de inner_w (responsive, comme l'existant)
} ColEntry;

// Etat GLOBAL des colonnes, dans l'ORDRE d'affichage (g_cols[0] = COL_NAME, verrouille).
extern ColEntry g_cols[COL_COUNT];

const char *col_label(ColId id);            // libelle du POPUP (checklist) -- traduit FR/EN
// 1 si la colonne est COMBINEE (deux sous-colonnes accolees dans l'en-tete, une seule case a
// cocher dans le popup). Aujourd'hui : "Total d'elements" = Dossiers | Fichiers.
int         col_is_split(ColId id);
// 1 si la colonne est un ESPACEUR ("Vide 1..4") : titre ET cellules entierement vides -- elle ne
// sert qu'a creer un espace artificiel entre deux colonnes. Le libelle n'apparait que dans le popup.
int         col_is_spacer(ColId id);
const char *col_key(ColId id);              // cle STABLE pour le JSON ("type", "totalitems"...)
ColId       col_from_key(const char *key);  // cle -> ColId, ou COL_COUNT si inconnue
int         col_lockable(ColId id);         // 1 = non masquable (Nom) -- la POSITION reste libre
SortCol     col_sortcol(ColId id, int *sortable);  // colonne de tri associee (sortable=0 si aucune)
float       col_default_frac(ColId id);     // largeur par defaut (fraction de inner_w)

void cols_default(void);    // config par defaut (= nos colonnes actuelles)
void cols_factory(void);    // config "usine" (idem defaut en v1)
int  cols_index_of(ColId id);               // index dans g_cols, ou -1
void cols_move(int idx, int dir);           // decale la colonne a `idx` (dir -1 gauche / +1 droite)
void cols_toggle(ColId id);                 // bascule visible (sauf lockable)
void cols_size_to_fit(ColId id);            // remet la largeur d'UNE colonne a sa valeur par defaut
void cols_size_all_fit(void);               // remet TOUTES les largeurs a leur valeur par defaut
int  cols_visible_count(void);              // nb de colonnes visibles
void cols_apply_saved(const ColId *ids, const unsigned char *vis, int n);  // reconstruit l'ordre+visibilite depuis le JSON
void cols_set_frac(ColId id, float frac);   // largeur explicite (fraction de inner_w), bornee

#endif // COLUMNS_H
