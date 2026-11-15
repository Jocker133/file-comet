// app/zipops.c -- ecrire dans les archives (.zip, .tar, .tar.gz) depuis l'interface. Cf. zipops.h.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "zipops.h"
#include "app.h"
#include "ui_state.h"   // g_rename_pending*, etat de frame (souris, clic, arenes, police)
#include "zipfmt.h"
#include "zipwrite.h"
#include "fileops.h"
#include "files.h"      // files_path_join
#include "undo.h"
#include "i18n.h"
#include "ui.h"         // push_rect (barre d'avancement)
#include "widgets.h"    // push_card, button_text, push_checkbox, name_ellide, focus_*
#include "dragdrop.h"   // dragdrop_progress : la carte montre aussi un collage de fichiers virtuels
#include "foldercmp.h"  // foldercmp_tray_h : l'encart de comparaison occupe deja le bas
#include "mtp.h"        // copie depuis un telephone : meme carte d'avancement

int zipops_split(const char *path, char *zp, int zcap, char *inner, int icap) {
    if (!path || !path[0] || path[0] == ':') return 0;
    return zip_split_path(path, zp, zcap, inner, icap);
}

int zipops_item(const char *path, char *zp, int zcap, char *inner, int icap) {
    return zipops_split(path, zp, zcap, inner, icap) && inner[0];
}

int zipops_inside(const char *dir, const char *zip) {
    size_t l = strlen(zip);
    return _strnicmp(dir, zip, l) == 0 && (dir[l] == 0 || dir[l] == '\\');
}

static const char *leaf_of(const char *p) {
    const char *l = p;
    for (const char *q = p; *q; q++) if ((*q == '\\' || *q == '/') && q[1]) l = q + 1;
    return l;
}

int zipops_readonly(const char *path, int say) {
    char zp[1024], in[1024];
    if (!zipops_split(path, zp, sizeof(zp), in, sizeof(in)) || zip_archive_writable(zp)) return 0;
    if (say) app_toast(tr(STR_ARC_READONLY), leaf_of(zp));
    return 1;
}

static void inner_join(char *out, size_t cap, const char *dir, const char *name) {
    if (dir[0]) snprintf(out, cap, "%s/%s", dir, name);
    else        snprintf(out, cap, "%s", name);
}

// Noms deja dans l'archive : un element existe s'il est nomme tel quel, ou s'il est le dossier
// (explicite ou seulement deduit) d'un autre nom. Insensible a la casse, comme la navigation.
typedef struct { FopStrs v; } ZNames;

static void znames_load(const char *zip, ZNames *zn) {
    memset(zn, 0, sizeof(*zn));
    ZipArchive za;
    if (!zip_open(zip, &za)) return;
    for (int i = 0; i < za.count; i++) fileops_strs_add(&zn->v, za.entries[i].name);
    zip_close(&za);
}

static int znames_has(const ZNames *zn, const char *inner) {
    size_t il = strlen(inner);
    for (int i = 0; i < zn->v.n; i++) {
        const char *nm = zn->v.v[i];
        if (nm && _strnicmp(nm, inner, il) == 0 && (nm[il] == 0 || nm[il] == '/')) return 1;
    }
    return 0;
}

static void znames_free(ZNames *zn) {
    for (int i = 0; i < zn->v.n; i++) free(zn->v.v[i]);
    free(zn->v.v);
    memset(zn, 0, sizeof(*zn));
}

static const char *zerr_text(int err) {
    switch (err) {
        case ZW_ERR_SRC:     return tr(STR_ZIP_ERR_SRC);
        case ZW_ERR_WRITE:   return tr(STR_ZIP_ERR_WRITE);
        case ZW_ERR_BIG:     return tr(STR_ZIP_ERR_BIG);
        case ZW_ERR_REPLACE: return tr(STR_ZIP_ERR_REPLACE);
        case ZW_ERR_MEM:     return tr(STR_ZIP_ERR_MEM);
        default:             return tr(STR_ZIP_ERR_WRITE);
    }
}

// Raison d'un echec, avec l'element en cause quand le message en a la place.
static void zerr_why(const FopZip *z, char *why, size_t cap) {
    const char *who = z->errpath[0] ? leaf_of(z->errpath) : "?";
    if      (z->err == ZW_ERR_READ)        snprintf(why, cap, tr(STR_ZIP_ERR_READ), who);
    else if (z->err == ZW_ERR_CORRUPT)     snprintf(why, cap, tr(STR_ZIP_ERR_CORRUPT), who);
    else if (z->err == ZW_ERR_UNSUPPORTED) snprintf(why, cap, tr(STR_ZIP_ERR_UNSUP), who);
    else if (z->err == ZW_ERR_SRC && z->extract && z->errpath[0]) snprintf(why, cap, tr(STR_ZIP_ERR_GONE), who);
    else snprintf(why, cap, "%s", zerr_text(z->err));
}

static void submit(FopZip *z) {
    FopCtx c;
    memset(&c, 0, sizeof(c));
    c.pane = g_active;
    snprintf(c.dir, sizeof(c.dir), "%s", P->dir);
    fileops_zip(z, g_hwnd, &c);
}

// "Compresser en zip" des elements qui sont DEJA dans une archive (resultats de recherche) : la
// nouvelle archive n'aurait pas de dossier sur disque ou naitre. On le DIT.
static int any_virtual(const char *const *paths, int n) {
    char zp[1024], in[1024];
    for (int i = 0; i < n; i++) if (zipops_item(paths[i], zp, sizeof(zp), in, sizeof(in))) return 1;
    return 0;
}

// ============================== Ajout (et sa carte de conflit) ==============================

enum { ZC_ADD = 0, ZC_REPLACE, ZC_KEEP, ZC_SKIP };

// `in` est-il `dir` ou dedans ? (chemins internes, casse ignoree comme la navigation)
static int inner_under(const char *in, const char *dir) {
    size_t l = strlen(dir);
    return _strnicmp(in, dir, l) == 0 && (in[l] == 0 || in[l] == '/');
}

// L'element `in` de l'archive ouverte est-il un dossier (explicite ou deduit des chemins) ?
static int za_isdir(const ZipArchive *za, const char *in) {
    size_t l = strlen(in);
    for (int i = 0; i < za->count; i++) {
        const char *nm = za->entries[i].name;
        if (_strnicmp(nm, in, l) != 0) continue;
        if (nm[l] == '/' || (nm[l] == 0 && za->entries[i].is_dir)) return 1;
    }
    return 0;
}

int g_zc_open;
static struct {
    char    zip[1024], inner[1024];
    int     extract;        // 0 = ajout dans l'archive ; 1 = extraction vers `dest`
    char    dest[1024];     // extraction : dossier d'arrivee (sur disque)
    char    xzip[1024];     // ajout : archive d'ou viennent les sources VIRTUELLES ("" = aucune)
    int     xro;            // ... en lecture seule : un deplacement en sort une copie
    int     move;
    FopStrs src;
    unsigned char *sdir;    // ajout : la source i est-elle un dossier (avertissement de la carte)
    char    tmpdir[1024];   // ajout : sources temporaires, a effacer si le travail ne part pas
    int    *act;        // decision par source
    int    *conf;       // indices des sources en conflit
    int     nconf, cur;
    int     all;        // "pareil pour les suivants"
    ZNames  names;
    float   x, y, w, h; // geometrie de la carte (survol)
} g_zc;

