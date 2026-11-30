// app/grepop_ui.c -- RECHERCHE DANS LE CONTENU : le DESSIN du popup.
// Le modele (ensemble de fichiers, passe, apercu) vit dans app/grepop.c ; la saisie au clavier
// et a la souris reste dans la procedure de fenetre (main.c), qui lit l'etat publie par
// grepop_ui.h.

#include <stdio.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "ui.h"          // push_rect, push_icon
#include "widgets.h"     // cartes, boutons
#include "field.h"       // champ de saisie dessine
#include "glyphs.h"      // icones (ICON_*)
#include "menu.h"        // ICON_M_SEARCH
#include "icons.h"       // icone du fichier (d'apres son nom)
#include "utf8.h"
#include "i18n.h"        // tr, STR_*
#include "tooltip.h"
#include "ui_state.h"    // souris, arenes, polices
#include "settings.h"    // settings_mark_dirty
#include "fileops.h"     // fileops_copy_text (presse-papier)
#include "grepop_ui.h"

// =============================== § Etat du dessin ==============================

static ScrollView         g_grepop_sv;             // barre des resultats de la recherche de contenu
static ScrollView         g_grepop_pv_sv;          // barre de son apercu
static float       g_grepop_pv_scroll;      // defilement de l'apercu (px)
// Defilement HORIZONTAL de l'apercu : les lignes longues ne sont plus coupees au bord. La marge
// des numeros reste fixe ; seul le texte glisse.
static ScrollView         g_grepop_pv_hsv;
static float       g_grepop_pv_hscroll;     // decalage (px)
static float       g_grepop_pv_wseen;       // plus large ligne VUE (mesuree) : complete l'estimation
static int         g_grepop_pv_wgen = -1;   // ... pour ce fichier (cf. grepop_preview_gen)
// Caler la vue sur une plage : 1 = la premiere correspondance de la ligne (nouveau resultat),
// 2 = la plage (ligne, c0, c1) donnee (occurrence Ctrl+F). Resolu a la frame, largeurs connues.
static int         g_grepop_pv_hrev, g_grepop_pv_hrev_l, g_grepop_pv_hrev_c0, g_grepop_pv_hrev_c1;
static int         g_grepop_pv_sel = -1, g_grepop_pv_line = -1;   // la correspondance sur laquelle il est cale
static float              g_grepop_pv_y, g_grepop_pv_h;                  // rect de l'apercu (molette)
static float              s_pv_x, s_pv_w;
static float              s_list_x, s_list_w;                            // rect de la liste (molette)
static int                g_grepop_split_drag;     // separateur liste / apercu saisi
static int                s_split_side;            // 1 = apercu A COTE : le separateur est vertical
static float       g_grepop_split_x0, g_grepop_split_x1, g_grepop_split_y0, g_grepop_split_y1;
static float       g_grepop_histb_x, g_grepop_histb_y, g_grepop_histb_w, g_grepop_histb_h;   // loupe de l'historique
static DropList           g_grepop_hist_dl;        // la liste de l'historique
static int                g_grepop_tocol_req;      // Ctrl+Entree : ranger les fichiers trouves dans une collection
// Bouton "Choisir un dossier" clique : la fenetre de Windows s'ouvre APRES l'image (elle est
// modale et fait tourner sa propre boucle -- cf. pickfolder.h), dans fc_after_frame.
static int                g_grepop_browse_req;
// Selection dans l'apercu (lecture seule) : ancre (l0, c0) et curseur (l1, c1), lignes a partir de
// 1, colonnes d'AFFICHAGE en octets (cf. grepop_preview_line). Focus 2 = l'apercu a le clavier.
static int         g_grepop_ps_on;
static int                g_grepop_ps_drag;
static int         g_grepop_ps_l0, g_grepop_ps_c0, g_grepop_ps_l1, g_grepop_ps_c1;
static int                g_grepop_nclick;         // rang du dernier appui dans sa rafale (3 = triple-clic)
// Recherche dans l'apercu (Ctrl+F) : ses occurrences, refaites quand la requete ou le fichier
// change ; la courante (-1 = aucune) ; la demande du clavier (+1 suivante, -1 precedente, 2 =
// la premiere a partir de la selection -- on vient de taper).
#define GREPOP_PF_MAX 4096
static GrepPvMatch g_grepop_pf_m[GREPOP_PF_MAX];
static int         g_grepop_pf_n, g_grepop_pf_total, g_grepop_pf_cur = -1;
static int                g_grepop_pf_go;
static int         g_grepop_pf_gen = -1;
static char        g_grepop_pf_last[GREP_NEEDLE];

// =============================== § Groupes par fichier ==============================
// Les correspondances arrivent groupees par fichier (cf. GrepResults) : la liste les montre sous
// une ligne par FICHIER -- son icone, son nom, son dossier, combien de lignes --, qu'un clic
// replie. La selection reste une correspondance ; les fleches sautent les fichiers replies.
static int           *s_gstart;     // premiere correspondance de chaque groupe ; [s_ng] = n
static unsigned char *s_gcoll;      // groupe replie
static float         *s_gy;         // ordonnee de son en-tete dans la liste ; [s_ng] = hauteur totale
static int            s_ng, s_gcap;
static int            s_gseen_gen = -1, s_gseen_n;   // ce qui a deja ete regroupe

static void groups_grow(int need) {
    if (need <= s_gcap) return;
    int cap = s_gcap ? s_gcap : 256;
    while (cap < need) cap *= 2;
    s_gstart = xrealloc(s_gstart, (size_t)cap * sizeof(*s_gstart));
    s_gcoll  = xrealloc(s_gcoll,  (size_t)cap);
    s_gy     = xrealloc(s_gy,     (size_t)cap * sizeof(*s_gy));
    s_gcap = cap;
}

// Tient les groupes a jour : refaits quand les resultats repartent de zero, completes quand la
// passe en ajoute (la liste ne fait alors que s'allonger par le bas).
static void groups_sync(void) {
    const GrepResults *r = &g_grepop_res;
    if (s_gseen_gen != g_grepop_res_gen || r->n < s_gseen_n) {
        s_gseen_gen = g_grepop_res_gen; s_gseen_n = 0; s_ng = 0;
    }
    for (int i = s_gseen_n; i < r->n; i++) {
        if (i > 0 && r->hit_file[i] == r->hit_file[i - 1]) continue;
        groups_grow(s_ng + 2);
        s_gstart[s_ng] = i; s_gcoll[s_ng] = 0; s_ng++;
    }
    s_gseen_n = r->n;
    if (s_ng > 0) s_gstart[s_ng] = r->n;
}

// Le groupe de la correspondance `hit` (dichotomie sur les debuts).
static int group_of(int hit) {
    int a = 0, b = s_ng - 1;
    while (a < b) { int m = (a + b + 1) / 2; if (s_gstart[m] <= hit) a = m; else b = m - 1; }
    return a;
}

static void groups_layout(float hdr_h, float hit_h) {
    float y = 0.0f;
    for (int g = 0; g < s_ng; g++) {
        s_gy[g] = y;
        y += hdr_h + (s_gcoll[g] ? 0.0f : (float)(s_gstart[g + 1] - s_gstart[g]) * hit_h);
    }
    if (s_ng > 0) s_gy[s_ng] = y;
}

// Avance de `k` correspondances VISIBLES depuis `from` (-1 = avant la premiere, ou apres la
// derniere si k < 0) : celles d'un fichier replie sont sautees. Rend `from` s'il n'y a rien.
static int vis_step(int from, int k) {
    int n = g_grepop_res.n;
    if (n <= 0 || k == 0) return from;
    groups_sync();
    int dir = k < 0 ? -1 : 1, left = k < 0 ? -k : k;
    int i = from >= 0 ? from : (dir > 0 ? -1 : n), best = from;
    while (left > 0) {
        int j = i + dir;
        if (j < 0 || j >= n) break;
        int g = group_of(j);
        if (s_gcoll[g]) { i = dir > 0 ? s_gstart[g + 1] - 1 : s_gstart[g]; continue; }
        i = j; best = j; left--;
    }
    return best;
}

static void sel_move(int k) {
    int s = vis_step(g_grepop_sel, k);
    if (s >= 0 && s != g_grepop_sel) { g_grepop_sel = s; g_grepop_reveal = 1; }
}

// =============================== § Souris, clavier, frappe ================

static void grepop_ps_copy(HWND hwnd);      // definis plus bas, pres du dessin
static void grepop_ps_select_all(void);
static void grepop_pf_show(void);
static void grepop_root_commit(void);

// Bouton relache : separateur et selection de l'apercu poses. 1 = l'un d'eux etait saisi.
int grepop_drag_end(void) {
    int had = 0;
    if (g_grepop_split_drag) { g_grepop_split_drag = 0; settings_mark_dirty(); had = 1; }
    if (g_grepop_ps_drag)    { g_grepop_ps_drag = 0; had = 1; }
    return had;
}

int grepop_split_hot(int x, int y) {
    if (!g_grepop_split_drag && !grepop_split_at(x, y)) return 0;
    return s_split_side ? 2 : 1;
}

// Demandes posees pendant le dessin, executees APRES l'image (cf. fc_after_frame) : lues une fois.
int grepop_take_tocol_req(void)  { int r = g_grepop_tocol_req;  g_grepop_tocol_req = 0;  return r; }
int grepop_take_browse_req(void) { int r = g_grepop_browse_req; g_grepop_browse_req = 0; return r; }

// La touche deja traitee en WM_KEYDOWN revient en WM_CHAR : l'Echap qui a ferme le popup irait
// fermer l'apercu derriere, l'espace de Ctrl+Espace s'ecrirait dans la phrase. On l'avale.
static unsigned g_grepop_eat_ch = 0;

int mouse_over_grepop(void) {
    return g_grepop_open && (float)g_mouse_x >= g_grepop_x && (float)g_mouse_x < g_grepop_x + g_grepop_w &&
           (float)g_mouse_y >= g_grepop_y && (float)g_mouse_y < g_grepop_y + g_grepop_h;
}

// Appui dans le popup : ses zones le traitent au dessin (g_click). `nclick` : rang de l'appui
// dans sa rafale (3 = triple-clic : la ligne de l'apercu).
void grepop_press(int nclick) { g_grepop_nclick = nclick; }

// Un glissement a commence a l'appui (champ, separateur, selection de l'apercu) : la souris
// doit etre capturee pour le suivre hors du popup.
int grepop_dragging(void) {
    return g_grepop_ef.drag || g_grepop_mask_ef.drag || g_grepop_pf_ef.drag ||
           g_grepop_split_drag || g_grepop_ps_drag;
}

static void pv_set_open(int on) {
    if (g_grepop_pv_open == on) return;
    g_grepop_pv_open = on;
    if (!on) { g_grepop_pf_open = 0; if (g_grepop_focus == 2 || g_grepop_focus == 3) g_grepop_focus = 0; }
    settings_mark_dirty();
    g_dirty = 1;
}

// Molette (modal) : seulement SES listes -- l'historique s'il est deroule, sinon les resultats
// ou l'apercu, selon la position (x, y CLIENT) que porte le message : deux zones defilantes se
// touchent au separateur, la derniere position vue ne suffit pas.
void grepop_wheel(int x, int y, int delta, int shift) {
    if (g_grepop_hist_open && droplist_wheel(&g_grepop_hist_dl, delta)) return;
    if (x >= (int)s_list_x && x < (int)(s_list_x + s_list_w) &&
        y >= (int)g_grepop_list_y && y < (int)(g_grepop_list_y + g_grepop_list_h)) {
        if (!g_grepop_pv_open) {   // sans apercu : la liste defile, comme toute liste
            scroll_wheel(&g_grepop_sv, delta, g_grepop_rowh * 3.0f);
            return;
        }
        // Apercu ouvert : la molette PARCOURT les resultats, une ligne par cran -- la selection
        // suit, et l'apercu avec (les crans partiels d'un pave s'accumulent).
        static int s_acc = 0;
        s_acc += delta;
        int steps = s_acc / WHEEL_DELTA;
        s_acc -= steps * WHEEL_DELTA;
        if (steps) sel_move(-steps);
    }
    else if (g_grepop_pv_open && x >= (int)s_pv_x && x < (int)(s_pv_x + s_pv_w) &&
             y >= (int)g_grepop_pv_y && y < (int)(g_grepop_pv_y + g_grepop_pv_h)) {
        // Maj + molette : a l'horizontale, comme dans un editeur.
        if (shift)
            scroll_wheel(&g_grepop_pv_hsv, delta, g_menu_font.line_height * 3.0f);
        else
            scroll_wheel(&g_grepop_pv_sv, delta, g_menu_font.line_height * 3.0f);
    }
}

// Molette INCLINEE sur l'apercu : defiler a l'horizontale, cran par cran (vers la droite = > 0).
// 1 = prise (ailleurs, elle reste un geste attribuable).
int grepop_hwheel(int x, int y, int delta) {
    if (!g_grepop_pv_open || x < (int)s_pv_x || x >= (int)(s_pv_x + s_pv_w) ||
        y < (int)g_grepop_pv_y || y >= (int)(g_grepop_pv_y + g_grepop_pv_h)) return 0;
    scroll_wheel(&g_grepop_pv_hsv, -delta, g_menu_font.line_height * 3.0f);
    return 1;
}

// Ouvre / ferme le menu des FILTRES ; ouvert, son masque de noms prend le clavier.
static void filters_menu(int open) {
    if (open) {
        if (g_grepop_hist_open) grepop_hist_toggle();
        g_grepop_pick_open = GREPOP_MENU_FILTERS;
        g_grepop_focus = 1;
        ef_select_all(&g_grepop_mask_ef, g_grepop_mask);
    } else {
        if (g_grepop_pick_open >= 0) g_grepop_pick_open = -1;
        if (g_grepop_focus == 1) { g_grepop_focus = 0; ef_select_all(&g_grepop_ef, g_grepop_query); }
    }
    g_dirty = 1;
}

