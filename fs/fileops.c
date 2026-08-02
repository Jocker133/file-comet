#include "fileops.h"
#include "zipfmt.h"   // ouvrir un fichier situe DANS une archive .zip
#include <shellapi.h>   // DragQueryFileW, FOF_* (drapeaux partages avec IFileOperation)
#include <shobjidl.h>   // IFileOperation, IShellItem, SHCreateItemFromParsingName
#include <objbase.h>    // CoInitializeEx / CoCreateInstance
#include <shlobj.h>     // struct DROPFILES
#include <stdlib.h>     // malloc / free
#include <stdio.h>      // snprintf
#include <string.h>     // strlen / memcpy / memcmp
#include <wchar.h>      // wcslen / wcsrchr

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "user32.lib")   // presse-papier (Open/SetClipboardData...)
#pragma comment(lib, "ole32.lib")    // COM : IFileOperation
#pragma comment(lib, "uuid.lib")     // CLSID_FileOperation / IID_IFileOperation

// Effet de presse-papier (memes valeurs que les DROPEFFECT d'OLE). On les definit
// ici pour eviter d'inclure tout l'en-tete OLE juste pour deux constantes.
#define FOP_DROPEFFECT_COPY 1
#define FOP_DROPEFFECT_MOVE 2

int fileops_make_pathlist(const char *const *paths, int count, wchar_t *out, int out_cap) {
    int off = 0;
    for (int i = 0; i < count; i++) {
        int n = MultiByteToWideChar(CP_UTF8, 0, paths[i], -1, NULL, 0);  // inclut le \0
        if (n <= 0) return 0;
        if (off + n + 1 > out_cap) return 0;   // +1 : place pour le double-null final
        int w = MultiByteToWideChar(CP_UTF8, 0, paths[i], -1, out + off, out_cap - off);
        if (w <= 0) return 0;
        off += w;   // w compte le \0 du chemin -> on se place juste apres
    }
    out[off] = 0;   // second \0 -> terminaison "double-null"
    return off + 1;
}

// Alloue (malloc) et remplit un tampon double-null a partir de chemins UTF-8.
// Renvoie NULL en cas d'erreur. L'appelant doit free().
static wchar_t *make_pathlist_alloc(const char *const *paths, int count) {
    int total = 0;
    for (int i = 0; i < count; i++) {
        int n = MultiByteToWideChar(CP_UTF8, 0, paths[i], -1, NULL, 0);
        if (n <= 0) return NULL;
        total += n;
    }
    total += 1;   // double-null final
    wchar_t *buf = (wchar_t *)malloc((size_t)total * sizeof(wchar_t));
    if (!buf) return NULL;
    if (fileops_make_pathlist(paths, count, buf, total) == 0) { free(buf); return NULL; }
    return buf;
}

// === Operations de fichiers : IFileOperation ===============================================
// Toutes les operations destructives ou longues passent par IFileOperation, et non par
// SHFileOperation. Ce dernier est l'API d'avant Vista : elle affiche l'ancienne boite de
// progression (sans courbe de debit ni mise en pause), gere mal les chemins longs, et les
// outils tiers qui savent s'inserer dans les copies ne peuvent pas s'y accrocher.
//
// Un autre gain, discret mais reel : IFileOperation prend un LOT d'elements et n'ouvre qu'UNE
// boite pour l'ensemble, la ou l'ancienne voie demandait une liste double-nul a plat.
typedef enum { FOP_DELETE, FOP_COPY, FOP_MOVE, FOP_RENAME } FopKind;

