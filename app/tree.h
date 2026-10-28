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

// ARBRE DE LA BARRE LATERALE : les dossiers sous les lecteurs de "Ce PC". Une branche depliee
// l'est soit par la NAVIGATION (le chemin du dossier courant), soit A LA MAIN. Les premieres se
// replient d'elles-memes quand on n'est plus dessous ; les secondes restent jusqu'a ce qu'on
// les replie. Les listes sont lues en arriere-plan : un lecteur lent ne fige jamais la barre.
enum { SBT_CLOSED = 0, SBT_NAV = 1, SBT_HAND = 2 };
typedef struct SbtKid {
    const char   *name;      // UTF-8, valable jusqu'au prochain sbt_pump
    int           off;       // (interne) position du nom dans le bloc du resultat
    unsigned char hidden, system;
    unsigned char arc;       // une archive : elle se deplie comme un dossier
    unsigned char noprobe;   // (interne) contenu non sonde (en ligne seulement, archive)
    unsigned char inarc;     // dossier DANS une archive : pas sur le disque (icone generique)
    unsigned char sub;       // 0 = inconnu, 1 = a des sous-dossiers, 2 = caches seulement, 3 = aucun
} SbtKid;

int  sbt_path_eq(const char *a, const char *b);        // sans la casse ni la barre finale
int  sbt_path_under(const char *path, const char *anc); // path == anc ou descendant
void sbt_join(const char *dir, const char *name, char *out, int cap);
void sbt_pump(void);                       // adopte les listes arrivees, oublie celles des branches refermees
int  sbt_is_open(const char *path);        // SBT_*
int  sbt_open_under(const char *path);     // une branche STRICTEMENT dessous est-elle depliee ?
void sbt_toggle(const char *path);         // geste : deplier a la main / replier
// Navigation : `dir` est le dossier courant, `root` le lecteur qui le contient (NULL = aucun).
// Deplie le chemin root..parent(dir), replie ce que la navigation avait ouvert ailleurs.
// Ne fait rien tant que `dir` et `root` ne changent pas ; 1 quand ils viennent de changer.
int  sbt_follow(const char *root, const char *dir);
int  sbt_reveals(const char *root, const char *dir);   // la ligne de `dir` est-elle a l'ecran ?
// Enfants d'une branche : leur nombre (*kids valable jusqu'au prochain sbt_pump), ou -1 tant
// que la premiere lecture n'est pas arrivee (lancee ici au besoin). *slow : elle traine.
int  sbt_kids(const char *path, const SbtKid **kids, int *slow);
void sbt_dir_changed(const char *dir);     // le disque a change : relire (l'ancienne liste reste)
int  sbt_loading(void);                    // branches dont la PREMIERE lecture n'est pas arrivee
// Persistance : les branches ouvertes A LA MAIN (celles de la navigation se reconstruisent).
int         sbt_hand_count(void);
const char *sbt_hand_at(int i);
void        sbt_hand_load(const char *path);

#endif // TREE_H
