// app/ctxedit.c -- editeur du menu d'un element (voir ctxedit.h).

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string.h>
#include <stdio.h>
#include <math.h>
#include "ctxedit.h"
#include "ctxlayout.h"
#include "ui_state.h"
#include "widgets.h"
#include "ui.h"
#include "font.h"
#include "theme.h"
#include "i18n.h"
#include "scroll.h"
#include "settings.h"
#include "commands.h"
#include "menu.h"       // glyphes ICON_M_*, ICON_CHEVRON_*

int g_cme_open = 0;

static CtxLayout s_work;              // la disposition en cours d'edition
static float     s_scroll = 0.0f;
static ScrollView s_sv;
static int       s_pv_kind = 0;       // apercu : 0 fichier, 1 dossier, 2 archive, 3 raccourci
static int       s_pv_more = 0;       // apercu : "Plus" deplie
static float     s_rx, s_ry, s_rw, s_rh;

// Glisser : appui sur une ligne deplacable, puis deplacement au-dela d'un seuil.
static int   s_press = 0, s_drag = 0;
static int   s_dz = 0, s_di = 0;      // ce qu'on deplace (zone, rang)
static float s_px = 0, s_py = 0;      // point d'appui
static int   s_tz = -1, s_ti = 0;     // ou on le lacherait (zone < 0 : nulle part)
static float s_ty = 0;                // ordonnee (ecran) du trait d'insertion
#define CME_ARMED 0x434D4544u         // "CMED" : garde la souris capturee pendant le glisser

// --- Entrees : libelle, icone, condition d'apparition --------------------------------------
static const char *entry_label(int e) {
    switch (e) {
        case CE_OPEN:        return tr(STR_MENU_OPEN);
        case CE_OPENWITH:    return tr(STR_CME_OPENWITH);
        case CE_CUT:         return tr(STR_MENU_CUT);
        case CE_COPY:        return tr(STR_MENU_COPY);
        case CE_PASTE:       return tr(STR_MENU_PASTE);
        case CE_RENAME:      return tr(STR_MENU_RENAME);
        case CE_SAFERENAME:  return tr(STR_SR_TITLE);
        case CE_DELETE:      return tr(STR_MENU_DELETE);
        case CE_DELETEPERM:  return tr(STR_DELPERM_TITLE);
        case CE_ORDERUP:     return tr(STR_CMDA_ORDER_UP);
        case CE_ORDERDOWN:   return tr(STR_CMDA_ORDER_DOWN);
        case CE_COLOR:       return tr(STR_MENU_COLOR);
        case CE_TAGS:        return tr(STR_COL_TITLE);
        case CE_COPYPATH:    return tr(STR_MENU_COPYPATH);
        case CE_COMPARE:     return tr(STR_CMP_WITH);
        case CE_ZIP:         return tr(STR_MENU_ZIP_COMPRESS);
        case CE_TGZ:         return tr(STR_MENU_TGZ_COMPRESS);
        case CE_EXTRACTHERE: return tr(STR_MENU_EXTRACT_HERE);
        case CE_EXTRACTTO:   return tr(STR_CME_EXTRACTTO);
        case CE_OPENTARGET:  return tr(STR_MENU_OPENTARGET);
        case CE_SHELL:       return tr(STR_CME_SHELL);
        case CE_PROPERTIES:  return tr(STR_MENU_PROPERTIES);
    }
    return "";
}

static unsigned entry_icon(int e) {
    switch (e) {
        case CE_OPEN: case CE_OPENTARGET:      return ICON_M_OPEN;
        case CE_OPENWITH:                      return 0xE7AC;   // ouvrir avec
        case CE_CUT:                           return ICON_M_CUT;
        case CE_COPY:                          return ICON_M_COPY;
        case CE_PASTE:                         return ICON_M_PASTE;
        case CE_RENAME: case CE_SAFERENAME:    return ICON_M_RENAME;
        case CE_DELETE: case CE_DELETEPERM:    return ICON_M_DELETE;
        case CE_ORDERUP:                       return ICON_CHEVRON_UP;
        case CE_ORDERDOWN:                     return ICON_CHEVRON_DOWN;
        case CE_COLOR:                         return 0xE790;   // palette
        case CE_TAGS:                          return 0xE8EC;   // etiquette
        case CE_COPYPATH:                      return ICON_M_COPYPATH;
        case CE_COMPARE:                       return ICON_VIEWCOL;
        case CE_ZIP: case CE_TGZ:              return ICON_M_ZIP;
        case CE_EXTRACTHERE: case CE_EXTRACTTO:return ICON_M_EXTRACT;
        case CE_SHELL:                         return 0xE71D;   // grille d'applications
        case CE_PROPERTIES:                    return ICON_M_PROPS;
    }
    return 0;
}

// Quand l'entree apparait-elle ? (StrId de la condition, ou -1 : toujours)
static int entry_cond(int e) {
    switch (e) {
        case CE_OPENWITH:    return STR_CME_C_FILES;
        case CE_RENAME:      return STR_CME_C_NOSEARCH;
        case CE_SAFERENAME:  return STR_CME_C_MULTI;
        case CE_ORDERUP: case CE_ORDERDOWN: return STR_CME_C_ORDER;
        case CE_COMPARE:     return STR_CME_C_DIRS;
        case CE_EXTRACTHERE: case CE_EXTRACTTO: return STR_CME_C_ARCHIVES;
        case CE_OPENTARGET:  return STR_CME_C_LINKS;
    }
    return -1;
}

