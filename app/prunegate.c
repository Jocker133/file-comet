// app/prunegate.c -- une marque ne part qu'apres deux scans qui ne la voient pas. Voir prunegate.h.

#include <stdlib.h>
#include <string.h>
#include "prunegate.h"

#ifndef _WIN32
#define _stricmp strcasecmp
#endif

// Retient `names` comme "dernier scan de dir". 1 si ok, 0 si la memoire manque (la porte est
// alors VIDEE : mieux vaut ne rien elaguer au prochain scan que d'elaguer sur une liste fausse).
static int remember(PruneGate *g, const char *dir, const char *const *names, int n) {
    size_t total = 0;
    for (int i = 0; i < n; i++) total += strlen(names[i]) + 1;
    char *blob = (char *)malloc(total > 0 ? total : 1);
    int  *off  = (int *)malloc(sizeof(int) * (size_t)(n > 0 ? n : 1));
    if (!blob || !off) { free(blob); free(off); prunegate_free(g); return 0; }
    size_t pos = 0;
    for (int i = 0; i < n; i++) {
        size_t len = strlen(names[i]) + 1;
        memcpy(blob + pos, names[i], len);
        off[i] = (int)pos;
        pos += len;
    }
    free(g->blob); free(g->off);
    g->blob = blob; g->off = off; g->n = n;
    size_t dl = strlen(dir); if (dl >= sizeof(g->dir)) dl = sizeof(g->dir) - 1;
    memcpy(g->dir, dir, dl); g->dir[dl] = 0;
    return 1;
}

int prunegate_step(PruneGate *g, const char *dir, const char *const *names, int n,
                   const char ***out) {
    if (out) *out = NULL;
    if (!g || !dir || !dir[0] || n < 0) return -1;
    int same = g->dir[0] && _stricmp(g->dir, dir) == 0;
    if (!same) {
        // Premier scan de ce dossier : on retient, on n'elague pas.
        remember(g, dir, names, n);
        return -1;
    }
    // Meme dossier : l'union des deux scans. Les noms retenus vivent dans g->blob, qui va etre
    // remplace par `remember` : on les recopie d'abord dans un blob PROPRE a la sortie, place
    // apres le tableau de pointeurs pour qu'un seul free() libere tout.
    size_t prev_bytes = 0;
    for (int i = 0; i < g->n; i++) prev_bytes += strlen(g->blob + g->off[i]) + 1;
    size_t ptr_bytes = sizeof(char *) * (size_t)(n + g->n > 0 ? n + g->n : 1);
    char *mem = (char *)malloc(ptr_bytes + prev_bytes + 1);
    if (!mem) { prunegate_free(g); return -1; }
    const char **arr = (const char **)mem;
    char *strs = mem + ptr_bytes;
    int k = 0;
    for (int i = 0; i < n; i++) arr[k++] = names[i];
    size_t pos = 0;
    for (int i = 0; i < g->n; i++) {
        const char *s = g->blob + g->off[i];
        size_t len = strlen(s) + 1;
        memcpy(strs + pos, s, len);
        arr[k++] = strs + pos;
        pos += len;
    }
    if (!remember(g, dir, names, n)) { free(mem); return -1; }
    if (out) *out = arr; else free(mem);
    return k;
}

void prunegate_free(PruneGate *g) {
    if (!g) return;
    free(g->blob); free(g->off);
    g->blob = NULL; g->off = NULL; g->n = 0; g->dir[0] = 0;
}
