// fs/viewsite.c -- site d'ouverture qui decrit la vue d'ou vient le fichier (cf. viewsite.h).
//
// UN objet COM, une identite, un compteur : IServiceProvider (le site), et la vue qu'il sert --
// IFolderView2, IPersistIDList (le dossier), IColumnManager (les colonnes). Les donnees sont
// figees a la creation ; le compteur est atomique : le lanceur peut appeler depuis un autre
// thread et garder l'objet apres le retour de ShellExecuteEx.

#define COBJMACROS
#include "viewsite.h"
#include <shlobj.h>
#include <shobjidl.h>
#include <servprov.h>
#include <stdlib.h>
#include <string.h>

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "uuid.lib")      // IID_IShellItem, BHID_*, CLSID_ShellFSFolder

// Clefs et identifiants definis ici : propkey.h/initguid.h dans une unite C imposent d'en
// choisir une seule qui instancie les GUID, et ceux-ci ne servent qu'a ce module.
static const GUID FMTID_Storage_ = { 0xb725f130, 0x47ef, 0x101a, { 0xa5, 0xf1, 0x02, 0x60, 0x8c, 0x9e, 0xeb, 0xac } };
static const GUID SID_SFolderView_ = { 0xcde725b0, 0xccc9, 0x4519, { 0x91, 0x7e, 0x32, 0x5d, 0x72, 0xfa, 0xb4, 0xce } };
static const IID  IID_IPersistIDList_ = { 0x1079acfc, 0x29bd, 0x11d3, { 0x8e, 0x0d, 0x00, 0xc0, 0x4f, 0x68, 0x37, 0xd5 } };
static const IID  IID_IColumnManager_ = { 0xd8ec27bb, 0x3f3b, 0x4042, { 0xb1, 0x0a, 0x4a, 0xcf, 0xd9, 0x24, 0xd4, 0x53 } };
static const IID  IID_IFolderView_  = { 0xcde725b0, 0xccc9, 0x4519, { 0x91, 0x7e, 0x32, 0x5d, 0x72, 0xfa, 0xb4, 0xce } };
static const IID  IID_IFolderView2_ = { 0x1af3a467, 0x214f, 0x4298, { 0x90, 0x8e, 0x06, 0xb0, 0x3e, 0x0b, 0x39, 0xf9 } };

// Propriete de tri d'une valeur de SortCol (fs/files.h). Toutes dans FMTID_Storage.
static PROPERTYKEY sort_key(int sort) {
    static const DWORD pid[] = { 10 /* nom */, 4 /* type */, 14 /* modifie */, 12 /* taille */,
                                 15 /* cree */, 16 /* consulte */ };
    PROPERTYKEY k;
    k.fmtid = FMTID_Storage_;
    k.pid = (sort >= 0 && sort < (int)(sizeof(pid) / sizeof(pid[0]))) ? pid[sort] : 10;
    return k;
}

typedef struct ViewSite {
    IServiceProvider sp;      // identite COM (IUnknown)
    IFolderView2     fv;
    IPersistIDList   pid;
    IColumnManager   cm;
    volatile LONG    ref;
    PIDLIST_ABSOLUTE folder;  // dossier de la vue
    PIDLIST_ABSOLUTE item;    // le fichier ouvert (seul element "selectionne")
    PROPERTYKEY      sort;
    int              desc;
} ViewSite;

#define VS_FROM(p, field) ((ViewSite *)((char *)(p) - offsetof(ViewSite, field)))

// ---------------------------------------------------------------------------------------- IUnknown
static HRESULT vs_qi(ViewSite *v, REFIID riid, void **ppv) {
    if (!ppv) return E_POINTER;
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_IServiceProvider)) *ppv = &v->sp;
    else if (IsEqualIID(riid, &IID_IFolderView_) || IsEqualIID(riid, &IID_IFolderView2_)) *ppv = &v->fv;
    else if (IsEqualIID(riid, &IID_IPersistIDList_) || IsEqualIID(riid, &IID_IPersist)) *ppv = &v->pid;
    else if (IsEqualIID(riid, &IID_IColumnManager_)) *ppv = &v->cm;
    else { *ppv = NULL; return E_NOINTERFACE; }
    InterlockedIncrement(&v->ref);
    return S_OK;
}
static ULONG vs_addref(ViewSite *v) { return (ULONG)InterlockedIncrement(&v->ref); }
static ULONG vs_release(ViewSite *v) {
    LONG r = InterlockedDecrement(&v->ref);
    if (r == 0) {
        if (v->folder) ILFree(v->folder);
        if (v->item)   ILFree(v->item);
        free(v);
    }
    return (ULONG)r;
}

