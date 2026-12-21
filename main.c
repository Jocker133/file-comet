#include <stdio.h>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>       // (le GPU est entierement derriere renderer.h desormais)
#include <dbt.h>           // DBT_DEVICEARRIVAL / DBT_DEVICEREMOVECOMPLETE (LEAN_AND_MEAN l'exclut)
#include "arena.h"
#include "prof.h"
#include "renderer.h"
#include "ui.h"
#include "widgets.h"       // widgets de dessin (toolbar_button, push_checkbox, push_spinner...)
#include "comet_logo.h"    // le logo (icone de l'exe ET de la fenetre)
#include "glyphs.h"        // codepoints d'icones Segoe (ICON_BACK, ICON_CHECK...)
#include "font.h"
#include "files.h"
#include "filter.h"
#include "query.h"
#include "renamebatch.h"     // renommage de plusieurs elements : multi-curseurs (rb_lines_*)
#include "search_match.h"
#include "pool.h"
#include "fileops.h"
#include "utf8.h"
#include "textedit.h"   // helpers generiques d'edition de champ texte (curseur/selection/mots)
#include "watcher.h"
#include "theme.h"
#include "icons.h"
#include "places.h"
#include "binview.h"    // BIN_PATH : la vue corbeille (listing du shell, restauration)
#include "i18n.h"
#include "shellmenu.h"
#include "bookmarks.h"
#include "folderview.h" // memoire de la vue par dossier
#include "labelcolor.h"
#include "collections.h"   // ensembles nommes d'elements ranges par l'utilisateur
#include "startmenu.h"     // raccourci du menu Demarrer + Win+R
#include "copyui.h"        // cartes de conflit et d'echecs des copies
#include "crashdump.h"     // minidump sur plantage, a cote de l'executable
#include "appwin.h"        // squelette du kit : fenetre, entrees generiques, cadence, boucle
#include "popup.h"         // comportement commun des popups (clic dehors, Echap, survol bloque)
#include "dropdown.h"      // liste deroulante : declencheur (pilule, boite) et liste de valeurs
#include "field.h"         // champ de saisie dessine : texte, invite, selection, curseur, cadre
#include "grepop.h"        // recherche dans le CONTENU des fichiers : le popup et son modele
#include "grepop_ui.h"     // ... et son DESSIN (app/grepop_ui.c)
#include "palkit.h"       // outils de dessin communs des palettes (app/palkit.c)
#include "gotopop.h"      // popup Aller a (app/gotopop.c)
#include "cmdpal.h"       // palette de commandes (app/cmdpal.c)
#include "options.h"      // popup Options (app/options.c)
#include "bcpop.h"        // liste deroulante du fil d'Ariane (app/bcpop.c)
#include "pickfolder.h"    // fenetre "Choisir un dossier" de Windows (dossier de la recherche)
#include <share.h>         // _SH_DENYNO : journal lisible pendant que l'application tourne
#include "undo.h"        // journal d'annulation des operations sur fichiers // couleur de reperage posee sur un element (menu contextuel)
#include "itemorder.h"  // ordre manuel d'un dossier (Ctrl+fleches)
#include "tooltip.h"    // infobulles de survol : service commun (app/tooltip.c)
#include "ime.h"        // fenetres de l'IME placees au curseur du champ actif
#include "app.h"        // types & etat partages : Pane, DispRow, ViewState, TreeDir, pool d'onglets
#include "ui_state.h"   // etat de frame UI partage : souris/clic, arenes, fonts, bande overlay
#include "menu.h"       // menu contextuel : types/etat/API (rendu extrait dans app/menu.c)
#include "tree.h"       // vue arborescente (mode Details) : extrait dans app/tree.c
#include "columns.h"    // modele de colonnes configurable (menu clic-droit d'en-tete)
#include "commands.h"   // commandes / raccourcis clavier : extrait dans app/commands.c
#include "tfpop.h"      // filtre par type + popup : etat/logique/modele dans app/tfpop.c
#include "tabsw.h"      // popup selecteur d'onglet (4e bouton) : etat/dessin dans app/tabsw.c
#include "search.h"     // pipeline de recherche recursive (extrait dans fs/search.c)
#include "scan.h"       // scan async + navigation (extrait dans fs/scan.c)
#include "nameindex.h"  // index global des noms (recherche "tout le disque" du popup chemin)
#include "dragdrop.h"   // drop OLE entrant (recevoir des fichiers de l'Explorateur & co)
#include "arcclip.h"    // elements d'archive vers les autres applications (presse-papier)
#include "foldercmp.h"  // comparaison de deux dossiers (choix + popup du resultat)
#include "fuzzy.h"      // appariement flou de la recherche des Options
#include "search_match.h" // surlignage : position du match casse+ACCENTS (emit_text_hl)
#include "thumbs.h"     // miniatures de la vue grille (extraction asynchrone + atlas LRU)
#include "zipfmt.h"     // navigation DANS les archives .zip (E4 : un zip est un dossier)
#include <shellapi.h>   // ShellExecute
#include "tabs.h"       // onglets + arbre de panneaux : primitives (extrait dans app/tabs.c)
#include "fileactions.h"// operations fichiers + dispatch menu (extrait dans app/fileactions.c)
#include "inspector.h"  // panneau de preview (Espace) (app/inspector.c)
#include "sizes.h"      // calcul des tailles de dossiers + cache (extrait dans fs/sizes.c)
#include "shares.h"
#include "treefind.h"  // dossiers a deplier pour reveler les correspondances (fs/treefind.c)
#include "netloc.h"    // emplacements reseau saisis a la main (app/netloc.c)     // enumeration des partages des serveurs reseau connus (fs/shares.c)
#include "quicklook.h"  // apercu par l'application tierce QuickLook (Maj+Espace)
#include "saferename.h" // renommage multiple securise (carte au centre)
#include "ctxedit.h"    // editeur du menu d'un element (burger -> Personnaliser le menu contextuel)
#include "webui.h"      // version web de l'interface (barre d'application, palette, bascule)
#include "unc.h"        // unc_split (decoupage "\\serveur\partage")
#include "neterr.h"     // cause precise d'un chemin reseau qui ne se lit pas
#include "netlogin.h"   // carte de connexion a un serveur (identifiant)
#include "netadd.h"     // carte d'ajout d'un emplacement reseau
#include "settings.h"   // persistance registre (theme/langue/fenetre/layout) (app/settings.c)
#include "mtp.h"        // telephones et appareils photo (WPD), en lecture seule (fs/mtp.c)
#include "gitstat.h"    // statut Git des fichiers, sans lancer git (fs/gitstat.c)
#include "zipops.h"     // ecrire dans les archives .zip (app/zipops.c)
#include "searchgone.h"  // resultats de recherche disparus du disque
static void searchgone_kick(void);   // plus bas, pres de fc_deadline_ms
#include <objbase.h>   // CoInitializeEx (COM sur le thread UI, pour le menu shell)

// Message poste par le file watcher quand le dossier courant change sur le disque.
#define WM_FSCHANGE (WM_APP + 1)
#define WM_THUMB    (WM_APP + 2)   // une miniature est prete -> redessiner la grille
#define WM_ICON     (WM_APP + 3)   // une icone par-fichier est prete -> redessiner
#define WM_PROPS    (WM_APP + 4)   // les proprietes shell d'un fichier sont lues
#define WM_GITSTAT  (WM_APP + 5)   // un statut Git a ete recalcule

// COL(c) -> deplace dans theme.h (macro couleur partagee).
#include <assert.h>
#include <string.h>
#include <stdlib.h>   // malloc / free
#include <wchar.h>    // wcslen
#include <stdarg.h>   // va_list/va_start
#include <intrin.h>   // _BitScanForward64 (scan rapide du bitmap de buckets actifs)
#include <stdint.h>   // uint64_t
#include <math.h>     // sqrtf (icone comete generee en code)

// =============================================================================
//  main.c — SOMMAIRE.  Cherche le token "§ <Nom>" pour sauter a une section.
//
//  Apres le decoupage, main.c = le MOTEUR immediate-mode : entrees (WindowProc) +
//  pipeline de rendu + boucle GL. Les sous-systemes a frontiere nette ont ete sortis
//  dans des modules (voir ARCHITECTURE.md, section "split log"). Ici, WindowProc et le
//  rendu partagent directement l'etat de frame : c'est le coeur de l'immediate-mode.
//
//  --- Sections encore dans ce fichier ---
//    § Journal & horloge     logs fichier + now_ms (QPC, double)
//    § NTDLL                 enumeration de dossiers haute perf
//    § Types : Pane          etat par onglet/panneau (+ pool g_tabs)
//    § Types : Layout        arbre de panneaux (PaneNode, splits)
//    § Etat global UI        frame, souris, entrees, navigation, sidebar
//    § Menu : etat           types & etat du menu contextuel
//    § WindowProc            entree des messages Win32 (clavier/souris)
//    § pane_build            geometrie d'un panneau (hit-testing)
//    § pane_emit             dessin d'un panneau (texte/lignes/barres)
//    § Layout arbre          layout_node / emit_node / drag&drop de panneaux
//    § build_frame_ui        assemblage d'une frame (sidebar, barre de statut)
//    § render_frame & main   boucle de rendu + point d'entree
//    § Popups                description au kit (ui/popup.h) : clic dehors, Echap, survol
//
//  --- Sorti dans des modules (le code n'est plus ici) ---
//    Marque-pages ......... app/bookmarks.c   (store + popup de confirmation)
//    Commandes ............ app/commands.c    (raccourcis clavier)
//    Scan & navigation .... fs/scan.c         (scan async, viewstate, navigate_*)
//    Onglets & panneaux ... app/tabs.c        (pool d'onglets + primitives de l'arbre)
//    Operations fichiers .. app/fileactions.c (copier/coller/supprimer/renommer, menu_action)
//    Filtre par type ...... app/tfpop.c       (logique + popup "filtre par type")
//    Accesseurs panneau ... app/pane.c        (pane_list/disp_entry + selection)
//    Tree view ............ app/tree.c         (pliage/depliage de dossiers)
//    Menu : rendu ......... app/menu.c        (construction + dessin du menu contextuel)
//    Widgets de dessin .... ui/widgets.c  (toolbar_button, checkbox, spinner, icones)
//    Reglages ............. app/settings.c    (persistance registre)
//    Tailles de dossiers .. fs/sizes.c        (calcul recursif + cache)
//    Recherche recursive .. fs/search.c       (pipeline parallele fork-join)
//    Recherche de contenu . app/grepop_ui.c   (dessin du popup ; modele dans app/grepop.c)
//    Outils des palettes .. app/palkit.c      (champ, surlignage, pastilles de filtre)
//    Aller a .............. app/gotopop.c     (etat, liste en sections, dessin)
//    Palette de commandes . app/cmdpal.c      (table des commandes, gestes de souris, dessin)
//    Options .............. app/options.c     (table des reglages, lecture/ecriture, dessin)
//    Fil d'Ariane : liste . app/bcpop.c       (listage async, completion, dessin)
//  Le CLAVIER de ces popups reste dans WindowProc : leur etat est publie par leur en-tete.
// =============================================================================

// =============================== § Journal & horloge ==========================
// === Logs de debug. Ecrit dans un FICHIER (rapide, pas de backpressure) et en plus
// sur stdout pour le confort (mais SANS fflush sur stdout : la pipe vers la console
// Windows peut etre lente et bloquer le main thread quand on loggue beaucoup -- bug
// observe : `fflush(stdout)` bloque indefiniment quand la console n'arrive pas a
// suivre, ce qui ressemble exactement a un "gel" de l'UI). Le fichier reste fiable.
static LARGE_INTEGER g_qpc_freq;
static double        g_log_t0   = 0.0;
static FILE         *g_log_file = NULL;
// CONVENTION TEMPS (a respecter pour TOUT ajout) : un instant absolu se stocke en `double`
// (now_ms, mantisse 52 bits -> exact au sous-ms pendant des annees) ou en `unsigned long
// long` (GetTickCount64). JAMAIS en `float` : un f32 (mantisse 24 bits) ne represente
// exactement les ms que jusqu'a 2^24 (~4,6 h) ; au-dela les deltas se quantifient (ulp ~64 ms
// apres une semaine) et les animations saccadent ("appli lente apres N jours ouverte").
// Pour animer : garder le temps en double/u64 et ne convertir en float que le DELTA court
// (toujours petit, donc precis), ou piloter par tick entier + modulo (cf. push_spinner).
double now_ms(void) {   // non-static : partage avec les modules (declare dans app.h)
    LARGE_INTEGER c; QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)g_qpc_freq.QuadPart;
}
void LOG(const char *fmt, ...) {   // non-static : partage avec les modules (declare dans app.h)
    double t = now_ms() - g_log_t0;
    char prefix[24];
    snprintf(prefix, sizeof(prefix), "[%9.2f] ", t);
    char msg[1024];
    va_list ap; va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    // Fichier : on N'APPELLE PAS fflush ici. Le main thread ne doit JAMAIS bloquer
    // sur l'I/O disque (les workers de recherche saturent le disque en lisant C:\ ;
    // fflush sur le main thread se met en file derriere eux, ressemble a un gel total).
    // Un thread separe (log_flush_run) flushe periodiquement -- les logs arrivent
    // toujours sur disque, juste pas DANS le main thread.
    if (g_log_file) {
        fputs(prefix, g_log_file);
        fputs(msg,    g_log_file);
        fputc('\n',   g_log_file);
    }
    // Plus de sortie sur stdout : ca spammait la console a chaque mouvement de souris.
    // Tout reste dans fc_debug.log (suffisant pour debugger), la console reste propre.
}

// Thread dedie : flush du fichier de log toutes les 200 ms, EN DEHORS du main thread.
// Si le disque est lent (workers en plein scan), c'est LUI qui patiente, pas l'UI.
// Vidage IMMEDIAT, sur le thread appelant. Reserve au rapport de plantage : le thread de fond
// n'aura peut-etre pas l'occasion de tourner avant que le processus meure, et la derniere ligne
// du journal est precisement celle qu'on veut lire.
void log_flush_now(void) { if (g_log_file) fflush(g_log_file); }

static DWORD WINAPI log_flush_run(LPVOID arg) {
    (void)arg;
    for (;;) {
        Sleep(200);
        if (g_log_file) fflush(g_log_file);
    }
}

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "advapi32.lib")   // registre (persistance des reglages)

// =============================== § NTDLL ======================================
// API NTDLL d'enumeration de dossiers : types + pointeur de fonction deplaces dans
// core/ntdll_dir.h (partage avec la recherche). On DEFINIT ici le pointeur (charge via
// GetProcAddress au demarrage) ; le header le declare en extern.
#include "ntdll_dir.h"
NtQueryDirectoryFile_t pNtQueryDirectoryFile = NULL;

// =============================== § Types : Pane ===============================
// Types deplaces dans app.h (inclus en tete) : DispRow, ViewState, TreeDir, Pane, et le
// forward de SearchShared. On DEFINIT ici les globaux du pool d'onglets (extern dans app.h).
Pane g_tabs[MAX_TABS];      // POOL de panneaux (dossier + etat) ; indices STABLES
int  g_tab_used[MAX_TABS];  // slot du pool occupe ?
int  g_active = 0;          // onglet actif (index pool) = onglet actif de la feuille focus
Pane *P = &g_tabs[0];       // panneau actif (= &g_tabs[g_active])

// =============================== § Types : Layout =============================
// Types de l'arbre de panneaux (PaneNode, NodeKind, SplitDir, constantes DIV_W/LEAF_TAB_H/
// MAX_NODES) deplaces dans app.h. On DEFINIT ici les globaux du pool (extern dans app.h).
PaneNode  g_nodes[MAX_NODES];   // pool de noeuds (pas de malloc eparpille)
PaneNode *g_root = NULL;        // racine de l'arbre de layout
PaneNode *g_focus_leaf = NULL;  // feuille focus
PaneNode *g_prev_leaf  = NULL;  // dernier AUTRE panneau focalise (cf. focus_leaf_set, tabs.c)

// Demandes differees (traitees dans render_frame, comme la navigation).
static PaneNode *g_focus_req = NULL;     // donner le focus a cette feuille
static int       g_split_req = -1;       // scinder la feuille focus : SPLIT_V / SPLIT_H
static PaneNode *g_close_req = NULL;     // fermer ce panneau (et tous ses onglets)
static PaneNode *g_div_drag  = NULL;     // separateur en cours de glissement
static int       g_insp_drag = 0;        // separateur de l'INSPECTOR en cours de glissement
static int       g_insp_txt_drag = 0;    // selection de texte dans l'inspector en cours

// Frame custom (barre de titre retiree) : boutons reduire/agrandir/fermer NATIFS via les codes
// de hit-test (HTMINBUTTON/HTMAXBUTTON/HTCLOSE) -> Windows gere le clic + les Snap Layouts au
// survol. On dessine NOUS-MEMES les glyphes (le systeme ne dessine plus rien sous notre NC) ;
// g_nc_hover memorise le bouton survole (via WM_NCMOUSEMOVE) pour le fond de survol.
#define WINBTN_W (46.0f * g_dpi_scale)        // largeur d'une cellule de bouton (metrique Win11)
#define WINBTN_CLUSTER (4.0f * WINBTN_W)      // largeur des 4 boutons (selecteur-onglet + reduire + agrandir + fermer)
// Le bouton d'HISTORIQUE se pose juste a gauche des boutons fenetre (cf. son bloc). La barre
// d'onglets qui touche le coin haut-droit doit lui laisser sa place aussi : en ne retirant que
// les boutons fenetre, le "+" et la croix de panneau passaient dessous des que la barre etait
// etroite ("+" sur l'horloge).
#define HISTBTN_W      (34.0f * g_dpi_scale)
#define HISTBTN_GAP    (6.0f * g_dpi_scale)
static void web_ui_set(int on);   // bascule de design (defini pres de row_h_recompute)
static float sbbtn_tog_x(void);   // x de la bascule de barre laterale (pres d emit_sidebar_buttons)
static int   leaf_is_topleft(const PaneNode *n);   // panneau du coin haut-gauche (sa tete deborde a gauche)
static float leaf_tabs_lr(const PaneNode *n);      // retrait du 1er onglet dans la tete
// + le bouton "Version web" de l'explorateur, pose juste a gauche de l'historique.
#define TOPRIGHT_RESERVE (WINBTN_CLUSTER + HISTBTN_W + HISTBTN_GAP + (g_web_ui ? 0.0f : webui_switch_w() + HISTBTN_GAP))

// Boutons SIDEBAR dans la bande titre, a gauche : hamburger (options, a
// gauche) + bascule d'affichage de la sidebar (juste a gauche du 1er onglet).
#define SBBTN_W    (34.0f * g_dpi_scale)
#define SBBTN_MARG (8.0f * g_dpi_scale)
// Largeur reservee a GAUCHE pour ces 2 boutons quand la sidebar est MASQUEE (les onglets se
// decalent a droite des boutons). Sidebar visible : les boutons tiennent dans sa largeur.
#define SB_BTNZONE (90.0f * g_dpi_scale)
#define TABS_LGAP  (8.0f * g_dpi_scale)   // ecart bord sidebar -> 1er onglet
static int   g_sidebar_shown  = 1;        // etat LOGIQUE cible (affichee / masquee) ; bascule par le bouton de droite
static float g_sidebar_w_anim = 250.0f;   // largeur ANIMEE (logique) : glisse vers g_sidebar_w (ouverte) ou 0 (fermee)

// === Systeme d'ANIMATIONS (global) =========================================================
// g_anim_enabled (option ON/OFF, persistee dans le JSON, voir settings.c) et g_anim_dt (duree de
// la frame courante, posee par render_frame) : etat de frame du kit (ui/ui_frame.h, ui_anim).
// anim_approach() fait avancer *v vers `target` par lissage exponentiel (ease-out) et renvoie 1
// tant que ca bouge -> l'appelant pose g_dirty=1 pour la frame suivante (animation auto-entretenue
// par la boucle de rendu, qui vide g_dirty AVANT de rendre). Animations OFF -> saut instantane.
// Rattachement : un dossier ouvert depuis l'exterieur atterrit dans un ONGLET de la fenetre
// deja ouverte, au lieu d'une fenetre de plus. Defaut ON -- c'est le defaut inverse qui est
// la plainte ; qui veut plusieurs fenetres le demande, avec ce reglage ou --new-window.
int          g_attach_existing = 1;       // non-static : lu/ecrit par settings.c
// Raccourci du menu Demarrer present ? PAS un reglage persiste : c'est l'existence du fichier,
// relue au demarrage (cf. startmenu.h).
int   g_startmenu = 0;
// Chemins de plus de 260 caracteres : interrupteur de WINDOWS pour tout le systeme (registre,
// HKLM), pas un reglage de l'app -- rien dans le JSON, relu au demarrage. L'ecrire demande
// les droits administrateur (g_elevated). Il ne suffit pas seul : l'app doit aussi le
// declarer dans son manifeste (longPathAware, deja fait), et Windows ne le lit qu'au
// lancement d'un processus -- un changement vaut pour les applications lancees ensuite.
int   g_longpaths = 0;
int   g_elevated  = 0;   // processus lance en administrateur (jeton eleve)
int          g_font_delta   = 0;          // delta de taille de police UI (px), persiste (settings.c)
int          g_recents_track = 1;         // suivi des dossiers recents (Options ; persiste)
int          g_recents_show  = 1;         // section "Recents" de la barre laterale affichee (Options)
int          g_recents_shown = 12;        // combien la barre laterale en montre (Options, 1..RECENTS_MAX)
int          g_thumbs_on     = 1;         // miniatures du contenu (Options ; persiste)

// --- Reglages d'interaction et d'affichage (popup Options ; tous persistes dans le JSON) ---
int          g_reverse_scroll = 0;        // inverse le sens de la molette
int          g_alt_rows       = 0;        // fond alterne une ligne sur deux (lisibilite)
int          g_alt_strength   = 100;      // intensite de ce zebrage, en % du theme (100..800)
int          g_hover_underline = 0;       // souligne le nom de la ligne survolee
int          g_overscroll     = 0;        // autorise a defiler au-dela du dernier element
int          g_dblclick_parent = 0;       // double-clic dans le vide = remonter au parent
int          g_video_autoplay = 0;        // apercu : la video attend un clic sur Lecture
int          g_shell_copy = 0;            // 1 = copies confiees a la boite de Windows (non-static : settings.c)
int          g_copy_verify = 0;           // 1 = chaque fichier copie est relu et compare (non-static : settings.c)
int          g_video_muted = 0;           // apercu : son des videos actif
int          g_video_volume = 100;        // apercu : volume (0..100)
int          g_git_status = 1;            // marques Git dans les listes + branche en bas
int          g_show_checkboxes = 1;       // cases a cocher de selection (survol / multi-selection)
int          g_show_tooltips   = 1;       // infobulles au survol des boutons
// L'utilisateur a-t-il CHOISI sa langue ? Sinon l'application suit celle de Windows -- a chaque
// lancement, pas seulement au premier. Sans ce drapeau, la langue detectee etait enregistree comme
// n'importe quel reglage, et devenait un choix qu'on n'avait jamais fait : passer Windows en
// allemand ne changeait plus rien. Un choix explicite, lui, doit resister a Windows.
int          g_lang_explicit   = 0;
int          g_show_hidden     = 0;       // afficher les fichiers caches (attribut + noms en '.')
int          g_show_system     = 0;       // afficher les fichiers systeme
int          g_show_ext        = 1;       // afficher l'extension des fichiers
int          g_row_spacing     = 6;       // marge verticale d'une ligne (px de design) -> ROW_H
int          g_inactive_opacity = 60;     // opacite du contenu des panneaux INACTIFS (%) : seul
                                          // indice du panneau focus quand la fenetre est divisee
int          g_round_corners   = 1;       // coins arrondis de l'interface (0 = angles vifs)
int          g_cleartype       = 0;       // lissage ClearType du texte (0 = niveaux de gris)
int          g_calc_sizes      = 0;       // calculer la taille des dossiers : OFF par defaut,
                                          // un parcours recursif de chaque dossier affiche coute du
                                          // CPU et du disque a qui ne regarde pas ces chiffres
int          g_calc_ssd        = 1;       // ...sur les SSD
int          g_calc_hdd        = 1;       // ...sur les disques a plateaux
int          g_calc_net        = 0;       // ...sur les emplacements reseau (lent : OFF par defaut)
int          g_single_click    = 0;       // ouvrir d'un simple clic
int          g_single_click_dirs = 0;     // ...pour les dossiers uniquement
int          g_hover_select    = 0;       // pointer pour selectionner (sans cliquer)
int          g_inspector_layout = 0;      // 0 = auto, 1 = a droite, 2 = en bas
int          g_newtab_show     = 0;       // nouvel onglet : 0 = dossier courant, 1 = personnel, 2 = Ce PC
int          g_breadcrumbs     = 1;       // fil d'Ariane du chemin dans la barre d'adresse
// Suivi du mode clair/sombre de Windows : quand il est actif, le theme courant n'est plus
// choisi a la main mais DERIVE du systeme, via une paire de palettes (une claire, une sombre).
// Action d'une touche de caractere tapee sans modificateur, hors champ de saisie.
enum { CHARKEY_FILTER = 0,     // ouvre le champ de filtre et y tape (defaut)
       CHARKEY_TYPEAHEAD,      // saute a la premiere entree qui commence par la frappe
       CHARKEY_HOTKEY };       // ne consomme rien : les raccourcis a touche nue s'appliquent
int          g_charkey         = CHARKEY_FILTER;
int          g_startup         = STARTUP_LAST_SESSION;   // que charger au demarrage
int          g_compact_paths   = 0;       // tronquer les segments longs du fil d'Ariane
// L'arbre de la barre laterale deplie-t-il le chemin du dossier courant ? Non par defaut, comme
// l'Explorateur : l'arbre ne s'ouvre qu'a la main, et marque le dossier courant s'il y est visible.
int          g_sb_follow       = 0;
// Famille de police de l'interface. Vide = defaut. Une famille introuvable n'est PAS un
// probleme : font_init retombe sur la 1re famille du systeme.
char         g_font_name[FONT_FAMILY_MAX] = "Segoe UI";
// Largeur max d'un segment du fil d'Ariane en mode compact (px de design).
#define BC_SEG_MAXW (110.0f * g_dpi_scale)
int          g_sys_scheme      = 0;       // suivre le mode clair/sombre du systeme
int          g_scheme_light    = 0;       // palette a appliquer quand le systeme est CLAIR
int          g_scheme_dark     = 1;       // palette a appliquer quand le systeme est SOMBRE
// En pixels : on accroche la cible a moins d'un demi-pixel.
static int anim_approach(float *v, float target, float speed) { return ui_anim(v, target, speed, 0.5f); }
static PaneNode *g_tabnew_leaf   = NULL; // ajouter un onglet a ce panneau
static PaneNode *g_tabclose_leaf = NULL; // fermer un onglet...
static int       g_tabclose_pos  = -1;   // ...a cette position dans la feuille
// Clic MILIEU sur un dossier : l'ouvrir dans un onglet d'ARRIERE-PLAN. Differe comme les autres
// mutations d'onglets -- creer un onglet pendant l'emission remanierait g_tabs et le tableau de
// la feuille sous les yeux de la frame en cours.
static PaneNode *g_tabbg_leaf = NULL;
static char      g_tabbg_dir[1024] = "";
// Chemin confie par une instance qui vient de se lancer (WM_COPYDATA). Traite hors emission.
// Le nombre marque NOS messages : WM_COPYDATA est ouvert a tout le monde, et une donnee venue
// d'ailleurs ne doit pas etre prise pour un chemin.
#define FC_COPY_MAGIC 0xFC01DE12u
// Le meme rattachement, avec ses options : un FcOpenMsg (dossier, element a selectionner, mode).
// Un AUTRE code, pour qu'une instance plus ancienne, qui ne le connait pas, refuse le message au
// lieu de le prendre pour un chemin : le nouveau processus ouvre alors sa propre fenetre.
#define FC_COPY_MAGIC2 0xFC01DE13u
enum { FC_OPEN_AUTO = 0,     // comme le reglage le dit (onglet, ou fenetre a soi)
       FC_OPEN_NEW_TAB,      // --new-tab : un onglet, meme si le reglage est coupe
       FC_OPEN_SAME_TAB };   // --same-tab : l'onglet courant change de dossier
typedef struct { int mode; char dir[1024]; char sel[520]; } FcOpenMsg;
static char      g_extopen_sel[520] = "";   // element a selectionner a l'arrivee ("" = aucun)
static int       g_extopen_mode = FC_OPEN_AUTO;
static char      g_extopen_dir[1024] = "";
static int       g_tabactivate   = -1;   // activer cet onglet (index pool) dans sa feuille

// Menu contextuel des ONGLETS (clic droit sur la bande) : etat du popup + actions differees.
static int       g_tabmenu_open = 0;
static PaneNode *g_tabmenu_leaf = NULL;
static int       g_tabmenu_tab  = -1;    // onglet vise (-1 = zone vide : seuls certains items)
static float     g_tabmenu_x, g_tabmenu_y;
static float     g_tabmenu_rx, g_tabmenu_ry, g_tabmenu_rw, g_tabmenu_rh;
// Renommage d'un onglet, sur place (double-clic sur l'onglet, ou son menu).
static int       g_tabren_tab = -1;     // onglet en cours de renommage (indice de pool), -1 = aucun
static char      g_tabren_buf[128];
static EditField g_tabren_ef;
static float     g_tabren_x, g_tabren_y, g_tabren_w, g_tabren_h;   // champ (frame precedente)
static float     g_tabren_tx;                                      // debut du texte (clic -> curseur)
static void tabren_begin(int tab);   // cf. § Renommage d'un onglet
static void tabren_commit(void);
static void tabren_cancel(void);
static int       mouse_over_tabmenu(void);           // defini pres de draw_tabmenu
static int       mouse_over_rdmenu(void);            // defini pres de draw_rdropmenu

// Menu clic-droit sur un en-tete de colonne (menu d'options) : etat du popup.
static int       g_colpop_open = 0;
static float     g_colpop_x = 0, g_colpop_y = 0;
static float     g_colpop_ymin = 0;  // le popup ne doit jamais remonter au-dessus (titre/onglets)
static int       g_colpop_col = 0;   // ColId de la colonne visee (actions du menu)
static int       g_colpop_pane = -1; // index de l'onglet dont l'en-tete a ete clique (etat "enfonce")
// Item "COURANT" du menu (celui qui est surligne) : le 1er a l'ouverture, puis le
// dernier survole -- et il le RESTE quand la souris quitte le menu. Index unifie : [0, na) pour
// les actions, puis na + ColId pour les lignes de la checklist.
static int       g_colpop_cur = 0;
// "Ajuster au contenu" : DIFFERE. La mesure a besoin de la liste de fichiers et de la largeur
// utile du panneau, connues seulement dans pane_build -- le menu se contente de poser la demande.
static ColId     g_colfit_req = COL_COUNT;   // COL_COUNT = aucune demande
static int       g_colfit_all = 0;           // 1 = ajuster TOUTES les colonnes visibles
static int       g_mclick     = 0;           // clic MILIEU en attente (ferme la colonne survolee)
// Drag d'un TITRE d'en-tete = reordonnancement des colonnes : le press ARME ; le drag ne demarre qu'au-dela d'un petit
// seuil de distance ; seul le TITRE flotte (les colonnes ne bougent pas) ; l'echange se fait
// quand le bord du titre flottant franchit le MILIEU de la colonne voisine. Le TRI, lui, part
// au RELACHEMENT s'il n'y a pas eu de drag (sinon un simple clic de tri declencherait un drag).
static int       g_hdrag_armed = 0;    // press sur un titre (drag pas encore demarre)
static int       g_hdrag_on    = 0;    // drag en cours (titre flottant)
static int       g_hdrag_can   = 0;    // 1 = la colonne saisie est deplacable (pas Nom)
static int       g_hdrag_col   = -1;   // ColId du titre saisi
static int       g_hdrag_pane  = -1;   // onglet concerne
static float     g_hdrag_pressx = 0;   // x du press (pour le seuil d'activation)
static float     g_hdrag_grab   = 0;   // x du press - x de la colonne (accroche DANS le titre)
static int       g_hdrag_sort   = -1;  // SortCol a appliquer au relachement (-1 = non triable)
static int       g_insp_pan_drag = 0;  // glissement DANS l'image de l'apercu (zoom 1:1)
static int       g_insp_seek_drag = 0; // glissement sur la barre de temps d'une video
static int       g_hsort_req    = -1;  // demande de tri differee (posee par WM_LBUTTONUP)
static int       g_hsort_pane   = -1;
// REDIMENSIONNEMENT de colonnes a la souris : saisir la BARRE entre deux titres et la glisser.
// Semantique retenue -- elle evite le defaut des redimensionnements naifs, ou tirer une barre
// decale toute la rangee et fait fuir les colonnes hors du panneau :
//   - les colonnes A DROITE de la barre sont mises a l'echelle PROPORTIONNELLEMENT (un facteur
//     uniforme) pour occuper exactement l'espace entre la barre et le bord droit ;
//   - la VOISINE DE GAUCHE de la barre absorbe seule le delta -- elle s'ecrase/s'etire, et
//     tout ce qui est plus a gauche NE BOUGE PAS, donc les colonnes deja reglees sont stables ;
//   - si la voisine de gauche est Nom (flexible), elle absorbe naturellement (largeur derivee).
// Zones des barres saisissables, RE-ENREGISTREES chaque frame par pane_build (tous panneaux).
// WM_SETCURSOR les hit-teste EN DIRECT : un flag pose au rendu serait en retard d'une frame
// (WM_SETCURSOR arrive AVANT le WM_MOUSEMOVE qui re-rend) -> curseur <-> qui colle apres avoir
// quitte la zone. Meme approche que divider_at pour les separateurs de panneaux.
// (Champ de saisie du popup MODAL ouvert : ui_modal_field, dans le kit -- ui/ui_frame.h.)

#define COLBAR_MAX (COL_COUNT * 16)
static int       g_colbar_n = 0;
static float     g_colbar_x[COLBAR_MAX], g_colbar_y0[COLBAR_MAX], g_colbar_y1[COLBAR_MAX];
static int       g_colresize_on   = 0;             // glissement en cours
// Vue en CASCADE (cf. emit_miller) : largeur commune des colonnes (px a 100 %, persistee), et
// glisser de la bordure d'une colonne -- declares ici, la souris et le clavier en ont besoin.
int              g_miller_col_w   = 220;
static int       g_mc_drag        = 0;
static int       g_mc_drag_x0     = 0, g_mc_drag_w0 = 0;
// Ce qui s'ouvre en colonne : un dossier, ou une archive (on la parcourt comme un dossier).
static int mc_opens(const FileEntry *e) { return e->is_dir || zip_is_archive_name(e->name); }
// "C:\a\b" -> "b" ; une racine ("C:\") reste entiere.
static int miller_supported(const Pane *p) {
    if (p->search_mode || strcmp(p->dir, BIN_PATH) == 0) return 0;
    static char one[1][1024];
    return files_path_chain(p->dir, one, 1) > 0;
}

static const char *mc_base(const char *p) {
    const char *b = strrchr(p, '\\');
    return (b && b[1]) ? b + 1 : p;
}
static int       g_colresize_pane = -1;
static unsigned char g_colresize_side[COL_COUNT];  // par ColId : 1 = colonne du groupe DROIT (fixe)
static float     g_colresize_frac0[COL_COUNT];     // fractions au moment du press (par ColId)
static float     g_colresize_W0   = 1.0f;          // largeur du groupe droit au press (rlim - bx0)
static ColId     g_colresize_ln   = COL_COUNT;     // voisine de GAUCHE fixe (COL_COUNT si c'est Nom)
static float     g_colresize_lnfrac0 = 0.0f;       // sa fraction au press
static float     g_colresize_bx0  = 0.0f;          // frontiere au press
static float     g_colresize_grab = 0.0f;          // x souris - frontiere, au press
static float     g_colresize_bxmin = 0.0f;         // bornes de la frontiere pendant le drag
static float     g_colresize_bxmax = 1e9f;
// ANIMATION du deplacement de colonnes (reordonnancement par drag ou par le menu "Decaler") :
// chaque colonne porte un OFFSET visuel en px (par ColId) qui converge vers 0 via anim_approach
// -- au moment de l'echange on pose off = ancien_x - nouveau_x, et la colonne GLISSE vers sa
// place. Purement visuel : hit-tests et clics utilisent les positions finales. L'option
// "Animations" (g_anim_enabled) coupe tout : offsets jamais poses -> saut instantane, comme
// les autres animations de l'appli.
static float     g_colanim_off[COL_COUNT];   // offset visuel par ColId (px)
static ColEntry  g_colanim_prev[COL_COUNT];  // ordre AVANT la mutation (snapshot)
static int       g_colanim_req = -1;         // panneau dont pane_build doit calculer les offsets
// Snapshot de l'ordre courant AVANT un cols_move ; un seul par frame (les echanges en cascade
// d'un meme geste se mesurent depuis l'ordre du DEBUT de frame).
static void colanim_snapshot(int pane_idx) {
    if (!g_anim_enabled) return;
    if (g_colanim_req < 0) memcpy(g_colanim_prev, g_cols, sizeof(g_colanim_prev));
    g_colanim_req = pane_idx;
}
static float     g_colmenu_rx = 0, g_colmenu_ry = 0, g_colmenu_rw = 0, g_colmenu_rh = 0;
static int       mouse_over_colmenu(void);           // defini pres de draw_colmenu
static PaneNode *g_tabxclose_leaf = NULL;            // fermetures MULTIPLES differees
static int       g_tabxclose_mode = 0;               // 1 = les autres, 2 = a gauche, 3 = a droite
static int       g_tabxclose_pivot = -1;
static PaneNode *g_tabdup_leaf = NULL;               // dupliquer l'onglet...
static int       g_tabdup_pos  = -1;                 // ...a cette position
static int       g_copyother_req = 0;                // 1 = copier, 2 = deplacer vers l'autre panneau
int              g_order_req    = 0;                 // -1 monter / +1 descendre (rangement manuel) ;
                                                     // differe pour la meme raison que g_rotate_req
static int       g_rotate_req    = 0;                // +1 horaire / -1 antihoraire, applique en debut de frame
                                                     // (differe : peut etre demande PENDANT l'emission)

// TOAST : petit message ephemere en bas de la fenetre (retour des actions silencieuses).
static char   g_toast_text[256] = "";
static double g_toast_t0 = -1.0;                     // instant d'affichage (double, convention temps)

// Navigation-selection DIFFEREE (Emplacement clique en recherche, cible d'un .lnk) :
// aller a g_locnav_dir puis y selectionner g_locnav_name a l'arrivee du scan. -- extern dans ui_state.h
char g_locnav_dir[1024] = "";
char g_locnav_name[520] = "";

// Drag-and-drop d'un onglet vers un panneau.
static int   g_drag_armed   = 0;   // bouton enfonce sur un onglet (pas encore un drag)
static int   g_drag_arm_tab = -1;  // onglet (index pool) potentiellement glisse
static int   g_drag_x0 = 0, g_drag_y0 = 0;
static int   g_drag_tab     = -1;  // onglet (index pool) en cours de glissement (-1 = aucun)
// --- Balayage de selection a la case a cocher ---------------------------------------------
// Presser la case d'une ligne PUIS glisser etend la selection aux lignes survolees. Le geste
// definit une BANDE, toujours ancree sur la ligne pressee : l'autre extremite suit le
// pointeur, dans un sens comme dans l'autre. Reculer retire donc les lignes qu'on avait
// depassees -- se tromper d'une ligne ne coute plus le geste entier.
//
// Deux consequences sur l'etat garde ici :
//  - l'etat obtenu sur la ligne pressee (cochee ou decochee) pilote tout le geste : on IMPOSE
//    cet etat a la bande, on ne bascule pas ligne par ligne (sinon le moindre va-et-vient du
//    pointeur ferait clignoter la selection) ;
//  - une ligne qui SORT de la bande doit retrouver ce qu'elle etait AVANT le geste, et non
//    l'inverse de l'etat peint. D'ou la photo : une ligne deja selectionnee, survolee puis
//    quittee, reste selectionnee.
static int   g_cbsweep_on    = 0;   // balayage en cours (bouton tenu)
static int   g_cbsweep_pane  = -1;  // panneau ou il a demarre (les autres l'ignorent)
static int   g_cbsweep_state = 1;   // etat a peindre : 1 = selectionner, 0 = deselectionner
static int   g_cbsweep_from  = -1;  // ligne pressee : la bande part TOUJOURS d'elle
static int   g_cbsweep_to    = -1;  // autre extremite, celle qui suit le pointeur
static unsigned char *g_cbsweep_snap = NULL;   // selection AVANT le geste, une valeur par ligne
static int   g_cbsweep_snap_n = 0;

// Fin du geste : la selection posee reste telle quelle, seule la photo est rendue.
static void cbsweep_end(void) {
    free(g_cbsweep_snap); g_cbsweep_snap = NULL; g_cbsweep_snap_n = 0;
    g_cbsweep_on = 0; g_cbsweep_pane = -1; g_cbsweep_from = -1; g_cbsweep_to = -1;
}

// --- Rectangle de selection (presser dans le VIDE et glisser) --------------------------------
// L'ancre est gardee en coordonnees de CONTENU (defilement compris), pas en pixels d'ecran :
// pendant le geste la liste defile toute seule des qu'on approche d'un bord, et une ancre en
// pixels glisserait alors avec le contenu -- le rectangle se mettrait a grandir par le haut
// alors que la souris n'a pas bouge. En coordonnees de contenu, l'ancre reste collee a la ligne
// ou le geste a commence, ce qui est ce que l'utilisateur voit.
static int   g_marq_on    = 0;    // rectangle en cours (bouton tenu)
static int   g_marq_pane  = -1;   // panneau ou il a demarre (les autres l'ignorent)
static int   g_marq_add   = 0;    // Ctrl tenu au depart : on AJOUTE, on ne remplace pas
static int   g_marq_moved = 0;    // seuil franchi ? en deca c'est un simple clic, pas un geste
// x et y sont TOUS DEUX relatifs au coin de la liste, y incluant le defilement. La grille a
// besoin de x pour calculer ses colonnes ; partager la convention evite d'avoir deux regles.
static float g_marq_ax = 0.0f, g_marq_ay = 0.0f;   // ancre
static float g_marq_bx = 0.0f, g_marq_by = 0.0f;   // point courant
static int   g_marq_d0 = 0, g_marq_d1 = -1;        // bande de lignes (ou de RANGEES) couverte
static unsigned char *g_marq_snap = NULL;   // selection AVANT le geste (pour le mode additif)
static int   g_marq_snap_n = 0;

static void marq_end(void) {
    free(g_marq_snap); g_marq_snap = NULL; g_marq_snap_n = 0;
    g_marq_on = 0; g_marq_pane = -1; g_marq_add = 0; g_marq_moved = 0;
}

// Appui sur un element DEJA selectionne : c'est peut-etre le debut d'un glisser de toute la
// selection. Ramener la selection a ce seul element des l'appui (ou le deselectionner, avec
// Ctrl) amputerait ce qu'on s'apprete a emporter. Le choix attend donc le relachement : s'il
// arrive sans glisser, il s'applique ; si le glisser part, il est abandonne.
static int      g_selpress_pane = -1;   // -1 = rien en attente
static int      g_selpress_di   = -1;
static int      g_selpress_ctrl = 0;
static unsigned g_selpress_gen  = 0;    // g_sel_gen a l'appui : si la selection a change depuis, le choix est perime
static void selpress_release(void);     // (definie avec press_select, avant pane_build)
static int   g_drop_tab     = -1;  // depot a appliquer (differe)
static int   g_drop_x = 0, g_drop_y = 0;
// g_hover_link / g_hover_text : etat de frame du kit (ui/ui_frame.c).
static int   g_filter_editing = 0; // le champ de filtre du panneau focus a-t-il le focus clavier ?
static EditField g_filter_ef = {0}; // curseur + selection + glissement du champ de filtre (buffer = P->filter_input)

// Ctrl+C / Ctrl+X / Ctrl+V dans un champ EditField. Renvoie 1 si la touche a ete CONSOMMEE
// (meme sans effet : sans selection, Ctrl+C ne doit pas retomber dans les raccourcis globaux
// et declencher une copie de FICHIERS). `unquote` : retire les guillemets englobants du texte
// colle -- vrai pour un champ de CHEMIN (notre "Copier le chemin" et celui de l'Explorateur en
// mettent), faux pour un champ de recherche ou les guillemets peuvent etre voulus.
int ef_clipboard_key(EditField *e, char *buf, int cap, unsigned key, int ctrl,
                     int unquote, HWND hwnd) {
    if (!ctrl) return 0;
    if (key == 'C' || key == 'X') {
        if (ef_has_sel(e)) {
            int lo = ef_sel_lo(e), ln = ef_sel_hi(e) - lo;
            char part[1024];
            if (ln >= (int)sizeof(part)) ln = (int)sizeof(part) - 1;
            memcpy(part, buf + lo, (size_t)ln);
            part[ln] = 0;
            fileops_copy_text(part, hwnd);
            if (key == 'X') ef_del_sel(e, buf);
        }
        return 1;
    }
    if (key == 'V') {
        char clip[1024];
        if (fileops_paste_text(clip, sizeof(clip))) {
            char *t = clip;
            if (unquote) {
                int tl = (int)strlen(t);
                while (tl > 0 && (t[tl - 1] == ' ' || t[tl - 1] == '	')) t[--tl] = 0;
                while (*t == ' ' || *t == '	') { t++; tl--; }
                if (tl >= 2 && t[0] == '"' && t[tl - 1] == '"') { t[tl - 1] = 0; t++; }
            }
            ef_insert_text(e, buf, cap, t);
        }
        return 1;
    }
    return 0;
}
static int   g_search_toggle = -1; // bascule du mode recherche a appliquer (index pool, differe)

// Drag-and-drop d'un PANNEAU entier (feuille + tous ses onglets), saisi par une zone
// vide de sa barre d'onglets.
static int       g_pdrag_armed  = 0;   // bouton enfonce sur la barre (pas encore un drag)
static int       g_pdrag_active = 0;   // glissement de panneau en cours ?
static PaneNode *g_pdrag_leaf   = NULL;// panneau arme/glisse
static int       g_pdrag_x0 = 0, g_pdrag_y0 = 0;
static PaneNode *g_pdrop_leaf   = NULL;// depot de panneau a appliquer (differe)
static int       g_pdrop_x = 0, g_pdrop_y = 0;

// =============================== § Etat global UI =============================
// g_dirty, g_dpi_scale : etat de frame du kit (ui/ui_frame.c). Taille du backbuffer
// (g_surf_w/h) et fenetre reduite (g_minimized) : squelette du kit (ui/appwin.c).
// Drag SORTANT de fichiers : arme au PRESS sur une ligne (dans l'emission), demarre dans
// WM_MOUSEMOVE apres ~5px de mouvement (DoDragDrop bloque jusqu'au lacher).
// Activation DIFFEREE de la fenetre : un appui dans la zone cliente d'une fenetre inactive ne
// la fait pas passer devant tout de suite (cf. WM_MOUSEACTIVATE). Vaut le message d'appui
// (WM_LBUTTONDOWN / WM_RBUTTONDOWN) tant que le relache n'a pas tranche, 0 sinon.
static int   g_activate_pending = 0;
static int   g_fdrag_arm = 0;
static int   g_fdrag_x0 = 0, g_fdrag_y0 = 0;

// Clic DROIT : le menu contextuel s'ouvre au RELACHEMENT (facon Explorateur), car le press
// peut devenir un DRAG DROIT (menu "Copier ici / Deplacer ici" au lacher, cf. dragdrop.c).
static int   g_rpress = 0;           // press droit CETTE frame (la build arme le drag droit)
static int   g_rdown_consumed = 0;   // le DOWN a ete traite (modal) : pas de menu au UP
static int   g_rdrag_arm = 0;        // drag droit arme sur une ligne/cellule
static int   g_rdrag_x0 = 0, g_rdrag_y0 = 0;

// Touche MENU (VK_APPS) : demande differee de menu contextuel au CLAVIER.
// 1 = sur la ligne selectionnee (ancre sur la ligne), 2 = menu de fond du panneau.
static int   g_appsmenu_req = 0;

// --- Drag-and-drop : CIBLES FINES. Pendant qu'un drag OLE survole la fenetre (g_dnd_active),
// l'emission enregistre chaque rectangle "deposable" (ligne de dossier, cellule de grille,
// element de sidebar, onglet, segment du fil d'Ariane) avec son chemin. dnd_resolve_target
// les consulte AVANT de retomber sur "le dossier du panneau". Re-rempli a chaque frame ;
// vide (cout nul) hors drag. Les viewports servent a l'auto-scroll pres des bords.
typedef struct DndRect { float x, y, w, h; int kind; char path[1024]; } DndRect;   // kind : 0=ligne/cellule, 1=sidebar, 2=onglet, 3=segment ariane
#define DND_RECT_MAX 256
static DndRect g_dnd_rects[DND_RECT_MAX];
static int     g_dnd_rects_n = 0;
static int     g_dnd_kind = 0;          // kind de la cible RESOLUE (-1 = panneau entier)
typedef struct DndView { Pane *pane; float x, y, w, h; } DndView;
static DndView g_dnd_views[16];
static int     g_dnd_views_n = 0;

static void dnd_reg_rect(float x, float y, float w, float h, int kind, const char *path) {
    if (!g_dnd_active || g_dnd_rects_n >= DND_RECT_MAX || !path || !path[0]) return;
    DndRect *r = &g_dnd_rects[g_dnd_rects_n++];
    r->x = x; r->y = y; r->w = w; r->h = h; r->kind = kind;
    snprintf(r->path, sizeof(r->path), "%s", path);
}

static void dnd_reg_view(Pane *pane, float x, float y, float w, float h) {
    if (!g_dnd_active || g_dnd_views_n >= 16) return;
    DndView *v = &g_dnd_views[g_dnd_views_n++];
    v->pane = pane; v->x = x; v->y = y; v->w = w; v->h = h;
}
static int   g_hampop_open = 0; // popup du hamburger (menu d'application) ouvert ?

// Panneau d'HISTORIQUE, ouvert par la ligne de derniere action. Le journal existait deja et ne
// se montrait a personne ; ce panneau est sa fenetre. Il ne s'invente aucun pouvoir : seule la
// plus recente peut etre annulee, comme Ctrl+Z. Les autres menent a leur dossier, ce dont on a
// en pratique le plus souvent besoin -- "j'ai fait quelque chose il y a dix minutes, c'etait ou ?"
// Annulation DEMANDEE depuis le panneau. Comme tout ce qui change l'etat, elle est differee :
// undo_apply soumet des operations et rafraichit les listes, ce qu'on ne peut pas faire au
// milieu de l'emission des formes de l'image en cours.
static int   g_hist_undo_req = 0;
static int   g_hist_dismiss_req = 0;   // indice + 1 de l'entree a retirer (0 = aucune)
static int   g_hist_clear_req = 0;
static int   g_histpop_open = 0;
static int   g_histpop_exp  = -1;   // ligne depliee (-1 = aucune) ; une seule a la fois, pour
                                    // que la hauteur du panneau reste previsible
static float g_histpop_x, g_histpop_y, g_histpop_w, g_histpop_h;

static int mouse_over_histpop(void) {
    return g_histpop_open && g_mouse_x >= g_histpop_x && g_mouse_x < g_histpop_x + g_histpop_w &&
           g_mouse_y >= g_histpop_y && g_mouse_y < g_histpop_y + g_histpop_h;
}


// --- COLLECTIONS : leur section dans la barre laterale ---------------------------------------
// Ce sont des DESTINATIONS, comme les marque-pages : elles vivent dans la barre laterale, sous eux
// (les deux sections que l'utilisateur remplit lui-meme). Les lignes sont des cibles de depot.
static int g_cols_collapsed = 0;   // section "Collections" repliee

// Nommage SUR PLACE. Creer une collection puis aller la nommer ailleurs serait deux gestes pour
// une seule intention -- et un panneau modal par-dessus le panneau qu'on vient d'ouvrir.
static int       g_colname_id  = -1;    // collection en cours de nommage (-1 = aucune)
static char      g_colname_buf[COL_NAME_MAX] = "";
static EditField g_colname_ef;

// Mutations DIFFEREES : demandees pendant l'emission, executees hors d'elle. Creer, supprimer ou
// naviguer au milieu d'un dessin invaliderait ce que la frame est en train de parcourir.
static int  g_col_create_req = 0;
static int  g_col_delete_req = -1;      // numero a supprimer
static int  g_col_nav_req    = -1;      // numero a ouvrir
static int  g_col_back_req   = 0;       // sortir de la collection ouverte (= precedent)
// Marque BREVE sur la ligne qui vient de recevoir un depot : elle confirme un fait accompli, la
// ou une progression avant le depot aurait annonce une attente.
static int    g_col_flash_id = -1;
static double g_col_flash_t0 = 0.0;     // instant absolu : double (jamais float, cf. convention)
#define COL_FLASH_MS 700.0

// Menu du CLIC DROIT sur une collection de la barre : ouvrir, renommer, supprimer.
static int   g_colrm_open = 0, g_colrm_id = -1;
static float g_colrm_x, g_colrm_y, g_colrm_rx, g_colrm_ry, g_colrm_rw, g_colrm_rh;
static int mouse_over_colrm(void) {
    return g_colrm_open && g_mouse_x >= g_colrm_rx && g_mouse_x < g_colrm_rx + g_colrm_rw &&
           g_mouse_y >= g_colrm_ry && g_mouse_y < g_colrm_ry + g_colrm_rh;
}

// Nommage sur place d'une collection (creee a l'instant, ou renommee) : le nom actuel, selectionne.
static void colname_begin(int id) {
    g_colname_id = id;
    g_cols_collapsed = 0;   // la ligne a nommer doit etre a l'ecran
    snprintf(g_colname_buf, sizeof(g_colname_buf), "%s", col_name(id));
    ef_select_all(&g_colname_ef, g_colname_buf);
    g_dirty = 1;
}
// Valide le nom tape. Vide : la collection garde le sien plutot que de devenir anonyme.
static void colname_commit(void) {
    if (g_colname_id < 0) return;
    if (g_colname_buf[0]) { col_set_name(g_colname_id, g_colname_buf); settings_mark_dirty(); }
    g_colname_id = -1;
    g_dirty = 1;
}

// Popup SELECTEUR D'ONGLET (4e bouton) : etat + dessin extraits dans app/tabsw.c (voir tabsw.h,
// inclus plus bas). main.c ne fait que router les evenements WM_* sur cet etat (facon tfpop).
// Wrappers d'edition de champ texte (definis plus bas, appeles depuis les handlers WM_*).
static void  filt_word_bounds(const char *s, int off, int *start, int *end);
static int   caret_at_x_f(Font *f, const char *s, float x);
static int   word_left(const char *s, int off);
static int   word_right(const char *s, int off);
static int   mouse_over_hampop(void);   // defini plus bas (rect calcule a la frame)

static int   entry_filter_ok(const FileList *fl, int i, const char *base, const char *filter);
static Color labelcolor_to_color(unsigned argb);
static float tag_dots_w(Font *f, unsigned long long mask);
static void  emit_tag_dots(Arena *a, Font *f, const Theme *th, unsigned long long mask, float x, float cy, int on_accent,
                           float clx, float cly, float clw, float clh);
// "tag:Nom" -> bit de l'etiquette (son rang), 0 si aucune ne porte ce nom. Le nom tape se compare
// replie (casse ET accents), comme tout ce qu'on tape dans un champ de recherche : "tag:ete"
// trouve "Ete" accentue ; '_' tient lieu d'espace.
static void tag_fold(const char *s, char *out, int cap) {
    smatch_fold(s, out, cap);
    for (char *p = out; *p; p++) if (*p == '_') *p = ' ';
}
static unsigned long long tag_name_bit(const char *name) {
    char want[160], have[160];
    tag_fold(name, want, (int)sizeof(want));
    for (int i = 0, n = col_count(); i < n; i++) {
        tag_fold(col_name(col_id_at(i)), have, (int)sizeof(have));
        if (strcmp(want, have) == 0) return 1ull << i;
    }
    return 0;
}

// Zone cliquable de la ligne "derniere action", dans la barre d'etat. Posee au dessin (elle
// depend de la largeur du texte), lue par la boucle de messages.
static float g_histbtn_x0 = 0.0f, g_histbtn_x1 = 0.0f, g_histbtn_y0 = 0.0f, g_histbtn_y1 = 0.0f;

static void  refresh_pane(int idx);
static void  pane_patch_flush(int idx);   // modifications en attente d'une relecture (cf. watcher_drain)
static int   pane_patch_structure(Pane *p);   // file d'evenements appliquee sans relire (cf. watcher_drain)
static void  refresh_from_watch(int idx);     // rafraichissement du veilleur, a sa cadence

static void  hist_phrase(const UndoInfo *u, char *out, int cap);
static void  hist_when(double when, char *out, int cap);

// --- BANDEAU DE PASTILLES DU BAS ---------------------------------------------------------------
// Le portrait du dossier : ce qu'il contient, par nature, avec les comptes exacts. Seules les
// categories PRESENTES s'affichent -- un dossier de photos et un dossier de code n'ont alors pas
// la meme barre, et c'est ce qui donne a chacun une allure.
//
// Les categories sont DISJOINTES et les comptes s'additionnent au total : un fichier tombe dans
// sa categorie, ou dans "Autres" s'il n'en a aucune. Des pastilles qui se recouvriraient
// ("Fichiers" a cote de "Images") ne se liraient plus comme un partage.
typedef struct { unsigned bit; StrId lbl; } ScopePill;
static const ScopePill SPILLS[] = {
    { QK_DIR,     STR_FQ_FOLDERS  },
    { QC_IMAGE,   STR_FQ_IMAGES   },
    { QC_VIDEO,   STR_FQ_VIDEOS   },
    { QC_AUDIO,   STR_FQ_AUDIO    },
    { QC_DOC,     STR_FQ_DOCS     },
    { QC_ARCHIVE, STR_FQ_ARCHIVES },
    { QC_CODE,    STR_FQ_CODE     },
    { QK_FILE,    STR_SCOPE_OTHER },   // fichier sans categorie connue
};
#define SPILLS_N ((int)(sizeof(SPILLS) / sizeof(SPILLS[0])))

// Categorie d'une entree, en bits. QK_FILE sert de fourre-tout : un fichier qu'aucune categorie
// ne reclame appartient a "Autres", ce qui garde le partage complet.
static unsigned entry_cats(const FileEntry *e) {
    if (!e) return 0;
    return query_entry_cats(e->name, e->is_dir);
}

// 1 si la ligne est ECARTEE par les pastilles actives (0 = aucune pastille, donc rien d'ecarte).
static int scope_out(const Pane *p, const FileEntry *e) {
    if (!p->scope_cats) return 0;
    return (entry_cats(e) & p->scope_cats) == 0;
}

// Recompte les categories du listing AFFICHE. O(n) : on ne le refait que si le listing a change,
// jamais par image -- sur cent mille entrees ce serait intenable a 165 images par seconde.
static void scope_tally(Pane *p) {
    static char  last_dir[MAX_TABS][1024];
    static char  last_flt[MAX_TABS][128];
    static int   last_n[MAX_TABS], last_gen[MAX_TABS], last_sm[MAX_TABS];
    int ti = (int)(p - g_tabs);
    if (ti < 0 || ti >= MAX_TABS) return;
    int n = pane_disp_count(p);
    int gen = p->scan_gen + p->search_gen;
    if (n == last_n[ti] && gen == last_gen[ti] && p->search_mode == last_sm[ti] &&
        strcmp(last_dir[ti], p->dir) == 0 && strcmp(last_flt[ti], p->filter) == 0) return;
    last_n[ti] = n; last_gen[ti] = gen; last_sm[ti] = p->search_mode;
    snprintf(last_dir[ti], sizeof(last_dir[ti]), "%s", p->dir);
    snprintf(last_flt[ti], sizeof(last_flt[ti]), "%s", p->filter);

    for (int i = 0; i < SPILLS_N; i++) p->cat_count[i] = 0;
    // En RECHERCHE, aucune : les resultats ont leurs propres pastilles de type (dans la requete),
    // et leur liste filtree est batie par la recherche, qui ignore celles du dossier -- une
    // pastille cliquee n'y retirerait rien.
    if (p->search_mode) return;
    // On compte AVANT l'effet des pastilles, jamais apres : compter le listing affiche ferait
    // disparaitre toutes les autres pastilles des qu'on en active une -- et il n'y aurait plus
    // aucun moyen de revenir. Le listing se recompte donc depuis la source, avec le filtre
    // texte et la visibilite mais SANS le test de categorie.
    // Categories deja classees avec le listing (Pane.cats) : plus aucun classement de nom ici --
    // 100 000 classements coutaient 40 a 80 ms, et chaque ajout au listing les relancait.
    const unsigned *pc = (p->cats && p->cats_entries == p->files.entries && p->cats_n == p->files.count)
                       ? p->cats : NULL;
    for (int i = 0; i < p->files.count; i++) {
        FileEntry *e = &p->files.entries[i];
        if (!entry_filter_ok(&p->files, i, p->dir, p->filter)) continue;
        if (entry_hidden(p, e)) continue;
        unsigned c = pc ? pc[i] : entry_cats(e);
        for (int k = 0; k < SPILLS_N; k++) if (c & SPILLS[k].bit) p->cat_count[k]++;
    }
}

// Reconstruction de la liste filtree demandee par les pastilles. DIFFEREE comme tout ce qui
// change l'etat : elle re-trie et peut invalider la selection, ce qu'on ne peut pas faire au
// milieu de l'emission des formes de l'image en cours.
static int   g_scope_rebuild = 0;   // indice du panneau + 1

// Masquage par les pastilles : une ligne ecartee sort de la liste filtree.
static int scope_hidden(const Pane *p, const FileEntry *e) {
    return scope_out(p, e);
}

static int      g_icongrid = 0;         // DEBUG : grille d'icones (F10) pour identifier les codepoints Segoe
static unsigned g_icongrid_base = 0xE700;
static int g_prof_show = 0;   // DEBUG : superposition du profil de frame (F11)
// Defilement de la barre laterale. Son contenu (recents, marque-pages, lecteurs, emplacements,
// reseau) depasse la fenetre des qu'il y a quelques entrees : sans cela, tout ce qui passe sous
// le bord bas est INATTEIGNABLE.
static float g_sb_scroll = 0.0f;
static float g_sb_maxscroll = 0.0f;                    // 0 = rien a defiler
static float g_sb_content_h = 0.0f;                    // hauteur du contenu, a la derniere pose
static ScrollView g_sb_sv;                             // sa barre (cf. ui/scroll.h)
static float g_sb_x, g_sb_y, g_sb_w, g_sb_h;           // rect ecran, pour le test de la molette
// Largeur de la barre laterale, en unites LOGIQUES (avant mise a l'echelle DPI) : c'est elle
// qu'on persiste, pour qu'un reglage fait sur un ecran se retrouve identique sur un autre.
// Largeur par DEFAUT de la barre laterale, en unites logiques. Elle etait a 180, ce qui ne
// suffisait a personne : une entree indentee dispose de 180 - 32 (indentation) - 16 (icone) - 20
// (marges) = 112 px pour son nom, et "Lokaler Datenträger (C:)" en demande 144. Le francais
// passait de justesse, l'allemand non -- ce n'etait donc pas un probleme de langue mais une barre
// trop etroite pour ce qu'on lui demande d'afficher.
// 250 laisse de la marge a la plus longue des six langues, et se rapproche du volet de
// l'Explorateur (mesure a 300 px sur cette machine). C'est un DEFAUT : la barre reste
// redimensionnable au glisser, et sa largeur est persistee des qu'on y touche.
#define SIDEBAR_W_DEFAULT 250
float g_sidebar_w = (float)SIDEBAR_W_DEFAULT;
#define SIDEBAR_W_MIN 120.0f
// Plancher de la colonne Nom quand le panneau devient etroit : en pixels LOGIQUES. En pixels bruts,
// il fondait avec l'echelle -- a 250 %, 120 px ne laissaient que l'icone et "..".
#define NAME_MIN_W (120.0f * g_dpi_scale)
// Un cran de molette : 60 px logiques. En pixels bruts, un cran ne descendait plus que d'une
// fraction de ligne a forte echelle (les lignes, elles, grandissent).
#define WHEEL_STEP (60.0f * g_dpi_scale)
#define SIDEBAR_W_MAX 520.0f
static int g_sbdrag = 0;                               // frontiere en cours de glissement

// Frontiere entre la barre laterale et le contenu. Bande de +-4 px : assez large pour se
// saisir sans viser, assez etroite pour ne pas voler de clics aux lignes voisines.
static int sb_border_at(int x, int y) {
    if (!g_sidebar_shown || g_sb_w < 1.0f) return 0;   // masquee : rien a redimensionner
    float bx = g_sb_x + g_sb_w;
    return (float)x >= bx - 4.0f * g_dpi_scale && (float)x <= bx + 4.0f * g_dpi_scale &&
           (float)y >= g_sb_y && (float)y < g_sb_y + g_sb_h;
}
static void draw_icon_grid(const Theme *th, int w, int h);   // defini plus bas

int          g_lbtn_held = 0;              // bouton gauche tenu (etat "appuye" des controles)
static ScrollView g_tfpop_sv;              // barre du popup de filtre par type (cf. ui/scroll.h)
int   g_font_rebuild_pending = 0;   // rebuild de police DIFFERE en debut de frame (jamais
                                           // pendant l'emission : les shapes referencent l'atlas)
void  apply_system_scheme(void);        // suivi clair/sombre (WM_SETTINGCHANGE)
static void  typeahead_char(unsigned int cp);  // recherche par frappe (WM_CHAR)

int   cmd_run(int action, HWND hwnd);   // execute une action de la palette (defini plus bas)
static int   g_frame_count = 0;
// g_mouse_x/y, arenes g_frame_arena/g_small_arena, polices g_font/g_menu_font, g_click/
// g_dblclick/g_rclick et leurs modificateurs, g_overlay_start : etat de frame du kit
// (ui/ui_frame.c).
// (contexte graphique : possede par le renderer depuis le decouplage GPU, cf. renderer.h)

// Etats d'interaction (consommes pendant la construction de la frame).
int g_rename_batch = 0;   // le renommage en cours porte-t-il sur plusieurs elements ? cf. app.h
int g_col_new_from_sel = 0;   // le menu veut une collection neuve pour la selection ; cf. app.h
static int g_win_active = 1;   // la fenetre a-t-elle le focus ? (bande titre assombrie)
static int g_winbtn_armed = -1;   // bouton fenetre PRESSE (0=chevron,1=reduire,2=agrandir,3=fermer) :
                                  // l'action ne part qu'au RELACHEMENT sur le meme bouton
int g_nav_into = -1;      // index (dans P->files) du dossier ou entrer (-1 = aucun)
int g_nav_up   = 0;       // demande de remonter au parent
int g_nav_back = 0;       // demande "precedent" (historique)
int g_nav_forward = 0;    // demande "suivant" (historique)
char g_newtab_path[1024] = "";   // demande differee : ouvrir ce chemin dans un NOUVEL onglet ("" = aucune)
char        g_nav_path[1024] = "";  // demande de naviguer (fil d'Ariane) -- extern dans ui_state.h

// --- Dossiers RECENTS : ring "plus recent en tete", dedoublonne. Alimente a chaque changement
//     de dossier du panneau actif (cf. render_frame). Affiche dans la section "Recents" du Go To.
// RECENTS_MAX (app.h) : ceux qu'on memorise ; g_recents_shown, ceux qu'on montre.
static char g_recents[RECENTS_MAX][1024];
static int  g_recents_n = 0;
static int  g_recents_collapsed = 0;   // section "Recents" repliee dans la sidebar

// --- Suppression DEFINITIVE en attente de confirmation ---------------------------------------
// La question se pose HORS frame. Une boite modale ouverte pendant l'emission pomperait des
// messages, donc des frames, et l'arene serait recyclee sous les chemins qu'on tient -- exactement
// le piege du glisser sortant. D'ou la copie hors arene, et le traitement en fin de boucle.
static StrList g_dp_list;              // les chemins (copies hors arene)
static int    g_dp_reason = 0;
static int   *g_dp_sel = NULL;
static int    g_dp_sel_n = 0;
static int    g_dp_pane = -1, g_dp_gen = 0;
static char   g_dp_dir[1024] = "";

static void delperm_clear(void) {
    strlist_free(&g_dp_list);
    free(g_dp_sel);   g_dp_sel = NULL;   g_dp_sel_n = 0;
}

void delperm_request(const char *const *paths, int n, int reason,
                     const int *sel, int sel_n) {
    if (n <= 0 || !paths) return;
    delperm_clear();                       // une demande chasse l'autre : jamais deux en vol
    // Tout ou rien : un effacement sans retour ne porte jamais sur une liste a laquelle il
    // manquerait des chemins -- ni sur une selection (`sel`) decalee par un trou.
    for (int i = 0; i < n; i++)
        if (paths[i] && !strlist_add(&g_dp_list, paths[i])) { delperm_clear(); return; }
    if (sel && sel_n > 0) {
        g_dp_sel = (int *)malloc(sizeof(int) * (size_t)sel_n);
        if (g_dp_sel) { memcpy(g_dp_sel, sel, sizeof(int) * (size_t)sel_n); g_dp_sel_n = sel_n; }
    }
    g_dp_reason = reason;
    g_dp_pane   = g_active;
    g_dp_gen    = P->search_mode ? P->search_gen : 0;
    snprintf(g_dp_dir, sizeof(g_dp_dir), "%s", P->dir);
}

// Pose la question et, si oui, soumet. Appelee depuis la boucle, JAMAIS pendant une frame.
static void delperm_flush(HWND hwnd) {
    if (g_dp_list.n <= 0) return;
    // On prend la liste et on la vide TOUT DE SUITE : la boite pompe, une frame peut passer, et
    // une demande qui survivrait a sa propre question se reposerait indefiniment.
    StrList pl = strlist_take(&g_dp_list);
    char **paths = pl.v; int n = pl.n;
    int   *sel   = g_dp_sel;   int sel_n = g_dp_sel_n;
    int reason = g_dp_reason, pane = g_dp_pane, gen = g_dp_gen;
    char dir[1024]; snprintf(dir, sizeof(dir), "%s", g_dp_dir);
    g_dp_sel = NULL; g_dp_sel_n = 0;

    wchar_t msg[1024], title[128];
    char body[512];
    const char *lead = (reason == 1) ? tr(STR_DELPERM_NOBIN) : tr(STR_DELPERM_ASK);
    if (n == 1) {
        const char *nm = strrchr(paths[0], '\\');
        nm = nm ? nm + 1 : paths[0];
        char quoted[300];
        snprintf(quoted, sizeof(quoted), tr(STR_QUOTE), nm);   // guillemets de la langue
        snprintf(body, sizeof(body), "%s\n\n%s\n\n%s", lead, quoted, tr(STR_DELPERM_WARN));
    } else {
        snprintf(body, sizeof(body), "%s (%d)\n\n%s", lead, n, tr(STR_DELPERM_WARN));
    }
    MultiByteToWideChar(CP_UTF8, 0, body, -1, msg, 1024);
    MultiByteToWideChar(CP_UTF8, 0, tr(STR_DELPERM_TITLE), -1, title, 128);

    // Boite NATIVE, et defaut sur NON. Un effacement sans retour merite l'avertissement que le
    // systeme sait poser, et le bouton sur lequel on tombe en tapant Entree ne doit pas detruire.
    int yes = MessageBoxW(hwnd, msg, title,
                          MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2 | MB_TASKMODAL) == IDYES;
    if (yes) {
        FopCtx c = {0};
        c.pane = pane; c.gen = gen;
        c.no_journal = 1;                  // rien a annuler : il n'y a plus rien a ramener
        snprintf(c.dir, sizeof(c.dir), "%s", dir);
        fileops_delete_permanent((const char *const *)paths, n, hwnd, &c, sel, sel_n);
    }
    strlist_free(&pl); free(sel);
    g_dirty = 1;
}

// Affiche un TOAST (message ephemere, bas centre). printf-style. Declare dans app.h.
void app_toast(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_toast_text, sizeof(g_toast_text), fmt, ap);
    va_end(ap);
    g_toast_t0 = now_ms();
    g_dirty = 1;
}

// Clic MILIEU sur une entree. Un DOSSIER part dans un onglet d'arriere-plan ; sur un fichier le
// geste ne fait rien -- ouvrir un fichier "dans un onglet" n'a pas de sens, et le laisser agir
// ferait du clic milieu un double-clic deguise, avec un bouton qu'on presse justement pour ne PAS
// quitter des yeux ce qu'on regarde.
static void mclick_open_bg(Pane *pane, const char *path, int is_dir) {
    if (!is_dir || !path || !path[0]) return;
    PaneNode *leaf = leaf_with_tab(g_root, (int)(pane - g_tabs));
    if (!leaf) return;
    g_tabbg_leaf = leaf;
    snprintf(g_tabbg_dir, sizeof(g_tabbg_dir), "%s", path);
}

// Ouvre un fichier et, en cas d'echec, DIT pourquoi. Un double-clic sans effet ni message ne
// permet pas de distinguer un fichier abime d'une application qui ne demarre pas -- c'est le
// defaut rapporte. Tous les sites d'ouverture passent par ici.
void open_file_reported(const char *path) {
    // Le tri de la vue active part avec le fichier : la visionneuse passe aux voisins dans cet ordre.
    if (fileops_open_view(path, P ? (int)P->sort_col : 0, P ? P->sort_desc : 0)) return;
    int e = fileops_open_last_error();
    const char *why =
        (e == SE_ERR_FNF || e == ERROR_FILE_NOT_FOUND ||
         e == SE_ERR_PNF || e == ERROR_PATH_NOT_FOUND) ? tr(STR_OPEN_NOTFOUND) :
        (e == SE_ERR_ACCESSDENIED)                     ? tr(STR_OPEN_DENIED)   :
        (e == SE_ERR_SHARE)                            ? tr(STR_OPEN_INUSE)    :
                                                         tr(STR_OPEN_BADFILE);
    const char *nm = strrchr(path, '\\');
    nm = nm ? nm + 1 : path;
    app_toast(tr(STR_OPEN_FAIL), nm, why);
    LOG("ouverture refusee : \"%s\" (code ShellExecute %d)", path, e);
}

void locnav_request(const char *dir, const char *name) {
    snprintf(g_locnav_dir,  sizeof(g_locnav_dir),  "%s", dir  ? dir  : "");
    snprintf(g_locnav_name, sizeof(g_locnav_name), "%s", name ? name : "");
    g_dirty = 1;
}

static void recents_push(const char *path) {
    if (!g_recents_track) return;                               // suivi desactive (Options)
    // Chemins DISQUE uniquement. Le prefixe "::" designe les vues qui ne sont pas des dossiers
    // -- "Ce PC", une collection -- et elles n'ont rien a faire dans une liste de dossiers
    // visites : on ne les "retrouve" pas, elles ont leur propre entree. Le test portait sur
    // path[1] == ':' pour attraper la lettre de lecteur, ce que "::col:1" satisfait aussi.
    if (!path || !path[0] || path[1] != ':') return;
    if (path[0] == ':' && path[1] == ':') return;
    settings_mark_dirty();                                       // persistance differee (recents/onglet courant)
    for (int i = 0; i < g_recents_n; i++) {                     // deja present -> remonte en tete
        if (_stricmp(g_recents[i], path) == 0) {
            for (int k = i; k > 0; k--) memcpy(g_recents[k], g_recents[k - 1], sizeof(g_recents[0]));
            snprintf(g_recents[0], sizeof(g_recents[0]), "%s", path);
            return;
        }
    }
    int n = (g_recents_n < RECENTS_MAX) ? g_recents_n + 1 : RECENTS_MAX;
    for (int k = n - 1; k > 0; k--) memcpy(g_recents[k], g_recents[k - 1], sizeof(g_recents[0]));
    snprintf(g_recents[0], sizeof(g_recents[0]), "%s", path);
    g_recents_n = n;
}

// Retire `path` des recents. 1 s'il y figurait.
static int recents_remove(const char *path) {
    for (int i = 0; i < g_recents_n; i++) {
        if (_stricmp(g_recents[i], path) != 0) continue;
        for (int k = i; k < g_recents_n - 1; k++) memcpy(g_recents[k], g_recents[k + 1], sizeof(g_recents[0]));
        g_recents_n--;
        settings_mark_dirty();
        g_dirty = 1;
        return 1;
    }
    return 0;
}

// Accesseurs partages avec la persistance (settings.c).
int         recents_count(void)      { return g_recents_n; }
const char *recents_at(int i)        { return (i >= 0 && i < g_recents_n) ? g_recents[i] : ""; }
void recents_load_append(const char *path) {   // restauration : conserve l'ordre du fichier (recent -> ancien)
    if (!path || !path[0] || g_recents_n >= RECENTS_MAX) return;
    snprintf(g_recents[g_recents_n++], sizeof(g_recents[0]), "%s", path);
}

// Libelle d'un recent : "Ce PC" traduit, nom d'un dossier connu dans la langue, sinon le dernier
// segment du chemin (le chemin entier pour une racine). Rend `buf` ou une chaine constante.
const char *recent_label(int i, char *buf, int cap) {
    const char *p = g_recents[i];
    if (_stricmp(p, THISPC_PATH) == 0) return tr(STR_SIDEBAR_DRIVES);
    if (places_known_label(p, buf, cap)) return buf;
    if (mtp_label(p, buf, cap)) return buf;   // racine d'un telephone : son nom
    const char *bs = strrchr(p, '\\');
    return (bs && bs[1]) ? bs + 1 : p;
}

// Precision d'un recent HOMONYME d'un autre recent (meme libelle, dossier different -- la liste
// n'a jamais deux fois le meme chemin) : le plus proche dossier parent qui le distingue de tous,
// comme pour les onglets (cf. tab_label_hint). Sans elle, quatre "output" se suivaient dans la
// barre laterale sans qu'on sache lequel ouvrir. 1 si une precision existe.
int recent_hint(int i, char *hint, int cap) {
    hint[0] = 0;
    const char *p = g_recents[i];
    if (p[0] == ':' && p[1] == ':') return 0;   // "Ce PC" : un nom choisi, pas un chemin
    char lb[80], lbj[80];
    const char *li = recent_label(i, lb, sizeof(lb));
    const char *others[RECENTS_MAX];
    int n = 0;
    for (int j = 0; j < g_recents_n; j++) {
        if (j == i || (g_recents[j][0] == ':' && g_recents[j][1] == ':')) continue;
        if (_stricmp(recent_label(j, lbj, sizeof(lbj)), li) == 0) others[n++] = g_recents[j];
    }
    return n > 0 && files_path_hint(p, others, n, hint, cap);
}

// --- Validite des entrees de la SIDEBAR (recents / marque-pages), en ARRIERE-PLAN ---
// Un job threadpool verifie periodiquement que chaque chemin existe encore (jamais sur
// le thread UI : un chemin reseau mort peut bloquer GetFileAttributes des secondes).
// Consommation en debut de frame : recents SUPPRIMES purges (simple historique), marque-pages
// morts GRISES (epingles par le user : c'est lui qui decide, via la poubelle), onglets poses
// sur un partage reseau re-scannes quand il tombe ou revient (cf. sbcheck_pane).
#define SBCHECK_PERIOD_MS 3000ULL
#define SBCHECK_MAX (RECENTS_MAX + BOOKMARK_MAX + MAX_TABS)
// kind : 0 recent, 1 marque-page, 2 onglet sur un partage (`tab` = son indice)
typedef struct { char path[1024]; unsigned char kind, dead; int tab; } SbCheckItem;
static SbCheckItem g_sbcheck_items[SBCHECK_MAX];
static int  g_sbcheck_n = 0;
static volatile LONG g_sbcheck_state = 0;   // 0 libre, 1 job en cours, 2 resultats prets
static unsigned long long g_sbcheck_last = 0;
static unsigned char g_bm_dead[BOOKMARK_MAX];   // marque-page introuvable (grise, clic bloque)

// Chemin sur un PARTAGE reseau ("\\serveur\partage\..."). Ni un serveur seul (ce n'est pas un
// dossier), ni les prefixes "\\?\" et "\\.\" (chemins longs, peripheriques).
static int path_on_share(const char *p) {
    return p[0] == '\\' && p[1] == '\\' && p[2] && p[2] != '?' && p[2] != '.' && !unc_is_server(p);
}

static void CALLBACK sbcheck_work(PTP_CALLBACK_INSTANCE inst, void *ctx, PTP_WORK work) {
    (void)inst; (void)ctx; (void)work;
    for (int i = 0; i < g_sbcheck_n; i++) {
        SbCheckItem *it = &g_sbcheck_items[i];
        if (it->kind == 0) {
            // Un recent ne quitte la liste que SUPPRIME : un ancetre repond, lui non (ou ce
            // n'est plus un dossier). Injoignable -- partage eteint, cle debranchee -- il
            // reviendra : le purger effacait l'historique d'un NAS a chaque coupure.
            it->dead = (unsigned char)files_path_gone(it->path);
        } else {
            wchar_t wp[1200];
            DWORD at = INVALID_FILE_ATTRIBUTES;
            if (files_long_wpath(it->path, wp, 1200) > 0) at = GetFileAttributesW(wp);
            // Un marque-page peut viser un fichier ; un onglet est toujours sur un DOSSIER.
            it->dead = (unsigned char)((at == INVALID_FILE_ATTRIBUTES) ||
                                       (it->kind == 2 && !(at & FILE_ATTRIBUTE_DIRECTORY)));
        }
        if (it->dead) {   // chemin VIRTUEL dans une archive .zip (E4) : vivant si l'archive existe
            char zp[1024], zi[1024];
            if (zip_split_path(it->path, zp, sizeof(zp), zi, sizeof(zi))) it->dead = 0;
        }
    }
    InterlockedExchange(&g_sbcheck_state, 2);
}
// --- Tree view : actions differees (traitees apres le build, entre deux frames) ---
char g_tree_toggle_path[1024] = "";  // dossier a plier/deplier ("" = aucun)
char g_tree_open_path[1024]   = "";  // entree a ouvrir/naviguer ("" = aucune)
int  g_tree_open_is_dir = 0;         // l'entree a ouvrir est-elle un dossier ?

// --- Animation de depliage/repliage d'un dossier (arbre) : le sous-arbre
//     se REVELE (hauteur qui s'ouvre, les lignes du dessous glissent). UN seul dossier anime
//     a la fois ; le repli est DIFFERE (on garde deplie le temps de l'anim). ---
static char  g_texp_path[1024] = "";   // dossier en cours d'animation ("" = aucune)
static int   g_texp_pane = -1;         // index d'onglet concerne
static float g_texp_t = 0.0f;          // progression 0..1 (1 = deplie)
static int   g_texp_target = 1;        // cible : 1 = deplier, 0 = replier
// Rogne le HAUT du clip d'une Box a `top` (cache la partie du sous-arbre encore sous le parent).
static void reveal_clip(Box *b, float top) {
    if (!b || b->clip_y >= top) return;
    b->clip_h -= (top - b->clip_y);
    b->clip_y  = top;
    if (b->clip_h < 0.0f) b->clip_h = 0.0f;
}
// Termine instantanement l'anim en cours (commit du repli differe si besoin).
static void texp_finish_now(void) {
    if (!g_texp_path[0]) return;
    if (g_texp_target == 0 && g_texp_pane >= 0 && g_texp_pane < MAX_TABS && g_tab_used[g_texp_pane])
        tree_collapse_path(&g_tabs[g_texp_pane], g_texp_path);
    g_texp_path[0] = 0; g_texp_pane = -1; g_texp_t = 0.0f;
}
static int g_scroll_to_sel = 0;  // demande d'amener la selection a l'ecran (2 = en glissant)
static int g_page_rows = 0;      // nb de lignes visibles (mis a jour a chaque frame)
static int g_grid_cols = 0;      // nb de colonnes de la grille du panneau ACTIF (0 = mode liste) ; pour le clavier
static float g_content_left = 0; // x du bord gauche de la zone des panneaux (= bord droit sidebar)
// y du bord BAS des panneaux. Le bas de la fenetre (moins sa marge), sauf quand l'inspecteur
// est en bas : la barre d'etat se pose alors au-dessus de lui, et c'est ICI que les panneaux
// doivent lui laisser sa place.
static float g_panes_bottom = 1e9f;
static float g_content_top   = 0; // y du HAUT de la zone des panneaux (leur tete comprise)
static float g_content_right = 0; // x du bord DROIT des panneaux : au-dela commence la tranche de
                                  // l'inspecteur (= largeur fenetre s'il est ferme, ou place en bas)
// Sections repliees de la barre laterale (par index d'en-tete). La section RESEAU part
// repliee : son contenu se decouvre en interrogeant les serveurs, ce qui peut prendre du
// temps ou ne jamais repondre. Le faire au demarrage, sans que personne l'ait demande, c'est
// payer une attente pour une section qu'on ne regarde pas forcement.
#define SB_SECT_NETWORK PLACES_SECT_NETWORK   // la section Reseau (identifiant, pas position)
static int   g_sb_collapsed[8] = { 0, 1 };
static int   g_thispc_collapsed = 0;   // "Ce PC" replie dans la sidebar -> masque les lecteurs
char  g_sb_sel_path[1024] = ""; // entree de sidebar SELECTIONNEE (bleu) ; "" = aucune (l'emplacement courant reste grise)
// Barre laterale au clavier : etat (cf. sbk_row, pres du dessin de la barre).
typedef struct { unsigned long long key; float y, h; short level; signed char exp; } SbkRow;
#define SBK_MAX 8192
static SbkRow g_sbk[2][SBK_MAX];
static int    g_sbk_n[2], g_sbk_buf;
static int    g_sb_kbd = 0;                 // la barre a le clavier
static unsigned long long g_sbk_key = 0;    // ligne courante (0 = aucune)
static int    g_sbk_act = 0;                // 1 = ouvrir, 2 = plier/deplier : consomme par la ligne visee
static int    g_sbk_reveal = 0;             // amener la ligne courante a l'ecran
static int    g_sbk_ate = 0;                // touche prise par la barre : son WM_CHAR ne va pas a la liste
static float  g_sbk_fy = -1.0f, g_sbk_fh;   // ligne courante dessinee cette image (cadre de focus)
enum { SBK_FOCUS = 1, SBK_OPEN = 2, SBK_TOGGLE = 4 };

static unsigned long long sbk_key(char kind, const char *s) {
    unsigned long long h = (1469598103934665603ULL ^ (unsigned char)kind) * 1099511628211ULL;
    for (; s && *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c + 32);
        h ^= c; h *= 1099511628211ULL;
    }
    return h ? h : 1;
}

// --- Menu contextuel (clic droit) ---
int   g_menu_open = 0;
float g_menu_x = 0, g_menu_y = 0;
int   g_menu_target = -1;  // entree (dans P->files) sur laquelle le menu agit (-1 = fond)
// Contexte tree view du menu contextuel (clic droit sur une ligne d'arbre) : chemin de la
// ligne visee + son type + l'index P->files (depth 0) ou -1 (enfant : renommage indisponible).
int   g_menu_tree = 0;
char  g_menu_path[1024] = "";
int   g_menu_is_dir = 0;
int   g_menu_rename_idx = -1;
// Geometrie du menu contextuel (refonte : icone + libelle + pastille de
// raccourci + fleche de sous-menu, separateurs, ombre, coins arrondis).
// (defines menu MENU_* / ICON_M_* -> menu.h)

// =============================== § Marque-pages ===============================
// Modele de donnees + helpers : DEPLACES dans bookmarks.c / bookmarks.h (inclus en tete).
// Le RENDU des marque-pages (section sidebar dans build_frame_ui, bouton de la barre
// d'outils dans pane_emit, popup de confirmation dans render_frame/window_proc) reste ICI
// et utilise l'API declaree dans bookmarks.h.

// Actions du menu : id stable, independant de la position affichee. Le menu
// affiche est variable (sur un fichier vs sur le fond du dossier), donc on
// stocke pour chaque ligne son libelle ET l'action a declencher.
// =============================== § Menu : etat ================================
// (enum ACT -> menu.h)
// (MenuItem + MENU_MAX -> menu.h)
MenuItem g_menu_items[MENU_MAX];   // liste D'AFFICHAGE aplatie
// (MNode -> menu.h)

Arena   g_menu_arena;          // (re)mise a zero a chaque ouverture de menu
MNode  *g_menu_roots[MENU_ROOTS_MAX];   // entrees racine du menu courant (cf. menu.h)
int     g_menu_nroots = 0;
float   g_menu_w = 236.0f;     // largeur DYNAMIQUE (ajustee au texte le plus long)
float   g_menu_scroll = 0.0f;  // defilement vertical (si le menu deborde en hauteur)
int     g_menu_searchable = 0; // 1 = champ de recherche de commande en haut (menus item/fond)
char    g_menu_search[128] = "";  // texte de recherche courant (filtre les commandes)
int     g_menu_cur = -1;       // item "courant" surligne : 1er a l'ouverture, suit le survol
float   g_menu_view_h = 0.0f;  // hauteur VISIBLE du menu (= contenu, ou borne si scroll)
int     g_menu_shape_start = -1;   // 1er index de shape du menu (pour la passe de rendu dediee)
int     g_menu_shape_n = 0;        // nb de shapes du menu

// Identifiants de FOCUS clavier (cf. focus_item) : stables d'une frame a l'autre, 0 = aucun.
enum { FOC_BM_YES = 1, FOC_BM_NO };   // dialogue "retirer ce marque-page ?"
// (forward decls menu -> menu.h)

// Verbes shell de 1er niveau extraits a l'ouverture (temporaire ; les libelles sont ensuite
// copies dans les MNode).
ShellMenuItem g_shellitems[48];
int           g_shellitem_n = 0;
int      g_menu_count = 0;
// Buffers pour les menus DYNAMIQUES (historique) : libelles + chemins persistants entre
// frames (label de MenuItem = pointeur, doit rester valide tant que le menu est ouvert).
char     g_menu_labels[MENU_MAX][260];
char     g_menu_paths [MENU_MAX][1024];

// --- Popup "filtre par type" (entonnoir dans l'en-tete de la colonne "Type") ---
// Meme philosophie que le menu contextuel : l'etat vit dans des globals (HORS arene de
// frame), le popup est reconstruit chaque frame depuis cet etat et dessine EN DERNIER
// (donc au-dessus), et son clic est traite en debut de frame (avant la liste). Un seul
// popup a la fois (pas d'imbrication ici), donc pas besoin de couches framebuffer.
// (defines TFPOP_* + struct TFType + etat + logique filtre-type -> app/tfpop.c, voir tfpop.h)
// Slider de taille du popup "taille d'affichage" (rond glissant) : utilise des le WndProc.
static int    g_vslider_drag = 0;
static float  g_vslider_y0 = 0.0f, g_vslider_y1 = 0.0f;

// --- Renommage en place ---
int  g_rename_active = 0;       // un champ d'edition est-il ouvert ?
int  g_rename_creating = 0;     // 1 = ce renommage suit une CREATION -> les autres lignes sont grisees
float g_colhead_y_active = 0;   // Y de l'en-tete de colonnes du panneau ACTIF (exemption du clic-en-tete pendant la creation)
int  g_rename_index  = -1;      // entree (dans P->files) en cours de renommage
// CHEMIN ABSOLU de l'element renomme. C'est lui l'identite, pas l'indice : en vue arbre une
// entree profonde vit dans la liste de son propre TreeDir, ou un indice dans P->files n'a
// aucun sens -- c'est ce qui limitait le renommage a la racine. Il porte AUSSI le dossier
// parent, sans quoi la validation renommerait dans P->dir, donc a cote.
char g_rename_path[1024] = "";
char g_rename_start_path[1024] = "";   // demande differee (F2) : traitee en debut de frame
char g_rename_buf[768]   = "";  // nom en cours d'edition (UTF-8)
int  g_rename_caret  = 0;       // position du curseur (offset d'octet dans g_rename_buf)
int  g_rename_sel    = 0;       // ancre de selection ; selection = [min,max] avec le curseur
// Souris dans le champ de renommage. Le rectangle du champ et l'origine du TEXTE sont poses par
// le rendu ; le clic, lui, est traite plus tot dans la frame, donc sur les valeurs de la frame
// PRECEDENTE. Le champ ne bouge pas d'une frame a l'autre (meme ligne, memes colonnes), et le
// jour ou il bougerait, la seule consequence serait un curseur pose d'apres l'ancien
// emplacement -- rien de destructeur.
static float g_rnfld_x = 0, g_rnfld_y = 0, g_rnfld_w = 0, g_rnfld_h = 0, g_rnfld_tx = 0;
// Le renommage garde son propre etat (g_rename_caret/g_rename_sel), qu'ecrit tout le clavier.
// Pour la SOURIS on emprunte l'EditField partage : ef_click / ef_click_word / ef_drag_to portent
// deja la frontiere au milieu du glyphe, la granularite mot et l'ancre de glissement. Le
// dupliquer ici aurait cree une seconde version de ces regles, vouee a diverger.
static EditField g_rename_ef;
static void rnfld_pull(void) { g_rename_ef.caret = g_rename_caret; g_rename_ef.sel = g_rename_sel; }
static void rnfld_push(void) { g_rename_caret = g_rename_ef.caret; g_rename_sel = g_rename_ef.sel; }

static int  g_rename_start  = -1;      // demande d'ouvrir le renommage (entree P->files), -1 = aucune
static int  g_rename_commit = 0;       // demande de valider (Entree / clic ailleurs)
static int  g_rename_cancel = 0;       // demande d'annuler (Echap)
char g_rename_pending[768] = "";// nom a selectionner+renommer des l'arrivee du scan...
char g_rename_pending_dir[1024] = "";
// Popup d'options du chemin (cf. ui_state.h) : demande posee par menu_action, consommee
// en fin de frame. g_cli_dir : dossier passe en ligne de commande ("Ouvrir dans une
// nouvelle fenetre" relance l'exe avec le dossier vise en argument).
int  g_path_req = 0;
char g_path_req_dir[1024] = "";
static char g_cli_dir[1024] = "";
static char g_cli_sel[520] = "";   // un FICHIER passe en argument : son dossier s'ouvre, lui selectionne
static float g_path_anchor_x = 0, g_path_anchor_y = 0;   // ou ancrer l'editeur de chemin// ...mais SEULEMENT dans ce dossier (sinon mauvais dossier)

// --- Creation d'entree (0 = aucune, 1 = dossier, 2 = fichier) ---
static int  g_new_request = 0;
// --- Recherche dans le contenu demandee par le menu hamburger (consommee en fin de frame) ---
static int  g_grep_request = 0;

// --- Operation demandee au clavier (ACT_*, -1 = aucune), consommee dans la frame ---
static int  g_op_request = -1;

// --- Threadpool : scan de dossier asynchrone ---
HWND g_hwnd = NULL;       // non-static : reveil UI depuis un worker (extern dans search.h)

// =============================== § Commandes ==================================
// ===== SYSTEME DE COMMANDES (raccourcis clavier ; remappables par l'utilisateur a terme) =====
// Une commande = id stable + libelle + raccourci EFFECTIF (initialise au defaut ici, mais pense
// pour etre surcharge depuis une config) + une action parametree. Un bouton d'UI peut referencer
// une commande (par index) pour afficher son raccourci (tooltip) et declencher la meme action.
// (enum MODK + struct Command -> commands.h)

// (table g_commands + dispatch + shortcut -> commands.c, voir commands.h)

// --- Infobulles de survol : etat et dessin dans app/tooltip.c ; ici, le seul REVEIL ---
// La souris immobile ne produit aucun evenement. Sans ce minuteur, une carte dont le delai vient
// d'expirer n'apparaitrait qu'au prochain mouvement -- c'est-a-dire jamais, puisque bouger change
// la cible. Un seul minuteur pour toutes les infobulles : c'est le service qui dit quand.
#define TIP_TIMER_ID 7
static int g_tip_timer = 0;    // SetTimer arme ?

// (cmd_set_view_zoom + cmd_tree_toggle -> commands.c)

// (types ScanRequest/ScanSlot + boite aux lettres g_mailbox -> fs/scan.c, voir scan.h)

// --- Tailles de dossiers : types/globaux/jobs deplaces dans fs/sizes.c (voir sizes.h). ---

// --- Recherche recursive (architecture C1 : workers locaux + merge final) ---
// Pendant l'indexation : chaque worker du threadpool a SA PROPRE arene (TLS) ou il
// pousse ses entries / noms / cles. Aucune contention, aucune queue de batches a
// drainer cote UI. Quand le dernier worker decremente outstanding=0, il poste WM_APP.
// UI fait UN SEUL `final_merge` : concat + bucket-sort + flatten, free workers.
// SEARCH_MAX / SEARCH_REL_W -> deplacees dans search.h. g_search_cur_gen : DEFINIE ici
// (de-static), PARTAGEE avec search.c via search.h (extern). Le worker la lit pour s'arreter
// tot si une nouvelle recherche (ou une annulation) l'a remplacee.
volatile LONG g_search_cur_gen[MAX_TABS];

static int      g_ready = 0;     // true une fois GL + renderer + arena prets
static int      g_refresh_pending = 0;  // le watcher a signale un changement disque
int             g_theme_idx = 0; // index du theme courant (non-static : extern dans app.h)

static void render_frame(HWND hwnd);   // defini plus bas ; appele aussi pendant le resize
static int  fc_hover_blocked(void);              // survol/molette bloques par un popup (§ Popups)
static void fc_popup_title_resolve(HWND hwnd);   // regle de la bande de titre (§ Popups)
static int  fc_over_opt(void);                   // popup Options, liste de valeurs comprise (§ Popups)
static void dpi_rebuild_fonts(void);   // defini plus bas (pres de ROW_H) ; appele par WM_DPICHANGED

// start_rename / commit_rename / create_new_entry / collect_selected_paths -> app/fileactions.c.
// pane_at / divider_at / leaf_strip_at -> declarees dans tabs.h.
// settings_save / settings_load / restore_window -> declarees dans settings.h.
// size_cache_save / size_cache_load -> declarees dans sizes.h.
// cancel_search / request_search / search_shared_wait_then_free -> declarees dans search.h.
// tree_free_all / tree_toggle_path / tree_flatten -> declarees dans tree.h.

// (accesseurs pane_* + selection_clear/apply_selection -> app/pane.c, voir app.h)

// Bornes de la selection du champ de renommage (offsets d'octet, lo <= hi).
static int rename_sel_lo(void) { return g_rename_sel < g_rename_caret ? g_rename_sel : g_rename_caret; }
static int rename_sel_hi(void) { return g_rename_sel < g_rename_caret ? g_rename_caret : g_rename_sel; }

// Supprime le texte selectionne et place curseur + ancre au debut de la plage.
static void rename_delete_selection(void) {
    int lo = rename_sel_lo();
    utf8_delete_range(g_rename_buf, lo, rename_sel_hi());
    g_rename_caret = lo;
    g_rename_sel   = lo;
}

// Frontieres de MOTS du renommage (Ctrl+fleches) : separateurs usuels des noms de fichiers.
static int rename_is_sep(char c) {
    return c == ' ' || c == '.' || c == '-' || c == '_' || c == '(' || c == ')' || c == '[' || c == ']';
}
static int rename_word_prev(const char *s, int i) {
    while (i > 0 && rename_is_sep(s[i - 1])) i--;
    while (i > 0 && !rename_is_sep(s[i - 1])) i--;
    return i;
}
static int rename_word_next(const char *s, int i) {
    int len = (int)strlen(s);
    while (i < len && !rename_is_sep(s[i])) i++;
    while (i < len && rename_is_sep(s[i])) i++;
    return i;
}

// Insere `s` (UTF-8) au caret du renommage : une seule ligne (stop a \r/\n), sans les
// caracteres INTERDITS d'un nom de fichier Windows ni les controles, borne a la capacite
// (jamais de code point coupe). Sert au COLLER (Ctrl+V) dans le champ de renommage.
static void rename_insert_text(const char *s) {
    char clean[768];
    int n = 0;
    for (const unsigned char *p2 = (const unsigned char *)s; *p2 && n < (int)sizeof(clean) - 1; p2++) {
        if (*p2 == '\r' || *p2 == '\n') break;
        if (*p2 < 0x20) continue;
        if (*p2 < 0x80 && strchr("\\/:*?\"<>|", (char)*p2)) continue;
        clean[n++] = (char)*p2;
    }
    clean[n] = 0;
    int len = (int)strlen(g_rename_buf);
    int add = n;
    if (len + add >= (int)sizeof(g_rename_buf)) add = (int)sizeof(g_rename_buf) - 1 - len;
    while (add > 0 && ((unsigned char)clean[add] & 0xC0) == 0x80) add--;
    if (add <= 0) return;
    memmove(g_rename_buf + g_rename_caret + add, g_rename_buf + g_rename_caret,
            (size_t)(len - g_rename_caret + 1));
    memcpy(g_rename_buf + g_rename_caret, clean, (size_t)add);
    g_rename_caret += add;
    g_rename_sel = g_rename_caret;
}

// --- Renommage de PLUSIEURS elements : multi-curseurs (cf. renamebatch.h) --------------------
// F2 (ou le menu) sur une selection : chaque element garde SON nom et recoit son curseur, en fin
// de radical ; chaque frappe, effacement ou deplacement s'applique a tous. La ligne "de depart"
// (g_mr_focus) est recopiee dans g_rename_buf/caret/sel apres chaque geste : le reste du
// renommage continue de la lire.
typedef struct {
    char  path[1024];           // chemin d'ORIGINE
    char  dir[1024];            // son dossier
    char  orig[RB_EDIT_CAP];    // nom d'origine
    float scroll;               // decalage horizontal du champ (nom plus long que la colonne)
    float gx, gy, gw, gh, gtx;  // champ dessine a la derniere frame (gw = 0 : pas dessine) -> souris
} MrInfo;
static RbLine        *g_mr = NULL;
static MrInfo        *g_mr_info = NULL;
static unsigned char *g_mr_bad = NULL;              // verdict du lot, recalcule apres chaque geste
static const char   **g_mr_origp = NULL, **g_mr_dirp = NULL, **g_mr_pathp = NULL;
static int           *g_mr_of = NULL;               // indice d'entree (P->files) -> ligne, ou -1
static int  g_mr_of_n = 0, g_mr_n = 0, g_mr_focus = 0, g_mr_last = 0;
static int  g_mr_drag = -1;                         // ligne en cours de glissement souris
static EditField g_mr_drag_ef;

static void mr_free(void) {
    free(g_mr); free(g_mr_info); free(g_mr_bad); free((void *)g_mr_origp); free((void *)g_mr_dirp);
    free((void *)g_mr_pathp); free(g_mr_of);
    g_mr = NULL; g_mr_info = NULL; g_mr_bad = NULL; g_mr_origp = NULL; g_mr_dirp = NULL; g_mr_pathp = NULL; g_mr_of = NULL;
    g_mr_n = g_mr_of_n = g_mr_focus = g_mr_last = 0;
    g_mr_drag = -1;
}

// Apres chaque geste : le verdict du lot (un nom refuse se cadre en rouge PENDANT la frappe), et la
// ligne de depart recopiee la ou le reste du renommage la lit.
static void mr_after(void) {
    if (g_mr_n <= 0) return;
    rb_lines_check(g_mr, g_mr_origp, g_mr_dirp, g_mr_n, g_mr_bad);
    const RbLine *f = &g_mr[g_mr_focus];
    snprintf(g_rename_buf, sizeof(g_rename_buf), "%s", f->name);
    g_rename_caret = f->caret;
    g_rename_sel   = f->sel;
}

static void mr_open(void) {
    mr_free();
    FileList *fl = pane_list(P);
    int *flt = pane_filt(P);
    int  fc  = pane_fcount(P);
    int  n   = 0;
    for (int k = 0; k < fc; k++) if (fl->entries[flt[k]].selected) n++;
    if (n < 2) { g_rename_batch = 0; return; }
    g_mr       = (RbLine *)calloc((size_t)n, sizeof(RbLine));
    g_mr_info  = (MrInfo *)calloc((size_t)n, sizeof(MrInfo));
    g_mr_bad   = (unsigned char *)calloc((size_t)n, 1);
    g_mr_origp = (const char **)calloc((size_t)n, sizeof(char *));
    g_mr_dirp  = (const char **)calloc((size_t)n, sizeof(char *));
    g_mr_pathp = (const char **)calloc((size_t)n, sizeof(char *));
    g_mr_of    = (int *)malloc(sizeof(int) * (size_t)(fl->count > 0 ? fl->count : 1));
    if (!g_mr || !g_mr_info || !g_mr_bad || !g_mr_origp || !g_mr_dirp || !g_mr_pathp || !g_mr_of) {
        mr_free(); g_rename_batch = 0; return;
    }
    g_mr_of_n = fl->count;
    for (int i = 0; i < fl->count; i++) g_mr_of[i] = -1;
    int w = 0;
    for (int k = 0; k < fc; k++) {
        int i = flt[k];
        const FileEntry *e = &fl->entries[i];
        if (!e->selected) continue;
        MrInfo *mi = &g_mr_info[w];
        snprintf(g_mr[w].name, sizeof(g_mr[w].name), "%s", e->name);
        g_mr[w].is_dir = e->is_dir;
        snprintf(mi->orig, sizeof(mi->orig), "%s", e->name);
        entry_abs_path(P, i, mi->path, (int)sizeof(mi->path));
        snprintf(mi->dir, sizeof(mi->dir), "%s", mi->path);
        char *bs = strrchr(mi->dir, '\\');
        if (bs) { if (bs - mi->dir == 2) bs[1] = 0; else *bs = 0; }   // "C:\x" -> "C:\"
        g_mr_origp[w] = mi->orig;
        g_mr_dirp[w]  = mi->dir;
        g_mr_pathp[w] = mi->path;
        g_mr_of[i]    = w;
        if (_stricmp(mi->path, g_rename_path) == 0) g_mr_focus = w;
        w++;
    }
    g_mr_n = w;
    rb_lines_open(g_mr, g_mr_n);
    mr_after();
}

// Ligne d'edition d'une ligne AFFICHEE, ou -1. Liste plate : par indice d'entree ; arbre : par
// chemin (en reprenant la ou la ligne precedente a ete trouvee -- les lignes visibles se suivent).
// Le nom est reverifie : une liste re-lue entre-temps ne designe plus le meme element par indice.
static int mr_row_line(const Pane *pane, int ridx, const char *r_path, const FileEntry *e) {
    if (g_mr_n <= 0 || !e) return -1;
    int li = -1;
    if (!pane->disp_active) {
        if (ridx >= 0 && ridx < g_mr_of_n) li = g_mr_of[ridx];
    } else if (r_path) {
        for (int k = 0; k < g_mr_n; k++) {
            int j = (g_mr_last + k) % g_mr_n;
            if (_stricmp(g_mr_info[j].path, r_path) == 0) { li = j; break; }
        }
    }
    if (li >= 0 && strcmp(e->name, g_mr_info[li].orig) != 0) li = -1;
    if (li >= 0) g_mr_last = li;
    return li;
}

static int mr_hit_at(float x, float y) {
    for (int i = 0; i < g_mr_n; i++) {
        const MrInfo *m = &g_mr_info[i];
        if (m->gw > 0.0f && x >= m->gx && x < m->gx + m->gw && y >= m->gy && y < m->gy + m->gh) return i;
    }
    return -1;
}

// La ligne `i` vient de recevoir un clic ou un glissement (g_mr_drag_ef) : elle prend son curseur
// et son ancre, les autres bougent d'autant de caracteres -- ce que feraient les fleches.
static void mr_apply_from(int i) {
    RbLine *l = &g_mr[i];
    int dc = rb_char_delta(l->name, l->caret, g_mr_drag_ef.caret);
    int ds = rb_char_delta(l->name, l->sel,   g_mr_drag_ef.sel);
    l->caret = g_mr_drag_ef.caret;
    l->sel   = g_mr_drag_ef.sel;
    rb_lines_follow(g_mr, g_mr_n, i, dc, ds);
    g_mr_focus = i;
    mr_after();
}

static void mr_mouse_down(int i, int word) {
    memset(&g_mr_drag_ef, 0, sizeof(g_mr_drag_ef));
    g_mr_drag_ef.caret    = g_mr[i].caret;
    g_mr_drag_ef.sel      = g_mr[i].sel;
    g_mr_drag_ef.scroll_x = g_mr_info[i].scroll;
    float relx = (float)g_mouse_x - g_mr_info[i].gtx;
    if (word) ef_click_word(&g_mr_drag_ef, &g_font, g_mr[i].name, relx);
    else      ef_click     (&g_mr_drag_ef, &g_font, g_mr[i].name, relx);
    mr_apply_from(i);
    g_mr_drag = i;
}

// Validation : la meme que celle du renommage multiple securise (rename_lines_commit).
int multirename_commit(void) {
    if (g_mr_n <= 0) return 1;
    mr_after();
    int bad = -1;
    int r = rename_lines_commit(g_mr, g_mr_pathp, g_mr_dirp, g_mr_origp, g_mr_n, &bad);
    if (!r && bad >= 0) { g_mr_focus = bad; mr_after(); }
    return r;
}

// (selection/curseur du champ de filtre : via le widget partage EditField, voir editfield.h)

// Un volume est apparu ou a disparu : pose par WM_DEVICECHANGE (donc potentiellement hors
// du fil de la frame), consomme par drives_pump. Definie ICI parce que window_proc, plus
// haut dans le fichier que drives_pump, en est le producteur.
volatile LONG g_devchange = 0;

// Masque des lettres de lecteur presentes. Lu par un TIMER (detection) et par drives_pump
// (reaction) : tous deux sur le thread UI, donc pas de synchronisation a prevoir.
#define DRIVE_TIMER_ID 9
static DWORD g_drive_mask = 0;
static int   g_drive_seen = 0;

// =============================== § WindowProc =================================
// WM_SYSKEYDOWN route vers WM_KEYDOWN (Alt lu dans le message) ; son WM_SYSCHAR a avaler.
static int s_sys_alt = 0, s_sys_ate = 0;
// Touche prise par une commande remappable : le WM_CHAR qu'elle produit ensuite ne doit rien
// declencher. Sans ca, Maj+Espace (QuickLook) ouvrait AUSSI l'inspecteur -- Espace, en
// caractere, n'a pas de modificateur. Remis a zero a chaque touche : une commande sans
// caractere (F5, Suppr) n'avale pas la frappe suivante.
static int s_cmd_ate = 0;

static LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    // Geste discret de l'utilisateur : la vue a pu changer (cf. g_view_gen). Pas WM_APP : il
    // sert aussi de simple reveil (tailles de dossiers...), et un listing qui arrive change de
    // toute facon l'empreinte de la liste aplatie (nouvelle liste, nouveau pointeur).
    switch (msg) {
        case WM_KEYDOWN: case WM_SYSKEYDOWN: case WM_CHAR:
        case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_RBUTTONDOWN: case WM_RBUTTONUP:
        case WM_MBUTTONDOWN: case WM_MBUTTONUP: case WM_XBUTTONDOWN: case WM_XBUTTONUP:
        case WM_COPYDATA:
            g_view_gen++;
            break;
        default: break;
    }
    switch (msg) {
        case WM_CLOSE:   settings_save(hwnd); DestroyWindow(hwnd); return 0;

        // Windows signale un changement de reglage systeme. Celui qui nous interesse est la
        // bascule clair/sombre : elle arrive avec la chaine "ImmersiveColorSet" en lparam.
        // On re-lit le registre plutot que de deviner -- la notification dit QUE quelque chose
        // a change, pas vers quoi.
        // La classe est W : lparam est une chaine LARGE (un strcmp n'y voyait que "I", et la
        // bascule n'etait jamais suivie en cours de session). Et on ne rend RIEN ici :
        // apply_system_scheme ne pose g_dirty que si le theme change vraiment, la boucle rend
        // a la cadence de l'ecran. Ces diffusions arrivent parfois en rafale (installation de
        // mises a jour) : chacune ne coute alors qu'une lecture de registre.
        case WM_SETTINGCHANGE:
            if (lparam && wcscmp((const wchar_t *)lparam, L"ImmersiveColorSet") == 0)
                apply_system_scheme();
            return 0;

        // Un volume est apparu ou a disparu (carte SD, cle USB, lettre reseau), ou le MEDIA a
        // change dans un lecteur qui garde sa lettre. On ne fait que poser un drapeau : ce
        // message arrive en pleine sequence de montage, ou le systeme de fichiers n'est pas
        // encore pret -- reconstruire ici lirait un etat transitoire. drives_pump tranche en
        // debut de frame, sur le masque relu a ce moment-la.
        case WM_DEVICECHANGE:
            // Un telephone branche ne produit pas de volume : seulement ce signal generique.
            if (wparam == DBT_DEVNODES_CHANGED || wparam == DBT_DEVICEARRIVAL ||
                wparam == DBT_DEVICEREMOVECOMPLETE) mtp_devices_rescan();
            if (wparam == DBT_DEVICEARRIVAL || wparam == DBT_DEVICEREMOVECOMPLETE) {
                InterlockedExchange(&g_devchange, 1);
                g_dirty = 1;
            }
            return TRUE;

        // (WM_DESTROY, WM_DPICHANGED, WM_PAINT, WM_MOUSELEAVE, la taille, le cadre custom, le
        // double-clic et la position de la souris : squelette du kit, ui/appwin.c. Il a deja
        // fait sa part quand WM_MOUSEMOVE et WM_LBUTTONDOWN arrivent ici.)

        case WM_MOUSEMOVE:
            g_lbtn_held = (wparam & MK_LBUTTON) != 0;   // relache hors de la fenetre : rattrape ici
            if (g_hdrag_armed && !g_hdrag_on) {   // drag d'un TITRE de colonne : demarre apres un seuil
                if (!(wparam & MK_LBUTTON)) { g_hdrag_armed = 0; }
                else if (g_hdrag_can &&
                         (g_mouse_x - (int)g_hdrag_pressx > 4 || (int)g_hdrag_pressx - g_mouse_x > 4)) {
                    g_hdrag_on = 1;
                    SetCapture(hwnd);   // le relachement doit nous parvenir meme hors fenetre
                }
            }
            // Curseur "deplacement" (quadruple fleche) pendant le drag d'un titre. Pose ICI et pas
            // seulement dans WM_SETCURSOR : la souris est CAPTUREE pendant le drag, et Windows
            // n'envoie PAS WM_SETCURSOR a une fenetre qui tient la capture.
            if (g_hdrag_on) SetCursor(LoadCursor(NULL, IDC_SIZEALL));
            if (g_colresize_on || g_mc_drag) SetCursor(LoadCursor(NULL, IDC_SIZEWE));   // idem (capture tenue)
            // Balayage de selection : si le bouton n'est plus tenu (capture perdue, relachement
            // avale par une autre fenetre), le geste s'arrete ici -- sans ce filet il
            // continuerait a peindre au simple survol.
            if (g_cbsweep_on && !(wparam & MK_LBUTTON)) cbsweep_end();
            if (g_marq_on    && !(wparam & MK_LBUTTON)) marq_end();   // bouton relache hors de nous
            // Glissement de selection DANS le champ de renommage. ef_drag_to garde l'ancre et
            // gere la granularite mot (double-clic puis glisser) : rien a redire ici.
            if (g_rename_active && g_mr_drag >= 0 && g_mr_drag < g_mr_n) {   // plusieurs elements
                if (!(wparam & MK_LBUTTON)) g_mr_drag = -1;
                else {
                    ef_drag_to(&g_mr_drag_ef, &g_font, g_mr[g_mr_drag].name,
                               (float)g_mouse_x - g_mr_info[g_mr_drag].gtx);
                    mr_apply_from(g_mr_drag);
                    g_dirty = 1;
                }
            }
            if (g_rename_active && g_rename_ef.drag && g_rnfld_w > 0) {
                if (!(wparam & MK_LBUTTON)) g_rename_ef.drag = 0;
                else {
                    ef_drag_to(&g_rename_ef, &g_font, g_rename_buf, (float)g_mouse_x - g_rnfld_tx);
                    rnfld_push();
                    g_dirty = 1;
                }
            }
            if (g_fdrag_arm) {   // drag SORTANT arme sur une ligne : demarre apres ~5px
                // Bouton relache hors de nous : pas de relachement a honorer, le choix differe
                // (press_select) tombe avec le geste.
                if (!(wparam & MK_LBUTTON)) { g_fdrag_arm = 0; g_selpress_pane = -1; }
                else if (abs(g_mouse_x - g_fdrag_x0) > 5 || abs(g_mouse_y - g_fdrag_y0) > 5) {
                    g_fdrag_arm = 0;
                    g_selpress_pane = -1;   // on emporte la selection ENTIERE : le clic differe n'a plus lieu
                    const char **fp = NULL;
                    int fn = collect_selected_paths(&fp);
                    if (fn > 0) {
                        // Copies STABLES : collect_selected_paths alloue dans l'ARENE DE FRAME,
                        // recyclee a chaque rendu -- or DoDragDrop pompe des messages (rendus).
                        StrList stable = {0};
                        // Tout ou rien : glisser une selection amputee serait pire que ne rien glisser.
                        if (strlist_add_all(&stable, fp, fn)) {
                            g_activate_pending = 0;   // un glissement : la fenetre reste ou elle est
                            dragdrop_begin((const char *const *)stable.v, stable.n, hwnd);   // BLOQUE jusqu'au lacher
                            g_refresh_pending = 1;   // un deplacement a pu vider la vue source
                        }
                        strlist_free(&stable);
                        g_dirty = 1;
                        if (g_ready) render_frame(hwnd);
                        return 0;
                    }
                }
            }
            if (g_rdrag_arm) {   // drag DROIT arme : menu "Copier/Deplacer ici" au lacher
                if (!(wparam & MK_RBUTTON)) g_rdrag_arm = 0;
                else if (abs(g_mouse_x - g_rdrag_x0) > 5 || abs(g_mouse_y - g_rdrag_y0) > 5) {
                    g_rdrag_arm = 0;
                    g_rdown_consumed = 1;   // le UP qui terminera le drag n'ouvre PAS de menu contextuel
                    const char **fp = NULL;
                    int fn = collect_selected_paths(&fp);
                    if (fn > 0) {
                        StrList stable = {0};   // copies hors arene (DoDragDrop pompe)
                        // Tout ou rien : glisser une selection amputee serait pire que ne rien glisser.
                        if (strlist_add_all(&stable, fp, fn)) {
                            g_activate_pending = 0;   // idem : un glissement n'active pas
                            dragdrop_begin_right((const char *const *)stable.v, stable.n, hwnd);   // BLOQUE jusqu'au lacher
                            g_refresh_pending = 1;
                        }
                        strlist_free(&stable);
                        g_dirty = 1;
                        if (g_ready) render_frame(hwnd);
                        return 0;
                    }
                }
            }
            if (scroll_dragging()) {   // glisser d'une barre de defilement : la frame suit la souris
                g_dirty = 1;
                if (g_ready) render_frame(hwnd);
                return 0;
            }
            if (g_vslider_drag) {   // glissement du rond du slider de taille : recalcule le zoom (0..100)
                float span = g_vslider_y1 - g_vslider_y0;
                float z = span > 0.0f ? (g_vslider_y1 - (float)g_mouse_y) / span : 0.0f;
                if (z < 0.0f) z = 0.0f; if (z > 1.0f) z = 1.0f;
                P->view_zoom = (int)(z * 100.0f + 0.5f);
                P->miller = 0;   // choisir une taille, c'est quitter la cascade
                g_dirty = 1;
                if (g_ready) render_frame(hwnd);
                return 0;
            }
            if (g_sbdrag) {   // glissement de la frontiere de la barre laterale
                // On repasse en unites LOGIQUES : la largeur persistee ne doit pas dependre de
                // l'ecran sur lequel le reglage a ete fait.
                float nw = ((float)g_mouse_x - g_sb_x) / (g_dpi_scale > 0.0f ? g_dpi_scale : 1.0f);
                if (nw < SIDEBAR_W_MIN) nw = SIDEBAR_W_MIN;
                if (nw > SIDEBAR_W_MAX) nw = SIDEBAR_W_MAX;
                g_sidebar_w = nw;
                g_sidebar_w_anim = nw;   // colle au pointeur : pas d'easing pendant qu'on tire
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            if (g_insp_drag) {   // glissement du separateur de l'inspector
                inspector_divider_move(g_mouse_x, g_mouse_y);
                g_dirty = 1;
                if (g_ready) render_frame(hwnd);
                return 0;
            }
            if (g_insp_pan_drag) {   // deplacement dans l'image de l'inspector
                inspector_pan_move(g_mouse_x, g_mouse_y);
                g_dirty = 1;
                if (g_ready) render_frame(hwnd);
                return 0;
            }
            if (g_insp_seek_drag) {  // barre de temps d'une video
                inspector_seek_move(g_mouse_x, g_mouse_y);
                g_dirty = 1;
                if (g_ready) render_frame(hwnd);
                return 0;
            }
            if (g_insp_txt_drag) {   // selection de texte dans l'inspector
                inspector_text_move(g_mouse_x, g_mouse_y);
                g_dirty = 1;
                if (g_ready) render_frame(hwnd);
                return 0;
            }
            if (g_div_drag) {   // glissement d'un separateur : recalcule le ratio de SON noeud
                PaneNode *n = g_div_drag;
                float r = (n->dir == SPLIT_V)
                        ? ((n->w > DIV_W) ? (g_mouse_x - n->x) / (n->w - DIV_W) : 0.5f)
                        : ((n->h > DIV_W) ? (g_mouse_y - n->y) / (n->h - DIV_W) : 0.5f);
                n->ratio = ui_split_clamp_ratio(r, 0.1f, 0.9f);
                if (g_ready) render_frame(hwnd);
            } else if (g_drag_armed) {   // depasse le seuil -> vrai drag d'onglet
                if (abs(g_mouse_x - g_drag_x0) > 4 || abs(g_mouse_y - g_drag_y0) > 4) {
                    g_drag_tab = g_drag_arm_tab;
                    g_drag_armed = 0;
                }
            } else if (g_pdrag_armed) {  // depasse le seuil -> vrai drag de panneau
                if (abs(g_mouse_x - g_pdrag_x0) > 4 || abs(g_mouse_y - g_pdrag_y0) > 4) {
                    g_pdrag_active = 1;
                    g_pdrag_armed = 0;
                }
            }
            if ((g_drag_tab >= 0 || g_pdrag_active || scroll_dragging()) && g_ready) render_frame(hwnd);  // suit le glissement
            g_dirty = 1;
            return 0;

        case WM_MOUSEACTIVATE: {
            // Un appui dans une fenetre INACTIVE l'active par defaut, donc la fait passer devant
            // -- avant meme de savoir si c'est un clic ou le debut d'un glissement. Pour deposer
            // un fichier dans un Bloc-notes pose par-dessus, c'est perdu : la fenetre recouvre la
            // cible au moment ou on la vise. On fait comme l'Explorateur : dans la zone cliente,
            // l'appui n'active pas ; le RELACHE active si aucun glissement n'est parti, et un
            // glissement laisse la fenetre ou elle est. Bande de titre, bords et boutons de
            // fenetre gardent le comportement natif : on les prend pour bouger la fenetre, elle
            // doit venir devant.
            int hit = LOWORD(lparam), mmsg = HIWORD(lparam);
            if (hit == HTCLIENT && (mmsg == WM_LBUTTONDOWN || mmsg == WM_RBUTTONDOWN)) {
                g_activate_pending = mmsg;
                return MA_NOACTIVATE;
            }
            g_activate_pending = 0;
            return DefWindowProcW(hwnd, msg, wparam, lparam);
        }
        case WM_ACTIVATE:   // focus fenetre : la bande titre change de gris
            g_win_active = (LOWORD(wparam) != WA_INACTIVE);
            // Retour au premier plan : on revient souvent d'un terminal ou d'un `git init` a eu
            // lieu, ou d'un depot que la surveillance ne couvre pas.
            if (g_win_active) { gitstat_poke(); searchgone_poke(); }
            g_dirty = 1; if (g_ready) render_frame(hwnd);
            return DefWindowProcW(hwnd, msg, wparam, lparam);

        case WM_MOUSEWHEEL: {
            int delta = GET_WHEEL_DELTA_WPARAM(wparam);          // multiple de 120
            if (g_fcp_open) {           // popup de comparaison : modale, sa liste et rien derriere
                if (foldercmp_over()) { foldercmp_wheel(delta); if (g_ready) render_frame(hwnd); }
                return 0;
            }
            if (g_cme_open) {           // editeur du menu d'un element : modal, sa liste et rien derriere
                if (ctxedit_over()) { ctxedit_wheel(delta); if (g_ready) render_frame(hwnd); }
                return 0;
            }
            if (g_sr_open) {            // renommage multiple securise : modal, sa liste et rien derriere
                if (saferename_over()) { saferename_wheel(delta); if (g_ready) render_frame(hwnd); }
                return 0;
            }
            // Go To modal : la molette defile SA liste (et jamais rien derriere).
            if (g_goto_open) {
                if (gotopop_wheel(delta)) { g_dirty = 1; if (g_ready) render_frame(hwnd); }
                return 0;
            }
            if (g_opt_open) {           // popup Options modal : la molette defile SA liste (longue)
                if (options_wheel(delta) && g_ready) render_frame(hwnd);
                return 0;
            }
            // Palette de commandes MODALE : la molette defile SA liste (jamais rien derriere).
            if (g_cmd_open) {
                if (cmdpal_wheel(delta)) { g_dirty = 1; if (g_ready) render_frame(hwnd); }
                return 0;
            }
            // Dropdown du fil d'Ariane sous la souris : on defile SA liste.
            if (g_bcpop_open && bcpop_wheel(delta)) {
                g_dirty = 1;
                if (g_ready) render_frame(hwnd);
                return 0;
            }
            // Menu contextuel ouvert + souris dessus : on defile LE MENU (s'il deborde).
            if (g_menu_open && mouse_over_menu()) {
                scroll_wheel(&g_menu_sv, delta, MENU_ITEM_H * 2.0f);
                g_dirty = 1;
                if (g_ready) render_frame(hwnd);
                return 0;
            }
            // Popup de recherche dans le contenu : modal, la molette ne va qu'a SES listes -- celle
            // de l'historique si elle est deroulee, sinon les resultats ou l'apercu, selon la souris.
            if (g_grepop_open) {
                POINT wp = { (short)LOWORD(lparam), (short)HIWORD(lparam) };
                ScreenToClient(hwnd, &wp);
                grepop_wheel(wp.x, wp.y, delta, (GET_KEYSTATE_WPARAM(wparam) & MK_SHIFT) != 0);
                g_dirty = 1;
                if (g_ready) render_frame(hwnd);
                return 0;
            }
            // Popup de filtre par type sous la souris : on defile SA liste (pas le panneau).
            if (g_tfpop_open && g_mouse_x >= g_tfpop_rx && g_mouse_x < g_tfpop_rx + g_tfpop_rw &&
                g_mouse_y >= g_tfpop_ry && g_mouse_y < g_tfpop_ry + g_tfpop_rh) {
                scroll_wheel(&g_tfpop_sv, delta, TFPOP_ROW_H * 2.0f);
                g_dirty = 1;
                if (g_ready) render_frame(hwnd);
                return 0;
            }
            // Sous un popup (ou un popup modal ouvert) : rien ne defile derriere. Les popups qui
            // ont une liste l'ont deja prise ci-dessus.
            if (fc_hover_blocked()) return 0;
            // Inspector sous la souris : texte -> defilement ; PDF -> tourne les pages.
            if (inspector_wheel(g_mouse_x, g_mouse_y, delta)) {
                g_dirty = 1;
                if (g_ready) render_frame(hwnd);
                return 0;
            }
            // Barre laterale sous la souris : elle defile SON contenu. Passe avant les panneaux,
            // sinon pane_at renvoie quand meme un panneau et c'est la liste qui bougerait.
            if (g_sb_maxscroll > 0.0f &&
                g_mouse_x >= g_sb_x && g_mouse_x < g_sb_x + g_sb_w &&
                g_mouse_y >= g_sb_y && g_mouse_y < g_sb_y + g_sb_h) {
                scroll_wheel(&g_sb_sv, delta, 3.0f * (g_font.line_height + 4.0f));
                if (g_ready) render_frame(hwnd);
                return 0;
            }
            Pane *sp = pane_at(g_mouse_x, g_mouse_y);            // le panneau sous la souris
            float wdelta = (float)delta * (g_reverse_scroll ? -1.0f : 1.0f);
            // Cascade : chaque colonne defile pour elle-meme ; la courante, c'est scroll_y. La
            // colonne visee se lit a la position que porte le message (ecran), pas a la derniere
            // position vue.
            POINT mwp = { (short)LOWORD(lparam), (short)HIWORD(lparam) };
            ScreenToClient(hwnd, &mwp);
            if (sp->mc_on && sp->mc_cw > 0.0f && mwp.y >= (int)sp->mc_y0 && mwp.y < (int)sp->mc_y1) {
                int ci = (int)floorf(((float)mwp.x - sp->mc_x0) / sp->mc_cw);
                if (ci >= 0 && ci < sp->mc_ncols && ci < 32 && ci != sp->mc_active) {
                    sp->mc_scroll[ci] -= wdelta / 120.0f * WHEEL_STEP;   // borne au dessin
                    g_dirty = 1;
                    if (g_ready) render_frame(hwnd);
                    return 0;
                }
            }
            sp->scroll_y -= wdelta / 120.0f * WHEEL_STEP;         // 60 px logiques par cran
            g_dirty = 1;
            if (g_ready) render_frame(hwnd);
            return 0;
        }

        case WM_LBUTTONDOWN: {
            g_lbtn_held = 1;
            g_sb_kbd = 0;   // un clic rend le clavier a la liste (la barre ne se pilote au clavier que par Tab)
            // Double-clic detecte par le kit, une seule fois (cf. appwin.c). `is_dbl` ne sert
            // qu'aux rares gestes qui le VEULENT (ouvrir un fichier/dossier, selectionner un mot,
            // agrandir via le titre) ; pour tout le reste, chaque clic = 1 action.
            int is_dbl = appwin_down_is_double();
            g_filter_editing = 0;   // tout clic sort du champ de filtre ; un clic SUR le champ
                                    // le re-active pendant le rendu (cf. pane_emit)
            // Popups ouverts : un clic HORS d'eux les ferme, quelle que soit la zone visee -- ici,
            // avant toute branche, parce que plusieurs d'entre elles retournent tot (boutons de
            // fenetre, onglets) sans jamais poser g_click. Le clic est CONSOMME : refermer est une
            // action a soi seule. Sauf dans la bande de titre, ou il suit son cours (deplacer la
            // fenetre) et ne ferme qu'au relachement, si la fenetre n'a pas bouge (cf. popup.h).
            // Renommage d'onglet en cours : un clic DANS le champ y pose le curseur, un clic
            // ailleurs valide le nom (comme le renommage de l'Explorateur) puis suit son cours.
            if (g_tabren_tab >= 0) {
                if (g_tabren_w > 0.0f && g_mouse_x >= g_tabren_x && g_mouse_x < g_tabren_x + g_tabren_w &&
                    g_mouse_y >= g_tabren_y && g_mouse_y < g_tabren_y + g_tabren_h) {
                    ef_click(&g_tabren_ef, &g_font, g_tabren_buf, (float)g_mouse_x - g_tabren_tx);
                    g_dirty = 1; if (g_ready) render_frame(hwnd);
                    return 0;
                }
                tabren_commit();
            }
            int pop;
            {
                RECT rw; GetWindowRect(hwnd, &rw);
                pop = popup_button_down(0, g_mouse_y < (int)top_band_h(), rw.left, rw.top);
                if (pop == POPUP_CLOSED) { g_dirty = 1; if (g_ready) render_frame(hwnd); return 0; }
            }
            // 0--) Boutons fenetre (frame custom) : reduire / agrandir-restaurer / fermer / chevron.
            //      Clic gere par NOUS (fiable, contrairement aux codes HT* natifs sur Win11).
            //      Le press ne fait qu'ARMER le bouton : l'action part au RELACHEMENT (WM_LBUTTONUP)
            //      et seulement s'il a lieu sur le MEME bouton (boutons standard).
            if (g_mouse_y < (int)top_band_h() && g_mouse_x >= (int)((float)g_surf_w - WINBTN_CLUSTER)) {
                int fri = (int)(((float)g_surf_w - (float)g_mouse_x) / WINBTN_W);
                if (fri > 3) fri = 3;
                // Fenetre tout juste DECOUVERTE sous un pointeur immobile : une autre fenetre
                // (une image ouverte dans la visionneuse, par exemple) vient de se fermer au clic
                // precedent, et cet appui est la suite du meme geste. Ses boutons tombent souvent
                // pile sur les notres : sans ce garde-fou, fermer l'image reduisait (ou fermait)
                // File Comet, que l'utilisateur ne voyait meme pas.
                if (!appwin_pointer_deliberate()) {
                    LOG("bouton fenetre %d : appui ignore (fenetre decouverte sous le pointeur)", 3 - fri);
                    return 0;
                }
                g_winbtn_armed = 3 - fri;   // fr: 0=fermer..3=chevron -> index de dessin 0=chevron..3=fermer
                SetCapture(hwnd);
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            // Popup SELECTEUR D'ONGLET : clic sur une ligne -> bascule. (Gere ICI, avant le chrome,
            // pour ne pas que le clic soit consomme par la barre/liste. Dehors : cf. popups.)
            if (g_tabsw_open && mouse_over_tabsw()) {
                {
                    if ((float)g_mouse_y >= g_tabsw_fy0 && (float)g_mouse_y < g_tabsw_fy1) {   // dans le CHAMP de saisie
                        if ((float)g_mouse_x >= g_tabsw_clrx0 && (float)g_mouse_x < g_tabsw_clrx1) {  // la croix
                            if (g_tabsw_query[0]) { g_tabsw_query[0] = 0; g_tabsw_sel = 0; ef_reset(&g_tabsw_ef); }
                            else g_tabsw_open = 0;
                        } else {   // zone de texte -> curseur (clic) ou MOT (double-clic)
                            if (is_dbl) ef_click_word(&g_tabsw_ef, &g_menu_font, g_tabsw_query, (float)g_mouse_x - g_tabsw_textx);
                            else        ef_click     (&g_tabsw_ef, &g_menu_font, g_tabsw_query, (float)g_mouse_x - g_tabsw_textx);
                            SetCapture(hwnd);
                        }
                    } else {   // une ligne -> bascule (l'en-tete des onglets fermes n'en est pas une)
                        int row = tabsw_row_at((float)g_mouse_y);
                        if (row >= 0) tabsw_activate(g_tabsw_idx[row]);
                    }
                }
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            // Dropdown du fil d'Ariane : clic DANS le popup (champ / croix / ligne).
            if (g_bcpop_open) {
                int r = bcpop_click(is_dbl, (wparam & MK_CONTROL) != 0);
                if (r) {
                    g_dirty = 1; if (g_ready) render_frame(hwnd);
                    // Barre de defilement : la frame vient de la traiter (glisser, page vers le
                    // clic) ; champ : selection au glisser. Les deux suivent la souris.
                    if (r == BCPOP_CLICK_FIELD || (r == BCPOP_CLICK_SCROLL && scroll_dragging())) SetCapture(hwnd);
                    return 0;
                }
            }
            // 0=) Boutons SIDEBAR (bande titre, a gauche) : hamburger (options) + bascule.
            //     A traiter AVANT le deplacement de fenetre (ils sont dans la zone titre).
            if (g_mouse_y < (int)top_band_h()) {
                float bh = LEAF_TAB_H - 8.0f * g_dpi_scale, by = (top_band_h() - bh) * 0.5f;
                float hamx = SBBTN_MARG;                          // hamburger (gauche)
                float togx = sbbtn_tog_x();                       // bascule (juste a gauche des onglets)
                int zoomed = IsZoomed(hwnd);   // maximise : zone du hamburger ETENDUE jusqu'au coin (Fitts)
                int onham = g_mouse_x >= (zoomed ? 0 : (int)hamx) && g_mouse_x < (int)(hamx + SBBTN_W);
                int hamy  = g_mouse_y >= (zoomed ? 0 : (int)by)   && g_mouse_y < (int)(by + bh);
                int ontog = g_mouse_x >= (int)togx && g_mouse_x < (int)(togx + SBBTN_W);
                int iny   = g_mouse_y >= (int)by && g_mouse_y < (int)(by + bh);
                if (hamy && onham) { g_hampop_open = !g_hampop_open; g_dirty = 1; if (g_ready) render_frame(hwnd); return 0; }
                if (iny && ontog) {
                    g_sidebar_shown = !g_sidebar_shown;
                    g_dirty = 1; if (g_ready) render_frame(hwnd);
                    return 0;
                }
            }
            // (Les fermetures par clic DEHORS -- menu d'application, cadenas, recherche de contenu,
            //  historique, collections, Aller a, Commandes, Options, menus d'onglet, de colonne et
            //  du drag droit -- sont faites en tete par popup_button_down. Restent ici les clics
            //  DEDANS que ces popups traitent eux-memes.)
            // Popup de recherche dans le contenu : ses zones traitent le clic (champ, options,
            // portees, lignes).
            if (g_grepop_open && mouse_over_grepop()) {
                g_click = 1; g_dblclick = is_dbl;
                g_click_ctrl  = (wparam & MK_CONTROL) ? 1 : 0;
                g_click_shift = (wparam & MK_SHIFT)   ? 1 : 0;
                grepop_press(appwin_down_count());   // rang de l'appui dans sa rafale (triple-clic)
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                if (grepop_dragging() || scroll_dragging()) SetCapture(hwnd);
                return 0;
            }
            // Panneau d'historique : dedans -> g_click (les lignes traitent).
            if (g_histpop_open && mouse_over_histpop()) { g_click = 1; g_click_ctrl = (wparam & MK_CONTROL) ? 1 : 0; }
            // Le bouton d'historique BASCULE le panneau. Teste avant les boutons de fenetre :
            // il est juste a leur gauche, dans la meme bande de titre.
            if (g_histbtn_x1 > g_histbtn_x0 &&
                (float)g_mouse_x >= g_histbtn_x0 && (float)g_mouse_x < g_histbtn_x1 &&
                (float)g_mouse_y >= g_histbtn_y0 && (float)g_mouse_y < g_histbtn_y1) {
                g_histpop_open = !g_histpop_open; g_histpop_exp = -1;
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            // Menus d'onglet, d'en-tete de colonne, du drag droit, et popup Options : dedans ->
            // g_click (les items traitent).
            if ((g_tabmenu_open && mouse_over_tabmenu()) || (g_colpop_open && mouse_over_colmenu()) ||
                (g_colrm_open && mouse_over_colrm()) ||
                (g_rdrop_pending && mouse_over_rdmenu()) || (g_opt_open && options_over())) {
                g_click = 1;
                g_click_ctrl  = (wparam & MK_CONTROL) ? 1 : 0;
                g_click_shift = (wparam & MK_SHIFT)   ? 1 : 0;
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                if (scroll_dragging()) SetCapture(hwnd);   // le clic a saisi une barre
                return 0;
            }
            // Clic DANS le popup Commandes : le bouton de densite est traite ICI, AVANT le chrome
            // (barre d'outils/onglets) qui sinon volerait le clic du haut. La croix, elle, passe
            // par g_click : elle s'arme a l'appui et n'agit qu'au relachement (cf. BTN_CARD_CLOSE).
            if (g_cmd_open && mouse_over_cmd()) {
                if (cmdpal_click_density()) { g_dirty = 1; if (g_ready) render_frame(hwnd); return 0; }
                // Ailleurs dans le popup (lignes, barre de defilement) : on pose g_click, le popup
                // traite (la liste
                // derriere est deja neutralisee par fc_hover_blocked()).
                g_click = 1;
                g_click_ctrl  = (wparam & MK_CONTROL) ? 1 : 0;
                g_click_shift = (wparam & MK_SHIFT)   ? 1 : 0;
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                if (scroll_dragging()) SetCapture(hwnd);   // le clic a saisi la barre
                return 0;
            }
            // Clic DANS le popup Go To : on pose g_click (les lignes le traitent). Le chrome est
            // court-circuite. mouse_over_goto() couvre la boite Go To.
            if (g_goto_open && mouse_over_goto()) {
                g_click = 1;
                g_click_ctrl  = (wparam & MK_CONTROL) ? 1 : 0;
                g_click_shift = (wparam & MK_SHIFT)   ? 1 : 0;
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                if (scroll_dragging()) SetCapture(hwnd);   // le clic a saisi la barre
                return 0;
            }
            // Clic DANS un autre popup (menu contextuel, menu d'application, cadenas, filtre par
            // type, dialogue) : il est a lui, le chrome ne doit pas le prendre au passage.
            // (L'historique laisse son clic suivre son cours, comme avant.)
            if (pop == POPUP_INSIDE && !(g_histpop_open && mouse_over_histpop())) {
                g_click = 1; g_dblclick = is_dbl;
                g_click_ctrl  = (wparam & MK_CONTROL) ? 1 : 0;
                g_click_shift = (wparam & MK_SHIFT)   ? 1 : 0;
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                if (g_tfpop_ef.drag || scroll_dragging()) SetCapture(hwnd);   // champ du filtre, barre
                return 0;
            }
            // 0--=) Bascule de design ("Version web" dans l'explorateur) et barre d'application
            //       de la version web. Le vide de la barre deplace la fenetre, comme un titre.
            if (webui_switch_hit((float)g_mouse_x, (float)g_mouse_y)) {
                web_ui_set(1);
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            if (g_web_ui && g_mouse_y < (int)webui_bar_h()) {
                int wh = webui_bar_hit((float)g_mouse_x, (float)g_mouse_y);
                if (wh != WEBHIT_NONE) {
                    switch (wh) {
                        case WEBHIT_SEARCH:  command_app_action(CMDA_OPEN_GOTO); break;
                        case WEBHIT_SPLIT:   command_app_action(CMDA_SPLIT_V); break;
                        case WEBHIT_OPTIONS: command_app_action(CMDA_OPEN_OPTIONS); break;
                        case WEBHIT_SWITCH:  web_ui_set(0); break;
                        case WEBHIT_NEW:     g_webnew_open = !g_webnew_open; break;
                    }
                    g_dirty = 1; if (g_ready) render_frame(hwnd);
                    return 0;
                }
                if (is_dbl) { ShowWindow(hwnd, IsZoomed(hwnd) ? SW_RESTORE : SW_MAXIMIZE); return 0; }
                ReleaseCapture();
                SendMessageA(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, lparam);   // BLOQUE jusqu'au relache
                fc_popup_title_resolve(hwnd);
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            // 0-) Bande TITRE (frame custom) : zone vide a gauche des onglets -> on DEPLACE la
            //     fenetre (delegue au systeme : double-clic = agrandir, accroche aux bords).
            int cap_left  = g_mouse_x < (int)SB_BTNZONE;   // avant le 1er onglet (position fixe)
            int cap_right = 0;
            if (inspector_is_open() && g_content_right > 1.0f) {
                // Bande au-dessus de l'inspecteur : elle fait partie du titre, elle doit donc
                // deplacer la fenetre. On s'arrete avant le groupe reduire/agrandir/fermer,
                // qui a ses propres clics.
                RECT rcc; GetClientRect(hwnd, &rcc);
                cap_right = g_mouse_x >= (int)g_content_right &&
                            g_mouse_x <  rcc.right - (int)WINBTN_CLUSTER;
            }
            if (g_mouse_y < (int)LEAF_TAB_H && (cap_left || cap_right)) {
                if (is_dbl) { ShowWindow(hwnd, IsZoomed(hwnd) ? SW_RESTORE : SW_MAXIMIZE); return 0; }  // double-clic titre = agrandir/restaurer
                ReleaseCapture();
                SendMessageA(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, lparam);   // BLOQUE jusqu'au relache
                fc_popup_title_resolve(hwnd);   // ce chemin AVALE le relache : c'est ici qu'on tranche
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            // 0pre) Frontiere de la barre laterale. AVANT tout le reste : la bande recouvre le
            // bord des lignes de la barre, qui sinon avaleraient le clic et navigueraient.
            if (sb_border_at(g_mouse_x, g_mouse_y)) {
                g_sbdrag = 1; SetCapture(hwnd); return 0;
            }
            // 0) Separateur de l'INSPECTOR : demarrer son glissement.
            if (inspector_divider_at(g_mouse_x, g_mouse_y)) {
                g_insp_drag = 1; SetCapture(hwnd); return 0;
            }
            // 0bis-) BARRE DE TEMPS d'une video : avant l'image, qu'elle recouvre.
            if (inspector_seek_at(g_mouse_x, g_mouse_y)) {
                inspector_seek_down(g_mouse_x, g_mouse_y);
                g_insp_seek_drag = 1; SetCapture(hwnd);
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            // 0bis) IMAGE de l'inspector, quand elle deborde : la deplacer. Avant la zone de
            //       texte, qui ne se recouvrent pas mais dont l'ordre fixe la priorite.
            if (inspector_pan_at(g_mouse_x, g_mouse_y)) {
                inspector_pan_down(g_mouse_x, g_mouse_y);
                g_insp_pan_drag = 1; SetCapture(hwnd);
                return 0;
            }
            // 0ter) Zone de TEXTE de l'inspector : demarrer une selection (copie, pas edition).
            if (inspector_text_at(g_mouse_x, g_mouse_y)) {
                inspector_text_down(g_mouse_x, g_mouse_y);
                g_insp_txt_drag = 1; SetCapture(hwnd);
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            // 1) Separateur d'un noeud split : demarrer un glissement (pas un clic).
            PaneNode *dn = g_root ? divider_at(g_root, g_mouse_x, g_mouse_y) : NULL;
            if (dn) { g_div_drag = dn; SetCapture(hwnd); return 0; }
            // 2) Corps d'un onglet (dans la barre d'un panneau) : armer un drag. Un clic
            //    simple activera l'onglet au relachement ; la croix/le "+" restent un clic.
            PaneNode *strip = g_root ? leaf_strip_at(g_root, g_mouse_x, g_mouse_y) : NULL;
            if (strip && strip->tabw > 0) {
                // Decalage des onglets vers la droite si sidebar MASQUEE (place pour les 2
                // boutons a gauche) -- meme condition que dans emit_leaf_tabs.
                float lr = leaf_tabs_lr(strip), sx0 = strip->hx;   // meme origine que le dessin
                int ti = strip->tab0 + (int)((g_mouse_x - sx0 - lr) / strip->tabw);
                if (g_mouse_x >= sx0 + lr && ti < strip->tab0 + strip->tabvis && ti < strip->ntabs) {
                    float tx = sx0 + lr + (float)(ti - strip->tab0) * strip->tabw;
                    int on_close = (g_mouse_x >= tx + strip->tabw - 33.0f * g_dpi_scale &&
                                    g_mouse_x <  tx + strip->tabw - 15.0f * g_dpi_scale);   // zone croix (suit cxx)
                    if (!on_close && is_dbl) {   // double-clic : renommer l'onglet sur place
                        tabren_begin(strip->tabs[ti]);
                        g_dirty = 1; if (g_ready) render_frame(hwnd);
                        return 0;
                    }
                    if (!on_close) {
                        g_drag_armed = 1; g_drag_arm_tab = strip->tabs[ti];
                        g_drag_x0 = g_mouse_x; g_drag_y0 = g_mouse_y;
                        SetCapture(hwnd);
                        return 0;
                    }
                } else {
                    // 3) Zone vide de la barre (hors onglets, hors boutons + / fermer-panneau)
                    //    : armer un drag du PANNEAU entier. Clic simple = focus.
                    float px = sx0 + lr + (float)strip->tabvis * strip->tabw + TAB_PLUS_GAP;
                    {   // meme clamp que le rendu : le "+" ne passe jamais sous les boutons fenetre
                        float wbr = (strip->y < LEAF_TAB_H + 4.0f && strip->x + strip->w >= (float)g_surf_w - 2.0f)
                                    ? TOPRIGHT_RESERVE : 0.0f;
                        float pxmax = strip->x + strip->w - wbr - 24.0f * g_dpi_scale;
                        if (px > pxmax) px = pxmax;
                    }
                    int on_plus   = (g_mouse_x >= px && g_mouse_x < px + 22.0f * g_dpi_scale);
                    float qr = (strip->y < LEAF_TAB_H + 4.0f && strip->x + strip->w >= (float)g_surf_w - 2.0f)
                               ? TOPRIGHT_RESERVE : 0.0f;   // la croix de panneau, la ou le rendu la pose
                    int on_pclose = (g_root->kind == NODE_SPLIT) &&
                                    g_mouse_x >= strip->x + strip->w - qr - 20.0f * g_dpi_scale &&
                                    g_mouse_x <  strip->x + strip->w - qr;
                    // Reserve a droite pour les boutons fenetre (cette barre touche le bord droit).
                    int on_winbtn = (g_mouse_y < (int)LEAF_TAB_H) &&
                                    (g_mouse_x >= (int)((float)g_surf_w - WINBTN_CLUSTER));
                    if (!on_plus && !on_pclose && !on_winbtn) {
                        if (g_root->kind == NODE_LEAF) {
                            // Panneau UNIQUE : pas de reorganisation possible -> la zone vide
                            // DEPLACE la fenetre (comme la barre de titre).
                            if (is_dbl) { ShowWindow(hwnd, IsZoomed(hwnd) ? SW_RESTORE : SW_MAXIMIZE); return 0; }  // double-clic = agrandir/restaurer
                            ReleaseCapture();
                            SendMessageA(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, lparam);   // BLOQUE jusqu'au relache
                            fc_popup_title_resolve(hwnd);   // ce chemin AVALE le relache : c'est ici qu'on tranche
                            g_dirty = 1; if (g_ready) render_frame(hwnd);
                            return 0;
                        }
                        g_pdrag_armed = 1; g_pdrag_leaf = strip;   // split : drag du panneau
                        g_pdrag_x0 = g_mouse_x; g_pdrag_y0 = g_mouse_y;
                        SetCapture(hwnd);
                        return 0;
                    }
                }
            }
            g_click = 1;
            g_dblclick = is_dbl;                             // vrai double-clic (ouvrir, selectionner un mot) ; sinon 0
            g_click_ctrl  = (wparam & MK_CONTROL) ? 1 : 0;   // modificateurs dans wparam
            g_click_shift = (wparam & MK_SHIFT)   ? 1 : 0;
            g_dirty = 1;
            if (g_ready) render_frame(hwnd);   // traite le clic immediatement
            // Glissements qui doivent recevoir leur relachement meme si la souris sort de la
            // fenetre (champ / popup / scroll / slider / balayage de selection).
            if (g_filter_ef.drag || scroll_dragging() || g_tfpop_ef.drag || g_vslider_drag ||
                g_cbsweep_on || g_grepop_ef.drag || g_grepop_mask_ef.drag) SetCapture(hwnd);
            return 0;
        }

        case WM_LBUTTONUP:
            g_lbtn_held = 0;
            if (options_slider_release()) { ReleaseCapture(); g_dirty = 1; }   // curseur des Options lache
            if (grepop_drag_end()) { ReleaseCapture(); g_dirty = 1; }   // separateur / selection de l'apercu poses
            // L'appui n'avait pas active la fenetre (cf. WM_MOUSEACTIVATE) : c'etait un clic,
            // pas un glissement, elle vient devant maintenant.
            if (g_activate_pending == WM_LBUTTONDOWN) { g_activate_pending = 0; SetForegroundWindow(hwnd); }
            fc_popup_title_resolve(hwnd);   // appui dans la bande de titre qui n'a pas pris la fenetre (onglets)
            g_fdrag_arm = 0;   // press sur une ligne relache sans mouvement : simple clic
            selpress_release();   // ...qui applique enfin le choix differe par press_select
            if (g_btn_armed) {   // bouton du kit arme (croix d'une carte) : il n'agit que lache DESSUS
                g_mouse_x = (int)(short)LOWORD(lparam);   // position exacte du relachement
                g_mouse_y = (int)(short)HIWORD(lparam);
                g_release = 1;
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                if (GetCapture() == hwnd) ReleaseCapture();
                return 0;
            }
            if (g_cbsweep_on) {   // fin du balayage de selection (la selection est deja posee)
                cbsweep_end();
                ReleaseCapture();
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            if (g_marq_on) {      // fin du rectangle (la selection est deja posee, frame par frame)
                marq_end();
                ReleaseCapture();
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            if (g_rename_active && g_rename_ef.drag) {   // fin d'un glissement dans le champ
                g_rename_ef.drag = 0;
                ReleaseCapture();
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            if (g_mc_drag) {   // fin du glisser d'une bordure de la cascade
                g_mc_drag = 0;
                ReleaseCapture();
                settings_mark_dirty();
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            if (g_colresize_on) {   // fin du redimensionnement de colonne
                g_colresize_on = 0;
                ReleaseCapture();
                SetCursor(LoadCursor(NULL, IDC_ARROW));
                settings_mark_dirty();   // largeur persistee (frac deja appliquee en continu)
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            if (g_hdrag_armed) {   // fin d'un press/drag de TITRE de colonne
                if (g_hdrag_on) {
                    ReleaseCapture();          // drag effectue : l'ordre est deja applique
                    SetCursor(LoadCursor(NULL, IDC_ARROW));   // fin du curseur "deplacement"
                } else if (g_hdrag_sort >= 0) {
                    g_hsort_req  = g_hdrag_sort;   // simple clic : TRI, differe vers pane_build
                    g_hsort_pane = g_hdrag_pane;
                }
                g_hdrag_armed = 0; g_hdrag_on = 0;
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            if (scroll_dragging()) {   // fin du glisser d'une barre de defilement
                scroll_release(); ReleaseCapture();
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            if (g_winbtn_armed >= 0) {   // bouton fenetre arme : agir SEULEMENT si relache dessus
                int armed = g_winbtn_armed; g_winbtn_armed = -1;
                ReleaseCapture();
                g_mouse_x = (int)(short)LOWORD(lparam);   // position exacte du relachement
                g_mouse_y = (int)(short)HIWORD(lparam);
                int fri = (int)(((float)g_surf_w - (float)g_mouse_x) / WINBTN_W);
                int inside = g_mouse_y >= 0 && g_mouse_y < (int)top_band_h() &&
                             g_mouse_x < g_surf_w && g_mouse_x >= (int)((float)g_surf_w - WINBTN_CLUSTER) &&
                             (3 - (fri > 3 ? 3 : fri)) == armed;
                if (inside) {
                    if      (armed == 3) PostMessageA(hwnd, WM_CLOSE, 0, 0);
                    else if (armed == 2) ShowWindow(hwnd, IsZoomed(hwnd) ? SW_RESTORE : SW_MAXIMIZE);
                    else if (armed == 1) { LOG("reduite par son bouton"); ShowWindow(hwnd, SW_MINIMIZE); }
                    else { g_tabsw_open = !g_tabsw_open; g_tabsw_query[0] = 0; g_tabsw_sel = 0; ef_reset(&g_tabsw_ef); }  // chevron
                }
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            if (g_filter_ef.drag) {   // fin du glissement de selection dans le champ
                g_filter_ef.drag = 0; ReleaseCapture();
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            if (bcpop_field_drag_end()) {    // fin du glissement dans le champ de la liste du fil d'Ariane
                ReleaseCapture();
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            if (g_tabsw_ef.drag) {    // fin du glissement de selection dans le champ du popup selecteur d'onglet
                g_tabsw_ef.drag = 0; ReleaseCapture();
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            if (g_tfpop_ef.drag) {    // fin du glissement de selection dans le champ du popup
                g_tfpop_ef.drag = 0; ReleaseCapture();
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            if (g_grepop_ef.drag || g_grepop_mask_ef.drag || g_grepop_pf_ef.drag) {   // idem, champs du popup de contenu
                g_grepop_ef.drag = 0; g_grepop_mask_ef.drag = 0; g_grepop_pf_ef.drag = 0; ReleaseCapture();
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            if (g_vslider_drag) {  // fin du glissement du rond du slider de taille
                g_vslider_drag = 0; ReleaseCapture();
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            if (g_sbdrag) {   // fin du glissement de la frontiere
                g_sbdrag = 0; ReleaseCapture();
                settings_mark_dirty();   // largeur retenue
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            if (g_insp_drag) {   // fin du glissement du separateur de l'inspector
                g_insp_drag = 0; ReleaseCapture();
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            if (g_insp_pan_drag) {   // fin du deplacement dans l'image de l'inspector
                inspector_pan_up(); g_insp_pan_drag = 0; ReleaseCapture();
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            if (g_insp_seek_drag) {  // lacher de la barre de temps
                g_insp_seek_drag = 0; ReleaseCapture();
                inspector_seek_up();
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            if (g_insp_txt_drag) {   // fin de la selection de texte dans l'inspector
                g_insp_txt_drag = 0; ReleaseCapture();
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            if (g_div_drag) {
                g_div_drag = NULL; ReleaseCapture();
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            if (g_drag_tab >= 0) {            // depot d'un onglet sur un panneau (differe)
                g_drop_tab = g_drag_tab; g_drop_x = g_mouse_x; g_drop_y = g_mouse_y;
                g_drag_tab = -1; ReleaseCapture();
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            if (g_pdrag_active) {            // depot d'un PANNEAU sur un autre (differe)
                g_pdrop_leaf = g_pdrag_leaf; g_pdrop_x = g_mouse_x; g_pdrop_y = g_mouse_y;
                g_pdrag_active = 0; g_pdrag_leaf = NULL; ReleaseCapture();
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            if (g_drag_armed) {              // clic simple sur un onglet -> on l'active
                g_tabactivate = g_drag_arm_tab; g_drag_armed = 0; ReleaseCapture();
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            if (g_pdrag_armed) {             // clic simple sur la barre -> focus le panneau
                g_focus_req = g_pdrag_leaf; g_pdrag_armed = 0; g_pdrag_leaf = NULL; ReleaseCapture();
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            return 0;

        // Clic MILIEU : raccourci annonce par le menu de colonne ("Clic milieu" en face de
        // "Fermer la colonne"). Traite en differe dans pane_build, qui seul connait la colonne
        // sous le curseur. Si le clic n'est pas sur un en-tete, la demande est simplement ignoree.
        // Une instance vient de naitre et nous confie son chemin (cf. fc_handoff). On repond 1
        // si on le prend, 0 si le reglage est coupe -- l'autre ouvrira alors sa propre fenetre.
        // Les donnees ne valent QUE pendant l'appel : on recopie avant de rendre la main, et
        // l'ouverture est differee hors emission comme toute mutation d'onglets.
        case WM_COPYDATA: {
            COPYDATASTRUCT *cd = (COPYDATASTRUCT *)lparam;
            // Avec options : un mode DEMANDE (--new-tab, --same-tab) l'emporte sur le reglage --
            // c'est une demande explicite ; sans mode, le reglage decide comme avant.
            if (cd && cd->dwData == FC_COPY_MAGIC2 && cd->lpData && cd->cbData == sizeof(FcOpenMsg)) {
                const FcOpenMsg *m = (const FcOpenMsg *)cd->lpData;
                if (m->mode == FC_OPEN_AUTO && !g_attach_existing) return 0;
                snprintf(g_extopen_dir, sizeof(g_extopen_dir), "%.*s", (int)sizeof(m->dir) - 1, m->dir);
                snprintf(g_extopen_sel, sizeof(g_extopen_sel), "%.*s", (int)sizeof(m->sel) - 1, m->sel);
                g_extopen_mode = m->mode;
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 1;
            }
            if (!cd || cd->dwData != FC_COPY_MAGIC || !cd->lpData || cd->cbData == 0) return 0;
            if (!g_attach_existing) return 0;
            int n = (int)cd->cbData;
            if (n > (int)sizeof(g_extopen_dir)) n = (int)sizeof(g_extopen_dir);
            memcpy(g_extopen_dir, cd->lpData, (size_t)n);
            g_extopen_dir[n - 1] = 0;
            g_extopen_sel[0] = 0; g_extopen_mode = FC_OPEN_AUTO;
            g_dirty = 1; if (g_ready) render_frame(hwnd);
            return 1;
        }

        case WM_MBUTTONDOWN:
            g_mouse_x = (int)(short)LOWORD(lparam);
            g_mouse_y = (int)(short)HIWORD(lparam);
            {   // popups : un clic du milieu DEHORS les ferme et agit la ou il tombe ; dedans, rien
                RECT rw; GetWindowRect(hwnd, &rw);
                if (popup_button_down(2, 0, rw.left, rw.top) == POPUP_INSIDE) return 0;
            }
            g_mclick = 1;
            g_dirty = 1; if (g_ready) render_frame(hwnd);
            return 0;

        case WM_RBUTTONDOWN:
            g_mouse_x = (int)(short)LOWORD(lparam);
            g_mouse_y = (int)(short)HIWORD(lparam);
            g_rdown_consumed = 0;
            if (g_tabren_tab >= 0) tabren_commit();   // un clic droit ailleurs valide aussi
            {   // Popups : un clic droit DEHORS les ferme et agit la ou il tombe (il ouvre au
                // relachement le menu de ce qu'il vise : d'un menu a l'autre en un geste).
                RECT rw; GetWindowRect(hwnd, &rw);
                if (popup_button_down(1, 0, rw.left, rw.top) == POPUP_INSIDE) {
                    // Dedans : le menu du drag droit s'annule ; ailleurs, pas de menu par-dessus.
                    if (g_rdrop_pending) dnd_rdrop_finish(0);
                    if (g_fcp_open) foldercmp_rclick();   // la popup de comparaison a son menu a elle
                    // Menu d'un element : clic droit SUR une entree -> ce qu'on peut faire d'elle.
                    if (g_menu_open) {
                        RECT rc; GetClientRect(hwnd, &rc);
                        menu_row_rclick(rc.right - rc.left, rc.bottom - rc.top);
                    }
                    g_rdown_consumed = 1;
                    g_dirty = 1; if (g_ready) render_frame(hwnd);
                    return 0;
                }
            }
            // Le MENU contextuel s'ouvre au RELACHEMENT (WM_RBUTTONUP), comme l'Explorateur :
            // le press peut devenir un DRAG DROIT (la build arme g_rdrag_arm sur une ligne).
            g_rpress = 1;
            g_dirty = 1;
            if (g_ready) render_frame(hwnd);
            return 0;

        case WM_RBUTTONUP:
            g_mouse_x = (int)(short)LOWORD(lparam);
            g_mouse_y = (int)(short)HIWORD(lparam);
            if (g_activate_pending == WM_RBUTTONDOWN) { g_activate_pending = 0; SetForegroundWindow(hwnd); }   // cf. WM_MOUSEACTIVATE
            g_rdrag_arm = 0;   // press relache sans mouvement : simple clic droit
            if (g_rdown_consumed) { g_rdown_consumed = 0; return 0; }
            g_rclick = 1;
            g_dirty = 1;
            if (g_ready) render_frame(hwnd);
            return 0;

        case WM_XBUTTONDOWN: {   // boutons lateraux : la commande attribuee (palette > Souris)
            int mods = ((GET_KEYSTATE_WPARAM(wparam) & MK_CONTROL) ? MODK_CTRL : 0) |
                       ((GET_KEYSTATE_WPARAM(wparam) & MK_SHIFT)   ? MODK_SHIFT : 0) |
                       ((GetKeyState(VK_MENU) & 0x8000) ? MODK_ALT : 0);
            mouse_gesture(HIWORD(wparam) == XBUTTON1 ? MG_X1 : MG_X2, mods, hwnd);
            g_dirty = 1;
            if (g_ready) render_frame(hwnd);
            return TRUE;   // convention WM_XBUTTONDOWN : TRUE = traite
        }
        case WM_MOUSEHWHEEL: {   // molette inclinee : geste attribuable, comme les boutons lateraux
            // Sauf sur l'apercu de la recherche dans le contenu : la, elle fait ce qu'on attend
            // d'elle dans un texte -- defiler a l'horizontale, cran par cran (vers la droite = > 0).
            if (g_grepop_open) {
                POINT wp = { (short)LOWORD(lparam), (short)HIWORD(lparam) };
                ScreenToClient(hwnd, &wp);
                if (grepop_hwheel(wp.x, wp.y, GET_WHEEL_DELTA_WPARAM(wparam))) {
                    if (g_ready) render_frame(hwnd);
                    return 0;
                }
            }
            // Tant que la molette reste inclinee, le pilote envoie une RAFALE de crans : on cumule
            // jusqu'a un cran plein, puis on ignore la suite tant qu'elle continue sans pause --
            // une inclinaison = une commande, pas une par cran.
            static int s_acc = 0, s_done = 0;
            static ULONGLONG s_last = 0;
            ULONGLONG now = GetTickCount64();
            if (now - s_last > 300) { s_acc = 0; s_done = 0; }
            s_last = now;
            s_acc += GET_WHEEL_DELTA_WPARAM(wparam);
            if (!s_done && (s_acc >= WHEEL_DELTA || s_acc <= -WHEEL_DELTA)) {
                s_done = 1;
                int mods = ((GET_KEYSTATE_WPARAM(wparam) & MK_CONTROL) ? MODK_CTRL : 0) |
                           ((GET_KEYSTATE_WPARAM(wparam) & MK_SHIFT)   ? MODK_SHIFT : 0) |
                           ((GetKeyState(VK_MENU) & 0x8000) ? MODK_ALT : 0);
                mouse_gesture(s_acc > 0 ? MG_TILT_R : MG_TILT_L, mods, hwnd);   // > 0 = vers la droite
                g_dirty = 1;
                if (g_ready) render_frame(hwnd);
            }
            return 0;
        }

        // La capture souris nous a ete RETIREE (et pas par notre ReleaseCapture) : un drag
        // a ete interrompu par l'exterieur -- prompt UAC, Alt+Tab, Ctrl+Alt+Suppr, une fenetre
        // systeme qui prend le focus... WM_LBUTTONUP n'arrivera jamais. On remet donc TOUS les
        // etats de glissement a zero, sinon ils resteraient coinces (le clic suivant croirait
        // qu'on glisse encore un panneau/separateur/selection).
        case WM_CAPTURECHANGED:
            g_winbtn_armed = -1;     // bouton fenetre arme
            g_btn_armed    = 0;      // bouton du kit arme (croix d'une carte)
            g_div_drag     = NULL;   // separateur de panneau
            g_sbdrag       = 0;      // frontiere de la barre laterale
            g_insp_drag    = 0;      // separateur de l'inspector
            g_insp_txt_drag = 0;     // selection de texte dans l'inspector
            inspector_pan_up(); g_insp_pan_drag = 0;   // deplacement dans l'image
            if (g_insp_seek_drag) { g_insp_seek_drag = 0; inspector_seek_up(); }   // barre de temps
            g_drag_armed   = 0;      // onglet arme
            g_drag_tab     = -1;     // onglet en glissement
            g_pdrag_armed  = 0;      // panneau arme
            g_pdrag_active = 0;      // panneau en glissement
            g_pdrag_leaf   = NULL;
            g_rdrag_arm    = 0;      // drag droit arme
            g_hdrag_armed  = 0;      // titre de colonne arme
            g_hdrag_on     = 0;      // titre de colonne en glissement
            g_colresize_on = 0;      // redimensionnement de colonne
            g_mc_drag = 0;           // bordure de la cascade
            g_filter_ef.drag  = 0;      // selection dans le champ de filtre
            bcpop_field_drag_end();     // champ de la liste du fil d'Ariane
            scroll_release();           // barres de defilement (popups comme panneaux)
            g_tfpop_ef.drag   = 0;      // selection dans le champ du popup filtre-type
            g_grepop_ef.drag  = 0;      // ... et dans les champs du popup de recherche de contenu
            g_grepop_mask_ef.drag = 0;
            g_grepop_pf_ef.drag = 0;
            g_vslider_drag = 0;      // rond du slider de taille d'affichage
            g_dirty = 1;
            return 0;

        case WM_SETCURSOR:
            // Curseur de redimensionnement sur un separateur, main sur un element
            // cliquable, fleche ailleurs. (Sur la zone client uniquement.)
            if (LOWORD(lparam) == HTCLIENT) {
                // Drag d'un titre de colonne en cours : quadruple fleche (le curseur "deplacement"
                // classique), du DEMARRAGE du drag au relachement -- pas au simple press.
                if (g_hdrag_on) { SetCursor(LoadCursor(NULL, IDC_SIZEALL)); return TRUE; }
                // Deplacement DANS l'image de l'apercu : quadruple fleche, du survol au
                // lacher. Sans elle, rien ne dit qu'une image trop grande peut se deplacer.
                if (g_insp_pan_drag) { SetCursor(LoadCursor(NULL, IDC_SIZEALL)); return TRUE; }
                POINT pt; GetCursorPos(&pt); ScreenToClient(hwnd, &pt);
                // Barre de separation d'en-tete (survol ou glissement) : <->, comme un bord de
                // fenetre. Hit-test EN DIRECT sur le registre de zones (un flag pose au rendu
                // serait en retard d'une frame : WM_SETCURSOR precede le WM_MOUSEMOVE qui re-rend).
                if (g_colresize_on || g_mc_drag) { SetCursor(LoadCursor(NULL, IDC_SIZEWE)); return TRUE; }
                if (g_sbdrag)       { SetCursor(LoadCursor(NULL, IDC_SIZEWE)); return TRUE; }
                if (inspector_pan_at((int)pt.x, (int)pt.y)) { SetCursor(LoadCursor(NULL, IDC_SIZEALL)); return TRUE; }

                // Un popup est ouvert (cf. popup.h) : aucune des zones testees ci-dessous n'est
                // atteignable -- le clic y est consomme par le popup, ou le ferme. Y proposer un
                // curseur de redimensionnement est donc toujours faux. C'est ce qui faisait
                // apparaitre une double fleche quand un bouton du popup tombait au-dessus d'un
                // separateur de colonnes.
                //
                // Le test porte sur l'OUVERTURE, pas sur la position du pointeur : les helpers
                // mouse_over_* lisent g_mouse, qui a ici une frame de retard (WM_SETCURSOR precede
                // le WM_MOUSEMOVE qui le met a jour, cf. plus haut). C'est exactement ce decalage
                // qui rendait le defaut fugace -- la double fleche disparaissait au mouvement
                // suivant, quand la position rattrapait la realite.
                //
                // Place APRES les glissements en cours : ceux-la gardent leur curseur, un drag
                // demarre ne pouvant de toute facon pas coexister avec un popup.
                // Le separateur liste / apercu du popup de recherche dans le contenu : il se saisit.
                {   int gs = grepop_split_hot(pt.x, pt.y);
                    if (gs) { SetCursor(LoadCursor(NULL, gs == 2 ? IDC_SIZEWE : IDC_SIZENS)); return TRUE; } }
                if (popup_any_open()) {
                    // Une exception : le CHAMP DE SAISIE du popup lui-meme (ui_modal_field), qui
                    // garde son I-beam. Hit-teste a `pt`, position REELLE lue plus haut.
                    appwin_modal_cursor(pt.x, pt.y);
                    return TRUE;
                }

                if (sb_border_at(pt.x, pt.y)) {
                    SetCursor(LoadCursor(NULL, IDC_SIZEWE));
                    return TRUE;
                }
                for (int cb2 = 0; cb2 < g_colbar_n; cb2++)
                    if (pt.x >= g_colbar_x[cb2] - 4.0f && pt.x <= g_colbar_x[cb2] + 4.0f &&
                        pt.y >= g_colbar_y0[cb2] && pt.y < g_colbar_y1[cb2]) {
                        SetCursor(LoadCursor(NULL, IDC_SIZEWE));
                        return TRUE;
                    }
                int ida = inspector_divider_at(pt.x, pt.y);
                if (ida) {
                    SetCursor(LoadCursor(NULL, ida == 1 ? IDC_SIZEWE : IDC_SIZENS));
                    return TRUE;
                }
                PaneNode *dn = g_root ? divider_at(g_root, pt.x, pt.y) : NULL;
                if (dn) {
                    SetCursor(LoadCursor(NULL, dn->dir == SPLIT_V ? IDC_SIZEWE : IDC_SIZENS));
                    return TRUE;
                }
                if (g_hover_text) { SetCursor(LoadCursor(NULL, IDC_IBEAM)); return TRUE; }
                if (g_hover_link) { SetCursor(LoadCursor(NULL, IDC_HAND)); return TRUE; }
                // La barre d'onglets (onglets ET zone vide) garde la fleche STANDARD : on laisse
                // tomber sur le curseur par defaut de la fenetre (pas de SIZEALL ; le glissement
                // de panneau reste possible au clic, sans indice de curseur particulier).
            }
            return DefWindowProcW(hwnd, msg, wparam, lparam);

        case WM_APP:                 // un scan worker a publie un resultat
            g_dirty = 1;
            return 0;

        case WM_FSCHANGE:            // le watcher signale un changement disque
            g_refresh_pending = 1;   // coalesce : un seul depouillement a la prochaine frame
            g_dirty = 1;
            return 0;

        case WM_THUMB:               // une miniature de la grille est prete (upload au pump)
        case WM_ICON:                // idem pour une icone par-fichier (exe/lnk/ico)
        case WM_PROPS:               // idem pour les proprietes shell de la carte
        case WM_GITSTAT:             // un statut Git recalcule (adopte par gitstat_pump)
            g_dirty = 1;
            return 0;

        case WM_TIMER:
            if (wparam == TIP_TIMER_ID) {   // reveil pour faire apparaitre le tooltip apres son delai
                KillTimer(hwnd, TIP_TIMER_ID); g_tip_timer = 0;
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            // Apparition / disparition d'une lettre de lecteur. Ce timer existe parce qu'une
            // fenetre au repos ne produit AUCUNE frame : un sondage place dans la boucle de
            // rendu dormirait avec elle, et le retrait d'une carte pouvait rester invisible
            // une minute entiere (mesure). GetLogicalDrives est un appel noyau sans I/O ; on
            // ne reveille le rendu que si le masque a REELLEMENT bouge, donc l'application
            // reste vraiment au repos le reste du temps.
            if (wparam == DRIVE_TIMER_ID) {
                searchgone_kick();   // sans rien dessiner : le resultat reveillera le rendu
                if (g_drive_seen && GetLogicalDrives() != g_drive_mask) {
                    InterlockedExchange(&g_devchange, 1);
                    g_dirty = 1; if (g_ready) render_frame(hwnd);
                }
                return 0;
            }
            break;

        // Alt enfonce, Windows n'envoie PAS WM_KEYDOWN mais WM_SYSKEYDOWN : les raccourcis Alt+...
        // de la table (Alt+fleches : precedent, suivant, remonter) n'arrivaient donc jamais, au
        // vrai clavier comme ailleurs -- et la capture d'un raccourci ne pouvait pas en enregistrer.
        // On les fait passer par WM_KEYDOWN, Alt lu dans le MESSAGE (bit 29), mais SEULEMENT les
        // combinaisons que la table connait, ou pendant une capture : Alt+F4, Alt+Espace (menu
        // systeme) et Alt seul restent a Windows.
        // Commandes MULTIMEDIA (Lecture/Pause...) envoyees directement par certains appareils
        // (casques, telecommandes), sans touche clavier (cf. WM_KEYDOWN pour le clavier). On ne les prend que
        // s'il y a une video ou un son dans l'apercu ; sinon elles remontent au systeme, qui les
        // donne au lecteur de musique ouvert -- File Comet au premier plan ne doit pas le priver
        // de sa touche.
        case WM_APPCOMMAND: {
            int ac = GET_APPCOMMAND_LPARAM(lparam);
            int what = ac == APPCOMMAND_MEDIA_PLAY_PAUSE ? INSP_MEDIA_PLAYPAUSE
                     : ac == APPCOMMAND_MEDIA_PLAY       ? INSP_MEDIA_PLAY
                     : ac == APPCOMMAND_MEDIA_PAUSE      ? INSP_MEDIA_PAUSE : -1;
            if (what >= 0 && inspector_media_active()) {
                inspector_media_command(what);
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return TRUE;
            }
            return DefWindowProcW(hwnd, msg, wparam, lparam);
        }
        case WM_SYSKEYDOWN: {
            s_sys_ate = 0;   // ne vaut que pour CETTE touche (Alt+Espace doit garder son menu)
            // Alt+Bas dans le popup de recherche dans le contenu : l'historique des phrases.
            if (g_grepop_open && wparam == VK_DOWN) {
                grepop_hist_toggle();
                if (g_ready) render_frame(hwnd);
                return 0;
            }
            int cm = ((GetKeyState(VK_CONTROL) & 0x8000) ? MODK_CTRL : 0) |
                     ((GetKeyState(VK_SHIFT)   & 0x8000) ? MODK_SHIFT : 0) | MODK_ALT;
            if (!(lparam & (1 << 29)) || wparam == VK_F4 || wparam == VK_MENU ||
                !(cmdpal_capturing() || command_bound(cm, (int)wparam)))
                break;
            s_sys_alt = 1;
            s_sys_ate = 1;   // le WM_SYSCHAR qui suit eventuellement n'est pas un menu a ouvrir
        }
        /* fall through */
        case WM_KEYDOWN: {
            // Touches navigateur / multimedia / volume (VK_BROWSER_BACK..VK_LAUNCH_APP2). La touche
            // Lecture/Pause est prise ICI quand l'apercu a quelque chose a lire : compter sur la
            // traduction en WM_APPCOMMAND ne suffit pas (une touche postee n'en produit aucune,
            // mesure). Tout le reste va a DefWindowProc -- avalees ici, ces touches n'atteindraient
            // plus le systeme, ni le lecteur de musique ouvert ni le volume du PC.
            if (wparam >= VK_BROWSER_BACK && wparam <= VK_LAUNCH_APP2) {
                if (wparam == VK_MEDIA_PLAY_PAUSE && inspector_media_active()) {
                    inspector_media_command(INSP_MEDIA_PLAYPAUSE);
                    g_dirty = 1; if (g_ready) render_frame(hwnd);
                    return 0;
                }
                return DefWindowProcW(hwnd, msg, wparam, lparam);
            }
            const int kalt = s_sys_alt || (GetKeyState(VK_MENU) & 0x8000) != 0;
            s_sys_alt = 0;
            s_cmd_ate = 0;
            // Popups (cf. ui/popup.h) : Echap qui ferme un popup n'agit pas une seconde fois
            // derriere, et un petit menu au premier plan se ferme a Echap et avale les touches.
            if (popup_key_down((unsigned)wparam, VK_ESCAPE)) {
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            // Renommage d'un ONGLET : le champ prend la frappe. Entree valide, Echap annule ; leur
            // caractere (13 / 27) est avale ensuite (s_cmd_ate), sinon Echap repartirait fermer
            // l'apercu ou vider la selection derriere.
            if (g_tabren_tab >= 0) {
                if (!g_tab_used[g_tabren_tab]) { tabren_cancel(); }
                else {
                    int rc = (GetKeyState(VK_CONTROL) & 0x8000) ? 1 : 0;
                    int rs = (GetKeyState(VK_SHIFT)   & 0x8000) ? 1 : 0;
                    switch (wparam) {
                        case VK_RETURN: tabren_commit(); s_cmd_ate = 1; break;
                        case VK_ESCAPE: tabren_cancel(); s_cmd_ate = 1; break;
                        case VK_LEFT:   ef_left (&g_tabren_ef, g_tabren_buf, rc, rs); break;
                        case VK_RIGHT:  ef_right(&g_tabren_ef, g_tabren_buf, rc, rs); break;
                        case VK_HOME:   ef_home (&g_tabren_ef, rs); break;
                        case VK_END:    ef_end  (&g_tabren_ef, g_tabren_buf, rs); break;
                        case VK_BACK:   ef_backspace(&g_tabren_ef, g_tabren_buf); s_cmd_ate = 1; break;
                        case VK_DELETE: ef_delete   (&g_tabren_ef, g_tabren_buf); break;
                        case 'A': if (rc) { ef_select_all(&g_tabren_ef, g_tabren_buf); s_cmd_ate = 1; } break;
                        default: break;
                    }
                    g_dirty = 1; if (g_ready) render_frame(hwnd);
                    return 0;
                }
            }
            // Comparaison de dossiers : popup modale, elle prend TOUT le clavier.
            if (foldercmp_key((unsigned)wparam)) { if (g_ready) render_frame(hwnd); return 0; }
            // Editeur du menu d'un element : carte modale, elle prend TOUT le clavier.
            if (ctxedit_key((unsigned)wparam)) { if (g_ready) render_frame(hwnd); return 0; }
            // Connexion a un serveur : carte modale, elle prend TOUT le clavier.
            if (netlogin_key((unsigned)wparam, (GetKeyState(VK_CONTROL) & 0x8000) != 0,
                             (GetKeyState(VK_SHIFT) & 0x8000) != 0, hwnd)) {
                if (g_ready) render_frame(hwnd);
                return 0;
            }
            // Renommage multiple securise : carte modale, elle prend TOUT le clavier.
            if (saferename_key((unsigned)wparam, (GetKeyState(VK_CONTROL) & 0x8000) != 0,
                               (GetKeyState(VK_SHIFT) & 0x8000) != 0, hwnd)) {
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            // Conflit de noms dans une archive : carte MODALE, elle prend tout le clavier.
            if (zipops_card_key((unsigned)wparam)) { if (g_ready) render_frame(hwnd); return 0; }
            // Conflit de noms d'une copie : la question est MODALE, elle prend tout le clavier.
            if (copyui_key((unsigned)wparam)) { if (g_ready) render_frame(hwnd); return 0; }
            // Dialogue "retirer ce marque-page ?" : MODAL, il prend TOUT le clavier. Avant, il ne
            // repondait qu'a la souris -- ni Echap, ni Entree : on ne pouvait pas en sortir au clavier.
            if (g_bm_confirm) {
                if (wparam == VK_ESCAPE) { g_bm_confirm = 0; g_bm_confirm_idx = -1; focus_set(0); }
                else if (wparam == VK_TAB) focus_key_tab((GetKeyState(VK_SHIFT) & 0x8000) != 0);
                else if (wparam == VK_RETURN || wparam == VK_SPACE) focus_key_activate();
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            // DEBUG : F10 bascule la grille d'icones ; PgUp/PgDn defile la plage de codepoints.
            if (wparam == VK_F10) {
                g_icongrid = !g_icongrid; if (g_icongrid) g_icongrid_base = 0xE700;
                g_dirty = 1; if (g_ready) render_frame(hwnd); return 0;
            }
            // DEBUG : F11 affiche ou part le temps d'une frame. Tant que la superposition
            // est visible on redessine en continu -- donc on mesure une application qui
            // n'est JAMAIS au repos. Les chiffres decrivent une frame active, pas la vie
            // normale de l'app ; c'est ce qu'on veut pour profiler, mais il ne faut pas en
            // tirer de conclusion sur la consommation au repos.
            if (wparam == VK_F11) {
                g_prof_show = !g_prof_show;
                prof_reset();   // repartir sur une fenetre propre
                g_dirty = 1; if (g_ready) render_frame(hwnd); return 0;
            }
            if (g_icongrid) {
                if (wparam == VK_NEXT)  g_icongrid_base += 0x100;
                else if (wparam == VK_PRIOR && g_icongrid_base > 0xE000) g_icongrid_base -= 0x100;
                else if (wparam == VK_ESCAPE) g_icongrid = 0;
                g_dirty = 1; if (g_ready) render_frame(hwnd); return 0;
            }
            // Saisie d'un emplacement reseau : carte modale, elle prend TOUT le clavier.
            if (netadd_key((unsigned)wparam, (GetKeyState(VK_CONTROL) & 0x8000) != 0,
                           (GetKeyState(VK_SHIFT) & 0x8000) != 0, hwnd)) {
                if (g_ready) render_frame(hwnd);
                return 0;
            }
            // (Menu des onglets, d'en-tete de colonne, historique, cadenas, menu d'application,
            //  menu du drag droit : popups SIMPLES, traites par popup_key_down ci-dessus.)
            // Popup de recherche dans le contenu : il prend TOUT le clavier. Les fleches parcourent
            // les resultats sans quitter le champ (Entree ouvre), Tab passe au masque, Ctrl+Debut/Fin
            // vont aux bouts de la liste, le reste edite le champ qui a le focus. La frappe arrive
            // par WM_CHAR.
            if (g_grepop_open) {
                grepop_key((int)wparam, (GetKeyState(VK_CONTROL) & 0x8000) != 0,
                           (GetKeyState(VK_SHIFT) & 0x8000) != 0, hwnd);
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            // Nommage d'une collection (barre laterale) : il prend la frappe -- il faut pouvoir
            // taper "Vacances" sans qu'une lettre parte declencher une commande.
            if (g_colname_id >= 0) {
                int cctrl  = (GetKeyState(VK_CONTROL) & 0x8000) ? 1 : 0;
                int cshift = (GetKeyState(VK_SHIFT)   & 0x8000) ? 1 : 0;
                switch (wparam) {
                    case VK_RETURN:   colname_commit(); break;
                    // Echap garde le nom d'avant : une collection neuve garde son nom par defaut
                    // (elle existe deja, on vient peut-etre d'y deposer un element), une collection
                    // renommee garde le sien.
                    case VK_ESCAPE:   g_colname_id = -1; break;
                    case VK_LEFT:     ef_left (&g_colname_ef, g_colname_buf, cctrl, cshift); break;
                    case VK_RIGHT:    ef_right(&g_colname_ef, g_colname_buf, cctrl, cshift); break;
                    case VK_HOME:     ef_home (&g_colname_ef, cshift); break;
                    case VK_END:      ef_end  (&g_colname_ef, g_colname_buf, cshift); break;
                    case VK_BACK:     ef_backspace(&g_colname_ef, g_colname_buf); break;
                    case VK_DELETE:   ef_delete   (&g_colname_ef, g_colname_buf); break;
                    case 'A': if (cctrl) ef_select_all(&g_colname_ef, g_colname_buf); break;
                    default: break;
                }
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            // Ctrl+= : "Ajuster toutes les colonnes" (raccourci affiche dans le menu de colonne).
            // VK_OEM_PLUS = touche "=" ; VK_ADD = "+" du pave numerique.
            // Ctrl SEUL : Ctrl+Maj+= agrandit le texte (commande ui.fontup).
            if ((GetKeyState(VK_CONTROL) & 0x8000) && !(GetKeyState(VK_SHIFT) & 0x8000) &&
                !(GetKeyState(VK_MENU) & 0x8000) &&
                (wparam == VK_OEM_PLUS || wparam == VK_ADD)) {
                g_colfit_all = 1;
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            // Dropdown du fil d'Ariane : Haut/Bas = liste ; Entree = activer ; Echap = fermer ;
            // le reste = edition du champ (EditField). Frappe via WM_CHAR.
            if (g_bcpop_open) {
                bcpop_key((int)wparam, (GetKeyState(VK_CONTROL) & 0x8000) != 0,
                          (GetKeyState(VK_SHIFT) & 0x8000) != 0, hwnd);
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            // Selecteur d'onglet ouvert : Haut/Bas = liste ; Gauche/Droite/Home/Fin/Suppr = curseur ;
            // Entree = bascule ; Echap = ferme. Frappe via WM_CHAR.
            if (g_tabsw_open) {
                int tctrl  = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
                int tshift = (GetKeyState(VK_SHIFT)   & 0x8000) != 0;
                ef_clamp(&g_tabsw_ef, g_tabsw_query);
                switch (wparam) {
                    case VK_ESCAPE: g_tabsw_open = 0; break;
                    case VK_UP:     if (g_tabsw_sel > 0) g_tabsw_sel--; break;
                    case VK_DOWN:   if (g_tabsw_sel < g_tabsw_count - 1) g_tabsw_sel++; break;
                    case VK_RETURN: if (g_tabsw_sel >= 0 && g_tabsw_sel < g_tabsw_count) tabsw_activate(g_tabsw_idx[g_tabsw_sel]); break;
                    case VK_LEFT:   ef_left  (&g_tabsw_ef, g_tabsw_query, tctrl, tshift); break;
                    case VK_RIGHT:  ef_right (&g_tabsw_ef, g_tabsw_query, tctrl, tshift); break;
                    case VK_HOME:   ef_home  (&g_tabsw_ef, tshift); break;
                    case VK_END:    ef_end   (&g_tabsw_ef, g_tabsw_query, tshift); break;
                    case VK_DELETE: ef_delete(&g_tabsw_ef, g_tabsw_query); g_tabsw_sel = 0; break;
                    case 'A':       if (tctrl) ef_select_all(&g_tabsw_ef, g_tabsw_query); break;  // Ctrl+A : tout selectionner
                    case 'C': case 'X': case 'V':
                        if (ef_clipboard_key(&g_tabsw_ef, g_tabsw_query, (int)sizeof(g_tabsw_query),
                                             (unsigned)wparam, tctrl, 0, hwnd)) g_tabsw_sel = 0;
                        break;
                    default: break;
                }
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            // CAPTURE de raccourci (palette) : PRIORITE ABSOLUE -- la palette reste ouverte
            // pendant la capture et son bloc modal (plus bas) avalerait sinon la combinaison.
            // Echap = annuler ; un modificateur seul est ignore (on attend la touche finale).
            // CONFLIT : l'autre commande est DELIEE (mods=vk=0, keycap "+").
            {
                int rmods = ((GetKeyState(VK_CONTROL) & 0x8000) ? MODK_CTRL : 0) |
                            ((GetKeyState(VK_SHIFT)   & 0x8000) ? MODK_SHIFT : 0) |
                            (kalt ? MODK_ALT : 0);
                if (cmdpal_capture_key((int)wparam, rmods)) {
                    g_dirty = 1;
                    if (wparam != VK_ESCAPE && g_ready) render_frame(hwnd);   // Echap : rendu a la frame
                    return 0;
                }
            }

            // Popup OPTIONS modal : fleches = ligne, Gauche/Droite = valeur, Entree/Espace =
            // basculer, Echap = fermer.
            if (g_opt_open) {
                options_key((int)wparam);
                g_dirty = 1;
                if (g_ready) render_frame(hwnd);
                return 0;
            }

            // Un panneau modal avale TOUTE la frappe -- y compris le raccourci qui l'a ouvert,
            // qui ne pouvait donc jamais le refermer. On laisse passer CELUI-LA, et lui seul : il
            // file jusqu'a la table des commandes, dont l'action bascule (cf. CMDA_OPEN_GOTO).
            // La table reste l'unique source de verite -- ecrire Ctrl+P en dur ici mentirait des
            // le premier remappage.
            int selfkey = 0;
            {
                int sc = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
                int ss = (GetKeyState(VK_SHIFT)   & 0x8000) != 0;
                int smods = (sc ? MODK_CTRL : 0) | (ss ? MODK_SHIFT : 0) |
                            (kalt ? MODK_ALT : 0);
                if (g_cmd_open)  selfkey = command_is("ui.palette", smods, (int)wparam);
                if (g_goto_open) selfkey = command_is("ui.goto", smods, (int)wparam) ||
                                           (!sc && !ss && wparam == VK_F4);   // alias historique
            }

            // Palette de commandes MODALE : fleches naviguent, Echap ferme ; la frappe (filtre)
            // arrive via WM_CHAR. (Entree = ouvrir le sous-menu -> a cabler.)
            if (g_cmd_open && !selfkey) {
                cmdpal_key((int)wparam, hwnd);
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            // Popup "Aller a..." MODAL : fleches naviguent, Entree ouvre, Echap ferme ; la
            // frappe (filtre) arrive via WM_CHAR. On avale tout le reste.
            if (g_goto_open && !selfkey) {
                gotopop_key((int)wparam, (GetKeyState(VK_CONTROL) & 0x8000) != 0);
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            // Menu contextuel ouvert : il est MODAL pour le clavier (palette de commandes).
            // Echap efface la recherche (ou ferme) ; Entree active le 1er resultat ; la frappe
            // arrive via WM_CHAR. On avale tout le reste pour ne pas piloter la liste derriere.
            if (g_menu_open) {
                if (wparam == VK_ESCAPE) {
                    if (g_menu_search[0]) { g_menu_search[0] = 0; menu_search_changed(); }
                    else                  { g_menu_open = 0; shellmenu_free(); g_dirty = 1; }  // g_nm_cm reste vivant (cache Nouveau)
                } else if (wparam == VK_UP) {
                    menu_move_cur(-1);
                } else if (wparam == VK_DOWN) {
                    menu_move_cur(+1);
                } else if (wparam == VK_RETURN) {
                    RECT rc; GetClientRect(hwnd, &rc);
                    // Entree active l'item COURANT (surligne), pas forcement le 1er.
                    int it = g_menu_cur >= 0 ? g_menu_cur : 0;
                    if (menu_activate(it, rc.right - rc.left)) { g_menu_open = 0; shellmenu_free(); }
                    g_dirty = 1;
                }
                if (g_ready) render_frame(hwnd);
                return 0;
            }
            // Raccourcis de COMMANDES (Ctrl/Maj/Alt + touche) : prioritaires sur la navigation.
            // (Le dispatch des commandes remappables est DEPLACE apres les modes d'edition,
            //  plus bas : un raccourci ne doit jamais voler une saisie de texte.)
            // Popup "filtre par type" ouvert : son champ capte le clavier (curseur/selection).
            // On AVALE toutes les touches (la frappe arrive via WM_CHAR) pour ne pas naviguer.
            if (g_tfpop_open) {
                int fshift = (GetKeyState(VK_SHIFT)   & 0x8000) ? 1 : 0;
                int fctrl  = (GetKeyState(VK_CONTROL) & 0x8000) ? 1 : 0;
                ef_clamp(&g_tfpop_ef, g_tfpop_search);
                switch (wparam) {
                    case VK_LEFT:   ef_left  (&g_tfpop_ef, g_tfpop_search, fctrl, fshift); break;
                    case VK_RIGHT:  ef_right (&g_tfpop_ef, g_tfpop_search, fctrl, fshift); break;
                    case VK_HOME:   ef_home  (&g_tfpop_ef, fshift); break;
                    case VK_END:    ef_end   (&g_tfpop_ef, g_tfpop_search, fshift); break;
                    case VK_DELETE: ef_delete(&g_tfpop_ef, g_tfpop_search); break;
                    case 'A':       if (fctrl) ef_select_all(&g_tfpop_ef, g_tfpop_search); break;  // tout selectionner
                    case 'C': case 'X': case 'V':
                        if (ef_clipboard_key(&g_tfpop_ef, g_tfpop_search, (int)sizeof(g_tfpop_search),
                                             (unsigned)wparam, fctrl, 0, hwnd)) g_tfpop_scroll = 0;
                        break;
                    case VK_ESCAPE: g_tfpop_open = 0; break;
                    default: break;   // lettres / Retour arriere -> WM_CHAR
                }
                g_dirty = 1;
                return 0;
            }

            // En renommage : Entree valide, Echap annule, le reste est ignore
            // (pas de navigation). Le texte tape arrive via WM_CHAR.
            if (g_rename_active && g_rename_batch && g_mr_n == 0) mr_open();
            if (g_rename_active && g_rename_batch && g_mr_n > 0) {
                int ms = (GetKeyState(VK_SHIFT)   & 0x8000) ? 1 : 0;
                int mc = (GetKeyState(VK_CONTROL) & 0x8000) ? 1 : 0;
                switch (wparam) {
                    case VK_RETURN: g_rename_commit = 1; break;
                    case VK_ESCAPE: g_rename_cancel = 1; break;
                    case VK_LEFT:   rb_lines_move(g_mr, g_mr_n, RB_LEFT,  mc, ms); break;
                    case VK_RIGHT:  rb_lines_move(g_mr, g_mr_n, RB_RIGHT, mc, ms); break;
                    case VK_HOME:   rb_lines_move(g_mr, g_mr_n, RB_HOME,  0,  ms); break;
                    case VK_END:    rb_lines_move(g_mr, g_mr_n, RB_END,   0,  ms); break;
                    case VK_DELETE: rb_lines_delete(g_mr, g_mr_n); break;
                    case 'A': if (mc) rb_lines_select_all(g_mr, g_mr_n); break;
                    case 'C': case 'X':
                        if (mc) {
                            // Le presse-papiers ne tient qu'UN texte : celui de la ligne de
                            // depart. Couper retire la selection de CHAQUE ligne.
                            const RbLine *f = &g_mr[g_mr_focus];
                            int lo = f->sel < f->caret ? f->sel : f->caret;
                            int hi = f->sel < f->caret ? f->caret : f->sel;
                            if (hi > lo) {
                                char part[RB_EDIT_CAP];
                                memcpy(part, f->name + lo, (size_t)(hi - lo));
                                part[hi - lo] = 0;
                                fileops_copy_text(part, hwnd);
                            }
                            if (wparam == 'X')
                                for (int i = 0; i < g_mr_n; i++)
                                    if (g_mr[i].sel != g_mr[i].caret) rb_lines_backspace(&g_mr[i], 1);
                        }
                        break;
                    case 'V':
                        if (mc) {
                            char clip[768], cl[RB_EDIT_CAP];
                            if (fileops_paste_text(clip, sizeof(clip))) {
                                rb_clean_text(clip, cl, (int)sizeof(cl));
                                rb_lines_insert(g_mr, g_mr_n, cl);
                            }
                        }
                        break;
                    default: break;
                }
                mr_after();
                g_dirty = 1;
                return 0;
            }
            if (g_rename_active) {
                int rshift  = (GetKeyState(VK_SHIFT) & 0x8000) ? 1 : 0;
                int has_sel = (g_rename_sel != g_rename_caret);
                switch (wparam) {
                    case VK_RETURN: g_rename_commit = 1; break;
                    case VK_ESCAPE: g_rename_cancel = 1; break;
                    case VK_LEFT: {
                        int rctrl = (GetKeyState(VK_CONTROL) & 0x8000) ? 1 : 0;
                        if (rctrl)                   g_rename_caret = rename_word_prev(g_rename_buf, g_rename_caret);
                        else if (!rshift && has_sel) g_rename_caret = rename_sel_lo();   // repli sur le bord gauche
                        else                         g_rename_caret = utf8_prev(g_rename_buf, g_rename_caret);
                        if (!rshift) g_rename_sel = g_rename_caret;   // Maj = on garde l'ancre
                        break;
                    }
                    case VK_RIGHT: {
                        int rctrl = (GetKeyState(VK_CONTROL) & 0x8000) ? 1 : 0;
                        if (rctrl)                   g_rename_caret = rename_word_next(g_rename_buf, g_rename_caret);
                        else if (!rshift && has_sel) g_rename_caret = rename_sel_hi();
                        else                         g_rename_caret = utf8_next(g_rename_buf, g_rename_caret);
                        if (!rshift) g_rename_sel = g_rename_caret;
                        break;
                    }
                    case VK_HOME:
                        g_rename_caret = 0;
                        if (!rshift) g_rename_sel = 0;
                        break;
                    case VK_END:
                        g_rename_caret = (int)strlen(g_rename_buf);
                        if (!rshift) g_rename_sel = g_rename_caret;
                        break;
                    case VK_DELETE:
                        if (has_sel) rename_delete_selection();
                        else         utf8_delete_at(g_rename_buf, g_rename_caret);
                        break;
                    // Presse-papiers DANS le champ (le bloc avale toutes les touches, les
                    // commandes remappables ne passent pas ici -- c'est voulu : en edition,
                    // Ctrl+C/V/X agissent sur le TEXTE, pas sur les fichiers).
                    case 'A':
                        if (GetKeyState(VK_CONTROL) & 0x8000) {
                            g_rename_sel = 0;
                            g_rename_caret = (int)strlen(g_rename_buf);
                        }
                        break;
                    case 'C':
                    case 'X':
                        if ((GetKeyState(VK_CONTROL) & 0x8000) && has_sel) {
                            char part[768];
                            int lo = rename_sel_lo(), ln = rename_sel_hi() - rename_sel_lo();
                            if (ln >= (int)sizeof(part)) ln = (int)sizeof(part) - 1;
                            memcpy(part, g_rename_buf + lo, (size_t)ln);
                            part[ln] = 0;
                            fileops_copy_text(part, hwnd);
                            if (wparam == 'X') rename_delete_selection();
                        }
                        break;
                    case 'V':
                        if (GetKeyState(VK_CONTROL) & 0x8000) {
                            char clip[768];
                            if (fileops_paste_text(clip, sizeof(clip))) {
                                if (has_sel) rename_delete_selection();
                                rename_insert_text(clip);
                            }
                        }
                        break;
                    default: break;
                }
                g_dirty = 1;
                return 0;
            }

            // Champ de filtre/recherche en edition : les touches de navigation deplacent
            // le curseur / etendent la selection (Maj). On AVALE toutes les touches ici
            // (la saisie de texte arrive via WM_CHAR) pour ne pas declencher la nav liste.
            if (g_filter_editing) {
                int fshift = (GetKeyState(VK_SHIFT)   & 0x8000) ? 1 : 0;
                int fctrl  = (GetKeyState(VK_CONTROL) & 0x8000) ? 1 : 0;
                ef_clamp(&g_filter_ef, P->filter_input);
                switch (wparam) {
                    case VK_LEFT:   ef_left  (&g_filter_ef, P->filter_input, fctrl, fshift); break;
                    case VK_RIGHT:  ef_right (&g_filter_ef, P->filter_input, fctrl, fshift); break;
                    case VK_HOME:   ef_home  (&g_filter_ef, fshift); break;
                    case VK_END:    ef_end   (&g_filter_ef, P->filter_input, fshift); break;
                    case VK_DELETE: ef_delete(&g_filter_ef, P->filter_input); break;
                    case 'A':       if (fctrl) ef_select_all(&g_filter_ef, P->filter_input); break;  // tout selectionner
                    case 'C': case 'X': case 'V':
                        if (ef_clipboard_key(&g_filter_ef, P->filter_input, (int)sizeof(P->filter_input),
                                             (unsigned)wparam, fctrl, 0, hwnd)) { /* le filtre s'applique a la frame suivante */ }
                        break;
                    // La liste se pilote SANS quitter le champ : Haut/Bas changent de resultat
                    // pendant que la frappe continue d'affiner.
                    case VK_UP: case VK_DOWN: {
                        int fn = pane_disp_count(P);
                        if (fn <= 0) break;
                        int d = (wparam == VK_DOWN) ? 1 : -1;
                        int s = P->selected < 0 ? 0 : P->selected + d * ((g_grid_cols > 0) ? g_grid_cols : 1);
                        if (s < 0) s = 0;
                        if (s >= fn) s = fn - 1;
                        if (P->disp_active)   // sauter les en-tetes de section dans le sens du geste
                            while (s >= 0 && s < fn && P->disp[s].is_header) s += d;
                        if (s < 0 || s >= fn) break;
                        apply_selection(P, s, 0, 0);
                        g_scroll_to_sel = 1;
                        break;
                    }
                    // Entree ouvre le resultat choisi (le premier, d'office) -- comme Entree dans la
                    // liste : un dossier, on y entre ; un fichier, il s'ouvre.
                    case VK_RETURN:
                        if (P->selected >= 0 && P->selected < pane_disp_count(P)) {
                            if (P->disp_active) {
                                DispRow *dr = &P->disp[P->selected];
                                snprintf(g_tree_open_path, sizeof(g_tree_open_path), "%s", dr->path);
                                g_tree_open_is_dir = dr->is_dir;
                            } else {
                                g_nav_into = pane_filt(P)[P->selected];
                            }
                            g_filter_editing = 0;
                        }
                        break;
                    default: {
                        // Le reste (lettres, Echap, Retour arriere) -> WM_CHAR. Sauf un raccourci SUR
                        // (ouvrir la palette, chercher dans les sous-dossiers, changer de vue) : on
                        // ne quitte pas le champ pour le taper (cf. command_field_safe).
                        int fmods = (fctrl ? MODK_CTRL : 0) | (fshift ? MODK_SHIFT : 0) | (kalt ? MODK_ALT : 0);
                        if (command_dispatch_in_field(fmods, (int)wparam)) {
                            g_dirty = 1; if (g_ready) render_frame(hwnd);
                            return 0;
                        }
                        break;
                    }
                }
                g_dirty = 1;
                return 0;
            }

            int n  = pane_disp_count(P);
            int pg = (g_page_rows > 0) ? g_page_rows : 1;
            int shift = (GetKeyState(VK_SHIFT)   & 0x8000) ? 1 : 0;
            int ctrl  = (GetKeyState(VK_CONTROL) & 0x8000) ? 1 : 0;

            // --- Raccourcis EN DUR (voulus NON remappables) ---
            if (wparam == VK_APPS && !g_menu_open) {   // touche Menu : menu contextuel au CLAVIER
                if (!P->is_thispc) {
                    if (P->selected >= 0) { g_appsmenu_req = 1; g_scroll_to_sel = 1; }   // sur la selection
                    else                    g_appsmenu_req = 2;                          // menu de fond
                    g_dirty = 1; if (g_ready) render_frame(hwnd);
                }
                return 0;
            }
            // Ctrl+F : focus le champ + tout selectionner. SANS Maj : Ctrl+Maj+F est une commande de
            // la table (chercher dans le contenu), et ce test en dur, place avant elle, l'avalait.
            if (ctrl && !shift && wparam == 'F') {
                g_filter_editing = 1;
                ef_select_all(&g_filter_ef, P->filter_input);
                g_dirty = 1;
                return 0;
            }
            if (!ctrl && !shift && wparam == VK_F4) {   // F4 : alias historique du Go To
                command_app_action(CMDA_OPEN_GOTO);
                g_dirty = 1;
                return 0;
            }

            // --- BARRE LATERALE AU CLAVIER (cf. sbk_row) : Tab y entre et en sort. Avant les
            // commandes, pour que les fleches, Entree et Espace lui reviennent ; les combinaisons
            // avec Ctrl ou Alt passent, elles, a la table comme d'habitude.
            if (wparam == VK_TAB && !ctrl && !kalt && (g_sb_kbd || g_sidebar_shown)) {
                g_sb_kbd = !g_sb_kbd;
                if (g_sb_kbd) {
                    // On arrive sur la ligne du dossier courant (arbre, sinon emplacement), a
                    // defaut sur la premiere.
                    const SbkRow *rw = g_sbk[g_sbk_buf]; int rn = g_sbk_n[g_sbk_buf];
                    unsigned long long kt = sbk_key('T', P->dir), kp2 = sbk_key('P', P->dir);
                    g_sbk_key = rn > 0 ? rw[0].key : 0;
                    for (int k = 0; k < rn; k++) if (rw[k].key == kp2) g_sbk_key = kp2;
                    for (int k = 0; k < rn; k++) if (rw[k].key == kt)  g_sbk_key = kt;
                    g_sbk_reveal = 1;
                }
                g_sbk_ate = 1;
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            if (g_sb_kbd && !ctrl && !kalt) {
                const SbkRow *rw = g_sbk[g_sbk_buf];
                int rn = g_sbk_n[g_sbk_buf], i = -1, handled = 1;
                for (int k = 0; k < rn; k++) if (rw[k].key == g_sbk_key) { i = k; break; }
                if (i < 0) i = 0;
                int page = (rn > 0 && rw[i].h > 0.0f) ? (int)(g_sb_h / rw[i].h) - 1 : 1;
                if (page < 1) page = 1;
                switch (wparam) {
                    case VK_UP:    if (i > 0) i--; break;
                    case VK_DOWN:  if (i < rn - 1) i++; break;
                    case VK_HOME:  i = 0; break;
                    case VK_END:   i = rn - 1; break;
                    case VK_PRIOR: i = (i - page < 0) ? 0 : i - page; break;
                    case VK_NEXT:  i = (i + page > rn - 1) ? rn - 1 : i + page; break;
                    case VK_RIGHT:
                        if (rn > 0 && rw[i].exp == 0) g_sbk_act = 2;
                        else if (rn > 0 && rw[i].exp == 1 && i + 1 < rn && rw[i + 1].level > rw[i].level) i++;
                        break;
                    case VK_LEFT:
                        if (rn > 0 && rw[i].exp == 1) g_sbk_act = 2;
                        else for (int k = i - 1; k >= 0; k--) if (rw[k].level < rw[i].level) { i = k; break; }
                        break;
                    case VK_RETURN: case VK_SPACE: g_sbk_act = 1; break;
                    case VK_ESCAPE: g_sb_kbd = 0; break;
                    // Suppr et F2 visent la SELECTION DE LA LISTE, que l'on ne regarde pas : on ne
                    // les laisse pas partir pendant que le clavier est dans la barre.
                    case VK_DELETE: case VK_F2: break;
                    default: handled = 0; break;
                }
                if (handled) {
                    if (rn > 0 && i >= 0 && i < rn) g_sbk_key = rw[i].key;
                    g_sbk_reveal = 1;
                    // Seules ces touches ont un WM_CHAR a avaler ; armer pour une fleche avalerait la
                    // premiere lettre tapee plus tard dans la liste.
                    g_sbk_ate = (wparam == VK_RETURN || wparam == VK_SPACE || wparam == VK_ESCAPE);
                    g_dirty = 1; if (g_ready) render_frame(hwnd);
                    return 0;
                }
            }

            // --- COMMANDES REMAPPABLES : UNE source de verite, la table g_commands ---
            // (copier/coller/supprimer, F2, F5, nouveau dossier, popups, theme, splits,
            // Alt+fleches, modes de vue, arbre...). Placees APRES les modes d'edition
            // (renommage, champs, popups) : un raccourci ne vole jamais une saisie.
            {
                int mods = (ctrl ? MODK_CTRL : 0) | (shift ? MODK_SHIFT : 0) |
                           (kalt ? MODK_ALT : 0);
                if (command_dispatch(mods, (int)wparam)) {
                    s_cmd_ate = 1;
                    g_dirty = 1;
                    if (g_ready) render_frame(hwnd);
                    return 0;
                }
            }

            // CASCADE : Droite entre dans le dossier choisi (son premier element choisi a son tour),
            // Gauche remonte d'une colonne en choisissant le dossier qu'on quitte.
            if (P->mc_on && (wparam == VK_LEFT || wparam == VK_RIGHT) && !ctrl && !kalt) {
                static char mch[32][1024];
                int mn = files_path_chain(P->dir, mch, 31);
                if (wparam == VK_LEFT && mn >= 2) {
                    snprintf(g_locnav_dir,  sizeof(g_locnav_dir),  "%s", mch[mn - 2]);
                    snprintf(g_locnav_name, sizeof(g_locnav_name), "%s", mc_base(P->dir));
                } else if (wparam == VK_RIGHT && P->selected >= 0 && P->selected < n) {
                    const FileEntry *me = &pane_list(P)->entries[pane_filt(P)[P->selected]];
                    if (mc_opens(me)) {
                        char mp[1024];
                        files_path_join(mp, sizeof(mp), P->dir, me->name);
                        TreeDir *mt = miller_dir(P, mp);   // deja liste : c'etait la colonne de droite
                        if (mt && mt->count > 0) {
                            snprintf(g_locnav_dir,  sizeof(g_locnav_dir),  "%s", mp);
                            snprintf(g_locnav_name, sizeof(g_locnav_name), "%s", mt->files.entries[mt->sorted[0]].name);
                        } else {
                            snprintf(g_nav_path, sizeof(g_nav_path), "%s", mp);
                        }
                    }
                }
                g_dirty = 1;
                return 0;
            }

            int sel = P->selected;
            int moved = 1;
            int gstep = (g_grid_cols > 0) ? g_grid_cols : 1;   // grille : haut/bas = +/- une rangee
            switch (wparam) {
                case VK_DOWN:  sel = (sel < 0) ? 0 : sel + gstep; break;
                case VK_UP:    sel = (sel < 0) ? 0 : sel - gstep; break;
                case VK_RIGHT:
                    if (P->disp_active && !P->group_date && sel >= 0 && sel < n) {   // arbre : deplie / descend dans l'enfant
                        DispRow *dr = &P->disp[sel];
                        if (dr->is_dir && !dr->expanded) { snprintf(g_tree_toggle_path, sizeof(g_tree_toggle_path), "%s", dr->path); moved = 0; }
                        else if (dr->is_dir && dr->expanded) sel = sel + 1;
                        else moved = 0;
                    } else if (g_grid_cols > 0) sel = (sel < 0) ? 0 : sel + 1;
                    else moved = 0;
                    break;
                case VK_LEFT:
                    if (P->disp_active && !P->group_date && sel >= 0 && sel < n) {   // arbre : replie / remonte au parent
                        DispRow *dr = &P->disp[sel];
                        if (dr->is_dir && dr->expanded) { snprintf(g_tree_toggle_path, sizeof(g_tree_toggle_path), "%s", dr->path); moved = 0; }
                        else { int d = dr->depth, j = sel - 1;
                               while (j >= 0 && P->disp[j].depth >= d) j--;
                               if (j >= 0) sel = j; else moved = 0; }
                    } else if (g_grid_cols > 0) sel = (sel < 0) ? 0 : sel - 1;
                    else moved = 0;
                    break;
                case VK_NEXT:  sel = (sel < 0) ? 0 : sel + pg; break;   // Page Bas
                case VK_PRIOR: sel = (sel < 0) ? 0 : sel - pg; break;   // Page Haut
                case VK_HOME:  sel = 0;     break;
                case VK_END:   sel = n - 1; break;
                case VK_RETURN:
                    moved = 0;
                    if (P->selected >= 0 && P->selected < n) {
                        if (P->disp_active) {                          // arbre : dossier -> entrer ; fichier -> ouvrir
                            DispRow *dr = &P->disp[P->selected];
                            snprintf(g_tree_open_path, sizeof(g_tree_open_path), "%s", dr->path);
                            g_tree_open_is_dir = dr->is_dir;
                        } else {
                            g_nav_into = pane_filt(P)[P->selected];
                        }
                    }
                    break;
                default: moved = 0; break;
            }
            if (moved && n > 0) {
                if (sel < 0) sel = 0;
                if (sel >= n) sel = n - 1;
                if (P->disp_active) {   // chronologie : SAUTER les en-tetes dans le sens du deplacement
                    int dir2 = (wparam == VK_UP || wparam == VK_PRIOR || wparam == VK_LEFT) ? -1 : 1;
                    while (sel >= 0 && sel < n && P->disp[sel].is_header) sel += dir2;
                    if (sel < 0)  { sel = 0;     while (sel < n  && P->disp[sel].is_header) sel++; }
                    if (sel >= n) { sel = n - 1; while (sel >= 0 && P->disp[sel].is_header) sel--; }
                }
                if (sel >= 0 && sel < n) {
                    apply_selection(P, sel, 0, shift);   // Maj = etendre la plage
                    g_scroll_to_sel = (wparam == VK_NEXT || wparam == VK_PRIOR || wparam == VK_HOME || wparam == VK_END) ? 2 : 1;
                }
            }
            g_dirty = 1;
            return 0;
        }

        case WM_SYSCHAR:
            // Caractere d'une combinaison Alt deja traitee comme raccourci : pas de "ding" de
            // menu introuvable.
            if (s_sys_ate) { s_sys_ate = 0; return 0; }
            break;
        case WM_KEYUP:
            // Le caractere d'une touche arrive TOUJOURS avant son relachement : passe ce point,
            // il n'y a plus rien a avaler (une commande sans caractere, comme F2, ne doit pas
            // manger un caractere qui arriverait sans touche -- IME, saisie emulee).
            s_cmd_ate = 0;
            break;
        case WM_CHAR: {
            if (s_cmd_ate) { s_cmd_ate = 0; return 0; }   // caractere d'un raccourci deja execute
            // Caractere Echap d'une touche qui a deja ferme un popup, ou frappe sous un petit menu.
            if (popup_char((unsigned)wparam)) return 0;
            if (g_bm_confirm) return 0;   // dialogue modal : ses touches sont deja traitees (WM_KEYDOWN)
            unsigned int c = (unsigned int)wparam;

            // Assemblage des paires de surrogates : un caractere hors BMP (emoji, CJK
            // etendu...) arrive en DEUX WM_CHAR -- surrogate HAUT (0xD800-0xDBFF) puis BAS
            // (0xDC00-0xDFFF). On recombine en un code point >= U+10000 avant l'insertion.
            // (Thread UI mono -> static sans verrou.)
            static unsigned int s_hi = 0;
            if (c >= 0xD800 && c <= 0xDBFF) { s_hi = c; return 0; }   // haut : on attend le bas
            if (c >= 0xDC00 && c <= 0xDFFF && s_hi) {                 // bas : on recombine
                c = 0x10000u + ((s_hi - 0xD800u) << 10) + (c - 0xDC00u);
            }
            s_hi = 0;   // toujours oublier un haut en attente (bas isole / caractere normal)
            if (g_fcp_open) return 0;   // popup de comparaison : ses touches sont prises en WM_KEYDOWN
            if (ctxedit_char(c)) return 0;   // editeur du menu d'un element : rien ne passe derriere
            if (netlogin_char(c)) { if (g_ready) render_frame(hwnd); return 0; }
            if (saferename_char(c)) { g_dirty = 1; if (g_ready) render_frame(hwnd); return 0; }
            if (g_zc_open || g_cq_open) return 0;   // cartes de conflit : leurs touches sont prises en WM_KEYDOWN

            // Caractere ESC (27) FANTOME : sur certaines dispositions (AZERTY), Ctrl+5 emet
            // le caractere de controle de '[' (qui vit sur la touche 5) = 27, SANS que la
            // touche Echap soit enfoncee -- bug reel : Ctrl+Maj+5 fermait la palette pendant
            // un rebind (et Ctrl+Maj+8 non : '\\' -> 28, ignore). Un VRAI Echap est deja
            // traite en WM_KEYDOWN (VK_ESCAPE) ; on n'accepte le char 27 que si la touche
            // Echap est PHYSIQUEMENT enfoncee.
            if (c == 27 && !(GetKeyState(VK_ESCAPE) & 0x8000)) return 0;

            // Pendant une CAPTURE de raccourci, les WM_CHAR compagnons de la combinaison
            // capturee ne doivent pas taper dans le filtre de la palette.
            if (cmdpal_capturing()) return 0;

            // Popup Options ouvert : la frappe alimente SON filtre (et ne passe jamais derriere).
            if (g_opt_open) {
                options_char(c);
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;   // rien ne passe derriere le popup modal
            }

            // Popup de recherche dans le contenu : la frappe va au champ qui a le focus, jamais
            // derriere. Entree, Echap, Tab et les fleches ont ete traites en WM_KEYDOWN.
            if (grepop_char_eaten(c)) return 0;
            if (g_grepop_open) {
                grepop_char(c);
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }

            // Renommage d'un onglet : la frappe va dans le champ (touches de service en WM_KEYDOWN).
            if (g_tabren_tab >= 0) {
                if (c >= 32 && c != 127 && (c < 0xD800 || c > 0xDFFF))
                    ef_insert_cp(&g_tabren_ef, g_tabren_buf, (int)sizeof(g_tabren_buf), c);
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }

            // Nommage d'une collection : la frappe va dans le champ, jamais derriere. Les touches
            // de service (Entree, Echap, fleches) ont ete traitees en WM_KEYDOWN.
            if (g_colname_id >= 0) {
                if (c == '\b') ef_backspace(&g_colname_ef, g_colname_buf);
                else if (c >= 32 && c != 127 && (c < 0xD800 || c > 0xDFFF))
                    ef_insert_cp(&g_colname_ef, g_colname_buf, (int)sizeof(g_colname_buf), c);
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }

            // Saisie d'un emplacement reseau : capte toute la frappe tant qu'elle est ouverte.
            if (netadd_char(c)) { if (g_ready) render_frame(hwnd); return 0; }

            // Dropdown du fil d'Ariane : la frappe alimente son champ de filtre.
            if (g_bcpop_open) {
                bcpop_char(c);
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }
            // Selecteur d'onglet ouvert : la frappe alimente SON champ (insertion AU CURSEUR).
            if (g_tabsw_open) {
                if (c == '\b') {
                    ef_backspace(&g_tabsw_ef, g_tabsw_query); g_tabsw_sel = 0;   // efface la selection ou le car. a gauche
                } else if (c == 27) {
                    g_tabsw_open = 0;
                } else if (c >= 32 && c != 127 && (c < 0xD800 || c > 0xDFFF)) {
                    ef_insert_cp(&g_tabsw_ef, g_tabsw_query, (int)sizeof(g_tabsw_query), c); g_tabsw_sel = 0;
                }
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }

            // Palette de commandes ouverte : la frappe alimente SON champ de recherche (filtre).
            if (g_cmd_open) {
                cmdpal_char(c);
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }

            // Popup "Aller a..." ouvert : la frappe alimente SON champ de recherche (filtre).
            if (g_goto_open) {
                gotopop_char(c);
                g_dirty = 1; if (g_ready) render_frame(hwnd);
                return 0;
            }

            // Menu contextuel ouvert : la frappe alimente SON champ de recherche de commande.
            if (g_menu_open) {
                if (c == '\b') {                                   // retour arriere
                    if (g_menu_search[0]) {
                        int p = utf8_prev(g_menu_search, (int)strlen(g_menu_search));
                        g_menu_search[p] = 0;
                        menu_search_changed();
                        if (g_ready) render_frame(hwnd);
                    }
                } else if (c >= 32 && c != 127 && (c < 0xD800 || c > 0xDFFF)) {  // caractere imprimable
                    utf8_insert_cp(g_menu_search, (int)sizeof(g_menu_search), (int)strlen(g_menu_search), c);
                    menu_search_changed();
                    if (g_ready) render_frame(hwnd);
                }
                return 0;
            }

            // Popup "filtre par type" ouvert : le texte va a SON champ de recherche.
            if (g_tfpop_open) {
                ef_clamp(&g_tfpop_ef, g_tfpop_search);
                if (c == '\b') {                                   // retour arriere
                    ef_backspace(&g_tfpop_ef, g_tfpop_search);
                } else if (c == 27) {                              // Echap ferme le popup
                    g_tfpop_open = 0;
                } else if (c >= 32 && c != 127 && (c < 0xD800 || c > 0xDFFF)) {
                    ef_insert_cp(&g_tfpop_ef, g_tfpop_search, (int)sizeof(g_tfpop_search), c);
                }
                g_tfpop_scroll = 0;
                g_dirty = 1;
                return 0;
            }

            // En renommage : le texte edite le nom (au curseur), pas le filtre.
            if (g_rename_active && g_rename_batch && g_mr_n == 0) mr_open();
            if (g_rename_active && g_rename_batch && g_mr_n > 0) {
                if (c == '\b') rb_lines_backspace(g_mr, g_mr_n);
                else if (c >= 32 && c != 127 && (c < 0xD800 || c > 0xDFFF)) {
                    char u[8] = { 0 };
                    utf8_insert_cp(u, (int)sizeof(u), 0, c);
                    rb_lines_insert(g_mr, g_mr_n, u);
                }
                mr_after();
                g_dirty = 1;
                return 0;
            }
            if (g_rename_active) {
                int has_sel = (g_rename_sel != g_rename_caret);
                if (c == '\b') {
                    if (has_sel) rename_delete_selection();           // efface la selection
                    else {
                        g_rename_caret = utf8_delete_before(g_rename_buf, g_rename_caret);
                        g_rename_sel   = g_rename_caret;
                    }
                } else if (c >= 32 && c != 127 && (c < 0xD800 || c > 0xDFFF)) {
                    if (has_sel) rename_delete_selection();           // taper REMPLACE la selection
                    g_rename_caret = utf8_insert_cp(g_rename_buf, (int)sizeof(g_rename_buf),
                                                    g_rename_caret, c);
                    g_rename_sel = g_rename_caret;
                }
                // \r (13) et Echap (27) sont geres dans WM_KEYDOWN : on les ignore ici.
                g_dirty = 1;
                return 0;
            }

            // Champ de filtre actif (clic dessus / Ctrl+F) : le texte va au filtre, au curseur.
            if (g_filter_editing) {
                ef_clamp(&g_filter_ef, P->filter_input);
                if (c == '\b') {                                  // retour arriere
                    ef_backspace(&g_filter_ef, P->filter_input);
                } else if (c == 27) {                             // Echap : vide + sort du champ
                    P->filter_input[0] = 0;
                    ef_reset(&g_filter_ef);
                    g_filter_editing = 0;
                } else if (c >= 32 && c != 127 && (c < 0xD800 || c > 0xDFFF)) {
                    ef_insert_cp(&g_filter_ef, P->filter_input, (int)sizeof(P->filter_input), c);
                }
                g_dirty = 1;
                return 0;
            }

            // La barre laterale a le clavier, ou vient de prendre la touche (Echap qui la quitte) :
            // le caractere ne va pas a la liste -- ni recherche par frappe, ni deselection.
            if (g_sb_kbd || g_sbk_ate) { g_sbk_ate = 0; return 0; }
            // Hors champ de filtre : Echap (inspector > deselection ; un popup ouvert l'a deja
            // pris, cf. popup_char), Retour arriere = remonter, Espace = inspector (preview).
            if (c == 27) {
                if (inspector_is_open()) inspector_close();
                else {
                    FileList *fl = pane_list(P);
                    int any = 0;
                    for (int i = 0; i < fl->count && !any; i++)
                        if (fl->entries[i].selected) any = 1;
                    if (any) { selection_clear(P); P->selected = -1; P->anchor = -1; }
                }
            } else if (c == ' ') {
                inspector_toggle();
            } else if (c == '\b') {
                g_nav_up = 1;                                     // remonter au parent
            } else if (c >= 32 && c != 127 && (c < 0xD800 || c > 0xDFFF)) {
                // Reglage "Action des touches" : que fait une lettre tapee sans modificateur ?
                if (g_charkey == CHARKEY_FILTER) {
                    // Ouvre le champ de filtre et y place le caractere : la frappe continue
                    // naturellement dedans (les WM_CHAR suivants passent par la branche champ).
                    g_filter_editing = 1;
                    P->filter_input[0] = 0;          // la frappe DEMARRE un filtre, elle ne
                    ef_reset(&g_filter_ef);          // s'ajoute pas a un ancien reste
                    ef_insert_cp(&g_filter_ef, P->filter_input, (int)sizeof(P->filter_input), c);
                } else if (g_charkey == CHARKEY_TYPEAHEAD) {
                    typeahead_char(c);
                }
                // CHARKEY_HOTKEY : on ne consomme rien ici. Les raccourcis a touche NUE sont
                // deja dispatches en amont dans WM_KEYDOWN ; laisser WM_CHAR inerte est
                // exactement ce qu'il faut pour qu'ils s'appliquent.
            }
            g_dirty = 1;
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

// (creation du device GPU + presentation + vsync : dans le renderer, cf. renderer_create)

// Trie la liste d'affichage d'un panneau selon sa colonne/ordre actifs (source active).
// En recherche : les buckets maintiennent search_filtered DEJA trie par nom ASC (dirs
// avant files) ; si l'utilisateur veut une autre colonne ou un ordre descendant, on
// tombe sur files_sort_indices (one-shot).
// =============================== § Scan & navigation ==========================
// (corps du scan async + navigation -> fs/scan.c). Le consommateur reste plus bas (consume_scan_result).

// =============================== § Onglets & panneaux =========================
// === Onglets ===

// (primitives onglets + arbre de panneaux -> app/tabs.c, voir tabs.h)

// =============================== § Reglages (deplacee) ========================
// Persistance registre (theme/langue/fenetre/layout) : extraite dans app/settings.c.
// main.c appelle settings_save / settings_load / restore_window (voir settings.h).

// =============================== § Tailles (deplacee) =========================
// Calcul recursif des tailles + cache : extrait dans fs/sizes.c. main.c pilote via
// sizes.h (kick_size_jobs / consume_size_results / size_cache_save/load / sizes_init).

// =============================== § Recherche (deplacee) =======================
// Le pipeline de recherche recursive (workers + merge final + filtrage) est extrait
// dans fs/search.c. main.c le pilote via l'API de search.h (request/cancel/consume/
// apply_search_filter). g_search_cur_gen et g_hwnd (definis plus haut) lui sont partages.

// Sur le thread UI : adopte un resultat de scan dans un panneau donne. Si c'est un
// refresh (preserve_next), on garde scroll/selection/filtre ; sinon on reinitialise.
// (entry_hidden -> app/tfpop.c : partage avec fs/scan.c, qui batit lui aussi la liste filtree)

// --- Recherche par FRAPPE (reglage "Action des touches" = selectionner l'element tape) -----
// On accumule les caracteres tapes rapidement et on saute a la premiere entree dont le nom
// commence par cette chaine. Le tampon se vide apres un silence : c'est ce qui distingue
// "ta" (deux lettres d'un meme mot) de "t" puis "a" (deux sauts independants).
#define TYPEAHEAD_RESET_MS 900.0
char   g_ta_buf[64] = "";
static double g_ta_last    = 0.0;

static void typeahead_char(unsigned int cp) {
    double now = now_ms();
    if (g_ta_buf[0] && (now - g_ta_last) > TYPEAHEAD_RESET_MS) g_ta_buf[0] = 0;
    g_ta_last = now;

    int len = (int)strlen(g_ta_buf);
    // Re-taper la MEME lettre alors qu'elle est seule dans le tampon = parcourir les entrees
    // qui commencent par elle, comportement attendu d'une recherche par frappe.
    int cycle = (len == 1 && cp < 128 && (int)g_ta_buf[0] == (int)cp);
    if (!cycle) {
        if (len >= (int)sizeof(g_ta_buf) - 5) return;
        utf8_insert_cp(g_ta_buf, (int)sizeof(g_ta_buf), len, cp);
    }

    int n = pane_fcount(P);
    if (n <= 0) return;
    int *flt = pane_filt(P);
    FileList *fl = pane_list(P);
    int start = (P->selected >= 0 ? P->selected : -1) + 1;   // repart APRES la selection
    // Comparaison via le REPLI casse+accents deja utilise par la recherche : taper "e"
    // trouve "Été", et la casse n'a aucune importance.
    char qf[128];
    if (!smatch_fold(g_ta_buf, qf, (int)sizeof(qf))) return;
    int qn = (int)strlen(qf);
    if (qn <= 0) return;

    for (int k = 0; k < n; k++) {
        int di = (start + k) % n;
        const char *nm = fl->entries[flt[di]].name;
        char nf[520];
        if (!smatch_fold(nm, nf, (int)sizeof(nf))) continue;
        if (strncmp(nf, qf, (size_t)qn) == 0) {
            P->selected = di;
            P->anchor   = di;
            selection_clear(P);
            fl->entries[flt[di]].selected = 1; g_sel_gen++;   // ecriture directe : cf. l'invariant
            g_scroll_to_sel = 1;
            return;
        }
    }
}

// Windows est-il en mode SOMBRE pour les applications ? La valeur vit dans le registre
// utilisateur : AppsUseLightTheme (1 = clair, 0 = sombre). Absente sur les systemes anterieurs
// a Windows 10 -> on repond "clair", ce qui est le comportement historique.
// (Cle distincte de SystemUsesLightTheme, qui ne concerne que la barre des taches.)
static int system_prefers_dark(void) {
    HKEY k;
    if (RegOpenKeyExA(HKEY_CURRENT_USER,
                      "Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                      0, KEY_QUERY_VALUE, &k) != ERROR_SUCCESS) return 0;
    DWORD v = 1, sz = sizeof(v), type = 0;
    LONG r = RegQueryValueExA(k, "AppsUseLightTheme", NULL, &type, (LPBYTE)&v, &sz);
    RegCloseKey(k);
    if (r != ERROR_SUCCESS || type != REG_DWORD) return 0;
    return v == 0;
}

// Aligne le theme courant sur le mode systeme, si le suivi est actif. Appelee au demarrage,
// a chaque changement de reglage, et sur notification de changement de theme Windows.
// N'ecrit PAS g_theme_idx dans les reglages : c'est une valeur derivee tant que le suivi dure,
// et l'ecraser ferait perdre le choix manuel de l'utilisateur s'il coupe le suivi ensuite.
void apply_system_scheme(void) {
    if (!g_sys_scheme) return;
    int want = system_prefers_dark() ? g_scheme_dark : g_scheme_light;
    if (want < 0 || want >= g_theme_count) want = 0;
    if (want != g_theme_idx) { g_theme_idx = want; g_dirty = 1; }
}

// Le geste de cette frame OUVRE-t-il l'entree survolee ? Le double-clic ouvre toujours ; le
// simple clic n'ouvre que si le reglage est actif -- et, en option, seulement les dossiers.
// Ctrl et Maj sont exclus : meme en mode simple clic, ils servent a etendre la selection,
// jamais a ouvrir (sans quoi toute selection multiple deviendrait impossible).
// Appui gauche sur l'element `di` (cf. g_selpress_*). Un element deja selectionne garde la
// selection telle quelle jusqu'au relachement ; seul le focus le suit tout de suite. Maj et le
// double-clic s'appliquent toujours sur-le-champ : ni l'un ni l'autre n'amorce un glisser.
static void press_select(Pane *pane, int di, int ctrl, int shift) {
    g_selpress_pane = -1;
    FileEntry *e = pane_disp_entry(pane, di);
    if (e && e->selected && !shift && !g_dblclick) {
        pane->selected  = di;
        g_sb_sel_path[0] = 0;   // comme apply_selection : la sidebar perd son entree courante
        g_selpress_pane = (int)(pane - g_tabs);
        g_selpress_di   = di;
        g_selpress_ctrl = ctrl;
        g_selpress_gen  = g_sel_gen;
        return;
    }
    apply_selection(pane, di, ctrl, shift);
}

// Relachement : le choix mis en attente par press_select s'applique, sauf si la selection a
// bouge entre-temps (nouveau listage, raccourci clavier...) -- l'indice ne designerait plus
// forcement le meme element.
static void selpress_release(void) {
    int p = g_selpress_pane;
    g_selpress_pane = -1;
    if (p < 0 || !g_tab_used[p] || g_sel_gen != g_selpress_gen) return;
    apply_selection(&g_tabs[p], g_selpress_di, g_selpress_ctrl, 0);
    g_dirty = 1;
}

// Arme le rectangle de selection a la position du pointeur, sur un appui dans le VIDE. La
// selection a deja ete remise a zero par l'appelant (sauf avec Ctrl) : la photo prise ici est
// donc vide sans Ctrl -- sortir du rectangle deselectionne -- et pleine avec Ctrl -- sortir la
// restitue, le geste AJOUTE.
static void marq_begin(Pane *pane, float list_x, float list_y) {
    marq_end();                                   // un geste precedent mal termine ne traine pas
    g_marq_on    = 1;
    g_marq_pane  = (int)(pane - g_tabs);
    g_marq_add   = g_click_ctrl;
    g_marq_moved = 0;
    g_marq_d0    = 0; g_marq_d1 = -1;
    g_marq_ax    = (float)g_mouse_x - list_x;
    g_marq_ay    = (float)g_mouse_y - list_y + pane->scroll_y;
    g_marq_bx    = g_marq_ax; g_marq_by = g_marq_ay;
    int n = pane_disp_count(pane);
    if (n > 0) g_marq_snap = (unsigned char *)malloc((size_t)n);
    if (g_marq_snap) g_marq_snap_n = selection_snapshot(pane, g_marq_snap, n);
    SetCapture(g_hwnd);                           // le relachement doit nous revenir hors fenetre
}

static int gesture_opens(int is_dir) {
    if (g_dblclick) return 1;
    if (!g_single_click || !g_click) return 0;
    if (g_click_ctrl || g_click_shift) return 0;
    return !g_single_click_dirs || is_dir;
}

// Nom tel qu'AFFICHE : identique au nom reel, sauf si "Afficher l'extension" est desactive --
// auquel cas on coupe au dernier point. Purement cosmetique : le tri, la recherche, le
// renommage et toutes les operations fichiers continuent d'utiliser e->name.
// Jamais applique aux DOSSIERS (un point dans un nom de dossier n'est pas une extension), ni
// aux noms commencant par un point (".gitignore" n'est pas une extension mais le nom entier).
static const char *display_name(const FileEntry *e, char *buf, int cap) {
    if (g_show_ext || e->is_dir) return e->name;
    const char *dot = NULL;
    for (const char *q = e->name; *q; q++) if (*q == '.') dot = q;
    if (!dot || dot == e->name) return e->name;
    int n = (int)(dot - e->name);
    if (n >= cap) n = cap - 1;
    memcpy(buf, e->name, (size_t)n);
    buf[n] = 0;
    return buf;
}

// --- Memoire de la vue par dossier ----------------------------------------------------------
// La vue appartient au DOSSIER (cf. app/folderview.h) : quitter un dossier puis y revenir
// retrouve son tri, son affichage et sa taille, et deux panneaux ouverts sur le meme dossier
// s'accordent sans avoir a se parler. Rien a demander : changer la vue d'un dossier suffit.

// Etat de vue COURANT d'un panneau, sous la forme rangee dans le store.
static void fv_from_pane(const Pane *p, FolderView *v) {
    v->path[0]    = 0;                 // rempli par folderview_set
    v->sort_col   = (int)p->sort_col;
    v->sort_desc  = p->sort_desc;
    v->dir_order  = p->dir_order;
    v->view_mode  = p->view_mode;
    v->view_zoom  = p->view_zoom;
    v->group_date = p->group_date;
    v->treemap    = p->treemap;
    v->miller     = p->miller;
}

static void fv_to_pane(Pane *p, const FolderView *v) {
    p->sort_col   = (SortCol)v->sort_col;
    p->sort_desc  = v->sort_desc;
    p->dir_order  = v->dir_order;
    p->view_mode  = v->view_mode;
    p->view_zoom  = v->view_zoom;
    p->group_date = v->group_date;
    p->treemap    = v->treemap;
    p->miller     = v->miller;
}

static int fv_same(const FolderView *a, const FolderView *b) {
    return a->sort_col == b->sort_col && a->sort_desc == b->sort_desc &&
           a->dir_order == b->dir_order && a->view_mode == b->view_mode &&
           a->view_zoom == b->view_zoom && a->group_date == b->group_date &&
           a->treemap == b->treemap && a->miller == b->miller;
}

// Etat de vue de chaque panneau a l'ARRIVEE dans son dossier (path = ce dossier). La memoire ne
// retient que ce qu'on CHANGE ensuite : un dossier traverse sans y toucher ne laisse rien, et
// continue de suivre la vue du panneau (ou la vue par defaut).
static FolderView g_fv_arrived[MAX_TABS];

// Un dossier garde ce qu'on lui fait. Plutot que de brancher chaque endroit qui change un
// reglage -- clic sur un titre de colonne, popup de taille, bouton d'ordre, chronologie,
// treemap --, on RECONCILIE une fois par frame : si l'etat affiche differe de l'etat range (ou,
// faute d'entree, de l'etat a l'arrivee), c'est le range qui suit. Un seul point, et aucun
// reglage a venir ne pourra oublier de s'y brancher.
static void folderview_reconcile(void) {
    for (int i = 0; i < MAX_TABS; i++) {
        if (!g_tab_used[i]) continue;
        // Scan en vol : le panneau porte deja le dossier VISE mais encore les reglages du
        // precedent -- kick_scan pose `dir` tout de suite, les reglages n'arrivent qu'avec le
        // resultat. Reconcilier maintenant enregistrerait les reglages du dossier qu'on vient de
        // QUITTER comme etant ceux du dossier verrouille. Constate : revenir dans un dossier
        // verrouille par date le retrouvait trie par nom, et le store avait ete ecrase.
        if (g_tabs[i].scanning) continue;
        // Resultats de recherche : leur tri n'est pas celui du dossier ou l'on cherche.
        if (g_tabs[i].search_mode) continue;
        FolderView cur; fv_from_pane(&g_tabs[i], &cur);
        int fi = folderview_find(g_tabs[i].dir);
        if (fi >= 0) {
            if (fv_same(&cur, &g_fv[fi])) continue;
            cur.scope = g_fv[fi].scope;   // la PORTEE n'est pas un reglage du panneau : on la garde
        } else {
            const FolderView *arr = &g_fv_arrived[i];
            if (!arr->path[0] || _stricmp(arr->path, g_tabs[i].dir) != 0 || fv_same(&cur, arr)) continue;
            cur.scope = FV_SCOPE_FOLDER;   // premier changement : le dossier commence a se souvenir
        }
        folderview_set(g_tabs[i].dir, &cur);
        settings_mark_dirty();
    }
}

static void apply_scan_result_body(Pane *pane, Arena na, Arena na_s, FileList nl);

#ifndef APPLY_LOG_MS
#define APPLY_LOG_MS 20.0   // seuil du releve ci-dessous (0 = tout journaliser, pour une mesure)
#endif

// Installe un listing neuf dans son panneau, sur le fil de l'INTERFACE : filtrer, trier,
// retrouver la selection, relancer les tailles. Tout ce temps-la, la fenetre ne repond pas --
// d'ou le releve, qui dit aussi s'il s'agissait d'une ouverture ou d'un rafraichissement.
static void apply_scan_result(Pane *pane, Arena na, Arena na_s, FileList nl) {
    double t0 = now_ms();
    int refresh = pane->preserve_next, n = nl.count;
    apply_scan_result_body(pane, na, na_s, nl);
    double ms = now_ms() - t0;
    if (ms >= APPLY_LOG_MS)
        LOG("scan applique: \"%s\" -- %d entrees (%s) en %.1f ms (fil de l'interface)",
            pane->dir, n, refresh ? "rafraichissement" : "ouverture", ms);
}

static void apply_scan_result_body(Pane *pane, Arena na, Arena na_s, FileList nl) {
    int idx = (int)(pane - g_tabs);   // l'index du panneau = position dans le tableau

    // Un scan REUSSI est la verite sur le contenu du dossier : ce qui n'y figure plus a disparu,
    // et les marques de l'utilisateur (couleur, rang) doivent partir avec. On elague ici plutot
    // qu'au moment de supprimer, pour une raison de fond : la suppression n'est pas toujours la
    // notre -- l'Explorateur, un script ou un autre onglet font le meme effet, et un elagage
    // branche sur NOTRE commande "Supprimer" les aurait tous manques.
    // Le statut est la condition qui rend la chose sure : un dossier illisible ou un support
    // debranche rendent une liste vide, et elaguer d'apres eux effacerait tout leur contenu.
    //
    // Mais UN scan ne suffit pas : un fichier qu'un logiciel reecrit en trois temps (temporaire,
    // suppression, renommage) est absent le temps d'une milliseconde, et le veilleur declenche
    // justement un scan sur la suppression. La porte (prunegate) ne laisse partir une marque
    // qu'apres DEUX scans successifs du meme dossier qui ne voient pas l'element. Elle ne
    // travaille que pour les dossiers qui portent une marque : partout ailleurs, rien n'est retenu.
    if (nl.status == SCAN_OK && pane->dir[0]) {
        if (labelcolor_dir_has(pane->dir) || itemorder_has(pane->dir)) {
            const char **nm = (const char **)malloc(sizeof(char *) * (size_t)(nl.count > 0 ? nl.count : 1));
            if (nm) {
                for (int i = 0; i < nl.count; i++) nm[i] = nl.entries[i].name;
                const char **both = NULL;
                int bn = prunegate_step(&pane->prune_gate, pane->dir, nm, nl.count, &both);
                if (bn >= 0 && both) {
                    int gone = labelcolor_prune_dir(pane->dir, both, bn)
                             + itemorder_prune(pane->dir, both, bn);
                    if (gone) settings_mark_dirty();
                    free(both);
                }
                free(nm);
            }
        } else {
            prunegate_free(&pane->prune_gate);   // plus rien a proteger ici : on oublie
        }
    }
    // Un dossier qui n'existe PLUS quitte les recents des que le scan le constate. La
    // verification periodique le purgeait aussi, mais plus tard -- et un "Precedent" vers lui
    // venait de l'y remettre en tete. Pas un support INDISPONIBLE : debranche, il reviendra.
    if (nl.status == SCAN_GONE && pane->dir[0]) recents_remove(pane->dir);

    if (!pane->preserve_next) {                 // NAVIGATION : remise a zero complete
        pane->rename_from[0] = pane->rename_to[0] = 0;   // on change de dossier : sans objet
        // L'entree de sidebar reste "selectionnee" (bleue) seulement tant qu'on est PILE dessus.
        // Des qu'on aboutit ailleurs (sous-dossier, retour, fil d'Ariane...), on repasse en grise.
        if (idx == g_active && g_sb_sel_path[0] && _stricmp(pane->dir, g_sb_sel_path) != 0)
            g_sb_sel_path[0] = 0;
        arena_destroy(&pane->data_arena);
        arena_destroy(&pane->str_arena);
        pane->data_arena = na;
        pane->str_arena  = na_s;
        pane->files = nl;
        g_sel_gen++;            // listing NEUF = plus rien de selectionne : cf. l'invariant
        pane->disp_count = 0;   // les lignes aplaties (disp) pointent dans l'ANCIENNE arene :
                                // invalides jusqu'au prochain tree_flatten (dans pane_build).
                                // Sans ca, un lecteur d'AVANT-build (bloc Inspector de
                                // render_frame) deference des FileEntry liberes -> crash.
        // Dossier Telechargements : REGROUPE par date, du plus recent au plus ancien, comme
        // l'Explorateur -- "Aujourd'hui", "Hier", "Cette semaine"... C'est le dossier ou l'on
        // cherche ce qui vient d'arriver, et un fichier telecharge n'a pas de nom qu'on connait.
        // (Le user peut toujours re-trier ou degrouper ; un dossier verrouille garde son reglage.)
        // Ce defaut appartient au DOSSIER : en le quittant, le panneau reprend la vue qu'il avait
        // en y entrant -- sinon, un dossier sans reglage fige gardant la vue du panneau, le
        // regroupement suivait partout ailleurs.
        { const char *dl = places_downloads();
          int in_dl = dl[0] && _stricmp(pane->dir, dl) == 0;
          if (in_dl && !pane->dl_saved) {
              pane->dl_saved = 1;
              pane->dl_sort_col = (int)pane->sort_col; pane->dl_sort_desc = pane->sort_desc;
              pane->dl_group_date = pane->group_date;
          } else if (!in_dl && pane->dl_saved) {
              pane->dl_saved = 0;
              pane->sort_col = (SortCol)pane->dl_sort_col; pane->sort_desc = pane->dl_sort_desc;
              pane->group_date = pane->dl_group_date;
          }
          if (in_dl) { pane->sort_col = SORT_DATE; pane->sort_desc = 1; pane->group_date = 1; } }
        // Dossier dont la vue est MEMORISEE : elle reprend la main. Appliquee APRES le cas
        // Telechargements, qui n'est qu'un defaut -- un choix de l'utilisateur passe avant une
        // convention. Avant reset_view_to_all, qui trie d'apres ces valeurs.
        // Reglages figes du dossier, ou de l'ancetre qui les etend a sa descendance ; a defaut,
        // les reglages par defaut s'il y en a. Un dossier qui n'est vise par rien garde la vue
        // du panneau, comme avant.
        { int fi = folderview_effective(pane->dir);
          if (fi >= 0)             fv_to_pane(pane, &g_fv[fi]);
          else if (g_fv_default_on) fv_to_pane(pane, &g_fv_default); }
        // Etat a l'ARRIVEE, pour la memoire automatique (cf. folderview_reconcile). Et un dossier
        // qu'on revisite redevient le plus recent : l'eviction oublie d'abord les moins visites.
        fv_from_pane(pane, &g_fv_arrived[idx]);
        snprintf(g_fv_arrived[idx].path, sizeof(g_fv_arrived[idx].path), "%s", pane->dir);
        folderview_touch(pane->dir);
        reset_view_to_all(pane);
        // Restaurer l'etat de vue. Priorite : remontee vers le parent -> re-selectionner le
        // sous-dossier qu'on vient de quitter (scroll vers lui). Sinon : cache par dossier
        // (selection + defilement exacts), pour Precedent/Suivant et les re-visites.
        const char *want = NULL;
        int restore_scroll = 0; float want_scroll = 0.0f;
        if (pane->select_after[0] && strcmp(pane->dir, pane->select_after_dir) == 0) {
            want = pane->select_after;
        } else {
            ViewState *vs = viewstate_find(pane, pane->dir);
            if (vs) { want = vs->sel[0] ? vs->sel : NULL; restore_scroll = 1; want_scroll = vs->scroll; }
        }
        int found = 0;
        if (want) {
            for (int i = 0; i < pane->filtered_count; i++) {
                FileEntry *e = &pane->files.entries[pane->filtered[i]];
                if (strcmp(e->name, want) == 0) {
                    e->selected    = 1;         // surlignage (carte bleue) comme l'Explorateur
                    pane->selected = i;         // + focus
                    pane->anchor   = i;
                    found = 1;
                    break;
                }
            }
        }
        if (restore_scroll)        pane->scroll_y = want_scroll;   // defilement exact memorise
        else if (found && idx == g_active) g_scroll_to_sel = 1;    // remontee : amener la ligne a l'ecran
        pane->select_after[0] = 0;
        kick_size_jobs(pane, idx, 0);   // navigation -> cache OK (pas de recalcul force)
        return;
    }

    // REFRESH : on garde l'ancienne liste (ET ses noms) vivante le temps de restaurer.
    pane->preserve_next = 0;
    Arena    old_arena = pane->data_arena;
    Arena    old_str   = pane->str_arena;
    FileList old       = pane->files;
    int      old_sel   = pane->selected;
    int     *old_filt  = pane->filtered;
    int      old_fc    = pane->filtered_count;

    pane->data_arena = na;
    pane->str_arena  = na_s;
    pane->files = nl;
    g_sel_gen++;            // idem : la selection est refaite par nom juste en dessous
    pane->disp_count = 0;   // idem branche navigation : disp pointe dans l'ancienne arene
                            // (detruite ci-dessous) -> invalide jusqu'au prochain flatten.
                            // C'est CE chemin (refresh watcher) qui crashait : editer un
                            // fichier avec l'Inspector ouvert en mode arbre/Details.

    // Re-filtrer la nouvelle liste avec le filtre courant (inchange). On trie TOUJOURS
    // le listing normal explicitement (sort_current_view viserait la vue de recherche
    // si elle est active).
    pane->filtered = arena_push_array(&pane->data_arena, int, nl.count > 0 ? nl.count : 1);
    int w = 0;
    for (int i = 0; i < nl.count; i++)
        if (entry_filter_ok(&nl, i, pane->dir, pane->filter) &&
            !entry_hidden(pane, &nl.entries[i]) && !scope_hidden(pane, &nl.entries[i]))
            pane->filtered[w++] = i;
    pane->filtered_count = w;
    sort_listing(pane);

    // Restaurer la selection par NOM (les entrees ont change d'adresse/d'index). Un element
    // RENOMME depuis le dernier scan porte encore son ancien nom dans `old` : on le traduit,
    // sans quoi on le croirait disparu. Renommer ne fait pas d'un fichier un autre fichier.
    #define XLATE(nm) ((pane->rename_from[0] && strcmp((nm), pane->rename_from) == 0) \
                       ? pane->rename_to : (nm))
    g_sel_gen++;   // ecriture directe sur une liste neuve : cf. l'invariant de g_sel_gen
    for (int i = 0; i < nl.count; i++) nl.entries[i].selected = 0;
    {   // Noms selectionnes d'avant, puis UN passage sur la liste neuve (cf. files_select_names).
        int ns = 0;
        for (int oi = 0; oi < old.count; oi++) ns += old.entries[oi].selected ? 1 : 0;
        if (ns > 0) {
            const char **sn = (const char **)malloc(sizeof(char *) * (size_t)ns);
            if (sn) {
                int k = 0;
                for (int oi = 0; oi < old.count; oi++)
                    if (old.entries[oi].selected) sn[k++] = XLATE(old.entries[oi].name);
                files_select_names(&pane->files, sn, k);
                free(sn);
            } else {   // memoire refusee : l'ancien parcours, lent plutot que faux
                for (int oi = 0; oi < old.count; oi++) {
                    if (!old.entries[oi].selected) continue;
                    const char *nm = XLATE(old.entries[oi].name);
                    for (int i = 0; i < nl.count; i++)
                        if (strcmp(nl.entries[i].name, nm) == 0) { nl.entries[i].selected = 1; break; }
                }
            }
        }
    }
    // Le focus/scroll affiches appartiennent a la vue de recherche quand elle est active :
    // ne les touchons pas dans ce cas (on rafraichit juste le listing normal cache).
    if (!pane->search_mode) {
        // Le focus retrouve sa ligne par NOM, et a defaut le voisin survivant le plus proche
        // (cf. files_refocus). Une suppression vise justement la ligne focalisee : sans ce
        // repli, le focus tombait a -1 et la fleche Bas repartait du PREMIER element -- on
        // perdait sa place a chaque fichier supprime.
        pane->selected = -1;
        const char **on = (const char **)malloc(sizeof(char *) * (size_t)(old_fc > 0 ? old_fc : 1));
        const char **nn = (const char **)malloc(sizeof(char *) * (size_t)(pane->filtered_count > 0 ? pane->filtered_count : 1));
        if (on && nn) {
            for (int i = 0; i < old_fc; i++)               on[i] = XLATE(old.entries[old_filt[i]].name);
            for (int i = 0; i < pane->filtered_count; i++) nn[i] = nl.entries[pane->filtered[i]].name;
            pane->selected = files_refocus(on, old_fc, old_sel, nn, pane->filtered_count);
        }
        free(on); free(nn);
        pane->anchor = pane->selected;
        // pane->scroll_y conserve ; il sera borne dans pane_build (ui_clamp_scroll).
    }

    #undef XLATE
    pane->rename_from[0] = pane->rename_to[0] = 0;   // traduction consommee : elle ne vaut que
                                                     // pour CE rafraichissement
    // Tailles des sous-dossiers. Un F5 les recalcule toutes. Le veilleur, lui, rafraichissait
    // jusqu'a quatre fois par seconde pendant qu'un fichier s'ecrit -- et chaque fois, les 300
    // sous-dossiers d'un gros dossier repassaient a "..." et repartaient en calcul. Un
    // sous-dossier dont la DATE n'a pas bouge n'a pas vu ses enfants changer : sa taille d'avant
    // est reportee telle quelle, seuls les autres sont recalcules.
    int full = pane->size_full_next;
    pane->size_full_next = 0;
    int kept = 0;
    if (!full) {
        FileNameMap om = {0};
        if (files_namemap_build(&om, &old)) {
            for (int i = 0; i < nl.count; i++) {
                FileEntry *e = &nl.entries[i];
                if (!e->is_dir) continue;
                int oi = files_namemap_find(&om, e->name);
                if (oi < 0) continue;
                const FileEntry *o = &old.entries[oi];
                if (!o->is_dir || !o->size_ready || o->mtime != e->mtime) continue;
                e->size = o->size; e->nfolders = o->nfolders; e->nfiles = o->nfiles;
                e->size_ready = 1; e->size_wanted = o->size_wanted;
            }
            files_namemap_free(&om);
            kept = 1;
        }
    }
    arena_destroy(&old_arena);   // maintenant qu'on a fini de lire l'ancienne liste
    arena_destroy(&old_str);     // (et ses noms)
    kick_size_jobs(pane, idx, kept ? SIZES_KEEP : SIZES_FORCE);
}

// Sur le thread UI : recupere les resultats de scan prets, routes vers leur panneau.
static void consume_scan_result(void) {
    for (int i = 0; i < MAX_TABS; i++) {
        int have = 0, gen = 0;
        Arena na = {0}, na_s = {0};
        FileList nl = {0};
        int *order = NULL; SortCol ocol = SORT_NAME; int odesc = 0;
        FileSortKeys okeys; memset(&okeys, 0, sizeof(okeys));
        unsigned *ocats = NULL;

        EnterCriticalSection(&g_mailbox_lock);
        if (g_mailbox[i].full) {
            have = 1;
            na = g_mailbox[i].arena; na_s = g_mailbox[i].arena_s; nl = g_mailbox[i].list; gen = g_mailbox[i].gen;
            order = g_mailbox[i].order; ocol = g_mailbox[i].order_col; odesc = g_mailbox[i].order_desc;
            okeys = g_mailbox[i].keys;
            ocats = g_mailbox[i].cats;
            g_mailbox[i].full = 0;
        }
        LeaveCriticalSection(&g_mailbox_lock);
        if (!have) continue;

        if (g_tab_used[i] && gen == g_tabs[i].scan_gen) {
            // L'ordre trie par le fil de lecture accompagne SON listing (il vit dans `na`) ; sans
            // lui, plus d'ordre garde du tout -- celui du listing precedent ne vaut plus rien.
            Pane *tp = &g_tabs[i];
            pane_sortjob_release(tp);   // un tri en fond portait sur l'ancien listing
            tp->presort = order; tp->presort_entries = nl.entries; tp->presort_n = nl.count;
            tp->presort_col = (int)ocol; tp->presort_desc = odesc;
            tp->sortkeys = okeys;   // (dans `na` aussi : meme duree de vie que l'ordre)
            tp->cats = ocats; tp->cats_entries = nl.entries; tp->cats_n = nl.count;
            apply_scan_result(tp, na, na_s, nl);
            g_tabs[i].scanning = 0;
            pane_patch_flush(i);   // modifications arrivees pendant la relecture
            if (g_tabs[i].evq_n || g_tabs[i].evq_lost) refresh_from_watch(i);   // ajouts/retraits aussi
            // Listing lu a l'avance : deja a l'ecran ; une relecture ordinaire le confirme.
            if (g_tabs[i].pf_revalidate) { g_tabs[i].pf_revalidate = 0; refresh_pane(i); }

            // Renommage apres creation : seulement pour l'onglet ACTIF (etat UI actif).
            if (i == g_active && g_rename_pending[0] &&
                strcmp(g_tabs[i].dir, g_rename_pending_dir) == 0) {
                for (int di = 0; di < P->filtered_count; di++) {
                    int ei = P->filtered[di];
                    if (strcmp(P->files.entries[ei].name, g_rename_pending) == 0) {
                        P->selected = di; P->anchor = di;
                        g_scroll_to_sel = 1;
                        start_rename(ei);
                        g_rename_creating = 1;   // creation -> grise les autres lignes (le neuf ressort)
                        break;
                    }
                }
                g_rename_pending[0] = 0;
            }
        } else {
            arena_destroy(&na);     // panneau ferme ou resultat perime
            arena_destroy(&na_s);
        }
    }
}

// Recalcule P->filtered selon la relation entre l'ancien et le nouveau filtre.
static void filter_update(const char *newf) {
    FilterRelation rel = filter_relation(P->filter, newf);
    if (rel == FILTER_IDENTICAL) return;

    int w = 0;
    if (rel == FILTER_EXTENSION) {
        // Plus restrictif : on ne refiltre QUE le resultat courant (sous-ensemble).
        for (int k = 0; k < P->filtered_count; k++) {
            int idx = P->filtered[k];
            if (entry_filter_ok(&P->files, idx, P->dir, newf) &&
                !entry_hidden(P, &P->files.entries[idx]) &&
                !scope_hidden(P, &P->files.entries[idx])) P->filtered[w++] = idx;
        }
    } else {
        // Reduction ou disjoint : on refiltre toute la liste.
        for (int i = 0; i < P->files.count; i++) {
            if (entry_filter_ok(&P->files, i, P->dir, newf) &&
                !entry_hidden(P, &P->files.entries[i]) &&
                !scope_hidden(P, &P->files.entries[i])) P->filtered[w++] = i;
        }
    }
    P->filtered_count = w;
    sort_current_view(P);

    snprintf(P->filter, sizeof(P->filter), "%s", newf);
    P->scroll_y = 0;
    P->selected = -1;
    P->anchor   = -1;
}

static void do_navigate_into(int index) {
    if (P->search_mode) {                          // resultat de recherche : chemin reconstruit
        if (index < 0 || index >= P->search_files.count) return;
        FileEntry e = P->search_files.entries[index];
        const char *rel = P->search_reldir[index];
        char dir[1024];
        if (rel[0]) files_path_join(dir, sizeof(dir), P->search_root, rel);
        else        snprintf(dir, sizeof(dir), "%s", P->search_root);
        char path[1024];
        files_path_join(path, sizeof(path), dir, e.name);
        if (e.is_dir || zip_is_archive_name(e.name)) {                     // dossier OU archive : on y entre
            cancel_search(P, g_active);
            navigate_to(path);
        }
        else          open_file_reported(path);                                  // fichier : on l'ouvre
        return;
    }
    if (index < 0 || index >= P->files.count) return;
    // Corbeille : un element supprime ne s'ouvre pas et ne se parcourt pas -- il n'est plus la.
    if (strcmp(P->dir, BIN_PATH) == 0) return;
    FileEntry e = P->files.entries[index];   // copie : P->files peut changer ensuite

    char path[1024];
    files_path_join(path, sizeof(path), P->dir, e.name);
    if (e.is_dir || zip_is_archive_name(e.name)) navigate_to(path);   // dossier OU archive .zip : on y entre
    else          open_file_reported(path);  // fichier : on l'ouvre avec l'appli par defaut
}

static void do_navigate_up(void) {
    char path[1024];
    snprintf(path, sizeof(path), "%s", P->dir);
    files_path_up(path);
    navigate_to(path);
}

// Pousse une Shape pleine (rectangle colore) dans l'arene. Renvoie 1.
// push_rect / push_rect4 / push_icon : primitives de dessin deplacees dans ui/ui.c
// (declarees dans ui.h, deja inclus). main.c continue de les appeler a l'identique.

// Re-scanne le dossier courant (apres une operation qui en change le contenu).
// On copie P->dir d'abord : kick_scan ecrit dans P->dir, et snprintf vers
// soi-meme serait un comportement indefini.

// Re-scanne l'onglet `idx` (sans toucher au focus ni au watcher). Utilise quand le
// watcher signale un changement disque sur le dossier de cet onglet.
static void refresh_pane(int idx) {
    if (idx < 0 || idx >= MAX_TABS || !g_tab_used[idx]) return;
    char tmp[1024];
    snprintf(tmp, sizeof(tmp), "%s", g_tabs[idx].dir);
    kick_scan(&g_tabs[idx], idx, tmp);
}

// Onglet pose sur un partage reseau, verdict de la sonde de fond. Une lettre de lecteur qui
// disparait se voit sans I/O (masque des lettres, drives_evacuate) ; un partage n'a pas de
// lettre, et son listing restait affiche -- fantome -- apres la chute du serveur. L'onglet
// RESTE sur son chemin, qui garde son sens (une lettre, elle, peut etre reattribuee a un autre
// support) :
//  - ne repond plus, listing affiche -> re-scan, qui conclut "injoignable" (ou "supprime" si
//    le partage, lui, repond encore) ;
//  - repond de nouveau, onglet "injoignable" -> re-scan : le contenu revient tout seul.
// Jamais pendant un scan en vol : contre un serveur mort, l'ouverture attend une vingtaine de
// secondes avant d'echouer, et plusieurs sondes tombent pendant ce temps-la.
static void sbcheck_pane(const SbCheckItem *it) {
    int i = it->tab;
    if (i < 0 || i >= MAX_TABS || !g_tab_used[i]) return;
    Pane *tp = &g_tabs[i];
    if (tp->scanning || tp->is_thispc || tp->search_mode || strcmp(tp->dir, it->path) != 0) return;
    int lost = it->dead && tp->files.status == SCAN_OK;
    int back = !it->dead && tp->files.status == SCAN_UNAVAILABLE;
    if (!lost && !back) return;
    LOG("reseau: onglet %d -- \"%s\" %s", i, tp->dir, lost ? "ne repond plus" : "repond de nouveau");
    refresh_pane(i);
    g_dirty = 1;
}

// --- Amortissement des rafraichissements -----------------------------------------------------
// Une longue tache de fond -- copie, suppression massive -- fait tomber les notifications du
// veilleur par centaines par seconde. Re-scanner a chacune, c'est relire le dossier cent fois
// pour un contenu qui ne sera de toute facon lu qu'a la frame suivante. Mesure sur ~40 000
// operations dans le dossier AFFICHE : 4 072 notifications, et un rendu soutenu a ~148 images
// par seconde pendant toute la duree.
//
// On tient donc une CADENCE plutot qu'une reaction. Le premier changement passe tout de suite
// (creer un fichier doit se voir), les suivants sont regroupes et appliques au plus une fois
// par REFRESH_MIN_MS ; quand l'activite cesse, un dernier rafraichissement rattrape le reste.
// Laisser la liste FIGEE pendant toute une copie serait pire que de la voir clignoter -- d'ou
// une cadence, et non une simple attente de fin d'activite.
//
// Un test sur l'ECART est ici sain, alors qu'il avait fallu le retirer de l'amortissement de
// l'apercu : l'instant de reference est celui du dernier rafraichissement EFFECTUE, et il
// continue d'avancer pendant la rafale. Il ne peut donc pas deriver, la ou l'apercu ne chargeait
// plus rien et voyait son ecart grandir sans fin.
#define REFRESH_MIN_MS 250.0   // cadence sous activite soutenue : la liste progresse
                               // visiblement sans relire le dossier cent fois par seconde.
                               // Valeur de PERCEPTION, pas ajustee sur une mesure.
static double g_tab_refresh_due[MAX_TABS];    // echeance du rafraichissement differe (0 = aucun)
static double g_tab_refresh_last[MAX_TABS];   // dernier rafraichissement EFFECTUE

// Rafraichissement voulu par le VEILLEUR, a sa cadence : la file d'evenements du panneau
// s'applique au listing (pane_patch_structure) ; a defaut, on relit. Une relecture en vol avec une
// file en attente : on la laisse finir, son resultat applique la file (cf. consume_scan_result).
static void refresh_from_watch(int idx) {
    Pane *p = &g_tabs[idx];
    if (p->scanning && (p->evq_n || p->evq_lost)) return;
    if (!p->evq_lost && p->evq_n > 0 && pane_patch_structure(p)) {
        p->evq_n = 0;
        g_dirty = 1;
        return;
    }
    p->evq_n = 0; p->evq_lost = 0;
    refresh_pane(idx);
}

static void refresh_request(int idx) {
    if (idx < 0 || idx >= MAX_TABS || !g_tab_used[idx]) return;
    double now = now_ms();
    if (now - g_tab_refresh_last[idx] >= REFRESH_MIN_MS) {
        g_tab_refresh_last[idx] = now;
        g_tab_refresh_due[idx]  = 0.0;
        refresh_from_watch(idx);
    } else if (g_tab_refresh_due[idx] == 0.0) {
        g_tab_refresh_due[idx] = g_tab_refresh_last[idx] + REFRESH_MIN_MS;
    }
}

// Applique les rafraichissements arrives a echeance (appele a chaque frame).
static void refresh_drain(void) {
    double now = now_ms();
    for (int i = 0; i < MAX_TABS; i++) {
        if (g_tab_refresh_due[i] == 0.0) continue;
        if (!g_tab_used[i]) { g_tab_refresh_due[i] = 0.0; continue; }   // onglet ferme entre-temps
        if (now < g_tab_refresh_due[i]) continue;
        g_tab_refresh_due[i]  = 0.0;
        g_tab_refresh_last[i] = now;
        refresh_from_watch(i);
    }
}

// Delai (ms) avant le prochain rafraichissement differe, ou -1 si aucun n'attend. La boucle
// principale borne son sommeil dessus : une echeance que personne ne vient constater ne se
// declencherait qu'au reveil suivant, jusqu'a deux secondes plus tard.
static double refresh_due_in_ms(void) {
    double best = -1.0, now = now_ms();
    for (int i = 0; i < MAX_TABS; i++) {
        if (g_tab_refresh_due[i] == 0.0) continue;
        double d = g_tab_refresh_due[i] - now; if (d < 0.0) d = 0.0;
        if (best < 0.0 || d < best) best = d;
    }
    return best;
}

// =============================== § Operations fichiers ========================
// (collecte/renommage/creation + menu_action -> app/fileactions.c)

// Hauteur totale du contenu du menu (items + separateurs + marges).
// =============================== § Menu : rendu (deplace) =====================
// Construction + dessin du menu contextuel : extrait dans app/menu.c (voir menu.h).
// menu_action (ci-dessus) reste ici : il dispatche les actions vers les operations fichiers.

// La version web a sa palette, claire ou sombre selon le theme choisi (cf. webui_theme).
static const Theme *theme(void) {
    return g_web_ui ? webui_theme(&g_themes[g_theme_idx]) : &g_themes[g_theme_idx];
}

// Applique une couleur de theme a une Box.
static void box_color(Box *b, Color c) { b->r = c.r; b->g = c.g; b->b = c.b; b->a = c.a; }

// Largeur en pixels des `n` premiers OCTETS de `s` (mesure d'un prefixe de texte).
static float prefix_width_f(Font *f, const char *s, int n) { return tx_prefix_width(f, s, n); }
static float prefix_width(const char *s, int n)            { return tx_prefix_width(&g_font, s, n); }

// Offset d'octet dans `s` le plus proche de l'abscisse `x` (relative au debut du texte).
// Sert a poser le curseur du champ filtre/recherche au clic.
static int filt_caret_at_x(const char *s, float x) { return tx_caret_at_x(&g_font, s, x); }

// Helpers d'edition de champ texte -> delegent au module partage app/textedit.c (wrappers minces ;
// on garde ces noms pour ne pas toucher les nombreux sites d'appel filtre/Go To/popups).
static void filt_word_bounds(const char *s, int off, int *start, int *end) { tx_word_bounds(s, off, start, end); }
static int  caret_at_x_f(Font *f, const char *s, float x) { return tx_caret_at_x(f, s, x); }
static int  word_left(const char *s, int off)  { return tx_word_left(s, off); }
static int  word_right(const char *s, int off) { return tx_word_right(s, off); }

// (toolbar_button -> ui/widgets.c)

// (codepoints d'icones Segoe -> ui/glyphs.h)

// Lignes du popup "taille d'affichage", de HAUT en BAS. Le mode
// "actif" est desormais DERIVE du zoom (% le plus proche), donc pas de tableau de modes : le
// zoom (P->view_zoom) est la seule source de verite.
static const int      VIEWPOP_STR [6] = { STR_VIEW_XL, STR_VIEW_L, STR_VIEW_M, STR_VIEW_COLUMNS, STR_VIEW_LIST, STR_VIEW_DETAILS };
static const unsigned VIEWPOP_ICON[6] = { ICON_VIEWPHOTO, ICON_VIEWPHOTO, ICON_VIEWPHOTO, ICON_VIEWCOL, ICON_VIEWLIST, ICON_VIEWDET };
// % de zoom associe a chaque mode (haut->bas). La taille des elements est pilotee par ce %,
// et chaque bouton est positionne a SA hauteur sur le slider.
static const int VIEWPOP_PCT[6] = { 100, 65, 30, 20, 10, 0 };
// Ligne (mode) dont le % est le plus proche du zoom courant -> mode "actif" (surbrillance + barre).
static int viewpop_nearest(int zoom) {
    int best = 0, bd = 1000;
    for (int r = 0; r < 6; r++) { int d = VIEWPOP_PCT[r] - zoom; if (d < 0) d = -d; if (d < bd) { bd = d; best = r; } }
    return best;
}

// Geometrie/etat du popup "taille d'affichage" (calcules dans la barre de statut, dessines apres).
#define VIEWPOP_TRACK (250.0f * g_dpi_scale)   // hauteur de la piste du slider (0% en bas .. 100% en haut)
#define VIEWPOP_PAD   (18.0f * g_dpi_scale)    // marge haut/bas (les boutons aux extremes doivent tenir)
#define VIEWPOP_BTNH  (20.0f * g_dpi_scale)    // hauteur (fine) d'un bouton
// Sous le curseur, une ligne a part pour la CASCADE : ce n'est pas un cran de taille. Puis la
// MEMOIRE de la vue : ce dossier et ses sous-dossiers, vue par defaut, effacer le defaut (cette
// derniere seulement s'il y en a un).
#define VIEWPOP_CASCADE_H (VIEWPOP_BTNH + 14.0f * g_dpi_scale)
#define VIEWPOP_MEMROW_H  (VIEWPOP_BTNH + 6.0f * g_dpi_scale)
static int   viewpop_mem_rows(void) { return g_fv_default_on ? 3 : 2; }
static float viewpop_extra(void) {
    return VIEWPOP_CASCADE_H + 4.0f * g_dpi_scale + (float)viewpop_mem_rows() * VIEWPOP_MEMROW_H;
}
#define VIEWPOP_EXTRA viewpop_extra()
static float viewpop_total_h(void) { return VIEWPOP_TRACK + 2.0f * VIEWPOP_PAD + VIEWPOP_EXTRA; }
static const int VIEWMEM_STR[3] = { STR_VIEWMEM_TREE, STR_VIEWMEM_DEFAULT, STR_VIEWMEM_CLEARDEF };
// Largeur que demandent les lignes de la memoire (la popup s'elargit si une langue l'exige).
static float viewpop_mem_w(void) {
    float wmax = 0.0f;
    for (int r = 0; r < 3; r++) { float t = font_text_width(&g_font, tr(VIEWMEM_STR[r])); if (t > wmax) wmax = t; }
    return 6.0f + 6.0f + 28.0f + wmax + 18.0f * g_dpi_scale;
}
static int   g_viewpop_show = 0;                              // visible cette frame ?
static float g_viewpop_rx, g_viewpop_ry, g_viewpop_rw, g_viewpop_rh;
static float g_viewbtn_x, g_viewbtn_y, g_viewbtn_w, g_viewbtn_h;   // rect du bouton "taille d'affichage"

// --- Popup du HAMBURGER (menu d'application) : g_hampop_open declare plus
//     haut (utilise par window_proc) ; rect ci-dessous (calcule a la frame). ---
static float g_hampop_rx, g_hampop_ry, g_hampop_rw, g_hampop_rh;   // rect (frame courante)
// (g_vslider_drag / g_vslider_y0 / g_vslider_y1 declares plus haut, avant le WndProc)

// (modele du popup filtre-type -> app/tfpop.c)

// La souris est-elle au-dessus du popup ? (pour neutraliser le survol des lignes de la liste
// en arriere-plan). Utilise le rect g_tfpop_r* calcule en debut de frame.
static int mouse_over_tfpop(void) {
    return g_tfpop_open && g_mouse_x >= g_tfpop_rx && g_mouse_x < g_tfpop_rx + g_tfpop_rw &&
           g_mouse_y >= g_tfpop_ry && g_mouse_y < g_tfpop_ry + g_tfpop_rh;
}

// Idem pour le popup "taille d'affichage" (bas-droite). g_viewpop_* sont calcules dans la barre.
static int mouse_over_viewpop(void) {
    return g_viewpop_show && g_mouse_x >= g_viewpop_rx && g_mouse_x < g_viewpop_rx + g_viewpop_rw &&
           g_mouse_y >= g_viewpop_ry && g_mouse_y < g_viewpop_ry + g_viewpop_rh;
}
static int mouse_over_hampop(void) {
    return g_hampop_open && g_mouse_x >= g_hampop_rx && g_mouse_x < g_hampop_rx + g_hampop_rw &&
           g_mouse_y >= g_hampop_ry && g_mouse_y < g_hampop_ry + g_hampop_rh;
}

// Recalcule pane->filtered (mode normal) = filtre texte ET filtre par type, puis re-trie.
// Le filtre texte d'une entree de listing, etiquettes comprises. Elles seules demandent le
// chemin complet ; il n'est fabrique que si le filtre en porte. `base` = dossier du listing,
// sauf quand le listing porte lui-meme l'emplacement de chaque entree (une etiquette ouverte).
static int entry_filter_ok(const FileList *fl, int i, const char *base, const char *filter) {
    const FileEntry *e = &fl->entries[i];
    if (!filter[0]) return 1;
    if (!filter_match_entry(e->name, e->is_dir, filter)) return 0;
    if (!filter_has_tags(filter)) return 1;
    char path[1024];
    files_path_join(path, sizeof(path), (fl->dirs && fl->dirs[i]) ? fl->dirs[i] : base, e->name);
    return filter_tags_ok(path, filter);
}

void visibility_refilter_all(void) {
    for (int t = 0; t < MAX_TABS; t++)
        if (g_tab_used[t] && !g_tabs[t].search_mode) tfilter_rebuild(&g_tabs[t]);
}
void hidden_files_toggle(void) {
    g_show_hidden = !g_show_hidden;
    visibility_refilter_all();
    settings_mark_dirty();
    g_dirty = 1;
}

// Rebatit la liste filtree d'un panneau (filtre texte + visibilite). Non-static : le menu du
// bouton "..." bascule caches/systeme et doit rafraichir tous les onglets (declaree dans tfpop.h).
void tfilter_rebuild(Pane *p) {
    int w = 0;
    for (int i = 0; i < p->files.count; i++) {
        FileEntry *e = &p->files.entries[i];
        if (!entry_filter_ok(&p->files, i, p->dir, p->filter)) continue;
        if (entry_hidden(p, e) || scope_hidden(p, e)) continue;
        p->filtered[w++] = i;
    }
    p->filtered_count = w;
    sort_listing(p);
    if (p->selected >= p->filtered_count) { p->selected = -1; p->anchor = -1; }
}

// (push_checkbox -> ui/widgets.c)

// Dimensions de la liste de fichiers (partagees entre pane_build et pane_emit).
// Hauteur d'une ligne. RECALCULEE depuis line_height apres font_init (= texte + marge
// constante), pour que la densite suive la taille de police sans jamais comprimer le
// texte. La valeur ici n'est qu'un defaut avant l'init.
// Gabarit d'une tuile de lecteur (vue "Ce PC"). Partage entre la MESURE du contenu et son
// DESSIN : les deux doivent s'accorder, sinon le defilement se borne sur une hauteur qui n'est
// pas celle affichee.
#define THISPC_TILE_W (270.0f * g_dpi_scale)
#define THISPC_TILE_H (54.0f  * g_dpi_scale)
static float ROW_H = 22.0f;
// Marge verticale -> ROW_H ~25px a la valeur par defaut (g_row_spacing = 6). Reglable via
// Options ("Espacement") : c'est la DENSITE de la liste, independante de la taille de police.
#define ROW_PADDING ((float)g_row_spacing * g_dpi_scale)

// Recalcule ROW_H sans toucher aux polices (changement d'espacement seul : inutile de
// rasteriser a nouveau les atlas, contrairement a un changement de taille de police).
void row_h_recompute(void) {
    ROW_H = (float)(int)(g_font.line_height + 0.5f) + ROW_PADDING
          + (g_web_ui ? 16.0f * g_dpi_scale : 0.0f);   // version web : des lignes qui respirent
}

// Police des TITRES : seule la version web en dessine (le nom du dossier en tete de liste). Elle
// n'existe donc que la : en design explorateur, ni atlas ni objets DirectWrite de plus.
// Appelee aussi au moment de dessiner -- le reglage peut etre lu avant que les polices existent.
#define FONT_TITLE_PX 22
static void title_font_sync(void) {
    if (g_web_ui && !g_title_font.dw_factory && g_font.dw_factory) {
        const char *fam = g_font_name[0] ? g_font_name : "Segoe UI";
        int px = (int)((float)(FONT_TITLE_PX + g_font_delta) * g_dpi_scale + 0.5f);
        font_init_ex(&g_title_font, fam, px, 0, 600, px > 32 ? 1024 : 512);   // semi-gras, petit atlas
        g_title_font.band = &g_title_arena;
    } else if (!g_web_ui && g_title_font.dw_factory) {
        font_shutdown(&g_title_font);
    }
}

// Passe d'un design a l'autre. Les menus ancres sous la bande du haut se referment : la bande
// change de hauteur, ils resteraient poses en l'air.
static void web_ui_set(int on) {
    on = on ? 1 : 0;
    if (on == g_web_ui) return;
    g_web_ui = on;
    row_h_recompute();
    title_font_sync();
    g_hampop_open = 0;
    g_tabsw_open  = 0;
    g_webnew_open = 0;
    settings_mark_dirty();
    g_dirty = 1;
}

// Un glyphe envoye dans la bande de l'autre police (cf. Font::band) : l'emission l'a range dans
// la bonne, on note l'appel a corriger. Une ligne par appelant, avec son decalage dans l'exe
// (a chercher dans le .map du build).
static void font_band_log(const Font *f, const Arena *got, const void *caller) {
    static const void *seen[32];
    static int nseen;
    for (int i = 0; i < nseen; i++) if (seen[i] == caller) return;
    if (nseen < 32) seen[nseen++] = caller;
    LOG("bandes: texte en %s pousse dans %s, range dans sa bande -- appelant FileComet.exe+0x%llX",
        f == &g_font ? "grande police" : "petite police",
        got == &g_frame_arena ? "l'arene de frame" : got == &g_small_arena ? "l'arene small" : "une autre arene",
        (unsigned long long)((const char *)caller - (const char *)GetModuleHandleW(NULL)));
}

// (Re)cree les deux polices a la taille physique du DPI courant + recalcule ROW_H.
// Appelee a l'init (via main) et a chaque WM_DPICHANGED. Le contexte GL doit etre courant.
static void dpi_rebuild_fonts(void) {
    if (g_font.dw_factory)      font_shutdown(&g_font);
    if (g_menu_font.dw_factory) font_shutdown(&g_menu_font);
    if (g_title_font.dw_factory) font_shutdown(&g_title_font);
    const char *fam = g_font_name[0] ? g_font_name : "Segoe UI";
    font_set_cleartype(g_cleartype);
    font_init(&g_font,      fam, (int)((float)(FONT_MAIN_PX + g_font_delta) * g_dpi_scale + 0.5f), 0);
    font_init(&g_menu_font, fam, (int)((float)(FONT_MENU_PX + g_font_delta) * g_dpi_scale + 0.5f), 1);
    // Une police, une bande : celle que render_frame dessine avec son atlas (cf. Font::band).
    g_font.band      = &g_frame_arena;
    g_menu_font.band = &g_small_arena;
    font_band_report = font_band_log;
    title_font_sync();
    // ROW_H = hauteur du texte + marge (entiere pour l'alignement pixel).
    row_h_recompute();
    renderer_set_atlas(g_font.atlas_tex);
}

// Actions d'APPLICATION des commandes remappables (table g_commands, cf. commands.c) :
// implementees ici car elles touchent les etats internes de main.c (popups, requetes
// differees, recherche). Appelees par command_dispatch, donc TOUJOURS hors des modes
// d'edition (le dispatch est place apres eux dans WM_KEYDOWN).
// Deplace la selection d'un cran dans le listing (dir = -1 haut, +1 bas) et fige le resultat
// comme ordre manuel du dossier. Renvoie 1 si quelque chose a bouge.
static int order_move(int dir) {
    Pane *p = P;
    // La recherche melange des dossiers, la chronologie impose ses propres groupes : dans les
    // deux cas la position d'une ligne n'appartient pas au dossier, il n'y a rien a ranger.
    if (p->search_mode || p->group_date) return 0;
    // Un FILTRE TEXTE cache des entrees qui n'auraient alors aucun rang : en vidant le filtre,
    // tout le reste du dossier se retrouverait rejete en fin de liste. Le filtre est passager,
    // on attend qu'il soit leve. (Les entrees masquees par leurs ATTRIBUTS, elles, sont un
    // reglage durable : elles prennent leur rang quand on les affiche, et pas avant.)
    if (p->filter[0]) return 0;

    int n = p->filtered_count;
    if (n < 2) return 0;
    unsigned char *sel = (unsigned char *)calloc((size_t)p->files.count, 1);
    if (!sel) return 0;
    int nsel = 0;
    for (int i = 0; i < n; i++) {
        int e = p->filtered[i];
        if (p->files.entries[e].selected) { sel[e] = 1; nsel++; }
    }
    if (nsel == 0 || nsel == n) { free(sel); return 0; }   // rien a deplacer, ou rien pour enjamber

    // Retenir SUR QUOI porte le focus avant de remanier les lignes -- par indice d'entree en vue
    // plate, par chemin en vue arbre (ou `selected` designe une ligne de `disp`, renumerotee au
    // prochain aplatissement). Laisser un indice perime serait le pire des deux mondes : le focus
    // se poserait en silence sur une AUTRE ligne, que F2 ou Suppr viseraient ensuite.
    int focus_e = -1;
    if (p->disp_active) {
        if (p->selected >= 0 && p->selected < p->disp_count && p->disp[p->selected].path)
            snprintf(p->focus_after, sizeof(p->focus_after), "%s", p->disp[p->selected].path);
        else
            p->selected = p->anchor = -1;
    } else if (p->selected >= 0 && p->selected < n) {
        focus_e = p->filtered[p->selected];
    }

    int moved = itemorder_shift(p->filtered, sel, n, dir);
    free(sel);
    if (!moved) { p->focus_after[0] = 0; return 0; }

    // L'ordre affiche EST desormais l'ordre range. On l'enregistre en entier : une position ne
    // se decrit que par rapport a tout le reste.
    const char **names = (const char **)malloc(sizeof(char *) * (size_t)n);
    if (names) {
        for (int i = 0; i < n; i++) names[i] = p->files.entries[p->filtered[i]].name;
        itemorder_set(p->dir, names, n);
        free(names);
        settings_mark_dirty();
    }
    if (focus_e >= 0) {
        for (int i = 0; i < n; i++)
            if (p->filtered[i] == focus_e) { p->selected = i; p->anchor = i; break; }
    }
    g_scroll_to_sel = 1;   // suivre l'element deplace s'il sort de l'ecran
    g_dirty = 1;
    return 1;
}

// Chemin ABSOLU de l'element courant du panneau actif, s'il designe un vrai fichier ou dossier :
// ni "Ce PC", ni l'interieur d'une archive (chemin virtuel qu'aucune autre application ne sait
// ouvrir). 0 sinon.
static int current_item_path(char *ap, int cap) {
    ap[0] = 0;
    if (P->is_thispc || P->selected < 0 || !pane_disp_entry(P, P->selected)) return 0;
    if (P->disp_active) snprintf(ap, (size_t)cap, "%s", P->disp[P->selected].path);
    else                entry_abs_path(P, pane_filt(P)[P->selected], ap, cap);
    char zp[1024], zi[1024];
    if (!ap[0] || zip_split_path(ap, zp, sizeof(zp), zi, sizeof(zi))) { ap[0] = 0; return 0; }
    return 1;
}

// Palette "Comparer des dossiers" : le dossier courant est retenu (ou rejoint le premier).
static void fc_compare_open(void) { foldercmp_pick(P->dir); }

void command_app_action(int what) {
    switch (what) {
        case CMDA_SAFERENAME: {
            // Les elements PRIS, d'ou qu'ils viennent : en recherche, chacun garde son dossier --
            // c'est ici qu'on renomme des resultats, F2 ne le sait pas. Sans selection : la ligne
            // courante, seule.
            if (P->is_thispc || strcmp(P->dir, BIN_PATH) == 0) break;
            FileList *fl = pane_list(P);
            int *flt = pane_filt(P);
            int  fc  = pane_fcount(P), n = 0;
            for (int k = 0; k < fc; k++) if (fl->entries[flt[k]].selected) n++;
            int one = -1;
            if (n == 0 && !P->disp_active && P->selected >= 0 && P->selected < fc) { one = flt[P->selected]; n = 1; }
            if (n == 0) break;
            const char **paths = arena_push_array(&g_frame_arena, const char *, n);
            int *isdir = arena_push_array(&g_frame_arena, int, n);
            int w2 = 0;
            for (int k = 0; k < fc && w2 < n; k++) {
                int i = flt[k];
                if (one >= 0 ? i != one : !fl->entries[i].selected) continue;
                char *pth = arena_push_array(&g_frame_arena, char, 1024);
                entry_abs_path(P, i, pth, 1024);
                paths[w2] = pth; isdir[w2] = fl->entries[i].is_dir; w2++;
            }
            saferename_open(paths, isdir, w2);
            break;
        }
        case CMDA_MEDIA_PLAY:    inspector_media_command(INSP_MEDIA_PLAYPAUSE); break;
        case CMDA_MEDIA_BACK:    inspector_media_command(INSP_MEDIA_BACK);      break;
        case CMDA_MEDIA_FORWARD: inspector_media_command(INSP_MEDIA_FORWARD);   break;
        case CMDA_MEDIA_VOLUP:   inspector_media_command(INSP_MEDIA_VOLUP);     break;
        case CMDA_MEDIA_VOLDOWN: inspector_media_command(INSP_MEDIA_VOLDOWN);   break;
        case CMDA_MEDIA_MUTE:    inspector_media_command(INSP_MEDIA_MUTE);      break;
        case CMDA_QUICKLOOK: {
            char ap[1024];
            if (current_item_path(ap, sizeof(ap))) quicklook_toggle(ap);
            break;
        }
        case CMDA_ORDER_UP:   order_move(-1); break;
        case CMDA_ORDER_DOWN: order_move(+1); break;
        case CMDA_OP_COPY:
            // Une selection de TEXTE dans la preview de l'inspector prime sur les fichiers.
            if (inspector_has_selection()) inspector_copy_selection(g_hwnd);
            else g_op_request = ACT_COPY;
            break;
        case CMDA_OP_CUT:    g_op_request = ACT_CUT;    break;
        case CMDA_OP_PASTE:  g_op_request = ACT_PASTE;  break;
        case CMDA_OP_DELETE: g_op_request = ACT_DELETE; break;
        case CMDA_OP_DELETE_PERM: g_op_request = ACT_DELETE_PERM; break;
        case CMDA_OP_REFRESH:
            if (P->search_mode) {                 // en recherche : re-indexer
                cancel_search(P, g_active);
                request_search(P, g_active);
            } else {
                g_op_request = ACT_REFRESH;
                P->size_full_next = 1;                // F5 : toutes les tailles de dossiers aussi
                thumbs_invalidate_dir(P->dir);        // F5 force AUSSI la re-extraction des
                icons_invalidate_dir(P->dir);         // miniatures + icones par-fichier, et le
                inspector_file_changed(P->dir);       // rechargement de la preview
            }
            break;
        case CMDA_SELECT_ALL: selection_all(P, 1); break;
        case CMDA_SELECT_INVERT: selection_invert(P); g_dirty = 1; break;
        case CMDA_FOLDER_STATS: {   // dossiers selectionnes (sinon celui du focus), meme calcul coupe
            if (P->search_mode || pane_list(P) != &P->files) break;
            int any = 0;
            for (int i = 0; i < P->files.count; i++)
                if (P->files.entries[i].selected && P->files.entries[i].is_dir) { size_demand(P, g_active, i); any = 1; }
            if (!any && !P->disp_active && P->selected >= 0 && P->selected < pane_fcount(P))
                size_demand(P, g_active, pane_filt(P)[P->selected]);
            g_dirty = 1; ui_wake_in(0.0);
            break;
        }
        case CMDA_NEW_FOLDER:
            if (!P->search_mode && !(P->dir[0] == ':' && P->dir[1] == ':')) g_new_request = 1;
            break;
        case CMDA_RENAME: {
            // UNE SEULE commande : un element se renomme sur sa ligne, plusieurs ouvrent le
            // panneau. C'est ce qui fait de F2 la seule chose a savoir -- une entree de menu
            // separee "renommage multiple" ne serait jamais trouvee par qui ne la cherche pas.
            // Plusieurs elements : chaque ligne prise devient un champ, avec SON nom et son
            // curseur (multi-curseurs, mr_open). On le marque ICI, ou l'on sait combien sont
            // pris.
            g_rename_batch = (pane_sel_count(P, 2) >= 2);
            int ar = pane_action_row(P);
            if (!P->search_mode && ar >= 0) {
                if (P->disp_active) {
                    // Toute profondeur : on passe par le CHEMIN, seule identite valable ici.
                    if (ar < P->disp_count && !P->disp[ar].is_header && P->disp[ar].path)
                        snprintf(g_rename_start_path, sizeof(g_rename_start_path), "%s",
                                 P->disp[ar].path);
                } else if (ar < P->filtered_count) {
                    g_rename_start = P->filtered[ar];
                }
            }
            break;
        }
        case CMDA_UNDO:  undo_apply(g_hwnd); break;
        case CMDA_REDO:  redo_apply(g_hwnd); break;
        case CMDA_THEME_NEXT:
            g_theme_idx = (g_theme_idx + 1) % g_theme_count;
            settings_mark_dirty();
            break;
        case CMDA_WEBUI: web_ui_set(!g_web_ui); break;
        case CMDA_OPEN_OPTIONS:
            g_hampop_open = 0;
            options_open();
            break;
        // Les deux grands panneaux BASCULENT : le raccourci qui les ouvre les referme. Il ne
        // faisait que rouvrir, ce qui laissait Echap et la croix comme seules sorties -- on
        // apprend un geste pour entrer et un autre pour sortir, la ou un seul suffit. Rejouer le
        // raccourci sur un panneau deja ouvert n'avait de toute facon aucun effet utile : ca
        // effacait la requete en cours.
        case CMDA_OPEN_PALETTE:
            g_hampop_open = 0;
            if (g_cmd_open) { g_cmd_open = 0; break; }
            cmdpal_open();
            break;
        case CMDA_GREP_NEXT:
        case CMDA_GREP_PREV:
            // Les resultats de la derniere recherche, un par un, popup ferme. Rien a parcourir :
            // le popup s'ouvre, c'est qu'on voulait chercher.
            if (grepop_step(what == CMDA_GREP_NEXT ? +1 : -1)) break;
            /* fall through */
        case CMDA_SEARCH_SUBFOLDERS:
            // Meme bascule que le bouton du champ de filtre et l'entree "Sous-dossiers" du menu :
            // un seul etat, trois portes. La frappe qui suit va dans le filtre.
            if (!P->is_thispc) { g_search_toggle = g_active; g_dirty = 1; }
            break;
        case CMDA_GREP_OPEN: {
            // Le popup de recherche dans le contenu. Il part du dossier courant -- ou des membres
            // de la collection ouverte -- et emporte la selection du moment comme portee possible.
            // Le champ prend le focus, texte selectionne : on tape, ca cherche.
            if (P->is_thispc) break;
            if (g_grepop_open) { grepop_close(); break; }
            const char **sel = NULL;
            int sn = collect_selected_paths(&sel);
            const char *one[1] = { P->dir };
            const char *const *folders = one; int nf = 1;
            int cid = col_path_id(P->dir);
            if (cid >= 0) {
                int m = col_item_count(cid);
                const char **members = arena_push_array(&g_frame_arena, const char *, m > 0 ? m : 1);
                for (int k = 0; k < m; k++) members[k] = col_item(cid, k);
                folders = members; nf = m;
            }
            grepop_open(P->dir, folders, nf, sel, sn);
            g_filter_editing = 0;
            break; }
        case CMDA_OPEN_GOTO:
            g_hampop_open = 0;
            if (g_goto_open) { g_goto_open = 0; break; }
            gotopop_open();
            break;
        case CMDA_SPLIT_V: g_split_req = SPLIT_V; break;
        case CMDA_SPLIT_H: g_split_req = SPLIT_H; break;
        case CMDA_NAV_BACK:    g_nav_back = 1;    break;
        case CMDA_NAV_FORWARD: g_nav_forward = 1; break;
        case CMDA_NAV_UP:      g_nav_up = 1;      break;
        case CMDA_COMPARE:     fc_compare_open(); break;
        case CMDA_COPY_OTHER:  g_copyother_req = 1; break;   // differe en debut de frame :
        case CMDA_MOVE_OTHER:  g_copyother_req = 2; break;   // (palette = pendant l'emission !)
        // Meme report, et pour une raison plus forte encore : pivoter RECREE la texture de
        // l'apercu. La detruire au milieu d'une emission laisserait les shapes deja emises
        // designer une texture morte.
        case CMDA_ROTATE_CW:   g_rotate_req = +1; break;
        case CMDA_ROTATE_CCW:  g_rotate_req = -1; break;
        // Onglets : en debut de frame (tabs_run_pending), l'arbre des panneaux ne bouge pas
        // pendant une emission.
        case CMDA_TAB_NEW: case CMDA_TAB_CLOSE: case CMDA_TAB_REOPEN: case CMDA_TAB_CLOSEALL:
        case CMDA_TAB_CLOSEOTHERS: case CMDA_TAB_MOVE_LEFT: case CMDA_TAB_MOVE_RIGHT:
        case CMDA_TAB_NEWWINDOW:
            g_tabcmd_req = what;
            break;
        case CMDA_HIDDEN_TOGGLE:  hidden_files_toggle(); break;
        case CMDA_PASTE_SHORTCUT: g_op_request = ACT_PASTE_SHORTCUT; break;
        case CMDA_DUPLICATE:      g_op_request = ACT_DUPLICATE; break;
        case CMDA_SPLIT_MOVE_LEFT:  if (panes_move_divider(-1, 0)) settings_mark_dirty(); break;
        case CMDA_SPLIT_MOVE_RIGHT: if (panes_move_divider(+1, 0)) settings_mark_dirty(); break;
        case CMDA_SPLIT_MOVE_UP:    if (panes_move_divider(0, -1)) settings_mark_dirty(); break;
        case CMDA_SPLIT_MOVE_DOWN:  if (panes_move_divider(0, +1)) settings_mark_dirty(); break;
        case CMDA_PANES_EQUALIZE:   panes_equalize(); settings_mark_dirty(); break;
        case CMDA_FONT_UP:      options_nudge(OPTNUDGE_FONT, +1); break;
        case CMDA_FONT_DOWN:    options_nudge(OPTNUDGE_FONT, -1); break;
        case CMDA_FONT_RESET:   options_nudge(OPTNUDGE_FONT, 0);  break;
        case CMDA_SPACING_UP:   options_nudge(OPTNUDGE_SPACING, +1); break;
        case CMDA_SPACING_DOWN: options_nudge(OPTNUDGE_SPACING, -1); break;
        default:
            if (what >= CMDA_TAB_SELECT1 && what <= CMDA_TAB_SELECT8) g_tabcmd_req = what;
            break;
    }
    g_dirty = 1;
}

// Le device GPU a ete PERDU (veille/hibernation, reset/TDR du driver) : signale par le
// Present. On recree TOUT -- device, swapchain, shaders, textures -- puis on reconstruit
// ce qui FIGE des references GPU : polices (atlas de glyphes), atlas d'icones, UV
// memorisees dans les Places/marque-pages, texture de preview. Sans ca : freeze ou crash
// au reveil (bug de la meme famille).
static int g_sim_gpu_loss = 0;   // argument --simulate-gpu-loss (test seulement)

static void gpu_device_recover(void) {
    LOG("GPU device PERDU -> recreation complete");
    double t0 = now_ms();
    renderer_destroy();
    if (!renderer_create(g_hwnd)) {
        LOG("  recreation ECHOUEE (nouvel essai au prochain rendu)");
        return;
    }
    RECT rc;
    GetClientRect(g_hwnd, &rc);
    renderer_resize(rc.right - rc.left, rc.bottom - rc.top);
    dpi_rebuild_fonts();                        // recree les 2 polices (atlas de glyphes neufs)
    icons_reset_gpu();                          // nouvel atlas d'icones, caches vides
    renderer_set_icon_atlas(icons_atlas_tex());
    places_init();                              // les Places figent leurs UV -> re-extraire
    for (int i = 0; i < g_bm_n; i++)            // idem marque-pages
        if (!g_bm[i].is_thispc)
            icons_get_path(g_bm[i].path, &g_bm[i].u0, &g_bm[i].v0, &g_bm[i].u1, &g_bm[i].v1);
    inspector_gpu_reset();                      // la preview rechargera son fichier
    thumbs_reset_gpu();                         // atlas de miniatures neuf (se re-extraient)
    renderer_set_thumbs(thumbs_atlas_tex());
    g_dirty = 1;
    LOG("  recreation terminee en %.0f ms", now_ms() - t0);
}

// Taille d'AFFICHAGE de l'icone selon le zoom (0..100) : 16 px en Details, croit jusqu'a 64 px.
// Scalee par le DPI : a 150 %, 16 px de design = 24 px physiques = la taille NATIVE des petites
// icones systeme a ce DPI (SM_CXSMICON suit le DPI) -> elles restent nettes 1:1.
static float view_icon_sz(int zoom) { return (16.0f + (float)zoom * 0.48f) * g_dpi_scale; }
// Hauteur d'une ligne selon le zoom : la base compacte (ROW_H) tant que l'icone tient, puis
// icone + marge pour les grandes tailles.
static float view_row_h(int zoom) {
    float ih = view_icon_sz(zoom) + 8.0f * g_dpi_scale;
    return (ih > ROW_H ? ih + 4.0f * g_dpi_scale : ROW_H);   // Details = ROW_H pile (25 px) ; zooms icones gardent +4
}
// Seuil de bascule en mode GRILLE (zoom >= 25 % -> Icones moyennes/grandes/tres grandes).
#define VIEW_GRID_MIN 25
// Taille d'icone en mode grille : ~61 px a 25 %, ~70 px (Moyennes), ~127 px (Grandes, 65 %),
// puis plus vite jusqu'a 256 px (Tres grandes, 100 %) -- la taille de l'Explorateur, la ou l'on
// s'arretait a 185. Au-dela de 192 px physiques, l'atlas des miniatures passe a des cellules de
// 384 px (cf. thumbs_need) : les vignettes restent nettes, ecran a 150 % compris.
static float grid_icon_sz(int zoom) {
    float z = (float)zoom;
    float px = (z <= 65.0f) ? 20.0f + z * 1.65f
                            : 127.25f + (z - 65.0f) * ((256.0f - 127.25f) / 35.0f);
    return px * g_dpi_scale;
}

// (name_ellide -> ui/widgets.c)

// Largeur des `n` premiers octets de `s` dans la police de la grille (cf. utf8_wrap2).
// Meme mesure, police donnee par `ud` (Font *).
static float font_measure_ud(void *ud, const char *s, int n) {
    char tmp[520];
    if (n > (int)sizeof(tmp) - 1) n = (int)sizeof(tmp) - 1;
    memcpy(tmp, s, (size_t)n); tmp[n] = 0;
    return font_text_width((Font *)ud, tmp);
}

static float grid_name_measure(void *ud, const char *s, int n) {
    (void)ud;
    char tmp[520];
    if (n > (int)sizeof(tmp) - 1) n = (int)sizeof(tmp) - 1;
    memcpy(tmp, s, (size_t)n); tmp[n] = 0;
    return font_text_width(&g_font, tmp);
}

// ---- Noms ENTIERS dans les vues a cellules ----
// Un nom s'affiche en entier, quelle que soit sa longueur. En Icones, il passe sur autant de
// lignes qu'il lui faut : coupe a deux lignes, un nom long perdait sa fin, et des fichiers
// voisins aux debuts identiques ("Episode 1 - ...", "Episode 2 - ...") devenaient
// indiscernables. Une RANGEE prend donc la hauteur de son nom le plus long (deux lignes au
// moins : les rangees de noms courts gardent le gabarit habituel). En Colonnes, c'est la
// largeur des colonnes qui suit le nom le plus long.
//
// Mesurer coute cher -- la coupure essaie chaque debut de nom -- et la largeur des cellules
// change a chaque pixel quand on redimensionne. Les mesures sont donc gardees PAR ELEMENT, avec
// ce qui les a produites : le pointeur du nom (il vit dans une arene, un nom qui change change
// de pointeur) et la largeur offerte. Un nom qui tient sur une ligne le dit une fois pour
// toutes, sa largeur suffit a trancher ; seuls les noms plus longs que la cellule se
// remesurent quand elle change.
typedef struct GridRows {
    const float *ry;   // haut de chaque rangee (coordonnees de contenu) ; ry[n] = hauteur totale
    float h;           // hauteur uniforme, quand ry est NULL (compacts, ou memoire refusee)
    int   n;           // nombre de rangees
} GridRows;

typedef struct GridNameCache {
    const FileEntry *entries;     // listing mesure : une autre liste, et tout est a refaire
    int    cap;                   // taille des tableaux par element
    int    ext;                   // g_show_ext a la mesure (il change le texte affiche)
    float  lh;                    // hauteur de ligne de la police a la mesure (DPI, police)
    const char    **name;         // par element : nom mesure
    float          *full_w;       // ...sa largeur sur une seule ligne
    float          *at_w;         // ...la largeur offerte pour laquelle `lines` vaut
    unsigned short *lines;        // ...son nombre de lignes a cette largeur
    float *ry;                    // cf. GridRows.ry
    int    rcap;
} GridNameCache;
static GridNameCache g_gnc[MAX_TABS];

// Nombre de lignes de `s` coupe a `maxw` (memes coupures que le dessin, cf. utf8_wrap2).
static int name_wrap_lines(const char *s, float maxw) {
    int n = 0;
    while (*s && n < 0xFFFF) {
        int nx = 0;
        utf8_wrap2(s, maxw, grid_name_measure, NULL, &nx);
        n++;
        if (nx <= 0 || !s[nx]) break;
        s += nx;
    }
    return n > 0 ? n : 1;
}

// Met a jour les mesures des `gn` elements affiches par `pane`. `wrap_w` > 0 : compte aussi
// leurs lignes a cette largeur. Rend le cache, ou NULL si la memoire manque (l'appelant
// retombe alors sur la disposition d'avant : deux lignes, colonnes fixes).
static GridNameCache *gnc_measure(Pane *pane, int gn, float wrap_w) {
    GridNameCache *c = &g_gnc[pane - g_tabs];
    FileList *fl = pane_list(pane);
    int      *flt = pane_filt(pane);
    float     lh = g_font.line_height;
    if (fl->count > c->cap) {
        // On grandit en GARDANT les mesures : un listing qui arrive par morceaux (parcours en
        // cours) ne remesure que ses nouveaux elements.
        int ncap = fl->count + fl->count / 2 + 64;
        const char    **nn = (const char **)realloc((void *)c->name, (size_t)ncap * sizeof(*nn));
        if (nn) c->name = nn;
        float          *nf = (float *)realloc(c->full_w, (size_t)ncap * sizeof(*nf));
        if (nf) c->full_w = nf;
        float          *na = (float *)realloc(c->at_w, (size_t)ncap * sizeof(*na));
        if (na) c->at_w = na;
        unsigned short *nl = (unsigned short *)realloc(c->lines, (size_t)ncap * sizeof(*nl));
        if (nl) c->lines = nl;
        if (!nn || !nf || !na || !nl) return NULL;
        memset((void *)(c->name + c->cap), 0, (size_t)(ncap - c->cap) * sizeof(*c->name));
        c->cap = ncap;
    }
    if (c->entries != fl->entries || c->ext != g_show_ext || c->lh != lh) {
        if (c->cap > 0) memset((void *)c->name, 0, (size_t)c->cap * sizeof(*c->name));
        c->entries = fl->entries; c->ext = g_show_ext; c->lh = lh;
    }
    for (int di = 0; di < gn; di++) {
        int ei = flt[di];
        if (ei < 0 || ei >= fl->count) continue;
        const FileEntry *e = &fl->entries[ei];
        char dnb[512];
        const char *s = NULL;
        if (c->name[ei] != e->name) {
            s = display_name(e, dnb, (int)sizeof(dnb));
            c->name[ei]   = e->name;
            c->full_w[ei] = font_text_width(&g_font, s);
            c->at_w[ei]   = -1.0f;
        }
        if (wrap_w <= 0.0f || c->at_w[ei] == wrap_w) continue;
        if (c->full_w[ei] <= wrap_w) c->lines[ei] = 1;
        else {
            if (!s) s = display_name(e, dnb, (int)sizeof(dnb));
            c->lines[ei] = (unsigned short)name_wrap_lines(s, wrap_w);
        }
        c->at_w[ei] = wrap_w;
    }
    return c;
}

// Disposition verticale des rangees de la grille. `text_h` > 0 : chaque rangee mesure `base_h`
// plus `text_h` par ligne de nom AU-DELA de la deuxieme (la hauteur de base en compte deux).
// Sans mesures (`c` NULL, ou rangees compactes), rangees uniformes de `base_h`.
static GridRows grid_rows(Pane *pane, GridNameCache *c, int gn, int cols, float base_h, float text_h) {
    GridRows g = { NULL, base_h, cols > 0 ? (gn + cols - 1) / cols : 0 };
    if (!c || text_h <= 0.0f) return g;
    if (g.n + 1 > c->rcap) {
        int ncap = g.n + 1 + 64;
        float *nr = (float *)realloc(c->ry, (size_t)ncap * sizeof(*nr));
        if (!nr) return g;
        c->ry = nr; c->rcap = ncap;
    }
    int *flt = pane_filt(pane);
    float y = 0.0f;
    for (int r = 0; r < g.n; r++) {
        c->ry[r] = y;
        int most = 2;
        for (int k = r * cols; k < (r + 1) * cols && k < gn; k++) {
            int l = c->lines[flt[k]];
            if (l > most) most = l;
        }
        y += base_h + (float)(most - 2) * text_h;
    }
    c->ry[g.n] = y;
    g.ry = c->ry;
    return g;
}

// Haut de la rangee `r` (bornee a [0, n] : r = n donne la hauteur totale).
static float grows_top(const GridRows *g, int r) {
    if (r < 0) r = 0;
    if (r > g->n) r = g->n;
    return g->ry ? g->ry[r] : (float)r * g->h;
}

// Rangee qui contient l'ordonnee `y` (contenu) : -1 avant la premiere, n apres la derniere.
static int grows_at(const GridRows *g, float y) {
    if (y < 0.0f) return -1;
    if (!g->ry) {
        if (g->h <= 0.0f) return g->n;
        float r = floorf(y / g->h);
        return r >= (float)g->n ? g->n : (int)r;
    }
    if (y >= g->ry[g->n]) return g->n;
    int lo = 0, hi = g->n - 1;            // plus grande rangee dont le haut est <= y
    while (lo < hi) {
        int mid = (lo + hi + 1) / 2;
        if (g->ry[mid] <= y) lo = mid; else hi = mid - 1;
    }
    return lo;
}
#define PAD       (8.0f * g_dpi_scale)   // marge interieure du panneau de contenu
// Version web : la carte du contenu d'un panneau (cf. web_card_rect).
#define WEB_CARD_M   (10.0f * g_dpi_scale)   // marge laterale et basse
#define WEB_CARD_TOP (14.0f * g_dpi_scale)   // ecart sous la tete (onglets + barre d'outils)
#define WEB_CARD_R   14.0f                   // arrondi
#define WEB_FOOT_H   (44.0f * g_dpi_scale)   // barre d'etat du bas (compteurs, pastilles) en version web
// Ou commence la liste (ses titres de colonnes) sous le haut du contenu, pour TOUTES les vues. La
// barre d'outils est montee dans la tete du panneau : la liste demarre en haut, au niveau du haut
// de la barre laterale -- de la barre, un geste vers la droite tombe sur les fichiers.
#define PANE_TOP_H   (2.0f * g_dpi_scale)
#define PANE_FOOTER (40.0f * g_dpi_scale) // hauteur reservee en bas du panneau du fond (cluster compteurs/affichage)
#define LIST_BOTTOM_PAD (60.0f * g_dpi_scale)   // zone morte en bas (clic-droit dans le vide, liste pleine)
// Version web : chaque icone de ligne est posee sur une TUILE teintee, qui deborde de l'icone
// de WEB_TILE_PAD de chaque cote. L'icone et le nom se decalent d'autant (rien ne se chevauche).
#define WEB_TILE_PAD (g_web_ui ? 6.0f * g_dpi_scale : 0.0f)
#define ICON_GAP  (6.0f * g_dpi_scale + 2.0f * WEB_TILE_PAD)   // espace entre l'icone et le nom

// Geometrie + virtualisation calculees par pane_build, reutilisees par pane_emit.
// (PaneView/PaneNode sont forward-declares plus haut, pres du modele d'arbre.)
struct PaneView {
    Box   *content;   // panneau (fond), porte le clip
    Box   *header;    // zone barre d'outils (geometrie seule, pas de fond)
    float  tb_x, tb_y, tb_w, tb_h;   // rectangle de la barre d'outils dans la TETE (pose par layout_node)
    float  list_x, inner_w, row_w;
    float  x_name, x_text, x_type, x_date, x_fold, x_file, x_size;
    float  c_type_w, c_date_w, c_fold_w, c_file_w, c_size_w;
    // Disposition pilotee par le modele (g_cols), mode NORMAL uniquement. vcol_* listent TOUTES
    // les colonnes VISIBLES dans l'ordre d'affichage, colonne Nom INCLUSE (elle est deplacable ;
    // sa largeur est FLEXIBLE : l'espace restant). En mode recherche, on garde x_type/x_date/...
    // (colonnes fixes Nom|Emplacement|Modifie|Taille) et ces champs ne servent pas.
    int    vncol;                 // nb de colonnes visibles
    int    vcol_id[COL_COUNT];    // leur ColId, dans l'ordre
    float  vcol_x[COL_COUNT];     // x de chaque (position FINALE : hit-tests et clics)
    float  vcol_w[COL_COUNT];     // largeur de chaque
    float  vcol_dx[COL_COUNT];    // offset d'ANIMATION (dessin seulement) : glisse vers 0
    float  x_cols;                // bord DROIT de la colonne Nom (fin de la zone du nom)
    double vol_total;             // capacite du volume en octets (jauge "Utilisation du volume" ; 0 = inconnue)
    double fold_total;            // somme des tailles du dossier courant (jauge "Utilisation du dossier")
    int    hdrag_j;               // drag de titre en cours : index (visible) de la colonne saisie, -1 sinon
    float  hdrag_x;               // x du titre FLOTTANT (suit la souris, clampe au bloc de droite)
    float  fn_x, fn_w;    // entonnoir de filtre (en-tete "Type") : position X + taille, calcules UNE fois dans pane_build
    float  icon_w;        // taille d'AFFICHAGE de l'icone (pilotee par le zoom)
    float  row_h;         // hauteur d'une ligne (pilotee par le zoom ; par panneau)
    int    is_grid;       // 1 = disposition 2D (cellules), 0 = table (Details)
    int    cell_style;    // 0 = grille (icone haut + nom dessous) ; 1 = compact (icone gauche + nom droite)
    int    grid_cols;     // nb de colonnes
    float  cell_w, cell_h;// dimensions d'une cellule (cell_h : hauteur MINIMALE d'une rangee)
    GridRows grows;       // haut de chaque rangee : en Icones, une rangee suit son nom le plus long
    float  colhead_y, list_y, list_h;
    Box  **rows;          // les Box de lignes visibles (pour y replacer le texte)
    int    first, vis;    // plage de lignes visibles (virtualisation)
    int    active;        // ce panneau a-t-il le focus ?
    int    has_bar;       // la barre de scroll est-elle visible (contenu deborde) ?
    float  bar_x, thumb_y, thumb_h;   // geometrie de la barre (piste = list_y..list_y+list_h)
    float  content_h;     // hauteur du contenu (vues qui bornent elles-memes leur defilement)
    int    is_thispc;     // 1 = vue virtuelle "Ce PC" (liste des lecteurs)
    int    is_treemap;    // 1 = vue TREEMAP des tailles (mosaique proportionnelle)
    int    is_miller;     // 1 = vue en CASCADE (colonnes successives, cf. emit_miller)
    int    anim_P;        // anim depliage : index disp du dossier anime (-1 si aucun) ; lignes di>anim_P sont EN MOUVEMENT
};

#define SBAR_W (14.0f * g_dpi_scale)    // largeur de la barre de scroll
// Marges des COLONNES de la liste, a l'echelle : en pixels bruts, elles restaient de 6 et 8 px
// quand le texte triplait (300 %) -- les colonnes se touchaient ("C:\\Projets" colle a "Fichier").
#define COL_GAP  (6.0f * g_dpi_scale)   // entre le texte d'une cellule et la colonne suivante
#define COL_RPAD (8.0f * g_dpi_scale)   // marge droite d'une valeur alignee a droite (Taille)

// Respiration entre la barre d'en-tete des colonnes et la 1re ligne de la liste : 5 px, assez
// pour detacher l'en-tete sans ouvrir un trou dans la grille. Sert AUSSI a
// ancrer le popup d'options de colonne (il s'aligne sur la 1re ligne) : une seule source, pas de derive.
#define COLHEAD_GAP (5.0f * g_dpi_scale)

// (Chaque colonne visible sauf la PREMIERE porte une barre de separation a sa gauche ; la regle
// vit directement dans les boucles k>=1 du rendu et de colseg_at.)

// Capacite TOTALE (octets) du volume qui porte `dir` ("C:\..."), pour la jauge "Utilisation du
// volume". Cache par lettre de lecteur, rafraichi toutes les ~10 s : GetDiskFreeSpaceExW est un
// appel kernel, pas question de le payer a chaque frame. Chemins non "X:\..." (UNC...) -> 0.
static double volume_total_bytes(const char *dir) {
    if (!dir || !dir[0] || dir[1] != ':') return 0.0;
    char letter = (dir[0] >= 'a' && dir[0] <= 'z') ? (char)(dir[0] - 32) : dir[0];
    static struct { char letter; double total; ULONGLONG tick; } cache[8];
    ULONGLONG now = GetTickCount64();
    int slot = -1;
    for (int i = 0; i < 8; i++) {
        if (cache[i].letter == letter) { slot = i; break; }
        if (slot < 0 && cache[i].letter == 0) slot = i;
    }
    if (slot < 0) slot = 0;   // table pleine : recycle
    if (cache[slot].letter != letter || now - cache[slot].tick > 10000) {
        wchar_t root[4] = { (wchar_t)letter, L':', L'\\', 0 };
        ULARGE_INTEGER total;
        cache[slot].letter = letter;
        cache[slot].total  = GetDiskFreeSpaceExW(root, NULL, &total, NULL) ? (double)total.QuadPart : 0.0;
        cache[slot].tick   = now;
    }
    return cache[slot].total;
}

// Taille / compteurs d'un dossier pas encore connus : "..." si le calcul recursif est EN ATTENTE,
// "--" s'il n'aura pas lieu (reglage coupe, ou support exclu -- le reseau par defaut) : un "..."
// permanent promettait un resultat qui ne viendrait jamais. Un clic sur le "--" des colonnes
// Dossiers | Fichiers demande le calcul de ce dossier seul (size_demand).
static const char *dir_pending_mark(const Pane *pane, const FileEntry *e) {
    return (pane->sizes_off && !e->size_wanted) ? "--" : "...";
}

// "Ajuster au contenu" : largeur en PIXELS du plus large texte rendu dans la colonne `id`.
// Borne a COLFIT_MAX_ROWS : sur un dossier de 200 000 entrees, tout mesurer figerait l'UI pour
// un gain nul (au-dela, les valeurs se repetent). On mesure la MEME chaine que le rendu.
#define COLFIT_MAX_ROWS 4000
static float colfit_content_w(Pane *pane, ColId id) {
    FileList *fl = pane_list(pane);
    int      *flt = pane_filt(pane);
    int n = pane_fcount(pane);
    if (n > COLFIT_MAX_ROWS) n = COLFIT_MAX_ROWS;
    float mx = 0.0f;
    for (int i = 0; i < n; i++) {
        FileEntry *e = &fl->entries[flt[i]];
        char buf[64]; buf[0] = 0;
        if (id == COL_TYPE) {
            files_type_label(e, buf, sizeof(buf));
        } else if (id == COL_DATEMODIFIED) {
            files_format_time(e->mtime, buf, sizeof(buf));
        } else if (id == COL_TOTALITEMS) {
            // Combinee : on retient la plus large des DEUX valeurs (elles partagent la largeur
            // a parts egales, donc c'est la pire des deux qui dimensionne la colonne).
            if (e->is_dir) {
                char b2[32];
                if (!e->size_ready)        snprintf(buf, sizeof(buf), "%s", dir_pending_mark(pane, e));
                else if (e->nfolders == 0) snprintf(buf, sizeof(buf), "--");
                else                       files_format_count(e->nfolders, buf, sizeof(buf));
                if (!e->size_ready)      snprintf(b2, sizeof(b2), "%s", dir_pending_mark(pane, e));
                else if (e->nfiles == 0) snprintf(b2, sizeof(b2), "--");
                else                     files_format_count(e->nfiles, b2, sizeof(b2));
                if (font_text_width(&g_menu_font, b2) > font_text_width(&g_menu_font, buf))
                    snprintf(buf, sizeof(buf), "%s", b2);
            }
        } else if (id == COL_SIZE) {
            if (e->is_dir && !e->size_ready)    snprintf(buf, sizeof(buf), "%s", dir_pending_mark(pane, e));
            else if (e->is_dir && e->size == 0) snprintf(buf, sizeof(buf), "--");
            else                                files_format_size(e->size, buf, sizeof(buf));
        } else if (id == COL_DATECREATED || id == COL_DATEACCESSED) {
            unsigned long long tv = (id == COL_DATECREATED) ? e->ctime : e->atime;
            if (tv) files_format_time(tv, buf, sizeof(buf));
            else    snprintf(buf, sizeof(buf), "--");
        }
        if (buf[0]) { float wv = font_text_width(&g_menu_font, buf); if (wv > mx) mx = wv; }
    }
    return mx;
}

// Mode NORMAL : localise le SEGMENT d'en-tete qui contient l'abscisse mx, parmi les n colonnes
// VISIBLES (ids/xs dans l'ordre d'affichage, colonne Nom INCLUSE -- elle peut etre n'importe ou
// depuis que l'ordre est libre). Bornes du segment k : sa barre gauche (xs[k]-6 ; x_first pour
// la toute premiere colonne, qui n'a pas de barre) -> barre de la suivante (hr pour la derniere).
static int colseg_at(int n, const int *ids, const float *xs,
                     float x_first, float hr, float mx, float *x0, float *x1) {
    if (n <= 0) { if (x0) *x0 = x_first; if (x1) *x1 = hr; return COL_NAME; }
    int k = 0;
    for (int j = 1; j < n; j++) { if (mx >= xs[j] - 6.0f) k = j; else break; }
    if (x0) *x0 = (k == 0) ? x_first : xs[k] - 6.0f;
    if (x1) *x1 = (k + 1 < n) ? xs[k + 1] - 6.0f : hr;
    return ids[k];
}

// =============================== § Tree view (deplacee) =======================
// Pliage/depliage de dossiers en place : extrait dans app/tree.c (voir tree.h).

// Empreinte du texte du filtre applique (FNV-1a).
static unsigned disp_filter_key(const Pane *p) {
    unsigned h = 2166136261u;
    for (const char *s = p->filter; *s; s++) h = (h ^ (unsigned char)*s) * 16777619u;
    return h;
}

// La liste aplatie (Pane.disp) doit-elle etre refaite ? Oui si quelque chose qui la produit a
// change depuis : le listing ou sa liste filtree (pointeur, taille), le filtre, les types
// montres, le regroupement ; ou si un geste de l'utilisateur est passe (g_view_gen) ; ou si
// l'arbre, le tri ou une section ont bouge (disp_stale) ; ou si un focus attend d'y etre pose.
// Tout ce qui ne figure pas ici ne change pas les lignes : survol, defilement, animations --
// c'est-a-dire l'immense majorite des images.
static int disp_needs_rebuild(const Pane *p) {
    return p->disp_stale || p->focus_after[0] ||
           (p->disp_count == 0 && p->files.count > 0) ||
           p->disp_k_gen     != g_view_gen        ||
           p->disp_k_entries != p->files.entries  || p->disp_k_count != p->files.count ||
           p->disp_k_filt    != p->filtered       || p->disp_k_fc    != p->filtered_count ||
           p->disp_k_filter  != disp_filter_key(p) ||
           p->disp_k_tfn     != p->tfilter_shown_n ||
           p->disp_k_group   != p->group_date;
}

static void disp_remember(Pane *p) {
    p->disp_stale     = 0;
    p->disp_k_gen     = g_view_gen;
    p->disp_k_entries = p->files.entries;  p->disp_k_count = p->files.count;
    p->disp_k_filt    = p->filtered;       p->disp_k_fc    = p->filtered_count;
    p->disp_k_filter  = disp_filter_key(p);
    p->disp_k_tfn     = p->tfilter_shown_n;
    p->disp_k_group   = p->group_date;
}

// Construit l'arbre de Box du contenu d'UN panneau dans le rectangle (cx,cy,cw,ch).
// Fait tout le hit-testing (tri, selection, navigation, menu) sur CE panneau, et
// remplit *v avec la geometrie que pane_emit reutilisera. `active` = panneau focus.
// Le clavier (g_page_rows, g_scroll_to_sel) et le renommage ne valent que pour lui.
// =============================== § pane_build =================================
// Case "tout selectionner" de l'en-tete cliquee dans CE panneau : bascule a faire une fois la
// liste affichee reconstruite (cf. pane_build). NULL = rien en attente.
static Pane *g_hdr_selall = NULL;

// Filtre ou recherche qui vient de changer : la PREMIERE correspondance devient la selection,
// pour qu'Entree l'ouvre depuis le champ sans autre geste. Pas un en-tete de section, ni un
// dossier parent montre seulement pour situer un resultat (ligne attenuee du filtre en arbre).
static void presel_first(Pane *pane, int n) {
    // Un autre geste a choisi depuis (fleches, clic, tout selectionner) : il a le dernier mot.
    if (g_sel_gen != pane->presel_gen) { pane->presel_pending = 0; return; }
    int first = -1;
    for (int i = 0; i < n && first < 0; i++) {
        if (pane->disp_active && (pane->disp[i].is_header || pane->disp[i].dim)) continue;
        first = i;
    }
    if (first >= 0) {
        // Verifie A CHAQUE IMAGE, pas une fois : le filtre qui descend dans les sous-dossiers
        // les liste en arriere-plan -- leurs lignes s'inserent au-dessus du choix, et une liste
        // rechargee repart sans marque de selection. Une recherche, elle, remet la selection a
        // zero a chaque vague de resultats.
        FileEntry *fe = pane_disp_entry(pane, first);
        if (pane->selected != first || !fe || !fe->selected) {
            apply_selection(pane, first, 0, 0);   // (remet presel_pending a 0 : on le repose)
            g_scroll_to_sel = 1;
            pane->presel_pending = 1;
            pane->presel_gen = g_sel_gen;
        }
    }
    // Plus de frappe en cours ni de recherche qui court : la liste ne bougera plus d'elle-meme.
    if (!g_filter_editing && !(pane->search_mode && !pane->search_done)) pane->presel_pending = 0;
}

static void pane_build(UiContext *ui, const Theme *th, Pane *pane, PaneNode *leaf, int active,
                       float cx, float cy, float cw, float ch, int w, int h,
                       PaneView *v) {
    // Cliquer dans un panneau non focus demande le focus (applique avant la nav). Pas quand le
    // clic tombe sur un popup pose par-dessus (une carte de choix, une palette) : c'est a lui
    // qu'il s'adresse, et le panneau du dessous changeait de focus sous la carte.
    if (!active && (g_click || g_dblclick || g_rclick) && !fc_hover_blocked() &&
        ((g_mouse_x >= cx && g_mouse_x < cx + cw && g_mouse_y >= cy && g_mouse_y < cy + ch) ||
         (g_mouse_x >= v->tb_x && g_mouse_x < v->tb_x + v->tb_w &&            // sa barre d'outils,
          g_mouse_y >= v->tb_y && g_mouse_y < v->tb_y + v->tb_h)))           // dans la tete
        g_focus_req = leaf;

    // Source d'affichage : listing normal ou resultats de recherche.
    FileList *fl  = pane_list(pane);
    int      *flt = pane_filt(pane);
    pane->disp_active = 0;   // par defaut affichage plat ; le mode Details (plus bas) l'active
    v->content_h = 0.0f;     // arene de frame : rien n'est remis a zero tout seul
    v->is_thispc = 0;        // IMPORTANT : la PaneView vient de l'arene de frame (non remise a zero) ;
                             // sans ca, la valeur 1 d'une frame "Ce PC" persisterait apres navigation.
    v->is_treemap = 0;       // idem (vue treemap)
    v->is_miller  = 0;       // idem (vue en cascade)
    pane->mc_on   = 0;       // remis a 1 par la cascade si elle se dessine
    v->anim_P = -1;          // idem (anim de depliage ; -1 = aucune)
    v->hdrag_j = -1;         // idem (drag de titre de colonne ; les retours anticipes ne le posent pas)

    Box *content = ui_push_at(ui, cx, cy, cw, ch);
    box_color(content, th->panel);
    content->radius = g_web_ui ? WEB_CARD_R : 8;   // version web : une carte
    float inner_w = content->w - 2 * PAD;
    float list_x  = content->x + PAD;

    // Colonnes de droite a largeur PROPORTIONNELLE a inner_w ; la colonne Nom prend
    // tout le reste. Quand le panneau s'agrandit, l'espacement grandit aussi.
    const float ICON_W = view_icon_sz(pane->view_zoom);   // taille d'icone pilotee par le zoom
    const float row_h  = view_row_h(pane->view_zoom);     // hauteur de ligne pilotee par le zoom
    float c_type_w = inner_w * 0.17f;   // un peu plus large : noms de type conviviaux Windows
    float c_date_w = inner_w * 0.15f;
    float c_fold_w = inner_w * 0.085f;
    float c_file_w = inner_w * 0.085f;
    float c_size_w = inner_w * 0.11f;
    float x_name = list_x + 6.0f + WEB_TILE_PAD;   // ou commence l'icone
    float x_text = x_name + ICON_W + ICON_GAP;  // ou commence le TEXTE du nom
    // Le bloc de colonnes de droite s'arrete AVANT la barre de scroll, et la LIGNE avec lui
    // (a row_tail pres : sa carte deborde un peu la derniere colonne, pour ne pas rogner la
    // valeur Taille alignee a droite). Le reste, jusqu'a la barre, est une marge VIDE : une
    // ligne est un element qu'on emporte d'ou qu'on la saisisse, et dans une liste pleine ce
    // vide est le seul endroit d'ou partir pour un rectangle de selection. La colonne Nom
    // (flexible) absorbe le decalage.
    const float row_tail = 8.0f * g_dpi_scale;
    float cols_right_pad = SBAR_W + row_tail + 20.0f * g_dpi_scale;
    float x_type = list_x + inner_w - cols_right_pad - (c_type_w + c_date_w + c_fold_w + c_file_w + c_size_w);
    float x_date = x_type + c_type_w;
    float x_fold = x_date + c_date_w;
    float x_file = x_fold + c_fold_w;
    float x_size = x_file + c_file_w;
    float row_w = inner_w - cols_right_pad + row_tail;

    // --- Disposition des colonnes de DROITE pilotee par le modele (mode NORMAL). Bloc cale a
    // DROITE (avant la barre de scroll) ; chaque colonne visible prend frac*inner_w ; la colonne
    // Nom absorbe le reste. Avec la config par defaut (Type,Modifie,Dossiers,Fichiers,Taille aux
    // memes fractions), on retombe EXACTEMENT sur x_type/x_date/x_fold/x_file/x_size ci-dessus.
    // Demande "Ajuster au contenu" en attente (menu de colonne ou Ctrl+=) : on la traite ICI,
    // avant de calculer la disposition, pour que les nouvelles largeurs prennent effet des cette
    // frame. Une colonne doit tenir son contenu ET son propre titre (+ le chevron de tri).
    // Redimensionnement en cours : applique les fractions AVANT la disposition, pour que la
    // frame courante reflete deja les nouvelles largeurs (la barre suit la souris sans retard).
    // La frontiere sous la souris fixe la largeur totale du groupe mis a l'echelle ; chaque
    // colonne du groupe recoit sa fraction de depart multipliee par le meme facteur.
    if (g_colresize_on && g_colresize_pane == (int)(pane - g_tabs) && !pane->search_mode && inner_w > 1.0f) {
        float rlim = list_x + inner_w - cols_right_pad;
        float bx   = (float)g_mouse_x - g_colresize_grab;
        if (bx < g_colresize_bxmin) bx = g_colresize_bxmin;
        if (bx > g_colresize_bxmax) bx = g_colresize_bxmax;
        float factor = (rlim - bx) / g_colresize_W0;      // groupe DROIT : echelle proportionnelle
        for (int i = 0; i < COL_COUNT; i++)
            if (g_colresize_side[i])
                cols_set_frac((ColId)i, g_colresize_frac0[i] * factor);   // (borne aussi 0.04..0.60)
        if (g_colresize_ln < COL_COUNT)                   // voisine de gauche FIXE : absorbe le delta
            cols_set_frac(g_colresize_ln, g_colresize_lnfrac0 + (bx - g_colresize_bx0) / inner_w);
        // (voisine = Nom : rien a poser, sa largeur derivee absorbe toute seule)
        g_dirty = 1;
    }

    if ((g_colfit_all || g_colfit_req < COL_COUNT) && !pane->search_mode) {
        float tdx = 10.0f * g_dpi_scale;
        for (int i = 0; i < COL_COUNT; i++) {
            if (!g_cols[i].visible || g_cols[i].id == COL_NAME) continue;   // Nom : flexible, pas d'ajustement
            ColId id = g_cols[i].id;
            if (!g_colfit_all && id != g_colfit_req) continue;
            float cwid = colfit_content_w(pane, id);
            float need;
            if (col_is_split(id)) {
                // Combinee : les 2 sous-colonnes se partagent la largeur a parts egales, donc on
                // dimensionne UNE moitie (pire valeur, pire sous-titre) puis on double.
                float hf = font_text_width(&g_font, tr(STR_COL_FOLDERS));
                float hl = font_text_width(&g_font, tr(STR_COL_FILES));
                float hmax = hf > hl ? hf : hl;
                need = 2.0f * ((cwid > hmax ? cwid : hmax) + tdx + 12.0f * g_dpi_scale);
            } else {
                float hwid = font_text_width(&g_font, col_label(id)) + 14.0f * g_dpi_scale;  // titre + chevron
                need = (cwid > hwid ? cwid : hwid) + tdx + 12.0f * g_dpi_scale;
            }
            // Plancher = largeur PAR DEFAUT de la colonne (son Ctrl+= depuis un
            // etat ecrase RESTAURE exactement les largeurs par defaut -- "ajuster" ne
            // retrecit jamais en-dessous). Sans ce plancher, sur un contenu court, toutes les
            // colonnes s'ecrasaient et Nom avalait tout l'espace.
            float defw = col_default_frac(id) * inner_w;
            if (need < defw) need = defw;
            if (inner_w > 1.0f) cols_set_frac(id, need / inner_w);
        }
        g_colfit_all = 0; g_colfit_req = COL_COUNT;
        settings_mark_dirty();
    }

    int   vncol = 0;
    int   vcol_id[COL_COUNT];
    float vcol_x[COL_COUNT], vcol_w[COL_COUNT];
    float x_cols = list_x + inner_w;   // bord droit de la colonne Nom (recalcule apres la disposition)
    // Titre flottant du drag de reordonnancement (pour pane_emit) : index visible + x clampe.
    int   hdrag_j = -1; float hdrag_x = 0.0f;
    int relayout;
    do {
        relayout = 0;
        vncol = 0;
        // TOUTES les colonnes visibles, dans l'ordre du modele, Nom INCLUSE. Les largeurs fixes
        // = frac*inner_w ; Nom (flexible) recoit l'espace RESTANT, ou qu'elle soit -- le dernier
        // bord droit tombe donc toujours juste avant la barre de scroll, comme avant.
        int name_k = -1; float fixed_w = 0.0f;
        // Une COLLECTION a son propre jeu : le CHEMIN juste apres le nom, et pas de compte
        // Dossiers|Fichiers. Ses membres viennent de partout -- la question qu'on se pose devant
        // chaque ligne est "ou vit-il ?", pas "combien contient-il ?". C'est un ajustement du jeu
        // GLOBAL, pas un second modele : l'ordre et les largeurs des autres colonnes restent ceux
        // que l'utilisateur a regles, et Chemin garde la largeur qu'il lui donne ici.
        // La CORBEILLE pose la meme question : ses elements viennent de partout, et le chemin
        // qu'elle montre est celui d'ou ils ont ete retires.
        int in_col = col_path_id(pane->dir) >= 0 || strcmp(pane->dir, BIN_PATH) == 0;
        for (int i = 0; i < COL_COUNT; i++) {
            ColId cid = g_cols[i].id;
            int   vis = g_cols[i].visible;
            if (in_col) {
                if (cid == COL_TOTALITEMS) vis = 0;
                if (cid == COL_PATH)       continue;   // inseree apres Nom, ci-dessous
            }
            if (!vis) continue;
            vcol_id[vncol] = cid;
            vcol_w[vncol]  = g_cols[i].frac * inner_w;
            if (cid == COL_NAME) name_k = vncol;
            else                 fixed_w += vcol_w[vncol];
            vncol++;
            if (in_col && cid == COL_NAME) {
                int pi = cols_index_of(COL_PATH);
                vcol_id[vncol] = COL_PATH;
                vcol_w[vncol]  = (pi >= 0 ? g_cols[pi].frac : col_default_frac(COL_PATH)) * inner_w;
                fixed_w += vcol_w[vncol];
                vncol++;
            }
        }
        if (name_k >= 0) {
            float avail = inner_w - cols_right_pad;
            float nw2   = avail - fixed_w;
            if (nw2 < NAME_MIN_W) {
                // Le nom a atteint son plancher : il ne peut plus tout absorber. Le laisser
                // simplement abandonner poussait les dernieres colonnes AU-DELA du bord droit,
                // ou elles n'etaient pas seulement invisibles mais INATTEIGNABLES -- aucun
                // defilement horizontal n'existe pour aller les chercher. Une colonne activee
                // qui disparait sans laisser de prise est pire qu'une colonne etroite.
                //
                // On comprime donc les largeurs fixes proportionnellement, pour que l'ensemble
                // tienne quelle que soit la largeur. Deux facons d'y arriver : reduire assez le
                // panneau (le plancher est en PIXELS alors que les autres largeurs sont des
                // FRACTIONS -- plus c'est etroit, plus il pese lourd), ou activer beaucoup de
                // colonnes (les douze hors Nom sommant a ~1,6 fois la largeur disponible).
                //
                // Comprimer a l'infini laissait pourtant des LAMELLES : a forte echelle, ou dans un
                // panneau etroit, chaque colonne finissait en trois pixels de texte coupe et un trait
                // d'en-tete. Une colonne qui ne peut plus rien montrer de lisible n'est pas montree :
                // on retire alors la plus a DROITE (l'ordre dit ce qui compte le moins), et on
                // recomprime les autres. Rien ne deborde, et rien n'est perdu pour autant -- le
                // modele n'est pas touche, la colonne revient des que le panneau s'elargit.
                nw2 = (avail < NAME_MIN_W) ? avail : NAME_MIN_W;
                if (nw2 < 0.0f) nw2 = 0.0f;
                const float col_min = 40.0f * g_dpi_scale;   // en dessous, plus rien de lisible
                float k;
                for (;;) {
                    k = (fixed_w > 0.0f) ? (avail - nw2) / fixed_w : 0.0f;
                    if (k < 0.0f) k = 0.0f;
                    if (k > 1.0f) k = 1.0f;
                    int drop = -1;
                    float narrowest = 1e9f;
                    for (int j = 0; j < vncol; j++)
                        if (j != name_k && vcol_w[j] * k < narrowest) narrowest = vcol_w[j] * k;
                    if (narrowest >= col_min) break;
                    for (int j = vncol - 1; j >= 0; j--) if (j != name_k) { drop = j; break; }
                    if (drop < 0) break;
                    fixed_w -= vcol_w[drop];
                    for (int j = drop; j + 1 < vncol; j++) { vcol_id[j] = vcol_id[j + 1]; vcol_w[j] = vcol_w[j + 1]; }
                    vncol--;
                    if (drop < name_k) name_k--;
                }
                for (int j = 0; j < vncol; j++)
                    if (j != name_k) vcol_w[j] *= k;
                nw2 = avail - fixed_w * k;   // la place des colonnes retirees revient au nom
                if (nw2 < 0.0f) nw2 = 0.0f;
            }
            vcol_w[name_k] = nw2;
        }
        float rx = list_x;
        for (int k = 0; k < vncol; k++) { vcol_x[k] = rx; rx += vcol_w[k]; }
        // Drag d'un titre en cours sur CE panneau : regle du MILIEU -- l'echange
        // part quand le bord gauche du titre flottant passe le milieu de la voisine de gauche, ou
        // son bord droit le milieu de la voisine de droite. Apres un echange on RECALCULE la
        // disposition et on reverifie : un grand saut de souris peut traverser plusieurs colonnes.
        if (g_hdrag_on && g_hdrag_pane == (int)(pane - g_tabs) && !pane->search_mode) {
            int j = -1;
            for (int k = 0; k < vncol; k++) if (vcol_id[k] == g_hdrag_col) { j = k; break; }
            if (j < 0) {   // colonne disparue entre-temps (fermee au clic milieu...) : drag annule
                g_hdrag_on = 0; g_hdrag_armed = 0;
            } else {
                float fw2 = vcol_w[j];
                float fx  = (float)g_mouse_x - g_hdrag_grab;
                float rlim = list_x + inner_w - cols_right_pad;
                if (fx < list_x) fx = list_x;   // le titre flottant reste dans la bande d'en-tete
                if (fx + fw2 > rlim) fx = rlim - fw2;
                int idx = cols_index_of((ColId)g_hdrag_col);
                if (j > 0 && fx < vcol_x[j - 1] + vcol_w[j - 1] * 0.5f) {
                    colanim_snapshot((int)(pane - g_tabs));
                    cols_move(idx, -1); settings_mark_dirty(); relayout = 1;
                } else if (j + 1 < vncol && fx + fw2 > vcol_x[j + 1] + vcol_w[j + 1] * 0.5f) {
                    colanim_snapshot((int)(pane - g_tabs));
                    cols_move(idx, +1); settings_mark_dirty(); relayout = 1;
                }
                hdrag_j = j; hdrag_x = fx;
            }
        }
    } while (relayout);

    // Offsets d'ANIMATION demandes pour ce panneau (echange par drag ou "Decaler" du menu) :
    // on reconstruit l'ancienne disposition depuis le snapshot (memes fractions, meme inner_w --
    // un reordonnancement ne change ni la somme des fractions ni x_cols), et chaque colonne qui
    // a change de place recoit off += ancien_x - nouveau_x : elle GLISSE vers sa nouvelle place.
    // += et pas = : si une anim est deja en cours, le depart visuel reste continu.
    if (g_colanim_req == (int)(pane - g_tabs) && !pane->search_mode) {
        float oldx[COL_COUNT];
        for (int i = 0; i < COL_COUNT; i++) oldx[i] = -1.0f;
        // MEME algorithme que la disposition courante : largeurs fixes + Nom flexible, dans
        // l'ancien ordre. (Un reordonnancement ne change pas la largeur du Nom : la somme des
        // fixes est identique -- seules les POSITIONS different.)
        float fixed_o = 0.0f;
        for (int i = 0; i < COL_COUNT; i++)
            if (g_colanim_prev[i].visible && g_colanim_prev[i].id != COL_NAME)
                fixed_o += g_colanim_prev[i].frac * inner_w;
        float name_wo = (inner_w - cols_right_pad) - fixed_o;
        if (name_wo < NAME_MIN_W) name_wo = NAME_MIN_W;
        float rx = list_x;
        for (int i = 0; i < COL_COUNT; i++) {
            if (!g_colanim_prev[i].visible) continue;
            oldx[g_colanim_prev[i].id] = rx;
            rx += (g_colanim_prev[i].id == COL_NAME) ? name_wo : g_colanim_prev[i].frac * inner_w;
        }
        for (int j = 0; j < vncol; j++) {
            int id = vcol_id[j];
            if (g_hdrag_on && id == g_hdrag_col) continue;   // la colonne SAISIE snappe (son titre flotte)
            if (oldx[id] >= 0.0f && oldx[id] != vcol_x[j])
                g_colanim_off[id] += oldx[id] - vcol_x[j];
        }
        g_colanim_req = -1;
        g_dirty = 1;   // il faut re-rendre pour faire avancer l'animation
    }

    // Position REELLE de la colonne Nom (deplacable comme les autres) : l'icone, le texte et le
    // bord droit de la zone nom suivent son emplacement. En mode recherche, la disposition fixe
    // garde le Nom devant (les valeurs calculees plus haut restent bonnes).
    if (!pane->search_mode) {
        for (int k = 0; k < vncol; k++)
            if (vcol_id[k] == COL_NAME) {
                x_name = vcol_x[k] + 6.0f + WEB_TILE_PAD;
                x_text = x_name + ICON_W + ICON_GAP;
                x_cols = vcol_x[k] + vcol_w[k];
                break;
            }
    }

    // Donnees des jauges "Utilisation", calculees SEULEMENT si la colonne est visible :
    // capacite du volume (cache ~10 s) et somme des tailles du dossier courant (O(n) par frame,
    // negligeable : de simples additions).
    double vol_total = 0.0, fold_total = 0.0;
    if (!pane->search_mode) {
        int has_vol = 0, has_fold = 0;
        for (int k = 0; k < vncol; k++) {
            if (vcol_id[k] == COL_VOLUMEUSAGE) has_vol = 1;
            if (vcol_id[k] == COL_FOLDERUSAGE) has_fold = 1;
        }
        if (has_vol) vol_total = volume_total_bytes(pane->dir);
        if (has_fold) {
            int fc2 = pane_fcount(pane);
            for (int i = 0; i < fc2; i++) {
                const FileEntry *fe2 = &fl->entries[flt[i]];
                if (!fe2->is_dir || fe2->size_ready) fold_total += (double)fe2->size;
            }
        }
    }

    // Barre d'outils (navigation + fil d'Ariane), tout en haut du panneau.
    // COMPACTE (~20 px de contenu, collee sous la bande d'onglets).
    // Barre d'outils : dans la TETE du panneau (cf. layout_node), hors du rectangle du contenu --
    // sa decoupe est donc la sienne, pas celle du parent.
    float tbpad = (g_web_ui ? 16.0f : 8.0f) * g_dpi_scale;
    Box *header = ui_push_at(ui, v->tb_x + tbpad, v->tb_y, v->tb_w - 2.0f * tbpad, v->tb_h);
    ui_pop(ui);
    header->clip_x = v->tb_x; header->clip_y = v->tb_y; header->clip_w = v->tb_w; header->clip_h = v->tb_h;

    // ===== VUE VIRTUELLE "Ce PC" : on garde la barre d'outils, le reste = liste des lecteurs =====
    if (pane->is_thispc) {
        v->content = content; v->header = header;
        v->list_x = list_x; v->inner_w = inner_w; v->row_w = inner_w;
        v->is_thispc = 1; v->is_grid = 0; v->active = active; v->rows = NULL; v->vis = 0;
        v->has_bar = 0; v->list_y = content->y + PANE_TOP_H;
        v->list_h = (content->y + content->h) - v->list_y;

        // Cette vue sort AVANT le bornage commun (plus bas), mais son emission applique quand
        // meme `- scroll_y`. Sans le calcul qui suit, la molette faisait donc glisser les
        // lecteurs indefiniment, jusqu'a les sortir de l'ecran sans retour possible -- alors
        // qu'une liste de fichiers, elle, se bornait normalement.
        {
            int nplaces; const Place *pls = places_list(&nplaces);
            int ndrv = 0;
            for (int i = 0; i < nplaces; i++) if (pls[i].is_drive) ndrv++;
            // Meme decoupage que l'emission : marge haute, titre de section, puis les tuiles.
            float tp_content = 6.0f * g_dpi_scale
                             + g_menu_font.line_height + 10.0f * g_dpi_scale
                             + (float)ndrv * (THISPC_TILE_H + 8.0f * g_dpi_scale);   // chaque tuile + son ecart
            // Barre (style CARTE, comme la barre laterale : posee sur les tuiles, sans piste) :
            // bornes, glisser, clic sur la piste.
            scroll_layout(&pane->sv, &SCROLL_CARD, &pane->scroll_y, list_x, v->list_y, inner_w, v->list_h, tp_content);
            scroll_input(&pane->sv, &SCROLL_CARD);
            v->content_h = tp_content;
        }
        if (active) { g_page_rows = 0; g_grid_cols = 0; }
        return;
    }

    // ===== VUE EN CASCADE : barre d'outils conservee, la liste devient des colonnes =====
    // La geometrie ici ; le dessin et les clics dans emit_miller (comme le treemap). La colonne
    // courante defile avec scroll_y, que les fleches, Page et l'auto-revelation font suivre.
    if (pane->miller && miller_supported(pane)) {
        float list_y = content->y + PANE_TOP_H;
        float bottom_reserve = ((content->y + content->h) >= g_panes_bottom - 1.0f) ? PANE_FOOTER : PAD;
        float list_h = (content->y + content->h - bottom_reserve) - list_y;
        if (list_h < 0.0f) list_h = 0.0f;
        float mrow_h = ROW_H, rows_h = list_h - mrow_h;
        if (rows_h < 0.0f) rows_h = 0.0f;
        int gn = pane_fcount(pane);
        if (active) { g_grid_cols = 0; g_page_rows = (int)(rows_h / mrow_h); if (g_page_rows < 1) g_page_rows = 1; }
        if (active && g_scroll_to_sel && pane->selected >= 0) {
            scroll_glide_to(&pane->glide, &pane->scroll_y,
                            ui_scroll_to_reveal(scroll_glide_base(&pane->glide, pane->scroll_y), rows_h, mrow_h, pane->selected),
                            rows_h, g_scroll_to_sel == 2);
            g_scroll_to_sel = 0;
        }
        scroll_glide_step(&pane->glide, &pane->scroll_y, (float)gn * mrow_h, rows_h);
        pane->scroll_y = ui_clamp_scroll(pane->scroll_y, (float)gn * mrow_h, rows_h);
        pane->vis_first = (int)(pane->scroll_y / mrow_h); pane->vis_n = (int)(rows_h / mrow_h) + 2;
        dnd_reg_view(pane, list_x, list_y, inner_w, list_h);
        {   // Les dossiers des AUTRES colonnes : listes ici (le dessin ne touche pas au disque), et
            // le cache ne garde que ceux qu'on montre -- les parents, et le dossier choisi.
            static char mch[33][1024];
            int mn = files_path_chain(pane->dir, mch, 31), nk = mn > 0 ? mn - 1 : 0;
            if (pane->selected >= 0 && pane->selected < gn) {
                const FileEntry *mf = &pane_list(pane)->entries[pane_filt(pane)[pane->selected]];
                if (mc_opens(mf)) { files_path_join(mch[nk], 1024, pane->dir, mf->name); nk++; }
            }
            miller_keep(pane, mch, nk);
            for (int i = 0; i < nk; i++) miller_dir(pane, mch[i]);
        }
        v->content = content; v->header = header;
        v->list_x = list_x; v->inner_w = inner_w; v->row_w = inner_w; v->row_h = mrow_h;
        v->is_miller = 1; v->is_grid = 0; v->active = active; v->rows = NULL; v->vis = 0;
        v->has_bar = 0; v->list_y = list_y; v->list_h = list_h;
        pane->mc_on = 1;
        return;
    }

    // ===== VUE TREEMAP (tailles) : barre d'outils conservee, la liste devient une mosaique =====
    // proportionnelle aux tailles. L'interaction (survol/clics) est geree dans emit_treemap
    // (immediate-mode, comme la sidebar). disp reste inactif -> selection en indices plats.
    if (pane->treemap && !pane->search_mode) {
        v->content = content; v->header = header;
        v->list_x = list_x; v->inner_w = inner_w; v->row_w = inner_w;
        v->is_treemap = 1; v->is_grid = 0; v->active = active; v->rows = NULL; v->vis = 0;
        v->has_bar = 0; v->list_y = content->y + PANE_TOP_H;
        v->list_h = (content->y + content->h - PAD) - v->list_y;
        if (v->list_h < 0.0f) v->list_h = 0.0f;
        if (active) { g_page_rows = 0; g_grid_cols = 0; }
        return;
    }

    // ===== MODES 2D (Liste / Colonnes / Icones) : plus de colonnes de table, des CELLULES =====
    //   Details (0 %)  -> table (plus bas).  Liste (10 %) / Colonnes (20 %) -> cellules compactes
    //   (icone a gauche + nom a droite).      Icones (>= 30 %) -> grille a grandes vignettes.
    int view_pct = VIEWPOP_PCT[viewpop_nearest(pane->view_zoom)];
    if (view_pct != 0) {
        int gn = pane_fcount(pane);
        int   cell_style;                  // 0 = grille (icone haut, nom dessous) ; 1 = compact (icone gauche, nom droite)
        float gicon, cell_h, cell_w;
        int   cols;
        GridNameCache *gnc = NULL;         // mesures des noms (cf. gnc_measure)
        if (view_pct <= 20) {
            cell_style = 1;
            gicon  = (float)icons_size();   // petite icone NATIVE (nette : dessinee 1:1, alignee pixel)
            cell_h = ROW_H;                 // MEME hauteur qu'une ligne Details (zone de survol identique)
            if (view_pct <= 10) cols = 1;                                  // Liste : 1 colonne pleine largeur
            else {
                // Colonnes : plusieurs, assez larges pour le PLUS LONG nom (icone, marges et nom :
                // cf. le dessin compact). Un nom plus long que le panneau lui-meme reste seul a
                // devoir se raccourcir -- il n'a nulle part ou aller sur une ligne.
                float colw = 240.0f * g_dpi_scale;
                gnc = gnc_measure(pane, gn, 0.0f);
                if (gnc) {
                    int *gflt = pane_filt(pane);
                    float widest = 0.0f;
                    for (int k = 0; k < gn; k++) { float fw = gnc->full_w[gflt[k]]; if (fw > widest) widest = fw; }
                    float need = widest + gicon + 28.0f + 4.0f * g_dpi_scale;
                    if (need > colw) colw = need;
                }
                cols = (int)(inner_w / colw); if (cols < 1) cols = 1;
            }
            cell_w = inner_w / (float)cols;
        } else {
            cell_style = 0;
            gicon  = grid_icon_sz(pane->view_zoom);
            if (g_thumbs_on) thumbs_need(gicon);   // l'atlas suit la plus grande vignette affichee
            // Hauteur MINIMALE : deux lignes de nom. Une rangee dont un nom en demande plus
            // grandit d'autant (cf. grid_rows).
            cell_h = 12.0f + gicon + 6.0f + 2.0f * g_font.line_height + 10.0f;
            float min_cw = gicon + 28.0f; if (min_cw < 96.0f) min_cw = 96.0f;
            cols = (int)(inner_w / min_cw); if (cols < 1) cols = 1;
            cell_w = inner_w / (float)cols;
            gnc = gnc_measure(pane, gn, cell_w - 12.0f);   // meme largeur que le dessin du nom
        }
        GridRows gr = grid_rows(pane, gnc, gn, cols, cell_h,
                                cell_style == 0 ? g_font.line_height : 0.0f);

        float list_y = content->y + PANE_TOP_H;             // demarre la ou serait l'en-tete (qu'on n'a pas)
        float bottom_reserve = ((content->y + content->h) >= g_panes_bottom - 1.0f) ? PANE_FOOTER : PAD;
        float list_h = (content->y + content->h - bottom_reserve) - list_y;
        if (list_h < 0.0f) list_h = 0.0f;
        dnd_reg_view(pane, list_x, list_y, inner_w, list_h);   // auto-scroll pendant un drag

        int grows = gr.n;
        float content_h = grows_top(&gr, grows);
        // Page Haut/Bas : autant de rangees qu'en tient la vue, a leur hauteur MOYENNE (elles
        // n'ont pas toutes la meme en Icones).
        float avg_h = grows > 0 ? content_h / (float)grows : cell_h;
        if (avg_h <= 0.0f) avg_h = cell_h;
        if (active) { g_grid_cols = cols; g_page_rows = ((int)(list_h / avg_h)) * cols; }
        if (active && g_scroll_to_sel && pane->selected >= 0) {
            int sr = pane->selected / cols;
            float top = grows_top(&gr, sr), bot = grows_top(&gr, sr + 1);
            float sy = scroll_glide_base(&pane->glide, pane->scroll_y);
            if (top < sy)                 sy = top;            // au-dessus -> remonter
            else if (bot > sy + list_h)   sy = bot - list_h;   // en-dessous -> descendre
            scroll_glide_to(&pane->glide, &pane->scroll_y, sy, list_h, g_scroll_to_sel == 2);
            g_scroll_to_sel = 0;
        }

        // Scroll + barre (meme logique que le mode liste).
        float overscroll = (content_h > list_h - 0.5f) ? LIST_BOTTOM_PAD : 0.0f;
        // Reglage "Defiler au-dela du dernier" : la marge passe a presque un viewport entier,
        // de sorte que la derniere rangee peut remonter jusqu'en haut de la liste.
        if (g_overscroll && content_h > list_h - 0.5f) {
            float deep = list_h - (content_h - grows_top(&gr, grows - 1));
            if (deep > overscroll) overscroll = deep;
        }
        float eff_content_h = content_h + overscroll;
        // Barre COLLEE au bord droit du panneau (bord ecran en plein ecran) ; le decalage est
        // borne ici a chaque frame, quoi qui l'ait pousse (molette, piste, auto-defilement).
        scroll_glide_step(&pane->glide, &pane->scroll_y, eff_content_h, list_h);
        scroll_layout(&pane->sv, &SCROLL_PANE, &pane->scroll_y, list_x, list_y, inner_w + PAD, list_h, eff_content_h);
        scroll_input(&pane->sv, &SCROLL_PANE);   // glisser du curseur, clic sur la piste
        int   has_bar = pane->sv.has_bar;
        int   on_bar  = scroll_bar_at(&pane->sv, &SCROLL_PANE, (float)g_mouse_x, (float)g_mouse_y);
        // Rectangle de selection, version GRILLE. Meme geste, mais l'intersection est en DEUX
        // dimensions : une cellule est prise si le rectangle la touche, pas seulement si sa
        // rangee est traversee. Les indices couverts ne forment donc plus un intervalle -- on
        // repeint cellule par cellule, sur les rangees concernees.
        if (g_marq_on && g_marq_pane == (int)(pane - g_tabs)) {
            // Auto-defilement pres des bords (meme horloge et meme cadence que le mode liste).
            if (g_marq_moved && g_mouse_x >= list_x && g_mouse_x < list_x + inner_w) {
                static unsigned long long s_gm_t = 0;   // instant absolu : u64 ms (JAMAIS float)
                unsigned long long now = GetTickCount64();
                float band = 24.0f * g_dpi_scale, d = 0.0f;
                if      ((float)g_mouse_y <  list_y + band && pane->scroll_y > 0.0f) d = -cell_h * 0.25f;
                else if ((float)g_mouse_y >= list_y + list_h - band)                 d =  cell_h * 0.25f;
                if (d != 0.0f) {
                    if (now - s_gm_t >= 16) { pane->scroll_y += d; s_gm_t = now; }
                    g_dirty = 1;
                }
                pane->scroll_y = ui_clamp_scroll(pane->scroll_y, eff_content_h, list_h);
            }
            g_marq_bx = (float)g_mouse_x - list_x;
            g_marq_by = (float)g_mouse_y - list_y + pane->scroll_y;
            if (!g_marq_moved && (fabsf(g_marq_bx - g_marq_ax) > 3.0f * g_dpi_scale ||
                                  fabsf(g_marq_by - g_marq_ay) > 3.0f * g_dpi_scale)) g_marq_moved = 1;
            if (g_marq_moved && cell_w > 0.0f && cell_h > 0.0f && gn > 0) {
                float xlo = g_marq_ax < g_marq_bx ? g_marq_ax : g_marq_bx;
                float xhi = g_marq_ax < g_marq_bx ? g_marq_bx : g_marq_ax;
                float ylo = g_marq_ay < g_marq_by ? g_marq_ay : g_marq_by;
                float yhi = g_marq_ay < g_marq_by ? g_marq_by : g_marq_ay;
                int gmax = gr.n;                                   // nombre de rangees occupees
                int c0 = (int)floorf(xlo / cell_w), c1 = (int)floorf(xhi / cell_w);
                int r0 = grows_at(&gr, ylo), r1 = grows_at(&gr, yhi);
                if (c0 < 0) c0 = 0;  if (c1 > cols - 1) c1 = cols - 1;
                if (r0 < 0) r0 = 0;  if (r1 > gmax - 1) r1 = gmax - 1;
                int empty = (xhi < 0.0f || yhi < 0.0f || c0 > c1 || r0 > r1);
                if (empty) { c0 = 0; c1 = -1; r0 = 0; r1 = -1; }
                // On repasse sur l'UNION des rangees d'avant et de maintenant : celles qu'on
                // vient de quitter doivent retrouver leur etat, celles qu'on vient d'atteindre
                // le recevoir. Les rangees jamais touchees n'ont pas a etre visitees.
                int u0 = r0, u1 = r1;
                if (g_marq_d0 <= g_marq_d1) {
                    if (u0 > u1) { u0 = g_marq_d0; u1 = g_marq_d1; }
                    else { if (g_marq_d0 < u0) u0 = g_marq_d0; if (g_marq_d1 > u1) u1 = g_marq_d1; }
                }
                if (u0 <= u1) {
                    g_sel_gen++;
                    for (int rr2 = u0; rr2 <= u1; rr2++) {
                        for (int cc = 0; cc < cols; cc++) {
                            int di2 = rr2 * cols + cc;
                            if (di2 < 0 || di2 >= gn) continue;
                            FileEntry *me = pane_disp_entry(pane, di2);
                            if (!me) continue;
                            int inside = (rr2 >= r0 && rr2 <= r1 && cc >= c0 && cc <= c1);
                            int want2  = inside ? 1
                                       : (g_marq_snap && di2 < g_marq_snap_n ? g_marq_snap[di2] : 0);
                            if (me->selected != want2) { me->selected = want2; g_dirty = 1; }
                        }
                    }
                    g_marq_d0 = r0; g_marq_d1 = r1;
                }
            }
        }

        int first_row = grows_at(&gr, pane->scroll_y); if (first_row < 0) first_row = 0;
        int last_row  = grows_at(&gr, pane->scroll_y + list_h);   // (n au-dela : borne par gn)
        int first = first_row * cols;
        int vis = (last_row - first_row + 1) * cols;
        if (first + vis > gn) vis = gn - first; if (vis < 0) vis = 0;
        pane->vis_first = first; pane->vis_n = vis;

        // Hit-test (clic / double-clic / clic droit) sur une cellule.
        int mouse_in = (g_mouse_x >= list_x && g_mouse_x < list_x + inner_w - (has_bar ? SBAR_W : 0.0f) && !on_bar &&
                        g_mouse_y >= list_y && g_mouse_y < list_y + list_h &&
                        !fc_hover_blocked());
        int gclick_on = 0, grclick_on = 0;
        if (mouse_in && (g_click || g_dblclick || g_rclick || g_rpress)) {
            FileList *gfl = pane_list(pane); int *gflt = pane_filt(pane);
            float relx = (float)g_mouse_x - list_x;
            float rely = (float)g_mouse_y - list_y + pane->scroll_y;
            int col = (int)(relx / cell_w), rr = grows_at(&gr, rely);
            int di = rr * cols + col;
            if (col >= 0 && col < cols && di >= 0 && di < gn) {
                int ei = gflt[di];
                if (g_click)  { press_select(pane, di, g_click_ctrl, g_click_shift); gclick_on = 1;
                                g_fdrag_arm = 1; g_fdrag_x0 = g_mouse_x; g_fdrag_y0 = g_mouse_y; }
                if (g_rpress) { if (!gfl->entries[ei].selected) apply_selection(pane, di, 0, 0);   // press droit :
                                g_rdrag_arm = 1; g_rdrag_x0 = g_mouse_x; g_rdrag_y0 = g_mouse_y;   // arme le drag droit
                                g_rpress = 0; }
                if (gesture_opens(gfl->entries[ei].is_dir)) g_nav_into = ei;
                if (g_mclick) { char mp[1024]; entry_abs_path(pane, ei, mp, sizeof(mp));
                                mclick_open_bg(pane, mp, gfl->entries[ei].is_dir); g_mclick = 0; }
                if (g_rclick) { if (!gfl->entries[ei].selected) apply_selection(pane, di, 0, 0);
                                g_menu_tree = 0; entry_abs_path(pane, ei, g_menu_path, sizeof(g_menu_path));
                                menu_open_for_item(ei, w, h); grclick_on = 1; }
            }
        }
        // Touche MENU (grille) : menu contextuel sur la CELLULE selectionnee.
        if (g_appsmenu_req == 1 && active && pane->selected >= 0 && pane->selected < gn) {
            g_appsmenu_req = 0;
            int aei = pane_filt(pane)[pane->selected];
            FileList *afl = pane_list(pane);
            if (!afl->entries[aei].selected) apply_selection(pane, pane->selected, 0, 0);
            g_menu_tree = 0;
            entry_abs_path(pane, aei, g_menu_path, sizeof(g_menu_path));
            menu_open_for_item(aei, w, h);
            int mr = pane->selected / cols;
            float mtop = grows_top(&gr, mr), mh = grows_top(&gr, mr + 1) - mtop;
            menu_place(list_x + (float)(pane->selected % cols) * cell_w + cell_w * 0.5f,
                       list_y - pane->scroll_y + mtop + mh * 0.7f, w, h);
        }
        ui_pop(ui);   // content (pousse en haut de pane_build)
        // Le vide inclut les marges du panneau (cf. le mode liste). Zone distincte de mouse_in :
        // celle-ci decide aussi quelle CELLULE est visee, et un x negatif y tomberait sur la
        // premiere colonne (la division tronque vers zero).
        int mouse_in_void = (g_mouse_x >= content->x && g_mouse_x < list_x + inner_w + PAD && !on_bar &&
                             g_mouse_y >= list_y && g_mouse_y < list_y + list_h && !fc_hover_blocked());
        if (g_click && !gclick_on && mouse_in_void && !g_click_ctrl && !g_click_shift) {
            selection_clear(pane);
            if (pane->selected >= 0) pane->anchor = pane->selected;
        }
        // ...et ce meme press arme le rectangle (photo prise APRES la remise a zero, cf. marq_begin).
        if (g_click && !gclick_on && mouse_in_void && !g_click_shift && !g_dblclick)
            marq_begin(pane, list_x, list_y);
        if (g_rclick && !grclick_on && mouse_in) menu_open_for_bg(w, h);

        v->content = content; v->header = header;
        v->list_x = list_x; v->inner_w = inner_w; v->row_w = inner_w;
        v->icon_w = gicon; v->row_h = cell_h;
        v->is_grid = 1; v->grid_cols = cols; v->cell_w = cell_w; v->cell_h = cell_h; v->grows = gr;
        v->cell_style = cell_style;
        v->colhead_y = list_y; v->list_y = list_y; v->list_h = list_h;
        v->rows = NULL; v->first = first; v->vis = vis; v->active = active;
        // Position finale de la barre, d'apres le decalage tel qu'il sort de la frame.
        scroll_layout(&pane->sv, &SCROLL_PANE, &pane->scroll_y, list_x, list_y, inner_w + PAD, list_h, eff_content_h);
        v->has_bar = pane->sv.has_bar; v->bar_x = pane->sv.bar_x;
        v->thumb_y = pane->sv.thumb_y; v->thumb_h = pane->sv.thumb_h;
        return;
    }

    // Barre d'en-tete des colonnes (cliquable pour trier CE panneau).
    float colhead_y = content->y + PANE_TOP_H;
    if (active) g_colhead_y_active = colhead_y;   // pour l'exemption du clic-en-tete pendant la creation
    // Un overlay ouvert PAR-DESSUS la bande des titres doit avaler le clic. Sans ce test, le
    // champ de saisie de « Aller a » -- qui commence a 80 px du haut, donc pile sur cette bande --
    // laissait passer le clic jusqu'au titre situe derriere : cliquer dans le champ TRIAIT la
    // colonne Nom. Le hit-test etant purement geometrique, il ne pouvait pas le savoir.
    //
    // Pose ICI et pas sur chacun des six usages (survol, tri, clic droit, case a cocher,
    // entonnoir, redimensionnement) : ils derivent tous de colhead_hit, une seule garde les
    // couvre donc tous, et aucun futur usage ne pourra l'oublier.
    //
    // Test GEOMETRIQUE pour les popups ancres (ils peuvent tomber ailleurs que sur l'en-tete),
    // test d'OUVERTURE pour les modaux. Les autres modaux (palette, options, fil d'Ariane) sont
    // deja couverts : pendant leur affichage, g_mouse est envoye hors champ pour tout le reste
    // de l'interface, donc colhead_hit est faux de lui-meme.
    int colhead_hit = (g_mouse_x >= list_x && g_mouse_x < list_x + row_w &&
                       g_mouse_y >= colhead_y && g_mouse_y < colhead_y + ROW_H &&
                       !fc_hover_blocked());

    // Zones des barres de separation, pour le curseur <-> (WM_SETCURSOR) : k>=1, la premiere
    // colonne n'a pas de barre. Enregistrees CHAQUE frame (positions finales).
    if (!pane->search_mode)
        for (int k = 1; k < vncol && g_colbar_n < COLBAR_MAX; k++) {
            g_colbar_x[g_colbar_n]  = vcol_x[k] - 6.0f;
            g_colbar_y0[g_colbar_n] = colhead_y;
            g_colbar_y1[g_colbar_n] = colhead_y + ROW_H;
            g_colbar_n++;
        }

    // Press sur une BARRE (±4px) = debut du redimensionnement. PRIORITAIRE sur le press de
    // titre (tri/drag), d'ou sa place AVANT la chaine de clics -- il consomme g_click/g_dblclick.
    if (colhead_hit && !pane->search_mode && !g_hdrag_on && !g_colresize_on) {
        for (int k = 1; k < vncol; k++) {
            float rbx = vcol_x[k] - 6.0f;
            if (g_mouse_x < rbx - 4.0f || g_mouse_x > rbx + 4.0f) continue;
            if (g_dblclick) {
                // DOUBLE-CLIC sur la barre = "Ajuster la colonne au contenu" (convention de
                // l'Explorateur), pour la colonne a GAUCHE de la barre. Si c'est Nom (flexible,
                // pas de largeur propre a ajuster), on ajuste celle de droite a la place.
                // Reutilise la demande differee du menu : mesure faite en tete de pane_build.
                ColId ftgt = (ColId)vcol_id[k - 1];
                if (ftgt == COL_NAME) ftgt = (ColId)vcol_id[k];
                g_colfit_req = ftgt;
                g_click = 0; g_dblclick = 0;
                g_dirty = 1;
                break;
            }
            if (g_click) {
                float rlim     = list_x + inner_w - cols_right_pad;
                float boundary = vcol_x[k];                 // frontiere saisie (bord gauche de la colonne k)
                // Groupe DROIT = les colonnes FIXES de k a la fin (echelle proportionnelle).
                memset(g_colresize_side, 0, sizeof(g_colresize_side));
                int nR = 0, name_in_r = 0;
                for (int q = k; q < vncol; q++) {
                    if (vcol_id[q] == COL_NAME) { name_in_r = 1; continue; }   // Nom : largeur derivee
                    g_colresize_side[vcol_id[q]] = 1; nR++;
                }
                for (int i = 0; i < COL_COUNT; i++) g_colresize_frac0[g_cols[i].id] = g_cols[i].frac;
                // Voisine de gauche : absorbe le delta. Nom -> automatique (COL_COUNT).
                ColId ln = (ColId)vcol_id[k - 1];
                int   ln_is_name = (ln == COL_NAME);
                float lnfrac0 = ln_is_name ? 0.0f : g_colresize_frac0[ln];
                // Bornes de la frontiere : la voisine de gauche entre son plancher et son plafond
                // (Nom : plancher 120px) ; le groupe droit garde ~4% par colonne (+ 120px si Nom
                // s'y trouve). Au-dela, la barre bute simplement.
                float bxmin, bxmax;
                if (ln_is_name) {
                    bxmin = vcol_x[k - 1] + NAME_MIN_W;
                    bxmax = 1e9f;
                } else {
                    bxmin = boundary - (lnfrac0 - 0.04f) * inner_w;
                    bxmax = boundary + (0.60f - lnfrac0) * inner_w;
                }
                float rmin = rlim - 0.04f * inner_w * (float)(nR > 0 ? nR : 1) - (name_in_r ? NAME_MIN_W : 0.0f);
                if (bxmax > rmin) bxmax = rmin;
                g_colresize_on     = 1;
                g_colresize_pane   = (int)(pane - g_tabs);
                g_colresize_W0     = rlim - boundary;
                if (g_colresize_W0 < 1.0f) g_colresize_W0 = 1.0f;
                g_colresize_ln      = ln_is_name ? COL_COUNT : ln;
                g_colresize_lnfrac0 = lnfrac0;
                g_colresize_bx0     = boundary;
                g_colresize_bxmin   = bxmin;
                g_colresize_bxmax   = bxmax;
                g_colresize_grab    = (float)g_mouse_x - boundary;
                SetCapture(g_hwnd);   // le relachement hors fenetre doit terminer le glissement
                g_click = 0; g_dblclick = 0;
            }
            break;
        }
    }
    // Entonnoir "filtre par type" a droite de l'en-tete Type (mode normal seulement).
    // *** SEUL endroit ou regler la position/taille de l'entonnoir de filtre. ***
    //   Le dessin (dans pane_emit) relit simplement v->fn_x / v->fn_w : rien d'autre a toucher.
    // A L'ECHELLE : en pixels bruts, la place reservee restait de 16 px quand l'icone dessinee en
    // faisait 40 (300 %) -- elle debordait sur le libelle, et sa zone de clic se ratait.
    float fn_w = 16.0f * g_dpi_scale;                                         // taille de l'icone (= aussi la largeur de la zone de clic)
    // Position X : bord DROIT de la colonne Type (modele), donc suit son ordre/largeur. Absent
    // si la colonne Type est masquee. (Avec la config par defaut = x_date - fn_w - 20.)
    float type_vx = -1.0f, type_vw = 0.0f;
    for (int j = 0; j < vncol; j++) if (vcol_id[j] == COL_TYPE) { type_vx = vcol_x[j]; type_vw = vcol_w[j]; break; }
    float fn_x = (type_vx >= 0.0f) ? type_vx + type_vw - fn_w - 20.0f * g_dpi_scale : -10000.0f;
    v->fn_x = fn_x; v->fn_w = fn_w;                                           // memorise pour le dessin (pane_emit)
    int fn_hit = !pane->search_mode && type_vx >= 0.0f && g_mouse_x >= fn_x - 2.0f && g_mouse_x < fn_x + fn_w + 2.0f &&
                 g_mouse_y >= colhead_y && g_mouse_y < colhead_y + ROW_H;
    // Checkbox "tout selectionner / tout deselectionner" a gauche de "Nom" (colonne icone).
    float cb_x = x_name;
    // Zone alignee sur la case DESSINEE (16 px a l'echelle, plus 2 px de marge de chaque
    // cote). Elle etait figee en pixels : a fort DPI la case grandissait mais pas sa zone,
    // et il fallait viser le centre de l'icone pour la faire apparaitre.
    int cb_hit = g_mouse_x >= cb_x - 2.0f * g_dpi_scale && g_mouse_x < cb_x + 18.0f * g_dpi_scale &&
                 g_mouse_y >= colhead_y && g_mouse_y < colhead_y + ROW_H;
    // Clic MILIEU sur un en-tete = fermer cette colonne (le raccourci que le menu annonce).
    // La colonne Nom est verrouillee : on ignore, sinon la vue n'aurait plus aucune colonne.
    // Ne consomme QUE ce qui le concerne : le meme bouton ouvre desormais un dossier dans un
    // onglet d'arriere-plan, et avaler le clic ici prive les lignes de leur geste. Le drapeau est
    // remis a zero en fin de frame, avec les autres boutons.
    if (g_mclick && colhead_hit && !pane->search_mode) {
        int rep = colseg_at(vncol, vcol_id, vcol_x, x_name, list_x + row_w, (float)g_mouse_x, NULL, NULL);
        if (rep != COL_NAME) { cols_toggle((ColId)rep); settings_mark_dirty(); }
        g_mclick = 0;
    }
    // Tri DIFFERE pose par WM_LBUTTONUP : press sur un titre relache SANS drag = simple clic de
    // tri (le press, lui, n'avait fait qu'armer le drag potentiel de reordonnancement).
    if (g_hsort_req >= 0 && g_hsort_pane == (int)(pane - g_tabs) && !pane->search_mode) {
        SortCol col = (SortCol)g_hsort_req;
        g_hsort_req = -1;
        int fcs = pane_fcount(pane);
        int sel_e = (pane->selected >= 0 && pane->selected < fcs) ? flt[pane->selected] : -1;
        pane_sort_by(pane, col, 1);
        pane->selected = -1;
        if (sel_e >= 0)
            for (int i = 0; i < fcs; i++)
                if (flt[i] == sel_e) { pane->selected = i; break; }
        pane->anchor = pane->selected;
    }
    if (colhead_hit && g_rclick && !pane->search_mode) {   // clic DROIT sur un en-tete -> menu de colonne
        // Colonne visee = segment d'en-tete sous le curseur (ColId ; COL_NAME si zone Nom).
        g_colpop_col = colseg_at(vncol, vcol_id, vcol_x, x_name, list_x + row_w, (float)g_mouse_x, NULL, NULL);
        g_colpop_pane = (int)(pane - g_tabs);   // ce panneau dessinera l'en-tete "enfonce"
        g_colpop_open = 1;
        g_colpop_cur  = 0;                      // a l'ouverture : 1er item surligne
        // Ancrage : x = curseur, et haut aligne sur la 1re ligne de la liste (donc SOUS
        // la respiration COLHEAD_GAP) -- le menu descend depuis l'en-tete, il ne part PAS du
        // curseur. g_colpop_ymin borne la remontee si le menu ne tient pas en bas : il ne doit
        // jamais recouvrir la barre de titre ni les onglets.
        g_colpop_x = (float)g_mouse_x;
        g_colpop_y = colhead_y + ROW_H + COLHEAD_GAP;
        g_colpop_ymin = content->y;
        g_rclick = 0;   // consomme : pas de menu de fond derriere
    }
    if (colhead_hit && (g_click || g_dblclick) && cb_hit) {   // g_dblclick : pour le toggle rapide
        // Meme regle que Ctrl+A : toutes les lignes AFFICHEES prenables en masse, sous-dossiers
        // du filtre compris (la case ne voyait que le dossier courant), parents de contexte exclus.
        // Applique PLUS BAS, apres l'aplatissement : ici, en tete de pane_build, disp_active vient
        // d'etre remis a 0 -- le panneau se croit en liste plate et ne voit que le dossier courant.
        g_hdr_selall = pane;
        g_click = 0; g_dblclick = 0;                         // ne pas trier/naviguer derriere
    } else if (colhead_hit && (g_click || g_dblclick) && fn_hit) {
        // 2 clics = 2 actions : le 2e clic d'un double-clic arrive en g_dblclick. Sans ca, il
        // n'OUVRAIT jamais (seul g_click ouvrait) alors que la fermeture-au-clic-dehors, elle,
        // reagit au double-clic -> l'entonnoir se fermait sans pouvoir se rouvrir. Comme le chevron.
        tfpop_open(pane, type_vx >= 0.0f ? type_vx : x_cols, colhead_y + ROW_H + 4.0f); // aligne a la colonne Type
        g_click = 0; g_dblclick = 0;                        // consomme : ne pas trier derriere
    } else if (colhead_hit && g_click) {
        SortCol col = SORT_NAME;
        int do_sort = 1;
        if (pane->search_mode) {
            // En recherche : Nom / Modifie le / Taille sont triables (Emplacement ne l'est pas).
            // Pas de drag de reordonnancement ici (colonnes fixes) : tri IMMEDIAT, comme avant.
            if      (g_mouse_x >= x_size)            col = SORT_SIZE;
            else if (g_mouse_x >= x_size - c_date_w) col = SORT_DATE;   // "Modifie le" adossee a Taille
            else if (g_mouse_x >= x_type)            do_sort = 0;       // bande "Emplacement"
            else                                     col = SORT_NAME;
        }
        else {
            // Mode normal : le press n'agit PLUS tout de suite. Il ARME un drag potentiel de
            // reordonnancement ; le TRI part au relachement s'il n'y a pas eu de drag
            // (WM_LBUTTONUP pose g_hsort_req, traite ci-dessous a la frame suivante).
            do_sort = 0;
            int rep = colseg_at(vncol, vcol_id, vcol_x, x_name, list_x + row_w, (float)g_mouse_x, NULL, NULL);
            int sortable = 1;
            SortCol sc = col_sortcol((ColId)rep, &sortable);
            g_hdrag_armed = 1; g_hdrag_on = 0;
            g_hdrag_can   = 1;                            // TOUTES les colonnes se deplacent, Nom compris
            g_hdrag_col   = rep;
            g_hdrag_pane  = (int)(pane - g_tabs);
            g_hdrag_pressx = (float)g_mouse_x;
            g_hdrag_sort   = sortable ? (int)sc : -1;
            float colx = list_x;                          // accroche : x du press DANS le titre
            for (int k = 0; k < vncol; k++) if (vcol_id[k] == rep) { colx = vcol_x[k]; break; }
            g_hdrag_grab = (float)g_mouse_x - colx;
        }
      if (do_sort) {
        int fcs = pane_fcount(pane);
        int sel_e = (pane->selected >= 0 && pane->selected < fcs) ? flt[pane->selected] : -1;
        pane_sort_by(pane, col, 1);
        pane->selected = -1;
        if (sel_e >= 0)
            for (int i = 0; i < fcs; i++)
                if (flt[i] == sel_e) { pane->selected = i; break; }
        pane->anchor = pane->selected;
      }
    }
    Box *colhead = ui_push_at(ui, list_x, colhead_y, row_w, ROW_H);
    box_color(colhead, th->panel);   // meme fond BLANC que la liste (pas de bande grise)
    ui_pop(ui);

    // Viewport de la liste : sous les deux en-tetes. Le panneau qui touche le BAS de la fenetre
    // reserve un pied (PANE_FOOTER) pour le cluster compteurs/affichage ; les autres non.
    float list_y = colhead_y + ROW_H + COLHEAD_GAP;
    float bottom_reserve = ((content->y + content->h) >= g_panes_bottom - 1.0f) ? PANE_FOOTER : PAD;
    float list_h = (content->y + content->h - bottom_reserve) - list_y;
    if (list_h < 0.0f) list_h = 0.0f;
    dnd_reg_view(pane, list_x, list_y, inner_w, list_h);   // auto-scroll pendant un drag

    // Mode Details (table) : hors recherche, l'affichage passe par la liste aplatie (disp) --
    // arbre (dossiers deplies en place) OU chronologie (sections par date), au choix.
    // (disp_active vient d'etre remis a 0 en tete de pane_build : une liste gardee doit etre
    //  re-declaree active, l'aplatissement le faisait jusqu'ici a chaque image.)
    if (!pane->search_mode && !disp_needs_rebuild(pane)) pane->disp_active = 1;
    else if (!pane->search_mode) {
#ifdef FC_PERF_TRACE
        double _tf0 = now_ms();
        LOG("perf: raison stale=%d foc=%d vide=%d gen=%d ent=%d cnt=%d filt=%d fc=%d flt=%d tfn=%d grp=%d",
            pane->disp_stale, pane->focus_after[0] != 0,
            pane->disp_count == 0 && pane->files.count > 0, pane->disp_k_gen != g_view_gen,
            pane->disp_k_entries != pane->files.entries, pane->disp_k_count != pane->files.count,
            pane->disp_k_filt != pane->filtered, pane->disp_k_fc != pane->filtered_count,
            pane->disp_k_filter != disp_filter_key(pane), pane->disp_k_tfn != pane->tfilter_shown_n,
            pane->disp_k_group != pane->group_date);
#endif
        if (pane->group_date) group_flatten(pane);
        else                  tree_flatten(pane);
        disp_remember(pane);
#ifdef FC_PERF_TRACE
        // Variante de MESURE seulement (cf. measure.bat) : trop bavard pour le journal ordinaire.
        LOG("perf: aplatissement \"%s\" -- %d lignes en %.1f ms (gen %u)", pane->dir, pane->disp_count,
            now_ms() - _tf0, g_view_gen);
#endif
    }

    int n = pane_disp_count(pane);
    if (active) { g_page_rows = (int)(list_h / row_h); g_grid_cols = 0; }   // pour Page Haut/Bas / nav grille
    if (active && pane->presel_pending) presel_first(pane, n);   // apres l'aplatissement : lignes a jour
    if (g_hdr_selall == pane) {   // case "tout selectionner" cliquee (cf. l'en-tete, plus haut)
        selection_all(pane, selection_all_on(pane) ? 0 : 1);
        g_hdr_selall = NULL;
    }

    if (active && g_scroll_to_sel && pane->selected >= 0) {
        scroll_glide_to(&pane->glide, &pane->scroll_y,
                        ui_scroll_to_reveal(scroll_glide_base(&pane->glide, pane->scroll_y), list_h, row_h, pane->selected),
                        list_h, g_scroll_to_sel == 2);
        g_scroll_to_sel = 0;
    }

    // --- Barre de scroll (geometrie + interaction). Modifie scroll_y AVANT le clamp. ---
    float content_h  = (float)n * row_h;
    // Zone morte en bas : on etend la hauteur scrollable de LIST_BOTTOM_PAD, mais SEULEMENT
    // si le contenu remplit/deborde deja le viewport. Sinon il y a deja de l'espace vide
    // naturel sous la derniere ligne -> ne pas en creer un 2e. list_h est recalcule chaque
    // frame, donc ca suit le redimensionnement de la fenetre automatiquement.
    float overscroll = (content_h > list_h - 0.5f) ? LIST_BOTTOM_PAD : 0.0f;
    // Reglage "Defiler au-dela du dernier" : cf. le mode grille -- marge portee a presque un
    // viewport, la derniere ligne peut donc remonter jusqu'en haut.
    if (g_overscroll && content_h > list_h - 0.5f) {
        float deep = list_h - row_h;
        if (deep > overscroll) overscroll = deep;
    }
    float eff_content_h = content_h + overscroll;
    // Barre COLLEE au bord droit du panneau (bord ecran en plein ecran).
    scroll_glide_step(&pane->glide, &pane->scroll_y, eff_content_h, list_h);
    scroll_layout(&pane->sv, &SCROLL_PANE, &pane->scroll_y, list_x, list_y, inner_w + PAD, list_h, eff_content_h);
    scroll_input(&pane->sv, &SCROLL_PANE);   // glisser du curseur, clic sur la piste (page)
    int on_bar = scroll_bar_at(&pane->sv, &SCROLL_PANE, (float)g_mouse_x, (float)g_mouse_y);

    // Balayage de selection arrive pres d'un bord : la liste defile TOUTE SEULE, sinon le
    // geste buterait sur la derniere ligne visible. Cadence bornee par une horloge et non par
    // la frame : la souris peut rester immobile au bord, alors que le rendu, lui, tourne a la
    // frequence de l'ecran -- sans cette borne la vitesse dependrait du plafond d'images.
    // Le rectangle de selection partage cette mecanique : meme besoin, meme horloge, meme regle.
    if (((g_cbsweep_on && g_cbsweep_pane == (int)(pane - g_tabs)) ||
         (g_marq_on && g_marq_moved && g_marq_pane == (int)(pane - g_tabs))) &&
        g_mouse_x >= list_x && g_mouse_x < list_x + inner_w) {
        static unsigned long long s_sweep_t = 0;   // instant absolu : u64 ms (JAMAIS float)
        unsigned long long now = GetTickCount64();
        float band = 24.0f * g_dpi_scale, d = 0.0f;
        if      ((float)g_mouse_y <  list_y + band && pane->scroll_y > 0.0f) d = -row_h * 0.5f;
        else if ((float)g_mouse_y >= list_y + list_h - band)                 d =  row_h * 0.5f;
        if (d != 0.0f) {
            if (now - s_sweep_t >= 16) { pane->scroll_y += d; s_sweep_t = now; }
            g_dirty = 1;   // garder la boucle eveillee : la souris, elle, ne bouge plus
        }
    }
    pane->scroll_y = ui_clamp_scroll(pane->scroll_y, eff_content_h, list_h);
    int first = 0, vis = 0;
    ui_visible_range(pane->scroll_y, list_h, row_h, n, &first, &vis);
    pane->vis_first = first; pane->vis_n = vis;

    // Rectangle de selection : la bande de lignes qu'il recouvre est (re)peinte ICI, AVANT que
    // les lignes ne soient baties -- les peindre apres afficherait la selection avec une frame
    // de retard sur le pointeur. Le geste ne consulte que la position de la souris : savoir s'il
    // a commence dans le vide est une question de DEMARRAGE, reglee plus bas.
    if (g_marq_on && g_marq_pane == (int)(pane - g_tabs)) {
        g_marq_bx = (float)g_mouse_x - list_x;
        g_marq_by = (float)g_mouse_y - list_y + pane->scroll_y;
        // Seuil : sans lui, un clic parfaitement immobile passerait pour un rectangle de hauteur
        // nulle et selectionnerait la ligne qu'il touche -- alors qu'un clic dans le vide ne doit
        // rien selectionner.
        if (!g_marq_moved && (fabsf(g_marq_bx - g_marq_ax) > 3.0f * g_dpi_scale ||
                              fabsf(g_marq_by - g_marq_ay) > 3.0f * g_dpi_scale)) g_marq_moved = 1;
        if (g_marq_moved && row_h > 0.0f) {
            float lo = g_marq_ay < g_marq_by ? g_marq_ay : g_marq_by;
            float hi = g_marq_ay < g_marq_by ? g_marq_by : g_marq_ay;
            int d0 = 0, d1 = -1;                        // bande vide par defaut
            if (n > 0 && hi >= 0.0f && lo <= (float)n * row_h) {
                d0 = (int)floorf(lo / row_h);
                d1 = (int)floorf(hi / row_h);
                if (d0 < 0) d0 = 0;
                if (d1 > n - 1) d1 = n - 1;
            }
            if (d0 != g_marq_d0 || d1 != g_marq_d1) {
                // On rend l'ANCIENNE bande a son etat d'avant le geste, puis on peint la
                // nouvelle. Repasser sur le recouvrement coute quelques ecritures et evite
                // d'avoir a distinguer les bandes disjointes d'un mouvement rapide.
                if (g_marq_d0 <= g_marq_d1) {
                    if (g_marq_snap) selection_restore(pane, g_marq_d0, g_marq_d1, g_marq_snap, g_marq_snap_n);
                    else             selection_paint(pane, g_marq_d0, g_marq_d1, 0, -1);
                }
                if (d0 <= d1) selection_paint(pane, d0, d1, 1, -1);
                g_marq_d0 = d0; g_marq_d1 = d1;
                g_dirty = 1;
            }
        }
    }

    // Animation de depliage/repliage : localise le dossier anime (aP), la taille de son
    // sous-arbre (aK) et l'offset de revelation (agap = hauteur non encore ouverte).
    int   aP = -1, aK = 0; float agap = 0.0f, apbot = 0.0f;
    if (g_texp_path[0] && g_texp_pane == (int)(pane - g_tabs) && pane->disp_active && !pane->group_date) {
        for (int i = 0; i < n; i++)
            if (pane->disp[i].path && strcmp(pane->disp[i].path, g_texp_path) == 0) { aP = i; break; }
        if (aP >= 0) {
            int pd = pane->disp[aP].depth, j = aP + 1;
            while (j < n && pane->disp[j].depth > pd) j++;   // etendue du sous-arbre
            aK    = j - (aP + 1);
            agap  = (float)aK * row_h * (1.0f - g_texp_t);   // hauteur "pas encore revelee"
            apbot = list_y - pane->scroll_y + (float)(aP + 1) * row_h;   // bas du parent (clip)
        }
    }
    v->anim_P = aP;   // pour l'emit : lignes di>aP = en mouvement (survol supprime le temps de l'anim)

    // Le hit-test des lignes ignore la colonne de la barre de scroll.
    int mouse_in_list = (g_mouse_x >= list_x && g_mouse_x < list_x + inner_w && !on_bar &&
                         g_mouse_y >= list_y && g_mouse_y < list_y + list_h &&
                         !fc_hover_blocked());

    ui_push_at(ui, list_x, list_y, inner_w, list_h);   // conteneur (definit le clip)
    Box **rows = arena_push_array(&g_frame_arena, Box *, vis > 0 ? vis : 1);
    int rclick_on_row = 0;
    int click_on_row  = 0;
    for (int k = 0; k < vis; k++) {
        int di = first + k;
        // Resolution de la ligne : via l'arbre aplati (disp) ou via la liste plate.
        FileEntry *e; int depth = 0, r_is_dir; const char *r_path = NULL;
        if (pane->disp_active) {
            DispRow *dr = &pane->disp[di];
            e = dr->e; depth = dr->depth; r_is_dir = dr->is_dir; r_path = dr->path;
        } else {
            int ei0 = flt[di]; e = &fl->entries[ei0]; r_is_dir = e->is_dir;
        }
        float ry = list_y - pane->scroll_y + di * row_h;
        if (aP >= 0 && di > aP) ry -= agap;   // revelation animee du sous-arbre

        // EN-TETE de section (chronologie) : clic = plier/deplier sa section. Pas de
        // selection/menu/drag -- ce n'est pas un fichier. La Box de ligne est quand meme
        // creee (pane_emit lit v->rows[k] pour toutes les lignes visibles).
        if (pane->disp_active && pane->disp[di].is_header) {
            int hh = mouse_in_list && g_mouse_x < list_x + row_w && g_mouse_y >= ry && g_mouse_y < ry + row_h;
            if (hh && (g_click || g_dblclick)) {
                group_header_toggle(pane, pane->disp[di].depth);
                click_on_row = 1;
                g_click = 0; g_dblclick = 0;
            }
            if (hh && g_rclick) rclick_on_row = 1;   // pas de menu contextuel sur un en-tete
            Box *hrow = ui_push_at(ui, list_x, ry, row_w, row_h);
            rows[k] = hrow;
            ui_pop(ui);
            continue;
        }

        // Zone cliquable du chevron (devant l'icone), uniquement pour les dossiers en mode arbre.
        // Pas dans la corbeille : un dossier supprime n'a plus de contenu a deplier.
        float indent = (float)depth * TREE_INDENT;
        int on_chevron = 0;
        if (pane->disp_active && !pane->group_date && r_is_dir && strcmp(pane->dir, BIN_PATH) != 0) {
            float chx = x_name + indent - WEB_TILE_PAD;   // (version web : devant la tuile de l'icone)
            on_chevron = (g_mouse_x >= chx - 2.0f && g_mouse_x < chx + TREE_CHEV_W);
        }

        int hovered = mouse_in_list && g_mouse_x < list_x + row_w &&
                      g_mouse_y >= ry && g_mouse_y < ry + row_h;

        // Balayage en cours : la bande va de la ligne PRESSEE a celle-ci. On la recalcule en
        // entier plutot que d'ajouter la seule ligne survolee -- c'est ce qui permet de
        // RECULER (les lignes depassees sortent de la bande) et, accessoirement, de ne rien
        // sauter quand la souris va vite et que plusieurs lignes passent entre deux frames.
        // Peu importe la colonne survolee : le geste porte sur la ligne entiere.
        if (g_cbsweep_on && hovered && g_cbsweep_pane == (int)(pane - g_tabs) &&
            di != g_cbsweep_to) {
            int olo = g_cbsweep_from < g_cbsweep_to ? g_cbsweep_from : g_cbsweep_to;
            int ohi = g_cbsweep_from < g_cbsweep_to ? g_cbsweep_to : g_cbsweep_from;
            int nlo = g_cbsweep_from < di ? g_cbsweep_from : di;
            int nhi = g_cbsweep_from < di ? di : g_cbsweep_from;
            // Ce qui SORT de la bande retrouve son etat d'avant le geste. Les deux bandes
            // partagent la ligne pressee, donc la difference est au plus un bout de chaque cote.
            if (g_cbsweep_snap) {
                if (nlo > olo) selection_restore(pane, olo, nlo - 1, g_cbsweep_snap, g_cbsweep_snap_n);
                if (nhi < ohi) selection_restore(pane, nhi + 1, ohi, g_cbsweep_snap, g_cbsweep_snap_n);
            }
            selection_paint(pane, nlo, nhi, g_cbsweep_state, di);
            g_cbsweep_to = di;
            g_dirty = 1;
        }
        if (hovered) {
            // Recherche : clic sur la colonne EMPLACEMENT = quitter la recherche, aller a ce
            // dossier et y SELECTIONNER le fichier (navigation differee via g_locnav_*).
            if (pane->search_mode && (g_click || g_dblclick) &&
                g_mouse_x >= (int)x_type && g_mouse_x < (int)(x_size - c_date_w)) {
                char full[1024];
                entry_abs_path(pane, flt[di], full, sizeof(full));
                char *bs = strrchr(full, '\\');
                if (bs) {
                    snprintf(g_locnav_name, sizeof(g_locnav_name), "%s", e->name);
                    int keep = (int)(bs - full);
                    if (keep == 2 && full[1] == ':') keep = 3;   // racine : garder "C:\"
                    full[keep] = 0;
                    snprintf(g_locnav_dir, sizeof(g_locnav_dir), "%s", full);
                }
                click_on_row = 1;
                g_click = 0; g_dblclick = 0;
            }
            // Case a cocher (zone icone) : bascule ADDITIVE de la selection, equivalent a
            // Ctrl+clic. g_dblclick aussi : 2 clics rapides = 2 bascules.
            // Consomme le clic : pas de navigation/renommage derriere.
            float icx_cb = x_name + (pane->disp_active ? indent + TREE_CHEV_W : 0.0f);
            if ((g_click || g_dblclick) && !on_chevron &&
                g_mouse_x >= icx_cb - 2.0f * g_dpi_scale && g_mouse_x < icx_cb + 18.0f * g_dpi_scale) {
                // La photo se prend AVANT la bascule : c'est l'etat d'avant le geste qu'il
                // faudra rendre aux lignes qu'on quittera.
                if (g_click) {
                    cbsweep_end();   // un geste precedent mal termine ne doit rien laisser
                    int nrows_ = pane_disp_count(pane);
                    if (nrows_ > 0) g_cbsweep_snap = (unsigned char *)malloc((size_t)nrows_);
                    if (g_cbsweep_snap)
                        g_cbsweep_snap_n = selection_snapshot(pane, g_cbsweep_snap, nrows_);
                }
                apply_selection(pane, di, 1, 0);
                click_on_row = 1;
                if (g_click) {
                    // ...et le press ARME un balayage : tant que le bouton reste enfonce, la
                    // bande s'etire de cette ligne jusqu'a celle que survole le pointeur. Le
                    // drag SORTANT n'est donc plus arme ici -- les deux gestes partiraient du
                    // meme bouton au meme pixel, et il faudrait trancher apres coup. Il reste
                    // disponible partout ailleurs sur la ligne (nom, colonnes).
                    g_cbsweep_on    = 1;
                    g_cbsweep_pane  = (int)(pane - g_tabs);
                    g_cbsweep_state = e->selected;
                    g_cbsweep_from  = di;
                    g_cbsweep_to    = di;
                }
                g_click = 0; g_dblclick = 0;
            }
            if (g_click) {
                // TOUTE la ligne est l'element : on l'emporte d'ou qu'on la saisisse. Le
                // rectangle de selection, lui, ne part que du vide (sous la liste, marges).
                if (on_chevron) {                    // clic sur la fleche : plier/deplier (pas de selection)
                    snprintf(g_tree_toggle_path, sizeof(g_tree_toggle_path), "%s", r_path);
                    click_on_row = 1;
                } else {
                    press_select(pane, di, g_click_ctrl, g_click_shift); click_on_row = 1;
                    g_fdrag_arm = 1; g_fdrag_x0 = g_mouse_x; g_fdrag_y0 = g_mouse_y;   // drag sortant possible
                }
            }
            // Reglage "Pointer pour selectionner" : le survol seul selectionne, sans clic.
            // Uniquement sur le panneau ACTIF et hors selection multiple en cours -- sinon
            // promener la souris apres un Ctrl+clic detruirait ce qu'on vient de construire.
            if (g_hover_select && active && !g_click && !g_rclick &&
                pane->selected != di && !g_fdrag_arm && !g_rdrag_arm && !g_cbsweep_on && !g_marq_on) {
                apply_selection(pane, di, 0, 0);
            }
            if (gesture_opens(r_is_dir)) {
                if (on_chevron) {                               // chevron = bouton bascule : le 2e clic
                    snprintf(g_tree_toggle_path, sizeof(g_tree_toggle_path), "%s", r_path);  // re-bascule (referme)
                } else if (pane->disp_active) {                 // dossier -> y ENTRER ; fichier -> ouvrir
                    snprintf(g_tree_open_path, sizeof(g_tree_open_path), "%s", r_path);
                    g_tree_open_is_dir = r_is_dir;
                } else {
                    g_nav_into = flt[di];                       // (recherche) dossier -> entrer ; fichier -> ouvrir
                }
            }
            if (g_mclick) { mclick_open_bg(pane, r_path, r_is_dir); g_mclick = 0; }
            if (g_rclick) {   // menu contextuel sur une entree (marche AUSSI en recherche)
                if (!e->selected) apply_selection(pane, di, 0, 0);
                if (pane->disp_active) {
                    g_menu_tree = 1;
                    snprintf(g_menu_path, sizeof(g_menu_path), "%s", r_path);
                    g_menu_is_dir = r_is_dir;
                    g_menu_rename_idx = (depth == 0) ? (int)(e - pane->files.entries) : -1;
                    menu_open_for_item(g_menu_rename_idx, w, h);
                } else {
                    g_menu_tree = 0;
                    entry_abs_path(pane, flt[di], g_menu_path, sizeof(g_menu_path));
                    g_menu_is_dir = r_is_dir;
                    menu_open_for_item(flt[di], w, h);
                }
                rclick_on_row = 1;
            }
            if (g_rpress) {   // press droit : selectionne + arme un DRAG DROIT (le menu attend le UP)
                if (!e->selected) apply_selection(pane, di, 0, 0);
                g_rdrag_arm = 1; g_rdrag_x0 = g_mouse_x; g_rdrag_y0 = g_mouse_y;
                g_rpress = 0;
            }
        }

        // Touche MENU (VK_APPS) : menu contextuel sur la ligne SELECTIONNEE (differe depuis
        // WM_KEYDOWN ; g_scroll_to_sel a deja amene la ligne a l'ecran a cette frame).
        if (g_appsmenu_req == 1 && active && di == pane->selected) {
            g_appsmenu_req = 0;
            if (!e->selected) apply_selection(pane, di, 0, 0);
            if (pane->disp_active) {
                g_menu_tree = 1;
                snprintf(g_menu_path, sizeof(g_menu_path), "%s", r_path);
                g_menu_is_dir = r_is_dir;
                g_menu_rename_idx = (depth == 0) ? (int)(e - pane->files.entries) : -1;
                menu_open_for_item(g_menu_rename_idx, w, h);
            } else {
                g_menu_tree = 0;
                entry_abs_path(pane, flt[di], g_menu_path, sizeof(g_menu_path));
                g_menu_is_dir = r_is_dir;
                menu_open_for_item(flt[di], w, h);
            }
            menu_place(x_name + 60.0f, ry + row_h, w, h);   // sous la ligne, cote nom
        }

        Box *row = ui_push_at(ui, list_x, ry, row_w, row_h);
        if (aP >= 0 && di > aP && di <= aP + aK) reveal_clip(row, apbot);   // sous-arbre : rogne au bas du parent
        int is_sel = e->selected;
        // Renommage par lot : les lignes en ECHO sont elles aussi en edition -> meme fond neutre.
        int is_renaming_row = active && !pane->search_mode && g_rename_active &&
            ((g_rename_batch && e->selected) ||
             (pane->disp_active ? (g_rename_path[0] && r_path && strcmp(r_path, g_rename_path) == 0)
                                : (flt[di] == g_rename_index)));
        // Renommage : PAS de fond plein sur la ligne (l'ancien accent bleu debordait sous les
        // colonnes, que le champ d'edition -- limite au nom -- ne recouvre pas). La ligne garde
        // le fond panneau ; seul le champ d'edition (cadre + fond clair) marque l'edition en cours.
        // Les autres surlignages (selection/focus/survol) restent des cartes arrondies (pane_emit).
        if (is_renaming_row)                       box_color(row, th->panel);
        (void)is_sel;
        rows[k] = row;
        ui_pop(ui);
    }
    ui_pop(ui);   // list
    ui_pop(ui);   // content

    // Clic gauche dans le vide de la liste (pas sur une ligne) -> deselectionne, MAIS on
    // garde le focus (pane->selected) : la derniere ligne focus affiche un contour bleu
    // (rectangle de focus, facon Explorateur). L'ancre se cale sur ce focus.
    // Le vide compte aussi les MARGES du panneau, a gauche de la liste et a droite quand aucune
    // barre de defilement ne les occupe : un geste commence volontiers au bord, et ces quelques
    // pixels ne servaient a rien d'autre. (Le pied du panneau, lui, reste exclu : il porte des
    // boutons qui ne prennent leur clic qu'au dessin, apres cette construction.)
    int mouse_in_void = (g_mouse_x >= content->x && g_mouse_x < list_x + inner_w + PAD && !on_bar &&
                         g_mouse_y >= list_y && g_mouse_y < list_y + list_h &&
                         !fc_hover_blocked());
    if (g_click && !click_on_row && mouse_in_void && !g_click_ctrl && !g_click_shift) {
        selection_clear(pane);
        if (pane->selected >= 0) pane->anchor = pane->selected;
    }
    // ...et ce meme press ARME le rectangle de selection (photo prise APRES la remise a zero
    // ci-dessus, cf. marq_begin).
    if (g_click && !click_on_row && mouse_in_void && !g_click_shift && !g_dblclick)
        marq_begin(pane, list_x, list_y);
    // Reglage "Double-clic vers le parent" : un double-clic dans le VIDE de la liste remonte
    // d'un niveau. Le simple clic ci-dessus a deja deselectionne -- c'est le comportement voulu,
    // le double-clic ne fait que s'y ajouter.
    if (g_dblclick_parent && g_dblclick && !click_on_row && mouse_in_list && active) g_nav_up = 1;
    // Clic droit dans le vide -> menu de fond (Coller ; + Nouveau hors recherche).
    if (g_rclick && !rclick_on_row && mouse_in_list) menu_open_for_bg(w, h);

    v->content = content; v->header = header;
    v->list_x = list_x; v->inner_w = inner_w; v->row_w = row_w;
    v->x_name = x_name; v->x_text = x_text; v->x_type = x_type;
    v->x_date = x_date; v->x_fold = x_fold; v->x_file = x_file; v->x_size = x_size;
    v->c_type_w = c_type_w; v->c_date_w = c_date_w; v->c_fold_w = c_fold_w;
    v->c_file_w = c_file_w; v->c_size_w = c_size_w;
    v->vncol = vncol; v->x_cols = x_cols;
    v->vol_total = vol_total; v->fold_total = fold_total;
    v->hdrag_j = hdrag_j; v->hdrag_x = hdrag_x;
    for (int i = 0; i < vncol; i++) {
        v->vcol_id[i] = vcol_id[i]; v->vcol_x[i] = vcol_x[i]; v->vcol_w[i] = vcol_w[i];
        v->vcol_dx[i] = g_colanim_off[vcol_id[i]];   // offset d'animation courant (0 si aucune)
    }
    // La colonne Nom glisse comme les autres : son offset s'applique a TOUT ce qui la dessine
    // (icone, texte du nom, checkbox, clip) -- v->x_name/x_text/x_cols pilotent tout ca dans
    // pane_emit. Les hit-tests de pane_build, eux, ont utilise les positions FINALES plus haut.
    if (!pane->search_mode && g_colanim_off[COL_NAME] != 0.0f) {
        float ndx = g_colanim_off[COL_NAME];
        v->x_name += ndx; v->x_text += ndx; v->x_cols += ndx;
    }
    v->icon_w = ICON_W; v->row_h = row_h; v->is_grid = 0;
    v->colhead_y = colhead_y; v->list_y = list_y; v->list_h = list_h;
    v->rows = rows; v->first = first; v->vis = vis;
    v->active = active;

    // Position finale de la barre, d'apres le decalage tel qu'il sort de la frame.
    scroll_layout(&pane->sv, &SCROLL_PANE, &pane->scroll_y, list_x, list_y, inner_w + PAD, list_h, eff_content_h);
    v->has_bar = pane->sv.has_bar; v->bar_x = pane->sv.bar_x;
    v->thumb_y = pane->sv.thumb_y; v->thumb_h = pane->sv.thumb_h;
}

// (push_search_icon / push_tree_icon / push_spinner -> ui/widgets.c)

// =============================== § pane_emit ==================================

// Intersection de deux rectangles de decoupe (x, y, w, h) ; le resultat remplace le premier.
static void clip_isect(float *x, float *y, float *w, float *h, float cx, float cy, float cw, float ch) {
    float x0 = *x > cx ? *x : cx, y0 = *y > cy ? *y : cy;
    float x1 = (*x + *w < cx + cw) ? *x + *w : cx + cw;
    float y1 = (*y + *h < cy + ch) ? *y + *h : cy + ch;
    *x = x0; *y = y0; *w = x1 > x0 ? x1 - x0 : 0.0f; *h = y1 > y0 ? y1 - y0 : 0.0f;
}

// Le panneau. Meme grammaire que les autres : carte, liste, pied de raccourcis.
//
// Quatre traits repris au centre de taches de Files, apres l'avoir lu :
//   - une PASTILLE d'etat coloree par gravite, plutot que la ligne entiere teintee en alerte :
//     plus calme, et lisible quand plusieurs entrees ont echoue ;
//   - un REJET par entree, la ou il n'y avait que "tout effacer" ;
//   - une ligne REPLIEE par defaut, que le chevron deplie sur le chemin et les actions ;
//   - l'action destructive DERRIERE ce depliage, jamais a nu au bord d'une liste qu'on parcourt.
// Le depliage sert les deux derniers d'un seul mecanisme : le detail et les actions arrivent
// ensemble, et il faut un geste de plus pour atteindre "Annuler".
// Menu du clic droit sur une collection de la barre laterale. Les actions passent par les
// demandes differees (ouvrir, supprimer) ou le nommage sur place (renommer).
static void draw_colrm(const Theme *th, int w, int h) {
    if (!g_colrm_open) return;
    if (col_index(g_colrm_id) < 0) { g_colrm_open = 0; return; }
    StrId items[] = { STR_MENU_OPEN, STR_MENU_RENAME, STR_MENU_DELETE };
    int nit = (int)(sizeof(items) / sizeof(items[0]));
    Font *f = &g_menu_font;
    float dpi = g_dpi_scale, lh = f->line_height;
    float irh = UI_H_MENU_ROW * dpi, padv = UI_PAD_MENU_V * dpi;
    // Sous les actions, la COULEUR de l'etiquette : la palette en deux rangees de pastilles.
    const int per_row = COL_PALETTE_N / 2;
    float sw_d = (float)(int)(16.0f * dpi + 0.5f), sw_gap = (float)(int)(8.0f * dpi + 0.5f), sw_pad = 12.0f * dpi;
    float grid_w = (float)per_row * sw_d + (float)(per_row - 1) * sw_gap + 2.0f * sw_pad;
    float grid_h = 2.0f * sw_d + sw_gap + 2.0f * 8.0f * dpi;
    float sep_h = UI_H_MENU_SEP * dpi;
    float pw2 = 0.0f;
    for (int i = 0; i < nit; i++) { float tw2 = font_text_width(f, tr(items[i])); if (tw2 > pw2) pw2 = tw2; }
    pw2 += 36.0f * dpi;
    if (pw2 < grid_w) pw2 = grid_w;
    float ph2 = (float)nit * irh + sep_h + grid_h + 2.0f * padv;
    float px2 = g_colrm_x, py2 = g_colrm_y;
    popup_place(&px2, &py2, pw2, ph2, (float)w, (float)h, -1.0f);
    g_colrm_rx = px2; g_colrm_ry = py2; g_colrm_rw = pw2; g_colrm_rh = ph2;
    push_card(&g_small_arena, th, &CARD_POPUP, px2, py2, pw2, ph2, th->menu_bg, 1.0f, 0, 0, (float)w, (float)h);
    float iy = py2 + padv;
    for (int i = 0; i < nit; i++) {
        int hov = menu_row_hover(px2, pw2, iy, irh);
        Color tc = menu_row(&g_small_arena, th, px2, pw2, iy, irh, hov ? MENU_LIT : 0, 1.0f,
                            px2, py2, pw2, ph2, NULL);
        font_emit_text(&g_small_arena, f, tr(items[i]), menu_label_x(px2, 0), iy + (irh - lh) * 0.5f,
                       COL(tc), px2, py2, pw2, ph2);
        if (hov && g_click) {
            if (i == 0)      g_col_nav_req = g_colrm_id;
            else if (i == 1) colname_begin(g_colrm_id);
            else             g_col_delete_req = g_colrm_id;
            g_colrm_open = 0; g_click = 0; g_dirty = 1;
        }
        iy += irh;
    }
    menu_sep(&g_small_arena, th, px2, pw2, iy, 1.0f, px2, py2, pw2, ph2, NULL);
    iy += sep_h + 8.0f * dpi;
    unsigned cur = col_color(g_colrm_id) & 0xFFFFFFu;
    float gx0 = px2 + (pw2 - (grid_w - 2.0f * sw_pad)) * 0.5f;
    for (int k = 0; k < COL_PALETTE_N; k++) {
        float sx2 = (float)(int)(gx0 + (float)(k % per_row) * (sw_d + sw_gap) + 0.5f);
        float sy2 = (float)(int)(iy + (float)(k / per_row) * (sw_d + sw_gap) + 0.5f);
        float r = sw_d * 0.5f;
        int hov = g_mouse_x >= (int)sx2 - 2 && g_mouse_x < (int)(sx2 + sw_d) + 2 &&
                  g_mouse_y >= (int)sy2 - 2 && g_mouse_y < (int)(sy2 + sw_d) + 2;
        int on = (col_palette[k] & 0xFFFFFFu) == cur;
        // La couleur posee porte un anneau a l'exterieur ; le survol, un anneau plus discret.
        if (on || hov) {
            float o = 3.0f * dpi;
            Color rc = on ? th->text : (Color){ th->text.r, th->text.g, th->text.b, 0.45f };
            push_ring4(&g_small_arena, sx2 - o, sy2 - o, sw_d + 2 * o, sw_d + 2 * o, rc.r, rc.g, rc.b, rc.a,
                       r + o, r + o, r + o, r + o, (on ? 2.0f : 1.0f) * dpi, px2, py2, pw2, ph2);
        }
        push_rect(&g_small_arena, sx2, sy2, sw_d, sw_d, COL(labelcolor_to_color(col_palette[k])), r, px2, py2, pw2, ph2);
        if (hov) {
            g_hover_link = 1;
            if (g_click) {
                col_set_color(g_colrm_id, col_palette[k]);
                settings_mark_dirty();
                g_colrm_open = 0; g_click = 0; g_dirty = 1;
            }
        }
    }
}

static int draw_histpop(const Theme *th, int w, int h) {
    if (!g_histpop_open) return 0;
    int n = undo_history_count();
    int   count = 0;
    float dpi = g_dpi_scale, lh = g_font.line_height;
    float pad = UI_PAD_CARD * dpi, hdrh = 30.0f * dpi, footh = lh + 14.0f * dpi;
    float rowh = lh + 12.0f * dpi;            // repliee : une ligne de texte, rien de plus
    float exth = lh + 10.0f * dpi + 26.0f * dpi;   // chemin + bande d'actions
    int   shown = n < 10 ? n : 10;            // au-dela on ne relit plus, on cherche

    if (g_histpop_exp >= shown) g_histpop_exp = -1;

    g_histpop_w = 520.0f * dpi; if (g_histpop_w > (float)w - 24.0f) g_histpop_w = (float)w - 24.0f;
    g_histpop_h = pad + hdrh + (shown > 0 ? shown * rowh : rowh)
                + (g_histpop_exp >= 0 ? exth : 0.0f) + pad + footh;
    // Aligne a DROITE sur le bouton, et deroule vers le bas : il vit en haut de fenetre.
    g_histpop_x = g_histbtn_x1 - g_histpop_w;
    g_histpop_y = g_histbtn_y1 + 4.0f * dpi;
    popup_place(&g_histpop_x, &g_histpop_y, g_histpop_w, g_histpop_h, (float)w, (float)h, -1.0f);

    float px = g_histpop_x, py = g_histpop_y, pw = g_histpop_w, ph = g_histpop_h;
    count += push_card(&g_frame_arena, th, &CARD_DIALOG, px, py, pw, ph, th->menu_bg, 1.0f,
                       0, 0, (float)w, (float)h);

    Color warn = { 0.85f, 0.45f, 0.20f, 1.0f };
    float y = py + pad;
    count += font_emit_text(&g_frame_arena, &g_font, tr(STR_HIST_TITLE), px + pad + 2.0f * dpi,
                            y + (hdrh - lh) * 0.5f, COL(th->text_faint), px, py, pw, ph);
    {   const char *cl = tr(STR_HIST_CLEAR);
        float cw = font_text_width(&g_font, cl), cx = px + pw - pad - cw;
        int chov = g_mouse_x >= (int)(cx - 6.0f) && g_mouse_x < (int)(px + pw - pad + 6.0f) &&
                   g_mouse_y >= (int)y && g_mouse_y < (int)(y + hdrh);
        if (chov) g_hover_link = 1;
        count += font_emit_text(&g_frame_arena, &g_font, cl, cx, y + (hdrh - lh) * 0.5f,
                                COL(chov ? th->accent : th->text_faint), px, py, pw, ph);
        if (chov && g_click) { g_hist_clear_req = 1; g_histpop_open = 0; g_click = 0; g_dirty = 1; return count; }
    }
    y += hdrh;

    if (n == 0) {
        count += font_emit_text(&g_frame_arena, &g_font, tr(STR_HIST_EMPTY), px + pad + 2.0f * dpi,
                                y + (rowh - lh) * 0.5f, COL(th->text_faint), px, py, pw, ph);
    }

    float ry = y;
    for (int i = 0; i < shown; i++) {
        UndoInfo u;
        if (!undo_history_get(i, &u)) break;
        int exp = (i == g_histpop_exp);
        float rh = rowh + (exp ? exth : 0.0f);
        int hov = g_mouse_x >= (int)(px + 4.0f) && g_mouse_x < (int)(px + pw - 4.0f) &&
                  g_mouse_y >= (int)ry && g_mouse_y < (int)(ry + rowh);
        // PASTILLE d'etat : la gravite tient dans un point, la ligne garde sa couleur de texte.
        // Teindre la phrase entiere en alerte marchait pour une entree ; a trois, le panneau
        // devenait une alarme.
        {   float ds = 7.0f * dpi;
            Color dc = u.failed > 0 ? warn : th->accent;
            count += push_rect(&g_frame_arena, px + pad + 3.0f * dpi, ry + (rowh - ds) * 0.5f, ds, ds,
                               COL(dc), ds * 0.5f, px, py, pw, ph); }

        char ph2[420], wh[48];
        hist_phrase(&u, ph2, sizeof(ph2));
        hist_when(u.when, wh, sizeof(wh));
        float tx = px + pad + 18.0f * dpi;
        float ww = font_text_width(&g_font, wh);
        float chevx = px + pw - pad - 14.0f * dpi;
        count += font_emit_text(&g_frame_arena, &g_font, ph2, tx, ry + (rowh - lh) * 0.5f,
                                COL(th->text), px, ry, chevx - ww - 14.0f * dpi - px, rowh);
        count += font_emit_text(&g_frame_arena, &g_font, wh, chevx - 10.0f * dpi - ww,
                                ry + (rowh - lh) * 0.5f, COL(th->text_faint), px, ry, pw, rowh);
        count += font_emit_icon_sized(&g_frame_arena, &g_font,
                    exp ? ICON_CHEVRON_DOWN : ICON_CHEVRON_RIGHT, chevx, ry, 14.0f * dpi, rowh,
                    10.0f * dpi, COL(hov ? th->text : th->text_faint), px, py, pw, ph);
        if (hov) g_hover_link = 1;
        if (hov && g_click) { g_histpop_exp = exp ? -1 : i; g_click = 0; g_dirty = 1; return count; }

        if (exp) {
            float ey = ry + rowh;
            count += font_emit_text(&g_frame_arena, &g_font, u.dir, tx, ey + 2.0f * dpi,
                                    COL(th->text_faint), px, ey, pw - pad, lh + 6.0f * dpi);
            float bx = tx, by = ey + lh + 8.0f * dpi, bh = 20.0f * dpi;
            // Un bouton par action possible, et AUCUN bouton grise : un bouton grise suggere
            // qu'il pourrait s'activer ailleurs, alors que celui-la ne le peut jamais.
            for (int b = 0; b < 3; b++) {
                const char *lbl = NULL;
                if (b == 0 && u.undoable && undo_available()) lbl = tr(STR_HIST_UNDO);
                if (b == 1 && u.dir[0])                       lbl = tr(STR_HIST_GOTO);
                if (b == 2 && !u.undoable)                    lbl = tr(STR_HIST_DISMISS);
                if (!lbl) continue;
                float bw = font_text_width(&g_font, lbl) + 18.0f * dpi;
                int bhov = g_mouse_x >= (int)bx && g_mouse_x < (int)(bx + bw) &&
                           g_mouse_y >= (int)by && g_mouse_y < (int)(by + bh);
                Color bg = th->accent; bg.a = bhov ? 1.0f : 0.14f;
                count += push_rect(&g_frame_arena, bx, by, bw, bh, COL(bg), 4.0f * dpi, px, py, pw, ph);
                Color bc = bhov ? (Color){ 1, 1, 1, 1 } : th->accent;
                count += font_emit_text(&g_frame_arena, &g_font, lbl, bx + 9.0f * dpi,
                                        by + (bh - lh) * 0.5f, COL(bc), px, py, pw, ph);
                if (bhov) g_hover_link = 1;
                if (bhov && g_click) {
                    if      (b == 0) { g_hist_undo_req = 1; g_histpop_open = 0; }
                    else if (b == 1) { snprintf(g_nav_path, sizeof(g_nav_path), "%s", u.dir);
                                       g_histpop_open = 0; }
                    else             { g_hist_dismiss_req = i + 1; g_histpop_exp = -1; }
                    g_click = 0; g_dirty = 1; return count;
                }
                bx += bw + 6.0f * dpi;
            }
        }
        ry += rh;
    }

    {   float fy = py + ph - footh;
        Color sl = th->text_faint; sl.a = 0.22f;
        count += push_rect(&g_frame_arena, px + 1.0f, fy, pw - 2.0f, 1.0f, COL(sl), 0, px, py, pw, ph);
        count += font_emit_text(&g_frame_arena, &g_font, tr(STR_HIST_FOOT), px + pad + 2.0f * dpi,
                                fy + (footh - lh) * 0.5f, COL(th->text_faint), px, py, pw, ph); }
    return count;
}

// Ruban de MARQUE-PAGE dessine maison, dessine au pixel (pas de glyphe Segoe correct).
// (ccx,ccy) = centre de la cellule. `filled` : PLEIN (encoche courte decoupee dans `bg`) ou
// CONTOUR (cadre + V en 5 segments SDF ; `bg` inutilise). Geometrie 10x12, ancree au pixel entier.
static int draw_bookmark_ribbon(float ccx, float ccy, int filled, Color ink, Color bg,
                                float clx, float cly, float clw, float clh) {
    int count = 0;
    // Decoupes LOCALES (calees sur la cellule ancree, pour laisser respirer l'AA), toujours
    // bornees par celle de l'appelant : sans elle, le ruban de la section "Marque-pages"
    // restait dessine quand la barre laterale etait repliee.
    // Toutes les LONGUEURS suivent l'echelle de l'ecran (k) ; les rapports et l'ancrage au pixel
    // entier, non. A k = 1, on retrouve exactement la geometrie de base.
    const float k = g_dpi_scale;
    float rw2 = 10.0f * k, rh2 = 12.0f * k, t = 0.7f * k, tv = 0.7f * k, vd = 4.5f * k;
    float rx2 = (float)(int)(ccx - rw2 * 0.5f + 0.5f);
    float ry2 = (float)(int)(ccy - rh2 * 0.5f + 0.5f);
    float ncx = rx2 + rw2 * 0.5f, vbot = ry2 + rh2;
    float vx0 = rx2 + 0.5f * k, vy0 = vbot - 1.0f * k;        // centre du trait au coin bas gauche
    float vax = ncx,            vay = vbot - vd + 0.8f * k;   // apex du V : nait en AA doux
    if (filled) {   // PLEIN (grille native) : corps plein + voile d'AA lateral + encoche courte
        float ax = rx2 - 2.0f * k, ay = ry2 - 2.0f * k, aw = rw2 + 4.0f * k, ah = rh2 + 2.0f * k;
        float lx = rx2 - 2.0f * k, ly = ry2, lw = rw2 + 4.0f * k, lh = rh2;
        float nx = rx2, ny = ry2, nw = rw2, nh = rh2;
        clip_isect(&ax, &ay, &aw, &ah, clx, cly, clw, clh);
        clip_isect(&lx, &ly, &lw, &lh, clx, cly, clw, clh);
        clip_isect(&nx, &ny, &nw, &nh, clx, cly, clw, clh);
        count += push_rect4(&g_frame_arena, rx2, ry2, rw2, rh2, COL(ink), 1.5f * k, 1.5f * k, 0.0f, 0.0f,
                            ax, ay, aw, ah);
        count += push_line(&g_frame_arena, rx2 + 0.8f * k, ry2 + 1.5f * k, rx2 + 0.8f * k, vbot - 0.7f * k, 1.2f * k,
                           COL(ink), lx, ly, lw, lh);
        count += push_line(&g_frame_arena, rx2 + rw2 - 0.8f * k, ry2 + 1.5f * k, rx2 + rw2 - 0.8f * k, vbot - 0.7f * k,
                           1.2f * k, COL(ink), lx, ly, lw, lh);
        float nx0 = rx2 + 1.0f * k, ny0 = vbot - 0.2f * k;    // encoche : base ~8px, profondeur ~3px
        float nax = ncx,            nay = vbot - 2.7f * k;
        float sg = 3.2f * k, shv = 0.625f * sg + 0.4f * k, f0 = 0.39f;
        float sx0 = nx0 + (nax - nx0) * f0, sy0 = ny0 + (nay - ny0) * f0 + shv;
        count += push_line(&g_frame_arena, sx0, sy0, nax, nay + shv, sg, COL(bg), nx, ny, nw, nh);
        count += push_line(&g_frame_arena, 2.0f * ncx - sx0, sy0, nax, nay + shv, sg, COL(bg), nx, ny, nw, nh);
    } else {        // CONTOUR : cadre en 3 segments + V en 2 segments (AA doux des deux cotes)
        float cx0 = rx2 - 2.0f * k, cy0 = ry2 - 2.0f * k, cw0 = rw2 + 4.0f * k, ch0 = rh2 + 2.0f * k;
        clip_isect(&cx0, &cy0, &cw0, &ch0, clx, cly, clw, clh);
        float lxc = rx2 + 0.5f * k, rxc = rx2 + rw2 - 0.5f * k, tyc = ry2 + 0.7f * k;
        count += push_line(&g_frame_arena, lxc, tyc, rxc, tyc, t, COL(ink), cx0, cy0, cw0, ch0);
        count += push_line(&g_frame_arena, lxc, tyc, lxc, vbot - 1.0f * k, t, COL(ink), cx0, cy0, cw0, ch0);
        count += push_line(&g_frame_arena, rxc, tyc, rxc, vbot - 1.0f * k, t, COL(ink), cx0, cy0, cw0, ch0);
        count += push_line(&g_frame_arena, vx0, vy0, vax, vay, tv, COL(ink), cx0, cy0, cw0, ch0);
        count += push_line(&g_frame_arena, 2.0f * ncx - vx0, vy0, vax, vay, tv, COL(ink), cx0, cy0, cw0, ch0);
    }
    return count;
}

// ============================= § Treemap (tailles) =============================
// "Ou part la place" : chaque entree du dossier est un rectangle d'aire proportionnelle a
// sa taille (algorithme SQUARIFIED : rangees posees le long du cote court, une case rejoint
// la rangee tant que son pire ratio d'aspect s'ameliore). Dossiers = teinte accent ;
// fichiers = teinte pastel STABLE par extension (hash FNV -> teinte HSV). Les tailles de
// dossiers arrivent en asynchrone : les cases grandissent au fil des resultats.

static Color tm_hsv(float hue, float s, float vv) {
    float c = vv * s, x = c * (1.0f - fabsf(fmodf(hue / 60.0f, 2.0f) - 1.0f)), m2 = vv - c;
    float r = 0, g = 0, b = 0;
    if      (hue <  60.0f) { r = c; g = x; }
    else if (hue < 120.0f) { r = x; g = c; }
    else if (hue < 180.0f) { g = c; b = x; }
    else if (hue < 240.0f) { g = x; b = c; }
    else if (hue < 300.0f) { r = x; b = c; }
    else                   { r = c; b = x; }
    Color out = { r + m2, g + m2, b + m2, 1.0f };
    return out;
}

typedef struct { int di; double area; } TmIt;
static int tm_cmp(const void *a, const void *b) {
    double d = ((const TmIt *)b)->area - ((const TmIt *)a)->area;
    return (d > 0) ? 1 : (d < 0) ? -1 : 0;
}

// Une case : fond teinte + bord, nom/taille si la place le permet, survol/clics.
static int tm_cell(const Theme *th, Pane *pane, int di, float rx, float ry, float rw, float rh,
                   float clx, float cly, float clw, float clh, int w, int h) {
    int count = 0;
    FileList *fl = pane_list(pane);
    int *flt = pane_filt(pane);
    FileEntry *e = &fl->entries[flt[di]];
    int hov = g_mouse_x >= rx && g_mouse_x < rx + rw && g_mouse_y >= ry && g_mouse_y < ry + rh &&
              !fc_hover_blocked();

    Color base;
    if (e->is_dir) {   // dossier : accent adouci (ressort des fichiers pastel)
        base.r = th->accent.r + (1.0f - th->accent.r) * 0.55f;
        base.g = th->accent.g + (1.0f - th->accent.g) * 0.55f;
        base.b = th->accent.b + (1.0f - th->accent.b) * 0.55f;
        base.a = 1.0f;
    } else {
        const char *dot = strrchr(e->name, '.');
        unsigned hh = 2166136261u;
        if (dot) for (const char *p2 = dot + 1; *p2; p2++) hh = (hh ^ (unsigned char)(*p2 | 32)) * 16777619u;
        base = tm_hsv((float)(hh % 360u), 0.20f, 0.94f);
    }
    if (e->selected)  { base = th->accent; base.a = 1.0f; }
    else if (hov)     { base.r *= 0.92f; base.g *= 0.92f; base.b *= 0.92f; }

    Color edge = { base.r * 0.72f, base.g * 0.72f, base.b * 0.72f, 1.0f };
    count += push_rect(&g_frame_arena, rx, ry, rw, rh, COL(edge), 0, clx, cly, clw, clh);
    if (rw > 2.0f && rh > 2.0f)
        count += push_rect(&g_frame_arena, rx + 1.0f, ry + 1.0f, rw - 2.0f, rh - 2.0f,
                           COL(base), 0, clx, cly, clw, clh);

    if (rw > 52.0f && rh > 30.0f) {   // libelles seulement si lisibles
        Color tc = e->selected ? (Color){ 1, 1, 1, 1 } : th->text;
        char nm[256];
        char dnb0[512];
        name_ellide(nm, sizeof(nm), display_name(e, dnb0, (int)sizeof(dnb0)), rw - 12.0f);
        font_emit_text(&g_small_arena, &g_menu_font, nm, rx + 6.0f, ry + 4.0f, COL(tc),
                       rx + 1.0f, ry + 1.0f, rw - 2.0f, rh - 2.0f);
        if (rh > 46.0f && (!e->is_dir || e->size_ready)) {
            char sz[32];
            files_format_size(e->size, sz, sizeof(sz));
            Color dc = e->selected ? (Color){ 1, 1, 1, 0.85f } : th->text_dim;
            font_emit_text(&g_small_arena, &g_menu_font, sz, rx + 6.0f,
                           ry + 6.0f + g_menu_font.line_height, COL(dc),
                           rx + 1.0f, ry + 1.0f, rw - 2.0f, rh - 2.0f);
        }
    }

    if (hov && g_click)    { apply_selection(pane, di, g_click_ctrl, g_click_shift); g_click = 0; }
    if (hov && gesture_opens(fl->entries[flt[di]].is_dir)) { g_nav_into = flt[di]; g_dblclick = 0; }   // dossier -> entrer ; fichier -> ouvrir
    if (hov && g_mclick)   { char mp[1024]; entry_abs_path(pane, flt[di], mp, sizeof(mp));
                             mclick_open_bg(pane, mp, e->is_dir); g_mclick = 0; }
    if (hov && g_rclick)   {
        if (!e->selected) apply_selection(pane, di, 0, 0);
        g_menu_tree = 0;
        entry_abs_path(pane, flt[di], g_menu_path, sizeof(g_menu_path));
        menu_open_for_item(flt[di], w, h);
        g_rclick = 0;
    }
    return count;
}

// =============================== § Etat cloud (badges) ========================================
// Dans un dossier SYNCHRONISE (OneDrive, Dropbox...), chaque element porte sur le coin de son
// icone l'etat de son contenu : nuage bleu = en ligne seulement, coche verte cerclee = sur cet
// appareil, disque vert plein = toujours conserve. Hors d'un tel dossier : rien -- les memes
// attributs n'y veulent rien dire. Ni en recherche, ni dans une archive : ces listes ne
// viennent pas d'un parcours du disque et n'ont pas l'etat.

// Ce dossier est-il dans un dossier synchronise ? Memorise pour le dernier dossier demande :
// on le demande pour chaque ligne, et la reponse ne change qu'avec le dossier.
static int cloud_dir_on(const char *dir) {
    static char last[1024] = "\x01";
    static int  res = 0;
    if (strcmp(dir, last) != 0) {
        snprintf(last, sizeof(last), "%s", dir);
        char zp[1024], zi[1024];
        res = places_cloud_root(dir) >= 0 && !zip_split_path(dir, zp, sizeof(zp), zi, sizeof(zi));
    }
    return res;
}

// La coche du badge, en deux traits : a 10 px, le glyphe de police n'etait plus qu'une ombre.
static int cloud_check(float mx, float my, float bs, Color c, float cx, float cy, float cw, float ch) {
    float u = bs / 14.0f, t = 0.6f * u;
    int n = push_line(&g_frame_arena, mx - 3.4f * u, my + 0.2f * u, mx - 1.0f * u, my + 2.6f * u, t, COL(c), cx, cy, cw, ch);
    n    += push_line(&g_frame_arena, mx - 1.0f * u, my + 2.6f * u, mx + 3.6f * u, my - 2.4f * u, t, COL(c), cx, cy, cw, ch);
    return n;
}

static int emit_cloud_badge(const Theme *th, unsigned char cloud, float ix, float iy, float isz,
                            float cx, float cy, float cw, float ch) {
    float dpi = g_dpi_scale, bs = isz * 0.6f;
    if (bs < 10.0f * dpi) bs = 10.0f * dpi;
    if (bs > 20.0f * dpi) bs = 20.0f * dpi;
    float bx = (float)(int)(ix + isz - bs * 0.75f), by = (float)(int)(iy + isz - bs * 0.75f);
    const Color green = { 0.13f, 0.60f, 0.30f, 1.0f }, blue = { 0.16f, 0.52f, 0.92f, 1.0f };
    const Color white = { 1.0f, 1.0f, 1.0f, 1.0f };
    int n = 0;
    // Un liseré de la couleur du panneau detache le badge de l'icone qu'il chevauche.
    n += push_rect(&g_frame_arena, bx - 1.0f, by - 1.0f, bs + 2.0f, bs + 2.0f, COL(th->panel), (bs + 2.0f) * 0.5f, cx, cy, cw, ch);
    if (cloud & CLOUD_ONLINE) {
        // Disque bleu, petit nuage blanc en formes : le glyphe, a cette taille, se reduisait a un
        // arc a peine visible. Deux bosses sur une base arrondie.
        float mx = bx + bs * 0.5f, my = bs * 0.5f + by, u = bs / 14.0f;
        n += push_rect(&g_frame_arena, bx, by, bs, bs, COL(blue), bs * 0.5f, cx, cy, cw, ch);
        n += push_rect(&g_frame_arena, mx - 4.2f * u, my - 0.2f * u, 8.4f * u, 2.8f * u, COL(white), 1.4f * u, cx, cy, cw, ch);
        n += push_rect(&g_frame_arena, mx - 1.6f * u, my - 3.2f * u, 4.6f * u, 4.6f * u, COL(white), 2.3f * u, cx, cy, cw, ch);
        n += push_rect(&g_frame_arena, mx - 3.8f * u, my - 1.6f * u, 3.2f * u, 3.2f * u, COL(white), 1.6f * u, cx, cy, cw, ch);
    } else if (cloud & CLOUD_PINNED) {
        n += push_rect(&g_frame_arena, bx, by, bs, bs, COL(green), bs * 0.5f, cx, cy, cw, ch);
        n += cloud_check(bx + bs * 0.5f, by + bs * 0.5f, bs, white, cx, cy, cw, ch);
    } else {
        float t = (bs >= 14.0f * dpi) ? 1.5f * dpi : 1.0f * dpi;
        n += push_rect(&g_frame_arena, bx, by, bs, bs, COL(green), bs * 0.5f, cx, cy, cw, ch);
        n += push_rect(&g_frame_arena, bx + t, by + t, bs - 2.0f * t, bs - 2.0f * t, COL(white), bs * 0.5f - t, cx, cy, cw, ch);
        n += cloud_check(bx + bs * 0.5f, by + bs * 0.5f, bs, green, cx, cy, cw, ch);
    }
    return n;
}

// =============================== § Vue en cascade (colonnes successives) ====================
// Le dossier courant est la colonne qui a le clavier. A sa gauche, ses parents, chacun montrant
// en surbrillance le dossier par lequel on est passe ; a sa droite, le contenu du dossier
// choisi -- ou l'apercu du fichier choisi. Choisir dans une autre colonne y deplace la colonne
// courante. La colonne courante EST la liste du panneau : selection, copier, supprimer,
// renommer, glisser marchent sans rien refaire. Les autres viennent du cache miller_dir.

static unsigned mc_key_of(const char *s) {   // FNV-1a, insensible a la casse (chemins Windows)
    unsigned hsh = 2166136261u;
    for (; *s; s++) { unsigned char c = (unsigned char)*s; if (c >= 'A' && c <= 'Z') c += 32; hsh ^= c; hsh *= 16777619u; }
    return hsh;
}

// La colonne d'APERCU : la miniature (ou la grande icone), le nom sur deux lignes, puis le type,
// la taille et la date. Double-clic = ouvrir, comme sur la ligne.
static int miller_preview(const Theme *th, const FileEntry *e, const char *path,
                          float cx, float cw, float Y, float H, float clx, float clw) {
    int count = 0;
    float dpi = g_dpi_scale, bs = cw - 48.0f * dpi;
    if (bs > 128.0f * dpi) bs = 128.0f * dpi;
    if (bs < 32.0f * dpi)  bs = 32.0f * dpi;
    float bx = cx + (cw - bs) * 0.5f, by = Y + 28.0f * dpi;
    float tu0, tv0, tu1, tv1; int thw, thh;
    if (g_thumbs_on) thumbs_need(bs);
    if (g_thumbs_on && thumbs_get(path, e->mtime, &tu0, &tv0, &tu1, &tv1, &thw, &thh)) {
        float sc = bs / (float)(thw > thh ? thw : thh), dw = (float)thw * sc, dh = (float)thh * sc;
        count += push_thumb(&g_frame_arena, bx + (bs - dw) * 0.5f, by + (bs - dh) * 0.5f, dw, dh,
                            tu0, tv0, tu1, tv1, clx, Y, clw, H);
    } else {
        float u0, v0, u1, v1;
        icons_get_file(path, e->name, e->is_dir, 1, &u0, &v0, &u1, &v1);
        count += push_icon(&g_frame_arena, bx, by, bs, u0, v0, u1, v1, clx, Y, clw, H);
    }
    float ty = by + bs + 14.0f * dpi, maxw = cw - 24.0f * dpi, lh = g_font.line_height;
    char dnb[512], l1[512], l2[256];
    const char *full = display_name(e, dnb, (int)sizeof(dnb));
    int nx = 0, cut = utf8_wrap2(full, maxw, grid_name_measure, NULL, &nx);
    if (cut > (int)sizeof(l1) - 1) cut = (int)sizeof(l1) - 1;
    memcpy(l1, full, (size_t)cut); l1[cut] = 0;
    float tw = font_text_width(&g_font, l1);
    count += font_emit_text(&g_frame_arena, &g_font, l1, cx + (cw - tw) * 0.5f, ty, COL(th->text), clx, Y, clw, H);
    if (full[nx]) {
        ty += lh;
        name_ellide(l2, sizeof(l2), full + nx, maxw);
        tw = font_text_width(&g_font, l2);
        count += font_emit_text(&g_frame_arena, &g_font, l2, cx + (cw - tw) * 0.5f, ty, COL(th->text), clx, Y, clw, H);
    }
    char info[3][128];
    files_type_label(e, info[0], sizeof(info[0]));
    files_format_size(e->size, info[1], sizeof(info[1]));
    files_format_time(e->mtime, info[2], sizeof(info[2]));
    ty += lh + 10.0f * dpi;
    for (int k = 0; k < 3; k++) {
        char cl[128];
        text_ellide(&g_menu_font, cl, sizeof(cl), info[k], maxw);
        tw = font_text_width(&g_menu_font, cl);
        count += font_emit_text(&g_frame_arena, &g_menu_font, cl, cx + (cw - tw) * 0.5f, ty, COL(th->text_dim), clx, Y, clw, H);
        ty += g_menu_font.line_height + 4.0f * dpi;
    }
    return count;
}

static void item_card(const Pane *pane, const FileEntry *e, int sizes_live, const char *key,
                      float x, float y);   // (carte de survol d'un element, definie avant emit_grid_view)

static int emit_miller(const Theme *th, Pane *pane, const PaneView *v, int w, int h) {
    int   count = 0;
    float dpi = g_dpi_scale, row_h = v->row_h;
    float X = v->list_x, Y = v->list_y, W = v->inner_w, H = v->list_h;
    if (W < 16.0f || H < 2.0f * row_h) return 0;

    // Largeur des colonnes en cours de glisser (une seule largeur pour toutes).
    if (g_mc_drag) {
        if (g_lbtn_held) {
            int nw = g_mc_drag_w0 + (int)((float)(g_mouse_x - g_mc_drag_x0) / dpi);
            if (nw < 120) nw = 120;
            if (nw > 600) nw = 600;
            if (nw != g_miller_col_w) { g_miller_col_w = nw; g_dirty = 1; }
        }
    }

    static char chain[32][1024];
    int nch = files_path_chain(pane->dir, chain, 31);
    if (nch <= 0) return 0;
    int act = nch - 1;
    FileList *afl = pane_list(pane);
    int *aflt = pane_filt(pane), an = pane_fcount(pane);
    // L'element choisi (le focus) ouvre la colonne de droite : son contenu, ou son apercu.
    const FileEntry *fe = (pane->selected >= 0 && pane->selected < an) ? &afl->entries[aflt[pane->selected]] : NULL;
    char nextp[1024] = "";
    if (fe) files_path_join(nextp, sizeof(nextp), pane->dir, fe->name);
    int ncols = nch + (fe ? 1 : 0);
    // (Les dossiers des autres colonnes ont ete listes par pane_build : ici, le cache seulement.)

    // Les colonnes de droite restent toujours visibles : celles de gauche sortent du cadre.
    float cw = (float)g_miller_col_w * dpi, total = cw * (float)ncols;
    float x0 = X - (total > W ? total - W : 0.0f);
    pane->mc_x0 = x0; pane->mc_cw = cw; pane->mc_ncols = ncols; pane->mc_active = act;
    pane->mc_y0 = Y; pane->mc_y1 = Y + H;
    float ry0 = Y + row_h, rh = H - row_h, lh = g_menu_font.line_height;

    int hov_any = !fc_hover_blocked() && g_mouse_x >= (int)X && g_mouse_x < (int)(X + W) &&
                  g_mouse_y >= (int)Y && g_mouse_y < (int)(Y + H);
    float sel_lum = 0.299f * th->text.r + 0.587f * th->text.g + 0.114f * th->text.b;
    Color sel_t = sel_lum >= 0.5f ? th->text : (Color){ 1.0f, 1.0f, 1.0f, 1.0f };
    Color pathc = theme_hover_fill(th);
    int consumed = 0;

    for (int c = 0; c < ncols; c++) {
        float cx = x0 + (float)c * cw;
        if (cx + cw <= X || cx >= X + W) continue;
        float clx = cx > X ? cx : X, clr = (cx + cw < X + W) ? cx + cw : X + W, clw = clr - clx;
        int is_act = (c == act);

        // Bordure droite : un filet, et une poignee (largeur commune).
        float bxr = cx + cw - 1.0f;
        count += push_rect(&g_frame_arena, bxr, Y, 1.0f, H, COL(th->separator), 0, X, Y, W, H);
        if (g_colbar_n < COLBAR_MAX && bxr <= X + W) {
            g_colbar_x[g_colbar_n] = bxr; g_colbar_y0[g_colbar_n] = Y; g_colbar_y1[g_colbar_n] = Y + H; g_colbar_n++;
        }
        if (hov_any && !consumed && g_click && fabsf((float)g_mouse_x - bxr) <= 4.0f) {
            g_mc_drag = 1; g_mc_drag_x0 = g_mouse_x; g_mc_drag_w0 = g_miller_col_w;
            g_click = 0; g_dblclick = 0; consumed = 1;
            SetCapture(g_hwnd);
        }

        // Ce que montre la colonne.
        const char *cdir, *hl = NULL;
        FileList *fl = NULL; int *idx = NULL, n = 0;
        if (c < act) {
            cdir = chain[c]; hl = mc_base(chain[c + 1]);
            TreeDir *t = miller_dir(pane, cdir);
            if (t) { fl = &t->files; idx = t->sorted; n = t->count; }
        } else if (is_act) {
            cdir = pane->dir; fl = afl; idx = aflt; n = an;
        } else if (fe && mc_opens(fe)) {
            cdir = nextp;
            TreeDir *t = miller_dir(pane, cdir);
            if (t) { fl = &t->files; idx = t->sorted; n = t->count; }
        } else {   // un fichier : son apercu
            count += miller_preview(th, fe, nextp, cx, cw, Y, H, clx, clw);
            if (hov_any && !consumed && g_dblclick && g_mouse_x >= (int)cx && g_mouse_x < (int)(cx + cw)) {
                g_nav_into = aflt[pane->selected]; g_dblclick = 0; g_click = 0; consumed = 1;
            }
            continue;
        }

        // En-tete : le nom du dossier.
        {
            char hd[256];
            text_ellide(&g_menu_font, hd, sizeof(hd), mc_base(cdir), cw - 20.0f * dpi);
            count += font_emit_text(&g_frame_arena, &g_menu_font, hd, cx + 10.0f * dpi, Y + (row_h - lh) * 0.5f,
                                    COL(is_act ? th->text : th->text_dim), clx, Y, clw, row_h);
            count += push_rect(&g_frame_arena, cx, Y + row_h - 1.0f, cw - 1.0f, 1.0f, COL(th->separator), 0, clx, Y, clw, H);
        }

        // Defilement : la colonne courante, c'est celui du panneau ; une autre a le sien, remis a
        // zero quand elle change de dossier -- et cale alors sur l'element du chemin.
        float *sp;
        if (is_act) {
            sp = &pane->scroll_y;
        } else {
            int ci = c < 32 ? c : 31;
            unsigned key = mc_key_of(cdir);
            if (pane->mc_key[ci] != key) {
                pane->mc_key[ci] = key; pane->mc_scroll[ci] = 0.0f;
                for (int k = 0; hl && k < n; k++)
                    if (_stricmp(fl->entries[idx[k]].name, hl) == 0) {
                        pane->mc_scroll[ci] = (float)k * row_h - (rh - row_h) * 0.5f;
                        break;
                    }
            }
            sp = &pane->mc_scroll[ci];
            *sp = ui_clamp_scroll(*sp, (float)n * row_h, rh);
        }

        int first = (int)(*sp / row_h);
        if (first < 0) first = 0;
        int col_cloud = cloud_dir_on(cdir);
        for (int k = first; k < n; k++) {
            float y = ry0 + (float)k * row_h - *sp;
            if (y >= Y + H) break;
            FileEntry *e = &fl->entries[idx[k]];
            int rhov = hov_any && g_mouse_x >= (int)cx && g_mouse_x < (int)(bxr - 4.0f) &&
                       g_mouse_y >= (int)y && g_mouse_y < (int)(y + row_h) && g_mouse_y >= (int)ry0;
            int is_path = hl && _stricmp(e->name, hl) == 0;
            int is_sel  = is_act && e->selected;
            float bx = cx + 4.0f * dpi, bw = cw - 9.0f * dpi;
            if (is_sel) {
                Color ac = th->accent; ac.a = 1.0f;
                count += push_rect(&g_frame_arena, bx, y, bw, row_h - 1.0f, COL(ac), 6.0f * dpi, clx, ry0, clw, rh);
            } else if (is_path) {
                count += push_rect(&g_frame_arena, bx, y, bw, row_h - 1.0f, COL(pathc), 6.0f * dpi, clx, ry0, clw, rh);
            } else if (rhov) {
                count += push_rect(&g_frame_arena, bx, y, bw, row_h - 1.0f, COL(th->hover), 6.0f * dpi, clx, ry0, clw, rh);
            }
            char rp[1024];
            files_path_join(rp, sizeof(rp), cdir, e->name);
            float u0, v0, u1, v1, isz = (float)icons_size();
            icons_get_file(rp, e->name, e->is_dir, 0, &u0, &v0, &u1, &v1);
            float ix = (float)(int)(bx + 6.0f * dpi + 0.5f), iy = (float)(int)(y + (row_h - isz) * 0.5f + 0.5f);
            count += push_icon(&g_frame_arena, ix, iy, isz, u0, v0, u1, v1, clx, ry0, clw, rh);
            if (col_cloud) count += emit_cloud_badge(th, e->cloud, ix, iy, isz, clx, ry0, clw, rh);
            int opens = mc_opens(e);
            float tx = ix + isz + 8.0f * dpi, tmax = bx + bw - tx - (opens ? 20.0f : 6.0f) * dpi;
            char dnb[512], nm[512];
            text_ellide(&g_menu_font, nm, sizeof(nm), display_name(e, dnb, (int)sizeof(dnb)), tmax);
            Color tc = is_sel ? sel_t : (e->is_dir ? th->dir : th->file);
            count += font_emit_text(&g_frame_arena, &g_menu_font, nm, tx, y + (row_h - lh) * 0.5f, COL(tc), clx, ry0, clw, rh);
            // Carte de survol : sur le TEXTE du nom, comme en Details. Seule la colonne courante
            // (le listing du panneau) voit la taille de ses dossiers se calculer.
            if (rhov) {
                float nw2 = font_text_width(&g_menu_font, nm);
                if (g_mouse_x >= (int)tx && g_mouse_x < (int)(tx + nw2))
                    item_card(pane, e, is_act, rp, (float)g_mouse_x + 18.0f * dpi, y + row_h + 4.0f);
            }
            if (opens) {
                count += font_emit_icon_sized(&g_frame_arena, &g_font, ICON_CHEVRON_RIGHT, bx + bw - 18.0f * dpi, y,
                                              14.0f * dpi, row_h, 8.0f * dpi, COL(is_sel ? sel_t : th->text_faint),
                                              clx, ry0, clw, rh);
                dnd_reg_rect(bx, y, bw, row_h, 0, rp);   // un dossier (ou une archive) recoit ce qu'on y depose
            }
            if (!rhov || consumed || !(g_click || g_dblclick || g_rclick || g_rpress || g_mclick)) continue;
            consumed = 1;
            if (is_act) {
                int ei = idx[k];
                if (g_click)  { press_select(pane, k, g_click_ctrl, g_click_shift);
                                g_fdrag_arm = 1; g_fdrag_x0 = g_mouse_x; g_fdrag_y0 = g_mouse_y; }
                if (g_rpress) { if (!e->selected) apply_selection(pane, k, 0, 0);
                                g_rdrag_arm = 1; g_rdrag_x0 = g_mouse_x; g_rdrag_y0 = g_mouse_y; }
                if (g_dblclick) g_nav_into = ei;   // dossier : y entrer ; fichier : l'ouvrir
                if (g_mclick) mclick_open_bg(pane, rp, e->is_dir);
                if (g_rclick) { if (!e->selected) apply_selection(pane, k, 0, 0);
                                g_menu_tree = 0; snprintf(g_menu_path, sizeof(g_menu_path), "%s", rp);
                                menu_open_for_item(ei, w, h); }
            } else if (g_click || g_dblclick) {
                // Ailleurs : la colonne courante vient la, l'element choisi. Double-clic sur un
                // dossier : on y entre directement.
                if (g_dblclick && opens) snprintf(g_nav_path, sizeof(g_nav_path), "%s", rp);
                else { snprintf(g_locnav_dir,  sizeof(g_locnav_dir),  "%s", cdir);
                       snprintf(g_locnav_name, sizeof(g_locnav_name), "%s", e->name); }
            }
            g_click = 0; g_dblclick = 0; g_rclick = 0; g_rpress = 0; g_mclick = 0;
            g_dirty = 1;
        }
        if (n == 0 && !(is_act && pane->scanning)) {
            const char *em = tr(STR_EMPTY_DIR);
            float ew = font_text_width(&g_menu_font, em);
            count += font_emit_text(&g_frame_arena, &g_menu_font, em, cx + (cw - ew) * 0.5f, ry0 + 16.0f * dpi,
                                    COL(th->text_faint), clx, ry0, clw, rh);
        }
        // Le vide de la colonne courante : deselectionner, ou le menu du dossier.
        if (is_act && hov_any && !consumed && g_mouse_x >= (int)cx && g_mouse_x < (int)(cx + cw) &&
            g_mouse_y >= (int)ry0) {
            if (g_click && !g_click_ctrl && !g_click_shift) { selection_clear(pane); g_click = 0; consumed = 1; g_dirty = 1; }
            if (g_rclick) { menu_open_for_bg(w, h); g_rclick = 0; consumed = 1; }
        }
    }
    return count;
}

static int emit_treemap(const Theme *th, Pane *pane, const PaneView *v, int w, int h) {
    int count = 0;
    int n = pane_fcount(pane);
    float X = v->list_x + 2.0f, Y = v->list_y, W = v->inner_w - 4.0f, H = v->list_h - 4.0f;
    if (n <= 0 || W < 16.0f || H < 16.0f) return count;

    FileList *fl = pane_list(pane);
    int *flt = pane_filt(pane);
    // PAS dans g_frame_arena ! Pendant l'emission, elle est le tableau CONTIGU de Shape
    // (base posee par ui_emit_shapes) : y intercaler des donnees decale tout le flux ->
    // rectangles invisibles/corrompus. Buffer statique (thread UI uniquement).
    static TmIt *it = NULL;
    static int   itcap = 0;
    if (n > itcap) {
        free(it);
        itcap = n + 256;
        it = (TmIt *)malloc((size_t)itcap * sizeof(TmIt));
        if (!it) { itcap = 0; return count; }
    }
    double total = 0.0;
    for (int i = 0; i < n; i++) {
        FileEntry *e = &fl->entries[flt[i]];
        unsigned long long sz = (e->is_dir && !e->size_ready) ? 0 : e->size;
        double a = (double)sz;
        if (a < 1.0) a = 1.0;              // taille inconnue/nulle : sliver visible quand meme
        it[i].di = i;
        it[i].area = a;
        total += a;
    }
    qsort(it, (size_t)n, sizeof(TmIt), tm_cmp);
    double scale = (double)W * (double)H / total;
    for (int i = 0; i < n; i++) it[i].area *= scale;

    double x = X, y = Y, rw = W, rh = H;
    int i = 0;
    while (i < n && rw > 0.5 && rh > 0.5) {
        double side = (rw < rh) ? rw : rh;
        int j = i;
        double sum = 0.0, amin = 0.0, amax = 0.0, worst = 1e300;
        for (;;) {
            double a = it[j].area;
            double ns = sum + a;
            double nmin = (j == i) ? a : (a < amin ? a : amin);
            double nmax = (j == i) ? a : (a > amax ? a : amax);
            double r1 = (nmax * side * side) / (ns * ns);
            double r2 = (ns * ns) / (nmin * side * side);
            double nworst = (r1 > r2) ? r1 : r2;
            if (j > i && nworst > worst) break;   // le ratio empire : la rangee s'arrete la
            sum = ns; amin = nmin; amax = nmax; worst = nworst;
            j++;
            if (j >= n) break;
        }
        double thick = sum / side;
        double off = 0.0;
        for (int t = i; t < j; t++) {
            double len = it[t].area / thick;
            if (rw < rh)
                count += tm_cell(th, pane, it[t].di, (float)(x + off), (float)y,
                                 (float)len, (float)thick, X, Y, W, H, w, h);
            else
                count += tm_cell(th, pane, it[t].di, (float)x, (float)(y + off),
                                 (float)thick, (float)len, X, Y, W, H, w, h);
            off += len;
        }
        if (rw < rh) { y += thick; rh -= thick; }
        else         { x += thick; rw -= thick; }
        i = j;
    }
    return count;
}

// Troncature "..." pour la colonne Nom en vue Details : comme name_ellide (widgets.c) mais
// mesuree avec la police des LIGNES (g_menu_font) -- name_ellide mesure avec g_font (grille).
// Voie rapide : si le nom tient, une seule mesure et copie telle quelle.
// La meme pour une police quelconque (le titre de la version web a la sienne).
static void ellide_font(Font *f, char *out, int cap, const char *src, float maxw) {
    if (font_text_width(f, src) <= maxw || cap < 8) { snprintf(out, (size_t)cap, "%s", src); return; }
    float ew = font_text_width(f, "...");
    char tmp[512]; int len = 0;
    for (int i = 0; src[i] && len < (int)sizeof(tmp) - 6 && len < cap - 6; ) {
        int j = utf8_next(src, i);
        if (j <= i) break;
        int adv = j - i;
        memcpy(tmp + len, src + i, (size_t)adv);
        tmp[len + adv] = 0;
        if (font_text_width(f, tmp) > maxw - ew) { tmp[len] = 0; break; }
        len += adv; i = j;
    }
    snprintf(out, (size_t)cap, "%s...", tmp);
}
static void ellide_menu(char *out, int cap, const char *src, float maxw) {
    ellide_font(&g_menu_font, out, cap, src, maxw);
}

// Texte de CELLULE ou de TITRE qui doit tenir dans `maxw` : entier s'il tient, sinon coupe avec
// "...", et VIDE s'il ne resterait qu'une lettre devant l'ellipse. Le simple clip coupait en
// plein milieu d'un caractere ("Fichier d", "12/12/2(") : on ne voyait ni le texte ni qu'il
// manquait quelque chose. "T..." ne dit rien de plus qu'une cellule vide, et se lit comme un
// defaut ; l'infobulle et l'elargissement de la colonne restent la pour le reste.
static int utf8_count(const char *s, int n) {
    int c = 0;
    for (int i = 0; i < n; ) { int j = utf8_next(s, i); if (j <= i) break; i = j; c++; }
    return c;
}
static void fit_text(Font *f, char *out, int cap, const char *src, float maxw) {
    if (font_text_width(f, src) <= maxw) { snprintf(out, (size_t)cap, "%s", src); return; }
    if (maxw <= 0.0f) { out[0] = 0; return; }
    ellide_font(f, out, cap, src, maxw);
    int n = (int)strlen(out);   // ellide_font finit toujours par "..." ici
    if (n < 3) { out[0] = 0; return; }
    int body = n - 3;           // pas d'espace devant l'ellipse : "Filtrer ..." -> "Filtrer..."
    while (body > 0 && out[body - 1] == ' ') body--;
    memcpy(out + body, "...", 4);
    if (utf8_count(out, body) < 2 || font_text_width(f, out) > maxw) out[0] = 0;
}
// Meme regle, mais la coupe se fait au DEBUT : "...\Projets\app". Pour un chemin, c'est la fin
// qui designe le dossier ; le debut ("C:\Users\...") est commun a toutes les lignes.
// Recherche dichotomique du plus long suffixe qui tient : la colonne Chemin redessine chaque
// ligne visible a chaque image, une mesure par caractere y couterait.
static void fit_text_left(Font *f, char *out, int cap, const char *src, float maxw) {
    if (font_text_width(f, src) <= maxw) { snprintf(out, (size_t)cap, "%s", src); return; }
    out[0] = 0;
    if (maxw <= 0.0f) return;
    int offs[1024], n = 0;   // debut de chaque caractere
    for (int i = 0; src[i] && n < 1024; ) { offs[n++] = i; int j = utf8_next(src, i); if (j <= i) break; i = j; }
    char tmp[1100];
    int lo = 1, hi = n - 2, best = -1;   // garder au moins 2 caracteres
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        snprintf(tmp, sizeof(tmp), "...%s", src + offs[mid]);
        if (font_text_width(f, tmp) <= maxw) { best = mid; hi = mid - 1; } else lo = mid + 1;
    }
    if (best >= 0) snprintf(out, (size_t)cap, "...%s", src + offs[best]);
}
// Date d'une cellule : date ET heure si elles tiennent, sinon la date seule, sinon la date
// abregee comme un texte. Une heure coupee ("12/12/2026 1") ne sert a rien ; la date, si.
static void date_fit(unsigned long long ft, char *out, int cap, float maxw) {
    char full[64];
    files_format_time(ft, full, sizeof(full));
    if (font_text_width(&g_menu_font, full) <= maxw) { snprintf(out, (size_t)cap, "%s", full); return; }
    char d[64];
    files_format_date(ft, d, sizeof(d));
    fit_text(&g_menu_font, out, cap, d, maxw);
}

// Libelle d'une ligne de BARRE LATERALE, tronque avec "..." s'il deborde. Le clip seul coupait
// en plein milieu d'un mot sans rien pour le signaler -- invisible tant que tous les libelles
// etaient courts, criant des qu'une langue en allonge un ("Lokaler Datenträger (C:)" la ou le
// francais tient en "Disque local (C:)"). La liste, le menu et le fil d'Ariane elidaient deja ;
// la barre laterale etait la seule a ne pas le faire.
// `reserve` = ce que la ligne garde a sa droite : un chevron de section, la poubelle d'un
// marque-page. Il depend du TYPE de ligne, jamais de son etat : la poubelle n'apparait qu'au
// survol, mais sa place est retenue en permanence -- sinon le texte s'allongerait et se
// raccourcirait au passage de la souris. Une ligne qui ne porte rien a droite (un lecteur) ne
// reserve que sa marge, et garde donc toute la largeur pour son nom.
#define SB_RES_NONE    (8.0f  * g_dpi_scale)
#define SB_RES_WIDGET  (26.0f * g_dpi_scale)

// Un nom qui ne rentre pas est TRONQUE, jamais decale : deplacer la ligne vers la gauche la
// sortait de l'alignement de ses voisines, et une seule ligne de travers se voit bien plus
// qu'une ellipse. L'infobulle rend le nom complet.
static const char *sb_label(char *buf, int cap, const char *src, float x, float row_right, float reserve) {
    ellide_menu(buf, cap, src, row_right - reserve - x);
    return buf;
}

// --- Etat d'une liste sans ligne ---------------------------------------------------------
// Une liste vide ne dit rien par elle-meme. Dossier reellement vide, dossier disparu, lecture
// refusee, support absent, filtre sans correspondance et contenu entierement masque par ses
// attributs produisent le MEME ecran vierge. On nomme la cause, et on offre l'action qui en sort.
typedef enum EmptyKind {
    EMPTY_NONE = 0, EMPTY_DIR, EMPTY_GONE, EMPTY_DENIED, EMPTY_UNAVAIL, EMPTY_FILTER, EMPTY_HIDDEN,
    EMPTY_LOADING
} EmptyKind;

// L'ordre compte : ce que dit le DISQUE passe avant tout. Si le dossier a disparu, mentionner
// le filtre saisi serait un contresens -- le filtre n'y est pour rien.
static EmptyKind empty_kind_of(Pane *pane) {
    if (pane->is_thispc || pane->search_mode) return EMPTY_NONE;
    // Scan en vol : la liste est vide par TRANSITION, pas par etat -- jamais "ce dossier est
    // vide" avant l'arrivee du resultat. Une NAVIGATION en vol (la liste du dossier quitte a ete
    // retiree, cf. kick_scan) dit ce qu'elle attend ; un rafraichissement garde sa liste.
    if (pane->scanning) return (pane_disp_count(pane) == 0 && !pane->preserve_next) ? EMPTY_LOADING : EMPTY_NONE;
    switch (pane->files.status) {
        case SCAN_GONE:        return EMPTY_GONE;
        case SCAN_DENIED:      return EMPTY_DENIED;
        case SCAN_UNAVAILABLE: return EMPTY_UNAVAIL;
        default: break;
    }
    if (pane_disp_count(pane) > 0) return EMPTY_NONE;
    if (pane->filter[0])           return EMPTY_FILTER;
    if (pane->files.count > 0)     return EMPTY_HIDDEN;   // des entrees existent, toutes masquees
    return EMPTY_DIR;
}

// Chemin RESEAU qui ne se lit pas : le constat et l'explication tires du code Windows, a la place
// de la categorie ("injoignable", "n'existe plus"). Un NAS qui refuse l'invite, exige SMB1 ou
// veut un identifiant donnait le meme ecran -- et l'Explorateur ne dit pas mieux : la cause est
// pourtant dans le code, il suffit de la lire. 0 = rien a dire de plus que la categorie.
// *login = 1 : un identifiant du serveur leverait le blocage (identifiant attendu, invite refuse,
// signature exigee -- une connexion avec compte est signee) ; l'ecran propose de se connecter.
static int net_explain(const Pane *pane, EmptyKind k, char *msg, int mcap, char *hint, int hcap,
                       int *login) {
    *login = 0;
    unsigned long err = pane->files.err;
    if (!err || pane->dir[0] != '\\' || pane->dir[1] != '\\') return 0;
    if (k != EMPTY_GONE && k != EMPTY_DENIED && k != EMPTY_UNAVAIL) return 0;
    StrId t = 0, h = 0;
    switch (neterr_kind(err)) {
        case NETERR_GUEST:    t = STR_NETERR_GUEST;    h = STR_NETERR_GUEST_HINT;    *login = 1; break;
        case NETERR_SIGNING:  t = STR_NETERR_SIGNING;  h = STR_NETERR_SIGNING_HINT;  *login = 1; break;
        case NETERR_SMB1:     t = STR_NETERR_SMB1;     h = STR_NETERR_SMB1_HINT;     break;
        case NETERR_LOGIN:    t = STR_NETERR_LOGIN;    h = STR_NETERR_LOGIN_HINT;    *login = 1; break;
        case NETERR_CONFLICT: t = STR_NETERR_CONFLICT; h = STR_NETERR_CONFLICT_HINT; break;
        case NETERR_NOHOST:   t = STR_NETERR_NOHOST;   h = STR_NETERR_NOHOST_HINT;   break;
        case NETERR_NOSHARE:  t = STR_NETERR_NOSHARE;  h = STR_NETERR_NOSHARE_HINT;  break;
        case NETERR_DROPPED:  t = STR_NETERR_DROPPED;  h = STR_NETERR_DROPPED_HINT;  break;
        case NETERR_DENIED:
            // Au niveau d'un serveur ou d'un partage, le refus vise la PERSONNE : il faut un
            // identifiant. Plus bas, il vise ce dossier -- "acces refuse" dit deja tout.
            if (!unc_is_root(pane->dir)) return 0;
            t = STR_NETERR_LOGIN; h = STR_NETERR_LOGIN_HINT; *login = 1;
            break;
        case NETERR_OTHER: {
            // Cause que l'application ne nomme pas : seule la categorie VAGUE ("injoignable")
            // gagne a montrer le code et le texte de Windows. "N'existe plus" ou "acces refuse"
            // sont exacts tels quels.
            if (k != EMPTY_UNAVAIL) return 0;
            snprintf(msg, (size_t)mcap, "%s", tr(STR_EMPTY_UNAVAIL_NET));
            char code[64], sys[400];
            snprintf(code, sizeof(code), tr(STR_NETERR_CODE), err);
            if (neterr_system_text(err, sys, (int)sizeof(sys))) snprintf(hint, (size_t)hcap, "%s \xE2\x80\x94 %s", code, sys);
            else                                                snprintf(hint, (size_t)hcap, "%s", code);
            return 1;
        }
        default: return 0;
    }
    snprintf(msg, (size_t)mcap, "%s", tr(t));
    snprintf(hint, (size_t)hcap, "%s", tr(h));
    return 1;
}

// Le message, CENTRE dans la zone de liste. L'en-tete de colonnes reste en place au-dessus :
// on est dans un listing qui n'a rien a montrer, pas sur une page d'erreur -- le tri et le menu
// de colonnes restent utilisables.
//
// VOLONTAIREMENT sans valeur de retour. Le compteur que pane_emit fait remonter ne decrit QUE
// g_frame_arena : c'est le nombre de formes que la passe principale ira lire. Tout ce qui est
// pousse dans g_small_arena (les textes, ici tout le contenu) appartient a une autre passe et
// ne doit jamais l'alimenter -- l'y ajouter fait lire la passe principale au-dela de ses
// donnees. Rendre la fonction muette supprime la tentation plutot que de la commenter.
static void emit_empty_state(const Theme *th, Pane *pane, const PaneView *v) {
    EmptyKind k = empty_kind_of(pane);
    if (k == EMPTY_NONE) return;

    // Chargement : un rouet, le dossier vise, et le temps ecoule des la premiere seconde. Un
    // chronometre qui MONTE dit que l'attente est vivante ; il part de la navigation et ne
    // repart jamais de zero tant qu'on attend le meme dossier.
    if (k == EMPTY_LOADING) {
        Font *f = &g_menu_font;
        float clx = v->list_x, cly = v->list_y, clw = v->inner_w, clh = v->list_h;
        const char *leaf = pane->dir;
        for (const char *p = pane->dir; *p; p++) if ((*p == '\\' || *p == '/') && p[1]) leaf = p + 1;
        char msg[512], msgs[512], tbuf[32];
        snprintf(msg, sizeof(msg), tr(STR_EMPTY_LOADING), leaf);
        ellide_menu(msgs, sizeof(msgs), msg, clw - 24.0f * g_dpi_scale);
        unsigned long long el = GetTickCount64() - pane->nav_t0;
        tbuf[0] = 0;
        if (el >= 1000) snprintf(tbuf, sizeof(tbuf), "%llu s", el / 1000);
        float lh  = f->line_height;
        float isz = lh * 1.8f;
        float gap = 10.0f * g_dpi_scale;
        float total = isz + gap + lh + (tbuf[0] ? 6.0f * g_dpi_scale + lh : 0.0f);
        int   show_spin = total <= clh;
        if (!show_spin) total -= isz + gap;
        float y  = cly + (clh - total) * 0.5f;
        float cx = clx + clw * 0.5f;
        if (show_spin) {
            push_spinner(&g_small_arena, cx, y + isz * 0.5f, isz * 0.5f, th->accent, GetTickCount(),
                         clx, cly, clw, clh);
            y += isz + gap;
        }
        float mw = font_text_width(f, msgs);
        font_emit_text(&g_small_arena, f, msgs, cx - mw * 0.5f, y, COL(th->text_faint), clx, cly, clw, clh);
        if (tbuf[0]) {
            y += lh + 6.0f * g_dpi_scale;
            float tw = font_text_width(f, tbuf);
            font_emit_text(&g_small_arena, f, tbuf, cx - tw * 0.5f, y, COL(th->text_faint), clx, cly, clw, clh);
        }
        return;
    }

    char msg[512], act[256];
    unsigned int icon;
    act[0] = 0;
    switch (k) {
        case EMPTY_GONE: {
            icon = ICON_CANCEL;
            snprintf(msg, sizeof(msg), "%s", tr(STR_EMPTY_GONE));
            // On ne propose de remonter que s'il y a UN cran au-dessus : a la racine d'un
            // volume, files_path_up est un point fixe et l'action ne menerait nulle part.
            char up[1024];
            snprintf(up, sizeof(up), "%s", pane->dir);
            files_path_up(up);
            if (up[0] && strcmp(up, pane->dir) != 0) {
                const char *leaf = up;
                for (const char *p = up; *p; p++) if (*p == '\\' && p[1]) leaf = p + 1;
                snprintf(act, sizeof(act), "%s %s", tr(STR_EMPTY_GOUP), leaf);
            }
            break;
        }
        case EMPTY_DENIED:
            icon = ICON_CANCEL;
            snprintf(msg, sizeof(msg), "%s", tr(STR_EMPTY_DENIED));
            break;
        case EMPTY_UNAVAIL:
            icon = ICON_CANCEL;
            snprintf(msg, sizeof(msg), "%s", tr(path_on_share(pane->dir) ? STR_EMPTY_UNAVAIL_NET : STR_EMPTY_UNAVAIL));
            snprintf(act, sizeof(act), "%s", tr(STR_EMPTY_RETRY));
            break;
        case EMPTY_FILTER:
            icon = ICON_FILTER;
            snprintf(msg, sizeof(msg), tr(STR_EMPTY_FILTER), pane->filter);
            snprintf(act, sizeof(act), "%s", tr(STR_EMPTY_CLEARFILTER));
            break;
        case EMPTY_HIDDEN:
            icon = ICON_BFOLDER;
            snprintf(msg, sizeof(msg), trn(STR_EMPTY_HIDDEN, pane->files.count), pane->files.count);
            snprintf(act, sizeof(act), "%s", tr(STR_EMPTY_SHOWHIDDEN));
            break;
        default:
            icon = ICON_BFOLDER;
            snprintf(msg, sizeof(msg), "%s", tr(STR_EMPTY_DIR));
            break;
    }

    // Chemin reseau : la cause precise remplace la categorie, et l'issue est de reessayer --
    // remonter d'un cran ne repare ni un identifiant ni un reglage de Windows. Quand un compte du
    // serveur leverait le blocage, se connecter passe en tete, reessayer reste a cote (pour qui a
    // change le reglage de Windows ou du serveur).
    char hint[768], act2[128]; hint[0] = 0; act2[0] = 0;
    int login = 0;
    int net = net_explain(pane, k, msg, (int)sizeof(msg), hint, (int)sizeof(hint), &login);
    if (net) {
        icon = ICON_CANCEL;
        if (login) {
            snprintf(act,  sizeof(act),  "%s", tr(STR_NETLOGIN_ACT));
            snprintf(act2, sizeof(act2), "%s", tr(STR_EMPTY_RETRY));
        } else snprintf(act, sizeof(act), "%s", tr(STR_EMPTY_RETRY));
    }

    Font *f = &g_menu_font;
    float clx = v->list_x, cly = v->list_y, clw = v->inner_w, clh = v->list_h;
    float avail = clw - 24.0f * g_dpi_scale;
    // Le constat tient sur DEUX lignes au besoin : dans un panneau etroit, l'ellipse en mangeait
    // justement la fin ("Ce serveur demande un identi..."). Au-dela de deux, l'ellipse revient.
    char  msgs[512], msg2[512], acts[256];
    msg2[0] = 0;
    {
        int nx = 0, cut = utf8_wrap2(msg, avail, font_measure_ud, &g_menu_font, &nx);
        if (msg[nx] && cut < (int)sizeof(msgs)) {
            memcpy(msgs, msg, (size_t)cut); msgs[cut] = 0;
            ellide_menu(msg2, sizeof(msg2), msg + nx, avail);
        } else ellide_menu(msgs, sizeof(msgs), msg, avail);
    }
    if (act[0]) ellide_menu(acts, sizeof(acts), act, avail); else acts[0] = 0;
    char acts2[128]; acts2[0] = 0;
    if (acts[0] && act2[0]) ellide_menu(acts2, sizeof(acts2), act2, avail);

    float lh   = f->line_height;
    float isz  = lh * 1.8f;                    // l'icone se dimensionne sur le texte, pas sur un px choisi
    float gap  = 10.0f * g_dpi_scale;
    float gap2 = 6.0f * g_dpi_scale;
    float msg_h = msg2[0] ? 2.0f * lh : lh;
    // Les liens d'action : cote a cote s'ils tiennent, sinon l'un sous l'autre.
    float lgap = 24.0f * g_dpi_scale;
    float aw1 = acts[0]  ? font_text_width(f, acts)  : 0.0f;
    float aw2 = acts2[0] ? font_text_width(f, acts2) : 0.0f;
    int   act_rows = !acts[0] ? 0 : (!acts2[0] || aw1 + lgap + aw2 <= avail) ? 1 : 2;
    float act_h = act_rows ? gap2 + (float)act_rows * lh : 0.0f;

    // L'explication, en PARAGRAPHE sous le constat : une colonne de lecture (pas toute la largeur
    // d'un panneau large), lignes coupees aux espaces. Elle cede des lignes avant le constat et
    // l'action quand la hauteur manque -- la derniere gardee finit alors par une ellipse.
    enum { HINT_MAX = 6 };
    char  hl[HINT_MAX][256];
    int   nhl = 0;
    if (hint[0]) {
        float hw = 460.0f * g_dpi_scale;
        if (hw > avail) hw = avail;
        int room = (int)((clh - (msg_h + act_h) - gap2) / lh);
        if (room > HINT_MAX) room = HINT_MAX;
        const char *s = hint;
        while (*s && nhl < room) {
            int nx = 0, cut = utf8_wrap2(s, hw, font_measure_ud, f, &nx);
            if (nhl == room - 1 && s[nx]) {   // derniere ligne permise, et il en reste : ellipse
                ellide_menu(hl[nhl], (int)sizeof(hl[0]), s, hw);
                nhl++;
                break;
            }
            if (cut > (int)sizeof(hl[0]) - 1) cut = (int)sizeof(hl[0]) - 1;
            memcpy(hl[nhl], s, (size_t)cut); hl[nhl][cut] = 0;
            nhl++;
            s += nx;
        }
    }
    float need_txt = msg_h + (nhl ? gap2 + (float)nhl * lh : 0.0f) + act_h;
    // L'icone tombe quand la zone ne peut plus porter la pile entiere. Le seuil vient de la
    // hauteur REELLEMENT disponible : rien a re-regler si les polices ou le zoom changent.
    int   show_icon = (isz + gap + need_txt) <= clh;
    float total = need_txt + (show_icon ? isz + gap : 0.0f);
    float y  = cly + (clh - total) * 0.5f;
    float cx = clx + clw * 0.5f;

    if (show_icon) {
        font_emit_icon_sized(&g_small_arena, f, icon, cx - isz * 0.5f, y, isz, isz,
                             isz * 0.75f, COL(th->text_faint), clx, cly, clw, clh);
        y += isz + gap;
    }
    float mw = font_text_width(f, msgs);
    // Avec une explication dessous, le constat passe en couleur de TEXTE : c'est le titre du
    // paragraphe, il doit se detacher de ce qui l'explique.
    font_emit_text(&g_small_arena, f, msgs, cx - mw * 0.5f, y,
                   COL(nhl ? th->text : th->text_faint), clx, cly, clw, clh);
    y += lh;
    if (msg2[0]) {
        float mw2 = font_text_width(f, msg2);
        font_emit_text(&g_small_arena, f, msg2, cx - mw2 * 0.5f, y,
                       COL(nhl ? th->text : th->text_faint), clx, cly, clw, clh);
        y += lh;
    }

    if (nhl) {
        y += gap2;
        for (int i = 0; i < nhl; i++) {
            float hwi = font_text_width(f, hl[i]);
            font_emit_text(&g_small_arena, f, hl[i], cx - hwi * 0.5f, y,
                           COL(th->text_faint), clx, cly, clw, clh);
            y += lh;
        }
    }

    if (act_rows) {
        y += gap2;
        // Position de chaque lien : une ligne centree pour les deux, ou une ligne chacun.
        const char *lt[2] = { acts, acts2 };
        float lw[2] = { aw1, aw2 }, lx[2], ly[2];
        if (act_rows == 1 && acts2[0]) {
            lx[0] = cx - (aw1 + lgap + aw2) * 0.5f; lx[1] = lx[0] + aw1 + lgap;
            ly[0] = ly[1] = y;
        } else {
            lx[0] = cx - aw1 * 0.5f; lx[1] = cx - aw2 * 0.5f;
            ly[0] = y; ly[1] = y + lh;
        }
        int hit = -1;
        for (int i = 0; i < 2 && lt[i][0]; i++) {
            int hov = g_mouse_x >= lx[i] && g_mouse_x < lx[i] + lw[i] && g_mouse_y >= ly[i] &&
                      g_mouse_y < ly[i] + lh && !fc_hover_blocked();
            font_emit_text(&g_small_arena, f, lt[i], lx[i], ly[i], COL(th->accent), clx, cly, clw, clh);
            if (hov)   // un lien doit se signaler AVANT le clic : soulignement au survol
                push_rect(&g_small_arena, lx[i], ly[i] + lh - 1.0f * g_dpi_scale, lw[i],
                          1.0f * g_dpi_scale, COL(th->accent), 0, clx, cly, clw, clh);
            if (hov) hit = i;
        }
        if (g_click && hit >= 0) {
            int idx = (int)(pane - g_tabs);
            // Echec reseau explique : se connecter (si un compte y peut quelque chose), sinon
            // reessayer -- quelle que soit sa categorie.
            if (net && login && hit == 0) netlogin_open(pane->dir);
            else if (net) refresh_pane(idx);
            else switch (k) {
                case EMPTY_GONE:    if (idx == g_active) g_nav_up = 1; break;
                case EMPTY_UNAVAIL: refresh_pane(idx); break;
                case EMPTY_FILTER:
                    pane->filter_input[0] = 0;
                    pane->filter[0]       = 0;
                    tfilter_rebuild(pane);
                    break;
                case EMPTY_HIDDEN: {
                    // Reveler VRAIMENT : un contenu peut etre masque par l'attribut "cache",
                    // par "systeme", ou par les deux. N'allumer que le premier laisserait le
                    // message affiche apres le clic -- une action qui ne fait rien.
                    g_show_hidden = 1;
                    for (int i = 0; i < pane->files.count; i++)
                        if (pane->files.entries[i].is_system) { g_show_system = 1; break; }
                    for (int t = 0; t < MAX_TABS; t++)
                        if (g_tab_used[t] && !g_tabs[t].search_mode) tfilter_rebuild(&g_tabs[t]);
                    settings_mark_dirty();
                    break;
                }
                default: break;
            }
            g_click = 0;
            g_dirty = 1;
        }
    }
}

// Le rectangle de selection, par-dessus les lignes. Rien n'est renvoye VOLONTAIREMENT : ce qui
// est pousse ici va dans g_small_arena, dont les formes sont comptees par leur propre passe. Le
// `count` de pane_emit, lui, ne decrit que g_frame_arena -- y ajouter ces formes-la ferait lire
// le renderer au-dela du tampon. (Erreur commise, plantage a la cle : voir emit_empty_state.)
static void emit_marquee(const Theme *th, Pane *pane, const PaneView *v) {
    if (!g_marq_on || !g_marq_moved || g_marq_pane != (int)(pane - g_tabs)) return;

    float clx = v->list_x, cly = v->list_y, clw = v->inner_w, clh = v->list_h;
    // Retour des coordonnees de CONTENU vers l'ecran : c'est ici, et seulement ici, que le
    // defilement courant entre en jeu.
    float ay = g_marq_ay - pane->scroll_y + v->list_y;
    float by = g_marq_by - pane->scroll_y + v->list_y;
    float x0 = (g_marq_ax < g_marq_bx ? g_marq_ax : g_marq_bx) + v->list_x;
    float x1 = (g_marq_ax < g_marq_bx ? g_marq_bx : g_marq_ax) + v->list_x;
    float y0 = ay < by ? ay : by;
    float y1 = ay < by ? by : ay;
    // Borne a la zone de liste : le pointeur peut sortir de la fenetre pendant le geste.
    if (x0 < clx) x0 = clx;   if (x1 > clx + clw) x1 = clx + clw;
    if (y0 < cly) y0 = cly;   if (y1 > cly + clh) y1 = cly + clh;
    if (x1 - x0 < 1.0f || y1 - y0 < 1.0f) return;

    Color fill = th->accent; fill.a = 0.18f;
    push_rect(&g_small_arena, x0, y0, x1 - x0, y1 - y0, COL(fill), 0, clx, cly, clw, clh);

    // Contour POINTILLE : un rectangle en cours de trace n'est pas un element de l'interface,
    // le trait discontinu le dit sans avoir besoin d'une couleur criarde.
    // La couleur du TEXTE, et non l'accent : le rectangle passe par definition sur des lignes
    // qu'il vient de selectionner, dont le fond EST l'accent -- un contour d'accent y devenait
    // invisible, et le rectangle semblait s'arreter au bas de la liste. La couleur du texte,
    // elle, est celle qui contraste avec le fond ET avec la selection, dans les deux themes.
    const float T = 1.0f * g_dpi_scale, DASH = 4.0f * g_dpi_scale, GAP = 3.0f * g_dpi_scale;
    Color bc = th->text; bc.a = 0.90f;
    for (float x = x0; x < x1; x += DASH + GAP) {
        float d = (x + DASH > x1) ? x1 - x : DASH;
        push_rect(&g_small_arena, x, y0,     d, T, COL(bc), 0, clx, cly, clw, clh);
        push_rect(&g_small_arena, x, y1 - T, d, T, COL(bc), 0, clx, cly, clw, clh);
    }
    for (float y = y0; y < y1; y += DASH + GAP) {
        float d = (y + DASH > y1) ? y1 - y : DASH;
        push_rect(&g_small_arena, x0,     y, T, d, COL(bc), 0, clx, cly, clw, clh);
        push_rect(&g_small_arena, x1 - T, y, T, d, COL(bc), 0, clx, cly, clw, clh);
    }
}

// PASTILLES d'etiquettes d'un element : une par etiquette posee, dans l'ordre de la barre
// laterale. Au-dela de TAG_DOTS_MAX, un "+N" dit combien d'autres -- la ligne reste lisible,
// et le sous-menu du clic droit les montre toutes.
#define TAG_DOTS_MAX 5
static float tag_dot_d(void)   { return (float)(int)(8.0f * g_dpi_scale + 0.5f); }
static float tag_dot_gap(void) { return (float)(int)(3.0f * g_dpi_scale + 0.5f); }
static int tag_count(unsigned long long mask) {
    int n = 0;
    for (; mask; mask &= mask - 1) n++;
    return n;
}
static void tag_more_label(unsigned long long mask, char *out, int cap) {
    int more = tag_count(mask) - TAG_DOTS_MAX;
    if (more > 0) snprintf(out, (size_t)cap, "+%d", more); else out[0] = 0;
}
static float tag_dots_w(Font *f, unsigned long long mask) {
    int n = tag_count(mask);
    if (n > TAG_DOTS_MAX) n = TAG_DOTS_MAX;
    float w = n ? (float)n * tag_dot_d() + (float)(n - 1) * tag_dot_gap() : 0.0f;
    char more[16];
    tag_more_label(mask, more, (int)sizeof(more));
    if (more[0]) w += tag_dot_gap() + font_text_width(f, more);
    return w;
}
// `cy` = milieu vertical. `on_accent` : la ligne est selectionnee (fond accent plein). Une
// pastille bleue s'y confondrait avec le fond : chacune y est posee sur un disque blanc, un
// halo net qui garde sa forme quelle que soit sa teinte. Ailleurs, un contour leger rattrape
// les teintes claires sur un theme clair.
static void emit_tag_dots(Arena *a, Font *f, const Theme *th, unsigned long long mask, float x, float cy, int on_accent,
                          float clx, float cly, float clw, float clh) {
    float d = tag_dot_d(), gap = tag_dot_gap(), r = d * 0.5f;
    float halo = (float)(int)(1.5f * g_dpi_scale + 0.5f);
    float y = (float)(int)(cy - r + 0.5f);
    Color ring = { th->text.r, th->text.g, th->text.b, 0.20f };
    int n = 0;
    for (int i = 0; i < 64 && n < TAG_DOTS_MAX; i++) {
        if (!((mask >> i) & 1u)) continue;
        float px = (float)(int)(x + 0.5f);
        if (on_accent)
            push_rect(a, px - halo, y - halo, d + 2.0f * halo, d + 2.0f * halo, COL(((Color){ 1, 1, 1, 1 })),
                      r + halo, clx, cly, clw, clh);
        push_rect(a, px, y, d, d, COL(labelcolor_to_color(col_color(col_id_at(i)))), r, clx, cly, clw, clh);
        if (!on_accent)
            push_ring4(a, px, y, d, d, ring.r, ring.g, ring.b, ring.a, r, r, r, r, 1.0f, clx, cly, clw, clh);
        x += d + gap; n++;
    }
    char more[16];
    tag_more_label(mask, more, (int)sizeof(more));
    if (more[0]) {
        Color mc = on_accent ? (Color){ 1, 1, 1, 0.85f } : th->text_dim;
        font_emit_text(a, f, more, x, (float)(int)(cy - f->line_height * 0.5f + 0.5f), COL(mc), clx, cly, clw, clh);
    }
}

// Taille d'une cellule alignee a droite qui doit tenir dans `avail` px. Coupee par la gauche,
// "1.5 MB" se lisait ".5 MB" -- une AUTRE valeur. On raccourcit donc ("2MB"), et si meme ca ne
// tient pas, la cellule reste vide : une colonne ecrasee ne doit pas afficher un nombre faux.
static void size_fit(unsigned long long bytes, char *out, int cap, float avail) {
    files_format_size(bytes, out, cap);
    if (font_text_width(&g_menu_font, out) <= avail) return;
    files_format_size_short(bytes, out, cap);
    if (font_text_width(&g_menu_font, out) <= avail) return;
    out[0] = 0;
}

// Couleur de reperage (0xAARRGGBB) -> Color du moteur de rendu.
static Color labelcolor_to_color(unsigned argb) {
    Color c;
    c.r = (float)((argb >> 16) & 0xFF) / 255.0f;
    c.g = (float)((argb >>  8) & 0xFF) / 255.0f;
    c.b = (float)( argb        & 0xFF) / 255.0f;
    c.a = (float)((argb >> 24) & 0xFF) / 255.0f;
    return c;
}

// ---- Statut Git (cf. fs/gitstat.h) : marque en bout de colonne Nom, branche en bas ----

// Teintes MOYENNES, lisibles sur fond clair comme sur fond sombre (meme regle que la palette
// des couleurs de reperage). Le non-suivi n'est pas vert comme l'indexe : "nouveau, pas encore
// ajoute" et "pret a partir dans le commit" ne disent pas la meme chose.
static Color git_color(int gc) {
    switch (gc) {
        case GC_CONFLICT: return (Color){ 0.86f, 0.30f, 0.27f, 1.0f };
        case GC_MODIFIED: return (Color){ 0.89f, 0.56f, 0.16f, 1.0f };
        case GC_STAGED:   return (Color){ 0.27f, 0.66f, 0.36f, 1.0f };
        default:          return (Color){ 0.22f, 0.60f, 0.66f, 1.0f };
    }
}

static int git_counts_color(const GitCounts *g) {
    return g->n_conflict ? GC_CONFLICT : (g->n_mod || g->n_del) ? GC_MODIFIED
         : g->n_staged ? GC_STAGED : GC_UNTRACKED;
}

// Largeur reservee a la marque, la MEME pour toutes les lignes : les lettres s'alignent en
// colonne quel que soit le nom qui les precede.
// Chevron de TRI d'un en-tete de colonne, trace en deux segments epais (le glyphe de la police,
// trait fin antialiase sur deux pixels, sortait pale -- presque invisible en theme clair). Centre
// en (cx, cy) ; pointe en haut (croissant) ou en bas (decroissant). Couleur opaque : la jonction
// des deux segments a la pointe ne fait pas de tache.
static int push_sort_chevron(float cx, float cy, int down, Color c, float clx, float cly, float clw, float clh) {
    float s = g_dpi_scale, hw = 4.5f * s, hh = 2.4f * s, t = 1.8f * s;
    float tip = down ? cy + hh : cy - hh, base = down ? cy - hh : cy + hh;
    int n = push_line(&g_frame_arena, cx - hw, base, cx, tip, t, COL(c), clx, cly, clw, clh);
    n += push_line(&g_frame_arena, cx, tip, cx + hw, base, t, COL(c), clx, cly, clw, clh);
    return n;
}

static float git_mark_w(void) { return font_text_width(&g_menu_font, "M") + 10.0f * g_dpi_scale; }

static StrId git_file_tip(const GitMark *m) {
    unsigned f = m->flags;
    if (f & GSF_CONFLICT)  return STR_GIT_CONFLICT;
    if (f & GSF_WT_MOD)    return (f & GSF_IX_ADD) ? STR_GIT_ADDED_MOD : (f & GSF_IX_MOD) ? STR_GIT_PARTIAL : STR_GIT_MODIFIED;
    if (f & GSF_WT_DEL)    return STR_GIT_DELETED;
    if (f & GSF_IX_ADD)    return STR_GIT_ADDED;
    if (f & GSF_IX_MOD)    return STR_GIT_STAGED;
    if (f & GSF_UNTRACKED) return STR_GIT_UNTRACKED;
    return STR_GIT_DELETED;   // retire de l'index
}

// Compteurs non nuls d'un dossier ou du depot, une ligne d'infobulle chacun.
static void git_tip_counts(const GitCounts *g) {
    char b[24];
    if (g->n_conflict)  { snprintf(b, sizeof(b), "%u", g->n_conflict);  tooltip_row(tr(STR_GIT_N_CONFLICT), b); }
    if (g->n_mod)       { snprintf(b, sizeof(b), "%u", g->n_mod);       tooltip_row(tr(STR_GIT_N_MODIFIED), b); }
    if (g->n_del)       { snprintf(b, sizeof(b), "%u", g->n_del);       tooltip_row(tr(STR_GIT_N_DELETED), b); }
    if (g->n_staged)    { snprintf(b, sizeof(b), "%u", g->n_staged);    tooltip_row(tr(STR_GIT_N_STAGED), b); }
    if (g->n_untracked) { snprintf(b, sizeof(b), "%u", g->n_untracked); tooltip_row(tr(STR_GIT_N_UNTRACKED), b); }
}

// Marque d'une ligne dans [x, x + w) : lettre pour un fichier, point pour un dossier. Meme arene
// que le nom (meme passe de rendu). L'infobulle dit en mots ce que la lettre abrege.
static void emit_git_mark(const GitMark *m, const char *path, float x, float w, float y, float rh,
                          float ty, float cx, float cy, float cw, float ch) {
    Color c = git_color(m->color);
    if (m->kind == GM_FILE) {
        char s1[2] = { m->letter, 0 };
        float lw = font_text_width(&g_menu_font, s1);
        font_emit_text(&g_small_arena, &g_menu_font, s1, (float)(int)(x + (w - lw) * 0.5f + 0.5f), ty,
                       COL(c), cx, cy, cw, ch);
    } else {
        // 8 px (pair) : le bord n'est adouci que vers l'exterieur ; a 6 px, seuls les quatre coins
        // s'estompaient et le disque se lisait comme un carre.
        float d = (float)(2 * (int)(4.0f * g_dpi_scale + 0.5f));
        push_rect(&g_small_arena, (float)(int)(x + (w - d) * 0.5f + 0.5f), (float)(int)(y + (rh - d) * 0.5f + 0.5f),
                  d, d, COL(c), d * 0.5f, cx, cy, cw, ch);
    }
    if (g_mouse_x >= (int)x && g_mouse_x < (int)(x + w) && g_mouse_y >= (int)y && g_mouse_y < (int)(y + rh) &&
        !fc_hover_blocked()) {
        char key[1100];
        snprintf(key, sizeof(key), "git:%s", path);
        if (tooltip_hover(key, x, y + rh + 4.0f, TT_BELOW)) {
            if (m->kind == GM_FILE)            tooltip_row("Git", tr(git_file_tip(m)));
            else if (m->flags & GSF_UNTRACKED) tooltip_row("Git", tr(STR_GIT_NESTED));
            else                               git_tip_counts(&m->counts);
        }
    }
}

// Icone de branche dessinee en traits -- la police d'icones n'en a pas : un tronc portant deux
// commits, et une branche qui s'en detache vers un troisieme.
static int emit_branch_icon(float x, float y, float sz, Color c, float cw, float ch) {
    int n = 0;
    float s = sz / 16.0f, t = 1.3f * s, r = 2.1f * s;
    float ax = x + 4.5f * s, ay = y + 3.5f * s, by = y + 12.5f * s;   // tronc
    float bx = x + 11.5f * s, byy = y + 5.0f * s;                     // commit de la branche
    n += push_line(&g_frame_arena, ax, ay + r, ax, by - r, t, COL(c), 0, 0, cw, ch);
    n += push_line(&g_frame_arena, bx, byy + r, bx, byy + 3.2f * s, t, COL(c), 0, 0, cw, ch);
    n += push_line(&g_frame_arena, bx, byy + 3.2f * s, ax + 0.9f * s, by - r - 1.2f * s, t, COL(c), 0, 0, cw, ch);
    n += push_ring4(&g_frame_arena, ax - r, ay - r, 2.0f * r, 2.0f * r, COL(c), r, r, r, r, t, 0, 0, cw, ch);
    n += push_ring4(&g_frame_arena, ax - r, by - r, 2.0f * r, 2.0f * r, COL(c), r, r, r, r, t, 0, 0, cw, ch);
    n += push_ring4(&g_frame_arena, bx - r, byy - r, 2.0f * r, 2.0f * r, COL(c), r, r, r, r, t, 0, 0, cw, ch);
    return n;
}

// Roue d'un titre de colonne (calcul de tailles en cours) : centre juste apres le libelle qui
// finit en `lbl_end`, ou contre le bord droit `right` si la colonne est trop etroite -- le
// libelle est alors coupe AVANT elle (cf. header_spinner_clip), pas recouvert.
#define HDR_SPIN_R (5.0f * g_dpi_scale)
static float header_spinner_x(float lbl_end, float right) {
    float sx = lbl_end + 12.0f * g_dpi_scale, mx = right - 10.0f * g_dpi_scale - HDR_SPIN_R;   // clear du filet de colonne
    return sx < mx ? sx : mx;
}
static float header_spinner_clip(float sx, float x0, float w) {   // largeur laissee au libelle
    float lim = sx - HDR_SPIN_R - 4.0f * g_dpi_scale - x0;
    return lim < w ? lim : w;
}
static int header_spinner(const Theme *th, float sx, float cx, float cy, float cw) {
    return push_spinner(&g_frame_arena, sx, cy + ROW_H * 0.5f, HDR_SPIN_R, th->text_dim, (unsigned)GetTickCount64(),
                        cx, cy, cw, ROW_H);
}

// Case "--" d'un dossier dont le calcul est coupe (Dossiers | Fichiers, Taille) : un BOUTON.
// Survol : main + infobulle de la commande (Alt+R) ; clic : calcule ce dossier seul. Renvoie 1
// si la souris est dessus (l'appelant colore le "--").
static int dirstat_ask(Pane *pane, const FileList *fl, FileEntry *e, float x0, float x1,
                       float ry, float rh, const char *path) {
    int ei = (int)(e - pane->files.entries);
    if (e->size_ready || !e->is_dir || !pane->sizes_off || e->size_wanted || fl != &pane->files ||
        ei < 0 || ei >= pane->files.count)
        return 0;
    if (g_mouse_x < (int)x0 || g_mouse_x >= (int)x1 || g_mouse_y < (int)ry || g_mouse_y >= (int)(ry + rh) ||
        fc_hover_blocked())
        return 0;
    g_hover_link = 1;
    char key[1100];
    snprintf(key, sizeof(key), "dirstat:%s", path);
    if (tooltip_hover(key, x0, ry - 4.0f * g_dpi_scale, TT_ABOVE)) {
        char sc[40];
        command_shortcut_id("folder.stats", sc, (int)sizeof(sc));
        tooltip_cmd(tr(STR_TIP_CMD), tr(STR_CMDA_FOLDER_STATS), sc, NULL);
    }
    // L'en-tete (et sa roue) est deja dessine pour cette image : en demander une autre tout de suite.
    if (g_click) { size_demand(pane, (int)(pane - g_tabs), ei); g_click = 0; ui_wake_in(0.0); }
    return 1;
}

// Pastilles de categories (cf. SPILLS) d'UN panneau, de gauche a droite depuis x, sans depasser
// lim. Barre du bas en design explorateur ; rangee du titre en version web (web = 1 : plus
// grandes). draw = 0 : mesure seulement, rien dessine ni clique -- pour les caler a droite.
// Renvoie le nb de formes de l'arene de frame ; *x_end = bord droit de la derniere posee.
static int emit_scope_pills(const Theme *th, Pane *pn, float x, float y, float bh, float lim, int web, int draw,
                            float clx, float cly, float clw, float clh, float *x_end) {
    int count = 0;
    const float k = g_dpi_scale;
    float ppad = (web ? 13.0f : 10.0f) * k, gap = (web ? 6.0f : 5.0f) * k;
    float bx2 = x, last = x;
    float ty2 = y + (bh - g_menu_font.line_height) * 0.5f;
    // Tout ne tient pas : les pastilles ALLUMEES passent d'abord -- celle qui filtre la liste ne
    // doit jamais disparaitre, sinon on ne sait plus pourquoi des lignes manquent. L'ordre
    // d'affichage, lui, reste celui des categories.
    float pwv[SPILLS_N]; int shown[SPILLS_N];
    {
        float budget = lim - x;
        for (int pass = 0; pass < 2; pass++)
            for (int i = 0; i < SPILLS_N; i++) {
                if (pass == 0) { shown[i] = 0; pwv[i] = 0.0f; }
                if (pn->cat_count[i] <= 0) continue;     // absente du dossier : absente de la barre
                int on = (pn->scope_cats & SPILLS[i].bit) != 0;
                if (on != (pass == 0)) continue;
                char c0[16]; snprintf(c0, sizeof(c0), "%d", pn->cat_count[i]);
                pwv[i] = font_text_width(&g_menu_font, tr(SPILLS[i].lbl)) + font_text_width(&g_menu_font, c0)
                       + 2.0f * ppad + 2.0f * k;
                if (pwv[i] <= budget) { shown[i] = 1; budget -= pwv[i] + gap; }
            }
    }
    for (int i = 0; i < SPILLS_N; i++) {
        if (!shown[i]) continue;
        const char *lbl = tr(SPILLS[i].lbl);
        char cnt[16]; snprintf(cnt, sizeof(cnt), "%d", pn->cat_count[i]);
        float cw2 = font_text_width(&g_menu_font, cnt);
        float pw2 = pwv[i];
        last = bx2 + pw2;
        if (draw) {
            int on = (pn->scope_cats & SPILLS[i].bit) != 0;
            int hov2 = !fc_hover_blocked() && g_mouse_x >= (int)bx2 && g_mouse_x < (int)(bx2 + pw2) &&
                       g_mouse_y >= (int)y && g_mouse_y < (int)(y + bh);
            Color fillc = on ? th->accent : (hov2 ? theme_hover_fill(th) : th->panel);
            Color bordc = on ? th->accent : (Color){ th->text_faint.r, th->text_faint.g,
                                                     th->text_faint.b, hov2 ? 0.70f : 0.40f };
            count += push_rect(&g_frame_arena, bx2, y, pw2, bh, COL(bordc), bh * 0.5f, clx, cly, clw, clh);
            count += push_rect(&g_frame_arena, bx2 + 1.0f, y + 1.0f, pw2 - 2.0f, bh - 2.0f,
                               COL(fillc), bh * 0.5f - 1.0f, clx, cly, clw, clh);
            Color lc2 = on ? (Color){ 1, 1, 1, 1 } : (hov2 ? th->text : th->text_dim);
            Color cc2 = on ? (Color){ 1, 1, 1, 0.75f } : th->text_faint;
            // (petite police -> petite arene, rendue dans une autre passe : ces textes ne
            //  comptent PAS dans count, qui denombre l'arene de frame.)
            font_emit_text(&g_small_arena, &g_menu_font, lbl, bx2 + ppad, ty2, COL(lc2), clx, cly, clw, clh);
            font_emit_text(&g_small_arena, &g_menu_font, cnt, bx2 + pw2 - cw2 - ppad + 1.0f * k, ty2,
                           COL(cc2), clx, cly, clw, clh);
            if (hov2) g_hover_link = 1;
            if (hov2 && g_click) {
                // Clic = EXCLUSIF, Ctrl+clic = cumul -- meme geste que les pastilles des
                // panneaux de recherche. Recliquer la seule allumee eteint tout.
                if (g_click_ctrl) pn->scope_cats ^= SPILLS[i].bit;
                else pn->scope_cats = (pn->scope_cats == SPILLS[i].bit) ? 0u : SPILLS[i].bit;
                g_scope_rebuild = (int)(pn - g_tabs) + 1;
                g_click = 0; g_dirty = 1;
            }
        }
        bx2 += pw2 + gap;
    }
    if (x_end) *x_end = last;
    return count;
}

// Version web : dans la barre d'outils, entre le fil d'Ariane et le filtre, le bouton de TRI
// (colonne courante et sens ; clic = menu des colonnes) et la bascule Liste / Grille.
#define WEB_SORT_H (30.0f * g_dpi_scale)
static const char *web_sort_label(const Pane *pane) {
    static const StrId sl[6] = { STR_COL_NAME, STR_COL_TYPE, STR_COL_MODIFIED, STR_COL_SIZE,
                                 STR_COLH_DATECREATED, STR_COLH_DATEACCESSED };
    int sc = (int)pane->sort_col;
    return tr(sl[(sc < 0 || sc > 5) ? 0 : sc]);
}
static float web_sort_w(const Pane *pane) {
    const float k = g_dpi_scale;
    return 32.0f * k + font_text_width(&g_menu_font, web_sort_label(pane)) + 27.0f * k;
}
static float web_toggle_w(void) { return (2.0f * 30.0f + 3.0f * 3.0f) * g_dpi_scale; }
static float web_tools_w(const Pane *pane) {
    if (!g_web_ui || pane->is_thispc) return 0.0f;
    return web_sort_w(pane) + 8.0f * g_dpi_scale + web_toggle_w();
}
static int emit_web_tools(const Theme *th, Pane *pane, const PaneView *v, float x, float y, float h,
                          float clx, float cly, float clw, float clh, int w, int hh) {
    int count = 0;
    const float k = g_dpi_scale;
    if (pane->is_thispc) return 0;
    // --- Tri ---
    const char *slb = web_sort_label(pane);
    float slw = font_text_width(&g_menu_font, slb);
    float sbw = web_sort_w(pane), sbh = WEB_SORT_H, sbx = x, sby = y + (h - sbh) * 0.5f;
    int shov = !fc_hover_blocked() && g_mouse_x >= (int)sbx && g_mouse_x < (int)(sbx + sbw) &&
               g_mouse_y >= (int)sby && g_mouse_y < (int)(sby + sbh);
    count += push_rect(&g_frame_arena, sbx, sby, sbw, sbh, COL(th->separator), 10.0f * k, clx, cly, clw, clh);
    count += push_rect(&g_frame_arena, sbx + 1.0f, sby + 1.0f, sbw - 2.0f, sbh - 2.0f,
                       COL(shov ? th->base : th->panel), 10.0f * k - 1.0f, clx, cly, clw, clh);
    count += font_emit_icon_sized(&g_frame_arena, &g_font, 0xE8CBu, sbx + 10.0f * k, sby, 16.0f * k, sbh, 14.0f * k,
                                  COL(th->text_dim), clx, cly, clw, clh);
    font_emit_text(&g_small_arena, &g_menu_font, slb, sbx + 32.0f * k,
                   sby + (sbh - g_menu_font.line_height) * 0.5f, COL(th->text), clx, cly, clw, clh);
    count += push_sort_chevron(sbx + 32.0f * k + slw + 8.0f * k + 4.5f * k, sby + sbh * 0.5f,
                               pane->sort_desc, th->text_dim, clx, cly, clw, clh);
    if (shov) {
        g_hover_link = 1;
        if (!g_menu_open && tooltip_hover("web.sort", sbx, sby + sbh + 4.0f * k, TT_BELOW))   // (pas sur son menu)
            tooltip_cmd("", tr(STR_MENU_SORTBY), "", NULL);
        if (g_click) { g_click = 0; menu_open_for_sort(sbx, sby + sbh + 4.0f * k, w, hh); }
    }
    // --- Bascule Liste / Grille ---
    float bw = 30.0f * k, bh = 24.0f * k, gp = 3.0f * k;
    float gw = web_toggle_w(), gh = bh + 2.0f * gp;
    float gx = sbx + sbw + 8.0f * k, gy = y + (h - gh) * 0.5f;
    count += push_rect_outlined(&g_frame_arena, gx, gy, gw, gh, th->separator, th->base, 10.0f * k, clx, cly, clw, clh);
    for (int b = 0; b < 2; b++) {
        float bx = gx + gp + (float)b * (bw + gp), by = gy + gp;
        int on  = b == 0 ? (!v->is_grid && !v->is_miller && !v->is_treemap) : v->is_grid;
        int hov = !fc_hover_blocked() && g_mouse_x >= (int)bx && g_mouse_x < (int)(bx + bw) &&
                  g_mouse_y >= (int)by && g_mouse_y < (int)(by + bh);
        if (on || hov) {
            Color f = on ? th->panel : th->text;
            if (!on) f.a = 0.06f;
            count += push_rect(&g_frame_arena, bx, by, bw, bh, COL(f), 8.0f * k, clx, cly, clw, clh);
        }
        count += font_emit_icon_sized(&g_frame_arena, &g_font, b == 0 ? 0xE8FDu : 0xF0E2u, bx, by, bw, bh, 14.0f * k,
                                      COL(on ? th->accent : th->text_dim), bx, by, bw, bh);
        if (hov) {
            g_hover_link = 1;
            const char *cid = b == 0 ? "view.details" : "view.medium";
            if (tooltip_hover(cid, bx, by + bh + 4.0f * k, TT_BELOW)) {
                char sc[40];
                command_shortcut_id(cid, sc, (int)sizeof(sc));
                tooltip_cmd("", tr(b == 0 ? STR_VIEW_DETAILS : STR_VIEW_M), sc, NULL);
            }
            if (g_click) {
                g_click = 0;
                if (b == 0) { pane->view_zoom = 0; pane->miller = 0; pane->treemap = 0; }
                else if (!v->is_grid) { pane->view_zoom = 30; pane->miller = 0; pane->treemap = 0; }
                g_dirty = 1;
            }
        }
    }
    return count;
}

// Barre d'outils d'un panneau : precedent / suivant / remonter, fil d'Ariane, champ de filtre.
static int emit_pane_toolbar(const Theme *th, Pane *pane, const PaneView *v, int w, int h) {
    int count = 0;
    Box  *header = v->header;
    int   active = v->active;
    float tb_y = header->y;
    float tb_h = header->h;
    const float ds = g_dpi_scale;   // echelle de l'ecran : toute la barre la suit
    // Boutons JOINTIFS et hauts comme le champ de filtre : le glyphe reste petit, mais la zone
    // de clic couvre tout le groupe -- plus de trou de 3 px entre deux fleches, ni de bande
    // morte au-dessus et au-dessous d'un bouton de 20 px dans une barre de 42.
    float bw = 30.0f * ds, bh = 30.0f * ds, bgap = 0.0f;
    // Champ de filtre en PETITE police -> hauteur reduite.
    float field_h = g_menu_font.line_height + 8.0f * ds;
    float by = tb_y + (tb_h - bh) * 0.5f;
    float clx = header->clip_x, cly = header->clip_y, clw = header->clip_w, clh = header->clip_h;
    float ty_tb = tb_y + (tb_h - g_menu_font.line_height) * 0.5f;   // fil d'Ariane en petite police
    float bx = header->x;
    // Champ de filtre (recherche) aligne a droite de la barre d'outils ; le fil
    // d'Ariane s'arrete avant lui.
    // Champ de recherche DIMENSIONNE COMME UNE ZONE DE SAISIE, pas comme un bouton. Il etait
    // cale sur la hauteur du fil d'Ariane, donc aussi plat que lui : on ne voyait pas qu'on
    // pouvait y ecrire. Plus large et plus haut, il se lit comme ce qu'il est.
    float fb_w = header->w * 0.42f;
    if (fb_w > 320.0f * g_dpi_scale) fb_w = 320.0f * g_dpi_scale;
    if (fb_w < 110.0f * g_dpi_scale) fb_w = 110.0f * g_dpi_scale;
    float fb_h = field_h + 6.0f * g_dpi_scale;
    float fb_x = header->x + header->w - fb_w - 3.0f * ds;
    float fb_y = tb_y + (tb_h - fb_h) * 0.5f;
    // Version web : tri et bascule Liste/Grille juste avant le champ ; le reste s'arrete avant eux.
    float wtw = web_tools_w(pane);
    float fb_l = fb_x - (wtw > 0.0f ? wtw + 10.0f * ds : 0.0f);
    if (wtw > 0.0f && fb_l - header->x < 220.0f * ds) { wtw = 0.0f; fb_l = fb_x; }   // panneau etroit : le fil d'abord
    if (wtw > 0.0f)
        count += emit_web_tools(th, pane, v, fb_l + 4.0f * ds, tb_y, tb_h,
                                header->clip_x, header->clip_y, header->clip_w, header->clip_h, w, h);
    // Les boutons s'arretent AVANT le champ : dans un panneau etroit (grande echelle, ecran
    // scinde), ceux qui tomberaient dessous ne sont ni dessines ni cliquables -- un clic dans
    // le champ ne doit pas partir en "precedent".
    float tb_lim = fb_l - 4.0f * ds;
    // Fin separateur vertical entre groupes de boutons.
    #define TB_VSEP() do {                                                                     \
        Color _vs = th->text_faint; _vs.a = 0.35f;                                             \
        if (bx + 1.0f < tb_lim)                                                                \
            count += push_rect(&g_frame_arena, bx + 1.0f, by + (bh - 14.0f * ds) * 0.5f, 1.0f, 14.0f * ds, COL(_vs), 0, clx, cly, clw, clh); \
        bx += 4.0f * ds + bgap;                                                                \
    } while (0)

    int can_up = !pane->is_thispc && (int)strlen(pane->dir) > 3;   // "X:\" = racine, pas de parent ; "Ce PC" = sommet

    if (pane->back_n > 0 && bx + bw <= tb_lim) dnd_reg_rect(bx, by, bw, bh, 4, "::back");   // spring "revenir" pendant un drag
    if (bx + bw <= tb_lim && toolbar_button(th, bx, by, bw, bh, ICON_BACK,    pane->back_n > 0, clx, cly, clw, clh, &count)) g_nav_back = 1;
    bx += bw + bgap;
    if (bx + bw <= tb_lim && toolbar_button(th, bx, by, bw, bh, ICON_FORWARD, pane->fwd_n  > 0, clx, cly, clw, clh, &count)) g_nav_forward = 1;
    bx += bw + bgap;
    if (bx + bw <= tb_lim && toolbar_button(th, bx, by, bw, bh, ICON_UP,      can_up,           clx, cly, clw, clh, &count)) g_nav_up = 1;
    bx += bw + bgap;
    // Chevron "recents" : ouvre l'historique de navigation (pile precedent).
    if (bx + bw <= tb_lim && toolbar_button(th, bx, by, bw, bh, ICON_CHEVRON_DOWN, pane->back_n > 0, clx, cly, clw, clh, &count))
        menu_open_for_recent(pane, bx, by + bh + 3.0f * ds, w, h);
    bx += bw + bgap;

    TB_VSEP();   // | entre la navigation et cadenas/marque-page

    // (le cadenas a quitte cette barre pour le groupe du BAS A DROITE, colle au libelle du
    //  mode de vue : un cadenas isole entre "precedent" et "marque-page" ne pouvait rien
    //  vouloir dire, ses voisins parlant de navigation. A cote de "Details", il emprunte le
    //  mot qui est deja la.)

    // --- Bouton marque-page (a gauche du fil d'Ariane) : epingle/desepingle la page courante. ---
    // Bouton MARQUE-PAGE : ruban maison (contour = non epingle, plein = epingle), cf. helper.
    if (bx + bw <= tb_lim) {
        int bmk  = bookmark_find(pane->dir) >= 0;
        int bhov = g_mouse_x >= bx && g_mouse_x < bx + bw && g_mouse_y >= by && g_mouse_y < by + bh;
        if (bhov)
            count += push_rect(&g_frame_arena, bx, by, bw, bh, COL(theme_hover_fill(th)), 4.0f * ds, clx, cly, clw, clh);
        Color ink = th->text_faint;                                    // gris moyen #909293
        Color bg  = bhov ? theme_hover_fill(th) : th->panel;           // fond sous le ruban (encoche du plein)
        count += draw_bookmark_ribbon(bx + bw * 0.5f, by + bh * 0.5f, bmk, ink, bg, clx, cly, clw, clh);
        if (bhov && (g_click || g_dblclick) && pane->dir[0]) { bookmark_toggle(pane->dir); settings_mark_dirty(); }
    }
    bx += bw + bgap;

    TB_VSEP();   // | entre cadenas/marque-page et le fil d'Ariane
    bx += 4.0f * ds;
    #undef TB_VSEP

    float bc_right = fb_l - 34.0f * ds;   // reserve le bouton "..." (20px) + marges a droite du fil
    float bcx = bx;
    const char *p = pane->dir;
    int rendered_any = 0;
    float seg_pad = (g_web_ui ? 10.0f : 6.0f) * ds;         // padding interne d'un segment (pastille)
    float pill_h  = field_h + (g_web_ui ? 5.0f : 1.0f) * ds; // pastille de survol d'un segment (~24px)
    float pill_y  = tb_y + (tb_h - pill_h) * 0.5f + 1.5f * ds;   // 1px sous l'axe
    // Fil d'Ariane NU : pas de boite/conteneur, PETITE police, segments
    // gris clair et element COURANT plus fonce.
    Color seg_dim  = th->text_faint;                   // segments non courants (~#909293)
    Color seg_cur  = { th->text.r * 0.6f + th->text_dim.r * 0.4f, th->text.g * 0.6f + th->text_dim.g * 0.4f,
                       th->text.b * 0.6f + th->text_dim.b * 0.4f, 1.0f };   // courant (~#3E3F40)
    // Version web : chaque segment est une PASTILLE visible au repos (fond doux), le courant
    // en accent -- le chemin se lit comme une suite de boutons, pas comme du texte.
    if (g_web_ui) { seg_dim = th->text_dim; seg_cur = th->accent; }
    const float bc_r = g_web_ui ? pill_h * 0.5f : 8.0f * ds;   // arrondi des pastilles
    #define BC_WEB_PILL(X, W, CUR) do { if (g_web_ui)                                                      count += push_rect(&g_frame_arena, (X) + 2.0f * ds, pill_y, (W) - 2.0f * ds, pill_h,                                      COL((CUR) ? th->accent_dim : th->base), pill_h * 0.5f,                                             bx, tb_y, bc_right - bx, tb_h + 2.0f); } while (0)

    // UNE COLLECTION PREND LA PLACE DU FIL D'ARIANE. Elle n'a pas de chemin -- ce n'est pas un
    // endroit du disque -- et en fabriquer un mentirait sur ce qu'on regarde. La pastille dit
    // donc son nom, dans la meme forme que celle de la portee du listing : c'est deja la forme
    // qui signifie "ceci n'est pas un dossier", et elle ne se tape pas comme un chemin.
    //
    // La RECLIQUER en sort. Ce n'est qu'un raccourci vers "precedent" : la collection est une
    // destination de l'historique comme une autre, donc les fleches, les onglets et la session
    // la traitent sans rien savoir d'elle.
    // La CORBEILLE prend la meme pastille : elle n'est pas davantage un endroit du disque.
    int col_here = col_path_id(pane->dir);
    int bin_here = strcmp(pane->dir, BIN_PATH) == 0;
    if (col_here >= 0 || bin_here) {
        char lbl[COL_NAME_MAX + 8];
        {   // abregee si le panneau est etroit, comme les segments du fil
            char full[COL_NAME_MAX + 8];
            snprintf(full, sizeof(full), "%s", bin_here ? tr(STR_FOLDER_RECYCLEBIN) : col_name(col_here));
            fit_text(&g_menu_font, lbl, sizeof(lbl), full, bc_right - bcx - 2.0f * seg_pad - 18.0f * ds);
        }
        float sw = font_text_width(&g_menu_font, lbl);
        float pw = seg_pad + 16.0f * ds + sw + seg_pad;
        int hov = !g_bcpop_open && g_mouse_y >= tb_y && g_mouse_y < tb_y + tb_h &&
                  g_mouse_x >= bcx && g_mouse_x < bcx + pw && bcx < bc_right && g_mouse_x < bc_right;
        Color fill = th->accent; fill.a = hov ? 0.30f : 0.18f;
        count += push_rect(&g_frame_arena, bcx + 2.0f * ds, pill_y, pw, pill_h, COL(fill), 8.0f * ds,
                           bx, tb_y, bc_right - bx, tb_h + 2.0f);
        count += font_emit_icon_sized(&g_frame_arena, &g_font, bin_here ? ICON_TRASH : ICON_TAG,
                                      bcx + seg_pad, pill_y, 14.0f * ds, pill_h, 11.0f * ds,
                                      COL(th->accent), bx, tb_y, bc_right - bx, tb_h + 2.0f);
        font_emit_text(&g_small_arena, &g_menu_font, lbl, bcx + seg_pad + 16.0f * ds, ty_tb,
                       COL(th->accent), bx, tb_y, bc_right - bx, tb_h);
        if (hov) g_hover_link = 1;
        if (hov && g_click) { g_click = 0; g_col_back_req = 1; }
        bcx += pw;
        rendered_any = 1;
    }
    // Racine "Ce PC" : TOUJOURS rendue (vue virtuelle OU chemin de lecteur). ACTIVE (foncee)
    // quand on est SUR la vue "Ce PC" ; le trail (crumb) continue derriere, en gris -- ainsi
    // remonter jusqu'a "Ce PC" ne fait pas disparaitre le fil.
    {
    // Racine "Ce PC" devant un chemin de lecteur LOCAL ("X:\..."). Cliquable -> vue "Ce PC".
    // (Plus tard les emplacements reseau auront une autre racine : le fil d'Ariane distinguera.)
    int bc_root_open = 0;
            if (col_here < 0 && !bin_here && (pane->is_thispc || (p[0] && p[1] == ':'))) {
        const char *root = tr(STR_SIDEBAR_DRIVES);
        float sw = font_text_width(&g_menu_font, root);
        float pw = seg_pad + sw + seg_pad;
        int has_next = !pane->is_thispc || (g_breadcrumbs && pane->crumb[0]);   // un chemin suivra-t-il ?
        float chevw = has_next ? (font_text_width(&g_menu_font, "\xE2\x80\xBA") + 8.0f * ds) : 0.0f;
        int in_y = !g_bcpop_open && g_mouse_y >= tb_y && g_mouse_y < tb_y + tb_h && bcx < bc_right && g_mouse_x < bc_right;
        int hovA = in_y && g_mouse_x >= bcx && g_mouse_x < bcx + pw;
        int hovB = in_y && has_next && g_mouse_x >= bcx + pw && g_mouse_x < bcx + pw + chevw;
        int is_open = g_bcpop_open && _stricmp(bcpop_dir(), THISPC_PATH) == 0;
        if (!is_open && !hovA && !hovB) BC_WEB_PILL(bcx, pw, pane->is_thispc);
        if (is_open) {   // pastille chevron decalee de +2px a droite
            count += push_rect(&g_frame_arena, bcx + 2.0f * ds, pill_y, pw + chevw, pill_h,
                               COL(th->accent), bc_r, bx, tb_y, bc_right - bx, tb_h + 2.0f);
        } else if (hovA) {   // memes bords que la pastille chevron : gauche a texte-5, pas de saut
            count += push_rect(&g_frame_arena, bcx + 2.0f * ds, pill_y, pw - 2.0f * ds, pill_h,
                               COL(theme_hover_fill(th)), bc_r, bx, tb_y, bc_right - bx, tb_h + 2.0f);  // fond de survol, sans contour
        } else if (hovB) {
            count += push_rect(&g_frame_arena, bcx + 2.0f * ds, pill_y, pw + chevw, pill_h,
                               COL(theme_hover_fill(th)), bc_r, bx, tb_y, bc_right - bx, tb_h + 2.0f);
        }
        Color rc2 = is_open ? (Color){ 1, 1, 1, 1 } : (pane->is_thispc ? seg_cur : seg_dim);
        font_emit_text(&g_small_arena, &g_menu_font, root, bcx + seg_pad, ty_tb,
                       COL(rc2), bx, tb_y, bc_right - bx, tb_h);
        if (hovA && g_click) snprintf(g_nav_path, sizeof(g_nav_path), "%s", THISPC_PATH);
        if (hovB && g_click && !g_bcpop_open) {
            bcpop_open_for(THISPC_PATH, bcx, tb_y + tb_h + 4.0f * ds);
            g_click = 0;
        }
        bc_root_open = is_open;
        bcx += pw;
        rendered_any = 1;
    }
    // Fil d'Ariane PERSISTANT : on itere sur pane->crumb (le chemin le plus
    // profond visite), pas sur pane->dir. Le segment ACTIF (== dir) est fonce ; TOUS les
    // autres (ancetres ET descendants restes affiches) sont gris.
    {
    int bc_prev_open = bc_root_open;   // le segment precedent a-t-il son dropdown ouvert ? (chevron v blanc)
    // Reglage "Fil d'Ariane du chemin" : desactive, on n'itere que sur le dossier COURANT,
    // donc les sous-dossiers deja visites ne restent plus affiches en grise derriere lui.
    // Une collection ne parcourt AUCUN segment : la pastille au-dessus dit tout, et le
    // trail memorise (crumb) est celui du dernier vrai dossier -- l'afficher derriere le
    // nom de la collection donnerait a croire qu'on est encore quelque part sur le disque.
    const char *trail = (col_here >= 0 || bin_here) ? ""
                      : (g_breadcrumbs && pane->crumb[0]) ? pane->crumb
                                                         : (pane->is_thispc ? "" : pane->dir);
    p = trail;                                         // itere sur le TRAIL (la racine est deja rendue)
    size_t dirlen = strlen(pane->dir);
    while (dirlen > 3 && pane->dir[dirlen - 1] == '\\') dirlen--;   // normalise (pas de \ final, sauf racine)
    while (*p && bcx < bc_right) {
        const char *q = p;
        while (*q && *q != '\\') q++;
        int sl = (int)(q - p);
        if (sl > 0) {
            if (rendered_any) {                        // chevron separateur (zone de survol B du segment PRECEDENT)
                // Chevron DESSINE (2 segments SDF) au gabarit : trait fin ~1px,
                // ~4px de large x ~8px de haut (le glyphe de fonte etait trop petit).
                float sepw = font_text_width(&g_menu_font, "\xE2\x80\xBA");
                float cxx = bcx + 4.0f * ds + sepw * 0.5f;
                float cyy = tb_y + tb_h * 0.5f + 2.0f * ds;             // centre du chevron (legerement sous l'axe)
                float cdx = 1.2f * g_dpi_scale, cdy = 2.7f * g_dpi_scale, ct = 0.85f * g_dpi_scale;
                Color cc = bc_prev_open ? (Color){ 1, 1, 1, 1 } : th->text_faint;
                if (bc_prev_open) {   // dropdown ouvert sur le segment d'avant : v BAS et BLANC (meme gabarit tourne)
                    push_line(&g_small_arena, cxx - cdy, cyy - cdx, cxx, cyy + cdx, ct,
                              cc.r, cc.g, cc.b, cc.a, bx, tb_y, bc_right - bx, tb_h);
                    push_line(&g_small_arena, cxx, cyy + cdx, cxx + cdy, cyy - cdx, ct,
                              cc.r, cc.g, cc.b, cc.a, bx, tb_y, bc_right - bx, tb_h);
                } else {              // chevron droit ">"
                    push_line(&g_small_arena, cxx - cdx, cyy - cdy, cxx + cdx, cyy, ct,
                              cc.r, cc.g, cc.b, cc.a, bx, tb_y, bc_right - bx, tb_h);
                    push_line(&g_small_arena, cxx + cdx, cyy, cxx - cdx, cyy + cdy, ct,
                              cc.r, cc.g, cc.b, cc.a, bx, tb_y, bc_right - bx, tb_h);
                }
                bcx += sepw + 8.0f * ds;   // 10px de part et d'autre du chevron
            }
            char seg[260];
            int cpy = sl < 259 ? sl : 259;
            memcpy(seg, p, (size_t)cpy); seg[cpy] = 0;

            char target[1024];
            size_t cut = (size_t)(q - trail);
            memcpy(target, trail, cut); target[cut] = 0;
            size_t tl = strlen(target);
            if (tl >= 2 && target[tl - 1] == ':') { target[tl] = '\\'; target[tl + 1] = 0; tl++; }

            // Racine de lecteur -> nom convivial "Disque local (C:)" ; dossier connu -> son
            // nom dans la langue ("Telechargements", la ou le disque dit "Downloads").
            char dlbl[80];
            const char *segtxt = (places_drive_label(target, dlbl, sizeof(dlbl)) ||
                                  places_known_label(target, dlbl, sizeof(dlbl)) ||
                                  mtp_label(target, dlbl, sizeof(dlbl))) ? dlbl : seg;
            // Reglage "Chemins compacts" : les segments longs sont tronques avec une
            // ellipse. On le fait ICI, avant la mesure : la largeur du libelle pilote
            // toute la geometrie de la pastille (survol, chevron, clic), qui reste donc
            // coherente avec ce qui est reellement affiche. Le chemin CIBLE d'un clic
            // (`target`) n'est pas touche -- seul l'affichage raccourcit.
            char segshort[260];
            if (g_compact_paths) {
                ellide_menu(segshort, sizeof(segshort), segtxt, BC_SEG_MAXW);
                segtxt = segshort;
            }
            // Le segment qui DEPASSE le bord du fil s'abrege au lieu d'etre coupe par le clip
            // ("Pr"). Fait avant la mesure, comme l'abreviation ci-dessus : survol et clic
            // portent sur ce qui est affiche.
            // C'est le DERNIER segment dessine : le suivant n'aurait plus de place, et son
            // chevron seul se lisait "› ›".
            char segfit[260];
            int seg_last = 0;
            {
                float avail = bc_right - bcx - 2.0f * seg_pad;
                if (font_text_width(&g_menu_font, segtxt) > avail) {
                    fit_text(&g_menu_font, segfit, sizeof(segfit), segtxt, avail);
                    if (!segfit[0]) snprintf(segfit, sizeof(segfit), "...");
                    segtxt = segfit;
                    seg_last = 1;
                }
            }
            float sw = font_text_width(&g_menu_font, segtxt);

            // Segment ACTIF = celui dont le chemin (normalise) est le dossier courant.
            size_t ntl = tl; while (ntl > 3 && target[ntl - 1] == '\\') ntl--;
            int is_active = (ntl == dirlen && _strnicmp(target, pane->dir, ntl) == 0);

            float pw = seg_pad + sw + seg_pad;          // largeur de la pastille (texte + padding)
            // Deux zones de survol : A = le segment seul (clic = naviguer) ;
            // B = le CHEVRON qui suit, pastille elargie segment+chevron (clic = dropdown, phase 2).
            const char *rest = q; if (*rest == '\\') rest++;
            int has_next = (*rest != 0);
            float chevw = has_next ? (font_text_width(&g_menu_font, "\xE2\x80\xBA") + 8.0f * ds) : 0.0f;
            int in_y  = !g_bcpop_open && g_mouse_y >= tb_y && g_mouse_y < tb_y + tb_h && bcx < bc_right && g_mouse_x < bc_right;
            int hovA  = in_y && g_mouse_x >= bcx && g_mouse_x < bcx + pw;
            int hovB  = in_y && has_next && g_mouse_x >= bcx + pw && g_mouse_x < bcx + pw + chevw;
            // Dropdown OUVERT pour CE segment : pastille ACCENT pleine (texte + chevron blancs).
            int is_open = g_bcpop_open && !bcpop_path_mode() && has_next && _stricmp(bcpop_dir(), target) == 0;
            if (!is_open && !hovA && !hovB) BC_WEB_PILL(bcx, pw, is_active);
            if (is_open) {   // pastille chevron decalee de +2px a droite
                count += push_rect(&g_frame_arena, bcx + 2.0f * ds, pill_y, pw + chevw, pill_h,
                                   COL(th->accent), bc_r, bx, tb_y, bc_right - bx, tb_h + 2.0f);
            } else if (hovA) {   // memes bords que la pastille chevron : gauche a texte-5, pas de saut
                count += push_rect(&g_frame_arena, bcx + 2.0f * ds, pill_y, pw - 2.0f * ds, pill_h,
                                   COL(theme_hover_fill(th)), bc_r, bx, tb_y, bc_right - bx, tb_h + 2.0f);  // fond de survol, sans contour
            } else if (hovB) {
                // pastille elargie : segment + chevron (curseur STANDARD)
                count += push_rect(&g_frame_arena, bcx + 2.0f * ds, pill_y, pw + chevw, pill_h,
                                   COL(theme_hover_fill(th)), bc_r, bx, tb_y, bc_right - bx, tb_h + 2.0f);
            }
            dnd_reg_rect(bcx + 2.0f * ds, pill_y, pw, pill_h, 3, target);   // segment = cible du drag
            Color c = is_open ? (Color){ 1, 1, 1, 1 } : (is_active ? seg_cur : seg_dim);
            font_emit_text(&g_small_arena, &g_menu_font, segtxt, bcx + seg_pad, ty_tb,
                           COL(c), bx, tb_y, bc_right - bx, tb_h);
            if (hovA && g_click) {
                if (is_active && !g_bcpop_open) {   // segment ACTIF : popup chemin, pas de navigation
                    bcpop_open_path(pane->dir, bx, tb_y + tb_h + 4.0f * ds);
                    g_click = 0;
                } else if (!is_active) snprintf(g_nav_path, sizeof(g_nav_path), "%s", target);
            }
            if (hovB && g_click && !g_bcpop_open) {   // clic sur le chevron -> dropdown du dossier
                bcpop_open_for(target, bcx, tb_y + tb_h + 4.0f * ds);
                g_click = 0;   // consomme (rien d'autre ne doit reagir)
            }
            bc_prev_open = is_open;   // le chevron (dessine a l'iteration suivante) devient un v BLANC
            bcx += pw;
            rendered_any = 1;
            if (seg_last) break;
        }
        p = q; if (*p == '\\') p++;
    }
    }
    }

    #undef BC_WEB_PILL
    // --- Zone "continuite" : l'espace libre a DROITE du fil d'Ariane est
    //     cliquable. Survol = longue pastille arrondie ; clic = popup CHEMIN du dossier
    //     courant (le meme que le clic sur le segment actif). Puis le bouton "...", qui
    //     ouvre le popup d'options du chemin.
    {
        float dots_w = 20.0f * ds;
        float dots_x = fb_l - 8.0f * ds - dots_w;

        // PASTILLE DE PORTEE, juste apres le dernier segment.
        //
        // La vue a plat n'est pas un mode d'affichage de plus : Details, Liste et Icones
        // disent COMMENT les lignes sont dessinees, la portee dit LESQUELLES existent. Elle
        // vit donc dans le fil d'Ariane, qui dit deja ou l'on est -- la profondeur a laquelle
        // on regarde est une propriete de "ou l'on est".
        //
        // Et surtout : c'est un etat qu'on ne doit PAS pouvoir oublier. A plat, un Ctrl+A
        // suivi de Suppr efface une arborescence entiere alors qu'on croyait vider un
        // dossier. Un bouton range ailleurs se clique et s'oublie ; ici, l'etat est ecrit
        // au bout du chemin, dans la phrase meme qui dit ce qu'on regarde.
        float pill_x1 = bcx + 4.0f * ds;
        {
            int flat = pane->search_mode;
            const char *lbl = tr(flat ? STR_SCOPE_FLAT : STR_SCOPE_FOLDER);
            float lw2 = font_text_width(&g_menu_font, lbl);
            float pw2 = lw2 + 20.0f * g_dpi_scale;
            float px2 = bcx + 8.0f * g_dpi_scale;
            float ph2 = pill_h - 4.0f * ds, py2 = pill_y + 2.0f * ds;
            if (px2 + pw2 < dots_x - 8.0f * ds) {          // pas la place : la pastille s'efface
                int phov = g_mouse_x >= (int)px2 && g_mouse_x < (int)(px2 + pw2) &&
                           g_mouse_y >= (int)py2 && g_mouse_y < (int)(py2 + ph2);
                // Au repos elle porte un CONTOUR : sans lui, un mot pose dans une barre se lit
                // comme une etiquette, pas comme une commande. C'est le contour qui dit
                // "ceci se clique", et le fond ne fait que dire dans quel etat on est.
                Color pb = flat ? th->accent : (phov ? theme_hover_fill(th) : th->panel);
                Color pbd = flat ? th->accent : (Color){ th->text_faint.r, th->text_faint.g,
                                                         th->text_faint.b, phov ? 0.75f : 0.45f };
                count += push_rect(&g_frame_arena, px2, py2, pw2, ph2, COL(pbd), ph2 * 0.5f,
                                   bx, tb_y, fb_l - bx, tb_h + 2.0f);
                count += push_rect(&g_frame_arena, px2 + 1.0f, py2 + 1.0f, pw2 - 2.0f, ph2 - 2.0f,
                                   COL(pb), ph2 * 0.5f - 1.0f, bx, tb_y, fb_l - bx, tb_h + 2.0f);
                Color pc = flat ? (Color){ 1, 1, 1, 1 } : (phov ? th->text : th->text_dim);
                // PAS de "count +=" : count denombre les formes de l'ARENE DE FRAME, et ce
                // texte-ci vit dans la petite arene, rendue dans une autre passe. Le compter
                // ici ferait lire au moteur autant de Shape de trop apres la fin du tableau.
                // Les segments du fil d'Ariane, juste au-dessus, ne le comptent pas non plus.
                font_emit_text(&g_small_arena, &g_menu_font, lbl,
                                        px2 + (pw2 - lw2) * 0.5f,
                                        py2 + (ph2 - g_menu_font.line_height) * 0.5f,
                                        COL(pc), bx, tb_y, fb_l - bx, tb_h + 2.0f);
                if (phov) g_hover_link = 1;
                if (phov && g_click) {
                    g_search_toggle = (int)(pane - g_tabs);   // meme bascule que le bouton du
                    g_click = 0; g_dirty = 1;                 // champ : un seul etat, deux portes
                }
                pill_x1 = px2 + pw2 + 4.0f * ds;
            }
        }

        float zx0 = pill_x1, zx1 = dots_x - 6.0f * ds;
        if (zx1 > zx0 + 8.0f * ds) {
            int zhov = !g_bcpop_open && g_mouse_x >= (int)zx0 && g_mouse_x < (int)zx1 &&
                       g_mouse_y >= tb_y && g_mouse_y < tb_y + tb_h;
            if (zhov) {
                count += push_rect(&g_frame_arena, zx0, pill_y, zx1 - zx0, pill_h,
                                   COL(theme_hover_fill(th)), pill_h * 0.5f, bx, tb_y, fb_l - bx, tb_h + 2.0f);
                if (g_click) {
                    bcpop_open_path(pane->dir, bx, tb_y + tb_h + 4.0f * ds);
                    g_click = 0;
                }
            }
        }
        // Bouton "..." (3 points VERTICAUX dessines main : nets a cette taille).
        float dcx = dots_x + dots_w * 0.5f, dcy = tb_y + tb_h * 0.5f;
        int dhov = !g_bcpop_open && g_mouse_x >= (int)dots_x && g_mouse_x < (int)(dots_x + dots_w) &&
                   g_mouse_y >= tb_y && g_mouse_y < tb_y + tb_h;
        if (dhov)
            count += push_rect(&g_frame_arena, dots_x, pill_y, dots_w, pill_h,
                               COL(theme_hover_fill(th)), 5.0f * ds, bx, tb_y, fb_l - bx, tb_h + 2.0f);
        Color dc2 = th->text_dim;
        for (int d = 0; d < 3; d++) {
            float dy = dcy + ((float)d - 1.0f) * 4.0f * ds;
            count += push_rect(&g_frame_arena, dcx - 1.0f * ds, dy - 1.0f * ds, 2.0f * ds, 2.0f * ds, COL(dc2), 1.0f * ds,
                               bx, tb_y, fb_l - bx, tb_h + 2.0f);
        }
        if (dhov && g_click) {
            g_path_anchor_x = bx;                    // meme ancre que l'editeur de chemin
            g_path_anchor_y = tb_y + tb_h + 4.0f * ds;    // ouvert par un clic dans la barre
            menu_open_for_path(pane, dots_x, tb_y + tb_h + 4.0f * ds, w, h);
            g_click = 0;
        }
    }

    // --- Champ de filtre/recherche : plat au repos (loupe + placeholder), cadre en
    //     edition. A droite, un bouton bascule "recherche dans les sous-dossiers". ---
    int fediting = active && g_filter_editing;

    // Bouton bascule (a droite, dans le champ).
    float tbtn = fb_h - 8.0f * ds;
    float tbx  = fb_x + fb_w - tbtn - 4.0f * ds;
    float tby  = fb_y + (fb_h - tbtn) * 0.5f;
    int thov = g_mouse_x >= tbx && g_mouse_x < tbx + tbtn &&
               g_mouse_y >= tby && g_mouse_y < tby + tbtn;
    // Pas de bouton de filtres ICI : ce champ filtre ce qui est deja a l'ecran, et il n'a
    // pas la place d'exposer des options sans devenir illisible. Les filtres vivent la ou il
    // y a de l'espace et ou la recherche est le sujet -- le panneau Aller a, et le popup du
    // fil d'Ariane. Les mots-cles tapes a la main, eux, marchent partout.
    float qbx  = tbx;   // le champ s'arrete au meme endroit qu'avant le bouton
    int   qhov = 0;

    int fhov = g_mouse_x >= fb_x && g_mouse_x < fb_x + fb_w &&
               g_mouse_y >= fb_y && g_mouse_y < fb_y + fb_h;
    if (fhov && !thov) g_hover_text = 1;
    if (thov)          g_hover_link = 1;

    // Contour arrondi : gris clair tres leger au repos, accent + fond net en edition.
    float fr = 6.0f * ds, bw2 = fediting ? 1.5f : 1.0f;
    Color border = th->accent, fill = th->base;
    if (!fediting) {
        border = th->text_faint; border.a = 0.40f;   // contour discret
        fill   = th->panel;                          // interieur = fond du panneau (parait vide)
    }
    count += push_rect(&g_frame_arena, fb_x, fb_y, fb_w, fb_h, COL(border), fr, clx, cly, clw, clh);
    count += push_rect(&g_frame_arena, fb_x + bw2, fb_y + bw2, fb_w - 2 * bw2, fb_h - 2 * bw2,
                       COL(fill), fr - bw2, clx, cly, clw, clh);
    Color holebg = fediting ? th->base : th->panel;  // fond derriere la loupe

    // Loupe a gauche (glyphe vectoriel net, comme le Go To).
    (void)holebg;
    float isz = fb_h * 0.52f, ix = fb_x + 9.0f * ds;
    count += font_emit_icon_sized(&g_frame_arena, &g_font, ICON_M_SEARCH, ix, fb_y, isz + 4.0f * ds, fb_h, isz,
                                  COL(th->text_faint), clx, cly, clw, clh);

    float ftx = ix + isz + 7.0f * ds;
    float fcw = (qbx - 6.0f * ds) - ftx;
    // Texte, selection et curseur. Champ vide : l'invite reste affichee MEME en edition --
    // c'est elle qui dit le mode, Filtrer ou Rechercher. L'etat d'edition partage
    // (g_filter_ef) n'appartient qu'au panneau qui edite : les autres montrent le debut de
    // leur texte.
    {
        char fph[64]; const char *phs;
        if (pane->search_mode) {
            phs = tr(STR_SEARCH_PLACEHOLDER);
        } else {                       // "Filtrer N fichiers" : N = total d'elements du dossier
            snprintf(fph, sizeof(fph), tr(STR_FILTER_PLACEHOLDER), pane->files.count);
            phs = fph;
        }
        // Champ etroit : l'invite s'abrege ("Filtrer 25..."), ou disparait -- la loupe dit
        // encore ce qu'est le champ. Coupee net, elle se lisait "Filtrer 25 fichi".
        char phfit[64];
        fit_text(&g_menu_font, phfit, sizeof(phfit), phs, fcw);
        phs = phfit;
        EditField idle = { 0 };
        field_text(&g_small_arena, &g_menu_font, th, fediting ? &g_filter_ef : &idle, pane->filter_input,
                   phs, ftx, fb_y, fcw, fb_h, fediting ? FIELD_FOCUS : 0, 1.0f, clx, cly, clw, clh, NULL);
    }

    // Dessin du bouton bascule (fond si actif/survole, icone arborescence).
    if (pane->search_mode || thov) {
        Color tb = pane->search_mode ? th->accent_dim : th->hover;
        count += push_rect(&g_frame_arena, tbx, tby, tbtn, tbtn, COL(tb), 4.0f * ds, clx, cly, clw, clh);
    }
    {
        Color tic = pane->search_mode ? th->accent : th->text_faint;
        float tisz = tbtn * 0.60f;
        count += push_tree_icon(&g_frame_arena, tbx + (tbtn - tisz * 0.7f) * 0.5f,
                                tby + (tbtn - tisz) * 0.5f, tisz, tic, clx, cly, clw, clh);
    }
    if (thov && tooltip_hover("filter.subfolders", tbx, tby + tbtn + 4.0f * ds, TT_BELOW)) {
        char sc[40];   // le raccourci vivant (remappable), comme partout
        command_shortcut_id("search.subfolders", sc, (int)sizeof(sc));
        tooltip_cmd("", tr(STR_PATH_SUBFOLDERS), sc, NULL);
    }

    if (g_click && thov) {                       // bascule du mode : NE focalise PAS le champ
        g_search_toggle = (int)(pane - g_tabs);  // (placeholder visible = on voit le mode).
        g_filter_editing = 0;                    // jamais d'edition au clic toggle (placeholder reste visible)
        g_click = 0;                             // consomme : pas de re-traitement ailleurs
        g_dirty = 1;                             // DIFFERE : cancel_search ne doit pas tourner
    } else if (g_dblclick && fhov && !thov && !qhov) {   // double-clic SUR LE CHAMP (jamais sur un bouton :
        g_filter_editing = 1;                    // un double-clic sur le toggle focalisait le champ par erreur)
        ef_click_word(&g_filter_ef, &g_menu_font, pane->filter_input, g_mouse_x - ftx);
    } else if (g_click && fhov && !thov && !qhov) {      // clic SUR LE CHAMP (pas un bouton) -> editer + curseur
        g_filter_editing = 1;
        ef_click(&g_filter_ef, &g_menu_font, pane->filter_input, g_mouse_x - ftx);
    } else if (g_filter_ef.drag && fediting) {   // glissement en cours (bouton maintenu)
        ef_drag_to(&g_filter_ef, &g_menu_font, pane->filter_input, g_mouse_x - ftx);
    }
    return count;
}

// Vue "Ce PC" : liste des lecteurs (icone + nom + barre de remplissage + espace).
static int emit_thispc_view(const Theme *th, Pane *pane, const PaneView *v, int w, int h) {
    int count = 0;
    float clx = v->list_x, cly = v->list_y, clw = v->inner_w, clh = v->list_h;
    // Largeur de tuile FIXE (icone + nom + barre + texte), pas toute la largeur du panneau :
    // la zone de survol/clic colle ainsi a l'apparence visuelle (facon natif).
    const float k = g_dpi_scale;
    float x = v->list_x + 4.0f * k, tile_w = THISPC_TILE_W, tile_h = THISPC_TILE_H;
    if (tile_w > v->inner_w - 10.0f * g_dpi_scale) tile_w = v->inner_w - 10.0f * g_dpi_scale;
    float y = v->list_y + 6.0f * g_dpi_scale - pane->scroll_y;
    // Titre de section.
    font_emit_text(&g_small_arena, &g_menu_font, "Périphériques et lecteurs",
                   x + 8.0f * k, y, COL(th->text_dim), clx, cly, clw, clh);
    y += g_menu_font.line_height + 10.0f * g_dpi_scale;

    // Barre de defilement, meme traitement que la barre laterale (style CARTE, posee sur les
    // tuiles). Le pouce commun des listes est court-circuite ici (has_bar = 0).
    scroll_draw(&g_frame_arena, th, &SCROLL_CARD, &pane->sv, 1.0f, clx, cly, clw, clh, &count);

    int nplaces; const Place *pls = places_list(&nplaces);
    int di = 0, hit_tile = 0, rclick_done = 0;   // di = rang du lecteur (sert d'indice de selection)
    for (int i = 0; i < nplaces; i++) {
        const Place *e = &pls[i];
        if (!e->is_drive) continue;
        int hov = g_mouse_x >= x && g_mouse_x < x + tile_w &&
                  g_mouse_y >= y && g_mouse_y < y + tile_h &&
                  g_mouse_y >= cly && g_mouse_y < cly + clh &&
                  !fc_hover_blocked();
        int is_sel   = (pane->anchor   == di);   // SELECTIONNE -> carte pleine (persiste, comme un fichier)
        int is_focus = (pane->selected == di);   // FOCUS seul -> anneau (apres un clic dans le vide)
        if (hov && g_click)    { pane->selected = di; pane->anchor = di; hit_tile = 1; }  // selectionne + focus
        if (hov && g_rclick)   { pane->selected = di; pane->anchor = di;                  // clic droit -> selectionne + menu du lecteur
                                 menu_open_for_drive(e->path, 1, w, h); rclick_done = 1; }
        if (hov && g_dblclick) snprintf(g_nav_path, sizeof(g_nav_path), "%s", e->path);
        float rr = 8.0f * k;
        if (is_sel) {                       // carte pleine bleue : plus soutenue que le survol, sans etre agressive
            float m = 0.45f;                // melange accent -> blanc (0 = accent pur, 1 = blanc)
            Color fill = { th->accent.r + (1.0f - th->accent.r) * m,
                           th->accent.g + (1.0f - th->accent.g) * m,
                           th->accent.b + (1.0f - th->accent.b) * m, 1.0f };
            Color edge = { th->accent.r, th->accent.g, th->accent.b, 0.55f };  // liseré accent
            count += push_rect_outlined(&g_frame_arena, x, y, tile_w, tile_h, edge, fill, rr, clx, cly, clw, clh);
        } else if (hov) {                   // survol : fond de survol du theme + contour accent
            float t = 1.0f;
            Color fill = theme_hover_fill(th);
            Color edge = th->accent; edge.a = 1.0f;
            count += push_rect(&g_frame_arena, x, y, tile_w, tile_h, COL(edge), rr, clx, cly, clw, clh);
            count += push_rect(&g_frame_arena, x + t, y + t, tile_w - 2 * t, tile_h - 2 * t, COL(fill), rr - t, clx, cly, clw, clh);
        } else if (is_focus) {              // focus seul (clic dans le vide) -> anneau accent
            Color oc = th->accent; oc.a = 0.85f;
            count += push_rect(&g_frame_arena, x, y, tile_w, tile_h, COL(oc), rr, clx, cly, clw, clh);
            count += push_rect(&g_frame_arena, x + 1.0f, y + 1.0f, tile_w - 2.0f, tile_h - 2.0f,
                               COL(th->panel), rr - 1.0f, clx, cly, clw, clh);
        }
        // Icone du lecteur.
        float isz = 28.0f * k, iy = y + (tile_h - isz) * 0.5f;
        count += push_icon(&g_frame_arena, x + 10.0f * k, iy, isz, e->u0, e->v0, e->u1, e->v1, clx, cly, clw, clh);
        float tx = x + 10.0f * k + isz + 12.0f * k;
        // Nom du lecteur : toujours noir.
        font_emit_text(&g_small_arena, &g_menu_font, e->label, tx, y + 9.0f * k, COL(th->text), clx, cly, clw, clh);
        // Barre de remplissage (rouge si presque plein, facon Windows).
        // Largeur FIXE et courte, comme la vue native "Ce PC" (pas pleine largeur).
        float bx = tx, bw = 160.0f * k, by = y + 26.0f * k, bh = 6.0f * k;
        Color trk = th->text_faint; trk.a = 0.22f;
        count += push_rect(&g_frame_arena, bx, by, bw, bh, COL(trk), bh * 0.5f, clx, cly, clw, clh);
        if (e->fill >= 0.0f) {
            float fw = bw * e->fill; if (fw < 4.0f * k && e->fill > 0.0f) fw = 4.0f * k;
            Color barc = (e->fill > 0.9f) ? (Color){ 0.85f, 0.30f, 0.25f, 1.0f } : th->accent;
            count += push_rect(&g_frame_arena, bx, by, fw, bh, COL(barc), bh * 0.5f, clx, cly, clw, clh);
        }
        // Espace libre / total.
        if (e->total_bytes > 0) {
            char fb[24], tb[24], ftxt[80];
            files_format_size(e->free_bytes,  fb, sizeof(fb));
            files_format_size(e->total_bytes, tb, sizeof(tb));
            snprintf(ftxt, sizeof(ftxt), tr(STR_DRIVE_FREE_OF), fb, tb);
            Color szcol = is_sel ? th->text : th->text_faint;   // noir si selectionne, gris sinon
            font_emit_text(&g_small_arena, &g_menu_font, ftxt, tx, y + 38.0f * k, COL(szcol), clx, cly, clw, clh);
        }
        y += tile_h + 8.0f * k;
        di++;
    }
    // Clic dans le vide (zone contenu, hors tuile) : on retire la SELECTION PLEINE (carte)
    // mais on garde le FOCUS -> il ne reste que l'anneau, exactement comme l'Explorateur.
    if (g_click && !hit_tile &&
        g_mouse_x >= clx && g_mouse_x < clx + clw &&
        g_mouse_y >= cly && g_mouse_y < cly + clh)
        pane->anchor = -1;
    // Clic droit dans le vide -> menu de l'objet "Ce PC" (CLSID shell : Gerer, Proprietes systeme...).
    if (g_rclick && !rclick_done &&
        g_mouse_x >= clx && g_mouse_x < clx + clw &&
        g_mouse_y >= cly && g_mouse_y < cly + clh)
        menu_open_for_drive("::{20D04FE0-3AEA-1069-A2D8-08002B30309D}", 0, w, h);
    return count;
}

// Vue en GRILLE d'icones (icone centree + nom dessous).
// CARTE de survol d'un element : quelques faits que la vue ne montre pas (ou pas toutes). A
// appeler quand le pointeur est sur le TEXTE du nom -- pas sur la ligne ni la cellule entiere :
// une carte qui jaillit sous le pointeur en travers d'une liste qu'on parcourt est une gene.
// `key` (le chemin) : un tri ou un rafraichissement sous le pointeur ne remet pas le compte a
// rebours a zero tant qu'on vise le meme fichier. `sizes_live` : la taille des dossiers de
// cette liste est-elle calculee (listing du panneau) ? Sinon (colonnes voisines de la
// cascade), un dossier n'en dit que ce qui est deja connu -- "..." y attendrait pour toujours.
static void item_card(const Pane *pane, const FileEntry *e, int sizes_live, const char *key,
                      float x, float y) {
    if (!tooltip_hover(key, x, y, TT_BELOW)) return;
    char buf[64];
    if (e->is_dir) {
        if (e->ctime) files_format_time(e->ctime, buf, sizeof(buf));
        else          snprintf(buf, sizeof(buf), "--");
        tooltip_row(tr(STR_TIP_CREATED), buf);
        // "..." tant que le calcul recursif n'a pas rendu : une carte doit dire qu'elle
        // ne sait pas encore, pas afficher un zero qui passerait pour une reponse. Et
        // quand ce calcul n'aura pas lieu (dir_pending_mark), ces lignes n'ont rien a dire.
        if (e->size_ready || (sizes_live && !pane->sizes_off) || e->size_wanted) {
            if (!e->size_ready)      snprintf(buf, sizeof(buf), "...");
            else if (!e->nfolders)   snprintf(buf, sizeof(buf), "--");
            else                     files_format_count(e->nfolders, buf, sizeof(buf));
            tooltip_row(tr(STR_TIP_SUBFOLDERS), buf);
            if (!e->size_ready)      snprintf(buf, sizeof(buf), "...");
            else if (!e->nfiles)     snprintf(buf, sizeof(buf), "--");
            else                     files_format_count(e->nfiles, buf, sizeof(buf));
            tooltip_row(tr(STR_TIP_SUBFILES), buf);
            if (!e->size_ready)      snprintf(buf, sizeof(buf), "...");
            else                     files_format_size(e->size, buf, sizeof(buf));
            tooltip_row(tr(STR_TIP_SIZE), buf);
        }
    } else {
        files_type_label(e, buf, sizeof(buf));
        tooltip_row(tr(STR_TIP_TYPE), buf);
        files_format_time(e->mtime, buf, sizeof(buf));
        tooltip_row(tr(STR_TIP_MODIFIED), buf);
        files_format_size(e->size, buf, sizeof(buf));
        tooltip_row(tr(STR_TIP_SIZE), buf);
    }
    // (Pas de ligne "Cmd :" ici pour l'instant : les gestes qui la rendraient utile --
    //  clic milieu, Ctrl+double-clic pour ouvrir dans un nouvel onglet -- n'existent pas
    //  encore chez nous. Une carte qui annonce un raccourci sans effet est pire que pas
    //  de carte : elle apprend quelque chose de faux. La ligne reviendra avec le geste.)
}

static int emit_grid_view(const Theme *th, Pane *pane, const PaneView *v, int w, int h) {
    (void)w; (void)h;
    int count = 0;
    FileList *fl = pane_list(pane);   // source d'affichage (listing ou resultats)
    int      *flt = pane_filt(pane);
    emit_empty_state(th, pane, v);   // rien a montrer : dire POURQUOI
    float clx = v->list_x, cly = v->list_y, clw = v->inner_w, clh = v->list_h;
    float gicon = v->icon_w, cw = v->cell_w;
    emit_marquee(th, pane, v);       // rectangle de selection (sous les cellules : en
                                     // grille elles portent icones et vignettes, qu'un
                                     // voile bleu par-dessus rendrait sales)
    int   cols = v->grid_cols, gn = pane_fcount(pane);
    Color white = { 1.0f, 1.0f, 1.0f, 1.0f };
    for (int k = 0; k < v->vis; k++) {
        int di = v->first + k;
        if (di < 0 || di >= gn) continue;
        int col = di % cols, rr = di / cols;
        float cx  = v->list_x + (float)col * cw;
        float rtop = grows_top(&v->grows, rr);
        float chh = grows_top(&v->grows, rr + 1) - rtop;   // hauteur de CETTE rangee
        float cyc = v->list_y - pane->scroll_y + rtop;
        if (cyc + chh < cly || cyc > cly + clh) continue;
        int ei = flt[di];
        FileEntry *e = &fl->entries[ei];
        int is_sel = e->selected;
        int is_focus = (di == pane->selected);
        int hov = g_mouse_x >= cx && g_mouse_x < cx + cw &&
                  g_mouse_x < clx + clw - (v->has_bar ? SBAR_W : 0.0f) &&
                  g_mouse_y >= cyc && g_mouse_y < cyc + chh &&
                  g_mouse_y >= cly && g_mouse_y < cly + clh &&
                  !fc_hover_blocked();
        char gpath[1024]; entry_abs_path(pane, ei, gpath, sizeof(gpath));
        unsigned glcol = labelcolor_get(gpath);
        unsigned long long gtags = col_mask_of(gpath);
        // Modes compacts : fin separateur horizontal entre elements (facon Details).
        if (v->cell_style == 1) {
            Color sline = th->row_rule;
            count += push_rect(&g_frame_arena, cx, cyc + chh - 1.0f, cw, 1.0f, COL(sline), 0, clx, cly, clw, clh);
        }
        // Carte de surbrillance : meme marges qu'en Details pour les compacts (zone identique),
        // un peu plus inset pour les grandes vignettes.
        float cm  = (v->cell_style == 1) ? 3.0f : 4.0f;
        float cvm = (v->cell_style == 1) ? 2.0f : 4.0f;
        float cardx = cx + cm, cardy = cyc + cvm, cardw = cw - 2.0f * cm, cardh = chh - 2.0f * cvm,
              cardr = (v->cell_style == 1) ? 7.0f : 8.0f;
        const int webcard = g_web_ui && v->cell_style != 1;
        if (webcard) {
            // Version web : chaque tuile est une CARTE, visible au repos (fond doux, filet) ;
            // selection = accent doux borde d'accent, survol/focus = filet d'accent.
            float m2 = 3.0f * g_dpi_scale;
            cardx += m2; cardy += m2; cardw -= 2.0f * m2; cardh -= 2.0f * m2; cardr = 14.0f * g_dpi_scale;
            Color bd = is_sel ? th->accent : th->separator;
            if (!is_sel && (hov || is_focus)) { bd = th->accent; bd.a = hov ? 0.55f : 0.80f; }
            Color cf = is_sel ? th->accent_dim : hov ? th->panel : th->base;
            count += push_rect_outlined(&g_frame_arena, cardx, cardy, cardw, cardh, bd, cf, cardr, clx, cly, clw, clh);
        } else if (is_sel) {
            Color fill = { th->accent.r + (1.0f - th->accent.r) * 0.18f,
                           th->accent.g + (1.0f - th->accent.g) * 0.18f,
                           th->accent.b + (1.0f - th->accent.b) * 0.18f, 1.0f };
            Color edge = { fill.r * 0.78f, fill.g * 0.78f, fill.b * 0.78f, 1.0f };
            count += push_rect_outlined(&g_frame_arena, cardx, cardy, cardw, cardh, edge, fill, cardr, clx, cly, clw, clh);
        } else if (hov) {
            Color fill = theme_hover_fill(th);          // fond de survol du theme
            Color hc = th->accent; hc.a = 1.0f;         // contour accent
            count += push_rect_outlined(&g_frame_arena, cardx, cardy, cardw, cardh, hc, fill, cardr, clx, cly, clw, clh);
        } else if (is_focus) {
            Color oc = th->accent; oc.a = 0.85f;
            count += push_rect_outlined(&g_frame_arena, cardx, cardy, cardw, cardh, oc, th->panel, cardr, clx, cly, clw, clh);
        }
        // Marque de couleur, dessinee APRES la carte pour rester visible sur une cellule
        // selectionnee (dont le nom passe au blanc et perd sa teinte). Deux formes, parce
        // qu'un filet vertical ne veut pas dire la meme chose selon la disposition : sur une
        // cellule COMPACTE, large et basse, il longe la ligne comme en mode Details ; sur une
        // TUILE, haute et etroite, il se lit comme une separation de colonnes. La tuile porte
        // donc une pastille d'angle -- une etiquette posee sur l'element, pas une bordure.
        if (glcol) {
            Color lc2 = labelcolor_to_color(glcol);
            if (v->cell_style == 1) {
                float bw = 3.0f * g_dpi_scale;
                count += push_rect(&g_frame_arena, cardx, cardy + 2.0f, bw, cardh - 4.0f,
                                   COL(lc2), bw * 0.5f, clx, cly, clw, clh);
            } else {
                float ps = 10.0f * g_dpi_scale;
                float px = cardx + 7.0f * g_dpi_scale, py = cardy + 7.0f * g_dpi_scale;
                count += push_rect(&g_frame_arena, px, py, ps, ps, COL(lc2), ps * 0.5f, clx, cly, clw, clh);
                Color po2 = { th->panel.r, th->panel.g, th->panel.b, 0.55f };
                count += push_ring4(&g_frame_arena, px, py, ps, ps, po2.r, po2.g, po2.b, po2.a,
                                    ps * 0.5f, ps * 0.5f, ps * 0.5f, ps * 0.5f, 1.0f, clx, cly, clw, clh);
            }
        }
        float u0, v0, u1, v1;
        if (e->is_dir || zip_is_archive_name(e->name))   // cellule dossier (ou archive .zip) = cible du drag
            dnd_reg_rect(cardx, cardy, cardw, cardh, 0, gpath);
        icons_get_file(gpath, e->name, e->is_dir, gicon > 40.0f, &u0, &v0, &u1, &v1);
        char disp[256];
        if (v->cell_style == 1) {
            // COMPACT (Liste / Colonnes) : icone a gauche, nom a droite, centres verticalement.
            // Taille NATIVE + position ALIGNEE AU PIXEL -> rendu 1:1 net (pas de flou sous-pixel).
            float isz = (float)icons_size();
            float ix  = (float)(int)(cx + 8.0f + 0.5f);
            float iy  = (float)(int)(cyc + (chh - isz) * 0.5f + 0.5f);
            count += push_icon(&g_frame_arena, ix, iy, isz, u0, v0, u1, v1, clx, cly, clw, clh);
            if (!pane->search_mode && cloud_dir_on(pane->dir))
                count += emit_cloud_badge(th, e->cloud, ix, iy, isz, clx, cly, clw, clh);
            float gtw = gtags ? tag_dots_w(&g_font, gtags) + 6.0f * g_dpi_scale : 0.0f;
            float tx = ix + isz + 8.0f, maxw = (cx + cw - 12.0f) - tx - gtw;
            if (gtw > 0.0f && maxw < 48.0f * g_dpi_scale) { maxw += gtw; gtw = 0.0f; gtags = 0; }   // le nom d'abord
            { char dnb1[512];
              name_ellide(disp, sizeof(disp), display_name(e, dnb1, (int)sizeof(dnb1)), maxw); }
            float ty = cyc + (chh - g_font.line_height) * 0.5f;
            count += font_emit_text(&g_frame_arena, &g_font, disp, tx, ty,
                                    COL(is_sel ? white : glcol ? labelcolor_to_color(glcol) : th->text),
                                    clx, cly, clw, clh);
            float dw = font_text_width(&g_font, disp);
            if (gtags)
                emit_tag_dots(&g_frame_arena, &g_font, th, gtags, tx + dw + 6.0f * g_dpi_scale,
                              cyc + chh * 0.5f, is_sel, clx, cly, clw, clh);
            // Carte de survol : sur le TEXTE du nom, comme en Details.
            if (hov && g_mouse_x >= (int)tx && g_mouse_x < (int)(tx + dw))
                item_card(pane, e, 1, gpath, (float)g_mouse_x + 18.0f * g_dpi_scale, cyc + chh + 4.0f);
        } else {
            // GRILLE (Icones) : MINIATURE du contenu si disponible (image/video/pdf,
            // extraite en asynchrone), sinon icone generique. Centree, nom dessous.
            float iy = cyc + 12.0f;   // haut de la boite icone/miniature (le nom s'y ancre)
            float tu0, tv0, tu1, tv1; int thw, thh;
            if (g_thumbs_on && !e->is_dir && thumbs_get(gpath, e->mtime, &tu0, &tv0, &tu1, &tv1, &thw, &thh)) {
                float sc2 = gicon / (float)(thw > thh ? thw : thh);   // aspect garde, boite gicon
                float dw2 = (float)thw * sc2, dh2 = (float)thh * sc2;
                count += push_thumb(&g_frame_arena, cx + (cw - dw2) * 0.5f, iy + (gicon - dh2) * 0.5f,
                                    dw2, dh2, tu0, tv0, tu1, tv1, clx, cly, clw, clh);
            } else {
                float ix = cx + (cw - gicon) * 0.5f;
                count += push_icon(&g_frame_arena, ix, iy, gicon, u0, v0, u1, v1, clx, cly, clw, clh);
            }
            if (!pane->search_mode && cloud_dir_on(pane->dir))
                count += emit_cloud_badge(th, e->cloud, cx + (cw - gicon) * 0.5f, iy, gicon, clx, cly, clw, clh);
            // Etiquettes : dans l'angle haut DROIT de la tuile (le gauche porte la couleur de
            // reperage), alignees sur sa pastille.
            if (gtags) {
                float d = tag_dot_d();
                emit_tag_dots(&g_frame_arena, &g_font, th, gtags, cardx + cardw - 7.0f * g_dpi_scale - tag_dots_w(&g_font, gtags),
                              cardy + 7.0f * g_dpi_scale + d * 0.5f, 0, clx, cly, clw, clh);
            }
            // Le nom ENTIER, ligne par ligne, centrees : coupe de preference a une espace, un
            // tiret ou un souligne (utf8_wrap2). La rangee a ete dimensionnee pour lui (cf.
            // grid_rows) ; `maxl` n'est qu'un garde-fou pour le cas ou les mesures ont manque
            // (memoire refusee) -- la derniere ligne qui tient se raccourcit alors.
            char dnb2[512], l1[512];
            const char *s = display_name(e, dnb2, (int)sizeof(dnb2));
            float maxw = cw - 12.0f, ny = iy + gicon + 6.0f, lh = g_font.line_height;
            int   maxl = 2 + (int)((chh - v->cell_h) / lh + 0.5f);
            Color nc = is_sel ? (webcard ? th->accent : white) : glcol ? labelcolor_to_color(glcol) : th->text;
            float tx0 = cx + cw, tx1 = cx;   // etendue horizontale du texte (carte de survol)
            int   nl = 0;
            while (*s && nl < maxl) {
                int nxt = 0, cut = utf8_wrap2(s, maxw, grid_name_measure, NULL, &nxt);
                if (nl == maxl - 1 && s[nxt]) name_ellide(l1, sizeof(l1), s, maxw);
                else {
                    if (cut > (int)sizeof(l1) - 1) cut = (int)sizeof(l1) - 1;
                    memcpy(l1, s, (size_t)cut); l1[cut] = 0;
                }
                float nw = font_text_width(&g_font, l1), lx = cx + (cw - nw) * 0.5f;
                count += font_emit_text(&g_frame_arena, &g_font, l1, lx, ny + (float)nl * lh,
                                        COL(nc), clx, cly, clw, clh);
                if (lx < tx0) tx0 = lx;
                if (lx + nw > tx1) tx1 = lx + nw;
                nl++;
                if (nxt <= 0 || !s[nxt]) break;
                s += nxt;
            }
            // Carte de survol : sur le TEXTE du nom, comme en Details.
            if (hov && g_mouse_x >= (int)tx0 && g_mouse_x < (int)tx1 &&
                g_mouse_y >= (int)ny && g_mouse_y < (int)(ny + (float)nl * lh))
                item_card(pane, e, 1, gpath, (float)g_mouse_x + 18.0f * g_dpi_scale, ny + (float)nl * lh + 4.0f);
        }
    }
    return count;
}

// En-tetes de colonnes de la vue liste / Details (+ petit chevron sur la colonne triee).
static int emit_col_headers(const Theme *th, Pane *pane, const PaneView *v, int w, int h) {
    (void)w; (void)h;
    int count = 0;
    float x_name = v->x_name;
    float x_text = v->x_text;
    float x_type = v->x_type;
    float x_size = v->x_size;
    float c_date_w = v->c_date_w;
    float c_size_w = v->c_size_w;
    int   vncol = v->vncol;
    const int   *vcol_id = v->vcol_id;
    const float *vcol_x  = v->vcol_x;
    const float *vcol_w  = v->vcol_w;
    float x_nameend = pane->search_mode ? v->x_type : v->x_cols;   // bord droit de la colonne Nom
    float colhead_y = v->colhead_y;
    float hy = colhead_y + (ROW_H - g_font.line_height) * 0.5f;
    float tdx = 10.0f * g_dpi_scale;   // titres (SAUF "Nom") decales a droite
    char lbl[40];
    // Chevron de tri : TOUJOURS visible sur la colonne triee, en couleur d'accent. Il n'etait
    // montre qu'au survol de l'en-tete, petit et gris : on ne savait pas, en regardant la liste,
    // par quoi elle etait rangee. Blanc sur une colonne ENFONCEE (fond accent, PRESSED).
    // Dessine juste apres le libelle `lbl` de la colonne (SC) en (X), largeur (W).
    #define SORT_ARROW_W ((4.0f + 14.0f) * g_dpi_scale)   // place prise apres le libelle
    // Comme dans l'Explorateur, rien tant que la liste est dans l'ordre attendu (nom croissant)
    // et qu'on n'a pas trie ce panneau. Un ordre different (session, dossier fige,
    // Telechargements par date) se montre d'emblee : on doit savoir que ce n'est pas l'ordre par defaut.
    int sort_vis = pane->sort_shown || pane->sort_col != SORT_NAME || pane->sort_desc;
    #define SORT_ARROW(SC, X, W, PRESSED) do {                                                                         \
        if (sort_vis && pane->sort_col == (SC))                                                                                  \
            count += push_sort_chevron((X) + font_text_width(&g_font, lbl) + 4.0f * g_dpi_scale + 7.0f * g_dpi_scale,  \
                colhead_y + ROW_H * 0.5f, pane->sort_desc,                                                             \
                (PRESSED) ? hdr_press : theme_accent_text(th), (X), colhead_y, (W), ROW_H);                            \
    } while (0)

    // Etat "ENFONCE" : tant que le popup d'options de colonne est ouvert, l'en-tete sur
    // lequel on a fait le clic droit reste marque (fond accent PLEIN + libelle blanc), pour
    // qu'on voie a quelle colonne le menu s'applique. -1 = aucun.
    int pressed_id = (g_colpop_open && !pane->search_mode &&
                      g_colpop_pane == (int)(pane - g_tabs)) ? g_colpop_col : -1;
    // Meme etat pendant un CLIC MAINTENU sur un titre (avant tout drag) : feedback immediat
    // "j'ai bien clique", comme une ligne de la liste. Rien ne bouge : la bande
    // change de couleur, le libelle et l'entonnoir passent en blanc, c'est tout.
    if (g_hdrag_armed && !g_hdrag_on && !pane->search_mode &&
        g_hdrag_pane == (int)(pane - g_tabs))
        pressed_id = g_hdrag_col;

    // Survol d'une colonne : carte + contour, dessinee AVANT la checkbox et les libelles
    // (la checkbox se dessine PAR-DESSUS). La colonne Nom couvre TOUTE sa largeur, checkbox
    // comprise. Sur la colonne Nom : si la souris est sur la CHECKBOX -> carte BLANCHE +
    // contour GRIS (cible = tout selectionner) ; sinon -> carte BLEUE (cible = tri). Les
    // autres colonnes -> carte bleue.
    // Barres verticales entre colonnes, dessinees AVANT le survol : le rectangle de survol
    // (meme extension verticale) recouvre les 2 barres de la colonne survolee -> elles
    // deviennent ses cotes G/D. Les autres restent grises.
    if (!pane->search_mode) {
        // Etait un gris fixe (#C7C7CC opaque), pense pour le seul theme clair : sur un
        // en-tete sombre il ressortait PLUS que le texte qu'il separe. Cf. th->separator.
        Color csep = th->separator;
        // Une barre a gauche de chaque colonne visible SAUF "Fichiers" (Dossiers+Fichiers =
        // une seule colonne logique, pas de trait entre). Pilote par le modele (ordre reel).
        for (int j = 1; j < vncol; j++)   // j>=1 : la toute premiere colonne n'a pas de barre
            count += push_rect(&g_frame_arena, vcol_x[j] + v->vcol_dx[j] - 6.0f, colhead_y + 3.0f, 1.0f * g_dpi_scale, ROW_H - 6.0f,
                               COL(csep), 0, v->list_x, colhead_y, v->row_w, ROW_H);
    } else {
        // Recherche : Nom | Emplacement | Modifie le | Taille (C2 : date triable).
        Color csep = th->separator;   // idem, en mode recherche
        float xs2[3] = { x_type, x_size - c_date_w, x_size };
        for (int s = 0; s < 3; s++)
            count += push_rect(&g_frame_arena, xs2[s] - 6.0f, colhead_y + 3.0f, 1.0f * g_dpi_scale, ROW_H - 6.0f,
                               COL(csep), 0, v->list_x, colhead_y, v->row_w, ROW_H);
    }
    {
        float hr = v->list_x + v->row_w;   // bord droit utile
        int in_hdr = !fc_hover_blocked() &&
                     v->hdrag_j < 0 &&   // pas de survol d'en-tete pendant un drag de titre
                     !g_colresize_on &&  // ...ni pendant un redimensionnement de colonne
                     g_mouse_y >= colhead_y && g_mouse_y < colhead_y + ROW_H &&
                     g_mouse_x >= v->list_x && g_mouse_x < hr;
        if (in_hdr) {
            float hx0, hx1; int is_name = 0;
            // Bornes = positions des BARRES de separation (col - 6) : le survol s'etend d'une
            // barre a l'autre, donc les barres deviennent ses cotes G/D.
            if (pane->search_mode) {
                float x_sd = x_size - c_date_w;   // colonne "Modifie le" (recherche)
                if      (g_mouse_x >= x_size) { hx0 = x_size - 6.0f; hx1 = hr; }
                else if (g_mouse_x >= x_sd)   { hx0 = x_sd - 6.0f;   hx1 = x_size - 6.0f; }
                else if (g_mouse_x >= x_type) { hx0 = x_type - 6.0f; hx1 = x_sd - 6.0f; }
                else                          { hx0 = v->list_x + 3.0f; hx1 = x_type - 6.0f; is_name = 1; }
            } else {
                // Bande = segment d'en-tete sous le curseur (via le modele ; Fichiers absorbe
                // par Dossiers). rep = ColId representatif ; COL_NAME si sur la colonne Nom.
                int rep = colseg_at(vncol, vcol_id, vcol_x, v->list_x + 3.0f, hr, (float)g_mouse_x, &hx0, &hx1);
                if (rep == COL_NAME) is_name = 1;
            }
            int on_cb = is_name && g_mouse_x >= x_name - 2.0f * g_dpi_scale &&
                                   g_mouse_x < x_name + 18.0f * g_dpi_scale;
            Color fill, hc;
            if (on_cb) {                                 // survol checkbox -> blanc + contour gris
                fill = th->panel;
                hc = th->text_faint; hc.a = 0.40f;
            } else {                                     // survol titre -> fond de survol du theme + contour accent
                fill = theme_hover_fill(th);             // accent fondu sur le panneau
                hc = th->accent; hc.a = 1.0f;            // contour = accent plein
            }
            float t = 1.0f, rr = 5.0f;                            // arrondi STYLE, qui DEBORDE au-dela des barres
            // Partie DROITE des cotes = exactement les barres [colhead_y+3 .. colhead_y+ROW_H-3].
            // Les coins arrondis ajoutent rr au-dessus ET en-dessous -> rectangle plus haut,
            // cotes qui epousent les barres, et de jolis arrondis qui depassent.
            float htop = colhead_y + 3.0f - rr, hhgt = (ROW_H - 6.0f) + 2.0f * rr;
            float hw = (hx1 - hx0) + 1.0f * g_dpi_scale;          // +1px : couvre AUSSI la barre de droite -> cotes symetriques
            // clip ELARGI a la taille du rectangle (sinon l'arrondi qui depasse la ligne serait coupe)
            count += push_rect(&g_frame_arena, hx0, htop, hw, hhgt,                        // pleine largeur : barre a barre
                               COL(hc), rr, v->list_x, htop, v->row_w, hhgt);
            count += push_rect(&g_frame_arena, hx0 + t, htop + t, hw - 2.0f * t, hhgt - 2.0f * t,
                               COL(fill), rr - t, v->list_x, htop, v->row_w, hhgt);
        }
    }

    // Colonne "enfoncee" pendant que le menu est ouvert. Meme geometrie que le survol (barre a
    // barre, arrondi qui deborde), mais fond ACCENT PLEIN. Le survol, lui, est inactif : la
    // souris est teleportee hors ecran pendant l'emission tant qu'un popup modal est ouvert.
    if (pressed_id >= 0) {
        float hr2 = v->list_x + v->row_w;
        float probe = v->list_x + 4.0f;   // repli : tout a gauche
        for (int j = 0; j < vncol; j++)   // la colonne visee (Nom compris : elle est dans le tableau)
            if (vcol_id[j] == pressed_id) { probe = vcol_x[j] + 1.0f; break; }
        float hx0 = 0.0f, hx1 = 0.0f;
        colseg_at(vncol, vcol_id, vcol_x, v->list_x + 3.0f, hr2, probe, &hx0, &hx1);
        float rr = 5.0f;
        float htop = colhead_y + 3.0f - rr, hhgt = (ROW_H - 6.0f) + 2.0f * rr;
        float hw = (hx1 - hx0) + 1.0f * g_dpi_scale;
        count += push_rect(&g_frame_arena, hx0, htop, hw, hhgt,
                           COL(th->accent), rr, v->list_x, htop, v->row_w, hhgt);
    }

    // Checkbox "tout selectionner / deselectionner" a gauche de "Nom" (cochee si tout est selectionne).
    {
        int allsel = selection_all_on(pane);
        // (Pas de curseur "main" sur la checkbox : fleche standard.)
        count += push_checkbox(&g_font, x_name, colhead_y + (ROW_H - 16.0f * g_dpi_scale) * 0.5f,
                                  16.0f * g_dpi_scale, allsel, th,
                               v->list_x, colhead_y, v->row_w, ROW_H);
    }
    Color hdr_press = { 1.0f, 1.0f, 1.0f, 1.0f };   // libelle sur fond accent (colonne enfoncee)
    // Titre "Nom" : masque si c'est LUI qu'on draggue (il flotte, comme les autres).
    int name_dragged = (v->hdrag_j >= 0 && v->hdrag_j < vncol && vcol_id[v->hdrag_j] == COL_NAME);
    if (!name_dragged) {
        // Titres : entiers ou abreges avec "..." (fit_text), jamais coupes dans une lettre ; la
        // fleche de tri garde sa place, c'est le libelle qui raccourcit avant elle.
        fit_text(&g_font, lbl, sizeof(lbl), tr(STR_COL_NAME), x_nameend - x_text - COL_GAP -
                 ((sort_vis && pane->sort_col == SORT_NAME) ? SORT_ARROW_W : 0.0f));
        count += font_emit_text(&g_frame_arena, &g_font, lbl, x_text, hy,
                                COL(pressed_id == COL_NAME ? hdr_press : th->text_dim),
                                x_text, colhead_y, x_nameend - x_text - COL_GAP, ROW_H);
        SORT_ARROW(SORT_NAME, x_text, x_nameend - x_text - COL_GAP, pressed_id == COL_NAME);
    }
    if (pane->search_mode) {
        float x_sd2 = x_size - c_date_w;   // "Modifie le" adossee a Taille (C2)
        fit_text(&g_font, lbl, sizeof(lbl), tr(STR_COL_LOCATION), x_sd2 - x_type - COL_GAP - tdx);
        count += font_emit_text(&g_frame_arena, &g_font, lbl, x_type + tdx, hy, COL(th->text_dim),
                                x_type, colhead_y, x_sd2 - x_type - COL_GAP, ROW_H);
        fit_text(&g_font, lbl, sizeof(lbl), tr(STR_COL_MODIFIED), c_date_w - COL_GAP - tdx -
                 ((sort_vis && pane->sort_col == SORT_DATE) ? SORT_ARROW_W : 0.0f));
        count += font_emit_text(&g_frame_arena, &g_font, lbl, x_sd2 + tdx, hy, COL(th->text_dim),
                                x_sd2, colhead_y, c_date_w - COL_GAP, ROW_H);
        SORT_ARROW(SORT_DATE, x_sd2 + tdx, c_date_w - COL_GAP, 0);
        fit_text(&g_font, lbl, sizeof(lbl), tr(STR_COL_SIZE), c_size_w - tdx -
                 ((sort_vis && pane->sort_col == SORT_SIZE) ? SORT_ARROW_W : 0.0f));
        count += font_emit_text(&g_frame_arena, &g_font, lbl, x_size + tdx, hy, COL(th->text_dim),
                                x_size, colhead_y, c_size_w, ROW_H);
        SORT_ARROW(SORT_SIZE, x_size + tdx, c_size_w, 0);
    } else {
        // Libelles des colonnes de droite, PILOTES PAR LE MODELE (ordre + visibilite reels).
        // Chaque colonne dessine son libelle (via col_label), un chevron de tri si elle est la
        // colonne triable representative, et pour "Type" l'entonnoir de filtre a sa droite.
        // Calcul de tailles en cours dans ce panneau : une roue suit "Fichiers" et "Taille".
        int busy = sizes_busy((int)(pane - g_tabs));
        if (busy) ui_wake_in(40.0);
        for (int j = 0; j < vncol; j++) {
            int   id = vcol_id[j];
            float cx = vcol_x[j] + v->vcol_dx[j], cw = vcol_w[j];   // + offset d'animation (dessin)
            if (id == COL_NAME) continue;    // le titre "Nom" est dessine plus haut (position via x_text)
            if (col_is_spacer((ColId)id)) continue;   // ESPACEUR : pas de titre (colonne entierement vide)
            if (j == v->hdrag_j) continue;   // titre SAISI : sa cellule reste vide, il FLOTTE (dessine apres)
            int pressed = (pressed_id >= 0) && (id == pressed_id);
            Color hlbl = pressed ? hdr_press : th->text_dim;
            if (col_is_split((ColId)id)) {
                // Colonne COMBINEE : deux sous-titres accoles ("Dossiers" | "Fichiers"), sans
                // barre entre eux -- c'est UNE colonne pour le modele et le popup ("Total
                // d'elements"), deux cellules a l'affichage. Pas de chevron de tri : le tri
                // se fait par POIDS, dont la fleche vit sur la colonne Taille.
                float half = cw * 0.5f;
                char lfo[64], lfi[64];
                fit_text(&g_font, lfo, sizeof(lfo), tr(STR_COL_FOLDERS), half - COL_GAP - tdx);
                fit_text(&g_font, lfi, sizeof(lfi), tr(STR_COL_FILES), half - COL_GAP - tdx);
                count += font_emit_text(&g_frame_arena, &g_font, lfo, cx + tdx, hy,
                                        COL(hlbl), cx, colhead_y, half - COL_GAP, ROW_H);
                float fsx = header_spinner_x(cx + half + tdx + font_text_width(&g_font, lfi), cx + cw);
                count += font_emit_text(&g_frame_arena, &g_font, lfi, cx + half + tdx, hy,
                                        COL(hlbl), cx + half, colhead_y,
                                        busy ? header_spinner_clip(fsx, cx + half, half - COL_GAP) : half - COL_GAP, ROW_H);
                if (busy) count += header_spinner(th, fsx, cx, colhead_y, cw);   // calcul en cours
                continue;   // ni chevron ni entonnoir sur cette colonne
            }
            // Dans la corbeille, la colonne de modification porte la date de SUPPRESSION :
            // c'est celle-la que le listing y met, et l'en-tete doit le dire.
            if (id == COL_DATEMODIFIED && strcmp(pane->dir, BIN_PATH) == 0)
                snprintf(lbl, sizeof(lbl), "%s", tr(STR_BIN_DELETED_ON));
            else
                snprintf(lbl, sizeof(lbl), "%s", col_label((ColId)id));
            int sbusy = (id == COL_SIZE && busy);   // calcul en cours : une roue apres "Taille"
            // Chevron pilote par le MODELE (comme le clic de tri, qui passe deja par
            // col_sortcol) : une nouvelle colonne triable affiche sa fleche sans rien toucher ici.
            int csortable = 0;
            SortCol csc = col_sortcol((ColId)id, &csortable);
            float arw = (sort_vis && csortable && pane->sort_col == csc) ? SORT_ARROW_W : 0.0f;   // la roue vient APRES lui
            float ssx = sbusy ? header_spinner_x(cx + tdx + font_text_width(&g_font, lbl) + arw, cx + cw) : 0.0f;
            float lclip = sbusy ? header_spinner_clip(ssx, cx, cw - COL_GAP) : cw - COL_GAP;
            // "Type" s'arrete AVANT son entonnoir : dans une colonne etroite, l'icone se posait
            // sur le mot.
            if (id == COL_TYPE && !pane->search_mode) {
                float fnlim = v->fn_x + v->vcol_dx[j] - 4.0f * g_dpi_scale - cx;
                if (fnlim < lclip) lclip = fnlim > 0.0f ? fnlim : 0.0f;
            }
            {   // abrege AVANT la fleche de tri (arw), pas sous elle
                char full[sizeof(lbl)];
                snprintf(full, sizeof(full), "%s", lbl);
                fit_text(&g_font, lbl, sizeof(lbl), full, lclip - tdx - arw);
            }
            count += font_emit_text(&g_frame_arena, &g_font, lbl, cx + tdx, hy,
                                    COL(hlbl), cx, colhead_y, lclip, ROW_H);
            if (sbusy) count += header_spinner(th, ssx, cx, colhead_y, cw);
            if (csortable) SORT_ARROW(csc, cx + tdx, lclip, pressed_id == id);
            if (id == COL_TYPE) {   // entonnoir de filtre par type, a droite de la colonne
                float fn_w = v->fn_w, fn_x = v->fn_x;   // position calculee UNE fois dans pane_build
                float fn_y = colhead_y + (ROW_H - fn_w) * 0.5f;
                // Hit-test sur la position FINALE (fn_x) ; dessin decale par l'animation.
                int fhov = g_mouse_x >= fn_x - 2.0f && g_mouse_x < fn_x + fn_w + 2.0f &&
                           g_mouse_y >= colhead_y && g_mouse_y < colhead_y + ROW_H;
                if (fhov) g_hover_link = 1;
                Color fc = pressed ? hdr_press
                         : pane->tfilter_shown_n > 0 ? th->accent : (fhov ? th->text : th->text_faint);
                count += font_emit_icon(&g_frame_arena, &g_font, ICON_FILTER, fn_x + v->vcol_dx[j], fn_y, fn_w, fn_w,
                                        COL(fc), cx, colhead_y, cw, ROW_H);
            }
        }
        // Titre FLOTTANT du drag de reordonnancement : bande accent + libelle blanc (le style
        // "enfonce"), a la position de la souris. Dessine EN DERNIER -> par-dessus les autres
        // titres. Les colonnes elles-memes n'ont pas bouge : seul le titre suit la souris ;
        // l'echange reel est decide dans pane_build (regle du milieu).
        if (v->hdrag_j >= 0 && v->hdrag_j < vncol) {
            int   did = vcol_id[v->hdrag_j];
            float dw  = vcol_w[v->hdrag_j];
            float dx  = v->hdrag_x;
            float rr = 5.0f;
            float htop = colhead_y + 3.0f - rr, hhgt = (ROW_H - 6.0f) + 2.0f * rr;
            count += push_rect(&g_frame_arena, dx, htop, dw - COL_GAP, hhgt,
                               COL(th->accent), rr, v->list_x, htop, v->row_w, hhgt);
            if (col_is_split((ColId)did)) {   // combinee : les 2 sous-titres flottent ensemble
                float half = dw * 0.5f;
                count += font_emit_text(&g_frame_arena, &g_font, tr(STR_COL_FOLDERS), dx + tdx, hy,
                                        COL(hdr_press), dx, colhead_y, half - COL_GAP, ROW_H);
                count += font_emit_text(&g_frame_arena, &g_font, tr(STR_COL_FILES), dx + half + tdx, hy,
                                        COL(hdr_press), dx + half, colhead_y, half - COL_GAP, ROW_H);
            } else if (!col_is_spacer((ColId)did)) {   // espaceur : pill accent VIDE (pas de libelle)
                count += font_emit_text(&g_frame_arena, &g_font, col_label((ColId)did), dx + tdx, hy,
                                        COL(hdr_press), dx, colhead_y, dw - COL_GAP, ROW_H);
            }
            if (did == COL_TYPE) {   // l'entonnoir FLOTTE avec son titre (sinon il disparaitrait)
                float fn_rel = v->fn_x - vcol_x[v->hdrag_j];   // position DANS la colonne
                float fn_y = colhead_y + (ROW_H - v->fn_w) * 0.5f;
                count += font_emit_icon(&g_frame_arena, &g_font, ICON_FILTER,
                                        dx + fn_rel, fn_y, v->fn_w, v->fn_w,
                                        COL(hdr_press), dx, colhead_y, dw - COL_GAP, ROW_H);
            }
        }
    }
    #undef SORT_ARROW
    #undef SORT_ARROW_W
    return count;
}

// Lignes de la vue liste / Details : chaque texte clippe a SA cellule.
static int emit_list_rows(const Theme *th, Pane *pane, const PaneView *v, int w, int h) {
    (void)w; (void)h;
    int count = 0;
    float x_name = v->x_name;
    float x_text = v->x_text;
    float x_type = v->x_type;
    float x_size = v->x_size;
    float c_date_w = v->c_date_w;
    float c_size_w = v->c_size_w;
    int   vncol = v->vncol;
    const int   *vcol_id = v->vcol_id;
    const float *vcol_x  = v->vcol_x;
    const float *vcol_w  = v->vcol_w;
    float x_nameend = pane->search_mode ? v->x_type : v->x_cols;   // bord droit de la colonne Nom
    float ICON_W = v->icon_w;
    float row_h  = v->row_h;   // hauteur de ligne (pilotee par le zoom de CE panneau)
    int   first = v->first;
    int   vis = v->vis;
    int   active = v->active;
    FileList *fl = pane_list(pane);   // source d'affichage (listing ou resultats)
    int      *flt = pane_filt(pane);
    // (Les barres verticales entre colonnes sont desormais dessinees plus HAUT, juste avant le
    //  survol des titres, pour que ce dernier s'etende jusqu'a elles -- voir ce bloc.)

    // Les lignes : chaque texte clippe a SA cellule. Le TEXTE de la liste est rendu avec la
    // petite police (g_menu_font) dans g_small_arena -> passe de rendu dediee (cf. render_frame).
    float ty_off = (row_h - g_font.line_height) * 0.5f;
    float ty_soff = (row_h - g_menu_font.line_height) * 0.5f;   // centrage vertical pour la petite police
    // Selection MULTIPLE ? (la coche remplace alors l'icone sur TOUTES les lignes cochees ;
    // une selection SIMPLE garde son icone, la case n'apparait qu'au survol -- demande user).
    emit_empty_state(th, pane, v);   // rien a montrer : dire POURQUOI (l'en-tete de colonnes
                                     // reste dessine juste au-dessus)
    emit_marquee(th, pane, v);       // rectangle de selection en cours, par-dessus les lignes
    int sel_multi = 0;
    {
        int nd = pane_disp_count(pane), cnt = 0;
        for (int i2 = 0; i2 < nd && cnt < 2; i2++) {
            FileEntry *se = pane_disp_entry(pane, i2);
            if (se && se->selected) cnt++;
        }
        sel_multi = (cnt >= 2);
    }
    for (int k = 0; k < vis; k++) {
        Box *row = v->rows[k];
        // Resolution de la ligne : arbre aplati (disp) ou liste plate.
        int   ridx = -1;
        FileEntry *e; int depth = 0, r_expanded = 0, r_dim = 0; const char *r_path = NULL;
        if (pane->disp_active) {
            DispRow *dr = &pane->disp[first + k];
            e = dr->e; depth = dr->depth; r_expanded = dr->expanded; r_path = dr->path; (void)r_path;
            r_dim = dr->dim;   // ancetre d'une correspondance : contexte, pas resultat
        } else {
            ridx = flt[first + k];
            e = &fl->entries[ridx];
        }

        // EN-TETE de section (chronologie) : chevron + libelle accent + filet horizontal.
        // Rien d'autre (e == NULL : aucune colonne, pas de carte de survol). Le libelle est en
        // police NORMALE et dans l'accent lisible sur le panneau : en petite police et en accent
        // pur, il se perdait sur un theme sombre.
        if (pane->disp_active && pane->disp[first + k].is_header) {
            DispRow *hr = &pane->disp[first + k];
            float hcy = row->clip_y, hch = row->clip_h;
            float hys = row->y + ty_off;
            count += font_emit_icon_sized(&g_frame_arena, &g_font,
                        hr->expanded ? ICON_CHEVRON_DOWN : ICON_CHEVRON_RIGHT,
                        x_name, row->y, TREE_CHEV_W, row_h, 9.0f * g_dpi_scale, COL(th->text_dim),
                        x_name, hcy, x_nameend - x_name - COL_GAP, hch);
            count += font_emit_text(&g_frame_arena, &g_font, hr->path, x_name + TREE_CHEV_W + 4.0f, hys,
                                    COL(theme_accent_text(th)), x_name, hcy, v->inner_w - 20.0f, hch);
            float lw3 = font_text_width(&g_font, hr->path);
            float lx3 = x_name + TREE_CHEV_W + 4.0f + lw3 + 12.0f;
            float rx3 = v->list_x + v->row_w - 8.0f;
            if (rx3 > lx3) {
                Color fl3 = th->text_faint; fl3.a = 0.25f;
                count += push_rect(&g_frame_arena, lx3, row->y + row_h * 0.5f, rx3 - lx3, 1.0f,
                                   COL(fl3), 0, v->list_x, hcy, v->inner_w, hch);
            }
            continue;
        }
        int row_rename = active && !pane->search_mode && g_rename_active &&
            (pane->disp_active ? (g_rename_path[0] && r_path && strcmp(r_path, g_rename_path) == 0)
                               : (ridx == g_rename_index));
        // Renommage de PLUSIEURS elements : TOUTES les lignes prises sont en edition en meme temps,
        // chacune avec SON nom et SON curseur (multi-curseurs). Un champ solitaire au milieu d'une
        // selection laissait croire qu'on ne renommait qu'un element.
        int row_line = (g_rename_active && g_rename_batch && active && !pane->search_mode)
                     ? mr_row_line(pane, ridx, r_path, e) : -1;
        int row_echo = row_line >= 0 && !row_rename;
        // Pendant un RENOMMAGE, quelle qu'en soit l'origine : toutes les AUTRES lignes sont
        // grisees (voile en fin de bloc), pour que la ligne editee ressorte instantanement. Pas
        // de survol dessus. Le voile etait reserve a la creation ; renommer et creer sont pourtant
        // le meme geste du point de vue de l'utilisateur -- une ligne en cours d'edition, et le
        // reste qui attend. Les distinguer visuellement n'avait pas de raison d'etre.
        int dim_row = g_rename_active && !row_rename && !row_echo && active && !pane->search_mode;
        float indent = (float)depth * TREE_INDENT;   // decalage horizontal (icone + nom)
        float ty = row->y + ty_off;
        float ty_s = row->y + ty_soff;                // ligne de base du texte en petite police
        float cy = row->clip_y, ch = row->clip_h;

        // Surlignage de ligne en CARTE ARRONDIE inset (style Windows 11) :
        //   selection      = fond teinte + barre d'accent (vive sur le curseur)
        //   focus seul      = contour arrondi (anneau, technique 2 rects)
        //   survol          = voile leger
        // Le renommage a deja son fond plein (pane_build) -> on le saute ici.
        // Reglage "Lignes alternees" : fond tres leger une ligne sur deux, SOUS les cartes de
        // selection/survol (pousse en premier). L'indice de parite est celui de la ligne dans la
        // liste, pas dans la fenetre visible -- sinon le zebrage glisserait pendant le defilement.
        if (g_alt_rows && ((first + k) & 1)) {
            // th->stripe est une teinte AVEC son alpha : noire en theme clair (elle assombrit),
            // blanche en theme sombre (elle eclaircit) -- le zebrage part donc dans le bon sens
            // sans test de theme. L'alpha etait impose ICI, le meme pour tous : il rendait le
            // zebrage sept fois plus marque en sombre qu'en clair (cf. theme.h).
            Color zb = theme_stripe(th, g_alt_strength);   // renforce au besoin (Options)
            count += push_rect(&g_frame_arena, v->list_x, row->y,
                               v->row_w, row_h - 1.0f,
                               COL(zb), 0.0f, row->clip_x, row->clip_y, row->clip_w, row->clip_h);
        }
        // Survol de la ligne : calcule AU NIVEAU DE LA LIGNE (et non dans le seul bloc de
        // surlignage) car le soulignement au survol en a besoin lui aussi, plus bas.
        int hov = !dim_row &&
                  g_mouse_x >= v->list_x &&
                  g_mouse_x < v->list_x + v->row_w &&
                  g_mouse_y >= row->y && g_mouse_y < row->y + row_h &&
                  !(g_texp_path[0] && g_texp_pane == (int)(pane - g_tabs) && (first + k) > v->anim_P) &&   // pas de survol sur les lignes EN MOUVEMENT (le dossier parent survole GARDE son hover)
                  !fc_hover_blocked();
        // Une ligne en edition ne porte pas le fond de selection : le champ dit deja qu'elle
        // est prise, et pendant un lot les deux ensemble donnaient un empilement illisible.
        int is_rename_row = row_rename || row_echo;
        if (!is_rename_row) {
            float cm = 3.0f;                                   // marge horizontale de la carte
            float cardx = v->list_x + cm;
            float cardw = v->row_w - 2.0f * cm;
            // Geometrie (scans) : la carte va du haut de ligne jusqu'au TRAIT separateur exclus
            // (row_h - 1). Elle TOUCHE les traits haut/bas, mais la rangee du separateur n'est
            // jamais couverte -> il reste toujours 1px entre deux cartes adjacentes : le contour
            // d'un survol voisin ne peut plus "etendre" visuellement la carte selectionnee.
            float cardy = row->y, cardh = row_h - 1.0f, cardr = 7.0f;
            int is_focus = (first + k) == pane->selected;
            if (e->selected) {
                // SELECTION : la carte pleine, en accent. Le texte passe en clair par-dessus
                // (cf. sel_t plus bas). (void)is_focus : la carte dit deja tout.
                (void)is_focus;
                Color fill = th->accent; fill.a = 1.0f;
                count += push_rect(&g_frame_arena, cardx, cardy, cardw, cardh,
                                   COL(fill), cardr, row->clip_x, cy, row->clip_w, ch);
            } else if (is_focus) {
                // Contour de FOCUS : trait NET de 1px (, plus net que l'ancien
                // anneau mou de 1.5px a alpha 0.5). Interieur = fond panneau, ou le bleu de survol
                // (opaque) si la souris est aussi dessus (sinon le rect interieur ecraserait le survol).
                float t = 1.0f;
                Color interior = th->panel;
                if (hov) interior = theme_hover_fill(th);   // si la ligne focus est aussi survolee
                Color oc = th->accent; oc.a = 0.85f;   // net et un peu fonce (distinct du survol)
                count += push_rect(&g_frame_arena, cardx, cardy, cardw, cardh,
                                   COL(oc), cardr, row->clip_x, cy, row->clip_w, ch);
                count += push_rect(&g_frame_arena, cardx + t, cardy + t, cardw - 2 * t, cardh - 2 * t,
                                   COL(interior), cardr - t, row->clip_x, cy, row->clip_w, ch);
            } else if (hov) {
                // Survol : fond de survol du theme (theme_hover_fill) + contour accent.
                float t = 1.0f;
                Color fill = theme_hover_fill(th);
                Color hc = th->accent; hc.a = 1.0f;    // contour = accent plein
                count += push_rect(&g_frame_arena, cardx, cardy, cardw, cardh,
                                   COL(hc), cardr, row->clip_x, cy, row->clip_w, ch);
                count += push_rect(&g_frame_arena, cardx + t, cardy + t, cardw - 2 * t, cardh - 2 * t,
                                   COL(fill), cardr - t, row->clip_x, cy, row->clip_w, ch);
            }
        }

        // Fine ligne de separation en bas de chaque ligne, dessinee PAR-DESSUS les cartes de
        // surlignage : la frontiere entre deux lignes garde TOUJOURS son trait, que la
        // voisine soit survolee ou non -> le contour de la selection ne "bouge" plus avec le hover.
        // (A peine perceptible sur le bleu, discret sur le fond : cf. th->row_rule.)
        {
            Color line = th->row_rule;
            float lx = v->list_x, lw = v->row_w;
            count += push_rect(&g_frame_arena, lx, row->y + row_h - 1.0f, lw, 1.0f,
                               COL(line), 0, row->clip_x, cy, row->clip_w, ch);
        }

        // Chemin complet de la ligne : deja necessaire aux icones PAR FICHIER (exe/lnk/ico) et a
        // la cible de depot ; sert aussi de cle a la couleur de reperage.
        char rowpath[1024];
        if (pane->disp_active && r_path) snprintf(rowpath, sizeof(rowpath), "%s", r_path);
        else                             entry_abs_path(pane, ridx, rowpath, sizeof(rowpath));
        unsigned lcol = labelcolor_get(rowpath);
        // Etiquettes : des pastilles apres le nom, qui s'elide plus tot pour leur faire place.
        unsigned long long tmask = col_mask_of(rowpath);
        float tag_w = tmask ? tag_dots_w(&g_menu_font, tmask) + 6.0f * g_dpi_scale : 0.0f;
        // Statut Git : une recherche dans l'instantane deja calcule, aucun acces disque ici. La
        // place de la marque est retiree au nom, qui s'elide plus tot plutot que de passer dessous.
        GitMark gmk = {0};
        int   gmk_on  = g_git_status && gitstat_mark(rowpath, e->is_dir, &gmk);
        float gmk_w   = (gmk_on && gmk.kind != GM_IGNORED) ? git_mark_w() : 0.0f;
        int   gmk_dim = gmk_on && gmk.kind == GM_IGNORED;

        // Texte BLANC sur une ligne SELECTIONNEE (fond accent plein), sinon couleurs normales.
        // La ligne en RENOMMAGE n'a plus de fond accent -> ses colonnes doivent rester en texte
        // sombre normal (sinon du blanc sur fond panneau = illisible).
        int rsel = e->selected && !row_rename && !row_echo;

        // Filet de couleur au bord GAUCHE de la ligne. Il existe parce que le nom teinte, lui,
        // disparait des que la ligne est selectionnee : le texte passe au blanc sur l'accent.
        // Selectionner tout le dossier effacerait donc toutes les marques d'un coup, juste quand
        // on en a besoin. Le filet, lui, ne depend d'aucun etat de la ligne.
        if (lcol) {
            float bw = 3.0f * g_dpi_scale;
            count += push_rect(&g_frame_arena, v->list_x, row->y, bw, row_h - 1.0f,
                               COL(labelcolor_to_color(lcol)), 0,
                               row->clip_x, cy, row->clip_w, ch);
        }
        // Ligne SELECTIONNEE (accent plein) : TOUTES les colonnes dans une seule couleur claire.
        // Le texte du theme s'il est deja clair (themes sombres) ; du blanc sinon -- le texte
        // fonce d'un theme clair disparaitrait sur l'accent.
        float sel_lum = 0.299f * th->text.r + 0.587f * th->text.g + 0.114f * th->text.b;
        Color sel_t = sel_lum >= 0.5f ? th->text : (Color){ 1.0f, 1.0f, 1.0f, 1.0f };
        Color sel_d = sel_t;

        // Decalage horizontal de l'arbre : profondeur + colonne du chevron (reservee meme
        // pour les fichiers, pour aligner les icones). Nul hors mode arbre.
        float treeoff = pane->disp_active ? (indent + TREE_CHEV_W) : 0.0f;
        float x_name_r = x_name + treeoff;
        float x_text_r = x_text + treeoff;
        // Les pastilles cedent avant le nom : une colonne trop etroite pour les deux garde le
        // nom lisible, et les etiquettes restent dans le sous-menu du clic droit.
        if (tag_w > 0.0f && x_nameend - x_text_r - 6.0f - gmk_w - tag_w < 48.0f * g_dpi_scale) {
            tag_w = 0.0f;
            tmask = 0;
        }

        float name_hit_w = 0.0f;   // largeur du nom AFFICHE (cf. la carte de survol, plus bas)

        // Chevron de pliage (dossiers seulement, mode arbre -- pas en chronologie, ni dans la
        // corbeille ou un dossier supprime n'a plus rien a montrer).
        if (pane->disp_active && !pane->group_date && e->is_dir && strcmp(pane->dir, BIN_PATH) != 0) {
            float chx = x_name + indent - WEB_TILE_PAD;   // (version web : devant la tuile de l'icone)
            Color cc = rsel ? sel_t : th->text_dim;
            count += font_emit_icon_sized(&g_frame_arena, &g_font,
                        r_expanded ? ICON_CHEVRON_DOWN : ICON_CHEVRON_RIGHT,
                        chx, row->y, TREE_CHEV_W, row_h, 9.0f,
                        COL(cc), x_name - WEB_TILE_PAD, cy, x_nameend - x_name + WEB_TILE_PAD - COL_GAP, ch);
        }

        {
            float u0, v0, u1, v1;
            int big = ICON_W > 40.0f;
            if (e->is_dir || zip_is_archive_name(e->name))   // ligne de dossier (ou d'archive .zip) = cible fine du drag-and-drop
                dnd_reg_rect(v->list_x, row->y, v->row_w, row_h, 0, rowpath);
            // Case a cocher a la place de l'icone : TOUJOURS visible (cochee) sur
            // une ligne selectionnee ; vide au survol de la zone icone sinon (cliquable =
            // bascule additive, cf. hit-test dans pane_build). Meme gabarit que la case
            // "tout selectionner" de l'en-tete (16px, coins arrondis r5).
            int cb_over = g_mouse_x >= (int)(x_name_r - 2.0f * g_dpi_scale) &&
                          g_mouse_x <  (int)(x_name_r + 18.0f * g_dpi_scale) &&
                          g_mouse_y >= row->y && g_mouse_y < row->y + row_h &&
                          !fc_hover_blocked();
            // Reglage "Cases de selection" : desactive -> la case ne remplace jamais l'icone
            // (l'icone du fichier reste visible en toute circonstance).
            if (g_web_ui && !big) {   // version web : la tuile sous l'icone (ou sous la case)
                float tsz = (float)icons_size(), tp = WEB_TILE_PAD;
                float tx2 = (float)(int)(x_name_r + 0.5f) - tp;
                float ty2 = (float)(int)(row->y + (row_h - tsz) * 0.5f + 0.5f) - tp;
                Color tc = e->is_dir ? (Color){ 0.90f, 0.64f, 0.10f, 0.17f } : th->text;
                if (!e->is_dir) tc.a = 0.055f;
                count += push_rect(&g_frame_arena, tx2, ty2, tsz + 2.0f * tp, tsz + 2.0f * tp, COL(tc),
                                   8.0f * g_dpi_scale, x_name - tp, cy, x_nameend - x_name + tp - COL_GAP, ch);
            }
            if (g_show_checkboxes && (cb_over || (rsel && sel_multi))) {
                float cbsz = 16.0f * g_dpi_scale;
                float cbx2 = (float)(int)(x_name_r + 0.5f);
                float cby2 = (float)(int)(row->y + (row_h - cbsz) * 0.5f + 0.5f);
                if (rsel) {
                    // Sur l'accent plein de la selection : anneau et coche de la couleur du texte
                    // selectionne -- clairs sur tous les themes.
                    Color ck = sel_t;
                    count += push_ring4(&g_frame_arena, cbx2 + 0.5f, cby2 + 0.5f, cbsz - 1.0f, cbsz - 1.0f,
                                        ck.r, ck.g, ck.b, 0.95f, 5.0f, 5.0f, 5.0f, 5.0f, 1.2f,
                                        x_name, cy, x_nameend - x_name - COL_GAP, ch);
                    count += font_emit_icon(&g_frame_arena, &g_font, ICON_CHECK, cbx2, cby2, cbsz, cbsz,
                                            ck.r, ck.g, ck.b, 1.0f, x_name, cy, x_nameend - x_name - COL_GAP, ch);
                } else {
                    // Case VIDE au survol : contour au TRAIT seulement -> l'interieur laisse
                    // voir le voile de survol de la ligne (la case a donc exactement "la meme
                    // couleur que le hover"), cerne d'un fin trait sombre tres leger.
                    //
                    // Trait NET d'UN pixel. La nettete ne vient pas de l'epaisseur mais de son
                    // ACCORD avec la grille : la ligne mediane doit tomber au MILIEU d'un pixel
                    // pour qu'il soit couvert en entier. D'ou le demi-pixel de decalage et la
                    // taille reduite d'autant -- exactement la geometrie de la variante
                    // selectionnee juste au-dessus. (Sans ce decalage, 1px a cheval sur une
                    // frontiere donne deux demi-couvertures : un trait flou et delave, ce qui
                    // avait fait choisir 2px auparavant.)
                    Color rk = th->text; rk.a = 0.66f;
                    count += push_ring4(&g_frame_arena, cbx2 + 0.5f, cby2 + 0.5f,
                                        cbsz - 1.0f, cbsz - 1.0f,
                                        rk.r, rk.g, rk.b, rk.a, 5.0f, 5.0f, 5.0f, 5.0f, 1.0f,
                                        x_name, cy, x_nameend - x_name - COL_GAP, ch);
                }
            } else {
                icons_get_file(rowpath, e->name, e->is_dir, big, &u0, &v0, &u1, &v1);
                // Petite icone : taille NATIVE + position ALIGNEE AU PIXEL (rendu 1:1 net).
                float isz = big ? ICON_W : (float)icons_size();
                float ix  = big ? x_name_r : (float)(int)(x_name_r + 0.5f);
                float iy  = big ? (row->y + (row_h - isz) * 0.5f)
                                : (float)(int)(row->y + (row_h - isz) * 0.5f + 0.5f);
                count += push_icon(&g_frame_arena, ix, iy, isz, u0, v0, u1, v1,
                                   x_name, cy, x_nameend - x_name - COL_GAP, ch);
                // L'etat cloud : le dossier de la ligne (en arbre, une branche depliee peut sortir
                // du dossier synchronise -- ou y entrer).
                if (!pane->search_mode) {
                    const char *rdir = pane->dir;
                    char rbuf[1024];
                    if (pane->disp_active && r_path) {
                        snprintf(rbuf, sizeof(rbuf), "%s", r_path);
                        char *bs2 = strrchr(rbuf, '\\');
                        if (bs2) { *bs2 = 0; rdir = rbuf; }
                    }
                    if (cloud_dir_on(rdir))
                        count += emit_cloud_badge(th, e->cloud, ix, iy, isz, x_name, cy, x_nameend - x_name - COL_GAP, ch);
                }
            }
        }

        if (row_rename || row_echo) {
            float fx = x_text_r - 4.0f;
            float fw = (x_nameend - COL_GAP) - fx;
            float fy = row->y + 1.0f, fh = row_h - 2.0f;
            // Le champ declare sa geometrie pour que le clic de la frame suivante sache s'il
            // tombe dedans, et a quel caractere il correspond.
            if (row_rename) {
                g_rnfld_x = fx; g_rnfld_y = fy; g_rnfld_w = fw; g_rnfld_h = fh; g_rnfld_tx = x_text_r;
            }
            // Champ d'edition = vrai input : cadre accent fin + fond clair (limite au nom). Plus de
            // fond bleu pleine ligne -> le neuf ressort par son champ, pas par un bandeau colore.
            // Plusieurs elements : un nom que le disque refuserait, ou que deux lignes viseraient,
            // se cadre en ROUGE pendant qu'on tape -- pas apres.
            Color frm = th->accent;
            if (row_line >= 0 && g_mr_bad[row_line]) frm = (Color){ 0.85f, 0.30f, 0.25f, 1.0f };
            count += push_rect(&g_frame_arena, fx, fy, fw, fh,
                               COL(frm), 3.0f, fx, cy, fw, ch);
            count += push_rect(&g_frame_arena, fx + 1.0f, fy + 1.0f, fw - 2.0f, fh - 2.0f,
                               COL(th->panel), 2.5f, fx, cy, fw, ch);
            if (row_line >= 0) {
                // Chaque ligne a son texte, son curseur, sa selection, son decalage.
                MrInfo *mi = &g_mr_info[row_line];
                const RbLine *ml = &g_mr[row_line];
                mi->gx = fx; mi->gy = fy; mi->gw = fw; mi->gh = fh; mi->gtx = x_text_r;
                EditField ef;
                memset(&ef, 0, sizeof(ef));
                ef.caret = ml->caret; ef.sel = ml->sel; ef.scroll_x = mi->scroll;
                field_text(&g_frame_arena, &g_font, th, &ef, ml->name, NULL,
                           x_text_r, ty, (fx + fw - 4.0f) - x_text_r, g_font.line_height,
                           FIELD_FOCUS, 1.0f, fx, cy, fw, ch, &count);
                mi->scroll = ef.scroll_x;
            } else {
                // L'etat du clavier passe par l'EditField emprunte, qui garde aussi le decalage
                // horizontal d'un nom plus long que la colonne.
                rnfld_pull();
                field_text(&g_frame_arena, &g_font, th, &g_rename_ef, g_rename_buf, NULL,
                           x_text_r, ty, (fx + fw - 4.0f) - x_text_r, g_font.line_height,
                           FIELD_FOCUS, 1.0f, fx, cy, fw, ch, &count);
                rnfld_push();
            }
        } else if (pane->search_mode && pane->search_query[0]) {
            name_hit_w = font_text_width(&g_menu_font, e->name);
            // Recherche : les lettres de la requete en BLEU dans le nom (Go To).
            // Ligne selectionnee (texte blanc sur accent) : voile clair, lisible sur le bleu.
            Color nc  = lcol ? labelcolor_to_color(lcol) : (e->is_dir ? th->dir : th->file);
            if (gmk_dim && !rsel) nc.a *= 0.5f;   // ignore par Git : attenue
            // Ligne selectionnee : le cyan clair prevu pour la bande accent (la teinte de survol
            // donnait un bleu fonce sur bleu, mesure #2E405D sur #426BA8 -- illisible).
            Color hlc = rsel ? hl_letters(th, 1) : th->accent;
            emit_text_hl(&g_menu_font, e->name, x_text_r, ty_s, rsel ? sel_t : nc, hlc,
                         pane->search_query, x_text_r, cy, x_nameend - x_text_r - 6 - gmk_w - tag_w, ch);
        } else {
            Color nc = lcol ? labelcolor_to_color(lcol) : (e->is_dir ? th->dir : th->file);
            // Ancetre d'une correspondance : attenue. La hierarchie reste lisible sans que le
            // contexte se confonde avec les resultats. Jamais sur une ligne selectionnee, ou le
            // texte est deja blanc sur accent -- l'attenuer le rendrait illisible.
            if (r_dim && !rsel) nc.a *= 0.45f;
            // Ignore par Git (.gitignore) : attenu lui aussi, plus legerement -- on voit d'un coup
            // d'oeil ce qui ne partira jamais dans un commit, sans que ca se lise comme absent.
            if (gmk_dim && !rsel) nc.a *= 0.5f;
            // Nom TRONQUE avec "..." s'il deborde de sa colonne (ecrasee par un redimensionnement,
            // ou nom tres long) --, au lieu d'une coupe seche par le clip.
            char nmbuf[512];
            char dnbuf[512];
            ellide_menu(nmbuf, sizeof(nmbuf), display_name(e, dnbuf, (int)sizeof(dnbuf)),
                        x_nameend - x_text_r - 6.0f - gmk_w - tag_w);
            name_hit_w = font_text_width(&g_menu_font, nmbuf);
            if (pane->filter[0] && !r_dim) {
                // Filtre actif : la partie du nom qui correspond, en BLEU (memes regles et memes
                // couleurs que la recherche). Un filtre a jokers ou a jetons n'a pas de texte
                // litteral a trouver : le nom reste alors d'une seule couleur.
                Color hlc = rsel ? hl_letters(th, 1) : th->accent;
                emit_text_hl(&g_menu_font, nmbuf, x_text_r, ty_s, rsel ? sel_t : nc, hlc,
                             pane->filter, x_text_r, cy, x_nameend - x_text_r - COL_GAP, ch);
            } else
                font_emit_text(&g_small_arena, &g_menu_font, nmbuf, x_text_r, ty_s, COL(rsel ? sel_t : nc),
                               x_text_r, cy, x_nameend - x_text_r - COL_GAP, ch);
            // Reglage "Souligner au survol" : filet sous le nom de la ligne survolee, de la
            // largeur du texte REEL (nom tronque compris), a une paire de pixels sous la
            // ligne de base. Meme arene que le texte -> meme passe de rendu, donc jamais masque.
            if (g_hover_underline && hov) {
                float uw = font_text_width(&g_menu_font, nmbuf);
                float uy = (float)(int)(ty_s + g_menu_font.line_height - 1.0f);
                push_rect(&g_small_arena, x_text_r, uy, uw, 1.0f, COL(rsel ? sel_t : nc),
                          0.0f, x_text_r, cy, x_nameend - x_text_r - COL_GAP, ch);
            }
        }

        if (gmk_w > 0.0f && !row_rename && !row_echo)
            emit_git_mark(&gmk, rowpath, x_nameend - 6.0f - gmk_w, gmk_w, row->y, row_h, ty_s,
                          x_name, cy, x_nameend - x_name - COL_GAP, ch);
        if (tmask && !row_rename && !row_echo) {
            // Collees au nom ; un nom qui deborde les pousse au bout de la place qui leur est gardee.
            float tx = x_text_r + name_hit_w + 6.0f * g_dpi_scale;
            float tmax = x_nameend - 6.0f - gmk_w - tag_w + 6.0f * g_dpi_scale;
            if (tx > tmax) tx = tmax;
            emit_tag_dots(&g_small_arena, &g_menu_font, th, tmask, tx, row->y + row_h * 0.5f, rsel,
                          x_name, cy, x_nameend - x_name - COL_GAP, ch);
        }

        // CARTE de survol (cf. item_card). Sur le TEXTE du nom : la colonne du Nom est bien plus
        // large que la plupart des noms, et viser le vide a droite d'un nom court faisait
        // surgir une carte qu'on n'avait pas demandee.
        float name_hit_x1 = x_text_r + name_hit_w;
        if (name_hit_x1 > x_nameend) name_hit_x1 = x_nameend;
        if (hov && !row_rename && name_hit_w > 0.0f &&
            g_mouse_x >= (int)x_text_r && g_mouse_x < (int)name_hit_x1)
            item_card(pane, e, 1, rowpath, (float)g_mouse_x + 18.0f * g_dpi_scale, row->y + row_h + 4.0f);

        if (pane->search_mode) {
            // Colonne "Emplacement" : sous-dossier relatif a la racine. CLIQUABLE :
            // survol = accent + soulignement + curseur main ; clic = aller au dossier.
            float x_sd3 = x_size - c_date_w;   // colonne "Modifie le" (triable, C2)
            const char *rel = pane->search_reldir[ridx];
            const char *loc = rel[0] ? rel : ".";
            int lochov = g_mouse_x >= (int)x_type && g_mouse_x < (int)x_sd3 &&
                         g_mouse_y >= row->y && g_mouse_y < row->y + row_h &&
                         !fc_hover_blocked();
            if (lochov) g_hover_link = 1;
            Color locc = lochov ? th->accent : (rsel ? sel_d : th->text_dim);
            char lshow[1100];
            fit_text_left(&g_menu_font, lshow, sizeof(lshow), loc, x_sd3 - x_type - COL_GAP);
            font_emit_text(&g_small_arena, &g_menu_font, lshow, x_type, ty_s, COL(locc),
                           x_type, cy, x_sd3 - x_type - COL_GAP, ch);
            if (lochov) {   // soulignement sous le texte (borne a la colonne)
                float lw4 = font_text_width(&g_menu_font, lshow);
                float mw4 = x_sd3 - x_type - COL_GAP;
                if (lw4 > mw4) lw4 = mw4;
                Color ul = th->accent; ul.a = 0.8f;
                count += push_rect(&g_frame_arena, x_type, ty_s + g_menu_font.line_height + 0.5f,
                                   lw4, 1.0f, COL(ul), 0, x_type, cy, x_sd3 - x_type, ch);
            }
            char sdt[64]; date_fit(e->mtime, sdt, sizeof(sdt), c_date_w - COL_GAP);
            font_emit_text(&g_small_arena, &g_menu_font, sdt, x_sd3, ty_s, COL(rsel ? sel_d : th->text_dim),
                           x_sd3, cy, c_date_w - COL_GAP, ch);
            // Taille (recherche) : alignee a droite dans la derniere colonne.
            char sz[32];
            if (e->is_dir) snprintf(sz, sizeof(sz), "--");          // dossiers : taille non calculee
            else           size_fit(e->size, sz, (int)sizeof(sz), c_size_w - COL_RPAD);
            float tw = font_text_width(&g_menu_font, sz);
            font_emit_text(&g_small_arena, &g_menu_font, sz, x_size + c_size_w - COL_RPAD - tw, ty_s,
                           COL(rsel ? sel_d : th->text_faint), x_size, cy, c_size_w, ch);
        } else {
            // Cellules des colonnes de DROITE, pilotees par le modele (ordre + visibilite reels).
            Color cdim   = rsel ? sel_d : th->text_dim;
            Color cfaint = rsel ? sel_d : th->text_faint;
            for (int j = 0; j < vncol; j++) {
                int   id = vcol_id[j];
                float cx = vcol_x[j] + v->vcol_dx[j], cw = vcol_w[j];   // + offset d'animation (dessin)
                if (id == COL_NAME) continue;   // la cellule du nom (icone+texte) est dessinee plus haut
                if (id == COL_TYPE) {
                    char tp[40], tpf[48]; files_type_label(e, tp, sizeof(tp));
                    fit_text(&g_menu_font, tpf, sizeof(tpf), tp, cw - COL_GAP);
                    font_emit_text(&g_small_arena, &g_menu_font, tpf, cx, ty_s, COL(cdim), cx, cy, cw - COL_GAP, ch);
                } else if (id == COL_DATEMODIFIED) {
                    char dt[64]; date_fit(e->mtime, dt, sizeof(dt), cw - COL_GAP);
                    font_emit_text(&g_small_arena, &g_menu_font, dt, cx, ty_s, COL(cdim), cx, cy, cw - COL_GAP, ch);
                } else if (id == COL_TOTALITEMS) {
                    // Colonne combinee : nb de DOSSIERS a gauche, nb de FICHIERS a droite.
                    if (e->is_dir) {
                        float half = cw * 0.5f;
                        char cnt[16];
                        // Calcul coupe et pas encore demande : chaque moitie est un bouton qui
                        // lance le calcul de CE dossier (cf. dirstat_ask).
                        int ahov = dirstat_ask(pane, fl, e, cx, cx + cw - COL_GAP, (float)row->y, (float)row_h, rowpath);
                        int aleft = ahov && g_mouse_x < (int)(cx + half);
                        if (!e->size_ready)        snprintf(cnt, sizeof(cnt), "%s", dir_pending_mark(pane, e));
                        else if (e->nfolders == 0) snprintf(cnt, sizeof(cnt), "--");
                        else                       files_format_count(e->nfolders, cnt, sizeof(cnt));
                        font_emit_text(&g_small_arena, &g_menu_font, cnt, cx + 2.0f * g_dpi_scale, ty_s,
                                       COL(ahov && aleft ? th->accent : cfaint), cx, cy, half - COL_GAP, ch);
                        if (!e->size_ready)      snprintf(cnt, sizeof(cnt), "%s", dir_pending_mark(pane, e));
                        else if (e->nfiles == 0) snprintf(cnt, sizeof(cnt), "--");
                        else                     files_format_count(e->nfiles, cnt, sizeof(cnt));
                        font_emit_text(&g_small_arena, &g_menu_font, cnt, cx + half + 2.0f * g_dpi_scale, ty_s,
                                       COL(ahov && !aleft ? th->accent : cfaint), cx + half, cy, half - COL_GAP, ch);
                    }
                } else if (id == COL_SIZE) {
                    char sz[32];
                    int shov = dirstat_ask(pane, fl, e, cx, cx + cw, (float)row->y, (float)row_h, rowpath);
                    if (e->is_dir && !e->size_ready) snprintf(sz, sizeof(sz), "%s", dir_pending_mark(pane, e));
                    else if (e->is_dir && e->size == 0) snprintf(sz, sizeof(sz), "--");
                    else size_fit(e->size, sz, (int)sizeof(sz), cw - COL_RPAD);
                    float tw = font_text_width(&g_menu_font, sz);
                    font_emit_text(&g_small_arena, &g_menu_font, sz, cx + cw - COL_RPAD - tw, ty_s,
                                   COL(shov ? th->accent : cfaint), cx, cy, cw, ch);
                } else if (id == COL_PATH) {
                    // Dossier PARENT de l'element, tire du chemin absolu deja calcule pour la
                    // ligne -- la meme source que tout ce qui agit sur elle, quel que soit le
                    // listing (dossier, arbre, recherche, collection). CLIQUABLE : on va au
                    // dossier. C'est le "ouvrir l'emplacement" d'une collection, dont les
                    // membres n'ont pas de dossier commun ou remonter.
                    char pdir[1024];
                    snprintf(pdir, sizeof(pdir), "%s", rowpath);
                    files_path_up(pdir);
                    int phov = g_mouse_x >= (int)cx && g_mouse_x < (int)(cx + cw - COL_GAP) &&
                               g_mouse_y >= row->y && g_mouse_y < row->y + row_h &&
                               !fc_hover_blocked();
                    if (phov) g_hover_link = 1;
                    Color pc = phov ? th->accent : cdim;
                    char pshow[1100];   // AFFICHAGE seul : le clic vise toujours pdir entier
                    fit_text_left(&g_menu_font, pshow, sizeof(pshow), pdir, cw - COL_GAP);
                    font_emit_text(&g_small_arena, &g_menu_font, pshow, cx, ty_s, COL(pc), cx, cy, cw - COL_GAP, ch);
                    if (phov) {
                        float lw5 = font_text_width(&g_menu_font, pshow), mw5 = cw - COL_GAP;
                        if (lw5 > mw5) lw5 = mw5;
                        Color ul = th->accent; ul.a = 0.8f;
                        count += push_rect(&g_frame_arena, cx, ty_s + g_menu_font.line_height + 0.5f,
                                           lw5, 1.0f, COL(ul), 0, cx, cy, cw, ch);
                        if (g_click) { snprintf(g_nav_path, sizeof(g_nav_path), "%s", pdir); g_click = 0; }
                    }
                } else if (id == COL_DATECREATED || id == COL_DATEACCESSED) {
                    unsigned long long tv = (id == COL_DATECREATED) ? e->ctime : e->atime;
                    char dt[64];
                    if (tv) date_fit(tv, dt, sizeof(dt), cw - COL_GAP);   // 0 = inconnue (ex. entrees ZIP)
                    else    snprintf(dt, sizeof(dt), "--");
                    font_emit_text(&g_small_arena, &g_menu_font, dt, cx, ty_s, COL(cdim), cx, cy, cw - COL_GAP, ch);
                } else if (id == COL_VOLUMEUSAGE || id == COL_FOLDERUSAGE) {
                    // JAUGE d'utilisation : cadre 1px arrondi gris moyen, interieur gris tres
                    // clair, hauteur ~17px, pourcentage centre en gris. Ratio =
                    // taille / capacite du volume OU / total du dossier courant.
                    double tot = (id == COL_VOLUMEUSAGE) ? v->vol_total : v->fold_total;
                    double ratio = (tot > 0.0) ? (double)e->size / tot : 0.0;
                    if (e->is_dir && !e->size_ready) ratio = 0.0;   // taille pas encore connue
                    if (ratio > 1.0) ratio = 1.0;
                    float gx = cx + 2.0f * g_dpi_scale, gw = cw - 14.0f * g_dpi_scale, gh = 17.0f * g_dpi_scale;
                    float gy = row->y + (row_h - gh) * 0.5f;
                    if (gw > 24.0f * g_dpi_scale) {
                        Color gbd = th->separator;   // etait #C6C6C7 en dur
                        count += push_rect(&g_frame_arena, gx, gy, gw, gh, COL(gbd), 3.0f * g_dpi_scale, cx, cy, cw, ch);
                        count += push_rect(&g_frame_arena, gx + 1.0f, gy + 1.0f, gw - 2.0f, gh - 2.0f,
                                           COL(th->menu_bg), 2.0f * g_dpi_scale, cx, cy, cw, ch);
                        float fw3 = (gw - 2.0f) * (float)ratio;         // remplissage : accent adouci
                        if (fw3 > 0.75f) {
                            Color gfl = th->accent; gfl.a = 0.45f;
                            count += push_rect(&g_frame_arena, gx + 1.0f, gy + 1.0f, fw3, gh - 2.0f,
                                               COL(gfl), 2.0f * g_dpi_scale, gx + 1.0f, gy, gw - 2.0f, gh);
                        }
                        char pct[16];
                        double p = ratio * 100.0;
                        if      (p < 0.05) snprintf(pct, sizeof(pct), "0%%");
                        else if (p < 10.0) snprintf(pct, sizeof(pct), "%.1f%%", p);
                        else               snprintf(pct, sizeof(pct), "%.0f%%", p);
                        float pw3 = font_text_width(&g_menu_font, pct);
                        font_emit_text(&g_small_arena, &g_menu_font, pct, gx + (gw - pw3) * 0.5f, ty_s,
                                       COL(rsel ? sel_d : th->text_dim), cx, cy, cw, ch);
                    }
                }
                // Colonnes Vide* (espaceurs) : cellules vides, c'est leur raison d'etre.
            }
        }
        // Voile de CREATION : grise cette ligne (toutes sauf celle en cours de creation). Pousse
        // dans g_small_arena APRES le texte de la ligne -> il recouvre nom+colonnes (passe 2, au
        // dessus de g_frame_arena). Le fichier neuf reste net, les autres s'effacent en gris.
        // VOILE : une autre ligne est en renommage. Un rectangle dans la PETITE arene, rendue en
        // dernier : c'est le seul endroit d'ou l'on couvre a la fois les formes et les textes de
        // la ligne, qui vivent dans deux arenes differentes et donc dans deux passes de rendu.
        if (dim_row) {
            Color veil = th->panel; veil.a = 0.55f;
            float vw = v->row_w;
            push_rect(&g_small_arena, v->list_x, row->y, vw, row_h - 1.0f,
                      COL(veil), 0.0f, row->clip_x, row->clip_y, row->clip_w, row->clip_h);
        }
    }
    return count;
}

// Emet (par-dessus les fonds deja emis par ui_emit_shapes) le contenu d'UN panneau : barre
// d'outils, puis SA vue (cascade, treemap, Ce PC, grille, ou liste / Details), la barre de
// defilement, l'indicateur d'indexation et le voile des panneaux inactifs. Nb de shapes.
// Opacite du voile pose sur un panneau inactif, pour que son contenu garde g_inactive_opacity %
// de son contraste TEL QU'ON LE VOIT. Avec un melange en sRGB, c'est simplement 1 - p. Avec un
// melange LINEAIRE (D3D11), un voile de 1 - p en laisse bien plus a l'oeil : mesure au pixel,
// 60 % rendait ~75 % du contraste. On resout donc l'alpha pour une teinte de texte : apres
// melange, sa luminance sRGB doit etre a p de son ecart au fond. En lineaire, l'attenuation
// percue varie un peu avec la luminance (le texte discret s'eteint plus que le principal) : on
// vise le MILIEU entre texte principal et secondaire, ce que montre une liste (noms, dates).
static float srgb_to_linear(float c) {
    return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f);
}
static float inactive_veil_alpha(const Theme *th) {
    float p = (float)g_inactive_opacity / 100.0f;
    if (!renderer_blends_linear()) return 1.0f - p;
    float t = 0.5f * ((0.2126f * th->text.r     + 0.7152f * th->text.g     + 0.0722f * th->text.b) +
                      (0.2126f * th->text_dim.r + 0.7152f * th->text_dim.g + 0.0722f * th->text_dim.b));
    float b = 0.2126f * th->panel.r + 0.7152f * th->panel.g + 0.0722f * th->panel.b;
    float lt = srgb_to_linear(t), lb = srgb_to_linear(b), lg = srgb_to_linear(b + p * (t - b));
    if (fabsf(lt - lb) < 1e-4f) return 1.0f - p;   // texte confondu avec le fond : rien a viser
    float a = (lt - lg) / (lt - lb);               // lineaire(t)(1-a) + lineaire(b)a = lineaire(cible)
    return a < 0.0f ? 0.0f : (a > 1.0f ? 1.0f : a);
}

static int pane_emit(const Theme *th, Pane *pane, const PaneView *v, int w, int h) {
    // Champs du renommage multiple : seuls ceux dessines CETTE frame recevront un clic -- une ligne
    // sortie de la vue garderait sinon un rectangle perime, par-dessus une autre.
    if (pane == P) for (int i = 0; i < g_mr_n; i++) g_mr_info[i].gw = 0.0f;
    int count = 0;

    count += emit_pane_toolbar(th, pane, v, w, h);   // precedent / suivant, fil d'Ariane, filtre

    // ===== VUE EN CASCADE : colonnes successives a la place de la liste =====
    if (v->is_miller) {
        count += emit_miller(th, pane, v, w, h);
        return count;
    }

    // ===== VUE TREEMAP : mosaique des tailles a la place de la liste =====
    if (v->is_treemap) {
        count += emit_treemap(th, pane, v, w, h);
        return count;
    }

    // ===== VUE "Ce PC" : liste des lecteurs =====
    if (v->is_thispc) return count + emit_thispc_view(th, pane, v, w, h);

    // ===== Grille d'icones, ou liste / Details (en-tetes de colonnes + lignes) =====
    if (v->is_grid) {
        count += emit_grid_view(th, pane, v, w, h);
    } else {
        count += emit_col_headers(th, pane, v, w, h);
        count += emit_list_rows(th, pane, v, w, h);
    }

    // Barre de scroll a droite de la liste (piste + curseur).
    if (v->has_bar)
        scroll_draw(&g_frame_arena, th, &SCROLL_PANE, &pane->sv, 1.0f, 0, 0, 0, 0, &count);

    // Overlay "Indexation en cours" centre dans la zone liste tant que le merge final
    // n'a pas tourne (architecture C1 : la liste est strictement vide pendant l'index).
    // Sans cet overlay, le user voit une page totalement vide qui donne l'impression
    // que rien ne se passe ; le spinner d'onglet seul est trop discret.
    if (pane->search_mode && pane->searching && !pane->search_done) {
        float lx = v->list_x, ly = v->list_y, lw = v->inner_w, lh = v->list_h;
        float cxo = lx + lw * 0.5f;
        float cyo = ly + lh * 0.35f;
        float spr = 22.0f;
        count += push_spinner(&g_frame_arena, cxo, cyo, spr, th->accent,
                              GetTickCount(), lx, ly, lw, lh);
        const char *msg = tr(STR_INDEXING);
        float mw = font_text_width(&g_font, msg);
        float my = cyo + spr + 18.0f;
        count += font_emit_text(&g_frame_arena, &g_font, msg,
                                cxo - mw * 0.5f, my, COL(th->text),
                                lx, ly, lw, lh);
        char info[128], tf[16], tu[16];
        unsigned long long ms = pane->search_t0_ms ? (GetTickCount64() - pane->search_t0_ms) : 0;
        files_format_count((unsigned)pane->search_total_folders, tf, sizeof(tf));
        files_format_count((unsigned)pane->search_total_files,   tu, sizeof(tu));
        snprintf(info, sizeof(info), "%.2f s  \xC2\xB7  %s dossiers  \xC2\xB7  %s fichiers",
                 (double)ms / 1000.0, tf, tu);
        float iw = font_text_width(&g_font, info);
        float iy = my + g_font.line_height + 8.0f;
        count += font_emit_text(&g_frame_arena, &g_font, info,
                                cxo - iw * 0.5f, iy, COL(th->text_dim),
                                lx, ly, lw, lh);
    }

    // Reglage "Opacite du panneau inactif" : voile de la couleur du panneau sur le contenu des
    // panneaux qui n'ont PAS le focus, pour que l'actif ressorte. Pousse dans g_small_arena, la
    // passe dessinee PAR-DESSUS -- il faut couvrir aussi les textes de liste, qui y vivent
    // (un voile dans g_frame_arena passerait sous eux et n'attenuerait que les fonds).
    if (g_inactive_opacity < 100 && (int)(pane - g_tabs) != g_active) {
        Box *cb = v->content;
        Color veil = th->panel;
        veil.a = inactive_veil_alpha(th);
        push_rect(&g_small_arena, cb->x, cb->y, cb->w, cb->h, COL(veil), 0.0f,
                  cb->clip_x, cb->clip_y, cb->clip_w, cb->clip_h);
    }
    return count;
}

// Parcourt l'arbre, attribue un rectangle a chaque noeud. Chaque feuille reserve sa
// barre d'onglets en haut (LEAF_TAB_H) et construit son contenu (via pane_build) dans
// le reste. tabw est calcule ici pour que le hit-test souris (drag) y corresponde.
// =============================== § Layout arbre ===============================
// VERSION WEB : le contenu d'un panneau est une CARTE posee sur le fond de la fenetre, en
// retrait sous la barre d'onglets. Meme calcul pour la mise en page et pour son contour.
// Un panneau qui touche le BAS de la fenetre laisse la place a la barre d'etat : la carte
// s'arrete au-dessus, la barre se pose sur le fond (elle passait sur les dernieres lignes).
static void web_card_rect(float x, float cy, float w, float chh,
                          float *ox, float *oy, float *ow, float *oh) {
    int at_bottom = (cy + chh) >= g_panes_bottom - 1.0f;
    *ox = x + WEB_CARD_M; *oy = cy + WEB_CARD_TOP;
    *ow = w - 2.0f * WEB_CARD_M;
    *oh = chh - WEB_CARD_TOP - (at_bottom ? WEB_FOOT_H + 2.0f * g_dpi_scale : WEB_CARD_M);
    if (*ow < 1.0f) *ow = 1.0f;
    if (*oh < 1.0f) *oh = 1.0f;
}

static void layout_node(UiContext *ui, const Theme *th, PaneNode *n,
                        float x, float y, float w, float h, int wnd_w, int wnd_h) {
    n->x = x; n->y = y; n->w = w; n->h = h;
    n->hx = leaf_is_topleft(n) ? 0.0f : x;   // tete du coin haut-gauche : au-dessus de la barre laterale
    if (n->kind == NODE_LEAF) {
        int   multi    = (g_root->kind == NODE_SPLIT);
        float reserved = (26.0f + (multi ? 22.0f : 0.0f)) * g_dpi_scale;   // bouton + (et fermer-panneau)
        // Zones PERDUES pour les onglets, a deduire aussi : les boutons FENETRE si la barre
        // touche le coin haut-droit, et le decalage gauche (2 boutons sidebar / ecart d'onglet)
        // pour la barre haut-gauche. Sans ca, avec beaucoup d'onglets, le "+" finissait SOUS
        // le chevron du header, inutilisable.
        if (y < LEAF_TAB_H + 4.0f && (x + w) >= (float)wnd_w - 2.0f) reserved += TOPRIGHT_RESERVE;
        // Tete etendue a gauche (coin haut-gauche) : la largeur gagnee, moins le retrait des onglets.
        reserved += leaf_tabs_lr(n) - (x - n->hx);
        float avail    = w - reserved; if (avail < 1.0f) avail = 1.0f;
        float tw = 194.0f * g_dpi_scale;   // largeur d'onglet alignee (blanc visible ~189px ; tw inclut les retraits)
        if (n->ntabs > 0 && n->ntabs * tw > avail) tw = avail / n->ntabs;
        // Sous la largeur minimale, les onglets ne se serrent plus : la rangee montre ceux qui
        // TIENNENT. Laisser deborder les posait sous le "+", la croix du panneau et les boutons de
        // la fenetre (a forte echelle, ou un panneau etroit en porte vite trop). Les autres
        // restent au selecteur d'onglets ; l'actif, lui, est toujours montre.
        int vis = n->ntabs;
        if (tw < 60.0f * g_dpi_scale) {
            tw = 60.0f * g_dpi_scale;
            vis = (int)(avail / tw);
            if (vis < 1) vis = 1;
            if (vis > n->ntabs) vis = n->ntabs;
        }
        if (n->tab0 > n->active) n->tab0 = n->active;
        if (n->active >= n->tab0 + vis) n->tab0 = n->active - vis + 1;
        if (n->tab0 > n->ntabs - vis) n->tab0 = n->ntabs - vis;
        if (n->tab0 < 0) n->tab0 = 0;
        n->tabvis = vis;
        n->tabw = tw;

        float cy = y + LEAF_HEAD_H, chh = h - LEAF_HEAD_H;
        if (chh < 1.0f) chh = 1.0f;
        n->view = arena_push_struct(&g_frame_arena, PaneView);
        n->view->tb_x = n->hx; n->view->tb_y = y + LEAF_TAB_H;   // la barre d'outils, sous les onglets
        n->view->tb_w = x + w - n->hx; n->view->tb_h = PANE_TB_H;
        if (g_web_ui) {   // le fond de la fenetre autour de la carte, puis la carte en retrait
            Box *bg = ui_push_at(ui, x, cy, w, chh);
            box_color(bg, th->base);
            ui_pop(ui);
            float kx, ky, kw, kh;
            web_card_rect(x, cy, w, chh, &kx, &ky, &kw, &kh);
            pane_build(ui, th, &g_tabs[n->tabs[n->active]], n, n == g_focus_leaf,
                       kx, ky, kw, kh, wnd_w, wnd_h, n->view);
        } else {
#ifdef FC_PERF_TRACE
        double _pb0 = now_ms();
#endif
        pane_build(ui, th, &g_tabs[n->tabs[n->active]], n, n == g_focus_leaf,
                   x, cy, w, chh, wnd_w, wnd_h, n->view);
#ifdef FC_PERF_TRACE
        double _pbd = now_ms() - _pb0;
        if (_pbd > 8.0) LOG("perf: pane_build \"%s\" %.1f ms", g_tabs[n->tabs[n->active]].dir, _pbd);
#endif
        }
        return;
    }
    if (n->dir == SPLIT_V) {
        float aw = ui_split_left_width(w, DIV_W, n->ratio, 160.0f * g_dpi_scale);   // largeur minimale d'un panneau, logique
        layout_node(ui, th, n->a, x, y, aw, h, wnd_w, wnd_h);
        layout_node(ui, th, n->b, x + aw + DIV_W, y, w - aw - DIV_W, h, wnd_w, wnd_h);
    } else {
        float ah = ui_split_left_width(h, DIV_W, n->ratio, 120.0f * g_dpi_scale);
        layout_node(ui, th, n->a, x, y, w, ah, wnd_w, wnd_h);
        layout_node(ui, th, n->b, x, y + ah + DIV_W, w, h - ah - DIV_W, wnd_w, wnd_h);
    }
}

// Dessine la barre d'onglets d'UN panneau (onglets + croix + bouton "+", et le bouton
// fermer-panneau s'il y a plus d'un panneau). Detecte les clics (× / + / fermer).
// Couleur de la bande titre / barre d'onglets : legerement ASSOMBRIE quand la fenetre a le
// focus (#EBEBEB actif vs #F8F8F8 inactif) -> l'onglet actif blanc ressort.
static Color titlebar_fill(const Theme *th) {
    Color c = th->base;
    if (g_win_active) { c.r *= 0.947f; c.g *= 0.947f; c.b *= 0.947f; }
    return c;
}

// Contour des onglets (et ligne du bas, pieds evases) : part de la teinte du texte discret dans le
// melange avec le fond. Un trait d'un pixel, a peine plus clair que la barre : il dessine l'onglet
// sans l'encadrer.
#define TAB_EDGE 0.16f
// Espace au-dessus des onglets, fenetre non agrandie. Windows peint son liseré de fenetre sur la
// premiere ligne : il en mange un pixel, d'ou 5 pour en voir 4.
#define TAB_TOPGAP (5.0f * k)
#define TAB_GROW_SPEED 19.0f   // 95 % de la largeur en ~160 ms
static int emit_leaf_tabs(const Theme *th, PaneNode *n, int w, int h) {
    int   count = 0;
    float sx = n->x, sy = n->y, sw = n->w, tw = n->tabw;
    // Cette barre touche-t-elle le coin haut-droit (sous les boutons fenetre) ? Si oui, on
    // reserve leur largeur a droite : la croix de panneau / le "+" ne passent pas dessous.
    float winbtn_reserve = (sy < LEAF_TAB_H + 4.0f && (sx + sw) >= (float)w - 2.0f) ? TOPRIGHT_RESERVE : 0.0f;
    // Decalage des onglets vers la DROITE pour laisser la place aux 2 boutons (hamburger/bascule)
    // a gauche. Suit la largeur ANIMEE : 1er onglet = max(sx, SB_BTNZONE) -> glisse avec la sidebar
    // puis se cale a SB_BTNZONE. (Meme formule que le hit-test.)
    // Tete du coin haut-gauche : elle commence au bord de la fenetre, au-dessus de la barre laterale ;
    // ses onglets, apres les boutons de la barre laterale (position FIXE : cf. sbbtn_tog_x).
    sw += sx - n->hx; sx = n->hx;
    float lr = leaf_tabs_lr(n);
    float bgx = sx, bgw = sw;   // fond + ligne du bas : PLEINE largeur (jusqu'au bord/la sidebar)
    // Barre d'outils, sous les onglets : le fond de la carte (l'onglet actif s'y raccorde). Elle
    // deborde un peu sur le contenu en design explorateur, pour couvrir ses coins arrondis -- le
    // contenu (titres de colonnes) se dessine ensuite par-dessus.
    {
        float tby = sy + LEAF_TAB_H, tbh = PANE_TB_H;
        count += push_rect(&g_frame_arena, bgx, tby, bgw, tbh, COL(th->panel), 0, 0, 0, (float)w, (float)h);
        if (!g_web_ui)   // le debord : sur le panneau seul (a gauche, la barre laterale commence ici)
            count += push_rect(&g_frame_arena, n->x, tby + tbh, n->w, 9.0f * g_dpi_scale,
                               COL(th->panel), 0, 0, 0, (float)w, (float)h);
        count += push_rect(&g_frame_arena, bgx, tby + tbh - 1.0f, bgw, 1.0f,
                           COL(th->separator), 0, 0, 0, (float)w, (float)h);
    }
    sx += lr; sw -= lr;   // seuls les ONGLETS (et le "+") se decalent
    float lh = g_font.line_height;
    const float k = g_dpi_scale;   // echelle de l'ecran : toutes les longueurs la suivent
    float ic = (float)icons_size();   // icone d'onglet a sa taille normale (16 px a 100 %)
    int   multi = (g_root->kind == NODE_SPLIT);

    // Fond de la barre d'onglets = gris CLAIR : l'onglet actif BLANC
    // ressort dessus naturellement (sinon, barre blanche + onglet blanc = il faut un gros
    // contour, et l'onglet ressemble a une boite/champ au lieu d'un onglet).
    // Version web : les onglets sont des PASTILLES posees sur le fond, au-dessus de la carte du
    // contenu -- ni barre de titre ni ligne de jonction (rien a fusionner avec la carte).
    count += push_rect(&g_frame_arena, bgx, sy, bgw, LEAF_TAB_H, COL(g_web_ui ? th->panel : titlebar_fill(th)), 0, 0, 0, (float)w, (float)h);
    // Ligne horizontale en bas de la barre (separateur barre/contenu) : court sur TOUTE la
    // largeur. L'onglet actif (dessine apres) la couvre sous lui -> le contour "se poursuit"
    // de chaque cote de l'onglet.
    if (!g_web_ui) { Color bl = { th->text_faint.r * TAB_EDGE + th->panel.r * (1.0f - TAB_EDGE),       // MEME hairline opaque que
                   th->text_faint.g * TAB_EDGE + th->panel.g * (1.0f - TAB_EDGE),       // le contour de l'onglet :
                   th->text_faint.b * TAB_EDGE + th->panel.b * (1.0f - TAB_EDGE), 1.0f };   // epaisseur/teinte UNIFORMES
      count += push_rect(&g_frame_arena, bgx, sy + LEAF_TAB_H - 1.0f, bgw, 1.0f, COL(bl), 0, 0, 0, (float)w, (float)h); }

    // Onglet NEUF (absent a l'image precedente) : il s'elargit depuis zero, le "+" et ceux qui le
    // suivent se decalent avec lui, et son contenu apparait en fondu. Purement visuel : les clics
    // visent deja la place finale, comme pour le deplacement des colonnes.
    if (n->nseen >= 0) {
        for (int i = 0; i < n->ntabs; i++) {
            int was = 0;
            for (int j = 0; j < n->nseen && !was; j++) was = (n->seen[j] == n->tabs[i]);
            if (!was && g_anim_enabled) { n->grow_tab = n->tabs[i]; n->grow_g = 0.0f; }
        }
    } else n->grow_tab = -1;
    memcpy(n->seen, n->tabs, (size_t)n->ntabs * sizeof(int));
    n->nseen = n->ntabs;
    float grow = 1.0f;
    if (n->grow_tab >= 0) {
        int there = 0;
        for (int i = 0; i < n->ntabs; i++) there |= (n->tabs[i] == n->grow_tab);
        int moving = !there ? 0 : n->grow_g <= 0.0f ? ui_anim_start(&n->grow_g, 1.0f, TAB_GROW_SPEED, 0.002f)
                                                     : ui_anim(&n->grow_g, 1.0f, TAB_GROW_SPEED, 0.002f);
        if (moving) { grow = n->grow_g; g_dirty = 1; }
        else n->grow_tab = -1;
    }
    float gx = sx;
    for (int i = n->tab0; i < n->tab0 + n->tabvis && i < n->ntabs; i++) {
        int growing = (n->tabs[i] == n->grow_tab && grow < 1.0f);
        float vw = growing ? tw * grow : tw;
        float tx = gx;
        gx += vw;
        size_t ink0 = g_frame_arena.pos;   // debut de son contenu (fondu), repose plus bas
        int active = (i == n->active);
        {   // deposer sur un onglet = dans le dossier de CET onglet (meme inactif)
            Pane *tdd = &g_tabs[n->tabs[i]];
            if (!tdd->is_thispc && !tdd->search_mode && tdd->dir[0])
                dnd_reg_rect(tx, sy, vw, LEAF_TAB_H, 2, tdd->dir);
        }
        int thov = (g_mouse_x >= tx && g_mouse_x < tx + vw && g_mouse_y >= sy && g_mouse_y < sy + LEAF_TAB_H);
        float cxx = tx + vw - 33.0f * k;   // bouton croix : centre a ~22px du bord droit (// sa pastille s'arrete ~9px AVANT le bord de l'onglet)
        int chov = (g_mouse_x >= cxx && g_mouse_x < cxx + 18.0f * g_dpi_scale && g_mouse_y >= sy && g_mouse_y < sy + LEAF_TAB_H);
        // (Le curseur sur l'onglet est gere dans WM_SETCURSOR : fleche standard, pas de main.)
        // Onglet : arrondi en HAUT seulement, plaque au contenu en dessous (PAS d'espace,
        // taille pleine). Astuce : on dessine un rect arrondi qui DEBORDE sous la barre
        // (hauteur LEAF_TAB_H + 8) ; le clip = la barre coupe le bas -> coins hauts arrondis,
        // bord bas droit et flush. (active = blanc ; survol = voile ; inactif = plat.)
        // Onglet = carte arrondie sur TOUS les coins (haut ET bas) avec un
        // CONTOUR clair. Petite marge en bas, invisible sur la barre claire. (active = carte
        // bordee ; survol = voile ; inactif = plat.)
        if (g_web_ui) {
            // Pastille : la meme forme que le segment courant du fil d'Ariane (accent doux) ; au
            // survol, un voile. La GEOMETRIE de l'onglet ne change pas : le hit-test reste le meme.
            if (active || (thov && !chov)) {
                float ph = LEAF_TAB_H - 6.0f * k, py2 = sy + (LEAF_TAB_H - ph) * 0.5f;
                Color pf = active ? th->accent_dim : th->text;
                if (!active) pf.a = 0.06f;
                count += push_rect(&g_frame_arena, tx + 2.0f * k, py2, vw - 6.0f * k, ph,
                                   COL(pf), ph * 0.5f, sx, sy, sw, LEAF_TAB_H);
            }
        } else if (active) {
            // Onglet : coins HAUT arrondis (rayon par coin), coins BAS droits, bord bas absent,
            // blanc jusqu'au contenu -> FUSION. Puis flares concaves (composition) qui evasent
            // les coins du bas vers l'exterieur pour rejoindre le contenu.
            // Gap au-dessus de l'onglet actif : 1px MAXIMISE (colle au bord, Fitts), 4px en
            // fenetre normale (l'onglet "flotte" dans la bande).
            float topgap = IsZoomed(g_hwnd) ? 1.0f : TAB_TOPGAP;
            float bb = sy + LEAF_TAB_H, top = sy + topgap, fr = 4.0f * k, rt = 9.0f * k;   // evasement bas 4px + arrondi haut ~5,5px rendus
            float xl = tx, xr = tx + vw - 2.0f * k;
            // Trait "hairline" OPAQUE (1px #D8 IDENTIQUE partout -- sur la barre
            // comme sur le blanc). Un alpha translucide rendrait plus clair sur le blanc.
            Color brd = { th->text_faint.r * TAB_EDGE + th->panel.r * (1.0f - TAB_EDGE),
                          th->text_faint.g * TAB_EDGE + th->panel.g * (1.0f - TAB_EDGE),
                          th->text_faint.b * TAB_EDGE + th->panel.b * (1.0f - TAB_EDGE), 1.0f };
            // Fenetre divisee : l'onglet courant du panneau FOCUS prend le fond du contenu et se
            // soude a lui ; celui d'un panneau inactif garde son contour mais prend le fond de la
            // barre -- il ne se raccorde plus a rien. Avec le voile du contenu, c'est ce qui
            // designe le panneau actif.
            Color body = (multi && n != g_focus_leaf) ? titlebar_fill(th) : th->panel;
            // Corps BLANC (arrondi en haut, plonge jusqu'au contenu -> fusion).
            count += push_rect4(&g_frame_arena, xl, top, xr - xl, bb - top,
                                COL(body), rt, rt, 0.0f, 0.0f, sx, sy, sw, LEAF_TAB_H);
            // CONTOUR au TRAIT (mode "ring" du shader) : UNE forme -> intensite constante dans
            // les courbes (2 rects SDF superposes s'y diluaient). Centre sur le bord du corps ;
            // la geometrie descend sous la barre mais le CLIP s'arrete la ou les flares prennent
            // le relais -> pas de bord bas.
            count += push_ring4(&g_frame_arena, xl + 0.5f, top + 0.5f, (xr - xl) - 1.0f, bb - top,
                                brd.r, brd.g, brd.b, brd.a, rt, rt, 0.0f, 0.0f, 1.0f,
                                sx, sy, sw, (bb - fr) - sy);
            // FLARES concaves : cercle de rayon fr TANGENT au trait vertical (x = bord -/+ 0.5)
            // ET a la ligne du bas (y = bb - 0.5) -> raccord geometrique exact, sans retouche.
            // Pied blanc (quadrant) -> creux gris (disque) -> arc au trait (cercle-ring), le tout
            // clippe au quadrant du flare.
            {
                float fcx = (xr - 0.5f) + fr, fcy = (bb - 0.5f) - fr;   // centre (cote droit)
                float qx2 = xr - 0.5f, qy2 = fcy + 0.5f, qh = fr, qw = fr + 0.5f;
                // Quadrant JUSQU'A bb et 1/2 px AU-DELA de la tangence : il efface la ligne du
                // bas dessous (sinon l'arc tangent s'empile dessus -> tache), et le pixel de
                // tangence ne tombe plus PILE sur le bord du clip (epsilon flottant -> trou).
                count += push_rect(&g_frame_arena, qx2, qy2, qw, qh, COL(body), 0, qx2, qy2, qw, qh);
                count += push_rect(&g_frame_arena, fcx - fr, fcy - fr, 2.0f * fr, 2.0f * fr,
                                   COL(titlebar_fill(th)), fr, qx2, qy2, qw, qh);
                count += push_ring4(&g_frame_arena, fcx - fr, fcy - fr, 2.0f * fr, 2.0f * fr,
                                    brd.r, brd.g, brd.b, brd.a, fr, fr, fr, fr, 1.0f, qx2, qy2, qw, qh);
            }
            // Flare gauche si l'onglet n'est pas le 1er (place dans la barre) OU si le panneau est
            // le plus a GAUCHE (la barre court au-dessus de la sidebar -> il y a la place a gauche).
            if (xl > bgx + 1.0f || bgx <= g_content_left + 1.0f) {
                float fcx = (xl + 0.5f) - fr, fcy = (bb - 0.5f) - fr;   // centre (cote gauche)
                float qx2 = fcx - 0.5f, qy2 = fcy + 0.5f, qh = fr, qw = fr + 1.0f;   // (cf. droit)
                count += push_rect(&g_frame_arena, qx2, qy2, qw, qh, COL(body), 0, qx2, qy2, qw, qh);
                count += push_rect(&g_frame_arena, fcx - fr, fcy - fr, 2.0f * fr, 2.0f * fr,
                                   COL(titlebar_fill(th)), fr, qx2, qy2, qw, qh);
                count += push_ring4(&g_frame_arena, fcx - fr, fcy - fr, 2.0f * fr, 2.0f * fr,
                                    brd.r, brd.g, brd.b, brd.a, fr, fr, fr, fr, 1.0f, qx2, qy2, qw, qh);
            } else {
                // Pas de flare a gauche (onglet colle au bord) : on PROLONGE le bord gauche
                // jusqu'a la ligne du bas, sinon il reste un bout de contour en l'air.
                count += push_rect(&g_frame_arena, xl, bb - 0.5f - fr, 1.0f, fr + 0.5f, COL(brd), 0, sx, sy, sw, LEAF_TAB_H);
            }
        } else if (thov && !chov) {   // survol du CORPS (pas la croix) : bleu plein bord a bord, pas de liseré blanc
            float tg = IsZoomed(g_hwnd) ? 1.0f : TAB_TOPGAP;   // meme gap haut que l'onglet actif
            count += push_rect(&g_frame_arena, tx, sy + tg, vw - 2.0f * k, LEAF_TAB_H - tg - 1.0f,
                               COL(theme_hover_fill(th)), 8 * k, sx, sy, sw, LEAF_TAB_H);   // fond de survol, sans contour
        }
        // Fin separateur vertical au bord DROIT de chaque onglet INACTIF,
        // sauf si l'onglet suivant est l'actif (son propre contour fait la separation).
        if (!g_web_ui && !active && (i + 1 >= n->ntabs || i + 1 != n->active)) {
            Color vsep = th->text_faint; vsep.a = 0.35f;
            count += push_rect(&g_frame_arena, tx + vw - 1.0f, sy + (LEAF_TAB_H - 14.0f * k) * 0.5f, 1.0f, 14.0f * k,
                               COL(vsep), 0, sx, sy, sw, LEAF_TAB_H);
        }

        ink0 = g_frame_arena.pos;
        // Icone et titre centres sur la partie VISIBLE de l'onglet (sous l'espace du haut), comme la
        // croix -- centres sur toute la bande, ils remontaient de 2 px et collaient au bord haut.
        float tabmid0 = g_web_ui ? sy + LEAF_TAB_H * 0.5f
                                 : sy + ((IsZoomed(g_hwnd) ? 1.0f : TAB_TOPGAP) + (LEAF_TAB_H - 1.0f)) * 0.5f;
        float iy = floorf(tabmid0 - ic * 0.5f + 0.5f);
        Pane *tp = &g_tabs[n->tabs[i]];
        int busy = tp->scanning || (tp->search_mode && !tp->search_done);
        if (busy) {   // chargement -> spinner anime a la place de l'icone du dossier
            count += push_spinner(&g_frame_arena, tx + 11.0f * k + ic * 0.5f, iy + ic * 0.5f,
                                  ic * 0.5f, th->accent, GetTickCount(), tx, sy, vw, LEAF_TAB_H);
        } else {
            float u0, v0, u1, v1;
            if (!places_drive_icon(tp->dir, &u0, &v0, &u1, &v1) &&   // racine de lecteur -> icone de DISQUE (cache, I/O-free)
                !places_known_icon(tp->dir, &u0, &v0, &u1, &v1))     // dossier connu -> son icone speciale (Telechargements...)
                icons_get(tp->dir, 1, 0, &u0, &v0, &u1, &v1);       // sinon : icone de dossier/fichier
            count += push_icon(&g_frame_arena, tx + 11.0f * k, iy, ic, u0, v0, u1, v1, tx, sy, vw, LEAF_TAB_H);
        }

        char lbl[128]; tab_display_label(n->tabs[i], lbl, sizeof(lbl));
        int renaming = (n->tabs[i] == g_tabren_tab);
        float lx = tx + 11.0f * k + ic + 6.0f * k;
        float lmax = tx + vw - 35.0f * k - lx;   // largeur du titre (la croix garde sa place)
        if (growing) {   // en train de s'elargir : le nom se raccourcit proprement, pas coupe dans une lettre
            char lshort[128];
            if (lmax > 0.0f) name_ellide(lshort, sizeof(lshort), lbl, lmax); else lshort[0] = 0;
            snprintf(lbl, sizeof(lbl), "%s", lshort);
        }
        // Titre MOINS epais que le quasi-noir : melange text/text_dim pour l'actif.
        Color tcol;
        if (active) { tcol.r = th->text.r * 0.6f + th->text_dim.r * 0.4f;
                      tcol.g = th->text.g * 0.6f + th->text_dim.g * 0.4f;
                      tcol.b = th->text.b * 0.6f + th->text_dim.b * 0.4f; tcol.a = 1.0f; }
        else tcol = th->text_dim;
        if (g_web_ui && active) tcol = th->accent;   // pastille active : texte accent
        // Onglet homonyme d'un autre : "output · disney", la precision plus discrete. C'est elle
        // qui distingue -- si tout ne tient pas, c'est le NOM qui se raccourcit, pas elle.
        char hint[80], hpart[96];
        float hw = 0.0f;
        if (!renaming && tab_label_hint(n->tabs[i], hint, sizeof(hint))) {
            snprintf(hpart, sizeof(hpart), " \xC2\xB7 %s", hint);
            hw = font_text_width(&g_font, hpart);
            if (hw > lmax * 0.6f) hw = lmax * 0.6f;   // une precision demesuree laisse voir le nom
            char lshort[128];
            name_ellide(lshort, sizeof(lshort), lbl, lmax - hw);
            snprintf(lbl, sizeof(lbl), "%s", lshort);
        }
        float lty = floorf(tabmid0 - lh * 0.5f + 0.5f);
        if (renaming) {
            // Renommage sur place : le champ prend la place du titre. Son invite rappelle le nom
            // automatique, celui qu'un champ vide rendra.
            char autolbl[80];
            tab_label(tp->dir, autolbl, sizeof(autolbl));
            float fx = lx - 4.0f * k, fy = sy + 6.0f * k, fw = lmax + 8.0f * k, fh = LEAF_TAB_H - 12.0f * k;
            g_tabren_x = fx; g_tabren_y = fy; g_tabren_w = fw; g_tabren_h = fh; g_tabren_tx = lx;
            field_frame(&g_frame_arena, th, fx, fy, fw, fh, 1, 1.0f, tx, sy, vw, LEAF_TAB_H, &count);
            field_text(&g_frame_arena, &g_font, th, &g_tabren_ef, g_tabren_buf, autolbl, lx, lty, lmax, lh,
                       FIELD_FOCUS, 1.0f, tx, sy, vw, LEAF_TAB_H, &count);
        } else {
            count += font_emit_text(&g_frame_arena, &g_font, lbl, lx, lty, COL(tcol), lx, sy, lmax, LEAF_TAB_H);
            if (hw > 0.0f) {
                float hx = lx + font_text_width(&g_font, lbl);
                count += font_emit_text(&g_frame_arena, &g_font, hpart, hx, lty, COL(th->text_faint),
                                        lx, sy, lmax, LEAF_TAB_H);
            }
            // Onglet NOMME : son nom ne dit plus ou il est. Le chemin reel, au survol.
            if (thov && !chov && tab_custom_name(n->tabs[i]) &&
                tooltip_hover(tp->dir, tx, sy + LEAF_TAB_H + 4.0f * k, TT_BELOW))
                tooltip_row("", tp->dir);
        }

        // Croix : sur l'onglet ACTIF toujours visible ; sur un inactif, SEULEMENT au survol de l'onglet.
        if (active || thov) {
            // Pastille et glyphe centres sur le MILIEU VISUEL de l'onglet (entre son bord haut et
            // la ligne du bas), pas sur la bande entiere -- mesure : pastille 30x23 r8, croix
            // au centre, ~2px d'air au-dessus/en-dessous (colle a la ligne du haut sinon).
            float tg2 = IsZoomed(g_hwnd) ? 1.0f : TAB_TOPGAP;
            float tabmid = g_web_ui ? sy + LEAF_TAB_H * 0.5f              // pastille centree dans la bande
                                    : sy + (tg2 + (LEAF_TAB_H - 1.0f)) * 0.5f;
            if (chov)   // pastille 29x23 r8 (mesure validee par le user), centree sur la croix
                count += push_rect(&g_frame_arena, cxx + 9.0f * k - 14.5f * k, tabmid - 11.5f * k, 29.0f * k, 23.0f * k,
                                   COL(theme_hover_fill(th)), 8 * k, sx, sy, sw, LEAF_TAB_H);
            // Croix : grise au repos ; au survol, l'encre du fond de survol (accent assombri en
            // clair, texte clair en sombre -- cf. theme_hover_ink).
            Color xcol = chov ? theme_hover_ink(th) : th->text_faint;
            count += font_emit_icon_sized(&g_frame_arena, &g_font, ICON_CANCEL, cxx, tabmid - 9.0f * k, 18.0f * k, 18.0f * k, 10.0f * k,
                                          COL(xcol), cxx, sy, 18.0f * k, LEAF_TAB_H);
            if (g_click && chov) { g_tabclose_leaf = n; g_tabclose_pos = i; }
        }
        // Clic MILIEU sur l'onglet : le ferme, ou qu'on tombe dessus -- pas seulement sur la
        // croix, qui n'apparait meme pas sur un onglet inactif non survole. C'est le pendant du
        // clic milieu qui OUVRE un onglet depuis un dossier : le meme geste pose et retire.
        if (g_mclick && thov) { g_tabclose_leaf = n; g_tabclose_pos = i; g_mclick = 0; }
        if (growing) {   // contenu en fondu, un peu en retard sur la largeur
            Shape *d = (Shape *)(g_frame_arena.base + ink0);
            for (size_t q = 0, nq = (g_frame_arena.pos - ink0) / sizeof(Shape); q < nq; q++) d[q].a *= grow * grow;
        }
    }

    // Bouton "+" (nouvel onglet dans CE panneau). CLAMPE avant les boutons fenetre : si le
    // minimum de largeur d'onglet (60px) deborde quand meme, le "+" reste utilisable.
    float px = gx + TAB_PLUS_GAP;   // suit l'onglet qui s'elargit ; centre du "+" a ~20 px de son bord
    float pmid = sy + LEAF_TAB_H * 0.5f;
    { float pxmax = sx + sw - winbtn_reserve - 24.0f * k; if (px > pxmax) px = pxmax; }
    int phov = (g_mouse_x >= px && g_mouse_x < px + 22.0f * k && g_mouse_y >= sy && g_mouse_y < sy + LEAF_TAB_H);
    if (phov)    // pastille 25x22 r7, centree sur le "+" (29x26 paraissait trop grande a cote de l'onglet)
        count += push_rect(&g_frame_arena, px + 11.0f * k - 12.5f * k, floorf(pmid - 11.0f * k + 0.5f), 25.0f * k, 22.0f * k,
                           COL(theme_hover_fill(th)), 7 * k, sx, sy, sw, LEAF_TAB_H);
    // "+" dessine a la main (2 barres) pour controler l'EPAISSEUR (le glyphe d'icone est trop fin).
    {
        float pcx = px + 11.0f * k, pcy = pmid, ps = 11.0f * k, pt = 2.0f * k;
        count += push_rect(&g_frame_arena, pcx - pt * 0.5f, pcy - ps * 0.5f, pt, ps, COL(th->text_faint), 0.5f * k, px, sy, 22.0f * k, LEAF_TAB_H);
        count += push_rect(&g_frame_arena, pcx - ps * 0.5f, pcy - pt * 0.5f, ps, pt, COL(th->text_faint), 0.5f * k, px, sy, 22.0f * k, LEAF_TAB_H);
    }
    if (g_click && phov) g_tabnew_leaf = n;

    // Bouton fermer-panneau (tout a droite), seulement s'il y a plus d'un panneau.
    if (multi) {
        float qx = sx + sw - winbtn_reserve - 20.0f * k;
        int qhov = (g_mouse_x >= qx && g_mouse_x < qx + 18.0f * g_dpi_scale && g_mouse_y >= sy && g_mouse_y < sy + LEAF_TAB_H);
        if (qhov) g_hover_link = 1;
        if (qhov)
            count += push_rect(&g_frame_arena, qx, sy + 4.0f * k, 18.0f * k, LEAF_TAB_H - 8.0f * k, COL(th->hover), 5 * k, sx, sy, sw, LEAF_TAB_H);
        count += font_emit_icon_sized(&g_frame_arena, &g_font, ICON_CANCEL, qx, sy, 18.0f * k, LEAF_TAB_H, 10.0f * k,
                                      COL(th->text_faint), qx, sy, 18.0f * k, LEAF_TAB_H);
        if (g_click && qhov) { g_close_req = n; g_nav_path[0] = 0; }
    }

    // Clic DROIT sur la bande d'onglets : menu contextuel des ONGLETS (sur un onglet ou
    // dans le vide -- les items visant un onglet sont grises dans le second cas).
    if (g_rclick && !g_tabmenu_open &&
        g_mouse_y >= sy && g_mouse_y < sy + LEAF_TAB_H &&
        g_mouse_x >= bgx && g_mouse_x < bgx + bgw) {
        int ti = -1;
        if ((float)g_mouse_x >= sx && tw > 0.5f) {
            int kt = n->tab0 + (int)(((float)g_mouse_x - sx) / tw);
            if (kt >= n->tab0 && kt < n->tab0 + n->tabvis && kt < n->ntabs) ti = kt;
        }
        g_tabmenu_open = 1;
        g_tabmenu_leaf = n;
        g_tabmenu_tab  = ti;
        g_tabmenu_x = (float)g_mouse_x;
        g_tabmenu_y = sy + LEAF_TAB_H + 2.0f * k;
        g_rclick = 0;   // consomme (pas de menu de fond derriere)
    }
    return count;
}

// Emet (apres ui_emit_shapes) le contenu de l'arbre : barre d'onglets + contenu de
// chaque feuille, separateurs, et cadre du panneau focus. Renvoie le nb de shapes.
static int emit_node(const Theme *th, PaneNode *n, int w, int h) {
    int count = 0;
    if (n->kind == NODE_LEAF) {
        count += emit_leaf_tabs(th, n, w, h);
#ifdef FC_PERF_TRACE
        double _pe0 = now_ms();
#endif
        count += pane_emit(th, &g_tabs[n->tabs[n->active]], n->view, w, h);
#ifdef FC_PERF_TRACE
        double _ped = now_ms() - _pe0;
        if (_ped > 8.0) LOG("perf: pane_emit \"%s\" %.1f ms", g_tabs[n->tabs[n->active]].dir, _ped);
#endif
        if (g_web_ui) {   // contour de la carte (version web)
            float kx, ky, kw, kh, r = WEB_CARD_R;
            web_card_rect(n->x, n->y + LEAF_HEAD_H, n->w, n->h - LEAF_HEAD_H, &kx, &ky, &kw, &kh);
            // Panneaux divises : le contour de la carte FOCUS prend l'accent (au lieu du cadre).
            int foc = (g_root->kind == NODE_SPLIT && n == g_focus_leaf);
            count += push_ring4(&g_frame_arena, kx, ky, kw, kh, COL(foc ? th->accent : th->separator), r, r, r, r,
                                (foc ? 2.0f : 1.0f) * g_dpi_scale, 0, 0, (float)w, (float)h);
        }

        // Pas de cadre autour du panneau focus : c'est le VOILE des panneaux inactifs (reglage
        // "Opacite du panneau inactif", cf. pane_emit) qui designe l'actif. Un cadre de 2 px
        // suivait le rectangle du panneau, alors que les onglets et la barre d'outils du premier
        // panneau debordent au-dessus de la barre laterale : son trait vertical les coupait.
        return count;
    }

    // Noeud split : dessine le separateur entre a et b, puis recurse.
    float dx, dy, dw, dh;
    if (n->dir == SPLIT_V) { dx = n->a->x + n->a->w; dy = n->y; dw = DIV_W; dh = n->h; }
    else                   { dx = n->x; dy = n->a->y + n->a->h; dw = n->w; dh = DIV_W; }
    int hovd = (g_div_drag == n) ||
               (g_mouse_x >= dx && g_mouse_x < dx + dw && g_mouse_y >= dy && g_mouse_y < dy + dh);
    Color dc = hovd ? th->accent : th->base;
    count += push_rect(&g_frame_arena, dx, dy, dw, dh, COL(dc), 0, 0, 0, (float)w, (float)h);
    count += emit_node(th, n->a, w, h);
    count += emit_node(th, n->b, w, h);
    return count;
}

// Boutons FENETRE (reduire / agrandir-restaurer / fermer) du frame custom, colles au coin
// haut-droit. Le CLIC est gere par Windows (codes HT* renvoyes dans WM_NCHITTEST -> natif +
// Snap Layouts) ; ici on ne fait que DESSINER les glyphes + le fond de survol (g_nc_hover).
static int emit_window_buttons(const Theme *th, int w, int h) {
    int count = 0;
    float bw = WINBTN_W, bh = top_band_h();
    float x0 = (float)w - 4.0f * bw;   // 4 boutons : chevron (selecteur d'onglet) + reduire + agrandir + fermer
    int   zoomed = IsZoomed(g_hwnd);
    unsigned cps[4] = { ICON_CHEVRON_DOWN, ICON_WIN_MIN, zoomed ? ICON_WIN_RESTORE : ICON_WIN_MAX, ICON_WIN_CLOSE };
    for (int i = 0; i < 4; i++) {
        float bx = x0 + (float)i * bw;
        int is_close = (i == 3), is_chev = (i == 0);
        int hov = (g_mouse_x >= (int)bx && g_mouse_x < (int)(bx + bw) &&
                   g_mouse_y >= 0 && g_mouse_y < (int)bh);
        if (g_winbtn_armed >= 0 && g_winbtn_armed != i) hov = 0;   // arme : les VOISINS ne s'allument pas
        // PRESSE = meme logique qu'une ligne fichier : survol clair (fond de survol / rouge clair),
        // clic = couleur pleine (accent / rouge fonce) + glyphe BLANC. L'etat presse PERSISTE
        // tant que le bouton est tenu, meme si la souris sort ; il tombe au relachement.
        int pressed = (g_winbtn_armed == i);
        int sel = hov || pressed || (is_chev && g_tabsw_open);   // le chevron reste bleu tant que son popup est ouvert
        if (sel) {
            if (is_chev) {   // CHEVRON : pastille bleue PLUS PETITE + ARRONDIE (distincte des boutons fenetre carres)
                float pwd = bw - 14.0f * g_dpi_scale, phh = bh - 6.0f * g_dpi_scale;
                Color pc = (pressed || g_tabsw_open) ? th->accent : theme_hover_fill(th);
                count += push_rect(&g_frame_arena, bx + (bw - pwd) * 0.5f, (bh - phh) * 0.5f, pwd, phh,
                                   COL(pc), 8.0f * g_dpi_scale, 0, 0, (float)w, (float)h);   // arrondi plus prononce
            } else if (is_close) {   // FERMER : survol = rouge FONCE, presse = rouge VIF
                // Le survol pale d'avant se lisait comme un bouton grise, pas comme un bouton
                // rouge ; le survol prend donc le rouge franc, et l'appui monte encore d'un cran.
                Color bg = pressed ? (Color){ 0.93f, 0.11f, 0.14f, 1.0f } : (Color){ 0.80f, 0.15f, 0.15f, 1.0f };
                count += push_rect(&g_frame_arena, bx, 0.0f, bw, bh, COL(bg), 0, 0, 0, (float)w, (float)h);
            } else {         // reduire/agrandir : survol = fond de survol, presse = accent plein
                Color bg = pressed ? th->accent : theme_hover_fill(th);
                count += push_rect(&g_frame_arena, bx, 0.0f, bw, bh, COL(bg), 0, 0, 0, (float)w, (float)h);
            }
        }
        // Glyphe : BLANC quand presse (ou chevron avec popup ouvert), sombre sinon (repos ET
        // survol) -- sauf Fermer, dont le fond de survol est deja rouge plein.
        Color gc = (pressed || (is_chev && g_tabsw_open) || (is_close && hov)) ? (Color){ 1.0f, 1.0f, 1.0f, 1.0f } : th->text_dim;
        float gsz = (i == 2) ? 11.5f * g_dpi_scale : 10.0f * g_dpi_scale;   // icone agrandir/restaurer un peu plus grande
        count += font_emit_icon_sized(&g_frame_arena, &g_font, cps[i], bx, 0.0f, bw, bh, gsz,
                                      COL(gc), bx, 0.0f, bw, bh);
    }
    return count;
}

// Boutons SIDEBAR de la bande titre (a gauche) : hamburger (options, gauche) + bascule
// d'affichage de la sidebar (juste a gauche du 1er onglet). Glyphes dessines a la main (3
// barres / icone de panneau) pour ne pas dependre d'un glyphe d'icone. Clics geres dans
// WM_LBUTTONDOWN ; ici dessin + survol (g_mouse).
// x de la bascule de barre laterale : juste a gauche du 1er onglet (suit la largeur ANIMEE de la
// barre) ; dans la version web, a cote du burger, dans la barre d'application.
// Le panneau du HAUT et le plus a GAUCHE : sa tete (onglets + barre d'outils) court au-dessus de
// la barre laterale, depuis le bord de la fenetre.
static int leaf_is_topleft(const PaneNode *n) {
    return n->y <= g_content_top + 2.0f && n->x <= g_content_left + 2.0f;
}
// Retrait du 1er onglet depuis le bord gauche de la tete : la place des boutons de la barre
// laterale en design explorateur, une marge en version web (les boutons sont dans sa barre).
static float leaf_tabs_lr(const PaneNode *n) {
    if (!leaf_is_topleft(n)) return 0.0f;
    return g_web_ui ? 16.0f * g_dpi_scale : SB_BTNZONE;
}

static float sbbtn_tog_x(void) {
    if (g_web_ui) return SBBTN_MARG + SBBTN_W + 4.0f * g_dpi_scale;
    // Position FIXE : celle qu'elle a barre fermee. Elle ne suit plus la largeur de la barre --
    // on clique deux fois au meme endroit pour fermer puis rouvrir.
    return SB_BTNZONE - SBBTN_W - SBBTN_MARG;
}

static int emit_sidebar_buttons(const Theme *th, int w, int h) {
    int count = 0;
    float dpi = g_dpi_scale;
    float bh = LEAF_TAB_H - 8.0f * dpi, by = (top_band_h() - bh) * 0.5f, bw = SBBTN_W;
    float hamx = SBBTN_MARG, togx = sbbtn_tog_x();
    // Survol : pave bleu CLAIR (accent mixe 50% blanc), qui S'ADAPTE a l'etat
    // fenetre -- maximise = grand CARRE colle au coin ; normal = pave centre, plus grand, arrondi.
    // (Fond de survol DU THEME : l'accent melange a 50 % de blanc etait pense pour le clair ; sur un
    //  theme sombre le dessin, clair lui aussi, s'y perdait.)
    Color hov_fill = g_web_ui ? th->accent_dim : theme_hover_fill(th);
    int   zoomed = IsZoomed(g_hwnd);
    for (int k = 0; k < 2; k++) {
        float bx = k == 0 ? hamx : togx;
        float cx = bx + bw * 0.5f, cy = by + bh * 0.5f;
        // Hamburger maximise : zone de survol/clic ETENDUE jusqu'au coin haut-gauche de l'ecran (Fitts).
        int corner = (k == 0 && zoomed);
        int hov = corner
            ? (g_mouse_x >= 0 && g_mouse_x < (int)(bx + bw) && g_mouse_y >= 0 && g_mouse_y < (int)(by + bh))
            : (g_mouse_x >= (int)bx && g_mouse_x < (int)(bx + bw) && g_mouse_y >= (int)by && g_mouse_y < (int)(by + bh));
        Color gc = hov ? th->text : th->text_faint;   // barres : GRISES au repos, NOIRES sur le survol bleu
        if (hov) {
            float hx, hy, hw, hh, hrad;
            if (corner) {
                // Plein ecran : CARRE (pas d'arrondi) colle au coin (0,0), symetrique autour de l'icone.
                hw = 2.0f * cx; hh = 2.0f * cy; hx = 0.0f; hy = 0.0f; hrad = 0.0f;
            } else {
                // Normal : pave centre sur le centre VERTICAL de l'icone (le hamburger tombe pile au milieu).
                hw = bw + 6.0f * dpi; hh = bh; hx = cx - hw * 0.5f;
                hy = cy + (k == 0 ? 1.0f * dpi : 0.0f) - hh * 0.5f;
                hrad = 8.0f * dpi;
            }
            count += push_rect(&g_frame_arena, hx, hy, hw, hh, COL(hov_fill), hrad, 0, 0, (float)w, (float)h);
        }
        // Fond derriere l'icone (pour evider proprement le cadre arrondi) : la carte de survol
        // si survole, sinon le fond de la bande titre (th->base).
        Color iconbg = hov ? hov_fill : (g_web_ui ? th->panel : titlebar_fill(th));   // fond de la bande
        if (k == 0) {   // hamburger : 3 barres horizontales (plus petites, un poil plus basses)
            float ww = 13.0f * dpi, tt = 2.0f * dpi, gap = 4.0f * dpi, bcy = cy + 1.0f * dpi;
            for (int b = -1; b <= 1; b++)
                count += push_rect(&g_frame_arena, cx - ww * 0.5f, bcy + (float)b * gap - tt * 0.5f, ww, tt,
                                   COL(gc), tt * 0.5f, 0, 0, (float)w, (float)h);
        } else {        // bascule : panneau = cadre + separateur + 3 traits (liste) a gauche
            float pw = 18.0f * dpi, ph = 16.0f * dpi, t = 1.5f * dpi, r = 3.0f * dpi;
            float px2 = cx - pw * 0.5f, py2 = cy - ph * 0.5f;
            float divx = px2 + pw * 0.42f;                                                                                   // separateur a ~40%
            Color pc = hov ? th->text : th->text_faint;   // gris CLAIR ; la couleur du texte au survol
            count += push_rect(&g_frame_arena, px2, py2, pw, ph, COL(pc), r, 0, 0, (float)w, (float)h);                       // cadre plein
            count += push_rect(&g_frame_arena, px2 + t, py2 + t, pw - 2.0f * t, ph - 2.0f * t, COL(iconbg), r - 1.0f, 0, 0, (float)w, (float)h); // evide -> contour
            count += push_rect(&g_frame_arena, divx, py2 + t, t, ph - 2.0f * t, COL(pc), 0, 0, 0, (float)w, (float)h);        // separateur vertical
            // 3 traits FINS et plus HAUTS dans la colonne de gauche (la "liste" de la sidebar)
            float lx = px2 + t + 1.0f * dpi, lw = divx - lx - 1.0f * dpi, lt = 1.0f * dpi;
            for (int li = 0; li < 3; li++)
                count += push_rect(&g_frame_arena, lx, py2 + ph * (0.26f + 0.16f * (float)li) - lt * 0.5f, lw, lt,
                                   COL(pc), lt * 0.5f, 0, 0, (float)w, (float)h);
        }
    }
    return count;
}

// --- Popup du HAMBURGER (menu d'application) ---
// Actions :
enum { HACT_GOTO = 1, HACT_GREP, HACT_COMMANDS, HACT_OPTIONS, HACT_CTXMENU };
// `icon` = codepoint de glyphe Segoe a gauche du libelle ; 0 = dessiner notre logo COMETE.
// cmd : COMMANDE dont le raccourci s'affiche (keycap de droite) -- lu dans la table des
// commandes, donc traduit et a jour si l'utilisateur le remappe. Ecrit en dur ("Ctrl+Maj+F"),
// il restait en francais dans toutes les langues. shortcut2 : un second keycap fixe ("F4").
typedef struct { int label_id; const char *cmd; const char *shortcut2; int action; int enabled; int sep_before; unsigned icon; } HamItem;
static const HamItem g_hamitems[] = {
    { STR_HAM_GOTO,       "ui.goto",        "F4", HACT_GOTO,       1, 0, 2      },  // 2 -> composite page + loupe
    { STR_HAM_GREP,       "search.content", "",   HACT_GREP,       1, 0, ICON_M_SEARCH },  // loupe : recherche dans le contenu
    { STR_HAM_COMMANDS,   "ui.palette",     "",   HACT_COMMANDS,   1, 0, 1      },  // 1 -> texte ">_" (invite terminal, lisible en petit)
    // La disposition s'enregistre d'elle-meme (a la fermeture, et avec tout reglage modifie) :
    // les lignes "charger / enregistrer la disposition" et "configuration" n'apportaient rien de
    // plus, elles ont ete retirees.
    { STR_HAM_OPTIONS,    "ui.options",     "",   HACT_OPTIONS,    1, 1, 0xE713 },  // engrenage (options)
    { STR_HAM_CTXMENU,    "",               "",   HACT_CTXMENU,    1, 0, 0xE8FD },  // liste (menu d'un element)
};
// Raccourci affiche pour une ligne du menu ("" si aucun).
static const char *ham_shortcut(const HamItem *it, char *buf, int cap) {
    buf[0] = 0;
    if (it->cmd[0]) command_shortcut_id(it->cmd, buf, cap);
    return buf;
}
#define HAM_N ((int)(sizeof(g_hamitems) / sizeof(g_hamitems[0])))

// Dessine NOTRE logo (dossier traverse par une comete, cf. comet_logo.h) dans la cellule
// (x, y, sz), en formes : memes proportions que l'icone, a l'echelle d'une ligne de menu. La
// trainee y est un trait plein plutot qu'une pointe -- a 16 px, la difference ne se voit pas.
// Couleurs passees : au survol, le dossier passe en blanc et la comete prend la couleur de la
// bande, comme decoupee dedans.
static void draw_comet_glyph(float x, float y, float sz, float alpha, Color tab, Color body, Color comet,
                             float clx, float cly, float clw, float clh) {
    float u = sz / 32.0f;
    tab.a *= alpha; body.a *= alpha; comet.a *= alpha;
    push_rect(&g_small_arena, x + 0.5f * u, y + 2.0f * u, 12.5f * u, 8.7f * u, COL(tab), 3.0f * u, clx, cly, clw, clh);
    push_rect(&g_small_arena, x + 0.5f * u, y + 5.7f * u, 31.0f * u, 5.0f * u, COL(tab), 3.0f * u, clx, cly, clw, clh);
    push_rect(&g_small_arena, x + 0.5f * u, y + 7.6f * u, 31.0f * u, 22.4f * u, COL(body), 3.0f * u, clx, cly, clw, clh);
    Color tail = comet; tail.a *= 0.55f;
    push_line(&g_small_arena, x + 7.0f * u, y + 25.0f * u, x + 22.0f * u, y + 14.4f * u, 1.7f * u,
              tail.r, tail.g, tail.b, tail.a, clx, cly, clw, clh);
    push_rect(&g_small_arena, x + 17.9f * u, y + 10.3f * u, 8.2f * u, 8.2f * u, COL(comet), 4.1f * u, clx, cly, clw, clh);
}

// Dessine une "keycap" de raccourci, dont le bord DROIT est en `right`, centree
// verticalement sur `cy`. Repos : pilule pleine grise + texte gris. Survol (`on_accent`, la ligne
// est peinte en accent) : contour blanc 1px, interieur = l'accent (transparent visuellement),
// texte blanc. Renvoie la largeur dessinee (pour chainer une 2e keycap a sa gauche).
// Meme pilule, mais dans l'ARENE PRINCIPALE avec la grande police, formes COMPTEES dans *cnt.
// Sert au badge de glissement, qui doit passer au-dessus des popups tardifs (cf. son bloc).
static float draw_keycap_top(int *cnt, const char *s, float right, float cy, int on_accent,
                             const Theme *th, float clx, float cly, float clw, float clh) {
    Font *f = &g_font;
    float dpi = g_dpi_scale, lh = f->line_height;
    float tw = font_text_width(f, s), padx = 7.0f * dpi;
    float capw = tw + 2.0f * padx, caph = lh + 2.0f * dpi, rad = caph * 0.5f;
    float x = right - capw, y = cy - caph * 0.5f;
    if (on_accent) {
        Color line = { 1, 1, 1, 0.85f };
        *cnt += push_rect(&g_frame_arena, x, y, capw, caph, COL(line), rad, clx, cly, clw, clh);
        *cnt += push_rect(&g_frame_arena, x + 1.0f, y + 1.0f, capw - 2.0f, caph - 2.0f, COL(th->accent), rad - 1.0f, clx, cly, clw, clh);
        Color txt = { 1, 1, 1, 0.90f };
        *cnt += font_emit_text(&g_frame_arena, f, s, x + padx, cy - lh * 0.5f, COL(txt), clx, cly, clw, clh);
    } else {
        const float bf = 0.20f, ff = 0.05f;
        Color border = { th->panel.r*(1-bf)+th->text.r*bf, th->panel.g*(1-bf)+th->text.g*bf, th->panel.b*(1-bf)+th->text.b*bf, 1.0f };
        Color fill   = { th->panel.r*(1-ff)+th->text.r*ff, th->panel.g*(1-ff)+th->text.g*ff, th->panel.b*(1-ff)+th->text.b*ff, 1.0f };
        *cnt += push_rect(&g_frame_arena, x, y, capw, caph, COL(border), rad, clx, cly, clw, clh);
        *cnt += push_rect(&g_frame_arena, x + 1.0f, y + 1.0f, capw - 2.0f, caph - 2.0f, COL(fill), rad - 1.0f, clx, cly, clw, clh);
        *cnt += font_emit_text(&g_frame_arena, f, s, x + padx, cy - lh * 0.5f, COL(th->text_dim), clx, cly, clw, clh);
    }
    return capw;
}

static float draw_keycap(Font *f, const char *s, float right, float cy, int on_accent,
                         const Theme *th, float clx, float cly, float clw, float clh) {
    float dpi = g_dpi_scale, lh = f->line_height;
    float tw = font_text_width(f, s), padx = 7.0f * dpi;
    // Pilule COURTE (ne prend pas toute la hauteur de ligne) et TRES arrondie, avec un fin contour.
    float capw = tw + 2.0f * padx, caph = lh + 2.0f * dpi, rad = caph * 0.5f;
    float x = right - capw, y = cy - caph * 0.5f;
    if (on_accent) {   // sur le bleu : fin contour blanc, interieur = accent, texte blanc ADOUCI (moins agressif)
        Color line = { 1, 1, 1, 0.85f };
        push_rect_outlined(&g_small_arena, x, y, capw, caph, line, th->accent, rad, clx, cly, clw, clh);
        Color txt = { 1, 1, 1, 0.90f };
        font_emit_text(&g_small_arena, f, s, x + padx, cy - lh * 0.5f, COL(txt), clx, cly, clw, clh);
    } else {           // repos : fin contour gris + remplissage gris plus clair + texte gris moyen
        const float bf = 0.20f, ff = 0.05f;   // fond des keycaps plus clair
        Color border = { th->panel.r*(1-bf)+th->text.r*bf, th->panel.g*(1-bf)+th->text.g*bf, th->panel.b*(1-bf)+th->text.b*bf, 1.0f };
        Color fill   = { th->panel.r*(1-ff)+th->text.r*ff, th->panel.g*(1-ff)+th->text.g*ff, th->panel.b*(1-ff)+th->text.b*ff, 1.0f };
        push_rect_outlined(&g_small_arena, x, y, capw, caph, border, fill, rad, clx, cly, clw, clh);
        font_emit_text(&g_small_arena, f, s, x + padx, cy - lh * 0.5f, COL(th->text_dim), clx, cly, clw, clh);
    }
    return capw;
}

// Dessine le popup + traite le clic d'un item (g_click). Tout est dessine dans la bande
// PETITE POLICE (g_small_arena + g_menu_font, comme la liste de fichiers) : les rects/SDF sont
// valides dans n'importe quelle bande, le texte a son bon atlas, et l'ordre carte->texte est
// conserve. Pas de compte a rendre : chaque bande se compte par sa position (ShapeStream).
static void draw_hamburger_popup(const Theme *th, int w, int h) {
    if (!g_hampop_open) return;
    Font *f = &g_menu_font;
    float lh = f->line_height;
    float dpi = g_dpi_scale;
    float rowh = UI_H_MENU_ROW * dpi, padv = UI_PAD_MENU_V * dpi, footh = lh + 12.0f * dpi;
    float pw = 234.0f * dpi;
    // La largeur suit le CONTENU : l'entree la plus longue, libelle et raccourcis compris, fixe
    // le popup dans la langue courante. Une largeur figee finissait par etre depassee, et le
    // libelle passait sous son raccourci. Les termes reprennent la geometrie du dessin plus bas
    // (marge de ligne, icone, ecart, pilules de raccourci avec leur padding).
    for (int i = 0; i < HAM_N; i++) {
        const HamItem *it = &g_hamitems[i];
        float need = menu_label_x(0.0f, 1) + font_text_width(f, tr(it->label_id)) + 12.0f * dpi;
        char scb[64];
        const char *sc = ham_shortcut(it, scb, (int)sizeof(scb));
        if (sc[0])            need += font_text_width(f, sc)            + 14.0f * dpi;
        if (it->shortcut2[0]) need += font_text_width(f, it->shortcut2) + 14.0f * dpi + 6.0f * dpi;
        need += UI_MENU_PAD_R * dpi;
        if (need > pw) pw = need;
    }
    float seps = 0.0f;
    for (int i = 0; i < HAM_N; i++) if (g_hamitems[i].sep_before) seps += UI_H_MENU_SEP * dpi;
    float ph = padv + (float)HAM_N * rowh + seps + footh;
    float px = SBBTN_MARG, py = top_band_h() + 2.0f * dpi;
    popup_place(&px, &py, pw, ph, (float)w, (float)h, -1.0f);
    g_hampop_rx = px; g_hampop_ry = py; g_hampop_rw = pw; g_hampop_rh = ph;

    push_card(&g_small_arena, th, &CARD_POPUP, px, py, pw, ph, th->menu_bg, 1.0f, 0, 0, (float)w, (float)h);

    float y = py + padv;
    int   clicked = 0;
    for (int i = 0; i < HAM_N; i++) {
        const HamItem *it = &g_hamitems[i];
        if (it->sep_before) {
            menu_sep(&g_small_arena, th, px, pw, y, 1.0f, px, py, pw, ph, NULL);
            y += UI_H_MENU_SEP * dpi;
        }
        int hov = it->enabled && menu_row_hover(px, pw, y, rowh);
        Color white = { 1, 1, 1, 1 };
        // Survol = bande accent PLEINE (texte + icone blancs).
        Color tc = menu_row(&g_small_arena, th, px, pw, y, rowh,
                            !it->enabled ? MENU_DISABLED : hov ? MENU_LIT : 0, 1.0f, px, py, pw, ph, NULL);
        // Icone a gauche, centree dans sa cellule : glyphe Segoe ; icon==1 -> texte ">_" (invite
        // terminal) ; icon==0 -> comete.
        float isz = 16.0f * dpi, icx = menu_icon_x(px) + (UI_MENU_ICON_W * dpi - isz) * 0.5f;
        float icy = y + (rowh - isz) * 0.5f;
        Color icc = hov ? white : (it->enabled ? th->text_dim : th->text_faint);
        if (it->icon == 1)
            font_emit_text(&g_small_arena, f, ">_", icx + 1.0f * dpi, y + (rowh - lh) * 0.5f, COL(icc), px, py, pw, ph);
        else if (it->icon == 2) {   // GoTo : loupe DANS la page, en haut-gauche
            float ptop = y + (rowh - isz) * 0.5f;
            font_emit_icon_sized(&g_small_arena, f, ICON_BFILE, icx + 2.0f * dpi, y, isz, rowh, isz, COL(icc), px, py, pw, ph);
            float msz = isz * 0.66f;
            float mcx = icx + 2.0f * dpi + isz * 0.34f, mcy = ptop + isz * 0.44f;   // centre de la loupe (centree dans la page)
            font_emit_icon_sized(&g_small_arena, f, ICON_M_SEARCH, mcx - msz * 0.5f, mcy - msz * 0.5f, msz, msz, msz, COL(icc), px, py, pw, ph);
        }
        else if (it->icon)
            font_emit_icon_sized(&g_small_arena, f, it->icon, icx, y, isz, rowh, isz, COL(icc), px, py, pw, ph);
        else
            draw_comet_glyph(icx, icy, isz, it->enabled ? 1.0f : 0.45f,
                             hov ? white : (Color){ 0x5C / 255.0f, 0x9A / 255.0f, 0xF5 / 255.0f, 1.0f },
                             hov ? white : (Color){ 0x1C / 255.0f, 0x70 / 255.0f, 0xF2 / 255.0f, 1.0f },
                             hov ? th->accent : white, px, py, pw, ph);

        font_emit_text(&g_small_arena, f, tr(it->label_id), menu_label_x(px, 1),
                       y + (rowh - lh) * 0.5f, COL(tc), px, py, pw, ph);
        // Raccourci(s) a DROITE : jusqu'a 2 keycaps (le 2e a l'extreme droite, cf. GoTo "Ctrl+P" "F4").
        float capright = menu_right_x(px, pw), capcy = y + rowh * 0.5f;
        if (it->shortcut2[0]) capright -= draw_keycap(f, it->shortcut2, capright, capcy, hov, th, px, py, pw, ph) + 6.0f * dpi;
        char scb[64];
        const char *sc = ham_shortcut(it, scb, (int)sizeof(scb));
        if (sc[0])            draw_keycap(f, sc, capright, capcy, hov, th, px, py, pw, ph);
        if (hov && g_click) clicked = it->action;
        y += rowh;
    }

    // Pied de page : version (grise).
    char ver[96];
    snprintf(ver, sizeof(ver), "File Comet v0.1.2  -  %s  [Beta]", __DATE__);
    font_emit_text(&g_small_arena, f, ver, px + 14.0f * dpi,
                   py + ph - footh + (footh - lh) * 0.5f, COL(th->text_faint), px, py, pw, ph);

    if (clicked) {
        // Le clic est CONSOMME : le popup que l'item ouvre est dessine dans la meme image, et
        // s'il tombe sous le pointeur (Options, a grande echelle), il le recevait aussi -- la
        // ligne visee s'activait toute seule.
        g_click = 0; g_dblclick = 0;
        g_hampop_open = 0; g_dirty = 1;
        switch (clicked) {
            case HACT_GOTO:                                      // ouvre le popup central "Aller a..."
                gotopop_open();
                break;
            case HACT_GREP:                                       // recherche dans le contenu (Ctrl+Maj+F)
                // DIFFEREE : l'ouverture rassemble la selection dans l'arene de frame, et on
                // est ici en pleine emission -- y pousser autre chose que des shapes casserait
                // le tableau contigu. Elle se fera en fin de frame, comme la creation d'entree.
                g_grep_request = 1;
                break;
            case HACT_COMMANDS:                                   // ouvre la palette de commandes
                cmdpal_open();
                break;
            case HACT_OPTIONS:                                    // ouvre le popup Options
                options_open();
                break;
            case HACT_CTXMENU:                                    // editeur du menu d'un element
                ctxedit_open();
                break;
            default: break;
        }
    }
}

// Met une entree du journal en phrase. Le verbe, puis CE SUR QUOI il a porte -- un nom quand
// l'operation ne concernait qu'un element, un compte sinon -- puis la destination si elle veut
// dire quelque chose, puis ce qui a echoue. L'ordre n'est pas indifferent : ce qu'on cherche en
// relisant, c'est "qu'est-ce qui a bouge", pas "ou".
static void hist_phrase(const UndoInfo *u, char *out, int cap) {
    if (u->kind == UNDO_ZIP && u->leaf2[0]) {   // d'une archive a l'autre : les deux se nomment
        snprintf(out, (size_t)cap, tr(STR_HIST_ZIP_MOVE), u->leaf, u->leaf2);
        return;
    }
    const char *verb = u->kind == UNDO_RENAME ? tr(STR_HIST_RENAMED)
                     : u->kind == UNDO_MOVE   ? tr(STR_HIST_MOVED)
                     : u->kind == UNDO_COPY   ? tr(STR_HIST_COPIED)
                     : u->kind == UNDO_ZIP    ? tr(STR_HIST_ZIP)
                     : u->kind == UNDO_EXTRACT ? tr(STR_HIST_EXTRACT)
                                              : tr(STR_HIST_DELETED);
    char what[280];
    if ((u->n == 1 || u->kind == UNDO_ZIP || u->kind == UNDO_EXTRACT) && u->leaf[0]) snprintf(what, sizeof(what), "%s", u->leaf);
    else                         snprintf(what, sizeof(what), tr(STR_HIST_ITEMS), u->n);

    int k = snprintf(out, (size_t)cap, "%s %s", verb, what);
    // Renommage : la seule operation dont les deux etats se lisent d'un coup, et la seule ou
    // l'ancien nom a purement disparu de l'ecran. C'est celle qui a le plus besoin d'etre dite.
    if (u->kind == UNDO_RENAME && u->leaf2[0] && k < cap)
        k += snprintf(out + k, (size_t)(cap - k), " → %s", u->leaf2);
    else if (u->dest[0] && k < cap) {
        const char *leaf = u->dest;
        for (const char *q = u->dest; *q; q++) if (*q == '\\' && q[1]) leaf = q + 1;
        k += snprintf(out + k, (size_t)(cap - k), " → %s", leaf);
    }
    if (u->failed > 0 && k < cap) {
        char ref[64]; snprintf(ref, sizeof(ref), tr(STR_HIST_REFUSED), u->failed);
        snprintf(out + k, (size_t)(cap - k), " · %s", ref);
    }
}

// Age d'une entree, en clair. Une heure exacte ne dit rien a qui relit trente secondes plus tard ;
// au-dela de la journee, l'inverse -- mais le journal ne garde que trente-deux gestes, on n'y
// arrive jamais.
static void hist_when(double when, char *out, int cap) {
    double dt = (double)GetTickCount64() - when;   // meme horloge que le journal (cf. undo.c)
    if (dt < 60000.0)        snprintf(out, (size_t)cap, "%s", tr(STR_HIST_NOW));
    else if (dt < 3600000.0) snprintf(out, (size_t)cap, tr(STR_HIST_MIN),  (int)(dt / 60000.0));
    else                     snprintf(out, (size_t)cap, tr(STR_HIST_HOUR), (int)(dt / 3600000.0));
}

// Execute une action de la palette. Reutilise les memes mecanismes que les raccourcis clavier
// (flags differes consommes apres le build). Renvoie 1 (le popup se ferme apres une commande).
int cmd_run(int action, HWND hwnd) {
    if (action >= CA_APP(0)) { command_app_action(action - CA_APP(0)); return 1; }
    switch (action) {
        case CA_VIEW_XL:  P->view_zoom = 100; P->miller = 0; break;
        case CA_VIEW_L:   P->view_zoom = 65;  P->miller = 0; break;
        case CA_VIEW_M:   P->view_zoom = 30;  P->miller = 0; break;
        case CA_VIEW_COL: P->view_zoom = 20;  P->miller = 0; break;
        case CA_VIEW_LIST:P->view_zoom = 10;  P->miller = 0; break;
        case CA_VIEW_DET: P->view_zoom = 0;   P->miller = 0; break;
        case CA_VIEW_MILLER: P->miller = !P->miller; break;
        case CA_TREE:
            if (P->disp_active && P->selected >= 0 && P->selected < P->disp_count) {
                DispRow *dr = &P->disp[P->selected];
                if (dr->is_dir) snprintf(g_tree_toggle_path, sizeof(g_tree_toggle_path), "%s", dr->path);
            }
            break;
        case CA_SIDEBAR:  g_sidebar_shown = !g_sidebar_shown; break;
        case CA_SORT_NAME: pane_sort_by(P, SORT_NAME, 0); break;
        case CA_SORT_TYPE: pane_sort_by(P, SORT_TYPE, 0); break;
        case CA_SORT_DATE: pane_sort_by(P, SORT_DATE, 0); break;
        case CA_SORT_SIZE: pane_sort_by(P, SORT_SIZE, 0); break;
        case CA_SORT_REV:  pane_sort_by(P, P->sort_col, 1); break;
        case CA_COPY:    g_op_request = ACT_COPY;   break;
        case CA_CUT:     g_op_request = ACT_CUT;    break;
        case CA_PASTE:   g_op_request = ACT_PASTE;  break;
        case CA_DELETE:  g_op_request = ACT_DELETE; break;
        case CA_REFRESH: g_op_request = ACT_REFRESH;break;
        case CA_TIMELINE: group_set_mode(P, P->group_date ? GROUP_NONE : GROUP_DATE); break;
        case CA_TREEMAP:  P->treemap    = !P->treemap;    break;
        case CA_COPYOTHER: command_app_action(CMDA_COPY_OTHER); break;
        case CA_MOVEOTHER: command_app_action(CMDA_MOVE_OTHER); break;
        case CA_QUICKLOOK: command_app_action(CMDA_QUICKLOOK); break;
        case CA_MEDIA_PLAY:    command_app_action(CMDA_MEDIA_PLAY);    break;
        case CA_MEDIA_BACK:    command_app_action(CMDA_MEDIA_BACK);    break;
        case CA_MEDIA_FORWARD: command_app_action(CMDA_MEDIA_FORWARD); break;
        case CA_MEDIA_VOLUP:   command_app_action(CMDA_MEDIA_VOLUP);   break;
        case CA_MEDIA_VOLDOWN: command_app_action(CMDA_MEDIA_VOLDOWN); break;
        case CA_MEDIA_MUTE:    command_app_action(CMDA_MEDIA_MUTE);    break;
        case CA_SAFERENAME: command_app_action(CMDA_SAFERENAME); break;
        case CA_COMPARE:    command_app_action(CMDA_COMPARE); break;
        case CA_NEWDIR:  g_new_request = 1; break;
        case CA_SELECTALL: selection_all(P, 1); break;
        case CA_RENAME:
            g_rename_batch = (pane_sel_count(P, 2) >= 2);
            int ar = pane_action_row(P);
            if (!P->search_mode && ar >= 0) {
                if (P->disp_active) { if (ar < P->disp_count && P->disp[ar].e && P->disp[ar].depth == 0) g_rename_start = (int)(P->disp[ar].e - P->files.entries); }
                else if (ar < P->filtered_count) g_rename_start = P->filtered[ar];
            }
            break;
        case CA_BOOKMARK: if (P->dir[0]) { bookmark_toggle(P->dir); settings_mark_dirty(); } break;
        case CA_INSPECTOR: inspector_toggle(); break;
        case CA_UNDO:      undo_apply(g_hwnd); break;
        case CA_REDO:      redo_apply(g_hwnd); break;
        case CA_SPLITV: g_split_req = SPLIT_V; break;
        case CA_SPLITH: g_split_req = SPLIT_H; break;
        case CA_CLOSEPANEL: g_close_req = g_focus_leaf; break;
        case CA_NEWTAB: g_tabnew_leaf = g_focus_leaf; break;
        case CA_CLOSETAB:
            if (g_focus_leaf && g_focus_leaf->kind == NODE_LEAF) { g_tabclose_leaf = g_focus_leaf; g_tabclose_pos = g_focus_leaf->active; }
            break;
        case CA_BACK: g_nav_back = 1; break;
        case CA_FORWARD: g_nav_forward = 1; break;
        case CA_UP: g_nav_up = 1; break;
        case CA_GOTO:
            gotopop_open();
            break;
        case CA_THEME: g_theme_idx = (g_theme_idx + 1) % g_theme_count; settings_mark_dirty(); break;
        case CA_COPYTEXT: if (inspector_has_selection()) inspector_copy_selection(hwnd); break;
        case CA_SUBFOLDERS: command_app_action(CMDA_SEARCH_SUBFOLDERS); break;
        case CA_GREP:       command_app_action(CMDA_GREP_OPEN); break;
        case CA_WEBUI:      command_app_action(CMDA_WEBUI); break;
        default: break;
    }
    g_dirty = 1;
    return 1;
}

// ======================= § Renommage d'un onglet =======================
// Le champ part du libelle affiche, tout selectionne : taper remplace, fleche garde. Champ VIDE
// = nom automatique (rappele en invite).
static void tabren_begin(int tab) {
    if (tab < 0 || tab >= MAX_TABS || !g_tab_used[tab]) return;
    g_tabren_tab = tab;
    tab_display_label(tab, g_tabren_buf, sizeof(g_tabren_buf));
    ef_reset(&g_tabren_ef);
    ef_select_all(&g_tabren_ef, g_tabren_buf);
    g_tabren_w = 0.0f;
    g_dirty = 1;
}
static void tabren_commit(void) {
    if (g_tabren_tab >= 0 && g_tab_used[g_tabren_tab]) {
        tab_set_name(g_tabren_tab, g_tabren_buf);
        settings_mark_dirty();
    }
    g_tabren_tab = -1;
    g_dirty = 1;
}
static void tabren_cancel(void) { g_tabren_tab = -1; g_dirty = 1; }

// ======================= § Menu contextuel des onglets =======================
static int mouse_over_tabmenu(void) {
    return g_tabmenu_open && g_mouse_x >= g_tabmenu_rx && g_mouse_x < g_tabmenu_rx + g_tabmenu_rw &&
           g_mouse_y >= g_tabmenu_ry && g_mouse_y < g_tabmenu_ry + g_tabmenu_rh;
}

// Petit menu (clic droit sur la bande d'onglets). Les actions posent les demandes DIFFEREES
// (g_tabnew/tabclose/tabxclose/tabdup), traitees en fin de frame comme les autres.
static void draw_tabmenu(const Theme *th, int w, int h) {
    if (!g_tabmenu_open) return;
    PaneNode *l = g_tabmenu_leaf;
    if (!l || !l->used || l->kind != NODE_LEAF || l->ntabs <= 0) { g_tabmenu_open = 0; return; }
    int ti = g_tabmenu_tab;
    if (ti >= l->ntabs) ti = -1;
    int named = ti >= 0 && g_tabs[l->tabs[ti]].tab_name[0];
    struct { StrId label; int enabled, act; } items[] = {
        { STR_TABM_NEW,         l->ntabs < MAX_TABS,              1 },
        { STR_TABM_DUP,         ti >= 0 && l->ntabs < MAX_TABS,   2 },
        { STR_TABM_RENAME,      ti >= 0,                          7 },
        { STR_TABM_AUTONAME,    named,                            8 },
        { STR_TABM_CLOSE,       ti >= 0,                          3 },
        { STR_TABM_CLOSE_OTHERS, ti >= 0 && l->ntabs > 1,         4 },
        { STR_TABM_CLOSE_LEFT,  ti > 0,                           5 },
        { STR_TABM_CLOSE_RIGHT, ti >= 0 && ti < l->ntabs - 1,     6 },
    };
    int nit = (int)(sizeof(items) / sizeof(items[0]));
    Font *f = &g_menu_font;
    float dpi = g_dpi_scale, lh = f->line_height;
    float irh = UI_H_MENU_ROW * dpi, padv = UI_PAD_MENU_V * dpi;
    float pw2 = 0.0f;
    for (int i = 0; i < nit; i++) {
        float tw2 = font_text_width(f, tr(items[i].label));
        if (tw2 > pw2) pw2 = tw2;
    }
    pw2 += 36.0f * dpi;
    float ph2 = (float)nit * irh + 2.0f * padv;
    float px2 = g_tabmenu_x, py2 = g_tabmenu_y;
    popup_place(&px2, &py2, pw2, ph2, (float)w, (float)h, -1.0f);
    g_tabmenu_rx = px2; g_tabmenu_ry = py2; g_tabmenu_rw = pw2; g_tabmenu_rh = ph2;

    push_card(&g_small_arena, th, &CARD_POPUP, px2, py2, pw2, ph2, th->menu_bg, 1.0f, 0, 0, (float)w, (float)h);

    float iy = py2 + padv;
    for (int i = 0; i < nit; i++) {
        int hov = items[i].enabled && menu_row_hover(px2, pw2, iy, irh);
        Color tc = menu_row(&g_small_arena, th, px2, pw2, iy, irh,
                            !items[i].enabled ? MENU_DISABLED : hov ? MENU_LIT : 0, 1.0f,
                            px2, py2, pw2, ph2, NULL);
        font_emit_text(&g_small_arena, f, tr(items[i].label),
                       menu_label_x(px2, 0), iy + (irh - lh) * 0.5f, COL(tc), px2, py2, pw2, ph2);
        if (hov && g_click) {
            switch (items[i].act) {
                case 1: g_tabnew_leaf = l; break;
                case 2: g_tabdup_leaf = l; g_tabdup_pos = ti; break;
                case 3: g_tabclose_leaf = l; g_tabclose_pos = ti; break;
                case 4: g_tabxclose_leaf = l; g_tabxclose_mode = 1; g_tabxclose_pivot = ti; break;
                case 5: g_tabxclose_leaf = l; g_tabxclose_mode = 2; g_tabxclose_pivot = ti; break;
                case 6: g_tabxclose_leaf = l; g_tabxclose_mode = 3; g_tabxclose_pivot = ti; break;
                case 7: tabren_begin(l->tabs[ti]); break;
                case 8: tab_set_name(l->tabs[ti], ""); settings_mark_dirty(); break;
            }
            g_tabmenu_open = 0;
            g_click = 0;
            g_dirty = 1;
        }
        iy += irh;
    }
}

// Menu du DRAG DROIT (facon Explorateur) : au lacher, choisir Copier ici / Deplacer ici /
// Annuler. Les donnees attendent dans dragdrop.c ; dnd_rdrop_finish(action) resout.
static float g_rdmenu_rx = 0, g_rdmenu_ry = 0, g_rdmenu_rw = 0, g_rdmenu_rh = 0;
static int   g_rdrop_do = -1;   // choix clique (0/1/2), execute en DEBUT de frame (zone sure)
static int mouse_over_colmenu(void) {
    return g_colpop_open && g_mouse_x >= g_colmenu_rx && g_mouse_x < g_colmenu_rx + g_colmenu_rw &&
           g_mouse_y >= g_colmenu_ry && g_mouse_y < g_colmenu_ry + g_colmenu_rh;
}

// Case a cocher dessinee dans l'arene OVERLAY (g_small_arena) -- push_checkbox, lui, ecrit dans
// g_frame_arena (reserve au contenu de frame, pas aux popups). Meme rendu, autre arene.
// `faded` = colonne VERROUILLEE (Nom) : cochee mais attenuee (#ABE2F6
// au lieu de l'accent plein) -- ca dit "toujours active, non modifiable".
static int colmenu_checkbox(float x, float y, float sz, int checked, int faded, int hov, const Theme *th,
                            float clx, float cly, float clw, float clh) {
    int n = 0;
    if (hov) {
        // Ligne SURVOLEE : le fond est deja l'accent, donc une case pleine accent y disparaitrait.
        // Contour BLANC au TRAIT (l'interieur laisse voir le bleu de la ligne)
        // + coche blanche. Vaut pour cochee ET decochee (la case reste toujours lisible).
        // Trait FIN : a 1.4 le ring SDF couvrait 2 pixels PLEINS, bien plus gras que voulu
        // (objectif : contour a ~77% d'opacite au plus, soit ~1.4 px d'encre DOUCE).
        // 1.0 nous ramene a ~1 px, de la finesse de la coche.
        n += push_ring4(&g_small_arena, x, y, sz, sz, 1.0f, 1.0f, 1.0f, 0.95f,
                        4.0f, 4.0f, 4.0f, 4.0f, 1.0f, clx, cly, clw, clh);
        if (checked)
            n += font_emit_icon(&g_small_arena, &g_menu_font, ICON_CHECK, x, y, sz, sz,
                                1.0f, 1.0f, 1.0f, 1.0f, clx, cly, clw, clh);
        return n;
    }
    if (checked) {
        Color fill = th->accent; if (faded) fill.a = 0.42f;
        Color chk  = { 1.0f, 1.0f, 1.0f, faded ? 0.75f : 1.0f };
        n += push_rect(&g_small_arena, x, y, sz, sz, COL(fill), 4.0f, clx, cly, clw, clh);
        n += font_emit_icon(&g_small_arena, &g_menu_font, ICON_CHECK, x, y, sz, sz,
                            chk.r, chk.g, chk.b, chk.a, clx, cly, clw, clh);
    } else {
        Color ring = th->text_faint; ring.a = 0.38f;
        n += push_rect_outlined(&g_small_arena, x, y, sz, sz, ring, th->menu_bg, 4.0f, clx, cly, clw, clh);
    }
    return n;
}

// Menu d'en-tete de colonne. Ordre, libelles et raccourcis :
//   Decaler a gauche / a droite . Ajuster la colonne / toutes les colonnes (Ctrl+=) . Fermer la
//   colonne (clic milieu) . Restaurer par defaut / d'usine ; puis la CHECKLIST des colonnes
//   disponibles (Nom verrouille). g_colpop_col porte le ColId vise (pose dans pane_build).
enum { CM_SHIFTL = 0, CM_SHIFTR, CM_FIT, CM_FITALL, CM_CLOSE, CM_DEFAULT, CM_FACTORY };
// Icones du menu : on n'en utilise que
// QUATRE, dont deux reutilisees -- le meme pictogramme "ajuster" pour la colonne et pour toutes,
// le meme "restaurer" pour defaut et usine. Les chevrons doubles sont composes de 2 chevrons.
enum { ICK_CHEVL2 = 0, ICK_CHEVR2, ICK_FIT, ICK_CLOSE, ICK_RESTORE };
static void colmenu_icon(int kind, float cx, float ytop, float cw, float chh, Color c,
                         float clx, float cly, float clw, float clh) {
    Font *f = &g_menu_font;
    float dpi = g_dpi_scale, mid = ytop + chh * 0.5f;
    switch (kind) {
        case ICK_CHEVL2:
            font_emit_icon_sized(&g_small_arena, f, ICON_CHEVRON_LEFT, cx - 2.0f * dpi, ytop, cw, chh, 10.0f * dpi, COL(c), clx, cly, clw, clh);
            font_emit_icon_sized(&g_small_arena, f, ICON_CHEVRON_LEFT, cx + 2.0f * dpi, ytop, cw, chh, 10.0f * dpi, COL(c), clx, cly, clw, clh);
            break;
        case ICK_CHEVR2:
            font_emit_icon_sized(&g_small_arena, f, ICON_CHEVRON_RIGHT, cx - 2.0f * dpi, ytop, cw, chh, 10.0f * dpi, COL(c), clx, cly, clw, clh);
            font_emit_icon_sized(&g_small_arena, f, ICON_CHEVRON_RIGHT, cx + 2.0f * dpi, ytop, cw, chh, 10.0f * dpi, COL(c), clx, cly, clw, clh);
            break;
        case ICK_FIT: {   // |<->| : deux montants FINS + une petite double fleche entre eux
            float bw = 1.0f * dpi, bh = 8.0f * dpi;
            push_rect(&g_small_arena, cx + 5.5f * dpi,  mid - bh * 0.5f, bw, bh, COL(c), 0, clx, cly, clw, clh);
            push_rect(&g_small_arena, cx + 15.5f * dpi, mid - bh * 0.5f, bw, bh, COL(c), 0, clx, cly, clw, clh);
            push_rect(&g_small_arena, cx + 7.5f * dpi,  mid - 0.5f * dpi, 8.0f * dpi, 1.0f * dpi, COL(c), 0, clx, cly, clw, clh);
            font_emit_icon_sized(&g_small_arena, f, ICON_CHEVRON_LEFT,  cx - 2.5f * dpi, ytop, cw, chh, 6.0f * dpi, COL(c), clx, cly, clw, clh);
            font_emit_icon_sized(&g_small_arena, f, ICON_CHEVRON_RIGHT, cx + 2.5f * dpi, ytop, cw, chh, 6.0f * dpi, COL(c), clx, cly, clw, clh);
            break; }
        case ICK_CLOSE:
            font_emit_icon_sized(&g_small_arena, f, ICON_CLOSE, cx, ytop, cw, chh, 11.0f * dpi, COL(c), clx, cly, clw, clh);
            break;
        default:   // ICK_RESTORE : boucle fermee avec fleche, pas une courbe ouverte
            font_emit_icon_sized(&g_small_arena, f, 0xE72C, cx, ytop, cw, chh, 12.0f * dpi, COL(c), clx, cly, clw, clh);
            break;
    }
}
static void draw_colmenu(const Theme *th, int w, int h) {
    if (!g_colpop_open) return;
    int fr = (i18n_get_lang() == LANG_FR);
    int target = g_colpop_col;                 // ColId vise (colonne sous le clic droit)
    int t_name = col_lockable((ColId)target);  // la colonne Nom : verrouillee
    // Ordre, libelles, raccourcis et groupement :
    // 4 actions sur la colonne visee, separateur, puis 3 actions globales.
    struct { const char *lfr, *len, *sfr, *sen; int icon, act, sep, dis; } A[] = {
        { "Décaler la colonne à gauche",       "Move Column Left",       NULL,          NULL,         ICK_CHEVL2,  CM_SHIFTL,  0, 0 },   // Nom aussi : la position est libre
        { "Décaler la colonne à droite",       "Move Column Right",      NULL,          NULL,         ICK_CHEVR2,  CM_SHIFTR,  0, 0 },
        { "Ajuster la colonne au contenu",     "Fit Column To Contents",      NULL,          NULL,         ICK_FIT,     CM_FIT,     0, t_name },
        { "Fermer la colonne",                 "Remove Column",            "Clic milieu", "Middle Click",ICK_CLOSE,   CM_CLOSE,   0, t_name },
        { "Ajuster toutes les colonnes",       "Fit All Columns", "Ctrl+=",      "Ctrl+=",     ICK_FIT,     CM_FITALL,  1, 0 },   // sep au-dessus
        { "Restaurer les colonnes par défaut", "Reset Columns", NULL,          NULL,         ICK_RESTORE, CM_DEFAULT, 0, 0 },
        { "Restaurer les colonnes d'usine",    "Reset To Built-in Columns", NULL,          NULL,         ICK_RESTORE, CM_FACTORY, 0, 0 },
    };
    int na = (int)(sizeof(A) / sizeof(A[0]));

    Font *f = &g_menu_font;
    float dpi = g_dpi_scale, lh = f->line_height;
    // Mesures : lignes de 25 px, marge verticale 5, bandeau de
    // separateur 10 (filet centre), bordure 1 px.
    float irh = UI_H_MENU_ROW * dpi, padv = UI_PAD_MENU_V * dpi, seph = UI_H_MENU_SEP * dpi;
    float leftpad = 10.0f * dpi, rightpad = 12.0f * dpi;
    float iconw = 22.0f * dpi;                  // colonne d'icone (actions)
    float gap   = 30.0f * dpi;                  // ecart minimal libelle <-> raccourci/case
    float chk   = 15.0f * dpi;                  // taille des cases a cocher

    // Largeurs : plus grand libelle (actions + colonnes), plus grande partie droite (raccourci / case).
    float maxlbl = 0.0f, maxright = chk;
    for (int i = 0; i < na; i++) {
        float lw = font_text_width(f, fr ? A[i].lfr : A[i].len); if (lw > maxlbl) maxlbl = lw;
        const char *s = fr ? A[i].sfr : A[i].sen;
        if (s) { float sw = font_text_width(f, s); if (sw > maxright) maxright = sw; }
    }
    for (int id = 0; id < COL_COUNT; id++) {
        float lw = font_text_width(f, col_label((ColId)id)); if (lw > maxlbl) maxlbl = lw;
    }
    float pw2 = leftpad + iconw + maxlbl + gap + maxright + rightpad;

    // Hauteur : actions (+ separateurs) + separateur avant la checklist + COL_COUNT lignes.
    int nsep = 0; for (int i = 0; i < na; i++) if (A[i].sep) nsep++;
    float ph2 = 2.0f * padv + (float)na * irh + (float)nsep * seph + seph + (float)COL_COUNT * irh;

    float px2 = g_colpop_x, py2 = g_colpop_y;
    popup_place(&px2, &py2, pw2, ph2, (float)w, (float)h, -1.0f);
    // Plancher haut : le popup remonte si besoin, mais JAMAIS au-dessus du panneau (sinon il
    // recouvrait la barre de titre et les onglets).
    if (py2 < g_colpop_ymin) py2 = g_colpop_ymin;
    g_colmenu_rx = px2; g_colmenu_ry = py2; g_colmenu_rw = pw2; g_colmenu_rh = ph2;

    // Fond #F8F8F8 (th->menu_bg) et non blanc (bordure : cf. CARD_POPUP).
    push_card(&g_small_arena, th, &CARD_POPUP, px2, py2, pw2, ph2, th->menu_bg, 1.0f, 0, 0, (float)w, (float)h);
    float labelx = menu_label_x(px2, 1);
    Color white = { 1, 1, 1, 1 };

    // L'item courant ne doit jamais designer une action DESACTIVEE (cas de la colonne Nom, dont
    // les 4 premieres actions sont grisees) : on le recale sur la 1re action utilisable.
    if (g_colpop_cur >= 0 && g_colpop_cur < na && A[g_colpop_cur].dis) {
        int k = 0; while (k < na && A[k].dis) k++;
        g_colpop_cur = k;   // si tout est grise, k == na -> 1re ligne de la checklist
    }

    // --- Actions ---
    float iy = py2 + padv;
    for (int i = 0; i < na; i++) {
        if (A[i].sep) {
            menu_sep(&g_small_arena, th, px2, pw2, iy, 1.0f, px2, py2, pw2, ph2, NULL);
            iy += seph;
        }
        int hov = !A[i].dis && menu_row_hover(px2, pw2, iy, irh);
        if (hov) g_colpop_cur = i;          // le survol DEPLACE l'item courant...
        int cur = (g_colpop_cur == i);      // ...mais c'est `cur` qui pilote le surlignage,
                                            //    donc il persiste quand la souris sort du menu.
        Color tc = menu_row(&g_small_arena, th, px2, pw2, iy, irh,
                            A[i].dis ? MENU_DISABLED : cur ? MENU_LIT : 0, 1.0f, px2, py2, pw2, ph2, NULL);
        colmenu_icon(A[i].icon, menu_icon_x(px2), iy, iconw, irh, tc, px2, py2, pw2, ph2);
        font_emit_text(&g_small_arena, f, fr ? A[i].lfr : A[i].len,
                       labelx, iy + (irh - lh) * 0.5f, COL(tc), px2, py2, pw2, ph2);
        const char *sc = fr ? A[i].sfr : A[i].sen;
        if (sc) {
            float sw = font_text_width(f, sc);
            Color scc = A[i].dis ? th->text_faint : (cur ? white : th->text_faint);
            font_emit_text(&g_small_arena, f, sc, menu_right_x(px2, pw2) - sw, iy + (irh - lh) * 0.5f,
                           COL(scc), px2, py2, pw2, ph2);
        }
        if (hov && g_click) {
            int idx = cols_index_of((ColId)target);
            switch (A[i].act) {
                case CM_SHIFTL:  if (idx >= 0) { colanim_snapshot(g_colpop_pane); cols_move(idx, -1); } break;
                case CM_SHIFTR:  if (idx >= 0) { colanim_snapshot(g_colpop_pane); cols_move(idx, +1); } break;
                case CM_FIT:     g_colfit_req = (ColId)target; break;   // mesure differee (pane_build)
                case CM_FITALL:  g_colfit_all = 1; break;
                case CM_CLOSE:   if (!t_name) cols_toggle((ColId)target); break;
                case CM_DEFAULT: cols_default(); break;
                case CM_FACTORY: cols_factory(); break;
            }
            settings_mark_dirty();
            g_colpop_open = 0; g_click = 0; g_dirty = 1;
        }
        iy += irh;
    }

    // --- Separateur puis CHECKLIST des colonnes disponibles (ordre usine = ordre de l'enum) ---
    menu_sep(&g_small_arena, th, px2, pw2, iy, 1.0f, px2, py2, pw2, ph2, NULL);
    iy += seph;
    for (int id = 0; id < COL_COUNT; id++) {
        int lock = col_lockable((ColId)id);                 // Nom : toujours coche, non cliquable
        int ci = cols_index_of((ColId)id);
        int vis = (ci >= 0) ? g_cols[ci].visible : 0;
        int hov = !lock && menu_row_hover(px2, pw2, iy, irh);
        if (hov) g_colpop_cur = na + id;         // meme principe que les actions : survol -> courant
        int cur = (g_colpop_cur == na + id);
        Color tc = menu_row(&g_small_arena, th, px2, pw2, iy, irh,
                            lock ? MENU_DISABLED : cur ? MENU_LIT : 0, 1.0f, px2, py2, pw2, ph2, NULL);
        font_emit_text(&g_small_arena, f, col_label((ColId)id),
                       labelx, iy + (irh - lh) * 0.5f, COL(tc), px2, py2, pw2, ph2);
        // Contour blanc de la case des que la ligne est COURANTE (fond accent), pas seulement survolee.
        colmenu_checkbox(menu_right_x(px2, pw2) - chk, iy + (irh - chk) * 0.5f, chk,
                         lock ? 1 : vis, lock, cur, th, px2, py2, pw2, ph2);
        if (hov && g_click) {   // bascule la visibilite ; on GARDE le menu ouvert -- ECART DELIBERE
                                // (le menu natif ferme apres chaque case) :
                                // cocher plusieurs colonnes d'affilee est plus confortable.
            cols_toggle((ColId)id);
            settings_mark_dirty();
            g_click = 0; g_dirty = 1;
        }
        iy += irh;
    }
}

static int mouse_over_rdmenu(void) {
    return g_rdrop_pending && g_mouse_x >= g_rdmenu_rx && g_mouse_x < g_rdmenu_rx + g_rdmenu_rw &&
           g_mouse_y >= g_rdmenu_ry && g_mouse_y < g_rdmenu_ry + g_rdmenu_rh;
}

static void draw_rdropmenu(const Theme *th, int w, int h) {
    if (!g_rdrop_pending || g_rdrop_do >= 0) return;   // choix deja fait : menu cache
    int fr = (i18n_get_lang() == LANG_FR);
    struct { const char *lfr, *len; int act, def, sep; } items[] = {
        { "Déplacer ici", "Move here", 2, 0, 0 },
        { "Copier ici",   "Copy here", 1, 0, 0 },
        { "Annuler",      "Cancel",    0, 0, 1 },
    };
    items[g_rdrop_move_default ? 0 : 1].def = 1;   // action par defaut : en couleur accent
    int nit = (int)(sizeof(items) / sizeof(items[0]));
    Font *f = &g_menu_font;
    float dpi = g_dpi_scale, lh = f->line_height;
    float irh = UI_H_MENU_ROW * dpi, padv = UI_PAD_MENU_V * dpi, seph = UI_H_MENU_SEP * dpi;
    float pw2 = 0.0f;
    for (int i = 0; i < nit; i++) {
        float tw2 = font_text_width(f, fr ? items[i].lfr : items[i].len);
        if (tw2 > pw2) pw2 = tw2;
    }
    pw2 += 36.0f * dpi;
    float ph2 = (float)nit * irh + 2.0f * padv + seph;
    float px2 = g_rdrop_x, py2 = g_rdrop_y;
    popup_place(&px2, &py2, pw2, ph2, (float)w, (float)h, -1.0f);
    g_rdmenu_rx = px2; g_rdmenu_ry = py2; g_rdmenu_rw = pw2; g_rdmenu_rh = ph2;

    push_card(&g_small_arena, th, &CARD_POPUP, px2, py2, pw2, ph2, th->menu_bg, 1.0f, 0, 0, (float)w, (float)h);

    float iy = py2 + padv;
    for (int i = 0; i < nit; i++) {
        if (items[i].sep) {   // filet au-dessus d'Annuler
            menu_sep(&g_small_arena, th, px2, pw2, iy, 1.0f, px2, py2, pw2, ph2, NULL);
            iy += seph;
        }
        int hov = menu_row_hover(px2, pw2, iy, irh);
        Color tc = menu_row(&g_small_arena, th, px2, pw2, iy, irh, hov ? MENU_LIT : 0, 1.0f,
                            px2, py2, pw2, ph2, NULL);
        if (!hov && items[i].def) tc = th->accent;   // action par defaut : en couleur accent
        font_emit_text(&g_small_arena, f, fr ? items[i].lfr : items[i].len,
                       menu_label_x(px2, 0), iy + (irh - lh) * 0.5f, COL(tc), px2, py2, pw2, ph2);
        if (hov && g_click) {
            // DIFFERE : on est en pleine emission et fileops_copy_move bloque (rendus
            // re-entrants -> double execution). Traite en debut de frame suivante.
            g_rdrop_do = items[i].act;
            g_click = 0;
            g_dirty = 1;
        }
        iy += irh;
    }
}

// Zones de depot d'un drag (valeurs renvoyees par ui_drop_zone).
enum { DZ_CENTER = 0, DZ_LEFT, DZ_RIGHT, DZ_TOP, DZ_BOTTOM };

// Applique le depot d'un onglet (lache en mx,my) : selon la zone du panneau cible, on
// DEPLACE l'onglet vers ce panneau (centre) ou dans une nouvelle moitie (bords). Aucun
// onglet n'est cree : l'onglet est retire de sa feuille source (qui se ferme si vide).
static void apply_drop(int tab, int mx, int my) {
    if (tab < 0 || tab >= MAX_TABS || !g_tab_used[tab]) return;
    PaneNode *target = leaf_at(g_root, mx, my);
    if (!target) return;
    int zone = ui_drop_zone(target->x, target->y, target->w, target->h,
                            (float)mx, (float)my, 0.30f);
    if (my < target->y + LEAF_TAB_H) zone = DZ_CENTER;   // lache sur la barre = ajouter ici
    PaneNode *src = leaf_with_tab(g_root, tab);   // feuille qui contient l'onglet (jamais NULL)

    if (zone == DZ_CENTER) {
        if (src == target) {                      // deja dans ce panneau : on l'y active
            for (int i = 0; i < target->ntabs; i++)
                if (target->tabs[i] == tab) { target->active = i; break; }
            focus_leaf_set(target);
            return;
        }
        leaf_detach_tab(src, tab);                // retire de la source (la ferme si vide)
        if (target->ntabs < MAX_TABS) {
            target->tabs[target->ntabs++] = tab;
            target->active = target->ntabs - 1;
        }
        focus_leaf_set(target);
        return;
    }

    // Bord -> scinder le panneau cible, l'onglet va dans la nouvelle moitie.
    SplitDir dir   = (zone == DZ_LEFT || zone == DZ_RIGHT) ? SPLIT_V : SPLIT_H;
    int      first = (zone == DZ_LEFT || zone == DZ_TOP);   // cote ou tombe l'onglet
    if (src == target && target->ntabs <= 1) return;        // seul onglet sur soi : rien a faire
    leaf_detach_tab(src, tab);                              // retire de la source
    PaneNode *fresh = leaf_split_into(target, dir, first, tab);
    if (fresh) {
        focus_leaf_set(fresh);
    } else if (target->ntabs < MAX_TABS) {                  // arbre plein : on remet l'onglet
        target->tabs[target->ntabs++] = tab;
        target->active = target->ntabs - 1;
        focus_leaf_set(target);
    }
}

// Applique le depot d'un PANNEAU entier `src` (lache en mx,my) : centre = fusionner ses
// onglets dans la cible ; bord = relocaliser src comme une moitie d'un split sur la cible.
static void apply_panel_drop(PaneNode *src, int mx, int my) {
    if (!src || src->kind != NODE_LEAF) return;
    PaneNode *target = leaf_at(g_root, mx, my);
    if (!target) return;                          // lache hors d'un panneau
    int zone = ui_drop_zone(target->x, target->y, target->w, target->h, (float)mx, (float)my, 0.30f);
    if (my < target->y + LEAF_TAB_H) zone = DZ_CENTER;

    if (target == src) {
        // Sur son PROPRE panneau : au centre = rien ; au bord = le scinder (nouvelle
        // moitie = clone du dossier courant, comme F6 dans la direction lachee).
        if (zone == DZ_CENTER) return;
        SplitDir d = (zone == DZ_LEFT || zone == DZ_RIGHT) ? SPLIT_V : SPLIT_H;
        int      f = (zone == DZ_LEFT || zone == DZ_TOP);
        char start[1024];
        snprintf(start, sizeof(start), "%s", g_tabs[src->tabs[src->active]].dir);
        int nt = tab_alloc(start);
        if (nt < 0) return;
        PaneNode *fresh = leaf_split_into(src, d, f, nt);
        if (fresh) focus_leaf_set(fresh); else tab_free(nt);
        return;
    }

    if (zone == DZ_CENTER) {
        // Fusion : les onglets de src rejoignent target, puis src disparait.
        int base = target->ntabs;
        for (int i = 0; i < src->ntabs && target->ntabs < MAX_TABS; i++)
            target->tabs[target->ntabs++] = src->tabs[i];
        if (target->ntabs > base) target->active = base;   // focus le 1er onglet fusionne
        src->ntabs = 0;                  // pour que la fermeture ne libere aucun onglet
        leaf_close(src);                 // retire src de l'arbre (vide -> rien a liberer)
        focus_leaf_set(target);
        return;
    }

    // Bord : on sort src de l'arbre et on en fait une moitie d'un split sur target.
    SplitDir dir   = (zone == DZ_LEFT || zone == DZ_RIGHT) ? SPLIT_V : SPLIT_H;
    int      first = (zone == DZ_LEFT || zone == DZ_TOP);
    detach_leaf_keep(src);               // src devient orpheline (noeud + onglets gardes)
    PaneNode *keep = node_alloc();       // recoit le contenu actuel de target
    if (!keep) { focus_leaf_set(leftmost_leaf(g_root)); return; }
    *keep = *target;
    keep->kind = NODE_LEAF; keep->parent = target; keep->a = keep->b = NULL;
    target->kind = NODE_SPLIT; target->dir = dir; target->ratio = 0.5f;
    target->a = first ? src : keep;
    target->b = first ? keep : src;
    target->a->parent = target; target->b->parent = target;
    if (g_focus_leaf == target) g_focus_leaf = keep;
    focus_leaf_set(src);
}

// Construit l'UI de CETTE frame (immediate-mode) et renvoie les shapes a dessiner.
// =============================== § build_frame_ui =============================
// --- Drag-and-drop : hooks appeles par app/dragdrop.c (thread UI, pendant un drag OLE) ---
static float g_dnd_rx, g_dnd_ry, g_dnd_rw, g_dnd_rh;   // rect du panneau cible (surlignage)

int dnd_resolve_target(int cx, int cy, char *out, int cap) {
    float fx = (float)cx, fy = (float)cy;
    // 1) Cibles FINES enregistrees par la derniere frame (lignes de dossiers, sidebar,
    //    onglets, segments du fil d'Ariane) : prioritaires sur le panneau entier.
    for (int i = 0; i < g_dnd_rects_n; i++) {
        DndRect *r = &g_dnd_rects[i];
        if (fx < r->x || fx >= r->x + r->w || fy < r->y || fy >= r->y + r->h) continue;
        snprintf(out, (size_t)cap, "%s", r->path);
        g_dnd_rx = r->x; g_dnd_ry = r->y; g_dnd_rw = r->w; g_dnd_rh = r->h;
        g_dnd_kind = r->kind;
        return 1;
    }
    // 2) Repli : le dossier du panneau sous la souris.
    PaneNode *l = g_root ? leaf_at(g_root, cx, cy) : NULL;
    if (!l || l->kind != NODE_LEAF || l->ntabs <= 0) return 0;
    Pane *p = &g_tabs[l->tabs[l->active]];
    if (p->is_thispc || p->search_mode || !p->dir[0]) return 0;   // pas de drop sur une vue virtuelle
    if (strcmp(p->dir, BIN_PATH) == 0) return 0;                  // ni dans la corbeille ouverte
    snprintf(out, (size_t)cap, "%s", p->dir);
    g_dnd_rx = l->x; g_dnd_ry = l->y + LEAF_HEAD_H;
    g_dnd_rw = l->w; g_dnd_rh = l->h - LEAF_HEAD_H;
    g_dnd_kind = -1;
    return 1;
}

// Molette pendant un drag : meme geste que la molette normale (60 px par cran, panneau
// sous la souris), appele par le hook bas-niveau de dragdrop.c.
void dnd_wheel(int cx, int cy, int delta) {
    Pane *sp = pane_at(cx, cy);
    if (!sp) return;
    sp->scroll_y -= (float)delta / 120.0f * WHEEL_STEP;
    dnd_repaint();
}

// --- Spring-loading : pendant un drag, survoler ~1,2 s une cible "dossier" (ligne, cellule,
// segment du fil d'Ariane) y NAVIGUE ; le bouton <- de la barre d'outils remonte l'historique.
// Espace = naviguer tout de suite. Ret. arr. = defaire la derniere navigation de CE drag.
// Drag annule ou parti ailleurs = retour au dossier initial : explorer est sans engagement,
// seul un depot reussi valide la navigation.
#define SPRING_DELAY_MS 1200
static char  g_spring_cand[1024] = "";        // cible candidate (chemin, ou "::back")
static unsigned long long g_spring_t0 = 0;    // debut du survol (instant absolu : u64 ms, JAMAIS float)
static float g_spring_frac = 0.0f;            // progression 0..1 (remplissage visuel de l'anneau)
static int   g_drag_springs = 0;              // nb de navigations spring pendant CE drag
static char  g_spring_from[8][1024];          // d'ou chaque navigation est partie ("Revenir a X")
static char  g_spring_ops[16];                // 0 = navigate_to, 1 = navigate_back (pour defaire)
static char  g_drag_home[1024] = "";          // dossier initial (restaure si le drag n'aboutit pas)
static PaneNode *g_drag_leafnav = NULL;       // feuille naviguee par les springs

// Nom d'affichage d'un chemin pour le badge : libelle convivial pour une racine de lecteur
// ("Disque local (C:)"), sinon le dernier composant.
static void dnd_disp_name(const char *path, char *out, int cap) {
    char dl[80];
    {   int cid = col_path_id(path);
        if (cid >= 0) { snprintf(out, (size_t)cap, "%s", col_name(cid)); return; }
        if (strcmp(path, "::col:new") == 0) { snprintf(out, (size_t)cap, "%s", tr(STR_COL_NEW)); return; } }
    if (places_drive_label(path, dl, sizeof(dl))) { snprintf(out, (size_t)cap, "%s", dl); return; }
    const char *bs = strrchr(path, '\\');
    snprintf(out, (size_t)cap, "%s", (bs && bs[1]) ? bs + 1 : path);
}

void dnd_spring_tick(int cx, int cy) {
    unsigned long long now = GetTickCount64();
    // La boucle modale OLE mange le clavier : on sonde l'etat async (front montant).
    static int prevb = 0, prevs = 0;
    int nowb = (GetAsyncKeyState(VK_BACK)  & 0x8000) != 0;
    int nows = (GetAsyncKeyState(VK_SPACE) & 0x8000) != 0;
    int back_edge  = nowb && !prevb;
    int space_edge = nows && !prevs;
    prevb = nowb; prevs = nows;

    // Ret. arr. : DEFAIT la derniere navigation de ce drag (spring inverse).
    if (back_edge && g_drag_springs > 0 && g_drag_leafnav) {
        focus_leaf_set(g_drag_leafnav);
        g_drag_springs--;
        if (g_drag_springs < 16 && g_spring_ops[g_drag_springs]) navigate_forward();
        else                                                     navigate_back();
        g_spring_cand[0] = 0; g_spring_frac = 0.0f;
        return;
    }

    // Cible candidate : dossier FIN (ligne/cellule/segment) different du dossier courant du
    // panneau, ou le bouton <- ("::back") si son historique n'est pas vide.
    PaneNode *leaf = g_root ? leaf_at(g_root, cx, cy) : NULL;
    char cand[1024]; cand[0] = 0;
    if (leaf && leaf->kind == NODE_LEAF && leaf->ntabs > 0 && g_dnd_target[0] &&
        (g_dnd_kind == 0 || g_dnd_kind == 3 || g_dnd_kind == 4)) {
        Pane *lp = &g_tabs[leaf->tabs[leaf->active]];
        if (g_dnd_kind == 4) { if (lp->back_n > 0) snprintf(cand, sizeof(cand), "%s", g_dnd_target); }
        else if (_stricmp(g_dnd_target, lp->dir) != 0) snprintf(cand, sizeof(cand), "%s", g_dnd_target);
    }
    if (_stricmp(cand, g_spring_cand) != 0) {   // cible changee -> le chrono repart (le chrono est
        snprintf(g_spring_cand, sizeof(g_spring_cand), "%s", cand);   // accroche au CHEMIN, pas au pixel)
        g_spring_t0 = now;
    }
    if (!g_spring_cand[0]) { g_spring_frac = 0.0f; return; }
    float fr = (float)(now - g_spring_t0) / (float)SPRING_DELAY_MS;
    g_spring_frac = fr > 1.0f ? 1.0f : fr;

    if (g_spring_frac >= 1.0f || space_edge) {   // survol assez long (ou Espace) : on navigue
        focus_leaf_set(leaf);
        // Spring dans une AUTRE feuille que la precedente : nouvelle exploration, pile remise.
        if (g_drag_leafnav && g_drag_leafnav != leaf) g_drag_springs = 0;
        if (g_drag_springs == 0) snprintf(g_drag_home, sizeof(g_drag_home), "%s", P->dir);
        if (g_drag_springs < 8)  snprintf(g_spring_from[g_drag_springs], sizeof(g_spring_from[0]), "%s", P->dir);
        if (g_drag_springs < 16) g_spring_ops[g_drag_springs] = (char)(g_dnd_kind == 4);
        g_drag_leafnav = leaf;
        if (g_dnd_kind == 4) navigate_back();
        else                 navigate_to(g_spring_cand);
        g_drag_springs++;
        g_spring_cand[0] = 0; g_spring_frac = 0.0f;
    }
}

void dnd_drag_end(int dropped) {
    if (!dropped && g_drag_springs > 0 && g_drag_leafnav) {   // annule/parti : retour case depart
        focus_leaf_set(g_drag_leafnav);
        navigate_to(g_drag_home);
    }
    g_drag_springs = 0; g_drag_leafnav = NULL; g_drag_home[0] = 0;
    g_spring_cand[0] = 0; g_spring_frac = 0.0f;
}

// Depot sur une collection (hook appele par dragdrop.c, thread UI, hors emission).
void dnd_drop_collection(const char *dest, const char *const *paths, int n) {
    int id = col_path_id(dest), fresh = 0;
    if (id < 0 && strcmp(dest, "::col:new") == 0) { id = col_create(tr(STR_COL_NEWNAME)); fresh = 1; }
    if (id < 0) return;
    for (int i = 0; i < n; i++) if (paths[i] && paths[i][0]) col_add(id, paths[i]);
    settings_mark_dirty();
    if (fresh) {
        // Creee par le depot : le nom s'ouvre en edition, valeur par defaut selectionnee.
        colname_begin(id);
    } else {
        g_col_flash_id = id; g_col_flash_t0 = now_ms();
    }
    dnd_repaint();
}

// Auto-scroll pendant un drag : pres du bord haut/bas d'une liste, elle defile toute seule
// (OLE rappelle DragOver periodiquement meme souris immobile -> cadence bornee par horloge).
void dnd_autoscroll(int cx, int cy) {
    static unsigned long long s_last = 0;   // instant absolu : u64 ms (JAMAIS float, cf. convention)
    unsigned long long now = GetTickCount64();
    if (now - s_last < 30) return;
    for (int i = 0; i < g_dnd_views_n; i++) {
        DndView *v = &g_dnd_views[i];
        if ((float)cx < v->x || (float)cx >= v->x + v->w ||
            (float)cy < v->y || (float)cy >= v->y + v->h) continue;
        float band = 32.0f * g_dpi_scale, d = 0.0f;
        if      ((float)cy <  v->y + band && v->pane->scroll_y > 0.0f) d = -16.0f;
        else if ((float)cy >= v->y + v->h - band)                      d =  16.0f;
        if (d != 0.0f) { v->pane->scroll_y += d; s_last = now; dnd_repaint(); }   // clamp au prochain build
        return;
    }
}

void dnd_repaint(void) { g_dirty = 1; if (g_ready) render_frame(g_hwnd); }

void dnd_after_drop(const char *dest) {
    (void)dest;
    g_refresh_pending = 1;   // re-scan de la vue courante a la prochaine frame
    dnd_repaint();
}

// --- Recapitulatif de la selection pour l'inspecteur ----------------------------------------
// Parcourt la selection du panneau et la resume par LIBELLE DE TYPE -- le meme libelle que la
// colonne Type et que le popup de types (cf. inspector.h). La table est statique : 32 entrees a
// un chemin chacune font ~34 Ko, de quoi malmener une pile.
static void inspector_feed_selection(Pane *pane) {
    static InspSelType t[INSP_SEL_TYPES_MAX];
    int nt = 0, nsel = 0, ndirs = 0, nfiles = 0, total_known = 1;
    unsigned long long total = 0;
    int n = pane_disp_count(pane);
    for (int i = 0; i < n; i++) {
        FileEntry *e = pane_disp_entry(pane, i);
        if (!e || !e->selected) continue;
        nsel++;
        if (e->is_dir) ndirs++; else nfiles++;
        // La taille d'un dossier n'existe qu'apres parcours recursif (size_ready).
        int known = e->is_dir ? e->size_ready : 1;
        if (known) total += e->size; else total_known = 0;

        char lbl[48];
        files_type_label(e, lbl, sizeof(lbl));
        int k = -1;
        for (int j = 0; j < nt; j++) if (strcmp(t[j].label, lbl) == 0) { k = j; break; }
        if (k < 0) {
            if (nt >= INSP_SEL_TYPES_MAX) continue;   // au-dela on ne detaille plus, mais on compte
            k = nt++;
            snprintf(t[k].label, sizeof(t[k].label), "%s", lbl);
            t[k].count = 0; t[k].is_dir = e->is_dir; t[k].size = 0; t[k].size_known = 1;
            t[k].repr[0] = 0;
            // Un representant du type, pour que la ligne porte la vraie icone (un .exe ou un
            // .lnk a la sienne, elle ne se deduit pas de l'extension).
            if (pane->disp_active) snprintf(t[k].repr, sizeof(t[k].repr), "%s", pane->disp[i].path);
            else                   entry_abs_path(pane, pane_filt(pane)[i], t[k].repr, sizeof(t[k].repr));
        }
        t[k].count++;
        if (known) t[k].size += e->size; else t[k].size_known = 0;
    }
    if (nsel > 1) inspector_set_selection(nsel, ndirs, nfiles, total, total_known, t, nt);
    else          inspector_clear_selection();
}

// Le nombre de formes de la passe principale, LU dans l'arene de frame (cf. ShapeStream) et non
// plus additionne a la main. Le compte additionne (`manual`) n'est garde que pour signaler un
// ecart -- un oubli ou un ajout de trop qui, avant, decalait les passes ou faisait lire au
// renderer au-dela de la fin. `where` : 0 debut des overlays, 1 fin du menu, 2 fin de frame.
static ShapeStream g_frame_stream;
static int frame_count_at(int manual, int where) {
    static const char *names[] = { "debut des overlays", "fin du menu", "fin de frame" };
    static int warned[3], torn;
    int real = shape_stream_count(&g_frame_stream);
    if (!shape_stream_whole(&g_frame_stream) && !torn) {
        torn = 1;   // invariant de l'arene de frame rompu : autre chose qu'une Shape poussee
        LOG("bandes: l'arene de frame ne tombe plus sur une forme entiere (%s)", names[where]);
    }
    if (real != manual && !warned[where]) {
        warned[where] = 1;
        LOG("bandes: compte manuel %d, formes reelles %d (%s)", manual, real, names[where]);
    }
    return real;
}

// Geometrie de la ligne du haut du filtre par type (loupe, champ, cases "tout cocher" /
// "tout decocher", croix), PARTAGEE par le dessin et le clic. Deux copies avaient diverge : le
// clic placait le curseur d'apres une loupe de 12 px, le dessin en posait une de 14 -- le curseur
// tombait 2 px a cote du point clique. Tout suit l'echelle de l'ecran.
typedef struct { float bsz, closew, closex, desx, selx, btn_y, fld_x, fld_r, msz, tx, hpad; } TfHdr;
static TfHdr tfpop_hdr(float px, float py, float pw) {
    float k = g_dpi_scale;
    TfHdr g;
    g.bsz    = 15.0f * k;
    g.closew = 13.0f * k;
    g.closex = px + pw - TFPOP_PAD - g.closew;
    g.desx   = g.closex - 11.0f * k - g.bsz;   // croix de fermeture un peu detachee
    g.selx   = g.desx - 10.0f * k - g.bsz;     // assez d'ecart pour les fonds bleus de survol
    g.btn_y  = py + TFPOP_PAD + (TFPOP_HDR_H - g.bsz) * 0.5f;
    g.fld_x  = px + TFPOP_PAD + 2.0f * k;
    g.fld_r  = g.selx - 8.0f * k;              // bord droit de la zone de saisie
    g.msz    = 14.0f * k;                      // loupe
    g.tx     = g.fld_x + g.msz + 7.0f * k;     // origine du texte
    g.hpad   = 4.0f * k;                       // le fond bleu de survol DEBORDE le bouton
    return g;
}

// --- BARRE LATERALE AU CLAVIER -------------------------------------------------------------
// Tab y entre et en sort. Haut/Bas la parcourent, Debut/Fin/Page aussi ; Droite deplie (ou
// descend dans la branche deja ouverte), Gauche replie (ou remonte au parent) ; Entree ou Espace
// ouvre, Echap rend le clavier a la liste. Les lignes s'INSCRIVENT a chaque image, dans l'ordre
// ou elles sont dessinees (sbk_row) : le clavier se deplace dans la liste de l'image precedente,
// et le geste (ouvrir, plier) est execute par la ligne visee a l'image suivante -- par le meme
// chemin qu'un clic, sans en dupliquer la logique.
// Inscrit une ligne ; renvoie les gestes clavier qui la visent. exp : -1 rien a deplier,
// 0 repliee, 1 depliee. level : 0 en-tete, 1 element, 2 lecteur, 2 + profondeur dans l'arbre.
static int sbk_row(unsigned long long key, float y, float h, int level, int exp) {
    int b = g_sbk_buf;
    if (g_sbk_n[b] < SBK_MAX) g_sbk[b][g_sbk_n[b]++] = (SbkRow){ key, y, h, (short)level, (signed char)exp };
    if (!g_sb_kbd || key != g_sbk_key) return 0;
    g_sbk_fy = y; g_sbk_fh = h;
    if (g_sbk_reveal) {
        float ns = scroll_reveal(g_sb_scroll, g_sb_h, y + g_sb_scroll - g_sb_y, h);
        if (ns != g_sb_scroll) { g_sb_scroll = ns; g_dirty = 1; }
        g_sbk_reveal = 0;
    }
    int f = SBK_FOCUS;
    if (g_sbk_act == 1) f |= SBK_OPEN;
    else if (g_sbk_act == 2) f |= SBK_TOGGLE;
    g_sbk_act = 0;
    return f;
}
static void sbk_open_path(const char *path) {
    snprintf(g_nav_path,    sizeof(g_nav_path),    "%s", path);
    snprintf(g_sb_sel_path, sizeof(g_sb_sel_path), "%s", path);
}

// L'AUTRE panneau : le dernier autre focalise, sinon le premier venu. NULL s'il n'y en a qu'un.
static PaneNode *other_leaf(void) {
    if (g_prev_leaf && g_prev_leaf->used && g_prev_leaf->kind == NODE_LEAF &&
        g_prev_leaf != g_focus_leaf && g_prev_leaf->ntabs > 0) return g_prev_leaf;
    for (int i = 0; i < MAX_NODES; i++)
        if (g_nodes[i].used && g_nodes[i].kind == NODE_LEAF && &g_nodes[i] != g_focus_leaf &&
            g_nodes[i].ntabs > 0) return &g_nodes[i];
    return NULL;
}

// --- Arbre de la barre laterale : les dossiers sous les lecteurs (etat et listes : app/tree.c) ---
static char g_sb_other_path[1024];   // Ctrl+clic : a ouvrir dans l'AUTRE panneau (differe, cf. render_frame)
// Clic droit sur une entree de la barre : son menu s'ouvre APRES le dessin de la barre (il faut
// la taille de la fenetre pour le placer). `tree` : -1 sans arbre, 0 replie, 1 deplie.
static char g_sb_rc_path[1024];
static int  g_sb_rc_tree = -1;
static void sb_menu_request(const char *path, int tree) {
    snprintf(g_sb_rc_path, sizeof(g_sb_rc_path), "%s", path);
    g_sb_rc_tree = tree;
    g_rclick = 0;
}
static int  g_sbt_reveal;            // on vient d'arriver dans un dossier : amener sa ligne a l'ecran
static ULONGLONG g_sb_nav_quiet;     // navigation lancee D'UN CLIC dans la barre : elle ne defile pas
#define SBT_CHEV_GAP (5.0f * g_dpi_scale)   // ecart chevron | icone
// RETRAIT DEGRESSIF : jusqu'au palier, chaque niveau decale d'un plein cran ; au-dela, de quelques
// pixels seulement, et un trait vertical sous le chevron de chaque dossier ouvert dit ce qu'il
// contient. Sans cela, au 7e niveau il ne restait qu'une soixantaine de pixels pour le nom.
// Le pas profond laisse un pixel d'air entre un trait et le chevron de l'enfant (demi-chevron 5).
#define SBT_DEEP      4
#define SBT_DEEP_STEP (7.0f * g_dpi_scale)

// Teinte des chevrons de l'arbre : le texte attenue, plus clair que text_faint -- sur un theme
// sombre, celui-ci se perdait dans le fond.
static Color sbt_chev_color(const Theme *th) { Color c = th->text; c.a = 0.55f; return c; }
static ULONGLONG g_sbt_reveal_t;     // ... depuis cet instant

typedef struct {
    const Theme *th;
    float sx, sw, sb_r;        // geometrie des lignes de la barre
    float tx0, ind;            // x de l'icone d'un lecteur ; decalage par niveau
    float row_h, ic;
    float cx, cy, cw, ch;      // clip de la barre
    Color fill, edge, white;   // survol
} SbtCtx;

// x de l'icone d'une ligne de profondeur `depth` (0 = le lecteur).
static float sbt_icon_x(const SbtCtx *k, int depth) {
    int full = depth < SBT_DEEP ? depth : SBT_DEEP;
    return k->tx0 + (float)full * k->ind + (float)(depth - full) * SBT_DEEP_STEP;
}

static int sbt_kid_shown(const SbtKid *k) {
    return !((k->hidden && !g_show_hidden) || (k->system && !g_show_system));
}
// Enfants AFFICHES d'une branche ouverte (sans les caches), -1 tant qu'elle n'est pas lue.
static int sbt_visible_kids(const char *path, int *slow) {
    const SbtKid *kids;
    int n = sbt_kids(path, &kids, slow);
    if (n < 0) return -1;
    int v = 0;
    for (int i = 0; i < n; i++) v += sbt_kid_shown(&kids[i]);
    return v;
}
// Chevron d'une branche ; rouet si sa premiere lecture traine.
// Poubelle d'une ligne de la barre laterale (marque-page, etiquette, emplacement saisi), montree
// au survol de la ligne. Design explorateur : la ligne survolee est un aplat d'accent, donc
// blanc estompe puis blanc plein. Version web : le survol de ligne n'est qu'un voile -- un blanc
// de plus ne s'y verrait pas (et disparait sur fond clair) ; gris au repos, puis ACCENT sur une
// pastille d'accent doux quand c'est elle qu'on vise.
static int sb_trash(const Theme *th, float x, float y, float rh, int on, Color white_t,
                    float clx, float cly, float clw, float clh) {
    int n = 0;
    float bw = 18.0f * g_dpi_scale;
    Color c;
    if (g_web_ui) {
        c = on ? th->accent : th->text_faint;
        if (on) {
            float ph = 22.0f * g_dpi_scale;
            n += push_rect(&g_frame_arena, x - 2.0f * g_dpi_scale, y + (rh - ph) * 0.5f, bw + 4.0f * g_dpi_scale, ph,
                           COL(th->accent_dim), 6.0f * g_dpi_scale, clx, cly, clw, clh);
        }
    } else {
        c = on ? white_t : (Color){ 1.0f, 1.0f, 1.0f, 0.65f };   // sur fond bleu : blanc
    }
    n += font_emit_icon_sized(&g_frame_arena, &g_font, ICON_TRASH, x, y, bw, rh, 13.0f * g_dpi_scale,
                              COL(c), clx, cly, clw, clh);
    return n;
}

static int sbt_chevron(const SbtCtx *k, float x, float y, float w, float h, int open, int slow, Color c) {
    if (slow) {
        g_dirty = 1;   // le rouet tourne
        return push_spinner(&g_frame_arena, x + w * 0.5f, y + h * 0.5f, 4.5f * g_dpi_scale, c,
                            (unsigned)GetTickCount64(), k->cx, k->cy, k->cw, k->ch);
    }
    return font_emit_icon_sized(&g_frame_arena, &g_font, open ? ICON_CHEVRON_DOWN : ICON_CHEVRON_RIGHT,
                                x, y, w, h, 10.0f * g_dpi_scale, COL(c), k->cx, k->cy, k->cw, k->ch);
}
// Clic sur une branche (ou un lecteur) : y aller ; Ctrl = dans l'autre panneau ; milieu = nouvel onglet.
// Double-clic, comme dans l'Explorateur : le premier clic ouvre le dossier, le second deplie ou
// replie sa branche (`can_toggle` : elle a des sous-dossiers). Le suivi du dossier ouvert ne
// deplie que les PARENTS : il ne defait pas ce geste.
static void sbt_click(const char *path, int on_chev, int can_toggle) {
    if (g_rclick) { sb_menu_request(path, can_toggle ? (sbt_is_open(path) ? 1 : 0) : -1); return; }
    if (on_chev && (g_click || g_dblclick)) { sbt_toggle(path); settings_mark_dirty(); g_dirty = 1; }
    else if (g_click) {
        if (g_click_ctrl) snprintf(g_sb_other_path, sizeof(g_sb_other_path), "%s", path);
        else {
            snprintf(g_nav_path,    sizeof(g_nav_path),    "%s", path);
            snprintf(g_sb_sel_path, sizeof(g_sb_sel_path), "%s", path);
            if (g_dblclick && can_toggle) { sbt_toggle(path); settings_mark_dirty(); g_dirty = 1; }
        }
    }
    if (g_mclick) { mclick_open_bg(P, path, 1); g_mclick = 0; }
}

// La branche a-t-elle un chevron ? Pas si on la sait sans sous-dossier (sondee, ou lue et vide).
static int sbt_has(const SbtKid *kd, int open, int nvis) {
    return open ? (nvis != 0)
                : (kd->sub == 0 || kd->sub == 1 || (kd->sub == 2 && (g_show_hidden || g_show_system)));
}

static int sbt_row(const SbtCtx *k, const SbtKid *kd, const char *kp, int depth, float sy,
                   int open, int nvis, int slow) {
    const Theme *th = k->th;
    int cnt = 0;
    float rh = k->row_h, icx = sbt_icon_x(k, depth), chx = icx - k->ind - SBT_CHEV_GAP;
    int hov = g_mouse_x >= g_sb_x && g_mouse_x < k->sb_r &&
              g_mouse_y >= sy && g_mouse_y < sy + rh && !fc_hover_blocked();
    if (hov) g_hover_link = 1;
    int selected = g_sb_sel_path[0] && sbt_path_eq(g_sb_sel_path, kp);
    if (selected) {
        cnt += push_rect(&g_frame_arena, k->sx, sy, k->sw, rh, COL(th->accent_dim), 6, k->cx, k->cy, k->cw, k->ch);
    } else if (hov) {
        cnt += push_rect(&g_frame_arena, k->sx, sy, k->sw, rh, COL(k->edge), 6.0f, k->cx, k->cy, k->cw, k->ch);
        cnt += push_rect(&g_frame_arena, k->sx + 1.0f, sy + 1.0f, k->sw - 2.0f, rh - 2.0f, COL(k->fill), 5.0f,
                         k->cx, k->cy, k->cw, k->ch);
    } else if (sbt_path_eq(kp, P->dir)) {   // dossier courant : le gris neutre des emplacements
        Color cur = { th->sidebar.r + (th->text.r - th->sidebar.r) * 0.13f,
                      th->sidebar.g + (th->text.g - th->sidebar.g) * 0.13f,
                      th->sidebar.b + (th->text.b - th->sidebar.b) * 0.13f, 1.0f };
        cnt += push_rect(&g_frame_arena, k->sx, sy, k->sw, rh, COL(cur), 6, k->cx, k->cy, k->cw, k->ch);
    }
    int has = sbt_has(kd, open, nvis);
    Color fg = (hov && !selected) ? k->white : th->text;
    Color cf = (hov && !selected) ? k->white : sbt_chev_color(th);
    if (has) cnt += sbt_chevron(k, chx, sy, k->ind, rh, open, open && slow, cf);
    float u0, v0, u1, v1;
    if (kd->inarc) icons_get_folder(&u0, &v0, &u1, &v1);       // chemin virtuel : le shell n'en sait rien
    else           icons_get_path_lazy(kp, !kd->arc, &u0, &v0, &u1, &v1);   // jamais d'I/O a chaque image
    cnt += push_icon(&g_frame_arena, icx, sy + (rh - k->ic) * 0.5f, k->ic, u0, v0, u1, v1, k->cx, k->cy, k->cw, k->ch);
    float lx = icx + k->ic + 6.0f;
    char lb[256];
    const char *shown = sb_label(lb, sizeof(lb), kd->name, lx, k->sx + k->sw, SB_RES_NONE);
    font_emit_text(&g_small_arena, &g_menu_font, shown, lx, sy + (rh - g_menu_font.line_height) * 0.5f,
                   COL(fg), k->cx, k->cy, k->cw, k->ch);
    if (hov && strcmp(shown, kd->name) != 0 && tooltip_hover(kp, k->sx + k->sw + 8.0f, sy, TT_BELOW))
        tooltip_row("", kp);   // nom abrege : en entier dans l'infobulle
    dnd_reg_rect(k->sx, sy, k->sw, rh, 1, kp);   // une branche = cible du glisser-deposer
    if (hov) sbt_click(kp, has && g_mouse_x >= chx && g_mouse_x < chx + k->ind, has);
    return cnt;
}

// Les enfants de `path` (deplie), recursivement. Les lignes hors de la barre ne sont pas
// dessinees ; on ne descend que dans les branches ouvertes.
static int emit_sbtree(const SbtCtx *k, const char *path, int depth, float *psy) {
    const SbtKid *kids;
    int n = sbt_kids(path, &kids, NULL);
    if (n <= 0) return 0;
    int cnt = 0;
    int deeper = sbt_open_under(path);   // sinon inutile de demander l'etat de chaque enfant
    for (int i = 0; i < n; i++) {
        const SbtKid *kd = &kids[i];
        if (!sbt_kid_shown(kd)) continue;
        float sy = *psy;
        int vis = sy + k->row_h > k->cy && sy < k->cy + k->ch;
        // Hors de l'ecran on saute la ligne -- sauf en mode clavier, ou la liste doit etre
        // entiere pour que les fleches puissent y descendre.
        if (!vis && !deeper && !g_sbt_reveal && !g_sb_kbd) { *psy += k->row_h; continue; }
        char kp[1024];
        sbt_join(path, kd->name, kp, (int)sizeof(kp));
        if (g_sbt_reveal && sbt_path_eq(kp, P->dir)) {
            // Arrivee dans un dossier : sa ligne vient a l'ecran si elle n'y est pas. Tant que des
            // branches arrivent encore (lues en fond), elles peuvent la repousser : on la suit
            // jusqu'a ce que tout soit la -- au plus 3 s, la barre ne doit pas lutter contre la molette.
            float top = sy + g_sb_scroll - k->cy;
            float ns  = scroll_reveal(g_sb_scroll, k->ch, top, k->row_h);
            if (ns != g_sb_scroll) { g_sb_scroll = ns; g_dirty = 1; }
            if (!sbt_loading() || GetTickCount64() - g_sbt_reveal_t > 3000) g_sbt_reveal = 0;
        }
        int open = deeper ? sbt_is_open(kp) : SBT_CLOSED;
        int slow = 0, nvis = open ? sbt_visible_kids(kp, &slow) : -1;
        int has = sbt_has(kd, open, nvis);
        int kf = sbk_row(sbk_key('T', kp), sy, k->row_h, 2 + depth, has ? (open ? 1 : 0) : -1);
        if ((kf & SBK_TOGGLE) && has) { sbt_toggle(kp); settings_mark_dirty(); g_dirty = 1; }
        if (kf & SBK_OPEN) sbk_open_path(kp);
        if (vis) cnt += sbt_row(k, kd, kp, depth, sy, open, nvis, slow);
        *psy += k->row_h;
        if (open) {
            float g0 = *psy;
            cnt += emit_sbtree(k, kp, depth + 1, psy);
            // Trait de niveau, sous le chevron, le long des enfants : au-dela du palier le retrait
            // est trop court pour dire a lui seul qui contient quoi.
            if (depth >= SBT_DEEP && *psy > g0 && g0 < k->cy + k->ch && *psy > k->cy) {
                float gx = (float)(int)(sbt_icon_x(k, depth) - k->ind * 0.5f - SBT_CHEV_GAP);
                Color gc = k->th->text; gc.a = 0.18f;
                cnt += push_rect(&g_frame_arena, gx, g0, 1.0f, *psy - g0, COL(gc), 0, k->cx, k->cy, k->cw, k->ch);
            }
        }
    }
    return cnt;
}


static Shape *build_frame_ui(int w, int h, int *out_count) {
    g_dnd_rects_n = 0; g_dnd_views_n = 0;   // cibles fines du drag : re-enregistrees par CETTE frame
    ui_frame_begin();              // kit : arenes videes, survols (lien, texte) et champ modal oublies
    tooltip_begin_frame();         // infobulles : la cible se re-declare a chaque frame
    g_colbar_n = 0;               // zones des barres d'en-tete : re-enregistrees par CETTE frame

    // Animation de deplacement de colonnes : les offsets glissent vers 0. UNE avance par frame
    // (les offsets sont globaux : avancer par-panneau doublerait la vitesse en vue scindee).
    for (int i = 0; i < COL_COUNT; i++)
        if (g_colanim_off[i] != 0.0f && anim_approach(&g_colanim_off[i], 0.0f, 20.0f)) g_dirty = 1;

    // Popup du fil d'Ariane OUVERT : le contenu derriere ne doit RIEN survoler.
    // On "teleporte" la souris hors ecran pendant l'emission du contenu ; elle est restauree
    // juste avant le dessin des popups (qui, eux, doivent la voir).
    // Idem pendant un DRAG OLE : la boucle modale consomme WM_MOUSEMOVE -> g_mouse reste
    // FIGE au point de depart du drag ; au moindre defilement, les lignes qui passent sous
    // ce point fantome s'allumeraient. Seul le surlignage de cible (g_dnd_*) doit vivre.
    // Le menu d'en-tete de colonne, LUI, n'est pas modal pour le survol : on laisse tout
    // le reste de l'appli reagir pendant qu'il est ouvert (lignes qui s'allument, infobulles...).
    // On ne neutralise donc le survol que si le curseur est REELLEMENT sur le menu -- sinon la
    // ligne cachee dessous s'allumerait a travers.
    int save_mx = g_mouse_x, save_my = g_mouse_y;
    // "Aller a" aussi : modal, son clic ne doit pas etre pris au passage par le panneau dessous
    // (un en-tete de section qu'on repliait restait ouvert).
    if (g_bcpop_open || g_goto_open || g_cmd_open || g_opt_open || g_dnd_active || g_grepop_open ||
        (g_colpop_open && mouse_over_colmenu()) ||
        (g_histpop_open && mouse_over_histpop()) ||
        (g_colrm_open && mouse_over_colrm()) ||
        (g_webnew_open && webui_new_over())) { g_mouse_x = -10000; g_mouse_y = -10000; }   // menu Nouveau (version web)
    // Popup de taille d'affichage (bas-droite) : il deborde sur la colonne de la barre de
    // defilement de la liste, qui prenait le clic destine a la boule du curseur ; et pendant qu'on
    // la fait glisser, la liste dessous n'a pas a s'allumer au passage. Mais SEULS les panneaux
    // sont dessous : la souris leur est cachee le temps de leur emission, puis rendue (cf. apres
    // emit_node) -- le bloc du bas qui garde ce popup ouvert, et le popup lui-meme, doivent la voir.
    int vp_hide = 0;
    if (g_mouse_x != -10000 && (mouse_over_viewpop() || g_vslider_drag)) {
        vp_hide = 1; g_mouse_x = -10000; g_mouse_y = -10000;
    }

    // Creation d'entree demandee au clavier (Ctrl+Maj+N).
    if (g_new_request) { int d = g_new_request; g_new_request = 0; create_new_entry(d == 1); }
    // Recherche dans le contenu demandee par le menu hamburger : meme chemin que Ctrl+Maj+F.
    if (g_grep_request) { g_grep_request = 0; command_app_action(CMDA_GREP_OPEN); }
    if (g_hist_undo_req) { g_hist_undo_req = 0; undo_apply(g_hwnd); }
    // Collections : creer, supprimer, ranger, ouvrir. Rien de tout ca ne peut se faire pendant
    // l'emission -- creer une collection remue la liste que le panneau est en train de dessiner,
    // et naviguer remplace le listing sous les lignes qu'on parcourt.
    // Le menu a demande une collection NEUVE : on enchaine sur la creation. Le drapeau reste
    // pose -- c'est la creation, juste dessous, qui le lit pour savoir qu'il faut y ranger la
    // selection, et qui l'efface ensuite.
    if (g_col_new_from_sel && !g_col_create_req) g_col_create_req = 1;
    if (g_col_create_req) {
        g_col_create_req = 0;
        int id = col_create(tr(STR_COL_NEWNAME));
        if (id > 0) {
            // Rangement immediat quand la creation vient du menu ("Nouvelle collection" sur une
            // selection), puis NOMMAGE sur place avec le nom par defaut deja selectionne : on
            // tape, c'est fait. Creer d'un cote et ranger de l'autre serait deux gestes pour une
            // seule intention -- et le premier jour, le panneau s'ouvrirait sur du vide.
            if (g_col_new_from_sel) {
                const char **sel = NULL;
                int sn = collect_selected_paths(&sel);
                if (sn > 0) for (int i = 0; i < sn; i++) col_add(id, sel[i]);
                else if (g_menu_path[0])                 col_add(id, g_menu_path);
            }
            colname_begin(id);
            settings_mark_dirty();
        }
        g_col_new_from_sel = 0;
    }
    if (g_col_delete_req >= 0) {
        int id = g_col_delete_req; g_col_delete_req = -1;
        // On quitte la collection AVANT de la supprimer : rester sur l'adresse d'un rangement qui
        // n'existe plus afficherait un listing vide qu'aucun geste ne pourrait plus expliquer.
        char cp[64]; col_path_for(id, cp, sizeof(cp));
        if (strcmp(P->dir, cp) == 0) navigate_back();
        if (g_colname_id == id) g_colname_id = -1;
        col_delete(id);
        settings_mark_dirty();
    }
    // Sortir d'une collection, c'est revenir d'ou l'on vient. Mais la session peut avoir
    // DEMARRE dessus : l'historique est alors vide et "precedent" ne menerait nulle part --
    // la pastille serait un bouton mort au premier lancement. Repli sur "Ce PC", qui existe
    // toujours et d'ou l'on sait repartir, plutot que sur un dossier choisi au hasard.
    if (g_col_back_req) {
        g_col_back_req = 0;
        if (P->back_n > 0) navigate_back();
        else               navigate_to(THISPC_PATH);
    }
    if (g_col_nav_req >= 0) {
        char cp[64]; col_path_for(g_col_nav_req, cp, sizeof(cp));
        g_col_nav_req = -1;
        navigate_to(cp);
    }
    if (g_scope_rebuild) {   // le panneau dont une pastille a change (indice + 1)
        int r = g_scope_rebuild - 1; g_scope_rebuild = 0;
        if (r < MAX_TABS && g_tab_used[r]) tfilter_rebuild(&g_tabs[r]);
    }
    if (g_hist_dismiss_req) { int d = g_hist_dismiss_req - 1; g_hist_dismiss_req = 0; undo_history_dismiss(d); }
    if (g_hist_clear_req) { g_hist_clear_req = 0; undo_history_clear(); }

    // Operation demandee au clavier (Ctrl+C/X/V, Suppr, F5) : meme chemin que le menu.
    if (g_op_request >= 0) { int op = g_op_request; g_op_request = -1; menu_action(op); }

    // Boutons de la fiche de l'inspecteur (version web) : memes chemins que le clavier.
    switch (inspector_take_request()) {
        case INSP_REQ_OPEN: {   // = Entree sur l'element courant
            int n = pane_disp_count(P);
            if (P->selected < 0 || P->selected >= n) break;
            if (P->disp_active) {
                DispRow *dr = &P->disp[P->selected];
                if (dr->is_header) break;
                snprintf(g_tree_open_path, sizeof(g_tree_open_path), "%s", dr->path);
                g_tree_open_is_dir = dr->is_dir;
            } else {
                g_nav_into = pane_filt(P)[P->selected];
            }
            break;
        }
        case INSP_REQ_COPYPATH: menu_action(ACT_COPYPATH); break;
        case INSP_REQ_RENAME:   command_app_action(CMDA_RENAME); break;
        default: break;
    }

    // Copier/Deplacer vers l'AUTRE panneau (facon commander). Cible : le dernier autre
    // panneau focalise, sinon n'importe quelle autre feuille. Traite ICI (zone sure de
    // debut de frame) : la demande peut venir de la palette, donc de PLEINE emission.
    // Rangement manuel demande depuis le MENU (le clavier, lui, passe hors frame).
    if (g_order_req) { int od = g_order_req; g_order_req = 0; order_move(od); }

    if (g_rotate_req) {
        int rdir = g_rotate_req;
        g_rotate_req = 0;
        inspector_rotate(rdir);   // sans apercu d'image, l'appel ne fait rien
    }

    if (g_copyother_req) {
        int mv = (g_copyother_req == 2);
        g_copyother_req = 0;
        PaneNode *dst = other_leaf();
        int fr3 = (i18n_get_lang() == LANG_FR);
        if (!dst) {
            app_toast(fr3 ? "Aucun autre panneau" : "No other panel");
        } else {
            Pane *dp = &g_tabs[dst->tabs[dst->active]];
            if (dp->is_thispc || !dp->dir[0] || (dp->dir[0] == ':' && dp->dir[1] == ':') ||
                strcmp(P->dir, BIN_PATH) == 0) {
                app_toast(fr3 ? "L'autre panneau n'est pas un dossier" : "Other panel is not a folder");
            } else if (mv && _stricmp(dp->dir, P->dir) == 0) {
                app_toast(fr3 ? "Déjà dans ce dossier" : "Already in this folder");
            } else {
                const char **paths = NULL;
                int n2 = collect_selected_paths(&paths);
                if (n2 <= 0) {
                    app_toast(fr3 ? "Aucune sélection" : "Nothing selected");
                } else {
                    // Le bandeau est prepare ICI mais affiche a la FIN de l'operation : le
                    // promettre avant qu'elle ait lieu, alors qu'elle peut echouer ou etre
                    // annulee, serait un mensonge.
                    char nm3[260];
                    dnd_disp_name(dp->dir, nm3, sizeof(nm3));
                    FopCtx c = {0};
                    c.pane = g_active;
                    snprintf(c.dir, sizeof(c.dir), "%s", dp->dir);
                    snprintf(c.toast, sizeof(c.toast),
                             mv ? (fr3 ? "%d élément(s) déplacé(s) vers %s" : "%d item(s) moved to %s")
                                : (fr3 ? "%d élément(s) copié(s) vers %s"  : "%d item(s) copied to %s"),
                             n2, nm3);
                    // Autre panneau DANS une archive : on l'ecrit. Selection DANS une archive : on
                    // l'extrait. Sinon, la copie ordinaire.
                    if (!mtp_extract(dp->dir, paths, n2, mv) &&
                        !zipops_add(dp->dir, paths, n2, mv) && !zipops_extract(dp->dir, paths, n2, mv))
                        fileops_copy_move(paths, n2, dp->dir, mv, g_hwnd, &c);
                }
                // Les vues source/cible se rafraichissent via le watcher (dossiers visibles).
            }
        }
    }

    // Choix du menu du drag droit : execute ICI (zone sure de debut de frame) -- le clic
    // arrive en pleine emission et fileops_copy_move bloque (dialogues shell qui pompent).
    if (g_rdrop_do >= 0) {
        int a2 = g_rdrop_do;
        g_rdrop_do = -1;
        dnd_rdrop_finish(a2);
    }

    // Validite sidebar : consommer les resultats du job, puis re-planifier periodiquement.
    {
        static int s_bm_last_n = -1;
        if (g_bm_n != s_bm_last_n) {   // liste des marque-pages changee -> flags obsoletes
            s_bm_last_n = g_bm_n;
            memset(g_bm_dead, 0, sizeof(g_bm_dead));
            g_sbcheck_last = 0;        // re-verifier sans attendre la periode
        }
        if (g_sbcheck_state == 2) {
            memset(g_bm_dead, 0, sizeof(g_bm_dead));
            for (int i = 0; i < g_sbcheck_n; i++) {
                SbCheckItem *it = &g_sbcheck_items[i];
                if (it->kind == 2) { sbcheck_pane(it); continue; }
                if (!it->dead) continue;
                if (it->kind == 0) {   // recent supprime : PURGE silencieuse
                    recents_remove(it->path);
                } else {               // marque-page mort : retrouve par CHEMIN (les indices bougent)
                    int bi2 = bookmark_find(it->path);
                    if (bi2 >= 0) { g_bm_dead[bi2] = 1; g_dirty = 1; }
                }
            }
            InterlockedExchange(&g_sbcheck_state, 0);
        }
        unsigned long long nowt = GetTickCount64();
        if (g_sbcheck_state == 0 && nowt - g_sbcheck_last >= SBCHECK_PERIOD_MS) {
            g_sbcheck_last = nowt;
            g_sbcheck_n = 0;
            for (int i = 0; i < g_recents_n && g_sbcheck_n < SBCHECK_MAX; i++) {
                if (_stricmp(g_recents[i], THISPC_PATH) == 0) continue;   // jamais mort
                SbCheckItem *it = &g_sbcheck_items[g_sbcheck_n++];
                snprintf(it->path, sizeof(it->path), "%s", g_recents[i]); it->kind = 0; it->dead = 0;
            }
            for (int i = 0; i < g_bm_n && g_sbcheck_n < SBCHECK_MAX; i++) {
                if (g_bm[i].is_thispc) continue;
                SbCheckItem *it = &g_sbcheck_items[g_sbcheck_n++];
                snprintf(it->path, sizeof(it->path), "%s", g_bm[i].path); it->kind = 1; it->dead = 0;
            }
            for (int i = 0; i < MAX_TABS && g_sbcheck_n < SBCHECK_MAX; i++) {   // onglets de fond compris
                if (!g_tab_used[i] || g_tabs[i].is_thispc || !path_on_share(g_tabs[i].dir)) continue;
                SbCheckItem *it = &g_sbcheck_items[g_sbcheck_n++];
                snprintf(it->path, sizeof(it->path), "%s", g_tabs[i].dir); it->kind = 2; it->dead = 0;
                it->tab = i;
            }
            if (g_sbcheck_n > 0) { InterlockedExchange(&g_sbcheck_state, 1); pool_submit(sbcheck_work, NULL); }
        }
    }

    searchgone_kick();
    if (searchgone_apply()) g_dirty = 1;
    dragdrop_pump();   // fichiers deposes depuis un navigateur ou une messagerie, ecrits en fond
    arcclip_pump();    // elements d'archive coupes puis colles ailleurs : ils quittent l'archive

    // --- Renommage : ouverture (F2/menu), puis clic ailleurs = valider ---
    // Ouvrir remet la geometrie a zero : tant que le champ n'a pas ete dessine une fois, aucun
    // rectangle ne doit etre pris pour le sien -- surtout pas celui du renommage precedent.
    if (g_rename_start >= 0) { start_rename(g_rename_start); g_rename_start = -1; g_rnfld_w = 0; ef_reset(&g_rename_ef); }
    if (g_rename_start_path[0]) { start_rename_path(g_rename_start_path); g_rename_start_path[0] = 0; g_rnfld_w = 0; ef_reset(&g_rename_ef); }
    // Renommage de plusieurs elements : ses lignes naissent avec lui (F2, palette ou menu -- ce
    // dernier l'ouvre sans passer par ici) et meurent avec lui.
    if (g_rename_active && g_rename_batch && g_mr_n == 0) mr_open();
    if (!g_rename_active) { if (g_mr_n > 0) mr_free(); g_rename_batch = 0; }
    if (g_rename_active && (g_click || g_rclick || g_dblclick)) {
        // Un clic DANS le champ edite le texte -- poser le curseur, choisir un mot, commencer un
        // glissement -- au lieu de valider. Le test manquait : le code validait sur n'importe quel
        // clic, y compris dans le champ, ce qui rendait le renommage inaccessible a la souris.
        int in_field = g_rnfld_w > 0 &&
                       (float)g_mouse_x >= g_rnfld_x && (float)g_mouse_x < g_rnfld_x + g_rnfld_w &&
                       (float)g_mouse_y >= g_rnfld_y && (float)g_mouse_y < g_rnfld_y + g_rnfld_h;
        // Pendant une CREATION, un clic sur l'EN-TETE de colonnes ne quitte PAS le mode (on peut
        // trier/redimensionner sans annuler le fichier en cours) ; tout autre clic valide.
        int on_header = g_rename_creating &&
                        g_mouse_y >= g_colhead_y_active && g_mouse_y < g_colhead_y_active + ROW_H;
        // Plusieurs elements : CHAQUE champ se clique ; les autres curseurs suivent.
        int mr_hit = (g_rename_batch && g_mr_n > 0) ? mr_hit_at((float)g_mouse_x, (float)g_mouse_y) : -1;
        if (mr_hit >= 0 && !g_rclick) {
            mr_mouse_down(mr_hit, g_dblclick);
            g_click = g_dblclick = 0;
            SetCapture(g_hwnd);
            g_dirty = 1;
        } else if (in_field && !g_rclick && !(g_rename_batch && g_mr_n > 0)) {
            float relx = (float)g_mouse_x - g_rnfld_tx;
            rnfld_pull();
            if (g_dblclick) ef_click_word(&g_rename_ef, &g_font, g_rename_buf, relx);
            else            ef_click(&g_rename_ef, &g_font, g_rename_buf, relx);
            rnfld_push();
            g_click = g_dblclick = 0;   // consomme : ni selection de ligne, ni validation
            SetCapture(g_hwnd);         // le relachement doit revenir meme hors du champ
            g_dirty = 1;
        } else if (!on_header) {
            g_rename_commit = 1;                   // un clic hors du champ (et hors en-tete) valide
            g_click = g_rclick = g_dblclick = 0;   // et ne fait rien d'autre
        }
    }
    if (g_rename_commit) { g_rename_commit = 0; commit_rename(); }
    if (g_rename_cancel) { g_rename_cancel = 0; g_rename_active = 0; g_rename_creating = 0; g_rename_batch = 0; }

    // Popup "retirer ce marque-page ?" : MODAL. Tout clic le ferme ; "Oui" supprime,
    // "Annuler"/ailleurs annule. On consomme le clic (la liste/sidebar ne reagit pas derriere).
    if (g_bm_confirm) {
        if (g_bm_confirm_idx < 0 || g_bm_confirm_idx >= g_bm_n) { g_bm_confirm = 0; g_bm_confirm_idx = -1; focus_set(0); }
        else if (g_click || g_dblclick) {
            float px, py, pw, ph, ox, oy, ow, oh, ax, ay, aw, ah;
            bm_confirm_geom(w, h, &px, &py, &pw, &ph, &ox, &oy, &ow, &oh, &ax, &ay, &aw, &ah);
            int inOui = g_mouse_x >= ox && g_mouse_x < ox + ow && g_mouse_y >= oy && g_mouse_y < oy + oh;
            if (inOui) { bookmark_remove(g_bm_confirm_idx); settings_mark_dirty(); }
            g_bm_confirm = 0; g_bm_confirm_idx = -1; focus_set(0);
            g_click = 0; g_dblclick = 0;
        }
    }

    // Menu contextuel ouvert : un clic gauche est traite AVANT la liste (le menu est
    // au-dessus). Un clic sur un item l'execute ; un clic ailleurs ferme. Dans tous
    // les cas on consomme le clic pour que la liste ne selectionne rien derriere.
    // (Un clic sur SA barre de defilement est laisse au dessin du menu, qui la fait glisser.)
    // Croix du champ de recherche : efface la recherche si texte, sinon ferme le menu. Elle
    // s'arme a l'appui (qu'elle consomme) et n'agit qu'au relachement dessus.
    if (g_menu_open && button_press_release(0x4D454E58u /* "MENX" */, menu_x_hit())) {
        if (g_menu_search[0]) { g_menu_search[0] = 0; menu_search_changed(); }
        else { g_menu_open = 0; shellmenu_free(); }
    }
    if (g_menu_open && (g_click || g_dblclick) &&   // g_dblclick : le 2e clic d'un double-clic compte comme un clic normal
        !scroll_bar_at(&g_menu_sv, &SCROLL_CARD, (float)g_mouse_x, (float)g_mouse_y)) {
        int it = menu_hit(h);
        int sb = (it < 0) ? menu_strip_hit() : -1;   // bouton de la barre d'icones
        // Sur un item -> activer. Sinon : on ferme SEULEMENT si le clic est hors du menu ;
        // un clic dans le menu hors-item (champ de recherche, marges) ne ferme pas.
        int close = (it >= 0) ? menu_activate(it, w)
                  : (sb >= 0) ? menu_strip_activate(sb)
                  : !mouse_over_menu() && !mouse_over_hampop() && !g_bcpop_open && !g_goto_open;
        if (close) {
            g_menu_open = 0;
            shellmenu_free();   // libere l'IContextMenu du menu du fond qui se ferme
            // NB : on ne libere PAS le handler "Nouveau" (g_nm_cm) : il reste vivant pour la
            // session (cache de la liste + de ses icones, et invocation de "Raccourci").
        }
        g_click = 0;
        g_dblclick = 0;   // evite une navigation derriere le menu
    }
    // Un clic droit ferme le menu courant (il sera rouvert s'il tombe sur une ligne).
    if (g_rclick) g_menu_open = 0;

    // Popup "filtre par type" : ferme si son onglet a disparu.
    if (g_tfpop_open && (g_tfpop_pane < 0 || !g_tab_used[g_tfpop_pane])) g_tfpop_open = 0;
    // Rect du popup calcule TOT (avant la construction des panneaux) pour que ceux-ci
    // sachent neutraliser leur survol quand la souris est dessus.
    if (g_tfpop_open) {
        int vN; float a, b, c2, d2; tfpop_geom(w, h, &vN, &a, &b, &c2, &d2);
        g_tfpop_rx = a; g_tfpop_ry = b; g_tfpop_rw = c2; g_tfpop_rh = d2;
    }

    // Croix du popup "filtre par type" : armee a l'appui (qu'elle consomme), elle ne ferme
    // qu'au relachement dessus.
    if (g_tfpop_open) {
        int visN; float px, py, pw, ph;
        tfpop_geom(w, h, &visN, &px, &py, &pw, &ph);
        TfHdr g = tfpop_hdr(px, py, pw);                            // meme geometrie que le rendu
        float s1 = g_dpi_scale;
        int on_x = g_mouse_y >= g.btn_y - 3.0f * s1 && g_mouse_y < g.btn_y + g.bsz + 3.0f * s1 &&
                   g_mouse_x >= g.closex - 2.0f * s1 && g_mouse_x < g.closex + g.closew + 2.0f * s1;
        if (button_press_release(0x54465058u /* "TFPX" */, on_x)) g_tfpop_open = 0;
    }

    // Popup "filtre par type" ouvert : clic traite AVANT la liste (popup au-dessus).
    // Clic DANS le popup -> on agit sur le widget (et le popup RESTE ouvert) ; clic DEHORS ->
    // on ferme. Dans tous les cas le clic est consomme.
    // On traite AUSSI g_dblclick : sur un double-clic, le 2e clic arrive en WM_LBUTTONDBLCLK
    // (g_dblclick, pas g_click) ; sans ca, cocher/decocher vite ignorait le 2e clic.
    // (Un clic sur SA barre de defilement est laisse au dessin du popup, qui la fait glisser.)
    if (g_tfpop_open && (g_click || g_dblclick) &&
        !scroll_bar_at(&g_tfpop_sv, &SCROLL_CARD, (float)g_mouse_x, (float)g_mouse_y)) {
        int visN; float px, py, pw, ph;
        tfpop_geom(w, h, &visN, &px, &py, &pw, &ph);
        int inside = g_mouse_x >= px && g_mouse_x < px + pw && g_mouse_y >= py && g_mouse_y < py + ph;
        if (!inside) {
            g_tfpop_open = 0;
        } else {
            Pane *tp = &g_tabs[g_tfpop_pane];
            TfHdr g = tfpop_hdr(px, py, pw);                        // meme geometrie que le rendu
            float bsz = g.bsz, desx = g.desx, selx = g.selx;        // (la croix est traitee plus haut)
            float btn_y  = g.btn_y, s1 = g_dpi_scale;
            int on_hdr   = g_mouse_y >= btn_y - 3.0f * s1 && g_mouse_y < btn_y + bsz + 3.0f * s1;
            if (on_hdr && g_mouse_x >= selx && g_mouse_x < selx + bsz) {
                if (tp->tfilter_shown_n < g_tfpop_n) {             // actif seulement si pas deja tout coche
                    for (int k = 0; k < g_tfpop_n; k++)            // tout cocher (afficher tous)
                        type_label_set_shown(tp, g_tfpop[k].label, 1);
                    tfilter_rebuild(tp);
                }
            } else if (on_hdr && g_mouse_x >= desx && g_mouse_x < desx + bsz) {
                if (tp->tfilter_shown_n > 0)                       // actif seulement si qqch est coche
                    { tfilter_reset(tp); tfilter_rebuild(tp); }    // tout decocher (= aucun filtre)
            } else if (g_mouse_x >= g.fld_x && g_mouse_x < g.fld_r &&
                       g_mouse_y >= py + TFPOP_PAD && g_mouse_y < py + TFPOP_PAD + TFPOP_HDR_H) {
                // Clic dans le champ : placer le curseur ; double-clic : selectionner le mot.
                float tx = g.tx;                                    // origine du texte (apres la loupe)
                if (g_dblclick) ef_click_word(&g_tfpop_ef, &g_font, g_tfpop_search, (float)g_mouse_x - tx);
                else            ef_click     (&g_tfpop_ef, &g_font, g_tfpop_search, (float)g_mouse_x - tx);
            } else {
                float listtop = py + TFPOP_PAD + TFPOP_HDR_H;
                if (g_mouse_y >= listtop && g_mouse_y < py + ph - TFPOP_PAD) {
                    int row = (int)((g_mouse_y - listtop + g_tfpop_scroll) / TFPOP_ROW_H);
                    int vis[TFPOP_MAX];
                    int vn = tfpop_visible(vis, TFPOP_MAX);
                    if (row >= 0 && row < vn) {
                        const char *lbl = g_tfpop[vis[row]].label;
                        type_label_set_shown(tp, lbl, !type_label_shown(tp, lbl));   // bascule
                        tfilter_rebuild(tp);
                    }
                }
            }
        }
        g_click = 0;
        g_dblclick = 0;
    }
    if (g_rclick && g_tfpop_open) g_tfpop_open = 0;

    const Theme *th = theme();   // couleurs de la frame
    if (g_web_ui) title_font_sync();   // police des titres (fiche de l'inspecteur) : creee a la demande

    UiContext ui;
    ui_begin(&ui, &g_frame_arena, 0, 0, (float)w, (float)h);   // plus de barre d'onglets globale
    ui.root->axis = UI_AXIS_X;
    ui.root->pad  = 10;
    ui.root->gap  = 10;

    // --- Barre laterale : sous la barre d'onglets, descend JUSQU'EN BAS (plus de barre du bas
    // separee ; le cluster compteurs/affichage est un encadre flottant dans le coin bas-droite). ---
    // Largeur 0 si MASQUEE -> aucun fond (pas de box_color, donc alpha 0 = non dessine) et le
    // clip 0 fait disparaitre tout son texte/icones (shape_clip_clamp les jette) ; le contenu
    // prend toute la largeur. La bascule est le bouton de droite de la bande titre.
    // Largeur ANIMEE : glisse vers 180 (ouverte) ou 0 (fermee). Tant que ca bouge -> g_dirty=1
    // (la boucle re-rend la frame suivante) ; animations OFF -> saut instantane.
    if (anim_approach(&g_sidebar_w_anim, g_sidebar_shown ? g_sidebar_w : 0.0f, 26.0f)) g_dirty = 1;
    float sbw = g_sidebar_w_anim * g_dpi_scale;
    float sb_top = top_band_h() + (g_web_ui ? LEAF_HEAD_H + WEB_CARD_TOP - 6.0f * g_dpi_scale : PANE_TB_H);   // sous la TETE
    Box *sidebar = ui_push(&ui, sbw, (float)h - 10 - sb_top);
    if (sbw > 0.5f) { box_color(sidebar, th->sidebar); sidebar->radius = 0; }   // dessine tant qu'il reste de la largeur (anim)
    ui_pop(&ui);
    sidebar->x       = 0;
    sidebar->w       = sbw;               // COLLEE A GAUCHE (0 si masquee)
    sidebar->y       = sb_top;            // sous la tete des panneaux (onglets + barre d'outils)
    sidebar->clip_x  = 0;
    sidebar->clip_w  = sidebar->w;
    sidebar->clip_y  = sidebar->y;        // le clip suit (sinon le bas du fond sidebar est coupe)
    sidebar->clip_h  = sidebar->h;

    // --- Zone de contenu : COLLEE a la sidebar (plus de gap). La barre d'onglets du panneau
    // demarre AU-DESSUS de la sidebar (content_y = sidebar->y - LEAF_TAB_H). ---
    float content_x = sidebar->x + sidebar->w;        // colle (gap 0)
    // Version web : les panneaux commencent SOUS la barre d'application, leurs onglets compris.
    float content_y = top_band_h() - (g_web_ui ? 0.0f : LEAF_TAB_H);   // tete au-dessus de la barre laterale
    float content_w = (float)w - content_x;            // COLLEE A DROITE (bord droit au ras de la fenetre)
    // La zone de contenu descend jusqu'au bord bas (plus de bande sous les panneaux) ; le pied du
    // cluster est reserve a l'interieur via PANE_FOOTER.
    float content_h = (float)h - 10.0f - content_y;   // (version web : sous la barre d'application)
    g_content_left  = content_x;                       // pour autoriser le flare gauche du 1er onglet
    g_content_top   = content_y;

    // L'INSPECTOR (s'il est ouvert) reserve sa tranche a droite ou en bas ; les panneaux
    // recoivent le reste. (Son contenu est dessine plus bas, apres les pane_emit.)
    if (inspector_is_open())
        inspector_split(&content_x, &content_y, &content_w, &content_h, LEAF_HEAD_H);   // sous la tete
    g_content_right = content_x + content_w;   // apres le split : les panneaux s'arretent la
    g_panes_bottom  = content_y + content_h;

    layout_node(&ui, th, g_root, content_x, content_y, content_w, content_h, w, h);

    ui_end(&ui);

    // 1) Les rectangles de l'UI. A partir d'ici, l'arene de frame ne recoit plus que des Shape :
    // le flux en tient le compte (cf. frame_count_at).
    shape_stream_begin(&g_frame_stream, &g_frame_arena);
    int count = 0;
    Shape *shapes = ui_emit_shapes(&ui, &g_frame_arena, &count);

    // Ligne de separation VERTICALE sidebar | contenu : demarre SOUS la barre
    // d'onglets (la barre garde sa propre ligne horizontale) et court jusqu'en bas.
    if (sidebar->w > 1.0f) {
        Color vsep = th->text_faint; vsep.a = 0.30f;
        count += push_rect(&g_frame_arena, sidebar->x + sidebar->w - 1.0f, sidebar->y, 1.0f,
                           (float)h - sidebar->y, COL(vsep), 0, 0, 0, (float)w, (float)h);
    }

    // Surlignage de la CIBLE du drag-and-drop : anneau accent autour du panneau vise, ou
    // anneau serre autour de la cible FINE (ligne, cellule, element de sidebar, onglet...).
    if (g_dnd_active && g_dnd_target[0]) {
        const Theme *tdd = theme();
        int   fine = (g_dnd_kind >= 0);
        float in2 = fine ? 1.0f : 2.0f;
        float rr2 = fine ? (g_dnd_rh < 34.0f ? 5.0f : 7.0f) : 6.0f;
        float tt2 = fine ? 1.8f : 2.0f;
        // Spring en attente sur CETTE cible : voile accent qui se remplit + trait qui
        // S'EPAISSIT (le voile est invisible sur une ligne deja selectionnee -- accent sur
        // accent -- l'epaississement de l'anneau, en bordure, reste lisible partout ; le
        // signal PRINCIPAL est la barre de progression du badge, sur fond blanc garanti).
        if (g_spring_frac > 0.08f && _stricmp(g_spring_cand, g_dnd_target) == 0) {
            Color sf = tdd->accent; sf.a = 0.05f + 0.22f * g_spring_frac;
            count += push_rect(&g_frame_arena, g_dnd_rx + in2, g_dnd_ry + in2,
                               g_dnd_rw - 2.0f * in2, g_dnd_rh - 2.0f * in2, COL(sf), rr2,
                               g_dnd_rx, g_dnd_ry, g_dnd_rw, g_dnd_rh);
            tt2 += 1.6f * g_spring_frac;
        }
        count += push_ring4(&g_frame_arena, g_dnd_rx + in2, g_dnd_ry + in2,
                            g_dnd_rw - 2.0f * in2, g_dnd_rh - 2.0f * in2,
                            tdd->accent.r, tdd->accent.g, tdd->accent.b, 0.9f,
                            rr2, rr2, rr2, rr2, tt2,
                            g_dnd_rx - 4.0f, g_dnd_ry - 4.0f, g_dnd_rw + 8.0f, g_dnd_rh + 8.0f);
    }

    // 2) Sidebar : theme + langue + raccourcis (Places / Lecteurs). Pas de titre/logo ici :
    // l'identite (icone comete + "File Comet") est deja dans la barre de titre de la fenetre.
    float scx = sidebar->clip_x, scy = sidebar->clip_y, scw = sidebar->clip_w, sch = sidebar->clip_h;
    g_sb_x = sidebar->x; g_sb_y = sidebar->y; g_sb_w = sidebar->w; g_sb_h = sidebar->h;
    float sb_sy_end = sidebar->y;   // bas du contenu de la barre laterale (rempli plus bas)
    // Barre de defilement : glisser et clic sur la piste AVANT les elements, qui ne doivent pas
    // recevoir un clic pose sur elle. La hauteur du contenu est celle de la pose precedente --
    // elle n'est connue qu'une fois tout pose, plus bas, ou l'on rebornera.
    scroll_layout(&g_sb_sv, &SCROLL_CARD, &g_sb_scroll, sidebar->x, sidebar->y, sidebar->w, sidebar->h,
                  g_sb_content_h);
    scroll_input(&g_sb_sv, &SCROLL_CARD);
    // (La ligne "Theme : X (Ctrl+T)" a ete RETIREE : le theme se regle dans Options, Ctrl+,.)

    // (Ligne "Langue : X" RETIREE pour l'instant -- le changement de langue passera par la
    //  palette / les Options plus tard. Evite le mini-popup parasite de selection de langue.)

    {
        int sb_nav_before = g_nav_path[0] || g_sb_other_path[0];   // une navigation lancee par la barre ?
        g_sbk_buf ^= 1; g_sbk_n[g_sbk_buf] = 0; g_sbk_fy = -1.0f;   // inscription des lignes (clavier)
        if (!g_sidebar_shown) g_sb_kbd = 0;                         // barre masquee : plus de clavier
        int np; const Place *pl = places_list(&np);
        // Emplacement courant : on grise l'entree dont le chemin est le PREFIXE LE PLUS LONG de
        // P->dir (une seule, la plus precise) -> le gris reste tant qu'on est DANS ce lieu (ex: C:).
        int cur_idx = -1; size_t cur_len = 0;
        for (int i = 0; i < np; i++) {
            const Place *e = &pl[i];
            if (e->is_header || !e->path[0]) continue;
            size_t lp = strlen(e->path);
            while (lp > 0 && e->path[lp - 1] == '\\') lp--;   // ignore le backslash final
            if (lp == 0) continue;
            if (_strnicmp(P->dir, e->path, lp) != 0) continue;
            char c = P->dir[lp];
            if (c != 0 && c != '\\') continue;                // doit finir la, ou continuer par un separateur
            if (lp > cur_len) { cur_len = lp; cur_idx = i; }
        }
        // Arbre des lecteurs : adopter les listes arrivees, puis suivre le dossier courant (son
        // chemin se deplie, ce que la navigation avait ouvert ailleurs se replie).
        sbt_pump();
        const char *sb_root = NULL;
        int sb_drives_shown = 0;
        {
            int hdr2 = -1, first = 1;
            for (int i = 0; i < np; i++) {
                const Place *e = &pl[i];
                if (e->is_header) { hdr2 = e->section; continue; }
                if (!e->is_drive) continue;
                if (first) {
                    first = 0;
                    sb_drives_shown = !g_thispc_collapsed && !(hdr2 >= 0 && hdr2 < 8 && g_sb_collapsed[hdr2]);
                }
                if (!sb_root && sbt_path_under(P->dir, e->path)) sb_root = e->path;
            }
        }
        // Un EMPLACEMENT (Documents, Bureau...) represente deja ce dossier : c'est lui qu'on
        // marque, et l'arbre ne bouge pas. Sinon un clic sur "Documents" deroulait tout depuis
        // "Ce PC" jusqu'a C:\Users\...\Documents, et la barre partait avec.
        if (sb_root && !(cur_idx >= 0 && pl[cur_idx].is_drive)) sb_root = NULL;
        // Suivi coupe (defaut) : rien ne s'ouvre seul, et ce qu'il avait ouvert se replie.
        if (sbt_follow(g_sb_follow ? sb_root : NULL, P->dir) && g_sb_follow) {
            // Venu d'un clic dans la barre : on la regardait, elle ne defile pas sous les yeux.
            ULONGLONG now = GetTickCount64();
            int quiet = g_sb_nav_quiet && now - g_sb_nav_quiet < 3000;
            g_sb_nav_quiet = 0;
            if (!quiet) { g_sbt_reveal = 1; g_sbt_reveal_t = now; }
        }
        // Le dossier courant a sa ligne dans l'arbre : c'est elle qu'on marque, pas l'emplacement
        // qui le contient -- deux lignes grises pour un seul endroit.
        if (sb_drives_shown && sbt_reveals(sb_root, P->dir)) cur_idx = -1;
        else g_sbt_reveal = 0;   // ligne invisible (branche repliee, section fermee) : rien a amener
        // Les lignes s'arretent AVANT la gouttiere de la barre de defilement quand elle est la,
        // comme dans les autres listes : posee par-dessus, elle captait les clics de la
        // corbeille des marque-pages et des chevrons de section (choix user). Le survol
        // s'arrete au meme bord (sb_r).
        float sb_gut = g_sb_sv.has_bar ? scroll_gutter(&SCROLL_CARD) : 0.0f;
        float sx = sidebar->x + 8.0f * g_dpi_scale;
        float sw = sidebar->w - 16.0f * g_dpi_scale - sb_gut;
        float sb_r = sidebar->x + sidebar->w - sb_gut;
        // Origine du contenu, DECALEE du defilement. Tout le bloc ci-dessous fait avancer `sy` ;
        // en decalant ici, dessin ET hit-tests suivent sans qu'aucun site n'ait a le savoir.
        float sy = sidebar->y + 14.0f * g_dpi_scale - g_sb_scroll;
        // Pas des ELEMENTS. Les en-tetes de section voisins utilisent deja `line_height + 4` ;
        // les elements, eux, avancaient d'un 24 px fixe. Les deux coincidaient par accident a
        // 96 ppp avec la police par defaut -- au-dela, les en-tetes s'ecartaient pendant que les
        // elements restaient colles, jusqu'au chevauchement. Meme derivation pour les deux.
        // Hauteur d'une ligne. Le +4 d'origine collait au texte : nos lignes etaient nettement
        // plus basses que celles du volet de navigation de l'Explorateur, et une cible etroite
        // se rate. On elargit la marge, qui reste derivee de la police -- donc juste a tout DPI.
        float row_h = g_font.line_height + 12.0f * g_dpi_scale;
        float ic = (float)icons_size();
        float sb_indent = 32.0f;   // decalage des ELEMENTS sous leur menu (icone a ~46px du bord)
        Color white_t = { 1.0f, 1.0f, 1.0f, 1.0f };
        // Survol d'un element de sidebar (menus ET sous-menus) = MEME look qu'une ligne fichier
        // SELECTIONNEE : fond ACCENT plein + texte/icones monochromes BLANCS (white_t,
        // applique par site selon l'etat de survol). Les icones en couleur restent colorees.
        Color sb_fill = th->accent;
        Color sb_edge = th->accent;
        // VERSION WEB : lignes plus hautes, survol DISCRET (un voile, le texte garde sa couleur)
        // au lieu du bleu plein -- la selection, elle, reste la teinte d'accent douce.
        if (g_web_ui) {
            row_h = g_font.line_height + 20.0f * g_dpi_scale;
            Color hv = { th->sidebar.r + (th->text.r - th->sidebar.r) * 0.07f,
                         th->sidebar.g + (th->text.g - th->sidebar.g) * 0.07f,
                         th->sidebar.b + (th->text.b - th->sidebar.b) * 0.07f, 1.0f };
            sb_fill = hv; sb_edge = hv; white_t = th->text;
        }
        SbtCtx sbk = { th, sx, sw, sb_r, sx + 6.0f + sb_indent, 16.0f * g_dpi_scale, row_h, ic,
                       scx, scy, scw, sch, sb_fill, sb_edge, white_t };

        // === Section "Recents" : dossiers recemment ouverts, tout en HAUT (au-dessus des
        // marque-pages). Repliable via g_recents_collapsed. Masquable, et bornee a
        // g_recents_shown entrees (Options). ===
        int recents_vis = g_recents_n < g_recents_shown ? g_recents_n : g_recents_shown;
        if (g_recents_show && recents_vis > 0) {
            float rhrh = g_font.line_height + 4.0f;
            int rchov = g_mouse_x >= sidebar->x && g_mouse_x < sb_r &&
                        g_mouse_y >= sy && g_mouse_y < sy + rhrh &&
                        !fc_hover_blocked();
            if (rchov) g_hover_link = 1;   // toute la barre est cliquable : curseur main
            int rckf = sbk_row(sbk_key('H', "recents"), sy, rhrh, 0, g_recents_collapsed ? 0 : 1);
            if (rchov) {
                float t = 1.0f, rr = 6.0f;
                count += push_rect(&g_frame_arena, sx, sy, sw, rhrh, COL(sb_edge), rr, scx, scy, scw, sch);
                count += push_rect(&g_frame_arena, sx + t, sy + t, sw - 2.0f * t, rhrh - 2.0f * t, COL(sb_fill), rr - t, scx, scy, scw, sch);
            }
            Color rchc = rchov ? white_t : th->text_faint;
            count += font_emit_icon_sized(&g_frame_arena, &g_font, ICON_CLOCK,
                        sx + 6, sy, ic, rhrh, ic, COL(rchc), scx, scy, scw, sch);
            font_emit_text(&g_small_arena, &g_menu_font, tr(STR_SIDEBAR_RECENTS), sx + 6 + ic + 6,
                           sy + (rhrh - g_menu_font.line_height) * 0.5f, COL(rchc), scx, scy, scw, sch);
            count += font_emit_icon_sized(&g_frame_arena, &g_font,
                        g_recents_collapsed ? ICON_CHEVRON_RIGHT : ICON_CHEVRON_DOWN,
                        sx + sw - 22.0f * g_dpi_scale, sy, 18.0f * g_dpi_scale, rhrh, 11.0f * g_dpi_scale, COL(rchc), scx, scy, scw, sch);
            if ((rchov && (g_click || g_dblclick)) || (rckf & (SBK_OPEN | SBK_TOGGLE)))
                g_recents_collapsed = !g_recents_collapsed;
            sy += rhrh;
            if (!g_recents_collapsed) {
                for (int ri = 0; ri < recents_vis; ri++) {
                    const char *p = g_recents[ri];
                    int rtp = (_stricmp(p, THISPC_PATH) == 0);          // recent "Ce PC" : glyphe dedie
                    char klb[80];
                    const char *label = recent_label(ri, klb, sizeof(klb));
                    int rhov = g_mouse_x >= sidebar->x && g_mouse_x < sb_r &&
                               g_mouse_y >= sy && g_mouse_y < sy + row_h &&
                               !fc_hover_blocked();
                    if (rhov) g_hover_link = 1;   // toute la barre est cliquable : curseur main
                    if (rhov) {
                        float t = 1.0f, rr = 6.0f;
                        count += push_rect(&g_frame_arena, sx, sy, sw, row_h, COL(sb_edge), rr, scx, scy, scw, sch);
                        count += push_rect(&g_frame_arena, sx + t, sy + t, sw - 2.0f * t, row_h - 2.0f * t, COL(sb_fill), rr - t, scx, scy, scw, sch);
                    }
                    float rtx = sx + 6 + sb_indent, riy = sy + (row_h - ic) * 0.5f;   // INDENTES sous leur menu
                    if (rtp) {   // icone shell NATIVE de "Ce PC" (celle de l'Explorateur)
                        float tu0, tv0, tu1, tv1; icons_get_thispc(&tu0, &tv0, &tu1, &tv1);
                        if (tu1 > tu0) count += push_icon(&g_frame_arena, rtx, riy, ic, tu0, tv0, tu1, tv1, scx, scy, scw, sch);
                    } else {
                        float u0, v0, u1, v1; icons_get_path_lazy(p, 1, &u0, &v0, &u1, &v1);   // jamais d'I/O a chaque image
                        count += push_icon(&g_frame_arena, rtx, riy, ic, u0, v0, u1, v1, scx, scy, scw, sch);
                    }
                    float rly = sy + (row_h - g_menu_font.line_height) * 0.5f;
                    char rlb[256];
                    // Recent homonyme d'un autre : "output · disney", comme les onglets. Si tout ne
                    // tient pas, c'est le NOM qui se raccourcit : la precision est ce qui distingue.
                    char rhint[80], rhpart[96];
                    float rhw = 0.0f, rlx = rtx + ic + 6;
                    if (recent_hint(ri, rhint, sizeof(rhint))) {
                        snprintf(rhpart, sizeof(rhpart), " \xC2\xB7 %s", rhint);
                        rhw = font_text_width(&g_menu_font, rhpart);
                        float rmax = sx + sw - rlx;
                        if (rhw > rmax * 0.6f) rhw = rmax * 0.6f;
                    }
                    sb_label(rlb, sizeof(rlb), label, rlx, sx + sw - rhw, SB_RES_NONE);
                    font_emit_text(&g_small_arena, &g_menu_font, rlb, rlx, rly,
                                   COL(rhov ? white_t : th->text), scx, scy, scw, sch);
                    if (rhw > 0.0f) {
                        Color hc = rhov ? white_t : th->text_faint;
                        if (rhov) hc.a *= 0.75f;
                        font_emit_text(&g_small_arena, &g_menu_font, rhpart,
                                       rlx + font_text_width(&g_menu_font, rlb), rly, COL(hc), scx, scy, scw, sch);
                    }
                    if (rhov && !rtp && tooltip_hover(p, sx + sw + 8.0f, sy, TT_BELOW))
                        tooltip_row("", p);   // un recent : son chemin complet, que la ligne abrege
                    if (!rtp) dnd_reg_rect(sx, sy, sw, row_h, 1, p);   // recent = cible du drag
                    if ((rhov && g_click) || (sbk_row(sbk_key('R', p), sy, row_h, 1, -1) & SBK_OPEN))
                        snprintf(g_nav_path, sizeof(g_nav_path), "%s", p);
                    sy += row_h;
                }
            }
        }

        // === Section "Marque-pages" : section a part ENTIERE, tout en HAUT (au-dessus
        // d'"Emplacements"). Repliable via g_bm_collapsed. ===
        {
            float bhrh = g_font.line_height + 4.0f;
            int bmhov = g_mouse_x >= sidebar->x && g_mouse_x < sb_r &&
                        g_mouse_y >= sy && g_mouse_y < sy + bhrh &&
                        !fc_hover_blocked();
            if (bmhov) g_hover_link = 1;   // toute la barre est cliquable : curseur main
            int bmkf = sbk_row(sbk_key('H', "bookmarks"), sy, bhrh, 0, g_bm_collapsed ? 0 : 1);
            if (bmhov) {
                float t = 1.0f, rr = 6.0f;
                count += push_rect(&g_frame_arena, sx, sy, sw, bhrh, COL(sb_edge), rr, scx, scy, scw, sch);
                count += push_rect(&g_frame_arena, sx + t, sy + t, sw - 2.0f * t, bhrh - 2.0f * t, COL(sb_fill), rr - t, scx, scy, scw, sch);
            }
            // Icone = le RUBAN maison (plus l'etoile). GRISE tant qu'aucun marque-page n'existe,
            // couleur normale des qu'il y en a au moins un (idem texte + chevron).
            Color bmhc = bmhov ? white_t : th->text_faint;
            if (!bmhov && g_bm_n == 0) bmhc.a = 0.45f;   // 0 marque-page -> grise
            count += draw_bookmark_ribbon(sx + 6 + ic * 0.5f, sy + bhrh * 0.5f, 0, bmhc,
                                          bmhov ? sb_fill : th->sidebar, scx, scy, scw, sch);
            font_emit_text(&g_small_arena, &g_menu_font, tr(STR_SIDEBAR_BOOKMARKS), sx + 6 + ic + 6,
                           sy + (bhrh - g_menu_font.line_height) * 0.5f, COL(bmhc), scx, scy, scw, sch);
            count += font_emit_icon_sized(&g_frame_arena, &g_font,
                        g_bm_collapsed ? ICON_CHEVRON_RIGHT : ICON_CHEVRON_DOWN,
                        sx + sw - 22.0f * g_dpi_scale, sy, 18.0f * g_dpi_scale, bhrh, 11.0f * g_dpi_scale, COL(bmhc), scx, scy, scw, sch);
            if ((bmhov && (g_click || g_dblclick)) || (bmkf & (SBK_OPEN | SBK_TOGGLE)))
                g_bm_collapsed = !g_bm_collapsed;
            sy += bhrh;
            if (!g_bm_collapsed) {
                for (int bi = 0; bi < g_bm_n; bi++) {
                    Bookmark *b = &g_bm[bi];
                    int rhov = g_mouse_x >= sidebar->x && g_mouse_x < sb_r &&
                               g_mouse_y >= sy && g_mouse_y < sy + row_h &&
                               !fc_hover_blocked();
                    if (rhov) g_hover_link = 1;   // toute la barre est cliquable : curseur main
                    float trx = sx + sw - 22.0f * g_dpi_scale;
                    int on_trash = rhov && g_mouse_x >= trx && g_mouse_x < trx + 18.0f * g_dpi_scale;
                    if (rhov) {
                        float t = 1.0f, rr = 6.0f;
                        count += push_rect(&g_frame_arena, sx, sy, sw, row_h, COL(sb_edge), rr, scx, scy, scw, sch);
                        count += push_rect(&g_frame_arena, sx + t, sy + t, sw - 2.0f * t, row_h - 2.0f * t, COL(sb_fill), rr - t, scx, scy, scw, sch);
                    }
                    float btx = sx + 6 + sb_indent, biy = sy + (row_h - ic) * 0.5f;   // marque-pages INDENTES sous leur menu
                    if (b->is_thispc) {   // icone shell NATIVE de "Ce PC"
                        float tu0, tv0, tu1, tv1; icons_get_thispc(&tu0, &tv0, &tu1, &tv1);
                        if (tu1 > tu0) count += push_icon(&g_frame_arena, btx, sy + (row_h - ic) * 0.5f, ic, tu0, tv0, tu1, tv1, scx, scy, scw, sch);
                    }
                    else
                        count += push_icon(&g_frame_arena, btx, biy, ic, b->u0, b->v0, b->u1, b->v1, scx, scy, scw, sch);
                    float bly = sy + (row_h - g_menu_font.line_height) * 0.5f;
                    Color blc = rhov ? white_t : th->text;
                    if (g_bm_dead[bi]) blc.a *= 0.42f;   // introuvable : grise
                    char blb[256];
                    font_emit_text(&g_small_arena, &g_menu_font,
                                   sb_label(blb, sizeof(blb), b->label, btx + ic + 6, sx + sw, SB_RES_WIDGET),
                                   btx + ic + 6, bly, COL(blc), scx, scy, scw, sch);
                    if (rhov)   // poubelle visible au survol de la ligne
                        count += sb_trash(th, trx, sy, row_h, on_trash, white_t, scx, scy, scw, sch);
                    if (rhov && !b->is_thispc && !on_trash &&
                        tooltip_hover(b->path, sx + sw + 8.0f, sy, TT_BELOW)) {
                        tooltip_row("", b->path);
                        if (g_bm_dead[bi]) tooltip_warn(tr(STR_TIP_NOTFOUND));
                    }
                    if (!b->is_thispc && !g_bm_dead[bi]) dnd_reg_rect(sx, sy, sw, row_h, 1, b->path);   // marque-page = cible du drag
                    if (rhov && g_click) {
                        if (on_trash) { g_bm_confirm = 1; g_bm_confirm_idx = bi; g_bm_confirm_x = trx; g_bm_confirm_y = sy + row_h;
                                       focus_set(FOC_BM_YES); }   // Entree confirme, comme un clic sur "Oui"
                        else if (g_bm_dead[bi])   // mort : pas de navigation (la poubelle reste active)
                            app_toast(tr(STR_LOC_NOT_FOUND));
                        else          snprintf(g_nav_path, sizeof(g_nav_path), "%s", b->path);
                    }
                    if (sbk_row(sbk_key('B', b->path), sy, row_h, 1, -1) & SBK_OPEN) {
                        if (g_bm_dead[bi]) app_toast(tr(STR_LOC_NOT_FOUND));
                        else               snprintf(g_nav_path, sizeof(g_nav_path), "%s", b->path);
                    }
                    sy += row_h;
                }
            }
        }

        // === Section "Collections" : des ensembles d'elements ranges a la main, sous les
        // marque-pages (les deux sections que l'utilisateur remplit lui-meme). Une ligne par
        // collection, son nombre d'elements a droite, "Nouvelle collection..." en bas. Les lignes
        // sont des cibles de depot : y lacher des fichiers les range ; sur "Nouvelle
        // collection...", ils en forment une nouvelle. Repliable via g_cols_collapsed. ===
        {
            float chrh = g_font.line_height + 4.0f;
            int   ncol = col_count();
            int chov = g_mouse_x >= sidebar->x && g_mouse_x < sb_r &&
                       g_mouse_y >= sy && g_mouse_y < sy + chrh && !fc_hover_blocked();
            int chkf = sbk_row(sbk_key('H', "collections"), sy, chrh, 0, g_cols_collapsed ? 0 : 1);
            if (chov) {
                g_hover_link = 1;
                float t = 1.0f, rr = 6.0f;
                count += push_rect(&g_frame_arena, sx, sy, sw, chrh, COL(sb_edge), rr, scx, scy, scw, sch);
                count += push_rect(&g_frame_arena, sx + t, sy + t, sw - 2.0f * t, chrh - 2.0f * t, COL(sb_fill), rr - t, scx, scy, scw, sch);
            }
            Color chc = chov ? white_t : th->text_faint;
            if (!chov && ncol == 0) chc.a = 0.45f;   // aucune collection -> grise, comme les marque-pages
            count += font_emit_icon_sized(&g_frame_arena, &g_font, ICON_TAG,
                        sx + 6, sy, ic, chrh, ic, COL(chc), scx, scy, scw, sch);
            font_emit_text(&g_small_arena, &g_menu_font, tr(STR_COL_TITLE), sx + 6 + ic + 6,
                           sy + (chrh - g_menu_font.line_height) * 0.5f, COL(chc), scx, scy, scw, sch);
            count += font_emit_icon_sized(&g_frame_arena, &g_font,
                        g_cols_collapsed ? ICON_CHEVRON_RIGHT : ICON_CHEVRON_DOWN,
                        sx + sw - 22.0f * g_dpi_scale, sy, 18.0f * g_dpi_scale, chrh, 11.0f * g_dpi_scale, COL(chc), scx, scy, scw, sch);
            if ((chov && (g_click || g_dblclick)) || (chkf & (SBK_OPEN | SBK_TOGGLE)))
                g_cols_collapsed = !g_cols_collapsed;
            sy += chrh;
            int name_hit = 0;   // le clic tombe-t-il sur le champ de nommage ?
            if (!g_cols_collapsed) {
                int    cur      = col_path_id(P->dir);
                double flash_el = (g_col_flash_id >= 0) ? (now_ms() - g_col_flash_t0) : 1e9;
                if (g_col_flash_id >= 0) { if (flash_el >= COL_FLASH_MS) g_col_flash_id = -1; else g_dirty = 1; }
                for (int ci = 0; ci <= ncol; ci++) {
                    int  last = (ci == ncol);   // "Nouvelle collection..."
                    int  id   = last ? -1 : col_id_at(ci);
                    int  naming = !last && id == g_colname_id;
                    char cpath[64];
                    if (last) snprintf(cpath, sizeof(cpath), "%s", "::col:new");
                    else      col_path_for(id, cpath, sizeof(cpath));
                    int rhov = g_mouse_x >= sidebar->x && g_mouse_x < sb_r &&
                               g_mouse_y >= sy && g_mouse_y < sy + row_h && !fc_hover_blocked();
                    float trx = sx + sw - 22.0f * g_dpi_scale;
                    int on_trash = rhov && !last && !naming &&
                                   g_mouse_x >= trx && g_mouse_x < trx + 18.0f * g_dpi_scale;
                    // ALLUMEE : survolee, ou visee par le menu du clic droit encore ouvert -- on
                    // voit sur quelle collection le menu va agir, meme une fois la souris dessus.
                    int lit = !naming && (rhov || (g_colrm_open && g_colrm_id == id));
                    if (lit) {
                        if (rhov) g_hover_link = 1;
                        float t = 1.0f, rr = 6.0f;
                        count += push_rect(&g_frame_arena, sx, sy, sw, row_h, COL(sb_edge), rr, scx, scy, scw, sch);
                        count += push_rect(&g_frame_arena, sx + t, sy + t, sw - 2.0f * t, row_h - 2.0f * t, COL(sb_fill), rr - t, scx, scy, scw, sch);
                    } else if (id >= 0 && id == cur) {   // la collection ouverte : le gris des emplacements
                        Color cg = { th->sidebar.r + (th->text.r - th->sidebar.r) * 0.13f,
                                     th->sidebar.g + (th->text.g - th->sidebar.g) * 0.13f,
                                     th->sidebar.b + (th->text.b - th->sidebar.b) * 0.13f, 1.0f };
                        count += push_rect(&g_frame_arena, sx, sy, sw, row_h, COL(cg), 6, scx, scy, scw, sch);
                    }
                    if (id >= 0 && id == g_col_flash_id) {   // un depot vient d'y arriver
                        Color fc = th->accent; fc.a = 0.55f * (float)(1.0 - flash_el / COL_FLASH_MS);
                        count += push_rect(&g_frame_arena, sx, sy, sw, row_h, COL(fc), 6, scx, scy, scw, sch);
                    }
                    float ctx = sx + 6 + sb_indent;
                    Color icc = lit ? white_t : th->text_dim;
                    if (last)
                        count += font_emit_icon_sized(&g_frame_arena, &g_font, ICON_ADD,
                                    ctx, sy, ic, row_h, ic * 0.8f, COL(icc), scx, scy, scw, sch);
                    else {
                        // La pastille de l'etiquette a la place de l'icone : la meme couleur que dans
                        // la liste, pour qu'on la reconnaisse d'un endroit a l'autre.
                        float d = (float)(int)(10.0f * g_dpi_scale + 0.5f), r = d * 0.5f;
                        float dx = (float)(int)(ctx + (ic - d) * 0.5f + 0.5f), dy = (float)(int)(sy + (row_h - d) * 0.5f + 0.5f);
                        count += push_rect(&g_frame_arena, dx, dy, d, d, COL(labelcolor_to_color(col_color(id))), r,
                                           scx, scy, scw, sch);
                        if (lit) count += push_ring4(&g_frame_arena, dx, dy, d, d, 1.0f, 1.0f, 1.0f, 0.85f, r, r, r, r, 1.0f,
                                                     scx, scy, scw, sch);
                    }
                    float lx = ctx + ic + 6, ly = sy + (row_h - g_menu_font.line_height) * 0.5f;
                    if (naming) {
                        // Nommage sur place : le champ occupe la ligne, rien d'autre ne s'y passe.
                        int fcnt = 0;
                        float fw = sx + sw - 4.0f * g_dpi_scale - (lx - 4.0f * g_dpi_scale);
                        field_frame(&g_small_arena, th, lx - 4.0f * g_dpi_scale, sy + 3.0f * g_dpi_scale, fw,
                                    row_h - 6.0f * g_dpi_scale, 1, 1.0f, scx, scy, scw, sch, &fcnt);
                        field_text(&g_small_arena, &g_menu_font, th, &g_colname_ef, g_colname_buf, NULL,
                                   lx, ly, fw - 8.0f * g_dpi_scale, g_menu_font.line_height,
                                   FIELD_FOCUS, 1.0f, scx, scy, scw, sch, &fcnt);
                        name_hit = rhov;
                    } else {
                        char clb[256], cnt[16] = "";
                        const char *cname = last ? tr(STR_COL_NEW) : col_name(id);
                        char cfull[96];
                        snprintf(cfull, sizeof(cfull), last ? "%s\xE2\x80\xA6" : "%s", cname);
                        float cw = 0.0f;
                        if (!last) {
                            snprintf(cnt, sizeof(cnt), "%d", col_item_count(id));
                            cw = font_text_width(&g_menu_font, cnt) + 8.0f * g_dpi_scale;
                        }
                        const char *shown = sb_label(clb, sizeof(clb), cfull, lx, sx + sw - cw, SB_RES_NONE);
                        Color lc = lit ? white_t : (last ? th->text_dim : th->text);
                        font_emit_text(&g_small_arena, &g_menu_font, shown, lx, ly, COL(lc), scx, scy, scw, sch);
                        Color cntc = th->text_faint;
                        if (lit) cntc = (Color){ 1.0f, 1.0f, 1.0f, 0.75f };   // lisible sur le bleu
                        if (!last && !rhov)   // le compte cede la place a la corbeille au survol
                            font_emit_text(&g_small_arena, &g_menu_font, cnt, sx + sw - cw + 2.0f * g_dpi_scale, ly,
                                           COL(cntc), scx, scy, scw, sch);
                        if (rhov && !last)
                            count += sb_trash(th, trx, sy, row_h, on_trash, white_t, scx, scy, scw, sch);
                        if (rhov && !on_trash && strcmp(shown, cfull) != 0 &&
                            tooltip_hover(cpath, sx + sw + 8.0f, sy, TT_BELOW))
                            tooltip_row("", cfull);   // nom abrege : en entier
                    }
                    dnd_reg_rect(sx, sy, sw, row_h, 1, cpath);   // cible de depot
                    if (rhov && !naming) {
                        if (g_click) {
                            if (last)          g_col_create_req = 1;
                            else if (on_trash) g_col_delete_req = id;
                            else               g_col_nav_req    = id;
                        }
                        if (g_rclick && !last) {
                            g_colrm_open = 1; g_colrm_id = id;
                            g_colrm_x = (float)g_mouse_x; g_colrm_y = (float)g_mouse_y;
                            g_rclick = 0;
                        }
                        if (g_mclick && !last) { mclick_open_bg(P, cpath, 1); g_mclick = 0; }
                    }
                    if ((sbk_row(sbk_key('C', cpath), sy, row_h, 1, -1) & SBK_OPEN) && !naming) {
                        if (last) g_col_create_req = 1;
                        else      g_col_nav_req    = id;
                    }
                    sy += row_h;
                }
            }
            // Nommage en cours et clic AILLEURS : le nom tape est VALIDE. On vient de creer ou de
            // renommer la collection ; perdre la saisie pour un clic a cote serait perdre le geste.
            if (g_colname_id >= 0 && (g_click || g_rclick || g_mclick) && !name_hit) colname_commit();
        }

        int hdr_idx = -1;
        for (int i = 0; i < np; i++) {
            const Place *e = &pl[i];
            if (e->is_header) {
                hdr_idx = e->section;   // l'identifiant de la section : son pli lui reste attache
                sy += 8.0f;
                float hrh = g_font.line_height + 4.0f;     // hauteur de la ligne d'en-tete
                int collapsed = (hdr_idx < 8) ? g_sb_collapsed[hdr_idx] : 0;
                int hhov = g_mouse_x >= sidebar->x && g_mouse_x < sb_r &&
                           g_mouse_y >= sy && g_mouse_y < sy + hrh;
                char hkey[16]; snprintf(hkey, sizeof(hkey), "s%d", hdr_idx);
                int hkf = sbk_row(sbk_key('H', hkey), sy, hrh, 0, collapsed ? 0 : 1);
                if (hhov) g_hover_link = 1;   // toute la barre est cliquable : curseur main
                // En-tete de section : simple bascule de pli -> curseur NORMAL (pas de main).
                if (hhov) {                                 // meme look bleu qu'un element au survol
                    float t = 1.0f, rr = 6.0f;
                    count += push_rect(&g_frame_arena, sx, sy, sw, hrh, COL(sb_edge), rr, scx, scy, scw, sch);
                    count += push_rect(&g_frame_arena, sx + t, sy + t, sw - 2.0f * t, hrh - 2.0f * t,
                                       COL(sb_fill), rr - t, scx, scy, scw, sch);
                }
                Color hcol = hhov ? white_t : th->text_faint;   // blanc au survol (fond bleu fort)
                // Icone du menu a GAUCHE (dossier pour "Acces rapide"), puis label decale.
                count += font_emit_icon_sized(&g_frame_arena, &g_font,
                            e->section == PLACES_SECT_CLOUD ? ICON_CLOUD : ICON_SB_QUICKACCESS,
                            sx + 6, sy, ic, hrh, ic, COL(hcol), scx, scy, scw, sch);
                { char hlb[256];
                  font_emit_text(&g_small_arena, &g_menu_font,
                                 sb_label(hlb, sizeof(hlb), e->label, sx + 6 + ic + 6, sx + sw, SB_RES_WIDGET),
                                 sx + 6 + ic + 6,
                                 sy + (hrh - g_menu_font.line_height) * 0.5f, COL(hcol), scx, scy, scw, sch); }
                // Chevron a droite : bas = deplie, droite = replie. Clic = bascule.
                //
                // RESEAU en cours d interrogation : le chevron cede la place a un rouet. Le garder
                // pendant que les serveurs repondent ne dit pas si la liste est complete ou si elle
                // va encore s allonger ; devant une section vide, on ne sait meme pas s il faut
                // attendre. Le rouet tranche.
                // Rouet seulement si la section est OUVERTE : sur une section repliee, le
                // chevron doit dire qu'elle est repliee, pas qu'il se passe quelque chose
                // qu'on ne verra pas.
                if (hdr_idx == SB_SECT_NETWORK && !collapsed && shares_pending()) {
                    float cxs = sx + sw - 22.0f * g_dpi_scale + 9.0f * g_dpi_scale;
                    count += push_spinner(&g_frame_arena, cxs, sy + hrh * 0.5f,
                                          5.5f * g_dpi_scale, hcol,
                                          (unsigned)GetTickCount64(), scx, scy, scw, sch);
                    g_dirty = 1;   // le rouet tourne : il faut redessiner
                } else {
                    count += font_emit_icon_sized(&g_frame_arena, &g_font,
                                collapsed ? ICON_CHEVRON_RIGHT : ICON_CHEVRON_DOWN,
                                sx + sw - 22.0f * g_dpi_scale, sy, 18.0f * g_dpi_scale, hrh, 11.0f * g_dpi_scale, COL(hcol), scx, scy, scw, sch);
                }
                // On accepte AUSSI g_dblclick : sinon un 2e clic rapide (WM_LBUTTONDBLCLK) est ignore.
                if (((hhov && (g_click || g_dblclick)) || (hkf & (SBK_OPEN | SBK_TOGGLE))) && hdr_idx < 8) {
                    g_sb_collapsed[hdr_idx] = !g_sb_collapsed[hdr_idx];
                    // On DEPLIE le reseau : c'est le moment d'aller voir ce qui existe. Le
                    // repli ne relance rien -- refermer n'est pas une demande.
                    if (hdr_idx == SB_SECT_NETWORK && !g_sb_collapsed[hdr_idx]) shares_rescan();
                }
                sy += hrh;
            } else {
                // Section repliee : ses lignes disparaissent, SAUF la ligne d'ajout du reseau --
                // ajouter une adresse ne doit pas demander de deplier (et donc d'interroger les
                // serveurs) d'abord.
                if (hdr_idx >= 0 && hdr_idx < 8 && g_sb_collapsed[hdr_idx] && !e->is_netadd) continue;
                if ((e->is_drive || e->is_device) && g_thispc_collapsed) continue;   // "Ce PC" replie -> lecteurs masques

                // Un lecteur a la hauteur des autres lignes : sa jauge de remplissage a quitte la
                // barre (elle l'encombrait ; "Ce PC" donne tailles et espace libre en detail).
                float rh = row_h;
                int hov = g_mouse_x >= sidebar->x && g_mouse_x < sb_r &&
                          g_mouse_y >= sy && g_mouse_y < sy + rh && !fc_hover_blocked();
                if (hov) g_hover_link = 1;   // toute la barre est cliquable : curseur main
                int current  = (i == cur_idx);
                int selected = (g_sb_sel_path[0] && _stricmp(g_sb_sel_path, e->path) == 0);   // clic sur l'entree -> bleu
                // Priorite : SELECTIONNE (bleu) > survol (voile) > COURANT mais non selectionne (gris neutre).
                if (selected) {
                    count += push_rect(&g_frame_arena, sx, sy, sw, rh, COL(th->accent_dim), 6, scx, scy, scw, sch);
                } else if (hov) {
                    float t = 1.0f, rr = 6.0f;
                    count += push_rect(&g_frame_arena, sx, sy, sw, rh, COL(sb_edge), rr, scx, scy, scw, sch);
                    count += push_rect(&g_frame_arena, sx + t, sy + t, sw - 2.0f * t, rh - 2.0f * t,
                                       COL(sb_fill), rr - t, scx, scy, scw, sch);
                } else if (current) {
                    // Emplacement courant NON selectionne : leger gris neutre (facon natif), pas du bleu.
                    Color cur = { th->sidebar.r + (th->text.r - th->sidebar.r) * 0.13f,
                                  th->sidebar.g + (th->text.g - th->sidebar.g) * 0.13f,
                                  th->sidebar.b + (th->text.b - th->sidebar.b) * 0.13f, 1.0f };
                    count += push_rect(&g_frame_arena, sx, sy, sw, rh, COL(cur), 6, scx, scy, scw, sch);
                }
                // "Ce PC" est un MENU : chevron a DROITE (comme les autres en-tetes) -> plier/deplier
                // les lecteurs. Le reste de la ligne navigue vers la vue "Ce PC".
                int on_chevron = e->is_thispc &&
                                 g_mouse_x >= sx + sw - 24.0f && g_mouse_x < sx + sw - 4.0f &&
                                 g_mouse_y >= sy && g_mouse_y < sy + rh;
                if (e->is_thispc)
                    count += font_emit_icon_sized(&g_frame_arena, &g_font,
                                g_thispc_collapsed ? ICON_CHEVRON_RIGHT : ICON_CHEVRON_DOWN,
                                sx + sw - 22.0f * g_dpi_scale, sy, 18.0f * g_dpi_scale, rh, 11.0f * g_dpi_scale, COL((hov && !selected) ? white_t : th->text_faint), scx, scy, scw, sch);
                if (on_chevron && (g_click || g_dblclick))   // double-clic = 2 bascules (2 clics separes)
                    g_thispc_collapsed = !g_thispc_collapsed;
                // RACINE D'ARBRE : chevron a GAUCHE, dans le retrait -- comme dans le volet de
                // l'Explorateur. Les lecteurs sous "Ce PC", et de meme les entrees du Reseau
                // (partage, serveur, emplacement saisi) et du Cloud : chacune se deplie sur ses
                // dossiers. Pas les appareils (adresse ::mtp:) ni la ligne d'ajout.
                int troot = (e->is_drive || (e->is_share && !e->is_netadd) || hdr_idx == PLACES_SECT_CLOUD) &&
                            !e->is_header && !e->is_thispc && e->path[0] && e->path[0] != ':';
                int dopen = troot ? sbt_is_open(e->path) : SBT_CLOSED;
                int dslow = 0, dvis = dopen ? sbt_visible_kids(e->path, &dslow) : -1;
                int dhas  = troot && dvis != 0;
                float dchx = sx + 6.0f + sb_indent - sbk.ind - SBT_CHEV_GAP;
                int on_dchev = dhas && hov && g_mouse_x >= dchx && g_mouse_x < dchx + sbk.ind;
                if (dhas)
                    count += sbt_chevron(&sbk, dchx, sy + (row_h - ic) * 0.5f, sbk.ind, ic,
                                         dopen, dopen && dslow, (hov && !selected) ? white_t : sbt_chev_color(th));
                // Poubelle sur les emplacements SAISIS : ils sont a nous, donc retirables.
                // Les partages decouverts n'en ont pas -- les retirer n'aurait aucun sens,
                // l'enumeration suivante les ramenerait.
                float nl_trx = sx + sw - 22.0f * g_dpi_scale;
                int on_nltrash = hov && e->is_netloc &&
                                 g_mouse_x >= nl_trx && g_mouse_x < nl_trx + 18.0f * g_dpi_scale;
                if (hov && e->is_netloc)
                    count += sb_trash(th, nl_trx, sy, row_h, on_nltrash, white_t, scx, scy, scw, sch);
                if (on_chevron && (g_click || g_dblclick)) { /* deja traite */ }
                else if (hov && g_click && e->is_netadd) netadd_open();
                else if (hov && troot && !on_nltrash) sbt_click(e->path, on_dchev, dhas);
                else if (hov && g_click && on_nltrash) {
                    netloc_remove(e->netloc_idx);
                    places_network_refresh(); settings_mark_dirty();
                    break;   // la liste vient de bouger : `pl` est perime, on refait une frame
                }
                else if (hov && g_rclick && !e->is_netadd && e->path[0]) {   // menu de l'entree
                    sb_menu_request(e->path, -1);
                }
                else if (hov && g_click) {
                    snprintf(g_nav_path,    sizeof(g_nav_path),    "%s", e->path);
                    snprintf(g_sb_sel_path, sizeof(g_sb_sel_path), "%s", e->path);   // entree cliquee -> selectionnee (bleu)
                }
                {
                    int pexp = e->is_thispc ? (g_thispc_collapsed ? 0 : 1)
                             : (troot && dhas) ? (dopen ? 1 : 0) : -1;
                    int pkf = sbk_row(sbk_key('P', e->path), sy, rh, e->is_drive ? 2 : 1, pexp);
                    if (pkf & SBK_TOGGLE) {
                        if (e->is_thispc)              g_thispc_collapsed = !g_thispc_collapsed;
                        else if (troot && dhas) { sbt_toggle(e->path); settings_mark_dirty(); }
                    }
                    if (pkf & SBK_OPEN) {
                        if (e->is_netadd) netadd_open();   // Entree : la saisie, pas une navigation
                        else              sbk_open_path(e->path);
                    }
                }
                // Ni cible de glissement ni infobulle pour la ligne d'ajout : elle ne designe
                // aucun emplacement, y deposer des fichiers n'aurait pas de sens.
                if (!e->is_thispc && !e->is_netadd && e->path[0]) dnd_reg_rect(sx, sy, sw, rh, 1, e->path);
                if (hov && e->is_share && !e->is_netadd && !on_nltrash &&
                    tooltip_hover(e->path, sx + sw + 8.0f, sy, TT_BELOW))
                    tooltip_row("", e->path);   // un partage : son adresse complete

                // Indentation : "Ce PC" (menu) NON decale ; ses ELEMENTS (lecteurs) et les dossiers
                // d'acces rapide sont decales sous leur menu, facon arbre.
                float tx = sx + 6.0f;
                if (!e->is_thispc) tx += sb_indent;
                float res_p = (e->is_thispc || e->is_share) ? SB_RES_WIDGET : SB_RES_NONE;
                float iy = sy + (row_h - ic) * 0.5f;
                // "Ce PC" garde l'icone NATIVE et le texte clair, comme dans l'Explorateur, meme s'il
                // se tient au niveau des titres de section : ressembler a Windows prime ici.
                if (e->is_thispc) {   // icone shell NATIVE de "Ce PC" (celle de l'Explorateur)
                    float tu0, tv0, tu1, tv1; icons_get_thispc(&tu0, &tv0, &tu1, &tv1);
                    if (tu1 > tu0) count += push_icon(&g_frame_arena, tx, iy, ic, tu0, tv0, tu1, tv1, scx, scy, scw, sch);
                } else if (e->is_netadd)   // une ACTION : le "+" et le gris de "Nouvelle etiquette..."
                    count += font_emit_icon_sized(&g_frame_arena, &g_font, ICON_ADD, tx, sy, ic, row_h, ic * 0.8f,
                                                  COL((hov && !selected) ? white_t : th->text_dim), scx, scy, scw, sch);
                else
                    count += push_icon(&g_frame_arena, tx, iy, ic, e->u0, e->v0, e->u1, e->v1, scx, scy, scw, sch);
                float ly = sy + (row_h - g_menu_font.line_height) * 0.5f;
                char plb[256];
                const char *pshown = sb_label(plb, sizeof(plb), e->label, tx + ic + 6, sx + sw, res_p);
                font_emit_text(&g_small_arena, &g_menu_font, pshown, tx + ic + 6, ly,
                               COL((hov && !selected) ? white_t : e->is_netadd ? th->text_dim : th->text),
                               scx, scy, scw, sch);   // blanc au survol (fond bleu fort)
                // Nom TRONQUE : l'infobulle le rend en entier. C'est la seule facon de lire un
                // libelle abrege sans elargir la barre -- et elle n'apparait que quand il l'est,
                // pour ne pas repeter ce qui est deja lisible.
                if (hov && strcmp(pshown, e->label) != 0 &&
                    tooltip_hover(e->label, sx + sw + 8.0f, sy, TT_BELOW))
                    tooltip_row("", e->label);
                sy += rh;
                if (dopen) count += emit_sbtree(&sbk, e->path, 1, &sy);
            }
        }
        sb_sy_end = sy;   // bas atteint par le contenu (encore decale du defilement)
        if (g_sb_rc_path[0]) {   // clic droit sur une entree : son menu, comme dans l'Explorateur
            if (strcmp(g_sb_rc_path, THISPC_PATH) == 0)
                menu_open_for_drive("::{20D04FE0-3AEA-1069-A2D8-08002B30309D}", 1, w, h);
            else
                menu_open_for_place(g_sb_rc_path, g_sb_rc_tree, w, h);
            g_sb_rc_path[0] = 0;
            g_dirty = 1;
        }
        g_sbk_act = 0;    // geste vers une ligne qui n'existe plus : oublie
        // Cadre du focus clavier, PAR-DESSUS les lignes (leurs fonds le couvriraient).
        if (g_sb_kbd && g_sbk_fy > -0.5f) {
            Color fc = th->accent;
            count += push_ring4(&g_frame_arena, sx + 1.0f, g_sbk_fy + 1.0f, sw - 2.0f, g_sbk_fh - 2.0f,
                                fc.r, fc.g, fc.b, 1.0f, 6.0f, 6.0f, 6.0f, 6.0f, 2.0f, scx, scy, scw, sch);
        }
        if (!sb_nav_before && (g_nav_path[0] || g_sb_other_path[0])) g_sb_nav_quiet = GetTickCount64();
    }

    // --- Defilement de la barre laterale : bornage et barre ---
    {
        // Bornage APRES coup : la hauteur du contenu n'est connue qu'une fois pose, et elle
        // depend de ce qui est replie. Au pire une frame deborde d'un cran puis se recale --
        // invisible, et cela evite d'avoir a predire une hauteur variable.
        g_sb_content_h = (sb_sy_end + g_sb_scroll) - sidebar->y + 10.0f * g_dpi_scale;
        float before = g_sb_scroll;
        scroll_layout(&g_sb_sv, &SCROLL_CARD, &g_sb_scroll, sidebar->x, sidebar->y, sidebar->w, sidebar->h,
                      g_sb_content_h);
        if (g_sb_scroll != before) g_dirty = 1;
        g_sb_maxscroll = g_sb_sv.has_bar ? g_sb_content_h - sidebar->h : 0.0f;
        // Style CARTE, donc sans piste : la barre laterale est etroite, une piste pleine hauteur
        // y tracerait un trait permanent le long du contenu.
        scroll_draw(&g_frame_arena, th, &SCROLL_CARD, &g_sb_sv, 1.0f, scx, scy, scw, sch, &count);
    }

    // Selectionnes VISIBLES : le compte doit dire ce que les actions vont traiter. Il portait
    // sur toutes les entrees du listing et annoncait donc "10 selectionnes" quand un filtre
    // n'en laissait que 5 a l'ecran -- l'ecart etait le seul indice d'un probleme reel.
    int sel_count = selection_count_visible(P);

    // Barre d'onglets AU-DESSUS de la sidebar : fond gris + ligne du bas, sur la zone a gauche
    // du panneau (au-dessus de la sidebar). Dessinee AVANT les panneaux pour que le flare gauche
    // du 1er onglet (qui deborde ici) passe par-dessus, et que la ligne se poursuive a gauche.
    if (!g_web_ui) {   // version web : la barre laterale commence sous la barre d'application
        count += push_rect(&g_frame_arena, sidebar->x, content_y, content_x - sidebar->x, LEAF_TAB_H,
                           COL(titlebar_fill(th)), 0, 0, 0, (float)w, (float)h);
        Color bl = th->text_faint; bl.a = 0.30f;
        count += push_rect(&g_frame_arena, sidebar->x, content_y + LEAF_TAB_H - 1.0f, content_x - sidebar->x, 1.0f,
                           COL(bl), 0, 0, 0, (float)w, (float)h);
    }

    // Bande du haut AU-DESSUS de l'inspecteur. Depuis qu'il demarre sous le chrome, cette
    // portion n'appartient plus a personne : sans elle, le fond restait blanc au lieu du gris
    // du header, et le filet qui souligne celui-ci s'arretait net au bord de l'inspecteur.
    if (inspector_is_open() && g_content_right < (float)w - 1.0f) {
        float bx2 = g_content_right, bw2 = (float)w - g_content_right;
        float t0 = webui_bar_h();   // sous la barre de la version web
        // La tete continue au-dessus de l'inspecteur : la rangee des onglets, puis celle des barres
        // d'outils, et le filet qui la ferme.
        count += push_rect(&g_frame_arena, bx2, t0, bw2, LEAF_TAB_H,
                           COL(g_web_ui ? th->panel : titlebar_fill(th)), 0, 0, 0, (float)w, (float)h);
        Color bl2 = th->text_faint; bl2.a = 0.30f;
        if (!g_web_ui)
            count += push_rect(&g_frame_arena, bx2, t0 + LEAF_TAB_H - 1.0f, bw2, 1.0f,
                               COL(bl2), 0, 0, 0, (float)w, (float)h);
        count += push_rect(&g_frame_arena, bx2, t0 + LEAF_TAB_H, bw2, PANE_TB_H,
                           COL(th->panel), 0, 0, 0, (float)w, (float)h);
        count += push_rect(&g_frame_arena, bx2, t0 + LEAF_HEAD_H - 1.0f, bw2, 1.0f,
                           COL(th->separator), 0, 0, 0, (float)w, (float)h);
    }

    // Contenu de l'arbre : panneaux (barre d'outils/lignes), separateurs, cadre focus,
    // boutons fermer.
    count += emit_node(th, g_root, w, h);
    if (vp_hide) { g_mouse_x = save_mx; g_mouse_y = save_my; }   // panneaux finis : cf. vp_hide

    // Boutons fenetre du frame custom (reduire/agrandir/fermer), coin haut-droit, par-dessus
    // la barre d'onglets.
    // BOUTON D'HISTORIQUE, juste a gauche des boutons de fenetre.
    //
    // Il vivait en bas a gauche, dans la barre d'etat. C'etait l'endroit qui restait, pas
    // l'endroit qui convient : on ne va pas chercher un journal en bas d'une fenetre. Le coin
    // HAUT-DROIT est la ou tout le monde a appris a le trouver -- c'est la que Chrome met ses
    // telechargements, et la qu'on va chercher ce qui vient de se passer.
    //
    // Il est pose ICI plutot que dans la barre du fil d'Ariane parce que le journal est unique :
    // dans la barre d'un panneau, il apparaitrait en double des qu'on ouvre un second panneau.
    if (g_web_ui) {   // barre d'application : entre la bascule de la barre laterale et l'historique
        float x0 = sbbtn_tog_x() + SBBTN_W + 14.0f * g_dpi_scale;
        float x1 = (float)w - WINBTN_CLUSTER - HISTBTN_W - HISTBTN_GAP - 10.0f * g_dpi_scale;
        count += webui_draw_bar(th, w, h, x0, x1);
        if (webui_bar_hit((float)g_mouse_x, (float)g_mouse_y)) g_hover_link = 1;
    }
    {
        float bw = HISTBTN_W, bh = 26.0f * g_dpi_scale;
        float bx2 = (float)w - WINBTN_CLUSTER - bw - HISTBTN_GAP;
        float by2 = (top_band_h() - bh) * 0.5f;
        int has = undo_history_count() > 0;
        int bhov = g_mouse_x >= (int)bx2 && g_mouse_x < (int)(bx2 + bw) &&
                   g_mouse_y >= (int)by2 && g_mouse_y < (int)(by2 + bh);
        g_histbtn_x0 = bx2; g_histbtn_x1 = bx2 + bw;
        g_histbtn_y0 = by2; g_histbtn_y1 = by2 + bh;
        if (bhov || g_histpop_open)
            count += push_rect(&g_frame_arena, bx2, by2, bw, bh, COL(theme_hover_fill(th)),
                               5.0f * g_dpi_scale, 0, 0, (float)w, (float)h);
        // Grise tant que rien n'a ete fait : le bouton dit son propre etat au lieu de se cacher.
        // Un bouton qui va et vient deplace ses voisins et se cherche a chaque fois.
        Color ic = (bhov || g_histpop_open) ? th->text : (has ? th->text_dim : th->text_faint);
        count += font_emit_icon_sized(&g_frame_arena, &g_font, ICON_CLOCK, bx2, by2, bw, bh,
                                      15.0f * g_dpi_scale, COL(ic), 0, 0, (float)w, (float)h);
        // Une pastille chaude reprend ce que la ligne d'etat disait par sa couleur : la derniere
        // operation n'a pas tout traite. C'est la seule chose qui merite d'attirer l'oeil ici.
        if (has) {
            UndoInfo u0;
            if (undo_history_get(0, &u0) && u0.failed > 0) {
                Color wc = { 0.85f, 0.45f, 0.20f, 1.0f };
                float ds = 6.0f * g_dpi_scale;
                count += push_rect(&g_frame_arena, bx2 + bw - ds - 5.0f * g_dpi_scale,
                                   by2 + 4.0f * g_dpi_scale, ds, ds, COL(wc), ds * 0.5f,
                                   0, 0, (float)w, (float)h);
            }
        }
        if (bhov) g_hover_link = 1;
    }

    // Bascule de design : "Version web" dans la rangee d'onglets de l'explorateur, juste a gauche
    // de l'historique (la place est reservee par TOPRIGHT_RESERVE).
    {
        float sbh = 26.0f * g_dpi_scale;
        float sx2 = (float)w - WINBTN_CLUSTER - HISTBTN_W - HISTBTN_GAP - HISTBTN_GAP - webui_switch_w();
        count += webui_draw_switch(th, sx2, (LEAF_TAB_H - sbh) * 0.5f, sbh, w, h);
        if (webui_switch_hit((float)g_mouse_x, (float)g_mouse_y)) g_hover_link = 1;
    }
    count += emit_window_buttons(th, w, h);
    count += emit_sidebar_buttons(th, w, h);

    // 4.5) Cluster flottant du coin bas-droite : compteurs dossiers/fichiers, ordre, taille
    //      d'affichage (dans un ENCADRE), + un bouton "%" separe (futur zoom). Le panneau de
    //      contenu (blanc) descend derriere ; la liste reserve PANE_FOOTER pour ne pas passer dessous.
    {
        const float sk = g_dpi_scale;                    // echelle de l'ecran : toute la barre la suit
        const float CLH = g_web_ui ? WEB_FOOT_H : 32.0f * sk;  // hauteur de la barre (plus haute, moins ecrasee)
        float cby = (float)h - CLH;                        // COLLEE au bord bas de l'ecran
        // Inspector ouvert : le cluster reste dans la zone des PANNEAUX (il ne passe pas
        // sous l'inspector) -- bord droit des panneaux si l'inspector est a droite, bord
        // bas des panneaux s'il est en bas.
        float clu_right = (float)w;
        if (inspector_is_open()) {
            clu_right = content_x + content_w;
            float pane_bottom = content_y + content_h;
            if (cby > pane_bottom - CLH) cby = pane_bottom - CLH;
        }
        float sty = cby + (CLH - g_font.line_height) * 0.5f;

        // Statut a gauche : metriques de recherche + compteur de selection (plus de "N elements").
        char stat[256]; stat[0] = 0; int sn = 0;
        if (P->search_mode) {
            unsigned long long ms = P->search_done
                                  ? P->search_index_ms
                                  : (P->search_t0_ms ? (GetTickCount64() - P->search_t0_ms) : 0);
            char tf[16], tu[16], mf[16], mu[16];
            files_format_count((unsigned)P->search_match_folders, mf, sizeof(mf));
            files_format_count((unsigned)P->search_total_folders, tf, sizeof(tf));
            files_format_count((unsigned)P->search_match_files,   mu, sizeof(mu));
            files_format_count((unsigned)P->search_total_files,   tu, sizeof(tu));
            sn = snprintf(stat, sizeof(stat), tr(STR_STATUS_SEARCH_FMT),
                          (double)ms / 1000.0, mf, tf, mu, tu);
            if (P->search_truncated && sn < (int)sizeof(stat)) {
                sn += snprintf(stat + sn, sizeof(stat) - sn, "   ");
                sn += snprintf(stat + sn, sizeof(stat) - sn, "%s", tr(STR_STATUS_MAXREACHED));
            }
        }
        // (le compteur de selection a rejoint le groupe de droite, avec sa taille cumulee)

        // Taille cumulee de la selection VISIBLE. Un dossier dont la taille n'a pas encore ete
        // parcourue (size_ready == 0) est EXCLU et marque le total comme partiel : annoncer un
        // chiffre en le sachant faux serait pire que d'annoncer qu'il manque quelque chose.
        unsigned long long sel_bytes = 0;
        int sel_partial = 0;
        if (sel_count > 0) {
            int nd = pane_disp_count(P);
            for (int i = 0; i < nd; i++) {
                FileEntry *se = pane_disp_entry(P, i);
                if (!se || !se->selected) continue;
                if (se->is_dir && !se->size_ready) { sel_partial = 1; continue; }
                sel_bytes += se->size;
            }
        }

        // Mesures du cluster. Compteurs au format "AFFICHES/TOTAL" : le total
        // est tout le dossier, l'affiche est ce qui passe le filtre courant.
        // ATTENTION : liste ACTIVE (pane_list), pas P->files ! En mode recherche, les indices
        // de pane_filt visent search_files (jusqu'a des CENTAINES DE MILLIERS d'entrees) --
        // les appliquer a P->files (le listing normal, minuscule) lisait tres loin hors de
        // l'arene : crash reel sur la 1re frame apres un final_merge de 619k resultats (C:\\).
        FileList *cfl2 = pane_list(P);
        int nfold = 0, nfil = 0;
        for (int i = 0; i < cfl2->count; i++) { if (cfl2->entries[i].is_dir) nfold++; else nfil++; }
        int sfold = 0, sfil = 0;
        { int *flt = pane_filt(P); int fc = pane_fcount(P);
          for (int i = 0; i < fc; i++) { if (cfl2->entries[flt[i]].is_dir) sfold++; else sfil++; } }
        // Vue arbre : la liste filtree plate ne connait que la racine, donc elle annoncait
        // "0/7" pendant qu'une correspondance profonde s'affichait. On recompte sur l'arbre.
        if (P->disp_active && !P->search_mode && !P->group_date)
            tree_count_matches(P, &nfold, &nfil, &sfold, &sfil);
        char nfs[24], nls[24];
        if (sfold == nfold) snprintf(nfs, sizeof(nfs), "%d", nfold); else snprintf(nfs, sizeof(nfs), "%d/%d", sfold, nfold);
        if (sfil  == nfil)  snprintf(nls, sizeof(nls), "%d", nfil);  else snprintf(nls, sizeof(nls), "%d/%d", sfil, nfil);
        int vnr = viewpop_nearest(P->view_zoom);                     // mode actif = % le plus proche
        const char *vlbl = tr(P->miller ? STR_VIEW_MILLER : VIEWPOP_STR[vnr]);
        char zs[8]; snprintf(zs, sizeof(zs), "%d%%", P->view_zoom);   // pilote par le slider du popup

        const float ICN = 16.0f * sk, GN = 4.0f * sk, GG = 22.0f * sk;        // icones plus espacees (moins ecrase)
        const float EPAD = 14.0f * sk, BPAD = 14.0f * sk;
        const float R = 9.0f * sk;                                  // rayon des coins (du haut)
        // Compteur de SELECTION : n'apparait que s'il y a une selection, en TETE du groupe.
        // Le groupe se redimensionne autour de lui et reste colle au bord droit, donc c'est le
        // bord gauche qui s'ecarte -- rien ne bouge sous le pointeur des boutons de droite.
        char sels[24] = "", selsz[24] = "";
        float wsel = 0.0f, wsz = 0.0f;
        if (sel_count > 0) {
            snprintf(sels, sizeof(sels), "%d", sel_count);
            files_format_size(sel_bytes, selsz, sizeof(selsz));
            if (sel_partial) {   // total incomplet : on le DIT, plutot que d'afficher un chiffre faux
                size_t l = strlen(selsz);
                snprintf(selsz + l, sizeof(selsz) - l, "+");
            }
            wsel = ICN + GN + font_text_width(&g_font, sels);
            wsz  = font_text_width(&g_font, selsz);
        }
        float wf = ICN + GN + font_text_width(&g_font, nfs);
        float wl = ICN + GN + font_text_width(&g_font, nls);
        float wv = ICN + GN + font_text_width(&g_font, vlbl);
        float wp = font_text_width(&g_font, zs) + 2.0f * BPAD;          // bouton gris "0%" (plus large)
        float group_w = wf + GG + wl + GG + wv + GG + wp;   // TOUT dans un seul encadre
        // Panneau ETROIT (grande echelle, apercu ouvert) : des elements cedent leur place plutot
        // que de pousser le bloc hors du panneau, sur la barre laterale -- d'abord le groupe de
        // selection, puis le bouton du zoom. Les compteurs et les reglages de vue restent : ils
        // decrivent ce qu'on regarde.
        float avail = clu_right - content_x;
        int show_sel = sel_count > 0 && group_w + wsel + GG + wsz + GG + 2.0f * EPAD <= avail;
        if (show_sel) group_w += wsel + GG + wsz + GG;
        int show_zoom = 1;
        if (group_w + 2.0f * EPAD > avail) { group_w -= GG + wp; show_zoom = 0; }
        // Branche Git du dossier courant, en TETE de l'encadre. Elle cede sa place la PREMIERE
        // quand le panneau est etroit : c'est un rappel du contexte, pas ce qu'on vient y lire.
        GitRepoInfo gri = {0};
        int show_git = g_git_status && !P->search_mode && P->dir[0] && gitstat_repo(P->dir, &gri);
        char gbr[160] = "", gcnt[16] = "";
        float wgit = 0.0f, gdot = (float)(2 * (int)(4.0f * sk + 0.5f));   // disque de 8 px (cf. emit_git_mark)
        if (show_git) {
            name_ellide(gbr, sizeof(gbr), gri.branch, 180.0f * sk);
            if (gri.counts.n_any && !gri.busy) snprintf(gcnt, sizeof(gcnt), "%u", gri.counts.n_any);
            wgit = ICN + GN + font_text_width(&g_font, gbr);
            if (gcnt[0]) wgit += 3.0f * GN + gdot + GN + font_text_width(&g_font, gcnt);
            if (group_w + wgit + GG + 2.0f * EPAD <= avail) group_w += wgit + GG;
            else show_git = 0;
        }
        float box_w = group_w + 2.0f * EPAD;
        float box_x = clu_right - box_w;                   // COLLE au bord droit des panneaux
        Color brd = th->text_faint; brd.a = 0.45f;

        // --- Encadre UNIQUE, dans le coin bas-droite : seul le coin HAUT-GAUCHE est arrondi ;
        //     cotes DROIT et BAS ouverts (sans bordure). ---
        count += push_rect4(&g_frame_arena, box_x, cby, box_w, CLH, COL(brd), R, 0, 0, 0, 0, 0, (float)w, (float)h);
        count += push_rect4(&g_frame_arena, box_x + 1.0f, cby + 1.0f, box_w - 1.0f, CLH - 1.0f,
                            COL(th->panel), R - 1, 0, 0, 0, 0, 0, (float)w, (float)h);

        float cx = box_x + EPAD;
        float clusterx = cx;                                  // pour le texte de scan, a gauche
        if (show_git) {
            Color gc = th->text_dim;
            count += emit_branch_icon(cx, cby + (CLH - ICN) * 0.5f, ICN, gc, (float)w, (float)h);
            float tx = cx + ICN + GN;
            count += font_emit_text(&g_frame_arena, &g_font, gbr, tx, sty, COL(gc), 0, cby, (float)w, CLH);
            tx += font_text_width(&g_font, gbr);
            if (gcnt[0]) {
                // Point de la couleur du changement le plus important, puis le nombre d'elements.
                Color dc = git_color(git_counts_color(&gri.counts));
                tx += 3.0f * GN;
                count += push_rect(&g_frame_arena, (float)(int)(tx + 0.5f), (float)(int)(cby + (CLH - gdot) * 0.5f + 0.5f),
                                   gdot, gdot, COL(dc), gdot * 0.5f, 0, cby, (float)w, CLH);
                tx += gdot + GN;
                count += font_emit_text(&g_frame_arena, &g_font, gcnt, tx, sty, COL(gc), 0, cby, (float)w, CLH);
            }
            int ghov = g_mouse_x >= (int)cx && g_mouse_x < (int)(cx + wgit) &&
                       g_mouse_y >= (int)cby && g_mouse_y < (int)(cby + CLH) && !fc_hover_blocked();
            if (ghov && tooltip_hover("git:branch", cx, cby - 6.0f * sk, TT_ABOVE)) {
                char bv[200];
                if (gri.detached) snprintf(bv, sizeof(bv), "%s (%s)", gri.branch, tr(STR_GIT_DETACHED));
                else              snprintf(bv, sizeof(bv), "%s", gri.branch);
                tooltip_row(tr(STR_GIT_BRANCH), bv);
                if (gri.unsupported)        tooltip_warn(tr(STR_GIT_UNSUPPORTED));
                else if (gri.busy)          tooltip_row("Git", tr(STR_GIT_SCANNING));
                else if (!gri.counts.n_any) tooltip_row("Git", tr(STR_GIT_CLEAN));
                else                        git_tip_counts(&gri.counts);
            }
            cx += wgit + GG;
            { Color sp = th->text_faint; sp.a = 0.32f;
              count += push_rect(&g_frame_arena, cx - GG * 0.55f, cby + 8.0f * sk, 1.0f, CLH - 16.0f * sk,
                                 COL(sp), 0, 0, cby, (float)w, CLH); }
        }
        // selection : nombre d'elements + taille cumulee (en ACCENT, c'est l'info vivante du
        // groupe -- les compteurs de dossier/fichier, eux, decrivent le dossier et restent gris)
        if (show_sel) {
            count += font_emit_icon_sized(&g_frame_arena, &g_font, ICON_CHECK, cx, cby, ICN, CLH, 16.0f * sk,
                                          COL(th->accent), 0, cby, (float)w, CLH);
            count += font_emit_text(&g_frame_arena, &g_font, sels, cx + ICN + GN, sty,
                                    COL(th->accent), 0, cby, (float)w, CLH);
            cx += wsel + GG;
            count += font_emit_text(&g_frame_arena, &g_font, selsz, cx, sty,
                                    COL(th->accent), 0, cby, (float)w, CLH);
            cx += wsz + GG;
        }
        // compteur dossiers
        count += font_emit_icon_sized(&g_frame_arena, &g_font, ICON_BFOLDER, cx, cby, ICN, CLH, 16.0f * sk,
                                      COL(th->text_dim), 0, cby, (float)w, CLH);
        count += font_emit_text(&g_frame_arena, &g_font, nfs, cx + ICN + GN, sty,
                                COL(th->text_dim), 0, cby, (float)w, CLH);
        cx += wf + GG;
        // compteur fichiers
        count += font_emit_icon_sized(&g_frame_arena, &g_font, ICON_BFILE, cx, cby, ICN, CLH, 16.0f * sk,
                                      COL(th->text_dim), 0, cby, (float)w, CLH);
        count += font_emit_text(&g_frame_arena, &g_font, nls, cx + ICN + GN, sty,
                                COL(th->text_dim), 0, cby, (float)w, CLH);
        cx += wl + GG;
        // (L'ordre dossiers/fichiers n'a plus de bouton : il suit la colonne triee, comme dans
        // l'Explorateur -- cf. files_dir_order_for.)
        // Separateur vertical avant le mode d'affichage.
        { Color sp = th->text_faint; sp.a = 0.32f;
          count += push_rect(&g_frame_arena, cx - GG * 0.55f, cby + 8.0f * sk, 1.0f, CLH - 16.0f * sk, COL(sp), 0, 0, cby, (float)w, CLH); }
        // taille d'affichage (survol -> popup)
        {
            g_viewbtn_x = cx - 5 * sk; g_viewbtn_y = cby; g_viewbtn_w = wv + 10 * sk; g_viewbtn_h = CLH;
            int vhov = g_mouse_x >= g_viewbtn_x && g_mouse_x < g_viewbtn_x + g_viewbtn_w &&
                       g_mouse_y >= cby && g_mouse_y < cby + CLH;
            // (fleche normale : plus de curseur "main" sur le bouton ni sur le popup)
            if (vhov)
                count += push_rect(&g_frame_arena, g_viewbtn_x, cby + 4 * sk, g_viewbtn_w, CLH - 8 * sk,
                                   COL(th->hover), 6 * sk, 0, 0, (float)w, (float)h);
            count += font_emit_icon_sized(&g_frame_arena, &g_font, P->miller ? ICON_VIEWCOL : VIEWPOP_ICON[vnr],
                                          cx, cby, ICN, CLH, 16.0f * sk,
                                          COL(vhov ? th->text : th->text_dim), 0, cby, (float)w, CLH);
            count += font_emit_text(&g_frame_arena, &g_font, vlbl, cx + ICN + GN, sty,
                                    COL(vhov ? th->text : th->text_dim), 0, cby, (float)w, CLH);
            cx += wv + GG;
        }
        // bouton "%" (futur zoom) : ZONE GRISE plus grande, "0%" en gris (meme couleur que "Details")
        float pctx0 = cx;
        int phov = show_zoom && g_mouse_x >= pctx0 - 2 * sk && g_mouse_x < box_x + box_w &&
                   g_mouse_y >= cby && g_mouse_y < cby + CLH;
        // (fleche normale : plus de curseur "main" sur le bouton "%")
        if (show_zoom) {
            float bh = CLH - 10.0f * sk, by = cby + 5.0f * sk;           // bouton plus haut
            float k = phov ? 0.40f : 0.28f;                    // gris (mix panneau -> text_faint), + fonce au survol
            Color gbtn = { th->panel.r * (1.0f - k) + th->text_faint.r * k,
                           th->panel.g * (1.0f - k) + th->text_faint.g * k,
                           th->panel.b * (1.0f - k) + th->text_faint.b * k, 1.0f };
            count += push_rect(&g_frame_arena, cx, by, wp, bh, COL(gbtn), 6 * sk, 0, 0, (float)w, (float)h);
            // remplissage bleu proportionnel au zoom (se remplit de la gauche, comme une jauge)
            float fk = 0.32f;                                  // bleu = accent eclairci (visible + doux)
            Color fillblue = { th->accent.r + (1.0f - th->accent.r) * fk,
                               th->accent.g + (1.0f - th->accent.g) * fk,
                               th->accent.b + (1.0f - th->accent.b) * fk, 1.0f };
            float fw = (wp - 4.0f * sk) * (float)P->view_zoom / 100.0f;
            if (fw > 1.0f)
                count += push_rect(&g_frame_arena, cx + 2.0f * sk, by + 2.0f * sk, fw, bh - 4.0f * sk, COL(fillblue), 5 * sk, 0, 0, (float)w, (float)h);
            float tw = font_text_width(&g_font, zs);
            count += font_emit_text(&g_frame_arena, &g_font, zs, cx + (wp - tw) * 0.5f, sty,
                                    COL(th->text), 0, cby, (float)w, CLH);
        }

        // Statut a gauche.
        if (stat[0])
            count += font_emit_text(&g_frame_arena, &g_font, stat, content_x + 12.0f * sk, sty,
                                    COL(th->text_dim), content_x, cby, content_w, CLH);

        // BANDEAU DE PASTILLES : le portrait du dossier, la ou il n'y avait rien.
        //
        // Une pastille allumee MASQUE ce qui n'est pas de sa categorie ; les comptes, eux,
        // restent ceux du dossier entier (cf. scope_tally), pour qu'on sache ce qu'on a ecarte.
        if (!stat[0]) {
            {
                scope_tally(P);
                const int webp = g_web_ui;   // version web : des pastilles a la taille du reste
                float bx2 = content_x + (webp ? 14.0f : 12.0f) * sk, bh2 = (webp ? 28.0f : 20.0f) * g_dpi_scale;
                float by2 = cby + (CLH - bh2) * 0.5f;
                // Jamais sur le bloc de droite : a 62 % de la largeur au plus, et avant son bord
                // gauche (un panneau etroit -- apercu ouvert -- le ramene bien en deca).
                float lim = content_x + content_w * 0.62f;
                if (lim > box_x - 8.0f * sk) lim = box_x - 8.0f * sk;
                count += emit_scope_pills(th, P, bx2, by2, bh2, lim, webp, 1, content_x, cby, content_w, CLH, NULL);
            }
        }
        // Popup : COLLE TOUT A DROITE (bord droit aligne sur l'encadre) ; ouvre via Details OU "%".
        g_viewpop_rw = 240.0f * g_dpi_scale;
        if (viewpop_mem_w() > g_viewpop_rw) g_viewpop_rw = viewpop_mem_w();
        g_viewpop_rh = viewpop_total_h();
        g_viewpop_rx = (box_x + box_w) - g_viewpop_rw;
        g_viewpop_ry = cby - g_viewpop_rh;
        popup_place(&g_viewpop_rx, &g_viewpop_ry, g_viewpop_rw, g_viewpop_rh, (float)w, (float)h, -1.0f);
        {
            int ob = (g_mouse_x >= g_viewbtn_x && g_mouse_x < g_viewbtn_x + g_viewbtn_w &&
                      g_mouse_y >= g_viewbtn_y && g_mouse_y < g_viewbtn_y + g_viewbtn_h) || phov;
            int op = g_mouse_x >= g_viewpop_rx && g_mouse_x < g_viewpop_rx + g_viewpop_rw &&
                     g_mouse_y >= g_viewpop_ry && g_mouse_y < g_viewpop_ry + g_viewpop_rh;
            g_viewpop_show = ob || (g_viewpop_show && op) || g_vslider_drag;  // sticky + reste ouvert pendant le drag
        }

        const char *sc = NULL;
        if (P->search_mode && !P->search_done) sc = tr(STR_SEARCHING);
        else if (P->scanning)                sc = tr(STR_SCANNING);
        if (sc) {
            float scanw = font_text_width(&g_font, sc);
            count += font_emit_text(&g_frame_arena, &g_font, sc, clusterx - 16.0f - scanw, sty,
                                    COL(th->text_faint), 0, cby, (float)w, CLH);
        }
    }

    // 4ter) L'INSPECTOR (preview de la selection) : ses rects/image vont dans la bande
    // principale (sous les overlays), son texte en petite police part dans g_small_arena
    // (bande g_menu_font, dessinee apres -- meme schema que la liste et la sidebar).
    if (inspector_is_open())
        count += inspector_build_emit(th, w, h);

    // 5) Le menu contextuel, EN DERNIER. Son texte est rendu avec g_menu_font (plus petite) :
    // ses shapes sont marquees [g_menu_shape_start, +n) pour etre dessinees dans une passe a part.
    count = frame_count_at(count, 0);
    g_overlay_start = count;   // tout ce qui suit (menu + popups) est dessine APRES le texte de liste
    g_menu_shape_start = -1; g_menu_shape_n = 0;
    if (g_menu_open) {
        g_menu_shape_start = count;
        // Seule EXCEPTION a "une police, une bande" : le texte du menu est en petite police mais
        // vit dans l'arene de frame, dans sa plage [g_menu_shape_start, +n), que render_frame
        // dessine avec l'atlas de g_menu_font. Declaree ici, la ou la plage est definie.
        Arena *menu_band = g_menu_font.band;
        g_menu_font.band = &g_frame_arena;
        count += draw_context_menu(th, w, h);
        g_menu_font.band = menu_band;
        count = frame_count_at(count, 1);
        g_menu_shape_n = count - g_menu_shape_start;
    }

    count += netadd_draw(th, w, h);   // saisie d'un emplacement reseau

    // 5a-bis) Popup "retirer ce marque-page ?" (au-dessus de tout) : question + Oui / Annuler.
    count += saferename_draw(th, w, h);
    count += netlogin_draw(th, w, h);
    count += foldercmp_tray_draw(th, w, h);   // dossiers retenus pour une comparaison
    count += foldercmp_draw(th, w, h);        // ... et leur comparaison
    count += zipops_progress_draw(th, w, h);   // sous la carte de conflit : une question passe devant
    count += zipops_card_draw(th, w, h);
    count += copyui_draw(th, w, h);   // conflits et echecs des copies
    if (g_bm_confirm && g_bm_confirm_idx >= 0 && g_bm_confirm_idx < g_bm_n) {
        float px, py, pw, ph, ox, oy, ow, oh, ax, ay, aw, ah;
        bm_confirm_geom(w, h, &px, &py, &pw, &ph, &ox, &oy, &ow, &oh, &ax, &ay, &aw, &ah);
        count += push_card(&g_frame_arena, th, &CARD_POPUP, px, py, pw, ph, th->menu_bg, 1.0f,
                           0, 0, (float)w, (float)h);
        // Question.
        count += font_emit_text(&g_frame_arena, &g_font, tr(STR_BM_CONFIRM), px + 14.0f * g_dpi_scale, py + 14.0f * g_dpi_scale,
                                COL(th->text), px, py, pw, ph);
        // Bouton "Oui" (action principale) + "Annuler". Le clic souris est traite plus haut,
        // avant l'emission ; ici n'arrive que l'activation au CLAVIER (Entree / Espace sur le
        // bouton qui a le focus -- cf. WM_KEYDOWN).
        int ry = button_text(&g_frame_arena, &g_font, th, &BTN_PRIMARY, ox, oy, ow, oh, tr(STR_BM_YES),
                             0, 1.0f, 0, 0, (float)w, (float)h, &count, FOC_BM_YES);
        int rn = button_text(&g_frame_arena, &g_font, th, &BTN_SECONDARY, ax, ay, aw, ah, tr(STR_BM_CANCEL),
                             0, 1.0f, 0, 0, (float)w, (float)h, &count, FOC_BM_NO);
        if (ry & BTN_CLICKED) { bookmark_remove(g_bm_confirm_idx); settings_mark_dirty(); }
        if ((ry | rn) & BTN_CLICKED) { g_bm_confirm = 0; g_bm_confirm_idx = -1; focus_set(0); g_dirty = 1; }
        if ((ry | rn) & BTN_HOVERED) g_hover_link = 1;
    }

    // 5b) Popup "filtre par type", APRES le menu (donc au-dessus de tout sauf le drag).
    if (g_tfpop_open && g_tfpop_pane >= 0 && g_tab_used[g_tfpop_pane]) {
        Pane *tp = &g_tabs[g_tfpop_pane];
        int visN; float px, py, pw, ph;
        tfpop_geom(w, h, &visN, &px, &py, &pw, &ph);
        g_tfpop_rx = px; g_tfpop_ry = py; g_tfpop_rw = pw; g_tfpop_rh = ph;

        // Liste des types : barre de defilement (style CARTE) -- bornes, glisser, clic sur la
        // piste, avant les lignes ; case et compteur reculent de sa gouttiere.
        float listtop = py + TFPOP_PAD + TFPOP_HDR_H;
        float listbot = py + ph - TFPOP_PAD;
        scroll_layout(&g_tfpop_sv, &SCROLL_CARD, &g_tfpop_scroll, px, listtop, pw, listbot - listtop,
                      (float)visN * TFPOP_ROW_H);
        scroll_input(&g_tfpop_sv, &SCROLL_CARD);
        float gut = g_tfpop_sv.has_bar ? scroll_gutter(&SCROLL_CARD) : 0.0f;

        // Meme surface que TOUS les popups : th->menu_bg = #F8F8F8 (menu
        // colonnes, hamburger, dropdown filtre, menu d'onglet et infobulles y sont identiques).
        Color popbg = th->menu_bg;
        count += push_card(&g_frame_arena, th, &CARD_POPUP, px, py, pw, ph, popbg, 1.0f,
                           0, 0, (float)w, (float)h);

        // Libelles : gris fonce (poids visuel plus leger que le quasi-noir).
        Color lblc = { th->text.r * 0.55f + th->text_dim.r * 0.45f,
                       th->text.g * 0.55f + th->text_dim.g * 0.45f,
                       th->text.b * 0.55f + th->text_dim.b * 0.45f, 1.0f };

        // --- Ligne du haut : loupe + champ (fond blanc du popup, SANS cadre) + 2 cases + croix ---
        const float k = g_dpi_scale;
        TfHdr hg = tfpop_hdr(px, py, pw);
        float bsz = hg.bsz, closew = hg.closew, closex = hg.closex, desx = hg.desx, selx = hg.selx;
        float hdr_cy = py + TFPOP_PAD + TFPOP_HDR_H * 0.5f;
        float btn_y  = hg.btn_y, fld_x = hg.fld_x, fld_r = hg.fld_r;
        // Survol du champ -> curseur I-beam (signale une zone de saisie, sans cadre).
        if (g_mouse_x >= fld_x && g_mouse_x < fld_r &&
            g_mouse_y >= py + TFPOP_PAD && g_mouse_y < py + TFPOP_PAD + TFPOP_HDR_H)
            g_hover_text = 1;
        {
            float msz = hg.msz, mx = fld_x, my = hdr_cy - TFPOP_HDR_H * 0.5f;
            count += font_emit_icon_sized(&g_frame_arena, &g_font, ICON_M_SEARCH, mx, my, msz + 4.0f * k, TFPOP_HDR_H, msz,
                                          COL(th->text_faint), px, py, pw, ph);
            float tx = hg.tx;
            // Glissement en cours (bouton maintenu apres un clic/double-clic dans le champ).
            if (g_tfpop_ef.drag) ef_drag_to(&g_tfpop_ef, &g_font, g_tfpop_search, (float)g_mouse_x - tx);
            // Texte (ou invite), selection et curseur : le champ est toujours actif tant que le
            // popup est ouvert.
            char phs[64]; snprintf(phs, sizeof(phs), tr(STR_TFILTER_PLACEHOLDER), g_tfpop_n);
            field_text(&g_frame_arena, &g_font, th, &g_tfpop_ef, g_tfpop_search, phs, tx, my, fld_r - tx,
                       TFPOP_HDR_H, FIELD_FOCUS, 1.0f, px, py, pw, ph, &count);
        }
        // Boutons a ETAT : "tout cocher" actif si tout n'est pas deja coche ; "tout decocher"
        // actif si quelque chose est coche. Desactive = grise + pas de survol. Actif = anneau
        // au repos, FOND BLEU au survol.
        int sel_en = tp->tfilter_shown_n < g_tfpop_n;   // reste des types a cocher
        int des_en = tp->tfilter_shown_n > 0;           // quelque chose a decocher
        float hpad = hg.hpad;                           // le fond bleu de survol DEBORDE le bouton
        // Dessine un bouton d'en-tete (case ✓/✕) avec son etat : grise si !en, anneau au repos,
        // fond bleu agrandi au survol (si actif).
        #define TFPOP_HDR_BTN(BX, EN, CP)                                                          \
            do {                                                                                  \
                int _hov = (EN) && g_mouse_x >= (BX) - hpad && g_mouse_x < (BX) + bsz + hpad &&    \
                           g_mouse_y >= btn_y - hpad && g_mouse_y < btn_y + bsz + hpad;            \
                if (_hov) { g_hover_link = 1;                                                      \
                    count += push_rect(&g_frame_arena, (BX) - hpad, btn_y - hpad,                  \
                                       bsz + 2.0f*hpad, bsz + 2.0f*hpad, COL(th->accent_dim), 6 * k, \
                                       px, py, pw, ph);                                            \
                } else {                                                                          \
                    Color _ring = th->text_faint; _ring.a = (EN) ? 0.55f : 0.20f;                 \
                    count += push_rect(&g_frame_arena, (BX), btn_y, bsz, bsz, COL(_ring), 4 * k, px, py, pw, ph); \
                    count += push_rect(&g_frame_arena, (BX) + 1.5f * k, btn_y + 1.5f * k, bsz - 3.0f * k, bsz - 3.0f * k, \
                                       COL(popbg), 3 * k, px, py, pw, ph);                             \
                }                                                                                 \
                Color _gl = (EN) ? th->text_dim : th->text_faint;                                 \
                if (!(EN)) _gl.a = 0.40f;                                                          \
                count += font_emit_icon_sized(&g_frame_arena, &g_font, (CP), (BX), btn_y, bsz, bsz, 9.0f * k, \
                                              COL(_gl), px, py, pw, ph);                           \
            } while (0)
        TFPOP_HDR_BTN(selx, sel_en, ICON_CHECK);    // tout cocher
        TFPOP_HDR_BTN(desx, des_en, ICON_CANCEL);   // tout decocher
        #undef TFPOP_HDR_BTN
        // Fermer : croix, avec le meme fond bleu agrandi au survol que les autres boutons.
        { int hov = g_mouse_x >= closex - hpad && g_mouse_x < closex + closew + hpad &&
                    g_mouse_y >= btn_y - hpad && g_mouse_y < btn_y + bsz + hpad;
          if (hov) { g_hover_link = 1;
              count += push_rect(&g_frame_arena, closex - hpad, btn_y - hpad, closew + 2.0f*hpad, bsz + 2.0f*hpad,
                                 COL(th->accent_dim), 6 * k, px, py, pw, ph); }
          count += font_emit_icon_sized(&g_frame_arena, &g_font, ICON_CLOSE, closex, btn_y, closew, bsz, 11.0f * k,
                                        COL(th->text_dim), px, py, pw, ph); }

        // Demarcation entre le champ et la liste.
        { Color sep = th->text_faint; sep.a = 0.20f;
          count += push_rect(&g_frame_arena, px + 6.0f * k, py + TFPOP_PAD + TFPOP_HDR_H - 1.0f,
                             pw - 12.0f * k, 1.0f, COL(sep), 0, 0, 0, (float)w, (float)h); }

        // --- Lignes de types ---
        float cbx = px + pw - 14.0f * k - 16.0f * k - gut;   // case a cocher (16 px), 14 px de marge a droite
        float lx  = px + (12.0f + 18.0f + 9.0f) * k;   // debut du libelle (apres l'icone 18 px)
        int vis[TFPOP_MAX]; int vn = tfpop_visible(vis, TFPOP_MAX);
        for (int r = 0; r < vn; r++) {
            float ry = listtop - g_tfpop_scroll + (float)r * TFPOP_ROW_H;
            if (ry + TFPOP_ROW_H <= listtop || ry >= listbot) continue;   // hors zone visible
            TFType *t = &g_tfpop[vis[r]];
            int rhov = !scroll_is_dragging(&g_tfpop_sv) &&
                       g_mouse_x >= px && g_mouse_x < px + pw - gut &&
                       g_mouse_y >= ry && g_mouse_y < ry + TFPOP_ROW_H &&
                       g_mouse_y >= listtop && g_mouse_y < listbot;
            // Survol : bande bleu clair pleine largeur (comme la selection de la liste).
            if (rhov)
                count += push_rect(&g_frame_arena, px + 3.0f * k, ry, pw - 6.0f * k - gut, TFPOP_ROW_H,
                                   COL(th->accent_dim), 4 * k, px, listtop, pw, listbot - listtop);
            // Icone reelle du type.
            float u0, v0, u1, v1;
            icons_get(t->is_dir ? "" : t->repr, t->is_dir, 0, &u0, &v0, &u1, &v1);
            count += push_icon(&g_frame_arena, px + 12.0f * k, ry + (TFPOP_ROW_H - 18.0f * k) * 0.5f, 18.0f * k,
                               u0, v0, u1, v1, px, listtop, pw, listbot - listtop);
            float lty = ry + (TFPOP_ROW_H - g_font.line_height) * 0.5f;
            // Compteur dans sa colonne (aligne a droite, ecart net avant la case).
            char cnt[16]; snprintf(cnt, sizeof(cnt), "%d", t->count);
            float cntw = font_text_width(&g_font, cnt);
            float cnt_right = cbx - 16.0f * k;
            float lblw = (cnt_right - cntw - 10.0f * k) - lx; if (lblw < 10.0f * k) lblw = 10.0f * k;
            count += font_emit_text(&g_frame_arena, &g_font, t->label, lx, lty, COL(lblc),
                                    px, listtop, lblw, listbot - listtop);
            count += font_emit_text(&g_frame_arena, &g_font, cnt, cnt_right - cntw, lty, COL(th->text_faint),
                                    px, listtop, pw, listbot - listtop);
            // Case a cocher (cochee = type affiche).
            count += push_checkbox(&g_font, cbx, ry + (TFPOP_ROW_H - 16.0f * k) * 0.5f, 16.0f * k,
                                   type_label_shown(tp, t->label), th, px, listtop, pw, listbot - listtop);
        }
        scroll_draw(&g_frame_arena, th, &SCROLL_CARD, &g_tfpop_sv, 1.0f, px, listtop, pw, listbot - listtop, &count);
    }

    // 5c) Popup "taille d'affichage" : boutons de mode (gauche) + slider de TAILLE (droite, rond glissant).
    if (g_viewpop_show) {
        float px = g_viewpop_rx, py = g_viewpop_ry, pw = g_viewpop_rw, ph = g_viewpop_rh;
        int pop_clicked = (g_click || g_dblclick);   // capture AVANT que les boutons/slider le consomment
        count += push_card(&g_frame_arena, th, &CARD_POPUP, px, py, pw, ph, th->menu_bg, 1.0f,
                           0, 0, (float)w, (float)h);

        // Couleurs : bleu de SURVOL de la liste (bouton actif + rond), + bleu de remplissage (jauge).
        float hb = 0.20f;
        Color hovfill = { th->panel.r * (1.0f - hb) + th->hover.r * hb,
                          th->panel.g * (1.0f - hb) + th->hover.g * hb,
                          th->panel.b * (1.0f - hb) + th->hover.b * hb, 1.0f };
        Color hovedge = th->accent; hovedge.a = 0.40f;
        float fk = 0.32f;
        Color fillblue = { th->accent.r + (1.0f - th->accent.r) * fk,
                           th->accent.g + (1.0f - th->accent.g) * fk,
                           th->accent.b + (1.0f - th->accent.b) * fk, 1.0f };

        // Axe du slider (a droite) : t0 = haut (100%), t1 = bas (0%).
        float sx = px + pw - 20.0f;
        float t0 = py + VIEWPOP_PAD, t1 = py + ph - VIEWPOP_PAD - VIEWPOP_EXTRA;
        g_vslider_y0 = t0; g_vslider_y1 = t1;
        int nearest = viewpop_nearest(P->view_zoom);    // bouton "actif" = % le plus proche du zoom

        // --- Boutons FINS, positionnes a LEUR % le long du slider ---
        float rowx = px + 6.0f, roww = (sx - 16.0f) - rowx;
        for (int r = 0; r < 6; r++) {
            float cy = t1 - (float)VIEWPOP_PCT[r] / 100.0f * (t1 - t0);   // hauteur = son %
            float ry = cy - VIEWPOP_BTNH * 0.5f;
            int is_sel = (r == nearest) && !P->miller;
            int rhov = g_mouse_x >= rowx && g_mouse_x < rowx + roww &&
                       g_mouse_y >= ry && g_mouse_y < ry + VIEWPOP_BTNH;
            // (pas de curseur "main" sur les boutons : on garde la fleche normale)
            if (is_sel) {                               // actif -> bleu de survol de la liste
                count += push_rect_outlined(&g_frame_arena, rowx, ry, roww, VIEWPOP_BTNH, hovedge, hovfill, 6, 0, 0, (float)w, (float)h);
            } else if (rhov) {                          // survol -> voile leger
                count += push_rect(&g_frame_arena, rowx, ry, roww, VIEWPOP_BTNH, COL(th->hover), 6, 0, 0, (float)w, (float)h);
            }
            // clic sur un bouton -> lance SA commande (meme action que le raccourci clavier)
            if (rhov && (g_click || g_dblclick)) { g_commands[r].run(g_commands[r].arg); g_click = 0; }

            float icx = rowx + 6.0f;
            count += font_emit_icon_sized(&g_frame_arena, &g_font, VIEWPOP_ICON[r], icx, ry, 20.0f, VIEWPOP_BTNH, 16.0f,
                                          COL(th->text_dim), px, py, pw, ph);
            float lx  = icx + 20.0f + 8.0f;
            float lty = ry + (VIEWPOP_BTNH - g_font.line_height) * 0.5f;
            count += font_emit_text(&g_frame_arena, &g_font, tr(VIEWPOP_STR[r]), lx, lty, COL(th->text), px, py, pw, ph);
        }

        // --- CASCADE : une ligne a part, sous le curseur (ce n'est pas une taille) ---
        {
            float ry = py + ph - VIEWPOP_EXTRA + 4.0f * g_dpi_scale;
            float mrw = (px + pw - 6.0f) - rowx;
            count += push_rect(&g_frame_arena, rowx, ry - 6.0f * g_dpi_scale, mrw, 1.0f, COL(th->separator), 0, px, py, pw, ph);
            int mhov = g_mouse_x >= rowx && g_mouse_x < rowx + mrw && g_mouse_y >= ry && g_mouse_y < ry + VIEWPOP_BTNH;
            if (P->miller) {
                count += push_rect_outlined(&g_frame_arena, rowx, ry, mrw, VIEWPOP_BTNH, hovedge, hovfill, 6, 0, 0, (float)w, (float)h);
            } else if (mhov) {
                count += push_rect(&g_frame_arena, rowx, ry, mrw, VIEWPOP_BTNH, COL(th->hover), 6, 0, 0, (float)w, (float)h);
            }
            if (mhov && (g_click || g_dblclick)) { P->miller = !P->miller; g_click = 0; g_dblclick = 0; g_dirty = 1; }
            float icx = rowx + 6.0f;
            count += font_emit_icon_sized(&g_frame_arena, &g_font, ICON_VIEWCOL, icx, ry, 20.0f, VIEWPOP_BTNH, 16.0f,
                                          COL(th->text_dim), px, py, pw, ph);
            count += font_emit_text(&g_frame_arena, &g_font, tr(STR_VIEW_MILLER), icx + 28.0f,
                                    ry + (VIEWPOP_BTNH - g_font.line_height) * 0.5f, COL(th->text), px, py, pw, ph);
        }

        // --- MEMOIRE de la vue (la vue de chaque dossier est retenue d'elle-meme) ---
        //   ce dossier et ses sous-dossiers : interrupteur (sa vue vaut pour toute la descendance)
        //   par defaut : la vue courante devient celle des dossiers qui n'en ont pas
        //   effacer le defaut : seulement s'il y en a un
        {
            float mrw = (px + pw - 6.0f) - rowx;
            float y0  = py + ph - VIEWPOP_EXTRA + 4.0f * g_dpi_scale + VIEWPOP_CASCADE_H;
            count += push_rect(&g_frame_arena, rowx, y0 - 6.0f * g_dpi_scale, mrw, 1.0f, COL(th->separator), 0, px, py, pw, ph);
            int own = folderview_find(P->dir);
            FolderView cur; fv_from_pane(P, &cur);
            for (int r = 0; r < viewpop_mem_rows(); r++) {
                float ry = y0 + (float)r * VIEWPOP_MEMROW_H;
                int on = (r == 0) ? (own >= 0 && g_fv[own].scope == FV_SCOPE_TREE)
                       : (r == 1) ? (g_fv_default_on && fv_same(&cur, &g_fv_default)) : 0;
                int rh = g_mouse_x >= rowx && g_mouse_x < rowx + mrw && g_mouse_y >= ry && g_mouse_y < ry + VIEWPOP_BTNH;
                if (on)
                    count += push_rect_outlined(&g_frame_arena, rowx, ry, mrw, VIEWPOP_BTNH, hovedge, hovfill, 6, 0, 0, (float)w, (float)h);
                else if (rh)
                    count += push_rect(&g_frame_arena, rowx, ry, mrw, VIEWPOP_BTNH, COL(th->hover), 6, 0, 0, (float)w, (float)h);
                if (rh && (g_click || g_dblclick)) {
                    if (r == 0) {          // la portee bascule ; la vue retenue reste celle du dossier
                        cur.scope = on ? FV_SCOPE_FOLDER : FV_SCOPE_TREE;
                        folderview_set(P->dir, &cur);
                    } else if (r == 1) {   // la vue courante devient la vue par defaut
                        g_fv_default = cur; g_fv_default.scope = FV_SCOPE_FOLDER; g_fv_default_on = 1;
                    } else {               // retirer la REGLE, pas "revenir a Details"
                        g_fv_default_on = 0;
                    }
                    settings_mark_dirty();
                    g_click = 0; g_dblclick = 0; g_dirty = 1;
                }
                float icx = rowx + 6.0f;
                unsigned ic = (r == 0) ? ICON_BFOLDER : (r == 1) ? ICON_MONITOR : ICON_CANCEL;
                count += font_emit_icon_sized(&g_frame_arena, &g_font, ic, icx, ry, 20.0f, VIEWPOP_BTNH, 16.0f,
                                              COL(th->text_dim), px, py, pw, ph);
                count += font_emit_text(&g_frame_arena, &g_font, tr(VIEWMEM_STR[r]), icx + 28.0f,
                                        ry + (VIEWPOP_BTNH - g_font.line_height) * 0.5f, COL(th->text), px, py, pw, ph);
            }
        }

        // --- Slider : piste EPAISSE + jauge bleue sous le rond + GROS rond glissant ---
        {
            float tw = 8.0f;
            Color line = th->text_faint; line.a = 0.35f;
            count += push_rect(&g_frame_arena, sx - tw * 0.5f, t0, tw, t1 - t0, COL(line), tw * 0.5f, 0, 0, (float)w, (float)h);
            int over = g_mouse_x >= sx - 14.0f && g_mouse_x < sx + 14.0f &&
                       g_mouse_y >= t0 - 12.0f && g_mouse_y < t1 + 12.0f;
            // (pas de curseur "main" sur le slider non plus : fleche normale)
            if (over && g_click) {
                g_vslider_drag = 1; g_click = 0;
                float z = (t1 - (float)g_mouse_y) / (t1 - t0);
                if (z < 0.0f) z = 0.0f; if (z > 1.0f) z = 1.0f;
                P->view_zoom = (int)(z * 100.0f + 0.5f);
                P->miller = 0;
            }
            float z = (float)P->view_zoom / 100.0f;
            float ky = t1 - z * (t1 - t0), kr = 12.0f;
            if (t1 - ky > 1.0f)
                count += push_rect(&g_frame_arena, sx - tw * 0.5f, ky, tw, t1 - ky, COL(fillblue), tw * 0.5f, 0, 0, (float)w, (float)h);
            count += push_rect(&g_frame_arena, sx - kr, ky - kr, 2.0f * kr, 2.0f * kr, COL(hovedge), kr, 0, 0, (float)w, (float)h);
            count += push_rect(&g_frame_arena, sx - kr + 1.0f, ky - kr + 1.0f, 2.0f * kr - 2.0f, 2.0f * kr - 2.0f,
                               COL(hovfill), kr - 1.0f, 0, 0, (float)w, (float)h);
        }

        // --- Infobulle du bouton vise (libelle + raccourci), via le service commun ---
        {
            // Bouton vise = le plus proche, tant que la souris est A <= TIP_TOL px du rectangle d'un
            // bouton. Ainsi : passer entre boutons PROCHES (Details/Liste/Colonnes/Moyennes, ~5 px
            // d'ecart) garde le tooltip (il suit) ; mais s'eloigner (l'espace ~10 px vers le tooltip,
            // ou les grands ecarts) le fait DISPARAITRE. Pas de saut (on prend le rect le plus proche).
            const float TIP_TOL = 4.0f;
            int hov = -1; float best = TIP_TOL + 1.0f;
            if (g_mouse_x >= rowx && g_mouse_x < rowx + roww) {
                for (int r = 0; r < 6; r++) {
                    float cyr = t1 - (float)VIEWPOP_PCT[r] / 100.0f * (t1 - t0);
                    float top = cyr - VIEWPOP_BTNH * 0.5f, bot = cyr + VIEWPOP_BTNH * 0.5f;
                    float d = (g_mouse_y < top) ? (top - g_mouse_y) : (g_mouse_y > bot) ? (g_mouse_y - bot) : 0.0f;
                    if (d <= TIP_TOL && d < best) { best = d; hov = r; }
                }
            }
            if (!pop_clicked && hov >= 0) {
                float cyr  = t1 - (float)VIEWPOP_PCT[hov] / 100.0f * (t1 - t0);
                float btop = cyr - VIEWPOP_BTNH * 0.5f;
                // AU-DESSUS du bouton, avec un espace : la carte ne doit pas recouvrir ce qu'elle
                // decrit. L'ancrage horizontal suit la colonne de boutons, pas la souris.
                if (tooltip_hover(g_commands[hov].id, rowx, btop - 10.0f, TT_ABOVE)) {
                    char sc[40]; command_shortcut(&g_commands[hov], sc, sizeof(sc));
                    tooltip_cmd("", tr(g_commands[hov].label), sc, NULL);
                }
            }
        }
    }

    // 6) Drag d'un onglet OU d'un panneau : zone de depot illuminee + fantome.
    if (g_drag_tab >= 0 || g_pdrag_active) {
        PaneNode *src = g_pdrag_active ? g_pdrag_leaf : NULL;   // panneau glisse (sinon onglet)
        PaneNode *tgt = leaf_at(g_root, g_mouse_x, g_mouse_y);
        int z = tgt ? ui_drop_zone(tgt->x, tgt->y, tgt->w, tgt->h,
                                   (float)g_mouse_x, (float)g_mouse_y, 0.30f) : DZ_CENTER;
        if (tgt && g_mouse_y < tgt->y + LEAF_TAB_H) z = DZ_CENTER;   // sur la barre = ajouter ici
        // On masque l'apercu seulement pour "panneau lache sur lui-meme au centre" (no-op).
        if (tgt && !(src && tgt == src && z == DZ_CENTER)) {
            float zx = tgt->x, zy = tgt->y, zw = tgt->w, zh = tgt->h;
            if      (z == DZ_LEFT)   { zw = tgt->w * 0.5f; }
            else if (z == DZ_RIGHT)  { zx = tgt->x + tgt->w * 0.5f; zw = tgt->w * 0.5f; }
            else if (z == DZ_TOP)    { zh = tgt->h * 0.5f; }
            else if (z == DZ_BOTTOM) { zy = tgt->y + tgt->h * 0.5f; zh = tgt->h * 0.5f; }
            Color hl = th->accent; hl.a = 0.35f;   // voile translucide
            count += push_rect(&g_frame_arena, zx, zy, zw, zh, COL(hl), 6, 0, 0, (float)w, (float)h);
        }
        // Fantome : libelle pres de la souris (onglet glisse, ou onglet actif du panneau).
        int gtab = src ? src->tabs[src->active] : g_drag_tab;
        char glbl[200]; tab_label_full(gtab, glbl, sizeof(glbl));
        float gw  = font_text_width(&g_font, glbl) + 16.0f;
        float gxx = (float)g_mouse_x + 12.0f, gyy = (float)g_mouse_y + 12.0f;
        float gh  = g_font.line_height + 8.0f;
        count += push_rect(&g_frame_arena, gxx, gyy, gw, gh, COL(th->menu_bg), 4, 0, 0, (float)w, (float)h);
        count += font_emit_text(&g_frame_arena, &g_font, glbl, gxx + 8.0f, gyy + 4.0f,
                                COL(th->text), gxx, gyy, gw, gh);
    }

    g_mouse_x = save_mx; g_mouse_y = save_my;   // les popups (ci-dessous) voient la vraie souris

    count += draw_histpop(th, w, h);
    draw_grepop(th, w, h);   // bande petite police, comptee a part (comme la palette)

    // Dropdown du fil d'Ariane : bande petite police, au-dessus du contenu.
    draw_bcpop(th, w, h);

    // Popup SELECTEUR D'ONGLET (4e bouton) : meme bande petite police, dessine au-dessus de tout.
    // Bord droit aligne sur la pastille de survol du chevron (= w - 3*WINBTN_W - 7*dpi).
    tabsw_draw(th, w, h, (float)w - 3.0f * WINBTN_W - 7.0f * g_dpi_scale);

    // Popup du hamburger (menu d'application) : dessine dans la bande petite police (comptee
    // a part) -> on N'AJOUTE PAS a count. Dessine apres la liste/sidebar -> au-dessus d'elles.
    draw_hamburger_popup(th, w, h);

    // Popup "Aller a..." (Go To) : dessine dans g_small_arena/g_menu_font (meme taille que la
    // liste fichiers/dossiers) -> bande auto-comptee, on N'AJOUTE PAS a count. Apres la liste.
    static PopupGhost gh_goto, gh_cmd, gh_opt;   // leur image qui s'efface apres la fermeture
    size_t gm = g_small_arena.pos;
    draw_goto_popup(th, w, h);
    popup_open_apply(&g_small_arena, gm, w, h);
    popup_ghost(&gh_goto, &g_small_arena, gm, w, h, g_menu_font.flushes);
    {   // menu du bouton "Nouveau" de la version web
        int pick;
        webui_draw_new(th, w, h, &pick);
        if (pick == 1) command_app_action(CMDA_NEW_FOLDER);
        else if (pick == 2 && !P->search_mode && !(P->dir[0] == ':' && P->dir[1] == ':')) g_new_request = 2;
        if (pick) g_dirty = 1;
    }
    gm = g_small_arena.pos;
    draw_cmd_popup(th, w, h);   // palette de commandes (meme bande/police)
    popup_open_apply(&g_small_arena, gm, w, h);
    popup_ghost(&gh_cmd, &g_small_arena, gm, w, h, g_menu_font.flushes);
    gm = g_small_arena.pos;
    draw_options_popup(th, w, h);   // reglages persistants (hamburger -> Options, Ctrl+,)
    popup_open_apply(&g_small_arena, gm, w, h);
    popup_ghost(&gh_opt, &g_small_arena, gm, w, h, g_menu_font.flushes);
    ctxedit_draw(th, w, h);         // editeur du menu d'un element (meme bande que les Options)
    draw_tabmenu(th, w, h);         // menu contextuel des onglets (clic droit sur la bande)
    draw_colrm(th, w, h);           // menu du clic droit sur une collection de la barre
    draw_rdropmenu(th, w, h);       // menu du drag droit (Copier ici / Deplacer ici / Annuler)
    draw_colmenu(th, w, h);         // menu clic-droit d'un en-tete de colonne

    if (g_icongrid) draw_icon_grid(th, w, h);   // DEBUG : grille d'icones par-dessus tout (F10)

    // Sur un popup (menu hamburger / Go To / Commandes), le curseur reste STANDARD : ces overlays
    // couvrent la sidebar/liste dont la detection de survol a (a tort) pose g_hover_link.
    if (popup_over()) g_hover_link = 0;

    // Badge du DRAG-AND-DROP : suit le curseur ; dit l'action (Deplacer/Copier/Ranger vers X)
    // et, apres un spring, les touches de sortie (Ret. arr. = defaire, Echap = tout annuler).
    //
    // Il vit dans la PASSE LA PLUS HAUTE (arene principale, apres g_overlay_start, grande police)
    // et non dans la bande petite police : celle-ci est dessinee AVANT les popups tardifs --
    // colonne des collections, historique, cadenas -- et un glissement qui passe dessus voyait
    // son badge disparaitre sous eux. Un badge qui suit le curseur doit etre au-dessus de tout.
    // Consequence : chaque forme est COMPTEE (count +=), comme tout ce qui va dans cette arene.
    int spring_pending = (g_dnd_active && g_spring_frac > 0.02f && g_spring_cand[0] &&
                          _stricmp(g_spring_cand, g_dnd_target) == 0);
    if (g_dnd_active && (g_dnd_effect > 0 || g_drag_springs > 0 || spring_pending)) {
        Font *bfnt = &g_font;
        float bdpi = g_dpi_scale, blh = bfnt->line_height;
        char l1[320] = "", l2[320] = "";
        if (g_dnd_effect > 0 && g_dnd_target[0] && (g_dnd_target[0] != ':' || g_dnd_effect == 3)) {
            char nm[260]; dnd_disp_name(g_dnd_target, nm, sizeof(nm));
            snprintf(l1, sizeof(l1), tr(g_dnd_effect == 3 ? STR_DND_ADD_TO :
                                         g_dnd_effect == 2 ? STR_DND_MOVE_TO : STR_DND_COPY_TO), nm);
        }
        // Attente sur le bouton <- : annoncer OU on reviendra (sommet de l'historique).
        if (!l1[0] && spring_pending && strcmp(g_spring_cand, "::back") == 0) {
            PaneNode *bl = g_root ? leaf_at(g_root, (int)g_dnd_px, (int)g_dnd_py) : NULL;
            if (bl && bl->kind == NODE_LEAF && bl->ntabs > 0) {
                Pane *bp = &g_tabs[bl->tabs[bl->active]];
                if (bp->back_n > 0) {
                    char nm[260]; dnd_disp_name(bp->back[bp->back_n - 1], nm, sizeof(nm));
                    snprintf(l1, sizeof(l1), tr(STR_DND_BACK_TO), nm);
                }
            }
        }
        if (g_drag_springs > 0) {
            int fi = (g_drag_springs <= 8 ? g_drag_springs : 8) - 1;
            char nm[260]; dnd_disp_name(g_spring_from[fi], nm, sizeof(nm));
            snprintf(l2, sizeof(l2), tr(STR_DND_BACK_TO), nm);
        }
        if (l1[0] || l2[0]) {
            const char *kb = tr(STR_DND_KEY_BACK), *ke = tr(STR_DND_KEY_ESC), *kc = tr(STR_DND_CANCEL);
            float cappad = 14.0f * bdpi, kgap = 6.0f * bdpi, ksep = 14.0f * bdpi;
            float bw1 = l1[0] ? font_text_width(bfnt, l1) : 0.0f;
            float bw2 = l2[0] ? (font_text_width(bfnt, kb) + cappad) + kgap + font_text_width(bfnt, l2)
                              + ksep + (font_text_width(bfnt, ke) + cappad) + kgap + font_text_width(bfnt, kc)
                              : 0.0f;
            float padx3 = 11.0f * bdpi, pady3 = 7.0f * bdpi, lgap = 5.0f * bdpi;
            int   rows3 = (l1[0] ? 1 : 0) + (l2[0] ? 1 : 0);
            float bw3 = (bw1 > bw2 ? bw1 : bw2) + 2.0f * padx3;
            float bh3 = 2.0f * pady3 + (float)rows3 * blh + (float)(rows3 - 1) * lgap
                      + (l2[0] ? 4.0f * bdpi : 0.0f)
                      + (spring_pending ? 8.0f * bdpi : 0.0f);   // place pour la barre de progression
            // Sous-droite du curseur (comme le natif) ; bascule au-dessus s'il n'y a pas la place.
            float bx3 = g_dnd_px + 18.0f * bdpi, by3 = g_dnd_py + 24.0f * bdpi;
            if (bx3 + bw3 > (float)w - 6.0f) bx3 = (float)w - 6.0f - bw3;
            if (by3 + bh3 > (float)h - 6.0f) by3 = g_dnd_py - 12.0f * bdpi - bh3;
            if (bx3 < 6.0f) bx3 = 6.0f;
            if (by3 < 6.0f) by3 = 6.0f;
            Color bb3 = { th->text_faint.r * 0.36f + th->panel.r * 0.64f,   // meme hairline que partout
                          th->text_faint.g * 0.36f + th->panel.g * 0.64f,
                          th->text_faint.b * 0.36f + th->panel.b * 0.64f, 1.0f };
            count += push_rect(&g_frame_arena, bx3, by3, bw3, bh3, COL(bb3), 9.0f, 0, 0, (float)w, (float)h);
            count += push_rect(&g_frame_arena, bx3 + 1.0f, by3 + 1.0f, bw3 - 2.0f, bh3 - 2.0f,
                      COL(th->menu_bg), 8.0f, 0, 0, (float)w, (float)h);
            float ty3 = by3 + pady3;
            if (l1[0]) {
                count += font_emit_text(&g_frame_arena, bfnt, l1, bx3 + padx3, ty3, COL(th->text),
                               0, 0, (float)w, (float)h);
                ty3 += blh + lgap;
            }
            if (l2[0]) {
                float cy3 = ty3 + 2.0f * bdpi + blh * 0.5f;
                float cx3 = bx3 + padx3;
                float kw = font_text_width(bfnt, kb) + cappad;
                draw_keycap_top(&count, kb, cx3 + kw, cy3, 0, th, 0, 0, (float)w, (float)h);
                cx3 += kw + kgap;
                count += font_emit_text(&g_frame_arena, bfnt, l2, cx3, cy3 - blh * 0.5f, COL(th->text_dim),
                               0, 0, (float)w, (float)h);
                cx3 += font_text_width(bfnt, l2) + ksep;
                kw = font_text_width(bfnt, ke) + cappad;
                draw_keycap_top(&count, ke, cx3 + kw, cy3, 0, th, 0, 0, (float)w, (float)h);
                cx3 += kw + kgap;
                count += font_emit_text(&g_frame_arena, bfnt, kc, cx3, cy3 - blh * 0.5f, COL(th->text_dim),
                               0, 0, (float)w, (float)h);
            }
            // Barre de progression du SPRING (signal principal : fond blanc garanti, la ou
            // le user regarde). Piste grise + remplissage accent 0 -> 100 %.
            if (spring_pending) {
                float pbh = 3.0f * bdpi;
                float pbx = bx3 + padx3, pbw = bw3 - 2.0f * padx3;
                float pby = by3 + bh3 - pady3 - pbh + 2.0f * bdpi;
                Color ptrk = th->text_faint; ptrk.a = 0.25f;
                count += push_rect(&g_frame_arena, pbx, pby, pbw, pbh, COL(ptrk), pbh * 0.5f,
                          0, 0, (float)w, (float)h);
                float pfw = pbw * g_spring_frac; if (pfw < pbh) pfw = pbh;
                count += push_rect(&g_frame_arena, pbx, pby, pfw, pbh, COL(th->accent), pbh * 0.5f,
                          0, 0, (float)w, (float)h);
            }
        }
    }

    // (L'infobulle de la barre laterale est passee au service commun : voir app/tooltip.c. Elle
    //  est desormais DECLAREE la ou la ligne est dessinee, et rendue avec toutes les autres.)

    // TOAST : message ephemere (bas centre), fondu sur la fin de vie.
    if (g_toast_text[0]) {
        double age = now_ms() - g_toast_t0;
        const double life = 2600.0, fade = 350.0;
        if (age >= life) {
            g_toast_text[0] = 0;
        } else {
            float a3 = (age > life - fade) ? (float)((life - age) / fade) : 1.0f;
            Font *tf = &g_menu_font;
            float tw3 = font_text_width(tf, g_toast_text);
            float th4 = tf->line_height + 14.0f * g_dpi_scale;
            float tw4 = tw3 + 28.0f * g_dpi_scale;
            float tx3 = ((float)w - tw4) * 0.5f;
            float ty4 = (float)h - th4 - 46.0f * g_dpi_scale;
            // Meme habillage que le badge DnD : hairline + fond panel (bande g_small_arena,
            // dessinee au-dessus de tout -> pas de count +=).
            Color bb4 = { th->text_faint.r * 0.36f + th->panel.r * 0.64f,
                          th->text_faint.g * 0.36f + th->panel.g * 0.64f,
                          th->text_faint.b * 0.36f + th->panel.b * 0.64f, a3 };
            Color pn4 = th->panel; pn4.a = a3;
            Color tc4 = th->text;  tc4.a = a3;
            push_rect(&g_small_arena, tx3, ty4, tw4, th4, COL(bb4), th4 * 0.5f, 0, 0, (float)w, (float)h);
            push_rect(&g_small_arena, tx3 + 1.0f, ty4 + 1.0f, tw4 - 2.0f, th4 - 2.0f,
                      COL(pn4), th4 * 0.5f - 1.0f, 0, 0, (float)w, (float)h);
            font_emit_text(&g_small_arena, tf, g_toast_text, tx3 + 14.0f * g_dpi_scale,
                           ty4 + (th4 - tf->line_height) * 0.5f, COL(tc4), 0, 0, (float)w, (float)h);
            g_dirty = 1;   // continue de redessiner jusqu'a expiration (fondu)
        }
    }

    // Touche MENU restante : pas de selection (req 2) ou ligne introuvable (req 1) ->
    // menu de FOND du panneau focalise, ancre en haut de sa liste.
    if (g_appsmenu_req) {
        g_appsmenu_req = 0;
        if (!P->is_thispc) {
            menu_open_for_bg(w, h);
            if (g_focus_leaf)
                menu_place(g_focus_leaf->x + 80.0f, g_focus_leaf->y + LEAF_TAB_H + 60.0f, w, h);
            g_dirty = 1;
        }
    }

    // DEBUG : profil de la frame (F11). Emis en TOUTE FIN du tampon de frame, donc dans la
    // bande dessinee en dernier avec l'atlas de la grande police -- au-dessus de tout, et avec
    // le bon atlas. Un texte pousse ici dans le petit tampon sortirait avec les mauvaises UV.
    //
    // Les chiffres sont ceux de la frame PRECEDENTE : les phases de la frame courante ne sont
    // closes qu'apres la presentation, bien apres ce dessin. A 60 im/s l'ecart est invisible.
    if (g_prof_show) {
        Font *pf   = &g_font;
        float pad  = 9.0f * g_dpi_scale;
        float lh   = pf->line_height;
        float pw   = 250.0f * g_dpi_scale;
        float ph   = lh * (float)(PROF_COUNT + 2) + pad * 2.0f;
        float px   = (float)w - pw - 12.0f * g_dpi_scale;
        float py   = 52.0f * g_dpi_scale;
        Color bd   = th->text_faint; bd.a = 0.55f;
        Color bg   = th->panel;      bg.a = 0.96f;
        count += push_rect(&g_frame_arena, px, py, pw, ph, COL(bd), 6.0f, 0, 0, (float)w, (float)h);
        count += push_rect(&g_frame_arena, px + 1.0f, py + 1.0f, pw - 2.0f, ph - 2.0f,
                           COL(bg), 5.0f, 0, 0, (float)w, (float)h);

        float ty = py + pad;
        char  ln[96];
        Color hc = th->text; hc.a = 0.62f;
        snprintf(ln, sizeof(ln), "profil de frame  (%d im)", prof_frames());
        count += font_emit_text(&g_frame_arena, pf, ln, px + pad, ty, COL(hc),
                                0, 0, (float)w, (float)h);
        ty += lh;

        for (int pi = 0; pi < PROF_COUNT; pi++) {
            Color lc = th->text;
            lc.a = (pi == PROF_TOTAL) ? 1.0f : 0.80f;
            count += font_emit_text(&g_frame_arena, pf, prof_name((ProfPhase)pi),
                                    px + pad, ty, COL(lc), 0, 0, (float)w, (float)h);
            snprintf(ln, sizeof(ln), "%.2f  ^%.1f", prof_avg((ProfPhase)pi), prof_peak((ProfPhase)pi));
            float nw = font_text_width(pf, ln);
            count += font_emit_text(&g_frame_arena, pf, ln, px + pw - pad - nw, ty, COL(lc),
                                    0, 0, (float)w, (float)h);
            ty += lh;
        }

        // Somme des phases contre le total mesure bout en bout. Un ecart signale du temps que
        // le decoupage ne voit pas -- a lire AVANT de conclure quoi que ce soit du reste.
        float cov = prof_covered(), tot = prof_avg(PROF_TOTAL);
        snprintf(ln, sizeof(ln), "couvert %.2f / %.2f", cov, tot);
        count += font_emit_text(&g_frame_arena, pf, ln, px + pad, ty, COL(hc),
                                0, 0, (float)w, (float)h);

        g_dirty = 1;   // sinon les chiffres se figent des que l'app se met au repos
    }

    // INFOBULLE, tout a la fin : elle doit passer par-dessus tout le reste, popups compris.
    // Le rendu se fait en bandes, et la DERNIERE est celle qui recouvre les popups -- d'ou
    // l'arene de frame et la police de cette bande (g_font). Pousser dans g_small_arena, comme
    // le faisait l'ancienne infobulle de la barre laterale, la cachait derriere un popup ouvert.
    count += tooltip_emit(th, &g_font, w, h);
    // Reveil a l'echeance du delai (cf. TIP_TIMER_ID).
    { double due = tooltip_due_in_ms();
      if (due >= 0.0) {
          SetTimer(g_hwnd, TIP_TIMER_ID, (UINT)(due < 16.0 ? 16.0 : due), NULL); g_tip_timer = 1;
      } else if (g_tip_timer) { KillTimer(g_hwnd, TIP_TIMER_ID); g_tip_timer = 0; } }

    *out_count = frame_count_at(count, 2);
    (void)shapes;
    return shape_stream_base(&g_frame_stream);
}

// Rassemble (sans doublon) les dossiers a SURVEILLER. Deux passes (A2) : d'abord les
// onglets ACTIFS de chaque feuille (prioritaires si le cap est atteint), puis les onglets
// de FOND -- modifier un dossier doit rafraichir AUSSI un onglet non actif qui l'affiche
// (le consommateur, lui, rafraichit deja tout onglet dont le dir correspond).
static void collect_watch_dirs(PaneNode *n, char dirs[][1024], int *cnt, int cap, int background) {
    if (!n) return;
    if (n->kind == NODE_LEAF) {
        for (int t = 0; t < n->ntabs; t++) {
            if ((t == n->active) == !!background) continue;   // pas la passe de cet onglet
            Pane *tp = &g_tabs[n->tabs[t]];
            if (tp->is_thispc || !tp->dir[0]) continue;       // rien a surveiller ("Ce PC")
            // Une VUE ("::bin", "::col:3", "::cmp:...") n'est pas un dossier : rien a ouvrir, et le
            // veilleur retenterait l'ouverture en boucle.
            if (tp->dir[0] == ':' && tp->dir[1] == ':') continue;
            int dup = 0;
            for (int i = 0; i < *cnt; i++) if (strcmp(dirs[i], tp->dir) == 0) { dup = 1; break; }
            if (!dup && *cnt < cap) { snprintf(dirs[*cnt], 1024, "%s", tp->dir); (*cnt)++; }
        }
        return;
    }
    collect_watch_dirs(n->a, dirs, cnt, cap, background);
    collect_watch_dirs(n->b, dirs, cnt, cap, background);
}

// Resultats des operations de fichiers, produits par le worker de fs/fileops.c. Tout ce qui
// suit une copie ou une suppression vit ICI plutot qu'au site d'appel : le site rend la main
// avant que l'operation ait commence, il ne peut rien affirmer sur son issue.
static void fileops_pump(void) {
    FopDone d;
    while (fileops_consume_done(&d)) {
        // Marques posees par l'utilisateur : elles suivent l'element qui a bouge. On n'applique
        // QUE ce que le shell a rapporte comme fait -- pas ce qu'on avait demande. Hors de
        // `d.ok` : une operation partiellement annulee a quand meme deplace des elements, et
        // ceux-la doivent garder leur couleur.
        // Le journal renseigne maintenant AUSSI les copies : la marque ne doit donc suivre que
        // pour un DEPLACEMENT (kind 3). La deplacer sur une copie la retirerait de l'original,
        // qui n'a pourtant pas bouge.
        if (d.kind == 3 && d.moves_n > 0) {
            for (int i = 0; i < d.moves_n; i++)
                labelcolor_rename(d.moves[i].src, d.moves[i].dst);
            settings_mark_dirty();
        }
        // Journal d'annulation. Hors de `d.ok` pour la meme raison que les marques : une
        // operation interrompue en cours de route a quand meme bouge des elements, et c'est
        // ceux-la qu'il faut pouvoir ramener. `no_journal` ecarte ce que l'annulation a
        // elle-meme declenche -- sans quoi Ctrl+Z ferait un aller-retour sans fin.
        // Restauration terminee : les fichiers sont revenus, leurs couleurs peuvent l'etre
        // aussi. Pas plus tot -- le re-scan suivant elaguerait ce qui ne serait pas encore la.
        if (d.kind == 5 && d.ok) undo_restore_colors();
        // Archive ecrite (kind 9) : journal, messages, puis TOUT panneau qui montre son contenu --
        // aucun veilleur ne voit l'interieur d'un zip, c'est donc ici qu'il se relit.
        if (d.kind == 9 && d.zip) {
            zipops_done(&d);
            for (int t = 0; t < MAX_TABS; t++)
                if (g_tab_used[t] && (zipops_inside(g_tabs[t].dir, d.zip->zip) ||
                                      (d.zip->xzip[0] && zipops_inside(g_tabs[t].dir, d.zip->xzip))) &&
                    !(t == g_active && d.ok && d.pane == g_active))
                    refresh_pane(t);
            fileops_zip_free(d.zip);
            d.zip = NULL;
        }
        if (!d.no_journal && d.moves_n > 0) {
            if      (d.kind == 3)                 undo_record(UNDO_MOVE, d.moves, d.moves_n, d.skipped);
            else if (d.kind == 2 || d.kind == 4)  undo_record(UNDO_COPY, d.moves, d.moves_n, d.skipped);
            else if (d.kind == 1)                 undo_record(UNDO_DELETE, d.moves, d.moves_n, d.skipped);
        }
        // Le RANG, lui, ne suit pas : il decrit une place dans UN dossier, et l'element n'y est
        // plus. Le prochain scan du dossier d'origine l'y retire.
        // Elements que le shell n'a pas su designer : ils n'ont PAS ete traites. A dire AVANT
        // le message de reussite, et que l'operation ait abouti ou non -- une suppression qui
        // ne supprime rien se terminait jusqu'ici sans un mot.
        if (d.skipped > 0) app_toast(tr(STR_OP_SKIPPED), d.skipped);
        // Copie ou deplacement de NOTRE moteur arrete en route : le dire -- le shell montrait ses
        // propres boites, le moteur n'a que ce message. Ce qui etait termine reste, et le journal
        // ci-dessus permet de le retirer par Ctrl+Z.
        copyui_done(&d);   // elements sautes en route : la carte des echecs, avec "Reessayer"
        if ((d.kind == 2 || d.kind == 3 || d.kind == 4) && !d.ok) {
            if (d.canceled) app_toast("%s", tr(d.kind == 3 ? STR_MOVE_CANCELED : STR_COPY_CANCELED));
            else if (d.err) {
                char why[400];
                fileops_err_text(d.err, why, sizeof(why));
                const char *lf = strrchr(d.errpath, '\\');
                app_toast(tr(STR_COPY_FAIL), lf ? lf + 1 : d.errpath, why);
            }
        }
        // Suppression definitive : on annonce ce qui est REELLEMENT parti. Le dire meme quand
        // rien n'a abouti -- une action irreversible ne se termine pas sans un mot.
        if (d.kind == 6) app_toast(tr(STR_DELPERM_DONE), d.count);
        if (d.ok) {
            if (d.verified > 0) app_toast(tr(STR_COPY_VERIFIED), d.verified);   // ce que l'option a garanti
            else if (d.toast[0] && d.skipped == 0) app_toast("%s", d.toast);

            // Vue de RECHERCHE : rien ne la rafraichit tout seul (re-indexer coute une passe
            // complete), on retire donc les lignes visees. Seulement si la recherche n'a pas
            // ete relancee entre-temps -- sinon ces indices designeraient d'autres fichiers.
            if (d.sel && d.sel_n > 0 && d.pane >= 0 && d.pane < MAX_TABS && g_tab_used[d.pane]) {
                Pane *tp = &g_tabs[d.pane];
                if (tp->search_mode && tp->search_gen == d.gen) {
                    // Les entrees sont aussi marquees disparues : changer de filtre ne les
                    // ramene plus (search_rows_drop).
                    unsigned char *drop = (unsigned char *)calloc((size_t)tp->search_filtered_count + 1, 1);
                    if (drop) {
                        for (int i = 0; i < d.sel_n; i++)
                            if (d.sel[i] >= 0 && d.sel[i] < tp->search_filtered_count)
                                drop[d.sel[i]] = 1;
                        search_rows_drop(tp, drop);
                        tp->selected = -1; tp->anchor = -1;
                        free(drop);
                    }
                }
            }

            // Le watcher rafraichit deja les dossiers VISIBLES ; ce re-scan couvre le cas ou il
            // ne suffit pas (sortie de recherche, dossier tout juste redevenu affiche).
            if (d.pane >= 0 && d.pane == g_active) refresh_current_dir();
        }
        // La CORBEILLE n'a pas de watcher : tout ce qui y entre ou en sort passe par ici. Chaque
        // panneau qui la montre est relu, que l'operation ait abouti ou non -- interrompue en
        // route, elle a quand meme bouge une partie du lot.
        for (int t = 0; t < MAX_TABS; t++) {
            if (!g_tab_used[t] || strcmp(g_tabs[t].dir, BIN_PATH) != 0) continue;
            if (d.ok && t == g_active && d.pane == g_active) continue;   // deja relu juste au-dessus
            char bp[16]; snprintf(bp, sizeof(bp), "%s", BIN_PATH);   // kick_scan refuse l'alias de pane->dir
            kick_scan(&g_tabs[t], t, bp);
        }
        foldercmp_after_op(d.dir);   // la popup de comparaison se relit si l'operation l'a touchee
        free(d.sel);
        free(d.moves);
        free(d.fails);
        g_dirty = 1;
    }
}

// --- Supports amovibles : suivre l'apparition et la disparition des lettres -----------------
// Une carte SD ou une cle USB peut disparaitre a tout moment, y compris pendant qu'on la
// parcourt. Sans surveillance on continue d'afficher son contenu, sa jauge d'espace libre et
// son entree de barre laterale : une realite qui n'existe plus, et que rien ne signale.
//
// Deux sources, volontairement redondantes :
//  - WM_DEVICECHANGE, le signal propre. Il previent AUSSI d'un simple changement de MEDIA a
//    lettre constante -- une carte echangee dans un lecteur garde sa lettre, donc le masque
//    ci-dessous ne bouge pas alors que le contenu, lui, a entierement change.
//  - un sondage du masque des lettres, qui rattrape ce que l'evenement ne dit pas : un
//    montage `subst`, une lettre reseau, ou un message manque parce qu'on etait occupe.
//
// Le sondage passe par GetLogicalDrives, un appel noyau SANS I/O. Interroger le disque ici
// serait le contresens exact : on bloquerait le thread UI sur un support justement en train
// de mourir, ce que tout ce module cherche a eviter.
// Sort les panneaux poses sur une lettre absente -- y compris les onglets de FOND, dont personne
// ne verrait le probleme avant d'y revenir. Y rester afficherait un listing fantome : les entrees
// d'un support qu'on ne peut plus lire, avec des tailles et des dates que plus rien ne verifie.
// kick_scan bascule proprement sur "Ce PC" (sauve l'etat de vue, libere l'arbre, invalide les
// scans en vol) SANS empiler d'historique : l'utilisateur n'a pas navigue, il ne doit pas pouvoir
// revenir en arriere vers un dossier qui n'existe plus.
static void drives_evacuate(DWORD mask) {
    for (int i = 0; i < MAX_TABS; i++) {
        if (!g_tab_used[i]) continue;
        Pane *tp = &g_tabs[i];
        if (tp->is_thispc || !tp->dir[0] || tp->dir[1] != ':') continue;   // "Ce PC" ou chemin UNC
        int bit = (tp->dir[0] | 32) - 'a';
        if (bit < 0 || bit > 25 || (mask & (1u << bit))) continue;         // lettre toujours la
        LOG("lecteurs: onglet %d evacue de \"%s\" (lettre absente)", i, tp->dir);
        kick_scan(tp, i, THISPC_PATH);
        g_dirty = 1;
    }
}

static void drives_pump(void) {
    if (!g_drive_seen) {
        // Premier tour. On ne reconstruit PAS la barre laterale : places_init vient de tourner
        // au demarrage et la refaire couterait ses ~90 ms d'extraction d'icones pour un resultat
        // identique. En revanche on evacue : la disposition restauree peut poser un onglet sur
        // une carte retiree depuis la derniere session.
        g_drive_seen = 1;
        g_drive_mask = GetLogicalDrives();
        InterlockedExchange(&g_devchange, 0);   // rien a rattraper, on vient de tout relire
        drives_evacuate(g_drive_mask);
        return;
    }
    if (!InterlockedExchange(&g_devchange, 0)) return;

    // Le masque est relu ICI, pas au moment du signal : WM_DEVICECHANGE arrive en pleine
    // sequence de montage, ou le systeme de fichiers n'est pas encore pret. On veut l'etat
    // au moment ou l'on agit.
    g_drive_mask = GetLogicalDrives();
    LOG("lecteurs: changement detecte (masque 0x%08X)", g_drive_mask);
    sizes_forget_media();   // le type de support est cache PAR LETTRE : une lettre reutilisee ment
    places_init();          // reconstruit lecteurs, libelles, icones et jauges d'espace libre
    drives_evacuate(g_drive_mask);
    g_dirty = 1;
}

// Si l'ensemble des dossiers visibles a change depuis la derniere frame, le transmet
// au watcher (qui surveille TOUS les panneaux visibles, pas seulement le focus).
static char g_watch_set[WATCH_MAX][1024];
static int  g_watch_n = 0;
static void update_watcher_set(void) {
    char dirs[WATCH_MAX][1024];
    int  n = 0;
    collect_watch_dirs(g_root, dirs, &n, WATCH_MAX, 0);   // onglets actifs (prioritaires)
    collect_watch_dirs(g_root, dirs, &n, WATCH_MAX, 1);   // onglets de fond (A2)
    // Un serveur seul n'est pas un dossier : ReadDirectoryChangesW n'a rien a y ouvrir, et le
    // veilleur le retenterait en boucle (il le declarait meme "disparu").
    int kept = 0;
    for (int i = 0; i < n; i++)
        if (!unc_is_server(dirs[i])) { if (kept != i) memcpy(dirs[kept], dirs[i], sizeof(dirs[0])); kept++; }
    n = kept;

    int same = (n == g_watch_n);
    for (int i = 0; i < n && same; i++) {
        int found = 0;
        for (int j = 0; j < g_watch_n; j++) if (strcmp(dirs[i], g_watch_set[j]) == 0) { found = 1; break; }
        if (!found) same = 0;
    }
    if (same) return;   // inchange : ne pas reveiller le watcher pour rien

    memcpy(g_watch_set, dirs, sizeof(g_watch_set));
    g_watch_n = n;
    const char *ptrs[WATCH_MAX];
    for (int i = 0; i < n; i++) ptrs[i] = g_watch_set[i];
    watcher_set_dirs(ptrs, n);
    gitstat_set_dirs(ptrs, n);   // memes dossiers : le statut Git suit ce qui est affiche
}

// =============================== § render_frame & main ========================
// DEBUG : grille de TOUTES les icones de la police (Segoe Fluent), chacune avec son codepoint
// hexa. Sert a identifier le bon glyphe sans deviner. F10 ouvre/ferme, PgUp/PgDn defile.
static void draw_icon_grid(const Theme *th, int w, int h) {
    Font *f = &g_menu_font;
    push_rect(&g_small_arena, 0, 0, (float)w, (float)h, COL(th->base), 0, 0, 0, (float)w, (float)h);
    const int cols = 16;
    float pad = 12.0f, cellw = ((float)w - 2.0f * pad) / (float)cols, cellh = 50.0f;
    int rows = (int)(((float)h - 2.0f * pad - 20.0f) / cellh);
    char hex[8];
    for (int r = 0; r < rows; r++)
        for (int c = 0; c < cols; c++) {
            unsigned cp = g_icongrid_base + (unsigned)(r * cols + c);
            float x = pad + (float)c * cellw, y = pad + (float)r * cellh;
            font_emit_icon_sized(&g_small_arena, f, cp, x, y, cellw, cellh - 16.0f, 24.0f,
                                 COL(th->text), 0, 0, (float)w, (float)h);
            snprintf(hex, sizeof(hex), "%04X", cp);
            float tw = font_text_width(f, hex);
            font_emit_text(&g_small_arena, f, hex, x + (cellw - tw) * 0.5f, y + cellh - 15.0f,
                           COL(th->text_faint), 0, 0, (float)w, (float)h);
        }
    char ftr[96];
    snprintf(ftr, sizeof(ftr), "GRILLE ICONES  base=%04X   [F10] fermer   [Pg.Haut/Pg.Bas] defiler", g_icongrid_base);
    font_emit_text(&g_small_arena, f, ftr, pad, (float)h - 18.0f, COL(th->text), 0, 0, (float)w, (float)h);
}

// Attente precise, plafond d'images (dalle sous la fenetre) et garde du flottant : squelette du
// kit, ui/appwin.c.

// --- Amortissement du chargement d'apercu ----------------------------------------------------
// L'inspecteur suit la selection ; sans amortissement il DECODE l'apercu de chaque ligne
// franchie. Mesure sur douze images, balayage continu de six secondes : 96 % d'un coeur
// inspecteur OUVERT, contre 10 % ferme. Le survol lui-meme ne coute rien -- tout est dans ces
// decodages jetes aussitot. Le clavier fait pareil : une fleche bas maintenue traverse la liste
// exactement de la meme facon, et profite donc du meme amortissement.
//
// La regle est la plus simple possible : on ne charge JAMAIS dans la frame ou la cible change,
// et on charge quand elle a tenu INSP_SETTLE_MS.
//
// Une premiere version voulait etre plus fine -- charger tout de suite quand la cible arrivait
// ISOLEMENT (un clic), n'attendre que si elle succedait a une autre. Elle ne servait a rien, et
// pour une raison qui vaut d'etre notee : l'ecart entre deux changements de cible vaut la duree
// d'une frame, or les chargements RENDENT les frames lentes (166 ms mesurees, un chargement
// chacune). L'ecart depassait donc toujours le seuil, et chaque ligne franchie repartait en
// chargement immediat. Le raccourci s'auto-entretenait : plus il coutait cher, plus il se
// croyait justifie. Tout test portant sur un ECART temporel avait ce defaut ; n'en garder aucun
// le fait disparaitre.
#define INSP_SETTLE_MS 120.0   // seuil de PERCEPTION ("instantane" pour l'oeil), et non une
                               // valeur ajustee sur une mesure : rien ici ne depend du materiel,
                               // du nombre de fichiers ni de la cadence d'images.
static char   g_insp_want[1024] = "";
static char   g_insp_wname[520] = "";
static char   g_insp_wlbl[48]   = "";
static int    g_insp_wdir  = 0;
static unsigned long long g_insp_wsize = 0;
static double g_insp_due = 0.0;   // instant du chargement differe (0 = rien en attente)

// Cible courante de l'inspecteur. Appele a chaque frame ; ne charge que quand il le faut.
static void insp_feed(const char *ap, const char *name, const char *lbl,
                      int is_dir, unsigned long long size) {
    double now = now_ms();
    if (strcmp(ap, g_insp_want) != 0) {           // cible NEUVE : on repousse, on ne charge pas
        snprintf(g_insp_want,  sizeof(g_insp_want),  "%s", ap);
        snprintf(g_insp_wname, sizeof(g_insp_wname), "%s", name);
        snprintf(g_insp_wlbl,  sizeof(g_insp_wlbl),  "%s", lbl);
        g_insp_wdir = is_dir; g_insp_wsize = size;
        g_insp_due = now + INSP_SETTLE_MS;
    } else if (g_insp_due != 0.0 && now >= g_insp_due) {
        g_insp_due = 0.0;                         // la selection s'est posee : on charge
        inspector_set_file(g_insp_want, g_insp_wname, g_insp_wlbl, g_insp_wdir, g_insp_wsize);
    }
}

// Delai restant avant un chargement differe, ou -1 si rien n'attend. La boucle principale s'en
// sert pour BORNER son attente : elle dort sinon jusqu'a deux secondes, et l'apercu n'arriverait
// qu'a son reveil -- une souris qui s'arrete n'emet plus rien, il n'y a donc plus personne pour
// constater l'echeance. C'est exactement la panne decrite chez un autre gestionnaire, ou le
// survol ne selectionnait qu'au bout de plusieurs secondes, voire jamais.
static double insp_due_in_ms(void) {
    if (g_insp_due == 0.0) return -1.0;
    double d = g_insp_due - now_ms();
    return d < 0.0 ? 0.0 : d;
}

// Depouille ce que le veilleur a signale. Appele depuis la BOUCLE, pas depuis une frame : une
// notification ne doit pas imposer un rendu. Sous une longue tache de fond il en tombe une
// centaine par seconde, et chacune reveillait la boucle POUR DESSINER -- une liste identique,
// puisque le rafraichissement, lui, est amorti. Le rendu vient desormais du resultat de scan
// (WM_APP), c'est-a-dire quand il y a vraiment du neuf a montrer.
// Reporte SUR PLACE des modifications d'elements existants (taille, dates, etat cloud), sans
// relire le dossier. C'est le cas courant d'un dossier qui "bouge" : un telechargement qui
// grossit, un fichier qu'un logiciel reecrit. Relire tout le dossier quatre fois par seconde pour
// ca coutait, sur 100 000 elements, une lecture et un tri complets a chaque fois.
//
// Rend 1 si tout a pu etre reporte ; 0 sinon, et l'appelant relit le dossier comme avant. Le
// report ne vaut que la ou il ne peut rien deplacer ni montrer/cacher : dossier local ordinaire,
// aucun filtre ni regroupement (ils peuvent porter sur la taille ou la date), tri ni par date ni
// par taille, et seulement des FICHIERS dont la visibilite (cache/systeme) ne change pas -- la
// taille d'un sous-dossier, elle, est recursive et se recalcule avec une relecture.
static int pane_patch_modified(Pane *p, char (*files)[1024], int nf) {
    if (p->is_thispc || p->scanning || p->search_mode || p->files.status != SCAN_OK) return 0;
    if (p->filter[0] || p->group_date || p->tfilter_shown_n) return 0;
    SortCol sc = p->sort_col;
    if (sc == SORT_DATE || sc == SORT_DATECREATED || sc == SORT_DATEACCESSED || sc == SORT_SIZE) return 0;
    if (p->dir[0] == ':' || strcmp(p->dir, BIN_PATH) == 0 || mtp_is_path(p->dir) || sizes_media_net(p->dir))
        return 0;
    {   char zp[1024], zi[1024];
        if (zip_split_path(p->dir, zp, sizeof(zp), zi, sizeof(zi))) return 0; }
    if (p->namemap.entries != p->files.entries || p->namemap.count != p->files.count)
        if (!files_namemap_build(&p->namemap, &p->files)) return 0;

    size_t dl = strlen(p->dir);
    size_t dlen = (dl > 0 && p->dir[dl - 1] == '\\') ? dl - 1 : dl;   // "C:\" -> "C:"
    int touched = 0;
    for (int f = 0; f < nf; f++) {
        const char *path = files[f];
        const char *bs = strrchr(path, '\\');
        if (!bs) return 0;
        if ((size_t)(bs - path) != dlen || _strnicmp(path, p->dir, dlen) != 0) continue;   // un autre dossier
        int i = files_namemap_find(&p->namemap, bs + 1);
        if (i < 0) return 0;   // inconnu du listing : c'est un ajout, pas une modification
        FileEntry *e = &p->files.entries[i];
        wchar_t w[1024];
        WIN32_FILE_ATTRIBUTE_DATA fa;
        if (MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 1024) <= 0 ||
            !GetFileAttributesExW(w, GetFileExInfoStandard, &fa)) return 0;   // parti entre-temps
        int isdir = (fa.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        if (isdir != e->is_dir) return 0;
        // Cache : l'attribut, ou un nom en '.', comme la lecture du dossier (files_entry_fill).
        int hid = (fa.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) != 0 || e->name[0] == '.';
        int sys = (fa.dwFileAttributes & FILE_ATTRIBUTE_SYSTEM) != 0;
        if (hid != e->is_hidden || sys != e->is_system) return 0;   // visibilite changee
        unsigned long long mt = ((unsigned long long)fa.ftLastWriteTime.dwHighDateTime << 32) | fa.ftLastWriteTime.dwLowDateTime;
        if (isdir) {
            // Un DOSSIER signale "modifie" sans que sa date bouge (il vient d'etre lu -- par la
            // lecture a l'avance, par exemple) : rien de ce qu'il contient n'a change. Sa date a
            // bouge : ses enfants ont change, sa taille recursive est a recalculer -> relecture.
            if (mt != e->mtime) return 0;
            e->ctime = ((unsigned long long)fa.ftCreationTime.dwHighDateTime   << 32) | fa.ftCreationTime.dwLowDateTime;
            e->atime = ((unsigned long long)fa.ftLastAccessTime.dwHighDateTime << 32) | fa.ftLastAccessTime.dwLowDateTime;
            e->cloud = files_cloud_bits(fa.dwFileAttributes);
            touched++;
            continue;
        }
        e->size  = ((unsigned long long)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
        e->mtime = ((unsigned long long)fa.ftLastWriteTime.dwHighDateTime  << 32) | fa.ftLastWriteTime.dwLowDateTime;
        e->ctime = ((unsigned long long)fa.ftCreationTime.dwHighDateTime   << 32) | fa.ftCreationTime.dwLowDateTime;
        e->atime = ((unsigned long long)fa.ftLastAccessTime.dwHighDateTime << 32) | fa.ftLastAccessTime.dwLowDateTime;
        e->cloud = files_cloud_bits(fa.dwFileAttributes);
        touched++;
    }
    return touched > 0;   // aucun detail pour ce dossier : on ne sait pas quoi reporter
}

#define PATCHQ_MAX 32

// Met en ATTENTE les fichiers modifies de `p->dir` (cf. Pane.patchq). 0 si la file deborde ou
// que la memoire manque : l'appelant relit alors le dossier, comme avant.
static int pane_patch_queue(Pane *p, char (*files)[1024], int nf) {
    if (!p->patchq) {
        p->patchq = (char (*)[1024])malloc(sizeof(*p->patchq) * PATCHQ_MAX);
        if (!p->patchq) return 0;
        p->patchq_n = 0;
    }
    size_t dl = strlen(p->dir);
    size_t dlen = (dl > 0 && p->dir[dl - 1] == '\\') ? dl - 1 : dl;
    for (int f = 0; f < nf; f++) {
        const char *bs = strrchr(files[f], '\\');
        if (!bs || (size_t)(bs - files[f]) != dlen || _strnicmp(files[f], p->dir, dlen) != 0) continue;
        int dup = 0;
        for (int k = 0; k < p->patchq_n; k++) if (_stricmp(p->patchq[k], files[f]) == 0) { dup = 1; break; }
        if (dup) continue;
        if (p->patchq_n >= PATCHQ_MAX) return 0;
        snprintf(p->patchq[p->patchq_n++], 1024, "%s", files[f]);
    }
    return 1;
}

// Retient les evenements du veilleur pour `p->dir` dans la file du panneau (cf. Pane.evq). 0 si
// la file deborde, qu'un nom est trop long ou que la memoire manque : il faudra alors relire.
static int pane_evq_add(Pane *p, char (*files)[1024], const unsigned char *acts, int nf) {
    if (!p->evq) {
        p->evq     = (char (*)[512])malloc(sizeof(*p->evq) * WATCH_FILES_MAX);
        p->evq_act = (unsigned char *)malloc(WATCH_FILES_MAX);
        if (!p->evq || !p->evq_act) { free(p->evq); free(p->evq_act); p->evq = NULL; p->evq_act = NULL; return 0; }
        p->evq_n = 0;
    }
    size_t dl = strlen(p->dir);
    size_t dlen = (dl > 0 && p->dir[dl - 1] == '\\') ? dl - 1 : dl;
    for (int f = 0; f < nf; f++) {
        const char *bs = strrchr(files[f], '\\');
        if (!bs || (size_t)(bs - files[f]) != dlen || _strnicmp(files[f], p->dir, dlen) != 0) continue;
        if (p->evq_n >= WATCH_FILES_MAX || strlen(bs + 1) >= sizeof(p->evq[0])) return 0;
        snprintf(p->evq[p->evq_n], sizeof(p->evq[0]), "%s", bs + 1);
        p->evq_act[p->evq_n++] = acts[f];
    }
    return 1;
}

// Applique d'un bloc la file d'evenements (ajouts, suppressions, renommages, modifications) au
// listing du panneau, SANS relire le dossier : seuls les elements ajoutes ou modifies sont lus
// sur le disque. Le listing neuf reprend les autres tels quels (tailles de dossiers comprises),
// et son ordre est FUSIONNE dans l'ordre garde -- cles de tri des seuls noms nouveaux, meme
// comparateur que le tri complet. Il passe ensuite par l'application ordinaire d'un
// rafraichissement : selection, focus, tailles, filtre.
//
// Rend 0 quand ce n'est pas possible (pas d'ordre garde pour ce tri, dossier non local, file
// incoherente, memoire) : l'appelant relit le dossier, comme avant.
static int pane_patch_structure_body(Pane *p);
static int pane_patch_structure(Pane *p) {
#ifdef FC_PERF_TRACE
    double t0 = now_ms();
    int n0 = p->files.count, ev = p->evq_n;
    int r = pane_patch_structure_body(p);
    LOG("perf: report structure \"%s\" -- %d evenements, %d -> %d elements, %s, %.1f ms",
        p->dir, ev, n0, p->files.count, r ? "applique" : "REFUSE (relecture)", now_ms() - t0);
    return r;
#else
    return pane_patch_structure_body(p);
#endif
}

static int pane_patch_structure_body(Pane *p) {
    if (p->is_thispc || p->scanning || p->search_mode || p->files.status != SCAN_OK) return 0;
    if (p->evq_n <= 0 || p->evq_lost) return 0;
    if (p->dir[0] == ':' || strcmp(p->dir, BIN_PATH) == 0 || mtp_is_path(p->dir) || sizes_media_net(p->dir))
        return 0;
    {   char zp[1024], zi[1024];
        if (zip_split_path(p->dir, zp, sizeof(zp), zi, sizeof(zi))) return 0; }
    if (!pane_presort_usable(p)) return 0;   // pas d'ordre garde pour ce tri : relire
    SortCol sc = p->sort_col;
    int desc = p->sort_desc;
    if (sc == SORT_NAME && p->sortkeys.count != p->files.count) return 0;
    if (p->namemap.entries != p->files.entries || p->namemap.count != p->files.count)
        if (!files_namemap_build(&p->namemap, &p->files)) return 0;

    // 1) Les NOMS concernes, une fois chacun. La suite des evenements ne dit pas ce qui est vrai
    //    maintenant (Windows peut en livrer une partie, un fichier peut etre ajoute puis retire
    //    entre deux lots) : c'est le DISQUE qui tranche, nom par nom.
    int ne = p->evq_n;
    const char **nm = (const char **)malloc(sizeof(char *) * (size_t)ne);
    if (!nm) return 0;
    int nn = 0, ren_old = -1, ren_new = -1, nren = 0;
    for (int k = 0; k < ne; k++) {
        const char *name = p->evq[k];
        int a = p->evq_act[k], dup = 0;
        if (a == WATCH_ACT_RENAME_OLD) { ren_old = k; nren++; }
        if (a == WATCH_ACT_RENAME_NEW) { ren_new = k; }
        for (int q = 0; q < nn; q++) if (strcmp(nm[q], name) == 0) { dup = 1; break; }
        if (!dup) nm[nn++] = name;
    }

    // 2) Chaque nom confronte au disque et au listing : present et connu -> relu ; absent ->
    //    retire ; present et inconnu -> ajoute. Rien d'autre n'est lu sur le disque.
    int n = p->files.count;
    Arena na   = arena_create(256 * 1024 * 1024);
    Arena na_s = arena_create(256 * 1024 * 1024);
    unsigned char *gone = (unsigned char *)calloc((size_t)(n > 0 ? n : 1), 1);   // 1 retire, 2 relu
    FileEntry *mod  = (FileEntry *)calloc((size_t)(n > 0 ? n : 1), sizeof(FileEntry));   // valeurs relues
    FileEntry *addv = (FileEntry *)malloc(sizeof(FileEntry) * (size_t)(nn > 0 ? nn : 1));
    int nadd = 0, ok = (gone && mod && addv);
    for (int q = 0; ok && q < nn; q++) {
        int oi = files_namemap_find(&p->namemap, nm[q]);
        FileEntry fe;
        int here = files_stat_entry(p->dir, nm[q], &na_s, &fe);
        if (oi >= 0) {
            if (!here) { gone[oi] = 1; continue; }
            if (fe.is_dir != p->files.entries[oi].is_dir) {   // fichier devenu dossier : retire + ajoute
                gone[oi] = 1; addv[nadd++] = fe; continue;
            }
            gone[oi] = 2; mod[oi] = fe;
        } else if (here) {
            addv[nadd++] = fe;
        }
    }

    // 3) Le listing neuf : les anciens (relus s'il le faut), puis les nouveaux. Noms recopies dans
    //    sa propre arene -- l'ancien listing sera libere par l'application.
    int cnt = 0;
    for (int i = 0; ok && i < n; i++) cnt += (gone[i] != 1);
    cnt += nadd;
    FileEntry *ents  = ok ? arena_push_array(&na, FileEntry, cnt > 0 ? cnt : 1) : NULL;
    int *old_of_new  = ok ? arena_push_array(&na, int, cnt > 0 ? cnt : 1) : NULL;
    int *new_of_old  = ok ? (int *)malloc(sizeof(int) * (size_t)(n > 0 ? n : 1)) : NULL;
    if (!new_of_old) ok = 0;
    int w = 0;
    int datesort = (sc == SORT_DATE || sc == SORT_DATECREATED || sc == SORT_DATEACCESSED);
    for (int i = 0; ok && i < n; i++) {
        new_of_old[i] = -1;
        if (gone[i] == 1) continue;
        FileEntry e = p->files.entries[i];
        if (gone[i] == 2) {   // valeurs relues ; un dossier garde sa taille recursive (recalculee
            const FileEntry *m2 = &mod[i];   // par l'application si sa date a bouge)
            if (!e.is_dir) e.size = m2->size;
            e.mtime = m2->mtime; e.ctime = m2->ctime; e.atime = m2->atime;
            e.is_hidden = m2->is_hidden; e.is_system = m2->is_system; e.cloud = m2->cloud;
        }
        size_t ln = strlen(e.name) + 1;
        char *cp = (char *)arena_push(&na_s, ln, 1);
        memcpy(cp, e.name, ln);
        e.name = cp;
        ents[w] = e; old_of_new[w] = i; new_of_old[i] = w; w++;
    }
    for (int k = 0; ok && k < nadd; k++) { ents[w] = addv[k]; old_of_new[w] = -1; w++; }
    FileList nl;
    memset(&nl, 0, sizeof(nl));
    nl.entries = ents; nl.count = w; nl.status = SCAN_OK;

    // 4) L'ordre : celui d'avant, sans les retires (ni, en tri par date, les modifies, dont la
    //    place a pu changer), puis fusion des nouveaux a leur place.
    int *base = ok ? (int *)malloc(sizeof(int) * (size_t)(w > 0 ? w : 1)) : NULL;
    int *addl = ok ? (int *)malloc(sizeof(int) * (size_t)(w > 0 ? w : 1)) : NULL;
    int *order = ok ? arena_push_array(&na, int, w > 0 ? w : 1) : NULL;
    if (!base || !addl) ok = 0;
    int m = 0, k2 = 0;
    for (int j = 0; ok && j < n; j++) {
        int i = p->presort[j];
        if (new_of_old[i] < 0) continue;
        if (datesort && gone[i] == 2) addl[k2++] = new_of_old[i];
        else                          base[m++]  = new_of_old[i];
    }
    for (int i = 0; ok && i < w; i++) if (old_of_new[i] < 0) addl[k2++] = i;
    FileSortKeys nk;
    memset(&nk, 0, sizeof(nk));
    if (ok && sc == SORT_NAME) ok = files_keys_extend(&nk, &na, &nl, old_of_new, &p->sortkeys);
    if (ok) ok = files_order_merge(&nl, base, m, addl, k2, sc, desc, files_dir_order_for(sc, desc),
                                   sc == SORT_NAME ? &nk : NULL, order);
    ok = ok && (m + k2 == w);

    free(nm); free(gone); free(mod); free(addv); free(new_of_old); free(base); free(addl);
    if (!ok) { arena_destroy(&na); arena_destroy(&na_s); return 0; }

    // Un renommage UNIQUE : la selection et le focus le suivent (cf. Pane.rename_from).
    if (nren == 1 && ren_old >= 0 && ren_new >= 0 && !p->rename_from[0]) {
        snprintf(p->rename_from, sizeof(p->rename_from), "%s", p->evq[ren_old]);
        snprintf(p->rename_to,   sizeof(p->rename_to),   "%s", p->evq[ren_new]);
    }
    // Categories des pastilles : reprises pour les anciens (meme nom, meme nature), classees pour
    // les nouveaux seulement.
    {   const unsigned *oc = (p->cats && p->cats_entries == p->files.entries && p->cats_n == p->files.count)
                           ? p->cats : NULL;
        unsigned *ncats = arena_push_array(&na, unsigned, nl.count > 0 ? nl.count : 1);
        for (int i = 0; i < nl.count; i++)
            ncats[i] = (oc && old_of_new[i] >= 0) ? oc[old_of_new[i]]
                                                  : query_entry_cats(nl.entries[i].name, nl.entries[i].is_dir);
        p->cats = ncats; p->cats_entries = nl.entries; p->cats_n = nl.count;
    }
    p->presort = order; p->presort_entries = nl.entries; p->presort_n = nl.count;
    p->presort_col = (int)sc; p->presort_desc = desc;
    p->sortkeys = nk;
    p->preserve_next = 1;   // un rafraichissement : vue, selection, defilement gardes
    apply_scan_result(p, na, na_s, nl);
    pane_sortjob_release(p);   // ses cles et son ordre viennent d'etre repris dans le listing neuf
    return 1;
}

// Le listing vient d'etre applique : les modifications attendues s'y reportent. Si ce n'est pas
// possible, on relit (cadence habituelle).
static void pane_patch_flush(int idx) {
    Pane *p = &g_tabs[idx];
    if (p->patchq_n <= 0) return;
    int ok = pane_patch_modified(p, p->patchq, p->patchq_n);
    p->patchq_n = 0;
    if (!ok) refresh_request(idx);
    g_dirty = 1;
}

// Le travail de fond SUIT LA VUE du panneau actif. Quand la zone visible change (defilement,
// nouveau listing, tailles relancees) : les dossiers a l'ecran passent en tete de la file des
// tailles -- on attendait sinon que tout le listing, dans son ordre, soit passe avant eux -- et
// ils sont lus a l'avance, pour qu'y entrer soit immediat (dossier local au repos seulement).
static void view_follow(Pane *p) {
    int pi = (int)(p - g_tabs);
    static int lf[MAX_TABS], ln[MAX_TABS];
    static const FileEntry *le[MAX_TABS];
    static int lsg[MAX_TABS];
    if (p->vis_first == lf[pi] && p->vis_n == ln[pi] && p->files.entries == le[pi] && p->size_gen == lsg[pi]) return;
    lf[pi] = p->vis_first; ln[pi] = p->vis_n; le[pi] = p->files.entries; lsg[pi] = p->size_gen;
    if (p->search_mode || p->is_thispc || p->vis_n <= 0) return;

    int vis[256], nv = 0;
    for (int di = p->vis_first; di < p->vis_first + p->vis_n && nv < 256; di++) {
        FileEntry *e = pane_disp_entry(p, di);
        if (!e || !e->is_dir) continue;
        ptrdiff_t i = e - p->files.entries;   // seules les lignes du listing (pas un sous-arbre deplie)
        if (i >= 0 && i < p->files.count) vis[nv++] = (int)i;
    }
    if (nv > 0) sizes_prioritize(pi, vis, nv);

    // Lecture a l'avance : dossier ordinaire, local, au repos.
    if (nv <= 0 || p->scanning || p->files.status != SCAN_OK || p->dir[0] == ':' ||
        strcmp(p->dir, BIN_PATH) == 0 || mtp_is_path(p->dir) || sizes_media_net(p->dir)) return;
    {   char zp[1024], zi[1024];
        if (zip_split_path(p->dir, zp, sizeof(zp), zi, sizeof(zi))) return; }
    static char paths[8][1024];
    const char *pp[8];
    int np = 0;
    for (int k = 0; k < nv && np < 8; k++) {
        files_path_join(paths[np], sizeof(paths[np]), p->dir, p->files.entries[vis[k]].name);
        pp[np] = paths[np]; np++;
    }
    prefetch_dirs(p, pp, np);
}

static void watcher_drain(void) {
    if (g_refresh_pending) {
        g_refresh_pending = 0;
        static char changed[WATCH_MAX][1024];
        static unsigned char chstruct[WATCH_MAX];
        int nc = watcher_take_changes(changed, chstruct, WATCH_MAX);
        // Detail des FICHIERS touches. Le veilleur le retient maintenant ; on ne jette plus
        // toutes les miniatures d'un dossier parce qu'un seul de ses fichiers a bouge. Quand le
        // detail n'est pas fiable (tampon deborde, trop de noms), on retombe sur le dossier :
        // une invalidation trop large coute du travail, une invalidation manquee laisse une
        // vignette perimee a l'ecran.
        static char chfile[WATCH_FILES_MAX][1024];
        static unsigned char chact[WATCH_FILES_MAX];
        int flost = 0;
        int nfl = watcher_take_files(chfile, chact, WATCH_FILES_MAX, &flost);
        for (int f = 0; f < nfl; f++) {
            thumbs_invalidate_file(chfile[f]);
            inspector_file_touched(chfile[f]);   // l'apercu ne se relit que pour SON fichier
        }

        for (int c = 0; c < nc; c++) {
            icons_invalidate_dir(changed[c]);   // exe/lnk/ico ecrases : re-interroger leur icone
            if (flost) thumbs_invalidate_dir(changed[c]);   // detail perdu : on repasse large
            if (flost) inspector_file_changed(changed[c]);   // detail perdu : tout le dossier
            nameindex_notify_dir(changed[c]);   // index global : reconcilier ce dossier
            sbt_dir_changed(changed[c]);        // arbre de la barre : relire cette branche
            for (int i = 0; i < MAX_TABS; i++) {
                if (!g_tab_used[i] || strcmp(g_tabs[i].dir, changed[c]) != 0) continue;
#ifdef FC_PERF_TRACE
                LOG("perf: veilleur struct=%d perdu=%d fichiers=%d tri=%d groupe=%d filtre=%d types=%d scan=%d",
                    chstruct[c], flost, nfl, (int)g_tabs[i].sort_col, g_tabs[i].group_date,
                    g_tabs[i].filter[0] != 0, g_tabs[i].tfilter_shown_n, g_tabs[i].scanning);
#endif
                // Que des modifications, et le detail est complet : reportees sur place -- ou, si
                // une relecture est en vol, mises en attente de son resultat.
                if (!chstruct[c] && !flost) {
                    if (g_tabs[i].scanning ? pane_patch_queue(&g_tabs[i], chfile, nfl)
                                           : pane_patch_modified(&g_tabs[i], chfile, nfl)) {
                        g_dirty = 1;
                        continue;
                    }
                }
                // Le reste (ajouts, suppressions, renommages, ou modifications qu'on n'a pas pu
                // reporter) attend le prochain rafraichissement dans la file du panneau, qui
                // l'appliquera sans relire le dossier si c'est possible. Detail perdu : relire.
                if (flost || !pane_evq_add(&g_tabs[i], chfile, chact, nfl)) g_tabs[i].evq_lost = 1;
                refresh_request(i);
            }
        }
        // Dossiers DISPARUS. Le veilleur les separe des simplement injoignables, qu'il continue
        // de retenter en silence. Un dossier supprime, lui, ne reviendra pas tout seul : on
        // re-scanne le panneau (le scan rapportera l'etat, qui devient le message affiche) et
        // on retire le segment mort du fil d'Ariane -- il n'existait que pour etre clique.
        // Une disparition est un evenement UNIQUE : pas d'amortissement, on rafraichit tout de
        // suite.
        static char gone[WATCH_MAX][1024];
        int ng = watcher_take_gone(gone, WATCH_MAX);
        for (int c = 0; c < ng; c++) {
            // Un dossier DANS une archive n'existe pas sur le disque : le veilleur le croit
            // supprime des qu'on y entre. L'archive, elle, est bien la -- rien n'a disparu, et
            // re-scanner l'onglet effacerait sa selection.
            {   char zp[1024], zi[1024];
                if (zip_split_path(gone[c], zp, sizeof(zp), zi, sizeof(zi))) continue;
            }
            LOG("watcher: \"%s\" a disparu", gone[c]);
            nameindex_notify_dir(gone[c]);
            for (int i = 0; i < MAX_TABS; i++) {
                if (!g_tab_used[i]) continue;
                crumb_note_dead(&g_tabs[i], gone[c]);   // tous les panneaux : le fil d'un autre
                                                        // onglet peut passer par le meme dossier
                if (strcmp(g_tabs[i].dir, gone[c]) == 0) refresh_pane(i);
            }
        }
    }
    refresh_drain();   // rafraichissements regroupes arrives a echeance
}

static void render_frame(HWND hwnd) {
    if (g_minimized) return;   // fenetre reduite : rien a presenter (et Present invisible = device perdu)
    appwin_fp_guard();
    popup_sync();   // pile des popups : ouvertures de la frame precedente, un seul a la fois
    double _t_frame = now_ms();
    ui_anim_tick(_t_frame);   // delta-temps des animations (borne apres une pause -> pas de saut)
    g_frame_count++;
    if (g_font_rebuild_pending) {   // taille de police changee (Options) : AVANT toute emission
        g_font_rebuild_pending = 0;
        dpi_rebuild_fonts();
    }
    thumbs_pump();   // miniatures arrivees du worker -> upload atlas (contexte D3D = thread UI)
    if (mtp_pump()) { places_init(); g_dirty = 1; }   // telephone branche/debranche ; fin de copie
    { char pv[1024]; if (mtp_preview_take(pv, (int)sizeof(pv))) inspector_content_ready(pv); }   // apercu arrive
    gitstat_pump();  // statuts Git recalcules -> adoptes avant toute lecture de la frame
    {   // Connexion etablie par la carte : tout panneau pose sur ce serveur se relit -- pas
        // seulement celui d'ou elle est partie, la connexion vaut pour la session entiere.
        char nh[300];
        if (netlogin_pump(nh, (int)sizeof(nh))) {
            size_t hn = strlen(nh);
            for (int t = 0; t < MAX_TABS; t++) {
                if (!g_tab_used[t] || g_tabs[t].search_mode) continue;
                const char *d = g_tabs[t].dir;
                if (d[0] == '\\' && d[1] == '\\' && _strnicmp(d + 2, nh, hn) == 0 &&
                    (d[2 + hn] == 0 || d[2 + hn] == '\\'))
                    refresh_pane(t);
            }
        }
    }
    nameindex_collect();   // generation d'index delaissee : ICI, avant toute lecture de la frame

    // On rend a la taille du BACKBUFFER (g_surf_w/h), maintenue au fil de l'eau par
    // WM_SIZE (y compris pendant un drag de resize : buffers redimensionnes en continu).
    int w = g_surf_w, h = g_surf_h;
    if (w <= 0 || h <= 0) {
        RECT rc;
        GetClientRect(hwnd, &rc);
        w = rc.right - rc.left;
        h = rc.bottom - rc.top;
    }
    renderer_begin(w, h, COL(theme()->base));

    // Dossiers recents : si le dossier du panneau actif a change depuis la derniere frame,
    // on l'enregistre (en tete). Capture toute navigation (chemin, entrer, remonter, sidebar...).
    { static char _last_dir[1024] = "";
      if (P && P->dir[0] && strcmp(P->dir, _last_dir) != 0) {
          recents_push(P->dir);
          snprintf(_last_dir, sizeof(_last_dir), "%s", P->dir);
      } }

    watcher_drain();          // changements disque signales par le veilleur
    folderview_reconcile();   // un dossier verrouille garde ce qu'on vient de lui faire

    // Un resultat de scan worker est-il pret ? Si oui, on l'adopte.
    double _t_a = now_ms();
    prof_add(PROF_PRE, _t_a - _t_frame);
    scan_wait_fresh(g_active, appwin_frame_period_ms(hwnd));   // un dossier local : pas d'image vide avant lui
    consume_scan_result();
    if (sort_pump()) g_dirty = 1;   // tris voulus, faits en fond, arrives
    menu_shell_pump(w, h);   // verbes du shell arrives pour le menu d'element ouvert
    // Des tailles de dossiers sont-elles arrivees ? On les applique, et on RE-TRIE les panneaux
    // tries par taille : sans ca, une taille arrivant apres coup laissait la ligne a sa place
    // (liste mal triee tant qu'on ne recliquait pas l'en-tete). SORT_SIZE couvre Taille, Total
    // d'elements, Utilisation du volume et du dossier (tous mappes dessus). Selection preservee.
    // Vue arbre + filtre : les branches REPLIEES ne sont pas scannees, une correspondance qui
    // s'y trouve serait donc invisible. Un parcours de fond dit quels dossiers ouvrir ; on les
    // ouvre en les marquant, pour pouvoir les refermer quand le filtre disparait -- le pliage
    // appartient a l'utilisateur, le filtre ne fait que l'emprunter.
    if (P->disp_active && !P->search_mode && !P->group_date && P->filter[0]) {
        treefind_request(P->dir, P->filter);
        if (treefind_consume()) {
            tree_collapse_auto(P);   // les ouvertures de la question precedente sont caduques
            for (int i = 0, tn = treefind_count(); i < tn; i++)
                tree_expand_auto(P, treefind_at(i));
            g_dirty = 1;
        }
    } else {
        treefind_request(NULL, NULL);   // annule la demande en cours
        if (tree_collapse_auto(P)) g_dirty = 1;
    }

    // Mesures d'espace disque revenues du fond (lettres reseau) : les barres de remplissage
    // apparaissent a ce moment, sans avoir fait attendre le demarrage.
    if (places_freespace_consume()) g_dirty = 1;

    // Partages reseau decouverts en tache de fond : on les integre a la liste stable. Rien a
    // re-trier cote panneaux -- ils n'alimentent que la barre laterale.
    if (shares_consume()) {
        int sn = 0; const NetShare *sl = shares_list(&sn);
        if (sn > PLACES_NET_MAX) sn = PLACES_NET_MAX;
        static char  netlbl[PLACES_NET_MAX][80];
        const char  *lbl[PLACES_NET_MAX], *pth[PLACES_NET_MAX];
        for (int i = 0; i < sn; i++) {
            // Libelle "partage (serveur)" : deux serveurs peuvent tres bien exposer un
            // "public" ou un "data", le nom seul serait ambigu. On retire les deux antislashs
            // de tete du serveur, qui n'apportent rien une fois sous l'en-tete "Reseau".
            const char *srv = sl[i].server;
            while (*srv == '\\') srv++;
            // Une MACHINE (nom == serveur) se suffit a elle-meme ; repeter "PC (PC)" serait du
            // bruit. La forme "partage (serveur)" ne sert qu'aux vrais partages.
            if (_stricmp(sl[i].name, srv) == 0)
                snprintf(netlbl[i], sizeof(netlbl[0]), "%s", sl[i].name);
            else
                snprintf(netlbl[i], sizeof(netlbl[0]), "%s (%s)", sl[i].name, srv);
            lbl[i] = netlbl[i];
            pth[i] = sl[i].unc;
        }
        places_network_set(lbl, pth, sn);
        LOG("partages : %d connus (%d enumerations en vol)", sn, shares_pending());
    }

    unsigned _size_changed = consume_size_results();
    for (int t = 0; t < MAX_TABS && _size_changed; t++) {
        if (!(_size_changed & (1u << t)) || !g_tab_used[t]) continue;
        Pane *pn = &g_tabs[t];
        if (pn->search_mode || pn->sort_col != SORT_SIZE) continue;
        int  fcs = pane_fcount(pn);
        int *flt = pane_filt(pn);
        int sel_e = (pn->selected >= 0 && pn->selected < fcs) ? flt[pn->selected] : -1;
        sort_current_view(pn);
        pn->selected = -1;
        if (sel_e >= 0)
            for (int i = 0; i < fcs; i++) if (flt[i] == sel_e) { pn->selected = i; break; }
        pn->anchor = pn->selected;
    }
    // Des lots de recherche recursive sont-ils arrivees ? On les agrege.
    consume_search_results();
    grepop_tick();   // recherche dans le contenu : ensemble, passe, fusion (cf. app/grepop.h)
    sizes_pause(grepop_busy());   // la recherche passe avant le calcul des tailles (meme disque)
    double _t_b = now_ms();
    prof_add(PROF_CONSUME, _t_b - _t_a);
    if (_t_b - _t_a > 30.0) LOG("rf #%d: consumes %.1f ms", g_frame_count, _t_b - _t_a);

    // Bascule du mode recherche (differee depuis pane_emit). On ne CANCEL PAS l'index
    // sur toggle OFF -> persistance : repasser en mode recherche reaffiche l'index
    // existant sans re-indexer (sauf si le dossier a change ; voir search-driving).
    if (g_search_toggle >= 0) {
        int ti = g_search_toggle; g_search_toggle = -1;
        if (g_tab_used[ti]) {
            g_tabs[ti].search_mode = !g_tabs[ti].search_mode;
            LOG("toggle pane=%d -> search_mode=%d", ti, g_tabs[ti].search_mode);
        }
    }

    // Mode recherche (toggle ON) : on indexe une fois (request_search), puis chaque frappe
    // n'est qu'un FILTRE en memoire (apply_search_filter, instantane). PERSISTANCE entre
    // modes : si l'index existe pour le dossier courant, on le reutilise (pas de re-walk).
    if (P->search_mode) {
        int has_index = (P->searching || P->search_done);
        int dir_changed = has_index && strcmp(P->search_root, P->dir) != 0;
        if (!has_index || dir_changed) {
            if (has_index) cancel_search(P, g_active);     // libere l'index pour l'ancien dossier
            request_search(P, g_active);                   // (re)lance l'indexation
        }
        if (strcmp(P->search_query, P->filter_input) != 0) {
            apply_search_filter(P, P->filter_input);
            P->presel_pending = P->filter_input[0] != 0;   // 1er resultat choisi (cf. presel_first)
            P->presel_gen = g_sel_gen;
        }
    } else {
        if (strcmp(P->filter, P->filter_input) != 0) {
            filter_update(P->filter_input);
            P->presel_pending = P->filter_input[0] != 0;
            P->presel_gen = g_sel_gen;
        }
    }

    // (Plus de search_flatten ici : architecture C1, le tri est fait une fois dans
    //  final_merge.)
    double _t_d = now_ms();
    prof_add(PROF_FILTER, _t_d - _t_b);

    // Recapitulatif MULTI-SELECTION : recalcule seulement quand la selection a CHANGE, ou
    // qu'on a change de panneau. Sans cette garde on reparcourrait toute la liste a chaque
    // image -- apres un Ctrl+A sur cent mille fichiers, a 165 images par seconde, c'est
    // intenable. Exception : tant qu'une taille de dossier manque, on repasse a intervalle
    // borne, le temps que le parcours recursif la fournisse (la selection, elle, n'a pas
    // bouge : rien d'autre ne reveillerait le calcul).
    if (inspector_is_open()) {
        static unsigned          s_gen  = 0xFFFFFFFFu;
        static int               s_pane = -1, s_search = -1, s_rows = -1;
        static unsigned long long s_wait = 0;   // instant absolu : u64 ms (JAMAIS float)
        int pidx = (int)(P - g_tabs);
        unsigned long long now = GetTickCount64();
        // Basculer en recherche, ou deplier un dossier, change la SOURCE affichee sans
        // toucher a une seule case `selected` : le compteur de selection ne bougerait pas et
        // le recapitulatif resterait celui d'avant. Deux valeurs O(1) suffisent a le voir.
        int rows = pane_disp_count(P);
        int due = (s_gen != g_sel_gen || s_pane != pidx ||
                   s_search != P->search_mode || s_rows != rows);
        if (!due && inspector_sel_multi() && now - s_wait >= 500) due = 1;
        if (due) {
            s_gen = g_sel_gen; s_pane = pidx; s_wait = now;
            s_search = P->search_mode; s_rows = rows;
            inspector_feed_selection(P);
        }
    }

    // Plus d'inspecteur ouvert, ou plus rien de selectionne : une echeance de chargement en
    // attente n'aurait plus personne pour la consommer, et la boucle principale -- qui borne son
    // sommeil dessus -- se reveillerait sans fin pour rien. On la jette ici.
    if (!inspector_is_open() || P->selected < 0) { g_insp_due = 0.0; g_insp_want[0] = 0; }

    // QuickLook suit l'element courant, comme dans l'Explorateur (rien n'est envoye tant qu'il ne
    // change pas). Et une demande restee sans destinataire le dit : sinon Maj+Espace ne
    // ferait rien, sans un mot.
    if (quicklook_following()) {
        char ap[1024];
        if (current_item_path(ap, sizeof(ap))) quicklook_follow(ap);
    }
    if (quicklook_take_missing()) app_toast("%s", tr(STR_QL_MISSING));

    // L'inspector suit la SELECTION du panneau actif (ne recharge que si le chemin change).
    if (inspector_is_open() && P->selected >= 0) {
        FileEntry *e = pane_disp_entry(P, P->selected);
        if (e) {
            char ap[1024]; ap[0] = 0;
            if (P->disp_active) snprintf(ap, sizeof(ap), "%s", P->disp[P->selected].path);
            else                entry_abs_path(P, pane_filt(P)[P->selected], ap, sizeof(ap));
            if (ap[0]) {
                char lbl[48];
                files_type_label(e, lbl, sizeof(lbl));
                insp_feed(ap, e->name, lbl, e->is_dir, e->size);

                // Clic droit SUR L'IMAGE : meme menu que sur le fichier dans la liste. On reprend
                // les deux formes existantes (liste plate / arbre) plutot que d'en inventer une
                // troisieme -- le menu doit etre le meme objet, pas un cousin.
                if (g_rclick && inspector_image_at(g_mouse_x, g_mouse_y)) {
                    snprintf(g_menu_path, sizeof(g_menu_path), "%s", ap);
                    g_menu_is_dir = e->is_dir;
                    g_menu_tree   = P->disp_active ? 1 : 0;
                    // Indice de RENOMMAGE : seul un element de la liste plate (ou une racine
                    // d'arbre) en a un ; plus profond, le renommage inline ne sait pas se poser.
                    if (P->disp_active)
                        g_menu_rename_idx = (P->disp[P->selected].depth == 0)
                                          ? (int)(e - P->files.entries) : -1;
                    else
                        g_menu_rename_idx = pane_filt(P)[P->selected];
                    menu_open_for_item(g_menu_rename_idx, w, h);
                    g_rclick = 0;   // consomme : sinon la construction de frame le refermerait
                }
            }
        }
    }

    int count = 0;
    ime_frame_begin();
    focus_frame_begin();   // les elements focusables se redeclarent a chaque frame
    Shape *shapes = build_frame_ui(w, h, &count);
    view_follow(P);   // tailles et lecture a l'avance suivent la zone visible (cf. view_follow)
    focus_frame_end();
    ime_frame_end(hwnd);   // le champ actif a signale son curseur pendant le dessin
    double _t_e = now_ms();
    prof_add(PROF_BUILD, _t_e - _t_d);
    if (_t_e - _t_d > 30.0) LOG("rf #%d: build_frame_ui %.1f ms (shapes=%d)", g_frame_count, _t_e - _t_d, count);

    // Un atlas de glyphes a ete vide pendant la construction (plein -> flush) : les shapes
    // emises AVANT le flush referencent des UV perimees. On affiche quand meme (1 frame
    // imparfaite, ~16 ms) mais on redessine aussitot une frame propre.
    if (g_font.flushed || g_menu_font.flushed) {
        g_font.flushed = 0; g_menu_font.flushed = 0;
        g_dirty = 1;
        LOG("rf #%d: atlas de glyphes vide (plein) -> re-frame", g_frame_count);
    }

    // Les evenements de clic sont consommes : on les efface apres la construction.
    g_click = 0;
    g_dblclick = 0;
    g_rclick = 0;
    g_rpress = 0;
    g_mclick = 0;   // manquait ici : l'en-tete de colonne, seul preneur, devait l'avaler lui-meme
    // Relachement : le bouton arme a eu sa chance (lache dessus : il a agi ; ailleurs : rien).
    if (g_release) { g_release = 0; g_btn_armed = 0; }
    // Bouton arme par cet appui : la souris reste a nous jusqu'au relachement, meme lache hors
    // de la fenetre -- sinon WM_LBUTTONUP n'arriverait pas et le bouton resterait arme.
    if (g_btn_armed && g_lbtn_held && GetCapture() != hwnd) SetCapture(hwnd);

    // Go To : Ctrl+Entree/Ctrl+clic -> ouvrir le chemin dans un NOUVEL onglet du panneau focalise.
    if (g_newtab_path[0]) {
        PaneNode *l = g_focus_leaf;
        if (l && l->kind == NODE_LEAF && l->ntabs < MAX_TABS) {
            int nt = tab_alloc(g_newtab_path);                  // cree l'onglet + lance le scan
            if (nt >= 0) { l->tabs[l->ntabs++] = nt; l->active = l->ntabs - 1; focus_leaf_set(l); }
        }
        g_newtab_path[0] = 0;
    }

    // Actions de barre d'onglets (par panneau), traitees avant la navigation.
    tabs_run_pending();   // clavier / palette : panneau focus
    if (g_tabnew_leaf)   { PaneNode *l = g_tabnew_leaf;   g_tabnew_leaf = NULL;   leaf_new_tab(l); }
    if (g_tabbg_leaf)    { PaneNode *l = g_tabbg_leaf;    g_tabbg_leaf = NULL;
                           leaf_new_tab_bg(l, g_tabbg_dir); g_tabbg_dir[0] = 0; }
    // Dossier confie par une instance qui vient de se lancer. Contrairement au clic milieu,
    // l'onglet passe AU PREMIER PLAN et la fenetre se montre : quelqu'un vient de demander a
    // VOIR ce dossier depuis une autre application, une reponse invisible ne repondrait pas.
    if (g_extopen_dir[0]) {
        PaneNode *l = g_focus_leaf;
        if (g_extopen_mode == FC_OPEN_SAME_TAB) {
            // L'onglet courant y va, comme une navigation : meme chemin que "Ouvrir l'emplacement".
            if (g_extopen_sel[0]) {
                snprintf(g_locnav_dir,  sizeof(g_locnav_dir),  "%s", g_extopen_dir);
                snprintf(g_locnav_name, sizeof(g_locnav_name), "%s", g_extopen_sel);
            } else {
                snprintf(g_nav_path, sizeof(g_nav_path), "%s", g_extopen_dir);
            }
        } else if (l && l->kind == NODE_LEAF && l->ntabs < MAX_TABS) {
            int nt = tab_alloc(g_extopen_dir);
            if (nt >= 0) {
                l->tabs[l->ntabs++] = nt; l->active = l->ntabs - 1; focus_leaf_set(l);
                if (g_extopen_sel[0]) {   // pose APRES tab_alloc : son scan remet select_after a zero
                    snprintf(g_tabs[nt].select_after,     sizeof(g_tabs[nt].select_after),     "%s", g_extopen_sel);
                    snprintf(g_tabs[nt].select_after_dir, sizeof(g_tabs[nt].select_after_dir), "%s", g_tabs[nt].dir);
                }
            }
        }
        LOG("rattachement : \"%s\" (mode %d, selection \"%s\")", g_extopen_dir, g_extopen_mode, g_extopen_sel);
        g_extopen_dir[0] = 0; g_extopen_sel[0] = 0; g_extopen_mode = FC_OPEN_AUTO;
        if (IsIconic(g_hwnd)) ShowWindow(g_hwnd, SW_RESTORE);
        SetForegroundWindow(g_hwnd);
        g_dirty = 1;
    }
    if (g_tabclose_leaf) { PaneNode *l = g_tabclose_leaf; int p = g_tabclose_pos;
                           g_tabclose_leaf = NULL; g_tabclose_pos = -1; leaf_close_tab(l, p); }
    if (g_tabxclose_leaf) {   // fermetures MULTIPLES (menu des onglets). De la fin vers le
        PaneNode *l = g_tabxclose_leaf;             // debut : les indices restants ne bougent pas.
        int mode = g_tabxclose_mode, i = g_tabxclose_pivot;
        g_tabxclose_leaf = NULL;
        if (l->used && l->kind == NODE_LEAF && i >= 0 && i < l->ntabs) {
            if      (mode == 1) { for (int k = l->ntabs - 1; k >= 0; k--) if (k != i) leaf_close_tab(l, k); }
            else if (mode == 2) { for (int k = i - 1; k >= 0; k--) leaf_close_tab(l, k); }
            else if (mode == 3) { for (int k = l->ntabs - 1; k > i; k--) leaf_close_tab(l, k); }
        }
    }
    if (g_tabdup_leaf) {      // duplication (menu des onglets) : insere apres l'original
        PaneNode *l = g_tabdup_leaf;
        int i = g_tabdup_pos;
        g_tabdup_leaf = NULL;
        if (l->used && l->kind == NODE_LEAF && l->ntabs < MAX_TABS && i >= 0 && i < l->ntabs) {
            int nt = tab_alloc(g_tabs[l->tabs[i]].dir);
            if (nt >= 0) {
                for (int k = l->ntabs; k > i + 1; k--) l->tabs[k] = l->tabs[k - 1];
                l->tabs[i + 1] = nt;
                l->ntabs++;
                l->active = i + 1;
                focus_leaf_set(l);
            }
        }
    }
    if (g_tabactivate >= 0) {
        int t = g_tabactivate; g_tabactivate = -1;
        PaneNode *l = leaf_with_tab(g_root, t);
        if (l) for (int i = 0; i < l->ntabs; i++) if (l->tabs[i] == t) { leaf_activate_tab(l, i); break; }
    }

    // Arbre + focus (avant la navigation : ils changent le panneau actif P).
    // Ordre : on donne le focus AVANT de fermer (fermer une feuille focus la recible).
    // Popup d'options du chemin : les cinq actions "ouvrir". Traite AVANT g_split_req, dont
    // deux d'entre elles se servent -- on pose la demande de split et la suite du bloc
    // l'execute dans la meme frame.
    if (g_path_req) {
        int    pa = g_path_req; g_path_req = 0;
        const char *pd = g_path_req_dir;
        switch (pa) {
            case ACT_PATH_SUBFOLDERS:   g_search_toggle = g_active; break;
            // Menu d'une entree de la barre laterale (pd = son chemin).
            case ACT_SB_EXPAND:         sbt_toggle(pd); settings_mark_dirty(); break;
            case ACT_SB_NEWTAB:         snprintf(g_newtab_path, sizeof(g_newtab_path), "%s", pd); g_dirty = 1; break;   // traite a la frame suivante
            case ACT_SB_OTHER:          snprintf(g_sb_other_path, sizeof(g_sb_other_path), "%s", pd); g_dirty = 1; break;
            case ACT_SB_COPYPATH: {     // entre guillemets, comme "Copier le chemin d'acces"
                char q[1100];
                snprintf(q, sizeof(q), "\"%s\"", pd);
                fileops_copy_text(q, g_hwnd);
                break;
            }
            case ACT_PATH_INSPECTOR:    inspector_toggle(); break;
            // Les volets clonent le dossier du panneau FOCUS, soit la cible du popup.
            case ACT_PATH_SPLIT_RIGHT:  g_split_req = SPLIT_V; break;
            case ACT_PATH_SPLIT_BOTTOM: g_split_req = SPLIT_H; break;
            case ACT_PATH_NEWTAB:       g_tabnew_leaf = g_focus_leaf; break;
            case ACT_PATH_CLOSETAB:
                if (g_focus_leaf) { g_tabclose_leaf = g_focus_leaf; g_tabclose_pos = g_focus_leaf->active; }
                break;
            case ACT_PATH_OPTIONS:
                options_open();
                break;
            case ACT_PATH_EXPLORER: {   // ouvre CE dossier dans l'Explorateur de Windows
                wchar_t wdir[1024];
                if (MultiByteToWideChar(CP_UTF8, 0, pd, -1, wdir, 1024) > 0)
                    ShellExecuteW(g_hwnd, L"open", L"explorer.exe", wdir, NULL, SW_SHOWNORMAL);
                break;
            }
            case ACT_PATH_SELINVERT:    command_app_action(CMDA_SELECT_INVERT); break;   // panneau focus = cible du popup
            case ACT_PATH_CONSOLE: {    // console avec CE dossier comme repertoire courant
                wchar_t wdir[1024];
                if (MultiByteToWideChar(CP_UTF8, 0, pd, -1, wdir, 1024) > 0)
                    ShellExecuteW(g_hwnd, L"open", L"cmd.exe", NULL, wdir, SW_SHOWNORMAL);
                break;
            }
        }
    }
    if (g_split_req >= 0) { SplitDir d = (SplitDir)g_split_req; g_split_req = -1; focus_split(d); }
    if (g_focus_req)      { PaneNode *f = g_focus_req; g_focus_req = NULL; focus_leaf_set(f); }
    if (g_close_req)      { PaneNode *c = g_close_req; g_close_req = NULL; leaf_close(c); }
    if (g_drop_tab >= 0)  { int dt = g_drop_tab; g_drop_tab = -1; apply_drop(dt, g_drop_x, g_drop_y); }
    if (g_pdrop_leaf)     { PaneNode *l = g_pdrop_leaf; g_pdrop_leaf = NULL; apply_panel_drop(l, g_pdrop_x, g_pdrop_y); }

    // Une correspondance ACTIVEE dans le popup de recherche : aller au dossier et selectionner le
    // fichier a l'arrivee -- le meme chemin qu'un emplacement clique -- et l'apercu se cale sur
    // la ligne des que le fichier s'affiche (il attend par chemin, la navigation est asynchrone).
    if (g_grepop_go_line > 0) {
        char ap[1200];
        files_path_join(ap, sizeof(ap), g_grepop_go_dir, g_grepop_go_name);
        inspector_goto_line(ap, g_grepop_go_line);
        snprintf(g_locnav_dir,  sizeof(g_locnav_dir),  "%s", g_grepop_go_dir);
        snprintf(g_locnav_name, sizeof(g_locnav_name), "%s", g_grepop_go_name);
        g_grepop_go_line = 0;
    }
    // Ctrl+Entree dans le popup : les FICHIERS trouves (un par fichier, pas par ligne) ranges
    // dans une collection au nom de la phrase, qu'on ouvre. On y trie, copie, compresse... avec
    // les gestes ordinaires du listing. La meme phrase reutilise sa collection (videe d'abord) :
    // relancer une recherche ne doit pas en empiler les copies.
    if (grepop_take_tocol_req()) {
        if (grepop_has_results()) {
            char name[600];
            snprintf(name, sizeof(name), tr(STR_GREP_COL_NAME), g_grepop_query);
            {   // le nom d'une collection est borne : couper sur un caractere entier, pas au milieu
                int cut = COL_NAME_MAX - 1;
                while (cut > 0 && ((unsigned char)name[cut] & 0xC0) == 0x80) cut--;
                if ((int)strlen(name) > COL_NAME_MAX - 1) name[cut] = 0;
            }
            int id = -1;
            for (int k = 0; k < col_count() && id < 0; k++)
                if (strcmp(col_name(col_id_at(k)), name) == 0) id = col_id_at(k);
            if (id < 0) id = col_create(name);
            else while (col_item_count(id) > 0) {
                char old[1200]; snprintf(old, sizeof(old), "%s", col_item(id, 0));
                if (!col_remove(id, old)) break;
            }
            if (id > 0) {
                // Les correspondances arrivent groupees par fichier : un fichier commence la ou
                // son indice change.
                for (int i = 0; i < g_grepop_res.n; i++) {
                    if (i > 0 && g_grepop_res.hit_file[i] == g_grepop_res.hit_file[i - 1]) continue;
                    char ap[1200]; grepop_hit_path(i, ap, sizeof(ap));
                    col_add(id, ap);
                }
                char cp[64]; col_path_for(id, cp, sizeof(cp));
                grepop_remember_dest(cp);   // y rouvrir le popup ramene a la liste
                g_col_nav_req = id;
                settings_mark_dirty();
            }
        }
        grepop_close();
    }
    // Navigation demandee : on lance juste un scan en arriere-plan (non bloquant).
    // L'ancienne liste reste affichee jusqu'a l'arrivee du resultat (WM_APP).
    // Une seule navigation par frame (priorite : historique > remonter > entrer > chemin).
    // Ctrl+clic dans l'arbre de la barre : l'AUTRE panneau prend le focus et y va. Seul, le
    // panneau courant fait l'affaire -- le geste reste un clic, pas une impasse.
    if (g_sb_other_path[0]) {
        PaneNode *dst = other_leaf();
        if (dst) focus_leaf_set(dst);
        snprintf(g_nav_path, sizeof(g_nav_path), "%s", g_sb_other_path);
        g_sb_other_path[0] = 0;
    }
    if (g_nav_back) {
        g_nav_back = 0;
        navigate_back();
    } else if (g_nav_forward) {
        g_nav_forward = 0;
        navigate_forward();
    } else if (g_nav_up) {
        g_nav_up = 0; g_nav_into = -1;
        do_navigate_up();
    } else if (g_nav_into >= 0) {
        int idx = g_nav_into; g_nav_into = -1;
        do_navigate_into(idx);
    } else if (g_locnav_dir[0]) {   // Emplacement clique (recherche) / cible d'un .lnk :
        char d2[1024], nm2[520];    // naviguer PUIS re-selectionner le fichier a l'arrivee.
        snprintf(d2,  sizeof(d2),  "%s", g_locnav_dir);
        snprintf(nm2, sizeof(nm2), "%s", g_locnav_name);
        g_locnav_dir[0] = 0; g_locnav_name[0] = 0;
        navigate_to(d2);                                  // sort de la recherche, scan asynchrone
        if (strcmp(d2, P->dir) == 0 && !P->scanning) {
            // Cible == dossier courant (racine de la recherche, .lnk local...) : navigate_to
            // est revenu SANS scan -> selection directe dans le listing courant.
            g_sel_gen++;   // ecriture directe : cf. l'invariant de g_sel_gen
            for (int i2 = 0; i2 < P->files.count; i2++) P->files.entries[i2].selected = 0;
            P->selected = -1; P->anchor = -1;
            for (int i2 = 0; i2 < P->filtered_count; i2++) {
                FileEntry *e2 = &P->files.entries[P->filtered[i2]];
                if (strcmp(e2->name, nm2) == 0) {
                    e2->selected = 1;
                    P->selected = i2; P->anchor = i2;
                    g_scroll_to_sel = 1;   // amener la ligne a l'ecran
                    break;
                }
            }
        } else {
            // POSE APRES navigate_to : kick_scan remet select_after a zero en debut de nav.
            snprintf(P->select_after,     sizeof(P->select_after),     "%s", nm2);
            snprintf(P->select_after_dir, sizeof(P->select_after_dir), "%s", d2);
        }
    } else if (g_nav_path[0]) {
        char p[1024];
        snprintf(p, sizeof(p), "%s", g_nav_path);
        g_nav_path[0] = 0;
        navigate_to(p);
    } else if (g_tree_toggle_path[0]) {     // arbre : plier/deplier un dossier (anime)
        char p[1024];
        snprintf(p, sizeof(p), "%s", g_tree_toggle_path);
        g_tree_toggle_path[0] = 0;
        texp_finish_now();                  // une anim en cours ? on la finalise d'abord
        if (g_anim_enabled && !P->group_date) {
            int pidx = (int)(P - g_tabs);
            if (tree_is_expanded(P, p)) {   // REPLIER : garde deplie, anime t 1->0, repli reel a la fin
                snprintf(g_texp_path, sizeof(g_texp_path), "%s", p);
                g_texp_pane = pidx; g_texp_t = 1.0f; g_texp_target = 0;
            } else {                        // DEPLIER : deplie tout de suite, anime t 0->1
                tree_expand_path(P, p);
                snprintf(g_texp_path, sizeof(g_texp_path), "%s", p);
                g_texp_pane = pidx; g_texp_t = 0.0f; g_texp_target = 1;
            }
        } else {
            tree_toggle_path(P, p);         // animations off : instantane
        }
        g_dirty = 1;
    } else if (g_tree_open_path[0]) {        // arbre : ouvrir une entree (Entree / double-clic fichier)
        char p[1024];
        snprintf(p, sizeof(p), "%s", g_tree_open_path);
        int is_dir = g_tree_open_is_dir;
        g_tree_open_path[0] = 0;
        // Corbeille : le chemin est celui d'AVANT suppression, il ne mene plus nulle part.
        if (strcmp(P->dir, BIN_PATH) == 0) { /* rien a ouvrir */ }
        else if (is_dir || zip_is_archive_name(p)) navigate_to(p);   // archive .zip : on y entre
        else        open_file_reported(p);
        g_dirty = 1;
    }

    // Animation de depliage/repliage (arbre) : ease de la progression + repli REEL a la fin.
    if (g_texp_path[0]) {
        float tgt = (float)g_texp_target;
        g_texp_t += (tgt - g_texp_t) * 0.28f;        // ease-out (meme style que les autres popups)
        float d = tgt - g_texp_t;
        if (d * d < 0.0004f) {                       // arrive : on fige et on commit
            g_texp_t = tgt;
            if (g_texp_target == 0 && g_texp_pane >= 0 && g_texp_pane < MAX_TABS && g_tab_used[g_texp_pane])
                tree_collapse_path(&g_tabs[g_texp_pane], g_texp_path);   // repli reel differe
            g_texp_path[0] = 0; g_texp_pane = -1;
        }
        g_dirty = 1;
    }

    // Met a jour l'ensemble surveille (apres nav/onglets/arbre : les dossiers visibles
    // ont pu changer). Ne reveille le watcher que si l'ensemble a reellement change.
    double _t_f = now_ms();
    prof_add(PROF_ACTIONS, _t_f - _t_e);
    if (inspector_pump()) g_dirty = 1;   // apercu : recharger un fichier qui s'est calme
    fileops_pump();         // resultats des copies/suppressions terminees
    drives_pump();          // avant le watcher : un panneau evacue change l'ensemble surveille
    update_watcher_set();
    double _t_g = now_ms();
    prof_add(PROF_WATCH, _t_g - _t_f);
    if (_t_g - _t_f > 30.0) LOG("rf #%d: update_watcher_set %.1f ms", g_frame_count, _t_g - _t_f);

    {
        // Une SEULE regeneration de mips pour toutes les icones posees pendant la frame, juste
        // avant de dessiner -- donc a jour pour ce qu'on s'apprete a montrer.
        icons_pump();

        // Rendu en bandes, une par atlas de police (cf. appwin_draw_passes) : UI principale,
        // texte de la LISTE (petite police, au-dessus des cartes, sous les overlays), menu
        // contextuel (petite police), puis les popups.
        appwin_draw_passes(shapes, count, g_overlay_start, g_menu_shape_start, g_menu_shape_n, w, h);
    }
    double _t_h = now_ms();
    prof_add(PROF_DRAW, _t_h - _t_g);
    if (_t_h - _t_g > 30.0) LOG("rf #%d: renderer_draw %.1f ms (shapes=%d)", g_frame_count, _t_h - _t_g, count);

    renderer_present();
    if (renderer_device_lost()) gpu_device_recover();   // veille/reset driver : tout recreer
    double _t_i = now_ms();
    prof_add(PROF_PRESENT, _t_i - _t_h);
    if (_t_i - _t_h > 30.0) LOG("rf #%d: present %.1f ms", g_frame_count, _t_i - _t_h);

    double _dt = now_ms() - _t_frame;
    if (_dt > 30.0) LOG("rf #%d SLOW (%.1f ms, shapes=%d)", g_frame_count, _dt, count);
    // Mesure bout en bout, INDEPENDANTE de la somme des phases : c'est ce qui permet de
    // reperer du temps non couvert par le decoupage plutot que de le supposer nul.
    prof_add(PROF_TOTAL, _dt);
    prof_frame_end();
}

// Un panneau est-il en cours de chargement avec qq chose A ANIMER ? Si oui, la boucle
// principale rend a ~30 FPS au lieu de dormir.
// IMPORTANT : pour la recherche, on ne considere "busy" que si search_mode=1 (l'user
// regarde l'overlay spinner). Une recherche en pre-index (search_mode=0) tourne en
// arriere-plan sans animation visible -- on reveille via WM_APP quand le worker poste.
static int any_pane_busy(void) {
    for (int i = 0; i < MAX_TABS; i++) {
        if (!g_tab_used[i]) continue;
        Pane *p = &g_tabs[i];
        if (p->scanning) return 1;
        if (p->search_mode && p->searching && !p->search_done) return 1;
    }
    // Parcours du voisinage reseau : le rouet de la section doit TOURNER pendant ce temps. Sans
    // cette ligne, la boucle se rendormait entre deux messages et il se figeait par a-coups --
    // il ne repartait qu au reveil suivant (un mouvement de souris, l arrivee d un resultat).
    if (shares_pending()) return 1;
    // Copie / suppression en cours dans le worker : l'indicateur d'activite doit tourner, sinon
    // la seule trace d'une operation longue serait la boite du shell -- que l'utilisateur peut
    // avoir masquee derriere la fenetre.
    if (fileops_busy()) return 1;
    // Rechargement d'apercu en attente : cf. inspector_reload_pending.
    if (inspector_reload_pending()) return 1;
    // Recherche dans le contenu en vol : son rouet et son avancement doivent bouger.
    if (grepop_busy()) return 1;
    return 0;
}

// L'icone de la FENETRE (barre de titre, barre des taches, Alt+Tab) : le logo de comet_logo.h,
// le meme que celui de l'executable, dans un DIB 32 bits a alpha droit. `sz` = cote en pixels.
static HICON make_comet_icon(int sz) {
    int W = sz, H = sz;
    unsigned char *buf = (unsigned char *)calloc((size_t)W * H, 4);   // BGRA, 0 = transparent
    if (!buf) return NULL;
    comet_logo_raster(buf, sz);

    BITMAPV5HEADER bi; memset(&bi, 0, sizeof(bi));
    bi.bV5Size = sizeof(bi);
    bi.bV5Width = W; bi.bV5Height = -H;   // hauteur negative = top-down
    bi.bV5Planes = 1; bi.bV5BitCount = 32; bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000; bi.bV5GreenMask = 0x0000FF00;
    bi.bV5BlueMask = 0x000000FF; bi.bV5AlphaMask = 0xFF000000;
    HDC hdc = GetDC(NULL);
    void *bits = NULL;
    HBITMAP color = CreateDIBSection(hdc, (BITMAPINFO *)&bi, DIB_RGB_COLORS, &bits, NULL, 0);
    ReleaseDC(NULL, hdc);
    HICON icon = NULL;
    if (color && bits) {
        memcpy(bits, buf, (size_t)W * H * 4);
        HBITMAP mask = CreateBitmap(W, H, 1, 1, NULL);   // masque vide (ignore en 32 bits alpha)
        ICONINFO ii; memset(&ii, 0, sizeof(ii));
        ii.fIcon = TRUE; ii.hbmColor = color; ii.hbmMask = mask;
        icon = CreateIconIndirect(&ii);
        DeleteObject(mask);
    }
    if (color) DeleteObject(color);
    free(buf);
    return icon;
}

// --- RATTACHEMENT a une instance deja lancee --------------------------------------------------
// Quand le systeme nous lance pour montrer un dossier (Win+E, double-clic depuis l'Explorateur,
// un "afficher dans le dossier" d'une autre application), il cree un PROCESSUS de plus, donc une
// FENETRE de plus. Repete, l'usage ordinaire fabrique des fenetres que personne n'a demandees.
// Le processus qui vient de naitre confie donc son chemin a celui qui tourne deja, et s'efface.
//
// C'est la FENETRE qu'on cherche, pas un mutex : s'il n'y a pas de fenetre, il n'y a personne a
// qui parler -- la condition qu'on teste est exactement celle qui nous interesse.
//
// Et c'est l'instance RECEVEUSE qui tranche, pas nous : le reglage vit chez elle, deja charge.
// Le nouveau processus n'a donc aucune configuration a lire avant de savoir quoi faire, ce qui
// lui evite de toucher au disque -- et surtout au journal, qu'il TRONQUE en l'ouvrant.

static BOOL CALLBACK fc_find_window_cb(HWND h, LPARAM lp) {
    char cls[64];
    if (IsWindowVisible(h) && GetClassNameA(h, cls, (int)sizeof(cls)) &&
        strcmp(cls, "FileCometWindow") == 0) { *(HWND *)lp = h; return FALSE; }
    return TRUE;
}

// 1 si le chemin a ete pris en charge ailleurs (il n'y a alors plus rien a faire ici). `sel` :
// l'element a selectionner dans `dir` ("" = aucun) ; `mode` : FC_OPEN_*.
static int fc_handoff(const char *dir, const char *sel, int mode) {
    HWND target = NULL;
    // EnumWindows rend les fenetres dans l'ordre de PROFONDEUR : la premiere des notres est
    // celle du dessus, donc la derniere utilisee. C'est la plus proche de "celle que
    // l'utilisateur regarde", et ca ne demande de tenir aucun etat.
    EnumWindows(fc_find_window_cb, (LPARAM)&target);
    if (!target) return 0;

    // L'autorisation de passer devant se DONNE, elle ne se prend pas : sans elle le receveur
    // ne pourrait que clignoter dans la barre des taches.
    DWORD pid = 0;
    GetWindowThreadProcessId(target, &pid);
    if (pid) AllowSetForegroundWindow(pid);

    static FcOpenMsg m;
    memset(&m, 0, sizeof(m));
    m.mode = mode;
    snprintf(m.dir, sizeof(m.dir), "%s", dir);
    snprintf(m.sel, sizeof(m.sel), "%s", sel ? sel : "");
    COPYDATASTRUCT cd;
    cd.dwData = FC_COPY_MAGIC2;
    cd.cbData = (DWORD)sizeof(m);
    cd.lpData = &m;
    DWORD_PTR res = 0;
    // Delai borne : une instance figee ne doit pas nous figer a notre tour. L'appel echoue
    // aussi quand l'elevation differe -- UIPI bloque le message entre niveaux d'integrite.
    // Dans tous ces cas on repart sur notre propre fenetre : refuser en silence serait pire.
    if (!SendMessageTimeoutA(target, WM_COPYDATA, 0, (LPARAM)&cd,
                             SMTO_ABORTIFHUNG | SMTO_BLOCK, 3000, &res))
        return 0;
    return res != 0;   // 0 = le receveur a REFUSE (reglage desactive) : on ouvre notre fenetre
}

// =============================== § Popups ===================================================
// Chaque popup est DECRIT au kit (ui/popup.h) : drapeau d'ouverture, survol, fermeture. Le kit en
// tire la pile des popups ouverts, et les memes regles pour tous -- clic hors d'eux, Echap,
// clic droit, molette et survol bloques dessous, un seul a la fois.
static void fc_menu_close(void)     { g_menu_open = 0; shellmenu_free(); }
// Un choix deja fait (g_rdrop_do) attend la frame suivante pour s'executer : ne pas l'annuler.
static void fc_rdrop_close(void)    { if (g_rdrop_do < 0) dnd_rdrop_finish(0); }
static void fc_bm_confirm_close(void) { g_bm_confirm = 0; g_bm_confirm_idx = -1; focus_set(0); }
static int fc_over_bm_confirm(void) {
    if (!g_bm_confirm) return 0;
    float px, py, pw, ph, ox, oy, ow, oh, ax, ay, aw, ah;
    bm_confirm_geom(g_surf_w, g_surf_h, &px, &py, &pw, &ph, &ox, &oy, &ow, &oh, &ax, &ay, &aw, &ah);
    return g_mouse_x >= px && g_mouse_x < px + pw && g_mouse_y >= py && g_mouse_y < py + ph;
}

static Popup g_popups[] = {
    { &g_menu_open,       mouse_over_menu,     fc_menu_close,       0 },
    { &g_colpop_open,     mouse_over_colmenu,  NULL,                POPUP_SIMPLE },
    { &g_tabmenu_open,    mouse_over_tabmenu,  NULL,                POPUP_SIMPLE },
    { &g_rdrop_pending,   mouse_over_rdmenu,   fc_rdrop_close,      POPUP_SIMPLE },
    { &g_hampop_open,     mouse_over_hampop,   NULL,                POPUP_SIMPLE },
    { &g_histpop_open,    mouse_over_histpop,  NULL,                POPUP_SIMPLE },
    { &g_colrm_open,      mouse_over_colrm,    NULL,                POPUP_SIMPLE },
    { &g_tabsw_open,      mouse_over_tabsw,    NULL,                0 },
    { &g_tfpop_open,      mouse_over_tfpop,    NULL,                0 },
    { &g_bcpop_open,      mouse_over_bcpop,    NULL,                POPUP_MODAL },
    { &g_goto_open,       mouse_over_goto,     NULL,                POPUP_MODAL },
    { &g_cmd_open,        mouse_over_cmd,      NULL,                POPUP_MODAL },
    { &g_opt_open,        options_over,        options_close,       POPUP_MODAL },
    { &g_grepop_open,     mouse_over_grepop,   grepop_close,        POPUP_MODAL },
    { &g_bm_confirm,      fc_over_bm_confirm,  fc_bm_confirm_close, POPUP_MODAL },
    { &g_netadd_open,     netadd_over,         netadd_close_request, POPUP_MODAL },
    { &g_sr_open,         saferename_over,     saferename_close_request, POPUP_MODAL },
    { &g_nl_open,         netlogin_over,       netlogin_close_request,   POPUP_MODAL },
    { &g_cme_open,        ctxedit_over,        ctxedit_close_request,    POPUP_MODAL },
    { &g_fcp_open,        foldercmp_over,      foldercmp_click_outside,  POPUP_MODAL },
    { &g_zc_open,         zipops_card_over,    zipops_card_close,   POPUP_MODAL },
    { &g_cq_open,         copyui_conflict_over, copyui_conflict_close, POPUP_MODAL },
    { &g_webnew_open,     webui_new_over,      NULL,                POPUP_SIMPLE },
};

static void fc_popups_register(void) {
    for (int i = 0; i < (int)(sizeof(g_popups) / sizeof(g_popups[0])); i++) popup_register(&g_popups[i]);
}

// Le survol et la molette s'arretent ici : sur un popup, sous un popup modal, ou sur le popup de
// taille d'affichage (affiche au survol, il n'a pas d'ouverture a gerer).
static int fc_hover_blocked(void) { return popup_blocks() || mouse_over_viewpop() || zipops_progress_over() || copyui_fails_over() || foldercmp_tray_over(); }

// Position de la fenetre a l'ecran, pour la regle de la bande de titre (cf. popup.h).
static void fc_popup_title_resolve(HWND hwnd) {
    int before = popup_any_open();
    RECT rw; GetWindowRect(hwnd, &rw);
    popup_title_resolve(rw.left, rw.top);
    if (popup_any_open() != before) g_dirty = 1;
}

// =============================== Crochets du squelette ======================================
// La boucle, la fenetre et la cadence appartiennent au kit (ui/appwin.c). File Comet n'y
// branche que ce qui lui est propre.

static void fc_render(HWND hwnd) { if (g_ready) render_frame(hwnd); }
static void fc_dpi_changed(void) { if (g_ready) dpi_rebuild_fonts(); }

// Zone des boutons de fenetre : gardee CLIENTE (clics geres par nous dans WM_LBUTTONDOWN,
// fiables, contrairement aux codes HT* natifs sur Windows 11) -> elle prime sur la fine zone de
// redimensionnement du haut.
static int fc_keep_client(HWND hwnd, int x, int y) {
    RECT rc; GetClientRect(hwnd, &rc);
    return y < (int)top_band_h() && x >= rc.right - (int)WINBTN_CLUSTER;
}

// A chaque tour de boucle : sauvegarde differee, signes de vie du journal, perte de GPU simulee.
static void fc_tick(HWND hwnd) {
    settings_flush_if_due(hwnd);   // sauvegarde JSON differee (debounce ~1 s apres un changement)

    // Compteur d'iterations : signe de vie a haute frequence (toutes les 30 iters)
    // pour distinguer "boucle morte" de "render_frame qui ne revient pas".
    static long _iter = 0;
    _iter++;
    if (_iter % 30 == 0)
        LOG("iter %ld (g_dirty=%d busy=%d)", _iter, g_dirty, any_pane_busy());

    // Perte de GPU SIMULEE (--simulate-gpu-loss) : a 5 s, sur le Present d'une frame qu'on
    // demande expres ; a 10 s, armee sur le prochain redimensionnement -- le chemin du crash
    // rapporte pendant une installation de pilote. Il faut alors maximiser ou retailler.
    if (g_sim_gpu_loss) {
        static int    sim_stage = 0;
        static double sim_t0 = 0.0;
        double tn = now_ms();
        if (sim_t0 == 0.0) sim_t0 = tn;
        if (sim_stage == 0 && tn - sim_t0 >= 5000.0) {
            sim_stage = 1; renderer_simulate_loss(1); g_dirty = 1;
            LOG("simulation: perte du GPU armee sur le prochain Present");
        } else if (sim_stage == 1 && tn - sim_t0 >= 10000.0) {
            sim_stage = 2; renderer_simulate_loss(2);
            LOG("simulation: perte du GPU armee sur le prochain redimensionnement");
        }
    }

    // Heartbeat : etat detaille toutes les 500 ms.
    {
        static double _hb_last = 0;
        static int    _hb_fc   = 0;
        double _now = now_ms();
        if (_now - _hb_last > 500.0) {
            int _fps = g_frame_count - _hb_fc;
            _hb_last = _now; _hb_fc = g_frame_count;
            int _outstanding = (int)search_outstanding(P->search_shared);
            LOG("hb: frames+%d busy=%d P.searching=%d P.done=%d P.files=%d outstanding=%d g_dirty=%d",
                _fps, any_pane_busy(), P->searching, P->search_done,
                P->search_files.count, _outstanding, g_dirty);
            // Atlas d'icones : seulement quand il a bouge (une longue session qui le remplit
            // doit se lire ici -- cases prises, recyclees, entrees evincees).
            static IconStats _is_prev;
            IconStats _is; icons_stats(&_is);
            if (memcmp(&_is, &_is_prev, sizeof(_is)) != 0) {
                _is_prev = _is;
                LOG("icones: petites %d/%d (%d libres), grandes %d/%d (%d libres), cache %d, evincees %d",
                    _is.sm_top, _is.sm_max, _is.sm_free, _is.lg_top, _is.lg_max, _is.lg_free,
                    _is.ficache_n, _is.evicted);
            }
        }
    }
}

// Question posee APRES la frame : la boite pompe des messages, donc des frames, et l'arene ou
// vivent les chemins serait recyclee sous nos pieds.
static void fc_after_frame(HWND hwnd) {
    delperm_flush(hwnd);
    if (grepop_take_browse_req()) {   // la fenetre de Windows est modale : apres l'image
        char picked[1024];
        if (g_grepop_open && pick_folder(hwnd, g_grepop_root[0] == ':' ? "" : g_grepop_root, picked, (int)sizeof(picked))) {
            grepop_set_root(picked);
            g_grepop_focus = 0;
            ef_select_all(&g_grepop_ef, g_grepop_query);
        }
        g_dirty = 1;
    }
}

static void fc_idle(HWND hwnd) {
    // AU REPOS : on pre-construit le menu contextuel du FOND du dossier courant, pour
    // que le clic droit n'ait plus aucun appel COM a faire (les extensions y posent un
    // curseur d'attente, et leur chargement rend le 1er clic lent). On ATTEND la fin du
    // prechauffage : avant ca les DLL ne sont pas toutes chargees et le menu obtenu
    // serait INCOMPLET (l'entree "Ouvrir dans le Terminal" manquait) -- or on le fige
    // dans le cache. Une seule fois par dossier (le build est cache par chemin).
    //
    // SANS L'ATTENDRE : les extensions passent des centaines de ms sur un dossier neuf
    // (633 ms mesurees, dossier vide d'un depot Git), et l'attente ne laissait passer
    // aucun clic -- chaque entree dans un sous-dossier rendait la fenetre sourde le temps
    // qu'elles finissent. Le travail part au thread du shell ; un clic droit arrive avant
    // sa fin l'attend, lui seul.
    // (Jamais pendant qu'un menu est ouvert : le thread du shell sert alors ce menu -- sa
    // construction en fond, puis ses sous-menus et ses commandes.)
    if (shellmenu_startup_warmed() && P && P->dir[0] && !P->search_mode && !g_menu_open) {
        static char   warmed[1024] = "";
        static double warm_t0 = 0.0;
        if (warm_t0 != 0.0 && !shellmenu_async_busy()) {
            LOG("menu du fond prepare en fond : %.0f ms", now_ms() - warm_t0);
            warm_t0 = 0.0;
        }
        if (strcmp(warmed, P->dir) != 0 && shellmenu_warm_dir_async(P->dir, hwnd)) {
            snprintf(warmed, sizeof(warmed), "%s", P->dir);
            warm_t0 = now_ms();
        }
    }
}

// Echeances que personne ne viendrait constater : chargement differe de l'apercu,
// rafraichissement regroupe. La plus proche, ou -1.
// Resultats de recherche supprimes AILLEURS : les lignes a l'ecran de chaque panneau affiche
// sont reverifiees toutes les 2 s (app/searchgone.c). Appele a chaque frame ET par le minuteur
// des lecteurs : une fenetre au repos ne dessine rien, et la verification dormirait avec elle.
// Le resultat revient par WM_APP, qui reveille le rendu le temps de retirer les lignes.
static void searchgone_kick(void) {
    int any = 0;
    for (int i = 0; i < MAX_NODES && !any; i++)
        if (g_nodes[i].used && g_nodes[i].kind == NODE_LEAF && g_nodes[i].ntabs > 0) {
            int t = g_nodes[i].tabs[g_nodes[i].active];
            any = t >= 0 && t < MAX_TABS && g_tab_used[t] && g_tabs[t].search_mode && g_tabs[t].search_done;
        }
    if (!any || !searchgone_begin()) return;
    for (int i = 0; i < MAX_NODES; i++)
        if (g_nodes[i].used && g_nodes[i].kind == NODE_LEAF && g_nodes[i].ntabs > 0) {
            int t = g_nodes[i].tabs[g_nodes[i].active];
            if (t >= 0 && t < MAX_TABS && g_tab_used[t]) searchgone_add(&g_tabs[t], t);
        }
    searchgone_submit();
}

static double fc_deadline_ms(void) {
    double v[4] = { insp_due_in_ms(), refresh_due_in_ms(), inspector_due_in_ms(), zipops_progress_due_ms() };
    double best = -1.0;
    for (int i = 0; i < 4; i++)
        if (v[i] >= 0.0 && (best < 0.0 || v[i] < best)) best = v[i];
    return best;
}

// Langue : defaut = celle de Windows ; un choix sauvegarde (JSON) a la priorite.
static void apply_saved_lang(void) {
    Lang sys = i18n_detect_default();
    i18n_set_lang(sys);
    int lang = settings_get_lang();   // -1 si la cle est absente
    // La cle n'est plus ecrite que sur un choix DELIBERE : la trouver, c'est donc que
    // l'utilisateur a demande cette langue-la, et elle prime sur Windows.
    //
    // Sauf pour les reglages ecrits AVANT cette regle, ou la cle etait posee a chaque
    // sauvegarde : la valeur y vaut simplement la langue affichee, sans dire si elle a
    // ete choisie ou seulement subie. On tranche par ce qu'elle contient -- egale a celle
    // de Windows, elle ne prouve aucun choix et on la laisse tomber, ce qui rend le suivi
    // de Windows aux installations existantes. Differente, elle ne peut venir que d'un
    // choix, et on la garde.
    if (lang >= 0 && lang < LANG_COUNT && (Lang)lang != sys) {
        i18n_set_lang((Lang)lang);
        g_lang_explicit = 1;
    }
}

// --- TEST des reglages : "--settings-roundtrip ENTREE SORTIE" ---------------------------------
// Charge ENTREE par le vrai chemin de lecture, reecrit tout dans SORTIE par le vrai chemin
// d'ecriture, et sort -- sans fenetre ni journal. settings_test.bat compare ensuite les fichiers :
// un reglage lu mais jamais ecrit (ou l'inverse) s'y voit tout de suite. Le chemin est IMPOSE
// avant toute lecture : le fichier reel de l'utilisateur n'est jamais ouvert. Par prudence, une
// SORTIE qui porte le nom des vrais reglages est refusee. Le cache des tailles n'est pas ecrit
// (settings_save_json). Codes : 0 = ecrit, 1 = rien ecrit, 2 = arguments invalides.
static int settings_roundtrip(const char *in, const char *out) {
    const char *base = out;
    for (const char *c = out; *c; c++) if (*c == '\\' || *c == '/') base = c + 1;
    if (_strnicmp(base, "FileComet-UserData", 18) == 0) return 2;
    QueryPerformanceFrequency(&g_qpc_freq);   // now_ms / LOG
    g_log_t0 = now_ms();
    settings_set_path(in);   // EN PREMIER : tout ce qui suit lit les reglages (langue comprise)
    InitializeCriticalSection(&g_mailbox_lock);   // les onglets charges lancent leur listage
    apply_saved_lang();
    cols_default();                 // memes defauts qu'au lancement, AVANT la surcharge du fichier
    command_snapshot_defaults();
    settings_load();
    settings_set_path(out);
    return settings_save_json(NULL) ? 0 : 1;
}

int main(int argc, char **argv) {
    opt_capture_defaults();   // AVANT tout chargement de reglages (cf. opt_capture_defaults)
    // Les arguments en UTF-8, relus dans la ligne de commande UNICODE. Le `argv` du CRT est dans la
    // page de code ANSI : un dossier "ete" accentue y arrivait en octets cp1252 -- lus ensuite
    // comme de l'UTF-8, donc un chemin introuvable -- et un nom japonais en "?". Le tableau vit
    // aussi longtemps que le processus.
    {
        int wargc = 0;
        LPWSTR *wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
        char **uargv = wargv ? (char **)calloc((size_t)wargc + 1, sizeof(char *)) : NULL;
        if (uargv) {
            for (int a = 0; a < wargc; a++) {
                int n = WideCharToMultiByte(CP_UTF8, 0, wargv[a], -1, NULL, 0, NULL, NULL);
                uargv[a] = (char *)calloc(n > 0 ? (size_t)n : 1, 1);
                if (uargv[a] && n > 0) WideCharToMultiByte(CP_UTF8, 0, wargv[a], -1, uargv[a], n, NULL, NULL);
            }
            argc = wargc; argv = uargv;
        }
        if (wargv) LocalFree(wargv);
    }
    // Un DOSSIER peut etre passe en argument : c'est ainsi que "Ouvrir dans une nouvelle
    // fenetre" (popup du chemin) fait viser le bon dossier a la seconde instance. Sans lui,
    // elle rouvrirait la session enregistree. On ne fait que le MEMORISER ici : il est
    // applique apres settings_load, sinon la restauration de disposition l'ecraserait.
    //   FileComet.exe [--new-window | --new-tab | --same-tab] [dossier | fichier]
    //   --new-window : une fenetre a soi, meme si une instance tourne
    //   --new-tab    : un onglet de l'instance qui tourne, meme si le reglage est coupe
    //   --same-tab   : l'onglet courant de l'instance qui tourne change de dossier
    //   un FICHIER   : son dossier s'ouvre, le fichier selectionne (comme "afficher dans le dossier")
    int want_new_window = 0, crash_test = 0, open_mode = FC_OPEN_AUTO;
    for (int a = 1; a < argc; a++) {
        if (!argv[a] || !argv[a][0]) continue;
        if (strcmp(argv[a], "--new-tab") == 0)  { open_mode = FC_OPEN_NEW_TAB;  continue; }
        if (strcmp(argv[a], "--same-tab") == 0) { open_mode = FC_OPEN_SAME_TAB; continue; }
        // "--new-window" : demander une fenetre est une action EXPLICITE. C'est le renversement
        // que le rattachement opere -- avant, on en obtenait une sans l'avoir demandee.
        if (strcmp(argv[a], "--new-window") == 0) { want_new_window = 1; continue; }
        // "--crash-test" : verifier sur CETTE machine que le rapport de plantage s'ecrit. Un
        // utilisateur qui dit "ca se ferme tout seul, sans message" peut ainsi prouver en une
        // commande que le mecanisme fonctionne chez lui -- ou qu'il ne fonctionne pas.
        if (strcmp(argv[a], "--crash-test") == 0) { crash_test = 1; continue; }
        // "--simulate-gpu-loss" : exercer la recreation complete apres une perte du GPU, qu'on
        // ne sait pas provoquer pour de vrai sans reinitialiser le pilote de toute la machine.
        // Le renderer fait semblant ; rien ne sort de ce processus (cf. renderer_simulate_loss).
        if (strcmp(argv[a], "--simulate-gpu-loss") == 0) { g_sim_gpu_loss = 1; continue; }
        // "--settings-roundtrip ENTREE SORTIE" : test des reglages (cf. settings_roundtrip).
        if (strcmp(argv[a], "--settings-roundtrip") == 0)
            return a + 2 < argc ? settings_roundtrip(argv[a + 1], argv[a + 2]) : 2;
        if (g_cli_dir[0]) continue;
        // "C:\" entre guillemets arrive en `C:"` : la regle des arguments Windows lit \" comme un
        // guillemet echappe. Le guillemet final redevient donc le '\' qu'il etait.
        char arg[1024];
        snprintf(arg, sizeof(arg), "%s", argv[a]);
        size_t al = strlen(arg);
        if (al > 0 && arg[al - 1] == '"') arg[al - 1] = '\\';
        // Un chemin RESEAU (partage, ou lettre montee dessus) ne se verifie pas ici : sur un
        // partage eteint, GetFileAttributes attend le delai reseau -- mesure : 30 s -- AVANT que
        // la fenetre existe, ou avant de confier le dossier a la fenetre deja ouverte. On le
        // prend tel quel ; s'il ne repond pas, l'onglet le dira (son listage part en fond).
        // GetDriveType ne touche pas le reseau : il lit la table locale des lettres.
        char root[4] = { arg[0], ':', '\\', 0 };
        // Un SERVEUR seul ("\\nas") aussi : GetFileAttributes y echoue toujours (ce n'est pas un
        // dossier), et l'argument etait ignore -- alors que l'onglet sait lister ses partages.
        int remote = path_on_share(arg) || unc_is_server(arg) ||
                     (arg[0] && arg[1] == ':' && GetDriveTypeA(root) == DRIVE_REMOTE);
        wchar_t warg[1024];
        DWORD att = remote ? FILE_ATTRIBUTE_DIRECTORY
                  : MultiByteToWideChar(CP_UTF8, 0, arg, -1, warg, 1024) ? GetFileAttributesW(warg)
                  : INVALID_FILE_ATTRIBUTES;
        if (att != INVALID_FILE_ATTRIBUTES && (att & FILE_ATTRIBUTE_DIRECTORY)) {
            files_path_normalize(arg, g_cli_dir, (int)sizeof(g_cli_dir));
        } else if (att != INVALID_FILE_ATTRIBUTES) {   // un fichier : son dossier, lui selectionne
            char full[1024];
            files_path_normalize(arg, full, (int)sizeof(full));
            char *bs = strrchr(full, '\\');
            if (bs && bs[1]) {
                snprintf(g_cli_sel, sizeof(g_cli_sel), "%s", bs + 1);
                if (bs > full && bs[-1] == ':') bs[1] = 0; else *bs = 0;   // "C:\x" -> "C:\"
                snprintf(g_cli_dir, sizeof(g_cli_dir), "%s", full);
            }
        }
    }
    // AVANT tout le reste, et en particulier avant d'ouvrir le journal : on l'ouvre en ecriture,
    // ce qui le TRONQUE. Un processus qui ne fait que passer le relais effacerait le journal de
    // celui qui travaille. Avant, aussi, parce qu'un demarrage entame pour rien se voit --
    // notre boot fait ~270 ms, de quoi faire clignoter la barre des taches.
    if (g_cli_dir[0] && !want_new_window && fc_handoff(g_cli_dir, g_cli_sel, open_mode)) return 0;
    // Le pilote graphique met ~130 ms a se charger, et d3dcompiler ~24. Mesure : 60 % du
    // demarrage, pour un travail qui n'a besoin ni de la fenetre ni de rien d'autre ici. On le
    // lance MAINTENANT, en fond ; tout ce que le thread principal fait ensuite -- fenetre, OLE,
    // lecteurs, reglages -- se paie desormais en meme temps.
    renderer_log = LOG;   // le renderer et le kit ecrivent dans NOTRE journal (ils n'en ont pas a eux)
    ui_log       = LOG;
    renderer_prewarm();

    // OLE (et donc COM STA) sur le thread UI : requis par les extensions de menu contextuel
    // du shell (IContextMenu), les icones shell, ET le drag-and-drop OLE (RegisterDragDrop).
    OleInitialize(NULL);
    QueryPerformanceFrequency(&g_qpc_freq);
    g_log_t0 = now_ms();
    // Journaux et rapports de plantage : dans le dossier des REGLAGES (a cote de l'exe en
    // portable, sinon %APPDATA%\FileComet), pas dans le dossier courant du processus. Celui-ci
    // depend de la facon dont on lance l'app (raccourci "Demarrer dans", terminal, autre
    // application) : les journaux se dispersaient, et un exe installe dans un dossier non
    // inscriptible n'en ecrivait aucun. Chemins LARGES : un dossier accentue doit marcher.
    static char s_log_dir[1024];
    wchar_t wlog[1100], werr[1100];
    settings_dir(s_log_dir, (int)sizeof(s_log_dir));
    {
        wchar_t wdir[1024];
        if (!MultiByteToWideChar(CP_UTF8, 0, s_log_dir, -1, wdir, 1024)) wdir[0] = 0;
        _snwprintf_s(wlog, 1100, _TRUNCATE, wdir[0] ? L"%ls\\fc_debug.log"  : L"fc_debug.log",  wdir);
        _snwprintf_s(werr, 1100, _TRUNCATE, wdir[0] ? L"%ls\\fc_stderr.log" : L"fc_stderr.log", wdir);
    }
    // Ouvert SANS interdire la lecture : le journal doit pouvoir se lire pendant que l'application
    // tourne -- c'est justement quand quelque chose n'en finit pas qu'on veut le regarder.
    g_log_file = _wfsopen(wlog, L"w", _SH_DENYNO);
    // Chronometrage du DEMARRAGE, permanent. Un demarrage lent ne se reproduit pas sur la
    // machine du developpeur : il depend du disque, du shell, et surtout des lecteurs RESEAU
    // montes. Sans releve, on en est reduit a supposer. Le cout est de quelques lignes de log.
    double _boot_t0 = now_ms(), _boot_prev = _boot_t0;
#define BOOT_STEP(nm) do { double _bn = now_ms(); \
        LOG("boot: %-20s %7.1f ms", (nm), _bn - _boot_prev); _boot_prev = _bn; } while (0)
    if (g_log_file) setvbuf(g_log_file, NULL, _IOFBF, 65536);   // gros buffer (64 KB)
    // Des que le journal existe : un plantage doit laisser un rapport a cote de lui.
    {
        const CrashConfig crash = { L"File Comet", L"FileComet", L"fc_debug.log", s_log_dir, LOG, log_flush_now };
        crashdump_install(&crash);   // la configuration est copiee ; s_log_dir est statique
    }
    if (crash_test) crashdump_selftest();
    // Une assertion qui echoue ecrit sur stderr puis abort(). En sous-systeme FENETRE il n'y a
    // pas de console : le message se perd et l'application meurt sans rien dire -- vu le
    // 2026-08-01, ou seul l'Observateur d'evenements a revele un abort(). On redirige donc
    // stderr vers un fichier, NON BUFFERISE pour qu'il survive a une mort brutale : le message
    // d'assertion (expression, fichier, ligne) y est lisible apres coup.
    {
        FILE *errf = NULL;
        if (_wfreopen_s(&errf, werr, L"w", stderr) == 0 && errf)
            setvbuf(errf, NULL, _IONBF, 0);
    }
    {   // flush en arriere-plan ; refuse, le journal se vide encore au rapport de plantage
        HANDLE lt = CreateThread(NULL, 0, log_flush_run, NULL, 0, NULL);
        if (lt) CloseHandle(lt);
    }
    LOG("start (journal : %s\\fc_debug.log)", s_log_dir);

    // Charge NtQueryDirectoryFile depuis ntdll. ntdll.dll est TOUJOURS deja chargee
    // dans tout processus Windows -> GetModuleHandle suffit, pas besoin de LoadLibrary.
    {
        HMODULE ntdll = GetModuleHandleA("ntdll.dll");
        if (ntdll) pNtQueryDirectoryFile = (NtQueryDirectoryFile_t)
            GetProcAddress(ntdll, "NtQueryDirectoryFile");
        LOG("NtQueryDirectoryFile %s", pNtQueryDirectoryFile ? "OK" : "INDISPONIBLE");
    }
    assert(pNtQueryDirectoryFile && "NtQueryDirectoryFile introuvable dans ntdll");

    // Fenetre : squelette du kit (DPI, cadre sans barre de titre, entrees generiques, cadence).
    // Il recoit les messages en premier et passe a window_proc ce qui revient a File Comet.
    static const AppWin app = {
        .class_name    = L"FileCometWindow",
        .title         = L"File Comet",
        .width         = 1600, .height = 950,   // taille de design (96 dpi)
        .custom_frame  = 1,                     // les onglets montent dans l'ancienne barre de titre
        .resize_border = 7.0f,                  // zone de prise des bords (96 dpi)
        .proc          = window_proc,
        .render        = fc_render,
        .dpi_changed   = fc_dpi_changed,
        .keep_client   = fc_keep_client,
        .tick          = fc_tick,
        .after_frame   = fc_after_frame,
        .busy          = any_pane_busy,
        .idle          = fc_idle,
        .deadline_ms   = fc_deadline_ms,
    };
    HWND hwnd = appwin_create(&app);
    assert(hwnd != NULL && "CreateWindowEx a echoue");
    BOOT_STEP("  .classe + fenetre");

    // Index global des noms (recherche "tout le disque" du popup chemin) : thread en
    // priorite FOND, demarre tout de suite pour etre pret quand l'utilisateur cherchera.
    nameindex_start();
    BOOT_STEP("  .index de noms");

    // Cible de drag-and-drop OLE : la fenetre accepte les fichiers venus d'ailleurs
    // (Explorateur...). Les hooks dnd_* (plus haut) resolvent le panneau vise.
    dragdrop_register(hwnd);
    BOOT_STEP("  .glisser-deposer OLE");

    // Icone "comete" de la fenetre (barre de titre + barre des taches), generee en code.
    { HICON ib = make_comet_icon(GetSystemMetrics(SM_CXICON)), is = make_comet_icon(GetSystemMetrics(SM_CXSMICON));
      if (ib) SendMessageA(hwnd, WM_SETICON, ICON_BIG,   (LPARAM)ib);
      if (is) SendMessageA(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)is); }
    BOOT_STEP("  .icone");

    if (!appwin_gpu_create(hwnd)) {   // device GPU + presentation + vsync + pipeline + backbuffer
        // C'est le SEUL echec ou l'on n'a pas de fenetre pour s'expliquer. Une boite qui dit
        // seulement "ca n'a pas marche" laisse l'utilisateur sans prise : ni cause, ni trace, ni
        // rien a rapporter. On nomme donc l'etape et le code, et on l'ecrit aussi au journal --
        // qui, lui, survit a la fermeture de la boite.
        const char *why = renderer_last_error();
        LOG("rendu GPU indisponible : %s", why[0] ? why : "cause inconnue");
        char msg[1700];
        snprintf(msg, sizeof(msg),
                 "Impossible d'initialiser le rendu GPU.\n\n%s\n\n"
                 "Detail ecrit dans %s\\fc_debug.log.",
                 why[0] ? why : "Cause inconnue.", s_log_dir);
        wchar_t wmsg[1700];   // le chemin peut porter des accents : la boite en Unicode
        if (MultiByteToWideChar(CP_UTF8, 0, msg, -1, wmsg, 1700)) MessageBoxW(NULL, wmsg, L"File Comet", MB_ICONERROR);
        else MessageBoxA(NULL, msg, "File Comet", MB_ICONERROR);
        return 1;
    }
    BOOT_STEP("  .device GPU");
    BOOT_STEP("fenetre + rendu");
    dpi_rebuild_fonts();   // polices a la taille physique du DPI + ROW_H + atlas courant
    BOOT_STEP("polices");
    icons_init(g_dpi_scale);
    BOOT_STEP("icones (shell)");
    renderer_set_icon_atlas(icons_atlas_tex());

    // Miniatures de la vue grille : thread d'extraction (cache de miniatures du shell) +
    // atlas GPU dedie. APRES renderer_create : thumbs_start cree sa texture sur le device.
    thumbs_start(hwnd, WM_THUMB);
    icons_start_async(hwnd, WM_ICON);   // icones par-fichier : le shell hors du thread UI
    inspector_props_start(hwnd, WM_PROPS);   // idem pour les gestionnaires de proprietes
    renderer_set_thumbs(thumbs_atlas_tex());
    BOOT_STEP("miniatures");

    apply_saved_lang();   // AVANT places_init (la sidebar batit ses libelles via tr())

    // SUSPECT PRINCIPAL d'un demarrage lent : places_init interroge l'espace libre de CHAQUE
    // lecteur, sur le thread d'interface. Une lettre reseau dont le serveur dort ou repond mal
    // bloque alors le delai SMB complet, et rien ne s'affiche pendant ce temps.
    places_init();   // raccourcis sidebar (apres icons_init : icones dans l'atlas, langue fixee)
    mtp_start(hwnd); // inventaire des telephones, au fond : la barre se rebatit quand il repond
    query_set_tags(tag_name_bit, col_mask_of, col_generation);   // "tag:" dans le filtre et la recherche
    SetTimer(hwnd, DRIVE_TIMER_ID, 1000, NULL);   // veille des lettres de lecteur (cf. drives_pump)
    BOOT_STEP("lecteurs (places)");
    g_frame_arena = arena_create(64 * 1024 * 1024);  // shapes de la frame (reserve, peu commite)
    g_small_arena = arena_create(32 * 1024 * 1024);  // shapes texte petite police (liste)
    g_title_arena = arena_create(4 * 1024 * 1024);   // shapes des titres (version web)
    BOOT_STEP("arenes");

    InitializeCriticalSection(&g_mailbox_lock);
    sizes_init();   // section critique du module tailles (g_size_lock vit dans sizes.c)
    shares_init();
    treefind_init();

    // AUCUN parcours reseau au demarrage : il part quand on DEPLIE la section (cf. la barre
    // laterale). Le lancer ici faisait tourner le rouet des l'ouverture de l'application, pour
    // une section repliee que personne ne regardait.

    g_hwnd  = hwnd;   // doit etre defini AVANT tout scan (le worker poste a g_hwnd)

    // Restaure l'arbre de panneaux/onglets + le theme depuis le registre (ou defaut C:\).
    cols_default();                // colonnes par defaut AVANT la surcharge JSON
    command_snapshot_defaults();   // raccourcis d'usine memorises AVANT la surcharge JSON
    BOOT_STEP("modules de fond");
    settings_load();
    BOOT_STEP("reglages");
    // Raccourci du menu Demarrer : exe deplace -> le raccourci le suit ; puis etat de la case.
    startmenu_startup_refresh();
    g_startmenu = startmenu_installed();
    g_longpaths = longpaths_read();
    g_elevated  = process_elevated();
    fileops_set_shell_copy(g_shell_copy);
    fileops_set_copy_verify(g_copy_verify);
    fc_popups_register();   // comportement commun des popups (cf. § Popups)
    // places_init a tourne AVANT settings_load : la section reseau a donc ete batie alors que
    // la liste des emplacements saisis etait encore vide. On la rebatit maintenant qu'ils sont
    // relus -- sans quoi ils ne reapparaitraient qu'apres un changement de langue.
    places_network_refresh();
    // settings_load vient de charger font_delta / vsync... mais les polices et le renderer
    // ont ete initialises AVANT (dpi_rebuild_fonts / renderer_set_vsync plus haut) : on
    // re-applique les valeurs chargees, sinon elles n'agissent qu'au prochain clic Options.
    // (Taille, lissage ClearType ou famille : tout ce qui fait la police.)
    if (g_font_delta != 0 || g_cleartype || _stricmp(g_font_name, "Segoe UI") != 0) dpi_rebuild_fonts();
    else row_h_recompute();     // l'espacement charge change ROW_H
    renderer_set_vsync(g_vsync_on);
    ui_set_corner_radius_scale(g_round_corners ? 1.0f : 0.0f);
    inspector_set_layout(g_inspector_layout);
    apply_system_scheme();   // suivi actif : le mode systeme prime sur le theme charge
    // Dossier passe en ligne de commande : il prime sur la disposition restauree (l'utilisateur
    // a demande CE dossier). Navigation differee : consommee des la 1re frame.
    if (g_cli_dir[0] && g_cli_sel[0]) {   // un fichier : son dossier, puis lui selectionne
        snprintf(g_locnav_dir,  sizeof(g_locnav_dir),  "%s", g_cli_dir);
        snprintf(g_locnav_name, sizeof(g_locnav_name), "%s", g_cli_sel);
    } else if (g_cli_dir[0]) snprintf(g_nav_path, sizeof(g_nav_path), "%s", g_cli_dir);
    {   // le cache vit a cote des reglages, pas dans le dossier courant du processus
        char sd[1024];
        settings_dir(sd, (int)sizeof(sd));
        size_cache_set_dir(sd);
    }
    size_cache_load();   // recharge les tailles de dossiers persistees -> affichage instantane
    BOOT_STEP("cache des tailles");

    // (Pre-indexation au demarrage RETIREE 2026-05-27 : gagner ~3 s sur la 1re recherche
    // ne valait pas le pic CPU au lancement + les ~485 Mo de RAM tenus en permanence par
    // l'index de C:\. La recherche reste declenchee a la demande par le toggle, comme avant.)

    g_ready = 1;      // a partir d'ici, render_frame peut etre appele

    watcher_start(hwnd, WM_FSCHANGE);   // l'ensemble surveille est etabli a la 1re frame
    fileops_start(hwnd);                // worker des operations longues (copie, suppression)
    fileops_zip_cleanup(0);             // sauvegardes d'archives oubliees depuis plus de trois jours
    gitstat_start(hwnd, WM_GITSTAT);    // fil du statut Git (ses depots suivront update_watcher_set)
    gitstat_enable(g_git_status);
    BOOT_STEP("surveillance");
    LOG("boot: PRET en %.1f ms", now_ms() - _boot_t0);
                                        // (update_watcher_set, fin de render_frame)

    restore_window(hwnd);   // position/taille sauvegardees (ou defaut au 1er lancement)

    // Pre-chauffe les extensions du menu shell en arriere-plan, avec le DOSSIER courant --
    // et pas, comme avant, le chemin de notre exe. C'est essentiel : le menu du FOND s'obtient
    // par IShellFolder::CreateViewObject sur un DOSSIER ; avec un fichier ce bind echoue, si
    // bien que les extensions de fond (Terminal, Git, IDE) n'etaient jamais chargees et que le
    // TOUT PREMIER clic droit dans le vide payait leur chargement -- popup lente + curseur
    // d'attente. Les DLL sont globales : rechauffer un seul dossier suffit pour tous.
    // Lance ICI (apres settings_load) car c'est seulement maintenant que P->dir est connu.
    // Poste sur le thread du SHELL, depuis celui-ci : tout l'etat du module appartient a
    // l'interface (un thread a part, qui l'appelait jadis, croisait un clic droit precoce).
    { char pw[1024];
      if (P && P->dir[0]) snprintf(pw, sizeof(pw), "%s", P->dir);
      else if (!GetModuleFileNameA(NULL, pw, sizeof(pw))) pw[0] = 0;
      if (pw[0]) shellmenu_startup_warm_async(pw, hwnd); }

    // Fichier de reglages trouve illisible au lancement : on le dit, une fois, fenetre affichee.
    // Sans ce message, l'utilisateur voyait juste ses reglages "disparus".
    { char up[1024];
      int k = settings_take_notice(up, (int)sizeof(up));
      if (k) {
          char body[2048]; wchar_t wb[2048];
          snprintf(body, sizeof(body), tr(k == UD_NOTICE_SET_ASIDE ? STR_UD_SET_ASIDE : STR_UD_LOCKED), up);
          MultiByteToWideChar(CP_UTF8, 0, body, -1, wb, 2048);
          MessageBoxW(hwnd, wb, L"File Comet", MB_OK | MB_ICONWARNING);
      } }

    appwin_run(hwnd);   // boucle du kit : rend sur g_dirty, plafonnee a la dalle, dort au repos

    arcclip_shutdown();   // elements d'archive copies : leurs flux ne seraient plus servis
    foldercmp_shutdown();
    watcher_stop();
    gitstat_stop();
    fileops_zip_shutdown(3000);   // une ecriture d'archive en cours lache, sans rien laisser derriere
    fileops_copy_shutdown(3000);  // une copie en cours aussi : l'element entame est retire
    fileops_zip_cleanup(1);   // les sauvegardes d'annulation de CE processus n'ont plus d'usage
    // Les jobs du pool (listing, tailles, recherche) ecrivent dans g_size_queue et la boite
    // aux lettres du scan, sous les sections critiques ci-dessous. Les detruire pendant qu'un
    // job tourne encore = EnterCriticalSection sur une section liberee -> plantage a la
    // fermeture. On demande donc l'abandon, puis on attend que le pool se vide.
    pool_begin_shutdown();
    if (pool_wait_idle(2000)) {
        DeleteCriticalSection(&g_mailbox_lock);
        sizes_shutdown();   // g_size_lock vit dans sizes.c
        shares_shutdown();
        treefind_shutdown();
        arena_destroy(&g_frame_arena);
    }
    // Si l'attente a expire, on ne libere RIEN : un job survivant continuerait a se servir de
    // ces objets. La sortie du processus rend la memoire de toute facon -- fuir ici ne coute
    // rien, planter si.
    renderer_destroy();

    printf("\nFermeture. %d frames dessinees au total.\n", g_frame_count);
    return 0;
}
