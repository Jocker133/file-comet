#include "fileops.h"
#include "arena.h"     // mem_fatal (fil refuse au demarrage)
#include "zipfmt.h"   // ouvrir un fichier situe DANS une archive .zip
#include "zipwrite.h" // ecrire dans une archive .zip (travail FOPJ_ZIP)
#include "files.h"    // files_long_wpath : chemin "\\?\" (renommage sans normalisation)
#include "app.h"      // LOG
#include "binview.h"  // la corbeille du shell : ouverture, chemins d'origine, dates
#include "mtp.h"      // appareils portables : LECTURE SEULE, refuse ici pour toutes les operations
#include "i18n.h"     // tr(STR_MTP_READONLY)
#include "copyeng.h"  // notre moteur de copie et de deplacement
#include "viewsite.h" // la vue d'ou vient un fichier ouvert (voisins pour la visionneuse)

// Un appareil portable est en LECTURE SEULE : toute operation qui y ecrirait (supprimer,
// renommer, deplacer, coller, creer) est refusee ICI, au point de passage commun, avec un
// message. Ses adresses ::mtp: ne sont de toute facon pas des chemins que le shell sache
// atteindre -- le refus evite une boite d'erreur incomprehensible a la place.
static int mtp_refuse(const char *const *paths, int n, const char *dest) {
    if (!mtp_any(paths, n) && !(dest && mtp_is_path(dest))) return 0;
    app_toast("%s", tr(STR_MTP_READONLY));
    return 1;
}
#include <shellapi.h>   // DragQueryFileW, FOF_* (drapeaux partages avec IFileOperation)
#include <shobjidl.h>   // IFileOperation, IShellItem, SHCreateItemFromParsingName
#include <objbase.h>    // CoInitializeEx / CoCreateInstance
#include <shlobj.h>     // struct DROPFILES, CSIDL_BITBUCKET, IEnumIDList
#include <shlwapi.h>    // StrRetToBufW (nom d'une entree de corbeille)
#include <oleauto.h>    // VariantChangeType (date de suppression)
#include <stdlib.h>     // malloc / free
#include <stdio.h>      // snprintf
#include <string.h>     // strlen / memcpy / memcmp
#include <wchar.h>      // wcslen / wcsrchr

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "user32.lib")   // presse-papier (Open/SetClipboardData...)
#pragma comment(lib, "ole32.lib")    // COM : IFileOperation
#pragma comment(lib, "uuid.lib")     // CLSID_FileOperation / IID_IFileOperation
#pragma comment(lib, "shlwapi.lib")  // StrRetToBufW
#pragma comment(lib, "oleaut32.lib") // VariantChangeType

// Effet de presse-papier (memes valeurs que les DROPEFFECT d'OLE). On les definit
// ici pour eviter d'inclure tout l'en-tete OLE juste pour deux constantes.
#define FOP_DROPEFFECT_COPY 1
#define FOP_DROPEFFECT_MOVE 2

int fileops_make_pathlist(const char *const *paths, int count, wchar_t *out, int out_cap) {
    int off = 0;
    for (int i = 0; i < count; i++) {
        int n = MultiByteToWideChar(CP_UTF8, 0, paths[i], -1, NULL, 0);  // inclut le \0
        if (n <= 0) return 0;
        if (off + n + 1 > out_cap) return 0;   // +1 : place pour le double-null final
        int w = MultiByteToWideChar(CP_UTF8, 0, paths[i], -1, out + off, out_cap - off);
        if (w <= 0) return 0;
        off += w;   // w compte le \0 du chemin -> on se place juste apres
    }
    out[off] = 0;   // second \0 -> terminaison "double-null"
    return off + 1;
}

// Alloue (malloc) et remplit un tampon double-null a partir de chemins UTF-8.
// Renvoie NULL en cas d'erreur. L'appelant doit free().
static wchar_t *make_pathlist_alloc(const char *const *paths, int count) {
    int total = 0;
    for (int i = 0; i < count; i++) {
        int n = MultiByteToWideChar(CP_UTF8, 0, paths[i], -1, NULL, 0);
        if (n <= 0) return NULL;
        total += n;
    }
    total += 1;   // double-null final
    wchar_t *buf = (wchar_t *)malloc((size_t)total * sizeof(wchar_t));
    if (!buf) return NULL;
    if (fileops_make_pathlist(paths, count, buf, total) == 0) { free(buf); return NULL; }
    return buf;
}

// === Operations de fichiers : IFileOperation ===============================================
// Toutes les operations destructives ou longues passent par IFileOperation, et non par
// SHFileOperation. Ce dernier est l'API d'avant Vista : elle affiche l'ancienne boite de
// progression (sans courbe de debit ni mise en pause), gere mal les chemins longs, et les
// outils tiers qui savent s'inserer dans les copies ne peuvent pas s'y accrocher.
//
// Un autre gain, discret mais reel : IFileOperation prend un LOT d'elements et n'ouvre qu'UNE
// boite pour l'ensemble, la ou l'ancienne voie demandait une liste double-nul a plat.
typedef enum { FOP_DELETE, FOP_COPY, FOP_MOVE, FOP_RENAME } FopKind;

// --- Journal des deplacements REELLEMENT effectues -------------------------------------------
// Les marques posees par l'utilisateur (couleur) sont classees par chemin : un deplacement doit
// donc les reclasser. On pourrait PREDIRE la destination (dossier cible + nom d'origine), mais la
// prediction est fausse dans les cas ou ca compte : l'utilisateur peut annuler en cours de route,
// sauter un element sur une collision, ou repondre "conserver les deux" -- et Windows ecrit alors
// "photo (2).png". Une couleur reclassee vers un fichier qui n'existe pas est une couleur perdue.
//
// On demande donc au shell ce qu'il a FAIT, via son sink de progression : PostMoveItem donne, par
// element, l'element source, le nom d'arrivee reel et le resultat. Rien n'est journalise pour un
// element qui a echoue ou qui a ete saute.
// L'element est `struct FopMove` (fileops.h) : le journal est rendu tel quel a l'appelant, sans
// recopie ni conversion.
typedef struct { struct FopMove *v; int n, cap; } MoveLog;

static void movelog_add(MoveLog *lg, const char *src, const char *dst) {
    if (!lg || !src || !dst || !src[0] || !dst[0]) return;
    if (lg->n == lg->cap) {
        int nc = lg->cap ? lg->cap * 2 : 8;
        struct FopMove *nv = (struct FopMove *)realloc(lg->v, sizeof(struct FopMove) * (size_t)nc);
        if (!nv) return;
        lg->v = nv; lg->cap = nc;
    }
    snprintf(lg->v[lg->n].src, sizeof(lg->v[0].src), "%s", src);
    snprintf(lg->v[lg->n].dst, sizeof(lg->v[0].dst), "%s", dst);
    lg->n++;
}

// Chemin systeme d'un IShellItem, en UTF-8. 0 si l'element n'en a pas (dossier virtuel).
static int shellitem_path8(IShellItem *si, char *out, int cap) {
    if (!si) return 0;
    LPWSTR w = NULL;
    if (FAILED(si->lpVtbl->GetDisplayName(si, SIGDN_DESKTOPABSOLUTEPARSING, &w)) || !w) return 0;
    int ok = WideCharToMultiByte(CP_UTF8, 0, w, -1, out, cap, NULL, NULL) > 0;
    CoTaskMemFree(w);
    return ok;
}

typedef struct {
    IFileOperationProgressSink base;
    LONG     ref;
    MoveLog *log;
} MoveSink;

static HRESULT STDMETHODCALLTYPE ms_qi(IFileOperationProgressSink *t, REFIID riid, void **pp) {
    if (!pp) return E_POINTER;
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_IFileOperationProgressSink)) {
        *pp = t; t->lpVtbl->AddRef(t); return S_OK;
    }
    *pp = NULL; return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE ms_addref (IFileOperationProgressSink *t) { return (ULONG)InterlockedIncrement(&((MoveSink *)t)->ref); }
