// app/dragdrop.c — cible OLE de drag-and-drop (drop ENTRANT depuis l'Explorateur & co).
// IDropTarget en C pur : vtable posee a la main, objet STATIQUE (jamais libere), meme
// style que IContextMenu dans shellmenu.c. Les callbacks OLE arrivent sur le thread UI
// (appartement STA de la fenetre), donc les hooks de main.c peuvent toucher l'etat/rendu.
//
// Effet choisi comme l'Explorateur : MEME lecteur -> deplacer, lecteur different -> copier ;
// Ctrl force la copie, Maj force le deplacement. L'operation reelle passe par
// fileops_copy_move (SHFileOperation : progression, conflits et annulation natifs).

#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <windows.h>
#include <ole2.h>
#include <shellapi.h>
#include <shlobj.h>     // IDropTargetHelper (image FANTOME du drag, rendue par le shell)
#include <stddef.h>   // offsetof (enveloppe asynchrone du data object)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "zipops.h"     // deposer DANS une archive .zip
#include "arcclip.h"    // glisser des elements d'archive vers une autre application
#include "dragdrop.h"
#include "collections.h"   // une collection est une cible de depot
#include "binview.h"       // BIN_PATH : la corbeille aussi -- y deposer, c'est supprimer
#include "fileops.h"
#include "files.h"   // files_name_shell_hostile : nom que le shell ne sait pas designer
#include "app.h"     // app_toast
#include "i18n.h"    // tr / STR_OP_SKIPPED
#include "mtp.h"     // un element de telephone n'a pas de chemin a donner aux autres applications

#pragma comment(lib, "ole32.lib")

int  g_dnd_active = 0;
char g_dnd_target[1024] = "";
float g_dnd_px = 0.0f, g_dnd_py = 0.0f;
int  g_dnd_effect = 0;

typedef struct {
    IDropTarget it;      // DOIT etre le 1er membre (le this des methodes)
    LONG refs;
    HWND hwnd;
    int  has_files;      // l'objet traine des fichiers (CF_HDROP, ou virtuels) ?
    int  virt;           // ... seulement VIRTUELS (navigateur) : a ecrire nous-memes, dans un dossier
    // ... NOS elements d'archive (drag parti d'un panneau zip). Le data object est celui du dossier
    // compresse de Windows (fichiers virtuels, que l'Explorateur sait extraire) ; chez nous, c'est
    // notre extraction qui s'en charge -- conflits, deplacement et annulation compris.
    int  ownzip;
    int  src_drive;      // lettre (maj) du lecteur du 1er fichier source ; 0 = inconnu
    int  right_drag;     // le drag porte le BOUTON DROIT (menu Copier/Deplacer ici au lacher)
} DropTarget;

static DropTarget g_dt;   // objet unique, statique

// Helper du shell qui dessine l'IMAGE DE DRAG (icones translucides + badge copier/deplacer)
// au-dessus de notre fenetre -- sans lui, seul le curseur bouge (petit rectangle nu). Il faut
// lui RELAYER chaque evenement (DragEnter/Over/Leave/Drop) pour qu'il peigne le fantome.
static IDropTargetHelper *g_dth = NULL;

// Chemins SOURCES de NOTRE drag sortant en cours (NULL hors drag) : sert a refuser de
// deposer un element dans lui-meme (ou dans un de ses propres sous-dossiers).
static const char *const *g_src_paths = NULL;
static int                g_src_n     = 0;

// --- Molette pendant un drag ---
// La boucle modale de DoDragDrop CONSOMME tous les messages souris (elle les peek pour
// suivre le drag) : WM_MOUSEWHEEL n'atteint donc JAMAIS notre WndProc pendant un drag.
// Parade : hook souris BAS-NIVEAU, installe a DragEnter et retire a DragLeave/Drop (donc
// actif uniquement pendant qu'un drag survole notre fenetre). Le callback tourne sur notre
// thread UI (il pompe : boucle normale en drag entrant, boucle modale OLE en drag sortant).
static HHOOK g_wheel_hook = NULL;

static LRESULT CALLBACK dd_wheel_proc(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION && wp == WM_MOUSEWHEEL && g_dt.hwnd) {
        MSLLHOOKSTRUCT *ms = (MSLLHOOKSTRUCT *)lp;
        POINT pt = ms->pt;
        if (WindowFromPoint(pt) == g_dt.hwnd) {   // molette AU-DESSUS de notre fenetre seulement
            ScreenToClient(g_dt.hwnd, &pt);
            dnd_wheel(pt.x, pt.y, (int)(short)HIWORD(ms->mouseData));
        }
    }
    return CallNextHookEx(g_wheel_hook, code, wp, lp);
}

static void dd_wheel_hook_set(int on) {
    if (on && !g_wheel_hook)
        g_wheel_hook = SetWindowsHookExW(WH_MOUSE_LL, dd_wheel_proc, GetModuleHandleW(NULL), 0);
    else if (!on && g_wheel_hook) {
        UnhookWindowsHookEx(g_wheel_hook);
        g_wheel_hook = NULL;
    }
}

// --- Drop par BOUTON DROIT : l'operation attend le choix du user (menu dans main.c) ---
static char **g_rdrop_paths = NULL;   // chemins UTF-8 (malloc), possession ici
static int    g_rdrop_n = 0;
static char   g_rdrop_dest[1024] = "";
int   g_rdrop_pending = 0;
float g_rdrop_x = 0.0f, g_rdrop_y = 0.0f;
int   g_rdrop_move_default = 0;

// Resout l'attente : 0 = annuler, 1 = copier, 2 = deplacer. Appele par main.c (clic sur un
// item du menu, Echap, clic ailleurs) et par dt_Drop (purge d'une attente precedente).
void dnd_rdrop_finish(int action) {
    // DETACHER d'abord : fileops_copy_move bloque (dialogues shell) et pompe des rendus
    // re-entrants -- ils doivent voir pending=0 (menu ferme, pas de re-execution possible).
    char **paths = g_rdrop_paths;
    int    n     = g_rdrop_n;
    char   dest[1024];
    snprintf(dest, sizeof(dest), "%s", g_rdrop_dest);
    g_rdrop_paths = NULL; g_rdrop_n = 0;
    g_rdrop_pending = 0; g_rdrop_dest[0] = 0;

    if (action > 0 && n > 0 && dest[0] && (zipops_add(dest, (const char *const *)paths, n, action == 2) ||
                                           zipops_extract(dest, (const char *const *)paths, n, action == 2))) {
        action = 0;   // archive : ecrite ou extraite par app/zipops.c (la liberation des chemins suit)
    }
    if (action > 0 && n > 0 && dest[0]) {
        int skip = 0;
        if (action == 2) {   // deplacer vers le dossier ou on est DEJA : rien a faire
            char parent[1024], destn[1024];
            snprintf(parent, sizeof(parent), "%s", paths[0]);
            char *bs = strrchr(parent, '\\');
            if (bs) {
                if (bs - parent == 2 && parent[1] == ':') bs[1] = 0;   // racine : garder "C:\"
                else *bs = 0;
                snprintf(destn, sizeof(destn), "%s", dest);
                size_t dl = strlen(destn);
                while (dl > 3 && destn[dl - 1] == '\\') destn[--dl] = 0;
                if (_stricmp(parent, destn) == 0) skip = 1;
            }
        }
        if (!skip) {
            FopCtx c = {0};
            c.pane = -1;   // le depot ne vise pas un panneau precis : le watcher rafraichit
            snprintf(c.dir, sizeof(c.dir), "%s", dest);
            fileops_copy_move((const char *const *)paths, n, dest, action == 2, g_dt.hwnd, &c);
            dnd_after_drop(dest);
        }
    }
    for (int i = 0; i < n; i++) free(paths[i]);
    free(paths);
}

// --- Utilitaires ---

