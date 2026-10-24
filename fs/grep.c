// fs/grep.c -- recherche dans le contenu des fichiers. Voir grep.h pour le contrat.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "grep.h"
#include "files.h"       // files_long_wpath
#include "pdftext.h"     // le texte d'un PDF
#include "officetext.h"  // le texte d'un docx / xlsx / pptx

// ------------------------------------------------------------------------------------------------
// Voie chaude ASCII : table de minuscules, comparaison octet a octet.

static unsigned char s_low[256];
static int           s_low_ready = 0;
static void low_init(void) {
    if (s_low_ready) return;
    for (int i = 0; i < 256; i++) s_low[i] = (unsigned char)((i >= 'A' && i <= 'Z') ? i + 32 : i);
    s_low_ready = 1;
}

// Un octet qui fait partie d'un MOT : lettre, chiffre, souligne -- et tout octet non-ASCII,
// puisqu'une lettre accentuee est une lettre. "cafe" en mot entier ne doit pas matcher "cafes".
static int word_byte(unsigned char c) {
    return c == '_' || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c >= 0x80;
}

static int line_has_nonascii(const char *s, size_t n) {
    for (size_t i = 0; i < n; i++) if ((unsigned char)s[i] >= 0x80) return 1;
    return 0;
}

// Cherche `q` dans s[from..n) : offset de la premiere occurrence, ou -1.
static long find_ascii(const char *s, size_t n, const GrepNeedle *q, size_t from) {
    size_t len = (size_t)q->len;
    if (len == 0 || n < len) return -1;
    if (q->o.match_case) {
        const char *p = s + from, *end = s + n - len + 1;
        while (p < end) {
            const char *m = (const char *)memchr(p, q->raw[0], (size_t)(end - p));
            if (!m) return -1;
            if (memcmp(m, q->raw, len) == 0) return (long)(m - s);
            p = m + 1;
        }
        return -1;
    }
    const unsigned char *u = (const unsigned char *)s;
    unsigned char first = (unsigned char)q->low[0];
    for (size_t i = from; i + len <= n; i++) {
        if (s_low[u[i]] != first) continue;
        size_t k = 1;
        while (k < len && s_low[u[i + k]] == (unsigned char)q->low[k]) k++;
        if (k == len) return (long)i;
    }
    return -1;
}

// L'extrait : la ligne entiere si elle tient, sinon une fenetre centree sur la correspondance,
// coupee sur des frontieres de caracteres UTF-8 -- un extrait qui commence au milieu d'un "e"
// accentue afficherait un caractere invalide.
static void make_excerpt(const char *line, size_t ln, long lo, long hi, int width, GrepHit *h) {
    int cap = (width > 0 && width <= GREP_EXCERPT) ? width : GREP_EXCERPT;
    size_t room = (size_t)cap - 1;
    size_t start = 0, end = ln;
    h->cut_left = h->cut_right = 0;
    h->base = 0;
    if (ln > room) {
        long s0 = lo - (long)(room / 3);
        if (s0 < 0) s0 = 0;
        start = (size_t)s0;
        end = start + room;
        if (end > ln) { end = ln; start = end - room; }
        while (start < end && ((unsigned char)line[start] & 0xC0) == 0x80) start++;
        while (end > start && end < ln && ((unsigned char)line[end] & 0xC0) == 0x80) end--;
        h->cut_left  = start > 0;
        h->cut_right = end < ln;
    }
    size_t n = end - start;
    h->base = (int)start;
    memcpy(h->text, line + start, n);
    h->text[n] = 0;
    h->lo = (int)(lo - (long)start);
    h->hi = (int)(hi - (long)start);
    if (h->lo < 0) h->lo = 0;
    if (h->hi > (int)n) h->hi = (int)n;
}

static int whole_word_ok(const char *line, size_t ln, long lo, long hi) {
    if (lo > 0 && word_byte((unsigned char)line[lo - 1])) return 0;
    if ((size_t)hi < ln && word_byte((unsigned char)line[hi])) return 0;
    return 1;
}

// ------------------------------------------------------------------------------------------------

