#ifndef RENAMEBATCH_H
#define RENAMEBATCH_H

// Renommage par LOT : la partie pure, sans disque ni interface.
//
// Le panneau construit chaque nouveau nom en deux etages appliques dans l'ordre : un MODELE fait
// le nom a partir de jetons, puis un REMPLACEMENT s'applique au resultat. Deux etages plutot que
// dix champs -- ca s'explique en une phrase et ca couvre ce qu'on fait reellement : prefixer,
// suffixer, numeroter, substituer.
//
// Tout est ici pour que ce soit TESTABLE. Le renommage par lot est l'operation la plus dangereuse
// d'un gestionnaire de fichiers : elle touche cent elements d'un coup, et une regle fausse ne se
// voit qu'apres. C'est aussi pourquoi le panneau montre un apercu -- mais un apercu ne vaut que
// si ce qu'il calcule est ce que le disque recevra.

#define RB_NAME_MAX 260

// Jetons reconnus dans le modele :
//   [nom]   le nom sans extension        [ext]  l'extension sans le point
//   [n]     un compteur, a partir de 1   [n3]   idem, complete a trois chiffres
//   [date]  la date fournie par l'appelant (il seul sait la lire du disque)
// Ce qui n'est pas un jeton connu reste tel quel : un modele n'echoue jamais, il ecrit ce qu'on
// a tape. Un crochet non ferme est du texte, pas une erreur a expliquer.
void rb_apply(const char *name, int is_dir, int index,
              const char *model, const char *find, const char *repl,
              const char *date, char *out, int cap);

// Pourquoi un nom ne peut PAS etre pose sur le disque. Ces regles sont celles que Windows
// applique sans le dire : il refuse, et l'operation echoue au milieu du lot. Les connaitre
// AVANT de toucher au disque est ce que le panneau apporte de plus utile.
enum { RB_OK = 0, RB_EMPTY, RB_BADCHAR, RB_TRAILING, RB_RESERVED, RB_TOOLONG };
int rb_validate(const char *name);

#endif // RENAMEBATCH_H
