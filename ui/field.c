// ui/field.c -- champ de saisie dessine. Voir field.h.

#include <math.h>        // floorf, fmod, powf
#include "field.h"
#include "ui.h"          // push_rect, push_ring4
#include "ui_frame.h"    // g_dpi_scale
#include "textedit.h"    // tx_prefix_width
#include "ime.h"         // ime_caret

#define FIELD_R 5.0f     // rayon du cadre (px logiques)

static Color op(Color c, float o) { c.a *= o; return c; }
static float snap(float v) { return floorf(v + 0.5f); }

// --- Curseur ANIME (reglage "Animations") ---
// Il PULSE : plein, puis s'efface et revient en douceur, une fois par seconde environ ; une frappe
// ou un deplacement le rallume, au milieu de sa phase pleine. Et il GLISSE : sa position affichee
// rattrape la vraie en ~70 ms. Pendant qu'il avance (une frappe), un bloc d'accent couvre le
// chemin qui reste -- la lettre tapee apparait sur l'accent, qui se replie vers le curseur ; quand
// il recule (un retour arriere), le chemin est derriere la fin du texte : seul le curseur passe a
// l'accent, le temps d'arriver. Valeurs reglees au pixel, en lumiere lineaire.
#define CARET_SPEED   38.0f    // poursuite de la position (lissage exponentiel)
#define CARET_PERIOD  1046.0   // ms : un cycle complet
#define CARET_HOLD    150.0    // ms pleins de chaque cote du depart (300 ms par cycle)
#define CARET_FADE    370.0    // ms pour s'effacer
#define CARET_RISE    376.0    // ms pour revenir
#define CARET_PEAK    0.81f    // opacite atteinte par la pulsation (le plein vaut 1)
static const EditField *s_ce;  // champ dont on suit le curseur (un seul a le focus)
static float  s_cx, s_ct;      // position affichee / visee a la frame precedente
static double s_c0;            // depart du cycle (derniere frappe ou deplacement)

// Opacite du curseur `p` ms apres le depart du cycle ; demande le reveil qui suivra.
static float caret_alpha(double p) {
    p = fmod(p, CARET_PERIOD);
    if (p < CARET_HOLD) { ui_wake_in(CARET_HOLD - p); return 1.0f; }
    if (p >= CARET_HOLD + CARET_FADE + CARET_RISE) { ui_wake_in(CARET_PERIOD - p + CARET_HOLD); return 1.0f; }
    ui_wake_in(16.0);   // en fondu : une image toutes les ~16 ms
    if (p < CARET_HOLD + CARET_FADE) return CARET_PEAK * powf(1.0f - (float)((p - CARET_HOLD) / CARET_FADE), 1.4f);
    return CARET_PEAK * powf((float)((p - CARET_HOLD - CARET_FADE) / CARET_RISE), 1.4f);
}

