// app/columns.c — modele de colonnes configurable (voir columns.h).

#include <string.h>
#include "columns.h"
#include "i18n.h"    // tr (libelles traduits)

ColEntry g_cols[COL_COUNT];

// Table statique par colonne : libelle FR/EN, largeur par defaut (fraction), tri associe.
// `key` = identifiant STABLE ecrit dans le JSON. On ne persiste PAS la valeur de l'enum : elle
// change des qu'on ajoute/retire une colonne (ce qui est arrive en retirant Dossiers/Fichiers),
// et une config sauvegardee se relirait alors decalee -- l'utilisateur verrait apparaitre des
// colonnes qu'il n'a jamais cochees.
typedef struct { const char *key; StrId label; float frac; SortCol sort; int sortable; } ColMeta;
static const ColMeta META[COL_COUNT] = {
    /* COL_NAME         */ { "name",         STR_COLH_NAME,          0.0f,   SORT_NAME, 1 },  // frac 0 = prend la place restante
    /* COL_TYPE         */ { "type",         STR_COLH_TYPE,          0.17f,  SORT_TYPE, 1 },
    /* COL_DATEMODIFIED */ { "datemodified", STR_COLH_DATEMODIFIED, 0.15f,  SORT_DATE, 1 },
    /* COL_TOTALITEMS   */ { "totalitems",   STR_COLH_TOTALITEMS,   0.17f,  SORT_SIZE, 1 },  // COMBINEE : Dossiers | Fichiers
    /* COL_SIZE         */ { "size",         STR_COLH_SIZE,          0.11f,  SORT_SIZE, 1 },
    /* COL_DATECREATED  */ { "datecreated",  STR_COLH_DATECREATED,  0.15f,  SORT_DATECREATED,  1 },
    /* COL_DATEACCESSED */ { "dateaccessed", STR_COLH_DATEACCESSED, 0.15f,  SORT_DATEACCESSED, 1 },
    /* COL_VOLUMEUSAGE  */ { "volumeusage",  STR_COLH_VOLUMEUSAGE,  0.12f,  SORT_SIZE, 1 },  // jauge = taille/capacite du volume ; triable
    /* COL_FOLDERUSAGE  */ { "folderusage",  STR_COLH_FOLDERUSAGE,  0.12f,  SORT_SIZE, 1 },  // jauge = taille/total du dossier courant
    /* COL_PATH         */ { "path",         STR_COLH_PATH,         0.22f,  SORT_NAME, 0 },  // dossier parent ; pas de tri (les chemins ne sont pas une cle du listing)
    /* COL_EMPTY1       */ { "empty1",       STR_COLH_EMPTY1,       0.12f,  SORT_NAME, 0 },  // ESPACEURS : titre et cellules vides.
    /* COL_EMPTY2       */ { "empty2",       STR_COLH_EMPTY2,       0.12f,  SORT_NAME, 0 },  // Largeur 0.12 (~145px,
    /* COL_EMPTY3       */ { "empty3",       STR_COLH_EMPTY3,       0.12f,  SORT_NAME, 0 },  // comme une colonne standard)
    /* COL_EMPTY4       */ { "empty4",       STR_COLH_EMPTY4,       0.12f,  SORT_NAME, 0 },
};

const char *col_key(ColId id) { return (id >= 0 && id < COL_COUNT) ? META[id].key : ""; }
ColId col_from_key(const char *key) {
    if (!key) return COL_COUNT;
    for (int i = 0; i < COL_COUNT; i++) if (strcmp(META[i].key, key) == 0) return (ColId)i;
    return COL_COUNT;
}

const char *col_label(ColId id) {
    if (id < 0 || id >= COL_COUNT) return "";
    return tr(META[id].label);
}
int   col_lockable(ColId id)      { return id == COL_NAME; }
int   col_is_split(ColId id)      { return id == COL_TOTALITEMS; }
int   col_is_spacer(ColId id)     { return id >= COL_EMPTY1 && id <= COL_EMPTY4; }
float col_default_frac(ColId id)  { return (id >= 0 && id < COL_COUNT) ? META[id].frac : 0.1f; }
SortCol col_sortcol(ColId id, int *sortable) {
    if (id < 0 || id >= COL_COUNT) { if (sortable) *sortable = 0; return SORT_NAME; }
    if (sortable) *sortable = META[id].sortable;
    return META[id].sort;
}