void grep_prepare(GrepNeedle *n, const char *query, const GrepOpts *o) {
    memset(n, 0, sizeof(*n));
    low_init();
    if (o) n->o = *o;
    if (!query) return;
    snprintf(n->raw, sizeof(n->raw), "%s", query);
    n->len = (int)strlen(n->raw);
    n->ascii = 1;
    for (int i = 0; i < n->len; i++) {
        unsigned char c = (unsigned char)n->raw[i];
        n->low[i] = (char)s_low[c];
        if (c >= 0x80) n->ascii = 0;
    }
    n->low[n->len] = 0;
    if (!n->o.match_case) smatch_prepare(&n->folded, n->raw);
}

int grep_is_binary(const char *buf, size_t len) {
    size_t n = len < 8192 ? len : 8192;
    return memchr(buf, 0, n) != NULL;
}

int grep_display_to_raw(const char *raw, int n, int dcol) {
    int d = 0;
    for (int i = 0; i < n; i++) {
        if (d >= dcol) return i;
        char c = raw[i];
        if (c == '\r') continue;                       // pas affiche
        int w = (c == '\t') ? GREP_TAB_W : 1;
        if (d + w > dcol) return (dcol - d) * 2 < w ? i : i + 1;   // dans le developpe : bord proche
        d += w;
    }
    return n;
}

// Une ligne non-ASCII (ou une aiguille non-ASCII) : on replie la ligne codepoint par codepoint
// avec la carte de retour, on cherche l'aiguille repliee, et on ramene chaque correspondance a
// sa plage d'octets d'origine -- c'est elle qu'on surligne et qu'on borne en mot entier.
static int grep_line_folded(const char *line, size_t ln, const GrepNeedle *q,
                            int lineno, GrepHit *hits, int cap, int count, int *truncated) {
    enum { FCAP = 8192 };
    static __declspec(thread) char fold[FCAP];
    static __declspec(thread) int  src0[FCAP], src1[FCAP];
    // Le replieur veut une chaine terminee : on lui donne une copie bornee de la ligne.
    char stackbuf[2048];
    char *tmp = stackbuf;
    if (ln + 1 > sizeof(stackbuf)) { tmp = (char *)malloc(ln + 1); if (!tmp) return count; }
    memcpy(tmp, line, ln); tmp[ln] = 0;
    int fn = smatch_fold_map(tmp, (int)ln, fold, FCAP, src0, src1);
    const char *nf = q->folded.folded;
    size_t nl = strlen(nf);
    if (fn > 0 && nl > 0) {
        int from = 0;
        for (;;) {
            const char *m = strstr(fold + from, nf);
            if (!m) break;
            int fi = (int)(m - fold);
            long lo = src0[fi], hi = src1[fi + (int)nl - 1];
            if (!q->o.whole_word || whole_word_ok(line, ln, lo, hi)) {
                if (count >= cap) { *truncated = 1; break; }
                GrepHit *h = &hits[count++];
                h->line = lineno;
                make_excerpt(line, ln, lo, hi, q->o.excerpt, h);
            }
            from = fi + (int)nl;
            if (from >= fn) break;
        }
    }
    if (tmp != stackbuf) free(tmp);
    return count;
}

