// app/foldercmp.c -- comparaison de deux dossiers : choix des dossiers, popup de resultat.
// Cf. foldercmp.h (et fs/dircmp.h pour le moteur).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>      // ShellExecuteW : ouvrir un fichier d'un cote
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "foldercmp.h"
#include "dircmp.h"
#include "app.h"           // g_hwnd, app_toast
#include "fileops.h"       // fileops_copy_move
#include "files.h"         // files_long_wpath, files_path_up, files_format_*
#include "zipfmt.h"        // zip_split_path : on ne compare pas l'interieur d'une archive
#include "i18n.h"
#include "ui.h"            // push_rect
#include "ui_frame.h"      // g_frame_arena, g_font, souris, g_dirty
#include "ui_state.h"      // g_nav_path, g_hover_link
#include "widgets.h"       // push_card, button_text, button_icon, push_checkbox, text_ellide, menu_row
#include "scroll.h"
#include "metrics.h"
#include "glyphs.h"

// ============================== Anciennes adresses ==============================
// La comparaison a d'abord vecu dans un onglet, a l'adresse "::cmp:<options>|gauche|droite".

int foldercmp_is(const char *dir) { return dir && strncmp(dir, CMP_PATH_PREFIX, sizeof(CMP_PATH_PREFIX) - 1) == 0; }

int foldercmp_left_of(const char *dir, char *out, int cap) {
    if (!foldercmp_is(dir)) return 0;
    const char *p = dir + sizeof(CMP_PATH_PREFIX) - 1;
    if (strlen(p) < 3 || p[2] != '|') return 0;
    const char *a = p + 3, *bar = strchr(a, '|');
    if (!bar || bar == a || (int)(bar - a) >= cap) return 0;
    memcpy(out, a, (size_t)(bar - a)); out[bar - a] = 0;
    return 1;
}

static const char *fc_leaf(const char *p) {
    const char *l = p;
    for (const char *q = p; *q; q++) if ((*q == '\\' || *q == '/') && q[1]) l = q + 1;
    return l;
}

// Le nom a montrer d'un dossier ("C:\" reste "C:\", "D:\projet\" -> "projet").
static void fc_side_name(const char *p, char *out, int cap) {
    snprintf(out, (size_t)cap, "%s", fc_leaf(p));
    size_t l = strlen(out);
    if (l > 1 && out[l - 1] == '\\' && !(l == 3 && out[1] == ':')) out[l - 1] = 0;
}

// Un vrai dossier du disque (ni vue, ni interieur d'archive).
static int fc_real(const char *d) {
    char zp[1024], zi[1024];
    return d && d[0] && !(d[0] == ':' && d[1] == ':') && !zip_split_path(d, zp, sizeof(zp), zi, sizeof(zi));
}

// ============================== Popup : etat et calcul ==============================

int g_fcp_open = 0;
static char      g_l[1024], g_r[1024];   // les deux dossiers compares
static int       g_same, g_content;      // identiques montres ; contenu relu
static DcResult  g_res;                  // dernier resultat adopte
static int       g_have, g_failed;
static int      *g_vis;                  // indices des lignes montrees
static int       g_nvis;
static float     g_scroll;
static ScrollView g_sv;
static float     g_cx, g_cy, g_cw, g_chh;
static int       g_menu_row = -1;        // menu du clic droit : ligne visee (-1 = ferme)
static float     g_mx, g_my, g_mw, g_mh;

// Le calcul tourne sur un fil a lui : la popup reste vivante (rouet, fermeture) pendant qu'il lit
// le disque. Une relance ou une fermeture ABANDONNE le travail en cours : le fil, quand il finit,
// voit qu'on ne l'attend plus et libere tout lui-meme.
enum { JOB_RUN = 0, JOB_DONE, JOB_DROPPED };
typedef struct {
    char          l[1024], r[1024];
    int           content, ok;
    volatile long stop;
    volatile LONG state;
    volatile LONG64 seen;
    DcResult      res;
} FcJob;
static FcJob *g_job;

static void fc_job_tick(void *ctx, unsigned long long files, unsigned long long bytes) {
    (void)bytes;
    FcJob *j = (FcJob *)ctx;
    InterlockedExchange64(&j->seen, (LONG64)files);
    g_dirty = 1;
}

