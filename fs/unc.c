#include "unc.h"
#include <string.h>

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

int unc_is_server(const char *path) {
    if (!path || path[0] != '\\' || path[1] != '\\') return 0;
    const char *name = path + 2;
    if (!name[0] || name[0] == '\\') return 0;                          // "\\" ou "\\\x"
    if ((name[0] == '?' || name[0] == '.') && name[1] == '\\') return 0;  // "\\?\" ou "\\.\"
    const char *sl = strchr(name, '\\');
    return !sl || !sl[1];                          // rien apres le nom, ou un antislash final
}
