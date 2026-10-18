// app/mediacover.c -- pochette d'un fichier audio, par le shell. Voir mediacover.h.
//
// SIIGBF_THUMBNAILONLY : une VRAIE image ou rien. Sans ce drapeau, le shell repondrait avec
// l'icone du type pour un fichier sans pochette, et l'apercu montrerait une note de musique
// pixelisee a la place de la grande icone nette qu'il sait dessiner lui-meme.

#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shobjidl.h>
#include <stdlib.h>
#include <string.h>

#include "mediacover.h"

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "gdi32.lib")

struct MediaCover {
    volatile LONG ref;            // l'interface + le fil
    volatile LONG state;          // 0 en cours, 1 prete, -1 aucune
    wchar_t path[1024];
    int size;
    HWND hwnd;
    unsigned msg;
    unsigned char *px;
    int w, h;
};

static void cover_unref(MediaCover *c) {
    if (InterlockedDecrement(&c->ref) != 0) return;
    free(c->px);
    free(c);
}

// HBITMAP -> BGRA serre, de haut en bas.
static int bitmap_pixels(HBITMAP hb, MediaCover *c) {
    BITMAP bm;
    if (!GetObjectW(hb, sizeof(bm), &bm) || bm.bmWidth <= 0 || bm.bmHeight == 0) return 0;
    int w = bm.bmWidth, h = bm.bmHeight < 0 ? -bm.bmHeight : bm.bmHeight;
    unsigned char *px = (unsigned char *)malloc((size_t)w * (size_t)h * 4);
    if (!px) return 0;
    BITMAPINFO bi;
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;               // negatif : lignes de haut en bas
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    HDC dc = GetDC(NULL);
    int got = GetDIBits(dc, hb, 0, (UINT)h, px, &bi, DIB_RGB_COLORS);
    ReleaseDC(NULL, dc);
    if (got != h) { free(px); return 0; }
    // Une pochette est opaque, mais le canal alpha sort souvent a ZERO de ce chemin (bitmap
    // 32 bits sans transparence) : l'apercu la dessinerait alors invisible sur son damier.
    size_t n = (size_t)w * (size_t)h * 4, i;
    for (i = 3; i < n; i += 4) if (px[i]) break;
    if (i >= n) for (i = 3; i < n; i += 4) px[i] = 255;
    c->px = px; c->w = w; c->h = h;
    return 1;
}

static DWORD WINAPI cover_thread(LPVOID param) {
    MediaCover *c = (MediaCover *)param;
    HRESULT co = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);   // le shell veut un STA
    IShellItemImageFactory *f = NULL;
    HBITMAP hb = NULL;
    int ok = 0;
    if (SUCCEEDED(SHCreateItemFromParsingName(c->path, NULL, &IID_IShellItemImageFactory, (void **)&f))) {
        SIZE sz = { c->size, c->size };
        if (SUCCEEDED(IShellItemImageFactory_GetImage(f, sz, SIIGBF_THUMBNAILONLY, &hb)) && hb)
            ok = bitmap_pixels(hb, c);
        if (hb) DeleteObject(hb);
        IShellItemImageFactory_Release(f);
    }
    if (SUCCEEDED(co)) CoUninitialize();
    InterlockedExchange(&c->state, ok ? 1 : -1);
    if (c->hwnd) PostMessageW(c->hwnd, c->msg, 0, 0);
    cover_unref(c);
    return 0;
}

MediaCover *cover_request(const wchar_t *path, int size, void *hwnd, unsigned msg) {
    MediaCover *c = (MediaCover *)calloc(1, sizeof(MediaCover));
    if (!c) return NULL;
    wcsncpy_s(c->path, 1024, path, _TRUNCATE);
    c->size = size;
    c->hwnd = (HWND)hwnd;
    c->msg = msg;
    c->ref = 2;
    HANDLE th = CreateThread(NULL, 0, cover_thread, c, 0, NULL);
    if (!th) { free(c); return NULL; }
    SetThreadPriority(th, THREAD_PRIORITY_BELOW_NORMAL);
    CloseHandle(th);
    return c;
}

int cover_take(MediaCover *c, const unsigned char **px, int *w, int *h) {
    if (!c) return -1;
    LONG s = InterlockedCompareExchange(&c->state, 0, 0);
    if (s == 1) { *px = c->px; *w = c->w; *h = c->h; }
    return (int)s;
}

void cover_close(MediaCover *c) { if (c) cover_unref(c); }
