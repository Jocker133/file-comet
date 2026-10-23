// app/foldercmp.c -- comparaison de deux dossiers : adresse, listing, colonnes, carte, actions.
// Cf. foldercmp.h (et fs/dircmp.h pour le moteur).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "foldercmp.h"
#include "dircmp.h"
#include "app.h"           // g_tabs, P, g_hwnd, pane_list, app_toast
#include "columns.h"       // COL_CMP_*
#include "menu.h"          // ACT_CMP_*
#include "scan.h"          // kick_scan
#include "fileops.h"       // fileops_copy_move, fileops_paste_text
#include "zipfmt.h"        // zip_split_path : on ne compare pas l'interieur d'une archive
#include "pool.h"          // pool_aborting
#include "i18n.h"
#include "ui.h"            // push_rect
#include "ui_frame.h"      // g_frame_arena, g_font, souris, g_dirty
#include "ui_state.h"      // g_nav_path
#include "widgets.h"       // push_card, button_text, button_icon, push_checkbox, text_ellide
#include "metrics.h"
#include "glyphs.h"

// ============================== Adresse ==============================
// "::cmp:" + deux drapeaux ('c' contenu verifie, 's' identiques montres, '-' sinon) + "|gauche|droite".
// '|' est interdit dans un chemin Windows : il ne peut pas faire partie d'un des deux dossiers.

int foldercmp_is(const char *dir) { return dir && strncmp(dir, CMP_PATH_PREFIX, sizeof(CMP_PATH_PREFIX) - 1) == 0; }

int foldercmp_parse(const char *dir, char *left, int lcap, char *right, int rcap, int *content, int *same) {
    if (!foldercmp_is(dir)) return 0;
    const char *p = dir + sizeof(CMP_PATH_PREFIX) - 1;
    if (strlen(p) < 3 || p[2] != '|') return 0;
    if (content) *content = p[0] == 'c';
    if (same) *same = p[1] == 's';
    const char *a = p + 3, *bar = strchr(a, '|');
    if (!bar || bar == a || !bar[1] || (int)(bar - a) >= lcap || (int)strlen(bar + 1) >= rcap) return 0;
    memcpy(left, a, (size_t)(bar - a)); left[bar - a] = 0;
    snprintf(right, (size_t)rcap, "%s", bar + 1);
    return 1;
}

static int fc_address(char *out, int cap, const char *l, const char *r, int content, int same) {
    int n = snprintf(out, (size_t)cap, "%s%c%c|%s|%s", CMP_PATH_PREFIX, content ? 'c' : '-', same ? 's' : '-', l, r);
    return n > 0 && n < cap;
}

static const char *fc_leaf(const char *p) {
    const char *l = p;
    for (const char *q = p; *q; q++) if ((*q == '\\' || *q == '/') && q[1]) l = q + 1;
    return l;
}

// Le nom a montrer d'un cote ("C:\" reste "C:\", "D:\projet\" -> "projet").
static void fc_side_name(const char *p, char *out, int cap) {
    snprintf(out, (size_t)cap, "%s", fc_leaf(p));
    size_t l = strlen(out);
    if (l > 1 && out[l - 1] == '\\' && !(l == 3 && out[1] == ':')) out[l - 1] = 0;
}

void foldercmp_label(const char *dir, char *out, int cap) {
    char l[1024], r[1024], ln[300], rn[300];
    if (!foldercmp_parse(dir, l, sizeof(l), r, sizeof(r), NULL, NULL)) { snprintf(out, (size_t)cap, "%s", tr(STR_CMP_TITLE)); return; }
    fc_side_name(l, ln, sizeof(ln));
    fc_side_name(r, rn, sizeof(rn));
    snprintf(out, (size_t)cap, "%s \xE2\x86\x94 %s", ln, rn);   // <->
}

int foldercmp_touches(const char *addr, const char *dir) {
    char l[1024], r[1024];
    if (!dir || !dir[0] || !foldercmp_parse(addr, l, sizeof(l), r, sizeof(r), NULL, NULL)) return 0;
    return files_path_within(dir, l) || files_path_within(dir, r);
}

// ============================== Listing ==============================

static volatile LONG64 s_seen[MAX_TABS];   // elements vus par la comparaison en cours, par panneau

typedef struct { int pane, gen; volatile long stop; } FcTick;

static void fc_tick(void *ctx, unsigned long long files, unsigned long long bytes) {
    (void)bytes;
    FcTick *t = (FcTick *)ctx;
    InterlockedExchange64(&s_seen[t->pane], (LONG64)files);
    // Demande perimee (le panneau est alle ailleurs) ou fermeture : on lache.
    if (g_tabs[t->pane].scan_gen != t->gen || pool_aborting()) t->stop = 1;
}

