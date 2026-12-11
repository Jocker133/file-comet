// app/options.c -- popup OPTIONS : la table des reglages (identite stable, libelles, genre de
// controle), la lecture et l'ecriture de leur etat, et le dessin. Le clavier est dans main.c.

#include <stdio.h>
#include <string.h>
#include <math.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "ui.h"           // push_rect, push_ring4
#include "appwin.h"       // cadence (g_fps_screen), arrondis de l'interface
#include "widgets.h"      // cartes, boutons, interrupteurs, pas-a-pas, curseurs
#include "field.h"        // champ de saisie dessine
#include "popup.h"        // animation d'ouverture
#include "dropdown.h"     // listes de valeurs
#include "palkit.h"       // outils communs des palettes
#include "menu.h"         // icones (ICON_M_*, glyphs.h)
#include "utf8.h"
#include "scroll.h"
#include "i18n.h"
#include "fuzzy.h"        // appariement flou de la recherche
#include "ui_state.h"     // souris, arenes, polices
#include "settings.h"     // settings_mark_dirty
// Ce que les reglages pilotent :
#include "grepop.h"       // taille maximale lue par la recherche de contenu
#include "places.h"       // emplacements (fichiers caches / systeme)
#include "startmenu.h"    // raccourci du menu Demarrer
#include "tfpop.h"        // filtre par type
#include "inspector.h"    // disposition de l'inspecteur
#include "sizes.h"        // calcul des tailles de dossiers
#include "gitstat.h"      // statut Git
#include "fileops.h"      // copies : boite de Windows, verification
#include "options.h"

// Plafond d'images par seconde (g_fps_cap, 0 = AUTO : suivre la dalle qui porte la fenetre) et
// vsync (g_vsync_on) : reglages persistes, mais definis par le kit (ui/appwin.c), qui les
// applique.
static const int g_fps_steps[] = { 0, 30, 60, 75, 90, 120, 144, 165, 240 };   // 0 en tete = Auto
#define FPS_STEPS_N ((int)(sizeof(g_fps_steps) / sizeof(g_fps_steps[0])))

// Familles de polices installees : listees UNE FOIS a la premiere ouverture du selecteur
// (l'enumeration DirectWrite coute une fabrique + un parcours, inutile a chaque frame).
#define OPT_FONTS_MAX 512

// =============================== § Table des reglages =====================

// Reglages persistants de l'app, gabarit : titre + description a gauche, controle a droite.
// kind : 0 = interrupteur, 1 = valeur (pilule + chevron), 2 = pas-a-pas (- n +).
//   wired = 1 : reglage REELLEMENT branche (etat lu/ecrit) ; le libelle vient de tr(title).
//   wired = 0 : AFFICHAGE seul (le controle montre une valeur par defaut figee, non branchee) ;
//               le libelle vient de le/lf. pv = valeur montree (pilule), nv = valeur (pas-a-pas),
//               def_on = position de l'interrupteur. Le branchement viendra plus tard.
// IDENTITE d'un reglage : un id STABLE, jamais sa position dans le tableau. Reordonner
// l'affichage, inserer ou retirer une ligne ne doit rien recabler -- l'activation et la
// lecture d'etat passent toutes par cet id. (Meme lecon que `cmd_bind_id` pour les
// raccourcis : les indices de table sont une identite fragile.) A l'ajout d'un reglage :
// une entree ici + une entree dans g_optrows + un case dans opt_activate/opt_toggle_state.
enum {
    OPT_THEME = 0, OPT_LANG, OPT_ANIM, OPT_FONTSIZE, OPT_VSYNC, OPT_FPSCAP, OPT_RECENTS, OPT_THUMBS,
    OPT_ATTACH,
    // --- pas encore branches (affichage seul) ---
    OPT_FONT, OPT_SPACING, OPT_ROUNDCORNERS, OPT_SYSSCHEME, OPT_SCHEME_LIGHT, OPT_SCHEME_DARK,
    OPT_ALTROWS, OPT_INACTIVE_OPACITY, OPT_SHOW_EXT, OPT_LONGPATHS, OPT_COMPACT_PATHS,
    OPT_BREADCRUMBS, OPT_HIDDEN_FILES, OPT_SYSTEM_FILES, OPT_SORT_RECENTS, OPT_CALC_SIZES,
    OPT_CALC_SSD, OPT_CALC_HDD, OPT_CALC_NET, OPT_TOOLTIPS, OPT_CHECKBOXES, OPT_SINGLECLICK,
    OPT_SINGLECLICK_DIRS, OPT_HOVER_SELECT, OPT_HOVER_UNDERLINE, OPT_DBLCLICK_PARENT,
    OPT_OVERSCROLL, OPT_REVERSE_SCROLL, OPT_CHARKEY, OPT_INSPECTOR_LAYOUT, OPT_STARTUP,
    OPT_NEWTAB, OPT_VIDEO_AUTOPLAY, OPT_GIT_STATUS, OPT_CLEARTYPE, OPT_GREP_MAXSIZE, OPT_SBT_FOLLOW,
    OPT_STARTMENU, OPT_SHELLCOPY, OPT_COPYVERIFY, OPT_RECENTS_SHOW, OPT_RECENTS_N, OPT_ALT_STRENGTH
};

typedef struct {
    int         id;            // identifiant STABLE (enum OPT_*) -- l'identite du reglage
    StrId       title;         // libelle traduit
    StrId       desc;          // description traduite
    StrId       kw;            // mots-cles caches de la recherche (traduits, separes par des virgules)
    int         kind;          // 0 interrupteur, 1 valeur, 2 pas-a-pas, 3 curseur a glisser
    int         wired;         // 1 = branche, 0 = affichage seul
    const char *pv;            // kind 1 (affichage seul) : valeur montree
    int         def_on;        // kind 0 (affichage seul) : position de l'interrupteur
    const char *nv;            // kind 2 (affichage seul) : valeur montree
    int         dis;           // 1 = ligne INACTIVE : grisee, insensible au clic, avec une
                               //     infobulle au survol qui dit POURQUOI (cf. opt_note). Lire
                               //     par opt_row_dis : une ligne peut l'etre selon le contexte.
} OptRow;

#define OPT_N ((int)(sizeof(g_optrows) / sizeof(g_optrows[0])))

#define OPT_TIP_DELAY_MS 740.0

// Interrupteur "chemins longs" de Windows (cf. g_longpaths). Lisible par tout le monde ;
// l'ecriture echoue sans droits administrateur.
#define LONGPATHS_KEY L"SYSTEM\\CurrentControlSet\\Control\\FileSystem"

#define OPT_ENUM_N 3

// Libelle de la valeur i de la liste deroulante. `ud` : la source (0 langues, 1 themes,
// 2 polices, 3 choix fixes du reglage `id`).
typedef struct { int src, id; } OptDropSrc;
// Hauteur de la carte des Options quand le filtre change le nombre de lignes : elle GLISSE vers
// la nouvelle (le haut reste en place, le bas monte ou descend), lissage exponentiel. Mesure :
// la moitie du chemin restant toutes les ~18 ms, fini en 130-180 ms. Le contenu, lui, change
// d'un coup : c'est la carte qui devoile ou cache les lignes.
#define OPT_H_SPEED 38.0f

// Champs des palettes (Aller a, Commandes, Options) : les fleches y pilotent la LISTE, pas le
// curseur, qui reste donc en fin de saisie. Leur EditField ne sert qu'au dessin (field_text), et
// garde le decalage d'une saisie plus longue que le champ.
// =============================== § Etat ====================================

static EditField g_opt_fld;    // le champ (dessin seulement, cf. palette_field)
int   g_opt_open = 0;
static int   g_opt_sel = 0;
static float g_opt_open_t = 0.0f;
static float g_opt_rx, g_opt_ry, g_opt_rw, g_opt_rh;
static int   g_opt_drop = -1;              // ligne dont le DROPDOWN est ouvert (-1 = aucun)
static int   g_opt_slide = -1;             // ligne des Options dont le curseur est saisi (-1 = aucune)
static float g_opt_dropx, g_opt_dropy, g_opt_dropw, g_opt_droph;   // pilule du dropdown ouvert
static DropList g_opt_dl;                  // sa liste de valeurs (cf. ui/dropdown.h)

// Filtre du popup Options. La liste passe 39 lignes : sans filtre, trouver un reglage demande
// de la parcourir entiere. Meme geste que dans "Aller a" et la palette : on tape, ca reduit.
static char  g_opt_search[96] = "";
static int   g_opt_vis[96];                // lignes retenues (indices dans g_optrows)

static int   g_opt_vn = 0;                 // combien -- g_opt_sel indexe CETTE liste, pas la table
static int   g_opt_dense = 0;              // 1 = compact : la description est masquee
static float g_opt_scroll = 0.0f;          // defilement vertical de la liste d'options (longue)
static ScrollView g_opt_sv;                 // sa barre (cf. ui/scroll.h)

static int   g_opt_scroll_to_sel = 0;      // 1 = recaler le defilement sur la ligne selectionnee (nav clavier)
static float g_opt_rows_y0, g_opt_rows_vh; // fenetre visible des lignes (calculee au rendu, lue par la molette)

static char  g_opt_fonts[OPT_FONTS_MAX][FONT_FAMILY_MAX];
static int   g_opt_fonts_n = -1;          // -1 = pas encore enumere
// Lignes visibles d'une page de liste (palette, Aller a, Options) : posees au dessin, lues par
// Page precedente / Page suivante, qui sautent d'autant.
static int   g_opt_page = 8;

