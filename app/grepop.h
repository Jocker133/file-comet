#ifndef GREPOP_H
#define GREPOP_H

// RECHERCHE DANS LE CONTENU : le POPUP et son modele.
//
// Un geste, pas un lieu. Ctrl+Maj+F ouvre une boite au-dessus du volet ; on tape, la passe part
// quand la phrase se pose ; Echap referme, et rien n'occupe l'ecran tant qu'on ne cherche pas.
// La boite a sa propre PORTEE -- le dossier courant, son sous-arbre, la selection -- qui n'est
// pas le filtre du listing : on cherche d'un cote, on range de l'autre, et la liste derriere
// n'est jamais filtree par ce qu'on trouve ici.
//
// Ce fichier tient l'etat VIVANT du popup et l'orchestration (ensemble de fichiers, passe,
// apercu) ; la saisie (WndProc) et le dessin (build_frame_ui) restent dans main.c et LISENT
// cet etat -- le partage habituel (cf. tfpop.h).

#include "app.h"
#include "editfield.h"
#include "grepsearch.h"

#define GREPOP_DEBOUNCE_MS 250.0   // la pause qui separe deux mots quand on tape

enum { GREPOP_SCOPE_FOLDER = 0, GREPOP_SCOPE_TREE = 1, GREPOP_SCOPE_SEL = 2 };

// --- Etat vivant ---
extern int       g_grepop_open;
extern char      g_grepop_query[GREP_NEEDLE];
extern char      g_grepop_mask[128];
extern EditField g_grepop_ef, g_grepop_mask_ef;
extern int       g_grepop_focus;       // 0 = la phrase, 1 = le masque, 2 = l'apercu, 3 = sa recherche,
                                       // 4 = le dossier ou l'on cherche

// --- FILTRES de la portee : deux listes de choix a cocher, pas un masque a rediger -- on
// reconnait ce qu'on choisit, et les choix coches par defaut se voient.
//   DOSSIERS : coche = jamais ouvert. On nomme ce qu'on ecarte : un depot git range des milliers
//     d'objets, un node_modules des dizaines de milliers de fichiers, la corbeille ce qu'on a jete.
//   TYPES : coche = lu. On nomme ce qu'on cherche. Le premier choix, "texte et autres fichiers",
//     couvre tout ce que les suivants ne nomment pas : le decocher limite la recherche aux types
//     coches ("seulement les PDF").
typedef struct GrepChoice {
    int         label_id;     // libelle traduit ; 0 = le motif lui-meme sert de libelle
    const char *pattern;      // masque de noms (syntaxe de grepset_mask_match, virgules) ;
                              // NULL = tout ce que les autres types ne nomment pas
    int         on_default;
} GrepChoice;
enum { GREPOP_DIRS = 0, GREPOP_TYPES = 1 };
extern const GrepChoice *const g_grepop_pick_tab[2];   // par famille (GREPOP_DIRS, GREPOP_TYPES)
extern const int      g_grepop_pick_n[2];
extern unsigned       g_grepop_pick[2];      // bit i = le choix i est coche (persiste)
// Deux PASTILLES sous la phrase, chacune deroule son menu : les FILTRES (masque de noms, types
// lus, dossiers ecartes -- une seule pastille, la ligne reste courte quand l'apercu prend la
// moitie de la largeur) et la PORTEE (ce dossier, ses sous-dossiers, la selection, un autre
// dossier).
enum { GREPOP_MENU_FILTERS = 0, GREPOP_MENU_SCOPE = 1 };
extern int            g_grepop_pick_open;    // le menu deroule : -1 = aucun, sinon GREPOP_MENU_*
// Rects poses par le dessin, relus par lui a l'image suivante (clic hors du menu = le fermer).
extern float g_grepop_pick_bx[2], g_grepop_pick_by[2], g_grepop_pick_bw[2], g_grepop_pick_bh[2];   // les pastilles
extern float g_grepop_pick_lx, g_grepop_pick_ly, g_grepop_pick_lw, g_grepop_pick_lh;               // le menu
unsigned    grepop_pick_default(int fam);    // les choix coches par defaut, d'apres la table
// Types coches d'apres l'ancien masque unique d'exclusion (dossiers puis types ecartes).
unsigned    grepop_types_from_v1(unsigned excl);
const char *grepop_pick_label(int fam, int i);
void        grepop_pick_toggle(int fam, int i);
// Masques pour le parcours. Rendent la longueur. `keep` rend -1 quand tout ce que les types
// ecartes laissent est lu (pas de restriction) ; sinon le masque des seuls types a lire.
int         grepop_skip_dirs(char *out, int cap);
int         grepop_skip_files(char *out, int cap);
int         grepop_keep_files(char *out, int cap);
// Resume pour un bouton : les dossiers coches ; les types lus ("Tous", "Tous sauf ...", ou
// leur liste). "" si aucun.
int         grepop_pick_summary(int fam, char *out, int cap);
// Le champ qui a le focus : son etat d'edition et son tampon (avec sa capacite).
EditField *grepop_focus_ef(void);
char      *grepop_focus_buf(int *cap);
extern int       g_grepop_case;        // casse exacte
extern int       g_grepop_word;        // mot entier
extern int       g_grepop_scope;       // GREPOP_SCOPE_*
extern int       g_grepop_sel;         // correspondance selectionnee (-1 = aucune)
extern float     g_grepop_scroll;      // defilement de la liste (px)
extern char      g_grepop_root[1024];  // dossier d'ou l'on cherche (chemins relatifs a lui)
// Ce DOSSIER se change dans le popup, sans aller d'abord s'y placer : un champ sur la rangee des
// portees (focus 4), et un bouton qui ouvre la fenetre "Choisir un dossier" de Windows.
extern char      g_grepop_root_buf[1024];   // ce qu'on tape ; copie de g_grepop_root a l'entree
extern EditField g_grepop_root_ef;
extern int       g_grepop_root_bad;         // Entree sur un chemin qui n'est pas un dossier
void grepop_root_edit(void);                // le champ prend le clavier, chemin actuel selectionne
// Cherche desormais dans `dir` (chemin absolu d'un dossier) : un seul point de depart, la
// selection d'origine ne vaut plus (Selection passe a Sous-dossiers), et la recherche repart.
void grepop_set_root(const char *dir);
extern int       g_grepop_selcount;    // elements selectionnes a l'ouverture (portee Selection)
// Rects poses par le dessin, lus par la saisie (clic dehors, molette).
extern float     g_grepop_x, g_grepop_y, g_grepop_w, g_grepop_h;
extern float     g_grepop_list_y, g_grepop_list_h;
extern float     g_grepop_rowh;        // hauteur d'une ligne de resultat (molette, pages)
extern int       g_grepop_reveal;      // la selection a bouge au clavier : l'amener a l'ecran

