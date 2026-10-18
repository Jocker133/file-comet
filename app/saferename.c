// app/saferename.c -- renommage multiple securise (voir saferename.h).

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "saferename.h"
#include "renamebatch.h"   // RbLine, rb_lines_*, rb_lines_check
#include "fileactions.h"   // rename_lines_commit, rb_why_str
#include "fileops.h"       // presse-papiers
#include "app.h"           // app_toast
#include "i18n.h"
#include "ui.h"            // push_rect
#include "ui_frame.h"      // g_frame_arena, g_font, souris, g_dirty (tout dans la passe de la carte)
#include "widgets.h"       // push_card, button_text, button_icon, text_ellide
#include "field.h"         // field_text, field_frame
#include "editfield.h"     // ef_click, ef_click_word
#include "scroll.h"
#include "metrics.h"
#include "glyphs.h"        // ICON_WIN_CLOSE

typedef struct {
    char  path[1024];
    char  dir[1024];
    char  orig[RB_EDIT_CAP];
    float scroll;                 // decalage horizontal du champ quand la ligne est courante
} SrItem;

int g_sr_open = 0;

static RbLine        *g_ln = NULL;
static SrItem        *g_it = NULL;
static unsigned char *g_bad = NULL;
static const char   **g_origp = NULL, **g_dirp = NULL, **g_pathp = NULL;
static int   g_n = 0, g_cur = 0, g_recap = 0, g_nchanged = 0, g_nbad = 0, g_reveal = 0;
static float g_scroll = 0.0f, g_rscroll = 0.0f;
static ScrollView g_sv, g_rsv;
static float g_cx, g_cy, g_cw, g_chh;      // carte de la derniere frame (souris)

static void sr_free(void) {
    free(g_ln); free(g_it); free(g_bad);
    free((void *)g_origp); free((void *)g_dirp); free((void *)g_pathp);
    g_ln = NULL; g_it = NULL; g_bad = NULL; g_origp = g_dirp = g_pathp = NULL;
    g_n = g_cur = g_recap = g_nchanged = g_nbad = 0;
}

static void sr_close(void) { sr_free(); g_sr_open = 0; g_dirty = 1; }

void saferename_close_request(void) { if (g_nchanged == 0) sr_close(); }

static void sr_after(void) {
    g_nbad = rb_lines_check(g_ln, g_origp, g_dirp, g_n, g_bad);
    g_nchanged = 0;
    for (int i = 0; i < g_n; i++) if (strcmp(g_ln[i].name, g_it[i].orig) != 0) g_nchanged++;
    g_dirty = 1;
}

void saferename_open(const char *const *paths, const int *is_dir, int n) {
    sr_free();
    if (n <= 0) return;
    g_ln    = (RbLine *)calloc((size_t)n, sizeof(RbLine));
    g_it    = (SrItem *)calloc((size_t)n, sizeof(SrItem));
    g_bad   = (unsigned char *)calloc((size_t)n, 1);
    g_origp = (const char **)calloc((size_t)n, sizeof(char *));
    g_dirp  = (const char **)calloc((size_t)n, sizeof(char *));
    g_pathp = (const char **)calloc((size_t)n, sizeof(char *));
    if (!g_ln || !g_it || !g_bad || !g_origp || !g_dirp || !g_pathp) { sr_free(); return; }
    for (int i = 0; i < n; i++) {
        SrItem *it = &g_it[i];
        snprintf(it->path, sizeof(it->path), "%s", paths[i]);
        snprintf(it->dir, sizeof(it->dir), "%s", paths[i]);
        char *bs = strrchr(it->dir, '\\');
        const char *leaf = bs ? paths[i] + (bs - it->dir) + 1 : paths[i];
        if (bs) { if (bs - it->dir == 2) bs[1] = 0; else *bs = 0; }   // "C:\x" -> "C:\"
        snprintf(it->orig, sizeof(it->orig), "%s", leaf);
        snprintf(g_ln[i].name, sizeof(g_ln[i].name), "%s", leaf);
        g_ln[i].is_dir = is_dir ? is_dir[i] : 0;
        g_origp[i] = it->orig; g_dirp[i] = it->dir; g_pathp[i] = it->path;
    }
    g_n = n;
    rb_lines_open(g_ln, g_n);           // curseur en fin de radical, comme F2
    g_cur = 0; g_recap = 0; g_scroll = g_rscroll = 0.0f; g_reveal = 1;
    g_sr_open = 1;
    sr_after();
}

