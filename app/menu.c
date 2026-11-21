// app/menu.c — menu contextuel : construction (arbre MNode -> liste aplatie), rendu,
// hit-test, verbes du shell Windows. Extrait de main.c. Code deplace VERBATIM ; voir menu.h.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "zipops.h"   // zipops_item : "Compresser en zip" hors des archives
#include "zipfmt.h"   // zip_archive_stem : "Extraire vers <nom>"
#include "foldercmp.h" // menus de la vue de comparaison de dossiers
#include "menu.h"
#include "inspector.h"   // inspector_is_open (etat de la case "Inspecteur")
#include "tfpop.h"       // tfilter_rebuild (bascule caches/systeme -> revoir la visibilite)
#include "widgets.h"     // push_checkbox (cases a cocher du menu)
#include "settings.h"    // settings_mark_dirty (les bascules ecrivent des reglages persistes)
#include "app.h"
#include "ui_state.h"
#include "scan.h"       // sort_current_view (items "Trier par" du menu de fond)
#include "labelcolor.h"  // sous-menu "Couleur" du menu d'element
#include "collections.h" // sous-menu "Collections" du menu d'element
#include "commands.h"   // raccourci EFFECTIF des entrees "Monter"/"Descendre"
static void menu_bg_sync_radios(void);   // defini pres de menu_open_for_bg
static void restore_arrow_cursor(void);  // defini pres des sous-menus statiques

// Modeles "Nouveau" du menu ouvert : offset de commande shell de chaque entree, pour que
// menu_action puisse invoquer celle choisie (action ACT_NEWFROM_BASE + index).
int  g_shellnew_cmd[SHELLNEW_CAP];
char g_shellnew_ext[SHELLNEW_CAP][32];
char g_shellnew_label[SHELLNEW_CAP][128];
int  g_shellnew_n = 0;
#include "ui.h"
#include "font.h"
#include "theme.h"
#include "i18n.h"
#include "shellmenu.h"
#include "icons.h"
#include "places.h"
#include "binview.h"     // BIN_PATH : la corbeille a son propre menu
#include "tree.h"        // group_set_mode : "Regrouper par"

// =============================== § Menu : rendu ===============================
static float panel_height(const MenuItem *items, int count) {
    float hgt = MENU_PAD_V * 2.0f;
    for (int i = 0; i < count; i++) { hgt += MENU_ITEM_H; if (items[i].sep_after) hgt += MENU_SEP_H; }
    return hgt;
}
// Y du bord HAUT de l'item `idx` (AVANT defilement) dans un menu place a `panel_y`.
static float panel_item_top(const MenuItem *items, int idx, float panel_y) {
    float y = panel_y + MENU_PAD_V;
    for (int i = 0; i < idx; i++) { y += MENU_ITEM_H; if (items[i].sep_after) y += MENU_SEP_H; }
    return y;
}
// Hauteur de l'en-tete de recherche (0 si le menu n'est pas une palette de commandes).
static float menu_search_h(void)     { return g_menu_searchable ? MENU_SEARCH_H : 0.0f; }
// Hauteur totale du menu = en-tete de recherche + items.
static float menu_height(void)       { return menu_search_h() + panel_height(g_menu_items, g_menu_count); }
// Les items demarrent SOUS l'en-tete de recherche.
static float menu_item_top(int index){ return panel_item_top(g_menu_items, index, g_menu_y + menu_search_h()); }

// Bande de la fenetre reellement VISIBLE a l'ecran, en coordonnees client. Le menu est dessine
// DANS notre fenetre : il ne peut pas en deborder. Mais si la fenetre
// deborde de l'ecran -- typiquement posee en bas --, la zone client "existe" hors ecran et le
// menu s'y retrouvait coupe. D'ou le recoupement fenetre x zone de travail de l'ecran.
static void menu_visible_band(int h, float *top, float *bot) {
    *top = 0.0f; *bot = (float)h;
    RECT wr;
    HMONITOR hm = MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi; mi.cbSize = sizeof(mi);
    POINT org = { 0, 0 };
    if (!GetWindowRect(g_hwnd, &wr) || !GetMonitorInfo(hm, &mi) || !ClientToScreen(g_hwnd, &org)) return;
    float top_c = (float)(mi.rcWork.top    - org.y);
    float bot_c = (float)(mi.rcWork.bottom - org.y);
    if (top_c > *top) *top = top_c;
    if (bot_c < *bot) *bot = bot_c;
    if (*bot - *top < 80.0f) { *top = 0.0f; *bot = (float)h; }   // garde-fou (fenetre minuscule)
}

// Calcule la hauteur VISIBLE du menu et borne le scroll. L'en-tete de recherche est FIXE
// (collant) ; seuls les items defilent. Ecrit g_menu_view_h ; renvoie 1 s'il faut une barre.
ScrollView g_menu_sv;
static int s_menu_reveal = 0;   // la ligne courante a bouge au clavier : la ramener en vue

static int menu_viewport(int h) {
    float sh = menu_search_h();
    float items_content = panel_height(g_menu_items, g_menu_count);
    float vtop, vbot; menu_visible_band(h, &vtop, &vbot);
    float avail = vbot - 8.0f - g_menu_y;           // du sommet du menu au bas VISIBLE
    if (avail < 60.0f) avail = 60.0f;
    float items_avail = avail - sh; if (items_avail < 24.0f) items_avail = 24.0f;
    float items_view = items_content < items_avail ? items_content : items_avail;
    float maxsc = items_content - items_view; if (maxsc < 0.0f) maxsc = 0.0f;
    if (g_menu_scroll < 0.0f)  g_menu_scroll = 0.0f;
    if (g_menu_scroll > maxsc) g_menu_scroll = maxsc;
    g_menu_view_h = sh + items_view;
    return items_content > items_view + 0.5f;
}

// Ajuste la LARGEUR du menu au libelle le plus long (jamais coupe), bornee a la fenetre.
static void menu_compute_width(int w) {
    float mw = 140.0f * g_dpi_scale;
    // Palette de commandes : largeur mini genereuse, calee sur l'allure aeree (~330 px).
    if (g_menu_searchable) mw = 360.0f * g_dpi_scale;
    for (int i = 0; i < g_menu_count; i++) {
        const MenuItem *mi = &g_menu_items[i];
        float need = MENU_LABEL_X + (float)mi->depth * MENU_INDENT
                   + font_text_width(&g_menu_font, mi->label) + MENU_RIGHT_PAD;
        if (mi->submenu) need += 18.0f;
        if (mi->shortcut && mi->shortcut[0]) {
            // Les '\t' separent des raccourcis alternatifs : chacun garde son propre ecart.
            float sw = 0.0f;
            const char *s = mi->shortcut;
            char part[64];
            while (*s) {
                const char *t = strchr(s, '\t');
                int ln = t ? (int)(t - s) : (int)strlen(s);
                if (ln > (int)sizeof(part) - 1) ln = (int)sizeof(part) - 1;
                memcpy(part, s, (size_t)ln); part[ln] = 0;
                sw += font_text_width(&g_menu_font, part) + MENU_SC_GAP;
                if (!t) break;
                s = t + 1;
            }
            // Le libelle a deja MENU_RIGHT_PAD ; on complete jusqu'a l'ecart minimal voulu.
            need += sw + MENU_SC_PAD + (MENU_SC_MINGAP - MENU_RIGHT_PAD);
        }
        if (need > mw) mw = need;
    }
    float maxw = (float)w - 16.0f;
    if (mw > maxw) mw = maxw;
    g_menu_w = mw;
}

// Largeur de la BANDE ajoutee a droite quand une barre de defilement est necessaire (0 sinon).
// g_menu_w reste la largeur du CONTENU ; la carte fait g_menu_w + cette bande.
static float menu_bar_band(int h) { return menu_viewport(h) ? MENU_SBAR_BAND : 0.0f; }

// Index de l'item du menu sous la souris (tient compte de l'en-tete fixe + defilement),
// ou -1 (souris hors items : en-tete de recherche, bande de la barre, ou en dehors).
int menu_hit(int h) {
    menu_viewport(h);   // rafraichit g_menu_view_h / borne le scroll
    float sh = menu_search_h();
    // Les items occupent la largeur du CONTENU (g_menu_w) ; la barre est au-dela, dans la bande.
    if (g_mouse_x < g_menu_x || g_mouse_x >= g_menu_x + g_menu_w) return -1;
    if (g_mouse_y < g_menu_y + sh || g_mouse_y >= g_menu_y + g_menu_view_h) return -1;   // hors zone items
    for (int i = 0; i < g_menu_count; i++) {
        float top = panel_item_top(g_menu_items, i, g_menu_y + sh) - g_menu_scroll;
        if (g_mouse_y >= top && g_mouse_y < top + MENU_ITEM_H) return i;
    }
    return -1;
}

// 1 si la souris est sur la croix de fermeture du champ de recherche.
int menu_x_hit(void) {
    if (!g_menu_searchable) return 0;
    RECT rc; GetClientRect(g_hwnd, &rc);
    float cardw = g_menu_w + menu_bar_band(rc.bottom - rc.top);   // croix alignee sur le bord carte
    float xbtn = g_menu_x + cardw - MENU_X_X;
    return (g_mouse_x >= xbtn - 10.0f * g_dpi_scale && g_mouse_x <= xbtn + 10.0f * g_dpi_scale &&
            g_mouse_y >= g_menu_y && g_mouse_y < g_menu_y + MENU_SEARCH_H);
}

