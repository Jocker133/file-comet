// app/cmdpal.c -- PALETTE DE COMMANDES : categories en accordeon, table des commandes et de
// leurs raccourcis, choix de la commande d'un geste de souris. Le clavier est dans main.c ; les
// actions elles-memes, dans cmd_run (main.c).

#include <stdio.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "ui.h"           // push_rect, push_ring4
#include "widgets.h"      // cartes, boutons
#include "field.h"        // champ de saisie dessine
#include "popup.h"        // animation d'ouverture
#include "palkit.h"       // outils communs des palettes
#include "gotopop.h"      // goto_ci_contains
#include "menu.h"         // icones (ICON_M_*, glyphs.h)
#include "icons.h"        // icons_size
#include "i18n.h"
#include "utf8.h"
#include "scroll.h"
#include "commands.h"     // commandes remappables, raccourcis, gestes de souris
#include "search_match.h" // surlignage casse + accents
#include "settings.h"     // settings_mark_dirty
#include "ui_state.h"     // souris, arenes, polices
#include "cmdpal.h"

// Categories de tete (icones PROVISOIRES, a affiner). Le chevron indique un sous-menu (a venir).
typedef struct { int label_id; unsigned icon; } CmdCat;

#define CMDCAT_N ((int)(sizeof(g_cmdcats) / sizeof(g_cmdcats[0])))

// Index des categories (= ordre de g_cmdcats).
enum { CC_QUICK = 0, CC_FOLDER, CC_VIEW, CC_SORT, CC_INSPECTOR, CC_PANELS, CC_TABS, CC_GOTO,
       CC_MISC, CC_OPTIONS, CC_RENAME, CC_TEXT, CC_SCROLL, CC_MOUSE };


// Table des commandes : { categorie, libelle i18n, description (EN/FR inline), raccourci, action }.
// Ajouter une commande = une ligne ici + un case dans cmd_run. Libelles = i18n existant ; les
// descriptions sont inline bilingues (de = anglais, df = francais) pour ne pas gonfler i18n.c.
typedef struct { int cat; int label_id; StrId desc; const char *sc; int action; } CmdEntry;

#define CMDLIST_N ((int)(sizeof(g_cmdlist) / sizeof(g_cmdlist[0])))

void  cmd_row_activate(int code, HWND hwnd);

// =============================== § Etat ====================================

static EditField g_cmd_fld;    // le champ (dessin seulement, cf. palette_field)
static ScrollView g_cmd_sv;
// REBIND (A4) : >= 0 = index (dans g_commands) de la commande dont on CAPTURE le prochain
// raccourci (clic sur la keycap dans la palette). La keycap affiche "..." pendant la capture.
static int   g_rebind_cmd = -1;
int   g_cmd_open = 0;
static char  g_cmd_query[128] = "";
static int   g_cmd_caret = 0;
static int   g_cmd_sel = 0;
static int   g_cmd_count = 0;
static float g_cmd_scroll = 0.0f;
static float g_cmd_open_t = 0.0f;
static float g_cmd_h = 0.0f;
static int   g_cmd_fresh = 0;
static int   g_cmd_dense = 0;           // 0 = lignes hautes (defaut), 1 = compact (bouton de densite)
static int   g_cmd_page = 8;
static unsigned char g_cmd_expanded[16] = {0};  // accordeon : 1 = categorie depliee (defaut : repliees)
static int   g_cmd_sel_cat = -1;        // en-tete focalise -> categorie a plier/deplier (pose par draw)
// Rects des boutons du champ (poses par draw_cmd_popup, lus dans WM_LBUTTONDOWN pour traiter le
// clic AVANT le chrome qui sinon le vole). y0/y1 = bande ; densite a gauche, fermer (X) a droite.
static float g_cmd_btn_y0, g_cmd_btn_y1, g_cmd_densex0, g_cmd_densex1;
static float g_cmd_rx, g_cmd_ry, g_cmd_rw, g_cmd_rh;
// Choix de la commande d'un geste de souris (cf. cmdpal.h) : g_mpick = le geste, g_mpick_new = 1
// s'il vient d'etre ajoute (abandonner le choix le retire), g_mcap = un geste est attendu.
static int        g_mpick = -1, g_mcap = 0;
static int g_mpick_new = 0;
static int   g_cmd_sel_code   = CMDROW_NIL;   // ligne focalisee (CmdRow.cmd), posee par draw
static int   g_cmd_focus_code = CMDROW_NIL;   // ligne a focaliser au prochain dessin

int mouse_over_cmd(void) {
    return g_cmd_open && g_mouse_x >= g_cmd_rx && g_mouse_x < g_cmd_rx + g_cmd_rw &&
           g_mouse_y >= g_cmd_ry && g_mouse_y < g_cmd_ry + g_cmd_rh;
}

// =============================== § Table des commandes =====================

static const CmdCat g_cmdcats[] = {
    { STR_CMD_QUICK,     0xE734 },  // etoile
    { STR_CMD_FOLDER,    0xE8B7 },  // dossier
    { STR_CMD_VIEW,      0xE8B9 },  // affichage
    { STR_CMD_SORT,      0xE8CB },  // tri
    { STR_CMD_INSPECTOR, 0xE946 },  // info
    { STR_CMD_PANELS,    0xF246 },  // colonnes
    { STR_CMD_TABS,      0xE737 },  // onglets (provisoire)
    { STR_CMD_GOTO,      0xE72A },  // fleche
    { STR_CMD_MISC,      0xE712 },  // "..."
    { STR_CMD_OPTIONS,   0xE713 },  // engrenage
    { STR_CMD_RENAME,    0xE8AC },  // renommer (provisoire)
    { STR_CMD_TEXT,      0xE7C3 },  // texte (provisoire)
    { STR_CMD_SCROLL,    0xE70D },  // defilement (provisoire)
    { STR_CMD_MOUSE,     0xE962 },  // souris
};

// Action de palette -> ID STABLE de commande remappable (cle de g_commands). NULL = non
// remappable (action sans raccourci, ou raccourci volontairement en dur).
static const char *cmd_bind_id(int action) {
    if (action >= CA_APP(0)) return command_id_for_app(action - CA_APP(0));
    switch (action) {
        case CA_UNDO:      return "edit.undo";
        case CA_REDO:      return "edit.redo";
        case CA_VIEW_XL:   return "view.xlarge";
        case CA_VIEW_L:    return "view.large";
        case CA_VIEW_M:    return "view.medium";
        case CA_VIEW_COL:  return "view.columns";
        case CA_VIEW_LIST: return "view.list";
        case CA_VIEW_DET:  return "view.details";
        case CA_VIEW_MILLER: return "view.cascade";
        case CA_TREE:      return "tree.toggle";
        case CA_COPY:      return "file.copy";
        case CA_CUT:       return "file.cut";
        case CA_PASTE:     return "file.paste";
        case CA_DELETE:    return "file.delete";
        case CA_RENAME:    return "file.rename";
        case CA_NEWDIR:    return "file.newdir";
        case CA_SELECTALL: return "sel.all";
        case CA_REFRESH:   return "view.refresh";
        case CA_THEME:     return "ui.theme";
        case CA_GOTO:      return "ui.goto";
        case CA_SPLITV:    return "panel.splitv";
        case CA_SPLITH:    return "panel.splith";
        case CA_BACK:      return "nav.back";
        case CA_FORWARD:   return "nav.forward";
        case CA_UP:        return "nav.up";
        case CA_COPYOTHER: return "file.copyother";
        case CA_MOVEOTHER: return "file.moveother";
        case CA_QUICKLOOK: return "file.quicklook";
        case CA_SAFERENAME: return "file.saferename";
        case CA_SUBFOLDERS: return "search.subfolders";
        case CA_GREP:       return "search.content";
        case CA_WEBUI:      return "ui.web";
        case CA_MEDIA_PLAY:    return "media.playpause";
        case CA_MEDIA_BACK:    return "media.back";
        case CA_MEDIA_FORWARD: return "media.forward";
        case CA_MEDIA_VOLUP:   return "media.volup";
        case CA_MEDIA_VOLDOWN: return "media.voldown";
        case CA_MEDIA_MUTE:    return "media.mute";
        default:           return NULL;
    }
}

