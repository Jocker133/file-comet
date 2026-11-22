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
#include "app.h"        // LOG : un abandon d'extraction doit laisser une trace
#include "mtp.h"        // fichier d'un telephone : sa vignette vient de l'appareil
#include "tgadec.h"     // TGA : pas de decodeur dans Windows

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")

// GUID definis LOCALEMENT (uuid.lib pas garanti au link, meme parade que BHID_DataObject).
static const GUID s_IID_IShellItem =
    { 0x43826d1e, 0xe718, 0x42ee, { 0xbc, 0x55, 0xa1, 0xe2, 0x61, 0xc3, 0x7b, 0xfe } };
static const GUID s_IID_IShellItemImageFactory =
    { 0xbcc18b79, 0xba16, 0x442f, { 0x80, 0xc4, 0x8a, 0x59, 0xc3, 0x0c, 0x46, 0x3b } };

// DEUX TAILLES D'ATLAS. Les cellules de 192 px suffisent tant qu'aucune grille n'affiche une
// vignette plus grande ; au-dela (tres grandes icones, ecran a 150 %...), la vignette etiree
// devenait floue. L'atlas est alors RECREE a cellules de 384 px -- moins nombreuses, mais il y a
// aussi moins de cellules a l'ecran a cette taille. La memoire graphique ne grossit que si l'on
// s'en sert vraiment ; la bascule a lieu en debut de frame (thumbs_pump), jamais pendant
// l'emission, et les vignettes reviennent du cache du shell.
#define TH_CELL_S   192
#define TH_ATLAS_S  2048                  // 10 x 10 = 100 cellules
#define TH_CELL_L   384
#define TH_ATLAS_L  3072                  //  8 x  8 =  64 cellules
#define TH_SLOTS_MAX 100
// Hysteresis : on grandit des que le besoin depasse la petite cellule, on ne revient qu'en dessous
// des trois quarts -- sinon le curseur de taille, promene autour du seuil, reconstruirait en boucle.
#define TH_SHRINK_BELOW (TH_CELL_S * 3 / 4)
#define TH_MAX   512                      // entrees d'etat (les negatifs n'ont pas de cellule)

static int g_cell  = TH_CELL_S;           // taille courante d'une cellule
static int g_atlas = TH_ATLAS_S;          // cote de la texture
static int g_cols  = TH_ATLAS_S / TH_CELL_S;
static int g_slots = (TH_ATLAS_S / TH_CELL_S) * (TH_ATLAS_S / TH_CELL_S);
static int g_need_acc = 0;                // plus grande vignette demandee pendant la frame (px)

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
static short        g_slot_owner[TH_SLOTS_MAX];   // cellule -> index d'entree (-1 = libre)
static unsigned     g_frame = 0;              // horloge LRU (avance a chaque pump)
static unsigned int g_tex   = 0;

// --- Requetes (UI -> worker) : ring ; resultats (worker -> UI) : pile chainee ---
typedef struct { char path[1024]; unsigned long long key; int cell; } ThReq;   // cell : taille voulue
static ThReq g_req[TH_MAX];
static unsigned g_req_head = 0, g_req_tail = 0;    // indices croissants (modulo TH_MAX)