// --------------------------------------------------------------------------------- IServiceProvider
static HRESULT STDMETHODCALLTYPE sp_qi(IServiceProvider *t, REFIID r, void **p) { return vs_qi(VS_FROM(t, sp), r, p); }
static ULONG STDMETHODCALLTYPE sp_addref(IServiceProvider *t) { return vs_addref(VS_FROM(t, sp)); }
static ULONG STDMETHODCALLTYPE sp_release(IServiceProvider *t) { return vs_release(VS_FROM(t, sp)); }
static HRESULT STDMETHODCALLTYPE sp_qs(IServiceProvider *t, REFGUID sid, REFIID riid, void **ppv) {
    if (!ppv) return E_POINTER;
    if (IsEqualGUID(sid, &SID_SFolderView_)) return vs_qi(VS_FROM(t, sp), riid, ppv);
    *ppv = NULL;
    return E_NOINTERFACE;
}
static IServiceProviderVtbl g_sp_vt = { sp_qi, sp_addref, sp_release, sp_qs };

// ------------------------------------------------------------------------------------- IFolderView2
#define FV(t) VS_FROM(t, fv)
static HRESULT STDMETHODCALLTYPE fv_qi(IFolderView2 *t, REFIID r, void **p) { return vs_qi(FV(t), r, p); }
static ULONG STDMETHODCALLTYPE fv_addref(IFolderView2 *t) { return vs_addref(FV(t)); }
static ULONG STDMETHODCALLTYPE fv_release(IFolderView2 *t) { return vs_release(FV(t)); }

