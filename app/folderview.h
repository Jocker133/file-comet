#ifndef FOLDERVIEW_H
#define FOLDERVIEW_H

// Reglages de vue FIGES par dossier (le cadenas). Ce module = le MODELE DE DONNEES : le store
// et ses helpers. Le rendu du bouton et la reconciliation avec le panneau restent dans main.c.
//
// Le cadenas n'est PAS un drapeau du panneau : c'est une propriete du DOSSIER. Un panneau est
// "verrouille" si et seulement si son dossier a une entree ici -- ainsi, quitter le dossier puis
// y revenir retrouve l'etat, et deux panneaux ouverts sur le meme dossier s'accordent sans avoir
// a se parler.

#define FOLDERVIEW_MAX 512   // large : verrouiller est un geste rare et delibere

typedef struct FolderView {
    char path[1024];
    int  sort_col;     // SortCol
    int  sort_desc;
    int  dir_order;    // 0 = dossiers d'abord, 1 = en dernier, 2 = melanges
    int  view_mode;
    int  view_zoom;
    int  group_date;   // chronologie
    int  treemap;
} FolderView;

extern FolderView g_fv[FOLDERVIEW_MAX];
extern int        g_fv_n;

// Index de l'entree de `path`, ou -1. Comparaison de chemin insensible a la casse (Windows).
int  folderview_find(const char *path);

// Pose (ou remplace) les reglages figes de `path`. Verrouiller un dossier, c'est appeler ceci.
void folderview_set(const char *path, const FolderView *v);

// Retire les reglages figes de `path` (deverrouiller). Sans effet s'il n'y en a pas.
void folderview_clear(const char *path);

#endif // FOLDERVIEW_H
