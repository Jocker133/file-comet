#ifndef GITFMT_H
#define GITFMT_H

// Formats d'un depot Git, lus SANS lancer git : index, objets (arbres, commits), paquets et
// deltas, regles .gitignore, fichier de config. Fonctions PURES : elles travaillent sur des
// tampons en memoire, jamais sur le disque -- c'est fs/gitstat.c qui lit les fichiers. D'ou des
// tests qui fabriquent leurs tampons a la main, sans depot ni git installe.
//
// Seul le hachage SHA-1 est pris en charge (le format par defaut). Un depot SHA-256 se
// reconnait a sa config (extensions.objectformat) et l'appelant renonce.

#include <stddef.h>

// ============================== Index (.git/index) ==============================

#define GIX_ASSUME_VALID  1   // "assume-unchanged" : git ne compare plus le fichier
#define GIX_SKIP_WORKTREE 2   // hors de la copie de travail (sparse-checkout)
#define GIX_INTENT_TO_ADD 4   // "git add -N" : annonce, sans contenu

typedef struct {
    const char    *path;      // chemin relatif a la racine, separateurs '/', NUL-termine (dans pool)
    unsigned int   path_len;
    unsigned int   mtime_s, mtime_ns;
    unsigned int   size;      // taille sur disque au moment de l'enregistrement (tronquee a 32 bits)
    unsigned int   mode;      // 0100644, 0100755, 0120000 (lien), 0160000 (sous-module)
    unsigned char  sha[20];
    unsigned char  stage;     // 0 = normal ; 1..3 = cotes d'un conflit de fusion
    unsigned char  flags;     // GIX_*
} GitIndexEntry;

// Une entree du "cache-tree" (extension TREE) : l'empreinte d'arbre que le dossier `path` aurait
// si on le commitait maintenant. Quand elle egale celle du meme dossier dans HEAD, rien n'a ete
// indexe dessous : pas besoin de relire l'arbre de HEAD a cet endroit.
typedef struct {
    const char    *path;          // "" = racine, sinon "dir/sous/" (barre finale)
    unsigned int   path_len;
    int            entry_count;   // -1 = invalide (quelque chose a ete indexe dessous)
    unsigned char  sha[20];
} GitCacheTree;

typedef struct {
    int            version;       // 2, 3 ou 4
    int            count;
    GitIndexEntry *e;             // tries par chemin (octets) puis par stage, comme dans le fichier
    int            ntree;
    GitCacheTree  *tree;          // triees par chemin (cf. gitidx_tree_find)
    char          *pool;          // tous les chemins : l'index ne pointe jamais dans le tampon source
    int            unsupported;   // index scinde (extension "link") : entrees ailleurs, on renonce
} GitIndex;

// 1 = OK ; 0 = pas un index, tronque, ou somme de controle fausse (lecture pendant une ecriture :
// l'appelant reessaie). Le tampon source peut etre libere ensuite.
int  gitidx_parse(const unsigned char *buf, size_t n, GitIndex *out);
void gitidx_free(GitIndex *ix);
// Premiere entree portant exactement ce chemin (tous stages confondus), ou -1.
int  gitidx_find(const GitIndex *ix, const char *path, size_t len);
// Plage [*lo, *hi) des entrees dont le chemin commence par `prefix`.
void gitidx_prefix_range(const GitIndex *ix, const char *prefix, size_t len, int *lo, int *hi);
// Entree du cache-tree pour ce dossier ("" ou "dir/"), ou NULL.
const GitCacheTree *gitidx_tree_find(const GitIndex *ix, const char *prefix, size_t len);

// ============================== Objets ==============================

enum { GIT_OBJ_COMMIT = 1, GIT_OBJ_TREE = 2, GIT_OBJ_BLOB = 3, GIT_OBJ_TAG = 4,
       GIT_OBJ_OFS_DELTA = 6, GIT_OBJ_REF_DELTA = 7 };

// En-tete d'un objet "libre" decompresse : "blob 123\0". 1 = OK.
int gitobj_header(const unsigned char *buf, size_t n, int *type, size_t *size, size_t *hdrlen);

