#include "places.h"
#include "netloc.h"  // emplacements reseau saisis a la main (g_nl)
#include "unc.h"      // unc_split (logique pure, testee a part)
#include "icons.h"
#include "binview.h"  // BIN_PATH : la corbeille de la barre laterale est la vue du shell
#include "app.h"      // LOG (chronometrage du demarrage)
#include "pool.h"     // mesure d'espace disque des lettres reseau, hors thread UI


// Chronometrage de places_init. Il tourne sur le thread d interface : tout ce qu il attend,
// l utilisateur l attend aussi, fenetre vide. Le decoupage sert a savoir QUI attend.
static double g_pl_icon_ms, g_pl_free_ms, g_pl_free_remote_ms;
#include "i18n.h"
#include "mtp.h"        // appareils portables, ranges avec les lecteurs

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlobj.h>     // SHGetKnownFolderPath, FOLDERID_*
#include <winnetwk.h>   // WNetGetConnectionW (lettre montee -> racine UNC)
#include <shlwapi.h>    // SHLoadIndirectString (nom affiche d'un fournisseur cloud)
#include <sddl.h>       // ConvertSidToStringSidW (racines de synchronisation de CET utilisateur)
#include <string.h>
#include <stdio.h>

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")    // CoTaskMemFree
#pragma comment(lib, "uuid.lib")     // GUID FOLDERID_*
#pragma comment(lib, "mpr.lib")      // WNetGetConnectionW
#pragma comment(lib, "shlwapi.lib")  // SHLoadIndirectString
#pragma comment(lib, "advapi32.lib") // registre, SID

#define MAX_PLACES 160   // dossiers connus + lecteurs + section reseau (jusqu'a 64 partages)
static Place g_places[MAX_PLACES];
static int   g_count;

// --- Sondage des lecteurs, en tache de fond ------------------------------------------------------
//
// places_init tourne sur le thread d'interface : tout ce qu'il attend, l'utilisateur l'attend,
// fenetre vide. Or trois choses attendent un volume : son etiquette (GetVolumeInformationW), son
// espace libre (GetDiskFreeSpaceExW) et sa vraie icone (le shell lit autorun.inf a la racine).
// Une lettre reseau dont le serveur dort y coute le delai SMB entier ; un disque a plateaux
// endormi y coute son reveil, plusieurs secondes -- et un utilisateur rapportait dix secondes de
// lancement, le temps d'entendre son disque tourner. Un SSD repond en microsecondes, mais rien ne
// dit, avant d'avoir demande, lequel des deux on a devant soi.
//
// La regle est donc la meme pour tous : au demarrage, AUCUN lecteur n'est sonde sur le thread
// d'interface. Chacun s'affiche avec une etiquette generique et l'icone de stock de son type
// (deux choses qui ne touchent rien), puis un job les sonde tous et les vraies valeurs remplacent
// les provisoires quand elles arrivent -- une frame plus tard pour un SSD, au reveil pour un
// plateau, jamais pour un serveur mort, ce qui n'empeche alors rien d'autre de s'afficher.
//
// Rien ne s'affiche "faux" en attendant : fill = -1 et total_bytes = 0 sont deja les sentinelles
// d'inconnu, et les sites de dessin les testent. Une mesure absente ne dessine pas de barre.
typedef struct { char letter; unsigned long long total, freeb; char label[80]; } FsMeasure;
static FsMeasure    g_fs[26];
static int          g_fs_n;              // ecrit par le worker, lu apres la barriere g_fs_ready
static char         g_fs_pending[26];
static int          g_fs_pending_n;
static volatile LONG g_fs_ready;         // 1 = des mesures attendent d'etre appliquees
static volatile LONG g_fs_busy;          // 1 = un job tourne deja

