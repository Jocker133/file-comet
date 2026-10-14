// ui/dropdown.c -- liste deroulante : declencheur et liste de valeurs. Voir dropdown.h.

#include "dropdown.h"
#include "ui.h"          // push_rect, push_ring4
#include "ui_frame.h"    // g_dpi_scale, g_mouse_*, g_click, g_dirty
#include "widgets.h"     // push_card, menu_row, BTN_HOVERED / BTN_CLICKED
#include "popup.h"       // popup_place
#include "glyphs.h"      // ICON_CHEVRON_DOWN
#include "metrics.h"

// Geometrie, en px logiques. Le chevron est centre a CHEV_R du bord droit dans les deux styles.
#define PILL_TEXT_X   14.0f
#define BOX_TEXT_X     8.0f
#define BOX_R          5.0f
#define CHEV_R        14.0f
#define CHEV_CELL     20.0f
#define CHEV_PX       10.0f
#define TEXT_END      30.0f   // largeur ajustee : marge entre la fin du texte et le bord droit

static Color mix(Color a, Color b, float t) {
    Color c = { a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, 1.0f };
    return c;
}
static Color op(Color c, float o) { c.a *= o; return c; }

int dropdown_button(Arena *a, Font *f, const Theme *th, DropStyle st,
                    float x, float y, float w, float h, const char *text, int flags, float opacity,
                    float clx, float cly, float clw, float clh, int *cnt) {
    float s = g_dpi_scale;
    int hov = !(flags & DROP_INERT) &&
              (float)g_mouse_x >= x && (float)g_mouse_x < x + w &&
              (float)g_mouse_y >= y && (float)g_mouse_y < y + h;
    int open = (flags & DROP_OPEN) != 0;
    int n = 0;
    float tx;
    if (st == DROP_PILL) {
        // Pilule grise : bordure (fond plein dessous) puis fond en retrait d'un pixel.
        Color edge = open ? th->accent : mix(th->panel, th->text, 0.20f);
        float r = h * 0.5f;
        n += push_rect(a, x, y, w, h, COL(op(edge, opacity)), r, clx, cly, clw, clh);
        n += push_rect(a, x + 1.0f, y + 1.0f, w - 2.0f, h - 2.0f,
                       COL(op(mix(th->panel, th->text, 0.05f), opacity)), r - 1.0f, clx, cly, clw, clh);
        if (hov)
            n += push_rect(a, x + 1.0f, y + 1.0f, w - 2.0f, h - 2.0f, COL(op(th->hover, opacity)),
                           r - 1.0f, clx, cly, clw, clh);
        tx = x + PILL_TEXT_X * s;
    } else {
        // Boite : le cadre d'un champ, trait d'un pixel net.
        float r = BOX_R * s;
        n += push_rect(a, x, y, w, h, COL(op(th->base, opacity)), r, clx, cly, clw, clh);
        if (hov) n += push_rect(a, x, y, w, h, COL(op(th->hover, opacity)), r, clx, cly, clw, clh);
        Color ring = op(open ? th->accent : th->separator, opacity);
        n += push_ring4(a, (float)(int)x + 0.5f, (float)(int)y + 0.5f, (float)(int)w - 1.0f, (float)(int)h - 1.0f,
                        COL(ring), r, r, r, r, 1.0f, clx, cly, clw, clh);
        tx = x + BOX_TEXT_X * s;
    }
    // Texte, coupe a la case du chevron ET au clip de l'appelant.
    float chx = x + w - (CHEV_R + CHEV_CELL * 0.5f) * s;
    float tx0 = tx > clx ? tx : clx, tx1 = chx;
    if (tx1 > clx + clw) tx1 = clx + clw;
    float ty0 = y > cly ? y : cly, ty1 = (y + h < cly + clh) ? y + h : cly + clh;
    if (text && text[0] && tx1 > tx0 && ty1 > ty0)
        n += font_emit_text(a, f, text, tx, y + (h - f->line_height) * 0.5f,
                            COL(op((flags & DROP_FAINT) ? th->text_faint : th->text, opacity)),
                            tx0, ty0, tx1 - tx0, ty1 - ty0);
    n += font_emit_icon_sized(a, f, ICON_CHEVRON_DOWN, chx, y,
                              CHEV_CELL * s, h, CHEV_PX * s, COL(op(th->text_dim, opacity)),
                              clx, cly, clw, clh);
    if (cnt) *cnt += n;
    int clicked = hov && (g_click || g_dblclick);
    return (hov ? BTN_HOVERED : 0) | (clicked ? BTN_CLICKED : 0);
}