static void zc_reset(void) {
    for (int i = 0; i < g_zc.src.n; i++) free(g_zc.src.v[i]);
    free(g_zc.src.v);
    free(g_zc.act); free(g_zc.conf); free(g_zc.sdir);
    znames_free(&g_zc.names);
    if (g_zc.tmpdir[0]) fileops_tree_drop(g_zc.tmpdir);   // annule ou rien a ajouter : plus d'usage
    memset(&g_zc, 0, sizeof(g_zc));
    g_zc_open = 0;
    focus_set(0);
}

static void zx_finish(void);

// Toutes les decisions sont prises : le travail part.
static void zc_finish(void) {
    if (g_zc.extract) { zx_finish(); return; }
    FopZip *z = fileops_zip_new();
    int nadd = 0;
    if (z) {
        snprintf(z->zip, sizeof(z->zip), "%s", g_zc.zip);
        snprintf(z->xzip, sizeof(z->xzip), "%s", g_zc.xzip);
        int same = g_zc.xzip[0] && _stricmp(g_zc.xzip, g_zc.zip) == 0;
        for (int i = 0; i < g_zc.src.n; i++) {
            if (g_zc.act[i] == ZC_SKIP) continue;
            const char *src = g_zc.src.v[i];
            char dest[1200], nm[768], sz[1024], si[1024];
            int virt = zipops_item(src, sz, sizeof(sz), si, sizeof(si));
            snprintf(nm, sizeof(nm), "%s", leaf_of(src));
            inner_join(dest, sizeof(dest), g_zc.inner, nm);
            // Remplacer le dossier qui CONTIENT la source (meme archive) l'effacerait avec : on
            // garde les deux.
            int act = g_zc.act[i];
            if (act == ZC_REPLACE && virt && same && inner_under(si, dest)) act = ZC_KEEP;
            if (act == ZC_REPLACE) fileops_strs_add(&z->del, dest);
            else if (znames_has(&g_zc.names, dest)) {
                // Garder les deux -- ou deux sources de meme nom dans le meme lot : le meme nom
                // que les copies sur disque ("x - Copie (2).txt").
                for (int k = 1; k < 1000; k++) {
                    fileops_copy_name(nm, sizeof(nm), leaf_of(src), k);
                    inner_join(dest, sizeof(dest), g_zc.inner, nm);
                    if (!znames_has(&g_zc.names, dest)) break;
                }
            }
            fileops_strs_add(&g_zc.names.v, dest);   // deux sources de meme nom ne visent pas la meme cible
            if (virt && same && g_zc.move) {
                // Deplacer DANS la meme archive : un renommage (le contenu suit), rien a recopier.
                fileops_strs_add(&z->ren_from, si);
                fileops_strs_add(&z->ren_to, dest);
            } else if (virt) {
                // D'archive a archive (ou copie dans la meme) : donnees recopiees brutes.
                fileops_strs_add(&z->x_from, si);
                fileops_strs_add(&z->x_to, dest);
                if (g_zc.move && !g_zc.xro) z->xmove = 1;
            } else {
                fileops_strs_add(&z->add_src, src);
                fileops_strs_add(&z->add_dest, dest);
                if (g_zc.move) fileops_strs_add(&z->move_src, src);
            }
            nadd++;
        }
    }
    if (z && nadd) {
        // Les sources temporaires partent avec le travail : le worker les effacera apres.
        snprintf(z->drop_tmp, sizeof(z->drop_tmp), "%s", g_zc.tmpdir);
        g_zc.tmpdir[0] = 0;
        submit(z);   // au-dela d'une seconde, la carte d'avancement le dira
    }
    else fileops_zip_free(z);
    zc_reset();
}

// Decision sur le conflit courant (et, si demande, sur tous les suivants).
static void zc_choose(int act) {
    if (g_zc.cur >= g_zc.nconf) return;
    int last = g_zc.all ? g_zc.nconf : g_zc.cur + 1;
    for (int k = g_zc.cur; k < last; k++) g_zc.act[g_zc.conf[k]] = act;
    g_zc.cur = last;
    g_zc.all = 0;
    g_dirty = 1;
    if (g_zc.cur >= g_zc.nconf) zc_finish();
}

static int zc_add(const char *dest_dir, const char *const *srcs, int n, int move, const char *tmpdir);

int zipops_add(const char *dest_dir, const char *const *srcs, int n, int move) {
    return zc_add(dest_dir, srcs, n, move, NULL);
}

int zipops_add_staged(const char *dest_dir, const char *const *srcs, int n, const char *tmpdir) {
    if (!zc_add(dest_dir, srcs, n, 0, tmpdir)) { fileops_tree_drop(tmpdir); return 0; }
    return 1;
}

static int zc_add(const char *dest_dir, const char *const *srcs, int n, int move, const char *tmpdir) {
    char zp[1024], inner[1024], sz[1024], si[1024];
    if (n <= 0 || !zipops_split(dest_dir, zp, sizeof(zp), inner, sizeof(inner))) return 0;
    if (g_zc_open) zc_reset();
    if (tmpdir) snprintf(g_zc.tmpdir, sizeof(g_zc.tmpdir), "%s", tmpdir);
    if (zipops_readonly(zp, 1)) { zc_reset(); return 1; }   // les sources temporaires partent avec
    snprintf(g_zc.zip, sizeof(g_zc.zip), "%s", zp);
    snprintf(g_zc.inner, sizeof(g_zc.inner), "%s", inner);
    g_zc.move = move;
    // Des elements d'archive viennent d'UNE archive par lot (celle du premier) : ceux d'une autre
    // sont ecartes, et on le dit.
    int other = 0;
    for (int i = 0; i < n; i++) {
        if (zipops_item(srcs[i], sz, sizeof(sz), si, sizeof(si))) {
            if (!g_zc.xzip[0]) snprintf(g_zc.xzip, sizeof(g_zc.xzip), "%s", sz);
            else if (_stricmp(sz, g_zc.xzip) != 0) { other++; continue; }
            if (_stricmp(sz, zp) == 0 && inner_under(inner, si)) continue;   // un dossier dans lui-meme : non
            fileops_strs_add(&g_zc.src, srcs[i]);
        } else if (_stricmp(srcs[i], zp) != 0) fileops_strs_add(&g_zc.src, srcs[i]);   // l'archive dans elle-meme : non
    }
    if (other) app_toast(tr(STR_ZIP_MULTI), other, leaf_of(g_zc.xzip));
    if (move && g_zc.xzip[0] && zipops_readonly(g_zc.xzip, 0)) {
        // Rien ne peut quitter une archive en lecture seule : ses elements sont COPIES (les
        // fichiers du disque du meme lot, eux, se deplacent toujours).
        app_toast(tr(STR_ARC_MOVE_COPY), leaf_of(g_zc.xzip));
        g_zc.xro = 1;
    }
    g_zc.act = (int *)calloc((size_t)g_zc.src.n + 1, sizeof(int));
    g_zc.conf = (int *)calloc((size_t)g_zc.src.n + 1, sizeof(int));
    g_zc.sdir = (unsigned char *)calloc((size_t)g_zc.src.n + 1, 1);
    if (!g_zc.act || !g_zc.conf || !g_zc.sdir || !g_zc.src.n) { zc_reset(); return 1; }
    znames_load(zp, &g_zc.names);
    ZipArchive xa;
    int xopen = g_zc.xzip[0] && zip_open(g_zc.xzip, &xa);
    for (int i = 0; i < g_zc.src.n; i++) {
        const char *src = g_zc.src.v[i];
        char dest[1200];
        inner_join(dest, sizeof(dest), inner, leaf_of(src));
        int virt = zipops_item(src, sz, sizeof(sz), si, sizeof(si));
        if (virt) g_zc.sdir[i] = (unsigned char)(xopen && za_isdir(&xa, si));
        else {
            wchar_t w[1100];
            DWORD at = MultiByteToWideChar(CP_UTF8, 0, src, -1, w, 1100) > 0 ? GetFileAttributesW(w) : INVALID_FILE_ATTRIBUTES;
            g_zc.sdir[i] = (unsigned char)(at != INVALID_FILE_ATTRIBUTES && (at & FILE_ATTRIBUTE_DIRECTORY));
        }
        // Sur lui-meme (meme archive, meme dossier) : une copie prend un nom de copie sans rien
        // demander, comme un collage sur disque ; un deplacement n'a rien a faire.
        if (virt && _stricmp(sz, zp) == 0 && _stricmp(si, dest) == 0) { g_zc.act[i] = move ? ZC_SKIP : ZC_KEEP; continue; }
        if (znames_has(&g_zc.names, dest)) g_zc.conf[g_zc.nconf++] = i;
    }
    if (xopen) zip_close(&xa);
    if (!g_zc.nconf) { zc_finish(); return 1; }
    g_zc_open = 1;
    focus_set(0x7A01);   // "Remplacer" : Entree confirme, comme un clic
    g_dirty = 1;
    return 1;
}

