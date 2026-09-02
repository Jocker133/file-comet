#ifndef LABELCOLOR_H
#define LABELCOLOR_H

// Couleur posee par l'utilisateur sur UN element (fichier ou dossier), pour le reperer d'un coup
// d'oeil dans une liste. Table de hachage a adressage ouvert, cle = chemin absolu.
//
// La table plutot qu'un tableau parcouru : la couleur est resolue par LIGNE VISIBLE a chaque
// image. Un parcours lineaire coutait le nombre de couleurs posees multiplie par 40 lignes et
// par 165 images -- pour rien. Une empreinte par ligne suffit, et cette voie-la couvre du meme
// coup la liste, la grille, l'arbre et les resultats de recherche : aucune n'a besoin d'etre
// branchee separement.
//
// Le stockage est du RVB, pas un indice de palette : la palette d'aujourd'hui compte six
// pastilles, mais un jour un selecteur libre pourra s'ajouter sans invalider ce que
// l'utilisateur aura deja pose.

#define LABELCOLOR_CAP 4096   // puissance de 2 (masque au lieu d'un modulo)

// Palette proposee dans le menu : six teintes MOYENNES, choisies pour rester lisibles sur fond
// clair comme sur fond sombre -- un rouge vif serait illisible sur le premier, un pastel sur le
// second. L'ordre suit STR_COLOR_RED..STR_COLOR_PURPLE (app/i18n.h).
#define LABELCOLOR_PALETTE_N 6
extern const unsigned labelcolor_palette[LABELCOLOR_PALETTE_N];

// Couleur d'un element, au format 0xAARRGGBB. 0 = aucune -- l'alpha vaut 0xFF des qu'une
// couleur est posee, de sorte que "aucune" et "noir opaque" restent distincts.
unsigned labelcolor_get(const char *path);

// Pose (argb != 0) ou retire (argb == 0) la couleur d'un element.
void labelcolor_set(const char *path, unsigned argb);

// Renommer ou deplacer un element n'en fait pas un autre : la marque le suit. Sans effet si
// `old_path` n'avait pas de couleur.
void labelcolor_rename(const char *old_path, const char *new_path);

// Elague les couleurs des elements DIRECTEMENT dans `dir` qui ne figurent plus dans `names` :
// un scan reussi est la verite sur le contenu d'un dossier. C'est ce qui fait disparaitre la
// couleur d'un fichier supprime, quel que soit l'auteur de la suppression -- nous, l'Explorateur
// ou un script. A n'appeler qu'apres une lecture REUSSIE : elaguer d'apres un dossier illisible
// effacerait tout ce qu'il contient. Renvoie le nombre de couleurs retirees (0 = rien a ecrire).
int labelcolor_prune_dir(const char *dir, const char *const *names, int n);
// Une couleur est-elle posee sur un element DIRECTEMENT dans `dir` ? Gratuit quand la reponse est
// non -- et c'est presque toujours non : sert a ne retenir les noms d'un scan (cf. prunegate)
// que pour les dossiers ou ca peut servir.
int labelcolor_dir_has(const char *dir);

// Parcours pour la persistance : les emplacements vides rendent NULL / 0.
int         labelcolor_slots(void);
const char *labelcolor_path_at(int slot);
unsigned    labelcolor_argb_at(int slot);

#endif // LABELCOLOR_H
