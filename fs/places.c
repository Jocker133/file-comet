#include "places.h"
#include "netloc.h"  // emplacements reseau saisis a la main (g_nl)
#include "unc.h"      // unc_split (logique pure, testee a part)
#include "icons.h"
#include "app.h"      // LOG (chronometrage du demarrage)
#include "pool.h"     // mesure d'espace disque des lettres reseau, hors thread UI


// Chronometrage de places_init. Il tourne sur le thread d interface : tout ce qu il attend,
// l utilisateur l attend aussi, fenetre vide. Le decoupage sert a savoir QUI attend.
static double g_pl_icon_ms, g_pl_free_ms, g_pl_free_remote_ms;
#include "i18n.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlobj.h>     // SHGetKnownFolderPath, FOLDERID_*
#include <winnetwk.h>   // WNetGetConnectionW (lettre montee -> racine UNC)
#include <string.h>
#include <stdio.h>

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")    // CoTaskMemFree
#pragma comment(lib, "uuid.lib")     // GUID FOLDERID_*
#pragma comment(lib, "mpr.lib")      // WNetGetConnectionW

#define MAX_PLACES 160   // dossiers connus + lecteurs + section reseau (jusqu'a 64 partages)
static Place g_places[MAX_PLACES];
static int   g_count;

// --- Espace disque des lecteurs RESEAU, mesure en tache de fond --------------------------------
//
// places_init tourne sur le thread d'interface. GetDiskFreeSpaceExW sur une lettre reseau parle au
// serveur : s'il dort, est eteint ou repond mal, l'appel attend le delai SMB ENTIER -- et la
// fenetre reste vide pendant ce temps, sans que rien n'indique pourquoi. Une machine portant cinq
// partages paie cinq fois cette attente avant d'afficher quoi que ce soit.
//
// Les lecteurs LOCAUX repondent en microsecondes : ils restent mesures sur place, il n'y a rien a
// gagner a les differer. Seules les lettres reseau partent au fond.
//
// Rien ne s'affiche "faux" en attendant : fill = -1 et total_bytes = 0 sont deja les sentinelles
// d'inconnu, et les quatre sites de dessin les testent. Une mesure absente ne dessine pas de barre
// -- elle n'en dessine pas une erronee qu'il faudrait ensuite corriger sous les yeux de l'utilisateur.
typedef struct { char letter; unsigned long long total, freeb; } FsMeasure;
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
        if (g_fs[r].total == 0) continue;
        for (int i = 0; i < g_count; i++) {
            if (!g_places[i].is_drive) continue;
            if (g_places[i].path[0] != g_fs[r].letter) continue;
            g_places[i].total_bytes = g_fs[r].total;
            g_places[i].free_bytes  = g_fs[r].freeb;
            g_places[i].fill = (float)((double)(g_fs[r].total - g_fs[r].freeb) / (double)g_fs[r].total);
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
        ULARGE_INTEGER avail, total, freeTotal;
        if (GetDiskFreeSpaceExW(root, &avail, &total, &freeTotal) && total.QuadPart > 0) {
            g_fs[n].letter = g_fs_pending[i];
            g_fs[n].total  = total.QuadPart;
            g_fs[n].freeb  = freeTotal.QuadPart;
            n++;
        }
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

static void add_header(const char *label) {
    if (g_count >= MAX_PLACES) return;
    Place *p = &g_places[g_count++];
    memset(p, 0, sizeof(*p));
    snprintf(p->label, sizeof(p->label), "%s", label);
    p->is_header = 1;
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
    add_header(tr(STR_SIDEBAR_NETWORK));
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
    // Ligne d'ajout, TOUJOURS presente : sans elle, une machine sans aucun lecteur reseau
    // n'offrirait aucun moyen de saisir une adresse -- exactement le cas ou on en a besoin.
    // Chemin SENTINELLE parce que add_entry refuse une entree sans chemin, et que cette ligne
    // ne navigue nulle part : le rendu l'intercepte sur is_netadd.
    // Plus de ligne d'ajout PERMANENTE ici : elle occupait une place fixe pour une action
    // rare. L'ajout se fait desormais par clic droit sur "Ce PC", comme dans l'Explorateur --
    // la ou on va deja quand on cherche a monter quelque chose.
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
        int  remote = (GetDriveTypeW(wroot) == DRIVE_REMOTE);
        if (remote) drive_unc((char)('A' + i), unc, sizeof(unc));

        char server[128]; const char *share = "";
        if (remote && unc_split(unc, server, sizeof(server), &share)) {
            snprintf(label, sizeof(label), "%s (%s) (%c:)", share, server, 'A' + i);
        } else if (GetVolumeInformationW(wroot, vol, 128, NULL, NULL, NULL, NULL, 0) && vol[0]) {
            char volu[80];
            WideCharToMultiByte(CP_UTF8, 0, vol, -1, volu, sizeof(volu), NULL, NULL);
            snprintf(label, sizeof(label), "%s (%c:)", volu, 'A' + i);
        } else {
            snprintf(label, sizeof(label), "%s (%c:)", tr(STR_DRIVE_GENERIC), 'A' + i);
        }
        // Lettre RESEAU : aucune interrogation du shell pour son icone. SHGetFileInfo irait
        // questionner la machine distante, sur le thread d'interface, pendant places_init --
        // c'est-a-dire au demarrage, fenetre vide. On pose l'icone standard a la place.
        Place *dp = remote ? add_entry_ex(label, root, 0) : add_entry(label, root);
        if (dp) {
            if (remote) icons_get_drivenet(&dp->u0, &dp->v0, &dp->u1, &dp->v1);
            dp->is_drive  = 1;
            dp->is_remote = remote;
            snprintf(dp->unc, sizeof(dp->unc), "%s", unc);
            // Taux de remplissage du lecteur (utilise / total) pour la petite barre bleue.
            ULARGE_INTEGER freeAvail, total, totalFree;
            if (remote) {
                // Lettre reseau : on ne l'interroge PAS ici. Elle part au fond, et la barre
                // apparaitra quand la reponse arrivera -- ou jamais, si le serveur est mort,
                // ce qui n'empeche alors rien d'autre de s'afficher.
                if (g_fs_pending_n < 26) g_fs_pending[g_fs_pending_n++] = (char)('A' + i);
                continue;
            }
            LARGE_INTEGER _a, _b, _f; QueryPerformanceFrequency(&_f); QueryPerformanceCounter(&_a);
            int _ok = GetDiskFreeSpaceExW(wroot, &freeAvail, &total, &totalFree);
            QueryPerformanceCounter(&_b);
            double _ms = 1000.0 * (double)(_b.QuadPart - _a.QuadPart) / (double)_f.QuadPart;
            g_pl_free_ms += _ms;
            if (remote) g_pl_free_remote_ms += _ms;
            if (_ms > 50.0) LOG("places: espace libre %c: = %.0f ms%s", (char)(65+i), _ms, remote ? " (RESEAU)" : "");
            if (_ok && total.QuadPart > 0) {
                dp->total_bytes = total.QuadPart;
                dp->free_bytes  = totalFree.QuadPart;
                dp->fill = (float)((double)(total.QuadPart - totalFree.QuadPart) / (double)total.QuadPart);
            }
        }
    }

    // En-tete "Emplacements" : ne couvre QUE les dossiers utilisateur ci-dessous (Ce PC est
    // au-dessus, hors de sa portee). Facon section "Places".
    add_header(tr(STR_SIDEBAR_PLACES));

    // Dossiers utilisateur, puis Corbeille et Favoris -- comme une section "Places" classique.
    if (known_folder(&FOLDERID_Profile,   buf, sizeof(buf))) add_entry(tr(STR_FOLDER_HOME), buf);
    if (known_folder(&FOLDERID_Desktop,   buf, sizeof(buf))) add_entry(tr(STR_FOLDER_DESKTOP), buf);
    if (known_folder(&FOLDERID_Downloads, buf, sizeof(buf))) { add_entry(tr(STR_FOLDER_DOWNLOADS), buf);
                                                               snprintf(g_downloads, sizeof(g_downloads), "%s", buf); }
    if (known_folder(&FOLDERID_Documents, buf, sizeof(buf))) add_entry(tr(STR_FOLDER_DOCUMENTS), buf);
    if (known_folder(&FOLDERID_Music,     buf, sizeof(buf))) add_entry(tr(STR_FOLDER_MUSIC), buf);
    if (known_folder(&FOLDERID_Pictures,  buf, sizeof(buf))) add_entry(tr(STR_FOLDER_PICTURES), buf);
    if (known_folder(&FOLDERID_Videos,    buf, sizeof(buf))) add_entry(tr(STR_FOLDER_VIDEOS), buf);

    // Corbeille : dossier physique "<lecteur systeme>:\$Recycle.Bin" (chemin reel, navigable).
    {
        wchar_t wwin[MAX_PATH] = {0};
        if (GetWindowsDirectoryW(wwin, MAX_PATH) >= 2 && wwin[1] == L':') {
            char rb[1024];
            snprintf(rb, sizeof(rb), "%c:\\$Recycle.Bin", (char)wwin[0]);
            add_entry(tr(STR_FOLDER_RECYCLEBIN), rb);
        }
    }
    if (known_folder(&FOLDERID_Favorites, buf, sizeof(buf))) add_entry(tr(STR_FOLDER_FAVORITES), buf);

    // Fin de la partie FIXE : on retient sa taille pour pouvoir remplacer la section reseau
    // seule, puis on remet celle-ci (elle survit donc a un changement de langue).
    g_base_count = g_count;
    append_network();
    // Ce qu'on sait deja s'applique tout de suite (reconstruction apres changement de langue).
    fs_apply_cache();
    // Puis on (re)mesure au fond. Un seul job a la fois : si l'un traine sur un serveur mort,
    // en empiler d'autres ne ferait qu'occuper le pool pour la meme reponse.
    if (g_fs_pending_n > 0 && InterlockedCompareExchange(&g_fs_busy, 1, 0) == 0)
        pool_submit(fs_job, NULL);
    LOG("places: icones %.1f ms | espace libre %.1f ms (dont reseau %.1f)",
        g_pl_icon_ms, g_pl_free_ms, g_pl_free_remote_ms);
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