// Coeur, en chemins LARGES : c'est la forme naturelle du shell, et celle que le collage a
// deja en main (le presse-papier rend de l'UTF-16). Les appelants UTF-8 passent par le
// convertisseur juste en dessous.
static int shell_op_w(FopKind kind, const wchar_t *const *wpaths, int count,
                      const wchar_t *wdest, const wchar_t *wname, HWND owner) {
    if (count <= 0) return 0;

    // Le thread UI est deja en appartement cloisonne, mais on ne le suppose pas : S_FALSE
    // (deja initialise) compte quand meme une reference, donc il faut liberer dans les deux
    // cas. Seul RPC_E_CHANGED_MODE signifie "pas a nous de liberer".
    HRESULT hrco  = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    int     uninit = (hrco != RPC_E_CHANGED_MODE);

    IFileOperation *op = NULL;
    int ok = 0;
    if (FAILED(CoCreateInstance(&CLSID_FileOperation, NULL, CLSCTX_ALL,
                                &IID_IFileOperation, (void **)&op)) || !op) {
        if (uninit) CoUninitialize();
        return 0;
    }

    op->lpVtbl->SetOwnerWindow(op, owner);
    // FOF_ALLOWUNDO : suppression vers la corbeille et operations annulables (Ctrl+Z de
    // l'Explorateur). On NE MET PAS FOF_NOCONFIRMATION : les confirmations de Windows restent,
    // c'est le comportement qu'on avait et celui que l'utilisateur attend.
    op->lpVtbl->SetOperationFlags(op, FOF_ALLOWUNDO);

    IShellItem *dest = NULL;
    if (wdest && wdest[0] &&
        (FAILED(SHCreateItemFromParsingName(wdest, NULL, &IID_IShellItem, (void **)&dest)) || !dest)) {
        op->lpVtbl->Release(op);
        if (uninit) CoUninitialize();
        return 0;
    }

    int queued = 0;
    for (int i = 0; i < count; i++) {
        IShellItem *src = NULL;
        if (FAILED(SHCreateItemFromParsingName(wpaths[i], NULL, &IID_IShellItem, (void **)&src))
            || !src) continue;                       // chemin disparu entre-temps : on l'ignore
        HRESULT h = E_FAIL;
        switch (kind) {
            case FOP_DELETE: h = op->lpVtbl->DeleteItem(op, src, NULL);            break;
            // `wname` (facultatif) renomme a la volee -- utilise pour la copie vers un nom
            // unique ("fichier (2).txt"). N'a de sens que sur un lot d'UN seul element.
            case FOP_COPY:   h = op->lpVtbl->CopyItem  (op, src, dest, wname, NULL); break;
            case FOP_MOVE:   h = op->lpVtbl->MoveItem  (op, src, dest, NULL, NULL); break;
            case FOP_RENAME: h = op->lpVtbl->RenameItem(op, src, wname, NULL);      break;
        }
        if (SUCCEEDED(h)) queued++;
        src->lpVtbl->Release(src);
    }

    if (queued > 0 && SUCCEEDED(op->lpVtbl->PerformOperations(op))) {
        // PerformOperations reussit meme si l'utilisateur a annule en cours de route :
        // c'est GetAnyOperationsAborted qui le dit.
        BOOL aborted = FALSE;
        op->lpVtbl->GetAnyOperationsAborted(op, &aborted);
        ok = !aborted;
    }

    if (dest) dest->lpVtbl->Release(dest);
    op->lpVtbl->Release(op);
    if (uninit) CoUninitialize();
    return ok;
}

// Meme chose depuis des chemins UTF-8 (le format interne de l'application).
static int shell_op(FopKind kind, const char *const *paths, int count,
                    const char *dest, const char *name, HWND owner) {
    if (count <= 0) return 0;
    wchar_t  *flat = (wchar_t *)malloc(sizeof(wchar_t) * (size_t)count * 1024);
    wchar_t **wp   = (wchar_t **)malloc(sizeof(wchar_t *) * (size_t)count);
    if (!flat || !wp) { free(flat); free(wp); return 0; }

    int n = 0;
    for (int i = 0; i < count; i++) {
        wchar_t *slot = flat + (size_t)n * 1024;
        if (MultiByteToWideChar(CP_UTF8, 0, paths[i], -1, slot, 1024) > 0) wp[n++] = slot;
    }

    wchar_t wdest[1024], wname[520];
    wdest[0] = wname[0] = 0;
    if (dest && dest[0]) MultiByteToWideChar(CP_UTF8, 0, dest, -1, wdest, 1024);
    if (name && name[0]) MultiByteToWideChar(CP_UTF8, 0, name, -1, wname, 520);

    int ok = shell_op_w(kind, (const wchar_t *const *)wp, n,
                        wdest[0] ? wdest : NULL, wname[0] ? wname : NULL, owner);
    free(flat); free(wp);
    return ok;
}

