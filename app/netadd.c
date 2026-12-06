// app/netadd.c -- ajout d'un emplacement reseau (voir netadd.h).

#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "netadd.h"
#include "app.h"           // ef_clipboard_key
#include "ui_state.h"      // souris, clic, arenes, police, g_dirty
#include "ui_frame.h"      // ui_modal_field
#include "i18n.h"
#include "ui.h"
#include "widgets.h"       // push_card, dialog_header, dialog_buttons
#include "field.h"         // field_text, field_frame
#include "editfield.h"
#include "glyphs.h"        // ICON_NETWORK
#include "netloc.h"        // netloc_normalize, netloc_path_valid, netloc_find, netloc_add
#include "places.h"        // places_network_refresh
#include "settings.h"      // settings_mark_dirty

int g_netadd_open = 0;

static char      s_buf[1024];
static EditField s_ef;
static int       s_err = 0;                 // 0 = aucune, sinon STR_NET_ADD_BAD / STR_NET_ADD_DUP
static float     s_cx, s_cy, s_cw, s_chh;   // carte de la derniere frame (souris)

// Ouverture : champ VIDE et curseur remis a zero. Rouvrir sur le reste d'une tentative
// precedente ferait croire a une entree deja la.
void netadd_open(void) {
    s_buf[0] = 0; s_err = 0;
    ef_reset(&s_ef);
    g_netadd_open = 1; g_dirty = 1;
}

static void na_close(void) { g_netadd_open = 0; g_dirty = 1; }

// Clic hors de la carte : elle ne se ferme que s'il n'y a rien a perdre.
void netadd_close_request(void) { if (!s_buf[0]) na_close(); }

int netadd_over(void) {
    return g_netadd_open && g_mouse_x >= s_cx && g_mouse_x < s_cx + s_cw &&
           g_mouse_y >= s_cy && g_mouse_y < s_cy + s_chh;
}

static void na_submit(void) {
    char norm[1024];
    netloc_normalize(s_buf, norm, sizeof(norm));
    if (!netloc_path_valid(norm))    s_err = STR_NET_ADD_BAD;
    else if (netloc_find(norm) >= 0) s_err = STR_NET_ADD_DUP;
    else if (netloc_add(norm)) {
        places_network_refresh(); settings_mark_dirty();
        na_close();
    }
    g_dirty = 1;
}

// Toute frappe efface le motif d'un refus : le laisser affiche pendant qu'on corrige donnerait
// l'impression que la correction ne prend pas.
int netadd_key(unsigned vk, int ctrl, int shift, HWND hwnd) {
    if (!g_netadd_open) return 0;
    switch (vk) {
        case VK_ESCAPE: na_close(); return 1;
        case VK_RETURN: if (s_buf[0]) na_submit(); break;
        case VK_LEFT:   ef_left (&s_ef, s_buf, ctrl, shift); break;
        case VK_RIGHT:  ef_right(&s_ef, s_buf, ctrl, shift); break;
        case VK_HOME:   ef_home (&s_ef, shift); break;
        case VK_END:    ef_end  (&s_ef, s_buf, shift); break;
        case VK_DELETE: ef_delete(&s_ef, s_buf); s_err = 0; break;
        case 'A':       if (ctrl) ef_select_all(&s_ef, s_buf); break;
        case 'C': case 'X': case 'V':
            // Champ de CHEMIN : les guillemets d'une adresse collee sont retires. Le collage
            // compte ici : une adresse UNC se recopie d'un courriel plus souvent qu'elle ne se tape.
            if (ef_clipboard_key(&s_ef, s_buf, (int)sizeof(s_buf), vk, ctrl, 1, hwnd)) s_err = 0;
            break;
        default: break;
    }
    g_dirty = 1;
    return 1;
}

int netadd_char(unsigned c) {
    if (!g_netadd_open) return 0;
    if (c == '\b') { ef_backspace(&s_ef, s_buf); s_err = 0; }
    else if (c >= 32 && c != 127 && (c < 0xD800 || c > 0xDFFF)) {
        ef_insert_cp(&s_ef, s_buf, (int)sizeof(s_buf), c);
        s_err = 0;
    }
    g_dirty = 1;
    return 1;
}

