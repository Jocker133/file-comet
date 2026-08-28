// app/renamebatch.c -- renommage par lot, partie pure. Voir renamebatch.h pour le contrat.

#include <string.h>
#include <stdio.h>
#include "renamebatch.h"

#ifndef _WIN32
#define _stricmp strcasecmp
#endif

void rb_split_ext(const char *name, int is_dir, char *stem, int scap, char *ext, int ecap) {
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

void rb_numbered(const char *base, const char *ext, int index, char *out, int cap) {
    if (!out || cap <= 0) return;
    // Le premier porte (1), pas rien : un lot ou un seul element ferait exception se relit mal,
    // et on ne sait plus lequel etait "le premier" une fois le dossier retrie.
    if (ext && ext[0]) snprintf(out, (size_t)cap, "%s (%d).%s", base ? base : "", index + 1, ext);
    else               snprintf(out, (size_t)cap, "%s (%d)",    base ? base : "", index + 1);
}

void rb_common_base(const char *typed, const char *orig_name, char *out, int cap) {
    if (!out || cap <= 0) return;
    snprintf(out, (size_t)cap, "%s", typed ? typed : "");
    if (!orig_name || !orig_name[0]) return;
    char s0[RB_NAME_MAX], e0[RB_NAME_MAX];
    rb_split_ext(orig_name, 0, s0, (int)sizeof(s0), e0, (int)sizeof(e0));
    size_t bl = strlen(out), el = strlen(e0);
    if (el && bl > el + 1 && out[bl - el - 1] == '.' && _stricmp(out + bl - el, e0) == 0)
        out[bl - el - 1] = 0;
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
    rb_split_ext(name, 0, stem, (int)sizeof(stem), ext, (int)sizeof(ext));
    if (reserved(stem)) return RB_RESERVED;
    return RB_OK;
}
