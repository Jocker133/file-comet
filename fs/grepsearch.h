#ifndef GREPSEARCH_H
#define GREPSEARCH_H

// RECHERCHE DANS LE CONTENU : la SECONDE PASSE, parallele, sur l'index de recherche.
//
// Le parcours recursif (search.c) est une INDEXATION : il emet toutes les entrees du
// sous-arbre, et la requete n'est qu'un filtre en memoire, instantane a chaque frappe. Chercher
// dans le contenu ne peut pas etre instantane -- il faut ouvrir les fichiers -- mais il n'a pas
// besoin de re-parcourir le disque : l'index connait deja chaque chemin et chaque taille. Cette
// passe se repartit donc les entrees de l'index par tranches, chaque worker lit et cherche
// dans ses propres arenes, et le thread UI fusionne a la fin. Le filtre existant retient alors
// "a des correspondances" a la place de "le nom contient" -- et les mots-cles de la requete
// (type:, ext:, les pastilles) continuent de restreindre, comme pour les noms.
//
// Pourquoi une passe entiere plutot que fichier par fichier a la frappe : ouvrir cent mille
// fichiers a chaque caractere tape n'a pas de sens. La phrase se POSE (anti-rebond), puis la
// passe part, annulable par la frappe suivante comme l'indexation l'est deja.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "app.h"    // Pane, MAX_TABS
#include "grep.h"

#define GREP_PER_FILE    200          // correspondances gardees par fichier
#define GREP_HITS_MAX    200000       // au total (~55 Mo d'extraits) ; au-dela on s'arrete, et on le dit
#define GREP_MAX_BYTES   (8u << 20)   // fichier plus gros : saute. Un texte de plus de 8 Mo est un
                                      // journal ou un export, rarement ce qu'on cherche ; ce sera
                                      // un reglage, pas une constante
#define GREP_DEBOUNCE_MS 250.0        // la pause qui separe deux mots quand on tape

// Generation PAR ONGLET : chaque job la relit pour s'arreter tot des qu'une autre passe (ou
// une annulation) la supersede -- meme mecanisme que g_search_cur_gen.
extern volatile LONG g_grep_cur_gen[MAX_TABS];

// Thread UI. `phrase` = ce qu'on cherche (mots-cles deja retires, cf. query_phrase).
void grep_request(Pane *pane, int idx, const char *phrase);
// Annule la passe en vol s'il y en a une, ATTEND ses workers, oublie ses resultats.
void grep_cancel(Pane *pane, int idx);
// Une passe terminee ? On fusionne et on re-filtre.
void grep_consume(void);
// Anti-rebond : lance la passe quand la phrase tapee s'est posee. A appeler a chaque image.
void grep_tick(Pane *pane, int idx);
// Correspondances d'une entree de search_files (0 si aucune ; *out = la premiere).
int  grep_entry_hits(const Pane *pane, int ei, const GrepHit **out);
// Liberation complete (tab_free).
void grep_free_pane(Pane *pane, int idx);

#endif // GREPSEARCH_H