typedef struct ThRes {
    unsigned long long key;
    int cell;                    // taille de cellule pour laquelle elle a ete faite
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
        "ico", "heic", "heif", "jxr", "dds", "svg", "tga",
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

static void th_downscale(const unsigned char *src, int sw, int sh,
                         unsigned char *dst, int dw, int dh);

// Range une image BGRA decodee (`src`, dont on prend possession) dans le resultat : telle
// quelle si elle tient dans la cellule, reduite sinon (aspect garde).
static void th_fit(ThRes *r, unsigned char *src, int sw, int sh, int cell) {
    // Certains handlers rendent un alpha a 0 partout -> forcer opaque.
    int has_a = 0;
    for (int i = 0; i < sw * sh && !has_a; i++) if (src[i * 4 + 3]) has_a = 1;
    if (!has_a) for (int i = 0; i < sw * sh; i++) src[i * 4 + 3] = 255;

    if (sw <= cell && sh <= cell) { r->px = src; r->w = sw; r->h = sh; return; }
    int dw = (sw >= sh) ? cell : (int)((long long)sw * cell / sh);
    int dh = (sh >= sw) ? cell : (int)((long long)sh * cell / sw);
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;
    unsigned char *dst = (unsigned char *)malloc((size_t)dw * dh * 4);
    if (dst) {
        th_downscale(src, sw, sh, dst, dw, dh);
        r->px = dst; r->w = dw; r->h = dh;
    }
    free(src);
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

// --- Extraction : shell -> HBITMAP -> BGRA serre -------------------------------------------
// Rend un ThRes alloue (px == NULL = pas de miniature pour ce fichier), ou NULL si meme le
// resultat n'a pas pu etre alloue. C'est le SEUL endroit du module qui peut bloquer sans borne :
// tout ce qui suit `GetImage` appartient au shell et a d'eventuels fournisseurs tiers.
static ThRes *th_extract_one(const ThReq *rq) {
    if (mtp_is_path(rq->path)) {   // le shell ne connait pas ces adresses : on demande a l'appareil
        ThRes *mr = (ThRes *)calloc(1, sizeof(ThRes));
        if (!mr) return NULL;
        mr->key = rq->key; mr->cell = rq->cell;
        unsigned char *mpx = NULL; int mw = 0, mh = 0;
        if (mtp_thumbnail(rq->path, rq->cell, &mpx, &mw, &mh)) { mr->px = mpx; mr->w = mw; mr->h = mh; }
        return mr;
    }
    HBITMAP hbm = NULL;
    unsigned char *tga = NULL; int tga_w = 0, tga_h = 0;   // TGA decode par nos soins
    wchar_t w[1024];
    if (MultiByteToWideChar(CP_UTF8, 0, rq->path, -1, w, 1024) > 0) {
        // Fichier EN LIGNE SEULEMENT (cloud) : lire son contenu le telecharge. On ne prend
        // que ce que le cache de vignettes de Windows a deja -- sinon, l'icone du type.
        DWORD fa = GetFileAttributesW(w);
        int online_only = (fa != INVALID_FILE_ATTRIBUTES && (fa & (0x00400000u | 0x00001000u)));
        // TGA : Windows n'a pas de decodeur pour ce format ; c'est le notre qui le lit.
        if (!online_only && tga_has_ext(rq->path)) tga = tga_load_file(w, &tga_w, &tga_h);
        IShellItem *si = NULL;
        if (!tga && SUCCEEDED(SHCreateItemFromParsingName(w, NULL, &s_IID_IShellItem, (void **)&si)) && si) {
            IShellItemImageFactory *fac = NULL;
            if (SUCCEEDED(IShellItem_QueryInterface(si, &s_IID_IShellItemImageFactory, (void **)&fac)) && fac) {
                SIZE sz = { rq->cell, rq->cell };
                SIIGBF extra = online_only ? SIIGBF_INCACHEONLY : 0;
                // THUMBNAILONLY : une vignette du CONTENU, sinon echec (on garde l'icone).
                // BIGGERSIZEOK : le cache peut rendre plus grand, on reduira nous-memes. Le
                // shell sert alors une taille STANDARD de son cache plutot que d'en fabriquer
                // une sur mesure a nos dimensions.
                if (FAILED(IShellItemImageFactory_GetImage(fac, sz,
                               SIIGBF_THUMBNAILONLY | SIIGBF_BIGGERSIZEOK | extra, &hbm)))
                    hbm = NULL;
                IShellItemImageFactory_Release(fac);
            }
            IShellItem_Release(si);
        }
    }

    ThRes *r = (ThRes *)calloc(1, sizeof(ThRes));
    if (!r) { if (hbm) DeleteObject(hbm); free(tga); return NULL; }
    r->key = rq->key;
    r->cell = rq->cell;
    const int cell = rq->cell;

    if (tga) th_fit(r, tga, tga_w, tga_h, cell);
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
                if (got) th_fit(r, src, sw, sh, cell);
                else free(src);
            }
        }
        DeleteObject(hbm);
    }
    return r;
}

