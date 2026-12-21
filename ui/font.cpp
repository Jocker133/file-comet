#define WIN32_LEAN_AND_MEAN
#include <windows.h>          // GDI (DIB du render target) ; le GPU passe par renderer.h
#include "font.h"
#include "utf8.h"

#include <dwrite.h>
#include <dwrite_2.h>         // IDWriteFactory2 / IDWriteFontFallback (repli systeme, Windows 8.1+)
#include <math.h>             // floorf (pixel-snapping)
#include <string.h>
#include <stdlib.h>           // calloc (flush de l'atlas)
#include <assert.h>

#pragma comment(lib, "dwrite.lib")

// Rasterisation : DirectWrite dessine chaque glyphe dans un HBITMAP GDI
// (via IDWriteBitmapRenderTarget), on lit les niveaux de gris, on les empaquete dans
// l'atlas BGRA du GPU (couverture dans les 4 canaux ; couleurs pour les emoji). DirectWrite apporte un meilleur hinting + un anti-aliasing gamma-
// correct (parametre par IDWriteRenderingParams) -> texte plus net/leger que GDI brut.
// Ce fichier est compile en C++ (dwrite.h n'a pas d'en-tete C propre) ; il expose une
// API C via les declarations extern "C" de font.h.

// Render target scratch : assez grand pour UN glyphe a la taille UI (glyphes < ~64 px).
#define RT_W 256
#define RT_H 256
#define GLYPH_MARGIN 8       // marge autour du glyphe (ascendantes / bearings negatifs)

// Parametres de rendu DirectWrite. A regler a la MESURE et non a l'oeil : l'epaisseur moyenne
// d'un trait, relevee sur une capture, dit ce qu'une impression ne sait pas trancher.
//
//   gamma            : sur fond SOMBRE (texte clair), plus haut = texte plus GRAS. Mesure sur
//                      une meme ligne : 1.0 -> 2.82 px de trait, 1.8 -> 3.44, 2.2 -> 4.22.
//                      (Le sens s'inverse sur fond clair -- ce commentaire a longtemps annonce
//                      le contraire, decrivant l'autre cas.)
//   enhancedContrast : epaissit les traits fins par construction. 0 = aucun.
//   clearTypeLevel   : 0 = niveaux de gris (pas de franges colorees), 1 = ClearType plein.
#define DW_GAMMA             1.0f
#define DW_ENHANCED_CONTRAST 0.0f
#define DW_CLEARTYPE_LEVEL   0.0f

static unsigned char g_tight[RT_W * RT_H * 4];   // pixels BGRA d'un glyphe (a uploader)
static int           s_cleartype;                // cf. font_set_cleartype

void font_set_cleartype(int on) { s_cleartype = on ? 1 : 0; }
static float         g_acc[RT_W * RT_H * 4];     // composition des calques d'un emoji (RGBA premultiplie)

// Liste les familles installees (cf. font.h). Fabrique DirectWrite CREEE ET DETRUITE ici :
// la fonction ne depend d'aucune police deja construite, et peut donc etre appelee avant
// l'init ou entre deux reconstructions.
int font_list_families(char out[][FONT_FAMILY_MAX], int cap) {
    if (cap <= 0) return 0;
    IDWriteFactory *factory = NULL;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   (IUnknown **)&factory)) || !factory) return 0;
    IDWriteFontCollection *coll = NULL;
    if (FAILED(factory->GetSystemFontCollection(&coll, FALSE)) || !coll) {
        factory->Release();
        return 0;
    }
    // Langue de l'utilisateur d'abord : une famille peut porter plusieurs noms localises.
    wchar_t loc[LOCALE_NAME_MAX_LENGTH];
    if (GetUserDefaultLocaleName(loc, LOCALE_NAME_MAX_LENGTH) <= 0) wcscpy_s(loc, L"en-us");

    int n = 0;
    UINT32 nfam = coll->GetFontFamilyCount();
    for (UINT32 i = 0; i < nfam && n < cap; i++) {
        IDWriteFontFamily *fam = NULL;
        if (FAILED(coll->GetFontFamily(i, &fam)) || !fam) continue;
        IDWriteLocalizedStrings *names = NULL;
        if (SUCCEEDED(fam->GetFamilyNames(&names)) && names) {
            UINT32 idx = 0; BOOL found = FALSE;
            if (FAILED(names->FindLocaleName(loc, &idx, &found)) || !found) {
                if (FAILED(names->FindLocaleName(L"en-us", &idx, &found)) || !found) idx = 0;
            }
            wchar_t wnm[128];
            if (SUCCEEDED(names->GetString(idx, wnm, 128))) {
                char nm[FONT_FAMILY_MAX];
                if (WideCharToMultiByte(CP_UTF8, 0, wnm, -1, nm, FONT_FAMILY_MAX, NULL, NULL) > 0) {
                    memcpy(out[n], nm, strlen(nm) + 1);
                    n++;
                }
            }
            names->Release();
        }
        fam->Release();
    }
    coll->Release();
    factory->Release();

    // Tri alphabetique (insertion : la liste est courte et deja presque ordonnee).
    for (int i = 1; i < n; i++) {
        char key[FONT_FAMILY_MAX];
        memcpy(key, out[i], FONT_FAMILY_MAX);
        int j = i - 1;
        while (j >= 0 && _stricmp(out[j], key) > 0) { memcpy(out[j + 1], out[j], FONT_FAMILY_MAX); j--; }
        memcpy(out[j + 1], key, FONT_FAMILY_MAX);
    }
    return n;
}

void font_init(Font *f, const char *face_name, int pixel_height, int crisp) {
    font_init_ex(f, face_name, pixel_height, crisp, 0, 0);
}

