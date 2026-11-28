// fs/mtp.c -- appareils portables (WPD / MTP), en LECTURE SEULE. Cf. mtp.h pour le principe.
// COM en C pur (COBJMACROS), meme style que thumbs.c / shellmenu.c.
//
// Fils : l'inventaire des appareils a le sien ; le listage tourne sur le pool (scan.c), les
// miniatures sur le fil des miniatures, la copie sur un fil a elle. Tous en MTA. L'appareil est
// cree en "FTM" (free-threaded) : ses interfaces se partagent entre ces fils sans marshaling.
// Une interface d'appareil n'est JAMAIS liberee pendant la session -- un fil peut l'utiliser
// encore quand l'appareil disparait ; on la delaisse et on en rouvre une neuve au retour. Quelques
// octets perdus a chaque debranchement plutot qu'un usage apres liberation.

#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <PortableDeviceApi.h>
#include <PortableDevice.h>
#include <wincodec.h>
#include <shlwapi.h>     // SHCreateMemStream
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mtp.h"
#include "fileops.h"     // fileops_copy_name, fileops_exists
#include "app.h"         // LOG, app_toast
#include "i18n.h"

#pragma comment(lib, "PortableDeviceGuids.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "shlwapi.lib")

#define MTP_DEV_MAX 8
#define MTP_PFX_LEN 6   // strlen(MTP_PREFIX)

typedef struct {
    wchar_t id[512];
    char    name[128];
    int     present;
    int     open_failed;                 // ouverture refusee : pas de nouvel essai avant l'inventaire
    IPortableDeviceContent    *content;  // NULL tant que l'appareil n'est pas ouvert
    IPortableDeviceProperties *props;
    IPortableDeviceResources  *res;
} MtpDev;

static MtpDev        s_dev[MTP_DEV_MAX];
static int           s_ndev;
static SRWLOCK       s_lock = SRWLOCK_INIT;
static volatile LONG s_changed;
static HWND          s_hwnd;
static HANDLE        s_inv_evt;

// ============================== Adresses ==============================

int mtp_is_path(const char *path) { return path && strncmp(path, MTP_PREFIX, MTP_PFX_LEN) == 0; }

int mtp_any(const char *const *paths, int n) {
    for (int i = 0; i < n; i++) if (mtp_is_path(paths[i])) return 1;
    return 0;
}

int mtp_label(const char *path, char *out, int cap) {
    if (!mtp_is_path(path) || strchr(path + MTP_PFX_LEN, '\\')) return 0;
    snprintf(out, (size_t)cap, "%s", path + MTP_PFX_LEN);
    return 1;
}

static const char *leaf(const char *p) {
    const char *b = strrchr(p, '\\');
    return b ? b + 1 : p;
}

static int com_enter(void) {
    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    return hr == S_OK || hr == S_FALSE;   // a defaire ; un fil STA (RPC_E_CHANGED_MODE) sert tel quel
}
static void com_leave(int entered) { if (entered) CoUninitialize(); }

// ============================== Inventaire ==============================

int mtp_device_count(void) {
    int n = 0;
    AcquireSRWLockShared(&s_lock);
    for (int i = 0; i < s_ndev; i++) n += s_dev[i].present;
    ReleaseSRWLockShared(&s_lock);
    return n;
}

const char *mtp_device_name(int i) {
    const char *r = "";
    AcquireSRWLockShared(&s_lock);
    for (int k = 0; k < s_ndev; k++)
        if (s_dev[k].present && i-- == 0) { r = s_dev[k].name; break; }   // les noms ne bougent plus
    ReleaseSRWLockShared(&s_lock);
    return r;
}

static void wide_to_name(const wchar_t *w, char *out, int cap) {
    if (!w || !WideCharToMultiByte(CP_UTF8, 0, w, -1, out, cap, NULL, NULL)) { out[0] = 0; return; }
    for (char *p = out; *p; p++) if (*p == '\\' || *p == '/') *p = '_';   // un nom n'a pas de separateur
}

typedef struct { wchar_t id[512]; char name[128]; } InvDev;

static void inv_once(IPortableDeviceManager *mgr) {
    IPortableDeviceManager_RefreshDeviceList(mgr);
    DWORD n = 0;
    if (FAILED(IPortableDeviceManager_GetDevices(mgr, NULL, &n))) n = 0;
    if (n > MTP_DEV_MAX) n = MTP_DEV_MAX;
    LPWSTR ids[MTP_DEV_MAX] = { 0 };
    if (n && FAILED(IPortableDeviceManager_GetDevices(mgr, ids, &n))) n = 0;
    // Noms demandes HORS du verrou : le gestionnaire peut prendre son temps.
    InvDev found[MTP_DEV_MAX];
    int nf = 0;
    for (DWORD i = 0; i < n; i++) {
        if (!ids[i]) continue;
        InvDev *f = &found[nf];
        wcsncpy_s(f->id, 512, ids[i], _TRUNCATE);
        wchar_t nm[256] = L""; DWORD len = 256;
        if (FAILED(IPortableDeviceManager_GetDeviceFriendlyName(mgr, ids[i], nm, &len)) || !nm[0]) {
            len = 256;
            if (FAILED(IPortableDeviceManager_GetDeviceDescription(mgr, ids[i], nm, &len))) nm[0] = 0;
        }
        wide_to_name(nm, f->name, (int)sizeof(f->name));
        if (!f->name[0]) snprintf(f->name, sizeof(f->name), "MTP");
        nf++;
        CoTaskMemFree(ids[i]);
    }
    int changed = 0;
    int seen[MTP_DEV_MAX] = { 0 };
    AcquireSRWLockExclusive(&s_lock);
    for (int i = 0; i < nf; i++) {
        int k = -1;
        for (int j = 0; j < s_ndev; j++) if (wcscmp(s_dev[j].id, found[i].id) == 0) { k = j; break; }
        if (k < 0 && s_ndev < MTP_DEV_MAX) {
            k = s_ndev++;
            memset(&s_dev[k], 0, sizeof(s_dev[k]));
            wcsncpy_s(s_dev[k].id, 512, found[i].id, _TRUNCATE);
            // Deux appareils du meme nom resteraient indiscernables -- et l'adresse est le nom.
            snprintf(s_dev[k].name, sizeof(s_dev[k].name), "%s", found[i].name);
            for (int dup = 2; dup < 10; dup++) {
                int clash = 0;
                for (int j = 0; j < s_ndev; j++)
                    if (j != k && _stricmp(s_dev[j].name, s_dev[k].name) == 0) clash = 1;
                if (!clash) break;
                snprintf(s_dev[k].name, sizeof(s_dev[k].name), "%s (%d)", found[i].name, dup);
            }
        }
        if (k < 0) continue;
        seen[k] = 1;
        if (!s_dev[k].present) {
            // De retour : l'ancienne session ne vaut plus rien. On la DELAISSE (cf. en tete).
            s_dev[k].present = 1; s_dev[k].open_failed = 0;
            s_dev[k].content = NULL; s_dev[k].props = NULL; s_dev[k].res = NULL;
            changed = 1;
        }
    }
    for (int k = 0; k < s_ndev; k++)
        if (s_dev[k].present && !seen[k]) { s_dev[k].present = 0; changed = 1; }
    ReleaseSRWLockExclusive(&s_lock);
    if (changed) {
        LOG("mtp: %d appareil(s)", mtp_device_count());
        InterlockedExchange(&s_changed, 1);
        if (s_hwnd) PostMessageW(s_hwnd, WM_APP, 0, 0);
    }
}