static HRESULT STDMETHODCALLTYPE fv_GetCurrentViewMode(IFolderView2 *t, UINT *m) { (void)t; if (!m) return E_POINTER; *m = FVM_DETAILS; return S_OK; }
static HRESULT STDMETHODCALLTYPE fv_SetCurrentViewMode(IFolderView2 *t, UINT m) { (void)t; (void)m; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE fv_GetFolder(IFolderView2 *t, REFIID riid, void **ppv) {
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    IShellItem *si = NULL;
    HRESULT hr = SHCreateItemFromIDList(FV(t)->folder, &IID_IShellItem, (void **)&si);
    if (FAILED(hr)) return hr;
    hr = IShellItem_QueryInterface(si, riid, ppv);
    if (FAILED(hr)) hr = IShellItem_BindToHandler(si, NULL, &BHID_SFObject, riid, ppv);
    IShellItem_Release(si);
    return hr;
}
// La vue ne connait qu'UN element : le fichier ouvert, a l'indice 0. Le lanceur construit la
// liste des voisins lui-meme, a partir du dossier et du tri.
static HRESULT STDMETHODCALLTYPE fv_Item(IFolderView2 *t, int i, PITEMID_CHILD *pp) {
    if (!pp) return E_POINTER;
    *pp = NULL;
    if (i != 0) return E_INVALIDARG;
    *pp = ILClone(ILFindLastID(FV(t)->item));
    return *pp ? S_OK : E_OUTOFMEMORY;
}
static HRESULT STDMETHODCALLTYPE fv_ItemCount(IFolderView2 *t, UINT flags, int *pc) {
    (void)t;
    if (!pc) return E_POINTER;
    if ((flags & SVGIO_TYPE_MASK) != SVGIO_SELECTION) { *pc = 0; return E_NOTIMPL; }
    *pc = 1;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE fv_GetSelection(IFolderView2 *t, BOOL none, IShellItemArray **pp) {
    (void)none;
    if (!pp) return E_POINTER;
    PCIDLIST_ABSOLUTE one = FV(t)->item;
    return SHCreateShellItemArrayFromIDLists(1, &one, pp);
}
static HRESULT STDMETHODCALLTYPE fv_Items(IFolderView2 *t, UINT flags, REFIID riid, void **ppv) {
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if ((flags & SVGIO_TYPE_MASK) != SVGIO_SELECTION) return E_NOTIMPL;
    IShellItemArray *arr = NULL;
    HRESULT hr = fv_GetSelection(t, FALSE, &arr);
    if (FAILED(hr)) return hr;
    hr = IShellItemArray_QueryInterface(arr, riid, ppv);
    if (FAILED(hr)) hr = IShellItemArray_BindToHandler(arr, NULL, &BHID_DataObject, riid, ppv);
    IShellItemArray_Release(arr);
    return hr;
}
static HRESULT STDMETHODCALLTYPE fv_GetSelectionMarkedItem(IFolderView2 *t, int *pi) { (void)t; if (!pi) return E_POINTER; *pi = 0; return S_OK; }
static HRESULT STDMETHODCALLTYPE fv_GetFocusedItem(IFolderView2 *t, int *pi) { (void)t; if (!pi) return E_POINTER; *pi = 0; return S_OK; }
static HRESULT STDMETHODCALLTYPE fv_GetItemPosition(IFolderView2 *t, PCUITEMID_CHILD p, POINT *pt) { (void)t; (void)p; (void)pt; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE fv_GetSpacing(IFolderView2 *t, POINT *pt) { (void)t; (void)pt; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE fv_GetDefaultSpacing(IFolderView2 *t, POINT *pt) { (void)t; (void)pt; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE fv_GetAutoArrange(IFolderView2 *t) { (void)t; return S_FALSE; }
static HRESULT STDMETHODCALLTYPE fv_SelectItem(IFolderView2 *t, int i, DWORD f) { (void)t; (void)i; (void)f; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE fv_SelectAndPositionItems(IFolderView2 *t, UINT n, PCUITEMID_CHILD_ARRAY a, POINT *pt, DWORD f) { (void)t; (void)n; (void)a; (void)pt; (void)f; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE fv_SetGroupBy(IFolderView2 *t, REFPROPERTYKEY k, BOOL asc) { (void)t; (void)k; (void)asc; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE fv_GetGroupBy(IFolderView2 *t, PROPERTYKEY *k, BOOL *asc) {   // pas de regroupement
    (void)t;
    if (!k) return E_POINTER;
    memset(k, 0, sizeof(*k));
    if (asc) *asc = TRUE;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE fv_SetViewProperty(IFolderView2 *t, PCUITEMID_CHILD p, REFPROPERTYKEY k, REFPROPVARIANT v) { (void)t; (void)p; (void)k; (void)v; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE fv_GetViewProperty(IFolderView2 *t, PCUITEMID_CHILD p, REFPROPERTYKEY k, PROPVARIANT *v) { (void)t; (void)p; (void)k; (void)v; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE fv_SetTileViewProperties(IFolderView2 *t, PCUITEMID_CHILD p, LPCWSTR s) { (void)t; (void)p; (void)s; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE fv_SetExtendedTileViewProperties(IFolderView2 *t, PCUITEMID_CHILD p, LPCWSTR s) { (void)t; (void)p; (void)s; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE fv_SetText(IFolderView2 *t, FVTEXTTYPE ty, LPCWSTR s) { (void)t; (void)ty; (void)s; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE fv_SetCurrentFolderFlags(IFolderView2 *t, DWORD m, DWORD f) { (void)t; (void)m; (void)f; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE fv_GetCurrentFolderFlags(IFolderView2 *t, DWORD *f) { (void)t; if (!f) return E_POINTER; *f = 0; return S_OK; }
static HRESULT STDMETHODCALLTYPE fv_GetSortColumnCount(IFolderView2 *t, int *pc) { (void)t; if (!pc) return E_POINTER; *pc = 1; return S_OK; }
static HRESULT STDMETHODCALLTYPE fv_SetSortColumns(IFolderView2 *t, const SORTCOLUMN *c, int n) { (void)t; (void)c; (void)n; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE fv_GetSortColumns(IFolderView2 *t, SORTCOLUMN *c, int n) {
    if (!c) return E_POINTER;
    if (n < 1) return E_INVALIDARG;
    c[0].propkey = FV(t)->sort;
    c[0].direction = FV(t)->desc ? SORT_DESCENDING : SORT_ASCENDING;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE fv_GetItem(IFolderView2 *t, int i, REFIID riid, void **ppv) {
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (i != 0) return E_INVALIDARG;
    return SHCreateItemFromIDList(FV(t)->item, riid, ppv);
}
static HRESULT STDMETHODCALLTYPE fv_GetVisibleItem(IFolderView2 *t, int start, BOOL prev, int *pi) { (void)t; (void)start; (void)prev; if (!pi) return E_POINTER; *pi = -1; return S_FALSE; }
static HRESULT STDMETHODCALLTYPE fv_GetSelectedItem(IFolderView2 *t, int start, int *pi) {
    (void)t;
    if (!pi) return E_POINTER;
    if (start <= 0) { *pi = 0; return S_OK; }
    *pi = -1;
    return S_FALSE;
}
static HRESULT STDMETHODCALLTYPE fv_GetSelectionState(IFolderView2 *t, PCUITEMID_CHILD p, DWORD *f) {
    if (!f) return E_POINTER;
    *f = ILIsEqual(ILFindLastID(FV(t)->item), p) ? (SVSI_SELECT | SVSI_FOCUSED) : 0;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE fv_InvokeVerbOnSelection(IFolderView2 *t, LPCSTR v) { (void)t; (void)v; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE fv_SetViewModeAndIconSize(IFolderView2 *t, FOLDERVIEWMODE m, int s) { (void)t; (void)m; (void)s; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE fv_GetViewModeAndIconSize(IFolderView2 *t, FOLDERVIEWMODE *m, int *s) {
    (void)t;
    if (!m) return E_POINTER;
    *m = FVM_DETAILS;
    if (s) *s = 16;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE fv_SetGroupSubsetCount(IFolderView2 *t, UINT n) { (void)t; (void)n; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE fv_GetGroupSubsetCount(IFolderView2 *t, UINT *n) { (void)t; if (!n) return E_POINTER; *n = 0; return S_OK; }
static HRESULT STDMETHODCALLTYPE fv_SetRedraw(IFolderView2 *t, BOOL on) { (void)t; (void)on; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE fv_IsMoveInSameFolder(IFolderView2 *t) { (void)t; return S_FALSE; }
static HRESULT STDMETHODCALLTYPE fv_DoRename(IFolderView2 *t) { (void)t; return E_NOTIMPL; }

static IFolderView2Vtbl g_fv_vt = {
    fv_qi, fv_addref, fv_release,
    fv_GetCurrentViewMode, fv_SetCurrentViewMode, fv_GetFolder, fv_Item, fv_ItemCount, fv_Items,
    fv_GetSelectionMarkedItem, fv_GetFocusedItem, fv_GetItemPosition, fv_GetSpacing, fv_GetDefaultSpacing,
    fv_GetAutoArrange, fv_SelectItem, fv_SelectAndPositionItems,
    fv_SetGroupBy, fv_GetGroupBy, fv_SetViewProperty, fv_GetViewProperty, fv_SetTileViewProperties,
    fv_SetExtendedTileViewProperties, fv_SetText, fv_SetCurrentFolderFlags, fv_GetCurrentFolderFlags,
    fv_GetSortColumnCount, fv_SetSortColumns, fv_GetSortColumns, fv_GetItem, fv_GetVisibleItem,
    fv_GetSelectedItem, fv_GetSelection, fv_GetSelectionState, fv_InvokeVerbOnSelection,
    fv_SetViewModeAndIconSize, fv_GetViewModeAndIconSize, fv_SetGroupSubsetCount, fv_GetGroupSubsetCount,
    fv_SetRedraw, fv_IsMoveInSameFolder, fv_DoRename,
};

// ----------------------------------------------------------------------------------- IPersistIDList
#define PI_(t) VS_FROM(t, pid)
static HRESULT STDMETHODCALLTYPE pid_qi(IPersistIDList *t, REFIID r, void **p) { return vs_qi(PI_(t), r, p); }
static ULONG STDMETHODCALLTYPE pid_addref(IPersistIDList *t) { return vs_addref(PI_(t)); }
static ULONG STDMETHODCALLTYPE pid_release(IPersistIDList *t) { return vs_release(PI_(t)); }
static HRESULT STDMETHODCALLTYPE pid_GetClassID(IPersistIDList *t, CLSID *c) { (void)t; if (!c) return E_POINTER; *c = CLSID_ShellFSFolder; return S_OK; }
static HRESULT STDMETHODCALLTYPE pid_SetIDList(IPersistIDList *t, PCIDLIST_ABSOLUTE p) { (void)t; (void)p; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE pid_GetIDList(IPersistIDList *t, PIDLIST_ABSOLUTE *pp) {
    if (!pp) return E_POINTER;
    *pp = ILCloneFull(PI_(t)->folder);
    return *pp ? S_OK : E_OUTOFMEMORY;
}
static IPersistIDListVtbl g_pid_vt = { pid_qi, pid_addref, pid_release, pid_GetClassID, pid_SetIDList, pid_GetIDList };

// ----------------------------------------------------------------------------------- IColumnManager
// Colonnes visibles : le nom, et la colonne de tri si ce n'est pas lui.
#define CM_(t) VS_FROM(t, cm)
static int cm_cols(const ViewSite *v, PROPERTYKEY out[2]) {
    out[0] = sort_key(0);
    if (v->sort.pid == out[0].pid) return 1;
    out[1] = v->sort;
    return 2;
}
static HRESULT STDMETHODCALLTYPE cm_qi(IColumnManager *t, REFIID r, void **p) { return vs_qi(CM_(t), r, p); }
static ULONG STDMETHODCALLTYPE cm_addref(IColumnManager *t) { return vs_addref(CM_(t)); }
static ULONG STDMETHODCALLTYPE cm_release(IColumnManager *t) { return vs_release(CM_(t)); }
static HRESULT STDMETHODCALLTYPE cm_SetColumnInfo(IColumnManager *t, REFPROPERTYKEY k, const CM_COLUMNINFO *ci) { (void)t; (void)k; (void)ci; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE cm_GetColumnInfo(IColumnManager *t, REFPROPERTYKEY k, CM_COLUMNINFO *ci) { (void)t; (void)k; (void)ci; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE cm_GetColumnCount(IColumnManager *t, CM_ENUM_FLAGS f, UINT *n) {
    (void)f;
    if (!n) return E_POINTER;
    PROPERTYKEY k[2];
    *n = (UINT)cm_cols(CM_(t), k);
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE cm_GetColumns(IColumnManager *t, CM_ENUM_FLAGS f, PROPERTYKEY *out, UINT n) {
    (void)f;
    if (!out) return E_POINTER;
    PROPERTYKEY k[2];
    UINT c = (UINT)cm_cols(CM_(t), k);
    if (n < c) return E_INVALIDARG;
    for (UINT i = 0; i < c; i++) out[i] = k[i];
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE cm_SetColumns(IColumnManager *t, const PROPERTYKEY *k, UINT n) { (void)t; (void)k; (void)n; return E_NOTIMPL; }
static IColumnManagerVtbl g_cm_vt = { cm_qi, cm_addref, cm_release, cm_SetColumnInfo, cm_GetColumnInfo,
                                      cm_GetColumnCount, cm_GetColumns, cm_SetColumns };

// --------------------------------------------------------------------------------------- creation
void viewsite_release(void *site) { if (site) sp_release((IServiceProvider *)site); }

void *viewsite_create(const wchar_t *path, int sort, int desc) {
    if (!path || !path[0]) return NULL;
    ViewSite *v = (ViewSite *)calloc(1, sizeof(ViewSite));
    if (!v) return NULL;
    v->sp.lpVtbl  = &g_sp_vt;
    v->fv.lpVtbl  = &g_fv_vt;
    v->pid.lpVtbl = &g_pid_vt;
    v->cm.lpVtbl  = &g_cm_vt;
    v->ref  = 1;
    v->sort = sort_key(sort);
    v->desc = desc ? 1 : 0;
    if (FAILED(SHParseDisplayName(path, NULL, &v->item, 0, NULL)) || !v->item) { free(v); return NULL; }
    v->folder = ILCloneFull(v->item);
    if (!v->folder || !ILRemoveLastID(v->folder)) {   // liste vide : pas de dossier parent
        if (v->folder) ILFree(v->folder);
        ILFree(v->item);
        free(v);
        return NULL;
    }
    return &v->sp;
}