// L'entree a-t-elle un sens dans l'apercu choisi ?
static int entry_present(int e) {
    switch (e) {
        case CE_SAFERENAME:  return 0;   // l'apercu montre UN element
        case CE_OPENWITH:    return s_pv_kind != 1;   // Windows ne le propose pas sur un dossier
        case CE_COMPARE:     return s_pv_kind == 1;
        case CE_EXTRACTHERE: case CE_EXTRACTTO: return s_pv_kind == 2;
        case CE_OPENTARGET:  return s_pv_kind == 3;
    }
    return 1;
}

static int entry_is_sub(int e) { return e == CE_COLOR || e == CE_TAGS; }

// Raccourci affiche a droite d'une entree (la meme source que le vrai menu).
static const char *entry_shortcut(int e, char *buf, int cap) {
    static const char *const ids[CE_COUNT] = {
        [CE_CUT] = "file.cut", [CE_COPY] = "file.copy", [CE_PASTE] = "file.paste",
        [CE_RENAME] = "file.rename", [CE_DELETE] = "file.delete", [CE_DELETEPERM] = "file.delete_perm",
        [CE_ORDERUP] = "order.up", [CE_ORDERDOWN] = "order.down" };
    buf[0] = 0;
    if (e == CE_PROPERTIES) command_combo(MODK_ALT, VK_RETURN, buf, cap);
    else if (e >= 0 && e < CE_COUNT && ids[e]) command_shortcut_id(ids[e], buf, cap);
    return buf;
}

// --- Libelles de Windows proposes : vus pendant la session, plus ceux deja masques ----------
static const char *s_names[CTXL_SHELL_MAX * 3];
static int         s_nnames = 0;
static void names_build(void) {
    s_nnames = 0;
    int cap = (int)(sizeof(s_names) / sizeof(s_names[0]));
    for (int i = 0; i < ctxl_seen_count() && s_nnames < cap; i++) s_names[s_nnames++] = ctxl_seen_at(i);
    for (int i = 0; i < s_work.nshell && s_nnames < cap; i++) {
        int dup = 0;
        for (int k = 0; k < ctxl_seen_count() && !dup; k++)
            dup = _stricmp(ctxl_seen_at(k), s_work.shell_hidden[i]) == 0;
        if (!dup) s_names[s_nnames++] = s_work.shell_hidden[i];
    }
}

// --- Lignes de la colonne de gauche ---------------------------------------------------------
enum { R_HDR, R_ENTRY, R_SEP, R_EMPTY, R_NAME, R_NONAME };
typedef struct { int kind, zone, idx, name; float y, h; } Row;
static Row   s_rows[CZ_COUNT * (CTXL_SLOTS + 2) + CTXL_SHELL_MAX * 3 + 8];
static int   s_nrows = 0;
static float s_zone_y0[CZ_COUNT], s_zone_y1[CZ_COUNT];   // cadre de chaque zone (coordonnees contenu)

static float rows_layout(void) {
    float ds = g_dpi_scale, y = 0.0f;
    int cap = (int)(sizeof(s_rows) / sizeof(s_rows[0]));
    s_nrows = 0;
    names_build();
#define ROW(k, z, i, nm, hh) do { if (s_nrows < cap) { Row *r_ = &s_rows[s_nrows++]; \
        r_->kind = (k); r_->zone = (z); r_->idx = (i); r_->name = (nm); r_->y = y; r_->h = (hh); } \
        y += (hh); } while (0)
    for (int z = 0; z < CZ_COUNT; z++) {
        ROW(R_HDR, z, 0, 0, (z ? 34.0f : 26.0f) * ds);
        s_zone_y0[z] = y;
        y += 4.0f * ds;
        if (s_work.n[z] == 0) ROW(R_EMPTY, z, 0, 0, 30.0f * ds);
        for (int i = 0; i < s_work.n[z]; i++) {
            int e = s_work.slot[z][i];
            if (e == CE_SEP) { ROW(R_SEP, z, i, 0, 14.0f * ds); continue; }
            ROW(R_ENTRY, z, i, 0, 26.0f * ds);
            if (e == CE_SHELL) {
                if (s_nnames == 0) ROW(R_NONAME, z, i, 0, 22.0f * ds);
                for (int k = 0; k < s_nnames; k++) ROW(R_NAME, z, i, k, 22.0f * ds);
            }
        }
        y += 4.0f * ds;
        s_zone_y1[z] = y;
    }
#undef ROW
    return y;
}

// --- Petits dessins ---------------------------------------------------------------------------
static Arena *A(void) { return &g_small_arena; }

static void grip(const Theme *th, float x, float cy, float a, float clx, float cly, float clw, float clh) {
    float ds = g_dpi_scale, d = 2.0f * ds;
    Color c = th->text_faint; c.a *= a;
    for (int r = -1; r <= 1; r++)
        for (int k = 0; k < 2; k++)
            push_rect(A(), x + (float)k * 4.0f * ds, cy + (float)r * 4.0f * ds - d * 0.5f, d, d, COL(c), d * 0.5f,
                      clx, cly, clw, clh);
}

