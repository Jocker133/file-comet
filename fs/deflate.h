#ifndef DEFLATE_H
#define DEFLATE_H

// Compresseur DEFLATE (RFC 1951) ecrit maison : le pendant de zip_inflate (fs/zipfmt.h). C'est
// la methode 8 du format zip, celle que tous les outils savent lire.
//
// Recherche des repetitions dans une fenetre de 32 Kio (chaines de hachage, evaluation
// paresseuse comme les compresseurs classiques), puis, bloc par bloc, le moins couteux de trois
// codages : codes de Huffman calcules pour CE bloc, codes fixes du format, ou stockage brut --
// une donnee deja compressee (photo, video) n'enfle donc jamais de plus de quelques octets.
//
// En FLUX : l'entree est tiree par `rd`, la sortie poussee par `wr`. Un fichier de plusieurs Go
// ne passe jamais en memoire (environ 600 Kio de travail, quelle que soit la taille).

#include <stddef.h>

// Lit jusqu'a `cap` octets. 1 = OK (*got = 0 a la fin), 0 = erreur ou abandon demande.
typedef int (*DeflateRead)(void *ctx, void *buf, size_t cap, size_t *got);
// Ecrit `n` octets. 1 = OK, 0 = erreur.
typedef int (*DeflateWrite)(void *ctx, const void *buf, size_t n);

// Niveaux 1 (rapide) a 9 (le plus serre) ; 6 = l'equilibre habituel.
#define DEFLATE_DEFAULT_LEVEL 6

// Compresse tout ce que `rd` fournit. 1 = OK ; 0 = lecture, ecriture ou memoire en echec.
int deflate_stream(int level, DeflateRead rd, void *rctx, DeflateWrite wr, void *wctx);

// Raccourci en memoire : *out = malloc (a liberer), *outn = taille. 1 = OK.
int deflate_mem(const void *src, size_t n, int level, unsigned char **out, size_t *outn);

#endif // DEFLATE_H
