// Raccourci du menu Demarrer + entree App Paths (Win+R). Cf. startmenu.h.
#define COBJMACROS
#include <windows.h>
#include <shlobj.h>
#include <stdio.h>
#include "startmenu.h"

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "advapi32.lib")

// GUID locaux (uuid.lib pas garanti au link, meme parade que fileactions.c).
static const GUID s_CLSID_ShellLink =
    { 0x00021401, 0x0000, 0x0000, { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
static const GUID s_IID_IShellLinkW =
    { 0x000214F9, 0x0000, 0x0000, { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
static const GUID s_IID_IPersistFile =
    { 0x0000010b, 0x0000, 0x0000, { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
static const GUID s_FOLDERID_Programs =
    { 0xA77F5D77, 0x2E2B, 0x44C3, { 0xA6, 0xA2, 0xAB, 0xA6, 0x01, 0x05, 0x4A, 0x51 } };
static const GUID s_FOLDERID_UserPinned =
    { 0x9E3995AB, 0x1F9C, 0x4F13, { 0xB8, 0x27, 0x48, 0xB2, 0x4B, 0x6C, 0x71, 0x74 } };

// Nom du raccourci = nom affiche dans la recherche de Windows.
#define SM_LNK_NAME L"File Comet.lnk"
// Win+R cherche "<tape>.exe" sous App Paths : cette cle repond a "filecomet" quel que soit le
// nom reel de l'exe (sa valeur par defaut porte le chemin complet).
#define SM_REGKEY   L"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\FileComet.exe"

static int file_exists(const wchar_t *p) {
    DWORD a = GetFileAttributesW(p);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

// Dossier de l'exe (dossier de travail du raccourci, valeur "Path" d'App Paths).
static void dir_of(const wchar_t *exe, wchar_t *out, int cap) {
    _snwprintf_s(out, (size_t)cap, _TRUNCATE, L"%s", exe);
    wchar_t *bs = wcsrchr(out, L'\\');
    if (bs) *bs = 0;
}

static int write_lnk(const wchar_t *lnk, const wchar_t *exe) {
    IShellLinkW *sl = NULL;
    if (FAILED(CoCreateInstance(&s_CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER,
                                &s_IID_IShellLinkW, (void **)&sl)) || !sl) return 0;
    wchar_t dir[MAX_PATH * 2];
    dir_of(exe, dir, (int)(sizeof(dir) / sizeof(dir[0])));
    int ok = SUCCEEDED(IShellLinkW_SetPath(sl, exe)) &&
             SUCCEEDED(IShellLinkW_SetWorkingDirectory(sl, dir)) &&
             SUCCEEDED(IShellLinkW_SetIconLocation(sl, exe, 0));
    if (ok) {
        IPersistFile *pf = NULL;
        ok = SUCCEEDED(IShellLinkW_QueryInterface(sl, &s_IID_IPersistFile, (void **)&pf)) && pf;
        if (ok) { ok = SUCCEEDED(IPersistFile_Save(pf, lnk, TRUE)); IPersistFile_Release(pf); }
    }
    IShellLinkW_Release(sl);
    return ok;
}

static int write_reg(const wchar_t *regkey, const wchar_t *exe) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, regkey, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL) != ERROR_SUCCESS)
        return 0;
    wchar_t dir[MAX_PATH * 2];
    dir_of(exe, dir, (int)(sizeof(dir) / sizeof(dir[0])));
    int ok = RegSetValueExW(k, NULL, 0, REG_SZ, (const BYTE *)exe,
                            (DWORD)((wcslen(exe) + 1) * sizeof(wchar_t))) == ERROR_SUCCESS &&
             RegSetValueExW(k, L"Path", 0, REG_SZ, (const BYTE *)dir,
                            (DWORD)((wcslen(dir) + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
    RegCloseKey(k);
    return ok;
}

int sm_read_target(const wchar_t *lnk, wchar_t *out, int cap) {
    if (cap > 0) out[0] = 0;
    IShellLinkW *sl = NULL;
    if (FAILED(CoCreateInstance(&s_CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER,
                                &s_IID_IShellLinkW, (void **)&sl)) || !sl) return 0;
    int ok = 0;
    IPersistFile *pf = NULL;
    if (SUCCEEDED(IShellLinkW_QueryInterface(sl, &s_IID_IPersistFile, (void **)&pf)) && pf) {
        // SLGP_RAWPATH : le chemin tel qu'enregistre. Pas de Resolve, qui partirait chercher
        // une cible disparue (et pourrait ouvrir une boite de dialogue).
        ok = SUCCEEDED(IPersistFile_Load(pf, lnk, STGM_READ)) &&
             SUCCEEDED(IShellLinkW_GetPath(sl, out, cap, NULL, SLGP_RAWPATH)) && out[0];
        IPersistFile_Release(pf);
    }
    IShellLinkW_Release(sl);
    return ok;
}

// Nom de fichier d'un chemin (apres le dernier '\').
static const wchar_t *base_of(const wchar_t *p) {
    const wchar_t *bs = wcsrchr(p, L'\\');
    return bs ? bs + 1 : p;
}

// Repointe un raccourci EXISTANT sur `exe` si sa cible a disparu et porte le nom de `exe`.
// 1 = repointe.
static int relink_if_moved(const wchar_t *lnk, const wchar_t *exe) {
    IShellLinkW *sl = NULL;
    if (FAILED(CoCreateInstance(&s_CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER,
                                &s_IID_IShellLinkW, (void **)&sl)) || !sl) return 0;
    int done = 0;
    IPersistFile *pf = NULL;
    if (SUCCEEDED(IShellLinkW_QueryInterface(sl, &s_IID_IPersistFile, (void **)&pf)) && pf) {
        wchar_t cur[MAX_PATH * 2]; cur[0] = 0;
        if (SUCCEEDED(IPersistFile_Load(pf, lnk, STGM_READWRITE)) &&
            SUCCEEDED(IShellLinkW_GetPath(sl, cur, MAX_PATH * 2, NULL, SLGP_RAWPATH)) && cur[0] &&
            _wcsicmp(cur, exe) != 0 && _wcsicmp(base_of(cur), base_of(exe)) == 0 && !file_exists(cur)) {
            wchar_t dir[MAX_PATH * 2];
            dir_of(exe, dir, (int)(sizeof(dir) / sizeof(dir[0])));
            done = SUCCEEDED(IShellLinkW_SetPath(sl, exe)) &&
                   SUCCEEDED(IShellLinkW_SetWorkingDirectory(sl, dir)) &&
                   SUCCEEDED(IShellLinkW_SetIconLocation(sl, exe, 0)) &&
                   SUCCEEDED(IPersistFile_Save(pf, lnk, TRUE));
        }
        IPersistFile_Release(pf);
    }
    IShellLinkW_Release(sl);
    return done;
}

int sm_refresh_pins(const wchar_t *dir, const wchar_t *exe) {
    wchar_t pat[MAX_PATH * 2], lnk[MAX_PATH * 2];
    _snwprintf_s(pat, sizeof(pat) / sizeof(pat[0]), _TRUNCATE, L"%s\\*.lnk", dir);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW(pat, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL, 0);
    if (h == INVALID_HANDLE_VALUE) return 0;
    int n = 0;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        _snwprintf_s(lnk, sizeof(lnk) / sizeof(lnk[0]), _TRUNCATE, L"%s\\%s", dir, fd.cFileName);
        n += relink_if_moved(lnk, exe);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return n;
}

int sm_install(const wchar_t *lnk, const wchar_t *regkey, const wchar_t *exe) {
    if (!write_lnk(lnk, exe)) return 0;
    if (!write_reg(regkey, exe)) { DeleteFileW(lnk); return 0; }   // tout ou rien
    return 1;
}

int sm_uninstall(const wchar_t *lnk, const wchar_t *regkey) {
    int ok = 1;
    if (file_exists(lnk) && !DeleteFileW(lnk)) ok = 0;
    LONG r = RegDeleteKeyW(HKEY_CURRENT_USER, regkey);
    if (r != ERROR_SUCCESS && r != ERROR_FILE_NOT_FOUND) ok = 0;
    return ok;
}

int sm_refresh(const wchar_t *lnk, const wchar_t *regkey, const wchar_t *exe) {
    if (!file_exists(lnk)) return 0;
    wchar_t cur[MAX_PATH * 2];
    if (!sm_read_target(lnk, cur, (int)(sizeof(cur) / sizeof(cur[0])))) return 0;
    if (_wcsicmp(cur, exe) == 0 || file_exists(cur)) return 0;
    return sm_install(lnk, regkey, exe);
}

// --- Emplacements reels ---

static int real_lnk(wchar_t *out, int cap) {
    PWSTR dir = NULL;
    if (FAILED(SHGetKnownFolderPath(&s_FOLDERID_Programs, 0, NULL, &dir)) || !dir) return 0;
    int n = _snwprintf_s(out, (size_t)cap, _TRUNCATE, L"%s\\" SM_LNK_NAME, dir);
    CoTaskMemFree(dir);
    return n > 0;
}

static int self_exe(wchar_t *out, int cap) {
    DWORD n = GetModuleFileNameW(NULL, out, (DWORD)cap);
    return n > 0 && n < (DWORD)cap;
}

int startmenu_installed(void) {
    wchar_t lnk[MAX_PATH * 2];
    return real_lnk(lnk, (int)(sizeof(lnk) / sizeof(lnk[0]))) && file_exists(lnk);
}

// Verification de demarrage en cours (fil de fond), NULL sinon.
static HANDLE s_refresh_thread;

int startmenu_set(int on) {
    // La case touchee pendant la verification de demarrage : on la laisse finir d'abord, sinon
    // elle pourrait reecrire le raccourci qu'on est en train de poser ou de retirer.
    if (s_refresh_thread) {
        WaitForSingleObject(s_refresh_thread, 5000);
        CloseHandle(s_refresh_thread);
        s_refresh_thread = NULL;
    }
    wchar_t lnk[MAX_PATH * 2], exe[MAX_PATH * 2];
    if (!real_lnk(lnk, (int)(sizeof(lnk) / sizeof(lnk[0])))) return 0;
    if (!on) return sm_uninstall(lnk, SM_REGKEY);
    if (!self_exe(exe, (int)(sizeof(exe) / sizeof(exe[0])))) return 0;
    return sm_install(lnk, SM_REGKEY, exe);
}

static DWORD WINAPI refresh_thread(void *arg) {
    (void)arg;
    if (FAILED(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED))) return 0;
    wchar_t lnk[MAX_PATH * 2], exe[MAX_PATH * 2];
    if (self_exe(exe, (int)(sizeof(exe) / sizeof(exe[0])))) {
        if (real_lnk(lnk, (int)(sizeof(lnk) / sizeof(lnk[0])))) sm_refresh(lnk, SM_REGKEY, exe);
        // Les epingles, meme sans raccourci du menu Demarrer : on peut epingler la fenetre ouverte.
        PWSTR up = NULL;
        if (SUCCEEDED(SHGetKnownFolderPath(&s_FOLDERID_UserPinned, 0, NULL, &up)) && up) {
            wchar_t tb[MAX_PATH * 2];
            _snwprintf_s(tb, sizeof(tb) / sizeof(tb[0]), _TRUNCATE, L"%s\\TaskBar", up);
            sm_refresh_pins(tb, exe);
        }
        CoTaskMemFree(up);
    }
    CoUninitialize();
    return 0;
}

// Sur un fil de fond : lire une douzaine de raccourcis coute ~80 ms a froid (chargement de la
// machinerie des raccourcis du shell), mesure sur la machine de dev -- hors du demarrage.
// L'etat de la case n'en depend pas : un raccourci repointe existait deja.
void startmenu_startup_refresh(void) {
    s_refresh_thread = CreateThread(NULL, 0, refresh_thread, NULL, 0, NULL);
}
