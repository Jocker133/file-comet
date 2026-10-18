// app/animimg.c -- lecture des images animees (GIF, WebP) dans un fil a part. Voir animimg.h.
//
// Partage du travail : WIC decode UNE image isolee (un morceau de GIF, une image WebP
// reconstituee en fichier fixe), animframes.c decide ou la poser et quoi effacer apres.
//
// Echange avec l'interface : UN tampon de sortie. Le fil y depose une image, puis compose la
// suivante dans sa propre toile pendant que l'interface affiche ; il ne recopie dans le tampon
// qu'une fois celui-ci rendu (animimg_release). Une image d'avance suffit : au-dela, on
// paierait de la memoire pour des images que l'utilisateur ne verra peut-etre jamais -- il
// change de fichier en moyenne bien avant la fin d'une animation.

#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <initguid.h>
#include <wincodec.h>
#include <stdlib.h>
#include <string.h>

#include "animimg.h"
#include "animframes.h"

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

// Toile maximale : la meme borne que l'apercu d'une image fixe (64 Mo par tampon). Au-dela,
// l'image passe par le chemin ordinaire, qui la reduit -- et montre sa premiere image.
#define ANIM_MAX_SIDE   4096
// Un WebP anime est lu en entier en memoire (ses images sont reparties dans tout le fichier).
#define ANIM_WEBP_MAX   (256u * 1024u * 1024u)
// Attente de la premiere image a l'ouverture : celle d'un decodage ordinaire, qui se fait lui
// aussi sur le fil d'interface. Au-dela, on renonce a l'animation plutot que de figer.
#define ANIM_FIRST_MS   1500

enum { KIND_GIF = 1, KIND_WEBP = 2 };

struct AnimImg {
    volatile LONG ref;                 // l'interface + le fil
    CRITICAL_SECTION lock;
    CONDITION_VARIABLE cv;
    HANDLE first;                      // signale : premiere image prete, ou echec
    wchar_t path[1024];
    int rot, start;
    HWND hwnd;
    unsigned msg;

    // Poses par le fil AVANT de signaler `first`, lus ensuite par l'interface.
    int failed;
    int nframes, loops;
    int ow, oh;                        // taille des pixels rendus (apres rotation)

    // Echange, sous `lock` (abandoned est aussi relu sans verrou par le fil, entre deux images).
    volatile int abandoned;
    int seek;                          // -1 = rien demande
    int out_ready, out_index, out_delay;
    int ui_waiting;                    // l'interface a trouve le tampon vide : la reveiller
    unsigned char *out;
};

static void anim_unref(AnimImg *a) {
    if (InterlockedDecrement(&a->ref) != 0) return;
    DeleteCriticalSection(&a->lock);
    CloseHandle(a->first);
    free(a->out);
    free(a);
}

// ============================== Sources ==============================

typedef struct {
    int x, y, w, h, delay, disp, mode;   // disp : 0/1 laisser, 2 effacer, 3 restaurer
} FrameInfo;

typedef struct {
    int kind;
    IWICImagingFactory *wic;
    IWICBitmapDecoder  *gif;           // KIND_GIF
    unsigned char *file; size_t flen;  // KIND_WEBP : fichier complet
    WebpFrame *wf;
    unsigned char *still; size_t still_cap;
    int cw, ch, nframes, loops;
    FrameInfo *info;                   // rempli au fil de la composition
    unsigned char *px; size_t px_cap;  // pixels de l'image isolee en cours
} Src;

static int meta_u2(IWICMetadataQueryReader *qr, const wchar_t *name, int def) {
    PROPVARIANT pv; PropVariantInit(&pv);
    int v = def;
    if (SUCCEEDED(IWICMetadataQueryReader_GetMetadataByName(qr, name, &pv))) {
        if (pv.vt == VT_UI2) v = pv.uiVal;
        else if (pv.vt == VT_UI1) v = pv.bVal;
    }
    PropVariantClear(&pv);
    return v;
}

