#include "icons.h"
#include "renderer.h"    // textures via l'API du renderer (plus aucun appel GL direct ici)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>    // SHGetFileInfoW, SHFILEINFOW, SHGFI_*
#include <shlobj.h>      // SHGetSpecialFolderLocation, CSIDL_DRIVES (icone native "Ce PC")
#include <commctrl.h>    // ILD_TRANSPARENT, IMAGEINFO... (requis AVANT commoncontrols.h)
#include <commoncontrols.h>  // IImageList, SHGetImageList, SHIL_*
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "comctl32.lib")

// GUID de IImageList (evite de dependre de uuid.lib).
static const GUID IID_IImageList_local =
    { 0x46EB5926, 0x582E, 0x4017, { 0x9F, 0xDF, 0xE8, 0x99, 0x8D, 0xAA, 0x09, 0x50 } };

// ATLAS A DEUX RESOLUTIONS dans une seule texture (le renderer n'a qu'une unite d'icones) :
//   - REGION GRANDE (haut) : icones "jumbo" 256 px reduites a g_lg px (vignettes nettes en grand) ;
//   - REGION PETITE (bas)  : icones NATIVES 16 px (Windows en dessine une dediee, lisible :
//                            "PDF" reste lisible en 16-24 px ; un downscale du 256 ne le ferait pas).
// icons_get(..., want_big) choisit la bonne version selon la taille d'affichage. Mipmaps actifs
// pour que les grandes vignettes restent propres aux tailles intermediaires.
#define ATLAS_W   2048
#define ATLAS_H   2048
#define CELL_LGMAX 192         // cote max d'une grande cellule
#define LG_ROWS    8           // lignes reservees a la region GRANDE (le reste = petites)

static unsigned int g_tex;   // handle de texture du renderer (atlas BGRA mipmappe)
static int    g_src;           // cote des icones sources jumbo (256 ou repli)
static int    g_lg;            // cote d'une grande cellule (<= CELL_LGMAX)
static int    g_sm;            // cote d'une petite cellule (= petite icone native, ~16)
static int    g_disp;          // taille d'affichage par defaut (= g_sm) -> icons_size()
static int    g_cols_lg, g_cols_sm;
static int    g_lg_region_h;   // hauteur de la region GRANDE (debut de la region petite)
static int    g_max_lg;        // nb max de grandes cellules
static int    g_next_lg, g_next_sm;
static IImageList *g_himl;     // image-list jumbo
static int    g_mips_dirty;    // des cellules attendent une regeneration des mips
static float  g_dpi = 1.0f;     // echelle memorisee : icons_reset_gpu doit rebatir a la MEME taille

typedef struct { char key[24]; int sm, lg; } Entry;   // sm/lg = index de cellule (-1 = absent)
#define MAX_TYPES 96
static Entry g_cache[MAX_TYPES];
static int   g_cache_n;

// Cache des icones PAR FICHIER (exe/lnk/ico... : chaque fichier a sa propre icone embarquee,
// donc on ne peut pas mutualiser par extension). Cle = hash du chemin (insensible a la casse).
typedef struct {
    unsigned long long hash;      // hash du chemin complet (cle)
    unsigned long long dirhash;   // hash du dossier PARENT (invalidation par le watcher)
    int sm, lg;
    int perfile;                  // 1 = icone par-fichier (exe/lnk/ico) : invalidable ;
                                  // 0 = entree d'icons_get_path (lecteurs/dossiers stables)
} FileIcon;
#define FICACHE_MAX 512
static FileIcon g_ficache[FICACHE_MAX];
static int      g_ficache_n;