// Visible dans la config par defaut : Nom, Type, Date de modification, Taille. "Dossiers |
// Fichiers" existe mais demarre MASQUEE : ses chiffres viennent du parcours recursif de chaque
// dossier, desactive par defaut (g_calc_sizes) -- qui veut ces comptes coche la colonne et
// l'option, et les garde.
static int col_default_visible(int id) { return id <= COL_SIZE && id != COL_TOTALITEMS; }

// Config par defaut = col_default_visible, le reste masque ; ordre = ordre de l'enum.
void cols_default(void) {
    for (int i = 0; i < COL_COUNT; i++) {
        g_cols[i].id      = (ColId)i;
        g_cols[i].visible = (unsigned char)col_default_visible(i);
        g_cols[i].frac    = META[i].frac;
    }
}
void cols_factory(void) { cols_default(); }   // distinct plus tard si besoin

int cols_index_of(ColId id) {
    for (int i = 0; i < COL_COUNT; i++) if (g_cols[i].id == id) return i;
    return -1;
}
int cols_visible_count(void) {
    int n = 0;
    for (int i = 0; i < COL_COUNT; i++) if (g_cols[i].visible) n++;
    return n;
}

// Decale la colonne `idx` d'un cran (dir = -1 gauche / +1 droite), parmi les colonnes
// VISIBLES (on saute les invisibles). TOUTES les colonnes se deplacent, y compris Nom --
// son verrou (col_lockable) ne porte que sur la VISIBILITE, pas sur la position.
void cols_move(int idx, int dir) {
    if (idx < 0 || idx >= COL_COUNT) return;
    int j = idx + dir;
    while (j >= 0 && j < COL_COUNT && !g_cols[j].visible) j += dir;   // voisin VISIBLE
    if (j < 0 || j >= COL_COUNT) return;                 // pas de voisin de ce cote
    ColEntry tmp = g_cols[idx]; g_cols[idx] = g_cols[j]; g_cols[j] = tmp;
}

void cols_toggle(ColId id) {
    if (col_lockable(id)) return;
    int i = cols_index_of(id);
    if (i >= 0) g_cols[i].visible = !g_cols[i].visible;
}

// Largeur explicite, bornee : une colonne ne doit ni disparaitre ni manger toute la vue (la
// colonne Nom, elle, prend la place restante et n'a pas de fraction propre).
void cols_set_frac(ColId id, float frac) {
    if (frac < 0.04f) frac = 0.04f;
    if (frac > 0.60f) frac = 0.60f;
    int i = cols_index_of(id);
    if (i >= 0 && id != COL_NAME) g_cols[i].frac = frac;
}

// Repli si la mesure du contenu n'est pas disponible : largeur par defaut.
void cols_size_to_fit(ColId id) {
    int i = cols_index_of(id);
    if (i >= 0) g_cols[i].frac = col_default_frac(id);
}
void cols_size_all_fit(void) {
    for (int i = 0; i < COL_COUNT; i++) g_cols[i].frac = col_default_frac(g_cols[i].id);
}

// Reconstruit g_cols depuis une liste sauvegardee (ordre + visibilite) : COL_NAME force en
// tete, puis les colonnes sauvees valides dans leur ordre, puis les manquantes en fin.
void cols_apply_saved(const ColId *ids, const unsigned char *vis, int n) {
    ColEntry nw[COL_COUNT];
    unsigned char placed[COL_COUNT];
    memset(placed, 0, sizeof(placed));
    int k = 0;
    // L'ordre sauvegarde est repris TEL QUEL (Nom peut etre n'importe ou depuis que l'ordre est
    // libre) ; seule sa VISIBILITE est forcee a 1 (une vue sans colonne Nom n'a pas de sens).
    for (int i = 0; i < n && k < COL_COUNT; i++) {
        int id = (int)ids[i];
        if (id < 0 || id >= COL_COUNT || placed[id]) continue;
        nw[k].id      = (ColId)id;
        nw[k].visible = col_lockable((ColId)id) ? 1 : (vis[i] ? 1 : 0);
        nw[k].frac    = col_default_frac((ColId)id);
        placed[id] = 1; k++;
    }
    for (int id = 0; id < COL_COUNT && k < COL_COUNT; id++) {
        if (placed[id]) continue;
        nw[k].id = (ColId)id; nw[k].visible = (unsigned char)col_default_visible(id); nw[k].frac = col_default_frac((ColId)id); k++;
    }
    memcpy(g_cols, nw, sizeof(g_cols));
}
