// ui/appwin.c -- squelette d'application du kit. Voir appwin.h.

#include "appwin.h"
#include <windowsx.h>   // GET_X_LPARAM / GET_Y_LPARAM
#include <shellapi.h>   // SHAppBarMessage (barre des taches auto-masquee)
#include <dwmapi.h>     // DwmExtendFrameIntoClientArea (ombre du cadre custom)
#include <float.h>      // _controlfp_s
#include <string.h>
#include <stdlib.h>     // wcstod (UI_SCALE)
#include "ui_frame.h"
#include "renderer.h"
#include "ime.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "shell32.lib")

#define KLOG(...) do { if (ui_log) ui_log(__VA_ARGS__); } while (0)

int g_surf_w = 0, g_surf_h = 0;
int g_minimized  = 0;
int g_vsync_on   = 1;
int g_fps_cap    = 0;
int g_fps_screen = 60;

static AppWin s_app;
static int    s_mouse_tracking = 0;   // TrackMouseEvent arme (WM_MOUSELEAVE le consomme)
static int    s_down_double    = 0;   // le WM_LBUTTONDOWN courant complete un double-clic
static int    s_down_count     = 1;   // son rang dans une rafale d'appuis (1, 2, 3 = triple-clic...)
// ARRIVEE du pointeur sur la fenetre (cf. appwin_pointer_deliberate) : quand, ou, et s'il a
// vraiment bouge depuis.
static DWORD  s_enter_t = 0;
static int    s_enter_x = 0, s_enter_y = 0, s_moved = 0;

// Tolerance du double-clic au DPI de la fenetre, en pixels physiques (demi-rectangle).
static void dblclk_tol(HWND hwnd, int *cx, int *cy) {
    UINT ddpi = GetDpiForWindow(hwnd);
    if (!ddpi) ddpi = 96;
    *cx = GetSystemMetricsForDpi(SM_CXDOUBLECLK, ddpi) / 2;
    *cy = GetSystemMetricsForDpi(SM_CYDOUBLECLK, ddpi) / 2;
}

// Le pointeur vient d'arriver sur la fenetre (premier evenement souris depuis qu'il l'a
// quittee, ou qu'une autre fenetre la couvrait).
static void pointer_enter(int x, int y) {
    s_enter_t = (DWORD)GetMessageTime();
    s_enter_x = x; s_enter_y = y;
    s_moved   = 0;
}

// Echelle FORCEE pour les essais : variable d'environnement UI_SCALE (ex. 1.5). L'interface se
// dessine a cette echelle quel que soit l'ecran -- c'est ce qui permet de verifier un rendu a
// 150 % sans toucher au reglage d'affichage de Windows. Absente ou hors [0,5 ; 4] : l'ecran decide.
static float s_scale_force = 0.0f;
static float scale_of(float dpi_scale) { return s_scale_force > 0.0f ? s_scale_force : dpi_scale; }

double appwin_clock_ms(void) {
    static LARGE_INTEGER freq;
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    LARGE_INTEGER c; QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)freq.QuadPart;
}

static void render_now(HWND hwnd) { if (s_app.render) s_app.render(hwnd); }