static DWORD WINAPI inv_thread(LPVOID arg) {
    (void)arg;
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    // Les copies temporaires de la session precedente (apercus, fichiers ouverts) : a nous seuls,
    // et plus personne ne les lit. Videes ici, au fond, pour ne pas allonger le demarrage.
    {   wchar_t wt[MAX_PATH]; char tmp[1024], dir[1100];
        DWORD tl = GetTempPathW(MAX_PATH, wt);
        if (tl && tl < MAX_PATH && WideCharToMultiByte(CP_UTF8, 0, wt, -1, tmp, sizeof(tmp), NULL, NULL)) {
            size_t L = strlen(tmp);
            if (L && tmp[L - 1] == '\\') tmp[L - 1] = 0;
            snprintf(dir, sizeof(dir), "%s\\FileComet-MTP", tmp);
            fileops_tree_drop(dir);
        } }
    IPortableDeviceManager *mgr = NULL;
    if (FAILED(CoCreateInstance(&CLSID_PortableDeviceManager, NULL, CLSCTX_INPROC_SERVER,
                                &IID_IPortableDeviceManager, (void **)&mgr))) mgr = NULL;
    for (;;) {
        if (mgr) inv_once(mgr);
        WaitForSingleObject(s_inv_evt, INFINITE);
        Sleep(500);   // les avis de branchement arrivent en rafale : on laisse l'appareil s'installer
    }
}

void mtp_start(HWND hwnd) {
    s_hwnd = hwnd;
    s_inv_evt = CreateEventW(NULL, FALSE, FALSE, NULL);
    HANDLE t = s_inv_evt ? CreateThread(NULL, 0, inv_thread, NULL, 0, NULL) : NULL;
    if (t) CloseHandle(t);
}

void mtp_devices_rescan(void) { if (s_inv_evt) SetEvent(s_inv_evt); }

// ============================== Ouverture ==============================

typedef struct {
    IPortableDeviceContent    *c;
    IPortableDeviceProperties *p;
    IPortableDeviceResources  *r;
    char name[128];
} DevRef;

// Ouvre l'appareil en LECTURE SEULE. Un refus n'est pas rattrape en lecture-ecriture.
static void dev_open_locked(MtpDev *d) {
    IPortableDeviceValues *ci = NULL;
    IPortableDevice *dev = NULL;
    if (FAILED(CoCreateInstance(&CLSID_PortableDeviceValues, NULL, CLSCTX_INPROC_SERVER,
                                &IID_IPortableDeviceValues, (void **)&ci))) { d->open_failed = 1; return; }
    IPortableDeviceValues_SetStringValue(ci, &WPD_CLIENT_NAME, L"File Comet");
    IPortableDeviceValues_SetUnsignedIntegerValue(ci, &WPD_CLIENT_MAJOR_VERSION, 1);
    IPortableDeviceValues_SetUnsignedIntegerValue(ci, &WPD_CLIENT_MINOR_VERSION, 0);
    IPortableDeviceValues_SetUnsignedIntegerValue(ci, &WPD_CLIENT_REVISION, 0);
    IPortableDeviceValues_SetUnsignedIntegerValue(ci, &WPD_CLIENT_SECURITY_QUALITY_OF_SERVICE, SECURITY_IMPERSONATION);
    IPortableDeviceValues_SetUnsignedIntegerValue(ci, &WPD_CLIENT_DESIRED_ACCESS, GENERIC_READ);
    HRESULT hr = CoCreateInstance(&CLSID_PortableDeviceFTM, NULL, CLSCTX_INPROC_SERVER,
                                  &IID_IPortableDevice, (void **)&dev);
    if (SUCCEEDED(hr)) hr = IPortableDevice_Open(dev, d->id, ci);
    IPortableDeviceContent *c = NULL;
    if (SUCCEEDED(hr)) hr = IPortableDevice_Content(dev, &c);
    IPortableDeviceProperties *p = NULL;
    IPortableDeviceResources *r = NULL;
    if (SUCCEEDED(hr)) hr = IPortableDeviceContent_Properties(c, &p);
    if (SUCCEEDED(hr)) hr = IPortableDeviceContent_Transfer(c, &r);
    IPortableDeviceValues_Release(ci);
    if (FAILED(hr)) {
        LOG("mtp: ouverture refusee (0x%08lx) -- \"%s\" (deverrouille, en Transfert de fichiers ?)",
            (unsigned long)hr, d->name);
        d->open_failed = 1;
        return;   // `dev` & co. sont delaisses, comme le reste (cf. en tete)
    }
    d->content = c; d->props = p; d->res = r;
    LOG("mtp: \"%s\" ouvert en lecture seule", d->name);
}

// L'appareil d'une adresse, ouvert au besoin. *rel = la suite apres le nom ("" a la racine).
static int dev_ref(const char *path, DevRef *out, const char **rel) {
    if (!mtp_is_path(path)) return 0;
    const char *nm = path + MTP_PFX_LEN;
    const char *bs = strchr(nm, '\\');
    size_t nl = bs ? (size_t)(bs - nm) : strlen(nm);
    int ok = 0;
    AcquireSRWLockExclusive(&s_lock);
    for (int k = 0; k < s_ndev; k++) {
        MtpDev *d = &s_dev[k];
        if (!d->present || strlen(d->name) != nl || _strnicmp(d->name, nm, nl) != 0) continue;
        if (!d->content && !d->open_failed) dev_open_locked(d);
        if (d->content) {
            out->c = d->content; out->p = d->props; out->r = d->res;
            snprintf(out->name, sizeof(out->name), "%s", d->name);
            ok = 1;
        }
        break;
    }
    ReleaseSRWLockExclusive(&s_lock);
    if (rel) *rel = bs ? bs + 1 : "";
    return ok;
}

// ============================== Adresse -> identifiant ==============================
// Un appareil ne connait pas les chemins : on les traduit en identifiants d'objets, appris en
// listant les dossiers. Le cache garde chaque correspondance vue.

#define MTP_IDC_SIZE 8192
typedef struct { unsigned long long key; wchar_t *id; } IdEnt;
static IdEnt   s_idc[MTP_IDC_SIZE];
static SRWLOCK s_idc_lock = SRWLOCK_INIT;

static unsigned long long path_key(const char *s) {
    unsigned long long h = 1469598103934665603ULL;
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c + 32);
        h ^= c; h *= 1099511628211ULL;
    }
    return h ? h : 1;
}

static void idc_put(const char *path, const wchar_t *id) {
    unsigned long long k = path_key(path);
    wchar_t *dup = _wcsdup(id);
    if (!dup) return;
    AcquireSRWLockExclusive(&s_idc_lock);
    unsigned slot = (unsigned)(k & (MTP_IDC_SIZE - 1)), pick = slot;
    for (int probe = 0; probe < 8; probe++) {
        unsigned s = (slot + (unsigned)probe) & (MTP_IDC_SIZE - 1);
        if (s_idc[s].key == k || s_idc[s].key == 0) { pick = s; break; }
    }
    free(s_idc[pick].id);   // plein : la case d'origine est reprise
    s_idc[pick].key = k; s_idc[pick].id = dup;
    ReleaseSRWLockExclusive(&s_idc_lock);
}

static int idc_get(const char *path, wchar_t *out, int cap) {
    unsigned long long k = path_key(path);
    int ok = 0;
    AcquireSRWLockShared(&s_idc_lock);
    unsigned slot = (unsigned)(k & (MTP_IDC_SIZE - 1));
    for (int probe = 0; probe < 8; probe++) {
        unsigned s = (slot + (unsigned)probe) & (MTP_IDC_SIZE - 1);
        if (s_idc[s].key == k && s_idc[s].id) { wcsncpy_s(out, (size_t)cap, s_idc[s].id, _TRUNCATE); ok = 1; break; }
        if (s_idc[s].key == 0) break;
    }
    ReleaseSRWLockShared(&s_idc_lock);
    return ok;
}

// ============================== Lister ==============================

