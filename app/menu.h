#ifndef MENU_H
#define MENU_H

// Menu contextuel : construction (arbre MNode -> liste aplatie), rendu, hit-test, et
// integration des verbes du shell Windows. Extrait de main.c dans menu.c. L'ETAT vit
// dans des globaux (hors arene de frame) DEFINIS dans main.c et partages ici ; le
// DISPATCH des actions (menu_action) reste dans main.c (il touche aux operations fichiers).

#include "app.h"        // Pane
#include "theme.h"      // Theme
#include "shellmenu.h"  // ShellMenuItem
#include "metrics.h"    // geometrie de la ligne de menu commune
#include "scroll.h"     // barre de defilement commune

// --- Actions (id stable, independant de la position affichee). Dispatch : menu_action(). ---
enum { ACT_OPEN = 0, ACT_COPY, ACT_CUT, ACT_PASTE, ACT_DELETE, ACT_RENAME,
       ACT_NEWDIR, ACT_NEWFILE, ACT_REFRESH, ACT_COPYPATH, ACT_PROPERTIES,
       ACT_OPENTARGET,   // .lnk : ouvrir le dossier de la CIBLE du raccourci (et l'y selectionner)
       ACT_SHELL,        // verbe du shell Windows : invoque g_menu_items[it].shell_cmd
       ACT_NAV_RECENT,   // item d'historique : naviguer vers g_menu_paths[it]
       ACT_DELETE_PERM,  // Maj+Suppr : suppression DEFINITIVE, apres confirmation
       ACT_SAFERENAME,   // renommage multiple securise (plusieurs elements pris)
       ACT_ZIP_COMPRESS, // "Compresser en zip" : nouvelle archive avec la selection (app/zipops.c)
       ACT_TGZ_COMPRESS, // "Compresser en tar.gz" : pareil, en tar compresse
       ACT_ZIP_EXTRACT_HERE, // .zip : "Extraire ici" (son contenu a cote de lui)
       ACT_ZIP_EXTRACT_TO,   // .zip : "Extraire vers <nom>\" (dans un dossier neuf a son nom)
       ACT_PASTE_SHORTCUT,   // coller le presse-papiers sous forme de raccourcis (.lnk)
       ACT_DUPLICATE,        // copier la selection a cote d'elle ("x - Copie")
       ACT_LANG_BASE = 100,     // selecteur de langue : action = ACT_LANG_BASE + index langue
       // Menu du FOND (structure) : items RADIO traites dans menu_activate (menu.c),
       // pas dans menu_action -- ils touchent l'etat de vue du panneau et GARDENT le menu ouvert.
       ACT_VIEW_BASE  = 200,    // + 0..5 : Details, Liste, Colonnes, Icones M, L, XL ; + 6 : Cascade
       ACT_SORT_BASE  = 210,    // + SortCol (SORT_NAME/TYPE/DATE/SIZE)
       ACT_GROUP_NONE = 230, ACT_GROUP_DATE, ACT_GROUP_TYPE, ACT_GROUP_SIZE,
       ACT_NEWFROM_BASE = 300,  // + index du modele "Nouveau" (Document texte, Word, ZIP...)
       // Popup d'options du CHEMIN (bouton "..." a droite du fil d'Ariane). Les deux dernieres
       // entrees sont des BASCULES d'affichage : traitees dans menu_activate (elles gardent le
       // menu ouvert, comme les items de vue du menu de fond), pas dans menu_action.
       ACT_PATH_SUBFOLDERS = 400, ACT_PATH_INSPECTOR,
       ACT_PATH_SPLIT_RIGHT, ACT_PATH_SPLIT_BOTTOM,
       ACT_PATH_NEWTAB, ACT_PATH_CLOSETAB,
       ACT_PATH_OPTIONS, ACT_PATH_EXPLORER, ACT_PATH_CONSOLE,
       ACT_PATH_SELINVERT,
       ACT_PATH_EXT, ACT_PATH_HIDDEN, ACT_PATH_SYSTEM,
       ACT_PATH_RECENTS,
       // Couleur d'un element : ACT_LABEL_BASE + index de palette, et ACT_LABEL_NONE pour
       // retirer. Voir app/labelcolor.h et LABEL_PALETTE dans main.c.
       ACT_LABEL_BASE = 600, ACT_LABEL_NONE = 620,
       // Rangement manuel : deplacer la selection d'un cran dans le listing.
       ACT_ORDER_UP = 630, ACT_ORDER_DOWN,
       // COLLECTIONS : ACT_COL_BASE + rang de la collection pour y ranger la selection ;
       // ACT_COL_NEW en cree une et y range dans la foulee ; ACT_COL_REMOVE l'en retire.
       // Le glisser-deposer visera les memes actions -- le menu n'est pas un repli pour qui
       // ne saurait pas glisser, c'est la voie du clavier et celle des grandes selections.
       ACT_COL_BASE = 700, ACT_COL_NEW = 790, ACT_COL_REMOVE,
       // CORBEILLE : ramener la selection a son emplacement d'origine, l'effacer pour de bon,
       // ou tout vider. Les seules actions qui aient un sens sur ce qui n'est plus nulle part.
       ACT_BIN_RESTORE = 800, ACT_BIN_PURGE, ACT_BIN_EMPTY,
       // COMPARAISON de dossiers (app/foldercmp.c) : retenir un dossier, ou en comparer deux pris ensemble.
       ACT_CMP_PICK = 820, ACT_CMP_BOTH,
       // Clic droit sur une entree du menu d'un element : ce qu'on peut faire de CETTE entree
       // (cf. menu_row_rclick). Traitees dans menu_activate.
       ACT_CME_HIDE = 850, ACT_CME_SHOW, ACT_CME_TO_STRIP, ACT_CME_TO_MENU, ACT_CME_TO_MORE,
       ACT_CME_CUSTOMIZE,
       // Menu d'une entree de la BARRE LATERALE (lecteur, dossier de l'arbre, emplacement, cloud,
       // reseau) : ce qui touche a l'arbre et aux onglets appartient a main.c (cf. g_path_req).
       ACT_SB_EXPAND = 870, ACT_SB_NEWTAB, ACT_SB_OTHER, ACT_SB_COPYPATH,
       // Ligne d'INFORMATION (toujours grisee, ne fait rien) : ex. "Introuvable" en tete du menu
       // d'un element disparu depuis son affichage.
       ACT_INFO = 900 };

