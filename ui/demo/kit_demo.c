// ui/demo/kit_demo.c -- une application MINIMALE construite avec le seul kit d'interface.
//
// Elle sert de GARDE-FOU : test.bat la compile avec les fichiers du kit et rien d'autre. Le jour
// ou un element du kit depend de File Comet (un en-tete de app/, une globale de main.c), cette
// compilation casse -- avant qu'une deuxieme application ne le decouvre. Elle montre aussi ce
// qu'il reste a une application une fois le squelette (appwin.h) pris en charge : decrire sa
// fenetre, dessiner sa frame, traiter son clavier.
//
// Elle n'inclut QUE des en-tetes du kit.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "ui_frame.h"
#include "ui.h"
#include "widgets.h"
#include "theme.h"
#include "font.h"
#include "renderer.h"
#include "glyphs.h"
#include "editfield.h"
#include "ime.h"
#include "dropdown.h"
#include "field.h"
#include "appwin.h"
#include "crashdump.h"

enum { FOC_OK = 1, FOC_CANCEL };

static int       g_ok_n, g_cancel_n, g_mode = 1, g_closes, g_dbl_n;
static char      g_text[256] = "";
static EditField g_ef;
static int       g_text_focus = 1;
static int       g_dark;            // interrupteur : theme sombre
static float     g_dark_t = -1.0f;  // sa position animee (cf. toggle_switch)
static float     g_dark_g = -1.0f;  // grossissement du pouce sous la souris
static int       g_lang, g_lang_open;   // liste deroulante : la valeur, et si elle est deroulee
static DropList  g_lang_dl;
static const char *s_langs[] = { "Francais", "English", "Deutsch", "Italiano" };

static const char *lang_label(void *ud, int i) { (void)ud; return s_langs[i]; }

