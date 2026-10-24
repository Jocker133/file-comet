// ui/ui_frame.c -- l'etat de frame du kit d'interface. Voir ui_frame.h.

#include "ui_frame.h"
#include <math.h>   // expf

float g_dpi_scale     = 1.0f;
int   g_mouse_x       = 0, g_mouse_y = 0;
int   g_click         = 0, g_dblclick = 0, g_rclick = 0;
int   g_click_ctrl    = 0, g_click_shift = 0;
int   g_hover_link    = 0;
int   g_hover_text    = 0;

Arena g_frame_arena;
Arena g_small_arena;
Font  g_font;
Font  g_menu_font;
int   g_overlay_start = 0;

int   g_dirty         = 1;

void (*ui_log)(const char *fmt, ...) = 0;

float  g_anim_dt      = 0.0f;
int    g_anim_enabled = 1;
double g_anim_now_ms  = 0.0;
static double s_wake_at = -1.0;   // instant absolu du reveil demande (-1 = aucun)

void ui_wake_in(double ms) {
    double at = g_anim_now_ms + (ms > 0.0 ? ms : 0.0);
    if (s_wake_at < 0.0 || at < s_wake_at) s_wake_at = at;
}
double ui_wake_due_ms(double now_ms) {
    if (s_wake_at < 0.0) return -1.0;
    return s_wake_at > now_ms ? s_wake_at - now_ms : 0.0;
}

void ui_anim_tick(double now_ms) {
    static double prev = 0.0;   // un instant absolu : double, jamais float
    g_anim_now_ms = now_ms;
    s_wake_at = -1.0;
    g_anim_dt = (prev > 0.0) ? (float)((now_ms - prev) / 1000.0) : 0.0f;
    if (g_anim_dt > 0.1f) g_anim_dt = 0.1f;
    if (g_anim_dt < 0.0f) g_anim_dt = 0.0f;
    prev = now_ms;
}

int ui_anim(float *v, float target, float speed, float snap) {
    if (!g_anim_enabled) { *v = target; return 0; }
    float d = target - *v;
    if (d > -snap && d < snap) { *v = target; return 0; }   // assez proche -> on accroche
    *v += d * (1.0f - expf(-speed * g_anim_dt));             // ease-out
    return 1;
}

static float s_modal_x, s_modal_y, s_modal_w, s_modal_h;
static int   s_modal_on;

void ui_frame_begin(void) {
    arena_reset(&g_frame_arena);
    arena_reset(&g_small_arena);
    g_hover_link = 0;
    g_hover_text = 0;
    s_modal_on   = 0;
}

void ui_modal_field(float x, float y, float w, float h) {
    s_modal_x = x; s_modal_y = y; s_modal_w = w; s_modal_h = h; s_modal_on = 1;
}

int ui_modal_field_hit(int x, int y) {
    return s_modal_on && (float)x >= s_modal_x && (float)x < s_modal_x + s_modal_w &&
                         (float)y >= s_modal_y && (float)y < s_modal_y + s_modal_h;
}
