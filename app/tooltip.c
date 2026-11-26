#include "tooltip.h"
#include "app.h"        // now_ms, g_show_tooltips
#include "ui_state.h"   // g_frame_arena
#include "ui.h"
#include "widgets.h"    // push_card
#include <string.h>
#include <stdio.h>

// Delai avant apparition. Assez long pour qu'un simple passage de souris ne declenche rien,
// assez court pour qu'une pause volontaire soit recompensee sans qu'on ait a attendre.
#define TT_DELAY_MS 600.0

typedef struct {
    char label[TOOLTIP_LABEL_MAX];
    char value[TOOLTIP_VALUE_MAX];
    char chip[2][TOOLTIP_CHIP_MAX];
    int  nchip;
    int  warn;   // valeur en rouge
} TtRow;

static char   g_tt_key[1024];      // cible actuellement suivie ("" = aucune)
static double g_tt_t0;             // debut du survol de cette cible
static int    g_tt_shown;          // le delai est ecoule
static int    g_tt_seen;           // une cible a ete declaree CETTE image
static float  g_tt_ax, g_tt_ay;
static TooltipPlace g_tt_place;
static TtRow  g_tt_rows[TOOLTIP_MAX_ROWS];
static int    g_tt_nrows;

void tooltip_begin_frame(void) {
    g_tt_seen  = 0;
    g_tt_nrows = 0;
}

int tooltip_hover(const char *key, float ax, float ay, TooltipPlace place) {
    if (!g_show_tooltips || !key || !key[0]) return 0;
    g_tt_seen = 1;
    g_tt_ax = ax; g_tt_ay = ay; g_tt_place = place;
    if (strcmp(key, g_tt_key) != 0) {          // cible neuve : le compte a rebours repart
        snprintf(g_tt_key, sizeof(g_tt_key), "%s", key);
        g_tt_t0    = now_ms();
        g_tt_shown = 0;
    }
    if (!g_tt_shown && (now_ms() - g_tt_t0) >= TT_DELAY_MS) g_tt_shown = 1;
    return g_tt_shown;
}

void tooltip_row(const char *label, const char *value) {
    if (g_tt_nrows >= TOOLTIP_MAX_ROWS) return;
    TtRow *r = &g_tt_rows[g_tt_nrows++];
    memset(r, 0, sizeof(*r));
    snprintf(r->label, sizeof(r->label), "%s", label ? label : "");
    snprintf(r->value, sizeof(r->value), "%s", value ? value : "");
}

void tooltip_cmd(const char *label, const char *action, const char *sc1, const char *sc2) {
    if (g_tt_nrows >= TOOLTIP_MAX_ROWS) return;
    TtRow *r = &g_tt_rows[g_tt_nrows++];
    memset(r, 0, sizeof(*r));
    snprintf(r->label, sizeof(r->label), "%s", label ? label : "");
    snprintf(r->value, sizeof(r->value), "%s", action ? action : "");
    // Un raccourci peut en porter plusieurs, separes par '\t' ("Ctrl + C\tCtrl + Inser", comme
    // dans les menus) : une pastille chacun, jamais colles dans la meme.
    const char *src[2] = { sc1, sc2 };
    for (int k = 0; k < 2; k++) {
        const char *s = src[k];
        while (s && *s && r->nchip < (int)(sizeof(r->chip) / sizeof(r->chip[0]))) {
            const char *t = strchr(s, '\t');
            int len = t ? (int)(t - s) : (int)strlen(s);
            if (len > TOOLTIP_CHIP_MAX - 1) len = TOOLTIP_CHIP_MAX - 1;
            if (len > 0) { memcpy(r->chip[r->nchip], s, (size_t)len); r->chip[r->nchip][len] = 0; r->nchip++; }
            s = t ? t + 1 : NULL;
        }
    }
}

void tooltip_warn(const char *text) {
    if (g_tt_nrows >= TOOLTIP_MAX_ROWS) return;
    TtRow *r = &g_tt_rows[g_tt_nrows++];
    memset(r, 0, sizeof(*r));
    snprintf(r->value, sizeof(r->value), "%s", text ? text : "");
    r->warn = 1;
}

double tooltip_due_in_ms(void) {
    if (!g_tt_key[0] || g_tt_shown) return -1.0;
    double left = TT_DELAY_MS - (now_ms() - g_tt_t0);
    return left > 0.0 ? left : 0.0;
}

// Couleur des VALEURS. Le libelle et la valeur etaient a peu pres aussi clairs (mesure : 42
// niveaux d'ecart), et la carte se lisait comme un bloc gris uniforme qu'il fallait dechiffrer
// pour trier. En reculant la valeur vers le fond -- environ 110 niveaux d'ecart -- les deux
// colonnes se distinguent au premier coup d'oeil.
//
// Melange vers le FOND plutot qu'une couleur fixe : la carte suit ainsi le theme au lieu de
// n'etre juste que sur celui d'aujourd'hui.
static Color tip_value_color(const Theme *th) {
    const float k = 0.42f;   // 0 = le fond, 1 = la couleur du libelle
    Color c;
    c.r = th->menu_bg.r + (th->text.r - th->menu_bg.r) * k;
    c.g = th->menu_bg.g + (th->text.g - th->menu_bg.g) * k;
    c.b = th->menu_bg.b + (th->text.b - th->menu_bg.b) * k;
    c.a = 1.0f;
    return c;
}

