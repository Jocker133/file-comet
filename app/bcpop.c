// app/bcpop.c -- liste DEROULANTE du fil d'Ariane : le contenu d'un dossier (clic sur un
// chevron), ou la completion d'un chemin tape (segment actif). Listage sur un thread du pool,
// tri, activation, dessin. Le clavier est dans main.c.

#include <stdio.h>
#include <stdlib.h>       // qsort, malloc
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "ui.h"           // push_rect, push_icon
#include "widgets.h"      // cartes, boutons, icone de recherche
#include "field.h"        // champ de saisie dessine
#include "popup.h"        // placement du popup
#include "palkit.h"       // outils communs des palettes
#include "menu.h"         // icones (ICON_*, glyphs.h)
#include "i18n.h"
#include "ui_state.h"     // souris, arenes, polices, demandes de navigation
#include "pool.h"         // listage sur un thread du pool
#include "icons.h"        // icones du systeme
#include "places.h"       // Ce PC
#include "unc.h"          // serveurs reseau (\\serveur)
#include "bcpop.h"

// Le listage d'un dossier TAPE part sur un thread du pool. Sur le thread d'interface, chaque
// '\' tape vers un NAS endormi ou un partage eteint figeait la fenetre pendant tout le delai
// reseau -- le geste le plus banal d'une barre d'adresse. Le resultat revient par une boite a
// une place ; il n'y remplace qu'un resultat plus ancien, jamais un plus recent (un NAS lent
// peut repondre APRES un dossier local demande ensuite).
typedef struct BcpopScan {
    LONG          gen;
    int           n;
    char          dir[1024];
    char          names[BCPOP_MAX][264];
    unsigned char isdir[BCPOP_MAX];
} BcpopScan;

// =============================== § Etat ====================================

int   g_bcpop_open = 0;
static char  g_bcpop_dir[1024];             // dossier liste
static float g_bcpop_ax = 0, g_bcpop_ay = 0;   // ancre (pastille du segment / sous la toolbar)
static char  g_bcpop_query[1024] = "";      // filtre (mode chevron) OU chemin complet (mode segment actif)
static char  g_bcpop_ftags[96] = "";        // jetons des pastilles (cf. ceux d'Aller a)
static int   g_bcpop_path_mode = 0;         // 1 = popup "segment actif" : champ chemin + boutons nav + pied keycaps
static EditField g_bcpop_ef;
static int   g_bcpop_sel = 0;               // ligne selectionnee (liste filtree)
static float g_bcpop_scroll = 0;
static float g_bcpop_rx, g_bcpop_ry, g_bcpop_rw, g_bcpop_rh;    // rect (pose a la frame)

static float g_bcpop_listy = 0, g_bcpop_rowh = 0, g_bcpop_listh = 0;
static float g_bcpop_clrx0 = 0, g_bcpop_clrx1 = 0, g_bcpop_textx = 0, g_bcpop_fy0 = 0, g_bcpop_fy1 = 0;
static char  g_bcpop_names[BCPOP_MAX][264]; // listing leger (noms UTF-8 tronques)

static unsigned char g_bcpop_isdir[BCPOP_MAX];
static int   g_bcpop_ord[BCPOP_MAX];        // ordre trie (dossiers d'abord, alpha)

static int   g_bcpop_n = 0;
// Listage ASYNCHRONE (cf. bcpop_scan) : chaque demande porte une generation ; seul le resultat
// de la derniere est pris, les autres -- dossiers deja depasses par la frappe -- sont jetes.
static volatile LONG g_bcpop_gen = 0;
static int   g_bcpop_loading = 0;           // un listage est en vol pour g_bcpop_dir
static int   g_bcpop_vis[BCPOP_MAX];        // indices filtres (poses par le draw)

static int   g_bcpop_visn = 0;
static GotoRow g_bcpop_grows[BOOKMARK_MAX + 128];   // lignes Go To du popup chemin (posees au draw)

static int   g_bcpop_gn = 0;                        // nb de lignes Go To
static int   g_bcpop_gmode = 0;                     // 1 = le popup chemin montre le contenu Go To
static ScrollView g_bcpop_sv;               // barre de la liste (cf. ui/scroll.h)

// =============================== § Listage, tri, activation ===============

static int bcpop_cmp(const void *a, const void *b) {
    int ia = *(const int *)a, ib = *(const int *)b;
    if (g_bcpop_isdir[ia] != g_bcpop_isdir[ib]) return (int)g_bcpop_isdir[ib] - (int)g_bcpop_isdir[ia];
    return _stricmp(g_bcpop_names[ia], g_bcpop_names[ib]);
}

static SRWLOCK    g_bcpop_res_lock = SRWLOCK_INIT;
static BcpopScan *g_bcpop_res = NULL;   // resultat en attente (possede par la boite)
// Un enfant de serveur (partage, distribution WSL) -> une ligne de completion, comme un dossier.
static void bcpop_server_push(const char *name, void *ctx) {
    BcpopScan *s = (BcpopScan *)ctx;
    if (s->n >= BCPOP_MAX) return;
    snprintf(s->names[s->n], sizeof(s->names[0]), "%s", name);
    s->isdir[s->n] = 1;
    s->n++;
}

