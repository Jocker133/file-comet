// app/netlogin.c -- connexion a un serveur avec un identifiant (voir netlogin.h).

#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "netlogin.h"
#include "app.h"           // g_hwnd, ef_clipboard_key
#include "ui_state.h"      // souris, clic, arenes, police, g_dirty
#include "ui_frame.h"      // ui_modal_field, g_hover_link
#include "i18n.h"
#include "ui.h"            // push_rect
#include "widgets.h"       // push_card, button_text, button_icon, push_checkbox, push_spinner
#include "field.h"         // field_text, field_frame
#include "editfield.h"
#include "fileops.h"       // fileops_paste_text
#include "glyphs.h"        // ICON_WIN_CLOSE
#include "utf8.h"          // utf8_wrap2
#include "unc.h"           // unc_connect_target
#include "neterr.h"
#include "netconn.h"

int g_nl_open = 0;

static char      s_target[600], s_hostname[300];
static char      s_conn_hostname[300];         // serveur de la connexion LANCEE (la carte peut changer)
static char      s_user[256], s_pass[256];
static EditField s_uef, s_pef;
static int       s_focus = 0;              // 0 = identifiant, 1 = mot de passe
static int       s_remember = 1;
static char      s_msg[600];               // motif du dernier echec ("" = aucun)
static float     s_cx, s_cy, s_cw, s_chh;  // carte de la derniere frame (souris)

static void nl_wipe(void) { SecureZeroMemory(s_pass, sizeof(s_pass)); ef_reset(&s_pef); }

static void nl_close(void) { nl_wipe(); g_nl_open = 0; g_dirty = 1; }

// Clic hors de la carte : elle ne se ferme que s'il n'y a rien a perdre -- un identifiant a moitie
// tape ne s'evanouit pas sur un clic egare.
void netlogin_close_request(void) { if (!s_user[0] && !s_pass[0] && !netconn_busy()) nl_close(); }

void netlogin_open(const char *dir) {
    if (!unc_connect_target(dir, s_target, (int)sizeof(s_target), s_hostname, (int)sizeof(s_hostname))) return;
    nl_wipe();
    s_user[0] = 0; ef_reset(&s_uef);
    s_focus = 0; s_msg[0] = 0;
    g_nl_open = 1; g_dirty = 1;
}

int netlogin_over(void) {
    return g_nl_open && g_mouse_x >= s_cx && g_mouse_x < s_cx + s_cw &&
           g_mouse_y >= s_cy && g_mouse_y < s_cy + s_chh;
}

static void nl_submit(void) {
    if (netconn_busy() || !s_user[0]) return;
    s_msg[0] = 0;
    snprintf(s_conn_hostname, sizeof(s_conn_hostname), "%s", s_hostname);
    netconn_start(s_target, s_hostname, s_user, s_pass, s_remember, g_hwnd);
    g_dirty = 1;
}

// L'echec dit dans les termes de l'ecran d'erreur : un refus d'identifiant devient « incorrect »
// (c'est celui qu'on vient de taper), le reste garde le constat du diagnostic.
static void nl_fail(unsigned long err) {
    StrId t = 0;
    switch (neterr_kind(err)) {
        case NETERR_LOGIN: case NETERR_DENIED: t = STR_NETLOGIN_BAD; break;
        case NETERR_GUEST:    t = STR_NETERR_GUEST;    break;
        case NETERR_SIGNING:  t = STR_NETERR_SIGNING;  break;
        case NETERR_SMB1:     t = STR_NETERR_SMB1;     break;
        case NETERR_CONFLICT: t = STR_NETERR_CONFLICT; break;
        case NETERR_NOHOST:   t = STR_NETERR_NOHOST;   break;
        case NETERR_NOSHARE:  t = STR_NETERR_NOSHARE;  break;
        case NETERR_DROPPED:  t = STR_NETERR_DROPPED;  break;
        default: break;
    }
    if (t) { snprintf(s_msg, sizeof(s_msg), "%s", tr(t)); return; }
    char code[64], sys[400];
    snprintf(code, sizeof(code), tr(STR_NETERR_CODE), err);
    if (neterr_system_text(err, sys, (int)sizeof(sys))) snprintf(s_msg, sizeof(s_msg), "%s \xE2\x80\x94 %s", code, sys);
    else                                                snprintf(s_msg, sizeof(s_msg), "%s", code);
}

