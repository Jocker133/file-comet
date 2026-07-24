// render/thumbs.c — miniatures de contenu (vue grille), cf. thumbs.h pour l'architecture.
// COM en C pur (COBJMACROS), meme style que shellmenu.c / dragdrop.c.

#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <windows.h>
#include <shobjidl.h>   // IShellItem, IShellItemImageFactory
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "thumbs.h"
#include "renderer.h"

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")

// GUID definis LOCALEMENT (uuid.lib pas garanti au link, meme parade que BHID_DataObject).
static const GUID s_IID_IShellItem =
    { 0x43826d1e, 0xe718, 0x42ee, { 0xbc, 0x55, 0xa1, 0xe2, 0x61, 0xc3, 0x7b, 0xfe } };
static const GUID s_IID_IShellItemImageFactory =
    { 0xbcc18b79, 0xba16, 0x442f, { 0x80, 0xc4, 0x8a, 0x59, 0xc3, 0x0c, 0x46, 0x3b } };

#define TH_ATLAS 2048
#define TH_CELL  192
#define TH_COLS  (TH_ATLAS / TH_CELL)     // 10
#define TH_SLOTS (TH_COLS * TH_COLS)      // 100 cellules visibles simultanement
#define TH_MAX   512                      // entrees d'etat (les negatifs n'ont pas de cellule)

typedef struct {
    unsigned long long key;       // hash du chemin (FNV, casse ignoree)
    unsigned long long dirhash;   // hash du dossier parent (invalidation watcher)
    unsigned long long mtime;     // fraicheur : mtime different -> re-extraction
    unsigned char      state;     // 0 libre, 1 extraction en cours, 2 prete, 3 pas de miniature
    short              slot;      // cellule d'atlas (-1 = aucune)
    short              w, h;      // taille reelle de la vignette dans la cellule
    unsigned           last_use;  // frame de derniere utilisation (LRU)
} ThumbEntry;

static ThumbEntry   g_te[TH_MAX];
static short        g_slot_owner[TH_SLOTS];   // cellule -> index d'entree (-1 = libre)
static unsigned     g_frame = 0;              // horloge LRU (avance a chaque pump)
static unsigned int g_tex   = 0;

// --- Requetes (UI -> worker) : ring ; resultats (worker -> UI) : pile chainee ---
typedef struct { char path[1024]; unsigned long long key; } ThReq;
static ThReq g_req[TH_MAX];
static unsigned g_req_head = 0, g_req_tail = 0;    // indices croissants (modulo TH_MAX)

typedef struct ThRes {
    unsigned long long key;
    int w, h;                    // dimensions de px ; sans objet si px == NULL
    unsigned char *px;           // BGRA serre (w*h*4), malloc ; NULL = pas de miniature
    struct ThRes *next;
} ThRes;
static ThRes *g_res = NULL;

static SRWLOCK            g_lock = SRWLOCK_INIT;
static CONDITION_VARIABLE g_cv   = CONDITION_VARIABLE_INIT;
static HWND     g_notify_hwnd = NULL;
static unsigned g_notify_msg  = 0;

// FNV-1a insensible a la casse, de `s` jusqu'a `end` (ou '\0' si end == NULL).
static unsigned long long th_hash(const char *s, const char *end) {
    unsigned long long h = 1469598103934665603ULL;
    for (; *s && (!end || s < end); s++) {
        char c = (*s >= 'A' && *s <= 'Z') ? (char)(*s + 32) : *s;
        h ^= (unsigned char)c; h *= 1099511628211ULL;
    }
    return h;
}

// Extensions que le shell sait generalement miniaturer : filtre pour ne pas deranger le
// worker (et remplir le cache de negatifs) avec des .txt/.c. Un type absent de la liste
// garde simplement son icone generique.
static int th_ext_ok(const char *path) {
    const char *dot = strrchr(path, '.');
    if (!dot || !dot[1]) return 0;
    static const char *ok[] = {
        "jpg", "jpeg", "png", "gif", "bmp", "webp", "avif", "tif", "tiff",
        "ico", "heic", "heif", "jxr", "dds", "svg",
        "mp4", "mkv", "avi", "mov", "webm", "wmv", "m4v", "mpg", "mpeg",
        "pdf",
    };
    char e[8]; int i = 0;
    for (const char *p = dot + 1; *p && i < 7; p++)
        e[i++] = (*p >= 'A' && *p <= 'Z') ? (char)(*p + 32) : *p;
    e[i] = 0;
    for (int k = 0; k < (int)(sizeof(ok) / sizeof(ok[0])); k++)
        if (strcmp(e, ok[k]) == 0) return 1;
    return 0;
}