// Case a cocher dans la bande de la carte (push_checkbox ecrit dans l'arene de frame, avec la
// grande police : sa coche y viendrait du mauvais atlas).
static void cbox(const Theme *th, float x, float y, float sz, int on, float clx, float cly, float clw, float clh) {
    if (on) {
        push_rect(A(), x, y, sz, sz, COL(th->accent), 4.0f * g_dpi_scale, clx, cly, clw, clh);
        font_emit_icon_sized(A(), &g_menu_font, ICON_CHECK, x, y, sz, sz, sz * 0.72f, 1.0f, 1.0f, 1.0f, 1.0f,
                             clx, cly, clw, clh);
    } else {
        Color ring = th->text_faint; ring.a = 0.55f;
        push_ring4(A(), x + 0.5f, y + 0.5f, sz - 1.0f, sz - 1.0f, COL(ring), 4.0f * g_dpi_scale, 4.0f * g_dpi_scale,
                   4.0f * g_dpi_scale, 4.0f * g_dpi_scale, 1.0f, clx, cly, clw, clh);
    }
}

static float tag_pill(const Theme *th, const char *s, float right, float cy, float a,
                      float clx, float cly, float clw, float clh) {
    Font *f = &g_menu_font;
    float ds = g_dpi_scale, tw = font_text_width(f, s), pw = tw + 12.0f * ds, ph = f->line_height + 2.0f * ds;
    float x = right - pw, y = cy - ph * 0.5f;
    Color bg = th->text_faint; bg.a = 0.14f * a;
    Color tc = th->text_dim; tc.a *= a;
    push_rect(A(), x, y, pw, ph, COL(bg), ph * 0.5f, clx, cly, clw, clh);
    font_emit_text(A(), f, s, x + 6.0f * ds, y + 1.0f * ds, COL(tc), clx, cly, clw, clh);
    return pw;
}

// --- Ouverture / fermeture ---------------------------------------------------------------------
void ctxedit_open(void) {
    s_work = g_ctxl;
    ctxl_normalize(&s_work);
    s_scroll = 0.0f;
    s_press = s_drag = 0; s_tz = -1;
    s_pv_kind = 0; s_pv_more = 0;
    g_cme_open = 1;
    g_dirty = 1;
}

static void cme_close(void) {
    g_cme_open = 0;
    s_press = s_drag = 0;
    if (g_btn_armed == CME_ARMED) g_btn_armed = 0;
    g_dirty = 1;
}

static void cme_save(void) {
    ctxl_normalize(&s_work);
    if (!ctxl_equal(&s_work, &g_ctxl)) { g_ctxl = s_work; settings_mark_dirty(); }
    cme_close();
}

void ctxedit_close_request(void) {
    if (!g_cme_open) return;
    if (ctxl_equal(&s_work, &g_ctxl)) cme_close();   // sinon : un clic de travers ne jette rien
}

int ctxedit_over(void) {
    return g_cme_open && g_mouse_x >= s_rx && g_mouse_x < s_rx + s_rw &&
           g_mouse_y >= s_ry && g_mouse_y < s_ry + s_rh;
}

int ctxedit_dragging(void) { return g_cme_open && s_press; }

int ctxedit_key(unsigned vk) {
    if (!g_cme_open) return 0;
    if (vk == VK_ESCAPE) {
        if (s_press) { s_press = s_drag = 0; s_tz = -1; if (g_btn_armed == CME_ARMED) g_btn_armed = 0; }
        else cme_close();
    } else if (vk == VK_RETURN) {
        cme_save();
    }
    g_dirty = 1;
    return 1;
}

int ctxedit_char(unsigned c) { (void)c; return g_cme_open; }

void ctxedit_wheel(int delta) {
    if (!g_cme_open) return;
    scroll_wheel(&s_sv, delta, 26.0f * g_dpi_scale * 2.0f);
    g_dirty = 1;
}