static int cmd_bindable_index(int action) {
    const char *id = cmd_bind_id(action);
    if (!id) return -1;
    for (int i = 0; i < command_count(); i++)
        if (strcmp(g_commands[i].id, id) == 0) return i;
    return -1;
}

static const CmdEntry g_cmdlist[] = {
    { CC_QUICK, STR_CMDA_BOOKMARK, STR_CMDD_BOOKMARK, "", CA_BOOKMARK },
    { CC_QUICK, STR_CMDA_SELECTALL, STR_CMDD_SELECTALL, "Ctrl+A", CA_SELECTALL },
    { CC_QUICK, STR_CMDA_SELINVERT, STR_CMDD_SELINVERT, "", CA_APP(CMDA_SELECT_INVERT) },
    { CC_QUICK, STR_PATH_SUBFOLDERS, STR_CMDD_SUBFOLDERS, "Ctrl+E", CA_SUBFOLDERS },
    { CC_FOLDER, STR_CMD_GREP, STR_CMDD_GREP, "Ctrl+Maj+F", CA_GREP },
    { CC_FOLDER, STR_MENU_COPY, STR_CMDD_COPY, "Ctrl+C", CA_COPY },
    { CC_FOLDER, STR_MENU_CUT, STR_CMDD_CUT, "Ctrl+X", CA_CUT },
    { CC_FOLDER, STR_MENU_PASTE, STR_CMDD_PASTE, "Ctrl+V", CA_PASTE },
    { CC_FOLDER, STR_CMDA_PASTELNK, STR_CMDD_PASTELNK, "", CA_APP(CMDA_PASTE_SHORTCUT) },
    { CC_FOLDER, STR_CMDA_DUPLICATE, STR_CMDD_DUPLICATE, "", CA_APP(CMDA_DUPLICATE) },
    { CC_FOLDER, STR_CMP_TITLE, STR_CMP_DESC, "", CA_COMPARE },
    { CC_FOLDER, STR_MENU_DELETE, STR_CMDD_DELETE, "Suppr", CA_DELETE },
    { CC_FOLDER, STR_MENU_NEWDIR, STR_CMDD_NEWDIR, "Ctrl+Maj+N", CA_NEWDIR },
    { CC_FOLDER, STR_CMDA_REFRESH, STR_CMDD_REFRESH, "F5", CA_REFRESH },
    { CC_VIEW, STR_VIEW_XL, STR_CMDD_VIEW_XL, "Ctrl+Maj+6", CA_VIEW_XL },
    { CC_VIEW, STR_VIEW_L, STR_CMDD_VIEW_L, "Ctrl+Maj+5", CA_VIEW_L },
    { CC_VIEW, STR_VIEW_M, STR_CMDD_VIEW_M, "Ctrl+Maj+4", CA_VIEW_M },
    { CC_VIEW, STR_VIEW_COLUMNS, STR_CMDD_VIEW_COL, "Ctrl+Maj+3", CA_VIEW_COL },
    { CC_VIEW, STR_VIEW_LIST, STR_CMDD_VIEW_LIST, "Ctrl+Maj+2", CA_VIEW_LIST },
    { CC_VIEW, STR_VIEW_DETAILS, STR_CMDD_VIEW_DET, "Ctrl+Maj+1", CA_VIEW_DET },
    { CC_VIEW, STR_VIEW_MILLER, STR_CMDD_VIEW_MILLER, "Ctrl+Maj+7", CA_VIEW_MILLER },
    { CC_VIEW, STR_TREE_TOGGLE, STR_CMDD_TREE, "Ctrl+Espace", CA_TREE },
    { CC_VIEW, STR_TL_GROUPDATE, STR_CMDD_TIMELINE, "", CA_TIMELINE },
    { CC_VIEW, STR_TREEMAP, STR_CMDD_TREEMAP, "", CA_TREEMAP },
    { CC_PANELS, STR_CMD_COPYOTHER, STR_CMDD_COPYOTHER, "Ctrl+Maj+C", CA_COPYOTHER },
    { CC_PANELS, STR_CMD_MOVEOTHER, STR_CMDD_MOVEOTHER, "Ctrl+Maj+X", CA_MOVEOTHER },
    { CC_VIEW, STR_CMDA_SIDEBAR, STR_CMDD_SIDEBAR, "", CA_SIDEBAR },
    { CC_VIEW, STR_OPTL_HIDDEN_FILES, STR_CMDD_HIDDEN, "", CA_APP(CMDA_HIDDEN_TOGGLE) },
    { CC_VIEW, STR_CMDA_FONTUP, STR_CMDD_FONT, "", CA_APP(CMDA_FONT_UP) },
    { CC_VIEW, STR_CMDA_FONTDOWN, STR_CMDD_FONT, "", CA_APP(CMDA_FONT_DOWN) },
    { CC_VIEW, STR_CMDA_FONTRESET, STR_CMDD_FONT, "", CA_APP(CMDA_FONT_RESET) },
    { CC_VIEW, STR_CMDA_SPACEUP, STR_CMDD_SPACING, "", CA_APP(CMDA_SPACING_UP) },
    { CC_VIEW, STR_CMDA_SPACEDOWN, STR_CMDD_SPACING, "", CA_APP(CMDA_SPACING_DOWN) },
    { CC_SORT, STR_COL_NAME, STR_CMDD_SORT_NAME, "", CA_SORT_NAME },
    { CC_SORT, STR_COL_TYPE, STR_CMDD_SORT_TYPE, "", CA_SORT_TYPE },
    { CC_SORT, STR_COL_MODIFIED, STR_CMDD_SORT_DATE, "", CA_SORT_DATE },
    { CC_SORT, STR_COL_SIZE, STR_CMDD_SORT_SIZE, "", CA_SORT_SIZE },
    { CC_SORT, STR_CMDA_SORTREV, STR_CMDD_SORT_REV, "", CA_SORT_REV },
    { CC_INSPECTOR, STR_CMDA_INSPECTOR, STR_CMDD_INSPECTOR, "", CA_INSPECTOR },
    { CC_INSPECTOR, STR_CMD_QUICKLOOK, STR_CMDD_QUICKLOOK, "Maj+Espace", CA_QUICKLOOK },
    { CC_INSPECTOR, STR_CMD_MEDIA_PLAY,  STR_CMDD_MEDIA_PLAY,  "Ctrl+Maj+Espace", CA_MEDIA_PLAY },
    { CC_INSPECTOR, STR_CMD_MEDIA_BACK,  STR_CMDD_MEDIA_BACK,  "Ctrl+Maj+Gauche", CA_MEDIA_BACK },
    { CC_INSPECTOR, STR_CMD_MEDIA_FWD,   STR_CMDD_MEDIA_FWD,   "Ctrl+Maj+Droite", CA_MEDIA_FORWARD },
    { CC_INSPECTOR, STR_CMD_MEDIA_VOLUP, STR_CMDD_MEDIA_VOLUP, "Ctrl+Maj+Haut",   CA_MEDIA_VOLUP },
    { CC_INSPECTOR, STR_CMD_MEDIA_VOLDN, STR_CMDD_MEDIA_VOLDN, "Ctrl+Maj+Bas",    CA_MEDIA_VOLDOWN },
    { CC_INSPECTOR, STR_CMD_MEDIA_MUTE,  STR_CMDD_MEDIA_MUTE,  "Ctrl+Maj+M",      CA_MEDIA_MUTE },
    { CC_QUICK, STR_CMDA_UNDO, STR_CMDD_UNDO, "Ctrl+Z", CA_UNDO },
    { CC_QUICK, STR_CMDA_REDO, STR_CMDD_REDO, "Ctrl+Y", CA_REDO },
    { CC_PANELS, STR_CMDA_SPLITV, STR_CMDD_SPLITV, "F6", CA_SPLITV },
    { CC_PANELS, STR_CMDA_SPLITH, STR_CMDD_SPLITH, "Maj+F6", CA_SPLITH },
    { CC_PANELS, STR_CMDA_CLOSEPANEL, STR_CMDD_CLOSEPANEL, "", CA_CLOSEPANEL },
    { CC_PANELS, STR_CMDA_SEPL, STR_CMDD_SEPMOVE, "", CA_APP(CMDA_SPLIT_MOVE_LEFT) },
    { CC_PANELS, STR_CMDA_SEPR, STR_CMDD_SEPMOVE, "", CA_APP(CMDA_SPLIT_MOVE_RIGHT) },
    { CC_PANELS, STR_CMDA_SEPU, STR_CMDD_SEPMOVE, "", CA_APP(CMDA_SPLIT_MOVE_UP) },
    { CC_PANELS, STR_CMDA_SEPD, STR_CMDD_SEPMOVE, "", CA_APP(CMDA_SPLIT_MOVE_DOWN) },
    { CC_PANELS, STR_CMDA_EQUALIZE, STR_CMDD_EQUALIZE, "", CA_APP(CMDA_PANES_EQUALIZE) },
    { CC_TABS, STR_CMDA_NEWTAB, STR_CMDD_NEWTAB, "", CA_APP(CMDA_TAB_NEW) },
    { CC_TABS, STR_CMDA_CLOSETAB, STR_CMDD_CLOSETAB, "", CA_APP(CMDA_TAB_CLOSE) },
    { CC_TABS, STR_CMDA_TABREOPEN, STR_CMDD_TABREOPEN, "", CA_APP(CMDA_TAB_REOPEN) },
    { CC_TABS, STR_TABM_CLOSE_OTHERS, STR_CMDD_TABCLOSEOTHERS, "", CA_APP(CMDA_TAB_CLOSEOTHERS) },
    { CC_TABS, STR_CMDA_TABCLOSEALL, STR_CMDD_TABCLOSEALL, "", CA_APP(CMDA_TAB_CLOSEALL) },
    { CC_TABS, STR_CMDA_TABMOVEL, STR_CMDD_TABMOVE, "", CA_APP(CMDA_TAB_MOVE_LEFT) },
    { CC_TABS, STR_CMDA_TABMOVER, STR_CMDD_TABMOVE, "", CA_APP(CMDA_TAB_MOVE_RIGHT) },
    { CC_TABS, STR_CMDA_TABNEWWIN, STR_CMDD_TABNEWWIN, "", CA_APP(CMDA_TAB_NEWWINDOW) },
    { CC_GOTO, STR_CMDA_BACK, STR_CMDD_BACK, "", CA_BACK },
    { CC_GOTO, STR_CMDA_FORWARD, STR_CMDD_FORWARD, "", CA_FORWARD },
    { CC_GOTO, STR_CMDA_UP, STR_CMDD_UP, "", CA_UP },
    { CC_GOTO, STR_HAM_GOTO, STR_CMDD_GOTO, "Ctrl+P", CA_GOTO },
    { CC_OPTIONS, STR_CMDA_THEME, STR_CMDD_THEME, "Ctrl+T", CA_THEME },
    { CC_OPTIONS, STR_CMD_WEBUI, STR_CMDD_WEBUI, "", CA_WEBUI },
    { CC_RENAME, STR_MENU_RENAME, STR_CMDD_RENAME, "F2", CA_RENAME },
    { CC_RENAME, STR_SR_TITLE, STR_CMDD_SAFERENAME, "Ctrl+F2", CA_SAFERENAME },
    { CC_TEXT, STR_CMDA_COPYTEXT, STR_CMDD_COPYTEXT, "", CA_COPYTEXT },

};