typedef struct {
    char     name[520];
    int      is_dir, hidden;
    int      skip;               // objet technique (pas un stockage) : on ne le montre pas
    ULONGLONG size, mtime;
} ObjInfo;

static IPortableDeviceKeyCollection *obj_keys(void) {
    IPortableDeviceKeyCollection *k = NULL;
    if (FAILED(CoCreateInstance(&CLSID_PortableDeviceKeyCollection, NULL, CLSCTX_INPROC_SERVER,
                                &IID_IPortableDeviceKeyCollection, (void **)&k))) return NULL;
    IPortableDeviceKeyCollection_Add(k, &WPD_OBJECT_ORIGINAL_FILE_NAME);
    IPortableDeviceKeyCollection_Add(k, &WPD_OBJECT_NAME);
    IPortableDeviceKeyCollection_Add(k, &WPD_OBJECT_CONTENT_TYPE);
    IPortableDeviceKeyCollection_Add(k, &WPD_OBJECT_SIZE);
    IPortableDeviceKeyCollection_Add(k, &WPD_OBJECT_DATE_MODIFIED);
    IPortableDeviceKeyCollection_Add(k, &WPD_OBJECT_ISHIDDEN);
    IPortableDeviceKeyCollection_Add(k, &WPD_FUNCTIONAL_OBJECT_CATEGORY);
    return k;
}

