// fs/mailtext.c -- un mail enregistre, lisible. Voir mailtext.h.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>      // IStorage, StgOpenStorageOnILockBytes (.msg)
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <wchar.h>
#include "mailtext.h"
#include "files.h"        // files_format_time, files_format_size

#pragma comment(lib, "ole32.lib")

#define MAIL_MAX_FILE  (64u << 20)   // au-dela, on lit la tete : le corps precede les pieces jointes
#define MAIL_MAX_DEPTH 8             // imbrication MIME : un message hostile ne fait pas exploser la pile
#define MAIL_MAX_ATT   500

// ================================= Tampon de sortie =================================

typedef struct Out { char *s; size_t n, cap; int bad; } Out;

static void out_bytes(Out *o, const char *s, size_t n) {
    if (o->bad) return;
    if (o->n + n + 1 > o->cap) {
        size_t nc = o->cap ? o->cap : 256;
        while (nc < o->n + n + 1) nc *= 2;
        char *ns = (char *)realloc(o->s, nc);
        if (!ns) { o->bad = 1; return; }
        o->s = ns; o->cap = nc;
    }
    memcpy(o->s + o->n, s, n);
    o->n += n;
}
static void out_str(Out *o, const char *s) { out_bytes(o, s, strlen(s)); }
static void out_cp(Out *o, unsigned cp) {
    char b[4]; size_t k = 0;
    if (cp == 0 || (cp >= 0xD800 && cp <= 0xDFFF) || cp > 0x10FFFF) cp = 0xFFFD;
    if (cp < 0x80) b[k++] = (char)cp;
    else if (cp < 0x800) { b[k++] = (char)(0xC0 | (cp >> 6)); b[k++] = (char)(0x80 | (cp & 0x3F)); }
    else if (cp < 0x10000) { b[k++] = (char)(0xE0 | (cp >> 12)); b[k++] = (char)(0x80 | ((cp >> 6) & 0x3F)); b[k++] = (char)(0x80 | (cp & 0x3F)); }
    else { b[k++] = (char)(0xF0 | (cp >> 18)); b[k++] = (char)(0x80 | ((cp >> 12) & 0x3F)); b[k++] = (char)(0x80 | ((cp >> 6) & 0x3F)); b[k++] = (char)(0x80 | (cp & 0x3F)); }
    out_bytes(o, b, k);
}
// Rend la chaine (terminee par 0) et la longueur ; NULL si une allocation a echoue.
static char *out_finish(Out *o, size_t *len) {
    if (!o->bad && !o->s) out_bytes(o, "", 0);
    if (o->bad) { free(o->s); if (len) *len = 0; return NULL; }
    o->s[o->n] = 0;
    if (len) *len = o->n;
    return o->s;
}

static int is_ws(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }
static char lower(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }
static int ci_eq(const char *a, size_t an, const char *b) {   // a[0..an) == b, casse ASCII ignoree
    size_t i = 0;
    for (; i < an && b[i]; i++) if (lower(a[i]) != lower(b[i])) return 0;
    return i == an && b[i] == 0;
}
static int ci_starts(const char *s, const char *pre) {
    for (; *pre; s++, pre++) if (!*s || lower(*s) != lower(*pre)) return 0;
    return 1;
}
static int hexv(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// ============================ Jeux de caracteres -> UTF-8 ============================

// Le nom d'un jeu de caracteres (tel qu'ecrit dans le mail) -> page de code Windows ; 0 = inconnu.
static unsigned charset_cp(const char *cs, size_t n) {
    char b[40]; size_t k = 0;
    for (size_t i = 0; i < n && k + 1 < sizeof(b); i++) {
        char c = cs[i];
        if (c == '"' || is_ws(c)) continue;
        if (c == '*') break;                  // RFC 2231 : "utf-8*fr" -- la langue ne nous sert pas
        b[k++] = lower(c);
    }
    b[k] = 0;
    if (!k) return 0;
    static const struct { const char *name; unsigned cp; } t[] = {
        { "utf-8", 65001 }, { "utf8", 65001 }, { "us-ascii", 1252 }, { "ascii", 1252 },
        // ISO-8859-1 annonce est presque toujours du Windows-1252 en vrai (guillemets, euro) : le
        // second contient le premier, on lit donc tout en 1252.
        { "iso-8859-1", 1252 }, { "latin1", 1252 }, { "latin-1", 1252 }, { "iso8859-1", 1252 },
        { "iso-8859-2", 28592 }, { "iso-8859-3", 28593 }, { "iso-8859-4", 28594 },
        { "iso-8859-5", 28595 }, { "iso-8859-6", 28596 }, { "iso-8859-7", 28597 },
        { "iso-8859-8", 28598 }, { "iso-8859-9", 1254 }, { "iso-8859-13", 28603 },
        { "iso-8859-15", 28605 }, { "koi8-r", 20866 }, { "koi8-u", 21866 },
        { "shift_jis", 932 }, { "shift-jis", 932 }, { "sjis", 932 }, { "x-sjis", 932 },
        { "euc-jp", 20932 }, { "iso-2022-jp", 50220 }, { "gb2312", 936 }, { "gbk", 936 },
        { "gb18030", 54936 }, { "big5", 950 }, { "euc-kr", 949 }, { "ks_c_5601-1987", 949 },
        { "iso-2022-kr", 50225 }, { "tis-620", 874 }, { "utf-16", 1200 }, { "utf-16le", 1200 },
        { "utf-16be", 1201 }, { "utf-7", 65000 },
    };
    for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++) if (strcmp(b, t[i].name) == 0) return t[i].cp;
    // windows-1252, cp1251, x-cp1250...
    const char *d = b;
    if (strncmp(d, "x-", 2) == 0) d += 2;
    if (strncmp(d, "windows-", 8) == 0) d += 8; else if (strncmp(d, "cp", 2) == 0) d += 2; else return 0;
    unsigned v = 0;
    for (; *d >= '0' && *d <= '9' && v < 100000; d++) v = v * 10 + (unsigned)(*d - '0');
    return (*d == 0 && v >= 37 && v <= 65001) ? v : 0;
}

