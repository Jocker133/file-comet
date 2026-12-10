// fs/query.c — analyse de la requete de recherche (voir query.h).

#include "query.h"
#include <string.h>

// --- Categories ------------------------------------------------------------------------------
// On pense "images", pas "png, jpg, jpeg, webp, heic, avif". Une poignee de categories couvre
// l'essentiel des besoins et evite d'enumerer six extensions a la main.
//
// Les listes sont volontairement COURTES : les formats vraiment rencontres. Une liste
// exhaustive ne servirait qu'a ralentir la comparaison pour des extensions que personne ne
// cherche -- et `ext:` reste la pour le cas precis.
typedef struct { unsigned bit; const char *exts; } Cat;
static const Cat CATS[] = {
    { QC_IMAGE,   "png jpg jpeg gif bmp webp tif tiff heic avif svg ico tga dds" },
    { QC_VIDEO,   "mp4 mkv avi mov wmv webm flv m4v mpg mpeg" },
    { QC_AUDIO,   "mp3 wav flac aac ogg m4a wma opus" },
    { QC_DOC,     "pdf doc docx xls xlsx ppt pptx odt ods odp txt rtf md csv" },
    { QC_ARCHIVE, "zip rar 7z tar gz bz2 xz iso cab" },
    { QC_CODE,    "c h cpp hpp cc cs js ts jsx tsx py rb go rs java kt php html css scss "
                  "json xml yml yaml toml sh bat ps1 sql lua" },
};
#define CATS_N ((int)(sizeof(CATS) / sizeof(CATS[0])))

// Valeurs acceptees par "type:". L'anglais est la forme CANONIQUE (celle qu'ecrivent les
// boutons) ; le francais est accepte en plus, pour que taper le mot qu'on lit a l'ecran
// fonctionne. Ajouter une langue = ajouter des lignes ici, rien d'autre.
typedef struct { const char *word; unsigned bit; } TypeWord;
static const TypeWord TYPES[] = {
    { "file", QK_FILE }, { "fichier", QK_FILE },
    { "folder", QK_DIR }, { "dir", QK_DIR }, { "dossier", QK_DIR },
    { "image", QC_IMAGE }, { "img", QC_IMAGE },
    { "video", QC_VIDEO },
    { "audio", QC_AUDIO }, { "son", QC_AUDIO },
    { "document", QC_DOC }, { "doc", QC_DOC },
    { "archive", QC_ARCHIVE },
    { "code", QC_CODE },
};
#define TYPES_N ((int)(sizeof(TYPES) / sizeof(TYPES[0])))

static char lower_ascii(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }

// Comparaison ASCII insensible a la casse, bornee. Les mots-cles sont ASCII par construction.
static int eq_ci(const char *a, const char *b) {
    for (;; a++, b++) {
        char x = lower_ascii(*a), y = lower_ascii(*b);
        if (x != y) return 0;
        if (!x) return 1;
    }
}

// Extension d'un nom, en minuscules et sans le point. "" si le nom n'en a pas.
// Un point de TETE ne compte pas : ".gitignore" est un nom cache, pas une extension "gitignore".
static void ext_of(const char *name, char *out, int cap) {
    out[0] = 0;
    int last = -1;
    for (int i = 0; name[i]; i++) if (name[i] == '.') last = i;
    if (last <= 0) return;                       // pas de point, ou point en tete
    int w = 0;
    for (int i = last + 1; name[i] && w < cap - 1; i++) out[w++] = lower_ascii(name[i]);
    out[w] = 0;
}

// L'extension `e` figure-t-elle dans la liste `list` (mots separes par des espaces) ?
static int in_list(const char *list, const char *e) {
    if (!e[0]) return 0;
    int n = (int)strlen(e);
    for (const char *p = list; *p; ) {
        const char *s = p;
        while (*p && *p != ' ') p++;
        if ((int)(p - s) == n && strncmp(s, e, (size_t)n) == 0) return 1;
        while (*p == ' ') p++;
    }
    return 0;
}

// Bits de categorie d'une extension (0 si elle n'appartient a aucune).
static unsigned cat_bits(const char *e) {
    unsigned b = 0;
    for (int i = 0; i < CATS_N; i++) if (in_list(CATS[i].exts, e)) b |= CATS[i].bit;
    return b;
}

