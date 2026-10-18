// app/animframes.c -- composition des images animees. Voir animframes.h.

#include "animframes.h"
#include <string.h>

void anim_put(unsigned char *canvas, int cw, int ch,
              const unsigned char *src, int x, int y, int w, int h, int mode) {
    if (!canvas || !src || w <= 0 || h <= 0) return;
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = x + w > cw ? cw : x + w, y1 = y + h > ch ? ch : y + h;
    if (x0 >= x1 || y0 >= y1) return;
    for (int yy = y0; yy < y1; yy++) {
        const unsigned char *s = src + ((size_t)(yy - y) * (size_t)w + (size_t)(x0 - x)) * 4;
        unsigned char *d = canvas + ((size_t)yy * (size_t)cw + (size_t)x0) * 4;
        int n = x1 - x0;
        if (mode == ANIM_PUT_COPY) { memcpy(d, s, (size_t)n * 4); continue; }
        for (int i = 0; i < n; i++, s += 4, d += 4) {
            unsigned sa = s[3];
            if (sa == 0) continue;                       // rien a poser (les deux modes)
            if (sa == 255 || mode == ANIM_PUT_GIF) {     // opaque : le GIF n'a que ce cas
                d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = 255;
                continue;
            }
            // Melange "par-dessus" en couleurs NON premultipliees : chaque couleur est ponderee
            // par la part de couverture qu'elle apporte, puis on divise par la couverture totale.
            // Sans cette division, un rouge a demi transparent pose sur du transparent sortirait
            // a demi NOIR.
            unsigned da = d[3];
            unsigned dw = da * (255u - sa);              // part de la toile, a l'echelle 255^2
            unsigned sw = sa * 255u;                     // part de l'image posee
            unsigned tw = sw + dw;
            for (int c = 0; c < 3; c++)
                d[c] = (unsigned char)((s[c] * sw + d[c] * dw + tw / 2) / tw);
            d[3] = (unsigned char)((tw + 127u) / 255u);
        }
    }
}

void anim_clear_rect(unsigned char *canvas, int cw, int ch, int x, int y, int w, int h) {
    if (!canvas || w <= 0 || h <= 0) return;
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = x + w > cw ? cw : x + w, y1 = y + h > ch ? ch : y + h;
    if (x0 >= x1 || y0 >= y1) return;
    for (int yy = y0; yy < y1; yy++)
        memset(canvas + ((size_t)yy * (size_t)cw + (size_t)x0) * 4, 0, (size_t)(x1 - x0) * 4);
}

void anim_rotate(const unsigned char *src, int w, int h, int rot, unsigned char *dst) {
    rot &= 3;
    if (rot == 0) { memcpy(dst, src, (size_t)w * (size_t)h * 4); return; }
    for (int y = 0; y < h; y++) {
        const unsigned char *s = src + (size_t)y * (size_t)w * 4;
        for (int x = 0; x < w; x++, s += 4) {
            size_t o;
            if (rot == 1)      o = (size_t)x * (size_t)h + (size_t)(h - 1 - y);            // horaire
            else if (rot == 2) o = (size_t)(h - 1 - y) * (size_t)w + (size_t)(w - 1 - x);
            else               o = (size_t)(w - 1 - x) * (size_t)h + (size_t)y;            // antihoraire
            memcpy(dst + o * 4, s, 4);
        }
    }
}

int anim_delay_ms(int raw_ms) { return raw_ms <= 10 ? 100 : raw_ms; }

// --- WebP ------------------------------------------------------------------------------------
static unsigned rd16(const unsigned char *p) { return (unsigned)p[0] | ((unsigned)p[1] << 8); }
static unsigned rd24(const unsigned char *p) { return rd16(p) | ((unsigned)p[2] << 16); }
static unsigned rd32(const unsigned char *p) { return rd24(p) | ((unsigned)p[3] << 24); }