// --- Chien de garde de l'extraction ---------------------------------------------------------
// `IShellItemImageFactory::GetImage` n'est PAS annulable : une fois l'appel parti chez un
// fournisseur de miniatures tiers, rien ne permet de le rappeler. Un fournisseur qui part en
// vrille -- video corrompue, codec douteux, fichier sur un partage devenu injoignable -- fige
// donc DEFINITIVEMENT le thread qui l'a appele. Avec un seul thread, c'est toute la
// fonctionnalite qui s'eteint en silence pour le reste de la session, sans le moindre signe.
//
// D'ou la separation en deux roles : un REPARTITEUR, qui vide la file et garde la main coute
// que coute, et un EXTRACTEUR, qui a le droit d'etre perdu. Passe le delai, le repartiteur
// ABANDONNE l'extracteur et en repart un neuf.
//
// Abandonner, pas tuer : `TerminateThread` laisserait pris les verrous que le shell detient a
// cet instant -- y compris des verrous PARTAGES avec les autres applications de la session.
// On soigne une miniature manquante en cassant les miniatures de tout le monde. Le thread
// abandonne est donc simplement oublie ; s'il finit par revenir, il se libere tout seul.
//
// Le cout n'est paye qu'a l'echec : en marche normale, le meme extracteur sert toutes les
// requetes et le repartiteur ne fait qu'attendre son evenement.
#define TH_TIMEOUT_MS   4000   // large : une vraie miniature de video sur disque lent tient dedans
#define TH_ABANDON_MAX  8      // au-dela, la chaine de miniatures de la machine est malade

typedef struct ExtCtx {
    HANDLE        go;      // repartiteur -> extracteur : "voici du travail"
    HANDLE        done;    // extracteur -> repartiteur : "resultat pose"
    ThReq         req;     // ecrite AVANT SetEvent(go)
    ThRes        *out;     // posee AVANT la bascule de `state`
    volatile LONG state;   // 0 en cours | 1 l'extracteur a gagne | 2 le repartiteur a renonce
} ExtCtx;

static DWORD WINAPI th_extract_thread(LPVOID arg) {
    ExtCtx *c = (ExtCtx *)arg;
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    for (;;) {
        WaitForSingleObject(c->go, INFINITE);
        c->out = th_extract_one(&c->req);
        // Bascule ATOMIQUE : elle designe lequel des deux threads possede le resultat. Si le
        // repartiteur a deja renonce (state == 2), plus personne ne viendra lire `out` -- c'est
        // a nous de le jeter, et ce contexte ne resservira plus.
        if (InterlockedCompareExchange(&c->state, 1, 0) != 0) {
            if (c->out) { free(c->out->px); free(c->out); }
            break;
        }
        SetEvent(c->done);
    }
    CoUninitialize();
    CloseHandle(c->go);
    CloseHandle(c->done);
    free(c);
    return 0;
}

static ExtCtx *th_ctx_new(void) {
    ExtCtx *c = (ExtCtx *)calloc(1, sizeof(ExtCtx));
    if (!c) return NULL;
    c->go   = CreateEventW(NULL, FALSE, FALSE, NULL);   // auto-reset : un reveil = un travail
    c->done = CreateEventW(NULL, FALSE, FALSE, NULL);
    HANDLE t = (c->go && c->done) ? CreateThread(NULL, 0, th_extract_thread, c, 0, NULL) : NULL;
    if (!t) {
        if (c->go) CloseHandle(c->go);
        if (c->done) CloseHandle(c->done);
        free(c);
        return NULL;
    }
    CloseHandle(t);
    return c;
}