// Lit les proprietes d'un objet, deja recues (un par un ou par lot).
static int obj_parse(IPortableDeviceValues *v, ObjInfo *o) {
    memset(o, 0, sizeof(*o));
    LPWSTR s = NULL;
    if (SUCCEEDED(IPortableDeviceValues_GetStringValue(v, &WPD_OBJECT_ORIGINAL_FILE_NAME, &s)) && s && s[0]) {
        wide_to_name(s, o->name, (int)sizeof(o->name));
    }
    if (s) { CoTaskMemFree(s); s = NULL; }
    if (!o->name[0] && SUCCEEDED(IPortableDeviceValues_GetStringValue(v, &WPD_OBJECT_NAME, &s)) && s)
        wide_to_name(s, o->name, (int)sizeof(o->name));
    if (s) CoTaskMemFree(s);
    GUID ct;
    if (SUCCEEDED(IPortableDeviceValues_GetGuidValue(v, &WPD_OBJECT_CONTENT_TYPE, &ct))) {
        o->is_dir = IsEqualGUID(&ct, &WPD_CONTENT_TYPE_FOLDER) || IsEqualGUID(&ct, &WPD_CONTENT_TYPE_FUNCTIONAL_OBJECT);
        // A la racine, l'appareil expose aussi des objets FONCTIONNELS qui ne sont pas des
        // stockages (formats de lecture, notifications...) : l'Explorateur les tait, nous aussi.
        GUID cat;
        if (IsEqualGUID(&ct, &WPD_CONTENT_TYPE_FUNCTIONAL_OBJECT) &&
            SUCCEEDED(IPortableDeviceValues_GetGuidValue(v, &WPD_FUNCTIONAL_OBJECT_CATEGORY, &cat)) &&
            !IsEqualGUID(&cat, &WPD_FUNCTIONAL_CATEGORY_STORAGE)) o->skip = 1;
    }
    ULONGLONG sz = 0;
    if (!o->is_dir && SUCCEEDED(IPortableDeviceValues_GetUnsignedLargeIntegerValue(v, &WPD_OBJECT_SIZE, &sz))) o->size = sz;
    BOOL hid = FALSE;
    if (SUCCEEDED(IPortableDeviceValues_GetBoolValue(v, &WPD_OBJECT_ISHIDDEN, &hid))) o->hidden = hid ? 1 : 0;
    if (o->name[0] == '.') o->hidden = 1;
    PROPVARIANT pv;
    PropVariantInit(&pv);
    if (SUCCEEDED(IPortableDeviceValues_GetValue(v, &WPD_OBJECT_DATE_MODIFIED, &pv)) && pv.vt == VT_DATE) {
        // Date de l'appareil = heure LOCALE (pas de fuseau dans MTP) : on la ramene a l'UTC, comme
        // les dates du disque.
        SYSTEMTIME lt, ut; FILETIME ft;
        if (VariantTimeToSystemTime(pv.date, &lt) && TzSpecificLocalTimeToSystemTime(NULL, &lt, &ut) &&
            SystemTimeToFileTime(&ut, &ft))
            o->mtime = ((ULONGLONG)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    }
    PropVariantClear(&pv);
    return o->name[0] != 0;
}

static int obj_info(const DevRef *d, IPortableDeviceKeyCollection *keys, const wchar_t *id, ObjInfo *o) {
    IPortableDeviceValues *v = NULL;
    if (FAILED(IPortableDeviceProperties_GetValues(d->p, id, keys, &v)) || !v) { memset(o, 0, sizeof(*o)); return 0; }
    int ok = obj_parse(v, o);
    IPortableDeviceValues_Release(v);
    return ok;
}

// ============================== Lecture groupee ==============================
// Interroger l'appareil objet par objet coute un aller-retour sur le cable par fichier, et le
// cout croit avec le dossier (un dossier de photos en compte des milliers). L'API groupee
// demande les memes proprietes pour toute une liste d'objets en une seule requete ; l'appareil
// repond par paquets, sur un rappel appele depuis un autre fil. Mesure sur un telephone Android,
// 34 fichiers : 8,6 ms un par un, 2,9 ms par lot.
// Les reponses sont rangees a la place de chaque objet dans l'ordre de l'enumeration ; ce qui
// manque (appareil qui ne gere pas le lot, lot interrompu) est relu un par un.
#define BULK_MIN 8   // en dessous, le lot ne fait rien gagner

typedef struct {
    const IPortableDevicePropertiesBulkCallbackVtbl *lpVtbl;
    volatile LONG     ref;
    CRITICAL_SECTION  lock;
    HANDLE            done;
    HRESULT           end_hr;
    volatile ULONGLONG last_ms;    // dernier signe de vie de l'appareil
    int               dropped;     // l'appelant ne l'attend plus : les paquets tardifs sont ignores
    LPWSTR           *ids;         // l'enumeration (ordre d'origine)
    ObjInfo          *out;         // une case par objet
    unsigned char    *got;         // 1 = la case est remplie
    int               n;
    int              *slot;        // table identifiant -> rang (adressage ouvert)
    int               cap;
    volatile LONG    *cancel;
} BulkCb;

static unsigned wid_hash(const wchar_t *s) {
    unsigned h = 2166136261u;
    for (; *s; s++) { h ^= (unsigned)*s; h *= 16777619u; }
    return h;
}

static int bulk_find(const BulkCb *b, const wchar_t *id) {
    unsigned i = wid_hash(id) & (unsigned)(b->cap - 1);
    for (;;) {
        int r = b->slot[i];
        if (r < 0) return -1;
        if (wcscmp(b->ids[r], id) == 0) return r;
        i = (i + 1) & (unsigned)(b->cap - 1);
    }
}

static HRESULT STDMETHODCALLTYPE bcb_qi(IPortableDevicePropertiesBulkCallback *This, REFIID riid, void **pv) {
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_IPortableDevicePropertiesBulkCallback)) {
        *pv = This;
        InterlockedIncrement(&((BulkCb *)This)->ref);
        return S_OK;
    }
    *pv = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE bcb_addref(IPortableDevicePropertiesBulkCallback *This) {
    return (ULONG)InterlockedIncrement(&((BulkCb *)This)->ref);
}
static ULONG STDMETHODCALLTYPE bcb_release(IPortableDevicePropertiesBulkCallback *This) {
    BulkCb *b = (BulkCb *)This;
    LONG r = InterlockedDecrement(&b->ref);
    if (r == 0) {
        DeleteCriticalSection(&b->lock);
        CloseHandle(b->done);
        free(b->slot); free(b->got); free(b->out);
        free(b);
    }
    return (ULONG)r;
}
static HRESULT STDMETHODCALLTYPE bcb_start(IPortableDevicePropertiesBulkCallback *This, REFGUID ctx) {
    (void)This; (void)ctx;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE bcb_progress(IPortableDevicePropertiesBulkCallback *This, REFGUID ctx,
                                              IPortableDeviceValuesCollection *vals) {
    (void)ctx;
    BulkCb *b = (BulkCb *)This;
    b->last_ms = GetTickCount64();
    DWORD n = 0;
    if (!vals || FAILED(IPortableDeviceValuesCollection_GetCount(vals, &n))) return S_OK;
    EnterCriticalSection(&b->lock);
    for (DWORD i = 0; i < n && !b->dropped; i++) {
        IPortableDeviceValues *v = NULL;
        if (FAILED(IPortableDeviceValuesCollection_GetAt(vals, i, &v)) || !v) continue;
        LPWSTR id = NULL;
        if (SUCCEEDED(IPortableDeviceValues_GetStringValue(v, &WPD_OBJECT_ID, &id)) && id) {
            int r = bulk_find(b, id);
            if (r >= 0 && !b->got[r] && obj_parse(v, &b->out[r])) b->got[r] = 1;
            CoTaskMemFree(id);
        }
        IPortableDeviceValues_Release(v);
    }
    LeaveCriticalSection(&b->lock);
    // Annuler ici fait remonter l'arret a l'appareil, qui conclut par OnEnd.
    return (b->cancel && *b->cancel) ? E_ABORT : S_OK;
}
static HRESULT STDMETHODCALLTYPE bcb_end(IPortableDevicePropertiesBulkCallback *This, REFGUID ctx, HRESULT hr) {
    (void)ctx;
    BulkCb *b = (BulkCb *)This;
    b->end_hr = hr;
    SetEvent(b->done);
    return S_OK;
}
static const IPortableDevicePropertiesBulkCallbackVtbl s_bcb_vtbl = {
    bcb_qi, bcb_addref, bcb_release, bcb_start, bcb_progress, bcb_end
};

// Proprietes de `ids` par lot. `out` / `got` : une case par objet, remplie si l'appareil l'a
// fournie. Rend le nombre de cases remplies (0 = l'appareil ne gere pas le lot).
static int bulk_info(const DevRef *d, IPortableDeviceKeyCollection *keys, LPWSTR *ids, int n,
                     ObjInfo *out, unsigned char *got, volatile LONG *cancel) {
    IPortableDevicePropertiesBulk *bulk = NULL;
    if (FAILED(IPortableDeviceProperties_QueryInterface(d->p, &IID_IPortableDevicePropertiesBulk, (void **)&bulk)) || !bulk)
        return 0;
    IPortableDevicePropVariantCollection *list = NULL;
    if (FAILED(CoCreateInstance(&CLSID_PortableDevicePropVariantCollection, NULL, CLSCTX_INPROC_SERVER,
                                &IID_IPortableDevicePropVariantCollection, (void **)&list)) || !list) {
        IPortableDevicePropertiesBulk_Release(bulk);
        return 0;
    }
    for (int i = 0; i < n; i++) {
        PROPVARIANT pv;
        PropVariantInit(&pv);
        pv.vt = VT_LPWSTR;
        pv.pwszVal = ids[i];   // emprunte : la collection en fait sa propre copie
        IPortableDevicePropVariantCollection_Add(list, &pv);
    }

    // Le rappel vit par compteur de references : l'appareil peut le tenir apres notre depart.
    // Ses tableaux de resultats sont donc a lui, recopies ici a la fin.
    BulkCb *b = (BulkCb *)calloc(1, sizeof(BulkCb));
    int cap = 16;
    while (cap < n * 2) cap <<= 1;
    if (b) {
        b->lpVtbl = &s_bcb_vtbl;
        b->ref = 1;
        InitializeCriticalSection(&b->lock);
        b->done = CreateEventW(NULL, TRUE, FALSE, NULL);
        b->ids = ids; b->n = n; b->cap = cap; b->cancel = cancel;
        b->last_ms = GetTickCount64();
        b->out = (ObjInfo *)calloc((size_t)n, sizeof(ObjInfo));
        b->got = (unsigned char *)calloc((size_t)n, 1);
        b->slot = (int *)malloc(sizeof(int) * (size_t)cap);
    }
    int filled = 0;
    if (b && b->done && b->out && b->got && b->slot) {
        for (int i = 0; i < cap; i++) b->slot[i] = -1;
        for (int r = 0; r < n; r++) {
            unsigned i = wid_hash(ids[r]) & (unsigned)(cap - 1);
            while (b->slot[i] >= 0) i = (i + 1) & (unsigned)(cap - 1);
            b->slot[i] = r;
        }
        GUID ctx;
        HRESULT hr = IPortableDevicePropertiesBulk_QueueGetValuesByObjectList(bulk, list, keys,
                         (IPortableDevicePropertiesBulkCallback *)b, &ctx);
        if (SUCCEEDED(hr)) hr = IPortableDevicePropertiesBulk_Start(bulk, &ctx);
        if (SUCCEEDED(hr)) {
            // L'appareil conclut toujours par OnEnd, meme debranche ou annule. Garde-fou quand
            // meme : un pilote muet depuis 30 s, ou une annulation, demande l'arret ; sans OnEnd
            // 5 s plus tard, on n'attend plus (le rappel ignore alors les paquets tardifs).
            ULONGLONG t_stop = 0;
            while (WaitForSingleObject(b->done, 200) == WAIT_TIMEOUT) {
                ULONGLONG now = GetTickCount64();
                if ((cancel && *cancel) || now - b->last_ms > 30000) {
                    if (!t_stop) { IPortableDevicePropertiesBulk_Cancel(bulk, &ctx); t_stop = now; }
                    else if (now - t_stop > 5000) { LOG("mtp: lecture groupee sans reponse, abandonnee"); break; }
                }
            }
            EnterCriticalSection(&b->lock);
            b->dropped = 1;
            for (int r = 0; r < n; r++) if (b->got[r]) { out[r] = b->out[r]; got[r] = 1; filled++; }
            LeaveCriticalSection(&b->lock);
            if (FAILED(b->end_hr))
                LOG("mtp: lecture groupee interrompue (0x%08lx), %d/%d recus", (unsigned long)b->end_hr, filled, n);
        } else {
            LOG("mtp: lecture groupee refusee par l'appareil (0x%08lx) : un par un", (unsigned long)hr);
        }
    }
    if (b) {
        if (!b->done || !b->out || !b->got || !b->slot) b->dropped = 1;
        bcb_release((IPortableDevicePropertiesBulkCallback *)b);
    }
    IPortableDevicePropVariantCollection_Release(list);
    IPortableDevicePropertiesBulk_Release(bulk);
    return filled;
}

typedef void (*ChildFn)(void *ud, const wchar_t *id, const char *path, const ObjInfo *o);

// Enfants de `parent` (identifiant), dont l'adresse est `parent_path`. Chacun entre dans le cache.
// Les identifiants d'abord (rapide : l'appareil les donne par paquets), puis leurs proprietes, par
// lot si l'appareil le permet. `*bulk_used` (si non NULL) : 1 si le lot a servi.
static int enum_children(const DevRef *d, const wchar_t *parent, const char *parent_path,
                         ChildFn fn, void *ud, volatile LONG *cancel, int *bulk_used) {
    if (bulk_used) *bulk_used = 0;
    IEnumPortableDeviceObjectIDs *e = NULL;
    if (FAILED(IPortableDeviceContent_EnumObjects(d->c, 0, parent, NULL, &e)) || !e) return 0;
    IPortableDeviceKeyCollection *keys = obj_keys();
    if (!keys) { IEnumPortableDeviceObjectIDs_Release(e); return 0; }
    LPWSTR *ids = NULL;
    int n = 0, cap = 0;
    for (;;) {
        LPWSTR chunk[256] = { 0 };
        ULONG got = 0;
        HRESULT hr = IEnumPortableDeviceObjectIDs_Next(e, 256, chunk, &got);
        if (n + (int)got > cap) {
            int nc = cap ? cap * 2 : 512;
            while (nc < n + (int)got) nc *= 2;
            LPWSTR *nx = (LPWSTR *)realloc(ids, sizeof(LPWSTR) * (size_t)nc);
            if (!nx) { for (ULONG i = 0; i < got; i++) CoTaskMemFree(chunk[i]); break; }
            ids = nx; cap = nc;
        }
        for (ULONG i = 0; i < got; i++) ids[n++] = chunk[i];
        if (hr != S_OK || got == 0 || (cancel && *cancel)) break;
    }
    IEnumPortableDeviceObjectIDs_Release(e);

    ObjInfo       *info = n ? (ObjInfo *)calloc((size_t)n, sizeof(ObjInfo)) : NULL;
    unsigned char *have = n ? (unsigned char *)calloc((size_t)n, 1) : NULL;
    if (n >= BULK_MIN && info && have && !(cancel && *cancel)) {
        int filled = bulk_info(d, keys, ids, n, info, have, cancel);
        if (bulk_used) *bulk_used = filled > 0;
    }
    for (int i = 0; i < n; i++) {
        ObjInfo one, *o = (info && have && have[i]) ? &info[i] : &one;
        int ok = (o == &one) ? (!(cancel && *cancel) && obj_info(d, keys, ids[i], &one)) : 1;
        if (ok && !o->skip && !(cancel && *cancel)) {
            char cp[1100];
            snprintf(cp, sizeof(cp), "%s\\%s", parent_path, o->name);
            idc_put(cp, ids[i]);
            if (fn) fn(ud, ids[i], cp, o);
        }
        CoTaskMemFree(ids[i]);
    }
    free(info); free(have); free(ids);
    IPortableDeviceKeyCollection_Release(keys);
    return 1;
}

static int resolve(const DevRef *d, const char *path, wchar_t *out, int cap) {
    if (idc_get(path, out, cap)) return 1;
    const char *rel = strchr(path + MTP_PFX_LEN, '\\');
    if (!rel) { wcsncpy_s(out, (size_t)cap, WPD_DEVICE_OBJECT_ID, _TRUNCATE); return 1; }   // la racine
    // Le parent d'abord ; le lister fait entrer tous ses enfants dans le cache.
    char parent[1024];
    snprintf(parent, sizeof(parent), "%s", path);
    char *bs = strrchr(parent, '\\');
    if (!bs) return 0;
    *bs = 0;
    wchar_t pid[512];
    if (!resolve(d, parent, pid, 512)) return 0;
    enum_children(d, pid, parent, NULL, NULL, NULL, NULL);
    return idc_get(path, out, cap);
}

typedef struct { Arena *ea, *sa; FileEntry *base; int count; } ScanCtx;

static void scan_add(void *ud, const wchar_t *id, const char *path, const ObjInfo *o) {
    (void)id; (void)path;
    ScanCtx *s = (ScanCtx *)ud;
    size_t nl = strlen(o->name);
    char *ns = (char *)arena_push(s->sa, nl + 1, 1);
    memcpy(ns, o->name, nl + 1);
    FileEntry *fe = arena_push_struct(s->ea, FileEntry);
    if (s->count == 0) s->base = fe;
    memset(fe, 0, sizeof(*fe));
    fe->name       = ns;
    fe->is_dir     = o->is_dir;
    fe->is_hidden  = o->hidden;
    fe->size       = o->size;
    fe->mtime      = o->mtime;
    fe->ctime      = o->mtime;
    fe->size_ready = 1;   // un dossier de l'appareil ne se parcourt pas pour sa taille
    s->count++;
}

FileList mtp_scan(Arena *entries, Arena *strs, const char *path) {
    FileList fl = { 0 };
    int co = com_enter();
    DevRef d;
    wchar_t id[512];
    if (dev_ref(path, &d, NULL) && resolve(&d, path, id, 512)) {
        ScanCtx s = { entries, strs, NULL, 0 };
        // Compteur haute resolution : GetTickCount64 avance par pas de 15,6 ms, plus que la
        // lecture d'un petit dossier.
        LARGE_INTEGER f, t0, t1;
        QueryPerformanceFrequency(&f);
        QueryPerformanceCounter(&t0);
        int bulk = 0;
        enum_children(&d, id, path, scan_add, &s, NULL, &bulk);
        QueryPerformanceCounter(&t1);
        fl.entries = s.base;
        fl.count   = s.count;
        LOG("mtp: %d element(s) en %.1f ms (%s) -- \"%s\"", s.count,
            (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)f.QuadPart,
            bulk ? "par lot" : "un par un", path);
    }
    com_leave(co);
    return fl;
}

// ============================== Lire un contenu ==============================

// Lit une ressource entiere (la vignette, ou le fichier) en memoire. Refuse au-dela de `maxb`.
static int read_resource(const DevRef *d, const wchar_t *id, REFPROPERTYKEY key, size_t maxb,
                         unsigned char **out, size_t *outn) {
    *out = NULL; *outn = 0;
    IStream *st = NULL;
    DWORD opt = 0;
    if (FAILED(IPortableDeviceResources_GetStream(d->r, id, key, STGM_READ, &opt, &st)) || !st) return 0;
    size_t cap = 256 * 1024, n = 0;
    unsigned char *buf = (unsigned char *)malloc(cap);
    int ok = buf != NULL;
    while (ok) {
        if (n == cap) {
            if (cap >= maxb) { ok = 0; break; }
            size_t nc = cap * 2;
            unsigned char *nb = (unsigned char *)realloc(buf, nc);
            if (!nb) { ok = 0; break; }
            buf = nb; cap = nc;
        }
        ULONG got = 0;
        size_t want = cap - n; if (want > (1u << 20)) want = 1u << 20;
        if (FAILED(st->lpVtbl->Read(st, buf + n, (ULONG)want, &got))) { ok = 0; break; }
        if (got == 0) break;
        n += got;
        if (n > maxb) { ok = 0; break; }
    }
    IStream_Release(st);
    if (!ok || n == 0) { free(buf); return 0; }
    *out = buf; *outn = n;
    return 1;
}

// Image en memoire -> BGRA, reduite pour tenir dans `cell` (jamais agrandie).
static int wic_decode(const unsigned char *b, size_t n, int cell, unsigned char **px, int *w, int *h) {
    IWICImagingFactory *f = NULL;
    IStream *ms = NULL;
    IWICBitmapDecoder *dec = NULL;
    IWICBitmapFrameDecode *fr = NULL;
    IWICBitmapScaler *sc = NULL;
    IWICBitmapSource *conv = NULL;
    int ok = 0;
    if (FAILED(CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                                &IID_IWICImagingFactory, (void **)&f))) return 0;
    ms = SHCreateMemStream(b, (UINT)n);
    UINT sw = 0, sh = 0;
    if (ms && SUCCEEDED(IWICImagingFactory_CreateDecoderFromStream(f, ms, NULL, WICDecodeMetadataCacheOnDemand, &dec)) &&
        SUCCEEDED(IWICBitmapDecoder_GetFrame(dec, 0, &fr)) &&
        SUCCEEDED(IWICBitmapFrameDecode_GetSize(fr, &sw, &sh)) && sw > 0 && sh > 0) {
        UINT dw = sw, dh = sh;
        if (sw > (UINT)cell || sh > (UINT)cell) {
            if (sw >= sh) { dw = (UINT)cell; dh = (UINT)((unsigned long long)sh * (UINT)cell / sw); }
            else          { dh = (UINT)cell; dw = (UINT)((unsigned long long)sw * (UINT)cell / sh); }
            if (dw < 1) dw = 1;
            if (dh < 1) dh = 1;
        }
        IWICBitmapSource *src = (IWICBitmapSource *)fr;
        if ((dw != sw || dh != sh) && SUCCEEDED(IWICImagingFactory_CreateBitmapScaler(f, &sc)) &&
            SUCCEEDED(IWICBitmapScaler_Initialize(sc, src, dw, dh, WICBitmapInterpolationModeFant)))
            src = (IWICBitmapSource *)sc;
        else if (dw != sw || dh != sh) { dw = sw; dh = sh; }   // pas de reduction : taille d'origine
        if (dw <= 4096 && dh <= 4096 && SUCCEEDED(WICConvertBitmapSource(&GUID_WICPixelFormat32bppBGRA, src, &conv))) {
            unsigned char *buf = (unsigned char *)malloc((size_t)dw * dh * 4);
            if (buf && SUCCEEDED(IWICBitmapSource_CopyPixels(conv, NULL, dw * 4, dw * dh * 4, buf))) {
                *px = buf; *w = (int)dw; *h = (int)dh; ok = 1;
            } else free(buf);
        }
    }
    if (conv) IWICBitmapSource_Release(conv);
    if (sc) IWICBitmapScaler_Release(sc);
    if (fr) IWICBitmapFrameDecode_Release(fr);
    if (dec) IWICBitmapDecoder_Release(dec);
    if (ms) IStream_Release(ms);
    IWICImagingFactory_Release(f);
    return ok;
}