static DWORD WINAPI fc_job_thread(void *p) {
    FcJob *j = (FcJob *)p;
    DcOptions o;
    memset(&o, 0, sizeof(o));
    o.content = j->content; o.cancel = &j->stop; o.tick = fc_job_tick; o.tick_ctx = j;
    j->ok = dircmp_run(j->l, j->r, &o, &j->res);
    if (InterlockedCompareExchange(&j->state, JOB_DONE, JOB_RUN) == JOB_DROPPED) {
        dircmp_free(&j->res);
        free(j);
        return 0;
    }
    PostMessageW(g_hwnd, WM_APP, 0, 0);   // reveiller l'interface : le resultat attend
    return 0;
}

static void fc_job_drop(void) {
    if (!g_job) return;
    g_job->stop = 1;
    if (InterlockedCompareExchange(&g_job->state, JOB_DROPPED, JOB_RUN) == JOB_DONE) {   // deja fini
        dircmp_free(&g_job->res);
        free(g_job);
    }
    g_job = NULL;
}

// Les lignes montrees. Par defaut, ce qui differe : un dossier present des deux cotes qui differe
// a l'interieur n'apporte rien de plus que les lignes de son contenu, qui le disent.
static int fc_keep(const DcRow *w) {
    if (g_same) return 1;
    if (w->state == DC_SAME) return 0;
    if (w->state == DC_DIFF && w->ldir && w->rdir) return 0;
    return 1;
}

static void fc_rebuild(void) {
    free(g_vis); g_vis = NULL; g_nvis = 0;
    if (!g_have || !g_res.n) return;
    g_vis = (int *)malloc(sizeof(int) * (size_t)g_res.n);
    for (int i = 0; g_vis && i < g_res.n; i++) if (fc_keep(&g_res.rows[i])) g_vis[g_nvis++] = i;
}

// (Re)lance le calcul. `keep` : garder la position de lecture (relance apres une recopie).
static void fc_run(int keep) {
    fc_job_drop();
    FcJob *j = (FcJob *)calloc(1, sizeof(FcJob));
    if (!j) return;
    snprintf(j->l, sizeof(j->l), "%s", g_l);
    snprintf(j->r, sizeof(j->r), "%s", g_r);
    j->content = g_content;
    HANDLE t = CreateThread(NULL, 0, fc_job_thread, j, 0, NULL);
    if (!t) { free(j); return; }
    CloseHandle(t);
    g_job = j;
    if (!keep) g_scroll = 0.0f;
    g_menu_row = -1;
    g_dirty = 1;
}

// Le resultat du fil, adopte par l'interface.
static void fc_adopt(void) {
    if (!g_job || g_job->state != JOB_DONE) return;
    dircmp_free(&g_res);
    g_res = g_job->res;
    g_have = g_job->ok;
    g_failed = !g_job->ok;
    free(g_job);
    g_job = NULL;
    fc_rebuild();
}

void foldercmp_show(const char *left, const char *right) {
    snprintf(g_l, sizeof(g_l), "%s", left);
    snprintf(g_r, sizeof(g_r), "%s", right);
    g_failed = 0;
    g_have = 0;
    dircmp_free(&g_res);
    fc_rebuild();
    g_fcp_open = 1;
    fc_run(0);
}

void foldercmp_close(void) {
    fc_job_drop();
    g_fcp_open = 0;
    g_menu_row = -1;
    g_dirty = 1;
}

// Un clic droit DANS une popup modale est absorbe a l'appui (main.c) : g_rclick n'arrive jamais.
// La popup recoit le sien a part ; le panneau dessous ne le voit pas.
static int g_rpend;
void foldercmp_rclick(void) { g_rpend = 1; g_dirty = 1; }
void foldercmp_click_outside(void) { g_menu_row = -1; }   // seules la croix et Echap la ferment

int foldercmp_over(void) {
    return g_fcp_open && g_mouse_x >= g_cx && g_mouse_x < g_cx + g_cw && g_mouse_y >= g_cy && g_mouse_y < g_cy + g_chh;
}

void foldercmp_after_op(const char *dir) {
    if (!g_fcp_open || !dir || !dir[0]) return;
    if (files_path_within(dir, g_l) || files_path_within(dir, g_r)) fc_run(1);
}

void foldercmp_shutdown(void) { fc_job_drop(); dircmp_free(&g_res); free(g_vis); g_vis = NULL; }

// ============================== Popup : actions sur une ligne ==============================

static float fc_row_h(void) { return 26.0f * g_dpi_scale; }

static void fc_path(char *out, size_t cap, int left, int i) {
    snprintf(out, cap, "%s\\%s", left ? g_l : g_r, dircmp_rel(&g_res, i));
}

