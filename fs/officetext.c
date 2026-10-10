// fs/officetext.c -- le texte d'un document Office. Voir officetext.h.

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "officetext.h"
#include "zipfmt.h"

static int ends_with_ci(const char *s, const char *suffix) {
    size_t n = strlen(s), m = strlen(suffix);
    return n >= m && _stricmp(s + n - m, suffix) == 0;
}

int officetext_is_name(const char *name) {
    return name && (ends_with_ci(name, ".docx") || ends_with_ci(name, ".xlsx") || ends_with_ci(name, ".pptx"));
}

typedef struct Out { char *s; size_t n, cap; } Out;

static void out_bytes(Out *o, const char *s, size_t n) {
    if (o->n + n + 1 > o->cap) {
        size_t nc = o->cap ? o->cap : 4096;
        while (nc < o->n + n + 1) nc *= 2;
        char *ns = (char *)realloc(o->s, nc);
        if (!ns) return;
        o->s = ns; o->cap = nc;
    }
    memcpy(o->s + o->n, s, n); o->n += n;
}
static void out_cp(Out *o, unsigned cp) {
    char b[4]; int k = 0;
    if (cp < 0x80) b[k++] = (char)cp;
    else if (cp < 0x800) { b[k++] = (char)(0xC0 | (cp >> 6)); b[k++] = (char)(0x80 | (cp & 0x3F)); }
    else if (cp < 0x10000) { b[k++] = (char)(0xE0 | (cp >> 12)); b[k++] = (char)(0x80 | ((cp >> 6) & 0x3F)); b[k++] = (char)(0x80 | (cp & 0x3F)); }
    else { b[k++] = (char)(0xF0 | (cp >> 18)); b[k++] = (char)(0x80 | ((cp >> 12) & 0x3F)); b[k++] = (char)(0x80 | ((cp >> 6) & 0x3F)); b[k++] = (char)(0x80 | (cp & 0x3F)); }
    out_bytes(o, b, (size_t)k);
}
static void out_newline(Out *o) {
    while (o->n > 0 && o->s[o->n - 1] == ' ') o->n--;
    if (o->n > 0 && o->s[o->n - 1] != '\n') out_bytes(o, "\n", 1);
}

static int tag_is(const char *t, size_t n, const char *name) { return strlen(name) == n && memcmp(t, name, n) == 0; }

// Longueur d'une sequence UTF-8 VALIDE en tete de `p` (au plus `avail` octets), 0 si elle ne
// l'est pas : suite manquante, forme trop longue, surrogate, au-dela de U+10FFFF. Un document
// abime ne doit pas faire sortir des octets qui ne sont pas de l'UTF-8 -- tout ce qui suit
// (recherche, extraits, apercu) le suppose.
static size_t utf8_valid_len(const unsigned char *p, size_t avail) {
    if (avail == 0) return 0;
    unsigned char c = p[0];
    if (c < 0x80) return 1;
    size_t n; unsigned char lo = 0x80, hi = 0xBF;
    if (c >= 0xC2 && c <= 0xDF) n = 2;
    else if (c == 0xE0) { n = 3; lo = 0xA0; }
    else if (c >= 0xE1 && c <= 0xEC) n = 3;
    else if (c == 0xED) { n = 3; hi = 0x9F; }
    else if (c >= 0xEE && c <= 0xEF) n = 3;
    else if (c == 0xF0) { n = 4; lo = 0x90; }
    else if (c >= 0xF1 && c <= 0xF3) n = 4;
    else if (c == 0xF4) { n = 4; hi = 0x8F; }
    else return 0;
    if (avail < n) return 0;
    if (p[1] < lo || p[1] > hi) return 0;
    for (size_t i = 2; i < n; i++) if (p[i] < 0x80 || p[i] > 0xBF) return 0;
    return n;
}