// Nombre de tours d'un GIF : bloc d'application "NETSCAPE2.0", donnees {3, 1, lo, hi}.
// SANS ce bloc, le GIF ne se joue qu'une fois -- c'est ce que font les navigateurs, et les
// fichiers faits pour tourner en boucle le portent tous.
static int gif_loops(IWICBitmapDecoder *dec) {
    IWICMetadataQueryReader *qr = NULL;
    if (FAILED(IWICBitmapDecoder_GetMetadataQueryReader(dec, &qr)) || !qr) return 1;
    int loops = 1;
    PROPVARIANT pv; PropVariantInit(&pv);
    if (SUCCEEDED(IWICMetadataQueryReader_GetMetadataByName(qr, L"/appext/Application", &pv)) &&
        pv.vt == (VT_UI1 | VT_VECTOR) && pv.caub.cElems == 11 &&
        (memcmp(pv.caub.pElems, "NETSCAPE2.0", 11) == 0 || memcmp(pv.caub.pElems, "ANIMEXTS1.0", 11) == 0)) {
        PropVariantClear(&pv);
        if (SUCCEEDED(IWICMetadataQueryReader_GetMetadataByName(qr, L"/appext/Data", &pv)) &&
            pv.vt == (VT_UI1 | VT_VECTOR) && pv.caub.cElems >= 4 &&
            pv.caub.pElems[0] >= 3 && pv.caub.pElems[1] == 1)
            loops = pv.caub.pElems[2] | (pv.caub.pElems[3] << 8);
    }
    PropVariantClear(&pv);
    IWICMetadataQueryReader_Release(qr);
    return loops;
}

static int src_open(Src *s, const wchar_t *path) {
    // Le contenu decide, pas l'extension : un ".gif" qui est un PNG (cela arrive, les sites
    // renomment) passe par le chemin ordinaire.
    unsigned char magic[16] = { 0 };
    DWORD got = 0;
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    ReadFile(h, magic, sizeof(magic), &got, NULL);

    if (got >= 6 && (memcmp(magic, "GIF87a", 6) == 0 || memcmp(magic, "GIF89a", 6) == 0)) {
        CloseHandle(h);
        UINT n = 0;
        if (FAILED(IWICImagingFactory_CreateDecoderFromFilename(s->wic, path, NULL, GENERIC_READ,
                                                                WICDecodeMetadataCacheOnDemand, &s->gif)) ||
            FAILED(IWICBitmapDecoder_GetFrameCount(s->gif, &n)) || n < 2) return 0;
        s->kind = KIND_GIF;
        s->nframes = (int)n;
        s->loops = gif_loops(s->gif);
        IWICMetadataQueryReader *qr = NULL;
        if (SUCCEEDED(IWICBitmapDecoder_GetMetadataQueryReader(s->gif, &qr)) && qr) {
            s->cw = meta_u2(qr, L"/logscrdesc/Width", 0);
            s->ch = meta_u2(qr, L"/logscrdesc/Height", 0);
            IWICMetadataQueryReader_Release(qr);
        }
        if (s->cw <= 0 || s->ch <= 0) {   // ecran logique absent : la premiere image fait la toile
            IWICBitmapFrameDecode *f = NULL;
            UINT w = 0, hh = 0;
            if (SUCCEEDED(IWICBitmapDecoder_GetFrame(s->gif, 0, &f))) {
                IWICBitmapFrameDecode_GetSize(f, &w, &hh);
                IWICBitmapFrameDecode_Release(f);
            }
            s->cw = (int)w; s->ch = (int)hh;
        }
    } else if (got >= 12 && memcmp(magic, "RIFF", 4) == 0 && memcmp(magic + 8, "WEBP", 4) == 0) {
        LARGE_INTEGER sz;
        if (!GetFileSizeEx(h, &sz) || sz.QuadPart < 12 || (unsigned long long)sz.QuadPart > ANIM_WEBP_MAX) {
            CloseHandle(h); return 0;
        }
        s->flen = (size_t)sz.QuadPart;
        s->file = (unsigned char *)malloc(s->flen);
        LARGE_INTEGER zero = { 0 };
        DWORD rd = 0;
        int ok = s->file && SetFilePointerEx(h, zero, NULL, FILE_BEGIN) &&
                 ReadFile(h, s->file, (DWORD)s->flen, &rd, NULL) && rd == s->flen;
        CloseHandle(h);
        if (!ok) return 0;
        WebpAnim wa;
        int n = webp_anim_parse(s->file, s->flen, &wa, NULL, 0);
        if (n < 2) return 0;
        s->wf = (WebpFrame *)calloc((size_t)n, sizeof(WebpFrame));
        if (!s->wf) return 0;
        webp_anim_parse(s->file, s->flen, &wa, s->wf, n);
        s->kind = KIND_WEBP;
        s->nframes = n;
        s->loops = wa.loops;
        s->cw = wa.w; s->ch = wa.h;
    } else {
        CloseHandle(h);
        return 0;
    }
    if (s->cw <= 0 || s->ch <= 0 || s->cw > ANIM_MAX_SIDE || s->ch > ANIM_MAX_SIDE) return 0;
    s->info = (FrameInfo *)calloc((size_t)s->nframes, sizeof(FrameInfo));
    return s->info != NULL;
}

