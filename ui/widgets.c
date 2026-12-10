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

int push_rect_outlined(Arena *a, float x, float y, float w, float h, Color edge, Color fill,
                       float radius, float cx, float cy, float cw, float ch) {
    int n = push_rect(a, x, y, w, h, COL(edge), radius, cx, cy, cw, ch);
    n += push_rect(a, x + 1.0f, y + 1.0f, w - 2.0f, h - 2.0f, COL(fill), radius > 1.0f ? radius - 1.0f : 0.0f,
                   cx, cy, cw, ch);
    return n;
}

int push_card(Arena *a, const Theme *th, const CardStyle *st,
              float x, float y, float w, float h, Color bg, float opacity,
              float cx, float cy, float cw, float ch) {
    float s = g_dpi_scale, r = st->radius * s * theme_round(th);
    int n = 0;
    for (int i = 0; i < st->nshadow && i < 3; i++)
        n += push_shadow(a, x, y + st->shadow[i].dy * s, w, h, r, st->shadow[i].blur * s,
                         st->shadow[i].alpha * opacity, cx, cy, cw, ch);
    Color edge = th->text_faint; edge.a = st->border_alpha;
    if (th->card_edge.a > 0.0f) edge = th->card_edge;   // bordure propre au theme (nette, opaque)
    edge.a *= opacity;
    bg.a *= opacity;
    n += push_rect_outlined(a, x, y, w, h, edge, bg, r, cx, cy, cw, ch);
    return n;
}

// Les styles. Chacun reprend les valeurs de la majorite de ses boutons : les pastilles des cartes
// mesuraient 24 a 29 px de haut selon le champ, pour des retraits de 2 ou 4 px choisis au cas par cas.
// Barre d'outils : agit au RELACHEMENT, comme les boutons de la fenetre (precedent, suivant,
// parent...) -- appuyer, se raviser et glisser ailleurs ne fait rien.
const ButtonStyle BTN_TOOLBAR    = { 0.0f, 0.0f, 4.0f, BTN_HOVER_ACCENT,  0, BTN_FILL_NONE, 1 };
// Pastille EN RETRAIT : elle flotte dans sa cellule au lieu de toucher le cadre du groupe, c'est
// ce qui donne a la rangee son air ; pleine hauteur, collee au cadre, elle l'etouffe.
const ButtonStyle BTN_SEGMENT    = { 3.0f, 2.0f, 4.0f, BTN_HOVER_ACCENT,  0 };
const ButtonStyle BTN_CARD       = { 2.0f, 4.0f, 5.0f, BTN_HOVER_NEUTRAL, 1 };
// Fermer : le survol prend le rouge franc -- un rouge pale se lisait comme un bouton grise.
const ButtonStyle BTN_CARD_CLOSE = { 2.0f, 4.0f, 5.0f, BTN_HOVER_DANGER,  1, BTN_FILL_NONE, 1 };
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