// Ajoute une extension a la liste exigee (ignore les doublons et le trop-plein).
static void add_ext(Query *q, const char *s, int len) {
    if (len <= 0 || len >= Q_EXTLEN || q->ext_n >= Q_EXTS) return;
    char e[Q_EXTLEN];
    for (int i = 0; i < len; i++) e[i] = lower_ascii(s[i]);
    e[len] = 0;
    for (int i = 0; i < q->ext_n; i++) if (strcmp(q->ext[i], e) == 0) return;
    memcpy(q->ext[q->ext_n++], e, (size_t)len + 1);
}

// "ext:pdf,docx" -> deux extensions. La virgule evite d'avoir a repeter le mot-cle.
static void parse_ext_value(Query *q, const char *v) {
    const char *s = v;
    for (const char *p = v; ; p++) {
        if (*p == ',' || *p == 0) {
            int len = (int)(p - s);
            if (len > 0 && s[0] == '.') { s++; len--; }   // "ext:.pdf" tolere
            add_ext(q, s, len);
            if (*p == 0) break;
            s = p + 1;
        }
    }
}

static void parse_type_value(Query *q, const char *v) {
    // Plusieurs valeurs possibles : "type:image,video".
    const char *s = v;
    for (const char *p = v; ; p++) {
        if (*p == ',' || *p == 0) {
            char w[32]; int len = (int)(p - s);
            if (len > 0 && len < (int)sizeof(w)) {
                memcpy(w, s, (size_t)len); w[len] = 0;
                for (int i = 0; i < TYPES_N; i++)
                    if (eq_ci(w, TYPES[i].word)) { q->kinds |= TYPES[i].bit; break; }
            }
            if (*p == 0) break;
            s = p + 1;
        }
    }
}

// Un jeton est-il un mot-cle connu ? Renvoie 1 s'il a ete consomme comme tel.
// Un "cle:valeur" INCONNU redevient un terme de nom : on ne fait pas disparaitre en silence
// ce que l'utilisateur a tape, et un nom peut tres bien contenir un deux-points.
static int take_keyword(Query *q, const char *tok, int len) {
    const char *colon = NULL;
    for (int i = 0; i < len; i++) if (tok[i] == ':') { colon = tok + i; break; }
    if (!colon) return 0;
    int klen = (int)(colon - tok);
    if (klen <= 0 || klen > 8) return 0;
    char key[16];
    memcpy(key, tok, (size_t)klen); key[klen] = 0;

    char val[128];
    int vlen = len - klen - 1;
    if (vlen <= 0 || vlen >= (int)sizeof(val)) return 0;   // "type:" seul : rien a filtrer
    memcpy(val, colon + 1, (size_t)vlen); val[vlen] = 0;

    unsigned before_k = q->kinds; int before_e = q->ext_n;
    if      (eq_ci(key, "type")) parse_type_value(q, val);
    else if (eq_ci(key, "ext"))  parse_ext_value(q, val);
    else return 0;
    // Mot-cle connu mais valeur inconnue ("type:banane") : rien n'a change. On le laisse
    // redevenir un terme de nom plutot que de retirer silencieusement un mot de la requete.
    if (q->kinds == before_k && q->ext_n == before_e) return 0;
    q->keywords++;
    return 1;
}

static unsigned long long (*s_tag_name_bit)(const char *);
static unsigned long long (*s_tag_path_mask)(const char *);
static unsigned (*s_tag_gen)(void);

void query_set_tags(unsigned long long (*name_bit)(const char *name),
                    unsigned long long (*path_mask)(const char *path),
                    unsigned (*generation)(void)) {
    s_tag_name_bit = name_bit; s_tag_path_mask = path_mask; s_tag_gen = generation;
}
unsigned query_tags_gen(void) { return s_tag_gen ? s_tag_gen() : 0; }

int query_has_tags(const Query *q) { return q->tag_inc_n > 0 || q->tag_exc_n > 0; }