static void src_close(Src *s) {
    if (s->gif) IWICBitmapDecoder_Release(s->gif);
    free(s->file); free(s->wf); free(s->still); free(s->info); free(s->px);
}

// Convertit une image decodee en BGRA dans s->px. Renvoie 1 et sa taille.
static int grab_pixels(Src *s, IWICBitmapSource *src, int *w, int *h) {
    UINT uw = 0, uh = 0;
    IWICBitmapSource *conv = NULL;
    IWICBitmapSource_GetSize(src, &uw, &uh);
    if (uw == 0 || uh == 0 || uw > ANIM_MAX_SIDE || uh > ANIM_MAX_SIDE) return 0;
    size_t need = (size_t)uw * uh * 4;
    if (need > s->px_cap) {
        unsigned char *np = (unsigned char *)realloc(s->px, need);
        if (!np) return 0;
        s->px = np; s->px_cap = need;
    }
    int ok = SUCCEEDED(WICConvertBitmapSource(&GUID_WICPixelFormat32bppBGRA, src, &conv)) &&
             SUCCEEDED(IWICBitmapSource_CopyPixels(conv, NULL, uw * 4, (UINT)need, s->px));
    if (conv) IWICBitmapSource_Release(conv);
    *w = (int)uw; *h = (int)uh;
    return ok;
}

// Decode l'image `i` dans s->px et remplit s->info[i]. 0 si elle est illisible (l'animation
// continue : on garde la toile telle quelle pendant la duree par defaut).
static int src_decode(Src *s, int i) {
    FrameInfo *fi = &s->info[i];
    fi->delay = 100; fi->disp = 0; fi->mode = ANIM_PUT_GIF;
    fi->x = fi->y = fi->w = fi->h = 0;
    int ok = 0;
    if (s->kind == KIND_GIF) {
        IWICBitmapFrameDecode *f = NULL;
        if (FAILED(IWICBitmapDecoder_GetFrame(s->gif, (UINT)i, &f))) return 0;
        IWICMetadataQueryReader *qr = NULL;
        if (SUCCEEDED(IWICBitmapFrameDecode_GetMetadataQueryReader(f, &qr)) && qr) {
            fi->x     = meta_u2(qr, L"/imgdesc/Left", 0);
            fi->y     = meta_u2(qr, L"/imgdesc/Top", 0);
            fi->delay = anim_delay_ms(meta_u2(qr, L"/grctlext/Delay", 0) * 10);
            fi->disp  = meta_u2(qr, L"/grctlext/Disposal", 0);
            IWICMetadataQueryReader_Release(qr);
        }
        ok = grab_pixels(s, (IWICBitmapSource *)f, &fi->w, &fi->h);
        IWICBitmapFrameDecode_Release(f);
    } else {
        const WebpFrame *wf = &s->wf[i];
        fi->x = wf->x; fi->y = wf->y; fi->w = wf->w; fi->h = wf->h;
        fi->delay = anim_delay_ms(wf->dur_ms);
        fi->disp  = wf->dispose ? 2 : 0;
        fi->mode  = wf->blend ? ANIM_PUT_BLEND : ANIM_PUT_COPY;
        size_t need = wf->len + 64;
        if (need > s->still_cap) {
            unsigned char *nb = (unsigned char *)realloc(s->still, need);
            if (!nb) return 0;
            s->still = nb; s->still_cap = need;
        }
        size_t n = webp_frame_still(s->file, s->flen, wf, s->still, s->still_cap);
        IWICStream *st = NULL;
        IWICBitmapDecoder *dec = NULL;
        IWICBitmapFrameDecode *f = NULL;
        int w = 0, h = 0;
        // Decodeur WebP designe directement : CreateDecoderFromStream sonderait tous les codecs
        // installes a CHAQUE image pour reconnaitre un format qu'on connait deja.
        if (n && SUCCEEDED(IWICImagingFactory_CreateStream(s->wic, &st)) &&
            SUCCEEDED(IWICStream_InitializeFromMemory(st, s->still, (DWORD)n)) &&
            SUCCEEDED(IWICImagingFactory_CreateDecoder(s->wic, &GUID_ContainerFormatWebp, NULL, &dec)) &&
            SUCCEEDED(IWICBitmapDecoder_Initialize(dec, (IStream *)st, WICDecodeMetadataCacheOnDemand)) &&
            SUCCEEDED(IWICBitmapDecoder_GetFrame(dec, 0, &f)))
            ok = grab_pixels(s, (IWICBitmapSource *)f, &w, &h);
        if (f)   IWICBitmapFrameDecode_Release(f);
        if (dec) IWICBitmapDecoder_Release(dec);
        if (st)  IWICStream_Release(st);
        if (ok) { fi->w = w; fi->h = h; }   // le flux fait foi sur l'en-tete du bloc
    }
    return ok;
}

