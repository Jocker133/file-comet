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
void inspector_file_changed(const char *dir);   // le dossier du fichier affiche a change
int  inspector_pump(void);   // (par frame) recharge quand le fichier s'est CALME ; 1 = redessiner
int  inspector_reload_pending(void);   // 1 si un rechargement attend : garder la boucle eveillee
void inspector_close(void);
// Quart de tour de la VUE (dir > 0 : horaire). Ne touche PAS le fichier : c'est un etat
// d'affichage, remis a zero au changement d'image.
void inspector_rotate(int dir);        // croix / Echap
int  inspector_is_open(void);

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

// Le point (mx,my) est-il sur le separateur ? 0 = non, 1 = vertical (curseur <->),
// 2 = horizontal (curseur haut-bas).
int  inspector_divider_at(int mx, int my);

// Pendant un glissement du separateur : recalcule le ratio depuis la position souris.
void inspector_divider_move(int mx, int my);

// --- Apercu TEXTE : selection a la souris (pour copier, pas pour editer) ---
int  inspector_text_at(int mx, int my);    // (mx,my) est-il sur la zone de texte ?
int  inspector_image_at(int mx, int my);   // souris sur l'image affichee (clic droit)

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

#endif // INSPECTOR_H