// --- Repartiteur : vide la file, surveille l'extracteur, publie les resultats ---------------
static DWORD WINAPI th_worker(LPVOID arg) {
    (void)arg;
    ExtCtx *ext = th_ctx_new();
    int abandons = 0;
    for (;;) {
        AcquireSRWLockExclusive(&g_lock);
        while (g_req_head == g_req_tail)
            SleepConditionVariableSRW(&g_cv, &g_lock, INFINITE, 0);
        ThReq rq = g_req[g_req_head % TH_MAX];
        g_req_head++;
        ReleaseSRWLockExclusive(&g_lock);

        ThRes *r = NULL;
        if (ext) {
            ext->req   = rq;
            ext->out   = NULL;
            ext->state = 0;
            SetEvent(ext->go);
            if (WaitForSingleObject(ext->done, TH_TIMEOUT_MS) == WAIT_OBJECT_0) {
                r = ext->out;
            } else if (InterlockedCompareExchange(&ext->state, 2, 0) == 0) {
                LOG("thumbs: extraction abandonnee apres %d ms -- \"%s\"", TH_TIMEOUT_MS, rq.path);
                ext = NULL;
                if (++abandons < TH_ABANDON_MAX) ext = th_ctx_new();
                if (!ext) LOG("thumbs: extraction DESACTIVEE pour la session (%d abandon(s))", abandons);
            } else {
                // L'extracteur a fini pile pendant qu'on renoncait : il a gagne la bascule,
                // donc il a signale (ou va signaler) `done`. Le resultat est bon a prendre.
                WaitForSingleObject(ext->done, INFINITE);
                r = ext->out;
            }
        }

        // Pas d'extracteur, abandon, ou allocation ratee : on repond quand meme, NEGATIVEMENT.
        // Le silence serait pire -- l'entree resterait "extraction en cours" a jamais, la ligne
        // ne retomberait jamais sur son icone generique et la vue redemanderait a chaque frame.
        // Un fichier ainsi marque garde son icone jusqu'a ce que F5 invalide le dossier.
        if (!r) {
            r = (ThRes *)calloc(1, sizeof(ThRes));
            if (!r) continue;
            r->key = rq.key;
            r->cell = rq.cell;
        }

        AcquireSRWLockExclusive(&g_lock);
        r->next = g_res; g_res = r;
        ReleaseSRWLockExclusive(&g_lock);
        if (g_notify_hwnd) PostMessageW(g_notify_hwnd, g_notify_msg, 0, 0);
    }
}

// Libere la cellule d'atlas d'une entree (si elle en a une) et la remet a l'etat libre.
static void th_entry_free(int ei) {
    if (g_te[ei].slot >= 0 && g_te[ei].slot < g_slots && g_slot_owner[g_te[ei].slot] == ei)
        g_slot_owner[g_te[ei].slot] = -1;
    memset(&g_te[ei], 0, sizeof(g_te[ei]));
    g_te[ei].slot = -1;
}

