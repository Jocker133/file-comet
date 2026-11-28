// app/grepop_ui.c -- RECHERCHE DANS LE CONTENU : le DESSIN du popup.
// Le modele (ensemble de fichiers, passe, apercu) vit dans app/grepop.c ; la saisie au clavier
// et a la souris reste dans la procedure de fenetre (main.c), qui lit l'etat publie par
// grepop_ui.h.

#include <stdio.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "ui.h"          // push_rect
#include "widgets.h"     // cartes, boutons
#include "field.h"       // champ de saisie dessine
#include "glyphs.h"      // icones (ICON_*)
#include "menu.h"        // ICON_M_SEARCH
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
static int                g_grepop_split_drag;     // separateur liste / apercu saisi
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

// Curseur de redimensionnement : separateur saisi, ou survole.
int grepop_split_hot(int x, int y) { return g_grepop_split_drag || grepop_split_at(x, y); }

// Demandes posees pendant le dessin, executees APRES l'image (cf. fc_after_frame) : lues une fois.
int grepop_take_tocol_req(void)  { int r = g_grepop_tocol_req;  g_grepop_tocol_req = 0;  return r; }
int grepop_take_browse_req(void) { int r = g_grepop_browse_req; g_grepop_browse_req = 0; return r; }

// L'Echap qui SUIT en WM_CHAR une fermeture par Echap (WM_KEYDOWN) trouverait le popup deja
// ferme et irait fermer l'apercu derriere -- deux fermetures pour une touche. On l'avale.
static int g_grepop_eat_esc = 0;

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

// Molette (modal) : seulement SES listes -- l'historique s'il est deroule, sinon les resultats
// ou l'apercu, selon la position (x, y CLIENT) que porte le message : deux zones defilantes se
// touchent au separateur, la derniere position vue ne suffit pas.
void grepop_wheel(int x, int y, int delta, int shift) {
    int inx = x >= (int)g_grepop_x && x < (int)(g_grepop_x + g_grepop_w);
    if (g_grepop_hist_open && droplist_wheel(&g_grepop_hist_dl, delta)) { /* prise */ }
    else if (inx && y >= (int)g_grepop_list_y && y < (int)(g_grepop_list_y + g_grepop_list_h)) {
        // Sur la liste, la molette PARCOURT les resultats, une ligne par cran : la
        // selection suit et l'apercu avec (les crans partiels d'un pave s'accumulent).
        static int s_acc = 0;
        int gn = g_grepop_res.n;
        s_acc += delta;
        int steps = s_acc / WHEEL_DELTA;
        s_acc -= steps * WHEEL_DELTA;
        if (steps && gn > 0) {
            int s2 = (g_grepop_sel < 0 ? 0 : g_grepop_sel) - steps;
            g_grepop_sel = s2 < 0 ? 0 : s2 >= gn ? gn - 1 : s2;
            g_grepop_reveal = 1;
        }
    }
    else if (inx && y >= (int)g_grepop_pv_y && y < (int)(g_grepop_pv_y + g_grepop_pv_h)) {
        // Maj + molette : a l'horizontale, comme dans un editeur.
        if (shift)
            scroll_wheel(&g_grepop_pv_hsv, delta, g_font.line_height * 3.0f);
        else
            scroll_wheel(&g_grepop_pv_sv, delta, g_font.line_height * 3.0f);
    }
}

// Molette INCLINEE sur l'apercu : defiler a l'horizontale, cran par cran (vers la droite = > 0).
// 1 = prise (ailleurs, elle reste un geste attribuable).
int grepop_hwheel(int x, int y, int delta) {
    if (x < (int)g_grepop_x || x >= (int)(g_grepop_x + g_grepop_w) ||
        y < (int)g_grepop_pv_y || y >= (int)(g_grepop_pv_y + g_grepop_pv_h)) return 0;
    scroll_wheel(&g_grepop_pv_hsv, -delta, g_font.line_height * 3.0f);
    return 1;
}

// Il prend TOUT le clavier. Les fleches parcourent les resultats sans quitter le champ (Entree
// ouvre), Tab passe au masque, Ctrl+Debut/Fin vont aux bouts de la liste, le reste edite le
// champ qui a le focus. La frappe arrive par grepop_char. L'appelant rafraichit apres.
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
                if (vk == VK_ESCAPE) g_grepop_eat_esc = 1;
                return;
            }
            grepop_hist_toggle();
        }
        // Le champ du DOSSIER a le clavier : Entree le valide (la recherche repart dedans),
        // Echap l'abandonne -- sans fermer le popup, on revient a la phrase.
        if (g_grepop_focus == 4 && (vk == VK_RETURN || vk == VK_ESCAPE)) {
            if (vk == VK_RETURN) grepop_root_commit();
            else { g_grepop_root_bad = 0; g_grepop_focus = 0; ef_select_all(&g_grepop_ef, g_grepop_query); g_grepop_eat_esc = 1; }
            return;
        }
        // La barre de recherche de l'apercu a le clavier : Entree / Bas = occurrence
        // suivante, Maj+Entree / Haut = precedente ; le reste edite son champ.
        if (g_grepop_focus == 3 && (vk == VK_RETURN || vk == VK_UP || vk == VK_DOWN)) {
            g_grepop_pf_go = (vk == VK_UP || (vk == VK_RETURN && gshift)) ? -1 : 1;
            return;
        }
        switch (vk) {
            case VK_ESCAPE:   // ce qui est pose par-dessus d'abord : filtres, barre de recherche
                if (g_grepop_pick_open >= 0) g_grepop_pick_open = -1;
                else if (g_grepop_pf_open) { g_grepop_pf_open = 0; if (g_grepop_focus == 3) g_grepop_focus = 2; }
                else grepop_close();
                g_grepop_eat_esc = 1; break;
            case VK_F3:   // occurrence suivante / precedente dans l'apercu
                if (g_grepop_pf_open) g_grepop_pf_go = gshift ? -1 : 1;
                break;
            case VK_TAB: {   // phrase -> masque -> dossier -> phrase (Maj : a l'envers)
                int nxt = g_grepop_focus == 0 ? (gshift ? 4 : 1)
                        : g_grepop_focus == 1 ? (gshift ? 0 : 4)
                        : g_grepop_focus == 4 ? (gshift ? 1 : 0) : 0;
                if (nxt == 4) { grepop_root_edit(); break; }
                g_grepop_root_bad = 0;
                g_grepop_focus = nxt;
                int c2 = 0; char *b2 = grepop_focus_buf(&c2);
                ef_select_all(grepop_focus_ef(), b2);
                break; }
            case VK_RETURN:   // Ctrl+Entree : les fichiers trouves, en collection
                if (gctrl) { if (gn > 0) g_grepop_tocol_req = 1; }
                else if (g_grepop_sel >= 0) grepop_activate(g_grepop_sel);
                break;
            case VK_F5: grepop_rerun(); break;
            case VK_F8:   // comme popup ferme : suivante, Maj = precedente (en boucle)
                if (gn > 0) {
                    int s2 = g_grepop_sel < 0 ? 0 : g_grepop_sel + (gshift ? -1 : 1);
                    g_grepop_sel = (s2 + gn) % gn; g_grepop_reveal = 1;
                }
                break;
            case VK_UP:
                if (gn > 0) { g_grepop_sel = g_grepop_sel <= 0 ? 0 : g_grepop_sel - 1; g_grepop_reveal = 1; }
                break;
            case VK_DOWN:
                if (gn > 0) { g_grepop_sel = g_grepop_sel < 0 ? 0 : (g_grepop_sel + 1 < gn ? g_grepop_sel + 1 : gn - 1);
                              g_grepop_reveal = 1; }
                break;
            case VK_PRIOR:
                if (gn > 0) { g_grepop_sel = g_grepop_sel - page < 0 ? 0 : g_grepop_sel - page; g_grepop_reveal = 1; }
                break;
            case VK_NEXT:
                if (gn > 0) { g_grepop_sel = g_grepop_sel + page >= gn ? gn - 1 : g_grepop_sel + page; g_grepop_reveal = 1; }
                break;
            case VK_LEFT:   ef_left (ge, gb, gctrl, gshift); break;
            case VK_RIGHT:  ef_right(ge, gb, gctrl, gshift); break;
            case VK_HOME:
                if (gctrl && gn > 0) { g_grepop_sel = 0; g_grepop_reveal = 1; } else ef_home(ge, gshift);
                break;
            case VK_END:
                if (gctrl && gn > 0) { g_grepop_sel = gn - 1; g_grepop_reveal = 1; } else ef_end(ge, gb, gshift);
                break;
            case VK_DELETE: ef_delete(ge, gb); break;
            case 'A':   // l'apercu a le focus : tout son texte ; sinon le champ
                if (gctrl) { if (g_grepop_focus == 2) grepop_ps_select_all(); else ef_select_all(ge, gb); }
                break;
            case 'F':   // le raccourci qui l'a ouvert : ramene au champ, texte selectionne
                if (gctrl && gshift) { g_grepop_focus = 0; ef_select_all(&g_grepop_ef, g_grepop_query); }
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
    if (!g_grepop_eat_esc) return 0;
    g_grepop_eat_esc = 0;
    return c == 27;
}

// La frappe va au champ qui a le focus.
void grepop_char(unsigned c) {
    // On tape (pas Ctrl+C, qui arrive ici en caractere 3) : c'est pour la phrase.
    if (g_grepop_focus == 2 && (c == '\b' || c >= 32)) g_grepop_focus = 0;
    // On corrige : le rouge s'en va. Pas sur le '' que Windows tire de la touche
    // Entree -- c'est elle qui vient de le poser.
    if (g_grepop_focus == 4 && (c == '\b' || c >= 32)) g_grepop_root_bad = 0;
    EditField *ge = grepop_focus_ef();
    int  gcap = 0;
    char *gb  = grepop_focus_buf(&gcap);
    if (c == '\b') ef_backspace(ge, gb);
    else if (c >= 32 && c != 127 && (c < 0xD800 || c > 0xDFFF)) ef_insert_cp(ge, gb, gcap, c);
}