int tooltip_emit(const Theme *th, Font *f, int w, int h) {
    if (!g_tt_seen) {   // plus rien sous le pointeur : on oublie, delai compris
        g_tt_key[0] = 0; g_tt_shown = 0; g_tt_t0 = 0;
        return 0;
    }
    if (!g_tt_shown || g_tt_nrows == 0) return 0;

    const float dpi   = g_dpi_scale;
    const float padx  = 12.0f * dpi, pady = 8.0f * dpi;
    const float colgap = 14.0f * dpi;    // entre la colonne des libelles et celle des valeurs
    const float chipgap = 6.0f * dpi;    // entre une valeur et sa premiere pastille, et entre pastilles
    const float chippad = 7.0f * dpi;    // respiration horizontale DANS une pastille
    const float lh    = f->line_height;

    // Largeur de la colonne des libelles : la plus large de toutes. Les valeurs s'alignent donc
    // sur une seule verticale -- c'est ce qui fait lire la carte comme un tableau et non comme
    // quatre phrases empilees.
    float labw = 0.0f;
    for (int i = 0; i < g_tt_nrows; i++) {
        float lw = font_text_width(f, g_tt_rows[i].label);
        if (lw > labw) labw = lw;
    }
    // Pas de libelle du tout (une carte d'une seule valeur, un chemin par exemple) : pas de
    // colonne, donc pas d'ecart de colonne -- sinon la carte serait plus creuse a gauche qu'a droite.
    float valx = (labw > 0.0f) ? (padx + labw + colgap) : padx;
    float cardw = 0.0f;
    for (int i = 0; i < g_tt_nrows; i++) {
        float rw = valx + font_text_width(f, g_tt_rows[i].value);
        for (int c = 0; c < g_tt_rows[i].nchip; c++)
            rw += chipgap + font_text_width(f, g_tt_rows[i].chip[c]) + 2.0f * chippad;
        if (rw > cardw) cardw = rw;
    }
    cardw += padx;
    float cardh = (float)g_tt_nrows * lh + 2.0f * pady;

    // Placement : l'ancre dit ou l'appelant veut la carte, le service la ramene dans la fenetre.
    // Un coin de l'ecran ne doit jamais pouvoir la faire disparaitre.
    float x = g_tt_ax;
    float y = (g_tt_place == TT_ABOVE) ? g_tt_ay - cardh : g_tt_ay;
    const float marg = 6.0f * dpi;
    if (x + cardw > (float)w - marg) x = (float)w - marg - cardw;
    if (x < marg) x = marg;
    if (y + cardh > (float)h - marg) y = (float)h - marg - cardh;
    if (y < marg) y = marg;
    x = (float)(int)(x + 0.5f); y = (float)(int)(y + 0.5f);

    // Ombre, contour, fond -- meme carte que les popups, pour qu'on la reconnaisse comme telle.
    int cnt = 0;
    Color sh = { 0.0f, 0.0f, 0.0f, 0.18f };
    cnt += push_rect(&g_frame_arena, x - 1.0f, y + 2.0f, cardw + 2.0f, cardh + 2.0f, COL(sh), 10.0f * dpi, 0, 0, (float)w, (float)h);
    cnt += push_card(&g_frame_arena, th, &CARD_DIALOG, x, y, cardw, cardh, th->menu_bg, 1.0f,
                     0, 0, (float)w, (float)h);

    Color chipbg = th->text_faint; chipbg.a = 0.13f;
    Color chipbd = th->text_faint; chipbd.a = 0.38f;
    for (int i = 0; i < g_tt_nrows; i++) {
        TtRow *r = &g_tt_rows[i];
        float ry = y + pady + (float)i * lh;
        cnt += font_emit_text(&g_frame_arena, f, r->label, x + padx, ry, COL(th->text), x, y, cardw, cardh);
        Color vc = r->warn ? (Color){ 0.90f, 0.35f, 0.35f, 1.0f } : tip_value_color(th);
        cnt += font_emit_text(&g_frame_arena, f, r->value, x + valx, ry, COL(vc), x, y, cardw, cardh);
        float cx = x + valx + font_text_width(f, r->value);
        for (int c = 0; c < r->nchip; c++) {
            float tw = font_text_width(f, r->chip[c]);
            float cw = tw + 2.0f * chippad;
            float cyt = ry - 1.0f * dpi, chh = lh + 2.0f * dpi;
            cx += chipgap;
            cnt += push_rect(&g_frame_arena, cx, cyt, cw, chh, COL(chipbg), chh * 0.5f, x, y, cardw, cardh);
            cnt += push_ring4(&g_frame_arena, cx, cyt, cw, chh, chipbd.r, chipbd.g, chipbd.b, chipbd.a,
                       chh * 0.5f, chh * 0.5f, chh * 0.5f, chh * 0.5f, 1.0f, x, y, cardw, cardh);
            cnt += font_emit_text(&g_frame_arena, f, r->chip[c], cx + chippad, ry, COL(th->text_dim), x, y, cardw, cardh);
            cx += cw;
        }
    }
    return cnt;
}
