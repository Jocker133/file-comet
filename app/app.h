#ifndef APP_H
#define APP_H

// Types & etat PARTAGES de l'application : le "noyau" autour duquel main.c et les modules
// extraits (search, settings, menu...) s'articulent. main.c DEFINIT les globaux ci-dessous ;
// les modules les lisent via les declarations `extern`. (Etape du decoupage de main.c.)

#include <stdint.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>   // HWND (g_hwnd, partage avec search/sizes)
#include "arena.h"
#include "files.h"
#include "prunegate.h"   // PruneGate (champ de Pane)
#include "font.h"      // FONT_FAMILY_MAX (famille de police persistee)
#include "scroll.h"    // ScrollView (barre de defilement du panneau)
#include "editfield.h" // EditField (ef_clipboard_key, defini dans main.c)

#define HIST_MAX      64
#define VIEWCACHE_CAP 32
#define MAX_TABS      12

typedef struct SearchShared SearchShared;   // defini dans search.c (utilise via pointeur)

// Ligne d'AFFICHAGE aplatie (tree view, mode Details) : pointe une FileEntry vivante
// (du dossier racine ou d'un dossier deplie en cache). `depth` = niveau d'indentation.
// Regroupement de la liste en sections (Pane.group_date).
enum { GROUP_NONE = 0, GROUP_DATE = 1, GROUP_TYPE = 2, GROUP_SIZE = 3 };

typedef struct DispRow {
    FileEntry  *e;
    int         depth;
    int         is_dir;
    int         expanded;
    int         is_header;   // 1 = EN-TETE de section (regroupement) : e==NULL, path=libelle,
                             //     depth=id de section (pliage : cf. group_header_toggle)
    int         dim;         // 1 = ANCETRE d'une correspondance, pas une correspondance lui-meme :
                             //     affiche en attenue (contexte), mais reste cliquable
    const char *path;
} DispRow;

// Etat de vue memorise d'un dossier (selection + defilement), restaure au retour
// (Precedent/Suivant, fil d'Ariane...). Ring buffer par panneau.
typedef struct ViewState {
    char  path[1024];
    char  sel[520];
    float scroll;
} ViewState;

// Cache d'un dossier DEPLIE (tree view) : contenu scanne, garde vivant tant qu'il est deplie.
// Liste chainee accrochee au panneau (tree_head). Cle = chemin absolu.
typedef struct TreeDir {
    char            path[1024];
    Arena           arena, str_arena;
    FileList        files;
    int            *sorted;
    int             count;
    int             auto_open;   // 1 = ouvert par le FILTRE, pas par l'utilisateur -> se
                                 //     refermera tout seul quand le filtre disparaitra
    struct TreeDir *next;
} TreeDir;