// =============================== Procedure de fenetre ========================================
static LRESULT CALLBACK appwin_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    switch (msg) {
        case WM_DESTROY:
            PostQuitMessage(0);
            break;   // l'application peut encore liberer ce qui lui appartient

        // La fenetre a change de DPI (deplacee sur un autre moniteur, ou reglage d'echelle
        // change). wparam = nouveau DPI ; lparam = rectangle suggere par Windows (la taille
        // physique qui garde la MEME taille apparente). On adopte les deux, puis on re-cree
        // les polices a la nouvelle taille (le texte est re-rasterise, jamais etire).
        case WM_DPICHANGED: {
            g_dpi_scale = scale_of((float)HIWORD(wparam) / 96.0f);
            if (s_app.dpi_changed) s_app.dpi_changed();
            RECT *rc = (RECT *)lparam;
            SetWindowPos(hwnd, NULL, rc->left, rc->top, rc->right - rc->left, rc->bottom - rc->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            g_dirty = 1;
            KLOG("WM_DPICHANGED -> scale %.2f", g_dpi_scale);
            return 0;
        }

        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(hwnd, &ps);
            EndPaint(hwnd, &ps);
            g_dirty = 1;
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;   // on efface nous-memes (GPU) : evite le clignotement au resize

        case WM_MOUSELEAVE:
            // La souris a QUITTE la fenetre (ou une fenetre nous recouvre) : sans ce message,
            // g_mouse garderait sa derniere position et le dernier survol resterait allume
            // sous l'autre fenetre. Hors champ + redessin.
            s_mouse_tracking = 0;
            g_mouse_x = -10000; g_mouse_y = -10000;
            g_dirty = 1;
            render_now(hwnd);
            return 0;

        case WM_MOUSEMOVE:
            g_mouse_x = (int)(short)LOWORD(lparam);
            g_mouse_y = (int)(short)HIWORD(lparam);
            if (!s_mouse_tracking) pointer_enter(g_mouse_x, g_mouse_y);
            else if (!s_moved) {
                int cx, cy; dblclk_tol(hwnd, &cx, &cy);
                if (g_mouse_x - s_enter_x < -cx || g_mouse_x - s_enter_x > cx ||
                    g_mouse_y - s_enter_y < -cy || g_mouse_y - s_enter_y > cy) s_moved = 1;
            }
            if (!s_mouse_tracking) {   // (re)arme WM_MOUSELEAVE pour cette visite de la souris
                TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, hwnd, 0 };
                if (TrackMouseEvent(&tme)) s_mouse_tracking = 1;
            }
            g_dirty = 1;
            break;

        // DOUBLE-CLIC CENTRALISE : la classe n'a pas CS_DBLCLKS -> Windows envoie un simple
        // WM_LBUTTONDOWN a CHAQUE clic (pas de WM_LBUTTONDBLCLK separe, qu'il faudrait traiter
        // en miroir et ou naissent les bugs de double-clic). On le detecte ICI, une seule fois,
        // avec le delai et la tolerance de position du systeme. Seuls les gestes qui le VEULENT
        // le consultent (ouvrir, selectionner un mot, agrandir par le titre) ; pour tout le
        // reste, chaque clic = 1 action, automatiquement.
        case WM_LBUTTONDOWN: {
            g_mouse_x = (int)(short)LOWORD(lparam);
            g_mouse_y = (int)(short)HIWORD(lparam);
            // Appui sans aucun mouvement prealable sur nous : le pointeur ARRIVE avec lui.
            if (!s_mouse_tracking) pointer_enter(g_mouse_x, g_mouse_y);
            static DWORD s_last_t = 0; static int s_last_x = 0, s_last_y = 0;
            DWORD now = (DWORD)GetMessageTime();
            // Tolerance du double-clic au DPI de CETTE fenetre (en pixels physiques, comme la souris).
            int cx, cy; dblclk_tol(hwnd, &cx, &cy);
            s_down_double = 0;
            if (s_last_t && (now - s_last_t) <= GetDoubleClickTime() &&
                g_mouse_x - s_last_x >= -cx && g_mouse_x - s_last_x <= cx &&
                g_mouse_y - s_last_y >= -cy && g_mouse_y - s_last_y <= cy) {
                s_down_double = 1; s_last_t = 0;   // 2e clic d'une paire : un 3e repart a zero
            } else {
                s_last_t = now;
            }
            s_last_x = g_mouse_x; s_last_y = g_mouse_y;
            // La RAFALE, elle, ne repart pas a la paire : chaque appui assez proche du precedent
            // (meme delai, meme tolerance) la prolonge -- c'est le triple-clic d'un editeur.
            {   static DWORD s_run_t = 0; static int s_run_x = 0, s_run_y = 0;
                int close_by = s_run_t && (now - s_run_t) <= GetDoubleClickTime() &&
                           g_mouse_x - s_run_x >= -cx && g_mouse_x - s_run_x <= cx &&
                           g_mouse_y - s_run_y >= -cy && g_mouse_y - s_run_y <= cy;
                s_down_count = close_by ? s_down_count + 1 : 1;
                s_run_t = now; s_run_x = g_mouse_x; s_run_y = g_mouse_y;
            }
            break;
        }

        case WM_IME_STARTCOMPOSITION:
            // Placer composition et candidats AVANT que Windows ne les affiche, sans attendre la
            // frame suivante ; l'affichage lui-meme reste celui de l'IME (DefWindowProcW).
            ime_on_start(hwnd);
            break;

        case WM_SIZE:
            // Reduite : taille client 0 -> on ARRETE de rendre (un Present sur une fenetre
            // invisible finit par tuer le device).
            if (wparam == SIZE_MINIMIZED) { g_minimized = 1; return 0; }
            g_minimized = 0;
            // Redimensionnement CONTINU, y compris pendant le glisser d'un bord : backbuffer
            // retaille + rendu + Present SYNCHRONES a chaque WM_SIZE -> le texte garde sa taille
            // reelle (sinon DWM etire la derniere image jusqu'au relachement). Pas de trou noir :
            // le Present suit immediatement (vsync coupee pendant le glisser, cf. plus bas).
            if (LOWORD(lparam) > 0 && HIWORD(lparam) > 0) {
                renderer_resize(LOWORD(lparam), HIWORD(lparam));
                g_surf_w = LOWORD(lparam); g_surf_h = HIWORD(lparam);
                g_dirty = 1;
                render_now(hwnd);
            }
            return 0;

        // Glisser interactif (bord OU titre) : vsync coupee, un Present bloquant prendrait du
        // retard sur la souris. Au relachement : la preference revient, vrai resize, rendu net.
        case WM_ENTERSIZEMOVE:
            renderer_set_vsync(0);
            return 0;
        case WM_EXITSIZEMOVE: {
            renderer_set_vsync(g_vsync_on);
            RECT rc;
            GetClientRect(hwnd, &rc);
            if (rc.right > 0 && rc.bottom > 0) {
                renderer_resize(rc.right, rc.bottom);
                g_surf_w = rc.right; g_surf_h = rc.bottom;
            }
            g_dirty = 1;
            render_now(hwnd);
            return 0;
        }

        // ============ Cadre custom : barre de titre retiree ============
        // On retire la zone non-cliente : le client occupe TOUTE la fenetre. Agrandie, Windows
        // la fait deborder de l'epaisseur du cadre : on re-rentre de cette epaisseur, sinon le
        // contenu serait rogne et la barre des taches couverte.
        case WM_NCCALCSIZE:
            if (s_app.custom_frame && wparam) {
                NCCALCSIZE_PARAMS *p = (NCCALCSIZE_PARAMS *)lparam;
                WINDOWPLACEMENT wp = { sizeof(wp) };
                if (GetWindowPlacement(hwnd, &wp) && wp.showCmd == SW_SHOWMAXIMIZED) {
                    // Epaisseur du cadre au DPI de CETTE fenetre : GetSystemMetrics la donne pour
                    // l'ecran principal, fausse sur un ecran d'une autre echelle.
                    UINT wdpi = GetDpiForWindow(hwnd);
                    if (!wdpi) wdpi = 96;
                    int bx = GetSystemMetricsForDpi(SM_CXFRAME, wdpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, wdpi);
                    int by = GetSystemMetricsForDpi(SM_CYFRAME, wdpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, wdpi);
                    p->rgrc[0].left   += bx;
                    p->rgrc[0].right  -= bx;
                    p->rgrc[0].top    += by;
                    p->rgrc[0].bottom -= by;
                    // Barre des taches AUTO-MASQUEE : agrandie, on couvrirait la bande de 1 px qui
                    // la fait reapparaitre au survol -> on lui rend 1 px sur SON bord.
                    APPBARDATA abst; memset(&abst, 0, sizeof(abst)); abst.cbSize = sizeof(abst);
                    if (SHAppBarMessage(ABM_GETSTATE, &abst) & ABS_AUTOHIDE) {
                        APPBARDATA abpos; memset(&abpos, 0, sizeof(abpos)); abpos.cbSize = sizeof(abpos);
                        UINT edge = ABE_BOTTOM;   // repli : bord bas (le plus courant)
                        if (SHAppBarMessage(ABM_GETTASKBARPOS, &abpos)) edge = abpos.uEdge;
                        if      (edge == ABE_BOTTOM) p->rgrc[0].bottom -= 1;
                        else if (edge == ABE_TOP)    p->rgrc[0].top    += 1;
                        else if (edge == ABE_LEFT)   p->rgrc[0].left   += 1;
                        else                         p->rgrc[0].right  -= 1;
                    }
                }
                return 0;   // pas de bordure non-cliente : le client = toute la fenetre
            }
            break;

        // On recree NOUS-MEMES les zones non-clientes : les bords redimensionnent, tout le reste
        // est client (l'application gere ses boutons de fenetre et le deplacement par le titre).
        // keep_client passe en premier : ses zones (boutons de fenetre) priment sur la fine
        // bande de redimensionnement du haut.
        case WM_NCHITTEST: {
            if (!s_app.custom_frame) break;
            POINT pt = { GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
            ScreenToClient(hwnd, &pt);
            RECT rc; GetClientRect(hwnd, &rc);
            if (s_app.keep_client && s_app.keep_client(hwnd, pt.x, pt.y)) return HTCLIENT;
            WINDOWPLACEMENT wp = { sizeof(wp) };
            int maxd = GetWindowPlacement(hwnd, &wp) && wp.showCmd == SW_SHOWMAXIMIZED;
            int b = (int)(s_app.resize_border * g_dpi_scale);
            if (!maxd) {   // bords de redimensionnement (pas quand agrandie)
                int L = pt.x < b, R = pt.x >= rc.right - b, T = pt.y < b, B = pt.y >= rc.bottom - b;
                if (T && L) return HTTOPLEFT;     if (T && R) return HTTOPRIGHT;
                if (B && L) return HTBOTTOMLEFT;  if (B && R) return HTBOTTOMRIGHT;
                if (L) return HTLEFT;  if (R) return HTRIGHT;  if (T) return HTTOP;  if (B) return HTBOTTOM;
            }
            return HTCLIENT;
        }
    }
    return s_app.proc ? s_app.proc(hwnd, msg, wparam, lparam) : DefWindowProcW(hwnd, msg, wparam, lparam);
}

