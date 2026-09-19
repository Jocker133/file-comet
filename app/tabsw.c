#include "tabsw.h"
#include "ui_state.h"   // g_mouse_x/y, g_dirty, g_small_arena, g_menu_font, g_dpi_scale, g_hover_link/text
#include "tabs.h"       // leaf_with_tab, focus_leaf_set, tab_label, g_root
#include "places.h"     // places_drive_icon
#include "icons.h"      // icons_get
#include "ui.h"         // push_rect, push_shadow, push_icon
#include "widgets.h"    // push_search_icon
#include "glyphs.h"     // ICON_CANCEL
#include "textedit.h"   // tx_prefix_width (mesure du prefixe pour curseur/selection)
#include "editfield.h"  // EditField + ef_* (curseur/selection partages)
#include <string.h>
#include <stdio.h>

// --- Etat possede par ce module (expose en extern dans tabsw.h pour le routage WM_* de main.c) ---
int       g_tabsw_open = 0;
char      g_tabsw_query[128] = "";
EditField g_tabsw_ef = {0};        // curseur + selection + glissement du champ de recherche
int       g_tabsw_sel = 0;
int       g_tabsw_count = 0;
int       g_tabsw_idx[MAX_TABS];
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

// Bascule sur l'onglet `tabidx` (pool) : trouve sa feuille, le rend actif, donne le focus.
void tabsw_activate(int tabidx) {
    PaneNode *leaf = leaf_with_tab(g_root, tabidx);
    if (leaf) {
        for (int j = 0; j < leaf->ntabs; j++) if (leaf->tabs[j] == tabidx) { leaf->active = j; break; }
        focus_leaf_set(leaf);
    }
    g_tabsw_open = 0; g_dirty = 1;
}