float dropdown_fit_w(Font *f, DropStyle st, const char *text) {
    float pad = (st == DROP_PILL) ? PILL_TEXT_X : BOX_TEXT_X;
    return font_text_width(f, text ? text : "") + (pad + TEXT_END) * g_dpi_scale;
}

void droplist_open(DropList *d) { d->scroll = -1.0f; d->shown = 0; }

void droplist_close(DropList *d) {
    if (scroll_is_dragging(&d->sv)) scroll_release();
    d->shown = 0;
}

int droplist_over(const DropList *d) {
    return d->shown && (float)g_mouse_x >= d->x && (float)g_mouse_x < d->x + d->w &&
           (float)g_mouse_y >= d->y && (float)g_mouse_y < d->y + d->h;
}

int droplist_wheel(DropList *d, int delta) {
    if (!droplist_over(d)) return 0;
    if (d->scroll < 0.0f) d->scroll = 0.0f;
    scroll_wheel(&d->sv, delta, UI_H_MENU_ROW * g_dpi_scale * 3.0f);
    return 1;
}

int droplist(Arena *a, Font *f, const Theme *th, DropList *d,
             float bx, float by, float bw, float bh,
             int n, const char *(*label)(void *ud, int i), void *ud, int cur,
             float opacity, float W, float H, int *cnt) {
    float s = g_dpi_scale, lh = f->line_height;
    float irh = UI_H_MENU_ROW * s, padv = 4.0f * s;
    float dw = bw;
    for (int i = 0; i < n; i++) {
        float need = font_text_width(f, label(ud, i)) + 44.0f * s;
        if (need > dw) dw = need;
    }
    float dx = bx + bw - dw, dy = by + bh + 4.0f * s;   // aligne a droite, juste dessous
    float dh = (float)n * irh + 2.0f * padv;
    int scrolls = 0;
    if (dh > H * 0.55f) { dh = H * 0.55f; scrolls = 1; }
    popup_place(&dx, &dy, dw, dh, W, H, by - 4.0f * s);  // pas la place : au-dessus
    d->x = dx; d->y = dy; d->w = dw; d->h = dh; d->shown = 1;

    int c = push_card(a, th, &CARD_POPUP, dx, dy, dw, dh, th->menu_bg, opacity, 0, 0, W, H);
    if (cnt) *cnt += c;
    float inner = dh - 2.0f * padv;
    if (!scrolls) d->scroll = 0.0f;
    else if (d->scroll < 0.0f) {
        // A l'ouverture, la valeur COURANTE sous les yeux : dans une liste de centaines de
        // valeurs, repartir du haut obligerait a chercher son propre reglage.
        float want = (float)cur * irh - inner * 0.5f;
        d->scroll = (want < 0.0f) ? 0.0f : want;
    }
    // Barre (style CARTE) : bornes, glisser, clic sur la piste ; les lignes s'arretent avant
    // sa gouttiere.
    scroll_layout(&d->sv, &SCROLL_CARD, &d->scroll, dx, dy + padv, dw, inner, (float)n * irh);
    scroll_input(&d->sv, &SCROLL_CARD);
    float rw = dw - (d->sv.has_bar ? scroll_gutter(&SCROLL_CARD) : 0.0f);
    int click = g_click || g_dblclick, picked = DROP_NONE;
    float iy = dy + padv - d->scroll;
    for (int i = 0; i < n; i++, iy += irh) {
        if (iy + irh <= dy || iy >= dy + dh) continue;   // hors de la carte : rien a emettre
        int hov = !scroll_is_dragging(&d->sv) && menu_row_hover(dx, rw, iy, irh) &&
                  (float)g_mouse_y >= dy && (float)g_mouse_y < dy + dh;
        Color tc = menu_row(a, th, dx, rw, iy, irh, i == cur ? MENU_LIT : hov ? MENU_SOFT : 0,
                            opacity, dx, dy, dw, dh, cnt);
        int t = font_emit_text(a, f, label(ud, i), menu_label_x(dx, 0), iy + (irh - lh) * 0.5f,
                               COL(tc), dx, dy, dw, dh);
        if (cnt) *cnt += t;
        if (hov && click) picked = i;
    }
    scroll_draw(a, th, &SCROLL_CARD, &d->sv, opacity, dx, dy, dw, dh, cnt);
    if (click) {   // un clic, liste ouverte : choisir OU fermer
        g_click = 0; g_dblclick = 0; g_dirty = 1;
        return picked >= 0 ? picked : DROP_CLOSE;
    }
    return DROP_NONE;
}