int grep_buffer(const char *buf, size_t len, const GrepNeedle *q, GrepHit *hits, int cap, GrepStats *st) {
    GrepStats zero = { 0 };
    if (!st) st = &zero; else memset(st, 0, sizeof(*st));
    if (!q || q->len <= 0) return GREP_BAD_NEEDLE;
    if (!buf || len == 0 || cap <= 0 || !hits) return 0;
    low_init();

    // Repli Unicode : seulement si on ignore la casse ET qu'on a demande d'ignorer les accents,
    // ou que l'aiguille elle-meme est non-ASCII (la table de minuscules ne sait rien en faire).
    int want_fold = !q->o.match_case && (q->o.accents || !q->ascii);

    int count = 0, lineno = 0;
    size_t pos = 0;
    while (pos < len && !st->truncated) {
        const char *s = buf + pos;
        const char *nl = (const char *)memchr(s, '\n', len - pos);
        size_t ln = nl ? (size_t)(nl - s) : len - pos;
        size_t l2 = ln;
        if (l2 > 0 && s[l2 - 1] == '\r') l2--;
        lineno++;
        st->lines++;

        if (want_fold && (!q->ascii || line_has_nonascii(s, l2))) {
            st->folded_lines++;
            count = grep_line_folded(s, l2, q, lineno, hits, cap, count, &st->truncated);
        } else if (q->ascii) {
            size_t from = 0;
            for (;;) {
                long at = find_ascii(s, l2, q, from);
                if (at < 0) break;
                long lo = at, hi = at + q->len;
                if (!q->o.whole_word || whole_word_ok(s, l2, lo, hi)) {
                    if (count >= cap) { st->truncated = 1; break; }
                    GrepHit *h = &hits[count++];
                    h->line = lineno;
                    make_excerpt(s, l2, lo, hi, q->o.excerpt, h);
                }
                from = (size_t)hi;
            }
        }
        // (aiguille non-ASCII en casse exacte : find_ascii compare les octets tels quels)
        else {
            size_t from = 0;
            for (;;) {
                long at = find_ascii(s, l2, q, from);
                if (at < 0) break;
                long lo = at, hi = at + q->len;
                if (!q->o.whole_word || whole_word_ok(s, l2, lo, hi)) {
                    if (count >= cap) { st->truncated = 1; break; }
                    GrepHit *h = &hits[count++];
                    h->line = lineno;
                    make_excerpt(s, l2, lo, hi, q->o.excerpt, h);
                }
                from = (size_t)hi;
            }
        }
        pos += ln + (nl ? 1 : 0);
    }
    return count;
}

// ------------------------------------------------------------------------------------------------
// Fichier : lecture entiere sous plafond, BOM, binaire.

// Lit la suite du fichier dans `buf` (dont les `got` premiers octets sont deja la), jusqu'a `size`.
static void read_rest(HANDLE h, char *buf, size_t got, size_t size, size_t *out_n) {
    while (got < size) {
        DWORD want = (DWORD)((size - got) > (1u << 20) ? (1u << 20) : (size - got));
        DWORD rd = 0;
        if (!ReadFile(h, buf + got, want, &rd, NULL) || rd == 0) break;
        got += rd;
    }
    buf[got] = 0;
    *out_n = got;
}

// UTF-16 -> UTF-8 dans un nouveau tampon (l'ancien est libere). `be` = gros-boutiste.
static char *utf16_to_utf8(char *raw, size_t n, int be, size_t *out_n) {
    size_t wn = n / 2;
    wchar_t *w = (wchar_t *)raw;
    if (be) for (size_t i = 0; i < wn; i++) { unsigned char *p = (unsigned char *)&w[i]; unsigned char t = p[0]; p[0] = p[1]; p[1] = t; }
    int need = WideCharToMultiByte(CP_UTF8, 0, w, (int)wn, NULL, 0, NULL, NULL);
    char *u = (char *)malloc((size_t)(need > 0 ? need : 0) + 1);
    if (!u) { free(raw); return NULL; }
    if (need > 0) WideCharToMultiByte(CP_UTF8, 0, w, (int)wn, u, need, NULL, NULL);
    u[need > 0 ? need : 0] = 0;
    free(raw);
    *out_n = (size_t)(need > 0 ? need : 0);
    return u;
}

