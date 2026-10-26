#ifndef UTF8_H
#define UTF8_H

#ifdef __cplusplus
extern "C" {
#endif

// Decode le premier codepoint de la chaine UTF-8 pointee par *p, AVANCE *p au-dela
// de la sequence, et renvoie le codepoint. Renvoie 0xFFFD (caractere de
// remplacement) si la sequence est invalide.
unsigned int utf8_decode(const char **p);

// Toutes les fonctions ci-dessous manipulent un texte UTF-8 editable avec un
// curseur exprime en OFFSET D'OCTET dans `buf`. Elles maintiennent le curseur sur
// une frontiere de caractere (jamais au milieu d'une sequence multi-octets).

// Offset de la frontiere de caractere AVANT `pos` (0 si `pos` <= 0).
int utf8_prev(const char *buf, int pos);

// Offset de la frontiere de caractere APRES `pos` (longueur si `pos` >= fin).
int utf8_next(const char *buf, int pos);

// Insere le codepoint `cp` (encode UTF-8) a l'offset `pos`. Renvoie le nouvel
// offset du curseur (apres les octets inseres), ou `pos` inchange si ca deborde
// (`cap` = capacite de `buf`, terminateur compris).
int utf8_insert_cp(char *buf, int cap, int pos, unsigned int cp);

// Supprime le caractere qui SE TERMINE en `pos` (retour arriere). Renvoie le
// nouvel offset du curseur (debut du caractere supprime).
int utf8_delete_before(char *buf, int pos);

// Supprime le caractere qui COMMENCE en `pos` (touche Suppr). Curseur inchange.
void utf8_delete_at(char *buf, int pos);

// Supprime la plage d'octets [lo, hi) (bornes supposees sur des frontieres de
// caractere, ce qui est le cas pour un curseur/une ancre).
void utf8_delete_range(char *buf, int lo, int hi);

// Coupe `s` en DEUX lignes de largeur `maxw` au plus (la largeur d'un morceau [0, n) est donnee
// par `measure`). Renvoie la fin de la 1re ligne (octets) et ecrit dans *next le debut de la 2e
// (apres l'espace de coupure, s'il y en a une). Tout tient : renvoie strlen(s), *next aussi.
// On coupe de preference APRES un tiret ou un souligne, ou SUR une espace ; a defaut -- ou si la
// 1re ligne y deviendrait trop courte -- au dernier caractere qui tient. La 2e ligne n'est pas
// bornee : a l'appelant de la raccourcir.
int utf8_wrap2(const char *s, float maxw, float (*measure)(void *ud, const char *s, int n), void *ud,
               int *next);

#ifdef __cplusplus
}   // extern "C"
#endif

#endif // UTF8_H
