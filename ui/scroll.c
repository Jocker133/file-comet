// ui/scroll.c -- zone defilante. Voir scroll.h.

#include "scroll.h"
#include "ui.h"         // push_rect
#include "ui_frame.h"   // g_mouse_x/y, g_click, g_dpi_scale

// PANNEAU : la barre des listes de fichiers, telle qu'elle etait (14 px, piste, collee au bord ;
// le curseur fonce quand on le survole ou le tire).
const ScrollStyle SCROLL_PANE = { 14.0f, 0.0f, 2.0f, 24.0f, 0.0f, 0.0f, 1, 1, 1, 1.0f, 1.0f };
// CARTE : celle des palettes (10 px, sans piste, a 5 px du bord ; toute la barre s'eclaircit au
// survol). La zone de prise deborde de 8 px a gauche : une barre fine se rate facilement.
const ScrollStyle SCROLL_CARD = { 10.0f, 5.0f, 0.0f, 28.0f, 8.0f, 4.0f, 0, 0, 0, 0.55f, 0.85f };

static ScrollView *s_drag;   // la vue dont on tire le curseur (une seule a la fois)

static float max_off(const ScrollView *s) {
    float m = s->content - s->h;
    return m > 0.0f ? m : 0.0f;
}

static void clamp_off(ScrollView *s) {
    float m = max_off(s);
    if (*s->off > m)    *s->off = m;
    if (*s->off < 0.0f) *s->off = 0.0f;
}

static void place_thumb(ScrollView *s) {
    float m = max_off(s);
    float span = s->h - s->thumb_h;
    s->thumb_y = s->y + (m > 0.0f ? *s->off / m : 0.0f) * span;
}

void scroll_layout(ScrollView *s, const ScrollStyle *st, float *off,
                   float x, float y, float w, float h, float content_h) {
    float d = g_dpi_scale;
    s->off = off; s->x = x; s->y = y; s->w = w; s->h = h; s->content = content_h;
    clamp_off(s);
    s->has_bar = content_h > h + 0.5f;
    s->bar_x   = x + w - (st->inset + st->width) * d;
    s->thumb_h = 0.0f;
    if (s->has_bar) {
        s->thumb_h = h * (h / content_h);
        if (s->thumb_h < st->min_thumb * d) s->thumb_h = st->min_thumb * d;
        if (s->thumb_h > h) s->thumb_h = h;
    }
    place_thumb(s);
    if (!s->has_bar && s_drag == s) s_drag = NULL;
}

int scroll_bar_at(const ScrollView *s, const ScrollStyle *st, float px, float py) {
    float d = g_dpi_scale;
    return s->has_bar && px >= s->bar_x - st->hit_left * d && px < s->bar_x + (st->width + st->hit_right) * d &&
           py >= s->y && py < s->y + s->h;
}

int scroll_input(ScrollView *s, const ScrollStyle *st) {
    float mx = (float)g_mouse_x, my = (float)g_mouse_y;
    if (!s->has_bar) { s->hot = 0; return 0; }
    if (s_drag == s) {   // glisser en cours : le decalage suit la souris
        float span = s->h - s->thumb_h;
        float t = span > 0.0f ? (my - s->grab - s->y) / span : 0.0f;
        if (t < 0.0f) t = 0.0f;
        if (t > 1.0f) t = 1.0f;
        *s->off = t * max_off(s);
        place_thumb(s);
        s->hot = 1;
        return 0;
    }
    int on_bar   = scroll_bar_at(s, st, mx, my);
    int on_thumb = on_bar && my >= s->thumb_y && my < s->thumb_y + s->thumb_h;
    s->hot = st->hot_thumb ? on_thumb : on_bar;
    if (!on_bar || !g_click) return 0;
    if (on_thumb) { s_drag = s; s->grab = my - s->thumb_y; s->hot = 1; }
    else {   // sur la piste : une page vers le clic
        *s->off += (my < s->thumb_y) ? -s->h : s->h;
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
    if (st->track) {
        Color tr = th->scroll_track; tr.a *= opacity;
        n += push_rect(a, s->bar_x, s->y, bw, s->h, COL(tr), bw * 0.5f, s->bar_x, s->y, bw, s->h);
    }
    int hot = s->hot || s_drag == s;
    Color tc;
    if (st->dim_hot) tc = hot ? th->text_dim : th->text_faint;
    else           { tc = th->text_faint; tc.a = hot ? st->alpha_hot : st->alpha; }
    tc.a *= opacity;
    float iw = bw - 2.0f * pad;
    // Le curseur est coupe au clip de l'appelant ET a la barre (une piste dessinee le borne).
    float cx = clx, cy = cly, cw = clw, ch = clh;
    if (st->track) { cx = s->bar_x; cy = s->y; cw = bw; ch = s->h; }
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
