#include "ui.h"

// Facteur global des rayons de coin (cf. ui_set_corner_radius_scale dans ui.h).
static float g_radius_scale = 1.0f;
void ui_set_corner_radius_scale(float s) { g_radius_scale = (s < 0.0f) ? 0.0f : s; }


// Alloue un Box dans l'arene et le remet a zero (l'arene ne nettoie pas au reset).
static Box *box_alloc(Arena *a) {
    Box *b = arena_push_struct(a, Box);
    *b = (Box){0};
    b->axis = UI_AXIS_Y;   // empilement vertical par defaut
    return b;
}

// Intersection de deux rectangles (resultat dans out_*). Largeur/hauteur >= 0.
static void rect_intersect(float ax, float ay, float aw, float ah,
                           float bx, float by, float bw, float bh,
                           float *ox, float *oy, float *ow, float *oh) {
    float x1  = ax > bx ? ax : bx;
    float y1  = ay > by ? ay : by;
    float ax2 = ax + aw, bx2 = bx + bw;
    float ay2 = ay + ah, by2 = by + bh;
    float x2  = ax2 < bx2 ? ax2 : bx2;
    float y2  = ay2 < by2 ? ay2 : by2;
    *ox = x1;
    *oy = y1;
    *ow = (x2 > x1) ? x2 - x1 : 0.0f;
    *oh = (y2 > y1) ? y2 - y1 : 0.0f;
}

void ui_begin(UiContext *ui, Arena *arena, float x, float y, float w, float h) {
    ui->arena = arena;

    Box *root = box_alloc(arena);
    root->x = x;
    root->y = y;
    root->w = w;
    root->h = h;
    root->clip_x = x; root->clip_y = y;   // la racine n'est bornee que par elle-meme
    root->clip_w = w; root->clip_h = h;

    ui->root    = root;
    ui->current = root;
}

Box *ui_push(UiContext *ui, float w, float h) {
    Box *parent = ui->current;

    Box *b = box_alloc(ui->arena);
    b->w = w;
    b->h = h;
    b->parent = parent;

    // Placement par flow : on se range apres le dernier frere, le long de l'axe
    // du parent. Le parent connaissant deja son rectangle, c'est immediat (1 passe).
    if (parent->axis == UI_AXIS_Y) {
        b->x = parent->x + parent->pad;
        b->y = parent->last_child
             ? parent->last_child->y + parent->last_child->h + parent->gap
             : parent->y + parent->pad;
    } else {
        b->y = parent->y + parent->pad;
        b->x = parent->last_child
             ? parent->last_child->x + parent->last_child->w + parent->gap
             : parent->x + parent->pad;
    }

    // Le clip de l'enfant = intersection du clip du parent et du rectangle du parent.
    // Ainsi un enfant ne peut jamais deborder hors de son parent.
    rect_intersect(parent->clip_x, parent->clip_y, parent->clip_w, parent->clip_h,
                   parent->x, parent->y, parent->w, parent->h,
                   &b->clip_x, &b->clip_y, &b->clip_w, &b->clip_h);

    // Chainage dans la liste d'enfants du parent.
    if (parent->last_child) parent->last_child->next_sibling = b;
    else                    parent->first_child = b;
    parent->last_child = b;

    ui->current = b;
    return b;
}

Box *ui_push_at(UiContext *ui, float x, float y, float w, float h) {
    Box *parent = ui->current;
    Box *b = box_alloc(ui->arena);
    b->w = w;
    b->h = h;
    b->x = x;            // position absolue, pas de flow
    b->y = y;
    b->parent = parent;

    rect_intersect(parent->clip_x, parent->clip_y, parent->clip_w, parent->clip_h,
                   parent->x, parent->y, parent->w, parent->h,
                   &b->clip_x, &b->clip_y, &b->clip_w, &b->clip_h);

    if (parent->last_child) parent->last_child->next_sibling = b;
    else                    parent->first_child = b;
    parent->last_child = b;

    ui->current = b;
    return b;
}

