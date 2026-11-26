#ifndef COMMANDS_H
#define COMMANDS_H

// Systeme de commandes / raccourcis clavier. Une commande = id stable + libelle + raccourci
// EFFECTIF (initialise au defaut, pense pour etre surcharge depuis une config future) + une
// action parametree. Un bouton d'UI peut referencer une commande (par index) pour afficher
// son raccourci (tooltip) et declencher la meme action. Extrait de main.c dans commands.c.

#include "i18n.h"   // StrId (Command.label)

enum { MODK_CTRL = 1, MODK_SHIFT = 2, MODK_ALT = 4 };

typedef struct Command {
    const char *id;          // identifiant stable ("view.list") -> cle de config future
    StrId       label;       // libelle (tooltip)
    int         mods, vk;    // raccourci EFFECTIF (modificateurs + touche virtuelle)
    void      (*run)(int);   // action
    int         arg;         // parametre de l'action
} Command;

// Table des commandes (ORDRE = celui des lignes du popup "taille d'affichage" : XL..Details,
// pour que la ligne r du popup corresponde a g_commands[r]). Definie dans commands.c.
extern Command g_commands[];

// Raccourcis ALTERNATIFS non remappables : les combinaisons historiques de Windows
// (Ctrl+Inser = copier, Maj+Inser = coller, Maj+Suppr = couper, Ctrl+R = actualiser). On les
// accepte et on les affiche a cote du raccourci principal ; elles ne passent pas par le rebind,
// donc elles restent hors de la table g_commands.
typedef struct CommandAlias { int mods, vk, action; } CommandAlias;   // action = CMDA_*

int  command_dispatch(int mods, int vk);                      // declenche (mods,vk) ; 1 si trouvee
// La commande `id` repond-elle AUJOURD'HUI a cette combinaison ? Un panneau modal s'en sert pour
// reconnaitre le raccourci qui l'a ouvert et le laisser passer, au lieu de l'ecrire en dur --
// une touche figee dans le code mentirait des le premier remappage.
int  command_is(const char *id, int mods, int vk);
int  command_bound(int mods, int vk);                         // 1 si (mods,vk) declenche quelque chose
// PENDANT UNE SAISIE (champ de filtre) : un raccourci ne vole jamais la frappe, sauf ceux qui ne
// touchent a aucun fichier -- ouvrir un panneau (ui.), chercher (search.), changer de vue (view.)
// -- et seulement avec Ctrl ou Alt, la frappe nue restant au champ. Ctrl+Z, Ctrl+Maj+C... restent
// au champ ou a rien : annuler une COPIE en croyant effacer une lettre serait une surprise.
int  command_field_safe(const char *id, int mods);            // pur (teste)
int  command_dispatch_in_field(int mods, int vk);             // 1 si une commande sure est partie
void command_shortcut(const Command *c, char *out, int cap);  // formate "Ctrl + Maj + 1" dans out
void command_combo(int mods, int vk, char *out, int cap);     // idem pour un (mods,vk) quelconque
// Raccourci EFFECTIF d'une commande par son id stable, alternatives historiques comprises,
// separees par une tabulation. Sert aux menus, qui ne doivent plus ecrire de raccourci en dur :
// un libelle fige ment des qu'on remappe, et il reste en francais dans une interface allemande.
void command_shortcut_id(const char *id, char *out, int cap);
int  command_count(void);                                     // nb d'entrees de g_commands