int netlogin_pump(char *host, int cap) {
    unsigned long err = 0;
    if (!netconn_take(&err)) return 0;
    g_dirty = 1;
    if (err == 0) {
        snprintf(host, (size_t)cap, "%s", s_conn_hostname);
        if (g_nl_open) nl_close();
        return 1;
    }
    if (g_nl_open) {
        nl_fail(err);
        // Mot de passe refuse : on le retape en entier, le champ se vide et reprend la main.
        if (neterr_kind(err) == NETERR_LOGIN || neterr_kind(err) == NETERR_DENIED) { nl_wipe(); s_focus = 1; }
    }
    return 0;
}

// --- Mot de passe masque ---------------------------------------------------------------------
// Le champ montre une puce par caractere. L'edition se fait sur le vrai texte ; le dessin et la
// souris passent par le masque, ou chaque puce fait 3 octets -- d'ou les conversions d'offset.
#define NL_DOT "\xE2\x80\xA2"
static int cp_index(const char *s, int byte) {      // octet -> rang de caractere
    int n = 0;
    for (int i = 0; i < byte && s[i]; i++) if ((s[i] & 0xC0) != 0x80) n++;
    return n;
}
static int cp_byte(const char *s, int idx) {        // rang de caractere -> octet
    int i = 0, n = 0;
    for (; s[i]; i++) if ((s[i] & 0xC0) != 0x80) { if (n == idx) return i; n++; }
    return i;
}
static void mask_of(const char *s, char *out, int cap) {
    int k = 0;
    for (int i = 0; s[i] && k + 3 < cap; i++)
        if ((s[i] & 0xC0) != 0x80) { memcpy(out + k, NL_DOT, 3); k += 3; }
    out[k] = 0;
}

// --- Clavier ---------------------------------------------------------------------------------
int netlogin_key(unsigned vk, int ctrl, int shift, HWND hwnd) {
    if (!g_nl_open) return 0;
    if (vk == VK_ESCAPE) { nl_close(); return 1; }
    if (netconn_busy()) return 1;                    // la carte attend : rien ne se tape
    char *buf = s_focus ? s_pass : s_user;
    EditField *e = s_focus ? &s_pef : &s_uef;
    int cap = s_focus ? (int)sizeof(s_pass) : (int)sizeof(s_user);
    // Dans le mot de passe, un saut de MOT trahirait ou sont les espaces : il va au bout.
    int word = s_focus ? 0 : ctrl;
    switch (vk) {
        case VK_RETURN: nl_submit(); break;
        case VK_TAB:    s_focus = !s_focus; break;
        case VK_LEFT:   if (s_focus && ctrl) ef_home(e, shift); else ef_left (e, buf, word, shift); break;
        case VK_RIGHT:  if (s_focus && ctrl) ef_end(e, buf, shift); else ef_right(e, buf, word, shift); break;
        case VK_HOME:   ef_home(e, shift); break;
        case VK_END:    ef_end(e, buf, shift); break;
        case VK_DELETE: ef_delete(e, buf); s_msg[0] = 0; break;
        case 'A':       if (ctrl) ef_select_all(e, buf); break;
        case 'C': case 'X':
            // Un mot de passe ne sort pas par le presse-papiers.
            if (!s_focus) ef_clipboard_key(e, buf, cap, vk, ctrl, 0, hwnd);
            break;
        case 'V':
            if (ef_clipboard_key(e, buf, cap, vk, ctrl, 0, hwnd)) s_msg[0] = 0;
            break;
        default: break;
    }
    g_dirty = 1;
    return 1;
}

int netlogin_char(unsigned c) {
    if (!g_nl_open) return 0;
    if (netconn_busy()) return 1;
    char *buf = s_focus ? s_pass : s_user;
    EditField *e = s_focus ? &s_pef : &s_uef;
    int cap = s_focus ? (int)sizeof(s_pass) : (int)sizeof(s_user);
    if (c == '\b') { ef_backspace(e, buf); s_msg[0] = 0; }
    else if (c >= 32 && c != 127 && (c < 0xD800 || c > 0xDFFF)) { ef_insert_cp(e, buf, cap, c); s_msg[0] = 0; }
    g_dirty = 1;
    return 1;
}

// --- Dessin ----------------------------------------------------------------------------------
static const Color NL_RED = { 0.85f, 0.30f, 0.25f, 1.0f };

static float measure(void *ud, const char *s, int n) {
    char tmp[600];
    if (n > (int)sizeof(tmp) - 1) n = (int)sizeof(tmp) - 1;
    memcpy(tmp, s, (size_t)n); tmp[n] = 0;
    return font_text_width((Font *)ud, tmp);
}