// Il prend TOUT le clavier. Les fleches parcourent les resultats sans quitter le champ (Entree
// ouvre), Tab passe au masque (menu des filtres), Ctrl+Debut/Fin vont aux bouts de la liste,
// Ctrl+Espace ouvre ou ferme l'apercu, le reste edite le champ qui a le focus. La frappe arrive
// par grepop_char. L'appelant rafraichit apres.
void grepop_key(int vk, int gctrl, int gshift, HWND hwnd) {
        EditField *ge = grepop_focus_ef();
        int  gcap = 0;
        char *gb  = grepop_focus_buf(&gcap);
        int  gn   = g_grepop_res.n;
        int  page = (g_grepop_rowh > 0.0f) ? (int)(g_grepop_list_h / g_grepop_rowh) : 10;
        if (page < 1) page = 1;
        ef_clamp(ge, gb);
        // L'apercu a le focus (on y a clique) : les touches d'EDITION reviennent a la
        // phrase -- l'apercu ne s'ecrit pas, et une frappe ne doit pas se perdre.
        if (g_grepop_focus == 2 && (vk == VK_LEFT || vk == VK_RIGHT || vk == VK_HOME ||
                                    vk == VK_END || vk == VK_DELETE))
            g_grepop_focus = 0;
        // L'historique deroule prend les fleches, Entree et Echap ; le reste le referme
        // et suit son chemin (on retape par-dessus).
        if (g_grepop_hist_open) {
            int hn = g_grepop_hist_n;
            if (vk == VK_UP || vk == VK_DOWN) {
                if (hn > 0) {
                    int c2 = g_grepop_hist_cur + (vk == VK_DOWN ? 1 : -1);
                    g_grepop_hist_cur = c2 < 0 ? 0 : c2 >= hn ? hn - 1 : c2;
                }
                return;
            }
            if (vk == VK_RETURN || vk == VK_ESCAPE) {
                if (vk == VK_RETURN && g_grepop_hist_cur >= 0) grepop_hist_pick(g_grepop_hist_cur);
                else grepop_hist_toggle();
                if (vk == VK_ESCAPE) g_grepop_eat_ch = 27;
                return;
            }
            grepop_hist_toggle();
        }
        // Le champ du DOSSIER a le clavier : Entree le valide (la recherche repart dedans),
        // Echap l'abandonne -- sans fermer le popup, on revient a la phrase.
        if (g_grepop_focus == 4 && (vk == VK_RETURN || vk == VK_ESCAPE)) {
            if (vk == VK_RETURN) grepop_root_commit();
            else { g_grepop_root_bad = 0; g_grepop_focus = 0; ef_select_all(&g_grepop_ef, g_grepop_query); g_grepop_eat_ch = 27; }
            return;
        }
        // Le masque (menu des filtres) : Entree le valide et rend la main a la phrase.
        if (g_grepop_focus == 1 && vk == VK_RETURN) { filters_menu(0); return; }
        // La barre de recherche de l'apercu a le clavier : Entree / Bas = occurrence
        // suivante, Maj+Entree / Haut = precedente ; le reste edite son champ.
        if (g_grepop_focus == 3 && (vk == VK_RETURN || vk == VK_UP || vk == VK_DOWN)) {
            g_grepop_pf_go = (vk == VK_UP || (vk == VK_RETURN && gshift)) ? -1 : 1;
            return;
        }
        switch (vk) {
            case VK_ESCAPE:   // ce qui est pose par-dessus d'abord : menus, barre de recherche, apercu
                if (g_grepop_pick_open >= 0) filters_menu(0);
                else if (g_grepop_pf_open) { g_grepop_pf_open = 0; if (g_grepop_focus == 3) g_grepop_focus = 2; }
                else if (g_grepop_pv_open) pv_set_open(0);
                else grepop_close();
                g_grepop_eat_ch = 27; break;
            case VK_SPACE:    // Ctrl+Espace : l'apercu (l'espace seul s'ecrit, en WM_CHAR)
                if (gctrl) { pv_set_open(!g_grepop_pv_open); g_grepop_eat_ch = ' '; }
                break;
            case VK_F3:   // occurrence suivante / precedente dans l'apercu
                if (g_grepop_pf_open) g_grepop_pf_go = gshift ? -1 : 1;
                break;
            case VK_TAB:      // phrase <-> masque (dans le menu des filtres)
                filters_menu(g_grepop_focus != 1);
                break;
            case VK_RETURN:   // Ctrl+Entree : les fichiers trouves, en collection
                if (gctrl) { if (gn > 0) g_grepop_tocol_req = 1; }
                else if (g_grepop_sel >= 0) grepop_activate(g_grepop_sel);
                break;
            case VK_F5: grepop_rerun(); break;
            case VK_F8:   // comme popup ferme : suivante, Maj = precedente (en boucle)
                if (gn > 0) {
                    int s2 = vis_step(g_grepop_sel, gshift ? -1 : 1);
                    if (s2 == g_grepop_sel) s2 = vis_step(-1, gshift ? -1 : 1);
                    if (s2 >= 0) { g_grepop_sel = s2; g_grepop_reveal = 1; }
                }
                break;
            case VK_UP:    sel_move(-1);    break;
            case VK_DOWN:  sel_move(1);     break;
            case VK_PRIOR: sel_move(-page); break;
            case VK_NEXT:  sel_move(page);  break;
            case VK_LEFT:   ef_left (ge, gb, gctrl, gshift); break;
            case VK_RIGHT:  ef_right(ge, gb, gctrl, gshift); break;
            case VK_HOME:
                if (gctrl && gn > 0) { int s2 = vis_step(-1, 1); if (s2 >= 0) { g_grepop_sel = s2; g_grepop_reveal = 1; } }
                else ef_home(ge, gshift);
                break;
            case VK_END:
                if (gctrl && gn > 0) { int s2 = vis_step(-1, -1); if (s2 >= 0) { g_grepop_sel = s2; g_grepop_reveal = 1; } }
                else ef_end(ge, gb, gshift);
                break;
            case VK_DELETE: ef_delete(ge, gb); break;
            case 'A':   // l'apercu a le focus : tout son texte ; sinon le champ
                if (gctrl) { if (g_grepop_focus == 2) grepop_ps_select_all(); else ef_select_all(ge, gb); }
                break;
            case 'F':   // le raccourci qui l'a ouvert : ramene au champ, texte selectionne
                if (gctrl && gshift) { if (g_grepop_pick_open >= 0) filters_menu(0); g_grepop_focus = 0; ef_select_all(&g_grepop_ef, g_grepop_query); }
                else if (gctrl && (g_grepop_focus == 2 || g_grepop_focus == 3)) grepop_pf_show();   // dans le fichier
                break;
            case 'C': case 'X': case 'V':
                // L'apercu se lit : on y copie, rien d'autre. Coller repart dans la phrase.
                if (g_grepop_focus == 2 && gctrl && vk == 'C') { grepop_ps_copy(hwnd); break; }
                if (g_grepop_focus == 2 && gctrl && vk == 'X') break;
                if (g_grepop_focus == 2 && gctrl) g_grepop_focus = 0;
                ef_clipboard_key(ge, gb, gcap, (unsigned)vk, gctrl, 0, hwnd);
                break;
            default: break;
        }
}

int grepop_char_eaten(unsigned c) {
    if (!g_grepop_eat_ch) return 0;
    unsigned e = g_grepop_eat_ch;
    g_grepop_eat_ch = 0;
    return c == e;
}

// La frappe va au champ qui a le focus.
void grepop_char(unsigned c) {
    // On tape (pas Ctrl+C, qui arrive ici en caractere 3) : c'est pour la phrase.
    if (g_grepop_focus == 2 && (c == '\b' || c >= 32)) g_grepop_focus = 0;
    // On corrige : le rouge s'en va. Pas sur le '' que Windows tire de la touche
    // Entree -- c'est elle qui vient de le poser.
    if (g_grepop_focus == 4 && (c == '\b' || c >= 32)) g_grepop_root_bad = 0;
    EditField *ge = grepop_focus_ef();
    int  gcap = 0;
    char *gb  = grepop_focus_buf(&gcap);
    if (c == '\b') ef_backspace(ge, gb);
    else if (c >= 32 && c != 127 && (c < 0xD800 || c > 0xDFFF)) ef_insert_cp(ge, gb, gcap, c);
}

// --- RECHERCHE DANS LE CONTENU : le popup (modele dans app/grepop.c) ---------------------------
// Il a le visage des palettes de l'app : la phrase en tete, deux pastilles dessous (OU l'on
// cherche, ce qu'on LIT), les correspondances groupees par fichier, les touches en pied. Au
// premier clic sur une correspondance, le popup s'elargit et l'apercu du fichier s'ouvre a droite
// (dessous si la fenetre est trop etroite pour deux colonnes).

// Un champ du popup : texte ou invite, selection et curseur quand il a le focus. Le clic qui pose
// le curseur est traite par l'appelant, qui seul sait quel champ prend le focus. `framed` = 1 :
// cadre de champ (masque, dossier : poses parmi d'autres controles) ; 0 = a plat (la phrase).
static float grepop_field_tx(float fx, int framed) {
    return fx + (framed ? UI_FIELD_PAD_X * g_dpi_scale : 0.0f);
}
static int grepop_field(const Theme *th, Font *f, EditField *ef, char *buf, const char *hint, int focused, int framed,
                        float fx, float fy, float fw, float fh, float text_right,
                        float px, float py, float pw, float ph) {
    int count = 0;
    float tx = grepop_field_tx(fx, framed);
    if (framed) field_frame(&g_small_arena, th, fx, fy, fw, fh, focused, 1.0f, px, py, pw, ph, &count);
    // I-beam sur la zone de saisie seulement : jusqu'a `text_right`, pas sur les options posees
    // au bout du champ (cf. ui_modal_field : un popup modal impose la fleche partout ailleurs).
    ui_modal_field(fx, fy, text_right - fx, fh);
    if (g_mouse_x >= (int)fx && g_mouse_x < (int)(fx + fw) && g_mouse_y >= (int)fy && g_mouse_y < (int)(fy + fh))
        g_hover_text = 1;
    if (ef->drag) ef_drag_to(ef, f, buf, (float)g_mouse_x - tx);
    field_text(&g_small_arena, f, th, ef, buf, hint, tx, fy, text_right - tx, fh,
               focused ? FIELD_FOCUS : 0, 1.0f, px, py, pw, ph, &count);
    return count;
}

// Largeurs et emission par MORCEAUX, en chasse fixe (l'apercu : du texte qu'on lit en colonnes)
// ou proportionnelle (les extraits de la liste, dans la police de l'interface).
static float seg_w(Font *f, int mono, const char *s, int a, int b) {
    char seg[GREP_PV_LINE + 8];
    int n = b - a;
    if (n <= 0) return 0.0f;
    if (n > (int)sizeof(seg) - 1) n = (int)sizeof(seg) - 1;
    memcpy(seg, s + a, (size_t)n); seg[n] = 0;
    return mono ? font_text_width_mono(f, seg) : font_text_width(f, seg);
}
static float mono_prefix_width(const char *s, int n) { return seg_w(&g_menu_font, 1, s, 0, n); }

// Le SURLIGNEUR des correspondances : fond jaune plein, texte fonce par-dessus. Le contraste d'un
// surligneur sur du papier, le meme sur un theme clair ou sombre, et sur la ligne choisie : un
// voile translucide tournait au brun sur les fonds sombres, et se perdait sous la selection.
static const Color GREP_HL_BG = { 0.99f, 0.84f, 0.27f, 1.0f };
static const Color GREP_HL_FG = { 0.11f, 0.10f, 0.07f, 1.0f };

typedef struct { int lo, hi; } HlRange;

// Emet s[a, b) a l'abscisse `x` (celle de s[a]) et en rend la largeur dans *w.
static int emit_seg(Font *f, int mono, const char *s, int a, int b, float x, float y, Color c,
                    float cx, float cy, float cw, float ch, float *w) {
    char seg[GREP_PV_LINE + 8];
    int n = b - a;
    *w = 0.0f;
    if (n <= 0) return 0;
    if (n > (int)sizeof(seg) - 1) n = (int)sizeof(seg) - 1;
    memcpy(seg, s + a, (size_t)n); seg[n] = 0;
    *w = mono ? font_text_width_mono(f, seg) : font_text_width(f, seg);
    if (x > cx + cw || x + *w < cx) return 0;   // tout entier hors du clip : rien a emettre
    return mono ? font_emit_text_mono(&g_small_arena, f, seg, x, y, COL(c), cx, cy, cw, ch)
                : font_emit_text(&g_small_arena, f, seg, x, y, COL(c), cx, cy, cw, ch);
}

// Une ligne dont les plages `r` (octets, croissantes, disjointes) sont surlignees : le fond sur la
// bande [bandy, bandy + bandh), puis le texte par morceaux, fonce sur le jaune.
static int emit_hl(Font *f, int mono, const char *s, float x, float y, float bandy, float bandh, Color fg,
                   const HlRange *r, int nr, float cx, float cy, float cw, float ch) {
    // L'abscisse avance morceau par morceau : remesurer le prefixe a chaque morceau coutait la
    // longueur de la ligne PAR morceau, et une ligne d'apercu fait jusqu'a GREP_PV_LINE.
    int count = 0, len = (int)strlen(s), pos = 0;
    float px = x, w;
    for (int k = 0; k <= nr; k++) {
        int lo = k < nr ? r[k].lo : len, hi = k < nr ? r[k].hi : len;
        if (lo < pos) lo = pos;
        if (lo > len) lo = len;
        if (hi > len) hi = len;
        if (hi < lo)  hi = lo;
        count += emit_seg(f, mono, s, pos, lo, px, y, fg, cx, cy, cw, ch, &w);
        px += w;
        if (hi > lo) {   // le fond jaune d'abord, le texte par-dessus
            float hw = seg_w(f, mono, s, lo, hi);
            count += push_rect(&g_small_arena, px - 1.0f, bandy, hw + 2.0f, bandh, COL(GREP_HL_BG),
                               2.0f * g_dpi_scale, cx, cy, cw, ch);
            count += emit_seg(f, mono, s, lo, hi, px, y, GREP_HL_FG, cx, cy, cw, ch, &w);
            px += w;
        }
        pos = hi;
    }
    return count;
}

// Colonne (octets, frontiere de caractere) la plus proche de `relx` dans une ligne en chasse fixe.
static int mono_col_at(const char *s, float relx) {
    float acc = 0.0f;
    int k = 0;
    while (s[k]) {
        int nx = utf8_next(s, k);
        char ch[8]; int cl = nx - k; if (cl > 7) cl = 7;
        memcpy(ch, s + k, (size_t)cl); ch[cl] = 0;
        float cw = font_text_width_mono(&g_menu_font, ch);
        if (relx < acc + cw * 0.5f) return k;
        acc += cw; k = nx;
    }
    return k;
}

// La selection de l'apercu, bornes dans l'ordre du texte.
static int grepop_ps_range(int *l0, int *c0, int *l1, int *c1) {
    if (!g_grepop_ps_on) return 0;
    int a = g_grepop_ps_l0, ac = g_grepop_ps_c0, b = g_grepop_ps_l1, bc = g_grepop_ps_c1;
    if (b < a || (b == a && bc < ac)) { int t = a; a = b; b = t; t = ac; ac = bc; bc = t; }
    *l0 = a; *c0 = ac; *l1 = b; *c1 = bc;
    return !(a == b && ac == bc);
}

// Ctrl+C dans l'apercu : le texte du fichier tel qu'il est ecrit (tabulations d'origine).
static void grepop_ps_copy(HWND hwnd) {
    int l0, c0, l1, c1;
    if (!grepop_ps_range(&l0, &c0, &l1, &c1)) return;
    char *t = grepop_preview_copy(l0, c0, l1, c1);
    if (t) { fileops_copy_text(t, hwnd); free(t); }
}

static void grepop_ps_select_all(void) {
    int nl = grepop_preview_nlines();
    if (nl <= 0) return;
    char b[GREP_PV_LINE];
    g_grepop_ps_on = 1;
    g_grepop_ps_l0 = 1;  g_grepop_ps_c0 = 0;
    g_grepop_ps_l1 = nl; g_grepop_ps_c1 = grepop_preview_line(nl, b, sizeof(b));
}

// Ctrl+F dans l'apercu : la barre de recherche s'ouvre et prend le clavier. Un bout de ligne
// selectionne devient ce qu'on cherche, comme dans un editeur.
static void grepop_pf_show(void) {
    int l0, c0, l1, c1;
    if (grepop_ps_range(&l0, &c0, &l1, &c1) && l0 == l1) {
        char b[GREP_PV_LINE];
        int ln = grepop_preview_line(l0, b, sizeof(b));
        if (c1 > ln) c1 = ln;
        int k = c1 - c0;
        if (k > 0 && k < (int)sizeof(g_grepop_pf_q)) { memcpy(g_grepop_pf_q, b + c0, (size_t)k); g_grepop_pf_q[k] = 0; }
    }
    g_grepop_pf_open = 1;
    g_grepop_focus = 3;
    ef_select_all(&g_grepop_pf_ef, g_grepop_pf_q);
}