int fileops_delete(const char *const *paths, int count, HWND owner) {
    return shell_op(FOP_DELETE, paths, count, NULL, NULL, owner);
}

int fileops_copy_move(const char *const *paths, int count, const char *dest_dir, int move, HWND owner) {
    if (!dest_dir || !dest_dir[0]) return 0;
    return shell_op(move ? FOP_MOVE : FOP_COPY, paths, count, dest_dir, NULL, owner);
}

int fileops_clipboard_set(const char *const *paths, int count, int cut, HWND owner) {
    if (count <= 0) return 0;

    // Taille de la liste double-null (en wchar_t).
    int total = 0;
    for (int i = 0; i < count; i++) {
        int n = MultiByteToWideChar(CP_UTF8, 0, paths[i], -1, NULL, 0);
        if (n <= 0) return 0;
        total += n;
    }
    total += 1;

    // 1) Objet CF_HDROP = struct DROPFILES suivie de la liste de chemins.
    size_t bytes = sizeof(DROPFILES) + (size_t)total * sizeof(wchar_t);
    HGLOBAL hdrop = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!hdrop) return 0;
    {
        BYTE *p = (BYTE *)GlobalLock(hdrop);
        DROPFILES *df = (DROPFILES *)p;
        df->pFiles = sizeof(DROPFILES);   // offset ou commence la liste
        df->fWide  = TRUE;                // chemins en UTF-16
        df->pt.x = df->pt.y = 0;
        df->fNC = FALSE;
        fileops_make_pathlist(paths, count, (wchar_t *)(p + sizeof(DROPFILES)), total);
        GlobalUnlock(hdrop);
    }

    // 2) Effet prefere : indique a l'Explorateur copie ou deplacement.
    HGLOBAL heffect = GlobalAlloc(GMEM_MOVEABLE, sizeof(DWORD));
    if (!heffect) { GlobalFree(hdrop); return 0; }
    *(DWORD *)GlobalLock(heffect) = cut ? FOP_DROPEFFECT_MOVE : FOP_DROPEFFECT_COPY;
    GlobalUnlock(heffect);

    if (!OpenClipboard(owner)) { GlobalFree(hdrop); GlobalFree(heffect); return 0; }
    EmptyClipboard();
    SetClipboardData(CF_HDROP, hdrop);
    SetClipboardData(RegisterClipboardFormatW(L"Preferred DropEffect"), heffect);
    CloseClipboard();
    // Les HGLOBAL appartiennent maintenant au presse-papier : ne PAS les liberer.
    return 1;
}

// Copie un seul fichier (chemins wide, double-null) vers un chemin cible precis.
static int copy_one(const wchar_t *src, const wchar_t *dst, HWND owner) {
    // CopyItem prend un DOSSIER destination plus un nom, la ou l'ancienne voie recevait un
    // chemin de fichier complet. C'est mieux adapte a ce que fait l'appelant : il a justement
    // calcule un nom unique ("fichier (2).txt") pour eviter la boite de conflit.
    const wchar_t *leaf = dst;
    for (const wchar_t *p = dst; *p; p++) if (*p == L'\\' || *p == L'/') leaf = p + 1;
    size_t fl = (size_t)(leaf - dst);
    if (fl == 0 || fl >= 1024 || !leaf[0]) return 0;
    // Antislash final retire, SAUF sur une racine de lecteur : "C:" sans antislash ne designe
    // pas la racine mais le dossier courant de ce lecteur.
    while (fl > 3 && (dst[fl - 1] == L'\\' || dst[fl - 1] == L'/')) fl--;

    wchar_t folder[1024];
    memcpy(folder, dst, fl * sizeof(wchar_t));
    folder[fl] = 0;

    const wchar_t *one[1] = { src };
    return shell_op_w(FOP_COPY, one, 1, folder, leaf, owner);
}