void ui_pop(UiContext *ui) {
    if (ui->current->parent) {
        ui->current = ui->current->parent;
    }
}

void ui_end(UiContext *ui) {
    ui->current = ui->root;
}

// Parcours en profondeur (parent avant enfants => enfants dessines par-dessus).
static void emit_box(Box *box, Arena *arena, Shape **first, int *count) {
    if (box->a > 0.0f) {
        size_t save = arena->pos;
        Shape *s = arena_push_struct(arena, Shape);
        s->x = box->x; s->y = box->y; s->w = box->w; s->h = box->h;
        s->r = box->r; s->g = box->g; s->b = box->b; s->a = box->a;
        s->radius_tl = s->radius_tr = s->radius_br = s->radius_bl = box->radius * g_radius_scale;
        s->clip_x = box->clip_x; s->clip_y = box->clip_y;
        s->clip_w = box->clip_w; s->clip_h = box->clip_h;
        s->tex_u0 = 0; s->tex_v0 = 0; s->tex_u1 = 0; s->tex_v1 = 0;
        s->use_texture = 0.0f;   // rectangle plein, pas de texture
        if (shape_clip_clamp(s)) {        // hors clip -> on retire la shape de l'arene
            if (*count == 0) *first = s;
            (*count)++;
        } else {
            arena_pop_to(arena, save);
        }
    }
    for (Box *c = box->first_child; c != NULL; c = c->next_sibling) {
        emit_box(c, arena, first, count);
    }
}

Shape *ui_emit_shapes(UiContext *ui, Arena *arena, int *out_count) {
    Shape *first = NULL;
    int count = 0;
    emit_box(ui->root, arena, &first, &count);
    *out_count = count;
    return first;
}

void shape_stream_begin(ShapeStream *s, Arena *a) {
    s->arena = a;
    arena_push(a, 0, __alignof(Shape));   // aligne la position : la 1re Shape tombera ici
    s->start = a->pos;
}

int shape_stream_count(const ShapeStream *s) {
    return (int)((s->arena->pos - s->start) / sizeof(Shape));
}

Shape *shape_stream_base(const ShapeStream *s) {
    return (Shape *)(s->arena->base + s->start);
}

int shape_stream_whole(const ShapeStream *s) {
    return (s->arena->pos - s->start) % sizeof(Shape) == 0;
}

float ui_clamp_scroll(float scroll, float content_h, float viewport_h) {
    float max_s = content_h - viewport_h;
    if (max_s < 0.0f)    max_s = 0.0f;
    if (scroll < 0.0f)   scroll = 0.0f;
    if (scroll > max_s)  scroll = max_s;
    return scroll;
}

void ui_visible_range(float scroll, float viewport_h, float row_h, int count,
                      int *out_first, int *out_vis_count) {
    if (row_h <= 0.0f || count <= 0) {
        *out_first = 0;
        *out_vis_count = 0;
        return;
    }
    int first = (int)(scroll / row_h);
    if (first < 0)     first = 0;
    if (first > count) first = count;

    int visible = (int)(viewport_h / row_h) + 2;   // +2 : lignes partielles haut/bas
    int last = first + visible;
    if (last > count) last = count;

    *out_first     = first;
    *out_vis_count = last - first;
}

float ui_scroll_to_reveal(float scroll, float viewport_h, float row_h, int index) {
    float top = index * row_h;
    float bot = top + row_h;
    if (top < scroll)               return top;             // au-dessus -> remonter
    if (bot > scroll + viewport_h)  return bot - viewport_h; // en-dessous -> descendre
    return scroll;                                           // deja visible
}

float ui_split_clamp_ratio(float ratio, float lo, float hi) {
    if (ratio < lo) return lo;
    if (ratio > hi) return hi;
    return ratio;
}

float ui_split_left_width(float content_w, float div_w, float ratio, float min_pane) {
    float avail = content_w - div_w;
    if (avail < 0.0f) avail = 0.0f;
    float lw     = avail * ratio;
    float max_lw = avail - min_pane;     // laisser min_pane au panneau droit
    if (lw < min_pane) lw = min_pane;
    if (lw > max_lw)   lw = max_lw;      // peut repasser sous min_pane si fenetre minuscule
    if (lw < 0.0f)     lw = 0.0f;
    return lw;
}

