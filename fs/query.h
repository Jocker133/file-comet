#ifndef QUERY_H
#define QUERY_H

#include "search_match.h"   // SMatchNeedle

// Analyse de la REQUETE de recherche : le texte tape par l'utilisateur, ou les termes a trouver
// cotoient des mots-cles qui restreignent. Le modele est celui de Discord -- on tape ce qu'on
// cherche, et des mots-cles affinent DANS le champ.
//
// Pourquoi dans le texte plutot que dans des interrupteurs a cote : un filtre qui vit ailleurs
// que sous les yeux ne s'explique pas. On regarde une liste, le fichier attendu n'y est pas, et
// rien ne dit qu'une case cochee lors d'une recherche precedente le tient a l'ecart. Ecrit dans
// le champ, le motif de l'absence est lisible -- et s'efface a la touche Retour arriere comme
// le reste. Les boutons de l'interface ECRIVENT ces mots-cles, ils ne les remplacent pas :
// personne n'a besoin de les connaitre pour s'en servir.
//
// La syntaxe est CANONIQUE et anglaise, comme celle de Discord dans toutes ses langues : une
// requete reste la meme d'une interface a l'autre, et se recopie telle quelle. Les libelles des
// boutons, eux, sont traduits. Les mots francais sont acceptes en plus (cf. la table des
// synonymes) -- taper "type:dossier" ne doit pas renvoyer le vide.
//
// Ce module est PUR : pas de disque, pas d'interface. Il sert les trois surfaces qui partagent
// la meme frappe -- le filtre du listing courant, la recherche recursive, et la recherche
// globale sur l'index de noms.

#define Q_TERMS  8    // termes de nom (au-dela, on ignore : une requete de 8 mots est deja rare)
#define Q_EXTS   16
#define Q_EXTLEN 16

// Nature et categories. Un bit chacune, cumulables : "type:image type:video" cherche les deux.
enum {
    QK_FILE    = 1u << 0,   // fichiers (toute categorie confondue)
    QK_DIR     = 1u << 1,   // dossiers
    QC_IMAGE   = 1u << 2,
    QC_VIDEO   = 1u << 3,
    QC_AUDIO   = 1u << 4,
    QC_DOC     = 1u << 5,
    QC_ARCHIVE = 1u << 6,
    QC_CODE    = 1u << 7,
};
#define QC_ANY_CAT (QC_IMAGE | QC_VIDEO | QC_AUDIO | QC_DOC | QC_ARCHIVE | QC_CODE)

#define Q_RAWLEN 128
#define Q_TAGS   8
#define Q_TAGLEN 64

typedef struct Query {
    SMatchNeedle inc[Q_TERMS];   int inc_n;   // termes exiges : TOUS doivent etre presents
    SMatchNeedle exc[Q_TERMS];   int exc_n;   // termes exclus  : AUCUN ne doit l'etre
    // Les MEMES termes en minuscule ASCII, sans repli des accents. L'index global compare en
    // ASCII sur les noms bruts -- il ne peut pas se permettre de replier des millions de noms a
    // chaque frappe. Lui donner la forme repliee ferait chercher "cafe" et manquer "Cafe" accentue,
    // ce que la recherche d'aujourd'hui trouve. Chaque consommateur prend la forme qu'il sait payer.
    char         inc_raw[Q_TERMS][Q_RAWLEN];
    char         exc_raw[Q_TERMS][Q_RAWLEN];
    unsigned     kinds;                        // 0 = aucune contrainte de nature/categorie
    char         ext[Q_EXTS][Q_EXTLEN]; int ext_n;   // extensions exigees (minuscules, sans point)
    int          keywords;                     // nb de mots-cles reconnus (l'UI s'en sert pour
                                               // montrer les filtres actifs)
    // ETIQUETTES : "tag:Nom" exige, "-tag:Nom" exclut ; plusieurs "tag:" se cumulent en ET. Les
    // noms sont resolus a l'analyse en bits (cf. query_set_tags) ; une etiquette exigee qui
    // n'existe pas ne laisse rien passer -- une faute de frappe doit vider la liste, pas
    // l'ignorer et tout montrer.
    char               tag_inc[Q_TAGS][Q_TAGLEN]; int tag_inc_n;
    char               tag_exc[Q_TAGS][Q_TAGLEN]; int tag_exc_n;
    unsigned long long tag_inc_mask, tag_exc_mask;
    int                tag_never;              // une etiquette exigee est inconnue
} Query;

// Analyse `text`. Toujours reussi : ce qui n'est pas un mot-cle connu reste un terme de nom.
void query_parse(Query *q, const char *text);

