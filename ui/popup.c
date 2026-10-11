// ui/popup.c -- comportement commun des popups. Voir popup.h.

#include "popup.h"
#include "ui_frame.h"   // g_dirty, g_dpi_scale, ui_anim
#include "metrics.h"    // UI_POPUP_MARGIN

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

// Vitesse : la meme allure qu'un pas de 22 % par image a 60 Hz -- mais exprimee en temps, si bien
// qu'une dalle a 165 Hz ne l'accelere plus (2,75 fois plus vite avant).
#define POPUP_OPEN_SPEED 15.0f
float popup_open_anim(float *t, float *dy) {
    if (ui_anim(t, 1.0f, POPUP_OPEN_SPEED, 0.001f)) g_dirty = 1;
    *dy = (1.0f - *t) * 16.0f * g_dpi_scale;   // demarre 16 px plus bas, remonte a sa place
    return *t;
}

int popup_char(unsigned c) {
    int eat = (c == 27 && s_eat_esc);
    s_eat_esc = 0;
    if (eat) return 1;
    popup_sync();
    return s_n > 0 && (s_stack[s_n - 1]->flags & POPUP_SIMPLE);
}