int appwin_pointer_deliberate(void) {
    if (s_moved) return 1;
    // Toucher ou stylet : le pointeur saute droit a l'endroit touche, sans trajet. Un appui qui
    // "arrive" ainsi est le geste normal, pas la suite d'un clic dans une autre fenetre. Windows
    // le signe dans l'info du message (MI_WP_SIGNATURE).
    if (((ULONG_PTR)GetMessageExtraInfo() & 0xFFFFFF00) == 0xFF515700) return 1;
    return (DWORD)GetMessageTime() - s_enter_t > GetDoubleClickTime();
}

int appwin_down_is_double(void) { return s_down_double; }
int appwin_down_count(void)     { return s_down_count; }

int appwin_hover_cursor(void) {
    if (g_hover_text) { SetCursor(LoadCursor(NULL, IDC_IBEAM)); return 1; }
    if (g_hover_link) { SetCursor(LoadCursor(NULL, IDC_HAND));  return 1; }
    return 0;
}

void appwin_modal_cursor(int x, int y) {
    SetCursor(LoadCursor(NULL, ui_modal_field_hit(x, y) ? IDC_IBEAM : IDC_ARROW));
}

// =============================== Creation ====================================================
HWND appwin_create(const AppWin *app) {
    s_app = *app;
    // Echelle DPI initiale (per-monitor v2 declare dans le manifeste -> de vrais pixels
    // physiques). GetDpiForSystem / GetDpiForWindow charges dynamiquement (Windows 10 1607+) :
    // sur un Windows plus ancien, l'echelle reste 1.
    typedef UINT (WINAPI *GetDpiForSystem_t)(void);
    typedef UINT (WINAPI *GetDpiForWindow_t)(HWND);
    HMODULE user32 = GetModuleHandleA("user32.dll");
    GetDpiForSystem_t pGetDpiForSystem = (GetDpiForSystem_t)(void *)GetProcAddress(user32, "GetDpiForSystem");
    GetDpiForWindow_t pGetDpiForWindow = (GetDpiForWindow_t)(void *)GetProcAddress(user32, "GetDpiForWindow");
    {
        wchar_t v[16];
        DWORD n = GetEnvironmentVariableW(L"UI_SCALE", v, 16);
        if (n > 0 && n < 16) {
            float f = (float)wcstod(v, NULL);
            if (f >= 0.5f && f <= 4.0f) s_scale_force = f;
        }
    }
    if (pGetDpiForSystem) g_dpi_scale = (float)pGetDpiForSystem() / 96.0f;
    g_dpi_scale = scale_of(g_dpi_scale);

    // Fenetre UNICODE : en ANSI, WM_CHAR livre la page de code du systeme (cp1252) -- l'euro
    // arrive en 0x80, et tout ce qui en sort (grec, cyrillique, une saisie IME) en "?". Les
    // versions W de la classe, de DefWindowProc et de la boucle vont ensemble.
    HINSTANCE inst = GetModuleHandleW(NULL);
    WNDCLASSW wc = {0};
    wc.style         = CS_OWNDC;   // PAS de CS_DBLCLKS : double-clic detecte dans WM_LBUTTONDOWN
    wc.lpfnWndProc   = appwin_proc;
    wc.hInstance     = inst;
    wc.lpszClassName = app->class_name;
    wc.hCursor       = LoadCursor(NULL, IDC_ARROW);
    RegisterClassW(&wc);

    HWND hwnd = CreateWindowExW(0, app->class_name, app->title, WS_OVERLAPPEDWINDOW,
                                CW_USEDEFAULT, CW_USEDEFAULT,
                                (int)((float)app->width * g_dpi_scale), (int)((float)app->height * g_dpi_scale),
                                NULL, NULL, inst, NULL);
    if (!hwnd) { KLOG("CreateWindowExW a echoue (erreur %lu)", GetLastError()); return NULL; }

    if (app->custom_frame) {
        // 1 px de cadre etendu par DWM : on garde l'OMBRE portee et le rendu fluide au resize.
        // SWP_FRAMECHANGED force un WM_NCCALCSIZE (sinon la barre de titre resterait jusqu'au
        // premier redimensionnement).
        MARGINS m = { 0, 0, 0, 1 };
        DwmExtendFrameIntoClientArea(hwnd, &m);
        SetWindowPos(hwnd, NULL, 0, 0, 0, 0,
                     SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    // Affine l'echelle avec le DPI du MONITEUR ou la fenetre est reellement apparue (peut
    // differer du DPI systeme en multi-ecrans).
    if (pGetDpiForWindow) g_dpi_scale = (float)pGetDpiForWindow(hwnd) / 96.0f;
    g_dpi_scale = scale_of(g_dpi_scale);
    KLOG("DPI scale initial : %.2f%s", g_dpi_scale, s_scale_force > 0.0f ? " (force par UI_SCALE)" : "");
    return hwnd;
}

int appwin_gpu_create(HWND hwnd) {
    if (!renderer_create(hwnd)) return 0;   // device GPU + presentation + vsync + pipeline
    RECT rc;
    GetClientRect(hwnd, &rc);   // la swap chain a ete creee a la taille client
    g_surf_w = rc.right - rc.left;
    g_surf_h = rc.bottom - rc.top;
    renderer_set_vsync(g_vsync_on);
    return 1;
}

// =============================== Garde du flottant ===========================================
// Le masque des exceptions flottantes est un etat PAR THREAD, et il ne nous appartient pas
// vraiment : n'importe quelle DLL chargee dans notre processus peut le changer -- verbes du menu
// contextuel, fournisseurs de miniatures, pilotes. Certaines runtimes DEMASQUENT la division par
// zero en s'initialisant.
//
// Consequence : nos divisions flottantes, jusque-la parfaitement benignes (une largeur nulle
// donne l'infini, que le clamp suivant absorbe), se mettent a LEVER. Le plantage arrive alors
// dans NOTRE code, longtemps apres le coupable et sans aucun rapport visible avec lui.
//
// On reaffirme donc le masque a chaque frame. On le LIT d'abord et on n'ecrit que s'il a bouge :
// la lecture ne coute rien, l'ecriture vide le pipeline flottant. Et on le journalise -- si ca
// arrive un jour chez un utilisateur, cette ligne dira ce qu'aucune pile d'appels ne dirait.
void appwin_fp_guard(void) {
    unsigned cur = 0;
    if (_controlfp_s(&cur, 0, 0) != 0) return;
    if ((cur & _MCW_EM) == _MCW_EM) return;   // tout masque : rien a faire
    unsigned dummy = 0;
    _controlfp_s(&dummy, _MCW_EM, _MCW_EM);
    KLOG("flottant: masque d'exceptions restaure (etait 0x%08X) -- une DLL tierce l'avait ouvert", cur);
}

// =============================== Passes de rendu =============================================
void appwin_draw_passes(const Shape *shapes, int count, int overlay_start,
                        int menu_start, int menu_n, int w, int h) {
    const Shape *slist = (const Shape *)g_small_arena.base;
    int slist_n  = (int)(g_small_arena.pos / sizeof(Shape));
    int has_menu = (menu_start >= 0 && menu_n > 0);

    renderer_set_atlas(g_font.atlas_tex);                     // 1) bande principale
    if (overlay_start > 0) renderer_draw(shapes, overlay_start, w, h);

    // 1b) titres (grande police) : au-dessus des cartes qui les portent, et SOUS tout ce qui est
    //     en petite police -- des popups y vivent (recherche globale, cartes d'infos), et un titre
    //     dessine apres eux passait par-dessus.
    int tlist_n = g_title_arena.base ? (int)(g_title_arena.pos / sizeof(Shape)) : 0;
    if (tlist_n > 0 && g_title_font.atlas_tex) {
        renderer_set_atlas(g_title_font.atlas_tex);
        renderer_draw((const Shape *)g_title_arena.base, tlist_n, w, h);
    }

    renderer_set_atlas(g_menu_font.atlas_tex);                // 2) petite police : texte + menu
    if (slist_n > 0) renderer_draw(slist, slist_n, w, h);
    if (has_menu)    renderer_draw(shapes + menu_start, menu_n, w, h);

    renderer_set_atlas(g_font.atlas_tex);                     // 3) overlays restants (popups)
    int rest = has_menu ? menu_start + menu_n : overlay_start;
    if (count - rest > 0) renderer_draw(shapes + rest, count - rest, w, h);
}

// =============================== Cadence =====================================================
// Attente PRECISE du reste d'une frame. Sleep() a la resolution par defaut du systeme
// (~15,6 ms) DEBORDE : demander 5 ms en donne 15. La periode reelle valait donc le temps de
// rendu PLUS un quantum entier -- on visait 60 images par seconde, on en delivrait 34, mesure
// au compteur de frames. Un minuteur haute resolution tient le delai demande.
// Repli sur Sleep si le systeme est anterieur a Windows 10 1803.
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

static void frame_wait(double ms) {
    static HANDLE timer = NULL;
    static int    tried = 0;
    if (ms <= 0.0) return;
    if (!tried) {
        tried = 1;
        timer = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    }
    if (timer) {
        LARGE_INTEGER due;
        due.QuadPart = -(LONGLONG)(ms * 10000.0);   // relatif, en unites de 100 ns
        if (SetWaitableTimer(timer, &due, 0, NULL, NULL, FALSE)) {
            WaitForSingleObject(timer, INFINITE);
            return;
        }
    }
    Sleep((DWORD)ms + 1);
}

// Le plafond de rendu existe pour ne pas tourner a vide : bouger la souris invalide a chaque
// message, et sans frein la boucle rendrait en continu. Un plafond fixe a 60 laisserait les deux
// tiers de la fluidite d'une dalle a 165 Hz au vestiaire.
//
// AUTO = la dalle SOUS LA FENETRE, pas "l'ecran principal". C'est ce qui rend le multi-ecran
// correct : trainer la fenetre d'un 165 Hz vers un 60 Hz abaisse le plafond, et le ramener le
// releve. La detection ne coute que deux appels systeme, sans la moindre I/O : on la refait a
// chaque frame plutot que de maintenir un cache qu'il faudrait invalider correctement.
//
// Mesure (balayage souris continu a 500 Hz) : 60 images/s coutent 6,3 % d'un coeur, 165 en
// coutent 16,1 %. Au repos les deux sont a 0 % -- on ne rend rien quand rien ne change, et c'est
// ce qui rend un plafond haut acceptable.
static int screen_hz(HWND hwnd) {
    HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFOEXW mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, (MONITORINFO *)&mi)) return 60;
    DEVMODEW dm;
    memset(&dm, 0, sizeof(dm));
    dm.dmSize = sizeof(dm);
    if (!EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm)) return 60;
    int hz = (int)dm.dmDisplayFrequency;
    if (hz < 30)  return 60;   // 0 ou 1 = "materiel par defaut" : aucune information utile
    if (hz > 480) hz = 480;    // garde-fou : on ne suit pas un mode aberrant
    return hz;
}

