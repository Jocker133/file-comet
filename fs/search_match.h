#ifndef SEARCH_MATCH_H
#define SEARCH_MATCH_H

#include <wchar.h>   // wchar_t (pour smatch_fold_w)

// Recherche de sous-chaine UTF-8 INSENSIBLE A LA CASSE ET AUX ACCENTS, sans dependance
// externe (tout via les API NLS de Windows : NormalizeString + LCMapStringW + GetStringTypeW).
//
// Principe : on "replie" (fold) une chaine en forme canonique de comparaison =
//   decomposition NFKD (detache les accents, eclate les ligatures) -> minuscule (locale
//   invariante, reproductible) -> suppression des marques non-espacantes (les diacritiques).
// Ainsi "Cafe", "café", "CAFÉ" se replient tous en "cafe", et un simple `strstr` sur les
// formes repliees suffit (l'UTF-8 etant auto-synchronisant, une sous-chaine d'octets valide
// correspond a une sous-chaine de code points).
//
// Voie CHAUDE : un nom de fichier ASCII n'a aucun accent -> son repli est une simple
// minuscule (zero appel systeme). Seuls les noms reellement non-ASCII paient le cout NLS,
// et l'aiguille (la requete) n'est repliee qu'UNE fois (cf. SMatchNeedle).

// Aiguille pre-preparee : la requete repliee une seule fois, reutilisable sur N noms.
typedef struct {
    int  empty;          // 1 = requete vide -> tout matche
    char folded[1024];   // requete repliee (UTF-8)
} SMatchNeedle;

// Replie `utf8` dans `out` (UTF-8, minuscule + sans diacritiques). Renvoie la longueur
// ecrite (hors '\0'). Robuste : sur entree invalide/trop longue, retombe sur une forme
// degradee plutot que d'echouer.
int  smatch_fold(const char *utf8, char *out, int out_cap);

// Idem mais depuis de l'UTF-16 (evite un aller-retour UTF-8->UTF-16). Utilise par le
// worker de recherche, qui a deja le nom en wchar : on PRE-REPLIE chaque nom une fois au
// walk, comme on precalcule deja les cles de tri.
int  smatch_fold_w(const wchar_t *w16, char *out, int out_cap);

// Teste une aiguille contre un nom DEJA REPLIE (par smatch_fold/_w). Pur `strstr`, zero
// appel systeme : c'est le chemin de la recherche recursive a grande echelle.
int  smatch_test_folded(const SMatchNeedle *q, const char *folded_name);

// Prepare une aiguille a partir d'une requete brute (replie la requete une fois).
void smatch_prepare(SMatchNeedle *q, const char *query);

// 1 si `name` contient l'aiguille (insensible casse+accents), 0 sinon. Voie chaude ASCII.
int  smatch_test(const SMatchNeedle *q, const char *name);

// Convenance : prepare + teste en un appel (pour les petites listes ; pour les grosses,
// preferer smatch_prepare une fois puis smatch_test par entree).
int  smatch(const char *name, const char *query);

// Position du match pour le SURLIGNAGE : 1re occurrence de `query` dans `name` (memes
// regles que smatch : casse + accents ignores) -> plage d'OCTETS [*lo, *hi) dans `name`
// ORIGINAL (pas la forme repliee). 1 si trouve. Pense pour l'AFFICHAGE (quelques dizaines
// d'appels par frame, cache de la requete repliee) ; thread UI uniquement.
int  smatch_find_range(const char *name, const char *query, int *lo, int *hi);

// Repli codepoint par codepoint AVEC CARTE DE RETOUR : pour chaque octet replie, [src0, src1) =
// la plage d'octets du codepoint d'origine dans `s`. C'est ce qui permet de retrouver, dans le
// texte tel qu'il est ecrit, la plage a surligner apres une recherche sur la forme repliee.
// `s` n'a pas a etre termine par 0 : on s'arrete a `len`. Sans etat, donc utilisable sur
// n'importe quel thread -- c'est la voie du grep, ligne par ligne, sur les workers.
// Renvoie la longueur repliee (out termine par 0 ; src0/src1 ont out_cap entrees).
int  smatch_fold_map(const char *s, int len, char *out, int out_cap, int *src0, int *src1);

#endif // SEARCH_MATCH_H
