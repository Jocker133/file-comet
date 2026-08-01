#include "shares.h"
#include "pool.h"
#include "app.h"      // g_hwnd (reveil de la boucle UI quand un resultat arrive)

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <lm.h>       // NetShareEnum, SHARE_INFO_1, NetApiBufferFree
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#pragma comment(lib, "netapi32.lib")

#define SERVER_MAX 32

// --- Etat partage entre les jobs et le thread UI ---
static CRITICAL_SECTION g_lock;

static char     g_servers[SERVER_MAX][128];   // serveurs deja mis en file (dedoublonnage)
static int      g_server_n;
static volatile LONG g_inflight;

// File de sortie : les jobs y deposent, le thread UI la vide dans g_shares.
static NetShare g_queue[SHARE_MAX];
static int      g_queue_n;

// Liste stable, lue par l'interface. Ecrite UNIQUEMENT depuis le thread UI.
static NetShare g_shares[SHARE_MAX];
static int      g_share_n;

void shares_init(void)     { InitializeCriticalSection(&g_lock); }
void shares_shutdown(void) { DeleteCriticalSection(&g_lock); }

int shares_pending(void) { return (int)InterlockedCompareExchange(&g_inflight, 0, 0); }

const NetShare *shares_list(int *count) { *count = g_share_n; return g_shares; }

// Espace libre / total derriere un chemin UNC. Appel potentiellement LONG (aller-retour
// reseau) : il vit donc dans le job, jamais sur le thread UI.
static void share_space(const wchar_t *wunc, unsigned long long *freeb, unsigned long long *totb) {
    ULARGE_INTEGER avail, total, freeTotal;
    *freeb = *totb = 0;
    if (GetDiskFreeSpaceExW(wunc, &avail, &total, &freeTotal)) {
        *totb  = total.QuadPart;
        *freeb = freeTotal.QuadPart;
    }
}

static void CALLBACK share_work(PTP_CALLBACK_INSTANCE inst, void *ctx, PTP_WORK work) {
    (void)inst;
    char *server = (char *)ctx;   // "\\serveur", alloue par shares_scan_server

    wchar_t wserver[128];
    if (MultiByteToWideChar(CP_UTF8, 0, server, -1, wserver, 128) != 0) {
        // L'enumeration se fait par LOTS : le serveur peut en avoir plus que ce qu'un appel
        // rend, et signale alors qu'il en reste. On boucle jusqu'a epuisement, en gardant le
        // curseur de reprise entre deux tours -- sans lui on redemanderait le meme lot
        // indefiniment.
        DWORD resume = 0;
        unsigned seen = 0, kept = 0;
        for (;;) {
            SHARE_INFO_1 *buf = NULL;
            DWORD read = 0, total = 0;
            NET_API_STATUS st = NetShareEnum(wserver, 1, (LPBYTE *)&buf,
                                             MAX_PREFERRED_LENGTH, &read, &total, &resume);
            if (st != NERR_Success && st != ERROR_MORE_DATA) {   // hors ligne, refuse...
                LOG("partages %s : echec de l'enumeration (code %lu)", server, (unsigned long)st);
                break;
            }

            for (DWORD i = 0; i < read && !pool_aborting(); i++) {
                seen++;
                // Un serveur qui ne rend QUE des partages ecartes est indiscernable d'un
                // serveur muet si on ne compte pas les deux : d'ou le brut ET le retenu.
                if (!share_is_folder(buf[i].shi1_type)) continue;
                kept++;

                NetShare s;
                memset(&s, 0, sizeof(s));
                snprintf(s.server, sizeof(s.server), "%s", server);
                WideCharToMultiByte(CP_UTF8, 0, buf[i].shi1_netname, -1,
                                    s.name, sizeof(s.name), NULL, NULL);
                if (buf[i].shi1_remark)
                    WideCharToMultiByte(CP_UTF8, 0, buf[i].shi1_remark, -1,
                                        s.remark, sizeof(s.remark), NULL, NULL);
                snprintf(s.unc, sizeof(s.unc), "%s\\%s", server, s.name);

                wchar_t wunc[1024];
                // GetDiskFreeSpaceExW veut un antislash final sur une racine de partage.
                if (MultiByteToWideChar(CP_UTF8, 0, s.unc, -1, wunc, 1022) != 0) {
                    size_t n = wcslen(wunc);
                    if (n + 1 < 1024) { wunc[n] = L'\\'; wunc[n + 1] = 0; }
                    share_space(wunc, &s.free_bytes, &s.total_bytes);
                }

                EnterCriticalSection(&g_lock);
                if (g_queue_n < SHARE_MAX) g_queue[g_queue_n++] = s;
                LeaveCriticalSection(&g_lock);
            }
            if (buf) NetApiBufferFree(buf);
            if (st != ERROR_MORE_DATA || pool_aborting()) break;
        }
        LOG("partages %s : %u annonces, %u retenus", server, seen, kept);
    }

    free(server);
    InterlockedDecrement(&g_inflight);
    if (g_hwnd) PostMessageA(g_hwnd, WM_APP, 0, 0);   // reveille la boucle : un resultat attend
    CloseThreadpoolWork(work);
}

void shares_scan_server(const char *server) {
    if (!server || !server[0] || g_server_n >= SERVER_MAX) return;
    for (int i = 0; i < g_server_n; i++)                       // deja en file ?
        if (_stricmp(g_servers[i], server) == 0) return;
    snprintf(g_servers[g_server_n], sizeof(g_servers[0]), "%s", server);
    g_server_n++;

    char *copy = (char *)malloc(strlen(server) + 1);
    if (!copy) return;
    memcpy(copy, server, strlen(server) + 1);
    InterlockedIncrement(&g_inflight);
    pool_submit(share_work, copy);
}

void shares_rescan(void) {
    char saved[SERVER_MAX][128];
    int  n = g_server_n;
    memcpy(saved, g_servers, sizeof(saved));
    g_server_n = 0;
    g_share_n  = 0;
    EnterCriticalSection(&g_lock);
    g_queue_n = 0;
    LeaveCriticalSection(&g_lock);
    for (int i = 0; i < n; i++) shares_scan_server(saved[i]);
}

// Tri : serveur puis nom, insensible a la casse. La liste est courte (quelques dizaines) et
// ne bouge qu'a l'arrivee d'un lot -- un tri par insertion suffit largement.
static void shares_sort(void) {
    for (int i = 1; i < g_share_n; i++) {
        NetShare key = g_shares[i];
        int j = i - 1;
        while (j >= 0) {
            int c = _stricmp(g_shares[j].server, key.server);
            if (c == 0) c = _stricmp(g_shares[j].name, key.name);
            if (c <= 0) break;
            g_shares[j + 1] = g_shares[j];
            j--;
        }
        g_shares[j + 1] = key;
    }
}

int shares_consume(void) {
    NetShare batch[SHARE_MAX];
    int n = 0;
    EnterCriticalSection(&g_lock);
    if (g_queue_n > 0) {
        n = g_queue_n;
        memcpy(batch, g_queue, sizeof(NetShare) * (size_t)n);
        g_queue_n = 0;
    }
    LeaveCriticalSection(&g_lock);
    if (n == 0) return 0;

    for (int i = 0; i < n && g_share_n < SHARE_MAX; i++) {
        int dup = 0;
        for (int k = 0; k < g_share_n; k++)
            if (_stricmp(g_shares[k].unc, batch[i].unc) == 0) { dup = 1; break; }
        if (!dup) g_shares[g_share_n++] = batch[i];
    }
    shares_sort();
    return 1;
}
