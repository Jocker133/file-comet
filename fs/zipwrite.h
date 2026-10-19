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
// Limites (format zip classique, sans Zip64) : 65 535 elements, fichiers et archive de moins de
// 4 Gio. Au-dela, refus propre (ZW_ERR_BIG) plutot qu'une archive que personne ne relirait.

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
    ZW_ERR_BIG,       // depasse les limites du format sans Zip64
    ZW_ERR_REPLACE,   // l'archive n'a pas pu etre remplacee (ouverte ailleurs ?) ou existe deja
    ZW_ERR_ABORT,     // abandon demande
    ZW_ERR_MEM
};

// Applique les modifications. Renvoie ZW_*. En cas d'erreur, `errpath` peut nommer le fichier
// en cause, et l'archive d'origine est inchangee.
int zipw_apply(const ZipEdit *e, char *errpath, size_t errcap);

// L'element `inner` (fichier ou dossier, explicite ou deduit des chemins) existe-t-il dans
// l'archive ? 1 = oui (*is_dir renseigne si non NULL), 0 = non ou archive illisible.
int zipw_exists(const char *zip, const char *inner, int *is_dir);

#endif // ZIPWRITE_H