void font_init_ex(Font *f, const char *face_name, int pixel_height, int crisp, int weight, int atlas) {
    memset(f, 0, sizeof(*f));
    for (int i = 0; i < 0x10000; i++) f->lookup[i] = -1;
    f->em_size = (float)pixel_height;
    // Petit texte (crisp) : rendu GDI_CLASSIC accroche a la grille -> hampes nettes, pas pales.
    DWRITE_RENDERING_MODE rmode = crisp ? DWRITE_RENDERING_MODE_GDI_CLASSIC
                                        : DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC;
    f->measuring = crisp ? DWRITE_MEASURING_MODE_GDI_CLASSIC : DWRITE_MEASURING_MODE_NATURAL;

    IDWriteFactory *factory = NULL;
    HRESULT hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,
                                     __uuidof(IDWriteFactory), (IUnknown **)&factory);
    assert(SUCCEEDED(hr) && factory && "DWriteCreateFactory a echoue");

    // Render target bitmap (DIB 32 bits) ou DirectWrite rasterise les glyphes.
    IDWriteGdiInterop *gdi = NULL;
    factory->GetGdiInterop(&gdi);
    IDWriteBitmapRenderTarget *rt = NULL;
    gdi->CreateBitmapRenderTarget(NULL, RT_W, RT_H, &rt);
    rt->SetPixelsPerDip(1.0f);                              // 1 DIP = 1 pixel
    gdi->Release();

    // Parametres de rendu : grayscale (clearTypeLevel 0) + gamma. ClearType si demande, sur la
    // disposition des sous-pixels de l'ecran (rouge a gauche le plus souvent, BGR sur certaines
    // dalles) ; les icones et les calques d'emoji restent en gris quoi qu'il arrive.
    IDWriteRenderingParams *params = NULL, *gray = NULL;
    factory->CreateCustomRenderingParams(DW_GAMMA, DW_ENHANCED_CONTRAST, DW_CLEARTYPE_LEVEL,
        DWRITE_PIXEL_GEOMETRY_FLAT, rmode, &gray);
    if (s_cleartype) {
        UINT orient = FE_FONTSMOOTHINGORIENTATIONRGB;
        SystemParametersInfoW(SPI_GETFONTSMOOTHINGORIENTATION, 0, &orient, 0);
        factory->CreateCustomRenderingParams(DW_GAMMA, DW_ENHANCED_CONTRAST, 1.0f,
            orient == FE_FONTSMOOTHINGORIENTATIONBGR ? DWRITE_PIXEL_GEOMETRY_BGR : DWRITE_PIXEL_GEOMETRY_RGB,
            rmode, &params);
    }
    if (!params) { params = gray; gray->AddRef(); }

    // Resolution de la famille -> IDWriteFontFace.
    IDWriteFontCollection *coll = NULL;
    factory->GetSystemFontCollection(&coll, FALSE);
    wchar_t wface[128];
    MultiByteToWideChar(CP_UTF8, 0, face_name, -1, wface, 128);
    UINT32 famIndex = 0; BOOL exists = FALSE;
    coll->FindFamilyName(wface, &famIndex, &exists);
    if (!exists) famIndex = 0;                              // defaut : 1re famille dispo
    lstrcpynW(f->family, exists ? wface : L"Segoe UI", 64);  // base du repli systeme
    IDWriteFontFamily *family = NULL;
    coll->GetFontFamily(famIndex, &family);
    IDWriteFont *font = NULL;
    // SEMILIGHT et non NORMAL : en NORMAL, le trait des lettres mesurait 2,8 px pour 2,1 vises.
    // Le gamma etant deja a son plancher (1.0), c'est la GRAISSE de la fonte qui restait a
    // corriger -- pas sa taille, deja juste au pixel pres.
    // (Une police de titres demande sa propre graisse : cf. font_init_ex.)
    family->GetFirstMatchingFont(weight > 0 ? (DWRITE_FONT_WEIGHT)weight : DWRITE_FONT_WEIGHT_SEMI_LIGHT,
                                 DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STYLE_NORMAL, &font);
    IDWriteFontFace *face = NULL;
    font->CreateFontFace(&face);
    font->Release();
    family->Release();
    coll->Release();

    // Metriques -> ascent / line_height en pixels (arrondis pour l'alignement pixel).
    DWRITE_FONT_METRICS fm;
    face->GetMetrics(&fm);
    float scale = f->em_size / (float)fm.designUnitsPerEm;
    f->ascent      = (float)(int)(fm.ascent * scale + 0.5f);
    f->line_height = (float)(int)((fm.ascent + fm.descent + fm.lineGap) * scale + 0.5f);

    f->dw_factory = factory;
    f->dw_rt      = rt;
    f->dw_params  = params;
    f->dw_params_gray = gray;
    f->dw_face    = face;
    f->run_faces[0]    = face;   // voie shaping : la police de texte, case 0 (cf. run_face_slot)
    f->run_face_count  = 1;

    // REPLI SYSTEME (cf. Font::dw_fallback) : le mecanisme de Windows et des navigateurs, qui
    // choisit la police d'un caractere selon l'ecriture et la langue. Absent avant 8.1.
    f->dw_fallback = NULL;
    {
        IDWriteFactory2 *f2 = NULL;
        if (SUCCEEDED(factory->QueryInterface(__uuidof(IDWriteFactory2), (void **)&f2)) && f2) {
            IDWriteFontFallback *fb = NULL;
            if (SUCCEEDED(f2->GetSystemFontFallback(&fb))) f->dw_fallback = fb;
            f2->Release();
        }
    }

    // Police d'ICONES : Segoe Fluent Icons (Win11), repli Segoe MDL2 Assets (Win10).
    // Reste NULL si aucune des deux n'existe (tres rare) -> font_emit_icon ne dessine rien.
    f->dw_icon_face = NULL;
    f->icon_em      = f->em_size + 2.0f;   // icones un poil plus grandes que le texte
    {
        const wchar_t *icon_names[2] = { L"Segoe Fluent Icons", L"Segoe MDL2 Assets" };
        IDWriteFontCollection *ic = NULL;
        factory->GetSystemFontCollection(&ic, FALSE);
        for (int n = 0; n < 2 && !f->dw_icon_face; n++) {
            UINT32 fi = 0; BOOL fe = FALSE;
            ic->FindFamilyName(icon_names[n], &fi, &fe);
            if (fe) {
                IDWriteFontFamily *fam = NULL; ic->GetFontFamily(fi, &fam);
                IDWriteFont *fo = NULL;
                fam->GetFirstMatchingFont(DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                          DWRITE_FONT_STYLE_NORMAL, &fo);
                IDWriteFontFace *iface = NULL;
                fo->CreateFontFace(&iface);
                f->dw_icon_face = iface;
                fo->Release(); fam->Release();
            }
        }
        ic->Release();
    }

    // Police EMOJI : la police de texte ne contient pas les emoji (elle renvoie .notdef).
    // Segoe UI Emoji est une police COULEUR, mais son contour de base est une silhouette
    // monochrome : rasterisee comme un glyphe normal, elle donne un emoji en noir et blanc,
    // teinte par la couleur du texte. Repli Segoe UI Symbol (anciens systemes).
    f->dw_emoji_face = NULL;
    {
        const wchar_t *emoji_names[2] = { L"Segoe UI Emoji", L"Segoe UI Symbol" };
        IDWriteFontCollection *ec = NULL;
        factory->GetSystemFontCollection(&ec, FALSE);
        for (int n = 0; n < 2 && !f->dw_emoji_face; n++) {
            UINT32 fi = 0; BOOL fe = FALSE;
            ec->FindFamilyName(emoji_names[n], &fi, &fe);
            if (fe) {
                IDWriteFontFamily *fam = NULL; ec->GetFontFamily(fi, &fam);
                IDWriteFont *fo = NULL;
                fam->GetFirstMatchingFont(DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                          DWRITE_FONT_STYLE_NORMAL, &fo);
                IDWriteFontFace *eface = NULL;
                fo->CreateFontFace(&eface);
                f->dw_emoji_face = eface;
                fo->Release(); fam->Release();
            }
        }
        ec->Release();
    }

    // Police a CHASSE FIXE : celle de Windows Terminal d'abord, puis celle de la console, puis
    // la vieille garde. Meme taille que le texte, meme atlas.
    f->dw_mono_face = NULL;
    {
        const wchar_t *mono_names[3] = { L"Cascadia Mono", L"Consolas", L"Courier New" };
        IDWriteFontCollection *mc = NULL;
        factory->GetSystemFontCollection(&mc, FALSE);
        for (int n = 0; n < 3 && !f->dw_mono_face; n++) {
            UINT32 fi = 0; BOOL fe = FALSE;
            mc->FindFamilyName(mono_names[n], &fi, &fe);
            if (fe) {
                IDWriteFontFamily *fam = NULL; mc->GetFontFamily(fi, &fam);
                IDWriteFont *fo = NULL;
                fam->GetFirstMatchingFont(DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                          DWRITE_FONT_STYLE_NORMAL, &fo);
                IDWriteFontFace *mface = NULL;
                fo->CreateFontFace(&mface);
                f->dw_mono_face = mface;
                fo->Release(); fam->Release();
            }
        }
        mc->Release();
    }
    for (int i = 0; i < 0x10000; i++) f->mono_lookup[i] = -1;

    // Atlas GPU (texture BGRA remplie a la demande). Quatre canaux et non un : les emoji y
    // rangent leurs couleurs. Taille selon la police : a fort DPI les glyphes sont plus gros, on
    // double l'atlas pour garder la meme capacite (16 Mo en 2048x2048, 4 Mo en 1024x1024).
    f->atlas_w = atlas > 0 ? atlas : (pixel_height > 20) ? 2048 : 1024;
    f->atlas_h = f->atlas_w;
    f->atlas_tex = renderer_texture_create(f->atlas_w, f->atlas_h, RTEX_BGRA);
}

// VIDE l'atlas : oublie tous les glyphes (texte + icones) et repart d'un packing vierge.
// Appele quand l'atlas est plein (ex. dossier plein de noms CJK varies) : les glyphes se
// re-rasterisent a la demande, seuls ceux reellement visibles reprennent une cellule.
static void font_atlas_flush(Font *f) {
    for (int i = 0; i < 0x10000; i++) { f->lookup[i] = -1; f->mono_lookup[i] = -1; }
    memset(f->astral_key, 0, sizeof(f->astral_key));   // 0 = case libre (cf. astral_slot)
    memset(f->shaped_key, 0, sizeof(f->shaped_key));   // idem (cf. shaped_slot)
    f->glyph_count = 0;
    f->flushes++;
    f->icon_count  = 0;
    f->pen_x = f->pen_y = f->row_h = 0;
    f->flushed = 1;   // la boucle de rendu redessinera une frame propre

    // Efface la texture : sans ca, les restes des anciens glyphes deborderaient dans les
    // marges d'echantillonnage bilineaire des nouveaux (franges). Evenement rare -> le
    // cout (alloc + upload plein atlas) est sans importance.
    unsigned char *zero = (unsigned char *)calloc((size_t)f->atlas_w * f->atlas_h, 4);
    if (zero) {
        renderer_texture_update(f->atlas_tex, 0, 0, f->atlas_w, f->atlas_h, zero);
        free(zero);
    }
}

// Reserve une cellule bw x bh dans l'atlas (packing en lignes). Si l'atlas est plein,
// le VIDE et reessaie une fois. Renvoie 1 + la position, 0 si bw/bh depasse l'atlas entier.
static int atlas_pack(Font *f, int bw, int bh, int *out_x, int *out_y) {
    for (int attempt = 0; attempt < 2; attempt++) {
        if (f->pen_x + bw + 1 > f->atlas_w) { f->pen_x = 0; f->pen_y += f->row_h + 1; f->row_h = 0; }
        if (f->pen_y + bh <= f->atlas_h && f->pen_x + bw + 1 <= f->atlas_w) {
            *out_x = f->pen_x; *out_y = f->pen_y;
            f->pen_x += bw + 1;
            if (bh > f->row_h) f->row_h = bh;
            return 1;
        }
        font_atlas_flush(f);
    }
    return 0;
}

void font_shutdown(Font *f) {
    // Objets COM (Release dans l'ordre inverse de la creation) ; les void* opaques de la
    // struct sont re-castes vers leurs vrais types DirectWrite.
    if (f->dw_analyzer)  ((IDWriteTextAnalyzer *)f->dw_analyzer)->Release();
    if (f->dw_icon_face) ((IDWriteFontFace *)f->dw_icon_face)->Release();
    if (f->dw_emoji_face)((IDWriteFontFace *)f->dw_emoji_face)->Release();
    if (f->dw_mono_face) ((IDWriteFontFace *)f->dw_mono_face)->Release();
    for (int i = 0; i < f->fb_count; i++) ((IDWriteFontFace *)f->fb_faces[i])->Release();
    for (int i = 1; i < f->run_face_count; i++) ((IDWriteFontFace *)f->run_faces[i])->Release();
    free(f->shape_cache);
    if (f->dw_fallback)  ((IDWriteFontFallback *)f->dw_fallback)->Release();
    if (f->dw_face)      ((IDWriteFontFace *)f->dw_face)->Release();
    if (f->dw_params)    ((IDWriteRenderingParams *)f->dw_params)->Release();
    if (f->dw_params_gray) ((IDWriteRenderingParams *)f->dw_params_gray)->Release();
    if (f->dw_rt)        ((IDWriteBitmapRenderTarget *)f->dw_rt)->Release();
    if (f->dw_factory)   ((IDWriteFactory *)f->dw_factory)->Release();
    if (f->atlas_tex)    renderer_texture_destroy(f->atlas_tex);
    memset(f, 0, sizeof(*f));
}

