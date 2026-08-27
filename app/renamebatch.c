// app/renamebatch.c -- renommage par lot, partie pure. Voir renamebatch.h pour le contrat.

#include <string.h>
#include <stdio.h>
#include "renamebatch.h"

// Coupe un nom en tige et extension. La regle est celle de l'Explorateur : le DERNIER point,
// et seulement s'il n'est pas en tete. ".gitignore" est un nom sans extension, pas une extension
// sans nom -- se tromper la-dessus renommerait tous les fichiers de configuration en rien du tout.
static void split_ext(const char *name, int is_dir, char *stem, int scap, char *ext, int ecap) {
    const char *dot = NULL;
    if (!is_dir)
        for (const char *p = name; *p; p++) if (*p == '.' && p != name) dot = p;
    if (dot) {
        int n = (int)(dot - name); if (n >= scap) n = scap - 1;
        memcpy(stem, name, (size_t)n); stem[n] = 0;
        snprintf(ext, (size_t)ecap, "%s", dot + 1);
    } else {
        snprintf(stem, (size_t)scap, "%s", name);
        ext[0] = 0;
    }
}

// Ajoute au tampon sans jamais deborder. Renvoie la nouvelle longueur.
static int put(char *out, int cap, int k, const char *s) {
    for (; *s && k < cap - 1; s++) out[k++] = *s;
    out[k] = 0;
    return k;
}

// Le jeton commence-t-il ici ? Renvoie sa longueur (crochets compris), 0 sinon.
// `digits` recoit le nombre de chiffres demande pour [nN] (0 = pas de remplissage).
static int token_at(const char *p, const char *word, int *digits) {
    if (*p != '[') return 0;
    const char *q = p + 1;
    for (const char *w = word; *w; w++, q++) {
        char a = (*q >= 'A' && *q <= 'Z') ? (char)(*q + 32) : *q;
        if (a != *w) return 0;
    }
    int d = 0;
    while (*q >= '0' && *q <= '9') { d = d * 10 + (*q - '0'); q++; }
    if (*q != ']') return 0;
    if (digits) *digits = d;
    return (int)(q - p) + 1;
}

// Remplace toutes les occurrences de `find` par `repl` dans `s`. `find` vide = rien a faire.
static void replace_all(const char *s, const char *find, const char *repl, char *out, int cap) {
    if (!find || !find[0]) { snprintf(out, (size_t)cap, "%s", s); return; }
    size_t fl = strlen(find);
    int k = 0;
    while (*s && k < cap - 1) {
        if (strncmp(s, find, fl) == 0) { k = put(out, cap, k, repl ? repl : ""); s += fl; }
        else out[k++] = *s++;
    }
    out[k] = 0;
}

void rb_apply(const char *name, int is_dir, int index,
              const char *model, const char *find, const char *repl,
              const char *date, char *out, int cap) {
    if (!out || cap <= 0) return;
    out[0] = 0;
    if (!name) return;

    char stem[RB_NAME_MAX], ext[RB_NAME_MAX];
    split_ext(name, is_dir, stem, (int)sizeof(stem), ext, (int)sizeof(ext));

    // Modele vide = on part du nom tel quel. C'est ce qui rend le champ "Remplacer" utilisable
    // seul, qui est le cas le plus courant : substituer un bout de nom sans rien reconstruire.
    char built[RB_NAME_MAX * 2];
    int k = 0;
    if (!model || !model[0]) {
        k = put(built, (int)sizeof(built), 0, name);
    } else {
        for (const char *p = model; *p && k < (int)sizeof(built) - 1; ) {
            int d = 0, len;
            if      ((len = token_at(p, "nom",  NULL)))  { k = put(built, (int)sizeof(built), k, stem); p += len; }
            else if ((len = token_at(p, "ext",  NULL)))  { k = put(built, (int)sizeof(built), k, ext);  p += len; }
            else if ((len = token_at(p, "date", NULL)))  { k = put(built, (int)sizeof(built), k, date ? date : ""); p += len; }
            else if ((len = token_at(p, "n",    &d)))    {
                char num[32];
                if (d > 1) snprintf(num, sizeof(num), "%0*d", d, index + 1);
                else       snprintf(num, sizeof(num), "%d", index + 1);
                k = put(built, (int)sizeof(built), k, num);
                p += len;
            }
            else built[k++] = *p++;
        }
        built[k] = 0;
        // Le modele n'a pas parle d'extension : on garde celle du fichier. Sans cette regle,
        // taper "photo-[n]" transformerait des JPEG en fichiers sans extension -- une perte
        // silencieuse que personne ne demande, et que l'apercu ne suffirait pas a excuser.
        if (ext[0] && !strstr(model, "[ext]") && !strstr(model, "[EXT]")) {
            k = put(built, (int)sizeof(built), k, ".");
            k = put(built, (int)sizeof(built), k, ext);
        }
    }

    replace_all(built, find, repl, out, cap);
}

// Les huit caracteres que Windows refuse dans un nom, plus les caracteres de controle.
static int bad_char(unsigned char c) {
    if (c < 32) return 1;
    return c == '\\' || c == '/' || c == ':' || c == '*' ||
           c == '?'  || c == '"' || c == '<' || c == '>' || c == '|';
}

// Noms reserves par MS-DOS, toujours refuses quarante ans plus tard -- avec ou sans extension :
// "CON.txt" est refuse comme "CON". La comparaison porte donc sur la TIGE.
static int reserved(const char *stem) {
    static const char *R[] = { "con", "prn", "aux", "nul" };
    char low[16]; int n = 0;
    for (const char *p = stem; *p && n < 15; p++, n++)
        low[n] = (*p >= 'A' && *p <= 'Z') ? (char)(*p + 32) : *p;
    low[n] = 0;
    if (n == 0) return 0;
    for (int i = 0; i < 4; i++) if (strcmp(low, R[i]) == 0) return 1;
    if ((n == 4) && (strncmp(low, "com", 3) == 0 || strncmp(low, "lpt", 3) == 0) &&
        low[3] >= '1' && low[3] <= '9') return 1;
    return 0;
}

int rb_validate(const char *name) {
    if (!name || !name[0]) return RB_EMPTY;
    size_t n = strlen(name);
    if (n > 255) return RB_TOOLONG;
    for (size_t i = 0; i < n; i++) if (bad_char((unsigned char)name[i])) return RB_BADCHAR;
    // Espace ou point FINAL : l'analyseur de chemins du shell les replie silencieusement, si bien
    // que le fichier pose ne porte pas le nom demande -- et qu'on ne sait plus le designer ensuite.
    if (name[n - 1] == ' ' || name[n - 1] == '.') return RB_TRAILING;
    char stem[RB_NAME_MAX], ext[RB_NAME_MAX];
    split_ext(name, 0, stem, (int)sizeof(stem), ext, (int)sizeof(ext));
    if (reserved(stem)) return RB_RESERVED;
    return RB_OK;
}