// Les lignes montrees. Par defaut, ce qui differe : un dossier present des deux cotes qui differe
// a l'interieur n'apporte rien de plus que les lignes de son contenu, qui le disent.
static int fc_keep(const DcRow *w, int same) {
    if (same) return 1;
    if (w->state == DC_SAME) return 0;
    if (w->state == DC_DIFF && w->ldir && w->rdir) return 0;
    return 1;
}

static char *fc_arena_str(Arena *a, const char *s) {
    size_t l = strlen(s) + 1;
    char *d = (char *)arena_push(a, l, 1);
    memcpy(d, s, l);
    return d;
}

FileList foldercmp_scan(Arena *ea, Arena *sa, const char *addr, int pane, int gen) {
    FileList list = { 0 };
    char l[1024], r[1024];
    int content = 0, same = 0;
    if (pane < 0 || pane >= MAX_TABS || !foldercmp_parse(addr, l, sizeof(l), r, sizeof(r), &content, &same)) {
        list.status = SCAN_GONE;
        return list;
    }
    InterlockedExchange64(&s_seen[pane], 0);
    FcTick t = { pane, gen, 0 };
    DcOptions o;
    memset(&o, 0, sizeof(o));
    o.content = content; o.cancel = &t.stop; o.tick = fc_tick; o.tick_ctx = &t;
    DcResult res;
    if (!dircmp_run(l, r, &o, &res)) {
        // Abandon : le resultat sera jete (generation perimee). Sinon : un des deux dossiers manque.
        list.status = t.stop ? SCAN_OK : SCAN_GONE;
        return list;
    }
    int n = 0;
    for (int i = 0; i < res.n; i++) if (fc_keep(&res.rows[i], same)) n++;
    if (n > 0) {
        char *ls = fc_arena_str(sa, l), *rs = fc_arena_str(sa, r);
        char **dirs = arena_push_array(sa, char *, n);
        DcRow *cells = arena_push_array(sa, DcRow, n);
        FileEntry *first = NULL;
        int k = 0;
        for (int i = 0; i < res.n; i++) {
            const DcRow *w = &res.rows[i];
            if (!fc_keep(w, same)) continue;
            FileEntry *e = arena_push_struct(ea, FileEntry);
            if (!first) first = e;
            memset(e, 0, sizeof(*e));
            // Le NOM est le chemin relatif : la ligne se lit sans colonne de plus, et le chemin
            // absolu se reconstruit comme partout (dossier de l'entree + nom).
            e->name = fc_arena_str(sa, dircmp_rel(&res, i));
            int left = w->state != DC_RIGHT_ONLY;
            e->is_dir = left ? w->ldir : w->rdir;
            e->size = left ? w->lsize : w->rsize;
            e->mtime = left ? w->lmtime : w->rmtime;
            e->nfiles = left ? w->litems : w->ritems;
            e->size_ready = 1;
            dirs[k] = left ? ls : rs;
            cells[k] = *w;
            k++;
        }
        list.entries = first;
        list.count = k;
        list.dirs = dirs;
        list.cmp = cells;
    }
    dircmp_free(&res);
    return list;
}

void foldercmp_loading(int pane, char *out, int cap) {
    int n = (pane >= 0 && pane < MAX_TABS) ? (int)s_seen[pane] : 0;
    snprintf(out, (size_t)cap, trn(STR_CMP_RUNNING, n), n);
}

// ============================== Colonnes ==============================

const char *foldercmp_header(int col) {
    return tr(col == COL_CMP_LEFT ? STR_CMP_LEFT : col == COL_CMP_RIGHT ? STR_CMP_RIGHT : STR_CMP_STATE);
}

static void fc_side_text(char *out, int cap, int present, int isdir, int alone,
                         unsigned long long size, unsigned long long mt, unsigned items) {
    out[0] = 0;
    if (!present) return;
    char d[40] = "", s[40] = "";
    if (mt) files_format_time(mt, d, sizeof(d));
    if (isdir && !alone) { snprintf(out, (size_t)cap, "%s", d); return; }
    files_format_size(size, s, sizeof(s));
    if (isdir) {   // dossier d'un seul cote : ce qu'il contient
        char it[64];
        snprintf(it, sizeof(it), trn(STR_CMP_ITEMS, (int)items), (int)items);
        snprintf(out, (size_t)cap, "%s \xC2\xB7 %s", it, s);
    } else snprintf(out, (size_t)cap, "%s \xC2\xB7 %s", d, s);
}

