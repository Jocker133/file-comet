#ifndef SIZES_H
#define SIZES_H

// Calcul recursif des tailles de dossiers (jobs threadpool) + cache par chemin, extrait de
// main.c dans sizes.c. Le parcours d'un dossier (taille + nb dossiers/fichiers) tourne en
// arriere-plan, borne a quelques jobs simultanes ; les resultats reviennent par une file et
// sont fusionnes dans les entrees du panneau cote UI. Cache persiste dans fc_sizecache.dat,
// dans le dossier des reglages.

#include "app.h"   // Pane

// Lance les jobs de taille du panneau. `force` :
//   SIZES_NAV   (0) navigation : valeurs du cache affichees tout de suite, puis tout recalcule ;
//   SIZES_FORCE (1) F5 : tout recalcule, sans montrer le cache ;
//   SIZES_KEEP  (2) rafraichissement du veilleur : les dossiers dont la taille a ete reportee du
//                   listing precedent (size_ready) sont laisses tels quels, les autres recalcules.
//                   Le veilleur ne voit que les enfants directs : un sous-dossier dont le contenu
//                   change voit sa date changer, c'est ce qui le designe.
enum { SIZES_NAV = 0, SIZES_FORCE = 1, SIZES_KEEP = 2 };
void kick_size_jobs(Pane *pane, int pane_idx, int force);
// Fait passer EN TETE de la file les calculs de ce panneau qui portent sur les entrees `idx`
// (index dans pane->files) -- celles que l'utilisateur a sous les yeux. Le reste garde son ordre.
// A appeler (thread UI) quand la zone visible change ; quelques dizaines d'index au plus.
void sizes_prioritize(int pane_idx, const int *idx, int n);
// Calcul coupe (reglage ou support) : calcule quand meme CE dossier, sur demande (un clic sur
// sa case "--"). Le dossier reste demande pour la session : un rafraichissement le recalcule.
void size_demand(Pane *pane, int pane_idx, int index);
// Des calculs de ce panneau sont-ils en attente ou en cours ? (la roue de l'en-tete)
int  sizes_busy(int pane_idx);
unsigned consume_size_results(void);                       // (thread UI) fusionne les resultats prets ; renvoie le masque des panneaux modifies
void size_cache_set_dir(const char *dir_utf8);             // dossier du cache (celui des reglages)
void size_cache_save(void);                                // persiste le cache (fichier separe)
void size_cache_load(void);                                // recharge le cache au demarrage

void sizes_forget_media(void);  // oublie le type de support sonde par lettre (lecteurs changes)
// Nature du support d'un dossier (sondee une fois par lettre ; thread UI seulement).
int  sizes_media_hdd(const char *dir);   // disque a tetes (penalite de deplacement)
int  sizes_media_net(const char *dir);   // partage reseau (lettre ou UNC)

// PAUSE du calcul (thread UI) : une recherche dans le contenu lit le meme disque, et c'est elle
// que l'utilisateur attend devant l'ecran. En pause, aucun parcours ne demarre et ceux en cours
// s'arretent a leur prochain lot (64 Ko de noms) ; a la reprise, tout repart ou il en etait.
// Les requetes en attente restent en file : la roue de l'en-tete continue de tourner.
void sizes_pause(int on);

void sizes_init(void);       // init la section critique du module (appele par main au demarrage)
void sizes_shutdown(void);   // detruit la section critique (appele par main a la fermeture)

#endif // SIZES_H