typedef struct {
    unsigned int         mode;
    const char          *name;
    size_t               name_len;
    const unsigned char *sha;
} GitTreeEnt;
// Entree suivante d'un objet arbre ("<mode> <nom>\0<20 octets>"). 1 = entree, 0 = fin, -1 = corrompu.
int gittree_next(const unsigned char **p, const unsigned char *end, GitTreeEnt *out);
// Arbre d'un commit (sa premiere ligne "tree <hex>"). 1 = OK.
int gitcommit_tree(const unsigned char *body, size_t n, unsigned char sha[20]);

// Applique un delta de paquet a sa base. Renvoie la taille du resultat (*out = malloc, a liberer)
// ou -1 si le delta est corrompu ou ne correspond pas a la base.
long long gitdelta_apply(const unsigned char *base, size_t bn,
                         const unsigned char *delta, size_t dn, unsigned char **out);

// Cherche un objet dans un fichier .idx de paquet (versions 1 et 2). 1 = trouve (*off = position
// dans le .pack), 0 = absent, -1 = idx illisible.
int gitpack_idx_find(const unsigned char *idx, size_t n, const unsigned char sha[20],
                     unsigned long long *off);
// En-tete d'une entree de paquet : type (GIT_OBJ_*) et taille DECOMPRESSEE. 1 = OK.
int gitpack_entry(const unsigned char *p, size_t n, int *type, unsigned long long *size, size_t *hdrlen);
// Distance arriere d'un OFS_DELTA vers sa base. 1 = OK.
int gitpack_ofs(const unsigned char *p, size_t n, unsigned long long *ofs, size_t *len);

// ============================== Empreintes ==============================

// Empreinte d'un fichier tel que git l'enregistrerait : SHA-1 de "blob <taille>\0<contenu>".
void gitblob_sha1(const void *data, size_t n, unsigned char out[20]);
// Idem apres conversion des fins de ligne CRLF -> LF : ce que git stocke pour un fichier texte
// quand core.autocrlf (ou .gitattributes) normalise les fins de ligne.
void gitblob_sha1_lf(const void *data, size_t n, unsigned char out[20]);

int  githex_to_sha(const char *hex, unsigned char sha[20]);   // 40 chiffres hex -> 1
void gitsha_to_hex(const unsigned char sha[20], char hex[41]);

// ============================== .gitignore ==============================

#define GIGN_NEGATE   1   // "!motif" : re-inclut
#define GIGN_DIRONLY  2   // "motif/" : ne vise que les dossiers
#define GIGN_BASENAME 4   // pas de '/' : compare au seul NOM, a toute profondeur

typedef struct { char *pat; unsigned int flags; } GitPat;

typedef struct {
    GitPat *p;
    int     n, cap;
    char    base[1024];   // dossier du .gitignore, relatif a la racine ("" = racine)
    size_t  base_len;
} GitIgnoreList;

// Ajoute les regles d'un texte de .gitignore (ou info/exclude). `base` : dossier du fichier.
void gitign_parse(GitIgnoreList *l, const char *text, size_t n, const char *base);
void gitign_free(GitIgnoreList *l);
// Verdict d'UNE liste pour `relpath` (relatif a la racine, '/') : 1 = ignore, 0 = re-inclus par
// un "!", -1 = aucune regle ne s'applique (la liste de priorite inferieure decide).
int  gitign_match_list(const GitIgnoreList *l, const char *relpath, int is_dir, int icase);
// Correspondance de motif a la maniere de git (wildmatch, mode chemin) : '*' et '?' ne
// franchissent pas '/', "**" entre deux '/' couvre zero ou plusieurs dossiers. 1 = correspond.
int  gitwildmatch(const char *pat, const char *text, int icase);

// ============================== Config ==============================

// Valeur de section.cle (ou section "sous".cle si `sub` != NULL). La DERNIERE occurrence gagne,
// comme dans git. Une cle sans "=" vaut "true". 1 = trouvee.
int gitcfg_get(const char *text, size_t n, const char *section, const char *sub, const char *key,
               char *out, size_t cap);
// "true/yes/on/1" -> 1, "false/no/off/0" -> 0, sinon `def`.
int gitcfg_bool(const char *v, int def);

#endif // GITFMT_H
