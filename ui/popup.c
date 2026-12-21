// ui/popup.c -- comportement commun des popups. Voir popup.h.

#include "popup.h"
#include "ui_frame.h"   // g_dirty, g_dpi_scale, ui_anim
#include "metrics.h"    // UI_POPUP_MARGIN
#include <stdlib.h>
#include <string.h>

#define POPUP_MAX 32   // popups declares (le masque de la bande de titre tient sur 32 bits)

static Popup *s_reg[POPUP_MAX];     // popups declares, dans l'ordre de declaration
static int    s_nreg;
static Popup *s_stack[POPUP_MAX];   // popups OUVERTS, dans l'ordre d'ouverture : le dernier est devant
static int    s_n;

static unsigned s_title_mask;       // popups ouverts lors d'un appui dans la bande de titre
static int      s_title_on, s_title_x, s_title_y;
static int      s_eat_esc;          // avaler le caractere Echap qui suit la touche

static int reg_index(const Popup *p) {
    for (int i = 0; i < s_nreg; i++) if (s_reg[i] == p) return i;
    return -1;
}

static void do_close(Popup *p) {
    if (p->close) p->close();
    else          *p->open = 0;
}

// Retire de la pile ce qui s'est ferme.
static void compact(void) {
    int k = 0;
    for (int i = 0; i < s_n; i++) if (*s_stack[i]->open) s_stack[k++] = s_stack[i];
    s_n = k;
}

void popup_register(Popup *p) {
    if (s_nreg < POPUP_MAX && reg_index(p) < 0) s_reg[s_nreg++] = p;
}

void popup_sync(void) {
    compact();
    // Ce qui s'est ouvert depuis le dernier passage va devant, et ferme ce qui l'etait deja :
    // un seul popup a la fois. Deux menus ouverts ensemble se disputaient le clavier, et un clic
    // pouvait fermer l'un en agissant dans l'autre.
    int before = s_n;
    for (int r = 0; r < s_nreg; r++) {
        if (!*s_reg[r]->open) continue;
        int known = 0;
        for (int i = 0; i < before; i++) if (s_stack[i] == s_reg[r]) { known = 1; break; }
        if (!known && s_n < POPUP_MAX) s_stack[s_n++] = s_reg[r];
    }
    if (s_n > before && before > 0) {
        for (int i = 0; i < before; i++) do_close(s_stack[i]);
        compact();
    }
}

int popup_any_open(void) { popup_sync(); return s_n > 0; }

int popup_over(void) {
    popup_sync();
    for (int i = 0; i < s_n; i++) if (s_stack[i]->over && s_stack[i]->over()) return 1;
    return 0;
}

int popup_modal_open(void) {
    popup_sync();
    for (int i = 0; i < s_n; i++) if (s_stack[i]->flags & POPUP_MODAL) return 1;
    return 0;
}

int popup_blocks(void) { return popup_over() || popup_modal_open(); }

void popup_close_all(void) {
    popup_sync();
    for (int i = s_n - 1; i >= 0; i--) do_close(s_stack[i]);
    compact();
}

int popup_button_down(int button, int in_title, int win_x, int win_y) {
    popup_sync();
    if (s_n == 0) return POPUP_NONE;
    if (popup_over()) return POPUP_INSIDE;
    if (button == 0 && in_title) {
        // On ne tranche qu'au relachement : un glisser deplace la fenetre et garde le popup (on
        // le lit ailleurs sur l'ecran), un clic le ferme. Seuls les popups ouverts MAINTENANT
        // sont concernes -- un bouton de la bande de titre peut en ouvrir un autre.
        s_title_mask = 0;
        for (int i = 0; i < s_n; i++) {
            int r = reg_index(s_stack[i]);
            if (r >= 0) s_title_mask |= 1u << r;
        }
        s_title_on = 1; s_title_x = win_x; s_title_y = win_y;
        return POPUP_PASS;
    }
    popup_close_all();
    // Clic gauche : refermer est une action a soi seule, le clic s'arrete la. Clic droit ou du
    // milieu : il agit la ou il tombe -- un clic droit passe d'un menu a l'autre en un geste.
    return button == 0 ? POPUP_CLOSED : POPUP_PASS;
}

void popup_title_resolve(int win_x, int win_y) {
    if (!s_title_on) return;
    s_title_on = 0;
    // Le test porte sur la FENETRE et non sur le curseur : un tremblement de deux pixels pendant
    // un clic ne deplace rien, et ne doit donc rien changer.
    if (win_x != s_title_x || win_y != s_title_y) return;   // la fenetre a bouge : c'etait un glisser
    for (int r = 0; r < s_nreg; r++)
        if ((s_title_mask & (1u << r)) && *s_reg[r]->open) do_close(s_reg[r]);
    popup_sync();
}

int popup_key_down(unsigned vk, unsigned vk_escape) {
    popup_sync();
    // La touche Echap produit ensuite un CARACTERE Echap. Si la touche a trouve un popup, le
    // caractere ne doit pas agir une seconde fois derriere (fermer l'apercu, vider la selection).
    s_eat_esc = (vk == vk_escape && s_n > 0);
    if (s_n == 0 || !(s_stack[s_n - 1]->flags & POPUP_SIMPLE)) return 0;
    if (vk == vk_escape) { do_close(s_stack[s_n - 1]); compact(); }
    return 1;
}

