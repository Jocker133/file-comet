#ifndef RENAMEBATCH_H
#define RENAMEBATCH_H

// Renommage de PLUSIEURS elements : la partie pure, sans disque ni interface.
//
// Tout est ici pour que ce soit TESTABLE. Renommer un lot est l'operation la plus dangereuse
// d'un gestionnaire de fichiers : elle touche cent elements d'un coup, et une regle fausse ne se
// voit qu'apres. L'apercu affiche et l'ecriture sur le disque passent par les memes fonctions :
// c'est la seule facon de garantir qu'on renomme bien ce qu'on a montre.

#define RB_NAME_MAX 260

// Coupe un nom en tige et extension, regle de l'Explorateur : le DERNIER point, et seulement
// s'il n'est pas en tete. ".gitignore" est un nom sans extension, pas une extension sans nom.
void rb_split_ext(const char *name, int is_dir, char *stem, int scap, char *ext, int ecap);

// Pourquoi un nom ne peut PAS etre pose sur le disque. Ces regles sont celles que Windows
// applique sans le dire : il refuse, et l'operation echoue au milieu du lot. Les connaitre
// AVANT de toucher au disque est ce que l'apercu apporte de plus utile. RB_DUP n'est pas une
// regle de Windows mais du lot : deux elements viseraient le meme nom (cf. rb_lines_check).
enum { RB_OK = 0, RB_EMPTY, RB_BADCHAR, RB_TRAILING, RB_RESERVED, RB_TOOLONG, RB_DUP };
int rb_validate(const char *name);

// --- Edition MULTI-CURSEURS (F2 sur plusieurs elements) --------------------------------------
// Chaque ligne garde SON nom, son curseur et son ancre de selection ; chaque geste s'applique a
// toutes, comme les curseurs multiples d'un editeur de code : taper "_final" l'ajoute a chaque
// nom, la ou se trouve son curseur ; Retour arriere retire un caractere a chacun. Les positions
// sont des offsets d'OCTET (UTF-8), jamais au milieu d'un caractere.
#define RB_EDIT_CAP 768                      // 255 caracteres UTF-16 tiennent en 765 octets
typedef struct { char name[RB_EDIT_CAP]; int caret, sel, is_dir; } RbLine;

// Ouverture : chaque curseur en fin de RADICAL (juste avant l'extension), rien de selectionne --
// ajouter un suffixe ne doit rien ecraser. `name` et `is_dir` sont poses par l'appelant.
void rb_lines_open(RbLine *v, int n);
// Remplace la selection de chaque ligne puis insere `s` (UTF-8) a son curseur. Borne a la
// capacite sans jamais couper un caractere.
void rb_lines_insert(RbLine *v, int n, const char *s);
void rb_lines_backspace(RbLine *v, int n);   // la selection, sinon le caractere a GAUCHE
void rb_lines_delete(RbLine *v, int n);      // la selection, sinon le caractere a DROITE
enum { RB_LEFT, RB_RIGHT, RB_HOME, RB_END };
// word = Ctrl (saut de mot, separateurs des noms de fichiers) ; extend = Maj (garde l'ancre).
void rb_lines_move(RbLine *v, int n, int how, int word, int extend);
void rb_lines_select_all(RbLine *v, int n);
// Souris : la ligne `from` vient de recevoir un clic (son curseur et son ancre ont deja bouge).
// Les AUTRES deplacent les leurs du meme nombre de CARACTERES -- ce que feraient les fleches --,
// bornes a leur nom.
void rb_lines_follow(RbLine *v, int n, int from, int dcaret, int dsel);
// Nombre de caracteres (signe) entre deux offsets d'un meme texte.
int  rb_char_delta(const char *s, int from, int to);
// Collage : une seule ligne (coupe au premier saut), sans caractere de controle ni interdit.
void rb_clean_text(const char *s, char *out, int cap);

// Verdict du lot, ligne par ligne (bad[i] : RB_OK, un code de rb_validate, ou RB_DUP). Seules
// les lignes CHANGEES (name != orig[i]) passent rb_validate : un nom deja sur le disque n'est
// pas a juger. RB_DUP : deux lignes du meme dossier (dirs[i], NULL = tous le meme) viseraient le
// meme nom, casse ignoree comme Windows -- y compris une ligne inchangee qu'une autre rejoindrait.
// Renvoie le nombre de lignes en defaut.
int  rb_lines_check(const RbLine *v, const char *const *orig, const char *const *dirs, int n,
                    unsigned char *bad);

#endif // RENAMEBATCH_H