// Recopie d'un cote a l'autre : l'element part vers le dossier qui le contient de l'autre cote --
// il existe toujours, puisque la comparaison ne descend que dans les dossiers presents des deux
// cotes. Les conflits passent par la copie ordinaire ; la popup se relit a la fin.
static void fc_copy(int i, int to_right) {
    char src[2100], dst[2100];
    fc_path(src, sizeof(src), to_right, i);
    fc_path(dst, sizeof(dst), !to_right, i);
    files_path_up(dst);
    const char *one = src;
    FopCtx c;
    memset(&c, 0, sizeof(c));
    c.pane = -1;
    snprintf(c.dir, sizeof(c.dir), "%s", dst);
    fileops_copy_move(&one, 1, dst, 0, g_hwnd, &c);
}

// Ouvrir un cote : un fichier avec son application, un dossier dans le panneau actif.
static void fc_open(int i, int left) {
    char p[2100];
    fc_path(p, sizeof(p), left, i);
    if (left ? g_res.rows[i].ldir : g_res.rows[i].rdir) {
        snprintf(g_nav_path, sizeof(g_nav_path), "%s", p);
        foldercmp_close();
        return;
    }
    wchar_t w[2100];
    if (MultiByteToWideChar(CP_UTF8, 0, p, -1, w, 2100) > 0) ShellExecuteW(g_hwnd, L"open", w, NULL, NULL, SW_SHOWNORMAL);
}

// Afficher un cote : son dossier, dans le panneau actif.
static void fc_reveal(int i, int left) {
    char p[2100];
    fc_path(p, sizeof(p), left, i);
    const char *leaf = fc_leaf(p);
    snprintf(g_locnav_name, sizeof(g_locnav_name), "%s", leaf);   // le dossier parent, l'element selectionne
    files_path_up(p);
    snprintf(g_locnav_dir, sizeof(g_locnav_dir), "%s", p);
    foldercmp_close();
}

static void fc_present(int i, int *l, int *r) {
    int st = g_res.rows[i].state;
    *l = st != DC_RIGHT_ONLY;
    *r = st != DC_LEFT_ONLY;
}

// ============================== Popup : clavier ==============================

int foldercmp_key(unsigned vk) {
    if (!g_fcp_open) return 0;
    float rh = fc_row_h(), page = g_sv.h > rh ? g_sv.h - rh : rh;
    switch (vk) {
        case VK_ESCAPE: if (g_menu_row >= 0) g_menu_row = -1; else foldercmp_close(); break;
        case VK_UP:     g_scroll -= rh; break;
        case VK_DOWN:   g_scroll += rh; break;
        case VK_PRIOR:  g_scroll -= page; break;
        case VK_NEXT:   g_scroll += page; break;
        case VK_HOME:   g_scroll = 0.0f; break;
        case VK_END:    g_scroll = 1e9f; break;   // borne par scroll_layout
        case VK_F5:     fc_run(1); break;
        default: break;
    }
    g_dirty = 1;
    return 1;   // modale : tout le clavier lui revient
}

void foldercmp_wheel(int delta) {
    if (!g_fcp_open) return;
    scroll_wheel(&g_sv, delta, fc_row_h() * 3.0f);
    g_dirty = 1;
}

// ============================== Popup : dessin ==============================

// Teintes MOYENNES, lisibles sur fond clair comme sombre (celles du statut Git) : seul d'un cote
// = bleu-vert, plus recent = orange, different = rouge.
static Color fc_tone(int st, Color normal) {
    switch (st) {
        case DC_LEFT_ONLY: case DC_RIGHT_ONLY:   return (Color){ 0.22f, 0.60f, 0.66f, 1.0f };
        case DC_LEFT_NEWER: case DC_RIGHT_NEWER: return (Color){ 0.89f, 0.56f, 0.16f, 1.0f };
        case DC_SAME:                            return normal;
        default:                                 return (Color){ 0.86f, 0.30f, 0.27f, 1.0f };
    }
}

static StrId fc_state_str(int st) {
    switch (st) {
        case DC_SAME:        return STR_CMP_S_SAME;
        case DC_LEFT_ONLY:   return STR_CMP_S_LONLY;
        case DC_RIGHT_ONLY:  return STR_CMP_S_RONLY;
        case DC_LEFT_NEWER:  return STR_CMP_S_LNEWER;
        case DC_RIGHT_NEWER: return STR_CMP_S_RNEWER;
        case DC_ERROR:       return STR_CMP_S_ERROR;
        default:             return STR_CMP_S_DIFF;
    }
}