// --- Resultats de la derniere passe terminee ---
// Ils SURVIVENT a la fermeture du popup : on va voir un resultat, on revient a la liste (le
// raccourci la rouvre telle quelle), ou l'on passe au suivant sans la rouvrir (F8).
extern GrepResults g_grepop_res;
extern GrepNeedle  g_grepop_needle;    // celle des resultats affiches (surlignage de l'apercu)
// Change a chaque remise a zero des resultats. Entre deux, la liste ne fait que s'allonger par le
// bas : ce qui en est tire (le regroupement par fichier du dessin) se complete au lieu de se refaire.
extern int         g_grepop_res_gen;

// --- Historique des phrases cherchees (persiste), la plus recente en tete ---
#define GREPOP_HIST_N 20
extern char g_grepop_hist[GREPOP_HIST_N][GREP_NEEDLE];
extern int  g_grepop_hist_n;
extern int  g_grepop_hist_open;        // la liste de l'historique est deroulee
extern int  g_grepop_hist_cur;         // sa ligne courante au clavier (-1 = aucune)
void grepop_hist_push(const char *q);  // en tete, sans doublon
void grepop_hist_pick(int i);          // reprend la phrase i : elle part tout de suite

// --- Reglages (persistes) ---
extern int   g_grepop_max_mb;          // fichiers plus gros : sautes (Mo)
extern float g_grepop_split;           // part de la liste dans liste + apercu (separateur)
// L'APERCU s'ouvre a droite de la liste (dessous si la fenetre est etroite) au premier clic sur
// une correspondance, et se referme par Echap ou son bouton. Le popup le rouvre comme on l'a laisse.
extern int   g_grepop_pv_open;
#define GREPOP_MAX_MB_DEFAULT 8
// Pas du reglage, en Mo : de quoi viser un journal sans relire un disque de videos.
extern const int g_grepop_max_mb_steps[];
extern const int g_grepop_max_mb_nsteps;

// Relance tout : la portee est reparcourue (des fichiers ont pu changer), puis la passe repart.
void grepop_rerun(void);
// Des resultats sont la (popup ouvert ou non).
int  grepop_has_results(void);
// Correspondance suivante (+1) / precedente (-1), popup FERME : la selection avance (en boucle)
// et la navigation part comme pour Entree. 0 s'il n'y a rien a parcourir.
int  grepop_step(int dir);