void zipops_card_close(void) { zc_reset(); g_dirty = 1; }

int zipops_card_over(void) {
    return g_zc_open && g_mouse_x >= g_zc.x && g_mouse_x < g_zc.x + g_zc.w &&
           g_mouse_y >= g_zc.y && g_mouse_y < g_zc.y + g_zc.h;
}

int zipops_card_key(unsigned vk) {
    if (!g_zc_open) return 0;
    if (vk == VK_ESCAPE) zipops_card_close();
    else if (vk == VK_TAB) focus_key_tab((GetKeyState(VK_SHIFT) & 0x8000) != 0);
    else if (vk == VK_RETURN || vk == VK_SPACE) focus_key_activate();
    g_dirty = 1;
    return 1;
}

static float zc_button(const Theme *th, const ButtonStyle *st, float rx, float y, float bh, const char *txt,
                       int w, int h, int *cnt, FocusId id, int *res) {
    float bw = font_text_width(&g_font, txt) + 28.0f * g_dpi_scale;
    if (bw < 90.0f * g_dpi_scale) bw = 90.0f * g_dpi_scale;
    *res = button_text(&g_frame_arena, &g_font, th, st, rx - bw, y, bw, bh, txt, 0, 1.0f,
                       0, 0, (float)w, (float)h, cnt, id);
    return bw;
}

int zipops_card_draw(const Theme *th, int w, int h) {
    if (!g_zc_open || g_zc.cur >= g_zc.nconf) return 0;
    int cnt = 0;
    float s = g_dpi_scale, pad = 16.0f * s, bh = 32.0f * s, lh = g_font.line_height;
    int idx = g_zc.conf[g_zc.cur], left = g_zc.nconf - g_zc.cur - 1;
    const char *src = g_zc.src.v[idx];
    // Remplacer un DOSSIER emporte tout ce qu'il contient : ca se dit avant de cliquer. Le
    // dossier en question est celui qui serait REMPLACE : dans l'archive pour un ajout (on le
    // sait par la source, de meme nature), sur le disque pour une extraction.
    int is_dir = 0;
    if (!g_zc.extract) is_dir = g_zc.sdir && g_zc.sdir[idx];
    else {
        char probe[1200];
        files_path_join(probe, sizeof(probe), g_zc.dest, leaf_of(src));
        wchar_t wsrc[1200];
        if (MultiByteToWideChar(CP_UTF8, 0, probe, -1, wsrc, 1200) > 0) {
            DWORD at = GetFileAttributesW(wsrc);
            is_dir = at != INVALID_FILE_ATTRIBUTES && (at & FILE_ATTRIBUTE_DIRECTORY);
        }
    }
    float cw = 520.0f * s;
    if (cw > (float)w - 32.0f * s) cw = (float)w - 32.0f * s;
    float chh = pad + lh + (is_dir ? 6.0f * s + lh : 0.0f) + (left > 0 ? 14.0f * s + lh : 0.0f) + 18.0f * s + bh + pad;
    float cx = (float)(int)(((float)w - cw) * 0.5f), cy = (float)(int)(((float)h - chh) * 0.42f);
    g_zc.x = cx; g_zc.y = cy; g_zc.w = cw; g_zc.h = chh;
    cnt += push_card(&g_frame_arena, th, &CARD_POPUP, cx, cy, cw, chh, th->menu_bg, 1.0f, 0, 0, (float)w, (float)h);

    char nm[300], line[600];
    name_ellide(nm, sizeof(nm), leaf_of(src), cw * 0.6f);
    snprintf(line, sizeof(line), tr(g_zc.extract ? STR_ZIPX_CONFLICT : STR_ZIP_CONFLICT), nm);
    float ty = cy + pad;
    cnt += font_emit_text(&g_frame_arena, &g_font, line, cx + pad, ty, COL(th->text), cx, cy, cw, chh);
    ty += lh;
    if (is_dir) {
        ty += 6.0f * s;
        cnt += font_emit_text(&g_frame_arena, &g_font, tr(STR_ZIP_CONFLICT_DIR), cx + pad, ty, COL(th->text_dim), cx, cy, cw, chh);
        ty += lh;
    }
    if (left > 0) {
        // "Pareil pour les suivants" : la case ET son libelle se cliquent.
        ty += 14.0f * s;
        float cb = 16.0f * s;
        char lbl[160];
        snprintf(lbl, sizeof(lbl), tr(STR_ZIP_ALL), left);
        float rw = cb + 8.0f * s + font_text_width(&g_font, lbl);
        int over = g_mouse_x >= cx + pad && g_mouse_x < cx + pad + rw && g_mouse_y >= ty && g_mouse_y < ty + lh;
        if (over) g_hover_link = 1;
        if (over && g_click) { g_zc.all = !g_zc.all; g_click = 0; g_dirty = 1; }
        cnt += push_checkbox(&g_font, cx + pad, ty + (lh - cb) * 0.5f, cb, g_zc.all, th, cx, cy, cw, chh);
        cnt += font_emit_text(&g_frame_arena, &g_font, lbl, cx + pad + cb + 8.0f * s, ty, COL(th->text), cx, cy, cw, chh);
        ty += lh;
    }
    float by = cy + chh - pad - bh, bx = cx + cw - pad, gap = 8.0f * s;
    int rr, rk, rs, rc;
    bx -= zc_button(th, &BTN_PRIMARY,   bx, by, bh, tr(STR_ZIP_REPLACE),  w, h, &cnt, 0x7A01, &rr) + gap;
    bx -= zc_button(th, &BTN_SECONDARY, bx, by, bh, tr(STR_ZIP_KEEPBOTH), w, h, &cnt, 0x7A02, &rk) + gap;
    bx -= zc_button(th, &BTN_SECONDARY, bx, by, bh, tr(STR_ZIP_SKIP),     w, h, &cnt, 0x7A03, &rs) + gap;
    float cbw = font_text_width(&g_font, tr(STR_ZIP_CANCEL)) + 28.0f * s;
    if (cbw < 90.0f * s) cbw = 90.0f * s;
    zc_button(th, &BTN_SECONDARY, cx + pad + cbw, by, bh, tr(STR_ZIP_CANCEL), w, h, &cnt, 0x7A04, &rc);
    if ((rr | rk | rs | rc) & BTN_HOVERED) g_hover_link = 1;
    if (rr & BTN_CLICKED)      zc_choose(ZC_REPLACE);
    else if (rk & BTN_CLICKED) zc_choose(ZC_KEEP);
    else if (rs & BTN_CLICKED) zc_choose(ZC_SKIP);
    else if (rc & BTN_CLICKED) zipops_card_close();
    // Un clic restant tombe dans la carte hors de tout element : il s'arrete ici.
    if ((g_click || g_dblclick) && g_mouse_x >= cx && g_mouse_x < cx + cw && g_mouse_y >= cy && g_mouse_y < cy + chh)
        g_click = g_dblclick = 0;
    return cnt;
}

