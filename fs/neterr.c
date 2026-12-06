#include "neterr.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string.h>

// Les codes sont ecrits en chiffres, leur nom en commentaire : plusieurs (1272, 384) manquent aux
// en-tetes des SDK plus anciens, et la table se lit mieux d'un seul tenant.
NetErr neterr_kind(unsigned long err) {
    switch (err) {
        case 0:            return NETERR_NONE;
        case 1272:         return NETERR_GUEST;     // ERROR_SMB_GUEST_LOGON_BLOCKED
        case 0x80090006UL:                          // NTE_BAD_SIGNATURE : "Signature non valide"
        case 0xC000A000UL: return NETERR_SIGNING;   // STATUS_INVALID_SIGNATURE, s'il arrive brut
        case 384:                                   // partage qui exige SMB1, protocole desactive
        case 3023:         return NETERR_SMB1;      // fonction qui exige SMB1
        case 5:            return NETERR_DENIED;    // ERROR_ACCESS_DENIED
        case 86:                                    // ERROR_INVALID_PASSWORD
        case 1244:                                  // ERROR_NOT_AUTHENTICATED
        case 1326:                                  // ERROR_LOGON_FAILURE
        case 1327:                                  // ERROR_ACCOUNT_RESTRICTION
        case 1330:                                  // ERROR_PASSWORD_EXPIRED
        case 1331:                                  // ERROR_ACCOUNT_DISABLED
        case 1909:         return NETERR_LOGIN;     // ERROR_ACCOUNT_LOCKED_OUT
        case 1219:         return NETERR_CONFLICT;  // ERROR_SESSION_CREDENTIAL_CONFLICT
        case 51:                                    // ERROR_REM_NOT_LIST
        case 53:                                    // ERROR_BAD_NETPATH
        case 121:                                   // ERROR_SEM_TIMEOUT
        case 1203:                                  // ERROR_NO_NET_OR_BAD_PATH
        case 1222:                                  // ERROR_NO_NETWORK
        case 1231:                                  // ERROR_NETWORK_UNREACHABLE
        case 1232:         return NETERR_NOHOST;    // ERROR_HOST_UNREACHABLE
        case 67:           return NETERR_NOSHARE;   // ERROR_BAD_NET_NAME
        case 59:                                    // ERROR_UNEXP_NET_ERR
        case 64:                                    // ERROR_NETNAME_DELETED
        case 240:          return NETERR_DROPPED;   // ERROR_VC_DISCONNECTED
        default:           return NETERR_OTHER;
    }
}

int neterr_system_text(unsigned long err, char *out, int cap) {
    if (!out || cap <= 0) return 0;
    out[0] = 0;
    wchar_t w[512];
    DWORD n = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL,
                             (DWORD)err, 0, w, 512, NULL);
    if (n == 0) return 0;
    // Fin de ligne et point final retires : le texte se place apres un "Erreur Windows N :".
    while (n > 0 && (w[n - 1] == L'\r' || w[n - 1] == L'\n' || w[n - 1] == L' ' || w[n - 1] == L'.')) n--;
    w[n] = 0;
    // Les retours a la ligne INTERNES (le texte SMB1 en a) deviennent des espaces : c'est
    // l'affichage qui coupe, a la largeur dont il dispose.
    for (DWORD i = 0; i < n; i++) if (w[i] == L'\r' || w[i] == L'\n') w[i] = L' ';
    return WideCharToMultiByte(CP_UTF8, 0, w, -1, out, cap, NULL, NULL) > 0;
}
