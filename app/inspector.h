#ifndef INSPECTOR_H
#define INSPECTOR_H

// INSPECTOR : panneau de PREVIEW. S'ouvre avec la barre ESPACE sur
// l'entree selectionnee, se place a droite ou en bas de la zone de contenu (mode auto =
// selon l'espace disponible, ou force par les boutons), separe des panneaux par un
// SEPARATEUR draggable. Pour les images (tout ce que WIC sait decoder : PNG/JPEG/BMP/GIF/
// TIFF + WebP/AVIF si codecs installes) : viewer complet -- zoom ajuste/1:1/rempli, damier
// de transparence, badge de % en bas a droite. Pour le reste : grande icone du fichier.
// La carte d'INFOS (chevron en haut a droite) a 2 niveaux : basique (chemin/type/taille/
// dates) et complet (TOUTES les proprietes du shell Windows -- property store).

#include "theme.h"   // Theme

// Disposition PAR DEFAUT a l'ouverture (reglage Options, persiste) :
// 0 = auto (selon l'espace disponible), 1 = force a droite, 2 = force en bas.
void inspector_set_layout(int mode);

void inspector_toggle(void);       // barre Espace : ouvre/ferme
void inspector_gpu_reset(void);    // device GPU perdu : oublie la texture, rechargera
void inspector_file_changed(const char *dir);   // le dossier du fichier affiche a change (F5, detail perdu)
void inspector_file_touched(const char *path);  // ce fichier precis a change (detail du veilleur)
int  inspector_pump(void);   // (par frame) recharge quand le fichier s'est CALME ; 1 = redessiner
int  inspector_reload_pending(void);   // 1 si un rechargement attend : garder la boucle eveillee
// Delai avant la prochaine image d'une animation affichee (ms) ; -1 = rien a attendre (pas
// d'animation, en pause, ou le fil de decodage reveillera lui-meme la boucle).
double inspector_due_in_ms(void);
void inspector_close(void);
// Quart de tour de la VUE (dir > 0 : horaire). Ne touche PAS le fichier : c'est un etat
// d'affichage, remis a zero au changement d'image.
void inspector_rotate(int dir);        // croix / Echap
int  inspector_is_open(void);

// --- Recapitulatif d'une selection MULTIPLE -------------------------------------------------
// A partir de DEUX elements selectionnes, l'apercu perd son sens : previsualiser l'un des dix
// fichiers repond a une question que personne n'a posee -- c'est la ligne focus, designee par
// le hasard du dernier clic. La zone d'affichage montre alors ce qu'on a reellement sous la
// main : combien d'elements, de quels types, pour quel poids.
//
// Le regroupement se fait par LIBELLE DE TYPE -- le meme que la colonne Type et que le popup
// de types. Deux notions de "type" dans la meme application se paieraient cher le jour ou
// l'on voudra restreindre une selection a un type : les deux doivent designer le meme ensemble.
#define INSP_SEL_TYPES_MAX 32
typedef struct {
    char label[48];            // libelle de type ("Image PNG", "Dossier de fichiers"...)
    char repr[1024];           // chemin d'un representant : sert a en prendre l'icone
    int  count;
    int  is_dir;
    unsigned long long size;   // somme des tailles CONNUES de ce type
    int  size_known;           // 0 = une taille au moins manque (dossier pas encore parcouru)
} InspSelType;

// main.c calcule, l'inspecteur affiche. Le panneau reste un observateur de la selection et
// jamais l'inverse : c'est ce qui lui evite de devenir un deuxieme point de commande.
void inspector_set_selection(int nsel, int ndirs, int nfiles,
                             unsigned long long total, int total_known,
                             const InspSelType *types, int ntypes);
void inspector_clear_selection(void);   // retour a un seul element (ou aucun)
int  inspector_sel_multi(void);         // 1 si le recapitulatif est affiche
int  inspector_sel_sort(void);          // 0 = par nombre, 1 = par taille (persiste)
void inspector_set_sel_sort(int mode);

// Ouvre l'apercu (s'il ne l'est pas) et amene la ligne `line` (a partir de 1) de `abs_path` a
// l'ecran des que ce fichier est affiche -- tout de suite s'il l'est deja, sinon au prochain
// inspector_set_file qui le nomme. Le fichier est lu comme du texte quelle que soit son extension.
void inspector_goto_line(const char *abs_path, int line);

// La selection a (peut-etre) change : charge `abs_path` si different du fichier courant.
// `name` = nom seul (icone), `type_label` = libelle de type (carte d'infos), `is_dir`.
void inspector_set_file(const char *abs_path, const char *name,
                        const char *type_label, int is_dir, unsigned long long size);

