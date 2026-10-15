// ui/widgets.c — widgets de dessin immediate-mode (au-dessus des primitives de ui.c).
// Extrait de main.c (VERBATIM). Voir widgets.h.

#include <string.h>
#include <stdio.h>
#include "widgets.h"
#include "ui.h"          // push_rect
#include "ui_frame.h"    // etat de frame du kit : g_frame_arena, g_font, g_mouse_*, g_click...
#include "font.h"        // font_emit_icon*, font_text_width
#include "theme.h"       // Theme, Color, COL
#include "utf8.h"        // utf8_next
#include "glyphs.h"      // ICON_CHECK (push_checkbox)

// Les niveaux d'elevation. Chacun reprend les valeurs que portait deja la majorite de ses
// popups ; les ecarts entre popups d'un meme niveau n'avaient pas de raison d'etre.
const CardStyle CARD_TIP     = { 6.0f, 1, { { 2.0f, 10.0f, 0.20f } }, 0.50f };
// Bordure 0,42 : la valeur qui fixe le niveau -- elle donne un #D8D8D9 sur le fond
// #F8F8F8 (th->menu_bg) du menu de colonnes. Les autres popups etaient a 0,45 ou 0,50 sans raison.
const CardStyle CARD_POPUP   = { 6.0f, 1, { { 3.0f, 14.0f, 0.22f } }, 0.42f };
const CardStyle CARD_PALETTE = { 6.0f, 1, { { 4.0f, 22.0f, 0.28f } }, 0.45f };
// Grand panneau : bordure DISCRETE et ombre PROFONDE, pas l'inverse. Un panneau se detache par
// ce qu'il projette, pas par un trait qui le cerne : a 0,45 la bordure ressortait de 63 niveaux
// sur le fond, l'air d'une boite posee a plat. Coins nettement ronds : le coin doit se
// refermer sur 8 lignes, un rayon de 6 le faisait sur 3.
const CardStyle CARD_DIALOG  = { 9.0f, 1, { { 4.0f, 20.0f, 0.45f } }, 0.16f };
// Menu contextuel : profil d'un menu Windows (~211/255 a 2 px du bord, eteint vers 14 px),
// un halo diffus PLUS une ombre serree juste sous le bord ; une seule passe sortait trop pale.
const CardStyle CARD_MENU    = { 8.0f, 3, { { 5.0f, 20.0f, 0.85f }, { 3.0f, 10.0f, 0.80f },
                                            { 1.0f,  4.0f, 0.55f } }, 0.20f };

int push_card(Arena *a, const Theme *th, const CardStyle *st,
              float x, float y, float w, float h, Color bg, float opacity,
              float cx, float cy, float cw, float ch) {
    float s = g_dpi_scale, r = st->radius * s;
    int n = 0;
    for (int i = 0; i < st->nshadow && i < 3; i++)
        n += push_shadow(a, x, y + st->shadow[i].dy * s, w, h, r, st->shadow[i].blur * s,
                         st->shadow[i].alpha * opacity, cx, cy, cw, ch);
    Color edge = th->text_faint; edge.a = st->border_alpha * opacity;
    n += push_rect(a, x, y, w, h, COL(edge), r, cx, cy, cw, ch);
    // Fond en retrait d'UN pixel physique, rayon diminue d'autant : les deux arrondis restent
    // concentriques, la bordure garde la meme epaisseur dans les coins.
    bg.a *= opacity;
    n += push_rect(a, x + 1.0f, y + 1.0f, w - 2.0f, h - 2.0f, COL(bg), r > 1.0f ? r - 1.0f : 0.0f,
                   cx, cy, cw, ch);
    return n;
}

