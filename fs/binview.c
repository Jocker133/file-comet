#include "binview.h"
#include "app.h"        // LOG
#include <shlobj.h>     // CSIDL_BITBUCKET, IShellFolder, IEnumIDList, SHGetDataFromIDListW
#include <shlwapi.h>    // StrRetToBufW
#include <oleauto.h>    // VariantChangeType, VariantTimeToSystemTime
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "oleaut32.lib")

// SHCOLUMNID de la corbeille (shlguid.h) : emplacement d'origine et date de suppression.
static const GUID BIN_GUID_DISPLACED =
    { 0x9B174B33, 0x40FF, 0x11D2, { 0xA2, 0x7E, 0x00, 0xC0, 0x4F, 0xC3, 0x08, 0x71 } };
// Identifiants MESURES sur la corbeille de Windows 11, et non ceux de shlguid.h : celui-ci
// annonce 1 et 2 (PID_DISPLACED_FROM / _DATE), qui ne rendent rien. Les proprietes vivantes
// sont System.Recycle.DeletedFrom et System.Recycle.DateDeleted, aux rangs 2 et 3.
#define BIN_PID_DISPLACED_FROM 2
#define BIN_PID_DISPLACED_DATE 3

int bin_open(BinFolder *b) {
    memset(b, 0, sizeof(*b));
    // APARTMENTTHREADED : on invoquera des VERBES de menu contextuel sur ces entrees, et les
    // extensions du shell attendent une STA. Si le thread est deja dans un autre mode, on
    // fait avec -- l'enumeration et les colonnes n'y sont pas sensibles.
    HRESULT hrco = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    b->uninit = (hrco != RPC_E_CHANGED_MODE);

    LPITEMIDLIST   pidl = NULL;
    IShellFolder  *desktop = NULL, *bin = NULL;
    IShellFolder2 *bin2 = NULL;
    if (FAILED(SHGetFolderLocation(NULL, CSIDL_BITBUCKET, NULL, 0, &pidl)) || !pidl) goto fail;
    if (FAILED(SHGetDesktopFolder(&desktop)) || !desktop) goto fail;
    if (FAILED(desktop->lpVtbl->BindToObject(desktop, pidl, NULL, &IID_IShellFolder, (void **)&bin)) || !bin)
        goto fail;
    if (FAILED(bin->lpVtbl->QueryInterface(bin, &IID_IShellFolder2, (void **)&bin2))) bin2 = NULL;
    b->pidl = pidl; b->desktop = desktop; b->folder = bin; b->folder2 = bin2;
    return 1;

fail:
    if (desktop) desktop->lpVtbl->Release(desktop);
    if (pidl)    CoTaskMemFree(pidl);
    if (b->uninit) CoUninitialize();
    memset(b, 0, sizeof(*b));
    return 0;
}

void bin_close(BinFolder *b) {
    if (b->folder2) ((IShellFolder2 *)b->folder2)->lpVtbl->Release((IShellFolder2 *)b->folder2);
    if (b->folder)  ((IShellFolder *)b->folder)->lpVtbl->Release((IShellFolder *)b->folder);
    if (b->desktop) ((IShellFolder *)b->desktop)->lpVtbl->Release((IShellFolder *)b->desktop);
    if (b->pidl)    CoTaskMemFree((LPITEMIDLIST)b->pidl);
    if (b->uninit)  CoUninitialize();
    memset(b, 0, sizeof(*b));
}

// Lit une colonne de la corbeille dans un VARIANT converti au type voulu. 1 si lue.
static int bin_column(const BinFolder *b, const void *child, int pid, VARTYPE vt, VARIANT *out) {
    IShellFolder2 *psf2 = (IShellFolder2 *)b->folder2;
    if (!psf2) return 0;
    SHCOLUMNID scid;
    scid.fmtid = BIN_GUID_DISPLACED;
    scid.pid   = (DWORD)pid;
    VARIANT v;
    VariantInit(&v);
    int ok = 0;
    if (SUCCEEDED(psf2->lpVtbl->GetDetailsEx(psf2, (LPCITEMIDLIST)child, &scid, &v))) {
        VariantInit(out);
        ok = SUCCEEDED(VariantChangeType(out, &v, 0, vt));
        if (!ok) VariantClear(out);
    }
    VariantClear(&v);
    return ok;
}

int bin_item_from(const BinFolder *b, const void *child, wchar_t *out, int cap) {
    out[0] = 0;
    VARIANT sv;
    if (!bin_column(b, child, BIN_PID_DISPLACED_FROM, VT_BSTR, &sv)) return 0;
    if (sv.bstrVal) _snwprintf_s(out, (size_t)cap, _TRUNCATE, L"%ls", sv.bstrVal);
    VariantClear(&sv);
    return out[0] != 0;
}