// ============================== Extraction ==============================

// Les decisions sont prises : noms d'arrivee, elements a remplacer, et le travail part.
static void zx_finish(void) {
    FopZip *z = fileops_zip_new();
    int nx = 0;
    ZNames used;
    memset(&used, 0, sizeof(used));
    if (z) {
        snprintf(z->zip, sizeof(z->zip), "%s", g_zc.zip);
        z->extract = 1;
        for (int i = 0; i < g_zc.src.n; i++) {
            if (g_zc.act[i] == ZC_SKIP) continue;
            char zp[1024], inner[1024], nm[768], dest[1200];
            if (!zipops_item(g_zc.src.v[i], zp, sizeof(zp), inner, sizeof(inner))) continue;
            snprintf(nm, sizeof(nm), "%s", leaf_of(inner));
            files_path_join(dest, sizeof(dest), g_zc.dest, nm);
            // Deux elements de meme nom dans le lot ne visent jamais la meme arrivee : le second
            // prend un nom de copie, meme si l'on a choisi de remplacer.
            int taken = znames_has(&used, nm);
            if (g_zc.act[i] == ZC_REPLACE && !taken) fileops_strs_add(&z->ex_replace, dest);
            else if (taken || fileops_exists(dest)) {
                for (int k = 1; k < 1000; k++) {
                    fileops_copy_name(nm, sizeof(nm), leaf_of(inner), k);
                    files_path_join(dest, sizeof(dest), g_zc.dest, nm);
                    if (!fileops_exists(dest) && !znames_has(&used, nm)) break;
                }
            }
            fileops_strs_add(&used.v, nm);
            fileops_strs_add(&z->ex_src, inner);
            fileops_strs_add(&z->ex_dest, dest);
            if (g_zc.move) fileops_strs_add(&z->del, inner);
            nx++;
        }
    }
    znames_free(&used);
    if (z && nx) {
        FopCtx c;
        memset(&c, 0, sizeof(c));
        c.pane = -1;   // l'arrivee se rafraichit par son veilleur, l'archive par zipops_inside
        snprintf(c.dir, sizeof(c.dir), "%s", g_zc.dest);
        fileops_zip(z, g_hwnd, &c);
    } else fileops_zip_free(z);
    zc_reset();
}

int zipops_extract(const char *dest_dir, const char *const *srcs, int n, int move) {
    char zp[1024], inner[1024], z2[1024], i2[1024];
    int first = -1;
    for (int i = 0; i < n && first < 0; i++)
        if (zipops_item(srcs[i], zp, sizeof(zp), inner, sizeof(inner))) first = i;
    if (first < 0) return 0;
    // L'arrivee doit etre un vrai dossier : ni une vue ("Ce PC", la Corbeille), ni une archive
    // (d'archive a archive, cf. any_virtual -- zipops_add passe avant et le dit).
    {
        wchar_t w[1100];
        DWORD at = (dest_dir[0] && dest_dir[0] != ':' && MultiByteToWideChar(CP_UTF8, 0, dest_dir, -1, w, 1100) > 0)
                 ? GetFileAttributesW(w) : INVALID_FILE_ATTRIBUTES;
        if (at == INVALID_FILE_ATTRIBUTES || !(at & FILE_ATTRIBUTE_DIRECTORY)) return 1;
    }
    // Les elements qui ne viennent PAS d'une archive (selection mixte d'une recherche) suivent
    // le chemin ordinaire des copies.
    FopStrs real;
    memset(&real, 0, sizeof(real));
    for (int i = 0; i < n; i++) if (!zipops_item(srcs[i], z2, sizeof(z2), i2, sizeof(i2))) fileops_strs_add(&real, srcs[i]);
    if (real.n) {
        FopCtx c;
        memset(&c, 0, sizeof(c));
        c.pane = -1;
        snprintf(c.dir, sizeof(c.dir), "%s", dest_dir);
        fileops_copy_move((const char *const *)real.v, real.n, dest_dir, move, g_hwnd, &c);
    }
    for (int i = 0; i < real.n; i++) free(real.v[i]);
    free(real.v);

    if (g_zc_open) zc_reset();
    snprintf(g_zc.zip, sizeof(g_zc.zip), "%s", zp);
    snprintf(g_zc.dest, sizeof(g_zc.dest), "%s", dest_dir);
    g_zc.extract = 1;
    if (move && zipops_readonly(zp, 0)) { app_toast(tr(STR_ARC_MOVE_COPY), leaf_of(zp)); move = 0; }
    g_zc.move = move;
    // Un lot vient d'UNE archive (celle du premier element) : une selection ne melange pas les
    // archives, et un collage non plus.
    int bad = 0;
    for (int i = first; i < n; i++) {
        if (!zipops_item(srcs[i], z2, sizeof(z2), i2, sizeof(i2)) || _stricmp(z2, zp) != 0) continue;
        const char *lf = leaf_of(i2);
        if (!zipw_name_safe(lf, strlen(lf))) { bad++; continue; }
        fileops_strs_add(&g_zc.src, srcs[i]);
    }
    if (bad) app_toast(tr(STR_ZIPX_SKIPPED), bad);
    g_zc.act = (int *)calloc((size_t)g_zc.src.n + 1, sizeof(int));
    g_zc.conf = (int *)calloc((size_t)g_zc.src.n + 1, sizeof(int));
    if (!g_zc.act || !g_zc.conf || !g_zc.src.n) { zc_reset(); return 1; }
    for (int i = 0; i < g_zc.src.n; i++) {
        char dest[1200];
        files_path_join(dest, sizeof(dest), dest_dir, leaf_of(g_zc.src.v[i]));
        if (fileops_exists(dest)) g_zc.conf[g_zc.nconf++] = i;
    }
    if (!g_zc.nconf) { zc_finish(); return 1; }
    g_zc_open = 1;
    focus_set(0x7A01);
    g_dirty = 1;
    return 1;
}

