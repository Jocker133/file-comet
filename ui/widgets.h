#ifndef WIDGETS_H
#define WIDGETS_H

// Widgets de dessin immediate-mode de plus haut niveau que les primitives de ui.c (push_rect...).
// Ils emettent des Shapes dans une arene et, pour certains, lisent l'etat de frame (souris) pour
// le survol/clic. Le rendu reste immediate : aucun widget persistant. Extrait de main.c.

#include "arena.h"
#include "theme.h"
#include "font.h"    // Font (police de la coche)   // Theme, Color
#include "metrics.h" // echelle de l'interface (UI_PAD_CARD, UI_H_MENU_ROW...)

// --- CARTE : la surface de tout ce qui flotte (popups, menus, palettes, dialogues) ---------------
// Ombre, bordure fine, fond en retrait d'un pixel. Les valeurs vivent dans un STYLE, une
// "elevation" : plus une surface est haute (palette centrale, dialogue), plus son ombre est
// large. Un appelant choisit son niveau, il ne regle plus de nombres -- c'est ce qui garde
// toutes les surfaces coherentes entre elles.
typedef struct CardShadow { float dy, blur, alpha; } CardShadow;
typedef struct CardStyle {
    float      radius;          // rayon exterieur, en px LOGIQUES (multiplie par `scale`)
    int        nshadow;         // couches d'ombre, de la plus large a la plus serree
    CardShadow shadow[3];       // decalage vertical et flou en px logiques ; opacite 0..1
    float      border_alpha;    // bordure = th->text_faint a cette opacite
} CardStyle;

extern const CardStyle CARD_TIP;       // petite bulle a l'interieur d'un popup
extern const CardStyle CARD_POPUP;     // menus deroulants, listes, petites confirmations
extern const CardStyle CARD_PALETTE;   // palettes centrales (Aller a, commandes, Options)
extern const CardStyle CARD_DIALOG;    // grands panneaux, info-bulle riche
extern const CardStyle CARD_MENU;      // menu contextuel : ombre en trois couches

// Rectangle CERCLE : contour `edge` d'un pixel physique, puis fond `fill` en retrait d'un pixel, au
// rayon diminue d'autant -- les deux arrondis restent concentriques, le contour garde la meme
// epaisseur dans les coins. Renvoie le nombre de shapes emises (0 a 2).
int push_rect_outlined(Arena *a, float x, float y, float w, float h, Color edge, Color fill,
                       float radius, float cx, float cy, float cw, float ch);

// Emet une carte de `st` sur (x, y, w, h) : ombre(s), bordure, fond `bg`. Rayon et ombres
// suivent l'echelle de l'ecran (g_dpi_scale) ; la bordure reste UN pixel physique, nette.
// `opacity` multiplie tout (fondu d'ouverture ; 1 sinon). Renvoie le nombre de shapes emises.
int push_card(Arena *a, const Theme *th, const CardStyle *st,
              float x, float y, float w, float h, Color bg, float opacity,
              float cx, float cy, float cw, float ch);

// --- BOUTON : fond, etat et couleur du contenu ---------------------------------------------------
// Comme la carte, un bouton prend un STYLE au lieu de nombres. La couleur de survol suit une regle
// unique : BLEU dans la fenetre (barre d'outils, groupes), GRIS dans une carte (meme teinte que
// les lignes des popups), ROUGE pour fermer une carte. L'etat ACTIF est toujours la pastille bleue.
typedef enum { BTN_HOVER_ACCENT, BTN_HOVER_NEUTRAL, BTN_HOVER_DANGER } BtnHover;
// Fond AU REPOS : aucun (le bouton n'apparait qu'au survol), ou plein -- les boutons d'un
// dialogue, qu'on doit voir avant de les survoler.
typedef enum { BTN_FILL_NONE, BTN_FILL_ACCENT, BTN_FILL_SUBTLE } BtnFill;
typedef struct ButtonStyle {
    float    inset_x, inset_y;   // retrait de la pastille dans la cellule, px logiques
    float    radius;             // px logiques
    BtnHover hover;
    int      quiet;              // contenu adouci au repos, fonce au survol (bouton pose dans une carte)
    BtnFill  fill;
    // Agit au RELACHEMENT, et seulement s'il a lieu sur le bouton : l'appui ne fait qu'armer.
    // Appuyer, se raviser, glisser ailleurs et lacher n'a rien fait -- comme les boutons de
    // la fenetre. Pour ce qu'on ne rattrape pas d'un geste : fermer une carte.
    int      on_release;
} ButtonStyle;