// Reduction en boite alpha-correcte (moyenne ponderee par l'alpha), rectangulaire.
static void th_downscale(const unsigned char *src, int sw, int sh,
                         unsigned char *dst, int dw, int dh) {
    for (int dy = 0; dy < dh; dy++) {
        int y0 = dy * sh / dh, y1 = (dy + 1) * sh / dh;
        if (y1 <= y0) y1 = y0 + 1; if (y1 > sh) y1 = sh;
        for (int dx = 0; dx < dw; dx++) {
            int x0 = dx * sw / dw, x1 = (dx + 1) * sw / dw;
            if (x1 <= x0) x1 = x0 + 1; if (x1 > sw) x1 = sw;
            long long sa = 0, sr = 0, sg = 0, sb = 0; int cnt = 0;
            for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) {
                const unsigned char *p = src + ((size_t)y * sw + x) * 4;
                int a2 = p[3];
                sa += a2; sr += (long long)p[2] * a2; sg += (long long)p[1] * a2; sb += (long long)p[0] * a2;
                cnt++;
            }
            unsigned char *o = dst + ((size_t)dy * dw + dx) * 4;
            if (sa > 0) {
                o[2] = (unsigned char)(sr / sa); o[1] = (unsigned char)(sg / sa);
                o[0] = (unsigned char)(sb / sa); o[3] = (unsigned char)(sa / cnt);
            } else { o[0] = o[1] = o[2] = 0; o[3] = 0; }
        }
    }
}

// --- Worker : extrait les miniatures via le shell, publie des buffers BGRA ---
static DWORD WINAPI th_worker(LPVOID arg) {
    (void)arg;
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    for (;;) {
        AcquireSRWLockExclusive(&g_lock);
        while (g_req_head == g_req_tail)
            SleepConditionVariableSRW(&g_cv, &g_lock, INFINITE, 0);
        ThReq rq = g_req[g_req_head % TH_MAX];
        g_req_head++;
        ReleaseSRWLockExclusive(&g_lock);

        HBITMAP hbm = NULL;
        wchar_t w[1024];
        if (MultiByteToWideChar(CP_UTF8, 0, rq.path, -1, w, 1024) > 0) {
            IShellItem *si = NULL;
            if (SUCCEEDED(SHCreateItemFromParsingName(w, NULL, &s_IID_IShellItem, (void **)&si)) && si) {
                IShellItemImageFactory *fac = NULL;
                if (SUCCEEDED(IShellItem_QueryInterface(si, &s_IID_IShellItemImageFactory, (void **)&fac)) && fac) {
                    SIZE sz = { TH_CELL, TH_CELL };
                    // THUMBNAILONLY : une vignette du CONTENU, sinon echec (on garde l'icone).
                    // BIGGERSIZEOK : le cache peut rendre plus grand, on reduira nous-memes.
                    if (FAILED(IShellItemImageFactory_GetImage(fac, sz,
                                   SIIGBF_THUMBNAILONLY | SIIGBF_BIGGERSIZEOK, &hbm)))
                        hbm = NULL;
                    IShellItemImageFactory_Release(fac);
                }
                IShellItem_Release(si);
            }
        }

        ThRes *r = (ThRes *)calloc(1, sizeof(ThRes));
        if (!r) { if (hbm) DeleteObject(hbm); continue; }
        r->key = rq.key;

        if (hbm) {
            BITMAP bm;
            if (GetObjectW(hbm, sizeof(bm), &bm) && bm.bmWidth > 0 && bm.bmHeight > 0) {
                int sw = (int)bm.bmWidth, sh = (int)bm.bmHeight;
                unsigned char *src = (unsigned char *)malloc((size_t)sw * sh * 4);
                if (src) {
                    BITMAPINFO bi; memset(&bi, 0, sizeof(bi));
                    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                    bi.bmiHeader.biWidth = sw; bi.bmiHeader.biHeight = -sh;   // top-down
                    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
                    HDC dc = CreateCompatibleDC(NULL);
                    int got = GetDIBits(dc, hbm, 0, (UINT)sh, src, &bi, DIB_RGB_COLORS);
                    DeleteDC(dc);
                    if (got) {
                        // Certains handlers rendent un alpha a 0 partout -> forcer opaque.
                        int has_a = 0;
                        for (int i = 0; i < sw * sh && !has_a; i++) if (src[i * 4 + 3]) has_a = 1;
                        if (!has_a) for (int i = 0; i < sw * sh; i++) src[i * 4 + 3] = 255;

                        if (sw <= TH_CELL && sh <= TH_CELL) {
                            r->px = src; r->w = sw; r->h = sh;
                        } else {   // plus grand que la cellule : reduction, aspect garde
                            int dw = (sw >= sh) ? TH_CELL : (int)((long long)sw * TH_CELL / sh);
                            int dh = (sh >= sw) ? TH_CELL : (int)((long long)sh * TH_CELL / sw);
                            if (dw < 1) dw = 1;
                            if (dh < 1) dh = 1;
                            unsigned char *dst = (unsigned char *)malloc((size_t)dw * dh * 4);
                            if (dst) {
                                th_downscale(src, sw, sh, dst, dw, dh);
                                r->px = dst; r->w = dw; r->h = dh;
                            }
                            free(src);
                        }
                    } else free(src);
                }
            }
            DeleteObject(hbm);
        }

        AcquireSRWLockExclusive(&g_lock);
        r->next = g_res; g_res = r;
        ReleaseSRWLockExclusive(&g_lock);
        if (g_notify_hwnd) PostMessageW(g_notify_hwnd, g_notify_msg, 0, 0);
    }
}

