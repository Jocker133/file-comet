// ui/scroll.c -- zone defilante. Voir scroll.h.

#include "scroll.h"
#include "ui.h"         // push_rect
#include "ui_frame.h"   // g_mouse_x/y, g_click, g_dpi_scale
#include <math.h>

// PANNEAU : la barre des listes de fichiers, telle qu'elle etait (14 px, piste, collee au bord ;
// le curseur fonce quand on le survole ou le tire).
const ScrollStyle SCROLL_PANE = { 14.0f, 0.0f, 2.0f, 24.0f, 0.0f, 0.0f, 1, 1, 1, 1.0f, 1.0f };
// CARTE : celle des palettes (10 px, sans piste, a 5 px du bord ; toute la barre s'eclaircit au
// survol). La zone de prise deborde de 8 px a gauche : une barre fine se rate facilement.
const ScrollStyle SCROLL_CARD = { 10.0f, 5.0f, 0.0f, 28.0f, 8.0f, 4.0f, 0, 0, 0, 0.55f, 0.85f };

static ScrollView *s_drag;   // la vue dont on tire le curseur (une seule a la fois)

// L'AXE de defilement : vertical (y, h) ou horizontal (x, w). Tout le reste en decoule.
static float ax_org(const ScrollView *s) { return s->horiz ? s->x : s->y; }
static float ax_len(const ScrollView *s) { return s->horiz ? s->w : s->h; }
static float ax_mouse(const ScrollView *s) { return s->horiz ? (float)g_mouse_x : (float)g_mouse_y; }

static float max_off(const ScrollView *s) {
    float m = s->content - ax_len(s);
    return m > 0.0f ? m : 0.0f;
}

static void clamp_off(ScrollView *s) {
    float m = max_off(s);
    if (*s->off > m)    *s->off = m;
    if (*s->off < 0.0f) *s->off = 0.0f;
}

static void place_thumb(ScrollView *s) {
    float m = max_off(s);
    float span = ax_len(s) - s->thumb_h;
    s->thumb_y = ax_org(s) + (m > 0.0f ? *s->off / m : 0.0f) * span;
}

static void layout_axis(ScrollView *s, const ScrollStyle *st, float *off,
                        float x, float y, float w, float h, float content, int horiz) {
    float d = g_dpi_scale;
    s->off = off; s->x = x; s->y = y; s->w = w; s->h = h; s->content = content; s->horiz = horiz;
    clamp_off(s);
    float len = ax_len(s);
    s->has_bar = content > len + 0.5f;
    s->bar_x   = x + w - (st->inset + st->width) * d;   // vertical : contre le bord droit
    s->bar_y   = y + h - (st->inset + st->width) * d;   // horizontal : contre le bord bas
    s->thumb_h = 0.0f;
    if (s->has_bar) {
        s->thumb_h = len * (len / content);
        if (s->thumb_h < st->min_thumb * d) s->thumb_h = st->min_thumb * d;
        if (s->thumb_h > len) s->thumb_h = len;
    }
    place_thumb(s);
    if (!s->has_bar && s_drag == s) s_drag = NULL;
}

void scroll_layout(ScrollView *s, const ScrollStyle *st, float *off,
                   float x, float y, float w, float h, float content_h) {
    layout_axis(s, st, off, x, y, w, h, content_h, 0);
}

void scroll_layout_h(ScrollView *s, const ScrollStyle *st, float *off,
                     float x, float y, float w, float h, float content_w) {
    layout_axis(s, st, off, x, y, w, h, content_w, 1);
}

int scroll_bar_at(const ScrollView *s, const ScrollStyle *st, float px, float py) {
    float d = g_dpi_scale;
    if (!s->has_bar) return 0;
    if (s->horiz)   // la prise deborde vers le CONTENU (au-dessus) et vers le bord (dessous)
        return py >= s->bar_y - st->hit_left * d && py < s->bar_y + (st->width + st->hit_right) * d &&
               px >= s->x && px < s->x + s->w;
    return px >= s->bar_x - st->hit_left * d && px < s->bar_x + (st->width + st->hit_right) * d &&
           py >= s->y && py < s->y + s->h;
}

int scroll_input(ScrollView *s, const ScrollStyle *st) {
    float mx = (float)g_mouse_x, my = (float)g_mouse_y, ma = ax_mouse(s);
    if (!s->has_bar) { s->hot = 0; return 0; }
    if (s_drag == s) {   // glisser en cours : le decalage suit la souris
        float span = ax_len(s) - s->thumb_h;
        float t = span > 0.0f ? (ma - s->grab - ax_org(s)) / span : 0.0f;
        if (t < 0.0f) t = 0.0f;
        if (t > 1.0f) t = 1.0f;
        *s->off = t * max_off(s);
        place_thumb(s);
        s->hot = 1;
        return 0;
    }
    int on_bar   = scroll_bar_at(s, st, mx, my);
    int on_thumb = on_bar && ma >= s->thumb_y && ma < s->thumb_y + s->thumb_h;
    s->hot = st->hot_thumb ? on_thumb : on_bar;
    if (!on_bar || !g_click) return 0;
    if (on_thumb) { s_drag = s; s->grab = ma - s->thumb_y; s->hot = 1; }
    else {   // sur la piste : une page vers le clic
        *s->off += (ma < s->thumb_y) ? -ax_len(s) : ax_len(s);
        clamp_off(s);
        place_thumb(s);
    }
    g_click = 0; g_dblclick = 0;
    g_dirty = 1;
    return 1;
}

