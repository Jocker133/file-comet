// app/webui.c -- version web de l'interface (voir webui.h).

#include <string.h>
#include "webui.h"
#include "app.h"        // g_dpi_scale
#include "ui.h"         // push_rect, push_ring4, push_line
#include "font.h"
#include "ui_frame.h"   // g_mouse_x/y, g_frame_arena, g_font
#include "i18n.h"
#include "widgets.h"    // push_card (carte du menu "Nouveau")
#include "tooltip.h"    // infobulles des boutons a icone seule
#include "commands.h"   // raccourci effectif d'une commande (infobulles)

int g_web_ui = 0;

float webui_bar_h(void) { return g_web_ui ? 60.0f * g_dpi_scale : 0.0f; }
float top_band_h(void)  { return g_web_ui ? webui_bar_h() : LEAF_TAB_H; }

// --- Palettes ----------------------------------------------------------------------------------
// Fond gris tres clair, cartes blanches, accent violet ; en sombre, la meme chose dans la nuit.
// Les surfaces : base = fond de la fenetre (et de la barre laterale, posee dessus), panel = les
// cartes (liste, barre d'application, menus).
static const Theme s_web[2] = {
    {
        .name = "Web",
        .base       = { 0.961f, 0.965f, 0.973f, 1.0f },   // #F5F6F8
        .sidebar    = { 0.961f, 0.965f, 0.973f, 1.0f },
        .panel      = { 1.00f, 1.00f, 1.00f, 1.0f },
        .accent     = { 0.333f, 0.322f, 0.851f, 1.0f },   // #5552D9
        .accent_dim = { 0.929f, 0.929f, 0.988f, 1.0f },   // #EDEDFC
        .hover      = { 0.333f, 0.322f, 0.851f, 0.06f },
        .stripe       = { 0.00f, 0.00f, 0.00f, 0.03f },
        .row_rule     = { 0.00f, 0.00f, 0.00f, 0.06f },
        .scroll_track = { 0.00f, 0.00f, 0.00f, 0.0f },
        .menu_bg    = { 1.00f, 1.00f, 1.00f, 1.0f },
        .separator  = { 0.890f, 0.902f, 0.925f, 1.0f },   // #E3E6EC
        .text       = { 0.078f, 0.094f, 0.141f, 1.0f },   // #141824
        .text_dim   = { 0.373f, 0.408f, 0.471f, 1.0f },   // #5F6878
        .text_faint = { 0.541f, 0.576f, 0.639f, 1.0f },   // #8A93A3
        .dir        = { 0.078f, 0.094f, 0.141f, 1.0f },
        .file       = { 0.078f, 0.094f, 0.141f, 1.0f },
        .round      = 1.75f,                              // coins nettement plus ronds
        .card_edge  = { 0.890f, 0.902f, 0.925f, 1.0f },   // #E3E6EC, le filet des cartes
        .lit_soft   = 1,
    },
    {
        .name = "Web",
        .base       = { 0.055f, 0.063f, 0.082f, 1.0f },   // #0E1015
        .sidebar    = { 0.055f, 0.063f, 0.082f, 1.0f },
        .panel      = { 0.090f, 0.102f, 0.129f, 1.0f },   // #171A21
        .accent     = { 0.486f, 0.478f, 0.949f, 1.0f },   // #7C7AF2
        .accent_dim = { 0.161f, 0.169f, 0.302f, 1.0f },   // #292B4D
        .hover      = { 1.00f, 1.00f, 1.00f, 0.05f },
        .stripe       = { 1.00f, 1.00f, 1.00f, 0.006f },
        .row_rule     = { 1.00f, 1.00f, 1.00f, 0.012f },
        .scroll_track = { 1.00f, 1.00f, 1.00f, 0.03f },
        .menu_bg    = { 0.118f, 0.133f, 0.169f, 1.0f },   // #1E222B
        .separator  = { 0.165f, 0.184f, 0.227f, 1.0f },   // #2A2F3A
        .text       = { 0.906f, 0.914f, 0.933f, 1.0f },   // #E7E9EE
        .text_dim   = { 0.604f, 0.639f, 0.706f, 1.0f },   // #9AA3B4
        .text_faint = { 0.420f, 0.451f, 0.522f, 1.0f },   // #6B7385
        .dir        = { 0.906f, 0.914f, 0.933f, 1.0f },
        .file       = { 0.906f, 0.914f, 0.933f, 1.0f },
        .round      = 1.75f,
        .card_edge  = { 0.188f, 0.208f, 0.255f, 1.0f },   // #303541, un cran au-dessus des filets
        .lit_soft   = 1,
    },
};