// Libere la cellule d'atlas d'une entree (si elle en a une) et la remet a l'etat libre.
static void th_entry_free(int ei) {
    if (g_te[ei].slot >= 0 && g_te[ei].slot < TH_SLOTS && g_slot_owner[g_te[ei].slot] == ei)
        g_slot_owner[g_te[ei].slot] = -1;
    memset(&g_te[ei], 0, sizeof(g_te[ei]));
    g_te[ei].slot = -1;
}

// Attribue une cellule d'atlas a l'entree `ei` : libre d'abord, sinon eviction LRU parmi
// les cellules non utilisees CETTE frame. -1 si tout l'atlas est visible a l'ecran.
static int th_slot_alloc(int ei) {
    for (int s = 0; s < TH_SLOTS; s++)
        if (g_slot_owner[s] < 0) { g_slot_owner[s] = (short)ei; return s; }
    int best = -1; unsigned best_use = 0xFFFFFFFFu;
    for (int s = 0; s < TH_SLOTS; s++) {
        int owner = g_slot_owner[s];
        if (owner < 0) continue;
        if (g_te[owner].last_use == g_frame) continue;   // visible cette frame : intouchable
        if (g_te[owner].last_use < best_use) { best_use = g_te[owner].last_use; best = s; }
    }
    if (best < 0) return -1;
    th_entry_free(g_slot_owner[best]);
    g_slot_owner[best] = (short)ei;
    return best;
}

void thumbs_start(void *hwnd, unsigned int msg) {
    g_notify_hwnd = (HWND)hwnd;
    g_notify_msg  = msg;
    for (int s = 0; s < TH_SLOTS; s++) g_slot_owner[s] = -1;
    for (int i = 0; i < TH_MAX; i++) g_te[i].slot = -1;
    g_tex = renderer_texture_create(TH_ATLAS, TH_ATLAS, RTEX_BGRA_MIPS);
    HANDLE t = CreateThread(NULL, 0, th_worker, NULL, 0, NULL);
    if (t) CloseHandle(t);
}

unsigned int thumbs_atlas_tex(void) { return g_tex; }

void thumbs_pump(void) {
    g_frame++;
    ThRes *lst;
    AcquireSRWLockExclusive(&g_lock);
    lst = g_res; g_res = NULL;
    ReleaseSRWLockExclusive(&g_lock);

    int uploaded = 0;
    while (lst) {
        ThRes *r = lst; lst = r->next;
        ThumbEntry *e = NULL;
        for (int i = 0; i < TH_MAX; i++)
            if (g_te[i].state == 1 && g_te[i].key == r->key) { e = &g_te[i]; break; }
        if (e) {
            if (r->px && g_tex) {
                int slot = th_slot_alloc((int)(e - g_te));
                if (slot >= 0) {
                    int cx = (slot % TH_COLS) * TH_CELL, cy = (slot / TH_COLS) * TH_CELL;
                    renderer_texture_update(g_tex, cx, cy, r->w, r->h, r->px);
                    e->slot = (short)slot;
                    e->w = (short)r->w; e->h = (short)r->h;
                    e->state = 2;
                    e->last_use = g_frame;
                    uploaded = 1;
                } else {
                    e->state = 0;   // atlas entierement visible : re-tentera plus tard
                }
            } else {
                e->state = 3;       // pas de miniature pour ce fichier (cache negatif)
            }
        }
        free(r->px);
        free(r);
    }
    if (uploaded) renderer_texture_gen_mips(g_tex);   // vignettes reduites propres aux petits zooms
}

