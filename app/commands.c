// app/commands.c — commandes / raccourcis clavier. Extrait de main.c. Code VERBATIM ; voir commands.h.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include "commands.h"
#include "app.h"
#include "ui_state.h"
#include "i18n.h"

static void cmd_set_view_zoom(int pct);   // defini plus bas (a besoin de P / view_zoom)
static void cmd_tree_toggle(int unused);  // plie/deplie le dossier focus (mode arbre Details)
static void cmd_app(int what) { command_app_action(what); }   // relais vers main.c (etats internes)

// Table des commandes. ORDRE = celui des lignes du popup "taille d'affichage" (XL..Details),
// pour que la ligne r du popup corresponde a g_commands[r].
Command g_commands[] = {
    { "view.xlarge",  STR_VIEW_XL,      MODK_CTRL | MODK_SHIFT, '6', cmd_set_view_zoom, 100 },
    { "view.large",   STR_VIEW_L,       MODK_CTRL | MODK_SHIFT, '5', cmd_set_view_zoom, 65  },
    { "view.medium",  STR_VIEW_M,       MODK_CTRL | MODK_SHIFT, '4', cmd_set_view_zoom, 30  },
    { "view.columns", STR_VIEW_COLUMNS, MODK_CTRL | MODK_SHIFT, '3', cmd_set_view_zoom, 20  },
    { "view.list",    STR_VIEW_LIST,    MODK_CTRL | MODK_SHIFT, '2', cmd_set_view_zoom, 10  },
    { "view.details", STR_VIEW_DETAILS, MODK_CTRL | MODK_SHIFT, '1', cmd_set_view_zoom, 0   },
    // Arbre : plier/deplier le dossier focus EN PLACE (le double-clic, lui, ENTRE dans le dossier).
    { "tree.toggle",  STR_TREE_TOGGLE,  MODK_CTRL, VK_SPACE, cmd_tree_toggle, 0 },
    // Operations fichiers (migrees des `if` en dur de WM_KEYDOWN -> desormais remappables).
    { "file.copy",    STR_MENU_COPY,     MODK_CTRL, 'C',                 cmd_app, CMDA_OP_COPY },
    { "file.cut",     STR_MENU_CUT,      MODK_CTRL, 'X',                 cmd_app, CMDA_OP_CUT },
    { "file.paste",   STR_MENU_PASTE,    MODK_CTRL, 'V',                 cmd_app, CMDA_OP_PASTE },
    { "file.delete",  STR_MENU_DELETE,   0,         VK_DELETE,           cmd_app, CMDA_OP_DELETE },
    { "file.rename",  STR_MENU_RENAME,   0,         VK_F2,               cmd_app, CMDA_RENAME },
    { "file.newdir",  STR_MENU_NEWDIR,   MODK_CTRL | MODK_SHIFT, 'N',    cmd_app, CMDA_NEW_FOLDER },
    { "sel.all",      STR_CMDA_SELECTALL, MODK_CTRL, 'A',                cmd_app, CMDA_SELECT_ALL },
    { "view.refresh", STR_CMDA_REFRESH,  0,         VK_F5,               cmd_app, CMDA_OP_REFRESH },
    // UI / popups / theme.
    { "ui.theme",     STR_CMDA_THEME,    MODK_CTRL, 'T',                 cmd_app, CMDA_THEME_NEXT },
    { "ui.options",   STR_HAM_OPTIONS,   MODK_CTRL, VK_OEM_COMMA,        cmd_app, CMDA_OPEN_OPTIONS },
    { "ui.palette",   STR_HAM_COMMANDS,  MODK_CTRL | MODK_SHIFT, 'P',    cmd_app, CMDA_OPEN_PALETTE },
    { "ui.goto",      STR_HAM_GOTO,      MODK_CTRL, 'P',                 cmd_app, CMDA_OPEN_GOTO },
    // Panneaux.
    { "panel.splitv", STR_CMDA_SPLITV,   0,          VK_F6,              cmd_app, CMDA_SPLIT_V },
    { "panel.splith", STR_CMDA_SPLITH,   MODK_SHIFT, VK_F6,              cmd_app, CMDA_SPLIT_H },
    // Navigation (nouveaux defauts, parite Explorateur : Alt+fleches).
    { "nav.back",     STR_CMDA_BACK,     MODK_ALT, VK_LEFT,              cmd_app, CMDA_NAV_BACK },
    { "nav.forward",  STR_CMDA_FORWARD,  MODK_ALT, VK_RIGHT,             cmd_app, CMDA_NAV_FORWARD },
    { "nav.up",       STR_CMDA_UP,       MODK_ALT, VK_UP,                cmd_app, CMDA_NAV_UP },
    // Double panneau (facon commander) : la selection part vers le dossier de l'AUTRE panneau.
    { "file.copyother", STR_CMD_COPYOTHER, MODK_CTRL | MODK_SHIFT, 'C',   cmd_app, CMDA_COPY_OTHER },
    { "file.moveother", STR_CMD_MOVEOTHER, MODK_CTRL | MODK_SHIFT, 'X',   cmd_app, CMDA_MOVE_OTHER },
    // Rotation de la VUE dans l'apercu. Ctrl+R aurait ete le choix naturel, mais il sert deja
    // d'alternative historique a "actualiser". R et L restent des reperes anglais dans une
    // interface bilingue -- c'est assume : le libelle traduit porte la decouverte, et ces deux
    // raccourcis sont remappables comme les autres.
    { "view.rotatecw",  STR_CMDA_ROTATE_CW,  MODK_CTRL | MODK_SHIFT, 'R', cmd_app, CMDA_ROTATE_CW },
    { "view.rotateccw", STR_CMDA_ROTATE_CCW, MODK_CTRL | MODK_SHIFT, 'L', cmd_app, CMDA_ROTATE_CCW },
    // Rangement a la main. Ctrl plutot qu'Alt : Alt+fleches est deja la navigation, et les
    // fleches seules deplacent la selection -- ici c'est l'ELEMENT qui se deplace, pas le focus.
    { "order.up",     STR_CMDA_ORDER_UP,   MODK_CTRL, VK_UP,   cmd_app, CMDA_ORDER_UP },
    { "order.down",   STR_CMDA_ORDER_DOWN, MODK_CTRL, VK_DOWN, cmd_app, CMDA_ORDER_DOWN },
};
#define N_COMMANDS ((int)(sizeof(g_commands) / sizeof(g_commands[0])))