// Les styles. Chacun reprend les valeurs de la majorite de ses boutons : les pastilles des cartes
// mesuraient 24 a 29 px de haut selon le champ, pour des retraits de 2 ou 4 px choisis au cas par cas.
const ButtonStyle BTN_TOOLBAR    = { 0.0f, 0.0f, 4.0f, BTN_HOVER_ACCENT,  0 };
// Pastille EN RETRAIT : elle flotte dans sa cellule au lieu de toucher le cadre du groupe, c'est
// ce qui donne a la rangee son air ; pleine hauteur, collee au cadre, elle l'etouffe.
const ButtonStyle BTN_SEGMENT    = { 3.0f, 2.0f, 4.0f, BTN_HOVER_ACCENT,  0 };
const ButtonStyle BTN_CARD       = { 2.0f, 4.0f, 5.0f, BTN_HOVER_NEUTRAL, 1 };
// Fermer : le survol prend le rouge franc -- un rouge pale se lisait comme un bouton grise.
const ButtonStyle BTN_CARD_CLOSE = { 2.0f, 4.0f, 5.0f, BTN_HOVER_DANGER,  1 };
// Boutons de DIALOGUE, pleins au repos : l'action principale en accent (texte blanc, assombrie de
// 8 % au survol), l'autre en fond discret. Valeurs du dialogue "retirer ce marque-page ?".
const ButtonStyle BTN_PRIMARY    = { 0.0f, 0.0f, 5.0f, BTN_HOVER_ACCENT,  0, BTN_FILL_ACCENT };
const ButtonStyle BTN_SECONDARY  = { 0.0f, 0.0f, 5.0f, BTN_HOVER_NEUTRAL, 0, BTN_FILL_SUBTLE };

// --- Focus clavier ---
#define FOCUS_MAX 64
static FocusId s_focus;                       // element qui a le focus (0 : aucun)
static FocusId s_order[FOCUS_MAX], s_prev[FOCUS_MAX];
static int     s_norder, s_nprev;
static int     s_activate;                    // Entree/Espace en attente pour s_focus

void focus_frame_begin(void) {
    memcpy(s_prev, s_order, sizeof(FocusId) * (size_t)s_norder);
    s_nprev = s_norder;
    s_norder = 0;
}
// Une activation que personne n'a prise (l'element n'est plus dessine) ne doit pas survivre :
// elle cliquerait un bouton plus tard, sans qu'on ait rien appuye.
void focus_frame_end(void) { s_activate = 0; }

int focus_item(FocusId id) {
    if (!id) return 0;
    if (s_norder < FOCUS_MAX) s_order[s_norder++] = id;
    return id == s_focus;
}
void    focus_set(FocusId id) { s_focus = id; s_activate = 0; }
FocusId focus_get(void)       { return s_focus; }

// Tab entre deux frames : l'ordre est celui de la frame d'avant, la derniere dessinee. Un focus
// absent de cet ordre (rien n'avait le focus) part du premier element -- ou du dernier a rebours.
void focus_key_tab(int backwards) {
    if (s_nprev <= 0) return;
    int i = -1;
    for (int k = 0; k < s_nprev; k++) if (s_prev[k] == s_focus) { i = k; break; }
    if (i < 0) i = backwards ? 0 : s_nprev - 1;
    i = (i + (backwards ? s_nprev - 1 : 1)) % s_nprev;
    s_focus = s_prev[i];
}

int focus_key_activate(void) {
    for (int k = 0; k < s_nprev; k++)
        if (s_prev[k] == s_focus && s_focus) { s_activate = 1; return 1; }
    return 0;
}

int focus_activated(FocusId id) {
    if (!id || !s_activate || id != s_focus) return 0;
    s_activate = 0;
    return 1;
}

int focus_ring(Arena *a, const Theme *th, float x, float y, float w, float h, float radius,
               float clx, float cly, float clw, float clh) {
    float s = g_dpi_scale, o = 2.0f * s, r = radius * s + o;
    Color c = th->accent;
    return push_ring4(a, x - o, y - o, w + 2.0f * o, h + 2.0f * o, COL(c), r, r, r, r, 1.5f * s,
                      clx, cly, clw, clh);
}

