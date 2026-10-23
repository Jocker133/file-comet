#ifndef PULLSTREAM_H
#define PULLSTREAM_H

// Un decodeur qui POUSSE sa sortie (inflate, LZMA : ils appellent un "puits" a chaque morceau)
// rendu LISIBLE a la demande : il tourne sur un fil a lui et ecrit dans un tampon borne, que le
// lecteur vide quand il veut. C'est ce qui permet, dans un .tar.gz ou un bloc "solide" de 7z, de
// reprendre la lecture la ou on l'avait laissee -- au lieu de tout redecompresser depuis le debut
// pour chaque fichier extrait.
//
// Le producteur s'arrete de lui-meme quand le lecteur ferme le flux : `emit` renvoie alors 0, et
// il doit rendre la main vite (tous nos decodeurs s'arretent au premier refus de leur puits).

#include <stddef.h>

typedef int (*PullEmit)(void *ectx, const unsigned char *p, size_t n);   // 0 = arreter
// Le producteur : pousse toute sa sortie par `emit`. Renvoie 1 si tout s'est bien passe.
typedef int (*PullProduce)(void *ctx, PullEmit emit, void *ectx);

typedef struct PullStream PullStream;

// Demarre le producteur. `ctx` lui est passe tel quel et reste a l'appelant (le liberer APRES
// pull_close). NULL si le fil n'a pas pu partir.
PullStream *pull_open(PullProduce produce, void *ctx);
// Lit jusqu'a `n` octets. > 0 : lus ; 0 : fin du flux (producteur reussi) ; -1 : producteur en
// echec (flux corrompu, lecture impossible).
long long   pull_read(PullStream *ps, void *buf, size_t n);
// Saute `n` octets. 1 = fait, 0 = le flux s'est arrete avant.
int         pull_skip(PullStream *ps, unsigned long long n);
// Arrete le producteur s'il tourne encore, l'attend, libere le flux. Rend le resultat du
// producteur (1 = tout s'est bien passe).
int         pull_close(PullStream *ps);

#endif // PULLSTREAM_H
