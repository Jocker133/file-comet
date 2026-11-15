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

// sm/lg = index de cellule (-1 = absent, lg -2 = pas encore tentee). `lg_use` = dernier tour
// d'image ou la GRANDE icone a servi : elle seule se recycle (cf. cells_evict_lru) -- la petite
// d'un type est figee par le menu contextuel, la grande n'est jamais gardee par personne.
typedef struct { char key[24]; int sm, lg; unsigned lg_use; } Entry;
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
    int pending;                  // 1 = extraction en vol : afficher l'icone generique du type
    int pinned;                   // 1 = un appelant a FIGE ses UV (barre laterale, marque-pages) :
                                  //     ses cases ne seront jamais rendues
    int want_lg;                  // 1 = demandee au moins une fois en GRAND (grille, inspecteur)
    int lg_tried;                 // 1 = une extraction a deja tente la grande case
    unsigned last_use;            // dernier tour d'image ou ses UV ont ete servies
} FileIcon;
#define FICACHE_MAX 512
static FileIcon g_ficache[FICACHE_MAX];
static int      g_ficache_n;

// ================= Cases d'atlas : allocation AVEC recyclage =================
// Les cases partaient d'un compteur qui ne faisait que monter : chaque dossier traverse laissait
// ses icones d'exe, de raccourcis et de chemins tapes dans l'atlas pour toujours. Sur une longue
// session le cache (512) puis l'atlas se remplissaient, et toute icone nouvelle retombait sur la
// generique. Les cases rendues sont desormais reutilisees.
//
// Qui peut rendre ses cases : seulement les entrees que leurs appelants REDEMANDENT a chaque image
// (lignes de liste, grille, inspecteur, popups de chemin, recents). Celles dont l'appelant a garde
// les UV (barre laterale, marque-pages, lecteurs, menus) ne bougent jamais : reutiliser leur case
// changerait l'icone sous leurs yeux. Les types (g_cache) et les icones de menu restent aussi a
// demeure -- ce sont des ensembles bornes, et le menu garde leurs UV tant qu'il est ouvert.
//
// Quand : jamais une case servie PENDANT l'image en cours. icons_pump tourne apres l'emission et
// juste avant le dessin ; une case reprise la serait peinte sous une icone deja emise. Le tour
// d'image avance a la fin d'icons_pump : une entree marquee du tour courant est intouchable.
static unsigned g_frame = 1;
static int  g_max_sm;                  // nb max de petites cellules (region basse)
static int *g_free_sm, g_free_sm_n;    // cases rendues, reutilisables tout de suite
static int *g_free_lg, g_free_lg_n;
static int *g_late_sm, g_late_sm_n;    // rendues alors qu'elles avaient servi a l'image en cours :
static int *g_late_lg, g_late_lg_n;    //   libres seulement a partir de l'image suivante
static int  g_evicted = 0;             // entrees evincees depuis le lancement (journal)

static int cells_alloc_lists(void) {
    free(g_free_sm); free(g_free_lg); free(g_late_sm); free(g_late_lg);
    g_free_sm_n = g_free_lg_n = g_late_sm_n = g_late_lg_n = 0;
    g_free_sm = (int *)malloc(sizeof(int) * (size_t)(g_max_sm > 0 ? g_max_sm : 1));
    g_late_sm = (int *)malloc(sizeof(int) * (size_t)(g_max_sm > 0 ? g_max_sm : 1));
    g_free_lg = (int *)malloc(sizeof(int) * (size_t)(g_max_lg > 0 ? g_max_lg : 1));
    g_late_lg = (int *)malloc(sizeof(int) * (size_t)(g_max_lg > 0 ? g_max_lg : 1));
    return g_free_sm && g_late_sm && g_free_lg && g_late_lg;
}

// Rend les cases d'une entree. `seen` = son dernier tour d'image : servie a l'image en cours,
// sa case attend la suivante (cf. plus haut).
static void cells_release(int sm, int lg, unsigned seen) {
    int late = (seen >= g_frame);
    if (sm >= 0) {
        if (late) { if (g_late_sm && g_late_sm_n < g_max_sm) g_late_sm[g_late_sm_n++] = sm; }
        else      { if (g_free_sm && g_free_sm_n < g_max_sm) g_free_sm[g_free_sm_n++] = sm; }
    }
    if (lg >= 0) {
        if (late) { if (g_late_lg && g_late_lg_n < g_max_lg) g_late_lg[g_late_lg_n++] = lg; }
        else      { if (g_free_lg && g_free_lg_n < g_max_lg) g_free_lg[g_free_lg_n++] = lg; }
    }
}

// Evince l'entree RECYCLABLE la moins recemment servie, hors image en cours. `want` : 1 = elle
// doit tenir une petite case, 2 = une grande, 0 = n'importe laquelle (on veut sa place dans le
// cache). 1 si une entree est partie.
// ATTENTION : retrait par echange avec la derniere -- tout pointeur FileIcon* tenu par l'appelant
// devient faux. Les appelants retrouvent donc leur entree par son hash APRES avoir alloue.
static int cells_evict_lru(int want) {
    int best = -1;
    for (int i = 0; i < g_ficache_n; i++) {
        const FileIcon *f = &g_ficache[i];
        if (f->pinned || f->last_use >= g_frame) continue;
        if (want == 1 && f->sm < 0) continue;
        if (want == 2 && f->lg < 0) continue;
        if (best < 0 || f->last_use < g_ficache[best].last_use) best = i;
    }
    // Une GRANDE case peut aussi venir d'un TYPE : la grille d'un dossier comme System32 en
    // montre des dizaines, et gardees a vie elles finissaient par occuper les 80 cases -- les
    // icones d'exe retombaient alors sur leur petite version, agrandie.
    if (want == 2) {
        int tbest = -1;
        for (int i = 0; i < g_cache_n; i++) {
            const Entry *t = &g_cache[i];
            if (t->lg < 0 || t->lg_use >= g_frame) continue;
            if (tbest < 0 || t->lg_use < g_cache[tbest].lg_use) tbest = i;
        }
        if (tbest >= 0 && (best < 0 || g_cache[tbest].lg_use < g_ficache[best].last_use)) {
            Entry *t = &g_cache[tbest];
            cells_release(-1, t->lg, t->lg_use);
            t->lg = -2;   // retentee a la prochaine demande en grand
            g_evicted++;
            return 1;
        }
    }
    if (best < 0) return 0;
    FileIcon *v = &g_ficache[best];
    if (want == 2) {
        // Il ne manque qu'une GRANDE case : on ne reprend que celle-la. L'entree garde sa petite
        // icone (la vue Details ne la perd pas) et retentera la grande si on la redemande.
        cells_release(-1, v->lg, v->last_use);
        v->lg = -1;
        v->lg_tried = 0;
    } else {
        cells_release(v->sm, v->lg, v->last_use);
        g_ficache[best] = g_ficache[--g_ficache_n];
    }
    g_evicted++;
    return 1;
}

