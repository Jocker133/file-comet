#ifndef GREP_H
#define GREP_H

#include <stddef.h>
#include "search_match.h"   // SMatchNeedle (voie Unicode)

// RECHERCHE DANS LE CONTENU DES FICHIERS -- le moteur, pur. Il ne connait ni le parcours des
// dossiers, ni l'affichage : on lui donne un tampon (ou un chemin) et une aiguille, il rend
// des correspondances avec leur ligne et un extrait. C'est ce qui le rend testable seul, et
// c'est ce qui permettra de le faire tourner sur les workers du parcours parallele.
//
// CE QU'IL FAIT MIEUX QU'UN GREP DE PROGRAMMEUR : il ignore les accents. "cafe" trouve "cafe" et
// "cafe" accentue, comme la recherche de noms le fait deja -- meme replieur (search_match). Le
// repli NLS coute cher : il n'est paye que sur les lignes qui contiennent du non-ASCII ; toute
// ligne ASCII passe par une comparaison octet a octet avec une table de minuscules.
//
// CE QU'IL NE FAIT PAS ENCORE : les expressions regulieres (un moteur a ecrire, sans retour
// arriere), et la lecture par blocs des tres gros fichiers -- un fichier au-dela du plafond est
// saute et compte comme tel, pas lu a moitie.

#define GREP_EXCERPT 256   // octets d'extrait par correspondance (fenetre autour du match)
#define GREP_NEEDLE  512

typedef struct GrepOpts {
    int    match_case;   // 1 = casse exacte, octet a octet ; 0 = insensible
    int    whole_word;   // 1 = la correspondance doit etre bordee de non-lettres
    int    accents;      // 1 = accents ignores (repli sur les lignes non-ASCII) ; sans effet si match_case
    size_t max_bytes;    // fichiers plus gros : sautes (0 = pas de plafond)
    int    excerpt;      // largeur de l'extrait, <= GREP_EXCERPT (0 = GREP_EXCERPT)
} GrepOpts;

// Aiguille preparee UNE fois, reutilisee sur N fichiers (le repli NLS ne se paie qu'ici).
typedef struct GrepNeedle {
    char         raw[GREP_NEEDLE];
    int          len;
    char         low[GREP_NEEDLE];   // minuscule ASCII : la voie chaude
    int          ascii;              // 1 = aucun octet >= 0x80 dans l'aiguille
    SMatchNeedle folded;             // casse + accents replies : la voie Unicode
    GrepOpts     o;
} GrepNeedle;

typedef struct GrepHit {
    int  line;                 // numero de ligne, a partir de 1
    int  lo, hi;               // plage d'OCTETS de la correspondance dans `text`
    int  cut_left, cut_right;  // l'extrait est une fenetre : rogne a gauche / a droite
    int  base;                 // octet de la ligne ou commence `text` (base + lo = place dans la ligne)
    char text[GREP_EXCERPT];   // la ligne (sans CR/LF), ou une fenetre centree sur le match
} GrepHit;

typedef struct GrepStats {
    int lines;          // lignes parcourues
    int folded_lines;   // lignes passees par le repli Unicode (cout)
    int truncated;      // 1 = plus de correspondances que `cap` : on s'est arrete
} GrepStats;

// Codes de retour negatifs de grep_file. Un fichier SAUTE n'est pas une erreur : c'est une
// decision, et l'appelant doit pouvoir la compter et la dire ("12 fichiers binaires ignores").
enum { GREP_SKIP_BINARY = -1, GREP_SKIP_SIZE = -2, GREP_ERR_OPEN = -3, GREP_ERR_MEM = -4,
       GREP_BAD_NEEDLE = -5 };

void grep_prepare(GrepNeedle *n, const char *query, const GrepOpts *o);

// Cherche dans un tampon UTF-8 (pas forcement termine par 0). Renvoie le nombre de
// correspondances ecrites dans `hits` (au plus `cap`), ou GREP_BAD_NEEDLE.
int  grep_buffer(const char *buf, size_t len, const GrepNeedle *n, GrepHit *hits, int cap, GrepStats *st);

// Ouvre, lit, decode (BOM UTF-8 / UTF-16), ecarte le binaire, puis grep_buffer.
int  grep_file(const char *abs_path, const GrepNeedle *n, GrepHit *hits, int cap, GrepStats *st);

// La moitie "lecture" de grep_file, seule : le fichier entier en UTF-8 (BOM traites, binaire
// ecarte, termine par 0), a liberer par free. NULL et un code GREP_SKIP_* / GREP_ERR_* dans `err`
// sinon. Sert a l'apercu d'une correspondance, qui doit lire le fichier exactement comme la
// passe l'a lu -- sinon la ligne 4471 de l'un ne serait pas la ligne 4471 de l'autre.
char *grep_load_text(const char *abs_path, size_t max_bytes, size_t *out_n, int *err);

// Un octet nul dans le premier bloc : ce n'est pas du texte.
int  grep_is_binary(const char *buf, size_t len);

// L'apercu AFFICHE une ligne tabulations developpees (GREP_TAB_W espaces) et sans CR ; ce qu'on y
// selectionne se copie pourtant tel que le fichier l'ecrit. Colonne d'affichage (en octets) ->
// position dans la ligne brute `raw[0, n)`. Une colonne qui tombe dans le developpe d'une
// tabulation va au bord le plus proche. Pur.
#define GREP_TAB_W 4
int  grep_display_to_raw(const char *raw, int n, int dcol);

#endif // GREP_H