// ============================== Fil ==============================

static DWORD WINAPI anim_thread(LPVOID param) {
    AnimImg *a = (AnimImg *)param;
    HRESULT co = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    Src s;
    memset(&s, 0, sizeof(s));
    unsigned char *canvas = NULL, *saved = NULL;
    int ok = SUCCEEDED(CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                                        &IID_IWICImagingFactory, (void **)&s.wic)) &&
             src_open(&s, a->path);
    if (ok) {
        size_t csz = (size_t)s.cw * (size_t)s.ch * 4;
        canvas = (unsigned char *)calloc(1, csz);
        saved  = (unsigned char *)malloc(csz);
        a->out = (unsigned char *)malloc(csz);
        ok = canvas && saved && a->out;
    }
    if (!ok) {
        a->failed = 1;
        SetEvent(a->first);
        goto done;
    }
    a->nframes = s.nframes;
    a->loops   = s.loops;
    a->ow = (a->rot & 1) ? s.ch : s.cw;
    a->oh = (a->rot & 1) ? s.cw : s.ch;

    int last = -1;                     // derniere image composee sur la toile (-1 : toile vierge)
    int target = a->start;
    if (target < 0 || target >= s.nframes) target = 0;
    int first_sent = 0;
    for (;;) {
        // --- Composer jusqu'a `target` -----------------------------------------------------
        // Chaque image depend de TOUTES les precedentes (ce qui a ete laisse, efface,
        // restaure) : revenir en arriere, c'est repartir de la premiere.
        if (target < last) {
            memset(canvas, 0, (size_t)s.cw * (size_t)s.ch * 4);
            last = -1;
        }
        while (last < target) {
            int i = last + 1;
            if (i > 0) {                   // ce que l'image PRECEDENTE demandait apres elle
                const FrameInfo *p = &s.info[i - 1];
                if (p->disp == 2)      anim_clear_rect(canvas, s.cw, s.ch, p->x, p->y, p->w, p->h);
                else if (p->disp == 3) memcpy(canvas, saved, (size_t)s.cw * (size_t)s.ch * 4);
            }
            int good = src_decode(&s, i);
            if (s.info[i].disp == 3) memcpy(saved, canvas, (size_t)s.cw * (size_t)s.ch * 4);
            if (good) anim_put(canvas, s.cw, s.ch, s.px, s.info[i].x, s.info[i].y,
                               s.info[i].w, s.info[i].h, s.info[i].mode);
            last = i;
            if (a->abandoned) goto done;   // lecture sans verrou : au pire une image de trop
        }

        // --- Attendre que le tampon de sortie soit libre ------------------------------------
        EnterCriticalSection(&a->lock);
        while (!a->abandoned && a->out_ready && a->seek < 0)
            SleepConditionVariableCS(&a->cv, &a->lock, INFINITE);
        if (a->abandoned) { LeaveCriticalSection(&a->lock); goto done; }
        if (a->seek >= 0) {
            target = a->seek < s.nframes ? a->seek : s.nframes - 1;
            a->seek = -1;
            LeaveCriticalSection(&a->lock);
            continue;
        }
        LeaveCriticalSection(&a->lock);

        // Hors verrou : l'interface ne lit pas le tampon tant que out_ready vaut 0.
        anim_rotate(canvas, s.cw, s.ch, a->rot, a->out);

        EnterCriticalSection(&a->lock);
        int wake = 0;
        if (a->seek >= 0) {                // demande arrivee pendant la copie : la servir
            target = a->seek < s.nframes ? a->seek : s.nframes - 1;
            a->seek = -1;
            LeaveCriticalSection(&a->lock);
            continue;
        }
        a->out_ready = 1;
        a->out_index = last;
        a->out_delay = s.info[last].delay;
        wake = a->ui_waiting;
        a->ui_waiting = 0;
        LeaveCriticalSection(&a->lock);
        if (!first_sent) { first_sent = 1; SetEvent(a->first); }
        else if (wake && a->hwnd) PostMessageW(a->hwnd, a->msg, 0, 0);

        target = last + 1 < s.nframes ? last + 1 : 0;
    }

