// app/pdfview.cpp — rendu de PDF via Windows.Data.Pdf (le moteur PDF integre a Windows).
// Voir pdfview.h pour le contrat. Toute l'operation (charger le document, rendre la page
// en PNG dans un flux memoire, decoder en BGRA via WIC) s'execute sur un THREAD MTA :
// les operations WinRT sont asynchrones, et les attendre en bloquant sur notre thread UI
// (STA) sans pomper les messages serait un interblocage. Le thread MTA, lui, peut attendre
// betement (WaitForSingleObject) -- et l'appelant attend juste la fin du thread.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <roapi.h>
#include <windows.foundation.h>
#include <windows.storage.streams.h>
#include <windows.data.pdf.h>
#include <wrl/client.h>
#include <wrl/event.h>
#include <wrl/wrappers/corewrappers.h>
#include <shcore.h>      // CreateRandomAccessStreamOnFile / CreateStreamOverRandomAccessStream
#include <wincodec.h>
#include <stdio.h>
#include <stdlib.h>

#include "pdfview.h"

#pragma comment(lib, "runtimeobject.lib")
#pragma comment(lib, "shcore.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

using namespace Microsoft::WRL;
using namespace Microsoft::WRL::Wrappers;
using namespace ABI::Windows::Foundation;
using namespace ABI::Windows::Data::Pdf;
using namespace ABI::Windows::Storage::Streams;

// Attend la fin d'une IAsyncOperation/IAsyncAction via un evenement (thread MTA : sans
// pompe de messages, l'attente bloquante est sure). S_OK si l'operation a abouti ; sinon
// la cause : delai depasse, ou l'erreur que l'operation porte.
template <typename TAsync, typename THandler>
static HRESULT wait_async(TAsync *op) {
    HANDLE done = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!done) return HRESULT_FROM_WIN32(GetLastError());
    AsyncStatus st = AsyncStatus::Started;
    AsyncStatus *pst = &st;
    HRESULT hr = op->put_Completed(Callback<THandler>(
        [done, pst](TAsync *, AsyncStatus s) -> HRESULT { *pst = s; SetEvent(done); return S_OK; }).Get());
    if (SUCCEEDED(hr) && WaitForSingleObject(done, 30000) != WAIT_OBJECT_0) hr = HRESULT_FROM_WIN32(WAIT_TIMEOUT);
    CloseHandle(done);
    if (FAILED(hr)) return hr;
    if (st == AsyncStatus::Completed) return S_OK;
    // Echec ou annulation : l'operation dit pourquoi.
    ComPtr<IAsyncInfo> info;
    HRESULT code = E_FAIL;
    if (SUCCEEDED(op->QueryInterface(IID_PPV_ARGS(&info))) && info) info->get_ErrorCode(&code);
    return FAILED(code) ? code : E_FAIL;
}

// Parametres passes au thread de travail (entree + sortie).
struct PdfJob {
    const wchar_t *path;
    int page, target_w;
    unsigned char *pixels;   // sortie : BGRA (malloc), NULL si echec
    int w, h, pages;
    const char *step;        // sortie, en cas d'echec : l'etape qui a coince
    HRESULT hr;              //   et son code
};

// Chaque etape qui peut echouer note QUI a echoue et POURQUOI avant d'abandonner : sans ca, un
// apercu absent sur une autre machine ne laissait que l'icone, et aucune trace de la cause.
#define PDF_TRY(name, expr) do { HRESULT h_ = (expr); if (FAILED(h_)) { job->step = (name); job->hr = h_; goto done; } } while (0)

