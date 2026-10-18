// app/renamebatch.c -- renommage de plusieurs elements, partie pure. Voir renamebatch.h.

#include <string.h>
#include <stdio.h>
#include "renamebatch.h"
#include "utf8.h"      // utf8_prev / next / delete_before / delete_at / delete_range

#ifndef _WIN32
#include <strings.h>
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

// --- Edition multi-curseurs ------------------------------------------------------------------

static int lo_of(const RbLine *l) { return l->sel < l->caret ? l->sel : l->caret; }
static int hi_of(const RbLine *l) { return l->sel < l->caret ? l->caret : l->sel; }

static void del_sel(RbLine *l) {
    int lo = lo_of(l), hi = hi_of(l);
    if (hi > lo) utf8_delete_range(l->name, lo, hi);
    l->caret = l->sel = lo;
}

// Separateurs usuels des noms de fichiers : un "mot" s'y arrete (Ctrl+fleches).
static int is_sep(char c) {
    return c == ' ' || c == '.' || c == '-' || c == '_' || c == '(' || c == ')' || c == '[' || c == ']';
}
static int word_prev(const char *s, int i) {
    while (i > 0 && is_sep(s[i - 1])) i--;
    while (i > 0 && !is_sep(s[i - 1])) i--;
    return i;
}
static int word_next(const char *s, int i) {
    int len = (int)strlen(s);
    while (i < len && !is_sep(s[i])) i++;
    while (i < len && is_sep(s[i])) i++;
    return i;
}

// Avance (d > 0) ou recule (d < 0) de |d| caracteres, borne au texte.
static int step_chars(const char *s, int pos, int d) {
    int len = (int)strlen(s);
    if (pos > len) pos = len;
    for (; d > 0 && pos < len; d--) pos = utf8_next(s, pos);
    for (; d < 0 && pos > 0;   d++) pos = utf8_prev(s, pos);
    return pos;
}

void rb_lines_open(RbLine *v, int n) {
    for (int i = 0; i < n; i++) {
        char stem[RB_EDIT_CAP], ext[RB_EDIT_CAP];
        rb_split_ext(v[i].name, v[i].is_dir, stem, (int)sizeof(stem), ext, (int)sizeof(ext));
        v[i].caret = v[i].sel = (int)strlen(stem);
    }
}

void rb_lines_insert(RbLine *v, int n, const char *s) {
    int sl = s ? (int)strlen(s) : 0;
    if (sl <= 0) return;
    for (int i = 0; i < n; i++) {
        RbLine *l = &v[i];
        del_sel(l);
        int len = (int)strlen(l->name);
        int add = sl;
        if (len + add > RB_EDIT_CAP - 1) add = RB_EDIT_CAP - 1 - len;
        // Coupe a la capacite : jamais au milieu d'un caractere (s[add] serait une suite d'octet).
        while (add > 0 && ((unsigned char)s[add] & 0xC0) == 0x80) add--;
        if (add <= 0) continue;
        memmove(l->name + l->caret + add, l->name + l->caret, (size_t)(len - l->caret + 1));
        memcpy(l->name + l->caret, s, (size_t)add);
        l->caret += add;
        l->sel = l->caret;
    }
}

void rb_lines_backspace(RbLine *v, int n) {
    for (int i = 0; i < n; i++) {
        RbLine *l = &v[i];
        if (l->sel != l->caret)  del_sel(l);
        else if (l->caret > 0) { l->caret = utf8_delete_before(l->name, l->caret); l->sel = l->caret; }
    }
}

void rb_lines_delete(RbLine *v, int n) {
    for (int i = 0; i < n; i++) {
        RbLine *l = &v[i];
        if (l->sel != l->caret) del_sel(l);
        else if (l->caret < (int)strlen(l->name)) utf8_delete_at(l->name, l->caret);
    }
}