extern const ButtonStyle BTN_TOOLBAR;      // barre d'outils : la cellule entiere s'allume
extern const ButtonStyle BTN_SEGMENT;      // bouton d'un groupe encadre : pastille en retrait
extern const ButtonStyle BTN_CARD;         // bouton pose dans une carte (palette, popup)
extern const ButtonStyle BTN_CARD_CLOSE;   // fermer, dans une carte
extern const ButtonStyle BTN_PRIMARY;      // action principale d'un dialogue : plein, accent
extern const ButtonStyle BTN_SECONDARY;    // autre action d'un dialogue : plein, discret

// --- FOCUS CLAVIER ----------------------------------------------------------------------------
// Mode immediat : chaque element focusable se DECLARE a chaque frame, dans l'ordre de lecture,
// avec un identifiant stable (FocusId, 0 = non focusable). Tab / Maj+Tab font circuler le focus
// dans l'ordre de la frame precedente ; Entree / Espace activent l'element qui l'a.
typedef unsigned int FocusId;
void    focus_frame_begin(void);
void    focus_frame_end(void);
int     focus_item(FocusId id);       // declare l'element ; 1 s'il a le focus
void    focus_set(FocusId id);        // donne le focus (0 : personne)
FocusId focus_get(void);
void    focus_key_tab(int backwards); // touche Tab
int     focus_key_activate(void);     // Entree / Espace : 1 si un element l'a recue
int     focus_activated(FocusId id);  // l'element `id` a ete active au clavier cette frame
// Anneau de focus autour de la cellule (x, y, w, h) de rayon `radius` (px logiques).
int     focus_ring(Arena *a, const Theme *th, float x, float y, float w, float h, float radius,
                   float clx, float cly, float clw, float clh);

enum { BTN_ACTIVE = 1, BTN_DISABLED = 2 };   // drapeaux d'entree
enum { BTN_HOVERED = 1, BTN_CLICKED = 2 };   // bits de retour

// Fond et etat d'un bouton sur la cellule (x, y, w, h). Un bouton INDISPONIBLE ne s'allume pas et
// ne repond pas : une commande qui s'eclaire sous le curseur promet une action. *content recoit la
// couleur du contenu (glyphe, texte, dessin) selon l'etat. `opacity` multiplie tout (fondu).
// Les shapes s'ajoutent a *cnt si cnt != NULL (compte indicatif : chaque bande se compte par sa
// position, cf. ShapeStream). `id` != 0 : bouton focusable (anneau de focus, et Entree /
// Espace le cliquent quand il a le focus). Renvoie BTN_HOVERED | BTN_CLICKED.
int button_frame(Arena *a, const Theme *th, const ButtonStyle *st,
                 float x, float y, float w, float h, int flags, float opacity,
                 float clx, float cly, float clw, float clh, int *cnt, Color *content,
                 FocusId id);

// Le geste "arme a l'appui, agit au relachement dessus" (cf. ButtonStyle.on_release) pour un
// bouton dessine ou teste A LA MAIN. `key` : identifiant stable et non nul ; `hov` : la souris est
// sur le bouton. L'appui sur le bouton est consomme (g_click remis a zero). Renvoie 1 a la frame
// du relachement, s'il a lieu sur le bouton arme.
int button_press_release(unsigned key, int hov);

// Bouton a GLYPHE de la police `f`, centre, de `glyph_px` pixels (0 = 65 % de la hauteur).
int button_icon(Arena *a, Font *f, const Theme *th, const ButtonStyle *st,
                float x, float y, float w, float h, unsigned int cp, float glyph_px,
                int flags, float opacity, float clx, float cly, float clw, float clh, int *cnt,
                FocusId id);

// Bouton TEXTE, centre.
int button_text(Arena *a, Font *f, const Theme *th, const ButtonStyle *st,
                float x, float y, float w, float h, const char *txt,
                int flags, float opacity, float clx, float cly, float clw, float clh, int *cnt,
                FocusId id);

// --- LIGNE DE MENU ---
// Une seule geometrie pour les menus et les listes deroulantes, celle du menu de colonnes, relevee
// au pixel (constantes UI_MENU_* et UI_H_MENU_*, metrics.h). Le menu occupe (x, w) ; chaque ligne
// fait UI_H_MENU_ROW de haut, chaque separateur UI_H_MENU_SEP. Le kit dessine le fond et le
// separateur, et donne les abscisses ; le CONTENU (icone, libelle, raccourci, case, chevron) reste
// au site, parce qu'il varie d'un menu a l'autre.
enum { MENU_LIT = 1, MENU_DISABLED = 2, MENU_SOFT = 4 };   // drapeaux de menu_row
// Fond de la ligne (y, h). MENU_LIT : surlignage plein d'accent (survol, ou ligne courante au
// clavier). MENU_SOFT : survol adouci (liste de valeurs : la valeur courante est allumee, le
// survol reste discret). MENU_DISABLED : jamais allumee. Renvoie la couleur du CONTENU : blanc sur
// l'accent, text_faint indisponible, text sinon. `opacity` multiplie tout (fondu).
Color menu_row(Arena *a, const Theme *th, float x, float w, float y, float h, int flags,
               float opacity, float clx, float cly, float clw, float clh, int *cnt);
