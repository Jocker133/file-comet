#ifndef FILES_H
#define FILES_H

#include "arena.h"
#include <wchar.h>   // wchar_t (files_long_wpath)

// Une entree de dossier (nom ASCII, taille, dossier ou non).
typedef struct FileEntry {
    const char        *name;        // nom UTF-8 (longueur variable, empaquete dans une arene)
    unsigned long long size;        // taille en octets (dossier : 0 puis taille recursive)
    unsigned long long mtime;       // date de derniere modification (FILETIME sur 64 bits)
    unsigned long long ctime;       // date de creation
    unsigned long long atime;       // date de dernier acces -- souvent EGALE a ctime/mtime :
                                    // Windows desactive par defaut la mise a jour de ce champ
                                    // sur NTFS (NtfsDisableLastAccessUpdate), ce n'est pas un bug
    int                is_dir;
    // Attributs Windows, releves pendant le parcours (ils sont deja dans WIN32_FIND_DATAW :
    // aucune I/O supplementaire). Servent aux reglages "Fichiers caches" / "Fichiers systeme".
    // Producteurs autres que le parcours disque (recherche, archives) : laisses a 0.
    int                is_hidden;
    int                is_system;
    // L'element est REFERENCE par le listing mais introuvable sur le disque. N'arrive que dans un
    // listing qui ne vient pas d'un parcours de dossier -- une collection, dont un membre a ete
    // supprime ou vit sur un support debranche. On le montre au lieu de le taire : une collection
    // qui se viderait en silence ne laisserait aucun moyen de savoir ce qu'elle contenait.
    // Comme is_hidden/is_system, les producteurs qui ne connaissent pas ce cas le laissent a 0.
    int                is_missing;
    int                size_ready;  // 1 si `size`/compteurs connus (fichiers : toujours 1)
    int                size_wanted; // calcul DEMANDE d'un clic alors qu'il est coupe (cf. size_demand)
    int                selected;    // 1 si l'entree est selectionnee
    unsigned           nfolders;    // dossiers (recursif) ; rempli avec la taille
    unsigned           nfiles;      // fichiers (recursif) ; rempli avec la taille
    // Etat CLOUD (fichiers "a la demande" : OneDrive, Dropbox...), releve des attributs pendant le
    // parcours, sans I/O de plus. CLOUD_* ; 0 = rien de particulier (ou producteur qui l'ignore).
    unsigned char      cloud;
} FileEntry;

#define CLOUD_ONLINE 1   // en ligne seulement : le contenu n'est pas sur ce disque (le lire le telecharge)
#define CLOUD_PINNED 2   // "toujours conserver sur cet appareil"

// Etat cloud d'apres les attributs Windows d'un element (dwFileAttributes). Pur.
unsigned char files_cloud_bits(unsigned long attrs);

// Pourquoi un scan n'a rien rendu. Une liste vide ne dit RIEN par elle-meme : dossier
// reellement vide, dossier supprime, lecture refusee et support absent produisent tous les
// quatre le meme tableau de zero entree. Sans cette distinction, l'affichage ne peut
// qu'affirmer "ce dossier est vide" -- ce qui est faux trois fois sur quatre.
// SCAN_OK vaut 0 : les producteurs de FileList qui partent d'un `{ 0 }` (archives, recherche)
// annoncent donc un succes sans avoir a le dire.
typedef enum ScanStatus {
    SCAN_OK = 0,        // le dossier a ete lu (0 entree = il est vraiment vide)
    SCAN_GONE,          // n'existe plus : supprime, renomme ou deplace
    SCAN_DENIED,        // existe, mais sa lecture est refusee
    SCAN_UNAVAILABLE    // support retire, partage injoignable, volume demonte
} ScanStatus;

