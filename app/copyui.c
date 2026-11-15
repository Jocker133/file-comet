// app/copyui.c -- cartes de conflit et d'echecs des copies et deplacements. Cf. copyui.h.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "copyui.h"
#include "app.h"
#include "ui_state.h"   // etat de frame (souris, clic, arenes, police)
#include "i18n.h"
#include "ui.h"
#include "widgets.h"    // push_card, button_text, push_checkbox, name_ellide, focus_*
#include "zipops.h"     // zipops_progress_top : les echecs se posent au-dessus de l'avancement
#include "foldercmp.h"  // foldercmp_tray_h : l'encart de comparaison occupe deja le bas
#include "copyeng.h"    // CE_ERR_MISMATCH

int g_cq_open;

static const char *leaf_of(const char *p) {
    const char *l = p;
    for (const char *q = p; *q; q++) if ((*q == '\\' || *q == '/') && q[1]) l = q + 1;
    return l;
}

static float card_button(const Theme *th, const ButtonStyle *st, float rx, float y, float bh, const char *txt,
                         int w, int h, int *cnt, FocusId id, int *res) {
    float bw = font_text_width(&g_font, txt) + 28.0f * g_dpi_scale;
    if (bw < 90.0f * g_dpi_scale) bw = 90.0f * g_dpi_scale;
    *res = button_text(&g_frame_arena, &g_font, th, st, rx - bw, y, bw, bh, txt, 0, 1.0f,
                       0, 0, (float)w, (float)h, cnt, id);
    return bw;
}

// ============================== Conflit ==============================

static float    g_cq_x, g_cq_y, g_cq_w, g_cq_h;
static int      g_cq_all;     // "pareil pour les suivants"
static unsigned g_cq_seq;     // la question montree ; une nouvelle repart case decochee

int copyui_conflict_over(void) {
    return g_cq_open && g_mouse_x >= g_cq_x && g_mouse_x < g_cq_x + g_cq_w &&
           g_mouse_y >= g_cq_y && g_mouse_y < g_cq_y + g_cq_h;
}

void copyui_conflict_close(void) { g_dirty = 1; }

static void cq_answer(int act) {
    fileops_copy_answer(act, g_cq_all);
    g_cq_all = 0;
    g_cq_open = 0;
    focus_set(0);
    g_dirty = 1;
}

int copyui_key(unsigned vk) {
    if (!g_cq_open) return 0;
    if (vk == VK_ESCAPE) cq_answer(FOP_ACT_CANCEL);
    else if (vk == VK_TAB) focus_key_tab((GetKeyState(VK_SHIFT) & 0x8000) != 0);
    else if (vk == VK_RETURN || vk == VK_SPACE) focus_key_activate();
    g_dirty = 1;
    return 1;
}