// --- Geometrie / glyphes du menu ---
#define MENU_W        (236.0f * g_dpi_scale)
// Lignes, separateurs, surlignage, colonnes d'icone et de libelle : la ligne de menu commune du
// kit (menu_row / menu_sep, constantes UI_MENU_* de metrics.h).
#define MENU_ITEM_H   (UI_H_MENU_ROW * g_dpi_scale)   // pas des items
#define MENU_PAD_V    (UI_PAD_MENU_V * g_dpi_scale)   // respiration haut/bas de la liste
#define MENU_SEP_H    (UI_H_MENU_SEP * g_dpi_scale)
#define MENU_RADIUS    (8.0f * g_dpi_scale)   // rayon des coins de la carte (~8)
#define MENU_X_X      (20.0f * g_dpi_scale)   // centre de la croix, depuis le bord DROIT
// Icone de 16 px centree dans la cellule commune, libelle juste apres la cellule.
#define MENU_ICON_SZ  (16.0f * g_dpi_scale)
#define MENU_ICON_X   ((UI_MENU_ICON_X + UI_MENU_ICON_W * 0.5f) * g_dpi_scale - MENU_ICON_SZ * 0.5f)
#define MENU_LABEL_X  ((UI_MENU_ICON_X + UI_MENU_ICON_W) * g_dpi_scale)
// Indentation d'un niveau de sous-menu (accordeon). Elle doit depasser MENU_LABEL_X, sinon
// l'icone de l'enfant se retrouve a GAUCHE du texte de son parent et la hierarchie ne se lit
// plus (c'est ce que faisaient nos 16 px d'avant : tout paraissait aligne). 44 px place
// l'icone enfant franchement a droite du libelle parent, l'imbrication saute aux yeux.
#define MENU_INDENT   (44.0f * g_dpi_scale)
#define MENU_SEARCH_H (30.0f * g_dpi_scale)
// Quand une barre apparait, la carte S'ELARGIT a droite d'une BANDE dediee plutot que de la
// superposer au contenu : ainsi la croix, les chevrons et les raccourcis ne se decalent pas au
// moment ou la barre surgit. La bande est la gouttiere de la barre commune (style CARTE).
#define MENU_SBAR_BAND (scroll_gutter(&SCROLL_CARD))
// Raccourcis : marge a droite du dernier, ecart entre deux alternatives.
#define MENU_SC_PAD   (13.0f * g_dpi_scale)
#define MENU_SC_GAP   (14.0f * g_dpi_scale)
// Respiration a droite du libelle, et ecart minimal entre un libelle et sa colonne de
// raccourcis : c'est ce qui donne au menu son allure aeree plutot que compacte.
#define MENU_RIGHT_PAD (40.0f * g_dpi_scale)
#define MENU_SC_MINGAP (56.0f * g_dpi_scale)
#define MENU_MAX      160
// BARRE D'ICONES du menu d'un element (Couper, Copier, Coller...), sous le champ de recherche :
// les actions de tous les jours a portee d'un clic, sans allonger la liste.
// Chaque bouton : icone en couleur, libelle dessous ; tous de la meme largeur (celle du plus long
// libelle), elargis pour occuper la ligne jusqu'a une borne.
#define MENU_STRIP_GAP    ( 2.0f * g_dpi_scale)
#define MENU_STRIP_PADX   ( 6.0f * g_dpi_scale)
#define MENU_STRIP_PADY   ( 4.0f * g_dpi_scale)
#define MENU_STRIP_ICON   (20.0f * g_dpi_scale)
#define MENU_STRIP_MINW   (56.0f * g_dpi_scale)
#define MENU_STRIP_MAXW   (96.0f * g_dpi_scale)   // libelle plus long : coupe avec "..."
#define MENU_STRIP_SPREAD (84.0f * g_dpi_scale)   // largeur maximale atteinte en s'etalant
#define ICON_M_SEARCH   0xE721
#define ICON_M_OPEN     0xE8E5
#define ICON_M_CUT      0xE8C6
#define ICON_M_COPY     0xE8C8
#define ICON_M_PASTE    0xE77F
#define ICON_M_DELETE   0xE74D
#define ICON_M_RENAME   0xE8AC
#define ICON_M_NEWDIR   0xE8F4
#define ICON_M_NEWFILE  0xE7C3
#define ICON_M_COPYPATH 0xE71B
#define ICON_M_PROPS    0xE946
#define ICON_M_RESTORE  0xE7A7
#define ICON_M_WARN     0xE7BA   // triangle d'avertissement
#define ICON_M_ZIP      0xE7B8   // paquet (compresser en zip)
#define ICON_M_EXTRACT  0xE896   // fleche vers le bas (extraire une archive)
#define ICON_M_SETTINGS 0xE713   // engrenage (Options) -- le meme que dans la palette et le menu principal
#define ICON_M_CONSOLE  0xE756   // invite de commandes (ouvrir une console)
#define ICON_M_SELECT   0xE8B3   // cadre en pointilles (inverser la selection) -- pas une coche, lue comme un etat
#define ICON_M_SPLIT_R  0xE90D   // cadre au panneau droit marque (scinder a droite)
#define ICON_M_SPLIT_B  0xE90E   // cadre au panneau bas marque (scinder en bas)
// ICON_CHEVRON_RIGHT / ICON_CHEVRON_DOWN -> deplaces dans glyphs.h (partages avec l'inspector).
#include "glyphs.h"

