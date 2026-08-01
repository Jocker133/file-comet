#include "netloc.h"
#include "unc.h"
#include <string.h>
#include <stdio.h>

NetLoc g_nl[NETLOC_MAX];
int    g_nl_n;

void netloc_normalize(const char *in, char *out, int cap) {
    if (cap <= 0) return;
    out[0] = 0;
    if (!in) return;

    while (*in == ' ' || *in == '\t') in++;          // espaces de tete
    int n = 0;
    int prev_sep = 0;
    for (; *in && n < cap - 1; in++) {
        char c = (*in == '/') ? '\\' : *in;          // l'utilisateur tape souvent des slashs
        if (c == '\\') {
            // Les DEUX antislashs de tete sont significatifs ; au-dela, un separateur double
            // est une coquille de frappe qu'on absorbe plutot que de la faire echouer.
            if (prev_sep && n > 2) continue;
            prev_sep = 1;
        } else {
            prev_sep = 0;
        }
        out[n++] = c;
    }
    while (n > 0 && (out[n - 1] == ' ' || out[n - 1] == '\t')) n--;   // espaces de fin
    while (n > 2 && out[n - 1] == '\\') n--;                          // antislashs de fin
    out[n] = 0;
}

int netloc_path_valid(const char *path) {
    if (!path || path[0] != '\\' || path[1] != '\\') return 0;
    char server[128]; const char *share = "";
    if (!unc_split(path, server, sizeof(server), &share)) return 0;
    if (!server[2] || !share[0]) return 0;                 // "\\" seul, ou serveur sans partage
    for (const char *p = path; *p; p++)
        if (*p == '*' || *p == '?' || *p == '"' || *p == '<' || *p == '>' || *p == '|') return 0;
    return 1;
}

void netloc_make_label(const char *path, char *out, int cap) {
    if (cap <= 0) return;
    out[0] = 0;
    char server[128]; const char *share = "";
    if (!unc_split(path, server, sizeof(server), &share)) {
        snprintf(out, (size_t)cap, "%s", path ? path : "");
        return;
    }
    const char *srv = server;
    while (*srv == '\\') srv++;                    // "\\nas" -> "nas"
    const char *last = strrchr(share, '\\');       // sous-dossier eventuel : on nomme le dernier
    if (last && last[1]) share = last + 1;
    snprintf(out, (size_t)cap, "%s (%s)", share, srv);
}

int netloc_find(const char *path) {
    if (!path) return -1;
    for (int i = 0; i < g_nl_n; i++)
        if (_stricmp(g_nl[i].path, path) == 0) return i;
    return -1;
}

int netloc_add(const char *path) {
    char norm[1024];
    netloc_normalize(path, norm, sizeof(norm));
    if (!netloc_path_valid(norm)) return 0;
    if (netloc_find(norm) >= 0)   return 0;
    if (g_nl_n >= NETLOC_MAX)     return 0;
    NetLoc *e = &g_nl[g_nl_n++];
    memset(e, 0, sizeof(*e));
    snprintf(e->path, sizeof(e->path), "%s", norm);
    netloc_make_label(e->path, e->label, sizeof(e->label));
    return 1;
}

void netloc_remove(int idx) {
    if (idx < 0 || idx >= g_nl_n) return;
    for (int i = idx; i < g_nl_n - 1; i++) g_nl[i] = g_nl[i + 1];
    g_nl_n--;
}