int button_frame(Arena *a, const Theme *th, const ButtonStyle *st,
                 float x, float y, float w, float h, int flags, float opacity,
                 float clx, float cly, float clw, float clh, int *cnt, Color *content,
                 FocusId id) {
    float s = g_dpi_scale;
    int disabled = (flags & BTN_DISABLED) != 0, active = (flags & BTN_ACTIVE) != 0;
    int hov = !disabled && g_mouse_x >= x && g_mouse_x < x + w && g_mouse_y >= y && g_mouse_y < y + h;
    int focused = !disabled && focus_item(id);
    int n = 0;
    if (st->fill != BTN_FILL_NONE) {   // bouton plein : visible au repos, nuance au survol
        Color fill;
        if (st->fill == BTN_FILL_ACCENT) {
            fill = th->accent;
            if (hov) { fill.r *= 0.92f; fill.g *= 0.92f; fill.b *= 0.92f; }
        } else {
            fill = hov ? th->hover : th->text_faint;
            if (!hov) fill.a = 0.16f;
        }
        fill.a *= opacity;
        n += push_rect(a, x, y, w, h, COL(fill), st->radius * s, clx, cly, clw, clh);
    } else if (active || hov) {
        Color fill = active                            ? theme_hover_fill(th)
                   : (st->hover == BTN_HOVER_ACCENT)   ? theme_hover_fill(th)
                   : (st->hover == BTN_HOVER_NEUTRAL)  ? th->hover
                   : (Color){ 0.85f, 0.30f, 0.25f, 0.85f };
        fill.a *= opacity;
        float ix = st->inset_x * s, iy = st->inset_y * s;
        n += push_rect(a, x + ix, y + iy, w - 2.0f * ix, h - 2.0f * iy, COL(fill), st->radius * s,
                       clx, cly, clw, clh);
    }
    if (content) {
        // Indisponible : gris clair et transparent. Adouci au repos : gris a peine plus fonce que
        // l'indisponible (cliquable, mais discret) -- jamais noir avant le survol.
        Color c;
        if (disabled)                                   { c = th->text_faint; c.a = 0.45f; }
        else if ((hov && st->hover == BTN_HOVER_DANGER) || st->fill == BTN_FILL_ACCENT)
                                                        c = (Color){ 1.0f, 1.0f, 1.0f, 1.0f };
        else if (hov || active || !st->quiet)           c = th->text;
        else c = (Color){ th->text_faint.r * 0.7f + th->text.r * 0.3f,
                          th->text_faint.g * 0.7f + th->text.g * 0.3f,
                          th->text_faint.b * 0.7f + th->text.b * 0.3f, 1.0f };
        c.a *= opacity;
        *content = c;
    }
    if (focused) n += focus_ring(a, th, x, y, w, h, st->radius, clx, cly, clw, clh);
    if (cnt) *cnt += n;
    // Le 2e clic d'un double-clic compte comme un clic : un bouton ne connait pas le double-clic.
    // Entree / Espace sur le bouton qui a le focus valent un clic.
    int clicked = (hov && (g_click || g_dblclick)) || (focused && focus_activated(id));
    return (hov ? BTN_HOVERED : 0) | (clicked ? BTN_CLICKED : 0);
}

int button_icon(Arena *a, Font *f, const Theme *th, const ButtonStyle *st,
                float x, float y, float w, float h, unsigned int cp, float glyph_px,
                int flags, float opacity, float clx, float cly, float clw, float clh, int *cnt,
                FocusId id) {
    Color c;
    int r = button_frame(a, th, st, x, y, w, h, flags, opacity, clx, cly, clw, clh, cnt, &c, id);
    int n = font_emit_icon_sized(a, f, cp, x, y, w, h, glyph_px > 0.0f ? glyph_px : h * 0.65f,
                                 COL(c), clx, cly, clw, clh);
    if (cnt) *cnt += n;
    return r;
}

