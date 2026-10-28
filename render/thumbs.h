#ifndef THUMBS_H
#define THUMBS_H

// MINIATURES de contenu pour la vue grille : au lieu de l'icone generique du type, les
// images/videos/PDF montrent une vignette de leur VRAI contenu (facon Explorateur).
//
// Architecture :
//  - Extraction ASYNCHRONE sur un thread dedie, via le cache de miniatures du shell
//    (IShellItemImageFactory::GetImage, SIIGBF_THUMBNAILONLY) : couvre tout ce que les
//    handlers installes savent miniaturer, et profite des vignettes deja pre-calculees
//    par l'Explorateur. Pas de miniature -> cache NEGATIF (l'icone generique reste).
//  - Atlas GPU dedie (cellules fixes) avec eviction LRU : on ne garde que les vignettes
//    des cellules recemment visibles. L'upload se fait sur le THREAD UI (thumbs_pump),
//    le contexte D3D n'etant pas thread-safe.
//  - Fraicheur par mtime (fichier ecrase -> re-extraction) + invalidation par le watcher
//    (une vignette perimee est le defaut le plus visible).

// Demarre le thread d'extraction et cree l'atlas. `msg` est poste a `hwnd` quand une
// miniature est prete (le handler n'a qu'a demander un redessin).
void thumbs_start(void *hwnd, unsigned int msg);

// A appeler UNE fois par frame (thread UI, avant l'emission) : upload dans l'atlas les
// miniatures arrivees du worker, et avance l'horloge LRU.
void thumbs_pump(void);

// Miniature de `path` (UTF-8) : 1 si PRETE -> UV dans l'atlas + taille reelle (w,h <= la
// cellule, aspect d'origine garde). 0 sinon (extraction mise en file au besoin ; dessiner
// l'icone generique en attendant). `mtime` sert de cle de fraicheur. Thread UI uniquement.
int  thumbs_get(const char *path, unsigned long long mtime,
                float *u0, float *v0, float *u1, float *v1, int *w, int *h);

// Le watcher a vu `dir` changer : oublie les miniatures de ce dossier.
void thumbs_invalidate_dir(const char *dir);
// Invalide UNE miniature. Le veilleur sait desormais quel fichier a change (cf. watcher.h) :
// jeter tout le dossier pour une seule ecriture faisait re-extraire des centaines de vignettes
// a chaque rafale, et c'est exactement ce que produit l'enregistrement d'un gros fichier media
// dans un dossier de photos.
void thumbs_invalidate_file(const char *path);

// Taille (px physiques) d'une vignette que la grille s'apprete a afficher. Appelee pendant la
// construction de la frame ; le pump suivant en tire la taille des cellules de l'atlas.
void thumbs_need(float px);

// Texture GPU de l'atlas (a fournir au renderer via renderer_set_thumbs). Elle CHANGE quand
// l'atlas est recree a une autre taille de cellule : le module la repasse lui-meme au renderer.
unsigned int thumbs_atlas_tex(void);

// Device GPU perdu : recree l'atlas et oublie tout (les vignettes se re-extraient).
void thumbs_reset_gpu(void);

#endif // THUMBS_H
