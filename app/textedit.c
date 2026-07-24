#include "textedit.h"
#include "utf8.h"     // utf8_next, utf8_prev
#include <string.h>

float tx_prefix_width(Font *f, const char *s, int n) {
    char tmp[768];
    if (n > (int)sizeof(tmp) - 1) n = (int)sizeof(tmp) - 1;
    if (n < 0) n = 0;
    memcpy(tmp, s, (size_t)n);
    tmp[n] = 0;
    return font_text_width(f, tmp);
}

int tx_caret_at_x(Font *f, const char *s, float x) {
    int len = (int)strlen(s);
    if (x <= 0) return 0;
    int off = 0;
    float prevw = 0;
    while (off < len) {
        int nxt = utf8_next(s, off);
        float w = tx_prefix_width(f, s, nxt);
        if (x < (prevw + w) * 0.5f) return off;   // clic dans la 1re moitie du glyphe
        prevw = w;
        off = nxt;
    }
    return len;
}

void tx_word_bounds(const char *s, int off, int *start, int *end) {
    int len = (int)strlen(s);
    if (len == 0) { *start = 0; *end = 0; return; }
    if (off >= len) off = len - 1;
    if (off < 0) off = 0;
    int is_space = (s[off] == ' ' || s[off] == '\t');
    int a = off, b = off;
    while (a > 0)   { char c = s[a - 1]; if (((c == ' ' || c == '\t') ? 1 : 0) != is_space) break; a--; }
    while (b < len) { char c = s[b];     if (((c == ' ' || c == '\t') ? 1 : 0) != is_space) break; b++; }
    *start = a; *end = b;
}

int tx_word_left(const char *s, int off) {
    if (off <= 0) return 0;
    int p = utf8_prev(s, off);
    while (p > 0 && (s[p] == ' ' || s[p] == '\t')) p = utf8_prev(s, p);
    int ws, we; tx_word_bounds(s, p, &ws, &we); (void)we;
    return ws;
}

int tx_word_right(const char *s, int off) {
    int len = (int)strlen(s);
    if (off >= len) return len;
    int ws, we; tx_word_bounds(s, off, &ws, &we); (void)ws;
    int e = we;
    while (e < len && (s[e] == ' ' || s[e] == '\t')) e++;
    return e;
}