void icons_init(float dpi_scale) {
    // GetSystemMetrics repond pour le DPI SYSTEME. Sur une application consciente du DPI par
    // moniteur, il renvoie donc 16 sur un ecran a 200 % pendant que tout le reste double : les
    // icones se retrouvent deux fois trop petites a cote du texte. On applique l'echelle nous-
    // memes plutot que de faire confiance a une valeur qui decrit un autre ecran.
    //
    // Agrandir la cellule ne coute AUCUNE qualite : la source est un image-list JUMBO (256 px)
    // reduit a la taille voulue. On paie seulement de la place d'atlas, dont la geometrie se
    // recalcule plus bas a partir de g_sm.
    if (dpi_scale > 0.0f) g_dpi = dpi_scale;
    int base = GetSystemMetrics(SM_CXSMICON); if (base <= 0) base = 16;
    base = (int)((float)base * g_dpi + 0.5f);
    g_disp = base;
    g_sm   = g_disp;

    g_himl = NULL;
    int shil = SHIL_JUMBO;
    if (SHGetImageList(SHIL_JUMBO, &IID_IImageList_local, (void **)&g_himl) != S_OK) {
        if (SHGetImageList(SHIL_EXTRALARGE, &IID_IImageList_local, (void **)&g_himl) == S_OK) shil = SHIL_EXTRALARGE;
        else g_himl = NULL;
    }
    if (g_himl) {
        int cx = (shil == SHIL_JUMBO) ? 256 : 48, cy = cx;
        g_himl->lpVtbl->GetIconSize(g_himl, &cx, &cy);
        g_src = cx > 0 ? cx : ((shil == SHIL_JUMBO) ? 256 : 48);
    } else {
        g_src = GetSystemMetrics(SM_CXICON); if (g_src <= 0) g_src = 32;
    }
    g_lg = g_src < CELL_LGMAX ? g_src : CELL_LGMAX;

    g_cols_lg = ATLAS_W / g_lg;
    g_cols_sm = ATLAS_W / g_sm;
    g_lg_region_h = g_lg * LG_ROWS;                 // region grande en haut
    if (g_lg_region_h > ATLAS_H - g_sm) g_lg_region_h = ATLAS_H - g_sm;
    g_max_lg  = g_cols_lg * (g_lg_region_h / g_lg);
    g_next_lg = 0; g_next_sm = 0; g_cache_n = 0;

    g_mips_dirty = 0;   // nouvelle texture : plus rien en attente
    g_tex = renderer_texture_create(ATLAS_W, ATLAS_H, RTEX_BGRA_MIPS);
}

unsigned int icons_atlas_tex(void) { return g_tex; }
int icons_size(void) { return g_disp; }

// Extrait les pixels BGRA (alpha non-premultiplie) d'un HICON de cote `sz` dans `out`.
static int icon_to_bgra(HICON hic, unsigned char *out, int sz) {
    ICONINFO ii;
    if (!GetIconInfo(hic, &ii)) return 0;
    HDC dc = CreateCompatibleDC(NULL);
    BITMAPINFO bi = {0};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = sz; bi.bmiHeader.biHeight = -sz;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    int ok = GetDIBits(dc, ii.hbmColor, 0, sz, out, &bi, DIB_RGB_COLORS) != 0;
    int has_alpha = 0;
    for (int i = 0; i < sz * sz && !has_alpha; i++) if (out[i * 4 + 3] != 0) has_alpha = 1;
    if (!has_alpha) {
        unsigned char *mask = (unsigned char *)malloc((size_t)sz * sz * 4);
        if (mask) {
            GetDIBits(dc, ii.hbmMask, 0, sz, mask, &bi, DIB_RGB_COLORS);
            for (int i = 0; i < sz * sz; i++) out[i * 4 + 3] = (mask[i * 4] != 0) ? 0 : 255;
            free(mask);
        } else for (int i = 0; i < sz * sz; i++) out[i * 4 + 3] = 255;
    }
    DeleteDC(dc);
    if (ii.hbmColor) DeleteObject(ii.hbmColor);
    if (ii.hbmMask)  DeleteObject(ii.hbmMask);
    return ok;
}

// Reduit src (sw*sw) -> dst (dw*dw) par moyenne de boite alpha-correcte (identite si egal).
static void downscale_bgra(const unsigned char *src, int sw, unsigned char *dst, int dw) {
    for (int dy = 0; dy < dw; dy++) {
        int y0 = dy * sw / dw, y1 = (dy + 1) * sw / dw; if (y1 <= y0) y1 = y0 + 1; if (y1 > sw) y1 = sw;
        for (int dx = 0; dx < dw; dx++) {
            int x0 = dx * sw / dw, x1 = (dx + 1) * sw / dw; if (x1 <= x0) x1 = x0 + 1; if (x1 > sw) x1 = sw;
            long sa = 0, sr = 0, sg = 0, sb = 0; int cnt = 0;
            for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) {
                const unsigned char *p = src + ((size_t)y * sw + x) * 4;
                int a = p[3]; sa += a; sr += (long)p[2] * a; sg += (long)p[1] * a; sb += (long)p[0] * a; cnt++;
            }
            unsigned char *d = dst + ((size_t)dy * dw + dx) * 4;
            d[3] = cnt ? (unsigned char)(sa / cnt) : 0;
            if (sa > 0) { d[2] = (unsigned char)(sr / sa); d[1] = (unsigned char)(sg / sa); d[0] = (unsigned char)(sb / sa); }
            else        d[0] = d[1] = d[2] = 0;
        }
    }
}