// Dessine le menu contextuel : carte + ombre + items (icone indentee, libelle, pastille de
// raccourci, fleche de sous-menu, separateurs, survol) + barre de defilement si besoin.
// Texte rendu avec g_menu_font (police plus petite) -> dessine dans une passe dediee.
int draw_context_menu(const Theme *th, int w, int h) {
    int cnt = 0;
    const float ds = g_dpi_scale;   // echelle de l'ecran (les macros MENU_* la portent deja)
    int hs = menu_viewport(h);
    // mw = largeur du CONTENU ; la CARTE s'elargit d'une bande a droite quand une barre apparait
    // (le contenu ne bouge pas, la barre vit dans la bande, separee par un espace).
    float mx = g_menu_x, my = g_menu_y, mw = g_menu_w, vh = g_menu_view_h;
    float band = hs ? MENU_SBAR_BAND : 0.0f;
    float mwc = mw + band;                 // largeur totale de la carte
    float fw = (float)w, fh = (float)h;

    cnt += push_card(&g_frame_arena, th, &CARD_MENU, mx, my, mwc, vh, th->menu_bg, 1.0f, 0, 0, fw, fh);

    float sh = menu_search_h();

    // En-tete de recherche (collant) : loupe + texte/placeholder + curseur + croix + separateur.
    if (sh > 0.0f) {
        // Fond du champ de recherche : th->base, que le theme documente comme "fond du champ
        // d'edition". C'etait un BLANC EN DUR, pense pour le seul theme clair (#FFFFFF contre
        // le #F8F8F8 des items) -- donc une bande blanche en haut d'un menu sombre.
        // En clair, base vaut justement #F8F8F8 : le champ se fond dans la carte, comme il le
        // fait deja dans la palette de commandes, "Aller a" et les options. En sombre, base est
        // plus foncee que le fond du menu, ce qui donne un champ en creux.
        // Coins hauts arrondis pour epouser la carte, coins bas droits (le separateur suit).
        float rtop = MENU_RADIUS - 1.0f;
        cnt += push_rect4(&g_frame_arena, mx + 1, my + 1, mwc - 2, sh - 1,
                          COL(th->base), rtop, rtop, 0, 0, mx, my, mwc, sh);
        float icx = mx + 12.0f * ds;
        cnt += font_emit_icon_sized(&g_frame_arena, &g_menu_font, ICON_M_SEARCH,
                    icx, my, 16.0f * ds, sh, 13.0f * ds, COL(th->text_dim), mx, my, mwc, sh);
        float tx  = icx + 22.0f * ds;
        float tcy = my + (sh - g_menu_font.line_height) * 0.5f;
        // Croix alignee sur le bord de la CARTE (contenu + bande) : quand la barre apparait, la
        // carte s'elargit et la croix SUIT vers la droite ; quand la barre disparait, mwc == mw
        // et elle reprend sa position. (Elle est dans l'en-tete, au-dessus de la zone barre, donc
        // pas de conflit avec la barre elle-meme.)
        float xbtn = mx + mwc - MENU_X_X;
        ui_modal_field(mx + 1, my + 1, xbtn - 12.0f * ds - mx, sh - 1);   // -> I-beam au survol
        float crx;
        if (g_menu_search[0]) {
            cnt += font_emit_text(&g_frame_arena, &g_menu_font, g_menu_search, tx, tcy,
                                  COL(th->text), mx, my, xbtn - 12.0f * ds - tx, sh);
            crx = tx + font_text_width(&g_menu_font, g_menu_search) + 1.0f * ds;
        } else {
            cnt += font_emit_text(&g_frame_arena, &g_menu_font, tr(STR_MENU_SEARCH), tx, tcy,
                                  COL(th->text_faint), mx, my, xbtn - 12.0f * ds - tx, sh);
            crx = tx;
        }
        cnt += push_rect(&g_frame_arena, crx, tcy, 1.2f * ds, g_menu_font.line_height, COL(th->text_dim), 0, mx, my, mwc, sh);
        // Croix de fermeture : ferme la recherche si texte, sinon ferme le menu.
        int xhov = (g_mouse_x >= xbtn - 10.0f * ds && g_mouse_x <= xbtn + 10.0f * ds &&
                    g_mouse_y >= my && g_mouse_y < my + sh);
        cnt += font_emit_icon_sized(&g_frame_arena, &g_menu_font, ICON_CLOSE,
                    xbtn - 8.0f * ds, my, 16.0f * ds, sh, 9.0f * ds,   // croix petite (~8 px)
                    COL(xhov ? th->text : th->text_dim), mx, my, mwc, sh);
        Color sep0 = th->text_faint; sep0.a = 0.18f;
        cnt += push_rect(&g_frame_arena, mx + 1.0f, my + sh - 1.0f, mwc - 2.0f, 1.0f, COL(sep0), 0, mx, my, mwc, sh);
    }

    // Clip des items sur toute la carte (haut/bas). Le CONTENU, lui, s'aligne sur la largeur du
    // contenu (row_w = mw) : chevrons/raccourcis/survol ne debordent pas dans la bande de la barre.
    float clx = mx, cly = my + sh, clw = mwc, clh = vh - sh;
    float row_w = mw;
    float th_off = (MENU_ITEM_H - g_menu_font.line_height) * 0.5f;

    // Barre de defilement (style CARTE) dans la bande de droite : bornes, glisser, clic sur la
    // piste -- avant les items. Une ligne courante deplacee au clavier est ramenee en vue.
    float items_content = panel_height(g_menu_items, g_menu_count);
    if (s_menu_reveal && g_menu_cur >= 0) {
        g_menu_scroll = scroll_reveal(g_menu_scroll, vh - sh, panel_item_top(g_menu_items, g_menu_cur, 0.0f),
                                      MENU_ITEM_H);
        s_menu_reveal = 0;
    }
    scroll_layout(&g_menu_sv, &SCROLL_CARD, &g_menu_scroll, mx, my + sh, mwc, vh - sh, items_content);
    scroll_input(&g_menu_sv, &SCROLL_CARD);

    // Le survol DEPLACE le courant -- calcule AVANT la boucle de dessin. (Le faire dans la boucle
    // laissait deux items surlignes : l'item deja dessine avec l'ancien courant, plus le nouveau.)
    // Seulement quand la souris BOUGE (ou que la liste defile sous elle) : une souris immobile
    // sur le menu reimposait sa ligne a chaque image, et les fleches ne deplacaient plus rien.
    static int s_hov_mx = -1, s_hov_my = -1;
    static float s_hov_scroll = -1.0f;
    int moved = g_mouse_x != s_hov_mx || g_mouse_y != s_hov_my || g_menu_scroll != s_hov_scroll;
    s_hov_mx = g_mouse_x; s_hov_my = g_mouse_y; s_hov_scroll = g_menu_scroll;
    if (moved && g_mouse_x >= mx && g_mouse_x < mx + row_w &&
        g_mouse_y >= my + sh && g_mouse_y < my + vh) {
        int hit = menu_hit(h);
        if (hit >= 0 && !g_menu_items[hit].dis) g_menu_cur = hit;
    }

    for (int it = 0; it < g_menu_count; it++) {
        const MenuItem *mi = &g_menu_items[it];
        float top = panel_item_top(g_menu_items, it, my + sh) - g_menu_scroll;
        if (top + MENU_ITEM_H <= my + sh || top >= my + vh) continue;   // hors viewport items
        // Item "courant" surligne, meme sans souris : 1er a l'ouverture, dernier survole ensuite.
        int ihov = (!mi->dis && g_menu_cur == it);
        Color fg = menu_row(&g_frame_arena, th, mx, row_w, top, MENU_ITEM_H,
                            mi->dis ? MENU_DISABLED : ihov ? MENU_LIT : 0, 1.0f,
                            clx, cly, clw, clh, &cnt);
        float indent = (float)mi->depth * MENU_INDENT;

        if (mi->img) {   // vraie icone d'app (atlas RGBA), centree dans la colonne d'icone
            float isz = MENU_ICON_SZ + 1.0f;
            float ix = (float)(int)(mx + MENU_ICON_X + indent + (MENU_ICON_SZ - isz) * 0.5f + 0.5f);
            float iy = (float)(int)(top + (MENU_ITEM_H - isz) * 0.5f + 0.5f);
            cnt += push_icon(&g_frame_arena, ix, iy, isz, mi->u0, mi->v0, mi->u1, mi->v1, clx, cly, clw, clh);
        } else if (mi->icon)
            cnt += font_emit_icon_sized(&g_frame_arena, &g_menu_font, mi->icon,
                        mx + MENU_ICON_X + indent, top, MENU_ICON_SZ, MENU_ITEM_H, MENU_ICON_SZ,
                        COL(fg), clx, cly, clw, clh);
        else if (mi->tint) {
            // PASTILLE de couleur a la place de l'icone : l'entree porte l'echantillon de ce
            // qu'elle pose. Elle garde sa couleur au survol (contrairement au libelle, qui passe
            // au blanc sur l'accent) -- sinon la seule ligne que l'utilisateur vise serait
            // justement celle dont il ne verrait plus la couleur. Le contour rattrape les teintes
            // claires, qui se noieraient dans le fond du menu.
            float ps = 12.0f * g_dpi_scale;
            float px = (float)(int)(mx + MENU_ICON_X + indent + (MENU_ICON_SZ - ps) * 0.5f + 0.5f);
            float py = (float)(int)(top + (MENU_ITEM_H - ps) * 0.5f + 0.5f);
            Color pc = { ((mi->tint >> 16) & 0xFF) / 255.0f, ((mi->tint >> 8) & 0xFF) / 255.0f,
                         (mi->tint & 0xFF) / 255.0f, 1.0f };
            cnt += push_rect(&g_frame_arena, px, py, ps, ps, COL(pc), ps * 0.5f, clx, cly, clw, clh);
            Color po = ihov ? (Color){ 1, 1, 1, 0.55f } : (Color){ th->text.r, th->text.g, th->text.b, 0.25f };
            cnt += push_ring4(&g_frame_arena, px, py, ps, ps, po.r, po.g, po.b, po.a,
                              ps * 0.5f, ps * 0.5f, ps * 0.5f, ps * 0.5f, 1.0f, clx, cly, clw, clh);
        }
        cnt += font_emit_text(&g_frame_arena, &g_menu_font, mi->label,
                        mx + MENU_LABEL_X + indent, top + th_off, COL(fg), clx, cly, clw, clh);

        float right = mx + row_w - 10.0f * ds;
        if (mi->submenu) {   // fleche : bas si deplie, droite si replie
            cnt += font_emit_icon_sized(&g_frame_arena, &g_menu_font,
                        mi->expanded ? ICON_CHEVRON_DOWN : ICON_CHEVRON_RIGHT,
                        right - 13.0f * ds, top, 13.0f * ds, MENU_ITEM_H, 9.0f * ds, COL(fg), clx, cly, clw, clh);
            right -= 17.0f * ds;
        }
        if (mi->check) {
            // CASE A COCHER carree, collee au bord droit : bascule independante.
            float cs = 15.0f * ds, cxb = right - cs, cyb = top + (MENU_ITEM_H - cs) * 0.5f;
            if (ihov) {
                // Ligne SURVOLEE : son fond est deja l'accent, une case pleine accent y
                // disparaitrait. Contour BLANC au trait (l'interieur laisse voir le bleu) +
                // coche blanche -- la case reste lisible, cochee comme decochee.
                cnt += push_ring4(&g_frame_arena, cxb, cyb, cs, cs, 1.0f, 1.0f, 1.0f, 0.95f,
                                  4.0f * ds, 4.0f * ds, 4.0f * ds, 4.0f * ds, 1.0f, clx, cly, clw, clh);
                if (mi->check >= 2)
                    cnt += font_emit_icon(&g_frame_arena, &g_menu_font, ICON_CHECK, cxb, cyb, cs, cs,
                                          1.0f, 1.0f, 1.0f, 1.0f, clx, cly, clw, clh);
            } else {
                cnt += push_checkbox(&g_menu_font, cxb, cyb, cs, mi->check >= 2, th, clx, cly, clw, clh);
            }
            right -= cs + 4.0f * ds;
        }
        if (mi->radio) {
            // PASTILLE radio : cercle a droite. Pleine = choix actif ; sur le TRI
            // actif elle porte une fleche de direction (asc/desc) -- re-cliquer inverse.
            float rs = 14.0f * ds, rxc = right - rs, ryc = top + (MENU_ITEM_H - rs) * 0.5f;
            if (mi->radio >= 2) {
                Color rf = ihov ? (Color){ 1, 1, 1, 1 } : th->accent;    // inversee sur fond accent
                Color in = ihov ? th->accent : (Color){ 1, 1, 1, 1 };
                cnt += push_rect(&g_frame_arena, rxc, ryc, rs, rs, COL(rf), rs * 0.5f, clx, cly, clw, clh);
                if (mi->radio >= 3)
                    cnt += font_emit_icon_sized(&g_frame_arena, &g_menu_font,
                                mi->radio == 3 ? ICON_CHEVRON_UP : ICON_CHEVRON_DOWN,
                                rxc, ryc, rs, rs, 8.0f * ds, COL(in), clx, cly, clw, clh);
                else
                    cnt += push_rect(&g_frame_arena, rxc + rs * 0.5f - 2.0f * ds, ryc + rs * 0.5f - 2.0f * ds,
                                     4.0f * ds, 4.0f * ds, COL(in), 2.0f * ds, clx, cly, clw, clh);
            } else {
                Color ring = ihov ? (Color){ 1, 1, 1, 0.9f } : th->text_faint;
                if (!ihov) ring.a = 0.55f;
                cnt += push_ring4(&g_frame_arena, rxc, ryc, rs, rs, ring.r, ring.g, ring.b, ring.a,
                                  rs * 0.5f, rs * 0.5f, rs * 0.5f, rs * 0.5f, 1.2f, clx, cly, clw, clh);
            }
            right = rxc - 8.0f * ds;
        }
        // Raccourcis : texte gris aligne a droite, SANS pastille. Un item peut
        // en porter plusieurs (alternatives Windows : "Ctrl+V   Shift+Insert") ; ils sont
        // separes par '\t' dans la chaine et poses de droite a gauche.
        if (mi->shortcut && mi->shortcut[0]) {
            Color sct = ihov ? (Color){ 1,1,1,0.92f } : th->text_dim;
            float chy = top + (MENU_ITEM_H - g_menu_font.line_height) * 0.5f;
            float py0 = chy > cly ? chy : cly;
            float py1 = (chy + g_menu_font.line_height < cly + clh) ? (chy + g_menu_font.line_height) : (cly + clh);
            float pch = py1 - py0;
            if (pch > 0.0f) {
                float rx = right - MENU_SC_PAD;
                const char *s = mi->shortcut;
                char part[64];
                int nparts = 0;
                const char *seg[4];
                int seglen[4];
                while (*s && nparts < 4) {             // decoupe sur '\t'
                    const char *t = strchr(s, '\t');
                    seg[nparts] = s;
                    seglen[nparts] = t ? (int)(t - s) : (int)strlen(s);
                    nparts++;
                    if (!t) break;
                    s = t + 1;
                }
                for (int k = nparts - 1; k >= 0; k--) {   // de droite a gauche
                    int ln = seglen[k] < (int)sizeof(part) - 1 ? seglen[k] : (int)sizeof(part) - 1;
                    memcpy(part, seg[k], (size_t)ln); part[ln] = 0;
                    float tw = font_text_width(&g_menu_font, part);
                    rx -= tw;
                    cnt += font_emit_text(&g_frame_arena, &g_menu_font, part,
                                          rx, chy, COL(sct), rx, py0, tw, pch);
                    rx -= MENU_SC_GAP;
                }
            }
        }
        if (mi->sep_after)
            menu_sep(&g_frame_arena, th, mx, row_w, top + MENU_ITEM_H, 1.0f, clx, cly, clw, clh, &cnt);
    }

    // Barre de defilement dans la BANDE ajoutee a droite : elle ne mord pas sur les chevrons
    // ni les raccourcis.
    scroll_draw(&g_frame_arena, th, &SCROLL_CARD, &g_menu_sv, 1.0f, 0, 0, fw, fh, &cnt);
    return cnt;
}

