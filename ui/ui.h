#ifndef UI_H
#define UI_H

#include "arena.h"
#include "renderer.h"   // pour Shape (aucune dependance OpenGL ici)

// Sens de placement des enfants dans un Box.
typedef enum UiAxis {
    UI_AXIS_X = 0,   // les enfants s'empilent horizontalement
    UI_AXIS_Y = 1    // les enfants s'empilent verticalement
} UiAxis;

// Un Box : un noeud de l'arbre d'UI d'UNE frame. Cree dans l'arene de frame,
// jete au reset suivant. C'est l'immediate-mode : pas de widget persistant.
typedef struct Box Box;
struct Box {
    // --- configuration (remplie a la construction) ---
    float  w, h;          // taille demandee, en pixels
    float  r, g, b, a;    // couleur de fond (a == 0 => aucun fond dessine)
    float  radius;        // rayon des coins
    UiAxis axis;          // sens de placement des enfants
    float  pad;           // marge interieure
    float  gap;           // espace entre deux enfants

    // --- resultat du layout (calcule a la volee) ---
    float  x, y;          // position absolue en pixels (haut-gauche)
    float  clip_x, clip_y, clip_w, clip_h;   // zone de decoupe heritee du parent

    // --- arbre ---
    Box *parent;
    Box *first_child;
    Box *last_child;
    Box *next_sibling;
};

// Contexte de construction d'une frame d'UI.
typedef struct UiContext {
    Arena *arena;     // arene de frame ou vivent les Box
    Box   *root;
    Box   *current;   // parent courant (sommet de la pile)
} UiContext;

// Demarre une frame : cree le Box racine couvrant le rectangle donne.
void ui_begin(UiContext *ui, Arena *arena, float x, float y, float w, float h);

// Cree un enfant du parent courant (place par flow), le rend courant, et le renvoie.
// On regle ses proprietes via le pointeur retourne (couleur, axis, pad...).
Box *ui_push(UiContext *ui, float w, float h);

// Comme ui_push mais a une position ABSOLUE (ignore le flow). Utile pour le scroll.
Box *ui_push_at(UiContext *ui, float x, float y, float w, float h);

// Revient au parent.
void ui_pop(UiContext *ui);

// Termine la frame.
void ui_end(UiContext *ui);

// Parcourt l'arbre et emet une Shape par Box colore, dans l'arene.
// Renvoie le tableau (contigu) et son nombre via out_count.
Shape *ui_emit_shapes(UiContext *ui, Arena *arena, int *out_count);

// --- Flux de formes d'une passe de rendu ---
// Une fois l'emission commencee, une arene ne recoit QUE des Shape (invariant de l'arene de
// frame). Le nombre de formes se LIT donc dans sa position : on ne l'additionne plus a la main
// a chaque push. Un oubli faisait perdre des formes ; un ajout de trop (celles d'une AUTRE
// arene) faisait lire au renderer au-dela de la fin du tableau -- fantomes, voire plantage.
typedef struct ShapeStream { Arena *arena; size_t start; } ShapeStream;
void   shape_stream_begin(ShapeStream *s, Arena *a);   // retient le debut, aligne pour des Shape
int    shape_stream_count(const ShapeStream *s);       // formes poussees depuis le debut
Shape *shape_stream_base(const ShapeStream *s);        // le tableau contigu
// 0 si la position ne tombe pas sur une forme entiere : quelqu'un a pousse autre chose qu'une
// Shape pendant l'emission, et tout ce qui suit est decale.
int    shape_stream_whole(const ShapeStream *s);

// --- Helpers de scroll (logique pure, testable) ---

// Borne `scroll` dans [0, max] ou max = content_h - viewport_h (>= 0).
float ui_clamp_scroll(float scroll, float content_h, float viewport_h);

// Facteur applique a TOUS les rayons de coin emis (1 = rayons nominaux, 0 = angles vifs).
// Expose comme un reglage du module plutot qu'un global d'application : ui.c n'a aucune
// dependance, et on tient a l'y garder. Ne touche PAS push_line, qui detourne les champs de
// rayon pour transporter les extremites du segment.
void ui_set_corner_radius_scale(float s);