// Description selon la langue active.
static const char *cmd_desc(const CmdEntry *e) { return tr(e->desc); }

// Id STABLE de n'importe quelle action de la palette (cle des gestes de souris dans le JSON) :
// celui de la commande remappable quand il existe, sinon un nom propre a la palette.
static const char *cmd_stable_id(int action) {
    const char *id = cmd_bind_id(action);
    if (id) return id;
    switch (action) {
        case CA_SIDEBAR:    return "ui.sidebar";
        case CA_SORT_NAME:  return "sort.name";
        case CA_SORT_TYPE:  return "sort.type";
        case CA_SORT_DATE:  return "sort.date";
        case CA_SORT_SIZE:  return "sort.size";
        case CA_SORT_REV:   return "sort.reverse";
        case CA_DIRORDER:   return "sort.dirorder";
        case CA_BOOKMARK:   return "nav.bookmark";
        case CA_INSPECTOR:  return "ui.inspector";
        case CA_CLOSEPANEL: return "panel.close";
        case CA_TIMELINE:   return "view.timeline";
        case CA_TREEMAP:    return "view.treemap";
        case CA_COPYTEXT:   return "text.copy";
        case CA_COMPARE:    return "folder.compare";
        default:            return NULL;
    }
}

static int cmd_entry_of_id(const char *id) {   // index dans g_cmdlist, -1 si inconnu
    if (!id || !id[0]) return -1;
    for (int i = 0; i < CMDLIST_N; i++) {
        const char *s = cmd_stable_id(g_cmdlist[i].action);
        if (s && strcmp(s, id) == 0) return i;
    }
    return -1;
}

// Choisir la commande du geste k : la palette devient la liste des commandes, focalisee sur
// celle qui est attribuee aujourd'hui (sa categorie depliee).
static void mpick_begin(int k, int is_new) {
    if (k < 0 || k >= g_mousebind_n) return;
    g_mpick = k; g_mpick_new = is_new; g_mcap = 0;
    g_cmd_query[0] = 0; g_cmd_caret = 0;
    int e = cmd_entry_of_id(g_mousebinds[k].cmd);
    if (e >= 0) g_cmd_expanded[g_cmdlist[e].cat] = 1;
    g_cmd_focus_code = e >= 0 ? e : CMDROW_NONE;
}

// Fin du choix (attribue ou abandonne) : retour sur la ligne du geste, categorie Souris.
static void mpick_end(void) {
    int k = g_mpick;
    // Combinaison tout juste ajoutee puis abandonnee sans commande : elle n'a rien a faire la.
    if (g_mpick_new && k >= MG_COUNT && k < g_mousebind_n && !g_mousebinds[k].cmd[0]) { mousebind_remove(k); k = -1; }
    g_mpick = -1; g_mpick_new = 0;
    g_cmd_query[0] = 0; g_cmd_caret = 0;
    g_cmd_expanded[CC_MOUSE] = 1;
    g_cmd_focus_code = k >= 0 ? -1 - k : CMDROW_ADD;
}

static void mpick_assign(const char *id) {
    if (g_mpick < 0 || g_mpick >= g_mousebind_n || !id) return;
    snprintf(g_mousebinds[g_mpick].cmd, sizeof(g_mousebinds[g_mpick].cmd), "%s", id);
    settings_mark_dirty();
    mpick_end();
}

// Entree ou clic sur une ligne de la palette. Pendant un choix de geste, une commande est
// ATTRIBUEE au lieu d'etre executee ; CMDROW_NIL = abandonner ce choix.
void cmd_row_activate(int code, HWND hwnd) {
    if (code == CMDROW_NIL)       { if (g_mpick >= 0) mpick_end(); }
    else if (code == CMDROW_ADD)  g_mcap = !g_mcap;   // re-clic = ne plus attendre
    else if (code == CMDROW_NONE) mpick_assign("");
    else if (code < 0 && code >= -MOUSEBIND_MAX) mpick_begin(-1 - code, 0);
    else if (code >= 0 && code < CMDLIST_N) {
        if (g_mpick >= 0) mpick_assign(cmd_stable_id(g_cmdlist[code].action));
        else { cmd_run(g_cmdlist[code].action, hwnd); g_cmd_open = 0; }
    }
    g_dirty = 1;
}

// =============================== § Ouverture, clavier, molette ============

void cmdpal_open(void) {
    g_cmd_open = 1; g_cmd_query[0] = 0; g_cmd_caret = 0; g_cmd_sel = 0;
    g_cmd_scroll = 0.0f; g_cmd_h = 0.0f; g_cmd_open_t = 0.0f; g_cmd_fresh = 1;
}