int webp_anim_parse(const unsigned char *buf, size_t len, WebpAnim *out,
                    WebpFrame *frames, int max) {
    if (!buf || len < 12 || memcmp(buf, "RIFF", 4) != 0 || memcmp(buf + 8, "WEBP", 4) != 0)
        return 0;
    // La taille annoncee par RIFF borne la lecture (des octets en trop apres le fichier ne sont
    // pas des blocs). Un fichier TRONQUE, lui, garde les images deja completes : un telechargement
    // interrompu montre ce qu'il a.
    size_t riff = (size_t)rd32(buf + 4) + 8;
    if (riff < len) len = riff;

    int vp8x = 0, animated = 0, cw = 0, ch = 0, loops = 0, n = 0;
    size_t pos = 12;
    while (pos + 8 <= len) {
        const unsigned char *tag = buf + pos;
        size_t sz = rd32(buf + pos + 4), data = pos + 8;
        if (sz > len - data) break;
        if (memcmp(tag, "VP8X", 4) == 0 && sz >= 10) {
            vp8x = 1;
            animated = (buf[data] & 0x02) != 0;
            cw = (int)rd24(buf + data + 4) + 1;
            ch = (int)rd24(buf + data + 7) + 1;
        } else if (memcmp(tag, "ANIM", 4) == 0 && sz >= 6) {
            loops = (int)rd16(buf + data + 4);
        } else if (memcmp(tag, "ANMF", 4) == 0 && sz >= 16) {
            if (frames && n < max) {
                WebpFrame *f = &frames[n];
                f->x = 2 * (int)rd24(buf + data);
                f->y = 2 * (int)rd24(buf + data + 3);
                f->w = (int)rd24(buf + data + 6) + 1;
                f->h = (int)rd24(buf + data + 9) + 1;
                f->dur_ms  = (int)rd24(buf + data + 12);
                f->blend   = (buf[data + 15] & 0x02) == 0;
                f->dispose = (buf[data + 15] & 0x01) != 0;
                f->off = data + 16;
                f->len = sz - 16;
            }
            n++;
        }
        pos = data + sz + (sz & 1);
    }
    if (!vp8x || !animated || cw <= 0 || ch <= 0 || n <= 0) return 0;
    if (out) { out->w = cw; out->h = ch; out->loops = loops; out->nframes = n; }
    return n;
}

// Copie un bloc RIFF (en-tete + donnees) et pose l'octet de bourrage d'une taille impaire ;
// renvoie la taille ecrite. Le bourrage est ECRIT, pas copie : dans un fichier tronque, il
// peut manquer a la source.
static size_t put_chunk(unsigned char *dst, const unsigned char *chunk) {
    size_t sz = rd32(chunk + 4);
    memcpy(dst, chunk, 8 + sz);
    if (sz & 1) dst[8 + sz] = 0;
    return 8 + sz + (sz & 1);
}

static void wr32(unsigned char *p, unsigned v) {
    p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24);
}

size_t webp_frame_still(const unsigned char *buf, size_t len, const WebpFrame *f,
                        unsigned char *dst, size_t cap) {
    if (!buf || !f || !dst || f->off > len || f->len > len - f->off) return 0;
    // Les sous-blocs d'une image : un ALPH facultatif (transparence d'une image avec perte),
    // puis VP8 (avec perte) ou VP8L (sans perte). Les blocs inconnus sont ignores, comme le
    // veut le format.
    const unsigned char *alph = NULL, *bits = NULL;
    int lossless = 0;
    size_t p = f->off, end = f->off + f->len;
    while (p + 8 <= end) {
        size_t sz = rd32(buf + p + 4);
        if (sz > end - p - 8) return 0;
        if (memcmp(buf + p, "ALPH", 4) == 0 && !alph) alph = buf + p;
        else if (memcmp(buf + p, "VP8 ", 4) == 0) { bits = buf + p; break; }
        else if (memcmp(buf + p, "VP8L", 4) == 0) { bits = buf + p; lossless = 1; break; }
        p += 8 + sz + (sz & 1);
    }
    if (!bits) return 0;
    if (f->len + 64 > cap) return 0;

    size_t o = 12;
    memcpy(dst, "RIFF", 4);
    memcpy(dst + 8, "WEBP", 4);
    if (alph && !lossless) {
        // Avec perte + transparence : il faut l'en-tete etendu qui annonce l'alpha, sinon le
        // bloc ALPH serait ignore et l'image sortirait opaque.
        memcpy(dst + o, "VP8X", 4); wr32(dst + o + 4, 10);
        unsigned char *e = dst + o + 8;
        memset(e, 0, 10);
        e[0] = 0x10;
        unsigned w1 = (unsigned)f->w - 1, h1 = (unsigned)f->h - 1;
        e[4] = (unsigned char)w1; e[5] = (unsigned char)(w1 >> 8); e[6] = (unsigned char)(w1 >> 16);
        e[7] = (unsigned char)h1; e[8] = (unsigned char)(h1 >> 8); e[9] = (unsigned char)(h1 >> 16);
        o += 18;
        o += put_chunk(dst + o, alph);
    }
    o += put_chunk(dst + o, bits);
    wr32(dst + 4, (unsigned)(o - 8));
    return o;
}
