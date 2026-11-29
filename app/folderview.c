#include "folderview.h"
#include <string.h>
#include <stdio.h>

FolderView g_fv[FOLDERVIEW_MAX];
int        g_fv_n = 0;

// Comparaison de chemins : casse ignoree (Windows), et un antislash final ne doit pas faire
// deux dossiers differents -- "C:\a" et "C:\a\" sont le meme.
static int path_eq(const char *a, const char *b) {
    size_t la = strlen(a), lb = strlen(b);
    while (la > 3 && (a[la - 1] == '\\' || a[la - 1] == '/')) la--;
    while (lb > 3 && (b[lb - 1] == '\\' || b[lb - 1] == '/')) lb--;
    if (la != lb) return 0;
    return _strnicmp(a, b, la) == 0;
}

FolderView g_fv_default;
int        g_fv_default_on = 0;

int folderview_find(const char *path) {
    if (!path || !path[0]) return -1;
    for (int i = 0; i < g_fv_n; i++) if (path_eq(g_fv[i].path, path)) return i;
    return -1;
}

void folderview_set(const char *path, const FolderView *v) {
    if (!path || !path[0] || !v) return;
    int i = folderview_find(path);
    if (i < 0) {
        // Table pleine : on oublie le dossier le MOINS RECEMMENT visite (folderview_touch tient
        // l'ordre), en epargnant les regles "ce dossier et ses sous-dossiers" : elles ont ete
        // posees expres, la ou une memoire ordinaire se refait d'un geste.
        if (g_fv_n >= FOLDERVIEW_MAX) {
            int k = 0;
            while (k < g_fv_n && g_fv[k].scope == FV_SCOPE_TREE) k++;
            if (k >= g_fv_n) k = 0;   // que des regles : la plus ancienne part quand meme
            memmove(&g_fv[k], &g_fv[k + 1], (size_t)(g_fv_n - 1 - k) * sizeof(FolderView));
            g_fv_n--;
        }
        i = g_fv_n++;
    }
    g_fv[i] = *v;
    snprintf(g_fv[i].path, sizeof(g_fv[i].path), "%s", path);
}

void folderview_clear(const char *path) {
    int i = folderview_find(path);
    if (i < 0) return;
    if (i < g_fv_n - 1) memmove(&g_fv[i], &g_fv[i + 1], (size_t)(g_fv_n - 1 - i) * sizeof(FolderView));
    g_fv_n--;
}

int folderview_effective(const char *path) {
    int exact = folderview_find(path);
    if (exact >= 0) return exact;
    if (!path || !path[0]) return -1;

    size_t pl = strlen(path);
    int    best = -1;
    size_t bestlen = 0;
    for (int i = 0; i < g_fv_n; i++) {
        if (g_fv[i].scope != FV_SCOPE_TREE) continue;   // "ce dossier seul" ne descend pas
        size_t l = strlen(g_fv[i].path);
        if (l == 0 || l >= pl) continue;
        if (_strnicmp(path, g_fv[i].path, l) != 0) continue;
        // Frontiere de SEGMENT : sans elle, un reglage pose sur "C:\Photo" s'appliquerait a
        // "C:\Photographie", qui n'est pourtant pas dedans.
        if (path[l] != '\\' && path[l] != '/' && g_fv[i].path[l - 1] != '\\') continue;
        // Le plus PROCHE et non le premier venu : un reglage general sur C:\ ne doit pas
        // rendre inatteignable un reglage plus precis pose plus bas.
        if (l > bestlen) { best = i; bestlen = l; }
    }
    return best;
}

void folderview_touch(const char *path) {
    int i = folderview_find(path);
    if (i < 0 || i == g_fv_n - 1) return;
    FolderView v = g_fv[i];
    memmove(&g_fv[i], &g_fv[i + 1], (size_t)(g_fv_n - 1 - i) * sizeof(FolderView));
    g_fv[g_fv_n - 1] = v;
}