static int cell_take_sm(void) {
    for (;;) {
        if (g_free_sm_n > 0) return g_free_sm[--g_free_sm_n];
        if (g_next_sm < g_max_sm) return g_next_sm++;
        if (!cells_evict_lru(1)) return -1;
    }
}
static int cell_take_lg(void) {
    for (;;) {
        if (g_free_lg_n > 0) return g_free_lg[--g_free_lg_n];
        if (g_next_lg < g_max_lg) return g_next_lg++;
        if (!cells_evict_lru(2)) return -1;
    }
}
static void cell_give_back_sm(int idx) { cells_release(idx, -1, 0); }   // jamais servie
static void cell_give_back_lg(int idx) { cells_release(-1, idx, 0); }

// Une place dans le cache par chemin : si plein, l'entree recyclable la plus ancienne s'en va.
static int ficache_room(void) {
    return g_ficache_n < FICACHE_MAX || cells_evict_lru(0);
}

// Entree du cache par son hash (NULL si absente).
static FileIcon *ficache_find(unsigned long long hsh) {
    for (int i = 0; i < g_ficache_n; i++) if (g_ficache[i].hash == hsh) return &g_ficache[i];
    return NULL;
}

void icons_init(float dpi_scale) {
    // GetSystemMetrics repond pour le DPI SYSTEME (celui de l'ecran principal a l'ouverture de
    // session), pas pour celui de la fenetre. On part donc de la taille A 100 % et on applique
    // NOTRE echelle, une seule fois. Partir de GetSystemMetrics la doublait quand l'ecran
    // principal est lui-meme agrandi : 40 px x 2,5 = 100 px a 250 %, des icones enormes.
    //
    // Agrandir la cellule ne coute AUCUNE qualite : la source est un image-list JUMBO (256 px)
    // reduit a la taille voulue. On paie seulement de la place d'atlas, dont la geometrie se
    // recalcule plus bas a partir de g_sm.
    if (dpi_scale > 0.0f) g_dpi = dpi_scale;
    int base = GetSystemMetricsForDpi(SM_CXSMICON, 96); if (base <= 0) base = 16;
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
    g_max_sm  = g_cols_sm * ((ATLAS_H - g_lg_region_h) / g_sm);
    g_next_lg = 0; g_next_sm = 0; g_cache_n = 0;
    if (!cells_alloc_lists()) {   // sans listes, rien ne se recycle : on retombe sur le compteur seul
        free(g_free_sm); free(g_free_lg); free(g_late_sm); free(g_late_lg);
        g_free_sm = g_free_lg = g_late_sm = g_late_lg = NULL;
    }

    g_mips_dirty = 0;   // nouvelle texture : plus rien en attente
    g_tex = renderer_texture_create(ATLAS_W, ATLAS_H, RTEX_BGRA_MIPS);
}

unsigned int icons_atlas_tex(void) { return g_tex; }

void icons_stats(IconStats *out) {
    out->sm_top = g_next_sm; out->sm_max = g_max_sm; out->sm_free = g_free_sm_n + g_late_sm_n;
    out->lg_top = g_next_lg; out->lg_max = g_max_lg; out->lg_free = g_free_lg_n + g_late_lg_n;
    out->ficache_n = g_ficache_n;
    out->evicted   = g_evicted;
}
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

// Agrandit src (sw*sw) -> dst (dw*dw, dw > sw) par interpolation bilineaire, en alpha
// premultiplie (sinon le noir des pixels transparents deborde en halo sur les bords).
static void upscale_bgra(const unsigned char *src, int sw, unsigned char *dst, int dw) {
    for (int dy = 0; dy < dw; dy++) {
        float fy = ((float)dy + 0.5f) * (float)sw / (float)dw - 0.5f;
        if (fy < 0.0f) fy = 0.0f;
        int y0 = (int)fy; int y1 = y0 + 1 < sw ? y0 + 1 : y0; float ty = fy - (float)y0;
        for (int dx = 0; dx < dw; dx++) {
            float fx = ((float)dx + 0.5f) * (float)sw / (float)dw - 0.5f;
            if (fx < 0.0f) fx = 0.0f;
            int x0 = (int)fx; int x1 = x0 + 1 < sw ? x0 + 1 : x0; float tx = fx - (float)x0;
            const unsigned char *p[4] = { src + ((size_t)y0 * sw + x0) * 4, src + ((size_t)y0 * sw + x1) * 4,
                                          src + ((size_t)y1 * sw + x0) * 4, src + ((size_t)y1 * sw + x1) * 4 };
            float w[4] = { (1 - tx) * (1 - ty), tx * (1 - ty), (1 - tx) * ty, tx * ty };
            float a = 0, r = 0, g = 0, b = 0;
            for (int k = 0; k < 4; k++) {
                float pa = (float)p[k][3] * w[k];
                a += pa; r += (float)p[k][2] * pa; g += (float)p[k][1] * pa; b += (float)p[k][0] * pa;
            }
            unsigned char *d = dst + ((size_t)dy * dw + dx) * 4;
            d[3] = (unsigned char)(a + 0.5f);
            if (a > 0.0f) { d[2] = (unsigned char)(r / a + 0.5f); d[1] = (unsigned char)(g / a + 0.5f); d[0] = (unsigned char)(b / a + 0.5f); }
            else          d[0] = d[1] = d[2] = 0;
        }
    }
}

