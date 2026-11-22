// fs/tgadec.c -- decodeur TGA (cf. tgadec.h). Partie pure + lecture de fichier Windows.
#include "tgadec.h"
#include <stdlib.h>
#include <string.h>

static int rd16(const unsigned char *p) { return p[0] | (p[1] << 8); }

// Une couleur de `bits` bits (15/16/24/32, ordre du fichier : B G R [A]) -> BGRA.
// `alpha1` : le bit haut d'une couleur 16 bits porte l'alpha (sinon opaque).
static void color_bgra(const unsigned char *s, int bits, int alpha1, unsigned char *o) {
    if (bits == 15 || bits == 16) {
        unsigned v = (unsigned)rd16(s);
        unsigned r = (v >> 10) & 31, g = (v >> 5) & 31, b = v & 31;
        o[0] = (unsigned char)((b << 3) | (b >> 2));
        o[1] = (unsigned char)((g << 3) | (g >> 2));
        o[2] = (unsigned char)((r << 3) | (r >> 2));
        o[3] = (bits == 16 && alpha1) ? ((v & 0x8000u) ? 255 : 0) : 255;
    } else {
        o[0] = s[0]; o[1] = s[1]; o[2] = s[2];
        o[3] = (bits == 32) ? s[3] : 255;
    }
}

typedef struct {
    int kind;                    // 1 palette, 2 couleurs vraies, 3 gris
    int bpp, alpha1;
    const unsigned char *cmap;   // palette (kind 1)
    int cm_first, cm_len, cm_bits;
} Fmt;

// Un element du flux (bpp/8 octets) -> BGRA.
static void elem_bgra(const Fmt *f, const unsigned char *s, unsigned char *o) {
    if (f->kind == 2) { color_bgra(s, f->bpp, f->alpha1, o); return; }
    if (f->kind == 3) {
        o[0] = o[1] = o[2] = s[0];
        o[3] = (f->bpp == 16) ? s[1] : 255;
        return;
    }
    int idx = (f->bpp == 16) ? rd16(s) : s[0];
    idx -= f->cm_first;
    if (idx < 0 || idx >= f->cm_len) { o[0] = o[1] = o[2] = o[3] = 0; return; }   // hors palette
    int eb = (f->cm_bits + 7) / 8;
    color_bgra(f->cmap + (size_t)idx * eb, f->cm_bits, f->alpha1, o);
}

int tga_has_ext(const char *name) {
    if (!name) return 0;
    const char *dot = strrchr(name, '.');
    if (!dot) return 0;
    const char *t = ".tga";
    for (int i = 0; i < 4; i++) {
        char c = dot[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        if (c != t[i]) return 0;
    }
    return dot[4] == 0;
}

unsigned char *tga_decode(const unsigned char *d, size_t len, int *pw, int *ph) {
    if (!d || len < 18 || !pw || !ph) return NULL;
    int idlen = d[0], cmtype = d[1], type = d[2];
    int cm_first = rd16(d + 3), cm_len = rd16(d + 5), cm_bits = d[7];
    int w = rd16(d + 12), h = rd16(d + 14), bpp = d[16], desc = d[17];
    int kind = type & 7, rle = (type & 8) != 0;

    if ((type & ~0x0B) != 0 || kind < 1 || kind > 3) return NULL;   // 1,2,3,9,10,11 seulement
    if (cmtype > 1) return NULL;
    if (w <= 0 || h <= 0 || (unsigned long long)w * (unsigned long long)h > TGA_MAX_PIXELS) return NULL;
    if (kind == 2 && bpp != 15 && bpp != 16 && bpp != 24 && bpp != 32) return NULL;
    if (kind == 3 && bpp != 8 && bpp != 16) return NULL;
    if (kind == 1 && (cmtype != 1 || (bpp != 8 && bpp != 16) || cm_len <= 0 ||
                      (cm_bits != 15 && cm_bits != 16 && cm_bits != 24 && cm_bits != 32))) return NULL;

    size_t off = 18 + (size_t)idlen;
    Fmt f;
    memset(&f, 0, sizeof(f));
    f.kind = kind; f.bpp = bpp; f.alpha1 = (desc & 15) != 0;
    if (cmtype == 1) {   // la palette est presente meme quand l'image ne s'en sert pas : on la saute
        size_t cmsz = (size_t)cm_len * (size_t)((cm_bits + 7) / 8);
        if (off > len || cmsz > len - off) return NULL;
        f.cmap = d + off; f.cm_first = cm_first; f.cm_len = cm_len; f.cm_bits = cm_bits;
        off += cmsz;
    }
    if (off > len) return NULL;

    size_t n = (size_t)w * (size_t)h;
    unsigned char *out = (unsigned char *)malloc(n * 4);
    if (!out) return NULL;

    // Les pixels arrivent dans l'ordre du FICHIER ; on les range en haut-en-bas, gauche-a-droite.
    int top = (desc & 0x20) != 0, rtl = (desc & 0x10) != 0;
    size_t eb = (size_t)((bpp + 7) / 8), k = 0;
    const unsigned char *s = d + off, *end = d + len;
    unsigned char px[4];
#define PUT() do { size_t r_ = k / (size_t)w, c_ = k % (size_t)w;                                  \
                   size_t dr_ = top ? r_ : (size_t)h - 1 - r_, dc_ = rtl ? (size_t)w - 1 - c_ : c_; \
                   memcpy(out + (dr_ * (size_t)w + dc_) * 4, px, 4); k++; } while (0)
    while (k < n) {
        if (!rle) {
            if ((size_t)(end - s) < eb) break;
            elem_bgra(&f, s, px); s += eb; PUT();
            continue;
        }
        if (s >= end) break;
        int hd = *s++, cnt = (hd & 0x7F) + 1;
        if (hd & 0x80) {   // paquet REPETE : un element, cnt fois
            if ((size_t)(end - s) < eb) break;
            elem_bgra(&f, s, px); s += eb;
            for (int i = 0; i < cnt && k < n; i++) PUT();
        } else {           // paquet BRUT : cnt elements a la suite
            for (int i = 0; i < cnt && k < n; i++) {
                if ((size_t)(end - s) < eb) goto done;
                elem_bgra(&f, s, px); s += eb; PUT();
            }
        }
    }
done:
#undef PUT
    if (k < n) { free(out); return NULL; }   // tronque

    int any_a = 0;
    for (size_t i = 0; i < n && !any_a; i++) if (out[i * 4 + 3]) any_a = 1;
    if (!any_a) for (size_t i = 0; i < n; i++) out[i * 4 + 3] = 255;

    *pw = w; *ph = h;
    return out;
}

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

unsigned char *tga_load_file(const wchar_t *path, int *w, int *h) {
    HANDLE fh = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (fh == INVALID_HANDLE_VALUE) return NULL;
    LARGE_INTEGER sz;
    unsigned char *buf = NULL, *img = NULL;
    if (GetFileSizeEx(fh, &sz) && sz.QuadPart >= 18 && (unsigned long long)sz.QuadPart <= TGA_MAX_FILE) {
        size_t len = (size_t)sz.QuadPart, got = 0;
        buf = (unsigned char *)malloc(len);
        while (buf && got < len) {
            DWORD part = (len - got > (1u << 30)) ? (1u << 30) : (DWORD)(len - got), rd = 0;
            if (!ReadFile(fh, buf + got, part, &rd, NULL) || rd == 0) break;
            got += rd;
        }
        if (buf && got == len) img = tga_decode(buf, len, w, h);
    }
    free(buf);
    CloseHandle(fh);
    return img;
}
#endif