// "11/10/2026 10:00 - 20 B", ou, pour un dossier d'un seul cote, "2 elements - 6 B".
static void fc_meta(char *out, int cap, int isdir, int alone, unsigned long long size, unsigned long long mt, unsigned items) {
    char d[40] = "", s[40] = "";
    out[0] = 0;
    if (mt) files_format_time(mt, d, sizeof(d));
    if (isdir && !alone) { snprintf(out, (size_t)cap, "%s", d); return; }
    files_format_size(size, s, sizeof(s));
    if (isdir) {
        char it[64];
        snprintf(it, sizeof(it), trn(STR_CMP_ITEMS, (int)items), (int)items);
        snprintf(out, (size_t)cap, "%s \xC2\xB7 %s", it, s);
    } else snprintf(out, (size_t)cap, "%s \xC2\xB7 %s", d, s);
}

// Un cote d'une ligne : icone, chemin relatif, et a droite date et taille. Absent : un tiret.
static void fc_side(const Theme *th, float x, float y, float w, float h, int present, int isdir, const char *rel,
                    const char *meta, float clx, float cly, float clw, float clh, int *cnt) {
    float s = g_dpi_scale, lh = g_font.line_height, ty = y + (h - lh) * 0.5f;
    if (!present) {
        *cnt += font_emit_text(&g_frame_arena, &g_font, "\xE2\x80\x94", x + 8.0f * s, ty, COL(th->text_faint), clx, cly, clw, clh);
        return;
    }
    float isz = 16.0f * s;
    *cnt += font_emit_icon_sized(&g_frame_arena, &g_font, isdir ? ICON_BFOLDER : ICON_BFILE, x + 6.0f * s, y, isz, h,
                                 13.0f * s, COL(isdir ? th->dir : th->text_dim), clx, cly, clw, clh);
    float mw = font_text_width(&g_font, meta);
    float nx = x + 6.0f * s + isz + 6.0f * s, room = w - (nx - x) - mw - 18.0f * s;
    char cut[600];
    text_ellide(&g_font, cut, (int)sizeof(cut), rel, room > 40.0f * s ? room : 40.0f * s);
    *cnt += font_emit_text(&g_frame_arena, &g_font, cut, nx, ty, COL(isdir ? th->dir : th->file), clx, cly, clw, clh);
    *cnt += font_emit_text(&g_frame_arena, &g_font, meta, x + w - 10.0f * s - mw, ty, COL(th->text_faint), clx, cly, clw, clh);
}

// En-tete d'un cote : le nom du dossier, et son chemin en clair.
static void fc_head(const Theme *th, float x, float y, float w, float h, const char *path, int *cnt) {
    float s = g_dpi_scale, lh = g_font.line_height, ty = y + (h - lh) * 0.5f, isz = 16.0f * s;
    char nm[300], cut[1100];
    fc_side_name(path, nm, sizeof(nm));
    *cnt += font_emit_icon_sized(&g_frame_arena, &g_font, ICON_BFOLDER, x + 6.0f * s, y, isz, h, 13.0f * s,
                                 COL(th->dir), x, y, w, h);
    float nx = x + 6.0f * s + isz + 8.0f * s, nw = font_text_width(&g_font, nm);
    *cnt += font_emit_text(&g_frame_arena, &g_font, nm, nx, ty, COL(th->text), x, y, w, h);
    float px = nx + nw + 12.0f * s;
    text_ellide(&g_font, cut, (int)sizeof(cut), path, x + w - 10.0f * s - px);
    *cnt += font_emit_text(&g_frame_arena, &g_font, cut, px, ty, COL(th->text_faint), x, y, w, h);
}

// Bascule a cocher de l'en-tete ("Afficher les identiques"). Rend sa largeur ; *hit au clic.
static float fc_toggle(const Theme *th, float rx, float y, float h, const char *lbl, int on, int *hit, int *cnt) {
    float s = g_dpi_scale, bs = 15.0f * s, lw = font_text_width(&g_font, lbl), w = bs + 8.0f * s + lw;
    float x = rx - w;
    *cnt += push_checkbox(&g_font, x, y + (h - bs) * 0.5f, bs, on, th, g_cx, g_cy, g_cw, g_chh);
    *cnt += font_emit_text(&g_frame_arena, &g_font, lbl, x + bs + 8.0f * s, y + (h - g_font.line_height) * 0.5f,
                           COL(th->text_dim), g_cx, g_cy, g_cw, g_chh);
    int hov = g_menu_row < 0 && g_mouse_x >= x && g_mouse_x < rx && g_mouse_y >= y && g_mouse_y < y + h;
    if (hov) g_hover_link = 1;
    *hit = hov && g_click;
    if (*hit) g_click = 0;
    return w;
}

