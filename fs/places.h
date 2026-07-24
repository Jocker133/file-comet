#ifndef PLACES_H
#define PLACES_H

// Chemin SENTINELLE de la vue virtuelle "Ce PC" (pas un vrai dossier disque).
#define THISPC_PATH "::ThisPC"

// Raccourcis de la barre laterale : dossiers connus (Bureau, Telechargements...)
// et lecteurs. Construits une fois au demarrage.
typedef struct Place {
    char  label[80];
    char  path[1024];     // chemin UTF-8 ("" si is_header)
    int   is_header;      // 1 = titre de section (non cliquable)
    int   is_drive;       // 1 = lecteur (barre de remplissage ; affiche dans la vue "Ce PC")
    int   is_thispc;      // 1 = item "Ce PC" (folder-like, navigue vers la vue virtuelle)
    float fill;           // taux de remplissage 0..1 (si is_drive), -1 sinon
    unsigned long long free_bytes, total_bytes;  // espace libre / total (si is_drive)
    float u0, v0, u1, v1; // UV de l'icone (si !is_header)
} Place;

// Construit la liste. A appeler APRES icons_init (les icones vont dans l'atlas).
void places_init(void);

// Renvoie la liste et son nombre d'entrees.
const Place *places_list(int *count);

// Nom convivial d'une RACINE de lecteur ("C:\" ou "C:") -> "Disque local (C:)" dans `out`.
// Utilise la liste deja en cache (pas d'I/O disque). 1 si trouve, 0 sinon.
int places_drive_label(const char *root, char *out, int cap);

// UV de l'icone de disque d'une RACINE de lecteur, depuis le cache (pas d'I/O disque). 1 si trouve.
int places_drive_icon(const char *root, float *u0, float *v0, float *u1, float *v1);

// Chemin UTF-8 du dossier Telechargements ("" si indisponible). Pour le tri par defaut.
const char *places_downloads(void);

#endif // PLACES_H