// La souris est-elle sur la ligne (y, h) du menu (x, w) ?
int   menu_row_hover(float x, float w, float y, float h);
// Filet du separateur dont le bandeau (UI_H_MENU_SEP) commence en y.
void  menu_sep(Arena *a, const Theme *th, float x, float w, float y, float opacity,
               float clx, float cly, float clw, float clh, int *cnt);
float menu_icon_x(float x);                 // debut de la cellule d'icone (largeur UI_MENU_ICON_W)
float menu_label_x(float x, int icons);     // libelle ; `icons` : le menu a une colonne d'icones
float menu_right_x(float x, float w);       // bord droit du contenu

// Cadre d'un GROUPE de boutons (BTN_SEGMENT) : trait fin, fond de la barre.
void button_group(Arena *a, const Theme *th, float x, float y, float w, float h,
                  float clx, float cly, float clw, float clh, int *cnt);

// Bouton de barre d'outils (fond au survol + glyphe centre). Ajoute ses shapes a *pcount,
// renvoie 1 s'il est clique cette frame (seulement si `enabled`). clx..clh = rect de clip.
int toolbar_button(const Theme *th, float x, float y, float bw, float bh,
                   unsigned int icon_cp, int enabled,
                   float clx, float cly, float clw, float clh, int *pcount);

// Case a cocher de cote `sz` : cochee -> fond accent + coche ; sinon -> anneau fin. Renvoie le nb de shapes.
// `f` : police d'ou vient le glyphe de COCHE. Elle doit etre celle de la PASSE DE RENDU qui
// dessinera la shape (g_font pour le contenu de frame, g_menu_font pour les menus) -- une
// coche prise dans l'autre atlas sort en glyphe arbitraire, les UV ne s'y rapportant pas.
int push_checkbox(Font *f, float x, float y, float sz, int checked, const Theme *th,
                  float clx, float cly, float clw, float clh);

// --- INTERRUPTEUR ---
// Piste en pilule (UI_W_SWITCH x UI_H_SWITCH) posee en (x, y) sur un fond `bg` : allumee =
// accent, eteinte = fond de controle cerne d'un lisere. Pouce rond centre dans l'arrondi du bout,
// avec une coche (allume) ou une croix (eteint). Dessin seul : le clic appartient a l'appelant
// (dans les Options, toute la ligne bascule). `hot` : la souris est SUR l'interrupteur (le pouce
// grossit). `t` : position ANIMEE du pouce, de 0 (eteint) a 1 (allume), `grow` : grossissement
// anime, gardes par l'appelant, un couple par interrupteur -- comme le decalage d'une
// ScrollView. Hors de [0, 1] (-1 a l'ouverture), ils se calent sans glisser : un interrupteur
// ne s'anime pas a sa premiere apparition. NULL : pas d'animation.
void toggle_switch(Arena *a, const Theme *th, float x, float y, int on, int hot, float *t, float *grow,
                   Color bg, float opacity, float clx, float cly, float clw, float clh, int *cnt);
// Sa CASE : le pouce seul, sans la piste, de diametre `sz` (coche allume, croix eteint) -- une
// case a cocher de la meme famille, pour les listes de choix. `hot` : la ligne est survolee (le
// pouce grossit).
void switch_box(Arena *a, const Theme *th, float x, float y, float sz, int on, int hot,
                Color bg, float opacity, float clx, float cly, float clw, float clh, int *cnt);

// --- PAS-A-PAS ---
// Un bloc cerne [ - | valeur | + ] de hauteur UI_H_STEPPER pose en (x, y) sur le fond `bg`,
// large de stepper_box_w(f, val). Un bouton s'eclaire sous la souris et passe a l'accent
// tant qu'on l'appuie (`held` : bouton gauche tenu). `hot` : la ligne accepte la souris.
// `anim` : 4 flottants gardes par l'appelant (survol et appui de chaque bouton, partant de 0).
// Renvoie le bouton sous la souris : 0 = -, 1 = +, -1 = aucun ; le clic appartient a l'appelant.
float stepper_box_w(Font *f, const char *val);
int   stepper_box(Arena *a, Font *f, const Theme *th, float x, float y, const char *val, int hot, int held,
                  float *anim, Color bg, float opacity, float clx, float cly, float clw, float clh, int *cnt);