// --- Apercu : le menu tel qu'il s'ouvrira sur l'element choisi -----------------------------
static void preview_rows(const Theme *th, int zone, float x, float w, float *y, float indent,
                         float clx, float cly, float clw, float clh, int *any) {
    Font *f = &g_menu_font;
    float ds = g_dpi_scale, rowh = UI_H_MENU_ROW * ds, lh = f->line_height;
    unsigned char present[CE_COUNT];
    for (int e = 0; e < CE_COUNT; e++) present[e] = (unsigned char)entry_present(e);
    signed char seq[CTXL_SLOTS];
    int n = ctxl_resolve(&s_work, zone, present, seq, CTXL_SLOTS);
    for (int k = 0; k < n; k++) {
        int e = seq[k];
        if (e == CE_SEP) { menu_sep(A(), th, x, w, *y, 1.0f, clx, cly, clw, clh, NULL); *y += UI_H_MENU_SEP * ds; continue; }
        if (e == CE_SHELL) {
            // Les entrees de Windows vues pendant la session, sinon une ligne qui les represente.
            int shown = 0;
            for (int i = 0; i < ctxl_seen_count(); i++) {
                if (ctxl_shell_hidden(&s_work, ctxl_seen_at(i))) continue;
                int hov = menu_row_hover(x, w, *y, rowh);
                Color fg = menu_row(A(), th, x, w, *y, rowh, hov ? MENU_LIT : 0, 1.0f, clx, cly, clw, clh, NULL);
                font_emit_icon_sized(A(), f, 0xE71D, menu_icon_x(x) + indent, *y, UI_MENU_ICON_W * ds, rowh, 13.0f * ds,
                                     COL(fg), clx, cly, clw, clh);
                font_emit_text(A(), f, ctxl_seen_at(i), menu_label_x(x, 1) + indent, *y + (rowh - lh) * 0.5f, COL(fg),
                               clx, cly, x + w - 8.0f * ds - clx, clh);
                *y += rowh; shown++; *any = 1;
            }
            if (!shown && ctxl_seen_count() == 0) {
                Color fg = th->text_faint;
                font_emit_icon_sized(A(), f, 0xE71D, menu_icon_x(x) + indent, *y, UI_MENU_ICON_W * ds, rowh, 13.0f * ds,
                                     COL(fg), clx, cly, clw, clh);
                font_emit_text(A(), f, tr(STR_CME_SHELL), menu_label_x(x, 1) + indent, *y + (rowh - lh) * 0.5f, COL(fg),
                               clx, cly, x + w - 8.0f * ds - clx, clh);
                *y += rowh; *any = 1;
            }
            continue;
        }
        int hov = menu_row_hover(x, w, *y, rowh);
        Color fg = menu_row(A(), th, x, w, *y, rowh, hov ? MENU_LIT : 0, 1.0f, clx, cly, clw, clh, NULL);
        if (!entry_is_sub(e))
            font_emit_icon_sized(A(), f, entry_icon(e), menu_icon_x(x) + indent, *y, UI_MENU_ICON_W * ds, rowh,
                                 15.0f * ds, COL(fg), clx, cly, clw, clh);
        float right = menu_right_x(x, w);
        if (entry_is_sub(e)) {
            font_emit_icon_sized(A(), f, ICON_CHEVRON_RIGHT, right - 13.0f * ds, *y, 13.0f * ds, rowh, 9.0f * ds,
                                 COL(fg), clx, cly, clw, clh);
            right -= 17.0f * ds;
        } else {
            char sc[64];
            entry_shortcut(e, sc, (int)sizeof(sc));
            if (sc[0]) {
                Color sct = hov ? (Color){ 1, 1, 1, 0.92f } : th->text_dim;
                float tw = font_text_width(f, sc);
                font_emit_text(A(), f, sc, right - tw, *y + (rowh - lh) * 0.5f, COL(sct), clx, cly, clw, clh);
                right -= tw + 12.0f * ds;
            }
        }
        char lbl[200];
        text_ellide(f, lbl, (int)sizeof(lbl), entry_label(e), right - (menu_label_x(x, 1) + indent));
        font_emit_text(A(), f, lbl, menu_label_x(x, 1) + indent, *y + (rowh - lh) * 0.5f, COL(fg),
                       clx, cly, clw, clh);
        *y += rowh; *any = 1;
    }
}