typedef struct FileList {
    FileEntry *entries;   // tableau contigu, alloue dans l'arene
    int        count;
    ScanStatus status;    // voyage avec la liste jusqu'au panneau (apply_scan_result copie
                          // la FileList entiere) : ni la mailbox ni Pane n'ont a la relayer
    // Code d'erreur Windows de l'echec (0 si la lecture a abouti). Le statut dit la CATEGORIE ;
    // le code dit la cause precise, la seule qui permette d'expliquer un partage reseau muet
    // (acces invite bloque, signature exigee, identifiant attendu... cf. neterr.h).
    unsigned long err;
    // Dossier PARENT de chaque entree, ou NULL quand elles partagent toutes celui du panneau --
    // ce qui est le cas de tout listing venu d'un dossier ou d'une archive. Une COLLECTION, elle,
    // rassemble des elements pris un peu partout : son listing ne peut plus reconstruire un
    // chemin absolu en accolant le nom au dossier courant, puisqu'il n'y en a pas un seul.
    // Le tableau vit dans la MEME arene que les entrees, et voyage donc avec elles.
    // Les producteurs qui partent d'un `{ 0 }` le laissent a NULL sans avoir a le savoir.
    char     **dirs;
} FileList;

// Colonne de tri.
// SORT_DATE = date de MODIFICATION (historique). Les deux dernieres valeurs sont AJOUTEES EN FIN
// exprès : `sort_col` est persiste tel quel dans le JSON, donc renumeroter casserait les reglages
// deja enregistres.
typedef enum SortCol {
    SORT_NAME = 0, SORT_TYPE, SORT_DATE, SORT_SIZE,
    SORT_DATECREATED, SORT_DATEACCESSED
} SortCol;

// Scanne un dossier (chemin UTF-8) en UNE passe. Les FileEntry vont dans `entries_arena`
// (contigus, indexables) ; les noms (longueur variable) dans `str_arena`. Deux arenes
// distinctes pour que les entrees restent contigues pendant qu'on empaquette les noms.
FileList files_scan(Arena *entries_arena, Arena *str_arena, const char *dir_path);

// Enfants d'un SERVEUR seul ("\\serveur", cf. unc_is_server) : ses partages, ou les
// distributions de "\\wsl.localhost". Appelle `cb` avec chaque NOM (sans le serveur), rend leur
// nombre, ou -1 si le serveur ne repond pas -- *err (si non NULL) recoit alors le code Windows de
// l'echec, 0 sinon. BLOQUANT (reseau) : jamais sur le thread UI.
int files_server_children(const char *server, void (*cb)(const char *name, void *ctx), void *ctx,
                          unsigned long *err);

// Ce dossier a-t-il ete SUPPRIME (1), ou est-il seulement injoignable (0) ? Le code d'erreur
// de Windows ne les separe pas : un dossier efface sur le disque systeme et une cle USB retiree
// echouent tous deux en ERROR_PATH_NOT_FOUND. La reponse vient de la structure du chemin --
// absent alors qu'un ANCETRE repond encore = supprime ; plus rien jusqu'en haut = support parti.
// Un dossier qui existe repond 0. Partage avec la surveillance, qui pose la meme question.
int files_path_gone(const char *dir_path);
// Ce chemin designe-t-il un dossier qui repond ? (Interroge le disque : une saisie a valider,
// pas une question a poser a chaque image.)
int files_dir_exists(const char *path);

// `sub` est-il `path` lui-meme ou un descendant ? Comparaison sur FRONTIERE de segment : sans
// elle, "C:\testX" passerait pour un descendant de "C:\test". Casse ignoree. Pur.
int files_path_within(const char *sub, const char *path);

// Plusieurs chemins portent le MEME dernier segment ("...\disney\app\output" et
// "...\ups\app\output") : renvoie dans `out` le segment parent le plus PROCHE qui distingue `dir`
// de chacun des `others` -- ici "disney", "app" etant commun. 1 si trouve, 0 sinon (aucun autre
// chemin, ou `dir` identique a l'un d'eux). Casse ignoree, '\' ou '/' indifferents, '\' final
// ignore. Pur.
int files_path_hint(const char *dir, const char *const *others, int nothers, char *out, int cap);

