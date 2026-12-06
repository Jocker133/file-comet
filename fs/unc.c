#include "unc.h"
#include <string.h>
#include <stdio.h>

int unc_split(const char *unc, char *server, int server_cap, const char **share) {
    if (server_cap > 0) server[0] = 0;
    *share = "";
    if (!unc || unc[0] != '\\' || unc[1] != '\\') return 0;
    const char *sl = strchr(unc + 2, '\\');
    if (!sl || !sl[1]) return 0;                   // serveur seul, ou antislash final sans nom
    int n = (int)(sl - unc);                       // garde les deux antislashs de tete
    if (n > server_cap - 1) n = server_cap - 1;
    memcpy(server, unc, (size_t)n); server[n] = 0; // "\\serveur"
    *share = sl + 1;                               // "partage" (ou "partage\sous\dossier")
    return 1;
}

int unc_is_root(const char *path) {
    if (unc_is_server(path)) return 1;
    char srv[260]; const char *share;
    if (!unc_split(path, srv, (int)sizeof(srv), &share)) return 0;
    if ((srv[2] == '?' || srv[2] == '.') && srv[3] == 0) return 0;   // "\\?\..." : pas un serveur
    const char *bs = strchr(share, '\\');
    return !bs || !bs[1];                          // "partage" ou "partage\"
}

int unc_connect_target(const char *path, char *target, int tcap, char *host, int hcap) {
    if (tcap > 0) target[0] = 0;
    if (hcap > 0) host[0] = 0;
    if (!path || path[0] != '\\' || path[1] != '\\' || tcap <= 0 || hcap <= 0) return 0;
    const char *name = path + 2;
    if (!name[0] || name[0] == '\\') return 0;
    if ((name[0] == '?' || name[0] == '.') && (name[1] == '\\' || name[1] == 0)) return 0;
    const char *sl = strchr(name, '\\');
    int hn = sl ? (int)(sl - name) : (int)strlen(name);
    if (hn >= hcap) return 0;
    memcpy(host, name, (size_t)hn); host[hn] = 0;
    // Le partage : du premier antislash au suivant (ou a la fin).
    const char *sh = (sl && sl[1]) ? sl + 1 : NULL;
    int sn = 0;
    if (sh) { const char *e = strchr(sh, '\\'); sn = e ? (int)(e - sh) : (int)strlen(sh); }
    int n = sn ? snprintf(target, (size_t)tcap, "\\\\%s\\%.*s", host, sn, sh)
               : snprintf(target, (size_t)tcap, "\\\\%s\\IPC$", host);
    if (n < 0 || n >= tcap) { target[0] = 0; host[0] = 0; return 0; }
    return 1;
}

int unc_is_server(const char *path) {
    if (!path || path[0] != '\\' || path[1] != '\\') return 0;
    const char *name = path + 2;
    if (!name[0] || name[0] == '\\') return 0;                          // "\\" ou "\\\x"
    if ((name[0] == '?' || name[0] == '.') && name[1] == '\\') return 0;  // "\\?\" ou "\\.\"
    const char *sl = strchr(name, '\\');
    return !sl || !sl[1];                          // rien apres le nom, ou un antislash final
}