// Ligne d'AFFICHAGE du menu (aplatie depuis l'arbre MNode).
typedef struct MenuItem {
    const char  *label;
    int          action;
    unsigned int icon;
    const char  *shortcut;
    int          submenu;
    int          sep_after;
    int          shell_cmd;
    int          depth;
    int          expanded;
    void        *node;
    int          img;
    float        u0, v0, u1, v1;
    int          radio;      // 0 = aucun ; 1 = pastille vide ; 2 = pleine ; 3 = pleine+asc ; 4 = pleine+desc
    // Case a COCHER carree a droite (0 = aucune, 1 = decochee, 2 = cochee). Distincte de
    // `radio` : la pastille ronde marque un choix EXCLUSIF dans un groupe, la case marque une
    // bascule INDEPENDANTE. Meme widget que les cases des lignes de fichiers (push_checkbox).
    int          check;
    int          dis;        // 1 = grise/inactif (ex. Coller sans presse-papiers)
    // Couleur (0xAARRGGBB, 0 = aucune) dessinee en PASTILLE dans la colonne d'icone -- une
    // entree du sous-menu "Couleur" porte ainsi l'echantillon de ce qu'elle pose. Exclusif avec
    // `icon`/`img` : c'est la meme colonne.
    unsigned     tint;
} MenuItem;