int bin_item_name(const BinFolder *b, const void *child, wchar_t *out, int cap) {
    // SHGDN_FORPARSING rendrait l'emplacement INTERNE ($R......ext) : le nom d'origine est le
    // nom AFFICHE de l'entree.
    out[0] = 0;
    IShellFolder *psf = (IShellFolder *)b->folder;
    STRRET sr;
    memset(&sr, 0, sizeof(sr));
    if (FAILED(psf->lpVtbl->GetDisplayNameOf(psf, (LPCITEMIDLIST)child, SHGDN_INFOLDER, &sr)) ||
        FAILED(StrRetToBufW(&sr, (LPCITEMIDLIST)child, out, (UINT)cap))) { out[0] = 0; return 0; }
    return out[0] != 0;
}

int bin_item_origin(const BinFolder *b, const void *child, wchar_t *out, int cap) {
    wchar_t dir[1024], leaf[512];
    if (!bin_item_from(b, child, dir, 1024) || !bin_item_name(b, child, leaf, 512)) return 0;
    size_t dl = wcslen(dir);
    if (dl > 0 && dir[dl - 1] == L'\\') dir[dl - 1] = 0;   // racine "C:\" comprise
    _snwprintf_s(out, (size_t)cap, _TRUNCATE, L"%ls\\%ls", dir, leaf);
    return 1;
}

double bin_item_deleted(const BinFolder *b, const void *child) {
    VARIANT d;
    if (!bin_column(b, child, BIN_PID_DISPLACED_DATE, VT_DATE, &d)) return 0.0;
    double when = d.date;
    VariantClear(&d);
    return when;
}

// --- Logique pure ----------------------------------------------------------------------------

void bin_pick_name(const char *display, const char *found, char *out, int cap) {
    if (!display) display = "";
    if (!found)   found = "";
    size_t dl = strlen(display);
    // Le nom trouve dans les donnees de fichier peut etre le nom INTERNE de la corbeille
    // ($R + 6 caracteres + extension) : il ne dit rien a personne.
    int internal = (found[0] == '$' && (found[1] == 'R' || found[1] == 'I'));
    // Il prolonge le nom affiche quand celui-ci en est le radical : l'extension a ete cachee.
    int extends = dl > 0 && !internal && _strnicmp(found, display, dl) == 0 &&
                  (found[dl] == 0 || found[dl] == '.');
    snprintf(out, (size_t)cap, "%s", (extends && found[dl]) ? found : display);
}

unsigned long long bin_vdate_to_filetime(double vdate) {
    if (vdate == 0.0) return 0;
    SYSTEMTIME local, utc;
    FILETIME ft;
    if (!VariantTimeToSystemTime(vdate, &local)) return 0;
    if (!TzSpecificLocalTimeToSystemTime(NULL, &local, &utc)) return 0;
    if (!SystemTimeToFileTime(&utc, &ft)) return 0;
    ULARGE_INTEGER t;
    t.LowPart = ft.dwLowDateTime; t.HighPart = ft.dwHighDateTime;
    return (unsigned long long)t.QuadPart;
}

// --- Listing ---------------------------------------------------------------------------------

static unsigned long long ft_u64(FILETIME ft) {
    ULARGE_INTEGER t;
    t.LowPart = ft.dwLowDateTime; t.HighPart = ft.dwHighDateTime;
    return (unsigned long long)t.QuadPart;
}

static char *push_utf8(Arena *sa, const wchar_t *w) {
    int need = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    if (need <= 0) need = 1;
    char *s = (char *)arena_push(sa, (size_t)need, 1);
    if (need == 1) s[0] = 0;
    else WideCharToMultiByte(CP_UTF8, 0, w, -1, s, need, NULL, NULL);
    return s;
}