// Alternatives historiques de Windows, hors rebind (cf. commands.h).
static const CommandAlias g_aliases[] = {
    { MODK_CTRL,  VK_INSERT, CMDA_OP_COPY },
    { MODK_SHIFT, VK_INSERT, CMDA_OP_PASTE },
    { MODK_SHIFT, VK_DELETE, CMDA_OP_CUT },
    { MODK_CTRL,  'R',       CMDA_OP_REFRESH },
};
#define N_ALIASES ((int)(sizeof(g_aliases) / sizeof(g_aliases[0])))

// Declenche la commande dont le raccourci EFFECTIF == (mods, vk). Renvoie 1 si trouvee.
int command_dispatch(int mods, int vk) {
    for (int i = 0; i < N_COMMANDS; i++)
        if (g_commands[i].vk == vk && g_commands[i].mods == mods) {
            g_commands[i].run(g_commands[i].arg);
            return 1;
        }
    // Les alternatives passent APRES : un rebind sur la meme combinaison garde la priorite.
    for (int i = 0; i < N_ALIASES; i++)
        if (g_aliases[i].vk == vk && g_aliases[i].mods == mods) {
            command_app_action(g_aliases[i].action);
            return 1;
        }
    return 0;
}
int command_count(void) { return N_COMMANDS; }

// --- Raccourcis d'usine (pour "retablir") : copies AVANT que le JSON ne surcharge la table.
static int s_def_mods[64], s_def_vk[64];
static int s_def_snapped = 0;