// Image JUMBO qui n'en est pas une : pour un fichier sans image de 256 px (vieux exe, beaucoup
// d'outils du systeme), la liste jumbo de Windows rend sa plus grande image -- 48 px, souvent --
// posee dans le COIN haut-gauche d'un cadre de 256 transparent. Reduite telle quelle, elle
// devenait une icone minuscule collee dans le coin de sa case. Renvoie le cote de cette image
// native (contenu entierement dans le quart haut-gauche), ou 0 si le cadre est vraiment rempli.
static int jumbo_corner_size(const unsigned char *px, int sw) {
    if (sw < 128) return 0;   // pas une source jumbo
    int x1 = -1, y1 = -1;
    for (int y = 0; y < sw; y++)
        for (int x = 0; x < sw; x++)
            if (px[((size_t)y * sw + x) * 4 + 3]) { if (x > x1) x1 = x; if (y > y1) y1 = y; }
    if (x1 < 0) return 0;                        // vide : rien a recadrer
    int n = (x1 > y1 ? x1 : y1) + 1;
    return (n <= sw / 4) ? n : 0;
}

// Recopie le carre n*n du coin haut-gauche de src (sw*sw) dans un tampon neuf (a liberer).
static unsigned char *crop_corner(const unsigned char *src, int sw, int n) {
    unsigned char *c = (unsigned char *)malloc((size_t)n * n * 4);
    if (!c) return NULL;
    for (int y = 0; y < n; y++) memcpy(c + (size_t)y * n * 4, src + (size_t)y * sw * 4, (size_t)n * 4);
    return c;
}

// Regenerer la chaine de mips coute une passe complete sur 2048x2048. Le faire a CHAQUE
// cellule rendait ce cout proportionnel au nombre d'icones posees : au demarrage la barre
// laterale en pose une dizaine d'un coup, soit autant de passes entieres pour un resultat
// identique a une seule. On marque ici, icons_pump regenere une fois par frame.
static void upload_cell(int cx, int cy, int cell, const unsigned char *px) {
    renderer_texture_update(g_tex, cx, cy, cell, cell, px);
    g_mips_dirty = 1;
}

static void ico_drain(void);   // defini avec le bloc asynchrone, plus bas

void icons_pump(void) {
    ico_drain();
    if (g_mips_dirty) {
        g_mips_dirty = 0;
        renderer_texture_gen_mips(g_tex);   // sans mips a jour, une grande cellule "s'efface" en petit
    }
    // Fin du tour : ce qui a ete emis cette image va etre dessine avec l'atlas tel qu'il est. A
    // partir d'ici, les cases rendues pendant l'image redeviennent libres.
    while (g_late_sm_n > 0 && g_free_sm_n < g_max_sm) g_free_sm[g_free_sm_n++] = g_late_sm[--g_late_sm_n];
    while (g_late_lg_n > 0 && g_free_lg_n < g_max_lg) g_free_lg[g_free_lg_n++] = g_late_lg[--g_late_lg_n];
    g_frame++;
}

// Decode un HICON dans une petite cellule de l'atlas -> index, ou -1. Ne DETRUIT PAS l'icone :
// l'appelant sait d'ou elle vient et si elle lui appartient.
// Cote REEL d'une icone recue de Windows. SHGetFileInfo et les icones de stock suivent l'echelle
// de l'ecran PRINCIPAL a l'ouverture de session : 16 px a 100 %, 40 px a 250 %. Supposer 16 (ou
// 32) faisait decoder une icone de 40 px comme si elle en faisait 16 -- on mesure donc l'icone.
static int icon_px(HICON h, int fallback) {
    int w = 0;
    ICONINFO ii;
    if (h && GetIconInfo(h, &ii)) {
        BITMAP bm;
        HBITMAP b = ii.hbmColor ? ii.hbmColor : ii.hbmMask;
        if (b && GetObject(b, sizeof(bm), &bm)) w = bm.bmWidth;
        if (ii.hbmColor) DeleteObject(ii.hbmColor);
        if (ii.hbmMask)  DeleteObject(ii.hbmMask);
    }
    return w > 0 ? w : fallback;
}