// Regenerer la chaine de mips coute une passe complete sur 2048x2048. Le faire a CHAQUE
// cellule rendait ce cout proportionnel au nombre d'icones posees : au demarrage la barre
// laterale en pose une dizaine d'un coup, soit autant de passes entieres pour un resultat
// identique a une seule. On marque ici, icons_pump regenere une fois par frame.
static void upload_cell(int cx, int cy, int cell, const unsigned char *px) {
    renderer_texture_update(g_tex, cx, cy, cell, cell, px);
    g_mips_dirty = 1;
}

void icons_pump(void) {
    if (!g_mips_dirty) return;
    g_mips_dirty = 0;
    renderer_texture_gen_mips(g_tex);   // sans mips a jour, une grande cellule "s'efface" en petit
}

// Decode un HICON dans une petite cellule de l'atlas -> index, ou -1. Ne DETRUIT PAS l'icone :
// l'appelant sait d'ou elle vient et si elle lui appartient.
static int store_small_from_icon(HICON hic, int src) {
    if (!hic || src <= 0) return -1;
    int idx = -1;
    unsigned char *buf = (unsigned char *)malloc((size_t)src * src * 4);
    unsigned char *dst = (src == g_sm) ? buf
                       : (unsigned char *)malloc((size_t)g_sm * g_sm * 4);
    if (buf && dst) {
        memset(buf, 0, (size_t)src * src * 4);
        if (icon_to_bgra(hic, buf, src)) {
            if (dst != buf) downscale_bgra(buf, src, dst, g_sm);
            idx = g_next_sm++;
            int cx = (idx % g_cols_sm) * g_sm;
            int cy = g_lg_region_h + (idx / g_cols_sm) * g_sm;
            if (cy + g_sm <= ATLAS_H) upload_cell(cx, cy, g_sm, dst); else idx = -1;
        }
    }
    if (dst != buf) free(dst);
    free(buf);
    return idx;
}

// Petite icone d'un chemin (fictif ou reel) -> index de petite cellule, ou -1.
//
// La cellule fait g_sm de cote, qui suit le DPI. A 96 ppp elle vaut 16 et l'icone SMALL du shell
// tombe pile. Au-dela, cette icone reste de 16 px et n'occuperait qu'un COIN de la cellule --
// symptome trompeur : l'icone parait simplement petite, alors que la cellule, elle, a bien
// grandi. On repasse donc par la source jumbo reduite, comme le fait deja le chemin des grandes
// icones ; a defaut par l'icone LARGE (32 px). Reduire coute moins qu'agrandir : on part
// toujours d'une source au moins aussi grande que la cible.
static int store_small(const wchar_t *path, DWORD attr, UINT flags) {
    HICON hic = NULL;
    int   src = 0;                       // cote de la source a decoder
    if (g_sm > 16 && g_himl) {
        SHFILEINFOW sfi = {0};
        if (SHGetFileInfoW(path, attr, &sfi, sizeof(sfi), flags | SHGFI_SYSICONINDEX))
            g_himl->lpVtbl->GetIcon(g_himl, sfi.iIcon, ILD_TRANSPARENT, &hic);
        if (hic) src = g_src;
    }
    if (!hic) {
        SHFILEINFOW sfi = {0};
        UINT want = (g_sm > 16) ? SHGFI_LARGEICON : SHGFI_SMALLICON;
        if (!SHGetFileInfoW(path, attr, &sfi, sizeof(sfi), flags | SHGFI_ICON | want) || !sfi.hIcon)
            return -1;
        hic = sfi.hIcon;
        src = (g_sm > 16) ? GetSystemMetrics(SM_CXICON) : 16;
        if (src <= 0) src = (g_sm > 16) ? 32 : 16;
    }

    int idx = store_small_from_icon(hic, src);
    DestroyIcon(hic);
    return idx;
}