// Etat d'UN onglet/panneau (tout ce qui differe d'un onglet a l'autre). P pointe l'actif.
typedef struct Pane {
    char     dir[1024];           // dossier courant (UTF-8)
    // Nom DONNE a la main a l'onglet (vide = nom automatique). Il vaut pour le dossier ou on l'a
    // pose (tab_name_root) et ses sous-dossiers : en sortir rend le nom automatique, y revenir
    // le fait reapparaitre. Un nom attache a l'onglet quel que soit son dossier mentirait des
    // la premiere navigation ailleurs.
    char     tab_name[128];
    char     tab_name_root[1024];
    Arena    data_arena;          // arene des entrees (files) + de la liste filtree
    Arena    str_arena;           // arene des noms (longueur variable) du listing
    FileList files;               // contenu du dossier scanne
    float    scroll_y;            // defilement de la liste (px)
    ScrollView sv;                // sa barre : geometrie de la frame, glisser (cf. ui/scroll.h)
    ScrollGlide glide;            // defilement glisse en cours (Page, Debut, Fin)
    char     filter[128];         // filtre applique
    char     filter_input[128];   // filtre en cours de frappe
    int     *filtered;            // indices (dans files) qui matchent
    int      filtered_count;
    // 1 = le filtre (ou la recherche) vient de changer : la PREMIERE correspondance doit etre la
    // selection, pour qu'Entree l'ouvre sans quitter le champ. Tenu tant qu'on tape (ou qu'une
    // recherche court) : des resultats qui arrivent apres coup decalent les lignes ou remettent
    // la selection a zero. Lache des qu'un AUTRE geste change la selection (presel_gen).
    int      presel_pending;
    unsigned presel_gen;          // g_sel_gen apres la derniere preselection
    // Re-selection apres scan : nom d'entree a re-selectionner au prochain resultat (ex:
    // remonter d'un dossier re-selectionne le sous-dossier quitte). "" = aucun.
    char     select_after[520];
    char     select_after_dir[1024];
    // Renommage a TRADUIRE au prochain rafraichissement. Le rafraichissement retrouve chaque
    // ligne par son NOM ; un fichier qu'on vient de renommer n'a plus le sien, il etait donc
    // traite comme disparu -- le focus filait au voisin et la selection etait perdue, alors que
    // c'est le meme fichier. "" = aucun. Consomme (et efface) par le prochain resultat de scan.
    char     rename_from[520];
    char     rename_to[520];
    // Focus a REPOSER apres le prochain aplatissement de l'arbre, par CHEMIN. En mode arbre,
    // `selected` est un indice dans `disp`, une liste reconstruite a chaque image : reordonner
    // les lignes deplace le focus sous une AUTRE ligne sans que rien ne le signale -- et F2 ou
    // Suppr visent alors le mauvais fichier. Un indice ne survit pas a un remaniement, un chemin
    // si. "" = rien a reposer.
    char     focus_after[1024];
    int      is_thispc;           // 1 = vue virtuelle "Ce PC" (liste des lecteurs)
    // (la vue retenue est une propriete du DOSSIER, pas du panneau -- voir app/folderview.h)
    char     crumb[1024];         // fil d'Ariane PERSISTANT : chemin le plus profond affiche (,
                                  // remonter grise les segments au lieu de les retirer)
    char     crumb_dead[1024];    // segment du trail dont on sait qu'il a DISPARU. La coupe est
                                  // DIFFEREE : tant que le panneau se tient dedans, le fil doit
                                  // continuer de le montrer, sinon il afficherait un chemin
                                  // different de celui du listing. Applique des qu'on en sort.
    ViewState viewcache[VIEWCACHE_CAP];   // etat de vue par dossier ; ring buffer
    int       viewcache_n;
    // Affichage aplati (tree view, mode Details hors recherche). Reconstruit seulement quand ce
    // qui le produit change (cf. disp_needs_rebuild dans main.c) : le refaire a chaque image
    // coutait 15 a 23 ms dans un dossier de 100 000 elements -- deux chemins assembles et une
    // copie par element, pour en afficher une quarantaine.
    DispRow *disp;
    int      disp_count;
    int      disp_active;         // 1 si l'affichage passe par `disp`
    Arena    disp_arena;          // arene de `disp` + des chemins (survit entre frames)
    // ORDRE TRIE de tout le listing, calcule par le fil qui l'a lu (cf. scan_work) : tant que le
    // tri demande est celui-la, trier `filtered` n'est plus qu'un passage dans cet ordre --
    // lineaire, au lieu de 50 a 60 ms de tri sur le fil de l'interface pour 100 000 elements.
    // Vit dans data_arena, avec le listing ; remis a NULL a chaque nouveau listing.
    const int       *presort;
    const FileEntry *presort_entries;   // listing auquel il se rapporte
    int              presort_n;
    int              presort_col, presort_desc;
    FileSortKeys     sortkeys;          // cles du tri par nom de ce listing (count 0 = aucune)
    // CATEGORIE de chaque entree (bits QK_*, cf. query_entry_cats), classee par le fil de lecture
    // et reprise par les reports : le bandeau de pastilles recompte sans reclasser aucun nom.
    const unsigned  *cats;
    const FileEntry *cats_entries;      // listing auquel le tableau se rapporte
    int              cats_n;
    // Nom -> entree du listing, pour reporter une modification signalee par le veilleur sans
    // relire le dossier (cf. pane_patch_modified). Refaite quand le listing change.
    FileNameMap namemap;
    // Fichiers MODIFIES signales pendant qu'une relecture etait en vol : on ne relance pas une
    // relecture pour eux (elle s'entretenait toute seule, une a chaque lot), on les reporte sur
    // le listing qui arrive. Tas, alloue a la premiere attente ; PATCHQ_MAX chemins au plus.
    char   (*patchq)[1024];
    int      patchq_n;
    // Evenements de STRUCTURE (ajout, suppression, renommage) du veilleur, en attente du prochain
    // rafraichissement : il les applique d'un bloc au listing (cf. pane_patch_structure) au lieu
    // de relire le dossier. Noms relatifs, dans l'ordre ; tas, alloue au premier evenement.
    // `evq_lost` : un evenement n'a pas pu etre retenu -> la relecture redevient obligatoire.
    char   (*evq)[512];
    unsigned char *evq_act;
    int      evq_n;
    int      evq_lost;
    // Le prochain rafraichissement vient d'un F5 : TOUTES les tailles de dossiers sont a
    // recalculer. Sans lui (veilleur), seules celles des sous-dossiers qui ont change le sont.
    int      size_full_next;
    // Le listing qui vient d'arriver avait ete lu A L'AVANCE (cf. prefetch_take) : une relecture
    // ordinaire suit son application, en rafraichissement.
    int      pf_revalidate;
    // Tri voulu par l'utilisateur, fait en FOND sur un gros listing (cf. pane_sort_by) : le
    // resultat installe (son arene porte l'ordre et les cles), et l'entree focalisee au moment
    // de la demande, que le focus doit suivre a l'arrivee.
    void    *sortjob;
    int      sort_focus_ei;
    int      disp_stale;          // a refaire : arbre deplie/replie, tri, regroupement change
    // EMPREINTE de ce qui a produit `disp` la derniere fois ; un ecart = a refaire.
    unsigned         disp_k_gen;      // g_view_gen
    const FileEntry *disp_k_entries;  // listing (une nouvelle liste = un autre pointeur)
    int              disp_k_count;
    const int       *disp_k_filt;     // liste filtree et triee
    int              disp_k_fc;
    unsigned         disp_k_filter;   // empreinte du texte du filtre
    int              disp_k_tfn;      // types montres (filtre par type)
    int              disp_k_group;    // regroupement (aucun, date, type, taille)
    TreeDir *tree_head;           // dossiers deplies (liste chainee), NULL = aucun
    // Filtre par type (popup entonnoir) : libelles de type a AFFICHER pour CE dossier.
    char     tfilter_shown[64][48];
    int      tfilter_shown_n;
    // BANDEAU DE PASTILLES du bas : categories retenues (bits QC_*/QK_* de query.h ; 0 = toutes).
    // C'est un etat de VUE, pas une requete : il ne s'ecrit pas dans le champ de filtre, parce
    // qu'il ne repond pas a la meme question. Le champ dit ce qu'on CHERCHE, les pastilles disent
    // ce qu'on regarde -- et elles ESTOMPENT par defaut au lieu de retirer, pour qu'un dossier
    // garde ses reperes quand on le trie de l'oeil.
    unsigned scope_cats;
    // Comptes par pastille, releves sur ce qui est affiche AVANT l'effet des pastilles. Un compte
    // qui bougerait en cliquant une pastille ne servirait plus a choisir la suivante.
    int      cat_count[8];
    int      selected;            // index d'AFFICHAGE du focus (-1 = aucun)
    int      anchor;              // ancre de selection (Maj)
    SortCol  sort_col;            // colonne de tri
    int      sort_desc;           // ordre descendant ?
    int      sort_shown;          // l'utilisateur a trie ce panneau : chevron de tri affiche
    int      dir_order;           // INERTE (lu/ecrit pour compatibilite) : le regroupement suit le tri, cf. files_dir_order_for
    int      view_mode;           // taille d'affichage de la liste (0 = Details)
    int      view_zoom;           // zoom des elements 0..100
    int      group_date;          // REGROUPEMENT de la liste (mode Details) : GROUP_* -- 1 = la
                                  // chronologie, valeur historique gardee (reglages enregistres)
    // Vue du panneau AVANT d'entrer dans Telechargements (qui impose tri + regroupement par
    // date) : reprise en le quittant, pour que ce defaut reste propre a ce seul dossier.
    int      dl_saved;            // 1 = les trois champs suivants attendent d'etre repris
    int      dl_sort_col, dl_sort_desc, dl_group_date;
    unsigned long long nav_t0;    // GetTickCount64 au depart d'une navigation (chronometre)
    unsigned tl_collapsed;        // sections repliees, par date ou par taille (bitmask par id)
    // Sections par TYPE repliees : leur nombre n'est pas borne, on retient l'empreinte du libelle.
    unsigned grp_type_collapsed[16];
    int      grp_type_ncollapsed;
    int      treemap;             // 1 = vue TREEMAP des tailles (remplace la liste)
    // CASCADE (colonnes successives) : le dossier courant est la colonne qui a le clavier ; a sa
    // gauche ses parents, a sa droite le contenu de l'element choisi (cf. emit_miller).
    int      miller;              // 1 = vue en cascade demandee pour ce panneau
    int      mc_on;               // 1 = dessinee a la derniere image (dossier compatible)
    TreeDir *miller_head;         // dossiers des autres colonnes, listes a la demande (cache)
    // Geometrie de la derniere image, pour la molette : abscisse de la 1re colonne, largeur,
    // nombre de colonnes et rang de la colonne courante.
    float    mc_x0, mc_cw, mc_y0, mc_y1;
    int      mc_ncols, mc_active;
    // Defilement des colonnes AUTRES que la courante (elle, c'est scroll_y), indexe par rang ;
    // mc_key retient le dossier a qui il appartient (un autre dossier repart en haut).
    float    mc_scroll[32];
    unsigned mc_key[32];
    int      scan_gen;            // generation de scan (superseding)
    int      scanning;            // un scan est-il en cours ?
    int      sizes_off;           // tailles de dossiers NON calculees ici (reglage, ou support
                                  // exclu) : rien a attendre, donc rien a afficher (cf. kick_size_jobs)
    int      preserve_next;       // au prochain resultat : preserver la vue (refresh) ?
    PruneGate prune_gate;         // noms du dernier scan reussi : une marque ne part qu'apres DEUX
                                  // scans qui ne la voient pas (cf. prunegate.h)
    int      size_gen;            // generation des jobs de taille
    char     back[HIST_MAX][1024]; int back_n;   // historique "precedent"
    char     fwd [HIST_MAX][1024]; int fwd_n;    // historique "suivant"

    // --- Recherche recursive (workers locaux + merge final ; cf. search.c) ---
    int       search_mode;           // bouton bascule "sous-dossiers" arme
    int       searching;             // workers actifs OU resultats consultables apres merge
    int       search_done;           // 1 quand parcours + merge termines
    int       search_gen;            // generation (superseding sur cancel)
    char      search_query[128];     // requete courante (sous-chaine cherchee)
    char      search_root[1024];     // dossier d'ou la recherche est partie
    SearchShared *search_shared;     // etat partage (workers + outstanding), NULL apres merge

    // Arenes du pane, REMPLIES PAR final_merge UNIQUEMENT (vides pendant l'indexation).
    Arena     search_arena_e;        // FileEntry[] global (concat des workers)
    Arena     search_arena_r;        // char **reldir[]
    Arena     search_arena_kp;       // unsigned char **keyp[]
    Arena     search_arena_b;        // uint32_t bkey[]
    Arena     search_arena_sorted;   // int sorted[]
    Arena     search_arena_f;        // int filtered[]
    Arena     search_arena_fp;       // char **foldn[] (noms pre-replies)
    Arena     search_arena_t;        // uint64_t tail[] : 8 octets de cle packes (tri pass4)

    FileList  search_files;          // entries = base de search_arena_e
    char    **search_reldir;
    char    **search_foldn;          // nom de chaque entree PRE-REPLIE (pour le filtre)
    unsigned char **search_keyp;
    uint32_t *search_bkeys;
    uint64_t *search_tails;          // tail-keys (base de search_arena_t), indexe par entree
    int      *search_sorted;         // tri global (immuable apres merge)
    int       search_sorted_count;
    int      *search_filtered;       // sous-ensemble de search_sorted apres filtre
    int       search_filtered_count;

    Arena     search_worker_arenas[128];   // arenes str/keys ADOPTEES des workers
    int       search_worker_arenas_count;

    int       search_truncated;      // plafond SEARCH_MAX atteint ?

    unsigned long long search_t0_ms;       // chrono d'indexation (GetTickCount64)
    unsigned long long search_index_ms;    // duree de l'indexation
    int       search_total_folders;
    int       search_total_files;
    int       search_match_folders;        // visibles apres filtre courant
    int       search_match_files;
    // Lignes a l'ECRAN au dernier dessin (indices d'affichage) : la verification des resultats
    // de recherche disparus ne regarde qu'elles (app/searchgone.c).
    int       vis_first, vis_n;
} Pane;