static void CALLBACK bcpop_scan_work(PTP_CALLBACK_INSTANCE inst, void *ctx, PTP_WORK work) {
    (void)inst;
    BcpopScan *s = (BcpopScan *)ctx;
    char pat[1024]; wchar_t wq[1024];
    size_t dl = strlen(s->dir);
    snprintf(pat, sizeof(pat), (dl && s->dir[dl - 1] == '\\') ? "%s*" : "%s\\*", s->dir);
    // "\\wsl.localhost\" : un serveur ne se liste pas par l'API fichier (cf. files_server_children).
    if (unc_is_server(s->dir)) files_server_children(s->dir, bcpop_server_push, s, NULL);
    else if (MultiByteToWideChar(CP_UTF8, 0, pat, -1, wq, 1024) > 0) {
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW(wq, &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if (pool_aborting()) break;
                if (fd.cFileName[0] == L'.' && (fd.cFileName[1] == 0 ||
                    (fd.cFileName[1] == L'.' && fd.cFileName[2] == 0))) continue;
                if (s->n >= BCPOP_MAX) break;
                WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, s->names[s->n],
                                    (int)sizeof(s->names[0]), NULL, NULL);
                s->isdir[s->n] = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? 1 : 0;
                s->n++;
            } while (FindNextFileW(h, &fd));
            FindClose(h);
        }
    }
    BcpopScan *drop = s;
    AcquireSRWLockExclusive(&g_bcpop_res_lock);
    if (!g_bcpop_res || g_bcpop_res->gen < s->gen) { drop = g_bcpop_res; g_bcpop_res = s; }
    ReleaseSRWLockExclusive(&g_bcpop_res_lock);
    free(drop);
    PostMessageA(g_hwnd, WM_APP, 0, 0);   // reveille la boucle : le popup ramassera
    CloseThreadpoolWork(work);
}

// (thread d'interface) Ramasse le listage arrive, s'il est bien celui de la derniere demande.
static void bcpop_consume(void) {
    AcquireSRWLockExclusive(&g_bcpop_res_lock);
    BcpopScan *s = g_bcpop_res;
    g_bcpop_res = NULL;
    ReleaseSRWLockExclusive(&g_bcpop_res_lock);
    if (!s) return;
    if (s->gen == g_bcpop_gen) {
        g_bcpop_n = s->n;
        for (int i = 0; i < s->n; i++) {
            memcpy(g_bcpop_names[i], s->names[i], sizeof(g_bcpop_names[0]));
            g_bcpop_isdir[i] = s->isdir[i];
            g_bcpop_ord[i] = i;
        }
        qsort(g_bcpop_ord, (size_t)g_bcpop_n, sizeof(int), bcpop_cmp);
        g_bcpop_loading = 0;
        g_dirty = 1;
    }
    free(s);
}

// Liste `dir` dans g_bcpop_names (tri dossiers d'abord). N'ouvre PAS le popup : sert a
// l'ouverture ET a la COMPLETION du mode chemin (la partie dossier du champ change -> rescan).
// g_bcpop_dir est pose TOUT DE SUITE : le dessin ne relance donc pas la demande a chaque image,
// et la liste arrive des que le thread du pool a fini (bcpop_consume).
static void bcpop_scan(const char *dir) {
    g_bcpop_n = 0;
    snprintf(g_bcpop_dir, sizeof(g_bcpop_dir), "%s", dir);
    LONG gen = InterlockedIncrement(&g_bcpop_gen);   // tout listage encore en vol devient caduc
    g_bcpop_loading = 0;
    // Vue "Ce PC" : le dropdown liste les LECTEURS (pas de FindFirstFile sur un chemin virtuel).
    // g_bcpop_names recoit le CHEMIN ("C:\\") ; l'affichage le convertit en nom convivial.
    if (_stricmp(dir, THISPC_PATH) == 0) {
        int np; const Place *pl = places_list(&np);
        for (int i = 0; i < np && g_bcpop_n < BCPOP_MAX; i++) {
            if (!pl[i].is_drive || !pl[i].path[0]) continue;
            snprintf(g_bcpop_names[g_bcpop_n], sizeof(g_bcpop_names[0]), "%s", pl[i].path);
            g_bcpop_isdir[g_bcpop_n] = 1;
            g_bcpop_ord[g_bcpop_n] = g_bcpop_n;
            g_bcpop_n++;
        }
        return;
    }
    BcpopScan *s = (BcpopScan *)calloc(1, sizeof(BcpopScan));
    if (!s) return;
    s->gen = gen;
    snprintf(s->dir, sizeof(s->dir), "%s", dir);
    g_bcpop_loading = 1;
    pool_submit_interactive(bcpop_scan_work, s);   // on tape : la liste est attendue tout de suite
}

void bcpop_open_for(const char *dir, float ax, float ay) {
    bcpop_scan(dir);
    g_bcpop_ax = ax; g_bcpop_ay = ay;
    g_bcpop_open = 1; g_bcpop_path_mode = 0; g_bcpop_query[0] = 0; g_bcpop_ftags[0] = 0; ef_reset(&g_bcpop_ef);
    g_bcpop_sel = 0; g_bcpop_scroll = 0;
    g_dirty = 1;
}

// Mode CHEMIN (clic sur le segment ACTIF) : champ = chemin courant (tout selectionne),
// liste = contenu du dossier, boutons back/forward/up/close, pied d'aides clavier.
void bcpop_open_path(const char *dir, float ax, float ay) {
    size_t dl = strlen(dir);
    snprintf(g_bcpop_query, sizeof(g_bcpop_query), (dl && dir[dl - 1] == '\\') ? "%s" : "%s\\", dir);
    bcpop_scan(g_bcpop_query);   // g_bcpop_dir = forme AVEC '\' final (== partie dossier du champ)
    g_bcpop_ax = ax; g_bcpop_ay = ay;
    g_bcpop_open = 1; g_bcpop_path_mode = 1; g_bcpop_ftags[0] = 0;
    ef_select_all(&g_bcpop_ef, g_bcpop_query);
    g_bcpop_sel = -1; g_bcpop_scroll = 0;   // aucune ligne focalisee a l'ouverture
    g_dirty = 1;
}

int mouse_over_bcpop(void) {
    return g_bcpop_open && g_mouse_x >= g_bcpop_rx && g_mouse_x < g_bcpop_rx + g_bcpop_rw &&
           g_mouse_y >= g_bcpop_ry && g_mouse_y < g_bcpop_ry + g_bcpop_rh;
}