// Attribue une cellule d'atlas a l'entree `ei` : libre d'abord, sinon eviction LRU parmi
// les cellules non utilisees CETTE frame. -1 si tout l'atlas est visible a l'ecran.
static int th_slot_alloc(int ei) {
    for (int s = 0; s < g_slots; s++)
        if (g_slot_owner[s] < 0) { g_slot_owner[s] = (short)ei; return s; }
    int best = -1; unsigned best_use = 0xFFFFFFFFu;
    for (int s = 0; s < g_slots; s++) {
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
    for (int s = 0; s < TH_SLOTS_MAX; s++) g_slot_owner[s] = -1;
    for (int i = 0; i < TH_MAX; i++) g_te[i].slot = -1;
    g_tex = renderer_texture_create(g_atlas, g_atlas, RTEX_BGRA_MIPS);
    HANDLE t = CreateThread(NULL, 0, th_worker, NULL, 0, NULL);
    if (t) CloseHandle(t);
    // Pas de fil : pas de miniatures (les icones restent). Sans cela, chaque demande restait
    // "en cours" pour toujours et la table finissait pleine.
    else if (g_tex) { renderer_texture_destroy(g_tex); g_tex = 0; }
}

unsigned int thumbs_atlas_tex(void) { return g_tex; }

void thumbs_need(float px) {
    int p = (int)(px + 0.5f);
    if (p > g_need_acc) g_need_acc = p;
}

// Recree l'atlas a la taille de cellule `cell`. Toutes les vignettes sont oubliees : elles
// reviennent du cache du shell a la frame suivante. Les resultats encore en vol, faits pour
// l'ancienne taille, seront jetes a l'arrivee (cf. thumbs_pump).
static void th_rebuild(int cell) {
    unsigned int old = g_tex;
    for (int i = 0; i < TH_MAX; i++) { memset(&g_te[i], 0, sizeof(g_te[i])); g_te[i].slot = -1; }
    for (int s = 0; s < TH_SLOTS_MAX; s++) g_slot_owner[s] = -1;
    g_cell  = cell;
    g_atlas = (cell == TH_CELL_L) ? TH_ATLAS_L : TH_ATLAS_S;
    g_cols  = g_atlas / g_cell;
    g_slots = g_cols * g_cols;
    g_tex = renderer_texture_create(g_atlas, g_atlas, RTEX_BGRA_MIPS);
    if (!g_tex && cell != TH_CELL_S) {   // pas de place pour la grande : on garde la petite
        g_cell = TH_CELL_S; g_atlas = TH_ATLAS_S; g_cols = g_atlas / g_cell; g_slots = g_cols * g_cols;
        g_tex = renderer_texture_create(g_atlas, g_atlas, RTEX_BGRA_MIPS);
    }
    renderer_set_thumbs(g_tex);
    if (old) renderer_texture_destroy(old);
    LOG("thumbs: atlas %d px, cellules de %d px", g_atlas, g_cell);
}

void thumbs_pump(void) {
    g_frame++;
    // Taille des cellules d'apres les grilles de la frame precedente. Aucune grille (vue
    // Details, Cascade...) : on ne change rien, pour ne pas tout re-extraire a chaque aller-retour.
    {
        int need = g_need_acc;
        g_need_acc = 0;
        if (g_tex && g_notify_hwnd) {
            if (need > TH_CELL_S && g_cell != TH_CELL_L)                    th_rebuild(TH_CELL_L);
            else if (need > 0 && need < TH_SHRINK_BELOW && g_cell != TH_CELL_S) th_rebuild(TH_CELL_S);
        }
    }
    ThRes *lst;
    AcquireSRWLockExclusive(&g_lock);
    lst = g_res; g_res = NULL;
    ReleaseSRWLockExclusive(&g_lock);

    int uploaded = 0;
    while (lst) {
        ThRes *r = lst; lst = r->next;
        ThumbEntry *e = NULL;
        // Faite pour l'ANCIENNE taille d'atlas : la demande refaite depuis apportera la bonne.
        if (r->cell == g_cell)
            for (int i = 0; i < TH_MAX; i++)
                if (g_te[i].state == 1 && g_te[i].key == r->key) { e = &g_te[i]; break; }
        if (e) {
            if (r->px && g_tex) {
                int slot = th_slot_alloc((int)(e - g_te));
                if (slot >= 0) {
                    int cx = (slot % g_cols) * g_cell, cy = (slot / g_cols) * g_cell;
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
            float px0 = (float)((e->slot % g_cols) * g_cell);
            float py0 = (float)((e->slot / g_cols) * g_cell);
            *u0 = px0 / (float)g_atlas;
            *v0 = py0 / (float)g_atlas;
            *u1 = (px0 + (float)e->w) / (float)g_atlas;
            *v1 = (py0 + (float)e->h) / (float)g_atlas;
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
        q->cell = g_cell;
        g_req_tail++;
        WakeConditionVariable(&g_cv);
    } else {
        e->state = 0;   // file pleine : re-tentera a une prochaine frame
    }
    ReleaseSRWLockExclusive(&g_lock);
    return 0;
}

void thumbs_invalidate_file(const char *path) {
    if (!path || !path[0]) return;
    unsigned long long key = th_hash(path, NULL);
    for (int i = 0; i < TH_MAX; i++)
        if (g_te[i].state != 0 && g_te[i].key == key) { th_entry_free(i); return; }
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
    for (int s = 0; s < TH_SLOTS_MAX; s++) g_slot_owner[s] = -1;
    g_tex = renderer_texture_create(g_atlas, g_atlas, RTEX_BGRA_MIPS);
    // Les resultats du worker encore en vol referencent des entrees remises a zero : le
    // pump ne leur trouvera pas de demandeur (state != 1) et les jettera proprement.
}