// Palette MODALE : fleches naviguent, Echap ferme ; la frappe (filtre) arrive par cmdpal_char.
void cmdpal_key(int vk, HWND hwnd) {
    switch (vk) {
        case VK_ESCAPE:   // attente d'un geste, puis choix de commande, puis la palette
            if (g_mcap)            g_mcap = 0;
            else if (g_mpick >= 0) cmd_row_activate(CMDROW_NIL, hwnd);
            else                   g_cmd_open = 0;
            break;
        case VK_UP:     if (g_cmd_sel > 0) g_cmd_sel--; break;
        case VK_DOWN:   if (g_cmd_sel < g_cmd_count - 1) g_cmd_sel++; break;
        case VK_PRIOR:  g_cmd_sel = g_cmd_sel - g_cmd_page < 0 ? 0 : g_cmd_sel - g_cmd_page; break;
        case VK_NEXT:   g_cmd_sel = g_cmd_sel + g_cmd_page > g_cmd_count - 1 ? g_cmd_count - 1 : g_cmd_sel + g_cmd_page;
                        if (g_cmd_sel < 0) g_cmd_sel = 0;
                        break;
        case VK_LEFT:   if (g_cmd_sel_cat >= 0 && g_cmd_sel_cat < 16) g_cmd_expanded[g_cmd_sel_cat] = 0; break;  // replier l'en-tete focalise
        case VK_RIGHT:  if (g_cmd_sel_cat >= 0 && g_cmd_sel_cat < 16) g_cmd_expanded[g_cmd_sel_cat] = 1; break;  // deplier
        case VK_RETURN:
            if (g_cmd_sel_cat >= 0 && g_cmd_sel_cat < 16) g_cmd_expanded[g_cmd_sel_cat] = !g_cmd_expanded[g_cmd_sel_cat];  // en-tete : plier/deplier
            else if (g_cmd_sel_code != CMDROW_NIL) cmd_row_activate(g_cmd_sel_code, hwnd);                           // commande : executer (ou attribuer)
            break;
        default: break;
    }
}

// La frappe alimente le champ de recherche (filtre).
void cmdpal_char(unsigned c) {
    if (c == '\b') {
        if (g_cmd_query[0]) { int p = utf8_prev(g_cmd_query, (int)strlen(g_cmd_query)); g_cmd_query[p] = 0; g_cmd_sel = 0; }
    } else if (c == 27) {
        g_cmd_open = 0;
    } else if (c >= 32 && c != 127 && (c < 0xD800 || c > 0xDFFF)) {
        utf8_insert_cp(g_cmd_query, (int)sizeof(g_cmd_query), (int)strlen(g_cmd_query), c);
        g_cmd_sel = 0;
    }
}

// La molette defile SA liste (jamais rien derriere). 1 = la liste a bouge.
int cmdpal_wheel(int delta) {
    if (!mouse_over_cmd()) return 0;
    scroll_wheel(&g_cmd_sv, delta, 44.0f * g_dpi_scale * 2.0f);
    return 1;
}

// Clic sur le bouton de DENSITE (traite a l'appui, AVANT le chrome qui volerait le clic du haut).
// 1 = le clic etait pour lui.
int cmdpal_click_density(void) {
    if (g_mouse_y >= (int)g_cmd_btn_y0 && g_mouse_y < (int)g_cmd_btn_y1 &&
        g_mouse_x >= (int)g_cmd_densex0 && g_mouse_x < (int)g_cmd_densex1) {
        g_cmd_dense = !g_cmd_dense;
        return 1;
    }
    return 0;
}

// CAPTURE de raccourci : PRIORITE ABSOLUE -- la palette reste ouverte pendant la capture et son
// clavier modal avalerait sinon la combinaison. Echap = annuler ; un modificateur seul est
// ignore (on attend la touche finale). 1 = touche consommee par la capture.
int cmdpal_capturing(void) { return g_rebind_cmd >= 0; }
int cmdpal_capture_key(int vk, int mods) {
    if (g_rebind_cmd >= 0 && !g_cmd_open) g_rebind_cmd = -1;   // palette fermee : capture annulee
    if (g_rebind_cmd < 0) return 0;
    if (vk == VK_ESCAPE) { g_rebind_cmd = -1; return 1; }
    if (vk != VK_CONTROL && vk != VK_SHIFT && vk != VK_MENU &&
        vk != VK_LWIN && vk != VK_RWIN && vk != VK_CAPITAL) {
        // Un CONFLIT n'est plus resolu d'office : les deux commandes gardent la combinaison, la
        // palette l'affiche en ROUGE avec une infobulle -- c'est l'utilisateur qui tranche
        // (retablir ou rebinder l'une des deux).
        g_commands[g_rebind_cmd].mods = mods;
        g_commands[g_rebind_cmd].vk   = vk;
        g_rebind_cmd = -1;
        settings_mark_dirty();
    }
    return 1;
}

// =============================== § Dessin ==================================