static const Color NA_RED = { 0.85f, 0.30f, 0.25f, 1.0f };

int netadd_draw(const Theme *th, int w, int h) {
    if (!g_netadd_open) return 0;
    int cnt = 0;
    float s = g_dpi_scale, lh = g_font.line_height;
    float pad = 20.0f * s, fh = 32.0f * s, bh = 32.0f * s, lgap = 6.0f * s;
    // Assez large pour un chemin UNC realiste sans couvrir la fenetre.
    float cw = 480.0f * s;
    if (cw > (float)w - 48.0f * s) cw = (float)w - 48.0f * s;
    float iw = cw - 2.0f * pad;

    float hh  = dialog_header_h(&g_font);
    float ch0 = pad + hh + 18.0f * s + (lh + lgap + fh) + 22.0f * s + bh + pad;
    float ch  = ch0 + (s_err ? 10.0f * s + lh : 0.0f);
    // Le haut se cale sur la carte sans message : un refus l'allonge vers le bas.
    s_cx = (float)(int)(((float)w - cw) * 0.5f);
    s_cy = (float)(int)(((float)h - ch0) * 0.38f);
    s_cw = cw; s_chh = ch;
    cnt += push_card(&g_frame_arena, th, &CARD_DIALOG, s_cx, s_cy, cw, ch, th->menu_bg, 1.0f,
                     0, 0, (float)w, (float)h);
    float x = s_cx + pad, y = s_cy + pad;

    y += dialog_header(&g_frame_arena, &g_font, th, x, y, iw, ICON_NETWORK, tr(STR_NET_ADD_TITLE),
                       tr(STR_NET_ADD_SUB), s_cx, s_cy, cw, ch, &cnt);
    y += 18.0f * s;

    // Le champ, sous son libelle. Cadre accent : la carte capte le clavier, il a le focus.
    cnt += font_emit_text(&g_frame_arena, &g_font, tr(STR_NET_ADD_ADDR), x, y, COL(th->text_dim),
                          s_cx, s_cy, cw, ch);
    y += lh + lgap;
    field_frame(&g_frame_arena, th, x, y, iw, fh, 1, 1.0f, s_cx, s_cy, cw, ch, &cnt);
    ui_modal_field(x, y, iw, fh);
    float tp = UI_FIELD_PAD_X * s;
    if ((g_click || g_dblclick) && g_mouse_x >= x && g_mouse_x < x + iw && g_mouse_y >= y && g_mouse_y < y + fh) {
        float relx = (float)g_mouse_x - (x + tp);
        if (g_dblclick) ef_click_word(&s_ef, &g_font, s_buf, relx);
        else            ef_click     (&s_ef, &g_font, s_buf, relx);
        g_click = g_dblclick = 0; g_dirty = 1;
    }
    field_text(&g_frame_arena, &g_font, th, &s_ef, s_buf, tr(STR_NET_ADD_PH), x + tp, y, iw - 2.0f * tp, fh,
               FIELD_FOCUS, 1.0f, s_cx, s_cy, cw, ch, &cnt);
    y += fh;

    if (s_err) {
        y += 10.0f * s;
        char m[400];
        text_ellide(&g_font, m, (int)sizeof(m), tr((StrId)s_err), iw);
        cnt += font_emit_text(&g_frame_arena, &g_font, m, x, y, COL(NA_RED), s_cx, s_cy, cw, ch);
    }

    float fy = s_cy + ch - pad - bh;
    int r = dialog_buttons(&g_frame_arena, &g_font, th, s_cx + cw - pad, fy, bh, tr(STR_NET_ADD_GO),
                           s_buf[0] ? 0 : BTN_DISABLED, tr(STR_BM_CANCEL),
                           0, 0, (float)w, (float)h, &cnt, NULL);
    if (r == 1) na_submit();
    else if (r == 2) { na_close(); return cnt; }

    // Un clic restant tombe dans la carte hors de tout element : il s'arrete ici.
    if ((g_click || g_dblclick) && netadd_over()) g_click = g_dblclick = 0;
    return cnt;
}