// Rasterise le glyphe d'INDEX `gi` dans l'atlas et remplit `g` (UV, taille, offsets).
// L'index vient soit du codepoint (voie simple), soit du SHAPER (voie ecritures
// complexes : formes contextuelles arabes, ligatures -- la, aucun codepoint ne correspond).
// L'ADVANCE n'est pas remplie ici : metriques design (voie simple) ou shaper (voie shaping).
// Cherche la case de `cp` dans la table des codepoints hors BMP (adressage ouvert, sondage
// lineaire). Renvoie l'index de case et pose *found = 1 si la cle y est deja, 0 si la case
// est LIBRE (prete a accueillir cp). Renvoie -1 si la table est pleine (appelant : flush).
static int astral_slot(Font *f, unsigned int cp, int *found) {
    unsigned int i = (cp * 2654435761u) & (FONT_ASTRAL_SLOTS - 1);   // Knuth
    for (int probe = 0; probe < FONT_ASTRAL_SLOTS; probe++) {
        if (f->astral_key[i] == cp) { *found = 1; return (int)i; }
        if (f->astral_key[i] == 0)  { *found = 0; return (int)i; }   // 0 = libre (cp >= 0x10000 ici)
        i = (i + 1) & (FONT_ASTRAL_SLOTS - 1);
    }
    *found = 0;
    return -1;
}

// Glyphe COULEUR (emoji) : une police couleur decrit un emoji comme une PILE DE CALQUES, chacun
// un glyphe ordinaire avec sa couleur (table COLR). Chaque calque est rasterise comme un glyphe
// gris, puis compose par-dessus les precedents dans g_acc. Renvoie 1 et la boite de l'ensemble
// si le glyphe a des calques, 0 sinon (police sans couleur, ou glyphe en noir et blanc).
static int raster_color(Font *f, IDWriteFontFace *face, UINT16 gi, float baseX, float baseY, RECT *out) {
    IDWriteFontFace2 *ff2 = NULL;
    if (FAILED(face->QueryInterface(__uuidof(IDWriteFontFace2), (void **)&ff2)) || !ff2) return 0;
    BOOL is_color = ff2->IsColorFont();
    ff2->Release();
    if (!is_color) return 0;
    IDWriteFactory2 *fac2 = NULL;
    if (FAILED(((IDWriteFactory *)f->dw_factory)->QueryInterface(__uuidof(IDWriteFactory2), (void **)&fac2)) || !fac2)
        return 0;
    DWRITE_GLYPH_RUN run = {0};
    run.fontFace = face; run.fontEmSize = f->em_size; run.glyphCount = 1; run.glyphIndices = &gi;
    IDWriteColorGlyphRunEnumerator *en = NULL;
    HRESULT hr = fac2->TranslateColorGlyphRun(baseX, baseY, &run, NULL, (DWRITE_MEASURING_MODE)f->measuring,
                                              NULL, 0, &en);
    fac2->Release();
    if (FAILED(hr) || !en) return 0;   // DWRITE_E_NOCOLOR : ce glyphe n'a pas de calques

    IDWriteBitmapRenderTarget *rt     = (IDWriteBitmapRenderTarget *)f->dw_rt;
    IDWriteRenderingParams    *params = (IDWriteRenderingParams *)f->dw_params_gray;
    HDC dc = rt->GetMemoryDC();
    DIBSECTION ds;
    HBITMAP hbm = (HBITMAP)GetCurrentObject(dc, OBJ_BITMAP);
    if (GetObject(hbm, sizeof(ds), &ds) != sizeof(ds) || !ds.dsBm.bmBits) { en->Release(); return 0; }
    const unsigned char *bits = (const unsigned char *)ds.dsBm.bmBits;
    int pitch = ds.dsBm.bmWidthBytes;

    memset(g_acc, 0, sizeof(g_acc));
    RECT u = { RT_W, RT_H, 0, 0 };
    BOOL more = FALSE;
    while (SUCCEEDED(en->MoveNext(&more)) && more) {
        const DWRITE_COLOR_GLYPH_RUN *cr = NULL;
        if (FAILED(en->GetCurrentRun(&cr)) || !cr) break;
        PatBlt(dc, 0, 0, RT_W, RT_H, BLACKNESS);
        RECT bb = { 0, 0, 0, 0 };
        rt->DrawGlyphRun(cr->baselineOriginX, cr->baselineOriginY, (DWRITE_MEASURING_MODE)f->measuring,
                         &cr->glyphRun, params, RGB(255, 255, 255), &bb);
        GdiFlush();
        if (bb.left < 0) bb.left = 0;
        if (bb.top < 0) bb.top = 0;
        if (bb.right > RT_W) bb.right = RT_W;
        if (bb.bottom > RT_H) bb.bottom = RT_H;
        if (bb.right <= bb.left || bb.bottom <= bb.top) continue;
        // 0xFFFF = "couleur du texte" : rare dans un emoji, et inconnue ici (le glyphe sert a
        // toutes les couleurs) -> un gris clair, lisible sur les deux themes.
        float r = 0.8f, g = 0.8f, b = 0.8f, a = 1.0f;
        if (cr->paletteIndex != 0xFFFF) { r = cr->runColor.r; g = cr->runColor.g; b = cr->runColor.b; a = cr->runColor.a; }
        for (int y = bb.top; y < bb.bottom; y++) {
            const unsigned char *row = bits + (size_t)y * pitch;
            for (int x = bb.left; x < bb.right; x++) {
                float c = (float)row[x * 4] * (1.0f / 255.0f) * a;   // canal bleu = couverture
                if (c <= 0.0f) continue;
                float *p = &g_acc[((size_t)y * RT_W + x) * 4], k = 1.0f - c;
                p[0] = r * c + p[0] * k; p[1] = g * c + p[1] * k; p[2] = b * c + p[2] * k; p[3] = c + p[3] * k;
            }
        }
        if (bb.left < u.left) u.left = bb.left;
        if (bb.top < u.top) u.top = bb.top;
        if (bb.right > u.right) u.right = bb.right;
        if (bb.bottom > u.bottom) u.bottom = bb.bottom;
    }
    en->Release();
    if (u.right <= u.left || u.bottom <= u.top) return 0;
    *out = u;
    return 1;
}