// Grande icone JUMBO d'un chemin -> index de grande cellule, ou -1.
static int store_large(const wchar_t *path, DWORD attr, UINT flags) {
    if (g_next_lg >= g_max_lg) return -1;
    HICON hic = NULL;
    if (g_himl) {
        SHFILEINFOW sfi = {0};
        if (SHGetFileInfoW(path, attr, &sfi, sizeof(sfi), flags | SHGFI_SYSICONINDEX))
            g_himl->lpVtbl->GetIcon(g_himl, sfi.iIcon, ILD_TRANSPARENT, &hic);
    }
    if (!hic) {
        SHFILEINFOW sfi = {0};
        if (SHGetFileInfoW(path, attr, &sfi, sizeof(sfi), flags | SHGFI_ICON | SHGFI_LARGEICON) && sfi.hIcon)
            hic = sfi.hIcon;
    }
    if (!hic) return -1;
    int idx = -1;
    unsigned char *big = (unsigned char *)malloc((size_t)g_src * g_src * 4);
    unsigned char *dst = (unsigned char *)malloc((size_t)g_lg  * g_lg  * 4);
    if (big && dst) {
        memset(big, 0, (size_t)g_src * g_src * 4);
        if (icon_to_bgra(hic, big, g_src)) {
            downscale_bgra(big, g_src, dst, g_lg);
            idx = g_next_lg++;
            int cx = (idx % g_cols_lg) * g_lg;
            int cy = (idx / g_cols_lg) * g_lg;
            upload_cell(cx, cy, g_lg, dst);
        }
    }
    free(big); free(dst);
    DestroyIcon(hic);
    return idx;
}

static Entry *lookup_or_fetch(const char *key, const wchar_t *fake, DWORD attr) {
    for (int i = 0; i < g_cache_n; i++)
        if (strcmp(g_cache[i].key, key) == 0) return &g_cache[i];
    if (g_cache_n >= MAX_TYPES) return NULL;
    Entry *e = &g_cache[g_cache_n++];
    snprintf(e->key, sizeof(e->key), "%s", key);
    e->sm = store_small(fake, attr, SHGFI_USEFILEATTRIBUTES);
    e->lg = store_large(fake, attr, SHGFI_USEFILEATTRIBUTES);
    return e;
}

static void sm_uv(int idx, float *u0, float *v0, float *u1, float *v1) {
    int cx = (idx % g_cols_sm) * g_sm, cy = g_lg_region_h + (idx / g_cols_sm) * g_sm;
    *u0 = (float)cx / ATLAS_W; *v0 = (float)cy / ATLAS_H;
    *u1 = (float)(cx + g_sm) / ATLAS_W; *v1 = (float)(cy + g_sm) / ATLAS_H;
}
static void lg_uv(int idx, float *u0, float *v0, float *u1, float *v1) {
    int cx = (idx % g_cols_lg) * g_lg, cy = (idx / g_cols_lg) * g_lg;
    *u0 = (float)cx / ATLAS_W; *v0 = (float)cy / ATLAS_H;
    *u1 = (float)(cx + g_lg) / ATLAS_W; *v1 = (float)(cy + g_lg) / ATLAS_H;
}
static void entry_uv(const Entry *e, int want_big, float *u0, float *v0, float *u1, float *v1) {
    int sm = e ? e->sm : -1, lg = e ? e->lg : -1;
    if (want_big) { if (lg >= 0) { lg_uv(lg, u0, v0, u1, v1); return; } if (sm >= 0) { sm_uv(sm, u0, v0, u1, v1); return; } }
    else          { if (sm >= 0) { sm_uv(sm, u0, v0, u1, v1); return; } if (lg >= 0) { lg_uv(lg, u0, v0, u1, v1); return; } }
    *u0 = *v0 = *u1 = *v1 = 0.0f;   // rien (cellule 0,0 vide)
}

// Ajoute un HBITMAP arbitraire (ex: icone d'une entree de menu shell) dans la region PETITE
// de l'atlas et renvoie ses UV. 1 si succes. (Chaque appel consomme une cellule -- usage menu.)
// Cache des icones de MENU, indexe par verbe du shell. Vide par icons_reset_gpu (les UV
// deviennent caduques quand l'atlas est recree).
typedef struct MenuIcoEntry { char key[64]; float u0, v0, u1, v1; } MenuIcoEntry;
static MenuIcoEntry g_menu_ico[96];
static int          g_menu_ico_n = 0;

void icons_menu_cache_clear(void) { g_menu_ico_n = 0; }

