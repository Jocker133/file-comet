#ifndef UI_STATE_H
#define UI_STATE_H

// Etat PROPRE A FILE COMET, partage par ses modules (menu, sidebar, popups...) : demandes
// differees de navigation, renommage en place... DEFINI dans main.c. L'etat de frame GENERIQUE
// (souris, clics, arenes, polices, echelle) appartient au kit d'interface : ui_frame.h.

#include "ui_frame.h"   // etat de frame du kit (inclut arena.h et font.h)

// Champ de saisie du popup MODAL ouvert (recherche de "Aller a", palette de commandes,
// options, fil d'Ariane, menu contextuel...). A declarer CHAQUE frame par le popup qui en
// possede un : tant qu'un modal est ouvert, WM_SETCURSOR impose la fleche a tout le reste de
// la fenetre, et sans ce rectangle le champ du popup n'aurait jamais son I-beam.
void ui_modal_field(float x, float y, float w, float h);

extern char  g_nav_path[1024]; // demande differee : naviguer vers ce chemin ("" = aucune)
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

// --- Demandes differees consommees en fin de frame ---
extern int   g_nav_into;                // index (dans P->files) du dossier ou entrer (-1 = aucun)
extern char  g_tree_open_path[1024];    // entree (arbre) a ouvrir/naviguer ("" = aucune)
extern int   g_tree_open_is_dir;        // l'entree a ouvrir est-elle un dossier ?

#endif // UI_STATE_H
