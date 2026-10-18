// app/videoplay.c -- lecture video par Media Foundation (IMFMediaEngine). Voir videoplay.h.

#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
// winbase.h fait de GetCurrentTime un alias de GetTickCount : la macro d'appel
// IMFMediaEngine_GetCurrentTime deviendrait ->GetTickCount. On la retire avant les en-tetes MF.
#undef GetCurrentTime
#include <initguid.h>
#include <d3d11.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfmediaengine.h>
#include <wincodec.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "videoplay.h"

#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "windowscodecs.lib")

// ============================== Ressources partagees ==============================
// Creees au premier apercu video, gardees ensuite : un peripherique D3D11 coute ~50 ms a
// creer, on ne le paie pas a chaque fichier.

static int  s_mf = 0;                          // 0 = pas essaye, 1 = pret, -1 = indisponible
static IMFMediaEngineClassFactory *s_fac = NULL;
static ID3D11Device        *s_dev = NULL;      // NULL : decodage logiciel
static ID3D11DeviceContext *s_ctx = NULL;
static IMFDXGIDeviceManager *s_mgr = NULL;
static IWICImagingFactory  *s_wic = NULL;      // decodage logiciel : image de destination

static void gpu_init(void) {
    D3D_FEATURE_LEVEL fl[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0,
                               D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };
    // VIDEO_SUPPORT : le decodeur materiel en a besoin. Un peripherique A NOUS, et pas celui du
    // rendu : le moteur l'utilise depuis ses propres fils, ce qui impose de le proteger contre
    // les acces concurrents -- une protection qu'on ne veut pas payer sur chaque appel du rendu.
    if (FAILED(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL,
                                 D3D11_CREATE_DEVICE_VIDEO_SUPPORT | D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                 fl, 4, D3D11_SDK_VERSION, &s_dev, NULL, &s_ctx)))
        return;
    ID3D10Multithread *mt = NULL;
    UINT token = 0;
    int ok = SUCCEEDED(ID3D11Device_QueryInterface(s_dev, &IID_ID3D10Multithread, (void **)&mt));
    if (ok) { ID3D10Multithread_SetMultithreadProtected(mt, TRUE); ID3D10Multithread_Release(mt); }
    ok = ok && SUCCEEDED(MFCreateDXGIDeviceManager(&token, &s_mgr)) &&
         SUCCEEDED(IMFDXGIDeviceManager_ResetDevice(s_mgr, (IUnknown *)s_dev, token));
    if (!ok) {
        if (s_mgr) { IMFDXGIDeviceManager_Release(s_mgr); s_mgr = NULL; }
        ID3D11DeviceContext_Release(s_ctx); s_ctx = NULL;
        ID3D11Device_Release(s_dev); s_dev = NULL;
    }
}

static int mf_init(void) {
    if (s_mf) return s_mf > 0;
    s_mf = -1;
    if (FAILED(MFStartup(MF_VERSION, MFSTARTUP_FULL))) return 0;
    if (FAILED(CoCreateInstance(&CLSID_MFMediaEngineClassFactory, NULL, CLSCTX_INPROC_SERVER,
                                &IID_IMFMediaEngineClassFactory, (void **)&s_fac))) return 0;
    gpu_init();
    if (!s_dev && FAILED(CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                                          &IID_IWICImagingFactory, (void **)&s_wic))) return 0;
    s_mf = 1;
    return 1;
}

// ============================== Fichier source ==============================
// Le fichier reste ouvert TOUT le temps de l'apercu -- des minutes, pas les quelques
// millisecondes d'une image. Le moteur, laisse a lui-meme, l'ouvre sans partage en
// suppression : renommer (F2) ou supprimer la video affichee echouerait alors, "fichier
// utilise". On l'ouvre donc nous-memes avec les TROIS partages et on le lui passe en flux.
// Lecture positionnee (OVERLAPPED) : le moteur lit depuis ses propres fils.

typedef struct {
    IStreamVtbl *lpVtbl;
    volatile LONG ref;
    HANDLE h;
    CRITICAL_SECTION lock;
    ULONGLONG pos, size;
} FileStream;