// Echelle DPI per-monitor (definie dans main.c, declaree aussi dans ui_state.h) : les
// constantes de layout en pixels sont des macros qui multiplient par elle.
extern float g_dpi_scale;

// --- Arbre binaire de panneaux (layout) ---
// Une FEUILLE est un panneau avec ses propres onglets (indices dans g_tabs) ; un noeud
// SPLIT coupe son rectangle en deux enfants (V = cote a cote, H = empile) selon un ratio.
#define DIV_W      (6.0f * g_dpi_scale)   // largeur d'un separateur
#define LEAF_TAB_H (33.0f * g_dpi_scale)  // hauteur de la barre d'onglets d'un panneau (cf. TAB_TOPGAP)
#define TAB_PLUS_GAP (6.0f * g_dpi_scale) // du dernier onglet au bouton "+" (rendu ET clic)
// Sous les onglets, la BARRE D'OUTILS du panneau (fleches, fil d'Ariane, filtre). Les deux forment
// la TETE du panneau ; sa liste commence dessous. Celle du panneau du coin haut-gauche s'etend
// au-dessus de la barre laterale : barre laterale et liste demarrent ainsi au meme niveau.
extern int g_web_ui;
#define PANE_TB_H   ((g_web_ui ? 50.0f : 42.0f) * g_dpi_scale)
#define LEAF_HEAD_H (LEAF_TAB_H + PANE_TB_H)
#define MAX_NODES (2 * MAX_TABS)    // un arbre a N feuilles a 2N-1 noeuds
typedef enum { NODE_LEAF, NODE_SPLIT } NodeKind;
typedef enum { SPLIT_V, SPLIT_H }     SplitDir;   // V = cote a cote, H = empile
typedef struct PaneView PaneView;   // geometrie d'un panneau (definie dans main.c)
typedef struct PaneNode PaneNode;
struct PaneNode {
    int       used;                 // slot occupe dans le pool de noeuds ?
    NodeKind  kind;
    PaneNode *parent;
    int       tabs[MAX_TABS];       // FEUILLE : onglets (indices pool), tabs[0..ntabs-1]
    int       ntabs;                // FEUILLE : nombre d'onglets
    int       active;               // FEUILLE : position de l'onglet actif dans tabs[]
    SplitDir  dir;                  // SPLIT : sens de coupe
    float     ratio;                // SPLIT : fraction du 1er enfant (a)
    PaneNode *a, *b;                // SPLIT : enfants (a = gauche/haut)
    // Onglet qui vient d'apparaitre dans la barre : il s'y elargit depuis zero (cf. emit_leaf_tabs).
    int       seen[MAX_TABS];       // onglets montres a l'image precedente...
    int       nseen;                // ...et leur nombre ; -1 = barre jamais dessinee (rien n'est neuf)
    int       grow_tab;             // indice pool de l'onglet qui s'elargit (-1 = aucun)
    float     grow_g;               // sa largeur, en fraction de la normale
    // Transitoire (recalcule chaque frame) :
    float     x, y, w, h;           // rectangle attribue
    float     hx;                   // bord GAUCHE de la tete (onglets + barre d'outils) : x, ou 0
                                    //   pour le panneau du coin haut-gauche (au-dessus de la barre laterale)
    float     tabw;                 // largeur d'un onglet dans sa barre (hit-test souris)
    int       tab0, tabvis;         // premier onglet MONTRE et nombre d'onglets qui tiennent : une
                                    //   barre trop etroite n'en montre qu'une partie, l'actif toujours
    PaneView *view;                 // geometrie de la liste, dans l'arene de frame
};

