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
#include "field.h"
#include "editfield.h"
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

// ============================== Carte ==============================

int g_fc_open = 0;
static int g_pick = -1;   // cote en cours de choix dans le panneau, -1 = aucun (cf. plus bas)
static char      g_buf[2][1024];
static EditField g_ef[2];
static int       g_focus, g_content;
static StrId     g_err;
static char      g_errarg[300];
static float     g_cx, g_cy, g_cw, g_chh;

void foldercmp_open(const char *left, const char *right, int content) {
    snprintf(g_buf[0], sizeof(g_buf[0]), "%s", left ? left : "");
    snprintf(g_buf[1], sizeof(g_buf[1]), "%s", right ? right : "");
    for (int i = 0; i < 2; i++) { ef_reset(&g_ef[i]); ef_end(&g_ef[i], g_buf[i], 0); }
    g_focus = g_buf[0][0] && !g_buf[1][0] ? 1 : 0;   // le champ a remplir d'abord
    g_content = content;
    g_err = 0;
    g_pick = -1;
    g_fc_open = 1;
    g_dirty = 1;
}

void foldercmp_close(void) { g_fc_open = 0; g_dirty = 1; }

int foldercmp_over(void) {
    return g_fc_open && g_mouse_x >= g_cx && g_mouse_x < g_cx + g_cw && g_mouse_y >= g_cy && g_mouse_y < g_cy + g_chh;
}

// Chemin saisi : sans guillemets ni espaces autour, separateurs Windows, sans '\' final (sauf
// a la racine d'un lecteur).
static void fc_norm(char *p) {
    char *s = p;
    while (*s == ' ' || *s == '"') s++;
    memmove(p, s, strlen(s) + 1);
    size_t l = strlen(p);
    while (l > 0 && (p[l - 1] == ' ' || p[l - 1] == '"')) p[--l] = 0;
    for (char *q = p; *q; q++) if (*q == '/') *q = '\\';
    while (l > 3 && p[l - 1] == '\\') p[--l] = 0;
    if (l == 2 && p[1] == ':') { p[2] = '\\'; p[3] = 0; }
}

