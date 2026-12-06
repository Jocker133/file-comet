#include "netconn.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winnetwk.h>
#include <wincred.h>
#include <string.h>

#pragma comment(lib, "mpr.lib")        // WNetAddConnection2W
#pragma comment(lib, "advapi32.lib")   // CredWriteW

// Etat partage avec le fil : 0 = libre, 1 = en cours, 2 = resultat a prendre. Les tampons ne sont
// ecrits que par l'interface a l'etat 0 et lus par le fil a l'etat 1 : pas de verrou.
static volatile LONG s_state = 0;
static unsigned long s_err   = 0;
static wchar_t s_target[600], s_host[300], s_user[300], s_pass[300];
static int     s_remember = 0;
static HWND    s_wake = NULL;

static DWORD WINAPI netconn_thread(LPVOID unused) {
    (void)unused;
    NETRESOURCEW nr;
    memset(&nr, 0, sizeof(nr));
    nr.dwType       = RESOURCETYPE_ANY;   // IPC$ n'est pas un disque
    nr.lpRemoteName = s_target;
    // CONNECT_TEMPORARY : la connexion ne revient pas a la prochaine ouverture de session --
    // c'est l'identifiant RETENU (plus bas) qui reconnecte, sans lettre de lecteur fantome.
    DWORD r = WNetAddConnection2W(&nr, s_pass, s_user[0] ? s_user : NULL, CONNECT_TEMPORARY);
    if (r == ERROR_EXTENDED_ERROR) {
        DWORD ext = 0; wchar_t d[256], p[64];
        if (WNetGetLastErrorW(&ext, d, 256, p, 64) == NO_ERROR && ext) r = ext;
    }
    if (r == NO_ERROR && s_remember) {
        // Meme rangement que la case « Retenir » de Windows : identifiant de DOMAINE sous le nom
        // du serveur, conserve d'une session a l'autre.
        CREDENTIALW c;
        memset(&c, 0, sizeof(c));
        c.Type               = CRED_TYPE_DOMAIN_PASSWORD;
        c.TargetName         = s_host;
        c.UserName           = s_user;
        c.CredentialBlob     = (LPBYTE)s_pass;
        c.CredentialBlobSize = (DWORD)(wcslen(s_pass) * sizeof(wchar_t));
        c.Persist            = CRED_PERSIST_ENTERPRISE;
        CredWriteW(&c, 0);   // un echec ici ne defait pas la connexion : elle tient pour la session
    }
    SecureZeroMemory(s_pass, sizeof(s_pass));
    s_err = r;
    InterlockedExchange(&s_state, 2);
    if (s_wake) PostMessageW(s_wake, WM_APP, 0, 0);
    return 0;
}

static int to_w(const char *s, wchar_t *out, int cap) {
    out[0] = 0;
    if (!s || !s[0]) return 1;
    return MultiByteToWideChar(CP_UTF8, 0, s, -1, out, cap) > 0;
}

int netconn_start(const char *target, const char *host, const char *user, const char *pass,
                  int remember, void *wake) {
    if (s_state != 0) return 0;
    if (!to_w(target, s_target, 600) || !to_w(host, s_host, 300) || !to_w(user, s_user, 300) ||
        !to_w(pass, s_pass, 300)) {
        SecureZeroMemory(s_pass, sizeof(s_pass));
        s_err = ERROR_INVALID_PARAMETER;
        InterlockedExchange(&s_state, 2);
        return 1;
    }
    s_remember = remember;
    s_wake     = (HWND)wake;
    InterlockedExchange(&s_state, 1);
    HANDLE th = CreateThread(NULL, 0, netconn_thread, NULL, 0, NULL);
    if (!th) {
        SecureZeroMemory(s_pass, sizeof(s_pass));
        s_err = GetLastError();
        InterlockedExchange(&s_state, 2);
        return 1;
    }
    CloseHandle(th);
    return 1;
}

int netconn_busy(void) { return s_state == 1; }

int netconn_take(unsigned long *err) {
    if (s_state != 2) return 0;
    if (err) *err = s_err;
    InterlockedExchange(&s_state, 0);
    return 1;
}