// Applique le cache de mesures aux entrees courantes. Sans I/O : sert aussi bien au retour du
// worker qu'apres une reconstruction des Places (changement de langue), ou les entrees repartent
// a l'etat inconnu alors qu'on sait deja.
static int fs_apply_cache(void) {
    int changed = 0;
    for (int r = 0; r < g_fs_n; r++) {
        for (int i = 0; i < g_count; i++) {
            Place *p = &g_places[i];
            if (!p->is_drive || p->path[0] != g_fs[r].letter) continue;
            if (g_fs[r].total > 0) {
                p->total_bytes = g_fs[r].total;
                p->free_bytes  = g_fs[r].freeb;
                p->fill = (float)((double)(g_fs[r].total - g_fs[r].freeb) / (double)g_fs[r].total);
            }
            // Etiquette de volume (les lettres reseau gardent la leur, batie sur la racine UNC).
            if (g_fs[r].label[0] && !p->is_remote)
                snprintf(p->label, sizeof(p->label), "%s (%c:)", g_fs[r].label, p->path[0]);
            // Le lecteur a repondu au fond : il est eveille, sa vraie icone ne coute plus rien.
            if (!p->probed && !p->is_remote) {
                p->probed = 1;
                icons_get_path(p->path, &p->u0, &p->v0, &p->u1, &p->v1);
            }
            changed = 1;
        }
    }
    return changed;
}

static VOID CALLBACK fs_job(PTP_CALLBACK_INSTANCE inst, void *ctx, PTP_WORK work) {
    (void)inst; (void)ctx; (void)work;
    int n = 0;
    for (int i = 0; i < g_fs_pending_n && n < 26; i++) {
        wchar_t root[8];
        root[0] = (wchar_t)g_fs_pending[i]; root[1] = L':'; root[2] = L'\\'; root[3] = 0;
        FsMeasure *m = &g_fs[n];
        memset(m, 0, sizeof(*m));
        m->letter = g_fs_pending[i];
        unsigned long long t0 = GetTickCount64();
        wchar_t vol[128] = {0};
        if (GetVolumeInformationW(root, vol, 128, NULL, NULL, NULL, NULL, 0) && vol[0])
            WideCharToMultiByte(CP_UTF8, 0, vol, -1, m->label, sizeof(m->label), NULL, NULL);
        ULARGE_INTEGER avail, total, freeTotal;
        if (GetDiskFreeSpaceExW(root, &avail, &total, &freeTotal) && total.QuadPart > 0) {
            m->total = total.QuadPart;
            m->freeb = freeTotal.QuadPart;
        }
        unsigned long long dt = GetTickCount64() - t0;
        if (dt > 200) LOG("places: lecteur %c: sonde en %llu ms (reveil d'un disque, ou reseau lent)", m->letter, dt);
        n++;
    }
    g_fs_n = n;
    InterlockedExchange(&g_fs_ready, 1);   // publie : barriere de sortie
    InterlockedExchange(&g_fs_busy, 0);
}

int places_freespace_consume(void) {
    if (InterlockedCompareExchange(&g_fs_ready, 0, 1) != 1) return 0;   // barriere d'entree
    return fs_apply_cache();
}

static char  g_downloads[1024] = "";   // chemin du dossier Telechargements (pour le tri par defaut)

// Section RESEAU, memorisee a part : places_init() la rebatit en queue de liste apres avoir
// reconstruit le reste, et places_network_set() la remplace sans toucher au reste.
static struct { char label[80]; char path[1024]; } g_net[PLACES_NET_MAX];
static int   g_net_n;
static int   g_base_count;   // taille de la liste SANS la section reseau

static void add_header(const char *label, int section) {
    if (g_count >= MAX_PLACES) return;
    Place *p = &g_places[g_count++];
    memset(p, 0, sizeof(*p));
    snprintf(p->label, sizeof(p->label), "%s", label);
    p->is_header = 1;
    p->section   = section;
}

// --- Dossiers synchronises -------------------------------------------------------------------
// Windows tient le registre des racines de synchronisation (API Cloud Files : OneDrive, Dropbox,
// et les autres fournisseurs "a la demande") sous SyncRootManager : une cle par racine, son nom
// affiche, et sous UserSyncRoots le chemin, par SID d'utilisateur. Lu une fois au demarrage.
#define CLOUD_MAX 16
static struct { char label[80]; char path[1024]; } g_cloud[CLOUD_MAX];
static int g_cloud_n;

static int cloud_has(const char *path) {
    for (int i = 0; i < g_cloud_n; i++) if (_stricmp(g_cloud[i].path, path) == 0) return 1;
    return 0;
}

static void cloud_add(const char *label, const char *path) {
    if (g_cloud_n >= CLOUD_MAX || !path[0] || cloud_has(path)) return;
    DWORD att = GetFileAttributesA(path);   // local : aucune attente reseau
    if (att == INVALID_FILE_ATTRIBUTES || !(att & FILE_ATTRIBUTE_DIRECTORY)) return;
    snprintf(g_cloud[g_cloud_n].label, sizeof(g_cloud[0].label), "%s", label);
    snprintf(g_cloud[g_cloud_n].path,  sizeof(g_cloud[0].path),  "%s", path);
    g_cloud_n++;
}

