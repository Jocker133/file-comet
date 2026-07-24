// Demo autonome de l'arena (brique 1). Conserve pour reference.
// Pour la compiler : cl /nologo /W4 /std:c11 /Zi /Fe:build\arena_demo.exe arena_demo.c arena.c
#include "arena.h"
#include <stdio.h>
#include <stdint.h>

typedef struct FileEntry {
    char     name[260];
    uint64_t size;
    uint32_t attributes;
} FileEntry;

static void print_state(const char *label, Arena *a) {
    printf("%-26s pos=%-8zu committed=%-8zu reserved=%zu\n",
           label, a->pos, a->committed, a->reserved);
}

int main(void) {
    Arena a = arena_create(1 * 1024 * 1024);
    print_state("apres create:", &a);

    FileEntry *first = arena_push_struct(&a, FileEntry);
    first->size = 42;
    print_state("apres 1 FileEntry:", &a);

    FileEntry *many = arena_push_array(&a, FileEntry, 1000);
    print_state("apres 1000 FileEntry:", &a);
    (void)many;

    uint8_t  *byte    = (uint8_t  *)arena_push(&a, 1, 1);
    uint64_t *aligned = (uint64_t *)arena_push(&a, sizeof(uint64_t), _Alignof(uint64_t));
    printf("\nbyte   @ %p\n", (void *)byte);
    printf("u64    @ %p   (adresse %% 8 == %llu)\n",
           (void *)aligned, (unsigned long long)((uintptr_t)aligned % 8));

    size_t before = a.pos;
    arena_reset(&a);
    printf("\nreset: pos %zu -> %zu   (committed reste %zu pour reutilisation rapide)\n",
           before, a.pos, a.committed);

    FileEntry *reused = arena_push_struct(&a, FileEntry);
    printf("reused @ %p  == first @ %p ?  %s\n",
           (void *)reused, (void *)first,
           (reused == first) ? "OUI (meme adresse reutilisee)" : "non");

    arena_destroy(&a);
    return 0;
}