// --- Geometrie -------------------------------------------------------------------------------
static float sr_row_h(void) {
    float a = 26.0f * g_dpi_scale, b = g_font.line_height + 8.0f * g_dpi_scale;
    return a > b ? a : b;
}

typedef struct { float x, y, w, h, pad, head, foot, rh, lx, ly, lw, lh, bh; } SrGeom;

static SrGeom sr_geom(int w, int h) {
    SrGeom g;
    float s = g_dpi_scale, m = 24.0f * s;
    g.pad  = 14.0f * s;
    g.rh   = sr_row_h();
    g.bh   = 30.0f * s;
    g.head = g.pad + g_font.line_height + 12.0f * s + g_font.line_height + 6.0f * s;
    g.foot = g.pad + g.bh + g.pad;
    g.w = (float)w - 2.0f * m; if (g.w > 880.0f * s) g.w = 880.0f * s;
    int rows = g_recap ? g_nchanged : g_n;
    float body = (float)rows * g.rh, maxb = (float)h - 2.0f * m - g.head - g.foot;
    if (body > maxb) body = maxb;
    if (body < 3.0f * g.rh) body = 3.0f * g.rh;
    g.h = g.head + body + g.foot;
    g.x = (float)(int)(((float)w - g.w) * 0.5f);
    g.y = (float)(int)(((float)h - g.h) * 0.5f);
    g.lx = g.x + g.pad; g.ly = g.y + g.head; g.lw = g.w - 2.0f * g.pad; g.lh = body;
    return g;
}

int saferename_over(void) {
    return g_sr_open && g_mouse_x >= g_cx && g_mouse_x < g_cx + g_cw &&
           g_mouse_y >= g_cy && g_mouse_y < g_cy + g_chh;
}

// --- Actions ---------------------------------------------------------------------------------
static void sr_goto_line(int to) {
    if (g_n <= 0) return;
    if (to < 0) to = 0;
    if (to >= g_n) to = g_n - 1;
    // Meme COLONNE (en caracteres) d'une ligne a l'autre, bornee au nom.
    int col = rb_char_delta(g_ln[g_cur].name, 0, g_ln[g_cur].caret);
    g_cur = to;
    RbLine *l = &g_ln[g_cur];
    l->caret = l->sel = 0;
    for (int k = 0; k < col; k++) rb_lines_move(l, 1, RB_RIGHT, 0, 0);
    g_reveal = 1;
}

static void sr_review(void) {
    for (int i = 0; i < g_n; i++)
        if (g_bad[i]) {
            app_toast("%s \xC2\xAB\xC2\xA0%s\xC2\xA0\xC2\xBB : %s", tr(STR_RENAME_FAIL), g_ln[i].name,
                      rb_why_str(g_bad[i]));
            g_cur = i; g_reveal = 1;
            return;
        }
    if (g_nchanged == 0) { app_toast("%s", tr(STR_SR_NOCHANGE)); return; }
    g_recap = 1; g_rscroll = 0.0f;
}

static void sr_commit(void) {
    int bad = -1;
    if (rename_lines_commit(g_ln, g_pathp, g_dirp, g_origp, g_n, &bad)) { sr_close(); return; }
    g_recap = 0;                                  // refuse : retour a l'edition, sur la ligne fautive
    if (bad >= 0) { g_cur = bad; g_reveal = 1; }
}

// Coller : une ligne s'insere au curseur ; PLUSIEURS lignes remplacent les noms a partir de la
// ligne courante, une par une -- coller une colonne de noms tiree d'un tableur.
static void sr_paste(void) {
    static char clip[65536];
    if (!fileops_paste_text(clip, (int)sizeof(clip))) return;
    int lines = 0;
    for (const char *p = clip; *p; p++) if (*p == '\n' && p[1]) lines++;
    if (lines == 0) {
        char cl[RB_EDIT_CAP];
        rb_clean_text(clip, cl, (int)sizeof(cl));
        rb_lines_insert(&g_ln[g_cur], 1, cl);
        return;
    }
    int i = g_cur;
    for (const char *p = clip; *p && i < g_n; ) {
        const char *e = p; while (*e && *e != '\n') e++;
        char one[RB_EDIT_CAP];
        int len = (int)(e - p); if (len >= (int)sizeof(one)) len = (int)sizeof(one) - 1;
        memcpy(one, p, (size_t)len); one[len] = 0;
        rb_clean_text(one, g_ln[i].name, (int)sizeof(g_ln[i].name));
        g_ln[i].caret = g_ln[i].sel = (int)strlen(g_ln[i].name);
        i++;
        p = *e ? e + 1 : e;
        if (!*p) break;
    }
    g_cur = i - 1; g_reveal = 1;
}