static ULONG STDMETHODCALLTYPE ms_release(IFileOperationProgressSink *t) {
    LONG r = InterlockedDecrement(&((MoveSink *)t)->ref);
    if (r == 0) free(t);
    return (ULONG)r;
}
static HRESULT STDMETHODCALLTYPE ms_post_move(IFileOperationProgressSink *t, DWORD flags,
        IShellItem *item, IShellItem *destfolder, LPCWSTR newname, HRESULT hr, IShellItem *created) {
    (void)flags; (void)destfolder; (void)newname;
    if (SUCCEEDED(hr) && created) {
        char s[1024], d[1024];
        // `created` est l'element tel qu'il existe MAINTENANT : c'est lui qui porte le nom
        // definitif, y compris quand le shell a resolu une collision en renommant.
        if (shellitem_path8(item, s, sizeof(s)) && shellitem_path8(created, d, sizeof(d)))
            movelog_add(((MoveSink *)t)->log, s, d);
    }
    return S_OK;
}
// Le reste de l'interface ne nous apprend rien : on l'acquitte.
static HRESULT STDMETHODCALLTYPE ms_ok0(IFileOperationProgressSink *t) { (void)t; return S_OK; }
static HRESULT STDMETHODCALLTYPE ms_finish(IFileOperationProgressSink *t, HRESULT h) { (void)t; (void)h; return S_OK; }
static HRESULT STDMETHODCALLTYPE ms_pre2(IFileOperationProgressSink *t, DWORD f, IShellItem *a) { (void)t; (void)f; (void)a; return S_OK; }
static HRESULT STDMETHODCALLTYPE ms_pre3(IFileOperationProgressSink *t, DWORD f, IShellItem *a, LPCWSTR n) { (void)t; (void)f; (void)a; (void)n; return S_OK; }
static HRESULT STDMETHODCALLTYPE ms_pre4(IFileOperationProgressSink *t, DWORD f, IShellItem *a, IShellItem *b, LPCWSTR n) { (void)t; (void)f; (void)a; (void)b; (void)n; return S_OK; }
static HRESULT STDMETHODCALLTYPE ms_post3(IFileOperationProgressSink *t, DWORD f, IShellItem *a, LPCWSTR n, HRESULT h, IShellItem *c) { (void)t; (void)f; (void)a; (void)n; (void)h; (void)c; return S_OK; }
// PostCopyItem : meme besoin que pour un deplacement, et pour la meme raison -- c'est le shell
// qui decide du nom d'arrivee quand il resout une collision, et l'annulation doit savoir QUELS
// fichiers ont ete crees pour pouvoir les reprendre.
static HRESULT STDMETHODCALLTYPE ms_post4(IFileOperationProgressSink *t, DWORD f, IShellItem *a,
        IShellItem *b, LPCWSTR n, HRESULT h, IShellItem *c) {
    (void)f; (void)b; (void)n;
    if (SUCCEEDED(h) && c) {
        char src[1024], dst[1024];
        if (shellitem_path8(a, src, sizeof(src)) && shellitem_path8(c, dst, sizeof(dst)))
            movelog_add(((MoveSink *)t)->log, src, dst);
    }
    return S_OK;
}
// PostDeleteItem : on note le chemin d'ORIGINE de ce qui est parti a la corbeille. C'est la
// seule cle qui permettra de l'y retrouver -- dedans, l'element porte un nom interne. `dst`
// reste vide : une suppression n'a pas de destination utilisable.
static HRESULT STDMETHODCALLTYPE ms_postdel(IFileOperationProgressSink *t, DWORD f, IShellItem *a,
                                            HRESULT h, IShellItem *c) {
    (void)f; (void)c;
    if (SUCCEEDED(h)) {
        char src[1024];
        if (shellitem_path8(a, src, sizeof(src))) movelog_add(((MoveSink *)t)->log, src, src);
    }
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE ms_prenew(IFileOperationProgressSink *t, DWORD f, IShellItem *a, LPCWSTR n) { (void)t; (void)f; (void)a; (void)n; return S_OK; }
static HRESULT STDMETHODCALLTYPE ms_postnew(IFileOperationProgressSink *t, DWORD f, IShellItem *a, LPCWSTR n, LPCWSTR tmpl, DWORD attr, HRESULT h, IShellItem *c) { (void)t; (void)f; (void)a; (void)n; (void)tmpl; (void)attr; (void)h; (void)c; return S_OK; }
static HRESULT STDMETHODCALLTYPE ms_progress(IFileOperationProgressSink *t, UINT a, UINT b) { (void)t; (void)a; (void)b; return S_OK; }

static IFileOperationProgressSinkVtbl g_movesink_vtbl = {
    ms_qi, ms_addref, ms_release,
    ms_ok0,        // StartOperations
    ms_finish,     // FinishOperations
    ms_pre3,       // PreRenameItem
    ms_post3,      // PostRenameItem
    ms_pre4,       // PreMoveItem
    ms_post_move,  // PostMoveItem  <- le seul qui nous interesse
    ms_pre4,       // PreCopyItem
    ms_post4,      // PostCopyItem
    ms_pre2,       // PreDeleteItem
    ms_postdel,    // PostDeleteItem
    ms_prenew,     // PreNewItem
    ms_postnew,    // PostNewItem
    ms_progress,   // UpdateProgress
    ms_ok0,        // ResetTimer
    ms_ok0,        // PauseTimer
    ms_ok0,        // ResumeTimer
};

static IFileOperationProgressSink *movesink_create(MoveLog *log) {
    MoveSink *s = (MoveSink *)calloc(1, sizeof(MoveSink));
    if (!s) return NULL;
    s->base.lpVtbl = &g_movesink_vtbl;
    s->ref = 1;
    s->log = log;
    return &s->base;
}

// La file de travaux vit en BAS du fichier (elle a besoin des helpers definis entre-temps),
// mais fileops_paste, plus haut, soumet deja. D'ou ces deux declarations avancees.
typedef enum { FOPJ_DELETE = 1, FOPJ_COPY, FOPJ_MOVE, FOPJ_PASTE_COPY, FOPJ_RESTORE,
               FOPJ_DELETE_PERM, FOPJ_BIN_PURGE, FOPJ_BIN_EMPTY, FOPJ_ZIP } FopJobKind;
static void fop_submit(FopJobKind kind, wchar_t **src, wchar_t **names, int count,
                       const char *dest8,
                       HWND owner, const FopCtx *ctx, int *sel, int sel_n);

// Coeur, en chemins LARGES : c'est la forme naturelle du shell, et celle que le collage a
// deja en main (le presse-papier rend de l'UTF-16). Les appelants UTF-8 passent par le
// convertisseur juste en dessous.
// `wnames` (facultatif) donne un nom de destination PAR element -- c'est ce qui permet a un
// collage de renommer chaque fichier ("photo - Copie.png") sans sortir du lot. Quand il est nul,
// `wname` s'applique a l'element unique, comme avant.
// `extra_flags` s'ajoute aux drapeaux de base. Il n'existe que pour FOF_RENAMEONCOLLISION, et
// UNIQUEMENT sur le collage par copie : voir fop_paste_copy. Ailleurs il doit rester nul --
// deplacer ou renommer sur un nom deja pris doit POSER LA QUESTION, pas renommer en silence.
// `log` (facultatif) : journal des deplacements reellement effectues, rempli par le sink.
// `out_skipped` (optionnel) recoit le nombre de sources que le shell n'a pas su DESIGNER a
// cause de leur nom. C'est un compte a REMONTER, pas a ignorer : sans lui l'operation se termine
// en annoncant un succes qui ne porte que sur une partie de ce qu'on lui a confie.
static int shell_op_w(FopKind kind, const wchar_t *const *wpaths, int count,
                      const wchar_t *wdest, const wchar_t *wname,
                      const wchar_t *const *wnames, DWORD extra_flags, HWND owner,
                      MoveLog *log, int *out_skipped) {
    if (count <= 0) return 0;

    // Le thread UI est deja en appartement cloisonne, mais on ne le suppose pas : S_FALSE
    // (deja initialise) compte quand meme une reference, donc il faut liberer dans les deux
    // cas. Seul RPC_E_CHANGED_MODE signifie "pas a nous de liberer".
    HRESULT hrco  = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    int     uninit = (hrco != RPC_E_CHANGED_MODE);

    IFileOperation *op = NULL;
    int ok = 0;
    if (FAILED(CoCreateInstance(&CLSID_FileOperation, NULL, CLSCTX_ALL,
                                &IID_IFileOperation, (void **)&op)) || !op) {
        if (uninit) CoUninitialize();
        return 0;
    }

    op->lpVtbl->SetOwnerWindow(op, owner);
    // FOF_ALLOWUNDO : suppression vers la corbeille et operations annulables (Ctrl+Z de
    // l'Explorateur). On NE MET PAS FOF_NOCONFIRMATION : les confirmations de Windows restent,
    // c'est le comportement qu'on avait et celui que l'utilisateur attend.
    op->lpVtbl->SetOperationFlags(op, FOF_ALLOWUNDO | extra_flags);

    IShellItem *dest = NULL;
    if (wdest && wdest[0] &&
        (FAILED(SHCreateItemFromParsingName(wdest, NULL, &IID_IShellItem, (void **)&dest)) || !dest)) {
        op->lpVtbl->Release(op);
        if (uninit) CoUninitialize();
        return 0;
    }

    // Sink de progression : uniquement quand un journal est demande. L'enregistrer sinon ferait
    // traverser toute l'operation par des appels dont personne ne veut.
    IFileOperationProgressSink *sink = NULL;
    DWORD sink_cookie = 0;
    if (log) {
        sink = movesink_create(log);
        if (sink && FAILED(op->lpVtbl->Advise(op, sink, &sink_cookie))) {
            sink->lpVtbl->Release(sink); sink = NULL;
        }
    }

    int queued = 0;
    for (int i = 0; i < count; i++) {
        IShellItem *src = NULL;
        if (FAILED(SHCreateItemFromParsingName(wpaths[i], NULL, &IID_IShellItem, (void **)&src))
            || !src) {
            // Deux causes possibles, qu'on ne confond pas. Le nom se termine par un espace ou
            // un point : le shell ne sait pas le designer, l'element est bel et bien la et
            // l'utilisateur doit l'apprendre. Sinon, le chemin a disparu entre-temps -- le
            // prochain rafraichissement le dira mieux qu'un message.
            if (files_name_shell_hostile_w(wpaths[i])) {
                if (out_skipped) (*out_skipped)++;
                LOG("shell: nom indesignable, element ecarte de l'operation -- \"%ls\"", wpaths[i]);
            } else {
                LOG("shell: source disparue, ecartee de l'operation -- \"%ls\"", wpaths[i]);
            }
            continue;
        }
        HRESULT h = E_FAIL;
        // Nom de destination : celui de l'element s'il y en a un, sinon le nom unique global,
        // sinon rien (le shell garde le nom d'origine).
        const wchar_t *nm_i = wnames ? wnames[i] : wname;
        switch (kind) {
            case FOP_DELETE: h = op->lpVtbl->DeleteItem(op, src, NULL);            break;
            case FOP_COPY:   h = op->lpVtbl->CopyItem  (op, src, dest, nm_i, NULL); break;
            // MoveItem accepte un nom d'arrivee, et c'est ce qui rend l'ANNULATION exacte :
            // un element que le shell a renomme pour resoudre une collision doit retrouver son
            // nom d'origine, pas celui qu'il porte maintenant. nm_i vaut NULL en usage normal,
            // et le shell garde alors le nom de depart.
            case FOP_MOVE:   h = op->lpVtbl->MoveItem  (op, src, dest, nm_i, NULL); break;
            case FOP_RENAME: h = op->lpVtbl->RenameItem(op, src, wname, NULL);      break;
        }
        if (SUCCEEDED(h)) queued++;
        src->lpVtbl->Release(src);
    }

    if (queued > 0 && SUCCEEDED(op->lpVtbl->PerformOperations(op))) {
        // PerformOperations reussit meme si l'utilisateur a annule en cours de route :
        // c'est GetAnyOperationsAborted qui le dit.
        BOOL aborted = FALSE;
        op->lpVtbl->GetAnyOperationsAborted(op, &aborted);
        ok = !aborted;
    }

    if (sink) { op->lpVtbl->Unadvise(op, sink_cookie); sink->lpVtbl->Release(sink); }
    if (dest) dest->lpVtbl->Release(dest);
    op->lpVtbl->Release(op);
    if (uninit) CoUninitialize();
    return ok;
}

// Meme chose depuis des chemins UTF-8 (le format interne de l'application).
static int shell_op(FopKind kind, const char *const *paths, int count,
                    const char *dest, const char *name, HWND owner, int *out_skipped) {
    if (count <= 0) return 0;
    wchar_t  *flat = (wchar_t *)malloc(sizeof(wchar_t) * (size_t)count * 1024);
    wchar_t **wp   = (wchar_t **)malloc(sizeof(wchar_t *) * (size_t)count);
    if (!flat || !wp) { free(flat); free(wp); return 0; }

    int n = 0;
    for (int i = 0; i < count; i++) {
        wchar_t *slot = flat + (size_t)n * 1024;
        if (MultiByteToWideChar(CP_UTF8, 0, paths[i], -1, slot, 1024) > 0) wp[n++] = slot;
    }

    wchar_t wdest[1024], wname[520];
    wdest[0] = wname[0] = 0;
    if (dest && dest[0]) MultiByteToWideChar(CP_UTF8, 0, dest, -1, wdest, 1024);
    if (name && name[0]) MultiByteToWideChar(CP_UTF8, 0, name, -1, wname, 520);

    int ok = shell_op_w(kind, (const wchar_t *const *)wp, n,
                        wdest[0] ? wdest : NULL, wname[0] ? wname : NULL, NULL, 0, owner,
                        NULL, out_skipped);
    free(flat); free(wp);
    return ok;
}

// fileops_delete / fileops_copy_move / fileops_paste sont DIFFERES : voir la file de travaux
// en bas de ce fichier. Le renommage et les creations, eux, sont instantanes et restent
// synchrones -- les differer n'apporterait rien et compliquerait leurs appelants.

int fileops_clipboard_set(const char *const *paths, int count, int cut, HWND owner) {
    if (count <= 0) return 0;
    // Elements d'un telephone : retenus par le presse-papier INTERNE (Ctrl+V dans un dossier du
    // PC les copie depuis l'appareil). Couper ne retirerait rien de l'appareil : c'est une copie.
    if (mtp_any(paths, count)) {
        if (cut) app_toast("%s", tr(STR_MTP_MOVE_COPY));
        mtp_clip_set(paths, count);
        return 1;
    }

    // Taille de la liste double-null (en wchar_t).
    int total = 0;
    for (int i = 0; i < count; i++) {
        int n = MultiByteToWideChar(CP_UTF8, 0, paths[i], -1, NULL, 0);
        if (n <= 0) return 0;
        total += n;
    }
    total += 1;

    // 1) Objet CF_HDROP = struct DROPFILES suivie de la liste de chemins.
    size_t bytes = sizeof(DROPFILES) + (size_t)total * sizeof(wchar_t);
    HGLOBAL hdrop = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!hdrop) return 0;
    {
        BYTE *p = (BYTE *)GlobalLock(hdrop);
        if (!p) { GlobalFree(hdrop); return 0; }   // memoire refusee : la copie echoue, sans plus
        DROPFILES *df = (DROPFILES *)p;
        df->pFiles = sizeof(DROPFILES);   // offset ou commence la liste
        df->fWide  = TRUE;                // chemins en UTF-16
        df->pt.x = df->pt.y = 0;
        df->fNC = FALSE;
        fileops_make_pathlist(paths, count, (wchar_t *)(p + sizeof(DROPFILES)), total);
        GlobalUnlock(hdrop);
    }

    // 2) Effet prefere : indique a l'Explorateur copie ou deplacement.
    HGLOBAL heffect = GlobalAlloc(GMEM_MOVEABLE, sizeof(DWORD));
    if (!heffect) { GlobalFree(hdrop); return 0; }
    DWORD *eff = (DWORD *)GlobalLock(heffect);
    if (!eff) { GlobalFree(hdrop); GlobalFree(heffect); return 0; }
    *eff = cut ? FOP_DROPEFFECT_MOVE : FOP_DROPEFFECT_COPY;
    GlobalUnlock(heffect);

    if (!OpenClipboard(owner)) { GlobalFree(hdrop); GlobalFree(heffect); return 0; }
    EmptyClipboard();
    SetClipboardData(CF_HDROP, hdrop);
    SetClipboardData(RegisterClipboardFormatW(L"Preferred DropEffect"), heffect);
    CloseClipboard();
    // Les HGLOBAL appartiennent maintenant au presse-papier : ne PAS les liberer.
    return 1;
}

// (copy_one a disparu : le collage nomme desormais toutes ses destinations d'avance et les
//  confie a UNE seule operation shell -- voir fop_paste_copy.)

// Lit le presse-papier (obligatoirement MAINTENANT : une lecture differee verrait le contenu
// que l'utilisateur aura copie entre-temps) et soumet l'operation au worker.
int fileops_paste(const char *dest_dir, HWND owner, const FopCtx *ctx) {
    if (mtp_is_path(dest_dir)) { app_toast("%s", tr(STR_MTP_READONLY)); return 1; }
    if (mtp_clip_paste(dest_dir)) return 1;   // copie depuis un telephone (Ctrl+C dans sa vue)
    if (!OpenClipboard(owner)) return 0;

    HDROP drop = (HDROP)GetClipboardData(CF_HDROP);
    if (!drop) { CloseClipboard(); return 0; }

    UINT n = DragQueryFileW(drop, 0xFFFFFFFF, NULL, 0);   // nombre de fichiers
    if (n == 0) { CloseClipboard(); return 0; }

    // Mode copie/deplacement (defaut : copie).
    DWORD effect = FOP_DROPEFFECT_COPY;
    HANDLE he = GetClipboardData(RegisterClipboardFormatW(L"Preferred DropEffect"));
    if (he) {
        DWORD *pe = (DWORD *)GlobalLock(he);
        if (pe) { effect = *pe; GlobalUnlock(he); }
    }
    int is_move = (effect & FOP_DROPEFFECT_MOVE) != 0;

    // Extraire les chemins source du presse-papier (valides seulement clipboard ouvert).
    wchar_t **srcs = (wchar_t **)malloc((size_t)n * sizeof(wchar_t *));
    if (!srcs) { CloseClipboard(); return 0; }
    for (UINT i = 0; i < n; i++) {
        UINT len = DragQueryFileW(drop, i, NULL, 0);
        srcs[i] = (wchar_t *)malloc((size_t)(len + 1) * sizeof(wchar_t));
        if (srcs[i]) DragQueryFileW(drop, i, srcs[i], len + 1);
    }
    CloseClipboard();

    // A partir d'ici, plus rien ne touche au presse-papier : on possede les chemins.
    // Le DEPLACEMENT est un lot unique ; la COPIE se fait fichier par fichier vers un nom
    // unique calcule (style Explorateur), et ce calcul appartient au worker -- sur un gros
    // collage il fait un GetFileAttributes par candidat, ce qui n'a rien a faire ici.
    fop_submit(is_move ? FOPJ_MOVE : FOPJ_PASTE_COPY, srcs, NULL, (int)n, dest_dir, owner, ctx, NULL, 0);
    return 1;   // ACCEPTEE, pas "reussie" : le resultat arrivera par fileops_consume_done
}

// Cause du dernier renommage refuse, pour que l'appelant puisse la DIRE.
static DWORD g_ren_err = 0;
// Nom de passage du renommage en deux temps : le DOSSIER de `src`, un nom court et propre au
// processus. Court : greffe sur le nom d'origine, il pouvait depasser la capacite et etre tronque.
static void rename_tmp(const char *src, int i, char *out, int cap) {
    const char *leaf = src;
    for (const char *p = src; *p; p++) if (*p == '\\') leaf = p + 1;
    snprintf(out, (size_t)cap, "%.*s.fcren~%lu~%d", (int)(leaf - src), src,
             (unsigned long)GetCurrentProcessId(), i);
}