static HRESULT STDMETHODCALLTYPE fs_qi(IStream *t, REFIID r, void **o) {
    if (IsEqualIID(r, &IID_IUnknown) || IsEqualIID(r, &IID_IStream) || IsEqualIID(r, &IID_ISequentialStream)) {
        *o = t; IStream_AddRef(t); return S_OK;
    }
    *o = NULL; return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE fs_addref(IStream *t) { return (ULONG)InterlockedIncrement(&((FileStream *)t)->ref); }
static ULONG STDMETHODCALLTYPE fs_release(IStream *t) {
    FileStream *s = (FileStream *)t;
    LONG n = InterlockedDecrement(&s->ref);
    if (n == 0) { CloseHandle(s->h); DeleteCriticalSection(&s->lock); free(s); }
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE fs_read(IStream *t, void *buf, ULONG cb, ULONG *got) {
    FileStream *s = (FileStream *)t;
    EnterCriticalSection(&s->lock);
    OVERLAPPED ov;
    memset(&ov, 0, sizeof(ov));
    ov.Offset = (DWORD)s->pos; ov.OffsetHigh = (DWORD)(s->pos >> 32);
    DWORD rd = 0;
    BOOL ok = ReadFile(s->h, buf, cb, &rd, &ov);
    if (!ok && GetLastError() == ERROR_HANDLE_EOF) { ok = TRUE; rd = 0; }
    if (ok) s->pos += rd;
    LeaveCriticalSection(&s->lock);
    if (got) *got = rd;
    return ok ? (rd < cb ? S_FALSE : S_OK) : HRESULT_FROM_WIN32(GetLastError());
}
static HRESULT STDMETHODCALLTYPE fs_write(IStream *t, const void *b, ULONG c, ULONG *w) {
    (void)t; (void)b; (void)c; if (w) *w = 0; return STG_E_ACCESSDENIED;
}
static HRESULT STDMETHODCALLTYPE fs_seek(IStream *t, LARGE_INTEGER d, DWORD origin, ULARGE_INTEGER *np) {
    FileStream *s = (FileStream *)t;
    EnterCriticalSection(&s->lock);
    LONGLONG base = origin == STREAM_SEEK_SET ? 0 : origin == STREAM_SEEK_CUR ? (LONGLONG)s->pos : (LONGLONG)s->size;
    LONGLONG p = base + d.QuadPart;
    HRESULT hr = S_OK;
    if (p < 0) hr = STG_E_INVALIDFUNCTION;
    else s->pos = (ULONGLONG)p;
    if (np) np->QuadPart = s->pos;
    LeaveCriticalSection(&s->lock);
    return hr;
}
static HRESULT STDMETHODCALLTYPE fs_setsize(IStream *t, ULARGE_INTEGER n) { (void)t; (void)n; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE fs_copyto(IStream *t, IStream *d, ULARGE_INTEGER n, ULARGE_INTEGER *r, ULARGE_INTEGER *w) {
    (void)t; (void)d; (void)n; (void)r; (void)w; return E_NOTIMPL;
}
static HRESULT STDMETHODCALLTYPE fs_commit(IStream *t, DWORD f) { (void)t; (void)f; return S_OK; }
static HRESULT STDMETHODCALLTYPE fs_revert(IStream *t) { (void)t; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE fs_lock(IStream *t, ULARGE_INTEGER o, ULARGE_INTEGER c, DWORD k) {
    (void)t; (void)o; (void)c; (void)k; return STG_E_INVALIDFUNCTION;
}
static HRESULT STDMETHODCALLTYPE fs_stat(IStream *t, STATSTG *st, DWORD flag) {
    FileStream *s = (FileStream *)t;
    (void)flag;
    memset(st, 0, sizeof(*st));
    st->type = STGTY_STREAM;
    st->cbSize.QuadPart = s->size;
    st->grfMode = STGM_READ | STGM_SHARE_DENY_NONE;
    return S_OK;   // pwcsName reste NULL : permis, et le moteur a deja l'URL pour le format
}
static HRESULT STDMETHODCALLTYPE fs_clone(IStream *t, IStream **o) { (void)t; *o = NULL; return E_NOTIMPL; }
static IStreamVtbl s_fs_vt = { fs_qi, fs_addref, fs_release, fs_read, fs_write, fs_seek, fs_setsize,
                               fs_copyto, fs_commit, fs_revert, fs_lock, fs_lock, fs_stat, fs_clone };

static IStream *file_stream_open(const wchar_t *path) {
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (h == INVALID_HANDLE_VALUE) return NULL;
    LARGE_INTEGER sz;
    FileStream *s = (FileStream *)calloc(1, sizeof(FileStream));
    if (!s || !GetFileSizeEx(h, &sz)) { CloseHandle(h); free(s); return NULL; }
    s->lpVtbl = &s_fs_vt;
    s->ref = 1;
    s->h = h;
    s->size = (ULONGLONG)sz.QuadPart;
    InitializeCriticalSection(&s->lock);
    return (IStream *)s;
}

// ============================== Notifications ==============================

enum { VF_META = 1, VF_FIRST = 2, VF_SEEKED = 4, VF_ERROR = 8, VF_STATE = 16 };

typedef struct {
    IMFMediaEngineNotifyVtbl *lpVtbl;
    volatile LONG ref;
    volatile LONG flags;        // VF_*, vides par video_state
    HWND hwnd;
    unsigned msg;
} Notify;

static HRESULT STDMETHODCALLTYPE nt_qi(IMFMediaEngineNotify *t, REFIID r, void **o) {
    if (IsEqualIID(r, &IID_IUnknown) || IsEqualIID(r, &IID_IMFMediaEngineNotify)) {
        *o = t; IMFMediaEngineNotify_AddRef(t); return S_OK;
    }
    *o = NULL; return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE nt_addref(IMFMediaEngineNotify *t) { return (ULONG)InterlockedIncrement(&((Notify *)t)->ref); }
static ULONG STDMETHODCALLTYPE nt_release(IMFMediaEngineNotify *t) {
    LONG n = InterlockedDecrement(&((Notify *)t)->ref);
    if (n == 0) free(t);
    return (ULONG)n;
}
// Fil du moteur : ne rien faire d'autre que noter et reveiller. Surtout pas d'appel au moteur
// (interdit depuis ce rappel) ni de travail d'interface.
static HRESULT STDMETHODCALLTYPE nt_event(IMFMediaEngineNotify *t, DWORD ev, DWORD_PTR p1, DWORD p2) {
    Notify *n = (Notify *)t;
    (void)p1; (void)p2;
    LONG f = 0;
    switch (ev) {
        case MF_MEDIA_ENGINE_EVENT_LOADEDMETADATA:  f = VF_META;   break;
        case MF_MEDIA_ENGINE_EVENT_FIRSTFRAMEREADY: f = VF_FIRST;  break;
        case MF_MEDIA_ENGINE_EVENT_SEEKED:          f = VF_SEEKED; break;
        case MF_MEDIA_ENGINE_EVENT_ERROR:           f = VF_ERROR;  break;
        case MF_MEDIA_ENGINE_EVENT_PLAYING:
        case MF_MEDIA_ENGINE_EVENT_PAUSE:
        case MF_MEDIA_ENGINE_EVENT_ENDED:           f = VF_STATE;  break;
        default: return S_OK;   // TIMEUPDATE & co : la lecture redessine deja a chaque image
    }
    InterlockedOr(&n->flags, f);
    if (n->hwnd) PostMessageW(n->hwnd, n->msg, 0, 0);
    return S_OK;
}
static IMFMediaEngineNotifyVtbl s_nt_vt = { nt_qi, nt_addref, nt_release, nt_event };

// ============================== Lecteur ==============================

struct VideoPlay {
    IMFMediaEngine *me;
    Notify *nt;
    int state;
    int audio_only;              // pas d'image : un son
    int w, h;                    // taille d'affichage (0 pour un son)
    int frame_due;               // une image attend d'etre prise
    // Destination de l'image (a la taille demandee par l'appelant).
    int tw, th;
    ID3D11Texture2D *rt, *st;    // GPU : cible du moteur + copie lisible par le processeur
    IWICBitmap *bmp;             // logiciel
    unsigned char *px;
};

VideoPlay *video_open(const wchar_t *path, void *hwnd, unsigned msg) {
    if (!mf_init()) return NULL;
    VideoPlay *v = (VideoPlay *)calloc(1, sizeof(VideoPlay));
    Notify *nt = (Notify *)calloc(1, sizeof(Notify));
    IMFAttributes *at = NULL;
    IStream *fs = NULL;
    IMFByteStream *bs = NULL;
    IMFMediaEngineEx *mex = NULL;
    BSTR url = NULL;
    int ok = 0;
    if (!v || !nt) goto out;
    nt->lpVtbl = &s_nt_vt;
    nt->ref = 1;
    nt->hwnd = (HWND)hwnd;
    nt->msg = msg;
    v->nt = nt;
    if (FAILED(MFCreateAttributes(&at, 3))) goto out;
    IMFAttributes_SetUnknown(at, &MF_MEDIA_ENGINE_CALLBACK, (IUnknown *)nt);
    // Format de sortie : c'est lui qui met le moteur en mode "serveur d'images" (sans fenetre).
    IMFAttributes_SetUINT32(at, &MF_MEDIA_ENGINE_VIDEO_OUTPUT_FORMAT, DXGI_FORMAT_B8G8R8A8_UNORM);
    if (s_mgr) IMFAttributes_SetUnknown(at, &MF_MEDIA_ENGINE_DXGI_MANAGER, (IUnknown *)s_mgr);
    if (FAILED(IMFMediaEngineClassFactory_CreateInstance(s_fac, 0, at, &v->me))) goto out;
    // Chargement complet sans lecture : c'est ce qui produit la PREMIERE image, montree avant
    // que l'utilisateur ait lance quoi que ce soit.
    IMFMediaEngine_SetPreload(v->me, MF_MEDIA_ENGINE_PRELOAD_AUTOMATIC);
    url = SysAllocString(path);   // sert au moteur a reconnaitre le format (extension)
    fs = file_stream_open(path);
    if (!url || !fs || FAILED(MFCreateMFByteStreamOnStream(fs, &bs)) ||
        FAILED(IMFMediaEngine_QueryInterface(v->me, &IID_IMFMediaEngineEx, (void **)&mex)) ||
        FAILED(IMFMediaEngineEx_SetSourceFromByteStream(mex, bs, url)))
        goto out;
    ok = 1;
out:
    if (mex) IMFMediaEngineEx_Release(mex);
    if (bs)  IMFByteStream_Release(bs);
    if (fs)  IStream_Release(fs);
    if (url) SysFreeString(url);
    if (at)  IMFAttributes_Release(at);
    if (!ok) {
        if (v) { v->nt = NULL; video_close(v); }
        if (nt) IMFMediaEngineNotify_Release((IMFMediaEngineNotify *)nt);
        return NULL;
    }
    return v;
}

static void drop_target(VideoPlay *v) {
    if (v->rt)  { ID3D11Texture2D_Release(v->rt); v->rt = NULL; }
    if (v->st)  { ID3D11Texture2D_Release(v->st); v->st = NULL; }
    if (v->bmp) { IWICBitmap_Release(v->bmp); v->bmp = NULL; }
    free(v->px); v->px = NULL;
    v->tw = v->th = 0;
}

void video_close(VideoPlay *v) {
    if (!v) return;
    if (v->me) {
        IMFMediaEngine_Shutdown(v->me);   // arrete le son tout de suite, et les evenements
        IMFMediaEngine_Release(v->me);
    }
    drop_target(v);
    if (v->nt) IMFMediaEngineNotify_Release((IMFMediaEngineNotify *)v->nt);
    free(v);
}

int video_state(VideoPlay *v) {
    if (!v) return VID_ERROR;
    LONG f = InterlockedExchange(&v->nt->flags, 0);
    if (f & VF_ERROR) v->state = VID_ERROR;
    if (v->state == VID_ERROR) return v->state;
    if (f & VF_META) {
        DWORD vw = 0, vh = 0, ax = 0, ay = 0;
        if (!IMFMediaEngine_HasVideo(v->me) ||
            FAILED(IMFMediaEngine_GetNativeVideoSize(v->me, &vw, &vh)) || vw == 0 || vh == 0) {
            // Pas d'image : un son se lit tout de meme ; un fichier ni image ni son, non.
            if (IMFMediaEngine_HasAudio(v->me)) { v->audio_only = 1; v->state = VID_READY; }
            else v->state = VID_ERROR;
            return v->state;
        }
        v->w = (int)vw; v->h = (int)vh;
        // Proportions d'IMAGE : une video anamorphique (pixels non carres) s'affiche plus large
        // que ses pixels. On garde la hauteur et on corrige la largeur.
        if (SUCCEEDED(IMFMediaEngine_GetVideoAspectRatio(v->me, &ax, &ay)) && ax > 0 && ay > 0) {
            int dw = (int)((double)vh * ax / ay + 0.5);
            if (dw > 0) v->w = dw;
        }
        v->state = VID_READY;
    }
    if (f & (VF_FIRST | VF_SEEKED)) v->frame_due = 1;
    return v->state;
}

int video_size(VideoPlay *v, int *w, int *h) {
    *w = v ? v->w : 0; *h = v ? v->h : 0;
    return v && v->w > 0;
}

int video_has_audio(VideoPlay *v) { return v && v->me && IMFMediaEngine_HasAudio(v->me); }
int video_is_audio(VideoPlay *v)  { return v && v->audio_only; }
int video_ready(VideoPlay *v)     { return v && v->state == VID_READY; }

int video_frame_due(VideoPlay *v) {
    if (!v || v->state != VID_READY || v->audio_only) return 0;
    if (!v->frame_due) {
        LONGLONG pts = 0;
        if (IMFMediaEngine_OnVideoStreamTick(v->me, &pts) == S_OK) v->frame_due = 1;
    }
    return v->frame_due;
}

static int ensure_target(VideoPlay *v, int w, int h) {
    if (v->tw == w && v->th == h && v->px) return 1;
    drop_target(v);
    v->px = (unsigned char *)malloc((size_t)w * (size_t)h * 4);
    if (!v->px) return 0;
    if (s_dev) {
        D3D11_TEXTURE2D_DESC td;
        memset(&td, 0, sizeof(td));
        td.Width = (UINT)w; td.Height = (UINT)h; td.MipLevels = 1; td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM; td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_RENDER_TARGET;
        if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, &v->rt))) { drop_target(v); return 0; }
        td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, &v->st))) { drop_target(v); return 0; }
    } else if (FAILED(IWICImagingFactory_CreateBitmap(s_wic, (UINT)w, (UINT)h, &GUID_WICPixelFormat32bppBGRA,
                                                      WICBitmapCacheOnLoad, &v->bmp))) {
        drop_target(v);
        return 0;
    }
    v->tw = w; v->th = h;
    return 1;
}

