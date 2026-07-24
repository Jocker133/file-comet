// Generateur d'icone .ico multi-resolutions pour File Comet.
// Reutilise EXACTEMENT le dessin de la comete de main.c (make_comet_icon) :
// 4 points bleus (#1C70F2) tete + trainee qui s'estompe, fond transparent.
//
// A relancer uniquement si le logo change. Produit build\comet.ico.
//   cl /nologo tools\make_ico.c /Fe:build\make_ico.exe && build\make_ico.exe
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

// Dessine la comete dans buf (BGRA premultiplie, top-down, deja a zero = transparent).
static void draw_comet(unsigned char *buf, int sz) {
    int W = sz, H = sz;
    const float R = 28.0f, G = 112.0f, B = 242.0f;   // bleu de marque #1C70F2
    float u = (float)sz / 32.0f;                      // echelle (positions calees sur 32x32)
    struct { float cx, cy, r, a; } dots[4] = {
        { 21.0f * u, 11.0f * u, 6.5f * u, 1.00f },    // tete (haut-droite)
        { 15.0f * u, 16.0f * u, 4.8f * u, 0.55f },    // trainee qui s'estompe vers le bas-gauche
        { 10.0f * u, 21.0f * u, 3.6f * u, 0.33f },
        {  6.0f * u, 25.0f * u, 2.6f * u, 0.18f },
    };
    for (int i = 0; i < 4; i++)
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                float dx = x + 0.5f - dots[i].cx, dy = y + 0.5f - dots[i].cy;
                float cov = dots[i].r - sqrtf(dx * dx + dy * dy);   // >0 a l'interieur
                if (cov <= 0.0f) continue;
                float a = (cov < 1.0f ? cov : 1.0f) * dots[i].a;    // bord adouci (1px)
                unsigned char *p = buf + ((size_t)y * W + x) * 4;
                p[0] = (unsigned char)(B * a + p[0] * (1.0f - a));  // composition "over" premultipliee
                p[1] = (unsigned char)(G * a + p[1] * (1.0f - a));
                p[2] = (unsigned char)(R * a + p[2] * (1.0f - a));
                p[3] = (unsigned char)(a * 255.0f + p[3] * (1.0f - a));
            }
}

#pragma pack(push, 1)
typedef struct { WORD idReserved, idType, idCount; } ICONDIR;
typedef struct {
    BYTE  bWidth, bHeight, bColorCount, bReserved;
    WORD  wPlanes, wBitCount;
    DWORD dwBytesInRes, dwImageOffset;
} ICONDIRENTRY;
#pragma pack(pop)

int main(void) {
    // Tailles courantes seulement (16/32/48). On retire le 256x256 : en BMP non compresse il
    // pesait ~262 Ko a lui seul (~22% de l'exe), pour une vue "tres grandes icones" rare sur un exe.
    int sizes[] = { 16, 32, 48 };
    int N = (int)(sizeof(sizes) / sizeof(sizes[0]));
    unsigned char *imgs[8];
    DWORD imgsz[8];

    for (int k = 0; k < N; k++) {
        int w = sizes[k], h = sizes[k];
        unsigned char *px = (unsigned char *)calloc((size_t)w * h, 4);
        draw_comet(px, w);

        int maskrow = ((w + 31) / 32) * 4;   // ligne du masque AND, alignee sur 32 bits
        DWORD sz = sizeof(BITMAPINFOHEADER) + (DWORD)w * h * 4 + (DWORD)maskrow * h;
        unsigned char *img = (unsigned char *)calloc(sz, 1);

        BITMAPINFOHEADER *bih = (BITMAPINFOHEADER *)img;
        bih->biSize = sizeof(BITMAPINFOHEADER);
        bih->biWidth = w;
        bih->biHeight = h * 2;   // dans un .ico : XOR (couleur) + AND (masque) empiles
        bih->biPlanes = 1;
        bih->biBitCount = 32;
        bih->biCompression = BI_RGB;

        // XOR : DIB bottom-up -> on ecrit les lignes a l'envers. (AND reste a zero = opaque, alpha gere la transparence.)
        unsigned char *xorbits = img + sizeof(BITMAPINFOHEADER);
        for (int y = 0; y < h; y++)
            memcpy(xorbits + (size_t)(h - 1 - y) * w * 4, px + (size_t)y * w * 4, (size_t)w * 4);

        imgs[k] = img;
        imgsz[k] = sz;
        free(px);
    }

    FILE *f = NULL;
    fopen_s(&f, "build\\comet.ico", "wb");
    if (!f) { printf("ERREUR: impossible d'ecrire build\\comet.ico\n"); return 1; }

    ICONDIR dir = { 0, 1, (WORD)N };
    fwrite(&dir, sizeof(dir), 1, f);

    DWORD off = sizeof(ICONDIR) + (DWORD)N * sizeof(ICONDIRENTRY);
    for (int k = 0; k < N; k++) {
        ICONDIRENTRY e;
        memset(&e, 0, sizeof(e));
        e.bWidth  = (BYTE)(sizes[k] >= 256 ? 0 : sizes[k]);   // 0 = 256 dans le format .ico
        e.bHeight = (BYTE)(sizes[k] >= 256 ? 0 : sizes[k]);
        e.wPlanes = 1;
        e.wBitCount = 32;
        e.dwBytesInRes = imgsz[k];
        e.dwImageOffset = off;
        fwrite(&e, sizeof(e), 1, f);
        off += imgsz[k];
    }
    for (int k = 0; k < N; k++) fwrite(imgs[k], imgsz[k], 1, f);

    fclose(f);
    printf("OK -> build\\comet.ico (%d tailles)\n", N);
    return 0;
}