int fileops_rename_set(const struct FopMove *pairs, int n, unsigned char *ok, HWND owner) {
    if (n <= 0) return 0;
    memset(ok, 0, (size_t)n);
    for (int i = 0; i < n; i++)
        if (mtp_is_path(pairs[i].src) || mtp_is_path(pairs[i].dst)) { app_toast("%s", tr(STR_MTP_READONLY)); return 0; }
    int two = 0;
    for (int i = 0; i < n && !two; i++)
        for (int j = 0; j < n; j++)
            if (j != i && _stricmp(pairs[i].dst, pairs[j].src) == 0) { two = 1; break; }
    int done = 0;
    if (!two) {
        for (int i = 0; i < n; i++)
            if (fileops_rename(pairs[i].src, pairs[i].dst, owner)) { ok[i] = 1; done++; }
        return done;
    }
    char (*tmp)[1024] = (char (*)[1024])malloc((size_t)n * 1024);
    if (!tmp) return -1;
    for (int i = 0; i < n; i++) {
        rename_tmp(pairs[i].src, i, tmp[i], 1024);
        if (!fileops_rename(pairs[i].src, tmp[i], owner)) {
            // Rien n'est encore a sa place definitive : on remet ceux deja partis, et on refuse.
            DWORD e = g_ren_err;
            for (int k = i - 1; k >= 0; k--) fileops_rename(tmp[k], pairs[k].src, owner);
            g_ren_err = e;
            free(tmp);
            return -1;
        }
    }
    for (int i = 0; i < n; i++) {
        if (fileops_rename(tmp[i], pairs[i].dst, owner)) { ok[i] = 1; done++; }
        else fileops_rename(tmp[i], pairs[i].src, owner);   // son ancien nom, libere au 1er temps
    }
    free(tmp);
    return done;
}

DWORD fileops_rename_last_error(void) { return g_ren_err; }

int fileops_rename(const char *old_path, const char *new_path, HWND owner) {
    if (!old_path || !new_path) return 0;
    if (mtp_is_path(old_path) || mtp_is_path(new_path)) { app_toast("%s", tr(STR_MTP_READONLY)); return 0; }
    // RenameItem attend un NOM, pas un chemin -- c'est la difference de contrat avec l'ancien
    // FO_RENAME, a qui on donnait la destination complete. On prend donc le dernier composant.
    const char *leaf = new_path;
    for (const char *p = new_path; *p; p++)
        if (*p == '\\' || *p == '/') leaf = p + 1;
    if (!leaf[0]) return 0;
    g_ren_err = 0;

    // Renommage par l'API FICHIER, en chemin etendu "\\?\". Le parseur du shell replie les
    // espaces de tete et les points finaux AVANT de comparer : il tenait " test" et "test" pour
    // le meme nom et refusait le renommage ("les noms source et destination sont identiques"),
    // et il ne sait meme pas designer un nom qui se termine par un espace. Le prefixe etendu ne
    // normalise rien -- le nom pose sur le disque est celui qu'on a tape.
    //
    // Le shell n'apportait rien d'autre ICI : un renommage connait ses deux chemins d'avance,
    // il n'a donc pas de collision a resoudre, et notre journal refait le trajet inverse
    // lui-meme. On lui repasse la main sur le seul point ou il nous depasse : l'ELEVATION,
    // quand le dossier est protege.
    wchar_t wold[1024], wnew[1024];
    if (files_long_wpath(old_path, wold, 1024) && files_long_wpath(new_path, wnew, 1024)) {
        if (MoveFileExW(wold, wnew, 0)) {
            // Prevenir le shell NOUS-MEMES : MoveFileEx ne notifie personne, et les autres
            // applications resteraient sur l'ancien nom.
            wchar_t po[1024], pn[1024];
            if (MultiByteToWideChar(CP_UTF8, 0, old_path, -1, po, 1024) > 0 &&
                MultiByteToWideChar(CP_UTF8, 0, new_path, -1, pn, 1024) > 0) {
                DWORD att = GetFileAttributesW(wnew);
                LONG  ev  = (att != INVALID_FILE_ATTRIBUTES && (att & FILE_ATTRIBUTE_DIRECTORY))
                            ? SHCNE_RENAMEFOLDER : SHCNE_RENAMEITEM;
                SHChangeNotify(ev, SHCNF_PATHW, po, pn);
            }
            return 1;
        }
        g_ren_err = GetLastError();
        if (g_ren_err != ERROR_ACCESS_DENIED) return 0;
        LOG("renommage refuse par l'API fichier (acces), on repasse par le shell : \"%s\"", old_path);
    }
    const char *one[1] = { old_path };
    int ok = shell_op(FOP_RENAME, one, 1, NULL, leaf, owner, NULL);
    if (ok) g_ren_err = 0;
    return ok;
}

// Fichier situe DANS une archive .zip : extrait vers %TEMP%\FileComet-Zip\<nom> puis
// ouvre la COPIE avec l'application par defaut. Renvoie 1 si le chemin etait virtuel
// (traite, meme si l'extraction a echoue), 0 si c'est un chemin normal.
static int fileops_open_zip_entry(const char *path) {
    char zpath[1024], inner[1024];
    if (!zip_split_path(path, zpath, sizeof(zpath), inner, sizeof(inner))) return 0;
    if (!inner[0]) return 0;                      // la racine de l'archive n'est pas un fichier
    char tmp[1024];
    if (zip_materialize(path, tmp, sizeof(tmp))) {
        wchar_t wout[1024];
        if (MultiByteToWideChar(CP_UTF8, 0, tmp, -1, wout, 1024) > 0)
            ShellExecuteW(NULL, L"open", wout, NULL, NULL, SW_SHOWNORMAL);
    }
    return 1;
}

// Cause du dernier echec de fileops_open, pour que l'appelant puisse la DIRE. Un utilisateur
// a rapporte un double-clic sans effet ni message : le fichier etait abime, mais rien a
// l'ecran ne le distinguait d'une application qui ne repond pas.
static int g_open_err = 0;
int fileops_open_last_error(void) { return g_open_err; }

int fileops_open(const char *path) { return fileops_open_view(path, 0, 0); }

int fileops_open_view(const char *path, int sort, int desc) {
    g_open_err = 0;
    if (mtp_open(path)) return 1;   // fichier d'un telephone : copie temporaire, puis ouverture
    if (fileops_open_zip_entry(path)) return 1;   // fichier DANS une archive : extrait + ouvre
    wchar_t w[1024];
    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 1024) <= 0) { g_open_err = -1; return 0; }
    // Le "site" decrit la vue d'ou vient le fichier. Sans lui, l'application ne recoit que le
    // fichier : Photos l'ouvrait seul, sans pouvoir passer au suivant. Il ne coute rien aux
    // applications qui l'ignorent ; s'il ne peut etre cree, on ouvre sans.
    void *site = viewsite_create(w, sort, desc);
    SHELLEXECUTEINFOW sei;
    memset(&sei, 0, sizeof(sei));
    sei.cbSize = sizeof(sei);
    sei.fMask  = SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC | (site ? SEE_MASK_FLAG_HINST_IS_SITE : 0);
    sei.hInstApp = (HINSTANCE)site;
    sei.lpVerb = L"open";
    sei.lpFile = w;
    sei.nShow  = SW_SHOWNORMAL;
    BOOL ok = ShellExecuteExW(&sei);
    DWORD le = ok ? 0 : GetLastError();
    if (site) viewsite_release(site);
    if (ok) return 1;
    // Codes ShellExecuteEx (GetLastError) ramenes aux SE_ERR_* que lisent les appelants : les
    // valeurs communes (fichier, chemin, acces) sont deja egales, deux seulement different.
    g_open_err = (le == ERROR_NO_ASSOCIATION)     ? SE_ERR_NOASSOC
               : (le == ERROR_SHARING_VIOLATION)  ? SE_ERR_SHARE
               : (le == 0)                        ? ERROR_GEN_FAILURE
                                                  : (int)le;

    // Aucune application associee : Windows sait quoi faire, il ouvre "Ouvrir avec". C'est
    // ce que fait l'Explorateur, et c'est plus utile qu'un message d'erreur -- l'utilisateur
    // voulait ouvrir le fichier, pas apprendre qu'il n'a pas d'association.
    if (g_open_err == SE_ERR_NOASSOC || g_open_err == SE_ERR_ASSOCINCOMPLETE) {
        HINSTANCE oa = ShellExecuteW(NULL, L"openas", w, NULL, NULL, SW_SHOWNORMAL);
        if ((INT_PTR)oa > 32) { g_open_err = 0; return 1; }
    }
    return 0;
}

int fileops_copy_text(const char *text, HWND owner) {
    int wn = MultiByteToWideChar(CP_UTF8, 0, text, -1, NULL, 0);   // inclut le \0
    if (wn <= 0) return 0;
    HGLOBAL hmem = GlobalAlloc(GMEM_MOVEABLE, (size_t)wn * sizeof(wchar_t));
    if (!hmem) return 0;
    wchar_t *dst = (wchar_t *)GlobalLock(hmem);
    if (!dst) { GlobalFree(hmem); return 0; }
    MultiByteToWideChar(CP_UTF8, 0, text, -1, dst, wn);
    GlobalUnlock(hmem);
    if (!OpenClipboard(owner)) { GlobalFree(hmem); return 0; }
    EmptyClipboard();
    if (!SetClipboardData(CF_UNICODETEXT, hmem)) { CloseClipboard(); GlobalFree(hmem); return 0; }
    CloseClipboard();   // le presse-papier possede hmem desormais
    return 1;
}

int fileops_properties(const char *path, HWND owner) {
    wchar_t w[1024];
    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 1024) <= 0) return 0;
    return SHObjectProperties(owner, SHOP_FILEPATH, w, NULL) ? 1 : 0;
}

int fileops_exists(const char *path) {
    wchar_t w[1024];
    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 1024) <= 0) return 0;
    return GetFileAttributesW(w) != INVALID_FILE_ATTRIBUTES;
}

int fileops_create_dir(const char *path) {
    if (mtp_is_path(path)) { app_toast("%s", tr(STR_MTP_READONLY)); return 0; }
    wchar_t w[1024];
    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 1024) <= 0) return 0;
    return CreateDirectoryW(w, NULL) != 0;
}

int fileops_create_file(const char *path) {
    if (mtp_is_path(path)) { app_toast("%s", tr(STR_MTP_READONLY)); return 0; }
    wchar_t w[1024];
    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 1024) <= 0) return 0;
    // CREATE_NEW : echoue si le fichier existe deja (pas d'ecrasement).
    HANDLE h = CreateFileW(w, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    CloseHandle(h);
    return 1;
}

void fileops_new_name(char *out, int cap, const char *stem, const char *ext, int n) {
    if (n <= 1) snprintf(out, (size_t)cap, "%s%s", stem, ext);
    else        snprintf(out, (size_t)cap, "%s (%d)%s", stem, n, ext);
}

void fileops_copy_name(char *out, int cap, const char *leaf, int n) {
    // Le suffixe de la langue choisie, comme l'Explorateur dans la sienne (" - Copy",
    // " - Kopie"...). Une copie faite dans une autre langue garde son suffixe et prend le
    // nouveau a la suite -- l'Explorateur fait de meme.
    const char *MARK = tr(STR_COPY_SUFFIX);
    int ml = (int)strlen(MARK);

    // Decoupe nom / extension (dernier '.' qui n'est pas en tete).
    int len = (int)strlen(leaf);
    int dot = -1;
    for (int i = 1; i < len; i++) if (leaf[i] == '.') dot = i;
    char stem[768], ext[64];
    if (dot > 0) {
        int sl = dot < (int)sizeof(stem) - 1 ? dot : (int)sizeof(stem) - 1;
        memcpy(stem, leaf, (size_t)sl); stem[sl] = 0;
        snprintf(ext, sizeof(ext), "%s", leaf + dot);
    } else {
        snprintf(stem, sizeof(stem), "%s", leaf);
        ext[0] = 0;
    }

    // base = stem sans un eventuel suffixe " - Copie" ou " - Copie (k)".
    int slen = (int)strlen(stem);
    int cut  = slen;                                   // longueur retenue de stem
    if (slen >= 4 && stem[slen - 1] == ')') {          // retire un " (digits)" final
        int p = slen - 2, digits = 0;
        while (p > 0 && stem[p] >= '0' && stem[p] <= '9') { p--; digits++; }
        if (digits > 0 && p >= 1 && stem[p] == '(' && stem[p - 1] == ' ') cut = p - 1;
    }
    char base[768];
    if (cut >= ml && memcmp(stem + cut - ml, MARK, (size_t)ml) == 0) {
        int bl = cut < (int)sizeof(base) - 1 ? cut : (int)sizeof(base) - 1;
        memcpy(base, stem, (size_t)bl); base[bl] = 0;  // deja un "... - Copie" : on le garde
    } else {
        snprintf(base, sizeof(base), "%s%s", stem, MARK);   // sinon on l'ajoute
    }

    if (n <= 1) snprintf(out, (size_t)cap, "%s%s", base, ext);
    else        snprintf(out, (size_t)cap, "%s (%d)%s", base, n, ext);
}

void fileops_shortcut_name(char *out, int cap, const char *leaf, int n) {
    // "C:\" n'a pas de nom de fichier : son dernier segment est "C:", dont le ':' est interdit.
    char base[768];
    int b = 0;
    for (const char *s = leaf; *s && b < (int)sizeof(base) - 1; s++) if (*s != ':') base[b++] = *s;
    base[b] = 0;
    if (n <= 1) snprintf(out, (size_t)cap, "%s%s.lnk", base, tr(STR_LNK_SUFFIX));
    else        snprintf(out, (size_t)cap, "%s%s (%d).lnk", base, tr(STR_LNK_SUFFIX), n);
}