const unsigned char *video_grab(VideoPlay *v, int w, int h) {
    if (!v || v->state != VID_READY || w <= 0 || h <= 0 || !ensure_target(v, w, h)) return NULL;
    v->frame_due = 0;
    RECT dst = { 0, 0, w, h };
    MFARGB border = { 0, 0, 0, 255 };
    size_t row = (size_t)w * 4;
    if (v->rt) {
        // Le moteur rend dans la texture GPU (mise a l'echelle comprise : on demande la taille
        // AFFICHEE, pas celle du fichier -- quatre fois moins de pixels a relire pour une video
        // 1080p montree dans un panneau de 960 px) ; la copie de transit la ramene en memoire.
        if (FAILED(IMFMediaEngine_TransferVideoFrame(v->me, (IUnknown *)v->rt, NULL, &dst, &border))) return NULL;
        ID3D11DeviceContext_CopyResource(s_ctx, (ID3D11Resource *)v->st, (ID3D11Resource *)v->rt);
        D3D11_MAPPED_SUBRESOURCE ms;
        if (FAILED(ID3D11DeviceContext_Map(s_ctx, (ID3D11Resource *)v->st, 0, D3D11_MAP_READ, 0, &ms))) return NULL;
        for (int y = 0; y < h; y++)
            memcpy(v->px + (size_t)y * row, (const unsigned char *)ms.pData + (size_t)y * ms.RowPitch, row);
        ID3D11DeviceContext_Unmap(s_ctx, (ID3D11Resource *)v->st, 0);
    } else {
        if (FAILED(IMFMediaEngine_TransferVideoFrame(v->me, (IUnknown *)v->bmp, NULL, &dst, &border))) return NULL;
        WICRect r = { 0, 0, w, h };
        IWICBitmapLock *lk = NULL;
        UINT stride = 0, sz = 0;
        BYTE *p = NULL;
        if (FAILED(IWICBitmap_Lock(v->bmp, &r, WICBitmapLockRead, &lk))) return NULL;
        if (SUCCEEDED(IWICBitmapLock_GetStride(lk, &stride)) && SUCCEEDED(IWICBitmapLock_GetDataPointer(lk, &sz, &p)))
            for (int y = 0; y < h; y++) memcpy(v->px + (size_t)y * row, p + (size_t)y * stride, row);
        IWICBitmapLock_Release(lk);
    }
    // Opaque garanti : selon le chemin, l'alpha sort a 0 ou a 255, et l'apercu le dessinerait
    // par-dessus son damier de transparence.
    for (size_t i = 3, n = (size_t)w * (size_t)h * 4; i < n; i += 4) v->px[i] = 255;
    return v->px;
}