// Chemin complet de l'entree idx (mode "Ce PC" : le nom EST deja un chemin de lecteur).
void bcpop_entry_path(int idx, char *out, size_t cap) {
    if (g_bcpop_names[idx][0] && g_bcpop_names[idx][1] == ':') { snprintf(out, cap, "%s", g_bcpop_names[idx]); return; }
    size_t dl = strlen(g_bcpop_dir);
    snprintf(out, cap, (dl && g_bcpop_dir[dl - 1] == '\\') ? "%s%s" : "%s\\%s",
             g_bcpop_dir, g_bcpop_names[idx]);
}

void bcpop_activate(int idx) {   // idx = index BRUT dans g_bcpop_names
    char path[1300];
    bcpop_entry_path(idx, path, sizeof(path));
    if (g_bcpop_isdir[idx]) snprintf(g_nav_path, sizeof(g_nav_path), "%.1023s", path);
    else                    open_file_reported(path);
    g_bcpop_open = 0; g_dirty = 1;
}

// =============================== § Souris, clavier, frappe ================

const char *bcpop_dir(void)       { return g_bcpop_dir; }
int         bcpop_path_mode(void) { return g_bcpop_path_mode; }

// Ligne d'Aller a (liste sans '\') : en-tete = plier ; fichier = OUVRIR ; dossier = naviguer
// (Ctrl = dans un nouvel onglet).
static void bcpop_activate_grow(int row, int ctrl) {
    if (row < 0 || row >= g_bcpop_gn) return;
    GotoRow *gr = &g_bcpop_grows[row];
    if (gr->is_header) {
        goto_section_toggle(gr->sec);
    } else if (goto_is_file(gr->is_file, gr->path)) {   // fichier : OUVRIR (pas naviguer)
        open_file_reported(gr->path);
        g_bcpop_open = 0;
    } else {
        if (ctrl) snprintf(g_newtab_path, sizeof(g_newtab_path), "%s", gr->path);
        else      snprintf(g_nav_path,    sizeof(g_nav_path),    "%s", gr->path);
        g_bcpop_open = 0;
    }
}

int bcpop_wheel(int delta) {
    if (!mouse_over_bcpop()) return 0;
    scroll_wheel(&g_bcpop_sv, delta, g_bcpop_rowh * 2.0f);
    return 1;
}

// Appui DANS le popup (champ / croix / ligne). 0 = pas sur le popup.
int bcpop_click(int is_dbl, int ctrl) {
    if (!mouse_over_bcpop()) return 0;
    // Barre de defilement : la frame la traite (glisser, page vers le clic).
    if (scroll_bar_at(&g_bcpop_sv, &SCROLL_CARD, (float)g_mouse_x, (float)g_mouse_y)) {
        g_click = 1;
        return BCPOP_CLICK_SCROLL;
    }
    if ((float)g_mouse_y >= g_bcpop_fy0 && (float)g_mouse_y < g_bcpop_fy1) {   // champ
        if ((float)g_mouse_x >= g_bcpop_clrx0 && (float)g_mouse_x < g_bcpop_clrx1) {
            if (g_bcpop_path_mode) {   // cluster back / forward / up / close
                int bi = (int)(((float)g_mouse_x - g_bcpop_clrx0) / ((g_bcpop_clrx1 - g_bcpop_clrx0) * 0.25f));
                if (bi < 0) bi = 0;
                if (bi > 3) bi = 3;
                if      (bi == 0) g_nav_back = 1;
                else if (bi == 1) g_nav_forward = 1;
                else if (bi == 2) g_nav_up = 1;
                if (bi < 3) g_bcpop_open = 0;
                else g_click = 1;   // la croix s'arme et n'agit qu'au relachement (cf. dessin)
            } else if (g_bcpop_query[0]) { g_bcpop_query[0] = 0; ef_reset(&g_bcpop_ef); g_bcpop_sel = 0; }
            else g_bcpop_open = 0;
        } else {
            if (is_dbl) ef_click_word(&g_bcpop_ef, &g_menu_font, g_bcpop_query, (float)g_mouse_x - g_bcpop_textx);
            else        ef_click     (&g_bcpop_ef, &g_menu_font, g_bcpop_query, (float)g_mouse_x - g_bcpop_textx);
            return BCPOP_CLICK_FIELD;
        }
    } else if ((float)g_mouse_y >= g_bcpop_listy && g_bcpop_rowh > 0.0f &&
               (float)g_mouse_y < g_bcpop_listy + g_bcpop_listh) {             // ligne (PAS le pied)
        int row = (int)(((float)g_mouse_y - g_bcpop_listy + g_bcpop_scroll) / g_bcpop_rowh);
        if (g_bcpop_gmode) bcpop_activate_grow(row, ctrl);   // contenu Aller a
        else if (row >= 0 && row < g_bcpop_visn) bcpop_activate(g_bcpop_vis[row]);
    } else {
        // Reste du popup : le bandeau de filtres. Il connait sa propre mise en page, donc c'est
        // lui qui decide -- on lui passe le clic.
        g_click = 1;
        g_click_ctrl = ctrl;
    }
    return BCPOP_CLICK_DONE;
}

// Fin (ou abandon) du glissement de selection dans le champ. 1 = un glissement etait en cours.
int bcpop_field_drag_end(void) {
    if (!g_bcpop_ef.drag) return 0;
    g_bcpop_ef.drag = 0;
    return 1;
}