// Petit menu du clic droit : ouvrir / afficher / recopier, d'un cote ou de l'autre.
static void fc_menu(const Theme *th, int w, int h, int *cnt) {
    int i = g_menu_row, pl, pr;
    fc_present(i, &pl, &pr);
    struct { StrId s; int ok, act; } it[6] = {
        { STR_CMP_OPEN_LEFT, pl, 0 }, { STR_CMP_OPEN_RIGHT, pr, 1 },
        { STR_CMP_SHOW_LEFT, pl, 2 }, { STR_CMP_SHOW_RIGHT, pr, 3 },
        { STR_CMP_TO_RIGHT, pl, 4 },  { STR_CMP_TO_LEFT, pr, 5 },
    };
    float s = g_dpi_scale, rh = UI_H_MENU_ROW * s, sep = UI_H_MENU_SEP * s, padv = UI_PAD_MENU_V * s;
    float mw = 0.0f;
    for (int k = 0; k < 6; k++) { float tw = font_text_width(&g_font, tr(it[k].s)); if (tw > mw) mw = tw; }
    mw += 2.0f * UI_MENU_LABEL_X * s + 20.0f * s;
    float mh = 2.0f * padv + 6.0f * rh + 2.0f * sep;
    float x = g_mx, y = g_my;
    if (x + mw > (float)w - 4.0f * s) x = (float)w - 4.0f * s - mw;
    if (y + mh > (float)h - 4.0f * s) y = (float)h - 4.0f * s - mh;
    g_mx = x; g_my = y; g_mw = mw; g_mh = mh;
    *cnt += push_card(&g_frame_arena, th, &CARD_MENU, x, y, mw, mh, th->menu_bg, 1.0f, 0, 0, (float)w, (float)h);
    float ry = y + padv;
    int chosen = -1;
    for (int k = 0; k < 6; k++) {
        int hov = it[k].ok && menu_row_hover(x, mw, ry, rh);
        Color fg = menu_row(&g_frame_arena, th, x, mw, ry, rh, (hov ? MENU_LIT : 0) | (it[k].ok ? 0 : MENU_DISABLED), 1.0f,
                            x, y, mw, mh, cnt);
        *cnt += font_emit_text(&g_frame_arena, &g_font, tr(it[k].s), menu_label_x(x, 0), ry + (rh - g_font.line_height) * 0.5f,
                               COL(fg), x, y, mw, mh);
        if (hov && g_click) chosen = it[k].act;
        ry += rh;
        if (k == 1 || k == 3) { menu_sep(&g_frame_arena, th, x, mw, ry, 1.0f, x, y, mw, mh, cnt); ry += sep; }
    }
    if (g_click || g_rpend) {
        g_menu_row = -1;
        g_click = 0;
        switch (chosen) {
            case 0: fc_open(i, 1); break;
            case 1: fc_open(i, 0); break;
            case 2: fc_reveal(i, 1); break;
            case 3: fc_reveal(i, 0); break;
            case 4: fc_copy(i, 1); break;
            case 5: fc_copy(i, 0); break;
            default: break;
        }
    }
    g_dirty = 1;
}