done:
    free(canvas); free(saved);
    src_close(&s);
    if (s.wic) IWICImagingFactory_Release(s.wic);
    if (SUCCEEDED(co)) CoUninitialize();
    anim_unref(a);
    return 0;
}

// ============================== Interface ==============================

AnimImg *animimg_open(const wchar_t *path, int rot, int start, void *hwnd, unsigned msg) {
    AnimImg *a = (AnimImg *)calloc(1, sizeof(AnimImg));
    if (!a) return NULL;
    a->first = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!a->first) { free(a); return NULL; }
    InitializeCriticalSection(&a->lock);
    InitializeConditionVariable(&a->cv);
    wcsncpy_s(a->path, 1024, path, _TRUNCATE);
    a->rot = rot & 3;
    a->start = start;
    a->hwnd = (HWND)hwnd;
    a->msg = msg;
    a->seek = -1;
    a->ref = 2;
    HANDLE th = CreateThread(NULL, 0, anim_thread, a, 0, NULL);
    if (!th) { a->ref = 1; anim_unref(a); return NULL; }
    SetThreadPriority(th, THREAD_PRIORITY_BELOW_NORMAL);
    CloseHandle(th);
    if (WaitForSingleObject(a->first, ANIM_FIRST_MS) != WAIT_OBJECT_0 || a->failed) {
        animimg_close(a);
        return NULL;
    }
    return a;
}

void animimg_close(AnimImg *a) {
    if (!a) return;
    EnterCriticalSection(&a->lock);
    a->abandoned = 1;
    WakeAllConditionVariable(&a->cv);
    LeaveCriticalSection(&a->lock);
    anim_unref(a);
}

int animimg_frames(const AnimImg *a) { return a ? a->nframes : 0; }
int animimg_loops(const AnimImg *a)  { return a ? a->loops : 0; }
void animimg_size(const AnimImg *a, int *w, int *h) { *w = a ? a->ow : 0; *h = a ? a->oh : 0; }

const unsigned char *animimg_take(AnimImg *a, int *index, int *delay_ms) {
    const unsigned char *r = NULL;
    EnterCriticalSection(&a->lock);
    if (a->out_ready && a->seek < 0) {
        r = a->out;
        *index = a->out_index;
        *delay_ms = a->out_delay;
    } else {
        a->ui_waiting = 1;
    }
    LeaveCriticalSection(&a->lock);
    return r;
}

void animimg_release(AnimImg *a) {
    EnterCriticalSection(&a->lock);
    a->out_ready = 0;
    WakeAllConditionVariable(&a->cv);
    LeaveCriticalSection(&a->lock);
}

void animimg_seek(AnimImg *a, int index) {
    EnterCriticalSection(&a->lock);
    a->seek = index;
    a->out_ready = 0;
    WakeAllConditionVariable(&a->cv);
    LeaveCriticalSection(&a->lock);
}