// Haut/Bas = liste ; Entree = activer ; Echap = fermer ; le reste = edition du champ. La frappe
// arrive par bcpop_char.
void bcpop_key(int vk, int bctrl, int bshift, HWND hwnd) {
    ef_clamp(&g_bcpop_ef, g_bcpop_query);
    switch (vk) {
        case VK_ESCAPE: g_bcpop_open = 0; break;
        case VK_UP:     if (g_bcpop_sel > (g_bcpop_path_mode ? -1 : 0)) g_bcpop_sel--; break;
        case VK_DOWN:   if (g_bcpop_sel < (g_bcpop_gmode ? g_bcpop_gn : g_bcpop_visn) - 1) g_bcpop_sel++; break;
        case VK_RETURN:
            if (g_bcpop_gmode) bcpop_activate_grow(g_bcpop_sel, bctrl);   // contenu Aller a
            else if (g_bcpop_path_mode && bctrl) {   // Ctrl+Entree : ouvrir dans le panneau (nouvel onglet)
                if (g_bcpop_sel >= 0 && g_bcpop_sel < g_bcpop_visn) {
                    int ei = g_bcpop_vis[g_bcpop_sel];
                    if (g_bcpop_isdir[ei]) {
                        char pth[1300]; bcpop_entry_path(ei, pth, sizeof(pth));
                        snprintf(g_newtab_path, sizeof(g_newtab_path), "%.1023s", pth);
                        g_bcpop_open = 0;
                    }
                } else if (g_bcpop_query[0]) {
                    snprintf(g_newtab_path, sizeof(g_newtab_path), "%s", g_bcpop_query);
                    g_bcpop_open = 0;
                }
            }
            else if (g_bcpop_sel >= 0 && g_bcpop_sel < g_bcpop_visn) bcpop_activate(g_bcpop_vis[g_bcpop_sel]);
            else if (g_bcpop_path_mode && g_bcpop_query[0]) {   // aucune ligne : utiliser le chemin tel que tape
                snprintf(g_nav_path, sizeof(g_nav_path), "%s", g_bcpop_query);
                g_bcpop_open = 0;
            }
            break;
        case VK_TAB:
            if (g_bcpop_gmode) {   // "deplier" : le champ DEVIENT le chemin de l'item selectionne
                if (g_bcpop_sel >= 0 && g_bcpop_sel < g_bcpop_gn) {
                    GotoRow *gr = &g_bcpop_grows[g_bcpop_sel];
                    if (!gr->is_header && !gr->is_thispc && !gr->is_file && gr->path[0]) {
                        size_t pl2 = strlen(gr->path);
                        snprintf(g_bcpop_query, sizeof(g_bcpop_query),
                                 (pl2 && gr->path[pl2 - 1] == '\\') ? "%s" : "%s\\", gr->path);
                        ef_end(&g_bcpop_ef, g_bcpop_query, 0); ef_collapse(&g_bcpop_ef);
                        g_bcpop_sel = 0; g_bcpop_scroll = 0;
                    }
                }
            }
            else if (g_bcpop_path_mode && g_bcpop_sel >= 0 && g_bcpop_sel < g_bcpop_visn) {
                int ei = g_bcpop_vis[g_bcpop_sel];
                if (g_bcpop_isdir[ei]) {   // "deplier" : le champ DEVIENT ce dossier (rescan au prochain draw)
                    char pth[1300]; bcpop_entry_path(ei, pth, sizeof(pth));
                    size_t pl2 = strlen(pth);
                    if (pl2 && pth[pl2 - 1] == '\\') pth[pl2 - 1] = 0;
                    snprintf(g_bcpop_query, sizeof(g_bcpop_query), "%.1020s\\", pth);
                    ef_end(&g_bcpop_ef, g_bcpop_query, 0); ef_collapse(&g_bcpop_ef);
                    g_bcpop_sel = 0; g_bcpop_scroll = 0;
                }
            }
            break;
        case VK_LEFT:   ef_left  (&g_bcpop_ef, g_bcpop_query, bctrl, bshift); break;
        case VK_RIGHT:  ef_right (&g_bcpop_ef, g_bcpop_query, bctrl, bshift); break;
        case VK_HOME:   ef_home  (&g_bcpop_ef, bshift); break;
        case VK_END:    ef_end   (&g_bcpop_ef, g_bcpop_query, bshift); break;
        case VK_DELETE: ef_delete(&g_bcpop_ef, g_bcpop_query); g_bcpop_sel = 0; break;
        case 'A':       if (bctrl) ef_select_all(&g_bcpop_ef, g_bcpop_query); break;
        case 'C': case 'X': case 'V':
            // Champ de CHEMIN -> on retire les guillemets d'un chemin colle.
            if (ef_clipboard_key(&g_bcpop_ef, g_bcpop_query, (int)sizeof(g_bcpop_query),
                                 (unsigned)vk, bctrl, 1, hwnd)) {
                g_bcpop_sel = 0; g_bcpop_scroll = 0;
            }
            break;
        default: break;
    }
}

// La frappe alimente le champ de filtre.
void bcpop_char(unsigned c) {
    if (c == '\b') {
        ef_backspace(&g_bcpop_ef, g_bcpop_query); g_bcpop_sel = 0; g_bcpop_scroll = 0;
    } else if (c == 27) {
        g_bcpop_open = 0;
    } else if (c >= 32 && c != 127 && (c < 0xD800 || c > 0xDFFF)) {
        ef_insert_cp(&g_bcpop_ef, g_bcpop_query, (int)sizeof(g_bcpop_query), c);
        g_bcpop_sel = 0; g_bcpop_scroll = 0;
    }
}

// =============================== § Dessin ==================================