int button_text(Arena *a, Font *f, const Theme *th, const ButtonStyle *st,
                float x, float y, float w, float h, const char *txt,
                int flags, float opacity, float clx, float cly, float clw, float clh, int *cnt,
                FocusId id) {
    Color c;
    int r = button_frame(a, th, st, x, y, w, h, flags, opacity, clx, cly, clw, clh, cnt, &c, id);
    float tw = font_text_width(f, txt);
    int n = font_emit_text(a, f, txt, x + (w - tw) * 0.5f, y + (h - f->line_height) * 0.5f,
                           COL(c), clx, cly, clw, clh);
    if (cnt) *cnt += n;
    return r;
}

// Le fond reste celui de la barre : une teinte grise alourdit la rangee sans rien apporter. Ce qui
// fait respirer un groupe, c'est l'air autour de ses boutons ; le trait suffit a le delimiter.
void button_group(Arena *a, const Theme *th, float x, float y, float w, float h,
                  float clx, float cly, float clw, float clh, int *cnt) {
    Color edge = th->text_faint; edge.a = 0.55f;   // vise un gris ~#C6C6C7 sur fond clair
    int n = push_rect(a, x, y, w, h, COL(edge), 6.0f, clx, cly, clw, clh);
    n += push_rect(a, x + 1.0f, y + 1.0f, w - 2.0f, h - 2.0f, COL(th->panel), 5.0f, clx, cly, clw, clh);
    if (cnt) *cnt += n;
}

// --- Ligne de menu ---
// Surlignage : retrait lateral UI_MENU_SEL_X, et 1 px degage en haut et en bas -- deux lignes
// allumees l'une apres l'autre (survol, puis clavier) ne se touchent jamais.
Color menu_row(Arena *a, const Theme *th, float x, float w, float y, float h, int flags,
               float opacity, float clx, float cly, float clw, float clh, int *cnt) {
    float s = g_dpi_scale;
    int n = 0;
    if (!(flags & MENU_DISABLED) && (flags & (MENU_LIT | MENU_SOFT))) {
        Color fill = (flags & MENU_LIT) ? th->accent : theme_hover_fill(th);
        fill.a *= opacity;
        n += push_rect(a, x + UI_MENU_SEL_X * s, y + 1.0f * s, w - 2.0f * UI_MENU_SEL_X * s,
                       h - 2.0f * s, COL(fill), UI_MENU_SEL_R * s, clx, cly, clw, clh);
    }
    if (cnt) *cnt += n;
    Color c = (flags & MENU_DISABLED) ? th->text_faint
            : (flags & MENU_LIT)      ? (Color){ 1.0f, 1.0f, 1.0f, 1.0f }
            :                           th->text;
    c.a *= opacity;
    return c;
}

int menu_row_hover(float x, float w, float y, float h) {
    return (float)g_mouse_x >= x && (float)g_mouse_x < x + w &&
           (float)g_mouse_y >= y && (float)g_mouse_y < y + h;
}

void menu_sep(Arena *a, const Theme *th, float x, float w, float y, float opacity,
              float clx, float cly, float clw, float clh, int *cnt) {
    float s = g_dpi_scale;
    Color line = th->text_faint; line.a = 0.25f * opacity;
    int n = push_rect(a, x + UI_MENU_SEP_X * s, y + UI_H_MENU_SEP * s * 0.5f - 0.5f,
                      w - 2.0f * UI_MENU_SEP_X * s, 1.0f, COL(line), 0, clx, cly, clw, clh);
    if (cnt) *cnt += n;
}

float menu_icon_x(float x)             { return x + UI_MENU_ICON_X * g_dpi_scale; }
float menu_label_x(float x, int icons) { return x + (icons ? UI_MENU_ICON_X + UI_MENU_ICON_W : UI_MENU_LABEL_X) * g_dpi_scale; }
float menu_right_x(float x, float w)   { return x + w - UI_MENU_PAD_R * g_dpi_scale; }