int saferename_key(unsigned vk, int ctrl, int shift, HWND hwnd) {
    if (!g_sr_open) return 0;
    if (g_recap) {
        switch (vk) {
            case VK_ESCAPE: g_recap = 0; break;
            case VK_RETURN: sr_commit(); break;
            case VK_UP:     g_rscroll -= sr_row_h(); break;
            case VK_DOWN:   g_rscroll += sr_row_h(); break;
            case VK_PRIOR:  g_rscroll -= g_rsv.h; break;
            case VK_NEXT:   g_rscroll += g_rsv.h; break;
            default: break;
        }
        g_dirty = 1;
        return 1;
    }
    RbLine *l = &g_ln[g_cur];
    int page = (g_sv.h > 0.0f) ? (int)(g_sv.h / sr_row_h()) : 10;
    switch (vk) {
        case VK_ESCAPE: sr_close(); return 1;
        case VK_RETURN: if (ctrl) sr_review(); else sr_goto_line(g_cur + 1); break;
        case VK_UP:     sr_goto_line(g_cur - 1); break;
        case VK_DOWN:   sr_goto_line(g_cur + 1); break;
        case VK_PRIOR:  sr_goto_line(g_cur - page); break;
        case VK_NEXT:   sr_goto_line(g_cur + page); break;
        case VK_HOME:   if (ctrl) sr_goto_line(0);       else rb_lines_move(l, 1, RB_HOME, 0, shift); break;
        case VK_END:    if (ctrl) sr_goto_line(g_n - 1); else rb_lines_move(l, 1, RB_END,  0, shift); break;
        case VK_LEFT:   rb_lines_move(l, 1, RB_LEFT,  ctrl, shift); break;
        case VK_RIGHT:  rb_lines_move(l, 1, RB_RIGHT, ctrl, shift); break;
        case VK_DELETE: rb_lines_delete(l, 1); break;
        case 'A': if (ctrl) rb_lines_select_all(l, 1); break;
        case 'C': case 'X':
            if (ctrl) {
                int lo = l->sel < l->caret ? l->sel : l->caret, hi = l->sel < l->caret ? l->caret : l->sel;
                if (hi > lo) {
                    char part[RB_EDIT_CAP];
                    memcpy(part, l->name + lo, (size_t)(hi - lo)); part[hi - lo] = 0;
                    fileops_copy_text(part, hwnd);
                    if (vk == 'X') rb_lines_backspace(l, 1);
                }
            }
            break;
        case 'V': if (ctrl) sr_paste(); break;
        default: break;
    }
    sr_after();
    return 1;
}

int saferename_char(unsigned c) {
    if (!g_sr_open) return 0;
    if (g_recap) return 1;
    if (c == '\b') rb_lines_backspace(&g_ln[g_cur], 1);
    else if (c >= 32 && c != 127 && (c < 0xD800 || c > 0xDFFF)) {
        char u[8] = { 0 };
        int k = 0;                                   // code point -> UTF-8
        if (c < 0x80)         { u[k++] = (char)c; }
        else if (c < 0x800)   { u[k++] = (char)(0xC0 | (c >> 6));  u[k++] = (char)(0x80 | (c & 0x3F)); }
        else if (c < 0x10000) { u[k++] = (char)(0xE0 | (c >> 12)); u[k++] = (char)(0x80 | ((c >> 6) & 0x3F));
                                u[k++] = (char)(0x80 | (c & 0x3F)); }
        else                  { u[k++] = (char)(0xF0 | (c >> 18)); u[k++] = (char)(0x80 | ((c >> 12) & 0x3F));
                                u[k++] = (char)(0x80 | ((c >> 6) & 0x3F)); u[k++] = (char)(0x80 | (c & 0x3F)); }
        rb_lines_insert(&g_ln[g_cur], 1, u);
    }
    sr_after();
    return 1;
}

void saferename_wheel(int delta) {
    if (!g_sr_open) return;
    scroll_wheel(g_recap ? &g_rsv : &g_sv, delta, sr_row_h() * 2.0f);
    g_dirty = 1;
}

// --- Dessin ----------------------------------------------------------------------------------
static const Color SR_RED = { 0.85f, 0.30f, 0.25f, 1.0f };