// `face_v` : la face a rasteriser (texte, ou EMOJI en repli). Les metriques de ligne
// (ascent) restent celles de la police de texte : les emoji s'alignent sur la meme baseline.
static void raster_glyph_index(Font *f, void *face_v, UINT16 gi, Glyph *g) {
    IDWriteFontFace           *face   = (IDWriteFontFace *)face_v;
    IDWriteBitmapRenderTarget *rt     = (IDWriteBitmapRenderTarget *)f->dw_rt;
    IDWriteRenderingParams    *params = (IDWriteRenderingParams *)f->dw_params;

    float baseX = (float)GLYPH_MARGIN;
    float baseY = f->ascent + (float)GLYPH_MARGIN;   // baseline = marge + ascent
    RECT bb = {0, 0, 0, 0};
    int color = raster_color(f, face, gi, baseX, baseY, &bb);
    int sub   = !color && f->dw_params != f->dw_params_gray;   // ClearType (cf. font_init)
    HDC dc = rt->GetMemoryDC();
    if (!color) {
        // Rasterisation dans le render target : fond noir, glyphe blanc -> la couverture
        // anti-aliasing se lit directement comme la valeur du pixel (0..255).
        PatBlt(dc, 0, 0, RT_W, RT_H, BLACKNESS);
        DWRITE_GLYPH_RUN run = {0};
        run.fontFace     = face;
        run.fontEmSize   = f->em_size;
        run.glyphCount   = 1;
        run.glyphIndices = &gi;
        rt->DrawGlyphRun(baseX, baseY, (DWRITE_MEASURING_MODE)f->measuring,
                         &run, params, RGB(255, 255, 255), &bb);
        GdiFlush();   // s'assurer que le rendu GDI est ecrit dans le DIB avant de lire
    }

    int bw = bb.right - bb.left, bh = bb.bottom - bb.top;
    if (bw > 0 && bh > 0 && bw <= RT_W && bh <= RT_H) {
        if (color) {
            // Calques composes (premultiplies, sRGB) -> BGRA 8 bits.
            for (int yy = 0; yy < bh; yy++)
                for (int xx = 0; xx < bw; xx++) {
                    const float *p = &g_acc[((size_t)(bb.top + yy) * RT_W + bb.left + xx) * 4];
                    unsigned char *o = &g_tight[(yy * bw + xx) * 4];
                    o[0] = (unsigned char)(p[2] * 255.0f + 0.5f); o[1] = (unsigned char)(p[1] * 255.0f + 0.5f);
                    o[2] = (unsigned char)(p[0] * 255.0f + 0.5f); o[3] = (unsigned char)(p[3] * 255.0f + 0.5f);
                }
        } else {
            // Acces direct aux octets du DIB section (pas de copie GetDIBits). Le render
            // target de DirectWrite stocke en TOP-DOWN : la ligne logique Y (= bb.top+yy,
            // espace de blackBoxRect) est a l'offset physique Y*pitch, SANS flip. (Le
            // biHeight rapporte par GetObject est positif mais les bits sont bien top-down.)
            HBITMAP hbm = (HBITMAP)GetCurrentObject(dc, OBJ_BITMAP);
            DIBSECTION ds;
            if (GetObject(hbm, sizeof(ds), &ds) != sizeof(ds) || !ds.dsBm.bmBits) return;
            const unsigned char *bits = (const unsigned char *)ds.dsBm.bmBits;
            int pitch = ds.dsBm.bmWidthBytes;
            if (sub) {
                // ClearType : une couverture par sous-pixel, rangee telle quelle (B, G, R) ; .a = la
                // plus forte des trois, pour ce qui lirait le glyphe comme un glyphe gris.
                for (int yy = 0; yy < bh; yy++) {
                    const unsigned char *row = bits + (size_t)(bb.top + yy) * pitch + (size_t)bb.left * 4;
                    for (int xx = 0; xx < bw; xx++) {
                        unsigned char *o = &g_tight[(yy * bw + xx) * 4];
                        const unsigned char *q = row + xx * 4;
                        unsigned char m = q[0] > q[1] ? q[0] : q[1];
                        o[0] = q[0]; o[1] = q[1]; o[2] = q[2]; o[3] = m > q[2] ? m : q[2];
                    }
                }
            } else {
                for (int yy = 0; yy < bh; yy++) {
                    const unsigned char *row = bits + (size_t)(bb.top + yy) * pitch;
                    for (int xx = 0; xx < bw; xx++)
                        memset(&g_tight[(yy * bw + xx) * 4], row[(bb.left + xx) * 4], 4);   // canal bleu = couverture
                }
            }
        }

        int px, py;
        if (atlas_pack(f, bw, bh, &px, &py)) {   // plein -> flush + retry geres dedans
            renderer_texture_update(f->atlas_tex, px, py, bw, bh, g_tight);
            g->u0 = (float)px / f->atlas_w;        g->v0 = (float)py / f->atlas_h;
            g->u1 = (float)(px + bw) / f->atlas_w; g->v1 = (float)(py + bh) / f->atlas_h;
            g->w  = (float)bw; g->h = (float)bh;
            // Position relative au curseur : le glyphe a ete dessine a (baseX, baseY) =
            // (MARGIN, ascent+MARGIN). La ligne demarre a y = baseY - ascent = MARGIN.
            g->offset_x = (float)(bb.left - GLYPH_MARGIN);
            g->offset_y = (float)(bb.top  - GLYPH_MARGIN);
            g->color    = color ? 1 : sub ? 2 : 0;
        }
    }
}

static IDWriteFontFace *fallback_face(Font *f, UINT32 cp, UINT16 *gi_out);   // cf. plus bas

// Renvoie le glyphe d'un codepoint, en le rasterisant + ajoutant a l'atlas si besoin.
static Glyph *font_get_glyph(Font *f, unsigned int cp) {
    // Cache : table plate pour le BMP (voie chaude), table de hachage au-dela (emoji).
    int astral = (cp >= 0x10000);
    if (astral) {
        int found = 0, slot = astral_slot(f, cp, &found);
        if (found) return &f->glyphs[f->astral_val[slot]];
        if (slot < 0) font_atlas_flush(f);   // table pleine -> on repart a zero
    } else {
        int idx0 = f->lookup[cp];
        if (idx0 >= 0) return &f->glyphs[idx0];
    }
    if (f->glyph_count >= FONT_MAX_GLYPHS) font_atlas_flush(f);   // cache plein -> repart a zero

    Glyph g = {0};
    IDWriteFontFace *face = (IDWriteFontFace *)f->dw_face;

    UINT32 codepoint = cp;
    UINT16 gi = 0;
    face->GetGlyphIndices(&codepoint, 1, &gi);

    // .notdef (gi == 0) : le caractere n'est pas dans la police de texte -> re-tenter sur la
    // face EMOJI. C'est ce qui fait apparaitre les emoji des noms de fichiers au lieu du
    // rectangle de remplacement. Les metriques d'avance suivent la face RETENUE.
    if (gi == 0 && f->dw_emoji_face) {
        IDWriteFontFace *ef = (IDWriteFontFace *)f->dw_emoji_face;
        UINT16 egi = 0;
        ef->GetGlyphIndices(&codepoint, 1, &egi);
        if (egi != 0) { face = ef; gi = egi; }
    }
    // Toujours absent : ideogrammes, kana, hangul... -> repli systeme (cf. fallback_face).
    // Avant lui, ces caracteres sortaient en rectangle -- un nom de fichier chinois illisible.
    if (gi == 0) {
        UINT16 fgi = 0;
        IDWriteFontFace *ff = fallback_face(f, codepoint, &fgi);
        if (ff) { face = ff; gi = fgi; }
    }

    // Avance : design units -> pixels, arrondie a l'entier. Le gain de qualite vient de
    // la rasterisation, pas du sous-pixel (placement entier dans l'atlas).
    DWRITE_FONT_METRICS fm;
    face->GetMetrics(&fm);
    float scale = f->em_size / (float)fm.designUnitsPerEm;
    DWRITE_GLYPH_METRICS gm;
    if (FAILED(face->GetDesignGlyphMetrics(&gi, 1, &gm, FALSE)))
        gm.advanceWidth = 0;
    g.advance = (float)(int)((float)gm.advanceWidth * scale + 0.5f);

    raster_glyph_index(f, face, gi, &g);

    // Memoriser (meme un glyphe vide, ex. espace), pour ne pas re-tenter chaque frame. Les
    // index sont relus APRES la rasterisation : celle-ci a pu vider l'atlas (donc les tables).
    int idx = (f->glyph_count < FONT_MAX_GLYPHS) ? f->glyph_count++ : 0;
    f->glyphs[idx] = g;
    if (astral) {
        int found2 = 0, slot2 = astral_slot(f, cp, &found2);
        if (slot2 >= 0) { f->astral_key[slot2] = cp; f->astral_val[slot2] = idx; }
    } else {
        f->lookup[cp] = idx;
    }
    return &f->glyphs[idx];
}

// Le glyphe d'un codepoint dans la face a CHASSE FIXE (BMP seulement : au-dela, et quand la
// face ne l'a pas, c'est le glyphe de texte -- un caractere lisible vaut mieux qu'un rectangle).
static Glyph *font_get_glyph_mono(Font *f, unsigned int cp) {
    if (!f->dw_mono_face || cp >= 0x10000) return font_get_glyph(f, cp);
    int idx0 = f->mono_lookup[cp];
    if (idx0 >= 0) return &f->glyphs[idx0];
    IDWriteFontFace *face = (IDWriteFontFace *)f->dw_mono_face;
    UINT32 codepoint = cp;
    UINT16 gi = 0;
    face->GetGlyphIndices(&codepoint, 1, &gi);
    if (gi == 0) return font_get_glyph(f, cp);
    if (f->glyph_count >= FONT_MAX_GLYPHS) font_atlas_flush(f);

    Glyph g = {0};
    DWRITE_FONT_METRICS fm;
    face->GetMetrics(&fm);
    float scale = f->em_size / (float)fm.designUnitsPerEm;
    DWRITE_GLYPH_METRICS gm;
    if (FAILED(face->GetDesignGlyphMetrics(&gi, 1, &gm, FALSE))) gm.advanceWidth = 0;
    g.advance = (float)(int)((float)gm.advanceWidth * scale + 0.5f);
    raster_glyph_index(f, face, gi, &g);
    int idx = (f->glyph_count < FONT_MAX_GLYPHS) ? f->glyph_count++ : 0;
    f->glyphs[idx] = g;
    f->mono_lookup[cp] = idx;
    return &f->glyphs[idx];
}

// Case de la cle (police `slot`, index `gi`) dans la table de la voie shaping : meme principe
// qu'astral_slot. -1 = table pleine.
static int shaped_slot(Font *f, int slot, UINT16 gi, int *found) {
    unsigned int key = ((unsigned int)(slot + 1) << 16) | gi;
    unsigned int i = (key * 2654435761u) & (FONT_SHAPED_SLOTS - 1);
    for (int probe = 0; probe < FONT_SHAPED_SLOTS; probe++) {
        if (f->shaped_key[i] == key) { *found = 1; return (int)i; }
        if (f->shaped_key[i] == 0)   { *found = 0; return (int)i; }
        i = (i + 1) & (FONT_SHAPED_SLOTS - 1);
    }
    *found = 0;
    return -1;
}