static const OptRow g_optrows[] = {
    // --- Nos reglages, reellement branches (a garder) ---
    { OPT_THEME, STR_OPT_THEME, STR_OPTD_THEME, STR_OPTK_THEME, 1, 1, 0, 0, 0 },
    { OPT_LANG, STR_OPT_LANG, STR_OPTD_LANG, STR_OPTK_LANG, 1, 1, 0, 0, 0 },
    { OPT_ANIM, STR_OPT_ANIM, STR_OPTD_ANIM, STR_OPTK_ANIM, 0, 1, 0, 0, 0 },
    { OPT_FONTSIZE, STR_OPT_FONTSIZE, STR_OPTD_FONTSIZE, STR_OPTK_FONTSIZE, 2, 1, 0, 0, 0 },
    { OPT_VSYNC, STR_OPT_VSYNC, STR_OPTD_VSYNC, STR_OPTK_VSYNC, 0, 1, 0, 0, 0 },
    { OPT_FPSCAP, STR_OPT_FPSCAP, STR_OPTD_FPSCAP, STR_OPTK_FPSCAP, 2, 1, 0, 0, 0 },
    { OPT_RECENTS, STR_OPT_RECENTS, STR_OPTD_RECENTS, STR_OPTK_RECENTS, 0, 1, 0, 0, 0 },
    { OPT_RECENTS_SHOW, STR_OPT_RECENTS_SHOW, STR_OPTD_RECENTS_SHOW, STR_OPTK_RECENTS_SHOW, 0, 1, 0, 0, 0 },
    { OPT_RECENTS_N, STR_OPT_RECENTS_N, STR_OPTD_RECENTS_N, STR_OPTK_RECENTS_N, 2, 1, 0, 0, 0 },
    { OPT_THUMBS, STR_OPT_THUMBS, STR_OPTD_THUMBS, STR_OPTK_THUMBS, 0, 1, 0, 0, 0 },
    { OPT_ATTACH, STR_OPT_ATTACH, STR_OPTD_ATTACH, STR_OPTK_ATTACH, 0, 1, 0, 0, 0 },

    // --- Apparence & polices (affichage seul pour l'instant) ---
    { OPT_FONT, STR_OPTL_FONT, STR_OPTD_FONT, STR_OPTK_FONT, 1, 1, "Segoe UI", 0, 0 },
    { OPT_CLEARTYPE, STR_OPTL_CLEARTYPE, STR_OPTD_CLEARTYPE, STR_OPTK_CLEARTYPE, 0, 1, 0, 0, 0 },
    // Pas de police/taille propres a l'inspecteur : "Taille de police" ci-dessus agrandit DEJA
    // son texte (g_font_delta s'applique aux deux polices, et l'inspecteur dessine en
    // g_menu_font) -- l'accessibilite est donc couverte. Une police dediee voudrait dire une
    // 3e taille, donc un 3e atlas de glyphes, donc une PASSE DE RENDU de plus. Si on veut un
    // jour agrandir le contenu sans grossir l'interface, ce sera un zoom Ctrl+molette dans
    // l'inspecteur, pas une ligne d'options.
    { OPT_SPACING, STR_OPTL_SPACING, STR_OPTD_SPACING, STR_OPTK_SPACING, 3, 1, 0, 0, "4" },
    { OPT_ROUNDCORNERS, STR_OPTL_ROUNDCORNERS, STR_OPTD_ROUNDCORNERS, STR_OPTK_ROUNDCORNERS, 0, 1, 0, 1, 0 },
    { OPT_SYSSCHEME, STR_OPTL_SYSSCHEME, STR_OPTD_SYSSCHEME, STR_OPTK_SYSSCHEME, 0, 1, 0, 0, 0 },
    { OPT_SCHEME_LIGHT, STR_OPTL_SCHEME_LIGHT, STR_OPTD_SCHEME_LIGHT, STR_OPTK_SCHEME_LIGHT, 1, 1, "Clair", 0, 0 },
    { OPT_SCHEME_DARK, STR_OPTL_SCHEME_DARK, STR_OPTD_SCHEME_DARK, STR_OPTK_SCHEME_DARK, 1, 1, "Umbra", 0, 0 },
    { OPT_ALTROWS, STR_OPTL_ALTROWS, STR_OPTD_ALTROWS, STR_OPTK_ALTROWS, 0, 1, 0, 0, 0 },
    { OPT_ALT_STRENGTH, STR_OPTL_ALT_STRENGTH, STR_OPTD_ALT_STRENGTH, STR_OPTK_ALT_STRENGTH, 3, 1, 0, 0, "100%" },
    { OPT_INACTIVE_OPACITY, STR_OPTL_INACTIVE_OPACITY, STR_OPTD_INACTIVE_OPACITY, STR_OPTK_INACTIVE_OPACITY, 3, 1, 0, 0, "60%" },

    // --- Affichage des fichiers & chemins ---
    { OPT_SHOW_EXT, STR_OPTL_SHOW_EXT, STR_OPTD_SHOW_EXT, STR_OPTK_SHOW_EXT, 0, 1, 0, 1, 0 },
    // Interrupteur de WINDOWS (cf. g_longpaths) : inactive tant que l'app n'est pas lancee en
    // administrateur (cf. opt_row_dis), la note dit alors comment l'activer.
    { OPT_LONGPATHS, STR_OPTL_LONGPATHS, STR_OPTD_LONGPATHS, STR_OPTK_LONGPATHS, 0, 1, 0, 0, 0 },
    { OPT_COMPACT_PATHS, STR_OPTL_COMPACT_PATHS, STR_OPTD_COMPACT_PATHS, STR_OPTK_COMPACT_PATHS, 0, 1, 0, 0, 0 },
    { OPT_BREADCRUMBS, STR_OPTL_BREADCRUMBS, STR_OPTD_BREADCRUMBS, STR_OPTK_BREADCRUMBS, 0, 1, 0, 1, 0 },
    { OPT_HIDDEN_FILES, STR_OPTL_HIDDEN_FILES, STR_OPTD_HIDDEN_FILES, STR_OPTK_HIDDEN_FILES, 0, 1, 0, 0, 0 },
    { OPT_SYSTEM_FILES, STR_OPTL_SYSTEM_FILES, STR_OPTD_SYSTEM_FILES, STR_OPTK_SYSTEM_FILES, 0, 1, 0, 0, 0 },
    { OPT_GIT_STATUS, STR_OPTL_GIT_STATUS, STR_OPTD_GIT_STATUS, STR_OPTK_GIT_STATUS, 0, 1, 0, 0, 0 },

    // --- Récents ---
    { OPT_SBT_FOLLOW, STR_OPTL_SBT_FOLLOW, STR_OPTD_SBT_FOLLOW, STR_OPTK_SBT_FOLLOW, 0, 1, 0, 0, 0 },

    // --- Taille des dossiers ---
    { OPT_CALC_SIZES, STR_OPTL_CALC_SIZES, STR_OPTD_CALC_SIZES, STR_OPTK_CALC_SIZES, 0, 1, 0, 1, 0 },
    { OPT_CALC_SSD, STR_OPTL_CALC_SSD, STR_OPTD_CALC_SSD, STR_OPTK_CALC_SSD, 0, 1, 0, 1, 0 },
    { OPT_CALC_HDD, STR_OPTL_CALC_HDD, STR_OPTD_CALC_HDD, STR_OPTK_CALC_HDD, 0, 1, 0, 0, 0 },
    { OPT_CALC_NET, STR_OPTL_CALC_NET, STR_OPTD_CALC_NET, STR_OPTK_CALC_NET, 0, 1, 0, 0, 0 },

    // --- Recherche dans le contenu ---
    { OPT_GREP_MAXSIZE, STR_OPT_GREP_MAXSIZE, STR_OPTD_GREP_MAXSIZE, STR_OPTK_GREP_MAXSIZE, 2, 1, 0, 0, 0 },

    // --- Copies ---
    { OPT_COPYVERIFY, STR_OPT_VERIFY, STR_OPTD_VERIFY, STR_OPTK_VERIFY, 0, 1, 0, 0, 0 },
    { OPT_SHELLCOPY, STR_OPT_SHELLCOPY, STR_OPTD_SHELLCOPY, STR_OPTK_SHELLCOPY, 0, 1, 0, 0, 0 },

    // --- Interaction ---
    { OPT_TOOLTIPS, STR_OPTL_TOOLTIPS, STR_OPTD_TOOLTIPS, STR_OPTK_TOOLTIPS, 0, 1, 0, 1, 0 },
    { OPT_CHECKBOXES, STR_OPTL_CHECKBOXES, STR_OPTD_CHECKBOXES, STR_OPTK_CHECKBOXES, 0, 1, 0, 1, 0 },
    { OPT_SINGLECLICK, STR_OPTL_SINGLECLICK, STR_OPTD_SINGLECLICK, STR_OPTK_SINGLECLICK, 0, 1, 0, 0, 0 },
    { OPT_SINGLECLICK_DIRS, STR_OPTL_SINGLECLICK_DIRS, STR_OPTD_SINGLECLICK_DIRS, STR_OPTK_SINGLECLICK_DIRS, 0, 1, 0, 0, 0 },
    { OPT_HOVER_SELECT, STR_OPTL_HOVER_SELECT, STR_OPTD_HOVER_SELECT, STR_OPTK_HOVER_SELECT, 0, 1, 0, 0, 0 },
    { OPT_HOVER_UNDERLINE, STR_OPTL_HOVER_UNDERLINE, STR_OPTD_HOVER_UNDERLINE, STR_OPTK_HOVER_UNDERLINE, 0, 1, 0, 0, 0 },
    { OPT_DBLCLICK_PARENT, STR_OPTL_DBLCLICK_PARENT, STR_OPTD_DBLCLICK_PARENT, STR_OPTK_DBLCLICK_PARENT, 0, 1, 0, 0, 0 },
    { OPT_OVERSCROLL, STR_OPTL_OVERSCROLL, STR_OPTD_OVERSCROLL, STR_OPTK_OVERSCROLL, 0, 1, 0, 0, 0 },
    { OPT_REVERSE_SCROLL, STR_OPTL_REVERSE_SCROLL, STR_OPTD_REVERSE_SCROLL, STR_OPTK_REVERSE_SCROLL, 0, 1, 0, 0, 0 },
    { OPT_CHARKEY, STR_OPTL_CHARKEY, STR_OPTD_CHARKEY, STR_OPTK_CHARKEY, 1, 1, "Send To Filter", 0, 0 },

    // --- Démarrage, disposition, moteur graphique ---
    { OPT_INSPECTOR_LAYOUT, STR_OPTL_INSPECTOR_LAYOUT, STR_OPTD_INSPECTOR_LAYOUT, STR_OPTK_INSPECTOR_LAYOUT, 1, 1, "Auto", 0, 0 },
    { OPT_VIDEO_AUTOPLAY, STR_OPTL_VIDEO_AUTOPLAY, STR_OPTD_VIDEO_AUTOPLAY, STR_OPTK_VIDEO_AUTOPLAY, 0, 1, 0, 0, 0 },
    { OPT_STARTMENU, STR_OPT_STARTMENU, STR_OPTD_STARTMENU, STR_OPTK_STARTMENU, 0, 1, 0, 0, 0 },
    { OPT_STARTUP, STR_OPTL_STARTUP, STR_OPTD_STARTUP, STR_OPTK_STARTUP, 1, 1, "Last Session", 0, 0 },
    { OPT_NEWTAB, STR_OPTL_NEWTAB, STR_OPTD_NEWTAB, STR_OPTK_NEWTAB, 1, 1, "Home", 0, 0 },
    // Pas de reglage "moteur graphique" : le backend GPU est un choix de PLATEFORME fixe a la
    // compilation (Direct3D 11 sous Windows, OpenGL pour le portage Linux), pas une option
    // utilisateur -- un seul backend est lie dans le binaire, il n'y aurait rien a basculer.

};