// Noeud de l'arbre du menu (enfants peuples a la demande pour le shell).
typedef struct MNode {
    char          label[160];
    int           action;
    unsigned int  icon;
    const char   *shortcut;
    int           shell_cmd;
    int           is_submenu;
    int           expanded;
    int           loaded;
    void         *hsub;
    int           pos;
    int           sep_after;
    int           img;
    float         u0, v0, u1, v1;
    struct MNode **kids;
    int           nkids;
    int           radio;     // cf. MenuItem.radio
    int           dis;       // cf. MenuItem.dis
    unsigned      tint;      // cf. MenuItem.tint
    int           check;     // cf. MenuItem.check
    // Menu d'un element (disposition choisie, cf. ctxlayout.h). `strip` : bouton de la barre
    // d'icones du haut, pas une ligne. `hidden` : masquee -- absente du menu, mais la recherche la
    // trouve. Les deux restent des noeuds de l'arbre pour cette raison.
    int           strip;
    int           hidden;
    int           kcap;      // capacite de `kids` (sous-menu statique)
    int           ce1;       // entree de la disposition + 1 (0 : aucune) -- cible du clic droit
} MNode;

// --- Etat du menu (DEFINI dans main.c ; lu/ecrit par la boucle d'entree/rendu et menu.c). ---
extern int   g_menu_open;
extern float g_menu_x, g_menu_y;
extern int   g_menu_target;        // entree (dans P->files) sur laquelle le menu agit (-1 = fond)
extern int   g_menu_tree;
extern char  g_menu_path[1024];
extern int   g_menu_is_dir;
// Destination de "Coller" choisi DANS un menu (pose par menu_activate, lu puis vide par
// l'action) : le DOSSIER clique, comme dans l'Explorateur. Vide = le dossier courant -- le
// raccourci clavier, le menu du fond, et le menu d'un fichier.
extern char  g_paste_dest[1024];
extern int   g_menu_rename_idx;
extern MenuItem g_menu_items[MENU_MAX];
extern Arena g_menu_arena;
// Entrees RACINE du menu courant. La borne doit couvrir le pire cas : nos actions (une quinzaine)
// PLUS tous les verbes que le shell peut rendre (g_shellitems, 48). A 64, une machine chargee
// d'extensions la depassait, et les dernieres entrees ajoutees -- dont "Proprietes" -- quittaient
// le menu en silence.
#define MENU_ROOTS_MAX 128
extern MNode *g_menu_roots[MENU_ROOTS_MAX];
extern int   g_menu_nroots;
// Forme du bloc des entrees de Windows la derniere fois, par sorte d'element : la place a leur
// reserver a l'ouverture, avant qu'elles arrivent (cf. menu.c). Persistee.
#define MENU_SHAPES     32
#define MENU_SHAPE_ROWS 64
typedef struct {
    char               key[24];    // ".txt", "<dossier>", "<lot>" (plusieurs elements)...
    int                n;          // lignes visibles du bloc
    unsigned long long seps;       // bit i : separateur sous la ligne i
    int                openwith;   // "Ouvrir avec" present (range a part dans le menu)
    float              w;          // largeur qu'il faut a ces lignes
} MenuShape;
int              menu_shape_count(void);
const MenuShape *menu_shape_at(int i);               // 0 = la plus recente
void             menu_shape_put(const MenuShape *m);
extern float g_menu_w;
extern float g_menu_scroll;
extern ScrollView g_menu_sv;   // sa barre (geometrie de la frame, glisser)
extern int   g_menu_searchable;
extern char  g_menu_search[128];
extern int   g_menu_cur;   // item "courant" surligne
extern float g_menu_view_h;
extern int   g_menu_shape_start, g_menu_shape_n;
extern ShellMenuItem g_shellitems[48];
extern int   g_shellitem_n;
// Modeles du sous-menu "Nouveau" (handler shell) du menu actuellement ouvert : l'action
// ACT_NEWFROM_BASE + i invoque la commande g_shellnew_cmd[i]. Definis dans menu.c.
#define SHELLNEW_CAP 48
extern int   g_shellnew_cmd[SHELLNEW_CAP];
extern char  g_shellnew_ext[SHELLNEW_CAP][32];      // ".txt", ".docx"... (verbe du handler)
extern char  g_shellnew_label[SHELLNEW_CAP][128];   // "Document texte", "Image bitmap"...
extern int   g_shellnew_n;
extern int   g_menu_count;
extern char  g_menu_labels[MENU_MAX][260];
extern char  g_menu_paths [MENU_MAX][1024];

