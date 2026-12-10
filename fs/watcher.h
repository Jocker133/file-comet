#ifndef WATCHER_H
#define WATCHER_H

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

// Surveillance de PLUSIEURS dossiers via un thread dedie (un ReadDirectoryChangesW
// par dossier, tous attendus ensemble par WaitForMultipleObjects). A chaque
// changement, le thread memorise le dossier concerne et poste `notify_msg` a `hwnd` ;
// l'UI recupere la liste via watcher_take_changes et re-scanne les panneaux voulus.
// Meme esprit que le scan async (un producteur sur son thread qui reveille l'UI),
// avec un thread persistant.

#define WATCH_MAX 32   // nombre max de dossiers surveilles simultanement (A2 : tous les onglets)

// Demarre le thread de surveillance (aucun dossier au depart).
void watcher_start(HWND hwnd, UINT notify_msg);

// Definit l'ENSEMBLE des dossiers a surveiller (chemins UTF-8). Thread-safe ; ne fait
// rien si l'ensemble est inchange cote appelant (a lui de ne pas appeler pour rien).
void watcher_set_dirs(const char *const *dirs, int n);

// Recupere (et vide) la liste des dossiers ayant change depuis le dernier appel.
// Copie jusqu'a `max` chemins dans `out` ; renvoie le nombre copie. `structural` (ou NULL) recoit,
// par dossier, 1 si sa STRUCTURE a change -- un element ajoute, supprime ou renomme, ou un detail
// que Windows n'a pas pu livrer en entier -- et 0 si seuls des elements existants ont ete modifies
// (taille, dates, attributs) : ceux-la se reportent sans relire le dossier.
int  watcher_take_changes(char (*out)[1024], unsigned char *structural, int max);

// Chemins COMPLETS des fichiers touches depuis le dernier appel. Le veilleur signalait jusqu'ici
// le seul DOSSIER, en jetant le detail que Windows lui donnait pourtant. Consequence : ecrire un
// fichier dans un dossier de deux cents photos jetait les deux cents miniatures, et il fallait
// toutes les re-extraire -- a chaque rafale d'ecriture. Le detail sert a n'invalider que ce qui
// a reellement change.
//
// `*lost` revient a 1 quand le detail n'est PAS fiable : tampon de notification deborde (Windows
// ne dit alors plus QUOI a change, seulement que quelque chose a change), ou plus de noms que la
// liste n'en tient. Dans ce cas l'appelant doit retomber sur une invalidation par dossier --
// perdre le detail ne doit jamais faire garder une miniature perimee.
//
// `acts` (ou NULL) recoit, par chemin, ce qui lui est arrive (WATCH_ACT_*), DANS L'ORDRE : un
// meme nom peut apparaitre plusieurs fois (ajoute puis supprime, renomme deux fois...). Seules
// les modifications repetees sont fondues. 1024 evenements par lot : une copie de quelques
// centaines de fichiers tient dans un lot, au-dela le detail est declare perdu.
#define WATCH_FILES_MAX 1024
enum { WATCH_ACT_MODIFY = 0, WATCH_ACT_ADD, WATCH_ACT_REMOVE, WATCH_ACT_RENAME_OLD, WATCH_ACT_RENAME_NEW };
int  watcher_take_files(char (*out)[1024], unsigned char *acts, int max, int *lost);

// Idem pour les dossiers surveilles qui ont DISPARU (supprimes ou renommes), par opposition a
// ceux qui sont seulement injoignables (support retire, partage tombe). La distinction compte :
// l'indisponibilite se resout souvent toute seule -- et la reprise automatique est deja la pour
// ca -- alors qu'une suppression, jamais. Chaque dossier n'est signale QU'UNE FOIS tant que
// l'ensemble surveille ne change pas : sans ca, les retentatives republieraient sans fin.
int  watcher_take_gone(char (*out)[1024], int max);

// Arrete le thread et le joint.
void watcher_stop(void);

#endif // WATCHER_H