void video_play(VideoPlay *v)  { if (v && v->me && v->state == VID_READY) IMFMediaEngine_Play(v->me); }
void video_pause(VideoPlay *v) { if (v && v->me && v->state == VID_READY) IMFMediaEngine_Pause(v->me); }
int  video_playing(VideoPlay *v) {
    return v && v->me && v->state == VID_READY && !IMFMediaEngine_IsPaused(v->me) && !IMFMediaEngine_IsEnded(v->me);
}
int  video_ended(VideoPlay *v) { return v && v->me && v->state == VID_READY && IMFMediaEngine_IsEnded(v->me); }

double video_time(VideoPlay *v) {
    if (!v || !v->me || v->state != VID_READY) return 0.0;
    double t = IMFMediaEngine_GetCurrentTime(v->me);
    return isfinite(t) && t > 0.0 ? t : 0.0;
}
double video_duration(VideoPlay *v) {
    if (!v || !v->me || v->state != VID_READY) return 0.0;
    double d = IMFMediaEngine_GetDuration(v->me);
    return isfinite(d) && d > 0.0 ? d : 0.0;   // NaN tant qu'inconnue, infini pour un flux
}

void video_seek(VideoPlay *v, double t, int fast) {
    if (!v || !v->me || v->state != VID_READY) return;
    if (t < 0.0) t = 0.0;
    IMFMediaEngineEx *mex = NULL;
    if (fast && SUCCEEDED(IMFMediaEngine_QueryInterface(v->me, &IID_IMFMediaEngineEx, (void **)&mex))) {
        IMFMediaEngineEx_SetCurrentTimeEx(mex, t, MF_MEDIA_ENGINE_SEEK_MODE_APPROXIMATE);
        IMFMediaEngineEx_Release(mex);
    } else {
        IMFMediaEngine_SetCurrentTime(v->me, t);
    }
}

void video_set_muted(VideoPlay *v, int muted) {
    if (v && v->me) IMFMediaEngine_SetMuted(v->me, muted ? TRUE : FALSE);
}

void video_set_volume(VideoPlay *v, double gain) {
    if (!v || !v->me) return;
    if (gain < 0.0) gain = 0.0;
    if (gain > 1.0) gain = 1.0;
    IMFMediaEngine_SetVolume(v->me, gain);
}
