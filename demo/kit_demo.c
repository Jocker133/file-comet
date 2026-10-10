// demo/kit_demo.c -- une application MINIMALE construite avec le seul kit d'interface.
//
// Elle sert de GARDE-FOU : test.bat la compile avec les fichiers du kit et rien d'autre. Le jour
// ou un element du kit depend de File Comet (un en-tete de app/, une globale de main.c), cette
// compilation casse -- avant qu'une deuxieme application ne le decouvre. Elle montre aussi ce
// qu'une application doit fournir elle-meme : fenetre, boucle de messages, remplissage de l'etat
// de frame (ui_frame.h), rendu en deux passes.
//
// Elle n'inclut QUE des en-tetes du kit.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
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

enum { FOC_OK = 1, FOC_CANCEL };

static HWND      g_hwnd;
static int       g_w = 640, g_h = 420;
static int       g_ok_n, g_cancel_n, g_mode = 1, g_closes;
static char      g_text[256] = "";
static EditField g_ef;
static int       g_text_focus = 1;

static void frame(void) {
    const Theme *th = &g_themes[0];
    // Remis a zero AVANT le dessin : une action pendant la frame (clic, Entree) le relevera, et
    // la frame suivante montrera son effet. Le remettre a zero APRES l'effacerait.
    g_dirty = 0;
    float s = g_dpi_scale;
    arena_reset(&g_frame_arena);
    arena_reset(&g_small_arena);
    ShapeStream ss;
    shape_stream_begin(&ss, &g_frame_arena);
    ime_frame_begin();
    focus_frame_begin();

    int cnt = 0;
    float W = (float)g_w, H = (float)g_h;
    cnt += push_rect(&g_frame_arena, 0, 0, W, H, COL(th->base), 0, 0, 0, W, H);

    float cw = 460.0f * s, ch = 300.0f * s, cx = (W - cw) * 0.5f, cy = (H - ch) * 0.5f;
    cnt += push_card(&g_frame_arena, th, &CARD_DIALOG, cx, cy, cw, ch, th->menu_bg, 1.0f, 0, 0, W, H);
    float pad = UI_PAD_CARD * s * 2.0f, x = cx + pad, y = cy + pad;
    font_emit_text(&g_frame_arena, &g_font, "Kit d'interface - demonstration", x, y, COL(th->text), cx, cy, cw, ch);

    // Bouton de barre d'outils (fermer la carte : ici, un simple compteur).
    if (button_icon(&g_frame_arena, &g_font, th, &BTN_TOOLBAR, cx + cw - pad - 28.0f * s, y - 4.0f * s,
                    28.0f * s, 28.0f * s, ICON_CLOSE, 0.0f, 0, 1.0f, cx, cy, cw, ch, &cnt, 0) & BTN_CLICKED)
        { g_closes++; g_dirty = 1; }
    y += 40.0f * s;

    // Champ de saisie : cadre, texte, curseur (et l'IME le suit).
    float fw = cw - 2.0f * pad, fh = UI_H_FIELD * s;
    Color edge = th->text_faint; edge.a = 0.45f;
    cnt += push_rect(&g_frame_arena, x, y, fw, fh, COL(edge), 5.0f * s, cx, cy, cw, ch);
    cnt += push_rect(&g_frame_arena, x + 1, y + 1, fw - 2, fh - 2, COL(th->panel), 4.0f * s, cx, cy, cw, ch);
    float tx = x + 8.0f * s, ty = y + (fh - g_font.line_height) * 0.5f;
    if (g_text[0]) font_emit_text(&g_frame_arena, &g_font, g_text, tx, ty, COL(th->text), x, y, fw, fh);
    else           font_emit_text(&g_frame_arena, &g_font, "Tapez du texte (IME compris)", tx, ty, COL(th->text_faint), x, y, fw, fh);
    if (g_click && g_mouse_x >= x && g_mouse_x < x + fw && g_mouse_y >= y && g_mouse_y < y + fh) {
        g_text_focus = 1; focus_set(0);
    }
    if (g_text_focus) {
        char pre[256]; int n = g_ef.caret < (int)sizeof(pre) - 1 ? g_ef.caret : (int)sizeof(pre) - 1;
        memcpy(pre, g_text, (size_t)n); pre[n] = 0;
        float caret_x = tx + font_text_width(&g_font, pre);
        cnt += push_rect(&g_frame_arena, caret_x, ty, 1.5f * s, g_font.line_height, COL(th->text), 0, x, y, fw, fh);
        ime_caret(caret_x, ty, g_font.line_height);
    }
    y += fh + 18.0f * s;

    // Groupe de trois boutons a etat actif.
    float bw = 64.0f * s, bh = 26.0f * s;
    button_group(&g_frame_arena, th, x - 4.0f, y - 2.0f, 3.0f * bw + 8.0f, bh + 4.0f, cx, cy, cw, ch, &cnt);
    const char *modes[3] = { "Liste", "Grille", "Arbre" };
    for (int i = 0; i < 3; i++)
        if (button_text(&g_frame_arena, &g_font, th, &BTN_SEGMENT, x + (float)i * bw, y, bw, bh, modes[i],
                        g_mode == i ? BTN_ACTIVE : 0, 1.0f, cx, cy, cw, ch, &cnt, 0) & BTN_CLICKED)
            { g_mode = i; g_dirty = 1; }
    y += bh + 22.0f * s;

    // Ligne d'etat.
    char st[256];
    snprintf(st, sizeof(st), "Valider : %d   Annuler : %d   Fermer : %d   Mode : %s",
             g_ok_n, g_cancel_n, g_closes, modes[g_mode]);
    font_emit_text(&g_small_arena, &g_menu_font, st, x, y, COL(th->text_dim), cx, cy, cw, ch);

    // Boutons de dialogue, focusables : Tab les parcourt, Entree / Espace activent.
    // Declares dans l'ordre de LECTURE (gauche puis droite) : c'est l'ordre que suit Tab.
    float dw = 96.0f * s, dh = 30.0f * s, dy = cy + ch - pad - dh;
    if (button_text(&g_frame_arena, &g_font, th, &BTN_PRIMARY, cx + cw - pad - 2.0f * dw - 10.0f * s, dy, dw, dh,
                    "Valider", 0, 1.0f, cx, cy, cw, ch, &cnt, FOC_OK) & BTN_CLICKED) { g_ok_n++; g_dirty = 1; }
    if (button_text(&g_frame_arena, &g_font, th, &BTN_SECONDARY, cx + cw - pad - dw, dy, dw, dh, "Annuler",
                    0, 1.0f, cx, cy, cw, ch, &cnt, FOC_CANCEL) & BTN_CLICKED) { g_cancel_n++; g_dirty = 1; }

    focus_frame_end();
    ime_frame_end(g_hwnd);
    (void)cnt;   // le compte se lit dans le flux (cf. ShapeStream)

    // Deux passes, une par atlas de police.
    renderer_begin(g_w, g_h, COL(th->base));
    renderer_set_atlas(g_font.atlas_tex);
    renderer_draw(shape_stream_base(&ss), shape_stream_count(&ss), g_w, g_h);
    renderer_set_atlas(g_menu_font.atlas_tex);
    renderer_draw((Shape *)g_small_arena.base, (int)(g_small_arena.pos / sizeof(Shape)), g_w, g_h);
    renderer_present();

    g_click = g_dblclick = g_rclick = 0;
}

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_SIZE:
        g_w = LOWORD(lp); g_h = HIWORD(lp);
        if (g_w > 0 && g_h > 0) { renderer_resize(g_w, g_h); g_dirty = 1; }
        return 0;
    case WM_MOUSEMOVE:
        g_mouse_x = (short)LOWORD(lp); g_mouse_y = (short)HIWORD(lp); g_dirty = 1;
        return 0;
    case WM_LBUTTONDOWN:
        g_mouse_x = (short)LOWORD(lp); g_mouse_y = (short)HIWORD(lp); g_click = 1; g_dirty = 1;
        return 0;
    case WM_KEYDOWN: {
        int shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        if (wp == VK_TAB) { focus_key_tab(shift); if (focus_get()) g_text_focus = 0; }
        else if ((wp == VK_RETURN || wp == VK_SPACE) && !g_text_focus) focus_key_activate();
        else if (g_text_focus && wp == VK_LEFT)  ef_left(&g_ef, g_text, 0, shift);
        else if (g_text_focus && wp == VK_RIGHT) ef_right(&g_ef, g_text, 0, shift);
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
    case WM_IME_STARTCOMPOSITION:
        ime_on_start(h);
        break;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

int main(void) {
    SetProcessDPIAware();
    HDC sdc = GetDC(NULL); g_dpi_scale = (float)GetDeviceCaps(sdc, LOGPIXELSX) / 96.0f; ReleaseDC(NULL, sdc);

    WNDCLASSW wc = { 0 };
    wc.lpfnWndProc = wndproc; wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = L"KitDemo"; wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    RegisterClassW(&wc);
    g_hwnd = CreateWindowExW(0, L"KitDemo", L"Kit d'interface", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                             (int)(640 * g_dpi_scale), (int)(420 * g_dpi_scale), NULL, NULL, wc.hInstance, NULL);
    if (!g_hwnd || !renderer_create(g_hwnd)) { fprintf(stderr, "fenetre ou GPU indisponible\n"); return 1; }

    g_frame_arena = arena_create(16u << 20);
    g_small_arena = arena_create(16u << 20);
    font_init(&g_font,      "Segoe UI", (int)(14.0f * g_dpi_scale + 0.5f), 0);
    font_init(&g_menu_font, "Segoe UI", (int)(12.0f * g_dpi_scale + 0.5f), 1);
    g_font.band = &g_frame_arena;
    g_menu_font.band = &g_small_arena;

    RECT rc; GetClientRect(g_hwnd, &rc);
    g_w = rc.right; g_h = rc.bottom;
    renderer_resize(g_w, g_h);
    focus_set(0);
    ShowWindow(g_hwnd, SW_SHOW);

    MSG msg;
    for (;;) {
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) return 0;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (g_dirty && g_w > 0 && g_h > 0) frame();
        else MsgWaitForMultipleObjects(0, NULL, FALSE, INFINITE, QS_ALLINPUT);
    }
}