// Ouvre sur `root`. `folders` = points de depart des portees Dossier/Sous-dossiers (le dossier
// courant, ou les membres d'une collection) ; `sel` = la selection, pour la portee Selection.
// Tout est copie : l'appelant peut passer des chaines de frame.
void grepop_open(const char *root, const char *const *folders, int nfolders,
                 const char *const *sel, int nsel);
void grepop_close(void);
void grepop_set_scope(int scope);
void grepop_toggle_case(void);
void grepop_toggle_word(void);

// Par image : construit l'ensemble quand la portee change, lance la passe quand la phrase s'est
// posee (sans attendre la fin du parcours), ramasse ce qu'elle a publie. Pose g_dirty tant que
// quelque chose bouge.
void grepop_tick(void);
// 0 = au repos, 1 = parcours des dossiers seul, 2 = passe en vol (`done`/`total` = avancement ;
// `total` grandit encore tant que grepop_walking).
int  grepop_status(int *done, int *total);
int  grepop_walking(void);   // le parcours de la portee est encore en cours
int  grepop_busy(void);   // quelque chose tourne : garder la boucle eveillee
int  grepop_set_count(void);   // fichiers dans la portee (-1 tant que l'ensemble n'est pas pret)

// Une correspondance : son dossier absolu, son nom, son chemin, son dossier RELATIF a la racine.
const char *grepop_hit_dir(int i);
const char *grepop_hit_name(int i);
void        grepop_hit_path(int i, char *out, int cap);
void        grepop_hit_reldir(int i, char *out, int cap);

// APERCU du fichier de la correspondance `i` : charge (avec cache) et rend 1 si du texte est la.
int  grepop_preview_load(int i);
int  grepop_preview_nlines(void);
// Copie la ligne `line` (a partir de 1), tabulations converties, CR/LF retires ; rend sa longueur.
int  grepop_preview_line(int line, char *out, int cap);
// Tampon d'une ligne d'apercu (octets d'affichage, zero final compris). Au-dela, la ligne est
// COUPEE : un fichier minifie peut tenir en une ligne de plusieurs Mo, qu'on ne dessine pas.
#define GREP_PV_LINE 4096
// La plus longue ligne du fichier, en CARACTERES (tabulation = 4), bornee a GREP_PV_LINE :
// la largeur que le defilement horizontal doit pouvoir atteindre. Calculee au chargement.
int  grepop_preview_maxcols(void);
// 1 si la ligne `line` depasse GREP_PV_LINE (l'apercu en montre le debut, suivi de "...").
int  grepop_preview_line_cut(int line);
// Le texte BRUT du fichier entre (l0, c0) et (l1, c1) -- lignes a partir de 1, colonnes
// d'affichage de grepop_preview_line --, tabulations d'origine, fins de ligne en CRLF. A liberer
// par free ; NULL si la plage est vide.
char *grepop_preview_copy(int l0, int c0, int l1, int c1);
// Change a chaque fichier charge (ou lache) par l'apercu : ce qui depend de son texte se refait.
int  grepop_preview_gen(void);

// RECHERCHE DANS L'APERCU (Ctrl+F) : une barre posee sur le texte, son champ (focus 3), et les
// occurrences, en lignes a partir de 1 et colonnes d'AFFICHAGE -- celles de la selection.
extern int       g_grepop_pf_open;
extern char      g_grepop_pf_q[GREP_NEEDLE];
extern EditField g_grepop_pf_ef;
typedef struct { int line, c0, c1; } GrepPvMatch;
// Les occurrences de `q` dans l'apercu, dans l'ordre du texte : au plus `cap` ecrites, le
// nombre total rendu.
int  grepop_preview_find(const GrepNeedle *q, GrepPvMatch *out, int cap);

// ACTIVATION (Entree, double-clic) : le popup se ferme et laisse une demande de navigation que
// main.c consomme hors emission -- aller au dossier, selectionner le fichier, ouvrir l'apercu
// a la ligne. Le dossier ou l'on arrive est retenu : y rouvrir le popup reprend CETTE recherche
// au lieu d'en commencer une dans le dossier du resultat.
void grepop_activate(int i);
// Meme chose pour une adresse ou l'on est envoye depuis le popup (collection des resultats).
void grepop_remember_dest(const char *dir);
extern char g_grepop_go_dir[1024];
extern char g_grepop_go_name[520];
extern int  g_grepop_go_line;   // 0 = rien a faire

#endif // GREPOP_H
