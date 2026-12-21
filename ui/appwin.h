#ifndef APPWIN_H
#define APPWIN_H

// SQUELETTE D'APPLICATION du kit : la fenetre, la part GENERIQUE de ses messages, la cadence
// d'images et la boucle principale. Une application decrit sa fenetre et ses crochets (AppWin),
// appelle appwin_create, appwin_gpu_create puis appwin_run ; sa propre procedure de fenetre ne
// traite que ce qui lui appartient.
//
// Ce que le kit fait pour elle :
//   - DPI : echelle initiale (systeme, puis celle du moniteur ou la fenetre apparait), et
//     WM_DPICHANGED (taille suggeree adoptee, crochet dpi_changed pour refaire les polices) ;
//   - souris : position (g_mouse_x/y), sortie de la fenetre (le survol s'eteint), et le
//     DOUBLE-CLIC, detecte ici une fois pour toutes : la classe n'a pas CS_DBLCLKS, chaque appui
//     arrive en WM_LBUTTONDOWN et appwin_down_is_double dit s'il complete une paire ;
//   - taille : backbuffer a la taille client et rendu synchrone a chaque WM_SIZE, plus aucun
//     rendu fenetre reduite, vsync coupee le temps d'un glisser de bord ou de titre ;
//   - cadre sans barre de titre (facultatif) : client = toute la fenetre, bords de
//     redimensionnement recrees, fenetre agrandie re-rentree dans l'ecran, barre des taches
//     auto-masquee laissee atteignable ;
//   - boucle : rendu seulement quand g_dirty, plafonne a la dalle sous la fenetre, sommeil
//     complet au repos, echeances de l'application tenues, ecrans a rafraichissement variable
//     maintenus.
//
// WM_DESTROY, WM_MOUSEMOVE, WM_LBUTTONDOWN et WM_IME_STARTCOMPOSITION parviennent ENSUITE a
// l'application, le kit ayant fait sa part. Les autres messages cites ci-dessus s'arretent au
// kit.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include "ui.h"   // Shape

typedef struct AppWin {
    // --- Fenetre ---
    const wchar_t *class_name;
    const wchar_t *title;
    int     width, height;      // taille initiale, en pixels a 96 dpi (multipliee par l'echelle)
    int     custom_frame;       // 1 = barre de titre retiree : l'application dessine la sienne
    float   resize_border;      // cadre custom : largeur de prise des bords, a 96 dpi
    WNDPROC proc;               // procedure de l'application ; NULL = DefWindowProcW

    // --- Crochets (tous facultatifs) ---
    void   (*render)(HWND);              // dessiner une frame TOUT DE SUITE
    void   (*dpi_changed)(void);         // l'echelle a change : refaire les polices
    int    (*keep_client)(HWND, int x, int y); // cadre custom : point qui reste client meme sur un bord
    void   (*tick)(HWND);                // a chaque tour de boucle, file de messages videe
    void   (*after_frame)(HWND);         // juste apres une frame rendue par la boucle
    int    (*busy)(void);                // une animation tourne sans entree : ~33 images/s
    void   (*idle)(HWND);                // au repos, avant de s'endormir
    double (*deadline_ms)(void);         // delai avant la prochaine echeance (ms) ; -1 = aucune
} AppWin;

// Cree la fenetre (non affichee). La description est copiee. NULL en cas d'echec.
HWND appwin_create(const AppWin *app);
// Cree le rendu GPU sur la fenetre et cale le backbuffer sur sa taille client. 0 = echec, la
// cause est dans renderer_last_error().
int  appwin_gpu_create(HWND hwnd);
// Boucle principale, jusqu'a WM_QUIT. Renvoie son code de sortie.
int  appwin_run(HWND hwnd);

// Pendant WM_LBUTTONDOWN : cet appui complete-t-il un double-clic (meme delai et meme
// tolerance de position que le systeme) ? Un 3e appui repart a zero.
int  appwin_down_is_double(void);

// Pendant WM_LBUTTONDOWN : l'appui vise-t-il VRAIMENT notre fenetre ? Faux quand elle vient
// d'apparaitre sous un pointeur immobile -- la fenetre qui la couvrait s'est fermee au clic
// precedent, et celui-ci est la suite du meme geste (double-clic sur une croix, clic de trop) :
// l'utilisateur ne voyait pas ce qu'il y avait dessous. Vrai des que le pointeur a bouge sur
// nous (au-dela de la tolerance du double-clic), ou qu'il y est arrive depuis plus d'un delai
// de double-clic.
int  appwin_pointer_deliberate(void);
// Pendant WM_LBUTTONDOWN : le rang de cet appui dans sa rafale (1 = isole, 2 = double, 3 =
// triple...). Contrairement a la paire ci-dessus, la rafale ne repart pas a zero au 3e appui.
int  appwin_down_count(void);

// WM_SETCURSOR, zone cliente. Curseur voulu par les widgets (I-beam sur un champ, main sur un
// lien) : 1 s'il a ete pose, 0 = aucun avis.
int  appwin_hover_cursor(void);
// Un popup MODAL est ouvert : fleche partout, sauf I-beam sur son champ (ui_modal_field).
// (x, y) = position REELLE du pointeur, en pixels client.
void appwin_modal_cursor(int x, int y);

// Debut de frame : remet le masque des exceptions flottantes. Une DLL tierce chargee dans le
// processus (pilote, extension du shell) peut l'ouvrir ; une division benigne (largeur nulle ->
// infini, absorbe par le clamp suivant) leverait alors une exception dans NOTRE code.
void appwin_fp_guard(void);

// Horloge monotone haute resolution, en millisecondes (a passer a ui_anim_tick).
double appwin_clock_ms(void);

// Envoie les formes au GPU en trois passes, une par atlas de police :
//   [0, overlay_start)        bande principale            (g_font)
//   g_small_arena             texte de la petite police   (g_menu_font)
//   [menu_start, +menu_n)     menu contextuel             (g_menu_font) ; menu_start < 0 = aucun
//   le reste                  overlays, popups            (g_font)
void appwin_draw_passes(const Shape *shapes, int count, int overlay_start,
                        int menu_start, int menu_n, int w, int h);

extern int g_surf_w, g_surf_h;   // taille du BACKBUFFER (derniere renderer_resize) : on rend a cette taille
extern int g_minimized;          // fenetre reduite : on ne rend pas (un Present invisible finit par tuer le device)
extern int g_vsync_on;           // preference vsync ; retablie apres un glisser de fenetre
extern int g_fps_cap;            // plafond d'images/s ; 0 = Auto (la dalle sous la fenetre)
extern int g_fps_screen;         // dernier taux de dalle detecte

// Duree d'une image a la cadence de l'ecran (ou du plafond choisi), en ms.
double appwin_frame_period_ms(HWND hwnd);

#endif // APPWIN_H