void tabsw_draw(const Theme *th, int w, int h, float right_x) {
    if (!g_tabsw_open) return;
    Font *f = &g_menu_font;
    float lh = f->line_height, dpi = g_dpi_scale;

    // Liste filtree des onglets ouverts (indices du pool, ordre du pool).
    int n = 0;
    for (int i = 0; i < MAX_TABS; i++) {
        if (!g_tab_used[i]) continue;
        char lbl[80]; tab_label(g_tabs[i].dir, lbl, sizeof(lbl));
        if (tabsw_icontains(lbl, g_tabsw_query) || tabsw_icontains(g_tabs[i].dir, g_tabsw_query))
            g_tabsw_idx[n++] = i;
    }
    g_tabsw_count = n;
    if (g_tabsw_sel >= n) g_tabsw_sel = (n > 0) ? n - 1 : 0;
    if (g_tabsw_sel < 0)  g_tabsw_sel = 0;

    float pw = 240.0f * dpi, fieldh = lh + 16.0f * dpi, rowh = 42.0f * dpi, padv = 6.0f * dpi;
    int   shown = n < 12 ? n : 12;
    float listh = (n == 0) ? rowh : (float)shown * rowh;
    float ph = padv + fieldh + 1.0f + 4.0f * dpi + listh + padv;
    // Bord droit aligne sur la pastille de survol du chevron (right_x, calcule par main.c).
    float px = right_x - pw, py = (float)LEAF_TAB_H + 2.0f * dpi;
    if (px < 4.0f) px = 4.0f;
    g_tabsw_x0 = px; g_tabsw_y0 = py; g_tabsw_x1 = px + pw; g_tabsw_y1 = py + ph; g_tabsw_rowh = rowh;

    // Carte : ombre + bordure + fond.
    push_shadow(&g_small_arena, px, py + 3.0f, pw, ph, 6.0f, 16.0f, 0.22f, 0, 0, (float)w, (float)h);
    Color brd = th->text_faint; brd.a = 0.45f;
    push_rect(&g_small_arena, px, py, pw, ph, COL(brd), 6.0f, 0, 0, (float)w, (float)h);
    push_rect(&g_small_arena, px + 1.0f, py + 1.0f, pw - 2.0f, ph - 2.0f, COL(th->menu_bg), 5.0f, 0, 0, (float)w, (float)h);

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
    // Surbrillance de la SELECTION (derriere le texte), comme le champ de filtre.
    if (ef_has_sel(&g_tabsw_ef)) {
        float sx0 = qx + tx_prefix_width(f, g_tabsw_query, ef_sel_lo(&g_tabsw_ef));
        float sx1 = qx + tx_prefix_width(f, g_tabsw_query, ef_sel_hi(&g_tabsw_ef));
        push_rect(&g_small_arena, sx0, fcy - lh * 0.5f, sx1 - sx0, lh, COL(th->accent), 0, px, py, pw, ph);
    }
    // Texte saisi (ou placeholder).
    if (g_tabsw_query[0])
        font_emit_text(&g_small_arena, f, g_tabsw_query, qx, fcy - lh * 0.5f, COL(th->text), px, py, pw, ph);
    else {
        char ph2[64]; snprintf(ph2, sizeof(ph2), "Rechercher %d onglet%s\xE2\x80\xA6", n, n > 1 ? "s" : "");
        font_emit_text(&g_small_arena, f, ph2, qx, fcy - lh * 0.5f, COL(th->text_faint), px, py, pw, ph);
    }
    // Curseur (toujours visible : on saisit dans ce champ).
    { float caretx = qx + tx_prefix_width(f, g_tabsw_query, g_tabsw_ef.caret);
      push_rect(&g_small_arena, caretx + 1.0f, fcy - lh * 0.5f, 1.5f * dpi, lh, COL(th->text), 0, px, py, pw, ph); }
    // Trait separateur sous le champ (#D8).
    // Etait un gris clair opaque (#D8D8D9), donc lumineux sur un fond sombre.
    { Color sep = th->separator;
      push_rect(&g_small_arena, px + 1.0f, fy + fieldh, pw - 2.0f, 1.0f, COL(sep), 0, px, py, pw, ph); }

    // Liste des onglets.
    float y = fy + fieldh + 1.0f + 4.0f * dpi; g_tabsw_listy = y;
    if (n == 0) {
        font_emit_text(&g_small_arena, f, "Aucun onglet", px + padv + 8.0f * dpi, y + (rowh - lh) * 0.5f, COL(th->text_faint), px, py, pw, ph);
        return;
    }
    for (int r = 0; r < shown; r++) {
        int i = g_tabsw_idx[r];
        float rx = px + 4.0f * dpi, rw = pw - 8.0f * dpi;
        int hov = mouse_over_tabsw() && g_mouse_y >= (int)y && g_mouse_y < (int)(y + rowh);
        if (hov) g_tabsw_sel = r;
        int selrow = (r == g_tabsw_sel);
        if (selrow)   // ligne selectionnee = bleu fort (comme une ligne fichier cliquee) + texte blanc
            push_rect(&g_small_arena, rx, y + 1.0f, rw, rowh - 2.0f, COL(th->accent), 6.0f, px, py, pw, ph);
        Color nmc = selrow ? (Color){ 1, 1, 1, 1 } : th->text;
        Color pcc = selrow ? (Color){ 1, 1, 1, 0.85f } : th->text_faint;
        float isz = 26.0f * dpi, ix = rx + 8.0f * dpi, iy = y + (rowh - isz) * 0.5f;
        float u0, v0, u1, v1;
        if (!places_drive_icon(g_tabs[i].dir, &u0, &v0, &u1, &v1) &&
            !places_known_icon(g_tabs[i].dir, &u0, &v0, &u1, &v1)) icons_get(g_tabs[i].dir, 1, 0, &u0, &v0, &u1, &v1);
        push_icon(&g_small_arena, ix, iy, isz, u0, v0, u1, v1, px, py, pw, ph);
        float lx = ix + isz + 10.0f * dpi, ny = y + (rowh - 2.0f * lh) * 0.5f;
        char nm[80]; tab_label(g_tabs[i].dir, nm, sizeof(nm));
        font_emit_text(&g_small_arena, f, nm, lx, ny, COL(nmc), px, py, pw, ph);
        font_emit_text(&g_small_arena, f, g_tabs[i].dir, lx, ny + lh, COL(pcc), px, py, pw, ph);
        y += rowh;
    }
}
