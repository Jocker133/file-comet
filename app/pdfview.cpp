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
// pompe de messages, l'attente bloquante est sure). Renvoie 1 si l'operation a abouti.
template <typename TAsync, typename THandler>
static int wait_async(TAsync *op) {
    HANDLE done = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!done) return 0;
    HRESULT hr = op->put_Completed(Callback<THandler>(
        [done](TAsync *, AsyncStatus) -> HRESULT { SetEvent(done); return S_OK; }).Get());
    int ok = SUCCEEDED(hr) && WaitForSingleObject(done, 30000) == WAIT_OBJECT_0;
    CloseHandle(done);
    return ok;
}

// Parametres passes au thread de travail (entree + sortie).
struct PdfJob {
    const wchar_t *path;
    int page, target_w;
    unsigned char *pixels;   // sortie : BGRA (malloc), NULL si echec
    int w, h, pages;
};

static DWORD WINAPI pdf_thread(void *param) {
    PdfJob *job = (PdfJob *)param;
    job->pixels = NULL; job->w = job->h = 0; job->pages = 0;

    // MTA propre a ce thread (les objets WinRT y vivent et y meurent).
    HRESULT roinit = RoInitialize(RO_INIT_MULTITHREADED);

    {
        // 1) Le fichier comme flux WinRT (shcore evite tout le detour par StorageFile).
        ComPtr<IRandomAccessStream> file_stream;
        if (FAILED(CreateRandomAccessStreamOnFile(job->path, FILE_GENERIC_READ /*read*/,
                                                  IID_PPV_ARGS(&file_stream))))
            goto done;

        // 2) Charger le document (asynchrone -> attendu ici).
        {
            ComPtr<IPdfDocumentStatics> statics;
            if (FAILED(RoGetActivationFactory(
                    HStringReference(RuntimeClass_Windows_Data_Pdf_PdfDocument).Get(),
                    IID_PPV_ARGS(&statics))))
                goto done;
            ComPtr<IAsyncOperation<PdfDocument *>> load_op;
            if (FAILED(statics->LoadFromStreamAsync(file_stream.Get(), &load_op)))
                goto done;
            if (!wait_async<IAsyncOperation<PdfDocument *>,
                            IAsyncOperationCompletedHandler<PdfDocument *>>(load_op.Get()))
                goto done;
            ComPtr<IPdfDocument> doc;
            if (FAILED(load_op->GetResults(&doc)) || !doc) goto done;

            UINT32 pages = 0;
            doc->get_PageCount(&pages);
            job->pages = (int)pages;
            if (job->page < 0 || job->page >= (int)pages) goto done;

            // 3) Rendre la page demandee en PNG dans un flux memoire.
            ComPtr<IPdfPage> pdf_page;
            if (FAILED(doc->GetPage((UINT32)job->page, &pdf_page)) || !pdf_page) goto done;

            ComPtr<IInspectable> mem_insp;
            if (FAILED(RoActivateInstance(
                    HStringReference(RuntimeClass_Windows_Storage_Streams_InMemoryRandomAccessStream).Get(),
                    &mem_insp)))
                goto done;
            ComPtr<IRandomAccessStream> mem_stream;
            if (FAILED(mem_insp.As(&mem_stream))) goto done;

            ComPtr<IInspectable> opt_insp;
            ComPtr<IPdfPageRenderOptions> options;
            if (SUCCEEDED(RoActivateInstance(
                    HStringReference(RuntimeClass_Windows_Data_Pdf_PdfPageRenderOptions).Get(),
                    &opt_insp)))
                opt_insp.As(&options);
            if (options) options->put_DestinationWidth((UINT32)job->target_w);

            ComPtr<IAsyncAction> render_op;
            HRESULT hr = options
                ? pdf_page->RenderWithOptionsToStreamAsync(mem_stream.Get(), options.Get(), &render_op)
                : pdf_page->RenderToStreamAsync(mem_stream.Get(), &render_op);
            if (FAILED(hr) || !render_op) goto done;
            if (!wait_async<IAsyncAction, IAsyncActionCompletedHandler>(render_op.Get()))
                goto done;

            // 4) Le PNG du flux memoire -> pixels BGRA via WIC.
            ComPtr<IStream> stream;
            if (FAILED(CreateStreamOverRandomAccessStream(mem_stream.Get(), IID_PPV_ARGS(&stream))))
                goto done;
            ComPtr<IWICImagingFactory> wic;
            if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                                        IID_PPV_ARGS(&wic))))
                goto done;
            ComPtr<IWICBitmapDecoder> dec;
            if (FAILED(wic->CreateDecoderFromStream(stream.Get(), NULL,
                                                    WICDecodeMetadataCacheOnDemand, &dec)))
                goto done;
            ComPtr<IWICBitmapFrameDecode> frame;
            if (FAILED(dec->GetFrame(0, &frame))) goto done;
            ComPtr<IWICBitmapSource> conv;
            if (FAILED(WICConvertBitmapSource(GUID_WICPixelFormat32bppBGRA, frame.Get(), &conv)))
                goto done;
            UINT w = 0, h = 0;
            conv->GetSize(&w, &h);
            if (w == 0 || h == 0 || w > 8192 || h > 8192) goto done;
            unsigned char *px = (unsigned char *)malloc((size_t)w * h * 4);
            if (px && SUCCEEDED(conv->CopyPixels(NULL, w * 4, w * h * 4, px))) {
                job->pixels = px;
                job->w = (int)w;
                job->h = (int)h;
            } else {
                free(px);
            }
        }
    }

done:
    if (SUCCEEDED(roinit)) RoUninitialize();
    return 0;
}

extern "C" unsigned char *pdfview_render(const wchar_t *path, int page, int target_w,
                                         int *out_w, int *out_h, int *out_pages) {
    PdfJob job = {};
    job.path = path;
    job.page = page;
    job.target_w = target_w > 0 ? target_w : 1600;

    HANDLE t = CreateThread(NULL, 0, pdf_thread, &job, 0, NULL);
    if (!t) return NULL;
    WaitForSingleObject(t, INFINITE);   // synchrone pour l'appelant (UI) ; le MTA fait le travail
    CloseHandle(t);

    if (out_w)     *out_w = job.w;
    if (out_h)     *out_h = job.h;
    if (out_pages) *out_pages = job.pages;
    return job.pixels;
}
