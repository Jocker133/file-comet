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

// 1 si `filter` est une sous-chaine de `name` (insensible a la casse et aux accents).
// Un filtre vide correspond a tout. Test de TEXTE pur : c'est ce qu'il faut pour chercher dans
// des libelles (popup des types) ou des noms de dossiers, la ou les mots-cles n'ont pas de sens.
int filter_match(const char *name, const char *filter);

// Idem pour une entree de LISTING, ou le texte tape peut porter des mots-cles ("type:image",
// "ext:pdf", "-brouillon") en plus des termes de nom. Voir fs/query.h.
int filter_match_entry(const char *name, int is_dir, const char *filter);

// Etiquettes ("tag:Nom", "-tag:Nom") : le seul critere qui demande le CHEMIN de l'element.
// L'appelant ne fabrique le chemin que si filter_has_tags le reclame.
int filter_has_tags(const char *filter);
int filter_tags_ok(const char *path, const char *filter);

#endif // FILTER_H
