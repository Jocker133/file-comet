#include "places.h"
#include "icons.h"
#include "i18n.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlobj.h>     // SHGetKnownFolderPath, FOLDERID_*
#include <string.h>
#include <stdio.h>

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")    // CoTaskMemFree
#pragma comment(lib, "uuid.lib")     // GUID FOLDERID_*

#define MAX_PLACES 64
static Place g_places[MAX_PLACES];
static int   g_count;
static char  g_downloads[1024] = "";   // chemin du dossier Telechargements (pour le tri par defaut)

static void add_header(const char *label) {
    if (g_count >= MAX_PLACES) return;
    Place *p = &g_places[g_count++];
    memset(p, 0, sizeof(*p));
    snprintf(p->label, sizeof(p->label), "%s", label);
    p->is_header = 1;
}

static Place *add_entry(const char *label, const char *path) {
    if (g_count >= MAX_PLACES || !path || !path[0]) return NULL;
    Place *p = &g_places[g_count++];
    memset(p, 0, sizeof(*p));
    snprintf(p->label, sizeof(p->label), "%s", label);
    snprintf(p->path, sizeof(p->path), "%s", path);
    p->is_header = 0;
    p->fill = -1.0f;
    icons_get_path(p->path, &p->u0, &p->v0, &p->u1, &p->v1);
    return p;
}

// Chemin d'un dossier connu -> UTF-8 dans `out`. 1 si ok.
static int known_folder(const KNOWNFOLDERID *id, char *out, int cap) {
    PWSTR w = NULL;
    if (SHGetKnownFolderPath(id, 0, NULL, &w) != S_OK || !w) return 0;
    int ok = WideCharToMultiByte(CP_UTF8, 0, w, -1, out, cap, NULL, NULL) > 0;
    CoTaskMemFree(w);
    return ok;
}

void places_init(void) {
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
        if (GetVolumeInformationW(wroot, vol, 128, NULL, NULL, NULL, NULL, 0) && vol[0]) {
            char volu[80];
            WideCharToMultiByte(CP_UTF8, 0, vol, -1, volu, sizeof(volu), NULL, NULL);
            snprintf(label, sizeof(label), "%s (%c:)", volu, 'A' + i);
        } else {
            snprintf(label, sizeof(label), "%s (%c:)", tr(STR_DRIVE_GENERIC), 'A' + i);
        }
        Place *dp = add_entry(label, root);
        if (dp) {
            dp->is_drive = 1;
            // Taux de remplissage du lecteur (utilise / total) pour la petite barre bleue.
            ULARGE_INTEGER freeAvail, total, totalFree;
            if (GetDiskFreeSpaceExW(wroot, &freeAvail, &total, &totalFree) && total.QuadPart > 0) {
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

const char *places_downloads(void) { return g_downloads; }
