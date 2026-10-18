#ifndef MEDIACOVER_H
#define MEDIACOVER_H

// POCHETTE d'un fichier audio (image d'album integree au MP3, M4A, FLAC...), demandee au shell
// dans un fil a part : la lire passe par le gestionnaire de proprietes du format, qui peut
// prendre son temps -- surtout sur un partage reseau. Fil d'interface uniquement.

#include <wchar.h>

typedef struct MediaCover MediaCover;

// Lance l'extraction (au plus `size` pixels de cote). `msg` est poste a `hwnd` quand c'est fini.
MediaCover *cover_request(const wchar_t *path, int size, void *hwnd, unsigned msg);
// 0 = en cours ; 1 = prete (pixels BGRA serres, valables jusqu'a cover_close) ; -1 = aucune.
int  cover_take(MediaCover *c, const unsigned char **px, int *w, int *h);
void cover_close(MediaCover *c);

#endif // MEDIACOVER_H
