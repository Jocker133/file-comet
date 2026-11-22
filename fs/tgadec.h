#ifndef TGADEC_H
#define TGADEC_H

// Images TGA (Truevision) : le format des textures de jeu, des sprites, des exports de
// moteurs 3D. Windows n'a pas de decodeur pour lui -- ni miniature, ni apercu sans aide.
//
// Couvert : types 1/2/3 (palette, couleurs vraies, niveaux de gris) et leurs versions
// compressees RLE 9/10/11 ; 15/16/24/32 bits par pixel (8/16 en gris, index 8/16 en palette) ;
// les quatre origines (bas/haut, gauche/droite). Le format n'a pas de signature : c'est
// l'EXTENSION qui decide qu'un fichier est un TGA, l'en-tete n'est que verifie.
//
// Sortie : BGRA 8 bits, lignes de HAUT en BAS, alpha NON premultiplie. Une image dont l'alpha
// est nul partout (ecrivains qui laissent ce canal a 0) ressort opaque -- sinon elle serait
// invisible.

#include <stddef.h>

// Bornes de ressources : 64 Mpx (256 Mo en BGRA) au plus, et le fichier qui va avec.
#define TGA_MAX_PIXELS (1u << 26)
#define TGA_MAX_FILE   ((size_t)18 + 255 + 65536 * 4 + (size_t)TGA_MAX_PIXELS * 4)

// Decode `len` octets. Renvoie un tampon malloc (w*h*4 octets, a liberer avec free) et pose
// *w / *h ; NULL si l'en-tete est invalide, le type non gere, les donnees tronquees ou
// l'image trop grande. Aucune lecture hors de [data, data + len).
unsigned char *tga_decode(const unsigned char *data, size_t len, int *w, int *h);

// Le nom (UTF-8) se termine-t-il par ".tga" (casse indifferente) ?
int tga_has_ext(const char *name);

#ifdef _WIN32
#include <wchar.h>
// Lit le fichier et le decode (meme contrat que tga_decode). Ouvert en partage large : un
// editeur qui garde le fichier ouvert n'empeche pas l'apercu.
unsigned char *tga_load_file(const wchar_t *path, int *w, int *h);
#endif

#endif // TGADEC_H