static Color wmix(Color a, Color b, float k) {
    return (Color){ a.r + (b.r - a.r) * k, a.g + (b.g - a.g) * k, a.b + (b.b - a.b) * k, 1.0f };
}

// La palette web d'un theme : la FORME et les voiles du modele web (clair ou sombre selon le
// theme), les couleurs du THEME -- ses fonds, son texte, son accent. Chaque theme a ainsi sa
// version web (Pollux reste ambre, Eridanus sarcelle) au lieu d'un seul violet pour tous.
// Calculee une fois par theme et gardee : theme() est appele a chaque image.
const Theme *webui_theme(const Theme *base) {
    static Theme       cache[32];
    static const Theme *key[32];
    static int          n;
    for (int i = 0; i < n; i++) if (key[i] == base) return &cache[i];
    const Color p = base->panel;
    int dark = 0.299f * p.r + 0.587f * p.g + 0.114f * p.b < 0.5f;
    if (n >= 32) return &s_web[dark ? 1 : 0];
    const Color W = { 1, 1, 1, 1 }, K = { 0, 0, 0, 1 };
    Theme t = s_web[dark ? 1 : 0];
    t.panel = base->panel;
    t.text = t.dir = t.file = base->text;
    if (dark) {
        t.base = t.sidebar = wmix(base->base, K, 0.35f);       // le fond, un cran sous les cartes
        t.text_dim   = wmix(base->text, base->panel, 0.38f);
        t.text_faint = wmix(base->text, base->panel, 0.58f);
        // A peine eclairci : lisible en texte sur le sombre, sans perdre le BLANC qu'on pose dessus
        // (bouton Nouveau, ligne selectionnee) -- a 30 %, ce blanc ne se lisait plus.
        t.accent     = wmix(base->accent, W, 0.12f);
        t.accent_dim = wmix(base->panel, base->accent, 0.28f);
        t.menu_bg    = wmix(base->panel, base->text, 0.04f);
        t.separator  = wmix(base->panel, base->text, 0.11f);
        t.card_edge  = wmix(base->panel, base->text, 0.16f);
    } else {
        t.base = t.sidebar = wmix(base->base, (Color){ 0.86f, 0.88f, 0.91f, 1.0f }, 0.30f);
        t.text_dim   = wmix(base->text, base->panel, 0.35f);
        t.text_faint = wmix(base->text, base->panel, 0.55f);
        t.accent     = base->accent;
        t.accent_dim = wmix(base->panel, base->accent, 0.10f);
        t.menu_bg    = base->panel;
        t.separator  = wmix(base->panel, base->text, 0.11f);
        t.card_edge  = t.separator;
    }
    t.hover = dark ? (Color){ 1, 1, 1, 0.05f } : (Color){ t.accent.r, t.accent.g, t.accent.b, 0.06f };
    key[n] = base; cache[n] = t;
    return &cache[n++];
}

// --- Barre d'application -------------------------------------------------------------------
// Rectangles de la derniere image (clics : webui_bar_hit).
typedef struct { float x, y, w, h; } WRect;
static WRect s_r[6];   // indexes par WEBHIT_*

static int in_rect(const WRect *r, float x, float y) {
    return r->w > 0.0f && x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h;
}

// Bouton : fond (plein ou contour), survol, icone puis libelle eventuels. Renvoie les formes.
static int web_button(const Theme *th, WRect r, int filled, unsigned icon, const char *label,
                      float clw, float clh) {
    const float s = g_dpi_scale, rad = 10.0f * s;
    int n = 0, hov = in_rect(&r, (float)g_mouse_x, (float)g_mouse_y);
    Color fg = filled ? (Color){ 1, 1, 1, 1 } : th->text;
    if (filled) {
        Color bg = th->accent;
        if (hov) { bg.r *= 0.9f; bg.g *= 0.9f; bg.b *= 0.9f; }
        n += push_rect(&g_frame_arena, r.x, r.y, r.w, r.h, COL(bg), rad, 0, 0, clw, clh);
    } else {
        Color bg = hov ? th->base : th->panel;
        n += push_rect(&g_frame_arena, r.x, r.y, r.w, r.h, COL(bg), rad, 0, 0, clw, clh);
        Color bd = th->separator;
        n += push_ring4(&g_frame_arena, r.x, r.y, r.w, r.h, COL(bd), rad, rad, rad, rad, 1.0f * s, 0, 0, clw, clh);
    }
    float lw = label ? font_text_width(&g_font, label) : 0.0f;
    float iw = icon ? 18.0f * s : 0.0f, gap = (icon && label) ? 8.0f * s : 0.0f;
    float cx = r.x + (r.w - (iw + gap + lw)) * 0.5f;
    if (icon)
        n += font_emit_icon_sized(&g_frame_arena, &g_font, icon, cx, r.y, iw, r.h, 15.0f * s, COL(fg),
                                  r.x, r.y, r.w, r.h);
    if (label)
        n += font_emit_text(&g_frame_arena, &g_font, label, cx + iw + gap, r.y + (r.h - g_font.line_height) * 0.5f,
                            COL(fg), r.x, r.y, r.w, r.h);
    return n;
}