// Actions d'APPLICATION des commandes remappables : codes passes a command_app_action
// (implementee dans main.c, qui seule connait les etats internes -- popups, requetes
// differees). La table de commands.c les reference via le wrapper cmd_app.
enum {
    CMDA_OP_COPY = 1, CMDA_OP_CUT, CMDA_OP_PASTE, CMDA_OP_DELETE, CMDA_OP_DELETE_PERM,
    CMDA_OP_REFRESH,
    CMDA_SELECT_ALL, CMDA_NEW_FOLDER, CMDA_RENAME, CMDA_THEME_NEXT,
    CMDA_OPEN_OPTIONS, CMDA_OPEN_PALETTE, CMDA_OPEN_GOTO,
    CMDA_SPLIT_V, CMDA_SPLIT_H,
    CMDA_NAV_BACK, CMDA_NAV_FORWARD, CMDA_NAV_UP,
    CMDA_COPY_OTHER, CMDA_MOVE_OTHER,   // copier/deplacer la selection vers l'AUTRE panneau
    CMDA_ROTATE_CW, CMDA_ROTATE_CCW,    // pivoter la VUE de l'apercu (le fichier n'est pas touche)
    CMDA_ORDER_UP, CMDA_ORDER_DOWN,     // ranger a la main : monter/descendre la selection d'un cran
    CMDA_UNDO, CMDA_REDO,               // journal d'annulation des operations sur fichiers
    CMDA_GREP_OPEN,                     // chercher dans le CONTENU des fichiers (le popup)
    CMDA_GREP_NEXT, CMDA_GREP_PREV,     // correspondance suivante / precedente, popup ferme
    CMDA_QUICKLOOK,                     // apercu QuickLook de l'element courant (app/quicklook.c)
    CMDA_SAFERENAME,                    // renommage multiple securise (app/saferename.c)
    CMDA_COMPARE,                       // retenir le dossier courant pour une comparaison (app/foldercmp.c)
    CMDA_FOLDER_STATS,                  // calculer la taille de la selection, meme calcul coupe (size_demand)
    // Video / son de l'apercu. Sans rien a lire, la touche n'est PAS prise (cf. command_dispatch).
    CMDA_MEDIA_PLAY, CMDA_MEDIA_BACK, CMDA_MEDIA_FORWARD, CMDA_MEDIA_VOLUP, CMDA_MEDIA_VOLDOWN,
    CMDA_MEDIA_MUTE,
    CMDA_SEARCH_SUBFOLDERS,             // recherche par nom dans les sous-dossiers (bascule du panneau)
    CMDA_WEBUI,                         // version web <-> explorateur de fichiers (app/webui.h)
};
void command_app_action(int what);   // definie dans main.c

// Raccourcis D'USINE : snapshot des (mods,vk) initiaux, a prendre AVANT la surcharge JSON
// (settings_load). Sert au bouton "retablir" du rebind.
void command_snapshot_defaults(void);
void command_default(int i, int *mods, int *vk);

// Une AUTRE commande a-t-elle le meme raccourci que `i` ? Son index, ou -1. (Un conflit
// n'est plus resolu d'office : il est AFFICHE en rouge, l'utilisateur tranche.)
int  command_conflicts(int i);

// GESTES DE SOURIS -> commande de la palette (categorie "Souris"). Les quatre gestes NUS (sans
// modificateur) occupent toujours les cases 0..3, dans l'ordre MG_* ; les combinaisons avec
// Ctrl/Maj/Alt ajoutees par l'utilisateur suivent. cmd = id stable de la commande, "" = aucune.
enum { MG_X1 = 0, MG_X2, MG_TILT_L, MG_TILT_R, MG_COUNT };
#define MOUSEBIND_MAX 16
typedef struct MouseBind { int gesture, mods; char cmd[32]; } MouseBind;
extern MouseBind g_mousebinds[MOUSEBIND_MAX];
extern int       g_mousebind_n;
void        mousebind_clear(void);                  // gestes nus, sans commande (avant chargement)
int         mousebind_find(int gesture, int mods);  // index, -1 si absent
int         mousebind_add(int gesture, int mods);   // index (existant ou cree), -1 si plein
void        mousebind_remove(int i);                // combinaison ajoutee seulement (i >= MG_COUNT)
const char *mousebind_default(int gesture);         // commande d'usine d'un geste nu
const char *mousebind_key(int gesture);             // cle du JSON : "X1", "X2", "TL", "TR"
int         mousebind_gesture(const char *key);     // inverse, -1 si inconnue
void        mousebind_label(int gesture, int mods, char *out, int cap);   // "Ctrl + Bouton 4"

#endif // COMMANDS_H