int query_tags_ok(const Query *q, const char *path) {
    if (!query_has_tags(q)) return 1;
    if (q->tag_never || !s_tag_path_mask) return 0;
    unsigned long long m = s_tag_path_mask(path);
    return (m & q->tag_inc_mask) == q->tag_inc_mask && !(m & q->tag_exc_mask);
}

// "tag:Nom", "tag:\"Nom avec espaces\"" -- et sa forme niee. `s` pointe apres le '-' eventuel.
static int take_tag(Query *q, const char *s, int len, int neg) {
    if (len < 5 || (s[0] | 32) != 't' || (s[1] | 32) != 'a' || (s[2] | 32) != 'g' || s[3] != ':') return 0;
    const char *v = s + 4; int vl = len - 4;
    if (vl >= 2 && v[0] == '"' && v[vl - 1] == '"') { v++; vl -= 2; }
    if (vl <= 0 || vl >= Q_TAGLEN) return 0;
    char name[Q_TAGLEN];
    memcpy(name, v, (size_t)vl); name[vl] = 0;
    unsigned long long bit = s_tag_name_bit ? s_tag_name_bit(name) : 0;
    if (neg) {
        if (q->tag_exc_n >= Q_TAGS) return 1;
        memcpy(q->tag_exc[q->tag_exc_n++], name, (size_t)vl + 1);
        q->tag_exc_mask |= bit;   // exclure une etiquette inconnue n'ecarte rien
    } else {
        if (q->tag_inc_n >= Q_TAGS) return 1;
        memcpy(q->tag_inc[q->tag_inc_n++], name, (size_t)vl + 1);
        if (bit) q->tag_inc_mask |= bit; else q->tag_never = 1;
    }
    q->keywords++;
    return 1;
}

// Debut et fin du jeton qui commence en `p` : jusqu'au blanc suivant, sauf un nom d'etiquette
// entre guillemets, qui va jusqu'au guillemet fermant.
static const char *token_end(const char *p) {
    const char *t = (*p == '-') ? p + 1 : p;
    if ((t[0] | 32) == 't' && (t[1] | 32) == 'a' && (t[2] | 32) == 'g' && t[3] == ':' && t[4] == '"') {
        p = t + 5;
        while (*p && *p != '"') p++;
        if (*p == '"') p++;
    }
    while (*p && *p != ' ' && *p != '\t') p++;
    return p;
}

static int is_tag_token(const char *s, int len) {
    if (len > 0 && s[0] == '-') { s++; len--; }
    return len >= 4 && (s[0] | 32) == 't' && (s[1] | 32) == 'a' && (s[2] | 32) == 'g' && s[3] == ':';
}

void query_strip_tags(const char *text, char *out, int cap) {
    int n = 0;
    if (cap <= 0) return;
    out[0] = 0;
    if (!text) return;
    for (const char *p = text; *p; ) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        const char *s = p;
        p = token_end(p);
        int len = (int)(p - s);
        if (is_tag_token(s, len)) continue;
        if (n > 0 && n < cap - 1) out[n++] = ' ';
        for (int i = 0; i < len && n < cap - 1; i++) out[n++] = s[i];
        out[n] = 0;
    }
}

int query_has_name_criteria(const Query *q) {
    return q->inc_n > 0 || q->exc_n > 0 || q->kinds != 0 || q->ext_n > 0;
}

void query_parse(Query *q, const char *text) {
    memset(q, 0, sizeof(*q));
    if (!text) return;
    for (const char *p = text; *p; ) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        const char *s = p;
        p = token_end(p);   // un nom d'etiquette entre guillemets peut contenir des espaces
        int len = (int)(p - s);
        if (len <= 0) continue;

        int neg = 0;
        if (s[0] == '-' && len > 1) { neg = 1; s++; len--; }   // "-brouillon" : a exclure
        if (take_tag(q, s, len, neg)) continue;

        if (!neg && take_keyword(q, s, len)) continue;

        char term[300];
        int n = len < (int)sizeof(term) - 1 ? len : (int)sizeof(term) - 1;
        memcpy(term, s, (size_t)n); term[n] = 0;
        // Forme brute minuscule, gardee a cote de l'aiguille repliee (cf. query.h).
        char rawlow[Q_RAWLEN];
        { int i = 0; for (; term[i] && i < Q_RAWLEN - 1; i++) rawlow[i] = lower_ascii(term[i]);
          rawlow[i] = 0; }
        if (neg) {
            if (q->exc_n < Q_TERMS) { memcpy(q->exc_raw[q->exc_n], rawlow, strlen(rawlow) + 1);
                                      smatch_prepare(&q->exc[q->exc_n++], term); }
        } else {
            if (q->inc_n < Q_TERMS) { memcpy(q->inc_raw[q->inc_n], rawlow, strlen(rawlow) + 1);
                                      smatch_prepare(&q->inc[q->inc_n++], term); }
        }
    }
}