// Dessine la palette de commandes (categories) + traite la souris. Clavier dans window_proc.
int draw_cmd_popup(const Theme *th, int w, int h) {
    if (!g_cmd_open) {   // fermee (Echap, X, clic dehors...) : choix et attente de geste abandonnes
        if (g_mpick >= 0) mpick_end();
        g_mcap = 0; g_cmd_focus_code = CMDROW_NIL;
        return 0;
    }
    int   cnt = 0;
    float dpi = g_dpi_scale, lh = g_menu_font.line_height;
    float pad = UI_PAD_CARD * dpi;
    float searchh = UI_H_FIELD * dpi, footh = lh + 14.0f * dpi;       // champ compact
    float ic = (float)icons_size(), listgap = 4.0f * dpi;
    float hh  = (g_cmd_dense ? 28.0f : 32.0f) * dpi;            // hauteur en-tete (1 ligne)
    float chh = (g_cmd_dense ? 26.0f : 48.0f) * dpi;            // hauteur commande (2 lignes : titre + desc)

    float pw = 860.0f * dpi; if (pw > (float)w - 80.0f) pw = (float)w - 80.0f;   // largeur du popup
    float py = 48.0f * dpi;
    float px = ((float)w - pw) * 0.5f;
    // Version web (theme lit_soft) : la ligne courante en accent DOUX, son contenu garde ses
    // couleurs ; survol = simple voile ; en-tetes sans bande ; fond de fenetre assombri et champ
    // cercle d'accent, comme "Aller a".
    const int web = g_web_ui, soft = th->lit_soft;
    if (web) py = (float)h * 0.10f;
    Color litfill = soft ? th->accent_dim : th->accent;
    Color onlit   = soft ? th->accent : (Color){ 1, 1, 1, 1 };
    Color onlit_d = soft ? th->text_dim : (Color){ 1, 1, 1, 0.80f };

    // ACCORDEON : pour chaque categorie, un en-tete pliable ; si depliee, ses commandes (2 lignes).
    // Filtre actif -> liste PLATE des commandes correspondantes (sans en-tetes).
    struct CmdRow { int is_header; int cat; int cmd; };   // cmd = index dans g_cmdlist (si !is_header)
    // cmd < 0 : lignes de la categorie Souris (-1 - i = geste i, CMDROW_ADD) et CMDROW_NONE.
    struct CmdRow rows_[CMDCAT_N + CMDLIST_N + MOUSEBIND_MAX + 2];
    int n = 0;
    int filtering = g_cmd_query[0] != 0, picking = g_mpick >= 0;
    if (picking) rows_[n++] = (struct CmdRow){ 0, -1, CMDROW_NONE };   // en tete : retirer la commande
    if (filtering) {
        // Memes regles que la recherche de fichiers (casse ET accents) : "regler" trouve
        // "Regler" accentue, comme les lettres surlignees plus bas le montrent.
        for (int i = 0; i < CMDLIST_N; i++) {
            int lo, hi;
            if (smatch_find_range(tr(g_cmdlist[i].label_id), g_cmd_query, &lo, &hi) ||
                smatch_find_range(cmd_desc(&g_cmdlist[i]), g_cmd_query, &lo, &hi))
                rows_[n++] = (struct CmdRow){ 0, g_cmdlist[i].cat, i };
        }
        for (int i = 0; !picking && i < g_mousebind_n; i++) {
            char gl[64];
            mousebind_label(g_mousebinds[i].gesture, g_mousebinds[i].mods, gl, sizeof(gl));
            if (goto_ci_contains(gl, g_cmd_query)) rows_[n++] = (struct CmdRow){ 0, CC_MOUSE, -1 - i };
        }
    } else {
        for (int c = 0; c < CMDCAT_N; c++) {
            if (c == CC_MOUSE && picking) continue;   // on choisit une commande, pas un geste
            rows_[n++] = (struct CmdRow){ 1, c, -1 };
            if (!g_cmd_expanded[c]) continue;
            if (c == CC_MOUSE) {
                for (int i = 0; i < g_mousebind_n; i++) rows_[n++] = (struct CmdRow){ 0, c, -1 - i };
                rows_[n++] = (struct CmdRow){ 0, c, CMDROW_ADD };
            } else
                for (int i = 0; i < CMDLIST_N; i++) if (g_cmdlist[i].cat == c) rows_[n++] = (struct CmdRow){ 0, c, i };
        }
    }
    g_cmd_count = n;
    if (g_cmd_sel >= n) g_cmd_sel = n > 0 ? n - 1 : 0;
    if (g_cmd_sel < 0) g_cmd_sel = 0;
    if (g_cmd_fresh) { g_cmd_fresh = 0; g_cmd_sel = 0; }
    if (g_cmd_focus_code != CMDROW_NIL) {
        for (int k = 0; k < n; k++)
            if (!rows_[k].is_header && rows_[k].cmd == g_cmd_focus_code) { g_cmd_sel = k; break; }
        g_cmd_focus_code = CMDROW_NIL;
    }
    g_cmd_sel_cat = -1; g_cmd_sel_code = CMDROW_NIL;
    float totalH = 0.0f; for (int k = 0; k < n; k++) totalH += rows_[k].is_header ? hh : chh;

    // Hauteur cible = contenu exact, animee (comme Go To).
    float contentH = pad + searchh + listgap + totalH + 6.0f * dpi + footh;
    float maxH = (float)h - py - 16.0f * dpi;
    float targetH = contentH; if (targetH > maxH) targetH = maxH; if (targetH < 150.0f * dpi) targetH = 150.0f * dpi;
    if (g_cmd_h <= 0.0f) g_cmd_h = targetH;
    else if (ui_anim(&g_cmd_h, targetH, 21.0f, 0.5f)) g_dirty = 1;
    float ph = g_cmd_h;

    // Animation d'ouverture (fondu + glissement).
    float ao = popup_open_anim(&g_cmd_open_t, px, py, pw, ph);   // fondu + agrandissement (cf. popup_open_anim)
    g_cmd_rx = px; g_cmd_ry = py; g_cmd_rw = pw; g_cmd_rh = ph;

    if (web)   // le reste de la fenetre passe au second plan
        cnt += push_rect(&g_small_arena, 0, 0, (float)w, (float)h, 0.0f, 0.0f, 0.0f, 0.50f * ao, 0, 0, 0, (float)w, (float)h);
    cnt += push_card(&g_small_arena, th, &CARD_PALETTE, px, py, pw, ph, th->menu_bg, ao, 0, 0, (float)w, (float)h);

    float sx = px + pad, sy = py + pad, sw = pw - 2.0f * pad;

    // Barre du haut : loupe + champ + (a droite) bouton DENSITE puis bouton fermer (X).
    float btnw = UI_W_BTN_CARD * dpi, clusterx = sx + sw - 2.0f * btnw;
    // Memorise les rects des boutons -> clics traites dans WM_LBUTTONDOWN (avant le chrome).
    g_cmd_btn_y0 = sy; g_cmd_btn_y1 = sy + searchh;
    g_cmd_densex0 = clusterx;         g_cmd_densex1 = clusterx + btnw;
    {
        // Densite : compresse/agrandit la hauteur des lignes.
        if (button_icon(&g_small_arena, &g_menu_font, th, &BTN_CARD, clusterx, sy, btnw, searchh,
                        g_cmd_dense ? ICON_VIEWDET : ICON_VIEWLIST, 14.0f * dpi, 0, ao,
                        sx, sy, sw, searchh, &cnt, 0) & BTN_CLICKED) { g_cmd_dense = !g_cmd_dense; g_dirty = 1; }
    }
    {
        // Fermer (X).
        if (button_icon(&g_small_arena, &g_menu_font, th, &BTN_CARD_CLOSE, clusterx + btnw, sy, btnw, searchh,
                        ICON_WIN_CLOSE, 13.0f * dpi, 0, ao, sx, sy, sw, searchh, &cnt, 0) & BTN_CLICKED)
            { g_cmd_open = 0; g_dirty = 1; }
    }
    float fldw = clusterx - sx - 6.0f * dpi;
    ui_modal_field(sx, sy, fldw, searchh);      // -> I-beam au survol
    if (web) {   // le champ en vrai champ : cadre arrondi a l'accent
        float fr = 10.0f * dpi;
        cnt += push_ring4(&g_small_arena, sx, sy, fldw, searchh, COL(goa(th->accent, ao)),
                          fr, fr, fr, fr, 1.5f * dpi, px, py, pw, ph);
    }
    cnt += font_emit_icon_sized(&g_small_arena, &g_menu_font, ICON_M_SEARCH, sx + 4.0f * dpi, sy, 24.0f * dpi, searchh, 15.0f * dpi, COL(goa(th->text_dim, ao)), sx, sy, fldw, searchh);
    float tx = sx + 32.0f * dpi;
    char pickph[192];
    const char *prompt = tr(STR_CMD_PROMPT);
    if (picking) {   // le champ dit POUR QUEL geste on choisit
        char gl[64];
        mousebind_label(g_mousebinds[g_mpick].gesture, g_mousebinds[g_mpick].mods, gl, sizeof(gl));
        snprintf(pickph, sizeof(pickph), tr(STR_MOUSE_PICK), gl);
        prompt = pickph;
    }
    field_text(&g_small_arena, &g_menu_font, th, palette_field(&g_cmd_fld, g_cmd_query), g_cmd_query,
               prompt, tx, sy, sx + fldw - tx, searchh, FIELD_FOCUS, ao, sx, sy, fldw, searchh, &cnt);
    if (!web) { Color sl = th->text_faint; sl.a = 0.25f;
      cnt += push_rect(&g_small_arena, sx, sy + searchh, sw, 1.0f, COL(goa(sl, ao)), 0, px, py, pw, ph); }

    // Liste (accordeon, hauteurs variables -> defilement en PIXELS).
    float listy = sy + searchh + listgap, listh = py + ph - footh - listy;
    g_cmd_page = (int)(listh / chh) - 1; if (g_cmd_page < 1) g_cmd_page = 1;
    float seltop = 0.0f; for (int k = 0; k < g_cmd_sel && k < n; k++) seltop += rows_[k].is_header ? hh : chh;
    float selh = (g_cmd_sel < n) ? (rows_[g_cmd_sel].is_header ? hh : chh) : 0.0f;
    // Garde la selection visible quand ELLE bouge (clavier) -- pas a chaque frame, sinon
    // la molette serait annulee par ce recadrage (meme lecon que le Go To).
    { static int s_prev_sel = -999;
      if (g_cmd_sel != s_prev_sel) {
          g_cmd_scroll = scroll_reveal(g_cmd_scroll, listh, seltop, selh);
          s_prev_sel = g_cmd_sel;
      } }
    scroll_layout(&g_cmd_sv, &SCROLL_CARD, &g_cmd_scroll, px, listy, pw, listh, totalH);
    scroll_input(&g_cmd_sv, &SCROLL_CARD);   // glisser, clic sur la barre

    float bx0 = px + 5.0f * dpi, bw0 = pw - 10.0f * dpi, brnd = 5.0f * dpi * theme_round(th);
    if (g_cmd_sv.has_bar) bw0 -= scroll_gutter(&SCROLL_CARD);   // les lignes s'arretent AVANT la barre
    float y = listy - g_cmd_scroll;
    for (int k = 0; k < n; k++) {
        struct CmdRow *r = &rows_[k];
        float rh = r->is_header ? hh : chh;
        // Decoupe au rect de la LISTE : une ligne a moitie defilee ne deborde ni sur le champ
        // de recherche ni sur le pied.
        float cly = y > listy ? y : listy;
        float clh = (y + rh < listy + listh ? y + rh : listy + listh) - cly;
        if (y + rh > listy && y < listy + listh) {
            int hov = !scroll_is_dragging(&g_cmd_sv) &&
                      g_mouse_x >= (int)bx0 && g_mouse_x < (int)(bx0 + bw0) &&
                      g_mouse_y >= (int)y && g_mouse_y < (int)(y + rh);
            // Survol et focus clavier sont DISTINCTS : le focus (fleches) est la
            // bande accent pleine ; le survol est le voile clair des lignes de fichiers.
            int focused = (k == g_cmd_sel);
            if (focused) {
                if (r->is_header) g_cmd_sel_cat = r->cat;
                else g_cmd_sel_code = r->cmd;
            }
            float kcx0 = 0, kcx1 = 0, kcy0 = 0, kcy1 = 0;   // rect de la keycap (clic = rebind)
            float xbx0 = 0, xbx1 = 0, xby0 = 0, xby1 = 0;   // croix d'ANNULATION (capture en cours)
            float rvx0 = 0, rvx1 = 0, rvy0 = 0, rvy1 = 0;   // bouton RETABLIR (binding modifie)
            float mix0 = 0, mix1 = 0, miy0 = 0, miy1 = 0;   // geste : RETABLIR (1) ou RETIRER (2)
            int   mic = 0;
            int   kc_bind = -1;                              // commande remappable de la ligne

            if (r->is_header) {
                int exp = g_cmd_expanded[r->cat];
                if (focused) {
                    cnt += push_rect(&g_small_arena, bx0, y + 1.0f, bw0, rh - 2.0f, COL(goa(litfill, ao)), brnd, sx, listy, sw, listh);
                } else if (hov) {   // survol : meme voile clair qu'une ligne de fichier
                    Color he = soft ? th->hover : th->accent; if (!soft) he.a = 1.0f;
                    cnt += push_rect(&g_small_arena, bx0, y + 1.0f, bw0, rh - 2.0f, COL(goa(he, ao)), brnd, sx, listy, sw, listh);
                    cnt += push_rect(&g_small_arena, bx0 + 1.0f, y + 2.0f, bw0 - 2.0f, rh - 4.0f, COL(goa(soft ? (Color){ 0, 0, 0, 0 } : theme_hover_fill(th), ao)), brnd - 1.0f, sx, listy, sw, listh);
                } else if (!soft) {   // (version web : pas de bande au repos)
                    float a = 0.05f;
                    Color hb = { th->panel.r * (1 - a) + th->text.r * a, th->panel.g * (1 - a) + th->text.g * a, th->panel.b * (1 - a) + th->text.b * a, 1.0f };
                    cnt += push_rect(&g_small_arena, bx0, y + 1.0f, bw0, rh - 2.0f, COL(goa(hb, ao)), brnd, sx, listy, sw, listh);
                }
                Color hc = focused ? goa(onlit, ao) : goa(th->text_dim, ao);
                float chx = px + 12.0f * dpi;
                cnt += font_emit_icon_sized(&g_small_arena, &g_menu_font, exp ? ICON_CHEVRON_DOWN : ICON_CHEVRON_RIGHT, chx, y, 14.0f * dpi, rh, 11.0f * dpi, COL(hc), px, cly, pw, clh);
                cnt += font_emit_icon_sized(&g_small_arena, &g_menu_font, g_cmdcats[r->cat].icon, chx + 18.0f * dpi, y, ic, rh, ic, COL(hc), px, cly, pw, clh);
                cnt += font_emit_text(&g_small_arena, &g_menu_font, tr(g_cmdcats[r->cat].label_id), chx + 18.0f * dpi + ic + 6.0f * dpi, y + (rh - lh) * 0.5f, COL(hc), px, cly, pw, clh);
            } else if (r->cmd < 0) {
                // Lignes de la categorie Souris : un geste (titre) et sa commande (pilule a droite),
                // "Ajouter une combinaison..." ; pendant un choix, "Aucune commande".
                int bk = (r->cmd >= -MOUSEBIND_MAX) ? -1 - r->cmd : -1;
                if (bk >= g_mousebind_n) bk = -1;   // ligne retiree a l'instant (clic plus haut)
                if (focused) cnt += push_rect(&g_small_arena, bx0, y + 1.0f, bw0, rh - 2.0f, COL(goa(litfill, ao)), brnd, sx, listy, sw, listh);
                else if (hov) {
                    Color he = soft ? th->hover : th->accent; if (!soft) he.a = 1.0f;
                    cnt += push_rect(&g_small_arena, bx0, y + 1.0f, bw0, rh - 2.0f, COL(goa(he, ao)), brnd, sx, listy, sw, listh);
                    cnt += push_rect(&g_small_arena, bx0 + 1.0f, y + 2.0f, bw0 - 2.0f, rh - 4.0f, COL(goa(soft ? (Color){ 0, 0, 0, 0 } : theme_hover_fill(th), ao)), brnd - 1.0f, sx, listy, sw, listh);
                }
                char title[96], pill[96];
                const char *desc = "";
                int capture = 0;
                title[0] = 0; pill[0] = 0;
                if (bk >= 0) {
                    const MouseBind *mb = &g_mousebinds[bk];
                    mousebind_label(mb->gesture, mb->mods, title, sizeof(title));
                    int ce = cmd_entry_of_id(mb->cmd);
                    if (ce >= 0) { snprintf(pill, sizeof(pill), "%s", tr(g_cmdlist[ce].label_id)); desc = cmd_desc(&g_cmdlist[ce]); }
                    else snprintf(pill, sizeof(pill), "%s", mb->cmd[0] ? mb->cmd : tr(STR_MOUSE_NONE));
                } else if (r->cmd == CMDROW_ADD) {
                    snprintf(title, sizeof(title), "%s", tr(STR_MOUSE_ADD));
                    capture = g_mcap;
                    desc = tr(capture ? STR_MOUSE_PRESS : STR_MOUSE_ADD_DESC);
                    if (capture) snprintf(pill, sizeof(pill), "\xE2\x80\xA6");
                } else snprintf(title, sizeof(title), "%s", tr(STR_MOUSE_NONE));
                Color tt = goa(focused ? onlit : th->text, ao);
                Color dd = goa(focused ? onlit_d : th->text_faint, ao);
                float ix = px + 30.0f * dpi;
                if (g_cmd_dense || !desc[0]) {   // sans description (aucune commande) : titre centre
                    cnt += font_emit_text(&g_small_arena, &g_menu_font, (g_cmd_dense && capture) ? desc : title, ix, y + (rh - lh) * 0.5f, COL(tt), px, cly, pw, clh);
                } else {
                    cnt += font_emit_text(&g_small_arena, &g_menu_font, title, ix, y + 6.0f * dpi, COL(tt), px, cly, pw, clh);
                    cnt += font_emit_text(&g_small_arena, &g_menu_font, desc, ix, y + 6.0f * dpi + lh + 1.0f * dpi, COL(dd), px, cly, pw, clh);
                }
                if (pill[0]) {   // meme pilule que la keycap d'un raccourci ; accent pendant l'attente
                    float kw = font_text_width(&g_menu_font, pill) + 12.0f * dpi, kh = lh + 4.0f * dpi;
                    float kx = bx0 + bw0 - kw - 12.0f * dpi, ky = y + (rh - kh) * 0.5f;
                    Color kb, kf, kt;
                    if (capture) { kb = goa(th->accent, ao); kf = kb; kt = goa((Color){ 1, 1, 1, 1 }, ao); }
                    else {
                        kb = (focused && !soft) ? goa((Color){ 1, 1, 1, 0.85f }, ao) : (Color){ th->text_faint.r, th->text_faint.g, th->text_faint.b, 0.55f * ao };
                        kf = (focused && !soft) ? goa(th->accent, ao) : goa(th->panel, ao);
                        kt = (focused && !soft) ? goa((Color){ 1, 1, 1, 1 }, ao) : goa(th->text_dim, ao);
                    }
                    cnt += push_rect_outlined(&g_small_arena, kx, ky, kw, kh, kb, kf, 4.0f, px, cly, pw, clh);
                    cnt += font_emit_text(&g_small_arena, &g_menu_font, pill, kx + 6.0f * dpi, y + (rh - lh) * 0.5f, COL(kt), px, cly, pw, clh);
                    // Geste nu detourne de sa commande d'usine : RETABLIR. Combinaison ajoutee : RETIRER.
                    if (bk >= 0 && bk < MG_COUNT && strcmp(g_mousebinds[bk].cmd, mousebind_default(bk)) != 0) mic = 1;
                    else if (bk >= MG_COUNT) mic = 2;
                    if (mic) {
                        float rs = 16.0f * dpi, rx2 = kx - rs - 8.0f * dpi, ry2 = y + (rh - rs) * 0.5f;
                        mix0 = rx2; mix1 = rx2 + rs; miy0 = ry2; miy1 = ry2 + rs;
                        int rhov2 = g_mouse_x >= (int)rx2 && g_mouse_x < (int)(rx2 + rs) &&
                                    g_mouse_y >= (int)ry2 && g_mouse_y < (int)(ry2 + rs);
                        Color rc2 = rhov2 ? (focused && !soft ? (Color){ 1, 1, 1, 1 } : th->text)
                                          : (focused && !soft ? (Color){ 1, 1, 1, 0.75f } : th->text_dim);
                        if (mic == 1)
                            cnt += font_emit_icon_sized(&g_small_arena, &g_menu_font, 0xE7A7 /* Undo */,
                                        rx2, ry2, rs, rs, 13.0f * dpi, COL(goa(rc2, ao)), px, cly, pw, clh);
                        else
                            cnt += draw_cross_icon(&g_small_arena, rx2 + rs * 0.5f, ry2 + rs * 0.5f, goa(rc2, ao), px, cly, pw, clh);
                    }
                }
            } else {
                const CmdEntry *e = &g_cmdlist[r->cmd];
                // Raccourci AFFICHE : celui, VIVANT, de g_commands pour les actions remappables
                // ("+" si deliee, "..." pendant la capture) ; sinon le texte statique de la table.
                int bind_i = cmd_bindable_index(e->action);
                char scbuf[40];
                const char *sc = e->sc;
                // Espace seul ouvre l'inspecteur, en dur (pas une commande) : nom de touche traduit.
                if (e->action == CA_INSPECTOR) sc = tr(STR_KEY_SPACE);
                if (bind_i >= 0) {
                    if (g_rebind_cmd == bind_i)
                        sc = tr(STR_KEY_PRESS);
                    else {
                        command_shortcut(&g_commands[bind_i], scbuf, sizeof(scbuf));
                        sc = scbuf[0] ? scbuf : "+";
                    }
                }
                if (focused) cnt += push_rect(&g_small_arena, bx0, y + 1.0f, bw0, rh - 2.0f, COL(goa(litfill, ao)), brnd, sx, listy, sw, listh);
                else if (hov) {   // survol : voile #99DEF8 + contour accent (comme un fichier)
                    Color he = soft ? th->hover : th->accent; if (!soft) he.a = 1.0f;
                    cnt += push_rect(&g_small_arena, bx0, y + 1.0f, bw0, rh - 2.0f, COL(goa(he, ao)), brnd, sx, listy, sw, listh);
                    cnt += push_rect(&g_small_arena, bx0 + 1.0f, y + 2.0f, bw0 - 2.0f, rh - 4.0f, COL(goa(soft ? (Color){ 0, 0, 0, 0 } : theme_hover_fill(th), ao)), brnd - 1.0f, sx, listy, sw, listh);
                }
                Color tt = goa(focused ? onlit : th->text, ao);
                Color dd = goa(focused ? onlit_d : th->text_faint, ao);
                // Lettres tapees en couleur (titre et description), comme dans "Aller a" : on voit
                // pourquoi une commande est sortie, surtout quand c'est sa description qui repond.
                Color hlc = goa(hl_letters(th, focused), ao);
                const char *q = filtering ? g_cmd_query : NULL;
                float ix = px + 30.0f * dpi;
                if (g_cmd_dense) {
                    emit_text_hl(&g_menu_font, tr(e->label_id), ix, y + (rh - lh) * 0.5f, tt, hlc, q, px, cly, pw, clh);
                } else {
                    emit_text_hl(&g_menu_font, tr(e->label_id), ix, y + 6.0f * dpi, tt, hlc, q, px, cly, pw, clh);
                    emit_text_hl(&g_menu_font, cmd_desc(e), ix, y + 6.0f * dpi + lh + 1.0f * dpi, dd, hlc, q, px, cly, pw, clh);
                }
                // Keycap du raccourci (a droite). Etats : CAPTURE (pilule accent "Appuyez
                // sur une touche" + croix rouge d'annulation), CONFLIT (pilule ROUGE +
                // infobulle au survol), normal. Binding != defaut -> bouton RETABLIR a gauche.
                if (sc[0]) {
                    int capturing = (bind_i >= 0 && g_rebind_cmd == bind_i);
                    int conflict  = (bind_i >= 0 && !capturing && command_conflicts(bind_i) >= 0);
                    float xw = capturing ? 22.0f * dpi : 0.0f;
                    float kw = font_text_width(&g_menu_font, sc) + 12.0f * dpi, kh = lh + 4.0f * dpi;
                    float kx = bx0 + bw0 - kw - 12.0f * dpi - xw, ky = y + (rh - kh) * 0.5f;
                    kcx0 = kx; kcx1 = kx + kw; kcy0 = ky; kcy1 = ky + kh;
                    Color kb, kf, kt;
                    Color red = { 0.85f, 0.30f, 0.25f, 1.0f };
                    if (capturing)     { kb = goa(th->accent, ao); kf = goa(th->accent, ao); kt = goa((Color){ 1, 1, 1, 1 }, ao); }
                    else if (conflict) { kb = goa(red, ao);        kf = goa(red, ao);        kt = goa((Color){ 1, 1, 1, 1 }, ao); }
                    else {
                        kb = (focused && !soft) ? goa((Color){ 1, 1, 1, 0.85f }, ao) : (Color){ th->text_faint.r, th->text_faint.g, th->text_faint.b, 0.55f * ao };
                        kf = (focused && !soft) ? goa(th->accent, ao) : goa(th->panel, ao);   // focus : interieur = l'accent de la bande
                        kt = (focused && !soft) ? goa((Color){ 1, 1, 1, 1 }, ao) : goa(th->text_dim, ao);
                    }
                    cnt += push_rect_outlined(&g_small_arena, kx, ky, kw, kh, kb, kf, 4.0f, px, cly, pw, clh);
                    cnt += font_emit_text(&g_small_arena, &g_menu_font, sc, kx + 6.0f * dpi, y + (rh - lh) * 0.5f, COL(kt), px, cly, pw, clh);
                    if (capturing) {   // croix rouge : ANNULER la capture (binding inchange)
                        float xs = 18.0f * dpi;
                        float xb = kcx1 + 4.0f * dpi, xy2 = y + (rh - xs) * 0.5f;
                        xbx0 = xb; xbx1 = xb + xs; xby0 = xy2; xby1 = xy2 + xs;
                        cnt += push_rect(&g_small_arena, xb, xy2, xs, xs, COL(goa(red, ao)), 4.0f, px, cly, pw, clh);
                        draw_cross_icon(&g_small_arena, xb + xs * 0.5f, xy2 + xs * 0.5f,
                                        goa((Color){ 1, 1, 1, 1 }, ao), px, cly, pw, clh);
                    }
                    if (bind_i >= 0 && !capturing) {   // binding MODIFIE : bouton "retablir le defaut"
                        int dm, dv;
                        command_default(bind_i, &dm, &dv);
                        if (dm != g_commands[bind_i].mods || dv != g_commands[bind_i].vk) {
                            float rs = 16.0f * dpi;
                            float rx2 = kcx0 - rs - 8.0f * dpi, ry2 = y + (rh - rs) * 0.5f;
                            rvx0 = rx2; rvx1 = rx2 + rs; rvy0 = ry2; rvy1 = ry2 + rs;
                            int rhov2 = g_mouse_x >= (int)rx2 && g_mouse_x < (int)(rx2 + rs) &&
                                        g_mouse_y >= (int)ry2 && g_mouse_y < (int)(ry2 + rs);
                            Color rc2 = rhov2 ? (focused && !soft ? (Color){ 1, 1, 1, 1 } : th->text)
                                              : (focused && !soft ? (Color){ 1, 1, 1, 0.75f } : th->text_dim);
                            cnt += font_emit_icon_sized(&g_small_arena, &g_menu_font, 0xE7A7 /* Undo */,
                                        rx2, ry2, rs, rs, 13.0f * dpi, COL(goa(rc2, ao)), px, cly, pw, clh);
                        }
                    }
                    if (conflict && g_mouse_x >= (int)kcx0 && g_mouse_x < (int)kcx1 &&
                        g_mouse_y >= (int)kcy0 && g_mouse_y < (int)kcy1) {   // infobulle : avec QUOI ?
                        int other = command_conflicts(bind_i);
                        char tipb[160];
                        snprintf(tipb, sizeof(tipb), "%s %s",
                                 tr(STR_KEY_CONFLICT),
                                 tr(g_commands[other].label));
                        float tw2 = font_text_width(&g_menu_font, tipb) + 16.0f * dpi, th3 = lh + 8.0f * dpi;
                        float tx2 = kcx1 - tw2; if (tx2 < px + 8.0f) tx2 = px + 8.0f;
                        float ty2 = ky - th3 - 4.0f * dpi;
                        cnt += push_card(&g_small_arena, th, &CARD_TIP, tx2, ty2, tw2, th3, th->menu_bg, ao, 0, 0, (float)w, (float)h);
                        cnt += font_emit_text(&g_small_arena, &g_menu_font, tipb, tx2 + 8.0f * dpi, ty2 + (th3 - lh) * 0.5f, COL(goa(th->text, ao)), 0, 0, (float)w, (float)h);
                    }
                }
                kc_bind = bind_i;
            }
            if (hov && g_click) {
                if (r->is_header) { g_cmd_expanded[r->cat] = !g_cmd_expanded[r->cat]; g_dirty = 1; }
                else if (r->cmd < 0 && mic && g_mouse_x >= (int)mix0 && g_mouse_x < (int)mix1 &&
                         g_mouse_y >= (int)miy0 && g_mouse_y < (int)miy1) {
                    int bk = -1 - r->cmd;
                    if (mic == 1) snprintf(g_mousebinds[bk].cmd, sizeof(g_mousebinds[bk].cmd), "%s", mousebind_default(bk));
                    else          mousebind_remove(bk);
                    settings_mark_dirty();
                    g_dirty = 1;
                }
                else if (r->cmd < 0 || g_mpick >= 0) cmd_row_activate(r->cmd, g_hwnd);   // choix : attribuer
                else if (kc_bind >= 0 && g_rebind_cmd == kc_bind && xbx1 > xbx0 &&
                         g_mouse_x >= (int)xbx0 && g_mouse_x < (int)xbx1 &&
                         g_mouse_y >= (int)xby0 && g_mouse_y < (int)xby1) {
                    g_rebind_cmd = -1;        // croix : ANNULER la capture (binding inchange)
                    g_dirty = 1;
                }
                else if (kc_bind >= 0 && rvx1 > rvx0 &&
                         g_mouse_x >= (int)rvx0 && g_mouse_x < (int)rvx1 &&
                         g_mouse_y >= (int)rvy0 && g_mouse_y < (int)rvy1) {
                    int dm, dv;               // RETABLIR le raccourci d'usine
                    command_default(kc_bind, &dm, &dv);
                    g_commands[kc_bind].mods = dm;
                    g_commands[kc_bind].vk   = dv;
                    settings_mark_dirty();
                    g_dirty = 1;
                }
                else if (kc_bind >= 0 && kcx1 > kcx0 &&
                         g_mouse_x >= (int)kcx0 && g_mouse_x < (int)kcx1 &&
                         g_mouse_y >= (int)kcy0 && g_mouse_y < (int)kcy1) {
                    g_rebind_cmd = (g_rebind_cmd == kc_bind) ? -1 : kc_bind;   // re-clic = annuler
                    g_dirty = 1;
                }
                else              cmd_row_activate(r->cmd, g_hwnd);
            }
        }
        y += rh;
    }

    // Barre de defilement dans SA gouttiere.
    scroll_draw(&g_small_arena, th, &SCROLL_CARD, &g_cmd_sv, ao, px, listy, pw, listh, &cnt);

    // Pied : keycaps Haut/Bas, Entree, Echap.
    float footy0 = py + ph - footh;
    { Color sl = th->text_faint; sl.a = 0.22f; cnt += push_rect(&g_small_arena, px + 1.0f, footy0, pw - 2.0f, 1.0f, COL(goa(sl, ao)), 0, px, py, pw, ph); }
    struct { int cap; const char *s; float gap; } toks[] = {
        { 1, tr(STR_KEY_UP), 5.0f * dpi }, { 1, tr(STR_KEY_DOWN), 8.0f * dpi }, { 0, tr(STR_K_NAV), 18.0f * dpi },
        { 1, tr(STR_KEY_ENTER), 8.0f * dpi }, { 0, tr(STR_K_USE), 18.0f * dpi },
        { 1, tr(STR_KEY_ESC), 8.0f * dpi }, { 0, tr(STR_K_CLOSE), 0.0f },
    };
    int ntok = (int)(sizeof(toks) / sizeof(toks[0]));
    float capvpad = 12.0f * dpi, caph = lh + 4.0f * dpi, total = 0.0f;
    for (int t = 0; t < ntok; t++) { float tw = font_text_width(&g_menu_font, toks[t].s); total += (toks[t].cap ? tw + capvpad : tw) + toks[t].gap; }
    float fx = sx + (sw - total) * 0.5f; if (fx < sx) fx = sx;
    float capy = footy0 + (footh - caph) * 0.5f, ty = footy0 + (footh - lh) * 0.5f;
    Color fc = goa(th->text_faint, ao);
    for (int t = 0; t < ntok; t++) {
        float tw = font_text_width(&g_menu_font, toks[t].s);
        if (toks[t].cap) {
            float capw = tw + capvpad; Color ke = th->text_faint; ke.a = 0.55f;
            cnt += push_rect_outlined(&g_small_arena, fx, capy, capw, caph, goa(ke, ao), goa(th->panel, ao), 4.0f, px, py, pw, ph);
            cnt += font_emit_text(&g_small_arena, &g_menu_font, toks[t].s, fx + capvpad * 0.5f, ty, COL(goa(th->text_dim, ao)), px, py, pw, ph);
            fx += capw + toks[t].gap;
        } else { cnt += font_emit_text(&g_small_arena, &g_menu_font, toks[t].s, fx, ty, COL(fc), px, py, pw, ph); fx += tw + toks[t].gap; }
    }
    return cnt;
}

// =============================== § Gestes de souris ========================

// Geste de souris : la commande attribuee dans la palette. Si la ligne "Ajouter une
// combinaison..." attend, le geste EST la reponse : il devient une ligne dont on choisit la commande.
int mouse_gesture(int gesture, int mods, HWND hwnd) {
    if (g_cmd_open && g_mcap) {
        g_mcap = 0;
        int had = mousebind_find(gesture, mods) >= 0;
        int k = mousebind_add(gesture, mods);
        if (k >= 0) mpick_begin(k, !had);
        g_dirty = 1;
        return 1;
    }
    int k = mousebind_find(gesture, mods);
    int e = k >= 0 ? cmd_entry_of_id(g_mousebinds[k].cmd) : -1;
    if (e < 0) return 0;
    cmd_run(g_cmdlist[e].action, hwnd);
    return 1;
}