// Ajoute un HICON (icone d'un verbe shell lue dans le registre) dans l'atlas.
int icons_add_hicon(void *hicon, float *u0, float *v0, float *u1, float *v1) {
    *u0 = *v0 = *u1 = *v1 = 0.0f;
    HICON hic = (HICON)hicon;
    if (!hic) return 0;
    unsigned char *cell = (unsigned char *)calloc((size_t)g_sm * g_sm, 4);
    if (!cell) return 0;
    if (!icon_to_bgra(hic, cell, g_sm)) { free(cell); return 0; }
    int idx = g_next_sm;
    int cx = (idx % g_cols_sm) * g_sm, cy = g_lg_region_h + (idx / g_cols_sm) * g_sm;
    if (cy + g_sm > ATLAS_H) { free(cell); return 0; }
    g_next_sm++;
    upload_cell(cx, cy, g_sm, cell);
    free(cell);
    sm_uv(idx, u0, v0, u1, v1);
    return 1;
}

int icons_add_hicon_keyed(const char *key, void *hicon, float *u0, float *v0, float *u1, float *v1) {
    if (key && key[0])
        for (int i = 0; i < g_menu_ico_n; i++)
            if (strcmp(g_menu_ico[i].key, key) == 0) {
                *u0 = g_menu_ico[i].u0; *v0 = g_menu_ico[i].v0;
                *u1 = g_menu_ico[i].u1; *v1 = g_menu_ico[i].v1;
                return 1;
            }
    if (!icons_add_hicon(hicon, u0, v0, u1, v1)) return 0;
    if (key && key[0] && g_menu_ico_n < (int)(sizeof(g_menu_ico) / sizeof(g_menu_ico[0]))) {
        MenuIcoEntry *e = &g_menu_ico[g_menu_ico_n++];
        snprintf(e->key, sizeof(e->key), "%s", key);
        e->u0 = *u0; e->v0 = *v0; e->u1 = *u1; e->v1 = *v1;
    }
    return 1;
}

int icons_add_bitmap_keyed(const char *key, void *hbitmap, float *u0, float *v0, float *u1, float *v1) {
    if (!key || !key[0]) return hbitmap ? icons_add_bitmap(hbitmap, u0, v0, u1, v1) : 0;
    // Le cache est consulte AVANT de regarder hbitmap : les extensions shell ne renseignent pas
    // toujours leur hbmpItem (course a l'initialisation de leur DLL), et l'entree se retrouvait
    // sans icone une fois sur deux. Une icone obtenue une fois ne se reperd donc plus.
    for (int i = 0; i < g_menu_ico_n; i++)
        if (strcmp(g_menu_ico[i].key, key) == 0) {
            *u0 = g_menu_ico[i].u0; *v0 = g_menu_ico[i].v0;
            *u1 = g_menu_ico[i].u1; *v1 = g_menu_ico[i].v1;
            return 1;
        }
    if (!hbitmap) return 0;
    if (!icons_add_bitmap(hbitmap, u0, v0, u1, v1)) return 0;
    if (g_menu_ico_n < (int)(sizeof(g_menu_ico) / sizeof(g_menu_ico[0]))) {
        MenuIcoEntry *e = &g_menu_ico[g_menu_ico_n++];
        snprintf(e->key, sizeof(e->key), "%s", key);
        e->u0 = *u0; e->v0 = *v0; e->u1 = *u1; e->v1 = *v1;
    }
    return 1;
}

