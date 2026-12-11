#include "tabsw.h"
#include "webui.h"   // top_band_h : sous la bande du haut, quel que soit le design
#include "ime.h"        // curseur du champ -> fenetres de l'IME
#include "ui_state.h"   // g_mouse_x/y, g_dirty, g_small_arena, g_menu_font, g_dpi_scale, g_hover_link/text
#include "tabs.h"       // leaf_with_tab, focus_leaf_set, tab_label, g_root
#include "places.h"     // places_drive_icon
#include "icons.h"      // icons_get
#include "ui.h"         // push_rect, push_shadow, push_icon
#include "widgets.h"    // push_search_icon
#include "glyphs.h"     // ICON_CANCEL
#include "popup.h"      // popup_place
#include "textedit.h"   // tx_prefix_width (mesure du prefixe pour curseur/selection)
#include "editfield.h"  // EditField + ef_* (curseur/selection partages)
#include "field.h"      // field_text (dessin du champ)
#include "i18n.h"       // tr : invite, liste vide, en-tete des onglets fermes
#include <string.h>
#include <stdio.h>

// --- Etat possede par ce module (expose en extern dans tabsw.h pour le routage WM_* de main.c) ---
int       g_tabsw_open = 0;
char      g_tabsw_query[128] = "";
EditField g_tabsw_ef = {0};        // curseur + selection + glissement du champ de recherche
int       g_tabsw_sel = 0;
int       g_tabsw_count = 0;
int       g_tabsw_idx[MAX_TABS + TAB_CLOSED_MAX];
#define TABSW_ROWS_MAX (MAX_TABS + TAB_CLOSED_MAX)
static float s_rowy[TABSW_ROWS_MAX];   // haut de chaque ligne affichee (test du clic)
float     g_tabsw_clrx0 = 0, g_tabsw_clrx1 = 0;
float     g_tabsw_textx = 0, g_tabsw_fy0 = 0, g_tabsw_fy1 = 0;
float     g_tabsw_listy = 0, g_tabsw_rowh = 0;
static float g_tabsw_x0 = 0, g_tabsw_y0 = 0, g_tabsw_x1 = 0, g_tabsw_y1 = 0;   // rect du popup (interne)

// Match insensible a la casse (ASCII) : `q` est-il une sous-chaine de `s` ?
static int tabsw_icontains(const char *s, const char *q) {
    if (!q || !q[0]) return 1;
    for (; *s; s++) {
        const char *a = s, *b = q;
        while (*a && *b) {
            char ca = (*a >= 'A' && *a <= 'Z') ? (char)(*a + 32) : *a;
            char cb = (*b >= 'A' && *b <= 'Z') ? (char)(*b + 32) : *b;
            if (ca != cb) break;
            a++; b++;
        }
        if (!*b) return 1;
    }
    return 0;
}

int mouse_over_tabsw(void) {
    return g_tabsw_open && g_mouse_x >= g_tabsw_x0 && g_mouse_x < g_tabsw_x1 &&
           g_mouse_y >= g_tabsw_y0 && g_mouse_y < g_tabsw_y1;
}

// Bascule sur l'onglet `code` : ouvert (pool) -> sa feuille, actif, focus ; ferme -> rouvert dans
// le panneau focus.
void tabsw_activate(int code) {
    if (code < 0) {
        tab_closed_reopen(g_focus_leaf, -code - 1);
    } else {
        PaneNode *leaf = leaf_with_tab(g_root, code);
        if (leaf) {
            for (int j = 0; j < leaf->ntabs; j++) if (leaf->tabs[j] == code) { leaf->active = j; break; }
            focus_leaf_set(leaf);
        }
    }
    g_tabsw_open = 0; g_dirty = 1;
}

int tabsw_row_at(float y) {
    for (int r = 0; r < g_tabsw_count; r++)
        if (y >= s_rowy[r] && y < s_rowy[r] + g_tabsw_rowh) return r;
    return -1;
}

// "14:32" (heure locale, format de l'utilisateur) ; la date en plus si ce n'est pas aujourd'hui.
static void tabsw_when(unsigned long long ft, char *out, int cap) {
    out[0] = 0;
    FILETIME u, l;
    u.dwLowDateTime = (DWORD)ft; u.dwHighDateTime = (DWORD)(ft >> 32);
    SYSTEMTIME st, now;
    if (!FileTimeToLocalFileTime(&u, &l) || !FileTimeToSystemTime(&l, &st)) return;
    GetLocalTime(&now);
    wchar_t w[64];
    int n = 0;
    if (st.wYear != now.wYear || st.wMonth != now.wMonth || st.wDay != now.wDay) {
        n = GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, &st, NULL, w, 40, NULL);
        if (n > 0) { w[n - 1] = L' '; }
    }
    if (GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &st, NULL, w + n, 64 - n) <= 0) return;
    WideCharToMultiByte(CP_UTF8, 0, w, -1, out, cap, NULL, NULL);
}