// Renvoie le glyphe d'INDEX `gi` de la police `slot` (voie shaping). Advance = 0 (le shaper
// fournit la sienne).
static Glyph *glyph_by_index(Font *f, int slot, UINT16 gi) {
    int found = 0, cell = shaped_slot(f, slot, gi, &found);
    if (found) return &f->glyphs[f->shaped_val[cell]];
    if (cell < 0 || f->glyph_count >= FONT_MAX_GLYPHS) font_atlas_flush(f);

    Glyph g = {0};
    raster_glyph_index(f, f->run_faces[slot], gi, &g);
    // Index relus APRES la rasterisation : elle a pu vider l'atlas (donc les tables).
    int idx = (f->glyph_count < FONT_MAX_GLYPHS) ? f->glyph_count++ : 0;
    f->glyphs[idx] = g;
    cell = shaped_slot(f, slot, gi, &found);
    if (cell >= 0) { f->shaped_key[cell] = ((unsigned int)(slot + 1) << 16) | gi; f->shaped_val[cell] = idx; }
    return &f->glyphs[idx];
}

// Rasterise (si besoin) le glyphe d'icone `cp` depuis la 2e face, dans l'atlas. On centre
// le bitmap a l'emission (pas d'alignement baseline -> on ne garde que w/h/UV). Cache lineaire.
static Glyph *icon_glyph(Font *f, unsigned int cp) {
    for (int i = 0; i < f->icon_count; i++) if (f->icon_cps[i] == cp) return &f->icon_glyphs[i];

    Glyph g = {0};
    IDWriteFontFace *face = (IDWriteFontFace *)f->dw_icon_face;
    if (face) {
        UINT32 c = cp; UINT16 gi = 0;
        face->GetGlyphIndices(&c, 1, &gi);
        if (gi != 0) {   // gi == 0 = .notdef -> l'icone n'existe pas dans cette police
            IDWriteBitmapRenderTarget *rt     = (IDWriteBitmapRenderTarget *)f->dw_rt;
            IDWriteRenderingParams    *params = (IDWriteRenderingParams *)f->dw_params_gray;
            HDC dc = rt->GetMemoryDC();
            PatBlt(dc, 0, 0, RT_W, RT_H, BLACKNESS);

            DWRITE_GLYPH_RUN run = {0};
            run.fontFace = face; run.fontEmSize = f->icon_em; run.glyphCount = 1; run.glyphIndices = &gi;
            RECT bb = {0, 0, 0, 0};
            rt->DrawGlyphRun((float)GLYPH_MARGIN, f->icon_em + (float)GLYPH_MARGIN,
                             DWRITE_MEASURING_MODE_NATURAL, &run, params, RGB(255, 255, 255), &bb);
            GdiFlush();

            int bw = bb.right - bb.left, bh = bb.bottom - bb.top;
            if (bw > 0 && bh > 0 && bw <= RT_W && bh <= RT_H) {
                HBITMAP hbm = (HBITMAP)GetCurrentObject(dc, OBJ_BITMAP);
                DIBSECTION ds;
                if (GetObject(hbm, sizeof(ds), &ds) == sizeof(ds) && ds.dsBm.bmBits) {
                    const unsigned char *bits = (const unsigned char *)ds.dsBm.bmBits;
                    int pitch = ds.dsBm.bmWidthBytes;
                    for (int yy = 0; yy < bh; yy++) {
                        const unsigned char *row = bits + (size_t)(bb.top + yy) * pitch;
                        for (int xx = 0; xx < bw; xx++)
                            memset(&g_tight[(yy * bw + xx) * 4], row[(bb.left + xx) * 4], 4);
                    }
                    int px, py;
                    if (atlas_pack(f, bw, bh, &px, &py)) {   // plein -> flush + retry geres dedans
                        renderer_texture_update(f->atlas_tex, px, py, bw, bh, g_tight);
                        g.u0 = (float)px / f->atlas_w;        g.v0 = (float)py / f->atlas_h;
                        g.u1 = (float)(px + bw) / f->atlas_w; g.v1 = (float)(py + bh) / f->atlas_h;
                        g.w = (float)bw; g.h = (float)bh;
                    }
                }
            }
        }
    }

    int idx = (f->icon_count < 32) ? f->icon_count++ : 0;
    f->icon_cps[idx]    = cp;
    f->icon_glyphs[idx] = g;
    return &f->icon_glyphs[idx];
}

// Mode de shape d'un glyphe (cf. renderer.h) : gris teinte, emoji en couleur, ou sous-pixel.
static float glyph_mode(const Glyph *gl) { return gl->color == 1 ? 9.0f : gl->color == 2 ? 10.0f : 1.0f; }

// Culling/clamping CPU contre le rect de clip (defini dans ui.c, declare ici car ui.h
// n'a pas de linkage C++) : jette les shapes hors clip, reduit les autres a leur partie
// visible avec UV au prorata. Gros gain sur le texte des listes virtualisees.
extern "C" int shape_clip_clamp(Shape *s);

// --- Bande de rendu (cf. Font::band) ---
// Une police n'est lisible que dans la passe qui porte son atlas. Plutot que de compter sur
// chaque appelant pour choisir la bonne arene -- la "regle des bandes", violee a l'occasion --
// l'emission corrige d'elle-meme, et le signale pour qu'on corrige l'appel.
#include <intrin.h>
#pragma intrinsic(_ReturnAddress)
void (*font_band_report)(const Font *f, const Arena *got, const void *caller) = NULL;

static Arena *font_band_fix(Arena *arena, Font *f, const void *caller) {
    if (!f->band || arena == f->band) return arena;
    if (font_band_report) font_band_report(f, arena, caller);
    return f->band;
}

int font_emit_icon(Arena *arena, Font *f, unsigned int cp,
                   float bx, float by, float bw, float bh,
                   float r, float g, float b, float a,
                   float clip_x, float clip_y, float clip_w, float clip_h) {
    arena = font_band_fix(arena, f, _ReturnAddress());
    Glyph *gl = icon_glyph(f, cp);
    if (gl->w <= 0.0f || gl->h <= 0.0f) return 0;   // pas d'icone -> rien
    size_t save = arena->pos;
    Shape *s = arena_push_struct(arena, Shape);
    s->x = floorf(bx + (bw - gl->w) * 0.5f + 0.5f);   // centre, snappe au pixel
    s->y = floorf(by + (bh - gl->h) * 0.5f + 0.5f);
    s->w = gl->w; s->h = gl->h;
    s->r = r; s->g = g; s->b = b; s->a = a;
    s->radius_tl = s->radius_tr = s->radius_br = s->radius_bl = 0.0f;
    s->clip_x = clip_x; s->clip_y = clip_y; s->clip_w = clip_w; s->clip_h = clip_h;
    s->tex_u0 = gl->u0; s->tex_v0 = gl->v0; s->tex_u1 = gl->u1; s->tex_v1 = gl->v1;
    s->use_texture = 1.0f;   // glyphe monochrome (couverture) -> teinte par la couleur
    if (!shape_clip_clamp(s)) { arena_pop_to(arena, save); return 0; }
    return 1;
}

int font_emit_icon_sized(Arena *arena, Font *f, unsigned int cp,
                   float bx, float by, float bw, float bh, float target,
                   float r, float g, float b, float a,
                   float clip_x, float clip_y, float clip_w, float clip_h) {
    arena = font_band_fix(arena, f, _ReturnAddress());
    Glyph *gl = icon_glyph(f, cp);
    if (gl->w <= 0.0f || gl->h <= 0.0f) return 0;
    size_t save = arena->pos;
    float m  = gl->w > gl->h ? gl->w : gl->h;
    float sc = (m > 0.0f) ? (target / m) : 1.0f;
    if (sc > 1.0f) sc = 1.0f;                 // jamais agrandir (downscale bilineaire seulement)
    float gw = gl->w * sc, gh = gl->h * sc;
    Shape *s = arena_push_struct(arena, Shape);
    s->x = floorf(bx + (bw - gw) * 0.5f + 0.5f);
    s->y = floorf(by + (bh - gh) * 0.5f + 0.5f);
    s->w = gw; s->h = gh;
    s->r = r; s->g = g; s->b = b; s->a = a;
    s->radius_tl = s->radius_tr = s->radius_br = s->radius_bl = 0.0f;
    s->clip_x = clip_x; s->clip_y = clip_y; s->clip_w = clip_w; s->clip_h = clip_h;
    s->tex_u0 = gl->u0; s->tex_v0 = gl->v0; s->tex_u1 = gl->u1; s->tex_v1 = gl->v1;
    s->use_texture = 1.0f;
    if (!shape_clip_clamp(s)) { arena_pop_to(arena, save); return 0; }
    return 1;
}

// ======================= Shaping des ecritures complexes =======================
// L'arabe (et l'hebreu, les ecritures indiennes...) ne peut PAS se dessiner caractere par
// caractere : chaque lettre change de FORME selon ses voisines (initiale/mediane/finale/
// isolee), des ligatures fusionnent des lettres, et le texte se lit de droite a gauche.
// C'est le travail du SHAPER (IDWriteTextAnalyzer) : on lui donne le texte, il rend la
// liste des INDEX DE GLYPHES a dessiner + leurs avances. On garde la voie simple (rapide,
// par codepoint) pour le latin & co, et on ne paye le shaping que si le texte le requiert.