int foldercmp_draw(const Theme *th, int w, int h) {
    if (!g_fcp_open) return 0;
    fc_adopt();
    int cnt = 0;
    float s = g_dpi_scale, pad = 14.0f * s, lh = g_font.line_height, rh = fc_row_h();
    float cw = (float)w - 48.0f * s, chh = (float)h - 64.0f * s;
    if (cw > 1240.0f * s) cw = 1240.0f * s;
    if (chh < 260.0f * s) chh = 260.0f * s;
    float cx = (float)(int)(((float)w - cw) * 0.5f), cy = (float)(int)(((float)h - chh) * 0.5f);
    g_cx = cx; g_cy = cy; g_cw = cw; g_chh = chh;
    cnt += push_card(&g_frame_arena, th, &CARD_DIALOG, cx, cy, cw, chh, th->menu_bg, 1.0f, 0, 0, (float)w, (float)h);

    // Titre, bascules, fermer.
    float hy = cy + pad, hh = 28.0f * s;
    cnt += font_emit_icon_sized(&g_frame_arena, &g_font, ICON_VIEWCOL, cx + pad, hy, 18.0f * s, hh, 14.0f * s,
                                COL(th->accent), cx, cy, cw, chh);
    cnt += font_emit_text(&g_frame_arena, &g_font, tr(STR_CMP_TITLE), cx + pad + 26.0f * s, hy + (hh - lh) * 0.5f,
                          COL(th->text), cx, cy, cw, chh);
    float cb = 28.0f * s;
    if (button_icon(&g_frame_arena, &g_font, th, &BTN_CARD_CLOSE, cx + cw - pad + 4.0f * s - cb, hy, cb, cb, ICON_WIN_CLOSE,
                    13.0f * s, 0, 1.0f, cx, cy, cw, chh, &cnt, 0) & BTN_CLICKED) { foldercmp_close(); return cnt; }
    float rx = cx + cw - pad - cb - 14.0f * s;
    int hit = 0;
    rx -= fc_toggle(th, rx, hy, hh, tr(STR_CMP_CONTENT), g_content, &hit, &cnt) + 22.0f * s;
    if (hit) { g_content = !g_content; fc_run(1); }
    fc_toggle(th, rx, hy, hh, tr(STR_CMP_SHOW_SAME), g_same, &hit, &cnt);
    if (hit) { g_same = !g_same; fc_rebuild(); g_dirty = 1; }

    // En-tetes : le dossier de gauche, l'etat, celui de droite.
    float lx = cx + pad, lw = cw - 2.0f * pad, by = hy + hh + 10.0f * s, bh = 36.0f * s;
    float ly = by + bh + 4.0f * s, lhh = cy + chh - pad - ly;
    scroll_layout(&g_sv, &SCROLL_CARD, &g_scroll, lx, ly, lw, lhh, (float)g_nvis * rh);
    float uw = lw - (g_sv.has_bar ? scroll_gutter(&SCROLL_CARD) : 0.0f);
    float midw = 170.0f * s, colw = (uw - midw) * 0.5f, mx = lx + colw, rxx = mx + midw;
    Color band = th->accent; band.a = 0.10f;
    cnt += push_rect(&g_frame_arena, lx, by, uw, bh, COL(band), 6.0f * s, cx, cy, cw, chh);
    fc_head(th, lx, by, colw, bh, g_l, &cnt);
    {
        const char *st = tr(STR_CMP_STATE);
        float sw = font_text_width(&g_font, st);
        cnt += font_emit_text(&g_frame_arena, &g_font, st, mx + (midw - sw) * 0.5f, by + (bh - lh) * 0.5f,
                              COL(th->text_dim), mx, by, midw, bh);
    }
    fc_head(th, rxx, by, colw, bh, g_r, &cnt);

    // Corps : calcul en cours, echec, rien, ou les lignes.
    const char *msg = NULL;
    char mbuf[200];
    if (g_job) { snprintf(mbuf, sizeof(mbuf), trn(STR_CMP_RUNNING, (int)g_job->seen), (int)g_job->seen); msg = mbuf; }
    else if (g_failed) msg = tr(STR_CMP_FAIL);
    else if (!g_nvis) msg = tr(STR_CMP_NONE);
    if (msg) {
        float my = ly + lhh * 0.35f, mw = font_text_width(&g_font, msg);
        if (g_job) {
            cnt += push_spinner(&g_frame_arena, lx + lw * 0.5f, my - 22.0f * s, 12.0f * s, th->accent, GetTickCount(),
                                lx, ly, lw, lhh);
            g_dirty = 1;
        }
        cnt += font_emit_text(&g_frame_arena, &g_font, msg, lx + (lw - mw) * 0.5f, my, COL(th->text_faint), lx, ly, lw, lhh);
        g_menu_row = -1;
        g_rpend = 0;
        return cnt;
    }
    if (g_menu_row < 0) scroll_input(&g_sv, &SCROLL_CARD);
    int first = (int)(g_scroll / rh); if (first < 0) first = 0;
    int last = (int)((g_scroll + lhh) / rh) + 1; if (last > g_nvis) last = g_nvis;
    int in_list = g_menu_row < 0 && g_mouse_x >= lx && g_mouse_x < lx + uw && g_mouse_y >= ly && g_mouse_y < ly + lhh;
    for (int v = first; v < last; v++) {
        int i = g_vis[v];
        const DcRow *r = &g_res.rows[i];
        float ry = ly + (float)v * rh - g_scroll;
        int hov = in_list && g_mouse_y >= ry && g_mouse_y < ry + rh;
        if (hov || g_menu_row == i) {
            Color hf = theme_hover_fill(th);
            cnt += push_rect(&g_frame_arena, lx, ry, uw, rh, COL(hf), 5.0f * s, lx, ly, uw, lhh);
        } else if (v & 1) {
            cnt += push_rect(&g_frame_arena, lx, ry, uw, rh, COL(theme_stripe(th, g_alt_strength)), 0, lx, ly, uw, lhh);
        }
        int pl, pr;
        fc_present(i, &pl, &pr);
        const char *rel = dircmp_rel(&g_res, i);
        char meta[120];
        fc_meta(meta, sizeof(meta), r->ldir, r->state == DC_LEFT_ONLY, r->lsize, r->lmtime, r->litems);
        fc_side(th, lx, ry, colw, rh, pl, r->ldir, rel, meta, lx, ly, uw, lhh, &cnt);
        fc_meta(meta, sizeof(meta), r->rdir, r->state == DC_RIGHT_ONLY, r->rsize, r->rmtime, r->ritems);
        fc_side(th, rxx, ry, colw, rh, pr, r->rdir, rel, meta, lx, ly, uw, lhh, &cnt);
        // Au centre, l'etat ; au survol, de part et d'autre, les fleches qui recopient.
        const char *st = tr(fc_state_str(r->state));
        float sw = font_text_width(&g_font, st);
        cnt += font_emit_text(&g_frame_arena, &g_font, st, mx + (midw - sw) * 0.5f, ry + (rh - lh) * 0.5f,
                              COL(fc_tone(r->state, th->text_faint)), mx, ly, midw, lhh);
        if (hov) {
            float ab = 22.0f * s, aby = ry + (rh - ab) * 0.5f;
            if (pr && (button_icon(&g_frame_arena, &g_font, th, &BTN_CARD, mx + 2.0f * s, aby, ab, ab, ICON_BACK, 12.0f * s,
                                   0, 1.0f, mx, ly, midw, lhh, &cnt, 0) & BTN_CLICKED)) fc_copy(i, 0);
            if (pl && (button_icon(&g_frame_arena, &g_font, th, &BTN_CARD, mx + midw - 2.0f * s - ab, aby, ab, ab, ICON_FORWARD,
                                   12.0f * s, 0, 1.0f, mx, ly, midw, lhh, &cnt, 0) & BTN_CLICKED)) fc_copy(i, 1);
            // Double-clic sur un cote : l'ouvrir.
            if (g_dblclick && g_mouse_x < mx && pl) { fc_open(i, 1); g_dblclick = 0; if (!g_fcp_open) return cnt; }
            if (g_dblclick && g_mouse_x >= rxx && pr) { fc_open(i, 0); g_dblclick = 0; if (!g_fcp_open) return cnt; }
            if (g_rpend) { g_menu_row = i; g_mx = (float)g_mouse_x; g_my = (float)g_mouse_y; g_rpend = 0; }
        }
    }
    scroll_draw(&g_frame_arena, th, &SCROLL_CARD, &g_sv, 1.0f, cx, cy, cw, chh, &cnt);
    if (g_menu_row >= 0) fc_menu(th, w, h, &cnt);
    g_rpend = 0;
    if (foldercmp_over() && (g_click || g_dblclick)) g_click = g_dblclick = 0;   // rien ne passe dessous
    return cnt;
}

