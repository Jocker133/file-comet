#include "utf8.h"
#include <string.h>   // strlen / memcpy

unsigned int utf8_decode(const char **pp) {
    const unsigned char *s = (const unsigned char *)*pp;
    unsigned int c = s[0];

    if (c < 0x80) {                      // 1 octet : ASCII
        *pp += 1;
        return c;
    } else if ((c & 0xE0) == 0xC0) {     // 2 octets
        if ((s[1] & 0xC0) != 0x80) { *pp += 1; return 0xFFFD; }
        *pp += 2;
        return ((c & 0x1F) << 6) | (s[1] & 0x3F);
    } else if ((c & 0xF0) == 0xE0) {     // 3 octets
        if ((s[1] & 0xC0) != 0x80 || (s[2] & 0xC0) != 0x80) { *pp += 1; return 0xFFFD; }
        *pp += 3;
        return ((c & 0x0F) << 12) | ((s[1] & 0x3F) << 6) | (s[2] & 0x3F);
    } else if ((c & 0xF8) == 0xF0) {     // 4 octets (plan astral)
        if ((s[1] & 0xC0) != 0x80 || (s[2] & 0xC0) != 0x80 || (s[3] & 0xC0) != 0x80) {
            *pp += 1; return 0xFFFD;
        }
        *pp += 4;
        return ((c & 0x07) << 18) | ((s[1] & 0x3F) << 12) | ((s[2] & 0x3F) << 6) | (s[3] & 0x3F);
    }

    *pp += 1;                            // octet de tete invalide
    return 0xFFFD;
}

int utf8_prev(const char *buf, int pos) {
    if (pos <= 0) return 0;
    int i = pos - 1;
    while (i > 0 && ((unsigned char)buf[i] & 0xC0) == 0x80) i--;   // octets 10xxxxxx
    return i;
}

int utf8_next(const char *buf, int pos) {
    int len = (int)strlen(buf);
    if (pos >= len) return len;
    int i = pos + 1;
    while (i < len && ((unsigned char)buf[i] & 0xC0) == 0x80) i++;
    return i;
}

int utf8_insert_cp(char *buf, int cap, int pos, unsigned int cp) {
    char tmp[4];
    int n;
    if (cp < 0x80) {                     // 1 octet
        tmp[0] = (char)cp;
        n = 1;
    } else if (cp < 0x800) {             // 2 octets
        tmp[0] = (char)(0xC0 | (cp >> 6));
        tmp[1] = (char)(0x80 | (cp & 0x3F));
        n = 2;
    } else if (cp < 0x10000) {           // 3 octets (BMP)
        tmp[0] = (char)(0xE0 | (cp >> 12));
        tmp[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[2] = (char)(0x80 | (cp & 0x3F));
        n = 3;
    } else {                             // 4 octets (plans astraux : emoji, CJK etendu...)
        tmp[0] = (char)(0xF0 | (cp >> 18));
        tmp[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        tmp[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[3] = (char)(0x80 | (cp & 0x3F));
        n = 4;
    }
    int len = (int)strlen(buf);
    if (len + n + 1 > cap) return pos;   // pas la place (+1 pour le \0) : curseur inchange
    // Decale la fin (terminateur compris) pour faire de la place, puis insere.
    memmove(buf + pos + n, buf + pos, (size_t)(len - pos) + 1);
    memcpy(buf + pos, tmp, (size_t)n);
    return pos + n;
}

int utf8_delete_before(char *buf, int pos) {
    if (pos <= 0) return 0;
    int start = utf8_prev(buf, pos);
    int len = (int)strlen(buf);
    memmove(buf + start, buf + pos, (size_t)(len - pos) + 1);   // recolle, \0 compris
    return start;
}

void utf8_delete_at(char *buf, int pos) {
    int len = (int)strlen(buf);
    if (pos >= len) return;
    int next = utf8_next(buf, pos);
    memmove(buf + pos, buf + next, (size_t)(len - next) + 1);
}

int utf8_wrap2(const char *s, float maxw, float (*measure)(void *ud, const char *s, int n), void *ud,
               int *next) {
    int len = (int)strlen(s);
    *next = len;
    if (len == 0 || measure(ud, s, len) <= maxw) return len;
    int fit = 0;   // le plus long debut qui tient (au moins un caractere)
    for (int p = utf8_next(s, 0); p <= len; p = utf8_next(s, p)) {
        if (measure(ud, s, p) > maxw) break;
        fit = p;
        if (p == len) break;
    }
    if (fit == 0) fit = utf8_next(s, 0);
    // Une coupure "propre" dans le dernier tiers au moins de ce qui tient : plus tot, la 1re
    // ligne serait trop courte et la 2e trop longue -- autant couper au caractere.
    for (int p = fit; p > 0 && p * 3 >= fit; p = utf8_prev(s, p)) {
        if (p < len && s[p] == ' ') {   // sur l'espace : elle disparait
            int q = p;
            while (q < len && s[q] == ' ') q++;
            *next = q;
            return p;
        }
        if (s[p - 1] == '-' || s[p - 1] == '_') { *next = p; return p; }   // apres le signe
    }
    *next = fit;
    return fit;
}

void utf8_delete_range(char *buf, int lo, int hi) {
    if (lo < 0) lo = 0;
    int len = (int)strlen(buf);
    if (hi > len) hi = len;
    if (lo >= hi) return;
    memmove(buf + lo, buf + hi, (size_t)(len - hi) + 1);   // recolle, \0 compris
}
