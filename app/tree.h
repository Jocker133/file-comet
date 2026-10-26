#ifndef TREE_H
#define TREE_H

// Vue arborescente (mode Details) : pliage/depliage de dossiers EN PLACE. Un dossier deplie
// est scanne et garde en cache (liste chainee TreeDir accrochee au panneau) tant qu'il reste
// ouvert ; tree_flatten reconstruit chaque frame la liste d'affichage aplatie (p->disp) a
// partir du dossier racine + des dossiers deplies. Extrait de main.c dans tree.c.

#include "app.h"   // Pane, TreeDir, DispRow

#define TREE_INDENT (16.0f * g_dpi_scale)   // decalage horizontal par niveau (partage avec le rendu de main.c)
#define TREE_CHEV_W (16.0f * g_dpi_scale)   // largeur de la colonne du chevron (avant l'icone)

void tree_free_all(Pane *p);                      // libere tous les dossiers deplies du panneau
void tree_toggle_path(Pane *p, const char *path); // plie/deplie le dossier `path`
int  tree_is_expanded(Pane *p, const char *path);  // le dossier est-il deplie ?
void tree_expand_path(Pane *p, const char *path);   // deplie (si pas deja) -- anim de revelation
// Deplie pour REVELER une correspondance du filtre. Un dossier deja ouvert par l'utilisateur
// garde son statut : le filtre n'a pas a se l'approprier, sinon il le refermerait en partant.
void tree_expand_auto(Pane *p, const char *path);
// Referme tout ce que le filtre avait ouvert, et rien d'autre. Le pliage appartient a
// l'utilisateur : ce qu'il a ouvert lui-meme reste ouvert.
// Renvoie le nombre de dossiers refermes : l'appelant doit redessiner si c'est non nul, sinon
// l'arbre se referme en memoire pendant que l'ecran garde l'image d'avant.
int  tree_collapse_auto(Pane *p);
void tree_collapse_path(Pane *p, const char *path); // replie -- commit differe de l'anim
void tree_flatten(Pane *p);
// Recharge un dossier deplie en place (renommage/creation dans une branche). Reconstruit disp.
void tree_rescan_path(Pane *p, const char *path);
// Compteurs "correspondances / total" sur l'arbre CONNU (racine + deplies). A utiliser plutot
// que la liste filtree plate des que la vue arbre est active : elle ne connait que la racine.
void tree_count_matches(Pane *p, int *nfold, int *nfil, int *sfold, int *sfil);                       // (re)construit p->disp depuis racine + deplies

// Chronologie : (re)construit p->disp par SECTIONS de date de modification (en-tetes
// repliables). Meme contrat que tree_flatten ; appele quand pane->group_date est actif.
void timeline_flatten(Pane *p);
// Regroupement : (re)construit p->disp par sections selon p->group_date (date, type, taille).
// Meme contrat que tree_flatten ; la date passe par timeline_flatten.
void group_flatten(Pane *p);
// Clic sur un en-tete de section : plie ou deplie sa section (`id` = DispRow.depth de l'en-tete).
void group_header_toggle(Pane *p, int id);
// Change de regroupement (GROUP_*). Les lignes changent de place : le focus est retenu par son
// CHEMIN et retrouve a la reconstruction, et les sections repliees de l'ancien mode oubliees.
void group_set_mode(Pane *p, int mode);

// CASCADE : le contenu d'un dossier AUTRE que le courant (une colonne voisine), liste a la
// premiere demande puis garde -- sans les elements caches, trie comme le panneau. NULL si le
// dossier ne se liste pas. `sorted[0..count)` = les entrees a montrer, dans l'ordre.
TreeDir *miller_dir(Pane *p, const char *path);
// Oublie les dossiers de la cascade qui ne sont pas dans `keep` (ceux qu'on ne montre plus).
void miller_keep(Pane *p, char (*keep)[1024], int nkeep);
void miller_free_all(Pane *p);

#endif // TREE_H