static int is_image_name(const char *p) {
    const char *dot = strrchr(p, '.');
    if (!dot) return 0;
    static const char *ok[] = { ".jpg", ".jpeg", ".png", ".gif", ".bmp", ".webp", ".heic", ".heif", ".tif", ".tiff" };
    for (int i = 0; i < (int)(sizeof(ok) / sizeof(ok[0])); i++) if (_stricmp(dot, ok[i]) == 0) return 1;
    return 0;
}

int mtp_thumbnail(const char *path, int cell, unsigned char **px, int *w, int *h) {
    *px = NULL; *w = *h = 0;
    int co = com_enter(), ok = 0;
    DevRef d;
    wchar_t id[512];
    if (dev_ref(path, &d, NULL) && resolve(&d, path, id, 512)) {
        unsigned char *b = NULL; size_t n = 0;
        // La vignette de l'APPAREIL d'abord : petite, deja calculee par lui.
        if (read_resource(&d, id, &WPD_RESOURCE_THUMBNAIL, 4u << 20, &b, &n)) ok = wic_decode(b, n, cell, px, w, h);
        free(b); b = NULL;
        // A defaut, l'image entiere si elle reste raisonnable (une video de 2 Go n'a rien a faire ici).
        if (!ok && is_image_name(path) && read_resource(&d, id, &WPD_RESOURCE_DEFAULT, 24u << 20, &b, &n))
            ok = wic_decode(b, n, cell, px, w, h);
        free(b);
    }
    com_leave(co);
    return ok;
}