int icons_add_bitmap(void *hbitmap, float *u0, float *v0, float *u1, float *v1) {
    *u0 = *v0 = *u1 = *v1 = 0.0f;
    HBITMAP hb = (HBITMAP)hbitmap;
    if (!hb) return 0;
    BITMAP bm;
    if (!GetObject(hb, sizeof(bm), &bm) || bm.bmWidth <= 0 || bm.bmHeight <= 0) return 0;
    int sw = bm.bmWidth, sh = bm.bmHeight;

    HDC dc = CreateCompatibleDC(NULL);
    if (!dc) return 0;
    BITMAPINFO bi = {0};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = sw; bi.bmiHeader.biHeight = -sh;   // top-down
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    unsigned char *src = (unsigned char *)malloc((size_t)sw * sh * 4);
    if (!src) { DeleteDC(dc); return 0; }
    int ok = GetDIBits(dc, hb, 0, sh, src, &bi, DIB_RGB_COLORS) != 0;
    DeleteDC(dc);
    if (!ok) { free(src); return 0; }

    int has_alpha = 0;
    for (int i = 0; i < sw * sh && !has_alpha; i++) if (src[i * 4 + 3] != 0) has_alpha = 1;
    if (!has_alpha) for (int i = 0; i < sw * sh; i++) src[i * 4 + 3] = 255;

    unsigned char *cell = (unsigned char *)calloc((size_t)g_sm * g_sm, 4);
    if (!cell) { free(src); return 0; }
    if (sw == sh) {
        downscale_bgra(src, sw, cell, g_sm);
    } else {   // recadre dans un carre centre, puis reduit
        int side = sw > sh ? sw : sh;
        unsigned char *sq = (unsigned char *)calloc((size_t)side * side, 4);
        if (sq) {
            int ox = (side - sw) / 2, oy = (side - sh) / 2;
            for (int y = 0; y < sh; y++)
                memcpy(sq + (((size_t)(y + oy) * side + ox) * 4), src + ((size_t)y * sw * 4), (size_t)sw * 4);
            downscale_bgra(sq, side, cell, g_sm);
            free(sq);
        }
    }
    free(src);

    int idx = g_next_sm;
    int cx = (idx % g_cols_sm) * g_sm, cy = g_lg_region_h + (idx / g_cols_sm) * g_sm;
    if (cy + g_sm > ATLAS_H) { free(cell); return 0; }   // atlas plein -> pas d'icone
    g_next_sm++;
    upload_cell(cx, cy, g_sm, cell);
    free(cell);
    sm_uv(idx, u0, v0, u1, v1);
    return 1;
}

void icons_get(const char *name, int is_dir, int want_big, float *u0, float *v0, float *u1, float *v1) {
    Entry *e;
    if (is_dir) {
        e = lookup_or_fetch("\\dir", L"folder", FILE_ATTRIBUTE_DIRECTORY);
    } else {
        const char *dot = strrchr(name, '.');
        if (dot && dot[1]) {
            char key[24]; snprintf(key, sizeof(key), "%s", dot);
            for (char *c = key; *c; c++) if (*c >= 'A' && *c <= 'Z') *c += 32;
            wchar_t fake[32]; fake[0] = L'x';
            if (MultiByteToWideChar(CP_UTF8, 0, key, -1, fake + 1, 30) <= 0) fake[1] = 0;
            e = lookup_or_fetch(key, fake, FILE_ATTRIBUTE_NORMAL);
        } else {
            e = lookup_or_fetch("\\file", L"file", FILE_ATTRIBUTE_NORMAL);
        }
    }
    entry_uv(e, want_big, u0, v0, u1, v1);
}

// Hash FNV-1a 64 bits d'un chemin, insensible a la casse (les chemins Windows le sont).
static unsigned long long hash_path(const char *s) {
    unsigned long long h = 1469598103934665603ULL;
    for (; *s; s++) {
        char c = (*s >= 'A' && *s <= 'Z') ? (char)(*s + 32) : *s;
        h ^= (unsigned char)c; h *= 1099511628211ULL;
    }
    return h;
}
// Hash (FNV, casse ignoree) du dossier PARENT de `path` : tout jusqu'au dernier '\\' exclu.
static unsigned long long hash_dir_of(const char *path) {
    const char *bs = strrchr(path, '\\');
    if (!bs) return 0;
    unsigned long long h = 1469598103934665603ULL;
    for (const char *s = path; s < bs; s++) {
        char c = (*s >= 'A' && *s <= 'Z') ? (char)(*s + 32) : *s;
        h ^= (unsigned char)c; h *= 1099511628211ULL;
    }
    return h;
}

// Extension a icone PAR FICHIER (l'icone depend du fichier lui-meme, pas juste du type) ?
static int is_perfile_ext(const char *name) {
    const char *dot = strrchr(name, '.');
    if (!dot || !dot[1]) return 0;
    static const char *exts[] = { "exe", "lnk", "ico", "cur", "ani", "scr", "cpl", "msc" };
    char e[8]; int i = 0;
    for (const char *p = dot + 1; *p && i < 7; p++) e[i++] = (*p >= 'A' && *p <= 'Z') ? (char)(*p + 32) : *p;
    e[i] = 0;
    for (int k = 0; k < (int)(sizeof(exts) / sizeof(exts[0])); k++) if (strcmp(e, exts[k]) == 0) return 1;
    return 0;
}