// Ajoute `s` (n octets dans la page de code `cp`) en UTF-8. cp = 0 : inconnu -- de l'UTF-8 s'il
// est valide, du 1252 sinon (un en-tete 8 bits sans jeu declare est le plus souvent l'un des deux).
// Sortie TOUJOURS en UTF-8 valide, quoi qu'on lui donne.
static void out_charset(Out *o, const char *s, size_t n, unsigned cp) {
    if (n == 0) return;
    if (n > (size_t)INT_MAX / 2) n = (size_t)INT_MAX / 2;
    // Voie rapide : de l'ASCII pur se recopie (sauf jeux a sequences d'echappement en 7 bits).
    if (cp != 1200 && cp != 1201 && cp != 50220 && cp != 50225 && cp != 65000) {
        size_t i = 0;
        while (i < n && (unsigned char)s[i] < 0x80) i++;
        if (i == n) { out_bytes(o, s, n); return; }
    }
    if (cp == 0 || cp == 65001) {
        if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, (int)n, NULL, 0) > 0) { out_bytes(o, s, n); return; }
        cp = 1252;   // annonce UTF-8 mais invalide : le plus probable est un mail mal etiquete
    }
    wchar_t *w = NULL;
    int wn = 0;
    if (cp == 1200 || cp == 1201) {
        wn = (int)(n / 2);
        w = (wchar_t *)malloc(sizeof(wchar_t) * (size_t)(wn + 1));
        if (!w) { o->bad = 1; return; }
        for (int i = 0; i < wn; i++) {
            unsigned char a = (unsigned char)s[2 * i], b = (unsigned char)s[2 * i + 1];
            w[i] = (wchar_t)(cp == 1200 ? (a | (b << 8)) : ((a << 8) | b));
        }
    } else {
        wn = MultiByteToWideChar(cp, 0, s, (int)n, NULL, 0);
        if (wn <= 0) { cp = 1252; wn = MultiByteToWideChar(cp, 0, s, (int)n, NULL, 0); }   // page absente
        if (wn <= 0) return;
        w = (wchar_t *)malloc(sizeof(wchar_t) * (size_t)(wn + 1));
        if (!w) { o->bad = 1; return; }
        MultiByteToWideChar(cp, 0, s, (int)n, w, wn);
    }
    // Les NUL (un flux UTF-16 de .msg finit souvent par un) n'ont rien a faire dans du texte.
    int k = 0;
    for (int i = 0; i < wn; i++) if (w[i]) w[k++] = w[i];
    wn = k;
    if (wn > 0) {
        int un = WideCharToMultiByte(CP_UTF8, 0, w, wn, NULL, 0, NULL, NULL);
        if (un > 0) {
            char *u = (char *)malloc((size_t)un);
            if (u) { WideCharToMultiByte(CP_UTF8, 0, w, wn, u, un, NULL, NULL); out_bytes(o, u, (size_t)un); free(u); }
            else o->bad = 1;
        }
    }
    free(w);
}

// ================================ Encodages de transfert ================================

static int b64v(unsigned char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+' || c == '-') return 62;
    if (c == '/' || c == '_') return 63;
    return -1;
}
// Base64 tolerant : les fins de ligne et tout caractere etranger sont ignores, '=' termine.
// `out` peut etre NULL (on ne veut que la taille : celle d'une piece jointe).
static size_t b64_decode(const char *s, size_t n, char *out) {
    unsigned acc = 0; int bits = 0; size_t k = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '=') break;
        int v = b64v((unsigned char)s[i]);
        if (v < 0) continue;
        acc = ((acc << 6) | (unsigned)v) & 0xFFFFu;
        bits += 6;
        if (bits >= 8) { bits -= 8; if (out) out[k] = (char)((acc >> bits) & 0xFF); k++; }
    }
    return k;
}
// Quoted-printable. `header` : forme "Q" des en-tetes, ou '_' vaut une espace.
static size_t qp_decode(const char *s, size_t n, char *out, int header) {
    size_t k = 0;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (c == '=') {
            if (i + 1 < n && s[i + 1] == '\n') { i += 1; continue; }                           // coupure douce
            if (i + 2 < n && s[i + 1] == '\r' && s[i + 2] == '\n') { i += 2; continue; }
            if (i + 2 < n && hexv(s[i + 1]) >= 0 && hexv(s[i + 2]) >= 0) {
                out[k++] = (char)(hexv(s[i + 1]) * 16 + hexv(s[i + 2])); i += 2; continue;
            }
            out[k++] = '='; continue;
        }
        out[k++] = (header && c == '_') ? ' ' : c;
    }
    return k;
}

// ===================================== En-tetes =====================================

char *mailtext_decode_header(const char *s, size_t n) {
    Out o = { 0 };
    size_t i = 0, lit = 0;    // lit = debut du texte litteral pas encore ecrit
    int prev_enc = 0;
    while (i < n) {
        if (s[i] == '=' && i + 1 < n && s[i + 1] == '?') {
            // =?jeu?X?texte?=
            size_t cs = i + 2, q1 = cs;
            while (q1 < n && s[q1] != '?' && !is_ws(s[q1])) q1++;
            size_t t = q1 + 3, e = t;
            int ok = q1 < n && s[q1] == '?' && q1 > cs && q1 + 2 < n && s[q1 + 2] == '?' &&
                     (lower(s[q1 + 1]) == 'b' || lower(s[q1 + 1]) == 'q');
            if (ok) {
                while (e + 1 < n && !(s[e] == '?' && s[e + 1] == '=')) e++;
                ok = e + 1 < n;
            }
            if (ok) {
                // Entre deux mots encodes, les blancs ne comptent pas (ils servent a plier la ligne).
                int blank = 1;
                for (size_t k = lit; k < i; k++) if (!is_ws(s[k])) { blank = 0; break; }
                if (!(prev_enc && blank)) out_charset(&o, s + lit, i - lit, 0);
                char *dec = (char *)malloc(e - t + 1);
                if (!dec) { o.bad = 1; break; }
                size_t dn = (lower(s[q1 + 1]) == 'b') ? b64_decode(s + t, e - t, dec) : qp_decode(s + t, e - t, dec, 1);
                out_charset(&o, dec, dn, charset_cp(s + cs, q1 - cs));
                free(dec);
                i = e + 2; lit = i; prev_enc = 1;
                continue;
            }
        }
        i++;
    }
    out_charset(&o, s + lit, n - lit, 0);
    // Blancs de tete et de queue, et tout caractere de controle (un en-tete deplie n'en a pas).
    char *r = out_finish(&o, NULL);
    if (!r) return NULL;
    size_t w = 0;
    for (size_t k = 0; r[k]; k++) {
        unsigned char c = (unsigned char)r[k];
        if (c < 0x20 || c == 0x7F) c = ' ';
        if (c == ' ' && (w == 0 || r[w - 1] == ' ')) continue;   // blancs replies en un seul
        r[w++] = (char)c;
    }
    while (w > 0 && r[w - 1] == ' ') w--;
    r[w] = 0;
    return r;
}