// Calcule la plage de lignes visibles (avec une petite marge) pour la virtualisation.
void  ui_visible_range(float scroll, float viewport_h, float row_h, int count,
                       int *out_first, int *out_vis_count);

// Renvoie le scroll minimal pour que la ligne `index` soit entierement visible.
float ui_scroll_to_reveal(float scroll, float viewport_h, float row_h, int index);

// --- Helpers de split vertical (logique pure, testable) ---

// Borne un ratio de split dans [lo, hi].
float ui_split_clamp_ratio(float ratio, float lo, float hi);

// Largeur du panneau GAUCHE d'un split vertical : `content_w` reparti entre deux
// panneaux separes par `div_w`, le gauche prenant `ratio` de l'espace utile, en
// garantissant au moins `min_pane` de chaque cote (si la place le permet).
float ui_split_left_width(float content_w, float div_w, float ratio, float min_pane);

// Zone de depot d'un drag dans le rectangle (x,y,w,h) selon (mx,my) : renvoie
// 0=centre, 1=gauche, 2=droite, 3=haut, 4=bas. `band` = epaisseur des bandes de
// bord (fraction 0..0.5) ; au-dela c'est le centre.
int ui_drop_zone(float x, float y, float w, float h, float mx, float my, float band);

// --- Primitives de dessin immediate-mode : poussent UNE Shape dans l'arene `a`, renvoient 1
// si la shape est visible (0 = entierement clippee, rien n'est pousse).
// (Le rendu accumule les Shapes puis les envoie au GPU en un batch ; cf. renderer.c.)

// Culling/clamping CPU d'une shape contre son rect de clip : renvoie 0 si entierement
// hors clip (a jeter), sinon 1 apres avoir REDUIT le rectangle a sa partie visible
// (UV ajustees au prorata). Les coins arrondis ne sont jamais reduits (le SDF du shader
// a besoin du rectangle original) ; le test de clip du fragment shader reste le filet.
int shape_clip_clamp(Shape *s);

// Rectangle arrondi plein (meme rayon aux 4 coins), couleur (r,g,b,al), clip (cx,cy,cw,ch).
int push_rect(Arena *a, float x, float y, float w, float h,
              float r, float g, float b, float al, float radius,
              float cx, float cy, float cw, float ch);

// SEGMENT antialise de (x0,y0) a (x1,y1), epaisseur `t`, bouts ronds (SDF capsule, n'importe
// quel angle). Sert aux traits diagonaux nets : V du marque-page, coches, fleches custom...
int push_line(Arena *a, float x0, float y0, float x1, float y1, float t,
              float r, float g, float b, float al,
              float cx, float cy, float cw, float ch);

// Comme push_rect mais avec un rayon PAR COIN (tl, tr, br, bl) -- ex. onglet arrondi en haut.
int push_rect4(Arena *a, float x, float y, float w, float h,
               float r, float g, float b, float al,
               float rtl, float rtr, float rbr, float rbl,
               float cx, float cy, float cw, float ch);

// Icone (shape texturee sur l'atlas d'icones) carree de cote `sz`, coords UV (u0..v1).
int push_icon(Arena *a, float x, float y, float sz,
              float u0, float v0, float u1, float v1,
              float cx, float cy, float cw, float ch);

// Miniature (atlas des MINIATURES, vue grille) : rectangle w*h (aspect libre), UV (u0..v1).
int push_thumb(Arena *a, float x, float y, float w, float h,
               float u0, float v0, float u1, float v1,
               float cx, float cy, float cw, float ch);

// OMBRE portee sous le rect (x,y,w,h) de coins `radius` : halo noir doux d'opacite
// `alpha` qui s'estompe sur `blur` px. A emettre AVANT le fond (l'ombre passe dessous).
// Contour au TRAIT d'un rect arrondi (rayons par coin, epaisseur t, centre sur le bord).
int push_ring4(Arena *a, float x, float y, float w, float h,
               float r, float g, float b, float al,
               float rtl, float rtr, float rbr, float rbl, float t,
               float cx, float cy, float cw, float ch);

int push_shadow(Arena *a, float x, float y, float w, float h,
                float radius, float blur, float alpha,
                float cx, float cy, float cw, float ch);

#endif // UI_H
