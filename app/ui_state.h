#ifndef UI_STATE_H
#define UI_STATE_H

// Etat PROPRE A FILE COMET, partage par ses modules (menu, sidebar, popups...) : demandes
// differees de navigation, renommage en place... DEFINI dans main.c. L'etat de frame GENERIQUE
// (souris, clics, arenes, polices, echelle) appartient au kit d'interface : ui_frame.h.

#include "ui_frame.h"   // etat de frame du kit (inclut arena.h et font.h)

extern char  g_nav_path[1024]; // demande differee : naviguer vers ce chemin ("" = aucune)
extern char  g_newtab_path[1024];   // ... l'ouvrir dans un NOUVEL onglet ("" = aucune)
extern char  g_locnav_dir[1024], g_locnav_name[520];   // idem, puis y selectionner cet element
extern char  g_tree_toggle_path[1024];  // demande differee : plier/deplier ce dossier ("" = aucune)
extern char  g_sb_sel_path[1024];       // entree de sidebar SELECTIONNEE (bleu) ; "" = aucune
// --- Renommage en place (etat d'edition partage : input WndProc <-> operations fichiers <-> rendu) ---
extern int   g_rename_active;           // un champ de renommage en place est-il ouvert ?
extern int   g_rename_creating;         // 1 = ce renommage suit une CREATION (grise les autres lignes)
extern int   g_rename_index;            // entree (dans P->files) en cours de renommage
extern char  g_rename_buf[768];         // nom en cours d'edition (UTF-8)
extern int   g_rename_caret;            // position du curseur (offset d'octet dans g_rename_buf)
extern int   g_rename_sel;              // ancre de selection ; selection = [min,max] avec le curseur
extern char  g_rename_pending[768];     // nom a selectionner+renommer a l'arrivee du scan ("" = aucun)
extern char  g_rename_pending_dir[1024];// ...mais SEULEMENT dans ce dossier

// Popup d'options du CHEMIN (bouton "..." du fil d'Ariane) : action demandee (un ACT_PATH_*,
// 0 = aucune) et dossier vise. menu_action la POSE, main.c la consomme en fin de frame -- ses
// cibles (onglets, volets, nouvelle fenetre) sont des etats internes de main.c.
extern int   g_path_req;
extern char  g_path_req_dir[1024];

// Rangement manuel demande depuis le menu contextuel : -1 monter, +1 descendre, 0 rien. Pose par
// menu_action, applique par main.c en zone sure -- il remanie pane->filtered, qu'une emission en
// cours est justement en train de parcourir.
extern int   g_order_req;

extern int   g_lbtn_held;              // bouton gauche tenu (etat "appuye" des controles)

// --- Demandes differees consommees en fin de frame ---
extern int   g_nav_into;                // index (dans P->files) du dossier ou entrer (-1 = aucun)
extern char  g_tree_open_path[1024];    // entree (arbre) a ouvrir/naviguer ("" = aucune)
extern int   g_tree_open_is_dir;        // l'entree a ouvrir est-elle un dossier ?

extern int g_nav_up;  // demande de remonter au parent
extern int g_nav_back;  // demande "precedent" (historique)
extern int g_nav_forward;  // demande "suivant" (historique)

extern char g_ta_buf[64];
extern int g_font_rebuild_pending;  // rebuild de police DIFFERE en debut de frame (jamais

#endif // UI_STATE_H