#define WICON_PLUS     0xE710
#define WICON_SPLIT    0xE8A9   // vue en colonnes
#define WICON_SETTINGS 0xE713
#define WICON_SEARCH   0xE721
#define WICON_FOLDER   0xE8B7   // explorateur de fichiers
#define WICON_GLOBE    0xE774   // version web

int webui_draw_bar(const Theme *th, int w, int h, float x0, float x1) {
    memset(s_r, 0, sizeof(s_r));
    if (!g_web_ui) return 0;
    const float s = g_dpi_scale, bh = webui_bar_h(), fw = (float)w, fh = (float)h;
    int n = 0;
    // Fond de carte + filet bas.
    n += push_rect(&g_frame_arena, 0, 0, fw, bh, COL(th->panel), 0, 0, 0, fw, fh);
    n += push_rect(&g_frame_arena, 0, bh - 1.0f, fw, 1.0f, COL(th->separator), 0, 0, 0, fw, fh);

    // Logo : la comete (tete + deux traits de queue) et le nom.
    float lx = x0, cy = bh * 0.5f;
    Color ac = th->accent, t1 = ac, t2 = ac;
    t1.a = 0.35f; t2.a = 0.6f;
    n += push_line(&g_frame_arena, lx + 2.0f * s, cy + 11.0f * s, lx + 14.0f * s, cy - 1.0f * s, 3.0f * s, COL(t1), 0, 0, fw, fh);
    n += push_line(&g_frame_arena, lx + 7.0f * s, cy + 11.0f * s, lx + 16.0f * s, cy + 2.0f * s, 2.0f * s, COL(t2), 0, 0, fw, fh);
    n += push_rect(&g_frame_arena, lx + 13.0f * s, cy - 11.0f * s, 12.0f * s, 12.0f * s, COL(ac), 6.0f * s, 0, 0, fw, fh);
    const char *name = "File Comet";
    float nx = lx + 34.0f * s;
    n += font_emit_text(&g_frame_arena, &g_font, name, nx, cy - g_font.line_height * 0.5f, COL(th->text), 0, 0, fw, fh);
    float logo_r = nx + font_text_width(&g_font, name) + 24.0f * s;

    // Boutons a droite, de droite a gauche : bascule | Options, Diviser, Nouveau.
    float btn_h = 40.0f * s, by = (bh - btn_h) * 0.5f, gap = 8.0f * s, x = x1;
    const char *sw = tr(STR_WEB_TO_CLASSIC);
    float sww = 18.0f * s + 8.0f * s + font_text_width(&g_font, sw) + 28.0f * s;
    x -= sww;
    s_r[WEBHIT_SWITCH] = (WRect){ x, by, sww, btn_h };
    n += web_button(th, s_r[WEBHIT_SWITCH], 0, WICON_FOLDER, sw, fw, fh);
    x -= 12.0f * s;
    n += push_rect(&g_frame_arena, x, by + 8.0f * s, 1.0f, btn_h - 16.0f * s, COL(th->separator), 0, 0, 0, fw, fh);
    x -= 12.0f * s + btn_h;
    s_r[WEBHIT_OPTIONS] = (WRect){ x, by, btn_h, btn_h };
    n += web_button(th, s_r[WEBHIT_OPTIONS], 0, WICON_SETTINGS, NULL, fw, fh);
    x -= gap + btn_h;
    s_r[WEBHIT_SPLIT] = (WRect){ x, by, btn_h, btn_h };
    n += web_button(th, s_r[WEBHIT_SPLIT], 0, WICON_SPLIT, NULL, fw, fh);
    // Boutons a icone seule : ce qu'ils font, et leur raccourci, au survol.
    {
        static const struct { int hit; const char *key, *cmd; int label; } tips[2] = {
            { WEBHIT_SPLIT,   "web.split",   "panel.splitv", STR_CMDA_SPLITV },
            { WEBHIT_OPTIONS, "web.options", "ui.options",   STR_HAM_OPTIONS },
        };
        for (int i = 0; i < 2; i++) {
            const WRect *r = &s_r[tips[i].hit];
            if (!in_rect(r, (float)g_mouse_x, (float)g_mouse_y)) continue;
            if (tooltip_hover(tips[i].key, r->x, r->y + r->h + 6.0f * s, TT_BELOW)) {
                char sc[48];
                command_shortcut_id(tips[i].cmd, sc, (int)sizeof(sc));
                tooltip_cmd("", tr(tips[i].label), sc, NULL);
            }
        }
    }
    const char *nw = tr(STR_WEB_NEW);
    float nww = 15.0f * s + 8.0f * s + font_text_width(&g_font, nw) + 32.0f * s;
    x -= gap + nww;
    s_r[WEBHIT_NEW] = (WRect){ x, by, nww, btn_h };
    n += web_button(th, s_r[WEBHIT_NEW], 1, WICON_PLUS, nw, fw, fh);

    // Recherche : au centre de ce qui reste, entre le logo et les boutons. Un CHAMP en
    // apparence, une porte en fait : le clic ouvre "Aller a", qui cherche dossiers et fichiers.
    float avail_l = logo_r, avail_r = x - 24.0f * s;
    float sw2 = avail_r - avail_l;
    if (sw2 > 620.0f * s) sw2 = 620.0f * s;
    if (sw2 > 160.0f * s) {
        float sx = avail_l + ((avail_r - avail_l) - sw2) * 0.5f, sh = 42.0f * s, sy = (bh - sh) * 0.5f;
        WRect r = { sx, sy, sw2, sh };
        s_r[WEBHIT_SEARCH] = r;
        int hov = in_rect(&r, (float)g_mouse_x, (float)g_mouse_y);
        const float rad = 12.0f * s;
        n += push_rect(&g_frame_arena, r.x, r.y, r.w, r.h, COL(th->base), rad, 0, 0, fw, fh);
        Color bd = hov ? th->accent : th->separator;
        n += push_ring4(&g_frame_arena, r.x, r.y, r.w, r.h, COL(bd), rad, rad, rad, rad, 1.0f * s, 0, 0, fw, fh);
        n += font_emit_icon_sized(&g_frame_arena, &g_font, WICON_SEARCH, r.x + 12.0f * s, r.y, 20.0f * s, r.h,
                                  14.0f * s, COL(th->text_dim), r.x, r.y, r.w, r.h);
        const char *kc = "Ctrl P";
        float kw = font_text_width(&g_font, kc) + 14.0f * s, kh = 22.0f * s;
        float kx = r.x + r.w - kw - 10.0f * s, ky = r.y + (r.h - kh) * 0.5f;
        n += font_emit_text(&g_frame_arena, &g_font, tr(STR_WEB_SEARCH), r.x + 40.0f * s,
                            r.y + (r.h - g_font.line_height) * 0.5f, COL(th->text_faint),
                            r.x, r.y, kx - 8.0f * s - r.x, r.h);
        n += push_ring4(&g_frame_arena, kx, ky, kw, kh, COL(th->separator), 6.0f * s, 6.0f * s, 6.0f * s, 6.0f * s,
                        1.0f * s, r.x, r.y, r.w, r.h);
        n += font_emit_text(&g_frame_arena, &g_font, kc, kx + 7.0f * s, ky + (kh - g_font.line_height) * 0.5f,
                            COL(th->text_dim), r.x, r.y, r.w, r.h);
    }
    return n;
}