int fileops_paste(const char *dest_dir, HWND owner) {
    if (!OpenClipboard(owner)) return 0;

    HDROP drop = (HDROP)GetClipboardData(CF_HDROP);
    if (!drop) { CloseClipboard(); return 0; }

    UINT n = DragQueryFileW(drop, 0xFFFFFFFF, NULL, 0);   // nombre de fichiers
    if (n == 0) { CloseClipboard(); return 0; }

    // Mode copie/deplacement (defaut : copie).
    DWORD effect = FOP_DROPEFFECT_COPY;
    HANDLE he = GetClipboardData(RegisterClipboardFormatW(L"Preferred DropEffect"));
    if (he) {
        DWORD *pe = (DWORD *)GlobalLock(he);
        if (pe) { effect = *pe; GlobalUnlock(he); }
    }
    int is_move = (effect & FOP_DROPEFFECT_MOVE) != 0;

    // Extraire les chemins source du presse-papier (valides seulement clipboard ouvert).
    wchar_t **srcs = (wchar_t **)malloc((size_t)n * sizeof(wchar_t *));
    if (!srcs) { CloseClipboard(); return 0; }
    for (UINT i = 0; i < n; i++) {
        UINT len = DragQueryFileW(drop, i, NULL, 0);
        srcs[i] = (wchar_t *)malloc((size_t)(len + 1) * sizeof(wchar_t));
        if (srcs[i]) DragQueryFileW(drop, i, srcs[i], len + 1);
    }
    CloseClipboard();

    size_t ddl = strlen(dest_dir);
    int has_sep = ddl > 0 && (dest_dir[ddl - 1] == '\\' || dest_dir[ddl - 1] == '/');
    int ok = 1;

    if (is_move) {
        // Deplacement : operation groupee vers le dossier destination.
        int total = 0;
        for (UINT i = 0; i < n; i++) if (srcs[i]) total += (int)wcslen(srcs[i]) + 1;
        total += 1;
        wchar_t *from = (wchar_t *)malloc((size_t)total * sizeof(wchar_t));
        wchar_t  to[1024];
        int tw = MultiByteToWideChar(CP_UTF8, 0, dest_dir, -1, to, 1023);
        if (from && tw > 0) {
            to[tw] = 0;   // double-null
            int off = 0;
            for (UINT i = 0; i < n; i++) {
                if (!srcs[i]) continue;
                int l = (int)wcslen(srcs[i]);
                memcpy(from + off, srcs[i], (size_t)(l + 1) * sizeof(wchar_t));
                off += l + 1;
            }
            from[off] = 0;
            (void)from;   // la liste double-nul ne sert plus : IFileOperation prend un tableau
            ok = shell_op_w(FOP_MOVE, (const wchar_t *const *)srcs, (int)n, to, NULL, owner);
        } else {
            ok = 0;
        }
        free(from);
    } else {
        // Copie : fichier par fichier, vers un nom unique calcule (style Explorateur).
        for (UINT i = 0; i < n; i++) {
            if (!srcs[i]) { ok = 0; continue; }
            const wchar_t *bs = wcsrchr(srcs[i], L'\\');
            const wchar_t *leafw = bs ? bs + 1 : srcs[i];

            char leaf8[768];
            if (WideCharToMultiByte(CP_UTF8, 0, leafw, -1, leaf8, sizeof(leaf8), NULL, NULL) <= 0)
                { ok = 0; continue; }

            // Premier essai : le nom tel quel ; s'il existe deja, on passe en "- Copie (k)".
            char tgt8[1100];
            snprintf(tgt8, sizeof(tgt8), has_sep ? "%s%s" : "%s\\%s", dest_dir, leaf8);
            int k = 1;
            while (fileops_exists(tgt8)) {
                char cand[800];
                fileops_copy_name(cand, sizeof(cand), leaf8, k++);
                snprintf(tgt8, sizeof(tgt8), has_sep ? "%s%s" : "%s\\%s", dest_dir, cand);
            }

            wchar_t tgtw[1024];
            int tl = MultiByteToWideChar(CP_UTF8, 0, tgt8, -1, tgtw, 1023);
            if (tl <= 0) { ok = 0; continue; }
            tgtw[tl] = 0;

            if (!copy_one(srcs[i], tgtw, owner)) ok = 0;
        }
    }

    for (UINT i = 0; i < n; i++) free(srcs[i]);
    free(srcs);
    return ok;
}