int query_empty(const Query *q) {
    return q->inc_n == 0 && q->exc_n == 0 && q->kinds == 0 && q->ext_n == 0 && !query_has_tags(q);
}

// Partie NON textuelle du test : nature, categorie, extension. Commune aux deux entrees.
static int match_shape(const Query *q, const char *raw, int is_dir);

int query_shape_ok(const Query *q, const char *raw, int is_dir) { return match_shape(q, raw, is_dir); }

static int match_shape(const Query *q, const char *raw, int is_dir) {
    if (q->kinds) {
        unsigned bits = is_dir ? QK_DIR : QK_FILE;
        if (!is_dir) {
            char e[Q_EXTLEN]; ext_of(raw, e, Q_EXTLEN);
            bits |= cat_bits(e);
        }
        // Un dossier ne peut satisfaire qu'une contrainte de dossier : demander "type:image"
        // exclut les dossiers, meme ceux qui s'appellent "photo.png".
        if (!(bits & q->kinds)) return 0;
    }
    if (q->ext_n) {
        if (is_dir) return 0;                      // une extension ne qualifie qu'un fichier
        char e[Q_EXTLEN]; ext_of(raw, e, Q_EXTLEN);
        int ok = 0;
        for (int i = 0; i < q->ext_n && !ok; i++) if (strcmp(q->ext[i], e) == 0) ok = 1;
        if (!ok) return 0;
    }
    return 1;
}

int query_match(const Query *q, const char *name, int is_dir) {
    if (!match_shape(q, name, is_dir)) return 0;
    for (int i = 0; i < q->inc_n; i++) if (!smatch_test(&q->inc[i], name)) return 0;
    for (int i = 0; i < q->exc_n; i++) if ( smatch_test(&q->exc[i], name)) return 0;
    return 1;
}

// --- Chirurgie de jetons (cf. query.h) --------------------------------------------------------

// Compose "cle:valeur" dans `out`.
static int token_build(char *out, int cap, const char *key, const char *value) {
    int n = 0;
    for (const char *p = key;   *p && n < cap - 2; p++) out[n++] = *p;
    if (n < cap - 1) out[n++] = ':';
    for (const char *p = value; *p && n < cap - 1; p++) out[n++] = *p;
    out[n] = 0;
    return n;
}

// Bornes du jeton dans `text`, ou -1. Comparaison de JETON ENTIER : "type:image" ne doit pas
// se reconnaitre dans "type:images", ni dans le nom "montype:image".
static int token_find(const char *text, const char *tok, int tlen, int *end) {
    for (int i = 0; text[i]; ) {
        while (text[i] == ' ' || text[i] == '\t') i++;
        if (!text[i]) break;
        int s = i;
        while (text[i] && text[i] != ' ' && text[i] != '\t') i++;
        if (i - s == tlen && strncmp(text + s, tok, (size_t)tlen) == 0) { *end = i; return s; }
    }
    return -1;
}

int query_token_has(const char *text, const char *key, const char *value) {
    if (!text) return 0;
    char tok[64]; int tlen = token_build(tok, (int)sizeof(tok), key, value);
    int e;
    return token_find(text, tok, tlen, &e) >= 0;
}

