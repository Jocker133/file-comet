#ifndef VIDEOPLAY_H
#define VIDEOPLAY_H

// Lecture d'une VIDEO pour l'apercu, par Media Foundation (le moteur de lecture de Windows :
// les memes formats et codecs que le lecteur du systeme, son compris, aucune dependance).
//
// Le moteur travaille en "serveur d'images" : il decode et cadence, nous lui demandons l'image
// courante quand il en a une nouvelle, a la taille ou on va l'afficher. Le decodage passe par
// le GPU (peripherique Direct3D 11 PROPRE au lecteur, independant du rendu de l'application) ;
// sans GPU utilisable, le moteur decode en logiciel et rend dans une image en memoire.
//
// Fil d'interface uniquement. Les evenements du moteur arrivent sur ses propres fils : ils ne
// font que poser des drapeaux et poster `msg` a `hwnd` pour reveiller la boucle.

#include <wchar.h>

typedef struct VideoPlay VideoPlay;

enum { VID_LOADING = 0, VID_READY = 1, VID_ERROR = 2 };

// Lance le chargement (sans attendre). NULL si Media Foundation est indisponible.
VideoPlay *video_open(const wchar_t *path, void *hwnd, unsigned msg);
void       video_close(VideoPlay *v);   // arrete le son et libere tout

int  video_state(VideoPlay *v);
// Taille d'affichage de la video (proportions de pixel appliquees). 0 tant qu'inconnue.
int  video_size(VideoPlay *v, int *w, int *h);
int  video_has_audio(VideoPlay *v);

// Une nouvelle image est-elle a prendre ? (image suivante en lecture, premiere image prete,
// fin d'un deplacement dans le temps). Sans effet de bord visible : se rappeler la reponse.
int  video_frame_due(VideoPlay *v);
// Rend l'image courante en w x h (BGRA serre, valable jusqu'au prochain appel). NULL si echec.
const unsigned char *video_grab(VideoPlay *v, int w, int h);

void   video_play(VideoPlay *v);
void   video_pause(VideoPlay *v);
int    video_playing(VideoPlay *v);    // 1 = en lecture (ni en pause, ni arrivee a la fin)
int    video_ended(VideoPlay *v);
double video_time(VideoPlay *v);       // position (s)
double video_duration(VideoPlay *v);   // duree (s), 0 si inconnue
// Deplacement dans le temps. `fast` : position approchee (image cle la plus proche) -- pour
// suivre la souris sur la barre sans attendre le decodage exact de chaque position.
void   video_seek(VideoPlay *v, double t, int fast);
void   video_set_muted(VideoPlay *v, int muted);

#endif // VIDEOPLAY_H