char *grep_load_text(const char *abs_path, size_t max_bytes, size_t *out_n, int *err) {
    *out_n = 0; *err = 0;
    wchar_t w[1024];
    if (!files_long_wpath(abs_path, w, 1024)) { *err = GREP_ERR_OPEN; return NULL; }
    // Partage TOTAL : un fichier ouvert en ecriture par un autre logiciel doit rester lisible,
    // c'est le cas de la moitie des documents sur lesquels on cherche.
    HANDLE h = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (h == INVALID_HANDLE_VALUE) { *err = GREP_ERR_OPEN; return NULL; }
    LARGE_INTEGER sz;
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart < 0) { CloseHandle(h); *err = GREP_ERR_OPEN; return NULL; }
    if (max_bytes && (unsigned long long)sz.QuadPart > max_bytes) { CloseHandle(h); *err = GREP_SKIP_SIZE; return NULL; }

    // La TETE d'abord : huit kilo-octets suffisent a reconnaitre un binaire (un octet nul) ou un
    // BOM. Lire un executable de huit mega-octets pour le jeter ensuite, c'est ce qui coutait
    // 29 Go de lecture pour une passe sur un disque entier -- les trois quarts des fichiers y
    // sont binaires. Un fichier UTF-16 est plein d'octets nuls : on ne le juge qu'une fois
    // converti, comme avant.
    size_t size = (size_t)sz.QuadPart;
    unsigned char head[8192];
    DWORD hn = 0, hwant = (DWORD)(size < sizeof(head) ? size : sizeof(head));
    if (!ReadFile(h, head, hwant, &hn, NULL)) { CloseHandle(h); *err = GREP_ERR_OPEN; return NULL; }
    int utf16 = hn >= 2 && ((head[0] == 0xFF && head[1] == 0xFE) || (head[0] == 0xFE && head[1] == 0xFF));
    // Les DOCUMENTS : leur texte n'est pas en clair. Un PDF le range dans des flux compresses,
    // un docx dans le XML d'une archive. On les reconnait ici et on leur demande leur texte --
    // le reste de la chaine (lignes, extraits, apercu) ne voit que de l'UTF-8.
    int is_pdf = hn >= 5 && memcmp(head, "%PDF-", 5) == 0;
    if (!is_pdf && hn >= 2 && head[0] == 'P' && head[1] == 'K' && officetext_is_name(abs_path)) {
        CloseHandle(h);
        size_t tn = 0;
        char *t = officetext_extract(abs_path, &tn);
        if (!t) { *err = GREP_SKIP_BINARY; return NULL; }
        *out_n = tn;
        return t;
    }
    if (!utf16 && !is_pdf) {
        size_t hs = (hn >= 3 && head[0] == 0xEF && head[1] == 0xBB && head[2] == 0xBF) ? 3 : 0;
        if (grep_is_binary((const char *)head + hs, hn - hs)) { CloseHandle(h); *err = GREP_SKIP_BINARY; return NULL; }
    }
    char *buf = (char *)malloc(size + 1);
    if (!buf) { CloseHandle(h); *err = GREP_ERR_MEM; return NULL; }
    memcpy(buf, head, hn);
    size_t n = 0;
    read_rest(h, buf, hn, size, &n);
    CloseHandle(h);
    if (is_pdf) {
        size_t tn = 0;
        char *t = pdftext_extract((const unsigned char *)buf, n, &tn);
        free(buf);
        if (!t) { *err = GREP_SKIP_BINARY; return NULL; }   // scanne, chiffre, ou vide : rien a lire
        *out_n = tn;
        return t;
    }

    // BOM : UTF-8 (saute), UTF-16 LE/BE (converti).
    const unsigned char *u = (const unsigned char *)buf;
    size_t skip = 0;
    if (n >= 2 && u[0] == 0xFF && u[1] == 0xFE) {
        memmove(buf, buf + 2, n - 2); n -= 2;
        buf = utf16_to_utf8(buf, n, 0, &n);
        if (!buf) { *err = GREP_ERR_MEM; return NULL; }
    } else if (n >= 2 && u[0] == 0xFE && u[1] == 0xFF) {
        memmove(buf, buf + 2, n - 2); n -= 2;
        buf = utf16_to_utf8(buf, n, 1, &n);
        if (!buf) { *err = GREP_ERR_MEM; return NULL; }
    } else if (n >= 3 && u[0] == 0xEF && u[1] == 0xBB && u[2] == 0xBF) {
        skip = 3;
    }
    if (grep_is_binary(buf + skip, n - skip)) { free(buf); *err = GREP_SKIP_BINARY; return NULL; }
    if (skip) { memmove(buf, buf + skip, n - skip); n -= skip; buf[n] = 0; }
    *out_n = n;
    return buf;
}

int grep_file(const char *abs_path, const GrepNeedle *q, GrepHit *hits, int cap, GrepStats *st) {
    if (!q || q->len <= 0) return GREP_BAD_NEEDLE;
    size_t n = 0; int err = 0;
    char *buf = grep_load_text(abs_path, q->o.max_bytes, &n, &err);
    if (!buf) return err;
    int r = grep_buffer(buf, n, q, hits, cap, st);
    free(buf);
    return r;
}