// Fin du bloc d'en-tetes (premiere ligne vide) ; *body = debut du corps.
static size_t header_end(const char *s, size_t n, size_t *body) {
    size_t i = 0;
    while (i < n) {
        if (s[i] == '\n') { *body = i + 1; return i; }
        if (s[i] == '\r' && i + 1 < n && s[i + 1] == '\n') { *body = i + 2; return i; }
        const char *nl = (const char *)memchr(s + i, '\n', n - i);
        if (!nl) break;
        i = (size_t)(nl - s) + 1;
    }
    *body = n;
    return n;
}

static size_t line_end(const char *s, size_t i, size_t n) {
    const char *nl = (const char *)memchr(s + i, '\n', n - i);
    return nl ? (size_t)(nl - s) : n;
}

// Valeur BRUTE (depliee, sans decodage) de l'en-tete `name` dans h[0..hn). malloc ; NULL si absent.
static char *hdr_raw(const char *h, size_t hn, const char *name) {
    size_t ln = strlen(name);
    for (size_t i = 0; i < hn; ) {
        size_t e = line_end(h, i, hn);
        if (e - i > ln && h[i + ln] == ':' && ci_eq(h + i, ln, name)) {
            Out o = { 0 };
            size_t v = i + ln + 1;
            for (;;) {
                for (size_t k = v; k < e; k++) {
                    char c = h[k];
                    if (c == '\r') continue;
                    if (c == '\t') c = ' ';
                    out_bytes(&o, &c, 1);
                }
                size_t nx = e + 1;   // ligne suivante commencant par un blanc : la suite du meme en-tete
                if (nx < hn && (h[nx] == ' ' || h[nx] == '\t')) { v = nx; e = line_end(h, nx, hn); continue; }
                break;
            }
            // Blancs de tete et de queue otes : "Content-Transfer-Encoding: base64" vaut "base64".
            char *r = out_finish(&o, NULL);
            if (r) {
                size_t a = 0, z = strlen(r);
                while (r[a] == ' ') a++;
                while (z > a && r[z - 1] == ' ') z--;
                memmove(r, r + a, z - a);
                r[z - a] = 0;
            }
            return r;
        }
        i = e + 1;
    }
    return NULL;
}
static char *hdr_text(const char *h, size_t hn, const char *name) {
    char *r = hdr_raw(h, hn, name);
    if (!r) return NULL;
    char *d = mailtext_decode_header(r, strlen(r));
    free(r);
    if (d && !*d) { free(d); d = NULL; }
    return d;
}

// Parcourt les parametres "; cle=valeur" d'un en-tete (la valeur principale est sautee). Rend la
// position suivante, NULL a la fin. *v = valeur (malloc, guillemets otes), NULL si sans valeur.
static const char *param_next(const char *p, char *k, size_t kcap, char **v) {
    *v = NULL;
    while (*p && *p != ';') {
        if (*p == '"') {
            p++;
            while (*p && *p != '"') { if (*p == '\\' && p[1]) p++; p++; }
            if (*p) p++;
        } else p++;
    }
    if (!*p) return NULL;
    p++;
    while (*p && is_ws(*p)) p++;
    size_t kn = 0;
    while (*p && *p != '=' && *p != ';') { if (!is_ws(*p) && kn + 1 < kcap) k[kn++] = lower(*p); p++; }
    k[kn] = 0;
    if (*p != '=') return p;
    p++;
    while (*p && is_ws(*p)) p++;
    Out o = { 0 };
    if (*p == '"') {
        p++;
        while (*p && *p != '"') { if (*p == '\\' && p[1]) p++; out_bytes(&o, p, 1); p++; }
        if (*p == '"') p++;
    } else {
        while (*p && *p != ';') { out_bytes(&o, p, 1); p++; }
        while (o.n > 0 && is_ws(o.s[o.n - 1])) o.n--;
    }
    *v = out_finish(&o, NULL);
    return p;
}

// "%E2%82%AC" -> octets (ajoutes a `o`).
static void pct_bytes(Out *o, const char *s) {
    for (; *s; s++) {
        if (*s == '%' && hexv(s[1]) >= 0 && hexv(s[2]) >= 0) {
            char c = (char)(hexv(s[1]) * 16 + hexv(s[2]));
            out_bytes(o, &c, 1); s += 2;
        } else out_bytes(o, s, 1);
    }
}
// RFC 2231 : "utf-8'fr'%C3%A9t%C3%A9.pdf" -> jeu (page de code) + debut des donnees.
static const char *ext_split(const char *v, unsigned *cp) {
    const char *a = strchr(v, '\'');
    const char *b = a ? strchr(a + 1, '\'') : NULL;
    if (!b) { *cp = 0; return v; }
    *cp = charset_cp(v, (size_t)(a - v));
    return b + 1;
}

// Valeur du parametre `pname` (UTF-8, malloc) : forme simple, forme etendue (pname*=) ou
// decoupee en sections (pname*0=, pname*1*=...). NULL si absent.
static char *param_get(const char *hv, const char *pname) {
    if (!hv) return NULL;
    size_t pn = strlen(pname);
    char *plain = NULL, *ext = NULL, *sec[16] = { 0 };
    int sec_enc[16] = { 0 };
    char k[64];
    char *val;
    const char *p = hv;
    while ((p = param_next(p, k, sizeof(k), &val)) != NULL) {
        if (!val) continue;
        if (strcmp(k, pname) == 0 && !plain) { plain = val; continue; }
        if (strncmp(k, pname, pn) == 0 && k[pn] == '*') {
            if (k[pn + 1] == 0 && !ext) { ext = val; continue; }
            char *e;
            long idx = strtol(k + pn + 1, &e, 10);
            if (e != k + pn + 1 && idx >= 0 && idx < 16 && (*e == 0 || (e[0] == '*' && e[1] == 0)) && !sec[idx]) {
                sec[idx] = val; sec_enc[idx] = (*e == '*'); continue;
            }
        }
        free(val);
    }
    Out o = { 0 };
    char *r = NULL;
    if (ext || sec[0]) {
        Out raw = { 0 };
        unsigned cp = 0;
        if (ext) pct_bytes(&raw, ext_split(ext, &cp));
        else {
            for (int i = 0; i < 16 && sec[i]; i++) {
                const char *s = sec[i];
                if (sec_enc[i]) { if (i == 0) s = ext_split(s, &cp); pct_bytes(&raw, s); }
                else out_str(&raw, s);
            }
        }
        if (!raw.bad && raw.n) out_charset(&o, raw.s, raw.n, cp);
        free(raw.s);
        r = out_finish(&o, NULL);
    } else if (plain) {
        r = mailtext_decode_header(plain, strlen(plain));   // beaucoup de clients y mettent du RFC 2047
    }
    free(plain); free(ext);
    for (int i = 0; i < 16; i++) free(sec[i]);
    if (r && !*r) { free(r); r = NULL; }
    return r;
}

