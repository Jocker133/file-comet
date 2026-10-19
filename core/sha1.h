#ifndef SHA1_H
#define SHA1_H

// SHA-1 (FIPS 180-1), ecrit maison : c'est l'empreinte qui nomme chaque objet d'un depot Git.
// Windows en fournit une (BCrypt), mais celle-ci tient en cent lignes, se teste contre les
// vecteurs du standard et suivra le portage Linux sans changer d'API.
//
// Usage incremental : sha1_init, autant de sha1_update que voulu, puis sha1_final.

#include <stddef.h>

typedef struct {
    unsigned int       h[5];
    unsigned long long len;        // octets deja absorbes
    unsigned char      buf[64];    // bloc en cours de remplissage
    unsigned int       nbuf;
} Sha1;

void sha1_init(Sha1 *s);
void sha1_update(Sha1 *s, const void *data, size_t n);
void sha1_final(Sha1 *s, unsigned char out[20]);

// Raccourci : empreinte d'un bloc entier.
void sha1(const void *data, size_t n, unsigned char out[20]);

#endif // SHA1_H
