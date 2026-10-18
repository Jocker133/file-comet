#ifndef ANIMFRAMES_H
#define ANIMFRAMES_H

// Images ANIMEES (GIF, WebP) : la partie PURE -- lecture du conteneur WebP et composition des
// images sur la toile. Aucun appel systeme ici : le decodage d'une image isolee est confie a WIC
// par animimg.c, tout le reste (ou poser l'image, comment la melanger, quoi effacer apres) se
// decide ici et se teste sans fenetre ni fichier.
//
// Pourquoi composer nous-memes : un GIF ou un WebP anime ne stocke pas des images completes. Il
// stocke des MORCEAUX -- un rectangle qui change -- avec une regle pour la suite (laisser,
// effacer, restaurer). Le decodeur GIF de Windows rend ces morceaux bruts. Celui du WebP compose,
// mais efface en NOIR OPAQUE ce qui devrait redevenir transparent, et ne donne pas la duree des
// images. Les deux formats passent donc par la meme composition, la notre.

#include <stddef.h>

// Pixels : BGRA 8 bits NON premultiplie (le format des textures d'apercu), lignes contigues.

// Regle de pose d'une image sur la toile.
enum {
    ANIM_PUT_COPY  = 0,   // remplace (WebP "sans melange") : la transparence PERCE la toile
    ANIM_PUT_BLEND = 1,   // melange par-dessus selon l'alpha (WebP par defaut)
    ANIM_PUT_GIF   = 2,   // transparence tout-ou-rien du GIF : un pixel transparent ne pose rien
};

// Pose `src` (w x h) en (x, y) sur la toile (cw x ch). Ce qui deborde est ignore.
void anim_put(unsigned char *canvas, int cw, int ch,
              const unsigned char *src, int x, int y, int w, int h, int mode);
// Rend transparent un rectangle de la toile (disposition "effacer").
void anim_clear_rect(unsigned char *canvas, int cw, int ch, int x, int y, int w, int h);
// Copie la toile en appliquant un quart de tour `rot` (0..3, horaire). dst : (w x h) si rot est
// pair, (h x w) sinon.
void anim_rotate(const unsigned char *src, int w, int h, int rot, unsigned char *dst);

// Duree d'affichage reelle d'une image, en ms. Un delai nul ou quasi nul (<= 10 ms) est montre
// a 100 ms, comme le font les navigateurs : beaucoup de fichiers anciens comptent dessus, et
// les jouer "au plus vite" les rendrait illisibles.
int anim_delay_ms(int raw_ms);

// --- Conteneur WebP anime (RIFF / VP8X / ANIM / ANMF) ---------------------------------------
typedef struct {
    size_t off, len;      // donnees de l'image (sous-blocs ALPH / VP8 / VP8L) dans le fichier
    int x, y, w, h;       // rectangle sur la toile
    int dur_ms;           // duree brute (avant anim_delay_ms)
    int blend;            // 1 = melange par l'alpha, 0 = remplace
    int dispose;          // 1 = effacer le rectangle apres affichage
} WebpFrame;

typedef struct {
    int w, h;             // toile
    int loops;            // 0 = infini
    int nframes;
} WebpAnim;

// Lit l'en-tete et la liste des images. `frames` peut etre NULL (on ne fait que compter) ;
// sinon au plus `max` entrees sont remplies. Renvoie le nombre d'images, 0 si le fichier n'est
// pas un WebP ANIME valide (un WebP fixe renvoie 0 : il passe par le chemin ordinaire).
int webp_anim_parse(const unsigned char *buf, size_t len, WebpAnim *out,
                    WebpFrame *frames, int max);

// Fabrique, dans `dst`, un fichier WebP FIXE autonome contenant la seule image `f` -- ce
// qu'un decodeur d'images ordinaire sait lire. Renvoie sa taille, 0 si `cap` ne suffit pas ou
// si l'image est mal formee. Taille necessaire : f->len + 64 au plus.
size_t webp_frame_still(const unsigned char *buf, size_t len, const WebpFrame *f,
                        unsigned char *dst, size_t cap);

#endif // ANIMFRAMES_H