// --- RECHERCHE DANS LE CONTENU : le popup (modele dans app/grepop.c) ---------------------------
// Une boite au-dessus du volet, dans la passe la plus haute. Le champ en tete, ses options
// dedans ; la portee en onglets dessous, le masque de noms a droite ; les correspondances A PLAT,
// une par ligne, l'extrait a gauche et le fichier a droite ; l'apercu du fichier autour de la
// ligne choisie ; le bilan en pied. Une liste plate plutot qu'un arbre par fichier : ce qu'on
// lit ici, c'est du texte, et la lecture verticale rapide compte plus que le regroupement.

// Un champ du popup : texte ou invite, selection et curseur quand il a le focus. Le clic qui pose
// le curseur est traite par l'appelant, qui seul sait quel champ prend le focus. `framed` = 1 :
// cadre de champ (le masque, pose parmi d'autres controles) ; 0 = a plat (la phrase : elle occupe
// toute sa bande, comme la ligne d'un editeur).
static float grepop_field_tx(float fx, int framed) {
    return fx + (framed ? UI_FIELD_PAD_X * g_dpi_scale : 0.0f);
}
static int grepop_field(const Theme *th, EditField *ef, char *buf, const char *hint, int focused, int framed,
                        float fx, float fy, float fw, float fh, float text_right,
                        float px, float py, float pw, float ph) {
    int count = 0;
    float tx = grepop_field_tx(fx, framed);
    if (framed) field_frame(&g_frame_arena, th, fx, fy, fw, fh, focused, 1.0f, px, py, pw, ph, &count);
    // I-beam sur la zone de saisie seulement : jusqu'a `text_right`, pas sur les options posees
    // au bout du champ (cf. ui_modal_field : un popup modal impose la fleche partout ailleurs).
    ui_modal_field(fx, fy, text_right - fx, fh);
    if (g_mouse_x >= (int)fx && g_mouse_x < (int)(fx + fw) && g_mouse_y >= (int)fy && g_mouse_y < (int)(fy + fh))
        g_hover_text = 1;
    if (ef->drag) ef_drag_to(ef, &g_font, buf, (float)g_mouse_x - tx);
    field_text(&g_frame_arena, &g_font, th, ef, buf, hint, tx, fy, text_right - tx, fh,
               focused ? FIELD_FOCUS : 0, 1.0f, px, py, pw, ph, &count);
    return count;
}

// Largeur d'un PREFIXE en chasse fixe (les extraits et l'apercu sont dans cette face : du texte
// qu'on lit en colonnes, et dont les correspondances doivent s'aligner sous les yeux).
static float mono_prefix_width(const char *s, int n) {
    char tmp[GREP_PV_LINE + 8];
    if (n < 0) n = 0;
    if (n > (int)sizeof(tmp) - 1) n = (int)sizeof(tmp) - 1;
    memcpy(tmp, s, (size_t)n); tmp[n] = 0;
    return font_text_width_mono(&g_font, tmp);
}

// Le SURLIGNEUR des correspondances : fond jaune plein, texte fonce par-dessus. Le contraste d'un
// surligneur sur du papier, le meme sur un theme clair ou sombre, et sur la ligne choisie : un
// voile translucide tournait au brun sur les fonds sombres, et se perdait sous la selection.
static const Color GREP_HL_BG = { 0.99f, 0.84f, 0.27f, 1.0f };
static const Color GREP_HL_FG = { 0.11f, 0.10f, 0.07f, 1.0f };

typedef struct { int lo, hi; } HlRange;

// Largeur de s[a, b) en chasse fixe.
static float mono_seg_width(const char *s, int a, int b) {
    char seg[GREP_PV_LINE + 8];
    int n = b - a;
    if (n <= 0) return 0.0f;
    if (n > (int)sizeof(seg) - 1) n = (int)sizeof(seg) - 1;
    memcpy(seg, s + a, (size_t)n); seg[n] = 0;
    return font_text_width_mono(&g_font, seg);
}

// Emet s[a, b) en chasse fixe a l'abscisse `x` (celle de s[a]) et en rend la largeur dans *w.
static int emit_mono_seg(const char *s, int a, int b, float x, float y, Color c,
                         float cx, float cy, float cw, float ch, float *w) {
    char seg[GREP_PV_LINE + 8];
    int n = b - a;
    *w = 0.0f;
    if (n <= 0) return 0;
    if (n > (int)sizeof(seg) - 1) n = (int)sizeof(seg) - 1;
    memcpy(seg, s + a, (size_t)n); seg[n] = 0;
    *w = font_text_width_mono(&g_font, seg);
    if (x > cx + cw || x + *w < cx) return 0;   // tout entier hors du clip : rien a emettre
    return font_emit_text_mono(&g_frame_arena, &g_font, seg, x, y, COL(c), cx, cy, cw, ch);
}

// Une ligne en chasse fixe dont les plages `r` (octets, croissantes, disjointes) sont surlignees :
// le fond sur la bande [bandy, bandy + bandh), puis le texte par morceaux, fonce sur le jaune.
static int emit_hl_mono(const char *s, float x, float y, float bandy, float bandh, Color fg,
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
        count += emit_mono_seg(s, pos, lo, px, y, fg, cx, cy, cw, ch, &w);
        px += w;
        if (hi > lo) {   // le fond jaune d'abord, le texte par-dessus
            float hw = mono_seg_width(s, lo, hi);
            count += push_rect(&g_frame_arena, px - 1.0f, bandy, hw + 2.0f, bandh, COL(GREP_HL_BG),
                               2.0f * g_dpi_scale, cx, cy, cw, ch);
            count += emit_mono_seg(s, lo, hi, px, y, GREP_HL_FG, cx, cy, cw, ch, &w);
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
        float cw = font_text_width_mono(&g_font, ch);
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
        g_grepop_pick_open = -1;
        g_grepop_hist_cur = g_grepop_hist_n > 0 ? 0 : -1;
        droplist_open(&g_grepop_hist_dl);
    } else droplist_close(&g_grepop_hist_dl);
    g_dirty = 1;
}

// Le separateur liste / apercu est-il sous (x, y) ? (curseur, cf. WM_SETCURSOR)
int grepop_split_at(int x, int y) {
    return g_grepop_open && (float)x >= g_grepop_split_x0 && (float)x < g_grepop_split_x1 &&
           (float)y >= g_grepop_split_y0 && (float)y < g_grepop_split_y1;
}

// LE POPUP, de haut en bas :
//   titre et bilan .......................... masque, exclusions, relancer
//   loupe (historique) | la phrase ................................ Cc  W
//   portees en onglets ................................ dossier de depart
//   les correspondances : la ligne, son fichier et son numero a droite
//   ---- separateur deplacable ----
//   le fichier de la ligne choisie, en entier, qu'on parcourt a la molette
//   chemin du fichier ..................... Ouvrir dans une collection
// Les bandes sont separees par des filets, sans cadres : un seul objet qu'on lit de haut en bas.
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