// Ligne INACTIVE (grisee, sans effet au clic ni au clavier) : fixe dans la table, ou selon le
// contexte -- "chemins longs" ne s'ecrit qu'en administrateur.
static int opt_row_dis(const OptRow *r) {
    if (r->id == OPT_LONGPATHS) return !g_elevated;
    if (r->id == OPT_ALT_STRENGTH) return !g_alt_rows;   // sans zebrage, rien a renforcer
    return r->dis;
}

static float g_opt_sw_t[OPT_N];   // position animee de chaque interrupteur (cf. toggle_switch)

static float g_opt_sw_g[OPT_N];   // grossissement de son pouce sous la souris
static float g_opt_st_a[OPT_N][4];   // pas-a-pas : survol et appui de chaque bouton (cf. stepper_box)

static float g_opt_sl_a[OPT_N][2];   // curseurs : position affichee et bulle (cf. slider_box)

static int   g_opt_def[OPT_N];       // valeur PAR DEFAUT de chaque reglage (cf. opt_capture_defaults)

// Infobulle des Options (note d'une ligne ou fleche "par defaut") : ce qu'elle designe, depuis
// quand la souris y est, et son fondu.
static int    g_opt_tip_key = -1;
static double g_opt_tip_t0  = 0.0;
static float  g_opt_tip_a   = 0.0f;

int mouse_over_opt(void) {
    return g_opt_open && g_mouse_x >= g_opt_rx && g_mouse_x < g_opt_rx + g_opt_rw &&
           g_mouse_y >= g_opt_ry && g_mouse_y < g_opt_ry + g_opt_rh;
}

int longpaths_read(void) {
    DWORD v = 0, sz = sizeof(v);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, LONGPATHS_KEY, L"LongPathsEnabled", RRF_RT_REG_DWORD,
                     NULL, &v, &sz) != ERROR_SUCCESS) return 0;
    return v != 0;
}

static void longpaths_write(int on) {
    DWORD v = on ? 1 : 0;
    LSTATUS st = RegSetKeyValueW(HKEY_LOCAL_MACHINE, LONGPATHS_KEY, L"LongPathsEnabled", REG_DWORD,
                                 &v, sizeof(v));
    LOG("chemins longs: ecriture %d -> %s (%ld)", on, st == ERROR_SUCCESS ? "ok" : "ECHEC", (long)st);
}

int process_elevated(void) {
    HANDLE tok;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return 0;
    TOKEN_ELEVATION e = { 0 };
    DWORD n = 0;
    int r = GetTokenInformation(tok, TokenElevation, &e, sizeof(e), &n) && e.TokenIsElevated;
    CloseHandle(tok);
    return r;
}

// =============================== § Lecture et ecriture des reglages ========

// Etat AFFICHE d'un interrupteur, par id (lignes branchees seulement). Les lignes en
// affichage seul n'arrivent jamais ici : le rendu retombe sur leur position par defaut.
static int opt_toggle_state(int id) {
    switch (id) {
        case OPT_ANIM:    return g_anim_enabled;
        case OPT_VSYNC:   return g_vsync_on;
        case OPT_RECENTS: return g_recents_track;
        case OPT_RECENTS_SHOW: return g_recents_show;
        case OPT_THUMBS:  return g_thumbs_on;
        case OPT_ATTACH:  return g_attach_existing;
        case OPT_REVERSE_SCROLL:   return g_reverse_scroll;
        case OPT_ALTROWS:          return g_alt_rows;
        case OPT_HOVER_UNDERLINE:  return g_hover_underline;
        case OPT_OVERSCROLL:       return g_overscroll;
        case OPT_DBLCLICK_PARENT:  return g_dblclick_parent;
        case OPT_VIDEO_AUTOPLAY:   return g_video_autoplay;
        case OPT_GIT_STATUS:       return g_git_status;
        case OPT_CHECKBOXES:       return g_show_checkboxes;
        case OPT_TOOLTIPS:         return g_show_tooltips;
        case OPT_SHOW_EXT:         return g_show_ext;
        case OPT_HIDDEN_FILES:     return g_show_hidden;
        case OPT_SYSTEM_FILES:     return g_show_system;
        case OPT_ROUNDCORNERS:     return g_round_corners;
        case OPT_CALC_SIZES:       return g_calc_sizes;
        case OPT_CALC_SSD:         return g_calc_ssd;
        case OPT_CALC_HDD:         return g_calc_hdd;
        case OPT_CALC_NET:         return g_calc_net;
        case OPT_SINGLECLICK:      return g_single_click;
        case OPT_SINGLECLICK_DIRS: return g_single_click_dirs;
        case OPT_HOVER_SELECT:     return g_hover_select;
        case OPT_BREADCRUMBS:      return g_breadcrumbs;
        case OPT_SYSSCHEME:        return g_sys_scheme;
        case OPT_COMPACT_PATHS:    return g_compact_paths;
        case OPT_SBT_FOLLOW:       return g_sb_follow;
        case OPT_CLEARTYPE:        return g_cleartype;
        case OPT_STARTMENU:        return g_startmenu;
        case OPT_LONGPATHS:        return g_longpaths;
        case OPT_SHELLCOPY:        return g_shell_copy;
        case OPT_COPYVERIFY:       return g_copy_verify;
    }
    return 0;
}

// Reglages a CHOIX FIXE (trois valeurs nommees) : la variable, le libelle de chaque valeur,
// l'affectation. La pilule montre la valeur courante, le clic ouvre la liste des choix, et
// Gauche/Droite les font defiler. L'ordre des libelles est celui des valeurs.
static int *opt_enum_var(int id) {
    switch (id) {
        case OPT_STARTUP:          return &g_startup;
        case OPT_CHARKEY:          return &g_charkey;
        case OPT_NEWTAB:           return &g_newtab_show;
        case OPT_INSPECTOR_LAYOUT: return &g_inspector_layout;
    }
    return NULL;
}

static const char *opt_enum_label(int id, int v) {
    static const StrId startup[OPT_ENUM_N] = { STR_OPTV_LAST_SESSION, STR_OPTV_HOME, STR_OPTV_THISPC };
    static const StrId charkey[OPT_ENUM_N] = { STR_OPTV_FILTER, STR_OPTV_TYPEAHEAD, STR_OPTV_HOTKEY };
    static const StrId newtab[OPT_ENUM_N]  = { STR_OPTV_CURRENT, STR_OPTV_HOME, STR_OPTV_THISPC };
    static const StrId insp[OPT_ENUM_N]    = { STR_OPTV_AUTO, STR_OPTV_RIGHT, STR_OPTV_BOTTOM };
    if (v < 0 || v >= OPT_ENUM_N) v = 0;
    switch (id) {
        case OPT_STARTUP:          return tr(startup[v]);
        case OPT_CHARKEY:          return tr(charkey[v]);
        case OPT_NEWTAB:           return tr(newtab[v]);
        case OPT_INSPECTOR_LAYOUT: return tr(insp[v]);
    }
    return "";
}

static void opt_enum_set(int id, int v) {
    int *p = opt_enum_var(id);
    if (!p || v < 0 || v >= OPT_ENUM_N || *p == v) return;
    *p = v;
    if (id == OPT_CHARKEY) g_ta_buf[0] = 0;                       // changer de mode annule une frappe en cours
    if (id == OPT_INSPECTOR_LAYOUT) inspector_set_layout(v);
    settings_mark_dirty();
    g_dirty = 1;
}

// Ce reglage a-t-il une LISTE deroulante ? Les autres pilules cyclent au clic. Ce predicat
// et le rendu du dropdown doivent lister EXACTEMENT les memes ids : ouvrir un dropdown que
// personne ne dessine fige le popup (plus aucune ligne survolable, et rien a cliquer pour en
// sortir puisque c'est le bloc de rendu qui referme).
static int opt_has_dropdown(int id) {
    return id == OPT_THEME || id == OPT_LANG || id == OPT_FONT ||
           id == OPT_SCHEME_LIGHT || id == OPT_SCHEME_DARK || opt_enum_var(id) != NULL;
}

// Valeur AFFICHEE d'un pas-a-pas, par id (lignes branchees seulement). Chaque reglage a son
// unite : px de police, px d'espacement, pourcentage... d'ou le formatage par id.
static void opt_stepper_value(int id, char *out, int cap) {
    switch (id) {
        case OPT_FONTSIZE:         snprintf(out, (size_t)cap, "%d", FONT_MAIN_PX + g_font_delta); return;
        case OPT_SPACING:          snprintf(out, (size_t)cap, "%d", g_row_spacing);               return;
        case OPT_INACTIVE_OPACITY: snprintf(out, (size_t)cap, "%d%%", g_inactive_opacity);        return;
        case OPT_ALT_STRENGTH:     snprintf(out, (size_t)cap, "%d%%", g_alt_strength);            return;
        case OPT_GREP_MAXSIZE:     files_format_size((unsigned long long)g_grepop_max_mb << 20, out, cap); return;
        case OPT_RECENTS_N:        snprintf(out, (size_t)cap, "%d", g_recents_shown);              return;
        case OPT_FPSCAP:
            // En Auto on montre AUSSI la valeur retenue : sans elle le reglage ne dirait pas ce
            // qu'il fait, et sur un ecran 60 Hz on croirait le plafond debride.
            if (g_fps_cap <= 0) snprintf(out, (size_t)cap, "Auto (%d)", g_fps_screen);
            else                snprintf(out, (size_t)cap, "%d", g_fps_cap);
            return;
    }
    if (cap > 0) out[0] = 0;
}

// Valeur AFFICHEE d'une pilule, par id (lignes branchees seulement).
static const char *opt_pill_value(int id, const Theme *th) {
    if (opt_enum_var(id)) return opt_enum_label(id, *opt_enum_var(id));
    switch (id) {
        case OPT_THEME: (void)th; return g_themes[g_theme_idx].name;   // le CHOIX, pas la palette web qui le remplace
        case OPT_LANG:  return i18n_lang_name(i18n_get_lang());
        case OPT_FONT:  return g_font_name[0] ? g_font_name : "Segoe UI";
        case OPT_SCHEME_LIGHT:
            return g_themes[(g_scheme_light >= 0 && g_scheme_light < g_theme_count) ? g_scheme_light : 0].name;
        case OPT_SCHEME_DARK:
            return g_themes[(g_scheme_dark >= 0 && g_scheme_dark < g_theme_count) ? g_scheme_dark : 0].name;
    }
    return "";
}