static void cloud_load(void) {
    g_cloud_n = 0;
    wchar_t sid[256] = L"";
    {   HANDLE tok;
        if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) {
            DWORD64 buf[64]; DWORD n = 0;   // aligne pour TOKEN_USER
            wchar_t *s = NULL;
            if (GetTokenInformation(tok, TokenUser, buf, sizeof(buf), &n) &&
                ConvertSidToStringSidW(((TOKEN_USER *)(void *)buf)->User.Sid, &s)) {
                wcsncpy_s(sid, 256, s, _TRUNCATE);
                LocalFree(s);
            }
            CloseHandle(tok);
        }
    }
    HKEY root;
    if (sid[0] && RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                                L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Explorer\\SyncRootManager",
                                0, KEY_READ, &root) == ERROR_SUCCESS) {
        for (DWORD i = 0; ; i++) {
            wchar_t name[256]; DWORD nl = 256;
            if (RegEnumKeyExW(root, i, name, &nl, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) break;
            HKEY k;
            if (RegOpenKeyExW(root, name, 0, KEY_READ, &k) != ERROR_SUCCESS) continue;
            wchar_t wpath[1024]; DWORD pb = sizeof(wpath);
            HKEY ur;
            int ok = 0;
            if (RegOpenKeyExW(k, L"UserSyncRoots", 0, KEY_READ, &ur) == ERROR_SUCCESS) {
                ok = RegQueryValueExW(ur, sid, NULL, NULL, (LPBYTE)wpath, &pb) == ERROR_SUCCESS;
                RegCloseKey(ur);
            }
            if (ok) {
                wpath[1023] = 0;
                // Nom affiche : chaine directe ("Dropbox") ou ressource ("@...dll,-123").
                wchar_t wdn[256] = L"", wres[256] = L""; DWORD db = sizeof(wdn);
                if (RegQueryValueExW(k, L"DisplayNameResource", NULL, NULL, (LPBYTE)wdn, &db) == ERROR_SUCCESS) {
                    wdn[255] = 0;
                    if (wdn[0] == L'@' && SHLoadIndirectString(wdn, wres, 256, NULL) == S_OK) wcsncpy_s(wdn, 256, wres, _TRUNCATE);
                }
                char path[1024], label[80];
                WideCharToMultiByte(CP_UTF8, 0, wpath, -1, path, sizeof(path), NULL, NULL);
                if (!wdn[0] || !WideCharToMultiByte(CP_UTF8, 0, wdn, -1, label, sizeof(label), NULL, NULL)) {
                    const char *b = strrchr(path, '\\');   // a defaut : le nom du dossier
                    snprintf(label, sizeof(label), "%s", b ? b + 1 : path);
                }
                cloud_add(label, path);
            }
            RegCloseKey(k);
        }
        RegCloseKey(root);
    }
    // Le dossier OneDrive de l'utilisateur, meme quand la synchronisation est arretee : c'est
    // la qu'il range ses fichiers, et l'Explorateur le montre aussi.
    static const char *envs[] = { "OneDriveCommercial", "OneDriveConsumer", "OneDrive" };
    for (int i = 0; i < 3; i++) {
        char p[1024];
        DWORD n = GetEnvironmentVariableA(envs[i], p, sizeof(p));
        if (n == 0 || n >= sizeof(p)) continue;
        const char *b = strrchr(p, '\\');
        cloud_add(b ? b + 1 : p, p);
    }
}

int places_cloud_root(const char *path) {
    for (int i = 0; i < g_cloud_n; i++) {
        size_t n = strlen(g_cloud[i].path);
        if (_strnicmp(path, g_cloud[i].path, n) == 0 && (path[n] == 0 || path[n] == '\\')) return i;
    }
    return -1;
}