void icons_get_file(const char *path, const char *name, int is_dir, int want_big,
                    float *u0, float *v0, float *u1, float *v1) {
    // exe/lnk/ico... : icone EMBARQUEE -> on interroge le VRAI chemin, cache par fichier.
    if (!is_dir && path && path[0] && is_perfile_ext(name)) {
        unsigned long long hsh = hash_path(path);
        FileIcon *fi = NULL;
        for (int i = 0; i < g_ficache_n; i++) if (g_ficache[i].hash == hsh) { fi = &g_ficache[i]; break; }
        if (!fi && g_ficache_n < FICACHE_MAX) {
            wchar_t w[1024];
            if (MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 1024) > 0) {
                // .lnk : FLECHE de raccourci en superposition (sinon un raccourci vers un
                // dossier a EXACTEMENT l'icone d'un dossier). L'overlay ne
                // s'applique qu'a la voie SHGFI_ICON : la petite icone (Details/Liste) l'a ;
                // la grande (grille) passe par l'image-list jumbo, qui l'ignore.
                const char *idot = strrchr(name, '.');
                UINT ovl = (idot && _stricmp(idot, ".lnk") == 0) ? SHGFI_LINKOVERLAY : 0;
                fi = &g_ficache[g_ficache_n++];
                fi->hash    = hsh;
                fi->dirhash = hash_dir_of(path);
                fi->perfile = 1;
                fi->sm = store_small(w, 0, ovl); // flags=0 : vraie icone du fichier (pas le generique du type)
                fi->lg = store_large(w, 0, ovl);
            }
        }
        if (fi && (fi->sm >= 0 || fi->lg >= 0)) {
            Entry tmp; tmp.key[0] = 0; tmp.sm = fi->sm; tmp.lg = fi->lg;
            entry_uv(&tmp, want_big, u0, v0, u1, v1);
            return;
        }
    }
    icons_get(name, is_dir, want_big, u0, v0, u1, v1);   // sinon : icone par extension
}

// Icone shell NATIVE du dossier virtuel "Ce PC" (la meme que l'Explorateur). Le chemin
// virtuel n'existe pas en texte : on passe par son PIDL (CSIDL_DRIVES) + SHGFI_PIDL.
// Une seule cellule d'atlas, resolue au premier appel (echec memorise : pas de re-tentative).
static int g_thispc_idx = -2;   // -2 = pas encore tente ; -1 = echec definitif (reset au device perdu)
void icons_get_thispc(float *u0, float *v0, float *u1, float *v1) {
    *u0 = *v0 = *u1 = *v1 = 0.0f;
    if (g_thispc_idx == -2) {
        g_thispc_idx = -1;
        LPITEMIDLIST pidl = NULL;
        if (SUCCEEDED(SHGetSpecialFolderLocation(NULL, CSIDL_DRIVES, &pidl)) && pidl) {
            g_thispc_idx = store_small((const wchar_t *)pidl, 0, SHGFI_PIDL);
            CoTaskMemFree(pidl);
        }
    }
    if (g_thispc_idx >= 0) sm_uv(g_thispc_idx, u0, v0, u1, v1);
}

// Icone STANDARD du lecteur reseau, obtenue SANS aucune I/O : SHGetStockIconInfo lit une
// ressource du systeme, il n'ouvre rien.
//
// C'est ce qui permet d'afficher une lettre reseau sans la sonder. Demander sa VRAIE icone
// passe par SHGetFileInfo, qui part interroger la machine distante -- sur le thread
// d'interface, une machine qui dort y coute son delai reseau entier, et le demarrage entier
// attend avec elle. On perd la personnalisation eventuelle du serveur ; on gagne un demarrage
// qui ne depend plus de l'etat du reseau.
void icons_get_drivenet(float *u0, float *v0, float *u1, float *v1) {
    *u0 = *v0 = *u1 = *v1 = 0.0f;
    static int idx = -2;   // -2 = jamais tente ; -1 = tente et echoue
    if (idx == -2) {
        idx = -1;
        SHSTOCKICONINFO sii;
        memset(&sii, 0, sizeof(sii));
        sii.cbSize = sizeof(sii);
        if (SUCCEEDED(SHGetStockIconInfo(SIID_DRIVENET, SHGSI_ICON | SHGSI_SMALLICON, &sii))
            && sii.hIcon) {
            int sz = GetSystemMetrics(SM_CXSMICON); if (sz <= 0) sz = 16;
            idx = store_small_from_icon(sii.hIcon, sz);
            DestroyIcon(sii.hIcon);
        }
    }
    if (idx >= 0) sm_uv(idx, u0, v0, u1, v1);
}

