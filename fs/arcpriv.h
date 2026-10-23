#ifndef ARCPRIV_H
#define ARCPRIV_H

// Lecteurs d'archives autres que zip, appeles par fs/zipfmt.c (zip_open / zip_extract_stream /
// zip_close), et ecriture tar. Interne : le reste de l'application ne voit que les API zip_* de
// zipfmt.h et zipw_* de zipwrite.h.
//   *_open    : liste les entrees dans za (entries, count, kind, priv). Ne garde PAS `h` (c'est
//               zip_open qui le pose dans za->h) et ne le ferme pas.
//   *_extract : rend les donnees de l'entree i a `fl` (taille et CRC verifies par l'appelant).
//               Rend un ZIPX_*.
//   *_close   : libere za->priv.

#include "zipfmt.h"

int  tar_open(const char *path, HANDLE h, ZipArchive *za);
int  tar_extract(ZipArchive *za, int i, ZipFlush fl, void *fctx);
void tar_close(ZipArchive *za);

// Parcours SEQUENTIEL d'un tar (decompresse au vol), element par element, en-tetes bruts
// compris : ce que la reecriture (fs/tarwrite.c) recopie pour un element inchange -- droits,
// proprietaire, liens et extensions, meme ce que le listing ignore.
typedef struct {
    const unsigned char *raw;    size_t rawn;    // en-tetes etendus ('x', 'L', 'K') puis principal
    const unsigned char *hdr;                    // en-tete principal (512 octets, a la fin de raw)
    const char          *pax;    size_t paxn;    // donnees PAX de l'element (NULL si aucune)
    const unsigned char *klink;  size_t klinkn;  // en-tete 'K' + donnees (lien long), sinon NULL
    char                 name[1024];             // nom comme dans le listing ("" : la racine "./")
    int                  listed;                 // fichier ou dossier (ce que montre le listing)
    int                  is_dir;
    int                  global;                 // en-tete 'g' isole : vaut pour toute la suite
    unsigned long long   size, data_pos;         // donnees (sans le bourrage), position dans le tar
    long long            mtime;                  // secondes Unix
} TarItem;
typedef struct TarWalk TarWalk;
TarWalk *tar_walk_open(HANDLE h);                         // NULL = memoire ; ne ferme pas h
int      tar_walk_kind(const TarWalk *w);                 // ARC_TAR / ARC_TGZ / ARC_TXZ (contenu)
int      tar_walk_next(TarWalk *w, TarItem *it);          // 1 = element, 0 = fin, -1 = illisible
int      tar_walk_data(TarWalk *w, void *buf, size_t n);  // n octets des donnees courantes ; 1 = lus
void     tar_walk_close(TarWalk *w);

int  sz_open(const char *path, HANDLE h, ZipArchive *za);
int  sz_extract(ZipArchive *za, int i, ZipFlush fl, void *fctx);
void sz_close(ZipArchive *za);

// ---------------------------------------------------------------- ecriture
// Mecanique commune de fs/zipwrite.c, reprise par l'ecriture tar (fs/tarwrite.c).
#include "zipwrite.h"

int tarw_apply(const ZipEdit *e, char *errpath, size_t errcap);   // zipw_apply pour .tar / .tar.gz

int    zw_wpath(const char *utf8, wchar_t *w, int cap);   // chemin long (prefixe de chemin etendu), separateurs Windows
size_t zw_under(const char *name, const char *path);      // longueur de `path` si name est path ou dedans
unsigned long long zw_tree_size(const char *disk);        // octets de fichiers sous `disk`
// Parcourt `disk` (fichier ou dossier, recursivement, le dossier AVANT son contenu) : `v` recoit
// chaque element avec son chemin d'arrivee. `self` (l'archive ecrite) est saute. 0 = arret, et
// *err / errpath disent pourquoi si ce n'est pas `v` qui a refuse.
typedef int (*ZwVisit)(void *ctx, const char *disk, const char *dest, const WIN32_FILE_ATTRIBUTE_DATA *fa);
int zw_walk(const char *disk, const char *dest, const char *self, ZwVisit v, void *ctx, int *err, char *errpath, size_t errcap);
// La nouvelle version `wtmp` (ecrite a cote) remplace l'archive d'un coup ; l'ancienne part dans
// e->backup (annulation). Rend un ZW_*.
int zw_commit(const ZipEdit *e, const wchar_t *wzip, const wchar_t *wtmp);

// FILETIME (100 ns depuis 1601) d'une date Unix (secondes depuis 1970).
static __inline unsigned long long arc_unix_to_ft(long long t) {
    return (unsigned long long)(t * 10000000ll + 116444736000000000ll);
}

#endif // ARCPRIV_H
