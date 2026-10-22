#ifndef ZIPFMT_H
#define ZIPFMT_H

// Lecture d'archives ZIP (navigation LECTURE SEULE) : parseur du repertoire central +
// inflate RFC 1951 MAISON (zero dependance, dans l'esprit du projet). Methodes 0 (stored) et 8
// (deflate) ; Zip64 (archives et fichiers de plus de 4 Gio, plus de 65 535 elements) ; entrees
// chiffrees signalees, pas extraites ; CRC verifie a l'extraction.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stddef.h>
#include "files.h"   // FileList/FileEntry/Arena (zip_scan)

typedef struct ZipEntry {
    char               name[520];   // chemin DANS l'archive, separateurs '/', UTF-8, sans '/' final
    unsigned long long usize;       // taille decompressee
    unsigned long long mtime;       // FILETIME 64 bits (converti du couple date/heure DOS)
    unsigned long long csize;       // taille compressee
    unsigned long long lho;         // offset du local header dans le fichier archive
    unsigned int       crc32;       // CRC-32 attendu (verifie a l'extraction)
    unsigned short     method;      // 0 = stored, 8 = deflate
    unsigned char      is_dir;      // entree repertoire ('/' final dans l'archive)
    unsigned char      encrypted;   // bit 0 des flags : non extractible ici
} ZipEntry;

typedef struct ZipArchive {
    HANDLE    h;        // fichier ouvert (lecture, partage complet)
    ZipEntry *entries;  // malloc ; libere par zip_close
    int       count;
} ZipArchive;

// Ouvre l'archive et parse son repertoire central. 1 = OK (za rempli), 0 = pas un zip / erreur.
int  zip_open(const char *path_utf8, ZipArchive *za);
void zip_close(ZipArchive *za);

// Extrait l'entree i en memoire : *out = malloc(usize), a liberer par l'appelant.
// 1 = OK ; 0 = erreur (repertoire, chiffre, methode non geree, flux corrompu...).
int zip_extract(ZipArchive *za, int i, void **out);

// Extrait l'entree i EN FLUX : les donnees decompressees arrivent a `sink` par morceaux (au plus
// 64 Kio), sans jamais tenir le fichier en memoire. Taille et CRC sont verifies a la fin : un
// ZIPX_ERR_CORRUPT peut donc arriver APRES que tout a ete rendu, et le puits doit alors jeter ce
// qu'il a recu. `sink` renvoie 0 pour arreter (ZIPX_ERR_SINK). Une entree repertoire ne rend rien.
typedef int (*ZipSink)(void *ctx, const unsigned char *p, size_t n);
enum { ZIPX_OK = 0, ZIPX_ERR_READ, ZIPX_ERR_CORRUPT, ZIPX_ERR_UNSUPPORTED, ZIPX_ERR_SINK, ZIPX_ERR_MEM };
int zip_extract_stream(ZipArchive *za, int i, ZipSink sink, void *ctx);

// inflate brut RFC 1951 : decompresse src (srclen octets) dans dst (capacite dstcap).
// Renvoie le nombre d'octets ecrits, ou -1 si flux invalide / dst trop petit.
long long zip_inflate(const unsigned char *src, size_t srclen, unsigned char *dst, size_t dstcap);

// --- Navigation "un zip est un dossier" ---

// Le nom se termine-t-il par ".zip" (insensible a la casse) ?
int zip_is_archive_name(const char *name);

// CRC-32 (polynome 0xEDB88320, celui du format zip). Expose pour les tests.
unsigned int zip_crc32(const void *data, size_t n);
// Meme CRC, en plusieurs morceaux : crc = zip_crc32_update(0, ...) puis on enchaine.
unsigned int zip_crc32_update(unsigned int crc, const void *data, size_t n);

// Nom brut d'une entree -> UTF-8, separateurs '/' : bit 11 des flags = deja UTF-8, sinon
// l'ancienne page OEM 437. Partage avec l'ecriture (fs/zipwrite.c).
void zip_name_utf8(const unsigned char *raw, unsigned int len, unsigned int flags, char *out, size_t cap);

// Extrait l'entree d'un chemin VIRTUEL vers %TEMP%\FileComet-Zip\<nom> (ecrase). 1 = OK
// avec le chemin de la copie dans out (UTF-8) ; 0 = chemin non virtuel ou erreur.
int zip_materialize(const char *path, char *out, int cap);

// Decoupe un chemin VIRTUEL "C:\...\archive.zip\sous\dossier" : si un composant .zip est
// un FICHIER existant sur disque, renvoie 1 avec zippath = chemin de l'archive et
// inner = reste en separateurs '/' ("" = racine de l'archive). 0 = chemin normal.
int zip_split_path(const char *path, char *zippath, int zcap, char *inner, int icap);

// Liste un "dossier" DE l'archive comme files_scan (entrees dans les arenes fournies).
// Les sous-dossiers sont SYNTHETISES depuis les chemins (toutes les archives n'ont pas
// d'entrees repertoire explicites).
FileList zip_scan(Arena *entries_arena, Arena *str_arena, const char *zippath, const char *inner);

#endif // ZIPFMT_H