// ============================== Choix des deux dossiers ==============================
// Par le menu contextuel : "Comparer avec..." sur un premier dossier le RETIENT, et un encart en
// bas de la fenetre le montre ; sur un second, "Comparer avec << premier >>" le pose a cote. Le
// bouton Comparer de l'encart ouvre la popup ; la croix abandonne, des le premier choix.

static char  g_first[1024], g_second[1024];
static float g_tx, g_ty, g_tw, g_th;   // encart de la derniere image (survol)
static int   g_tvis;

// Sans toucher au disque : le menu s'ouvre sur un element deja connu comme dossier, et un partage
// injoignable figerait l'ouverture du menu. Un dossier disparu entre-temps, la comparaison le dit.
int foldercmp_can_pick(const char *path) { return fc_real(path); }

const char *foldercmp_first(void) { return g_first; }

void foldercmp_pick(const char *path) {
    if (!foldercmp_can_pick(path)) return;
    if (!g_first[0] || _stricmp(g_first, path) == 0) { snprintf(g_first, sizeof(g_first), "%s", path); g_second[0] = 0; }
    else snprintf(g_second, sizeof(g_second), "%s", path);
    g_dirty = 1;
}

void foldercmp_cancel(void) { g_first[0] = g_second[0] = 0; g_dirty = 1; }

void foldercmp_pick_both(const char *a, const char *b) {
    if (foldercmp_can_pick(a) && foldercmp_can_pick(b) && _stricmp(a, b) != 0) { foldercmp_cancel(); foldercmp_show(a, b); }
}

float foldercmp_tray_h(void) { return g_first[0] ? 48.0f * g_dpi_scale : 0.0f; }

int foldercmp_tray_over(void) {
    return g_tvis && g_mouse_x >= g_tx && g_mouse_x < g_tx + g_tw && g_mouse_y >= g_ty && g_mouse_y < g_ty + g_th;
}