// --- Etiquettes -------------------------------------------------------------------------------
// Ce module ne sait pas ce qu'est une etiquette : l'application lui donne de quoi traduire un nom
// en bit, un chemin en masque, et un compteur qui change a chaque modification (une requete mise
// en cache est a relire quand il bouge). Sans branchement, "tag:" ne laisse rien passer.
void     query_set_tags(unsigned long long (*name_bit)(const char *name),
                        unsigned long long (*path_mask)(const char *path),
                        unsigned (*generation)(void));
unsigned query_tags_gen(void);
// La requete porte-t-elle des etiquettes ? Si oui, le test demande le CHEMIN complet de
// l'element, que query_match ne recoit pas : c'est a l'appelant de le fournir ici.
int      query_has_tags(const Query *q);
int      query_tags_ok(const Query *q, const char *path);
// `text` sans ses jetons d'etiquette ("tag:x", "-tag:\"x y\""), pour un consommateur qui ne sait
// pas les verifier (l'index de noms ne connait pas les chemins de ses candidats a l'avance).
void     query_strip_tags(const char *text, char *out, int cap);
// La requete porte-t-elle un critere que l'index de noms sait verifier (terme, nature, extension) ?
int      query_has_name_criteria(const Query *q);

// 1 si la requete ne contraint RIEN (champ vide) -- l'appelant peut alors court-circuiter.
int  query_empty(const Query *q);

// Contraintes NON textuelles seulement (nature, categorie, extension). Pour un consommateur
// qui applique les termes lui-meme, avec son propre comparateur.
int  query_shape_ok(const Query *q, const char *name, int is_dir);

// Teste une entree. `name` est le nom BRUT (UTF-8). Chemin ordinaire des petites listes.
int  query_match(const Query *q, const char *name, int is_dir);

// Idem mais avec le nom DEJA REPLIE (cf. smatch_fold) : c'est le chemin des grandes passes,
// ou chaque nom est replie une seule fois. `raw` sert encore a lire l'extension.
int  query_match_folded(const Query *q, const char *raw, const char *folded, int is_dir);

// --- Ce dont les BOUTONS ont besoin ----------------------------------------------------------
// Un bouton n'a pas d'etat a lui : il lit la requete pour savoir s'il est enfonce, et l'ecrit
// quand on le presse. C'est ce qui garantit qu'il ne peut jamais mentir sur ce qui filtre --
// il n'y a rien d'autre a consulter que le texte affiche.
//
// Les jetons sont SEPARES ("type:image type:video") plutot que groupes en liste a virgules :
// "type:" se cumule deja a l'analyse, et retirer une valeur au milieu d'une liste demanderait
// une chirurgie que rien ne justifie.

// 1 si le jeton "cle:valeur" figure tel quel dans `text` (jeton entier, pas sous-chaine).
int  query_token_has(const char *text, const char *key, const char *value);

// Ajoute le jeton s'il manque, le retire s'il est present. 1 si `text` a change.
int  query_token_toggle(char *text, int cap, const char *key, const char *value);

// Retire TOUS les jetons portant cette cle. 1 si `text` a change.
// Sert au clic EXCLUSIF : cliquer une pastille veut dire "celle-ci et rien d'autre", ce qui
// suppose d'effacer les precedentes avant d'ecrire la nouvelle.
int  query_key_clear(char *text, int cap, const char *key);

// Nombre de jetons portant cette cle. Le clic exclusif s'en sert pour savoir si la pastille
// cliquee etait DEJA la seule -- auquel cas il faut l'eteindre, pas la reposer.
int  query_key_count(const char *text, const char *key);

// Bits de categorie (QC_*) d'un nom de fichier, d'apres son extension ; 0 si aucune.
// L'index de noms s'en sert pour CACHER la categorie dans l'entree au moment de l'indexation :
// filtrer sur "type:document" n'a alors plus a suivre le pointeur vers le pool de noms, ni a
// chercher l'extension dans une liste, pour chaque entree du disque.
unsigned query_name_cats(const char *name);
// Categorie d'un ELEMENT (bits QK_*) : QK_DIR pour un dossier, sinon celles de son nom, ou QK_FILE
// si aucune ne le reclame -- jamais 0. Pure, appelable depuis n'importe quel fil.
unsigned query_entry_cats(const char *name, int is_dir);

// Extensions couvertes par une valeur de "type:", separees par des espaces, ou NULL si la valeur
// n'est pas une categorie (fichier, dossier) ou n'existe pas.
// Un bouton "Documents" ne dit pas de lui-meme si un .csv en fait partie : la carte de survol
// repond a la question au lieu de laisser essayer.
const char *query_cat_exts(const char *value);

#endif // QUERY_H