int foldercmp_cell(const FileList *fl, int ei, int col, char *out, int cap) {
    out[0] = 0;
    if (!fl || !fl->cmp || ei < 0 || ei >= fl->count) return 0;
    const DcRow *w = &fl->cmp[ei];
    if (col == COL_CMP_LEFT) {
        fc_side_text(out, cap, w->state != DC_RIGHT_ONLY, w->ldir, w->state == DC_LEFT_ONLY, w->lsize, w->lmtime, w->litems);
        return 0;
    }
    if (col == COL_CMP_RIGHT) {
        fc_side_text(out, cap, w->state != DC_LEFT_ONLY, w->rdir, w->state == DC_RIGHT_ONLY, w->rsize, w->rmtime, w->ritems);
        return 0;
    }
    StrId id; int tone;
    switch (w->state) {
        case DC_SAME:        id = STR_CMP_S_SAME;   tone = 0; break;
        case DC_LEFT_ONLY:   id = STR_CMP_S_LONLY;  tone = 1; break;
        case DC_RIGHT_ONLY:  id = STR_CMP_S_RONLY;  tone = 1; break;
        case DC_LEFT_NEWER:  id = STR_CMP_S_LNEWER; tone = 2; break;
        case DC_RIGHT_NEWER: id = STR_CMP_S_RNEWER; tone = 2; break;
        case DC_ERROR:       id = STR_CMP_S_ERROR;  tone = 3; break;
        default:             id = STR_CMP_S_DIFF;   tone = 3; break;
    }
    snprintf(out, (size_t)cap, "%s", tr(id));
    return tone;
}

// Teintes MOYENNES, lisibles sur fond clair comme sombre (celles du statut Git) : seul d'un cote
// = bleu-vert, plus recent = orange, different = rouge.
Color foldercmp_tone(int tone, Color normal) {
    switch (tone) {
        case 1:  return (Color){ 0.22f, 0.60f, 0.66f, 1.0f };
        case 2:  return (Color){ 0.89f, 0.56f, 0.16f, 1.0f };
        case 3:  return (Color){ 0.86f, 0.30f, 0.27f, 1.0f };
        default: return normal;
    }
}

// ============================== Choix des deux dossiers ==============================
// Par le menu contextuel : "Comparer avec..." sur un premier dossier le RETIENT, et un encart en
// bas de la fenetre le montre ; sur un second, "Comparer avec << premier >>" le pose a cote. Le
// bouton Comparer de l'encart lance la comparaison dans le panneau actif ; la croix abandonne,
// des le premier choix.

static char  g_first[1024], g_second[1024];
static float g_tx, g_ty, g_tw, g_th;   // encart de la derniere image (survol)
static int   g_tvis;

// Un vrai dossier du disque (ni vue, ni interieur d'archive).
static int fc_real(const char *d) {
    char zp[1024], zi[1024];
    return d && d[0] && !(d[0] == ':' && d[1] == ':') && !zip_split_path(d, zp, sizeof(zp), zi, sizeof(zi));
}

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

static void fc_launch(const char *l, const char *r) {
    char addr[1024];
    if (!fc_address(addr, sizeof(addr), l, r, 0, 0)) { app_toast("%s", tr(STR_CMP_FAIL)); return; }
    snprintf(g_nav_path, sizeof(g_nav_path), "%s", addr);   // navigation differee : dans le panneau actif
    foldercmp_cancel();
}

void foldercmp_pick_both(const char *a, const char *b) {
    if (foldercmp_can_pick(a) && foldercmp_can_pick(b) && _stricmp(a, b) != 0) fc_launch(a, b);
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
    if (!g_first[0]) return 0;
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
        fc_launch(l, r);
        return cnt;
    }
    if (foldercmp_tray_over() && g_click) g_click = 0;   // un clic sur l'encart ne touche rien dessous
    return cnt;
}

// ============================== Actions ==============================

// L'entree `ei` de la vue active est-elle presente a gauche / a droite ?
static void fc_present(const FileList *fl, int ei, int *l, int *r) {
    int st = fl->cmp[ei].state;
    *l = st != DC_RIGHT_ONLY;
    *r = st != DC_LEFT_ONLY;
}

// Les entrees visees : la selection, sinon la ligne du menu.
static int fc_targets(int *out, int cap) {
    FileList *fl = pane_list(P);
    int n = 0;
    if (!fl->cmp) return 0;
    for (int i = 0; i < fl->count && n < cap; i++) if (fl->entries[i].selected) out[n++] = i;
    if (!n && g_menu_target >= 0 && g_menu_target < fl->count) out[n++] = g_menu_target;
    return n;
}