static const char *grepop_hist_label(void *ud, int i) {
    (void)ud;
    if (g_grepop_hist_n == 0) return tr(STR_GREP_HIST_EMPTY);
    return (i >= 0 && i < g_grepop_hist_n) ? g_grepop_hist[i] : "";
}

void grepop_hist_toggle(void) {
    g_grepop_hist_open = !g_grepop_hist_open;
    if (g_grepop_hist_open) {
        filters_menu(0);
        g_grepop_hist_cur = g_grepop_hist_n > 0 ? 0 : -1;
        droplist_open(&g_grepop_hist_dl);
    } else droplist_close(&g_grepop_hist_dl);
    g_dirty = 1;
}

// Le separateur liste / apercu est-il sous (x, y) ? (curseur, cf. WM_SETCURSOR)
int grepop_split_at(int x, int y) {
    return g_grepop_open && g_grepop_pv_open &&
           (float)x >= g_grepop_split_x0 && (float)x < g_grepop_split_x1 &&
           (float)y >= g_grepop_split_y0 && (float)y < g_grepop_split_y1;
}

// Entree dans le champ du dossier. On accepte ce qu'on colle d'ordinaire : un chemin entre
// guillemets ("Copier en tant que chemin" de l'Explorateur en met), des '/' , une barre finale, une
// variable d'environnement (%USERPROFILE%\Documents). Il faut un chemin ABSOLU qui designe un
// dossier : un relatif dependrait du dossier courant du processus, que personne ne voit.
static void grepop_root_commit(void) {
    char t[1024];
    const char *a = g_grepop_root_buf;
    while (*a == ' ' || *a == '\t' || *a == '"') a++;
    snprintf(t, sizeof(t), "%s", a);
    size_t n = strlen(t);
    while (n > 0 && (t[n - 1] == ' ' || t[n - 1] == '\t' || t[n - 1] == '"')) t[--n] = 0;
    if (strchr(t, '%')) {
        wchar_t wi[1024], wo[2048];
        if (MultiByteToWideChar(CP_UTF8, 0, t, -1, wi, 1024)) {
            DWORD k = ExpandEnvironmentStringsW(wi, wo, 2048);
            if (k > 0 && k <= 2048) WideCharToMultiByte(CP_UTF8, 0, wo, -1, t, (int)sizeof(t), NULL, NULL);
        }
    }
    char np[1024];
    files_path_normalize(t, np, (int)sizeof(np));
    int absolute = (np[0] && np[1] == ':' && np[2] == '\\') || (np[0] == '\\' && np[1] == '\\');
    if (!absolute || !files_dir_exists(np)) { g_grepop_root_bad = 1; return; }
    grepop_set_root(np);
    g_grepop_focus = 0;
    ef_select_all(&g_grepop_ef, g_grepop_query);
}

// --- Petits elements du dessin ----------------------------------------------------------------

// `s` tel quel s'il tient dans `maxw`, sinon coupe sur un caractere entier et termine par "...".
static void fit_end(Font *f, const char *s, float maxw, char *out, int cap) {
    snprintf(out, (size_t)cap, "%s", s);
    if (font_text_width(f, out) <= maxw) return;
    char t[600];
    int k = 0, fit = 0;
    while (s[k]) {
        int nx = utf8_next(s, k);
        snprintf(t, sizeof(t), "%.*s\xE2\x80\xA6", nx, s);
        if (font_text_width(f, t) > maxw) break;
        fit = nx; k = nx;
    }
    snprintf(out, (size_t)cap, "%.*s\xE2\x80\xA6", fit, s);
}

// Meme chose par le DEBUT : c'est la fin d'un chemin qui le distingue de ses voisins.
static void fit_start(Font *f, const char *s, float maxw, char *out, int cap) {
    snprintf(out, (size_t)cap, "%s", s);
    if (font_text_width(f, out) <= maxw) return;
    const char *p = s;
    while (*p) {
        p += utf8_next(p, 0);
        snprintf(out, (size_t)cap, "\xE2\x80\xA6%s", p);
        if (font_text_width(f, out) <= maxw) return;
    }
}

// Survol d'une ligne : celui des lignes de la palette (et du listing), pour que les deux se lisent
// pareil.
static int row_hover(const Theme *th, float x, float y, float w, float h, float r,
                     float cx, float cy, float cw, float ch) {
    int count = 0;
    if (th->lit_soft) return push_rect(&g_small_arena, x, y, w, h, COL(th->hover), r, cx, cy, cw, ch);
    Color he = th->accent; he.a = 1.0f;
    count += push_rect(&g_small_arena, x, y, w, h, COL(he), r, cx, cy, cw, ch);
    count += push_rect(&g_small_arena, x + 1.0f, y + 1.0f, w - 2.0f, h - 2.0f, COL(theme_hover_fill(th)), r - 1.0f, cx, cy, cw, ch);
    return count;
}

// Une PASTILLE (portee, filtres) : contour fin, icone, libelle, chevron -- celles de la barre
// d'etat. Rend sa largeur ; *hov = survolee. `mark` : un point d'accent, des filtres modifies.
static float chip(const Theme *th, Font *f, float x, float y, float hgt, unsigned icon, const char *label,
                  float maxw, int open, int mark, int *hov, float cx, float cy, float cw, float ch, int *count) {
    float d = g_dpi_scale, padl = 10.0f * d, icw = 15.0f * d, chevw = 10.0f * d, dot = 6.0f * d;
    float fixed = padl + icw + 6.0f * d + (mark ? dot + 6.0f * d : 0.0f) + 7.0f * d + chevw + padl * 0.8f;
    char shown[600];
    fit_end(f, label, maxw - fixed, shown, (int)sizeof(shown));
    float w = fixed + font_text_width(f, shown);
    *hov = g_mouse_x >= (int)x && g_mouse_x < (int)(x + w) && g_mouse_y >= (int)y && g_mouse_y < (int)(y + hgt);
    Color edge = open ? th->accent : th->text_faint;
    if (!open) edge.a = 0.55f;
    *count += push_rect_outlined(&g_small_arena, x, y, w, hgt, edge, th->menu_bg, hgt * 0.5f, cx, cy, cw, ch);
    if (*hov || open)
        *count += push_rect(&g_small_arena, x + 1.0f, y + 1.0f, w - 2.0f, hgt - 2.0f, COL(th->hover), hgt * 0.5f - 1.0f, cx, cy, cw, ch);
    Color tc = (*hov || open) ? th->text : th->text_dim;
    float ix = x + padl;
    *count += font_emit_icon_sized(&g_small_arena, f, icon, ix, y, icw, hgt, 12.0f * d, COL(tc), cx, cy, cw, ch);
    float tx = ix + icw + 6.0f * d;
    *count += font_emit_text(&g_small_arena, f, shown, tx, y + (hgt - f->line_height) * 0.5f, COL(tc), cx, cy, cw, ch);
    tx += font_text_width(f, shown);
    if (mark) {
        tx += 6.0f * d;
        *count += push_rect(&g_small_arena, tx, y + (hgt - dot) * 0.5f, dot, dot, COL(th->accent), dot * 0.5f, cx, cy, cw, ch);
        tx += dot;
    }
    *count += font_emit_icon_sized(&g_small_arena, f, ICON_CHEVRON_DOWN, tx + 7.0f * d, y, chevw, hgt, 8.0f * d,
                                   COL(th->text_faint), cx, cy, cw, ch);
    return w;
}

// Ouvre le menu `m` (ou le referme s'il l'etait deja).
static void menu_toggle(int m) {
    if (g_grepop_pick_open == m) { filters_menu(0); return; }
    if (m == GREPOP_MENU_FILTERS) { filters_menu(1); return; }
    filters_menu(0);
    if (g_grepop_hist_open) grepop_hist_toggle();
    g_grepop_pick_open = m;
}

// Les filtres different de ceux de depart : la pastille le signale d'un point.
static int filters_modified(void) {
    return g_grepop_mask[0] ||
           g_grepop_pick[GREPOP_DIRS]  != grepop_pick_default(GREPOP_DIRS) ||
           g_grepop_pick[GREPOP_TYPES] != grepop_pick_default(GREPOP_TYPES);
}

// Le libelle de la pastille de PORTEE : le dossier et jusqu'ou l'on descend, ou la selection.
static void scope_label(char *out, int cap) {
    if (g_grepop_scope == GREPOP_SCOPE_SEL) {
        snprintf(out, (size_t)cap, "%s (%d)", tr(STR_GREP_SCOPE_SEL), g_grepop_selcount);
        return;
    }
    if (!g_grepop_root[0] || g_grepop_root[0] == ':') {   // une collection n'a pas de chemin
        snprintf(out, (size_t)cap, "%s", tr(g_grepop_scope == GREPOP_SCOPE_FOLDER ? STR_GREP_SCOPE_FOLDER : STR_GREP_SCOPE_TREE));
        return;
    }
    const char *base = g_grepop_root;
    size_t L = strlen(base);
    for (size_t i = L; i > 0; i--)
        if ((base[i - 1] == '\\' || base[i - 1] == '/') && i < L) { base += i; break; }
    snprintf(out, (size_t)cap, tr(g_grepop_scope == GREPOP_SCOPE_FOLDER ? STR_GREP_CHIP_FOLDER : STR_GREP_CHIP_TREE), base);
}

// Les TOUCHES du pied, comme celles de la palette : touche encadree, puis ce qu'elle fait. Les
// jetons d'un meme groupe se suivent serres ; entre deux groupes, un vrai blanc.
typedef struct { const char *s; int cap; int grp; } KeyTok;