void popup_place(float *x, float *y, float w, float h, float win_w, float win_h, float above_y) {
    float m = UI_POPUP_MARGIN * g_dpi_scale;
    if (*x + w > win_w - m) *x = win_w - m - w;
    if (*x < m) *x = m;
    if (*y + h > win_h - m) {
        if (above_y >= 0.0f && above_y - h >= m) *y = above_y - h;   // au-dessus de l'ancre
        else                                     *y = win_h - m - h; // sinon : il remonte
    }
    if (*y < m) *y = m;
}

// Ouverture : 95 % du chemin en ~120 ms. A 15 (200 ms), une carte qu'on ouvre vingt fois par heure
// se faisait attendre. Fermeture plus vive encore : on regarde deja ce qu'il y a dessous.
#define POPUP_OPEN_SPEED  25.0f
#define POPUP_CLOSE_SPEED 40.0f
#define POPUP_OPEN_FROM 0.92f   // taille de depart
#define POPUP_OPEN_AT   0.10f   // hauteur du point fixe, depuis le haut de la carte

static float s_open_t = -1.0f, s_open_ox, s_open_oy;   // la carte qui vient d'appeler popup_open_anim

float popup_open_anim(float *t, float x, float y, float w, float h) {
    int moving = *t <= 0.0f ? ui_anim_start(t, 1.0f, POPUP_OPEN_SPEED, 0.001f) : ui_anim(t, 1.0f, POPUP_OPEN_SPEED, 0.001f);
    if (moving) g_dirty = 1;
    s_open_t = *t; s_open_ox = x + w * 0.5f; s_open_oy = y + h * POPUP_OPEN_AT;
    return *t;
}

void shapes_scale(Shape *d, int n, float s, float ox, float oy) {
    for (int i = 0; i < n; i++, d++) {
        int kind = (int)(d->use_texture + 0.5f);
        d->x = ox + (d->x - ox) * s; d->y = oy + (d->y - oy) * s; d->w *= s; d->h *= s;
        d->clip_x = ox + (d->clip_x - ox) * s; d->clip_y = oy + (d->clip_y - oy) * s;
        d->clip_w *= s; d->clip_h *= s;
        if (kind == 6) {             // segment : extremites en pixels, demi-epaisseur
            d->radius_tl = ox + (d->radius_tl - ox) * s; d->radius_tr = oy + (d->radius_tr - oy) * s;
            d->radius_br = ox + (d->radius_br - ox) * s; d->radius_bl = oy + (d->radius_bl - oy) * s;
            d->tex_u0 *= s; d->tex_u1 *= s;
        } else if (kind != 8) {      // coins (8 : ce sont les bornes de la vignette)
            d->radius_tl *= s; d->radius_tr *= s; d->radius_br *= s; d->radius_bl *= s;
            if (kind == 3) d->tex_u0 *= s;   // flou de l'ombre
        }
    }
}

void popup_open_apply(Arena *a, size_t mark, int win_w, int win_h) {
    float t = s_open_t;
    s_open_t = -1.0f;
    size_t sz = a->pos - mark;
    if (t < 0.0f || t >= 1.0f || sz < sizeof(Shape) || sz % sizeof(Shape) != 0) return;
    float s = POPUP_OPEN_FROM + (1.0f - POPUP_OPEN_FROM) * t;
    Shape *d = (Shape *)(a->base + mark);
    int n = (int)(sz / sizeof(Shape));
    for (int i = 0; i < n; i++) {
        // Un voile sur toute la fenetre (theme web) reste ou il est : agrandi, il decouvrirait les bords.
        if (d[i].x <= 0.0f && d[i].y <= 0.0f && d[i].w >= (float)win_w && d[i].h >= (float)win_h) continue;
        shapes_scale(&d[i], 1, s, s_open_ox, s_open_oy);
    }
}

void popup_ghost(PopupGhost *g, Arena *a, size_t mark, int w, int h, unsigned stamp) {
    size_t sz = a->pos - mark;
    if (sz >= sizeof(Shape)) {               // dessine cette fois : copie a jour
        g->n = 0;
        if (sz % sizeof(Shape) != 0) return; // pas un tableau de Shape d'un seul tenant
        int n = (int)(sz / sizeof(Shape));
        if (n > g->cap) {
            Shape *s = (Shape *)realloc(g->s, (size_t)n * sizeof(Shape));
            if (!s) return;
            g->s = s; g->cap = n;
        }
        memcpy(g->s, a->base + mark, sz);
        g->n = n; g->t = 1.0f; g->w = w; g->h = h; g->stamp = stamp;
        return;
    }
    if (!g->n) return;
    int moving = g->t >= 1.0f ? ui_anim_start(&g->t, 0.0f, POPUP_CLOSE_SPEED, 0.01f)
                              : ui_anim(&g->t, 0.0f, POPUP_CLOSE_SPEED, 0.01f);
    if (!moving || w != g->w || h != g->h || stamp != g->stamp) { g->n = 0; g_dirty = 1; return; }
    Shape *d = arena_push_array(a, Shape, (size_t)g->n);
    for (int i = 0; i < g->n; i++) { d[i] = g->s[i]; d[i].a *= g->t; }
    g_dirty = 1;
}

int popup_char(unsigned c) {
    int eat = (c == 27 && s_eat_esc);
    s_eat_esc = 0;
    if (eat) return 1;
    popup_sync();
    return s_n > 0 && (s_stack[s_n - 1]->flags & POPUP_SIMPLE);
}