int ui_drop_zone(float x, float y, float w, float h, float mx, float my, float band) {
    if (w <= 0.0f || h <= 0.0f) return 0;
    float fx = (mx - x) / w, fy = (my - y) / h;
    float dl = fx, dr = 1.0f - fx, dt = fy, db = 1.0f - fy;   // distances aux 4 bords
    float mn = dl;
    if (dr < mn) mn = dr;
    if (dt < mn) mn = dt;
    if (db < mn) mn = db;
    if (mn > band) return 0;     // loin de tout bord -> centre
    if (mn == dl)  return 1;     // gauche
    if (mn == dr)  return 2;     // droite
    if (mn == dt)  return 3;     // haut
    return 4;                    // bas
}

// --- Primitives de dessin immediate-mode (emettent UNE Shape dans l'arene) ---

int shape_clip_clamp(Shape *s) {
    // Culling : entierement hors clip -> aucun pixel visible, la shape peut etre jetee
    // quel que soit son type (le GPU n'aurait rasterise que des pixels discard).
    if (s->w <= 0.0f || s->h <= 0.0f) return 0;
    if (s->x >= s->clip_x + s->clip_w || s->x + s->w <= s->clip_x ||
        s->y >= s->clip_y + s->clip_h || s->y + s->h <= s->clip_y) return 0;

    // Clamping : on reduit le rectangle a sa partie visible (en ajustant les UV au
    // prorata pour les shapes texturees) -> moins de pixels rasterises, et le test de
    // clip du shader ne discard plus jamais pour cette shape. INTERDIT pour les coins
    // arrondis ET les ombres : leur SDF a besoin du rectangle ORIGINAL (courbure des
    // coins / halo complet) -- le shader garde son test de clip pour celles-la.
    if (s->use_texture > 2.5f) return 1;   // ombre portee
    if (s->radius_tl > 0.0f || s->radius_tr > 0.0f ||
        s->radius_br > 0.0f || s->radius_bl > 0.0f) return 1;

    float x2 = s->x + s->w, y2 = s->y + s->h;
    float cx2 = s->clip_x + s->clip_w, cy2 = s->clip_y + s->clip_h;
    if (s->x < s->clip_x) {   // coupe a gauche
        float cut = s->clip_x - s->x;
        s->tex_u0 += (s->tex_u1 - s->tex_u0) * cut / s->w;
        s->x = s->clip_x; s->w = x2 - s->x;
    }
    if (x2 > cx2) {           // coupe a droite
        float cut = x2 - cx2;
        s->tex_u1 -= (s->tex_u1 - s->tex_u0) * cut / s->w;
        s->w -= cut;
    }
    if (s->y < s->clip_y) {   // coupe en haut
        float cut = s->clip_y - s->y;
        s->tex_v0 += (s->tex_v1 - s->tex_v0) * cut / s->h;
        s->y = s->clip_y; s->h = y2 - s->y;
    }
    if (y2 > cy2) {           // coupe en bas
        float cut = y2 - cy2;
        s->tex_v1 -= (s->tex_v1 - s->tex_v0) * cut / s->h;
        s->h -= cut;
    }
    return (s->w > 0.0f && s->h > 0.0f);
}

int push_rect(Arena *a, float x, float y, float w, float h,
              float r, float g, float b, float al, float radius,
              float cx, float cy, float cw, float ch) {
    size_t save = a->pos;
    Shape *s = arena_push_struct(a, Shape);
    s->x = x; s->y = y; s->w = w; s->h = h;
    s->r = r; s->g = g; s->b = b; s->a = al;
    s->radius_tl = s->radius_tr = s->radius_br = s->radius_bl = radius * g_radius_scale;
    s->clip_x = cx; s->clip_y = cy; s->clip_w = cw; s->clip_h = ch;
    s->tex_u0 = s->tex_v0 = s->tex_u1 = s->tex_v1 = 0; s->use_texture = 0;
    if (!shape_clip_clamp(s)) { arena_pop_to(a, save); return 0; }
    return 1;
}