// Type de media en minuscules ("text/plain" si absent, comme le veut la norme).
static void media_type(const char *ct, char *mt, size_t cap) {
    size_t k = 0;
    if (ct) {
        while (*ct && is_ws(*ct)) ct++;
        for (; *ct && *ct != ';' && !is_ws(*ct) && k + 1 < cap; ct++) mt[k++] = lower(*ct);
    }
    mt[k] = 0;
    if (!k) snprintf(mt, cap, "text/plain");
}

// ===================================== Parties MIME =====================================

typedef struct Walk {
    MailDoc *d;
    char *plain, *html;     // premiers corps texte / HTML rencontres (UTF-8)
    int parts;
} Walk;

// Contenu decode d'une partie (transfert puis jeu de caracteres) -> UTF-8.
static char *part_text(const char *s, size_t n, const char *cte, const char *ct) {
    char *buf = (char *)malloc(n + 1);
    if (!buf) return NULL;
    size_t bn;
    if (cte && ci_starts(cte, "base64")) bn = b64_decode(s, n, buf);
    else if (cte && ci_starts(cte, "quoted-printable")) bn = qp_decode(s, n, buf, 0);
    else { memcpy(buf, s, n); bn = n; }
    char *cs = param_get(ct, "charset");
    Out o = { 0 };
    out_charset(&o, buf, bn, cs ? charset_cp(cs, strlen(cs)) : 0);
    free(cs); free(buf);
    return out_finish(&o, NULL);
}

static void add_attach(MailDoc *d, char *name, unsigned long long size) {
    if (d->natt >= MAIL_MAX_ATT) { free(name); return; }
    MailAttach *na = (MailAttach *)realloc(d->att, sizeof(MailAttach) * (size_t)(d->natt + 1));
    if (!na) { free(name); return; }
    d->att = na;
    d->att[d->natt].name = name;
    d->att[d->natt].size = size;
    d->natt++;
}

static void walk_part(Walk *w, const char *s, size_t n, int depth) {
    if (++w->parts > 4 * MAIL_MAX_ATT) return;
    size_t bo, he = header_end(s, n, &bo);
    char *ct  = hdr_raw(s, he, "content-type");
    char *cte = hdr_raw(s, he, "content-transfer-encoding");
    char *cd  = hdr_raw(s, he, "content-disposition");
    char mt[96];
    media_type(ct, mt, sizeof(mt));
    const char *b = s + bo;
    size_t bn = n - bo;

    if (strncmp(mt, "multipart/", 10) == 0) {
        char *bd = param_get(ct, "boundary");
        size_t bl = bd ? strlen(bd) : 0;
        if (bl && depth < MAIL_MAX_DEPTH) {
            size_t start = 0;
            int open = 0;
            for (size_t i = 0; i < bn; ) {
                size_t e = line_end(b, i, bn);
                if (e - i >= bl + 2 && b[i] == '-' && b[i + 1] == '-' && memcmp(b + i + 2, bd, bl) == 0) {
                    size_t a = i + 2 + bl;
                    int close = (e - a >= 2 && b[a] == '-' && b[a + 1] == '-');
                    int clean = close || a == e || b[a] == '\r' || b[a] == ' ' || b[a] == '\t';
                    if (clean) {
                        if (open) {
                            size_t pe = i;   // la fin de ligne qui precede la frontiere lui appartient
                            if (pe > start && b[pe - 1] == '\n') pe--;
                            if (pe > start && b[pe - 1] == '\r') pe--;
                            walk_part(w, b + start, pe - start, depth + 1);
                        }
                        if (close) { open = 0; break; }
                        open = 1;
                        start = (e < bn) ? e + 1 : bn;
                    }
                }
                i = e + 1;
            }
            if (open && start < bn) walk_part(w, b + start, bn - start, depth + 1);   // fermeture absente
        }
        free(bd);
    } else {
        char *fname = param_get(cd, "filename");
        if (!fname) fname = param_get(ct, "name");
        int textual = strcmp(mt, "text/plain") == 0 || strcmp(mt, "text/html") == 0;
        int attach = (cd && ci_starts(cd, "attachment")) || fname || !textual;
        if (attach) {
            int is_msg = strcmp(mt, "message/rfc822") == 0;
            if (fname || is_msg || (cd && ci_starts(cd, "attachment"))) {
                if (!fname && is_msg) {   // message transfere : son objet sert de nom
                    size_t mbo, mhe = header_end(b, bn, &mbo);
                    char *sub = hdr_text(b, mhe, "subject");
                    if (sub) {
                        size_t sl = strlen(sub);
                        fname = (char *)malloc(sl + 5);
                        if (fname) { memcpy(fname, sub, sl); memcpy(fname + sl, ".eml", 5); }
                        free(sub);
                    }
                }
                if (!fname) fname = _strdup(is_msg ? "message.eml" : "?");
                unsigned long long sz = bn;
                if (cte && ci_starts(cte, "base64")) sz = b64_decode(b, bn, NULL);
                if (fname) add_attach(w->d, fname, sz);
                fname = NULL;
            }
            // Une partie sans nom ni disposition (image collee dans le HTML) : pas une piece jointe.
        } else if (strcmp(mt, "text/plain") == 0 && !w->plain) {
            w->plain = part_text(b, bn, cte, ct);
        } else if (strcmp(mt, "text/html") == 0 && !w->html) {
            w->html = part_text(b, bn, cte, ct);
        }
        free(fname);
    }
    free(ct); free(cte); free(cd);
}

static int only_blank(const char *s) {
    for (; s && *s; s++) if (!is_ws(*s)) return 0;
    return 1;
}

