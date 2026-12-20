// app/settings.c — persistance JSON (FileComet-UserData.json). Remplace l'ancien stockage au
// registre. Parsing/serialisation via core/json.c (maison, sur arene). Ecriture ATOMIQUE
// (.tmp + rename) pour ne jamais laisser un fichier a moitie ecrit. Chargement avec fallback
// sur defauts ; au 1er lancement sans JSON, migration unique depuis l'ancien registre.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlobj.h>     // SHGetKnownFolderPath, FOLDERID_RoamingAppData
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "settings.h"
#include "commands.h"   // g_commands (persistance des raccourcis remappes)
#include "app.h"
#include "inspector.h"    // inspector_sel_sort / _set_sel_sort (critere de tri)
#include "theme.h"
#include "font.h"      // FONT_FAMILY_MAX (famille de police persistee)
#include "i18n.h"
#include "sizes.h"
#include "bookmarks.h"
#include "folderview.h"   // vue retenue par dossier
#include "labelcolor.h"   // couleurs de reperage posees sur des elements
#include "collections.h"  // ensembles nommes d'elements ranges par l'utilisateur
#include "itemorder.h"    // ordre manuel des dossiers ranges a la main
#include "netloc.h"
#include "columns.h"
#include "tree.h"      // branches de l'arbre de la barre laterale depliees a la main
#include "places.h"    // THISPC_PATH (dossier de demarrage)
#include "grepop.h"    // exclusions de la recherche dans le contenu (choix coches)
#include "json.h"
#include "ctxlayout.h"
#include "menu.h"        // MenuShape
#include "webui.h"     // g_web_ui (design choisi)  // disposition du menu d'un element (barre d'icones, "Plus", masquees)

#pragma comment(lib, "advapi32.lib")   // registre (migration uniquement)
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")      // CoTaskMemFree
#pragma comment(lib, "uuid.lib")       // FOLDERID_*

#define UD_FILENAME L"FileComet-UserData.json"
// Copie du fichier tel qu'il etait au lancement, faite au premier enregistrement de la session.
#define UD_BAKNAME  L"FileComet-UserData.bak.json"

// =============================== § Etat charge ================================
static Arena      g_sarena;             // arene du JSON parse (vit tant que l'app tourne)
static int        g_sarena_made = 0;
static JsonValue *g_sroot   = NULL;     // racine JSON (NULL si absent/corrompu)
static int        g_sloaded = 0;
static int        g_migrate = 0;        // pas de JSON -> migrer une fois depuis le registre
static char       g_spath[1024] = "";   // chemin du fichier (resolu une fois, UTF-8)

// Fichier PRESENT mais inexploitable. Repartir des defauts puis enregistrer l'aurait ecrase sans
// un mot : une virgule en trop dans une edition a la main suffisait a perdre tous les reglages.
static int  g_save_blocked = 0;        // 1 = ne rien ecrire de la session (fichier laisse en place)
static int  g_ud_notice    = UD_NOTICE_NONE;
static char g_ud_notice_path[1024] = "";
static int  g_bak_done     = 0;        // copie de securite deja faite cette session

// Debounce de sauvegarde.
static int    g_dirty_pending = 0;
static double g_dirty_since    = 0.0;
#define SAVE_DEBOUNCE_MS 1000.0

// =============================== § Chemin du fichier ==========================
static int dir_writable(const wchar_t *dir) {
    wchar_t probe[1100];
    _snwprintf_s(probe, 1100, _TRUNCATE, L"%ls\\.fc_wtest", dir);
    HANDLE h = CreateFileW(probe, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    CloseHandle(h);
    return 1;
}

// Resout (une seule fois) le chemin du fichier de reglages : portable a cote de l'exe si
// inscriptible, sinon %APPDATA%\FileComet\.
static const char *settings_path(void) {
    if (g_spath[0]) return g_spath;
    wchar_t full[1200] = {0};

    // 1) Portable : dossier de l'exe.
    wchar_t exe[1024];
    DWORD n = GetModuleFileNameW(NULL, exe, 1024);
    if (n > 0 && n < 1024) {
        wchar_t *bs = wcsrchr(exe, L'\\');
        if (bs) {
            *bs = 0;
            if (dir_writable(exe)) {
                _snwprintf_s(full, 1200, _TRUNCATE, L"%ls\\%ls", exe, UD_FILENAME);
            }
        }
    }
    // 2) Sinon : %APPDATA%\FileComet\.
    if (!full[0]) {
        PWSTR ad = NULL;
        if (SHGetKnownFolderPath(&FOLDERID_RoamingAppData, 0, NULL, &ad) == S_OK && ad) {
            wchar_t dir[1100];
            _snwprintf_s(dir, 1100, _TRUNCATE, L"%ls\\FileComet", ad);
            CoTaskMemFree(ad);
            CreateDirectoryW(dir, NULL);
            _snwprintf_s(full, 1200, _TRUNCATE, L"%ls\\%ls", dir, UD_FILENAME);
        }
    }
    if (!full[0]) _snwprintf_s(full, 1200, _TRUNCATE, L"%ls", UD_FILENAME);   // dernier recours : dossier courant
    WideCharToMultiByte(CP_UTF8, 0, full, -1, g_spath, sizeof(g_spath), NULL, NULL);
    return g_spath;
}

void settings_dir(char *out, int cap) {
    const char *p = settings_path();
    const char *bs = strrchr(p, '\\');
    int n = bs ? (int)(bs - p) : 0;
    if (n >= cap) n = cap - 1;
    memcpy(out, p, (size_t)n); out[n] = 0;
    if (n == 0) snprintf(out, (size_t)cap, ".");
}

// =============================== § E/S fichier ================================
static char *read_all(const char *path_utf8, int *out_len) {
    wchar_t wp[1024];
    MultiByteToWideChar(CP_UTF8, 0, path_utf8, -1, wp, 1024);
    HANDLE h = CreateFileW(wp, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return NULL;
    LARGE_INTEGER sz;
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart <= 0 || sz.QuadPart > 16 * 1024 * 1024) { CloseHandle(h); return NULL; }
    int len = (int)sz.QuadPart;
    char *buf = (char *)malloc((size_t)len + 1);
    if (!buf) { CloseHandle(h); return NULL; }
    DWORD rd = 0;
    BOOL ok = ReadFile(h, buf, (DWORD)len, &rd, NULL);
    CloseHandle(h);
    if (!ok) { free(buf); return NULL; }
    buf[rd] = 0;
    *out_len = (int)rd;
    return buf;
}

// Ecriture ATOMIQUE : on ecrit dans <path>.tmp, on flushe, puis rename atomique par-dessus
// le vrai fichier. Si l'app crashe pendant l'ecriture du .tmp, le vrai fichier reste intact.
// Plusieurs FENETRES (processus) partagent ce fichier. Deux protections :
//  - le .tmp porte le numero du processus : deux ecritures simultanees ne se coupent plus
//    l'herbe sous le pied (l'une tronquait le .tmp que l'autre etait en train de renommer) ;
//  - un mutex nomme serialise ecriture + renommage : chaque fichier final est entier, et le
//    dernier arrive gagne proprement au lieu d'echouer au renommage.
static int write_atomic(const char *path_utf8, const char *data, int len) {
    wchar_t wp[1024], wtmp[1100];
    MultiByteToWideChar(CP_UTF8, 0, path_utf8, -1, wp, 1024);
    _snwprintf_s(wtmp, 1100, _TRUNCATE, L"%ls.%lu.tmp", wp, (unsigned long)GetCurrentProcessId());

    HANDLE mx = CreateMutexW(NULL, FALSE, L"Local\\FileComet-settings-write");
    // Une autre fenetre plantee en pleine ecriture laisse le mutex ABANDONNE : il nous revient
    // quand meme. Au-dela de 5 s on ecrit sans lui plutot que de perdre les reglages.
    DWORD wr_m = mx ? WaitForSingleObject(mx, 5000) : WAIT_FAILED;
    int owned = (wr_m == WAIT_OBJECT_0 || wr_m == WAIT_ABANDONED);
    int ret = 0;

    HANDLE h = CreateFileW(wtmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD wr = 0;
        BOOL ok = WriteFile(h, data, (DWORD)len, &wr, NULL) && wr == (DWORD)len;
        FlushFileBuffers(h);
        CloseHandle(h);
        if (ok && MoveFileExW(wtmp, wp, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) ret = 1;
        else DeleteFileW(wtmp);
    }
    if (owned) ReleaseMutex(mx);
    if (mx) CloseHandle(mx);
    return ret;
}

// =============================== § Chargement (parse 1x) ======================
static int registry_present(void) {
    HKEY k;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, REG_PATH, 0, KEY_READ, &k) == ERROR_SUCCESS) { RegCloseKey(k); return 1; }
    return 0;
}

