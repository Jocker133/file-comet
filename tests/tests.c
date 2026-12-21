#include "test.h"
#include "arena.h"
#include "ui.h"
#include "popup.h"
#include "scroll.h"
#include "ui_frame.h"
#include "files.h"
#include "filter.h"
#include "search_match.h"
#include "query.h"
#include "renamebatch.h"
#include "collections.h"
#include "prunegate.h"
#include "grep.h"
#include "grepset.h"
#include "pdftext.h"
#include "officetext.h"
#include "sigindex.h"
#include "utf8.h"
#include "fileops.h"
#include "binview.h"
#include "i18n.h"
#include "unc.h"
#include "neterr.h"
#include "shares.h"
#include "netloc.h"
#include "labelcolor.h"
#include "itemorder.h"
#include "prof.h"
#include "pool.h"
#include "animframes.h"
#include "json.h"
#include "strlist.h"
#include "tgadec.h"
#include <stdint.h>
#include <stdlib.h>    // atoi
#include <wchar.h>
#include <psapi.h>     // GetProcessMemoryInfo (pic de memoire engagee)

// Definition unique des compteurs declares en extern dans test.h.
int g_check_count = 0;
int g_fail_count  = 0;

// Hypothese : page de 4096 octets (vrai sur Windows x64).
#define PAGE 4096

static void test_create_reserves_without_commit(void) {
    Arena a = arena_create(1 << 20);   // 1 Mio
    CHECK(a.base != NULL);
    CHECK_EQ(a.pos, 0);
    CHECK_EQ(a.committed, 0);           // RIEN de commite tant qu'on n'a pas alloue
    CHECK_EQ(a.reserved, 1 << 20);
    arena_destroy(&a);
}

static void test_push_advances_cursor(void) {
    Arena a = arena_create(1 << 20);
    void *p = arena_push(&a, 100, 1);
    CHECK(p == a.base);                 // la 1re alloc part du debut
    CHECK_EQ(a.pos, 100);
    CHECK_EQ(a.committed, PAGE);        // une page entiere commitee, pas 100 octets
    arena_destroy(&a);
}

static void test_alignment(void) {
    Arena a = arena_create(1 << 20);
    arena_push(&a, 1, 1);                          // pos = 1 (non aligne)
    uint64_t *p = (uint64_t *)arena_push(&a, sizeof(uint64_t), 8);
    CHECK_EQ((uintptr_t)p % 8, 0);                 // doit etre aligne sur 8
    CHECK_EQ(a.pos, 8 + sizeof(uint64_t));         // padding insere : 1 -> 8, puis +8
    arena_destroy(&a);
}

static void test_commit_grows_across_pages(void) {
    Arena a = arena_create(1 << 20);
    arena_push(&a, 5000, 1);            // > 1 page
    CHECK_EQ(a.pos, 5000);
    CHECK_EQ(a.committed, 2 * PAGE);    // 2 pages necessaires
    arena_destroy(&a);
}

// Flux de formes : le compte se LIT dans l'arene. Des donnees de mise en page poussees AVANT le
// debut ne comptent pas (un octet impair desaligne meme le debut) ; un octet pousse PENDANT
// l'emission rompt le flux, et shape_stream_whole le voit.
static void test_shape_stream(void) {
    Arena a = arena_create(1 << 20);
    arena_push(&a, 13, 1);                        // mise en page : taille quelconque
    ShapeStream s;
    shape_stream_begin(&s, &a);
    CHECK_EQ(shape_stream_count(&s), 0);
    CHECK(((size_t)shape_stream_base(&s) % __alignof(Shape)) == 0);
    for (int i = 0; i < 3; i++)
        push_rect(&a, 10.0f * (float)i, 0, 8, 8, 1, 1, 1, 1, 0, 0, 0, 1000, 1000);
    CHECK_EQ(shape_stream_count(&s), 3);
    CHECK(shape_stream_whole(&s));
    CHECK(shape_stream_base(&s)[2].x == 20.0f);   // le tableau est bien contigu depuis le debut
    push_rect(&a, 5000, 5000, 8, 8, 1, 1, 1, 1, 0, 0, 0, 1000, 1000);   // hors clip : retiree
    CHECK_EQ(shape_stream_count(&s), 3);
    arena_push(&a, 1, 1);                         // autre chose qu'une Shape
    CHECK(!shape_stream_whole(&s));
    arena_destroy(&a);
}

// Comportement commun des popups (ui/popup.c) : trois popups factices, un par genre.
static int tp_open[3], tp_over_which = -1, tp_closed_by_cb;
static int  tp_over0(void) { return tp_over_which == 0; }
static int  tp_over1(void) { return tp_over_which == 1; }
static int  tp_over2(void) { return tp_over_which == 2; }
static void tp_close2(void) { tp_open[2] = 0; tp_closed_by_cb++; }
static Popup tp_pop[3] = {
    { &tp_open[0], tp_over0, NULL,      POPUP_SIMPLE },   // petit menu
    { &tp_open[1], tp_over1, NULL,      POPUP_MODAL },    // palette
    { &tp_open[2], tp_over2, tp_close2, 0 },              // panneau, fermeture propre
};

static void test_popup(void) {
    for (int i = 0; i < 3; i++) popup_register(&tp_pop[i]);
    CHECK(!popup_any_open());
    CHECK_EQ(popup_button_down(0, 0, 0, 0), POPUP_NONE);

    // Un seul a la fois : celui qui s'ouvre ferme les autres.
    tp_open[0] = 1; popup_sync();
    tp_open[2] = 1; popup_sync();
    CHECK(!tp_open[0] && tp_open[2]);

    // Clic gauche : dedans, au popup ; dehors, ferme (par sa fermeture propre) et s'arrete la.
    tp_over_which = 2;
    CHECK_EQ(popup_button_down(0, 0, 0, 0), POPUP_INSIDE);
    tp_over_which = -1;
    CHECK_EQ(popup_button_down(0, 0, 0, 0), POPUP_CLOSED);
    CHECK(!tp_open[2]);
    CHECK_EQ(tp_closed_by_cb, 1);

    // Modal : bloque survol et molette partout. Clic droit dehors : ferme et passe.
    tp_open[1] = 1;
    CHECK(popup_modal_open());
    CHECK(popup_blocks());
    CHECK_EQ(popup_button_down(1, 0, 0, 0), POPUP_PASS);
    CHECK(!tp_open[1]);
    CHECK(!popup_blocks());

    // Bande de titre : l'appui passe ; un glisser (fenetre deplacee) garde le popup...
    tp_open[1] = 1;
    CHECK_EQ(popup_button_down(0, 1, 100, 100), POPUP_PASS);
    CHECK(tp_open[1]);
    popup_title_resolve(130, 100);
    CHECK(tp_open[1]);
    // ...un clic (fenetre immobile) le ferme -- mais pas un popup ouvert PAR l'appui.
    CHECK_EQ(popup_button_down(0, 1, 100, 100), POPUP_PASS);
    tp_open[0] = 1;
    popup_title_resolve(100, 100);
    CHECK(!tp_open[1]);
    CHECK(tp_open[0]);

    // Petit menu au premier plan : les touches sont avalees, Echap le ferme, et le caractere
    // Echap qui suit la touche est avale -- une seule fois.
    CHECK(popup_key_down('A', 27));
    CHECK(tp_open[0]);
    CHECK(popup_char('a'));
    CHECK(popup_key_down(27, 27));
    CHECK(!tp_open[0]);
    CHECK(popup_char(27));
    CHECK(!popup_char(27));

    // Popup qui gere son clavier : Echap lui revient, mais son caractere ne repasse pas derriere.
    tp_open[2] = 1;
    CHECK(!popup_key_down(27, 27));
    CHECK(popup_char(27));
    CHECK(!popup_key_down('A', 27));
    CHECK(!popup_char('a'));
    popup_close_all();
    CHECK(!popup_any_open());

    // Placement (echelle 1, marge 4) : recule a droite ; ne tient pas sous l'ancre -> au-dessus ;
    // sans bascule possible -> remonte ; jamais au-dela de la marge.
    float x = 950.0f, y = 100.0f;
    popup_place(&x, &y, 100.0f, 50.0f, 1000.0f, 800.0f, -1.0f);
    CHECK(x == 896.0f && y == 100.0f);
    x = 10.0f; y = 780.0f;
    popup_place(&x, &y, 100.0f, 50.0f, 1000.0f, 800.0f, 770.0f);
    CHECK(y == 720.0f);
    x = 10.0f; y = 780.0f;
    popup_place(&x, &y, 100.0f, 50.0f, 1000.0f, 800.0f, -1.0f);
    CHECK(y == 746.0f);
    x = -30.0f; y = -5.0f;
    popup_place(&x, &y, 100.0f, 900.0f, 1000.0f, 800.0f, -1.0f);
    CHECK(x == 4.0f && y == 4.0f);
}

// Horloge des animations (ui/ui_frame.c) : delta borne, jamais negatif ; et le lissage.
static void test_anim_tick(void) {
    ui_anim_tick(1000.0);
    CHECK(g_anim_dt == 0.0f);                    // premiere frame : pas de delta
    ui_anim_tick(1016.0);
    CHECK(g_anim_dt > 0.0159f && g_anim_dt < 0.0161f);
    ui_anim_tick(9000.0);
    CHECK(g_anim_dt == 0.1f);                    // apres une pause : borne, pas de saut
    ui_anim_tick(8000.0);
    CHECK(g_anim_dt == 0.0f);                    // horloge qui recule : rien

    // Interrupteur (vitesse 25) : une frame a 60 Hz le fait avancer d'un tiers environ, et il
    // finit par s'accrocher a sa cible.
    g_anim_enabled = 1; g_anim_dt = 1.0f / 60.0f;
    float t = 0.0f;
    CHECK(ui_anim(&t, 1.0f, 25.0f, 0.01f));
    CHECK(t > 0.30f && t < 0.40f);
    for (int i = 0; i < 30; i++) ui_anim(&t, 1.0f, 25.0f, 0.01f);
    CHECK(t == 1.0f);
    g_anim_enabled = 0; t = 0.0f;
    CHECK(!ui_anim(&t, 1.0f, 25.0f, 0.01f) && t == 1.0f);   // animations coupees : saut
    g_anim_enabled = 1; g_anim_dt = 0.0f;
}

// Defilement glisse (ui/scroll.c) : il part, arrive pile, et s'efface des qu'on touche a la position.
static void test_scroll_glide(void) {
    ScrollGlide g = { 0 };
    float y = 0.0f;
    g_anim_enabled = 1; g_anim_dt = 0.1f;                // longue pause avant la touche
    scroll_glide_to(&g, &y, 100.0f, 100.0f, 1);
    CHECK(y == 0.0f && scroll_glide_base(&g, y) == 100.0f);
    scroll_glide_step(&g, &y, 1000.0f, 100.0f);
    CHECK(y > 20.0f && y < 60.0f);                       // premier pas borne : pas deja arrive
    g_anim_dt = 1.0f / 60.0f;
    for (int i = 0; i < 40; i++) { scroll_glide_step(&g, &y, 1000.0f, 100.0f); CHECK(y == (float)(int)y); }
    CHECK(y == 100.0f && !g.on);
    scroll_glide_to(&g, &y, 900.0f, 100.0f, 1);          // long trajet : les deux derniers ecrans
    CHECK(y == 700.0f);
    scroll_glide_to(&g, &y, 880.0f, 100.0f, 0);          // une fleche pendant le glissement le suit
    CHECK(g.on && scroll_glide_base(&g, y) == 880.0f);
    y += 60.0f;                                          // la molette : elle a le dernier mot
    float w = y;
    CHECK(scroll_glide_base(&g, y) == w);
    scroll_glide_step(&g, &y, 1000.0f, 100.0f);
    CHECK(y == w && !g.on);
    scroll_glide_to(&g, &y, 5000.0f, 100.0f, 1);         // contenu raccourci en route : borne
    for (int i = 0; i < 60; i++) scroll_glide_step(&g, &y, 1000.0f, 100.0f);
    CHECK(y == 900.0f);
    scroll_glide_to(&g, &y, 0.0f, 100.0f, 0);            // sans glisser
    CHECK(y == 0.0f && !g.on);
    g_anim_enabled = 0;
    scroll_glide_to(&g, &y, 300.0f, 100.0f, 1);          // animations coupees : saut
    CHECK(y == 300.0f && !g.on);
    g_anim_enabled = 1; g_anim_dt = 0.0f;
}

// Ouverture d'un popup (ui/popup.c) : il grandit depuis un point pres de son haut.
static void test_popup_open_scale(void) {
    Shape r; memset(&r, 0, sizeof(r));
    r.x = 100; r.y = 100; r.w = 200; r.h = 100; r.radius_tl = 10; r.clip_x = 100; r.clip_y = 100; r.clip_w = 200; r.clip_h = 100;
    shapes_scale(&r, 1, 0.5f, 200.0f, 100.0f);           // centre : milieu du bord haut
    CHECK(r.x == 150.0f && r.y == 100.0f && r.w == 100.0f && r.h == 50.0f && r.radius_tl == 5.0f);
    CHECK(r.clip_x == 150.0f && r.clip_w == 100.0f);
    Shape th; memset(&th, 0, sizeof(th));
    th.use_texture = 8.0f; th.radius_tl = 0.25f; th.radius_br = 0.75f;   // vignette : bornes d'UV
    shapes_scale(&th, 1, 0.5f, 0.0f, 0.0f);
    CHECK(th.radius_tl == 0.25f && th.radius_br == 0.75f);
    Shape sg; memset(&sg, 0, sizeof(sg));
    sg.use_texture = 6.0f; sg.radius_tl = 10; sg.radius_tr = 20; sg.tex_u0 = sg.tex_u1 = 2;
    shapes_scale(&sg, 1, 0.5f, 0.0f, 0.0f);
    CHECK(sg.radius_tl == 5.0f && sg.radius_tr == 10.0f && sg.tex_u0 == 1.0f);
    Arena a = arena_create(1024 * 1024);                 // la carte entiere, a mi-chemin
    g_anim_enabled = 1; g_anim_dt = 1.0f / 60.0f;
    float t = 0.0f;
    size_t m = a.pos;
    float al = popup_open_anim(&t, 100.0f, 100.0f, 400.0f, 300.0f);
    CHECK(al > 0.0f && al < 1.0f);
    Shape *c = arena_push_array(&a, Shape, 2); memset(c, 0, 2 * sizeof(Shape));
    c[0].x = 100; c[0].y = 100; c[0].w = 400; c[0].h = 300;
    c[1].w = 800; c[1].h = 600;                          // voile de toute la fenetre : intact
    popup_open_apply(&a, m, 800, 600);
    CHECK(c[0].w < 400.0f && c[0].w > 0.92f * 400.0f - 0.01f);
    CHECK(c[0].y > 100.0f && c[0].y < 105.0f);           // le haut bouge a peine...
    CHECK(c[0].y + c[0].h < 400.0f);                     // ...le bas, lui, remonte
    CHECK(c[1].w == 800.0f && c[1].x == 0.0f);
    popup_open_apply(&a, m, 800, 600);                   // une seule fois par appel a popup_open_anim
    CHECK(c[0].w < 400.0f && c[0].w > 0.92f * 400.0f - 0.01f);
    arena_destroy(&a);
    g_anim_dt = 0.0f;
}

// Fermeture d'un popup (ui/popup.c) : sa derniere image s'efface, puis plus rien.
static void test_popup_ghost(void) {
    Arena a = arena_create(1024 * 1024);
    PopupGhost g = { 0 };
    g_anim_enabled = 1; g_anim_dt = 1.0f / 60.0f;
    size_t m = a.pos;
    popup_ghost(&g, &a, m, 800, 600, 1);
    CHECK(a.pos == m);                                   // jamais ouvert : rien
    Shape *s = arena_push_array(&a, Shape, 3);
    memset(s, 0, 3 * sizeof(Shape));
    for (int i = 0; i < 3; i++) { s[i].x = (float)i; s[i].a = 0.8f; }
    popup_ghost(&g, &a, m, 800, 600, 1);
    CHECK_EQ((int)((a.pos - m) / sizeof(Shape)), 3);     // ouvert : rien d'ajoute
    float prev = 0.8f;
    int frames = 0;
    for (; frames < 100; frames++) {
        arena_reset(&a); m = a.pos;
        popup_ghost(&g, &a, m, 800, 600, 1);
        if (a.pos == m) break;
        Shape *d = (Shape *)(a.base + m);
        CHECK_EQ((int)((a.pos - m) / sizeof(Shape)), 3);
        CHECK(d[2].x == 2.0f && d[2].a < prev);
        prev = d[2].a;
    }
    CHECK(frames > 5 && frames < 20);
    s = arena_push_array(&a, Shape, 1); memset(s, 0, sizeof(Shape));
    popup_ghost(&g, &a, m, 800, 600, 1);
    arena_reset(&a); m = a.pos;
    popup_ghost(&g, &a, m, 800, 600, 2);                 // atlas vide entre-temps : jetee
    CHECK(a.pos == m && g.n == 0);
    free(g.s);
    arena_destroy(&a);
    g_anim_dt = 0.0f;
}

// Zone defilante (ui/scroll.c), echelle 1 : contenu de 300 dans une zone de 100.
static void test_scroll(void) {
    float off = 500.0f;
    ScrollView sv = { 0 };
    scroll_layout(&sv, &SCROLL_CARD, &off, 0.0f, 100.0f, 200.0f, 100.0f, 300.0f);
    CHECK(off == 200.0f);                        // borne au maximum (300 - 100)
    CHECK(sv.has_bar);
    CHECK(sv.bar_x == 185.0f);                   // 200 - (5 + 10)
    CHECK(sv.thumb_y + sv.thumb_h == 200.0f);    // en bas de la piste

    // Clic sur la piste au-dessus du curseur : une page vers le haut, et le clic est pris.
    g_mouse_x = 190; g_mouse_y = 110; g_click = 1;
    CHECK(scroll_input(&sv, &SCROLL_CARD));
    CHECK(off == 100.0f);
    CHECK(!g_click);

    // Appui sur le curseur : le glisser commence ; la souris tout en bas -> decalage maximal.
    g_mouse_y = (int)(sv.thumb_y + 2.0f); g_click = 1;
    CHECK(scroll_input(&sv, &SCROLL_CARD));
    CHECK(scroll_dragging() && scroll_is_dragging(&sv));
    g_mouse_y = 400;
    CHECK(!scroll_input(&sv, &SCROLL_CARD));
    CHECK(off == 200.0f);
    scroll_release();
    CHECK(!scroll_dragging());

    // Molette : borne des deux cotes.
    scroll_wheel(&sv, 120, 50.0f);
    CHECK(off == 150.0f);
    scroll_wheel(&sv, 480, 50.0f);
    CHECK(off == 0.0f);

    // Contenu plus court que la zone : ni barre ni decalage.
    off = 40.0f;
    scroll_layout(&sv, &SCROLL_CARD, &off, 0.0f, 100.0f, 200.0f, 100.0f, 80.0f);
    CHECK(!sv.has_bar && off == 0.0f);

    // Garder visible : le minimum de deplacement, rien si c'est deja visible.
    CHECK(scroll_reveal(0.0f, 100.0f, 150.0f, 25.0f) == 75.0f);
    CHECK(scroll_reveal(100.0f, 100.0f, 50.0f, 25.0f) == 50.0f);
    CHECK(scroll_reveal(50.0f, 100.0f, 60.0f, 25.0f) == 50.0f);
    g_mouse_x = g_mouse_y = 0; g_click = 0;
}

static void test_reset_reuses_memory(void) {
    Arena a = arena_create(1 << 20);
    void *first = arena_push(&a, 256, 1);
    arena_push(&a, 4096, 1);
    size_t committed_before = a.committed;

    arena_reset(&a);
    CHECK_EQ(a.pos, 0);                       // curseur rembobine
    CHECK_EQ(a.committed, committed_before);  // RAM conservee pour reutilisation

    void *reused = arena_push(&a, 256, 1);
    CHECK(reused == first);                   // meme adresse qu'avant le reset
    arena_destroy(&a);
}

static void test_pop_to(void) {
    Arena a = arena_create(1 << 20);
    arena_push(&a, 50, 1);
    size_t mark = a.pos;                 // point de sauvegarde
    arena_push(&a, 1000, 1);
    CHECK_EQ(a.pos, mark + 1000);

    arena_pop_to(&a, mark);
    CHECK_EQ(a.pos, mark);              // tout ce qui suivait mark est libere
    arena_destroy(&a);
}

// --- Tests du layout d'UI (logique pure, sans GPU) ---

static void test_ui_vertical_flow(void) {
    Arena a = arena_create(1 << 16);
    UiContext ui;
    ui_begin(&ui, &a, 0, 0, 100, 100);
    ui.root->axis = UI_AXIS_Y;
    ui.root->pad  = 10;
    ui.root->gap  = 5;

    Box *b1 = ui_push(&ui, 80, 20); ui_pop(&ui);
    Box *b2 = ui_push(&ui, 80, 30); ui_pop(&ui);

    CHECK_EQ((int)b1->x, 10);             // pad
    CHECK_EQ((int)b1->y, 10);             // pad
    CHECK_EQ((int)b2->x, 10);             // meme colonne
    CHECK_EQ((int)b2->y, 35);             // 10 + 20 (h de b1) + 5 (gap)
    arena_destroy(&a);
}

static void test_ui_horizontal_flow(void) {
    Arena a = arena_create(1 << 16);
    UiContext ui;
    ui_begin(&ui, &a, 0, 0, 200, 100);
    ui.root->axis = UI_AXIS_X;
    ui.root->pad  = 4;
    ui.root->gap  = 8;

    Box *b1 = ui_push(&ui, 50, 30); ui_pop(&ui);
    Box *b2 = ui_push(&ui, 60, 30); ui_pop(&ui);

    CHECK_EQ((int)b1->x, 4);              // pad
    CHECK_EQ((int)b2->x, 62);            // 4 + 50 (w de b1) + 8 (gap)
    CHECK_EQ((int)b1->y, 4);
    CHECK_EQ((int)b2->y, 4);
    arena_destroy(&a);
}

static void test_ui_nested(void) {
    Arena a = arena_create(1 << 16);
    UiContext ui;
    ui_begin(&ui, &a, 0, 0, 200, 200);
    ui.root->axis = UI_AXIS_X; ui.root->pad = 10; ui.root->gap = 10;

    Box *panel = ui_push(&ui, 100, 180);   // x=10, y=10 (dans root)
    panel->axis = UI_AXIS_Y; panel->pad = 5; panel->gap = 4;
        Box *c1 = ui_push(&ui, 90, 20); ui_pop(&ui);   // x=15, y=15
        Box *c2 = ui_push(&ui, 90, 20); ui_pop(&ui);   // y=15+20+4=39
    ui_pop(&ui);

    CHECK_EQ((int)panel->x, 10); CHECK_EQ((int)panel->y, 10);
    CHECK_EQ((int)c1->x, 15);    CHECK_EQ((int)c1->y, 15);
    CHECK_EQ((int)c2->x, 15);    CHECK_EQ((int)c2->y, 39);
    arena_destroy(&a);
}

static void test_ui_emit_only_colored(void) {
    Arena a = arena_create(1 << 16);
    UiContext ui;
    ui_begin(&ui, &a, 0, 0, 100, 100);

    Box *b1 = ui_push(&ui, 10, 10); b1->a = 1.0f; ui_pop(&ui);   // emis
    ui_push(&ui, 10, 10); ui_pop(&ui);                           // a==0 : pas emis
    ui_end(&ui);

    int count = 0;
    Shape *s = ui_emit_shapes(&ui, &a, &count);
    CHECK_EQ(count, 1);
    CHECK(s != NULL);
    CHECK_EQ((int)s[0].w, 10);
    arena_destroy(&a);
}

static void test_ui_clip_intersect(void) {
    Arena a = arena_create(1 << 16);
    UiContext ui;
    ui_begin(&ui, &a, 0, 0, 100, 100);   // clip racine = (0,0,100,100)

    Box *p = ui_push(&ui, 50, 50);       // panel a (0,0,50,50)
        // enfant volontairement plus grand que le parent
        Box *c = ui_push(&ui, 200, 200); // doit etre clippe au rect du parent
        ui_pop(&ui);
    ui_pop(&ui);

    // clip de p = inter(clip racine, rect racine) = (0,0,100,100)
    CHECK_EQ((int)p->clip_w, 100);
    CHECK_EQ((int)p->clip_h, 100);
    // clip de c = inter(clip de p, rect de p) = (0,0,50,50)
    CHECK_EQ((int)c->clip_x, 0);
    CHECK_EQ((int)c->clip_y, 0);
    CHECK_EQ((int)c->clip_w, 50);
    CHECK_EQ((int)c->clip_h, 50);
    arena_destroy(&a);
}

// --- Tests de l'enumeration de fichiers (logique pure) ---

static void test_format_size(void) {
    char out[32];
    files_format_size(0, out, sizeof(out));        CHECK_STR(out, "0 B");
    files_format_size(512, out, sizeof(out));      CHECK_STR(out, "512 B");
    files_format_size(1024, out, sizeof(out));     CHECK_STR(out, "1.0 kB");
    files_format_size(1536, out, sizeof(out));     CHECK_STR(out, "1.5 kB");
    files_format_size(1048576, out, sizeof(out));  CHECK_STR(out, "1.0 MB");
    // Forme courte : entier arrondi, sans espace ; l'arrondi qui atteindrait 1024 change d'unite.
    files_format_size_short(512, out, sizeof(out));            CHECK_STR(out, "512B");
    files_format_size_short(1536, out, sizeof(out));           CHECK_STR(out, "2kB");
    files_format_size_short(1001298, out, sizeof(out));        CHECK_STR(out, "978kB");
    files_format_size_short(1048300, out, sizeof(out));        CHECK_STR(out, "1MB");     // 1023,7 kB
    files_format_size_short(5368709120ULL, out, sizeof(out));  CHECK_STR(out, "5GB");
}

static void set_entry(FileEntry *e, const char *name, int is_dir) {
    memset(e, 0, sizeof(*e));
    e->is_dir = is_dir;
    e->name = name;   // name est un pointeur (les litteraux des tests persistent)
}

static void test_files_cloud_bits(void) {
    CHECK_EQ(files_cloud_bits(0x00000020u), 0);                          // ARCHIVE seul : rien
    CHECK_EQ(files_cloud_bits(0x00400000u), CLOUD_ONLINE);               // RECALL_ON_DATA_ACCESS
    CHECK_EQ(files_cloud_bits(0x00040010u), CLOUD_ONLINE);               // dossier RECALL_ON_OPEN
    CHECK_EQ(files_cloud_bits(0x00001000u), CLOUD_ONLINE);               // OFFLINE (ancien)
    CHECK_EQ(files_cloud_bits(0x00080020u), CLOUD_PINNED);               // toujours conserve
    CHECK_EQ(files_cloud_bits(0x00100000u), 0);                          // UNPINNED seul : encore la
}

static void test_files_path_chain(void) {
    char ch[8][1024];
    CHECK_EQ(files_path_chain("C:\\Projets\\app", ch, 8), 3);
    CHECK_STR(ch[0], "C:\\");
    CHECK_STR(ch[1], "C:\\Projets");
    CHECK_STR(ch[2], "C:\\Projets\\app");
    CHECK_EQ(files_path_chain("C:\\", ch, 8), 1);           // la racine seule
    CHECK_STR(ch[0], "C:\\");
    CHECK_EQ(files_path_chain("d:\\x\\", ch, 8), 2);       // "\" final ignore
    CHECK_STR(ch[1], "d:\\x");
    CHECK_EQ(files_path_chain("\\\\srv\\share\\docs", ch, 8), 2);   // reseau : la racine est le partage
    CHECK_STR(ch[0], "\\\\srv\\share");
    CHECK_STR(ch[1], "\\\\srv\\share\\docs");
    CHECK_EQ(files_path_chain("C:\\a\\b\\c\\d", ch, 2), 2);    // trop profond : les derniers
    CHECK_STR(ch[0], "C:\\a\\b\\c");
    CHECK_STR(ch[1], "C:\\a\\b\\c\\d");
    CHECK_EQ(files_path_chain("Ce PC", ch, 8), 0);            // ni lecteur ni reseau
}

static void test_files_sort_by_name(void) {
    Arena a = arena_create(1 << 16);
    FileList list;
    list.count = 4;
    list.entries = arena_push_array(&a, FileEntry, 4);
    set_entry(&list.entries[0], "banana.txt", 0);
    set_entry(&list.entries[1], "Zeta",       1);
    set_entry(&list.entries[2], "adam.txt",   0);
    set_entry(&list.entries[3], "alpha",      1);

    int idx[4] = {0, 1, 2, 3};
    files_sort_indices(&list, idx, 4, SORT_NAME, 0);

    // Dossiers d'abord (alpha, Zeta), puis fichiers (adam, banana), insensible casse.
    CHECK_STR(list.entries[idx[0]].name, "alpha");
    CHECK_STR(list.entries[idx[1]].name, "Zeta");
    CHECK_STR(list.entries[idx[2]].name, "adam.txt");
    CHECK_STR(list.entries[idx[3]].name, "banana.txt");

    // Ordre descendant : les fichiers s'inversent, mais les dossiers restent devant.
    files_sort_indices(&list, idx, 4, SORT_NAME, 1);
    CHECK_STR(list.entries[idx[0]].name, "Zeta");
    CHECK_STR(list.entries[idx[1]].name, "alpha");
    CHECK_STR(list.entries[idx[2]].name, "banana.txt");
    CHECK_STR(list.entries[idx[3]].name, "adam.txt");
    arena_destroy(&a);
}

// Tri NATUREL, comme l'Explorateur : symboles, puis nombres par valeur, puis lettres, sur une
// petite liste comme sur une grande (les deux passent par les cles de tri).
static void test_files_sort_natural(void) {
    static const char *want[] = { "_modele", "~projet", "=haut", "9 plan", "45 plan", "123 plan",
                                  "alpha", "fichier2", "fichier10", "Zeta" };
    enum { N = (int)(sizeof(want) / sizeof(want[0])) };
    static const int shuffled[N] = { 7, 3, 9, 0, 5, 8, 1, 4, 6, 2 };
    Arena a = arena_create(1 << 16);
    FileList list;
    list.count = N;
    list.entries = arena_push_array(&a, FileEntry, N);
    for (int i = 0; i < N; i++) set_entry(&list.entries[i], want[shuffled[i]], 0);
    int idx[N];
    for (int i = 0; i < N; i++) idx[i] = i;
    files_sort_indices(&list, idx, N, SORT_NAME, 0);
    for (int i = 0; i < N; i++) CHECK_STR(list.entries[idx[i]].name, want[i]);
    arena_destroy(&a);

    // Grande liste : "n1" .. "n6000" melanges doivent ressortir dans l'ordre des nombres (en
    // tri de texte, "n10" passerait avant "n2").
    enum { M = 6000 };
    Arena b = arena_create(1 << 20);
    FileList big;
    big.count = M;
    big.entries = arena_push_array(&b, FileEntry, M);
    char *names = (char *)arena_push(&b, (size_t)M * 8, 1);
    int *bi = arena_push_array(&b, int, M);
    for (int i = 0; i < M; i++) {
        int v = (int)(((unsigned long long)i * 2654435761ull) % M) + 1;   // permutation de 1..M
        snprintf(names + i * 8, 8, "n%d", v);
        set_entry(&big.entries[i], names + i * 8, 0);
        bi[i] = i;
    }
    files_sort_indices(&big, bi, M, SORT_NAME, 0);
    int ok = 1;
    for (int i = 0; i < M && ok; i++) ok = atoi(big.entries[bi[i]].name + 1) == i + 1;
    CHECK(ok);
    arena_destroy(&b);
}

static void test_files_sort_by_size(void) {
    Arena a = arena_create(1 << 16);
    FileList list;
    list.count = 3;
    list.entries = arena_push_array(&a, FileEntry, 3);
    set_entry(&list.entries[0], "big.bin",   0); list.entries[0].size = 5000;
    set_entry(&list.entries[1], "small.bin", 0); list.entries[1].size = 10;
    set_entry(&list.entries[2], "mid.bin",   0); list.entries[2].size = 500;

    int idx[3] = {0, 1, 2};
    files_sort_indices(&list, idx, 3, SORT_SIZE, 0);
    CHECK_STR(list.entries[idx[0]].name, "small.bin");
    CHECK_STR(list.entries[idx[1]].name, "mid.bin");
    CHECK_STR(list.entries[idx[2]].name, "big.bin");
    arena_destroy(&a);
}

// Tri par date de CREATION / d'ACCES (colonnes "Créé le" / "Accédé le"), et surtout le
// DEPARTAGE par nom des ex aequo : Windows donne tres souvent la meme date d'acces a toutes
// les entrees, et sans departage l'ordre etait arbitraire (qsort n'est pas stable).
static void test_files_sort_by_dates(void) {
    Arena a = arena_create(1 << 16);
    FileList list;
    list.count = 3;
    list.entries = arena_push_array(&a, FileEntry, 3);
    set_entry(&list.entries[0], "charlie.txt", 0); list.entries[0].ctime = 300; list.entries[0].atime = 77;
    set_entry(&list.entries[1], "alpha.txt",   0); list.entries[1].ctime = 100; list.entries[1].atime = 77;
    set_entry(&list.entries[2], "bravo.txt",   0); list.entries[2].ctime = 200; list.entries[2].atime = 77;

    int idx[3] = {0, 1, 2};
    files_sort_indices(&list, idx, 3, SORT_DATECREATED, 0);
    CHECK_STR(list.entries[idx[0]].name, "alpha.txt");     // ctime 100
    CHECK_STR(list.entries[idx[1]].name, "bravo.txt");     // ctime 200
    CHECK_STR(list.entries[idx[2]].name, "charlie.txt");   // ctime 300

    files_sort_indices(&list, idx, 3, SORT_DATECREATED, 1);   // descendant
    CHECK_STR(list.entries[idx[0]].name, "charlie.txt");

    // atime IDENTIQUE partout -> l'ordre doit retomber sur le nom, de facon deterministe.
    files_sort_indices(&list, idx, 3, SORT_DATEACCESSED, 0);
    CHECK_STR(list.entries[idx[0]].name, "alpha.txt");
    CHECK_STR(list.entries[idx[1]].name, "bravo.txt");
    CHECK_STR(list.entries[idx[2]].name, "charlie.txt");
    arena_destroy(&a);
}

// Regroupement dossiers/fichiers qui VA avec le tri (comme l'Explorateur) : bloc de dossiers en
// tete par nom/type/taille, en queue en ordre inverse ; melange par date.
static void test_files_dir_order_for(void) {
    CHECK_EQ(files_dir_order_for(SORT_NAME, 0), 0);
    CHECK_EQ(files_dir_order_for(SORT_NAME, 1), 1);
    CHECK_EQ(files_dir_order_for(SORT_SIZE, 0), 0);
    CHECK_EQ(files_dir_order_for(SORT_TYPE, 1), 1);
    CHECK_EQ(files_dir_order_for(SORT_DATE, 0), 2);
    CHECK_EQ(files_dir_order_for(SORT_DATE, 1), 2);
    CHECK_EQ(files_dir_order_for(SORT_DATECREATED, 0), 2);
    CHECK_EQ(files_dir_order_for(SORT_DATEACCESSED, 1), 2);

    Arena a = arena_create(1 << 16);
    FileList list;
    list.count = 4;
    list.entries = arena_push_array(&a, FileEntry, 4);
    set_entry(&list.entries[0], "old.txt",  0); list.entries[0].mtime = 100;
    set_entry(&list.entries[1], "newdir",   1); list.entries[1].mtime = 400;
    set_entry(&list.entries[2], "new.txt",  0); list.entries[2].mtime = 300;
    set_entry(&list.entries[3], "olddir",   1); list.entries[3].mtime = 200;
    int idx[4] = {0, 1, 2, 3};
    // Par date, du plus recent au plus ancien : dossiers et fichiers entrelaces.
    files_set_dir_order(files_dir_order_for(SORT_DATE, 1));
    files_sort_indices(&list, idx, 4, SORT_DATE, 1);
    CHECK_STR(list.entries[idx[0]].name, "newdir");
    CHECK_STR(list.entries[idx[1]].name, "new.txt");
    CHECK_STR(list.entries[idx[2]].name, "olddir");
    CHECK_STR(list.entries[idx[3]].name, "old.txt");
    // Par nom, Z -> A : les fichiers d'abord, le bloc des dossiers a la fin, inverse lui aussi.
    files_set_dir_order(files_dir_order_for(SORT_NAME, 1));
    files_sort_indices(&list, idx, 4, SORT_NAME, 1);
    CHECK_STR(list.entries[idx[0]].name, "old.txt");
    CHECK_STR(list.entries[idx[1]].name, "new.txt");
    CHECK_STR(list.entries[idx[2]].name, "olddir");
    CHECK_STR(list.entries[idx[3]].name, "newdir");
    files_set_dir_order(0);   // etat global : on rend le defaut aux autres tests
    arena_destroy(&a);
}

static void test_extension(void) {
    CHECK_STR(files_extension("readme.txt"), "txt");
    CHECK_STR(files_extension("archive.tar.gz"), "gz");
    CHECK_STR(files_extension("noext"), "");
    CHECK_STR(files_extension(".gitignore"), "");   // nom cache, pas une extension
}

static void test_clamp_scroll(void) {
    // contenu 1000, viewport 300 -> max = 700
    CHECK_EQ((int)ui_clamp_scroll(-50, 1000, 300), 0);
    CHECK_EQ((int)ui_clamp_scroll(500, 1000, 300), 500);
    CHECK_EQ((int)ui_clamp_scroll(900, 1000, 300), 700);   // borne au max
    // contenu plus petit que le viewport -> max = 0
    CHECK_EQ((int)ui_clamp_scroll(123, 100, 300), 0);
}

static void test_visible_range(void) {
    int first, vis;
    // 100 lignes de 20px, viewport 200px (=10 lignes), scroll 0
    ui_visible_range(0, 200, 20, 100, &first, &vis);
    CHECK_EQ(first, 0);
    CHECK_EQ(vis, 12);                  // 10 + 2 de marge
    // scroll de 100px -> on saute 5 lignes
    ui_visible_range(100, 200, 20, 100, &first, &vis);
    CHECK_EQ(first, 5);
    CHECK_EQ(vis, 12);
    // pres de la fin : on ne depasse pas count
    ui_visible_range(1960, 200, 20, 100, &first, &vis);
    CHECK_EQ(first, 98);
    CHECK_EQ(vis, 2);
    // liste vide
    ui_visible_range(0, 200, 20, 0, &first, &vis);
    CHECK_EQ(vis, 0);
}

static void test_path_join(void) {
    char out[300];
    files_path_join(out, sizeof(out), "C:\\Windows", "System32");
    CHECK_STR(out, "C:\\Windows\\System32");
    files_path_join(out, sizeof(out), "C:\\", "Users");   // racine : pas de double backslash
    CHECK_STR(out, "C:\\Users");
    // Troncature : comme snprintf, au plus taille - 1 octets, toujours termine.
    char s8[8];
    files_path_join(s8, sizeof(s8), "C:\\abc", "defgh");
    CHECK_STR(s8, "C:\\abc\\");
    files_path_join(s8, sizeof(s8), "C:\\abcdefgh", "x");
    CHECK_STR(s8, "C:\\abcd");
    files_path_join(s8, sizeof(s8), "", "nom");
    CHECK_STR(s8, "\\nom");
    char s1[1];
    files_path_join(s1, sizeof(s1), "C:\\", "x");
    CHECK_STR(s1, "");
}

static void test_path_hint(void) {
    char h[64];
    // Le cas qui motive : meme debut, meme fin, la difference est au milieu.
    const char *ups[] = { "C:\\dev\\ups\\app\\output" };
    CHECK(files_path_hint("C:\\dev\\disney\\app\\output", ups, 1, h, sizeof(h)) == 1);
    CHECK(strcmp(h, "disney") == 0);
    const char *dis[] = { "C:\\dev\\disney\\app\\output" };
    CHECK(files_path_hint("C:\\dev\\ups\\app\\output", dis, 1, h, sizeof(h)) == 1);
    CHECK(strcmp(h, "ups") == 0);
    // Le parent direct suffit : c'est lui qu'on montre, pas un plus lointain.
    const char *b[] = { "C:\\x\\b\\out" };
    CHECK(files_path_hint("C:\\x\\a\\out", b, 1, h, sizeof(h)) == 1 && strcmp(h, "a") == 0);
    // Profondeurs differentes : l'autre s'arrete avant -> on se distingue des qu'il n'a plus rien.
    const char *deep[] = { "D:\\dev\\app\\output" };
    CHECK(files_path_hint("C:\\app\\output", deep, 1, h, sizeof(h)) == 1 && strcmp(h, "C:") == 0);
    // Trois homonymes : distinguer de TOUS. "client1" et "client2" partagent "app" ; "tools" se
    // distingue des le parent.
    const char *g1[] = { "C:\\client2\\app\\output", "C:\\client1\\tools\\output" };
    CHECK(files_path_hint("C:\\client1\\app\\output", g1, 2, h, sizeof(h)) == 1 && strcmp(h, "client1") == 0);
    const char *g2[] = { "C:\\client1\\app\\output", "C:\\client2\\app\\output" };
    CHECK(files_path_hint("C:\\client1\\tools\\output", g2, 2, h, sizeof(h)) == 1 && strcmp(h, "tools") == 0);
    // Casse ignoree, separateurs mixtes et '\' final : MEME chemin -> rien a distinguer.
    const char *same[] = { "c:/DEV/app/output/" };
    CHECK(files_path_hint("C:\\dev\\app\\output", same, 1, h, sizeof(h)) == 0 && h[0] == 0);
    // Personne d'autre : pas de precision.
    CHECK(files_path_hint("C:\\dev\\app\\output", NULL, 0, h, sizeof(h)) == 0);
    // Tampon minuscule : tronque proprement.
    char t[4];
    CHECK(files_path_hint("C:\\dev\\disney\\app\\output", ups, 1, t, sizeof(t)) == 1 && strcmp(t, "dis") == 0);
}

static void test_path_up(void) {
    char p1[300]; snprintf(p1, sizeof(p1), "%s", "C:\\Windows\\System32");
    files_path_up(p1); CHECK_STR(p1, "C:\\Windows");
    char p2[300]; snprintf(p2, sizeof(p2), "%s", "C:\\Windows");
    files_path_up(p2); CHECK_STR(p2, "C:\\");            // s'arrete a la racine
    char p3[300]; snprintf(p3, sizeof(p3), "%s", "C:\\");
    files_path_up(p3); CHECK_STR(p3, "C:\\");            // deja a la racine
    // UNC : un partage remonte a son serveur ; un serveur seul n'a pas de parent (jamais "\").
    char p4[300]; snprintf(p4, sizeof(p4), "%s", "\\\\nas\\photos");
    files_path_up(p4); CHECK_STR(p4, "\\\\nas");
    files_path_up(p4); CHECK_STR(p4, "\\\\nas");
}

// Prefixage \\?\ des chemins longs (logique pure, sans disque).
static void test_long_wpath(void) {
    wchar_t wp[64];
    int n = files_long_wpath("C:\\foo\\bar", wp, 64);
    CHECK(wcscmp(wp, L"\\\\?\\C:\\foo\\bar") == 0);
    CHECK_EQ(n, (int)wcslen(L"\\\\?\\C:\\foo\\bar"));
    files_long_wpath("D:\\", wp, 64);
    CHECK(wcscmp(wp, L"\\\\?\\D:\\") == 0);
    files_long_wpath("\\\\srv\\share\\x", wp, 64);             // UNC
    CHECK(wcscmp(wp, L"\\\\?\\UNC\\srv\\share\\x") == 0);
    files_long_wpath("\\\\?\\C:\\already", wp, 64);            // deja prefixe -> inchange
    CHECK(wcscmp(wp, L"\\\\?\\C:\\already") == 0);
}

// Noms que le parseur du shell ne sait pas resoudre (logique pure, sans disque).
static void test_shell_hostile(void) {
    CHECK_EQ(files_name_shell_hostile("C:\\d\\normal"),   0);
    CHECK_EQ(files_name_shell_hostile("C:\\d\\ test"),    0);   // espace de TETE : le shell resout
    CHECK_EQ(files_name_shell_hostile("C:\\d\\trail "),   1);
    CHECK_EQ(files_name_shell_hostile("C:\\d\\dot."),     1);
    CHECK_EQ(files_name_shell_hostile("C:\\d\\a.txt"),    0);   // le point n'est fatal qu'a la FIN
    CHECK_EQ(files_name_shell_hostile("C:\\d\\   "),      1);   // que des espaces
    // Seul le DERNIER segment compte : un parent malade n'empeche pas d'atteindre ses enfants.
    CHECK_EQ(files_name_shell_hostile("C:\\sub \\inner"), 0);
    CHECK_EQ(files_name_shell_hostile("C:\\sub \\"),      1);   // antislash final ignore
    CHECK_EQ(files_name_shell_hostile("C:\\"),            0);   // racine : rien a juger
    CHECK_EQ(files_name_shell_hostile(""),                0);
    CHECK_EQ(files_name_shell_hostile(NULL),              0);
    // Un octet de continuation UTF-8 vaut >= 0x80 : jamais confondu avec ' ' ni '.'.
    CHECK_EQ(files_name_shell_hostile("C:\\d\\caf\xC3\xA9"), 0);
    CHECK_EQ(files_name_shell_hostile_w(L"C:\\d\\trail "),   1);
    CHECK_EQ(files_name_shell_hostile_w(L"C:\\d\\normal"),   0);
    CHECK_EQ(files_name_shell_hostile_w(L"\\\\?\\C:\\d\\x."), 1);
}

// query_parse / query_match : la requete tapee par l'utilisateur. Fonction PURE -- ni disque,
// ni interface. Le cas qui compte est qu'un mot NON reconnu reste un terme de recherche : ce
// que l'utilisateur a tape ne doit jamais disparaitre en silence.
static void test_query(void) {
    Query q;

    // --- termes simples et cumul (ET) ---
    query_parse(&q, "rapport");
    CHECK_EQ(q.inc_n, 1); CHECK_EQ(q.exc_n, 0); CHECK_EQ((int)q.kinds, 0);
    CHECK_EQ(query_match(&q, "Rapport final.pdf", 0), 1);
    CHECK_EQ(query_match(&q, "notes.txt", 0), 0);

    query_parse(&q, "rapport 2024");                   // les DEUX, dans n'importe quel ordre
    CHECK_EQ(q.inc_n, 2);
    CHECK_EQ(query_match(&q, "rapport 2024.pdf", 0), 1);
    CHECK_EQ(query_match(&q, "2024 rapport.pdf", 0), 1);
    CHECK_EQ(query_match(&q, "rapport 2023.pdf", 0), 0);

    // --- accents et casse : herite de smatch ---
    query_parse(&q, "CAFE");
    CHECK_EQ(query_match(&q, "caf\xC3\xA9 du coin.txt", 0), 1);

    // --- exclusion ---
    query_parse(&q, "rapport -brouillon");
    CHECK_EQ(q.inc_n, 1); CHECK_EQ(q.exc_n, 1);
    CHECK_EQ(query_match(&q, "rapport final.pdf", 0), 1);
    CHECK_EQ(query_match(&q, "rapport brouillon.pdf", 0), 0);
    query_parse(&q, "-");                              // un tiret seul reste un terme
    CHECK_EQ(q.exc_n, 0); CHECK_EQ(q.inc_n, 1);

    // --- nature ---
    query_parse(&q, "type:dossier");
    CHECK_EQ(q.keywords, 1); CHECK_EQ(q.inc_n, 0);
    CHECK_EQ(query_match(&q, "Projets", 1), 1);
    CHECK_EQ(query_match(&q, "Projets", 0), 0);
    query_parse(&q, "type:file");                      // forme canonique anglaise
    CHECK_EQ(query_match(&q, "note.txt", 0), 1);
    CHECK_EQ(query_match(&q, "note", 1), 0);

    // --- categories ---
    query_parse(&q, "type:image");
    CHECK_EQ(query_match(&q, "photo.PNG", 0), 1);      // casse de l'extension ignoree
    CHECK_EQ(query_match(&q, "photo.txt", 0), 0);
    CHECK_EQ(query_match(&q, "photo.png", 1), 0);      // un DOSSIER nomme photo.png n'est pas une image
    query_parse(&q, "type:image,video");                // plusieurs valeurs = OU
    CHECK_EQ(query_match(&q, "clip.mp4", 0), 1);
    CHECK_EQ(query_match(&q, "photo.png", 0), 1);
    CHECK_EQ(query_match(&q, "note.txt", 0), 0);

    // --- extension explicite ---
    query_parse(&q, "ext:pdf");
    CHECK_EQ(query_match(&q, "rapport.pdf", 0), 1);
    CHECK_EQ(query_match(&q, "rapport.pdfx", 0), 0);   // pas un prefixe : l'extension ENTIERE
    CHECK_EQ(query_match(&q, "rapport", 1), 0);
    query_parse(&q, "ext:pdf,docx");
    CHECK_EQ(q.ext_n, 2);
    CHECK_EQ(query_match(&q, "a.docx", 0), 1);
    query_parse(&q, "ext:.pdf");                        // point tolere
    CHECK_EQ(q.ext_n, 1); CHECK_EQ(query_match(&q, "a.pdf", 0), 1);

    // --- combinaison complete ---
    query_parse(&q, "rapport type:file ext:pdf -vieux");
    CHECK_EQ(q.keywords, 2); CHECK_EQ(q.inc_n, 1); CHECK_EQ(q.exc_n, 1);
    CHECK_EQ(query_match(&q, "rapport 2024.pdf", 0), 1);
    CHECK_EQ(query_match(&q, "rapport vieux.pdf", 0), 0);
    CHECK_EQ(query_match(&q, "rapport 2024.docx", 0), 0);

    // --- ce qui n'est PAS un mot-cle reste un terme (regle centrale) ---
    query_parse(&q, "type:banane");                     // valeur inconnue
    CHECK_EQ(q.keywords, 0); CHECK_EQ(q.inc_n, 1); CHECK_EQ((int)q.kinds, 0);
    CHECK_EQ(query_match(&q, "type:banane.txt", 0), 1);
    query_parse(&q, "note:2024");                       // cle inconnue
    CHECK_EQ(q.keywords, 0); CHECK_EQ(q.inc_n, 1);
    query_parse(&q, "type:");                           // valeur vide
    CHECK_EQ(q.keywords, 0); CHECK_EQ(q.inc_n, 1);
    query_parse(&q, "C:");                              // une lettre de lecteur reste cherchable
    CHECK_EQ(q.inc_n, 1);

    // --- points d'entree degeneres ---
    query_parse(&q, "");        CHECK_EQ(query_empty(&q), 1);
    query_parse(&q, "   ");     CHECK_EQ(query_empty(&q), 1);
    query_parse(&q, NULL);      CHECK_EQ(query_empty(&q), 1);
    query_parse(&q, "  a   b  ");  CHECK_EQ(q.inc_n, 2);   // espaces multiples
    CHECK_EQ(query_empty(&q), 0);

    // --- extensions : cas limites du nom ---
    query_parse(&q, "ext:gitignore");
    CHECK_EQ(query_match(&q, ".gitignore", 0), 0);       // point de TETE : pas une extension
    query_parse(&q, "type:code");
    CHECK_EQ(query_match(&q, "main.c", 0), 1);
    CHECK_EQ(query_match(&q, "sans_extension", 0), 0);

    // --- la voie repliee donne le meme verdict que la voie brute ---
    query_parse(&q, "rapport type:image");
    { char f[512]; smatch_fold("Rapport PHOTO.png", f, (int)sizeof(f));
      CHECK_EQ(query_match_folded(&q, "Rapport PHOTO.png", f, 0),
               query_match(&q, "Rapport PHOTO.png", 0));
      CHECK_EQ(query_match_folded(&q, "Rapport PHOTO.png", f, 0), 1); }
}

// query_token_has / query_token_toggle : ce dont les BOUTONS se servent. Un bouton n'a pas
// d'etat a lui -- il lit la requete pour savoir s'il est enfonce, et l'ecrit quand on le presse.
static void test_query_token(void) {
    char t[256];

    // --- ajout sur champ vide, puis cumul ---
    t[0] = 0;
    CHECK_EQ(query_token_toggle(t, sizeof(t), "type", "image"), 1);
    CHECK_STR(t, "type:image");
    CHECK_EQ(query_token_toggle(t, sizeof(t), "type", "video"), 1);
    CHECK_STR(t, "type:image type:video");

    // --- retrait : l'espace part avec le jeton, pas de trace ---
    CHECK_EQ(query_token_toggle(t, sizeof(t), "type", "image"), 1);
    CHECK_STR(t, "type:video");
    CHECK_EQ(query_token_toggle(t, sizeof(t), "type", "video"), 1);
    CHECK_STR(t, "");

    // --- le jeton cotoie des termes, et ne les abime pas ---
    snprintf(t, sizeof(t), "%s", "rapport 2024");
    query_token_toggle(t, sizeof(t), "ext", "pdf");
    CHECK_STR(t, "rapport 2024 ext:pdf");
    query_token_toggle(t, sizeof(t), "ext", "pdf");
    CHECK_STR(t, "rapport 2024");

    // --- retrait au MILIEU : un seul espace subsiste entre les voisins ---
    snprintf(t, sizeof(t), "%s", "a type:image b");
    query_token_toggle(t, sizeof(t), "type", "image");
    CHECK_STR(t, "a b");

    // --- retrait en TETE ---
    snprintf(t, sizeof(t), "%s", "type:image rapport");
    query_token_toggle(t, sizeof(t), "type", "image");
    CHECK_STR(t, "rapport");

    // --- JETON ENTIER : ni un prefixe, ni un morceau d'un autre mot ---
    CHECK_EQ(query_token_has("type:images", "type", "image"), 0);
    CHECK_EQ(query_token_has("montype:image", "type", "image"), 0);
    CHECK_EQ(query_token_has("type:image", "type", "image"), 1);
    CHECK_EQ(query_token_has("a type:image b", "type", "image"), 1);
    CHECK_EQ(query_token_has("", "type", "image"), 0);
    CHECK_EQ(query_token_has(NULL, "type", "image"), 0);

    // Le retrait ne doit pas emporter un voisin qui lui RESSEMBLE.
    snprintf(t, sizeof(t), "%s", "type:image type:images");
    query_token_toggle(t, sizeof(t), "type", "image");
    CHECK_STR(t, "type:images");

    // --- espaces multiples deja presents : on n'en fabrique pas de nouveaux ---
    snprintf(t, sizeof(t), "%s", "rapport   ");
    query_token_toggle(t, sizeof(t), "type", "file");
    CHECK_STR(t, "rapport type:file");

    // --- ce qui ne tient pas n'est PAS tronque : mieux vaut ne rien faire ---
    char petit[12];
    snprintf(petit, sizeof(petit), "%s", "abc");
    CHECK_EQ(query_token_toggle(petit, sizeof(petit), "type", "image"), 0);
    CHECK_STR(petit, "abc");

    // --- ce que le bouton ecrit, l'analyse le relit ---
    Query q;
    t[0] = 0;
    query_token_toggle(t, sizeof(t), "type", "image");
    query_parse(&q, t);
    CHECK_EQ(q.keywords, 1);
    CHECK_EQ(query_match(&q, "photo.png", 0), 1);
    CHECK_EQ(query_match(&q, "note.txt", 0), 0);
}

// query_key_clear / query_key_count : ce dont le clic EXCLUSIF se sert. Cliquer une pastille
// veut dire "celle-ci et rien d'autre" -- donc effacer les precedentes avant d'ecrire.
// Renommage par lot : les deux etages du modele, et les noms que Windows refuse. C'est
// l'operation la plus dangereuse de l'application -- elle touche cent elements d'un coup, et
// une regle fausse ne se voit qu'apres.
static void test_rename_batch(void) {
    char s[260], e[260];

    // Coupe nom/extension : le DERNIER point, et jamais celui de tete.
    rb_split_ext("lac.jpg", 0, s, sizeof(s), e, sizeof(e));
    CHECK_STR(s, "lac"); CHECK_STR(e, "jpg");
    rb_split_ext("archive.tar.gz", 0, s, sizeof(s), e, sizeof(e));
    CHECK_STR(s, "archive.tar"); CHECK_STR(e, "gz");
    rb_split_ext(".gitignore", 0, s, sizeof(s), e, sizeof(e));
    CHECK_STR(s, ".gitignore"); CHECK_STR(e, "");
    rb_split_ext("sans-point", 0, s, sizeof(s), e, sizeof(e));
    CHECK_STR(s, "sans-point"); CHECK_STR(e, "");
    // Un DOSSIER n'a pas d'extension, meme s'il porte un point.
    rb_split_ext("mon.dossier", 1, s, sizeof(s), e, sizeof(e));
    CHECK_STR(s, "mon.dossier"); CHECK_STR(e, "");

    // --- Multi-curseurs (F2 sur plusieurs elements) : chaque nom garde le sien, chaque geste
    // s'applique a tous, a l'endroit ou se trouve SON curseur.
    {
        RbLine L[3];
        memset(L, 0, sizeof(L));
        snprintf(L[0].name, RB_EDIT_CAP, "IMG_4021.jpg");
        snprintf(L[1].name, RB_EDIT_CAP, "photo.png");
        snprintf(L[2].name, RB_EDIT_CAP, "mon.dossier"); L[2].is_dir = 1;
        rb_lines_open(L, 3);
        // Fin du RADICAL, rien de selectionne ; un dossier n'a pas d'extension : fin du nom.
        CHECK_EQ(L[0].caret, 8); CHECK_EQ(L[0].sel, 8);
        CHECK_EQ(L[1].caret, 5);
        CHECK_EQ(L[2].caret, 11);
        rb_lines_insert(L, 3, "_v2");
        CHECK_STR(L[0].name, "IMG_4021_v2.jpg");
        CHECK_STR(L[1].name, "photo_v2.png");
        CHECK_STR(L[2].name, "mon.dossier_v2");
        rb_lines_backspace(L, 3);
        CHECK_STR(L[1].name, "photo_v.png");
        rb_lines_move(L, 3, RB_HOME, 0, 0);
        rb_lines_insert(L, 3, "2026-");
        CHECK_STR(L[0].name, "2026-IMG_4021_v.jpg");
        // Ctrl+Maj+Droite : le mot suivant de CHAQUE nom (separateurs compris) ; taper le remplace.
        rb_lines_move(L, 3, RB_RIGHT, 1, 1);
        rb_lines_insert(L, 3, "X");
        CHECK_STR(L[0].name, "2026-X4021_v.jpg");
        CHECK_STR(L[1].name, "2026-Xv.png");
        // Suppr en fin de nom : rien a retirer.
        rb_lines_move(L, 3, RB_END, 0, 0);
        rb_lines_delete(L, 3);
        CHECK_STR(L[0].name, "2026-X4021_v.jpg");
        // Gauche avec une selection, sans Maj : replie sur le bord gauche, ne recule pas en plus.
        rb_lines_select_all(L, 1);
        rb_lines_move(L, 1, RB_LEFT, 0, 0);
        CHECK_EQ(L[0].caret, 0); CHECK_EQ(L[0].sel, 0);

        // Un caractere accentue = deux octets, mais UN pas de curseur et UN Retour arriere.
        snprintf(L[0].name, RB_EDIT_CAP, "\xC3\xA9t\xC3\xA9.txt");
        rb_lines_open(L, 1);
        CHECK_EQ(L[0].caret, 5);
        rb_lines_backspace(L, 1);
        CHECK_STR(L[0].name, "\xC3\xA9t.txt");
        CHECK_EQ(rb_char_delta(L[0].name, 0, L[0].caret), 2);
        CHECK_EQ(rb_char_delta(L[0].name, L[0].caret, 0), -2);

        // Souris : la ligne cliquee a bouge de 4 caracteres ; les autres suivent, bornees a leur nom.
        snprintf(L[0].name, RB_EDIT_CAP, "abcdef"); L[0].caret = L[0].sel = 4;
        snprintf(L[1].name, RB_EDIT_CAP, "xy");     L[1].caret = L[1].sel = 0;
        rb_lines_follow(L, 2, 0, 4, 4);
        CHECK_EQ(L[0].caret, 4);
        CHECK_EQ(L[1].caret, 2); CHECK_EQ(L[1].sel, 2);
    }
    // Collage : une ligne, sans caractere interdit, jamais un caractere coupe a la capacite.
    {
        char c[16];
        rb_clean_text("a:b\r\nc", c, sizeof(c));          CHECK_STR(c, "ab");
        rb_clean_text("abc\xC3\xA9", c, 5);               CHECK_STR(c, "abc");
        rb_clean_text("abc\xC3\xA9", c, 6);               CHECK_STR(c, "abc\xC3\xA9");
    }
    // Verdict du lot : doublons (casse ignoree), noms refuses -- mais seulement sur ce qui CHANGE.
    {
        RbLine K[4];
        memset(K, 0, sizeof(K));
        const char *orig[4] = { "a.txt", "x.txt", "y.txt", "fini." };
        snprintf(K[0].name, RB_EDIT_CAP, "a.txt");     // inchange
        snprintf(K[1].name, RB_EDIT_CAP, "B.txt");
        snprintf(K[2].name, RB_EDIT_CAP, "b.txt");     // meme nom que K[1] pour Windows
        snprintf(K[3].name, RB_EDIT_CAP, "fini.");     // inchange : deja sur le disque, pas a juger
        unsigned char bad[4];
        CHECK_EQ(rb_lines_check(K, orig, NULL, 4, bad), 2);
        CHECK_EQ(bad[0], RB_OK); CHECK_EQ(bad[1], RB_DUP); CHECK_EQ(bad[2], RB_DUP); CHECK_EQ(bad[3], RB_OK);
        // Une ligne qui en REJOINT une inchangee : les deux sont signalees.
        snprintf(K[1].name, RB_EDIT_CAP, "A.TXT");
        snprintf(K[2].name, RB_EDIT_CAP, "con.txt");
        CHECK_EQ(rb_lines_check(K, orig, NULL, 4, bad), 3);
        CHECK_EQ(bad[0], RB_DUP); CHECK_EQ(bad[1], RB_DUP); CHECK_EQ(bad[2], RB_RESERVED);
        // Deux dossiers differents (resultats de recherche) : meme nom permis.
        const char *dirs[4] = { "C:\\a", "C:\\b", "C:\\c", "C:\\d" };
        CHECK_EQ(rb_lines_check(K, orig, dirs, 4, bad), 1);
    }

    // --- Ce que Windows refuse, et qu'on doit savoir AVANT de toucher au disque ---
    CHECK_EQ(rb_validate("normal.txt"), RB_OK);
    CHECK_EQ(rb_validate(""), RB_EMPTY);
    CHECK_EQ(rb_validate("a/b.txt"), RB_BADCHAR);
    CHECK_EQ(rb_validate("a:b.txt"), RB_BADCHAR);
    CHECK_EQ(rb_validate("a?b.txt"), RB_BADCHAR);
    // Le piege du fil de bugs : le shell replie l'espace et le point FINAUX en silence, et le
    // fichier pose ne porte alors pas le nom demande.
    CHECK_EQ(rb_validate("fini."), RB_TRAILING);
    CHECK_EQ(rb_validate("fini "), RB_TRAILING);
    CHECK_EQ(rb_validate(".gitignore"), RB_OK);      // point de TETE : parfaitement valide
    // Reserves depuis MS-DOS, extension comprise.
    CHECK_EQ(rb_validate("CON"), RB_RESERVED);
    CHECK_EQ(rb_validate("con.txt"), RB_RESERVED);
    CHECK_EQ(rb_validate("COM3.log"), RB_RESERVED);
    CHECK_EQ(rb_validate("LPT9"), RB_RESERVED);
    CHECK_EQ(rb_validate("COM0"), RB_OK);            // COM0 n'existe pas
    CHECK_EQ(rb_validate("console.txt"), RB_OK);     // commence par "con", n'est pas "con"
    {   char lg[300]; memset(lg, 'a', 260); lg[260] = 0;
        CHECK_EQ(rb_validate(lg), RB_TOOLONG); }
}

static void test_collections(void) {
    collections_free_all();

    int fam = col_create("Famille");
    int trv = col_create("Travail");
    CHECK(fam > 0 && trv > 0 && fam != trv);
    CHECK_EQ(col_count(), 2);
    CHECK_STR(col_name(fam), "Famille");
    // L'ordre du panneau est celui de la creation : c'est celui que l'utilisateur a sous les yeux.
    CHECK_EQ(col_id_at(0), fam);
    CHECK_EQ(col_id_at(1), trv);

    // Le NOM n'est pas l'identite : le renommer ne change pas ce qui designe la collection.
    col_set_name(fam, "Vacances");
    CHECK_STR(col_name(fam), "Vacances");
    CHECK_EQ(col_index(fam), 0);

    CHECK_EQ(col_add(fam, "C:\\p\\lac.jpg"), 1);
    CHECK_EQ(col_add(fam, "C:\\p\\mer.jpg"), 1);
    CHECK_EQ(col_item_count(fam), 2);
    // Deposer deux fois le meme element ne veut rien dire -- et la casse ne fait pas deux fichiers.
    CHECK_EQ(col_add(fam, "C:\\p\\lac.jpg"), 0);
    CHECK_EQ(col_add(fam, "c:/P/LAC.JPG"), 0);
    CHECK_EQ(col_item_count(fam), 2);
    CHECK(col_contains(fam, "C:\\p\\mer.jpg"));
    CHECK(!col_contains(trv, "C:\\p\\mer.jpg"));

    // Un meme element peut vivre dans plusieurs collections : c'est tout l'interet par rapport
    // a un dossier, ou il faudrait le copier.
    col_add(trv, "C:\\p\\lac.jpg");
    CHECK_EQ(col_membership("C:\\p\\lac.jpg"), 2);
    CHECK_EQ(col_membership("C:\\p\\mer.jpg"), 1);
    CHECK_EQ(col_membership("C:\\p\\jamais.jpg"), 0);

    // Renommer un element n'en fait pas un autre : son rangement le suit PARTOUT a la fois.
    collections_path_renamed("C:\\p\\lac.jpg", "C:\\p\\lac-2019.jpg");
    CHECK(col_contains(fam, "C:\\p\\lac-2019.jpg"));
    CHECK(col_contains(trv, "C:\\p\\lac-2019.jpg"));
    CHECK(!col_contains(fam, "C:\\p\\lac.jpg"));
    // L'ordre de depot est preserve : le membre renomme garde sa place, il n'est pas remis a la fin.
    CHECK_STR(col_item(fam, 0), "C:\\p\\lac-2019.jpg");

    // Renommer VERS un nom deja range ne doit pas laisser deux lignes pour un seul fichier.
    collections_path_renamed("C:\\p\\mer.jpg", "C:\\p\\lac-2019.jpg");
    CHECK_EQ(col_item_count(fam), 1);

    CHECK_EQ(col_remove(fam, "C:\\p\\lac-2019.jpg"), 1);
    CHECK_EQ(col_remove(fam, "C:\\p\\lac-2019.jpg"), 0);
    CHECK_EQ(col_item_count(fam), 0);

    // --- L'adresse navigable ---
    char ad[64];
    col_path_for(trv, ad, sizeof(ad));
    CHECK_EQ(col_path_id(ad), trv);
    CHECK_EQ(col_path_id("C:\\Windows"), -1);
    CHECK_EQ(col_path_id("::ThisPC"), -1);
    CHECK_EQ(col_path_id("::col:"), -1);       // sans numero, ca ne designe rien
    CHECK_EQ(col_path_id("::col:3x"), -1);     // ni un numero suivi d'autre chose

    // Un numero n'est JAMAIS reattribue : une adresse restee dans un historique ne doit pas se
    // mettre a designer une collection creee apres coup.
    col_delete(fam);
    int neuf = col_create("Neuve");
    CHECK(neuf != fam);
    CHECK_EQ(col_index(fam), -1);
    CHECK_STR(col_name(fam), "");
    // La suppression tasse la liste sans la melanger.
    CHECK_EQ(col_id_at(0), trv);

    collections_free_all();
    CHECK_EQ(col_count(), 0);
}

// Les collections vues en ETIQUETTES : couleur, masque par chemin, bascule d'un lot, nom de requete.
static void test_tags(void) {
    int a = col_create("Client A"), b = col_create("Urgent");
    // Deux etiquettes neuves ne prennent pas la meme couleur.
    CHECK(col_color(a) != 0 && col_color(b) != 0 && col_color(a) != col_color(b));
    col_set_color(b, 0x00123456u);
    CHECK_EQ(col_color(b), 0xFF123456u);

    const char *lot[] = { "C:\\d\\devis.pdf", "C:\\d\\budget.xlsx" };
    // Le lot ne l'a pas : poser. Le lot l'a en entier : retirer. Le meme geste fait les deux.
    CHECK_EQ(col_toggle(a, lot, 2), 1);
    CHECK_EQ(col_mask_of("c:/D/DEVIS.PDF"), 1ull << 0);        // casse et barre indifferentes
    CHECK_EQ(col_toggle(b, lot, 1), 1);
    CHECK_EQ(col_mask_of("C:\\d\\devis.pdf"), (1ull << 0) | (1ull << 1));
    CHECK_EQ(col_mask_of("C:\\d\\budget.xlsx"), 1ull << 0);
    // Lot MIXTE (l'un l'a, l'autre non) : on complete, on ne retire pas.
    CHECK_EQ(col_toggle(b, lot, 2), 1);
    CHECK_EQ(col_item_count(b), 2);
    CHECK_EQ(col_toggle(b, lot, 2), -1);
    CHECK_EQ(col_item_count(b), 0);
    CHECK_EQ(col_mask_of("C:\\d\\devis.pdf"), 1ull << 0);
    CHECK_EQ(col_mask_of("C:\\d\\autre.pdf"), 0);

    // Un renommage suit dans le masque aussi.
    unsigned g0 = col_generation();
    collections_path_renamed("C:\\d\\devis.pdf", "C:\\d\\devis-v2.pdf");
    CHECK(col_generation() != g0);
    CHECK_EQ(col_mask_of("C:\\d\\devis-v2.pdf"), 1ull << 0);
    CHECK_EQ(col_mask_of("C:\\d\\devis.pdf"), 0);

    // Nom de requete : casse indifferente, '_' pour l'espace.
    CHECK_EQ(col_find_name("client_a"), a);
    CHECK_EQ(col_find_name("URGENT"), b);
    CHECK_EQ(col_find_name("Client"), -1);

    // Supprimer une etiquette fait glisser les rangs suivants : le masque suit.
    col_add(b, "C:\\d\\budget.xlsx");
    CHECK_EQ(col_mask_of("C:\\d\\budget.xlsx"), (1ull << 0) | (1ull << 1));
    col_delete(a);
    CHECK_EQ(col_mask_of("C:\\d\\budget.xlsx"), 1ull << 0);

    collections_free_all();
    CHECK_EQ(col_mask_of("C:\\d\\budget.xlsx"), 0);
}

// "tag:" dans une requete, avec un traducteur factice : Client A = bit 0, Urgent = bit 1.
static unsigned long long fake_tag_bit(const char *n) {
    if (_stricmp(n, "Client A") == 0 || _stricmp(n, "client_a") == 0) return 1ull << 0;
    if (_stricmp(n, "Urgent") == 0) return 1ull << 1;
    return 0;
}
static unsigned long long fake_tag_mask(const char *p) {
    if (strcmp(p, "C:\\x\\les-deux.pdf") == 0) return 3;
    if (strcmp(p, "C:\\x\\client.pdf") == 0)   return 1;
    return 0;
}
static unsigned fake_tag_gen(void) { return 7; }

static void test_query_tags(void) {
    Query q;
    query_set_tags(NULL, NULL, NULL);
    query_parse(&q, "tag:Urgent");
    CHECK(query_has_tags(&q));
    CHECK(!query_tags_ok(&q, "C:\\x\\les-deux.pdf"));   // sans branchement, rien ne passe

    query_set_tags(fake_tag_bit, fake_tag_mask, fake_tag_gen);
    CHECK_EQ(query_tags_gen(), 7u);
    query_parse(&q, "tag:\"Client A\" devis");
    CHECK_EQ(q.tag_inc_n, 1);
    CHECK_STR(q.tag_inc[0], "Client A");
    CHECK_EQ(q.inc_n, 1);                                // "devis" reste un terme de nom
    CHECK(query_tags_ok(&q, "C:\\x\\client.pdf"));
    CHECK(!query_tags_ok(&q, "C:\\x\\rien.pdf"));

    // Plusieurs tag: = ET ; -tag: = SAUF.
    query_parse(&q, "tag:client_a tag:urgent");
    CHECK(query_tags_ok(&q, "C:\\x\\les-deux.pdf"));
    CHECK(!query_tags_ok(&q, "C:\\x\\client.pdf"));
    query_parse(&q, "tag:client_a -tag:Urgent");
    CHECK(!query_tags_ok(&q, "C:\\x\\les-deux.pdf"));
    CHECK(query_tags_ok(&q, "C:\\x\\client.pdf"));

    // Une etiquette exigee inconnue ne laisse RIEN passer ; exclure une inconnue n'ecarte rien.
    query_parse(&q, "tag:Clie");
    CHECK(!query_tags_ok(&q, "C:\\x\\client.pdf"));
    query_parse(&q, "-tag:Inconnue");
    CHECK(query_tags_ok(&q, "C:\\x\\rien.pdf"));
    CHECK(!query_empty(&q));
    // L'index de noms ne verifie pas les etiquettes : une requete qui n'a qu'elles n'a aucun
    // critere pour lui (sinon il rendrait des noms au hasard).
    CHECK(!query_has_name_criteria(&q));
    query_parse(&q, "tag:urgent devis");
    CHECK(query_has_name_criteria(&q));
    query_parse(&q, "type:image tag:urgent");
    CHECK(query_has_name_criteria(&q));

    // Retrait des jetons d'etiquette, guillemets compris ; le reste garde son ordre.
    char out[128];
    query_strip_tags("devis tag:\"Client A\" -tag:Urgent type:pdf -brouillon", out, (int)sizeof(out));
    CHECK_STR(out, "devis type:pdf -brouillon");
    query_strip_tags("tag:a", out, (int)sizeof(out));
    CHECK_STR(out, "");
    query_strip_tags("  tagada  -tagline ", out, (int)sizeof(out));   // ce ne sont pas des etiquettes
    CHECK_STR(out, "tagada -tagline");
    query_set_tags(NULL, NULL, NULL);
}

static void test_prunegate(void) {
    PruneGate g = { 0 };
    const char *s1[] = { "a.txt", "b.xlsx", "c.pdf" };
    const char **out = NULL;

    // Premier scan d'un dossier : on retient, on n'elague PAS -- meme si l'on arrive dedans
    // pendant qu'un fichier s'y reecrit, il n'y a rien a quoi comparer.
    CHECK_EQ(prunegate_step(&g, "C:\\m", s1, 3, &out), -1);
    CHECK(out == NULL);

    // Deuxieme scan, b.xlsx absent (fenetre d'enregistrement) : l'union le contient encore, un
    // elagage qui teste l'appartenance ne le retirera donc pas.
    const char *s2[] = { "a.txt", "c.pdf" };
    int n = prunegate_step(&g, "C:\\m", s2, 2, &out);
    CHECK_EQ(n, 5);   // 2 courants + 3 retenus (doublons sans consequence)
    int seen_b = 0, seen_a = 0;
    for (int i = 0; i < n; i++) { if (strcmp(out[i], "b.xlsx") == 0) seen_b = 1; if (strcmp(out[i], "a.txt") == 0) seen_a = 1; }
    CHECK(seen_b); CHECK(seen_a);
    free(out); out = NULL;

    // Troisieme scan, b.xlsx toujours absent : il n'est plus dans l'union -- la suppression est
    // confirmee, l'elagage peut avoir lieu. Une vraie suppression coute donc un scan de plus.
    n = prunegate_step(&g, "C:\\m", s2, 2, &out);
    CHECK_EQ(n, 4);
    seen_b = 0;
    for (int i = 0; i < n; i++) if (strcmp(out[i], "b.xlsx") == 0) seen_b = 1;
    CHECK(!seen_b);
    free(out); out = NULL;

    // Changer de dossier remet la porte a zero : premier scan la-bas, pas d'elagage.
    CHECK_EQ(prunegate_step(&g, "C:\\autre", s1, 3, &out), -1);
    // ...et la casse du chemin ne compte pas : c'est le meme dossier.
    n = prunegate_step(&g, "c:\\AUTRE", s2, 2, &out);
    CHECK_EQ(n, 5);
    free(out); out = NULL;

    // Un scan VIDE reussi (dossier vide) est un scan comme un autre : deux de suite confirment.
    n = prunegate_step(&g, "c:\\AUTRE", NULL, 0, &out);
    CHECK_EQ(n, 2);
    free(out); out = NULL;
    n = prunegate_step(&g, "c:\\AUTRE", NULL, 0, &out);
    CHECK_EQ(n, 0);
    free(out); out = NULL;

    prunegate_free(&g);
    CHECK_EQ(g.n, 0);
    CHECK(g.dir[0] == 0);
}

static void test_grep(void) {
    GrepOpts o; memset(&o, 0, sizeof(o)); o.accents = 1;
    GrepNeedle n; GrepHit h[16]; GrepStats st;
    const char *txt = "premiere ligne\r\nLe CAFE du matin\nun cafe, deux cafes\nrien ici\n";

    // Casse ignoree par defaut ; deux correspondances sur une meme ligne comptent deux fois.
    grep_prepare(&n, "cafe", &o);
    int k = grep_buffer(txt, strlen(txt), &n, h, 16, &st);
    CHECK_EQ(k, 3);
    CHECK_EQ(h[0].line, 2); CHECK_STR(h[0].text, "Le CAFE du matin");   // CR retire
    CHECK_EQ(h[0].lo, 3); CHECK_EQ(h[0].hi, 7);
    CHECK_EQ(h[1].line, 3); CHECK_EQ(h[2].line, 3);
    CHECK_EQ(st.lines, 4); CHECK(!st.truncated); CHECK_EQ(st.folded_lines, 0);   // tout ASCII : zero repli

    // Mot entier : "cafes" ne compte plus, "cafe," oui.
    o.whole_word = 1; grep_prepare(&n, "cafe", &o);
    CHECK_EQ(grep_buffer(txt, strlen(txt), &n, h, 16, &st), 2);
    o.whole_word = 0;

    // Casse exacte : CAFE exclu.
    o.match_case = 1; grep_prepare(&n, "cafe", &o);
    CHECK_EQ(grep_buffer(txt, strlen(txt), &n, h, 16, &st), 2);
    o.match_case = 0;

    // ACCENTS : "cafe" trouve "cafe" accentue, et la plage rendue est celle des octets d'ORIGINE
    // (c a f + 2 octets pour le e accentue = 5 octets), pas celle de la forme repliee.
    const char *acc = "un caf\xC3\xA9 serr\xC3\xA9\n";
    grep_prepare(&n, "cafe", &o);
    k = grep_buffer(acc, strlen(acc), &n, h, 16, &st);
    CHECK_EQ(k, 1); CHECK_EQ(h[0].lo, 3); CHECK_EQ(h[0].hi, 8); CHECK_EQ(st.folded_lines, 1);
    CHECK(memcmp(h[0].text + h[0].lo, "caf\xC3\xA9", 5) == 0);
    // ...et l'aiguille accentuee trouve les formes sans accent.
    grep_prepare(&n, "caf\xC3\xA9", &o);
    CHECK_EQ(grep_buffer(txt, strlen(txt), &n, h, 16, &st), 3);
    // Accents NON ignores : le e accentue n'est plus un e.
    o.accents = 0; grep_prepare(&n, "cafe", &o);
    CHECK_EQ(grep_buffer(acc, strlen(acc), &n, h, 16, &st), 0);
    o.accents = 1;

    // Plafond : on s'arrete et on le dit.
    grep_prepare(&n, "cafe", &o);
    CHECK_EQ(grep_buffer(txt, strlen(txt), &n, h, 2, &st), 2); CHECK(st.truncated);

    // Ligne longue : l'extrait est une fenetre autour du match, rognee des deux cotes, et la
    // plage est recalee dans la fenetre.
    char longl[600]; memset(longl, 'x', 599); longl[599] = 0; memcpy(longl + 400, "cafe", 4);
    k = grep_buffer(longl, 599, &n, h, 16, &st);
    CHECK_EQ(k, 1); CHECK(h[0].cut_left); CHECK(h[0].cut_right);
    CHECK((int)strlen(h[0].text) < GREP_EXCERPT);
    CHECK(memcmp(h[0].text + h[0].lo, "cafe", 4) == 0);
    // ...sans jamais couper un caractere UTF-8 en deux : la fenetre commence sur un octet de tete.
    char longu[700]; for (int i = 0; i < 690; i += 2) { longu[i] = '\xC3'; longu[i + 1] = '\xA9'; }
    memcpy(longu + 400, "cafe", 4); longu[690] = 0;
    k = grep_buffer(longu, 690, &n, h, 16, &st);
    CHECK_EQ(k, 1); CHECK(((unsigned char)h[0].text[0] & 0xC0) != 0x80);
    CHECK(memcmp(h[0].text + h[0].lo, "cafe", 4) == 0);

    // Aiguille vide : refusee, pas "tout matche".
    grep_prepare(&n, "", &o);
    CHECK_EQ(grep_buffer(txt, strlen(txt), &n, h, 16, &st), GREP_BAD_NEEDLE);
    CHECK(grep_is_binary("abc\0def", 7)); CHECK(!grep_is_binary("abcdef", 6));

    // --- Fichiers : BOM UTF-8 saute, UTF-16 converti, binaire ecarte, plafond de taille.
    char tmp[MAX_PATH], f[MAX_PATH + 64];
    GetTempPathA(MAX_PATH, tmp);
    grep_prepare(&n, "cafe", &o);
    snprintf(f, sizeof(f), "%sfc_grep_u8.txt", tmp);
    { FILE *fp = NULL; fopen_s(&fp, f, "wb"); CHECK(fp != NULL);
      if (fp) { fputs("\xEF\xBB\xBFligne un\ncaf\xC3\xA9 ici\n", fp); fclose(fp); } }
    k = grep_file(f, &n, h, 16, &st); CHECK_EQ(k, 1); CHECK_EQ(h[0].line, 2); CHECK_EQ(h[0].lo, 0);
    DeleteFileA(f);
    snprintf(f, sizeof(f), "%sfc_grep_u16.txt", tmp);
    { FILE *fp = NULL; fopen_s(&fp, f, "wb"); CHECK(fp != NULL);
      if (fp) { const wchar_t *w = L"\xFEFFun\ncaf\x00E9 en utf-16\n"; fwrite(w, 2, wcslen(w), fp); fclose(fp); } }
    k = grep_file(f, &n, h, 16, &st); CHECK_EQ(k, 1); CHECK_EQ(h[0].line, 2);
    CHECK_STR(h[0].text, "caf\xC3\xA9 en utf-16");
    DeleteFileA(f);
    snprintf(f, sizeof(f), "%sfc_grep_bin.dat", tmp);
    { FILE *fp = NULL; fopen_s(&fp, f, "wb"); CHECK(fp != NULL);
      if (fp) { fwrite("cafe\0\0\0cafe", 1, 11, fp); fclose(fp); } }
    CHECK_EQ(grep_file(f, &n, h, 16, &st), GREP_SKIP_BINARY);
    o.max_bytes = 4; grep_prepare(&n, "cafe", &o);
    CHECK_EQ(grep_file(f, &n, h, 16, &st), GREP_SKIP_SIZE);
    DeleteFileA(f);
    CHECK_EQ(grep_file("C:\\n_existe_pas_fc\\x.txt", &n, h, 16, &st), GREP_ERR_OPEN);

    // Colonne de l'apercu (tabulations developpees, CR invisible) -> position dans la ligne
    // brute : c'est ce qui fait copier le fichier tel qu'il est ecrit.
    {   const char *raw = "\tab\tc\r";   // affiche : "    ab    c"
        int rn = (int)strlen(raw);
        CHECK_EQ(grep_display_to_raw(raw, rn, 0), 0);
        CHECK_EQ(grep_display_to_raw(raw, rn, 1), 0);    // dans la 1re tabulation, pres du debut
        CHECK_EQ(grep_display_to_raw(raw, rn, 3), 1);    // pres de sa fin
        CHECK_EQ(grep_display_to_raw(raw, rn, 4), 1);    // 'a'
        CHECK_EQ(grep_display_to_raw(raw, rn, 5), 2);    // 'b'
        CHECK_EQ(grep_display_to_raw(raw, rn, 6), 3);    // la 2e tabulation
        CHECK_EQ(grep_display_to_raw(raw, rn, 10), 4);   // 'c'
        CHECK_EQ(grep_display_to_raw(raw, rn, 11), 5);   // fin de ligne : avant le CR
        CHECK_EQ(grep_display_to_raw(raw, rn, 99), rn);  // au-dela : la fin
        CHECK_EQ(grep_display_to_raw("", 0, 3), 0);
    }

    // Ligne plus longue que l'extrait : la fenetre est rognee, mais base + lo retrouve la
    // correspondance dans la LIGNE (la recherche dans l'apercu en depend).
    {   static char glong[700];
        memset(glong, 'x', 600); memcpy(glong + 500, "Cible", 5); glong[600] = 0;
        GrepOpts o2; memset(&o2, 0, sizeof(o2));
        GrepNeedle n2; grep_prepare(&n2, "cible", &o2);
        CHECK_EQ(grep_buffer(glong, 600, &n2, h, 16, &st), 1);
        CHECK(h[0].cut_left);
        CHECK_EQ(h[0].base + h[0].lo, 500);
        CHECK_EQ(h[0].base + h[0].hi, 505);
        CHECK_EQ(grep_buffer("ab cible", 8, &n2, h, 16, &st), 1);
        CHECK_EQ(h[0].base, 0);
        CHECK_EQ(h[0].lo, 3);
    }
}

static void write_small_file(const char *path, const char *text) {
    FILE *fp = NULL; fopen_s(&fp, path, "wb"); CHECK(fp != NULL);
    if (fp) { fputs(text, fp); fclose(fp); }
}
static int abort_always(void *ctx) { (void)ctx; return 1; }

static void test_grepset(void) {
    // --- Masque de noms : motifs separes par virgules/espaces, '*' et '?', casse ignoree.
    CHECK(grepset_mask_match("main.c", "*.c"));
    CHECK(grepset_mask_match("MAIN.C", "*.c"));
    CHECK(!grepset_mask_match("main.h", "*.c"));
    CHECK(grepset_mask_match("main.h", "*.c, *.h"));
    CHECK(grepset_mask_match("main.h", "*.c *.h"));
    CHECK(grepset_mask_match("x", ""));          // vide : tout passe
    CHECK(grepset_mask_match("x", " , "));       // fait de separateurs : pareil
    CHECK(grepset_mask_match("x", NULL));
    CHECK(grepset_mask_match("a1.txt", "a?.txt")); CHECK(!grepset_mask_match("a12.txt", "a?.txt"));
    CHECK(grepset_mask_match("readme", "read*"));  CHECK(grepset_mask_match("abc", "*"));
    CHECK(grepset_mask_match("abc", "a*b*c"));     CHECK(!grepset_mask_match("abd", "a*b*c"));
    CHECK(grepset_mask_match("x.tar.gz", "*.gz")); CHECK(grepset_mask_match("x.tar.gz", "*.tar.*"));
    CHECK(!grepset_mask_match("", "?"));           CHECK(grepset_mask_match("", "*"));
    // Avec des virgules, un motif peut contenir des espaces ; sans, les espaces separent.
    CHECK(grepset_mask_match("System Volume Information", ".git, System Volume Information"));
    CHECK(!grepset_mask_match("System", ".git, System Volume Information"));
    CHECK(grepset_mask_match("System", ".git System Volume Information"));
    CHECK(grepset_mask_match("$Recycle.Bin", ".git, node_modules, $Recycle.Bin, System Volume Information"));
    CHECK(!grepset_mask_match("Recycle", ".git, node_modules, $Recycle.Bin"));

    // --- Parcours : un petit arbre dans %TEMP%.
    char tmp[MAX_PATH], root[MAX_PATH + 32], p[MAX_PATH + 96];
    GetTempPathA(MAX_PATH, tmp);
    snprintf(root, sizeof(root), "%sfc_grepset", tmp);
    CreateDirectoryA(root, NULL);
    snprintf(p, sizeof(p), "%s\\sub", root);       CreateDirectoryA(p, NULL);
    snprintf(p, sizeof(p), "%s\\sub\\deep", root); CreateDirectoryA(p, NULL);
    snprintf(p, sizeof(p), "%s\\empty", root);     CreateDirectoryA(p, NULL);
    snprintf(p, sizeof(p), "%s\\a.txt", root);          write_small_file(p, "hello");
    snprintf(p, sizeof(p), "%s\\b.c", root);            write_small_file(p, "int x;");
    snprintf(p, sizeof(p), "%s\\sub\\c.txt", root);     write_small_file(p, "c");
    snprintf(p, sizeof(p), "%s\\sub\\deep\\d.txt", root); write_small_file(p, "dd");

    snprintf(p, sizeof(p), "%s\\.git", root);           CreateDirectoryA(p, NULL);
    snprintf(p, sizeof(p), "%s\\.git\\HEAD", root);     write_small_file(p, "ref");

    GrepSet s; grepset_init(&s);
    // A plat : les deux fichiers de la racine, un seul dossier lu.
    CHECK(grepset_walk(&s, root, 0, NULL, NULL, NULL, NULL, NULL));
    CHECK_EQ(s.n, 2); CHECK_EQ(s.dirs, 1);
    CHECK_STR(grepset_dir(&s, 0), root);
    CHECK_EQ(s.f[0].dir_off, s.f[1].dir_off);   // le dossier n'est pose qu'une fois par dossier
    {   // taille relevee au passage
        int ia = strcmp(grepset_name(&s, 0), "a.txt") == 0 ? 0 : 1;
        CHECK_STR(grepset_name(&s, ia), "a.txt"); CHECK_EQ((int)s.f[ia].size, 5);
    }
    // Ajout d'un fichier seul.
    CHECK(grepset_add(&s, root, "solo.txt", 3, 42)); CHECK_EQ(s.n, 3);
    CHECK_EQ((int)s.f[2].mtime, 42);
    CHECK_STR(grepset_name(&s, 2), "solo.txt");
    grepset_free(&s);

    // En profondeur, .git EXCLU : quatre fichiers, quatre dossiers lus (dont le vide) ; les
    // fichiers de la racine AVANT ceux des enfants, et d.txt tout au fond.
    grepset_init(&s);
    CHECK(grepset_walk(&s, root, 1, NULL, NULL, ".git, node_modules", NULL, NULL));
    CHECK_EQ(s.n, 4); CHECK_EQ(s.dirs, 4); CHECK(!s.truncated);
    CHECK_STR(grepset_dir(&s, 0), root); CHECK_STR(grepset_dir(&s, 1), root);
    {   int id = -1;
        for (int i = 0; i < s.n; i++) if (strcmp(grepset_name(&s, i), "d.txt") == 0) id = i;
        CHECK(id >= 0);
        if (id >= 0) { const char *d = grepset_dir(&s, id); size_t dl = strlen(d);
                       CHECK(dl > 9 && strcmp(d + dl - 9, "\\sub\\deep") == 0); }
    }
    grepset_free(&s);

    // Sans exclusion : le .git et son fichier entrent dans l'ensemble.
    grepset_init(&s);
    CHECK(grepset_walk(&s, root, 1, NULL, NULL, NULL, NULL, NULL));
    CHECK_EQ(s.n, 5); CHECK_EQ(s.dirs, 5);
    grepset_free(&s);

    // Types de fichiers ecartes : les .txt n'entrent pas, les dossiers sont tous lus quand meme.
    grepset_init(&s);
    CHECK(grepset_walk(&s, root, 1, NULL, NULL, ".git", "*.txt, *.png", NULL));
    CHECK_EQ(s.n, 1); CHECK_EQ(s.dirs, 4);
    CHECK_STR(grepset_name(&s, 0), "b.c");
    grepset_free(&s);
    // Seuls types lus : le reste n'entre pas ; ce qui est aussi ecarte non plus.
    grepset_init(&s);
    CHECK(grepset_walk(&s, root, 1, NULL, NULL, ".git", NULL, "*.c,"));
    CHECK_EQ(s.n, 1); CHECK_EQ(s.dirs, 4);
    CHECK_STR(grepset_name(&s, 0), "b.c");
    grepset_free(&s);
    grepset_init(&s);
    CHECK(grepset_walk(&s, root, 1, NULL, NULL, ".git", "*.txt,", "*.txt, *.c,"));
    CHECK_EQ(s.n, 1);
    grepset_free(&s);
    // Aucun type lu : aucun fichier, les dossiers sont parcourus quand meme.
    grepset_init(&s);
    CHECK(grepset_walk(&s, root, 1, NULL, NULL, ".git", NULL, ""));
    CHECK_EQ(s.n, 0); CHECK_EQ(s.dirs, 4);
    grepset_free(&s);
    // Un seul motif avec des espaces, virgule finale : reste en mode virgule, donc entier.
    grepset_init(&s);
    CHECK(grepset_walk(&s, root, 1, NULL, NULL, NULL, "a b c,", NULL));
    CHECK_EQ(s.n, 5);
    grepset_free(&s);

    // Abandon : sonde a chaque entree, le parcours rend 0 et n'a rien range.
    grepset_init(&s);
    CHECK(!grepset_walk(&s, root, 1, abort_always, NULL, NULL, NULL, NULL));
    CHECK_EQ(s.n, 0);
    grepset_free(&s);

    // Dossier inexistant : pas une erreur, juste rien.
    grepset_init(&s);
    CHECK(grepset_walk(&s, "C:\\n_existe_pas_fc_grepset", 1, NULL, NULL, NULL, NULL, NULL));
    CHECK_EQ(s.n, 0); CHECK_EQ(s.dirs, 0);
    grepset_free(&s);

    snprintf(p, sizeof(p), "%s\\.git\\HEAD", root);       DeleteFileA(p);
    snprintf(p, sizeof(p), "%s\\.git", root);             RemoveDirectoryA(p);
    snprintf(p, sizeof(p), "%s\\sub\\deep\\d.txt", root); DeleteFileA(p);
    snprintf(p, sizeof(p), "%s\\sub\\c.txt", root);       DeleteFileA(p);
    snprintf(p, sizeof(p), "%s\\b.c", root);              DeleteFileA(p);
    snprintf(p, sizeof(p), "%s\\a.txt", root);            DeleteFileA(p);
    snprintf(p, sizeof(p), "%s\\sub\\deep", root);        RemoveDirectoryA(p);
    snprintf(p, sizeof(p), "%s\\sub", root);              RemoveDirectoryA(p);
    snprintf(p, sizeof(p), "%s\\empty", root);            RemoveDirectoryA(p);
    RemoveDirectoryA(root);
}

static void test_query_key(void) {
    char t[256];

    snprintf(t, sizeof(t), "%s", "rapport type:image type:video ext:pdf");
    CHECK_EQ(query_key_count(t, "type"), 2);
    CHECK_EQ(query_key_count(t, "ext"), 1);
    CHECK_EQ(query_key_count(t, "taille"), 0);

    // On efface UNE cle, les autres jetons et les termes restent intacts.
    CHECK_EQ(query_key_clear(t, sizeof(t), "type"), 1);
    CHECK_STR(t, "rapport ext:pdf");
    CHECK_EQ(query_key_clear(t, sizeof(t), "type"), 0);   // deja vide : rien a faire

    // Jetons ADJACENTS : le glissement du texte ne doit pas en sauter un.
    snprintf(t, sizeof(t), "%s", "type:image type:video type:audio");
    CHECK_EQ(query_key_clear(t, sizeof(t), "type"), 1);
    CHECK_STR(t, "");

    // En tete, au milieu, en fin -- un seul espace subsiste entre les voisins.
    snprintf(t, sizeof(t), "%s", "type:image a b");
    query_key_clear(t, sizeof(t), "type"); CHECK_STR(t, "a b");
    snprintf(t, sizeof(t), "%s", "a type:image b");
    query_key_clear(t, sizeof(t), "type"); CHECK_STR(t, "a b");
    snprintf(t, sizeof(t), "%s", "a b type:image");
    query_key_clear(t, sizeof(t), "type"); CHECK_STR(t, "a b");

    // CLE ENTIERE : "type" ne se reconnait pas dans "montype", ni dans un terme sans deux-points.
    snprintf(t, sizeof(t), "%s", "montype:image typex:a type");
    CHECK_EQ(query_key_count(t, "type"), 0);
    CHECK_EQ(query_key_clear(t, sizeof(t), "type"), 0);
    CHECK_STR(t, "montype:image typex:a type");

    // Le geste EXCLUSIF au complet : effacer la cle, puis poser une seule valeur.
    snprintf(t, sizeof(t), "%s", "rapport type:image type:video");
    query_key_clear(t, sizeof(t), "type");
    query_token_toggle(t, sizeof(t), "type", "audio");
    CHECK_STR(t, "rapport type:audio");
    CHECK_EQ(query_key_count(t, "type"), 1);

    CHECK_EQ(query_key_count(NULL, "type"), 0);
    CHECK_EQ(query_key_clear(NULL, 0, "type"), 0);
}

static void test_filter_relation(void) {
    CHECK_EQ(filter_relation("doc",  "doc"),   FILTER_IDENTICAL);
    CHECK_EQ(filter_relation("doc",  "docu"),  FILTER_EXTENSION);
    CHECK_EQ(filter_relation("docu", "doc"),   FILTER_REDUCTION);
    CHECK_EQ(filter_relation("docu", "image"), FILTER_DISJOINT);
    CHECK_EQ(filter_relation("",     "a"),     FILTER_EXTENSION);   // 1re lettre
    CHECK_EQ(filter_relation("a",    ""),      FILTER_REDUCTION);   // tout efface
    // Un mot-cle change de nature en cours de frappe : "tag:Cli" ne laisse rien passer,
    // "tag:Client" elargit. Jamais de raccourci des qu'un ':' ou un '-' est en jeu.
    CHECK_EQ(filter_relation("tag:Cli", "tag:Client"), FILTER_DISJOINT);
    CHECK_EQ(filter_relation("-bro",    "-brou"),      FILTER_DISJOINT);
}

static void test_filter_match(void) {
    CHECK(filter_match("Readme.txt", ""));        // filtre vide : tout passe
    CHECK(filter_match("Readme.txt", "adm"));     // sous-chaine au milieu
    CHECK(filter_match("Readme.txt", "TXT"));     // insensible a la casse
    CHECK(filter_match("Readme.txt", "Readme"));  // au debut
    CHECK(!filter_match("Readme.txt", "xyz"));    // absent
}

// Matcher Unicode (search_match.c) : insensible casse + accents, voie chaude ASCII.
static void test_smatch(void) {
    // ASCII : casse + sous-chaine
    CHECK(smatch("Readme.txt", "readme"));
    CHECK(smatch("Readme.txt", "TXT"));
    CHECK(smatch("abcdef", "cde"));
    CHECK(!smatch("abc", "abd"));
    CHECK(smatch("peu importe", ""));            // requete vide -> tout passe

    // Accents : requete SANS accent trouve le nom accentue, et reciproquement
    CHECK(smatch("Café.txt", "cafe"));
    CHECK(smatch("cafe.txt", "café"));
    CHECK(smatch("CAFÉ", "cafe"));               // casse + accent combines
    CHECK(smatch("naïve", "naive"));
    CHECK(smatch("Élément", "element"));
    CHECK(smatch("Crème brûlée", "creme brulee"));
    CHECK(smatch("Über", "uber"));
    CHECK(smatch("señor", "senor"));
    CHECK(!smatch("café", "cofe"));

    // Ligature NFKD : U+FB01 (ﬁ) -> "fi"
    CHECK(smatch("ﬁle.txt", "file"));

    // Forme repliee attendue
    char f[256];
    smatch_fold("Café", f, sizeof(f));    CHECK_STR(f, "cafe");
    smatch_fold("HELLO", f, sizeof(f));   CHECK_STR(f, "hello");
    smatch_fold("Éà", f, sizeof(f));      CHECK_STR(f, "ea");

    // Aiguille pre-preparee : meme resultat que smatch, replie la requete une seule fois
    SMatchNeedle q; smatch_prepare(&q, "cafe");
    CHECK(smatch_test(&q, "Café au lait"));
    CHECK(!smatch_test(&q, "the bar"));

    // Chemin recherche recursive : repli depuis UTF-16 (smatch_fold_w) + test sur nom pre-replie
    wchar_t wn[] = L"Éléphant";
    char wf[256]; smatch_fold_w(wn, wf, sizeof(wf));   CHECK_STR(wf, "elephant");
    SMatchNeedle q2; smatch_prepare(&q2, "elephant");
    CHECK(smatch_test_folded(&q2, wf));
    CHECK(!smatch_test_folded(&q2, "souris"));

    // Position du match pour le SURLIGNAGE : plage d'OCTETS dans le nom ORIGINAL.
    int lo = -1, hi = -1;
    CHECK(smatch_find_range("Readme.txt", "read", &lo, &hi));   // ASCII : offsets directs
    CHECK_EQ(lo, 0); CHECK_EQ(hi, 4);
    CHECK(smatch_find_range("abcdef", "CDE", &lo, &hi));
    CHECK_EQ(lo, 2); CHECK_EQ(hi, 5);
    CHECK(smatch_find_range("École.txt", "ecole", &lo, &hi));   // E accentue = 2 octets UTF-8
    CHECK_EQ(lo, 0); CHECK_EQ(hi, 6);                           // "École" = 6 octets
    CHECK(smatch_find_range("Crème brûlée", "brulee", &lo, &hi));
    CHECK_EQ(lo, 7); CHECK_EQ(hi, 15);                          // "brûlée" = 8 octets (2 accents)
    CHECK(smatch_find_range("café.txt", "afé", &lo, &hi));      // requete accentuee aussi
    CHECK_EQ(lo, 1); CHECK_EQ(hi, 5);
    CHECK(smatch_find_range("ﬁle.txt", "fil", &lo, &hi));       // ligature : ﬁ (3 octets) -> "fi"
    CHECK_EQ(lo, 0); CHECK_EQ(hi, 4);                           // couvre la ligature + le l
    CHECK(!smatch_find_range("abc", "zz", &lo, &hi));
    CHECK(!smatch_find_range("abc", "", &lo, &hi));             // requete vide -> pas de plage
}

static void test_scroll_to_reveal(void) {
    // viewport 200, lignes de 20 -> 10 lignes visibles
    CHECK_EQ((int)ui_scroll_to_reveal(0,   200, 20, 0),  0);    // deja en haut
    CHECK_EQ((int)ui_scroll_to_reveal(0,   200, 20, 15), 120);  // ligne 15 (320) en bas -> 320-200
    CHECK_EQ((int)ui_scroll_to_reveal(100, 200, 20, 2),  40);   // ligne 2 (40) au-dessus -> remonte
    CHECK_EQ((int)ui_scroll_to_reveal(100, 200, 20, 6),  100);  // ligne 6 (120..140) deja visible
}

static void test_format_count(void) {
    char b[16];
    files_format_count(0, b, sizeof b);        CHECK_STR(b, "0");
    files_format_count(999, b, sizeof b);      CHECK_STR(b, "999");
    files_format_count(1000, b, sizeof b);     CHECK_STR(b, "1.0K");
    files_format_count(1234, b, sizeof b);     CHECK_STR(b, "1.2K");
    files_format_count(6500, b, sizeof b);     CHECK_STR(b, "6.5K");
    files_format_count(29561, b, sizeof b);    CHECK_STR(b, "29K");
    files_format_count(1234567, b, sizeof b);  CHECK_STR(b, "1.2M");
    files_format_count(12000000, b, sizeof b); CHECK_STR(b, "12M");
}

static void test_split_clamp_ratio(void) {
    CHECK_EQ((int)(ui_split_clamp_ratio(0.5f, 0.1f, 0.9f) * 100), 50);  // dans la plage
    CHECK_EQ((int)(ui_split_clamp_ratio(0.0f, 0.1f, 0.9f) * 100), 10);  // sous le mini
    CHECK_EQ((int)(ui_split_clamp_ratio(1.0f, 0.1f, 0.9f) * 100), 90);  // au-dessus du maxi
}

static void test_split_left_width(void) {
    // 1000 de large, separateur 6 -> 994 utiles. Ratio 0.5 -> 497 a gauche.
    CHECK_EQ((int)ui_split_left_width(1000, 6, 0.5f, 120), 497);
    // Ratio 0.0 borne au mini de 120.
    CHECK_EQ((int)ui_split_left_width(1000, 6, 0.0f, 120), 120);
    // Ratio 1.0 borne pour laisser 120 a droite : 994 - 120 = 874.
    CHECK_EQ((int)ui_split_left_width(1000, 6, 1.0f, 120), 874);
}

static void test_drop_zone(void) {
    // Rectangle 200x100 a l'origine, bandes de bord = 30%.
    CHECK_EQ(ui_drop_zone(0, 0, 200, 100, 100, 50, 0.30f), 0);  // centre
    CHECK_EQ(ui_drop_zone(0, 0, 200, 100, 5,   50, 0.30f), 1);  // bord gauche
    CHECK_EQ(ui_drop_zone(0, 0, 200, 100, 195, 50, 0.30f), 2);  // bord droit
    CHECK_EQ(ui_drop_zone(0, 0, 200, 100, 100, 2,  0.30f), 3);  // bord haut
    CHECK_EQ(ui_drop_zone(0, 0, 200, 100, 100, 98, 0.30f), 4);  // bord bas
}

// Primitives de dessin (deplacees dans ui.c) : la Shape emise a les bons champs.
static void test_push_primitives(void) {
    Arena a = arena_create(1 << 16);
    int n = push_rect(&a, 1, 2, 3, 4, 0.5f, 0.6f, 0.7f, 0.8f, 9.0f, 0, 0, 100, 100);
    CHECK_EQ(n, 1);
    Shape *s = (Shape *)a.base;
    CHECK_EQ((int)s->x, 1);  CHECK_EQ((int)s->w, 3);
    CHECK(s->radius_tl == 9.0f && s->radius_br == 9.0f);
    CHECK(s->use_texture == 0);                 // rectangle plein, pas de texture

    push_icon(&a, 5, 6, 16, 0.1f, 0.2f, 0.3f, 0.4f, 0, 0, 50, 50);
    Shape *ic = ((Shape *)a.base) + 1;
    CHECK(ic->use_texture == 2.0f);             // icone : shape texturee
    CHECK(ic->tex_u0 == 0.1f && ic->tex_v1 == 0.4f);
    CHECK_EQ((int)ic->w, 16);
    arena_destroy(&a);
}

// Culling/clamping CPU contre le rect de clip (shape_clip_clamp, ui.c).
static void test_shape_clip_clamp(void) {
    // 1) Entierement DANS le clip : gardee, intacte.
    Shape s = {0};
    s.x = 10; s.y = 10; s.w = 20; s.h = 20;
    s.clip_x = 0; s.clip_y = 0; s.clip_w = 100; s.clip_h = 100;
    s.tex_u0 = 0.0f; s.tex_v0 = 0.0f; s.tex_u1 = 1.0f; s.tex_v1 = 1.0f;
    CHECK_EQ(shape_clip_clamp(&s), 1);
    CHECK(s.x == 10.0f && s.w == 20.0f && s.tex_u0 == 0.0f && s.tex_u1 == 1.0f);

    // 2) Entierement HORS clip (a droite) : jetee.
    s.x = 200;
    CHECK_EQ(shape_clip_clamp(&s), 0);

    // 3) Coupee a GAUCHE de moitie : rect reduit, u0 avance au prorata.
    s.x = -10; s.y = 10; s.w = 20; s.h = 20;
    s.tex_u0 = 0.0f; s.tex_u1 = 1.0f; s.tex_v0 = 0.0f; s.tex_v1 = 1.0f;
    CHECK_EQ(shape_clip_clamp(&s), 1);
    CHECK(s.x == 0.0f && s.w == 10.0f);
    CHECK(s.tex_u0 == 0.5f && s.tex_u1 == 1.0f);    // moitie gauche du texel perdue
    CHECK(s.tex_v0 == 0.0f && s.tex_v1 == 1.0f);    // vertical intact

    // 4) Coupee en BAS : v1 recule au prorata.
    s.x = 10; s.y = 90; s.w = 20; s.h = 20;
    s.tex_u0 = 0.0f; s.tex_u1 = 1.0f; s.tex_v0 = 0.0f; s.tex_v1 = 1.0f;
    CHECK_EQ(shape_clip_clamp(&s), 1);
    CHECK(s.h == 10.0f && s.tex_v1 == 0.5f);

    // 5) Coupee des DEUX cotes (clip plus etroit que la shape) : fenetre UV centrale.
    s.x = -10; s.y = 10; s.w = 40; s.h = 20;       // shape de -10 a 30
    s.clip_x = 0; s.clip_w = 20;                   // clip de 0 a 20
    s.tex_u0 = 0.0f; s.tex_u1 = 1.0f; s.tex_v0 = 0.0f; s.tex_v1 = 1.0f;
    CHECK_EQ(shape_clip_clamp(&s), 1);
    CHECK(s.x == 0.0f && s.w == 20.0f);
    CHECK(s.tex_u0 == 0.25f && s.tex_u1 == 0.75f); // garde le milieu de la texture

    // 6) Coins ARRONDIS : jamais reduite (le SDF a besoin du rect original)...
    s.x = -10; s.y = 10; s.w = 40; s.h = 20;
    s.radius_tl = 4.0f;
    CHECK_EQ(shape_clip_clamp(&s), 1);
    CHECK(s.x == -10.0f && s.w == 40.0f);          // intacte
    // ...mais culling quand meme si entierement hors clip.
    s.x = 500;
    CHECK_EQ(shape_clip_clamp(&s), 0);

    // 7) Les emetteurs ne poussent RIEN pour une shape hors clip (l'arene ne bouge pas).
    Arena a = arena_create(1 << 16);
    size_t before = a.pos;
    int n = push_rect(&a, 500, 500, 10, 10, 1, 1, 1, 1, 0.0f, 0, 0, 100, 100);
    CHECK_EQ(n, 0);
    CHECK(a.pos == before);
    arena_destroy(&a);
}

static void test_utf8_decode(void) {
    const char *p;
    unsigned char s1[] = { 'A', 0 };
    p = (const char *)s1; CHECK_EQ(utf8_decode(&p), 0x41u);   CHECK_EQ((int)(p - (const char *)s1), 1);

    unsigned char s2[] = { 0xC3, 0xA9, 0 };                   // 'e' accent aigu (U+00E9)
    p = (const char *)s2; CHECK_EQ(utf8_decode(&p), 0xE9u);   CHECK_EQ((int)(p - (const char *)s2), 2);

    unsigned char s3[] = { 0xE2, 0x82, 0xAC, 0 };             // signe euro (U+20AC)
    p = (const char *)s3; CHECK_EQ(utf8_decode(&p), 0x20ACu); CHECK_EQ((int)(p - (const char *)s3), 3);

    unsigned char s4[] = { 0xF0, 0x9F, 0x98, 0x80, 0 };       // emoji (U+1F600)
    p = (const char *)s4; CHECK_EQ(utf8_decode(&p), 0x1F600u); CHECK_EQ((int)(p - (const char *)s4), 4);

    unsigned char s5[] = { 0xC3, 'x', 0 };   // sequence invalide -> remplacement, avance de 1
    p = (const char *)s5; CHECK_EQ(utf8_decode(&p), 0xFFFDu); CHECK_EQ((int)(p - (const char *)s5), 1);
}

static void test_fileops_pathlist(void) {
    const char *paths[2] = { "C:\\a.txt", "C:\\dir\\sous\\b.txt" };

    wchar_t buf[64];
    int n = fileops_make_pathlist(paths, 2, buf, 64);
    CHECK(n > 0);

    // Format attendu : "C:\a.txt\0C:\dir\sous\b.txt\0\0"
    CHECK(wcscmp(buf, L"C:\\a.txt") == 0);
    const wchar_t *second = buf + wcslen(buf) + 1;
    CHECK(wcscmp(second, L"C:\\dir\\sous\\b.txt") == 0);
    const wchar_t *after = second + wcslen(second) + 1;
    CHECK_EQ(*after, 0);   // double-null terminal

    // Tampon trop petit -> echec (retourne 0).
    CHECK_EQ(fileops_make_pathlist(paths, 2, buf, 5), 0);
}

// Largeur fictive : un caractere = 1 (les tests ne chargent pas de police).
static float wrap_measure_chars(void *ud, const char *s, int n) {
    (void)ud;
    int k = 0;
    for (int i = 0; i < n; i = utf8_next(s, i)) k++;
    return (float)k;
}

static void test_utf8_wrap2(void) {
    int nx = -1;
    // Tout tient : une seule ligne.
    CHECK_EQ(utf8_wrap2("court", 10.0f, wrap_measure_chars, NULL, &nx), 5);
    CHECK_EQ(nx, 5);
    // Sur l'espace, qui disparait : "rapport annuel" -> "rapport" / "annuel".
    CHECK_EQ(utf8_wrap2("rapport annuel", 10.0f, wrap_measure_chars, NULL, &nx), 7);
    CHECK_EQ(nx, 8);
    // Apres un souligne ou un tiret.
    CHECK_EQ(utf8_wrap2("photo_vacances_2024", 12.0f, wrap_measure_chars, NULL, &nx), 6);
    CHECK_EQ(nx, 6);
    CHECK_EQ(utf8_wrap2("notes-reunion", 8.0f, wrap_measure_chars, NULL, &nx), 6);
    // Pas de coupure propre : au dernier caractere qui tient.
    CHECK_EQ(utf8_wrap2("abcdefghijkl", 5.0f, wrap_measure_chars, NULL, &nx), 5);
    CHECK_EQ(nx, 5);
    // Coupure trop tot (1re ligne d'un seul caractere sur 9) : au caractere plutot.
    CHECK_EQ(utf8_wrap2("a bcdefghijkl", 9.0f, wrap_measure_chars, NULL, &nx), 9);
    // UTF-8 : jamais au milieu d'un caractere ("é" = 2 octets).
    CHECK_EQ(utf8_wrap2("\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9", 2.0f, wrap_measure_chars, NULL, &nx), 4);
    // Rien ne tient : au moins un caractere par ligne.
    CHECK_EQ(utf8_wrap2("xyz", 0.5f, wrap_measure_chars, NULL, &nx), 1);
}

static void test_utf8_edit(void) {
    char buf[32];

    // Insertion au curseur (offset d'octet).
    buf[0] = 0;
    int c = 0;
    c = utf8_insert_cp(buf, sizeof(buf), c, 'a');   // "a",  c=1
    c = utf8_insert_cp(buf, sizeof(buf), c, 'c');   // "ac", c=2
    c = utf8_insert_cp(buf, sizeof(buf), 1, 'b');   // insere 'b' en 1 -> "abc"
    CHECK_STR(buf, "abc");
    CHECK_EQ(c, 2);

    // Insertion multi-octets au milieu : "ae" -> "aée".
    snprintf(buf, sizeof(buf), "ae");
    int r = utf8_insert_cp(buf, sizeof(buf), 1, 0xE9);   // 'e' accent aigu (2 octets)
    CHECK_EQ((unsigned char)buf[1], 0xC3);
    CHECK_EQ((unsigned char)buf[2], 0xA9);
    CHECK_EQ(buf[3], 'e');
    CHECK_EQ(r, 3);                                  // 1 + 2 octets

    // Insertion d'un caractere ASTRAL (hors BMP) : emoji U+1F600 -> 4 octets UTF-8.
    buf[0] = 0;
    int ec = utf8_insert_cp(buf, sizeof(buf), 0, 0x1F600);
    CHECK_EQ(ec, 4);
    CHECK_EQ((unsigned char)buf[0], 0xF0);
    CHECK_EQ((unsigned char)buf[1], 0x9F);
    CHECK_EQ((unsigned char)buf[2], 0x98);
    CHECK_EQ((unsigned char)buf[3], 0x80);
    { const char *p = buf; CHECK_EQ(utf8_decode(&p), 0x1F600u); }   // round-trip
    snprintf(buf, sizeof(buf), "aée");   // restaure l'etat attendu par les verifications prev/next suivantes

    // prev / next sautent les caracteres entiers. buf="aée": 'a'(0) e(1..2) 'e'(3), len=4.
    CHECK_EQ(utf8_next(buf, 0), 1);
    CHECK_EQ(utf8_next(buf, 1), 3);                  // saute les 2 octets de 'e' accentue
    CHECK_EQ(utf8_next(buf, 4), 4);                  // deja a la fin
    CHECK_EQ(utf8_prev(buf, 3), 1);
    CHECK_EQ(utf8_prev(buf, 1), 0);
    CHECK_EQ(utf8_prev(buf, 0), 0);                  // deja au debut

    // Retour arriere : supprime le caractere AVANT pos.
    snprintf(buf, sizeof(buf), "aée");
    int nc = utf8_delete_before(buf, 3);            // supprime 'e' accentue -> "ae"
    CHECK_STR(buf, "ae");
    CHECK_EQ(nc, 1);
    CHECK_EQ(utf8_delete_before(buf, 0), 0);        // au debut : sans effet

    // Suppr : supprime le caractere A pos.
    snprintf(buf, sizeof(buf), "aée");
    utf8_delete_at(buf, 1);                          // supprime 'e' accentue -> "ae"
    CHECK_STR(buf, "ae");
    utf8_delete_at(buf, 2);                          // pos = fin -> sans effet
    CHECK_STR(buf, "ae");

    // Debordement : insertion refusee, curseur inchange.
    char small[3] = "a";                            // place pour 1 octet de plus + '\0'
    int sc = utf8_insert_cp(small, sizeof(small), 1, 0x20AC);   // euro = 3 octets
    CHECK_STR(small, "a");
    CHECK_EQ(sc, 1);

    // Suppression de plage (selection).
    snprintf(buf, sizeof(buf), "abcdef");
    utf8_delete_range(buf, 1, 4);                    // retire "bcd" -> "aef"
    CHECK_STR(buf, "aef");
    utf8_delete_range(buf, 2, 2);                    // plage vide -> sans effet
    CHECK_STR(buf, "aef");
    snprintf(buf, sizeof(buf), "aéb");                              // a(0) e-accent(1,2) b(3)
    utf8_delete_range(buf, 1, 3);                    // retire le caractere accentue -> "ab"
    CHECK_STR(buf, "ab");
}

static void test_fileops_new_name(void) {
    char b[64];
    fileops_new_name(b, sizeof(b), "Nouveau dossier", "", 1);
    CHECK_STR(b, "Nouveau dossier");
    fileops_new_name(b, sizeof(b), "Nouveau dossier", "", 2);
    CHECK_STR(b, "Nouveau dossier (2)");
    fileops_new_name(b, sizeof(b), "Nouveau fichier", ".txt", 1);
    CHECK_STR(b, "Nouveau fichier.txt");
    fileops_new_name(b, sizeof(b), "Nouveau fichier", ".txt", 3);
    CHECK_STR(b, "Nouveau fichier (3).txt");
}

static void test_fileops_copy_name(void) {
    char b[128];
    Lang saved = i18n_get_lang();
    // Le suffixe suit la langue, comme celui de l'Explorateur.
    i18n_set_lang(LANG_EN);
    fileops_copy_name(b, sizeof(b), "a.txt", 1);            CHECK_STR(b, "a - Copy.txt");
    fileops_copy_name(b, sizeof(b), "a - Copy.txt", 2);     CHECK_STR(b, "a - Copy (2).txt");
    fileops_shortcut_name(b, sizeof(b), "a.txt", 1);        CHECK_STR(b, "a.txt - Shortcut.lnk");
    fileops_shortcut_name(b, sizeof(b), "a.txt", 3);        CHECK_STR(b, "a.txt - Shortcut (3).lnk");
    fileops_shortcut_name(b, sizeof(b), "C:", 1);           CHECK_STR(b, "C - Shortcut.lnk");   // racine : pas de ':'
    i18n_set_lang(LANG_FR);
    fileops_shortcut_name(b, sizeof(b), "dossier", 1);      CHECK_STR(b, "dossier - Raccourci.lnk");
    // Premier niveau de copie.
    fileops_copy_name(b, sizeof(b), "a.txt", 1);            CHECK_STR(b, "a - Copie.txt");
    fileops_copy_name(b, sizeof(b), "a.txt", 2);            CHECK_STR(b, "a - Copie (2).txt");
    // Copier une copie : on indexe au lieu d'empiler les "- Copie".
    fileops_copy_name(b, sizeof(b), "a - Copie.txt", 1);    CHECK_STR(b, "a - Copie.txt");
    fileops_copy_name(b, sizeof(b), "a - Copie.txt", 2);    CHECK_STR(b, "a - Copie (2).txt");
    fileops_copy_name(b, sizeof(b), "a - Copie (2).txt", 3);CHECK_STR(b, "a - Copie (3).txt");
    // Sans extension (dossier).
    fileops_copy_name(b, sizeof(b), "dossier", 1);          CHECK_STR(b, "dossier - Copie");
    // Un index qui n'est PAS une copie est conserve dans la base.
    fileops_copy_name(b, sizeof(b), "report (2).txt", 1);   CHECK_STR(b, "report (2) - Copie.txt");
    i18n_set_lang(saved);
}

// --- i18n ---

// --- ctxlayout : disposition du menu d'un element (barre d'icones, menu, "Plus") ---
// Ce qui ne doit jamais arriver : une entree en double ou perdue, un separateur ou un sous-menu
// dans la barre, un separateur en tete, en queue ou double a l'affichage.
#include "ctxlayout.h"
static int ctxl_count(const CtxLayout *L, int e) {
    int c = 0;
    for (int z = 0; z < CZ_COUNT; z++) for (int i = 0; i < L->n[z]; i++) c += (L->slot[z][i] == e);
    return c;
}
static void test_ctxlayout(void) {
    CtxLayout L, D;
    ctxl_default(&D);
    // Defaut : les actions de tous les jours en icones, chaque entree une fois.
    CHECK(D.n[CZ_STRIP] == 5 && D.slot[CZ_STRIP][0] == CE_CUT && D.slot[CZ_STRIP][4] == CE_DELETE);
    CHECK(D.n[CZ_MORE] == 0 && D.hidden == 0 && D.nshell == 0);
    for (int e = 0; e < CE_COUNT; e++) CHECK(ctxl_count(&D, e) == 1);
    // Cles stables, aller-retour.
    for (int e = 0; e < CE_COUNT; e++) CHECK(ctxl_from_key(ctxl_key(e)) == e);
    CHECK(ctxl_from_key("-") == CE_SEP && ctxl_from_key("nope") < CE_SEP && ctxl_from_key(NULL) < CE_SEP);
    CHECK(!ctxl_strip_ok(CE_COLOR) && !ctxl_strip_ok(CE_TAGS) && !ctxl_strip_ok(CE_SHELL) && ctxl_strip_ok(CE_OPEN));
    CHECK(!ctxl_strip_ok(CE_OPENWITH));
    // "Ouvrir avec" suit "Ouvrir", comme dans l'Explorateur ; une disposition enregistree avant
    // qu'il existe le recoit au meme endroit, meme apres des changements de l'utilisateur.
    CHECK(D.slot[CZ_MENU][0] == CE_OPEN && D.slot[CZ_MENU][1] == CE_OPENWITH);
    {
        CtxLayout O = D;
        int oz, oi;
        CHECK(ctxl_find(&O, CE_OPENWITH, &oz, &oi));
        memmove(&O.slot[oz][oi], &O.slot[oz][oi + 1], (size_t)(O.n[oz] - oi - 1));
        O.n[oz]--;
        CHECK(ctxl_move(&O, CZ_MENU, 0, CZ_MORE, 0));      // Ouvrir range dans "Plus"
        ctxl_normalize(&O);
        CHECK(O.n[CZ_MORE] == 2 && O.slot[CZ_MORE][0] == CE_OPEN && O.slot[CZ_MORE][1] == CE_OPENWITH);
    }
    CHECK(ctxl_label_eq("Ouvrir &avec", "ouvrir avec") && !ctxl_label_eq("Ouvrir avec", "Ouvrir avec..."));

    // Reparation : doublons, valeurs hors bornes, separateur et sous-menu dans la barre,
    // entrees manquantes (une version plus recente en aurait ajoute).
    memset(&L, 0, sizeof(L));
    L.slot[CZ_STRIP][L.n[CZ_STRIP]++] = CE_SEP;
    L.slot[CZ_STRIP][L.n[CZ_STRIP]++] = CE_COPY;
    L.slot[CZ_STRIP][L.n[CZ_STRIP]++] = CE_COLOR;
    L.slot[CZ_MENU][L.n[CZ_MENU]++] = CE_COPY;
    L.slot[CZ_MENU][L.n[CZ_MENU]++] = 99;
    L.slot[CZ_MENU][L.n[CZ_MENU]++] = CE_ZIP;
    L.slot[CZ_MENU][L.n[CZ_MENU]++] = CE_SEP;
    L.slot[CZ_MORE][L.n[CZ_MORE]++] = CE_PROPERTIES;
    ctxl_normalize(&L);
    for (int e = 0; e < CE_COUNT; e++) CHECK(ctxl_count(&L, e) == 1);
    for (int i = 0; i < L.n[CZ_STRIP]; i++) CHECK(ctxl_strip_ok(L.slot[CZ_STRIP][i]));
    int z, i, z2, i2;
    CHECK(ctxl_find(&L, CE_COPY, &z, &i) && z == CZ_STRIP);   // la copie gardee est la premiere rencontree
    CHECK(ctxl_find(&L, CE_CUT, &z2, &i2) && z2 == CZ_STRIP && i2 == i - 1);   // Couper revient juste avant
    CHECK(ctxl_find(&L, CE_COLOR, &z, &i) && z == CZ_MENU);
    CHECK(ctxl_find(&L, CE_PROPERTIES, &z, &i) && z == CZ_MORE);   // un choix de l'utilisateur reste
    // TGZ manquait : il revient juste apres ZIP, comme dans la disposition par defaut.
    CHECK(ctxl_find(&L, CE_ZIP, &z, &i) && ctxl_find(&L, CE_TGZ, &z2, &i2) && z2 == z && i2 == i + 1);

    // Deplacements : la barre refuse separateurs et sous-menus ; le rang vise compte avant retrait.
    L = D;
    CHECK(ctxl_find(&L, CE_COLOR, &z, &i) && !ctxl_move(&L, z, i, CZ_STRIP, 0));
    CHECK(ctxl_find(&L, CE_SHELL, &z, &i) && !ctxl_move(&L, z, i, CZ_STRIP, 0));
    CHECK(L.slot[CZ_MENU][3] == CE_SEP && !ctxl_move(&L, CZ_MENU, 3, CZ_STRIP, 0));
    CHECK(!ctxl_insert_sep(&L, CZ_STRIP, 0) && ctxl_insert_sep(&L, CZ_MORE, 0) && L.n[CZ_MORE] == 1);
    ctxl_remove_at(&L, CZ_MORE, 0);
    CHECK(L.n[CZ_MORE] == 0);
    ctxl_remove_at(&L, CZ_STRIP, 0);                       // une entree ne se supprime pas
    CHECK(L.n[CZ_STRIP] == 5);
    CHECK(ctxl_move(&L, CZ_STRIP, 0, CZ_STRIP, 3));        // Couper glisse avant Renommer
    CHECK(L.slot[CZ_STRIP][0] == CE_COPY && L.slot[CZ_STRIP][2] == CE_CUT && L.slot[CZ_STRIP][3] == CE_RENAME);
    CHECK(ctxl_move(&L, CZ_STRIP, 2, CZ_MORE, 0) && L.n[CZ_MORE] == 1 && L.slot[CZ_MORE][0] == CE_CUT);
    // Revenir dans une zone : apres l'entree qui la precede dans l'ordre naturel.
    L = D;
    CHECK(ctxl_insert_pos(&L, CE_CUT, CZ_MENU) == 2);      // juste apres Ouvrir avec
    CHECK(ctxl_insert_pos(&L, CE_OPEN, CZ_STRIP) == 0);    // rien avant Ouvrir : en tete
    CHECK(ctxl_insert_pos(&L, CE_PROPERTIES, CZ_STRIP) == 5);

    // Affichage : entrees absentes ou masquees sautent, separateurs jamais en tete/queue/double.
    unsigned char pr[CE_COUNT];
    signed char out[CTXL_SLOTS];
    memset(pr, 0, sizeof(pr));
    pr[CE_OPEN] = pr[CE_COPYPATH] = pr[CE_PROPERTIES] = 1;
    L = D;
    int n = ctxl_resolve(&L, CZ_MENU, pr, out, CTXL_SLOTS);
    CHECK(n == 5 && out[0] == CE_OPEN && out[1] == CE_SEP && out[2] == CE_COPYPATH && out[3] == CE_SEP &&
          out[4] == CE_PROPERTIES);
    ctxl_set_hidden(&L, CE_OPEN, 1);
    n = ctxl_resolve(&L, CZ_MENU, pr, out, CTXL_SLOTS);
    CHECK(n == 3 && out[0] == CE_COPYPATH && out[2] == CE_PROPERTIES);
    ctxl_set_hidden(&L, CE_PROPERTIES, 1);
    n = ctxl_resolve(&L, CZ_MENU, pr, out, CTXL_SLOTS);
    CHECK(n == 1 && out[0] == CE_COPYPATH);
    CHECK(ctxl_hidden(&L, CE_OPEN) && !ctxl_hidden(&L, CE_CUT));
    ctxl_set_hidden(&L, CE_OPEN, 0);
    CHECK(!ctxl_hidden(&L, CE_OPEN) && !ctxl_equal(&L, &D));
    ctxl_set_hidden(&L, CE_PROPERTIES, 0);
    CHECK(ctxl_equal(&L, &D));
    CHECK(ctxl_resolve(&L, CZ_MORE, pr, out, CTXL_SLOTS) == 0);

    // Entrees de Windows : par libelle, sans casse ni '&', une seule fois.
    ctxl_shell_set_hidden(&L, "Ouvrir avec &Code", 1);
    ctxl_shell_set_hidden(&L, "ouvrir avec code", 1);
    CHECK(L.nshell == 1 && ctxl_shell_hidden(&L, "OUVRIR AVEC CODE") && !ctxl_shell_hidden(&L, "Partager"));
    ctxl_shell_set_hidden(&L, "Ouvrir avec Code", 0);
    CHECK(L.nshell == 0 && !ctxl_shell_hidden(&L, "Ouvrir avec Code") && !ctxl_shell_hidden(&L, ""));
}

// --- viewsite : la vue transmise a l'application qui ouvre un fichier ---
// Ce que le lanceur de Windows lit (mesure par sonde) : la vue via SID_SFolderView, l'element
// selectionne, le dossier (IPersistIDList), le tri et les colonnes. Un mauvais tri ici, et la
// visionneuse passerait aux voisins dans un autre ordre que celui de l'ecran.
#include "viewsite.h"
#include <shlobj.h>
#include <shobjidl.h>
static void test_viewsite(void) {
    static const GUID SID_FV = { 0xcde725b0, 0xccc9, 0x4519, { 0x91, 0x7e, 0x32, 0x5d, 0x72, 0xfa, 0xb4, 0xce } };
    static const IID IID_FV2 = { 0x1af3a467, 0x214f, 0x4298, { 0x90, 0x8e, 0x06, 0xb0, 0x3e, 0x0b, 0x39, 0xf9 } };
    static const IID IID_PIDL = { 0x1079acfc, 0x29bd, 0x11d3, { 0x8e, 0x0d, 0x00, 0xc0, 0x4f, 0x68, 0x37, 0xd5 } };
    static const IID IID_CM = { 0xd8ec27bb, 0x3f3b, 0x4042, { 0xb1, 0x0a, 0x4a, 0xcf, 0xd9, 0x24, 0xd4, 0x53 } };
    HRESULT co = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);

    CHECK(viewsite_create(L"", 0, 0) == NULL);
    CHECK(viewsite_create(NULL, 0, 0) == NULL);

    wchar_t exe[MAX_PATH], dir[MAX_PATH];
    CHECK(GetModuleFileNameW(NULL, exe, MAX_PATH) > 0);
    wcscpy_s(dir, MAX_PATH, exe);
    *wcsrchr(dir, L'\\') = 0;

    IServiceProvider *sp = (IServiceProvider *)viewsite_create(exe, 2 /* SORT_DATE */, 1);
    CHECK(sp != NULL);
    if (!sp) { if (SUCCEEDED(co)) CoUninitialize(); return; }

    IFolderView2 *fv = NULL;
    CHECK(sp->lpVtbl->QueryService(sp, &SID_FV, &IID_FV2, (void **)&fv) == S_OK && fv);
    void *none = (void *)1;
    CHECK(sp->lpVtbl->QueryService(sp, &IID_IUnknown, &IID_FV2, &none) == E_NOINTERFACE && none == NULL);
    if (fv) {
        int n = 0, sel = -1;
        SORTCOLUMN sc;
        CHECK(fv->lpVtbl->GetSortColumnCount(fv, &n) == S_OK && n == 1);
        CHECK(fv->lpVtbl->GetSortColumns(fv, &sc, 1) == S_OK);
        CHECK(sc.propkey.pid == 14 && sc.direction == SORT_DESCENDING);   // date de modification
        CHECK(fv->lpVtbl->GetSelectedItem(fv, 0, &sel) == S_OK && sel == 0);
        CHECK(fv->lpVtbl->GetSelectedItem(fv, 1, &sel) == S_FALSE);

        IPersistIDList *pl = NULL;
        CHECK(fv->lpVtbl->QueryInterface(fv, &IID_PIDL, (void **)&pl) == S_OK && pl);
        if (pl) {
            PIDLIST_ABSOLUTE p = NULL;
            wchar_t got[MAX_PATH] = L"";
            CHECK(pl->lpVtbl->GetIDList(pl, &p) == S_OK && p);
            if (p) { SHGetPathFromIDListW(p, got); CoTaskMemFree(p); }
            CHECK(_wcsicmp(got, dir) == 0);                                   // le dossier du fichier
            pl->lpVtbl->Release(pl);
        }
        IColumnManager *cm = NULL;
        CHECK(fv->lpVtbl->QueryInterface(fv, &IID_CM, (void **)&cm) == S_OK && cm);
        if (cm) {
            UINT c = 0;
            PROPERTYKEY k[2];
            CHECK(cm->lpVtbl->GetColumnCount(cm, CM_ENUM_VISIBLE, &c) == S_OK && c == 2);   // nom + tri
            CHECK(cm->lpVtbl->GetColumns(cm, CM_ENUM_VISIBLE, k, 2) == S_OK && k[0].pid == 10 && k[1].pid == 14);
            cm->lpVtbl->Release(cm);
        }
        IUnknown *u1 = NULL, *u2 = NULL;                                      // une seule identite COM
        fv->lpVtbl->QueryInterface(fv, &IID_IUnknown, (void **)&u1);
        sp->lpVtbl->QueryInterface(sp, &IID_IUnknown, (void **)&u2);
        CHECK(u1 && u1 == u2);
        if (u1) u1->lpVtbl->Release(u1);
        if (u2) u2->lpVtbl->Release(u2);
        fv->lpVtbl->Release(fv);
    }
    viewsite_release(sp);

    // Tri par nom : une seule colonne visible.
    sp = (IServiceProvider *)viewsite_create(exe, 0, 0);
    CHECK(sp != NULL);
    if (sp) {
        IColumnManager *cm = NULL;
        UINT c = 0;
        if (sp->lpVtbl->QueryService(sp, &SID_FV, &IID_CM, (void **)&cm) == S_OK && cm) {
            CHECK(cm->lpVtbl->GetColumnCount(cm, CM_ENUM_VISIBLE, &c) == S_OK && c == 1);
            cm->lpVtbl->Release(cm);
        } else CHECK(0);
        viewsite_release(sp);
    }
    if (SUCCEEDED(co)) CoUninitialize();
}

// --- tgadec : images TGA (textures de jeu) ---
// En-tete de 18 octets ; `desc` porte les bits d'alpha et l'origine (0x20 = haut, 0x10 = droite).
static size_t tga_hdr(unsigned char *b, int type, int w, int h, int bpp, int desc,
                      int cmtype, int cmlen, int cmbits) {
    memset(b, 0, 18);
    b[1] = (unsigned char)cmtype; b[2] = (unsigned char)type;
    b[5] = (unsigned char)(cmlen & 255); b[6] = (unsigned char)(cmlen >> 8); b[7] = (unsigned char)cmbits;
    b[12] = (unsigned char)(w & 255); b[13] = (unsigned char)(w >> 8);
    b[14] = (unsigned char)(h & 255); b[15] = (unsigned char)(h >> 8);
    b[16] = (unsigned char)bpp; b[17] = (unsigned char)desc;
    return 18;
}
// Pixel (x,y) de la sortie (haut-gauche = 0,0) == B,G,R,A ?
static int tga_px(const unsigned char *o, int w, int x, int y, int b, int g, int r, int a) {
    const unsigned char *p = o + ((size_t)y * w + x) * 4;
    return p[0] == b && p[1] == g && p[2] == r && p[3] == a;
}

// --- StrList : liste de chaines a liberation groupee (core/strlist.c) ---
static void test_strlist(void) {
    StrList l = {0};
    CHECK(strlist_add(&l, "C:\\un"));
    CHECK(strlist_add(&l, NULL));                    // NULL garde tel quel
    CHECK(strlist_add(&l, ""));
    CHECK(strlist_add_n(&l, "abcdef", 3));
    CHECK_EQ(l.n, 4);
    CHECK_STR(l.v[0], "C:\\un");
    CHECK(l.v[1] == NULL);
    CHECK_STR(l.v[2], "");
    CHECK_STR(l.v[3], "abc");
    // UTF-16 -> UTF-8 : accent, caractere hors BMP (paire), moitie de paire isolee -> U+FFFD.
    const wchar_t w1[] = { L'\x00E9', L't', L'\x00E9', 0 };
    const wchar_t w2[] = { 0xD83D, 0xDE00, L'!', 0 };
    const wchar_t w3[] = { L'a', 0xD800, L'b', 0 };
    CHECK(strlist_add_w(&l, w1));
    CHECK(strlist_add_w(&l, w2));
    CHECK(strlist_add_w(&l, w3));
    CHECK_STR(l.v[4], "\xC3\xA9t\xC3\xA9");
    CHECK_STR(l.v[5], "\xF0\x9F\x98\x80!");
    CHECK_STR(l.v[6], "a\xEF\xBF\xBD" "b");
    // Une chaine plus longue qu'un bloc, puis des milliers de petites : rien ne se recouvre.
    static char big[40000];
    memset(big, 'x', sizeof(big) - 1); big[sizeof(big) - 1] = 0;
    CHECK(strlist_add(&l, big));
    char tmp[32];
    int added = 1;
    for (int i = 0; i < 5000; i++) { snprintf(tmp, sizeof(tmp), "chemin-%d", i); added &= strlist_add(&l, tmp); }
    CHECK(added);
    CHECK_EQ(l.n, 7 + 1 + 5000);
    CHECK(strlen(l.v[7]) == sizeof(big) - 1 && l.v[7][0] == 'x');
    int bad = 0;
    for (int i = 0; i < 5000; i++) { snprintf(tmp, sizeof(tmp), "chemin-%d", i); if (strcmp(l.v[8 + i], tmp) != 0) bad++; }
    CHECK_EQ(bad, 0);
    CHECK_STR(l.v[0], "C:\\un");                     // les premieres n'ont pas bouge
    // Transmission : la possession passe, la source est vide.
    StrList m = strlist_take(&l);
    CHECK_EQ(l.n, 0); CHECK(l.v == NULL && l.blk == NULL);
    CHECK_EQ(m.n, 5008);
    strlist_free(&m);
    CHECK_EQ(m.n, 0); CHECK(m.v == NULL && m.blk == NULL);
    // Reutilisable apres liberation.
    CHECK(strlist_add(&m, "encore"));
    CHECK_STR(m.v[0], "encore");
    // Un lot entier.
    const char *lot[3] = { "a", NULL, "c" };
    CHECK(strlist_add_all(&m, lot, 3));
    CHECK_EQ(m.n, 4);
    CHECK_STR(m.v[1], "a"); CHECK(m.v[2] == NULL); CHECK_STR(m.v[3], "c");
    strlist_free(&m);
}

static void test_tga_decode(void) {
    unsigned char b[256]; size_t n; int w = 0, h = 0; unsigned char *o;

    // 24 bits, origine en BAS a gauche (defaut) : la 1re ligne du fichier est celle du bas.
    n = tga_hdr(b, 2, 2, 2, 24, 0, 0, 0, 0);
    { const unsigned char px[] = { 1,2,3, 4,5,6,  7,8,9, 10,11,12 }; memcpy(b + n, px, sizeof(px)); n += sizeof(px); }
    o = tga_decode(b, n, &w, &h);
    CHECK(o != NULL);
    if (o) {
        CHECK_EQ(w, 2); CHECK_EQ(h, 2);
        CHECK(tga_px(o, 2, 0, 1, 1, 2, 3, 255));     // 1re ligne du fichier -> en bas
        CHECK(tga_px(o, 2, 1, 0, 10, 11, 12, 255));  // derniere -> en haut
        free(o);
    }
    // Tronque d'un octet : refuse.
    CHECK(tga_decode(b, n - 1, &w, &h) == NULL);

    // 32 bits, origine en HAUT a DROITE : alpha garde, colonnes inversees.
    n = tga_hdr(b, 2, 2, 1, 32, 0x08 | 0x20 | 0x10, 0, 0, 0);
    { const unsigned char px[] = { 1,2,3,40,  5,6,7,80 }; memcpy(b + n, px, sizeof(px)); n += sizeof(px); }
    o = tga_decode(b, n, &w, &h);
    CHECK(o != NULL);
    if (o) { CHECK(tga_px(o, 2, 1, 0, 1, 2, 3, 40)); CHECK(tga_px(o, 2, 0, 0, 5, 6, 7, 80)); free(o); }

    // Alpha nul partout (ecrivain qui laisse le canal a 0) : l'image ressort OPAQUE.
    n = tga_hdr(b, 2, 1, 1, 32, 0x20, 0, 0, 0);
    { const unsigned char px[] = { 9,9,9,0 }; memcpy(b + n, px, sizeof(px)); n += sizeof(px); }
    o = tga_decode(b, n, &w, &h);
    CHECK(o != NULL);
    if (o) { CHECK(tga_px(o, 1, 0, 0, 9, 9, 9, 255)); free(o); }

    // RLE 32 bits, 3x2, haut-gauche : un paquet REPETE qui deborde sur la ligne suivante, puis
    // un paquet BRUT -- les paquets ne s'arretent pas aux fins de ligne.
    n = tga_hdr(b, 10, 3, 2, 32, 0x28, 0, 0, 0);
    { const unsigned char px[] = { 0x80 | 3, 10,20,30,255,
                                   0x00 | 1, 1,2,3,255, 4,5,6,128 };
      memcpy(b + n, px, sizeof(px)); n += sizeof(px); }
    o = tga_decode(b, n, &w, &h);
    CHECK(o != NULL);
    if (o) {
        CHECK(tga_px(o, 3, 0, 0, 10, 20, 30, 255));
        CHECK(tga_px(o, 3, 0, 1, 10, 20, 30, 255));   // 4e pixel du paquet repete
        CHECK(tga_px(o, 3, 1, 1, 1, 2, 3, 255));
        CHECK(tga_px(o, 3, 2, 1, 4, 5, 6, 128));
        free(o);
    }
    CHECK(tga_decode(b, n - 4, &w, &h) == NULL);       // paquet brut coupe

    // Palette : index 8 bits, palette de 2 couleurs 24 bits, premier index = 0.
    n = tga_hdr(b, 1, 2, 1, 8, 0x20, 1, 2, 24);
    { const unsigned char px[] = { 50,60,70, 80,90,100,  1, 0 }; memcpy(b + n, px, sizeof(px)); n += sizeof(px); }
    o = tga_decode(b, n, &w, &h);
    CHECK(o != NULL);
    if (o) { CHECK(tga_px(o, 2, 0, 0, 80, 90, 100, 255)); CHECK(tga_px(o, 2, 1, 0, 50, 60, 70, 255)); free(o); }

    // Niveaux de gris 8 bits.
    n = tga_hdr(b, 3, 1, 1, 8, 0x20, 0, 0, 0);
    b[n++] = 77;
    o = tga_decode(b, n, &w, &h);
    CHECK(o != NULL);
    if (o) { CHECK(tga_px(o, 1, 0, 0, 77, 77, 77, 255)); free(o); }

    // 16 bits 1-5-5-5 avec 1 bit d'alpha : rouge pur opaque, puis bleu pur transparent.
    n = tga_hdr(b, 2, 2, 1, 16, 0x21, 0, 0, 0);
    { const unsigned char px[] = { 0x00, 0xFC,  0x1F, 0x00 }; memcpy(b + n, px, sizeof(px)); n += sizeof(px); }
    o = tga_decode(b, n, &w, &h);
    CHECK(o != NULL);
    if (o) { CHECK(tga_px(o, 2, 0, 0, 0, 0, 255, 255)); CHECK(tga_px(o, 2, 1, 0, 255, 0, 0, 0)); free(o); }

    // Refus : type inconnu, profondeur incoherente, dimensions nulles ou demesurees.
    n = tga_hdr(b, 4, 1, 1, 24, 0, 0, 0, 0);  b[n++] = 0; b[n++] = 0; b[n++] = 0;
    CHECK(tga_decode(b, n, &w, &h) == NULL);
    n = tga_hdr(b, 2, 1, 1, 12, 0, 0, 0, 0);
    CHECK(tga_decode(b, n + 3, &w, &h) == NULL);
    n = tga_hdr(b, 2, 0, 1, 24, 0, 0, 0, 0);
    CHECK(tga_decode(b, n, &w, &h) == NULL);
    n = tga_hdr(b, 10, 65535, 65535, 32, 0, 0, 0, 0);   // 4 Gpx annonces
    CHECK(tga_decode(b, n, &w, &h) == NULL);
    CHECK(tga_decode(b, 17, &w, &h) == NULL);

    CHECK(tga_has_ext("sprite.TGA"));
    CHECK(tga_has_ext("a.b.tga"));
    CHECK(!tga_has_ext("tga"));
    CHECK(!tga_has_ext("x.tgax"));
    CHECK(!tga_has_ext("x.png"));
}

// --- json : fichier de reglages ---
// Un BOM UTF-8 en tete (ajoute par certains editeurs a l'enregistrement) ne doit pas rendre le
// fichier illisible ; un fichier tronque, si -- c'est ce qui declenche sa mise de cote.
static void test_json_bom(void) {
    Arena a = arena_create(64 * 1024);
    const char bom[] = "\xEF\xBB\xBF{\"theme\": 3, \"lang\": 1}";
    JsonValue *r = json_parse(&a, bom, (int)sizeof(bom) - 1);
    CHECK(r != NULL);
    CHECK(r && r->type == JSON_OBJ);
    CHECK_EQ(json_int(json_obj_get(r, "theme"), -1), 3);
    CHECK_EQ(json_int(json_obj_get(r, "lang"), -1), 1);

    const char plain[] = "{\"theme\": 3}";
    CHECK(json_parse(&a, plain, (int)sizeof(plain) - 1) != NULL);

    const char cut[] = "{\"theme\": 3, \"la";                 // ecriture interrompue
    CHECK(json_parse(&a, cut, (int)sizeof(cut) - 1) == NULL);
    const char onlybom[] = "\xEF\xBB\xBF";                      // rien apres la marque
    CHECK(json_parse(&a, onlybom, (int)sizeof(onlybom) - 1) == NULL);
    const char midbom[] = "{\"a\": \xEF\xBB\xBF" "1}";             // seulement EN TETE
    CHECK(json_parse(&a, midbom, (int)sizeof(midbom) - 1) == NULL);
    arena_destroy(&a);
}

static void test_i18n_basic(void) {
    Lang saved = i18n_get_lang();

    i18n_set_lang(LANG_EN);
    CHECK_STR(tr(STR_COL_NAME), "Name");
    CHECK_STR(tr(STR_MENU_OPEN), "Open");

    i18n_set_lang(LANG_FR);
    CHECK_STR(tr(STR_COL_NAME), "Nom");
    CHECK_STR(tr(STR_MENU_OPEN), "Ouvrir");

    // i18n_set_lang ignore les valeurs hors bornes (la langue reste FR).
    i18n_set_lang((Lang)999);
    CHECK_EQ(i18n_get_lang(), LANG_FR);

    i18n_set_lang(saved);
}

// L'anglais est le filet de securite (fallback) : il ne doit avoir AUCUN trou.
// Si une chaine EN manque, tr() renvoie "?" -> on le detecte ici.
static void test_i18n_completeness_en(void) {
    Lang saved = i18n_get_lang();
    i18n_set_lang(LANG_EN);
    for (int id = 0; id < STR_COUNT; id++) {
        const char *s = tr((StrId)id);
        CHECK(strcmp(s, "?") != 0);
    }
    i18n_set_lang(saved);
}

// Mapping PRIMARYLANGID -> Lang. Valeurs Win32 (on n'inclut pas windows.h dans les tests, donc
// litteraux) : ENGLISH=0x09, FRENCH=0x0C, GERMAN=0x07, ITALIAN=0x10, SPANISH=0x0A, PORTUGUESE=0x16.
static void test_i18n_langid(void) {
    CHECK_EQ(i18n_lang_from_langid(0x0C), LANG_FR);
    CHECK_EQ(i18n_lang_from_langid(0x09), LANG_EN);
    CHECK_EQ(i18n_lang_from_langid(0x07), LANG_DE);
    CHECK_EQ(i18n_lang_from_langid(0x10), LANG_IT);
    CHECK_EQ(i18n_lang_from_langid(0x0A), LANG_ES);
    CHECK_EQ(i18n_lang_from_langid(0x16), LANG_PT);
    // DUTCH=0x13, POLISH=0x15, RUSSIAN=0x19, UKRAINIAN=0x22, CHINESE=0x04 (simplifie ET
    // traditionnel : une seule variante traduite), JAPANESE=0x11, KOREAN=0x12, TURKISH=0x1F.
    CHECK_EQ(i18n_lang_from_langid(0x13), LANG_NL);
    CHECK_EQ(i18n_lang_from_langid(0x15), LANG_PL);
    CHECK_EQ(i18n_lang_from_langid(0x19), LANG_RU);
    CHECK_EQ(i18n_lang_from_langid(0x22), LANG_UK);
    CHECK_EQ(i18n_lang_from_langid(0x04), LANG_ZH);
    CHECK_EQ(i18n_lang_from_langid(0x11), LANG_JA);
    CHECK_EQ(i18n_lang_from_langid(0x12), LANG_KO);
    CHECK_EQ(i18n_lang_from_langid(0x1F), LANG_TR);
    CHECK_EQ(i18n_lang_from_langid(0xFFFF), LANG_EN); // inconnu -> fallback EN
}

// Pluriels : la regle de chaque langue, et des textes a formes coherents avec elle.
// --- Images animees : composition (animframes.c) ----------------------------------------------
static void px_set(unsigned char *p, int b, int g, int r, int a) {
    p[0] = (unsigned char)b; p[1] = (unsigned char)g; p[2] = (unsigned char)r; p[3] = (unsigned char)a;
}
static int px_is(const unsigned char *p, int b, int g, int r, int a) {
    return p[0] == b && p[1] == g && p[2] == r && p[3] == a;
}
// Ecrit un bloc RIFF dans `d` ; renvoie la taille ecrite (bourrage compris).
static size_t wchunk(unsigned char *d, const char *tag, const unsigned char *data, unsigned n) {
    memcpy(d, tag, 4);
    d[4] = (unsigned char)n; d[5] = (unsigned char)(n >> 8); d[6] = (unsigned char)(n >> 16); d[7] = (unsigned char)(n >> 24);
    memcpy(d + 8, data, n);
    if (n & 1) d[8 + n] = 0;
    return 8 + n + (n & 1);
}
static void w24(unsigned char *p, unsigned v) { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); p[2] = (unsigned char)(v >> 16); }

// --- Allocations qui ne rendent jamais NULL (ui/arena.c) : les cas limites ---------------------
static void test_xalloc(void) {
    char *d = xstrdup("abc");
    CHECK(d && strcmp(d, "abc") == 0);
    free(d);
    d = xstrdup(NULL);                       // NULL -> chaine vide, pas un plantage
    CHECK(d && d[0] == 0);
    free(d);
    int *v = (int *)xcalloc(4, sizeof(int));
    CHECK(v[0] == 0 && v[3] == 0);
    v = (int *)xrealloc(v, 64 * sizeof(int)); // grandit, garde le debut
    CHECK(v[0] == 0);
    v[63] = 7;
    CHECK(xrealloc(v, 0) == NULL);           // taille nulle : libere, comme realloc
    void *z = xmalloc(0);                    // taille nulle : un bloc valide quand meme
    CHECK(z != NULL);
    free(z);
}

static void test_animframes(void) {
    // Delais : nul ou quasi nul -> 100 ms, comme les navigateurs.
    CHECK_EQ(anim_delay_ms(0), 100);
    CHECK_EQ(anim_delay_ms(10), 100);
    CHECK_EQ(anim_delay_ms(20), 20);

    // Toile 4x3 transparente ; une image 2x2 posee en (3, 2) deborde : seul (3, 2) est touche.
    unsigned char cv[4 * 3 * 4], src[2 * 2 * 4];
    memset(cv, 0, sizeof(cv));
    for (int i = 0; i < 4; i++) px_set(src + i * 4, 10, 20, 30, 255);
    anim_put(cv, 4, 3, src, 3, 2, 2, 2, ANIM_PUT_COPY);
    CHECK(px_is(cv + (2 * 4 + 3) * 4, 10, 20, 30, 255));
    CHECK(px_is(cv + (2 * 4 + 2) * 4, 0, 0, 0, 0));
    CHECK(px_is(cv + (1 * 4 + 3) * 4, 0, 0, 0, 0));
    // Hors toile (negatif) : seule la partie visible est posee.
    anim_put(cv, 4, 3, src, -1, -1, 2, 2, ANIM_PUT_COPY);
    CHECK(px_is(cv, 10, 20, 30, 255));
    CHECK(px_is(cv + 4, 0, 0, 0, 0));

    // GIF : un pixel transparent ne pose RIEN ; COPY : il perce la toile.
    memset(cv, 0, sizeof(cv));
    px_set(cv, 1, 2, 3, 255);
    px_set(src, 0, 0, 0, 0);
    anim_put(cv, 4, 3, src, 0, 0, 2, 2, ANIM_PUT_GIF);
    CHECK(px_is(cv, 1, 2, 3, 255));
    CHECK(px_is(cv + 4, 10, 20, 30, 255));
    anim_put(cv, 4, 3, src, 0, 0, 2, 2, ANIM_PUT_COPY);
    CHECK(px_is(cv, 0, 0, 0, 0));

    // Melange : un rouge a demi transparent sur du TRANSPARENT reste rouge (pas a demi noir) ;
    // sur du bleu opaque, il donne un violet opaque.
    unsigned char one[4];
    memset(cv, 0, sizeof(cv));
    px_set(one, 0, 0, 255, 128);
    anim_put(cv, 4, 3, one, 0, 0, 1, 1, ANIM_PUT_BLEND);
    CHECK(px_is(cv, 0, 0, 255, 128));
    px_set(cv, 255, 0, 0, 255);
    anim_put(cv, 4, 3, one, 0, 0, 1, 1, ANIM_PUT_BLEND);
    CHECK(cv[3] == 255 && cv[2] == 128 && cv[0] == 127 && cv[1] == 0);
    // Melange d'un pixel transparent : rien ne change.
    px_set(one, 9, 9, 9, 0);
    anim_put(cv, 4, 3, one, 0, 0, 1, 1, ANIM_PUT_BLEND);
    CHECK(cv[3] == 255 && cv[2] == 128);

    // Effacement borne a la toile.
    for (int i = 0; i < 12; i++) px_set(cv + i * 4, 5, 5, 5, 255);
    anim_clear_rect(cv, 4, 3, 2, 1, 10, 10);
    CHECK(px_is(cv + (1 * 4 + 2) * 4, 0, 0, 0, 0));
    CHECK(px_is(cv + (2 * 4 + 3) * 4, 0, 0, 0, 0));
    CHECK(px_is(cv + (1 * 4 + 1) * 4, 5, 5, 5, 255));
    CHECK(px_is(cv + (0 * 4 + 3) * 4, 5, 5, 5, 255));

    // Rotation d'une image 3x2 (pixel = numero) : horaire, demi-tour, antihoraire, et 4 quarts
    // de tour ramenent l'image.
    unsigned char im[3 * 2 * 4], r1[3 * 2 * 4], r2[3 * 2 * 4];
    for (int i = 0; i < 6; i++) px_set(im + i * 4, i, 0, 0, 255);
    anim_rotate(im, 3, 2, 1, r1);              // 2 x 3 : la colonne de gauche devient la ligne du haut, lue de bas en haut
    CHECK(r1[0] == 3 && r1[4] == 0 && r1[8] == 4 && r1[12] == 1 && r1[16] == 5 && r1[20] == 2);
    anim_rotate(im, 3, 2, 2, r2);
    CHECK(r2[0] == 5 && r2[20] == 0 && r2[8] == 3);
    anim_rotate(im, 3, 2, 3, r2);              // antihoraire : coin haut-gauche = haut-droit d'origine
    CHECK(r2[0] == 2 && r2[4] == 5 && r2[20] == 3);
    anim_rotate(r1, 2, 3, 1, r2);              // 2 quarts = demi-tour
    CHECK(r2[0] == 5 && r2[20] == 0);
    {
        unsigned char a[24], b[24];
        anim_rotate(r2, 3, 2, 1, a);
        anim_rotate(a, 2, 3, 1, b);           // 4 quarts au total
        CHECK(memcmp(b, im, 24) == 0);
    }

    // --- WebP anime : un fichier de deux images (VP8L factice, puis ALPH + VP8) ---
    unsigned char f[512], tmp[64];
    size_t o = 12;
    memcpy(f, "RIFF", 4); memcpy(f + 8, "WEBP", 4);
    memset(tmp, 0, sizeof(tmp));
    tmp[0] = 0x12; w24(tmp + 4, 99); w24(tmp + 7, 49);           // anime + alpha, 100 x 50
    o += wchunk(f + o, "VP8X", tmp, 10);
    memset(tmp, 0, sizeof(tmp)); tmp[4] = 3;                      // 3 tours
    o += wchunk(f + o, "ANIM", tmp, 6);
    {   // image 1 : en (10, 20), 30 x 40, 70 ms, melange, effacee ensuite ; VP8L de 5 octets
        unsigned char fr[64]; size_t n = 16;
        memset(fr, 0, sizeof(fr));
        w24(fr, 5); w24(fr + 3, 10); w24(fr + 6, 29); w24(fr + 9, 39); w24(fr + 12, 70); fr[15] = 0x01;
        unsigned char l[5] = { 0x2f, 1, 2, 3, 4 };
        n += wchunk(fr + n, "VP8L", l, 5);
        o += wchunk(f + o, "ANMF", fr, (unsigned)n);
    }
    size_t second = o;
    {   // image 2 : en (0, 0), 100 x 50, 0 ms, SANS melange ; un bloc inconnu, ALPH, puis VP8
        unsigned char fr[96]; size_t n = 16;
        memset(fr, 0, sizeof(fr));
        w24(fr + 6, 99); w24(fr + 9, 49); fr[15] = 0x02;
        unsigned char x[3] = { 7, 7, 7 }, al[3] = { 0xA1, 0xA2, 0xA3 }, vp[4] = { 0xB1, 0xB2, 0xB3, 0xB4 };
        n += wchunk(fr + n, "XYZW", x, 3);
        n += wchunk(fr + n, "ALPH", al, 3);
        n += wchunk(fr + n, "VP8 ", vp, 4);
        o += wchunk(f + o, "ANMF", fr, (unsigned)n);
    }
    f[4] = (unsigned char)(o - 8); f[5] = (unsigned char)((o - 8) >> 8); f[6] = 0; f[7] = 0;

    WebpAnim wa; WebpFrame wf[4];
    CHECK_EQ(webp_anim_parse(f, o, &wa, NULL, 0), 2);             // compter seulement
    CHECK_EQ(webp_anim_parse(f, o, &wa, wf, 4), 2);
    CHECK(wa.w == 100 && wa.h == 50 && wa.loops == 3 && wa.nframes == 2);
    CHECK(wf[0].x == 10 && wf[0].y == 20 && wf[0].w == 30 && wf[0].h == 40);
    CHECK(wf[0].dur_ms == 70 && wf[0].blend == 1 && wf[0].dispose == 1);
    CHECK(wf[1].x == 0 && wf[1].w == 100 && wf[1].h == 50 && wf[1].blend == 0 && wf[1].dispose == 0);
    // Fichier tronque au milieu de la 2e image : la 1re reste lisible.
    CHECK_EQ(webp_anim_parse(f, second + 10, &wa, wf, 4), 1);
    // Pas un WebP / pas anime.
    CHECK_EQ(webp_anim_parse((const unsigned char *)"RIFF\0\0\0\0WEBQ", 12, &wa, NULL, 0), 0);
    {
        unsigned char g[64]; memcpy(g, f, 12);
        memset(tmp, 0, sizeof(tmp)); tmp[0] = 0x10; w24(tmp + 4, 9); w24(tmp + 7, 9);   // alpha seul
        size_t q = 12 + wchunk(g + 12, "VP8X", tmp, 10);
        g[4] = (unsigned char)(q - 8);
        CHECK_EQ(webp_anim_parse(g, q, &wa, NULL, 0), 0);
    }

    // Image fixe reconstituee.
    webp_anim_parse(f, o, &wa, wf, 4);
    unsigned char st[256];
    size_t n1 = webp_frame_still(f, o, &wf[0], st, sizeof(st));   // VP8L : RIFF + VP8L seul
    CHECK_EQ(n1, 12 + 8 + 6);
    CHECK(memcmp(st, "RIFF", 4) == 0 && memcmp(st + 8, "WEBP", 4) == 0 && memcmp(st + 12, "VP8L", 4) == 0);
    CHECK_EQ(st[4], n1 - 8);
    CHECK(st[20] == 0x2f && st[24] == 4 && st[25] == 0);          // donnees puis bourrage nul
    size_t n2 = webp_frame_still(f, o, &wf[1], st, sizeof(st));   // ALPH + VP8 : en-tete etendu
    CHECK_EQ(n2, 12 + 18 + 12 + 12);
    CHECK(memcmp(st + 12, "VP8X", 4) == 0 && st[20] == 0x10);
    CHECK(st[24] == 99 && st[27] == 49);                          // 100 x 50 (moins un)
    CHECK(memcmp(st + 30, "ALPH", 4) == 0 && memcmp(st + 42, "VP8 ", 4) == 0);
    CHECK(st[50] == 0xB1 && st[53] == 0xB4);
    CHECK_EQ(webp_frame_still(f, o, &wf[1], st, 20), 0);          // place insuffisante
}

static void test_i18n_plural(void) {
    // Le zero est au PLURIEL partout sauf en francais ("0 element" / "0 elementos").
    CHECK_EQ(i18n_plural_form(LANG_FR, 0), 0); CHECK_EQ(i18n_plural_form(LANG_FR, 1), 0);
    CHECK_EQ(i18n_plural_form(LANG_FR, 2), 1);
    CHECK_EQ(i18n_plural_form(LANG_EN, 0), 1); CHECK_EQ(i18n_plural_form(LANG_EN, 1), 0);
    CHECK_EQ(i18n_plural_form(LANG_DE, 0), 1); CHECK_EQ(i18n_plural_form(LANG_PT, 1), 0);
    // Russe / ukrainien : 1, 21, 101 -> un ; 2-4, 22 -> quelques ; 0, 5, 11-14, 111 -> beaucoup.
    static const int ru[][2] = { {1,0},{21,0},{101,0},{2,1},{4,1},{22,1},{0,2},{5,2},{11,2},{12,2},{14,2},{111,2},{25,2} };
    for (int i = 0; i < (int)(sizeof(ru) / sizeof(ru[0])); i++) {
        CHECK_EQ(i18n_plural_form(LANG_RU, ru[i][0]), ru[i][1]);
        CHECK_EQ(i18n_plural_form(LANG_UK, ru[i][0]), ru[i][1]);
    }
    // Polonais : SEUL 1 au singulier -- 21 se dit comme 5 ; 22-24 comme 2-4.
    static const int pl[][2] = { {1,0},{2,1},{4,1},{22,1},{0,2},{5,2},{12,2},{21,2},{25,2} };
    for (int i = 0; i < (int)(sizeof(pl) / sizeof(pl[0])); i++) CHECK_EQ(i18n_plural_form(LANG_PL, pl[i][0]), pl[i][1]);
    CHECK_EQ(i18n_plural_form(LANG_JA, 5), 0); CHECK_EQ(i18n_plural_form(LANG_ZH, 1), 0);
    CHECK_EQ(i18n_plural_form(LANG_TR, 5), 0);   // "5 dosya" : singulier apres un nombre
    // Tcheque 1 | 2-4 | reste ; roumain 1 | 0, 2-19, x01-x19 | 20+ ; hebreu 1 | 2 | reste.
    static const int cs[][2] = { {1,0},{2,1},{4,1},{0,2},{5,2},{22,2} };
    for (int i = 0; i < (int)(sizeof(cs) / sizeof(cs[0])); i++) CHECK_EQ(i18n_plural_form(LANG_CS, cs[i][0]), cs[i][1]);
    static const int ro[][2] = { {1,0},{0,1},{2,1},{19,1},{20,2},{100,2},{101,1},{119,1},{120,2} };
    for (int i = 0; i < (int)(sizeof(ro) / sizeof(ro[0])); i++) CHECK_EQ(i18n_plural_form(LANG_RO, ro[i][0]), ro[i][1]);
    static const int he[][2] = { {1,0},{2,1},{0,2},{3,2},{20,2} };
    for (int i = 0; i < (int)(sizeof(he) / sizeof(he[0])); i++) CHECK_EQ(i18n_plural_form(LANG_HE, he[i][0]), he[i][1]);
    // Arabe : 0 | 1 | 2 | 3-10 | 11-99 | 100+ (lus sur les deux derniers chiffres : 103 comme 3).
    static const int ar[][2] = { {0,0},{1,1},{2,2},{3,3},{10,3},{11,4},{99,4},{100,5},{102,5},{103,3},{111,4} };
    for (int i = 0; i < (int)(sizeof(ar) / sizeof(ar[0])); i++) CHECK_EQ(i18n_plural_form(LANG_AR, ar[i][0]), ar[i][1]);
    CHECK_EQ(i18n_plural_form(LANG_PT_BR, 0), 0); CHECK_EQ(i18n_plural_form(LANG_HI, 1), 0);
    CHECK_EQ(i18n_plural_form(LANG_HI, 2), 1);    CHECK_EQ(i18n_plural_form(LANG_VI, 7), 0);
    // Variantes regionales : la sous-langue choisit la table.
    CHECK_EQ(i18n_lang_from_langid_full(0x0404), LANG_ZH_TW);   // zh-TW
    CHECK_EQ(i18n_lang_from_langid_full(0x0C04), LANG_ZH_TW);   // zh-HK
    CHECK_EQ(i18n_lang_from_langid_full(0x0804), LANG_ZH);      // zh-CN
    CHECK_EQ(i18n_lang_from_langid_full(0x0416), LANG_PT_BR);   // pt-BR
    CHECK_EQ(i18n_lang_from_langid_full(0x0816), LANG_PT);      // pt-PT
    CHECK_EQ(i18n_lang_from_langid_full(0x0401), LANG_AR);      // ar-SA
    CHECK_EQ(i18n_lang_from_langid_full(0x040D), LANG_HE);      // he-IL

    Lang saved = i18n_get_lang();
    i18n_set_lang(LANG_RU);
    CHECK_STR(trn(STR_SEL_FOLDERS, 1),  "%d \xD0\xBF\xD0\xB0\xD0\xBF\xD0\xBA\xD0\xB0");
    CHECK_STR(trn(STR_SEL_FOLDERS, 3),  "%d \xD0\xBF\xD0\xB0\xD0\xBF\xD0\xBA\xD0\xB8");
    CHECK_STR(trn(STR_SEL_FOLDERS, 11), "%d \xD0\xBF\xD0\xB0\xD0\xBF\xD0\xBE\xD0\xBA");
    i18n_set_lang(LANG_EN);
    CHECK_STR(trn(STR_SEL_FILES, 1), "%d file");
    CHECK_STR(trn(STR_SEL_FILES, 0), "%d files");
    // Chaque texte a formes : autant de formes que la langue en demande, et UN %d dans chacune.
    static const StrId ids[] = { STR_EMPTY_HIDDEN, STR_SEL_ITEMS, STR_SEL_FOLDERS, STR_SEL_FILES, STR_SEL_MORE };
    for (int l = 0; l < LANG_COUNT; l++) {
        i18n_set_lang((Lang)l);
        int want = (l == LANG_PL || l == LANG_RU || l == LANG_UK || l == LANG_CS || l == LANG_RO || l == LANG_HE) ? 3
                 : (l == LANG_AR) ? 6
                 : (l == LANG_ZH || l == LANG_JA || l == LANG_KO || l == LANG_TR || l == LANG_VI || l == LANG_ID ||
                    l == LANG_TH || l == LANG_ZH_TW) ? 1 : 2;
        for (int k = 0; k < (int)(sizeof(ids) / sizeof(ids[0])); k++) {
            const char *s = tr(ids[k]);
            int forms = 1, pct = 0;
            for (const char *q = s; *q; q++) { if (*q == '|') forms++; if (*q == '%') pct++; }
            CHECK_EQ(forms, want);
            CHECK_EQ(pct, forms);
            for (int f = 0; f < forms; f++) CHECK(strstr(trn(ids[k], f == 0 ? 1 : f == 1 ? 2 : 5), "%d") != NULL);
        }
    }
    i18n_set_lang(saved);
}

// Aucune langue ne doit avoir de trou : le fallback anglais existe comme filet, pas comme moyen
// de livrer une traduction a moitie faite. Un id oublie se verrait a l'ecran, en anglais, au
// milieu d'une interface allemande.
static void test_i18n_completeness_all(void) {
    Lang saved = i18n_get_lang();
    for (int l = 0; l < LANG_COUNT; l++) {
        i18n_set_lang((Lang)l);
        int holes = 0;
        for (int id = 0; id < STR_COUNT; id++) {
            i18n_set_lang(LANG_EN);      const char *en = tr((StrId)id);
            i18n_set_lang((Lang)l);      const char *ot = tr((StrId)id);
            // tr() retombe sur l'anglais : un trou se reconnait a l'identite du pointeur.
            if (l != LANG_EN && ot == en) holes++;
        }
        CHECK_EQ(holes, 0);
    }
    i18n_set_lang(saved);
}

// --- zipfmt (archives ZIP + inflate RFC 1951 maison) ---
#include "zipfmt.h"

// LOG vit dans main.c, que l'executable de tests ne lie pas. Les modules couverts qui
// tracent (undo) ont quand meme besoin du symbole.
void LOG(const char *fmt, ...);
void LOG(const char *fmt, ...) { (void)fmt; }
// Idem pour les messages a l'utilisateur (fileops, mtp) : pas d'interface ici.
void app_toast(const char *fmt, ...);
void app_toast(const char *fmt, ...) { (void)fmt; }

// inflate : bloc STORED forge a la main (bit final + type 00, LEN/~LEN, donnees brutes).
static void test_zip_inflate_stored(void) {
    const unsigned char stream[] = { 0x01, 0x05, 0x00, 0xFA, 0xFF, 'H', 'e', 'l', 'l', 'o' };
    unsigned char out[16];
    long long n = zip_inflate(stream, sizeof(stream), out, sizeof(out));
    CHECK_EQ(n, 5);
    CHECK(memcmp(out, "Hello", 5) == 0);
    // Sortie trop petite -> erreur propre (pas d'ecriture hors bornes).
    CHECK_EQ((unsigned long long)zip_inflate(stream, sizeof(stream), out, 3), (unsigned long long)-1);
    // LEN/~LEN incoherents -> flux rejete.
    const unsigned char bad[] = { 0x01, 0x05, 0x00, 0x00, 0x00, 'H', 'e', 'l', 'l', 'o' };
    CHECK_EQ((unsigned long long)zip_inflate(bad, sizeof(bad), out, sizeof(out)), (unsigned long long)-1);
}

// Petit constructeur d'octets little-endian pour forger une archive en memoire.
typedef struct { unsigned char b[4096]; unsigned int n; } ZBuf;
static void zb8(ZBuf *z, unsigned int v)  { z->b[z->n++] = (unsigned char)v; }
static void zb16(ZBuf *z, unsigned int v) { zb8(z, v & 255); zb8(z, (v >> 8) & 255); }
static void zb32(ZBuf *z, unsigned int v) { zb16(z, v & 0xFFFF); zb16(z, (v >> 16) & 0xFFFF); }
static void zbs(ZBuf *z, const char *s)   { while (*s) zb8(z, (unsigned char)*s++); }

// Archive STORED complete forgee octet par octet : un repertoire + un fichier dedans.
// Valide le parseur de bout en bout (EOCD, central directory, local header, extraction).
static void test_zip_stored_archive(void) {
    ZBuf z = {0};
    const char *data = "Bonjour zip";   // 11 octets
    unsigned int crc = zip_crc32(data, 11);   // v2 : le CRC est VERIFIE a l'extraction

    unsigned int lho_dir = z.n;         // local header "dir/" (entree repertoire, vide)
    zb32(&z, 0x04034B50); zb16(&z, 20); zb16(&z, 1u << 11); zb16(&z, 0);
    zb16(&z, 0); zb16(&z, 0x2921);
    zb32(&z, 0); zb32(&z, 0); zb32(&z, 0);
    zb16(&z, 4); zb16(&z, 0);
    zbs(&z, "dir/");

    unsigned int lho_file = z.n;        // local header "dir/a.txt" (stored)
    zb32(&z, 0x04034B50); zb16(&z, 20); zb16(&z, 1u << 11); zb16(&z, 0);
    zb16(&z, 0); zb16(&z, 0x2921);
    zb32(&z, crc); zb32(&z, 11); zb32(&z, 11);
    zb16(&z, 9); zb16(&z, 0);
    zbs(&z, "dir/a.txt");
    zbs(&z, data);

    unsigned int cd_off = z.n;          // central directory (2 entrees, 46 octets + nom)
    zb32(&z, 0x02014B50); zb16(&z, 20); zb16(&z, 20); zb16(&z, 1u << 11); zb16(&z, 0);
    zb16(&z, 0); zb16(&z, 0x2921); zb32(&z, 0); zb32(&z, 0); zb32(&z, 0);
    zb16(&z, 4); zb16(&z, 0); zb16(&z, 0); zb16(&z, 0); zb16(&z, 0); zb32(&z, 0x10);
    zb32(&z, lho_dir);
    zbs(&z, "dir/");
    zb32(&z, 0x02014B50); zb16(&z, 20); zb16(&z, 20); zb16(&z, 1u << 11); zb16(&z, 0);
    zb16(&z, 0); zb16(&z, 0x2921); zb32(&z, crc); zb32(&z, 11); zb32(&z, 11);
    zb16(&z, 9); zb16(&z, 0); zb16(&z, 0); zb16(&z, 0); zb16(&z, 0); zb32(&z, 0);
    zb32(&z, lho_file);
    zbs(&z, "dir/a.txt");
    unsigned int cd_size = z.n - cd_off;

    zb32(&z, 0x06054B50);               // EOCD
    zb16(&z, 0); zb16(&z, 0);
    zb16(&z, 2); zb16(&z, 2);
    zb32(&z, cd_size); zb32(&z, cd_off);
    zb16(&z, 0);

    char path[MAX_PATH];
    GetTempPathA(MAX_PATH, path);
    strcat_s(path, sizeof(path), "fc_test_stored.zip");
    FILE *f = NULL;
    fopen_s(&f, path, "wb");
    CHECK(f != NULL);
    if (f) { fwrite(z.b, 1, z.n, f); fclose(f); }

    ZipArchive za;
    CHECK_EQ(zip_open(path, &za), 1);
    CHECK_EQ(za.count, 2);
    CHECK_STR(za.entries[0].name, "dir");
    CHECK_EQ(za.entries[0].is_dir, 1);
    CHECK_STR(za.entries[1].name, "dir/a.txt");
    CHECK_EQ(za.entries[1].is_dir, 0);
    CHECK_EQ(za.entries[1].usize, 11);
    CHECK(za.entries[1].mtime != 0);            // date DOS convertie
    void *out = NULL;
    CHECK_EQ(zip_extract(&za, 1, &out), 1);
    CHECK(out != NULL && memcmp(out, data, 11) == 0);
    free(out);
    CHECK_EQ(zip_extract(&za, 0, &out), 0);     // repertoire : refus propre
    zip_close(&za);
    // CRC corrompu -> extraction refusee (v2 : integrite verifiee).
    {
        FILE *f2 = NULL;
        fopen_s(&f2, path, "r+b");
        CHECK(f2 != NULL);
        if (f2) {
            fseek(f2, (long)(cd_off + 46 + 4 + 16), SEEK_SET);   // champ crc de la 2e entree du CD
            unsigned char bad = (unsigned char)(crc ^ 0xFF);
            fwrite(&bad, 1, 1, f2);
            fclose(f2);
            ZipArchive zb2;
            CHECK_EQ(zip_open(path, &zb2), 1);
            void *o2 = NULL;
            CHECK_EQ(zip_extract(&zb2, 1, &o2), 0);   // CRC faux -> refus
            zip_close(&zb2);
        }
    }
    remove(path);
}

// zip_scan : listing d'un "dossier" d'archive, sous-dossiers synthetises + compteurs.
static void test_zip_scan(void) {
    // Reutilise l'archive forgee du test precedent ("dir/" + "dir/a.txt" 11 octets stored).
    ZBuf z = {0};
    const char *data = "Bonjour zip";
    unsigned int crc = zip_crc32(data, 11);
    unsigned int lho_file = z.n;
    zb32(&z, 0x04034B50); zb16(&z, 20); zb16(&z, 1u << 11); zb16(&z, 0);
    zb16(&z, 0); zb16(&z, 0x2921);
    zb32(&z, crc); zb32(&z, 11); zb32(&z, 11);
    zb16(&z, 9); zb16(&z, 0);
    zbs(&z, "dir/a.txt");
    zbs(&z, data);
    unsigned int cd_off = z.n;
    zb32(&z, 0x02014B50); zb16(&z, 20); zb16(&z, 20); zb16(&z, 1u << 11); zb16(&z, 0);
    zb16(&z, 0); zb16(&z, 0x2921); zb32(&z, crc); zb32(&z, 11); zb32(&z, 11);
    zb16(&z, 9); zb16(&z, 0); zb16(&z, 0); zb16(&z, 0); zb16(&z, 0); zb32(&z, 0);
    zb32(&z, lho_file);
    zbs(&z, "dir/a.txt");
    unsigned int cd_size = z.n - cd_off;
    zb32(&z, 0x06054B50); zb16(&z, 0); zb16(&z, 0);
    zb16(&z, 1); zb16(&z, 1);
    zb32(&z, cd_size); zb32(&z, cd_off);
    zb16(&z, 0);

    char path[MAX_PATH];
    GetTempPathA(MAX_PATH, path);
    strcat_s(path, sizeof(path), "fc_test_scan.zip");
    FILE *f = NULL;
    fopen_s(&f, path, "wb");
    CHECK(f != NULL);
    if (f) { fwrite(z.b, 1, z.n, f); fclose(f); }

    Arena ea = arena_create(1 << 20), sa = arena_create(1 << 20);
    FileList fl = zip_scan(&ea, &sa, path, "");
    CHECK_EQ(fl.count, 1);                    // racine : le dossier synthetise "dir"
    if (fl.count == 1) {
        CHECK_STR(fl.entries[0].name, "dir");
        CHECK_EQ(fl.entries[0].is_dir, 1);
        CHECK_EQ(fl.entries[0].nfiles, 1);    // 1 fichier descendant
        CHECK_EQ(fl.entries[0].size, 11);     // taille recursive accumulee
        CHECK_EQ(fl.entries[0].size_ready, 1);
    }
    FileList fl2 = zip_scan(&ea, &sa, path, "dir");
    CHECK_EQ(fl2.count, 1);                   // dans dir : a.txt
    if (fl2.count == 1) {
        CHECK_STR(fl2.entries[0].name, "a.txt");
        CHECK_EQ(fl2.entries[0].is_dir, 0);
        CHECK_EQ(fl2.entries[0].size, 11);
    }
    arena_destroy(&ea); arena_destroy(&sa);
    remove(path);
}

// Le CRC-32 de reference : valeur connue de "123456789" (test canonique du polynome).
static void test_zip_crc32(void) {
    CHECK_EQ(zip_crc32("123456789", 9), 0xCBF43926u);
    CHECK_EQ(zip_crc32("", 0), 0u);
}

// Fixture DEFLATE reelle generee par test.bat (Compress-Archive) : exerce l'inflate sur
// des blocs a Huffman dynamique produits par un vrai compresseur. Absente -> saute.
static void test_zip_deflate_fixture(void) {
    ZipArchive za;
    if (!zip_open("build\\fixture.zip", &za)) {
        printf("  (fixture.zip absente : test saute)\n");
        return;
    }
    CHECK_EQ(za.count, 1);
    CHECK_STR(za.entries[0].name, "fixture.txt");
    CHECK_EQ(za.entries[0].usize, 4200);
    CHECK_EQ(za.entries[0].method, 8);          // bien du deflate (sinon le test ne prouve rien)
    void *out = NULL;
    CHECK_EQ(zip_extract(&za, 0, &out), 1);
    int ok = (out != NULL);
    if (ok) {
        const char *pat = "Bonjour File Comet ! ";   // 21 octets x 200
        for (int i = 0; i < 200 && ok; i++)
            ok = memcmp((char *)out + (size_t)i * 21, pat, 21) == 0;
    }
    CHECK(ok);
    free(out);
    zip_close(&za);
}

// --- Profil de frame -------------------------------------------------------------------------
// Un profileur qui ment est pire que pas de profileur : on optimiserait ce qu'il montre. Les
// proprietes verifiees ici sont donc celles dont dependent les conclusions -- la moyenne porte
// sur la bonne fenetre, le pic RETOMBE quand la lenteur en sort, et la somme des phases se
// compare honnetement au total.
// Un nom ABSENT ne doit pas faire tomber l'analyseur. FileEntry.name est un pointeur vers
// l'arene : le contrat doit tenir meme s'il n'est pas pose.
static void test_extension_nulle(void) {
    CHECK(strcmp(files_extension(NULL), "") == 0);
    CHECK(strcmp(files_extension(""), "") == 0);
    CHECK(strcmp(files_extension("sans_point"), "") == 0);
    CHECK(strcmp(files_extension(".gitignore"), "") == 0);   // point EN TETE : pas une extension
    CHECK(strcmp(files_extension("a.tar.gz"), "gz") == 0);   // la DERNIERE compte

    char p[8] = "";
    files_path_up(NULL);        // ne doit pas tomber
    files_path_up(p);           // chaine vide : sans separateur, rien a remonter
    CHECK(p[0] == 0);
}

// files_refocus : ou atterrit le focus quand le listing est rafraichi. Le cas qui compte est la
// SUPPRESSION -- elle emporte justement la ligne focalisee, et sans repli le focus retombait au
// premier element de la liste.
static void test_refocus(void) {
    const char *before[] = { "a", "b", "c", "d", "e" };

    // La ligne existe encore : le focus la suit par son nom, meme si son indice a bouge.
    const char *same[]  = { "a", "b", "c", "d", "e" };
    CHECK(files_refocus(before, 5, 2, same, 5) == 2);
    const char *ins[]   = { "A0", "a", "b", "c", "d", "e" };   // une insertion en tete decale tout
    CHECK(files_refocus(before, 5, 2, ins, 6) == 3);

    // La ligne focalisee a disparu : on prend le VOISIN DU DESSOUS, pas le debut de la liste.
    const char *delc[]  = { "a", "b", "d", "e" };
    CHECK(files_refocus(before, 5, 2, delc, 4) == 2);          // "c" parti -> "d", au meme rang

    // Un bloc entier supprime : on descend jusqu'au premier survivant.
    const char *delbcd[] = { "a", "e" };
    CHECK(files_refocus(before, 5, 1, delbcd, 2) == 1);        // b,c,d partis -> "e"

    // Focus en FIN de liste et rien en dessous : on remonte.
    const char *deldel[] = { "a", "b", "c" };
    CHECK(files_refocus(before, 5, 4, deldel, 3) == 2);        // "e" parti, pas de suivant -> "c"
    CHECK(files_refocus(before, 5, 3, deldel, 3) == 2);        // "d" parti -> "c" aussi

    // Cas limites : plus rien, pas de focus au depart, indices hors bornes.
    CHECK(files_refocus(before, 5, 2, same, 0) == -1);
    CHECK(files_refocus(before, 5, -1, same, 5) == -1);
    CHECK(files_refocus(before, 5, 9, same, 5) == -1);
    CHECK(files_refocus(before, 0, 0, same, 5) == -1);
}

// Le repli quadratique doit rendre EXACTEMENT le meme verdict que la voie avec table : c'est la
// seule chose qui rend l'echec d'allocation sans consequence visible.
static void test_refocus_volume(void) {
    enum { N = 4000 };
    static char  buf[N][16];
    static const char *old_[N];
    static const char *new_[N];
    for (int i = 0; i < N; i++) { snprintf(buf[i], sizeof(buf[i]), "f%04d", i); old_[i] = buf[i]; }

    // On supprime tout le bloc [10, N-2] : le seul survivant sous le focus est le dernier.
    int nn = 0;
    for (int i = 0; i < N; i++) if (i < 10 || i == N - 1) new_[nn++] = buf[i];
    CHECK(nn == 11);
    CHECK(files_refocus(old_, N, 500, new_, nn) == 10);        // -> "f3999", le dernier
    CHECK(files_refocus(old_, N, 5,   new_, nn) == 5);         // toujours la : inchange

    // Aucun survivant du tout.
    const char *none[] = { "zzz" };
    CHECK(files_refocus(old_, N, 500, none, 1) == -1);
}

// files_sort_indices_ex (sans etat partage, utilise par le fil de lecture) doit rendre EXACTEMENT
// l'ordre de files_sort_indices : l'ordre calcule en fond remplace un tri de l'interface, il ne
// peut pas en differer d'une ligne.
static void test_sort_ex_same(void) {
    enum { N = 60 };
    static char nb[N][24];
    static FileEntry fe[N];
    static const char *stem[] = { "photo", "Photo", "été", "Zèbre", "a10", "a9", "_tmp", "readme" };
    for (int i = 0; i < N; i++) {
        snprintf(nb[i], sizeof(nb[i]), "%s %d", stem[i % 8], (i * 37) % 23);
        memset(&fe[i], 0, sizeof(fe[i]));
        fe[i].name = nb[i]; fe[i].is_dir = (i % 5 == 0);
        fe[i].mtime = (unsigned long long)((i * 7919) % 13); fe[i].size = (unsigned long long)((i * 104729) % 17);
        fe[i].ctime = fe[i].mtime; fe[i].atime = fe[i].mtime;
    }
    FileList fl = { fe, N, 0, 0, NULL };
    const SortCol cols[] = { SORT_NAME, SORT_DATE, SORT_SIZE, SORT_DATECREATED };
    int same = 1;
    for (int c = 0; c < 4; c++)
        for (int desc = 0; desc < 2; desc++) {
            int a[N], b[N];
            for (int i = 0; i < N; i++) a[i] = b[i] = i;
            int dord = files_dir_order_for(cols[c], desc);
            files_set_dir_order(dord);
            files_sort_indices(&fl, a, N, cols[c], desc);
            files_sort_indices_ex(&fl, b, N, cols[c], desc, dord);
            same &= memcmp(a, b, sizeof(a)) == 0;
        }
    CHECK(same);
    files_set_dir_order(0);
}

// Cles gardees + fusion (files_keys_extend, files_order_merge) : sur un listing ou des entrees
// ont ete retirees et d'autres ajoutees, l'ordre obtenu SANS retrier doit etre exactement celui
// d'un tri complet -- c'est ce qui permet d'appliquer un ajout sans relire ni retrier.
static void test_order_merge(void) {
    enum { N = 80, ADD = 9 };
    static char ob[N][24], ab[ADD][24];
    static FileEntry oe[N], ne_[N + ADD];
    static const char *stem[] = { "photo", "Été", "zèbre", "a10", "a9", "_x", "Readme", "b" };
    for (int i = 0; i < N; i++) {
        snprintf(ob[i], sizeof(ob[i]), "%s %d", stem[i % 8], (i * 31) % 41);
        memset(&oe[i], 0, sizeof(oe[i]));
        oe[i].name = ob[i]; oe[i].is_dir = (i % 7 == 0); oe[i].mtime = (unsigned long long)((i * 13) % 17);
    }
    for (int k = 0; k < ADD; k++) snprintf(ab[k], sizeof(ab[k]), "%s nouveau %d", stem[(k * 3) % 8], k);
    FileList ol = { oe, N, 0, 0, NULL };
    const SortCol cols[] = { SORT_NAME, SORT_DATE };
    int all_ok = 1;
    for (int c = 0; c < 2; c++)
        for (int desc = 0; desc < 2; desc++) {
            SortCol sc = cols[c];
            int dord = files_dir_order_for(sc, desc);
            Arena a = arena_create(16 * 1024 * 1024);
            int *order = arena_push_array(&a, int, N);
            for (int i = 0; i < N; i++) order[i] = i;
            FileSortKeys ok_;
            CHECK(files_sort_indices_keep(&ol, order, N, sc, desc, dord, &a, &ok_));
            // Listing neuf : on retire une entree sur 5, puis on ajoute ADD noms.
            int new_of_old[N], old_of_new[N + ADD], w = 0;
            for (int i = 0; i < N; i++) {
                new_of_old[i] = -1;
                if (i % 5 == 2) continue;
                ne_[w] = oe[i]; old_of_new[w] = i; new_of_old[i] = w; w++;
            }
            for (int k = 0; k < ADD; k++) {
                memset(&ne_[w], 0, sizeof(ne_[w]));
                ne_[w].name = ab[k]; ne_[w].is_dir = (k % 4 == 0); ne_[w].mtime = (unsigned long long)(k % 17);
                old_of_new[w] = -1; w++;
            }
            FileList nl = { ne_, w, 0, 0, NULL };
            int base[N], addl[N + ADD], m = 0, kk = 0;
            for (int j = 0; j < N; j++) if (new_of_old[order[j]] >= 0) base[m++] = new_of_old[order[j]];
            for (int i = 0; i < w; i++) if (old_of_new[i] < 0) addl[kk++] = i;
            FileSortKeys nk;
            memset(&nk, 0, sizeof(nk));
            if (sc == SORT_NAME) CHECK(files_keys_extend(&nk, &a, &nl, old_of_new, &ok_));
            int merged[N + ADD], full[N + ADD];
            CHECK(files_order_merge(&nl, base, m, addl, kk, sc, desc, dord, sc == SORT_NAME ? &nk : NULL, merged));
            for (int i = 0; i < w; i++) full[i] = i;
            files_sort_indices_ex(&nl, full, w, sc, desc, dord);
            all_ok &= memcmp(merged, full, sizeof(int) * (size_t)w) == 0;
            arena_destroy(&a);
        }
    CHECK(all_ok);
}

// FileNameMap : retrouver une entree par son nom en temps constant (report des modifications).
static void test_namemap(void) {
    FileEntry ent[4];
    memset(ent, 0, sizeof(ent));
    const char *nm[4] = { "a.txt", "B.TXT", "dossier", "zz" };
    for (int i = 0; i < 4; i++) ent[i].name = nm[i];
    FileList fl = { ent, 4, 0, 0, NULL };
    FileNameMap m;
    memset(&m, 0, sizeof(m));
    CHECK(files_namemap_build(&m, &fl));
    CHECK(files_namemap_find(&m, "a.txt") == 0);
    CHECK(files_namemap_find(&m, "zz") == 3);
    CHECK(files_namemap_find(&m, "b.txt") == -1);   // exacte : la casse compte
    CHECK(files_namemap_find(&m, "absent") == -1);
    CHECK(m.entries == ent && m.count == 4);
    files_namemap_free(&m);
    CHECK(files_namemap_find(&m, "a.txt") == -1);   // liberee : plus rien
    FileList vide = { NULL, 0, 0, 0, NULL };
    CHECK(files_namemap_build(&m, &vide));
    CHECK(files_namemap_find(&m, "a.txt") == -1);

    enum { N = 30000 };
    static char vb[N][16];
    static FileEntry ve[N];
    for (int i = 0; i < N; i++) { snprintf(vb[i], sizeof(vb[i]), "n%05d", i); memset(&ve[i], 0, sizeof(ve[i])); ve[i].name = vb[i]; }
    FileList vl = { ve, N, 0, 0, NULL };
    CHECK(files_namemap_build(&m, &vl));
    int ok = 1;
    for (int i = 0; i < N; i += 97) ok &= files_namemap_find(&m, vb[i]) == i;
    CHECK(ok);
    files_namemap_free(&m);
}

// files_select_names : la selection d'avant un refresh, retrouvee par nom en un passage.
static void test_select_names(void) {
    FileEntry ent[5];
    memset(ent, 0, sizeof(ent));
    const char *nm[5] = { "a.txt", "b.txt", "c.txt", "d.txt", "e.txt" };
    for (int i = 0; i < 5; i++) ent[i].name = nm[i];
    FileList fl = { ent, 5, 0, 0, NULL };

    const char *want[] = { "d.txt", "zz.txt", "a.txt" };      // un absent : ignore
    CHECK(files_select_names(&fl, want, 3) == 2);
    CHECK(ent[0].selected && !ent[1].selected && !ent[2].selected && ent[3].selected && !ent[4].selected);
    CHECK(files_select_names(&fl, want, 3) == 0);              // deja marques : rien de neuf
    CHECK(ent[0].selected && ent[3].selected);                 // et rien d'efface
    const char *casse[] = { "B.TXT" };                         // comparaison EXACTE, comme le focus
    CHECK(files_select_names(&fl, casse, 1) == 0);
    CHECK(files_select_names(&fl, want, 0) == 0);
    CHECK(files_select_names(NULL, want, 3) == 0);

    // Volume : tout selectionne dans une grande liste -- le cas qui etait quadratique.
    enum { N = 20000 };
    static char       vb[N][16];
    static FileEntry  ve[N];
    static const char *vn[N];
    for (int i = 0; i < N; i++) {
        snprintf(vb[i], sizeof(vb[i]), "f%05d", i);
        memset(&ve[i], 0, sizeof(ve[i])); ve[i].name = vb[i];
        vn[N - 1 - i] = vb[i];                                 // ordre inverse : l'ordre ne compte pas
    }
    FileList vl = { ve, N, 0, 0, NULL };
    CHECK(files_select_names(&vl, vn, N) == N);
    int all = 1;
    for (int i = 0; i < N; i++) all &= ve[i].selected;
    CHECK(all);
}

static void test_prof_frame(void) {
    prof_reset();
    CHECK(prof_frames() == 0);
    CHECK(prof_avg(PROF_BUILD) == 0.0f);   // aucun echantillon : pas de division par zero

    prof_add(PROF_BUILD, 4.0);
    prof_frame_end();
    CHECK(prof_frames() == 1);
    CHECK(prof_avg(PROF_BUILD)  == 4.0f);
    CHECK(prof_peak(PROF_BUILD) == 4.0f);
    CHECK(prof_last(PROF_BUILD) == 4.0f);

    // Deux appels sur la meme phase s'ADDITIONNENT dans la frame courante.
    prof_add(PROF_BUILD, 1.0);
    prof_add(PROF_BUILD, 2.0);
    prof_frame_end();
    CHECK(prof_last(PROF_BUILD) == 3.0f);
    CHECK(prof_avg(PROF_BUILD)  == 3.5f);   // (4 + 3) / 2

    // Un delta negatif (horloge non monotone) est ignore, pas compte a l'envers.
    prof_reset();
    prof_add(PROF_DRAW, -5.0);
    prof_frame_end();
    CHECK(prof_avg(PROF_DRAW) == 0.0f);
}

static void test_prof_window(void) {
    prof_reset();

    for (int i = 0; i < PROF_WINDOW; i++) { prof_add(PROF_PRESENT, 1.0); prof_frame_end(); }
    CHECK(prof_frames() == PROF_WINDOW);
    CHECK(prof_peak(PROF_PRESENT) == 1.0f);

    prof_add(PROF_PRESENT, 100.0);
    prof_frame_end();
    CHECK(prof_frames() == PROF_WINDOW);          // la fenetre ne grandit plus
    CHECK(prof_peak(PROF_PRESENT) == 100.0f);

    // Le point cle : la lenteur doit SORTIR de la fenetre. Sans ca le pic resterait affiche
    // indefiniment et on chasserait un ralentissement deja disparu.
    for (int i = 0; i < PROF_WINDOW; i++) { prof_add(PROF_PRESENT, 1.0); prof_frame_end(); }
    CHECK(prof_peak(PROF_PRESENT) == 1.0f);
    CHECK(prof_avg(PROF_PRESENT)  == 1.0f);
}

static void test_prof_coverage(void) {
    prof_reset();
    prof_add(PROF_BUILD,   2.0);
    prof_add(PROF_DRAW,    1.0);
    prof_add(PROF_PRESENT, 0.5);
    prof_add(PROF_TOTAL,   5.0);   // plus que la somme : 1,5 ms non couvertes
    prof_frame_end();

    // prof_covered somme les phases SANS le total -- sinon le total se compterait lui-meme,
    // l'ecart serait toujours nul, et il masquerait exactement ce qu'on cherche a voir.
    CHECK(prof_covered() == 3.5f);
    CHECK(prof_avg(PROF_TOTAL) == 5.0f);
}

// unc_split : decoupage "\\serveur\partage". Le piege est le prefixe : le serveur doit
// GARDER ses deux antislashs (les API reseau veulent "\\serveur", pas "serveur"), et une racine
// sans partage ("\\serveur" seul) n'est pas une forme valide -- il n'y a rien a monter.
static void test_unc_split(void) {
    char s[128]; const char *sh;

    CHECK(unc_split("\\\\nas\\photos", s, sizeof(s), &sh) == 1);
    CHECK(strcmp(s, "\\\\nas") == 0);
    CHECK(strcmp(sh, "photos") == 0);

    // Sous-chemin : tout ce qui suit le premier antislash reste dans la part "partage".
    CHECK(unc_split("\\\\srv\\pub\\docs", s, sizeof(s), &sh) == 1);
    CHECK(strcmp(s, "\\\\srv") == 0);
    CHECK(strcmp(sh, "pub\\docs") == 0);

    // Formes refusees : serveur seul, antislash final sans nom, chemin local, chaine vide.
    CHECK(unc_split("\\\\serveur", s, sizeof(s), &sh) == 0);
    CHECK(s[0] == 0 && sh[0] == 0);
    CHECK(unc_split("\\\\serveur\\", s, sizeof(s), &sh) == 0);
    CHECK(unc_split("C:\\Windows", s, sizeof(s), &sh) == 0);
    CHECK(unc_split("", s, sizeof(s), &sh) == 0);

    // unc_is_server : un serveur seul, avec ou sans antislash final ; ni un partage, ni un
    // chemin local, ni les prefixes \\?\ et \\.\ (chemins longs, peripheriques).
    CHECK(unc_is_server("\\\\wsl.localhost"));
    CHECK(unc_is_server("\\\\nas\\"));
    CHECK(!unc_is_server("\\\\nas\\photos"));
    CHECK(!unc_is_server("\\\\"));
    CHECK(!unc_is_server("\\\\?\\C:\\x"));
    CHECK(!unc_is_server("\\\\.\\pipe"));
    CHECK(!unc_is_server("C:\\"));
    CHECK(!unc_is_server(NULL));

    // Troncature : un nom de serveur plus long que le tampon doit couper, pas deborder.
    char tiny[6];
    CHECK(unc_split("\\\\serveur-tres-long\\p", tiny, sizeof(tiny), &sh) == 1);
    CHECK(strlen(tiny) == 5 && strcmp(tiny, "\\\\ser") == 0);

    // unc_is_root : serveur seul ou racine d'un partage -- la ou un refus veut dire "identifiant
    // attendu". Un dossier plus profond n'en est pas une, ni les prefixes \\?\ et \\.\.
    CHECK(unc_is_root("\\\\nas"));
    CHECK(unc_is_root("\\\\nas\\"));
    CHECK(unc_is_root("\\\\nas\\photos"));
    CHECK(unc_is_root("\\\\nas\\photos\\"));
    CHECK(!unc_is_root("\\\\nas\\photos\\2026"));
    CHECK(!unc_is_root("\\\\?\\C:\\x"));
    CHECK(!unc_is_root("\\\\.\\pipe"));
    CHECK(!unc_is_root("C:\\"));
    CHECK(!unc_is_root(""));

    // Cible de connexion : racine du partage, ou IPC$ pour un serveur seul ; nom nu du serveur.
    {
        char t[64], hst[32];
        CHECK(unc_connect_target("\\\\nas", t, 64, hst, 32));
        CHECK(strcmp(t, "\\\\nas\\IPC$") == 0 && strcmp(hst, "nas") == 0);
        CHECK(unc_connect_target("\\\\nas\\", t, 64, hst, 32));
        CHECK(strcmp(t, "\\\\nas\\IPC$") == 0);
        CHECK(unc_connect_target("\\\\nas\\photos", t, 64, hst, 32));
        CHECK(strcmp(t, "\\\\nas\\photos") == 0 && strcmp(hst, "nas") == 0);
        CHECK(unc_connect_target("\\\\nas\\photos\\2026\\juin", t, 64, hst, 32));
        CHECK(strcmp(t, "\\\\nas\\photos") == 0);
        CHECK(!unc_connect_target("\\\\?\\C:\\x", t, 64, hst, 32) && t[0] == 0 && hst[0] == 0);
        CHECK(!unc_connect_target("\\\\.\\pipe", t, 64, hst, 32));
        CHECK(!unc_connect_target("C:\\", t, 64, hst, 32));
        CHECK(!unc_connect_target("\\\\", t, 64, hst, 32));
        CHECK(!unc_connect_target("\\\\nas\\photos", t, 8, hst, 32) && t[0] == 0);   // trop long : refuse
    }
}

// neterr_kind : un code Windows -> la cause qu'on explique. Les codes sont ceux RELEVES sur une
// vraie machine (cf. neterr.h). Le piege : un code inconnu n'est pas "rien" -- c'est un echec
// sans nom, que l'ecran doit encore montrer (NETERR_OTHER) ; seul 0 veut dire "pas d'erreur".
static void test_neterr_kind(void) {
    CHECK_EQ((int)neterr_kind(0),            (int)NETERR_NONE);
    CHECK_EQ((int)neterr_kind(1272),         (int)NETERR_GUEST);     // invite bloque
    CHECK_EQ((int)neterr_kind(0x80090006UL), (int)NETERR_SIGNING);   // "Signature non valide"
    CHECK_EQ((int)neterr_kind(0xC000A000UL), (int)NETERR_SIGNING);   // le meme, en NTSTATUS
    CHECK_EQ((int)neterr_kind(384),          (int)NETERR_SMB1);
    CHECK_EQ((int)neterr_kind(5),            (int)NETERR_DENIED);    // serveur qui veut un identifiant
    CHECK_EQ((int)neterr_kind(1326),         (int)NETERR_LOGIN);     // identifiant refuse
    CHECK_EQ((int)neterr_kind(1219),         (int)NETERR_CONFLICT);
    CHECK_EQ((int)neterr_kind(1203),         (int)NETERR_NOHOST);    // serveur inexistant (WNet)
    CHECK_EQ((int)neterr_kind(53),           (int)NETERR_NOHOST);    // ... (chemin)
    CHECK_EQ((int)neterr_kind(67),           (int)NETERR_NOSHARE);
    CHECK_EQ((int)neterr_kind(64),           (int)NETERR_DROPPED);
    CHECK_EQ((int)neterr_kind(3),            (int)NETERR_OTHER);     // chemin absent : sans nom ici
    CHECK_EQ((int)neterr_kind(123456),       (int)NETERR_OTHER);
}

// share_is_folder : ce qu'on retient de l'enumeration d'un serveur. Le piege est que le type
// melange un type de BASE (bits faibles) et des DRAPEAUX (bits forts) : un partage
// d'administration est un DISQUE, il ne se distingue que par son bit SPECIAL.
static void test_share_is_folder(void) {
    CHECK(share_is_folder(0x00000000u) == 1);   // partage de dossier ordinaire

    CHECK(share_is_folder(0x00000001u) == 0);   // file d'impression
    CHECK(share_is_folder(0x00000002u) == 0);   // peripherique
    CHECK(share_is_folder(0x00000003u) == 0);   // canal IPC

    // C$ / ADMIN$ : type de base DISQUE, mais drapeau SPECIAL -> ecartes.
    CHECK(share_is_folder(0x80000000u) == 0);
    // IPC$ : IPC *et* SPECIAL.
    CHECK(share_is_folder(0x80000003u) == 0);

    // Un partage TEMPORAIRE reste un vrai dossier : on le garde.
    CHECK(share_is_folder(0x40000000u) == 1);
    // ...mais temporaire ET special reste ecarte.
    CHECK(share_is_folder(0xC0000000u) == 0);
}

// netloc : saisie d'un emplacement reseau a la main. La validation est PURE -- on ne teste
// pas l'existence du chemin, ce serait un aller-retour reseau bloquant sous les doigts.
static void test_netloc_normalize(void) {
    char out[1024];

    netloc_normalize("  \\\\nas\\photos  ", out, sizeof(out));
    CHECK_STR(out, "\\\\nas\\photos");

    // L'utilisateur tape souvent des slashs : on les accepte.
    netloc_normalize("//nas/photos", out, sizeof(out));
    CHECK_STR(out, "\\\\nas\\photos");

    // Antislashs de fin retires, mais JAMAIS les deux de tete.
    netloc_normalize("\\\\nas\\photos\\\\", out, sizeof(out));
    CHECK_STR(out, "\\\\nas\\photos");
    netloc_normalize("\\\\", out, sizeof(out));
    CHECK_STR(out, "\\\\");

    // Separateur double au milieu : coquille de frappe, absorbee.
    netloc_normalize("\\\\nas\\\\photos", out, sizeof(out));
    CHECK_STR(out, "\\\\nas\\photos");
}

static void test_netloc_valid(void) {
    CHECK(netloc_path_valid("\\\\nas\\photos") == 1);
    CHECK(netloc_path_valid("\\\\nas\\pub\\2026") == 1);

    CHECK(netloc_path_valid("\\\\nas") == 0);          // serveur sans partage
    CHECK(netloc_path_valid("\\\\") == 0);
    CHECK(netloc_path_valid("C:\\Windows") == 0);      // chemin local
    CHECK(netloc_path_valid("nas\\photos") == 0);      // pas de prefixe UNC
    CHECK(netloc_path_valid("") == 0);
    CHECK(netloc_path_valid("\\\\nas\\*") == 0);       // joker
    CHECK(netloc_path_valid("\\\\nas\\a?b") == 0);
}

static void test_netloc_add(void) {
    g_nl_n = 0;

    CHECK(netloc_add("  //nas/photos/  ") == 1);       // normalise avant d'ajouter
    CHECK_EQ(g_nl_n, 1);
    CHECK_STR(g_nl[0].path, "\\\\nas\\photos");
    CHECK_STR(g_nl[0].label, "photos (nas)");

    CHECK(netloc_add("\\\\NAS\\PHOTOS") == 0);         // doublon, casse ignoree
    CHECK_EQ(g_nl_n, 1);
    CHECK(netloc_add("\\\\nas") == 0);                 // invalide
    CHECK_EQ(g_nl_n, 1);

    // Un sous-dossier se nomme par son DERNIER composant, pas par le partage.
    CHECK(netloc_add("\\\\srv\\pub\\2026") == 1);
    CHECK_STR(g_nl[1].label, "2026 (srv)");

    netloc_remove(0);
    CHECK_EQ(g_nl_n, 1);
    CHECK_STR(g_nl[0].path, "\\\\srv\\pub\\2026");     // le suivant a bien glisse
    netloc_remove(5);                                  // hors bornes : sans effet
    CHECK_EQ(g_nl_n, 1);
    g_nl_n = 0;
}

// Les quatre etats que le scan doit savoir distinguer. Test d'INTEGRATION : le diagnostic
// interroge le systeme de fichiers, il n'y a rien de pur a isoler. On travaille dans le dossier
// temporaire, sur des noms prefixes fc_test_.
static void test_scan_status(void) {
    char tmp[MAX_PATH], vide[MAX_PATH], mort[MAX_PATH], plein[MAX_PATH];
    GetTempPathA(MAX_PATH, tmp);

    snprintf(vide,  sizeof(vide),  "%sfc_test_vide", tmp);
    snprintf(plein, sizeof(plein), "%sfc_test_plein", tmp);
    snprintf(mort,  sizeof(mort),  "%sfc_test_plein\\jamais_creee", tmp);
    RemoveDirectoryA(vide); RemoveDirectoryA(plein);
    CHECK(CreateDirectoryA(vide,  NULL) != 0);
    CHECK(CreateDirectoryA(plein, NULL) != 0);
    { char f[MAX_PATH]; snprintf(f, sizeof(f), "%s\\a.txt", plein);
      FILE *fp = NULL; fopen_s(&fp, f, "wb"); CHECK(fp != NULL); if (fp) fclose(fp); }

    Arena ea = arena_create(1 << 20), sa = arena_create(1 << 20);

    // Dossier vide : zero entree ET succes. C'est la seule combinaison qui autorise a
    // afficher "ce dossier est vide".
    FileList l = files_scan(&ea, &sa, vide);
    CHECK_EQ(l.count, 0);
    CHECK_EQ((int)l.status, (int)SCAN_OK);

    // Dossier lisible : succes, sans se laisser distraire par le contenu.
    l = files_scan(&ea, &sa, plein);
    CHECK_EQ(l.count, 1);
    CHECK_EQ((int)l.status, (int)SCAN_OK);

    // Absent alors que son PARENT vit : supprime, pas injoignable.
    l = files_scan(&ea, &sa, mort);
    CHECK_EQ(l.count, 0);
    CHECK_EQ((int)l.status, (int)SCAN_GONE);

    // Le dossier lui-meme efface pendant qu'on le regarde : meme verdict.
    RemoveDirectoryA(vide);
    l = files_scan(&ea, &sa, vide);
    CHECK_EQ((int)l.status, (int)SCAN_GONE);

    // Lettre de lecteur sans volume : personne n'a rien supprime, c'est indisponible.
    // On cherche une lettre libre plutot que d'en coder une : "Z:" est parfois montee.
    {
        DWORD mask = GetLogicalDrives();
        char libre[8] = { 0 };
        for (int i = 25; i >= 3; i--)                    // de Z: a D:, A:/B:/C: exclus
            if (!(mask & (1u << i))) { snprintf(libre, sizeof(libre), "%c:\\", 'A' + i); break; }
        if (libre[0]) {
            char sous[MAX_PATH];
            snprintf(sous, sizeof(sous), "%sdossier", libre);
            l = files_scan(&ea, &sa, sous);
            CHECK_EQ((int)l.status, (int)SCAN_UNAVAILABLE);
        }
    }

    // Dossier qui EXISTE mais dont la lecture est refusee. On n'affirme pas SCAN_DENIED : le
    // test peut tourner en session elevee, et il serait alors lisible. L'invariant qui tient
    // dans les deux cas est le seul qui compte ici -- ne JAMAIS annoncer disparu ce qui est la.
    {
        const char *svi = "C:\\System Volume Information";
        DWORD at = GetFileAttributesA(svi);
        if (at != INVALID_FILE_ATTRIBUTES && (at & FILE_ATTRIBUTE_DIRECTORY)) {
            l = files_scan(&ea, &sa, svi);
            CHECK((int)l.status != (int)SCAN_GONE);
            CHECK((int)l.status != (int)SCAN_UNAVAILABLE);
        }
    }

    arena_destroy(&ea); arena_destroy(&sa);
    { char f[MAX_PATH]; snprintf(f, sizeof(f), "%s\\a.txt", plein); remove(f); }
    RemoveDirectoryA(plein);
}

// Fil d'Ariane : retirer un segment qui a disparu. Le piege est la comparaison de prefixe --
// "C:\testX" n'est PAS dans "C:\test" -- et le refus de couper tant qu'on se tient dans le mort.
static void test_crumb_cut(void) {
    // Frontiere de segment : un prefixe commun ne suffit pas.
    CHECK(files_path_within("C:\\test\\a", "C:\\test"));
    CHECK(files_path_within("C:\\test",    "C:\\test"));
    CHECK(files_path_within("C:\\test",    "C:\\test\\"));    // separateur final indifferent
    CHECK(files_path_within("c:\\TEST\\a", "C:\\test"));      // casse ignoree
    CHECK(files_path_within("C:\\test",    "C:\\"));          // racine
    CHECK(!files_path_within("C:\\testX",  "C:\\test"));      // LE piege
    CHECK(!files_path_within("C:\\tes",    "C:\\test"));
    CHECK(!files_path_within("C:\\autre",  "C:\\test"));

    // Le dossier mort quitte le fil, avec tout ce qui etait en dessous.
    CHECK_EQ(files_crumb_cut("C:\\test\\mort",       "C:\\test\\mort", "C:\\test"), 7);
    CHECK_EQ(files_crumb_cut("C:\\test\\mort\\sous", "C:\\test\\mort", "C:\\test"), 7);
    CHECK_EQ(files_crumb_cut("C:\\a\\b",             "C:\\a\\b",       "C:\\a"),    4);

    // On s'y tient encore : le fil doit continuer de le montrer, il decrit ou on EST.
    CHECK_EQ(files_crumb_cut("C:\\test\\mort", "C:\\test\\mort", "C:\\test\\mort"), -1);
    CHECK_EQ(files_crumb_cut("C:\\test\\mort\\sous", "C:\\test\\mort", "C:\\test\\mort\\sous"), -1);

    // Fils qui ne passent pas par le mort.
    CHECK_EQ(files_crumb_cut("C:\\testX\\a", "C:\\test",       "C:\\"), -1);
    CHECK_EQ(files_crumb_cut("C:\\autre",    "C:\\test",       "C:\\"), -1);
    CHECK_EQ(files_crumb_cut("C:\\a",        "C:\\a\\b",       "C:\\"), -1);   // mort plus profond
    CHECK_EQ(files_crumb_cut("",             "C:\\test",       "C:\\"), -1);
    CHECK_EQ(files_crumb_cut("C:\\test\\a",  "",               "C:\\"), -1);

    // Jamais plus court que le dossier courant, meme si le mort est plus haut : le fil doit
    // au minimum decrire le listing affiche.
    CHECK_EQ(files_crumb_cut("C:\\a\\b\\c", "C:\\a\\b", "C:\\a\\b\\c"), -1);
}

static void test_labelcolor(void) {
    CHECK_EQ(labelcolor_get("C:\\test\\a.txt"), 0u);        // rien de pose

    labelcolor_set("C:\\test\\a.txt", 0xFFE0544F);
    CHECK_EQ(labelcolor_get("C:\\test\\a.txt"), 0xFFE0544Fu);
    // Meme fichier ecrit autrement : la casse et le sens des separateurs ne changent pas
    // l'identite d'un chemin sous Windows.
    CHECK_EQ(labelcolor_get("c:\\TEST\\A.TXT"), 0xFFE0544Fu);
    CHECK_EQ(labelcolor_get("C:/test/a.txt"),   0xFFE0544Fu);
    // Un prefixe n'est pas le chemin : la cle est exacte, pas "commence par".
    CHECK_EQ(labelcolor_get("C:\\test\\a.txt2"), 0u);
    CHECK_EQ(labelcolor_get("C:\\test\\a.tx"),   0u);

    labelcolor_set("C:\\test\\a.txt", 0xFF4E9BE8);          // re-poser remplace
    CHECK_EQ(labelcolor_get("C:\\test\\a.txt"), 0xFF4E9BE8u);
    labelcolor_set("C:\\test\\a.txt", 0);                   // retirer
    CHECK_EQ(labelcolor_get("C:\\test\\a.txt"), 0u);
    labelcolor_set("C:\\test\\absent.txt", 0);              // retirer ce qui n'existe pas

    // LE piege de l'adressage ouvert : un retrait qui laisserait un trou couperait la chaine de
    // sondage, et les entrees POSEES APRES deviendraient introuvables. On en pose donc un lot,
    // on en retire un au milieu, et on verifie que tous les autres repondent encore.
    enum { N = 200 };
    char p[64];
    for (int i = 0; i < N; i++) {
        snprintf(p, sizeof(p), "C:\\lot\\f%d.txt", i);
        labelcolor_set(p, 0xFF000000u | (unsigned)(i + 1));
    }
    for (int i = 0; i < N; i += 3) {
        snprintf(p, sizeof(p), "C:\\lot\\f%d.txt", i);
        labelcolor_set(p, 0);
    }
    int ok = 1;
    for (int i = 0; i < N; i++) {
        snprintf(p, sizeof(p), "C:\\lot\\f%d.txt", i);
        unsigned want = (i % 3 == 0) ? 0u : (0xFF000000u | (unsigned)(i + 1));
        if (labelcolor_get(p) != want) ok = 0;
    }
    CHECK(ok);

    // Le parcours de persistance voit exactement ce qui reste.
    int seen = 0;
    for (int s = 0, n = labelcolor_slots(); s < n; s++)
        if (labelcolor_path_at(s)) seen++;
    CHECK_EQ(seen, N - (N + 2) / 3);

    for (int i = 0; i < N; i++) {   // on rend la table propre aux tests suivants
        snprintf(p, sizeof(p), "C:\\lot\\f%d.txt", i);
        labelcolor_set(p, 0);
    }
}

// Raccourci de lecture : "ABCD" == les positions de idx pointent sur A, B, C, D.
static void order_str(const FileList *l, const int *idx, int n, char *out) {
    for (int i = 0; i < n; i++) out[i] = l->entries[idx[i]].name[0];
    out[n] = 0;
}

static void test_itemorder_shift(void) {
    Arena a = arena_create(1 << 16);
    FileList l;
    l.count = 4;
    l.entries = arena_push_array(&a, FileEntry, 4);
    set_entry(&l.entries[0], "A", 0);
    set_entry(&l.entries[1], "B", 0);
    set_entry(&l.entries[2], "C", 0);
    set_entry(&l.entries[3], "D", 0);
    char s[8];

    // LE cas demande : B et C descendent d'un bloc, c'est D qui les enjambe.
    { int idx[4] = {0,1,2,3}; unsigned char sel[4] = {0,1,1,0};
      CHECK(itemorder_shift(idx, sel, 4, +1));
      order_str(&l, idx, 4, s); CHECK_STR(s, "ADBC"); }

    // Et retour.
    { int idx[4] = {0,3,1,2}; unsigned char sel[4] = {0,1,1,0};
      CHECK(itemorder_shift(idx, sel, 4, -1));
      order_str(&l, idx, 4, s); CHECK_STR(s, "ABCD"); }

    // Un seul element.
    { int idx[4] = {0,1,2,3}; unsigned char sel[4] = {0,0,1,0};
      CHECK(itemorder_shift(idx, sel, 4, -1));
      order_str(&l, idx, 4, s); CHECK_STR(s, "ACBD"); }

    // Bloc colle au bord : il ne bouge pas, et le dire est le seul retour honnete.
    { int idx[4] = {0,1,2,3}; unsigned char sel[4] = {1,1,0,0};
      CHECK(!itemorder_shift(idx, sel, 4, -1));
      order_str(&l, idx, 4, s); CHECK_STR(s, "ABCD"); }
    { int idx[4] = {0,1,2,3}; unsigned char sel[4] = {0,0,1,1};
      CHECK(!itemorder_shift(idx, sel, 4, +1));
      order_str(&l, idx, 4, s); CHECK_STR(s, "ABCD"); }

    // Deux blocs disjoints descendent CHACUN d'un cran, sans fusionner : A B* C D* -> A C B D
    // en surface, mais D est deja en bas, donc seul B bouge.
    { int idx[4] = {0,1,2,3}; unsigned char sel[4] = {0,1,0,1};
      CHECK(itemorder_shift(idx, sel, 4, +1));
      order_str(&l, idx, 4, s); CHECK_STR(s, "ACBD"); }

    // Tout selectionne : rien pour enjamber.
    { int idx[4] = {0,1,2,3}; unsigned char sel[4] = {1,1,1,1};
      CHECK(!itemorder_shift(idx, sel, 4, +1)); }
    // Rien de selectionne.
    { int idx[4] = {0,1,2,3}; unsigned char sel[4] = {0,0,0,0};
      CHECK(!itemorder_shift(idx, sel, 4, -1)); }

    arena_destroy(&a);
}

static void test_itemorder_store(void) {
    Arena a = arena_create(1 << 16);
    FileList l;
    l.count = 4;
    l.entries = arena_push_array(&a, FileEntry, 4);
    set_entry(&l.entries[0], "A", 0);
    set_entry(&l.entries[1], "B", 0);
    set_entry(&l.entries[2], "C", 0);
    set_entry(&l.entries[3], "D", 0);
    char s[8];

    CHECK(!itemorder_has("C:\\rang"));
    const char *order[] = { "D", "C", "B", "A" };
    itemorder_set("C:\\rang", order, 4);
    CHECK(itemorder_has("C:\\rang"));
    CHECK(itemorder_has("c:/RANG/"));            // meme dossier ecrit autrement

    // L'ordre range prime sur le tri par colonne : les dossiers d'abord ne s'invitent pas.
    { int idx[4] = {0,1,2,3};
      itemorder_sort("C:\\rang", &l, idx, 4, SORT_NAME, 0);
      order_str(&l, idx, 4, s); CHECK_STR(s, "DCBA"); }

    // Un rang qui ne correspond a rien se saute ; un fichier neuf va EN FIN.
    { const char *ord2[] = { "D", "disparu.txt", "B" };
      itemorder_set("C:\\rang", ord2, 3);
      int idx[4] = {0,1,2,3};
      itemorder_sort("C:\\rang", &l, idx, 4, SORT_NAME, 0);
      order_str(&l, idx, 4, s); CHECK_STR(s, "DBAC"); }   // A et C : queue, ordre normal

    // Un dossier sans ordre range n'est pas touche.
    { int idx[4] = {3,2,1,0};
      itemorder_sort("C:\\autre", &l, idx, 4, SORT_NAME, 0);
      order_str(&l, idx, 4, s); CHECK_STR(s, "DCBA"); }

    itemorder_clear("C:\\rang");
    CHECK(!itemorder_has("C:\\rang"));
    arena_destroy(&a);
}

// Une marque appartient a l'ELEMENT : renommer la deplace, supprimer l'emporte.
static void test_marks_follow_and_die(void) {
    Arena a = arena_create(1 << 16);
    FileList l;
    l.count = 4;
    l.entries = arena_push_array(&a, FileEntry, 4);
    set_entry(&l.entries[0], "A", 0);
    set_entry(&l.entries[1], "B", 0);
    set_entry(&l.entries[2], "C", 0);
    set_entry(&l.entries[3], "D", 0);
    char s[8];

    // --- Renommage : la couleur suit le chemin, le rang suit le nom.
    labelcolor_set("C:\\m\\B", 0xFFE0544F);
    const char *ord[] = { "D", "C", "B", "A" };
    itemorder_set("C:\\m", ord, 4);

    labelcolor_rename("C:\\m\\B", "C:\\m\\B2");
    itemorder_rename("C:\\m", "B", "B2");
    CHECK_EQ(labelcolor_get("C:\\m\\B"),  0u);
    CHECK_EQ(labelcolor_get("C:\\m\\B2"), 0xFFE0544Fu);
    { set_entry(&l.entries[1], "B2", 0);
      int idx[4] = {0,1,2,3};
      itemorder_sort("C:\\m", &l, idx, 4, SORT_NAME, 0);
      order_str(&l, idx, 4, s); CHECK_STR(s, "DCBA"); }   // B2 a garde la 3e place

    // --- Suppression : le listing fait foi. B2 et C n'y sont plus.
    labelcolor_set("C:\\m\\C", 0xFF57B85C);
    const char *reste[] = { "A", "D" };
    CHECK_EQ(labelcolor_prune_dir("C:\\m", reste, 2), 2);
    CHECK_EQ(itemorder_prune("C:\\m", reste, 2), 2);
    CHECK_EQ(labelcolor_get("C:\\m\\B2"), 0u);
    CHECK_EQ(labelcolor_get("C:\\m\\C"),  0u);
    { int idx[2] = {0,3};
      itemorder_sort("C:\\m", &l, idx, 2, SORT_NAME, 0);
      order_str(&l, idx, 2, s); CHECK_STR(s, "DA"); }

    // Un second passage n'a plus rien a retirer : l'elagage ne doit pas etre bavard, sans quoi
    // il redemanderait une ecriture des reglages a chaque scan de chaque dossier.
    CHECK_EQ(labelcolor_prune_dir("C:\\m", reste, 2), 0);
    CHECK_EQ(itemorder_prune("C:\\m", reste, 2), 0);

    // L'elagage s'arrete a la FRONTIERE du dossier : ni les petits-enfants, ni un dossier
    // voisin dont le nom commence pareil.
    labelcolor_set("C:\\m\\sous\\profond.txt", 0xFF4E9BE8);
    labelcolor_set("C:\\mX\\voisin.txt",       0xFFB07BE0);
    CHECK_EQ(labelcolor_prune_dir("C:\\m", reste, 2), 0);
    CHECK_EQ(labelcolor_get("C:\\m\\sous\\profond.txt"), 0xFF4E9BE8u);
    CHECK_EQ(labelcolor_get("C:\\mX\\voisin.txt"),       0xFFB07BE0u);

    // Plus rien de ce qui etait range : l'ordre n'a plus d'objet.
    const char *vide[] = { "zzz" };
    itemorder_prune("C:\\m", vide, 1);
    CHECK(!itemorder_has("C:\\m"));

    labelcolor_set("C:\\m\\sous\\profond.txt", 0);
    labelcolor_set("C:\\mX\\voisin.txt", 0);
    arena_destroy(&a);
}

// ------------------------------------------------------------------------------------------------
// Texte des documents : PDF (pdftext) et Office (officetext).

// Un flux zlib fait de blocs STORED (pas de compresseur ici) : en-tete, bloc final, adler32.
static size_t zlib_stored(const unsigned char *src, size_t n, unsigned char *dst) {
    size_t w = 0;
    dst[w++] = 0x78; dst[w++] = 0x01;
    dst[w++] = 0x01;                                    // BFINAL=1, BTYPE=00
    dst[w++] = (unsigned char)(n & 255); dst[w++] = (unsigned char)(n >> 8);
    dst[w++] = (unsigned char)(~n & 255); dst[w++] = (unsigned char)((~n >> 8) & 255);
    memcpy(dst + w, src, n); w += n;
    unsigned a = 1, b = 0;
    for (size_t i = 0; i < n; i++) { a = (a + src[i]) % 65521; b = (b + a) % 65521; }
    dst[w++] = (unsigned char)(b >> 8); dst[w++] = (unsigned char)b; dst[w++] = (unsigned char)(a >> 8); dst[w++] = (unsigned char)a;
    return w;
}

static void test_pdftext(void) {
    size_t n = 0;
    // 1. Un PDF classique : catalogue, page, police simple re-encodee par /Differences, Tj et TJ
    //    (le recul de -300 vaut un espace, +20 non), /Length par reference.
    const char *pdf1 =
        "%PDF-1.4\n"
        "1 0 obj << /Type /Catalog /Pages 2 0 R >> endobj\n"
        "2 0 obj << /Type /Pages /Kids [3 0 R] /Count 1 >> endobj\n"
        "3 0 obj << /Type /Page /Parent 2 0 R /Resources << /Font << /F1 4 0 R >> >> /Contents 5 0 R >> endobj\n"
        "4 0 obj << /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding << /Differences [200 /eacute] >> >> endobj\n"
        "5 0 obj << /Length 6 0 R >> stream\n"
        "BT /F1 12 Tf 50 700 Td (Bonjour caf\\310) Tj 0 -14 Td [(deux) -300 (mots) 20 (colles)] TJ ET\n"
        "endstream endobj\n"
        "6 0 obj 92 endobj\n"
        "trailer << /Root 1 0 R >>\n%%EOF\n";
    char *t = pdftext_extract((const unsigned char *)pdf1, strlen(pdf1), &n);
    CHECK(t != NULL);
    if (t) { CHECK_STR(t, "Bonjour caf\xC3\xA9\ndeux motscolles"); CHECK_EQ((int)n, (int)strlen(t)); free(t); }

    // 2. Un PDF moderne : police Type0 (codes sur deux octets) avec sa ToUnicode (bfchar, bfrange
    //    simple et en tableau), definie dans un FLUX D'OBJETS ; contenu en FlateDecode ; deux
    //    flux de contenu bout a bout ; Tm change de ligne quand y change.
    unsigned char pdf2[4096]; size_t w = 0;
    #define PUT(s) do { size_t l_ = strlen(s); memcpy(pdf2 + w, s, l_); w += l_; } while (0)
    const char *cmap =
        "/CIDInit /ProcSet findresource begin begincmap\n"
        "1 begincodespacerange <0000> <FFFF> endcodespacerange\n"
        "1 beginbfchar <0001> <0042> endbfchar\n"
        "1 beginbfrange <0002> <0003> <0061> endbfrange\n"
        "1 beginbfrange <0004> <0004> [<00660069>] endbfrange\n"
        "endcmap\n";
    const char *objstm_body = "<< /Type /Font /Subtype /Type0 /ToUnicode 8 0 R >>";
    const char *content1 = "BT /F2 10 Tf 1 0 0 1 20 100 Tm <000100020003> Tj";
    const char *content2 = " 1 0 0 1 20 80 Tm <0004> Tj ET";
    unsigned char z1[256], z2[256];
    size_t z1n = zlib_stored((const unsigned char *)content1, strlen(content1), z1);
    size_t z2n = zlib_stored((const unsigned char *)content2, strlen(content2), z2);
    char hdr[128];
    PUT("%PDF-1.5\n");
    PUT("1 0 obj << /Type /Catalog /Pages 2 0 R >> endobj\n");
    PUT("2 0 obj << /Type /Pages /Kids [3 0 R] /Count 1 >> endobj\n");
    PUT("3 0 obj << /Type /Page /Parent 2 0 R /Resources << /Font << /F2 7 0 R >> >> /Contents [5 0 R 6 0 R] >> endobj\n");
    snprintf(hdr, sizeof(hdr), "5 0 obj << /Length %d /Filter /FlateDecode >> stream\n", (int)z1n); PUT(hdr);
    memcpy(pdf2 + w, z1, z1n); w += z1n;
    PUT("\nendstream endobj\n");
    snprintf(hdr, sizeof(hdr), "6 0 obj << /Length %d /Filter [/FlateDecode] >> stream\n", (int)z2n); PUT(hdr);
    memcpy(pdf2 + w, z2, z2n); w += z2n;
    PUT("\nendstream endobj\n");
    snprintf(hdr, sizeof(hdr), "8 0 obj << /Length %d >> stream\n", (int)strlen(cmap)); PUT(hdr);
    PUT(cmap);
    PUT("endstream endobj\n");
    snprintf(hdr, sizeof(hdr), "9 0 obj << /Type /ObjStm /N 1 /First 4 /Length %d >> stream\n", (int)(4 + strlen(objstm_body))); PUT(hdr);
    PUT("7 0 "); PUT(objstm_body);
    PUT("\nendstream endobj\n");
    PUT("trailer << /Root 1 0 R >>\n%%EOF\n");
    #undef PUT
    t = pdftext_extract(pdf2, w, &n);
    CHECK(t != NULL);
    if (t) { CHECK_STR(t, "Bab\nfi"); free(t); }

    // 3. Pas un PDF ; un PDF sans texte : NULL, pas une chaine vide.
    CHECK(pdftext_extract((const unsigned char *)"bonjour tout le monde", 21, &n) == NULL);
    const char *pdf3 = "%PDF-1.4\n1 0 obj << /Type /Catalog /Pages 2 0 R >> endobj\n"
                       "2 0 obj << /Type /Pages /Kids [3 0 R] /Count 1 >> endobj\n"
                       "3 0 obj << /Type /Page /Parent 2 0 R >> endobj\ntrailer << /Root 1 0 R >>\n";
    CHECK(pdftext_extract((const unsigned char *)pdf3, strlen(pdf3), &n) == NULL);
    // 4. Tronque n'importe ou : jamais de plantage, un resultat ou NULL.
    for (size_t cut = 8; cut < strlen(pdf1); cut += 7) {
        char *tt = pdftext_extract((const unsigned char *)pdf1, cut, &n);
        free(tt);
    }
    for (size_t cut = 8; cut < w; cut += 13) { char *tt = pdftext_extract(pdf2, cut, &n); free(tt); }
    CHECK(1);
}

static void test_officetext(void) {
    size_t n = 0;
    const char *xml =
        "<?xml version=\"1.0\"?><w:document><w:body>"
        "<w:p><w:r><w:t>Bonjour</w:t></w:r><w:r><w:t xml:space=\"preserve\"> le </w:t></w:r>"
        "<w:r><w:t>monde &amp; co</w:t></w:r></w:p>"
        "<w:p><w:r><w:t>Deux</w:t><w:tab/><w:t>col</w:t><w:br/><w:t>&#233;t&#xE9;</w:t></w:r></w:p>"
        "<!-- <w:t>pas ceci</w:t> --></w:body></w:document>";
    char *t = officetext_strip(xml, strlen(xml), &n);
    CHECK(t != NULL);
    if (t) { CHECK_STR(t, "Bonjour le monde & co\nDeux col\n\xC3\xA9t\xC3\xA9"); free(t); }
    CHECK(officetext_is_name("rapport.DOCX")); CHECK(officetext_is_name("a.xlsx")); CHECK(officetext_is_name("a.pptx"));
    CHECK(!officetext_is_name("a.doc")); CHECK(!officetext_is_name("a.zip")); CHECK(!officetext_is_name(NULL));
    CHECK(officetext_strip("<a></a>", 7, &n) == NULL);

    // Un docx forge : une archive stored avec le seul word/document.xml.
    ZBuf z = {0};
    const char *name = "word/document.xml";
    unsigned int len = (unsigned int)strlen(xml), crc = zip_crc32(xml, len);
    unsigned int lho = z.n;
    zb32(&z, 0x04034B50); zb16(&z, 20); zb16(&z, 1u << 11); zb16(&z, 0);
    zb16(&z, 0); zb16(&z, 0x2921); zb32(&z, crc); zb32(&z, len); zb32(&z, len);
    zb16(&z, (unsigned)strlen(name)); zb16(&z, 0);
    zbs(&z, name); zbs(&z, xml);
    unsigned int cd_off = z.n;
    zb32(&z, 0x02014B50); zb16(&z, 20); zb16(&z, 20); zb16(&z, 1u << 11); zb16(&z, 0);
    zb16(&z, 0); zb16(&z, 0x2921); zb32(&z, crc); zb32(&z, len); zb32(&z, len);
    zb16(&z, (unsigned)strlen(name)); zb16(&z, 0); zb16(&z, 0); zb16(&z, 0); zb16(&z, 0); zb32(&z, 0);
    zb32(&z, lho); zbs(&z, name);
    unsigned int cd_size = z.n - cd_off;
    zb32(&z, 0x06054B50); zb16(&z, 0); zb16(&z, 0); zb16(&z, 1); zb16(&z, 1);
    zb32(&z, cd_size); zb32(&z, cd_off); zb16(&z, 0);
    char path[MAX_PATH];
    GetTempPathA(MAX_PATH, path);
    strcat_s(path, sizeof(path), "fc_test_office.docx");
    FILE *f = NULL; fopen_s(&f, path, "wb"); CHECK(f != NULL);
    if (f) { fwrite(z.b, 1, z.n, f); fclose(f); }
    t = officetext_extract(path, &n);
    CHECK(t != NULL);
    if (t) { CHECK_STR(t, "Bonjour le monde & co\nDeux col\n\xC3\xA9t\xC3\xA9"); free(t); }
    // ...et la chaine complete : grep_load_text le reconnait a son nom et a sa signature.
    {   size_t gn = 0; int err = 0;
        char *g = grep_load_text(path, 0, &gn, &err);
        CHECK(g != NULL);
        if (g) { CHECK(strstr(g, "monde & co") != NULL); free(g); }
    }
    DeleteFileA(path);

    // Le meme docx, mais dont le repertoire central ANNONCE deux Go decompresses. Le texte n'en
    // sort pas (le contenu ne correspond pas) ; ce qu'on verifie, c'est qu'on n'a pas reserve
    // ces deux Go pour le constater : le pic de memoire engagee du processus ne bouge pas.
    {
        ZBuf zb = {0};
        unsigned int big = 0x7FFFFFF0u;
        unsigned int lho2 = zb.n;
        zb32(&zb, 0x04034B50); zb16(&zb, 20); zb16(&zb, 1u << 11); zb16(&zb, 0);
        zb16(&zb, 0); zb16(&zb, 0x2921); zb32(&zb, crc); zb32(&zb, len); zb32(&zb, big);
        zb16(&zb, (unsigned)strlen(name)); zb16(&zb, 0);
        zbs(&zb, name); zbs(&zb, xml);
        unsigned int cd2 = zb.n;
        zb32(&zb, 0x02014B50); zb16(&zb, 20); zb16(&zb, 20); zb16(&zb, 1u << 11); zb16(&zb, 0);
        zb16(&zb, 0); zb16(&zb, 0x2921); zb32(&zb, crc); zb32(&zb, len); zb32(&zb, big);
        zb16(&zb, (unsigned)strlen(name)); zb16(&zb, 0); zb16(&zb, 0); zb16(&zb, 0); zb16(&zb, 0); zb32(&zb, 0);
        zb32(&zb, lho2); zbs(&zb, name);
        unsigned int cds2 = zb.n - cd2;
        zb32(&zb, 0x06054B50); zb16(&zb, 0); zb16(&zb, 0); zb16(&zb, 1); zb16(&zb, 1);
        zb32(&zb, cds2); zb32(&zb, cd2); zb16(&zb, 0);
        f = NULL; fopen_s(&f, path, "wb"); CHECK(f != NULL);
        if (f) { fwrite(zb.b, 1, zb.n, f); fclose(f); }
        PROCESS_MEMORY_COUNTERS pm0 = { sizeof(pm0) }, pm1 = { sizeof(pm1) };
        GetProcessMemoryInfo(GetCurrentProcess(), &pm0, sizeof(pm0));
        t = officetext_extract(path, &n);
        GetProcessMemoryInfo(GetCurrentProcess(), &pm1, sizeof(pm1));
        CHECK(t == NULL);
        free(t);
        CHECK(pm1.PeakPagefileUsage - pm0.PeakPagefileUsage < ((SIZE_T)64 << 20));
        DeleteFileA(path);
    }
}

// ------------------------------------------------------------------------------------------------
// Mails (.eml, .msg) mis en texte pour l'apercu.

#include "mailtext.h"
#include <objbase.h>
#undef small   // rpcndr.h en fait un type ("#define small char") : la suite du fichier l'emploie comme nom

// Un flux d'un fichier compose : le contenu `data` (n octets).
static void stg_put(IStorage *stg, const wchar_t *name, const void *data, ULONG n) {
    IStream *st = NULL;
    HRESULT hr = stg->lpVtbl->CreateStream(stg, name, STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &st);
    CHECK(SUCCEEDED(hr));
    if (FAILED(hr)) return;
    ULONG w = 0;
    st->lpVtbl->Write(st, data, n, &w);
    st->lpVtbl->Release(st);
}
static void stg_put_w(IStorage *stg, const wchar_t *name, const wchar_t *s) {
    stg_put(stg, name, s, (ULONG)(wcslen(s) * sizeof(wchar_t)));
}
// Une entree de propriete fixe (16 octets) : etiquette, drapeaux, valeur.
static size_t prop_entry(unsigned char *p, unsigned tag, unsigned long long v) {
    unsigned fl = 6;
    memcpy(p, &tag, 4); memcpy(p + 4, &fl, 4); memcpy(p + 8, &v, 8);
    return 16;
}

static void test_mailtext(void) {
    // --- En-tetes RFC 2047 : mots encodes adjacents colles, texte litteral garde ---
    char *h = mailtext_decode_header("=?utf-8?Q?caf=C3=A9?= =?ISO-8859-1?B?6XTp?=", 43);
    CHECK(h != NULL); if (h) { CHECK_STR(h, "caf\xC3\xA9\xC3\xA9t\xC3\xA9"); free(h); }
    const char *h2s = "Re: =?utf-8?B?w6l0w6k=?= ok";
    h = mailtext_decode_header(h2s, strlen(h2s));
    CHECK(h != NULL); if (h) { CHECK_STR(h, "Re: \xC3\xA9t\xC3\xA9 ok"); free(h); }
    h = mailtext_decode_header("=?x  =?utf-8?Q?a", 16);   // mal forme : reste tel quel
    CHECK(h != NULL); if (h) { CHECK_STR(h, "=?x =?utf-8?Q?a"); free(h); }
    h = mailtext_decode_header("caf\xE9", 4);              // 8 bits sans jeu declare, pas UTF-8 : 1252
    CHECK(h != NULL); if (h) { CHECK_STR(h, "caf\xC3\xA9"); free(h); }

    // --- Dates ---
    SYSTEMTIME st = { 2026, 11, 0, 11, 9, 0, 0, 0 };   // 10 h a +0100 = 9 h UTC
    FILETIME ft; SystemTimeToFileTime(&st, &ft);
    unsigned long long want = ((unsigned long long)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    CHECK(mailtext_parse_date("Tue, 11 Nov 2026 10:00:00 +0100") == want);
    CHECK(mailtext_parse_date("11 Nov 2026 04:00 EST") == want);
    SYSTEMTIME st2 = { 1999, 1, 0, 1, 0, 0, 0, 0 };
    SystemTimeToFileTime(&st2, &ft);
    CHECK(mailtext_parse_date("1 Jan 99 00:00:00 GMT") == (((unsigned long long)ft.dwHighDateTime << 32) | ft.dwLowDateTime));
    CHECK(mailtext_parse_date("pas une date") == 0);
    CHECK(mailtext_parse_date("32 Jan 2026 10:00") == 0);
    CHECK(mailtext_parse_date(NULL) == 0);

    // --- HTML -> texte ---
    const char *html = "<html><head><style>p{color:red}</style></head><body><p>Bonjour&nbsp;&eacute;t&#233;</p>"
                       "<div>a<br>b</div><ul><li>un</li><li>deux</li></ul>x &amp; y &lt; z<!-- <p>non</p> --></body></html>";
    size_t n = 0;
    char *t = mailtext_html_to_text(html, strlen(html), &n);
    CHECK(t != NULL);
    if (t) {
        CHECK_STR(t, "Bonjour \xC3\xA9t\xC3\xA9\n\na\nb\n\xE2\x80\xA2 un\n\xE2\x80\xA2 deux\nx & y < z");
        CHECK(n == strlen(t)); free(t);
    }
    CHECK(mailtext_html_to_text("<p> </p>", 8, &n) == NULL);

    // --- Un .eml complet : multipart imbrique, texte en quoted-printable latin-1, piece jointe
    // au nom encode (RFC 2231) ---
    const char *eml =
        "From: =?utf-8?Q?Ren=C3=A9?= <rene@example.com>\r\n"
        "To: Alice <a@example.com>,\r\n Bob <b@example.com>\r\n"
        "Subject: Rapport\r\n"
        "Date: Tue, 11 Nov 2026 10:00:00 +0100\r\n"
        "MIME-Version: 1.0\r\n"
        "Content-Type: multipart/mixed; boundary=\"XX\"\r\n"
        "\r\n"
        "preambule\r\n"
        "--XX\r\n"
        "Content-Type: multipart/alternative; boundary=YY\r\n"
        "\r\n"
        "--YY\r\n"
        "Content-Type: text/plain; charset=iso-8859-1\r\n"
        "Content-Transfer-Encoding: quoted-printable\r\n"
        "\r\n"
        "Bonjour =E9t=E9=\r\n"
        " suite\r\n"
        "--YY\r\n"
        "Content-Type: text/html; charset=utf-8\r\n"
        "\r\n"
        "<p>html</p>\r\n"
        "--YY--\r\n"
        "--XX\r\n"
        "Content-Type: application/pdf; name=\"a.pdf\"\r\n"
        "Content-Disposition: attachment;\r\n filename*=utf-8''r%C3%A9sum%C3%A9.pdf\r\n"
        "Content-Transfer-Encoding: base64\r\n"
        "\r\n"
        "AAECAwQ=\r\n"
        "--XX--\r\n";
    MailDoc d;
    CHECK(mailtext_parse_eml(eml, strlen(eml), &d) == 1);
    if (d.from) CHECK_STR(d.from, "Ren\xC3\xA9 <rene@example.com>"); else CHECK(0);
    if (d.to) CHECK_STR(d.to, "Alice <a@example.com>, Bob <b@example.com>"); else CHECK(0);
    if (d.subject) CHECK_STR(d.subject, "Rapport"); else CHECK(0);
    CHECK(d.date_ft == want);
    if (d.body) CHECK_STR(d.body, "Bonjour \xC3\xA9t\xC3\xA9 suite"); else CHECK(0);
    CHECK(!d.body_from_html);
    CHECK(d.natt == 1);
    if (d.natt == 1) { CHECK_STR(d.att[0].name, "r\xC3\xA9sum\xC3\xA9.pdf"); CHECK(d.att[0].size == 5); }
    const char *lab[MAIL_LAB_COUNT] = { "De :", "A :", "Cc :", "Date :", "Objet :", "PJ :" };
    t = mailtext_format(&d, lab, &n);
    CHECK(t != NULL);
    if (t) {
        CHECK(strncmp(t, "De : Ren\xC3\xA9 <rene@example.com>\nA : Alice", 38) == 0);
        CHECK(strstr(t, "\nObjet : Rapport\n") != NULL);
        CHECK(strstr(t, "\nPJ : r\xC3\xA9sum\xC3\xA9.pdf (") != NULL);
        CHECK(n >= 22 && strcmp(t + n - 22, ")\n\nBonjour \xC3\xA9t\xC3\xA9 suite") == 0);
        CHECK(strchr(t, '\r') == NULL);
        free(t);
    }
    mailtext_free(&d);
    CHECK(d.from == NULL && d.natt == 0);

    // Corps en HTML seul ; en-tete Subject absent, From present.
    const char *eml2 = "From: x@y.z\nDate: 1 Jan 2020 00:00 +0000\nContent-Type: text/html\n\n<b>Gras</b> et <i>pas</i>\n";
    CHECK(mailtext_parse_eml(eml2, strlen(eml2), &d) == 1);
    if (d.body) CHECK_STR(d.body, "Gras et pas"); else CHECK(0);
    CHECK(d.body_from_html);
    mailtext_free(&d);

    // Un texte qui n'est pas un mail : refuse (la visionneuse de texte le montrera tel quel).
    CHECK(mailtext_parse_eml("Bonjour\nle monde\n", 17, &d) == 0);
    CHECK(mailtext_parse_eml("Subject: x\n\ncorps", 17, &d) == 0);   // ni From ni Date
    CHECK(mailtext_parse_eml(NULL, 0, &d) == 0);
    CHECK(mailtext_is_name("a.EML") && mailtext_is_name("b.msg") && !mailtext_is_name("c.mbox") && !mailtext_is_name(NULL));

    // --- Un .msg forge avec l'API des fichiers composes ---
    ILockBytes *lb = NULL;
    IStorage *stg = NULL;
    CHECK(SUCCEEDED(CreateILockBytesOnHGlobal(NULL, TRUE, &lb)));
    if (lb && SUCCEEDED(StgCreateDocfileOnILockBytes(lb, STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, &stg))) {
        stg_put_w(stg, L"__substg1.0_0037001F", L"R\x00e9union");
        stg_put_w(stg, L"__substg1.0_0C1A001F", L"Bob");
        stg_put_w(stg, L"__substg1.0_5D01001F", L"bob@example.com");
        stg_put_w(stg, L"__substg1.0_0E04001F", L"Alice");
        stg_put_w(stg, L"__substg1.0_1000001F", L"Corps\r\nligne 2");
        unsigned char props[32 + 16 * 2] = { 0 };
        unsigned next_att = 2;   // la piece jointe 0 a ete supprimee : seule la 1 existe
        memcpy(props + 12, &next_att, 4);
        size_t pl = 32;
        pl += prop_entry(props + pl, 0x00390040u, want);
        pl += prop_entry(props + pl, 0x3FFD0003u, 1252);
        stg_put(stg, L"__properties_version1.0", props, (ULONG)pl);
        IStorage *as = NULL;
        if (SUCCEEDED(stg->lpVtbl->CreateStorage(stg, L"__attach_version1.0_#00000001",
                                                  STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &as))) {
            // 8 bits, page 1252, avec son 0 final (Outlook l'ecrit) : il ne doit pas finir dans le nom.
            stg_put(as, L"__substg1.0_3707001E", "plan \xE9t\xE9.pdf", 13);
            unsigned char ap[8 + 16] = { 0 };
            prop_entry(ap + 8, 0x0E200003u, 1234);
            stg_put(as, L"__properties_version1.0", ap, sizeof(ap));
            as->lpVtbl->Release(as);
        }
        stg->lpVtbl->Commit(stg, STGC_DEFAULT);
        stg->lpVtbl->Release(stg);
        STATSTG ss;
        HGLOBAL hg = NULL;
        if (SUCCEEDED(lb->lpVtbl->Stat(lb, &ss, STATFLAG_NONAME)) && SUCCEEDED(GetHGlobalFromILockBytes(lb, &hg))) {
            const void *raw = GlobalLock(hg);
            int ok = raw && mailtext_parse_msg(raw, (size_t)ss.cbSize.QuadPart, &d);
            CHECK(ok);
            if (raw) GlobalUnlock(hg);
            if (ok) {
                if (d.subject) CHECK_STR(d.subject, "R\xC3\xA9union"); else CHECK(0);
                if (d.from) CHECK_STR(d.from, "Bob <bob@example.com>"); else CHECK(0);
                if (d.to) CHECK_STR(d.to, "Alice"); else CHECK(0);
                CHECK(d.cc == NULL);
                CHECK(d.date_ft == want);
                if (d.body) CHECK_STR(d.body, "Corps\r\nligne 2"); else CHECK(0);
                CHECK(d.natt == 1);
                if (d.natt == 1) { CHECK_STR(d.att[0].name, "plan \xC3\xA9t\xC3\xA9.pdf"); CHECK(d.att[0].size == 1234); }
                mailtext_free(&d);
            }
        } else CHECK(0);
    } else CHECK(0);
    if (lb) lb->lpVtbl->Release(lb);
    // Pas un fichier compose : refuse sans rien ouvrir.
    CHECK(mailtext_parse_msg("pas un msg", 10, &d) == 0);
}

// ------------------------------------------------------------------------------------------------
// Corbeille : la part pure du listing (choix du nom, date de suppression).

static void test_binview(void) {
    char out[64];
    // Extension cachee par le shell : le nom trouve la complete.
    bin_pick_name("photo", "photo.jpg", out, sizeof(out));       CHECK_STR(out, "photo.jpg");
    // Extension visible : les deux disent la meme chose.
    bin_pick_name("photo.jpg", "photo.jpg", out, sizeof(out));   CHECK_STR(out, "photo.jpg");
    bin_pick_name("Photo.JPG", "photo.jpg", out, sizeof(out));   CHECK_STR(out, "Photo.JPG");
    // Nom interne de la corbeille : il ne dit rien, on garde l'affiche.
    bin_pick_name("photo", "$R3K2J1.jpg", out, sizeof(out));      CHECK_STR(out, "photo");
    bin_pick_name("photo.jpg", "$I3K2J1.jpg", out, sizeof(out));  CHECK_STR(out, "photo.jpg");
    // Un nom trouve qui ne prolonge pas l'affiche n'a rien a voir avec lui.
    bin_pick_name("photo", "photographie.jpg", out, sizeof(out)); CHECK_STR(out, "photo");
    bin_pick_name("photo", "autre.jpg", out, sizeof(out));        CHECK_STR(out, "photo");
    // Sans donnees de fichier, ou sans nom affiche.
    bin_pick_name("photo", "", out, sizeof(out));                 CHECK_STR(out, "photo");
    bin_pick_name("photo", NULL, out, sizeof(out));               CHECK_STR(out, "photo");
    bin_pick_name("", "photo.jpg", out, sizeof(out));             CHECK_STR(out, "");
    // Un dossier supprime : le nom trouve est le meme, sans extension.
    bin_pick_name("Projets", "Projets", out, sizeof(out));        CHECK_STR(out, "Projets");

    // Date de l'automation -> FILETIME : 0 reste 0 ; douze heures plus tard, c'est douze heures
    // de plus en unites de 100 ns (1er janvier : pas de changement d'heure entre les deux).
    CHECK_EQ(bin_vdate_to_filetime(0.0), 0ULL);
    unsigned long long a = bin_vdate_to_filetime(43831.0);    // 2020-01-01 00:00 local
    unsigned long long b = bin_vdate_to_filetime(43831.5);    // 2020-01-01 12:00 local
    CHECK(a != 0);
    CHECK_EQ(b - a, 12ULL * 3600ULL * 10000000ULL);
    // Et la valeur est bien dans la bonne annee : entre 2019 et 2021 en FILETIME (UTC).
    // 2019-01-01 = 132 ... 10^7 * secondes depuis 1601 ; on borne largement.
    unsigned long long y2019 = 131909184000000000ULL, y2021 = 132540768000000000ULL;
    CHECK(a > y2019 && a < y2021);
}

// Signatures de contenu et index persistant.

static void test_sigindex(void) {
    // --- Signatures : la phrase repliee (casse, accents) est contenue ; l'absente ne l'est pas.
    const char *txt = "Bonjour Carthage\nUn caf\xC3\xA9 serr\xC3\xA9, l'\xC3\xA9t\xC3\xA9\n";
    unsigned char *bl = NULL; unsigned bits = 0, distinct = 0;
    CHECK(sig_build(txt, strlen(txt), &bl, &bits, &distinct));
    CHECK(bl != NULL); CHECK(bits >= 512); CHECK((bits & (bits - 1)) == 0);
    CHECK(distinct > 20 && distinct < 60); CHECK(!sig_saturated(bits, distinct));
    SigQuery q;
    sig_query(&q, "carthage");   CHECK_EQ(q.n, 6); CHECK(sig_may_contain(bl, bits, &q));
    sig_query(&q, "cafe serre"); CHECK(sig_may_contain(bl, bits, &q));      // les accents sont replies
    sig_query(&q, "l'ete");      CHECK(sig_may_contain(bl, bits, &q));
    sig_query(&q, "xyzzyqwv");   CHECK(!sig_may_contain(bl, bits, &q));
    sig_query(&q, "ab");         CHECK_EQ(q.n, 0); CHECK(sig_may_contain(bl, bits, &q));   // trop court : candidat
    free(bl);
    CHECK(sig_build("", 0, &bl, &bits, NULL)); sig_query(&q, "abc"); CHECK(!sig_may_contain(bl, bits, &q)); free(bl);
    // Un gros texte fait grandir le filtre jusqu'au plafond, puis le SATURE : on ne l'enregistre pas.
    {   char *big = (char *)malloc(300000);
        unsigned x = 12345;   // une suite pseudo-aleatoire : des milliers de trigrammes distincts
        for (int i = 0; i < 300000; i++) { x = x * 1664525u + 1013904223u; big[i] = (char)('a' + (x >> 24) % 26); }
        CHECK(sig_build(big, 300000, &bl, &bits, &distinct)); CHECK(bits > 512); CHECK(bits <= (1u << 15));
        CHECK(sig_saturated(bits, distinct)); free(bl); free(big); }
    CHECK(!sig_saturated(4096, 512)); CHECK(sig_saturated(4096, 1025));

    // --- Index : un fichier temporaire, vide au depart.
    char path[MAX_PATH]; GetTempPathA(MAX_PATH, path);
    strcat_s(path, sizeof(path), "fc_test_index.fci");
    DeleteFileA(path);
    SigIndex *ix = sigindex_open(path);
    CHECK(ix != NULL); CHECK_EQ(sigindex_count(ix), 0);
    size_t l1 = 0, l2 = 0, l3 = 0;
    CHECK(sig_build(txt, strlen(txt), &bl, &bits, NULL));
    unsigned char *r1 = sigrec_make("C:\\a\\b.txt", 111, 22, SIG_TEXT, bl, bits, &l1); free(bl);
    unsigned char *r2 = sigrec_make("C:\\a\\bin.exe", 5, 6, SIG_NOTEXT, NULL, 0, &l2);
    CHECK(r1 && r2);
    sigindex_add(ix, r1, l1); sigindex_add(ix, r2, l2);
    CHECK_EQ(sigindex_count(ix), 2);
    SigRec rec;
    CHECK(sigindex_lookup(ix, "C:\\a\\b.txt", 111, 22, &rec)); CHECK_EQ(rec.kind, SIG_TEXT); CHECK(rec.bloom != NULL);
    sig_query(&q, "carthage"); CHECK(sig_may_contain(rec.bloom, rec.bits, &q));
    CHECK(!sigindex_lookup(ix, "C:\\a\\b.txt", 112, 22, &rec));   // autre date : l'index se tait
    CHECK(!sigindex_lookup(ix, "C:\\a\\b.txt", 111, 23, &rec));   // autre taille : idem
    CHECK(!sigindex_lookup(ix, "C:\\a\\c.txt", 111, 22, &rec));   // inconnu
    CHECK(sigindex_lookup(ix, "C:\\a\\bin.exe", 5, 6, &rec)); CHECK_EQ(rec.kind, SIG_NOTEXT); CHECK(rec.bloom == NULL);
    CHECK(sigindex_flush(ix));
    sigindex_close(ix);

    // Relecture : tout est la ; le plus recent d'un chemin l'emporte, avant et apres relecture.
    ix = sigindex_open(path);
    CHECK(ix != NULL); CHECK_EQ(sigindex_count(ix), 2);
    CHECK(sigindex_lookup(ix, "C:\\a\\b.txt", 111, 22, &rec));
    sig_query(&q, "carthage"); CHECK(sig_may_contain(rec.bloom, rec.bits, &q));
    unsigned char *r3 = sigrec_make("C:\\a\\b.txt", 200, 22, SIG_NOTEXT, NULL, 0, &l3);
    sigindex_add(ix, r3, l3);
    CHECK(!sigindex_lookup(ix, "C:\\a\\b.txt", 111, 22, &rec));
    CHECK(sigindex_lookup(ix, "C:\\a\\b.txt", 200, 22, &rec)); CHECK_EQ(rec.kind, SIG_NOTEXT);
    CHECK_EQ(sigindex_count(ix), 2);
    CHECK(sigindex_flush(ix)); sigindex_close(ix);
    ix = sigindex_open(path);
    CHECK_EQ(sigindex_count(ix), 2);
    CHECK(sigindex_lookup(ix, "C:\\a\\b.txt", 200, 22, &rec)); CHECK_EQ(rec.kind, SIG_NOTEXT);
    sigindex_close(ix);

    // Une queue mal formee (ecriture interrompue) : ce qui precede reste valable.
    {   FILE *f = NULL; fopen_s(&f, path, "ab"); CHECK(f != NULL);
        if (f) { fwrite("\x40\x00\x00\x00garbage", 1, 11, f); fclose(f); } }
    ix = sigindex_open(path);
    CHECK(ix != NULL); CHECK_EQ(sigindex_count(ix), 2);
    // Compaction : des remplacements repetes gonflent le fichier de morts ; a la relecture
    // suivante il ne reste que les vivants.
    unsigned char *fat = (unsigned char *)calloc(1 << 14, 1);   // 131072 bits = 16 Ko
    for (int i = 0; i < 400; i++) {
        size_t l = 0; unsigned char *r = sigrec_make("C:\\a\\big.txt", (unsigned long long)i, 1, SIG_TEXT, fat, 1u << 17, &l);
        sigindex_add(ix, r, l);
    }
    free(fat);
    CHECK_EQ(sigindex_count(ix), 3);
    CHECK(sigindex_flush(ix)); sigindex_close(ix);
    WIN32_FILE_ATTRIBUTE_DATA fa1, fa2;
    CHECK(GetFileAttributesExA(path, GetFileExInfoStandard, &fa1));
    CHECK(fa1.nFileSizeLow > 6u << 20);
    ix = sigindex_open(path);
    CHECK_EQ(sigindex_count(ix), 3);
    CHECK(sigindex_lookup(ix, "C:\\a\\big.txt", 399, 1, &rec));
    sigindex_close(ix);
    CHECK(GetFileAttributesExA(path, GetFileExInfoStandard, &fa2));
    CHECK(fa2.nFileSizeLow < 64u << 10);
    DeleteFileA(path);

    // --- Le budget, et l'ordre d'adoption : binaires d'abord, puis textes par taille croissante.
    //     Avec 600 octets de budget, un lot [gros texte, binaire, petit texte] retient le binaire
    //     et le petit texte ; le gros est refuse, quel que soit l'ordre d'arrivee.
    sigindex_set_budget(600);
    ix = sigindex_open(path);
    unsigned char *small = (unsigned char *)calloc(64, 1), *bigb = (unsigned char *)calloc(4096, 1);
    unsigned char *recs[3]; size_t lens[3];
    recs[0] = sigrec_make("C:\\x\\gros.txt", 1, 1, SIG_TEXT, bigb, 32768, &lens[0]);
    recs[1] = sigrec_make("C:\\x\\a.exe", 1, 1, SIG_NOTEXT, NULL, 0, &lens[1]);
    recs[2] = sigrec_make("C:\\x\\petit.txt", 1, 1, SIG_TEXT, small, 512, &lens[2]);
    free(small); free(bigb);
    CHECK_EQ(sigindex_add_sorted(ix, recs, lens, 3), 2);
    CHECK(sigindex_lookup(ix, "C:\\x\\a.exe", 1, 1, &rec));
    CHECK(sigindex_lookup(ix, "C:\\x\\petit.txt", 1, 1, &rec));
    CHECK(!sigindex_lookup(ix, "C:\\x\\gros.txt", 1, 1, &rec));
    CHECK(sigindex_full(ix) || sigindex_bytes(ix) <= 600);
    sigindex_close(ix);
    sigindex_set_budget((size_t)128 << 20);
    DeleteFileA(path);
}

// --- Pools : un geste ne passe jamais derriere le travail de fond ---
static HANDLE        s_pool_gate;      // tient les taches de fond bloquees
static volatile LONG s_pool_bg_ran, s_pool_ui_ran;

static void CALLBACK pool_t_block(PTP_CALLBACK_INSTANCE i, void *c, PTP_WORK w) {
    (void)i; (void)c;
    WaitForSingleObject(s_pool_gate, 10000);
    CloseThreadpoolWork(w);
}
static void CALLBACK pool_t_probe(PTP_CALLBACK_INSTANCE i, void *c, PTP_WORK w) {
    (void)i;
    InterlockedExchange((volatile LONG *)c, 1);
    CloseThreadpoolWork(w);
}

static void test_pool_interactive(void) {
    s_pool_gate = CreateEventW(NULL, TRUE, FALSE, NULL);
    CHECK(s_pool_gate != NULL);
    if (!s_pool_gate) return;
    // Le fond est SATURE : plus de taches bloquees qu'il n'a de threads (48 au plus). C'est la
    // situation d'une passe dans le contenu, dont chaque tache garde son thread toute la passe.
    for (int k = 0; k < 64; k++) pool_submit(pool_t_block, NULL);
    Sleep(100);
    pool_submit(pool_t_probe, (void *)&s_pool_bg_ran);
    pool_submit_interactive(pool_t_probe, (void *)&s_pool_ui_ran);
    for (int t = 0; t < 200 && !s_pool_ui_ran; t++) Sleep(10);
    CHECK(s_pool_ui_ran == 1);   // le geste passe malgre le fond plein
    // Le travail de VUE (taille des dossiers affiches) non plus : il a ses threads.
    static volatile LONG s_pool_view_ran = 0;
    pool_submit_view(pool_t_probe, (void *)&s_pool_view_ran);
    for (int t = 0; t < 200 && !s_pool_view_ran; t++) Sleep(10);
    CHECK(s_pool_view_ran == 1);
    CHECK(s_pool_bg_ran == 0);   // ... la ou une tache de fond, elle, attend son tour
    SetEvent(s_pool_gate);
    CHECK(pool_wait_idle(15000));
    CHECK(s_pool_bg_ran == 1);   // et finit par passer une fois le fond libere
    CloseHandle(s_pool_gate);
}

// --- Formats Git (fs/gitfmt.c) et SHA-1 (core/sha1.c) ---
#include "gitfmt.h"
#include "sha1.h"

static void hex20(const unsigned char *h, char out[41]) { gitsha_to_hex(h, out); }

static void test_sha1(void) {
    unsigned char h[20]; char x[41];
    sha1("abc", 3, h); hex20(h, x);
    CHECK_STR(x, "a9993e364706816aba3e25717850c26c9cd0d89d");
    sha1("", 0, h); hex20(h, x);
    CHECK_STR(x, "da39a3ee5e6b4b0d3255bfef95601890afd80709");
    const char *two = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";   // 56 octets : bourrage sur 2 blocs
    sha1(two, strlen(two), h); hex20(h, x);
    CHECK_STR(x, "84983e441c3bd26ebaae4aa1f95129e5e54670f1");
    // Incremental, par morceaux qui chevauchent les blocs de 64 octets : un million de 'a'.
    Sha1 st; sha1_init(&st);
    char a[1000]; memset(a, 'a', sizeof(a));
    for (int i = 0; i < 1000; i++) {
        if (i % 3) sha1_update(&st, a, 1000);
        else { sha1_update(&st, a, 1); sha1_update(&st, a, 999); }   // coupe au milieu d'un bloc
    }
    sha1_final(&st, h); hex20(h, x);
    CHECK_STR(x, "34aa973cd4c4daa4f61eeb2bdbad27316534016f");
}

static void test_git_blob(void) {
    unsigned char h[20]; char x[41];
    gitblob_sha1("", 0, h); hex20(h, x);
    CHECK_STR(x, "e69de29bb2d1d6434b8b29ae775ad8c2e48c5391");   // l'objet vide, connu de tout depot
    gitblob_sha1("hello\n", 6, h); hex20(h, x);
    CHECK_STR(x, "ce013625030ba8dba906f756967f9e9ca394464a");   // echo hello | git hash-object --stdin
    // Fins de ligne normalisees : un fichier CRLF a l'empreinte de sa version LF.
    gitblob_sha1_lf("hello\r\n", 7, h); hex20(h, x);
    CHECK_STR(x, "ce013625030ba8dba906f756967f9e9ca394464a");
    gitblob_sha1_lf("hello\n", 6, h); hex20(h, x);
    CHECK_STR(x, "ce013625030ba8dba906f756967f9e9ca394464a");
    // Un '\r' isole n'est PAS une fin de ligne : il reste.
    unsigned char h2[20];
    gitblob_sha1("a\rb", 3, h); gitblob_sha1_lf("a\rb", 3, h2);
    CHECK(memcmp(h, h2, 20) == 0);
    unsigned char s[20];
    CHECK(githex_to_sha("ce013625030ba8dba906f756967f9e9ca394464a", s) == 1);
    CHECK(githex_to_sha("zz013625030ba8dba906f756967f9e9ca394464a", s) == 0);
}

static void test_git_wildmatch(void) {
    CHECK(gitwildmatch("*.c", "a.c", 0) == 1);
    CHECK(gitwildmatch("*.c", "dir/a.c", 0) == 0);      // '*' ne franchit pas '/'
    CHECK(gitwildmatch("a/*/c", "a/b/c", 0) == 1);
    CHECK(gitwildmatch("a/*/c", "a/b/x/c", 0) == 0);
    CHECK(gitwildmatch("a/**/c", "a/c", 0) == 1);       // zero dossier
    CHECK(gitwildmatch("a/**/c", "a/b/x/c", 0) == 1);
    CHECK(gitwildmatch("**/foo", "foo", 0) == 1);
    CHECK(gitwildmatch("**/foo", "x/y/foo", 0) == 1);
    CHECK(gitwildmatch("**/foo", "x/yfoo", 0) == 0);
    CHECK(gitwildmatch("abc/**", "abc/x/y", 0) == 1);
    CHECK(gitwildmatch("abc/**", "abc", 0) == 0);
    CHECK(gitwildmatch("a**b", "axxb", 0) == 1);        // "**" colle a un nom : une etoile simple
    CHECK(gitwildmatch("a**b", "ax/b", 0) == 0);
    CHECK(gitwildmatch("?.txt", "a.txt", 0) == 1);
    CHECK(gitwildmatch("a?b", "a/b", 0) == 0);
    CHECK(gitwildmatch("[a-c]x", "bx", 0) == 1);
    CHECK(gitwildmatch("[!a-c]x", "bx", 0) == 0);
    CHECK(gitwildmatch("[!a-c]x", "dx", 0) == 1);
    CHECK(gitwildmatch("[]a]", "]", 0) == 1);           // ']' en tete de classe = litteral
    CHECK(gitwildmatch("[[:digit:]]z", "5z", 0) == 1);
    CHECK(gitwildmatch("[[:digit:]]z", "az", 0) == 0);
    CHECK(gitwildmatch("[abc", "a", 0) == 0);           // classe non fermee : ne correspond a rien
    CHECK(gitwildmatch("\\*x", "*x", 0) == 1);
    CHECK(gitwildmatch("\\*x", "ax", 0) == 0);
    CHECK(gitwildmatch("*.TXT", "a.txt", 0) == 0);
    CHECK(gitwildmatch("*.TXT", "a.txt", 1) == 1);
    CHECK(gitwildmatch("[A-C]x", "bx", 1) == 1);
    CHECK(gitwildmatch("", "", 0) == 1);
}

static void test_git_ignore(void) {
    const char *t = "*.log\n!keep.log\nbuild/\n/root.txt\ndoc/**/*.tmp\n# commentaire\n\n   \r\nsp\\ \r\n";
    GitIgnoreList l; memset(&l, 0, sizeof(l));
    gitign_parse(&l, t, strlen(t), "");
    CHECK_EQ(l.n, 6);
    CHECK(gitign_match_list(&l, "x.log", 0, 0) == 1);
    CHECK(gitign_match_list(&l, "keep.log", 0, 0) == 0);       // re-inclus
    CHECK(gitign_match_list(&l, "a/keep.log", 0, 0) == 0);     // sans '/' : a toute profondeur
    CHECK(gitign_match_list(&l, "a.txt", 0, 0) == -1);
    CHECK(gitign_match_list(&l, "build", 1, 0) == 1);
    CHECK(gitign_match_list(&l, "build", 0, 0) == -1);         // "build/" ne vise que les dossiers
    CHECK(gitign_match_list(&l, "sub/build", 1, 0) == 1);
    CHECK(gitign_match_list(&l, "root.txt", 0, 0) == 1);
    CHECK(gitign_match_list(&l, "sub/root.txt", 0, 0) == -1);  // ancre a la racine
    CHECK(gitign_match_list(&l, "doc/a.tmp", 0, 0) == 1);
    CHECK(gitign_match_list(&l, "doc/x/y/a.tmp", 0, 0) == 1);
    CHECK(gitign_match_list(&l, "other/a.tmp", 0, 0) == -1);
    CHECK(gitign_match_list(&l, "sp ", 0, 0) == 1);            // espace final protege
    CHECK(gitign_match_list(&l, "X.LOG", 0, 1) == 1);          // sans casse
    gitign_free(&l);
    // Un .gitignore de sous-dossier : ses motifs sont relatifs a SON dossier.
    const char *u = "/only\n*.o\n";
    memset(&l, 0, sizeof(l));
    gitign_parse(&l, u, strlen(u), "sub");
    CHECK(gitign_match_list(&l, "sub/only", 0, 0) == 1);
    CHECK(gitign_match_list(&l, "only", 0, 0) == -1);
    CHECK(gitign_match_list(&l, "sub/a/only", 0, 0) == -1);
    CHECK(gitign_match_list(&l, "sub/a/x.o", 0, 0) == 1);
    CHECK(gitign_match_list(&l, "subx/x.o", 0, 0) == -1);      // "sub" n'est pas un prefixe de "subx"
    CHECK(gitign_match_list(&l, "SUB/x.o", 0, 1) == 1);
    gitign_free(&l);
}

static void test_git_config(void) {
    const char *t = "[core]\n\tautocrlf = true\n\tignoreCase = false ; commentaire\n\tbare\n"
                    "[extensions]\n\tobjectformat = sha256\n"
                    "[remote \"origin\"]\n\turl = \"x y\" # fin\n"
                    "[core]\n\tautocrlf = input\n";
    char v[64];
    size_t n = strlen(t);
    CHECK(gitcfg_get(t, n, "core", NULL, "autocrlf", v, sizeof(v)) == 1);
    CHECK_STR(v, "input");                                  // la derniere occurrence gagne
    CHECK(gitcfg_get(t, n, "CORE", NULL, "IGNORECASE", v, sizeof(v)) == 1);   // sans casse
    CHECK_STR(v, "false");
    CHECK(gitcfg_get(t, n, "core", NULL, "bare", v, sizeof(v)) == 1);
    CHECK_STR(v, "true");                                   // cle seule = vrai
    CHECK(gitcfg_get(t, n, "remote", "origin", "url", v, sizeof(v)) == 1);
    CHECK_STR(v, "x y");
    CHECK(gitcfg_get(t, n, "remote", NULL, "url", v, sizeof(v)) == 0);   // sous-section exigee
    CHECK(gitcfg_get(t, n, "core", NULL, "absent", v, sizeof(v)) == 0);
    CHECK(gitcfg_get(t, n, "extensions", NULL, "objectformat", v, sizeof(v)) == 1);
    CHECK_STR(v, "sha256");
    CHECK(gitcfg_bool("Yes", 0) == 1);
    CHECK(gitcfg_bool("off", 1) == 0);
    CHECK(gitcfg_bool("peut-etre", 7) == 7);
}

static void test_git_delta(void) {
    const unsigned char base[] = "hello world";   // 11 octets
    // Taille de la base 11, du resultat 8 ; COPIE (position 6, longueur 5) puis INSERTION de 3.
    const unsigned char d[] = { 11, 8, 0x91, 6, 5, 3, ' ', 'h', 'i' };
    unsigned char *out = NULL;
    long long n = gitdelta_apply(base, 11, d, sizeof(d), &out);
    CHECK_EQ(n, 8);
    CHECK(out && memcmp(out, "world hi", 8) == 0);
    free(out);
    CHECK(gitdelta_apply(base, 10, d, sizeof(d), &out) == -1);                 // base de la mauvaise taille
    const unsigned char beyond[] = { 11, 5, 0x91, 9, 5 };                       // copie au-dela de la base
    CHECK(gitdelta_apply(base, 11, beyond, sizeof(beyond), &out) == -1);
    const unsigned char shortr[] = { 11, 9, 0x91, 6, 5 };                       // resultat plus court qu'annonce
    CHECK(gitdelta_apply(base, 11, shortr, sizeof(shortr), &out) == -1);
    const unsigned char zero[] = { 11, 1, 0 };                                   // code 0 reserve
    CHECK(gitdelta_apply(base, 11, zero, sizeof(zero), &out) == -1);
}

static void put32(unsigned char *p, unsigned v) { p[0] = (unsigned char)(v >> 24); p[1] = (unsigned char)(v >> 16); p[2] = (unsigned char)(v >> 8); p[3] = (unsigned char)v; }

// Entree d'index v2 (taille 62 + chemin + bourrage a 8) ; renvoie sa longueur.
static size_t idx_entry(unsigned char *p, const char *path, unsigned mtime, unsigned size, unsigned char fill) {
    memset(p, 0, 62);
    put32(p + 8, mtime);
    put32(p + 24, 0100644);
    put32(p + 36, size);
    memset(p + 40, fill, 20);
    size_t pl = strlen(path);
    p[60] = (unsigned char)(pl >> 8); p[61] = (unsigned char)pl;
    memcpy(p + 62, path, pl);
    size_t e = (62 + pl + 8) & ~(size_t)7;
    memset(p + 62 + pl, 0, e - 62 - pl);
    return e;
}

static void test_git_index(void) {
    unsigned char b[1024]; size_t n = 0;
    memcpy(b, "DIRC", 4); put32(b + 4, 2); put32(b + 8, 3); n = 12;
    n += idx_entry(b + n, "a.txt", 100, 5, 0x11);
    n += idx_entry(b + n, "dir/b.txt", 200, 6, 0x22);
    n += idx_entry(b + n, "dir/c.txt", 300, 7, 0x33);
    // Extension TREE : racine (3 entrees, 1 sous-arbre) puis "dir" (2 entrees, invalide = -1).
    unsigned char ext[128]; size_t en = 0;
    memcpy(ext + en, "\0" "3 1\n", 5); en += 5;
    memset(ext + en, 0xAA, 20); en += 20;
    memcpy(ext + en, "dir\0" "-1 0\n", 9); en += 9;
    memcpy(b + n, "TREE", 4); put32(b + n + 4, (unsigned)en); memcpy(b + n + 8, ext, en); n += 8 + en;
    sha1(b, n, b + n); n += 20;
    GitIndex ix;
    CHECK(gitidx_parse(b, n, &ix) == 1);
    CHECK_EQ(ix.count, 3);
    CHECK_EQ(ix.version, 2);
    CHECK_STR(ix.e[1].path, "dir/b.txt");
    CHECK_EQ(ix.e[2].mtime_s, 300);
    CHECK_EQ(ix.e[2].size, 7);
    CHECK_EQ(ix.e[0].mode, 0100644);
    CHECK_EQ(ix.e[1].sha[0], 0x22);
    CHECK_EQ(gitidx_find(&ix, "dir/c.txt", 9), 2);
    CHECK_EQ(gitidx_find(&ix, "dir", 3), -1);
    int lo, hi;
    gitidx_prefix_range(&ix, "dir/", 4, &lo, &hi);
    CHECK_EQ(lo, 1); CHECK_EQ(hi, 3);
    gitidx_prefix_range(&ix, "", 0, &lo, &hi);
    CHECK_EQ(lo, 0); CHECK_EQ(hi, 3);
    CHECK_EQ(ix.ntree, 2);
    const GitCacheTree *rt = gitidx_tree_find(&ix, "", 0);
    CHECK(rt && rt->entry_count == 3 && rt->sha[0] == 0xAA);
    const GitCacheTree *dt = gitidx_tree_find(&ix, "dir/", 4);
    CHECK(dt && dt->entry_count == -1);
    gitidx_free(&ix);
    // Un octet change : la somme de controle ne correspond plus -> refuse (lecture pendant une ecriture).
    b[20] ^= 1;
    CHECK(gitidx_parse(b, n, &ix) == 0);
    b[20] ^= 1;
    // Tronque : refuse aussi.
    CHECK(gitidx_parse(b, 40, &ix) == 0);

    // Version 4 : chemins compresses (on retire N octets a la fin du precedent, puis on ajoute).
    unsigned char c[512]; size_t m = 0;
    memcpy(c, "DIRC", 4); put32(c + 4, 4); put32(c + 8, 2); m = 12;
    const char *paths[2] = { "dir/b.txt", "dir/c.txt" };
    unsigned strips[2] = { 0, 5 };
    const char *suffix[2] = { "dir/b.txt", "c.txt" };
    for (int i = 0; i < 2; i++) {
        memset(c + m, 0, 62);
        put32(c + m + 24, 0100644);
        size_t pl = strlen(paths[i]);
        c[m + 60] = (unsigned char)(pl >> 8); c[m + 61] = (unsigned char)pl;
        c[m + 62] = (unsigned char)strips[i];
        size_t sl = strlen(suffix[i]);
        memcpy(c + m + 63, suffix[i], sl + 1);
        m += 63 + sl + 1;
    }
    memset(c + m, 0, 20); m += 20;   // somme desactivee (index.skipHash)
    CHECK(gitidx_parse(c, m, &ix) == 1);
    CHECK_EQ(ix.count, 2);
    CHECK_STR(ix.e[0].path, "dir/b.txt");
    CHECK_STR(ix.e[1].path, "dir/c.txt");
    gitidx_free(&ix);
}

static void test_git_pack_formats(void) {
    // .idx v2 : trois objets, dont un a position 64 bits.
    unsigned char s1[20], s2[20], s3[20], miss[20];
    memset(s1, 0x10, 20); memset(s2, 0x10, 20); s2[19] = 0x11; memset(s3, 0xF0, 20); memset(miss, 0x20, 20);
    static unsigned char idx[8 + 1024 + 3 * 20 + 3 * 4 + 3 * 4 + 8 + 40];
    memset(idx, 0, sizeof(idx));
    idx[0] = 0xFF; idx[1] = 't'; idx[2] = 'O'; idx[3] = 'c'; put32(idx + 4, 2);
    for (int b = 0; b < 256; b++) put32(idx + 8 + b * 4, (unsigned)(b < 0x10 ? 0 : b < 0xF0 ? 2 : 3));
    unsigned char *sh = idx + 8 + 1024;
    memcpy(sh, s1, 20); memcpy(sh + 20, s2, 20); memcpy(sh + 40, s3, 20);
    unsigned char *of = sh + 60 + 12;
    put32(of, 12); put32(of + 4, 345); put32(of + 8, 0x80000000u);
    unsigned char *big = of + 12;
    put32(big, 1); put32(big + 4, 7);   // 0x1_00000007
    unsigned long long off = 0;
    CHECK(gitpack_idx_find(idx, sizeof(idx), s1, &off) == 1); CHECK_EQ(off, 12);
    CHECK(gitpack_idx_find(idx, sizeof(idx), s2, &off) == 1); CHECK_EQ(off, 345);
    CHECK(gitpack_idx_find(idx, sizeof(idx), s3, &off) == 1); CHECK_EQ(off, 0x100000007ull);
    CHECK(gitpack_idx_find(idx, sizeof(idx), miss, &off) == 0);
    CHECK(gitpack_idx_find(idx, 100, s1, &off) == -1);

    // En-tete d'entree : type 3 (blob), taille 300 = 12 + (18 << 4).
    const unsigned char eh[] = { 0x80 | (3 << 4) | 12, 18 };
    int ty; unsigned long long sz; size_t hl;
    CHECK(gitpack_entry(eh, 2, &ty, &sz, &hl) == 1);
    CHECK_EQ(ty, 3); CHECK_EQ(sz, 300); CHECK_EQ(hl, 2);
    CHECK(gitpack_entry(eh, 1, &ty, &sz, &hl) == 0);   // tronque
    // Distance d'un OFS_DELTA : 300 s'ecrit 0x81 0x2C (chaque octet suivant ajoute 1).
    const unsigned char oh[] = { 0x81, 0x2C };
    unsigned long long ofs; size_t ol;
    CHECK(gitpack_ofs(oh, 2, &ofs, &ol) == 1);
    CHECK_EQ(ofs, 300); CHECK_EQ(ol, 2);

    // Objet libre et arbre.
    int ot; size_t osz, ohl;
    CHECK(gitobj_header((const unsigned char *)"blob 12\0hello world!", 20, &ot, &osz, &ohl) == 1);
    CHECK_EQ(ot, GIT_OBJ_BLOB); CHECK_EQ(osz, 12); CHECK_EQ(ohl, 8);
    CHECK(gitobj_header((const unsigned char *)"blub 12\0", 8, &ot, &osz, &ohl) == 0);
    unsigned char tree[64]; size_t tn = 0;
    memcpy(tree, "100644 a.txt\0", 13); tn = 13; memset(tree + tn, 0x01, 20); tn += 20;
    memcpy(tree + tn, "40000 dir\0", 10); tn += 10; memset(tree + tn, 0x02, 20); tn += 20;
    const unsigned char *tp = tree;
    GitTreeEnt te;
    CHECK(gittree_next(&tp, tree + tn, &te) == 1);
    CHECK_EQ(te.mode, 0100644); CHECK_EQ(te.name_len, 5); CHECK(te.sha[0] == 0x01);
    CHECK(gittree_next(&tp, tree + tn, &te) == 1);
    CHECK_EQ(te.mode, 040000); CHECK(memcmp(te.name, "dir", 3) == 0); CHECK(te.sha[0] == 0x02);
    CHECK(gittree_next(&tp, tree + tn, &te) == 0);
    tp = tree;
    CHECK(gittree_next(&tp, tree + 20, &te) == -1);   // coupe dans l'empreinte
    unsigned char ct[20];
    const char *cm = "tree 4b825dc642cb6eb9a060e54bf8d69288fbee4904\nauthor x\n";
    CHECK(gitcommit_tree((const unsigned char *)cm, strlen(cm), ct) == 1);
    CHECK(ct[0] == 0x4b && ct[19] == 0x04);
}

// --- Compresseur deflate (fs/deflate.c), relu par l'inflate maison ---
#include "deflate.h"

static int deflate_roundtrip(const unsigned char *src, size_t n, int level, size_t *zn_out) {
    unsigned char *z = NULL; size_t zn = 0;
    if (!deflate_mem(src, n, level, &z, &zn)) return 0;
    unsigned char *back = (unsigned char *)malloc(n + 1);
    long long r = back ? zip_inflate(z, zn, back, n) : -1;
    int ok = r == (long long)n && (n == 0 || memcmp(back, src, n) == 0);
    if (zn_out) *zn_out = zn;
    free(back); free(z);
    return ok;
}

static void test_deflate(void) {
    // Generateur reproductible (pas de rand() : le resultat ne doit pas dependre de la CRT).
    unsigned st = 12345u;
    size_t n = 300000;
    unsigned char *buf = (unsigned char *)malloc(n);
    CHECK(buf != NULL);
    if (!buf) return;
    size_t zn = 0;
    CHECK(deflate_roundtrip(buf, 0, 6, &zn));                 // vide : un bloc final seul
    CHECK(zn > 0 && zn <= 5);
    buf[0] = 'A';
    CHECK(deflate_roundtrip(buf, 1, 6, NULL));
    // Aleatoire : incompressible, le repli stocke borne l'enflure.
    for (size_t i = 0; i < n; i++) { st = st * 1664525u + 1013904223u; buf[i] = (unsigned char)(st >> 24); }
    CHECK(deflate_roundtrip(buf, n, 6, &zn));
    CHECK(zn <= n + n / 1000 + 64);
    // Repetitif : tres compressible, longues correspondances (258) et distances lointaines.
    for (size_t i = 0; i < n; i++) buf[i] = (unsigned char)("File Comet compresse ses zip. "[i % 30]);
    CHECK(deflate_roundtrip(buf, n, 6, &zn));
    CHECK(zn < n / 50);
    // Zeros : glissements de fenetre repetes avec des correspondances maximales.
    memset(buf, 0, n);
    for (int lv = 1; lv <= 9; lv += 4) CHECK(deflate_roundtrip(buf, n, lv, NULL));
    // Melange : des blocs qui changent de nature (stocke, fixe, dynamique) en cours de flux.
    for (size_t i = 0; i < n; i++) {
        if ((i / 40000) % 2) { st = st * 1664525u + 1013904223u; buf[i] = (unsigned char)(st >> 24); }
        else buf[i] = (unsigned char)('a' + (i * 7 + (i >> 5)) % 23);
    }
    for (int lv = 1; lv <= 9; lv += 4) CHECK(deflate_roundtrip(buf, n, lv, NULL));
    free(buf);
}

// --- Ecriture zip (fs/zipwrite.c), relue par le lecteur maison ---
#include "zipwrite.h"
#include "dircmp.h"
#include "fuzzy.h"

static int zw_write_file(const char *path, const void *data, size_t n) {
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    int ok = fwrite(data, 1, n, f) == n;
    fclose(f);
    return ok;
}

// Contenu de l'entree `name` (insensible a la casse), ou -1 si absente / illisible.
static long long zw_read_entry(const char *zip, const char *name, char *out, size_t cap) {
    ZipArchive za;
    if (!zip_open(zip, &za)) return -1;
    long long r = -1;
    for (int i = 0; i < za.count; i++) {
        if (_stricmp(za.entries[i].name, name) != 0) continue;
        void *d = NULL;
        if (za.entries[i].is_dir) { r = 0; break; }
        if (zip_extract(&za, i, &d)) {
            size_t n = (size_t)za.entries[i].usize;
            if (n <= cap) { memcpy(out, d, n); r = (long long)n; }
            free(d);
        }
        break;
    }
    zip_close(&za);
    return r;
}

static void test_zipwrite(void) {
    char dir[MAX_PATH], a[MAX_PATH], b[MAX_PATH], sub[MAX_PATH], c[MAX_PATH], zip[MAX_PATH], bak[MAX_PATH];
    if (!GetTempPathA(MAX_PATH, dir)) return;
    strcat_s(dir, sizeof(dir), "fc_zipwrite");
    CreateDirectoryA(dir, NULL);
    snprintf(a, sizeof(a), "%s\\texte.txt", dir);
    snprintf(b, sizeof(b), "%s\\vide.bin", dir);
    snprintf(sub, sizeof(sub), "%s\\dossier", dir);
    snprintf(c, sizeof(c), "%s\\dossier\\c.txt", dir);
    snprintf(zip, sizeof(zip), "%s\\test.zip", dir);
    snprintf(bak, sizeof(bak), "%s\\avant.zip", dir);
    DeleteFileA(zip); DeleteFileA(bak);
    CreateDirectoryA(sub, NULL);
    static char big[60000];
    for (size_t i = 0; i < sizeof(big); i++) big[i] = "File Comet ecrit ses zip. "[i % 26];
    CHECK(zw_write_file(a, big, sizeof(big)));
    CHECK(zw_write_file(b, "", 0));
    CHECK(zw_write_file(c, "cccc", 4));

    // Creation : un fichier compresse, un vide, un dossier et son contenu, un dossier vide.
    ZipAdd add[4] = { { a, "texte.txt" }, { b, "vide.bin" }, { sub, "dossier" }, { NULL, "vide" } };
    ZipEdit e;
    memset(&e, 0, sizeof(e));
    e.zip = zip; e.create = 1; e.add = add; e.nadd = 4;
    char err[512];
    CHECK_EQ(zipw_apply(&e, err, sizeof(err)), ZW_OK);
    static char got[60000];
    CHECK_EQ(zw_read_entry(zip, "texte.txt", got, sizeof(got)), sizeof(big));
    CHECK(memcmp(got, big, sizeof(big)) == 0);
    CHECK_EQ(zw_read_entry(zip, "vide.bin", got, sizeof(got)), 0);
    CHECK_EQ(zw_read_entry(zip, "dossier/c.txt", got, sizeof(got)), 4);
    int isd = 0;
    CHECK(zipw_exists(zip, "vide", &isd) == 1 && isd == 1);
    CHECK(zipw_exists(zip, "DOSSIER", &isd) == 1 && isd == 1);
    CHECK(zipw_exists(zip, "absent", NULL) == 0);
    // Creer par-dessus une archive existante : refuse, rien n'est ecrase.
    CHECK_EQ(zipw_apply(&e, err, sizeof(err)), ZW_ERR_REPLACE);

    // Modification : retirer un fichier, renommer un dossier (son contenu suit), ajouter.
    const char *del[1] = { "vide.bin" };
    const char *rf[1] = { "dossier" }, *rt[1] = { "Renommé" };
    ZipAdd add2[1] = { { c, "Renommé/d.txt" } };
    memset(&e, 0, sizeof(e));
    e.zip = zip; e.del = del; e.ndel = 1; e.ren_from = rf; e.ren_to = rt; e.nren = 1;
    e.add = add2; e.nadd = 1; e.backup = bak;
    CHECK_EQ(zipw_apply(&e, err, sizeof(err)), ZW_OK);
    CHECK_EQ(zw_read_entry(zip, "vide.bin", got, sizeof(got)), -1);
    CHECK_EQ(zw_read_entry(zip, "Renommé/c.txt", got, sizeof(got)), 4);
    CHECK_EQ(zw_read_entry(zip, "Renommé/d.txt", got, sizeof(got)), 4);
    CHECK_EQ(zw_read_entry(zip, "dossier/c.txt", got, sizeof(got)), -1);
    CHECK_EQ(zw_read_entry(zip, "texte.txt", got, sizeof(got)), sizeof(big));   // recopie brute intacte
    // L'ancienne version est gardee, intacte, pour l'annulation.
    CHECK_EQ(zw_read_entry(bak, "vide.bin", got, sizeof(got)), 0);
    CHECK_EQ(zw_read_entry(bak, "dossier/c.txt", got, sizeof(got)), 4);
    // Archive d'origine illisible : refus propre, aucun fichier temporaire laisse.
    memset(&e, 0, sizeof(e));
    char notzip[MAX_PATH];
    snprintf(notzip, sizeof(notzip), "%s\\pas-un-zip.zip", dir);
    CHECK(zw_write_file(notzip, "pas un zip", 10));
    e.zip = notzip; e.del = del; e.ndel = 1;
    CHECK_EQ(zipw_apply(&e, err, sizeof(err)), ZW_ERR_SRC);
    char tmpn[MAX_PATH];
    snprintf(tmpn, sizeof(tmpn), "%s.fctmp", notzip);
    CHECK(GetFileAttributesA(tmpn) == INVALID_FILE_ATTRIBUTES);

    DeleteFileA(a); DeleteFileA(b); DeleteFileA(c); DeleteFileA(zip); DeleteFileA(bak); DeleteFileA(notzip);
    RemoveDirectoryA(sub); RemoveDirectoryA(dir);
}

// --- Extraction (fs/zipwrite.c : zipw_extract, inflate en flux de fs/zipfmt.c) ---
static long long zx_file(const char *path, char *out, size_t cap) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    size_t n = fread(out, 1, cap, f);
    fclose(f);
    return (long long)n;
}

static void test_zipextract(void) {
    // Noms : ce qui passe, ce qui ne passe pas.
    CHECK(zipw_name_safe("a.txt", 5));
    CHECK(zipw_name_safe("console.txt", 11));
    CHECK(zipw_name_safe("COM", 3));
    CHECK(!zipw_name_safe("", 0));
    CHECK(!zipw_name_safe("..", 2));
    CHECK(!zipw_name_safe(".", 1));
    CHECK(!zipw_name_safe("a:b", 3));
    CHECK(!zipw_name_safe("CON", 3));
    CHECK(!zipw_name_safe("nul.txt", 7));
    CHECK(!zipw_name_safe("Com1", 4));
    CHECK(!zipw_name_safe("lpt9.log", 8));
    CHECK(!zipw_name_safe("fin.", 4));
    CHECK(!zipw_name_safe("fin ", 4));
    CHECK(!zipw_name_safe("a?", 2));

    char dir[MAX_PATH], big[MAX_PATH], sub[MAX_PATH], c[MAX_PATH], zip[MAX_PATH], out[MAX_PATH], o2[MAX_PATH];
    if (!GetTempPathA(MAX_PATH, dir)) return;
    strcat_s(dir, sizeof(dir), "fc_zipextract");
    CreateDirectoryA(dir, NULL);
    snprintf(big, sizeof(big), "%s\\gros.bin", dir);
    snprintf(sub, sizeof(sub), "%s\\dossier", dir);
    snprintf(c, sizeof(c), "%s\\dossier\\c.txt", dir);
    snprintf(zip, sizeof(zip), "%s\\x.zip", dir);
    DeleteFileA(zip);
    CreateDirectoryA(sub, NULL);
    // 300 Kio : du texte qui se compresse (references en arriere, l'anneau tourne plusieurs
    // fois) puis de l'aleatoire (blocs stockes).
    static char data[300000], got[300000];
    unsigned st = 12345;
    for (size_t i = 0; i < sizeof(data); i++) {
        st = st * 1103515245u + 12345u;
        data[i] = i < sizeof(data) / 2 ? "abcdefgh ijklmnop\n"[(st >> 16) % 18] : (char)(st >> 16);
    }
    CHECK(zw_write_file(big, data, sizeof(data)));
    CHECK(zw_write_file(c, "cccc", 4));
    ZipAdd add[5] = { { big, "gros.bin" }, { sub, "dossier" }, { NULL, "dossier/vide" },
                      { c, "pieges/../evil.txt" }, { c, "pieges/CON" } };
    ZipAdd add2[1] = { { c, "pieges/ok.txt" } };
    ZipEdit e;
    memset(&e, 0, sizeof(e));
    e.zip = zip; e.create = 1; e.add = add; e.nadd = 5;
    char err[512];
    CHECK_EQ(zipw_apply(&e, err, sizeof(err)), ZW_OK);
    memset(&e, 0, sizeof(e));
    e.zip = zip; e.add = add2; e.nadd = 1;
    CHECK_EQ(zipw_apply(&e, err, sizeof(err)), ZW_OK);

    // Un fichier, sous un autre nom ; un dossier entier (sous-dossier vide compris).
    snprintf(out, sizeof(out), "%s\\sortie.bin", dir);
    snprintf(o2, sizeof(o2), "%s\\copie", dir);
    const char *in1[2] = { "gros.bin", "DOSSIER" }, *ou1[2] = { out, o2 };
    ZipExtract x;
    memset(&x, 0, sizeof(x));
    x.zip = zip; x.inner = in1; x.out = ou1; x.n = 2;
    CHECK_EQ(zipw_extract(&x, err, sizeof(err)), ZW_OK);
    CHECK_EQ(x.skipped, 0);
    CHECK_EQ(zx_file(out, got, sizeof(got)), (long long)sizeof(data));
    CHECK(memcmp(got, data, sizeof(data)) == 0);
    char p2[MAX_PATH];
    snprintf(p2, sizeof(p2), "%s\\c.txt", o2);
    CHECK_EQ(zx_file(p2, got, sizeof(got)), 4);
    snprintf(p2, sizeof(p2), "%s\\vide", o2);
    DWORD at = GetFileAttributesA(p2);
    CHECK(at != INVALID_FILE_ATTRIBUTES && (at & FILE_ATTRIBUTE_DIRECTORY));
    // La date du fichier extrait est celle de l'archive (donc celle de l'original) ; celle d'un
    // dossier aussi, bien qu'on ait ecrit dedans apres l'avoir cree.
    {
        WIN32_FILE_ATTRIBUTE_DATA a1, a2;
        CHECK(GetFileAttributesExA(big, GetFileExInfoStandard, &a1) && GetFileAttributesExA(out, GetFileExInfoStandard, &a2));
        CHECK(CompareFileTime(&a1.ftLastWriteTime, &a2.ftLastWriteTime) == 0);
        CHECK(GetFileAttributesExA(sub, GetFileExInfoStandard, &a1) && GetFileAttributesExA(o2, GetFileExInfoStandard, &a2));
        CHECK(CompareFileTime(&a1.ftLastWriteTime, &a2.ftLastWriteTime) == 0);
    }
    DeleteFileA(out); RemoveDirectoryA(p2);
    snprintf(p2, sizeof(p2), "%s\\c.txt", o2); DeleteFileA(p2);
    RemoveDirectoryA(o2);

    // Noms pieges : ecartes et comptes, rien n'est ecrit hors du dossier vise.
    char o3[MAX_PATH], evil[MAX_PATH];
    snprintf(o3, sizeof(o3), "%s\\pieges", dir);
    snprintf(evil, sizeof(evil), "%s\\evil.txt", dir);
    const char *in3[1] = { "pieges" }, *ou3[1] = { o3 };
    memset(&x, 0, sizeof(x));
    x.zip = zip; x.inner = in3; x.out = ou3; x.n = 1;
    CHECK_EQ(zipw_extract(&x, err, sizeof(err)), ZW_OK);
    CHECK_EQ(x.skipped, 2);
    CHECK(GetFileAttributesA(evil) == INVALID_FILE_ATTRIBUTES);
    snprintf(p2, sizeof(p2), "%s\\ok.txt", o3);
    CHECK_EQ(zx_file(p2, got, sizeof(got)), 4);
    DeleteFileA(p2); RemoveDirectoryA(o3);

    // Element absent : erreur, qui le nomme.
    const char *in4[1] = { "absent" };
    memset(&x, 0, sizeof(x));
    x.zip = zip; x.inner = in4; x.out = ou1; x.n = 1;
    CHECK_EQ(zipw_extract(&x, err, sizeof(err)), ZW_ERR_SRC);
    CHECK(strcmp(err, "absent") == 0);

    // Archive abimee au milieu des donnees du gros fichier : refus, et pas de fichier a moitie.
    {
        FILE *f = fopen(zip, "r+b");
        CHECK(f != NULL);
        if (f) {
            fseek(f, 40000, SEEK_SET);
            int ch = fgetc(f);
            fseek(f, 40000, SEEK_SET);
            fputc(ch ^ 0x55, f);
            fclose(f);
        }
        memset(&x, 0, sizeof(x));
        x.zip = zip; x.inner = in1; x.out = ou1; x.n = 1;
        CHECK_EQ(zipw_extract(&x, err, sizeof(err)), ZW_ERR_CORRUPT);
        CHECK(strcmp(err, "gros.bin") == 0);
        CHECK(GetFileAttributesA(out) == INVALID_FILE_ATTRIBUTES);
    }

    DeleteFileA(big); DeleteFileA(c); DeleteFileA(zip);
    RemoveDirectoryA(sub); RemoveDirectoryA(dir);
}

// --- Copie d'archive a archive (zipw_apply : xzip/xfrom/xto), donnees recopiees brutes ---
static unsigned long long zc_csize(const char *zip, const char *name) {
    ZipArchive za;
    unsigned long long r = 0xFFFFFFFFu;
    if (!zip_open(zip, &za)) return r;
    for (int i = 0; i < za.count; i++) if (_stricmp(za.entries[i].name, name) == 0) { r = za.entries[i].csize; break; }
    zip_close(&za);
    return r;
}

static void test_zipcopy(void) {
    char dir[MAX_PATH], a[MAX_PATH], sub[MAX_PATH], c[MAX_PATH], za_[MAX_PATH], zb[MAX_PATH];
    if (!GetTempPathA(MAX_PATH, dir)) return;
    strcat_s(dir, sizeof(dir), "fc_zipcopy");
    CreateDirectoryA(dir, NULL);
    snprintf(a, sizeof(a), "%s\\texte.txt", dir);
    snprintf(sub, sizeof(sub), "%s\\dossier", dir);
    snprintf(c, sizeof(c), "%s\\dossier\\c.txt", dir);
    snprintf(za_, sizeof(za_), "%s\\a.zip", dir);
    snprintf(zb, sizeof(zb), "%s\\b.zip", dir);
    DeleteFileA(za_); DeleteFileA(zb);
    CreateDirectoryA(sub, NULL);
    static char big[50000], got[50000];
    for (size_t i = 0; i < sizeof(big); i++) big[i] = "copie brute d'archive a archive. "[i % 32];
    CHECK(zw_write_file(a, big, sizeof(big)));
    CHECK(zw_write_file(c, "cccc", 4));
    ZipAdd addA[2] = { { a, "texte.txt" }, { sub, "dossier" } };
    ZipAdd addB[1] = { { c, "deja.txt" } };
    ZipEdit e;
    char err[512];
    memset(&e, 0, sizeof(e));
    e.zip = za_; e.create = 1; e.add = addA; e.nadd = 2;
    CHECK_EQ(zipw_apply(&e, err, sizeof(err)), ZW_OK);
    memset(&e, 0, sizeof(e));
    e.zip = zb; e.create = 1; e.add = addB; e.nadd = 1;
    CHECK_EQ(zipw_apply(&e, err, sizeof(err)), ZW_OK);

    // A -> B : un dossier entier, et un fichier renomme dans un sous-dossier.
    const char *xf[2] = { "dossier", "texte.txt" }, *xt[2] = { "copie", "sous/renomme.txt" };
    memset(&e, 0, sizeof(e));
    e.zip = zb; e.xzip = za_; e.xfrom = xf; e.xto = xt; e.nx = 2;
    CHECK_EQ(zipw_apply(&e, err, sizeof(err)), ZW_OK);
    CHECK_EQ(zw_read_entry(zb, "deja.txt", got, sizeof(got)), 4);
    CHECK_EQ(zw_read_entry(zb, "copie/c.txt", got, sizeof(got)), 4);
    CHECK_EQ(zw_read_entry(zb, "sous/renomme.txt", got, sizeof(got)), (long long)sizeof(big));
    CHECK(memcmp(got, big, sizeof(big)) == 0);
    int isd = 0;
    CHECK(zipw_exists(zb, "copie", &isd) == 1 && isd == 1);
    // Recopie BRUTE : meme taille compressee qu'a la source.
    CHECK(zc_csize(zb, "sous/renomme.txt") == zc_csize(za_, "texte.txt"));
    // La source n'a pas bouge.
    CHECK_EQ(zw_read_entry(za_, "texte.txt", got, sizeof(got)), (long long)sizeof(big));

    // Dans la MEME archive : copier un dossier dans lui-meme ne boucle pas.
    const char *xf2[1] = { "dossier" }, *xt2[1] = { "dossier/dedans" };
    memset(&e, 0, sizeof(e));
    e.zip = za_; e.xzip = za_; e.xfrom = xf2; e.xto = xt2; e.nx = 1;
    CHECK_EQ(zipw_apply(&e, err, sizeof(err)), ZW_OK);
    CHECK_EQ(zw_read_entry(za_, "dossier/c.txt", got, sizeof(got)), 4);
    CHECK_EQ(zw_read_entry(za_, "dossier/dedans/c.txt", got, sizeof(got)), 4);
    CHECK_EQ(zw_read_entry(za_, "dossier/dedans/dedans/c.txt", got, sizeof(got)), -1);

    // Element absent de la source : refus, qui le nomme ; la destination est intacte.
    const char *xf3[1] = { "absent" }, *xt3[1] = { "x" };
    memset(&e, 0, sizeof(e));
    e.zip = zb; e.xzip = za_; e.xfrom = xf3; e.xto = xt3; e.nx = 1;
    CHECK_EQ(zipw_apply(&e, err, sizeof(err)), ZW_ERR_SRC);
    CHECK(strcmp(err, "absent") == 0);
    CHECK_EQ(zw_read_entry(zb, "copie/c.txt", got, sizeof(got)), 4);

    DeleteFileA(a); DeleteFileA(c); DeleteFileA(za_); DeleteFileA(zb);
    RemoveDirectoryA(sub); RemoveDirectoryA(dir);
}

// --- Ecriture tar / tar.gz (fs/tarwrite.c, par zipw_apply) ---
// En-tete ustar fait main, pour une archive "venue d'ailleurs" (lien symbolique, proprietaire).
static void tw_hdr(unsigned char *h, const char *name, unsigned long long size, char type, const char *link) {
    memset(h, 0, 512);
    snprintf((char *)h, 100, "%s", name);
    snprintf((char *)h + 100, 8, "%07o", type == '5' ? 0755u : 0640u);
    snprintf((char *)h + 108, 8, "%07o", 1000u);
    snprintf((char *)h + 116, 8, "%07o", 1000u);
    snprintf((char *)h + 124, 12, "%011llo", size);
    snprintf((char *)h + 136, 12, "%011o", 1700000000u);
    h[156] = (unsigned char)type;
    if (link) snprintf((char *)h + 157, 100, "%s", link);
    memcpy(h + 257, "ustar\0" "00", 8);
    snprintf((char *)h + 265, 32, "user");
    snprintf((char *)h + 297, 32, "users");
    memset(h + 148, ' ', 8);
    unsigned sum = 0;
    for (int i = 0; i < 512; i++) sum += h[i];
    snprintf((char *)h + 148, 8, "%06o", sum);
    h[155] = ' ';
}

static int tw_kind(const char *path) {
    ZipArchive za;
    if (!zip_open(path, &za)) return -1;
    int k = za.kind;
    zip_close(&za);
    return k;
}

static void test_tarwrite(void) {
    char dir[MAX_PATH], a[MAX_PATH], b[MAX_PATH], sub[MAX_PATH], c[MAX_PATH], tgz[MAX_PATH], tar[MAX_PATH];
    char bak[MAX_PATH], ext[MAX_PATH], zip[MAX_PATH], tmpn[MAX_PATH + 8];
    if (!GetTempPathA(MAX_PATH, dir)) return;
    strcat_s(dir, sizeof(dir), "fc_tarwrite");
    CreateDirectoryA(dir, NULL);
    snprintf(a, sizeof(a), "%s\\texte.txt", dir);
    snprintf(b, sizeof(b), "%s\\vide.bin", dir);
    snprintf(sub, sizeof(sub), "%s\\dossier", dir);
    snprintf(c, sizeof(c), "%s\\dossier\\c.txt", dir);
    snprintf(tgz, sizeof(tgz), "%s\\test.tar.gz", dir);
    snprintf(tar, sizeof(tar), "%s\\test.tar", dir);
    snprintf(bak, sizeof(bak), "%s\\avant.tar.gz", dir);
    snprintf(ext, sizeof(ext), "%s\\ailleurs.tar", dir);
    snprintf(zip, sizeof(zip), "%s\\vers.zip", dir);
    DeleteFileA(tgz); DeleteFileA(tar); DeleteFileA(bak); DeleteFileA(ext); DeleteFileA(zip);
    CreateDirectoryA(sub, NULL);
    static char big[60000], got[60000];
    for (size_t i = 0; i < sizeof(big); i++) big[i] = "un tar.gz ecrit au vol. "[i % 24];
    CHECK(zw_write_file(a, big, sizeof(big)));
    CHECK(zw_write_file(b, "", 0));
    CHECK(zw_write_file(c, "cccc", 4));
    // Nom de plus de 100 octets et non ASCII : il part dans un en-tete PAX.
    char longn[300];
    snprintf(longn, sizeof(longn), "%s", "sous/Été ");
    for (int i = 0; i < 12; i++) strcat_s(longn, sizeof(longn), "tres-long-");
    strcat_s(longn, sizeof(longn), "fin.txt");

    // Creation d'un .tar.gz : fichiers, dossier et contenu, dossier vide, nom long.
    ZipAdd add[5] = { { a, "texte.txt" }, { b, "vide.bin" }, { sub, "dossier" }, { NULL, "vide" }, { c, longn } };
    ZipEdit e;
    memset(&e, 0, sizeof(e));
    e.zip = tgz; e.create = 1; e.add = add; e.nadd = 5;
    char err[512];
    CHECK_EQ(zipw_apply(&e, err, sizeof(err)), ZW_OK);
    CHECK_EQ(tw_kind(tgz), ARC_TGZ);
    CHECK_EQ(zw_read_entry(tgz, "texte.txt", got, sizeof(got)), (long long)sizeof(big));
    CHECK(memcmp(got, big, sizeof(big)) == 0);
    CHECK_EQ(zw_read_entry(tgz, "vide.bin", got, sizeof(got)), 0);
    CHECK_EQ(zw_read_entry(tgz, "dossier/c.txt", got, sizeof(got)), 4);
    CHECK_EQ(zw_read_entry(tgz, longn, got, sizeof(got)), 4);
    int isd = 0;
    CHECK(zipw_exists(tgz, "vide", &isd) == 1 && isd == 1);
    CHECK_EQ(zipw_apply(&e, err, sizeof(err)), ZW_ERR_REPLACE);

    // Modification : retirer, renommer un dossier (son contenu suit), ajouter ; sauvegarde gardee.
    const char *del[1] = { "vide.bin" };
    const char *rf[1] = { "dossier" }, *rt[1] = { "Renommé" };
    ZipAdd add2[1] = { { c, "Renommé/d.txt" } };
    memset(&e, 0, sizeof(e));
    e.zip = tgz; e.del = del; e.ndel = 1; e.ren_from = rf; e.ren_to = rt; e.nren = 1;
    e.add = add2; e.nadd = 1; e.backup = bak;
    CHECK_EQ(zipw_apply(&e, err, sizeof(err)), ZW_OK);
    CHECK_EQ(tw_kind(tgz), ARC_TGZ);
    CHECK_EQ(zw_read_entry(tgz, "vide.bin", got, sizeof(got)), -1);
    CHECK_EQ(zw_read_entry(tgz, "Renommé/c.txt", got, sizeof(got)), 4);
    CHECK_EQ(zw_read_entry(tgz, "Renommé/d.txt", got, sizeof(got)), 4);
    CHECK_EQ(zw_read_entry(tgz, "dossier/c.txt", got, sizeof(got)), -1);
    CHECK_EQ(zw_read_entry(tgz, "texte.txt", got, sizeof(got)), (long long)sizeof(big));
    CHECK(memcmp(got, big, sizeof(big)) == 0);
    CHECK_EQ(zw_read_entry(tgz, longn, got, sizeof(got)), 4);
    CHECK_EQ(zw_read_entry(bak, "vide.bin", got, sizeof(got)), 0);
    snprintf(tmpn, sizeof(tmpn), "%s.fctmp", tgz);
    CHECK(GetFileAttributesA(tmpn) == INVALID_FILE_ATTRIBUTES);

    // Un .tar simple : enregistrements entiers de 10 Kio, en-tete ustar.
    ZipAdd add3[1] = { { sub, "d" } };
    memset(&e, 0, sizeof(e));
    e.zip = tar; e.create = 1; e.add = add3; e.nadd = 1;
    CHECK_EQ(zipw_apply(&e, err, sizeof(err)), ZW_OK);
    CHECK_EQ(tw_kind(tar), ARC_TAR);
    {
        static unsigned char raw[20480];
        long long n = zx_file(tar, (char *)raw, sizeof(raw));
        CHECK(n > 0 && n % 10240 == 0);
        CHECK(n >= 512 && memcmp(raw + 257, "ustar\0" "00", 8) == 0);
    }
    CHECK_EQ(zw_read_entry(tar, "d/c.txt", got, sizeof(got)), 4);

    // Une archive venue d'ailleurs : lien symbolique, proprietaire, droits. Ce que le listing ne
    // montre pas doit survivre a une modification, octet pour octet.
    {
        static unsigned char t0[512 * 8], t1[20480];
        memset(t0, 0, sizeof(t0));
        tw_hdr(t0, "lien", 0, '2', "cible.txt");
        tw_hdr(t0 + 512, "cible.txt", 5, '0', NULL);
        memcpy(t0 + 1024, "cible", 5);
        tw_hdr(t0 + 1536, "jete.txt", 4, '0', NULL);
        memcpy(t0 + 2048, "jete", 4);
        CHECK(zw_write_file(ext, t0, sizeof(t0)));   // + 2 blocs nuls (et plus)
        const char *del2[1] = { "jete.txt" };
        ZipAdd add4[1] = { { c, "neuf.txt" } };
        memset(&e, 0, sizeof(e));
        e.zip = ext; e.del = del2; e.ndel = 1; e.add = add4; e.nadd = 1;
        CHECK_EQ(zipw_apply(&e, err, sizeof(err)), ZW_OK);
        long long n = zx_file(ext, (char *)t1, sizeof(t1));
        CHECK(n >= 1536 && memcmp(t1, t0, 1536) == 0);   // lien + cible.txt (en-tete et donnees) intacts
        CHECK_EQ(zw_read_entry(ext, "jete.txt", got, sizeof(got)), -1);
        CHECK_EQ(zw_read_entry(ext, "neuf.txt", got, sizeof(got)), 4);
        CHECK_EQ(zw_read_entry(ext, "cible.txt", got, sizeof(got)), 5);
        // Renommer garde droits et proprietaire (l'en-tete d'origine sert de modele).
        const char *rf2[1] = { "cible.txt" }, *rt2[1] = { "autre.txt" };
        memset(&e, 0, sizeof(e));
        e.zip = ext; e.ren_from = rf2; e.ren_to = rt2; e.nren = 1;
        CHECK_EQ(zipw_apply(&e, err, sizeof(err)), ZW_OK);
        n = zx_file(ext, (char *)t1, sizeof(t1));
        CHECK(n >= 1536 && memcmp(t1, t0, 512) == 0);
        CHECK(memcmp(t1 + 512, "autre.txt", 10) == 0);
        CHECK(memcmp(t1 + 512 + 100, t0 + 512 + 100, 48) == 0);       // droits, uid, gid, taille, date
        CHECK(memcmp(t1 + 512 + 257, t0 + 512 + 257, 72) == 0);       // magic, version, user, group
        CHECK_EQ(zw_read_entry(ext, "autre.txt", got, sizeof(got)), 5);
    }

    // D'un format a l'autre : tar.gz -> zip (decompresse, recompresse), zip -> tar.
    ZipAdd add5[1] = { { b, "deja.bin" } };
    memset(&e, 0, sizeof(e));
    e.zip = zip; e.create = 1; e.add = add5; e.nadd = 1;
    CHECK_EQ(zipw_apply(&e, err, sizeof(err)), ZW_OK);
    const char *xf[2] = { "texte.txt", "Renommé" }, *xt[2] = { "copie.txt", "R" };
    memset(&e, 0, sizeof(e));
    e.zip = zip; e.xzip = tgz; e.xfrom = xf; e.xto = xt; e.nx = 2;
    CHECK_EQ(zipw_apply(&e, err, sizeof(err)), ZW_OK);
    CHECK_EQ(tw_kind(zip), ARC_ZIP);
    CHECK_EQ(zw_read_entry(zip, "copie.txt", got, sizeof(got)), (long long)sizeof(big));
    CHECK(memcmp(got, big, sizeof(big)) == 0);
    CHECK_EQ(zw_read_entry(zip, "R/d.txt", got, sizeof(got)), 4);
    const char *xf2[1] = { "copie.txt" }, *xt2[1] = { "du-zip.txt" };
    memset(&e, 0, sizeof(e));
    e.zip = tar; e.xzip = zip; e.xfrom = xf2; e.xto = xt2; e.nx = 1;
    CHECK_EQ(zipw_apply(&e, err, sizeof(err)), ZW_OK);
    CHECK_EQ(zw_read_entry(tar, "du-zip.txt", got, sizeof(got)), (long long)sizeof(big));
    CHECK(memcmp(got, big, sizeof(big)) == 0);
    CHECK_EQ(zw_read_entry(tar, "d/c.txt", got, sizeof(got)), 4);

    // Lecture seule : 7z et tar.xz refusent d'etre ecrits.
    char ro[MAX_PATH];
    snprintf(ro, sizeof(ro), "%s\\non.7z", dir);
    memset(&e, 0, sizeof(e));
    e.zip = ro; e.create = 1; e.add = add5; e.nadd = 1;
    CHECK_EQ(zipw_apply(&e, err, sizeof(err)), ZW_ERR_UNSUPPORTED);
    snprintf(ro, sizeof(ro), "%s\\non.tar.xz", dir);
    e.zip = ro;
    CHECK_EQ(zipw_apply(&e, err, sizeof(err)), ZW_ERR_UNSUPPORTED);
    CHECK(GetFileAttributesA(ro) == INVALID_FILE_ATTRIBUTES);
    CHECK(!zip_archive_writable("a.7z") && !zip_archive_writable("a.tar.xz") && zip_archive_writable("a.TGZ"));

    DeleteFileA(a); DeleteFileA(b); DeleteFileA(c);
    DeleteFileA(tgz); DeleteFileA(tar); DeleteFileA(bak); DeleteFileA(ext); DeleteFileA(zip);
    RemoveDirectoryA(sub); RemoveDirectoryA(dir);
}

// --- Comparaison de dossiers (fs/dircmp.c) ---
static void dc_file(const char *dir, const char *rel, const char *data, unsigned long long mt) {
    char p[MAX_PATH];
    snprintf(p, sizeof(p), "%s\\%s", dir, rel);
    CHECK(zw_write_file(p, data, strlen(data)));
    HANDLE h = CreateFileA(p, FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    FILETIME ft; ft.dwLowDateTime = (DWORD)mt; ft.dwHighDateTime = (DWORD)(mt >> 32);
    if (h != INVALID_HANDLE_VALUE) { SetFileTime(h, NULL, NULL, &ft); CloseHandle(h); }
}
static void dc_mkdir(const char *dir, const char *rel) {
    char p[MAX_PATH];
    snprintf(p, sizeof(p), "%s\\%s", dir, rel);
    CreateDirectoryA(p, NULL);
}
static const DcRow *dc_find(const DcResult *r, const char *rel) {
    for (int i = 0; i < r->n; i++) if (strcmp(dircmp_rel(r, i), rel) == 0) return &r->rows[i];
    return NULL;
}
static int dc_state(const DcResult *r, const char *rel) { const DcRow *w = dc_find(r, rel); return w ? w->state : -1; }
static int dc_index(const DcResult *r, const char *rel) { for (int i = 0; i < r->n; i++) if (strcmp(dircmp_rel(r, i), rel) == 0) return i; return -1; }
static void dc_rmtree(const char *d) {
    char pat[MAX_PATH]; snprintf(pat, sizeof(pat), "%s\\*", d);
    WIN32_FIND_DATAA fd; HANDLE h = FindFirstFileA(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, "..")) continue;
            char c[MAX_PATH]; snprintf(c, sizeof(c), "%s\\%s", d, fd.cFileName);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) dc_rmtree(c); else DeleteFileA(c);
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryA(d);
}

static void test_fuzzy(void) {
    // Des reglages (titre, description, mots-cles) et le classement attendu par requete.
    static const char *opt[][3] = {
        { "Theme", "Color palette for the whole interface.", "colors,dark,light" },
        { "Language", "Interface language.", NULL },
        { "Animations", "Animates popups, scrolling and the text cursor.", "motion" },
        { "Font Size", "Adjusts the size of every text.", NULL },
        { "Font", "Typeface used for the whole interface.", "typeface" },
        { "VSync", "Synchronizes rendering with the display to avoid tearing.", NULL },
        { "Frame Rate Cap", "Maximum frames per second; Auto follows the display.", "fps" },
        { "Recent Folders", "Remembers visited folders in the sidebar.", "history" },
        { "Thumbnails", "Image, video and document previews in icon views.", "images,previews" },
        { "Show Extensions", "Shows or hides the extension of every file name.", "suffix" },
        { "Hidden Files", "Lists hidden files and dot files such as .gitignore.", "dotfiles" },
        { "System Files", "Lists files the system marks as protected.", NULL },
        { "Folder Sizes", "Calculates the total size of each folder.", "disk,usage" },
        { "Single Click", "Opens items with a single click.", NULL },
        { "Git Status", "Marks changed files, dims ignored ones, shows the branch.", "repository" },
        { "Compact Paths", "Shortens long paths in the address bar.", NULL },
        { "Alternating Rows", "Shades every other row so long rows stay readable.", "stripes" },
        { "Rounded Corners", "Rounds the corners of popups, buttons and selections.", NULL },
        { "Tooltips", "Shows a hint when hovering files and buttons.", "hints" },
        { "Scroll Past End", "Lets the list scroll beyond its last item.", NULL },
        { "Startup Layout", "Session, location or layout loaded at startup.", NULL },
        { "Inactive Pane Opacity", "Dims the inactive pane so the active one stands out.", NULL },
    };
    enum { NOPT = (int)(sizeof(opt) / sizeof(opt[0])) };
    static const char *q[] = { "f", "s", "e", "fs", "size", "font", "sh", "tgl", "pre", "ro", "dis", "zz" };
    static const int want[][19] = {   // indices dans opt, -1 = fin
        { 6, 4, 10, 3, 12, 11, 7, 9, 1, -1 },
        { 9, 12, 16, 18, 8, 13, 20, 3, 14, 7, 11, 19, 10, 0, 15, 5, 6, 2, -1 },
        { 12, 8, 16, 1, 10, 3, 0, 13, 4, 19, 9, 7, 11, 14, 6, 17, -1 },
        { 3, 10, 6, 11, 12, -1 },
        { 3, 12, 5, -1 },
        { 3, 4, 7, -1 },
        { 9, 15, 18, 16, 14, 3, -1 },
        { 13, -1 },
        { 8, 11, -1 },
        { 17, 16, 19, 2, 11, 5, 14, -1 },
        { 12, 6, 5, 10, 21, 14, -1 },
        { -1 },
    };
    static const int wscore[][19] = {
        { 228, 216, 130, 120, 95, 82, 69, 42, 31, 0 },
        { 250, 249, 174, 170, 158, 127, 122, 113, 109, 107, 106, 99, 87, 80, 79, 73, 57, 41, 0 },
        { 129, 122, 107, 104, 89, 79, 71, 66, 65, 53, 52, 44, 39, 13, 8, 4, 0 },
        { 154, 138, 122, 87, 45, 0 },
        { 1179, 1139, 181, 0 },
        { 735, 719, 53, 0 },
        { 470, 179, 166, 155, 90, 7, 0 },
        { 37, 0 },
        { 806, 132, 0 },
        { 459, 393, 382, 110, 110, 98, 73, 0 },
        { 617, 251, 248, 190, 152, 107, 0 },
        { 0 },
    };
    for (int k = 0; k < (int)(sizeof(q) / sizeof(q[0])); k++) {
        FuzzyRank r[NOPT];
        int n = 0;
        for (int i = 0; i < NOPT; i++) {
            int sc = 0;
            if (fuzzy_score_item(q[k], opt[i][0], opt[i][1], opt[i][2], &sc, NULL, NULL) && sc > 0) {
                r[n].item = i; r[n].score = sc; n++;
            }
        }
        fuzzy_rank_sort(r, n);
        int m = 0;
        while (want[k][m] >= 0) m++;
        CHECK_EQ(n, m);
        for (int i = 0; i < n && i < m; i++) { CHECK_EQ(r[i].item, want[k][i]); CHECK_EQ(r[i].score, wscore[k][i]); }
    }
    // Lettres surlignees : "tgl" dans "Toggle..." prend le SECOND g (lettres consecutives).
    FuzzyMarks tm, dm;
    int sc = 0;
    CHECK(fuzzy_score_item("tgl", "Word Wrap", "Toggle wrapping of long lines.", NULL, &sc, &tm, &dm));
    CHECK_EQ(tm.n, 0);
    CHECK_EQ(dm.n, 3);
    CHECK_EQ(dm.pos[0], 0); CHECK_EQ(dm.pos[1], 3); CHECK_EQ(dm.pos[2], 4);
    // Sans casse ni accents ; positions en caracteres, pas en octets.
    CHECK(fuzzy_score_item("apercu", "Aper\xC3\xA7u", "", NULL, &sc, &tm, NULL));
    CHECK_EQ(tm.n, 6);
    CHECK_EQ(tm.pos[5], 5);
    CHECK(sc > 0);
    // Plusieurs mots : l'option qui les contient TOUS passe devant, meme plus longue et avec le
    // premier mot plus loin -- un mot absent ne doit pas etre gratuit.
    {   int one = 0, both = 0;
        CHECK(fuzzy_score_item("size max", "Size", "Changes the size.", NULL, &one, NULL, NULL));
        CHECK(fuzzy_score_item("size max", "Search: maximum file size", "", NULL, &both, NULL, NULL));
        CHECK(both > one); }
    // Rien : lettres absentes, requete vide.
    CHECK(!fuzzy_score_item("xyz", "Font", "Size", NULL, &sc, NULL, NULL));
    CHECK_EQ(sc, 0);
    CHECK(!fuzzy_score_item("", "Font", "Size", NULL, &sc, NULL, NULL));
}

static void test_path_normalize(void) {
    static const char *c[][2] = {
        { "C:/", "C:\\" }, { "c:/", "c:\\" }, { "C:", "C:\\" }, { "C:\\", "C:\\" },
        { "C:/Users/x/", "C:\\Users\\x" }, { "C:\\a\\\\b\\", "C:\\a\\b" }, { "C:/a//b", "C:\\a\\b" },
        { "//srv/share/d", "\\\\srv\\share\\d" }, { "\\\\srv\\share\\", "\\\\srv\\share" },
        { "::ThisPC", "::ThisPC" }, { "\\\\?\\C:\\a", "\\\\?\\C:\\a" }, { "", "" },
        { "C:\\x.zip\\in/dir", "C:\\x.zip\\in\\dir" },
    };
    for (int i = 0; i < (int)(sizeof(c) / sizeof(c[0])); i++) {
        char out[256];
        files_path_normalize(c[i][0], out, (int)sizeof(out));
        CHECK(strcmp(out, c[i][1]) == 0);
    }
    char tiny[4];
    files_path_normalize("C:/abcdef", tiny, (int)sizeof(tiny));   // tronque, termine, sans debord
    CHECK(strlen(tiny) <= 3);
}

static void test_dircmp(void) {
    const unsigned long long T = 133400000000000000ull, S = 10000000ull;   // une date, une seconde
    // Verdict pur.
    CHECK_EQ(dircmp_verdict(10, T, 10, T, -1), DC_SAME);
    CHECK_EQ(dircmp_verdict(10, T, 10, T + S, -1), DC_SAME);              // 1 s : precision FAT
    CHECK_EQ(dircmp_verdict(10, T + 5 * S, 10, T, -1), DC_LEFT_NEWER);
    CHECK_EQ(dircmp_verdict(10, T, 12, T + 9 * S, -1), DC_RIGHT_NEWER);
    CHECK_EQ(dircmp_verdict(10, T, 12, T, -1), DC_DIFF);
    CHECK_EQ(dircmp_verdict(10, T, 10, T + 9 * S, 1), DC_SAME);           // contenu relu : meme
    CHECK_EQ(dircmp_verdict(10, T, 10, T, 0), DC_DIFF);

    char base[MAX_PATH], L[MAX_PATH], R[MAX_PATH];
    if (!GetTempPathA(MAX_PATH, base)) return;
    strcat_s(base, sizeof(base), "fc_dircmp");
    snprintf(L, sizeof(L), "%s\\gauche", base);
    snprintf(R, sizeof(R), "%s\\droite", base);
    dc_rmtree(base);
    CreateDirectoryA(base, NULL); CreateDirectoryA(L, NULL); CreateDirectoryA(R, NULL);
    dc_file(L, "same.txt", "abc", T);            dc_file(R, "same.txt", "abc", T);
    dc_file(L, "newer.txt", "abc", T + 60 * S);  dc_file(R, "newer.txt", "abd", T);
    dc_file(L, "diff.txt", "abcd", T);           dc_file(R, "diff.txt", "ab", T);
    dc_file(L, "samesize.txt", "xyz", T);        dc_file(R, "samesize.txt", "xyw", T);
    dc_file(L, "redate.txt", "pqr", T);          dc_file(R, "redate.txt", "pqr", T + 3600 * S);
    dc_file(L, "Case.txt", "k", T);              dc_file(R, "case.TXT", "k", T);
    dc_file(L, "onlyL.txt", "l", T);             dc_file(R, "onlyR.txt", "r", T);
    dc_mkdir(L, "dirL"); dc_file(L, "dirL\\a.txt", "0123456789", T); dc_file(L, "dirL\\b.txt", "01234", T);
    dc_file(L, "kind", "f", T);                  dc_mkdir(R, "kind");
    dc_mkdir(L, "sub"); dc_mkdir(L, "sub\\deep"); dc_file(L, "sub\\deep\\x.txt", "x", T);
    dc_mkdir(R, "sub"); dc_mkdir(R, "sub\\deep"); dc_file(R, "sub\\deep\\x.txt", "x", T);
    dc_mkdir(L, "sub2"); dc_mkdir(L, "sub2\\deep"); dc_file(L, "sub2\\deep\\y.txt", "y1", T);
    dc_mkdir(R, "sub2"); dc_mkdir(R, "sub2\\deep"); dc_file(R, "sub2\\deep\\y.txt", "y22", T);

    DcOptions o;
    memset(&o, 0, sizeof(o));
    DcResult r;
    CHECK(dircmp_run(L, R, &o, &r));
    CHECK_EQ(dc_state(&r, "same.txt"), DC_SAME);
    CHECK_EQ(dc_state(&r, "newer.txt"), DC_LEFT_NEWER);
    CHECK_EQ(dc_state(&r, "diff.txt"), DC_DIFF);
    CHECK_EQ(dc_state(&r, "samesize.txt"), DC_SAME);      // non relu : taille et date egales
    CHECK_EQ(dc_state(&r, "redate.txt"), DC_RIGHT_NEWER);
    CHECK_EQ(dc_state(&r, "Case.txt"), DC_SAME);          // casse ignoree, nom de gauche
    CHECK_EQ(dc_state(&r, "onlyL.txt"), DC_LEFT_ONLY);
    CHECK_EQ(dc_state(&r, "onlyR.txt"), DC_RIGHT_ONLY);
    CHECK_EQ(dc_state(&r, "kind"), DC_KIND);
    CHECK_EQ(dc_state(&r, "sub"), DC_SAME);
    CHECK_EQ(dc_state(&r, "sub\\deep\\x.txt"), DC_SAME);
    CHECK_EQ(dc_state(&r, "sub2"), DC_DIFF);              // remonte de deux niveaux
    CHECK_EQ(dc_state(&r, "sub2\\deep"), DC_DIFF);
    CHECK_EQ(dc_state(&r, "sub2\\deep\\y.txt"), DC_DIFF);
    {
        const DcRow *d = dc_find(&r, "dirL");
        CHECK(d && d->is_dir && d->state == DC_LEFT_ONLY && d->lsize == 15 && d->litems == 2);
        CHECK(dc_find(&r, "dirL\\a.txt") == NULL);         // une seule ligne pour un dossier d'un cote
        const DcRow *x = dc_find(&r, "sub\\deep\\x.txt");
        CHECK(x && x->depth == 2);
    }
    CHECK(dc_index(&r, "sub") < dc_index(&r, "sub\\deep") && dc_index(&r, "sub\\deep") < dc_index(&r, "sub\\deep\\x.txt"));
    CHECK(dc_index(&r, "onlyL.txt") < dc_index(&r, "onlyR.txt"));
    CHECK_EQ(r.ndiff, 8);   // newer, diff, redate, onlyL, onlyR, dirL, kind, y.txt (les dossiers parents ne comptent pas)
    dircmp_free(&r);

    // Contenu relu : la meme taille et la meme date ne cachent plus rien ; une date changee seule
    // n'est plus une difference.
    o.content = 1;
    CHECK(dircmp_run(L, R, &o, &r));
    CHECK_EQ(dc_state(&r, "samesize.txt"), DC_DIFF);
    CHECK_EQ(dc_state(&r, "redate.txt"), DC_SAME);
    CHECK_EQ(dc_state(&r, "same.txt"), DC_SAME);
    CHECK_EQ(dc_state(&r, "newer.txt"), DC_LEFT_NEWER);
    CHECK(r.bytes > 0);
    dircmp_free(&r);

    // Abandon : rien n'est rendu. Dossier absent : refus.
    volatile long stop = 1;
    o.cancel = &stop;
    CHECK(!dircmp_run(L, R, &o, &r));
    CHECK_EQ(r.n, 0);
    o.cancel = NULL;
    char none[MAX_PATH]; snprintf(none, sizeof(none), "%s\\absent", base);
    CHECK(!dircmp_run(L, none, &o, &r));
    dc_rmtree(base);
}

// --- Zip64 (fs/zipfmt.c + fs/zipwrite.c). Seuils abaisses : les structures 64 bits (extras
// 0x0001 locaux et centraux, fin de repertoire 64 bits) sur de petites archives. ---
static int zz_has_z64_eocd(const char *zip) {
    FILE *f = fopen(zip, "rb");
    if (!f) return -1;
    static unsigned char tail[4096];
    fseek(f, 0, SEEK_END);
    long sz = ftell(f), from = sz > (long)sizeof(tail) ? sz - (long)sizeof(tail) : 0;
    fseek(f, from, SEEK_SET);
    size_t n = fread(tail, 1, sizeof(tail), f);
    fclose(f);
    for (size_t i = 0; i + 4 <= n; i++)
        if (tail[i] == 'P' && tail[i + 1] == 'K' && tail[i + 2] == 6 && tail[i + 3] == 7) return 1;
    return 0;
}

static void test_zip64(void) {
    char dir[MAX_PATH], big[MAX_PATH], sub[MAX_PATH], zip[MAX_PATH], zb[MAX_PATH], out[MAX_PATH];
    if (!GetTempPathA(MAX_PATH, dir)) return;
    strcat_s(dir, sizeof(dir), "fc_zip64");
    CreateDirectoryA(dir, NULL);
    snprintf(big, sizeof(big), "%s\\gros.txt", dir);
    snprintf(sub, sizeof(sub), "%s\\lot", dir);
    snprintf(zip, sizeof(zip), "%s\\z64.zip", dir);
    snprintf(zb, sizeof(zb), "%s\\autre.zip", dir);
    snprintf(out, sizeof(out), "%s\\sortie", dir);
    DeleteFileA(zip); DeleteFileA(zb);
    CreateDirectoryA(sub, NULL);
    static char data[3000], got[3000];
    for (size_t i = 0; i < sizeof(data); i++) data[i] = (char)('a' + (i * 7) % 26);
    CHECK(zw_write_file(big, data, sizeof(data)));
    char f8[MAX_PATH];
    for (int i = 0; i < 8; i++) {
        snprintf(f8, sizeof(f8), "%s\\f%d.txt", sub, i);
        CHECK(zw_write_file(f8, data, (size_t)(10 + i)));
    }
    char err[512];
    ZipEdit e;

    // Creation : tout depasse les seuils -- tailles (gros.txt), positions, nombre d'elements.
    zipw_test_z64(100, 5);
    ZipAdd add[2] = { { big, "gros.txt" }, { sub, "lot" } };
    memset(&e, 0, sizeof(e));
    e.zip = zip; e.create = 1; e.add = add; e.nadd = 2;
    CHECK_EQ(zipw_apply(&e, err, sizeof(err)), ZW_OK);
    CHECK_EQ(zz_has_z64_eocd(zip), 1);
    {
        ZipArchive za;
        CHECK(zip_open(zip, &za));
        CHECK_EQ(za.count, 10);   // gros.txt, lot/, 8 fichiers
        int found = 0;
        for (int i = 0; i < za.count; i++)
            if (strcmp(za.entries[i].name, "lot/f7.txt") == 0) { found = 1; CHECK(za.entries[i].lho > 100); CHECK(za.entries[i].usize == 17); }
        CHECK(found);
        zip_close(&za);
    }
    CHECK_EQ(zw_read_entry(zip, "gros.txt", got, sizeof(got)), (long long)sizeof(data));
    CHECK(memcmp(got, data, sizeof(data)) == 0);
    CHECK_EQ(zw_read_entry(zip, "lot/f3.txt", got, sizeof(got)), 13);

    // Modification : la relecture du repertoire (extras 0x0001) et sa reconstruction.
    const char *del[1] = { "lot/f0.txt" }, *rf[1] = { "gros.txt" }, *rt[1] = { "renomme/gros.txt" };
    ZipAdd add2[1] = { { big, "encore.txt" } };
    memset(&e, 0, sizeof(e));
    e.zip = zip; e.del = del; e.ndel = 1; e.ren_from = rf; e.ren_to = rt; e.nren = 1; e.add = add2; e.nadd = 1;
    CHECK_EQ(zipw_apply(&e, err, sizeof(err)), ZW_OK);
    CHECK_EQ(zw_read_entry(zip, "renomme/gros.txt", got, sizeof(got)), (long long)sizeof(data));
    CHECK(memcmp(got, data, sizeof(data)) == 0);
    CHECK_EQ(zw_read_entry(zip, "encore.txt", got, sizeof(got)), (long long)sizeof(data));
    CHECK_EQ(zw_read_entry(zip, "lot/f0.txt", got, sizeof(got)), -1);
    CHECK_EQ(zw_read_entry(zip, "lot/f7.txt", got, sizeof(got)), 17);

    // Copie brute vers une autre archive, et extraction, depuis une archive Zip64.
    const char *xf[1] = { "lot" }, *xt[1] = { "copie" };
    ZipAdd one[1] = { { NULL, "vide" } };
    memset(&e, 0, sizeof(e));
    e.zip = zb; e.create = 1; e.add = one; e.nadd = 1; e.xzip = zip; e.xfrom = xf; e.xto = xt; e.nx = 1;
    CHECK_EQ(zipw_apply(&e, err, sizeof(err)), ZW_OK);
    CHECK_EQ(zw_read_entry(zb, "copie/f5.txt", got, sizeof(got)), 15);
    const char *in1[1] = { "renomme/gros.txt" }, *ou1[1] = { out };
    ZipExtract x;
    memset(&x, 0, sizeof(x));
    x.zip = zip; x.inner = in1; x.out = ou1; x.n = 1;
    CHECK_EQ(zipw_extract(&x, err, sizeof(err)), ZW_OK);
    CHECK_EQ(zx_file(out, got, sizeof(got)), (long long)sizeof(data));
    DeleteFileA(out);

    // Seuils du format : Zip64 ne sert plus, l'archive redevient classique en se reecrivant.
    zipw_test_z64(0, 0);
    memset(&e, 0, sizeof(e));
    e.zip = zip; e.del = del; e.ndel = 1;   // rien a retirer de plus : simple reecriture
    CHECK_EQ(zipw_apply(&e, err, sizeof(err)), ZW_OK);
    CHECK_EQ(zz_has_z64_eocd(zip), 0);
    CHECK_EQ(zw_read_entry(zip, "renomme/gros.txt", got, sizeof(got)), (long long)sizeof(data));
    CHECK_EQ(zw_read_entry(zip, "lot/f7.txt", got, sizeof(got)), 17);

    // Aux vrais seuils : plus de 65 535 elements (dossiers vides : rapide).
    {
        enum { N = 70000 };
        static ZipAdd many[N];
        static char names[N][12];
        for (int i = 0; i < N; i++) { snprintf(names[i], sizeof(names[i]), "d/%05d", i); many[i].src = NULL; many[i].dest = names[i]; }
        DeleteFileA(zb);
        memset(&e, 0, sizeof(e));
        e.zip = zb; e.create = 1; e.add = many; e.nadd = N;
        CHECK_EQ(zipw_apply(&e, err, sizeof(err)), ZW_OK);
        CHECK_EQ(zz_has_z64_eocd(zb), 1);
        ZipArchive za;
        CHECK(zip_open(zb, &za));
        CHECK_EQ(za.count, N);
        if (za.count == N) CHECK_STR(za.entries[N - 1].name, "d/69999");
        zip_close(&za);
        // Et sa reecriture (relecture d'une fin de repertoire 64 bits).
        const char *d1[1] = { "d/00000" };
        memset(&e, 0, sizeof(e));
        e.zip = zb; e.del = d1; e.ndel = 1;
        CHECK_EQ(zipw_apply(&e, err, sizeof(err)), ZW_OK);
        CHECK(zip_open(zb, &za));
        CHECK_EQ(za.count, N - 1);
        zip_close(&za);
    }

    for (int i = 0; i < 8; i++) { snprintf(f8, sizeof(f8), "%s\\f%d.txt", sub, i); DeleteFileA(f8); }
    DeleteFileA(big); DeleteFileA(zip); DeleteFileA(zb);
    RemoveDirectoryA(sub); RemoveDirectoryA(dir);
}

#include "startmenu.h"
#include <shlobj.h>
#include <objbase.h>

static void sm_touch(const wchar_t *p) {
    HANDLE h = CreateFileW(p, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
}
// Raccourci de test, avec une description : elle doit survivre au repointage d'une epingle.
static const GUID t_CLSID_ShellLink =
    { 0x00021401, 0x0000, 0x0000, { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
static const GUID t_IID_IShellLinkW =
    { 0x000214F9, 0x0000, 0x0000, { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
static const GUID t_IID_IPersistFile =
    { 0x0000010b, 0x0000, 0x0000, { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
static int sm_lnk(const wchar_t *lnk, const wchar_t *target, const wchar_t *desc, int write) {
    IShellLinkW *sl = NULL; IPersistFile *pf = NULL; int ok = 0;
    if (FAILED(CoCreateInstance(&t_CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &t_IID_IShellLinkW, (void **)&sl))) return 0;
    if (SUCCEEDED(sl->lpVtbl->QueryInterface(sl, &t_IID_IPersistFile, (void **)&pf))) {
        if (write) {
            ok = SUCCEEDED(sl->lpVtbl->SetPath(sl, target)) && SUCCEEDED(sl->lpVtbl->SetDescription(sl, desc)) &&
                 SUCCEEDED(pf->lpVtbl->Save(pf, lnk, TRUE));
        } else {   // lecture : la description doit valoir `desc`
            wchar_t d[256] = { 0 };
            ok = SUCCEEDED(pf->lpVtbl->Load(pf, lnk, STGM_READ)) &&
                 SUCCEEDED(sl->lpVtbl->GetDescription(sl, d, 256)) && wcscmp(d, desc) == 0;
        }
        pf->lpVtbl->Release(pf);
    }
    sl->lpVtbl->Release(sl);
    return ok;
}

static int sm_reg_get(const wchar_t *key, const wchar_t *name, wchar_t *out, DWORD cap_bytes) {
    out[0] = 0;
    return RegGetValueW(HKEY_CURRENT_USER, key, name, RRF_RT_REG_SZ, NULL, out, &cap_bytes) == ERROR_SUCCESS;
}

// Raccourci du menu Demarrer : dans un dossier temporaire et sous une cle de TEST -- jamais le
// vrai menu Demarrer de l'utilisateur.
static void test_startmenu(void) {
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    const wchar_t *key = L"Software\\FileCometTests\\App Paths\\FileComet.exe";
    wchar_t tmp[MAX_PATH], dir[MAX_PATH], da[MAX_PATH], db[MAX_PATH], ea[MAX_PATH], eb[MAX_PATH],
            lnk[MAX_PATH], got[MAX_PATH * 2];
    GetTempPathW(MAX_PATH, tmp);
    _snwprintf_s(dir, MAX_PATH, _TRUNCATE, L"%sfc_startmenu_%lu", tmp, GetCurrentProcessId());
    _snwprintf_s(da, MAX_PATH, _TRUNCATE, L"%s\\copie A", dir);
    _snwprintf_s(db, MAX_PATH, _TRUNCATE, L"%s\\copie B", dir);
    _snwprintf_s(ea, MAX_PATH, _TRUNCATE, L"%s\\FileComet.exe", da);
    _snwprintf_s(eb, MAX_PATH, _TRUNCATE, L"%s\\FileComet.exe", db);
    _snwprintf_s(lnk, MAX_PATH, _TRUNCATE, L"%s\\File Comet.lnk", dir);
    CreateDirectoryW(dir, NULL); CreateDirectoryW(da, NULL); CreateDirectoryW(db, NULL);
    sm_touch(ea); sm_touch(eb);

    // Pose : raccourci + entree Win+R, toutes deux sur l'exe A.
    CHECK(sm_install(lnk, key, ea));
    CHECK(GetFileAttributesW(lnk) != INVALID_FILE_ATTRIBUTES);
    CHECK(sm_read_target(lnk, got, MAX_PATH * 2));
    CHECK(_wcsicmp(got, ea) == 0);
    CHECK(sm_reg_get(key, NULL, got, sizeof(got)) && _wcsicmp(got, ea) == 0);
    CHECK(sm_reg_get(key, L"Path", got, sizeof(got)) && _wcsicmp(got, da) == 0);

    // Une AUTRE copie lancee alors que A existe toujours : on ne lui cede pas le raccourci.
    CHECK_EQ(sm_refresh(lnk, key, eb), 0);
    CHECK(sm_read_target(lnk, got, MAX_PATH * 2) && _wcsicmp(got, ea) == 0);
    // La copie visee elle-meme : rien a faire.
    CHECK_EQ(sm_refresh(lnk, key, ea), 0);

    // A deplacee (disparue) : le premier lancement de B repointe raccourci ET Win+R.
    DeleteFileW(ea);
    CHECK_EQ(sm_refresh(lnk, key, eb), 1);
    CHECK(sm_read_target(lnk, got, MAX_PATH * 2) && _wcsicmp(got, eb) == 0);
    CHECK(sm_reg_get(key, NULL, got, sizeof(got)) && _wcsicmp(got, eb) == 0);
    CHECK(sm_reg_get(key, L"Path", got, sizeof(got)) && _wcsicmp(got, db) == 0);

    // Retrait : les deux traces disparaissent ; recommencer ne doit pas echouer.
    CHECK(sm_uninstall(lnk, key));
    CHECK(GetFileAttributesW(lnk) == INVALID_FILE_ATTRIBUTES);
    CHECK(!sm_reg_get(key, NULL, got, sizeof(got)));
    CHECK(sm_uninstall(lnk, key));
    // Pas de raccourci : rien a repointer.
    CHECK_EQ(sm_refresh(lnk, key, eb), 0);
    CHECK(GetFileAttributesW(lnk) == INVALID_FILE_ATTRIBUTES);

    // Epingles de la barre des taches (copies a part du raccourci).
    wchar_t pins[MAX_PATH], p1[MAX_PATH], p2[MAX_PATH], p3[MAX_PATH], p4[MAX_PATH], old[MAX_PATH], other[MAX_PATH];
    _snwprintf_s(pins, MAX_PATH, _TRUNCATE, L"%s\\TaskBar", dir);
    _snwprintf_s(p1, MAX_PATH, _TRUNCATE, L"%s\\File Comet.lnk", pins);    // ancienne place : a repointer
    _snwprintf_s(p2, MAX_PATH, _TRUNCATE, L"%s\\Autre.lnk", pins);         // autre appli disparue
    _snwprintf_s(p3, MAX_PATH, _TRUNCATE, L"%s\\Copie.lnk", pins);         // copie encore presente
    _snwprintf_s(p4, MAX_PATH, _TRUNCATE, L"%s\\lisez-moi.txt", pins);     // pas un raccourci
    _snwprintf_s(old, MAX_PATH, _TRUNCATE, L"%s\\disparu\\FileComet.exe", dir);
    _snwprintf_s(other, MAX_PATH, _TRUNCATE, L"%s\\disparu\\Autre.exe", dir);
    CreateDirectoryW(pins, NULL);
    sm_touch(ea);   // la copie A existe de nouveau
    CHECK(sm_lnk(p1, old, L"garde", 1));
    CHECK(sm_lnk(p2, other, L"autre", 1));
    CHECK(sm_lnk(p3, ea, L"copie", 1));
    sm_touch(p4);
    CHECK_EQ(sm_refresh_pins(pins, eb), 1);
    CHECK(sm_read_target(p1, got, MAX_PATH * 2) && _wcsicmp(got, eb) == 0);
    CHECK(sm_lnk(p1, NULL, L"garde", 0));                                   // modifiee, pas recreee
    CHECK(sm_read_target(p2, got, MAX_PATH * 2) && _wcsicmp(got, other) == 0);
    CHECK(sm_read_target(p3, got, MAX_PATH * 2) && _wcsicmp(got, ea) == 0);
    CHECK_EQ(sm_refresh_pins(pins, eb), 0);                                  // deja a jour
    CHECK_EQ(sm_refresh_pins(L"C:\\nexiste\\pas", eb), 0);                   // dossier absent
    DeleteFileW(p1); DeleteFileW(p2); DeleteFileW(p3); DeleteFileW(p4); RemoveDirectoryW(pins);

    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\FileCometTests");
    DeleteFileW(ea); DeleteFileW(eb);
    RemoveDirectoryW(da); RemoveDirectoryW(db); RemoveDirectoryW(dir);
    CoUninitialize();
}

#include "copyeng.h"
#include <process.h>   // _beginthreadex

// --- Moteur de copie ------------------------------------------------------------------------
static void ce_write(const wchar_t *p, const char *data, size_t n) {
    HANDLE h = CreateFileW(p, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD w; WriteFile(h, data, (DWORD)n, &w, NULL); CloseHandle(h);
}
static void ce_write_big(const wchar_t *p, size_t n) {   // contenu non uniforme, reproductible
    char *b = (char *)malloc(n);
    if (!b) return;
    unsigned x = 2463534242u;
    for (size_t i = 0; i < n; i++) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; b[i] = (char)x; }
    ce_write(p, b, n); free(b);
}
static int ce_same(const wchar_t *a, const wchar_t *b) {   // contenus identiques ?
    HANDLE ha = CreateFileW(a, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    HANDLE hb = CreateFileW(b, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    int same = ha != INVALID_HANDLE_VALUE && hb != INVALID_HANDLE_VALUE;
    static char ba[65536], bb[65536];
    while (same) {
        DWORD ra = 0, rb = 0;
        ReadFile(ha, ba, sizeof(ba), &ra, NULL); ReadFile(hb, bb, sizeof(bb), &rb, NULL);
        if (ra != rb || memcmp(ba, bb, ra) != 0) same = 0;
        if (ra == 0) break;
    }
    if (ha != INVALID_HANDLE_VALUE) CloseHandle(ha);
    if (hb != INVALID_HANDLE_VALUE) CloseHandle(hb);
    return same;
}
static int ce_exists(const wchar_t *p) { return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES; }
static void ce_rmtree(const wchar_t *p) {   // nettoyage des tests (chemins etendus)
    wchar_t x[1100];
    _snwprintf_s(x, 1100, _TRUNCATE, L"\\\\?\\%s", p);
    DWORD a = GetFileAttributesW(x);
    if (a == INVALID_FILE_ATTRIBUTES) return;
    SetFileAttributesW(x, a & ~(DWORD)FILE_ATTRIBUTE_READONLY);
    if (!(a & FILE_ATTRIBUTE_DIRECTORY)) { DeleteFileW(x); return; }
    if (a & FILE_ATTRIBUTE_REPARSE_POINT) { RemoveDirectoryW(x); return; }
    wchar_t pat[1100]; WIN32_FIND_DATAW fd;
    _snwprintf_s(pat, 1100, _TRUNCATE, L"%s\\*", x);
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
            wchar_t c[1100]; _snwprintf_s(c, 1100, _TRUNCATE, L"%s\\%s", p, fd.cFileName);
            ce_rmtree(c);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryW(x);
}
typedef struct { int n; wchar_t dst[4][MAX_PATH]; CopyProgress *cancel_after_first; } CeLog;
static void ce_on_done(void *ctx, const wchar_t *src, const wchar_t *dst) {
    (void)src;
    CeLog *l = (CeLog *)ctx;
    if (l->n < 4) wcsncpy_s(l->dst[l->n], MAX_PATH, dst, _TRUNCATE);
    l->n++;
    if (l->cancel_after_first) l->cancel_after_first->cancel = 1;
}
// Echecs rapportes, reponses scriptees aux conflits, et une "Corbeille" de test (un dossier) :
// les tests ne remplissent jamais la vraie.
static int     g_ce_fail_n;
static DWORD   g_ce_fail_err;
static wchar_t g_ce_fail_src[MAX_PATH];
static void ce_on_fail(void *ctx, const wchar_t *src, const wchar_t *dst, DWORD err) {
    (void)ctx; (void)dst;
    g_ce_fail_n++; g_ce_fail_err = err;
    wcsncpy_s(g_ce_fail_src, MAX_PATH, src, _TRUNCATE);
}
static CeAct   g_ce_answers[8];
static int     g_ce_asked, g_ce_last_left, g_ce_last_merge;
static CeAct ce_ask(void *ctx, const wchar_t *src, const wchar_t *dst, int sdir, int ddir, int left) {
    (void)ctx; (void)src; (void)dst;
    g_ce_last_left = left; g_ce_last_merge = sdir && ddir;
    return g_ce_answers[g_ce_asked++ & 7];
}
static wchar_t g_ce_bin[MAX_PATH];
static int     g_ce_binned, g_ce_binseq;   // recus par ce test / numero du prochain (jamais remis a zero)
static int ce_recycle(void *ctx, const wchar_t *path) {
    (void)ctx;
    wchar_t to[MAX_PATH];
    _snwprintf_s(to, MAX_PATH, _TRUNCATE, L"%s\\%d", g_ce_bin, g_ce_binseq++);
    if (!MoveFileExW(path, to, 0)) return 0;
    g_ce_binned++;
    return 1;
}
static int ce_read(const wchar_t *p, char *out, int cap) {   // petit fichier -> texte
    HANDLE h = CreateFileW(p, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) { out[0] = 0; return 0; }
    DWORD n = 0; ReadFile(h, out, (DWORD)cap - 1, &n, NULL); CloseHandle(h);
    out[n] = 0;
    return (int)n;
}

typedef struct { CopyReq *r; CopyResult *res; } CeThr;
static unsigned __stdcall ce_thread(void *a) { CeThr *t = (CeThr *)a; copyeng_run(t->r, t->res); return 0; }

static void test_copyeng(void) {
    wchar_t tmp[MAX_PATH], T[MAX_PATH], S[MAX_PATH], D[MAX_PATH], D2[MAX_PATH], p[MAX_PATH], q[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    _snwprintf_s(T, MAX_PATH, _TRUNCATE, L"%sfc_copyeng_%lu", tmp, GetCurrentProcessId());
    ce_rmtree(T);
    CreateDirectoryW(T, NULL);
    _snwprintf_s(S, MAX_PATH, _TRUNCATE, L"%s\\src", T);
    _snwprintf_s(D, MAX_PATH, _TRUNCATE, L"%s\\dest", T);
    _snwprintf_s(D2, MAX_PATH, _TRUNCATE, L"%s\\dest2", T);
    CreateDirectoryW(S, NULL); CreateDirectoryW(D, NULL); CreateDirectoryW(D2, NULL);
    // src\a.txt ; src\dir\{h.txt cache, r.txt lecture seule, "fin." , sub\b.bin 1 Mo, vide\}
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\a.txt", S); ce_write(p, "bonjour", 7);
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\dir", S); CreateDirectoryW(p, NULL);
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\dir\\sub", S); CreateDirectoryW(p, NULL);
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\dir\\vide", S); CreateDirectoryW(p, NULL);
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\dir\\sub\\b.bin", S); ce_write_big(p, 1 << 20);
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\dir\\h.txt", S); ce_write(p, "cache", 5);
    SetFileAttributesW(p, FILE_ATTRIBUTE_HIDDEN);
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\dir\\r.txt", S); ce_write(p, "lecture", 7);
    SetFileAttributesW(p, FILE_ATTRIBUTE_READONLY);
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"\\\\?\\%s\\dir\\fin.", S); ce_write(p, "point", 5);

    wchar_t a[MAX_PATH], dir[MAX_PATH];
    _snwprintf_s(a, MAX_PATH, _TRUNCATE, L"%s\\a.txt", S);
    _snwprintf_s(dir, MAX_PATH, _TRUNCATE, L"%s\\dir", S);
    const wchar_t *two[2] = { a, dir };
    CopyProgress pr; copyprogress_init(&pr);
    CeLog lg; memset(&lg, 0, sizeof(lg));
    CopyReq r; memset(&r, 0, sizeof(r));
    CopyResult res;

    // 1) Copie d'un fichier et d'un dossier.
    r.src = two; r.n = 2; r.dest = D; r.pr = &pr; r.on_done = ce_on_done; r.ctx = &lg;
    CHECK_EQ(copyeng_run(&r, &res), CE_OK);
    CHECK_EQ(res.done, 2);
    CHECK_EQ(lg.n, 2);
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\a.txt", D);
    CHECK(_wcsicmp(lg.dst[0], p) == 0);
    CHECK(ce_same(a, p));
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\dir\\sub\\b.bin", S);
    _snwprintf_s(q, MAX_PATH, _TRUNCATE, L"%s\\dir\\sub\\b.bin", D);
    CHECK(ce_same(p, q));
    _snwprintf_s(q, MAX_PATH, _TRUNCATE, L"%s\\dir\\vide", D);
    CHECK(GetFileAttributesW(q) != INVALID_FILE_ATTRIBUTES && (GetFileAttributesW(q) & FILE_ATTRIBUTE_DIRECTORY));
    _snwprintf_s(q, MAX_PATH, _TRUNCATE, L"%s\\dir\\h.txt", D);
    CHECK(ce_exists(q) && (GetFileAttributesW(q) & FILE_ATTRIBUTE_HIDDEN));
    _snwprintf_s(q, MAX_PATH, _TRUNCATE, L"%s\\dir\\r.txt", D);
    CHECK(ce_exists(q) && (GetFileAttributesW(q) & FILE_ATTRIBUTE_READONLY));
    _snwprintf_s(q, MAX_PATH, _TRUNCATE, L"\\\\?\\%s\\dir\\fin.", D);
    CHECK(ce_exists(q));
    CHECK_EQ((long long)pr.total, (long long)(7 + (1 << 20) + 5 + 7 + 5));
    CHECK_EQ((long long)pr.done, (long long)pr.total);
    CHECK_EQ(pr.files_total, 5);
    CHECK_EQ(pr.files_done, 5);

    // 2) Meme copie : le nom est pris -> rien n'est fait, a confier a Windows.
    copyprogress_init(&pr); lg.n = 0;
    CHECK_EQ(copyeng_run(&r, &res), CE_FALLBACK);
    CHECK_EQ(res.why, CEF_CONFLICT);
    CHECK_EQ(lg.n, 0);

    // 3) Un dossier copie dans son propre sous-dossier.
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\dir\\sub", S);
    const wchar_t *one_dir[1] = { dir };
    r.src = one_dir; r.n = 1; r.dest = p;
    CHECK_EQ(copyeng_run(&r, &res), CE_FALLBACK);
    CHECK_EQ(res.why, CEF_INSIDE);

    // 4) Nom d'arrivee impose.
    const wchar_t *one_a[1] = { a };
    const wchar_t *nm[1] = { L"z.txt" };
    r.src = one_a; r.names = nm; r.dest = D;
    CHECK_EQ(copyeng_run(&r, &res), CE_OK);
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\z.txt", D);
    CHECK(ce_same(a, p));
    r.names = NULL;

    // 5) Deplacement sur le meme volume (renommage).
    wchar_t z[MAX_PATH];
    _snwprintf_s(z, MAX_PATH, _TRUNCATE, L"%s\\z.txt", D);
    const wchar_t *one_z[1] = { z };
    r.src = one_z; r.dest = D2; r.move = 1;
    CHECK_EQ(copyeng_run(&r, &res), CE_OK);
    CHECK(!ce_exists(z));
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\z.txt", D2);
    CHECK(ce_same(a, p));

    // 6) Deplacement par copie + effacement (comme entre deux disques).
    wchar_t ddir[MAX_PATH];
    _snwprintf_s(ddir, MAX_PATH, _TRUNCATE, L"%s\\dir", D);
    const wchar_t *one_dd[1] = { ddir };
    r.src = one_dd; r.force_copy = 1;
    CHECK_EQ(copyeng_run(&r, &res), CE_OK);
    CHECK(!ce_exists(ddir));
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\dir\\sub\\b.bin", S);
    _snwprintf_s(q, MAX_PATH, _TRUNCATE, L"%s\\dir\\sub\\b.bin", D2);
    CHECK(ce_same(p, q));
    _snwprintf_s(q, MAX_PATH, _TRUNCATE, L"%s\\dir\\r.txt", D2);
    CHECK(ce_exists(q));                       // la lecture seule n'a pas empeche d'effacer la source
    r.move = 0; r.force_copy = 0;

    // 7) Annulation apres le premier element : il reste (annulable), le second n'est pas fait.
    ce_rmtree(D); CreateDirectoryW(D, NULL);
    copyprogress_init(&pr); lg.n = 0; lg.cancel_after_first = &pr;
    r.src = two; r.n = 2; r.dest = D;
    CHECK_EQ(copyeng_run(&r, &res), CE_CANCELED);
    CHECK_EQ(res.at, 1);
    CHECK_EQ(lg.n, 1);
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\a.txt", D);
    CHECK(ce_exists(p));
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\dir", D);
    CHECK(!ce_exists(p));
    lg.cancel_after_first = NULL;

    // 8) Fichier verrouille au milieu d'un dossier : il est SAUTE (echec rapporte, avec sa cause),
    //    le reste du dossier est copie.
    ce_rmtree(D); CreateDirectoryW(D, NULL);
    copyprogress_init(&pr);
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\dir\\sub\\b.bin", S);
    HANDLE lock = CreateFileW(p, GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    r.src = one_dir; r.n = 1; r.on_fail = ce_on_fail; g_ce_fail_n = 0;
    CHECK_EQ(copyeng_run(&r, &res), CE_OK);
    CHECK_EQ(res.failed, 1);
    CHECK_EQ(g_ce_fail_n, 1);
    CHECK_EQ(g_ce_fail_err, (DWORD)ERROR_SHARING_VIOLATION);
    CHECK(wcsstr(g_ce_fail_src, L"b.bin") != NULL);
    _snwprintf_s(q, MAX_PATH, _TRUNCATE, L"%s\\dir\\sub\\b.bin", D);
    CHECK(!ce_exists(q));
    _snwprintf_s(q, MAX_PATH, _TRUNCATE, L"%s\\dir\\h.txt", D);
    CHECK(ce_exists(q));
    CloseHandle(lock);
    // 8b) Reessayer : le meme fichier, vise par son chemin d'arrivee COMPLET.
    {
        wchar_t dq[MAX_PATH];
        _snwprintf_s(dq, MAX_PATH, _TRUNCATE, L"%s\\dir\\sub\\b.bin", D);
        const wchar_t *rs[1] = { p }, *rd[1] = { dq };
        r.src = rs; r.dsts = rd; r.dest = NULL; g_ce_fail_n = 0;
        CHECK_EQ(copyeng_run(&r, &res), CE_OK);
        CHECK_EQ(g_ce_fail_n, 0);
        CHECK(ce_same(p, dq));
        r.dsts = NULL; r.dest = D;
    }
    ce_rmtree(D); CreateDirectoryW(D, NULL);

    // 9) Source disparue : ecartee sans erreur. Destination absente : erreur.
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\nexiste-pas.txt", S);
    const wchar_t *gone[1] = { p };
    r.src = gone;
    CHECK_EQ(copyeng_run(&r, &res), CE_OK);
    CHECK_EQ(res.done, 0);
    _snwprintf_s(q, MAX_PATH, _TRUNCATE, L"%s\\nexiste-pas", T);
    r.src = one_a; r.dest = q;
    CHECK_EQ(copyeng_run(&r, &res), CE_ERROR);
    CHECK_EQ(res.err, (DWORD)ERROR_PATH_NOT_FOUND);
    r.dest = D;

    // 10) Une jonction dans l'arbre : rien n'est fait, a confier a Windows.
    wchar_t cmd[1200];
    _snwprintf_s(cmd, 1200, _TRUNCATE, L"mklink /J \"%s\\dir\\lien\" \"%s\" >nul", S, D2);
    _wsystem(cmd);
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\dir\\lien", S);
    if (ce_exists(p)) {
        r.src = one_dir;
        CHECK_EQ(copyeng_run(&r, &res), CE_FALLBACK);
        CHECK_EQ(res.why, CEF_LINK);
        _snwprintf_s(q, MAX_PATH, _TRUNCATE, L"%s\\dir", D);
        CHECK(!ce_exists(q));
        RemoveDirectoryW(p);
    }

    // 10b) Deux elements du lot visent le meme nom (deux "dup.txt" d'une recherche) : le second
    //      prend un nom de copie -- personne n'a a choisir entre deux fichiers qu'il copie.
    {
        wchar_t x1[MAX_PATH], x2[MAX_PATH];
        _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\x", S); CreateDirectoryW(p, NULL);
        _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\y", S); CreateDirectoryW(p, NULL);
        _snwprintf_s(x1, MAX_PATH, _TRUNCATE, L"%s\\x\\dup.txt", S); ce_write(x1, "1", 1);
        _snwprintf_s(x2, MAX_PATH, _TRUNCATE, L"%s\\y\\DUP.txt", S); ce_write(x2, "2", 1);
        const wchar_t *dup[2] = { x1, x2 };
        r.src = dup; r.n = 2; r.dest = D;
        CHECK_EQ(copyeng_run(&r, &res), CE_OK);
        char t1[16], t2[16];
        _snwprintf_s(q, MAX_PATH, _TRUNCATE, L"%s\\dup.txt", D);
        CHECK(ce_read(q, t1, sizeof(t1)) == 1 && t1[0] == '1');
        _snwprintf_s(q, MAX_PATH, _TRUNCATE, L"%s\\DUP (2).txt", D);
        CHECK(ce_read(q, t2, sizeof(t2)) == 1 && t2[0] == '2');
    }

    // 12) Conflits, avec reponses : Garder les deux pour le fichier, Ignorer pour le dossier.
    _snwprintf_s(g_ce_bin, MAX_PATH, _TRUNCATE, L"%s\\corbeille", T);
    CreateDirectoryW(g_ce_bin, NULL);
    r.recycle = ce_recycle; r.ask = ce_ask;
    ce_rmtree(D); CreateDirectoryW(D, NULL);
    r.src = two; r.n = 2; r.dest = D; r.ask = NULL;
    CHECK_EQ(copyeng_run(&r, &res), CE_OK);   // la base : a.txt et dir dans D
    r.ask = ce_ask;
    g_ce_asked = 0; g_ce_answers[0] = CE_ACT_KEEP; g_ce_answers[1] = CE_ACT_SKIP;
    CHECK_EQ(copyeng_run(&r, &res), CE_OK);
    CHECK_EQ(g_ce_asked, 2);
    CHECK_EQ(g_ce_last_left, 0);
    CHECK_EQ(res.skipped, 1);
    _snwprintf_s(q, MAX_PATH, _TRUNCATE, L"%s\\a (2).txt", D);
    CHECK(ce_same(a, q));
    _snwprintf_s(q, MAX_PATH, _TRUNCATE, L"%s\\dir (2)", D);
    CHECK(!ce_exists(q));

    // 13) Remplacer un fichier : l'ancien part a la Corbeille, le nouveau prend sa place.
    ce_write(a, "nouveau", 7);
    g_ce_asked = 0; g_ce_binned = 0; g_ce_answers[0] = CE_ACT_REPLACE;
    r.src = one_a; r.n = 1;
    CHECK_EQ(copyeng_run(&r, &res), CE_OK);
    CHECK_EQ(g_ce_binned, 1);
    {
        char t[16];
        _snwprintf_s(q, MAX_PATH, _TRUNCATE, L"%s\\a.txt", D);
        CHECK(ce_read(q, t, sizeof(t)) == 7 && memcmp(t, "nouveau", 7) == 0);
        _snwprintf_s(q, MAX_PATH, _TRUNCATE, L"%s\\0", g_ce_bin);
        CHECK(ce_read(q, t, sizeof(t)) == 7 && memcmp(t, "bonjour", 7) == 0);
    }

    // 14) Remplacer un dossier = FUSION : ce qui n'existait que dans l'arrivee reste, les fichiers
    //     de meme nom sont remplaces (a la Corbeille), le journal ne nomme jamais le dossier lui-meme.
    _snwprintf_s(q, MAX_PATH, _TRUNCATE, L"%s\\dir\\garde.txt", D); ce_write(q, "g", 1);
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\dir\\nouveau.txt", S); ce_write(p, "n", 1);
    g_ce_asked = 0; g_ce_binned = 0; g_ce_answers[0] = CE_ACT_REPLACE;
    lg.n = 0;
    r.src = one_dir; r.n = 1;
    CHECK_EQ(copyeng_run(&r, &res), CE_OK);
    CHECK_EQ(g_ce_last_merge, 1);
    _snwprintf_s(q, MAX_PATH, _TRUNCATE, L"%s\\dir\\garde.txt", D);
    CHECK(ce_exists(q));
    _snwprintf_s(q, MAX_PATH, _TRUNCATE, L"%s\\dir\\nouveau.txt", D);
    CHECK(ce_exists(q));
    // h.txt, r.txt (lecture seule) et sub\b.bin vont a la Corbeille. "fin." non : la Corbeille
    // recoit un chemin ordinaire, ou Windows retire le point final -- comme le vrai shell, qui ne
    // sait pas designer ce nom. Son remplacement est donc un ECHEC rapporte, pas un oubli muet.
    CHECK_EQ(g_ce_binned, 3);
    CHECK_EQ(res.failed, 1);
    CHECK_EQ(lg.n, 4);                         // les 3 remplaces + nouveau.txt
    _snwprintf_s(q, MAX_PATH, _TRUNCATE, L"%s\\dir", D);
    for (int k = 0; k < 4 && k < lg.n; k++) CHECK(_wcsicmp(lg.dst[k], q) != 0);

    // 15) Annuler a la question : rien n'est fait.
    g_ce_asked = 0; g_ce_answers[0] = CE_ACT_CANCEL; lg.n = 0;
    r.src = two; r.n = 2;
    CHECK_EQ(copyeng_run(&r, &res), CE_CANCELED);
    CHECK_EQ(lg.n, 0);

    // 16) Une copie sur elle-meme prend un nom de copie, sans question.
    g_ce_asked = 0;
    r.src = one_a; r.n = 1; r.dest = S;
    CHECK_EQ(copyeng_run(&r, &res), CE_OK);
    CHECK_EQ(g_ce_asked, 0);
    _snwprintf_s(q, MAX_PATH, _TRUNCATE, L"%s\\a (2).txt", S);
    CHECK(ce_same(a, q));
    DeleteFileW(q);
    r.dest = D;

    // 17) Deplacement sur le meme volume dans un dossier existant (fusion par renommages).
    {
        wchar_t m1[MAX_PATH], m[MAX_PATH];
        char t[16];
        _snwprintf_s(m1, MAX_PATH, _TRUNCATE, L"%s\\m1", T); CreateDirectoryW(m1, NULL);
        _snwprintf_s(m, MAX_PATH, _TRUNCATE, L"%s\\m", m1); CreateDirectoryW(m, NULL);
        _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\x.txt", m); ce_write(p, "x", 1);
        _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\y.txt", m); ce_write(p, "Y", 1);
        _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\m", D2); CreateDirectoryW(p, NULL);
        _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\m\\y.txt", D2); ce_write(p, "y", 1);
        _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\m\\z.txt", D2); ce_write(p, "z", 1);
        const wchar_t *mm[1] = { m };
        g_ce_asked = 0; g_ce_binned = 0; g_ce_answers[0] = CE_ACT_REPLACE;
        r.src = mm; r.n = 1; r.dest = D2; r.move = 1;
        CHECK_EQ(copyeng_run(&r, &res), CE_OK);
        CHECK(!ce_exists(m));
        _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\m\\y.txt", D2);
        CHECK(ce_read(p, t, sizeof(t)) == 1 && t[0] == 'Y');
        _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\m\\x.txt", D2); CHECK(ce_exists(p));
        _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\m\\z.txt", D2); CHECK(ce_exists(p));
        CHECK_EQ(g_ce_binned, 1);
        r.move = 0;
    }

    // 18) Verification : chaque fichier relu, la barre compte chaque octet deux fois.
    ce_rmtree(D); CreateDirectoryW(D, NULL);
    copyprogress_init(&pr);
    r.src = one_dir; r.n = 1; r.dest = D; r.verify = 1; r.pr = &pr;
    CHECK_EQ(copyeng_run(&r, &res), CE_OK);
    CHECK_EQ(res.verified, (int)pr.files_total);
    CHECK_EQ((long long)pr.done, (long long)pr.total);
    r.verify = 0;
    r.ask = NULL; r.recycle = NULL; r.on_fail = NULL;

    // 11) Pause pendant un gros fichier : rien n'avance, puis la copie reprend et aboutit ; le
    //     depart recule de la duree de la pause.
    wchar_t big[MAX_PATH];
    _snwprintf_s(big, MAX_PATH, _TRUNCATE, L"%s\\gros.bin", S);
    ce_write_big(big, 48u << 20);
    const wchar_t *one_big[1] = { big };
    copyprogress_init(&pr);
    pr.pause = 1;
    ULONGLONG t0 = pr.t0;
    r.src = one_big; r.n = 1; r.dest = D; r.pr = &pr;
    CeThr th = { &r, &res };
    HANDLE ht = (HANDLE)_beginthreadex(NULL, 0, ce_thread, &th, 0, NULL);
    Sleep(400);
    CHECK_EQ((long long)pr.done, 0LL);
    pr.pause = 0;
    WaitForSingleObject(ht, 30000); CloseHandle(ht);
    CHECK_EQ(res.st, CE_OK);
    CHECK(pr.t0 >= t0 + 300);
    _snwprintf_s(q, MAX_PATH, _TRUNCATE, L"%s\\gros.bin", D);
    CHECK(ce_same(big, q));

    ce_rmtree(T);
}

// --- "--json-same A B [cle ignoree...]" : comparaison STRUCTURELLE de deux fichiers JSON --------
// Sert a settings_test.bat (aller-retour des reglages). Objets compares sans tenir compte de
// l'ordre des cles ; les cles listees sont ignorees au premier niveau. Chaque difference est
// affichee avec son chemin. Code : 0 = identiques, 1 = differents, 2 = fichier illisible.
static int jsame_diffs = 0;
static void jsame_report(const char *path, const char *what) {
    if (jsame_diffs++ < 40) printf("  %s : %s\n", path[0] ? path : "(racine)", what);
}
static void jsame_cmp(const JsonValue *a, const JsonValue *b, const char *path,
                      char **ign, int nign, int top) {
    char sub[512];
    if (a->type != b->type) { jsame_report(path, "type different"); return; }
    switch (a->type) {
        case JSON_NULL: break;
        case JSON_BOOL: if (a->boolean != b->boolean) jsame_report(path, "booleen different"); break;
        case JSON_NUM:  if (a->num != b->num) {
                            char m[96]; snprintf(m, sizeof(m), "%g -> %g", a->num, b->num);
                            jsame_report(path, m);
                        } break;
        case JSON_STR:  if (strcmp(a->str, b->str) != 0) {
                            char m[600]; snprintf(m, sizeof(m), "\"%.250s\" -> \"%.250s\"", a->str, b->str);
                            jsame_report(path, m);
                        } break;
        case JSON_ARR:
            if (a->arr.count != b->arr.count) {
                char m[64]; snprintf(m, sizeof(m), "%d elements -> %d", a->arr.count, b->arr.count);
                jsame_report(path, m);
            }
            for (int i = 0; i < a->arr.count && i < b->arr.count; i++) {
                snprintf(sub, sizeof(sub), "%s[%d]", path, i);
                jsame_cmp(a->arr.items[i], b->arr.items[i], sub, ign, nign, 0);
            }
            break;
        case JSON_OBJ:
            for (int pass = 0; pass < 2; pass++) {   // 0 : cles de a ; 1 : cles de b absentes de a
                const JsonValue *x = pass ? b : a, *y = pass ? a : b;
                for (int i = 0; i < x->obj.count; i++) {
                    const char *k = x->obj.members[i].key;
                    int skip = 0;
                    for (int j = 0; top && j < nign; j++) if (strcmp(k, ign[j]) == 0) skip = 1;
                    if (skip) continue;
                    snprintf(sub, sizeof(sub), "%s%s%s", path, path[0] ? "." : "", k);
                    const JsonValue *yv = json_obj_get(y, k);
                    if (!yv) { jsame_report(sub, pass ? "cle ajoutee" : "cle perdue"); continue; }
                    if (!pass) jsame_cmp(x->obj.members[i].val, yv, sub, ign, nign, 0);
                }
            }
            break;
    }
}
static const JsonValue *jsame_load(Arena *ar, const char *path) {
    FILE *f = NULL;
    if (fopen_s(&f, path, "rb") != 0 || !f) return NULL;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    char *buf = (char *)arena_push(ar, (size_t)n + 1, 1);
    size_t got = fread(buf, 1, (size_t)n, f);
    fclose(f);
    return json_parse(ar, buf, (int)got);
}
static int json_same_main(int argc, char **argv) {
    if (argc < 4) { printf("usage : fc_tests --json-same A B [cle ignoree...]\n"); return 2; }
    Arena ar = arena_create(64 * 1024 * 1024);
    const JsonValue *a = jsame_load(&ar, argv[2]), *b = jsame_load(&ar, argv[3]);
    if (!a || !b) { printf("  illisible : %s\n", !a ? argv[2] : argv[3]); return 2; }
    jsame_cmp(a, b, "", argv + 4, argc - 4, 1);
    if (jsame_diffs > 40) printf("  ... (%d differences en tout)\n", jsame_diffs);
    return jsame_diffs ? 1 : 0;
}

int main(int argc, char **argv) {
    if (argc >= 2 && strcmp(argv[1], "--json-same") == 0) return json_same_main(argc, argv);
    RUN_TEST(test_create_reserves_without_commit);
    RUN_TEST(test_push_advances_cursor);
    RUN_TEST(test_alignment);
    RUN_TEST(test_commit_grows_across_pages);
    RUN_TEST(test_reset_reuses_memory);
    RUN_TEST(test_shape_stream);
    RUN_TEST(test_popup);
    RUN_TEST(test_popup_ghost);
    RUN_TEST(test_popup_open_scale);
    RUN_TEST(test_scroll_glide);
    RUN_TEST(test_anim_tick);
    RUN_TEST(test_scroll);
    RUN_TEST(test_pop_to);

    RUN_TEST(test_ui_vertical_flow);
    RUN_TEST(test_ui_horizontal_flow);
    RUN_TEST(test_ui_nested);
    RUN_TEST(test_ui_emit_only_colored);
    RUN_TEST(test_ui_clip_intersect);

    RUN_TEST(test_format_size);
    RUN_TEST(test_files_cloud_bits);
    RUN_TEST(test_files_path_chain);
    RUN_TEST(test_files_sort_by_name);
    RUN_TEST(test_files_sort_natural);
    RUN_TEST(test_files_sort_by_size);
    RUN_TEST(test_files_sort_by_dates);
    RUN_TEST(test_files_dir_order_for);
    RUN_TEST(test_extension);

    RUN_TEST(test_clamp_scroll);
    RUN_TEST(test_visible_range);
    RUN_TEST(test_scroll_to_reveal);
    RUN_TEST(test_format_count);
    RUN_TEST(test_split_clamp_ratio);
    RUN_TEST(test_split_left_width);
    RUN_TEST(test_drop_zone);
    RUN_TEST(test_push_primitives);
    RUN_TEST(test_shape_clip_clamp);

    RUN_TEST(test_path_join);
    RUN_TEST(test_path_up);
    RUN_TEST(test_path_hint);
    RUN_TEST(test_long_wpath);
    RUN_TEST(test_shell_hostile);
    RUN_TEST(test_query);
    RUN_TEST(test_query_token);
    RUN_TEST(test_query_key);
    RUN_TEST(test_rename_batch);
    RUN_TEST(test_collections);
    RUN_TEST(test_tags);
    RUN_TEST(test_query_tags);
    RUN_TEST(test_startmenu);
    RUN_TEST(test_copyeng);
    RUN_TEST(test_prunegate);
    RUN_TEST(test_grep);
    RUN_TEST(test_grepset);
    RUN_TEST(test_pdftext);
    RUN_TEST(test_officetext);
    RUN_TEST(test_mailtext);
    RUN_TEST(test_sigindex);
    RUN_TEST(test_binview);
    RUN_TEST(test_pool_interactive);

    RUN_TEST(test_filter_relation);
    RUN_TEST(test_filter_match);
    RUN_TEST(test_smatch);

    RUN_TEST(test_utf8_decode);
    RUN_TEST(test_utf8_wrap2);
    RUN_TEST(test_utf8_edit);

    RUN_TEST(test_fileops_pathlist);
    RUN_TEST(test_fileops_new_name);
    RUN_TEST(test_fileops_copy_name);

    RUN_TEST(test_json_bom);
    RUN_TEST(test_tga_decode);
    RUN_TEST(test_strlist);
    RUN_TEST(test_viewsite);
    RUN_TEST(test_ctxlayout);
    RUN_TEST(test_i18n_basic);
    RUN_TEST(test_i18n_completeness_en);
    RUN_TEST(test_i18n_langid);
    RUN_TEST(test_i18n_plural);
    RUN_TEST(test_animframes);
    RUN_TEST(test_xalloc);
    RUN_TEST(test_sha1);
    RUN_TEST(test_git_blob);
    RUN_TEST(test_git_wildmatch);
    RUN_TEST(test_git_ignore);
    RUN_TEST(test_git_config);
    RUN_TEST(test_git_delta);
    RUN_TEST(test_git_index);
    RUN_TEST(test_git_pack_formats);
    RUN_TEST(test_deflate);
    RUN_TEST(test_zipwrite);
    RUN_TEST(test_zipextract);
    RUN_TEST(test_zipcopy);
    RUN_TEST(test_tarwrite);
    RUN_TEST(test_dircmp);
    RUN_TEST(test_path_normalize);
    RUN_TEST(test_fuzzy);
    RUN_TEST(test_zip64);
    RUN_TEST(test_i18n_completeness_all);

    RUN_TEST(test_zip_inflate_stored);
    RUN_TEST(test_zip_stored_archive);
    RUN_TEST(test_zip_deflate_fixture);
    RUN_TEST(test_zip_crc32);
    RUN_TEST(test_zip_scan);

    RUN_TEST(test_unc_split);
    RUN_TEST(test_neterr_kind);
    RUN_TEST(test_share_is_folder);
    RUN_TEST(test_netloc_normalize);
    RUN_TEST(test_netloc_valid);
    RUN_TEST(test_netloc_add);

    RUN_TEST(test_scan_status);
    RUN_TEST(test_crumb_cut);
    RUN_TEST(test_labelcolor);
    RUN_TEST(test_itemorder_shift);
    RUN_TEST(test_itemorder_store);
    RUN_TEST(test_marks_follow_and_die);

    RUN_TEST(test_extension_nulle);
    RUN_TEST(test_refocus);
    RUN_TEST(test_refocus_volume);
    RUN_TEST(test_select_names);
    RUN_TEST(test_sort_ex_same);
    RUN_TEST(test_namemap);
    RUN_TEST(test_order_merge);
    RUN_TEST(test_prof_frame);
    RUN_TEST(test_prof_window);
    RUN_TEST(test_prof_coverage);

    printf("\n%d verifications, %d echec(s)\n", g_check_count, g_fail_count);
    return g_fail_count == 0 ? 0 : 1;   // code retour non-zero si un test echoue
}