void foldercmp_sides(int *left, int *right) {
    *left = *right = 0;
    if (!foldercmp_is(P->dir)) return;
    FileList *fl = pane_list(P);
    int *t = (int *)malloc(sizeof(int) * (size_t)(fl->count + 1));
    int n = t ? fc_targets(t, fl->count + 1) : 0;
    for (int k = 0; k < n; k++) { int l, r; fc_present(fl, t[k], &l, &r); *left |= l; *right |= r; }
    free(t);
}

void foldercmp_flags(int *same, int *content) {
    char l[1024], r[1024];
    *same = *content = 0;
    foldercmp_parse(P->dir, l, sizeof(l), r, sizeof(r), content, same);
}

// Recopie d'un cote a l'autre : chaque element part vers le dossier qui le contient de l'autre
// cote -- il existe toujours, puisque la comparaison ne descend que dans les dossiers presents des
// deux cotes. Un lot par dossier d'arrivee ; les conflits passent par la copie ordinaire.
static void fc_copy(int to_right) {
    char l[1024], r[1024];
    if (!foldercmp_parse(P->dir, l, sizeof(l), r, sizeof(r), NULL, NULL)) return;
    FileList *fl = pane_list(P);
    int *t = (int *)malloc(sizeof(int) * (size_t)(fl->count + 1));
    char **src = (char **)calloc((size_t)fl->count + 1, sizeof(char *));
    char **dst = (char **)calloc((size_t)fl->count + 1, sizeof(char *));
    int n = (t && src && dst) ? fc_targets(t, fl->count + 1) : 0, m = 0;
    for (int k = 0; k < n; k++) {
        int pl, pr;
        fc_present(fl, t[k], &pl, &pr);
        if (to_right ? !pl : !pr) continue;
        char a[2100], b[2100];
        snprintf(a, sizeof(a), "%s\\%s", to_right ? l : r, fl->entries[t[k]].name);
        snprintf(b, sizeof(b), "%s\\%s", to_right ? r : l, fl->entries[t[k]].name);
        files_path_up(b);
        src[m] = _strdup(a); dst[m] = _strdup(b);
        if (src[m] && dst[m]) m++;
    }
    int *done = (int *)calloc((size_t)m + 1, sizeof(int));
    const char **batch = (const char **)calloc((size_t)m + 1, sizeof(char *));
    for (int k = 0; done && batch && k < m; k++) {
        if (done[k]) continue;
        int bn = 0;
        for (int j = k; j < m; j++) if (!done[j] && _stricmp(dst[j], dst[k]) == 0) { batch[bn++] = src[j]; done[j] = 1; }
        FopCtx c;
        memset(&c, 0, sizeof(c));
        c.pane = -1;   // la vue de comparaison est relue a la fin (cf. fileops_pump dans main.c)
        snprintf(c.dir, sizeof(c.dir), "%s", dst[k]);
        fileops_copy_move(batch, bn, dst[k], 0, g_hwnd, &c);
    }
    for (int k = 0; k < m; k++) { free(src[k]); free(dst[k]); }
    free(done); free(batch); free(src); free(dst); free(t);
}

static void fc_show(int left) {
    char l[1024], r[1024];
    if (!foldercmp_parse(P->dir, l, sizeof(l), r, sizeof(r), NULL, NULL)) return;
    FileList *fl = pane_list(P);
    int t[1];
    if (fc_targets(t, 1) < 1) return;
    char p[2100];
    snprintf(p, sizeof(p), "%s\\%s", left ? l : r, fl->entries[t[0]].name);
    files_path_up(p);
    snprintf(g_nav_path, sizeof(g_nav_path), "%s", p);
}

// Une bascule relance la comparaison a la place de celle-ci (pas une etape de plus dans l'historique).
static void fc_toggle(int same_flag) {
    char l[1024], r[1024], addr[1024];
    int content, same;
    if (!foldercmp_parse(P->dir, l, sizeof(l), r, sizeof(r), &content, &same)) return;
    if (same_flag) same = !same; else content = !content;
    if (fc_address(addr, sizeof(addr), l, r, content, same)) kick_scan(P, g_active, addr);
}

void foldercmp_action(int act) {
    switch (act) {
        case ACT_CMP_TO_RIGHT:   fc_copy(1); break;
        case ACT_CMP_TO_LEFT:    fc_copy(0); break;
        case ACT_CMP_SHOW_LEFT:  fc_show(1); break;
        case ACT_CMP_SHOW_RIGHT: fc_show(0); break;
        case ACT_CMP_SAME:       fc_toggle(1); break;
        case ACT_CMP_CONTENT:    fc_toggle(0); break;
        default: break;
    }
    g_dirty = 1;
}
