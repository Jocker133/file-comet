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

// Nom NUMEROTE : "base (i).ext". C'est ce que fait l'Explorateur quand on renomme plusieurs
// elements d'un coup, et c'est tout ce qu'on fait pour l'instant -- un langage a jetons servait
// le cas rare (recomposer, numeroter a partir de N) au prix du cas courant, qui est simplement de
// donner un nom commun a un lot. Chaque fichier garde SON extension : un lot melange ne doit pas
// se retrouver avec l'extension du premier.
void rb_numbered(const char *base, const char *ext, int index, char *out, int cap);

// Coupe un nom en tige et extension, regle de l'Explorateur : le DERNIER point, et seulement
// s'il n'est pas en tete. ".gitignore" est un nom sans extension, pas une extension sans nom.
void rb_split_ext(const char *name, int is_dir, char *stem, int scap, char *ext, int ecap);

// Le NOM COMMUN que va porter le lot, tire de ce qui est TAPE dans le champ. `orig_name` est le
// nom qui remplissait le champ a l'ouverture : son extension, et elle seule, est retiree si elle
// est encore la. Taper "vacances" sur "gamma.pdf" donne donc "vacances" et non "vacances.pdf",
// alors que taper "notes.v2" garde son ".v2" -- une regle qui se contenterait de couper au
// dernier point ne saurait pas distinguer les deux.
//
// L'apercu affiche dans la liste et l'ecriture sur le disque appellent tous deux cette fonction :
// c'est la seule facon de garantir qu'on renomme bien ce qu'on a montre.
void rb_common_base(const char *typed, const char *orig_name, char *out, int cap);

// Pourquoi un nom ne peut PAS etre pose sur le disque. Ces regles sont celles que Windows
// applique sans le dire : il refuse, et l'operation echoue au milieu du lot. Les connaitre
// AVANT de toucher au disque est ce que le panneau apporte de plus utile.
enum { RB_OK = 0, RB_EMPTY, RB_BADCHAR, RB_TRAILING, RB_RESERVED, RB_TOOLONG };
int rb_validate(const char *name);

#endif // RENAMEBATCH_H