// Dessine un bouton de barre d'outils (fond + glyphe centre). Ajoute ses shapes a
// *pcount et renvoie 1 s'il est clique cette frame (seulement s'il est actif).
// Fleches de navigation FINES (tige ~11px epaisse de 2px,
// tete en chevron de ~4.5px a 45 deg). dir : 0 = gauche, 1 = droite, 2 = haut.
int draw_nav_arrow(Arena *a, float cx, float cy, int dir, Color ink,
                   float clx, float cly, float clw, float clh) {
    int n = 0;
    float s = g_dpi_scale;
    float half = 5.5f * s, head = 4.5f * s, ts = 1.5f * s, th2 = 0.9f * s;
    cx = (float)(int)(cx + 0.5f); cy = (float)(int)(cy + 0.5f);   // ancre au pixel : tige 2px nette
    if (dir == 2) {   // haut
        n += push_line(a, cx, cy - half, cx, cy + half, ts, ink.r, ink.g, ink.b, ink.a, clx, cly, clw, clh);
        n += push_line(a, cx, cy - half, cx - head, cy - half + head, th2, ink.r, ink.g, ink.b, ink.a, clx, cly, clw, clh);
        n += push_line(a, cx, cy - half, cx + head, cy - half + head, th2, ink.r, ink.g, ink.b, ink.a, clx, cly, clw, clh);
    } else {          // gauche / droite
        float d = (dir == 0) ? -1.0f : 1.0f;
        float tipx = cx + d * half;
        n += push_line(a, cx - half, cy, cx + half, cy, ts, ink.r, ink.g, ink.b, ink.a, clx, cly, clw, clh);
        n += push_line(a, tipx, cy, tipx - d * head, cy - head, th2, ink.r, ink.g, ink.b, ink.a, clx, cly, clw, clh);
        n += push_line(a, tipx, cy, tipx - d * head, cy + head, th2, ink.r, ink.g, ink.b, ink.a, clx, cly, clw, clh);
    }
    return n;
}

// Croix fine (2 diagonales, ~9x9, trait ~1.3px).
int draw_cross_icon(Arena *a, float cx, float cy, Color ink,
                    float clx, float cly, float clw, float clh) {
    int n = 0;
    float s = g_dpi_scale, r = 4.3f * s, t = 0.75f * s;
    cx = (float)(int)(cx + 0.5f); cy = (float)(int)(cy + 0.5f);
    n += push_line(a, cx - r, cy - r, cx + r, cy + r, t, ink.r, ink.g, ink.b, ink.a, clx, cly, clw, clh);
    n += push_line(a, cx - r, cy + r, cx + r, cy - r, t, ink.r, ink.g, ink.b, ink.a, clx, cly, clw, clh);
    return n;
}

int toolbar_button(const Theme *th, float x, float y, float bw, float bh,
                          unsigned int icon_cp, int enabled,
                          float clx, float cly, float clw, float clh, int *pcount) {
    // Pas de curseur "main" sur les boutons de barre d'outils : on garde la fleche standard.
    // Fond seulement au survol (plat au repos, facon native) : plus propre que des boites.
    int st = button_frame(&g_frame_arena, th, &BTN_TOOLBAR, x, y, bw, bh, enabled ? 0 : BTN_DISABLED,
                          1.0f, clx, cly, clw, clh, pcount, NULL, 0);
    Color tc = enabled ? th->text : th->text_faint;
    // Icone vectorielle (police d'icones) centree dans le bouton.
    // Glyphe REDUIT (~13px) : les fleches de nav natives sont plus petites que notre icon_em.
    // Fleches de navigation : dessinees MAIN (fines) ; le reste = glyphe d'icone.
    // Couleurs des fleches : gris clair si inactives, gris un peu plus fonce sinon (jamais noir).
    if (icon_cp == ICON_BACK || icon_cp == ICON_FORWARD || icon_cp == ICON_UP) {
        int dir = (icon_cp == ICON_BACK) ? 0 : (icon_cp == ICON_FORWARD) ? 1 : 2;
        Color ac = enabled ? (Color){ th->text_faint.r * 0.7f + th->text.r * 0.3f,
                                      th->text_faint.g * 0.7f + th->text.g * 0.3f,
                                      th->text_faint.b * 0.7f + th->text.b * 0.3f, 1.0f }
                           : (Color){ th->text_faint.r, th->text_faint.g, th->text_faint.b, 0.45f };
        *pcount += draw_nav_arrow(&g_frame_arena, x + bw * 0.5f, y + bh * 0.5f, dir, ac, clx, cly, clw, clh);
    } else
        *pcount += font_emit_icon_sized(&g_frame_arena, &g_font, icon_cp, x, y, bw, bh, bh * 0.65f,
                                        COL(tc), clx, cly, clw, clh);
    return (st & BTN_CLICKED) != 0;
}