// LE POPUP, de haut en bas :
//   loupe (historique) | la phrase ............................ Aa  ab  apercu  fermer
//   [portee v] [filtres v] ......................................... bilan  relancer
//   les correspondances, par fichier       |  l'apercu du fichier (au premier clic)
//   les touches
void draw_grepop(const Theme *th, int w, int h) {
    if (!g_grepop_open) return;
    int   count = 0;
    Font *F = &g_menu_font;
    float d = g_dpi_scale, lh = F->line_height, lhp = lh;   // l'apercu : meme police, face fixe
    float pad = UI_PAD_CARD * d;
    const int soft = th->lit_soft;
    Color litfill = soft ? th->accent_dim : th->accent;
    Color onlit   = soft ? th->accent : (Color){ 1, 1, 1, 1 };
    Color onlit_d = soft ? th->text_dim : (Color){ 1, 1, 1, 0.80f };
    groups_sync();

    // --- La boite. Sans apercu : la largeur et la place de la palette de commandes. Avec : elle
    //     s'elargit vers la droite, le bord gauche de la liste reste ou il etait tant que l'apercu
    //     tient. Fenetre trop etroite pour deux colonnes : l'apercu passe SOUS la liste.
    float fw = (float)w, fh = (float)h;
    float wn = 860.0f * d; if (wn > fw - 80.0f) wn = fw - 80.0f;
    int pvon = g_grepop_pv_open;
    int side = pvon && fw - 48.0f * d >= 900.0f * d;
    s_split_side = side;
    float pw = wn, px = (fw - wn) * 0.5f;
    if (side) {
        pw = wn * 1.95f;
        if (pw > fw - 48.0f * d) pw = fw - 48.0f * d;
        if (pw < 900.0f * d) pw = 900.0f * d;
        if (px + pw > fw - 24.0f * d) px = fw - 24.0f * d - pw;
        if (px < 24.0f * d) px = 24.0f * d;
    }
    px = (float)(int)px; pw = (float)(int)pw;
    float py = 48.0f * d, ph = fh * 0.80f;
    if (ph > fh - py - 24.0f * d) ph = fh - py - 24.0f * d;
    if (ph < 360.0f * d) {
        ph = 360.0f * d;
        if (py + ph > fh - 8.0f) py = fh - 8.0f - ph;
        if (py < 8.0f) { py = 8.0f; ph = fh - 16.0f; }
    }
    py = (float)(int)py; ph = (float)(int)ph;
    g_grepop_x = px; g_grepop_y = py; g_grepop_w = pw; g_grepop_h = ph;

    // Les menus deroules (filtres, portee, historique) passent PAR-DESSUS le reste, mais sont
    // dessines en dernier : ce qu'ils recouvrent ne doit ni s'allumer ni recevoir le clic. La
    // souris est donc retiree du dessin tant qu'elle est sur l'un d'eux, et rendue au moment de le
    // dessiner ; un clic ailleurs le referme et ne fait rien d'autre -- un geste, un effet.
    int menu_click = 0, menu_dbl = 0, menu_hover = 0, saved_mx = g_mouse_x, saved_my = g_mouse_y;
    if (g_grepop_pick_open >= 0) {
        int inl = g_mouse_x >= (int)g_grepop_pick_lx && g_mouse_x < (int)(g_grepop_pick_lx + g_grepop_pick_lw) &&
                  g_mouse_y >= (int)g_grepop_pick_ly && g_mouse_y < (int)(g_grepop_pick_ly + g_grepop_pick_lh);
        int inb = 0;   // l'une des pastilles : elle bascule elle-meme (refermer, ou passer a l'autre menu)
        for (int f = 0; f < 2; f++)
            inb |= g_mouse_x >= (int)g_grepop_pick_bx[f] && g_mouse_x < (int)(g_grepop_pick_bx[f] + g_grepop_pick_bw[f]) &&
                   g_mouse_y >= (int)g_grepop_pick_by[f] && g_mouse_y < (int)(g_grepop_pick_by[f] + g_grepop_pick_bh[f]);
        if (inl) {
            menu_hover = 1; menu_click = g_click || g_dblclick; menu_dbl = g_dblclick;
            g_click = 0; g_dblclick = 0; g_mouse_x = -10000; g_mouse_y = -10000;
        }
        else if (!inb && (g_click || g_dblclick)) { filters_menu(0); g_click = 0; g_dblclick = 0; }
    }
    if (g_grepop_hist_open) {
        int inb = g_mouse_x >= (int)g_grepop_histb_x && g_mouse_x < (int)(g_grepop_histb_x + g_grepop_histb_w) &&
                  g_mouse_y >= (int)g_grepop_histb_y && g_mouse_y < (int)(g_grepop_histb_y + g_grepop_histb_h);
        if (droplist_over(&g_grepop_hist_dl)) { g_mouse_x = -10000; g_mouse_y = -10000; }   // le clic reste a la liste
        else if (!inb && (g_click || g_dblclick)) { grepop_hist_toggle(); g_click = 0; g_dblclick = 0; }
    }

    count += push_card(&g_small_arena, th, &CARD_PALETTE, px, py, pw, ph, th->menu_bg, 1.0f, 0, 0, fw, fh);

    int n = g_grepop_res.n;
    int st_done = 0, st_total = 0;
    int status = grepop_status(&st_done, &st_total);

    // ================= La phrase : loupe (historique), champ, options, apercu, fermer =================
    float sx = px + pad, sy = py + pad, sw = pw - 2.0f * pad, searchh = UI_H_FIELD * d;
    float btnw = UI_W_BTN_CARD * d, right = sx + sw;
    {   // FERMER, tout a droite comme sur toute fenetre : Echap n'est pas une evidence pour tout
        // le monde, et un clic a cote du popup ne le ferme pas (il est modal).
        float bx = right - btnw;
        int bst = button_icon(&g_small_arena, F, th, &BTN_CARD_CLOSE, bx, sy, btnw, searchh, ICON_WIN_CLOSE,
                              13.0f * d, 0, 1.0f, px, py, pw, ph, &count, 0);
        if (bst & BTN_HOVERED) {
            g_hover_link = 1;
            if (tooltip_hover("grepop.close", bx, sy + searchh + 4.0f * d, TT_BELOW)) tooltip_row(tr(STR_KEY_ESC), tr(STR_CP_CLOSE));
        }
        if (bst & BTN_CLICKED) { grepop_close(); g_dirty = 1; return; }
        right = bx;
    }
    {   // L'APERCU : allume quand il est ouvert.
        float bx = right - btnw;
        int bst = button_icon(&g_small_arena, F, th, &BTN_CARD, bx, sy, btnw, searchh, ICON_VIEWCOL,
                              14.0f * d, pvon ? BTN_ACTIVE : 0, 1.0f, px, py, pw, ph, &count, 0);
        if (bst & BTN_HOVERED) {
            g_hover_link = 1;
            if (tooltip_hover("grepop.preview", bx, sy + searchh + 4.0f * d, TT_BELOW)) {
                char k[64]; snprintf(k, sizeof(k), "%s+%s", tr(STR_KEY_CTRL), tr(STR_KEY_SPACE));
                tooltip_row(k, tr(STR_GREP_TIP_PREVIEW));
            }
        }
        if (bst & BTN_CLICKED) pv_set_open(!pvon);
        right = bx - 6.0f * d;
    }
    // Les options, au bout du champ : elles qualifient ce qu'on y tape. "Aa" casse exacte, "ab"
    // souligne mot entier (les notations des editeurs) -- poses de droite a gauche.
    const char *opts[2] = { "ab", "Aa" };
    int *ovals[2] = { &g_grepop_word, &g_grepop_case };
    float obh = searchh - 10.0f * d, oby = sy + 5.0f * d, ox = right;
    for (int k = 0; k < 2; k++) {
        float obw = font_text_width(F, opts[k]) + 14.0f * d, bx = ox - obw;
        int on = *ovals[k];
        int bhov = g_mouse_x >= (int)bx && g_mouse_x < (int)(bx + obw) &&
                   g_mouse_y >= (int)oby && g_mouse_y < (int)(oby + obh);
        Color bg = th->accent; bg.a = 0.26f;
        if (on)        count += push_rect(&g_small_arena, bx, oby, obw, obh, COL(bg), 4.0f * d, px, py, pw, ph);
        else if (bhov) count += push_rect(&g_small_arena, bx, oby, obw, obh, COL(th->hover), 4.0f * d, px, py, pw, ph);
        float tw = font_text_width(F, opts[k]), tx = bx + (obw - tw) * 0.5f, ty = oby + (obh - lh) * 0.5f;
        Color tc = on ? th->accent : (bhov ? th->text : th->text_dim);
        count += font_emit_text(&g_small_arena, F, opts[k], tx, ty, COL(tc), px, py, pw, ph);
        if (k == 0)   // mot entier : souligne
            count += push_rect(&g_small_arena, tx, ty + lh - 1.0f * d, tw, 1.0f * d, COL(tc), 0, px, py, pw, ph);
        if (bhov) {
            g_hover_link = 1; g_hover_text = 0;
            if (tooltip_hover(k == 0 ? "grepop.word" : "grepop.case", bx, oby + obh + 6.0f * d, TT_BELOW))
                tooltip_row("", tr(k == 0 ? STR_GREP_TIP_WORD : STR_GREP_TIP_CASE));
        }
        if (bhov && (g_click || g_dblclick)) { *ovals[k] = !*ovals[k]; g_click = 0; g_dblclick = 0; g_dirty = 1; settings_mark_dirty(); }
        ox = bx - 4.0f * d;
    }
    {   // L'historique : la loupe et son chevron, a gauche du champ (Alt+Bas au clavier).
        float hbw = 34.0f * d, hbh = searchh - 6.0f * d, hbx = sx, hby = sy + 3.0f * d;
        g_grepop_histb_x = hbx; g_grepop_histb_y = hby; g_grepop_histb_w = hbw; g_grepop_histb_h = hbh;
        int hhov = g_mouse_x >= (int)hbx && g_mouse_x < (int)(hbx + hbw) && g_mouse_y >= (int)hby && g_mouse_y < (int)(hby + hbh);
        if (hhov || g_grepop_hist_open)
            count += push_rect(&g_small_arena, hbx, hby, hbw, hbh, COL(th->hover), 4.0f * d, px, py, pw, ph);
        Color ic = (hhov || g_grepop_hist_open) ? th->text : th->text_dim;
        count += font_emit_icon_sized(&g_small_arena, F, ICON_M_SEARCH, hbx + 4.0f * d, hby, 20.0f * d, hbh,
                                      15.0f * d, COL(ic), px, py, pw, ph);
        count += font_emit_icon_sized(&g_small_arena, F, ICON_CHEVRON_DOWN, hbx + 22.0f * d, hby, 10.0f * d, hbh,
                                      7.0f * d, COL(ic), px, py, pw, ph);
        if (hhov) {
            g_hover_link = 1;
            if (!g_grepop_hist_open && tooltip_hover("grepop.hist", hbx, hby + hbh + 4.0f * d, TT_BELOW)) {
                char k[64]; snprintf(k, sizeof(k), "%s+%s", tr(STR_KEY_ALT), tr(STR_KEY_DOWN));
                tooltip_row(k, tr(STR_GREP_HIST_TIP));
            }
            if (g_click || g_dblclick) { grepop_hist_toggle(); g_click = 0; g_dblclick = 0; }
        }
    }
    float qx = sx + 38.0f * d;
    count += grepop_field(th, F, &g_grepop_ef, g_grepop_query, tr(STR_GREP_PLACEHOLDER), g_grepop_focus == 0, 0,
                          qx, sy, ox - qx, searchh, ox - 8.0f * d, px, py, pw, ph);
    {   // Clic dans la phrase (hors options) : focus + curseur (double-clic : le mot).
        int fhov = g_mouse_x >= (int)qx && g_mouse_x < (int)ox &&
                   g_mouse_y >= (int)sy && g_mouse_y < (int)(sy + searchh);
        if (fhov && (g_click || g_dblclick)) {
            g_grepop_focus = 0;
            float relx = (float)g_mouse_x - grepop_field_tx(qx, 0);
            if (g_dblclick) ef_click_word(&g_grepop_ef, F, g_grepop_query, relx);
            else            ef_click(&g_grepop_ef, F, g_grepop_query, relx);
            g_click = 0; g_dblclick = 0;
        }
    }
    {   Color sl = th->text_faint; sl.a = 0.25f;
        count += push_rect(&g_small_arena, sx, sy + searchh, sw, 1.0f, COL(sl), 0, px, py, pw, ph); }

    // ================= Les pastilles ; a droite, le bilan et relancer =================
    float chy = sy + searchh + 8.0f * d, chh = lh + 10.0f * d;
    float chx = sx, bil_r = sx + sw;
    {   // RELANCER (F5) : les fichiers ont pu changer depuis.
        float bsz = chh, bx = sx + sw - bsz;
        int bhov = g_mouse_x >= (int)bx && g_mouse_x < (int)(bx + bsz) && g_mouse_y >= (int)chy && g_mouse_y < (int)(chy + bsz);
        if (bhov) count += push_rect(&g_small_arena, bx, chy, bsz, bsz, COL(th->hover), 4.0f * d, px, py, pw, ph);
        count += font_emit_icon_sized(&g_small_arena, F, 0xE72C, bx, chy, bsz, bsz, 12.0f * d,
                                      COL(bhov ? th->text : th->text_dim), px, py, pw, ph);
        if (bhov) {
            g_hover_link = 1;
            if (tooltip_hover("grepop.rerun", bx, chy + bsz + 4.0f * d, TT_BELOW)) tooltip_row("", tr(STR_GREP_TIP_RERUN));
            if (g_click || g_dblclick) { grepop_rerun(); g_click = 0; g_dblclick = 0; g_dirty = 1; }
        }
        bil_r = bx - 8.0f * d;
    }
    float chipmax = sw * 0.42f;
    if (g_grepop_focus == 4) {
        // Le DOSSIER se tape (ou se colle) : le champ prend la place de la pastille, Entree le
        // valide, Echap rend la pastille.
        float fwid = sw * 0.5f;
        g_grepop_pick_bx[GREPOP_MENU_SCOPE] = chx; g_grepop_pick_by[GREPOP_MENU_SCOPE] = chy;
        g_grepop_pick_bw[GREPOP_MENU_SCOPE] = fwid; g_grepop_pick_bh[GREPOP_MENU_SCOPE] = chh;
        int fhov = g_mouse_x >= (int)chx && g_mouse_x < (int)(chx + fwid) && g_mouse_y >= (int)chy && g_mouse_y < (int)(chy + chh);
        if (fhov && (g_click || g_dblclick)) {
            float relx = (float)g_mouse_x - grepop_field_tx(chx, 1);
            if (g_dblclick) ef_click_word(&g_grepop_root_ef, F, g_grepop_root_buf, relx);
            else            ef_click(&g_grepop_root_ef, F, g_grepop_root_buf, relx);
            g_click = 0; g_dblclick = 0; g_dirty = 1;
        }
        count += grepop_field(th, F, &g_grepop_root_ef, g_grepop_root_buf, tr(STR_GREP_ROOT_HINT), 1, 1,
                              chx, chy, fwid, chh, chx + fwid - 6.0f * d, px, py, pw, ph);
        if (fhov && tooltip_hover("grepop.root", chx, chy + chh + 4.0f * d, TT_BELOW))
            tooltip_row("", tr(g_grepop_root_bad ? STR_GREP_ROOT_BAD : STR_GREP_TIP_ROOT));
        if (g_grepop_root_bad) {   // Entree sur un chemin qui n'est pas un dossier : lisere rouge
            Color bad = { 0.94f, 0.40f, 0.40f, 1.0f };
            count += push_ring4(&g_small_arena, chx, chy, fwid, chh, COL(bad), 4.0f * d, 4.0f * d, 4.0f * d, 4.0f * d,
                                1.0f * d, px, py, pw, ph);
        }
        chx += fwid + 8.0f * d;
    } else {
        char lbl[600]; scope_label(lbl, (int)sizeof(lbl));
        int hov = 0, open = g_grepop_pick_open == GREPOP_MENU_SCOPE;
        float cwid = chip(th, F, chx, chy, chh, ICON_BFOLDER, lbl, chipmax, open, 0, &hov, px, py, pw, ph, &count);
        g_grepop_pick_bx[GREPOP_MENU_SCOPE] = chx; g_grepop_pick_by[GREPOP_MENU_SCOPE] = chy;
        g_grepop_pick_bw[GREPOP_MENU_SCOPE] = cwid; g_grepop_pick_bh[GREPOP_MENU_SCOPE] = chh;
        if (hov) {
            g_hover_link = 1;
            if (g_grepop_pick_open < 0 && g_grepop_root[0] && g_grepop_root[0] != ':' &&
                tooltip_hover("grepop.scope", chx, chy + chh + 4.0f * d, TT_BELOW))
                tooltip_row("", g_grepop_root);
            if (g_click || g_dblclick) { menu_toggle(GREPOP_MENU_SCOPE); g_click = 0; g_dblclick = 0; g_dirty = 1; }
        }
        chx += cwid + 6.0f * d;
    }
    {   int hov = 0, open = g_grepop_pick_open == GREPOP_MENU_FILTERS;
        float cwid = chip(th, F, chx, chy, chh, ICON_FILTER, tr(STR_GREP_FILTERS), chipmax, open, filters_modified(),
                          &hov, px, py, pw, ph, &count);
        g_grepop_pick_bx[GREPOP_MENU_FILTERS] = chx; g_grepop_pick_by[GREPOP_MENU_FILTERS] = chy;
        g_grepop_pick_bw[GREPOP_MENU_FILTERS] = cwid; g_grepop_pick_bh[GREPOP_MENU_FILTERS] = chh;
        if (hov) {
            g_hover_link = 1;
            // Ce qui est filtre, sans ouvrir le menu.
            if (g_grepop_pick_open < 0 && tooltip_hover("grepop.filters", chx, chy + chh + 4.0f * d, TT_BELOW)) {
                char s1[512], s2[512];
                grepop_pick_summary(GREPOP_TYPES, s1, sizeof(s1));
                grepop_pick_summary(GREPOP_DIRS,  s2, sizeof(s2));
                tooltip_row(tr(STR_GREP_TYPES), s1[0] ? s1 : "\xE2\x80\x94");
                tooltip_row(tr(STR_GREP_EXCLUDE), s2[0] ? s2 : "\xE2\x80\x94");
                if (g_grepop_mask[0]) tooltip_row(tr(STR_GREP_MASK), g_grepop_mask);
            }
            if (g_click || g_dblclick) { menu_toggle(GREPOP_MENU_FILTERS); g_click = 0; g_dblclick = 0; g_dirty = 1; }
        }
        chx += cwid + 14.0f * d;
    }
    {   // --- Le BILAN (ou ce qui tourne), cale a droite ; ce que la passe a ecarte, au survol.
        char msg[320] = "";
        if (status == 1) snprintf(msg, sizeof(msg), "%s", tr(STR_GREP_WALKING));
        else if (status == 2) {
            int w0 = snprintf(msg, sizeof(msg), tr(STR_GREP_RUNNING), st_done, st_total);
            if (w0 < 0) w0 = 0;
            // Le parcours court encore : le total est provisoire, et on le dit.
            if (grepop_walking()) snprintf(msg + w0, sizeof(msg) - (size_t)w0, " \xC2\xB7 %s", tr(STR_GREP_WALKING));
        } else if (n > 0) {
            char m[128];
            snprintf(m, sizeof(m), trn(STR_GREP_N_MATCHES, n), n);
            int w0 = snprintf(msg, sizeof(msg), trn(STR_GREP_N_FILES, g_grepop_res.files_hit), m, g_grepop_res.files_hit);
            if (w0 < 0) w0 = 0;
            if (g_grepop_res.truncated)
                snprintf(msg + w0, sizeof(msg) - (size_t)w0, " \xC2\xB7 %s", tr(STR_GREP_TRUNC));
        }
        char shown[320];
        float room = bil_r - chx - (status ? 16.0f * d : 0.0f);
        fit_end(F, msg, room > 0.0f ? room : 0.0f, shown, (int)sizeof(shown));
        float mw = msg[0] ? font_text_width(F, shown) : 0.0f, mx = bil_r - mw, ty = chy + (chh - lh) * 0.5f;
        if (msg[0] && room > 20.0f * d)
            count += font_emit_text(&g_small_arena, F, shown, mx, ty, COL(th->text_faint), chx, py, bil_r - chx, ph);
        if (status != 0 && mx - 12.0f * d > chx) {
            count += push_spinner(&g_small_arena, mx - 10.0f * d, chy + chh * 0.5f, 5.0f * d,
                                  th->accent, (unsigned)GetTickCount64(), px, py, pw, ph);
            g_dirty = 1;
        }
        int bhov = msg[0] && g_mouse_x >= (int)mx && g_mouse_x < (int)bil_r && g_mouse_y >= (int)chy && g_mouse_y < (int)(chy + chh);
        if (bhov && status == 0 && (g_grepop_res.skip_bin || g_grepop_res.skip_size || g_grepop_res.skip_index) &&
            tooltip_hover("grepop.skipped", mx, chy + chh + 4.0f * d, TT_BELOW)) {
            char sk[256];
            snprintf(sk, sizeof(sk), tr(STR_GREP_SKIPPED), g_grepop_res.skip_bin, g_grepop_res.skip_size);
            tooltip_row("", sk);
            if (g_grepop_res.skip_index > 0) {
                snprintf(sk, sizeof(sk), tr(STR_GREP_SKIPPED_INDEX), g_grepop_res.skip_index);
                tooltip_row("", sk);
            }
        }
    }

    // ================= Liste | separateur | apercu =================
    float bodyy = chy + chh + 8.0f * d;
    float footh = lh + 14.0f * d, footy = py + ph - footh;
    {   Color sl = th->text_faint; sl.a = 0.22f;
        count += push_rect(&g_small_arena, px + 1.0f, footy, pw - 2.0f, 1.0f, COL(sl), 0, px, py, pw, ph); }
    float splh = 8.0f * d;
    float hdr_h = lh + 12.0f * d, hit_h = lh + 8.0f * d, pvlh = lhp + 3.0f * d;
    float lx = px + 5.0f * d, lw = pw - 10.0f * d, ly = bodyy, lhgt = footy - bodyy;
    float pvx = 0.0f, pvy = 0.0f, pvw = 0.0f, pvh = 0.0f;   // l'apercu, en-tete compris
    g_grepop_split_x0 = g_grepop_split_x1 = g_grepop_split_y0 = g_grepop_split_y1 = 0.0f;
    if (pvon) {
        if (side) {
            float avail = pw - splh, minl = 300.0f * d, minp = 360.0f * d;
            if (g_grepop_split_drag) {
                if (!g_lbtn_held) { g_grepop_split_drag = 0; settings_mark_dirty(); }
                else if (g_mouse_x > -10000) {   // position inconnue (souris sortie) : on garde la derniere
                    g_grepop_split = ((float)g_mouse_x - px - splh * 0.5f) / (avail > 1.0f ? avail : 1.0f);
                    if (g_grepop_split < 0.15f) g_grepop_split = 0.15f;   // les bornes que relit settings_load
                    if (g_grepop_split > 0.85f) g_grepop_split = 0.85f;
                    g_dirty = 1;
                }
            }
            float listw = (float)(int)(avail * g_grepop_split);
            if (listw > avail - minp) listw = avail - minp;
            if (listw < minl) listw = minl;
            lw = listw - 5.0f * d;
            g_grepop_split_x0 = px + listw; g_grepop_split_x1 = px + listw + splh;
            g_grepop_split_y0 = bodyy;      g_grepop_split_y1 = footy;
            pvx = px + listw + splh; pvw = px + pw - 1.0f - pvx; pvy = bodyy; pvh = footy - bodyy;
        } else {
            float avail = footy - bodyy - splh, minl = hit_h * 3.0f, minp = pvlh * 4.0f + hdr_h;
            if (g_grepop_split_drag) {
                if (!g_lbtn_held) { g_grepop_split_drag = 0; settings_mark_dirty(); }
                else if (g_mouse_y > -10000) {
                    g_grepop_split = ((float)g_mouse_y - bodyy - splh * 0.5f) / (avail > 1.0f ? avail : 1.0f);
                    if (g_grepop_split < 0.15f) g_grepop_split = 0.15f;
                    if (g_grepop_split > 0.85f) g_grepop_split = 0.85f;
                    g_dirty = 1;
                }
            }
            lhgt = (float)(int)(avail * g_grepop_split);
            if (lhgt > avail - minp) lhgt = avail - minp;
            if (lhgt < minl) lhgt = minl;
            g_grepop_split_x0 = px;               g_grepop_split_x1 = px + pw;
            g_grepop_split_y0 = bodyy + lhgt;     g_grepop_split_y1 = bodyy + lhgt + splh;
            pvx = px + 1.0f; pvw = pw - 2.0f; pvy = bodyy + lhgt + splh; pvh = footy - pvy;
        }
    }
    s_list_x = lx; s_list_w = lw; g_grepop_list_y = ly; g_grepop_list_h = lhgt;
    g_grepop_rowh = hit_h;

    // --- Les correspondances, sous leur fichier.
    groups_layout(hdr_h, hit_h);
    float lpad = 2.0f * d, total = s_ng > 0 ? s_gy[s_ng] : 0.0f;
    if (g_grepop_reveal && g_grepop_sel >= 0 && g_grepop_sel < n && s_ng > 0) {
        // La selection venue du clavier est amenee a l'ecran ; le premier resultat d'un fichier
        // amene son en-tete avec lui.
        g_grepop_reveal = 0;
        int g = group_of(g_grepop_sel);
        float ry = s_gy[g], rh = hdr_h;
        if (!s_gcoll[g]) {
            ry += hdr_h + (float)(g_grepop_sel - s_gstart[g]) * hit_h; rh = hit_h;
            if (g_grepop_sel == s_gstart[g]) { ry -= hdr_h; rh += hdr_h; }
        }
        g_grepop_scroll = scroll_reveal(g_grepop_scroll, lhgt - 2.0f * lpad, ry, rh);
    }
    scroll_layout(&g_grepop_sv, &SCROLL_CARD, &g_grepop_scroll, lx, ly, lw, lhgt, total + 2.0f * lpad);
    scroll_input(&g_grepop_sv, &SCROLL_CARD);
    count += scroll_draw(&g_small_arena, th, &SCROLL_CARD, &g_grepop_sv, 1.0f, lx, ly, lw, lhgt, NULL);
    float rw = lw - (g_grepop_sv.has_bar ? scroll_gutter(&SCROLL_CARD) : 0.0f);
    if (n == 0 && status == 0 && g_grepop_query[0]) {
        // Pourquoi c'est vide, dit au milieu de la liste -- une seule phrase, la vraie raison.
        int setn = grepop_set_count();
        const char *msg = setn == 0 ? tr(STR_GREP_NOFILES)
                        : (g_grepop_res.files_scanned == 0 && g_grepop_res.skip_mask > 0) ? tr(STR_GREP_MASK_NONE)
                        : setn > 0 ? tr(STR_GREP_NONE) : "";
        float mw = font_text_width(F, msg);
        if (msg[0])
            count += font_emit_text(&g_small_arena, F, msg, lx + (rw - mw) * 0.5f, ly + 18.0f * d,
                                    COL(th->text_faint), lx, ly, rw, lhgt);
    }
    float brnd = 5.0f * d * theme_round(th), icsz = (float)icons_size();
    Color band;
    {   float a = 0.05f;   // l'en-tete d'un fichier : la bande des en-tetes de la palette
        band = (Color){ th->panel.r * (1 - a) + th->text.r * a, th->panel.g * (1 - a) + th->text.g * a,
                        th->panel.b * (1 - a) + th->text.b * a, 1.0f }; }
    int g0 = 0;
    {   float top = g_grepop_scroll - lpad;
        int a = 0, b = s_ng - 1;
        while (a < b) { int m = (a + b + 1) / 2; if (s_gy[m] <= top) a = m; else b = m - 1; }
        g0 = a;
    }
    float base = ly + lpad - g_grepop_scroll;
    int lclick = 0;   // un clic de la liste a ete pris (il ne descend pas plus bas)
    for (int g = g0; g < s_ng; g++) {
        float gy = base + s_gy[g];
        if (gy > ly + lhgt) break;
        int st = s_gstart[g], en = s_gstart[g + 1];
        int idle = !scroll_is_dragging(&g_grepop_sv) && !g_grepop_split_drag;
        if (gy + hdr_h > ly) {
            // --- L'en-tete : chevron, icone du fichier, nom, son dossier, combien de lignes.
            float rcy = gy > ly ? gy : ly;
            float rch = (gy + hdr_h < ly + lhgt ? gy + hdr_h : ly + lhgt) - rcy;
            int hov = idle && g_mouse_x >= (int)lx && g_mouse_x < (int)(lx + rw) &&
                      g_mouse_y >= (int)gy && g_mouse_y < (int)(gy + hdr_h) &&
                      g_mouse_y >= (int)ly && g_mouse_y < (int)(ly + lhgt);
            if (hov) count += row_hover(th, lx, gy + 1.0f, rw, hdr_h - 2.0f, brnd, lx, ly, rw, lhgt);
            else     count += push_rect(&g_small_arena, lx, gy + 1.0f, rw, hdr_h - 2.0f, COL(band), brnd, lx, ly, rw, lhgt);
            float chvx = lx + 6.0f * d;
            count += font_emit_icon_sized(&g_small_arena, F, s_gcoll[g] ? ICON_CHEVRON_RIGHT : ICON_CHEVRON_DOWN, chvx, gy,
                                          14.0f * d, hdr_h, 10.0f * d, COL(th->text_dim), lx, rcy, rw, rch);
            const char *nm = grepop_hit_name(st);
            float ix = chvx + 18.0f * d, u0, v0, u1, v1;
            icons_get(nm, 0, 0, &u0, &v0, &u1, &v1);
            count += push_icon(&g_small_arena, ix, gy + (hdr_h - icsz) * 0.5f, icsz, u0, v0, u1, v1, lx, rcy, rw, rch);
            char cnt[16]; snprintf(cnt, sizeof(cnt), "%d", en - st);
            float cntw = font_text_width(F, cnt), cntx = lx + rw - 10.0f * d - cntw, ty = gy + (hdr_h - lh) * 0.5f;
            count += font_emit_text(&g_small_arena, F, cnt, cntx, ty, COL(th->text_faint), lx, rcy, rw, rch);
            float nx = ix + icsz + 7.0f * d, nlim = cntx - 12.0f * d;
            char nshown[600];
            fit_end(F, nm, nlim - nx > 0.0f ? nlim - nx : 0.0f, nshown, (int)sizeof(nshown));
            count += font_emit_text(&g_small_arena, F, nshown, nx, ty, COL(th->text), nx, rcy, nlim - nx, rch);
            float dx = nx + font_text_width(F, nshown) + 10.0f * d;
            if (dx < nlim) {
                char rel[1024], rshown[1100];
                grepop_hit_reldir(st, rel, sizeof(rel));
                fit_start(F, rel, nlim - dx, rshown, (int)sizeof(rshown));
                if (rel[0]) count += font_emit_text(&g_small_arena, F, rshown, dx, ty, COL(th->text_faint), dx, rcy, nlim - dx, rch);
            }
            if (hov) g_hover_link = 1;
            if (hov && (g_click || g_dblclick) && !lclick) {   // replier / deplier
                s_gcoll[g] = (unsigned char)!s_gcoll[g];
                g_click = 0; g_dblclick = 0; lclick = 1; g_dirty = 1;
            }
        }
        if (s_gcoll[g]) continue;
        // --- Ses correspondances : le numero de ligne (une colonne par fichier), puis la ligne.
        char nb[16]; snprintf(nb, sizeof(nb), "%d", g_grepop_res.hits[en - 1].line);
        float numw = font_text_width(F, nb);
        int k0 = 0;
        if (gy + hdr_h < ly) k0 = (int)((ly - gy - hdr_h) / hit_h);
        for (int i = st + k0; i < en; i++) {
            float ry = gy + hdr_h + (float)(i - st) * hit_h;
            if (ry > ly + lhgt) break;
            float rcy = ry > ly ? ry : ly;
            float rch = (ry + hit_h < ly + lhgt ? ry + hit_h : ly + lhgt) - rcy;
            int hov = idle && g_mouse_x >= (int)lx && g_mouse_x < (int)(lx + rw) &&
                      g_mouse_y >= (int)ry && g_mouse_y < (int)(ry + hit_h) &&
                      g_mouse_y >= (int)ly && g_mouse_y < (int)(ly + lhgt);
            int sel = (i == g_grepop_sel);
            if (sel)      count += push_rect(&g_small_arena, lx, ry, rw, hit_h, COL(litfill), brnd, lx, ly, rw, lhgt);
            else if (hov) count += row_hover(th, lx, ry, rw, hit_h, brnd, lx, ly, rw, lhgt);
            const GrepHit *ht = &g_grepop_res.hits[i];
            float ty = ry + (hit_h - lh) * 0.5f;
            char lnum[16]; snprintf(lnum, sizeof(lnum), "%d", ht->line);
            float numx1 = lx + 30.0f * d + numw;
            count += font_emit_text(&g_small_arena, F, lnum, numx1 - font_text_width(F, lnum), ty,
                                    COL(sel ? onlit_d : th->text_faint), lx, rcy, rw, rch);
            float tx0 = numx1 + 12.0f * d, textw = lx + rw - 10.0f * d - tx0;
            // L'extrait : blancs de tete retires (la plage suit), tabulations rendues par un espace
            // -- un octet pour un octet, la plage reste juste.
            char ex[GREP_EXCERPT]; int lo = ht->lo, hi = ht->hi;
            {   int s = 0;
                while (ht->text[s] == ' ' || ht->text[s] == '\t') s++;
                if (s > lo) s = lo;
                int k = 0;
                for (const char *q = ht->text + s; *q && k < GREP_EXCERPT - 1; q++) ex[k++] = (*q == '\t') ? ' ' : *q;
                ex[k] = 0;
                lo -= s; hi -= s; if (hi > k) hi = k; if (lo > hi) lo = hi; if (lo < 0) lo = 0;
            }
            // La correspondance doit rester VISIBLE meme loin dans la ligne. Si elle sortirait de
            // la colonne -- et seulement alors : une ligne qui tient se lit depuis son debut --, on
            // decale le debut jusqu'a ce qu'elle tombe dans le premier tiers.
            int start = 0;
            if (seg_w(F, 0, ex, 0, hi) > textw - 40.0f * d) {
                float target = seg_w(F, 0, ex, 0, lo) - textw * 0.3f, acc = 0.0f;
                int k = 0;
                while (k < lo) {
                    int nx = utf8_next(ex, k);
                    acc += seg_w(F, 0, ex, k, nx);
                    if (acc > target) break;
                    k = nx;
                }
                start = k;
            }
            const char *ell = "\xE2\x80\xA6";
            Color fg = sel ? onlit : th->text, dimc = sel ? onlit_d : th->text_faint;
            float ellw = 0.0f;
            if (start > 0 || ht->cut_left) {   // l'extrait lui-meme peut deja commencer en milieu de ligne
                ellw = font_text_width(F, ell) + 2.0f * d;
                count += font_emit_text(&g_small_arena, F, ell, tx0, ty, COL(dimc), tx0, rcy, textw, rch);
            }
            // Trop long : coupe sur un caractere entier, et "..." le dit -- une ligne ne s'arrete
            // pas net au bord comme si elle finissait la.
            char shown[GREP_EXCERPT];
            snprintf(shown, sizeof(shown), "%s", ex + start);
            float fitw = textw - ellw, cutw = 0.0f;
            int cut = -1;
            if (font_text_width(F, shown) > fitw) {
                float room = fitw - font_text_width(F, ell), acc = 0.0f;
                int k = 0;
                while (shown[k]) {
                    int nx = utf8_next(shown, k);
                    float cw2 = seg_w(F, 0, shown, k, nx);
                    if (acc + cw2 > room) break;
                    acc += cw2; k = nx;
                }
                cut = k; cutw = acc; shown[k] = 0;
            }
            HlRange hr = { lo - start, hi - start };
            count += emit_hl(F, 0, shown, tx0 + ellw, ty, ry + 3.0f * d, hit_h - 6.0f * d, fg, &hr, 1, tx0, rcy, textw, rch);
            if (cut >= 0)
                count += font_emit_text(&g_small_arena, F, ell, tx0 + ellw + cutw, ty, COL(dimc), tx0, rcy, textw, rch);

            if (hov) g_hover_link = 1;
            if (hov && (g_click || g_dblclick) && !lclick) {
                // Un clic CHOISIT et montre le fichier a cote ; le double-clic y va.
                g_grepop_sel = i; g_dirty = 1; lclick = 1;
                int act = g_dblclick; g_click = 0; g_dblclick = 0;
                if (act) { grepop_activate(i); return; }
                if (!pvon) pv_set_open(1);
            }
        }
    }

    // --- Le separateur : un filet qu'on saisit pour donner plus de place a l'un ou a l'autre.
    if (pvon) {
        int shov = g_mouse_x >= (int)g_grepop_split_x0 && g_mouse_x < (int)g_grepop_split_x1 &&
                   g_mouse_y >= (int)g_grepop_split_y0 && g_mouse_y < (int)g_grepop_split_y1;
        Color lc = th->separator;
        if (shov || g_grepop_split_drag) { lc = th->accent; lc.a = 0.7f; }
        if (side) count += push_rect(&g_small_arena, (float)(int)(g_grepop_split_x0 + splh * 0.5f), g_grepop_split_y0,
                                     1.0f, g_grepop_split_y1 - g_grepop_split_y0, COL(lc), 0, px, py, pw, ph);
        else      count += push_rect(&g_small_arena, px + 1.0f, (float)(int)(g_grepop_split_y0 + splh * 0.5f),
                                     pw - 2.0f, 1.0f, COL(lc), 0, px, py, pw, ph);
        if (shov && g_click) { g_grepop_split_drag = 1; g_click = 0; g_dblclick = 0; }
    }

    // --- L'APERCU : le fichier ENTIER de la ligne choisie, numeros en marge, correspondances
    //     surlignees, la ligne visee sous une bande discrete. Il s'ouvre cale sur elle, puis se
    //     parcourt a la molette ; changer de ligne le recale.
    if (pvon) {
        // Le fond d'un volet de l'app : on lit le fichier "dans l'app", plus profond que la carte.
        count += push_rect(&g_small_arena, pvx, pvy, pvw, pvh, COL(th->panel), 0, px, py, pw, ph);
        // Son en-tete : l'icone et le nom du fichier, la ligne, puis son dossier, attenue.
        float pvhh = lh + 14.0f * d;
        if (g_grepop_sel >= 0 && g_grepop_sel < n) {
            const char *nm = grepop_hit_name(g_grepop_sel);
            float u0, v0, u1, v1, hx = pvx + 10.0f * d, hty = pvy + (pvhh - lh) * 0.5f, hr = pvx + pvw - 10.0f * d;
            icons_get(nm, 0, 0, &u0, &v0, &u1, &v1);
            count += push_icon(&g_small_arena, hx, pvy + (pvhh - icsz) * 0.5f, icsz, u0, v0, u1, v1, pvx, pvy, pvw, pvhh);
            hx += icsz + 7.0f * d;
            count += font_emit_text(&g_small_arena, F, nm, hx, hty, COL(th->text), hx, pvy, hr - hx, pvhh);
            hx += font_text_width(F, nm) + 8.0f * d;
            char ln[48]; snprintf(ln, sizeof(ln), tr(STR_GREP_PV_LINE), g_grepop_res.hits[g_grepop_sel].line);
            char lnd[64]; snprintf(lnd, sizeof(lnd), "\xC2\xB7 %s", ln);
            if (hx < hr) count += font_emit_text(&g_small_arena, F, lnd, hx, hty, COL(th->text_dim), hx, pvy, hr - hx, pvhh);
            hx += font_text_width(F, lnd) + 12.0f * d;
            if (hx < hr) {
                char rel[1024], rshown[1100];
                grepop_hit_reldir(g_grepop_sel, rel, sizeof(rel));
                fit_start(F, rel, hr - hx, rshown, (int)sizeof(rshown));
                if (rel[0]) count += font_emit_text(&g_small_arena, F, rshown, hx, hty, COL(th->text_faint), hx, pvy, hr - hx, pvhh);
            }
        }
        pvy += pvhh; pvh -= pvhh;
        s_pv_x = pvx; s_pv_w = pvw; g_grepop_pv_y = pvy; g_grepop_pv_h = pvh;
        {   Color sl = th->text_faint; sl.a = 0.18f;
            count += push_rect(&g_small_arena, pvx, pvy, pvw, 1.0f, COL(sl), 0, px, py, pw, ph); }
        if (g_grepop_sel >= 0 && g_grepop_sel < n && pvh > pvlh && grepop_preview_load(g_grepop_sel)) {
            const GrepHit *ht = &g_grepop_res.hits[g_grepop_sel];
            int nl = grepop_preview_nlines();
            float ctop = 4.0f * d;
            if (g_grepop_pv_sel != g_grepop_sel || g_grepop_pv_line != ht->line) {
                g_grepop_pv_sel = g_grepop_sel; g_grepop_pv_line = ht->line;
                g_grepop_pv_scroll = ctop + (float)(ht->line - 1) * pvlh - (pvh - pvlh) * 0.5f;
                if (g_grepop_pv_scroll < 0.0f) g_grepop_pv_scroll = 0.0f;
                g_grepop_pv_hscroll = 0.0f;   // depuis le debut de ligne, puis cale sur le mot trouve
                g_grepop_pv_hrev = 1; g_grepop_pv_hrev_l = ht->line;
                g_grepop_ps_on = 0; g_grepop_ps_drag = 0;   // une autre ligne, peut-etre un autre fichier
            }
            // --- RECHERCHE DANS LE FICHIER (Ctrl+F). Les occurrences se refont quand la requete ou
            //     le fichier change ; on ne saute a l'une d'elles que si on l'a demande (frappe,
            //     Entree, fleches) -- changer de resultat garde la ligne trouvee au milieu.
            if (g_grepop_pf_open) {
                int gen = grepop_preview_gen(), qchg = strcmp(g_grepop_pf_last, g_grepop_pf_q) != 0;
                if (qchg || gen != g_grepop_pf_gen) {
                    static GrepNeedle fq;   // grosse (repli Unicode) : hors de la pile
                    GrepOpts fo; memset(&fo, 0, sizeof(fo)); fo.accents = 1;
                    grep_prepare(&fq, g_grepop_pf_q, &fo);
                    g_grepop_pf_total = grepop_preview_find(&fq, g_grepop_pf_m, GREPOP_PF_MAX);
                    g_grepop_pf_n = g_grepop_pf_total < GREPOP_PF_MAX ? g_grepop_pf_total : GREPOP_PF_MAX;
                    g_grepop_pf_cur = -1;
                    snprintf(g_grepop_pf_last, sizeof(g_grepop_pf_last), "%s", g_grepop_pf_q);
                    g_grepop_pf_gen = gen;
                    if (qchg) g_grepop_pf_go = 2;
                }
                int fn = g_grepop_pf_n;
                if (g_grepop_pf_go && fn > 0) {
                    int c = g_grepop_pf_cur;
                    if (c < 0 || g_grepop_pf_go == 2) {   // a partir de la selection, ou de la ligne trouvee
                        int al = ht->line, ac = 0, l0, c0, l1, c1;
                        if (g_grepop_ps_on) { grepop_ps_range(&l0, &c0, &l1, &c1); al = l0; ac = c0; }
                        c = 0;
                        while (c < fn && (g_grepop_pf_m[c].line < al || (g_grepop_pf_m[c].line == al && g_grepop_pf_m[c].c0 < ac))) c++;
                        if (g_grepop_pf_go == -1) c--;
                        if (c >= fn) c = 0;
                        if (c < 0)   c = fn - 1;
                    } else {
                        c = (c + (g_grepop_pf_go > 0 ? 1 : -1) + fn) % fn;
                    }
                    const GrepPvMatch *fm = &g_grepop_pf_m[c];
                    g_grepop_pf_cur = c;
                    g_grepop_ps_on = 1; g_grepop_ps_drag = 0;   // l'occurrence courante = la selection
                    g_grepop_ps_l0 = g_grepop_ps_l1 = fm->line; g_grepop_ps_c0 = fm->c0; g_grepop_ps_c1 = fm->c1;
                    g_grepop_pv_hrev = 2; g_grepop_pv_hrev_l = fm->line;
                    g_grepop_pv_hrev_c0 = fm->c0; g_grepop_pv_hrev_c1 = fm->c1;
                    float fly = ctop + (float)(fm->line - 1) * pvlh;
                    if (fly < g_grepop_pv_scroll || fly + pvlh > g_grepop_pv_scroll + pvh) {
                        g_grepop_pv_scroll = fly - (pvh - pvlh) * 0.5f;
                        if (g_grepop_pv_scroll < 0.0f) g_grepop_pv_scroll = 0.0f;
                    }
                    g_dirty = 1;
                }
            }
            g_grepop_pf_go = 0;
            char numbuf[16]; snprintf(numbuf, sizeof(numbuf), "%d", nl);
            float gut = font_text_width(&g_menu_font, numbuf) + 22.0f * d;
            // DEUX AXES. La barre horizontale court sous le TEXTE seulement : la marge des numeros ne
            // defile pas. Chaque barre prend sa gouttiere a l'autre -- on pose la verticale, puis
            // l'horizontale sur la largeur qui reste ; si celle-ci apparait, la verticale se refait
            // sur la hauteur qui reste (et l'horizontale avec, si la verticale apparait a son tour).
            // La largeur du contenu : la plus longue ligne du fichier en caracteres (calculee au
            // chargement) fois la chasse ; un caractere que la face fixe n'a pas prend son glyphe de
            // texte, d'une autre largeur -- les lignes VUES, mesurees, completent l'estimation.
            if (grepop_preview_gen() != g_grepop_pv_wgen) { g_grepop_pv_wgen = grepop_preview_gen(); g_grepop_pv_wseen = 0.0f; }
            float adv = font_text_width_mono(&g_menu_font, "0");
            float hcontent = (float)grepop_preview_maxcols() * adv;
            if (g_grepop_pv_wseen > hcontent) hcontent = g_grepop_pv_wseen;
            hcontent += 24.0f * d;   // de l'air apres le dernier caractere (et le "..." d'une ligne coupee)
            float vh = pvh, cw = pvw, tx = 0.0f, tw = 0.0f;
            for (int pass = 0; pass < 2; pass++) {
                scroll_layout(&g_grepop_pv_sv, &SCROLL_CARD, &g_grepop_pv_scroll, pvx, pvy, pvw, vh, (float)nl * pvlh + 2.0f * ctop);
                cw = pvw - (g_grepop_pv_sv.has_bar ? scroll_gutter(&SCROLL_CARD) : 0.0f);
                tx = pvx + gut + 10.0f * d; tw = pvx + cw - tx - 4.0f * d;
                if (g_grepop_pv_hrev && pass == 0) {   // caler la vue sur la plage demandee
                    char rb[GREP_PV_LINE];
                    int rn = grepop_preview_line(g_grepop_pv_hrev_l, rb, sizeof(rb));
                    int c0 = g_grepop_pv_hrev_c0, c1 = g_grepop_pv_hrev_c1;
                    if (g_grepop_pv_hrev == 1) {   // la premiere correspondance de la recherche sur la ligne
                        c0 = c1 = -1;
                        if (rn > 0 && g_grepop_needle.len > 0) {
                            GrepHit rh[1]; GrepStats rst;
                            if (grep_buffer(rb, (size_t)rn, &g_grepop_needle, rh, 1, &rst) > 0) {
                                c0 = rh[0].base + rh[0].lo; c1 = rh[0].base + rh[0].hi;
                            }
                        }
                        // Pas dans ce qu'on garde de la ligne : il est AU-DELA de la coupure. On montre
                        // la fin, et le "..." qui dit que la ligne continue.
                        if (c0 < 0 && grepop_preview_line_cut(g_grepop_pv_hrev_l)) {
                            float endx = mono_prefix_width(rb, rn) + 24.0f * d - tw;
                            if (endx > g_grepop_pv_hscroll) g_grepop_pv_hscroll = endx;
                        }
                    }
                    if (c0 >= 0) {
                        if (c0 > rn) c0 = rn;
                        if (c1 > rn) c1 = rn;
                        float x0 = mono_prefix_width(rb, c0), x1 = mono_prefix_width(rb, c1);
                        // Deja entierement visible : on ne bouge pas. Sinon le mot vient au quart
                        // gauche, avec du contexte avant lui.
                        if (x0 < g_grepop_pv_hscroll || x1 > g_grepop_pv_hscroll + tw) {
                            g_grepop_pv_hscroll = x1 - x0 > tw * 0.75f ? x0 - 8.0f * d : x0 - tw * 0.25f;
                            if (g_grepop_pv_hscroll < 0.0f) g_grepop_pv_hscroll = 0.0f;
                        }
                    }
                    g_grepop_pv_hrev = 0;
                }
                scroll_layout_h(&g_grepop_pv_hsv, &SCROLL_CARD, &g_grepop_pv_hscroll, tx, pvy, tw, pvh, hcontent);
                float nvh = pvh - (g_grepop_pv_hsv.has_bar ? scroll_gutter(&SCROLL_CARD) : 0.0f);
                if (nvh == vh) break;
                vh = nvh;
            }
            scroll_input(&g_grepop_pv_sv, &SCROLL_CARD);
            scroll_input(&g_grepop_pv_hsv, &SCROLL_CARD);
            count += scroll_draw(&g_small_arena, th, &SCROLL_CARD, &g_grepop_pv_sv, 1.0f, pvx, pvy, pvw, pvh, NULL);
            count += scroll_draw(&g_small_arena, th, &SCROLL_CARD, &g_grepop_pv_hsv, 1.0f, pvx, pvy, pvw, pvh, NULL);
            // La marge des numeros se separe du texte par un filet : c'est ce qui fait lire les
            // numeros comme des reperes et non comme le debut de chaque ligne.
            count += push_rect(&g_small_arena, pvx + gut, pvy, 1.0f, pvh, COL(th->separator), 0, pvx, pvy, pvw, pvh);
            float txs = tx - g_grepop_pv_hscroll;   // origine du TEXTE, decalee ; le clip reste [tx, tx + tw)
            // La barre de recherche, en haut a droite du texte : loupe, champ, compte, precedente,
            // suivante, fermer.
            float fbh = lhp + 12.0f * d, fbw = 420.0f * d, fbx = 0.0f, fby = pvy + 6.0f * d;
            float fbs = fbh - 8.0f * d, fcx = 0.0f, ffx = 0.0f, ffw = 0.0f;
            int over_pf = 0;
            if (g_grepop_pf_open) {
                if (fbw > cw - 16.0f * d) fbw = cw - 16.0f * d;
                fbx = pvx + cw - fbw - 8.0f * d;
                fcx = fbx + fbw - 4.0f * d - 3.0f * fbs;      // les trois boutons
                ffx = fbx + 28.0f * d; ffw = fcx - 70.0f * d - ffx;
                over_pf = g_mouse_x >= (int)fbx && g_mouse_x < (int)(fbx + fbw) &&
                          g_mouse_y >= (int)fby && g_mouse_y < (int)(fby + fbh);
                if (over_pf && (g_click || g_dblclick)) {
                    if (g_mouse_x >= (int)ffx && g_mouse_x < (int)(ffx + ffw)) {
                        g_grepop_focus = 3;
                        float relx = (float)g_mouse_x - grepop_field_tx(ffx, 0);
                        if (g_dblclick) ef_click_word(&g_grepop_pf_ef, &g_menu_font, g_grepop_pf_q, relx);
                        else            ef_click(&g_grepop_pf_ef, &g_menu_font, g_grepop_pf_q, relx);
                    } else if (g_mouse_x >= (int)fcx) {
                        int b = (int)(((float)g_mouse_x - fcx) / fbs);
                        if (b == 0) g_grepop_pf_go = -1;
                        else if (b == 1) g_grepop_pf_go = 1;
                        else { g_grepop_pf_open = 0; if (g_grepop_focus == 3) g_grepop_focus = 2; }
                    }
                    g_click = 0; g_dblclick = 0; g_dirty = 1;
                }
            }
            // --- SELECTION a la souris : on lit et on copie, on n'ecrit pas. Appui = ancre, glisser
            //     = etendre (la vue suit au-dela des bords), Maj+clic = etendre, double-clic = le mot.
            //     Triple-clic = la ligne.
            int hov_line = 0;   // la ligne survolee : grisee comme celle qu'on a trouvee
            {   float ax = pvx + gut + 1.0f, aw = pvx + cw - ax;
                int smx = g_mouse_x, smy = g_mouse_y;
                int over = !over_pf && smx >= (int)ax && smx < (int)(ax + aw) && smy >= (int)pvy && smy < (int)(pvy + vh);
                if (over) {
                    float hrow = (float)smy - pvy - ctop + g_grepop_pv_scroll;
                    if (hrow >= 0.0f && (int)(hrow / pvlh) < nl) hov_line = (int)(hrow / pvlh) + 1;
                }
                if (g_grepop_ps_drag) { ui_modal_field(ax, pvy, aw, pvh); g_hover_text = 1; }   // I-beam tout le geste
                int want = (over && (g_click || g_dblclick)) || (g_grepop_ps_drag && g_lbtn_held && smy > -10000);
                if (g_grepop_ps_drag && !g_lbtn_held) g_grepop_ps_drag = 0;
                if (want) {
                    if (g_grepop_ps_drag) {   // la vue suit le glisser au-dela des bords
                        if (smy < (int)pvy)              { g_grepop_pv_scroll -= pvlh * 0.5f; g_dirty = 1; }
                        else if (smy >= (int)(pvy + vh))  { g_grepop_pv_scroll += pvlh * 0.5f; g_dirty = 1; }
                        if (g_grepop_pv_scroll < 0.0f) g_grepop_pv_scroll = 0.0f;
                        float hmax = hcontent - tw;   // ... et a gauche / a droite, deux caracteres par frame
                        if (smx < (int)tx)                     { g_grepop_pv_hscroll -= adv * 2.0f; g_dirty = 1; }
                        else if (smx >= (int)(tx + tw) && hmax > 0.0f) { g_grepop_pv_hscroll += adv * 2.0f; g_dirty = 1; }
                        if (g_grepop_pv_hscroll > hmax) g_grepop_pv_hscroll = hmax;
                        if (g_grepop_pv_hscroll < 0.0f) g_grepop_pv_hscroll = 0.0f;
                        txs = tx - g_grepop_pv_hscroll;
                    }
                    float rel = (float)smy - pvy - ctop + g_grepop_pv_scroll;
                    int hl, hc;
                    char hb[GREP_PV_LINE]; hb[0] = 0;
                    if (rel < 0.0f)               { hl = 1; hc = 0; }
                    else if ((int)(rel / pvlh) >= nl) { hl = nl; hc = grepop_preview_line(nl, hb, sizeof(hb)); }
                    else { hl = (int)(rel / pvlh) + 1; grepop_preview_line(hl, hb, sizeof(hb)); hc = mono_col_at(hb, (float)smx - txs); }
                    if (g_click || g_dblclick) {
                        g_grepop_focus = 2;   // le clavier va a l'apercu : Ctrl+C, Ctrl+A
                        if (g_grepop_nclick >= 3 && !g_dblclick) {   // la ligne, fin de ligne comprise
                            g_grepop_ps_on = 1; g_grepop_ps_drag = 0;
                            g_grepop_ps_l0 = hl; g_grepop_ps_c0 = 0;
                            if (hl < nl) { g_grepop_ps_l1 = hl + 1; g_grepop_ps_c1 = 0; }
                            else         { g_grepop_ps_l1 = hl; g_grepop_ps_c1 = (int)strlen(hb); }
                        } else if (g_dblclick) {     // le mot sous la souris
                            int a = hc, b = hc;
                            #define GREP_WORDC(c) (((unsigned char)(c) >= 0x80) || ((c) >= '0' && (c) <= '9') || \
                                                   ((c) >= 'a' && (c) <= 'z') || ((c) >= 'A' && (c) <= 'Z') || (c) == '_')
                            while (a > 0 && GREP_WORDC(hb[a - 1])) a--;
                            while (hb[b] && GREP_WORDC(hb[b])) b++;
                            #undef GREP_WORDC
                            g_grepop_ps_on = 1; g_grepop_ps_l0 = g_grepop_ps_l1 = hl; g_grepop_ps_c0 = a; g_grepop_ps_c1 = b;
                            g_grepop_ps_drag = 0;
                        } else if (g_click_shift && g_grepop_ps_on) {
                            g_grepop_ps_l1 = hl; g_grepop_ps_c1 = hc;
                        } else {
                            g_grepop_ps_on = 1; g_grepop_ps_drag = 1;
                            g_grepop_ps_l0 = g_grepop_ps_l1 = hl; g_grepop_ps_c0 = g_grepop_ps_c1 = hc;
                        }
                        g_click = 0; g_dblclick = 0; g_grepop_nclick = 0;
                    } else {
                        g_grepop_ps_l1 = hl; g_grepop_ps_c1 = hc;
                    }
                    g_dirty = 1;
                }
            }
            int sl0 = 0, sc0 = 0, sl1 = 0, sc1 = 0;
            int has_sel = grepop_ps_range(&sl0, &sc0, &sl1, &sc1);
            Color selc = th->accent; selc.a = 0.45f;
            int firstl = (int)((g_grepop_pv_scroll - ctop) / pvlh); if (firstl < 0) firstl = 0;
            GrepHit lhit[16];
            for (int k = firstl; k < nl; k++) {
                int line = k + 1;
                float y = pvy + ctop + (float)k * pvlh - g_grepop_pv_scroll;
                if (y > pvy + vh) break;
                if (y + pvlh < pvy) continue;
                char lbuf[GREP_PV_LINE];
                int ln = grepop_preview_line(line, lbuf, sizeof(lbuf));
                float tlw = mono_prefix_width(lbuf, ln);
                if (tlw > g_grepop_pv_wseen) { g_grepop_pv_wseen = tlw; g_dirty = 1; }   // la barre se refera
                if (line == ht->line || line == hov_line) {
                    Color mc = th->text; mc.a = 0.07f;   // neutre : le jaune et l'accent disent deja autre chose
                    count += push_rect(&g_small_arena, pvx, y, cw, pvlh, COL(mc), 0, pvx, pvy, cw, vh);
                }
                if (line == hov_line && !g_grepop_ps_drag) {   // I-beam sur le texte (sa partie visible), fleche au-dela
                    float ix0 = txs > tx ? txs : tx, ix1 = txs + tlw < tx + tw ? txs + tlw : tx + tw;
                    if (ln > 0 && ix1 > ix0 && g_mouse_x >= (int)ix0 && g_mouse_x < (int)ix1) {
                        ui_modal_field(ix0, y, ix1 - ix0, pvlh);
                        g_hover_text = 1;
                    }
                }
                if (g_grepop_pf_open && g_grepop_pf_n > 0) {   // les occurrences : voile gris, la courante = la selection (bleue)
                    int a0 = 0, b0 = g_grepop_pf_n;            // la premiere sur cette ligne (dichotomie)
                    while (a0 < b0) { int mid = (a0 + b0) / 2; if (g_grepop_pf_m[mid].line < line) a0 = mid + 1; else b0 = mid; }
                    Color oc = th->text; oc.a = 0.16f;
                    for (int m = a0; m < g_grepop_pf_n && g_grepop_pf_m[m].line == line; m++) {
                        float x0 = txs + mono_prefix_width(lbuf, g_grepop_pf_m[m].c0);
                        float x1 = txs + mono_prefix_width(lbuf, g_grepop_pf_m[m].c1);
                        if (m != g_grepop_pf_cur && x1 > x0)
                            count += push_rect(&g_small_arena, x0, y, x1 - x0, pvlh, COL(oc), 0, tx, pvy, tw, vh);
                    }
                }
                if (has_sel && line >= sl0 && line <= sl1) {
                    int a = line == sl0 ? sc0 : 0, b = line == sl1 ? sc1 : ln;
                    if (a > ln) a = ln;
                    if (b > ln) b = ln;
                    float x0 = txs + mono_prefix_width(lbuf, a), x1 = txs + mono_prefix_width(lbuf, b);
                    if (line < sl1) x1 += 6.0f * d;   // la fin de ligne fait partie de la selection
                    if (x1 > x0)
                        count += push_rect(&g_small_arena, x0, y, x1 - x0, pvlh, COL(selc), 0, tx, pvy, tw, vh);
                }
                snprintf(numbuf, sizeof(numbuf), "%d", line);
                float nw = font_text_width(&g_menu_font, numbuf);
                count += font_emit_text(&g_small_arena, &g_menu_font, numbuf, pvx + gut - nw - 10.0f * d, y + (pvlh - lhp) * 0.5f,
                                        COL(line == ht->line ? th->text_dim : th->text_faint), pvx, pvy, pvw, vh);
                HlRange rr[16]; int nr = 0;
                if (ln > 0 && g_grepop_needle.len > 0) {
                    GrepStats gst;
                    int kh = grep_buffer(lbuf, (size_t)ln, &g_grepop_needle, lhit, 16, &gst);
                    for (int m = 0; m < kh; m++) {
                        int lo = lhit[m].base + lhit[m].lo, hi = lhit[m].base + lhit[m].hi;   // dans la ligne
                        if (nr > 0 && lo < rr[nr - 1].hi) continue;
                        rr[nr].lo = lo; rr[nr].hi = hi; nr++;
                    }
                }
                count += emit_hl(&g_menu_font, 1, lbuf, txs, y + (pvlh - lhp) * 0.5f, y + 1.0f * d, pvlh - 2.0f * d, th->text,
                                 rr, nr, tx, pvy, tw, vh);
                // Ligne plus longue que ce que l'apercu en garde : on le DIT, plutot que de laisser
                // croire que le fichier s'arrete la.
                if (ln > 0 && grepop_preview_line_cut(line))
                    count += font_emit_text(&g_small_arena, &g_menu_font, "\xE2\x80\xA6", txs + tlw + 4.0f * d, y + (pvlh - lhp) * 0.5f,
                                            COL(th->text_faint), tx, pvy, tw, vh);
            }
            if (g_grepop_pf_open) {
                count += push_card(&g_small_arena, th, &CARD_POPUP, fbx, fby, fbw, fbh, th->menu_bg, 1.0f, pvx, pvy, pvw, pvh);
                count += font_emit_icon_sized(&g_small_arena, &g_menu_font, ICON_M_SEARCH, fbx + 6.0f * d, fby, 20.0f * d, fbh,
                                              13.0f * d, COL(th->text_dim), fbx, fby, fbw, fbh);
                count += grepop_field(th, &g_menu_font, &g_grepop_pf_ef, g_grepop_pf_q, "", g_grepop_focus == 3, 0,
                                      ffx, fby, ffw, fbh, ffx + ffw, fbx, fby, fbw, fbh);
                if (g_grepop_pf_q[0]) {   // "3/12" ; rien trouve : en rouge, comme un champ en erreur
                    char fcnt[32];
                    if (g_grepop_pf_cur >= 0) snprintf(fcnt, sizeof(fcnt), "%d/%d", g_grepop_pf_cur + 1, g_grepop_pf_total);
                    else                      snprintf(fcnt, sizeof(fcnt), "%d", g_grepop_pf_total);
                    Color cc = g_grepop_pf_total ? th->text_faint : (Color){ 0.94f, 0.40f, 0.40f, 1.0f };
                    float cwid = font_text_width(&g_menu_font, fcnt);
                    count += font_emit_text(&g_small_arena, &g_menu_font, fcnt, fcx - 8.0f * d - cwid, fby + (fbh - lhp) * 0.5f,
                                            COL(cc), fbx, fby, fbw, fbh);
                }
                const unsigned ic3[3] = { ICON_CHEVRON_UP, ICON_CHEVRON_DOWN, ICON_CLOSE };
                for (int b = 0; b < 3; b++) {
                    float bx = fcx + (float)b * fbs, by = fby + 4.0f * d;
                    int en = b == 2 || g_grepop_pf_n > 0;
                    int bh2 = en && g_mouse_x >= (int)bx && g_mouse_x < (int)(bx + fbs) && g_mouse_y >= (int)by && g_mouse_y < (int)(by + fbs);
                    if (bh2) { count += push_rect(&g_small_arena, bx, by, fbs, fbs, COL(th->hover), 4.0f * d, fbx, fby, fbw, fbh); g_hover_link = 1; }
                    count += font_emit_icon_sized(&g_small_arena, &g_menu_font, ic3[b], bx, by, fbs, fbs, (b == 2 ? 9.0f : 10.0f) * d,
                                                  COL(!en ? th->text_faint : bh2 ? th->text : th->text_dim), fbx, fby, fbw, fbh);
                }
            }
        } else {
            g_grepop_pv_sel = -1;
        }
    } else {
        g_grepop_pv_sel = -1;
        s_pv_w = 0.0f; g_grepop_pv_h = 0.0f;
    }

    // ================= Le pied : les touches, comme dans la palette =================
    {   char k_csp[48], k_cent[48];
        snprintf(k_csp,  sizeof(k_csp),  "%s+%s", tr(STR_KEY_CTRL), tr(STR_KEY_SPACE));
        snprintf(k_cent, sizeof(k_cent), "%s+%s", tr(STR_KEY_CTRL), tr(STR_KEY_ENTER));
        enum { KG_NAV, KG_OPEN, KG_PV, KG_TAG, KG_ESC };
        KeyTok t[12]; int nt = 0;
        t[nt++] = (KeyTok){ tr(STR_KEY_UP), 1, KG_NAV };   t[nt++] = (KeyTok){ tr(STR_KEY_DOWN), 1, KG_NAV };
        t[nt++] = (KeyTok){ tr(STR_GREP_K_NAV), 0, KG_NAV };
        t[nt++] = (KeyTok){ tr(STR_KEY_ENTER), 1, KG_OPEN }; t[nt++] = (KeyTok){ tr(STR_GREP_K_OPEN), 0, KG_OPEN };
        if (!pvon) { t[nt++] = (KeyTok){ k_csp, 1, KG_PV }; t[nt++] = (KeyTok){ tr(STR_GREP_K_PREVIEW), 0, KG_PV }; }
        if (n > 0) { t[nt++] = (KeyTok){ k_cent, 1, KG_TAG }; t[nt++] = (KeyTok){ tr(STR_GREP_K_TAG), 0, KG_TAG }; }
        t[nt++] = (KeyTok){ tr(STR_KEY_ESC), 1, KG_ESC };
        t[nt++] = (KeyTok){ tr(pvon ? STR_GREP_K_CLOSEPV : STR_GREP_K_CLOSE), 0, KG_ESC };
        float capvpad = 12.0f * d, caph = lh + 4.0f * d;
        // Trop large (popup etroit, langue bavarde) : la navigation d'abord, qui se devine, puis
        // l'apercu, qui a son bouton.
        static const int drop_order[2] = { KG_NAV, KG_PV };
        float ktot = 0.0f;
        for (int pass = 0; pass <= 2; pass++) {
            ktot = 0.0f;
            for (int i = 0; i < nt; i++) {
                float tw = font_text_width(F, t[i].s);
                float gap = i + 1 >= nt ? 0.0f : t[i + 1].grp != t[i].grp ? 18.0f * d : (t[i].cap && t[i + 1].cap) ? 5.0f * d : 8.0f * d;
                ktot += (t[i].cap ? tw + capvpad : tw) + gap;
            }
            if (ktot <= sw || pass == 2) break;
            int drop = drop_order[pass], m = 0;
            for (int i = 0; i < nt; i++) if (t[i].grp != drop) t[m++] = t[i];
            nt = m;
        }
        float fx = sx + (sw - ktot) * 0.5f; if (fx < sx) fx = sx;
        float capy = footy + (footh - caph) * 0.5f, ty = footy + (footh - lh) * 0.5f;
        float tag_x0 = -1.0f, tag_x1 = -1.0f;
        for (int i = 0; i < nt; i++) {
            float tw = font_text_width(F, t[i].s);
            float gap = i + 1 >= nt ? 0.0f : t[i + 1].grp != t[i].grp ? 18.0f * d : (t[i].cap && t[i + 1].cap) ? 5.0f * d : 8.0f * d;
            float wtok = t[i].cap ? tw + capvpad : tw;
            if (t[i].grp == KG_TAG) { if (tag_x0 < 0.0f) tag_x0 = fx; tag_x1 = fx + wtok; }
            if (t[i].cap) {
                Color ke = th->text_faint; ke.a = 0.55f;
                count += push_rect_outlined(&g_small_arena, fx, capy, wtok, caph, ke, th->panel, 4.0f, px, py, pw, ph);
                count += font_emit_text(&g_small_arena, F, t[i].s, fx + capvpad * 0.5f, ty, COL(th->text_dim), px, py, pw, ph);
            } else {
                count += font_emit_text(&g_small_arena, F, t[i].s, fx, ty, COL(th->text_faint), px, py, pw, ph);
            }
            fx += wtok + gap;
        }
        // "Etiqueter" se clique aussi : c'est un geste, pas seulement un raccourci.
        if (tag_x0 >= 0.0f) {
            float bx = tag_x0 - 6.0f * d, bw = tag_x1 - tag_x0 + 12.0f * d, by = footy + 3.0f * d, bh = footh - 6.0f * d;
            int bhov = g_mouse_x >= (int)bx && g_mouse_x < (int)(bx + bw) && g_mouse_y >= (int)by && g_mouse_y < (int)(by + bh);
            if (bhov) {
                count += push_rect(&g_small_arena, bx, by, bw, bh, COL(th->hover), 4.0f * d, px, py, pw, ph);
                g_hover_link = 1;
                if (tooltip_hover("grepop.tag", bx, by - 4.0f * d, TT_BELOW)) tooltip_row(k_cent, tr(STR_GREP_TO_COL));
                if (g_click || g_dblclick) { g_grepop_tocol_req = 1; g_click = 0; g_dblclick = 0; }
            }
        }
    }

    // --- Le menu de PORTEE, sous sa pastille : le dossier ou l'on cherche, jusqu'ou l'on descend,
    //     puis deux facons de changer de dossier sans quitter le popup.
    if (g_grepop_pick_open == GREPOP_MENU_SCOPE) {
        g_mouse_x = saved_mx; g_mouse_y = saved_my;   // la souris lui est rendue (cf. en tete)
        float rowh2 = lh + 12.0f * d, padl = 6.0f * d, inset = 10.0f * d, icw = 16.0f * d;
        int nrow = 5;   // trois portees, puis "choisir", "taper"
        const char *lbls[5];
        char sel_lbl[96];
        snprintf(sel_lbl, sizeof(sel_lbl), "%s (%d)", tr(STR_GREP_SCOPE_SEL), g_grepop_selcount);
        lbls[0] = tr(STR_GREP_TIP_FOLDER); lbls[1] = tr(STR_GREP_TIP_TREE); lbls[2] = g_grepop_selcount > 0 ? sel_lbl : tr(STR_GREP_SCOPE_SEL);
        lbls[3] = tr(STR_GREP_TIP_BROWSE); lbls[4] = tr(STR_GREP_TYPE_PATH);
        float need = 0.0f;
        for (int i = 0; i < nrow; i++) { float tw = font_text_width(F, lbls[i]); if (tw > need) need = tw; }
        float lw2 = need + 2.0f * inset + icw + 10.0f * d + 2.0f * padl;
        if (lw2 < 280.0f * d) lw2 = 280.0f * d;
        if (lw2 > pw - 2.0f * pad) lw2 = pw - 2.0f * pad;
        int has_path = g_grepop_root[0] && g_grepop_root[0] != ':';
        float hdrh2 = has_path ? lh + 12.0f * d : 0.0f, seph = 9.0f * d;
        float lh2 = 2.0f * padl + hdrh2 + (float)nrow * rowh2 + seph;
        float lx2 = g_grepop_pick_bx[GREPOP_MENU_SCOPE], ly2 = g_grepop_pick_by[GREPOP_MENU_SCOPE] + g_grepop_pick_bh[GREPOP_MENU_SCOPE] + 4.0f * d;
        if (lx2 + lw2 > px + pw - pad) lx2 = px + pw - pad - lw2;
        g_grepop_pick_lx = lx2; g_grepop_pick_ly = ly2; g_grepop_pick_lw = lw2; g_grepop_pick_lh = lh2;
        count += push_card(&g_small_arena, th, &CARD_POPUP, lx2, ly2, lw2, lh2, th->menu_bg, 1.0f, 0, 0, fw, fh);
        float y = ly2 + padl;
        if (has_path) {   // le dossier, en entier si possible (coupe par le debut sinon)
            char cut[1100];
            fit_start(F, g_grepop_root, lw2 - 2.0f * inset, cut, (int)sizeof(cut));
            count += font_emit_text(&g_small_arena, F, cut, lx2 + inset, y + (hdrh2 - lh) * 0.5f, COL(th->text_faint), lx2, ly2, lw2, lh2);
            y += hdrh2;
        }
        for (int i = 0; i < nrow; i++) {
            if (i == 3) {   // un filet entre "jusqu'ou" et "ailleurs"
                Color sl = th->text_faint; sl.a = 0.22f;
                count += push_rect(&g_small_arena, lx2 + inset, y + seph * 0.5f, lw2 - 2.0f * inset, 1.0f, COL(sl), 0, lx2, ly2, lw2, lh2);
                y += seph;
            }
            int dis = (i == 2 && g_grepop_selcount == 0);
            int cur = i < 3 && g_grepop_scope == i;
            int rhov = !dis && menu_hover && g_mouse_x >= (int)(lx2 + padl) && g_mouse_x < (int)(lx2 + lw2 - padl) &&
                       g_mouse_y >= (int)y && g_mouse_y < (int)(y + rowh2);
            if (rhov) count += push_rect(&g_small_arena, lx2 + padl, y, lw2 - 2.0f * padl, rowh2, COL(th->hover), 4.0f * d, lx2, ly2, lw2, lh2);
            unsigned ico = i < 3 ? (cur ? ICON_CHECK : 0u) : i == 3 ? ICON_BFOLDER : ICON_M_RENAME;
            if (ico) count += font_emit_icon_sized(&g_small_arena, F, ico, lx2 + inset, y, icw, rowh2, 12.0f * d,
                                                   COL(cur ? th->accent : th->text_dim), lx2, ly2, lw2, lh2);
            Color tc = dis ? th->text_faint : (cur || rhov) ? th->text : th->text_dim;
            count += font_emit_text(&g_small_arena, F, lbls[i], lx2 + inset + icw + 10.0f * d, y + (rowh2 - lh) * 0.5f,
                                    COL(tc), lx2, ly2, lw2, lh2);
            if (rhov) g_hover_link = 1;
            if (rhov && menu_click) {
                menu_click = 0;
                if (i < 3) { grepop_set_scope(i); settings_mark_dirty(); filters_menu(0); }
                else if (i == 3) { g_grepop_browse_req = 1; filters_menu(0); }
                else { filters_menu(0); grepop_root_edit(); }
                g_dirty = 1;
            }
            y += rowh2;
        }
    }

    // --- Le menu des FILTRES : le masque de noms en tete, puis deux colonnes -- les types LUS, les
    //     dossiers jamais ouverts. Cocher ne le referme pas : on en coche plusieurs d'affilee.
    if (g_grepop_pick_open == GREPOP_MENU_FILTERS) {
        g_mouse_x = saved_mx; g_mouse_y = saved_my;
        float rowh2 = lh + 10.0f * d, hdrh2 = lh + 10.0f * d, padl = 6.0f * d, inset = 12.0f * d;
        float cbsz = UI_SWITCH_KNOB * d;   // le pouce des interrupteurs des Options
        int fams[2] = { GREPOP_TYPES, GREPOP_DIRS };
        const char *hdrs[2] = { tr(STR_GREP_TIP_TYPES), tr(STR_GREP_TIP_EXCLUDE) };
        float colw[2];
        for (int c = 0; c < 2; c++) {
            float need = font_text_width(F, hdrs[c]);
            for (int i = 0; i < g_grepop_pick_n[fams[c]]; i++) {
                float tw = cbsz + 10.0f * d + font_text_width(F, grepop_pick_label(fams[c], i));
                if (tw > need) need = tw;
            }
            colw[c] = need + 2.0f * inset;
        }
        float lw2 = colw[0] + colw[1];
        if (lw2 > pw - 2.0f * pad) {   // trop etroit : chaque colonne cede sa part
            float k = (pw - 2.0f * pad) / lw2;
            colw[0] *= k; colw[1] *= k; lw2 = pw - 2.0f * pad;
        }
        float maskh = rowh2 + 12.0f * d;
        int nmax = g_grepop_pick_n[0] > g_grepop_pick_n[1] ? g_grepop_pick_n[0] : g_grepop_pick_n[1];
        float lh2 = 2.0f * padl + maskh + hdrh2 + (float)nmax * rowh2;
        float lx2 = g_grepop_pick_bx[GREPOP_MENU_FILTERS], ly2 = g_grepop_pick_by[GREPOP_MENU_FILTERS] + g_grepop_pick_bh[GREPOP_MENU_FILTERS] + 4.0f * d;
        if (lx2 + lw2 > px + pw - pad) lx2 = px + pw - pad - lw2;
        if (lx2 < px + pad) lx2 = px + pad;
        g_grepop_pick_lx = lx2; g_grepop_pick_ly = ly2; g_grepop_pick_lw = lw2; g_grepop_pick_lh = lh2;
        count += push_card(&g_small_arena, th, &CARD_POPUP, lx2, ly2, lw2, lh2, th->menu_bg, 1.0f, 0, 0, fw, fh);

        float y = ly2 + padl;
        {   // Le MASQUE de noms : un champ, lui -- on y ecrit ("*.c, *.h").
            const char *ml = tr(STR_GREP_MASK);
            float mlw = font_text_width(F, ml), mfx = lx2 + inset + mlw + 10.0f * d, mfw = lx2 + lw2 - inset - mfx;
            float mfy = y + 4.0f * d, mfh = rowh2;
            count += font_emit_text(&g_small_arena, F, ml, lx2 + inset, mfy + (mfh - lh) * 0.5f, COL(th->text_faint), lx2, ly2, lw2, lh2);
            int mhov = menu_hover && g_mouse_x >= (int)mfx && g_mouse_x < (int)(mfx + mfw) &&
                       g_mouse_y >= (int)mfy && g_mouse_y < (int)(mfy + mfh);
            if (mhov && tooltip_hover("grepop.mask", mfx, ly2 + lh2 + 4.0f * d, TT_BELOW))
                tooltip_row("", tr(STR_GREP_TIP_MASK));
            if (mhov && menu_click) {
                g_grepop_focus = 1;
                float relx = (float)g_mouse_x - grepop_field_tx(mfx, 1);
                if (menu_dbl) ef_click_word(&g_grepop_mask_ef, F, g_grepop_mask, relx);
                else          ef_click(&g_grepop_mask_ef, F, g_grepop_mask, relx);
                menu_click = 0; g_dirty = 1;
            }
            count += grepop_field(th, F, &g_grepop_mask_ef, g_grepop_mask, "*.txt, *.md", g_grepop_focus == 1, 1,
                                  mfx, mfy, mfw, mfh, mfx + mfw - 6.0f * d, lx2, ly2, lw2, lh2);
            y += maskh;
        }
        float cx0 = lx2;
        for (int c = 0; c < 2; c++) {
            int fam = fams[c], nfam = g_grepop_pick_n[fam];
            float yy = y, cwid = colw[c];
            count += font_emit_text(&g_small_arena, F, hdrs[c], cx0 + inset, yy + (hdrh2 - lh) * 0.5f + 2.0f * d,
                                    COL(th->text_faint), cx0, ly2, cwid, lh2);
            yy += hdrh2;
            for (int i = 0; i < nfam; i++) {
                const GrepChoice *e = &g_grepop_pick_tab[fam][i];
                int on   = (int)((g_grepop_pick[fam] >> i) & 1u);
                int rhov = menu_hover && g_mouse_x >= (int)(cx0 + padl) && g_mouse_x < (int)(cx0 + cwid - padl) &&
                           g_mouse_y >= (int)yy && g_mouse_y < (int)(yy + rowh2);
                if (rhov)
                    count += push_rect(&g_small_arena, cx0 + padl, yy, cwid - 2.0f * padl, rowh2, COL(th->hover),
                                       4.0f * d, cx0, ly2, cwid, lh2);
                switch_box(&g_small_arena, th, cx0 + inset, yy + (rowh2 - cbsz) * 0.5f, cbsz, on, rhov, th->menu_bg, 1.0f,
                           cx0, ly2, cwid, lh2, &count);
                count += font_emit_text(&g_small_arena, F, grepop_pick_label(fam, i), cx0 + inset + cbsz + 10.0f * d,
                                        yy + (rowh2 - lh) * 0.5f, COL(on ? th->text : th->text_dim), cx0, ly2, cwid, lh2);
                if (rhov) {
                    g_hover_link = 1;
                    // Un type se lit par ses extensions : l'infobulle les donne, le libelle reste
                    // court. Elle se pose SOUS le menu, jamais sur les choix qu'on est en train de lire.
                    if (e->label_id && e->pattern && tooltip_hover(e->pattern, lx2, ly2 + lh2 + 4.0f * d, TT_BELOW))
                        tooltip_row("", e->pattern);
                }
                if (rhov && menu_click) {
                    grepop_pick_toggle(fam, i);
                    settings_mark_dirty();
                    menu_click = 0; g_dirty = 1;
                }
                yy += rowh2;
            }
            cx0 += cwid;
        }
        {   Color sl = th->text_faint; sl.a = 0.18f;   // entre les deux colonnes
            count += push_rect(&g_small_arena, lx2 + colw[0], y + 4.0f * d, 1.0f, ly2 + lh2 - padl - y - 4.0f * d, COL(sl), 0, lx2, ly2, lw2, lh2); }
    }
    // --- L'historique, deroule sous la phrase. Vide, il le dit (une ligne inerte).
    if (g_grepop_hist_open) {
        g_mouse_x = saved_mx; g_mouse_y = saved_my;
        int nh = g_grepop_hist_n > 0 ? g_grepop_hist_n : 1;
        int r = droplist(&g_small_arena, F, th, &g_grepop_hist_dl, sx, sy + 2.0f * d, ox - sx, searchh - 4.0f * d,
                         nh, grepop_hist_label, NULL, g_grepop_hist_n > 0 ? g_grepop_hist_cur : -1, 1.0f,
                         fw, fh, &count);
        if (r >= 0) { if (g_grepop_hist_n > 0) grepop_hist_pick(r); else grepop_hist_toggle(); g_dirty = 1; }
        else if (r == DROP_CLOSE) grepop_hist_toggle();
    }
}
