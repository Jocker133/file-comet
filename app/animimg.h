#ifndef ANIMIMG_H
#define ANIMIMG_H

// Lecture d'une image ANIMEE (GIF, WebP) pour l'apercu. Un fil a part decode et compose les
// images (cf. animframes.h) ; l'apercu prend la suivante quand son heure est venue. Le fil a
// TOUJOURS une image d'avance : il compose la suivante pendant que la courante est affichee, si
// bien qu'un decodage lent ne fait attendre que lui.
//
// Fil d'interface uniquement pour toutes ces fonctions.

#include <wchar.h>

typedef struct AnimImg AnimImg;

// Ouvre `path` si c'est une image animee (GIF ou WebP d'au moins deux images) et attend sa
// premiere image -- une attente BORNEE : un fichier lent a lire (reseau) renvoie NULL plutot
// que de figer la fenetre. NULL aussi pour une image fixe : l'appelant prend alors le chemin
// ordinaire. `rot` : quart de tour de la vue (0..3, horaire), applique aux pixels rendus.
// `start` : numero de la premiere image a montrer (reprise apres une rotation).
// `hwnd` / `msg` : message poste quand une image attendue devient prete.
AnimImg *animimg_open(const wchar_t *path, int rot, int start, void *hwnd, unsigned msg);
void     animimg_close(AnimImg *a);   // abandon : le fil se termine et libere tout seul

int  animimg_frames(const AnimImg *a);           // nombre d'images
int  animimg_loops(const AnimImg *a);            // nombre de tours (0 = sans fin)
void animimg_size(const AnimImg *a, int *w, int *h);   // taille des pixels rendus (rotation comprise)

// Image prete ? Renvoie ses pixels BGRA (valables jusqu'a animimg_release), son numero et sa
// duree d'affichage en ms. NULL si le fil la prepare encore : il postera `msg` des qu'elle
// sera prete.
const unsigned char *animimg_take(AnimImg *a, int *index, int *delay_ms);
void animimg_release(AnimImg *a);

// La prochaine image rendue sera `index` (pas a pas, retour en arriere).
void animimg_seek(AnimImg *a, int index);

#endif // ANIMIMG_H