void icons_get_folder(float *u0, float *v0, float *u1, float *v1) {
    *u0 = *v0 = *u1 = *v1 = 0.0f;
    Entry *e = lookup_or_fetch("\x01folder", L"dossier", FILE_ATTRIBUTE_DIRECTORY);
    if (e && e->sm >= 0) sm_uv(e->sm, u0, v0, u1, v1);
}

void icons_get_path(const char *path, float *u0, float *v0, float *u1, float *v1) {
    *u0 = *v0 = *u1 = *v1 = 0.0f;
    if (!path || !path[0]) return;
    // CACHE par chemin (g_ficache) : store_small() ne deduplique pas (idx = g_next_sm++), donc
    // appele a CHAQUE frame (ex: sidebar "Recents") il alloue une nouvelle cellule a chaque fois
    // et sature l'atlas -> les icones finissent par disparaitre. On memorise donc l'index une fois.
    unsigned long long hsh = hash_path(path);
    for (int i = 0; i < g_ficache_n; i++)
        if (g_ficache[i].hash == hsh) {
            if (g_ficache[i].sm >= 0) sm_uv(g_ficache[i].sm, u0, v0, u1, v1);
            return;
        }
    int idx = -1;
    wchar_t w[1024];
    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 1024) > 0)
        idx = store_small(w, 0, 0);   // chemin reel : petite icone native (sidebar)
    if (g_ficache_n < FICACHE_MAX) {  // memorise (meme si idx<0 : evite de re-tenter en boucle)
        g_ficache[g_ficache_n].hash    = hsh;
        g_ficache[g_ficache_n].dirhash = hash_dir_of(path);
        g_ficache[g_ficache_n].perfile = 0;
        g_ficache[g_ficache_n].sm   = idx;
        g_ficache[g_ficache_n].lg   = -1;
        g_ficache_n++;
    }
    if (idx >= 0) sm_uv(idx, u0, v0, u1, v1);
}

// Le watcher a vu `dir` changer : oublie les icones PAR-FICHIER (exe/lnk/ico) de ce dossier
// -> la prochaine frame re-interroge le shell (icone a jour apres ecrasement/renommage).
// Seules les entrees `perfile` sont invalidees : les entrees d'icons_get_path (lecteurs,
// dossiers de la sidebar) sont redemandees CHAQUE frame, les invalider ferait re-allouer
// une cellule d'atlas a chaque changement disque (churn). NB : les cellules d'atlas des
// entrees retirees ne sont pas recuperees (bornees par la taille de l'atlas).
void icons_invalidate_dir(const char *dir) {
    if (!dir || !dir[0]) return;
    size_t l = strlen(dir);
    while (l > 0 && (dir[l - 1] == '\\' || dir[l - 1] == '/')) l--;   // normalise (pas de \ final)
    unsigned long long h = 1469598103934665603ULL;
    for (size_t i = 0; i < l; i++) {
        char c = (dir[i] >= 'A' && dir[i] <= 'Z') ? (char)(dir[i] + 32) : dir[i];
        h ^= (unsigned char)c; h *= 1099511628211ULL;
    }
    for (int i = 0; i < g_ficache_n; ) {
        if (g_ficache[i].perfile && g_ficache[i].dirhash == h)
            g_ficache[i] = g_ficache[--g_ficache_n];   // retrait par echange avec le dernier
        else
            i++;
    }
}

// Apres une PERTE du device GPU : l'atlas (texture) et TOUS les index de cellules caches
// sont invalides. Recree l'atlas et vide les caches ; les icones se re-extraient a la
// demande. (L'appelant re-remplit ensuite les UV FIGEES : Places, marque-pages.)
void icons_reset_gpu(void) {
    if (g_himl) { g_himl->lpVtbl->Release(g_himl); g_himl = NULL; }
    g_ficache_n  = 0;
    g_thispc_idx = -2;
    icons_menu_cache_clear();   // les UV memorisees pointent vers l'ancien atlas
    icons_init(g_dpi);   // MEME echelle : une perte de device ne doit pas changer la taille
}