static double frame_period_ms(HWND hwnd);
double appwin_frame_period_ms(HWND hwnd) { return frame_period_ms(hwnd); }

static double frame_period_ms(HWND hwnd) {
    int hz = g_fps_cap;
    if (hz <= 0) {
        hz = screen_hz(hwnd);
        if (hz != g_fps_screen) {
            g_fps_screen = hz;
            KLOG("cadence: ecran a %d Hz (plafond automatique)", hz);
        }
    }
    if (hz < 30) hz = 30;
    return 1000.0 / (double)hz;
}

// =============================== Boucle ======================================================
int appwin_run(HWND hwnd) {
    double last_render = 0.0;
    int    s_vrr = 0;               // l'ecran suit nos Present : on represente
    int    s_vrr_mode = 0;          // ce qu'on surveille : 1 scan direct, 2 composition au premier plan
    int    s_vrr_logged = 0;        // verdict "stable" deja note pour ce mode
    double s_vrr_probe_t = 0.0;
    for (;;) {
        MSG msg;
        int drained = 0;
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            drained++;
            if (msg.message == WM_QUIT) return (int)msg.wParam;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (drained > 1000) KLOG("peek drained %d msgs (real storm?)", drained);
        if (s_app.tick) s_app.tick(hwnd);

        // On rend au plus une fois par periode de la dalle ; une invalidation arrivee trop tot
        // attend le reste de la periode (un evenement peut reveiller avant). La premiere
        // invalidation apres le repos passe tout de suite : la reactivite est preservee.
        const double FRAME_MS = frame_period_ms(hwnd);
        double now = appwin_clock_ms();
        if (g_minimized) {
            // Reduite : aucun rendu, on dort jusqu'au prochain message (restauration...).
            MsgWaitForMultipleObjectsEx(0, NULL, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        } else if (g_dirty) {
            double since = now - last_render;
            if (since >= FRAME_MS) {
                // g_dirty vide AVANT de rendre : une frame qui en demande une SUIVANTE (animation
                // en cours) en le reposant pendant le rendu est respectee -> l'animation tourne
                // sans qu'il faille bouger la souris.
                g_dirty = 0;
                render_now(hwnd);
                last_render = now;
                if (s_app.after_frame) s_app.after_frame(hwnd);
            } else {
                // Trop tot : on DORT le reste de la frame. PAS de MsgWaitForMultipleObjectsEx
                // (MWMO_INPUTAVAILABLE) ici : il revient immediatement tant que des WM_MOUSEMOVE
                // sont en file -> la boucle tournerait a vide. Les mouvements s'accumulent
                // pendant l'attente et sont coalesces : la frame suivante rend la DERNIERE
                // position.
                frame_wait(FRAME_MS - since);
            }
        } else if (s_app.busy && s_app.busy()) {
            render_now(hwnd);   // anime (phase basee sur le temps), ~33 images/s
            last_render = now;
            // Attente INTERROMPUE par ce qu'on attend justement : le resultat d'un travail (message
            // poste), une touche, un clic. Un Sleep(30) le laissait patienter jusqu'a 30 ms -- un
            // dossier lu en une demi-milliseconde s'affichait ainsi 40 ms apres la touche, derriere
            // une image vide. Les mouvements de souris, eux, ne reveillent pas : ils s'accumulent
            // et la frame suivante prend la derniere position.
            MsgWaitForMultipleObjectsEx(0, NULL, 30, QS_ALLPOSTMESSAGE | QS_SENDMESSAGE | QS_KEY | QS_MOUSEBUTTON, 0);
        } else {
            if (s_app.idle) s_app.idle(hwnd);
            // On dort jusqu'au prochain evenement, 2 s au plus : un reveil de garde, pour que
            // tick tourne meme quand rien ne se passe. Cout negligeable, ~0 % au repos.
            //
            // MAIS une echeance de l'application (un chargement differe, un rafraichissement
            // regroupe) n'aurait AUCUN temoin : la souris qui s'arrete n'emet plus rien, et
            // l'echeance attendrait le reveil de garde. On borne donc l'attente a l'echeance,
            // et on redemande une frame en sortant : c'est elle qui decidera.
            DWORD tmo = 2000;
            double due = s_app.deadline_ms ? s_app.deadline_ms() : -1.0;
            double uw  = ui_wake_due_ms(now);   // un element du kit anime dans le temps (curseur)
            if (uw >= 0.0 && (due < 0.0 || uw < due)) due = uw;
            if (due >= 0.0 && due < (double)tmo) tmo = (DWORD)due + 1;
            // SCAN DIRECT (fenetre agrandie : l'ecran lit notre image sans passer par le bureau).
            // Un ecran a rafraichissement variable se cale alors sur nos Present, et au repos on
            // n'en fait aucun : il tombait a quelques hertz, souris comprise. Mais un Present
            // coute son prix au pilote (mesure : 4 % d'un coeur a 60 Hz), et la plupart des
            // ecrans ne varient pas. On ne represente donc que si le rafraichissement S'EFFONDRE
            // vraiment : en scan direct, toutes les VRR_PROBE_MS, on mesure l'intervalle entre
            // deux balayages ; au-dela du double de la periode de la dalle, l'ecran s'est cale
            // sur nous, et on represente la derniere image telle quelle -- une copie GPU, pas une
            // frame -- a la MEME cadence que les vraies images (FRAME_MS : la dalle, ou le plafond
            // choisi). Plafonner les repetitions plus bas (60 Hz) faisait alterner l'ecran entre
            // cette cadence au repos et la pleine cadence au survol : sur une dalle OLED, dont la
            // luminosite depend de la frequence, c'est un scintillement de tout l'ecran. Le cout
            // suit la cadence (4 % d'un coeur a 60 Hz) et ne se paie que si l'effondrement est
            // detecte. Le retour en composition remet tout a zero. Tant que le mode n'est PAS SU (DXGI ne repond qu'apres une
            // composition), on represente a faible cadence : c'est ce qui fait venir la reponse.
            const double PROBE_MS = 250.0, VRR_PROBE_MS = 3000.0;
            //
            // FENETRE ORDINAIRE, composee par le bureau : un pilote peut aussi y caler l'ecran
            // (le "G-Sync fenetre" de NVIDIA traite toute application Direct3D au premier plan
            // comme un jeu). Meme mesure, meme remede, mais seulement AU PREMIER PLAN : c'est la
            // seule fenetre que le pilote suit, et ailleurs la mesure ne serait que du temps perdu
            // (deux balayages attendus sur ce fil, toutes les VRR_PROBE_MS). Il faut alors aussi
            // demander au rendu de garder chaque image (renderer_keep_frames) : en composition, il
            // ne le fait pas. Changer de mode -- perdre le premier plan, passer en scan direct --
            // remet tout a zero, et le verdict "stable" n'est note qu'une fois par mode.
            int direct = renderer_direct_scanout();
            int mode = direct > 0 ? 1 : (direct == 0 && GetForegroundWindow() == hwnd) ? 2 : 0;
            if (mode != s_vrr_mode) {
                if (s_vrr) { s_vrr = 0; renderer_keep_frames(0); }
                s_vrr_mode = mode; s_vrr_logged = 0; s_vrr_probe_t = now;
            }
            if (mode && !s_vrr && now - s_vrr_probe_t >= VRR_PROBE_MS) {
                s_vrr_probe_t = now;
                double vb = renderer_vblank_interval_ms();
                const char *where = mode == 1 ? "scan direct" : "fenetre composee";
                if (vb > FRAME_MS * 2.0 + 4.0) {
                    s_vrr = 1;
                    if (mode == 2) renderer_keep_frames(1);
                    KLOG("gpu: %s : l'ecran s'est cale sur nous (%.1f ms entre deux balayages, dalle a %.1f ms) : on represente a cadence fixe", where, vb, FRAME_MS);
                } else if (!s_vrr_logged) {
                    s_vrr_logged = 1;
                    KLOG("gpu: %s, rafraichissement stable (%.1f ms entre deux balayages) : rien a faire", where, vb);
                }
            }
            if (direct < 0 || s_vrr) {
                double per = s_vrr ? FRAME_MS : PROBE_MS;
                DWORD rep = (DWORD)per;
                if (rep < 1) rep = 1;
                if (rep < tmo) tmo = rep;
            }
            DWORD wr = MsgWaitForMultipleObjectsEx(0, NULL, tmo, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
            // Une frame de plus SEULEMENT si une echeance est effectivement tombee. En demander
            // une tant qu'elle est simplement EN ATTENTE ferait tourner la boucle a pleine
            // cadence pendant tout le delai -- exactement ce qu'on cherche a eviter.
            if (s_app.deadline_ms && s_app.deadline_ms() == 0.0) g_dirty = 1;
            if (ui_wake_due_ms(appwin_clock_ms()) == 0.0) g_dirty = 1;
            // Reveil par l'horloge, rien a rendre : on represente. Un message en attente passe
            // d'abord (il peut demander une vraie frame) ; sans image gardee, on en rend une.
            if ((direct < 0 || s_vrr) && wr == WAIT_TIMEOUT && !g_dirty && !renderer_present_repeat()) g_dirty = 1;
        }
    }
}