static DWORD WINAPI pdf_thread(void *param) {
    PdfJob *job = (PdfJob *)param;
    job->pixels = NULL; job->w = job->h = 0; job->pages = 0;
    job->step = NULL; job->hr = S_OK;

    // MTA propre a ce thread (les objets WinRT y vivent et y meurent).
    HRESULT roinit = RoInitialize(RO_INIT_MULTITHREADED);

    {
        // 1) Le fichier comme flux WinRT (shcore evite tout le detour par StorageFile).
        ComPtr<IRandomAccessStream> file_stream;
        PDF_TRY("ouverture du fichier", CreateRandomAccessStreamOnFile(job->path, FILE_GENERIC_READ,
                                                                      IID_PPV_ARGS(&file_stream)));

        // 2) Charger le document (asynchrone -> attendu ici).
        {
            ComPtr<IPdfDocumentStatics> statics;
            PDF_TRY("moteur PDF de Windows absent", RoGetActivationFactory(
                    HStringReference(RuntimeClass_Windows_Data_Pdf_PdfDocument).Get(), IID_PPV_ARGS(&statics)));
            ComPtr<IAsyncOperation<PdfDocument *>> load_op;
            PDF_TRY("lecture du document", statics->LoadFromStreamAsync(file_stream.Get(), &load_op));
            PDF_TRY("lecture du document", (wait_async<IAsyncOperation<PdfDocument *>,
                                            IAsyncOperationCompletedHandler<PdfDocument *>>(load_op.Get())));
            ComPtr<IPdfDocument> doc;
            PDF_TRY("lecture du document", load_op->GetResults(&doc));
            if (!doc) PDF_TRY("lecture du document", E_POINTER);

            UINT32 pages = 0;
            doc->get_PageCount(&pages);
            job->pages = (int)pages;
            if (job->page < 0 || job->page >= (int)pages) PDF_TRY("page hors du document", E_BOUNDS);

            // 3) Rendre la page demandee en PNG dans un flux memoire.
            ComPtr<IPdfPage> pdf_page;
            PDF_TRY("page", doc->GetPage((UINT32)job->page, &pdf_page));
            if (!pdf_page) PDF_TRY("page", E_POINTER);

            ComPtr<IInspectable> mem_insp;
            PDF_TRY("flux memoire", RoActivateInstance(
                    HStringReference(RuntimeClass_Windows_Storage_Streams_InMemoryRandomAccessStream).Get(), &mem_insp));
            ComPtr<IRandomAccessStream> mem_stream;
            PDF_TRY("flux memoire", mem_insp.As(&mem_stream));

            ComPtr<IInspectable> opt_insp;
            ComPtr<IPdfPageRenderOptions> options;
            if (SUCCEEDED(RoActivateInstance(
                    HStringReference(RuntimeClass_Windows_Data_Pdf_PdfPageRenderOptions).Get(),
                    &opt_insp)))
                opt_insp.As(&options);
            if (options) options->put_DestinationWidth((UINT32)job->target_w);

            ComPtr<IAsyncAction> render_op;
            PDF_TRY("rendu de la page", options
                ? pdf_page->RenderWithOptionsToStreamAsync(mem_stream.Get(), options.Get(), &render_op)
                : pdf_page->RenderToStreamAsync(mem_stream.Get(), &render_op));
            if (!render_op) PDF_TRY("rendu de la page", E_POINTER);
            PDF_TRY("rendu de la page", (wait_async<IAsyncAction, IAsyncActionCompletedHandler>(render_op.Get())));

            // 4) Le PNG du flux memoire -> pixels BGRA via WIC.
            ComPtr<IStream> stream;
            PDF_TRY("decodage de l'image", CreateStreamOverRandomAccessStream(mem_stream.Get(), IID_PPV_ARGS(&stream)));
            ComPtr<IWICImagingFactory> wic;
            PDF_TRY("decodage de l'image", CoCreateInstance(CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                                                           IID_PPV_ARGS(&wic)));
            ComPtr<IWICBitmapDecoder> dec;
            PDF_TRY("decodage de l'image", wic->CreateDecoderFromStream(stream.Get(), NULL,
                                                                        WICDecodeMetadataCacheOnDemand, &dec));
            ComPtr<IWICBitmapFrameDecode> frame;
            PDF_TRY("decodage de l'image", dec->GetFrame(0, &frame));
            ComPtr<IWICBitmapSource> conv;
            PDF_TRY("decodage de l'image", WICConvertBitmapSource(GUID_WICPixelFormat32bppBGRA, frame.Get(), &conv));
            UINT w = 0, h = 0;
            conv->GetSize(&w, &h);
            if (w == 0 || h == 0 || w > 8192 || h > 8192) PDF_TRY("taille de la page rendue", E_INVALIDARG);
            unsigned char *px = (unsigned char *)malloc((size_t)w * h * 4);
            if (!px) PDF_TRY("memoire", E_OUTOFMEMORY);
            HRESULT hc = conv->CopyPixels(NULL, w * 4, w * h * 4, px);
            if (FAILED(hc)) { free(px); PDF_TRY("decodage de l'image", hc); }
            job->pixels = px;
            job->w = (int)w;
            job->h = (int)h;
        }
    }

done:
    if (SUCCEEDED(roinit)) RoUninitialize();
    return 0;
}

extern "C" unsigned char *pdfview_render(const wchar_t *path, int page, int target_w,
                                         int *out_w, int *out_h, int *out_pages,
                                         char *why, int why_cap) {
    PdfJob job = {};
    job.path = path;
    job.page = page;
    job.target_w = target_w > 0 ? target_w : 1600;
    if (why && why_cap > 0) why[0] = 0;

    HANDLE t = CreateThread(NULL, 0, pdf_thread, &job, 0, NULL);
    if (!t) {
        if (why && why_cap > 0) snprintf(why, (size_t)why_cap, "fil de rendu refuse (%lu)", GetLastError());
        return NULL;
    }
    WaitForSingleObject(t, INFINITE);   // synchrone pour l'appelant (UI) ; le MTA fait le travail
    CloseHandle(t);

    if (out_w)     *out_w = job.w;
    if (out_h)     *out_h = job.h;
    if (out_pages) *out_pages = job.pages;
    if (!job.pixels && why && why_cap > 0)
        snprintf(why, (size_t)why_cap, "%s (0x%08lx)", job.step ? job.step : "inconnue", (unsigned long)job.hr);
    return job.pixels;
}