int webui_bar_hit(float x, float y) {
    if (!g_web_ui) return WEBHIT_NONE;
    for (int i = 1; i < 6; i++) if (in_rect(&s_r[i], x, y)) return i;
    return WEBHIT_NONE;
}

// --- Bouton "Version web" de l'explorateur ---------------------------------------------------
static WRect s_sw;

float webui_switch_w(void) {
    if (g_web_ui) return 0.0f;
    const float s = g_dpi_scale;
    return 14.0f * s + 6.0f * s + font_text_width(&g_font, tr(STR_WEB_TO_WEB)) + 20.0f * s;
}

int webui_draw_switch(const Theme *th, float x, float y, float bh, int w, int h) {
    s_sw = (WRect){ 0 };
    if (g_web_ui) return 0;
    const float s = g_dpi_scale, fw = (float)w, fh = (float)h;
    float bw = webui_switch_w();
    WRect r = { x, y, bw, bh };
    s_sw = r;
    int hov = in_rect(&r, (float)g_mouse_x, (float)g_mouse_y), n = 0;
    const float rad = 6.0f * s;
    if (hov) n += push_rect(&g_frame_arena, r.x, r.y, r.w, r.h, COL(theme_hover_fill(th)), rad, 0, 0, fw, fh);
    n += push_ring4(&g_frame_arena, r.x, r.y, r.w, r.h, COL(th->separator), rad, rad, rad, rad, 1.0f * s, 0, 0, fw, fh);
    Color fg = th->text;   // pleine couleur de texte des le repos : le bouton doit se voir
    n += font_emit_icon_sized(&g_frame_arena, &g_font, WICON_GLOBE, r.x + 8.0f * s, r.y, 14.0f * s, r.h, 12.0f * s,
                              COL(fg), r.x, r.y, r.w, r.h);
    n += font_emit_text(&g_frame_arena, &g_font, tr(STR_WEB_TO_WEB), r.x + 28.0f * s,
                        r.y + (r.h - g_font.line_height) * 0.5f, COL(fg), r.x, r.y, r.w, r.h);
    return n;
}