int push_line(Arena *a, float x0, float y0, float x1, float y1, float t,
              float r, float g, float b, float al,
              float cx, float cy, float cw, float ch) {
    size_t save = a->pos;
    Shape *s = arena_push_struct(a, Shape);
    float ht = t * 0.5f + 1.5f;                    // demi-epaisseur + marge d'antialiasing
    float lx = (x0 < x1 ? x0 : x1) - ht, ty = (y0 < y1 ? y0 : y1) - ht;
    float rx = (x0 > x1 ? x0 : x1) + ht, by = (y0 > y1 ? y0 : y1) + ht;
    s->x = lx; s->y = ty; s->w = rx - lx; s->h = by - ty;   // bbox englobante (quad rasterise)
    s->r = r; s->g = g; s->b = b; s->a = al;
    s->radius_tl = x0; s->radius_tr = y0;          // P0 (px ecran) -- champs radius reutilises
    s->radius_br = x1; s->radius_bl = y1;          // P1
    s->clip_x = cx; s->clip_y = cy; s->clip_w = cw; s->clip_h = ch;
    s->tex_u0 = s->tex_u1 = t * 0.5f;              // demi-epaisseur (u0==u1 : constant sous lerp)
    s->tex_v0 = s->tex_v1 = 0;
    s->use_texture = 6.0f;                          // mode SEGMENT du shader
    if (!shape_clip_clamp(s)) { arena_pop_to(a, save); return 0; }
    return 1;
}

int push_rect4(Arena *a, float x, float y, float w, float h,
               float r, float g, float b, float al,
               float rtl, float rtr, float rbr, float rbl,
               float cx, float cy, float cw, float ch) {
    size_t save = a->pos;
    Shape *s = arena_push_struct(a, Shape);
    s->x = x; s->y = y; s->w = w; s->h = h;
    s->r = r; s->g = g; s->b = b; s->a = al;
    s->radius_tl = rtl * g_radius_scale; s->radius_tr = rtr * g_radius_scale;
    s->radius_br = rbr * g_radius_scale; s->radius_bl = rbl * g_radius_scale;
    s->clip_x = cx; s->clip_y = cy; s->clip_w = cw; s->clip_h = ch;
    s->tex_u0 = s->tex_v0 = s->tex_u1 = s->tex_v1 = 0; s->use_texture = 0;
    if (!shape_clip_clamp(s)) { arena_pop_to(a, save); return 0; }
    return 1;
}

// Contour (TRAIT d'epaisseur t, centre sur le bord) d'un rect arrondi, rayons par coin.
// w == h et rayons = w/2 -> anneau de CERCLE. Geometrie elargie de t/2+1.5 (l'exterieur du
// trait deborde du rect) avec rayons +m (courbe parallele : exact pour un rect arrondi) ;
// le shader (mode 7) retrouve le bord reel via l'inset transporte en uv.y.
int push_ring4(Arena *a, float x, float y, float w, float h,
               float r, float g, float b, float al,
               float rtl, float rtr, float rbr, float rbl, float t,
               float cx, float cy, float cw, float ch) {
    size_t save = a->pos;
    float m = t * 0.5f + 1.5f;
    Shape *s = arena_push_struct(a, Shape);
    s->x = x - m; s->y = y - m; s->w = w + 2.0f * m; s->h = h + 2.0f * m;
    s->r = r; s->g = g; s->b = b; s->a = al;
    s->radius_tl = rtl * g_radius_scale + m; s->radius_tr = rtr * g_radius_scale + m;
    s->radius_br = rbr * g_radius_scale + m; s->radius_bl = rbl * g_radius_scale + m;
    s->clip_x = cx; s->clip_y = cy; s->clip_w = cw; s->clip_h = ch;
    s->tex_u0 = s->tex_u1 = t * 0.5f;   // demi-epaisseur (u0==u1 : constant sous interpolation)
    s->tex_v0 = s->tex_v1 = m;          // inset du bord REEL dans la geometrie elargie
    s->use_texture = 7.0f;
    if (!shape_clip_clamp(s)) { arena_pop_to(a, save); return 0; }
    return 1;
}