int zipops_extract_all(const char *zip, int into_folder) {
    char dir[1024];
    snprintf(dir, sizeof(dir), "%s", zip);
    files_path_up(dir);
    if (into_folder) {
        // Un dossier NEUF au nom de l'archive ("photos.zip" -> "photos\", sinon "photos (2)\") :
        // rien a demander, tout part d'un coup.
        char stem[768], name[800], path[1200];
        zip_archive_stem(zip, stem, sizeof(stem));
        for (int k = 1; k < 1000; k++) {
            fileops_new_name(name, sizeof(name), stem, "", k);
            files_path_join(path, sizeof(path), dir, name);
            if (!fileops_exists(path)) break;
        }
        FopZip *z = fileops_zip_new();
        if (!z) return 1;
        snprintf(z->zip, sizeof(z->zip), "%s", zip);
        z->extract = 1;
        fileops_strs_add(&z->ex_src, "");   // "" = toute l'archive
        fileops_strs_add(&z->ex_dest, path);
        FopCtx c;
        memset(&c, 0, sizeof(c));
        c.pane = -1;
        snprintf(c.dir, sizeof(c.dir), "%s", dir);
        fileops_zip(z, g_hwnd, &c);
        return 1;
    }
    // "Extraire ici" : chaque element de premier niveau, avec la carte en cas de conflit.
    ZipArchive za;
    if (!zip_open(zip, &za)) { app_toast(tr(STR_ZIP_FAIL), leaf_of(zip), tr(STR_ZIP_ERR_SRC)); return 1; }
    ZNames top;
    memset(&top, 0, sizeof(top));
    FopStrs paths;
    memset(&paths, 0, sizeof(paths));
    for (int i = 0; i < za.count; i++) {
        char first[768];
        const char *nm = za.entries[i].name, *sl = strchr(nm, '/');
        size_t l = sl ? (size_t)(sl - nm) : strlen(nm);
        if (!l || l >= sizeof(first)) continue;
        memcpy(first, nm, l);
        first[l] = 0;
        if (znames_has(&top, first)) continue;
        fileops_strs_add(&top.v, first);
        char vp[1800];
        snprintf(vp, sizeof(vp), "%s\\%s", zip, first);
        fileops_strs_add(&paths, vp);
    }
    zip_close(&za);
    if (paths.n) zipops_extract(dir, (const char *const *)paths.v, paths.n, 0);
    znames_free(&top);
    for (int i = 0; i < paths.n; i++) free(paths.v[i]);
    free(paths.v);
    return 1;
}

// Resultat d'une extraction : journal, messages.
static void zx_done(const FopDone *d) {
    const FopZip *z = d->zip;
    const char *zl = leaf_of(z->zip);
    if (z->ex_skipped) app_toast(tr(STR_ZIPX_SKIPPED), z->ex_skipped);
    // Journal : ce qui a ete pose, ce qui est parti a la Corbeille pour lui laisser la place, et
    // l'ancienne version de l'archive si les elements l'ont quittee. Meme apres un echec en
    // cours de mise en place : ce qui est fait doit pouvoir se defaire.
    int nb = z->ex_binned ? z->ex_replace.n : 0;
    if (!d->no_journal && (z->ex_done.n || nb)) {
        int n = 1 + z->ex_done.n + nb;
        struct FopMove *pairs = (struct FopMove *)calloc((size_t)n, sizeof(struct FopMove));
        if (pairs) {
            snprintf(pairs[0].src, sizeof(pairs[0].src), "%s", z->backup);
            snprintf(pairs[0].dst, sizeof(pairs[0].dst), "%s", z->zip);
            for (int i = 0; i < z->ex_done.n; i++)
                snprintf(pairs[1 + i].dst, sizeof(pairs[1 + i].dst), "%s", z->ex_done.v[i]);
            for (int i = 0; i < nb; i++)
                snprintf(pairs[1 + z->ex_done.n + i].src, sizeof(pairs[0].src), "%s", z->ex_replace.v[i]);
            undo_record(UNDO_EXTRACT, pairs, n, 0);
            free(pairs);
        }
    }
    if (!d->ok) {
        if (z->err == ZW_ERR_ABORT) { app_toast(tr(STR_ZIP_CANCELED), zl); return; }
        char why[700];
        zerr_why(z, why, sizeof(why));
        app_toast(tr(STR_ZIP_FAIL), zl, why);
        return;
    }
    if (z->ex_kept) {
        char why[700];
        zerr_why(z, why, sizeof(why));
        app_toast(tr(STR_ZIPX_KEPT), zl, why);
        return;
    }
    char where[1024];
    snprintf(where, sizeof(where), "%s", z->ex_done.n ? z->ex_done.v[0] : z->zip);
    if (z->ex_src.n == 1 && !z->ex_src.v[0][0]) {   // "Extraire vers" : le dossier cree
        app_toast(tr(STR_ZIPX_DONE_ALL), zl, leaf_of(where));
        return;
    }
    files_path_up(where);
    app_toast(tr(STR_ZIPX_DONE), z->ex_done.n, zl, leaf_of(where));
}

// ============================== Retirer, renommer, creer ==============================

int zipops_delete(const char *const *paths, int n) {
    char zp[1024], inner[1024], z2[1024], i2[1024];
    if (n <= 0 || !zipops_item(paths[0], zp, sizeof(zp), inner, sizeof(inner))) return 0;
    if (zipops_readonly(zp, 1)) return 1;
    FopZip *z = fileops_zip_new();
    if (!z) return 1;
    snprintf(z->zip, sizeof(z->zip), "%s", zp);
    for (int i = 0; i < n; i++)
        if (zipops_split(paths[i], z2, sizeof(z2), i2, sizeof(i2)) && _stricmp(z2, zp) == 0 && i2[0])
            fileops_strs_add(&z->del, i2);
    if (!z->del.n) { fileops_zip_free(z); return 1; }
    submit(z);
    return 1;
}

// Un nom d'element d'archive suit les memes regles qu'un nom de fichier : il finira extrait
// sur un disque, ou ces caracteres-la n'ont pas cours.
static int name_ok(const char *nm) {
    if (!nm[0] || strpbrk(nm, "\\/:*?\"<>|")) return 0;
    size_t l = strlen(nm);
    return nm[l - 1] != ' ' && nm[l - 1] != '.';
}

int zipops_rename(const char *const *from, const char *const *to, int n) {
    char zp[1024], fi[1024], z2[1024], ti[1024];
    if (n <= 0 || !zipops_item(from[0], zp, sizeof(zp), fi, sizeof(fi))) return 0;
    if (zipops_readonly(zp, 1)) return 1;
    ZNames names;
    znames_load(zp, &names);
    FopZip *z = fileops_zip_new();
    int ok = z != NULL;
    if (z) snprintf(z->zip, sizeof(z->zip), "%s", zp);
    for (int i = 0; ok && i < n; i++) {
        if (!zipops_split(from[i], z2, sizeof(z2), fi, sizeof(fi)) || _stricmp(z2, zp) != 0 ||
            !zipops_split(to[i], z2, sizeof(z2), ti, sizeof(ti)) || _stricmp(z2, zp) != 0) { ok = 0; break; }
        if (strcmp(fi, ti) == 0) continue;
        if (!name_ok(leaf_of(ti))) { app_toast(tr(STR_RENAME_FAIL_NAMED), leaf_of(ti), tr(STR_NAME_BAD)); ok = 0; break; }
        // Pris par un autre element -- sauf s'il fait lui-meme partie du lot (echange de noms),
        // ou si seule la CASSE change.
        if (_stricmp(fi, ti) != 0 && znames_has(&names, ti)) {
            int freed = 0;
            for (int k = 0; k < n && !freed; k++) {
                char zk[1024], fk[1024];
                if (zipops_split(from[k], zk, sizeof(zk), fk, sizeof(fk)) && _stricmp(fk, ti) == 0) freed = 1;
            }
            if (!freed) { app_toast(tr(STR_RENAME_FAIL_NAMED), leaf_of(ti), tr(STR_RENAME_EXISTS)); ok = 0; break; }
        }
        fileops_strs_add(&z->ren_from, fi);
        fileops_strs_add(&z->ren_to, ti);
    }
    znames_free(&names);
    if (!ok || !z->ren_from.n) { fileops_zip_free(z); return ok; }
    submit(z);
    return 1;
}

