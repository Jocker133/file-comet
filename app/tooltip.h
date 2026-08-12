#ifndef TOOLTIP_H
#define TOOLTIP_H

// Infobulle de survol : UN service pour toute l'application.
//
// Il y en avait deux, ecrites separement (les boutons du popup de vue, les chemins de la barre
// laterale). Chacune avait son minuteur, son etat, son dessin et sa notion du delai -- et le
// reglage "Afficher les infobulles" n'en coupait qu'une : l'autre continuait d'apparaitre, donc
// le reglage MENTAIT. Deux implementations d'une meme idee ne restent jamais d'accord.
//
// Le service est en mode immediat, comme le reste de l'interface. A chaque image, celui qui
// possede une zone survolable declare "le pointeur est sur CECI" ; le service seul decide du
// delai, de l'apparition, du placement et du dessin. L'identite de la cible est une CHAINE
// stable (un chemin, un identifiant de commande) : c'est elle qui distingue "le pointeur n'a pas
// bouge de cible" de "il est passe a la suivante", sans que l'appelant ait a se souvenir de rien.
//
// Le contenu n'est demande QUE lorsque la carte va s'afficher : tooltip_hover renvoie 0 pendant
// tout le temps d'attente, et l'appelant n'a alors rien a calculer. Une taille de dossier ou une
// date formatee ne se paient pas 165 fois par seconde pour une carte qui n'existe pas encore.

#include "theme.h"
#include "font.h"

#define TOOLTIP_MAX_ROWS  8
#define TOOLTIP_LABEL_MAX 48
#define TOOLTIP_VALUE_MAX 320
#define TOOLTIP_CHIP_MAX  40

// Ou poser la carte par rapport au point d'ancrage donne.
typedef enum {
    TT_BELOW = 0,   // (ax, ay) = coin haut-gauche
    TT_ABOVE        // (ax, ay) = coin bas-gauche (la carte monte)
} TooltipPlace;

// Debut d'image : oublie la cible declaree a l'image precedente et vide les lignes.
void tooltip_begin_frame(void);

// Le pointeur se repose sur `key`. Renvoie 1 si la carte doit etre REMPLIE maintenant.
int  tooltip_hover(const char *key, float ax, float ay, TooltipPlace place);

// Lignes de la carte -- a n'appeler que si tooltip_hover a renvoye 1.
void tooltip_row(const char *label, const char *value);
// Ligne de COMMANDE : le nom de l'action, puis ses raccourcis en pastilles. C'est ce qui fait
// decouvrir un raccourci a l'endroit ou l'on s'en servirait, plutot que dans une liste a part.
// `sc1`/`sc2` peuvent etre NULL ou vides.
void tooltip_cmd(const char *label, const char *action, const char *sc1, const char *sc2);
// Ligne d'ALERTE (rouge) : ce que la carte doit dire de travers sur sa cible, par exemple un
// marque-page dont le dossier a disparu.
void tooltip_warn(const char *text);

// Dessine la carte et renvoie le nombre de formes emises (a ajouter au compte de l'appelant).
// A appeler TOUT A LA FIN de l'image, et dans l'arene de frame : le rendu se fait en bandes, et
// seule la derniere passe par-dessus les popups. La carte doit donc y etre, avec la police de
// cette bande-la -- pousser ailleurs la ferait disparaitre sous un popup, ou piocher dans le
// mauvais atlas de glyphes.
int tooltip_emit(const Theme *th, Font *f, int w, int h);

// Millisecondes restantes avant l'apparition, ou -1 si rien n'est en attente. La souris immobile
// ne produit aucun evenement : sans ce reveil, une carte dont le delai expire ne s'afficherait
// qu'au prochain mouvement -- c'est-a-dire jamais, puisque bouger change la cible.
double tooltip_due_in_ms(void);

#endif // TOOLTIP_H