// want_icon = 0 : AUCUNE interrogation du shell pour l icone.
//
// icons_get_path passe par SHGetFileInfo, qui sur un chemin UNC part interroger la machine
// distante. Sur le thread d interface, une machine qui dort y coute son delai reseau entier --
// mesure : deux frames de 4,9 s et 3,4 s a l arrivee de machines du voisinage. Les appelants qui
// posent leur propre icone (les entrees reseau prennent celle de "Ce PC") n ont aucune raison de
// payer ce prix pour un resultat qu ils ecrasent aussitot.
static Place *add_entry_ex(const char *label, const char *path, int want_icon) {
    if (g_count >= MAX_PLACES || !path || !path[0]) return NULL;
    Place *p = &g_places[g_count++];
    memset(p, 0, sizeof(*p));
    snprintf(p->label, sizeof(p->label), "%s", label);
    snprintf(p->path, sizeof(p->path), "%s", path);
    p->is_header = 0;
    p->fill = -1.0f;
    { LARGE_INTEGER _a, _b, _f; QueryPerformanceFrequency(&_f); QueryPerformanceCounter(&_a);
      if (want_icon) icons_get_path(p->path, &p->u0, &p->v0, &p->u1, &p->v1);
      QueryPerformanceCounter(&_b);
      g_pl_icon_ms += 1000.0 * (double)(_b.QuadPart - _a.QuadPart) / (double)_f.QuadPart; }
    return p;
}

static Place *add_entry(const char *label, const char *path) {
    return add_entry_ex(label, path, 1);
}

// Racine UNC derriere une lettre montee ("Z:" -> "\\serveur\partage"), "" si ce n'est pas un
// lecteur reseau. WNetGetConnectionW interroge la table LOCALE du redirecteur : c'est un appel
// immediat, sans aller-retour vers le serveur -- il reste donc sans danger meme quand la
// machine distante ne repond plus (contrairement a GetVolumeInformationW, cf. plus bas).
// Le nom local se donne SANS antislash final : "Z:", pas "Z:\".
static void drive_unc(char letter, char *out, int cap) {
    out[0] = 0;
    wchar_t local[3]     = { (wchar_t)letter, L':', 0 };
    wchar_t remote[1024] = {0};
    DWORD   n            = 1024;
    if (WNetGetConnectionW(local, remote, &n) != NO_ERROR) return;   // pas monte, ou pas reseau
    WideCharToMultiByte(CP_UTF8, 0, remote, -1, out, cap, NULL, NULL);
}

// Chemin d'un dossier connu -> UTF-8 dans `out`. 1 si ok.
static int known_folder(const KNOWNFOLDERID *id, char *out, int cap) {
    PWSTR w = NULL;
    if (SHGetKnownFolderPath(id, 0, NULL, &w) != S_OK || !w) return 0;
    int ok = WideCharToMultiByte(CP_UTF8, 0, w, -1, out, cap, NULL, NULL) > 0;
    CoTaskMemFree(w);
    return ok;
}

// Section "Reseau" en queue de liste : emplacements SAISIS, puis partages DECOUVERTS, puis la
// ligne d'ajout.
static void append_network(void) {
    add_header(tr(STR_SIDEBAR_NETWORK), PLACES_SECT_NETWORK);
    // Les emplacements SAISIS passent devant : ce sont ceux que l'utilisateur a choisis.
    for (int i = 0; i < g_nl_n; i++) {
        Place *p = add_entry_ex(g_nl[i].label, g_nl[i].path, 0);
        if (!p) break;
        p->is_share = 1; p->is_netloc = 1; p->netloc_idx = i;
        icons_get_folder(&p->u0, &p->v0, &p->u1, &p->v1);
    }
    for (int i = 0; i < g_net_n; i++) {
        Place *p = add_entry_ex(g_net[i].label, g_net[i].path, 0);
        if (!p) break;
        p->is_share = 1;
        // Icone d ECRAN, celle de "Ce PC" : ces entrees sont des MACHINES, pas des dossiers.
        // Toujours sans I/O -- une machine injoignable ferait pendre le thread UI (cf. icons.h).
        icons_get_thispc(&p->u0, &p->v0, &p->u1, &p->v1);
    }
    // Ligne d'ajout, TOUJOURS presente et toujours VISIBLE, section repliee comprise (le rendu
    // l'excepte du repli) : sans elle, une machine sans aucun lecteur reseau n'offrirait aucun
    // moyen de saisir une adresse -- exactement le cas ou on en a besoin. Derniere de la
    // section : depliee, elle descend sous les emplacements.
    // Chemin SENTINELLE parce que add_entry refuse une entree sans chemin, et que cette ligne
    // ne navigue nulle part : le rendu l'intercepte sur is_netadd.
    Place *a = add_entry_ex(tr(STR_NET_ADD), NETADD_PATH, 0);
    if (a) a->is_netadd = 1;
}