// Fichier vide qui sert de source a "Nouveau fichier" dans une archive.
static int empty_source(char *out, int cap) {
    wchar_t t[MAX_PATH + 1];
    DWORD n = GetTempPathW(MAX_PATH + 1, t);
    if (!n || n > MAX_PATH - 24) return 0;
    wcscat_s(t, MAX_PATH + 1, L"FileComet-ZipUndo");
    CreateDirectoryW(t, NULL);
    wcscat_s(t, MAX_PATH + 1, L"\\vide.txt");
    HANDLE h = CreateFileW(t, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    CloseHandle(h);
    return WideCharToMultiByte(CP_UTF8, 0, t, -1, out, cap, NULL, NULL) > 0;
}

int zipops_new(const char *dir, int is_dir) {
    char zp[1024], inner[1024];
    if (!zipops_split(dir, zp, sizeof(zp), inner, sizeof(inner))) return 0;
    if (zipops_readonly(zp, 1)) return 1;
    ZNames names;
    znames_load(zp, &names);
    const char *stem = is_dir ? tr(STR_MENU_NEWDIR) : tr(STR_MENU_NEWFILE);
    char name[768], dest[1200];
    for (int k = 1; k < 1000; k++) {
        fileops_new_name(name, sizeof(name), stem, is_dir ? "" : ".txt", k);
        inner_join(dest, sizeof(dest), inner, name);
        if (!znames_has(&names, dest)) break;
    }
    znames_free(&names);
    char empty[1024] = "";
    if (!is_dir && !empty_source(empty, sizeof(empty))) return 1;
    FopZip *z = fileops_zip_new();
    if (!z) return 1;
    snprintf(z->zip, sizeof(z->zip), "%s", zp);
    fileops_strs_add(&z->add_src, is_dir ? NULL : empty);
    fileops_strs_add(&z->add_dest, dest);
    snprintf(z->rename_dir, sizeof(z->rename_dir), "%s", dir);
    snprintf(z->rename_name, sizeof(z->rename_name), "%s", name);
    submit(z);
    return 1;
}

static int compress_as(const char *const *paths, int n, const char *clicked, const char *ext);
int zipops_compress(const char *const *paths, int n, const char *clicked) { return compress_as(paths, n, clicked, ".zip"); }
int zipops_compress_tgz(const char *const *paths, int n, const char *clicked) { return compress_as(paths, n, clicked, ".tar.gz"); }

static int compress_as(const char *const *paths, int n, const char *clicked, const char *ext) {
    if (n <= 0) return 0;
    if (any_virtual(paths, n)) { app_toast("%s", tr(STR_ZIP_NOEXTRACT)); return 1; }
    if (!clicked || !clicked[0]) clicked = paths[0];
    char dir[1024];
    snprintf(dir, sizeof(dir), "%s", clicked);
    files_path_up(dir);
    // Nom de l'archive : celui de l'element clique, sans son extension pour un fichier.
    char stem[768];
    snprintf(stem, sizeof(stem), "%s", leaf_of(clicked));
    {
        wchar_t w[1100];
        DWORD at = MultiByteToWideChar(CP_UTF8, 0, clicked, -1, w, 1100) > 0 ? GetFileAttributesW(w) : INVALID_FILE_ATTRIBUTES;
        char *dot = strrchr(stem, '.');
        if (at != INVALID_FILE_ATTRIBUTES && !(at & FILE_ATTRIBUTE_DIRECTORY) && dot && dot != stem) *dot = 0;
    }
    char name[800], path[1200];
    for (int k = 1; k < 1000; k++) {
        fileops_new_name(name, sizeof(name), stem, ext, k);
        files_path_join(path, sizeof(path), dir, name);
        if (!fileops_exists(path)) break;
    }
    FopZip *z = fileops_zip_new();
    if (!z) return 1;
    snprintf(z->zip, sizeof(z->zip), "%s", path);
    z->create = 1;
    ZNames used;
    memset(&used, 0, sizeof(used));
    for (int i = 0; i < n; i++) {
        // Deux elements de meme nom (resultats de recherche venus de dossiers differents) :
        // le second prend un nom de copie plutot que d'ecraser le premier dans l'archive.
        char nm[768];
        snprintf(nm, sizeof(nm), "%s", leaf_of(paths[i]));
        for (int k = 1; k < 1000 && znames_has(&used, nm); k++) fileops_copy_name(nm, sizeof(nm), leaf_of(paths[i]), k);
        fileops_strs_add(&used.v, nm);
        fileops_strs_add(&z->add_src, paths[i]);
        fileops_strs_add(&z->add_dest, nm);
    }
    znames_free(&used);
    snprintf(z->rename_dir, sizeof(z->rename_dir), "%s", dir);
    snprintf(z->rename_name, sizeof(z->rename_name), "%s", name);
    submit(z);
    return 1;
}

// ============================== Avancement ==============================
// Une ecriture ou une extraction de plus d'une seconde montre une carte, en bas, au-dessus des
// messages : l'archive, une barre, ce qui est fait sur le total, le debit, le temps restant, et
// Annuler. Non bloquante : on continue a naviguer pendant ce temps.
#define ZP_SHOW_MS 1000

static float     g_zp_x, g_zp_y, g_zp_w, g_zp_h;
static int       g_zp_vis, g_zp_cancel_asked;
static ULONGLONG g_zp_cancel_t0;   // le travail dont l'abandon est demande (un autre peut suivre)

// Le travail montre : celui d'archive, sinon une copie de notre moteur (virt 3, detail dans
// g_zp_copy), sinon une ecriture de fichiers virtuels (collage depuis une session distante, depot
// d'un navigateur). `title` : le titre tout fait de ce dernier.
static FopCopyProgress g_zp_copy;
static int zp_get(FopZipProgress *pr, int *virt, char *title, size_t cap) {
    *virt = 0;
    if (fileops_zip_progress(pr)) return 1;
    FopCopyQuestion q;
    if (fileops_copy_progress(&g_zp_copy) && !fileops_copy_question(&q)) {   // une question passe seule
        *virt = 3;
        pr->done = g_zp_copy.done; pr->total = g_zp_copy.total; pr->t0 = g_zp_copy.t0;
        return 1;
    }
    if (dragdrop_progress(title, cap, &pr->done, &pr->total, &pr->t0)) { *virt = 1; return 1; }
    if (mtp_progress(title, cap, &pr->done, &pr->total, &pr->t0))      { *virt = 2; return 1; }
    return 0;
}

float zipops_progress_top(void) { return g_zp_vis ? g_zp_y : -1.0f; }

int zipops_progress_over(void) {
    return g_zp_vis && g_mouse_x >= g_zp_x && g_mouse_x < g_zp_x + g_zp_w &&
           g_mouse_y >= g_zp_y && g_mouse_y < g_zp_y + g_zp_h;
}

double zipops_progress_due_ms(void) {
    FopZipProgress pr;
    char vt[400];
    int virt;
    if (!zp_get(&pr, &virt, vt, sizeof(vt))) return g_zp_vis ? 0.0 : -1.0;   // une derniere frame pour l'effacer
    ULONGLONG el = GetTickCount64() - pr.t0;
    return el < ZP_SHOW_MS ? (double)(ZP_SHOW_MS - el) : 100.0;     // puis 10 fois par seconde
}

// Duree en "m:ss" (ou "h:mm:ss") : des chiffres, lisibles dans toutes les langues.
static void zp_dur(char *out, size_t cap, double s) {
    if (s < 0) s = 0;
    unsigned long long t = (unsigned long long)(s + 0.5);
    if (t >= 3600) snprintf(out, cap, "%llu:%02llu:%02llu", t / 3600, (t / 60) % 60, t % 60);
    else           snprintf(out, cap, "%llu:%02llu", t / 60, t % 60);
}

int zipops_progress_draw(const Theme *th, int w, int h) {
    FopZipProgress pr;
    char vt[400];
    int virt;
    g_zp_vis = 0;
    if (!zp_get(&pr, &virt, vt, sizeof(vt))) { g_zp_cancel_asked = 0; return 0; }
    // Copie : le depart recule de chaque pause ; PENDANT une pause, le temps est arrete a son debut
    // (sans quoi le debit fondrait a vue d'oeil et le temps restant grimperait).
    int copy = virt == 3;
    // Le travail dont l'abandon est demande : une copie se reconnait a son numero (son depart
    // recule a chaque pause), le reste a son depart.
    ULONGLONG key = copy ? (ULONGLONG)g_zp_copy.seq : pr.t0;
    if (g_zp_cancel_asked && key != g_zp_cancel_t0) g_zp_cancel_asked = 0;
    ULONGLONG now = copy && g_zp_copy.paused_at ? g_zp_copy.paused_at : GetTickCount64();
    ULONGLONG el = now > pr.t0 ? now - pr.t0 : 0;
    if (el < ZP_SHOW_MS && !(copy && g_zp_copy.paused)) return 0;
    int cnt = 0;
    float s = g_dpi_scale, pad = 14.0f * s, lh = g_font.line_height, bh = 28.0f * s, barh = 6.0f * s;
    float cw = (copy ? 520.0f : 440.0f) * s;   // une copie a deux boutons et deux noms dans son titre
    if (cw > (float)w - 32.0f * s) cw = (float)w - 32.0f * s;
    float chh = pad + bh + 10.0f * s + barh + 10.0f * s + lh + pad;
    if (copy) chh += lh + 4.0f * s;   // le fichier en cours et le compte des fichiers
    float cx = (float)(int)(((float)w - cw) * 0.5f);
    float cy = (float)(int)((float)h - chh - 96.0f * s - foldercmp_tray_h());   // au-dessus des messages (et de l'encart)
    g_zp_x = cx; g_zp_y = cy; g_zp_w = cw; g_zp_h = chh;
    g_zp_vis = 1;
    cnt += push_card(&g_frame_arena, th, &CARD_POPUP, cx, cy, cw, chh, th->menu_bg, 1.0f, 0, 0, (float)w, (float)h);

    // Titre, Pause (copie) et Annuler.
    const char *cl = tr(STR_ZIP_CANCEL);
    float bw = font_text_width(&g_font, cl) + 28.0f * s;
    if (bw < 90.0f * s) bw = 90.0f * s;
    const char *pl = tr(copy && g_zp_copy.paused ? STR_COPY_RESUME : STR_COPY_PAUSE);
    float pbw = 0.0f;
    if (copy) {
        pbw = font_text_width(&g_font, tr(STR_COPY_PAUSE)) + 28.0f * s;
        float alt = font_text_width(&g_font, tr(STR_COPY_RESUME)) + 28.0f * s;   // largeur fixe : le bouton ne saute pas
        if (alt > pbw) pbw = alt;
        if (pbw < 90.0f * s) pbw = 90.0f * s;
    }
    float tw_avail = cw - bw - pbw - (copy ? 3.0f : 2.0f) * pad;
    char nm[300], title[600];
    name_ellide(nm, sizeof(nm), leaf_of(pr.zip), cw - bw - 3.0f * pad - 140.0f * s);
    if (g_zp_cancel_asked) snprintf(title, sizeof(title), "%s", tr(STR_ZIP_CANCELING));
    else if (copy) {
        // "Copie de X vers Y" : chaque nom recoit sa part de la place, sinon le premier mange tout.
        char what[300], a[300], b[300], body[700];
        if (g_zp_copy.count == 1) snprintf(what, sizeof(what), "%s", g_zp_copy.first);
        else snprintf(what, sizeof(what), tr(STR_COPY_ITEMS), g_zp_copy.count);
        // Place des deux noms = le titre moins ses mots fixes (et le "En pause" eventuel). Un nom
        // court garde toute sa largeur, l'autre prend le reste ; deux noms longs se partagent.
        char fixedtxt[300], pp[200];
        snprintf(fixedtxt, sizeof(fixedtxt), tr(g_zp_copy.move ? STR_MOVE_WORKING : STR_COPY_WORKING), "", "");
        float fixed = font_text_width(&g_font, fixedtxt);
        if (g_zp_copy.paused) { snprintf(pp, sizeof(pp), tr(STR_COPY_PAUSED), ""); fixed += font_text_width(&g_font, pp); }
        float room = tw_avail - fixed - 4.0f * s;
        if (room < 80.0f * s) room = 80.0f * s;
        float wa = font_text_width(&g_font, what), wb = font_text_width(&g_font, g_zp_copy.dest);
        float ra = wa, rb = wb;
        if (wa + wb > room) {
            float half = room * 0.5f;
            if (wa <= half)      { ra = wa; rb = room - wa; }
            else if (wb <= half) { rb = wb; ra = room - wb; }
            else                 { ra = rb = half; }
        }
        name_ellide(a, sizeof(a), what, ra);
        name_ellide(b, sizeof(b), g_zp_copy.dest, rb);
        snprintf(body, sizeof(body), tr(g_zp_copy.move ? STR_MOVE_WORKING : STR_COPY_WORKING), a, b);
        if (g_zp_copy.paused) snprintf(title, sizeof(title), tr(STR_COPY_PAUSED), body);
        else snprintf(title, sizeof(title), "%s", body);
    }
    else if (virt) snprintf(title, sizeof(title), "%s", vt);
    else snprintf(title, sizeof(title), tr(pr.extract ? STR_ZIPX_WORKING : STR_ZIP_WORKING), nm);
    float ty = cy + pad;
    cnt += font_emit_text(&g_frame_arena, &g_font, title, cx + pad, ty + (bh - lh) * 0.5f, COL(th->text),
                          cx, cy, tw_avail + pad, chh);
    if (!g_zp_cancel_asked) {
        int r = button_text(&g_frame_arena, &g_font, th, &BTN_SECONDARY, cx + cw - pad - bw, ty, bw, bh, cl, 0, 1.0f,
                            0, 0, (float)w, (float)h, &cnt, 0);
        if (r & BTN_HOVERED) g_hover_link = 1;
        if (r & BTN_CLICKED) {
            if (copy) fileops_copy_cancel();
            else if (virt == 2) mtp_cancel(); else if (virt) dragdrop_cancel(); else fileops_zip_cancel();
            g_zp_cancel_asked = 1; g_zp_cancel_t0 = key; g_dirty = 1;
        }
        if (copy) {
            int rp = button_text(&g_frame_arena, &g_font, th, &BTN_SECONDARY, cx + cw - 2.0f * pad - bw - pbw, ty, pbw, bh,
                                 pl, 0, 1.0f, 0, 0, (float)w, (float)h, &cnt, 0);
            if (rp & BTN_HOVERED) g_hover_link = 1;
            if (rp & BTN_CLICKED) { fileops_copy_pause(!g_zp_copy.paused); g_dirty = 1; }
        }
    }

    // Barre et pourcentage.
    float frac = pr.total ? (float)((double)pr.done / (double)pr.total) : 0.0f;
    if (frac > 1.0f) frac = 1.0f;
    char pc[32];
    snprintf(pc, sizeof(pc), tr(STR_ZIP_PERCENT), (int)(frac * 100.0f));
    float pw = font_text_width(&g_font, "100 %") + 8.0f * s;
    float by = ty + bh + 10.0f * s, bx = cx + pad, bwid = cw - 2.0f * pad - pw;
    Color tr_ = th->text_faint; tr_.a = 0.25f;
    cnt += push_rect(&g_frame_arena, bx, by, bwid, barh, COL(tr_), barh * 0.5f, cx, cy, cw, chh);
    if (frac > 0.0f)
        cnt += push_rect(&g_frame_arena, bx, by, bwid * frac < barh ? barh : bwid * frac, barh, COL(th->accent),
                         barh * 0.5f, cx, cy, cw, chh);
    cnt += font_emit_text(&g_frame_arena, &g_font, pc, cx + cw - pad - font_text_width(&g_font, pc),
                          by + (barh - lh) * 0.5f, COL(th->text_dim), cx, cy, cw, chh);

    // Fait / total, debit, temps restant.
    char d1[32], d2[32], rate[32], eta[32], line[200];
    double sec = (double)el / 1000.0, bps = sec > 0.0 ? (double)pr.done / sec : 0.0;
    files_format_size(pr.done, d1, sizeof(d1));
    files_format_size(pr.total, d2, sizeof(d2));
    files_format_size((unsigned long long)bps, rate, sizeof(rate));
    zp_dur(eta, sizeof(eta), bps > 0.0 && pr.total > pr.done ? (double)(pr.total - pr.done) / bps : 0.0);
    if (copy && g_zp_copy.scanning) snprintf(line, sizeof(line), "%s", tr(STR_COPY_PREPARING));
    else snprintf(line, sizeof(line), tr(STR_ZIP_PROGRESS), d1, d2, rate, eta);
    float ly = by + barh + 10.0f * s;
    cnt += font_emit_text(&g_frame_arena, &g_font, line, cx + pad, ly, COL(th->text_dim),
                          cx, cy, cw, chh);

    // Copie : le fichier en cours, et ou on en est en nombre de fichiers.
    if (copy && !g_zp_copy.scanning) {
        char fc[200], q[64];
        snprintf(fc, sizeof(fc), tr(STR_COPY_FILES), g_zp_copy.files_done, g_zp_copy.files_total);
        if (g_zp_copy.queued > 0) {   // la file : d'autres copies attendent derriere celle-ci
            snprintf(q, sizeof(q), tr(STR_COPY_QUEUED), g_zp_copy.queued);
            size_t l = strlen(fc);
            snprintf(fc + l, sizeof(fc) - l, " \xC2\xB7 %s", q);   // point median, en UTF-8
        }
        float fw = font_text_width(&g_font, fc);
        float fy = ly + lh + 4.0f * s;
        char cur[300], vf[340];
        const char *shown = g_zp_copy.cur;
        if (g_zp_copy.verifying) { snprintf(vf, sizeof(vf), tr(STR_COPY_VERIFYING), g_zp_copy.cur); shown = vf; }
        name_ellide(cur, sizeof(cur), shown, cw - 3.0f * pad - fw);
        cnt += font_emit_text(&g_frame_arena, &g_font, cur, cx + pad, fy, COL(th->text_faint), cx, cy, cw, chh);
        cnt += font_emit_text(&g_frame_arena, &g_font, fc, cx + cw - pad - fw, fy, COL(th->text_faint), cx, cy, cw, chh);
    }
    g_dirty = 1;
    return cnt;
}

// ============================== Resultat ==============================

void zipops_done(const FopDone *d) {
    const FopZip *z = d->zip;
    if (!z) return;
    if (z->extract) { zx_done(d); return; }
    const char *zl = leaf_of(z->zip);
    if (z->restore) {
        if (d->ok) app_toast(tr(STR_ZIP_RESTORED), zl);
        else       app_toast(tr(STR_ZIP_FAIL), zl, zerr_text(z->err));
        return;
    }
    if (!d->ok) {
        if (z->err == ZW_ERR_ABORT) { app_toast(tr(STR_ZIP_CANCELED), zl); return; }
        char why[700];
        zerr_why(z, why, sizeof(why));
        app_toast(tr(STR_ZIP_FAIL), zl, why);
        return;
    }
    // Journal : l'ancienne version (ou rien, pour une archive creee) et les originaux deplaces.
    if (!d->no_journal && (z->create || z->backup[0])) {
        int n = 1 + z->move_src.n + (z->backup2[0] ? 1 : 0);
        struct FopMove *pairs = (struct FopMove *)calloc((size_t)n, sizeof(struct FopMove));
        if (pairs) {
            snprintf(pairs[0].src, sizeof(pairs[0].src), "%s", z->backup);
            snprintf(pairs[0].dst, sizeof(pairs[0].dst), "%s", z->zip);
            for (int i = 0; i < z->move_src.n; i++)
                snprintf(pairs[1 + i].src, sizeof(pairs[1 + i].src), "%s", z->move_src.v[i]);
            // Deplacement d'archive a archive : la source aussi retrouvera son ancienne version.
            if (z->backup2[0]) {
                snprintf(pairs[n - 1].src, sizeof(pairs[0].src), "%s", z->backup2);
                snprintf(pairs[n - 1].dst, sizeof(pairs[0].dst), "%s", z->xzip);
            }
            undo_record(UNDO_ZIP, pairs, n, 0);
            free(pairs);
        }
    }
    // Couper-coller : les originaux partent a la Corbeille, maintenant que l'archive les tient.
    if (z->move_src.n) {
        FopCtx c;
        memset(&c, 0, sizeof(c));
        c.pane = -1;
        c.no_journal = 1;   // l'annulation de l'archive les ramene (cf. UNDO_ZIP)
        snprintf(c.dir, sizeof(c.dir), "%s", z->move_src.v[0]);
        files_path_up(c.dir);
        fileops_delete((const char *const *)z->move_src.v, z->move_src.n, g_hwnd, &c, NULL, 0);
    }
    if (z->ex_kept) {
        char why[700];
        zerr_why(z, why, sizeof(why));
        app_toast(tr(STR_ZIP_COPY_KEPT), leaf_of(z->xzip), why);
    } else if (z->rename_name[0]) {
        snprintf(g_rename_pending, sizeof(g_rename_pending), "%s", z->rename_name);
        snprintf(g_rename_pending_dir, sizeof(g_rename_pending_dir), "%s", z->rename_dir);
    } else if (z->add_src.n || z->x_from.n) {
        app_toast(tr(STR_ZIP_UPDATED), zl);
    }
}