int scroll_draw(Arena *a, const Theme *th, const ScrollStyle *st, const ScrollView *s,
                float opacity, float clx, float cly, float clw, float clh, int *cnt) {
    if (!s->has_bar) return 0;
    float d = g_dpi_scale, bw = st->width * d, pad = st->pad * d;
    int n = 0;
    // Rectangle de la barre (piste) : colonne a droite, ou bande en bas.
    float bx = s->horiz ? s->x : s->bar_x, by = s->horiz ? s->bar_y : s->y;
    float bW = s->horiz ? s->w : bw,       bH = s->horiz ? bw : s->h;
    if (st->track) {
        Color tr = th->scroll_track; tr.a *= opacity;
        n += push_rect(a, bx, by, bW, bH, COL(tr), bw * 0.5f, bx, by, bW, bH);
    }
    int hot = s->hot || s_drag == s;
    Color tc;
    if (st->dim_hot) tc = hot ? th->text_dim : th->text_faint;
    else           { tc = th->text_faint; tc.a = hot ? st->alpha_hot : st->alpha; }
    tc.a *= opacity;
    float iw = bw - 2.0f * pad;
    // Le curseur est coupe au clip de l'appelant ET a la barre (une piste dessinee le borne).
    float cx = clx, cy = cly, cw = clw, ch = clh;
    if (st->track) { cx = bx; cy = by; cw = bW; ch = bH; }
    if (s->horiz)
        n += push_rect(a, s->thumb_y + pad, s->bar_y + pad, s->thumb_h - 2.0f * pad, iw, COL(tc), iw * 0.5f,
                       cx, cy, cw, ch);
    else
        n += push_rect(a, s->bar_x + pad, s->thumb_y + pad, iw, s->thumb_h - 2.0f * pad, COL(tc), iw * 0.5f,
                       cx, cy, cw, ch);
    if (cnt) *cnt += n;
    return n;
}

void scroll_wheel(ScrollView *s, int delta, float step) {
    if (!s->off) return;
    *s->off -= (float)delta / 120.0f * step;
    clamp_off(s);   // avec la hauteur de la derniere frame ; la suivante rebornera
    g_dirty = 1;
}

float scroll_gutter(const ScrollStyle *st) { return (st->width + 2.0f * st->inset) * g_dpi_scale; }

float scroll_reveal(float off, float vh, float top, float h) {
    if (top < off)           return top;
    if (top + h > off + vh)  return top + h - vh;
    return off;
}

int  scroll_dragging(void)                   { return s_drag != NULL; }
int  scroll_is_dragging(const ScrollView *s) { return s_drag == s; }
void scroll_release(void)                    { s_drag = NULL; }

// --- Defilement glisse ---
#define GLIDE_SPEED  33.0f   // une page en ~200 ms
#define GLIDE_VIEWS  2.0f    // ecrans parcourus au plus

float scroll_glide_base(const ScrollGlide *g, float y) { return (g->on && y == g->set) ? g->to : y; }

void scroll_glide_to(ScrollGlide *g, float *y, float target, float view_h, int smooth) {
    int live = g->on && *y == g->set;
    if (!g_anim_enabled || (!smooth && !live)) { *y = target; g->on = 0; return; }
    if (!live) { g->pos = *y; g->on = 2; }
    float far_ = view_h * GLIDE_VIEWS;
    if (g->pos < target - far_) g->pos = target - far_;
    if (g->pos > target + far_) g->pos = target + far_;
    g->to = target;
    *y = g->set = floorf(g->pos + 0.5f);
}

void scroll_glide_step(ScrollGlide *g, float *y, float content_h, float view_h) {
    if (!g->on) return;
    if (*y != g->set) { g->on = 0; return; }
    g->to = ui_clamp_scroll(g->to, content_h, view_h);
    int moving = g->on == 2 ? ui_anim_start(&g->pos, g->to, GLIDE_SPEED, 0.5f) : ui_anim(&g->pos, g->to, GLIDE_SPEED, 0.5f);
    if (moving) { g->on = 1; *y = g->set = floorf(g->pos + 0.5f); }
    else        { g->on = 0; *y = g->to; }
    g_dirty = 1;
}
