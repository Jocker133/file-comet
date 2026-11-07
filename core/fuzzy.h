#ifndef FUZZY_H
#define FUZZY_H

// APPARIEMENT FLOU des palettes (Options) : les lettres de la requete doivent apparaitre DANS
// L'ORDRE, pas forcement cote a cote -- "tgl" trouve "Toggle", "sz" trouve "Size". Chaque
// alignement possible recoit un score, et le meilleur est retenu :
//   100 - 3 par caractere du texte non apparie - position de la premiere lettre trouvee,
//   +200 par lettre qui suit directement la precedente, -50 par caractere d'ecart au-dela de 5,
//   +50 sur la toute premiere lettre du texte, +30 sur une majuscule apres une minuscule,
//   +25 apres un espace ou un '_'.
// La recherche du meilleur alignement est recursive et BORNEE (10 appels par texte) : un texte
// long ou la lettre revient souvent n'est pas explore en entier.
//
// Une option se note par MOTS de la requete (coupee aux espaces) : chaque mot sur le titre, sur
// la description (qui compte pour 3/4) et sur chaque mot-cle. Le total est la somme ; une option
// n'est retenue que s'il est positif -- une seule lettre perdue dans une longue description ne
// suffit pas. Le classement est par total decroissant. Avec plusieurs mots, une option qui les
// trouve TOUS passe devant une option a qui il en manque (bonus par mot trouve).
//
// Comparaison sans la casse ni les accents (latin, grec et cyrillique de base).

#define FUZZY_MARKS 64   // lettres trouvees gardees par texte (pour les surligner)

typedef struct FuzzyMarks {
    int n;
    int pos[FUZZY_MARKS];   // indices de CARACTERES (code points) dans le texte
} FuzzyMarks;

// Note une option. `keywords` : mots-cles separes par des virgules, ou NULL. Renvoie 1 si au moins
// un mot de la requete a trouve une correspondance quelque part ; *score = total ; tm / dm (peuvent
// etre NULL) recoivent les lettres trouvees du titre et de la description.
int fuzzy_score_item(const char *query, const char *title, const char *desc, const char *keywords,
                     int *score, FuzzyMarks *tm, FuzzyMarks *dm);

// Classement par score DECROISSANT. Le tri n'est pas stable : deux scores egaux sortent dans
// l'ordre que lui donne son partage (tri rapide, mediane de trois, insertion sous 12 elements).
typedef struct FuzzyRank { int item, score; } FuzzyRank;
void fuzzy_rank_sort(FuzzyRank *a, int n);

#endif // FUZZY_H