// Pool d'onglets a indices STABLES + onglet actif. Definis dans main.c.
extern Pane g_tabs[MAX_TABS];
extern int  g_tab_used[MAX_TABS];
extern int  g_active;            // index pool de l'onglet actif
extern Pane *P;                  // = &g_tabs[g_active]
extern HWND g_hwnd;              // fenetre principale (reveil UI depuis un worker via PostMessage)

// Message ephemere en bas de fenetre (printf-style). Defini dans main.c. Expose ici pour que
// les modules puissent DIRE pourquoi une action n'a rien fait, au lieu d'echouer en silence.
void app_toast(const char *fmt, ...);

// Demande une suppression DEFINITIVE, a confirmer. Elle n'est PAS executee ici : la question se
// pose hors frame (cf. delperm_flush dans main.c), parce qu'une boite modale ouverte pendant
// l'emission pomperait des messages, donc des frames, et recyclerait l'arene sous nos pieds.
// Les chemins sont COPIES : ils viennent justement de cette arene.
// `reason` : 0 = l'utilisateur l'a demandee | 1 = la corbeille est hors d'atteinte pour ces noms.
void delperm_request(const char *const *paths, int n, int reason,
                     const int *sel, int sel_n);

// Arbre de panneaux (definis dans main.c) + index du theme courant.
extern PaneNode  g_nodes[MAX_NODES];   // pool de noeuds
extern PaneNode *g_root;               // racine de l'arbre de layout
extern PaneNode *g_focus_leaf;         // feuille focus
extern PaneNode *g_prev_leaf;          // dernier AUTRE panneau focalise (cible de "vers l'autre panneau")
extern int       g_theme_idx;          // index du theme courant dans g_themes
extern int       g_anim_enabled;       // animations UI ON/OFF (defini par le kit, ui_frame.c ; persiste dans le JSON)
extern int       g_attach_existing;    // ouvrir depuis l'exterieur = un ONGLET, pas une fenetre
extern int       g_font_delta;         // delta de taille de police UI en px (-3..+6 ; persiste dans le JSON)
extern int       g_vsync_on;           // vsync ON/OFF (defini par le kit, ui/appwin.c ; persiste dans le JSON)
extern int       g_recents_track;      // suivi des dossiers recents ON/OFF (persiste dans le JSON)
extern int       g_recents_show;       // section "Recents" de la barre laterale affichee (persiste)
extern int       g_recents_shown;      // nombre de recents qu'elle montre (persiste), 1..RECENTS_MAX
// Recents MEMORISES : de quoi servir le reglage le plus genereux. Le nombre AFFICHE se regle a
// part (g_recents_shown) : le baisser puis le remonter ne perd rien.
#define RECENTS_MAX 30
extern int       g_thumbs_on;           // miniatures du contenu ON/OFF (persiste dans le JSON)
extern int       g_fps_cap;             // plafond d'images/s ; 0 = Auto (suit la dalle) ; defini par le kit
// Reglages d'interaction / d'affichage du popup Options (tous persistes dans le JSON).
extern int       g_reverse_scroll;      // sens de la molette inverse
extern int       g_alt_rows;            // fond alterne une ligne sur deux
extern int       g_alt_strength;        // intensite de ce zebrage (%, 100 = theme ; cf. theme_stripe)
extern int       g_hover_underline;     // souligne le nom de la ligne survolee
extern int       g_overscroll;          // defilement au-dela du dernier element
extern int       g_miller_col_w;        // largeur d'une colonne de la cascade (px a 100 %)
extern int       g_dblclick_parent;     // double-clic dans le vide = remonter au parent
extern int       g_video_autoplay;      // apercu : une video demarre des sa selection
extern int       g_shell_copy;          // copies confiees a la boite de Windows (sinon notre moteur)
extern int       g_copy_verify;         // chaque fichier copie est relu et compare a l'original
extern int       g_video_muted;         // apercu : son des videos coupe (memorise)
extern int       g_video_volume;        // apercu : volume 0..100 (memorise)
extern int       g_git_status;          // statut Git : marques dans les listes + branche
extern int       g_show_checkboxes;     // cases a cocher de selection
extern int       g_show_tooltips;       // infobulles au survol
extern int       g_lang_explicit;       // 1 = langue CHOISIE ; 0 = suit celle de Windows
extern int       g_show_hidden;         // afficher les fichiers caches
extern int       g_show_system;         // afficher les fichiers systeme
extern int       g_show_ext;            // afficher l'extension des fichiers
extern int       g_row_spacing;         // marge verticale d'une ligne (px de design)
extern int       g_inactive_opacity;    // opacite du contenu des panneaux inactifs (%)
extern int       g_round_corners;       // coins arrondis de l'interface
extern int       g_cleartype;           // lissage ClearType du texte (0 = niveaux de gris)
extern int       g_calc_sizes;          // calculer la taille des dossiers
extern int       g_calc_ssd;            // ...sur les SSD
extern int       g_calc_hdd;            // ...sur les disques a plateaux
extern int       g_calc_net;            // ...sur les emplacements reseau
extern int       g_single_click;        // ouvrir d'un simple clic
extern int       g_single_click_dirs;   // ...dossiers uniquement
extern int       g_hover_select;        // pointer pour selectionner
extern int       g_inspector_layout;    // disposition par defaut de l'inspecteur
extern int       g_newtab_show;         // dossier d'ouverture d'un nouvel onglet
extern int       g_breadcrumbs;         // fil d'Ariane du chemin (sous-dossiers visites)
extern char      g_font_name[FONT_FAMILY_MAX];         // famille de police de l'interface ("" = defaut)
// Que charger au demarrage. Valeurs PERSISTEES : ne jamais renumeroter.
enum { STARTUP_LAST_SESSION = 0, STARTUP_HOME, STARTUP_THISPC };
extern int       g_startup;             // cf. STARTUP_*
extern int       g_charkey;             // action d'une touche de caractere sans modificateur
extern int       g_compact_paths;       // segments longs du fil d'Ariane tronques
extern int       g_sb_follow;           // l'arbre de la barre laterale suit le dossier courant
extern int       g_sys_scheme;          // suivre le mode clair/sombre de Windows
extern int       g_scheme_light;        // palette quand le systeme est clair
extern int       g_scheme_dark;         // palette quand le systeme est sombre