// Reserve la zone de l'inspector DANS le rect de contenu (le modifie en place : les
// panneaux recoivent le reste). Memorise la zone + le rect du separateur pour la frame.
// Reserve la tranche de l'inspecteur dans la zone de contenu (le reste revient aux panneaux).
// `top_reserved` : hauteur INTOUCHABLE en haut a droite -- c'est la bande des boutons de
// fenetre (reduire / agrandir / fermer). Sans elle, l'inspecteur a droite demarre a y=0 et,
// comme il est dessine apres eux, il les recouvre : la fenetre devient impossible a fermer
// autrement qu'au clavier. Ne s'applique qu'au placement A DROITE ; en bas, la question ne se
// pose pas.
void inspector_split(float *cx, float *cy, float *cw, float *ch, float top_reserved);

// Dessine l'inspector (chrome + image/icone + carte d'infos + badge %) et traite les
// clics de SES boutons. A appeler apres les pane_emit, avant les overlays. Renvoie le
// nombre de shapes emises.
int inspector_build_emit(const Theme *th, int w, int h);

// Demarre le thread de lecture des proprietes shell. `msg` est poste a `hwnd` quand un
// resultat est pret, pour reveiller le rendu. Sans cet appel, la carte complete reste sans
// lignes de proprietes -- mais jamais au prix d'un blocage.
void inspector_props_start(void *hwnd, unsigned int msg);

// Le point (mx,my) est-il sur le separateur ? 0 = non, 1 = vertical (curseur <->),
// 2 = horizontal (curseur haut-bas).
int  inspector_divider_at(int mx, int my);

// Pendant un glissement du separateur : recalcule le ratio depuis la position souris.
void inspector_divider_move(int mx, int my);

// --- Apercu TEXTE : selection a la souris (pour copier, pas pour editer) ---
int  inspector_text_at(int mx, int my);    // (mx,my) est-il sur la zone de texte ?
int  inspector_image_at(int mx, int my);   // souris sur l'image affichee (clic droit)

// Video ou son affiche : raccourcis clavier. inspector_media_active() dit s'il y a quelque
// chose a lire -- sinon la touche doit poursuivre son chemin (la liste, le lecteur de musique).
enum { INSP_MEDIA_PLAYPAUSE = 0, INSP_MEDIA_PLAY, INSP_MEDIA_PAUSE, INSP_MEDIA_BACK,
       INSP_MEDIA_FORWARD, INSP_MEDIA_VOLUP, INSP_MEDIA_VOLDOWN, INSP_MEDIA_MUTE };

// Version web : boutons de la FICHE de l'element (sous l'apercu). Le clic ne fait que deposer
// la demande ; l'application la reprend hors du dessin, par les memes chemins que le clavier
// (Entree, F2, copier le chemin). 0 = rien demande ; la lecture remet a zero.
enum { INSP_REQ_OPEN = 1, INSP_REQ_COPYPATH, INSP_REQ_RENAME };
int inspector_take_request(void);
int  inspector_media_active(void);
void inspector_media_command(int what);

// Barre de temps et curseur de volume : glissement relaye par main.c (comme le deplacement
// ci-dessous).
int  inspector_seek_at(int mx, int my);    // 1 = barre de temps, 2 = volume, 0 = rien
void inspector_seek_down(int mx, int my);  // prise : la lecture se suspend
void inspector_seek_move(int mx, int my);  // glissement : position approchee
void inspector_seek_up(void);              // lacher : position exacte, reprise eventuelle

// Deplacement dans l'image quand elle deborde de sa zone (zoom 1:1 sur une grande image).
int  inspector_pan_at(int mx, int my);     // deplacable sous ce point ?
void inspector_pan_down(int mx, int my);   // prise
void inspector_pan_move(int mx, int my);   // glissement
void inspector_pan_up(void);               // lacher
void inspector_text_down(int mx, int my);  // pose l'ancre de selection (debut du drag)
void inspector_text_move(int mx, int my);  // etend la selection (pendant le drag)
int  inspector_has_selection(void);        // 1 si une selection de texte existe
void inspector_copy_selection(void *hwnd); // copie la selection (presse-papier texte)

// Molette au-dessus de l'inspector : defile le texte / tourne les pages d'un PDF /
// consommee sur une image. Renvoie 1 si consommee (la liste derriere ne defile pas).
int  inspector_wheel(int mx, int my, int delta);

// Le contenu de `path` vient d'arriver (copie d'un fichier de telephone) : recharger tout de
// suite si c'est le fichier montre.
void inspector_content_ready(const char *path);

#endif // INSPECTOR_H
