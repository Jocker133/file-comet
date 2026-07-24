#ifndef FILTER_H
#define FILTER_H

// Relation entre l'ancien et le nouveau texte de filtre. C'est elle qui permet
// de ne PAS tout refiltrer a chaque touche.
typedef enum FilterRelation {
    FILTER_IDENTICAL,   // identique -> rien a faire
    FILTER_EXTENSION,   // new = old + caracteres (old prefixe de new) -> sous-ensemble
    FILTER_REDUCTION,   // old = new + caracteres (new prefixe de old)  -> refiltrer tout
    FILTER_DISJOINT     // sans rapport                                 -> refiltrer tout
} FilterRelation;

// Classe la relation entre l'ancien et le nouveau filtre.
FilterRelation filter_relation(const char *old_f, const char *new_f);

// 1 si `filter` est une sous-chaine de `name` (insensible a la casse).
// Un filtre vide correspond a tout.
int filter_match(const char *name, const char *filter);

#endif // FILTER_H