static int sr_button(const Theme *th, const ButtonStyle *st, float rx, float y, float bh,
                     const char *txt, float clw, float clh, int *cnt, float *out_w) {
    float bw = font_text_width(&g_font, txt) + 28.0f * g_dpi_scale;
    if (bw < 96.0f * g_dpi_scale) bw = 96.0f * g_dpi_scale;
    *out_w = bw;
    return button_text(&g_frame_arena, &g_font, th, st, rx - bw, y, bw, bh, txt, 0, 1.0f,
                       0, 0, clw, clh, cnt, 0);
}

static void sr_draw_edit(const Theme *th, const SrGeom *G, int w, int h, int *cnt) {
    float s = g_dpi_scale;
    float rh = G->rh, lh = g_font.line_height;
    scroll_layout(&g_sv, &SCROLL_CARD, &g_scroll, G->lx, G->ly, G->lw, G->lh, (float)g_n * rh);
    if (g_reveal) {
        g_scroll = scroll_reveal(g_scroll, G->lh, (float)g_cur * rh, rh);
        scroll_layout(&g_sv, &SCROLL_CARD, &g_scroll, G->lx, G->ly, G->lw, G->lh, (float)g_n * rh);
        g_reveal = 0;
    }
    scroll_input(&g_sv, &SCROLL_CARD);
    float uw  = G->lw - (g_sv.has_bar ? scroll_gutter(&SCROLL_CARD) : 0.0f);
    float lcw = (float)(int)(uw * 0.42f);
    float rx  = G->lx + lcw + 10.0f * s, rw = G->lx + uw - rx;
    float tpad = UI_FIELD_PAD_X * s;

    // Intitules des colonnes.
    float hy = G->ly - g_font.line_height - 6.0f * s;
    *cnt += font_emit_text(&g_frame_arena, &g_font, tr(STR_SR_COL_OLD), G->lx + 6.0f * s, hy,
                           COL(th->text_faint), G->x, G->y, G->w, G->h);
    *cnt += font_emit_text(&g_frame_arena, &g_font, tr(STR_SR_COL_NEW), rx + tpad, hy,
                           COL(th->text_faint), G->x, G->y, G->w, G->h);
    ui_modal_field(rx, G->ly, rw, G->lh);    // I-beam sur la colonne editable

    int first = (int)(g_scroll / rh); if (first < 0) first = 0;
    int last  = (int)((g_scroll + G->lh) / rh) + 1; if (last > g_n) last = g_n;
    int in_list = g_mouse_x >= G->lx && g_mouse_x < G->lx + uw && g_mouse_y >= G->ly && g_mouse_y < G->ly + G->lh;
    for (int i = first; i < last; i++) {
        float ry = G->ly + (float)i * rh - g_scroll;
        float ty = ry + (rh - lh) * 0.5f;
        int changed = strcmp(g_ln[i].name, g_it[i].orig) != 0;
        if (changed) {     // ce qui va changer se voit d'un coup d'oeil
            Color tint = th->accent; tint.a = 0.14f;
            *cnt += push_rect(&g_frame_arena, G->lx, ry + 1.0f, uw, rh - 2.0f, COL(tint), 4.0f * s,
                              G->lx, G->ly, uw, G->lh);
        }
        if (g_bad[i])      // ...et ce que le disque refuserait, avant qu'on le lui demande
            *cnt += push_rect(&g_frame_arena, G->lx, ry + 3.0f * s, 3.0f * s, rh - 6.0f * s, COL(SR_RED),
                              1.5f * s, G->lx, G->ly, uw, G->lh);
        char buf[RB_EDIT_CAP];
        text_ellide(&g_font, buf, (int)sizeof(buf), g_it[i].orig, lcw - 12.0f * s);
        *cnt += font_emit_text(&g_frame_arena, &g_font, buf, G->lx + 8.0f * s, ty, COL(th->text_dim),
                               G->lx, G->ly, lcw, G->lh);
        if (i == g_cur) {
            field_frame(&g_frame_arena, th, rx, ry + 1.0f, rw, rh - 2.0f, 1, 1.0f, G->lx, G->ly, uw, G->lh, cnt);
            EditField ef;
            memset(&ef, 0, sizeof(ef));
            ef.caret = g_ln[i].caret; ef.sel = g_ln[i].sel; ef.scroll_x = g_it[i].scroll;
            field_text(&g_frame_arena, &g_font, th, &ef, g_ln[i].name, NULL, rx + tpad, ry,
                       rw - 2.0f * tpad, rh, FIELD_FOCUS, 1.0f, G->lx, G->ly, uw, G->lh, cnt);
            g_it[i].scroll = ef.scroll_x;
        } else {
            Color c = g_bad[i] ? SR_RED : (changed ? th->text : th->text_dim);
            text_ellide(&g_font, buf, (int)sizeof(buf), g_ln[i].name, rw - 2.0f * tpad);
            *cnt += font_emit_text(&g_frame_arena, &g_font, buf, rx + tpad, ty, COL(c),
                                   rx, G->ly, rw, G->lh);
        }
        // Clic : la ligne devient courante ; dans la colonne de droite, le curseur s'y pose.
        if ((g_click || g_dblclick) && in_list && g_mouse_y >= ry && g_mouse_y < ry + rh) {
            g_cur = i;
            if (g_mouse_x >= rx) {
                EditField ef;
                memset(&ef, 0, sizeof(ef));
                ef.caret = g_ln[i].caret; ef.sel = g_ln[i].sel; ef.scroll_x = g_it[i].scroll;
                float relx = (float)g_mouse_x - (rx + tpad);
                if (g_dblclick) ef_click_word(&ef, &g_font, g_ln[i].name, relx);
                else            ef_click     (&ef, &g_font, g_ln[i].name, relx);
                g_ln[i].caret = ef.caret; g_ln[i].sel = ef.sel;
            }
            g_click = g_dblclick = 0;
            g_dirty = 1;
        }
    }
    scroll_draw(&g_frame_arena, th, &SCROLL_CARD, &g_sv, 1.0f, G->x, G->y, G->w, G->h, cnt);

    // Pied : etat a gauche, actions a droite.
    float fy = G->y + G->h - G->pad - G->bh;
    float sy = fy + (G->bh - g_font.line_height) * 0.5f;
    char st[96];
    snprintf(st, sizeof(st), tr(STR_SR_CHANGED), g_nchanged);
    float sx = G->x + G->pad;
    *cnt += font_emit_text(&g_frame_arena, &g_font, st, sx, sy, COL(th->text_dim), G->x, G->y, G->w, G->h);
    sx += font_text_width(&g_font, st) + 16.0f * s;
    if (g_nbad > 0) {
        snprintf(st, sizeof(st), tr(STR_SR_PROBLEMS), g_nbad);
        *cnt += font_emit_text(&g_frame_arena, &g_font, st, sx, sy, COL(SR_RED), G->x, G->y, G->w, G->h);
        sx += font_text_width(&g_font, st) + 16.0f * s;
    }
    float bx = G->x + G->w - G->pad, bw;
    char lbl[64];
    snprintf(lbl, sizeof(lbl), "%s", tr(STR_SR_REVIEW));
    int r1 = sr_button(th, &BTN_PRIMARY, bx, fy, G->bh, lbl, (float)w, (float)h, cnt, &bw);
    bx -= bw + 8.0f * s;
    int r2 = sr_button(th, &BTN_SECONDARY, bx, fy, G->bh, tr(STR_BM_CANCEL), (float)w, (float)h, cnt, &bw);
    bx -= bw + 16.0f * s;
    if (bx - sx > font_text_width(&g_font, tr(STR_SR_HINT)))   // l'aide, s'il reste la place
        *cnt += font_emit_text(&g_frame_arena, &g_font, tr(STR_SR_HINT),
                               bx - font_text_width(&g_font, tr(STR_SR_HINT)), sy,
                               COL(th->text_faint), G->x, G->y, G->w, G->h);
    if (r1 & BTN_CLICKED) sr_review();
    if (r2 & BTN_CLICKED) sr_close();
}

