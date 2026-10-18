// app/quicklook.c -- pont vers QuickLook (voir quicklook.h).
//
// Protocole (lu dans les sources de QuickLook, PipeServerManager.cs) : un tube nomme
// "\\.\pipe\QuickLook.App.Pipe.<SID de l'utilisateur>", UNE ligne UTF-8 par connexion :
// "<message>|<chemin>". Messages utilises :
//   Toggle : ouvre l'apercu du chemin, ou le ferme s'il le montre deja ;
//   Switch : passe l'apercu OUVERT a un autre chemin (sans effet s'il est ferme).
// Les versions recentes acceptent un troisieme champ (options) ; on ne l'envoie pas : les
// anciennes coupaient la ligne en DEUX morceaux seulement, et un "|" de trop finissait colle au
// chemin.
//
// Les envois partent d'un thread a soi. Le serveur recree son instance de tube entre deux
// messages : une connexion qui tombe dans cet intervalle doit attendre (WaitNamedPipe), et le
// thread UI n'attend personne. Le thread ne nait qu'a la premiere demande -- qui n'utilise pas
// QuickLook ne paie rien.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <sddl.h>      // ConvertSidToStringSidW
#include <stdio.h>
#include <string.h>
#include "quicklook.h"
#include "app.h"       // g_hwnd (reveil de l'UI pour le message "pas lance")

#pragma comment(lib, "advapi32.lib")

enum { QL_TOGGLE, QL_SWITCH };
static const char *const QL_MSG[] = {
    "QuickLook.App.PipeMessages.Toggle",
    "QuickLook.App.PipeMessages.Switch",
};

#define QL_QMAX 8
typedef struct { int kind; char path[1024]; } QlReq;

static QlReq            g_q[QL_QMAX];
static int              g_qn = 0, g_qr = 0;
static CRITICAL_SECTION g_cs;
static HANDLE           g_ev = NULL;           // auto-reset : "il y a a envoyer"
static int              g_started = 0;         // 0 jamais tente, 1 pret, -1 impossible
static wchar_t          g_pipe[160];
static volatile LONG    g_missing = 0;

// Etat cote UI.
static int  g_following = 0;
static char g_last[1024] = "";

// Le SID n'est pas un detail : le tube est PAR UTILISATEUR, chaque session a le sien.
static int ql_pipe_name(void) {
    HANDLE tok;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return 0;
    DWORD64 buf[64];                            // aligne pour TOKEN_USER
    DWORD n = 0;
    int ok = 0;
    if (GetTokenInformation(tok, TokenUser, buf, sizeof(buf), &n)) {
        wchar_t *sid = NULL;
        if (ConvertSidToStringSidW(((TOKEN_USER *)(void *)buf)->User.Sid, &sid)) {
            _snwprintf_s(g_pipe, 160, _TRUNCATE, L"\\\\.\\pipe\\QuickLook.App.Pipe.%s", sid);
            LocalFree(sid);
            ok = 1;
        }
    }
    CloseHandle(tok);
    return ok;
}

// Une connexion, une ligne. 1 envoye, 0 personne n'ecoute (QuickLook pas lance), -1 echec.
static int ql_send(int kind, const char *path) {
    HANDLE h = INVALID_HANDLE_VALUE;
    for (int tries = 0; tries < 3 && h == INVALID_HANDLE_VALUE; tries++) {
        h = CreateFileW(g_pipe, GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (h != INVALID_HANDLE_VALUE) break;
        DWORD e = GetLastError();
        if (e == ERROR_FILE_NOT_FOUND) return 0;
        if (e != ERROR_PIPE_BUSY || !WaitNamedPipeW(g_pipe, 500)) return -1;
    }
    if (h == INVALID_HANDLE_VALUE) return -1;
    char line[1200];
    int n = snprintf(line, sizeof(line), "%s|%s\r\n", QL_MSG[kind], path);
    DWORD w = 0;
    int ok = n > 0 && n < (int)sizeof(line) && WriteFile(h, line, (DWORD)n, &w, NULL) && w == (DWORD)n;
    if (ok) FlushFileBuffers(h);                // attend que le serveur ait LU avant de fermer
    CloseHandle(h);
    return ok ? 1 : -1;
}

static DWORD WINAPI ql_thread(void *arg) {
    (void)arg;
    for (;;) {
        WaitForSingleObject(g_ev, INFINITE);
        for (;;) {
            QlReq r = { 0 };
            int got = 0;
            EnterCriticalSection(&g_cs);
            if (g_qn > 0) { r = g_q[g_qr]; g_qr = (g_qr + 1) % QL_QMAX; g_qn--; got = 1; }
            LeaveCriticalSection(&g_cs);
            if (!got) break;
            // Seule une demande EXPLICITE (Toggle) merite un message : un Switch sans
            // destinataire suit simplement un apercu que l'utilisateur a deja ferme.
            if (ql_send(r.kind, r.path) == 0 && r.kind == QL_TOGGLE) {
                InterlockedExchange(&g_missing, 1);
                if (g_hwnd) PostMessageW(g_hwnd, WM_APP, 0, 0);
            }
        }
    }
}

static int ql_start(void) {
    if (g_started) return g_started > 0;
    g_started = -1;
    if (!ql_pipe_name()) return 0;
    InitializeCriticalSection(&g_cs);
    g_ev = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!g_ev) return 0;
    HANDLE t = CreateThread(NULL, 0, ql_thread, NULL, 0, NULL);
    if (!t) { CloseHandle(g_ev); g_ev = NULL; return 0; }
    CloseHandle(t);
    g_started = 1;
    return 1;
}

static void ql_post(int kind, const char *path) {
    if (!ql_start()) return;
    EnterCriticalSection(&g_cs);
    // Un Switch derriere un Switch encore en attente le remplace : une fleche maintenue
    // traverse vingt lignes, seule la derniere interesse l'apercu.
    int last = (g_qr + g_qn - 1 + QL_QMAX) % QL_QMAX;
    if (g_qn > 0 && kind == QL_SWITCH && g_q[last].kind == QL_SWITCH) {
        snprintf(g_q[last].path, sizeof(g_q[last].path), "%s", path);
    } else if (g_qn < QL_QMAX) {
        int w = (g_qr + g_qn) % QL_QMAX;
        g_q[w].kind = kind;
        snprintf(g_q[w].path, sizeof(g_q[w].path), "%s", path);
        g_qn++;
    }
    LeaveCriticalSection(&g_cs);
    SetEvent(g_ev);
}

void quicklook_toggle(const char *path) {
    if (!path || !path[0]) return;
    ql_post(QL_TOGGLE, path);
    g_following = 1;
    snprintf(g_last, sizeof(g_last), "%s", path);
}

int quicklook_following(void) { return g_following; }

void quicklook_follow(const char *path) {
    if (!g_following || !path || !path[0] || strcmp(path, g_last) == 0) return;
    snprintf(g_last, sizeof(g_last), "%s", path);
    ql_post(QL_SWITCH, path);
}

int quicklook_take_missing(void) {
    if (!InterlockedExchange(&g_missing, 0)) return 0;
    g_following = 0;                            // personne a suivre
    return 1;
}
