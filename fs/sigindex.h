#ifndef SIGINDEX_H
#define SIGINDEX_H

#include <stddef.h>

// L'INDEX PERSISTANT de la recherche dans le contenu -- un index qui n'est jamais la verite.
//
// Le disque reste la verite pour l'ensemble des fichiers (le parcours), et le grep reste la
// verite pour les correspondances. L'index ne sert qu'a ECARTER : pour un fichier qu'il connait
// et qui n'a pas change (meme date, meme taille), il sait dire "c'est un binaire" ou "ce texte
// ne peut pas contenir cette phrase" -- et seuls les candidats sont lus. Un faux positif coute
// une lecture, jamais une erreur ; un fichier supprime n'est plus liste par le parcours, donc
// jamais candidat ; un fichier modifie a une autre date, donc l'index se tait.
//
// La SIGNATURE d'un fichier est un filtre de Bloom des trigrammes de son texte REPLIE -- la
// meme forme que celle sur laquelle le grep cherche (minuscules ; accents retires sur les
// lignes qui en ont) -- dimensionne sur le nombre de trigrammes distincts, plafonne. Une
// phrase cherchee donne ses trigrammes : s'il en manque un, le fichier ne la contient pas.
//
// Le FICHIER d'index (un par racine de portee) est en ajout seul : un enregistrement par
// fichier, le plus recent l'emporte, compaction quand les morts pesent plus que les vivants.
// Charge en memoire d'un bloc ; les lectures viennent de plusieurs threads, les ajouts d'un
// seul, jamais pendant une lecture -- c'est l'appelant qui l'ordonne.

enum { SIG_TEXT = 0, SIG_NOTEXT = 1 };   // NOTEXT : binaire, scanne, chiffre -- rien a y lire

// --- Signatures (pur) ---
// Construit la signature du texte : `*bloom` (malloc, a liberer) de `*bits` bits, et le nombre
// de trigrammes distincts vus (`*distinct`, facultatif). 0 si echec.
int  sig_build(const char *text, size_t n, unsigned char **bloom, unsigned *bits, unsigned *distinct);
// Un filtre SATURE ne sert plus a rien : trop de trigrammes pour sa taille, il repond "peut-etre"
// a tout. Autant ne pas l'enregistrer -- le fichier sera lu, comme sans index.
int  sig_saturated(unsigned bits, unsigned distinct);

// Une phrase REPLIEE, prete a etre testee contre des signatures. n = 0 : trop courte pour
// filtrer (moins de trois octets) -- tout fichier est alors candidat.
typedef struct SigQuery { unsigned ha[512], hb[512]; int n; } SigQuery;
void sig_query(SigQuery *q, const char *folded_needle);
int  sig_may_contain(const unsigned char *bloom, unsigned bits, const SigQuery *q);

// --- L'index ---
typedef struct SigIndex SigIndex;
typedef struct SigRec {
    unsigned long long   mtime, size;
    int                  kind;      // SIG_*
    unsigned             bits;
    const unsigned char *bloom;
} SigRec;

// Charge l'index `path` (cree vide s'il n'existe pas ; compacte s'il le faut). NULL si echec.
SigIndex *sigindex_open(const char *path);
void      sigindex_close(SigIndex *ix);

// L'enregistrement de `abs_path` s'il existe ET porte cette date et cette taille ; NULL sinon.
// Lecture pure, depuis n'importe quel thread.
int  sigindex_lookup(const SigIndex *ix, const char *abs_path, unsigned long long mtime,
                     unsigned long long size, SigRec *out);

// Fabrique un enregistrement (malloc, format du fichier) ; `bloom` peut etre NULL (NOTEXT).
unsigned char *sigrec_make(const char *abs_path, unsigned long long mtime, unsigned long long size,
                           int kind, const unsigned char *bloom, unsigned bits, size_t *out_len);
// Ajoute un enregistrement a l'index en memoire (en prend possession) ; il attend d'etre ecrit.
// A appeler quand aucune lecture n'est en cours. Refuse (et libere) au-dela du budget.
void sigindex_add(SigIndex *ix, unsigned char *rec, size_t len);
// Ajoute un LOT dans l'ordre de ce qu'il rapporte par octet : les binaires d'abord (le plus
// petit enregistrement, une ouverture epargnee a chaque passe), puis les textes par taille de
// filtre croissante. Quand le budget ne suffit pas, c'est ce qui decide de ce qu'on retient.
// Prend possession de tout ; renvoie le nombre retenu.
int  sigindex_add_sorted(SigIndex *ix, unsigned char **recs, size_t *lens, int n);
// Le budget par racine (octets), et sa surcharge pour les tests.
size_t sigindex_budget(void);
void   sigindex_set_budget(size_t bytes);
// Ecrit ce qui attend a la fin du fichier. Peut tourner sur un autre thread que les ajouts :
// la file d'attente est protegee. 1 = OK.
int  sigindex_flush(SigIndex *ix);

int    sigindex_full(const SigIndex *ix);      // budget atteint : inutile de signer davantage
int    sigindex_count(const SigIndex *ix);     // enregistrements vivants
size_t sigindex_bytes(const SigIndex *ix);     // taille en memoire

#endif // SIGINDEX_H