int fileops_rename(const char *old_path, const char *new_path, HWND owner) {
    if (!old_path || !new_path) return 0;
    // RenameItem attend un NOM, pas un chemin -- c'est la difference de contrat avec l'ancien
    // FO_RENAME, a qui on donnait la destination complete. On prend donc le dernier composant.
    const char *leaf = new_path;
    for (const char *p = new_path; *p; p++)
        if (*p == '\\' || *p == '/') leaf = p + 1;
    if (!leaf[0]) return 0;

    const char *one[1] = { old_path };
    return shell_op(FOP_RENAME, one, 1, NULL, leaf, owner);
}

// Fichier situe DANS une archive .zip : extrait vers %TEMP%\FileComet-Zip\<nom> puis
// ouvre la COPIE avec l'application par defaut. Renvoie 1 si le chemin etait virtuel
// (traite, meme si l'extraction a echoue), 0 si c'est un chemin normal.
static int fileops_open_zip_entry(const char *path) {
    char zpath[1024], inner[1024];
    if (!zip_split_path(path, zpath, sizeof(zpath), inner, sizeof(inner))) return 0;
    if (!inner[0]) return 0;                      // la racine de l'archive n'est pas un fichier
    char tmp[1024];
    if (zip_materialize(path, tmp, sizeof(tmp))) {
        wchar_t wout[1024];
        if (MultiByteToWideChar(CP_UTF8, 0, tmp, -1, wout, 1024) > 0)
            ShellExecuteW(NULL, L"open", wout, NULL, NULL, SW_SHOWNORMAL);
    }
    return 1;
}

int fileops_open(const char *path) {
    if (fileops_open_zip_entry(path)) return 1;   // fichier DANS une archive : extrait + ouvre
    wchar_t w[1024];
    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 1024) <= 0) return 0;
    // ShellExecuteW renvoie une "pseudo-HINSTANCE" > 32 en cas de succes.
    HINSTANCE r = ShellExecuteW(NULL, L"open", w, NULL, NULL, SW_SHOWNORMAL);
    return (INT_PTR)r > 32;
}

int fileops_copy_text(const char *text, HWND owner) {
    int wn = MultiByteToWideChar(CP_UTF8, 0, text, -1, NULL, 0);   // inclut le \0
    if (wn <= 0) return 0;
    HGLOBAL hmem = GlobalAlloc(GMEM_MOVEABLE, (size_t)wn * sizeof(wchar_t));
    if (!hmem) return 0;
    wchar_t *dst = (wchar_t *)GlobalLock(hmem);
    if (!dst) { GlobalFree(hmem); return 0; }
    MultiByteToWideChar(CP_UTF8, 0, text, -1, dst, wn);
    GlobalUnlock(hmem);
    if (!OpenClipboard(owner)) { GlobalFree(hmem); return 0; }
    EmptyClipboard();
    if (!SetClipboardData(CF_UNICODETEXT, hmem)) { CloseClipboard(); GlobalFree(hmem); return 0; }
    CloseClipboard();   // le presse-papier possede hmem desormais
    return 1;
}

int fileops_properties(const char *path, HWND owner) {
    wchar_t w[1024];
    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 1024) <= 0) return 0;
    return SHObjectProperties(owner, SHOP_FILEPATH, w, NULL) ? 1 : 0;
}