void rb_lines_move(RbLine *v, int n, int how, int word, int extend) {
    for (int i = 0; i < n; i++) {
        RbLine *l = &v[i];
        int len = (int)strlen(l->name);
        int has = l->sel != l->caret;
        switch (how) {
            case RB_LEFT:
                if (word)                 l->caret = word_prev(l->name, l->caret);
                else if (!extend && has)  l->caret = lo_of(l);       // repli sur le bord gauche
                else                      l->caret = step_chars(l->name, l->caret, -1);
                break;
            case RB_RIGHT:
                if (word)                 l->caret = word_next(l->name, l->caret);
                else if (!extend && has)  l->caret = hi_of(l);
                else                      l->caret = step_chars(l->name, l->caret, +1);
                break;
            case RB_HOME: l->caret = 0;   break;
            case RB_END:  l->caret = len; break;
            default: break;
        }
        if (!extend) l->sel = l->caret;
    }
}

void rb_lines_select_all(RbLine *v, int n) {
    for (int i = 0; i < n; i++) { v[i].sel = 0; v[i].caret = (int)strlen(v[i].name); }
}

int rb_char_delta(const char *s, int from, int to) {
    int d = 0;
    if (from <= to) { for (int p = from; p < to; p = utf8_next(s, p)) d++; }
    else            { for (int p = from; p > to; p = utf8_prev(s, p)) d--; }
    return d;
}

void rb_lines_follow(RbLine *v, int n, int from, int dcaret, int dsel) {
    for (int i = 0; i < n; i++) {
        if (i == from) continue;
        v[i].caret = step_chars(v[i].name, v[i].caret, dcaret);
        v[i].sel   = step_chars(v[i].name, v[i].sel,   dsel);
    }
}

void rb_clean_text(const char *s, char *out, int cap) {
    if (!out || cap <= 0) return;
    int w = 0;
    for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p; p++) {
        if (*p == '\r' || *p == '\n') break;
        if (bad_char(*p)) continue;
        if (w >= cap - 1) break;
        out[w++] = (char)*p;
    }
    while (w > 0 && ((unsigned char)out[w - 1] & 0x80)) {   // pas de caractere coupe en fin
        int st = w - 1;
        while (st > 0 && ((unsigned char)out[st] & 0xC0) == 0x80) st--;
        unsigned char b = (unsigned char)out[st];
        int need = (b >= 0xF0) ? 4 : (b >= 0xE0) ? 3 : (b >= 0xC0) ? 2 : 1;
        if (w - st >= need) break;
        w = st;
    }
    out[w] = 0;
}

int rb_lines_check(const RbLine *v, const char *const *orig, const char *const *dirs, int n,
                   unsigned char *bad) {
    for (int i = 0; i < n; i++) {
        bad[i] = RB_OK;
        if (!orig || strcmp(v[i].name, orig[i]) != 0) bad[i] = (unsigned char)rb_validate(v[i].name);
    }
    // Doublons : deux a deux. Le prefiltre sur la longueur et la premiere lettre ecarte presque
    // tout sans appeler _stricmp ; le lot reste un lot de fichiers selectionnes a la main.
    for (int i = 0; i < n; i++) {
        size_t li = strlen(v[i].name);
        char ci = v[i].name[0]; if (ci >= 'A' && ci <= 'Z') ci = (char)(ci + 32);
        for (int j = i + 1; j < n; j++) {
            char cj = v[j].name[0]; if (cj >= 'A' && cj <= 'Z') cj = (char)(cj + 32);
            if (ci != cj || strlen(v[j].name) != li) continue;
            if (_stricmp(v[i].name, v[j].name) != 0) continue;
            if (dirs && _stricmp(dirs[i], dirs[j]) != 0) continue;
            if (!bad[i]) bad[i] = RB_DUP;
            if (!bad[j]) bad[j] = RB_DUP;
        }
    }
    int nb = 0;
    for (int i = 0; i < n; i++) if (bad[i]) nb++;
    return nb;
}