// Un champ encadre, avec la souris : un clic y pose le curseur et lui donne la frappe.
static void nl_field(const Theme *th, int which, float x, float y, float w, float h, int busy, int *cnt) {
    float s = g_dpi_scale, tp = UI_FIELD_PAD_X * s;
    int focused = (s_focus == which) && !busy;
    field_frame(&g_frame_arena, th, x, y, w, h, focused, busy ? 0.6f : 1.0f, s_cx, s_cy, s_cw, s_chh, cnt);
    if (!busy) ui_modal_field(x, y, w, h);
    const char *hint = NULL;                        // le libelle est au-dessus du champ
    int hov = g_mouse_x >= x && g_mouse_x < x + w && g_mouse_y >= y && g_mouse_y < y + h;
    float relx = (float)g_mouse_x - (x + tp);
    if (which == 0) {
        if ((g_click || g_dblclick) && hov && !busy) {
            s_focus = 0;
            if (g_dblclick) ef_click_word(&s_uef, &g_font, s_user, relx);
            else            ef_click     (&s_uef, &g_font, s_user, relx);
            g_click = g_dblclick = 0; g_dirty = 1;
        }
        field_text(&g_frame_arena, &g_font, th, &s_uef, s_user, hint, x + tp, y, w - 2.0f * tp, h,
                   focused ? FIELD_FOCUS : 0, busy ? 0.6f : 1.0f, s_cx, s_cy, s_cw, s_chh, cnt);
        return;
    }
    char mask[sizeof(s_pass) * 3];
    mask_of(s_pass, mask, (int)sizeof(mask));
    EditField m = s_pef;
    m.caret = cp_index(s_pass, s_pef.caret) * 3;
    m.sel   = cp_index(s_pass, s_pef.sel) * 3;
    if ((g_click || g_dblclick) && hov && !busy) {
        s_focus = 1;
        if (g_dblclick) ef_select_all(&m, mask);    // pas de mots dans un mot de passe : tout
        else            ef_click(&m, &g_font, mask, relx);
        s_pef.caret = cp_byte(s_pass, m.caret / 3);
        s_pef.sel   = cp_byte(s_pass, m.sel / 3);
        g_click = g_dblclick = 0; g_dirty = 1;
    }
    field_text(&g_frame_arena, &g_font, th, &m, mask, hint, x + tp, y, w - 2.0f * tp, h,
               focused ? FIELD_FOCUS : 0, busy ? 0.6f : 1.0f, s_cx, s_cy, s_cw, s_chh, cnt);
    s_pef.scroll_x = m.scroll_x;
}