int mailtext_parse_eml(const char *raw, size_t n, MailDoc *d) {
    memset(d, 0, sizeof(*d));
    if (!raw || !n) return 0;
    // Thunderbird exporte parfois avec la ligne de separation des boites mbox ("From - ...") en tete.
    if (n > 5 && memcmp(raw, "From ", 5) == 0) {
        size_t e = line_end(raw, 0, n);
        if (e >= n) return 0;
        raw += e + 1; n -= e + 1;
    }
    size_t bo, he = header_end(raw, n, &bo);
    (void)bo;
    d->from    = hdr_text(raw, he, "from");
    d->to      = hdr_text(raw, he, "to");
    d->cc      = hdr_text(raw, he, "cc");
    d->date    = hdr_text(raw, he, "date");
    d->subject = hdr_text(raw, he, "subject");
    // Un mail a au moins l'un de ces en-tetes ET un en-tete Date ou From : sinon c'est un texte
    // quelconque qui commence par "Objet:" -- on laisse la visionneuse de texte le montrer tel quel.
    if (!(d->from || d->date) || !(d->from || d->to || d->subject)) { mailtext_free(d); return 0; }
    if (d->date) d->date_ft = mailtext_parse_date(d->date);

    Walk w = { d, NULL, NULL, 0 };
    walk_part(&w, raw, n, 0);
    if (w.plain && !only_blank(w.plain)) {
        d->body = w.plain; w.plain = NULL;
    } else if (w.html) {
        d->body = mailtext_html_to_text(w.html, strlen(w.html), NULL);
        d->body_from_html = d->body != NULL;
    }
    free(w.plain); free(w.html);
    return 1;
}

// ===================================== HTML -> texte =====================================

typedef struct Html { Out o; int sp, nl; } Html;

static void html_nl(Html *h, int want) { if (want > h->nl) h->nl = want; }
// Avant tout caractere visible : les sauts de ligne et l'espace en attente.
static void html_flush(Html *h) {
    if (h->o.n == 0) { h->nl = 0; h->sp = 0; return; }
    if (h->nl) {
        int have = 0;
        for (size_t k = h->o.n; k > 0 && have < 2 && h->o.s[k - 1] == '\n'; k--) have++;
        while (h->o.n > 0 && h->o.s[h->o.n - 1] == ' ') h->o.n--;
        for (; have < h->nl && have < 2; have++) out_bytes(&h->o, "\n", 1);
    } else if (h->sp && h->o.s[h->o.n - 1] != '\n' && h->o.s[h->o.n - 1] != ' ') {
        out_bytes(&h->o, " ", 1);
    }
    h->nl = 0; h->sp = 0;
}

static unsigned html_entity(const char *s, size_t n, size_t *used) {
    // s pointe apres '&'. Rend le point de code et la longueur consommee (';' compris), 0 sinon.
    size_t j = 0;
    unsigned cp = 0;
    if (j < n && s[j] == '#') {
        j++;
        int hex = (j < n && (s[j] == 'x' || s[j] == 'X'));
        if (hex) j++;
        size_t d0 = j;
        while (j < n && j - d0 < 8 && (hex ? hexv(s[j]) >= 0 : (s[j] >= '0' && s[j] <= '9'))) {
            cp = cp * (hex ? 16u : 10u) + (unsigned)(hex ? hexv(s[j]) : s[j] - '0'); j++;
        }
        if (j == d0) return 0;
        if (j < n && s[j] == ';') j++;
        *used = j;
        return cp ? cp : 0xFFFD;
    }
    char nm[12]; size_t k = 0;
    while (j < n && k + 1 < sizeof(nm) && ((s[j] >= 'a' && s[j] <= 'z') || (s[j] >= 'A' && s[j] <= 'Z') || (s[j] >= '0' && s[j] <= '9')))
        nm[k++] = s[j++];
    nm[k] = 0;
    if (!k || j >= n || s[j] != ';') return 0;
    static const struct { const char *n; unsigned cp; } t[] = {
        { "amp", '&' }, { "lt", '<' }, { "gt", '>' }, { "quot", '"' }, { "apos", '\'' }, { "nbsp", ' ' },
        { "copy", 0xA9 }, { "reg", 0xAE }, { "trade", 0x2122 }, { "hellip", 0x2026 }, { "mdash", 0x2014 },
        { "ndash", 0x2013 }, { "laquo", 0xAB }, { "raquo", 0xBB }, { "lsquo", 0x2018 }, { "rsquo", 0x2019 },
        { "ldquo", 0x201C }, { "rdquo", 0x201D }, { "bull", 0x2022 }, { "middot", 0xB7 }, { "deg", 0xB0 },
        { "euro", 0x20AC }, { "pound", 0xA3 }, { "times", 0xD7 }, { "eacute", 0xE9 }, { "egrave", 0xE8 },
        { "ecirc", 0xEA }, { "euml", 0xEB }, { "agrave", 0xE0 }, { "acirc", 0xE2 }, { "ccedil", 0xE7 },
        { "ugrave", 0xF9 }, { "ucirc", 0xFB }, { "uuml", 0xFC }, { "icirc", 0xEE }, { "iuml", 0xEF },
        { "ocirc", 0xF4 }, { "ouml", 0xF6 }, { "auml", 0xE4 }, { "szlig", 0xDF }, { "Eacute", 0xC9 },
        { "Agrave", 0xC0 }, { "Ccedil", 0xC7 }, { "oelig", 0x153 }, { "aelig", 0xE6 }, { "ntilde", 0xF1 },
        { "aacute", 0xE1 }, { "iacute", 0xED }, { "oacute", 0xF3 }, { "uacute", 0xFA }, { "shy", 0xAD },
        { "zwnj", 0x200C }, { "zwj", 0x200D },
    };
    for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++)
        if (strcmp(nm, t[i].n) == 0) { *used = j + 1; return t[i].cp; }
    return 0;
}

static int tag_in(const char *tn, const char *const *list) {
    for (; *list; list++) if (strcmp(tn, *list) == 0) return 1;
    return 0;
}

// Longueur d'une sequence UTF-8 VALIDE en tete de p (0 sinon). Cf. officetext.c.
static size_t utf8_len(const unsigned char *p, size_t avail) {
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
    if (avail < n || p[1] < lo || p[1] > hi) return 0;
    for (size_t i = 2; i < n; i++) if (p[i] < 0x80 || p[i] > 0xBF) return 0;
    return n;
}