// L'encart : "projet <-> sauvegarde [Comparer] [x]", ou, tant que le second manque, "projet <->
// choisissez le second dossier [x]". En bas, au-dessus des messages, la ou se pose aussi la carte
// d'avancement (qui monte alors d'un cran, cf. zipops_progress_draw).
int foldercmp_tray_draw(const Theme *th, int w, int h) {
    g_tvis = 0;
    if (!g_first[0] || g_fcp_open) return 0;
    int cnt = 0;
    float s = g_dpi_scale, pad = 12.0f * s, lh = g_font.line_height, bh = 28.0f * s, cb = 28.0f * s;
    float ch = foldercmp_tray_h() - 8.0f * s;
    char a[300], b[300];
    fc_side_name(g_first, a, sizeof(a));
    if (g_second[0]) fc_side_name(g_second, b, sizeof(b));
    else snprintf(b, sizeof(b), "%s", tr(STR_CMP_SECOND));
    const char *go = tr(STR_CMP_GO), *arrow = "\xE2\x86\x94";
    float iw = 18.0f * s, aw = font_text_width(&g_font, a), arw = font_text_width(&g_font, arrow), bw = font_text_width(&g_font, b);
    float gw = g_second[0] ? font_text_width(&g_font, go) + 28.0f * s : 0.0f;
    float cw = pad + iw + 8.0f * s + aw + 10.0f * s + arw + 10.0f * s + bw + 14.0f * s + (gw > 0 ? gw + 6.0f * s : 0.0f) + cb + pad * 0.5f;
    float maxw = (float)w - 32.0f * s;
    if (cw > maxw) {   // noms trop longs : chacun cede la meme part
        float over = cw - maxw, cut = over * 0.5f + 1.0f;
        aw = aw - cut < 40.0f * s ? 40.0f * s : aw - cut;
        bw = bw - cut < 40.0f * s ? 40.0f * s : bw - cut;
        cw = maxw;
    }
    float cx = (float)(int)(((float)w - cw) * 0.5f), cy = (float)(int)((float)h - ch - 96.0f * s);
    g_tx = cx; g_ty = cy; g_tw = cw; g_th = ch; g_tvis = 1;
    cnt += push_card(&g_frame_arena, th, &CARD_POPUP, cx, cy, cw, ch, th->menu_bg, 1.0f, 0, 0, (float)w, (float)h);
    float x = cx + pad, ty = cy + (ch - lh) * 0.5f;
    cnt += font_emit_icon_sized(&g_frame_arena, &g_font, ICON_VIEWCOL, x, cy, iw, ch, 13.0f * s, COL(th->accent), cx, cy, cw, ch);
    x += iw + 8.0f * s;
    char cut[300];
    text_ellide(&g_font, cut, (int)sizeof(cut), a, aw);
    cnt += font_emit_text(&g_frame_arena, &g_font, cut, x, ty, COL(th->text), cx, cy, cw, ch);
    x += aw + 10.0f * s;
    cnt += font_emit_text(&g_frame_arena, &g_font, arrow, x, ty, COL(th->text_dim), cx, cy, cw, ch);
    x += arw + 10.0f * s;
    text_ellide(&g_font, cut, (int)sizeof(cut), b, bw);
    cnt += font_emit_text(&g_frame_arena, &g_font, cut, x, ty, COL(g_second[0] ? th->text : th->text_faint), cx, cy, cw, ch);
    float rx = cx + cw - pad * 0.5f - cb, by = cy + (ch - bh) * 0.5f;
    if (button_icon(&g_frame_arena, &g_font, th, &BTN_CARD_CLOSE, rx, cy + (ch - cb) * 0.5f, cb, cb, ICON_WIN_CLOSE, 12.0f * s,
                    0, 1.0f, cx, cy, cw, ch, &cnt, 0) & BTN_CLICKED) { foldercmp_cancel(); return cnt; }
    if (g_second[0] && (button_text(&g_frame_arena, &g_font, th, &BTN_PRIMARY, rx - 6.0f * s - gw, by, gw, bh, go, 0, 1.0f,
                                    cx, cy, cw, ch, &cnt, 0) & BTN_CLICKED)) {
        char l[1024], r[1024];
        snprintf(l, sizeof(l), "%s", g_first);
        snprintf(r, sizeof(r), "%s", g_second);
        foldercmp_cancel();
        foldercmp_show(l, r);
        return cnt;
    }
    if (foldercmp_tray_over() && g_click) g_click = 0;   // un clic sur l'encart ne touche rien dessous
    return cnt;
}