// Dropdown du fil d'Ariane : champ de filtre + contenu du dossier. Bande PETITE police
// (g_small_arena), meme regle de comptage que les autres popups small (pas de count +=).
void draw_bcpop(const Theme *th, int w, int h) {
    if (!g_bcpop_open) return;
    bcpop_consume();   // un listage arrive du pool ?
    Font *f = &g_menu_font;
    float lh = f->line_height, dpi = g_dpi_scale;

    // Filtre (sous-chaine, insensible casse/accents comme le Go To). En mode CHEMIN, le champ
    // contient un chemin : la partie DOSSIER (jusqu'au dernier '\') choisit ce qu'on liste
    // (rescan quand elle change), le RESTE filtre les noms (completion).
    const char *flt = g_bcpop_query;
    int gmode = 0;
    if (g_bcpop_path_mode) {
        const char *bs = strrchr(g_bcpop_query, '\\');
        if (bs) {
            char dirpart[1024];
            size_t ddl = (size_t)(bs - g_bcpop_query) + 1;
            if (ddl >= sizeof(dirpart)) ddl = sizeof(dirpart) - 1;
            memcpy(dirpart, g_bcpop_query, ddl); dirpart[ddl] = 0;
            flt = bs + 1;
            if (_stricmp(dirpart, g_bcpop_dir) != 0) { bcpop_scan(dirpart); g_bcpop_sel = 0; g_bcpop_scroll = 0; }
        } else gmode = 1;   // pas de '\' : contenu facon Go To (sections si vide, RECHERCHE sinon)
    }
    int n = 0;
    if (gmode) {
        // Les lignes d'Aller a, construites sur NOTRE requete.
        n = goto_build(g_bcpop_grows, (int)(sizeof(g_bcpop_grows) / sizeof(g_bcpop_grows[0])),
                       g_bcpop_query, g_bcpop_ftags, NULL, 0);
        g_bcpop_visn = 0;
    } else {
        for (int k = 0; k < g_bcpop_n; k++) {
            int i = g_bcpop_ord[k];
            if (!flt[0] || goto_ci_contains(g_bcpop_names[i], flt))
                g_bcpop_vis[n++] = i;
        }
        g_bcpop_visn = n;
    }
    g_bcpop_gn = gmode ? n : 0;
    g_bcpop_gmode = gmode;
    if (g_bcpop_sel >= n) g_bcpop_sel = n > 0 ? n - 1 : 0;
    if (g_bcpop_sel < 0)  g_bcpop_sel = g_bcpop_path_mode ? -1 : 0;   // mode chemin : -1 = aucune ligne

    // Mode chemin (segment actif) : boite LARGE (~750px), champ plus haut, pied d'aides.
    float pw = (g_bcpop_path_mode ? 750.0f : 280.0f) * dpi;
    float fieldh = g_bcpop_path_mode ? 33.0f * dpi : lh + 14.0f * dpi;
    float footh = g_bcpop_path_mode ? lh + 14.0f * dpi : 0.0f;
    float rowh = UI_H_MENU_ROW * dpi, padv = UI_PAD_MENU_V * dpi;
    // Le bandeau de filtres ne s'affiche qu'en mode RECHERCHE (mode chemin, sans separateur dans
    // la frappe). Les deux autres modes n'ont nulle part ou l'ecrire : en completion de chemin le
    // champ contient un chemin, et y glisser "type:image" le romprait ; en mode filtre la liste
    // ne contient de toute facon que les dossiers voisins.
    float pillsh = (g_bcpop_path_mode && gmode) ? filter_pills_h() : 0.0f;
    int   maxvis = g_bcpop_path_mode ? 24 : 14;   // mode chemin : grande liste (~24 lignes)
    int   shown = n < maxvis ? n : maxvis;
    float listh = (n == 0 ? 1 : shown) * rowh;
    float busyh = 0.0f;   // le temoin d'indexation tient dans la bande sous le champ (2 px)
    float ph = padv + fieldh + 1.0f + pillsh + 4.0f * dpi + listh + busyh + padv + footh;
    float px = g_bcpop_ax - 6.0f * dpi, py = g_bcpop_ay;
    if (pw > (float)w - 8.0f) pw = (float)w - 8.0f;
    popup_place(&px, &py, pw, ph, (float)w, (float)h, -1.0f);
    g_bcpop_rx = px; g_bcpop_ry = py; g_bcpop_rw = pw; g_bcpop_rh = ph; g_bcpop_rowh = rowh; g_bcpop_listh = listh;

    // Defilement : garde la selection visible quand ELLE bouge -- pas a chaque frame
    // (sinon la molette serait annulee par ce recadrage).
    { static int s_prev_sel = -999;
      if (g_bcpop_sel != s_prev_sel) {
          if (g_bcpop_sel >= 0)
              g_bcpop_scroll = scroll_reveal(g_bcpop_scroll, listh, (float)g_bcpop_sel * rowh, rowh);
          s_prev_sel = g_bcpop_sel;
      } }

    push_card(&g_small_arena, th, &CARD_POPUP, px, py, pw, ph, th->menu_bg, 1.0f, 0, 0, (float)w, (float)h);

    // Champ A PLAT : loupe (mode filtre) OU icone du dossier courant (mode chemin) + texte/
    // curseur/selection ; a droite : croix (filtre) OU cluster back/forward/up|close (chemin).
    float fy = py + padv, fcy = fy + fieldh * 0.5f;
    float msz = 13.0f * dpi, mx = px + 12.0f * dpi;
    float qx;
    if (g_bcpop_path_mode && !gmode) {   // mode completion : icone du DOSSIER courant
        float du0, dv0, du1, dv1; icons_get_path_lazy(g_bcpop_dir, 1, &du0, &dv0, &du1, &dv1);   // chemin TAPE : jamais d'I/O ici
        float isz2 = 16.0f * dpi;
        if (du1 > du0) push_icon(&g_small_arena, mx, fcy - isz2 * 0.5f, isz2, du0, dv0, du1, dv1, px, py, pw, ph);
        qx = mx + isz2 + 8.0f * dpi;
    } else {
        push_search_icon(&g_small_arena, mx, fcy - msz * 0.5f, msz, th->text_faint, th->panel, px, py, pw, ph);
        qx = mx + msz + 8.0f * dpi;
    }
    g_bcpop_textx = qx; g_bcpop_fy0 = fy; g_bcpop_fy1 = fy + fieldh;
    if (g_bcpop_ef.drag) ef_drag_to(&g_bcpop_ef, f, g_bcpop_query, (float)g_mouse_x - qx);
    ef_clamp(&g_bcpop_ef, g_bcpop_query);
    float btnw = UI_W_BTN_CARD * dpi, clusterx = px + pw - 8.0f * dpi - 4.0f * btnw;
    float clrsz = 12.0f * dpi, clrx = px + pw - 14.0f * dpi - clrsz;
    if (g_bcpop_path_mode) { g_bcpop_clrx0 = clusterx; g_bcpop_clrx1 = clusterx + 4.0f * btnw; }
    else                   { g_bcpop_clrx0 = clrx - 6.0f; g_bcpop_clrx1 = clrx + clrsz + 6.0f; }
    int clrhov = mouse_over_bcpop() && (float)g_mouse_x >= g_bcpop_clrx0 && (float)g_mouse_x < g_bcpop_clrx1 &&
                 (float)g_mouse_y >= fy && (float)g_mouse_y < fy + fieldh;
    if (mouse_over_bcpop()) {
        g_hover_link = 0;
        g_hover_text = ((float)g_mouse_y >= fy && (float)g_mouse_y < fy + fieldh && !clrhov) ? 1 : 0;
    }
    ui_modal_field(px, fy, g_bcpop_clrx0 - px, fieldh);   // -> I-beam au survol (hors croix/boutons)
    if (g_bcpop_path_mode) {
        // Cluster back / forward / up | close (meme famille que le Go To). Les fleches et la
        // croix sont DESSINEES (draw_nav_arrow / draw_cross_icon), pas prises dans la police.
        for (int b = 0; b < 4; b++) {
            float bx2 = clusterx + (float)b * btnw;
            // Un bouton INDISPONIBLE ne repond a rien. L'etat se calcule donc AVANT le survol,
            // et le survol en depend : sinon la fleche grisee prenait un fond, son trait
            // foncait comme s'il etait cliquable, et le clic partait quand meme. Une commande
            // qui s'allume sous le curseur promet une action -- elle doit la tenir.
            int ben = (b == 0) ? (P->back_n > 0) : (b == 1) ? (P->fwd_n > 0) :
                      (b == 2) ? (!P->is_thispc && (int)strlen(P->dir) > 3) : 1;
            Color gc;
            int bst = button_frame(&g_small_arena, th, b == 3 ? &BTN_CARD_CLOSE : &BTN_CARD, bx2, fy, btnw, fieldh,
                                   ben ? 0 : BTN_DISABLED, 1.0f, px, py, pw, ph, NULL, &gc, 0);
            if (b == 3 && (bst & BTN_CLICKED)) { g_bcpop_open = 0; g_dirty = 1; }   // fleches : a l'appui (WM_LBUTTONDOWN)
            if (b == 3) draw_cross_icon(&g_small_arena, bx2 + btnw * 0.5f, fy + fieldh * 0.5f, gc, px, py, pw, ph);
            else        draw_nav_arrow (&g_small_arena, bx2 + btnw * 0.5f, fy + fieldh * 0.5f, b, gc, px, py, pw, ph);
        }
        Color vs = th->text_faint; vs.a = 0.40f;   // separateur vertical avant la croix
        push_rect(&g_small_arena, clusterx + 3.0f * btnw - 1.0f, fy + fieldh * 0.24f, 1.0f, fieldh * 0.52f, COL(vs), 0, px, py, pw, ph);
    } else {
        if (clrhov) {
            const float ha = 0.55f;
            Color clrbg = { th->panel.r * (1.0f - ha) + th->accent.r * ha, th->panel.g * (1.0f - ha) + th->accent.g * ha,
                            th->panel.b * (1.0f - ha) + th->accent.b * ha, 1.0f };
            push_rect(&g_small_arena, g_bcpop_clrx0, fcy - 12.0f * dpi, g_bcpop_clrx1 - g_bcpop_clrx0, 24.0f * dpi,
                      COL(clrbg), 8.0f * dpi, px, py, pw, ph);
        }
        font_emit_icon_sized(&g_small_arena, f, ICON_CANCEL, clrx, fcy - clrsz * 0.5f, clrsz, clrsz, clrsz, COL(th->text_faint), px, py, pw, ph);
    }
    // Texte (ou invite), selection et curseur -- toujours actif : on saisit dans ce champ. Il
    // s'arrete AVANT le cluster de boutons, ou avant la croix.
    {
        float ftw = (g_bcpop_path_mode ? clusterx - 6.0f * dpi : g_bcpop_clrx0) - qx;
        char ph2[192];   // traduite : jusqu'a ~90 octets en UTF-8 (hindi, thai), 64 la coupaient
        if (g_bcpop_path_mode)   // champ vide en mode chemin : invite du Go To
            snprintf(ph2, sizeof(ph2), "%s", tr(STR_GOTO_PLACEHOLDER));
        else
            snprintf(ph2, sizeof(ph2), tr(STR_FILTER_PLACEHOLDER), g_bcpop_n);
        field_text(&g_small_arena, f, th, &g_bcpop_ef, g_bcpop_query, ph2, qx, fy, ftw, fieldh,
                   FIELD_FOCUS, 1.0f, px, py, pw, ph, NULL);
    }
    { Color sep = th->text_faint; sep.a = 0.30f;
      push_rect(&g_small_arena, px + 1.0f, fy + fieldh, pw - 2.0f, 1.0f, COL(sep), 0, px, py, pw, ph); }

    if (pillsh > 0.0f) {
        int qch = 0;
        draw_filter_pills(th, g_bcpop_ftags, (int)sizeof(g_bcpop_ftags), px + 10.0f * dpi,
                          fy + fieldh + 1.0f, pw - 20.0f * dpi, 1.0f, g_click, g_click_ctrl, &qch);
        // La requete a change sous la liste deja construite pour CETTE image : on rembobine et on
        // laisse l'image suivante rebatir. Garder la selection n'aurait aucun sens -- elle
        // designerait une ligne d'un autre resultat.
        if (qch) {
            g_bcpop_sel = 0; g_bcpop_scroll = 0.0f;
            return;
        }
    }

    if (g_bcpop_path_mode) {   // pied : aides clavier (memes keycaps que le Go To)
        float footy0 = py + ph - footh;
        { Color sl = th->text_faint; sl.a = 0.22f;
          push_rect(&g_small_arena, px + 1.0f, footy0, pw - 2.0f, 1.0f, COL(sl), 0, px, py, pw, ph); }
        char k_cent[64]; snprintf(k_cent, sizeof(k_cent), "%s+%s", tr(STR_KEY_CTRL), tr(STR_KEY_ENTER));
        struct { int cap; const char *s; float gap; } toks[] = {
            { 1, tr(STR_KEY_UP), 5.0f * dpi }, { 1, tr(STR_KEY_DOWN), 8.0f * dpi }, { 0, tr(STR_K_NAV), 18.0f * dpi },
            { 1, tr(STR_KEY_ENTER), 8.0f * dpi }, { 0, tr(STR_K_USE), 18.0f * dpi },
            { 1, tr(STR_KEY_TAB), 8.0f * dpi }, { 0, tr(STR_K_EXPAND), 18.0f * dpi },
            { 1, k_cent, 8.0f * dpi }, { 0, tr(STR_K_NEWTAB), 18.0f * dpi },   // Ctrl+Entree : nouvel onglet
            { 1, tr(STR_KEY_ESC), 8.0f * dpi }, { 0, tr(STR_K_CLOSE), 0.0f },
        };
        int ntok = (int)(sizeof(toks) / sizeof(toks[0]));
        float capvpad = 12.0f * dpi, caph = lh + 4.0f * dpi;
        float total = 0.0f;
        for (int t = 0; t < ntok; t++) {
            float tw = font_text_width(f, toks[t].s);
            total += (toks[t].cap ? tw + capvpad : tw) + toks[t].gap;
        }
        float fx = px + (pw - total) * 0.5f; if (fx < px + 8.0f) fx = px + 8.0f;
        float capy = footy0 + (footh - caph) * 0.5f, tyk = footy0 + (footh - lh) * 0.5f;
        const float bf = 0.20f, ff = 0.05f;   // fond des keycaps plus clair
        Color kb = { th->panel.r*(1-bf)+th->text.r*bf, th->panel.g*(1-bf)+th->text.g*bf, th->panel.b*(1-bf)+th->text.b*bf, 1.0f };
        Color kf = { th->panel.r*(1-ff)+th->text.r*ff, th->panel.g*(1-ff)+th->text.g*ff, th->panel.b*(1-ff)+th->text.b*ff, 1.0f };
        for (int t = 0; t < ntok; t++) {
            float tw = font_text_width(f, toks[t].s);
            if (toks[t].cap) {
                float capw = tw + capvpad, rad = caph * 0.5f;
                push_rect_outlined(&g_small_arena, fx, capy, capw, caph, kb, kf, rad, px, py, pw, ph);
                font_emit_text(&g_small_arena, f, toks[t].s, fx + capvpad * 0.5f, tyk, COL(th->text_dim), px, py, pw, ph);
                fx += capw + toks[t].gap;
            } else {
                font_emit_text(&g_small_arena, f, toks[t].s, fx, tyk, COL(th->text_faint), px, py, pw, ph);
                fx += tw + toks[t].gap;
            }
        }
    }

    // Liste (dossiers d'abord) : icone + nom ; selection = bande accent + texte blanc.
    float y = fy + fieldh + 1.0f + pillsh + 4.0f * dpi; g_bcpop_listy = y;
    if (n == 0 && g_bcpop_loading && !gmode) {
        // Listage en vol (un NAS qui se reveille peut prendre des secondes) : on le montre au
        // lieu d'annoncer un dossier vide, et la fenetre reste vivante -- on peut continuer a
        // taper, la frappe suivante rend ce listage caduc.
        push_spinner(&g_small_arena, px + 22.0f * dpi, y + rowh * 0.5f, 6.0f * dpi, th->accent,
                     (unsigned)GetTickCount64(), px, py, pw, ph);
        g_dirty = 1;
        return;
    }
    if (n == 0) {
        font_emit_text(&g_small_arena, f, "\xE2\x80\x94", px + 14.0f * dpi, y + (rowh - lh) * 0.5f,   // tiret cadratin : aucun resultat
                       COL(th->text_faint), px, py, pw, ph);
        return;
    }
    // Zone defilante (cf. ui/scroll.h) : bornes, glisser et clic sur la barre.
    scroll_layout(&g_bcpop_sv, &SCROLL_CARD, &g_bcpop_scroll, px, y, pw, listh, (float)n * rowh);
    scroll_input(&g_bcpop_sv, &SCROLL_CARD);
    int first = (int)(g_bcpop_scroll / rowh);
    float ly0 = y, lyh = listh;
    y -= (g_bcpop_scroll - (float)first * rowh);
    float gutter = g_bcpop_sv.has_bar ? scroll_gutter(&SCROLL_CARD) : 0.0f;
    for (int r = first; r < first + shown + 1 && r < n; r++) {
        float rx = px + 4.0f * dpi, rw = pw - 8.0f * dpi - gutter;
        int hov = !scroll_is_dragging(&g_bcpop_sv) &&   // pas de survol pendant le glisser de la barre
                  mouse_over_bcpop() && g_mouse_x < (int)(rx + rw) &&        // s'arrete a la gouttiere
                  g_mouse_y >= (int)y && g_mouse_y < (int)(y + rowh) &&
                  (float)g_mouse_y >= ly0 && (float)g_mouse_y < ly0 + lyh;
        if (hov) g_bcpop_sel = r;
        int selrow = (r == g_bcpop_sel);

        if (gmode) {   // === ligne facon Go To : en-tete de section OU item "nom > chemin" ===
            GotoRow *gr = &g_bcpop_grows[r];
            float isz2 = 16.0f * dpi;
            menu_row(&g_small_arena, th, px, rw + 8.0f * dpi, y, rowh, selrow ? MENU_LIT : 0, 1.0f,
                     px, ly0, pw, lyh, NULL);
            if (gr->is_header) {
                int coll = goto_section_collapsed(gr->sec);
                Color hc = selrow ? (Color){ 1, 1, 1, 1 } : (hov ? th->text : th->text_dim);
                font_emit_icon_sized(&g_small_arena, f, gr->glyph, rx + 6.0f * dpi, y, isz2, rowh, isz2,
                                     COL(hc), px, ly0, pw, lyh);
                font_emit_text(&g_small_arena, f, gr->label, rx + 6.0f * dpi + isz2 + 8.0f * dpi,
                               y + (rowh - lh) * 0.5f, COL(hc), px, ly0, pw, lyh);
                font_emit_icon_sized(&g_small_arena, f, coll ? ICON_CHEVRON_RIGHT : ICON_CHEVRON_DOWN,
                                     rx + rw - 24.0f * dpi, y, 16.0f * dpi, rowh, 11.0f * dpi, COL(hc), px, ly0, pw, lyh);
                y += rowh;
                continue;
            }
            Color nb = selrow ? (Color){ 1, 1, 1, 1 } : th->text;
            Color pb = selrow ? (Color){ 1, 1, 1, 0.85f } : th->text_faint;
            // Lettres tapees en BLEU (bleu CLAIR sur une ligne selectionnee).
            Color nh = selrow ? theme_hover_fill(th) : th->accent;
            float gix = rx + 8.0f * dpi, giy = y + (rowh - isz2) * 0.5f;
            if (gr->is_thispc) {   // icone shell NATIVE de "Ce PC" (celle de l'Explorateur)
                float tu0, tv0, tu1, tv1; icons_get_thispc(&tu0, &tv0, &tu1, &tv1);
                if (tu1 > tu0) push_icon(&g_small_arena, gix, giy, isz2, tu0, tv0, tu1, tv1, px, ly0, pw, lyh);
            }
            else {
                float iu0 = gr->u0, iv0 = gr->v0, iu1 = gr->u1, iv1 = gr->v1;
                if (iu1 <= iu0 && gr->path[0])   // resultat d'index : icone cherchee a l'affichage seulement
                    icons_get_path_lazy(gr->path, goto_dir_hint(gr), &iu0, &iv0, &iu1, &iv1);
                if (iu1 > iu0) push_icon(&g_small_arena, gix, giy, isz2, iu0, iv0, iu1, iv1, px, ly0, pw, lyh);
            }
            float nx = gix + isz2 + 8.0f * dpi;
            float tty2 = y + (rowh - lh) * 0.5f;
            emit_text_hl(f, gr->label, nx, tty2, nb, nh, g_bcpop_query, px, ly0, pw, lyh);
            if (gr->path[0] && !path_is_virtual(gr->path)) {
                float nw = font_text_width(f, gr->label);
                float chx = nx + nw + 10.0f * dpi;
                font_emit_icon_sized(&g_small_arena, f, ICON_CHEVRON_RIGHT, chx, y, 14.0f * dpi, rowh, 11.0f * dpi,
                                     COL(pb), px, ly0, pw, lyh);
                emit_text_hl(f, gr->path, chx + 18.0f * dpi, tty2, pb, nh, g_bcpop_query,
                             chx + 18.0f * dpi, ly0, rx + rw - (chx + 18.0f * dpi), lyh);
            }
            y += rowh;
            continue;
        }

        int i = g_bcpop_vis[r];
        // Surlignage de menu commun ; sa largeur s'arrete a la gouttiere de la barre de defilement.
        Color nmc = menu_row(&g_small_arena, th, px, rw + 8.0f * dpi, y, rowh, selrow ? MENU_LIT : 0, 1.0f,
                             px, ly0, pw, lyh, NULL);   // (marqueur: barre de scroll ajoutee apres la boucle)
        char full[1300];
        size_t dl2 = strlen(g_bcpop_dir);
        snprintf(full, sizeof(full), (dl2 && g_bcpop_dir[dl2 - 1] == '\\') ? "%s%s" : "%s\\%s",
                 g_bcpop_dir, g_bcpop_names[i]);
        float isz = 16.0f * dpi, ix = rx + 8.0f * dpi, iy = y + (rowh - isz) * 0.5f;
        // Mode "Ce PC" : names = chemin lecteur -> icone de disque + nom convivial.
        const char *label = g_bcpop_names[i];   // (pas `shown` : c'est le nombre de lignes visibles)
        char dlbl[80];
        float u0, v0, u1, v1;
        if (label[0] && label[1] == ':' && places_drive_label(label, dlbl, sizeof(dlbl))) {
            label = dlbl;
            if (!places_drive_icon(g_bcpop_names[i], &u0, &v0, &u1, &v1))
                icons_get_path_lazy(g_bcpop_names[i], 1, &u0, &v0, &u1, &v1);
        } else {
            icons_get_path_lazy(full, g_bcpop_isdir[i], &u0, &v0, &u1, &v1);   // un .lnk vers un partage eteint bloquerait ici
        }
        if (u1 > u0) push_icon(&g_small_arena, ix, iy, isz, u0, v0, u1, v1, px, ly0, pw, lyh);
        font_emit_text(&g_small_arena, f, label, ix + isz + 8.0f * dpi,
                       y + (rowh - lh) * 0.5f, COL(nmc), px, ly0, pw, lyh);
        y += rowh;
    }

    // Barre de defilement dans SA gouttiere.
    scroll_draw(&g_small_arena, th, &SCROLL_CARD, &g_bcpop_sv, 1.0f, px, ly0, pw, lyh, NULL);
}
