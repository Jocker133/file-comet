// app/commands.c — commandes / raccourcis clavier. Extrait de main.c. Code VERBATIM ; voir commands.h.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "commands.h"
#include "app.h"
#include "ui_state.h"
#include "i18n.h"
#include "fileactions.h" // tag_toggle_rank
#include "inspector.h"   // inspector_media_active : les raccourcis media ne prennent la touche
                         // que s'il y a quelque chose a lire

static void cmd_set_view_zoom(int pct);   // defini plus bas (a besoin de P / view_zoom)
static void cmd_tree_toggle(int unused);  // plie/deplie le dossier focus (mode arbre Details)
static void cmd_toggle_miller(int unused);   // vue en cascade : entre / sort
static void cmd_app(int what) { command_app_action(what); }   // relais vers main.c (etats internes)
static void cmd_tag(int rank) { tag_toggle_rank(rank); }      // etiquette de rang `rank` sur la selection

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
    // Cascade : HORS des six premieres lignes (celles-la sont les crans du popup d'affichage).
    { "view.cascade", STR_VIEW_MILLER,  MODK_CTRL | MODK_SHIFT, '7', cmd_toggle_miller, 0 },
    // Operations fichiers (migrees des `if` en dur de WM_KEYDOWN -> desormais remappables).
    { "file.copy",    STR_MENU_COPY,     MODK_CTRL, 'C',                 cmd_app, CMDA_OP_COPY },
    { "file.cut",     STR_MENU_CUT,      MODK_CTRL, 'X',                 cmd_app, CMDA_OP_CUT },
    { "file.paste",   STR_MENU_PASTE,    MODK_CTRL, 'V',                 cmd_app, CMDA_OP_PASTE },
    { "file.delete",  STR_MENU_DELETE,   0,         VK_DELETE,           cmd_app, CMDA_OP_DELETE },
    // Maj+Suppr : suppression DEFINITIVE, comme l'Explorateur d'aujourd'hui. Cette
    // combinaison portait "Couper" -- l'alias des annees 90 (Ctrl+Inser / Maj+Inser /
    // Maj+Suppr). Trente ans plus tard elle veut dire "effacer sans corbeille" pour a peu
    // pres tout le monde, et un utilisateur qui l'attend ne doit pas se retrouver a couper.
    // Les deux autres alias historiques restent : eux n'entrent en conflit avec rien.
    { "file.delete_perm", STR_DELPERM_TITLE, MODK_SHIFT, VK_DELETE,      cmd_app, CMDA_OP_DELETE_PERM },
    { "file.rename",  STR_MENU_RENAME,   0,         VK_F2,               cmd_app, CMDA_RENAME },
    { "file.saferename", STR_SR_TITLE,   MODK_CTRL, VK_F2,               cmd_app, CMDA_SAFERENAME },
    { "file.newdir",  STR_MENU_NEWDIR,   MODK_CTRL | MODK_SHIFT, 'N',    cmd_app, CMDA_NEW_FOLDER },
    { "sel.all",      STR_CMDA_SELECTALL, MODK_CTRL, 'A',                cmd_app, CMDA_SELECT_ALL },
    { "sel.invert",   STR_CMDA_SELINVERT, 0, 0,                          cmd_app, CMDA_SELECT_INVERT },
    // Annulation : Ctrl+Z / Ctrl+Y, comme partout ailleurs.
    { "edit.undo",    STR_CMDA_UNDO,     MODK_CTRL, 'Z',                 cmd_app, CMDA_UNDO },
    { "edit.redo",    STR_CMDA_REDO,     MODK_CTRL, 'Y',                 cmd_app, CMDA_REDO },
    { "view.refresh", STR_CMDA_REFRESH,  0,         VK_F5,               cmd_app, CMDA_OP_REFRESH },
    // Taille des dossiers selectionnes, a la demande : utile quand le calcul est coupe (c'est
    // aussi ce que lance un clic sur un "--"), et pour rafraichir une taille qui a vieilli.
    { "folder.stats", STR_CMDA_FOLDER_STATS, MODK_ALT, 'R',              cmd_app, CMDA_FOLDER_STATS },
    // UI / popups / theme. Le theme a cede Ctrl+T aux onglets, ou tout le monde l'attend ;
    // l'ancien defaut enregistre est ignore au chargement (cf. g_legacy).
    { "ui.theme",     STR_CMDA_THEME,    MODK_CTRL | MODK_ALT, 'T',      cmd_app, CMDA_THEME_NEXT },
    { "ui.options",   STR_HAM_OPTIONS,   MODK_CTRL, VK_OEM_COMMA,        cmd_app, CMDA_OPEN_OPTIONS },
    { "ui.palette",   STR_HAM_COMMANDS,  MODK_CTRL | MODK_SHIFT, 'P',    cmd_app, CMDA_OPEN_PALETTE },
    { "ui.goto",      STR_HAM_GOTO,      MODK_CTRL, 'P',                 cmd_app, CMDA_OPEN_GOTO },
    // Chercher dans le CONTENU des fichiers : le raccourci que tout le monde connait deja.
    { "search.content", STR_CMD_GREP,    MODK_CTRL | MODK_SHIFT, 'F',    cmd_app, CMDA_GREP_OPEN },
    { "search.subfolders", STR_PATH_SUBFOLDERS, MODK_CTRL, 'E',      cmd_app, CMDA_SEARCH_SUBFOLDERS },
    { "ui.web",       STR_CMD_WEBUI,     0,         0,              cmd_app, CMDA_WEBUI },   // sans raccourci : a attribuer
    // Parcourir les resultats sans rouvrir le popup : la touche des editeurs de code.
    { "search.content.next", STR_CMD_GREP_NEXT, 0,         VK_F8,        cmd_app, CMDA_GREP_NEXT },
    { "search.content.prev", STR_CMD_GREP_PREV, MODK_SHIFT, VK_F8,       cmd_app, CMDA_GREP_PREV },
    // Espace seul reste a l'inspecteur (apercu integre) ; QuickLook, application tierce
    // optionnelle, prend Maj+Espace.
    { "file.quicklook", STR_CMD_QUICKLOOK, MODK_SHIFT, VK_SPACE,         cmd_app, CMDA_QUICKLOOK },
    // Video / son de l'apercu. Ctrl+Maj : ces touches ne servent a rien d'autre, ni dans la
    // liste ni dans un champ (les champs passent avant les commandes).
    { "media.playpause", STR_CMD_MEDIA_PLAY,  MODK_CTRL | MODK_SHIFT, VK_SPACE, cmd_app, CMDA_MEDIA_PLAY },
    { "media.back",      STR_CMD_MEDIA_BACK,  MODK_CTRL | MODK_SHIFT, VK_LEFT,  cmd_app, CMDA_MEDIA_BACK },
    { "media.forward",   STR_CMD_MEDIA_FWD,   MODK_CTRL | MODK_SHIFT, VK_RIGHT, cmd_app, CMDA_MEDIA_FORWARD },
    { "media.volup",     STR_CMD_MEDIA_VOLUP, MODK_CTRL | MODK_SHIFT, VK_UP,    cmd_app, CMDA_MEDIA_VOLUP },
    { "media.voldown",   STR_CMD_MEDIA_VOLDN, MODK_CTRL | MODK_SHIFT, VK_DOWN,  cmd_app, CMDA_MEDIA_VOLDOWN },
    { "media.mute",      STR_CMD_MEDIA_MUTE,  MODK_CTRL | MODK_SHIFT, 'M',      cmd_app, CMDA_MEDIA_MUTE },
    // Panneaux.
    { "panel.splitv", STR_CMDA_SPLITV,   0,          VK_F6,              cmd_app, CMDA_SPLIT_V },
    { "panel.splith", STR_CMDA_SPLITH,   MODK_SHIFT, VK_F6,              cmd_app, CMDA_SPLIT_H },
    // Alt+Maj+fleches : la combinaison des terminaux a volets pour redimensionner. La fleche
    // dit ou va la separation, quel que soit le cote du panneau focus.
    { "panel.moveleft",  STR_CMDA_SEPL,  MODK_ALT | MODK_SHIFT, VK_LEFT,  cmd_app, CMDA_SPLIT_MOVE_LEFT },
    { "panel.moveright", STR_CMDA_SEPR,  MODK_ALT | MODK_SHIFT, VK_RIGHT, cmd_app, CMDA_SPLIT_MOVE_RIGHT },
    { "panel.moveup",    STR_CMDA_SEPU,  MODK_ALT | MODK_SHIFT, VK_UP,    cmd_app, CMDA_SPLIT_MOVE_UP },
    { "panel.movedown",  STR_CMDA_SEPD,  MODK_ALT | MODK_SHIFT, VK_DOWN,  cmd_app, CMDA_SPLIT_MOVE_DOWN },
    { "panel.equalize",  STR_CMDA_EQUALIZE, MODK_ALT | MODK_SHIFT, VK_HOME, cmd_app, CMDA_PANES_EQUALIZE },
    // Onglets : les combinaisons des navigateurs. Alt+chiffre plutot que Ctrl+chiffre, deja
    // pris par les etiquettes.
    { "tab.new",         STR_CMDA_NEWTAB,       MODK_CTRL, 'T',              cmd_app, CMDA_TAB_NEW },
    { "tab.close",       STR_CMDA_CLOSETAB,     MODK_CTRL, 'W',              cmd_app, CMDA_TAB_CLOSE },
    { "tab.reopen",      STR_CMDA_TABREOPEN,    MODK_CTRL | MODK_SHIFT, 'T', cmd_app, CMDA_TAB_REOPEN },
    { "tab.closeothers", STR_TABM_CLOSE_OTHERS, 0, 0,                        cmd_app, CMDA_TAB_CLOSEOTHERS },
    { "tab.closeall",    STR_CMDA_TABCLOSEALL,  0, 0,                        cmd_app, CMDA_TAB_CLOSEALL },
    { "tab.moveleft",    STR_CMDA_TABMOVEL,     MODK_CTRL | MODK_SHIFT, VK_PRIOR, cmd_app, CMDA_TAB_MOVE_LEFT },
    { "tab.moveright",   STR_CMDA_TABMOVER,     MODK_CTRL | MODK_SHIFT, VK_NEXT,  cmd_app, CMDA_TAB_MOVE_RIGHT },
    { "tab.newwindow",   STR_CMDA_TABNEWWIN,    0, 0,                        cmd_app, CMDA_TAB_NEWWINDOW },
    { "tab.select1", STR_CMDA_TABSELECT, MODK_ALT, '1', cmd_app, CMDA_TAB_SELECT1 + 0 },
    { "tab.select2", STR_CMDA_TABSELECT, MODK_ALT, '2', cmd_app, CMDA_TAB_SELECT1 + 1 },
    { "tab.select3", STR_CMDA_TABSELECT, MODK_ALT, '3', cmd_app, CMDA_TAB_SELECT1 + 2 },
    { "tab.select4", STR_CMDA_TABSELECT, MODK_ALT, '4', cmd_app, CMDA_TAB_SELECT1 + 3 },
    { "tab.select5", STR_CMDA_TABSELECT, MODK_ALT, '5', cmd_app, CMDA_TAB_SELECT1 + 4 },
    { "tab.select6", STR_CMDA_TABSELECT, MODK_ALT, '6', cmd_app, CMDA_TAB_SELECT1 + 5 },
    { "tab.select7", STR_CMDA_TABSELECT, MODK_ALT, '7', cmd_app, CMDA_TAB_SELECT1 + 6 },
    { "tab.select8", STR_CMDA_TABSELECT, MODK_ALT, '8', cmd_app, CMDA_TAB_SELECT1 + 7 },
    // Affichage et fichiers.
    { "view.hidden",        STR_OPTL_HIDDEN_FILES, MODK_CTRL, 'H',              cmd_app, CMDA_HIDDEN_TOGGLE },
    { "file.pasteshortcut", STR_CMDA_PASTELNK,     MODK_CTRL | MODK_SHIFT, 'V', cmd_app, CMDA_PASTE_SHORTCUT },
    { "file.duplicate",     STR_CMDA_DUPLICATE,    MODK_CTRL | MODK_SHIFT, 'D', cmd_app, CMDA_DUPLICATE },
    // Taille du texte : Ctrl+Maj plutot que Ctrl, Ctrl+= ajustant deja les colonnes. La touche
    // est celle du '=' et du ')' sur AZERTY, du '=' et du '-' sur QWERTY : cote a cote partout.
    { "ui.fontup",      STR_CMDA_FONTUP,    MODK_CTRL | MODK_SHIFT, VK_OEM_PLUS,  cmd_app, CMDA_FONT_UP },
    { "ui.fontdown",    STR_CMDA_FONTDOWN,  MODK_CTRL | MODK_SHIFT, VK_OEM_MINUS, cmd_app, CMDA_FONT_DOWN },
    { "ui.fontreset",   STR_CMDA_FONTRESET, MODK_CTRL, '0',                       cmd_app, CMDA_FONT_RESET },
    { "ui.spacingup",   STR_CMDA_SPACEUP,   0, 0,                                 cmd_app, CMDA_SPACING_UP },
    { "ui.spacingdown", STR_CMDA_SPACEDOWN, 0, 0,                                 cmd_app, CMDA_SPACING_DOWN },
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
    // Etiquettes : Ctrl+chiffre pose ou retire l'etiquette de ce rang dans la barre laterale.
    // Les chiffres de la rangee du haut, pas le pave : sur AZERTY ils demandent Maj pour ecrire
    // un chiffre, mais la touche virtuelle reste '1'..'9' -- Ctrl+& est bien Ctrl+1.
    { "tag.toggle1", STR_CMD_TAG1, MODK_CTRL, '1', cmd_tag, 0 },
    { "tag.toggle2", STR_CMD_TAG2, MODK_CTRL, '2', cmd_tag, 1 },
    { "tag.toggle3", STR_CMD_TAG3, MODK_CTRL, '3', cmd_tag, 2 },
    { "tag.toggle4", STR_CMD_TAG4, MODK_CTRL, '4', cmd_tag, 3 },
    { "tag.toggle5", STR_CMD_TAG5, MODK_CTRL, '5', cmd_tag, 4 },
    { "tag.toggle6", STR_CMD_TAG6, MODK_CTRL, '6', cmd_tag, 5 },
    { "tag.toggle7", STR_CMD_TAG7, MODK_CTRL, '7', cmd_tag, 6 },
    { "tag.toggle8", STR_CMD_TAG8, MODK_CTRL, '8', cmd_tag, 7 },
    { "tag.toggle9", STR_CMD_TAG9, MODK_CTRL, '9', cmd_tag, 8 },
};
#define N_COMMANDS ((int)(sizeof(g_commands) / sizeof(g_commands[0])))