// --- API (appelee par main.c) ---
void menu_open_for_item(int ei, int w, int h);
void menu_open_for_bg(int w, int h);
void menu_open_for_sort(float mx, float my, int w, int h);   // bouton de tri (version web)
void menu_open_for_drive(const char *path, int with_open, int w, int h);
// Clic droit sur une entree de la barre laterale. `tree` : -1 sans arbre, 0 branche repliee,
// 1 depliee ("Developper" / "Reduire" en tete, comme dans l'Explorateur).
void menu_open_for_place(const char *path, int tree, int w, int h);
void menu_open_for_recent(Pane *pane, float mx, float my, int w, int h);
void menu_open_for_lang(float mx, float my, int w, int h);
// Popup d'options du CHEMIN (bouton "..." a droite du fil d'Ariane).
void menu_open_for_path(Pane *pane, float mx, float my, int w, int h);
int  draw_context_menu(const Theme *th, int w, int h);
int  menu_hit(int h);
int  menu_activate(int it, int w);
int  mouse_over_menu(void);
void menu_search_changed(void);
void menu_move_cur(int dir);   // navigation clavier : deplace l'item courant (dir = +1/-1)
int  menu_x_hit(void);         // 1 si la souris est sur la croix de fermeture du champ
// Barre d'icones : bouton sous la souris (-1 aucun), et son action (1 = le menu doit se fermer).
int  menu_strip_hit(void);
int  menu_strip_activate(int k);
// Geometrie et dessin d'un bouton de la barre, partages avec l'apercu de l'editeur.
float menu_strip_btn_h(void);
// Largeur commune des `n` boutons pour une ligne de `avail` px (bords compris) ; 0 si n <= 0.
float menu_strip_btn_w(const char *const *labels, int n, float avail);
// Largeur minimale de la ligne (bords compris) pour ces libelles.
float menu_strip_need_w(const char *const *labels, int n);
Color menu_strip_tint(const Theme *th, int ce);   // couleur de l'icone d'une entree (CtxEntry)
void  menu_strip_button(Arena *a, const Theme *th, int ce, unsigned icon, const char *label,
                        float bx, float by, float bw, int dis,
                        float clx, float cly, float clw, float clh, int *cnt);
// Clic droit dans le menu ouvert : sur une entree du menu d'un element, le remplace par ce qu'on
// peut faire de cette entree (masquer, ranger ailleurs, personnaliser). 1 = le clic est pris.
int  menu_row_rclick(int w, int h);
void entry_abs_path(Pane *pane, int ei, char *out, int cap);  // chemin absolu d'une entree
void menu_place(float mx, float my, int w, int h);            // (re)positionne le menu ouvert
// A chaque image : les verbes du shell du menu d'element, construits en fond pour toute la
// selection, prennent la place de la ligne "Chargement des actions..." quand ils arrivent.
void menu_shell_pump(int w, int h);

// Defini dans main.c : dispatch d'une action (copier/coller/supprimer/renommer/ouvrir/...).
void menu_action(int action);

#endif // MENU_H