static int dt_query_files(IDataObject *dobj) {
    FORMATETC fmt = { CF_HDROP, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    return dobj->lpVtbl->QueryGetData(dobj, &fmt) == S_OK;
}

// --- Fichiers VIRTUELS : ce qu'un navigateur depose -----------------------------------------
// Une image glissee depuis une page web n'existe pas encore sur le disque : le navigateur la
// propose comme un DESCRIPTEUR (nom, taille, date -- FileGroupDescriptorW) et un CONTENU par
// fichier (FileContents, flux ou bloc memoire), et c'est la cible qui ecrit le fichier. On
// n'acceptait que CF_HDROP (des fichiers deja sur disque) : ces depots echouaient en silence,
// la ou l'Explorateur les ecrit.
// (Noms ecrits en clair : sans UNICODE, les macros CFSTR_* sont des chaines etroites.)
static UINT cf_fgd_w(void) { static UINT f; if (!f) f = RegisterClipboardFormatW(L"FileGroupDescriptorW"); return f; }
static UINT cf_contents(void) { static UINT f; if (!f) f = RegisterClipboardFormatW(L"FileContents"); return f; }

static int dt_query_virtual(IDataObject *dobj) {
    FORMATETC fmt = { (CLIPFORMAT)cf_fgd_w(), NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    return dobj->lpVtbl->QueryGetData(dobj, &fmt) == S_OK;
}

// Nom relatif venu d'une source EXTERIEURE : sur, ou non. Le descripteur peut porter des
// sous-dossiers ("album\photo.jpg") ; il ne doit jamais pouvoir ecrire hors du dossier vise --
// ni chemin absolu, ni lecteur, ni "..", ni caractere interdit, ni composant vide.
static int virt_name_safe(const wchar_t *n) {
    if (!n || !n[0] || n[0] == L'\\' || n[0] == L'/' || wcschr(n, L':')) return 0;
    const wchar_t *seg = n;
    for (const wchar_t *p = n; ; p++) {
        if (*p == L'\\' || *p == L'/' || *p == 0) {
            size_t sl = (size_t)(p - seg);
            if (sl == 0) return 0;
            if ((sl == 1 && seg[0] == L'.') || (sl == 2 && seg[0] == L'.' && seg[1] == L'.')) return 0;
            if (*p == 0) break;
            seg = p + 1;
        } else if (*p < 32 || wcschr(L"<>\"|?*", *p)) {
            return 0;
        }
    }
    return 1;
}

// Cree `path` sans jamais rien ecraser : s'il existe, "nom (2).ext", "nom (3).ext"... comme
// l'Explorateur. CREATE_NEW rend l'essai atomique. Poignee ouverte en ecriture, ou INVALID.
static HANDLE virt_create_unique(const wchar_t *path, wchar_t *got, size_t gotcap) {
    HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE || GetLastError() != ERROR_FILE_EXISTS) {
        if (h != INVALID_HANDLE_VALUE) wcsncpy_s(got, gotcap, path, _TRUNCATE);
        return h;
    }
    const wchar_t *bs  = wcsrchr(path, L'\\');
    const wchar_t *dot = wcsrchr(path, L'.');
    if (!dot || (bs && dot < bs)) dot = path + wcslen(path);   // pas d'extension
    for (int k = 2; k < 1000; k++) {
        wchar_t cand[1100];
        _snwprintf_s(cand, 1100, _TRUNCATE, L"%.*ls (%d)%ls", (int)(dot - path), path, k, dot);
        h = CreateFileW(cand, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h != INVALID_HANDLE_VALUE) { wcsncpy_s(got, gotcap, cand, _TRUNCATE); return h; }
        if (GetLastError() != ERROR_FILE_EXISTS) return INVALID_HANDLE_VALUE;
    }
    return INVALID_HANDLE_VALUE;
}

struct VirtJob;
static void virt_note_dir(struct VirtJob *j, const wchar_t *dir);

// Cree les dossiers intermediaires de `full` (chemin de fichier ou de dossier) sous `base`. Ceux
// qu'il a CREES (pas ceux qui existaient deja) sont notes : une annulation les retire.
static void virt_make_dirs(struct VirtJob *j, const wchar_t *full, size_t base_len, int include_last) {
    wchar_t tmp[1100];
    wcsncpy_s(tmp, 1100, full, _TRUNCATE);
    for (wchar_t *p = tmp + base_len + 1; *p; p++) {
        if (*p == L'\\') { *p = 0; if (CreateDirectoryW(tmp, NULL)) virt_note_dir(j, tmp); *p = L'\\'; }
    }
    if (include_last && CreateDirectoryW(tmp, NULL)) virt_note_dir(j, tmp);
}

// --- Ecriture des fichiers deposes, HORS du Drop -------------------------------------------
// Ecrire pendant le Drop figeait la fenetre le temps de toute l'ecriture : une video de 2 Go
// glissee depuis un navigateur ou une piece jointe d'Outlook, et l'application ne repondait
// plus -- ni rendu, ni clic -- jusqu'au dernier octet. Le Drop ne fait donc plus que RECUEILLIR :
// les noms (descripteur) et, pour chaque fichier, son flux ou son bloc memoire. L'ecriture part
// sur un fil a elle et le Drop rend la main aussitot.
//
// Deux cas. La source se dit ASYNCHRONE (IDataObjectAsyncCapability, celui de l'Explorateur) :
// on suit son protocole -- StartOperation, puis tout le travail sur le fil, puis EndOperation,
// qui lui dit quand elle peut liberer ce qu'elle tient. Sinon, les flux sont pris pendant le
// Drop et passes au fil (marshales : ils viennent d'un autre appartement, souvent d'un autre
// processus) ; la source les garde vivants tant qu'on en tient une reference.
// IDataObjectAsyncCapability (ex-IAsyncOperation) : cote CIBLE, cette fois.
static const GUID s_IID_DropAsync =
    { 0x3d8b0590, 0xf691, 0x11d2, { 0x8e, 0xa9, 0x00, 0x60, 0x97, 0xdf, 0x5b, 0xd4 } };

typedef struct {
    FILEDESCRIPTORW fd;
    int             kind;      // 0 ecarte (nom dangereux), 1 dossier, 2 flux, 3 bloc memoire, 4 illisible
    IStream        *stm;       // kind 2 : flux utilisable sur le fil d'ecriture...
    IStream        *marsh;     // ... ou flux MARSHALE vers lui (pris pendant le Drop)
    unsigned char  *mem;       // kind 3 : copie du bloc memoire
    size_t          memlen;
    wchar_t        *out;       // fichier ecrit (une annulation le retire)
} VirtItem;

typedef struct VirtJob {
    char      zipdest[1024];   // depot DANS une archive : le dossier d'archive vise ("" sinon)
    char      dest[1024];      // ... et `dest` est alors le dossier temporaire ou ils s'ecrivent
    wchar_t   wdest[1024];
    size_t    dl;
    UINT      n;
    VirtItem *it;
    int       async;           // source asynchrone : le data object est marshale vers le fil
    int       late;            // collage : noms et flux demandes sur le fil (cf. dragdrop_paste_virtual)
    IStream  *dobj_marsh;
    unsigned long long total;  // taille annoncee par le descripteur (carte d'avancement)
    volatile LONG64 done;      // octets ecrits
    volatile LONG cancel;      // Annuler, sur la carte d'avancement
    volatile LONG labeled;     // `label` est pret (la carte peut se montrer)
    char      label[400];      // titre de la carte
    wchar_t **made;            // dossiers crees par ce travail
    int       nmade, capmade;
    int       canceled;
    // Resultat
    int       written, refused, failed;
    char      first[260];      // nom du premier fichier ecrit (message de fin)
    ULONGLONG t0, ms;
    struct VirtJob *next;
    struct VirtJob *run_next;  // travaux en cours (carte d'avancement)
} VirtJob;

static void virt_note_dir(VirtJob *j, const wchar_t *dir) {
    if (j->nmade == j->capmade) {
        int nc = j->capmade ? j->capmade * 2 : 16;
        wchar_t **nv = (wchar_t **)realloc(j->made, sizeof(wchar_t *) * (size_t)nc);
        if (!nv) return;
        j->made = nv; j->capmade = nc;
    }
    if ((j->made[j->nmade] = _wcsdup(dir)) != NULL) j->nmade++;
}

#define VIRT_STOP(j) (s_virt_abort || (j)->cancel)

static volatile LONG    s_virt_inflight;   // ecritures en cours (attendues a la fermeture)
static volatile LONG    s_virt_abort;      // fermeture : lacher, et ne rien laisser a moitie
static CRITICAL_SECTION s_virt_lock;
static INIT_ONCE        s_virt_once = INIT_ONCE_STATIC_INIT;
static VirtJob         *s_virt_done;       // ecritures terminees, reprises par dragdrop_pump
static VirtJob         *s_virt_run;        // ecritures en cours (la plus recente en tete)

static BOOL CALLBACK virt_lock_init(PINIT_ONCE io, void *p, void **c) {
    (void)io; (void)p; (void)c;
    InitializeCriticalSection(&s_virt_lock);
    return TRUE;
}

static void virt_job_free(VirtJob *j) {
    for (UINT i = 0; i < j->n; i++) {
        if (j->it[i].stm) j->it[i].stm->lpVtbl->Release(j->it[i].stm);
        if (j->it[i].marsh) { CoReleaseMarshalData(j->it[i].marsh); j->it[i].marsh->lpVtbl->Release(j->it[i].marsh); }
        free(j->it[i].mem);
        free(j->it[i].out);
    }
    free(j->it);
    for (int k = 0; k < j->nmade; k++) free(j->made[k]);
    free(j->made);
    if (j->dobj_marsh) { CoReleaseMarshalData(j->dobj_marsh); j->dobj_marsh->lpVtbl->Release(j->dobj_marsh); }
    free(j);
}

// Recueille noms et contenus. `marshal` : 1 pendant le Drop (flux passes au fil d'ecriture),
// 0 sur le fil lui-meme (source asynchrone : les flux y sont utilises tels quels).
static int virt_collect(IDataObject *dobj, VirtJob *j, int marshal) {
    FORMATETC fd = { (CLIPFORMAT)cf_fgd_w(), NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    STGMEDIUM md = {0};
    if (FAILED(dobj->lpVtbl->GetData(dobj, &fd, &md))) return 0;
    FILEGROUPDESCRIPTORW *g = (FILEGROUPDESCRIPTORW *)GlobalLock(md.hGlobal);
    if (!g) { ReleaseStgMedium(&md); return 0; }
    j->n = g->cItems;
    j->it = (VirtItem *)calloc(j->n ? j->n : 1, sizeof(VirtItem));
    if (!j->it) { j->n = 0; GlobalUnlock(md.hGlobal); ReleaseStgMedium(&md); return 0; }
    for (UINT i = 0; i < j->n; i++) {
        VirtItem *v = &j->it[i];
        v->fd = g->fgd[i];
        if (!virt_name_safe(v->fd.cFileName)) { v->kind = 0; continue; }
        if ((v->fd.dwFlags & FD_ATTRIBUTES) && (v->fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) { v->kind = 1; continue; }
        if (v->fd.dwFlags & FD_FILESIZE) j->total += ((ULONGLONG)v->fd.nFileSizeHigh << 32) | v->fd.nFileSizeLow;
        FORMATETC fc = { (CLIPFORMAT)cf_contents(), NULL, DVASPECT_CONTENT, (LONG)i, TYMED_ISTREAM | TYMED_HGLOBAL };
        STGMEDIUM mc = {0};
        v->kind = 4;
        if (FAILED(dobj->lpVtbl->GetData(dobj, &fc, &mc))) continue;
        if (mc.tymed == TYMED_ISTREAM && mc.pstm) {
            if (!marshal) { v->stm = mc.pstm; v->stm->lpVtbl->AddRef(v->stm); v->kind = 2; }
            else if (SUCCEEDED(CoMarshalInterThreadInterfaceInStream(&IID_IStream, (IUnknown *)mc.pstm, &v->marsh))) v->kind = 2;
        } else if (mc.tymed == TYMED_HGLOBAL && mc.hGlobal) {
            SIZE_T sz = GlobalSize(mc.hGlobal);
            // Un bloc memoire peut etre plus grand que le fichier : la taille du descripteur fait foi.
            if (v->fd.dwFlags & FD_FILESIZE) {
                ULONGLONG fs = ((ULONGLONG)v->fd.nFileSizeHigh << 32) | v->fd.nFileSizeLow;
                if (fs < sz) sz = (SIZE_T)fs;
            }
            void *pv = GlobalLock(mc.hGlobal);
            v->mem = (unsigned char *)malloc(sz ? sz : 1);
            if (pv && v->mem) { memcpy(v->mem, pv, sz); v->memlen = sz; v->kind = 3; }
            else { free(v->mem); v->mem = NULL; }
            if (pv) GlobalUnlock(mc.hGlobal);
        }
        ReleaseStgMedium(&mc);
    }
    GlobalUnlock(md.hGlobal);
    ReleaseStgMedium(&md);
    return 1;
}

// Ecrit ce qui a ete recueilli. Sur le fil d'ecriture.
static void virt_write(VirtJob *j) {
    char *buf = (char *)malloc(1u << 20);
    for (UINT i = 0; i < j->n; i++) {
        VirtItem *v = &j->it[i];
        if (v->kind == 0) { j->refused++; continue; }
        wchar_t full[1100];
        _snwprintf_s(full, 1100, _TRUNCATE, L"%ls\\%ls", j->wdest, v->fd.cFileName);
        for (wchar_t *p = full; *p; p++) if (*p == L'/') *p = L'\\';
        if (VIRT_STOP(j)) break;
        if (v->kind == 1) { virt_make_dirs(j, full, j->dl, 1); continue; }
        if (v->kind == 4 || !buf) { j->failed++; continue; }
        virt_make_dirs(j, full, j->dl, 0);
        if (v->marsh) {
            IStream *s2 = NULL;
            HRESULT hr = CoGetInterfaceAndReleaseStream(v->marsh, &IID_IStream, (void **)&s2);
            v->marsh = NULL;   // libere par l'appel, qu'il reussisse ou non
            if (SUCCEEDED(hr)) v->stm = s2;
        }
        wchar_t got[1100] = L"";
        HANDLE h = virt_create_unique(full, got, 1100);
        int ok = 0;
        if (h != INVALID_HANDLE_VALUE) {
            ok = 1;
            if (v->kind == 2 && v->stm) {
                for (;;) {
                    if (VIRT_STOP(j)) { ok = 0; break; }
                    ULONG rd = 0;
                    HRESULT hr = v->stm->lpVtbl->Read(v->stm, buf, 1u << 20, &rd);
                    DWORD wr = 0;
                    if (rd > 0 && (!WriteFile(h, buf, rd, &wr, NULL) || wr != rd)) { ok = 0; break; }
                    InterlockedExchangeAdd64(&j->done, (LONG64)rd);
                    if (FAILED(hr)) { ok = 0; break; }
                    if (rd == 0 || hr == S_FALSE) break;   // fin du flux
                }
            } else if (v->kind == 3) {
                size_t off = 0;
                while (ok && off < v->memlen) {
                    if (VIRT_STOP(j)) { ok = 0; break; }
                    DWORD k = (DWORD)((v->memlen - off) > (1u << 24) ? (1u << 24) : (v->memlen - off)), wr = 0;
                    if (!WriteFile(h, v->mem + off, k, &wr, NULL) || wr != k) ok = 0;
                    off += k;
                    InterlockedExchangeAdd64(&j->done, (LONG64)k);
                }
            } else ok = 0;
            if (ok && (v->fd.dwFlags & FD_WRITESTIME)) SetFileTime(h, NULL, NULL, &v->fd.ftLastWriteTime);
            CloseHandle(h);
            if (!ok) DeleteFileW(got);   // un fichier a moitie ecrit n'est pas un fichier
        }
        if (v->stm) { v->stm->lpVtbl->Release(v->stm); v->stm = NULL; }
        free(v->mem); v->mem = NULL;
        // Le chemin ecrit est GARDE : une annulation doit pouvoir le retirer. Sans trace, on le
        // retire tout de suite -- un fichier qu'on ne pourrait plus defaire n'est pas livre.
        if (ok && (v->out = _wcsdup(got)) == NULL) { DeleteFileW(got); ok = 0; }
        if (ok) {
            if (!j->written) {
                const wchar_t *lf = wcsrchr(got, L'\\');
                WideCharToMultiByte(CP_UTF8, 0, lf ? lf + 1 : got, -1, j->first, sizeof(j->first), NULL, NULL);
            }
            j->written++;
        } else if (!VIRT_STOP(j)) j->failed++;
    }
    free(buf);
    // Annuler : rien ne reste -- ni les fichiers deja ecrits, ni les dossiers que CE travail a
    // crees (un dossier qui existait avant n'est jamais touche).
    if (j->cancel) {
        for (UINT i = 0; i < j->n; i++) if (j->it[i].out) DeleteFileW(j->it[i].out);
        for (int k = j->nmade - 1; k >= 0; k--) RemoveDirectoryW(j->made[k]);
        j->canceled = 1;
        j->written = 0;
    }
}

// Titre de la carte d'avancement, une fois les noms connus.
static void virt_label(VirtJob *j) {
    UINT nf = 0;
    const wchar_t *nm = NULL;
    for (UINT i = 0; i < j->n; i++) if (j->it[i].kind >= 2) { nf++; if (!nm) nm = j->it[i].fd.cFileName; }
    if (nf == 1 && nm) {
        char n8[260];
        const wchar_t *lf = wcsrchr(nm, L'\\');
        WideCharToMultiByte(CP_UTF8, 0, lf ? lf + 1 : nm, -1, n8, sizeof(n8), NULL, NULL);
        snprintf(j->label, sizeof(j->label), tr(STR_DROP_WRITING), n8);
    } else snprintf(j->label, sizeof(j->label), trn(STR_DROP_WRITING_N, (int)nf), (int)nf);
    InterlockedExchange(&j->labeled, 1);
}

static DWORD WINAPI virt_thread(LPVOID arg) {
    VirtJob *j = (VirtJob *)arg;
    HRESULT hco = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    IDataObject *dobj = NULL;
    IDataObjectAsyncCapability *aac = NULL;
    if (j->async || j->late) {
        IStream *m = j->dobj_marsh;
        j->dobj_marsh = NULL;
        if (SUCCEEDED(CoGetInterfaceAndReleaseStream(m, &IID_IDataObject, (void **)&dobj)) && dobj) {
            if (j->async) dobj->lpVtbl->QueryInterface(dobj, &s_IID_DropAsync, (void **)&aac);
            virt_collect(dobj, j, 0);
        }
    }
    if (!j->labeled) virt_label(j);
    virt_write(j);
    // Fin de l'operation annoncee a la source asynchrone : elle peut liberer ce qu'elle tenait.
    if (aac) {
        aac->lpVtbl->EndOperation(aac, j->written ? S_OK : E_FAIL, NULL, j->written ? DROPEFFECT_COPY : DROPEFFECT_NONE);
        aac->lpVtbl->Release(aac);
    }
    if (dobj) dobj->lpVtbl->Release(dobj);
    // Ce qui reste (abandon) est rendu ICI, dans l'appartement ou les flux ont ete repris.
    for (UINT i = 0; i < j->n; i++) {
        if (j->it[i].stm) { j->it[i].stm->lpVtbl->Release(j->it[i].stm); j->it[i].stm = NULL; }
        if (j->it[i].marsh) { CoReleaseMarshalData(j->it[i].marsh); j->it[i].marsh->lpVtbl->Release(j->it[i].marsh); j->it[i].marsh = NULL; }
    }
    if (SUCCEEDED(hco)) CoUninitialize();
    j->ms = GetTickCount64() - j->t0;
    EnterCriticalSection(&s_virt_lock);
    for (VirtJob **pp = &s_virt_run; *pp; pp = &(*pp)->run_next) if (*pp == j) { *pp = j->run_next; break; }
    j->next = s_virt_done;
    s_virt_done = j;
    LeaveCriticalSection(&s_virt_lock);
    PostMessageA(g_dt.hwnd, WM_APP, 0, 0);
    InterlockedDecrement(&s_virt_inflight);
    return 0;
}

// Pendant le Drop : recueille et lance l'ecriture. 1 = le depot est pris en charge. `late` (un
// collage) : noms et flux sont demandes sur le fil d'ecriture -- a travers une session distante,
// chaque demande traverse le reseau, et des milliers figeraient l'interface.
static int dnd_drop_virtual(IDataObject *dobj, const char *dest, int late) {
    InitOnceExecuteOnce(&s_virt_once, virt_lock_init, NULL, NULL);
    VirtJob *j = (VirtJob *)calloc(1, sizeof(VirtJob));
    if (!j) return 0;
    snprintf(j->dest, sizeof(j->dest), "%s", dest);
    {
        // Dans une archive : ecrits d'abord dans un dossier temporaire a nous.
        char zp_[1024], zi_[1024];
        if (zipops_split(dest, zp_, sizeof(zp_), zi_, sizeof(zi_))) {
            static volatile LONG seq;
            wchar_t t[MAX_PATH + 1];
            DWORD tl = GetTempPathW(MAX_PATH + 1, t);
            char t8[1024];
            if (!tl || tl > MAX_PATH - 40 || WideCharToMultiByte(CP_UTF8, 0, t, -1, t8, sizeof(t8), NULL, NULL) <= 0) { free(j); return 0; }
            snprintf(j->zipdest, sizeof(j->zipdest), "%s", dest);
            snprintf(j->dest, sizeof(j->dest), "%sFileComet-Drop", t8);
            wchar_t w0[1100];
            MultiByteToWideChar(CP_UTF8, 0, j->dest, -1, w0, 1100);
            CreateDirectoryW(w0, NULL);
            size_t dl0 = strlen(j->dest);
            snprintf(j->dest + dl0, sizeof(j->dest) - dl0, "\\%lu-%ld", GetCurrentProcessId(), InterlockedIncrement(&seq));
            MultiByteToWideChar(CP_UTF8, 0, j->dest, -1, w0, 1100);
            if (!CreateDirectoryW(w0, NULL)) { free(j); return 0; }
        }
    }
    if (MultiByteToWideChar(CP_UTF8, 0, j->dest, -1, j->wdest, 1024) <= 0) { free(j); return 0; }
    j->dl = wcslen(j->wdest);
    while (j->dl > 3 && j->wdest[j->dl - 1] == L'\\') j->wdest[--j->dl] = 0;
    j->t0 = GetTickCount64();

    IDataObjectAsyncCapability *aac = NULL;
    BOOL am = FALSE;
    if (SUCCEEDED(dobj->lpVtbl->QueryInterface(dobj, &s_IID_DropAsync, (void **)&aac)) && aac &&
        SUCCEEDED(aac->lpVtbl->GetAsyncMode(aac, &am)) && am &&
        SUCCEEDED(aac->lpVtbl->StartOperation(aac, NULL))) {
        if (SUCCEEDED(CoMarshalInterThreadInterfaceInStream(&IID_IDataObject, (IUnknown *)dobj, &j->dobj_marsh))) j->async = 1;
        else aac->lpVtbl->EndOperation(aac, E_FAIL, NULL, DROPEFFECT_NONE);
    }
    if (aac) aac->lpVtbl->Release(aac);
    if (!j->async && late && SUCCEEDED(CoMarshalInterThreadInterfaceInStream(&IID_IDataObject, (IUnknown *)dobj, &j->dobj_marsh)))
        j->late = 1;
    if (!j->async && !j->late) {
        if (!virt_collect(dobj, j, 1)) { virt_job_free(j); return 0; }
        virt_label(j);
    }

    // Un gros depot se voit sur la carte d'avancement (apres une seconde), avec Annuler.
    EnterCriticalSection(&s_virt_lock);
    j->run_next = s_virt_run;
    s_virt_run = j;
    LeaveCriticalSection(&s_virt_lock);
    InterlockedIncrement(&s_virt_inflight);
    HANDLE t = CreateThread(NULL, 0, virt_thread, j, 0, NULL);
    if (!t) {
        // Pas de fil : on ecrit ici, comme avant -- lent, mais le depot n'est pas perdu.
        virt_thread(j);
        return 1;
    }
    CloseHandle(t);
    return 1;
}

int dragdrop_paste_virtual(const char *dest) {
    if (!dest || !dest[0] || dest[0] == ':' || !IsClipboardFormatAvailable(cf_fgd_w())) return 0;
    if (zipops_readonly(dest, 1)) return 1;   // un .7z / .tar.xz ne recoit rien : dit d'avance
    IDataObject *d = NULL;
    if (FAILED(OleGetClipboard(&d)) || !d) return 0;
    int ok = dt_query_virtual(d) && dnd_drop_virtual(d, dest, 1);
    d->lpVtbl->Release(d);
    return ok;
}

// La plus ancienne ecriture en cours (celle que montre la carte).
static VirtJob *virt_oldest(void) {
    VirtJob *o = NULL;
    for (VirtJob *j = s_virt_run; j; j = j->run_next) if (j->labeled && !j->cancel) o = j;
    return o;
}

int dragdrop_progress(char *title, size_t cap, unsigned long long *done, unsigned long long *total, ULONGLONG *t0) {
    if (!s_virt_run) return 0;
    InitOnceExecuteOnce(&s_virt_once, virt_lock_init, NULL, NULL);
    EnterCriticalSection(&s_virt_lock);
    VirtJob *j = virt_oldest();
    if (j) {
        snprintf(title, cap, "%s", j->label);
        *done = (unsigned long long)j->done;
        *total = j->total;
        *t0 = j->t0;
    }
    LeaveCriticalSection(&s_virt_lock);
    return j != NULL;
}

void dragdrop_cancel(void) {
    InitOnceExecuteOnce(&s_virt_once, virt_lock_init, NULL, NULL);
    EnterCriticalSection(&s_virt_lock);
    VirtJob *j = virt_oldest();
    if (j) InterlockedExchange(&j->cancel, 1);
    LeaveCriticalSection(&s_virt_lock);
}

void dragdrop_pump(void) {
    if (!s_virt_done) return;   // lecture sans verrou : au pire, on repasse au prochain tour
    InitOnceExecuteOnce(&s_virt_once, virt_lock_init, NULL, NULL);
    EnterCriticalSection(&s_virt_lock);
    VirtJob *list = s_virt_done;
    s_virt_done = NULL;
    LeaveCriticalSection(&s_virt_lock);
    while (list) {
        VirtJob *j = list;
        list = j->next;
        LOG("dnd: %u fichier(s) virtuel(s) depose(s) dans \"%s\" : %d ecrit(s), %d refuse(s) (nom dangereux), %d echec(s), %llu ms%s",
            j->n, j->dest, j->written, j->refused, j->failed, j->ms, j->async ? " (source asynchrone)" : "");
        if (j->canceled) {
            app_toast("%s", tr(STR_DROP_CANCELED));
            if (j->zipdest[0]) fileops_tree_drop(j->dest);
        } else if (j->zipdest[0]) {
            // Depot dans une ARCHIVE : ce qui est ecrit (au premier niveau du dossier temporaire)
            // y entre par le chemin ordinaire, carte de conflit comprise.
            FopStrs got;
            memset(&got, 0, sizeof(got));
            wchar_t pat[1100];
            _snwprintf_s(pat, 1100, _TRUNCATE, L"%ls\\*", j->wdest);
            WIN32_FIND_DATAW fd;
            HANDLE fh = j->written ? FindFirstFileW(pat, &fd) : INVALID_HANDLE_VALUE;
            if (fh != INVALID_HANDLE_VALUE) {
                do {
                    if (fd.cFileName[0] == L'.' && (fd.cFileName[1] == 0 || (fd.cFileName[1] == L'.' && fd.cFileName[2] == 0))) continue;
                    char n8[800], full[1200];
                    if (WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, n8, sizeof(n8), NULL, NULL) <= 0) continue;
                    snprintf(full, sizeof(full), "%s\\%s", j->dest, n8);
                    fileops_strs_add(&got, full);
                } while (FindNextFileW(fh, &fd));
                FindClose(fh);
            }
            if (got.n) zipops_add_staged(j->zipdest, (const char *const *)got.v, got.n, j->dest);
            else fileops_tree_drop(j->dest);
            for (int k = 0; k < got.n; k++) free(got.v[k]);
            free(got.v);
            if (j->failed + j->refused > 0) app_toast(trn(STR_DROP_FAILED, j->failed + j->refused), j->failed + j->refused);
        } else if (j->failed + j->refused > 0) app_toast(trn(STR_DROP_FAILED, j->failed + j->refused), j->failed + j->refused);
        else if (j->ms >= 1000) {
            // Une ecriture qu'on a vue partir s'annonce aussi quand elle est finie.
            if (j->written == 1) app_toast(tr(STR_DROP_DONE), j->first);
            else if (j->written > 1) app_toast(trn(STR_DROP_DONE_N, j->written), j->written);
        }
        dnd_after_drop(j->dest);
        virt_job_free(j);
    }
}

// Fermeture : les ecritures en cours lachent (le fichier entame est supprime) ; on les attend un
// peu, pour ne pas laisser de fichier a moitie ecrit derriere nous.
static void virt_shutdown(void) {
    InterlockedExchange(&s_virt_abort, 1);
    for (int k = 0; k < 300 && s_virt_inflight > 0; k++) Sleep(10);
}

// Lecteur (lettre maj) du 1er fichier de l'objet ; 0 si inconnu.
static int dt_src_drive(IDataObject *dobj) {
    FORMATETC fmt = { CF_HDROP, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    STGMEDIUM med = {0};
    int drive = 0;
    if (SUCCEEDED(dobj->lpVtbl->GetData(dobj, &fmt, &med))) {
        wchar_t w[8];
        if (DragQueryFileW((HDROP)med.hGlobal, 0, w, 8) >= 2 && w[1] == L':')
            drive = (int)towupper(w[0]);
        ReleaseStgMedium(&med);
    }
    return drive;
}

static DWORD dt_choose_effect(DWORD keys, DWORD allowed, int same_drive) {
    DWORD eff;
    if      (keys & MK_CONTROL) eff = DROPEFFECT_COPY;
    else if (keys & MK_SHIFT)   eff = DROPEFFECT_MOVE;
    else                        eff = same_drive ? DROPEFFECT_MOVE : DROPEFFECT_COPY;  // comme l'Explorateur
    if (!(allowed & eff))
        eff = (allowed & DROPEFFECT_COPY) ? DROPEFFECT_COPY :
              (allowed & DROPEFFECT_MOVE) ? DROPEFFECT_MOVE : DROPEFFECT_NONE;
    return eff;
}

// Resout la cible sous le point ECRAN `pt` et pose l'effet. Met a jour g_dnd_target.
static void dt_update(DropTarget *dt, POINTL pt, DWORD keys, DWORD *eff) {
    POINT p = { pt.x, pt.y };
    ScreenToClient(dt->hwnd, &p);
    g_dnd_px = (float)p.x; g_dnd_py = (float)p.y;   // le badge suit le curseur
    char dest[1024];
    int ok = dt->has_files && dnd_resolve_target(p.x, p.y, dest, sizeof(dest));
    // Cible = un des elements DRAGGES, ou un de ses descendants : interdit (un dossier ne
    // peut pas etre depose dans lui-meme). Ne concerne que NOS drags sortants.
    for (int i = 0; ok && i < g_src_n; i++) {
        size_t sl = strlen(g_src_paths[i]);
        if (_strnicmp(dest, g_src_paths[i], sl) == 0 && (dest[sl] == 0 || dest[sl] == '\\')) ok = 0;
    }
    // Pseudo-cibles "::..." (bouton <- de la barre d'outils) : valides pour le SPRING et le
    // surlignage, mais on ne peut rien y DEPOSER. EXCEPTION : une collection, ou l'on RANGE.
    int is_col = ok && (col_path_id(dest) >= 0 || strcmp(dest, "::col:new") == 0);
    // La CORBEILLE de la barre laterale : y glisser un element le supprime, comme dans
    // l'Explorateur. L'effet annonce est DEPLACER -- l'element quitte bien son dossier.
    int is_bin = ok && strcmp(dest, BIN_PATH) == 0;
    int droppable = ok && (dest[0] != ':' || is_col || is_bin);
    if (ok) snprintf(g_dnd_target, sizeof(g_dnd_target), "%s", dest);
    else    g_dnd_target[0] = 0;
    if (dt->ownzip) {
        // Vers un dossier du disque (extraire) ou d'une archive. Copier par defaut -- on sort une
        // copie de l'archive, comme l'Explorateur -- sauf DANS la meme archive, ou l'on range :
        // deplacer, comme d'un dossier a l'autre d'un meme disque. Ctrl / Maj forcent.
        char zp_[1024], zi_[1024], sz_[1024], si_[1024];
        int same = zipops_split(dest, zp_, sizeof(zp_), zi_, sizeof(zi_)) &&
                   zipops_item(g_src_paths[0], sz_, sizeof(sz_), si_, sizeof(si_)) && _stricmp(zp_, sz_) == 0;
        DWORD want = (keys & MK_CONTROL) ? DROPEFFECT_COPY : (keys & MK_SHIFT) ? DROPEFFECT_MOVE
                   : same ? DROPEFFECT_MOVE : DROPEFFECT_COPY;
        // Rien ne quitte une archive en lecture seule (.7z, .tar.xz) : on en sort une copie.
        if (want == DROPEFFECT_MOVE && zipops_readonly(g_src_paths[0], 0)) want = DROPEFFECT_COPY;
        if (!(*eff & want)) want = (*eff & DROPEFFECT_COPY) ? DROPEFFECT_COPY : DROPEFFECT_NONE;
        *eff = (ok && dest[0] != ':') ? want : DROPEFFECT_NONE;
    } else if (dt->virt) {
        // Fichiers VIRTUELS : ils n'existent nulle part avant qu'on les ecrive. Seul un vrai
        // dossier peut les recevoir (pas une collection, qui range des fichiers existants, ni la
        // corbeille), et l'effet est toujours COPIER -- "deplacer" un fichier qui n'est sur aucun
        // disque n'a pas de sens, et la source ne doit rien supprimer.
        // Dans une archive aussi : ils s'ecrivent d'abord dans un dossier temporaire, puis
        // l'archive les recoit comme n'importe quels fichiers (cf. dragdrop_pump).
        int folder = ok && dest[0] != ':';
        *eff = (folder && (*eff & DROPEFFECT_COPY)) ? DROPEFFECT_COPY : DROPEFFECT_NONE;
    } else if (is_bin) {
        *eff = (*eff & DROPEFFECT_MOVE) ? DROPEFFECT_MOVE : DROPEFFECT_NONE;
    } else if (is_col) {
        // Ranger n'est ni copier ni deplacer : l'effet annonce a la source est LIEN, pour qu'elle
        // ne supprime rien -- un depot dans une collection qui ferait disparaitre le fichier de
        // son dossier serait la pire surprise possible. Si la source ne propose pas le lien
        // (*eff est le masque de ce qu'elle accepte), copier reste sans danger : on ne copie rien.
        *eff = (*eff & DROPEFFECT_LINK) ? DROPEFFECT_LINK : DROPEFFECT_COPY;
    } else if (droppable) {
        // Vers une ARCHIVE, COPIER par defaut meme sur le meme disque, comme l'Explorateur :
        // deposer dans un zip, c'est en faire une copie compressee, pas deplacer l'original.
        char zp_[1024], zi_[1024];
        int same = dt->src_drive && dest[1] == ':' && towupper((wint_t)dest[0]) == dt->src_drive &&
                   !zipops_split(dest, zp_, sizeof(zp_), zi_, sizeof(zi_));
        *eff = dt_choose_effect(keys, *eff, same);
    } else {
        *eff = DROPEFFECT_NONE;
    }
    // Une archive en lecture seule (.7z, .tar.xz) ne recoit rien : le curseur le dit d'avance.
    if (*eff != DROPEFFECT_NONE && !is_col && !is_bin && zipops_readonly(dest, 0)) *eff = DROPEFFECT_NONE;
    g_dnd_effect = is_col ? 3 : (*eff == DROPEFFECT_MOVE) ? 2 : (*eff == DROPEFFECT_COPY) ? 1 : 0;
}

// --- IDropTarget ---

static HRESULT STDMETHODCALLTYPE dt_QueryInterface(IDropTarget *self, REFIID riid, void **out) {
    if (!out) return E_POINTER;
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_IDropTarget)) {
        *out = self;
        self->lpVtbl->AddRef(self);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE dt_AddRef(IDropTarget *self)  { return (ULONG)InterlockedIncrement(&((DropTarget *)self)->refs); }
static ULONG STDMETHODCALLTYPE dt_Release(IDropTarget *self) { return (ULONG)InterlockedDecrement(&((DropTarget *)self)->refs); }

static HRESULT STDMETHODCALLTYPE dt_DragEnter(IDropTarget *self, IDataObject *dobj, DWORD keys, POINTL pt, DWORD *eff) {
    DropTarget *dt = (DropTarget *)self;
    int hdrop = dobj && dt_query_files(dobj);
    dt->virt = !hdrop && dobj && dt_query_virtual(dobj);   // CF_HDROP present : on le prefere
    {
        char zp_[1024], zi_[1024];
        dt->ownzip = g_src_n > 0 && zipops_item(g_src_paths[0], zp_, sizeof(zp_), zi_, sizeof(zi_));
        if (dt->ownzip) dt->virt = 0;
    }
    dt->has_files = hdrop || dt->virt || dt->ownzip;
    dt->src_drive = hdrop ? dt_src_drive(dobj) : 0;
    dt->right_drag = (keys & MK_RBUTTON) != 0;
    g_dnd_active = dt->has_files;
    dd_wheel_hook_set(dt->has_files);
    dt_update(dt, pt, keys, eff);
    if (g_dth) g_dth->lpVtbl->DragEnter(g_dth, dt->hwnd, dobj, (POINT *)&pt, *eff);
    dnd_repaint();
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE dt_DragOver(IDropTarget *self, DWORD keys, POINTL pt, DWORD *eff) {
    DropTarget *dt = (DropTarget *)self;
    POINT ap = { pt.x, pt.y };
    ScreenToClient(dt->hwnd, &ap);
    if (keys & MK_RBUTTON) dt->right_drag = 1;   // colle : au Drop les boutons sont relaches
    dnd_autoscroll(ap.x, ap.y);
    dt_update(dt, pt, keys, eff);
    if (dt->has_files) dnd_spring_tick(ap.x, ap.y);   // survol prolonge = naviguer (+ touches)
    if (g_dth) g_dth->lpVtbl->DragOver(g_dth, (POINT *)&pt, *eff);
    dnd_repaint();   // continu : le badge suit le curseur, le remplissage du spring s'anime
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE dt_DragLeave(IDropTarget *self) {
    (void)self;
    g_dnd_active = 0;
    g_dnd_target[0] = 0;
    g_dnd_effect = 0;
    dd_wheel_hook_set(0);
    dnd_drag_end(0);   // parti ailleurs / annule : la vue revient au dossier initial
    if (g_dth) g_dth->lpVtbl->DragLeave(g_dth);
    dnd_repaint();
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE dt_Drop(IDropTarget *self, IDataObject *dobj, DWORD keys, POINTL pt, DWORD *eff) {
    DropTarget *dt = (DropTarget *)self;
    dt_update(dt, pt, keys, eff);
    if (g_dth) g_dth->lpVtbl->Drop(g_dth, dobj, (POINT *)&pt, *eff);
    char dest[1024];
    snprintf(dest, sizeof(dest), "%s", g_dnd_target);
    g_dnd_active = 0;
    g_dnd_target[0] = 0;
    dd_wheel_hook_set(0);

    if (!dobj || !dest[0] || *eff == DROPEFFECT_NONE) { dnd_drag_end(0); dnd_repaint(); return S_OK; }

    // NOS elements d'archive : extraits par app/zipops.c. On annonce toujours COPIER a la source :
    // c'est nous, et l'element ne quitte l'archive qu'une fois extrait (zipops_done).
    if (dt->ownzip) {
        int move = (*eff == DROPEFFECT_MOVE);
        *eff = DROPEFFECT_COPY;
        if (dt->right_drag) {
            // Bouton droit : meme menu "Copier ici / Deplacer ici" que pour des fichiers.
            dnd_rdrop_finish(0);
            char **cp = (char **)calloc((size_t)g_src_n, sizeof(char *));
            int k = 0;
            for (int i = 0; cp && i < g_src_n; i++) if ((cp[k] = _strdup(g_src_paths[i])) != NULL) k++;
            if (k) {
                g_rdrop_paths = cp; g_rdrop_n = k;
                snprintf(g_rdrop_dest, sizeof(g_rdrop_dest), "%s", dest);
                g_rdrop_x = g_dnd_px; g_rdrop_y = g_dnd_py;
                g_rdrop_move_default = move;
                g_rdrop_pending = 1;
            } else free(cp);
            dnd_drag_end(1);
            dnd_repaint();
            return S_OK;
        }
        if (!zipops_add(dest, g_src_paths, g_src_n, move)) zipops_extract(dest, g_src_paths, g_src_n, move);
        dnd_drag_end(1);
        dnd_after_drop(dest);
        return S_OK;
    }

    // Fichiers VIRTUELS (navigateur, messagerie) : on recueille ici ce qu'il faut -- le data
    // object n'est valide que pendant ce Drop -- et ils s'ecrivent sur un fil a part. Pas de menu
    // "Copier / Deplacer ici" : il n'y a que copier.
    if (dt->virt) {
        if (!dnd_drop_virtual(dobj, dest, 0)) *eff = DROPEFFECT_NONE;
        dnd_drag_end(1);
        dnd_after_drop(dest);
        return S_OK;
    }

    FORMATETC fmt = { CF_HDROP, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    STGMEDIUM med = {0};
    if (FAILED(dobj->lpVtbl->GetData(dobj, &fmt, &med))) { dnd_drag_end(1); dnd_repaint(); return S_OK; }

    HDROP hd = (HDROP)med.hGlobal;
    // DEPLACER dans le dossier ou les fichiers sont DEJA (drop interne sur place) : ne rien
    // faire, comme l'Explorateur (sinon SHFileOperation racle une erreur inutile).
    if (*eff == DROPEFFECT_MOVE && !dt->right_drag) {   // (drag droit : Copier ici a un sens sur place)
        wchar_t w0[1024];
        if (DragQueryFileW(hd, 0, w0, 1024)) {
            wchar_t wdest[1024];
            if (MultiByteToWideChar(CP_UTF8, 0, dest, -1, wdest, 1024) > 0) {
                wchar_t *bs = wcsrchr(w0, L'\\');
                if (bs) {
                    *bs = 0;
                    size_t dl = wcslen(wdest);
                    while (dl > 3 && wdest[dl - 1] == L'\\') wdest[--dl] = 0;   // normalise
                    if (_wcsicmp(w0, wdest) == 0) {
                        ReleaseStgMedium(&med);
                        dnd_drag_end(1);   // depot volontaire (meme sans effet) : la vue reste
                        dnd_repaint();
                        return S_OK;
                    }
                }
            }
        }
    }
    UINT n = DragQueryFileW(hd, 0xFFFFFFFF, NULL, 0);
    if (n > 0) {
        // Chemins UTF-8 (tableau + buffers), passes a fileops_copy_move.
        char **paths = (char **)calloc(n, sizeof(char *));
        UINT ok = 0;
        if (paths) {
            for (UINT i = 0; i < n; i++) {
                wchar_t w[1024];
                if (!DragQueryFileW(hd, i, w, 1024)) continue;
                int need = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
                if (need <= 0) continue;
                paths[ok] = (char *)malloc((size_t)need);
                if (!paths[ok]) break;
                WideCharToMultiByte(CP_UTF8, 0, w, -1, paths[ok], need, NULL, NULL);
                ok++;
            }
            if (ok > 0) {
                if (col_path_id(dest) >= 0 || strcmp(dest, "::col:new") == 0) {
                    // COLLECTION : on range, quel que soit le bouton. Pas de menu "copier /
                    // deplacer" pour un drag droit : il n'y a qu'une chose a faire ici.
                    dnd_drop_collection(dest, (const char *const *)paths, (int)ok);
                } else if (strcmp(dest, BIN_PATH) == 0) {
                    // CORBEILLE : on supprime (vers la corbeille, donc reversible), quel que
                    // soit le bouton -- il n'y a rien d'autre a y faire.
                    FopCtx c = {0};
                    c.pane = -1;
                    fileops_delete((const char *const *)paths, (int)ok, dt->hwnd, &c, NULL, 0);
                    *eff = DROPEFFECT_MOVE;
                } else if (dt->right_drag) {
                    // BOUTON DROIT : on DIFFERE -- main.c affiche "Copier ici / Deplacer ici /
                    // Annuler" au point du lacher et rappelle dnd_rdrop_finish avec le choix.
                    dnd_rdrop_finish(0);                    // purge une eventuelle attente
                    g_rdrop_paths = paths; g_rdrop_n = (int)ok;
                    snprintf(g_rdrop_dest, sizeof(g_rdrop_dest), "%s", dest);
                    g_rdrop_x = g_dnd_px; g_rdrop_y = g_dnd_py;
                    g_rdrop_move_default = (*eff == DROPEFFECT_MOVE);
                    g_rdrop_pending = 1;
                    *eff = DROPEFFECT_COPY;   // jamais MOVE ici : la source ne doit rien supprimer
                    paths = NULL;             // possession transferee a l'attente
                } else if (zipops_add(dest, (const char *const *)paths, (int)ok, *eff == DROPEFFECT_MOVE)) {
                    // ARCHIVE : c'est nous qui ecrivons. On annonce COPIER a la source meme pour un
                    // deplacement : sinon elle supprimerait les originaux tout de suite, avant que
                    // l'archive ne les tienne. Les originaux partent a la Corbeille APRES (zipops_done).
                    *eff = DROPEFFECT_COPY;
                } else {
                    FopCtx c = {0};
                    c.pane = -1;
                    snprintf(c.dir, sizeof(c.dir), "%s", dest);
                    fileops_copy_move((const char *const *)paths, (int)ok, dest,
                                      *eff == DROPEFFECT_MOVE, dt->hwnd, &c);
                }
            }
            if (paths) {
                for (UINT i = 0; i < ok; i++) free(paths[i]);
                free(paths);
            }
        }
    }
    ReleaseStgMedium(&med);
    dnd_drag_end(1);   // depot reussi : on RESTE dans le dossier atteint par le spring
    if (dt->right_drag) dnd_repaint();   // le menu s'affiche a la frame suivante
    else                dnd_after_drop(dest);
    return S_OK;
}

// ======================= Phase 2 : drag SORTANT =======================
// IDropSource minimal : Echap = annuler, bouton relache = lacher, curseurs par defaut.
typedef struct { IDropSource is; LONG refs; } DropSource;

static HRESULT STDMETHODCALLTYPE ds_QueryInterface(IDropSource *self, REFIID riid, void **out) {
    if (!out) return E_POINTER;
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_IDropSource)) {
        *out = self;
        self->lpVtbl->AddRef(self);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE ds_AddRef(IDropSource *self)  { return (ULONG)InterlockedIncrement(&((DropSource *)self)->refs); }
static ULONG STDMETHODCALLTYPE ds_Release(IDropSource *self) { return (ULONG)InterlockedDecrement(&((DropSource *)self)->refs); }
static int g_ds_right = 0;   // le drag sortant courant a demarre au bouton DROIT
static ULONGLONG g_ds_t_drop = 0;   // instant du lacher (mesure du temps rendu par la cible)
static HRESULT STDMETHODCALLTYPE ds_QueryContinueDrag(IDropSource *self, BOOL esc, DWORD keys) {
    (void)self;
    DWORD btn   = g_ds_right ? MK_RBUTTON : MK_LBUTTON;   // bouton porteur
    DWORD other = g_ds_right ? MK_LBUTTON : MK_RBUTTON;   // l'autre presse = annuler (standard)
    if (esc || (keys & other)) return DRAGDROP_S_CANCEL;
    if (!(keys & btn)) { g_ds_t_drop = GetTickCount64(); return DRAGDROP_S_DROP; }
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE ds_GiveFeedback(IDropSource *self, DWORD eff) {
    (void)self; (void)eff;
    return DRAGDROP_S_USEDEFAULTCURSORS;
}
static IDropSourceVtbl g_ds_vtbl = {
    ds_QueryInterface, ds_AddRef, ds_Release, ds_QueryContinueDrag, ds_GiveFeedback,
};

// BHID_DataObject : defini localement (present dans les headers recents seulement).
static const GUID s_BHID_DataObject =
    { 0xb8c0bd9f, 0xed24, 0x455c, { 0x83, 0xe6, 0xd5, 0x39, 0x0c, 0x4f, 0xe8, 0xc4 } };

// Data object COMPLET du shell pour ces chemins (CF_HDROP + formats shell + support d'image
// de drag) : PIDLs -> IShellItemArray -> BindToHandler(BHID_DataObject).
static IDataObject *ds_make_dataobject(const char *const *paths, int count) {
    LPITEMIDLIST *pidls = (LPITEMIDLIST *)calloc((size_t)count, sizeof(LPITEMIDLIST));
    if (!pidls) return NULL;
    int n = 0, skipped = 0;
    for (int i = 0; i < count; i++) {
        wchar_t w[1024];
        if (MultiByteToWideChar(CP_UTF8, 0, paths[i], -1, w, 1024) <= 0) continue;
        LPITEMIDLIST p = NULL;
        if (SUCCEEDED(SHParseDisplayName(w, NULL, &p, 0, NULL)) && p) { pidls[n++] = p; continue; }
        // Nom que le shell ne sait pas designer : l'element ne peut PAS faire partie du lot.
        // Sans ce compte, on partait avec une charge amputee et l'utilisateur croyait avoir
        // depose ce qu'il avait pris.
        if (files_name_shell_hostile(paths[i])) skipped++;
    }
    if (skipped > 0) app_toast(tr(STR_OP_SKIPPED), skipped);
    IDataObject *dobj = NULL;
    if (n > 0) {
        IShellItemArray *sia = NULL;
        if (SUCCEEDED(SHCreateShellItemArrayFromIDLists((UINT)n, (LPCITEMIDLIST *)pidls, &sia)) && sia) {
            sia->lpVtbl->BindToHandler(sia, NULL, &s_BHID_DataObject, &IID_IDataObject, (void **)&dobj);
            sia->lpVtbl->Release(sia);
        }
    }
    for (int i = 0; i < n; i++) CoTaskMemFree(pidls[i]);
    free(pidls);
    return dobj;
}

// IDataObjectAsyncCapability (ex-IAsyncOperation) : defini localement, comme BHID_DataObject.
static const GUID s_IID_IDataObjectAsyncCapability =
    { 0x3d8b0590, 0xf691, 0x11d2, { 0x8e, 0xa9, 0x00, 0x60, 0x97, 0xdf, 0x5b, 0xd4 } };

// Depot ASYNCHRONE. DoDragDrop ne rend la main qu'au retour du Drop de la cible ; or la cible
// shell (l'Explorateur, le bureau) fait la copie DANS son Drop, sauf si le data object se declare
// asynchrone. Sans ca, deposer une image disque de quelques Go sur une cle USB nous figeait le
// temps de toute la copie -- des minutes -- et avec nous le bureau, et le glisser-deposer de tout
// le systeme (il n'y en a qu'un a la fois). Mesure ici : 4 Go deposes dans l'Explorateur, notre
// fenetre bloquee 2,2 a 2,9 s sur un SSD rapide.
//
// Le data object du shell expose bien IDataObjectAsyncCapability, mais IGNORE SetAsyncMode :
// S_OK, puis GetAsyncMode relit FAUX (mesure, avec TRUE comme avec VARIANT_TRUE). On l'ENVELOPPE
// donc dans un objet a nous, qui delegue tout le transfert (formats, image du fantome) et repond
// lui-meme au protocole asynchrone. La cible le voit asynchrone, appelle StartOperation, copie sur
// son propre thread avec sa propre fenetre de progression, et nous rend la main.
typedef struct AsyncDataObject {
    IDataObject                ido;     // en tete : un pointeur sur l'objet EST son IDataObject
    IDataObjectAsyncCapability iac;
    volatile LONG refs;
    IDataObject  *inner;                // le data object du shell, qui porte les donnees
    BOOL          async_on, in_op;
} AsyncDataObject;

#define ADO_FROM_IAC(p) ((AsyncDataObject *)((char *)(p) - offsetof(AsyncDataObject, iac)))

static HRESULT STDMETHODCALLTYPE ado_QueryInterface(IDataObject *self, REFIID riid, void **out) {
    AsyncDataObject *o = (AsyncDataObject *)self;
    if (!out) return E_POINTER;
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_IDataObject)) *out = &o->ido;
    else if (IsEqualIID(riid, &s_IID_IDataObjectAsyncCapability))         *out = &o->iac;
    // Le reste (interfaces annexes du shell) : celles de l'objet enveloppe.
    else return o->inner->lpVtbl->QueryInterface(o->inner, riid, out);
    InterlockedIncrement(&o->refs);
    return S_OK;
}
static ULONG STDMETHODCALLTYPE ado_AddRef(IDataObject *self) {
    return (ULONG)InterlockedIncrement(&((AsyncDataObject *)self)->refs);
}
static ULONG STDMETHODCALLTYPE ado_Release(IDataObject *self) {
    AsyncDataObject *o = (AsyncDataObject *)self;
    LONG r = InterlockedDecrement(&o->refs);
    if (r == 0) { o->inner->lpVtbl->Release(o->inner); free(o); }
    return (ULONG)r;
}
// Le transfert lui-meme : entierement celui du shell.
static HRESULT STDMETHODCALLTYPE ado_GetData(IDataObject *self, FORMATETC *f, STGMEDIUM *m) {
    IDataObject *in = ((AsyncDataObject *)self)->inner; return in->lpVtbl->GetData(in, f, m);
}
static HRESULT STDMETHODCALLTYPE ado_GetDataHere(IDataObject *self, FORMATETC *f, STGMEDIUM *m) {
    IDataObject *in = ((AsyncDataObject *)self)->inner; return in->lpVtbl->GetDataHere(in, f, m);
}
static HRESULT STDMETHODCALLTYPE ado_QueryGetData(IDataObject *self, FORMATETC *f) {
    IDataObject *in = ((AsyncDataObject *)self)->inner; return in->lpVtbl->QueryGetData(in, f);
}
static HRESULT STDMETHODCALLTYPE ado_GetCanonicalFormatEtc(IDataObject *self, FORMATETC *fi, FORMATETC *fo) {
    IDataObject *in = ((AsyncDataObject *)self)->inner; return in->lpVtbl->GetCanonicalFormatEtc(in, fi, fo);
}
static HRESULT STDMETHODCALLTYPE ado_SetData(IDataObject *self, FORMATETC *f, STGMEDIUM *m, BOOL rel) {
    IDataObject *in = ((AsyncDataObject *)self)->inner; return in->lpVtbl->SetData(in, f, m, rel);
}
static HRESULT STDMETHODCALLTYPE ado_EnumFormatEtc(IDataObject *self, DWORD dir, IEnumFORMATETC **e) {
    IDataObject *in = ((AsyncDataObject *)self)->inner; return in->lpVtbl->EnumFormatEtc(in, dir, e);
}
static HRESULT STDMETHODCALLTYPE ado_DAdvise(IDataObject *self, FORMATETC *f, DWORD a, IAdviseSink *s, DWORD *c) {
    IDataObject *in = ((AsyncDataObject *)self)->inner; return in->lpVtbl->DAdvise(in, f, a, s, c);
}
static HRESULT STDMETHODCALLTYPE ado_DUnadvise(IDataObject *self, DWORD c) {
    IDataObject *in = ((AsyncDataObject *)self)->inner; return in->lpVtbl->DUnadvise(in, c);
}
static HRESULT STDMETHODCALLTYPE ado_EnumDAdvise(IDataObject *self, IEnumSTATDATA **e) {
    IDataObject *in = ((AsyncDataObject *)self)->inner; return in->lpVtbl->EnumDAdvise(in, e);
}
static IDataObjectVtbl g_ado_vtbl = {
    ado_QueryInterface, ado_AddRef, ado_Release, ado_GetData, ado_GetDataHere, ado_QueryGetData,
    ado_GetCanonicalFormatEtc, ado_SetData, ado_EnumFormatEtc, ado_DAdvise, ado_DUnadvise, ado_EnumDAdvise,
};

// Le protocole asynchrone. La cible demande le mode, annonce le debut de son operation, et sa fin.
static HRESULT STDMETHODCALLTYPE aac_QueryInterface(IDataObjectAsyncCapability *self, REFIID riid, void **out) {
    return ado_QueryInterface(&ADO_FROM_IAC(self)->ido, riid, out);
}
static ULONG STDMETHODCALLTYPE aac_AddRef(IDataObjectAsyncCapability *self)  { return ado_AddRef(&ADO_FROM_IAC(self)->ido); }
static ULONG STDMETHODCALLTYPE aac_Release(IDataObjectAsyncCapability *self) { return ado_Release(&ADO_FROM_IAC(self)->ido); }
static HRESULT STDMETHODCALLTYPE aac_SetAsyncMode(IDataObjectAsyncCapability *self, BOOL on) {
    ADO_FROM_IAC(self)->async_on = on ? TRUE : FALSE; return S_OK;
}
static HRESULT STDMETHODCALLTYPE aac_GetAsyncMode(IDataObjectAsyncCapability *self, BOOL *on) {
    if (!on) return E_POINTER;
    *on = ADO_FROM_IAC(self)->async_on ? VARIANT_TRUE : VARIANT_FALSE; return S_OK;
}
static HRESULT STDMETHODCALLTYPE aac_StartOperation(IDataObjectAsyncCapability *self, IBindCtx *bc) {
    (void)bc; ADO_FROM_IAC(self)->in_op = TRUE; return S_OK;
}
static HRESULT STDMETHODCALLTYPE aac_InOperation(IDataObjectAsyncCapability *self, BOOL *in) {
    if (!in) return E_POINTER;
    *in = ADO_FROM_IAC(self)->in_op ? VARIANT_TRUE : VARIANT_FALSE; return S_OK;
}
static HRESULT STDMETHODCALLTYPE aac_EndOperation(IDataObjectAsyncCapability *self, HRESULT hr, IBindCtx *bc, DWORD eff) {
    (void)bc;
    ADO_FROM_IAC(self)->in_op = FALSE;
    LOG("dnd: la cible a termine son operation asynchrone (hr=0x%08lX, effet %lu)", (unsigned long)hr, (unsigned long)eff);
    return S_OK;
}
static IDataObjectAsyncCapabilityVtbl g_aac_vtbl = {
    aac_QueryInterface, aac_AddRef, aac_Release, aac_SetAsyncMode, aac_GetAsyncMode,
    aac_StartOperation, aac_InOperation, aac_EndOperation,
};

// Enveloppe `inner` (dont elle prend la reference) dans un data object asynchrone. NULL si
// l'allocation rate -- l'appelant garde alors `inner` tel quel (depot synchrone, comme avant).
static IDataObject *ds_wrap_async(IDataObject *inner) {
    AsyncDataObject *o = (AsyncDataObject *)calloc(1, sizeof(AsyncDataObject));
    if (!o) return NULL;
    o->ido.lpVtbl = &g_ado_vtbl;
    o->iac.lpVtbl = &g_aac_vtbl;
    o->refs     = 1;
    o->inner    = inner;
    o->async_on = TRUE;
    return &o->ido;
}

// Image fantome du drag SORTANT : icone 32px du 1er fichier sur bitmap 32 bits, confiee au
// data object via IDragSourceHelper (la cible cooperante -- Explorateur, nous -- l'affiche).
static void ds_set_drag_image(IDataObject *dobj, const char *first_path) {
    IDragSourceHelper *dsh = NULL;
    if (FAILED(CoCreateInstance(&CLSID_DragDropHelper, NULL, CLSCTX_INPROC_SERVER,
                                &IID_IDragSourceHelper, (void **)&dsh)) || !dsh) return;
    wchar_t w[1024] = { 0 };
    SHFILEINFOW sfi = {0};
    int got = MultiByteToWideChar(CP_UTF8, 0, first_path, -1, w, 1024) > 0 &&
              SHGetFileInfoW(w, 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_LARGEICON) && sfi.hIcon;
    // Element d'archive : le shell ne connait pas ce chemin -- l'icone de son type suffit.
    if (!got && w[0]) {
        const wchar_t *lf = wcsrchr(w, L'\\');
        got = SHGetFileInfoW(lf ? lf + 1 : w, FILE_ATTRIBUTE_NORMAL, &sfi, sizeof(sfi),
                             SHGFI_ICON | SHGFI_LARGEICON | SHGFI_USEFILEATTRIBUTES) && sfi.hIcon;
    }
    if (got) {
        int sz = 32;
        BITMAPINFO bi = {0};
        bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
        bi.bmiHeader.biWidth = sz; bi.bmiHeader.biHeight = -sz;   // top-down
        bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
        void *bits = NULL;
        HDC hdc = CreateCompatibleDC(NULL);
        HBITMAP hbm = CreateDIBSection(hdc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
        if (hbm) {
            HGDIOBJ old = SelectObject(hdc, hbm);
            DrawIconEx(hdc, 0, 0, sfi.hIcon, sz, sz, 0, NULL, DI_NORMAL);
            SelectObject(hdc, old);
            SHDRAGIMAGE img = {0};
            img.sizeDragImage.cx = sz; img.sizeDragImage.cy = sz;
            img.ptOffset.x = sz / 2; img.ptOffset.y = sz / 2;
            img.hbmpDragImage = hbm;                 // possede par le helper en cas de succes
            img.crColorKey = CLR_NONE;
            if (FAILED(dsh->lpVtbl->InitializeFromBitmap(dsh, &img, dobj)))
                DeleteObject(hbm);
        }
        DeleteDC(hdc);
        DestroyIcon(sfi.hIcon);
    }
    dsh->lpVtbl->Release(dsh);
}

// Garde de REENTRANCE. DoDragDrop est une boucle MODALE : elle continue a distribuer des
// messages a notre fenetre pendant le glissement. Si l'un d'eux relancait un glissement, on
// entrerait une seconde fois ici -- or g_src_paths / g_ds_right sont des GLOBAUX : le
// glissement interne verrait les chemins du mauvais, et le retour du plus profond les
// remettrait a NULL alors que le premier tourne encore (lecture de pointeur nul dans la garde
// "on se lache sur soi-meme"). La boucle modale mange les messages souris, ce qui rend le cas
// difficile a provoquer -- raison de plus pour le fermer plutot que de parier dessus.
static int g_dd_inside = 0;

static int dd_begin(const char *const *paths, int count, HWND hwnd, int right) {
    (void)hwnd;
    if (count <= 0 || g_dd_inside) return 0;
    g_dd_inside = 1;
    g_ds_right = right;
    // Elements d'archive : nos fichiers virtuels (cf. arcclip.c), pour tous les formats -- le
    // dossier compresse de Windows ne comprend que le zip. Nos propres panneaux, eux, routent
    // ces elements par g_src_paths (dt->ownzip), sans lire les flux.
    IDataObject *dobj = arcclip_wanted(paths, count) ? arcclip_dataobject(paths, count) : ds_make_dataobject(paths, count);
    if (!dobj) { g_dd_inside = 0; return 0; }
    { IDataObject *w = ds_wrap_async(dobj); if (w) dobj = w; }   // prend la reference du shell
    ds_set_drag_image(dobj, paths[0]);

    DropSource src2 = {0};
    src2.is.lpVtbl = &g_ds_vtbl;
    src2.refs = 1;

    DWORD eff = DROPEFFECT_NONE;
    g_src_paths = paths; g_src_n = count;   // publies pour la garde "dans soi-meme" (drag interne)
    g_ds_t_drop = 0;
    HRESULT hr = DoDragDrop(dobj, &src2.is, DROPEFFECT_COPY | DROPEFFECT_MOVE | DROPEFFECT_LINK, &eff);
    // Le temps que la CIBLE a garde la main apres le lacher : tout ce temps-la, notre fenetre est
    // bloquee ici (et le glisser-deposer de tout le systeme attend avec elle).
    if (hr == DRAGDROP_S_DROP && g_ds_t_drop) {
        BOOL inop = FALSE;
        IDataObjectAsyncCapability *ac = NULL;
        if (SUCCEEDED(dobj->lpVtbl->QueryInterface(dobj, &s_IID_IDataObjectAsyncCapability, (void **)&ac)) && ac) {
            ac->lpVtbl->InOperation(ac, &inop);
            ac->lpVtbl->Release(ac);
        }
        LOG("dnd: glisser sortant depose (effet %lu), la cible a rendu la main en %llu ms%s",
            (unsigned long)eff, GetTickCount64() - g_ds_t_drop, inop ? " (copie asynchrone en cours)" : "");
    }
    g_src_paths = NULL; g_src_n = 0;
    dobj->lpVtbl->Release(dobj);
    g_ds_right = 0;
    g_dd_inside = 0;
    if (hr != DRAGDROP_S_DROP) return 0;
    return (eff & DROPEFFECT_MOVE) ? 2 : (eff & DROPEFFECT_COPY) ? 1 : 0;
}

int dragdrop_begin(const char *const *paths, int count, HWND hwnd) {
    if (mtp_any(paths, count)) { app_toast("%s", tr(STR_MTP_NODRAG)); return 0; }
    return dd_begin(paths, count, hwnd, 0);
}
int dragdrop_begin_right(const char *const *paths, int count, HWND hwnd) {
    if (mtp_any(paths, count)) { app_toast("%s", tr(STR_MTP_NODRAG)); return 0; }
    return dd_begin(paths, count, hwnd, 1);
}

static IDropTargetVtbl g_dt_vtbl = {
    dt_QueryInterface, dt_AddRef, dt_Release,
    dt_DragEnter, dt_DragOver, dt_DragLeave, dt_Drop,
};

int dragdrop_register(HWND hwnd) {
    g_dt.it.lpVtbl = &g_dt_vtbl;
    g_dt.refs = 1;
    g_dt.hwnd = hwnd;
    // Helper d'image de drag du shell (best-effort : sans lui, drop OK mais pas de fantome).
    CoCreateInstance(&CLSID_DragDropHelper, NULL, CLSCTX_INPROC_SERVER,
                     &IID_IDropTargetHelper, (void **)&g_dth);
    return SUCCEEDED(RegisterDragDrop(hwnd, &g_dt.it));
}

void dragdrop_unregister(HWND hwnd) {
    dd_wheel_hook_set(0);
    RevokeDragDrop(hwnd);
    virt_shutdown();
}