// Alternatives historiques de Windows, hors rebind (cf. commands.h).
static const CommandAlias g_aliases[] = {
    { MODK_CTRL,  VK_INSERT, CMDA_OP_COPY },
    { MODK_SHIFT, VK_INSERT, CMDA_OP_PASTE },
    { MODK_CTRL,  'R',       CMDA_OP_REFRESH },
};
#define N_ALIASES ((int)(sizeof(g_aliases) / sizeof(g_aliases[0])))

// Declenche la commande dont le raccourci EFFECTIF == (mods, vk). Renvoie 1 si trouvee.
int command_is(const char *id, int mods, int vk) {
    for (int i = 0; i < N_COMMANDS; i++)
        if (strcmp(g_commands[i].id, id) == 0)
            return g_commands[i].vk == vk && g_commands[i].mods == mods;
    return 0;
}

// Commande media sans rien a lire : la touche n'est pas prise, elle suit son chemin habituel.
static int media_idle(const Command *c) {
    return c->run == cmd_app && c->arg >= CMDA_MEDIA_PLAY && c->arg <= CMDA_MEDIA_MUTE &&
           !inspector_media_active();
}

int command_dispatch(int mods, int vk) {
    for (int i = 0; i < N_COMMANDS; i++)
        if (g_commands[i].vk == vk && g_commands[i].mods == mods && !media_idle(&g_commands[i])) {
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
int command_bound(int mods, int vk) {
    for (int i = 0; i < N_COMMANDS; i++)
        if (g_commands[i].vk == vk && g_commands[i].mods == mods) return 1;
    for (int i = 0; i < N_ALIASES; i++)
        if (g_aliases[i].vk == vk && g_aliases[i].mods == mods) return 1;
    return 0;
}
int command_field_safe(const char *id, int mods) {
    if (!id || !(mods & (MODK_CTRL | MODK_ALT))) return 0;
    return strncmp(id, "ui.", 3) == 0 || strncmp(id, "search.", 7) == 0 || strncmp(id, "view.", 5) == 0;
}
int command_dispatch_in_field(int mods, int vk) {
    for (int i = 0; i < N_COMMANDS; i++)
        if (g_commands[i].vk == vk && g_commands[i].mods == mods && !media_idle(&g_commands[i])) {
            if (!command_field_safe(g_commands[i].id, mods)) return 0;   // la combinaison reste au champ
            g_commands[i].run(g_commands[i].arg);
            return 1;
        }
    return 0;
}
int command_count(void) { return N_COMMANDS; }

const char *command_id_for_app(int cmda) {
    for (int i = 0; i < N_COMMANDS; i++)
        if (g_commands[i].run == cmd_app && g_commands[i].arg == cmda) return g_commands[i].id;
    return NULL;
}

// --- Raccourcis d'usine (pour "retablir") : copies AVANT que le JSON ne surcharge la table.
#define DEF_MAX 128
static int s_def_mods[DEF_MAX], s_def_vk[DEF_MAX];
static int s_def_snapped = 0;
// Une commande au-dela de DEF_MAX n'aurait plus de defaut a retablir : la compilation le refuse.
typedef char def_max_check[(sizeof(g_commands) / sizeof(g_commands[0]) <= DEF_MAX) ? 1 : -1];

void command_snapshot_defaults(void) {
    if (s_def_snapped) return;
    for (int i = 0; i < N_COMMANDS && i < DEF_MAX; i++) {
        s_def_mods[i] = g_commands[i].mods;
        s_def_vk[i]   = g_commands[i].vk;
    }
    s_def_snapped = 1;
}

void command_default(int i, int *mods, int *vk) {
    if (!s_def_snapped || i < 0 || i >= N_COMMANDS || i >= DEF_MAX) { *mods = 0; *vk = 0; return; }
    *mods = s_def_mods[i];
    *vk   = s_def_vk[i];
}

int command_is_default(int i) {
    int m, v;
    command_default(i, &m, &v);
    return s_def_snapped && i >= 0 && i < N_COMMANDS && g_commands[i].mods == m && g_commands[i].vk == v;
}

// Anciens defauts d'usine. Une ligne par defaut CHANGE ; elle peut rester pour toujours, elle ne
// coute qu'une comparaison au chargement.
static const struct { const char *id; int mods, vk; } g_legacy[] = {
    { "ui.theme", MODK_CTRL, 'T' },   // avant que Ctrl+T n'ouvre un onglet
};
int command_legacy_default(const char *id, int mods, int vk) {
    if (!id) return 0;
    for (int i = 0; i < (int)(sizeof(g_legacy) / sizeof(g_legacy[0])); i++)
        if (strcmp(g_legacy[i].id, id) == 0 && g_legacy[i].mods == mods && g_legacy[i].vk == vk) return 1;
    return 0;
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
    out[0] = 0;
    if (c->vk == 0) return;   // deliee (raccourci retire suite a un conflit de rebind)
    command_combo(c->mods, c->vk, out, cap);
}

// Formate un (mods, vk) quelconque. Extrait de command_shortcut pour que les ALTERNATIVES
// historiques (Ctrl+Inser & co), qui ne sont pas des Command, s'affichent de la meme facon.
void command_combo(int mods, int vk, char *out, int cap) {
    int n = 0; out[0] = 0;
    if (vk == 0) return;
    // Les noms de touches sont TRADUITS : un raccourci affiche est une instruction, et
    // "Ctrl + Suppr" ne se trouve pas sur un clavier allemand ("Strg + Entf" si).
    if (mods & MODK_CTRL)  n += snprintf(out + n, (size_t)(cap - n), "%s + ", tr(STR_KEY_CTRL));
    if (mods & MODK_SHIFT) n += snprintf(out + n, (size_t)(cap - n), "%s + ", tr(STR_KEY_SHIFT));
    if (mods & MODK_ALT)   n += snprintf(out + n, (size_t)(cap - n), "%s + ", tr(STR_KEY_ALT));
    char k = (char)vk;
    if ((k >= '0' && k <= '9') || (k >= 'A' && k <= 'Z')) snprintf(out + n, (size_t)(cap - n), "%c", k);
    else if (vk >= VK_F1 && vk <= VK_F24) snprintf(out + n, (size_t)(cap - n), "F%d", vk - VK_F1 + 1);
    else if (vk == VK_SPACE)  snprintf(out + n, (size_t)(cap - n), "%s", tr(STR_KEY_SPACE));
    else if (vk == VK_RETURN) snprintf(out + n, (size_t)(cap - n), "%s", tr(STR_KEY_ENTER));
    else if (vk == VK_TAB)    snprintf(out + n, (size_t)(cap - n), "%s", tr(STR_KEY_TAB));
    else if (vk == VK_DELETE) snprintf(out + n, (size_t)(cap - n), "%s", tr(STR_KEY_DELETE));
    else if (vk == VK_INSERT) snprintf(out + n, (size_t)(cap - n), "%s", tr(STR_KEY_INSERT));
    else if (vk == VK_BACK)   snprintf(out + n, (size_t)(cap - n), "%s", tr(STR_KEY_BACKSPACE));
    else if (vk == VK_UP)     snprintf(out + n, (size_t)(cap - n), "%s", tr(STR_KEY_UP));
    else if (vk == VK_DOWN)   snprintf(out + n, (size_t)(cap - n), "%s", tr(STR_KEY_DOWN));
    else if (vk == VK_LEFT)   snprintf(out + n, (size_t)(cap - n), "%s", tr(STR_KEY_LEFT));
    else if (vk == VK_RIGHT)  snprintf(out + n, (size_t)(cap - n), "%s", tr(STR_KEY_RIGHT));
    else if (vk == VK_OEM_COMMA)  snprintf(out + n, (size_t)(cap - n), ",");
    else if (vk == VK_OEM_PERIOD) snprintf(out + n, (size_t)(cap - n), ".");
    else if (vk == VK_PRIOR)  snprintf(out + n, (size_t)(cap - n), "%s", tr(STR_KEY_PGUP));
    else if (vk == VK_NEXT)   snprintf(out + n, (size_t)(cap - n), "%s", tr(STR_KEY_PGDN));
    else if (vk == VK_HOME)   snprintf(out + n, (size_t)(cap - n), "%s", tr(STR_KEY_HOME));
    else if (vk == VK_END)    snprintf(out + n, (size_t)(cap - n), "%s", tr(STR_KEY_END));
    else if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) snprintf(out + n, (size_t)(cap - n), "Num %d", vk - VK_NUMPAD0);
    else if (vk == VK_ADD)      snprintf(out + n, (size_t)(cap - n), "Num +");
    else if (vk == VK_SUBTRACT) snprintf(out + n, (size_t)(cap - n), "Num -");
    else {
        // Touches de ponctuation (VK_OEM_*) : leur caractere depend de la disposition -- celle
        // du '=' en AZERTY s'appelle VK_OEM_PLUS. On affiche ce que porte la touche CHEZ
        // l'utilisateur, la seule chose qu'il puisse chercher sur son clavier.
        UINT ch = MapVirtualKeyW((UINT)vk, MAPVK_VK_TO_CHAR) & 0x7FFFFFFFu;   // bit 31 = touche morte
        if (ch > 32) {
            wchar_t w[2] = { (wchar_t)ch, 0 };
            char u[8];
            if (WideCharToMultiByte(CP_UTF8, 0, w, -1, u, sizeof(u), NULL, NULL) > 0) {
                snprintf(out + n, (size_t)(cap - n), "%s", u);
                return;
            }
        }
        snprintf(out + n, (size_t)(cap - n), "?");
    }
}

// Raccourci d'une commande par son ID stable, suivi de ses alternatives historiques, separes par
// une tabulation (le menu affiche chaque alternative dans sa propre colonne). Chaine vide si
// l'identifiant n'existe pas. C'est ce qui permet au menu de ne plus ecrire de raccourci en dur :
// il DEMANDE celui qui est reellement actif, remappage compris.
void command_shortcut_id(const char *id, char *out, int cap) {
    out[0] = 0;
    for (int i = 0; i < N_COMMANDS; i++) {
        if (strcmp(g_commands[i].id, id) != 0) continue;
        command_shortcut(&g_commands[i], out, cap);
        int n = (int)strlen(out);
        for (int a = 0; a < N_ALIASES; a++) {
            // Une alternative designe une action CMDA_* : seules les commandes relayees par cmd_app
            // en portent. Comparer le seul numero rattachait Ctrl+Inser (copier, 1) a toute
            // commande dont le parametre vaut 1.
            if (g_commands[i].run != cmd_app || g_aliases[a].action != g_commands[i].arg) continue;
            char alt[40]; command_combo(g_aliases[a].mods, g_aliases[a].vk, alt, sizeof(alt));
            if (alt[0] && n + 2 < cap) n += snprintf(out + n, (size_t)(cap - n), "\t%s", alt);
        }
        // Un geste de souris attribue a la meme commande : une colonne de plus.
        for (int m = 0; m < g_mousebind_n; m++) {
            if (strcmp(g_mousebinds[m].cmd, id) != 0) continue;
            char g[64]; mousebind_label(g_mousebinds[m].gesture, g_mousebinds[m].mods, g, sizeof(g));
            if (n + 2 < cap) n += snprintf(out + n, (size_t)(cap - n), "\t%s", g);
        }
        return;
    }
}

// --- Gestes de souris ---------------------------------------------------------------------
MouseBind g_mousebinds[MOUSEBIND_MAX] = {
    { MG_X1, 0, "nav.back" }, { MG_X2, 0, "nav.forward" }, { MG_TILT_L, 0, "" }, { MG_TILT_R, 0, "" },
};
int g_mousebind_n = MG_COUNT;

static const char *const s_mg_key[MG_COUNT]   = { "X1", "X2", "TL", "TR" };
static const StrId       s_mg_label[MG_COUNT] = { STR_MOUSE_X1, STR_MOUSE_X2, STR_MOUSE_TILTL, STR_MOUSE_TILTR };

const char *mousebind_default(int g) { return g == MG_X1 ? "nav.back" : g == MG_X2 ? "nav.forward" : ""; }

void mousebind_clear(void) {
    for (int g = 0; g < MG_COUNT; g++) {
        g_mousebinds[g].gesture = g; g_mousebinds[g].mods = 0; g_mousebinds[g].cmd[0] = 0;
    }
    g_mousebind_n = MG_COUNT;
}
int mousebind_find(int g, int mods) {
    for (int i = 0; i < g_mousebind_n; i++)
        if (g_mousebinds[i].gesture == g && g_mousebinds[i].mods == mods) return i;
    return -1;
}
int mousebind_add(int g, int mods) {
    if (g < 0 || g >= MG_COUNT) return -1;
    int i = mousebind_find(g, mods);
    if (i >= 0 || g_mousebind_n >= MOUSEBIND_MAX) return i;
    i = g_mousebind_n++;
    g_mousebinds[i].gesture = g; g_mousebinds[i].mods = mods; g_mousebinds[i].cmd[0] = 0;
    return i;
}
void mousebind_remove(int i) {
    if (i < MG_COUNT || i >= g_mousebind_n) return;   // les gestes nus restent (au pire sans commande)
    memmove(&g_mousebinds[i], &g_mousebinds[i + 1], (size_t)(g_mousebind_n - i - 1) * sizeof(MouseBind));
    g_mousebind_n--;
}
const char *mousebind_key(int g) { return (g >= 0 && g < MG_COUNT) ? s_mg_key[g] : ""; }
int mousebind_gesture(const char *key) {
    for (int g = 0; key && g < MG_COUNT; g++)
        if (strcmp(s_mg_key[g], key) == 0) return g;
    return -1;
}
void mousebind_label(int g, int mods, char *out, int cap) {
    int n = 0; out[0] = 0;
    if (mods & MODK_CTRL)  n += snprintf(out + n, (size_t)(cap - n), "%s + ", tr(STR_KEY_CTRL));
    if (mods & MODK_SHIFT) n += snprintf(out + n, (size_t)(cap - n), "%s + ", tr(STR_KEY_SHIFT));
    if (mods & MODK_ALT)   n += snprintf(out + n, (size_t)(cap - n), "%s + ", tr(STR_KEY_ALT));
    if (n < cap) snprintf(out + n, (size_t)(cap - n), "%s", (g >= 0 && g < MG_COUNT) ? tr(s_mg_label[g]) : "?");
}

static void cmd_set_view_zoom(int pct) { P->view_zoom = pct; P->miller = 0; }   // un mode de zoom quitte la cascade
static void cmd_toggle_miller(int unused) { (void)unused; P->miller = !P->miller; }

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