// Le fichier de reglages existe mais ne se lit pas comme du JSON : on le RENOMME a cote
// (FileComet-UserData.unreadable-AAAAMMJJ-HHMMSS.json), intact, pour que l'utilisateur puisse
// le reparer. Le prochain enregistrement cree alors un fichier neuf au lieu de l'ecraser.
static void set_aside_unreadable(const wchar_t *wp) {
    SYSTEMTIME t; GetLocalTime(&t);
    wchar_t aside[1100];
    const wchar_t *ext = wcsrchr(wp, L'.');
    int stem = ext ? (int)(ext - wp) : (int)wcslen(wp);
    _snwprintf_s(aside, 1100, _TRUNCATE, L"%.*ls.unreadable-%04u%02u%02u-%02u%02u%02u.json", stem, wp,
                 t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    if (MoveFileExW(wp, aside, MOVEFILE_WRITE_THROUGH)) {
        g_ud_notice = UD_NOTICE_SET_ASIDE;
        WideCharToMultiByte(CP_UTF8, 0, aside, -1, g_ud_notice_path, sizeof(g_ud_notice_path), NULL, NULL);
        LOG("reglages : fichier illisible mis de cote -> %s", g_ud_notice_path);
    } else {
        // Impossible de le deplacer : on n'y touche pas du tout, et rien ne sera ecrit.
        g_save_blocked = 1;
        g_ud_notice = UD_NOTICE_LOCKED;
        snprintf(g_ud_notice_path, sizeof(g_ud_notice_path), "%s", settings_path());
        LOG("reglages : fichier illisible, deplacement refuse (err %lu) -> enregistrement suspendu", GetLastError());
    }
}

static void settings_ensure_loaded(void) {
    if (g_sloaded) return;
    g_sloaded = 1;
    int len = 0;
    const char *path = settings_path();
    wchar_t wp[1024];
    MultiByteToWideChar(CP_UTF8, 0, path, -1, wp, 1024);
    WIN32_FILE_ATTRIBUTE_DATA fa;
    int exists = GetFileAttributesExW(wp, GetFileExInfoStandard, &fa) &&
                 !(fa.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
    int nonempty = exists && (fa.nFileSizeHigh || fa.nFileSizeLow);
    char *txt = read_all(path, &len);
    if (txt) {
        g_sarena = arena_create(8 * 1024 * 1024);
        g_sarena_made = 1;
        g_sroot = json_parse(&g_sarena, txt, len);
        free(txt);
        if (!g_sroot && nonempty) set_aside_unreadable(wp);
    } else if (nonempty) {
        // Present, non vide, mais pas lisible (verrouille par un autre programme, trop gros...) :
        // les defauts ne doivent pas le remplacer.
        g_save_blocked = 1;
        g_ud_notice = UD_NOTICE_LOCKED;
        snprintf(g_ud_notice_path, sizeof(g_ud_notice_path), "%s", path);
        LOG("reglages : fichier present mais illisible (err %lu) -> enregistrement suspendu", GetLastError());
    }
    if (!g_sroot) g_migrate = registry_present();   // pas de JSON valide -> migration unique
}

int settings_take_notice(char *path, int cap) {
    int k = g_ud_notice;
    if (k && path && cap > 0) snprintf(path, (size_t)cap, "%s", g_ud_notice_path);
    g_ud_notice = UD_NOTICE_NONE;
    return k;
}

// Dossier a ouvrir au demarrage quand on NE restaure PAS la session precedente.
// Repli sur C:\ (le defaut historique) si le dossier personnel est introuvable.
static void startup_dir(char *out, int cap) {
    if (g_startup == STARTUP_THISPC) { snprintf(out, (size_t)cap, "%s", THISPC_PATH); return; }
    if (g_startup == STARTUP_HOME) {
        PWSTR w = NULL;
        if (SHGetKnownFolderPath(&FOLDERID_Profile, 0, NULL, &w) == S_OK && w) {
            int ok = WideCharToMultiByte(CP_UTF8, 0, w, -1, out, cap, NULL, NULL) > 0;
            CoTaskMemFree(w);
            if (ok) return;
        }
    }
    snprintf(out, (size_t)cap, "C:\\");
}

// =============================== § Layout (arbre) =============================
static void save_node_json(JsonW *w, PaneNode *n) {
    json_w_obj_begin(w);
    if (n->kind == NODE_LEAF) {
        json_w_kv_str(w, "kind", "leaf");
        json_w_kv_int(w, "active", n->active);
        json_w_key(w, "tabs");
        json_w_arr_begin(w);
        // Un onglet sans nom reste une simple chaine : un fichier ecrit par cette version se
        // relit tel quel par les precedentes tant qu'aucun onglet n'est nomme.
        for (int i = 0; i < n->ntabs; i++) {
            const Pane *tp = &g_tabs[n->tabs[i]];
            if (!tp->tab_name[0]) { json_w_str(w, tp->dir); continue; }
            json_w_obj_begin(w);
            json_w_kv_str(w, "dir", tp->dir);
            json_w_kv_str(w, "name", tp->tab_name);
            json_w_kv_str(w, "root", tp->tab_name_root);
            json_w_obj_end(w);
        }
        json_w_arr_end(w);
    } else {
        json_w_kv_str(w, "kind", "split");
        json_w_kv_int(w, "dir", (n->dir == SPLIT_H) ? 1 : 0);
        json_w_kv_num(w, "ratio", n->ratio);
        json_w_key(w, "a"); save_node_json(w, n->a);
        json_w_key(w, "b"); save_node_json(w, n->b);
    }
    json_w_obj_end(w);
}

static PaneNode *load_node_json(JsonValue *o) {
    if (!o || o->type != JSON_OBJ) return NULL;
    PaneNode *n = node_alloc();
    if (!n) return NULL;
    const char *kind = json_get_str(o, "kind", "leaf");
    if (strcmp(kind, "split") == 0) {
        n->kind  = NODE_SPLIT;
        n->dir   = json_get_int(o, "dir", 0) ? SPLIT_H : SPLIT_V;
        n->ratio = (float)json_get_num(o, "ratio", 0.5);
        if (n->ratio < 0.1f || n->ratio > 0.9f) n->ratio = 0.5f;
        n->a = load_node_json(json_obj_get(o, "a"));
        n->b = load_node_json(json_obj_get(o, "b"));
        if (!n->a || !n->b) { node_free(n); return NULL; }
        n->a->parent = n; n->b->parent = n;
    } else {
        n->kind = NODE_LEAF;
        JsonValue *tabs = json_obj_get(o, "tabs");
        int tc = json_arr_count(tabs);
        for (int i = 0; i < tc && n->ntabs < MAX_TABS; i++) {
            // Chaine = ancien format (et onglet sans nom) ; objet = onglet nomme.
            JsonValue *el = json_arr_at(tabs, i);
            const char *d = json_str(el, NULL);
            const char *nm = NULL, *root = NULL;
            if (!d && el && el->type == JSON_OBJ) {
                d    = json_get_str(el, "dir", NULL);
                nm   = json_get_str(el, "name", NULL);
                root = json_get_str(el, "root", NULL);
            }
            if (d && d[0]) {
                int t = tab_alloc(d);
                if (t < 0) continue;
                n->tabs[n->ntabs++] = t;
                if (nm && nm[0] && root && root[0]) {
                    snprintf(g_tabs[t].tab_name, sizeof(g_tabs[t].tab_name), "%s", nm);
                    snprintf(g_tabs[t].tab_name_root, sizeof(g_tabs[t].tab_name_root), "%s", root);
                }
            }
        }
        if (n->ntabs == 0) { int t = tab_alloc("C:\\"); if (t >= 0) n->tabs[n->ntabs++] = t; }
        int act = json_get_int(o, "active", 0);
        n->active = (act < n->ntabs) ? act : 0;
    }
    return n;
}

// Feuille dont l'onglet actif affiche `dir` (pour restaurer le focus apres chargement).
static PaneNode *leaf_with_active_dir(PaneNode *n, const char *dir) {
    if (!n) return NULL;
    if (n->kind == NODE_LEAF)
        return (n->ntabs > 0 && strcmp(g_tabs[n->tabs[n->active]].dir, dir) == 0) ? n : NULL;
    PaneNode *r = leaf_with_active_dir(n->a, dir);
    return r ? r : leaf_with_active_dir(n->b, dir);
}

// =============================== § Migration registre (1x) ====================
// Ancien lecteur de layout au registre, conserve UNIQUEMENT pour migrer les utilisateurs
// existants au 1er lancement post-JSON.
static PaneNode *reg_load_node(HKEY parent, const char *name) {
    HKEY k;
    if (RegOpenKeyExA(parent, name, 0, KEY_READ, &k) != ERROR_SUCCESS) return NULL;
    DWORD kind = 0, sz = sizeof(DWORD);
    RegQueryValueExA(k, "Kind", NULL, NULL, (BYTE *)&kind, &sz);
    PaneNode *n = node_alloc();
    if (!n) { RegCloseKey(k); return NULL; }
    if (kind == 0) {
        n->kind = NODE_LEAF;
        DWORD act = 0; sz = sizeof(DWORD);
        RegQueryValueExA(k, "Active", NULL, NULL, (BYTE *)&act, &sz);
        char buf[MAX_TABS * 1024 + 2];
        DWORD type = 0, blen = sizeof(buf);
        if (RegQueryValueExA(k, "Tabs", NULL, &type, (BYTE *)buf, &blen) == ERROR_SUCCESS && type == REG_MULTI_SZ) {
            const char *s = buf;
            while (*s && n->ntabs < MAX_TABS) { int t = tab_alloc(s); if (t >= 0) n->tabs[n->ntabs++] = t; s += strlen(s) + 1; }
        }
        if (n->ntabs == 0) { int t = tab_alloc("C:\\"); if (t >= 0) n->tabs[n->ntabs++] = t; }
        n->active = ((int)act < n->ntabs) ? (int)act : 0;
    } else {
        n->kind = NODE_SPLIT;
        DWORD dir = 0, ratio = 5000; sz = sizeof(DWORD);
        RegQueryValueExA(k, "Dir", NULL, NULL, (BYTE *)&dir, &sz);
        sz = sizeof(DWORD);
        RegQueryValueExA(k, "Ratio", NULL, NULL, (BYTE *)&ratio, &sz);
        n->dir = dir ? SPLIT_H : SPLIT_V;
        n->ratio = (float)ratio / 10000.0f;
        if (n->ratio < 0.1f || n->ratio > 0.9f) n->ratio = 0.5f;
        n->a = reg_load_node(k, "A");
        n->b = reg_load_node(k, "B");
        if (!n->a || !n->b) { RegCloseKey(k); node_free(n); return NULL; }
        n->a->parent = n; n->b->parent = n;
    }
    RegCloseKey(k);
    return n;
}

// =============================== § API publique ==============================
int settings_get_lang(void) {
    settings_ensure_loaded();
    if (g_sroot) {
        JsonValue *l = json_obj_get(g_sroot, "lang");
        if (l && l->type == JSON_NUM) return json_int(l, -1);
        return -1;
    }
    if (g_migrate) {
        HKEY k;
        if (RegOpenKeyExA(HKEY_CURRENT_USER, REG_PATH, 0, KEY_READ, &k) == ERROR_SUCCESS) {
            DWORD lang = 0, sz = sizeof(lang);
            int got = (RegQueryValueExA(k, "Lang", NULL, NULL, (BYTE *)&lang, &sz) == ERROR_SUCCESS);
            RegCloseKey(k);
            if (got) return (int)lang;
        }
    }
    return -1;
}

void settings_load(void) {
    settings_ensure_loaded();
    // Le menu d'un element part TOUJOURS de sa disposition par defaut : un fichier absent, ou
    // ecrit par une version d'avant la personnalisation, donne le menu complet.
    ctxl_default(&g_ctxl);

    // --- Source JSON ---
    if (g_sroot) {
        int th = json_get_int(g_sroot, "theme", -1);
        if (th >= 0 && th < g_theme_count) g_theme_idx = th;
        g_anim_enabled = json_get_int(g_sroot, "animations", 1);   // animations UI (defaut: ON)
        g_attach_existing = json_get_int(g_sroot, "attach_existing", 1);   // defaut: ON
        // Defaut = SIDEBAR_W_DEFAULT (main.c), qui est deja dans g_sidebar_w : on ne le reecrit
        // pas ici, sans quoi le changer d'un cote laisserait l'autre en arriere.
        {
            int def = (int)g_sidebar_w;
            int w0  = json_get_int(g_sroot, "sidebar_w", def);
            // La largeur est ecrite a CHAQUE enregistrement, meme si l'utilisateur n'y a jamais
            // touche : un nouveau defaut ne toucherait donc jamais personne. Une valeur egale a
            // l'ANCIEN defaut se lit comme "jamais choisie" et cede la place au nouveau. Le cas
            // ne se presente qu'une fois -- des qu'on tire la barre, la valeur cesse d'etre 180.
            if (w0 == 180) w0 = def;
            g_sidebar_w = (float)w0;
        }
        if (g_sidebar_w < 120.0f) g_sidebar_w = 120.0f;
        if (g_sidebar_w > 520.0f) g_sidebar_w = 520.0f;
        g_font_delta   = json_get_int(g_sroot, "font_delta", 0);    // taille de police UI (delta px)
        if (g_font_delta < -3) g_font_delta = -3;
        if (g_font_delta >  6) g_font_delta =  6;
        g_vsync_on     = json_get_int(g_sroot, "vsync", 1);         // vsync (defaut: ON)
        g_recents_track = json_get_int(g_sroot, "recents_track", 1); // suivi des recents (defaut: ON)
        g_recents_show  = json_get_int(g_sroot, "recents_show", 1) ? 1 : 0;
        g_recents_shown = json_get_int(g_sroot, "recents_shown", 12);
        if (g_recents_shown < 1)           g_recents_shown = 1;
        if (g_recents_shown > RECENTS_MAX) g_recents_shown = RECENTS_MAX;
        g_thumbs_on     = json_get_int(g_sroot, "thumbs", 1);        // miniatures (defaut: ON)
        g_fps_cap       = json_get_int(g_sroot, "fps_cap", 0);       // 0 = Auto (suit la dalle)
        // Reglages d'interaction / d'affichage. Les defauts reproduisent le comportement
        // d'avant leur existence : rien ne change pour un utilisateur qui n'y touche pas.
        g_reverse_scroll   = json_get_int(g_sroot, "reverse_scroll", 0);
        g_alt_rows         = json_get_int(g_sroot, "alt_rows", 0);
        g_web_ui           = json_get_int(g_sroot, "ui_web", 0) ? 1 : 0;   // version web
        g_alt_strength     = json_get_int(g_sroot, "alt_strength", 100);
        if (g_alt_strength < 100) g_alt_strength = 100;
        if (g_alt_strength > 800) g_alt_strength = 800;
        g_hover_underline  = json_get_int(g_sroot, "hover_underline", 0);
        g_overscroll       = json_get_int(g_sroot, "overscroll", 0);
        g_miller_col_w     = json_get_int(g_sroot, "miller_col_w", 220);
        if (g_miller_col_w < 120 || g_miller_col_w > 600) g_miller_col_w = 220;
        g_dblclick_parent  = json_get_int(g_sroot, "dblclick_parent", 0);
        g_video_autoplay   = json_get_int(g_sroot, "video_autoplay", 0);
        g_shell_copy       = json_get_int(g_sroot, "shell_copy", 0);
        g_copy_verify      = json_get_int(g_sroot, "copy_verify", 0);
        g_video_muted      = json_get_int(g_sroot, "video_muted", 0);
        g_video_volume     = json_get_int(g_sroot, "video_volume", 100);
        if (g_video_volume < 0 || g_video_volume > 100) g_video_volume = 100;
        g_git_status       = json_get_int(g_sroot, "git_status", 1);
        g_show_checkboxes  = json_get_int(g_sroot, "show_checkboxes", 1);
        g_show_tooltips    = json_get_int(g_sroot, "show_tooltips", 1);
        g_show_hidden      = json_get_int(g_sroot, "show_hidden", 0);
        g_show_system      = json_get_int(g_sroot, "show_system", 0);
        g_show_ext         = json_get_int(g_sroot, "show_ext", 1);
        g_row_spacing      = json_get_int(g_sroot, "row_spacing", 6);
        if (g_row_spacing < 0)  g_row_spacing = 0;      // bornes = celles du pas-a-pas : un JSON
        if (g_row_spacing > 20) g_row_spacing = 20;     // edite a la main ne peut pas casser la vue
        g_inactive_opacity = json_get_int(g_sroot, "inactive_opacity", 60);
        if (g_inactive_opacity < 20)  g_inactive_opacity = 20;
        if (g_inactive_opacity > 100) g_inactive_opacity = 100;
        g_round_corners     = json_get_int(g_sroot, "round_corners", 1);
    g_cleartype         = json_get_int(g_sroot, "cleartype", 0) != 0;
        g_calc_sizes        = json_get_int(g_sroot, "calc_sizes", 0);
        g_calc_ssd          = json_get_int(g_sroot, "calc_ssd", 1);
        g_calc_hdd          = json_get_int(g_sroot, "calc_hdd", 1);
        g_calc_net          = json_get_int(g_sroot, "calc_net", 0);
        g_single_click      = json_get_int(g_sroot, "single_click", 0);
        g_single_click_dirs = json_get_int(g_sroot, "single_click_dirs", 0);
        g_hover_select      = json_get_int(g_sroot, "hover_select", 0);
        // Filtres de la recherche dans le contenu : un bit par choix des tables (grepop.c). Les
        // types ont longtemps ete des exclusions rangees apres les dossiers dans "grep_exclude" :
        // sans "grep_types", on les en deduit.
        {   unsigned ex = (unsigned)json_get_int(g_sroot, "grep_exclude", (int)grepop_pick_default(GREPOP_DIRS));
            int ty = json_get_int(g_sroot, "grep_types", -1);
            g_grepop_pick[GREPOP_DIRS]  = ex & ((1u << g_grepop_pick_n[GREPOP_DIRS]) - 1u);
            g_grepop_pick[GREPOP_TYPES] = ty >= 0 ? (unsigned)ty : grepop_types_from_v1(ex); }
        // Le reste du popup se retrouve tel qu'on l'a laisse : options, portee, masque,
        // phrases deja cherchees, partage liste / apercu, plafond de taille.
        g_grepop_case       = json_get_int(g_sroot, "grep_case", 0) != 0;
        g_grepop_word       = json_get_int(g_sroot, "grep_word", 0) != 0;
        g_grepop_scope      = json_get_int(g_sroot, "grep_scope", GREPOP_SCOPE_TREE);
        if (g_grepop_scope < 0 || g_grepop_scope > GREPOP_SCOPE_SEL) g_grepop_scope = GREPOP_SCOPE_TREE;
        snprintf(g_grepop_mask, sizeof(g_grepop_mask), "%s", json_get_str(g_sroot, "grep_mask", ""));
        {   int sp = json_get_int(g_sroot, "grep_split", 500);   // pour mille
            if (sp < 150 || sp > 850) sp = 500;
            g_grepop_split = (float)sp / 1000.0f;
        }
        g_grepop_pv_open    = json_get_int(g_sroot, "grep_preview", 0) != 0;
        {   // Hors de l'echelle (fichier edite a la main) : le pas juste au-dessus.
            int mb = json_get_int(g_sroot, "grep_max_mb", GREPOP_MAX_MB_DEFAULT), k = 0;
            while (k < g_grepop_max_mb_nsteps - 1 && g_grepop_max_mb_steps[k] < mb) k++;
            g_grepop_max_mb = g_grepop_max_mb_steps[k];
        }
        {   JsonValue *gh = json_obj_get(g_sroot, "grep_history");
            g_grepop_hist_n = 0;
            for (int i = 0, c = json_arr_count(gh); i < c && g_grepop_hist_n < GREPOP_HIST_N; i++) {
                const char *q = json_str(json_arr_at(gh, i), NULL);
                if (q && q[0]) snprintf(g_grepop_hist[g_grepop_hist_n++], GREP_NEEDLE, "%s", q);
            }
        }
        inspector_set_sel_sort(json_get_int(g_sroot, "insp_sel_sort", 0));
        g_inspector_layout  = json_get_int(g_sroot, "inspector_layout", 0);
        if (g_inspector_layout < 0 || g_inspector_layout > 2) g_inspector_layout = 0;
        g_newtab_show       = json_get_int(g_sroot, "newtab_show", 0);
        if (g_newtab_show < 0 || g_newtab_show > 2) g_newtab_show = 0;
        g_breadcrumbs       = json_get_int(g_sroot, "breadcrumbs", 1);
        {   // Famille de police : un nom absent du systeme n'est pas grave, font_init
            // retombe sur la 1re famille disponible.
            const char *fn = json_get_str(g_sroot, "font_name", "Segoe UI");
            snprintf(g_font_name, FONT_FAMILY_MAX, "%s", fn && fn[0] ? fn : "Segoe UI");
        }
        g_startup           = json_get_int(g_sroot, "startup", 0);
        if (g_startup < 0 || g_startup > 2) g_startup = 0;
        g_charkey           = json_get_int(g_sroot, "charkey", 0);
        if (g_charkey < 0 || g_charkey > 2) g_charkey = 0;
        g_compact_paths     = json_get_int(g_sroot, "compact_paths", 0);
        g_sb_follow         = json_get_int(g_sroot, "sidebar_follow", 0);
        g_sys_scheme        = json_get_int(g_sroot, "sys_scheme", 0);
        // Defauts : la palette claire d'origine et la premiere palette sombre. Bornes
        // re-appliquees ici, un index hors table rendrait le theme indefini.
        g_scheme_light      = json_get_int(g_sroot, "scheme_light", 0);
        g_scheme_dark       = json_get_int(g_sroot, "scheme_dark", 1);
        if (g_scheme_light < 0 || g_scheme_light >= g_theme_count) g_scheme_light = 0;
        if (g_scheme_dark  < 0 || g_scheme_dark  >= g_theme_count) g_scheme_dark  = (g_theme_count > 1) ? 1 : 0;
        {   // Colonnes (ordre + visibilite) ; absent -> on garde cols_default().
            JsonValue *cols = json_obj_get(g_sroot, "columns");
            int cn = json_arr_count(cols);
            if (cn > 0) {
                // Colonnes reperees par CLE ("type", "totalitems"...) et non par l'entier de
                // l'enum : une cle inconnue (colonne retiree d'une version a l'autre) est
                // simplement ignoree, au lieu de decaler toute la configuration.
                ColId ids[COL_COUNT]; unsigned char vis[COL_COUNT]; int m = 0;
                for (int i = 0; i < cn && m < COL_COUNT; i++) {
                    JsonValue *e = json_arr_at(cols, i);
                    const char *key = json_get_str(e, "col", NULL);
                    ColId id = col_from_key(key);
                    if (id >= COL_COUNT) continue;          // cle absente ou obsolete
                    ids[m] = id;
                    vis[m] = (unsigned char)json_get_int(e, "visible", 1);
                    m++;
                }
                if (m > 0) cols_apply_saved(ids, vis, m);
            }
        }

        // Menu d'un element : trois zones (barre d'icones, menu, "Plus") de cles stables, les
        // entrees masquees, et les libelles d'entrees de Windows masques. Une cle inconnue est
        // ignoree ; une entree absente (ajoutee depuis) reprend sa place par defaut.
        {
            JsonValue *cm = json_obj_get(g_sroot, "ctxmenu");
            if (cm && cm->type == JSON_OBJ) {
                static const char *const zk[CZ_COUNT] = { "strip", "menu", "more" };
                CtxLayout L;
                memset(&L, 0, sizeof(L));
                for (int z = 0; z < CZ_COUNT; z++) {
                    JsonValue *a = json_obj_get(cm, zk[z]);
                    for (int i = 0, c = json_arr_count(a); i < c && L.n[z] < CTXL_SLOTS; i++) {
                        int e = ctxl_from_key(json_str(json_arr_at(a, i), NULL));
                        if (e >= CE_SEP) L.slot[z][L.n[z]++] = (signed char)e;
                    }
                }
                JsonValue *hd = json_obj_get(cm, "hidden");
                for (int i = 0, c = json_arr_count(hd); i < c; i++)
                    ctxl_set_hidden(&L, ctxl_from_key(json_str(json_arr_at(hd, i), NULL)), 1);
                JsonValue *sh = json_obj_get(cm, "shell_hidden");
                for (int i = 0, c = json_arr_count(sh); i < c; i++)
                    ctxl_shell_set_hidden(&L, json_str(json_arr_at(sh, i), NULL), 1);
                ctxl_normalize(&L);
                g_ctxl = L;
            }
        }
        // Place a reserver aux entrees de Windows (cf. MenuShape). De la plus ancienne a la plus
        // recente : chacune se range en tete.
        {
            JsonValue *a = json_obj_get(g_sroot, "menu_shapes");
            for (int i = json_arr_count(a) - 1; i >= 0; i--) {
                JsonValue *o = json_arr_at(a, i);
                MenuShape m;
                memset(&m, 0, sizeof(m));
                snprintf(m.key, sizeof(m.key), "%s", json_get_str(o, "key", ""));
                m.n        = json_get_int(o, "n", 0);
                m.seps     = strtoull(json_get_str(o, "seps", "0"), NULL, 16);
                m.openwith = json_get_int(o, "openwith", 0);
                m.w        = (float)json_get_num(o, "w", 0.0);
                menu_shape_put(&m);
            }
        }

        // Raccourcis remappes : surcharge le (mods,vk) EFFECTIF de g_commands, par id stable.
        {
            JsonValue *sc = json_obj_get(g_sroot, "shortcuts");
            for (int i = 0, c = json_arr_count(sc); i < c; i++) {
                JsonValue *o = json_arr_at(sc, i);
                const char *id = json_get_str(o, "id", NULL);
                if (!id) continue;
                for (int k = 0; k < command_count(); k++)
                    if (strcmp(g_commands[k].id, id) == 0) {
                        int m = json_get_int(o, "mods", g_commands[k].mods);
                        int v = json_get_int(o, "vk",   g_commands[k].vk);
                        // Un ancien defaut d'usine n'est pas un choix : le nouveau s'applique.
                        if (!command_legacy_default(id, m, v)) { g_commands[k].mods = m; g_commands[k].vk = v; }
                        break;
                    }
            }
        }

        // Gestes de souris : la cle, si elle existe, fait foi -- un geste vide reste vide.
        {
            JsonValue *mb = json_obj_get(g_sroot, "mouse");
            if (mb) {
                mousebind_clear();
                for (int i = 0, c = json_arr_count(mb); i < c; i++) {
                    JsonValue *o = json_arr_at(mb, i);
                    int k = mousebind_add(mousebind_gesture(json_get_str(o, "gesture", NULL)),
                                          json_get_int(o, "mods", 0) & (MODK_CTRL | MODK_SHIFT | MODK_ALT));
                    const char *cmd = json_get_str(o, "cmd", "");
                    if (k >= 0) snprintf(g_mousebinds[k].cmd, sizeof(g_mousebinds[k].cmd), "%s", cmd ? cmd : "");
                }
            }
        }

        // Reglage "Au demarrage" : seul le mode "derniere session" restaure la disposition
        // enregistree. Sur les autres, on laisse g_root NUL et on retombe volontairement sur
        // le bloc par defaut plus bas, qui ouvre UN onglet sur le dossier voulu. Le layout
        // continue d'etre SAUVEGARDE dans tous les cas : rebasculer sur "derniere session"
        // doit retrouver la disposition, pas une page blanche.
        // Collections, AVANT la disposition. Restaurer un onglet, c'est lancer son scan -- et le
        // scan d'une collection emporte une copie de ses membres. Chargees apres, elles seraient
        // vides au moment ou l'onglet les demande, et la collection s'ouvrirait deserte au
        // demarrage alors que le fichier les contient bien.
        // Le NUMERO est repris tel quel : c'est lui que les adresses "::col:<id>" rangees dans les
        // onglets et l'historique de session designent.
        {   JsonValue *co = json_obj_get(g_sroot, "collections");
            for (int i = 0, c = json_arr_count(co); i < c; i++) {
                JsonValue *e = json_arr_at(co, i);
                int id = json_get_int(e, "id", 0);
                if (id <= 0) continue;
                col_load_add(id, json_get_str(e, "name", ""),
                             (unsigned)json_get_int(e, "rgb", 0) & 0xFFFFFFu);   // 0 = pas encore de couleur
                JsonValue *it = json_obj_get(e, "items");
                for (int k = 0, n = json_arr_count(it); k < n; k++) {
                    const char *pp = json_str(json_arr_at(it, k), NULL);
                    if (pp && pp[0]) col_add(id, pp);
                }
            }
        }

        if (g_startup == STARTUP_LAST_SESSION)
            g_root = load_node_json(json_obj_get(g_sroot, "layout"));

        // Marque-pages (liste vide au demarrage -> bookmark_toggle ajoute).
        // Vues retenues par dossier. Relues AVANT que le premier scan ne s'applique, sans quoi un
        // onglet restaure atterrirait avec les reglages courants au lieu des siens.
        JsonValue *lv = json_obj_get(g_sroot, "lockedviews");
        for (int i = 0, c = json_arr_count(lv); i < c; i++) {
            JsonValue *e = json_arr_at(lv, i);
            const char *p = json_get_str(e, "path", NULL);
            if (!p || !p[0]) continue;
            FolderView v;
            v.sort_col   = json_get_int(e, "sort_col",   0);
            v.sort_desc  = json_get_int(e, "sort_desc",  0);
            v.dir_order  = json_get_int(e, "dir_order",  0);
            v.view_mode  = json_get_int(e, "view_mode",  0);
            v.view_zoom  = json_get_int(e, "view_zoom",  0);
            v.group_date = json_get_int(e, "group_date", 0);
            v.treemap    = json_get_int(e, "treemap",    0);
            v.miller     = json_get_int(e, "miller",     0);
            // Les reglages d'avant la portee valent "ce dossier seul" : c'est ce qu'ils
            // faisaient, et le defaut ne doit pas les etendre a une descendance a leur insu.
            v.scope      = json_get_int(e, "scope",      FV_SCOPE_FOLDER);
            folderview_set(p, &v);
        }

        // Reglages par DEFAUT ("Mettre par defaut").
        {
            JsonValue *dv = json_obj_get(g_sroot, "defaultview");
            if (dv && dv->type == JSON_OBJ) {
                g_fv_default.path[0]  = 0;
                g_fv_default.scope    = FV_SCOPE_FOLDER;
                g_fv_default.sort_col   = json_get_int(dv, "sort_col",   0);
                g_fv_default.sort_desc  = json_get_int(dv, "sort_desc",  0);
                g_fv_default.dir_order  = json_get_int(dv, "dir_order",  0);
                g_fv_default.view_mode  = json_get_int(dv, "view_mode",  0);
                g_fv_default.view_zoom  = json_get_int(dv, "view_zoom",  0);
                g_fv_default.group_date = json_get_int(dv, "group_date", 0);
                g_fv_default.treemap    = json_get_int(dv, "treemap",    0);
                g_fv_default.miller     = json_get_int(dv, "miller",     0);
                g_fv_default_on = 1;
            }
        }

        // Ordres manuels. Relus AVANT le premier scan, comme les vues retenues : un onglet
        // restaure doit s'afficher range du premier coup, pas se reordonner sous les yeux.
        JsonValue *io = json_obj_get(g_sroot, "itemorders");
        for (int i = 0, c = json_arr_count(io); i < c; i++) {
            JsonValue *e  = json_arr_at(io, i);
            const char *p = json_get_str(e, "path", NULL);
            JsonValue *na = json_obj_get(e, "names");
            int n = json_arr_count(na);
            if (!p || !p[0] || n <= 0) continue;
            const char **names = (const char **)malloc(sizeof(char *) * (size_t)n);
            if (!names) continue;
            int w2 = 0;
            for (int k = 0; k < n; k++) {
                const char *nm = json_str(json_arr_at(na, k), NULL);
                if (nm && nm[0]) names[w2++] = nm;
            }
            itemorder_set(p, names, w2);
            free(names);
        }

        // Couleurs de reperage.
        JsonValue *lc = json_obj_get(g_sroot, "labelcolors");
        for (int i = 0, c = json_arr_count(lc); i < c; i++) {
            JsonValue *e = json_arr_at(lc, i);
            const char *p = json_get_str(e, "path", NULL);
            int rgb = json_get_int(e, "rgb", 0);
            if (p && p[0] && rgb) labelcolor_set(p, 0xFF000000u | ((unsigned)rgb & 0xFFFFFFu));
        }

        JsonValue *bm = json_obj_get(g_sroot, "bookmarks");
        for (int i = 0, c = json_arr_count(bm); i < c; i++) {
            const char *p = json_get_str(json_arr_at(bm, i), "path", NULL);
            if (p && p[0]) bookmark_toggle(p);
        }
        // Emplacements reseau saisis a la main (netloc_add revalide : un fichier edite a la
        // main ne peut pas injecter une entree bancale dans la barre laterale).
        JsonValue *nl = json_obj_get(g_sroot, "netlocations");
        for (int i = 0, c = json_arr_count(nl); i < c; i++) {
            const char *p = json_get_str(json_arr_at(nl, i), "path", NULL);
            if (p && p[0]) netloc_add(p);
        }
        // Arbre de la barre laterale : les branches depliees a la main.
        JsonValue *st = json_obj_get(g_sroot, "sidebar_tree");
        for (int i = 0, c = json_arr_count(st); i < c; i++) sbt_hand_load(json_str(json_arr_at(st, i), NULL));
        // Recents (ordre du fichier = plus recent en tete).
        JsonValue *rc = json_obj_get(g_sroot, "recents");
        for (int i = 0, c = json_arr_count(rc); i < c; i++) {
            const char *p = json_str(json_arr_at(rc, i), NULL);
            if (p && p[0]) recents_load_append(p);
        }

        if (g_root) {
            const char *focus = json_get_str(g_sroot, "focus", "");
            g_focus_leaf = focus[0] ? leaf_with_active_dir(g_root, focus) : NULL;
            if (!g_focus_leaf) g_focus_leaf = leftmost_leaf(g_root);
            g_active = g_focus_leaf->tabs[g_focus_leaf->active];
            P = &g_tabs[g_active];
            return;
        }
    }
    // --- Migration registre (1er lancement post-JSON) ---
    else if (g_migrate) {
        HKEY root;
        if (RegOpenKeyExA(HKEY_CURRENT_USER, REG_PATH, 0, KEY_READ, &root) == ERROR_SUCCESS) {
            DWORD th = 0, sz = sizeof(DWORD);
            if (RegQueryValueExA(root, "Theme", NULL, NULL, (BYTE *)&th, &sz) == ERROR_SUCCESS && (int)th < g_theme_count)
                g_theme_idx = (int)th;
            char focus[1024] = ""; DWORD fsz = sizeof(focus);
            RegQueryValueExA(root, "Focus", NULL, NULL, (BYTE *)focus, &fsz);
            g_root = reg_load_node(root, "Layout");
            RegCloseKey(root);
            if (g_root) {
                g_focus_leaf = focus[0] ? leaf_with_active_dir(g_root, focus) : NULL;
                if (!g_focus_leaf) g_focus_leaf = leftmost_leaf(g_root);
                g_active = g_focus_leaf->tabs[g_focus_leaf->active];
                P = &g_tabs[g_active];
                return;
            }
        }
    }

    // --- Defaut : un panneau, un onglet sur le dossier de demarrage ---
    char sd[1024];
    startup_dir(sd, (int)sizeof(sd));
    int t0 = tab_alloc(sd);
    g_root = node_alloc();
    g_root->kind = NODE_LEAF; g_root->ntabs = 1; g_root->tabs[0] = t0; g_root->active = 0;
    g_focus_leaf = g_root; g_active = t0; P = &g_tabs[t0];
}

void restore_window(HWND hwnd) {
    settings_ensure_loaded();
    // rc n'est LUE que si have vaut 1, et have ne passe a 1 qu'apres l'avoir remplie -- mais
    // cette correlation, seul un lecteur la voit. L'initialiser la rend l'invariant inutile.
    RECT rc = { 0 }; int have = 0, wmax = 0;

    if (g_sroot) {
        JsonValue *win = json_obj_get(g_sroot, "window");
        if (win && win->type == JSON_OBJ) {
            int x = json_get_int(win, "x", 0), y = json_get_int(win, "y", 0);
            int ww = json_get_int(win, "w", 0), hh = json_get_int(win, "h", 0);
            if (ww > 0 && hh > 0) {
                rc.left = x; rc.top = y; rc.right = x + ww; rc.bottom = y + hh;
                wmax = json_get_bool(win, "max", 0);
                have = 1;
            }
        }
    } else if (g_migrate) {
        HKEY k;
        if (RegOpenKeyExA(HKEY_CURRENT_USER, REG_PATH, 0, KEY_READ, &k) == ERROR_SUCCESS) {
            DWORD sz = sizeof(rc), m = 0, msz = sizeof(m);
            if (RegQueryValueExA(k, "WinRect", NULL, NULL, (BYTE *)&rc, &sz) == ERROR_SUCCESS && sz == sizeof(rc)) {
                RegQueryValueExA(k, "WinMax", NULL, NULL, (BYTE *)&m, &msz);
                wmax = (int)m; have = 1;
            }
            RegCloseKey(k);
        }
    }

    // Lance "sans activer" (STARTUPINFO, ex. `start` d'un script, un lanceur de tests) : la
    // fenetre se montre SANS prendre le focus a la fenetre ou l'utilisateur est en train de
    // taper. Windows n'applique pas cette demande tout seul a SetWindowPlacement. Maximiser
    // active toujours : dans ce cas la fenetre s'ouvre a sa taille normale.
    STARTUPINFOW si; GetStartupInfoW(&si);
    int noact = (si.dwFlags & STARTF_USESHOWWINDOW) &&
                (si.wShowWindow == SW_SHOWNOACTIVATE || si.wShowWindow == SW_SHOWNA);
    if (have) {
        WINDOWPLACEMENT wp; memset(&wp, 0, sizeof(wp));
        wp.length = sizeof(wp);
        wp.rcNormalPosition = rc;
        wp.showCmd = noact ? SW_SHOWNOACTIVATE : wmax ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL;
        SetWindowPlacement(hwnd, &wp);   // positionne ET affiche (clampe a un ecran valide)
        return;
    }
    ShowWindow(hwnd, noact ? SW_SHOWNOACTIVATE : SW_SHOW);
}

void settings_set_path(const char *path_utf8) {
    snprintf(g_spath, sizeof(g_spath), "%s", path_utf8 ? path_utf8 : "");
}

void settings_save(HWND hwnd) {
    settings_save_json(hwnd);
    size_cache_save();   // tailles de dossiers (fichier separe)
}

int settings_save_json(HWND hwnd) {
    if (g_save_blocked) return 0;   // fichier illisible laisse intact (cf. settings_ensure_loaded)
    int ok = 0;
    JsonW w; json_w_init(&w);
    json_w_obj_begin(&w);

    json_w_kv_int(&w, "theme", g_theme_idx);
    // "lang" n'est ecrit QUE si l'utilisateur a choisi. Tant qu'il ne l'a pas fait, la cle
    // reste absente et l'application repart de la langue de Windows a chaque lancement.
    if (g_lang_explicit) json_w_kv_int(&w, "lang", (int)i18n_get_lang());
    json_w_kv_int(&w, "animations", g_anim_enabled);
    json_w_kv_int(&w, "attach_existing", g_attach_existing);
    json_w_kv_int(&w, "sidebar_w", (int)(g_sidebar_w + 0.5f));
    json_w_kv_int(&w, "font_delta", g_font_delta);
    json_w_kv_int(&w, "vsync", g_vsync_on);
    json_w_kv_int(&w, "recents_track", g_recents_track);
    json_w_kv_int(&w, "recents_show", g_recents_show);
    json_w_kv_int(&w, "recents_shown", g_recents_shown);
    json_w_kv_int(&w, "thumbs", g_thumbs_on);
    json_w_kv_int(&w, "fps_cap", g_fps_cap);
    json_w_kv_int(&w, "reverse_scroll", g_reverse_scroll);
    json_w_kv_int(&w, "alt_rows", g_alt_rows);
    json_w_kv_int(&w, "ui_web", g_web_ui);
    json_w_kv_int(&w, "alt_strength", g_alt_strength);
    json_w_kv_int(&w, "hover_underline", g_hover_underline);
    json_w_kv_int(&w, "overscroll", g_overscroll);
    json_w_kv_int(&w, "miller_col_w", g_miller_col_w);
    json_w_kv_int(&w, "dblclick_parent", g_dblclick_parent);
    json_w_kv_int(&w, "video_autoplay", g_video_autoplay);
    json_w_kv_int(&w, "shell_copy", g_shell_copy);
    json_w_kv_int(&w, "copy_verify", g_copy_verify);
    json_w_kv_int(&w, "video_muted", g_video_muted);
    json_w_kv_int(&w, "video_volume", g_video_volume);
    json_w_kv_int(&w, "git_status", g_git_status);
    json_w_kv_int(&w, "show_checkboxes", g_show_checkboxes);
    json_w_kv_int(&w, "show_tooltips", g_show_tooltips);
    json_w_kv_int(&w, "show_hidden", g_show_hidden);
    json_w_kv_int(&w, "show_system", g_show_system);
    json_w_kv_int(&w, "show_ext", g_show_ext);
    json_w_kv_int(&w, "row_spacing", g_row_spacing);
    json_w_kv_int(&w, "inactive_opacity", g_inactive_opacity);
    json_w_kv_int(&w, "round_corners", g_round_corners);
    json_w_kv_int(&w, "cleartype", g_cleartype);
    json_w_kv_int(&w, "calc_sizes", g_calc_sizes);
    json_w_kv_int(&w, "calc_ssd", g_calc_ssd);
    json_w_kv_int(&w, "calc_hdd", g_calc_hdd);
    json_w_kv_int(&w, "calc_net", g_calc_net);
    json_w_kv_int(&w, "single_click", g_single_click);
    json_w_kv_int(&w, "single_click_dirs", g_single_click_dirs);
    json_w_kv_int(&w, "hover_select", g_hover_select);
    json_w_kv_int(&w, "grep_exclude", (int)g_grepop_pick[GREPOP_DIRS]);
    json_w_kv_int(&w, "grep_types", (int)g_grepop_pick[GREPOP_TYPES]);
    json_w_kv_int(&w, "grep_case", g_grepop_case);
    json_w_kv_int(&w, "grep_word", g_grepop_word);
    json_w_kv_int(&w, "grep_scope", g_grepop_scope);
    json_w_kv_str(&w, "grep_mask", g_grepop_mask);
    json_w_kv_int(&w, "grep_split", (int)(g_grepop_split * 1000.0f + 0.5f));
    json_w_kv_int(&w, "grep_preview", g_grepop_pv_open);
    json_w_kv_int(&w, "grep_max_mb", g_grepop_max_mb);
    json_w_key(&w, "grep_history");
    json_w_arr_begin(&w);
    for (int i = 0; i < g_grepop_hist_n; i++) json_w_str(&w, g_grepop_hist[i]);
    json_w_arr_end(&w);
    json_w_kv_int(&w, "inspector_layout", g_inspector_layout);
    json_w_kv_int(&w, "insp_sel_sort", inspector_sel_sort());
    json_w_kv_int(&w, "newtab_show", g_newtab_show);
    json_w_kv_int(&w, "breadcrumbs", g_breadcrumbs);
    json_w_kv_str(&w, "font_name", g_font_name);
    json_w_kv_int(&w, "startup", g_startup);
    json_w_kv_int(&w, "charkey", g_charkey);
    json_w_kv_int(&w, "compact_paths", g_compact_paths);
    json_w_kv_int(&w, "sidebar_follow", g_sb_follow);
    json_w_kv_int(&w, "sys_scheme", g_sys_scheme);
    json_w_kv_int(&w, "scheme_light", g_scheme_light);
    json_w_kv_int(&w, "scheme_dark", g_scheme_dark);
    json_w_key(&w, "columns");
    json_w_arr_begin(&w);
    for (int i = 0; i < COL_COUNT; i++) {
        json_w_obj_begin(&w);
        json_w_kv_str(&w, "col", col_key(g_cols[i].id));   // cle stable (cf. col_key)
        json_w_kv_int(&w, "visible", g_cols[i].visible);
        json_w_obj_end(&w);
    }
    json_w_arr_end(&w);

    // Menu d'un element (cf. le chargement).
    {
        static const char *const zk[CZ_COUNT] = { "strip", "menu", "more" };
        json_w_key(&w, "ctxmenu");
        json_w_obj_begin(&w);
        for (int z = 0; z < CZ_COUNT; z++) {
            json_w_key(&w, zk[z]);
            json_w_arr_begin(&w);
            for (int i = 0; i < g_ctxl.n[z]; i++) json_w_str(&w, ctxl_key(g_ctxl.slot[z][i]));
            json_w_arr_end(&w);
        }
        json_w_key(&w, "hidden");
        json_w_arr_begin(&w);
        for (int e = 0; e < CE_COUNT; e++) if (ctxl_hidden(&g_ctxl, e)) json_w_str(&w, ctxl_key(e));
        json_w_arr_end(&w);
        json_w_key(&w, "shell_hidden");
        json_w_arr_begin(&w);
        for (int i = 0; i < g_ctxl.nshell; i++) json_w_str(&w, g_ctxl.shell_hidden[i]);
        json_w_arr_end(&w);
        json_w_obj_end(&w);
    }
    json_w_key(&w, "menu_shapes");
    json_w_arr_begin(&w);
    for (int i = 0; i < menu_shape_count(); i++) {
        const MenuShape *m = menu_shape_at(i);
        char hex[20];
        snprintf(hex, sizeof(hex), "%llx", m->seps);   // 64 bits : un nombre JSON n'en garde que 53
        json_w_obj_begin(&w);
        json_w_kv_str(&w, "key", m->key);
        json_w_kv_int(&w, "n", m->n);
        json_w_kv_str(&w, "seps", hex);
        json_w_kv_int(&w, "openwith", m->openwith);
        json_w_kv_num(&w, "w", m->w);
        json_w_obj_end(&w);
    }
    json_w_arr_end(&w);

    // Vue retenue de chaque dossier (cle "lockedviews" : nom historique, garde pour relire les
    // fichiers existants). Un par dossier, en entier : l'etat doit etre retrouve tel quel.
    json_w_key(&w, "lockedviews");
    json_w_arr_begin(&w);
    for (int i = 0; i < g_fv_n; i++) {
        json_w_obj_begin(&w);
        json_w_kv_str(&w, "path",       g_fv[i].path);
        json_w_kv_int(&w, "sort_col",   g_fv[i].sort_col);
        json_w_kv_int(&w, "sort_desc",  g_fv[i].sort_desc);
        json_w_kv_int(&w, "dir_order",  g_fv[i].dir_order);
        json_w_kv_int(&w, "view_mode",  g_fv[i].view_mode);
        json_w_kv_int(&w, "view_zoom",  g_fv[i].view_zoom);
        json_w_kv_int(&w, "group_date", g_fv[i].group_date);
        json_w_kv_int(&w, "treemap",    g_fv[i].treemap);
        json_w_kv_int(&w, "miller",     g_fv[i].miller);
        json_w_kv_int(&w, "scope",      g_fv[i].scope);
        json_w_obj_end(&w);
    }
    json_w_arr_end(&w);

    // Reglages par DEFAUT. Ecrits seulement s'il y en a : une cle absente veut dire "aucun",
    // et le panneau garde alors la vue qu'il avait en changeant de dossier.
    if (g_fv_default_on) {
        json_w_key(&w, "defaultview");
        json_w_obj_begin(&w);
        json_w_kv_int(&w, "sort_col",   g_fv_default.sort_col);
        json_w_kv_int(&w, "sort_desc",  g_fv_default.sort_desc);
        json_w_kv_int(&w, "dir_order",  g_fv_default.dir_order);
        json_w_kv_int(&w, "view_mode",  g_fv_default.view_mode);
        json_w_kv_int(&w, "view_zoom",  g_fv_default.view_zoom);
        json_w_kv_int(&w, "group_date", g_fv_default.group_date);
        json_w_kv_int(&w, "treemap",    g_fv_default.treemap);
        json_w_kv_int(&w, "miller",     g_fv_default.miller);
        json_w_obj_end(&w);
    }

    // Couleurs de reperage posees sur des elements. On parcourt les emplacements de la table de
    // hachage : les vides rendent NULL, et l'ordre du fichier n'a pas d'importance puisque la
    // relecture reinsere par chemin.
    json_w_key(&w, "labelcolors");
    json_w_arr_begin(&w);
    for (int i = 0, n = labelcolor_slots(); i < n; i++) {
        const char *p = labelcolor_path_at(i);
        if (!p) continue;
        json_w_obj_begin(&w);
        json_w_kv_str(&w, "path", p);
        // RVB seul : l'alpha vaut toujours 0xFF quand une couleur est posee, et l'ecrire ferait
        // deborder le bit de signe -- le fichier porterait des "-2075569" illisibles a l'oeil et
        // dependants du complement a deux a la relecture. 24 bits restent toujours positifs.
        json_w_kv_int(&w, "rgb", (int)(labelcolor_argb_at(i) & 0xFFFFFFu));
        json_w_obj_end(&w);
    }
    json_w_arr_end(&w);

    // Collections. L'ordre du tableau EST celui du panneau, et l'ordre des membres celui dans
    // lequel ils ont ete deposes -- les deux se relisent tels quels, sans tri : ce sont des
    // rangements composes a la main, et rien ne justifie de les recomposer a la place de
    // l'utilisateur.
    json_w_key(&w, "collections");
    json_w_arr_begin(&w);
    for (int i = 0, n = col_count(); i < n; i++) {
        int id = col_id_at(i);
        json_w_obj_begin(&w);
        json_w_kv_int(&w, "id", id);
        json_w_kv_str(&w, "name", col_name(id));
        json_w_kv_int(&w, "rgb", (int)(col_color(id) & 0xFFFFFFu));
        json_w_key(&w, "items");
        json_w_arr_begin(&w);
        for (int k = 0, m = col_item_count(id); k < m; k++) json_w_str(&w, col_item(id, k));
        json_w_arr_end(&w);
        json_w_obj_end(&w);
    }
    json_w_arr_end(&w);

    // Ordre manuel des dossiers ranges a la main. Persiste pour TOUT dossier qui en a un : ces
    // entrees n'existent que parce que l'utilisateur a deplace quelque chose, et un arrangement
    // perdu au redemarrage serait un travail perdu.
    json_w_key(&w, "itemorders");
    json_w_arr_begin(&w);
    for (int i = 0; i < itemorder_dirs(); i++) {
        json_w_obj_begin(&w);
        json_w_kv_str(&w, "path", itemorder_dir_at(i));
        json_w_key(&w, "names");
        json_w_arr_begin(&w);
        for (int k = 0, n = itemorder_count_at(i); k < n; k++) json_w_str(&w, itemorder_name_at(i, k));
        json_w_arr_end(&w);
        json_w_obj_end(&w);
    }
    json_w_arr_end(&w);

    // Raccourcis REMAPPES seulement (cle = id) : un raccourci d'usine n'est pas ecrit, si bien
    // qu'un defaut change dans une version suivante atteint tous ceux qui ne l'avaient pas touche.
    json_w_key(&w, "shortcuts");
    json_w_arr_begin(&w);
    for (int i = 0; i < command_count(); i++) {
        if (command_is_default(i)) continue;
        json_w_obj_begin(&w);
        json_w_kv_str(&w, "id",   g_commands[i].id);
        json_w_kv_int(&w, "mods", g_commands[i].mods);
        json_w_kv_int(&w, "vk",   g_commands[i].vk);
        json_w_obj_end(&w);
    }
    json_w_arr_end(&w);
    json_w_key(&w, "mouse");   // gestes de souris -> id de commande ("" = aucune)
    json_w_arr_begin(&w);
    for (int i = 0; i < g_mousebind_n; i++) {
        json_w_obj_begin(&w);
        json_w_kv_str(&w, "gesture", mousebind_key(g_mousebinds[i].gesture));
        json_w_kv_int(&w, "mods", g_mousebinds[i].mods);
        json_w_kv_str(&w, "cmd", g_mousebinds[i].cmd);
        json_w_obj_end(&w);
    }
    json_w_arr_end(&w);
    json_w_kv_str(&w, "focus", P->dir);

    WINDOWPLACEMENT wp; wp.length = sizeof(wp);
    if (GetWindowPlacement(hwnd, &wp)) {
        RECT r = wp.rcNormalPosition;
        json_w_key(&w, "window");
        json_w_obj_begin(&w);
        json_w_kv_int(&w, "x", r.left);
        json_w_kv_int(&w, "y", r.top);
        json_w_kv_int(&w, "w", r.right - r.left);
        json_w_kv_int(&w, "h", r.bottom - r.top);
        json_w_kv_bool(&w, "max", (wp.showCmd == SW_SHOWMAXIMIZED || wp.showCmd == SW_MAXIMIZE));
        json_w_obj_end(&w);
    }

    json_w_key(&w, "layout");
    save_node_json(&w, g_root);

    json_w_key(&w, "bookmarks");
    json_w_arr_begin(&w);
    for (int i = 0; i < g_bm_n; i++) {
        json_w_obj_begin(&w);
        json_w_kv_str(&w, "path", g_bm[i].path);
        json_w_kv_bool(&w, "thispc", g_bm[i].is_thispc);
        json_w_obj_end(&w);
    }
    json_w_arr_end(&w);

    json_w_key(&w, "netlocations");
    json_w_arr_begin(&w);
    for (int i = 0; i < g_nl_n; i++) {
        json_w_obj_begin(&w);
        json_w_kv_str(&w, "path", g_nl[i].path);
        json_w_obj_end(&w);
    }
    json_w_arr_end(&w);

    json_w_key(&w, "sidebar_tree");   // branches de l'arbre depliees a la main
    json_w_arr_begin(&w);
    for (int i = 0, c = sbt_hand_count(); i < c; i++) json_w_str(&w, sbt_hand_at(i));
    json_w_arr_end(&w);
    json_w_key(&w, "recents");
    json_w_arr_begin(&w);
    for (int i = 0, c = recents_count(); i < c; i++) json_w_str(&w, recents_at(i));
    json_w_arr_end(&w);

    json_w_obj_end(&w);

    // Texte incomplet (memoire refusee en cours d'ecriture) : on garde le fichier precedent
    // plutot que d'enregistrer des reglages tronques, qui se reliraient comme des valeurs par
    // defaut.
    if (w.failed) LOG("reglages : memoire refusee pendant l'ecriture, fichier precedent conserve");
    else {
        // Une fois par session, avant d'ecraser : copie du fichier tel qu'il etait au lancement
        // (FileComet-UserData.bak.json). Un reglage change par erreur se rattrape en la
        // remettant a la place. Une copie a CHAQUE enregistrement ne servirait a rien : la
        // sauvegarde suivante (fenetre deplacee, fermeture) recopierait deja l'erreur.
        if (!g_bak_done) {
            g_bak_done = 1;
            wchar_t wud[1024], wb[1100];
            MultiByteToWideChar(CP_UTF8, 0, settings_path(), -1, wud, 1024);
            const wchar_t *bs = wcsrchr(wud, L'\\');
            int dl = bs ? (int)(bs - wud) + 1 : 0;
            _snwprintf_s(wb, 1100, _TRUNCATE, L"%.*ls%ls", dl, wud, UD_BAKNAME);
            if (GetFileAttributesW(wud) != INVALID_FILE_ATTRIBUTES && !CopyFileW(wud, wb, FALSE))
                LOG("reglages : copie de securite impossible (err %lu)", GetLastError());
        }
        ok = write_atomic(settings_path(), json_w_cstr(&w), w.len);
    }
    json_w_free(&w);
    return ok;
}

// =============================== § Debounce ===================================
void settings_mark_dirty(void) {
    g_dirty_pending = 1;
    g_dirty_since = now_ms();
}

void settings_flush_if_due(HWND hwnd) {
    if (!g_dirty_pending) return;
    if (now_ms() - g_dirty_since < SAVE_DEBOUNCE_MS) return;
    g_dirty_pending = 0;
    settings_save(hwnd);
}