// Tailles "de design" des deux polices (en px a 96 DPI) ; rasterisees a (design * g_dpi_scale).
#define FONT_MAIN_PX 14
#define FONT_MENU_PX 12

// Primitives du pool de l'arbre/onglets (definies dans main.c), partagees avec les modules.
PaneNode *node_alloc(void);
void      node_free(PaneNode *n);
int       tab_alloc(const char *dir);      // alloue un slot d'onglet initialise sur `dir`, -1 si plein
PaneNode *leftmost_leaf(PaneNode *n);

// Demande DIFFEREE : naviguer vers `dir` puis y SELECTIONNER `name` (Emplacement clique
// dans les resultats de recherche, cible d'un raccourci .lnk...). Definie dans main.c.
void locnav_request(const char *dir, const char *name);

// Utilitaires definis dans main.c (horloge + log fichier), partages avec les modules.
double now_ms(void);                       // ms depuis le boot (QPC, double : precis des annees)
void   LOG(const char *fmt, ...);          // log dans fc_debug.log (dossier des reglages)
void   log_flush_now(void);                 // vide le journal sur disque tout de suite (rapport de plantage)

// Dossiers RECENTS (store dans main.c) : lus/ecrits par la persistance (settings.c).
int         recents_count(void);           // nombre de dossiers recents
const char *recents_at(int i);             // chemin du recent i (plus recent = 0), "" hors bornes
void        recents_load_append(const char *path);  // restauration : ajoute EN FIN (ordre du fichier)

