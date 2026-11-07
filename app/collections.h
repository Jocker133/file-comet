#ifndef COLLECTIONS_H
#define COLLECTIONS_H

// COLLECTIONS : des ensembles nommes d'elements, ranges par l'utilisateur, sans rien copier sur
// le disque. Une collection n'est pas un dossier -- ses membres continuent de vivre la ou ils
// sont, et un meme fichier peut appartenir a plusieurs collections.
//
// Ce module = le MODELE DE DONNEES uniquement (le store et ses acces). Le rendu -- le bouton, le
// panneau, le fil d'Ariane, le listing -- reste dans main.c, comme pour les marque-pages.
//
// L'IDENTITE D'UNE COLLECTION EST SON NUMERO, pas son nom. L'historique de navigation, la
// session et les onglets retiennent une collection sous la forme "::col:7" ; si le nom servait de
// cle, le renommer casserait tout ce qui la designe -- et renommer une collection est justement
// ce qu'on fait le plus souvent apres l'avoir creee a la volee.
//
// L'IDENTITE D'UN MEMBRE EST SON CHEMIN, comme pour les couleurs de reperage. Le chemin n'est pas
// une identite stable en soi -- renommer un fichier en fait un autre aux yeux du store -- et c'est
// pour ca que le renommage previent le store (collections_path_renamed), exactement comme il
// previent deja les couleurs. Les deux ont le meme defaut et la meme parade.
//
// UN MEMBRE INTROUVABLE N'EST PAS RETIRE. C'est la seule regle qui separe vraiment ce module des
// couleurs de reperage, qui elaguent au contraire ce qui a disparu d'un scan reussi. Une
// collection est un rangement que l'utilisateur a fabrique a la main : debrancher un disque
// externe la viderait en silence, et il n'aurait aucun moyen de savoir ce qu'elle contenait.
// Le membre absent se montre grise, et se retire sur demande.

#define COL_MAX      64      // collections (au-dela, une liste ne se parcourt plus a l'oeil)
#define COL_NAME_MAX 64

int         col_count(void);              // nombre de collections
int         col_id_at(int idx);           // numero de la collection rangee en `idx`, ou -1
int         col_index(int id);            // rang de la collection `id`, ou -1 si elle n'existe plus
const char *col_name(int id);             // nom, ou "" si le numero est inconnu

// Cree une collection et renvoie son numero (-1 si la table est pleine). Le nom n'a pas a etre
// unique : deux collections homonymes restent deux collections distinctes, et c'est a
// l'utilisateur de s'y retrouver -- refuser un doublon obligerait a inventer un message d'erreur
// au milieu d'un glisser-deposer.
int  col_create(const char *name);
void col_set_name(int id, const char *name);
void col_delete(int id);

int         col_item_count(int id);
const char *col_item(int id, int k);      // chemin absolu du k-ieme membre, ou NULL
int         col_contains(int id, const char *path);
int         col_add(int id, const char *path);      // 1 = ajoute, 0 = deja present ou refuse
int         col_remove(int id, const char *path);   // 1 = retire, 0 = absent

// Dans combien de collections cet element se trouve-t-il ? Sert a marquer les elements deja
// ranges : sans ce reperage, on ajoute deux fois le meme fichier sans jamais s'en apercevoir.
int  col_membership(const char *path);

// --- ETIQUETTES -----------------------------------------------------------------------------
// A l'ecran, une collection s'appelle une ETIQUETTE : elle porte une couleur, et chaque ligne de
// la liste montre en pastilles celles qu'elle porte. C'est le meme objet -- un ensemble nomme de
// chemins -- vu depuis le fichier plutot que depuis l'ensemble.
//
// Palette proposee : douze teintes MOYENNES, lisibles sur fond clair comme sur fond sombre. La
// couleur est stockee en RVB, pas en indice : un selecteur libre pourra s'ajouter sans rien
// invalider.
#define COL_PALETTE_N 12
extern const unsigned col_palette[COL_PALETTE_N];

unsigned col_color(int id);                       // 0xFFRRGGBB ; jamais 0 pour une etiquette existante
void     col_set_color(int id, unsigned argb);

// Etiquettes portees par un chemin : bit k = la collection de RANG k (l'ordre de la barre
// laterale, COL_MAX = 64 tient dans le masque). Lu a chaque ligne visible, a chaque image : une
// table de hachage tenue a jour a chaque modification, pas un parcours des membres.
unsigned long long col_mask_of(const char *path);

// Numero de la collection dont le nom repond a `name` (casse indifferente ; '_' vaut une espace,
// pour qu'un nom compose s'ecrive d'un seul mot dans une requete), ou -1.
int col_find_name(const char *name);

// Pose ou retire une etiquette sur un LOT : si tous les chemins la portent deja, elle est retiree
// de tous ; sinon elle est posee sur ceux qui ne l'ont pas. Le meme geste fait donc les deux,
// comme une case a cocher. Renvoie 1 = posee, -1 = retiree, 0 = rien a faire.
int col_toggle(int id, const char *const *paths, int n);

// Compteur de modifications : change a chaque ajout, retrait, renommage ou suppression. Un
// consommateur qui a mis en cache une requete "tag:" sait ainsi qu'elle est a relire.
unsigned col_generation(void);

// Renommer ou deplacer un element n'en fait pas un autre : son appartenance le suit, dans toutes
// les collections a la fois.
void collections_path_renamed(const char *old_path, const char *new_path);

void collections_free_all(void);   // liberation a la fermeture (les membres sont sur le tas)

// --- Adresse d'une collection ---------------------------------------------------------------
// Une collection se navigue comme un dossier : son adresse est posee dans Pane.dir, elle entre
// dans l'historique precedent/suivant, et la session la retrouve au redemarrage. Le prefixe "::"
// est celui qui designe deja les vues qui ne sont pas des dossiers.
#define COL_PATH_PREFIX "::col:"

void col_path_for(int id, char *out, int cap);   // ecrit "::col:<id>"
int  col_path_id(const char *path);              // numero designe par une adresse, ou -1

// Rechargement depuis le JSON (settings.c seul). Le numero est REPRIS tel quel : c'est lui que
// les onglets et l'historique enregistres designent.
void col_load_add(int id, const char *name, unsigned argb);   // argb 0 = couleur par defaut

#endif // COLLECTIONS_H
