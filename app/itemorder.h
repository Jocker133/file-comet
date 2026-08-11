#ifndef ITEMORDER_H
#define ITEMORDER_H

// Ordre MANUEL d'un dossier : la suite de ses noms, telle que l'utilisateur les a rangés.
// Un dossier a un ordre manuel ou n'en a pas -- itemorder_has() est l'etat, il n'y a pas de
// drapeau separe dans le panneau. Un drapeau et une liste peuvent se contredire ; une donnee
// seule, non.
//
// L'ordre stocke est COMPLET (tous les noms affiches au moment du deplacement), pas seulement
// les elements deplaces : une position est relative a tout le reste, on ne peut pas la decrire
// sans le reste. Corollaire utile : reecrire l'ordre a chaque deplacement elague au passage les
// noms des fichiers disparus.

#include "files.h"   // FileList (tri)

#define ITEMORDER_MAX_DIRS 256

int  itemorder_has(const char *dir);
void itemorder_clear(const char *dir);

// Range l'ordre de `dir` : names[i] = i-eme nom affiche. n <= 0 revient a itemorder_clear.
void itemorder_set(const char *dir, const char *const *names, int n);

// Trie `indices` (vers list->entries) selon l'ordre range pour `dir`. Les entrees absentes de
// l'ordre -- fichiers apparus depuis -- vont EN FIN, dans l'ordre de tri normal : une nouveaute
// ne peut pas avoir de place voulue, et la fin est le seul endroit qui ne bouscule rien.
// Sans effet si `dir` n'a pas d'ordre manuel.
void itemorder_sort(const char *dir, const FileList *list, int *indices, int count,
                    SortCol fallback_col, int fallback_desc);

// Deplace d'UN cran, vers `dir` (-1 = vers le haut, +1 = vers le bas), les elements marques dans
// `idx` (n positions). `sel` est indexe par INDICE D'ENTREE, pas par position : sel[idx[i]] dit
// si la position i est selectionnee. C'est ce qui permet de permuter `idx` sans avoir a permuter
// `sel` en parallele. Renvoie 1 si quelque chose a bouge.
//
// Une suite d'elements selectionnes se deplace d'un bloc : c'est l'element NON selectionne qui
// les enjambe. A B C D, on descend B et C -> A D B C. Un bloc colle au bord ne bouge pas, sans
// empecher les autres de bouger.
int itemorder_shift(int *idx, const unsigned char *sel, int n, int dir);

// Renommer un element n'en fait pas un autre : il garde son rang. Sans effet si `dir` n'a pas
// d'ordre range, ou si `old_name` n'y figure pas.
void itemorder_rename(const char *dir, const char *old_name, const char *new_name);

// Retire de l'ordre de `dir` les noms qui ne figurent plus dans `names` : un scan reussi est la
// verite sur le contenu d'un dossier. C'est ce qui fait disparaitre le rang d'un fichier
// supprime, quel qu'en soit l'auteur. A n'appeler qu'apres une lecture REUSSIE.
// Renvoie le nombre de noms retires (0 = rien a ecrire).
int itemorder_prune(const char *dir, const char *const *names, int n);

// Parcours pour la persistance.
int         itemorder_dirs(void);
const char *itemorder_dir_at(int i);
int         itemorder_count_at(int i);
const char *itemorder_name_at(int i, int k);

#endif // ITEMORDER_H