// ============================== Copie / ouverture ==============================

typedef struct { wchar_t *id; char *rel; int is_dir; ULONGLONG size, mtime; } JItem;

typedef struct MtpJob {
    int   kind;                      // 0 copie vers le PC, 1 ouverture (copie temporaire)
    char  dest[1024];
    char **src;
    int   n;
    char  dev[128];
    char  label[400];
    volatile LONG cancel;
    volatile LONG64 done;
    volatile LONG64 total;
    ULONGLONG t0;
    int   copied, failed;
    char  opened[1200];              // kind 1 : le fichier pret
    JItem *it;
    int   nit, cap;
    volatile LONG finished;          // pose EN DERNIER par le fil
} MtpJob;

static MtpJob *s_job;                // un seul a la fois ; cree et libere par le fil UI

static void job_push(MtpJob *j, const wchar_t *id, const char *rel, const ObjInfo *o) {
    if (j->nit == j->cap) {
        int nc = j->cap ? j->cap * 2 : 64;
        JItem *ni = (JItem *)realloc(j->it, (size_t)nc * sizeof(JItem));
        if (!ni) return;
        j->it = ni; j->cap = nc;
    }
    JItem *x = &j->it[j->nit];
    x->id = _wcsdup(id); x->rel = _strdup(rel);
    if (!x->id || !x->rel) { free(x->id); free(x->rel); return; }
    x->is_dir = o->is_dir; x->size = o->size; x->mtime = o->mtime;
    j->nit++;
    if (!o->is_dir) InterlockedAdd64(&j->total, (LONG64)o->size);
}

typedef struct { MtpJob *j; const DevRef *d; const char *rel; } WalkCtx;
static void walk_dir(MtpJob *j, const DevRef *d, const wchar_t *id, const char *path, const char *rel);

static void walk_add(void *ud, const wchar_t *id, const char *path, const ObjInfo *o) {
    WalkCtx *w = (WalkCtx *)ud;
    char rel[1100];
    snprintf(rel, sizeof(rel), "%s\\%s", w->rel, o->name);
    job_push(w->j, id, rel, o);
    if (o->is_dir) walk_dir(w->j, w->d, id, path, rel);
}

static void walk_dir(MtpJob *j, const DevRef *d, const wchar_t *id, const char *path, const char *rel) {
    if (j->cancel) return;
    WalkCtx w = { j, d, rel };
    enum_children(d, id, path, walk_add, &w, &j->cancel, NULL);
}

// Nom d'arrivee libre dans `dir` : le nom d'origine, sinon "x - Copie (k)" comme les copies du disque.
static void free_name(const char *dir, const char *nm, int kind, char *out, int cap) {
    snprintf(out, (size_t)cap, "%s", nm);
    if (kind == 1) return;   // ouverture : le dossier temporaire est a nous, on ecrase
    char full[1300];
    snprintf(full, sizeof(full), "%s\\%s", dir, out);
    for (int k = 1; k < 1000 && fileops_exists(full); k++) {
        fileops_copy_name(out, cap, nm, k);
        snprintf(full, sizeof(full), "%s\\%s", dir, out);
    }
}

