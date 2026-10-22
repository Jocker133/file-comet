#ifndef ZIPWRITE_H
#define ZIPWRITE_H

// Ecriture dans une archive ZIP : ajouter, retirer, renommer, creer.
//
// Une archive n'est JAMAIS modifiee sur place. La nouvelle version s'ecrit dans un fichier a
// cote, puis remplace l'ancienne d'un coup (ReplaceFileW) : une coupure de courant, un disque
// plein ou une erreur laissent l'archive d'origine intacte. Les elements inchanges sont recopies
// octet pour octet (en-tete, donnees compressees, extras, chiffrement compris) -- rien n'est
// decompresse ni recompresse. Les fichiers ajoutes sont compresses en deflate (fs/deflate.c),
// ou simplement stockes quand la compression ne gagne rien.
//
// Zip64 quand il le faut : fichiers et archives de plus de 4 Gio, plus de 65 535 elements. Une
// archive qui n'en a pas besoin n'en porte pas, et reste lisible par les outils anciens.

#include <stddef.h>

typedef struct {
    const char *src;    // fichier ou dossier sur disque (UTF-8) ; NULL = dossier VIDE a creer
    const char *dest;   // chemin interne d'arrivee, separateurs '/' ("sous/nom")
} ZipAdd;

typedef struct {
    const char        *zip;        // archive a modifier (ou a creer)
    int                create;     // 1 = nouvelle archive : `zip` ne doit pas exister
    const char *const *del;        // chemins internes retires ; un dossier emporte son contenu
    int                ndel;
    const char *const *ren_from;   // renommages (un dossier deplace tout son contenu)
    const char *const *ren_to;
    int                nren;
    const ZipAdd      *add;
    int                nadd;
    // Copie BRUTE depuis une archive (`xzip` : une autre, ou `zip` elle-meme) : l'element
    // `xfrom[k]` (fichier ou dossier, avec tout son contenu) arrive sous `xto[k]`. Les donnees
    // compressees sont recopiees telles quelles -- ni decompression ni recompression, et une
    // entree chiffree le reste. Element absent de `xzip` : ZW_ERR_SRC, errpath le nomme.
    const char        *xzip;
    const char *const *xfrom;
    const char *const *xto;
    int                nx;
    // Si non NULL : l'ancienne version est DEPLACEE ici (annulation). Sinon elle disparait.
    const char        *backup;
    // Avancement (octets traites / a traiter). Renvoie 0 pour abandonner. Facultatif.
    int              (*tick)(void *ctx, unsigned long long done, unsigned long long total);
    void              *tick_ctx;
} ZipEdit;

enum {
    ZW_OK = 0,
    ZW_ERR_SRC,       // archive d'origine illisible ou au format non pris en charge (Zip64...)
    ZW_ERR_READ,      // un fichier a ajouter n'a pas pu etre lu (errpath le nomme)
    ZW_ERR_WRITE,     // ecriture impossible (disque plein, droits)
    ZW_ERR_BIG,       // un nom trop long, ou un fichier qui a grossi pendant sa lecture
    ZW_ERR_REPLACE,   // l'archive n'a pas pu etre remplacee (ouverte ailleurs ?) ou existe deja
    ZW_ERR_ABORT,     // abandon demande
    ZW_ERR_MEM,
    ZW_ERR_CORRUPT,   // extraction : donnees endommagees (CRC, flux) -- errpath nomme l'entree
    ZW_ERR_UNSUPPORTED // extraction : entree chiffree ou compressee autrement qu'en deflate
};

// Applique les modifications. Renvoie ZW_*. En cas d'erreur, `errpath` peut nommer le fichier
// en cause, et l'archive d'origine est inchangee.
int zipw_apply(const ZipEdit *e, char *errpath, size_t errcap);

// L'element `inner` (fichier ou dossier, explicite ou deduit des chemins) existe-t-il dans
// l'archive ? 1 = oui (*is_dir renseigne si non NULL), 0 = non ou archive illisible.
int zipw_exists(const char *zip, const char *inner, int *is_dir);

// --- Extraction -----------------------------------------------------------------------------
// Ecrit chaque element `inner[i]` (fichier, ou dossier avec tout son contenu, explicite ou deduit
// des chemins) au chemin disque `out[i]`. Les donnees sont decompressees en flux, verifiees (CRC,
// taille), datees comme dans l'archive. `out[i]` doit se trouver dans un dossier qui appartient a
// l'appelant (dossier de passage) : ce qui s'y trouve deja est ecrase. En cas d'erreur, ce qui a
// deja ete ecrit RESTE : a l'appelant de jeter son dossier de passage.
// Les entrees au nom dangereux (cf. zipw_name_safe) sont ecartees et comptees dans `skipped`.
typedef struct {
    const char        *zip;
    const char *const *inner;      // chemins internes, separateurs '/' ; "" = toute l'archive
    const char *const *out;        // chemins disque d'arrivee (UTF-8)
    int                n;
    int              (*tick)(void *ctx, unsigned long long done, unsigned long long total);
    void              *tick_ctx;
    int                skipped;    // sortie
} ZipExtract;
int zipw_extract(ZipExtract *x, char *errpath, size_t errcap);

// Un composant de nom (sans separateur) peut-il devenir un nom de fichier SANS surprise ? Refuse
// "", ".", "..", les caracteres interdits (dont ':' et les separateurs), le point ou l'espace
// final, et les noms de peripherique (CON, NUL, COM1, "nul.txt"...).
int zipw_name_safe(const char *c, size_t len);

// TESTS seulement : abaisse les seuils Zip64 (taille ou position, nombre d'elements) pour
// produire ces structures sur de petites archives. 0, 0 = valeurs du format.
void zipw_test_z64(unsigned long long at, unsigned entries);

#endif // ZIPWRITE_H
