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
