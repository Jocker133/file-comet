#ifndef GITSTAT_H
#define GITSTAT_H

// Statut Git des fichiers affiches, calcule SANS lancer git (formats : fs/gitfmt.h).
//
// Un fil dedie fait tout le travail : trouver le depot d'un dossier affiche, comparer l'index
// au disque (date et taille, puis empreinte si elles different, comme `git status`), comparer
// l'index au commit HEAD (ce qui est indexe), appliquer les .gitignore, et SURVEILLER le depot
// entier (.git compris) pour recommencer quand quelque chose bouge -- un `git commit` lance
// dans un terminal se voit sans revenir dans l'application.
//
// Le resultat est un INSTANTANE immuable publie vers l'interface : la liste ne fait que des
// recherches dans une table, jamais une lecture de disque. Rien n'est jamais ECRIT dans .git.
//
// Limites assumees : depots locaux seulement (pas de lecteur reseau ni de chemin UNC -- un
// partage qui ne repond plus bloquerait le fil pour toutes les autres) ; depots SHA-1 ; un
// index scinde (core.splitIndex) n'est pas lu.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stddef.h>

#define GITSTAT_MAX_REPOS 4

// Drapeaux bruts d'un element.
#define GSF_TRACKED   0x0001u
#define GSF_IGNORED   0x0002u
#define GSF_WT_MOD    0x0004u   // different de l'index (modifie, pas encore indexe)
#define GSF_WT_DEL    0x0008u   // dans l'index, absent du disque
#define GSF_IX_ADD    0x0010u   // indexe, absent de HEAD (nouveau)
#define GSF_IX_MOD    0x0020u   // indexe, different de HEAD
#define GSF_IX_DEL    0x0040u   // dans HEAD, retire de l'index
#define GSF_UNTRACKED 0x0080u
#define GSF_CONFLICT  0x0100u
#define GSF_DIR       0x0200u

// Ce que l'interface affiche. Couleurs par priorite decroissante : un dossier prend celle du
// changement le plus important qu'il contient.
typedef enum { GM_NONE = 0, GM_IGNORED, GM_FILE, GM_DIR } GitMarkKind;
typedef enum { GC_NONE = 0, GC_CONFLICT, GC_MODIFIED, GC_STAGED, GC_UNTRACKED } GitColor;

typedef struct {
    unsigned n_any;        // elements touches, chacun compte une fois
    unsigned n_mod, n_del, n_staged, n_untracked, n_conflict;
} GitCounts;

typedef struct {
    int       kind;        // GitMarkKind
    char      letter;      // GM_FILE : 'M', 'A', 'D', '?', '!'
    int       color;       // GitColor
    unsigned  flags;       // GSF_* de l'element
    GitCounts counts;      // GM_DIR : ce qu'il y a dessous
} GitMark;

typedef struct {
    char      branch[128];   // "main" ; l'empreinte courte quand HEAD est detachee
    int       detached;
    int       busy;          // premier calcul pas encore termine
    int       unsupported;   // depot lisible pour la branche, pas pour les fichiers
    GitCounts counts;        // tout le depot
} GitRepoInfo;

// Demarre le fil ; il reveille `hwnd` par `msg` a chaque resultat publie.
void gitstat_start(HWND hwnd, UINT msg);
void gitstat_stop(void);
// Reglage "Statut Git" : coupe, plus aucun calcul ni marque.
void gitstat_enable(int on);
// Dossiers affiches (tous panneaux). Les depots qui n'y figurent plus sont oublies.
void gitstat_set_dirs(const char *const *dirs, int n);
// La fenetre revient au premier plan : reverifier les depots qu'on ne peut pas surveiller, et
// redecouvrir les dossiers (un `git init` vient peut-etre d'avoir lieu).
void gitstat_poke(void);

// --- Fil d'interface ---
// Adopte les instantanes publies. 1 = du neuf (redessiner).
int  gitstat_pump(void);
// Marque d'un element (chemin absolu). 1 = quelque chose a afficher (kind != GM_NONE).
int  gitstat_mark(const char *abs_path, int is_dir, GitMark *out);
// Depot du dossier `dir` : 1 = le dossier est dans un depot (branche connue).
int  gitstat_repo(const char *dir, GitRepoInfo *out);

// --- Verification ---
// Calcul SYNCHRONE du depot de `dir`, sans fil : chaque element marque est rendu a `visit`
// (chemin relatif, minuscules, '/'). Sert a confronter le resultat a `git status`. 1 = OK.
typedef void (*GitStatVisit)(const char *rel, unsigned flags, const GitCounts *dir_counts, void *ctx);
int gitstat_compute_sync(const char *dir, GitStatVisit visit, void *ctx, GitRepoInfo *info);

#endif // GITSTAT_H