char *mailtext_html_to_text(const char *s, size_t n, size_t *out_len) {
    static const char *const skip[]  = { "style", "script", "head", "title", "xml", NULL };
    static const char *const line[]  = { "br", "div", "tr", "li", "dt", "dd", "table", "ul", "ol", "center", NULL };
    static const char *const para[]  = { "p", "h1", "h2", "h3", "h4", "h5", "h6", "blockquote", "pre", "hr", NULL };
    static const char *const cell[]  = { "td", "th", NULL };
    Html h = { { 0 }, 0, 0 };
    size_t i = 0;
    while (i < n) {
        char c = s[i];
        if (c == '<') {
            if (i + 3 < n && memcmp(s + i, "<!--", 4) == 0) {
                size_t j = i + 4;
                while (j + 2 < n && !(s[j] == '-' && s[j + 1] == '-' && s[j + 2] == '>')) j++;
                i = (j + 2 < n) ? j + 3 : n;
                continue;
            }
            size_t j = i + 1;
            int close = (j < n && s[j] == '/');
            if (close) j++;
            char tn[16]; size_t k = 0;
            while (j < n && ((s[j] >= 'a' && s[j] <= 'z') || (s[j] >= 'A' && s[j] <= 'Z') || (s[j] >= '0' && s[j] <= '9'))) {
                if (k + 1 < sizeof(tn)) tn[k++] = lower(s[j]);
                j++;
            }
            tn[k] = 0;
            if (!k && !(j < n && (s[j] == '!' || s[j] == '?'))) {   // "<" isole : du texte
                html_flush(&h); out_bytes(&h.o, "<", 1); i++; continue;
            }
            char q = 0;
            while (j < n && (s[j] != '>' || q)) {
                if (s[j] == '"' || s[j] == '\'') { if (!q) q = s[j]; else if (q == s[j]) q = 0; }
                j++;
            }
            i = (j < n) ? j + 1 : n;
            if (!close && tag_in(tn, skip)) {
                // Saute jusqu'a la fermeture "</nom".
                size_t tl = strlen(tn), m = i;
                while (m + tl + 1 < n && !(s[m] == '<' && s[m + 1] == '/' && ci_eq(s + m + 2, tl, tn))) m++;
                i = (m + tl + 1 < n) ? m : n;
                continue;
            }
            if (tag_in(tn, para)) html_nl(&h, 2);
            else if (tag_in(tn, line)) html_nl(&h, 1);
            else if (tag_in(tn, cell)) h.sp = 1;
            if (!close && strcmp(tn, "li") == 0) { html_flush(&h); h.nl = 0; out_str(&h.o, "\xE2\x80\xA2 "); }
            continue;
        }
        if (c == '&') {
            size_t used = 0;
            unsigned cp = html_entity(s + i + 1, n - i - 1, &used);
            if (cp) {
                i += 1 + used;
                if (cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r') { h.sp = 1; continue; }
                if (cp == 0xAD || cp == 0x200C || cp == 0x200D) continue;   // invisibles
                if (cp < 0x20 || cp == 0x7F) continue;
                html_flush(&h);
                out_cp(&h.o, cp);
                continue;
            }
        }
        if (is_ws(c)) { h.sp = 1; i++; continue; }
        if ((unsigned char)c < 0x20 || c == 0x7F) { i++; continue; }
        html_flush(&h);
        size_t ul = utf8_len((const unsigned char *)s + i, n - i);
        if (ul) { out_bytes(&h.o, s + i, ul); i += ul; }
        else { out_cp(&h.o, 0xFFFD); i++; }
    }
    while (h.o.n > 0 && (h.o.s[h.o.n - 1] == '\n' || h.o.s[h.o.n - 1] == ' ')) h.o.n--;
    if (h.o.n == 0) { free(h.o.s); if (out_len) *out_len = 0; return NULL; }
    return out_finish(&h.o, out_len);
}

// ========================================= Date =========================================

static long long days_from_civil(long long y, unsigned m, unsigned d) {
    y -= m <= 2;
    long long era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (long long)doe - 719468;
}

static int read_num(const char **p, int maxd, int *v) {
    const char *s = *p;
    int k = 0, x = 0;
    while (*s >= '0' && *s <= '9' && k < maxd) { x = x * 10 + (*s - '0'); s++; k++; }
    if (!k) return 0;
    *p = s; *v = x;
    return k;
}

unsigned long long mailtext_parse_date(const char *s) {
    if (!s) return 0;
    const char *p = s;
    while (is_ws(*p)) p++;
    // Jour de la semaine facultatif ("Tue,").
    const char *c = p;
    while ((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z')) c++;
    if (c > p && *c == ',') p = c + 1;
    while (is_ws(*p)) p++;
    int day, year, hh, mi, ss = 0, nd;
    if (!read_num(&p, 2, &day)) return 0;
    while (is_ws(*p) || *p == '-') p++;
    static const char *mons[] = { "jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec" };
    int mon = 0;
    for (int i = 0; i < 12; i++) if (ci_starts(p, mons[i])) { mon = i + 1; break; }
    if (!mon) return 0;
    while ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z')) p++;
    while (is_ws(*p) || *p == '-') p++;
    if (!(nd = read_num(&p, 4, &year))) return 0;
    if (nd <= 2) year += (year < 50) ? 2000 : 1900;   // RFC 822 : annee sur deux chiffres
    while (is_ws(*p)) p++;
    if (!read_num(&p, 2, &hh) || *p != ':') return 0;
    p++;
    if (!read_num(&p, 2, &mi)) return 0;
    if (*p == ':') { p++; if (!read_num(&p, 2, &ss)) return 0; }
    while (is_ws(*p)) p++;
    int off = 0;   // decalage du fuseau, en minutes
    if (*p == '+' || *p == '-') {
        int z;
        const char *z0 = p + 1;
        if (read_num(&z0, 4, &z) == 4) off = (z / 100) * 60 + z % 100;
        if (*p == '-') off = -off;
    } else {
        static const struct { const char *n; int h; } zn[] = {
            { "EDT", -4 }, { "EST", -5 }, { "CDT", -5 }, { "CST", -6 }, { "MDT", -6 }, { "MST", -7 },
            { "PDT", -7 }, { "PST", -8 },
        };
        for (size_t i = 0; i < sizeof(zn) / sizeof(zn[0]); i++) if (ci_starts(p, zn[i].n)) { off = zn[i].h * 60; break; }
    }
    if (day < 1 || day > 31 || year < 1601 || year > 9999 || hh > 23 || mi > 59 || ss > 60) return 0;
    long long t = days_from_civil(year, (unsigned)mon, (unsigned)day) * 86400LL + hh * 3600LL + mi * 60LL + ss
                - off * 60LL;
    t += 11644473600LL;   // 1601 -> 1970
    if (t <= 0) return 0;
    return (unsigned long long)t * 10000000ULL;
}

// ======================================= .msg (OLE) =======================================

typedef struct Msg { IStorage *stg; unsigned cp; } Msg;

// Contenu d'un flux de `stg` (malloc, 2 octets nuls en plus). NULL s'il n'existe pas.
static char *ole_read(IStorage *stg, const wchar_t *name, size_t *n) {
    IStream *st = NULL;
    *n = 0;
    if (FAILED(stg->lpVtbl->OpenStream(stg, name, NULL, STGM_READ | STGM_SHARE_EXCLUSIVE, 0, &st))) return NULL;
    STATSTG ss;
    char *buf = NULL;
    if (SUCCEEDED(st->lpVtbl->Stat(st, &ss, STATFLAG_NONAME)) && ss.cbSize.QuadPart <= MAIL_MAX_FILE) {
        ULONG want = (ULONG)ss.cbSize.QuadPart, got = 0;
        buf = (char *)malloc((size_t)want + 2);
        if (buf) {
            if (FAILED(st->lpVtbl->Read(st, buf, want, &got))) got = 0;
            buf[got] = buf[got + 1] = 0;
            *n = got;
        }
    }
    st->lpVtbl->Release(st);
    return buf;
}

// Propriete texte `id` : flux UTF-16 (type 001F) ou 8 bits (001E, page de code du message).
static char *msg_str(IStorage *stg, unsigned id, unsigned cp) {
    wchar_t nm[48];
    size_t n;
    swprintf(nm, 48, L"__substg1.0_%04X001F", id);
    char *raw = ole_read(stg, nm, &n);
    unsigned use = 1200;
    if (!raw) {
        swprintf(nm, 48, L"__substg1.0_%04X001E", id);
        raw = ole_read(stg, nm, &n);
        use = cp ? cp : 1252;
    }
    if (!raw) return NULL;
    Out o = { 0 };
    out_charset(&o, raw, n, use);
    free(raw);
    char *r = out_finish(&o, NULL);
    if (r && only_blank(r)) { free(r); r = NULL; }
    return r;
}
static char *msg_bin(IStorage *stg, unsigned id, size_t *n) {
    wchar_t nm[48];
    swprintf(nm, 48, L"__substg1.0_%04X0102", id);
    return ole_read(stg, nm, n);
}

// Propriete de taille fixe (entiers, dates) dans le flux "__properties_version1.0" : un en-tete
// (`hdr` octets : 32 pour le message, 8 pour une piece jointe) puis des entrees de 16 octets --
// etiquette (type | id << 16), drapeaux, valeur sur 8 octets.
static int msg_fixed(const char *ps, size_t pn, size_t hdr, unsigned tag, unsigned long long *v) {
    for (size_t e = hdr; e + 16 <= pn; e += 16) {
        unsigned t;
        memcpy(&t, ps + e, 4);
        if (t == tag) { memcpy(v, ps + e + 8, 8); return 1; }
    }
    return 0;
}

static void msg_attachments(MailDoc *d, IStorage *stg, unsigned next_id, unsigned cp) {
    if (next_id > MAIL_MAX_ATT) next_id = MAIL_MAX_ATT;
    for (unsigned i = 0; i < next_id; i++) {
        wchar_t nm[48];
        swprintf(nm, 48, L"__attach_version1.0_#%08X", i);
        IStorage *as = NULL;
        if (FAILED(stg->lpVtbl->OpenStorage(stg, nm, NULL, STGM_READ | STGM_SHARE_EXCLUSIVE, NULL, 0, &as))) continue;
        size_t pn;
        char *ps = ole_read(as, L"__properties_version1.0", &pn);
        unsigned long long v = 0, size = 0;
        // Masquee : une image collee dans le corps HTML, pas une piece jointe pour le lecteur.
        int hidden = ps && msg_fixed(ps, pn, 8, 0x7FFE000Bu, &v) && (v & 0xFF);
        if (ps && msg_fixed(ps, pn, 8, 0x0E200003u, &v)) size = (unsigned)v;   // PR_ATTACH_SIZE
        free(ps);
        if (!hidden) {
            char *name = msg_str(as, 0x3707, cp);              // nom long
            if (!name) name = msg_str(as, 0x3704, cp);         // nom court
            if (!name) name = msg_str(as, 0x3001, cp);         // nom affiche (message joint)
            if (!name) name = _strdup("?");
            if (name) add_attach(d, name, size);
        }
        as->lpVtbl->Release(as);
    }
}

static int msg_parse_storage(IStorage *stg, MailDoc *d) {
    size_t pn;
    char *ps = ole_read(stg, L"__properties_version1.0", &pn);
    unsigned long long v = 0;
    unsigned cp = 0;
    if (ps && msg_fixed(ps, pn, 32, 0x3FDE0003u, &v)) cp = (unsigned)v;        // PR_INTERNET_CPID
    else if (ps && msg_fixed(ps, pn, 32, 0x3FFD0003u, &v)) cp = (unsigned)v;   // PR_MESSAGE_CODEPAGE

    d->subject = msg_str(stg, 0x0037, cp);
    if (!d->subject) d->subject = msg_str(stg, 0x0E1D, cp);   // objet normalise
    char *name = msg_str(stg, 0x0C1A, cp);                    // expediteur : nom
    if (!name) name = msg_str(stg, 0x0042, cp);               //   (au nom de)
    char *mail = msg_str(stg, 0x5D01, cp);                    //   adresse SMTP
    if (!mail) mail = msg_str(stg, 0x0C1F, cp);
    if (mail && !strchr(mail, '@')) { free(mail); mail = NULL; }   // adresse Exchange interne : illisible
    if (name && mail && strcmp(name, mail) != 0) {
        size_t l = strlen(name) + strlen(mail) + 4;
        d->from = (char *)malloc(l);
        if (d->from) snprintf(d->from, l, "%s <%s>", name, mail);
        free(name); free(mail);
    } else if (name) { d->from = name; free(mail); }
    else d->from = mail;
    d->to = msg_str(stg, 0x0E04, cp);
    d->cc = msg_str(stg, 0x0E03, cp);
    if (ps && (msg_fixed(ps, pn, 32, 0x00390040u, &v) || msg_fixed(ps, pn, 32, 0x0E060040u, &v))) d->date_ft = v;

    d->body = msg_str(stg, 0x1000, cp);
    if (d->body && only_blank(d->body)) { free(d->body); d->body = NULL; }
    if (!d->body) {
        size_t hn;
        char *html = msg_bin(stg, 0x1013, &hn);
        char *u = NULL;
        if (html) { Out o = { 0 }; out_charset(&o, html, hn, cp); free(html); u = out_finish(&o, NULL); }
        else u = msg_str(stg, 0x1013, cp);
        if (u) {
            d->body = mailtext_html_to_text(u, strlen(u), NULL);
            d->body_from_html = d->body != NULL;
            free(u);
        }
    }
    if (ps && pn >= 32) {
        unsigned next_att;
        // En-tete du message : reserve (8), prochain id de destinataire (4), PROCHAIN ID DE PIECE
        // JOINTE (4), nombres de destinataires et de pieces jointes. On boucle jusqu'au prochain
        // id et non jusqu'au nombre : une piece jointe supprimee laisse un trou dans la numerotation.
        memcpy(&next_att, ps + 12, 4);
        msg_attachments(d, stg, next_att, cp);
    }
    free(ps);
    return d->subject || d->from || d->to || d->body;
}

int mailtext_parse_msg(const void *raw, size_t n, MailDoc *d) {
    memset(d, 0, sizeof(*d));
    static const unsigned char sig[8] = { 0xD0, 0xCF, 0x11, 0xE0, 0xA1, 0xB1, 0x1A, 0xE1 };
    if (!raw || n < 512 || n > MAIL_MAX_FILE || memcmp(raw, sig, 8) != 0) return 0;
    // Le fichier compose est ouvert sur une COPIE en memoire : rien ne reste verrouille, et
    // l'analyse ne depend que du tampon.
    HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, n);
    if (!hg) return 0;
    void *p = GlobalLock(hg);
    if (!p) { GlobalFree(hg); return 0; }
    memcpy(p, raw, n);
    GlobalUnlock(hg);
    ILockBytes *lb = NULL;
    if (FAILED(CreateILockBytesOnHGlobal(hg, TRUE, &lb))) { GlobalFree(hg); return 0; }
    IStorage *stg = NULL;
    int ok = 0;
    if (SUCCEEDED(StgOpenStorageOnILockBytes(lb, NULL, STGM_READ | STGM_SHARE_EXCLUSIVE, NULL, 0, &stg))) {
        ok = msg_parse_storage(stg, d);
        stg->lpVtbl->Release(stg);
    }
    lb->lpVtbl->Release(lb);   // libere aussi hg (fDeleteOnRelease)
    if (!ok) mailtext_free(d);
    return ok;
}

// ===================================== Fichier, rendu =====================================

int mailtext_is_name(const char *name) {
    if (!name) return 0;
    const char *dot = strrchr(name, '.');
    return dot && (_stricmp(dot, ".eml") == 0 || _stricmp(dot, ".msg") == 0);
}

int mailtext_load(const wchar_t *path, MailDoc *d) {
    memset(d, 0, sizeof(*d));
    // Partage complet : un apercu n'empeche personne d'ecrire ni de remplacer le fichier.
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (f == INVALID_HANDLE_VALUE) return 0;
    LARGE_INTEGER sz;
    if (!GetFileSizeEx(f, &sz) || sz.QuadPart <= 0) { CloseHandle(f); return 0; }
    DWORD want = (DWORD)(sz.QuadPart > MAIL_MAX_FILE ? MAIL_MAX_FILE : sz.QuadPart), got = 0;
    char *buf = (char *)malloc((size_t)want + 1);
    if (!buf || !ReadFile(f, buf, want, &got, NULL)) { free(buf); CloseHandle(f); return 0; }
    CloseHandle(f);
    buf[got] = 0;
    int ok = (got >= 8 && (unsigned char)buf[0] == 0xD0 && (unsigned char)buf[1] == 0xCF)
           ? mailtext_parse_msg(buf, got, d)
           : mailtext_parse_eml(buf, got, d);
    free(buf);
    return ok;
}

void mailtext_free(MailDoc *d) {
    if (!d) return;
    free(d->from); free(d->to); free(d->cc); free(d->date); free(d->subject); free(d->body);
    for (int i = 0; i < d->natt; i++) free(d->att[i].name);
    free(d->att);
    memset(d, 0, sizeof(*d));
}

// Recopie `s` sans caractere de controle : \r ote, tabulation en 4 espaces, \n garde si `lines`.
static void out_clean(Out *o, const char *s, int lines) {
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '\t') { out_bytes(o, "    ", 4); continue; }
        if (c == '\n' && lines) { out_bytes(o, "\n", 1); continue; }
        if (c < 0x20 || c == 0x7F) { if (c == '\n') out_bytes(o, " ", 1); continue; }
        out_bytes(o, s, 1);
    }
}

