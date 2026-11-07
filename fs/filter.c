#include "filter.h"
#include "search_match.h"
#include "query.h"
#include <string.h>

static int has_non_ascii(const char *s) {
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) if (*p >= 0x80) return 1;
    return 0;
}

FilterRelation filter_relation(const char *old_f, const char *new_f) {
    if (strcmp(old_f, new_f) == 0) return FILTER_IDENTICAL;

    // Le repli (casse + accents) n'est pas monotone sous concatenation : un prefixe d'octets
    // ne garantit plus l'inclusion des ensembles de resultats des qu'il y a de l'Unicode.
    // -> par securite, si l'un des filtres est non-ASCII, on force une re-evaluation complete.
    if (has_non_ascii(old_f) || has_non_ascii(new_f)) return FILTER_DISJOINT;
    // Un mot-cle n'est pas monotone non plus : "tag:Cli" (inconnue, ne laisse rien passer) puis
    // "tag:Client" doit ELARGIR le resultat. ':' et '-' sont les deux caracteres qui peuvent
    // changer la nature d'un jeton.
    if (strchr(old_f, ':') || strchr(new_f, ':') || strchr(old_f, '-') || strchr(new_f, '-'))
        return FILTER_DISJOINT;

    size_t lo = strlen(old_f);
    size_t ln = strlen(new_f);

    // new commence par old -> on a juste ajoute des caracteres a la fin.
    if (ln > lo && strncmp(new_f, old_f, lo) == 0) return FILTER_EXTENSION;
    // old commence par new -> on a retire des caracteres a la fin.
    if (lo > ln && strncmp(old_f, new_f, ln) == 0) return FILTER_REDUCTION;

    return FILTER_DISJOINT;
}

// Sous-chaine insensible a la casse ET aux accents (cf. search_match.c). On met en cache
// l'aiguille PAR THREAD : la requete n'est repliee qu'une fois par passe de filtrage, et
// chaque entree ne paie que le test (voie chaude ASCII = simple minuscule, zero syscall).
int filter_match(const char *name, const char *filter) {
    if (filter[0] == 0) return 1;   // filtre vide : tout passe
    static __declspec(thread) SMatchNeedle q;
    static __declspec(thread) char last[300] = { 1, 0 };   // sentinelle != "" pour forcer 1er prepare
    static __declspec(thread) int  ready = 0;
    if (!ready || strcmp(last, filter) != 0) {
        int i = 0; for (; filter[i] && i < 299; i++) last[i] = filter[i]; last[i] = 0;
        smatch_prepare(&q, filter);
        ready = 1;
    }
    return smatch_test(&q, name);
}

// Meme mise en cache PAR THREAD, mais sur une requete ANALYSEE : les mots-cles ne sont relus
// qu'au changement de texte, chaque entree ne paie que le test. La requete est un peu plus
// couteuse a preparer qu'une aiguille seule -- raison de plus pour ne la preparer qu'une fois
// par passe de filtrage, et non par entree.
// La requete est aussi a relire quand les ETIQUETTES changent : "tag:Client" designe un bit qui
// peut glisser (etiquette supprimee avant elle) ou apparaitre (etiquette creee apres la frappe).
static const Query *cached_query(const char *filter) {
    static __declspec(thread) Query    qq;
    static __declspec(thread) char     qlast[300] = { 1, 0 };   // sentinelle != "" : force le 1er parse
    static __declspec(thread) int      qready = 0;
    static __declspec(thread) unsigned qgen = 0;
    unsigned gen = query_tags_gen();
    if (!qready || qgen != gen || strcmp(qlast, filter) != 0) {
        int i = 0; for (; filter[i] && i < 299; i++) qlast[i] = filter[i]; qlast[i] = 0;
        query_parse(&qq, filter);
        qready = 1; qgen = gen;
    }
    return &qq;
}

int filter_match_entry(const char *name, int is_dir, const char *filter) {
    if (filter[0] == 0) return 1;
    return query_match(cached_query(filter), name, is_dir);
}

int filter_has_tags(const char *filter) {
    return filter[0] && strstr(filter, ":") && query_has_tags(cached_query(filter));
}

int filter_tags_ok(const char *path, const char *filter) {
    if (filter[0] == 0) return 1;
    return query_tags_ok(cached_query(filter), path);
}