int query_token_toggle(char *text, int cap, const char *key, const char *value) {
    if (!text || cap <= 1) return 0;
    char tok[64]; int tlen = token_build(tok, (int)sizeof(tok), key, value);
    int end, s = token_find(text, tok, tlen, &end);

    if (s >= 0) {   // present -> on le RETIRE, avec l'espace qui le collait au voisin
        int from = s, to = end;
        if (text[to] == ' ' || text[to] == '\t') to++;                 // l'espace d'apres
        else while (from > 0 && (text[from - 1] == ' ' || text[from - 1] == '\t')) from--;
        memmove(text + from, text + to, strlen(text + to) + 1);
        // Le retrait peut laisser un espace en fin : la requete ne doit pas garder de trace.
        int n = (int)strlen(text);
        while (n > 0 && (text[n - 1] == ' ' || text[n - 1] == '\t')) text[--n] = 0;
        return 1;
    }

    int n = (int)strlen(text);
    while (n > 0 && (text[n - 1] == ' ' || text[n - 1] == '\t')) n--;   // pas d'espace double
    int need = (n > 0 ? 1 : 0) + tlen;
    if (n + need >= cap) return 0;                                      // ne tient pas : on ne tronque pas
    if (n > 0) text[n++] = ' ';
    memcpy(text + n, tok, (size_t)tlen + 1);
    return 1;
}

unsigned query_name_cats(const char *name) {
    char e[Q_EXTLEN]; ext_of(name, e, Q_EXTLEN);
    return cat_bits(e);
}

unsigned query_entry_cats(const char *name, int is_dir) {
    if (is_dir) return QK_DIR;
    unsigned c = query_name_cats(name);
    return c ? c : QK_FILE;
}

const char *query_cat_exts(const char *value) {
    if (!value) return NULL;
    unsigned bit = 0;
    for (int i = 0; i < TYPES_N; i++) if (eq_ci(value, TYPES[i].word)) { bit = TYPES[i].bit; break; }
    if (!bit) return NULL;
    for (int i = 0; i < CATS_N; i++) if (CATS[i].bit == bit) return CATS[i].exts;
    return NULL;   // "file" / "folder" : une nature, pas une liste d'extensions
}

// Le jeton commence-t-il par "cle:" ? (comparaison de cle ENTIERE : "type:" ne se reconnait
// pas dans "montype:image".)
static int tok_has_key(const char *tok, int len, const char *key, int klen) {
    return len > klen && tok[klen] == ':' && strncmp(tok, key, (size_t)klen) == 0;
}

int query_key_count(const char *text, const char *key) {
    if (!text || !key) return 0;
    int klen = (int)strlen(key), n = 0;
    for (int i = 0; text[i]; ) {
        while (text[i] == ' ' || text[i] == '\t') i++;
        if (!text[i]) break;
        int s = i;
        while (text[i] && text[i] != ' ' && text[i] != '\t') i++;
        if (tok_has_key(text + s, i - s, key, klen)) n++;
    }
    return n;
}

int query_key_clear(char *text, int cap, const char *key) {
    (void)cap;
    if (!text || !key) return 0;
    int klen = (int)strlen(key), changed = 0;
    for (int i = 0; text[i]; ) {
        while (text[i] == ' ' || text[i] == '\t') i++;
        if (!text[i]) break;
        int s = i;
        while (text[i] && text[i] != ' ' && text[i] != '\t') i++;
        if (!tok_has_key(text + s, i - s, key, klen)) continue;
        int from = s, to = i;
        if (text[to] == ' ' || text[to] == '\t') to++;
        else while (from > 0 && (text[from - 1] == ' ' || text[from - 1] == '\t')) from--;
        memmove(text + from, text + to, strlen(text + to) + 1);
        i = from;                       // le texte a glisse : on reprend a la meme place
        changed = 1;
    }
    int n = (int)strlen(text);
    while (n > 0 && (text[n - 1] == ' ' || text[n - 1] == '\t')) text[--n] = 0;
    return changed;
}

int query_match_folded(const Query *q, const char *raw, const char *folded, int is_dir) {
    if (!match_shape(q, raw, is_dir)) return 0;
    for (int i = 0; i < q->inc_n; i++) if (!smatch_test_folded(&q->inc[i], folded)) return 0;
    for (int i = 0; i < q->exc_n; i++) if ( smatch_test_folded(&q->exc[i], folded)) return 0;
    return 1;
}