int netlogin_draw(const Theme *th, int w, int h) {
    if (!g_nl_open) return 0;
    int cnt = 0, busy = netconn_busy();
    float s = g_dpi_scale, lh = g_font.line_height;
    float pad = 20.0f * s, fh = 32.0f * s, bh = 32.0f * s, cbs = 16.0f * s;
    float lgap = 6.0f * s;                          // libelle -> son champ
    float cw = 480.0f * s;
    if (cw > (float)w - 48.0f * s) cw = (float)w - 48.0f * s;
    float iw = cw - 2.0f * pad;

    // Le motif d'un echec, sur trois lignes au plus : celui de Windows peut etre long.
    enum { MSG_MAX = 3 };
    char ml[MSG_MAX][256];
    int  nml = 0;
    if (busy) {
        snprintf(ml[0], sizeof(ml[0]), "%s", tr(STR_NETLOGIN_BUSY)); nml = 1;
    } else if (s_msg[0]) {
        const char *p = s_msg;
        while (*p && nml < MSG_MAX) {
            int nx = 0, cut = utf8_wrap2(p, iw, measure, &g_font, &nx);
            if (nml == MSG_MAX - 1 && p[nx]) { text_ellide(&g_font, ml[nml++], (int)sizeof(ml[0]), p, iw); break; }
            if (cut > (int)sizeof(ml[0]) - 1) cut = (int)sizeof(ml[0]) - 1;
            memcpy(ml[nml], p, (size_t)cut); ml[nml][cut] = 0;
            nml++;
            p += nx;
        }
    }

    float hh  = dialog_header_h(&g_font);
    float ch0 = pad + hh + 18.0f * s + (lh + lgap + fh) + 14.0f * s + (lh + lgap + fh) +
                22.0f * s + bh + pad;
    float ch  = ch0 + (nml ? 14.0f * s + (float)nml * lh : 0.0f);
    // Le haut se cale sur la carte SANS message : un message qui arrive l'allonge vers le bas, il
    // ne fait pas sauter les champs sous le curseur.
    s_cx = (float)(int)(((float)w - cw) * 0.5f);
    s_cy = (float)(int)(((float)h - ch0) * 0.38f);
    s_cw = cw; s_chh = ch;
    cnt += push_card(&g_frame_arena, th, &CARD_DIALOG, s_cx, s_cy, cw, ch, th->menu_bg, 1.0f,
                     0, 0, (float)w, (float)h);
    float x = s_cx + pad, y = s_cy + pad;

    // En-tete : le cadenas, « Se connecter a SERVEUR », et le compte qu'on attend.
    char title[400];
    snprintf(title, sizeof(title), tr(STR_NETLOGIN_TITLE), s_hostname);
    y += dialog_header(&g_frame_arena, &g_font, th, x, y, iw, ICON_LOCK, title, tr(STR_NETLOGIN_SUB),
                       s_cx, s_cy, cw, ch, &cnt);
    y += 18.0f * s;

    // Les champs, chacun sous son libelle.
    Color lc = busy ? th->text_faint : th->text_dim;
    cnt += font_emit_text(&g_frame_arena, &g_font, tr(STR_NETLOGIN_USER), x, y, COL(lc), s_cx, s_cy, cw, ch);
    y += lh + lgap;
    nl_field(th, 0, x, y, iw, fh, busy, &cnt);
    y += fh + 14.0f * s;
    cnt += font_emit_text(&g_frame_arena, &g_font, tr(STR_NETLOGIN_PASS), x, y, COL(lc), s_cx, s_cy, cw, ch);
    y += lh + lgap;
    nl_field(th, 1, x, y, iw, fh, busy, &cnt);
    y += fh;

    // Sous les champs : l'attente (rouet) ou le motif de l'echec.
    if (nml) {
        y += 14.0f * s;
        float tx = x;
        if (busy) {
            float r = 6.0f * s;
            cnt += push_spinner(&g_frame_arena, x + r, y + lh * 0.5f, r, th->accent,
                                (unsigned)GetTickCount64(), s_cx, s_cy, cw, ch);
            tx += 2.0f * r + 8.0f * s;
            g_dirty = 1;                                  // le rouet tourne
        }
        for (int i = 0; i < nml; i++) {
            cnt += font_emit_text(&g_frame_arena, &g_font, ml[i], tx, y, COL(busy ? th->text_dim : NL_RED),
                                  s_cx, s_cy, cw, ch);
            y += lh;
        }
    }

    // Pied : « Retenir » a gauche, Annuler / Se connecter a droite.
    float fy = s_cy + ch - pad - bh, left = 0.0f;
    int r = dialog_buttons(&g_frame_arena, &g_font, th, s_cx + cw - pad, fy, bh, tr(STR_NETLOGIN_GO),
                           (busy || !s_user[0]) ? BTN_DISABLED : 0, tr(STR_BM_CANCEL),
                           0, 0, (float)w, (float)h, &cnt, &left);
    {   // toute la ligne bascule, la case et son libelle
        const char *lbl = tr(STR_NETLOGIN_REMEMBER);
        float cy = fy + (bh - cbs) * 0.5f;
        char lb[200];
        text_ellide(&g_font, lb, (int)sizeof(lb), lbl, left - 12.0f * s - (x + cbs + 8.0f * s));
        float lw = cbs + 8.0f * s + font_text_width(&g_font, lb);
        int hov = !busy && g_mouse_x >= x && g_mouse_x < x + lw && g_mouse_y >= fy && g_mouse_y < fy + bh;
        if (hov) g_hover_link = 1;
        cnt += push_checkbox(&g_font, x, cy, cbs, s_remember, th, s_cx, s_cy, cw, ch);
        cnt += font_emit_text(&g_frame_arena, &g_font, lb, x + cbs + 8.0f * s, fy + (bh - lh) * 0.5f,
                              COL(busy ? th->text_faint : th->text), s_cx, s_cy, cw, ch);
        if (hov && g_click) { s_remember = !s_remember; g_click = 0; g_dirty = 1; }
    }
    if (r == 1) nl_submit();
    else if (r == 2) { nl_close(); return cnt; }

    // Un clic restant tombe dans la carte hors de tout element : il s'arrete ici.
    if ((g_click || g_dblclick) && netlogin_over()) g_click = g_dblclick = 0;
    return cnt;
}
