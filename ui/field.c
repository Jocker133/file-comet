// ui/field.c -- champ de saisie dessine. Voir field.h.

#include <math.h>        // floorf
#include "field.h"
#include "ui.h"          // push_rect, push_ring4
#include "ui_frame.h"    // g_dpi_scale
#include "textedit.h"    // tx_prefix_width
#include "ime.h"         // ime_caret

#define FIELD_R 5.0f     // rayon du cadre (px logiques)

static Color op(Color c, float o) { c.a *= o; return c; }
static float snap(float v) { return floorf(v + 0.5f); }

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
        float cx = snap(ox + cp) - 1.0f;   // juste a gauche de la frontiere
        n += push_rect(a, cx, ty, cw, lh, COL(op(th->text, opacity)), 0, c0, cly, c1 - c0, clh);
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