char *mailtext_format(const MailDoc *d, const char *const lab[MAIL_LAB_COUNT], size_t *out_len) {
    Out o = { 0 };
    char date[64] = "";
    if (d->date_ft) files_format_time(d->date_ft, date, (int)sizeof(date));
    const char *date_s = date[0] && date[0] != ' ' ? date : d->date;
    const char *vals[5] = { d->from, d->to, d->cc, date_s, d->subject };
    for (int i = 0; i < 5; i++) {
        if (!vals[i] || !*vals[i]) continue;
        out_clean(&o, lab[i], 0); out_bytes(&o, " ", 1); out_clean(&o, vals[i], 0); out_bytes(&o, "\n", 1);
    }
    if (d->natt > 0) {
        out_clean(&o, lab[MAIL_LAB_ATTACH], 0);
        for (int i = 0; i < d->natt; i++) {
            char sz[32] = "";
            if (d->att[i].size) files_format_size(d->att[i].size, sz, (int)sizeof(sz));
            out_str(&o, i ? ", " : " ");
            out_clean(&o, d->att[i].name, 0);
            if (sz[0]) { out_str(&o, " ("); out_clean(&o, sz, 0); out_str(&o, ")"); }
        }
        out_bytes(&o, "\n", 1);
    }
    if (d->body) {
        if (o.n) out_bytes(&o, "\n", 1);
        out_clean(&o, d->body, 1);
    }
    while (o.n > 0 && (o.s[o.n - 1] == '\n' || o.s[o.n - 1] == ' ')) o.n--;
    return out_finish(&o, out_len);
}
