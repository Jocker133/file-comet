// Generateur d'icone .ico multi-resolutions pour File Comet : le logo de ui/comet_logo.h (le
// meme dessin que l'icone de la fenetre), fond transparent.
//
// A relancer uniquement si le logo change. Produit build\comet.ico.
//   cl /nologo tools\make_ico.c /Fe:build\make_ico.exe && build\make_ico.exe
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include "../ui/comet_logo.h"

#pragma pack(push, 1)
typedef struct { WORD idReserved, idType, idCount; } ICONDIR;
typedef struct {
    BYTE  bWidth, bHeight, bColorCount, bReserved;
    WORD  wPlanes, wBitCount;
    DWORD dwBytesInRes, dwImageOffset;
} ICONDIRENTRY;
#pragma pack(pop)

int main(void) {
    // Une image par taille que Windows demande vraiment, pour qu'il n'ait jamais a reduire : 16 et
    // 20 (petites icones a 100 / 125 %), 24 (barre des taches a 100 %), 32, 40, 48 et 64 (grandes
    // icones de l'Explorateur). Pas de 256 : en BMP non compresse il pesait ~262 Ko a lui seul
    // (~22 % de l'exe), pour une vue "tres grandes icones" rare sur un exe.
    int sizes[] = { 16, 20, 24, 32, 40, 48, 64 };
    int N = (int)(sizeof(sizes) / sizeof(sizes[0]));
    unsigned char *imgs[8];
    DWORD imgsz[8];

    for (int k = 0; k < N; k++) {
        int w = sizes[k], h = sizes[k];
        unsigned char *px = (unsigned char *)calloc((size_t)w * h, 4);
        comet_logo_raster(px, w);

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