// Dessine une case a cocher de cote `sz`. Cochee -> fond accent + coche ; sinon -> anneau.
int push_checkbox(Font *f, float x, float y, float sz, int checked, const Theme *th,
                         float clx, float cly, float clw, float clh) {
    int n = 0;
    if (checked) {
        n += push_rect(&g_frame_arena, x, y, sz, sz, COL(th->accent), 5.0f, clx, cly, clw, clh);
        n += font_emit_icon(&g_frame_arena, f, ICON_CHECK, x, y, sz, sz,
                            1.0f, 1.0f, 1.0f, 1.0f, clx, cly, clw, clh);
    } else {
        Color ring = th->text_faint; ring.a = 0.38f;   // contour FIN et clair (1px, ni trait fonce ni ombre)
        n += push_rect(&g_frame_arena, x, y, sz, sz, COL(ring), 5.0f, clx, cly, clw, clh);   // coins ARRONDIS
        n += push_rect(&g_frame_arena, x + 1.0f, y + 1.0f, sz - 2.0f, sz - 2.0f,
                       COL(th->panel), 4.0f, clx, cly, clw, clh);   // interieur blanc (anneau de 1px seulement)
    }
    return n;
}

#define SWITCH_SPEED 25.0f   // ease-out : ~120 ms pour traverser la piste

void toggle_switch(Arena *a, const Theme *th, float x, float y, int on, float *t, float opacity,
                   float clx, float cly, float clw, float clh, int *cnt) {
    float s = g_dpi_scale, k = on ? 1.0f : 0.0f;
    if (t) {
        if (*t < 0.0f || *t > 1.0f) *t = k;
        else if (ui_anim(t, k, SWITCH_SPEED, 0.01f)) g_dirty = 1;
        k = *t;
    }
    float w = UI_W_SWITCH * s, h = UI_H_SWITCH * s, p = UI_SWITCH_PAD * s, d = h - 2.0f * p;
    // Piste : du gris (eteint) a l'accent (allume), en suivant le bouton.
    Color off = th->text_faint; off.a = 0.55f;
    Color trk = { off.r + (th->accent.r - off.r) * k, off.g + (th->accent.g - off.g) * k,
                  off.b + (th->accent.b - off.b) * k, (off.a + (1.0f - off.a) * k) * opacity };
    int n = push_rect(a, x, y, w, h, COL(trk), h * 0.5f, clx, cly, clw, clh);
    n += push_rect(a, x + p + (w - d - 2.0f * p) * k, y + p, d, d, 1.0f, 1.0f, 1.0f, opacity, d * 0.5f,
                   clx, cly, clw, clh);
    if (cnt) *cnt += n;
}

// Tronque `src` (UTF-8) pour tenir dans `maxw` px ; ajoute "..." si coupe. Ecrit dans out (cap octets).
void name_ellide(char *out, int cap, const char *src, float maxw) {
    text_ellide(&g_font, out, cap, src, maxw);
}

void text_ellide(Font *f, char *out, int cap, const char *src, float maxw) {
    if (font_text_width(f, src) <= maxw || cap < 8) { snprintf(out, (size_t)cap, "%s", src); return; }
    float ew = font_text_width(f, "...");
    char tmp[512]; int len = 0;
    for (int i = 0; src[i] && len < (int)sizeof(tmp) - 6 && len < cap - 6; ) {
        int j = utf8_next(src, i);
        if (j <= i) break;
        int adv = j - i;
        memcpy(tmp + len, src + i, (size_t)adv);
        tmp[len + adv] = 0;
        if (font_text_width(f, tmp) > maxw - ew) { tmp[len] = 0; break; }
        len += adv; i = j;
    }
    snprintf(out, (size_t)cap, "%s...", tmp);
}