// La souris est-elle AU-DESSUS du menu contextuel ouvert ? Sert a neutraliser le survol
// des lignes de la liste situees DERRIERE (sinon elles s'allument en bleu).
int mouse_over_menu(void) {
    if (!g_menu_open) return 0;
    RECT rc; GetClientRect(g_hwnd, &rc);
    float cardw = g_menu_w + menu_bar_band(rc.bottom - rc.top);   // carte = contenu + bande barre
    return g_mouse_x >= g_menu_x && g_mouse_x < g_menu_x + cardw &&
           g_mouse_y >= g_menu_y && g_mouse_y < g_menu_y + g_menu_view_h;
}

// Positionne le menu en (mx,my). Horizontalement on garde tout a l'ecran. Verticalement on
// ne remonte QUE si le menu (collapse) deborde vers le bas a l'ouverture ; ensuite il reste
// en place et un depassement (depliage) est gere par le defilement (cf. menu_viewport).
static float g_menu_anchor_x = 0.0f, g_menu_anchor_y = 0.0f;   // dernier point d'ancrage demande
void menu_place(float mx, float my, int w, int h) {
    g_menu_anchor_x = mx; g_menu_anchor_y = my;   // un menu qui grandit apres coup s'y replace
    float mh = menu_height();
    g_menu_open = 1;
    g_menu_scroll = 0.0f;
    g_menu_x = mx; g_menu_y = my;

    float vis_top, vis_bot; menu_visible_band(h, &vis_top, &vis_bot);
    float pad = 8.0f;
    float avail = vis_bot - vis_top - 2.0f * pad;

    // Largeur REELLE de la carte : contenu + bande de la barre si elle apparait (le menu peut
    // deborder verticalement -> barre -> carte plus large).
    float cardw = g_menu_w + (mh > avail ? MENU_SBAR_BAND : 0.0f);
    if (g_menu_x + cardw > w) g_menu_x = w - cardw;
    if (g_menu_x < 0) g_menu_x = 0;

    // Vertical : on essaie sous le curseur ; sinon on remonte juste ce qu'il faut ; et si le
    // menu est plus HAUT que la place disponible, on le colle en haut pour exposer le maximum
    // de lignes (le defilement fait le reste) -- c'est le comportement vise. Avant, ce dernier cas
    // n'etait pas traite : le menu restait sous le curseur et se retrouvait tronque.
    if (g_menu_y + mh > vis_bot - pad) {
        if (mh <= avail) g_menu_y = vis_bot - pad - mh;   // tient : on remonte
        else             g_menu_y = vis_top + pad;        // trop grand : colle en haut + scroll
    }
    if (g_menu_y < vis_top + pad) g_menu_y = vis_top + pad;

    menu_viewport(h);   // initialise g_menu_view_h des l'ouverture (survol de la liste correct)
}

// Chemin absolu UTF-8 de l'entree d'index `ei` dans la source active du panneau (gere le
// mode recherche : racine + reldir + nom). Sert a alimenter le menu shell.
void entry_abs_path(Pane *pane, int ei, char *out, int cap) {
    FileList *fl = pane_list(pane);
    if (ei < 0 || ei >= fl->count) { out[0] = 0; return; }
    // Le listing PORTE l'emplacement de ses entrees quand elles ne partagent pas un dossier
    // unique -- c'est le cas d'une collection, qui rassemble des elements pris un peu partout.
    // C'est la liste elle-meme qui le dit, et non un mode du panneau : n'importe quel producteur
    // qui rassemblerait des elements epars sera juste sans qu'on ait rien a rebrancher ici.
    if (fl->dirs && fl->dirs[ei]) {
        files_path_join(out, cap, fl->dirs[ei], fl->entries[ei].name);
        return;
    }
    if (pane->search_mode) {
        char dir[1024];
        const char *rel = pane->search_reldir[ei];
        if (rel && rel[0]) files_path_join(dir, sizeof(dir), pane->search_root, rel);
        else               snprintf(dir, sizeof(dir), "%s", pane->search_root);
        files_path_join(out, cap, dir, fl->entries[ei].name);
    } else {
        files_path_join(out, cap, pane->dir, fl->entries[ei].name);
    }
}

// Verbe deja fourni par NOS actions (a ne pas dupliquer depuis le menu shell) ?
static int is_core_verb(const char *v) {
    if (!v || !v[0]) return 0;
    // "copyaspath" : Windows propose "Copier en tant que chemin d'accès" alors que nous avons deja
    // notre propre entree. On la voyait donc DEUX fois -- et, dans une interface allemande, une
    // fois en allemand et une fois dans la langue du systeme, ce qui la faisait passer pour deux
    // commandes differentes.
    static const char *core[] = { "open", "cut", "copy", "paste", "delete", "rename", "properties",
                                  "copyaspath" };
    for (int i = 0; i < (int)(sizeof(core) / sizeof(core[0])); i++)
        if (_stricmp(v, core[i]) == 0) return 1;
    return 0;
}

