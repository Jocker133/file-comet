#ifndef PLACES_H
#define PLACES_H

// Chemin SENTINELLE de la vue virtuelle "Ce PC" (pas un vrai dossier disque).
#define THISPC_PATH "::ThisPC"

// Le prefixe "::" designe les VUES qui ne sont pas des dossiers : Ce PC, la Corbeille, une
// collection, l'ajout d'emplacement reseau. Leur "chemin" est une adresse interne : on ne
// l'affiche jamais (la Corbeille montrait "::bin" dans le Go To), leur nom suffit.
static inline int path_is_virtual(const char *p) { return p && p[0] == ':' && p[1] == ':'; }

// Raccourcis de la barre laterale : dossiers connus (Bureau, Telechargements...)
// et lecteurs. Construits une fois au demarrage.
typedef struct Place {
    char  label[80];
    char  path[1024];     // chemin UTF-8 ("" si is_header)
    int   is_header;      // 1 = titre de section (non cliquable)
    int   section;        // si is_header : PLACES_SECT_* (stable, quel que soit l'ordre a l'ecran)
    int   is_drive;       // 1 = lecteur (barre de remplissage ; affiche dans la vue "Ce PC")
    int   is_thispc;      // 1 = item "Ce PC" (folder-like, navigue vers la vue virtuelle)
    int   is_remote;      // 1 = lecteur RESEAU (une lettre montee sur un partage distant)
    int   is_share;       // 1 = entree de la section Reseau (partage decouvert OU emplacement saisi)
    int   is_netloc;      // 1 = emplacement SAISI a la main -> retirable (poubelle au survol)
    int   is_netadd;      // 1 = ligne d'action "Ajouter un emplacement..." (pas un vrai chemin)
    int   is_device;      // 1 = appareil portable (telephone) : adresse ::mtp:, range sous "Ce PC"
    int   netloc_idx;     // index dans g_nl si is_netloc
    char  unc[1024];      // racine UNC "\\serveur\partage" si is_remote, "" sinon
    float fill;           // taux de remplissage 0..1 (si is_drive), -1 sinon
    int   probed;         // 1 = le lecteur a repondu (etiquette, espace, vraie icone posees)
    unsigned drive_type;  // valeur de GetDriveType (si is_drive)
    unsigned long long free_bytes, total_bytes;  // espace libre / total (si is_drive)
    float u0, v0, u1, v1; // UV de l'icone (si !is_header)
} Place;

// Identite des sections (en-tetes) de la barre laterale. Leur ORDRE a l'ecran peut changer
// (le Cloud n'apparait que s'il y a des dossiers synchronises) : ce qui se memorise par section
// -- replie ou non -- se range par cet identifiant, jamais par la position.
enum { PLACES_SECT_PLACES = 0, PLACES_SECT_NETWORK = 1, PLACES_SECT_CLOUD = 2 };

// Construit la liste. A appeler APRES icons_init (les icones vont dans l'atlas).
void places_init(void);
// Applique les mesures d'espace disque revenues du fond. 1 = quelque chose a change (redessiner).
int  places_freespace_consume(void);

// Renvoie la liste et son nombre d'entrees.
const Place *places_list(int *count);

// Nom convivial d'une RACINE de lecteur ("C:\" ou "C:") -> "Disque local (C:)" dans `out`.
// Utilise la liste deja en cache (pas d'I/O disque). 1 si trouve, 0 sinon.
int places_drive_label(const char *root, char *out, int cap);

// UV de l'icone de disque d'une RACINE de lecteur, depuis le cache (pas d'I/O disque). 1 si trouve.
int places_drive_icon(const char *root, float *u0, float *v0, float *u1, float *v1);

// DOSSIER CONNU (Bureau, Telechargements, Documents...) : son libelle dans la langue de
// l'utilisateur ("Telechargements", la ou le disque dit "Downloads") et son icone speciale,
// ceux de la barre laterale. Compare sans la casse ni la barre finale. 1 si `path` en est un.
int places_known_label(const char *path, char *out, int cap);
int places_known_icon(const char *path, float *u0, float *v0, float *u1, float *v1);

// Racine UNC d'une lettre de lecteur RESEAU ("Z:" ou "Z:\" -> "\\serveur\partage") dans `out`.
// 1 si c'est bien un lecteur reseau monte, 0 sinon (`out` vide). Lu dans le cache : pas d'I/O.
int places_drive_unc(const char *root, char *out, int cap);

// Decoupe "\\serveur\partage" -> server = "\\serveur" (antislashs de tete GARDES, c'est ce
// qu'attendent les API reseau) et *share = "partage" (pointeur DANS `unc`, pas une copie).
// 1 si la chaine a bien cette forme, 0 sinon (server vide, *share = ""). Logique pure.
int places_unc_split(const char *unc, char *server, int server_cap, const char **share);

// DOSSIERS SYNCHRONISES (OneDrive, Dropbox... : ceux que Windows connait comme racines de
// synchronisation, plus le dossier OneDrive de l'utilisateur). Index de la racine qui contient
// `path` (elle-meme comprise), -1 si aucune. Lu dans le cache : pas d'I/O.
int places_cloud_root(const char *path);

// Chemin UTF-8 du dossier Telechargements ("" si indisponible). Pour le tri par defaut.
const char *places_downloads(void);

// Remplace la SECTION RESEAU de la liste (en-tete + un raccourci par partage). Le reste de la
// liste n'est pas reconstruit : places_init() interroge chaque volume, ce qui coute cher et
// bloque sur un lecteur reseau -- le refaire a chaque lot de partages qui arrive serait
// absurde. La section est memorisee, donc places_init() la remet en place toute seule (un
// changement de langue rebatit les libelles sans faire disparaitre le reseau).
// `n` <= PLACES_NET_MAX ; au-dela le surplus est ignore.
#define PLACES_NET_MAX 64
void places_network_set(const char *const *labels, const char *const *paths, int n);
// Rebatit la section reseau sans toucher aux partages : a appeler apres avoir ajoute ou retire
// un emplacement SAISI (la section lit g_nl directement).
void places_network_refresh(void);

// Chemin sentinelle de la ligne d'action "Ajouter un emplacement...". Jamais navigable.
#define NETADD_PATH "::AddNetworkLocation"

#endif // PLACES_H
