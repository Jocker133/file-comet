#ifndef GREPSEARCH_H
#define GREPSEARCH_H

// RECHERCHE DANS LE CONTENU : la PASSE parallele sur un ensemble de fichiers (cf. grepset.h).
//
// L'ensemble connait deja chaque chemin et chaque taille : la passe n'a pas a re-parcourir le
// disque. Elle se repartit les fichiers par tranches, chaque worker lit et cherche dans ses
// propres arenes, et le thread UI fusionne a la fin en une liste plate de correspondances,
// groupees par fichier dans l'ordre de l'ensemble.
//
// Pourquoi une passe entiere plutot que fichier par fichier a la frappe : ouvrir cent mille
// fichiers a chaque caractere tape n'a pas de sens. La phrase se POSE (anti-rebond, chez
// l'appelant), puis la passe part, annulable par la frappe suivante.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "arena.h"
#include "grep.h"
#include "grepset.h"

#define GREP_PER_FILE    200          // correspondances gardees par fichier
#define GREP_HITS_MAX    200000       // au total (~55 Mo d'extraits) ; au-dela on s'arrete, et on le dit
#define GREP_MAX_BYTES   (8u << 20)   // fichier plus gros : saute. Un texte de plus de 8 Mo est un
                                      // journal ou un export, rarement ce qu'on cherche ; ce sera
                                      // un reglage, pas une constante

typedef struct GrepRun GrepRun;   // une passe en vol (opaque)

typedef struct GrepResults {
    GrepHit *hits;         // a plat, groupees par fichier, fichiers dans l'ordre de l'ensemble
    int     *hit_file;     // indice dans l'ensemble, par correspondance
    int      n;
    int      files_scanned, files_hit, skip_bin, skip_size, skip_mask;
    int      truncated;    // GREP_HITS_MAX atteint : la liste est incomplete
    unsigned long long ms;
} GrepResults;

// Lance la passe sur `set` (qui doit lui survivre) avec `needle` (copiee) ; `mask` restreint les
// noms (cf. grepset_mask_match ; NULL ou vide = tous). Poste WM_APP a g_hwnd a la fin.
GrepRun *grep_run_start(const GrepSet *set, const GrepNeedle *needle, const char *mask);
int      grep_run_done(const GrepRun *r);       // 1 quand tous les workers ont fini
int      grep_run_progress(const GrepRun *r);   // fichiers deja distribues (0..set->n)
// Signale l'abandon, ATTEND les workers, libere. Sans resultat.
void     grep_run_cancel(GrepRun *r);
// Fusionne dans `out` (memoire prise dans `arena`, remise a zero d'abord), puis libere la passe.
// A appeler quand grep_run_done.
void     grep_run_collect(GrepRun *r, GrepResults *out, Arena *arena);

#endif // GREPSEARCH_H