void command_snapshot_defaults(void) {
    if (s_def_snapped) return;
    for (int i = 0; i < N_COMMANDS && i < 64; i++) {
        s_def_mods[i] = g_commands[i].mods;
        s_def_vk[i]   = g_commands[i].vk;
    }
    s_def_snapped = 1;
}

void command_default(int i, int *mods, int *vk) {
    if (!s_def_snapped || i < 0 || i >= N_COMMANDS || i >= 64) { *mods = 0; *vk = 0; return; }
    *mods = s_def_mods[i];
    *vk   = s_def_vk[i];
}

int command_conflicts(int i) {
    if (i < 0 || i >= N_COMMANDS || g_commands[i].vk == 0) return -1;
    for (int k = 0; k < N_COMMANDS; k++)
        if (k != i && g_commands[k].vk == g_commands[i].vk && g_commands[k].mods == g_commands[i].mods)
            return k;
    return -1;
}

// Formate le raccourci ("Ctrl + Maj + 1") dans out. "" si la commande est DELIEE (vk=0).
void command_shortcut(const Command *c, char *out, int cap) {
    int n = 0; out[0] = 0;
    if (c->vk == 0) return;   // deliee (raccourci retire suite a un conflit de rebind)
    if (c->mods & MODK_CTRL)  n += snprintf(out + n, (size_t)(cap - n), "Ctrl + ");
    if (c->mods & MODK_SHIFT) n += snprintf(out + n, (size_t)(cap - n), "Maj + ");
    if (c->mods & MODK_ALT)   n += snprintf(out + n, (size_t)(cap - n), "Alt + ");
    char k = (char)c->vk;
    if ((k >= '0' && k <= '9') || (k >= 'A' && k <= 'Z')) snprintf(out + n, (size_t)(cap - n), "%c", k);
    else if (c->vk >= VK_F1 && c->vk <= VK_F24) snprintf(out + n, (size_t)(cap - n), "F%d", c->vk - VK_F1 + 1);
    else if (c->vk == VK_SPACE)  snprintf(out + n, (size_t)(cap - n), "Espace");
    else if (c->vk == VK_RETURN) snprintf(out + n, (size_t)(cap - n), "Entrée");
    else if (c->vk == VK_TAB)    snprintf(out + n, (size_t)(cap - n), "Tab");
    else if (c->vk == VK_DELETE) snprintf(out + n, (size_t)(cap - n), "Suppr");
    else if (c->vk == VK_BACK)   snprintf(out + n, (size_t)(cap - n), "Ret. arr.");
    else if (c->vk == VK_UP)     snprintf(out + n, (size_t)(cap - n), "Haut");
    else if (c->vk == VK_DOWN)   snprintf(out + n, (size_t)(cap - n), "Bas");
    else if (c->vk == VK_LEFT)   snprintf(out + n, (size_t)(cap - n), "Gauche");
    else if (c->vk == VK_RIGHT)  snprintf(out + n, (size_t)(cap - n), "Droite");
    else if (c->vk == VK_OEM_COMMA)  snprintf(out + n, (size_t)(cap - n), ",");
    else if (c->vk == VK_OEM_PERIOD) snprintf(out + n, (size_t)(cap - n), ".");
    else snprintf(out + n, (size_t)(cap - n), "?");
}

static void cmd_set_view_zoom(int pct) { P->view_zoom = pct; }   // bascule de mode = changer le zoom

// Commande "tree.toggle" : plie/deplie le dossier actuellement focus (mode arbre Details).
// Pose juste la demande differee (consommee apres le build, comme un clic sur le chevron).
static void cmd_tree_toggle(int unused) {
    (void)unused;
    if (!P->disp_active) return;
    int di = P->selected;
    if (di < 0 || di >= P->disp_count) return;
    DispRow *dr = &P->disp[di];
    if (!dr->is_dir) return;
    snprintf(g_tree_toggle_path, sizeof(g_tree_toggle_path), "%s", dr->path);
}