FileList bin_scan(Arena *ea, Arena *sa) {
    FileList list = { 0 };
    LARGE_INTEGER t0, t1, fq;
    QueryPerformanceFrequency(&fq); QueryPerformanceCounter(&t0);

    BinFolder b;
    if (!bin_open(&b)) {
        list.status = SCAN_UNAVAILABLE;
        LOG("corbeille: ouverture impossible");
        return list;
    }
    IShellFolder *psf = (IShellFolder *)b.folder;

    // Les dossiers d'origine sont rassembles sur le tas le temps de l'enumeration (on ne sait
    // pas combien d'entrees viennent), puis recopies dans l'arene des CHAINES : l'arene des
    // entrees ne doit contenir que des FileEntry, sans quoi le tableau cesse d'etre contigu.
    char **dirs = NULL;
    int    dcap = 0, count = 0, unnamed = 0;
    FileEntry *first = NULL;

    IEnumIDList *en = NULL;
    if (SUCCEEDED(psf->lpVtbl->EnumObjects(psf, NULL,
            SHCONTF_FOLDERS | SHCONTF_NONFOLDERS | SHCONTF_INCLUDEHIDDEN, &en)) && en) {
        LPITEMIDLIST child = NULL;
        ULONG got = 0;
        while (en->lpVtbl->Next(en, 1, &child, &got) == S_OK && got == 1) {
            wchar_t wdir[1024], wname[512];
            if (!bin_item_from(&b, child, wdir, 1024) || !bin_item_name(&b, child, wname, 512)) {
                unnamed++;
                CoTaskMemFree(child); child = NULL; got = 0;
                continue;
            }
            WIN32_FIND_DATAW fd;
            memset(&fd, 0, sizeof(fd));
            int has_fd = SUCCEEDED(SHGetDataFromIDListW(psf, child, SHGDFIL_FINDDATA, &fd, sizeof(fd)));
            SFGAOF attrs = SFGAO_FOLDER | SFGAO_STREAM;
            LPCITEMIDLIST cc = child;
            if (FAILED(psf->lpVtbl->GetAttributesOf(psf, 1, &cc, &attrs))) attrs = 0;

            // Nom : l'affiche, complete par le nom des donnees de fichier si l'extension y manque.
            char disp8[1024], found8[1024] = "", name8[1024];
            WideCharToMultiByte(CP_UTF8, 0, wname, -1, disp8, sizeof(disp8), NULL, NULL);
            if (has_fd) WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, found8, sizeof(found8), NULL, NULL);
            bin_pick_name(disp8, found8, name8, sizeof(name8));
            if (count < 3) LOG("corbeille: affiche=\"%s\" trouve=\"%s\" de=\"%ls\"", disp8, found8, wdir);

            if (count == dcap) {
                int ncap = dcap ? dcap * 2 : 64;
                char **nd = (char **)realloc(dirs, sizeof(char *) * (size_t)ncap);
                if (!nd) { CoTaskMemFree(child); break; }
                dirs = nd; dcap = ncap;
            }
            size_t nl = strlen(name8) + 1;
            char *nm = (char *)arena_push(sa, nl, 1);
            memcpy(nm, name8, nl);
            dirs[count] = push_utf8(sa, wdir);

            FileEntry *e = arena_push_struct(ea, FileEntry);
            if (count == 0) first = e;
            memset(e, 0, sizeof(*e));
            e->name      = nm;
            // Dossier ou fichier : les donnees de fichier le disent sans ambiguite. Le drapeau du
            // shell, lui, marque aussi les archives comme des dossiers (elles se parcourent) ; il
            // ne sert qu'en repli, corrige par SFGAO_STREAM qui distingue un fichier navigable.
            if (has_fd) e->is_dir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? 1 : 0;
            else        e->is_dir = ((attrs & SFGAO_FOLDER) && !(attrs & SFGAO_STREAM)) ? 1 : 0;
            e->is_hidden = (fd.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) ? 1 : 0;
            e->is_system = (fd.dwFileAttributes & FILE_ATTRIBUTE_SYSTEM) ? 1 : 0;
            ULARGE_INTEGER sz; sz.LowPart = fd.nFileSizeLow; sz.HighPart = fd.nFileSizeHigh;
            e->size       = e->is_dir ? 0 : (unsigned long long)sz.QuadPart;
            e->size_ready = 1;   // rien a mesurer : le contenu d'un dossier supprime n'est plus la
            // La date de suppression prend la place de la modification -- l'en-tete de colonne le
            // dit. Sans elle, la derniere ecriture d'origine, pour ne pas laisser la ligne sans date.
            unsigned long long del = bin_vdate_to_filetime(bin_item_deleted(&b, child));
            e->mtime = del ? del : ft_u64(fd.ftLastWriteTime);
            e->ctime = ft_u64(fd.ftCreationTime);
            e->atime = ft_u64(fd.ftLastAccessTime);
            count++;
            CoTaskMemFree(child); child = NULL; got = 0;
        }
        en->lpVtbl->Release(en);
    }
    bin_close(&b);

    if (count > 0) {
        char **d = arena_push_array(sa, char *, count);
        memcpy(d, dirs, sizeof(char *) * (size_t)count);
        list.dirs = d;
    }
    free(dirs);
    list.entries = first;
    list.count   = count;
    list.status  = SCAN_OK;
    QueryPerformanceCounter(&t1);
    LOG("corbeille: %d element(s) (%d sans emplacement) en %.0f ms", count, unnamed,
        1000.0 * (double)(t1.QuadPart - t0.QuadPart) / (double)fq.QuadPart);
    return list;
}