int field_text(Arena *a, Font *f, const Theme *th, EditField *e, const char *buf, const char *hint,
               float x, float y, float w, float h, int flags, float opacity,
               float clx, float cly, float clw, float clh, int *cnt) {
    float s = g_dpi_scale, lh = f->line_height;
    int focus = (flags & FIELD_FOCUS) != 0;
    float cw = snap(s); if (cw < 1.0f) cw = 1.0f;   // epaisseur du curseur : pixels entiers
    ef_clamp(e, buf);

    // Decalage : le curseur reste dans le champ, et le texte n'est jamais pousse plus loin que
    // necessaire (pas de vide a droite quand il raccourcit).
    float tw = font_text_width(f, buf);
    float cp = tx_prefix_width(f, buf, e->caret);
    if (focus) {
        if (cp - e->scroll_x > w - cw) e->scroll_x = cp - (w - cw);
        if (cp - e->scroll_x < 0.0f)   e->scroll_x = cp;
    }
    float maxs = tw + cw - w;
    if (e->scroll_x > maxs) e->scroll_x = maxs;
    if (e->scroll_x < 0.0f) e->scroll_x = 0.0f;

    float ox = x - e->scroll_x, ty = y + (h - lh) * 0.5f;
    // Coupe : la zone du texte (avec 2 px a gauche pour l'approche des glyphes) ET le clip.
    float c0 = x - 2.0f * s, c1 = x + w;
    if (c0 < clx) c0 = clx;
    if (c1 > clx + clw) c1 = clx + clw;
    if (c1 <= c0) return 0;
    int n = 0;

    // Curseur : position visee, position affichee (glisse), opacite (pulse).
    float cx = snap(ox + cp) - 1.0f;   // juste a gauche de la frontiere
    float cxa = cx, ca = 1.0f;
    if (focus) {
        if (e != s_ce) { s_ce = e; s_cx = s_ct = cx; s_c0 = g_anim_now_ms; }
        if (cx != s_ct) { s_ct = cx; s_c0 = g_anim_now_ms; }   // frappe, deplacement : rallume
        if (g_anim_enabled) {
            if (ui_anim(&s_cx, cx, CARET_SPEED, 0.5f)) g_dirty = 1;
            cxa = s_cx;
            ca = caret_alpha(g_anim_now_ms - s_c0);
        } else {
            s_cx = cx;
        }
    }

    int sel = focus && ef_has_sel(e) && buf[0];
    float sx0 = 0.0f, sx1 = 0.0f;
    if (sel) {
        sx0 = snap(ox + tx_prefix_width(f, buf, ef_sel_lo(e)));
        sx1 = snap(ox + tx_prefix_width(f, buf, ef_sel_hi(e)));
        if (sx0 < c0) sx0 = c0;
        if (sx1 > c1) sx1 = c1;
        if (sx1 > sx0)
            n += push_rect(a, sx0, ty, sx1 - sx0, lh, COL(op(th->accent, opacity)), 0, c0, cly, c1 - c0, clh);
        else sel = 0;
    }
    // Le curseur AVANCE (frappe) : bloc d'accent sur le chemin qui lui reste, sous le texte.
    if (focus && !sel && cxa < cx - 0.5f) {
        float bx0 = snap(cxa), bx1 = cx;
        if (bx0 < c0) bx0 = c0;
        if (bx1 > c1) bx1 = c1;
        if (bx1 > bx0)
            n += push_rect(a, bx0, ty, bx1 - bx0, lh, COL(op(th->accent, opacity)), 0, c0, cly, c1 - c0, clh);
    }
    if (buf[0]) {
        Color tc = op(th->text, opacity);
        if (sel) {   // trois passes coupees : normal | BLANC dans la selection | normal
            if (sx0 > c0) n += font_emit_text(a, f, buf, ox, ty, COL(tc), c0, cly, sx0 - c0, clh);
            n += font_emit_text(a, f, buf, ox, ty, 1.0f, 1.0f, 1.0f, opacity, sx0, cly, sx1 - sx0, clh);
            if (sx1 < c1) n += font_emit_text(a, f, buf, ox, ty, COL(tc), sx1, cly, c1 - sx1, clh);
        } else {
            n += font_emit_text(a, f, buf, ox, ty, COL(tc), c0, cly, c1 - c0, clh);
        }
    } else if (hint && hint[0]) {
        n += font_emit_text(a, f, hint, ox, ty, COL(op(th->text_faint, opacity)), c0, cly, c1 - c0, clh);
    }
    if (focus) {
        // Il RECULE (retour arriere) : il passe a l'accent le temps d'arriver ; sinon il pulse.
        Color cc = (cxa > cx + 0.5f) ? th->accent : th->text;
        if (cxa <= cx + 0.5f) cc.a *= ca;
        n += push_rect(a, cx, ty, cw, lh, COL(op(cc, opacity)), 0, c0, cly, c1 - c0, clh);
        ime_caret(cx, ty, lh);
    }
    if (cnt) *cnt += n;
    return n;
}

int field_frame(Arena *a, const Theme *th, float x, float y, float w, float h, int focused,
                float opacity, float clx, float cly, float clw, float clh, int *cnt) {
    float r = FIELD_R * g_dpi_scale;
    int n = push_rect(a, x, y, w, h, COL(op(th->base, opacity)), r, clx, cly, clw, clh);
    n += push_ring4(a, (float)(int)x + 0.5f, (float)(int)y + 0.5f, (float)(int)w - 1.0f, (float)(int)h - 1.0f,
                    COL(op(focused ? th->accent : th->separator, opacity)), r, r, r, r, 1.0f,
                    clx, cly, clw, clh);
    if (cnt) *cnt += n;
    return n;
}