static void sr_draw_recap(const Theme *th, const SrGeom *G, int w, int h, int *cnt) {
    float s = g_dpi_scale;
    float rh = G->rh, lh = g_font.line_height;
    scroll_layout(&g_rsv, &SCROLL_CARD, &g_rscroll, G->lx, G->ly, G->lw, G->lh, (float)g_nchanged * rh);
    scroll_input(&g_rsv, &SCROLL_CARD);
    float uw  = G->lw - (g_rsv.has_bar ? scroll_gutter(&SCROLL_CARD) : 0.0f);
    float aw  = font_text_width(&g_font, "\xE2\x86\x92");
    float lcw = (float)(int)((uw - aw - 24.0f * s) * 0.5f);
    float ax  = G->lx + lcw + 12.0f * s, nx = ax + aw + 12.0f * s;
    int k = 0;
    for (int i = 0; i < g_n; i++) {
        if (strcmp(g_ln[i].name, g_it[i].orig) == 0) continue;
        float ry = G->ly + (float)k * rh - g_rscroll;
        k++;
        if (ry + rh < G->ly || ry > G->ly + G->lh) continue;
        float ty = ry + (rh - lh) * 0.5f;
        char buf[RB_EDIT_CAP];
        text_ellide(&g_font, buf, (int)sizeof(buf), g_it[i].orig, lcw - 8.0f * s);
        *cnt += font_emit_text(&g_frame_arena, &g_font, buf, G->lx + 8.0f * s, ty, COL(th->text_dim),
                               G->lx, G->ly, lcw, G->lh);
        *cnt += font_emit_text(&g_frame_arena, &g_font, "\xE2\x86\x92", ax, ty, COL(th->text_faint),
                               G->lx, G->ly, uw, G->lh);
        text_ellide(&g_font, buf, (int)sizeof(buf), g_ln[i].name, G->lx + uw - nx - 8.0f * s);
        *cnt += font_emit_text(&g_frame_arena, &g_font, buf, nx, ty, COL(th->text),
                               nx, G->ly, G->lx + uw - nx, G->lh);
    }
    scroll_draw(&g_frame_arena, th, &SCROLL_CARD, &g_rsv, 1.0f, G->x, G->y, G->w, G->h, cnt);

    float fy = G->y + G->h - G->pad - G->bh;
    float bx = G->x + G->w - G->pad, bw;
    char lbl[64];
    snprintf(lbl, sizeof(lbl), tr(STR_SR_DO), g_nchanged);
    int r1 = sr_button(th, &BTN_PRIMARY, bx, fy, G->bh, lbl, (float)w, (float)h, cnt, &bw);
    bx -= bw + 8.0f * s;
    int r2 = sr_button(th, &BTN_SECONDARY, bx, fy, G->bh, tr(STR_SR_BACK), (float)w, (float)h, cnt, &bw);
    if (r1 & BTN_CLICKED) sr_commit();
    else if (r2 & BTN_CLICKED) g_recap = 0;
}