static void draw_preview(const Theme *th, float x, float y, float w, float h) {
    Font *f = &g_menu_font;
    float ds = g_dpi_scale, lh = f->line_height, rowh = UI_H_MENU_ROW * ds;

    // Choix de l'element : quatre pastilles.
    {
        static const int lbl[4] = { STR_CME_PV_FILE, STR_CME_PV_DIR, STR_CME_PV_ARCHIVE, STR_CME_PV_LINK };
        font_emit_text(A(), f, tr(STR_CME_PREVIEW), x, y + 4.0f * ds, COL(th->text_dim), x, y, w, h);
        float cx = x + font_text_width(f, tr(STR_CME_PREVIEW)) + 10.0f * ds, cy = y, chh = lh + 8.0f * ds;
        for (int k = 0; k < 4; k++) {
            const char *s = tr(lbl[k]);
            float cw = font_text_width(f, s) + 16.0f * ds;
            if (cx + cw > x + w) { cx = x; cy += chh + 6.0f * ds; }
            int on = (s_pv_kind == k);
            int hov = !s_drag && g_mouse_x >= cx && g_mouse_x < cx + cw && g_mouse_y >= cy && g_mouse_y < cy + chh;
            Color bg = on ? th->accent : th->text_faint;
            bg.a = on ? 1.0f : (hov ? 0.22f : 0.12f);
            push_rect(A(), cx, cy, cw, chh, COL(bg), chh * 0.5f, x, y, w, h);
            Color tc = on ? (Color){ 1, 1, 1, 1 } : th->text;
            font_emit_text(A(), f, s, cx + 8.0f * ds, cy + 4.0f * ds, COL(tc), x, y, w, h);
            if (hov && g_click) { s_pv_kind = k; g_click = 0; g_dirty = 1; }
            cx += cw + 6.0f * ds;
        }
        float used = cy + chh + 10.0f * ds - y;
        y += used; h -= used;
    }

    // La carte du menu.
    float mw = w;
    push_card(A(), th, &CARD_POPUP, x, y, mw, h, th->menu_bg, 1.0f, x - 20.0f * ds, y - 4.0f * ds, w + 40.0f * ds, h + 30.0f * ds);
    float clx = x, cly = y, clw = mw, clh = h;
    float yy = y;
    // Champ de recherche (inerte).
    {
        float sh = 30.0f * ds;
        font_emit_icon_sized(A(), f, ICON_M_SEARCH, x + 12.0f * ds, yy, 16.0f * ds, sh, 13.0f * ds, COL(th->text_dim),
                             clx, cly, clw, clh);
        font_emit_text(A(), f, tr(STR_MENU_SEARCH), x + 34.0f * ds, yy + (sh - lh) * 0.5f, COL(th->text_faint),
                       clx, cly, clw, clh);
        Color sl = th->text_faint; sl.a = 0.18f;
        push_rect(A(), x + 1.0f, yy + sh - 1.0f, mw - 2.0f, 1.0f, COL(sl), 0, clx, cly, clw, clh);
        yy += sh;
    }
    // Barre d'icones.
    {
        unsigned char present[CE_COUNT];
        for (int e = 0; e < CE_COUNT; e++) present[e] = (unsigned char)entry_present(e);
        signed char seq[CTXL_SLOTS];
        int n = ctxl_resolve(&s_work, CZ_STRIP, present, seq, CTXL_SLOTS);
        if (n > 0) {
            const char *lb[CTXL_SLOTS];
            for (int k = 0; k < n; k++) lb[k] = entry_label(seq[k]);
            float bh = menu_strip_btn_h(), sth = bh + 2.0f * MENU_STRIP_PADY;
            float bw = menu_strip_btn_w(lb, n, mw), by = yy + MENU_STRIP_PADY;
            for (int k = 0; k < n; k++) {
                float bx = x + MENU_STRIP_PADX + (float)k * (bw + MENU_STRIP_GAP);
                if (bx + bw > x + mw) break;
                menu_strip_button(A(), th, seq[k], entry_icon(seq[k]), lb[k], bx, by, bw, 0,
                                  clx, cly, clw, clh, NULL);
            }
            Color sl = th->text_faint; sl.a = 0.18f;
            push_rect(A(), x + 1.0f, yy + sth - 1.0f, mw - 2.0f, 1.0f, COL(sl), 0, clx, cly, clw, clh);
            yy += sth;
        }
    }
    yy += UI_PAD_MENU_V * ds;
    int any = 0;
    preview_rows(th, CZ_MENU, x, mw, &yy, 0.0f, clx, cly, clw, clh, &any);
    // "Plus" : une ligne a chevron, qu'un clic deplie dans l'apercu.
    {
        unsigned char present[CE_COUNT];
        for (int e = 0; e < CE_COUNT; e++) present[e] = (unsigned char)entry_present(e);
        signed char seq[CTXL_SLOTS];
        int n = ctxl_resolve(&s_work, CZ_MORE, present, seq, CTXL_SLOTS);
        if (n > 0) {
            if (any) { menu_sep(A(), th, x, mw, yy, 1.0f, clx, cly, clw, clh, NULL); yy += UI_H_MENU_SEP * ds; }
            int hov = !s_drag && menu_row_hover(x, mw, yy, rowh) && g_mouse_y >= cly && g_mouse_y < cly + clh;
            Color fg = menu_row(A(), th, x, mw, yy, rowh, hov ? MENU_LIT : 0, 1.0f, clx, cly, clw, clh, NULL);
            font_emit_icon_sized(A(), f, 0xE712, menu_icon_x(x), yy, UI_MENU_ICON_W * ds, rowh, 15.0f * ds, COL(fg),
                                 clx, cly, clw, clh);
            font_emit_text(A(), f, tr(STR_MENU_MORE), menu_label_x(x, 1), yy + (rowh - lh) * 0.5f, COL(fg),
                           clx, cly, clw, clh);
            font_emit_icon_sized(A(), f, s_pv_more ? ICON_CHEVRON_DOWN : ICON_CHEVRON_RIGHT,
                                 menu_right_x(x, mw) - 13.0f * ds, yy, 13.0f * ds, rowh, 9.0f * ds, COL(fg),
                                 clx, cly, clw, clh);
            if (hov && g_click) { s_pv_more = !s_pv_more; g_click = 0; g_dirty = 1; }
            yy += rowh;
            if (s_pv_more) preview_rows(th, CZ_MORE, x, mw, &yy, 20.0f * ds, clx, cly, clw, clh, &any);
        }
    }
}