// Longueur a CONSERVER du fil d'Ariane `crumb` quand le dossier `dead` a disparu, le dossier
// courant etant `dir` ; -1 si rien n'est a couper. Pur (aucun acces disque).
// Deux refus qui ne sont pas des cas limites mais la regle :
//   - le fil ne passe pas par le mort -> il n'est pas concerne ;
//   - `dir` est DANS le mort -> le panneau s'y tient encore, le fil doit continuer de le
//     montrer, sinon il afficherait un chemin different de celui du listing.
int files_crumb_cut(const char *crumb, const char *dead, const char *dir);

// Trie un tableau d'INDICES (vers list->entries) : dossiers d'abord, puis selon
// `col` ; `desc` inverse l'ordre a l'interieur. N'ordonne PAS list lui-meme.
void files_sort_indices(const FileList *list, int *indices, int count, SortCol col, int desc);

// Meme tri, avec l'ordre des dossiers EXPLICITE (cf. files_set_dir_order) et sans aucun etat
// partage : appelable depuis n'importe quel fil, en meme temps que d'autres tris. Seule reserve,
// SORT_TYPE : les libelles de type passent par un cache du fil de l'interface (a n'y trier que la).
void files_sort_indices_ex(const FileList *list, int *indices, int count, SortCol col, int desc,
                           int dirorder);

// CLES DE TRI par nom, gardees avec le listing (indexees par entree, dans son arene) : un
// changement du dossier n'a plus a recalculer que celles des noms nouveaux.
typedef struct FileSortKeys {
    const unsigned char *blob;
    const size_t        *off;
    const int           *len;
    int                  count;   // nombre d'entrees couvertes (= celui du listing) ; 0 = aucune
} FileSortKeys;
// Comme files_sort_indices_ex ; par NOM, garde en plus les cles dans `keep` (*kept). Autres
// colonnes : *kept reste vide (rien a garder). 0 si les cles n'ont pas pu etre gardees.
int files_sort_indices_keep(const FileList *list, int *indices, int count, SortCol col, int desc,
                            int dirorder, Arena *keep, FileSortKeys *kept);
// Cles d'un listing NEUF : celles des entrees reprises de l'ancien (old_of_new[i] = son index
// dans l'ancien, -1 si nouvelle) sont recopiees, les autres calculees. Dans l'arene `a`.
int files_keys_extend(FileSortKeys *out, Arena *a, const FileList *nl, const int *old_of_new,
                      const FileSortKeys *old);
// FUSIONNE k indices nouveaux (`add`, reordonne au passage) dans `order` (n indices deja tries
// selon col/desc/dirorder) ; ecrit les n + k indices dans `out`. Meme ordre qu'un tri complet.
// Par nom, `keys` doit couvrir tout `list`. 0 si impossible (cles absentes) : trier en entier.
int files_order_merge(const FileList *list, const int *order, int n, int *add, int k,
                      SortCol col, int desc, int dirorder, const FileSortKeys *keys, int *out);

// Remplit `e` depuis une entree de FindFirstFile (nom recopie dans `sa`) : la regle unique,
// partagee par la lecture d'un dossier et l'ajout d'un element isole.
struct _WIN32_FIND_DATAW;   // (WIN32_FIND_DATAW, sans imposer windows.h a qui inclut ce fichier)
void files_entry_fill(FileEntry *e, const struct _WIN32_FIND_DATAW *fd, Arena *sa);
// Lit UN element (`dir`\`name`) et le remplit comme la lecture du dossier. 0 s'il n'existe pas.
int  files_stat_entry(const char *dir, const char *name, Arena *sa, FileEntry *out);