static int cq_draw(const Theme *th, int w, int h) {
    FopCopyQuestion q;
    if (!fileops_copy_question(&q)) {
        if (g_cq_open) { g_cq_open = 0; focus_set(0); }
        return 0;
    }
    if (!g_cq_open || q.seq != g_cq_seq) {
        g_cq_open = 1; g_cq_seq = q.seq; g_cq_all = 0;
        focus_set(0x7C01);   // "Remplacer" : Entree confirme, comme un clic
    }
    int cnt = 0;
    float s = g_dpi_scale, pad = 16.0f * s, bh = 32.0f * s, lh = g_font.line_height;
    int merge = q.src_dir && q.dst_dir;
    float cw = 560.0f * s;
    if (cw > (float)w - 32.0f * s) cw = (float)w - 32.0f * s;
    float chh = pad + lh + 6.0f * s + lh + (q.left > 0 ? 14.0f * s + lh : 0.0f) + 18.0f * s + bh + pad;
    float cx = (float)(int)(((float)w - cw) * 0.5f), cy = (float)(int)(((float)h - chh) * 0.42f);
    g_cq_x = cx; g_cq_y = cy; g_cq_w = cw; g_cq_h = chh;
    cnt += push_card(&g_frame_arena, th, &CARD_POPUP, cx, cy, cw, chh, th->menu_bg, 1.0f, 0, 0, (float)w, (float)h);

    // "X existe deja dans Y" : le dossier d'arrivee est le parent de `dst`.
    char par[1024], nm[300], dn[300], line[800];
    snprintf(par, sizeof(par), "%s", q.dst);
    char *bs = strrchr(par, '\\');
    if (bs) *bs = 0;
    name_ellide(nm, sizeof(nm), leaf_of(q.dst), cw * 0.45f);
    name_ellide(dn, sizeof(dn), leaf_of(par), cw * 0.30f);
    snprintf(line, sizeof(line), tr(merge ? STR_CP_CONFLICT_DIR : STR_CP_CONFLICT), nm, dn);
    float ty = cy + pad;
    cnt += font_emit_text(&g_frame_arena, &g_font, line, cx + pad, ty, COL(th->text), cx, cy, cw - pad, chh);
    ty += lh + 6.0f * s;
    cnt += font_emit_text(&g_frame_arena, &g_font, tr(merge ? STR_CP_MERGE_NOTE : STR_CP_REPLACE_NOTE),
                          cx + pad, ty, COL(th->text_dim), cx, cy, cw - pad, chh);
    ty += lh;
    if (q.left > 0) {
        // "Pareil pour les suivants" : la case ET son libelle se cliquent.
        ty += 14.0f * s;
        float cb = 16.0f * s;
        char lbl[160];
        snprintf(lbl, sizeof(lbl), tr(STR_ZIP_ALL), q.left);
        float rw = cb + 8.0f * s + font_text_width(&g_font, lbl);
        int over = g_mouse_x >= cx + pad && g_mouse_x < cx + pad + rw && g_mouse_y >= ty && g_mouse_y < ty + lh;
        if (over) g_hover_link = 1;
        if (over && g_click) { g_cq_all = !g_cq_all; g_click = 0; g_dirty = 1; }
        cnt += push_checkbox(&g_font, cx + pad, ty + (lh - cb) * 0.5f, cb, g_cq_all, th, cx, cy, cw, chh);
        cnt += font_emit_text(&g_frame_arena, &g_font, lbl, cx + pad + cb + 8.0f * s, ty, COL(th->text), cx, cy, cw, chh);
    }
    float by = cy + chh - pad - bh, bx = cx + cw - pad, gap = 8.0f * s;
    int rr, rk, rs, rc;
    bx -= card_button(th, &BTN_PRIMARY,   bx, by, bh, tr(STR_ZIP_REPLACE),  w, h, &cnt, 0x7C01, &rr) + gap;
    bx -= card_button(th, &BTN_SECONDARY, bx, by, bh, tr(STR_ZIP_KEEPBOTH), w, h, &cnt, 0x7C02, &rk) + gap;
    bx -= card_button(th, &BTN_SECONDARY, bx, by, bh, tr(STR_ZIP_SKIP),     w, h, &cnt, 0x7C03, &rs) + gap;
    float cbw = font_text_width(&g_font, tr(STR_ZIP_CANCEL)) + 28.0f * s;
    if (cbw < 90.0f * s) cbw = 90.0f * s;
    card_button(th, &BTN_SECONDARY, cx + pad + cbw, by, bh, tr(STR_ZIP_CANCEL), w, h, &cnt, 0x7C04, &rc);
    if ((rr | rk | rs | rc) & BTN_HOVERED) g_hover_link = 1;
    if (rr & BTN_CLICKED)      cq_answer(FOP_ACT_REPLACE);
    else if (rk & BTN_CLICKED) cq_answer(FOP_ACT_KEEP);
    else if (rs & BTN_CLICKED) cq_answer(FOP_ACT_SKIP);
    else if (rc & BTN_CLICKED) cq_answer(FOP_ACT_CANCEL);
    // Un clic restant tombe dans la carte hors de tout element : il s'arrete ici.
    if ((g_click || g_dblclick) && g_mouse_x >= cx && g_mouse_x < cx + cw && g_mouse_y >= cy && g_mouse_y < cy + chh)
        g_click = g_dblclick = 0;
    return cnt;
}

// ============================== Echecs ==============================

#define CF_LINES 5   // au-dela : "... et N autres"

static struct FopFail *g_cf;
static int             g_cf_n, g_cf_move, g_cf_vis;
static char            g_cf_why[CF_LINES][240];   // raisons des lignes montrees, calculees une fois
static float           g_cf_x, g_cf_y, g_cf_w, g_cf_h;

static void cf_clear(void) {
    free(g_cf);
    g_cf = NULL; g_cf_n = 0; g_cf_vis = 0;
    g_dirty = 1;
}

void copyui_done(const FopDone *d) {
    if (!(d->kind == 2 || d->kind == 3 || d->kind == 4) || d->fails_n <= 0 || !d->fails) return;
    struct FopFail *c = (struct FopFail *)malloc(sizeof(struct FopFail) * (size_t)d->fails_n);
    if (!c) return;
    memcpy(c, d->fails, sizeof(struct FopFail) * (size_t)d->fails_n);
    free(g_cf);
    g_cf = c; g_cf_n = d->fails_n; g_cf_move = d->kind == 3;
    for (int i = 0; i < CF_LINES && i < g_cf_n; i++) {
        if (g_cf[i].err == CE_ERR_MISMATCH) snprintf(g_cf_why[i], sizeof(g_cf_why[i]), "%s", tr(STR_CP_MISMATCH));
        else fileops_err_text(g_cf[i].err, g_cf_why[i], (int)sizeof(g_cf_why[i]));
    }
    g_dirty = 1;
}

