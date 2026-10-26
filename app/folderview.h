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

// Portee d'un reglage fige : le dossier seul, ou lui et toute sa descendance.
enum { FV_SCOPE_FOLDER = 0, FV_SCOPE_TREE };

typedef struct FolderView {
    char path[1024];
    int  scope;        // FV_SCOPE_*
    int  sort_col;     // SortCol
    int  sort_desc;
    int  dir_order;    // 0 = dossiers d'abord, 1 = en dernier, 2 = melanges
    int  view_mode;
    int  view_zoom;
    int  group_date;   // chronologie
    int  treemap;
    int  miller;       // vue en cascade
} FolderView;

extern FolderView g_fv[FOLDERVIEW_MAX];
extern int        g_fv_n;

// Index de l'entree PROPRE de `path`, ou -1 : celle que ce dossier s'est vu poser, et pas
// celle dont il herite. C'est elle que le popup du cadenas coche.
int  folderview_find(const char *path);

// Index des reglages qui S'APPLIQUENT a `path` : son entree propre si elle existe, sinon celle
// de l'ancetre le plus PROCHE marque "ce dossier et ses sous-dossiers". -1 si aucun.
//
// Le plus proche et non le premier venu : poser un reglage sur C:\ puis un autre sur
// C:\Photos doit laisser le second gagner dans C:\Photos\2024, sinon un reglage general
// rendrait tout reglage plus precis inatteignable.
int  folderview_effective(const char *path);

// Pose (ou remplace) les reglages figes de `path`. Verrouiller un dossier, c'est appeler ceci.
void folderview_set(const char *path, const FolderView *v);

// Retire les reglages figes de `path` (deverrouiller). Sans effet s'il n'y en a pas.
void folderview_clear(const char *path);

// Reglages par DEFAUT : ceux qu'un dossier prend quand rien ne s'applique a lui. Poses par
// "Mettre par defaut", persistes comme le reste. `g_fv_default_on` a 0 = aucun defaut, et le
// panneau garde alors simplement la vue qu'il avait.
extern FolderView g_fv_default;
extern int        g_fv_default_on;

#endif // FOLDERVIEW_H