static void frame(HWND hwnd) {
    const Theme *th = &g_themes[g_dark ? 1 : 0];
    appwin_fp_guard();
    ui_anim_tick(appwin_clock_ms());
    float s = g_dpi_scale;
    ui_frame_begin();
    ShapeStream ss;
    shape_stream_begin(&ss, &g_frame_arena);
    ime_frame_begin();
    focus_frame_begin();

    // Liste deroulee : elle est dessinee en DERNIER (par-dessus), mais elle seule recoit la souris.
    // Le reste de la frame la voit donc hors de la fenetre, et elle la recupere a son tour --
    // seulement si elle etait deja ouverte : le clic qui l'ouvre n'est pas un clic "ailleurs".
    int list_was_open = g_lang_open;
    int sv_click = g_click, sv_mx = g_mouse_x, sv_my = g_mouse_y;
    if (list_was_open) { g_click = 0; g_mouse_x = g_mouse_y = -10000; }

    int cnt = 0;
    float W = (float)g_surf_w, H = (float)g_surf_h;
    cnt += push_rect(&g_frame_arena, 0, 0, W, H, COL(th->base), 0, 0, 0, W, H);

    float cw = 460.0f * s, ch = 390.0f * s, cx = (W - cw) * 0.5f, cy = (H - ch) * 0.5f;
    cnt += push_card(&g_frame_arena, th, &CARD_DIALOG, cx, cy, cw, ch, th->menu_bg, 1.0f, 0, 0, W, H);
    float pad = UI_PAD_CARD * s * 2.0f, x = cx + pad, y = cy + pad;
    font_emit_text(&g_frame_arena, &g_font, "Kit d'interface - demonstration", x, y, COL(th->text), cx, cy, cw, ch);

    // Bouton de barre d'outils (fermer la carte : ici, un simple compteur).
    if (button_icon(&g_frame_arena, &g_font, th, &BTN_TOOLBAR, cx + cw - pad - 28.0f * s, y - 4.0f * s,
                    28.0f * s, 28.0f * s, ICON_CLOSE, 0.0f, 0, 1.0f, cx, cy, cw, ch, &cnt, 0) & BTN_CLICKED)
        { g_closes++; g_dirty = 1; }
    y += 40.0f * s;

    // Champ de saisie : cadre, texte, selection, curseur (et l'IME le suit) ; un texte plus long
    // que le champ defile. Clic = curseur, double-clic = mot, glisser = selection.
    float fw = cw - 2.0f * pad, fh = UI_H_FIELD * s;
    float tx = x + UI_FIELD_PAD_X * s;
    field_frame(&g_frame_arena, th, x, y, fw, fh, g_text_focus, 1.0f, cx, cy, cw, ch, &cnt);
    if (g_mouse_x >= x && g_mouse_x < x + fw && g_mouse_y >= y && g_mouse_y < y + fh) {
        g_hover_text = 1;   // -> I-beam (appwin_hover_cursor)
        if (g_click || g_dblclick) {
            g_text_focus = 1; focus_set(0);
            if (g_dblclick) ef_click_word(&g_ef, &g_font, g_text, (float)g_mouse_x - tx);
            else            ef_click(&g_ef, &g_font, g_text, (float)g_mouse_x - tx);
            g_click = g_dblclick = 0;
        }
    }
    if (g_ef.drag) {
        if (GetKeyState(VK_LBUTTON) & 0x8000) ef_drag_to(&g_ef, &g_font, g_text, (float)g_mouse_x - tx);
        else                                  g_ef.drag = 0;
    }
    field_text(&g_frame_arena, &g_font, th, &g_ef, g_text, "Tapez du texte (IME compris)", tx, y,
               fw - 2.0f * UI_FIELD_PAD_X * s, fh, g_text_focus ? FIELD_FOCUS : 0, 1.0f, cx, cy, cw, ch, &cnt);
    y += fh + 18.0f * s;

    // Groupe de trois boutons a etat actif.
    float bw = 64.0f * s, bh = 26.0f * s;
    button_group(&g_frame_arena, th, x - 4.0f, y - 2.0f, 3.0f * bw + 8.0f, bh + 4.0f, cx, cy, cw, ch, &cnt);
    const char *modes[3] = { "Liste", "Grille", "Arbre" };
    for (int i = 0; i < 3; i++)
        if (button_text(&g_frame_arena, &g_font, th, &BTN_SEGMENT, x + (float)i * bw, y, bw, bh, modes[i],
                        g_mode == i ? BTN_ACTIVE : 0, 1.0f, cx, cy, cw, ch, &cnt, 0) & BTN_CLICKED)
            { g_mode = i; g_dirty = 1; }
    y += bh + 18.0f * s;

    // Interrupteur : toute la ligne bascule, le bouton glisse.
    {
        float sh = UI_H_SWITCH * s;
        font_emit_text(&g_frame_arena, &g_font, "Theme sombre", x, y + (sh - g_font.line_height) * 0.5f,
                       COL(th->text), cx, cy, cw, ch);
        float swx = x + fw - UI_W_SWITCH * s;
        int swhot = g_mouse_x >= swx && g_mouse_x < swx + UI_W_SWITCH * s && g_mouse_y >= y && g_mouse_y < y + sh;
        toggle_switch(&g_frame_arena, th, swx, y, g_dark, swhot, &g_dark_t, &g_dark_g, th->panel, 1.0f,
                      cx, cy, cw, ch, &cnt);
        if (g_click && g_mouse_x >= x && g_mouse_x < x + fw && g_mouse_y >= y && g_mouse_y < y + sh)
            { g_dark = !g_dark; g_click = 0; g_dirty = 1; }
        y += sh + 22.0f * s;
    }

    // Ligne d'etat.
    char st[256];
    snprintf(st, sizeof(st), "Valider : %d   Annuler : %d   Fermer : %d   Double-clics : %d   Mode : %s",
             g_ok_n, g_cancel_n, g_closes, g_dbl_n, modes[g_mode]);
    font_emit_text(&g_small_arena, &g_menu_font, st, x, y, COL(th->text_dim), cx, cy, cw, ch);
    y += 30.0f * s;

    // Liste deroulante (pilule) : le declencheur ici, la liste en fin de frame.
    float lbh = 26.0f * s, lbw = dropdown_fit_w(&g_font, DROP_PILL, s_langs[g_lang]);
    float lbx = x + fw - lbw, lby = y;
    font_emit_text(&g_frame_arena, &g_font, "Langue", x, y + (lbh - g_font.line_height) * 0.5f,
                   COL(th->text), cx, cy, cw, ch);
    if (dropdown_button(&g_frame_arena, &g_font, th, DROP_PILL, lbx, lby, lbw, lbh, s_langs[g_lang],
                        g_lang_open ? DROP_OPEN : 0, 1.0f, cx, cy, cw, ch, &cnt) & BTN_CLICKED)
        { g_lang_open = 1; droplist_open(&g_lang_dl); g_click = 0; g_dirty = 1; }

    // Boutons de dialogue, focusables : Tab les parcourt, Entree / Espace activent.
    // Declares dans l'ordre de LECTURE (gauche puis droite) : c'est l'ordre que suit Tab.
    float dw = 96.0f * s, dh = 30.0f * s, dy = cy + ch - pad - dh;
    if (button_text(&g_frame_arena, &g_font, th, &BTN_PRIMARY, cx + cw - pad - 2.0f * dw - 10.0f * s, dy, dw, dh,
                    "Valider", 0, 1.0f, cx, cy, cw, ch, &cnt, FOC_OK) & BTN_CLICKED) { g_ok_n++; g_dirty = 1; }
    if (button_text(&g_frame_arena, &g_font, th, &BTN_SECONDARY, cx + cw - pad - dw, dy, dw, dh, "Annuler",
                    0, 1.0f, cx, cy, cw, ch, &cnt, FOC_CANCEL) & BTN_CLICKED) { g_cancel_n++; g_dirty = 1; }

    if (g_lang_open) {
        if (list_was_open) { g_click = sv_click; g_mouse_x = sv_mx; g_mouse_y = sv_my; }
        int k = droplist(&g_frame_arena, &g_font, th, &g_lang_dl, lbx, lby, lbw, lbh,
                         (int)(sizeof(s_langs) / sizeof(s_langs[0])), lang_label, NULL, g_lang,
                         1.0f, W, H, &cnt);
        if (k >= 0) g_lang = k;
        if (k != DROP_NONE) { g_lang_open = 0; droplist_close(&g_lang_dl); }   // choisi, ou clic ailleurs
    }

    focus_frame_end();
    ime_frame_end(hwnd);
    (void)cnt;   // le compte se lit dans le flux (cf. ShapeStream)

    // Pas d'overlay ni de menu : la bande principale entiere, puis la petite police.
    int n = shape_stream_count(&ss);
    renderer_begin(g_surf_w, g_surf_h, COL(th->base));
    appwin_draw_passes(shape_stream_base(&ss), n, n, -1, 0, g_surf_w, g_surf_h);
    renderer_present();

    g_click = g_dblclick = g_rclick = 0;
}