// --- Arbre du menu (MNode) : construction, aplatissement, depliage ---------------------
static MNode *mnode_new(void) {
    MNode *n = arena_push_struct(&g_menu_arena, MNode);
    memset(n, 0, sizeof(*n));
    n->shell_cmd = -1;
    return n;
}
// Cree un noeud RACINE simple (action interne, ex. nos verbes).
static MNode *mroot_add(const char *label, int action, unsigned int icon, const char *shortcut) {
    MNode *n = mnode_new();
    snprintf(n->label, sizeof(n->label), "%s", label);
    n->action = action; n->icon = icon; n->shortcut = shortcut;
    if (g_menu_nroots < MENU_ROOTS_MAX) g_menu_roots[g_menu_nroots++] = n;
    else LOG("menu: plus de %d entrees racine, \"%s\" n'est pas affichee", MENU_ROOTS_MAX, label);
    return n;
}
// Aplati un noeud (et ses enfants s'il est deplie) dans la liste d'affichage.
static void menu_flatten_node(MNode *n, int depth) {
    if (g_menu_count >= MENU_MAX) return;
    MenuItem *mi = &g_menu_items[g_menu_count++];
    memset(mi, 0, sizeof(*mi));
    mi->label = n->label; mi->action = n->action; mi->icon = n->icon; mi->shortcut = n->shortcut;
    mi->submenu = n->is_submenu; mi->sep_after = n->sep_after; mi->shell_cmd = n->shell_cmd;
    mi->depth = depth; mi->expanded = n->expanded; mi->node = n;
    mi->img = n->img; mi->u0 = n->u0; mi->v0 = n->v0; mi->u1 = n->u1; mi->v1 = n->v1;
    mi->radio = n->radio; mi->dis = n->dis; mi->tint = n->tint;
    mi->check = n->check;
    if (n->expanded)
        for (int i = 0; i < n->nkids; i++) menu_flatten_node(n->kids[i], depth + 1);
}
// Sous-chaine insensible a la casse (ASCII). Renvoie 1 si `needle` est dans `hay`.
static int ci_contains(const char *hay, const char *needle) {
    if (!needle[0]) return 1;
    for (const char *h = hay; *h; h++) {
        const char *a = h, *b = needle;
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
// Ajoute un noeud comme ligne PLATE (resultat de recherche : pas d'indentation ni separateur).
static void menu_add_flat(MNode *n) {
    if (g_menu_count >= MENU_MAX) return;
    MenuItem *mi = &g_menu_items[g_menu_count++];
    memset(mi, 0, sizeof(*mi));
    mi->label = n->label; mi->action = n->action; mi->icon = n->icon; mi->shortcut = n->shortcut;
    mi->shell_cmd = n->shell_cmd; mi->node = n; mi->depth = 0;
    mi->img = n->img; mi->u0 = n->u0; mi->v0 = n->v0; mi->u1 = n->u1; mi->v1 = n->v1;
    mi->radio = n->radio; mi->dis = n->dis; mi->tint = n->tint;
    mi->check = n->check;
}
// Recherche : on remonte les FEUILLES (commandes) dont le libelle matche, dans tout l'arbre
// charge (les sous-menus non encore deplies ne sont pas indexes -- limite connue).
static void menu_flatten_filtered(MNode *n) {
    if (!n->is_submenu) {
        if (ci_contains(n->label, g_menu_search)) menu_add_flat(n);
    } else if (n->loaded) {
        for (int i = 0; i < n->nkids; i++) menu_flatten_filtered(n->kids[i]);
    }
}
// Place le "courant" sur le 1er item selectionnable a partir de `from` (>= 0), ou -1 si aucun.
// Les separateurs n'existent pas dans la liste plate ; seuls les items grises sont sautes.
static int menu_first_selectable(int from) {
    for (int i = from < 0 ? 0 : from; i < g_menu_count; i++)
        if (!g_menu_items[i].dis) return i;
    return -1;
}
static void menu_reflatten(void) {
    g_menu_count = 0;
    if (g_menu_searchable && g_menu_search[0]) {
        for (int i = 0; i < g_menu_nroots; i++) menu_flatten_filtered(g_menu_roots[i]);
    } else {
        for (int i = 0; i < g_menu_nroots; i++) menu_flatten_node(g_menu_roots[i], 0);
    }
    // Le courant reste valide s'il pointe encore un item actif ; sinon on retombe sur le 1er
    // (ex. apres un filtre de recherche qui a change la liste).
    if (g_menu_cur < 0 || g_menu_cur >= g_menu_count || g_menu_items[g_menu_cur].dis)
        g_menu_cur = menu_first_selectable(0);
}
// Deplie/replie un noeud sous-menu (recupere ses enfants du shell au 1er depliage).
static void mnode_toggle(MNode *n) {
    if (!n || !n->is_submenu) return;
    if (!n->loaded) {
        ShellMenuItem tmp[64];
        int c = shellmenu_expand(n->hsub, n->pos, tmp, 64);
        MNode **kids = arena_push_array(&g_menu_arena, MNode *, c > 0 ? c : 1);
        int k = 0;
        for (int i = 0; i < c; i++) {
            ShellMenuItem *s = &tmp[i];
            if (s->cmd == -1) { if (k > 0) kids[k - 1]->sep_after = 1; continue; }  // separateur
            if (!s->label[0]) continue;
            MNode *kid = mnode_new();
            snprintf(kid->label, sizeof(kid->label), "%s", s->label);
            kid->action = ACT_SHELL;
            if (s->submenu) { kid->is_submenu = 1; kid->hsub = s->hsub; kid->pos = s->pos; }
            else            kid->shell_cmd = s->cmd;
            if (icons_add_bitmap_keyed(s->verb, s->hbmp, &kid->u0, &kid->v0, &kid->u1, &kid->v1)) kid->img = 1;
            kids[k++] = kid;
        }
        n->kids = kids; n->nkids = k; n->loaded = 1;
        restore_arrow_cursor();   // shellmenu_expand est du COM : meme curseur d'attente parasite
    }
    n->expanded = !n->expanded;
    menu_reflatten();
}

// Apres une frappe dans le champ de recherche : re-filtre + recalcule largeur + remet le scroll.
void menu_search_changed(void) {
    RECT rc; GetClientRect(g_hwnd, &rc);
    g_menu_cur = -1;             // apres une frappe : le 1er resultat redevient courant
    menu_reflatten();
    menu_compute_width(rc.right - rc.left);
    g_menu_scroll = 0.0f;
    g_dirty = 1;
}

// Navigation clavier dans la palette : deplace le courant vers le prochain item actif.
void menu_move_cur(int dir) {
    if (g_menu_count == 0) return;
    int i = g_menu_cur;
    for (int step = 0; step < g_menu_count; step++) {
        i += dir;
        if (i < 0) i = g_menu_count - 1;
        if (i >= g_menu_count) i = 0;
        if (!g_menu_items[i].dis) { g_menu_cur = i; break; }
    }
    s_menu_reveal = 1;   // au clavier, la ligne courante ne doit pas sortir de la vue
    g_dirty = 1;
}

// Execute l'item `it` du menu. Renvoie 1 si le menu doit se FERMER, 0 s'il reste ouvert.
// Le dossier ou colle le "Coller" du menu courant : retenu A L'OUVERTURE, car g_menu_path
// n'est pas pose par tous les menus (il garderait alors celui du menu precedent).
static char s_menu_paste_into[1024];
char g_paste_dest[1024];

int menu_activate(int it, int w) {
    if (it < 0 || it >= g_menu_count) return 1;
    MenuItem *mi = &g_menu_items[it];
    if (mi->dis) return 0;   // item grise (ex. Coller sans presse-papiers) : inerte
    if (mi->submenu) { mnode_toggle((MNode *)mi->node); menu_compute_width(w); return 0; }   // (re)plie en place
    if (mi->action == ACT_NAV_RECENT) { snprintf(g_nav_path, sizeof(g_nav_path), "%s", g_menu_paths[it]); return 1; }
    if (mi->action == ACT_SHELL)      { shellmenu_invoke(mi->shell_cmd, g_hwnd); return 1; }
    // Bascules d'affichage du popup du bouton "..." : ce sont les MEMES reglages que dans
    // Options, pas des etats paralleles -- on ecrit donc les globaux et on marque les reglages
    // a sauvegarder. Le menu RESTE ouvert et la case suit, comme les items de vue.
    if (mi->action >= ACT_PATH_EXT && mi->action <= ACT_PATH_SORTRECENTS) {
        int on = 0;
        switch (mi->action) {
            case ACT_PATH_EXT:    g_show_ext     = !g_show_ext;     on = g_show_ext;     break;
            case ACT_PATH_HIDDEN: g_show_hidden  = !g_show_hidden;  on = g_show_hidden;  break;
            case ACT_PATH_SYSTEM: g_show_system  = !g_show_system;  on = g_show_system;  break;
            case ACT_PATH_RECENTS:g_recents_track= !g_recents_track;on = g_recents_track;break;
        }
        mi->check = on ? 2 : 1;
        // Caches / systeme changent la VISIBILITE : il faut rebatir la liste filtree de tous
        // les onglets (cf. le meme traitement dans le popup Options).
        if (mi->action == ACT_PATH_HIDDEN || mi->action == ACT_PATH_SYSTEM) {
            for (int t = 0; t < MAX_TABS; t++)
                if (g_tab_used[t] && !g_tabs[t].search_mode) tfilter_rebuild(&g_tabs[t]);
            // La ligne "Fichiers systeme" est grisee tant que les caches le sont : son etat
            // d'activation depend de l'autre, il faut donc le recalculer ici.
            for (int k = 0; k < g_menu_count; k++)
                if (g_menu_items[k].action == ACT_PATH_SYSTEM) g_menu_items[k].dis = !g_show_hidden;
        }
        settings_mark_dirty();
        g_dirty = 1;
        return 0;
    }
    // Items RADIO du menu de fond : appliques ICI (etat de vue du panneau), et le menu RESTE
    // ouvert -- la pastille suit, comme la checklist de colonnes. Re-cliquer le tri actif
    // inverse sa direction (la fleche de la pastille bascule).
    if (mi->action >= ACT_VIEW_BASE && mi->action < ACT_VIEW_BASE + 6) {
        static const int zoom[6] = { 0, 10, 20, 30, 65, 100 };   // memes paliers que cmd_run (main.c)
        P->view_zoom = zoom[mi->action - ACT_VIEW_BASE];
        P->miller = 0;
        menu_bg_sync_radios(); menu_reflatten(); g_dirty = 1;
        return 0;
    }
    if (mi->action == ACT_VIEW_BASE + 6) {   // Cascade
        P->miller = 1;
        menu_bg_sync_radios(); menu_reflatten(); g_dirty = 1;
        return 0;
    }
    if (mi->action >= ACT_SORT_BASE && mi->action < ACT_SORT_BASE + 8) {
        pane_sort_by(P, (SortCol)(mi->action - ACT_SORT_BASE), 1);
        menu_bg_sync_radios(); menu_reflatten(); g_dirty = 1;
        return 0;
    }
    if (mi->action >= ACT_GROUP_NONE && mi->action <= ACT_GROUP_SIZE) {
        group_set_mode(P, mi->action - ACT_GROUP_NONE);   // meme ordre que GROUP_*
        menu_bg_sync_radios(); menu_reflatten(); g_dirty = 1;
        return 0;
    }
    if (mi->action == ACT_PASTE) snprintf(g_paste_dest, sizeof(g_paste_dest), "%s", s_menu_paste_into);
    menu_action(mi->action);
    return 1;
}

// Raccourcis affiches par les menus. Ils ne sont plus ECRITS ici : un libelle fige ment des
// qu'on remappe la commande, et il reste dans la langue ou il a ete tape -- du francais au milieu
// d'un menu allemand. On les DEMANDE a la table des commandes par identifiant stable, et les noms
// de touches en sortent traduits ("Strg + Entf" et non "Ctrl + Suppr").
// Tampons statiques : MNode et MenuItem ne gardent qu'un pointeur, la chaine doit leur survivre.
static char sc_cut[64], sc_copy[64], sc_paste[64], sc_ren[64], sc_del[64], sc_delperm[64], sc_saferen[64];
static char sc_props[64], sc_refresh[64], sc_paste_bg[64], sc_newdir[64], sc_view[7][64];
static void menu_fill_shortcuts(void) {
    command_shortcut_id("file.cut",    sc_cut,      sizeof(sc_cut));
    command_shortcut_id("file.copy",   sc_copy,     sizeof(sc_copy));
    command_shortcut_id("file.paste",  sc_paste,    sizeof(sc_paste));
    command_shortcut_id("file.rename", sc_ren,      sizeof(sc_ren));
    command_shortcut_id("file.saferename", sc_saferen, sizeof(sc_saferen));
    command_shortcut_id("file.delete", sc_del,      sizeof(sc_del));
    command_shortcut_id("file.delete_perm", sc_delperm, sizeof(sc_delperm));
    command_shortcut_id("view.refresh", sc_refresh, sizeof(sc_refresh));
    command_shortcut_id("file.paste",  sc_paste_bg, sizeof(sc_paste_bg));
    command_shortcut_id("file.newdir", sc_newdir,   sizeof(sc_newdir));
    // "Proprietes" n'est pas dans la table des commandes (c'est un verbe du shell) : on formate
    // sa combinaison directement, pour que ses noms de touches soient traduits comme les autres.
    command_combo(MODK_ALT, VK_RETURN, sc_props, sizeof(sc_props));
    // Meme ordre que le sous-menu : Details, Liste, Colonnes, Moyennes, Grandes, Tres grandes, Cascade.
    static const char *vid[7] = { "view.details", "view.list", "view.columns",
                                  "view.medium", "view.large", "view.xlarge", "view.cascade" };
    for (int i = 0; i < 7; i++) command_shortcut_id(vid[i], sc_view[i], sizeof(sc_view[0]));
}

// --- Verbes du shell du menu d'ELEMENT : construits en FOND, pour TOUTE la selection ----------
// Le shell ne recevait que l'element clique : les verbes des extensions (archiver, envoyer vers,
// partager...) ne visaient donc qu'UN fichier quand cent etaient selectionnes, alors que nos
// propres actions les visaient tous. Leur donner la selection entiere est juste -- mais des
// extensions examinent chaque element, et une grosse selection y passe du temps. Le menu s'ouvre
// donc tout de suite avec nos actions et une ligne "Chargement des actions..." ; les verbes
// prennent sa place quand ils arrivent (menu_shell_pump, appele a chaque image).
static MNode        *g_mshell_node   = NULL;   // la ligne d'attente du menu courant
static int           g_mshell_marker = 0;      // son numero unique (porte dans node->shell_cmd)
static int           g_mshell_seq    = 0;
static int           g_mshell_ticket = 0;      // construction en vol (0 = pas encore postee)
static char         *g_mshell_blob   = NULL;   // chemins a poster tant que le thread est pris
static const char  **g_mshell_paths  = NULL;
static int           g_mshell_n      = 0;

static void mshell_drop_pending(void) {
    free(g_mshell_blob);  g_mshell_blob  = NULL;
    free((void *)g_mshell_paths); g_mshell_paths = NULL;
    g_mshell_n = 0;
}

// Chemins de la selection du panneau courant, l'element CLIQUE (g_menu_path) en premier : c'est
// lui que vise le verdict "introuvable", et c'est son dossier qui sert de base au shell.
static int menu_collect_selection(void) {
    mshell_drop_pending();
    size_t cap = 4096, len = 0;
    char *b = (char *)malloc(cap);
    if (!b) return 0;
    int n = 0;
#define MSHELL_APPEND(s) do { size_t l_ = strlen(s) + 1;                                   \
        if (len + l_ > cap) { size_t nc_ = cap * 2 + l_; char *nb_ = (char *)realloc(b, nc_); \
                              if (!nb_) goto done; b = nb_; cap = nc_; }                  \
        memcpy(b + len, (s), l_); len += l_; n++; } while (0)
    MSHELL_APPEND(g_menu_path);
    {
        int dc = pane_disp_count(P);
        for (int i = 0; i < dc; i++) {
            FileEntry *e = pane_disp_entry(P, i);
            if (!e || !e->selected) continue;
            char ap[1024]; ap[0] = 0;
            if (P->disp_active) snprintf(ap, sizeof(ap), "%s", P->disp[i].path);
            else                entry_abs_path(P, pane_filt(P)[i], ap, sizeof(ap));
            if (!ap[0] || _stricmp(ap, g_menu_path) == 0) continue;
            MSHELL_APPEND(ap);
        }
    }
done:;
#undef MSHELL_APPEND
    const char **arr = (const char **)malloc(sizeof(char *) * (size_t)(n > 0 ? n : 1));
    if (!arr) { free(b); return 0; }
    const char *p = b;
    for (int i = 0; i < n; i++) { arr[i] = p; p += strlen(p) + 1; }
    g_mshell_blob = b; g_mshell_paths = arr; g_mshell_n = n;
    return n;
}

// Poste la construction si le thread du shell est libre. -1 = impossible (le menu restera sans
// les verbes du shell), 0 = a retenter, 1 = postee.
static int mshell_try_post(void) {
    if (!g_mshell_blob) return g_mshell_ticket ? 1 : -1;
    int t = shellmenu_build_multi_post(g_mshell_paths, g_mshell_n, g_hwnd);
    if (t == 0) return 0;
    mshell_drop_pending();   // le shell a sa copie (ou ne viendra jamais)
    if (t < 0) return -1;
    g_mshell_ticket = t;
    return 1;
}

// Rang de la ligne d'attente dans la racine si le menu AFFICHE est bien celui qui l'attend ; -1
// sinon (menu ferme, ou remplace -- un autre menu d'element, ou l'historique, qui remplit sa
// liste sans noeuds).
static int mshell_current_at(void) {
    if (!g_mshell_node || !g_menu_open) return -1;
    if (g_menu_count > 0 && !g_menu_items[0].node) return -1;
    for (int i = 0; i < g_menu_nroots; i++)
        if (g_menu_roots[i] == g_mshell_node && g_mshell_node->action == ACT_INFO &&
            g_mshell_node->shell_cmd == g_mshell_marker) return i;
    return -1;
}

static void mshell_forget(void) {
    mshell_drop_pending();
    g_mshell_node = NULL; g_mshell_ticket = 0;
}

static void menu_add_shell_nodes(int n);   // defini plus bas (meme boucle que le menu d'un lecteur)

// Les verbes sont arrives (n, eventuellement 0) : ils remplacent la ligne d'attente, a SA place
// -- entre "Copier le chemin" et "Proprietes".
static void mshell_splice(int at, int n, int missing) {
    memmove(&g_menu_roots[at], &g_menu_roots[at + 1], (size_t)(g_menu_nroots - at - 1) * sizeof(g_menu_roots[0]));
    g_menu_nroots--;
    int before = g_menu_nroots;
    g_shellitem_n = n;
    menu_add_shell_nodes(n);
    int added = g_menu_nroots - before;
    if (added > 0) {
        g_menu_roots[g_menu_nroots - 1]->sep_after = 1;   // separateur avant "Proprietes"
        MNode *tmp[MENU_ROOTS_MAX];
        memcpy(tmp, &g_menu_roots[before], (size_t)added * sizeof(tmp[0]));
        memmove(&g_menu_roots[at + added], &g_menu_roots[at], (size_t)(before - at) * sizeof(tmp[0]));
        memcpy(&g_menu_roots[at], tmp, (size_t)added * sizeof(tmp[0]));
    }
    // Element DISPARU depuis son affichage : un resultat de recherche est une photo, et un dossier
    // comme %TEMP% se vide sous nos yeux. On le DIT en tete, et on grise ce qui a besoin de
    // l'element. Restent : Copier le chemin (le chemin reste une information juste) et Coller
    // (il vise le dossier, pas l'element). Seulement quand le menu ne porte QUE sur lui : avec une
    // selection de plusieurs, griser Copier a cause d'un seul punirait tous les autres.
    if (missing && pane_sel_count(P, 2) <= 1) {
        for (int i = 0; i < g_menu_nroots; i++) {
            int a = g_menu_roots[i]->action;
            if (a != ACT_COPYPATH && a != ACT_PASTE) g_menu_roots[i]->dis = 1;
        }
        MNode *hd = mroot_add(tr(STR_MENU_MISSING), ACT_INFO, ICON_M_WARN, NULL);
        hd->dis = 1;
        hd->sep_after = 1;
        if (g_menu_nroots > 1 && g_menu_roots[g_menu_nroots - 1] == hd) {   // en TETE du menu
            memmove(&g_menu_roots[1], &g_menu_roots[0], (size_t)(g_menu_nroots - 1) * sizeof(g_menu_roots[0]));
            g_menu_roots[0] = hd;
        }
    }
}

void menu_shell_pump(int w, int h) {
    if (!g_mshell_node) return;
    int at = mshell_current_at();
    if (at < 0) { mshell_forget(); return; }   // son menu n'est plus la : on laisse tomber
    int n = 0, missing = 0, r;
    if (!g_mshell_ticket) {
        r = mshell_try_post();
        if (r == 0) return;              // thread toujours pris : a la prochaine image
        if (r < 0) n = 0;                // pas de verbes du shell pour ce menu
    }
    if (g_mshell_ticket) {
        r = shellmenu_build_multi_poll(g_mshell_ticket, g_shellitems,
                                       (int)(sizeof(g_shellitems) / sizeof(g_shellitems[0])), &n, &missing);
        if (r == 0) return;              // encore en route
        if (r < 0) n = 0;
    }
    mshell_splice(at, n, missing);
    mshell_forget();
    menu_reflatten();
    menu_compute_width(w);
    menu_place(g_menu_anchor_x, g_menu_anchor_y, w, h);
    restore_arrow_cursor();   // efface le curseur d'attente laisse par les extensions shell
    g_dirty = 1;
}

// Constructeurs de sous-menu STATIQUE (definis plus bas avec le menu de fond, qui en fait le
// gros usage ; le menu d'element s'en sert pour son sous-menu "Couleur").
static MNode *mroot_sub(const char *label);
static MNode *mchild_add(MNode *parent, const char *label, int action, unsigned int icon, const char *shortcut);

// L'etiquette `id` est-elle posee sur TOUTE la selection ? Sans selection, sur l'element vise.
// Meme parcours que collect_selected_paths (lignes visibles seulement), sans rien allouer : le
// menu se construit pendant l'image.
static int tag_on_selection(int id) {
    int any = 0;
    char path[1024];
    if (P->disp_active) {
        for (int i = 0; i < P->disp_count; i++) {
            if (!P->disp[i].e || !P->disp[i].e->selected) continue;   // en-tete de section : e == NULL
            any = 1;
            if (!col_contains(id, P->disp[i].path)) return 0;
        }
    } else {
        FileList *fl = pane_list(P);
        int *flt = pane_filt(P), fc = pane_fcount(P);
        for (int k = 0; k < fc; k++) {
            if (!fl->entries[flt[k]].selected) continue;
            any = 1;
            entry_abs_path(P, flt[k], path, (int)sizeof(path));
            if (!col_contains(id, path)) return 0;
        }
    }
    return any ? 1 : col_contains(id, g_menu_path);
}

// Menu pour un clic droit SUR une entree (`ei` = index dans P->files).
// COMPARER : "Comparer avec..." retient le dossier `path` ; un premier deja retenu, c'est "Comparer
// avec << premier >>" qui le rejoint (cf. app/foldercmp.c). `two` : la selection compte exactement
// deux dossiers -- on les compare d'un coup.
static void menu_add_compare(const char *path, int two) {
    if (two) { mroot_add(tr(STR_CMP_BOTH), ACT_CMP_BOTH, ICON_VIEWCOL, NULL); return; }
    if (!foldercmp_can_pick(path)) return;
    const char *first = foldercmp_first();
    if (first[0] && _stricmp(first, path) == 0) return;   // deja retenu : l'encart le montre
    if (!first[0]) { mroot_add(tr(STR_CMP_WITH), ACT_CMP_PICK, ICON_VIEWCOL, NULL); return; }
    char nm[300], lbl[400];
    const char *lf = first;
    for (const char *q = first; *q; q++) if (*q == '\\' && q[1]) lf = q + 1;
    snprintf(nm, sizeof(nm), "%s", lf);
    size_t nl2 = strlen(nm);
    if (nl2 > 1 && nm[nl2 - 1] == '\\' && !(nl2 == 3 && nm[1] == ':')) nm[nl2 - 1] = 0;
    if (strlen(nm) > 40) { nm[38] = 0; while (nm[0] && ((unsigned char)nm[strlen(nm) - 1] & 0xC0) == 0x80) nm[strlen(nm) - 1] = 0; strcat_s(nm, sizeof(nm), "\xE2\x80\xA6"); }
    snprintf(lbl, sizeof(lbl), tr(STR_CMP_WITH_NAMED), nm);
    mroot_add(lbl, ACT_CMP_PICK, ICON_VIEWCOL, NULL);
}

void menu_open_for_item(int ei, int w, int h) {
    // En mode recherche : Ouvrir/Copier/Couper/Coller/Supprimer (Coller colle dans le dossier
    // de depart de la recherche). SEUL Renommer est exclu (UI inline qui suppose le listing
    // normal -- a faire en suivi).
    ULONGLONG t_open = GetTickCount64(), t_shell = 0;
    if (!g_menu_arena.base) g_menu_arena = arena_create(2 * 1024 * 1024);
    else                    arena_reset(&g_menu_arena);
    g_menu_nroots = 0;
    g_menu_searchable = 1; g_menu_search[0] = 0; g_menu_cur = -1;   // palette de commandes : champ de recherche en haut
    MNode *last;
    menu_fill_shortcuts();
    // Menu d'un DOSSIER : on y colle (un fichier, lui, n'a rien a recevoir : le dossier courant).
    snprintf(s_menu_paste_into, sizeof(s_menu_paste_into), "%s", (g_menu_is_dir && g_menu_path[0]) ? g_menu_path : "");

    // CORBEILLE : ce qui s'y trouve n'est plus nulle part. On ne l'ouvre pas, on ne le copie
    // pas, aucun verbe du shell ne s'y applique par son chemin -- il n'existe plus. Deux
    // actions ont un sens : le ramener la ou il etait, ou l'effacer pour de bon.
    if (strcmp(P->dir, BIN_PATH) == 0) {
        last = mroot_add(tr(STR_BIN_RESTORE), ACT_BIN_RESTORE, ICON_M_RESTORE, NULL);
        last->sep_after = 1;
        mroot_add(tr(STR_DELPERM_TITLE), ACT_BIN_PURGE, ICON_M_DELETE, sc_del);
        g_shellitem_n = 0;
        menu_reflatten();
        menu_compute_width(w);
        g_menu_target = ei;
        menu_place((float)g_mouse_x, (float)g_mouse_y, w, h);
        return;
    }

    // Groupe 1 : Ouvrir.
    last = mroot_add(tr(STR_MENU_OPEN), ACT_OPEN, ICON_M_OPEN, NULL); last->sep_after = 1;
    mroot_add(tr(STR_MENU_CUT),   ACT_CUT,   ICON_M_CUT,   sc_cut);
    mroot_add(tr(STR_MENU_COPY),  ACT_COPY,  ICON_M_COPY,  sc_copy);
    last = mroot_add(tr(STR_MENU_PASTE), ACT_PASTE, ICON_M_PASTE, sc_paste);
    // Renommer juste SOUS Coller, comme l'Explorateur -- c'est la que la main le cherche.
    // La condition ne porte plus que sur la recherche : le renommage fonctionne desormais a
    // TOUTE profondeur en vue arbre (l'identite est le chemin, plus un indice de liste plate),
    // donc l'exclusion qui masquait l'entree au-dela de la racine n'a plus de raison d'etre.
    if (!P->search_mode)
        last = mroot_add(tr(STR_MENU_RENAME), ACT_RENAME, ICON_M_RENAME, sc_ren);
    // Plusieurs elements : la version ou l'on voit l'avant/apres avant de valider -- y compris
    // en recherche, ou chaque resultat garde son dossier.
    if (pane_sel_count(P, 2) >= 2)
        last = mroot_add(tr(STR_SR_TITLE), ACT_SAFERENAME, ICON_M_RENAME, sc_saferen);
    last->sep_after = 1;
    // Groupe 3 : Supprimer. La suppression DEFINITIVE est ecrite a cote plutot que cachee
    // derriere Maj : une action sans retour se choisit, elle ne se decouvre pas par hasard.
    last = mroot_add(tr(STR_MENU_DELETE), ACT_DELETE, ICON_M_DELETE, sc_del);
    last = mroot_add(tr(STR_DELPERM_TITLE), ACT_DELETE_PERM, ICON_M_DELETE, sc_delperm);
    last->sep_after = 1;
    // Groupe : rangement manuel. Present seulement la ou une position VEUT dire quelque chose --
    // pas en recherche (les lignes viennent de dossiers differents), pas en chronologie (les
    // groupes de dates imposent l'ordre), pas sous un filtre texte (les lignes cachees n'auraient
    // aucun rang). Les entrees existent surtout pour faire DECOUVRIR les raccourcis : sans elles,
    // Ctrl+fleches ne s'invente pas.
    if (!P->search_mode && !P->group_date && !P->filter[0]) {
        static char sc_up[48], sc_dn[48];
        sc_up[0] = 0; sc_dn[0] = 0;
        for (int i = 0; i < command_count(); i++) {   // raccourci EFFECTIF (il est remappable)
            if (strcmp(g_commands[i].id, "order.up")   == 0) command_shortcut(&g_commands[i], sc_up, sizeof(sc_up));
            if (strcmp(g_commands[i].id, "order.down") == 0) command_shortcut(&g_commands[i], sc_dn, sizeof(sc_dn));
        }
        mroot_add(tr(STR_CMDA_ORDER_UP),   ACT_ORDER_UP,   ICON_CHEVRON_UP,   sc_up[0] ? sc_up : NULL);
        last = mroot_add(tr(STR_CMDA_ORDER_DOWN), ACT_ORDER_DOWN, ICON_CHEVRON_DOWN, sc_dn[0] ? sc_dn : NULL);
        last->sep_after = 1;
    }
    // Groupe : couleur de reperage. La pastille de gauche est l'echantillon, la pastille radio de
    // droite marque celle qui est POSEE -- l'entree dit donc a la fois ce qu'elle fait et l'etat
    // courant, sans une ligne de texte de plus.
    {
        static const int cstr[LABELCOLOR_PALETTE_N] = {
            STR_COLOR_RED, STR_COLOR_ORANGE, STR_COLOR_YELLOW,
            STR_COLOR_GREEN, STR_COLOR_BLUE, STR_COLOR_PURPLE };
        unsigned cur = labelcolor_get(g_menu_path);
        MNode *cm = mroot_sub(tr(STR_MENU_COLOR));
        for (int i = 0; i < LABELCOLOR_PALETTE_N; i++) {
            MNode *k = mchild_add(cm, tr(cstr[i]), ACT_LABEL_BASE + i, 0, NULL);
            if (!k) continue;
            k->tint = labelcolor_palette[i];
            if (cur == labelcolor_palette[i]) k->radio = 2;
        }
        MNode *kn = mchild_add(cm, tr(STR_COLOR_NONE), ACT_LABEL_NONE, 0, NULL);
        if (kn) kn->dis = (cur == 0);
        cm->sep_after = 1;
    }
    // Groupe : etiquettes. La pastille dit la couleur, la case si l'etiquette est DEJA posee sur
    // toute la selection -- sans elle, le menu ne repond pas a la question qu'on se pose le plus
    // souvent devant lui : "je l'ai deja mise ?". Cocher pose, decocher retire, sur tout le lot.
    // Les neuf premieres montrent leur raccourci (commandes tag.toggle1..9, remappables).
    {
        static char tag_sc[9][48];
        MNode *cm = mroot_sub(tr(STR_COL_TITLE));
        int nc = col_count();
        for (int i = 0; i < nc && i < 32; i++) {
            int id = col_id_at(i);
            const char *sc = NULL;
            if (i < 9) {
                char cid[24]; snprintf(cid, sizeof(cid), "tag.toggle%d", i + 1);
                command_shortcut_id(cid, tag_sc[i], sizeof(tag_sc[i]));
                if (tag_sc[i][0]) sc = tag_sc[i];
            }
            MNode *k = mchild_add(cm, col_name(id), ACT_COL_BASE + i, 0, sc);
            if (k) { k->check = tag_on_selection(id) ? 2 : 1; k->tint = col_color(id); }
        }
        mchild_add(cm, tr(STR_COL_NEW), ACT_COL_NEW, ICON_M_NEWDIR, NULL);
        // "Retirer" n'apparait que DANS une collection : ailleurs, il faudrait deviner de
        // laquelle on parle quand l'element appartient a plusieurs.
        if (col_path_id(P->dir) >= 0)
            mchild_add(cm, tr(STR_COL_REMOVE), ACT_COL_REMOVE, ICON_M_DELETE, NULL);
        cm->sep_after = 1;
    }
    // Groupe 4 : chemin.
    mroot_add(tr(STR_MENU_COPYPATH), ACT_COPYPATH, ICON_M_COPYPATH, NULL);
    // Comparer : un dossier (a retenir, ou a poser a cote du premier), ou deux pris ensemble.
    if (g_menu_is_dir) {
        FileList *cfl = pane_list(P);
        int nsel = 0, ndir = 0;
        for (int i = 0; i < cfl->count; i++)
            if (cfl->entries[i].selected) { nsel++; if (cfl->entries[i].is_dir) ndir++; }
        menu_add_compare(g_menu_path, nsel == 2 && ndir == 2);
    }
    // Compresser (zip, tar.gz) : sur des elements du DISQUE seulement (copier depuis une archive
    // vers une autre demanderait d'extraire d'abord).
    {
        char zp[1024], zi[1024];
        if (!zipops_item(g_menu_path, zp, sizeof(zp), zi, sizeof(zi)) && g_menu_path[0] && g_menu_path[0] != ':') {
            mroot_add(tr(STR_MENU_ZIP_COMPRESS), ACT_ZIP_COMPRESS, ICON_M_ZIP, NULL);
            mroot_add(tr(STR_MENU_TGZ_COMPRESS), ACT_TGZ_COMPRESS, ICON_M_ZIP, NULL);
        }
        // Une archive elle-meme : l'extraire, a cote ou dans un dossier a son nom.
        if (zipops_split(g_menu_path, zp, sizeof(zp), zi, sizeof(zi)) && !zi[0] && _stricmp(zp, g_menu_path) == 0) {
            mroot_add(tr(STR_MENU_EXTRACT_HERE), ACT_ZIP_EXTRACT_HERE, ICON_M_EXTRACT, NULL);
            // Le nom du dossier dans le libelle (borne : le libelle tient en 160 octets, et on ne
            // coupe pas au milieu d'un caractere).
            char stem[96], lbl[160], full[768];
            zip_archive_stem(g_menu_path, full, sizeof(full));   // sans ".zip", ".tar.gz"...
            const char *lf = full;
            size_t sl = strlen(lf);
            int cut = 0;
            if (sl > 60) { sl = 60; cut = 1; }
            while (sl > 0 && ((unsigned char)lf[sl] & 0xC0) == 0x80) sl--;
            memcpy(stem, lf, sl);
            stem[sl] = 0;
            if (cut) strcat_s(stem, sizeof(stem), "\xE2\x80\xA6");
            snprintf(lbl, sizeof(lbl), tr(STR_MENU_EXTRACT_TO), stem);
            mroot_add(lbl, ACT_ZIP_EXTRACT_TO, ICON_M_EXTRACT, NULL);
        }
    }
    // Raccourci .lnk : ouvrir le dossier de sa CIBLE (facon "Ouvrir l'emplacement du fichier").
    {
        size_t pl3 = strlen(g_menu_path);
        if (pl3 > 4 && _stricmp(g_menu_path + pl3 - 4, ".lnk") == 0)
            mroot_add(tr(STR_MENU_OPENTARGET), ACT_OPENTARGET, ICON_M_OPEN, NULL);
    }

    // --- Verbes du SHELL Windows (apps tierces, sous-menus, "Restaurer les versions"...) ---
    // Construits en FOND pour toute la selection (cf. menu_shell_pump) : a leur place, une ligne
    // d'attente grisee ; le verdict "introuvable" arrive avec eux.
    g_shellitem_n = 0;
    mshell_forget();
    if (g_menu_path[0] && menu_collect_selection() > 0) {
        if (g_menu_nroots > 0) g_menu_roots[g_menu_nroots - 1]->sep_after = 1;
        g_mshell_node = mroot_add(tr(STR_MENU_LOADING), ACT_INFO, 0, NULL);
        g_mshell_node->dis = 1;
        g_mshell_node->shell_cmd = g_mshell_marker = ++g_mshell_seq;
        ULONGLONG t_s0 = GetTickCount64();
        if (mshell_try_post() < 0) {   // pas de thread shell : pas de ligne d'attente qui ne finirait jamais
            g_menu_nroots--;
            mshell_forget();
        }
        t_shell = GetTickCount64() - t_s0;
    }

    // Proprietes en DERNIERE position (separateur juste au-dessus).
    if (g_menu_nroots > 0) g_menu_roots[g_menu_nroots - 1]->sep_after = 1;
    mroot_add(tr(STR_MENU_PROPERTIES), ACT_PROPERTIES, ICON_M_PROPS, sc_props);

    menu_reflatten();
    menu_compute_width(w);
    g_menu_target = ei;
    menu_place((float)g_mouse_x, (float)g_mouse_y, w, h);
    restore_arrow_cursor();   // efface le curseur d'attente laisse par les extensions shell
    {   ULONGLONG tot = GetTickCount64() - t_open;
        if (tot >= 100)
            LOG("menu: ouvert en %llu ms (dont envoi au shell %llu ms), selection %d", tot, t_shell,
                pane_sel_count(P, 1 << 30));
    }
}

// Ajoute a la racine les verbes du shell recus (g_shellitems[0..n)), dans leur ordre, separateurs
// du shell compris, sans les doublons de nos propres actions.
static void menu_add_shell_nodes(int n) {
    int started = 0;
    for (int i = 0; i < n; i++) {
        ShellMenuItem *si = &g_shellitems[i];
        if (si->cmd == -1) {                  // separateur shell -> marque le noeud precedent
            if (started && g_menu_nroots > 0) g_menu_roots[g_menu_nroots - 1]->sep_after = 1;
            continue;
        }
        if (!si->label[0]) continue;
        if (!si->submenu && is_core_verb(si->verb)) continue;  // doublon de nos actions
        started = 1;
        MNode *node = mroot_add(si->label, ACT_SHELL, 0, NULL);
        if (si->submenu) { node->is_submenu = 1; node->hsub = si->hsub; node->pos = si->pos; }
        else             node->shell_cmd = si->cmd;
        if (icons_add_bitmap_keyed(si->verb, si->hbmp, &node->u0, &node->v0, &node->u1, &node->v1)) node->img = 1;
        else if (si->verb[0]) {   // pas de bitmap fourni : icone du verbe lue au registre
            HICON hv = (HICON)shellmenu_verb_icon(si->verb);
            if (hv) {
                if (icons_add_hicon_keyed(si->verb, hv, &node->u0, &node->v0, &node->u1, &node->v1)) node->img = 1;
                DestroyIcon(hv);
            }
        }
    }
}

// Verbe de FOND a ne pas reprendre (deja fourni, ou bruit type "Affichage/Trier/Actualiser").
static int is_bg_skip_verb(const char *v) {
    if (!v || !v[0]) return 0;   // sans verbe canonique -> souvent un verbe tiers : on GARDE
    static const char *skip[] = { "paste", "pastelink", "view", "arrange", "groupby", "sortby",
                                  "refresh", "undo", "redo", "new", "properties" };
    for (int i = 0; i < (int)(sizeof(skip) / sizeof(skip[0])); i++)
        if (_stricmp(v, skip[i]) == 0) return 1;
    return 0;
}

// Menu pour un clic droit dans le VIDE (fond du dossier).
// --- Sous-menus STATIQUES du menu de fond (accordeon par categorie). Contrairement
// aux sous-menus du shell (charges a la demande via mnode_toggle), leurs enfants sont poses a la
// construction : loaded=1, mnode_toggle ne fait alors que plier/deplier. ---
// Assez large pour le sous-menu "Nouveau" : Dossier + Raccourci + tous les modeles ShellNew.
#define MCHILD_CAP (SHELLNEW_CAP + 4)

// Les extensions du shell posent leur PROPRE curseur d'attente pendant QueryContextMenu (elles
// ignorent qu'on ne dessine pas de menu Windows). Comme notre fenetre ne remet le curseur qu'au
// prochain WM_SETCURSOR -- donc au prochain mouvement de souris -- le petit rond de chargement
// restait affiche sous le pointeur immobile apres l'ouverture du menu. On le remet nous-memes.
static void restore_arrow_cursor(void) {
    SetCursor(LoadCursorW(NULL, (LPCWSTR)IDC_ARROW));
}
static MNode *mroot_sub(const char *label) {
    MNode *n = mroot_add(label, 0, 0, NULL);
    n->is_submenu = 1; n->loaded = 1;
    n->kids = arena_push_array(&g_menu_arena, MNode *, MCHILD_CAP);
    n->nkids = 0;
    return n;
}
static MNode *mchild_add(MNode *parent, const char *label, int action, unsigned int icon, const char *shortcut) {
    if (!parent || parent->nkids >= MCHILD_CAP) return NULL;
    MNode *n = mnode_new();
    snprintf(n->label, sizeof(n->label), "%s", label);
    n->action = action; n->icon = icon; n->shortcut = shortcut;
    parent->kids[parent->nkids++] = n;
    return n;
}

// Etat des PASTILLES radio du menu de fond, relu depuis le panneau actif. Appele a la
// construction ET apres chaque clic radio (le menu reste ouvert, la pastille doit suivre).
static void menu_bg_sync_radios(void) {
    // view_zoom -> mode : memes paliers que cmd_run (main.c).
    int vz = P->view_zoom;
    int vmode = (vz >= 100) ? 5 : (vz >= 65) ? 4 : (vz >= 30) ? 3 : (vz >= 20) ? 2 : (vz >= 10) ? 1 : 0;
    for (int r = 0; r < g_menu_nroots; r++) {
        MNode *root = g_menu_roots[r];
        if (!root->is_submenu) continue;
        for (int i = 0; i < root->nkids; i++) {
            MNode *n = root->kids[i];
            if (n->action >= ACT_VIEW_BASE && n->action < ACT_VIEW_BASE + 7)
                n->radio = (P->miller ? n->action == ACT_VIEW_BASE + 6 : n->action - ACT_VIEW_BASE == vmode) ? 2 : 1;
            else if (n->action >= ACT_SORT_BASE && n->action < ACT_SORT_BASE + 8) {
                int sc = n->action - ACT_SORT_BASE;
                n->radio = ((int)P->sort_col == sc) ? (P->sort_desc ? 4 : 3) : 1;
            }
            else if (n->action >= ACT_GROUP_NONE && n->action <= ACT_GROUP_SIZE)
                n->radio = (P->group_date == n->action - ACT_GROUP_NONE) ? 2 : 1;
        }
    }
}

void menu_open_for_bg(int w, int h) {
    s_menu_paste_into[0] = 0;   // le fond : on colle dans le dossier courant
    if (!g_menu_arena.base) g_menu_arena = arena_create(2 * 1024 * 1024);
    else                    arena_reset(&g_menu_arena);
    g_menu_nroots = 0;
    g_menu_tree   = 0;   // menu de fond : pas de contexte arbre
    g_menu_searchable = 1; g_menu_search[0] = 0; g_menu_cur = -1;
    menu_fill_shortcuts();
    MNode *last;

    // Structure du menu du FOND : categories en ACCORDEON
    // (Affichage / Trier par / Regrouper par), Actualiser, puis Coller (grise si presse-papiers
    // vide), les verbes shell, Nouveau, et Proprietes du dossier.
    if (!P->search_mode) {
        MNode *sub;
        sub = mroot_sub(tr(STR_CMD_VIEW));                       // Affichage : 6 modes + radio
        mchild_add(sub, tr(STR_VIEW_DETAILS), ACT_VIEW_BASE + 0, ICON_VIEWDET, sc_view[0]);
        mchild_add(sub, tr(STR_VIEW_LIST),    ACT_VIEW_BASE + 1, ICON_VIEWLIST, sc_view[1]);
        mchild_add(sub, tr(STR_VIEW_COLUMNS), ACT_VIEW_BASE + 2, ICON_VIEWCOL, sc_view[2]);
        mchild_add(sub, tr(STR_VIEW_M),       ACT_VIEW_BASE + 3, ICON_VIEWPHOTO, sc_view[3]);
        mchild_add(sub, tr(STR_VIEW_L),       ACT_VIEW_BASE + 4, ICON_VIEWPHOTO, sc_view[4]);
        mchild_add(sub, tr(STR_VIEW_XL),      ACT_VIEW_BASE + 5, ICON_VIEWPHOTO, sc_view[5]);
        mchild_add(sub, tr(STR_VIEW_MILLER),  ACT_VIEW_BASE + 6, ICON_VIEWCOL, sc_view[6]);
        sub = mroot_sub(tr(STR_MENU_SORTBY));                    // Trier par : radio + direction
        mchild_add(sub, tr(STR_COL_NAME),     ACT_SORT_BASE + SORT_NAME, 0, NULL);
        mchild_add(sub, tr(STR_COL_TYPE),     ACT_SORT_BASE + SORT_TYPE, 0, NULL);
        mchild_add(sub, tr(STR_COL_MODIFIED), ACT_SORT_BASE + SORT_DATE, 0, NULL);
        mchild_add(sub, tr(STR_COL_SIZE),     ACT_SORT_BASE + SORT_SIZE, 0, NULL);
        sub = mroot_sub(tr(STR_MENU_GROUPBY));                   // Regrouper par : Aucun / date
        mchild_add(sub, tr(STR_MENU_NONE),    ACT_GROUP_NONE, 0, NULL);
        mchild_add(sub, tr(STR_COL_MODIFIED), ACT_GROUP_DATE, 0, NULL);
        mchild_add(sub, tr(STR_COL_TYPE),     ACT_GROUP_TYPE, 0, NULL);
        mchild_add(sub, tr(STR_COL_SIZE),     ACT_GROUP_SIZE, 0, NULL);
        menu_add_compare(P->dir, 0);   // ce dossier contre un autre
        last = mroot_add(tr(STR_CMDA_REFRESH), ACT_REFRESH, 0, sc_refresh); last->sep_after = 1;
        menu_bg_sync_radios();
    }
    // CORBEILLE : rien ne s'y colle, rien ne s'y cree, et le shell n'a pas de verbes pour son
    // fond. La seule action propre au lieu est de le vider.
    if (strcmp(P->dir, BIN_PATH) == 0) {
        last = mroot_add(tr(STR_BIN_EMPTY), ACT_BIN_EMPTY, ICON_M_DELETE, NULL);
        last->dis = (pane_list(P)->count == 0);
        g_shellitem_n = 0;
        menu_reflatten();
        menu_compute_width(w);
        g_menu_target = -1;
        menu_place((float)g_mouse_x, (float)g_mouse_y, w, h);
        return;
    }
    // Coller : grise quand le presse-papiers ne contient pas de fichiers.
    last = mroot_add(tr(STR_MENU_PASTE), ACT_PASTE, ICON_M_PASTE, sc_paste_bg);
    // Des fichiers, ou des fichiers VIRTUELS (session Bureau a distance, pieces jointes...).
    last->dis = !IsClipboardFormatAvailable(CF_HDROP) && !IsClipboardFormatAvailable(RegisterClipboardFormatW(L"FileGroupDescriptorW"));

    // Verbes du FOND de dossier (Ouvrir dans le Terminal, Git Bash here, Ouvrir avec Code...).
    // On saute les sous-menus (Affichage/Trier/Nouveau = bruit) et les verbes deja fournis.
    g_shellitem_n = 0;
    if (!P->search_mode && P->dir[0]) {
        g_shellitem_n = shellmenu_build_bg(P->dir, g_shellitems,
                                           (int)(sizeof(g_shellitems) / sizeof(g_shellitems[0])));
        int started = 0;
        for (int i = 0; i < g_shellitem_n; i++) {
            ShellMenuItem *si = &g_shellitems[i];
            if (si->cmd == -1) { if (started && g_menu_nroots > 0) g_menu_roots[g_menu_nroots - 1]->sep_after = 1; continue; }
            if (!si->label[0] || si->submenu) continue;
            if (is_bg_skip_verb(si->verb)) continue;
            if (!started) { if (g_menu_nroots > 0) g_menu_roots[g_menu_nroots - 1]->sep_after = 1; started = 1; }
            MNode *node = mroot_add(si->label, ACT_SHELL, 0, NULL);
            node->shell_cmd = si->cmd;
            if (icons_add_bitmap_keyed(si->verb, si->hbmp, &node->u0, &node->v0, &node->u1, &node->v1)) node->img = 1;
            else if (si->verb[0]) {   // pas de bitmap fourni : icone du verbe lue au registre
                HICON hv = (HICON)shellmenu_verb_icon(si->verb);
                if (hv) {
                    if (icons_add_hicon_keyed(si->verb, hv, &node->u0, &node->v0, &node->u1, &node->v1)) node->img = 1;
                    DestroyIcon(hv);
                }
            }
        }
        if (started && g_menu_nroots > 0) g_menu_roots[g_menu_nroots - 1]->sep_after = 0;
    }

    // Queue du menu : | Nouveau > (Dossier / Fichier) | Proprietes du dossier.
    if (!P->search_mode) {
        if (g_menu_nroots > 0) g_menu_roots[g_menu_nroots - 1]->sep_after = 1;
        // "Nouveau" = Dossier / Raccourci, puis les MODELES du registre (ShellNew), comme
        // l'Explorateur. Les modeles portent l'icone reelle de leur type de fichier.
        MNode *nsub = mroot_sub(tr(STR_MENU_NEW));
        // Contenu fourni par le handler shell (identique a l'Explorateur) : Dossier, Raccourci,
        // separateur, puis les modeles de fichiers. On garde NOTRE "Dossier" en tete (il enchaine
        // sur le renommage inline et porte Ctrl+Maj+N) et on prend le reste du shell tel quel.
        // "Dossier" : vraie icone de dossier du shell, pas notre glyphe.
        MNode *ndir = mchild_add(nsub, tr(STR_MENU_FOLDER), ACT_NEWDIR, ICON_M_NEWDIR, sc_newdir);
        if (ndir) {
            icons_get("\\dir", 1, 0, &ndir->u0, &ndir->v0, &ndir->u1, &ndir->v1);
            ndir->img = 1; ndir->icon = 0;
        }
        ShellMenuItem nw[SHELLNEW_CAP];
        int nn = shellnew_build(P->dir, nw, SHELLNEW_CAP);
        g_shellnew_n = 0;
        int first_tpl = 1;
        for (int i = 0; i < nn; i++) {
            if (nw[i].cmd == -1) continue;                  // separateur du shell : on pose le notre
            if (!nw[i].label[0] || nw[i].submenu) continue;
            if (i == 0) continue;                           // "Dossier" du shell : remplace par le notre
            if (g_shellnew_n >= SHELLNEW_CAP) break;
            MNode *t = mchild_add(nsub, nw[i].label, ACT_NEWFROM_BASE + g_shellnew_n, ICON_M_NEWFILE, NULL);
            if (!t) break;
            // Icone : le bitmap fourni par le handler si present, sinon l'icone du TYPE deduite
            // du verbe -- le handler "Nouveau" renvoie l'extension (".docx", ".txt"...).
            if (nw[i].hbmp && icons_add_bitmap_keyed(nw[i].verb, nw[i].hbmp, &t->u0, &t->v0, &t->u1, &t->v1)) {
                t->img = 1; t->icon = 0;
            } else if (nw[i].verb[0] == '.') {
                char fake[64];
                snprintf(fake, sizeof(fake), "x%s", nw[i].verb);
                icons_get(fake, 0, 0, &t->u0, &t->v0, &t->u1, &t->v1);
                t->img = 1; t->icon = 0;
            }
            if (first_tpl && i > 1) { first_tpl = 0; }      // (le separateur suit "Raccourci")
            // On memorise aussi le VERBE (= l'extension) et le LIBELLE : c'est NOUS qui creons
            // le fichier (le handler shell refuse d'agir sans site IShellView), a partir du
            // modele ShellNew de l'extension et du nom "Nouveau <libelle><ext>".
            snprintf(g_shellnew_ext[g_shellnew_n],   sizeof(g_shellnew_ext[0]),   "%s", nw[i].verb);
            snprintf(g_shellnew_label[g_shellnew_n], sizeof(g_shellnew_label[0]), "%s", nw[i].label);
            g_shellnew_cmd[g_shellnew_n++] = nw[i].cmd;
        }
        // Separateur apres "Raccourci" (2e entree), comme l'Explorateur.
        if (nsub->nkids >= 2) nsub->kids[1]->sep_after = 1;
        nsub->sep_after = 1;
        mroot_add(tr(STR_MENU_PROPERTIES), ACT_PROPERTIES, ICON_M_PROPS, NULL);
        // Cible des "Proprietes" du fond = le DOSSIER COURANT (pas une eventuelle selection).
        snprintf(g_menu_path, sizeof(g_menu_path), "%s", P->dir);
        g_menu_is_dir = 1;
    }

    menu_reflatten();
    menu_compute_width(w);
    g_menu_target = -1;
    menu_place((float)g_mouse_x, (float)g_mouse_y, w, h);
    restore_arrow_cursor();   // efface le curseur d'attente laisse par les extensions shell
}

// Menu contextuel dans la vue virtuelle "Ce PC" : agit sur un CHEMIN (lecteur "C:\" ou objet
// shell "Ce PC"), pas sur une entree de liste. with_open=1 ajoute "Ouvrir" (navigation interne).
void menu_open_for_drive(const char *path, int with_open, int w, int h) {
    s_menu_paste_into[0] = 0;
    if (!g_menu_arena.base) g_menu_arena = arena_create(2 * 1024 * 1024);
    else                    arena_reset(&g_menu_arena);
    g_menu_nroots = 0;
    g_menu_tree   = 0;
    g_menu_searchable = 1; g_menu_search[0] = 0; g_menu_cur = -1;
    g_menu_target = -1;
    snprintf(g_menu_path, sizeof(g_menu_path), "%s", path);
    MNode *last = NULL;

    if (with_open) { last = mroot_add(tr(STR_MENU_OPEN), ACT_OPEN, ICON_M_OPEN, NULL); last->sep_after = 1; }

    // Verbes du shell pour ce chemin (Formater, Analyser, Ejecter, Epingler, Gerer...).
    g_shellitem_n = shellmenu_build(g_menu_path, g_shellitems,
                                    (int)(sizeof(g_shellitems) / sizeof(g_shellitems[0])));
    int started = 0;
    for (int i = 0; i < g_shellitem_n; i++) {
        ShellMenuItem *si = &g_shellitems[i];
        if (si->cmd == -1) { if (started && g_menu_nroots > 0) g_menu_roots[g_menu_nroots - 1]->sep_after = 1; continue; }
        if (!si->label[0]) continue;
        if (!si->submenu && is_core_verb(si->verb)) continue;   // "open" : on fournit deja notre Ouvrir
        if (!started) { if (g_menu_nroots > 0) g_menu_roots[g_menu_nroots - 1]->sep_after = 1; started = 1; }
        MNode *node = mroot_add(si->label, ACT_SHELL, 0, NULL);
        if (si->submenu) { node->is_submenu = 1; node->hsub = si->hsub; node->pos = si->pos; }
        else             node->shell_cmd = si->cmd;
        if (icons_add_bitmap_keyed(si->verb, si->hbmp, &node->u0, &node->v0, &node->u1, &node->v1)) node->img = 1;
            else if (si->verb[0]) {   // pas de bitmap fourni : icone du verbe lue au registre
                HICON hv = (HICON)shellmenu_verb_icon(si->verb);
                if (hv) {
                    if (icons_add_hicon_keyed(si->verb, hv, &node->u0, &node->v0, &node->u1, &node->v1)) node->img = 1;
                    DestroyIcon(hv);
                }
            }
    }
    if (started && g_menu_nroots > 0) g_menu_roots[g_menu_nroots - 1]->sep_after = 0;

    // Proprietes en derniere position.
    if (g_menu_nroots > 0) g_menu_roots[g_menu_nroots - 1]->sep_after = 1;
    mroot_add(tr(STR_MENU_PROPERTIES), ACT_PROPERTIES, ICON_M_PROPS, sc_props);

    menu_reflatten();
    menu_compute_width(w);
    menu_place((float)g_mouse_x, (float)g_mouse_y, w, h);
}

// Menu de l'historique de navigation (ouvert au clic sur le chevron de la barre d'outils).
// Liste la pile "precedent" du plus recent au plus ancien ; clic -> navigation vers le chemin.
void menu_open_for_recent(Pane *pane, float mx, float my, int w, int h) {
    s_menu_paste_into[0] = 0;
    int n = 0;
    for (int i = pane->back_n - 1; i >= 0 && n < MENU_MAX; i--, n++) {
        snprintf(g_menu_paths[n], sizeof(g_menu_paths[n]), "%s", pane->back[i]);
        // Libelle = dernier composant du chemin (concis), ou le chemin entier si racine.
        const char *p = pane->back[i], *name = p;
        for (const char *q = p; *q; q++) if ((*q == '\\' || *q == '/') && q[1]) name = q + 1;
        snprintf(g_menu_labels[n], sizeof(g_menu_labels[n]), "%s", name[0] ? name : p);
        g_menu_items[n] = (MenuItem){ g_menu_labels[n], ACT_NAV_RECENT };
    }
    if (n == 0) return;   // pas d'historique -> rien a ouvrir
    g_menu_count  = n;
    g_menu_target = -1;
    g_menu_searchable = 0;   // menu simple (historique) : pas de champ de recherche
    menu_compute_width(w);
    menu_place(mx, my, w, h);
}

// Popup du bouton "..." a droite du fil d'Ariane : raccourcis d'actions de PANNEAU et
// bascules d'affichage rapides. Cinq blocs. Les bascules montrent leur etat par une CASE a
// cocher et gardent le menu ouvert (traitees dans menu_activate) ; les actions le ferment.
void menu_open_for_path(Pane *pane, float mx, float my, int w, int h) {
    s_menu_paste_into[0] = 0;
    int n = 0;
    MenuItem *it;
    // Raccourcis : demandes a la table des commandes quand la commande existe (le libelle suit
    // alors un remappage), formates a la volee sinon -- dans les deux cas les noms de touches
    // sont traduits, "Ctrl" devenant "Strg" en allemand.
    static char k_sub[40], k_insp[40], k_sr[40], k_sb[40], k_nt[40], k_ct[40], k_opt[40], k_hid[40];
    command_combo(MODK_CTRL, 'E', k_sub, sizeof(k_sub));
    command_combo(0, VK_SPACE, k_insp, sizeof(k_insp));
    command_shortcut_id("panel.splitv", k_sr, sizeof(k_sr));
    command_shortcut_id("panel.splith", k_sb, sizeof(k_sb));
    command_combo(MODK_CTRL, 'T', k_nt, sizeof(k_nt));
    command_combo(MODK_CTRL, 'W', k_ct, sizeof(k_ct));
    command_shortcut_id("ui.options", k_opt, sizeof(k_opt));
    command_combo(MODK_CTRL, 'H', k_hid, sizeof(k_hid));

    it = &g_menu_items[n++];
    *it = (MenuItem){ tr(STR_PATH_SUBFOLDERS), ACT_PATH_SUBFOLDERS, ICON_M_SEARCH, k_sub };
    it->check = pane->search_mode ? 2 : 1;
    it = &g_menu_items[n++];
    *it = (MenuItem){ tr(STR_PATH_INSPECTOR), ACT_PATH_INSPECTOR, ICON_M_PROPS, k_insp };
    it->check = inspector_is_open() ? 2 : 1;
    it->sep_after = 1;

    it = &g_menu_items[n++];
    *it = (MenuItem){ tr(STR_PATH_SPLITRIGHT), ACT_PATH_SPLIT_RIGHT, ICON_CHEVRON_RIGHT, k_sr };
    it = &g_menu_items[n++];
    *it = (MenuItem){ tr(STR_PATH_SPLITBOTTOM), ACT_PATH_SPLIT_BOTTOM, ICON_CHEVRON_DOWN, k_sb };
    it->sep_after = 1;

    it = &g_menu_items[n++];
    *it = (MenuItem){ tr(STR_PATH_NEWTAB), ACT_PATH_NEWTAB, ICON_ADD, k_nt };
    it = &g_menu_items[n++];
    *it = (MenuItem){ tr(STR_PATH_CLOSETAB), ACT_PATH_CLOSETAB, ICON_CANCEL, k_ct };
    it->sep_after = 1;

    it = &g_menu_items[n++];
    *it = (MenuItem){ tr(STR_HAM_OPTIONS), ACT_PATH_OPTIONS, ICON_M_PROPS, k_opt };
    it = &g_menu_items[n++];
    *it = (MenuItem){ tr(STR_PATH_EXPLORER), ACT_PATH_EXPLORER, ICON_M_OPEN };
    it = &g_menu_items[n++];
    *it = (MenuItem){ tr(STR_PATH_CONSOLE), ACT_PATH_CONSOLE, ICON_M_NEWFILE };
    it->sep_after = 1;

    // Bascules d'AFFICHAGE : memes globaux que le popup Options, et desormais les MEMES libelles
    // -- c'est le meme reglage vu de deux endroits, le renommer doit les suivre tous les deux.
    it = &g_menu_items[n++];
    *it = (MenuItem){ tr(STR_OPTL_SHOW_EXT), ACT_PATH_EXT };
    it->check = g_show_ext ? 2 : 1;
    it = &g_menu_items[n++];
    *it = (MenuItem){ tr(STR_OPTL_HIDDEN_FILES), ACT_PATH_HIDDEN, 0, k_hid };
    it->check = g_show_hidden ? 2 : 1;
    it = &g_menu_items[n++];
    *it = (MenuItem){ tr(STR_OPTL_SYSTEM_FILES), ACT_PATH_SYSTEM };
    it->check = g_show_system ? 2 : 1;
    // Grisee tant que les fichiers caches sont masques : les entrees systeme portent presque
    // toujours AUSSI l'attribut cache, la bascule seule n'aurait donc aucun effet visible.
    it->dis = !g_show_hidden;
    it = &g_menu_items[n++];
    *it = (MenuItem){ tr(STR_PATH_TRACKRECENTS), ACT_PATH_RECENTS };
    it->check = g_recents_track ? 2 : 1;
    it = &g_menu_items[n++];
    *it = (MenuItem){ tr(STR_OPTL_SORT_RECENTS), ACT_PATH_SORTRECENTS };
    it->check = 1;
    it->dis   = 1;   // pas encore implemente (demande un suivi de recence par fichier)

    g_menu_count  = n;
    g_menu_target = -1;
    g_menu_tree   = 0;
    g_menu_searchable = 0;   // menu court : pas de champ de recherche
    snprintf(g_menu_path, sizeof(g_menu_path), "%s", pane->dir);   // cible des actions
    g_menu_is_dir = 1;
    menu_compute_width(w);
    menu_place(mx, my, w, h);
}

// Menu de selection de langue (ouvert au clic sur la ligne "Langue" de la sidebar).
// Chaque item = nom natif de la langue + action ACT_LANG_BASE + index.
void menu_open_for_lang(float mx, float my, int w, int h) {
    s_menu_paste_into[0] = 0;
    int n = LANG_COUNT < MENU_MAX ? LANG_COUNT : MENU_MAX;
    for (int l = 0; l < n; l++)
        g_menu_items[l] = (MenuItem){ i18n_lang_label((Lang)l), ACT_LANG_BASE + l };
    g_menu_count  = n;
    g_menu_target = -1;
    g_menu_searchable = 0;   // menu simple (langues) : pas de champ de recherche
    menu_compute_width(w);
    menu_place(mx, my, w, h);
}

// Theme courant.