// --- Dessin ------------------------------------------------------------------------------------
void ctxedit_draw(const Theme *th, int w, int h) {
    if (!g_cme_open) return;
    Font *f = &g_menu_font;
    float ds = g_dpi_scale, lh = f->line_height, pad = 16.0f * ds;

    float pw = 860.0f * ds; if (pw > (float)w - 48.0f * ds) pw = (float)w - 48.0f * ds;
    float ph = 720.0f * ds; if (ph > (float)h - 64.0f * ds) ph = (float)h - 64.0f * ds;
    if (ph < 320.0f * ds) ph = 320.0f * ds;
    float px = ((float)w - pw) * 0.5f, py = ((float)h - ph) * 0.5f;
    if (py < 24.0f * ds) py = 24.0f * ds;
    s_rx = px; s_ry = py; s_rw = pw; s_rh = ph;
    push_card(A(), th, &CARD_DIALOG, px, py, pw, ph, th->menu_bg, 1.0f, 0, 0, (float)w, (float)h);

    // En-tete : titre, sous-titre, fermer.
    float hy = py + pad;
    font_emit_text(A(), f, tr(STR_CME_TITLE), px + pad, hy, COL(th->text), px, py, pw, ph);
    font_emit_text(A(), f, tr(STR_CME_SUB), px + pad + font_text_width(f, tr(STR_CME_TITLE)) + 10.0f * ds, hy,
                   COL(th->text_faint), px, py, pw, ph);
    {
        float cb = 28.0f * ds;
        if (button_icon(A(), f, th, &BTN_CARD_CLOSE, px + pw - pad + 4.0f * ds - cb, hy - 6.0f * ds, cb, cb,
                        ICON_WIN_CLOSE, 13.0f * ds, 0, 1.0f, px, py, pw, ph, NULL, 0) & BTN_CLICKED) {
            cme_close();
            return;
        }
    }

    float body_y = hy + lh + 14.0f * ds;
    float foot_h = 48.0f * ds;
    float body_h = py + ph - foot_h - body_y;
    float left_w = (pw - 2.0f * pad) * 0.54f;
    float lx = px + pad, ly = body_y, lw = left_w, lhh = body_h;

    // ---------------- Colonne de gauche : la disposition ----------------
    float content = rows_layout();
    scroll_layout(&s_sv, &SCROLL_CARD, &s_scroll, lx, ly, lw, lhh, content);
    if (!s_press) scroll_input(&s_sv, &SCROLL_CARD);
    float sbw = s_sv.has_bar ? scroll_gutter(&SCROLL_CARD) : 0.0f;
    float rw = lw - sbw - 4.0f * ds;
    float oy = ly - s_scroll;   // ordonnee ecran du haut du contenu

    // Defilement automatique pendant un glisser, pres des bords.
    if (s_drag) {
        float edge = 28.0f * ds, sp = 0.0f;
        if (g_mouse_y < ly + edge)        sp = -(ly + edge - (float)g_mouse_y);
        else if (g_mouse_y > ly + lhh - edge) sp = (float)g_mouse_y - (ly + lhh - edge);
        if (sp != 0.0f) {
            s_scroll += sp * 12.0f * g_anim_dt;
            float mx = content - lhh; if (mx < 0) mx = 0;
            if (s_scroll < 0) s_scroll = 0;
            if (s_scroll > mx) s_scroll = mx;
            oy = ly - s_scroll;
            g_dirty = 1;
        }
    }

    int in_list = g_mouse_x >= lx && g_mouse_x < lx + rw && g_mouse_y >= ly && g_mouse_y < ly + lhh;

    // Cadre de chaque zone.
    for (int z = 0; z < CZ_COUNT; z++) {
        Color rc = th->text_faint; rc.a = 0.30f;
        float r5 = 7.0f * ds;
        push_ring4(A(), lx, oy + s_zone_y0[z], rw, s_zone_y1[z] - s_zone_y0[z], COL(rc), r5, r5, r5, r5, 1.0f,
                   lx - 2.0f, ly, rw + 4.0f, lhh);
    }

    int clicked_row = -1;
    for (int r = 0; r < s_nrows; r++) {
        const Row *R = &s_rows[r];
        float y = oy + R->y;
        if (y + R->h <= ly || y >= ly + lhh) continue;
        int hov = in_list && !s_drag && g_mouse_y >= y && g_mouse_y < y + R->h;
        float cy = y + R->h * 0.5f;
        float clx = lx - 2.0f, cly = ly, clw = rw + 4.0f, clh = lhh;
        switch (R->kind) {
        case R_HDR: {
            static const int zl[CZ_COUNT] = { STR_CME_STRIP, STR_CME_MENU, STR_CME_MORE };
            font_emit_text(A(), f, tr(zl[R->zone]), lx + 2.0f * ds, y + R->h - lh - 6.0f * ds, COL(th->text_dim),
                           clx, cly, clw, clh);
            break;
        }
        case R_EMPTY:
            font_emit_text(A(), f, tr(R->zone == CZ_STRIP ? STR_CME_STRIP_EMPTY : STR_CME_MORE_EMPTY),
                           lx + 14.0f * ds, cy - lh * 0.5f, COL(th->text_faint), clx, cly, clw, clh);
            break;
        case R_SEP: {
            int src = s_drag && R->zone == s_dz && R->idx == s_di;
            float a = src ? 0.35f : 1.0f;
            if (hov) { Color hc = th->hover; push_rect(A(), lx + 4.0f * ds, y, rw - 8.0f * ds, R->h, COL(hc), 5.0f * ds, clx, cly, clw, clh); }
            grip(th, lx + 10.0f * ds, cy, a, clx, cly, clw, clh);
            Color dc = th->text_faint; dc.a = 0.7f * a;
            for (float dx = lx + 28.0f * ds; dx < lx + rw - 34.0f * ds; dx += 7.0f * ds)
                push_rect(A(), dx, cy - 0.5f, 4.0f * ds, 1.0f, COL(dc), 0, clx, cly, clw, clh);
            float xb = lx + rw - 26.0f * ds;
            int xhov = hov && g_mouse_x >= xb && g_mouse_x < xb + 20.0f * ds;
            Color xc = xhov ? th->text : th->text_faint;
            font_emit_icon_sized(A(), f, ICON_CLOSE, xb, y, 20.0f * ds, R->h, 8.0f * ds, COL(xc), clx, cly, clw, clh);
            if (hov && g_click) {
                if (xhov) { ctxl_remove_at(&s_work, R->zone, R->idx); g_click = 0; g_dirty = 1; }
                else clicked_row = r;
            }
            break;
        }
        case R_ENTRY: {
            int e = s_work.slot[R->zone][R->idx];
            int src = s_drag && R->zone == s_dz && R->idx == s_di;
            int hid = ctxl_hidden(&s_work, e);
            float a = src ? 0.35f : 1.0f;
            if (hov) { Color hc = th->hover; push_rect(A(), lx + 4.0f * ds, y + 1.0f, rw - 8.0f * ds, R->h - 2.0f, COL(hc), 5.0f * ds, clx, cly, clw, clh); }
            grip(th, lx + 10.0f * ds, cy, a, clx, cly, clw, clh);
            float cbx = lx + 24.0f * ds, cbs = 14.0f * ds;
            cbox(th, cbx, cy - cbs * 0.5f, cbs, !hid, clx, cly, clw, clh);
            Color ic = hid ? th->text_faint : th->text_dim; ic.a *= a;
            font_emit_icon_sized(A(), f, entry_icon(e), cbx + cbs + 6.0f * ds, y, 22.0f * ds, R->h, 15.0f * ds, COL(ic),
                                 clx, cly, clw, clh);
            float tx = cbx + cbs + 32.0f * ds;
            float right = lx + rw - 8.0f * ds;
            int cs = entry_cond(e);
            if (cs >= 0) right -= tag_pill(th, tr(cs), right, cy, a, clx, cly, clw, clh) + 8.0f * ds;
            char lbl[200];
            text_ellide(f, lbl, (int)sizeof(lbl), entry_label(e), right - tx);
            Color tc = hid ? th->text_faint : th->text; tc.a *= a;
            font_emit_text(A(), f, lbl, tx, cy - lh * 0.5f, COL(tc), clx, cly, clw, clh);
            if (hid) {   // barre : masquee, mais toujours la
                float tw = font_text_width(f, lbl);
                push_rect(A(), tx, cy, tw, 1.0f, COL(tc), 0, clx, cly, clw, clh);
            }
            if (hov && g_click) {
                if (g_mouse_x >= cbx - 4.0f * ds && g_mouse_x < cbx + cbs + 4.0f * ds) {
                    ctxl_set_hidden(&s_work, e, !hid); g_click = 0; g_dirty = 1;
                } else clicked_row = r;
            }
            break;
        }
        case R_NAME: {
            const char *nm = s_names[R->name];
            int hid = ctxl_shell_hidden(&s_work, nm);
            int src = s_drag && R->zone == s_dz && R->idx == s_di;
            float a = src ? 0.35f : 1.0f;
            if (hov) { Color hc = th->hover; push_rect(A(), lx + 40.0f * ds, y, rw - 44.0f * ds, R->h, COL(hc), 5.0f * ds, clx, cly, clw, clh); }
            float cbx = lx + 50.0f * ds, cbs = 13.0f * ds;
            cbox(th, cbx, cy - cbs * 0.5f, cbs, !hid, clx, cly, clw, clh);
            float tx = cbx + cbs + 8.0f * ds;
            char lbl[200];
            text_ellide(f, lbl, (int)sizeof(lbl), nm, lx + rw - 8.0f * ds - tx);
            Color tc = hid ? th->text_faint : th->text_dim; tc.a *= a;
            font_emit_text(A(), f, lbl, tx, cy - lh * 0.5f, COL(tc), clx, cly, clw, clh);
            if (hid) push_rect(A(), tx, cy, font_text_width(f, lbl), 1.0f, COL(tc), 0, clx, cly, clw, clh);
            if (hov && g_click) { ctxl_shell_set_hidden(&s_work, nm, !hid); g_click = 0; g_dirty = 1; }
            break;
        }
        case R_NONAME:
            font_emit_text(A(), f, tr(STR_CME_SHELL_NONE), lx + 50.0f * ds, cy - lh * 0.5f, COL(th->text_faint),
                           clx, cly, clw, clh);
            break;
        }
    }

    // Appui sur une ligne deplacable : le glisser commence au-dela de quelques pixels.
    if (clicked_row >= 0) {
        const Row *R = &s_rows[clicked_row];
        s_press = 1; s_drag = 0; s_dz = R->zone; s_di = R->idx;
        s_px = (float)g_mouse_x; s_py = (float)g_mouse_y; s_tz = -1;
        g_btn_armed = CME_ARMED;   // la souris reste capturee jusqu'au relachement
        g_click = 0;
    }
    if (s_press) {
        float dx = (float)g_mouse_x - s_px, dy = (float)g_mouse_y - s_py;
        if (!s_drag && dx * dx + dy * dy > 16.0f * ds * ds) s_drag = 1;
        if (s_drag) {
            // Point d'insertion le plus proche, parmi les zones qui acceptent l'element.
            int v = s_work.slot[s_dz][s_di];
            float best = 1e30f, my = (float)g_mouse_y;
            s_tz = -1;
            for (int z = 0; z < CZ_COUNT; z++) {
                if (z == CZ_STRIP && (v == CE_SEP || !ctxl_strip_ok(v))) continue;
                for (int r = 0; r < s_nrows; r++) {
                    const Row *R = &s_rows[r];
                    if (R->zone != z) continue;
                    float iy; int ii;
                    if (R->kind == R_ENTRY || R->kind == R_SEP) { iy = oy + R->y; ii = R->idx; }
                    else if (R->kind == R_EMPTY)               { iy = oy + R->y + R->h * 0.5f; ii = 0; }
                    else continue;
                    float d = fabsf(iy - my);
                    if (d < best) { best = d; s_tz = z; s_ti = ii; s_ty = iy; }
                }
                if (s_work.n[z] > 0) {   // apres la derniere ligne de la zone
                    float iy = oy + s_zone_y1[z] - 4.0f * ds;
                    float d = fabsf(iy - my);
                    if (d < best) { best = d; s_tz = z; s_ti = s_work.n[z]; s_ty = iy; }
                }
            }
            if (s_tz >= 0 && s_ty >= ly - 2.0f && s_ty <= ly + lhh + 2.0f) {
                Color ac = th->accent;
                push_rect(A(), lx + 6.0f * ds, s_ty - 1.0f * ds, rw - 12.0f * ds, 2.0f * ds, COL(ac), 1.0f * ds,
                          lx - 2.0f, ly - 2.0f, rw + 4.0f, lhh + 4.0f);
                push_rect(A(), lx + 3.0f * ds, s_ty - 3.0f * ds, 6.0f * ds, 6.0f * ds, COL(ac), 3.0f * ds,
                          lx - 2.0f, ly - 2.0f, rw + 4.0f, lhh + 4.0f);
            }
            // Fantome sous le curseur.
            const char *gl = (v == CE_SEP) ? tr(STR_CME_SEP) : entry_label(v);
            float gw = font_text_width(f, gl) + 44.0f * ds, gh = 26.0f * ds;
            float gx = (float)g_mouse_x + 12.0f * ds, gy = (float)g_mouse_y - gh * 0.5f;
            push_card(A(), th, &CARD_TIP, gx, gy, gw, gh, th->menu_bg, 0.95f, 0, 0, (float)w, (float)h);
            if (v != CE_SEP)
                font_emit_icon_sized(A(), f, entry_icon(v), gx + 6.0f * ds, gy, 22.0f * ds, gh, 14.0f * ds,
                                     COL(th->text_dim), 0, 0, (float)w, (float)h);
            font_emit_text(A(), f, gl, gx + 32.0f * ds, gy + (gh - lh) * 0.5f, COL(th->text), 0, 0, (float)w, (float)h);
        }
        g_dirty = 1;
        if (g_release) {
            if (s_drag && s_tz >= 0) ctxl_move(&s_work, s_dz, s_di, s_tz, s_ti);
            s_press = s_drag = 0; s_tz = -1;
            if (g_btn_armed == CME_ARMED) g_btn_armed = 0;
        }
    }
    scroll_draw(A(), th, &SCROLL_CARD, &s_sv, 1.0f, px, py, pw, ph, NULL);

    // ---------------- Colonne de droite : l'apercu ----------------
    {
        float rx = lx + left_w + 20.0f * ds, rwid = px + pw - pad - rx;
        int nh = 0;
        for (int e = 0; e < CE_COUNT; e++) nh += ctxl_hidden(&s_work, e);
        nh += s_work.nshell;
        float note_h = 2.0f * (lh + 4.0f * ds) + 8.0f * ds;
        draw_preview(th, rx, body_y, rwid, body_h - note_h);
        float ny = body_y + body_h - note_h + 8.0f * ds;
        char note[200];
        if (nh > 0) snprintf(note, sizeof(note), tr(STR_CME_HIDDEN_NOTE), nh);
        else        note[0] = 0;
        if (note[0]) {
            char el[200];
            text_ellide(f, el, (int)sizeof(el), note, rwid);
            font_emit_text(A(), f, el, rx, ny, COL(th->text_dim), px, py, pw, ph);
        }
        char tip[200];
        text_ellide(f, tip, (int)sizeof(tip), tr(STR_CME_TIP), rwid);
        font_emit_text(A(), f, tip, rx, ny + lh + 4.0f * ds, COL(th->text_faint), px, py, pw, ph);
    }

    // ---------------- Pied : separateur, defaut, annuler, enregistrer ----------------
    {
        float by = py + ph - foot_h + (foot_h - 30.0f * ds) * 0.5f, bh = 30.0f * ds;
        Color sl = th->text_faint; sl.a = 0.18f;
        push_rect(A(), px + 1.0f, py + ph - foot_h, pw - 2.0f, 1.0f, COL(sl), 0, px, py, pw, ph);
        float bx = px + pad;
        char sep_lbl[96];
        snprintf(sep_lbl, sizeof(sep_lbl), "+  %s", tr(STR_CME_SEP));
        float b1 = font_text_width(f, sep_lbl) + 24.0f * ds;
        if (button_text(A(), f, th, &BTN_SECONDARY, bx, by, b1, bh, sep_lbl, 0, 1.0f, px, py, pw, ph, NULL, 0) & BTN_CLICKED) {
            ctxl_insert_sep(&s_work, CZ_MENU, 0);
            s_scroll = 0.0f;
            g_click = 0; g_dirty = 1;
        }
        bx += b1 + 8.0f * ds;
        float b2 = font_text_width(f, tr(STR_CME_RESET)) + 24.0f * ds;
        if (button_text(A(), f, th, &BTN_SECONDARY, bx, by, b2, bh, tr(STR_CME_RESET), 0, 1.0f, px, py, pw, ph, NULL, 0) & BTN_CLICKED) {
            // Les libelles de Windows masques restent : ce n'est pas une disposition.
            CtxLayout d;
            ctxl_default(&d);
            memcpy(d.shell_hidden, s_work.shell_hidden, sizeof(d.shell_hidden));
            d.nshell = s_work.nshell;
            s_work = d;
            g_click = 0; g_dirty = 1;
        }
        float b4 = font_text_width(f, tr(STR_CME_SAVE)) + 32.0f * ds;
        float b3 = font_text_width(f, tr(STR_CME_CANCEL)) + 32.0f * ds;
        float x4 = px + pw - pad - b4, x3 = x4 - 8.0f * ds - b3;
        if (button_text(A(), f, th, &BTN_SECONDARY, x3, by, b3, bh, tr(STR_CME_CANCEL), 0, 1.0f, px, py, pw, ph, NULL, 0) & BTN_CLICKED) {
            g_click = 0; cme_close(); return;
        }
        if (button_text(A(), f, th, &BTN_PRIMARY, x4, by, b4, bh, tr(STR_CME_SAVE), 0, 1.0f, px, py, pw, ph, NULL, 0) & BTN_CLICKED) {
            g_click = 0; cme_save(); return;
        }
    }

    // Un clic restant tombe dans la carte hors de tout element : il s'arrete ici.
    if ((g_click || g_dblclick) && ctxedit_over()) g_click = g_dblclick = 0;
}
