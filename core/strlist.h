#ifndef STRLIST_H
#define STRLIST_H

// LISTE DE CHAINES (chemins, noms...) qui naissent et meurent ENSEMBLE : un lot a copier, les
// fichiers deposes, le contenu du presse-papiers. Les chaines sont rangees dans des blocs, par
// avancement de curseur comme dans une arene ; on libere tout d'un coup (strlist_free). Plus de
// _strdup par element, ni de boucle de liberation, ni de "ne compter que ce qui a ete copie".
//
// Pas une Arena (ui/arena.h) : celle-ci arrete le processus quand la memoire manque et reserve
// une plage FIXE a la creation. Une liste construite a partir d'une selection n'a pas de taille
// previsible, et l'operation qui la fabrique doit pouvoir RENONCER : ici un ajout refuse rend 0
// et laisse la liste intacte. Les blocs sont pris sur le tas, a la demande, sans plafond.
//
// Une StrList a zero (memset, calloc, = {0}) est une liste vide valide. Elle se TRANSMET par
// valeur : copier la structure donne la possession ; remettre la source a zero (strlist_take).

#include <stddef.h>   // size_t, wchar_t

#ifdef __cplusplus
extern "C" {
#endif

typedef struct StrBlock StrBlock;

typedef struct StrList {
    char    **v;      // les chaines, dans l'ordre d'ajout (v[i] NULL si ajoute NULL)
    int       n, cap;
    StrBlock *blk;    // stockage des chaines (blocs chaines, le plus recent en tete)
} StrList;

// Copie `s` en fin de liste (NULL est garde tel quel). 1 = ajoute ; 0 = memoire refusee, la
// liste est inchangee.
int  strlist_add(StrList *l, const char *s);
// Les `len` premiers octets de `s`, termines par un zero.
int  strlist_add_n(StrList *l, const char *s, size_t len);
// Une chaine LARGE (UTF-16 sous Windows), convertie en UTF-8. Une moitie de paire de
// substitution isolee devient U+FFFD.
int  strlist_add_w(StrList *l, const wchar_t *w);
// Les `n` chaines de `v`, TOUTES ou aucune : 0 = memoire refusee, la liste revient a sa longueur
// d'avant. Pour un lot qui n'a de sens qu'entier (une selection a glisser, a supprimer...).
int  strlist_add_all(StrList *l, const char *const *v, int n);
// Libere tout et remet la liste a zero (reutilisable).
void strlist_free(StrList *l);
// Rend la liste et remet `l` a zero : la possession passe a celui qui recoit.
StrList strlist_take(StrList *l);

#ifdef __cplusplus
}
#endif

#endif