int thumbs_get(const char *path, unsigned long long mtime,
               float *u0, float *v0, float *u1, float *v1, int *w, int *h) {
    if (!g_tex || !path || !path[0] || !th_ext_ok(path)) return 0;
    unsigned long long key = th_hash(path, NULL);

    ThumbEntry *e = NULL; int free_i = -1;
    for (int i = 0; i < TH_MAX; i++) {
        if (g_te[i].state && g_te[i].key == key) { e = &g_te[i]; break; }
        if (free_i < 0 && g_te[i].state == 0) free_i = i;
    }

    if (e && e->mtime == mtime) {
        if (e->state == 2) {
            e->last_use = g_frame;
            float px0 = (float)((e->slot % TH_COLS) * TH_CELL);
            float py0 = (float)((e->slot / TH_COLS) * TH_CELL);
            *u0 = px0 / (float)TH_ATLAS;
            *v0 = py0 / (float)TH_ATLAS;
            *u1 = (px0 + (float)e->w) / (float)TH_ATLAS;
            *v1 = (py0 + (float)e->h) / (float)TH_ATLAS;
            *w = e->w; *h = e->h;
            return 1;
        }
        return 0;   // 1 = en cours d'extraction, 3 = pas de miniature : icone generique
    }

    // Inconnue (ou mtime change) : (re)demander l'extraction.
    if (e) {
        int ei = (int)(e - g_te);
        th_entry_free(ei);          // fichier modifie : la vieille vignette est perimee
        e = &g_te[ei];
    } else {
        if (free_i < 0) {           // table pleine : evince la plus vieille pas en cours
            unsigned best_use = 0xFFFFFFFFu;
            for (int i = 0; i < TH_MAX; i++)
                if (g_te[i].state != 1 && g_te[i].last_use < best_use) { best_use = g_te[i].last_use; free_i = i; }
            if (free_i < 0) return 0;   // tout est en cours d'extraction (improbable)
            th_entry_free(free_i);
        }
        e = &g_te[free_i];
    }
    const char *bs = strrchr(path, '\\');
    e->key     = key;
    e->dirhash = bs ? th_hash(path, bs) : 0;
    e->mtime   = mtime;
    e->state   = 1;
    e->slot    = -1;
    e->last_use = g_frame;

    AcquireSRWLockExclusive(&g_lock);
    if (g_req_tail - g_req_head < TH_MAX) {
        ThReq *q = &g_req[g_req_tail % TH_MAX];
        snprintf(q->path, sizeof(q->path), "%s", path);
        q->key = key;
        g_req_tail++;
        WakeConditionVariable(&g_cv);
    } else {
        e->state = 0;   // file pleine : re-tentera a une prochaine frame
    }
    ReleaseSRWLockExclusive(&g_lock);
    return 0;
}

void thumbs_invalidate_dir(const char *dir) {
    if (!dir || !dir[0]) return;
    size_t l = strlen(dir);
    while (l > 0 && (dir[l - 1] == '\\' || dir[l - 1] == '/')) l--;
    unsigned long long h = th_hash(dir, dir + l);
    for (int i = 0; i < TH_MAX; i++)
        if (g_te[i].state == 2 && g_te[i].dirhash == h)
            th_entry_free(i);
    // Les extractions EN COURS (state 1) du dossier aboutiront avec l'ancienne image ; le
    // mtime ayant change, thumbs_get la re-demandera a la frame suivante. Pas de blocage.
}

void thumbs_reset_gpu(void) {
    for (int i = 0; i < TH_MAX; i++) { memset(&g_te[i], 0, sizeof(g_te[i])); g_te[i].slot = -1; }
    for (int s = 0; s < TH_SLOTS; s++) g_slot_owner[s] = -1;
    g_tex = renderer_texture_create(TH_ATLAS, TH_ATLAS, RTEX_BGRA_MIPS);
    // Les resultats du worker encore en vol referencent des entrees remises a zero : le
    // pump ne leur trouvera pas de demandeur (state != 1) et les jettera proprement.
}