static int store_small_from_icon(HICON hic, int src) {
    if (!hic || src <= 0) return -1;
    int idx = -1;
    unsigned char *buf = (unsigned char *)malloc((size_t)src * src * 4);
    unsigned char *dst = (src == g_sm) ? buf
                       : (unsigned char *)malloc((size_t)g_sm * g_sm * 4);
    if (buf && dst) {
        memset(buf, 0, (size_t)src * src * 4);
        if (icon_to_bgra(hic, buf, src)) {
            // Fausse jumbo (image native dans le coin) : c'est l'image native qui remplit la case.
            // (Seule une source jumbo peut l'etre : src >= 128 > g_sm, donc dst != buf ici.)
            int n = (dst != buf) ? jumbo_corner_size(buf, src) : 0;
            unsigned char *crop = n ? crop_corner(buf, src, n) : NULL;
            if (crop) {
                if (n >= g_sm) downscale_bgra(crop, n, dst, g_sm);
                else           upscale_bgra(crop, n, dst, g_sm);
                free(crop);
            } else if (dst != buf) {
                downscale_bgra(buf, src, dst, g_sm);
            }
            idx = cell_take_sm();
            if (idx >= 0) {
                int cx = (idx % g_cols_sm) * g_sm;
                int cy = g_lg_region_h + (idx / g_cols_sm) * g_sm;
                upload_cell(cx, cy, g_sm, dst);
            }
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
        src = icon_px(hic, (g_sm > 16) ? 32 : 16);
    }

    int idx = store_small_from_icon(hic, src);
    DestroyIcon(hic);
    return idx;
}

// Grande icone JUMBO d'un chemin -> index de grande cellule, ou -1.
// Decode un HICON de cote `src` dans une GRANDE cellule -> index, ou -1. Ne DETRUIT PAS
// l'icone : l'appelant sait d'ou elle vient. Jumelle de store_small_from_icon ; c'est par
// elle que passe l'extraction differee, qui n'a qu'un HICON en main et jamais de chemin.
static int store_large_from_icon(HICON hic, int src) {
    if (!hic || src <= 0) return -1;
    int idx = -1;
    unsigned char *big = (unsigned char *)malloc((size_t)src * src * 4);
    unsigned char *dst = (unsigned char *)malloc((size_t)g_lg * g_lg * 4);
    if (big && dst) {
        memset(big, 0, (size_t)src * src * 4);
        if (icon_to_bgra(hic, big, src)) {
            // Fausse jumbo (image native dans le coin) : on la RECENTRE, a la moitie du cadre --
            // la proportion de l'Explorateur, qui montre une telle icone de 48 px dans un
            // emplacement de 96. Remplir tout le cadre l'agrandirait de 4 fois, en flou.
            int n = jumbo_corner_size(big, src);
            unsigned char *crop = n ? crop_corner(big, src, n) : NULL;
            if (crop) {
                int m = g_lg / 2;
                unsigned char *mid = (unsigned char *)malloc((size_t)m * m * 4);
                if (mid) {
                    if (n >= m) downscale_bgra(crop, n, mid, m);
                    else        upscale_bgra(crop, n, mid, m);
                    memset(dst, 0, (size_t)g_lg * g_lg * 4);
                    int off = (g_lg - m) / 2;
                    for (int y = 0; y < m; y++)
                        memcpy(dst + ((size_t)(y + off) * g_lg + off) * 4, mid + (size_t)y * m * 4, (size_t)m * 4);
                    free(mid);
                } else {
                    downscale_bgra(big, src, dst, g_lg);
                }
                free(crop);
            } else {
                downscale_bgra(big, src, dst, g_lg);
            }
            idx = cell_take_lg();
            if (idx >= 0) {
                int cx = (idx % g_cols_lg) * g_lg;
                int cy = (idx / g_cols_lg) * g_lg;
                upload_cell(cx, cy, g_lg, dst);
            }
        }
    }
    free(big); free(dst);
    return idx;
}

static int store_large(const wchar_t *path, DWORD attr, UINT flags) {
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
    int idx = store_large_from_icon(hic, g_src);
    DestroyIcon(hic);
    return idx;
}

// La GRANDE case d'un type n'est prise qu'a la premiere demande en grand (grille, inspecteur) :
// lg = -2 tant qu'on ne l'a pas tentee. Les grandes cases sont rares (80 a 96 ppp) et un dossier
// comme System32 compte des dizaines de types ; en vue Details, qui n'en montre aucune, elles
// partaient toutes dans des icones jamais affichees en grand.
static Entry *lookup_or_fetch(const char *key, const wchar_t *fake, DWORD attr, int want_big) {
    Entry *e = NULL;
    for (int i = 0; i < g_cache_n; i++)
        if (strcmp(g_cache[i].key, key) == 0) { e = &g_cache[i]; break; }
    if (!e) {
        if (g_cache_n >= MAX_TYPES) return NULL;
        e = &g_cache[g_cache_n++];
        snprintf(e->key, sizeof(e->key), "%s", key);
        e->sm = store_small(fake, attr, SHGFI_USEFILEATTRIBUTES);
        e->lg = -2;
        e->lg_use = 0;
    }
    if (want_big) {
        if (e->lg == -2) e->lg = store_large(fake, attr, SHGFI_USEFILEATTRIBUTES);
        if (e->lg >= 0) e->lg_use = g_frame;   // servie en grand cette image : pas reprise avant le dessin
    }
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

// Cases des icones de menu, dedupliquees par CONTENU (hash des pixels decodes). Le cache par verbe
// ci-dessus ne couvre pas tout : une entree sans verbe n'a pas de cle, et au-dela de sa capacite
// chaque ouverture de menu prenait de nouvelles cases, a jamais. Or ces icones sont peu
// nombreuses et se repetent -- l'entree d'un archiveur porte la meme icone quel que soit le
// fichier nomme dans son libelle. Deux images identiques partagent donc une case, et le nombre de
// cases de menu est borne par le nombre d'images DIFFERENTES. Cases a demeure : le menu garde leurs
// UV tant qu'il est ouvert, et elles resservent a l'ouverture suivante.
#define MENU_CELLS_MAX 256
static unsigned long long g_mcell_hash[MENU_CELLS_MAX];
static int                g_mcell_idx[MENU_CELLS_MAX];
static int                g_mcell_n = 0;

void icons_menu_cache_clear(void) { g_menu_ico_n = 0; g_mcell_n = 0; }

// Pose une petite cellule de menu (g_sm x g_sm BGRA) -> index, ou -1. Reutilise la case d'une
// image identique deja posee.
static int menu_cell_store(const unsigned char *px) {
    unsigned long long h = 1469598103934665603ULL;
    size_t n = (size_t)g_sm * g_sm * 4;
    for (size_t i = 0; i < n; i++) { h ^= px[i]; h *= 1099511628211ULL; }
    for (int i = 0; i < g_mcell_n; i++) if (g_mcell_hash[i] == h) return g_mcell_idx[i];
    if (g_mcell_n >= MENU_CELLS_MAX) return -1;   // table pleine : pas d'icone plutot qu'une fuite
    int idx = cell_take_sm();
    if (idx < 0) return -1;
    int cx = (idx % g_cols_sm) * g_sm, cy = g_lg_region_h + (idx / g_cols_sm) * g_sm;
    upload_cell(cx, cy, g_sm, px);
    g_mcell_hash[g_mcell_n] = h;
    g_mcell_idx[g_mcell_n]  = idx;
    g_mcell_n++;
    return idx;
}

// Ajoute un HICON (icone d'un verbe shell lue dans le registre) dans l'atlas.
int icons_add_hicon(void *hicon, float *u0, float *v0, float *u1, float *v1) {
    *u0 = *v0 = *u1 = *v1 = 0.0f;
    HICON hic = (HICON)hicon;
    if (!hic) return 0;
    unsigned char *cell = (unsigned char *)calloc((size_t)g_sm * g_sm, 4);
    if (!cell) return 0;
    if (!icon_to_bgra(hic, cell, g_sm)) { free(cell); return 0; }
    int idx = menu_cell_store(cell);
    free(cell);
    if (idx < 0) return 0;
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

    int idx = menu_cell_store(cell);
    free(cell);
    if (idx < 0) return 0;   // atlas plein, rien de recyclable -> pas d'icone
    sm_uv(idx, u0, v0, u1, v1);
    return 1;
}

void icons_get(const char *name, int is_dir, int want_big, float *u0, float *v0, float *u1, float *v1) {
    Entry *e;
    if (is_dir) {
        e = lookup_or_fetch("\\dir", L"folder", FILE_ATTRIBUTE_DIRECTORY, want_big);
    } else {
        const char *dot = strrchr(name, '.');
        if (dot && dot[1]) {
            char key[24]; snprintf(key, sizeof(key), "%s", dot);
            for (char *c = key; *c; c++) if (*c >= 'A' && *c <= 'Z') *c += 32;
            wchar_t fake[32]; fake[0] = L'x';
            if (MultiByteToWideChar(CP_UTF8, 0, key, -1, fake + 1, 30) <= 0) fake[1] = 0;
            e = lookup_or_fetch(key, fake, FILE_ATTRIBUTE_NORMAL, want_big);
        } else {
            e = lookup_or_fetch("\\file", L"file", FILE_ATTRIBUTE_NORMAL, want_big);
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

// ============ Icones PAR FICHIER : l'appel au shell quitte le thread d'interface ============
// L'icone d'un exe/lnk/ico se demande au shell avec le VRAI chemin. Cet appel OUVRE le
// fichier, et pour un .lnk il RESOUT la cible : un raccourci vers un partage eteint coute le
// delai SMB entier. Fait pendant l'emission de la frame -- ce qu'on faisait -- il figeait
// l'affichage, et c'est le raisonnement deja ecrit pour l'icone des lecteurs reseau
// (icons_get_drivenet) qui n'avait simplement pas ete applique ici.
//
// La coupure est placee au seul endroit qui touche le fichier. Le thread d'extraction appelle
// SHGetFileInfo et ne rapporte qu'un INDEX dans la liste d'images du systeme (a defaut, un
// HICON). Lire cette liste, decoder, ecrire dans l'atlas : tout cela reste sur le thread
// d'interface, seul autorise a toucher la texture. L'index reste valable, la liste est un
// cache du systeme -- on ne perd donc pas la source jumbo, donc pas la qualite en grille.
//
// Pas de chien de garde ici, et il n'en faut pas : personne n'attend le resultat. Une
// extension d'icone qui ne revient jamais ne coute que son thread, et l'icone generique du
// type reste affichee a la place.
#define ICOQ_CAP 256

typedef struct IcoReq {
    unsigned long long hash, dirhash;
    int      gen;
    UINT     ovl;              // SHGFI_LINKOVERLAY pour les .lnk
    wchar_t  wpath[1024];
} IcoReq;

typedef struct IcoRes {
    unsigned long long hash, dirhash;
    int   gen;
    int   iicon;               // index dans la liste d'images du systeme (-1 = aucun)
    HICON hsm, hlg;            // repli direct ; detruits par le consommateur
} IcoRes;

static CRITICAL_SECTION   g_icoq_lock;
static CONDITION_VARIABLE g_icoq_cv;
static IcoReq  g_icoq[ICOQ_CAP];   static int g_icoq_n;
static IcoRes  g_icor[ICOQ_CAP];   static int g_icor_n;
static int     g_ico_started = 0;
static HWND    g_ico_hwnd = NULL;
static unsigned g_ico_msg = 0;
// Generation : elle invalide d'un coup tout ce qui est EN VOL. Sans elle, une extraction
// partie avant une perte de device (ou avant l'oubli d'un dossier) reviendrait poser son
// icone dans un atlas qui n'est plus le sien.
static volatile LONG g_ico_gen = 0;

static DWORD WINAPI ico_thread(LPVOID unused) {
    (void)unused;
    for (;;) {
        IcoReq req;
        EnterCriticalSection(&g_icoq_lock);
        while (g_icoq_n == 0) SleepConditionVariableCS(&g_icoq_cv, &g_icoq_lock, INFINITE);
        // LIFO : la derniere demande est celle de la ligne qu'on regarde. Sur un gros dossier
        // qu'on traverse vite, servir d'abord le plus recent met l'icone la ou sont les yeux.
        req = g_icoq[--g_icoq_n];
        LeaveCriticalSection(&g_icoq_lock);

        IcoRes res;
        memset(&res, 0, sizeof(res));
        res.hash = req.hash; res.dirhash = req.dirhash; res.gen = req.gen; res.iicon = -1;

        // Les TROIS formes sont rapportees, pas seulement en repli : c'est le rendu qui choisit,
        // et son choix depend de g_sm, qui lui appartient. L'index donne la source jumbo (la
        // meilleure qualite) mais perd la fleche de raccourci ; les deux HICON la portent. Ne
        // ramener que l'index nous priverait de la fleche, ne ramener que les HICON nous
        // priverait du jumbo. Ces appels sont ici sans importance : personne n'attend.
        SHFILEINFOW sfi;
        memset(&sfi, 0, sizeof(sfi));
        if (SHGetFileInfoW(req.wpath, 0, &sfi, sizeof(sfi), SHGFI_SYSICONINDEX | req.ovl))
            res.iicon = sfi.iIcon;
        memset(&sfi, 0, sizeof(sfi));
        if (SHGetFileInfoW(req.wpath, 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_LARGEICON | req.ovl))
            res.hlg = sfi.hIcon;
        memset(&sfi, 0, sizeof(sfi));
        if (SHGetFileInfoW(req.wpath, 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_SMALLICON | req.ovl))
            res.hsm = sfi.hIcon;

        int posted = 0;
        EnterCriticalSection(&g_icoq_lock);
        if (g_icor_n < ICOQ_CAP) { g_icor[g_icor_n++] = res; posted = 1; }
        LeaveCriticalSection(&g_icoq_lock);
        if (!posted) {   // file de retour pleine : on jette, l'icone generique reste
            if (res.hsm) DestroyIcon(res.hsm);
            if (res.hlg) DestroyIcon(res.hlg);
        } else if (g_ico_hwnd) {
            PostMessageW(g_ico_hwnd, g_ico_msg, 0, 0);   // reveille le rendu : le pump ramassera
        }
    }
}

void icons_start_async(void *hwnd, unsigned int msg) {
    if (g_ico_started) return;
    g_ico_hwnd = (HWND)hwnd;
    g_ico_msg  = msg;
    InitializeCriticalSection(&g_icoq_lock);
    InitializeConditionVariable(&g_icoq_cv);
    HANDLE t = CreateThread(NULL, 0, ico_thread, NULL, 0, NULL);
    if (t) { CloseHandle(t); g_ico_started = 1; }
    else   { DeleteCriticalSection(&g_icoq_lock); }
}

// Depose une demande. 1 = acceptee (l'entree de cache peut passer "en attente").
static int ico_request(unsigned long long hash, unsigned long long dirhash,
                       const wchar_t *wpath, UINT ovl) {
    if (!g_ico_started) return 0;
    int ok = 0;
    EnterCriticalSection(&g_icoq_lock);
    if (g_icoq_n < ICOQ_CAP) {
        IcoReq *q = &g_icoq[g_icoq_n++];
        q->hash = hash; q->dirhash = dirhash; q->gen = (int)g_ico_gen; q->ovl = ovl;
        _snwprintf_s(q->wpath, 1024, _TRUNCATE, L"%ls", wpath);
        ok = 1;
    }
    LeaveCriticalSection(&g_icoq_lock);
    if (ok) WakeConditionVariable(&g_icoq_cv);
    return ok;
}

// (thread d'interface) Ramasse les extractions terminees et les pose dans l'atlas.
static void ico_drain(void) {
    for (;;) {
        IcoRes r;
        EnterCriticalSection(&g_icoq_lock);
        if (g_icor_n == 0) { LeaveCriticalSection(&g_icoq_lock); break; }
        r = g_icor[--g_icor_n];
        LeaveCriticalSection(&g_icoq_lock);

        // Jete si l'atlas a ete recree ou le dossier oublie entre-temps -- et aussi si l'entree
        // n'attend plus rien : evincee pendant le vol (ses cases seraient prises pour personne),
        // ou deja remplie par icons_get_path, dont l'appelant a fige les UV sur SA case.
        const FileIcon *want = ficache_find(r.hash);
        if (r.gen != (int)g_ico_gen || !want || !want->pending) {
            if (r.hsm) DestroyIcon(r.hsm);
            if (r.hlg) DestroyIcon(r.hlg);
            continue;
        }
        // Ce qui manque a l'entree, lu MAINTENANT : prendre une case peut la deplacer. Une entree
        // relancee pour sa grande icone a deja sa petite ; on ne pose que ce qui manque, et la
        // grande seulement si on l'a demandee en grand.
        int need_sm = (want->sm < 0);
        int need_lg = (want->want_lg && want->lg < 0);

        // Meme choix de source qu'avant le decoupage : au-dela de 16 px la petite cellule est
        // remplie depuis la source jumbo (reduire coute moins qu'agrandir), et c'est la seule
        // voie qui perd la fleche de raccourci -- a 16 px on garde donc l'icone SMALL, qui la
        // porte.
        HICON jumbo = NULL;
        if (r.iicon >= 0 && g_himl)
            g_himl->lpVtbl->GetIcon(g_himl, r.iicon, ILD_TRANSPARENT, &jumbo);
        int big_src = icon_px(r.hlg, 32);

        int sm = -1, lg = -1;
        if (need_sm) {
            if (g_sm > 16) {
                if (jumbo)            sm = store_small_from_icon(jumbo, g_src);
                if (sm < 0 && r.hlg)  sm = store_small_from_icon(r.hlg, big_src);
            } else if (r.hsm) {
                sm = store_small_from_icon(r.hsm, icon_px(r.hsm, 16));
            }
        }
        if (need_lg) {
            if (jumbo)           lg = store_large_from_icon(jumbo, g_src);
            if (lg < 0 && r.hlg) lg = store_large_from_icon(r.hlg, big_src);
        }

        if (jumbo)  DestroyIcon(jumbo);
        if (r.hsm)  DestroyIcon(r.hsm);
        if (r.hlg)  DestroyIcon(r.hlg);

        // L'entree est RETROUVEE par son hash, jamais gardee en pointeur : prendre une case a pu
        // en evincer d'autres -- elle y compris, si elle tenait deja sa petite case -- et le cache
        // se compacte par echange avec la derniere.
        FileIcon *fi = ficache_find(r.hash);
        if (fi) {
            if (need_sm) fi->sm = sm;
            if (need_lg) { fi->lg = lg; fi->lg_tried = 1; }
            fi->pending = 0;
        } else {
            if (sm >= 0) cell_give_back_sm(sm);
            if (lg >= 0) cell_give_back_lg(lg);
        }
    }
}

// Fichiers EN LIGNE SEULEMENT (cloud) deja rencontres. Lire l'icone embarquee d'un exe ouvre le
// fichier, et ouvrir un fichier dont le contenu est ailleurs le TELECHARGE : pour eux, l'icone du
// type. Retenus ici pour ne pas reposer la question au disque a chaque image (anneau : un
// fichier oublie coute un appel de plus, rien d'autre).
static unsigned long long s_online[256];
static int s_online_n;
static int online_known(unsigned long long h) {
    for (int i = 0; i < 256 && i < s_online_n; i++) if (s_online[i] == h) return 1;
    return 0;
}

void icons_get_file(const char *path, const char *name, int is_dir, int want_big,
                    float *u0, float *v0, float *u1, float *v1) {
    // exe/lnk/ico... : icone EMBARQUEE -> on interroge le VRAI chemin, cache par fichier.
    if (!is_dir && path && path[0] && is_perfile_ext(name)) {
        unsigned long long hsh = hash_path(path);
        FileIcon *fi = ficache_find(hsh);
        if (!fi && !online_known(hsh) && ficache_room()) {
            wchar_t w[1024];
            int   conv = MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 1024) > 0;
            DWORD fa   = conv ? GetFileAttributesW(w) : INVALID_FILE_ATTRIBUTES;
            if (fa != INVALID_FILE_ATTRIBUTES && (fa & (0x00400000u | 0x00001000u))) {   // RECALL_ON_DATA_ACCESS, OFFLINE
                s_online[s_online_n % 256] = hsh;
                s_online_n++;
            } else if (conv) {
                // .lnk : FLECHE de raccourci en superposition (sinon un raccourci vers un
                // dossier a EXACTEMENT l'icone d'un dossier).
                const char *idot = strrchr(name, '.');
                UINT ovl = (idot && _stricmp(idot, ".lnk") == 0) ? SHGFI_LINKOVERLAY : 0;
                // L'entree n'est posee QUE si la demande a ete acceptee. Sinon elle resterait
                // "en attente" a jamais, et cette ligne n'aurait plus aucune icone -- pas meme
                // la generique, puisqu'une entree presente coupe le repli.
                if (ico_request(hsh, hash_dir_of(path), w, ovl)) {
                    fi = &g_ficache[g_ficache_n++];
                    fi->hash    = hsh;
                    fi->dirhash = hash_dir_of(path);
                    fi->perfile  = 1;
                    fi->pending  = 1;
                    fi->pinned   = 0;
                    fi->want_lg  = want_big;
                    fi->lg_tried = 0;
                    fi->sm = -1;
                    fi->lg = -1;
                }
            }
        }
        if (fi) {
            fi->last_use = g_frame;   // servie cette image : intouchable jusqu'au dessin
            // Premiere demande en GRAND d'une entree qui n'a que sa petite icone (on passe de la
            // vue Details a la grille, ou sa grande case a ete reprise) : une extraction de plus.
            if (want_big) fi->want_lg = 1;
            if (fi->want_lg && fi->lg < 0 && !fi->lg_tried && !fi->pending) {
                wchar_t w[1024];
                const char *idot = strrchr(name, '.');
                UINT ovl = (idot && _stricmp(idot, ".lnk") == 0) ? SHGFI_LINKOVERLAY : 0;
                if (MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 1024) > 0 &&
                    ico_request(hsh, fi->dirhash, w, ovl))
                    fi->pending = 1;
            }
        }
        // Sans aucune case encore (en attente, ou extraction sans resultat) : on tombe sur l'icone
        // generique du TYPE, juste en dessous. Elle s'obtient sur un chemin FACTICE
        // (SHGFI_USEFILEATTRIBUTES), donc sans jamais toucher le disque -- c'est ce qui la rend
        // sure ici. Une entree relancee pour sa grande icone garde sa petite en attendant.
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

// Caches d'index de cellule, comme g_thispc_idx : tous remis a -2 par icons_reset_gpu, sans
// quoi, apres une perte du device, ils designeraient une case du NOUVEL atlas qui contient autre
// chose -- la Corbeille aurait pris l'icone d'un fichier au hasard.
static int g_bin_idx = -2;   // -2 jamais tente, -1 echec
static int g_drvstock_idx[8] = { -2, -2, -2, -2, -2, -2, -2, -2 };   // par type de lecteur
void icons_get_bin(float *u0, float *v0, float *u1, float *v1) {
    *u0 = *v0 = *u1 = *v1 = 0.0f;
    if (g_bin_idx == -2) {
        g_bin_idx = -1;
        LPITEMIDLIST pidl = NULL;
        if (SUCCEEDED(SHGetSpecialFolderLocation(NULL, CSIDL_BITBUCKET, &pidl)) && pidl) {
            g_bin_idx = store_small((const wchar_t *)pidl, 0, SHGFI_PIDL);
            CoTaskMemFree(pidl);
        }
    }
    if (g_bin_idx >= 0) sm_uv(g_bin_idx, u0, v0, u1, v1);
}

// Icone STANDARD du lecteur reseau, obtenue SANS aucune I/O : SHGetStockIconInfo lit une
// ressource du systeme, il n'ouvre rien.
//
// C'est ce qui permet d'afficher une lettre reseau sans la sonder. Demander sa VRAIE icone
// passe par SHGetFileInfo, qui part interroger la machine distante -- sur le thread
// d'interface, une machine qui dort y coute son delai reseau entier, et le demarrage entier
// attend avec elle. On perd la personnalisation eventuelle du serveur ; on gagne un demarrage
// qui ne depend plus de l'etat du reseau.
// La meme chose pour TOUT type de lecteur : un disque a plateaux endormi met plusieurs secondes
// a se reveiller, et la vraie icone (SHGetFileInfo lit autorun.inf a la racine) l'attendrait,
// fenetre vide. L'icone de stock du type (fixe, amovible, optique, reseau...) ne touche rien ;
// la vraie la remplace quand le lecteur a ete sonde au fond.
void icons_get_drive_stock(unsigned drive_type, float *u0, float *v0, float *u1, float *v1) {
    *u0 = *v0 = *u1 = *v1 = 0.0f;
    int *idx = g_drvstock_idx;   // par type : -2 jamais tente, -1 echec (remis a zero au device perdu)
    unsigned t = drive_type < 8 ? drive_type : 0;
    if (idx[t] == -2) {
        idx[t] = -1;
        SHSTOCKICONID sid = SIID_DRIVEUNKNOWN;
        switch (drive_type) {
            case DRIVE_REMOVABLE: sid = SIID_DRIVEREMOVE; break;
            case DRIVE_FIXED:     sid = SIID_DRIVEFIXED;  break;
            case DRIVE_REMOTE:    sid = SIID_DRIVENET;    break;
            case DRIVE_CDROM:     sid = SIID_DRIVECD;     break;
            case DRIVE_RAMDISK:   sid = SIID_DRIVERAM;    break;
            case ICONS_STOCK_PHONE: sid = SIID_DEVICECELLPHONE; break;
            default: break;
        }
        SHSTOCKICONINFO sii;
        memset(&sii, 0, sizeof(sii));
        sii.cbSize = sizeof(sii);
        if (SUCCEEDED(SHGetStockIconInfo(sid, SHGSI_ICON | SHGSI_SMALLICON, &sii)) && sii.hIcon) {
            idx[t] = store_small_from_icon(sii.hIcon, icon_px(sii.hIcon, 16));
            DestroyIcon(sii.hIcon);
        }
    }
    if (idx[t] >= 0) sm_uv(idx[t], u0, v0, u1, v1);
}

void icons_get_drivenet(float *u0, float *v0, float *u1, float *v1) {
    icons_get_drive_stock(DRIVE_REMOTE, u0, v0, u1, v1);
}

void icons_get_folder(float *u0, float *v0, float *u1, float *v1) {
    *u0 = *v0 = *u1 = *v1 = 0.0f;
    Entry *e = lookup_or_fetch("\x01folder", L"dossier", FILE_ATTRIBUTE_DIRECTORY, 0);
    if (e && e->sm >= 0) sm_uv(e->sm, u0, v0, u1, v1);
}

void icons_get_path(const char *path, float *u0, float *v0, float *u1, float *v1) {
    *u0 = *v0 = *u1 = *v1 = 0.0f;
    if (!path || !path[0]) return;
    // CACHE par chemin (g_ficache) : store_small() ne deduplique pas (une case neuve par appel), donc
    // appele a CHAQUE frame (ex: sidebar "Recents") il alloue une nouvelle cellule a chaque fois
    // et sature l'atlas -> les icones finissent par disparaitre. On memorise donc l'index une fois.
    unsigned long long hsh = hash_path(path);
    FileIcon *hit = ficache_find(hsh);
    // Cet appelant FIGE les UV qu'on lui rend : l'entree est epinglee, sa case ne sera plus
    // jamais reprise (sinon l'icone changerait sous ses yeux, dans la barre laterale).
    if (hit && (!hit->pending || hit->sm >= 0)) {   // en attente de sa seule GRANDE icone : la petite est la
        hit->pinned = 1;
        if (hit->sm >= 0) sm_uv(hit->sm, u0, v0, u1, v1);
        return;
    }
    // Une entree EN ATTENTE (posee par icons_get_path_lazy) ne suffit pas a cet appelant-ci :
    // on extrait maintenant, et l'extraction de fond, a son arrivee, sera jetee (cf. ico_drain).
    //
    // Cache plein sans rien de recyclable : ne RIEN extraire. Extraire sans memoriser reprendrait
    // le shell et une nouvelle case a chaque appel.
    if (!hit && !ficache_room()) return;
    int idx = -1;
    wchar_t w[1024];
    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 1024) > 0)
        idx = store_small(w, 0, 0);   // chemin reel : petite icone native (sidebar)
    // Prendre une case a pu evincer des entrees et deplacer celle-ci : on la retrouve par son hash.
    hit = ficache_find(hsh);
    if (!hit && !ficache_room()) {    // plus de place du tout : on rend la case, rien n'est garde
        if (idx >= 0) cell_give_back_sm(idx);
        return;
    }
    if (!hit) {                       // memorise (meme si idx<0 : evite de re-tenter en boucle)
        hit = &g_ficache[g_ficache_n++];
        hit->hash     = hsh;
        hit->dirhash  = hash_dir_of(path);
        hit->perfile  = 0;
        hit->want_lg  = 0;
        hit->lg_tried = 0;
        hit->lg       = -1;
    }
    hit->sm       = idx;
    hit->pending  = 0;
    hit->pinned   = 1;
    hit->last_use = g_frame;
    if (idx >= 0) sm_uv(idx, u0, v0, u1, v1);
}

// Variante pour les appelants qui redemandent l'icone A CHAQUE IMAGE (popup du chemin, recents,
// resultats d'index). icons_get_path, elle, interroge le shell sur le VRAI chemin, sur le thread
// d'interface : pour un chemin tape vers un NAS endormi ou un partage eteint, c'est le delai
// reseau entier, fenetre figee. Ici la demande part au thread d'extraction, deja la pour les
// icones par fichier ; en attendant, l'icone GENERIQUE du dossier ou du type, sans aucune I/O.
//
// Les chemins qu'on traverse en tapant sont nombreux et ephemeres : leurs entrees sont
// recyclables, et c'est d'elles que part la place quand le cache est plein. Les appelants qui
// figent leur icone (barre laterale) evincent ces entrees-ci, jamais l'inverse.
void icons_get_path_lazy(const char *path, int is_dir, float *u0, float *v0, float *u1, float *v1) {
    *u0 = *v0 = *u1 = *v1 = 0.0f;
    if (!path || !path[0]) return;
    unsigned long long hsh = hash_path(path);
    FileIcon *fi = ficache_find(hsh);
    if (!fi && ficache_room()) {
        wchar_t w[1024];
        if (MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 1024) > 0 &&
            ico_request(hsh, hash_dir_of(path), w, 0)) {
            fi = &g_ficache[g_ficache_n++];
            fi->hash    = hsh;
            fi->dirhash = hash_dir_of(path);
            fi->perfile  = 0;
            fi->pending  = 1;
            fi->pinned   = 0;
            fi->want_lg  = 0;
            fi->lg_tried = 0;
            fi->sm       = -1;
            fi->lg       = -1;
        }
    }
    if (fi) fi->last_use = g_frame;
    if (fi && !fi->pending && fi->sm >= 0) { sm_uv(fi->sm, u0, v0, u1, v1); return; }
    const char *leaf = strrchr(path, '\\');
    leaf = (leaf && leaf[1]) ? leaf + 1 : path;
    icons_get(leaf, is_dir, 0, u0, v0, u1, v1);   // generique : chemin factice, pas d'I/O
}

// Le watcher a vu `dir` changer : oublie les icones PAR-FICHIER (exe/lnk/ico) de ce dossier
// -> la prochaine frame re-interroge le shell (icone a jour apres ecrasement/renommage).
// Seules les entrees `perfile` sont invalidees : les entrees d'icons_get_path (lecteurs,
// dossiers de la sidebar) sont redemandees CHAQUE frame, les invalider ferait re-allouer
// une cellule d'atlas a chaque changement disque (churn). Les cases des entrees retirees sont
// rendues -- sauf si un appelant les a figees (un marque-page vers un exe partage l'entree de
// sa ligne) : celles-la restent a lui, l'entree seule s'en va et la ligne se re-extrait.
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
        if (g_ficache[i].perfile && g_ficache[i].dirhash == h) {
            if (!g_ficache[i].pinned)
                cells_release(g_ficache[i].sm, g_ficache[i].lg, g_ficache[i].last_use);
            g_ficache[i] = g_ficache[--g_ficache_n];   // retrait par echange avec le dernier
        } else {
            i++;
        }
    }
    // Les extractions EN VOL sur ce dossier n'ont plus d'entree ou se poser : on tourne la
    // generation pour qu'elles soient jetees a l'arrivee au lieu de chercher un hash absent.
    InterlockedIncrement(&g_ico_gen);
}

// Apres une PERTE du device GPU : l'atlas (texture) et TOUS les index de cellules caches
// sont invalides. Recree l'atlas et vide les caches ; les icones se re-extraient a la
// demande. (L'appelant re-remplit ensuite les UV FIGEES : Places, marque-pages.)
void icons_reset_gpu(void) {
    if (g_himl) { g_himl->lpVtbl->Release(g_himl); g_himl = NULL; }
    InterlockedIncrement(&g_ico_gen);   // l'atlas change : ce qui est en vol ne le vise plus
    g_ficache_n  = 0;
    g_thispc_idx = -2;
    g_bin_idx    = -2;
    for (int i = 0; i < 8; i++) g_drvstock_idx[i] = -2;
    icons_menu_cache_clear();   // les UV memorisees pointent vers l'ancien atlas
    icons_init(g_dpi);   // MEME echelle : une perte de device ne doit pas changer la taille
}