void places_network_refresh(void) {
    if (g_base_count <= 0) return;
    g_count = g_base_count;
    append_network();
}

void places_network_set(const char *const *labels, const char *const *paths, int n) {
    if (n < 0) n = 0;
    if (n > PLACES_NET_MAX) n = PLACES_NET_MAX;
    g_net_n = n;
    for (int i = 0; i < n; i++) {
        snprintf(g_net[i].label, sizeof(g_net[i].label), "%s", labels[i]);
        snprintf(g_net[i].path,  sizeof(g_net[i].path),  "%s", paths[i]);
    }
    if (g_base_count > 0) {      // places_init a deja tourne : on remplace juste la queue
        g_count = g_base_count;
        append_network();
    }
}

void places_init(void) {
    g_pl_icon_ms = g_pl_free_ms = g_pl_free_remote_ms = 0.0;
    g_fs_pending_n = 0;
    g_count = 0;
    char buf[1024];

    // "Ce PC" : item de HAUT NIVEAU (avant l'en-tete "Emplacements"), navigable, qui ouvre la
    // vue virtuelle des lecteurs. Son PROPRE chevron plie/deplie les lecteurs ci-dessous --
    // independamment du chevron d'"Emplacements" (qui ne plie que les dossiers).
    { Place *pc = add_entry(tr(STR_SIDEBAR_DRIVES), THISPC_PATH);
      if (pc) pc->is_thispc = 1; }

    // Lecteurs : AJOUTES JUSTE APRES "Ce PC" (avec remplissage + espace) -> dans la sidebar ils
    // s'imbriquent sous "Ce PC" (replies/deplies avec lui) ; ils peuplent aussi la vue "Ce PC".
    DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; i++) {
        if (!(mask & (1u << i))) continue;
        char    root[4]  = { (char)('A' + i), ':', '\\', 0 };
        wchar_t wroot[4] = { (wchar_t)(L'A' + i), L':', L'\\', 0 };
        wchar_t vol[128] = {0};
        char label[80];

        // Lecteur RESEAU : la lettre ne dit rien, c'est la racine UNC qui identifie l'emplacement.
        // On la resout et on batit le libelle a partir d'elle -- "partage (\\serveur) (Z:)" --
        // ce qui evite AUSSI d'interroger le volume : sur un partage devenu injoignable,
        // GetVolumeInformationW attend l'expiration du delai reseau, et le demarrage entier
        // (places_init tourne sur le thread UI) attendrait avec lui.
        char unc[1024] = "";
        unsigned dtype = GetDriveTypeW(wroot);   // sans I/O sur le volume : lit la table des lettres
        int  remote = (dtype == DRIVE_REMOTE);
        if (remote) drive_unc((char)('A' + i), unc, sizeof(unc));

        char server[128]; const char *share = "";
        if (remote && unc_split(unc, server, sizeof(server), &share)) {
            snprintf(label, sizeof(label), "%s (%s) (%c:)", share, server, 'A' + i);
        } else {
            // Generique pour l'instant : l'etiquette du volume arrive du sondage au fond (cf.
            // fs_job). La demander ici reveillerait un plateau endormi, fenetre vide.
            snprintf(label, sizeof(label), "%s (%c:)", tr(STR_DRIVE_GENERIC), 'A' + i);
        }
        (void)vol;
        // Aucune interrogation du shell pour l'icone, quel que soit le lecteur : SHGetFileInfo
        // lit la racine (autorun.inf), donc attend le volume. L'icone de stock du type suffit
        // jusqu'a ce que le lecteur ait repondu au fond.
        Place *dp = add_entry_ex(label, root, 0);
        if (dp) {
            dp->drive_type = dtype;
            icons_get_drive_stock(dtype, &dp->u0, &dp->v0, &dp->u1, &dp->v1);
            dp->is_drive  = 1;
            dp->is_remote = remote;
            snprintf(dp->unc, sizeof(dp->unc), "%s", unc);
            // Etiquette, espace libre, vraie icone : tout vient du sondage au fond.
            if (g_fs_pending_n < 26) g_fs_pending[g_fs_pending_n++] = (char)('A' + i);
        }
    }

    // Appareils portables (telephones), a la suite des lecteurs : l'inventaire tourne au fond
    // (mtp.c), on ne fait que lire sa liste.
    for (int i = 0, nd = mtp_device_count(); i < nd; i++) {
        char dpath[200];
        snprintf(dpath, sizeof(dpath), "%s%s", MTP_PREFIX, mtp_device_name(i));
        Place *dp = add_entry_ex(mtp_device_name(i), dpath, 0);
        if (dp) { dp->is_device = 1; icons_get_drive_stock(ICONS_STOCK_PHONE, &dp->u0, &dp->v0, &dp->u1, &dp->v1); }
    }

    // En-tete "Emplacements" : ne couvre QUE les dossiers utilisateur ci-dessous (Ce PC est
    // au-dessus, hors de sa portee). Facon section "Places".
    add_header(tr(STR_SIDEBAR_PLACES), PLACES_SECT_PLACES);

    // Dossiers utilisateur, puis Corbeille et Favoris -- comme une section "Places" classique.
    if (known_folder(&FOLDERID_Profile,   buf, sizeof(buf))) add_entry(tr(STR_FOLDER_HOME), buf);
    if (known_folder(&FOLDERID_Desktop,   buf, sizeof(buf))) add_entry(tr(STR_FOLDER_DESKTOP), buf);
    if (known_folder(&FOLDERID_Downloads, buf, sizeof(buf))) { add_entry(tr(STR_FOLDER_DOWNLOADS), buf);
                                                               snprintf(g_downloads, sizeof(g_downloads), "%s", buf); }
    if (known_folder(&FOLDERID_Documents, buf, sizeof(buf))) add_entry(tr(STR_FOLDER_DOCUMENTS), buf);
    if (known_folder(&FOLDERID_Music,     buf, sizeof(buf))) add_entry(tr(STR_FOLDER_MUSIC), buf);
    if (known_folder(&FOLDERID_Pictures,  buf, sizeof(buf))) add_entry(tr(STR_FOLDER_PICTURES), buf);
    if (known_folder(&FOLDERID_Videos,    buf, sizeof(buf))) add_entry(tr(STR_FOLDER_VIDEOS), buf);

    // Corbeille : la vue VIRTUELLE du shell, qui rassemble les corbeilles de tous les volumes.
    // Le dossier physique "<lecteur systeme>:\$Recycle.Bin" ne montrait que celle du lecteur
    // systeme, sous des noms internes, et rien n'y etait restaurable.
    {
        Place *p = add_entry_ex(tr(STR_FOLDER_RECYCLEBIN), BIN_PATH, 0);
        if (p) icons_get_bin(&p->u0, &p->v0, &p->u1, &p->v1);
    }
    if (known_folder(&FOLDERID_Favorites, buf, sizeof(buf))) add_entry(tr(STR_FOLDER_FAVORITES), buf);

    // Section CLOUD : les dossiers synchronises, s'il y en a. Avant le reseau, qui doit rester
    // en queue (places_network_set ne rebatit que la fin de la liste).
    cloud_load();
    if (g_cloud_n > 0) {
        add_header(tr(STR_SIDEBAR_CLOUD), PLACES_SECT_CLOUD);
        for (int i = 0; i < g_cloud_n; i++) add_entry(g_cloud[i].label, g_cloud[i].path);
    }

    // Fin de la partie FIXE : on retient sa taille pour pouvoir remplacer la section reseau
    // seule, puis on remet celle-ci (elle survit donc a un changement de langue).
    g_base_count = g_count;
    append_network();
    // Ce qu'on sait deja s'applique tout de suite (reconstruction apres changement de langue).
    fs_apply_cache();
    // Puis on (re)sonde au fond. Un seul job a la fois : si l'un traine sur un serveur mort,
    // en empiler d'autres ne ferait qu'occuper le pool pour la meme reponse.
    if (g_fs_pending_n > 0 && InterlockedCompareExchange(&g_fs_busy, 1, 0) == 0)
        pool_submit(fs_job, NULL);
    LOG("places: icones %.1f ms (dossiers connus), %d lecteurs sondes au fond",
        g_pl_icon_ms, g_fs_pending_n);
    (void)g_pl_free_ms; (void)g_pl_free_remote_ms;
}