// Accesseurs d'affichage d'un panneau + selection (definis dans app/pane.c).
FileList *pane_list(Pane *p);               // liste active (recherche ou listing normal)
int      *pane_filt(Pane *p);               // indices filtres actifs
int       pane_fcount(Pane *p);             // nombre d'indices filtres actifs
int       pane_disp_count(Pane *p);         // nombre de lignes affichees (liste plate ou arbre aplati)
FileEntry *pane_disp_entry(Pane *p, int di);// entree a la ligne d'affichage `di` (NULL si hors bornes)

// Combien d'elements sont pris, borne a `cap` ? Le renommage est UNE commande : plusieurs
// elements ouvrent le panneau de lot, un seul se renomme sur sa ligne. TROIS portes y menent --
// F2, la palette de commandes et le menu contextuel -- et rien ne garantissait qu'elles decident
// pareil : deux d'entre elles ouvraient toujours le renommage sur la ligne, quelle que soit la
// selection. Elles comptent desormais avec la meme fonction.
int pane_sel_count(Pane *p, int cap);
int pane_action_row(Pane *p);

// Ouverture DIFFEREE du panneau de renommage par lot : les trois portes la demandent, la boucle
// l'execute hors emission.
// Le renommage en cours porte-t-il sur PLUSIEURS elements ? Pose a l'ouverture du champ, ou
// l'on sait encore combien sont pris ; lu a la validation, qui ne voit plus qu'un texte.
extern int g_rename_batch;
// Le menu contextuel demande une collection NEUVE pour la selection courante. Traite dans
// main.c, hors emission : creer, y ranger, ouvrir le panneau et poser le curseur dans le nom.
extern int g_col_new_from_sel;
extern unsigned g_sel_gen;                  // version de la selection (cf. app/pane.c)
// Version de la VUE : avance a chaque geste discret de l'utilisateur (touche, clic). Un geste
// peut changer bien des choses qui decident des lignes affichees (filtre, types, reglages) ;
// plutot que de les traquer une a une, la liste aplatie se refait apres chacun. Survoler,
// defiler, animer ne la font pas avancer : ce sont eux qui comptent les images.
extern unsigned g_view_gen;
// La liste aplatie de ce panneau est a refaire (arbre, tri, regroupement). Cf. Pane.disp_stale.
static inline void pane_disp_invalidate(Pane *p) { if (p) p->disp_stale = 1; }
void      selection_clear(Pane *p);         // deselectionne toutes les entrees affichees
void      selection_all(Pane *p, int on);   // (de)selectionne toutes les entrees affichees
int       pane_row_bulk(Pane *p, int i);    // ligne prenable par un geste en masse (cf. pane.c)
int       selection_all_on(Pane *p);        // tout ce qui est prenable en masse est selectionne
void      selection_invert(Pane *p);        // inverse la selection des entrees affichees
int       selection_count_visible(Pane *p); // selectionnes VISIBLES (les masques ne comptent pas)
void      apply_selection(Pane *p, int di, int ctrl, int shift); // selection (unique/plage/bascule)
void      selection_paint(Pane *p, int lo, int hi, int on, int focus);  // etat IMPOSE a un intervalle
int       selection_snapshot(Pane *p, unsigned char *out, int cap);     // photo de la selection
void      selection_restore(Pane *p, int lo, int hi, const unsigned char *snap, int snap_n);

extern char g_rename_path[1024];        // chemin absolu de l'element renomme (identite)
extern char g_rename_start_path[1024];  // demande de renommage differee, par chemin
void start_rename_path(const char *abs_path);
extern float g_sidebar_w;   // largeur LOGIQUE de la barre laterale (persistee)

// Utilitaires definis dans main.c pour les popups extraits
const char *recent_label(int i, char *buf, int cap);
int recent_hint(int i, char *hint, int cap);
void open_file_reported(const char *path);
int ef_clipboard_key(EditField *e, char *buf, int cap, unsigned key, int ctrl,
                     int unquote, HWND hwnd);

// Reglages et fonctions de main.c utilises par le popup Options
extern int g_elevated;  // processus lance en administrateur (jeton eleve)
extern int g_startmenu;
extern int g_longpaths;
void row_h_recompute(void);
void apply_system_scheme(void);

#endif // APP_H