int webui_switch_hit(float x, float y) { return !g_web_ui && in_rect(&s_sw, x, y); }

// --- Menu du bouton "Nouveau" -----------------------------------------------------------------
int g_webnew_open = 0;
static WRect s_new_card;

int webui_new_over(void) {
    float x = (float)g_mouse_x, y = (float)g_mouse_y;
    return g_webnew_open && (in_rect(&s_new_card, x, y) || in_rect(&s_r[WEBHIT_NEW], x, y));
}

int webui_draw_new(const Theme *th, int w, int h, int *pick) {
    *pick = 0;
    s_new_card = (WRect){ 0 };
    if (!g_webnew_open || !g_web_ui) return 0;
    const float s = g_dpi_scale, fw = (float)w, fh = (float)h;
    Font *f = &g_menu_font;
    const WRect b = s_r[WEBHIT_NEW];
    float cw = 330.0f * s, rowh = 62.0f * s, pad = 8.0f * s, ch = 2.0f * rowh + 2.0f * pad;
    float cx = b.x, cy = b.y + b.h + 8.0f * s;
    if (cx + cw > fw - 8.0f * s) cx = fw - 8.0f * s - cw;
    s_new_card = (WRect){ cx, cy, cw, ch };
    int n = push_card(&g_small_arena, th, &CARD_POPUP, cx, cy, cw, ch, th->menu_bg, 1.0f, 0, 0, fw, fh);
    static const struct { int title, desc; unsigned icon; } it[2] = {
        { STR_MENU_NEWDIR,  STR_WEBNEW_DIR_D,  0xE8F4 },   // nouveau dossier
        { STR_MENU_NEWFILE, STR_WEBNEW_FILE_D, 0xE7C3 },   // page
    };
    for (int i = 0; i < 2; i++) {
        WRect r = { cx + pad, cy + pad + (float)i * rowh, cw - 2.0f * pad, rowh };
        int hov = in_rect(&r, (float)g_mouse_x, (float)g_mouse_y);
        if (hov) n += push_rect(&g_small_arena, r.x, r.y, r.w, r.h, COL(th->base), 10.0f * s, cx, cy, cw, ch);
        float tile = 40.0f * s, tx = r.x + 10.0f * s, ty = r.y + (r.h - tile) * 0.5f;
        n += push_rect(&g_small_arena, tx, ty, tile, tile, COL(th->accent_dim), 10.0f * s, cx, cy, cw, ch);
        n += font_emit_icon_sized(&g_small_arena, f, it[i].icon, tx, ty, tile, tile, 18.0f * s, COL(th->accent),
                                  cx, cy, cw, ch);
        float lx = tx + tile + 14.0f * s, lh = f->line_height, mid = r.y + r.h * 0.5f;
        n += font_emit_text(&g_small_arena, f, tr(it[i].title), lx, mid - lh - 1.0f * s, COL(th->text),
                            lx, r.y, r.x + r.w - lx, r.h);
        n += font_emit_text(&g_small_arena, f, tr(it[i].desc), lx, mid + 2.0f * s, COL(th->text_dim),
                            lx, r.y, r.x + r.w - lx, r.h);
        if (hov && g_click) { *pick = i + 1; g_webnew_open = 0; g_click = 0; }
    }
    return n;
}
