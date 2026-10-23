#ifndef LZMA_H
#define LZMA_H

// Decompression LZMA / LZMA2 / .xz, ecrite MAISON (zero dependance), d'apres la description du
// format par son auteur (specification LZMA d'Igor Pavlov, format .xz de Tukaani). Lecture seule :
// sert a ouvrir les archives .7z et .tar.xz.
//
// Tout est en FLUX, comme l'inflate de zipfmt.c : l'entree arrive par `LzRefill` (un tampon a la
// fois), la sortie part par `LzFlush` (par morceaux), et la memoire tenue se limite au
// dictionnaire (la fenetre que le format reference). Les fonctions rendent LZ_OK ou une erreur.

#include <stddef.h>

typedef int (*LzRefill)(void *ctx, const unsigned char **buf, size_t *len);   // 0 / len 0 = fin
typedef int (*LzFlush)(void *ctx, const unsigned char *p, size_t n);          // 0 = arreter

enum { LZ_OK = 0, LZ_ERR_DATA, LZ_ERR_MEM, LZ_ERR_UNSUPPORTED, LZ_ERR_STOP, LZ_ERR_CHECK };

#define LZ_SIZE_UNKNOWN ((unsigned long long)-1)

// LZMA "classique" (celui des archives .7z) : 5 octets de proprietes (lc/lp/pb, taille du
// dictionnaire). `unpack` = taille de sortie si connue (sinon jusqu'au marqueur de fin).
int lzma_decode(const unsigned char props[5], unsigned long long unpack,
                LzRefill rf, void *rctx, LzFlush fl, void *fctx);
// LZMA2 (.xz, .7z) : un octet de proprietes (taille du dictionnaire). `size_hint` = taille de
// sortie si connue (LZ_SIZE_UNKNOWN sinon) : borne la memoire du dictionnaire, rien de plus.
int lzma2_decode(unsigned char prop, unsigned long long size_hint, LzRefill rf, void *rctx, LzFlush fl, void *fctx);
// Fichier .xz complet : flux concatenes, blocs, filtres (LZMA2, BCJ x86, delta), controles CRC32
// et CRC64 verifies (SHA-256 accepte sans verification).
int xz_decode(LzRefill rf, void *rctx, LzFlush fl, void *fctx);

// Filtre BCJ x86 en DECODAGE, en flux : les executables 7z/xz ont leurs adresses d'appel (E8/E9)
// rendues relatives pour mieux se compresser ; on les remet en absolu. Un etat par flux.
typedef struct { unsigned state, ip; unsigned char hold[8]; unsigned nhold; LzFlush fl; void *fctx; } LzBcj;
void lz_bcj_init(LzBcj *b, unsigned start, LzFlush fl, void *fctx);
int  lz_bcj_flush(void *bcj, const unsigned char *p, size_t n);   // a passer comme LzFlush
int  lz_bcj_end(LzBcj *b);                                        // rend les derniers octets

unsigned long long lz_crc64(unsigned long long crc, const void *p, size_t n);

#endif // LZMA_H
