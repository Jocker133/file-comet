#include "arena.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <assert.h>
#include <stdlib.h>   // malloc & co (xmalloc)
#include <string.h>   // strlen, memcpy (xstrdup)

// Une arena qui ne peut pas grandir arrete le processus -- un appelant ne sait rien faire d'un
// pointeur nul, et continuer serait ecrire dans des pages qui n'existent pas (c'est ainsi que
// meurt une app qui ignore le refus du systeme : sa mise a zero suivante tombe sur la premiere
// page non engagee). Mais elle l'arrete PAR LE RAPPORT DE PLANTAGE, pas par un assert : celui-ci
// finissait en abort(), qui ne passe pas par le filtre d'exceptions -- la fenetre disparaissait
// sans rapport ni ligne au journal.
//
// On appelle le filtre NOUS-MEMES (UnhandledExceptionFilter appelle celui que le processus a
// installe), au lieu de laisser l'exception remonter : levee pendant le dessin, elle traverserait
// le rappel de fenetre, qui l'avale sur x64 -- le processus continuerait, l'allocation en moins.
// Sous un debogueur, le filtre rend la main et l'exception va au debogueur.
__declspec(noreturn) static void arena__fatal(int why, size_t want, const Arena *a) {
    ULONG_PTR p[5] = { (ULONG_PTR)why, (ULONG_PTR)want,
                       (ULONG_PTR)(a ? a->committed : 0), (ULONG_PTR)(a ? a->reserved : 0),
                       (ULONG_PTR)GetLastError() };
    __try {
        RaiseException(ARENA_EXC_CODE, EXCEPTION_NONCONTINUABLE, 5, p);
    } __except (UnhandledExceptionFilter(GetExceptionInformation())) {
    }
    TerminateProcess(GetCurrentProcess(), 3);
}

void mem_fatal(size_t want) { arena__fatal(ARENA_FAIL_HEAP, want, NULL); }

void *xmalloc(size_t n) {
    void *p = malloc(n ? n : 1);
    if (!p) arena__fatal(ARENA_FAIL_HEAP, n, NULL);
    return p;
}

void *xcalloc(size_t count, size_t size) {
    // Le produit peut deborder : calloc le refuse alors (NULL), et le rapport dira count * size
    // tel qu'il a ete demande -- une taille absurde se reconnaitra.
    void *p = calloc(count ? count : 1, size ? size : 1);
    if (!p) arena__fatal(ARENA_FAIL_HEAP, count * size, NULL);
    return p;
}

void *xrealloc(void *p, size_t n) {
    if (n == 0) { free(p); return NULL; }
    void *q = realloc(p, n);
    if (!q) arena__fatal(ARENA_FAIL_HEAP, n, NULL);
    return q;
}

char *xstrdup(const char *s) {
    size_t n = (s ? strlen(s) : 0) + 1;
    char *d = (char *)xmalloc(n);
    if (s) memcpy(d, s, n); else d[0] = 0;
    return d;
}

// Taille d'une page memoire, demandee une seule fois. Quasi toujours 4096 sur x64.
static size_t arena__page_size(void) {
    static size_t page = 0;
    if (page == 0) {
        SYSTEM_INFO si;
        GetSystemInfo(&si);
        page = (size_t)si.dwPageSize;
    }
    return page;
}

// Arrondit x au multiple superieur de `align` (align doit etre une puissance de deux).
static size_t arena__align_up(size_t x, size_t align) {
    return (x + (align - 1)) & ~(align - 1);
}

Arena arena_create(size_t reserve_size) {
    size_t page = arena__page_size();
    reserve_size = arena__align_up(reserve_size, page);

    // MEM_RESERVE : on reclame la plage d'adresses, mais aucune RAM derriere.
    void *base = VirtualAlloc(NULL, reserve_size, MEM_RESERVE, PAGE_READWRITE);
    if (!base) arena__fatal(ARENA_FAIL_RESERVE, reserve_size, NULL);

    Arena a;
    a.base      = (uint8_t *)base;
    a.pos       = 0;
    a.committed = 0;
    a.reserved  = reserve_size;
    return a;
}

void arena_destroy(Arena *a) {
    if (a->base) {
        // MEM_RELEASE libere le commit ET la reservation. La taille doit valoir 0.
        VirtualFree(a->base, 0, MEM_RELEASE);
    }
    a->base = NULL;
    a->pos = a->committed = a->reserved = 0;
}

void *arena_push(Arena *a, size_t size, size_t align) {
    size_t aligned_pos = arena__align_up(a->pos, align);
    size_t new_pos     = aligned_pos + size;

    // `new_pos < aligned_pos` : une taille absurde qui ferait deborder le calcul.
    if (new_pos > a->reserved || new_pos < aligned_pos) arena__fatal(ARENA_FAIL_OVERFLOW, size, a);

    // Faut-il commiter davantage de pages ?
    if (new_pos > a->committed) {
        size_t page          = arena__page_size();
        size_t commit_target = arena__align_up(new_pos, page);
        size_t commit_size   = commit_target - a->committed;

        // MEM_COMMIT : Windows adosse ces pages a de la vraie RAM.
        void *ok = VirtualAlloc(a->base + a->committed, commit_size,
                                MEM_COMMIT, PAGE_READWRITE);
        if (!ok) arena__fatal(ARENA_FAIL_COMMIT, commit_size, a);
        a->committed = commit_target;
    }

    void *ptr = a->base + aligned_pos;
    a->pos = new_pos;
#ifdef ARENA_POISON
    memset(ptr, ARENA_FRESH, size);   // jamais 0 "par chance" (cf. arena.h)
#endif
    return ptr;
}

void arena_reset(Arena *a) {
#ifdef ARENA_POISON
    if (a->base && a->pos) memset(a->base, ARENA_DEAD, a->pos);
#endif
    a->pos = 0;
}

void arena_pop_to(Arena *a, size_t pos) {
    assert(pos <= a->pos);
#ifdef ARENA_POISON
    if (a->base && pos < a->pos) memset(a->base + pos, ARENA_DEAD, a->pos - pos);
#endif
    a->pos = pos;
}