// Trie par NOM via des cles binaires DEJA calculees (memcmp, instantane). `keyp[i]`
// (indexe par index d'entree) pointe vers un enregistrement [int longueur][octets cle]
// (cle = LCMapStringW/LCMAP_SORTKEY). Dossiers d'abord, `desc` inverse l'ordre.
void files_sort_prekeyed(const FileList *list, int *indices, int count, int desc,
                         const unsigned char *const *keyp);

// Regroupement dossiers/fichiers applique aux tris SUIVANTS (etat global, thread UI) :
//   0 = dossiers en premier (defaut)  1 = dossiers en dernier  2 = melanges (pas de separation)
void files_set_dir_order(int order);
// Le regroupement qui VA avec un tri, comme dans l'Explorateur : par nom, type ou taille, les
// dossiers forment un bloc -- en tete, et en queue quand l'ordre est inverse (le bloc s'inverse
// avec le reste). Par date, ils se melangent aux fichiers : on cherche ce qui a bouge, quelle
// que soit sa nature. Il n'y a plus de reglage a part : la colonne cliquee suffit.
int  files_dir_order_for(SortCol col, int desc);

// Extension d'un nom (pointeur apres le dernier '.'), ou "" si aucune.
const char *files_extension(const char *name);

// Libelle de type ("Dossier", l'extension, ou "Fichier") dans `out`.
void files_type_label(const FileEntry *e, char *out, int out_size);

// Formate une taille en octets de facon lisible (ex: "1.5 Ko") dans `out`.
void files_format_size(unsigned long long bytes, char *out, int out_size);
// Forme COURTE, pour une colonne trop etroite : entier arrondi, sans espace ("978kB", "2GB").
void files_format_size_short(unsigned long long bytes, char *out, int out_size);

// Formate un compteur de fa\xC3\xA7on compacte (1234 -> "1.2K", 29561 -> "29K",
// 1234567 -> "1.2M") dans `out` ; < 1000 reste un nombre exact. Troncature (pas d'arrondi).
void files_format_count(unsigned n, char *out, int out_size);

// Formate une date (FILETIME 64 bits) en "AAAA-MM-JJ HH:MM" (heure locale).
void files_format_time(unsigned long long filetime, char *out, int out_size);
void files_format_date(unsigned long long filetime, char *out, int out_size);   // date seule

// Concatene un chemin et un nom (gere le backslash). `out` != `dir`.
void files_path_join(char *out, int out_size, const char *dir, const char *name);

// Les dossiers successifs de `dir`, de sa racine a lui-meme : "C:\a\b" -> "C:\", "C:\a",
// "C:\a\b" ; "\\srv\share\x" -> "\\srv\share", "\\srv\share\x". Au plus `max`
// chemins ecrits : s'il y en a davantage, ce sont les PLUS PROFONDS qui restent. Renvoie le
// nombre ecrit (0 si `dir` n'est ni un chemin de lecteur ni un chemin reseau).
int files_path_chain(const char *dir, char (*out)[1024], int max);

// Remonte d'un cran dans le chemin (modifie `path` en place). S'arrete a la racine.
void files_path_up(char *path);
// Collation des NOMS, partout ou l'on trie par nom (comparaison directe ET cles LCMAP_SORTKEY :
// les deux chemins doivent donner le meme ordre). Celle de l'Explorateur : regles de la langue
// de l'utilisateur, sans casse, et les NOMBRES compares par leur valeur ("fichier2" avant
// "fichier10"). Les symboles (_ ~ = ! #...) passent avant les chiffres, eux-memes avant les
// lettres : c'est ce qui permet de garder un "_modele" ou un "~projet" en tete de liste.
#define FILES_NAME_COLLATE (NORM_IGNORECASE | SORT_DIGITSASNUMBERS)
// Forme CANONIQUE d'un chemin venu de l'exterieur (ligne de commande, saisie, session) : '/'
// -> '\', separateurs doubles fusionnes (les deux de tete d'un chemin reseau gardes), pas de
// '\' final sauf a la racine d'un lecteur ("C:" -> "C:\"). Les vues virtuelles ("::...") et
// les chemins deja prefixes "\\?\" passent tels quels. Indispensable : files_long_wpath
// prefixe "\\?\", qui coupe la normalisation de Windows -- "C:/" n'y designe plus rien.
void files_path_normalize(const char *in, char *out, int cap);

