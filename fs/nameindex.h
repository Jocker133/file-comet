#ifndef NAMEINDEX_H
#define NAMEINDEX_H

// Index GLOBAL des noms de fichiers/dossiers de tous les lecteurs FIXES (facon Everything).
// v1.5 :
//   - PERSISTE dans %LOCALAPPDATA%\FileComet-NameIndex.bin : au lancement, le cache est
//     recharge en <1 s -> resultats INSTANTANES, pendant qu'un re-scan silencieux rafraichit
//     l'index en arriere-plan (bascule atomique a la fin, nouveau cache ecrit).
//   - Enumeration recursive FindFirstFileEx (aucun droit admin, contrairement a la MFT).
//   - Recherche LINEAIRE sur les noms (casse ASCII ignoree), classee par PERTINENCE
//     (prefixe, profondeur du chemin, longueur du nom), top-K par tas borne.

typedef struct {
    const char *name;   // nom (UTF-8), pointe dans le pool de l'index (stable)
    int isdir;
    int id;             // pour nameindex_path
    int gen;            // generation d'index du hit (a repasser a nameindex_path)
} NameHit;

// Un dossier surveille a change : l'index le reconcilie avec le disque (ajouts et
// disparitions). Depose une demande et rend la main aussitot -- tout le travail a lieu sur le
// thread d'index, qui reste l'unique ecrivain. Appelable depuis le thread UI.
void nameindex_notify_dir(const char *dir);

void nameindex_start(void);    // lance chargement du cache + re-scan en arriere-plan (idempotent)
int  nameindex_count(void);    // nb d'entrees VISIBLES (cache ou scan en cours)
int  nameindex_busy(void);     // 1 = scan/rafraichissement encore en cours

// Rend la generation que la bascule a mise hors service. A appeler depuis le thread UI ENTRE
// deux frames : c'est le seul instant ou l'on sait qu'aucune lecture n'est en cours. Sans point
// d'appel, les deux generations restent allouees a vie -- une de trop, et c'est la plus grosse
// allocation de l'application. Idempotent : les appels suivants ne font rien.
void nameindex_collect(void);

// Remplit `out` (max cap) avec les meilleures entrees dont le NOM contient `needle`
// (casse ignoree), classees par pertinence. Renvoie le nombre. Thread UI uniquement.
int  nameindex_search(const char *needle, NameHit *out, int cap);

// Reconstruit le chemin complet ("C:\...") de l'entree `id` de la generation `gen`.
int  nameindex_path(int gen, int id, char *out, int cap);

#endif // NAMEINDEX_H
