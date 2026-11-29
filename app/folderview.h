#ifndef FOLDERVIEW_H
#define FOLDERVIEW_H

// MEMOIRE DE LA VUE par dossier (tri, affichage, taille...). Ce module = le MODELE DE DONNEES :
// le store et ses helpers. La reconciliation avec le panneau reste dans main.c : changer la vue
// d'un dossier suffit a la retenir, rien a demander.
//
// La vue n'est PAS un drapeau du panneau : c'est une propriete du DOSSIER. Quitter un dossier
// puis y revenir retrouve son etat, et deux panneaux ouverts sur le meme dossier s'accordent
// sans avoir a se parler. Les entrees se persistent sous la cle "lockedviews" (nom historique).

#define FOLDERVIEW_MAX 512   // les moins recemment visites partent en premier (folderview_touch)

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
// celle dont il herite.
int  folderview_find(const char *path);

// Index des reglages qui S'APPLIQUENT a `path` : son entree propre si elle existe, sinon celle
// de l'ancetre le plus PROCHE marque "ce dossier et ses sous-dossiers". -1 si aucun.
//
// Le plus proche et non le premier venu : poser un reglage sur C:\ puis un autre sur
// C:\Photos doit laisser le second gagner dans C:\Photos\2024, sinon un reglage general
// rendrait tout reglage plus precis inatteignable.
int  folderview_effective(const char *path);

// Pose (ou remplace) la vue retenue pour `path`.
void folderview_set(const char *path, const FolderView *v);

// Oublie la vue retenue pour `path`. Sans effet s'il n'y en a pas.
void folderview_clear(const char *path);

// Reglages par DEFAUT : ceux qu'un dossier prend quand rien ne s'applique a lui. Poses par
// "Mettre par defaut", persistes comme le reste. `g_fv_default_on` a 0 = aucun defaut, et le
// panneau garde alors simplement la vue qu'il avait.
extern FolderView g_fv_default;
extern int        g_fv_default_on;

// Le dossier vient d'etre visite : il devient le plus recent (l'eviction part des plus anciens).
void folderview_touch(const char *path);

#endif // FOLDERVIEW_H