// 1 si le DERNIER segment du chemin se termine par un espace ou un point -- un nom que le
// parseur du shell ne sait pas resoudre, et donc qu'aucune operation shell ne peut atteindre.
// L'API fichier, elle, le manipule : c'est par la que passe notre renommage. Pures (aucun
// acces disque), testables sans le moindre fichier.
int files_name_shell_hostile(const char *path);
int files_name_shell_hostile_w(const wchar_t *path);

// Convertit un chemin UTF-8 absolu en chemin wide PREFIXE "\\?\" (debride la limite
// MAX_PATH=260 -> jusqu'a ~32767 caracteres). "C:\x" -> "\\?\C:\x" ; "\\srv\p" ->
// "\\?\UNC\srv\p". Deja prefixe -> inchange. Renvoie le nb de wchar ecrits (hors '\0'),
// 0 si echec. Pur (testable sans disque).
int files_long_wpath(const char *utf8_dir, wchar_t *out, int out_cap);

// Ou poser le focus apres un rafraichissement du listing. `oldnames`/`newnames` sont les noms
// AFFICHES (deja filtres et tries) d'avant et d'apres, `oldsel` l'indice focalise d'avant.
// Renvoie l'indice dans `newnames`, ou -1 si plus rien ne subsiste.
//
// Le nom d'abord : les indices ont bouge (re-tri, insertions), le nom est l'identite stable.
// S'il a DISPARU -- le cas ordinaire d'une suppression, qui vise justement la ligne focalisee --
// on descend jusqu'au premier voisin survivant, puis on remonte si on etait en fin de liste.
// Rendre -1 laisserait le focus nulle part, et la fleche Bas repartirait du premier element.
//
// Lineaire : une table de hachage des nouveaux noms, puis un seul parcours des anciens. Chercher
// chaque nom en balayant la nouvelle liste serait quadratique, et supprimer une selection de
// plusieurs dizaines de milliers de fichiers figerait l'interface a chaque rafraichissement.
// Pure (testable sans disque).
int files_refocus(const char *const *oldnames, int oldn, int oldsel,
                  const char *const *newnames, int newn);

// SELECTION survivante a un refresh : marque selected = 1 sur chaque entree de `list` dont le
// nom figure dans names[0..n) (comparaison exacte, comme le focus), et rend le nombre
// d'entrees marquees. Ne remet PAS les autres a zero. Lineaire, par la meme table que
// files_refocus : chercher chaque nom en balayant la liste etait quadratique -- 20 000 elements
// selectionnes figeaient l'interface 0,4 s a chaque rafraichissement, et 100 000 l'auraient
// figee une dizaine de secondes. Pure (testable sans disque).
int files_select_names(FileList *list, const char *const *names, int n);

// TABLE nom -> entree d'un listing (comparaison exacte), pour retrouver en temps constant les
// elements qu'un changement designe par leur nom. Construite en un passage ; elle se rapporte a
// `entries`/`count` du listing d'origine, et ne vaut plus des qu'il est remplace.
typedef struct FileNameMap {
    const FileEntry *entries;   // listing indexe (NULL = table vide)
    int              count;
    int             *slot;      // index d'entree + 1 ; 0 = case libre
    unsigned         mask;
} FileNameMap;
int  files_namemap_build(FileNameMap *m, const FileList *list);   // 0 si la memoire manque
int  files_namemap_find(const FileNameMap *m, const char *name);  // index d'entree, ou -1
void files_namemap_free(FileNameMap *m);

#endif // FILES_H