void tabsw_draw(const Theme *th, int w, int h, float right_x) {
    if (!g_tabsw_open) return;
    Font *f = &g_menu_font;
    float lh = f->line_height, dpi = g_dpi_scale;

    // Liste filtree des onglets ouverts (indices du pool, ordre du pool), puis des onglets FERMES
    // recemment (codes negatifs, le plus recent d'abord) -- le meme filtre pour les deux.
    int n = 0;
    for (int i = 0; i < MAX_TABS && n < 12; i++) {
        if (!g_tab_used[i]) continue;
        char lbl[200]; tab_label_full(i, lbl, sizeof(lbl));
        if (tabsw_icontains(lbl, g_tabsw_query) || tabsw_icontains(g_tabs[i].dir, g_tabsw_query))
            g_tabsw_idx[n++] = i;
    }
    int m = 0;
    for (int k = 0; k < tab_closed_count() && m < 8; k++) {
        const ClosedTab *c = tab_closed_at(k);
        if (tabsw_icontains(c->name, g_tabsw_query) || tabsw_icontains(c->dir, g_tabsw_query))
            g_tabsw_idx[n + m++] = -(k + 1);
    }
    int rows = n + m;
    g_tabsw_count = rows;
    if (g_tabsw_sel >= rows) g_tabsw_sel = (rows > 0) ? rows - 1 : 0;
    if (g_tabsw_sel < 0)  g_tabsw_sel = 0;

    float pw = 240.0f * dpi, fieldh = lh + 16.0f * dpi, rowh = 42.0f * dpi, padv = UI_PAD_MENU_V * dpi;
    float hdrh = m > 0 ? lh + 12.0f * dpi : 0.0f;   // en-tete "Fermes recemment"
    float listh = (rows == 0) ? rowh : (float)rows * rowh + hdrh;
    float ph = padv + fieldh + 1.0f + 4.0f * dpi + listh + padv;
    // Bord droit aligne sur la pastille de survol du chevron (right_x, calcule par main.c).
    float px = right_x - pw, py = top_band_h() + 2.0f * dpi;   // sous la bande du haut
    popup_place(&px, &py, pw, ph, (float)w, (float)h, -1.0f);
    g_tabsw_x0 = px; g_tabsw_y0 = py; g_tabsw_x1 = px + pw; g_tabsw_y1 = py + ph; g_tabsw_rowh = rowh;

    push_card(&g_small_arena, th, &CARD_POPUP, px, py, pw, ph, th->menu_bg, 1.0f, 0, 0, (float)w, (float)h);

    // Champ de recherche A PLAT (pas de boite) : loupe + texte + curseur + croix.
    float fy = py + padv, fcy = fy + fieldh * 0.5f;
    float msz = 13.0f * dpi, mx = px + 12.0f * dpi;
    push_search_icon(&g_small_arena, mx, fcy - msz * 0.5f, msz, th->text_faint, th->panel, px, py, pw, ph);
    float qx = mx + msz + 8.0f * dpi;
    g_tabsw_textx = qx; g_tabsw_fy0 = fy; g_tabsw_fy1 = fy + fieldh;   // memorise pour le clic -> curseur
    // Glissement de selection en cours (bouton gauche maintenu) : etend la selection.
    if (g_tabsw_ef.drag) ef_drag_to(&g_tabsw_ef, f, g_tabsw_query, (float)g_mouse_x - qx);
    ef_clamp(&g_tabsw_ef, g_tabsw_query);
    // Croix : survol BLEU arrondi (comme les autres champs).
    float clrsz = 12.0f * dpi, clrx = px + pw - 14.0f * dpi - clrsz;
    g_tabsw_clrx0 = clrx - 6.0f; g_tabsw_clrx1 = clrx + clrsz + 6.0f;
    int clrhov = mouse_over_tabsw() && (float)g_mouse_x >= g_tabsw_clrx0 && (float)g_mouse_x < g_tabsw_clrx1 &&
                 (float)g_mouse_y >= fy && (float)g_mouse_y < fy + fieldh;
    // Curseur : I-beam sur le CHAMP (hors croix), fleche normale sur la croix / les lignes.
    if (mouse_over_tabsw()) {
        g_hover_link = 0;
        g_hover_text = ((float)g_mouse_y >= fy && (float)g_mouse_y < fy + fieldh && !clrhov) ? 1 : 0;
    }
    if (clrhov) {   // survol croix : bleu un poil plus FONCE que #99DEF8 + bien arrondi
        const float ha = 0.55f;
        Color clrbg = { th->panel.r * (1.0f - ha) + th->accent.r * ha, th->panel.g * (1.0f - ha) + th->accent.g * ha,
                        th->panel.b * (1.0f - ha) + th->accent.b * ha, 1.0f };
        push_rect(&g_small_arena, g_tabsw_clrx0, fcy - 12.0f * dpi, g_tabsw_clrx1 - g_tabsw_clrx0, 24.0f * dpi,
                  COL(clrbg), 8.0f * dpi, px, py, pw, ph);
    }
    font_emit_icon_sized(&g_small_arena, f, ICON_CANCEL, clrx, fcy - clrsz * 0.5f, clrsz, clrsz, clrsz, COL(th->text_faint), px, py, pw, ph);
    // Texte (ou invite), selection et curseur -- toujours actif : on saisit dans ce champ. Il
    // s'arrete avant la croix.
    field_text(&g_small_arena, f, th, &g_tabsw_ef, g_tabsw_query, tr(STR_TABSW_SEARCH), qx, fy,
               g_tabsw_clrx0 - qx, fieldh, FIELD_FOCUS, 1.0f, px, py, pw, ph, NULL);
    // Trait separateur sous le champ (#D8).
    // Etait un gris clair opaque (#D8D8D9), donc lumineux sur un fond sombre.
    { Color sep = th->separator;
      push_rect(&g_small_arena, px + 1.0f, fy + fieldh, pw - 2.0f, 1.0f, COL(sep), 0, px, py, pw, ph); }

    // Liste des onglets.
    float y = fy + fieldh + 1.0f + 4.0f * dpi; g_tabsw_listy = y;
    if (rows == 0) {
        font_emit_text(&g_small_arena, f, tr(STR_TABSW_NONE), px + padv + 8.0f * dpi, y + (rowh - lh) * 0.5f, COL(th->text_faint), px, py, pw, ph);
        return;
    }
    for (int r = 0; r < rows; r++) {
        int code = g_tabsw_idx[r];
        if (r == n && m > 0) {   // en-tete de la section des onglets fermes
            font_emit_text(&g_small_arena, f, tr(STR_TABSW_CLOSED), px + 12.0f * dpi, y + (hdrh - lh) * 0.5f + 2.0f * dpi,
                           COL(th->text_faint), px, py, pw, ph);
            y += hdrh;
        }
        s_rowy[r] = y;
        const char *dir;
        char nm[200], sub[1200];
        if (code >= 0) {
            dir = g_tabs[code].dir;
            tab_label_full(code, nm, sizeof(nm));
            snprintf(sub, sizeof(sub), "%s", dir);
        } else {
            const ClosedTab *c = tab_closed_at(-code - 1);
            dir = c->dir;
            if (c->name[0]) snprintf(nm, sizeof(nm), "%s", c->name);
            else            tab_label(dir, nm, sizeof(nm));
            char when[64]; tabsw_when(c->when, when, sizeof(when));
            snprintf(sub, sizeof(sub), "%s \xC2\xB7 %s", when, dir);   // "14:32 · C:\dossier"
        }
        float rx = px + 4.0f * dpi;
        int hov = mouse_over_tabsw() && g_mouse_y >= (int)y && g_mouse_y < (int)(y + rowh);
        if (hov) g_tabsw_sel = r;
        int selrow = (r == g_tabsw_sel);
        // Ligne selectionnee = surlignage de menu commun (accent plein) + texte blanc.
        Color nmc = menu_row(&g_small_arena, th, px, pw, y, rowh, selrow ? MENU_LIT : 0, 1.0f,
                             px, py, pw, ph, NULL);
        Color pcc = selrow ? (Color){ 1, 1, 1, 0.85f } : th->text_faint;
        float isz = 26.0f * dpi, ix = rx + 8.0f * dpi, iy = y + (rowh - isz) * 0.5f;
        float u0, v0, u1, v1;
        if (!places_drive_icon(dir, &u0, &v0, &u1, &v1) &&
            !places_known_icon(dir, &u0, &v0, &u1, &v1)) icons_get(dir, 1, 0, &u0, &v0, &u1, &v1);
        push_icon(&g_small_arena, ix, iy, isz, u0, v0, u1, v1, px, py, pw, ph);
        float lx = ix + isz + 10.0f * dpi, ny = y + (rowh - 2.0f * lh) * 0.5f;
        font_emit_text(&g_small_arena, f, nm, lx, ny, COL(nmc), px, py, pw, ph);
        font_emit_text(&g_small_arena, f, sub, lx, ny + lh, COL(pcc), px, py, pw, ph);
        y += rowh;
    }
}