int draw_grepop(const Theme *th, int w, int h) {
    if (!g_grepop_open) return 0;
    int   count = 0;
    float dpi = g_dpi_scale, lh = g_font.line_height;
    float pad = UI_PAD_CARD * dpi;
    // Une grande boite : on y LIT, et une ligne de code veut de la largeur.
    float pw = (float)w * 0.84f; if (pw < 900.0f * dpi) pw = 900.0f * dpi; if (pw > (float)w - 48.0f) pw = (float)w - 48.0f;
    float ph = (float)h * 0.86f; if (ph < 640.0f * dpi) ph = 640.0f * dpi; if (ph > (float)h - 48.0f) ph = (float)h - 48.0f;
    float px = (float)(int)(((float)w - pw) * 0.5f);
    float py = (float)(int)(((float)h - ph) * 0.45f); if (py < 24.0f) py = 24.0f;
    g_grepop_x = px; g_grepop_y = py; g_grepop_w = pw; g_grepop_h = ph;

    // Les listes deroulees (filtres, historique) passent PAR-DESSUS le reste, mais sont
    // dessinees en dernier : ce qu'elles recouvrent ne doit ni s'allumer ni recevoir le clic. La
    // souris est donc retiree du dessin tant qu'elle est sur l'une d'elles, et rendue au moment
    // de la dessiner ; un clic ailleurs la referme et ne fait rien d'autre -- un geste, un effet.
    int excl_click = 0, excl_hover = 0, saved_mx = g_mouse_x, saved_my = g_mouse_y;
    if (g_grepop_pick_open >= 0) {
        int inl = g_mouse_x >= (int)g_grepop_pick_lx && g_mouse_x < (int)(g_grepop_pick_lx + g_grepop_pick_lw) &&
                  g_mouse_y >= (int)g_grepop_pick_ly && g_mouse_y < (int)(g_grepop_pick_ly + g_grepop_pick_lh);
        int inb = 0;   // l'un des deux boutons : il bascule lui-meme (refermer, ou passer a l'autre liste)
        for (int f = 0; f < 2; f++)
            inb |= g_mouse_x >= (int)g_grepop_pick_bx[f] && g_mouse_x < (int)(g_grepop_pick_bx[f] + g_grepop_pick_bw[f]) &&
                   g_mouse_y >= (int)g_grepop_pick_by[f] && g_mouse_y < (int)(g_grepop_pick_by[f] + g_grepop_pick_bh[f]);
        if (inl) { excl_hover = 1; excl_click = g_click || g_dblclick; g_click = 0; g_dblclick = 0; g_mouse_x = -10000; g_mouse_y = -10000; }
        else if (!inb && (g_click || g_dblclick)) { g_grepop_pick_open = -1; g_click = 0; g_dblclick = 0; g_dirty = 1; }
    }
    if (g_grepop_hist_open) {
        int inb = g_mouse_x >= (int)g_grepop_histb_x && g_mouse_x < (int)(g_grepop_histb_x + g_grepop_histb_w) &&
                  g_mouse_y >= (int)g_grepop_histb_y && g_mouse_y < (int)(g_grepop_histb_y + g_grepop_histb_h);
        if (droplist_over(&g_grepop_hist_dl)) { g_mouse_x = -10000; g_mouse_y = -10000; }   // le clic reste a la liste
        else if (!inb && (g_click || g_dblclick)) { grepop_hist_toggle(); g_click = 0; g_dblclick = 0; }
    }

    // --- Les bandes. La liste et l'apercu se partagent ce qui reste, au separateur.
    float hdrh = lh + 16.0f * dpi, fieldh = lh + 20.0f * dpi, scopeh = lh + 14.0f * dpi;
    float rowh = lh + 6.0f * dpi; g_grepop_rowh = rowh;
    float pvlh = lh + 3.0f * dpi;
    float footh = lh + 14.0f * dpi, splh = 8.0f * dpi;
    float inx = px + pad, inw = pw - 2.0f * pad;
    float hy = py, fy = hy + hdrh, sy = fy + fieldh, bodyy = sy + scopeh, footy = py + ph - footh;

    // Sur un theme sombre, deux surfaces neutres bien separees : un gris pour le popup, un fond
    // d'editeur nettement plus profond pour l'apercu -- l'oeil sait tout de suite ou il lit.
    int   dark = th->panel.r + th->panel.g + th->panel.b < 1.5f;
    Color gbg  = th->menu_bg;
    Color pvbg = { (th->menu_bg.r + th->panel.r) * 0.5f, (th->menu_bg.g + th->panel.g) * 0.5f,
                   (th->menu_bg.b + th->panel.b) * 0.5f, 1.0f };
    if (dark) {
        gbg  = (Color){ 0x20 / 255.0f, 0x24 / 255.0f, 0x25 / 255.0f, 1.0f };
        pvbg = th->panel;   // le fond de la liste des fichiers : on lit le fichier "dans l'app"
    }
    count += push_card(&g_frame_arena, th, &CARD_DIALOG, px, py, pw, ph, gbg, 1.0f,
                       0, 0, (float)w, (float)h);
    {   float rules[4] = { fy, sy, bodyy, footy };
        for (int k = 0; k < 4; k++)
            count += push_rect(&g_frame_arena, px + 1.0f, rules[k], pw - 2.0f, 1.0f, COL(th->separator), 0, px, py, pw, ph);
    }

    int n = g_grepop_res.n;
    int st_done = 0, st_total = 0;
    int status = grepop_status(&st_done, &st_total);

    // ================= Titre, bilan ; a droite : masque, types, dossiers exclus, relancer, fermer =================
    float right = inx + inw;
    {   // La CROIX, tout a droite comme sur toute fenetre : Echap n'est pas une evidence pour
        // tout le monde, et un clic a cote du popup ne le ferme pas (il est modal).
        // Le bouton "fermer" des cartes : il s'arme a l'appui et n'agit qu'au relachement dessus.
        float bsz = hdrh - 12.0f * dpi, bx = right - bsz, by = hy + 6.0f * dpi;
        int bst = button_icon(&g_frame_arena, &g_font, th, &BTN_CARD_CLOSE, bx, by, bsz, bsz, ICON_CLOSE,
                              10.0f * dpi, 0, 1.0f, px, py, pw, ph, &count, 0);
        if (bst & BTN_HOVERED) {
            g_hover_link = 1;
            if (tooltip_hover("grepop.close", bx, by + bsz + 4.0f * dpi, TT_BELOW)) tooltip_row(tr(STR_KEY_ESC), tr(STR_CP_CLOSE));
        }
        if (bst & BTN_CLICKED) { grepop_close(); g_dirty = 1; return count; }
        right = bx - 4.0f * dpi;
    }
    {   float bsz = hdrh - 12.0f * dpi, bx = right - bsz, by = hy + 6.0f * dpi;
        int bhov = g_mouse_x >= (int)bx && g_mouse_x < (int)(bx + bsz) && g_mouse_y >= (int)by && g_mouse_y < (int)(by + bsz);
        if (bhov) count += push_rect(&g_frame_arena, bx, by, bsz, bsz, COL(th->hover), 4.0f * dpi, px, py, pw, ph);
        count += font_emit_icon_sized(&g_frame_arena, &g_font, 0xE72C, bx, by, bsz, bsz, 13.0f * dpi,
                                      COL(bhov ? th->text : th->text_dim), px, py, pw, ph);
        if (bhov) {
            g_hover_link = 1;
            if (tooltip_hover("grepop.rerun", bx, by + bsz + 4.0f * dpi, TT_BELOW)) tooltip_row("", tr(STR_GREP_TIP_RERUN));
            if (g_click || g_dblclick) { grepop_rerun(); g_click = 0; g_dblclick = 0; g_dirty = 1; }
        }
        right = bx - 12.0f * dpi;
    }
    float my = hy + 6.0f * dpi, mh = hdrh - 12.0f * dpi;
    // --- Les FILTRES : deux boutons qui resument ce qui est coche et deroulent les choix --
    //     les dossiers exclus, puis les types lus. Pas des champs : on choisit dans une liste, on
    //     ne redige pas un masque.
    for (int fam = GREPOP_DIRS; fam <= GREPOP_TYPES; fam++) {
        int dirs = fam == GREPOP_DIRS;
        float mw = (dirs ? 240.0f : 190.0f) * dpi, mcap = pw * (dirs ? 0.21f : 0.17f);
        if (mw > mcap) mw = mcap;
        const char *ml = tr(dirs ? STR_GREP_EXCLUDE : STR_GREP_TYPES);
        float mx = right - mw;
        float mlw = font_text_width(&g_font, ml);
        count += font_emit_text(&g_frame_arena, &g_font, ml, mx - mlw - 8.0f * dpi, hy + (hdrh - lh) * 0.5f,
                                COL(th->text_faint), px, py, pw, ph);
        g_grepop_pick_bx[fam] = mx; g_grepop_pick_by[fam] = my; g_grepop_pick_bw[fam] = mw; g_grepop_pick_bh[fam] = mh;
        char sum[512];
        grepop_pick_summary(fam, sum, sizeof(sum));
        float chevw = 22.0f * dpi;
        // Ce qui ne tient pas est coupe a une virgule et termine par "..." : le bouton dit
        // qu'il y a plus, au lieu de tronquer un libelle au milieu. Seul un premier libelle trop
        // long pour le bouton se coupe sur un caractere.
        float avail = mw - chevw - 16.0f * dpi;
        if (sum[0] && font_text_width(&g_font, sum) > avail) {
            char cut[520], whole[512];
            snprintf(whole, sizeof(whole), "%s", sum);
            for (;;) {
                char *last = strrchr(sum, ',');
                if (!last) { sum[0] = 0; break; }
                *last = 0;
                snprintf(cut, sizeof(cut), "%s, \xE2\x80\xA6", sum);
                if (font_text_width(&g_font, cut) <= avail) { snprintf(sum, sizeof(sum), "%s", cut); break; }
            }
            if (!sum[0]) {
                char *comma = strchr(whole, ',');
                if (comma) *comma = 0;
                int k = 0, fit = 0;
                while (whole[k]) {
                    int nx = utf8_next(whole, k);
                    snprintf(cut, sizeof(cut), "%.*s\xE2\x80\xA6", nx, whole);
                    if (font_text_width(&g_font, cut) > avail) break;
                    fit = nx; k = nx;
                }
                snprintf(sum, sizeof(sum), "%.*s\xE2\x80\xA6", fit, whole);
            }
        }
        int open = g_grepop_pick_open == fam;
        int bhov = dropdown_button(&g_frame_arena, &g_font, th, DROP_BOX, mx, my, mw, mh,
                                   sum[0] ? sum : "\xE2\x80\x94",
                                   (open ? DROP_OPEN : 0) | (sum[0] ? 0 : DROP_FAINT),
                                   1.0f, px, py, pw, ph, &count) & BTN_HOVERED;
        if (bhov) {
            g_hover_link = 1;
            // Pas d'infobulle quand une liste est deroulee : elle se poserait sur ses choix.
            if (g_grepop_pick_open < 0 && tooltip_hover(dirs ? "grepop.exclude" : "grepop.types", mx, my + mh + 4.0f * dpi, TT_BELOW))
                tooltip_row("", tr(dirs ? STR_GREP_TIP_EXCLUDE : STR_GREP_TIP_TYPES));
        }
        if (bhov && (g_click || g_dblclick)) {
            g_grepop_pick_open = open ? -1 : fam;
            if (!open && g_grepop_hist_open) grepop_hist_toggle();
            g_click = 0; g_dblclick = 0; g_dirty = 1;
        }
        right = mx - mlw - 22.0f * dpi;
    }
    {   // --- Le masque de noms : un champ, lui.
        float mw = 150.0f * dpi; if (mw > pw * 0.14f) mw = pw * 0.14f;
        const char *ml = tr(STR_GREP_MASK);
        float mx = right - mw;
        float mlw = font_text_width(&g_font, ml);
        count += font_emit_text(&g_frame_arena, &g_font, ml, mx - mlw - 8.0f * dpi, hy + (hdrh - lh) * 0.5f,
                                COL(th->text_faint), px, py, pw, ph);
        int mhov = g_mouse_x >= (int)mx && g_mouse_x < (int)(mx + mw) &&
                   g_mouse_y >= (int)my && g_mouse_y < (int)(my + mh);
        if (mhov && tooltip_hover("grepop.mask", mx, my + mh + 4.0f * dpi, TT_BELOW))
            tooltip_row("", tr(STR_GREP_TIP_MASK));
        if (mhov && (g_click || g_dblclick)) {
            g_grepop_focus = 1;
            float relx = (float)g_mouse_x - grepop_field_tx(mx, 1);
            if (g_dblclick) ef_click_word(&g_grepop_mask_ef, &g_font, g_grepop_mask, relx);
            else            ef_click(&g_grepop_mask_ef, &g_font, g_grepop_mask, relx);
            g_click = 0; g_dblclick = 0;
        }
        count += grepop_field(th, &g_grepop_mask_ef, g_grepop_mask, "*.txt, *.md", g_grepop_focus == 1, 1,
                              mx, my, mw, mh, mx + mw - 6.0f * dpi, px, py, pw, ph);
        right = mx - mlw - 24.0f * dpi;
    }
    {   // --- Le titre, puis le bilan (ou ce qui tourne) dans ce qui reste de la bande.
        const char *title = tr(STR_GREP_TITLE);
        float tx = inx + 2.0f * dpi, ty = hy + (hdrh - lh) * 0.5f;
        float tw = font_text_width(&g_font, title);
        count += font_emit_text(&g_frame_arena, &g_font, title, tx, ty, COL(th->text), px, py, right - px, ph);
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
        float cx = tx + tw + 14.0f * dpi;
        if (msg[0] && cx < right) {
            count += font_emit_text(&g_frame_arena, &g_font, msg, cx, ty, COL(th->text_faint), cx, py, right - cx, ph);
            cx += font_text_width(&g_font, msg) + 14.0f * dpi;
        }
        if (status != 0 && cx < right) {
            count += push_spinner(&g_frame_arena, cx, hy + hdrh * 0.5f, 6.0f * dpi,
                                  th->accent, (unsigned)GetTickCount64(), px, py, pw, ph);
            g_dirty = 1;
        }
    }

    // ================= La phrase : loupe (historique), champ a plat, options =================
    {   // L'historique : la loupe et son chevron, a gauche du champ (Alt+Bas au clavier).
        float hbw = 34.0f * dpi, hbh = fieldh - 10.0f * dpi, hbx = inx - 4.0f * dpi, hby = fy + 5.0f * dpi;
        g_grepop_histb_x = hbx; g_grepop_histb_y = hby; g_grepop_histb_w = hbw; g_grepop_histb_h = hbh;
        int hhov = g_mouse_x >= (int)hbx && g_mouse_x < (int)(hbx + hbw) && g_mouse_y >= (int)hby && g_mouse_y < (int)(hby + hbh);
        if (hhov || g_grepop_hist_open)
            count += push_rect(&g_frame_arena, hbx, hby, hbw, hbh, COL(th->hover), 4.0f * dpi, px, py, pw, ph);
        Color ic = (hhov || g_grepop_hist_open) ? th->text : th->text_dim;
        count += font_emit_icon_sized(&g_frame_arena, &g_font, ICON_M_SEARCH, hbx + 3.0f * dpi, hby, 20.0f * dpi, hbh,
                                      14.0f * dpi, COL(ic), px, py, pw, ph);
        count += font_emit_icon_sized(&g_frame_arena, &g_font, ICON_CHEVRON_DOWN, hbx + 21.0f * dpi, hby, 10.0f * dpi, hbh,
                                      7.0f * dpi, COL(ic), px, py, pw, ph);
        if (hhov) {
            g_hover_link = 1;
            if (!g_grepop_hist_open && tooltip_hover("grepop.hist", hbx, hby + hbh + 4.0f * dpi, TT_BELOW)) {
                char k[64]; snprintf(k, sizeof(k), "%s+%s", tr(STR_KEY_ALT), tr(STR_KEY_DOWN));
                tooltip_row(k, tr(STR_GREP_HIST_TIP));
            }
            if (g_click || g_dblclick) { grepop_hist_toggle(); g_click = 0; g_dblclick = 0; }
        }
    }
    float qx = inx + 38.0f * dpi, qw = inx + inw - qx;
    // Les options, DANS la bande de la phrase : elles qualifient ce qu'on y tape. "Cc" casse
    // exacte, "W" mot entier -- poses de droite a gauche.
    const char *opts[2] = { "W", "Cc" };
    int *ovals[2] = { &g_grepop_word, &g_grepop_case };
    float obw = fieldh - 12.0f * dpi + 6.0f * dpi, obh = fieldh - 12.0f * dpi, oby = fy + 6.0f * dpi;
    float obx[2], ox = qx + qw;
    for (int k = 0; k < 2; k++) { obx[k] = ox - obw; ox = obx[k] - 4.0f * dpi; }
    count += grepop_field(th, &g_grepop_ef, g_grepop_query, tr(STR_GREP_PLACEHOLDER), g_grepop_focus == 0, 0,
                          qx, fy, qw, fieldh, ox - 8.0f * dpi, px, py, pw, ph);
    for (int k = 0; k < 2; k++) {
        float bx = obx[k];
        int on = *ovals[k];
        int bhov = g_mouse_x >= (int)bx && g_mouse_x < (int)(bx + obw) &&
                   g_mouse_y >= (int)oby && g_mouse_y < (int)(oby + obh);
        Color bg = th->accent; bg.a = on ? 0.26f : 0.0f;
        if (on)        count += push_rect(&g_frame_arena, bx, oby, obw, obh, COL(bg), 4.0f * dpi, px, py, pw, ph);
        else if (bhov) count += push_rect(&g_frame_arena, bx, oby, obw, obh, COL(th->hover), 4.0f * dpi, px, py, pw, ph);
        float tw = font_text_width(&g_font, opts[k]);
        count += font_emit_text(&g_frame_arena, &g_font, opts[k], bx + (obw - tw) * 0.5f, oby + (obh - lh) * 0.5f,
                                COL(on ? th->accent : (bhov ? th->text : th->text_dim)), px, py, pw, ph);
        if (bhov) {
            g_hover_link = 1; g_hover_text = 0;
            if (tooltip_hover(k == 0 ? "grepop.word" : "grepop.case", bx, oby + obh + 6.0f * dpi, TT_BELOW))
                tooltip_row("", tr(k == 0 ? STR_GREP_TIP_WORD : STR_GREP_TIP_CASE));
        }
        if (bhov && (g_click || g_dblclick)) { *ovals[k] = !*ovals[k]; g_click = 0; g_dblclick = 0; g_dirty = 1; settings_mark_dirty(); }
    }
    {   // Clic dans la phrase (hors options) : focus + curseur (double-clic : le mot).
        int fhov = g_mouse_x >= (int)qx && g_mouse_x < (int)ox &&
                   g_mouse_y >= (int)fy && g_mouse_y < (int)(fy + fieldh);
        if (fhov && (g_click || g_dblclick)) {
            g_grepop_focus = 0;
            float relx = (float)g_mouse_x - grepop_field_tx(qx, 0);
            if (g_dblclick) ef_click_word(&g_grepop_ef, &g_font, g_grepop_query, relx);
            else            ef_click(&g_grepop_ef, &g_font, g_grepop_query, relx);
            g_click = 0; g_dblclick = 0;
        }
    }

    // ================= Les portees, en onglets ; a droite, d'ou l'on cherche =================
    // La courante est une pastille pleine ; "Selection" grisee s'il n'y a rien de selectionne
    // (un onglet mort qui dit pourquoi vaut mieux qu'un onglet absent).
    float sx = inx;
    {   float tby = sy + 5.0f * dpi, tbh = scopeh - 10.0f * dpi;
        for (int k = 0; k < 3; k++) {
            char lbl[96];
            const char *base = tr(k == 0 ? STR_GREP_SCOPE_FOLDER : k == 1 ? STR_GREP_SCOPE_TREE : STR_GREP_SCOPE_SEL);
            if (k == 2 && g_grepop_selcount > 0) snprintf(lbl, sizeof(lbl), "%s (%d)", base, g_grepop_selcount);
            else                                 snprintf(lbl, sizeof(lbl), "%s", base);
            float tw = font_text_width(&g_font, lbl), bw = tw + 20.0f * dpi;
            int dis = (k == 2 && g_grepop_selcount == 0);
            int cur = (g_grepop_scope == k);
            int thov = !dis && g_mouse_x >= (int)sx && g_mouse_x < (int)(sx + bw) &&
                       g_mouse_y >= (int)tby && g_mouse_y < (int)(tby + tbh);
            if (cur) {
                Color cf = th->text; cf.a = 0.11f;
                count += push_rect(&g_frame_arena, sx, tby, bw, tbh, COL(cf), 5.0f * dpi, px, py, pw, ph);
            } else if (thov)
                count += push_rect(&g_frame_arena, sx, tby, bw, tbh, COL(th->hover), 5.0f * dpi, px, py, pw, ph);
            if (thov) {
                g_hover_link = 1;
                static const char *skeys[3] = { "grepop.scope.folder", "grepop.scope.tree", "grepop.scope.sel" };
                if (tooltip_hover(skeys[k], sx, tby + tbh + 4.0f * dpi, TT_BELOW))
                    tooltip_row("", tr(k == 0 ? STR_GREP_TIP_FOLDER : k == 1 ? STR_GREP_TIP_TREE : STR_GREP_TIP_SEL));
            }
            Color tc = dis ? th->text_faint : cur ? th->text : th->text_dim;
            count += font_emit_text(&g_frame_arena, &g_font, lbl, sx + 10.0f * dpi, sy + (scopeh - lh) * 0.5f,
                                    COL(tc), px, py, pw, ph);
            if (thov && (g_click || g_dblclick)) { grepop_set_scope(k); g_click = 0; g_dblclick = 0; g_dirty = 1; settings_mark_dirty(); }
            sx += bw + 4.0f * dpi;
        }
    }
    {   // --- Le DOSSIER ou l'on cherche, a droite : un champ (taper ou coller un chemin, Entree)
        //     et un bouton qui ouvre la fenetre "Choisir un dossier" de Windows. Plus besoin
        //     d'aller d'abord se placer dans le dossier pour y chercher.
        float fh = scopeh - 10.0f * dpi, fyy = sy + 5.0f * dpi;
        float bsz = fh, bx = inx + inw - bsz;                       // le bouton, tout a droite
        float fx0 = sx + 24.0f * dpi, fx1 = bx - 6.0f * dpi;        // le champ, entre portees et bouton
        float fwid = fx1 - fx0;
        int editing = g_grepop_focus == 4;
        if (fwid > 60.0f * dpi) {
            int fhov = g_mouse_x >= (int)fx0 && g_mouse_x < (int)fx1 && g_mouse_y >= (int)fyy && g_mouse_y < (int)(fyy + fh);
            if (fhov && (g_click || g_dblclick)) {
                // Premier clic : TOUT le chemin selectionne, comme une barre d'adresse -- on le
                // remplace d'ordinaire en entier (coller, retaper). Les clics suivants placent le
                // curseur.
                if (!editing) grepop_root_edit();
                else {
                    float relx = (float)g_mouse_x - grepop_field_tx(fx0, 1);
                    if (g_dblclick) ef_click_word(&g_grepop_root_ef, &g_font, g_grepop_root_buf, relx);
                    else            ef_click(&g_grepop_root_ef, &g_font, g_grepop_root_buf, relx);
                }
                g_click = 0; g_dblclick = 0; g_dirty = 1;
                editing = 1;
            }
            if (editing) {
                count += grepop_field(th, &g_grepop_root_ef, g_grepop_root_buf, tr(STR_GREP_ROOT_HINT), 1, 1,
                                      fx0, fyy, fwid, fh, fx1 - 6.0f * dpi, px, py, pw, ph);
            } else {
                // Au repos : le chemin, coupe par le DEBUT -- c'est la fin d'un chemin qui le
                // distingue de ses voisins. Une collection n'a pas de chemin : l'invite.
                field_frame(&g_frame_arena, th, fx0, fyy, fwid, fh, 0, 1.0f, px, py, pw, ph, &count);
                if (fhov) { ui_modal_field(fx0, fyy, fwid, fh); g_hover_text = 1; }
                float tx0 = grepop_field_tx(fx0, 1), tx1 = fx1 - 6.0f * dpi;
                const char *root = g_grepop_root[0] == ':' ? "" : g_grepop_root;
                char cut[1100];
                float rw = font_text_width(&g_font, root);
                if (rw > tx1 - tx0) {
                    const char *p = root;
                    while (*p) {
                        p += utf8_next(p, 0);
                        snprintf(cut, sizeof(cut), "\xE2\x80\xA6%s", p);
                        rw = font_text_width(&g_font, cut);
                        if (rw <= tx1 - tx0) break;
                    }
                    root = cut;
                }
                float ty = fyy + (fh - lh) * 0.5f;
                if (root[0]) count += font_emit_text(&g_frame_arena, &g_font, root, tx0, ty, COL(th->text_dim), tx0, fyy, tx1 - tx0, fh);
                else         count += font_emit_text(&g_frame_arena, &g_font, tr(STR_GREP_ROOT_HINT), tx0, ty, COL(th->text_faint), tx0, fyy, tx1 - tx0, fh);
                if (fhov && tooltip_hover("grepop.root", fx0, fyy + fh + 4.0f * dpi, TT_BELOW))
                    tooltip_row("", tr(STR_GREP_TIP_ROOT));
            }
            // Entree sur un chemin qui n'est pas un dossier : lisere rouge, et l'infobulle le dit.
            if (g_grepop_root_bad) {
                Color bad = { 0.94f, 0.40f, 0.40f, 1.0f };
                float t = 1.0f;
                count += push_rect(&g_frame_arena, fx0, fyy, fwid, t, COL(bad), 0, px, py, pw, ph);
                count += push_rect(&g_frame_arena, fx0, fyy + fh - t, fwid, t, COL(bad), 0, px, py, pw, ph);
                count += push_rect(&g_frame_arena, fx0, fyy, t, fh, COL(bad), 0, px, py, pw, ph);
                count += push_rect(&g_frame_arena, fx1 - t, fyy, t, fh, COL(bad), 0, px, py, pw, ph);
                if (fhov && tooltip_hover("grepop.rootbad", fx0, fyy + fh + 4.0f * dpi, TT_BELOW))
                    tooltip_row("", tr(STR_GREP_ROOT_BAD));
            }
            // Le bouton : un dossier, comme le geste qu'il ouvre.
            int bhov = g_mouse_x >= (int)bx && g_mouse_x < (int)(bx + bsz) && g_mouse_y >= (int)fyy && g_mouse_y < (int)(fyy + bsz);
            if (bhov) count += push_rect(&g_frame_arena, bx, fyy, bsz, bsz, COL(th->hover), 4.0f * dpi, px, py, pw, ph);
            count += font_emit_icon_sized(&g_frame_arena, &g_font, ICON_BFOLDER, bx, fyy, bsz, bsz, 13.0f * dpi,
                                          COL(bhov ? th->text : th->text_dim), px, py, pw, ph);
            if (bhov) {
                g_hover_link = 1;
                if (tooltip_hover("grepop.browse", bx, fyy + bsz + 4.0f * dpi, TT_BELOW)) tooltip_row("", tr(STR_GREP_TIP_BROWSE));
                if (g_click || g_dblclick) { g_grepop_browse_req = 1; g_click = 0; g_dblclick = 0; g_dirty = 1; }
            }
        }
    }

    // ================= Liste | separateur | apercu =================
    float avail = footy - bodyy - splh;
    float minl = rowh * 2.0f + 8.0f * dpi, minp = pvlh * 3.0f + 8.0f * dpi;
    if (g_grepop_split_drag) {
        if (!g_lbtn_held) { g_grepop_split_drag = 0; settings_mark_dirty(); }
        else if (g_mouse_y > -10000) {   // position inconnue (souris sortie) : on garde la derniere
            g_grepop_split = ((float)g_mouse_y - bodyy - splh * 0.5f) / (avail > 1.0f ? avail : 1.0f);
            if (g_grepop_split < 0.15f) g_grepop_split = 0.15f;   // les bornes que relit settings_load
            if (g_grepop_split > 0.85f) g_grepop_split = 0.85f;
            g_dirty = 1;
        }
    }
    float listh = (float)(int)(avail * g_grepop_split);
    if (listh > avail - minp) listh = avail - minp;
    if (listh < minl) listh = minl;
    float listy = bodyy;
    g_grepop_list_y = listy; g_grepop_list_h = listh;

    // --- Les correspondances, a plat : la ligne, et a droite son fichier et son numero.
    float lx = px + 6.0f * dpi, lw = pw - 12.0f * dpi;
    float lpad = 3.0f * dpi;   // la premiere ligne ne colle pas au filet
    {   // Defilement : la selection venue du clavier est amenee a l'ecran. Barre (style CARTE) :
        // bornes, glisser, clic sur la piste -- avant les lignes, qui s'arretent a sa gouttiere
        // (elle ne recouvre donc rien, et peut etre dessinee tout de suite).
        if (g_grepop_reveal && g_grepop_sel >= 0) {
            g_grepop_reveal = 0;
            g_grepop_scroll = scroll_reveal(g_grepop_scroll, listh - lpad, (float)g_grepop_sel * rowh, rowh);
        }
        scroll_layout(&g_grepop_sv, &SCROLL_CARD, &g_grepop_scroll, lx, listy, lw, listh, (float)n * rowh + 2.0f * lpad);
        scroll_input(&g_grepop_sv, &SCROLL_CARD);
        count += scroll_draw(&g_frame_arena, th, &SCROLL_CARD, &g_grepop_sv, 1.0f, lx, listy, lw, listh, NULL);
        if (g_grepop_sv.has_bar) lw -= scroll_gutter(&SCROLL_CARD);
    }
    if (n == 0 && status == 0 && g_grepop_query[0]) {
        // Pourquoi c'est vide, dit au milieu de la liste -- une seule phrase, la vraie raison.
        int setn = grepop_set_count();
        const char *msg = setn == 0 ? tr(STR_GREP_NOFILES)
                        : (g_grepop_res.files_scanned == 0 && g_grepop_res.skip_mask > 0) ? tr(STR_GREP_MASK_NONE)
                        : setn > 0 ? tr(STR_GREP_NONE) : "";
        float mw = font_text_width(&g_font, msg);
        if (msg[0])
            count += font_emit_text(&g_frame_arena, &g_font, msg, lx + (lw - mw) * 0.5f, listy + 18.0f * dpi,
                                    COL(th->text_faint), lx, listy, lw, listh);
    }
    const Color sel_fg = { 1.0f, 1.0f, 1.0f, 1.0f };   // texte sur la barre de selection, pleine
    int first = (int)((g_grepop_scroll - lpad) / rowh); if (first < 0) first = 0;
    int nvis  = (int)(listh / rowh) + 2;
    // La colonne des fichiers a UNE largeur pour toutes les lignes visibles (celle du plus long
    // nom + numero) : les noms s'alignent, et le texte s'arrete partout au meme endroit, a bonne
    // distance -- pas contre le nom de chaque ligne.
    float right_w = 0.0f;
    for (int i = first; i < first + nvis && i < n; i++) {
        char lnum[16]; snprintf(lnum, sizeof(lnum), "%d", g_grepop_res.hits[i].line);
        float wv = font_text_width(&g_font, grepop_hit_name(i)) + font_text_width(&g_font, lnum) + 26.0f * dpi;
        if (wv > right_w) right_w = wv;
    }
    if (right_w > lw * 0.40f) right_w = lw * 0.40f;
    float textw = lw - right_w - 40.0f * dpi;   // ce qui reste a l'extrait, apres un vrai blanc
    for (int i = first; i < first + nvis && i < n; i++) {
        float ry = listy + lpad + (float)i * rowh - g_grepop_scroll;
        if (ry + rowh < listy || ry > listy + listh) continue;
        // Le texte se coupe a la ligne ET a la liste : une ligne a moitie visible en bas ne doit
        // pas deborder sur l'en-tete de l'apercu (le fond, lui, etait deja borne a la liste).
        float rcy = ry > listy ? ry : listy;
        float rch = (ry + rowh < listy + listh ? ry + rowh : listy + listh) - rcy;
        int hov = !scroll_is_dragging(&g_grepop_sv) && !g_grepop_split_drag &&
                  g_mouse_x >= (int)lx && g_mouse_x < (int)(lx + lw) &&
                  g_mouse_y >= (int)ry && g_mouse_y < (int)(ry + rowh) &&
                  g_mouse_y >= (int)listy && g_mouse_y < (int)(listy + listh);
        int sel = (i == g_grepop_sel);
        if (sel)   count += push_rect(&g_frame_arena, lx, ry, lw, rowh, COL(th->accent), 4.0f * dpi, lx, listy, lw, listh);
        else if (hov)
                   count += push_rect(&g_frame_arena, lx, ry, lw, rowh, COL(th->hover), 4.0f * dpi, lx, listy, lw, listh);

        const GrepHit *ht = &g_grepop_res.hits[i];
        float ty = ry + (rowh - lh) * 0.5f;
        // A droite : le nom du fichier, puis le numero de la ligne, attenue. Le texte de la
        // ligne prend tout le reste.
        char lnum[16]; snprintf(lnum, sizeof(lnum), "%d", ht->line);
        const char *nm = grepop_hit_name(i);
        float lnw = font_text_width(&g_font, lnum), nw = font_text_width(&g_font, nm);
        {   // Le PREMIER resultat d'un fichier le nomme en clair, les suivants s'attenuent : l'oeil
            // voit ou l'on change de fichier sans lire les noms.
            int repeat = i > 0 && g_grepop_res.hit_file[i] == g_grepop_res.hit_file[i - 1];
            Color ncol = sel ? sel_fg : repeat ? th->text_faint : th->text;
            Color lcol = sel ? sel_fg : repeat ? th->text_faint : th->text_dim;
            float rx1 = lx + lw - 10.0f * dpi, rx0 = lx + lw - right_w;
            count += font_emit_text(&g_frame_arena, &g_font, lnum, rx1 - lnw, ty, COL(lcol), rx0, rcy, rx1 - rx0, rch);
            float nx1 = rx1 - lnw - 6.0f * dpi, nx = nx1 - nw; if (nx < rx0) nx = rx0;
            count += font_emit_text(&g_frame_arena, &g_font, nm, nx, ty, COL(ncol), rx0, rcy, nx1 - rx0, rch);
        }
        // L'extrait : blancs de tete retires (la plage suit), tabulations rendues par un espace --
        // un octet pour un octet, la plage reste juste.
        char ex[GREP_EXCERPT]; int lo = ht->lo, hi = ht->hi;
        {   int s = 0;
            while (ht->text[s] == ' ' || ht->text[s] == '\t') s++;
            if (s > lo) s = lo;
            int k = 0;
            for (const char *q = ht->text + s; *q && k < GREP_EXCERPT - 1; q++) ex[k++] = (*q == '\t') ? ' ' : *q;
            ex[k] = 0;
            lo -= s; hi -= s; if (hi > k) hi = k; if (lo > hi) lo = hi; if (lo < 0) lo = 0;
        }
        // La correspondance doit rester VISIBLE meme loin dans la ligne. Si elle sortirait de la
        // colonne -- et seulement alors : une ligne qui tient se lit depuis son debut --, on
        // decale le debut, caractere par caractere, jusqu'a ce qu'elle tombe dans le premier tiers.
        int start = 0;
        {   float wlo = mono_prefix_width(ex, lo), whi = mono_prefix_width(ex, hi);
            if (whi > textw - 40.0f * dpi) {
                float target = wlo - textw * 0.3f, acc = 0.0f;
                int k = 0;
                while (k < lo) {
                    int nx = utf8_next(ex, k);
                    char ch[8]; int cl = nx - k; if (cl > 7) cl = 7;
                    memcpy(ch, ex + k, (size_t)cl); ch[cl] = 0;
                    acc += font_text_width_mono(&g_font, ch);
                    if (acc > target) break;
                    k = nx;
                }
                start = k;
            }
        }
        float tx0 = lx + 8.0f * dpi;
        float ellw = 0.0f;
        if (start > 0 || ht->cut_left) {   // l'extrait lui-meme peut deja commencer en milieu de ligne
            const char *ell = "\xE2\x80\xA6";
            ellw = font_text_width_mono(&g_font, ell) + 2.0f * dpi;
            count += font_emit_text_mono(&g_frame_arena, &g_font, ell, tx0, ty, COL(sel ? sel_fg : th->text_faint), lx, rcy, textw, rch);
        }
        // Trop long : coupe sur un caractere entier, et "..." le dit -- une ligne ne s'arrete pas
        // net au bord comme si elle finissait la.
        char shown[GREP_EXCERPT];
        snprintf(shown, sizeof(shown), "%s", ex + start);
        const char *ell = "\xE2\x80\xA6";
        float fitw = textw - 8.0f * dpi - ellw, cutw = 0.0f;
        int cut = -1;
        if (font_text_width_mono(&g_font, shown) > fitw) {
            float room = fitw - font_text_width_mono(&g_font, ell), acc = 0.0f;
            int k = 0;
            while (shown[k]) {
                int nx = utf8_next(shown, k);
                char ch[8]; int cl = nx - k; if (cl > 7) cl = 7;
                memcpy(ch, shown + k, (size_t)cl); ch[cl] = 0;
                float cw2 = font_text_width_mono(&g_font, ch);
                if (acc + cw2 > room) break;
                acc += cw2; k = nx;
            }
            cut = k; cutw = acc; shown[k] = 0;
        }
        HlRange hr = { lo - start, hi - start };
        count += emit_hl_mono(shown, tx0 + ellw, ty, ry + 3.0f * dpi, rowh - 6.0f * dpi, sel ? sel_fg : th->text,
                              &hr, 1, lx, rcy, textw, rch);
        if (cut >= 0)
            count += font_emit_text_mono(&g_frame_arena, &g_font, ell, tx0 + ellw + cutw, ty,
                                         COL(sel ? sel_fg : th->text_faint), lx, rcy, textw, rch);

        if (hov) g_hover_link = 1;
        if (hov && (g_click || g_dblclick)) {
            g_grepop_sel = i; g_dirty = 1;
            int act = g_dblclick; g_click = 0; g_dblclick = 0;
            if (act) { grepop_activate(i); return count; }
        }
    }

    // --- Le separateur : un filet qu'on saisit pour donner plus de place a l'un ou a l'autre.
    float spy = listy + listh;
    {   g_grepop_split_x0 = px; g_grepop_split_x1 = px + pw; g_grepop_split_y0 = spy; g_grepop_split_y1 = spy + splh;
        int shov = g_mouse_x >= (int)px && g_mouse_x < (int)(px + pw) &&
                   g_mouse_y >= (int)spy && g_mouse_y < (int)(spy + splh);
        Color lc = th->separator;
        if (shov || g_grepop_split_drag) { lc = th->accent; lc.a = 0.7f; }
        count += push_rect(&g_frame_arena, px + 1.0f, (float)(int)(spy + splh * 0.5f), pw - 2.0f, 1.0f, COL(lc), 0, px, py, pw, ph);
        if (shov && g_click) { g_grepop_split_drag = 1; g_click = 0; g_dblclick = 0; }
    }

    // --- L'apercu : le fichier ENTIER de la ligne choisie, numeros en marge, correspondances
    //     surlignees, la ligne visee sous une bande discrete. Il s'ouvre cale sur elle, puis se
    //     parcourt a la molette ; changer de ligne le recale.
    // Son en-tete : le nom du fichier, puis son dossier, attenue -- ce qu'on lit dessous.
    float pvhh = lh + 10.0f * dpi;
    if (g_grepop_sel >= 0 && g_grepop_sel < n) {
        const char *nm = grepop_hit_name(g_grepop_sel);
        char rel[1024]; grepop_hit_reldir(g_grepop_sel, rel, sizeof(rel));
        float hty = spy + splh + (pvhh - lh) * 0.5f - 2.0f * dpi, nw = font_text_width(&g_font, nm);
        count += font_emit_text(&g_frame_arena, &g_font, nm, inx + 2.0f * dpi, hty, COL(th->text), inx, spy, inw, pvhh + splh);
        if (rel[0])
            count += font_emit_text(&g_frame_arena, &g_font, rel, inx + 2.0f * dpi + nw + 10.0f * dpi, hty, COL(th->text_faint),
                                    inx, spy, inw, pvhh + splh);
    }
    float pvy = spy + splh + pvhh, pvx = px + 1.0f, pvw = pw - 2.0f, pvh = footy - pvy;
    g_grepop_pv_y = pvy; g_grepop_pv_h = pvh;
    // Fond d'editeur (cf. gbg / pvbg en tete) : clair, a mi-chemin entre la carte et un volet.
    count += push_rect(&g_frame_arena, pvx, pvy, pvw, pvh, COL(pvbg), 0, px, py, pw, ph);
    if (g_grepop_sel >= 0 && g_grepop_sel < n && grepop_preview_load(g_grepop_sel)) {
        const GrepHit *ht = &g_grepop_res.hits[g_grepop_sel];
        int nl = grepop_preview_nlines();
        float ctop = 4.0f * dpi;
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
                float ly = ctop + (float)(fm->line - 1) * pvlh;
                if (ly < g_grepop_pv_scroll || ly + pvlh > g_grepop_pv_scroll + pvh) {
                    g_grepop_pv_scroll = ly - (pvh - pvlh) * 0.5f;
                    if (g_grepop_pv_scroll < 0.0f) g_grepop_pv_scroll = 0.0f;
                }
                g_dirty = 1;
            }
        }
        g_grepop_pf_go = 0;
        char numbuf[16]; snprintf(numbuf, sizeof(numbuf), "%d", nl);
        float gut = font_text_width(&g_font, numbuf) + 22.0f * dpi;
        // DEUX AXES. La barre horizontale court sous le TEXTE seulement : la marge des numeros ne
        // defile pas. Chaque barre prend sa gouttiere a l'autre -- on pose la verticale, puis
        // l'horizontale sur la largeur qui reste ; si celle-ci apparait, la verticale se refait
        // sur la hauteur qui reste (et l'horizontale avec, si la verticale apparait a son tour).
        // La largeur du contenu : la plus longue ligne du fichier en caracteres (calculee au
        // chargement) fois la chasse ; un caractere que la face fixe n'a pas prend son glyphe de
        // texte, d'une autre largeur -- les lignes VUES, mesurees, completent l'estimation.
        if (grepop_preview_gen() != g_grepop_pv_wgen) { g_grepop_pv_wgen = grepop_preview_gen(); g_grepop_pv_wseen = 0.0f; }
        float adv = font_text_width_mono(&g_font, "0");
        float hcontent = (float)grepop_preview_maxcols() * adv;
        if (g_grepop_pv_wseen > hcontent) hcontent = g_grepop_pv_wseen;
        hcontent += 24.0f * dpi;   // de l'air apres le dernier caractere (et le "..." d'une ligne coupee)
        float vh = pvh, cw = pvw, tx = 0.0f, tw = 0.0f;
        for (int pass = 0; pass < 2; pass++) {
            scroll_layout(&g_grepop_pv_sv, &SCROLL_CARD, &g_grepop_pv_scroll, pvx, pvy, pvw, vh, (float)nl * pvlh + 2.0f * ctop);
            cw = pvw - (g_grepop_pv_sv.has_bar ? scroll_gutter(&SCROLL_CARD) : 0.0f);
            tx = pvx + gut + 10.0f * dpi; tw = pvx + cw - tx - 4.0f * dpi;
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
                        float endx = mono_prefix_width(rb, rn) + 24.0f * dpi - tw;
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
                        g_grepop_pv_hscroll = x1 - x0 > tw * 0.75f ? x0 - 8.0f * dpi : x0 - tw * 0.25f;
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
        count += scroll_draw(&g_frame_arena, th, &SCROLL_CARD, &g_grepop_pv_sv, 1.0f, pvx, pvy, pvw, pvh, NULL);
        count += scroll_draw(&g_frame_arena, th, &SCROLL_CARD, &g_grepop_pv_hsv, 1.0f, pvx, pvy, pvw, pvh, NULL);
        // La marge des numeros se separe du texte par un filet : c'est ce qui fait lire les
        // numeros comme des reperes et non comme le debut de chaque ligne.
        count += push_rect(&g_frame_arena, pvx + gut, pvy, 1.0f, pvh, COL(th->separator), 0, pvx, pvy, pvw, pvh);
        float txs = tx - g_grepop_pv_hscroll;   // origine du TEXTE, decalee ; le clip reste [tx, tx + tw)
        // La barre de recherche, en haut a droite du texte : loupe, champ, compte, precedente,
        // suivante, fermer.
        float fbh = lh + 12.0f * dpi, fbw = 420.0f * dpi, fbx = 0.0f, fby = pvy + 6.0f * dpi;
        float fbs = fbh - 8.0f * dpi, fcx = 0.0f, ffx = 0.0f, ffw = 0.0f;
        int over_pf = 0;
        if (g_grepop_pf_open) {
            if (fbw > cw - 16.0f * dpi) fbw = cw - 16.0f * dpi;
            fbx = pvx + cw - fbw - 8.0f * dpi;
            fcx = fbx + fbw - 4.0f * dpi - 3.0f * fbs;      // les trois boutons
            ffx = fbx + 28.0f * dpi; ffw = fcx - 70.0f * dpi - ffx;
            over_pf = g_mouse_x >= (int)fbx && g_mouse_x < (int)(fbx + fbw) &&
                      g_mouse_y >= (int)fby && g_mouse_y < (int)(fby + fbh);
            if (over_pf && (g_click || g_dblclick)) {
                if (g_mouse_x >= (int)ffx && g_mouse_x < (int)(ffx + ffw)) {
                    g_grepop_focus = 3;
                    float relx = (float)g_mouse_x - grepop_field_tx(ffx, 0);
                    if (g_dblclick) ef_click_word(&g_grepop_pf_ef, &g_font, g_grepop_pf_q, relx);
                    else            ef_click(&g_grepop_pf_ef, &g_font, g_grepop_pf_q, relx);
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
                float hr = (float)smy - pvy - ctop + g_grepop_pv_scroll;
                if (hr >= 0.0f && (int)(hr / pvlh) < nl) hov_line = (int)(hr / pvlh) + 1;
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
                count += push_rect(&g_frame_arena, pvx, y, cw, pvlh, COL(mc), 0, pvx, pvy, cw, vh);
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
                        count += push_rect(&g_frame_arena, x0, y, x1 - x0, pvlh, COL(oc), 0, tx, pvy, tw, vh);
                }
            }
            if (has_sel && line >= sl0 && line <= sl1) {
                int a = line == sl0 ? sc0 : 0, b = line == sl1 ? sc1 : ln;
                if (a > ln) a = ln;
                if (b > ln) b = ln;
                float x0 = txs + mono_prefix_width(lbuf, a), x1 = txs + mono_prefix_width(lbuf, b);
                if (line < sl1) x1 += 6.0f * dpi;   // la fin de ligne fait partie de la selection
                if (x1 > x0)
                    count += push_rect(&g_frame_arena, x0, y, x1 - x0, pvlh, COL(selc), 0, tx, pvy, tw, vh);
            }
            snprintf(numbuf, sizeof(numbuf), "%d", line);
            float nw = font_text_width(&g_font, numbuf);
            count += font_emit_text(&g_frame_arena, &g_font, numbuf, pvx + gut - nw - 10.0f * dpi, y + (pvlh - lh) * 0.5f,
                                    COL(line == ht->line ? th->text_dim : th->text_faint), pvx, pvy, pvw, vh);
            HlRange rr[16]; int nr = 0;
            if (ln > 0 && g_grepop_needle.len > 0) {
                GrepStats st;
                int kh = grep_buffer(lbuf, (size_t)ln, &g_grepop_needle, lhit, 16, &st);
                for (int m = 0; m < kh; m++) {
                    int lo = lhit[m].base + lhit[m].lo, hi = lhit[m].base + lhit[m].hi;   // dans la ligne
                    if (nr > 0 && lo < rr[nr - 1].hi) continue;
                    rr[nr].lo = lo; rr[nr].hi = hi; nr++;
                }
            }
            count += emit_hl_mono(lbuf, txs, y + (pvlh - lh) * 0.5f, y + 1.0f * dpi, pvlh - 2.0f * dpi, th->text,
                                  rr, nr, tx, pvy, tw, vh);
            // Ligne plus longue que ce que l'apercu en garde : on le DIT, plutot que de laisser
            // croire que le fichier s'arrete la.
            if (ln > 0 && grepop_preview_line_cut(line))
                count += font_emit_text(&g_frame_arena, &g_font, "\xE2\x80\xA6", txs + tlw + 4.0f * dpi, y + (pvlh - lh) * 0.5f,
                                        COL(th->text_faint), tx, pvy, tw, vh);
        }
        if (g_grepop_pf_open) {
            count += push_card(&g_frame_arena, th, &CARD_POPUP, fbx, fby, fbw, fbh, gbg, 1.0f, pvx, pvy, pvw, pvh);
            count += font_emit_icon_sized(&g_frame_arena, &g_font, ICON_M_SEARCH, fbx + 6.0f * dpi, fby, 20.0f * dpi, fbh,
                                          13.0f * dpi, COL(th->text_dim), fbx, fby, fbw, fbh);
            count += grepop_field(th, &g_grepop_pf_ef, g_grepop_pf_q, "", g_grepop_focus == 3, 0,
                                  ffx, fby, ffw, fbh, ffx + ffw, fbx, fby, fbw, fbh);
            if (g_grepop_pf_q[0]) {   // "3/12" ; rien trouve : en rouge, comme un champ en erreur
                char cnt[32];
                if (g_grepop_pf_cur >= 0) snprintf(cnt, sizeof(cnt), "%d/%d", g_grepop_pf_cur + 1, g_grepop_pf_total);
                else                      snprintf(cnt, sizeof(cnt), "%d", g_grepop_pf_total);
                Color cc = g_grepop_pf_total ? th->text_faint : (Color){ 0.94f, 0.40f, 0.40f, 1.0f };
                float cwid = font_text_width(&g_font, cnt);
                count += font_emit_text(&g_frame_arena, &g_font, cnt, fcx - 8.0f * dpi - cwid, fby + (fbh - lh) * 0.5f,
                                        COL(cc), fbx, fby, fbw, fbh);
            }
            const unsigned ic3[3] = { ICON_CHEVRON_UP, ICON_CHEVRON_DOWN, ICON_CLOSE };
            for (int b = 0; b < 3; b++) {
                float bx = fcx + (float)b * fbs, by = fby + 4.0f * dpi;
                int en = b == 2 || g_grepop_pf_n > 0;
                int bh2 = en && g_mouse_x >= (int)bx && g_mouse_x < (int)(bx + fbs) && g_mouse_y >= (int)by && g_mouse_y < (int)(by + fbs);
                if (bh2) { count += push_rect(&g_frame_arena, bx, by, fbs, fbs, COL(th->hover), 4.0f * dpi, fbx, fby, fbw, fbh); g_hover_link = 1; }
                count += font_emit_icon_sized(&g_frame_arena, &g_font, ic3[b], bx, by, fbs, fbs, (b == 2 ? 9.0f : 10.0f) * dpi,
                                              COL(!en ? th->text_faint : bh2 ? th->text : th->text_dim), fbx, fby, fbw, fbh);
            }
        }
    } else {
        g_grepop_pv_sel = -1;
    }

    // ================= Le pied : ce que la passe a ecarte ; a droite, le geste qui emporte les
    //                   fichiers trouves =================
    {   float fty = footy + (footh - lh) * 0.5f;
        float fr = px + pw - pad;
        if (n > 0) {
            char key[64]; snprintf(key, sizeof(key), "%s+%s", tr(STR_KEY_CTRL), tr(STR_KEY_ENTER));
            const char *lbl = tr(STR_GREP_TO_COL);
            float lw2 = font_text_width(&g_font, lbl), kw = font_text_width(&g_font, key);
            float bw = lw2 + kw + 30.0f * dpi, bh = footh - 10.0f * dpi, bx = fr - bw, by = footy + 5.0f * dpi;
            int bhov = g_mouse_x >= (int)bx && g_mouse_x < (int)(bx + bw) && g_mouse_y >= (int)by && g_mouse_y < (int)(by + bh);
            if (bhov) count += push_rect(&g_frame_arena, bx, by, bw, bh, COL(th->hover), 4.0f * dpi, px, py, pw, ph);
            count += font_emit_text(&g_frame_arena, &g_font, lbl, bx + 10.0f * dpi, fty, COL(bhov ? th->text : th->text_dim), px, py, pw, ph);
            count += font_emit_text(&g_frame_arena, &g_font, key, bx + bw - 10.0f * dpi - kw, fty, COL(th->text_faint), px, py, pw, ph);
            if (bhov) {
                g_hover_link = 1;
                if (g_click || g_dblclick) { g_grepop_tocol_req = 1; g_click = 0; g_dblclick = 0; }
            }
            fr = bx - 14.0f * dpi;
        }
        // Ce que la passe a ecarte : dit, pas subi. Attenue, de la gauche jusqu'au bouton.
        if (status == 0 && g_grepop_query[0]) {
            char msg[256] = ""; int w0 = 0;
            if (g_grepop_res.skip_bin || g_grepop_res.skip_size) {
                int w1 = snprintf(msg, sizeof(msg), tr(STR_GREP_SKIPPED), g_grepop_res.skip_bin, g_grepop_res.skip_size);
                if (w1 > 0) w0 = w1;
            }
            if (g_grepop_res.skip_index > 0 && w0 < (int)sizeof(msg)) {
                int w1 = snprintf(msg + w0, sizeof(msg) - (size_t)w0, "%s", w0 ? " \xC2\xB7 " : "");
                if (w1 > 0) w0 += w1;
                if (w0 < (int)sizeof(msg))
                    snprintf(msg + w0, sizeof(msg) - (size_t)w0, tr(STR_GREP_SKIPPED_INDEX), g_grepop_res.skip_index);
            }
            if (msg[0])
                count += font_emit_text(&g_frame_arena, &g_font, msg, inx + 2.0f * dpi, fty, COL(th->text_faint),
                                        inx, footy, fr - inx, footh);
        }
    }

    // --- La liste d'un filtre, deroulee sous son bouton, par-dessus tout le reste : un en-tete
    //     qui dit ce que veut dire une case cochee, puis une case par choix. Cocher ne la referme
    //     pas -- on en coche plusieurs d'affilee. Sa largeur suit le plus long libelle.
    if (g_grepop_pick_open >= 0) {
        g_mouse_x = saved_mx; g_mouse_y = saved_my;   // la souris lui est rendue (cf. en tete)
        int fam = g_grepop_pick_open, nfam = g_grepop_pick_n[fam];
        const char *hdr = tr(fam == GREPOP_DIRS ? STR_GREP_TIP_EXCLUDE : STR_GREP_TIP_TYPES);
        float rowh2 = lh + 10.0f * dpi, hdrh2 = lh + 10.0f * dpi, padl = 6.0f * dpi;
        float cbsz = UI_SWITCH_KNOB * dpi, inset = 12.0f * dpi;   // le pouce des interrupteurs des Options
        float need = 0.0f;
        for (int i = 0; i < nfam; i++) {
            float tw = cbsz + 10.0f * dpi + font_text_width(&g_font, grepop_pick_label(fam, i));
            if (tw > need) need = tw;
        }
        {   float tw = font_text_width(&g_font, hdr); if (tw > need) need = tw; }
        float lw2 = need + 2.0f * inset + 14.0f * dpi;
        if (lw2 < g_grepop_pick_bw[fam]) lw2 = g_grepop_pick_bw[fam];
        float lh2 = 2.0f * padl + hdrh2 + (float)nfam * rowh2;
        float lx2 = g_grepop_pick_bx[fam] + g_grepop_pick_bw[fam] - lw2;
        float ly2 = g_grepop_pick_by[fam] + g_grepop_pick_bh[fam] + 4.0f * dpi;
        if (lx2 < px + pad) lx2 = px + pad;
        g_grepop_pick_lx = lx2; g_grepop_pick_ly = ly2; g_grepop_pick_lw = lw2; g_grepop_pick_lh = lh2;

        count += push_card(&g_frame_arena, th, &CARD_POPUP, lx2, ly2, lw2, lh2, th->menu_bg, 1.0f,
                           0, 0, (float)w, (float)h);

        float y = ly2 + padl;
        count += font_emit_text(&g_frame_arena, &g_font, hdr, lx2 + inset, y + (hdrh2 - lh) * 0.5f + 2.0f * dpi,
                                COL(th->text_faint), lx2, ly2, lw2, lh2);
        y += hdrh2;
        for (int i = 0; i < nfam; i++) {
            const GrepChoice *e = &g_grepop_pick_tab[fam][i];
            int on   = (int)((g_grepop_pick[fam] >> i) & 1u);
            int rhov = excl_hover && g_mouse_x >= (int)(lx2 + padl) && g_mouse_x < (int)(lx2 + lw2 - padl) &&
                       g_mouse_y >= (int)y && g_mouse_y < (int)(y + rowh2);
            if (rhov)
                count += push_rect(&g_frame_arena, lx2 + padl, y, lw2 - 2.0f * padl, rowh2, COL(th->hover),
                                   4.0f * dpi, lx2, ly2, lw2, lh2);
            switch_box(&g_frame_arena, th, lx2 + inset, y + (rowh2 - cbsz) * 0.5f, cbsz, on, rhov, th->menu_bg, 1.0f,
                       lx2, ly2, lw2, lh2, &count);
            count += font_emit_text(&g_frame_arena, &g_font, grepop_pick_label(fam, i), lx2 + inset + cbsz + 10.0f * dpi,
                                    y + (rowh2 - lh) * 0.5f, COL(on ? th->text : th->text_dim), lx2, ly2, lw2, lh2);
            if (rhov) {
                g_hover_link = 1;
                // Un type se lit par ses extensions : l'infobulle les donne, le libelle reste
                // court. Elle se pose SOUS la liste, jamais sur les choix qu'on est en train de lire.
                if (e->label_id && e->pattern && tooltip_hover(e->pattern, lx2, ly2 + lh2 + 4.0f * dpi, TT_BELOW))
                    tooltip_row("", e->pattern);
            }
            if (rhov && excl_click) {
                grepop_pick_toggle(fam, i);
                settings_mark_dirty();
                excl_click = 0; g_dirty = 1;
            }
            y += rowh2;
        }
    }
    // --- L'historique, deroule sous la phrase. Vide, il le dit (une ligne inerte).
    if (g_grepop_hist_open) {
        g_mouse_x = saved_mx; g_mouse_y = saved_my;
        int nh = g_grepop_hist_n > 0 ? g_grepop_hist_n : 1;
        int r = droplist(&g_frame_arena, &g_font, th, &g_grepop_hist_dl, inx, fy + 4.0f * dpi, ox - inx, fieldh - 8.0f * dpi,
                         nh, grepop_hist_label, NULL, g_grepop_hist_n > 0 ? g_grepop_hist_cur : -1, 1.0f,
                         (float)w, (float)h, &count);
        if (r >= 0) { if (g_grepop_hist_n > 0) grepop_hist_pick(r); else grepop_hist_toggle(); g_dirty = 1; }
        else if (r == DROP_CLOSE) grepop_hist_toggle();
    }
    return count;
}