int fileops_make_shortcuts(const char *const *targets, int count, const char *dest_dir) {
    // GUID locaux (uuid.lib pas garanti au link, meme parade que app/fileactions.c).
    static const GUID s_CLSID_ShellLink =
        { 0x00021401, 0x0000, 0x0000, { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
    static const GUID s_IID_IShellLinkW =
        { 0x000214F9, 0x0000, 0x0000, { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
    static const GUID s_IID_IPersistFile =
        { 0x0000010b, 0x0000, 0x0000, { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
    if (!targets || count <= 0 || !dest_dir || !dest_dir[0]) return 0;
    int made = 0;
    for (int i = 0; i < count; i++) {
        const char *t = targets[i];
        if (!t || !t[0]) continue;
        // Nom : celui de la cible, suffixe de la langue, sans ecraser un raccourci deja la.
        char tl[1024];
        snprintf(tl, sizeof(tl), "%s", t);
        size_t tlen = strlen(tl);
        while (tlen > 3 && tl[tlen - 1] == '\\') tl[--tlen] = 0;
        const char *bs = strrchr(tl, '\\');
        const char *leaf = bs && bs[1] ? bs + 1 : tl;
        char nm[800], lp[1024];
        int k = 1;
        for (; k < 1000; k++) {
            fileops_shortcut_name(nm, sizeof(nm), leaf, k);
            files_path_join(lp, sizeof(lp), dest_dir, nm);
            if (!fileops_exists(lp)) break;
        }
        if (k >= 1000) continue;
        wchar_t wt[1024], wl[1024];
        if (MultiByteToWideChar(CP_UTF8, 0, t, -1, wt, 1024) <= 0) continue;
        if (MultiByteToWideChar(CP_UTF8, 0, lp, -1, wl, 1024) <= 0) continue;
        IShellLinkW *sl = NULL;
        if (FAILED(CoCreateInstance(&s_CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER,
                                    &s_IID_IShellLinkW, (void **)&sl)) || !sl) continue;
        sl->lpVtbl->SetPath(sl, wt);
        // Dossier de travail = celui de la cible, comme les raccourcis faits par l'Explorateur :
        // un programme lance par le raccourci trouve ses fichiers a cote de lui.
        wchar_t wd[1024];
        wcsncpy_s(wd, 1024, wt, _TRUNCATE);
        wchar_t *wbs = wcsrchr(wd, L'\\');
        if (wbs && wbs > wd && wbs[1]) { if (wbs[-1] == L':') wbs[1] = 0; else *wbs = 0; sl->lpVtbl->SetWorkingDirectory(sl, wd); }
        IPersistFile *pf = NULL;
        if (SUCCEEDED(sl->lpVtbl->QueryInterface(sl, &s_IID_IPersistFile, (void **)&pf)) && pf) {
            if (SUCCEEDED(pf->lpVtbl->Save(pf, wl, TRUE))) made++;
            else LOG("raccourci : echec de l'ecriture de \"%s\"", lp);
            pf->lpVtbl->Release(pf);
        }
        sl->lpVtbl->Release(sl);
    }
    return made;
}

int fileops_paste_text(char *out, int cap) {
    if (!out || cap <= 0) return 0;
    out[0] = 0;
    if (!OpenClipboard(NULL)) return 0;
    int ok = 0;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    if (h) {
        const wchar_t *w = (const wchar_t *)GlobalLock(h);
        if (w) {
            int need = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
            if (need > 0) {
                char *tmp = (char *)malloc((size_t)need);
                if (tmp && WideCharToMultiByte(CP_UTF8, 0, w, -1, tmp, need, NULL, NULL) > 0) {
                    int n = (int)strlen(tmp);
                    if (n >= cap) {   // tronque a une frontiere de code point UTF-8
                        n = cap - 1;
                        while (n > 0 && ((unsigned char)tmp[n] & 0xC0) == 0x80) n--;
                    }
                    memcpy(out, tmp, (size_t)n);
                    out[n] = 0;
                    ok = 1;
                }
                free(tmp);
            }
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    return ok;
}


// =============================== § File de travaux ==========================================
// Les operations LONGUES (copier, deplacer, supprimer, coller) ne peuvent pas tourner sur le
// thread UI. Mesure faite avant ce changement, sur une copie de 9 000 fichiers : la fenetre
// n'etait pas "figee" au sens de Windows -- la boucle modale du shell pompe notre file de
// messages, donc pas d'ecran grise -- mais NOTRE chaine d'actions et NOTRE rendu etaient a
// l'arret pendant toute l'operation. Une touche envoyee en cours de copie ne prenait effet
// qu'a la fin. C'est ce que decrivent les utilisateurs par "impossible d'interagir".
//
// L'autre danger etait plus sournois : cette boucle modale RE-ENTRE dans notre WndProc pendant
// qu'une operation est en cours. On s'est deja fait avoir une fois (un choix de menu execute
// deux fois). Sortir l'operation du thread UI supprime la classe entiere.
//
// Execution EN SERIE : une operation a la fois, une boite de progression a la fois. Deux copies
// simultanees sur le meme disque ne vont pas plus vite, et empiler les boites du shell rendrait
// les confirmations illisibles.

typedef struct FopJob {
    FopJobKind      kind;
    wchar_t       **src;          // count pointeurs, chacun alloue
    wchar_t       **names;        // nom d'arrivee impose par element (NULL en usage normal ;
                                  // rempli par l'annulation d'un deplacement)
    wchar_t       **dsts;         // OU chemin d'arrivee complet par element (Reessayer)
    int             count;
    wchar_t         wdest[1024];
    char            dest8[1024];  // le calcul des noms uniques travaille en UTF-8
    HWND            owner;
    FopCtx          ctx;
    int            *sel;          // indices de resultats de recherche a retirer (peut etre NULL)
    int             sel_n;
    FopZip         *zip;          // FOPJ_ZIP : le travail d'archive (rendu dans FopDone.zip)
    struct FopJob  *next;
} FopJob;

static CRITICAL_SECTION   g_fop_lock;
static CONDITION_VARIABLE g_fop_cv;
static FopJob            *g_fop_head, *g_fop_tail;   // file FIFO des travaux
static FopDone           *g_fop_done_head, *g_fop_done_tail;
static int                g_fop_started;             // le worker a-t-il ete cree ?
static int                g_fop_inflight;            // 1 pendant PerformOperations
static HWND               g_fop_wake;                // fenetre a reveiller a la fin

static void fop_job_free(FopJob *j) {
    for (int i = 0; i < j->count; i++) free(j->src[i]);
    free(j->src);
    if (j->names) { for (int i = 0; i < j->count; i++) free(j->names[i]); free(j->names); }
    if (j->dsts)  { for (int i = 0; i < j->count; i++) free(j->dsts[i]);  free(j->dsts); }
    free(j->sel);
    fileops_zip_free(j->zip);
    free(j);
}

// Ensemble des noms DEJA ATTRIBUES dans le lot courant. Adressage ouvert, casse ignoree.
// Il existe pour un piege que seul le regroupement fait apparaitre : fileops_exists n'interroge
// que le DISQUE, et tant que l'operation n'a pas tourne, aucune destination n'y est encore.
// Deux sources de meme nom venant de dossiers differents recevraient donc la meme cible. Le
// collage fichier par fichier ne pouvait pas avoir ce defaut -- chaque copie atterrissait avant
// que la suivante ne soit nommee ; c'est precisement cette serialisation qu'on supprime.
typedef struct { char **slot; int cap; } NameSet;

static unsigned nset_hash(const char *s) {
    unsigned h = 2166136261u;
    for (; *s; s++) {
        unsigned c = (unsigned char)*s;
        if (c >= 'A' && c <= 'Z') c += 32;
        h = (h ^ c) * 16777619u;
    }
    return h;
}
// 1 = le nom etait libre (et vient d'etre pris) ; 0 = deja attribue dans ce lot.
static int nset_take(NameSet *ns, const char *s) {
    if (!ns->slot) return 1;              // pas de table : on ne bloque rien
    unsigned m = (unsigned)ns->cap - 1, i = nset_hash(s) & m;
    for (;;) {
        if (!ns->slot[i]) { ns->slot[i] = _strdup(s); return ns->slot[i] != NULL; }
        if (_stricmp(ns->slot[i], s) == 0) return 0;
        i = (i + 1) & m;
    }
}

// Collage par COPIE : chaque fichier va vers un nom unique ("photo.png" -> "photo - Copie.png"),
// et l'ensemble part en UNE operation shell.
//
// Il en partait une PAR FICHIER auparavant. Mesure sur 1000 fichiers d'un octet -- donc sans
// aucune donnee a deplacer, rien que la structure : 75 s en operations separees contre 3,2 s en
// un lot. L'essentiel de cet ecart n'est meme pas COM, c'est la machinerie de progression du
// shell montee et demontee mille fois. C'est ce que decrivent les utilisateurs qui collent un
// millier de photos et voient l'application "bloquee".
// --- Restauration depuis la corbeille --------------------------------------------------------
// Supprimer n'efface pas : l'element est DEPLACE dans la corbeille, ou il porte un nom interne
// ($R......ext) et ou son emplacement d'origine n'est plus qu'une propriete. Aucune API de
// fichiers ne le ramene donc -- IFileOperation ne sait pas ce que "restaurer" veut dire. Seul
// le shell le sait, et il l'expose par le verbe "undelete", celui-la meme que declenche le
// "Restaurer" de l'Explorateur.
//
// On enumere donc la corbeille, on reconnait nos elements a leur emplacement d'ORIGINE (le
// chemin d'avant suppression), et on invoque le verbe sur le lot.
//
// Le meme chemin peut y figurer PLUSIEURS fois : supprimer, recreer, resupprimer laisse deux
// entrees. On prend alors la plus RECENTE, en lisant la date de suppression que la corbeille
// publie comme colonne. Restaurer au hasard ressusciterait une version ancienne sans le dire.

// L'ouverture de la corbeille et la lecture de ses colonnes vivent dans fs/binview.c, partagees
// avec le listing de la vue corbeille.
//
// Invoque `verb` sur les entrees de la corbeille dont le chemin d'origine figure dans j->src :
// "undelete" les ramene (le "Restaurer" de l'Explorateur), "delete" les efface pour de bon (le
// shell pose alors lui-meme sa question). Renvoie 1 si le verbe a ete accepte.
static int fop_bin_verb(FopJob *j, const char *verb) {
    // Le worker n'a pas d'appartement COM en propre : shell_op_w en ouvre un le temps de son
    // appel et le referme. bin_open ouvre le notre, en STA, parce qu'un VERBE de menu
    // contextuel passe par des extensions du shell qui l'attendent.
    BinFolder b;
    if (!bin_open(&b)) return 0;
    IShellFolder *bin = (IShellFolder *)b.folder;
    IEnumIDList  *en = NULL;
    int ok = 0;

    // Meilleure entree trouvee pour chaque cible : celle dont la suppression est la plus recente.
    LPITEMIDLIST *best = (LPITEMIDLIST *)calloc((size_t)j->count, sizeof(LPITEMIDLIST));
    double       *when = (double *)calloc((size_t)j->count, sizeof(double));
    if (!best || !when) { free(best); free(when); goto done; }

    if (SUCCEEDED(bin->lpVtbl->EnumObjects(bin, NULL,
            SHCONTF_FOLDERS | SHCONTF_NONFOLDERS | SHCONTF_INCLUDEHIDDEN, &en)) && en) {
        LPITEMIDLIST child = NULL;
        ULONG got = 0;
        while (en->lpVtbl->Next(en, 1, &child, &got) == S_OK && got == 1) {
            wchar_t orig[1024];
            int matched = 0;
            if (bin_item_origin(&b, child, orig, 1024)) {
                for (int i = 0; i < j->count; i++) {
                    if (_wcsicmp(orig, j->src[i]) != 0) continue;
                    double t = bin_item_deleted(&b, child);
                    if (!best[i] || t >= when[i]) {
                        if (best[i]) CoTaskMemFree(best[i]);
                        best[i] = child; when[i] = t;
                        matched = 1;                 // possession transferee
                    }
                    break;
                }
            }
            if (!matched) CoTaskMemFree(child);
            child = NULL; got = 0;
        }
        en->lpVtbl->Release(en);
    }

    // Un seul lot : le shell n'affiche alors qu'une progression, et les elements reviennent
    // ensemble ou pas du tout.
    int n = 0;
    LPCITEMIDLIST *sel = (LPCITEMIDLIST *)calloc((size_t)j->count, sizeof(LPCITEMIDLIST));
    if (sel) {
        for (int i = 0; i < j->count; i++) if (best[i]) sel[n++] = best[i];
        if (n > 0) {
            IContextMenu *cm = NULL;
            if (SUCCEEDED(bin->lpVtbl->GetUIObjectOf(bin, j->owner, (UINT)n, sel,
                                                     &IID_IContextMenu, NULL, (void **)&cm)) && cm) {
                CMINVOKECOMMANDINFO ci;
                memset(&ci, 0, sizeof(ci));
                ci.cbSize = sizeof(ci);
                ci.hwnd   = j->owner;
                ci.lpVerb = verb;
                ci.nShow  = SW_SHOWNORMAL;
                ok = SUCCEEDED(cm->lpVtbl->InvokeCommand(cm, &ci));
                cm->lpVtbl->Release(cm);
            }
        }
        free(sel);
    }
    for (int i = 0; i < j->count; i++) if (best[i]) CoTaskMemFree(best[i]);
    free(best); free(when);

done:
    bin_close(&b);
    LOG("corbeille: %d element(s) demande(s), verbe %s -> %s", j->count, verb, ok ? "ok" : "echec");
    return ok;
}

// Vide la corbeille de TOUS les volumes. Le shell pose sa question et montre sa progression.
static int fop_bin_empty(FopJob *j) {
    HRESULT hr = SHEmptyRecycleBinW(j->owner, NULL, 0);
    LOG("corbeille: vidage -> 0x%08lx", (unsigned long)hr);
    return SUCCEEDED(hr);
}

// === Copies et deplacements par NOTRE moteur ==============================================
// fs/copyeng.c fait le travail ; ici, la colle avec la file : l'etat d'avancement que lit la carte,
// la question de conflit posee a l'interface (le worker attend la reponse), la Corbeille pour ce
// qui est remplace, les noms de copie, les echecs rendus avec le resultat (pour "Reessayer"), le
// journal, et le repli sur le shell pour ce que le moteur ne traite pas -- il le dit AVANT d'avoir
// rien touche, ou, pour un dossier protege, en rendant les elements restants : le shell sait
// demander l'elevation.
typedef struct {
    int              canceled;
    DWORD            err;
    char             errpath[512];
    struct FopFail  *fails;
    int              fails_n, fails_cap;
    int              verified;
} FopRunInfo;

typedef struct { MoveLog *log; FopRunInfo *info; } CpCtx;

static volatile LONG s_shell_copy;               // option : tout confier a Windows
static volatile LONG s_copy_verify;              // option : relire chaque fichier copie
void fileops_set_shell_copy(int on)  { InterlockedExchange(&s_shell_copy, on ? 1 : 0); }
void fileops_set_copy_verify(int on) { InterlockedExchange(&s_copy_verify, on ? 1 : 0); }

static CopyProgress   s_cp;
static INIT_ONCE      s_cp_once = INIT_ONCE_STATIC_INIT;
static SRWLOCK        s_cp_meta = SRWLOCK_INIT;  // protege les champs ci-dessous
static volatile LONG  s_cp_active;
static int            s_cp_move, s_cp_count;
static unsigned       s_cp_seq;
static char           s_cp_first[260], s_cp_dest[260];
static BOOL CALLBACK cp_init(PINIT_ONCE io, void *p, void **c) { (void)io; (void)p; (void)c; copyprogress_init(&s_cp); return TRUE; }

// Question de conflit en attente : posee par le worker, lue et tranchee par l'interface.
static SRWLOCK         s_q_lock = SRWLOCK_INIT;
static HANDLE          s_q_evt;
static volatile LONG   s_q_pending, s_q_answer, s_q_all;
static FopCopyQuestion s_q;
static int             s_q_sticky;   // reponse "pareil pour les suivants" du travail en cours

static void leaf8_of(const wchar_t *path, char *out, int cap) {
    size_t n = wcslen(path);
    while (n > 0 && path[n - 1] == L'\\') n--;
    size_t b = n;
    while (b > 0 && path[b - 1] != L'\\') b--;
    wchar_t tmp[260];
    size_t k = n - b < 259 ? n - b : 259;
    wmemcpy(tmp, path + b, k); tmp[k] = 0;
    if (WideCharToMultiByte(CP_UTF8, 0, tmp, -1, out, cap, NULL, NULL) <= 0) out[0] = 0;
}

static void cp_begin(int move, int count, const wchar_t *first, const wchar_t *dest) {
    InitOnceExecuteOnce(&s_cp_once, cp_init, NULL, NULL);
    AcquireSRWLockExclusive(&s_cp_meta);
    s_cp.done = s_cp.total = 0;
    s_cp.files_done = s_cp.files_total = 0;
    s_cp.cancel = s_cp.pause = 0;
    s_cp.scanning = 1;
    s_cp.verifying = 0;
    s_cp.paused_at = 0;
    s_cp.t0 = GetTickCount64();
    AcquireSRWLockExclusive(&s_cp.lock); s_cp.cur[0] = 0; ReleaseSRWLockExclusive(&s_cp.lock);
    s_cp_move = move; s_cp_count = count; s_cp_seq++;
    s_q_sticky = 0;
    leaf8_of(first, s_cp_first, sizeof(s_cp_first));
    leaf8_of(dest, s_cp_dest, sizeof(s_cp_dest));
    InterlockedExchange(&s_cp_active, 1);
    ReleaseSRWLockExclusive(&s_cp_meta);
}

static void cp_end(void) {
    AcquireSRWLockExclusive(&s_cp_meta);
    InterlockedExchange(&s_cp_active, 0);
    ReleaseSRWLockExclusive(&s_cp_meta);
}

int fileops_copy_queued(void) {
    if (!g_fop_started) return 0;
    int n = 0;
    EnterCriticalSection(&g_fop_lock);
    for (FopJob *j = g_fop_head; j; j = j->next)
        if (j->kind == FOPJ_COPY || j->kind == FOPJ_MOVE || j->kind == FOPJ_PASTE_COPY) n++;
    LeaveCriticalSection(&g_fop_lock);
    return n;
}

int fileops_copy_progress(FopCopyProgress *o) {
    if (!s_cp_active) return 0;
    AcquireSRWLockShared(&s_cp_meta);
    int on = s_cp_active != 0;
    if (on) {
        o->move = s_cp_move; o->count = s_cp_count; o->seq = s_cp_seq;
        o->paused = s_cp.pause != 0; o->scanning = s_cp.scanning != 0; o->verifying = s_cp.verifying != 0;
        o->done = (unsigned long long)s_cp.done; o->total = (unsigned long long)s_cp.total;
        o->files_done = (unsigned)s_cp.files_done; o->files_total = (unsigned)s_cp.files_total;
        o->t0 = s_cp.t0; o->paused_at = s_cp.paused_at;
        snprintf(o->first, sizeof(o->first), "%s", s_cp_first);
        snprintf(o->dest, sizeof(o->dest), "%s", s_cp_dest);
        AcquireSRWLockShared(&s_cp.lock);
        if (WideCharToMultiByte(CP_UTF8, 0, s_cp.cur, -1, o->cur, sizeof(o->cur), NULL, NULL) <= 0) o->cur[0] = 0;
        ReleaseSRWLockShared(&s_cp.lock);
    }
    ReleaseSRWLockShared(&s_cp_meta);
    if (on) o->queued = fileops_copy_queued();
    return on;
}

void fileops_copy_cancel(void) { if (s_cp_active) { InterlockedExchange(&s_cp.cancel, 1); InterlockedExchange(&s_cp.pause, 0); } }
void fileops_copy_pause(int on) { if (s_cp_active) InterlockedExchange(&s_cp.pause, on ? 1 : 0); }
void fileops_copy_shutdown(DWORD ms) {
    if (!s_cp_active) return;
    fileops_copy_cancel();   // une question en attente se lache aussi (cf. cp_ask)
    for (DWORD w = 0; w < ms && s_cp_active; w += 10) Sleep(10);
}

void fileops_err_text(unsigned long err, char *out, int cap) {
    wchar_t w[512];
    DWORD n = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, err, 0, w, 512, NULL);
    while (n > 0 && (w[n - 1] == L'\r' || w[n - 1] == L'\n' || w[n - 1] == L' ' || w[n - 1] == L'.')) w[--n] = 0;
    if (n == 0 || WideCharToMultiByte(CP_UTF8, 0, w, -1, out, cap, NULL, NULL) <= 0)
        snprintf(out, (size_t)cap, "0x%08lx", err);
}

// --- Question de conflit -------------------------------------------------------------------
int fileops_copy_question(FopCopyQuestion *q) {
    if (!s_q_pending) return 0;
    AcquireSRWLockShared(&s_q_lock);
    *q = s_q;
    ReleaseSRWLockShared(&s_q_lock);
    return 1;
}

void fileops_copy_answer(int act, int all) {
    if (!s_q_pending || !s_q_evt) return;
    InterlockedExchange(&s_q_all, all ? 1 : 0);
    InterlockedExchange(&s_q_answer, act);
    SetEvent(s_q_evt);
}

// Sur le worker : publie la question, reveille l'interface, attend sa reponse (ou l'abandon).
static CeAct cp_ask(void *ctx, const wchar_t *src, const wchar_t *dst, int sdir, int ddir, int left) {
    (void)ctx;
    if (s_q_sticky) return (CeAct)s_q_sticky;
    if (!s_q_evt) s_q_evt = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!s_q_evt) return CE_ACT_CANCEL;
    AcquireSRWLockExclusive(&s_q_lock);
    if (WideCharToMultiByte(CP_UTF8, 0, src, -1, s_q.src, sizeof(s_q.src), NULL, NULL) <= 0) s_q.src[0] = 0;
    if (WideCharToMultiByte(CP_UTF8, 0, dst, -1, s_q.dst, sizeof(s_q.dst), NULL, NULL) <= 0) s_q.dst[0] = 0;
    s_q.src_dir = sdir; s_q.dst_dir = ddir; s_q.left = left; s_q.move = s_cp_move; s_q.seq++;
    ReleaseSRWLockExclusive(&s_q_lock);
    InterlockedExchange(&s_q_answer, 0);
    InterlockedExchange(&s_q_all, 0);
    ResetEvent(s_q_evt);
    InterlockedExchange(&s_q_pending, 1);
    if (g_fop_wake) PostMessageA(g_fop_wake, WM_APP, 0, 0);
    while (WaitForSingleObject(s_q_evt, 100) != WAIT_OBJECT_0)
        if (s_cp.cancel) { InterlockedExchange(&s_q_answer, CE_ACT_CANCEL); break; }
    InterlockedExchange(&s_q_pending, 0);
    if (g_fop_wake) PostMessageA(g_fop_wake, WM_APP, 0, 0);
    CeAct a = (CeAct)s_q_answer;
    if (a < CE_ACT_REPLACE || a > CE_ACT_CANCEL) a = CE_ACT_CANCEL;
    if (s_q_all && a != CE_ACT_CANCEL) s_q_sticky = (int)a;
    return a;
}

// --- Rappels du moteur ----------------------------------------------------------------------
static void cp_on_done(void *ctx, const wchar_t *src, const wchar_t *dst) {
    char s8[1024], d8[1024];
    if (WideCharToMultiByte(CP_UTF8, 0, src, -1, s8, sizeof(s8), NULL, NULL) > 0 &&
        WideCharToMultiByte(CP_UTF8, 0, dst, -1, d8, sizeof(d8), NULL, NULL) > 0)
        movelog_add(((CpCtx *)ctx)->log, s8, d8);
}

static void cp_on_fail(void *ctx, const wchar_t *src, const wchar_t *dst, DWORD err) {
    FopRunInfo *in = ((CpCtx *)ctx)->info;
    if (in->fails_n == in->fails_cap) {
        int nc = in->fails_cap ? in->fails_cap * 2 : 16;
        struct FopFail *nv = (struct FopFail *)realloc(in->fails, sizeof(struct FopFail) * (size_t)nc);
        if (!nv) return;
        in->fails = nv; in->fails_cap = nc;
    }
    struct FopFail *f = &in->fails[in->fails_n++];
    if (WideCharToMultiByte(CP_UTF8, 0, src, -1, f->src, sizeof(f->src), NULL, NULL) <= 0) f->src[0] = 0;
    if (WideCharToMultiByte(CP_UTF8, 0, dst, -1, f->dst, sizeof(f->dst), NULL, NULL) <= 0) f->dst[0] = 0;
    f->err = err;
    LOG("copie: echec sur \"%ls\" (erreur %lu), la copie continue", src, (unsigned long)err);
}

// Ce qui est remplace part a la CORBEILLE : un remplacement ne doit pas etre plus destructeur que
// ce que l'utilisateur a demande -- s'il s'est trompe, l'ancien se recupere.
static int cp_recycle(void *ctx, const wchar_t *path) {
    (void)ctx;
    const wchar_t *one[1] = { path };
    return shell_op_w(FOP_DELETE, one, 1, NULL, NULL, NULL, FOF_NO_UI, NULL, NULL, NULL);
}

// Copie sur elle-meme : "x - Copie.txt", le meme nom que le collage.
static void cp_self_name(void *ctx, const wchar_t *leaf, int k, wchar_t *out, int cap) {
    (void)ctx;
    char l8[768], o8[800];
    if (WideCharToMultiByte(CP_UTF8, 0, leaf, -1, l8, sizeof(l8), NULL, NULL) <= 0) { out[0] = 0; return; }
    fileops_copy_name(o8, sizeof(o8), l8, k);
    if (MultiByteToWideChar(CP_UTF8, 0, o8, -1, out, cap) <= 0) out[0] = 0;
}

// Repli sur le shell d'elements vises par leur chemin d'arrivee COMPLET (Reessayer) : un appel
// par element, chacun avec son dossier et son nom.
static int shell_pairs(FopKind sk, wchar_t **srcs, wchar_t **dsts, int n, HWND owner, MoveLog *log, int *skipped) {
    int ok = 1;
    for (int i = 0; i < n; i++) {
        wchar_t dir[1024];
        wcsncpy_s(dir, 1024, dsts[i], _TRUNCATE);
        wchar_t *bs = wcsrchr(dir, L'\\');
        if (!bs) { ok = 0; continue; }
        *bs = 0;
        const wchar_t *nm[1] = { dsts[i] + (bs + 1 - dir) };
        const wchar_t *one[1] = { srcs[i] };
        if (!shell_op_w(sk, one, 1, dir, NULL, nm, 0, owner, log, skipped)) ok = 0;
    }
    return ok;
}

static int fop_copy_run(FopJob *j, wchar_t **srcs, wchar_t **names, wchar_t **dsts, int n, int move,
                        DWORD shell_extra, MoveLog *log, int *skipped, FopRunInfo *info) {
    FopKind sk = move ? FOP_MOVE : FOP_COPY;
    if (s_shell_copy) {
        if (dsts) return shell_pairs(sk, srcs, dsts, n, j->owner, log, skipped);
        return shell_op_w(sk, (const wchar_t *const *)srcs, n, j->wdest, NULL,
                          (const wchar_t *const *)names, shell_extra, j->owner, log, skipped);
    }
    cp_begin(move, n, srcs[0], dsts ? dsts[0] : j->wdest);
    CpCtx cc = { log, info };
    CopyReq r;
    memset(&r, 0, sizeof(r));
    r.src = (const wchar_t *const *)srcs; r.names = (const wchar_t *const *)names;
    r.dsts = (const wchar_t *const *)dsts; r.n = n;
    r.dest = j->wdest; r.move = move; r.verify = s_copy_verify != 0; r.pr = &s_cp;
    r.ctx = &cc; r.on_done = cp_on_done; r.on_fail = cp_on_fail; r.ask = cp_ask;
    r.self_name = cp_self_name; r.recycle = cp_recycle;
    CopyResult res;
    CeStatus st = copyeng_run(&r, &res);
    cp_end();
    info->verified = res.verified;
    switch (st) {
        case CE_OK:
            return res.failed == 0;
        case CE_FALLBACK:
            LOG("copie: confiee a Windows (%s), %d element(s)",
                res.why == CEF_INSIDE ? "dossier dans lui-meme" : res.why == CEF_LINK ? "lien ou jonction" : "chemin", n);
            if (dsts) return shell_pairs(sk, srcs, dsts, n, j->owner, log, skipped);
            return shell_op_w(sk, (const wchar_t *const *)srcs, n, j->wdest, NULL,
                              (const wchar_t *const *)names, shell_extra, j->owner, log, skipped);
        case CE_DENIED:
            LOG("copie: acces refuse sur \"%ls\", %d element(s) restant(s) confies a Windows", res.path, n - res.at);
            if (dsts) return shell_pairs(sk, srcs + res.at, dsts + res.at, n - res.at, j->owner, log, skipped);
            return shell_op_w(sk, (const wchar_t *const *)(srcs + res.at), n - res.at, j->wdest, NULL,
                              names ? (const wchar_t *const *)(names + res.at) : NULL, shell_extra,
                              j->owner, log, skipped);
        case CE_CANCELED:
            info->canceled = 1;
            return 0;
        case CE_ERROR:
        default:
            info->err = res.err;
            if (WideCharToMultiByte(CP_UTF8, 0, res.path, -1, info->errpath, sizeof(info->errpath), NULL, NULL) <= 0)
                info->errpath[0] = 0;
            LOG("copie: arret sur \"%ls\" (erreur %lu)", res.path, (unsigned long)res.err);
            return 0;
    }
}

static int fop_paste_copy(FopJob *j, MoveLog *log, int *out_skipped, FopRunInfo *info) {
    size_t ddl = strlen(j->dest8);
    int has_sep = ddl > 0 && (j->dest8[ddl - 1] == '\\' || j->dest8[ddl - 1] == '/');
    int ok = 1, n = 0;

    wchar_t **names = (wchar_t **)calloc((size_t)j->count, sizeof(wchar_t *));
    wchar_t **srcs  = (wchar_t **)calloc((size_t)j->count, sizeof(wchar_t *));
    if (!names || !srcs) { free(names); free(srcs); return 0; }

    NameSet ns = { NULL, 64 };
    while (ns.cap < j->count * 2) ns.cap <<= 1;
    ns.slot = (char **)calloc((size_t)ns.cap, sizeof(char *));

    // 1) Nommer toutes les destinations (sondage disque + noms deja pris dans ce lot).
    for (int i = 0; i < j->count; i++) {
        if (!j->src[i]) { ok = 0; continue; }
        const wchar_t *bs = wcsrchr(j->src[i], L'\\');
        const wchar_t *leafw = bs ? bs + 1 : j->src[i];

        char leaf8[768];
        if (WideCharToMultiByte(CP_UTF8, 0, leafw, -1, leaf8, sizeof(leaf8), NULL, NULL) <= 0)
            { ok = 0; continue; }

        char cand[800], tgt8[1100];
        snprintf(cand, sizeof(cand), "%s", leaf8);
        snprintf(tgt8, sizeof(tgt8), has_sep ? "%s%s" : "%s\\%s", j->dest8, cand);
        int k = 1;
        while (fileops_exists(tgt8) || !nset_take(&ns, cand)) {
            fileops_copy_name(cand, sizeof(cand), leaf8, k++);
            snprintf(tgt8, sizeof(tgt8), has_sep ? "%s%s" : "%s\\%s", j->dest8, cand);
        }

        wchar_t *nw = (wchar_t *)malloc(1024 * sizeof(wchar_t));
        if (!nw) { ok = 0; continue; }
        if (MultiByteToWideChar(CP_UTF8, 0, cand, -1, nw, 1024) <= 0) { free(nw); ok = 0; continue; }
        names[n] = nw;
        srcs[n]  = j->src[i];
        n++;
    }

    // 2) Un seul lot pour tout le monde : une boite de progression, un Ctrl+Z.
    //
    // FOF_RENAMEONCOLLISION est un FILET, pas la regle : les noms ci-dessus sont deja uniques
    // au moment ou on les calcule. Il ne peut donc se declencher que si un AUTRE programme
    // cree le fichier entre notre sondage et la copie. Cette course existe -- elle est juste
    // etroite -- et sans le drapeau elle ferait surgir une boite de conflit au milieu d'un
    // collage de mille fichiers, sur un thread de travail, pour une raison incomprehensible
    // vue de l'utilisateur. Le shell choisit alors un nom lui-meme et l'operation continue.
    // Il ne change RIEN au nommage courant : c'est le notre qui s'applique, il n'a pas
    // l'occasion de s'exprimer. Reserve a CE chemin -- deplacer ou renommer sur un nom deja
    // pris doit continuer de poser la question.
    if (n > 0 && !fop_copy_run(j, srcs, names, NULL, n, 0, FOF_RENAMEONCOLLISION, log, out_skipped, info)) ok = 0;

    for (int i = 0; i < n; i++) free(names[i]);
    // `ns.slot` peut etre nul (calloc rate) : nset_take le tolere deja en ne bloquant aucun
    // nom, le nettoyage doit le tolerer aussi.
    if (ns.slot) for (int i = 0; i < ns.cap; i++) free(ns.slot[i]);
    free(ns.slot); free(names); free(srcs);
    return ok;
}

// Definie plus bas, avec le reste de la suppression definitive.
static int fop_delete_perm(FopJob *j, int *out_done);
static int fop_zip(FopZip *z, HWND owner);   // plus bas, avec le reste des archives

static DWORD WINAPI fop_worker(LPVOID arg) {
    (void)arg;
    // Appartement CLOISONNE : c'est celui qu'attendent les extensions du shell qui s'inserent
    // dans les copies. Ce thread heberge des boites de dialogue, il doit donc aussi POMPER --
    // sans quoi un appel entrant depuis un autre appartement se bloquerait sur nous.
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    for (;;) {
        EnterCriticalSection(&g_fop_lock);
        while (!g_fop_head)
            SleepConditionVariableCS(&g_fop_cv, &g_fop_lock, INFINITE);
        FopJob *j = g_fop_head;
        g_fop_head = j->next;
        if (!g_fop_head) g_fop_tail = NULL;
        g_fop_inflight = 1;
        LeaveCriticalSection(&g_fop_lock);

        int ok = 0;
        int skipped = 0;   // sources ecartees faute d'un nom que le shell sache designer
        int done_perm = 0; // elements REELLEMENT effaces par la suppression definitive
        // Journal de ce que le shell a REELLEMENT fait. Renseigne pour les deplacements comme
        // pour les copies : c'est de la que l'annulation tire les chemins d'arrivee, noms
        // resolus par le shell compris.
        MoveLog mlog = { NULL, 0, 0 };
        FopRunInfo info;
        memset(&info, 0, sizeof(info));
        switch (j->kind) {
            case FOPJ_DELETE:
                ok = shell_op_w(FOP_DELETE, (const wchar_t *const *)j->src, j->count, NULL, NULL, NULL, 0, j->owner, &mlog, &skipped);
                break;
            case FOPJ_RESTORE:
                ok = fop_bin_verb(j, "undelete");   // le verbe du "Restaurer" de l'Explorateur
                break;
            case FOPJ_BIN_PURGE:
                ok = fop_bin_verb(j, "delete");     // hors de la corbeille, il n'y a plus rien
                break;
            case FOPJ_BIN_EMPTY:
                ok = fop_bin_empty(j);
                break;
            case FOPJ_COPY:
                ok = fop_copy_run(j, j->src, NULL, j->dsts, j->count, 0, 0, &mlog, &skipped, &info);
                break;
            case FOPJ_MOVE:
                ok = fop_copy_run(j, j->src, j->names, j->dsts, j->count, 1, 0, &mlog, &skipped, &info);
                break;
            case FOPJ_PASTE_COPY:
                ok = fop_paste_copy(j, &mlog, &skipped, &info);
                break;
            case FOPJ_DELETE_PERM:
                // Rien a journaliser : il n'y a plus rien a ramener. `mlog` reste vide, donc
                // l'appelant n'enregistrera pas d'annulation -- et c'est la verite.
                ok = fop_delete_perm(j, &done_perm);
                break;
            case FOPJ_ZIP:
                ok = fop_zip(j->zip, j->owner);
                break;
        }

        FopDone *d = (FopDone *)calloc(1, sizeof(FopDone));
        if (d) {
            d->kind  = (int)j->kind;
            d->ok    = ok;
            d->no_journal = j->ctx.no_journal;
            d->skipped = skipped;
            // Pour une suppression definitive, `count` dit ce qui est REELLEMENT parti, et non ce
            // qu'on avait demande : c'est le seul cas irreversible, annoncer un chiffre trop haut
            // ferait croire a une perte qui n'a pas eu lieu.
            d->count = (j->kind == FOPJ_DELETE_PERM) ? done_perm : j->count;
            d->pane  = j->ctx.pane;
            d->gen   = j->ctx.gen;
            snprintf(d->toast, sizeof(d->toast), "%s", j->ctx.toast);
            snprintf(d->dir,   sizeof(d->dir),   "%s", j->ctx.dir);
            d->sel   = j->sel;  d->sel_n = j->sel_n;
            j->sel   = NULL;    j->sel_n = 0;   // possession transferee au resultat
            d->moves = mlog.v;  d->moves_n = mlog.n;
            mlog.v   = NULL;    mlog.n = 0;     // idem : le journal part avec le resultat
            d->zip   = j->zip;  j->zip = NULL;  // idem : le travail d'archive revient a l'appelant
            d->canceled = info.canceled;
            d->err      = info.err;
            snprintf(d->errpath, sizeof(d->errpath), "%s", info.errpath);
            d->fails    = info.fails;   d->fails_n = info.fails_n;   // possession transferee
            info.fails  = NULL;
            d->verified = info.verified;
        }
        free(mlog.v);   // sans resultat a porter, le journal n'a plus de destinataire
        free(info.fails);

        EnterCriticalSection(&g_fop_lock);
        g_fop_inflight = 0;
        if (d) {
            if (g_fop_done_tail) g_fop_done_tail->next = d; else g_fop_done_head = d;
            g_fop_done_tail = d;
        }
        LeaveCriticalSection(&g_fop_lock);

        fop_job_free(j);
        if (g_fop_wake) PostMessageA(g_fop_wake, WM_APP, 0, 0);
    }
}

// Empile un travail. `src` : tableau de `count` chemins larges DEJA alloues -- la file en prend
// possession, y compris le tableau lui-meme.
static void fop_submit(FopJobKind kind, wchar_t **src, wchar_t **names, int count,
                       const char *dest8,
                       HWND owner, const FopCtx *ctx, int *sel, int sel_n) {
    // Compactage : une allocation de chemin a pu echouer en amont, et shell_op_w
    // dereferencerait le trou. Les noms suivent leur chemin, sinon ils se decaleraient.
    int w = 0;
    for (int i = 0; i < count; i++) {
        if (!src || !src[i]) continue;
        src[w] = src[i];
        if (names) names[w] = names[i];
        w++;
    }
    count = w;
    // Vider la corbeille ne vise aucun chemin : c'est le seul travail qui part sans source.
    if (count <= 0 && kind != FOPJ_BIN_EMPTY) { free(src); free(names); free(sel); return; }
    FopJob *j = (FopJob *)calloc(1, sizeof(FopJob));
    if (!j) {
        for (int i = 0; i < count; i++) free(src[i]);
        free(src);
        if (names) { for (int i = 0; i < count; i++) free(names[i]); free(names); }
        free(sel);
        return;
    }
    j->kind  = kind;
    j->src   = src;
    j->names = names;
    j->count = count;
    j->owner = owner;
    j->sel   = sel;
    j->sel_n = sel_n;
    if (ctx) j->ctx = *ctx;
    if (dest8 && dest8[0]) {
        snprintf(j->dest8, sizeof(j->dest8), "%s", dest8);
        MultiByteToWideChar(CP_UTF8, 0, dest8, -1, j->wdest, 1024);
    }
    if (owner) g_fop_wake = owner;

    EnterCriticalSection(&g_fop_lock);
    if (g_fop_tail) g_fop_tail->next = j; else g_fop_head = j;
    g_fop_tail = j;
    LeaveCriticalSection(&g_fop_lock);
    WakeConditionVariable(&g_fop_cv);
}

// Convertit des chemins UTF-8 en tableau large alloue (une allocation par chemin : la file les
// garde bien apres le retour, et les appelants passent des pointeurs vers l'arene de frame, qui
// est recyclee des la frame suivante).
static wchar_t **fop_widen(const char *const *paths, int count, int *out_n) {
    wchar_t **w = (wchar_t **)calloc((size_t)count, sizeof(wchar_t *));
    if (!w) { *out_n = 0; return NULL; }
    int n = 0;
    for (int i = 0; i < count; i++) {
        int need = MultiByteToWideChar(CP_UTF8, 0, paths[i], -1, NULL, 0);
        if (need <= 0) continue;
        w[n] = (wchar_t *)malloc((size_t)need * sizeof(wchar_t));
        if (!w[n]) break;
        MultiByteToWideChar(CP_UTF8, 0, paths[i], -1, w[n], need);
        n++;
    }
    *out_n = n;
    return w;
}

void fileops_start(HWND wake) {
    if (g_fop_started) return;
    g_fop_started = 1;
    g_fop_wake = wake;
    InitializeCriticalSection(&g_fop_lock);
    InitializeConditionVariable(&g_fop_cv);
    HANDLE t = CreateThread(NULL, 0, fop_worker, NULL, 0, NULL);
    // Sans ce fil, chaque copie ou suppression partirait en file pour toujours, rouet compris.
    // Un fil refuse au demarrage = memoire deja epuisee : arret PAR LE RAPPORT.
    if (!t) mem_fatal(0);
    CloseHandle(t);
}

// --- Suppression DEFINITIVE, par l'API fichier ------------------------------------------------
// Le shell n'intervient pas. C'est la seule voie pour les noms qu'il ne sait pas designer -- et
// pour eux la corbeille est de toute facon hors d'atteinte, puisque lui seul sait y envoyer.
//
// Trois regles, chacune pour un degat precis :
//   1. On ne SUIT PAS les points de reparse. Descendre dans une jonction effacerait le contenu
//      du dossier qu'elle designe, ailleurs sur le disque. On retire le lien, jamais sa cible.
//   2. L'attribut LECTURE SEULE est leve avant d'essayer. L'utilisateur vient de confirmer une
//      suppression definitive ; buter sur un drapeau reposerait une question deja tranchee.
//   3. Le chemin se batit EN PLACE dans un tampon partage. Une copie par niveau ferait payer la
//      profondeur deux fois -- en pile et en recopie.
//
// La recursion porte un WIN32_FIND_DATAW par niveau, soit pres de 600 octets de pile : passe le
// millier de niveaux on menacerait la pile du worker. On s'arrete a FOP_DEPTH_MAX et on le DIT.
// Un arbre aussi profond ne s'obtient pas par les moyens ordinaires, et l'effacer a moitie en
// silence serait pire que de refuser.
#define FOP_DEPTH_MAX 512

static int fop_delete_tree_w(wchar_t *wpath, int len, int cap, int depth) {
    DWORD att = GetFileAttributesW(wpath);
    if (att == INVALID_FILE_ATTRIBUTES) return 0;
    if (att & FILE_ATTRIBUTE_READONLY)
        SetFileAttributesW(wpath, att & ~(DWORD)FILE_ATTRIBUTE_READONLY);

    if (!(att & FILE_ATTRIBUTE_DIRECTORY)) return DeleteFileW(wpath) != 0;
    // Jonction ou lien : c'est LUI qu'on retire. RemoveDirectory ne touche pas la cible.
    if (att & FILE_ATTRIBUTE_REPARSE_POINT) return RemoveDirectoryW(wpath) != 0;
    if (depth >= FOP_DEPTH_MAX) {
        LOG("suppression definitive: arbre trop profond (%d niveaux), arret -- \"%ls\"",
            FOP_DEPTH_MAX, wpath);
        return 0;
    }
    if (len + 3 >= cap) return 0;

    wpath[len] = L'\\'; wpath[len + 1] = L'*'; wpath[len + 2] = 0;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW(wpath, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL, 0);
    int ok = 1;
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (fd.cFileName[0] == L'.' &&
                (fd.cFileName[1] == 0 || (fd.cFileName[1] == L'.' && fd.cFileName[2] == 0))) continue;
            int nl = len;
            wpath[nl++] = L'\\';
            int k = 0;
            while (fd.cFileName[k] && nl < cap - 1) wpath[nl++] = fd.cFileName[k++];
            if (fd.cFileName[k]) { ok = 0; continue; }   // ne tient pas : on n'invente pas un nom
            wpath[nl] = 0;
            if (!fop_delete_tree_w(wpath, nl, cap, depth + 1)) ok = 0;
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    wpath[len] = 0;                       // le tampon redevient le chemin du dossier
    if (!RemoveDirectoryW(wpath)) ok = 0;
    return ok;
}

// Prefixe "\\?\" un chemin DEJA large. files_long_wpath part d'UTF-8 ; ici la source vient de
// fop_widen, on ne va pas repasser par une conversion pour ajouter quatre caracteres.
static int fop_ext_w(const wchar_t *src, wchar_t *out, int cap) {
    if (!src || !src[0] || cap < 8) return 0;
    const wchar_t *pre = L"";
    const wchar_t *body = src;
    if (src[0] == L'\\' && src[1] == L'\\' && src[2] == L'?' && src[3] == L'\\') pre = L"";
    else if (src[0] == L'\\' && src[1] == L'\\') { pre = L"\\\\?\\UNC\\"; body = src + 2; }
    else if (src[0] && src[1] == L':')           { pre = L"\\\\?\\"; }
    else return 0;                        // chemin relatif : on ne devine pas la base
    int i = 0;
    while (*pre && i < cap - 1) out[i++] = *pre++;
    while (*body && i < cap - 1) out[i++] = *body++;
    if (*body) return 0;                  // tronque : on prefere ne rien supprimer
    out[i] = 0;
    return i;
}

static int fop_delete_perm(FopJob *j, int *out_done) {
    int cap = 32768;
    wchar_t *buf = (wchar_t *)malloc(sizeof(wchar_t) * (size_t)cap);
    if (!buf) return 0;
    int ok = 1, done = 0;
    for (int i = 0; i < j->count; i++) {
        int len = fop_ext_w(j->src[i], buf, cap);
        if (len <= 0) { ok = 0; continue; }
        if (fop_delete_tree_w(buf, len, cap, 0)) done++;
        else { ok = 0; LOG("suppression definitive refusee -- \"%ls\"", j->src[i]); }
    }
    free(buf);
    if (out_done) *out_done = done;
    return ok;
}

void fileops_delete_permanent(const char *const *paths, int count, HWND owner,
                              const FopCtx *ctx, const int *sel, int sel_n) {
    if (mtp_refuse(paths, count, NULL)) return;
    int n = 0;
    wchar_t **w = fop_widen(paths, count, &n);
    int *s2 = NULL;
    if (sel && sel_n > 0) {
        s2 = (int *)malloc(sizeof(int) * (size_t)sel_n);
        if (s2) memcpy(s2, sel, sizeof(int) * (size_t)sel_n); else sel_n = 0;
    }
    fop_submit(FOPJ_DELETE_PERM, w, NULL, n, NULL, owner, ctx, s2, s2 ? sel_n : 0);
}

void fileops_delete(const char *const *paths, int count, HWND owner,
                    const FopCtx *ctx, const int *sel, int sel_n) {
    if (mtp_refuse(paths, count, NULL)) return;
    int n = 0;
    wchar_t **w = fop_widen(paths, count, &n);
    int *s2 = NULL;
    if (sel && sel_n > 0) {
        s2 = (int *)malloc(sizeof(int) * (size_t)sel_n);
        if (s2) memcpy(s2, sel, sizeof(int) * (size_t)sel_n); else sel_n = 0;
    }
    fop_submit(FOPJ_DELETE, w, NULL, n, NULL, owner, ctx, s2, s2 ? sel_n : 0);
}

// Soumet un travail sur la corbeille vise par chemins d'ORIGINE (ramener ou effacer).
static void fop_submit_bin(FopJobKind kind, const char *const *orig_paths, int count,
                           HWND owner, const FopCtx *ctx) {
    if (count <= 0 || !orig_paths) return;
    wchar_t **w = (wchar_t **)calloc((size_t)count, sizeof(wchar_t *));
    if (!w) return;
    int n = 0;
    for (int i = 0; i < count; i++) {
        if (!orig_paths[i] || !orig_paths[i][0]) continue;
        wchar_t *q = (wchar_t *)malloc(sizeof(wchar_t) * 1024);
        if (!q) continue;
        if (MultiByteToWideChar(CP_UTF8, 0, orig_paths[i], -1, q, 1024) <= 0) { free(q); continue; }
        w[n++] = q;
    }
    if (n <= 0) { free(w); return; }
    fop_submit(kind, w, NULL, n, NULL, owner, ctx, NULL, 0);
}

// Ramene depuis la corbeille les elements dont le chemin d'ORIGINE est donne.
void fileops_restore(const char *const *orig_paths, int count, HWND owner, const FopCtx *ctx) {
    fop_submit_bin(FOPJ_RESTORE, orig_paths, count, owner, ctx);
}

void fileops_bin_purge(const char *const *orig_paths, int count, HWND owner, const FopCtx *ctx) {
    fop_submit_bin(FOPJ_BIN_PURGE, orig_paths, count, owner, ctx);
}

void fileops_bin_empty(HWND owner, const FopCtx *ctx) {
    fop_submit(FOPJ_BIN_EMPTY, NULL, NULL, 0, NULL, owner, ctx, NULL, 0);
}

// Deplace `count` elements vers `dest_dir` en IMPOSANT a chacun son nom d'arrivee.
void fileops_move_named(const char *const *paths, const char *const *names, int count,
                        const char *dest_dir, HWND owner, const FopCtx *ctx) {
    if (count <= 0 || !paths || !names) return;
    if (mtp_refuse(paths, count, dest_dir)) return;
    wchar_t **w = (wchar_t **)calloc((size_t)count, sizeof(wchar_t *));
    wchar_t **nm = (wchar_t **)calloc((size_t)count, sizeof(wchar_t *));
    if (!w || !nm) { free(w); free(nm); return; }
    int n = 0;
    for (int i = 0; i < count; i++) {
        if (!paths[i] || !names[i]) continue;
        wchar_t *p = (wchar_t *)malloc(sizeof(wchar_t) * 1024);
        wchar_t *q = (wchar_t *)malloc(sizeof(wchar_t) * 260);
        if (!p || !q) { free(p); free(q); continue; }
        if (MultiByteToWideChar(CP_UTF8, 0, paths[i], -1, p, 1024) <= 0 ||
            MultiByteToWideChar(CP_UTF8, 0, names[i], -1, q, 260) <= 0) { free(p); free(q); continue; }
        w[n] = p; nm[n] = q; n++;
    }
    if (n <= 0) { free(w); free(nm); return; }
    fop_submit(FOPJ_MOVE, w, nm, n, dest_dir, owner, ctx, NULL, 0);
}

// Reessayer : chaque element vise par son chemin d'arrivee complet. Un seul travail, en file.
void fileops_copy_retry(const struct FopFail *f, int n, int move, HWND owner, const FopCtx *ctx) {
    if (n <= 0 || !f) return;
    FopJob *j = (FopJob *)calloc(1, sizeof(FopJob));
    wchar_t **src = (wchar_t **)calloc((size_t)n, sizeof(wchar_t *));
    wchar_t **dst = (wchar_t **)calloc((size_t)n, sizeof(wchar_t *));
    if (!j || !src || !dst) { free(j); free(src); free(dst); return; }
    int k = 0;
    for (int i = 0; i < n; i++) {
        int ns = MultiByteToWideChar(CP_UTF8, 0, f[i].src, -1, NULL, 0);
        int nd = MultiByteToWideChar(CP_UTF8, 0, f[i].dst, -1, NULL, 0);
        if (ns <= 0 || nd <= 0) continue;
        src[k] = (wchar_t *)malloc(sizeof(wchar_t) * (size_t)ns);
        dst[k] = (wchar_t *)malloc(sizeof(wchar_t) * (size_t)nd);
        if (!src[k] || !dst[k]) { free(src[k]); free(dst[k]); src[k] = dst[k] = NULL; continue; }
        MultiByteToWideChar(CP_UTF8, 0, f[i].src, -1, src[k], ns);
        MultiByteToWideChar(CP_UTF8, 0, f[i].dst, -1, dst[k], nd);
        k++;
    }
    if (k == 0) { free(j); free(src); free(dst); return; }
    j->kind = move ? FOPJ_MOVE : FOPJ_COPY;
    j->src = src; j->dsts = dst; j->count = k;
    j->owner = owner;
    if (ctx) j->ctx = *ctx;
    if (owner) g_fop_wake = owner;
    EnterCriticalSection(&g_fop_lock);
    if (g_fop_tail) g_fop_tail->next = j; else g_fop_head = j;
    g_fop_tail = j;
    LeaveCriticalSection(&g_fop_lock);
    WakeConditionVariable(&g_fop_cv);
}

void fileops_copy_move(const char *const *paths, int count, const char *dest_dir, int move,
                       HWND owner, const FopCtx *ctx) {
    if (!dest_dir || !dest_dir[0]) return;
    if (mtp_is_path(dest_dir)) { app_toast("%s", tr(STR_MTP_READONLY)); return; }
    if (mtp_extract(dest_dir, paths, count, move)) return;   // depuis un telephone : sa propre copie
    int n = 0;
    wchar_t **w = fop_widen(paths, count, &n);
    fop_submit(move ? FOPJ_MOVE : FOPJ_COPY, w, NULL, n, dest_dir, owner, ctx, NULL, 0);
}

int fileops_consume_done(FopDone *out) {
    if (!g_fop_started) return 0;
    EnterCriticalSection(&g_fop_lock);
    FopDone *d = g_fop_done_head;
    if (d) {
        g_fop_done_head = d->next;
        if (!g_fop_done_head) g_fop_done_tail = NULL;
    }
    LeaveCriticalSection(&g_fop_lock);
    if (!d) return 0;
    *out = *d;
    out->next = NULL;
    free(d);
    return 1;
}

int fileops_busy(void) {
    if (!g_fop_started) return 0;
    EnterCriticalSection(&g_fop_lock);
    int busy = (g_fop_head != NULL) || g_fop_inflight;
    LeaveCriticalSection(&g_fop_lock);
    return busy;
}

// ============================== Archives zip ==============================

FopZip *fileops_zip_new(void) { return (FopZip *)calloc(1, sizeof(FopZip)); }

void fileops_zip_free(FopZip *z) {
    if (!z) return;
    strlist_free(&z->add_src); strlist_free(&z->add_dest); strlist_free(&z->del);
    strlist_free(&z->ren_from); strlist_free(&z->ren_to); strlist_free(&z->move_src);
    strlist_free(&z->ex_src); strlist_free(&z->ex_dest); strlist_free(&z->ex_replace); strlist_free(&z->ex_done);
    strlist_free(&z->x_from); strlist_free(&z->x_to);
    free(z);
}

// "\\?\" devant un chemin de lecteur (longs chemins).
static int zw_wide(const char *utf8, wchar_t *w, int cap) {
    int off = 0;
    if (utf8[0] && utf8[1] == ':') { wcscpy_s(w, (size_t)cap, L"\\\\?\\"); off = 4; }
    return MultiByteToWideChar(CP_UTF8, 0, utf8, -1, w + off, cap - off) > 0;
}

// Dossier des sauvegardes d'annulation, en UTF-8 (cree au besoin).
static int zip_undo_dir(char *out, int cap) {
    wchar_t t[MAX_PATH + 1];
    DWORD n = GetTempPathW(MAX_PATH + 1, t);
    if (!n || n > MAX_PATH) return 0;
    wcscat_s(t, MAX_PATH + 1, L"FileComet-ZipUndo");
    CreateDirectoryW(t, NULL);
    return WideCharToMultiByte(CP_UTF8, 0, t, -1, out, cap, NULL, NULL) > 0;
}

static volatile LONG g_zip_seq;

// Annulation : l'ancienne version reprend la place de l'archive. Elle peut vivre sur un autre
// volume (%TEMP%) : on la rapproche d'abord (copie au besoin), puis un ReplaceFileW echange d'un
// coup -- comme a l'ecriture, l'archive n'est jamais a moitie la.
static int fop_zip_restore(FopZip *z) {
    wchar_t wz[1100], wb[1100], wt[1100];
    char tmp[1100];
    snprintf(tmp, sizeof(tmp), "%s.fcrestore", z->zip);
    if (!zw_wide(z->zip, wz, 1100) || !zw_wide(z->backup, wb, 1100) || !zw_wide(tmp, wt, 1100)) { z->err = ZW_ERR_REPLACE; return 0; }
    if (!MoveFileExW(wb, wt, MOVEFILE_COPY_ALLOWED | MOVEFILE_REPLACE_EXISTING)) { z->err = ZW_ERR_REPLACE; return 0; }
    BOOL ok = (GetFileAttributesW(wz) != INVALID_FILE_ATTRIBUTES)
            ? ReplaceFileW(wz, wt, NULL, REPLACEFILE_IGNORE_MERGE_ERRORS, NULL, NULL)
            : MoveFileExW(wt, wz, 0);
    if (!ok) {
        MoveFileExW(wt, wb, MOVEFILE_COPY_ALLOWED | MOVEFILE_REPLACE_EXISTING);   // sauvegarde gardee
        z->err = ZW_ERR_REPLACE;
        return 0;
    }
    z->backup[0] = 0;
    return 1;
}

// Chemin UTF-8 -> large, prefixe "\\?\" (lecteur ou UNC).
static int fop_wide_ext(const char *utf8, wchar_t *out, int cap) {
    wchar_t t[1100];
    if (MultiByteToWideChar(CP_UTF8, 0, utf8, -1, t, 1100) <= 0) return 0;
    return fop_ext_w(t, out, cap);
}

static void fop_tree_drop(const char *utf8) {
    wchar_t *w = (wchar_t *)malloc(sizeof(wchar_t) * 32768);
    int l = w ? fop_wide_ext(utf8, w, 32768) : 0;
    if (l > 0) fop_delete_tree_w(w, l, 32768, 0);
    free(w);
}

static int fop_zip_edit(FopZip *z);

void fileops_tree_drop(const char *utf8_path) { if (utf8_path && utf8_path[0]) fop_tree_drop(utf8_path); }

// --- Avancement et abandon du travail d'archive en cours ---
static volatile LONG     s_zp_active, s_zp_cancel, s_zp_extract;
static volatile LONG64   s_zp_done, s_zp_total;
static ULONGLONG         s_zp_t0;
static char              s_zp_zip[1024];
static CRITICAL_SECTION  s_zp_lock;
static INIT_ONCE         s_zp_once = INIT_ONCE_STATIC_INIT;
static BOOL CALLBACK zp_init(PINIT_ONCE io, void *p, void **c) { (void)io; (void)p; (void)c; InitializeCriticalSection(&s_zp_lock); return TRUE; }

static int zp_tick(void *ctx, unsigned long long done, unsigned long long total) {
    (void)ctx;
    InterlockedExchange64(&s_zp_done, (LONG64)done);
    InterlockedExchange64(&s_zp_total, (LONG64)total);
    return !s_zp_cancel;
}

int fileops_zip_progress(FopZipProgress *o) {
    if (!s_zp_active) return 0;
    InitOnceExecuteOnce(&s_zp_once, zp_init, NULL, NULL);
    EnterCriticalSection(&s_zp_lock);
    int on = s_zp_active != 0;
    if (on) {
        o->extract = s_zp_extract;
        o->done = (unsigned long long)s_zp_done;
        o->total = (unsigned long long)s_zp_total;
        o->t0 = s_zp_t0;
        snprintf(o->zip, sizeof(o->zip), "%s", s_zp_zip);
    }
    LeaveCriticalSection(&s_zp_lock);
    return on;
}

void fileops_zip_cancel(void) { InterlockedExchange(&s_zp_cancel, 1); }

void fileops_zip_shutdown(DWORD ms) {
    if (!s_zp_active) return;
    fileops_zip_cancel();
    for (DWORD w = 0; w < ms && s_zp_active; w += 10) Sleep(10);
}

// EXTRACTION. Tout s'ecrit d'abord dans un dossier de PASSAGE cache, DANS le dossier d'arrivee :
// meme volume, donc la mise en place n'est qu'un renommage, et les fichiers heritent des droits
// de leur vrai dossier (passer par %TEMP% leur aurait laisse ceux du profil). Une erreur au milieu
// (archive abimee, disque plein) jette ce dossier : rien de ce qui etait la n'a ete touche. Ce
// n'est qu'apres que les elements a remplacer partent a la Corbeille et que les nouveaux prennent
// leur place.
static int fop_zip_extract(FopZip *z, HWND owner) {
    int n = z->ex_src.n < z->ex_dest.n ? z->ex_src.n : z->ex_dest.n;
    if (n <= 0) return 1;
    char dir[1024], stage[1100];
    snprintf(dir, sizeof(dir), "%s", z->ex_dest.v[0]);
    files_path_up(dir);
    size_t dl = strlen(dir);
    snprintf(stage, sizeof(stage), (dl && dir[dl - 1] == '\\') ? "%s.fcextract-%lu-%ld" : "%s\\.fcextract-%lu-%ld",
             dir, GetCurrentProcessId(), InterlockedIncrement(&g_zip_seq));
    wchar_t ws[1200], wa[1200], wb[1200];
    if (!fop_wide_ext(stage, ws, 1200) || !CreateDirectoryW(ws, NULL)) {
        z->err = ZW_ERR_WRITE;
        snprintf(z->errpath, sizeof(z->errpath), "%s", dir);
        return 0;
    }
    SetFileAttributesW(ws, FILE_ATTRIBUTE_HIDDEN);
    // Dans le dossier de passage, chaque element porte son NUMERO : son vrai nom ne sert qu'a
    // l'arrivee, et deux elements de meme nom (venus de dossiers differents) ne s'y heurtent pas.
    StrList outs;
    memset(&outs, 0, sizeof(outs));
    for (int i = 0; i < n; i++) {
        char o[1200];
        snprintf(o, sizeof(o), "%s\\%d", stage, i);
        strlist_add(&outs, o);
    }
    ZipExtract x;
    memset(&x, 0, sizeof(x));
    x.zip = z->zip;
    x.tick = zp_tick;
    x.inner = (const char *const *)z->ex_src.v;
    x.out = (const char *const *)outs.v;
    x.n = outs.n < n ? outs.n : n;
    z->err = zipw_extract(&x, z->errpath, sizeof(z->errpath));
    z->ex_skipped = x.skipped;
    int ok = z->err == ZW_OK;
    // "Remplacer" : les anciens partent a la Corbeille -- annulables -- maintenant seulement.
    if (ok && z->ex_replace.n && !shell_op(FOP_DELETE, (const char *const *)z->ex_replace.v, z->ex_replace.n, NULL, NULL, owner, NULL)) {
        z->err = ZW_ERR_ABORT;
        ok = 0;
    }
    if (ok && z->ex_replace.n) z->ex_binned = 1;
    // Mise en place : un renommage par element. Si un AUTRE programme a pris le nom entre-temps,
    // l'element prend un nom de copie plutot que d'ecraser ce qui n'etait pas la a la question.
    for (int i = 0; ok && i < x.n; i++) {
        char fin[1100], leaf[768];
        snprintf(fin, sizeof(fin), "%s", z->ex_dest.v[i]);
        const char *bs = strrchr(z->ex_dest.v[i], '\\');
        snprintf(leaf, sizeof(leaf), "%s", bs ? bs + 1 : z->ex_dest.v[i]);
        if (!fop_wide_ext(outs.v[i], wa, 1200)) { ok = 0; break; }
        int placed = 0;
        for (int k = 1; k < 1000 && !placed; k++) {
            if (k > 1) {
                char nm[768];
                fileops_copy_name(nm, sizeof(nm), leaf, k - 1);
                files_path_join(fin, sizeof(fin), dir, nm);
            }
            if (!fop_wide_ext(fin, wb, 1200)) break;
            if (MoveFileExW(wa, wb, 0)) placed = 1;
            else if (GetLastError() != ERROR_ALREADY_EXISTS && GetLastError() != ERROR_FILE_EXISTS) break;
        }
        if (!placed) {
            z->err = ZW_ERR_WRITE;
            snprintf(z->errpath, sizeof(z->errpath), "%s", z->ex_dest.v[i]);
            ok = 0;
            break;
        }
        strlist_add(&z->ex_done, fin);
    }
    strlist_free(&outs);
    fop_tree_drop(stage);
    if (!ok) return 0;
    // DEPLACEMENT : les elements quittent l'archive, maintenant qu'ils sont sur le disque. Si
    // l'archive refuse (ouverte ailleurs...), l'extraction reste acquise : c'est une copie.
    if (z->del.n && !fop_zip_edit(z)) {
        z->ex_kept = 1;
        z->backup[0] = 0;
    }
    return 1;
}

static int fop_zip(FopZip *z, HWND owner) {
    if (z->restore) return fop_zip_restore(z);
    InitOnceExecuteOnce(&s_zp_once, zp_init, NULL, NULL);
    EnterCriticalSection(&s_zp_lock);
    snprintf(s_zp_zip, sizeof(s_zp_zip), "%s", z->zip);
    s_zp_extract = z->extract;
    s_zp_t0 = GetTickCount64();
    InterlockedExchange64(&s_zp_done, 0);
    InterlockedExchange64(&s_zp_total, 0);
    InterlockedExchange(&s_zp_cancel, 0);
    InterlockedExchange(&s_zp_active, 1);
    LeaveCriticalSection(&s_zp_lock);
    int ok = z->extract ? fop_zip_extract(z, owner) : fop_zip_edit(z);
    InterlockedExchange(&s_zp_active, 0);
    if (z->drop_tmp[0]) fop_tree_drop(z->drop_tmp);   // sources temporaires : plus d'usage
    return ok;
}

static int fop_zip_edit(FopZip *z) {
    ZipAdd *adds = (ZipAdd *)calloc((size_t)z->add_src.n + 1, sizeof(ZipAdd));
    if (!adds) { z->err = ZW_ERR_MEM; return 0; }
    for (int i = 0; i < z->add_src.n && i < z->add_dest.n; i++) { adds[i].src = z->add_src.v[i]; adds[i].dest = z->add_dest.v[i]; }
    ZipEdit e;
    memset(&e, 0, sizeof(e));
    e.zip = z->zip;
    e.create = z->create;
    e.del = (const char *const *)z->del.v;           e.ndel = z->del.n;
    e.ren_from = (const char *const *)z->ren_from.v; e.ren_to = (const char *const *)z->ren_to.v;
    e.nren = z->ren_from.n < z->ren_to.n ? z->ren_from.n : z->ren_to.n;
    e.add = adds;                                    e.nadd = z->add_src.n < z->add_dest.n ? z->add_src.n : z->add_dest.n;
    e.xzip = z->xzip[0] ? z->xzip : NULL;
    e.xfrom = (const char *const *)z->x_from.v;      e.xto = (const char *const *)z->x_to.v;
    e.nx = z->x_from.n < z->x_to.n ? z->x_from.n : z->x_to.n;
    e.tick = zp_tick;
    char bak[1024] = "", dir[900];
    if (!z->create && zip_undo_dir(dir, sizeof(dir))) {
        snprintf(bak, sizeof(bak), "%s\\%lu-%ld.zip", dir, GetCurrentProcessId(), InterlockedIncrement(&g_zip_seq));
        e.backup = bak;
    }
    z->err = zipw_apply(&e, z->errpath, sizeof(z->errpath));
    free(adds);
    if (z->err != ZW_OK) return 0;
    if (bak[0]) {
        wchar_t wb[1100];
        if (zw_wide(bak, wb, 1100) && GetFileAttributesW(wb) != INVALID_FILE_ATTRIBUTES)
            snprintf(z->backup, sizeof(z->backup), "%s", bak);
    }
    // Deplacement d'une archive a l'AUTRE : les elements quittent la source, maintenant que la
    // destination les tient. Si la source refuse (ouverte ailleurs...), la copie reste acquise.
    if (z->xmove && e.nx > 0) {
        ZipEdit r;
        memset(&r, 0, sizeof(r));
        r.zip = z->xzip;
        r.del = e.xfrom; r.ndel = e.nx;
        r.tick = zp_tick;
        char bak2[1024] = "";
        if (zip_undo_dir(dir, sizeof(dir))) {
            snprintf(bak2, sizeof(bak2), "%s\\%lu-%ld.zip", dir, GetCurrentProcessId(), InterlockedIncrement(&g_zip_seq));
            r.backup = bak2;
        }
        int err2 = zipw_apply(&r, z->errpath, sizeof(z->errpath));
        if (err2 != ZW_OK) { z->err = err2; z->ex_kept = 1; }
        else if (bak2[0]) {
            wchar_t wb[1100];
            if (zw_wide(bak2, wb, 1100) && GetFileAttributesW(wb) != INVALID_FILE_ATTRIBUTES)
                snprintf(z->backup2, sizeof(z->backup2), "%s", bak2);
        }
    }
    return 1;
}

void fileops_zip(FopZip *z, HWND owner, const FopCtx *ctx) {
    if (!z) return;
    FopJob *j = (FopJob *)calloc(1, sizeof(FopJob));
    if (!j) { fileops_zip_free(z); return; }
    j->kind  = FOPJ_ZIP;
    j->zip   = z;
    j->owner = owner;
    if (ctx) j->ctx = *ctx;
    if (owner) g_fop_wake = owner;
    EnterCriticalSection(&g_fop_lock);
    if (g_fop_tail) g_fop_tail->next = j; else g_fop_head = j;
    g_fop_tail = j;
    LeaveCriticalSection(&g_fop_lock);
    WakeConditionVariable(&g_fop_cv);
}

void fileops_zip_cleanup(int at_exit) {
    char dir[900];
    if (!zip_undo_dir(dir, sizeof(dir))) return;
    wchar_t pat[1000];
    MultiByteToWideChar(CP_UTF8, 0, dir, -1, pat, 990);
    size_t pl = wcslen(pat);
    wcscat_s(pat, 1000, L"\\*.zip");
    wchar_t mine[32];
    swprintf(mine, 32, L"%lu-", GetCurrentProcessId());
    FILETIME now; GetSystemTimeAsFileTime(&now);
    unsigned long long tnow = ((unsigned long long)now.dwHighDateTime << 32) | now.dwLowDateTime;
    WIN32_FIND_DATAW fd;
    HANDLE fh = FindFirstFileW(pat, &fd);
    if (fh == INVALID_HANDLE_VALUE) return;
    do {
        unsigned long long t = ((unsigned long long)fd.ftLastWriteTime.dwHighDateTime << 32) | fd.ftLastWriteTime.dwLowDateTime;
        int drop = at_exit ? (wcsncmp(fd.cFileName, mine, wcslen(mine)) == 0)
                           : (tnow > t && tnow - t > 3ull * 24 * 3600 * 10000000ull);
        if (!drop) continue;
        wchar_t full[1000];
        wcsncpy_s(full, 1000, pat, pl);
        wcscat_s(full, 1000, L"\\");
        wcscat_s(full, 1000, fd.cFileName);
        DeleteFileW(full);
    } while (FindNextFileW(fh, &fd));
    FindClose(fh);
}

int fileops_clipboard_get(HWND owner, StrList *out, int *move) {
    memset(out, 0, sizeof(*out)); *move = 0;
    if (!OpenClipboard(owner)) return 0;
    HDROP drop = (HDROP)GetClipboardData(CF_HDROP);
    if (!drop) drop = (HDROP)GetClipboardData(RegisterClipboardFormatW(FOP_CF_ARCHIVE_ITEMS));
    UINT n = drop ? DragQueryFileW(drop, 0xFFFFFFFF, NULL, 0) : 0;
    if (!n) { CloseClipboard(); return 0; }
    HANDLE he = GetClipboardData(RegisterClipboardFormatW(L"Preferred DropEffect"));
    if (he) {
        DWORD *pe = (DWORD *)GlobalLock(he);
        if (pe) { *move = (*pe & FOP_DROPEFFECT_MOVE) != 0; GlobalUnlock(he); }
    }
    // Tout ou rien : coller une partie de ce qui a ete copie, sans le dire, serait pire que rien.
    for (UINT i = 0; i < n; i++) {
        UINT len = DragQueryFileW(drop, i, NULL, 0);
        wchar_t *w = (wchar_t *)malloc((size_t)(len + 1) * sizeof(wchar_t));
        int ok = w && DragQueryFileW(drop, i, w, len + 1) && strlist_add_w(out, w);
        free(w);
        if (!ok) { strlist_free(out); break; }
    }
    CloseClipboard();
    return out->n;
}
