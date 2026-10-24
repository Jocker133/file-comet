#ifndef ARENA_H
#define ARENA_H

#include <stddef.h>   // size_t
#include <stdint.h>   // uint8_t

#ifdef __cplusplus
extern "C" {
#endif

// Code d'exception leve quand une arena ne peut pas grandir : espace d'adressage refuse a la
// creation, reserve depassee, ou pages refusees par le systeme (memoire engagee epuisee).
// Parametres : [0] = ARENA_FAIL_*, [1] = octets demandes, [2] = octets deja engages,
// [3] = octets reserves, [4] = GetLastError(). Le gestionnaire de plantage le reconnait.
#define ARENA_EXC_CODE       0xE0FC0A01u
#define ARENA_FAIL_RESERVE   1   // VirtualAlloc(MEM_RESERVE) refuse
#define ARENA_FAIL_OVERFLOW  2   // la reserve de l'arena est trop petite
#define ARENA_FAIL_COMMIT    3   // le systeme refuse d'engager les pages
#define ARENA_FAIL_HEAP      4   // une allocation sur le TAS (malloc...) refusee, cf. xmalloc

// Une arena est un bloc d'adresses virtuelles reservees d'un coup.
// Allouer = avancer un curseur. Liberer = ramener le curseur en arriere.
// Il n'y a pas de free() par allocation : on reset tout en bloc.
typedef struct Arena {
    uint8_t *base;        // debut de la plage d'adresses reservee
    size_t   pos;         // curseur : octets utilises depuis base
    size_t   committed;   // octets reellement adosses a de la RAM (multiple de page)
    size_t   reserved;    // octets reserves au total (virtuel, sans RAM tant que non commit)
} Arena;

// Reserve `reserve_size` octets d'espace d'adressage. AUCUNE RAM consommee ici.
Arena arena_create(size_t reserve_size);

// Rend toute la reservation au systeme.
void arena_destroy(Arena *a);

// Alloue `size` octets alignes sur `align` (doit etre une puissance de deux).
// Commit des pages a la demande. Retourne un pointeur dans l'arena, JAMAIS NULL : si la
// memoire manque, le processus s'arrete par le rapport de plantage (ARENA_EXC_CODE).
void *arena_push(Arena *a, size_t size, size_t align);

// --- Allocations sur le tas qui ne rendent JAMAIS NULL ----------------------------------------
// Un malloc refuse rend NULL ; ecrire dedans, c'est un acces illegal a l'adresse 0, ailleurs
// que la ou la memoire a manque -- un rapport qui designe la mauvaise ligne, quand il y en a
// un. Ces variantes arretent le processus PAR LE RAPPORT DE PLANTAGE, comme une arena qui ne
// peut plus grandir (ARENA_EXC_CODE, motif ARENA_FAIL_HEAP), avec la taille demandee.
//
// A reserver aux blocs dont le code ne sait pas se passer. La ou un echec a un sens -- un
// apercu trop gros, un fichier a lire en entier --, garder malloc et renoncer localement : une
// application qui s'arrete parce qu'un apercu n'a pas pu se faire serait pire que le mal.
void *xmalloc(size_t n);
void *xcalloc(size_t count, size_t size);
void *xrealloc(void *p, size_t n);   // n == 0 : libere et rend NULL, comme realloc
char *xstrdup(const char *s);
// Signale un manque de memoire hors arena (allocateur tiers, structure qui n'a pas d'autre
// issue). Ne revient pas.
#ifdef _MSC_VER
__declspec(noreturn)
#endif
void mem_fatal(size_t want);

// Ramene le curseur a 0. La RAM reste commitee (reutilisation rapide).
// Toutes les allocations precedentes deviennent invalides en O(1).
void arena_reset(Arena *a);

// EMPOISONNEMENT (compilations de TEST seulement : -DARENA_POISON, cf. test.bat). Une arena ne
// remet rien a zero : un champ oublie vaut "souvent" 0 (pages neuves du systeme), une donnee
// lue apres le reset est "souvent" encore la. Ces bugs passent les tests et sortent un jour
// sur une machine ou la memoire a deja servi. Avec ARENA_POISON, chaque bloc rendu par
// arena_push est rempli d'ARENA_FRESH, et ce que reset / pop_to liberent, d'ARENA_DEAD : les
// motifs du tas de debogage de Visual Studio, reconnaissables d'un coup d'oeil. Aucun cout
// dans la version livree.
#define ARENA_FRESH 0xCD
#define ARENA_DEAD  0xDD

// Ramene le curseur a une position sauvegardee (allocations temporaires a portee).
void arena_pop_to(Arena *a, size_t pos);

// Raccourcis typiques. __alignof (MSVC) marche en C ET en C++ (contrairement a _Alignof,
// C11 only, qui ne passe pas quand font.cpp est compile en C++).
#define arena_push_struct(a, T)        ((T *)arena_push((a), sizeof(T), __alignof(T)))
#define arena_push_array(a, T, count)  ((T *)arena_push((a), sizeof(T) * (size_t)(count), __alignof(T)))

#ifdef __cplusplus
}   // extern "C"
#endif

#endif // ARENA_H
