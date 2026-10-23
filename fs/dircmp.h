#ifndef DIRCMP_H
#define DIRCMP_H

// Comparaison de deux dossiers, sous-dossiers compris.
//
// Les deux arborescences sont parcourues ensemble, niveau par niveau : les noms de chaque cote
// sont tries (casse ignoree, comme Windows) puis fusionnes. Un dossier present des deux cotes est
// examine a l'interieur, et se dit "different" si quelque chose differe dedans, a n'importe quelle
// profondeur. Un dossier present d'un seul cote tient sur UNE ligne (taille totale, nombre
// d'elements) : son contenu n'a pas de vis-a-vis a comparer.
//
// Deux fichiers de meme nom : taille et date d'abord (a 2 s pres -- la precision des dates FAT,
// des cles USB et des zip : une copie vers ces supports arrondit). Sur demande, le CONTENU des
// fichiers de meme taille est relu et compare octet a octet : une date qui ment (copie qui la
// change, restauration) ne fait plus voir de difference, et une meme date ne cache plus un
// contenu different.
//
// Les liens de dossier (jonctions, liens symboliques) ne sont pas suivis : un lien vers un parent
// ferait tourner la comparaison sans fin.

#include <stddef.h>

enum {
    DC_SAME = 0,
    DC_LEFT_ONLY,       // seulement a gauche
    DC_RIGHT_ONLY,      // seulement a droite
    DC_LEFT_NEWER,      // different, et plus recent a gauche
    DC_RIGHT_NEWER,     // different, et plus recent a droite
    DC_DIFF,            // different, a dates egales (contenu, ou taille)
    DC_KIND,            // fichier d'un cote, dossier de l'autre
    DC_ERROR            // illisible d'un cote au moins (droits, disque)
};

typedef struct DcRow {
    size_t             rel;            // chemin relatif (separateurs '\\'), decalage dans `names`
    unsigned char      is_dir;         // dossier (des deux cotes, ou du seul cote present)
    unsigned char      state;          // DC_*
    unsigned char      ldir, rdir;     // cote par cote : dossier ? (DC_KIND : l'un et pas l'autre)
    unsigned short     depth;          // 0 = au premier niveau
    unsigned long long lsize, rsize;   // dossier d'un seul cote : taille totale de son contenu
    unsigned long long lmtime, rmtime; // FILETIME 64 bits, 0 = absent
    unsigned           litems, ritems; // dossier d'un seul cote : elements dedans
} DcRow;

typedef struct {
    DcRow *rows;                       // dans l'ordre d'affichage : un dossier, puis son contenu
    int    n, cap;
    char  *names;
    size_t nn, ncap;
    int    ndiff;                      // lignes de FICHIERS (ou dossiers d'un seul cote) qui different
    unsigned long long files, bytes;   // fichiers vus, octets relus (avancement)
} DcResult;

typedef struct {
    int            content;            // relire le contenu des fichiers de meme taille
    volatile long *cancel;             // non nul = abandon (le resultat partiel est jete)
    // Avancement (fichiers vus, octets relus), appele de temps en temps. Facultatif.
    void         (*tick)(void *ctx, unsigned long long files, unsigned long long bytes);
    void          *tick_ctx;
} DcOptions;

// Compare `left` et `right` (chemins UTF-8). 1 = fait ; 0 = abandon, ou un des deux dossiers
// illisible (out->n == 0). A liberer par dircmp_free dans tous les cas.
int  dircmp_run(const char *left, const char *right, const DcOptions *o, DcResult *out);
void dircmp_free(DcResult *r);
static __inline const char *dircmp_rel(const DcResult *r, int i) { return r->names + r->rows[i].rel; }

// Verdict pour deux FICHIERS de meme nom (pur, pour les tests). `same_content` : resultat de la
// relecture, -1 si elle n'a pas eu lieu (taille et date font alors foi).
int  dircmp_verdict(unsigned long long lsize, unsigned long long lmtime, unsigned long long rsize,
                    unsigned long long rmtime, int same_content /* -1 inconnu, 0, 1 */);

#endif // DIRCMP_H