const Place *places_list(int *count) { *count = g_count; return g_places; }

// Nom convivial d'une RACINE de lecteur ("C:\" ou "C:") -> "Disque local (C:)" (ou "VolLabel (C:)"),
// via la liste deja en cache (pas de GetVolumeInformation par frame). 1 si trouve (et out rempli), 0 sinon.
int places_drive_label(const char *root, char *out, int cap) {
    if (!root || !root[0] || root[1] != ':') return 0;       // doit commencer par "X:"
    if (root[2] != 0 && !(root[2] == '\\' && root[3] == 0)) return 0;   // racine seule : "X:" ou "X:\"
    char up = (root[0] >= 'a' && root[0] <= 'z') ? (char)(root[0] - 32) : root[0];
    for (int i = 0; i < g_count; i++) {
        if (!g_places[i].is_drive || !g_places[i].path[0]) continue;
        char pd = g_places[i].path[0];
        if (pd >= 'a' && pd <= 'z') pd = (char)(pd - 32);
        if (pd == up) { snprintf(out, (size_t)cap, "%s", g_places[i].label); return 1; }
    }
    return 0;
}

// UV de l'icone (de disque) d'une RACINE de lecteur, depuis le cache (calculee une fois au demarrage,
// donc PAS de lookup shell par frame). 1 si trouve (et UV remplis), 0 sinon.
int places_drive_icon(const char *root, float *u0, float *v0, float *u1, float *v1) {
    if (!root || !root[0] || root[1] != ':') return 0;
    if (root[2] != 0 && !(root[2] == '\\' && root[3] == 0)) return 0;
    char up = (root[0] >= 'a' && root[0] <= 'z') ? (char)(root[0] - 32) : root[0];
    for (int i = 0; i < g_count; i++) {
        if (!g_places[i].is_drive || !g_places[i].path[0]) continue;
        char pd = g_places[i].path[0];
        if (pd >= 'a' && pd <= 'z') pd = (char)(pd - 32);
        if (pd == up) { *u0 = g_places[i].u0; *v0 = g_places[i].v0; *u1 = g_places[i].u1; *v1 = g_places[i].v1; return 1; }
    }
    return 0;
}

