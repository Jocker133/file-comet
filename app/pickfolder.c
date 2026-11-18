// app/pickfolder.c -- la fenetre "Choisir un dossier" de Windows. Voir pickfolder.h.
#define COBJMACROS
#include <windows.h>
#include <shobjidl.h>   // IFileOpenDialog, IShellItem, SHCreateItemFromParsingName
#include "pickfolder.h"

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "uuid.lib")      // CLSID_FileOpenDialog / IID_IFileOpenDialog

int pick_folder(HWND owner, const char *start, char *out, int cap) {
    if (!out || cap <= 0) return 0;
    out[0] = 0;
    IFileOpenDialog *dlg = NULL;
    if (FAILED(CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER,
                                &IID_IFileOpenDialog, (void **)&dlg)))
        return 0;
    // Un DOSSIER du systeme de fichiers : la recherche lit des fichiers, un emplacement virtuel
    // (Bibliotheques, un telephone) n'aurait pas de chemin a lui donner.
    DWORD opts = 0;
    IFileOpenDialog_GetOptions(dlg, &opts);
    IFileOpenDialog_SetOptions(dlg, opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    // On part de la ou l'on cherche deja : on vise le plus souvent un voisin ou un sous-dossier.
    wchar_t w[1024];
    if (start && start[0] && MultiByteToWideChar(CP_UTF8, 0, start, -1, w, 1024)) {
        IShellItem *si = NULL;
        if (SUCCEEDED(SHCreateItemFromParsingName(w, NULL, &IID_IShellItem, (void **)&si))) {
            IFileOpenDialog_SetFolder(dlg, si);
            IShellItem_Release(si);
        }
    }
    int ok = 0;
    if (SUCCEEDED(IFileOpenDialog_Show(dlg, owner))) {   // annuler rend une erreur : ok reste 0
        IShellItem *res = NULL;
        if (SUCCEEDED(IFileOpenDialog_GetResult(dlg, &res))) {
            PWSTR p = NULL;
            if (SUCCEEDED(IShellItem_GetDisplayName(res, SIGDN_FILESYSPATH, &p))) {
                ok = WideCharToMultiByte(CP_UTF8, 0, p, -1, out, cap, NULL, NULL) > 0;
                CoTaskMemFree(p);
            }
            IShellItem_Release(res);
        }
    }
    IFileOpenDialog_Release(dlg);
    if (!ok) out[0] = 0;
    return ok;
}
