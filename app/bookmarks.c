#include "bookmarks.h"
#include "popup.h"     // popup_place
#include "ui_frame.h"  // g_dpi_scale
#include "places.h"    // THISPC_PATH
#include "i18n.h"      // tr, STR_SIDEBAR_DRIVES, STR_DRIVE_GENERIC
#include "icons.h"     // icons_get_path

#define WIN32_LEAN_AND_MEAN
#include <windows.h>   // GetVolumeInformationW, WideCharToMultiByte
#include <string.h>
#include <stdio.h>

Bookmark g_bm[BOOKMARK_MAX];
int      g_bm_n = 0;
int      g_bm_collapsed = 0;
int      g_bm_confirm = 0;
int      g_bm_confirm_idx = -1;
float    g_bm_confirm_x = 0.0f, g_bm_confirm_y = 0.0f;

void bm_make_label(const char *path, char *out, int cap) {
    if (strcmp(path, THISPC_PATH) == 0) { snprintf(out, (size_t)cap, "%s", tr(STR_SIDEBAR_DRIVES)); return; }
    size_t L = strlen(path);
    if (L >= 2 && path[1] == ':' && (L == 2 || (L == 3 && (path[2] == '\\' || path[2] == '/')))) {
        wchar_t wroot[4] = { (wchar_t)path[0], L':', L'\\', 0 };
        wchar_t vol[128] = {0};
        if (GetVolumeInformationW(wroot, vol, 128, NULL, NULL, NULL, NULL, 0) && vol[0]) {
            char volu[80]; WideCharToMultiByte(CP_UTF8, 0, vol, -1, volu, sizeof(volu), NULL, NULL);
            snprintf(out, (size_t)cap, "%s (%c:)", volu, path[0]);
        } else {
            snprintf(out, (size_t)cap, "%s (%c:)", tr(STR_DRIVE_GENERIC), path[0]);
        }
        return;
    }
    const char *name = path;
    for (const char *q = path; *q; q++) if ((*q == '\\' || *q == '/') && q[1]) name = q + 1;
    snprintf(out, (size_t)cap, "%s", name[0] ? name : path);
}

int bookmark_find(const char *path) {
    if (!path || !path[0]) return -1;
    for (int i = 0; i < g_bm_n; i++) if (_stricmp(g_bm[i].path, path) == 0) return i;
    return -1;
}
void bookmark_remove(int idx) {
    if (idx < 0 || idx >= g_bm_n) return;
    for (int i = idx; i < g_bm_n - 1; i++) g_bm[i] = g_bm[i + 1];
    g_bm_n--;
}
void bookmark_toggle(const char *path) {
    if (!path || !path[0]) return;
    int i = bookmark_find(path);
    if (i >= 0) { bookmark_remove(i); return; }     // deja epingle -> on retire
    if (g_bm_n >= BOOKMARK_MAX) return;
    Bookmark *b = &g_bm[g_bm_n++];
    memset(b, 0, sizeof(*b));
    snprintf(b->path, sizeof(b->path), "%s", path);
    bm_make_label(path, b->label, sizeof(b->label));
    b->is_thispc = (strcmp(path, THISPC_PATH) == 0);
    if (!b->is_thispc) icons_get_path(path, &b->u0, &b->v0, &b->u1, &b->v1);
}

void bm_confirm_geom(int w, int h, float *px, float *py, float *pw, float *ph,
                     float *ox, float *oy, float *ow, float *oh,
                     float *ax, float *ay, float *aw, float *ah) {
    float k = g_dpi_scale;   // tout suit l'echelle de l'ecran
    float W = 230.0f * k, H = 86.0f * k;
    float x = g_bm_confirm_x - W + 20.0f * k, y = g_bm_confirm_y + 2.0f * k;   // s'ouvre vers la gauche du bouton
    popup_place(&x, &y, W, H, (float)w, (float)h, -1.0f);
    *px = x; *py = y; *pw = W; *ph = H;
    float bw = 92.0f * k, bh = 27.0f * k, pad = 12.0f * k, gap = 10.0f * k;
    float byb = y + H - pad - bh;
    *ax = x + W - pad - bw; *ay = byb; *aw = bw; *ah = bh;   // Annuler a droite
    *ox = *ax - gap - bw;   *oy = byb; *ow = bw; *oh = bh;   // Oui a gauche
}
