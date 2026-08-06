#include "shares.h"
#include "pool.h"
#include "app.h"      // g_hwnd (reveil de la boucle UI quand un resultat arrive)

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <lm.h>       // NetShareEnum, SHARE_INFO_1, NetApiBufferFree
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include <shlobj.h>    // SHGetKnownFolderIDList, IShellFolder, IEnumIDList
#include <shlwapi.h>   // StrRetToStrW

#pragma comment(lib, "netapi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "ole32.lib")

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


// --- Voisinage reseau --------------------------------------------------------------------------
// Les lettres montees ne disent QUE les serveurs dont on se sert deja. L'Explorateur, lui, montre
// les machines VISIBLES sur le reseau, qu'on ait ou non un lecteur dessus -- et c'est bien ce
// qu'on attend d'une section "Reseau". On interroge donc la meme source que lui : l'enumeration
// reseau de Windows, qui descend fournisseurs -> domaines -> machines.
//
// En tache de fond obligatoirement : ce parcours interroge le reseau et peut pendre longtemps.
#define BROWSE_MAX 32
static char g_found[BROWSE_MAX][128];   // machines decouvertes, en attente de mise en file
static int  g_found_n;                  // protege par g_lock

static void browse_push(const wchar_t *wremote) {
    if (!wremote || !wremote[0]) return;
    char u[128];
    if (WideCharToMultiByte(CP_UTF8, 0, wremote, -1, u, (int)sizeof(u), NULL, NULL) <= 0) return;
    EnterCriticalSection(&g_lock);
    if (g_found_n < BROWSE_MAX) {
        int dup = 0;
        for (int i = 0; i < g_found_n; i++) if (_stricmp(g_found[i], u) == 0) { dup = 1; break; }
        if (!dup) snprintf(g_found[g_found_n++], sizeof(g_found[0]), "%s", u);
    }
    LeaveCriticalSection(&g_lock);
}

// GUID definis localement, comme ailleurs dans le projet : evite de dependre de uuid.lib.
static const GUID FOLDERID_NetworkFolder_local =
    { 0xD20BEEC4, 0x5CA8, 0x4905, { 0xAE, 0x3B, 0xBF, 0x25, 0x1E, 0xA0, 0x9B, 0x53 } };