// Un DOSSIER CONNU (Bureau, Telechargements, Documents...) porte sur le disque son nom
// systeme -- "Downloads" -- et a l'ecran le nom de la langue de l'utilisateur, celui que la
// barre laterale affiche deja. L'onglet et le fil d'Ariane doivent dire le meme. Comparaison
// sans la casse ni la barre finale ; les lecteurs, partages et vues virtuelles ne sont pas
// concernes (ils ont leurs propres libelles).
static const Place *known_place(const char *path) {
    if (!path || !path[0] || path[0] == ':' || path[0] == '\\') return NULL;
    size_t pl = strlen(path);
    while (pl > 3 && path[pl - 1] == '\\') pl--;
    for (int i = 0; i < g_count; i++) {
        const Place *p = &g_places[i];
        if (p->is_header || p->is_drive || p->is_share || p->is_thispc || p->is_netadd || !p->path[0]) continue;
        if (p->path[0] == ':') continue;
        size_t ql = strlen(p->path);
        while (ql > 3 && p->path[ql - 1] == '\\') ql--;
        if (ql == pl && _strnicmp(p->path, path, pl) == 0) return p;
    }
    return NULL;
}

int places_known_label(const char *path, char *out, int cap) {
    const Place *p = known_place(path);
    if (!p) return 0;
    snprintf(out, (size_t)cap, "%s", p->label);
    return 1;
}

int places_known_icon(const char *path, float *u0, float *v0, float *u1, float *v1) {
    const Place *p = known_place(path);
    if (!p || !(p->u1 > p->u0)) return 0;
    *u0 = p->u0; *v0 = p->v0; *u1 = p->u1; *v1 = p->v1;
    return 1;
}

int places_drive_unc(const char *root, char *out, int cap) {
    if (cap > 0) out[0] = 0;
    if (!root || !root[0] || root[1] != ':') return 0;
    if (root[2] != 0 && !(root[2] == '\\' && root[3] == 0)) return 0;
    char up = (root[0] >= 'a' && root[0] <= 'z') ? (char)(root[0] - 32) : root[0];
    for (int i = 0; i < g_count; i++) {
        if (!g_places[i].is_remote || !g_places[i].unc[0] || !g_places[i].path[0]) continue;
        char pd = g_places[i].path[0];
        if (pd >= 'a' && pd <= 'z') pd = (char)(pd - 32);
        if (pd == up) { snprintf(out, (size_t)cap, "%s", g_places[i].unc); return 1; }
    }
    return 0;
}

const char *places_downloads(void) { return g_downloads; }