// Dessine une petite loupe : un anneau (disque plein `c` + disque interieur `bg`)
// + un manche en "escalier" (3 carres en diagonale). Renvoie le nb de shapes.
int push_search_icon(Arena *a, float x, float y, float sz, Color c, Color bg,
                            float cx, float cy, float cw, float ch) {
    int n = 0;
    float d = sz * 0.66f;     // diametre de la lentille
    float t = 1.5f * g_dpi_scale;   // epaisseur de l'anneau
    n += push_rect(a, x, y, d, d, COL(c), d * 0.5f, cx, cy, cw, ch);
    n += push_rect(a, x + t, y + t, d - 2 * t, d - 2 * t, COL(bg), (d - 2 * t) * 0.5f, cx, cy, cw, ch);
    float hx = x + d - t, hy = y + d - t, step = sz * 0.14f, hs = 2.2f * g_dpi_scale;
    for (int i = 0; i < 3; i++)
        n += push_rect(a, hx + i * step, hy + i * step, hs, hs, COL(c), 1.0f * g_dpi_scale, cx, cy, cw, ch);
    return n;
}

// Dessine une petite "arborescence" : un tronc vertical + deux branches vers des
// noeuds. Sert d'icone du bouton "recherche dans les sous-dossiers".
int push_tree_icon(Arena *a, float x, float y, float sz, Color c,
                          float cx, float cy, float cw, float ch) {
    int n = 0;
    float t = 1.4f;
    n += push_rect(a, x, y, t, sz, COL(c), 0, cx, cy, cw, ch);               // tronc
    float by1 = y + sz * 0.30f, by2 = y + sz * 0.78f, bx = x + t, bw = sz * 0.42f;
    n += push_rect(a, bx, by1, bw, t, COL(c), 0, cx, cy, cw, ch);            // branche haute
    n += push_rect(a, bx, by2, bw, t, COL(c), 0, cx, cy, cw, ch);            // branche basse
    float ns = sz * 0.26f, nx = x + t + bw;
    n += push_rect(a, nx, by1 - ns * 0.5f + t * 0.5f, ns, ns, COL(c), 1.5f, cx, cy, cw, ch);
    n += push_rect(a, nx, by2 - ns * 0.5f + t * 0.5f, ns, ns, COL(c), 1.5f, cx, cy, cw, ch);
    return n;
}

// Spinner anime facon "chase dots" : 8 points en cercle dont la luminosite tourne avec
// le temps. Le renderer ne dessine que des rects (pas de rotation), donc on simule la
// rotation en faisant tourner le point le plus brillant. `tick` = millisecondes.
int push_spinner(Arena *a, float cx_, float cy_, float radius, Color c, unsigned tick,
                        float clx, float cly, float clw, float clh) {
    static const float DX[8] = { 0.000f, 0.707f, 1.000f, 0.707f, 0.000f, -0.707f, -1.000f, -0.707f };
    static const float DY[8] = { -1.000f, -0.707f, 0.000f, 0.707f, 1.000f, 0.707f, 0.000f, -0.707f };
    int n = 0;
    int head = (int)((tick / 90u) % 8u);        // la tete avance d'un point toutes les 90 ms
    float dot = radius * 0.55f;
    for (int i = 0; i < 8; i++) {
        int behind = (head - i + 8) % 8;        // 0 = tete (point le plus brillant)
        float a01 = 1.0f - (float)behind / 8.0f;
        Color cc = c; cc.a = c.a * (0.15f + 0.85f * a01);
        float px = cx_ + DX[i] * radius - dot * 0.5f;
        float py = cy_ + DY[i] * radius - dot * 0.5f;
        n += push_rect(a, px, py, dot, dot, COL(cc), dot * 0.5f, clx, cly, clw, clh);
    }
    return n;
}