int push_shadow(Arena *a, float x, float y, float w, float h,
                float radius, float blur, float alpha,
                float cx, float cy, float cw, float ch) {
    // La geometrie est ELARGIE de `blur` de chaque cote (le halo deborde du rect) ; le
    // shader retranche `blur` du halfsize pour retrouver le rect reel, puis estompe.
    size_t save = a->pos;
    Shape *s = arena_push_struct(a, Shape);
    s->x = x - blur; s->y = y - blur; s->w = w + 2.0f * blur; s->h = h + 2.0f * blur;
    s->r = 0.0f; s->g = 0.0f; s->b = 0.0f; s->a = alpha;   // ombre noire, opacite reglable
    s->radius_tl = s->radius_tr = s->radius_br = s->radius_bl = radius * g_radius_scale;
    s->clip_x = cx; s->clip_y = cy; s->clip_w = cw; s->clip_h = ch;
    s->tex_u0 = blur; s->tex_v0 = 0; s->tex_u1 = blur; s->tex_v1 = 0;   // u0==u1 : constant
    s->use_texture = 3.0f;
    if (!shape_clip_clamp(s)) { arena_pop_to(a, save); return 0; }
    return 1;
}

// Miniature (shape texturee sur l'atlas des MINIATURES, mode 8) : rectangle w*h libre
// (les vignettes gardent leur aspect), UV dans l'atlas dedie.
int push_thumb(Arena *a, float x, float y, float w, float h,
               float u0, float v0, float u1, float v1,
               float cx, float cy, float cw, float ch) {
    size_t save = a->pos;
    Shape *s = arena_push_struct(a, Shape);
    s->x = x; s->y = y; s->w = w; s->h = h;
    s->r = 1.0f; s->g = 1.0f; s->b = 1.0f; s->a = 1.0f;
    s->radius_tl = s->radius_tr = s->radius_br = s->radius_bl = 0.0f;
    s->clip_x = cx; s->clip_y = cy; s->clip_w = cw; s->clip_h = ch;
    s->tex_u0 = u0; s->tex_v0 = v0; s->tex_u1 = u1; s->tex_v1 = v1;
    // Les champs de rayon portent les BORNES de la vignette dans l'atlas : agrandie, elle est
    // rendue en pixels nets, et le shader ne doit pas aller chercher de texels dans la case
    // voisine. Les UV ci-dessus restent entiers : une miniature n'est jamais rognee par
    // shape_clip_clamp (le test de clip du shader s'en charge).
    s->radius_tl = u0; s->radius_tr = v0; s->radius_br = u1; s->radius_bl = v1;
    s->use_texture = 8.0f;
    if (!shape_clip_clamp(s)) { arena_pop_to(a, save); return 0; }
    return 1;
}

int push_icon(Arena *a, float x, float y, float sz,
              float u0, float v0, float u1, float v1,
              float cx, float cy, float cw, float ch) {
    size_t save = a->pos;
    Shape *s = arena_push_struct(a, Shape);
    s->x = x; s->y = y; s->w = sz; s->h = sz;
    s->r = 1.0f; s->g = 1.0f; s->b = 1.0f; s->a = 1.0f;
    s->radius_tl = s->radius_tr = s->radius_br = s->radius_bl = 0.0f;
    s->clip_x = cx; s->clip_y = cy; s->clip_w = cw; s->clip_h = ch;
    s->tex_u0 = u0; s->tex_v0 = v0; s->tex_u1 = u1; s->tex_v1 = v1;
    s->use_texture = 2.0f;
    if (!shape_clip_clamp(s)) { arena_pop_to(a, save); return 0; }
    return 1;
}