int copyui_fails_over(void) {
    return g_cf_vis && g_mouse_x >= g_cf_x && g_mouse_x < g_cf_x + g_cf_w &&
           g_mouse_y >= g_cf_y && g_mouse_y < g_cf_y + g_cf_h;
}

static int cf_draw(const Theme *th, int w, int h) {
    g_cf_vis = 0;
    if (g_cf_n <= 0) return 0;
    int cnt = 0;
    float s = g_dpi_scale, pad = 14.0f * s, bh = 28.0f * s, lh = g_font.line_height;
    int lines = g_cf_n < CF_LINES ? g_cf_n : CF_LINES, more = g_cf_n - lines;
    float cw = 520.0f * s;
    if (cw > (float)w - 32.0f * s) cw = (float)w - 32.0f * s;
    float chh = pad + bh + 6.0f * s + (float)lines * lh + (more ? lh : 0.0f) + pad;
    float cx = (float)(int)(((float)w - cw) * 0.5f);
    float cy = (float)(int)((float)h - chh - 96.0f * s - foldercmp_tray_h());
    float top = zipops_progress_top();
    if (top >= 0.0f && cy + chh > top - 10.0f * s) cy = (float)(int)(top - 10.0f * s - chh);   // au-dessus de l'avancement
    g_cf_x = cx; g_cf_y = cy; g_cf_w = cw; g_cf_h = chh;
    g_cf_vis = 1;
    cnt += push_card(&g_frame_arena, th, &CARD_POPUP, cx, cy, cw, chh, th->menu_bg, 1.0f, 0, 0, (float)w, (float)h);

    // Titre, Reessayer, Fermer.
    float bx = cx + cw - pad, gap = 8.0f * s;
    int rr, rc;
    bx -= card_button(th, &BTN_SECONDARY, bx, cy + pad, bh, tr(STR_CP_CLOSE), w, h, &cnt, 0, &rc) + gap;
    bx -= card_button(th, &BTN_PRIMARY,   bx, cy + pad, bh, tr(STR_CP_RETRY), w, h, &cnt, 0, &rr);
    char title[200];
    snprintf(title, sizeof(title), tr(g_cf_move ? STR_CP_FAILED_MOVE : STR_CP_FAILED), g_cf_n);
    cnt += font_emit_text(&g_frame_arena, &g_font, title, cx + pad, cy + pad + (bh - lh) * 0.5f, COL(th->text),
                          cx, cy, bx - cx - pad, chh);

    // Une ligne par echec : le nom, puis la raison.
    float ty = cy + pad + bh + 6.0f * s;
    for (int i = 0; i < lines; i++, ty += lh) {
        char nm[300];
        name_ellide(nm, sizeof(nm), leaf_of(g_cf[i].src), cw * 0.38f);
        float nw = font_text_width(&g_font, nm);
        cnt += font_emit_text(&g_frame_arena, &g_font, nm, cx + pad, ty, COL(th->text), cx, cy, cw, chh);
        // La raison de Windows est souvent longue : elle finit par "..." plutot que coupee net.
        char why[300];
        name_ellide(why, sizeof(why), g_cf_why[i], cw - 2.0f * pad - nw - 12.0f * s);
        cnt += font_emit_text(&g_frame_arena, &g_font, why, cx + pad + nw + 12.0f * s, ty,
                              COL(th->text_dim), cx, cy, cw - pad, chh);
    }
    if (more) {
        char m[120];
        snprintf(m, sizeof(m), tr(STR_CP_MORE), more);
        cnt += font_emit_text(&g_frame_arena, &g_font, m, cx + pad, ty, COL(th->text_faint), cx, cy, cw, chh);
    }

    if ((rr | rc) & BTN_HOVERED) g_hover_link = 1;
    if (rr & BTN_CLICKED) {
        FopCtx c;
        memset(&c, 0, sizeof(c));
        c.pane = -1;   // les dossiers d'arrivee se rafraichissent par leur veilleur
        snprintf(c.dir, sizeof(c.dir), "%s", g_cf[0].dst);
        char *bs = strrchr(c.dir, '\\');
        if (bs) *bs = 0;
        fileops_copy_retry(g_cf, g_cf_n, g_cf_move, g_hwnd, &c);
        cf_clear();
    } else if (rc & BTN_CLICKED) cf_clear();
    if ((g_click || g_dblclick) && g_mouse_x >= cx && g_mouse_x < cx + cw && g_mouse_y >= cy && g_mouse_y < cy + chh)
        g_click = g_dblclick = 0;
    return cnt;
}

int copyui_draw(const Theme *th, int w, int h) {
    int cnt = cf_draw(th, w, h);
    cnt += cq_draw(th, w, h);   // la question passe devant
    return cnt;
}