int saferename_draw(const Theme *th, int w, int h) {
    if (!g_sr_open || g_n <= 0) return 0;
    if (g_cur >= g_n) g_cur = g_n - 1;
    int cnt = 0;
    float s = g_dpi_scale;
    SrGeom G = sr_geom(w, h);
    g_cx = G.x; g_cy = G.y; g_cw = G.w; g_chh = G.h;
    cnt += push_card(&g_frame_arena, th, &CARD_DIALOG, G.x, G.y, G.w, G.h, th->menu_bg, 1.0f,
                     0, 0, (float)w, (float)h);

    // En-tete : titre, nombre d'elements, fermer.
    char title[160];
    if (g_recap) snprintf(title, sizeof(title), tr(STR_SR_RECAP), g_nchanged);
    else         snprintf(title, sizeof(title), "%s", tr(STR_SR_TITLE));
    cnt += font_emit_text(&g_frame_arena, &g_font, title, G.x + G.pad, G.y + G.pad, COL(th->text),
                          G.x, G.y, G.w, G.h);
    float cb = 28.0f * s;
    if (button_icon(&g_frame_arena, &g_font, th, &BTN_CARD_CLOSE, G.x + G.w - G.pad + 4.0f * s - cb,
                    G.y + G.pad - 6.0f * s, cb, cb, ICON_WIN_CLOSE, 13.0f * s, 0, 1.0f,
                    G.x, G.y, G.w, G.h, &cnt, 0) & BTN_CLICKED) { sr_close(); return cnt; }
    if (!g_recap) {
        char nb[48];
        snprintf(nb, sizeof(nb), tr(STR_SR_ITEMS), g_n);
        float nw = font_text_width(&g_font, nb);
        cnt += font_emit_text(&g_frame_arena, &g_font, nb, G.x + G.w - G.pad - cb - 8.0f * s - nw,
                              G.y + G.pad + (g_font.line_height - g_font.line_height) * 0.5f,
                              COL(th->text_faint), G.x, G.y, G.w, G.h);
    }

    if (g_recap) sr_draw_recap(th, &G, w, h, &cnt);
    else         sr_draw_edit(th, &G, w, h, &cnt);
    if (!g_sr_open) return cnt;                     // ferme par un bouton pendant le dessin

    // Un clic restant tombe dans la carte hors de tout element : il s'arrete ici.
    if ((g_click || g_dblclick) && saferename_over()) g_click = g_dblclick = 0;
    return cnt;
}