// Applique le reglage `id` (dir : +1 = suivant/incrementer, -1 = precedent/decrementer).
static void opt_activate_id(int id, int dir) {
    switch (id) {
        case OPT_THEME:   // theme (cycle, comme Ctrl+T)
            g_theme_idx = (g_theme_idx + (dir >= 0 ? 1 : g_theme_count - 1)) % g_theme_count;
            settings_mark_dirty();
            break;
        case OPT_LANG: { // langue (cycle) : retraduit tout a la frame suivante (immediate-mode)
            int l = ((int)i18n_get_lang() + (dir >= 0 ? 1 : LANG_COUNT - 1)) % LANG_COUNT;
            i18n_set_lang((Lang)l); g_lang_explicit = 1;
            places_init();   // la sidebar fige ses libelles via tr() -> reconstruire
            settings_mark_dirty();
            break;
        }
        case OPT_STARTMENU:   // raccourci du menu Demarrer : rien a enregistrer, le fichier fait foi
            if (!startmenu_set(!g_startmenu)) app_toast("%s", tr(STR_STARTMENU_FAIL));
            g_startmenu = startmenu_installed();
            break;
        case OPT_LONGPATHS:   // registre de Windows : on relit ce qui a vraiment ete ecrit
            longpaths_write(!g_longpaths);
            g_longpaths = longpaths_read();
            break;
        case OPT_ATTACH:   // rattachement a la fenetre existante
            g_attach_existing = !g_attach_existing;
            settings_mark_dirty();
            break;
        case OPT_ANIM:   // animations
            g_anim_enabled = !g_anim_enabled;
            settings_mark_dirty();
            break;
        case OPT_FONTSIZE: { // taille de police UI : delta borne, rebuild DIFFERE en debut de frame
            int nd = g_font_delta + (dir >= 0 ? 1 : -1);
            if (nd < -3) nd = -3;
            if (nd >  6) nd =  6;
            if (nd != g_font_delta) {
                g_font_delta = nd;
                g_font_rebuild_pending = 1;
                settings_mark_dirty();
            }
            break;
        }
        case OPT_CLEARTYPE:   // lissage du texte : nouvelles polices, rebuild DIFFERE en debut de frame
            g_cleartype = !g_cleartype;
            g_font_rebuild_pending = 1;
            settings_mark_dirty();
            break;
        case OPT_VSYNC:   // vsync
            g_vsync_on = !g_vsync_on;
            renderer_set_vsync(g_vsync_on);
            settings_mark_dirty();
            break;
        case OPT_FPSCAP: {   // plafond d'images : deplacement sur l'echelle, Auto en tete
            int i = 0;
            while (i < FPS_STEPS_N - 1 && g_fps_steps[i] != g_fps_cap) i++;
            i += (dir >= 0 ? 1 : -1);
            if (i < 0) i = 0;
            if (i > FPS_STEPS_N - 1) i = FPS_STEPS_N - 1;
            if (g_fps_steps[i] != g_fps_cap) { g_fps_cap = g_fps_steps[i]; settings_mark_dirty(); }
            break;
        }
        case OPT_GREP_MAXSIZE: {   // plafond de la recherche dans le contenu : pas sur l'echelle
            int i = 0;
            while (i < g_grepop_max_mb_nsteps - 1 && g_grepop_max_mb_steps[i] < g_grepop_max_mb) i++;
            i += (dir >= 0 ? 1 : -1);
            if (i < 0) i = 0;
            if (i > g_grepop_max_mb_nsteps - 1) i = g_grepop_max_mb_nsteps - 1;
            if (g_grepop_max_mb_steps[i] != g_grepop_max_mb) { g_grepop_max_mb = g_grepop_max_mb_steps[i]; settings_mark_dirty(); }
            break;
        }
        case OPT_RECENTS_SHOW:   // section "Recents" de la barre laterale
            g_recents_show = !g_recents_show;
            settings_mark_dirty();
            break;
        case OPT_RECENTS_N: {   // combien de recents la barre laterale montre
            int v = g_recents_shown + (dir >= 0 ? 1 : -1);
            if (v < 1) v = 1;
            if (v > RECENTS_MAX) v = RECENTS_MAX;
            if (v != g_recents_shown) { g_recents_shown = v; settings_mark_dirty(); }
            break;
        }
        case OPT_RECENTS:   // suivi des recents
            g_recents_track = !g_recents_track;
            settings_mark_dirty();
            break;
        case OPT_THUMBS:   // miniatures du contenu (les vues se re-peuplent/vident a la frame suivante)
            g_thumbs_on = !g_thumbs_on;
            settings_mark_dirty();
            break;
        // --- Interrupteurs d'interaction / d'affichage (effet immediat, aucun etat a reconstruire) ---
        case OPT_REVERSE_SCROLL:  g_reverse_scroll   = !g_reverse_scroll;   settings_mark_dirty(); break;
        case OPT_ALTROWS:         g_alt_rows         = !g_alt_rows;         settings_mark_dirty(); break;
        case OPT_HOVER_UNDERLINE: g_hover_underline  = !g_hover_underline;  settings_mark_dirty(); break;
        case OPT_OVERSCROLL:      g_overscroll       = !g_overscroll;       settings_mark_dirty(); break;
        case OPT_DBLCLICK_PARENT: g_dblclick_parent  = !g_dblclick_parent;  settings_mark_dirty(); break;
        case OPT_VIDEO_AUTOPLAY:  g_video_autoplay   = !g_video_autoplay;   settings_mark_dirty(); break;
        case OPT_SHELLCOPY:       g_shell_copy = !g_shell_copy; fileops_set_shell_copy(g_shell_copy);
                                  settings_mark_dirty(); break;
        case OPT_COPYVERIFY:      g_copy_verify = !g_copy_verify; fileops_set_copy_verify(g_copy_verify);
                                  settings_mark_dirty(); break;
        case OPT_GIT_STATUS:      g_git_status       = !g_git_status;       gitstat_enable(g_git_status);
                                  settings_mark_dirty(); break;
        case OPT_CHECKBOXES:      g_show_checkboxes  = !g_show_checkboxes;  settings_mark_dirty(); break;
        case OPT_TOOLTIPS:        g_show_tooltips    = !g_show_tooltips;    settings_mark_dirty(); break;
        case OPT_SHOW_EXT:        g_show_ext         = !g_show_ext;         settings_mark_dirty(); break;
        // Caches / systeme : la visibilite est decidee au FILTRAGE, il faut donc reconstruire
        // `filtered` de TOUS les onglets ouverts -- pas seulement l'actif, sinon les autres
        // gardent leur ancienne liste jusqu'a leur prochain rafraichissement.
        case OPT_HIDDEN_FILES:
        case OPT_SYSTEM_FILES: {
            if (id == OPT_HIDDEN_FILES) g_show_hidden = !g_show_hidden;
            else                        g_show_system = !g_show_system;
            visibility_refilter_all();
            settings_mark_dirty();
            break;
        }
        case OPT_SPACING: {   // marge verticale d'une ligne : ROW_H suit, sans toucher aux polices
            int ns = g_row_spacing + (dir >= 0 ? 1 : -1);
            if (ns < 0)  ns = 0;
            if (ns > 20) ns = 20;
            if (ns != g_row_spacing) { g_row_spacing = ns; row_h_recompute(); settings_mark_dirty(); }
            break;
        }
        case OPT_ROUNDCORNERS:
            g_round_corners = !g_round_corners;
            ui_set_corner_radius_scale(g_round_corners ? 1.0f : 0.0f);
            settings_mark_dirty();
            break;
        case OPT_SINGLECLICK:      g_single_click      = !g_single_click;      settings_mark_dirty(); break;
        case OPT_SINGLECLICK_DIRS: g_single_click_dirs = !g_single_click_dirs; settings_mark_dirty(); break;
        case OPT_HOVER_SELECT:     g_hover_select      = !g_hover_select;      settings_mark_dirty(); break;
        case OPT_BREADCRUMBS:      g_breadcrumbs       = !g_breadcrumbs;       settings_mark_dirty(); break;
        case OPT_COMPACT_PATHS:    g_compact_paths = !g_compact_paths;  settings_mark_dirty(); break;
        case OPT_SBT_FOLLOW:       g_sb_follow = !g_sb_follow;          settings_mark_dirty(); break;
        case OPT_STARTUP: case OPT_CHARKEY: case OPT_NEWTAB: case OPT_INSPECTOR_LAYOUT:   // choix fixes (cycle)
            opt_enum_set(id, (*opt_enum_var(id) + (dir >= 0 ? 1 : OPT_ENUM_N - 1)) % OPT_ENUM_N);
            break;
        case OPT_SYSSCHEME:        // activer -> aligner tout de suite sur le mode courant
            g_sys_scheme = !g_sys_scheme;
            apply_system_scheme();
            settings_mark_dirty();
            break;
        case OPT_SCHEME_LIGHT:     // cycle (les fleches) ; le dropdown permet le choix direct
            g_scheme_light = (g_scheme_light + (dir >= 0 ? 1 : g_theme_count - 1)) % g_theme_count;
            apply_system_scheme();
            settings_mark_dirty();
            break;
        case OPT_SCHEME_DARK:
            g_scheme_dark = (g_scheme_dark + (dir >= 0 ? 1 : g_theme_count - 1)) % g_theme_count;
            apply_system_scheme();
            settings_mark_dirty();
            break;
        // Tailles de dossiers : activer relance les calculs sur les panneaux ouverts (sinon il
        // faudrait naviguer ailleurs et revenir pour voir les tailles apparaitre).
        case OPT_CALC_SIZES: case OPT_CALC_SSD: case OPT_CALC_HDD: case OPT_CALC_NET: {
            if      (id == OPT_CALC_SIZES) g_calc_sizes = !g_calc_sizes;
            else if (id == OPT_CALC_SSD)   g_calc_ssd   = !g_calc_ssd;
            else if (id == OPT_CALC_HDD)   g_calc_hdd   = !g_calc_hdd;
            else                           g_calc_net   = !g_calc_net;
            for (int t = 0; t < MAX_TABS; t++)
                if (g_tab_used[t] && !g_tabs[t].search_mode) kick_size_jobs(&g_tabs[t], t, 0);
            settings_mark_dirty();
            break;
        }
        case OPT_ALT_STRENGTH: {       // zebrage renforce : plus visible en pleine lumiere
            int no = g_alt_strength + (dir >= 0 ? 50 : -50);
            if (no < 100) no = 100;
            if (no > 800) no = 800;
            if (no != g_alt_strength) { g_alt_strength = no; settings_mark_dirty(); }
            break;
        }
        case OPT_INACTIVE_OPACITY: {   // opacite du contenu des panneaux non focalises
            int no = g_inactive_opacity + (dir >= 0 ? 5 : -5);
            if (no < 20)  no = 20;     // en dessous, un panneau inactif devient illisible
            if (no > 100) no = 100;
            if (no != g_inactive_opacity) { g_inactive_opacity = no; settings_mark_dirty(); }
            break;
        }
    }
    g_dirty = 1;
}

