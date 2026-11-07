#ifndef GREPSET_H
#define GREPSET_H

// L'ENSEMBLE DE FICHIERS sur lequel une recherche dans le contenu travaille.
//
// La recherche dans le contenu ne part pas du listing affiche : elle a sa propre portee -- le
// dossier courant, son sous-arbre, la selection, les membres d'une collection -- et cette portee
// se construit ici, en un tableau plat de (dossier, nom, taille). Le parcours du disque est
// separe de la lecture des fichiers pour une raison simple : on parcourt UNE fois quand la
// portee change, et on relit a chaque phrase tapee. Un ensemble se garde, une passe se rejoue.
//
// Le parcours est en LARGEUR (file d'attente de dossiers, pas de recursion) : les fichiers du
// dossier de depart viennent en premier, puis ceux de ses enfants -- l'ordre dans lequel on
// s'attend a lire des resultats. Et une pile de 1 Mo sur un thread du pool ne survivrait pas a
// une recursion avec des chemins de 32 000 caracteres.
//
// Ce module est pur au sens ou il n'a ni interface ni thread a lui : un appelant le fait
// tourner ou il veut, et lui passe un test d'abandon qu'il sonde a chaque entree.
//
// UN PRODUCTEUR, DES LECTEURS : l'ensemble se lit PENDANT qu'il se construit. Chaque entree est
// ecrite en entier avant que `n` avance, et les arenes ne bougent jamais (adresses reservees
// d'un coup) : un lecteur qui voit n peut lire tout [0, n). C'est ce qui permet a la passe de
// commencer sur un disque entier sans attendre la fin de son parcours -- vingt secondes de
// silence, sinon, avant la premiere ligne.

#include "arena.h"

#define GREPSET_MAX 8000000   // fichiers au plus : au-dela on s'arrete et on le dit (un disque
                              // systeme en compte deux a trois millions)

typedef struct GrepSetFile {
    int                name_off;   // dans `strs`
    int                dir_off;    // dans `strs` ; partage entre les fichiers d'un meme dossier
    unsigned long long size;
    unsigned long long mtime;      // FILETIME : avec la taille, ce qui dit si l'index est a jour
} GrepSetFile;

typedef struct GrepSet {
    Arena        strs;
    Arena        files;
    GrepSetFile *f;
    volatile int n;           // publie APRES l'entree : [0, n) est lisible par un autre thread
    int          dirs;        // dossiers parcourus
    int          truncated;   // GREPSET_MAX atteint
    volatile int complete;    // 1 = plus rien ne viendra (grepset_seal)
} GrepSet;

void grepset_init(GrepSet *s);
void grepset_free(GrepSet *s);
// Le producteur a fini : les lecteurs qui attendent des entrees peuvent s'arreter.
void grepset_seal(GrepSet *s);

// Ajoute un fichier seul. 0 si l'ensemble est plein.
int  grepset_add(GrepSet *s, const char *dir, const char *name, unsigned long long size, unsigned long long mtime);

// Parcourt `dir` (UTF-8, absolu), en profondeur si `recursive` -- alors a PLUSIEURS marcheurs
// (autant que de coeurs, huit au plus), qui se partagent une file de dossiers ; le disque est
// ce qu'on attend, et l'attendre a plusieurs va d'autant plus vite. Les points de reanalyse
// (jonctions, liens symboliques) ne sont pas suivis : ils bouclent. `aborted` est sonde a
// chaque entree, depuis n'importe quel marcheur ; renvoie 0 si le parcours a ete abandonne,
// 1 sinon. Les fichiers d'un dossier precedent toujours ceux de ses sous-dossiers.
// `skip_dirs` : noms de dossiers a ne pas ouvrir (meme syntaxe que le masque : ".git, node_modules"),
// NULL ou vide = aucun. Un depot git range des milliers d'objets qu'aucune recherche ne vise.
// `skip_files` : noms de fichiers a ne pas retenir ("*.png, *.zip"), meme syntaxe, NULL ou vide
// = aucun. Ce qu'on ecarte ici n'occupe ni l'ensemble ni la passe.
// `keep_files` : NULL = tous les fichiers ; sinon les seuls noms a retenir ("*.pdf"), vide = aucun.
int  grepset_walk(GrepSet *s, const char *dir, int recursive, int (*aborted)(void *), void *ctx,
                  const char *skip_dirs, const char *skip_files, const char *keep_files);

static inline const char *grepset_name(const GrepSet *s, int i) { return (const char *)s->strs.base + s->f[i].name_off; }
static inline const char *grepset_dir (const GrepSet *s, int i) { return (const char *)s->strs.base + s->f[i].dir_off;  }

// MASQUE DE NOMS : "*.c, *.h" -- des motifs separes par des virgules (ou, s'il n'y en a aucune,
// par des espaces : un motif peut alors contenir des espaces, "System Volume Information"), ou
// '*' vaut n'importe quoi et '?' un caractere. Un nom passe s'il correspond a l'un d'eux ; un
// masque vide laisse tout passer. Casse ignoree (ASCII). Pur.
int  grepset_mask_match(const char *name, const char *mask);

#endif // GREPSET_H