// Le texte contient-il des codepoints d'ecriture complexe (ou des controles bidi) ?
static int needs_shaping(const char *str) {
    for (const char *p = str; *p; ) {
        unsigned int cp = utf8_decode(&p);
        if (cp < 0x0590) continue;                       // latin/grec/cyrillique... : jamais
        if (cp <= 0x08FF) return 1;                      // hebreu, arabe, syriaque...
        if (cp >= 0x0900 && cp <= 0x0DFF) return 1;      // ecritures indiennes
        if (cp >= 0x0E00 && cp <= 0x0EFF) return 1;      // thai, lao (marques empilees)
        if (cp >= 0x0F00 && cp <= 0x109F) return 1;      // tibetain, birman
        if (cp >= 0x1700 && cp <= 0x1CFF) return 1;      // khmer, mongol, balinais, javanais...
        if (cp >= 0xA800 && cp <= 0xABFF) return 1;      // idem (extensions indiennes et d'Asie du Sud-Est)
        if (cp >= 0x11000 && cp <= 0x11FFF) return 1;   // brahmi, chakma, sharada... (hors BMP)
        // EMOJI composes : un seul dessin pour plusieurs codepoints (famille liee par ZWJ,
        // couleur de peau, drapeau = deux lettres regionales, touche 1, sous-drapeau) -- c'est
        // la police emoji qui les assemble, au shaping.
        if (cp == 0x20E3) return 1;                      // touche (keycap)
        if (cp >= 0xFE00 && cp <= 0xFE0F) return 1;      // selecteurs de variante (texte / emoji)
        if (cp >= 0x1F1E6 && cp <= 0x1F1FF) return 1;    // lettres regionales (drapeaux)
        if (cp >= 0x1F3FB && cp <= 0x1F3FF) return 1;    // couleurs de peau
        if (cp >= 0xE0020 && cp <= 0xE007F) return 1;    // etiquettes (drapeaux de regions)
        if (cp >= 0x200C && cp <= 0x200F) return 1;      // ZWNJ/ZWJ/LRM/RLM
        if (cp >= 0x202A && cp <= 0x202E) return 1;      // bidi embeddings
        if (cp >= 0x2066 && cp <= 0x2069) return 1;      // bidi isolates
        if (cp >= 0xFB1D && cp <= 0xFDFF) return 1;      // formes de presentation hebreu/arabe
        if (cp >= 0xFE70 && cp <= 0xFEFF) return 1;      // formes de presentation arabe B
    }
    return 0;
}

int font_needs_shaping(const char *str) { return str ? needs_shaping(str) : 0; }

#define SHAPE_MAX_CHARS  256   // un nom de fichier tient toujours (MAX_PATH < 260)
#define SHAPE_MAX_GLYPHS 512   // recommandation MS : 3*len/2+16