// Applique l'option `row` (dir : +1 = suivant/incrementer, -1 = precedent/decrementer).
// Adaptateur : l'UI raisonne en LIGNES (selection clavier, survol), le cablage en IDS.
// Garde-fou explicite : une ligne en affichage seul n'active rien -- sans ce test, apres un
// reordonnancement, une fleche gauche/droite sur une ligne non branchee irait modifier le
// reglage qui occupe cette position dans le cablage.
void opt_activate(int row, int dir) {
    if (row < 0 || row >= OPT_N) return;
    if (!g_optrows[row].wired || opt_row_dis(&g_optrows[row])) return;
    opt_activate_id(g_optrows[row].id, dir);
}

// Valeur d'un reglage sous forme d'entier comparable (interrupteur, choix, pas, index de theme).
// 0 = ce reglage ne se ramene pas a un entier (langue, police : traites a part) ou n'est pas branche.
static int opt_value(const OptRow *r, int *v) {
    if (!r->wired) return 0;
    if (r->kind == 0) { *v = opt_toggle_state(r->id); return 1; }
    int *ev = opt_enum_var(r->id);
    if (ev) { *v = *ev; return 1; }
    switch (r->id) {
        case OPT_THEME:            *v = g_theme_idx;        return 1;
        case OPT_SCHEME_LIGHT:     *v = g_scheme_light;     return 1;
        case OPT_SCHEME_DARK:      *v = g_scheme_dark;      return 1;
        case OPT_FONTSIZE:         *v = g_font_delta;       return 1;
        case OPT_SPACING:          *v = g_row_spacing;      return 1;
        case OPT_INACTIVE_OPACITY: *v = g_inactive_opacity; return 1;
        case OPT_ALT_STRENGTH:     *v = g_alt_strength;     return 1;
        case OPT_FPSCAP:           *v = g_fps_cap;          return 1;
        case OPT_GREP_MAXSIZE:     *v = g_grepop_max_mb;    return 1;
        case OPT_RECENTS_N:        *v = g_recents_shown;    return 1;
    }
    return 0;
}

// Amene le reglage a `target` par les MEMES pas que les fleches du clavier : chaque effet de
// bord (relayout, police reconstruite, theme systeme reapplique) passe donc par son chemin
// habituel. Borne, et arrete des qu'un pas ne change plus rien (valeur hors d'atteinte).
static void opt_set_value(const OptRow *r, int target) {
    for (int guard = 0; guard < 128; guard++) {
        int cur;
        if (!opt_value(r, &cur) || cur == target) return;
        opt_activate_id(r->id, cur < target ? +1 : -1);
        int now;
        if (!opt_value(r, &now) || now == cur) return;
    }
}

// Les defauts sont les valeurs des variables AVANT le chargement des reglages : c'est ce que
// voit un premier lancement, et settings_load retombe sur les memes quand une cle manque.
void opt_capture_defaults(void) {
    for (int i = 0; i < OPT_N; i++) {
        int v = 0;
        g_opt_def[i] = opt_value(&g_optrows[i], &v) ? v : 0;
    }
}

// Taille du texte / espacement depuis une COMMANDE (clavier, palette) : le meme pas que les
// fleches du popup, bornes et effets de bord compris. dir = 0 : retour a la valeur d'usine.
void options_nudge(int which, int dir) {
    int id = which == OPTNUDGE_FONT ? OPT_FONTSIZE : OPT_SPACING;
    for (int i = 0; i < OPT_N; i++) {
        if (g_optrows[i].id != id) continue;
        if (dir == 0) opt_set_value(&g_optrows[i], g_opt_def[i]);
        else          opt_activate_id(id, dir);
        return;
    }
}

static int opt_is_default(int row) {
    const OptRow *r = &g_optrows[row];
    if (!r->wired || opt_row_dis(r)) return 1;
    if (r->id == OPT_LONGPATHS) return 1;   // reglage de Windows : l'app n'a pas de "defaut" a imposer
    if (r->id == OPT_LANG) return !g_lang_explicit || i18n_get_lang() == i18n_detect_default();
    if (r->id == OPT_FONT) return !g_font_name[0] || _stricmp(g_font_name, "Segoe UI") == 0;
    int v;
    return !opt_value(r, &v) || v == g_opt_def[row];
}

static void opt_reset(int row) {
    const OptRow *r = &g_optrows[row];
    if (r->id == OPT_LANG) {   // retour a "suivre Windows" : la cle disparait du JSON
        i18n_set_lang(i18n_detect_default()); g_lang_explicit = 0;
        places_init();
        settings_mark_dirty();
    } else if (r->id == OPT_FONT) {
        g_font_name[0] = 0;
        g_font_rebuild_pending = 1;
        settings_mark_dirty();
    } else {
        opt_set_value(r, g_opt_def[row]);
    }
    g_dirty = 1;
}

// Bornes et pas d'un curseur, par id.
static void opt_slider_range(int id, int *mn, int *mx, int *st) {
    if (id == OPT_INACTIVE_OPACITY) { *mn = 20; *mx = 100; *st = 5; }
    else if (id == OPT_ALT_STRENGTH) { *mn = 100; *mx = 800; *st = 50; }
    else                            { *mn = 0;  *mx = 20;  *st = 1; }   // OPT_SPACING
}

// NOTE d'une ligne, montree en infobulle apres un temps de survol : ce que la description ne
// dit pas (une dependance a un autre reglage, une limite). STR_COUNT = pas de note.
static StrId opt_note(int id) {
    switch (id) {
        case OPT_CALC_SSD:          return STR_OPTN_SSD;
        case OPT_CALC_HDD:          return STR_OPTN_SIZES_OFF;
        case OPT_CALC_NET:          return STR_OPTN_NET;
        case OPT_SINGLECLICK_DIRS:  return STR_OPTN_SINGLECLICK_DIRS;
        case OPT_SCHEME_LIGHT:
        case OPT_SCHEME_DARK:       return STR_OPTN_SCHEME;
        case OPT_INACTIVE_OPACITY:  return STR_OPTN_INACTIVE_OPACITY;
        case OPT_ALT_STRENGTH:      return STR_OPTN_ALT_STRENGTH;
        case OPT_LONGPATHS:         return g_elevated ? STR_OPTN_LONGPATHS_ON : STR_OPTN_LONGPATHS;
        case OPT_STARTMENU:         return STR_OPTN_STARTMENU;
        case OPT_COPYVERIFY:        return STR_OPTN_VERIFY;
    }
    return STR_COUNT;
}

static const char *opt_drop_label(void *ud, int i) {
    const OptDropSrc *ds = (const OptDropSrc *)ud;
    return ds->src == 1 ? g_themes[i].name : ds->src == 2 ? g_opt_fonts[i]
         : ds->src == 3 ? opt_enum_label(ds->id, i) : i18n_lang_label((Lang)i);
}

// =============================== § Ouverture, clavier, molette ============

void options_open(void) {
    g_opt_open = 1; g_opt_sel = 0; g_opt_open_t = 0.0f; g_opt_drop = -1; g_opt_scroll = 0.0f;
    g_opt_search[0] = 0;   // chaque ouverture repart d'une liste complete
}
void options_close(void) { g_opt_open = 0; g_opt_drop = -1; }

// Le popup COMPREND sa liste de valeurs, qui deborde de la carte : un clic sur une valeur hors
// de la carte n'est pas un clic "dehors".
int options_over(void) {
    return mouse_over_opt() || (g_opt_open && g_opt_drop >= 0 && droplist_over(&g_opt_dl));
}

// Popup MODAL : fleches = ligne, Gauche/Droite = valeur, Entree/Espace = basculer, Echap = fermer.
void options_key(int vk) {
    switch (vk) {
        // Echap vide le filtre AVANT de fermer : refermer en perdant sa recherche d'un seul coup
        // obligerait a tout retrouver au retour.
        case VK_ESCAPE:
            if (g_opt_drop >= 0)        g_opt_drop = -1;
            else if (g_opt_search[0]) { g_opt_search[0] = 0; }
            else                        g_opt_open = 0;
            break;
        case VK_UP:     if (g_opt_sel > 0) g_opt_sel--; g_opt_scroll_to_sel = 1; break;
        case VK_DOWN:   g_opt_sel++; g_opt_scroll_to_sel = 1; break;   // borne par le dessin
        case VK_PRIOR:  g_opt_sel = g_opt_sel - g_opt_page < 0 ? 0 : g_opt_sel - g_opt_page; g_opt_scroll_to_sel = 1; break;
        case VK_NEXT:   g_opt_sel += g_opt_page; g_opt_scroll_to_sel = 1; break;   // borne par le dessin
        // g_opt_sel indexe la liste FILTREE : on repasse par g_opt_vis pour retrouver la ligne reelle.
        case VK_LEFT:   if (g_opt_sel < g_opt_vn) opt_activate(g_opt_vis[g_opt_sel], -1); break;
        case VK_RIGHT:  if (g_opt_sel < g_opt_vn) opt_activate(g_opt_vis[g_opt_sel], +1); break;
        case VK_RETURN: case VK_SPACE:
                        if (g_opt_sel < g_opt_vn) opt_activate(g_opt_vis[g_opt_sel], +1); break;
    }
}

// La frappe alimente le filtre (et ne passe jamais derriere le popup modal).
void options_char(unsigned c) {
    if (c == '\b') {
        if (g_opt_search[0]) {
            int p = utf8_prev(g_opt_search, (int)strlen(g_opt_search));
            g_opt_search[p] = 0;
        }
    } else if (c >= 32 && c != 127 && (c < 0xD800 || c > 0xDFFF)) {
        utf8_insert_cp(g_opt_search, (int)sizeof(g_opt_search), (int)strlen(g_opt_search), c);
    }
}

// La molette defile SA liste (longue). Une liste de valeurs ouverte (polices...) prime : elle est
// AU-DESSUS du popup, defiler la liste derriere elle pendant qu'on la parcourt serait incoherent.
// 1 = quelque chose a bouge.
int options_wheel(int delta) {
    if (g_opt_drop >= 0 && droplist_wheel(&g_opt_dl, delta)) return 1;
    if (!mouse_over_opt()) return 0;
    scroll_wheel(&g_opt_sv, delta, 52.0f * g_dpi_scale * 1.5f);
    return 1;
}

// Bouton relache : le curseur de reglage saisi (s'il y en a un) est lache. 1 = il y en avait un.
int options_slider_release(void) {
    if (g_opt_slide < 0) return 0;
    g_opt_slide = -1;
    return 1;
}