int fileops_exists(const char *path) {
    wchar_t w[1024];
    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 1024) <= 0) return 0;
    return GetFileAttributesW(w) != INVALID_FILE_ATTRIBUTES;
}

int fileops_create_dir(const char *path) {
    wchar_t w[1024];
    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 1024) <= 0) return 0;
    return CreateDirectoryW(w, NULL) != 0;
}

int fileops_create_file(const char *path) {
    wchar_t w[1024];
    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 1024) <= 0) return 0;
    // CREATE_NEW : echoue si le fichier existe deja (pas d'ecrasement).
    HANDLE h = CreateFileW(w, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    CloseHandle(h);
    return 1;
}

void fileops_new_name(char *out, int cap, const char *stem, const char *ext, int n) {
    if (n <= 1) snprintf(out, (size_t)cap, "%s%s", stem, ext);
    else        snprintf(out, (size_t)cap, "%s (%d)%s", stem, n, ext);
}

void fileops_copy_name(char *out, int cap, const char *leaf, int n) {
    static const char *MARK = " - Copie";
    int ml = (int)strlen(MARK);

    // Decoupe nom / extension (dernier '.' qui n'est pas en tete).
    int len = (int)strlen(leaf);
    int dot = -1;
    for (int i = 1; i < len; i++) if (leaf[i] == '.') dot = i;
    char stem[768], ext[64];
    if (dot > 0) {
        int sl = dot < (int)sizeof(stem) - 1 ? dot : (int)sizeof(stem) - 1;
        memcpy(stem, leaf, (size_t)sl); stem[sl] = 0;
        snprintf(ext, sizeof(ext), "%s", leaf + dot);
    } else {
        snprintf(stem, sizeof(stem), "%s", leaf);
        ext[0] = 0;
    }

    // base = stem sans un eventuel suffixe " - Copie" ou " - Copie (k)".
    int slen = (int)strlen(stem);
    int cut  = slen;                                   // longueur retenue de stem
    if (slen >= 4 && stem[slen - 1] == ')') {          // retire un " (digits)" final
        int p = slen - 2, digits = 0;
        while (p > 0 && stem[p] >= '0' && stem[p] <= '9') { p--; digits++; }
        if (digits > 0 && p >= 1 && stem[p] == '(' && stem[p - 1] == ' ') cut = p - 1;
    }
    char base[768];
    if (cut >= ml && memcmp(stem + cut - ml, MARK, (size_t)ml) == 0) {
        int bl = cut < (int)sizeof(base) - 1 ? cut : (int)sizeof(base) - 1;
        memcpy(base, stem, (size_t)bl); base[bl] = 0;  // deja un "... - Copie" : on le garde
    } else {
        snprintf(base, sizeof(base), "%s%s", stem, MARK);   // sinon on l'ajoute
    }

    if (n <= 1) snprintf(out, (size_t)cap, "%s%s", base, ext);
    else        snprintf(out, (size_t)cap, "%s (%d)%s", base, n, ext);
}

int fileops_paste_text(char *out, int cap) {
    if (!out || cap <= 0) return 0;
    out[0] = 0;
    if (!OpenClipboard(NULL)) return 0;
    int ok = 0;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    if (h) {
        const wchar_t *w = (const wchar_t *)GlobalLock(h);
        if (w) {
            int need = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
            if (need > 0) {
                char *tmp = (char *)malloc((size_t)need);
                if (tmp && WideCharToMultiByte(CP_UTF8, 0, w, -1, tmp, need, NULL, NULL) > 0) {
                    int n = (int)strlen(tmp);
                    if (n >= cap) {   // tronque a une frontiere de code point UTF-8
                        n = cap - 1;
                        while (n > 0 && ((unsigned char)tmp[n] & 0xC0) == 0x80) n--;
                    }
                    memcpy(out, tmp, (size_t)n);
                    out[n] = 0;
                    ok = 1;
                }
                free(tmp);
            }
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    return ok;
}