char *officetext_strip(const char *xml, size_t n, size_t *out_len) {
    Out o = { 0 };
    *out_len = 0;
    for (size_t i = 0; i < n; ) {
        char c = xml[i];
        if (c == '<') {
            size_t j = i + 1;
            int closing = 0, selfclose = 0;
            if (j < n && xml[j] == '/') { closing = 1; j++; }
            size_t t0 = j;
            while (j < n && xml[j] != '>' && xml[j] != ' ' && xml[j] != '/' && xml[j] != '\t' && xml[j] != '\n' && xml[j] != '\r') j++;
            size_t tl = j - t0;
            // jusqu'a la fin de la balise (les attributs entre guillemets peuvent contenir '>')
            char q = 0;
            while (j < n) {
                if (q) { if (xml[j] == q) q = 0; }
                else if (xml[j] == '"' || xml[j] == '\'') q = xml[j];
                else if (xml[j] == '>') break;
                j++;
            }
            if (j > i + 1 && xml[j - 1] == '/') selfclose = 1;
            const char *t = xml + t0;
            if (closing && (tag_is(t, tl, "w:p") || tag_is(t, tl, "a:p") || tag_is(t, tl, "si") || tag_is(t, tl, "text:p")))
                out_newline(&o);
            else if (!closing && (tag_is(t, tl, "w:tab") || tag_is(t, tl, "text:tab"))) out_bytes(&o, " ", 1);
            else if (!closing && (tag_is(t, tl, "w:br") || tag_is(t, tl, "a:br") || tag_is(t, tl, "text:line-break"))) out_newline(&o);
            else if (tag_is(t, tl, "!--")) {   // commentaire : jusqu'a "-->"
                while (j + 2 < n && !(xml[j] == '-' && xml[j + 1] == '-' && xml[j + 2] == '>')) j++;
                j += 2;
            }
            (void)selfclose;
            i = (j < n) ? j + 1 : n;
            continue;
        }
        if (c == '&') {
            size_t j = i + 1; while (j < n && j - i < 12 && xml[j] != ';') j++;
            if (j < n && xml[j] == ';') {
                const char *e = xml + i + 1; size_t el = j - i - 1;
                if (tag_is(e, el, "amp")) out_bytes(&o, "&", 1);
                else if (tag_is(e, el, "lt")) out_bytes(&o, "<", 1);
                else if (tag_is(e, el, "gt")) out_bytes(&o, ">", 1);
                else if (tag_is(e, el, "quot")) out_bytes(&o, "\"", 1);
                else if (tag_is(e, el, "apos")) out_bytes(&o, "'", 1);
                else if (el > 1 && e[0] == '#') {
                    unsigned cp = (e[1] == 'x' || e[1] == 'X') ? (unsigned)strtoul(e + 2, NULL, 16) : (unsigned)strtoul(e + 1, NULL, 10);
                    if (cp >= 0x20 && cp < 0x110000 && !(cp >= 0xD800 && cp <= 0xDFFF)) out_cp(&o, cp);
                }
                i = j + 1;
                continue;
            }
        }
        if ((unsigned char)c >= 0x80) {   // une sequence entiere, ou rien
            size_t sl = utf8_valid_len((const unsigned char *)xml + i, n - i);
            if (sl == 0) { i++; continue; }
            out_bytes(&o, xml + i, sl);
            i += sl;
            continue;
        }
        if (c == '\n' || c == '\r' || c == '\t') c = ' ';
        if ((unsigned char)c < 0x20) { i++; continue; }   // caracteres de controle : rien
        if (c == ' ' && (o.n == 0 || o.s[o.n - 1] == ' ' || o.s[o.n - 1] == '\n')) { i++; continue; }
        out_bytes(&o, &c, 1);
        i++;
    }
    out_newline(&o);
    while (o.n > 0 && (o.s[o.n - 1] == '\n' || o.s[o.n - 1] == ' ')) o.n--;
    if (o.n == 0) { free(o.s); return NULL; }
    o.s[o.n] = 0;
    *out_len = o.n;
    return o.s;
}

// Numero d'une diapositive "ppt/slides/slideN.xml", ou -1.
static int slide_number(const char *name) {
    const char *pre = "ppt/slides/slide";
    size_t pl = strlen(pre);
    if (strncmp(name, pre, pl) != 0) return -1;
    const char *p = name + pl;
    if (*p < '0' || *p > '9') return -1;
    int v = atoi(p);
    while (*p >= '0' && *p <= '9') p++;
    return strcmp(p, ".xml") == 0 ? v : -1;
}

// Bornes, les memes que pour le texte des PDF. Un document de quelques Mo peut ANNONCER une
// entree de deux Go une fois decompressee (archive piegee, ou simplement abimee) : on la
// decompresserait en memoire, et la recherche en traite plusieurs a la fois, sur plusieurs
// fils. Un vrai document.xml depasse rarement quelques dizaines de Mo.
#define ENTRY_MAX (64u << 20)    // taille decompressee d'une entree, au plus
#define OUT_MAX   (16u << 20)    // texte cumule (toutes les diapositives d'un pptx), au plus

static void append_entry(ZipArchive *za, int i, Out *o) {
    if (za->entries[i].usize > ENTRY_MAX || o->n >= OUT_MAX) return;
    void *data = NULL;
    if (!zip_extract(za, i, &data) || !data) return;
    size_t tn = 0;
    char *t = officetext_strip((const char *)data, (size_t)za->entries[i].usize, &tn);
    free(data);
    if (!t) return;
    if (o->n > 0) out_bytes(o, "\n\n", 2);
    out_bytes(o, t, tn);
    free(t);
}

char *officetext_extract(const char *abs_path, size_t *out_len) {
    *out_len = 0;
    if (!officetext_is_name(abs_path)) return NULL;
    ZipArchive za;
    if (!zip_open(abs_path, &za)) return NULL;
    Out o = { 0 };
    if (ends_with_ci(abs_path, ".pptx")) {
        // Les diapositives dans l'ordre de leur numero, pas dans celui de l'archive.
        int best_prev = 0;
        for (;;) {
            int best = -1, bi = -1;
            for (int i = 0; i < za.count; i++) {
                int sn = slide_number(za.entries[i].name);
                if (sn > best_prev && (best < 0 || sn < best)) { best = sn; bi = i; }
            }
            if (bi < 0) break;
            append_entry(&za, bi, &o);
            best_prev = best;
        }
    } else {
        const char *want = ends_with_ci(abs_path, ".xlsx") ? "xl/sharedStrings.xml" : "word/document.xml";
        for (int i = 0; i < za.count; i++)
            if (strcmp(za.entries[i].name, want) == 0) { append_entry(&za, i, &o); break; }
    }
    zip_close(&za);
    if (o.n == 0) { free(o.s); return NULL; }
    o.s[o.n] = 0;
    *out_len = o.n;
    return o.s;
}