// =============================== § Dessin ==================================

// Recherche : lettres trouvees de chaque ligne (titre, description), requete et langue de la
// derniere liste construite, centrage de la selection a faire.
static FuzzyMarks g_opt_tm[OPT_N], g_opt_dm[OPT_N];
static char       g_opt_q_built[sizeof(g_opt_search)];

static int        g_opt_lang_built = -1;
static int        g_opt_center;

static int utf8_cps(const char *s) { int n = 0; while (*s) { utf8_decode(&s); n++; } return n; }

// Texte dont certaines LETTRES (indices de caracteres) sont d'une autre couleur : celles que la
// recherche a trouvees. Pose par morceaux de meme couleur, chacun a la suite du precedent.
static void emit_text_marked(Font *f, const char *s, float x, float y, Color c, Color mc,
                             const FuzzyMarks *mk, int upto, float clx, float cly, float clw, float clh) {
    if (!mk || mk->n == 0) { font_emit_text(&g_small_arena, f, s, x, y, COL(c), clx, cly, clw, clh); return; }
    char run[512];
    int rn = 0, idx = 0, cur = -1;
    float px = x;
    for (const char *p = s; ; ) {
        const char *q = p;
        if (*p) utf8_decode(&q);
        int m = 0;
        if (*p && idx < upto)
            for (int i = 0; i < mk->n; i++) if (mk->pos[i] == idx) { m = 1; break; }
        if (rn && (!*p || m != cur || rn + (int)(q - p) >= (int)sizeof(run))) {
            run[rn] = 0;
            font_emit_text(&g_small_arena, f, run, px, y, COL(cur ? mc : c), clx, cly, clw, clh);
            px += font_text_width(f, run);
            rn = 0;
        }
        if (!*p) break;
        memcpy(run + rn, p, (size_t)(q - p));
        rn += (int)(q - p);
        cur = m; idx++; p = q;
    }
}

static float      g_opt_ph_a;     // hauteur affichee (animee)

static float      g_opt_bar_a;    // opacite de la barre de defilement (fondu)

static ScrollView g_opt_sv_last;  // derniere barre affichee : sert a son fondu de sortie