static int fc_isdir(const char *p) {
    wchar_t w[1100];
    if (!p[0] || !files_long_wpath(p, w, 1100)) return 0;
    DWORD a = GetFileAttributesW(w);
    if (a == INVALID_FILE_ATTRIBUTES) {   // racine "C:\" : prefixe long sans separateur final
        size_t n = wcslen(w);
        if (n < 1099) { w[n] = L'\\'; w[n + 1] = 0; a = GetFileAttributesW(w); }
    }
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

static void fc_go(void) {
    char l[1024], r[1024], addr[1024];
    snprintf(l, sizeof(l), "%s", g_buf[0]);
    snprintf(r, sizeof(r), "%s", g_buf[1]);
    fc_norm(l); fc_norm(r);
    g_err = 0;
    for (int i = 0; i < 2 && !g_err; i++) {
        const char *p = i ? r : l;
        if (!fc_isdir(p)) { g_err = STR_CMP_BAD; snprintf(g_errarg, sizeof(g_errarg), "%s", p[0] ? p : "?"); g_focus = i; }
    }
    if (!g_err && _stricmp(l, r) == 0) g_err = STR_CMP_TWO;
    if (!g_err && !fc_address(addr, sizeof(addr), l, r, g_content, 0)) g_err = STR_CMP_FAIL;
    if (g_err) { g_dirty = 1; return; }
    snprintf(g_nav_path, sizeof(g_nav_path), "%s", addr);   // navigation differee : dans le panneau actif
    foldercmp_close();
}

// ---------------------------------------------------------------- choisir dans le panneau
// "Parcourir..." : la carte s'efface et le PANNEAU ACTIF devient le selecteur. On y navigue comme
// d'habitude (barre laterale, favoris, recents, fil d'Ariane) ; un bandeau, entre l'en-tete de
// colonnes et la liste, dit pour quel cote on choisit et porte "Choisir ce dossier". Annuler (ou
// Echap) ramene le panneau ou il etait et rend la carte telle quelle.
static char  g_pick_orig[1024];        // dossier du panneau avant le choix
static float g_px, g_py, g_pw, g_ph;   // bandeau de la derniere image (survol)

int foldercmp_picking(void) { return g_pick >= 0; }
float foldercmp_pick_h(void) { return g_pick >= 0 ? 44.0f * g_dpi_scale : 0.0f; }
int foldercmp_pick_over(void) {
    return g_pick >= 0 && g_mouse_x >= g_px && g_mouse_x < g_px + g_pw && g_mouse_y >= g_py && g_mouse_y < g_py + g_ph;
}

// Un vrai dossier du disque (ni vue, ni interieur d'archive).
static int fc_real(const char *d) {
    char zp[1024], zi[1024];
    return d[0] && !(d[0] == ':' && d[1] == ':') && !zip_split_path(d, zp, sizeof(zp), zi, sizeof(zi));
}

static void fc_pick_start(int side) {
    g_pick = side;
    snprintf(g_pick_orig, sizeof(g_pick_orig), "%s", P->dir);
    g_fc_open = 0;
    // Le panneau part du dossier deja saisi, s'il existe.
    char cur[1024];
    snprintf(cur, sizeof(cur), "%s", g_buf[side]);
    fc_norm(cur);
    if (fc_isdir(cur) && _stricmp(cur, P->dir) != 0) snprintf(g_nav_path, sizeof(g_nav_path), "%s", cur);
    g_dirty = 1;
}

static void fc_pick_end(int take) {
    if (g_pick < 0) return;
    if (take) {
        snprintf(g_buf[g_pick], sizeof(g_buf[g_pick]), "%s", P->dir);
        ef_reset(&g_ef[g_pick]); ef_end(&g_ef[g_pick], g_buf[g_pick], 0);
        g_focus = g_pick;
        g_err = 0;
    } else if (g_pick_orig[0] && _stricmp(g_pick_orig, P->dir) != 0) {
        snprintf(g_nav_path, sizeof(g_nav_path), "%s", g_pick_orig);   // on revient ou on etait
    }
    g_pick = -1;
    g_fc_open = 1;
    g_dirty = 1;
}

int foldercmp_pick_draw(const Theme *th, float x, float y, float w, int sw, int sh) {
    if (g_pick < 0) return 0;
    int cnt = 0;
    float s = g_dpi_scale, h = foldercmp_pick_h(), lh = g_font.line_height, bh = 28.0f * s, pad = 10.0f * s;
    g_px = x; g_py = y; g_pw = w; g_ph = h;
    Color wash = th->accent; wash.a = 0.16f;
    cnt += push_rect(&g_frame_arena, x, y, w, h, COL(th->panel), 0, 0, 0, (float)sw, (float)sh);
    cnt += push_rect(&g_frame_arena, x, y + 2.0f * s, w, h - 4.0f * s, COL(wash), 6.0f * s, 0, 0, (float)sw, (float)sh);
    int ok = fc_real(P->dir) && !P->is_thispc;
    // Boutons a droite : Choisir ce dossier, Annuler.
    const char *go = tr(STR_CMP_PICK), *no = tr(STR_ZIP_CANCEL);
    float gw = font_text_width(&g_font, go) + 28.0f * s, nw = font_text_width(&g_font, no) + 28.0f * s;
    float by = y + (h - bh) * 0.5f, gx = x + w - pad - gw, nx = gx - 8.0f * s - nw;
    int r = button_text(&g_frame_arena, &g_font, th, &BTN_PRIMARY, gx, by, gw, bh, go, ok ? 0 : BTN_DISABLED, 1.0f,
                        x, y, w, h, &cnt, 0);
    if (ok && (r & BTN_CLICKED)) { fc_pick_end(1); return cnt; }
    if (button_text(&g_frame_arena, &g_font, th, &BTN_SECONDARY, nx, by, nw, bh, no, 0, 1.0f, x, y, w, h, &cnt, 0) & BTN_CLICKED) {
        fc_pick_end(0); return cnt;
    }
    // "Dossier de droite : sauvegarde" (le dossier ou l'on est).
    char nm[300], msg[400], cut[400];
    fc_side_name(ok ? P->dir : "?", nm, sizeof(nm));
    snprintf(msg, sizeof(msg), tr(g_pick ? STR_CMP_PICK_RIGHT : STR_CMP_PICK_LEFT), ok ? nm : "\xE2\x80\x94");
    text_ellide(&g_font, cut, (int)sizeof(cut), msg, nx - x - 2.0f * pad);
    cnt += font_emit_text(&g_frame_arena, &g_font, cut, x + pad + 4.0f * s, y + (h - lh) * 0.5f,
                          COL(th->text), x, y, nx - x - pad, h);
    if (foldercmp_pick_over() && g_click) g_click = 0;   // un clic sur le bandeau ne touche pas la liste
    return cnt;
}

int foldercmp_key(unsigned vk, int ctrl, int shift, HWND hwnd) {
    (void)hwnd;
    if (g_pick >= 0 && vk == VK_ESCAPE) { fc_pick_end(0); return 1; }   // le reste va au panneau
    if (!g_fc_open) return 0;
    EditField *e = &g_ef[g_focus];
    char *b = g_buf[g_focus];
    switch (vk) {
        case VK_ESCAPE: foldercmp_close(); break;
        case VK_RETURN: fc_go(); break;
        case VK_TAB:    g_focus ^= 1; break;
        case VK_UP:     g_focus = 0; break;
        case VK_DOWN:   g_focus = 1; break;
        case VK_LEFT:   ef_left(e, b, ctrl, shift); break;
        case VK_RIGHT:  ef_right(e, b, ctrl, shift); break;
        case VK_HOME:   ef_home(e, shift); break;
        case VK_END:    ef_end(e, b, shift); break;
        case VK_DELETE: ef_delete(e, b); g_err = 0; break;
        case 'A':       if (ctrl) ef_select_all(e, b); break;
        case 'V':
            if (ctrl) {
                char t[1024];
                if (fileops_paste_text(t, sizeof(t))) {
                    for (char *q = t; *q; q++) if (*q == '\r' || *q == '\n') *q = 0;   // une ligne
                    ef_insert_text(e, b, (int)sizeof(g_buf[0]), t);
                    g_err = 0;
                }
            }
            break;
        default: break;
    }
    g_dirty = 1;
    return 1;   // carte modale : tout le clavier lui revient
}

int foldercmp_char(unsigned cp) {
    if (!g_fc_open) return 0;
    if (cp == '\b') { ef_backspace(&g_ef[g_focus], g_buf[g_focus]); g_err = 0; }
    else if (cp >= 32 && cp != 127 && (cp < 0xD800 || cp > 0xDFFF)) {
        ef_insert_cp(&g_ef[g_focus], g_buf[g_focus], (int)sizeof(g_buf[0]), cp);
        g_err = 0;
    }
    g_dirty = 1;
    return 1;
}

static int fc_button(const Theme *th, const ButtonStyle *st, float rx, float y, float bh, const char *txt,
                     float clw, float clh, int *cnt, float *out_w) {
    float bw = font_text_width(&g_font, txt) + 28.0f * g_dpi_scale;
    if (bw < 96.0f * g_dpi_scale) bw = 96.0f * g_dpi_scale;
    *out_w = bw;
    return button_text(&g_frame_arena, &g_font, th, st, rx - bw, y, bw, bh, txt, 0, 1.0f, 0, 0, clw, clh, cnt, 0);
}

int foldercmp_draw(const Theme *th, int w, int h) {
    if (!g_fc_open) return 0;
    int cnt = 0;
    float s = g_dpi_scale, pad = 18.0f * s, lh = g_font.line_height;
    float fh = UI_H_FIELD * s, bh = 28.0f * s, gap = 10.0f * s;
    float cw = 620.0f * s;
    if (cw > (float)w - 32.0f * s) cw = (float)w - 32.0f * s;
    float chh = pad + lh + 14.0f * s + 2.0f * (lh + 4.0f * s + fh + gap) + bh + 4.0f * s + lh + 14.0f * s + bh + pad;
    float cx = (float)(int)(((float)w - cw) * 0.5f), cy = (float)(int)(((float)h - chh) * 0.38f);
    g_cx = cx; g_cy = cy; g_cw = cw; g_chh = chh;
    cnt += push_card(&g_frame_arena, th, &CARD_DIALOG, cx, cy, cw, chh, th->menu_bg, 1.0f, 0, 0, (float)w, (float)h);

    // Titre, fermer.
    float y = cy + pad;
    cnt += font_emit_text(&g_frame_arena, &g_font, tr(STR_CMP_TITLE), cx + pad, y, COL(th->text), cx, cy, cw, chh);
    float cb = 28.0f * s;
    if (button_icon(&g_frame_arena, &g_font, th, &BTN_CARD_CLOSE, cx + cw - pad + 4.0f * s - cb, y - 6.0f * s, cb, cb,
                    ICON_WIN_CLOSE, 13.0f * s, 0, 1.0f, cx, cy, cw, chh, &cnt, 0) & BTN_CLICKED) {
        foldercmp_close(); return cnt;
    }
    y += lh + 14.0f * s;

    // Les deux champs, chacun avec "Parcourir...".
    const char *browse = tr(STR_CMP_BROWSE);
    float brw = font_text_width(&g_font, browse) + 28.0f * s;
    float fx = cx + pad, fw = cw - 2.0f * pad - brw - 8.0f * s, tpad = UI_FIELD_PAD_X * s;
    for (int i = 0; i < 2; i++) {
        cnt += font_emit_text(&g_frame_arena, &g_font, tr(i ? STR_CMP_RIGHT : STR_CMP_LEFT), fx, y,
                              COL(th->text_dim), cx, cy, cw, chh);
        y += lh + 4.0f * s;
        int foc = g_focus == i;
        field_frame(&g_frame_arena, th, fx, y, fw, fh, foc, 1.0f, cx, cy, cw, chh, &cnt);
        if (foc) ui_modal_field(fx, y, fw, fh);
        field_text(&g_frame_arena, &g_font, th, &g_ef[i], g_buf[i], NULL, fx + tpad, y, fw - 2.0f * tpad, fh,
                   foc ? FIELD_FOCUS : 0, 1.0f, cx, cy, cw, chh, &cnt);
        if ((g_click || g_dblclick) && g_mouse_x >= fx && g_mouse_x < fx + fw && g_mouse_y >= y && g_mouse_y < y + fh) {
            g_focus = i;
            float relx = (float)g_mouse_x - (fx + tpad);
            if (g_dblclick) ef_click_word(&g_ef[i], &g_font, g_buf[i], relx);
            else            ef_click(&g_ef[i], &g_font, g_buf[i], relx);
            g_click = g_dblclick = 0;
            g_dirty = 1;
        }
        if (button_text(&g_frame_arena, &g_font, th, &BTN_SECONDARY, fx + fw + 8.0f * s, y + (fh - bh) * 0.5f, brw, bh,
                        browse, 0, 1.0f, cx, cy, cw, chh, &cnt, 0) & BTN_CLICKED) {
            fc_pick_start(i);   // le panneau devient le selecteur
            return cnt;
        }
        y += fh + gap;
    }

    // Verifier le contenu.
    {
        float bs = 16.0f * s, by = y + (bh - bs) * 0.5f;
        const char *lbl = tr(STR_CMP_CONTENT);
        float lw = font_text_width(&g_font, lbl);
        cnt += push_checkbox(&g_font, fx, by, bs, g_content, th, cx, cy, cw, chh);
        cnt += font_emit_text(&g_frame_arena, &g_font, lbl, fx + bs + 8.0f * s, y + (bh - lh) * 0.5f,
                              COL(th->text), cx, cy, cw, chh);
        int hov = g_mouse_x >= fx && g_mouse_x < fx + bs + 8.0f * s + lw && g_mouse_y >= y && g_mouse_y < y + bh;
        if (hov) g_hover_link = 1;
        if (hov && g_click) { g_content = !g_content; g_click = 0; g_dirty = 1; }
        y += bh + 4.0f * s;
    }

    // Motif d'un refus.
    if (g_err) {
        char msg[600];
        if (g_err == STR_CMP_BAD) snprintf(msg, sizeof(msg), tr(STR_CMP_BAD), g_errarg);
        else snprintf(msg, sizeof(msg), "%s", tr(g_err));
        cnt += font_emit_text(&g_frame_arena, &g_font, msg, fx, y, COL(foldercmp_tone(3, th->text)), cx, cy, cw - pad, chh);
    }
    y += lh + 14.0f * s;

    // Comparer / Annuler.
    float bw = 0.0f, rx = cx + cw - pad;
    if (fc_button(th, &BTN_PRIMARY, rx, y, bh, tr(STR_CMP_GO), cx + cw, cy + chh, &cnt, &bw) & BTN_CLICKED) fc_go();
    rx -= bw + 8.0f * s;
    if (g_fc_open && (fc_button(th, &BTN_SECONDARY, rx, y, bh, tr(STR_ZIP_CANCEL), cx + cw, cy + chh, &cnt, &bw) & BTN_CLICKED))
        foldercmp_close();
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
        case ACT_CMP_NEW: {
            char l[1024], r[1024];
            int content = 0, same = 0;
            if (foldercmp_parse(P->dir, l, sizeof(l), r, sizeof(r), &content, &same)) foldercmp_open(l, r, content);
            break;
        }
        default: break;
    }
    g_dirty = 1;
}