// Ce qui reste a l'application : SES gestes. Taille, position de la souris, sortie de fenetre,
// DPI, IME et fermeture sont traites par le kit avant d'arriver ici.
static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_LBUTTONDOWN:
        g_click = 1;
        if (appwin_down_is_double()) { g_dblclick = 1; g_dbl_n++; }
        g_dirty = 1;
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT && appwin_hover_cursor()) return TRUE;
        break;
    case WM_KEYDOWN: {
        int shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        if (wp == VK_ESCAPE && g_lang_open) { g_lang_open = 0; droplist_close(&g_lang_dl); }
        else if (wp == VK_TAB) { focus_key_tab(shift); if (focus_get()) g_text_focus = 0; }
        else if ((wp == VK_RETURN || wp == VK_SPACE) && !g_text_focus) focus_key_activate();
        else if (g_text_focus && wp == VK_LEFT)  ef_left(&g_ef, g_text, 0, shift);
        else if (g_text_focus && wp == VK_RIGHT) ef_right(&g_ef, g_text, 0, shift);
        else if (g_text_focus && wp == VK_HOME)  ef_home(&g_ef, shift);
        else if (g_text_focus && wp == VK_END)   ef_end(&g_ef, g_text, shift);
        else if (g_text_focus && wp == VK_BACK)  ef_backspace(&g_ef, g_text);
        else if (g_text_focus && wp == VK_DELETE) ef_delete(&g_ef, g_text);
        g_dirty = 1;
        return 0;
    }
    case WM_CHAR:
        if (g_text_focus && wp >= 32 && wp != 127 && (wp < 0xD800 || wp > 0xDFFF)) {
            ef_insert_cp(&g_ef, g_text, (int)sizeof(g_text), (unsigned int)wp); g_dirty = 1;
        }
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

static void demo_log(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    vfprintf(stderr, fmt, ap); fputc('\n', stderr);
    va_end(ap);
}

static void demo_fonts(void) {
    if (g_font.dw_factory)      font_shutdown(&g_font);
    if (g_menu_font.dw_factory) font_shutdown(&g_menu_font);
    font_init(&g_font,      "Segoe UI", (int)(14.0f * g_dpi_scale + 0.5f), 0);
    font_init(&g_menu_font, "Segoe UI", (int)(12.0f * g_dpi_scale + 0.5f), 1);
    g_font.band = &g_frame_arena;
    g_menu_font.band = &g_small_arena;
}

int main(void) {
    ui_log = demo_log;
    renderer_log = demo_log;
    static const CrashConfig crash = { L"Kit d'interface", L"KitDemo", NULL, NULL, demo_log, NULL };
    crashdump_install(&crash);

    static const AppWin app = {
        .class_name  = L"KitDemo",
        .title       = L"Kit d'interface",
        .width       = 640, .height = 420,
        .proc        = wndproc,
        .render      = frame,
        .dpi_changed = demo_fonts,
    };
    HWND hwnd = appwin_create(&app);
    if (!hwnd || !appwin_gpu_create(hwnd)) { fprintf(stderr, "fenetre ou GPU indisponible\n"); return 1; }

    g_frame_arena = arena_create(16u << 20);
    g_small_arena = arena_create(16u << 20);
    demo_fonts();
    focus_set(0);
    ShowWindow(hwnd, SW_SHOW);
    return appwin_run(hwnd);
}