void draw_options_popup(const Theme *th, int w, int h) {
    if (!g_opt_open) return;
    Font *f = &g_menu_font;
    float dpi = g_dpi_scale, lh = f->line_height;
    float fieldh = UI_H_FIELD * dpi;   // champ de filtre : meme hauteur que celui de la palette

    // Liste RETENUE, refaite quand la requete (ou la langue) change. Sans requete : tout, dans
    // l'ordre. Sinon, appariement flou classe par pertinence (core/fuzzy.c) : le titre compte
    // plein, la description pour 3/4 -- c'est ce qui permet de trouver "VSync" en tapant
    // "tearing" sans que les longues descriptions noient les titres. La selection SUIT l'element
    // choisi s'il est encore la (sinon le premier), et la liste se centre dessus.
    {
        int lang = (int)i18n_get_lang();
        if (g_opt_open_t <= 0.0f || lang != g_opt_lang_built || strcmp(g_opt_q_built, g_opt_search) != 0) {
            int keep = (g_opt_open_t > 0.0f && g_opt_sel >= 0 && g_opt_sel < g_opt_vn) ? g_opt_vis[g_opt_sel] : -1;
            snprintf(g_opt_q_built, sizeof(g_opt_q_built), "%s", g_opt_search);
            g_opt_lang_built = lang;
            g_opt_vn = 0;
            if (!g_opt_search[0]) {
                for (int i = 0; i < OPT_N; i++) { g_opt_vis[g_opt_vn++] = i; g_opt_tm[i].n = g_opt_dm[i].n = 0; }
            } else {
                FuzzyRank rk[OPT_N];
                int n = 0;
                for (int i = 0; i < OPT_N; i++) {
                    int sc = 0;
                    if (fuzzy_score_item(g_opt_search, tr(g_optrows[i].title), tr(g_optrows[i].desc), tr(g_optrows[i].kw),
                                         &sc, &g_opt_tm[i], &g_opt_dm[i]) && sc > 0) {
                        rk[n].item = i; rk[n].score = sc; n++;
                    }
                }
                fuzzy_rank_sort(rk, n);
                for (int k = 0; k < n; k++) g_opt_vis[g_opt_vn++] = rk[k].item;
            }
            g_opt_sel = 0;
            for (int k = 0; k < g_opt_vn; k++) if (g_opt_vis[k] == keep) { g_opt_sel = k; break; }
            g_opt_center = 1;
        }
    }
    if (g_opt_sel < 0) g_opt_sel = 0;
    if (g_opt_sel >= g_opt_vn) g_opt_sel = g_opt_vn > 0 ? g_opt_vn - 1 : 0;

    // Compact : plus de description, la ligne se resserre sur son seul libelle.
    // Version web : des lignes plus hautes, la ligne courante en accent DOUX (pas un contour), un
    // voile au survol, ni filets entre les lignes ; fond assombri et champ cercle d'accent.
    const int web = g_web_ui;
    float rowh = g_opt_dense ? (lh + (web ? 26.0f : 20.0f) * dpi) : (web ? 60.0f : 52.0f) * dpi;
    float pad = UI_PAD_CARD * dpi, footh = lh + 14.0f * dpi;
    float pw = 640.0f * dpi; if (pw > (float)w - 80.0f) pw = (float)w - 80.0f;
    float content_h = (float)g_opt_vn * rowh;              // hauteur totale des lignes RETENUES
    float chrome    = pad + fieldh + 1.0f + 6.0f * dpi + 6.0f * dpi + footh + pad;   // + champ + filet
    float max_ph    = (float)h - 96.0f * dpi;              // la carte ne depasse pas l'ecran
    float ph_t = chrome + content_h;                        // hauteur VISEE
    if (ph_t > max_ph) ph_t = max_ph;                       // trop de lignes -> liste defilante
    float px = ((float)w - pw) * 0.5f;
    // Ancree par le HAUT, a la place qu'elle a pleine : quand le filtre la raccourcit, seul son
    // bas bouge -- recentree, elle sauterait vers le milieu a chaque lettre.
    float py = ((float)h - max_ph) * 0.5f; if (py < 32.0f * dpi) py = 32.0f * dpi;

    float slide;
    if (g_opt_open_t <= 0.0f) {   // ouverture : les interrupteurs se posent sans glisser, la
        for (int i = 0; i < OPT_N; i++) {                         // carte a sa taille d'emblee
            g_opt_sw_t[i] = g_opt_sw_g[i] = -1.0f;
            memset(g_opt_st_a[i], 0, sizeof(g_opt_st_a[i]));
            g_opt_sl_a[i][0] = -1.0f; g_opt_sl_a[i][1] = 0.0f;
        }
        g_opt_ph_a = ph_t;
        g_opt_bar_a = 0.0f;
    } else if (ui_anim(&g_opt_ph_a, ph_t, OPT_H_SPEED, 0.5f)) {
        g_dirty = 1;
    }
    float ph = g_opt_ph_a;
    float ao = popup_open_anim(&g_opt_open_t, &slide);   // fondu + glissement (cf. popup_open_anim)
    py += slide;
    g_opt_rx = px; g_opt_ry = py; g_opt_rw = pw; g_opt_rh = ph;

    if (web)   // le reste de la fenetre passe au second plan
        push_rect(&g_small_arena, 0, 0, (float)w, (float)h, 0.0f, 0.0f, 0.0f, 0.50f * ao, 0, 0, 0, (float)w, (float)h);
    push_card(&g_small_arena, th, &CARD_PALETTE, px, py, pw, ph, th->menu_bg, ao, 0, 0, (float)w, (float)h);

    // --- Barre du haut : loupe + champ + boutons (densite, fermer) -------------------------
    // Posee TEL QUEL sur le fond de la carte, sans encadre, comme la palette et "Aller a". Un
    // champ dans sa propre boite ajoutait un objet de plus a une carte qui en compte deja
    // beaucoup, et rompait la parente entre les trois popups.
    {
        float sx2 = px + pad, sy2 = py + pad, sw2 = pw - 2.0f * pad;
        float btnw = UI_W_BTN_CARD * dpi, clusterx = sx2 + sw2 - 2.0f * btnw;

        // DENSITE : masque ou montre la ligne de description. Utile une fois qu'on connait les
        // reglages -- la description aide a les decouvrir, pas a les retrouver.
        if (button_icon(&g_small_arena, f, th, &BTN_CARD, clusterx, sy2, btnw, fieldh,
                        g_opt_dense ? ICON_VIEWDET : ICON_VIEWLIST, 14.0f * dpi, 0, ao,
                        sx2, sy2, sw2, fieldh, NULL, 0) & BTN_CLICKED)
            { g_opt_dense = !g_opt_dense; g_click = 0; g_dirty = 1; }
        // FERMER.
        if (button_icon(&g_small_arena, f, th, &BTN_CARD_CLOSE, clusterx + btnw, sy2, btnw, fieldh,
                        ICON_WIN_CLOSE, 13.0f * dpi, 0, ao, sx2, sy2, sw2, fieldh, NULL, 0) & BTN_CLICKED)
            { g_opt_open = 0; g_click = 0; g_dirty = 1; }

        float fldw = clusterx - sx2 - 6.0f * dpi;
        ui_modal_field(sx2, sy2, fldw, fieldh);   // -> I-beam au survol
        if (web) {   // le champ en vrai champ : cadre arrondi a l'accent
            float fr = 10.0f * dpi;
            push_ring4(&g_small_arena, sx2, sy2, fldw, fieldh, COL(goa(th->accent, ao)),
                       fr, fr, fr, fr, 1.5f * dpi, px, py, pw, ph);
        }
        font_emit_icon_sized(&g_small_arena, f, ICON_M_SEARCH, sx2 + 4.0f * dpi, sy2,
                             24.0f * dpi, fieldh, 15.0f * dpi, COL(goa(th->text_dim, ao)),
                             sx2, sy2, fldw, fieldh);
        float tx2 = sx2 + 32.0f * dpi;
        field_text(&g_small_arena, f, th, palette_field(&g_opt_fld, g_opt_search), g_opt_search,
                   tr(STR_OPT_SEARCH), tx2, sy2, sx2 + fldw - tx2, fieldh, FIELD_FOCUS, ao,
                   sx2, sy2, fldw, fieldh, NULL);
        if (!web) { Color sl = th->text_faint; sl.a = 0.25f;
          push_rect(&g_small_arena, sx2, sy2 + fieldh, sw2, 1.0f, COL(goa(sl, ao)), 0,
                    px, py, pw, ph); }
    }

    // Fenetre VISIBLE des lignes (entre le haut et le pied) : les lignes defilent dedans, clippees.
    float rows_y0 = py + pad + fieldh + 1.0f + 6.0f * dpi;   // sous le champ et son filet
    float rows_y1 = py + ph - footh - pad * 0.5f - 6.0f * dpi;
    float vh = rows_y1 - rows_y0;
    // Fenetre des lignes une fois la carte ARRIVEE : c'est elle qui decide de la barre et des
    // bornes du defilement. Pendant que la carte grandit, la fenetre animee est plus petite que
    // le contenu sans qu'il y ait rien a faire defiler -- une barre n'y ferait que clignoter.
    float vh_t = vh + (ph_t - ph);
    g_opt_rows_y0 = rows_y0; g_opt_rows_vh = vh_t;
    g_opt_page = (int)(vh_t / rowh) - 1; if (g_opt_page < 1) g_opt_page = 1;
    if (g_opt_center) {   // la liste vient de changer : la selection au milieu (bornee par la suite)
        g_opt_scroll = (float)g_opt_sel * rowh - (vh_t - rowh) * 0.5f;
        g_opt_center = 0;
        g_opt_scroll_to_sel = 0;
    }
    if (g_opt_scroll_to_sel) {   // nav clavier : garder la ligne selectionnee visible
        g_opt_scroll = scroll_reveal(g_opt_scroll, vh_t, (float)g_opt_sel * rowh, rowh);
        g_opt_scroll_to_sel = 0;
    }
    // Barre de defilement (style CARTE) : bornes, glisser, clic sur la piste -- pas tant qu'une
    // liste de valeurs est ouverte par-dessus.
    scroll_layout(&g_opt_sv, &SCROLL_CARD, &g_opt_scroll, px, rows_y0, pw, vh_t, content_h);
    if (g_opt_drop < 0) scroll_input(&g_opt_sv, &SCROLL_CARD);
    float sbw = g_opt_sv.has_bar ? scroll_gutter(&SCROLL_CARD) : 0.0f;   // largeur reservee a la barre
    // La barre apparait et s'efface en fondu, au rythme de la carte.
    if (g_opt_sv.has_bar) g_opt_sv_last = g_opt_sv;
    if (ui_anim(&g_opt_bar_a, g_opt_sv.has_bar ? 1.0f : 0.0f, OPT_H_SPEED, 0.01f)) g_dirty = 1;

    int   tip_key = -1; float tip_y = 0.0f; StrId tip_str = STR_COUNT;   // infobulle (dessinee apres la boucle)
    for (int k = 0; k < g_opt_vn; k++) {
        int i = g_opt_vis[k];                                  // ligne REELLE dans la table
        const OptRow *r = &g_optrows[i];
        int rdis = opt_row_dis(r);                           // inactive (fixe, ou selon le contexte)
        float y = rows_y0 - g_opt_scroll + (float)k * rowh;    // position dans la liste FILTREE
        if (y + rowh <= rows_y0 || y >= rows_y1) continue;   // ligne hors de la fenetre visible
        float cx = px, cyv = rows_y0, cw = pw, chv = vh;     // clip = fenetre des lignes
        int hov = g_opt_drop < 0 &&
                  g_mouse_x >= (int)px && g_mouse_x < (int)(px + pw - sbw) &&
                  g_mouse_y >= (int)y && g_mouse_y < (int)(y + rowh) &&
                  g_mouse_y >= (int)rows_y0 && g_mouse_y < (int)rows_y1;
        // g_opt_sel est un rang dans la liste FILTREE (le clavier le lit ainsi) : un clic y range
        // donc k, jamais i -- sinon, filtre actif, Gauche/Droite modifiaient un autre reglage.
        int focused = (k == g_opt_sel);

        // Survol et focus clavier : le MEME contour accent d'un pixel, sans voile -- il apparait
        // d'un coup sous la souris, et la ligne focalisee garde le sien pendant ce temps.
        if (web) {
            if (focused || (hov && !rdis)) {
                Color fc = focused ? th->accent_dim : th->hover;
                float rr = 12.0f * dpi;
                push_rect(&g_small_arena, px + 6.0f * dpi, y + 2.0f, pw - 12.0f * dpi - sbw, rowh - 4.0f,
                          COL(goa(fc, ao)), rr, cx, cyv, cw, chv);
            }
        } else if (focused || (hov && !rdis)) {
            Color oc = th->accent;
            push_ring4(&g_small_arena, px + 5.0f * dpi, y + 2.0f, pw - 10.0f * dpi - sbw, rowh - 4.0f,
                       oc.r, oc.g, oc.b, ao, 4.0f * dpi, 4.0f * dpi, 4.0f * dpi, 4.0f * dpi, 1.0f,
                       cx, cyv, cw, chv);
        }
        // Fin separateur sous chaque ligne (sauf la derniere).
        if (!web && i < OPT_N - 1) {
            Color sl = th->text_faint; sl.a = 0.18f;
            push_rect(&g_small_arena, px + 12.0f * dpi, y + rowh - 1.0f, pw - 24.0f * dpi - sbw, 1.0f,
                      COL(goa(sl, ao)), 0, cx, cyv, cw, chv);
        }

        // Libelle : source INDEPENDANTE du fait d'etre branche -- un libelle EN/FR pose dans la
        // table prime, sinon on passe par le catalogue de traductions (StrId).
        const char *label = tr(r->title);
        // Ligne INACTIVE : tout le contenu (libelle, description, controle) est attenue par un
        // meme facteur d'alpha -- l'oeil lit "indisponible" sans qu'aucune couleur ne change.
        float ra = ao * (rdis ? 0.40f : 1.0f);
        float tx = px + 16.0f * dpi;
        // En compact, le libelle se centre dans sa ligne resserree ; sinon il coiffe sa
        // description, comme avant.
        float laby = g_opt_dense ? (y + (rowh - lh) * 0.5f) : (y + 8.0f * dpi);
        emit_text_marked(f, label, tx, laby, goa(th->text, ra), goa(th->accent, ra), &g_opt_tm[i], 1 << 30,
                         cx, cyv, cw, chv);
        if (!g_opt_dense) {
            // Description trop longue (une langue plus bavarde) : raccourcie avec "...", pas
            // coupee net au bord de la zone des controles.
            char dsc[400];
            text_ellide(f, dsc, (int)sizeof(dsc), tr(r->desc), cw - 200.0f * dpi - (tx - cx));
            int upto = 1 << 30;   // raccourcie : rien a colorer dans les "..."
            if (strcmp(dsc, tr(r->desc)) != 0) upto = utf8_cps(dsc) - 1;
            emit_text_marked(f, dsc, tx, y + 8.0f * dpi + lh + 1.0f, goa(th->text_faint, ra),
                             goa(th->accent, ra), &g_opt_dm[i], upto, cx, cyv, cw - 200.0f * dpi, chv);
        }

        // --- Controle a droite ---
        float cxr = px + pw - 16.0f * dpi - sbw;   // bord droit des controles
        float ccy = y + rowh * 0.5f;
        float ctl_l = cxr;                          // bord gauche du controle (fleche "par defaut")
        if (r->kind == 0) {                  // INTERRUPTEUR
            // Etat : lignes branchees -> vrai etat ; affichage-seul -> position par defaut figee.
            int on = r->wired ? opt_toggle_state(r->id) : r->def_on;
            float swx = cxr - UI_W_SWITCH * dpi, swy = ccy - UI_H_SWITCH * dpi * 0.5f;
            int swhot = hov && !rdis && g_mouse_x >= (int)swx && g_mouse_x < (int)(swx + UI_W_SWITCH * dpi) &&
                        g_mouse_y >= (int)swy && g_mouse_y < (int)(swy + UI_H_SWITCH * dpi);
            toggle_switch(&g_small_arena, th, swx, swy, on, swhot, &g_opt_sw_t[i], &g_opt_sw_g[i],
                          th->menu_bg, ra, cx, cyv, cw, chv, NULL);
            ctl_l = swx;
        } else if (r->kind == 1) {           // VALEUR : liste deroulante (pilule)
            const char *val = r->wired ? opt_pill_value(r->id, th) : r->pv;
            if (!val) val = "";
            float bw2 = dropdown_fit_w(f, DROP_PILL, val), bh2 = 26.0f * dpi;
            float bx2 = cxr - bw2, by2 = ccy - bh2 * 0.5f;
            // Le clic appartient a la LIGNE (traite plus bas) : la pilule ne fait que s'allumer, et
            // seulement quand la ligne est survolee (pas sous une liste ouverte, pas hors de la
            // fenetre des lignes).
            int dfl = (i == g_opt_drop ? DROP_OPEN : 0) | ((!hov || rdis || !r->wired) ? DROP_INERT : 0);
            dropdown_button(&g_small_arena, f, th, DROP_PILL, bx2, by2, bw2, bh2, val, dfl, ra,
                            cx, cyv, cw, chv, NULL);
            if (i == g_opt_drop) { g_opt_dropx = bx2; g_opt_dropy = by2; g_opt_dropw = bw2; g_opt_droph = bh2; }
            ctl_l = bx2;
        } else if (r->kind == 3) {           // CURSEUR A GLISSER
            int mn, mx, st, v = 0;
            opt_slider_range(r->id, &mn, &mx, &st);
            opt_value(r, &v);
            char vals[24];
            opt_stepper_value(r->id, vals, (int)sizeof(vals));
            // La poignee deborde de la piste : la piste se cale pour qu'elle reste dans la zone.
            float slw = UI_W_SLIDER * dpi, over = (UI_SLIDER_THUMB - UI_H_SLIDER) * 0.5f * dpi;
            float slx = cxr - over - slw, srad = UI_H_SLIDER * 0.5f * dpi;
            ctl_l = slx;
            int drag = (g_opt_slide == i);
            int sh = slider_box(&g_small_arena, f, th, slx, ccy, (float)(v - mn) / (float)(mx - mn), vals,
                                hov && r->wired && g_opt_drop < 0 && (g_opt_slide < 0 || drag), drag,
                                g_opt_sl_a[i], th->menu_bg, ra, cx, cyv, cw, chv, py, NULL);
            // Appui sur la piste ou la poignee : la valeur saute sous la souris, puis la suit tant
            // que le bouton est tenu (capture : le relacher hors de la fenetre arrive quand meme).
            if (r->wired && g_opt_drop < 0 && hov && g_click && sh) {
                g_opt_slide = i; drag = 1;
                SetCapture(g_hwnd);
                g_opt_sel = k; g_click = 0;
            }
            if (drag) {
                if (!g_lbtn_held) g_opt_slide = -1;
                else if (g_mouse_x > -10000) {   // souris "sortie" (WM_MOUSELEAVE) : garder la valeur
                    float fr = ((float)g_mouse_x - (slx + srad)) / (slw - 2.0f * srad);
                    if (fr < 0.0f) fr = 0.0f;
                    if (fr > 1.0f) fr = 1.0f;
                    opt_set_value(r, mn + (int)floorf(fr * (float)(mx - mn) / (float)st + 0.5f) * st);
                }
            }
        } else {                             // PAS-A-PAS : [-] valeur [+]
            char vals[24];
            if (r->wired) opt_stepper_value(r->id, vals, (int)sizeof(vals));
            else          snprintf(vals, sizeof(vals), "%s", r->nv ? r->nv : "");
            // La case de la valeur garde sa largeur commune (les boutons s'alignent d'une ligne a
            // l'autre), et s'elargit pour une valeur qui n'y tient pas -- "Auto (165)".
            float stx = cxr - stepper_box_w(f, vals), sty = ccy - UI_H_STEPPER * dpi * 0.5f;
            ctl_l = stx;
            int sb = stepper_box(&g_small_arena, f, th, stx, sty, vals, hov && r->wired && g_opt_drop < 0,
                                 g_lbtn_held, g_opt_st_a[i], th->menu_bg, ra, cx, cyv, cw, chv, NULL);
            // Clic sur - / + (lignes branchees seulement ; le reste de la ligne ne fait que focaliser).
            // La valeur change a l'APPUI, pas au relachement.
            if (r->wired && g_opt_drop < 0 && hov && g_click && sb >= 0) {
                opt_activate(i, sb ? +1 : -1);
                g_opt_sel = k; g_click = 0;
            }
        }
        // Fleche "remettre par defaut", a gauche du controle, tant que la valeur n'est pas celle
        // d'origine. Survolee : un fond, puis son infobulle ; cliquee : la valeur revient.
        int rs_hot = 0;
        if (!opt_is_default(i)) {
            float rcx = ctl_l - (UI_RESET_GAP + (r->kind == 3 ? 6.0f : 0.0f)) * dpi;
            float rw = UI_W_RESET * dpi, rh = UI_H_RESET * dpi;
            rs_hot = hov && g_opt_drop < 0 && g_opt_slide < 0 &&
                     g_mouse_x >= (int)(rcx - rw * 0.5f) && g_mouse_x < (int)(rcx + rw * 0.5f) &&
                     g_mouse_y >= (int)(ccy - rh * 0.5f) && g_mouse_y < (int)(ccy + rh * 0.5f);
            reset_icon(&g_small_arena, th, rcx, ccy, rs_hot, th->menu_bg, ra, cx, cyv, cw, chv, NULL);
            if (rs_hot && g_click) { opt_reset(i); g_opt_sel = k; g_click = 0; }
            if (rs_hot) { tip_key = 2 * i + 1; tip_y = ccy - rh * 0.5f; tip_str = STR_OPT_RESET_TIP; }
        }
        // Clic sur la ligne. Lignes branchees : interrupteur -> bascule ; valeur -> ouvre le
        // dropdown. Lignes affichage-seul : le clic focalise seulement (controle non branche).
        if (hov && !rs_hot && g_opt_slide < 0 && opt_note(r->id) != STR_COUNT) {
            tip_key = 2 * i; tip_y = y + 2.0f; tip_str = opt_note(r->id);
        }
        if (hov && g_click) {
            if (rdis) { g_opt_sel = k; g_click = 0; }        // inactive : focus seulement
            else if (r->wired && g_opt_drop < 0 && r->kind < 2) {
                if (r->kind == 0) opt_activate(i, +1);
                else if (opt_has_dropdown(r->id)) { g_opt_drop = i; droplist_open(&g_opt_dl); }  // calee sur la valeur courante
                else opt_activate(i, +1);        // pilule sans liste : le clic fait avancer la valeur
            }
            g_opt_sel = k;
            g_click = 0;
        }
    }

    // Barre de defilement dans la gouttiere de droite.
    if (g_opt_bar_a > 0.0f)   // la barre courante, ou la derniere pendant son fondu de sortie
        scroll_draw(&g_small_arena, th, &SCROLL_CARD, g_opt_sv.has_bar ? &g_opt_sv : &g_opt_sv_last,
                    ao * g_opt_bar_a, px, rows_y0, pw, vh, NULL);

    // INFOBULLE (note d'une ligne, ou fleche "par defaut") : apres ~740 ms immobile sur le meme
    // element, en fondu, centree sur la souris juste au-dessus de lui. Elle disparait d'un coup
    // des que la souris le quitte. La note d'une ligne INACTIVE dit pourquoi elle l'est.
    if (tip_key != g_opt_tip_key) { g_opt_tip_key = tip_key; g_opt_tip_t0 = now_ms(); g_opt_tip_a = 0.0f; }
    if (tip_key >= 0) {
        double el = now_ms() - g_opt_tip_t0;
        if (el < OPT_TIP_DELAY_MS) ui_wake_in(OPT_TIP_DELAY_MS - el);
        else if (ui_anim(&g_opt_tip_a, 1.0f, 38.0f, 0.01f)) g_dirty = 1;
    }
    if (tip_key >= 0 && g_opt_tip_a > 0.0f) {
        const char *why = tr(tip_str);
        float tw4 = font_text_width(f, why);
        float tpad = 10.0f * dpi;
        float tw5 = tw4 + 2.0f * tpad, th5 = lh + 2.0f * tpad * 0.6f;
        float txp = (float)g_mouse_x - tw5 * 0.5f;
        if (txp + tw5 > px + pw - 8.0f) txp = px + pw - 8.0f - tw5;
        if (txp < px + 8.0f) txp = px + 8.0f;
        float typ = tip_y - th5 - 4.0f * dpi;
        if (typ < rows_y0) typ = tip_y + (tip_key & 1 ? UI_H_RESET * dpi : rowh - 4.0f) + 4.0f * dpi;   // pas la place : dessous
        float ta = ao * g_opt_tip_a;
        push_card(&g_small_arena, th, &CARD_TIP, txp, typ, tw5, th5, th->menu_bg, ta, 0, 0, (float)w, (float)h);
        font_emit_text(&g_small_arena, f, why, txp + tpad, typ + (th5 - lh) * 0.5f,
                       COL(goa(th->text, ta)), txp, typ, tw5, th5);
    }

    // Pied : aides clavier.
    float footy0 = py + ph - footh - pad * 0.5f;
    { Color sl = th->text_faint; sl.a = 0.22f;
      push_rect(&g_small_arena, px + 1.0f, footy0, pw - 2.0f, 1.0f, COL(goa(sl, ao)), 0, px, py, pw, ph); }
    {
        const char *hint = tr(STR_OPT_HINT);
        float tw3 = font_text_width(f, hint);
        font_emit_text(&g_small_arena, f, hint, px + (pw - tw3) * 0.5f, footy0 + (footh - lh) * 0.5f + 2.0f * dpi,
                       COL(goa(th->text_faint, ao)), px, py, pw, ph);
    }

    // DROPDOWN (theme, langue, police, choix fixes) : carte ancree sous la pilule, par-dessus le popup. La valeur
    // COURANTE est en bande accent ; clic = choisir ; clic ailleurs = fermer le dropdown.
    // `g_opt_drop` est une LIGNE (il sert a ancrer la carte sous la pilule) ; la semantique,
    // elle, passe par l'id -- reordonner l'affichage n'ouvre donc pas le mauvais dropdown.
    int drop_id = (g_opt_drop >= 0 && g_opt_drop < OPT_N) ? g_optrows[g_opt_drop].id : -1;
    // Trois lignes listent des THEMES (le theme courant + les deux palettes du mode systeme)
    // et une liste les langues : le dropdown est le meme, seule la source change.
    int drop_themes = (drop_id == OPT_THEME || drop_id == OPT_SCHEME_LIGHT || drop_id == OPT_SCHEME_DARK);
    int drop_fonts  = (drop_id == OPT_FONT);
    if (drop_fonts && g_opt_fonts_n < 0)      // enumere a la PREMIERE ouverture seulement
        g_opt_fonts_n = font_list_families(g_opt_fonts, OPT_FONTS_MAX);
    if (drop_id >= 0 && opt_has_dropdown(drop_id)) {
        int *ev = opt_enum_var(drop_id);
        int nit = drop_themes ? g_theme_count : drop_fonts ? g_opt_fonts_n : ev ? OPT_ENUM_N : (int)LANG_COUNT;
        OptDropSrc ds = { drop_themes ? 1 : drop_fonts ? 2 : ev ? 3 : 0, drop_id };
        int cur = (drop_id == OPT_THEME)        ? g_theme_idx
                : (drop_id == OPT_SCHEME_LIGHT) ? g_scheme_light
                : (drop_id == OPT_SCHEME_DARK)  ? g_scheme_dark
                : ev                            ? *ev
                                                : (int)i18n_get_lang();
        if (drop_fonts) {   // index de la famille courante dans la liste (-1 si absente)
            cur = -1;
            for (int it2 = 0; it2 < nit; it2++)
                if (_stricmp(g_opt_fonts[it2], g_font_name) == 0) { cur = it2; break; }
        }
        int picked = droplist(&g_small_arena, f, th, &g_opt_dl, g_opt_dropx, g_opt_dropy, g_opt_dropw,
                              g_opt_droph, nit, opt_drop_label, &ds, cur, ao, (float)w, (float)h, NULL);
        if (picked >= 0) {
            if      (drop_id == OPT_THEME)        { g_theme_idx   = picked; settings_mark_dirty(); }
            else if (drop_id == OPT_SCHEME_LIGHT) { g_scheme_light = picked; apply_system_scheme(); settings_mark_dirty(); }
            else if (drop_id == OPT_SCHEME_DARK)  { g_scheme_dark  = picked; apply_system_scheme(); settings_mark_dirty(); }
            else if (ev) opt_enum_set(drop_id, picked);
            else if (drop_fonts) {
                snprintf(g_font_name, sizeof(g_font_name), "%s", g_opt_fonts[picked]);
                g_font_rebuild_pending = 1;   // rebuild DIFFERE : les shapes referencent l'atlas
                settings_mark_dirty();
            }
            else { i18n_set_lang((Lang)picked); g_lang_explicit = 1; places_init(); settings_mark_dirty(); }
        }
        if (picked != DROP_NONE) { g_opt_drop = -1; droplist_close(&g_opt_dl); }   // choisi, ou clic ailleurs
    } else if (g_opt_dl.shown) {
        droplist_close(&g_opt_dl);   // fermee autrement (Echap, popup ferme) : plus de survol fantome
    }
}