// IDWriteTextAnalysisSource : la "vue" que l'analyseur a de notre texte (acces + locale).
// Objets crees SUR LA PILE pour la duree d'un appel (l'analyse est synchrone, l'analyseur
// ne garde pas de reference) -> Release ne libere rien.
struct TextSource : IDWriteTextAnalysisSource {
    const wchar_t *text; UINT32 len; const wchar_t *locale;
    TextSource(const wchar_t *t, UINT32 l, const wchar_t *loc = L"") : text(t), len(l), locale(loc) {}
    // QI STRICTE : n'accepter que ce qu'on implemente. Repondre "oui" a tout faisait recevoir
    // a DirectWrite (repli de police) notre objet pour IDWriteTextAnalysisSource1, dont il
    // appelait une methode absente de notre table -- plantage dans DWrite.dll.
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void **obj) override {
        if (id == __uuidof(IUnknown) || id == __uuidof(IDWriteTextAnalysisSource)) { *obj = this; return S_OK; }
        *obj = NULL; return E_NOINTERFACE;
    }
    ULONG   STDMETHODCALLTYPE AddRef() override  { return 2; }
    ULONG   STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE GetTextAtPosition(UINT32 pos, const WCHAR **t, UINT32 *l) override {
        if (pos >= len) { *t = NULL; *l = 0; } else { *t = text + pos; *l = len - pos; }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetTextBeforePosition(UINT32 pos, const WCHAR **t, UINT32 *l) override {
        if (pos == 0 || pos > len) { *t = NULL; *l = 0; } else { *t = text; *l = pos; }
        return S_OK;
    }
    DWRITE_READING_DIRECTION STDMETHODCALLTYPE GetParagraphReadingDirection() override {
        return DWRITE_READING_DIRECTION_LEFT_TO_RIGHT;   // l'UI est LTR ; le bidi gere le reste
    }
    HRESULT STDMETHODCALLTYPE GetLocaleName(UINT32 pos, UINT32 *l, const WCHAR **loc) override {
        *l = len - pos; *loc = locale; return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetNumberSubstitution(UINT32 pos, UINT32 *l, IDWriteNumberSubstitution **s) override {
        *l = len - pos; *s = NULL; return S_OK;
    }
};

// --- Repli systeme ---------------------------------------------------------------------------
// La face qui porte `cp`, quand ni la police de texte ni celle des emoji ne l'ont. D'abord les
// faces deja trouvees (un GetGlyphIndices, rien de plus) : une fois une police japonaise choisie
// pour un nom, ses voisins y sont pris aussi, et le texte reste homogene. Sinon, le repli de
// Windows, sur ce seul caractere, dans la LANGUE de l'utilisateur : un meme ideogramme ne se
// dessine pas pareil en chinois et en japonais, c'est la langue qui tranche.
static IDWriteFontFace *fallback_face(Font *f, UINT32 cp, UINT16 *gi_out) {
    *gi_out = 0;
    for (int i = 0; i < f->fb_count; i++) {
        IDWriteFontFace *fc = (IDWriteFontFace *)f->fb_faces[i];
        UINT16 gi = 0;
        fc->GetGlyphIndices(&cp, 1, &gi);
        if (gi) { *gi_out = gi; return fc; }
    }
    if (!f->dw_fallback) return NULL;

    wchar_t w[2];
    UINT32 n = 1;
    if (cp >= 0x10000) {
        UINT32 v = cp - 0x10000;
        w[0] = (wchar_t)(0xD800 + (v >> 10)); w[1] = (wchar_t)(0xDC00 + (v & 0x3FF)); n = 2;
    } else {
        w[0] = (wchar_t)cp;
    }
    static wchar_t loc[LOCALE_NAME_MAX_LENGTH];
    static int     loc_ready;
    if (!loc_ready) { if (!GetUserDefaultLocaleName(loc, LOCALE_NAME_MAX_LENGTH)) loc[0] = 0; loc_ready = 1; }
    TextSource src(w, n, loc);
    UINT32 mapped = 0; IDWriteFont *mf = NULL; FLOAT sc = 1.0f;
    // Meme graisse que notre texte (semi-light) : le repli prend la variante voisine si la
    // police en a une, au lieu d'un ideogramme plus gras que les lettres autour.
    ((IDWriteFontFallback *)f->dw_fallback)->MapCharacters(&src, 0, n, NULL, f->family,
        DWRITE_FONT_WEIGHT_SEMI_LIGHT, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        &mapped, &mf, &sc);
    if (!mf) return NULL;
    IDWriteFontFace *fc = NULL;
    mf->CreateFontFace(&fc);
    mf->Release();
    if (!fc) return NULL;
    UINT16 gi = 0;
    fc->GetGlyphIndices(&cp, 1, &gi);
    if (!gi) { fc->Release(); return NULL; }
    // Gardee pour les caracteres suivants. Huit polices de repli distinctes dans une session,
    // c'est deja beaucoup : au-dela, la plus ancienne cede sa place.
    if (f->fb_count == 8) {
        ((IDWriteFontFace *)f->fb_faces[0])->Release();
        memmove(&f->fb_faces[0], &f->fb_faces[1], sizeof(f->fb_faces[0]) * 7);
        f->fb_count = 7;
    }
    f->fb_faces[f->fb_count++] = fc;
    *gi_out = gi;
    return fc;
}

// IDWriteTextAnalysisSink : recoit les resultats de l'analyse. On note, PAR CARACTERE,
// son script et son niveau bidi (pair = LTR, impair = RTL) -> decoupe en runs ensuite.
struct TextSink : IDWriteTextAnalysisSink {
    DWRITE_SCRIPT_ANALYSIS sa[SHAPE_MAX_CHARS];   // script de chaque caractere
    UINT8                  level[SHAPE_MAX_CHARS];// niveau bidi de chaque caractere
    TextSink() { memset(sa, 0, sizeof(sa)); memset(level, 0, sizeof(level)); }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void **obj) override {
        if (id == __uuidof(IUnknown) || id == __uuidof(IDWriteTextAnalysisSink)) { *obj = this; return S_OK; }
        *obj = NULL; return E_NOINTERFACE;
    }
    ULONG   STDMETHODCALLTYPE AddRef() override  { return 2; }
    ULONG   STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE SetScriptAnalysis(UINT32 pos, UINT32 n, const DWRITE_SCRIPT_ANALYSIS *a) override {
        for (UINT32 i = pos; i < pos + n && i < SHAPE_MAX_CHARS; i++) sa[i] = *a;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetBidiLevel(UINT32 pos, UINT32 n, UINT8, UINT8 resolved) override {
        for (UINT32 i = pos; i < pos + n && i < SHAPE_MAX_CHARS; i++) level[i] = resolved;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetLineBreakpoints(UINT32, UINT32, const DWRITE_LINE_BREAKPOINT *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetNumberSubstitution(UINT32, UINT32, IDWriteNumberSubstitution *) override { return S_OK; }
};

// Un glyphe shape, pret a poser : position RELATIVE a (0, haut de ligne), index et police.
typedef struct PlacedGlyph { UINT16 gi; UINT16 slot; float x, y; } PlacedGlyph;

// Deux faces sont-elles la MEME police ? DirectWrite rend souvent le meme objet pour la meme
// police, sans le promettre : a defaut, meme fichier (cle de reference) et meme index.
static int face_same(IDWriteFontFace *a, IDWriteFontFace *b) {
    if (a == b) return 1;
    if (a->GetIndex() != b->GetIndex() || a->GetSimulations() != b->GetSimulations()) return 0;
    IDWriteFontFile *fa = NULL, *fb = NULL;
    UINT32 n = 1;
    if (FAILED(a->GetFiles(&n, &fa)) || !fa) return 0;
    n = 1;
    if (FAILED(b->GetFiles(&n, &fb)) || !fb) { fa->Release(); return 0; }
    const void *ka = NULL, *kb = NULL; UINT32 la = 0, lb = 0;
    int same = SUCCEEDED(fa->GetReferenceKey(&ka, &la)) && SUCCEEDED(fb->GetReferenceKey(&kb, &lb)) &&
               la == lb && memcmp(ka, kb, la) == 0;
    fa->Release(); fb->Release();
    return same;
}

// Case de la police `font` parmi celles de la voie shaping (0 = police de texte). Pleine : la
// police de texte, en attendant la remise a zero qui ouvre le prochain shaping (cf. font_shape).
static int run_face_slot(Font *f, IDWriteFont *font) {
    IDWriteFontFace *fc = NULL;
    if (!font || FAILED(font->CreateFontFace(&fc)) || !fc) return 0;
    for (int i = 0; i < f->run_face_count; i++)
        if (face_same((IDWriteFontFace *)f->run_faces[i], fc)) { fc->Release(); return i; }
    if (f->run_face_count == FONT_RUN_FACES) { fc->Release(); return 0; }
    f->run_faces[f->run_face_count] = fc;
    return f->run_face_count++;
}

// --- Cache des chaines shapees ---
// Une liste redessine ses noms a chaque image, et chacun est mesure PUIS dessine : sans cache,
// repli + shaping deux fois par nom et par image. Le resultat ne depend que du texte (les
// positions, pas l'atlas) : il reste juste tant que les cases de police ne changent pas.
#define SHC_ENTRIES 128   // puissance de 2 (adressage direct par l'empreinte)
#define SHC_GLYPHS  96    // un nom de fichier courant ; au-dela, pas de cache
#define SHC_TEXT    256
typedef struct ShcEntry {
    int   n;
    float width;
    char  text[SHC_TEXT];   // "" = case vide
    PlacedGlyph g[SHC_GLYPHS];
} ShcEntry;

static unsigned int shc_hash(const char *s) {
    unsigned int h = 2166136261u;                     // FNV-1a
    for (; *s; s++) h = (h ^ (unsigned char)*s) * 16777619u;
    return h;
}

// Cases de police pleines : tout oublier (glyphes, atlas, chaines) et repartir de la seule
// police de texte. Rare -- une police par ecriture, seize ecritures dans une session.
static void run_faces_reset(Font *f) {
    for (int i = 1; i < f->run_face_count; i++) ((IDWriteFontFace *)f->run_faces[i])->Release();
    f->run_face_count = 1;
    if (f->shape_cache) memset(f->shape_cache, 0, sizeof(ShcEntry) * SHC_ENTRIES);
    font_atlas_flush(f);
}

// Shape `str` (UTF-8) : remplit `out` (positions relatives) et renvoie le nombre de
// glyphes ; *out_width = largeur totale. Voie complete : analyse de script + bidi ->
// decoupe en runs -> reordonnancement visuel -> GetGlyphs/GetGlyphPlacements par run.
static int font_shape(Font *f, const char *str, PlacedGlyph *out, float *out_width) {
    *out_width = 0.0f;

    // Analyseur cree a la demande, garde dans la Font (objet sans etat, reutilisable).
    if (!f->dw_analyzer) {
        IDWriteTextAnalyzer *an = NULL;
        ((IDWriteFactory *)f->dw_factory)->CreateTextAnalyzer(&an);
        if (!an) return 0;
        f->dw_analyzer = an;
    }
    IDWriteTextAnalyzer *analyzer = (IDWriteTextAnalyzer *)f->dw_analyzer;
    if (f->run_face_count == FONT_RUN_FACES) run_faces_reset(f);

    // UTF-8 -> UTF-16 (DirectWrite parle UTF-16).
    wchar_t wtext[SHAPE_MAX_CHARS];
    int wlen = MultiByteToWideChar(CP_UTF8, 0, str, -1, wtext, SHAPE_MAX_CHARS) - 1;
    if (wlen <= 0) return 0;

    // Analyse : scripts + niveaux bidi, notes par caractere dans le sink. La langue de
    // l'utilisateur sert au repli (un ideogramme se dessine differemment en chinois et en japonais).
    static wchar_t loc[LOCALE_NAME_MAX_LENGTH];
    static int     loc_ready;
    if (!loc_ready) { if (!GetUserDefaultLocaleName(loc, LOCALE_NAME_MAX_LENGTH)) loc[0] = 0; loc_ready = 1; }
    TextSource src(wtext, (UINT32)wlen, loc);
    TextSink   sink;
    if (FAILED(analyzer->AnalyzeScript(&src, 0, (UINT32)wlen, &sink))) return 0;
    analyzer->AnalyzeBidi(&src, 0, (UINT32)wlen, &sink);   // echec tolere : tout reste LTR

    // Decoupe en RUNS uniformes : meme script, meme niveau bidi, et meme POLICE. La police de
    // texte n'a ni le thai, ni le devanagari, ni les emoji : le repli de Windows dit, morceau par
    // morceau, quelle police porte quels caracteres (il garde ensemble ce qui forme un seul
    // dessin, une famille d'emoji par exemple). Decoupe AVANT le reordonnancement : des runs
    // de meme niveau RTL s'y inversent comme les autres.
    struct Run { UINT32 pos, len; UINT8 lvl; int slot; };
    Run runs[64]; int nruns = 0;
    IDWriteFontFallback *fb = (IDWriteFontFallback *)f->dw_fallback;
    for (int i = 0; i < wlen && nruns < 64; ) {
        int j = i + 1;
        while (j < wlen && sink.level[j] == sink.level[i] &&
               sink.sa[j].script == sink.sa[i].script) j++;
        for (int k = i; k < j && nruns < 64; ) {
            UINT32 mapped = (UINT32)(j - k);
            int slot = 0;
            if (fb) {
                IDWriteFont *mf = NULL; FLOAT sc = 1.0f;
                fb->MapCharacters(&src, (UINT32)k, (UINT32)(j - k), NULL, f->family,
                    DWRITE_FONT_WEIGHT_SEMI_LIGHT, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                    &mapped, &mf, &sc);
                if (mf) { slot = run_face_slot(f, mf); mf->Release(); }
                if (mapped == 0 || mapped > (UINT32)(j - k)) mapped = (UINT32)(j - k);
            }
            runs[nruns].pos = (UINT32)k; runs[nruns].len = mapped;
            runs[nruns].lvl = sink.level[i]; runs[nruns].slot = slot;
            nruns++; k += (int)mapped;
        }
        i = j;
    }

    // Reordonnancement VISUEL des runs (UAX#9 regle L2) : du niveau max vers 1, inverser
    // chaque sequence maximale de runs de niveau >= n. Ex. "abc ARABE def" : les runs
    // restent en place ; "ARABE1 ARABE2" : les deux runs RTL s'echangent.
    UINT8 maxlvl = 0;
    for (int i = 0; i < nruns; i++) if (runs[i].lvl > maxlvl) maxlvl = runs[i].lvl;
    for (UINT8 lv = maxlvl; lv >= 1; lv--) {
        for (int i = 0; i < nruns; ) {
            if (runs[i].lvl < lv) { i++; continue; }
            int j = i;
            while (j < nruns && runs[j].lvl >= lv) j++;
            for (int a2 = i, b2 = j - 1; a2 < b2; a2++, b2--) { Run t = runs[a2]; runs[a2] = runs[b2]; runs[b2] = t; }
            i = j;
        }
    }

    // Shaping de chaque run (dans l'ordre visuel), glyphes poses au fil du stylo.
    int   nout  = 0;
    float pen   = 0.0f;
    for (int rI = 0; rI < nruns; rI++) {
        Run *run = &runs[rI];
        int isRtl = run->lvl & 1;
        DWRITE_SCRIPT_ANALYSIS rsa = sink.sa[run->pos];
        IDWriteFontFace *face = (IDWriteFontFace *)f->run_faces[run->slot];

        UINT16 clusterMap[SHAPE_MAX_CHARS];
        DWRITE_SHAPING_TEXT_PROPERTIES  tprops[SHAPE_MAX_CHARS];
        UINT16 gids[SHAPE_MAX_GLYPHS];
        DWRITE_SHAPING_GLYPH_PROPERTIES gprops[SHAPE_MAX_GLYPHS];
        UINT32 nglyphs = 0;

        HRESULT hr = analyzer->GetGlyphs(wtext + run->pos, run->len, face, FALSE, (BOOL)isRtl,
                                         &rsa, L"", NULL, NULL, NULL, 0,
                                         SHAPE_MAX_GLYPHS, clusterMap, tprops, gids, gprops, &nglyphs);
        if (FAILED(hr) || nglyphs == 0) continue;

        float advances[SHAPE_MAX_GLYPHS];
        DWRITE_GLYPH_OFFSET offsets[SHAPE_MAX_GLYPHS];
        hr = analyzer->GetGlyphPlacements(wtext + run->pos, clusterMap, tprops, run->len,
                                          gids, gprops, nglyphs, face, f->em_size,
                                          FALSE, (BOOL)isRtl, &rsa, L"", NULL, NULL, 0,
                                          advances, offsets);
        if (FAILED(hr)) continue;
        // Avances arrondies UNE A UNE, comme la voie simple : sans cela, le latin d'une chaine
        // shapee (le "empile" d'un nom thai) s'espacait autrement que le meme mot ailleurs.
        for (UINT32 i = 0; i < nglyphs; i++) advances[i] = floorf(advances[i] + 0.5f);

        float run_w = 0.0f;
        for (UINT32 i = 0; i < nglyphs; i++) run_w += advances[i];

        // Pose des glyphes. GetGlyphs livre les glyphes en ordre LOGIQUE ; pour un run
        // RTL on les empile donc de DROITE (debut logique) vers la gauche. advanceOffset
        // pousse dans le sens d'avance du run (gauche pour RTL) ; ascenderOffset vers le haut.
        float cum = 0.0f;
        for (UINT32 i = 0; i < nglyphs && nout < SHAPE_MAX_GLYPHS; i++) {
            float gx = isRtl ? (pen + run_w - cum - advances[i] - offsets[i].advanceOffset)
                             : (pen + cum + offsets[i].advanceOffset);
            out[nout].gi   = gids[i];
            out[nout].slot = (UINT16)run->slot;
            out[nout].x    = gx;
            out[nout].y  = -offsets[i].ascenderOffset;
            nout++;
            cum += advances[i];
        }
        pen += run_w;
    }
    *out_width = pen;
    return nout;
}

// font_shape, derriere le cache des chaines (cf. ShcEntry).
static int font_shape_cached(Font *f, const char *str, PlacedGlyph *out, float *out_width) {
    size_t len = strlen(str);
    ShcEntry *e = NULL;
    if (len < SHC_TEXT) {
        if (!f->shape_cache) f->shape_cache = calloc(SHC_ENTRIES, sizeof(ShcEntry));
        if (f->shape_cache) {
            e = (ShcEntry *)f->shape_cache + (shc_hash(str) & (SHC_ENTRIES - 1));
            if (strcmp(e->text, str) == 0 && e->text[0]) {
                memcpy(out, e->g, sizeof(PlacedGlyph) * (size_t)e->n);
                *out_width = e->width;
                return e->n;
            }
        }
    }
    // (Une remise a zero des polices au debut de ce shaping vide le cache : la case reste bonne.)
    int n = font_shape(f, str, out, out_width);
    if (e && n <= SHC_GLYPHS) {
        memcpy(e->text, str, len + 1);
        e->n = n;
        e->width = *out_width;
        memcpy(e->g, out, sizeof(PlacedGlyph) * (size_t)n);
    }
    return n;
}

// Emission de texte shape : pose chaque glyphe (rasterise par INDEX, cache lookup_gi).
static int font_emit_text_shaped(Arena *arena, Font *f, const char *str,
                                 float x, float y_top,
                                 float r, float g, float b, float a,
                                 float clip_x, float clip_y, float clip_w, float clip_h) {
    PlacedGlyph pg[SHAPE_MAX_GLYPHS];
    float width = 0.0f;
    int n = font_shape_cached(f, str, pg, &width);

    x     = floorf(x + 0.5f);
    y_top = floorf(y_top + 0.5f);

    int count = 0;
    for (int i = 0; i < n; i++) {
        Glyph *gl = glyph_by_index(f, pg[i].slot, pg[i].gi);
        if (gl->w <= 0.0f || gl->h <= 0.0f) continue;
        size_t save = arena->pos;
        Shape *s = arena_push_struct(arena, Shape);
        s->x = floorf(x + pg[i].x + gl->offset_x + 0.5f);
        s->y = floorf(y_top + pg[i].y + gl->offset_y + 0.5f);
        s->w = gl->w; s->h = gl->h;
        s->r = r; s->g = g; s->b = b; s->a = a;
        s->radius_tl = s->radius_tr = s->radius_br = s->radius_bl = 0.0f;
        s->clip_x = clip_x; s->clip_y = clip_y; s->clip_w = clip_w; s->clip_h = clip_h;
        s->tex_u0 = gl->u0; s->tex_v0 = gl->v0; s->tex_u1 = gl->u1; s->tex_v1 = gl->v1;
        s->use_texture = glyph_mode(gl);
        if (shape_clip_clamp(s)) count++;
        else arena_pop_to(arena, save);
    }
    return count;
}

int font_emit_text(Arena *arena, Font *f, const char *str,
                   float x, float y_top,
                   float r, float g, float b, float a,
                   float clip_x, float clip_y, float clip_w, float clip_h) {
    arena = font_band_fix(arena, f, _ReturnAddress());
    if (needs_shaping(str))
        return font_emit_text_shaped(arena, f, str, x, y_top, r, g, b, a,
                                     clip_x, clip_y, clip_w, clip_h);
    int count = 0;

    // Pixel-snapping : on aligne l'origine du texte sur la grille de pixels. Comme
    // offset_x/offset_y et advance sont entiers, tous les glyphes tombent alors sur des
    // positions entieres -> le filtrage bilineaire de l'atlas ne floute plus le texte.
    x     = floorf(x + 0.5f);
    y_top = floorf(y_top + 0.5f);
    float pen_x = x;

    for (const char *p = str; *p; ) {
        unsigned int cp = utf8_decode(&p);
        if (cp < 32) continue;                  // caracteres de controle
        Glyph *gl = font_get_glyph(f, cp);

        if (gl->w > 0.0f && gl->h > 0.0f) {
            size_t save = arena->pos;
            Shape *s = arena_push_struct(arena, Shape);
            s->x = pen_x + gl->offset_x;  s->y = y_top + gl->offset_y;
            s->w = gl->w;                 s->h = gl->h;
            s->r = r; s->g = g; s->b = b; s->a = a;
            s->radius_tl = s->radius_tr = s->radius_br = s->radius_bl = 0.0f;
            s->clip_x = clip_x; s->clip_y = clip_y; s->clip_w = clip_w; s->clip_h = clip_h;
            s->tex_u0 = gl->u0; s->tex_v0 = gl->v0;
            s->tex_u1 = gl->u1; s->tex_v1 = gl->v1;
            s->use_texture = glyph_mode(gl);   // emoji : ses couleurs, pas celle du texte
            if (shape_clip_clamp(s)) count++;          // glyphe (partiellement) visible
            else arena_pop_to(arena, save);            // hors clip -> shape retiree
        }
        pen_x += gl->advance;
    }
    return count;
}

int font_emit_text_mono(Arena *arena, Font *f, const char *str,
                        float x, float y_top,
                        float r, float g, float b, float a,
                        float clip_x, float clip_y, float clip_w, float clip_h) {
    arena = font_band_fix(arena, f, _ReturnAddress());
    int count = 0;
    x     = floorf(x + 0.5f);
    y_top = floorf(y_top + 0.5f);
    float pen_x = x;
    for (const char *p = str; *p; ) {
        unsigned int cp = utf8_decode(&p);
        if (cp < 32) continue;
        Glyph *gl = font_get_glyph_mono(f, cp);
        if (gl->w > 0.0f && gl->h > 0.0f) {
            size_t save = arena->pos;
            Shape *s = arena_push_struct(arena, Shape);
            s->x = pen_x + gl->offset_x;  s->y = y_top + gl->offset_y;
            s->w = gl->w;                 s->h = gl->h;
            s->r = r; s->g = g; s->b = b; s->a = a;
            s->radius_tl = s->radius_tr = s->radius_br = s->radius_bl = 0.0f;
            s->clip_x = clip_x; s->clip_y = clip_y; s->clip_w = clip_w; s->clip_h = clip_h;
            s->tex_u0 = gl->u0; s->tex_v0 = gl->v0;
            s->tex_u1 = gl->u1; s->tex_v1 = gl->v1;
            s->use_texture = glyph_mode(gl);   // emoji : ses couleurs, pas celle du texte
            if (shape_clip_clamp(s)) count++;
            else arena_pop_to(arena, save);
        }
        pen_x += gl->advance;
    }
    return count;
}

float font_text_width_mono(Font *f, const char *str) {
    float w = 0.0f;
    for (const char *p = str; *p; ) {
        unsigned int cp = utf8_decode(&p);
        if (cp < 32) continue;
        w += font_get_glyph_mono(f, cp)->advance;
    }
    return w;
}

float font_text_width(Font *f, const char *str) {
    if (needs_shaping(str)) {
        // La largeur d'un texte complexe ne peut venir QUE du shaper (les formes
        // contextuelles/ligatures changent les avances). Plus couteux que la voie
        // simple -> reserve aux chaines qui le requierent vraiment.
        PlacedGlyph pg[SHAPE_MAX_GLYPHS];
        float width = 0.0f;
        font_shape_cached(f, str, pg, &width);
        return width;
    }
    float w = 0.0f;
    for (const char *p = str; *p; ) {
        unsigned int cp = utf8_decode(&p);
        if (cp < 32) continue;
        w += font_get_glyph(f, cp)->advance;
    }
    return w;
}