int button_press_release(unsigned key, int hov) {
    if (!key) key = 1;
    if (hov && (g_click || g_dblclick)) {   // l'appui est au bouton : rien d'autre ne le prend
        g_btn_armed = key;
        g_click = 0; g_dblclick = 0;
        return 0;
    }
    return hov && g_release && g_btn_armed == key;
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
            // Indisponible : le bouton QUITTE l'accent (fond neutre, comme Windows) -- un texte
            // estompe sur l'accent plein ne se lisait plus, et un accent estompe change de sens
            // d'un theme a l'autre (bleu pale sur blanc).
            if (disabled) { fill = th->text_faint; fill.a = 0.14f; }
        } else {
            fill = hov ? th->hover : th->text_faint;
            if (!hov) fill.a = 0.16f;
        }
        fill.a *= opacity;
        n += push_rect(a, x, y, w, h, COL(fill), st->radius * s * theme_round(th), clx, cly, clw, clh);
    } else if (active || hov) {
        Color fill = active                            ? theme_hover_fill(th)
                   : (st->hover == BTN_HOVER_ACCENT)   ? theme_hover_fill(th)
                   : (st->hover == BTN_HOVER_NEUTRAL)  ? th->hover
                   : (Color){ 0.85f, 0.30f, 0.25f, 0.85f };
        fill.a *= opacity;
        float ix = st->inset_x * s, iy = st->inset_y * s;
        n += push_rect(a, x + ix, y + iy, w - 2.0f * ix, h - 2.0f * iy, COL(fill), st->radius * s * theme_round(th),
                       clx, cly, clw, clh);
    }
    if (content) {
        // Indisponible : gris clair et transparent. Adouci au repos : gris a peine plus fonce que
        // l'indisponible (cliquable, mais discret) -- jamais noir avant le survol.
        Color c;
        if (disabled && st->fill == BTN_FILL_ACCENT)    c = th->text_faint;   // sur le fond neutre : lisible
        else if (disabled)                              { c = th->text_faint; c.a = 0.45f; }
        else if ((hov && st->hover == BTN_HOVER_DANGER) || st->fill == BTN_FILL_ACCENT)
                                                        c = (Color){ 1.0f, 1.0f, 1.0f, 1.0f };
        else if (hov || active || !st->quiet)           c = th->text;
        else c = (Color){ th->text_faint.r * 0.7f + th->text.r * 0.3f,
                          th->text_faint.g * 0.7f + th->text.g * 0.3f,
                          th->text_faint.b * 0.7f + th->text.b * 0.3f, 1.0f };
        c.a *= opacity;
        *content = c;
    }
    if (focused) n += focus_ring(a, th, x, y, w, h, st->radius * theme_round(th), clx, cly, clw, clh);
    if (cnt) *cnt += n;
    // Le 2e clic d'un double-clic compte comme un clic : un bouton ne connait pas le double-clic.
    // Entree / Espace sur le bouton qui a le focus valent un clic.
    int clicked;
    if (st->on_release && !disabled) {
        // Mode immediat : le bouton n'a pas d'objet ou garder son etat. Il se reconnait d'une
        // frame a l'autre a sa cellule (et son style) ; une carte ne bouge pas sous un clic tenu.
        unsigned key = 2166136261u;
        int k4[4] = { (int)x, (int)y, (int)w, (int)h };
        for (int i = 0; i < 4; i++) key = (key ^ (unsigned)k4[i]) * 16777619u;
        key = (key ^ (unsigned)(size_t)st) * 16777619u;
        clicked = button_press_release(key, hov) || (focused && focus_activated(id));
    } else
        clicked = (hov && (g_click || g_dblclick)) || (focused && focus_activated(id));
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
    if (th->card_edge.a > 0.0f) edge = th->card_edge;
    float r = 6.0f * theme_round(th);
    int n = push_rect(a, x, y, w, h, COL(edge), r, clx, cly, clw, clh);
    n += push_rect(a, x + 1.0f, y + 1.0f, w - 2.0f, h - 2.0f, COL(th->panel), r - 1.0f, clx, cly, clw, clh);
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
        Color fill = (flags & MENU_LIT) ? (th->lit_soft ? th->accent_dim : th->accent)
                   : th->lit_soft ? th->hover : theme_hover_fill(th);
        fill.a *= opacity;
        n += push_rect(a, x + UI_MENU_SEL_X * s, y + 1.0f * s, w - 2.0f * UI_MENU_SEL_X * s,
                       h - 2.0f * s, COL(fill), UI_MENU_SEL_R * s * theme_round(th), clx, cly, clw, clh);
    }
    if (cnt) *cnt += n;
    Color c = (flags & MENU_DISABLED) ? th->text_faint
            : (flags & MENU_LIT)      ? (th->lit_soft ? th->accent : (Color){ 1.0f, 1.0f, 1.0f, 1.0f })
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
// Fleches de navigation FINES (tige ~11px, tete en chevron de ~4.5px a 45 deg). Trait de la
// tete = celui de la croix fine (draw_cross_icon) : les deux glyphes voisinent dans les memes
// barres. dir : 0 = gauche, 1 = droite, 2 = haut.
int draw_nav_arrow(Arena *a, float cx, float cy, int dir, Color ink,
                   float clx, float cly, float clw, float clh) {
    int n = 0;
    float s = g_dpi_scale;
    float half = 5.5f * s, head = 4.5f * s, ts = 1.0f * s, th2 = 0.75f * s;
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

// Couleurs des controles, MELANGEES dans l'espace sRGB du theme puis posees opaques : notre
// melange GPU est gamma-correct, un alpha y donnerait une autre teinte selon le fond. Fond du
// controle = 16,5 % du texte sur le fond, lisere = 24 %.
static Color ctl_mix(Color a, Color b, float t) {
    Color c = { a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, 1.0f };
    return c;
}
#define CTL_FILL   0.165f
#define CTL_BORDER 0.24f
// Survol, appui, pouce : meme lissage que le reste du kit (la moitie du chemin en ~18 ms).
#define CTL_SPEED  38.0f

// Le POUCE d'un interrupteur, de diametre `d`, centre en (kx, ky). Allume : clair, coche de la
// teinte du pouce eteint ; eteint : l'inverse, avec une croix.
static int switch_knob(Arena *a, float kx, float ky, float d, int on, Color knob_on, Color knob_off,
                       float opacity, float clx, float cly, float clw, float clh) {
    Color kc = on ? knob_on : knob_off, ic = on ? knob_off : knob_on;
    int n = push_rect(a, kx - d * 0.5f, ky - d * 0.5f, d, d, kc.r, kc.g, kc.b, opacity, d * 0.5f, clx, cly, clw, clh);
    float u = d / UI_SWITCH_KNOB;   // les pictos suivent la taille du pouce
    // Epaisseurs passees a push_line : son antialiasing s'ajoute AU-DELA de la demi-epaisseur
    // (un pixel de plus a l'oeil), d'ou 0,25 pour un trait vu a ~1,25 px et 0,5 pour ~1,5 px.
    if (on) {
        n += push_line(a, kx - 3.5f * u, ky - 0.3f * u, kx - 1.3f * u, ky + 1.9f * u, 0.5f * u,
                       ic.r, ic.g, ic.b, opacity, clx, cly, clw, clh);
        n += push_line(a, kx - 1.3f * u, ky + 1.9f * u, kx + 3.4f * u, ky - 2.6f * u, 0.5f * u,
                       ic.r, ic.g, ic.b, opacity, clx, cly, clw, clh);
    } else {
        n += push_line(a, kx - 2.5f * u, ky - 2.5f * u, kx + 2.5f * u, ky + 2.5f * u, 0.25f * u,
                       ic.r, ic.g, ic.b, opacity, clx, cly, clw, clh);
        n += push_line(a, kx - 2.5f * u, ky + 2.5f * u, kx + 2.5f * u, ky - 2.5f * u, 0.25f * u,
                       ic.r, ic.g, ic.b, opacity, clx, cly, clw, clh);
    }
    return n;
}

void toggle_switch(Arena *a, const Theme *th, float x, float y, int on, int hot, float *t, float *grow,
                   Color bg, float opacity, float clx, float cly, float clw, float clh, int *cnt) {
    float s = g_dpi_scale, k = on ? 1.0f : 0.0f, gk = hot ? 1.0f : 0.0f;
    if (t) {
        if (*t < 0.0f || *t > 1.0f) *t = k;
        else if (ui_anim(t, k, CTL_SPEED, 0.01f)) g_dirty = 1;
        k = *t;
    }
    if (grow) {
        if (*grow < 0.0f || *grow > 1.0f) *grow = gk;
        else if (ui_anim(grow, gk, CTL_SPEED, 0.01f)) g_dirty = 1;
        gk = *grow;
    }
    float w = UI_W_SWITCH * s, h = UI_H_SWITCH * s, r = h * 0.5f;
    Color knob_on = th->text, knob_off = ctl_mix(bg, th->text, 0.43f);
    int n = 0;
    // Piste : sa couleur suit l'ETAT (pas le pouce) -- elle bascule d'un coup, seul le pouce glisse.
    if (on) {
        n += push_rect(a, x, y, w, h, th->accent.r, th->accent.g, th->accent.b, opacity, r, clx, cly, clw, clh);
    } else {
        Color bd = ctl_mix(bg, th->text, CTL_BORDER), fl = ctl_mix(bg, th->text, CTL_FILL);
        n += push_rect(a, x, y, w, h, bd.r, bd.g, bd.b, opacity, r, clx, cly, clw, clh);
        n += push_rect(a, x + 1.0f, y + 1.0f, w - 2.0f, h - 2.0f, fl.r, fl.g, fl.b, opacity, r - 1.0f,
                       clx, cly, clw, clh);
    }
    // Pouce : centre dans l'arrondi du bout, de 16 a 18 px sous la souris.
    float d = (UI_SWITCH_KNOB + (UI_SWITCH_KNOB_HOT - UI_SWITCH_KNOB) * gk) * s;
    n += switch_knob(a, x + r + (w - h) * k, y + r, d, on, knob_on, knob_off, opacity, clx, cly, clw, clh);
    if (cnt) *cnt += n;
}

void switch_box(Arena *a, const Theme *th, float x, float y, float sz, int on, int hot,
                Color bg, float opacity, float clx, float cly, float clw, float clh, int *cnt) {
    Color knob_on = th->text, knob_off = ctl_mix(bg, th->text, 0.43f);
    float d = hot ? sz * (UI_SWITCH_KNOB_HOT / UI_SWITCH_KNOB) : sz;   // grossit comme sur la piste
    int n = switch_knob(a, x + sz * 0.5f, y + sz * 0.5f, d, on, knob_on, knob_off, opacity, clx, cly, clw, clh);
    if (cnt) *cnt += n;
}

float stepper_box_w(Font *f, const char *val) {
    float s = g_dpi_scale, vw = font_text_width(f, val) + 16.0f * s;
    if (vw < UI_W_STEPPER_VAL * s) vw = UI_W_STEPPER_VAL * s;
    return vw + 2.0f * UI_W_STEPPER_BTN * s;
}

int stepper_box(Arena *a, Font *f, const Theme *th, float x, float y, const char *val, int hot, int held,
                float *anim, Color bg, float opacity, float clx, float cly, float clw, float clh, int *cnt) {
    float s = g_dpi_scale, w = stepper_box_w(f, val), h = UI_H_STEPPER * s, bw = UI_W_STEPPER_BTN * s;
    int over = -1;
    if (g_mouse_y >= (int)y && g_mouse_y < (int)(y + h)) {
        if      (g_mouse_x >= (int)x && g_mouse_x < (int)(x + bw))         over = 0;
        else if (g_mouse_x >= (int)(x + w - bw) && g_mouse_x < (int)(x + w)) over = 1;
    }
    if (!hot) over = -1;
    Color bd = ctl_mix(bg, th->text, CTL_BORDER), base = ctl_mix(bg, th->text, CTL_FILL);
    float rr = theme_round(th), ri = 4.0f * s * rr;   // arrondis : ceux du theme
    if (ri > h * 0.5f - 1.0f) ri = h * 0.5f - 1.0f;
    int n = push_rect(a, x, y, w, h, bd.r, bd.g, bd.b, opacity, ri + 1.0f, clx, cly, clw, clh);
    for (int i = 0; i < 2; i++) {
        // anim[2i] = survol, anim[2i+1] = appui. Survol : 35 % d'accent ; appui : l'accent plein.
        float *hv = &anim[2 * i], *pr = &anim[2 * i + 1];
        if (ui_anim(hv, over == i ? 1.0f : 0.0f, CTL_SPEED, 0.005f)) g_dirty = 1;
        if (ui_anim(pr, over == i && held ? 1.0f : 0.0f, CTL_SPEED, 0.005f)) g_dirty = 1;
        float mixv = 0.35f * *hv;
        mixv += (1.0f - mixv) * *pr;
        Color fc = ctl_mix(base, th->accent, mixv);
        float bx = i == 0 ? x + 1.0f : x + w - bw;   // le lisere exterieur reste visible
        n += push_rect4(a, bx, y + 1.0f, bw - 1.0f, h - 2.0f, fc.r, fc.g, fc.b, opacity,
                        i == 0 ? ri : 0.0f, i == 0 ? 0.0f : ri,
                        i == 0 ? 0.0f : ri, i == 0 ? ri : 0.0f, clx, cly, clw, clh);
        // Signe : traits de 2 px, texte a 59 % sur le bouton ; le croisement du + double la
        // couverture (deux traits translucides superposes), d'ou un centre plus clair.
        Color g1 = ctl_mix(fc, th->text, 0.59f), g2 = ctl_mix(fc, th->text, 0.83f);
        float cx = bx + (bw - 1.0f) * 0.5f, cy = y + h * 0.5f, t = 2.0f * s;
        if (i == 0) {
            float l = 9.0f * s;
            n += push_rect(a, cx - l * 0.5f, cy - t * 0.5f, l, t, g1.r, g1.g, g1.b, opacity, 0, clx, cly, clw, clh);
        } else {
            float l = 10.5f * s;
            n += push_rect(a, cx - l * 0.5f, cy - t * 0.5f, l, t, g1.r, g1.g, g1.b, opacity, 0, clx, cly, clw, clh);
            n += push_rect(a, cx - t * 0.5f, cy - l * 0.5f, t, l, g1.r, g1.g, g1.b, opacity, 0, clx, cly, clw, clh);
            n += push_rect(a, cx - t * 0.5f, cy - t * 0.5f, t, t, g2.r, g2.g, g2.b, opacity, 0, clx, cly, clw, clh);
        }
    }
    // Case de la valeur : le fond de la carte, entre les deux filets du lisere.
    n += push_rect(a, x + bw, y + 1.0f, w - 2.0f * bw, h - 2.0f, bg.r, bg.g, bg.b, opacity, 0, clx, cly, clw, clh);
    float tw = font_text_width(f, val);
    n += font_emit_text(a, f, val, x + (w - tw) * 0.5f, y + (h - f->line_height) * 0.5f,
                        th->text.r, th->text.g, th->text.b, opacity, clx, cly, clw, clh);
    if (cnt) *cnt += n;
    return over;
}

int slider_box(Arena *a, Font *f, const Theme *th, float x, float cy, float frac, const char *val,
               int hot, int drag, float *anim, Color bg, float opacity,
               float clx, float cly, float clw, float clh, float bubble_top, int *cnt) {
    float s = g_dpi_scale, w = UI_W_SLIDER * s, h = UI_H_SLIDER * s, r = h * 0.5f, d = UI_SLIDER_THUMB * s;
    float y = cy - h * 0.5f;
    if (frac < 0.0f) frac = 0.0f;
    if (frac > 1.0f) frac = 1.0f;
    // anim[0] : position AFFICHEE (glisse vers la valeur, -1 = se cale) ; anim[1] : la bulle.
    if (anim[0] < 0.0f || anim[0] > 1.0f) anim[0] = frac;
    else if (ui_anim(&anim[0], frac, CTL_SPEED, 0.002f)) g_dirty = 1;
    float tx = x + r + (w - 2.0f * r) * anim[0];
    float dx = (float)g_mouse_x - tx, dy = (float)g_mouse_y - cy;
    int over_thumb = hot && dx * dx + dy * dy <= d * d * 0.25f;
    int over_box = hot && g_mouse_x >= (int)(x - d * 0.5f) && g_mouse_x < (int)(x + w + d * 0.5f) &&
                   g_mouse_y >= (int)(cy - d * 0.5f) && g_mouse_y < (int)(cy + d * 0.5f);
    int lit = over_thumb || drag;
    if (ui_anim(&anim[1], lit ? 1.0f : 0.0f, CTL_SPEED, 0.005f)) g_dirty = 1;
    Color bd = ctl_mix(bg, th->text, CTL_BORDER), fl = ctl_mix(bg, th->text, CTL_FILL);
    int n = push_rect(a, x, y, w, h, bd.r, bd.g, bd.b, opacity, r, clx, cly, clw, clh);
    n += push_rect(a, x + 1.0f, y + 1.0f, w - 2.0f, h - 2.0f, fl.r, fl.g, fl.b, opacity, r - 1.0f, clx, cly, clw, clh);
    float fw = tx - x; if (fw < h) fw = h;   // la partie remplie va jusqu'au centre de la poignee
    n += push_rect(a, x, y, fw, h, th->accent.r, th->accent.g, th->accent.b, opacity, r, clx, cly, clw, clh);
    // Poignee : accent au repos ; sous la souris (ou saisie), claire cernee d'un pixel d'accent.
    n += push_rect(a, tx - d * 0.5f, cy - d * 0.5f, d, d, th->accent.r, th->accent.g, th->accent.b, opacity,
                   d * 0.5f, clx, cly, clw, clh);
    if (lit)
        n += push_rect(a, tx - d * 0.5f + 1.0f, cy - d * 0.5f + 1.0f, d - 2.0f, d - 2.0f,
                       th->text.r, th->text.g, th->text.b, opacity, d * 0.5f - 1.0f, clx, cly, clw, clh);
    // Bulle de la valeur, au-dessus de la poignee, en fondu.
    if (anim[1] > 0.004f && val && val[0]) {
        float tw = font_text_width(f, val), bw = tw + 14.0f * s, bh = 34.0f * s;
        if (bw < 24.0f * s) bw = 24.0f * s;
        float bx = tx - bw * 0.5f, by = cy - d * 0.5f - 6.0f * s - bh, al = opacity * anim[1];
        float bcy = bubble_top < cly ? bubble_top : cly, bch = cly + clh - bcy;   // deborde vers le haut
        Color bb = ctl_mix(bg, th->text, 0.15f), bf = ctl_mix(bg, th->text, 0.035f);
        n += push_rect(a, bx, by, bw, bh, bb.r, bb.g, bb.b, al, 12.0f * s, clx, bcy, clw, bch);
        n += push_rect(a, bx + 1.0f, by + 1.0f, bw - 2.0f, bh - 2.0f, bf.r, bf.g, bf.b, al, 12.0f * s - 1.0f,
                       clx, bcy, clw, bch);
        n += font_emit_text(a, f, val, bx + (bw - tw) * 0.5f, by + (bh - f->line_height) * 0.5f,
                            th->text.r, th->text.g, th->text.b, al, clx, bcy, clw, bch);
    }
    if (cnt) *cnt += n;
    return over_thumb ? 2 : over_box ? 1 : 0;
}

int reset_icon(Arena *a, const Theme *th, float cx, float cy, int hot, Color bg, float opacity,
               float clx, float cly, float clw, float clh, int *cnt) {
    float s = g_dpi_scale;
    int n = 0;
    Color under = bg;
    if (hot) {   // fond au survol : 35 % d'accent, comme un bouton de pas-a-pas
        under = ctl_mix(bg, th->accent, 0.35f);
        n += push_rect(a, cx - UI_W_RESET * s * 0.5f, cy - UI_H_RESET * s * 0.5f, UI_W_RESET * s, UI_H_RESET * s,
                       under.r, under.g, under.b, opacity, 5.0f * s, clx, cly, clw, clh);
    }
    Color ic = hot ? th->text : ctl_mix(bg, th->text, 0.66f);
    // Un carre arrondi ouvert en haut, dont le bord droit se termine par une pointe de fleche
    // vers la gauche : la valeur "revient".
    float top = cy - 5.75f * s;
    n += push_ring4(a, cx - 6.0f * s, top, 12.0f * s, 11.5f * s, ic.r, ic.g, ic.b, opacity,
                    3.0f * s, 3.0f * s, 3.0f * s, 3.0f * s, 1.4f * s, clx, cly, clw, clh);
    n += push_rect(a, cx - 2.8f * s, top - 1.5f * s, 2.8f * s, 3.0f * s, under.r, under.g, under.b, opacity, 0,
                   clx, cly, clw, clh);
    n += push_line(a, cx + 0.3f * s, top, cx + 2.4f * s, top - 2.4f * s, 0.5f * s, ic.r, ic.g, ic.b, opacity,
                   clx, cly, clw, clh);
    n += push_line(a, cx + 0.3f * s, top, cx + 2.4f * s, top + 2.6f * s, 0.5f * s, ic.r, ic.g, ic.b, opacity,
                   clx, cly, clw, clh);
    if (cnt) *cnt += n;
    return n;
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

float dialog_header_h(Font *f) {
    float tile = 30.0f * g_dpi_scale, textw = 2.0f * f->line_height + 2.0f * g_dpi_scale;
    return tile > textw ? tile : textw;
}

int dialog_buttons(Arena *a, Font *f, const Theme *th, float rx, float y, float bh,
                   const char *primary, int primary_flags, const char *secondary,
                   float clx, float cly, float clw, float clh, int *cnt, float *left) {
    float s = g_dpi_scale;
    float pw = font_text_width(f, primary) + 32.0f * s;
    if (pw < 104.0f * s) pw = 104.0f * s;
    float sw = font_text_width(f, secondary) + 32.0f * s;
    if (sw < 92.0f * s) sw = 92.0f * s;
    float px = rx - pw, sx = px - 8.0f * s - sw;
    int r1 = button_text(a, f, th, &BTN_PRIMARY, px, y, pw, bh, primary, primary_flags, 1.0f,
                         clx, cly, clw, clh, cnt, 0);
    int r2 = button_text(a, f, th, &BTN_SECONDARY, sx, y, sw, bh, secondary, 0, 1.0f,
                         clx, cly, clw, clh, cnt, 0);
    if (left) *left = sx;
    return (r1 & BTN_CLICKED) ? 1 : (r2 & BTN_CLICKED) ? 2 : 0;
}

float dialog_header(Arena *a, Font *f, const Theme *th, float x, float y, float w, unsigned int icon,
                    const char *title, const char *sub,
                    float clx, float cly, float clw, float clh, int *cnt) {
    float s = g_dpi_scale, lh = f->line_height;
    float tile = 30.0f * s, gap = 12.0f * s;
    float textw = 2.0f * lh + 2.0f * s;
    float hh = dialog_header_h(f);
    // Pastille : l'accent en voile leger, le glyphe a l'accent plein -- de quoi reconnaitre le
    // dialogue d'un coup d'oeil sans qu'il crie.
    Color tint = th->accent; tint.a = 0.18f;
    float ty0 = y + (hh - tile) * 0.5f;
    int n = push_rect(a, x, ty0, tile, tile, COL(tint), 8.0f * s * theme_round(th), clx, cly, clw, clh);
    n += font_emit_icon_sized(a, f, icon, x, ty0, tile, tile, 18.0f * s, COL(th->accent), clx, cly, clw, clh);
    float tx = x + tile + gap, tw = w - tile - gap;
    char buf[400];
    float yy = y + (hh - textw) * 0.5f;
    if (!sub || !sub[0]) yy = y + (hh - lh) * 0.5f;
    text_ellide(f, buf, (int)sizeof(buf), title, tw);
    n += font_emit_text(a, f, buf, tx, yy, COL(th->text), clx, cly, clw, clh);
    if (sub && sub[0]) {
        text_ellide(f, buf, (int)sizeof(buf), sub, tw);
        n += font_emit_text(a, f, buf, tx, yy + lh + 2.0f * s, COL(th->text_faint), clx, cly, clw, clh);
    }
    if (cnt) *cnt += n;
    return hh;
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