// Contenu de l'objet `id` -> fichier `dst`. `overwrite` : remplace un fichier existant (dossiers
// temporaires a nous) ; sinon l'echec si le nom est pris. `cancel` interrompt, `done` compte les
// octets. Un fichier entame puis abandonne ne reste pas.
static int stream_to_file(const DevRef *d, const wchar_t *id, const char *dst, int overwrite, ULONGLONG mtime,
                          volatile LONG *cancel, volatile LONG64 *done) {
    wchar_t wd[2048];
    if (files_long_wpath(dst, wd, 2048) <= 0) return 0;
    if (overwrite) DeleteFileW(wd);
    HANDLE f = CreateFileW(wd, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return 0;
    IStream *st = NULL;
    DWORD opt = 0;
    int ok = SUCCEEDED(IPortableDeviceResources_GetStream(d->r, id, &WPD_RESOURCE_DEFAULT, STGM_READ, &opt, &st)) && st;
    if (opt < 64 * 1024) opt = 256 * 1024;
    if (opt > 4u << 20) opt = 4u << 20;
    unsigned char *buf = ok ? (unsigned char *)malloc(opt) : NULL;
    if (!buf) ok = 0;
    while (ok) {
        if (cancel && *cancel) { ok = 0; break; }
        ULONG got = 0;
        if (FAILED(st->lpVtbl->Read(st, buf, opt, &got))) { ok = 0; break; }
        if (got == 0) break;
        DWORD wr = 0;
        if (!WriteFile(f, buf, got, &wr, NULL) || wr != got) { ok = 0; break; }
        if (done) InterlockedAdd64(done, (LONG64)got);
    }
    free(buf);
    if (st) IStream_Release(st);
    if (ok && mtime) {   // la date de l'appareil, pas celle de la copie
        FILETIME ft = { (DWORD)mtime, (DWORD)(mtime >> 32) };
        SetFileTime(f, NULL, NULL, &ft);
    }
    CloseHandle(f);
    if (!ok) DeleteFileW(wd);   // rien d'entame ne reste
    return ok;
}

static DWORD WINAPI job_thread(LPVOID arg) {
    MtpJob *j = (MtpJob *)arg;
    int co = com_enter();
    DevRef d;
    int have = dev_ref(j->src[0], &d, NULL);
    // 1) Ce qu'il y a a copier, et combien (le total sert la barre d'avancement).
    for (int i = 0; have && i < j->n && !j->cancel; i++) {
        wchar_t id[512];
        ObjInfo o;
        IPortableDeviceKeyCollection *keys = obj_keys();
        int got = keys && resolve(&d, j->src[i], id, 512) && obj_info(&d, keys, id, &o);
        if (keys) IPortableDeviceKeyCollection_Release(keys);
        if (!got) { j->failed++; continue; }
        char top[600];
        free_name(j->dest, o.name, j->kind, top, (int)sizeof(top));
        // Deux elements de meme nom dans le lot ne visent pas la meme arrivee.
        for (int k = 0, again = 1; again && k < 1000; k++) {
            again = 0;
            for (int q = 0; q < j->nit; q++) if (!strchr(j->it[q].rel, '\\') && _stricmp(j->it[q].rel, top) == 0) again = 1;
            if (again) fileops_copy_name(top, (int)sizeof(top), o.name, k + 2);
        }
        job_push(j, id, top, &o);
        if (o.is_dir) walk_dir(j, &d, id, j->src[i], top);
    }
    // 2) La copie elle-meme : un dossier passe toujours avant son contenu (ordre du parcours).
    for (int i = 0; i < j->nit && !j->cancel; i++) {
        const JItem *x = &j->it[i];
        char dst[1300];
        snprintf(dst, sizeof(dst), "%s\\%s", j->dest, x->rel);
        if (x->is_dir) {
            wchar_t wd[2048];
            if (files_long_wpath(dst, wd, 2048) > 0) CreateDirectoryW(wd, NULL);
            if (!strchr(x->rel, '\\')) j->copied++;
            continue;
        }
        if (stream_to_file(&d, x->id, dst, j->kind == 1, x->mtime, &j->cancel, &j->done)) {
            if (!strchr(x->rel, '\\')) j->copied++;
            if (j->kind == 1) snprintf(j->opened, sizeof(j->opened), "%s", dst);
        } else if (!j->cancel) {
            j->failed++;
            LOG("mtp: copie echouee -- \"%s\"", x->rel);
        }
    }
    if (!have) j->failed = j->n;
    com_leave(co);
    InterlockedExchange(&j->finished, 1);
    if (s_hwnd) PostMessageW(s_hwnd, WM_APP, 0, 0);
    return 0;
}

static void job_free(MtpJob *j) {
    for (int i = 0; i < j->n; i++) free(j->src[i]);
    free(j->src);
    for (int i = 0; i < j->nit; i++) { free(j->it[i].id); free(j->it[i].rel); }
    free(j->it);
    free(j);
}

static int job_start(int kind, const char *dest, const char *const *srcs, int n, const char *label) {
    if (s_job) { app_toast("%s", tr(STR_MTP_BUSY)); return 0; }
    MtpJob *j = (MtpJob *)calloc(1, sizeof(MtpJob));
    if (!j) return 0;
    j->kind = kind;
    snprintf(j->dest, sizeof(j->dest), "%s", dest);
    j->src = (char **)calloc((size_t)n, sizeof(char *));
    for (int i = 0; j->src && i < n; i++)
        if (mtp_is_path(srcs[i]) && (j->src[j->n] = _strdup(srcs[i])) != NULL) j->n++;
    if (!j->n) { job_free(j); return 0; }
    {   // le nom de l'appareil, pour les messages
        const char *nm = j->src[0] + MTP_PFX_LEN, *bs = strchr(nm, '\\');
        size_t nl = bs ? (size_t)(bs - nm) : strlen(nm);
        if (nl >= sizeof(j->dev)) nl = sizeof(j->dev) - 1;
        memcpy(j->dev, nm, nl); j->dev[nl] = 0;
    }
    snprintf(j->label, sizeof(j->label), "%s", label);
    j->t0 = GetTickCount64();
    HANDLE t = CreateThread(NULL, 0, job_thread, j, 0, NULL);
    if (!t) { job_free(j); return 0; }
    CloseHandle(t);
    s_job = j;
    return 1;
}

int mtp_extract(const char *dest_dir, const char *const *srcs, int n, int move) {
    if (!mtp_any(srcs, n)) return 0;
    if (mtp_is_path(dest_dir)) { app_toast("%s", tr(STR_MTP_READONLY)); return 1; }
    wchar_t w[1100];
    DWORD at = (dest_dir[0] && dest_dir[0] != ':' && MultiByteToWideChar(CP_UTF8, 0, dest_dir, -1, w, 1100) > 0)
             ? GetFileAttributesW(w) : INVALID_FILE_ATTRIBUTES;
    if (at == INVALID_FILE_ATTRIBUTES || !(at & FILE_ATTRIBUTE_DIRECTORY)) return 1;   // ni une vue ni une archive
    if (move) app_toast("%s", tr(STR_MTP_MOVE_COPY));
    char dev[128] = "";
    {   const char *nm = NULL;
        for (int i = 0; i < n && !nm; i++) if (mtp_is_path(srcs[i])) nm = srcs[i] + MTP_PFX_LEN;
        const char *bs = nm ? strchr(nm, '\\') : NULL;
        size_t nl = nm ? (bs ? (size_t)(bs - nm) : strlen(nm)) : 0;
        if (nl >= sizeof(dev)) nl = sizeof(dev) - 1;
        if (nm) { memcpy(dev, nm, nl); dev[nl] = 0; } }
    char label[400];
    snprintf(label, sizeof(label), tr(STR_MTP_COPYING), dev);
    job_start(0, dest_dir, srcs, n, label);
    return 1;
}

int mtp_open(const char *path) {
    if (!mtp_is_path(path)) return 0;
    wchar_t wt[MAX_PATH];
    char tmp[1024];
    DWORD tl = GetTempPathW(MAX_PATH, wt);
    if (!tl || tl >= MAX_PATH || !WideCharToMultiByte(CP_UTF8, 0, wt, -1, tmp, sizeof(tmp), NULL, NULL)) return 1;
    size_t L = strlen(tmp);
    if (L && tmp[L - 1] == '\\') tmp[L - 1] = 0;
    char dir[1100];
    snprintf(dir, sizeof(dir), "%s\\FileComet-MTP", tmp);
    wchar_t wd[1100];
    if (MultiByteToWideChar(CP_UTF8, 0, dir, -1, wd, 1100) > 0) CreateDirectoryW(wd, NULL);
    char label[400];
    snprintf(label, sizeof(label), tr(STR_MTP_OPENING), leaf(path));
    const char *one[1] = { path };
    job_start(1, dir, one, 1, label);
    return 1;
}

// ============================== Apercu de l'inspecteur ==============================
// L'inspecteur lit un VRAI fichier (WIC, PDF, video, texte). Pour un fichier de l'appareil, on en
// fait une copie dans %TEMP%\FileComet-MTP\apercu, sur un fil a part : la faire au changement de
// selection figerait l'interface le temps du transfert. Une seule copie a la fois : une nouvelle
// selection abandonne celle en cours. Au-dela de PV_MAX, pas d'apercu (une longue video n'a pas a
// traverser le cable parce qu'on l'a survolee au clavier).
#define PV_MAX (64ull << 20)

static SRWLOCK       s_pv_lock = SRWLOCK_INIT;
static char          s_pv_want[1024];        // a copier (vide = rien)
static char          s_pv_src[1024];         // la derniere copie prete : son adresse...
static char          s_pv_dst[1200];         // ... et le fichier
static char          s_pv_new[1024];         // vient d'arriver : a signaler a l'inspecteur
static volatile LONG s_pv_abort;
static HANDLE        s_pv_evt;

static DWORD WINAPI pv_thread(LPVOID arg) {
    (void)arg;
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    for (;;) {
        WaitForSingleObject(s_pv_evt, INFINITE);
        for (;;) {
            char want[1024];
            AcquireSRWLockExclusive(&s_pv_lock);
            snprintf(want, sizeof(want), "%s", s_pv_want);
            InterlockedExchange(&s_pv_abort, 0);
            ReleaseSRWLockExclusive(&s_pv_lock);
            if (!want[0]) break;
            char dir[1100] = "", dst[1200] = "";
            {   wchar_t wt[MAX_PATH]; char tmp[1024];
                DWORD tl = GetTempPathW(MAX_PATH, wt);
                if (tl && tl < MAX_PATH && WideCharToMultiByte(CP_UTF8, 0, wt, -1, tmp, sizeof(tmp), NULL, NULL)) {
                    size_t L = strlen(tmp);
                    if (L && tmp[L - 1] == '\\') tmp[L - 1] = 0;
                    snprintf(dir, sizeof(dir), "%s\\FileComet-MTP", tmp);
                    wchar_t wd[1100];
                    if (MultiByteToWideChar(CP_UTF8, 0, dir, -1, wd, 1100) > 0) CreateDirectoryW(wd, NULL);
                    snprintf(dir + strlen(dir), sizeof(dir) - strlen(dir), "\\apercu");
                    if (MultiByteToWideChar(CP_UTF8, 0, dir, -1, wd, 1100) > 0) CreateDirectoryW(wd, NULL);
                    snprintf(dst, sizeof(dst), "%s\\%s", dir, leaf(want));
                } }
            DevRef d;
            wchar_t id[512];
            ObjInfo o;
            int ok = 0;
            IPortableDeviceKeyCollection *keys = obj_keys();
            if (dst[0] && keys && dev_ref(want, &d, NULL) && resolve(&d, want, id, 512) &&
                obj_info(&d, keys, id, &o) && !o.is_dir && o.size <= PV_MAX)
                ok = stream_to_file(&d, id, dst, 1, o.mtime, &s_pv_abort, NULL);
            if (keys) IPortableDeviceKeyCollection_Release(keys);
            int post = 0;
            AcquireSRWLockExclusive(&s_pv_lock);
            if (strcmp(s_pv_want, want) == 0) {   // toujours voulu : on publie (meme un echec : la demande est close)
                s_pv_want[0] = 0;
                if (ok) {
                    snprintf(s_pv_src, sizeof(s_pv_src), "%s", want);
                    snprintf(s_pv_dst, sizeof(s_pv_dst), "%s", dst);
                    snprintf(s_pv_new, sizeof(s_pv_new), "%s", want);
                    post = 1;
                }
            }
            ReleaseSRWLockExclusive(&s_pv_lock);
            if (post && s_hwnd) PostMessageW(s_hwnd, WM_APP, 0, 0);
        }
    }
}

int mtp_preview_get(const char *path, char *out, int cap) {
    int ok = 0;
    AcquireSRWLockShared(&s_pv_lock);
    if (s_pv_src[0] && strcmp(s_pv_src, path) == 0) { snprintf(out, (size_t)cap, "%s", s_pv_dst); ok = 1; }
    ReleaseSRWLockShared(&s_pv_lock);
    return ok;
}

void mtp_preview_request(const char *path) {
    if (!mtp_is_path(path)) return;
    if (!s_pv_evt) {
        s_pv_evt = CreateEventW(NULL, FALSE, FALSE, NULL);
        HANDLE t = s_pv_evt ? CreateThread(NULL, 0, pv_thread, NULL, 0, NULL) : NULL;
        if (!t) return;
        CloseHandle(t);
    }
    AcquireSRWLockExclusive(&s_pv_lock);
    if (strcmp(s_pv_want, path) != 0) {
        snprintf(s_pv_want, sizeof(s_pv_want), "%s", path);
        InterlockedExchange(&s_pv_abort, 1);   // la copie en cours, s'il y en a une, ne sert plus
    }
    ReleaseSRWLockExclusive(&s_pv_lock);
    SetEvent(s_pv_evt);
}

int mtp_preview_take(char *path, int cap) {
    int ok = 0;
    AcquireSRWLockExclusive(&s_pv_lock);
    if (s_pv_new[0]) { snprintf(path, (size_t)cap, "%s", s_pv_new); s_pv_new[0] = 0; ok = 1; }
    ReleaseSRWLockExclusive(&s_pv_lock);
    return ok;
}

// ============================== Presse-papier interne ==============================
// Un element de l'appareil n'a pas de chemin que les autres applications sauraient lire : Ctrl+C
// le retient ICI, et vide le presse-papier du systeme pour qu'un collage ailleurs ne colle pas un
// contenu d'avant. Ctrl+V dans un dossier du PC le copie depuis l'appareil -- tant que le
// presse-papier du systeme n'a pas change depuis.

static char **s_clip;
static int    s_clip_n;
static DWORD  s_clip_seq;

void mtp_clip_set(const char *const *paths, int n) {
    for (int i = 0; i < s_clip_n; i++) free(s_clip[i]);
    free(s_clip);
    s_clip = NULL; s_clip_n = 0;
    s_clip = (char **)calloc((size_t)(n > 0 ? n : 1), sizeof(char *));
    for (int i = 0; s_clip && i < n; i++)
        if (mtp_is_path(paths[i]) && (s_clip[s_clip_n] = _strdup(paths[i])) != NULL) s_clip_n++;
    if (OpenClipboard(s_hwnd)) { EmptyClipboard(); CloseClipboard(); }
    s_clip_seq = GetClipboardSequenceNumber();
}

int mtp_clip_paste(const char *dest_dir) {
    if (!s_clip_n || GetClipboardSequenceNumber() != s_clip_seq) return 0;
    return mtp_extract(dest_dir, (const char *const *)s_clip, s_clip_n, 0);
}

// ============================== Fil UI ==============================

int mtp_pump(void) {
    if (s_job && s_job->finished) {
        MtpJob *j = s_job;
        s_job = NULL;
        if (j->cancel)                         app_toast("%s", tr(STR_MTP_CANCELED));
        else if (j->kind == 1) {
            if (j->opened[0]) fileops_open(j->opened);
            else              app_toast(tr(STR_MTP_FAILED), j->dev);
        } else if (j->copied == 0 && j->failed) app_toast(tr(STR_MTP_FAILED), j->dev);
        else                                   app_toast(tr(STR_MTP_DONE), j->copied, j->dev);
        job_free(j);
    }
    return InterlockedExchange(&s_changed, 0) != 0;
}

int mtp_progress(char *title, size_t cap, unsigned long long *done, unsigned long long *total, ULONGLONG *t0) {
    MtpJob *j = s_job;
    if (!j || j->finished) return 0;
    snprintf(title, cap, "%s", j->label);
    *done = (unsigned long long)j->done;
    *total = (unsigned long long)j->total;
    *t0 = j->t0;
    return 1;
}

void mtp_cancel(void) { if (s_job) InterlockedExchange(&s_job->cancel, 1); }