// --- CURSEUR A GLISSER ---
// Piste UI_W_SLIDER x UI_H_SLIDER posee en x, centree sur cy, remplie d'accent jusqu'a la
// poignee placee a `frac` (0..1). Sous la souris ou saisie (`drag`), la poignee s'eclaircit et
// une bulle montre `val` au-dessus d'elle. `anim` : 2 flottants gardes par l'appelant (position
// affichee, -1 au depart ; bulle, 0). Renvoie 2 = souris sur la poignee, 1 = sur la piste,
// 0 = ailleurs ; saisir et deplacer appartiennent a l'appelant. La bulle peut deborder au-dessus
// du clip, jusqu'a `bubble_top` (la poignee d'une premiere ligne la pousserait hors de vue).
int slider_box(Arena *a, Font *f, const Theme *th, float x, float cy, float frac, const char *val,
               int hot, int drag, float *anim, Color bg, float opacity,
               float clx, float cly, float clw, float clh, float bubble_top, int *cnt);

// --- FLECHE "REMETTRE PAR DEFAUT" ---
// Dessinee centree en (cx, cy) ; `hot` : la souris est sur sa zone (UI_W_RESET x UI_H_RESET),
// qui prend alors un fond. Dessin seul : le clic appartient a l'appelant.
int reset_icon(Arena *a, const Theme *th, float cx, float cy, int hot, Color bg, float opacity,
               float clx, float cly, float clw, float clh, int *cnt);

// Tronque `src` (UTF-8) pour tenir dans `maxw` px ; ajoute "..." si coupe. Ecrit dans out (cap octets).
// name_ellide mesure dans la police principale (g_font), text_ellide dans la police `f` -- celle
// qui dessinera le texte, sans quoi la coupe tombe a cote.
void name_ellide(char *out, int cap, const char *src, float maxw);
void text_ellide(Font *f, char *out, int cap, const char *src, float maxw);

// Icone "loupe" (recherche) dessinee a la main (anneau + manche). Renvoie le nb de shapes.
int push_search_icon(Arena *a, float x, float y, float sz, Color c, Color bg,
                     float cx, float cy, float cw, float ch);

// Icone "arborescence" (recherche recursive) dessinee a la main. Renvoie le nb de shapes.
int push_tree_icon(Arena *a, float x, float y, float sz, Color c,
                   float cx, float cy, float cw, float ch);

// Fleche de navigation FINE (tige 2px + tete chevron a 45 deg).
// dir : 0 = gauche, 1 = droite, 2 = haut. (cx, cy) = centre. Renvoie le nb de shapes.
int draw_nav_arrow(Arena *a, float cx, float cy, int dir, Color ink,
                   float clx, float cly, float clw, float clh);

// Croix fine (2 diagonales ~9x9, trait ~1.3px). Renvoie le nb de shapes.
int draw_cross_icon(Arena *a, float cx, float cy, Color ink,
                    float clx, float cly, float clw, float clh);

// --- DIALOGUE ---
// En-tete d'un dialogue : pastille d'icone a gauche (accent adouci, glyphe a l'accent), titre et
// sous-titre a cote, tronques a la largeur `w`. Tout dans la police `f`, sur l'arene `a` (celle
// de sa passe). Renvoie la hauteur occupee.
float dialog_header(Arena *a, Font *f, const Theme *th, float x, float y, float w, unsigned int icon,
                    const char *title, const char *sub,
                    float clx, float cly, float clw, float clh, int *cnt);
float dialog_header_h(Font *f);   // sa hauteur, connue avant de dessiner (taille de la carte)

// Pied d'un dialogue : l'action principale contre le bord droit `rx`, la secondaire a sa gauche.
// `primary_flags` : BTN_DISABLED tant que l'action n'a pas de sens. *left recoit le bord gauche du
// groupe (ce qui reste a gauche est a l'appelant). Renvoie 1 = principale cliquee, 2 = secondaire.
int dialog_buttons(Arena *a, Font *f, const Theme *th, float rx, float y, float bh,
                   const char *primary, int primary_flags, const char *secondary,
                   float clx, float cly, float clw, float clh, int *cnt, float *left);

// Spinner anime "chase dots" (8 points tournants). `tick` = millisecondes. Renvoie le nb de shapes.
int push_spinner(Arena *a, float cx_, float cy_, float radius, Color c, unsigned tick,
                 float clx, float cly, float clw, float clh);

#endif // WIDGETS_H