static const GUID IID_IShellFolder_local =
    { 0x000214E6, 0x0000, 0x0000, { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };

// Le job interroge le dossier "Reseau" du SHELL -- exactement ce que montre l'Explorateur.
//
// Premiere tentative : WNetEnumResource. Elle ne ramenait rien, et ce n'etait pas un bug : cette
// API s'appuie sur l'"Explorateur d'ordinateurs", service herite de SMB1 que Windows 10/11
// desactive par defaut. L'Explorateur ne l'utilise plus depuis longtemps -- il passe par Function
// Discovery / WSD, qui n'est expose QUE par l'espace de noms du shell. On interroge donc la meme
// source que lui, plutot qu'une source parallele qui pourrait diverger.
static VOID CALLBACK browse_work(PTP_CALLBACK_INSTANCE inst, void *ctx, PTP_WORK work) {
    (void)inst; (void)ctx;

    // COM par THREAD : ce job tourne sur un worker du pool, pas sur le thread d'interface.
    HRESULT hrco = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    int found = 0;

    IShellFolder *desktop = NULL, *net = NULL;
    LPITEMIDLIST  pidl = NULL;
    IEnumIDList  *en = NULL;

    if (SUCCEEDED(SHGetDesktopFolder(&desktop)) &&
        SUCCEEDED(SHGetKnownFolderIDList(&FOLDERID_NetworkFolder_local, 0, NULL, &pidl)) &&
        SUCCEEDED(desktop->lpVtbl->BindToObject(desktop, pidl, NULL,
                                                &IID_IShellFolder_local, (void **)&net)) &&
        SUCCEEDED(net->lpVtbl->EnumObjects(net, NULL, SHCONTF_FOLDERS, &en)) && en) {
        LPITEMIDLIST child = NULL;
        ULONG got = 0;
        while (!pool_aborting() && en->lpVtbl->Next(en, 1, &child, &got) == S_OK && got == 1) {
            STRRET sr;
            memset(&sr, 0, sizeof(sr));
            // FORPARSING : donne le chemin reel ("\\MACHINE"), pas le libelle affiche -- c'est
            // lui qu'attend l'enumeration des partages.
            if (SUCCEEDED(net->lpVtbl->GetDisplayNameOf(net, child, SHGDN_FORPARSING, &sr))) {
                wchar_t *w = NULL;
                if (SUCCEEDED(StrRetToStrW(&sr, child, &w)) && w) {
                    if (w[0] == L'\\' && w[1] == L'\\') { browse_push(w); found++; }
                    CoTaskMemFree(w);
                }
            }
            CoTaskMemFree(child);
            child = NULL;
        }
    }

    if (en)      en->lpVtbl->Release(en);
    if (net)     net->lpVtbl->Release(net);
    if (pidl)    CoTaskMemFree(pidl);
    if (desktop) desktop->lpVtbl->Release(desktop);
    if (SUCCEEDED(hrco)) CoUninitialize();

    LOG("voisinage reseau : %d machine(s)", found);
    InterlockedDecrement(&g_inflight);
    if (g_hwnd) PostMessageA(g_hwnd, WM_APP, 0, 0);   // reveille la boucle
    CloseThreadpoolWork(work);
}

void shares_browse(void) {
    InterlockedIncrement(&g_inflight);
    pool_submit(browse_work, NULL);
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
    g_server_n = 0;
    g_share_n  = 0;
    EnterCriticalSection(&g_lock);
    g_queue_n = 0;
    g_found_n = 0;
    LeaveCriticalSection(&g_lock);
    // On repart du VOISINAGE, pas de la liste precedente : rejouer les memes serveurs ne
    // ferait jamais apparaitre une machine allumee depuis.
    shares_browse();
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
    int changed = 0;

    // --- Machines decouvertes par le parcours du voisinage ---
    //
    // On les publie TELLES QUELLES, sans leur demander leurs partages. C'est ce que montre le
    // volet Reseau de l'Explorateur : des machines, pas des partages. Et c'est aussi ce que la
    // realite impose -- NetShareEnum a repondu "acces refuse" sur un poste et "chemin reseau
    // introuvable" sur une box : elle demande des droits sur la machine distante, et beaucoup
    // d'equipements n'y repondent pas du tout. Lister ce qu'on ne peut pas ouvrir serait pire
    // que de ne rien lister ; ouvrir la machine reste possible, c'est un chemin UNC valide.
    {
        char found[BROWSE_MAX][128];
        int  fn = 0;
        EnterCriticalSection(&g_lock);
        if (g_found_n > 0) { fn = g_found_n; memcpy(found, g_found, sizeof(found)); g_found_n = 0; }
        LeaveCriticalSection(&g_lock);

        for (int i = 0; i < fn && g_share_n < SHARE_MAX; i++) {
            int dup = 0;
            for (int k = 0; k < g_share_n; k++)
                if (_stricmp(g_shares[k].unc, found[i]) == 0) { dup = 1; break; }
            if (dup) continue;
            NetShare m;
            memset(&m, 0, sizeof(m));
            snprintf(m.server, sizeof(m.server), "%s", found[i]);
            snprintf(m.unc,    sizeof(m.unc),    "%s", found[i]);
            const char *bare = found[i];
            while (*bare == '\\') bare++;
            snprintf(m.name, sizeof(m.name), "%s", bare);
            g_shares[g_share_n++] = m;
            changed = 1;
        }
    }

    // --- Partages remontes par une enumeration qui a abouti (serveur explicitement scanne) ---
    NetShare batch[SHARE_MAX];
    int n = 0;
    EnterCriticalSection(&g_lock);
    if (g_queue_n > 0) {
        n = g_queue_n;
        memcpy(batch, g_queue, sizeof(NetShare) * (size_t)n);
        g_queue_n = 0;
    }
    LeaveCriticalSection(&g_lock);

    for (int i = 0; i < n && g_share_n < SHARE_MAX; i++) {
        int dup = 0;
        for (int k = 0; k < g_share_n; k++)
            if (_stricmp(g_shares[k].unc, batch[i].unc) == 0) { dup = 1; break; }
        if (!dup) { g_shares[g_share_n++] = batch[i]; changed = 1; }
    }

    if (changed) shares_sort();
    return changed;
}
