// Moteur de copie et de deplacement. Cf. copyeng.h pour le contrat.
#include "copyeng.h"
#include <shlobj.h>    // SHChangeNotify
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

#pragma comment(lib, "shell32.lib")

// Tampons de chemin batis EN PLACE (comme la suppression definitive de fileops.c) : la taille
// maximale d'un chemin etendu, et une profondeur bornee -- un WIN32_FIND_DATAW par niveau sur la
// pile du worker.
#define CE_CAP       32768
#define CE_DEPTH_MAX 512
#define CE_VBUF      (1u << 20)   // verification : morceaux de 1 Mio (multiple de tout secteur)

void copyprogress_init(CopyProgress *p) {
    memset(p, 0, sizeof(*p));
    InitializeSRWLock(&p->lock);
    p->t0 = GetTickCount64();
}

// "\\?\" devant un chemin absolu : plus de limite a 260, et aucun repliement des espaces et
// points finaux -- un nom que l'Explorateur ne sait pas designer se copie quand meme.
static int ext_w(const wchar_t *src, wchar_t *out, int cap) {
    if (!src || !src[0] || cap < 8) return 0;
    const wchar_t *pre = L"";
    const wchar_t *body = src;
    if (src[0] == L'\\' && src[1] == L'\\' && src[2] == L'?' && src[3] == L'\\') pre = L"";
    else if (src[0] == L'\\' && src[1] == L'\\') { pre = L"\\\\?\\UNC\\"; body = src + 2; }
    else if (src[0] && src[1] == L':')           { pre = L"\\\\?\\"; }
    else return 0;
    int i = 0;
    while (*pre && i < cap - 1) out[i++] = *pre++;
    while (*body && i < cap - 1) out[i++] = *body++;
    if (*body) return 0;
    out[i] = 0;
    return i;
}

// L'inverse, pour ce qu'on montre ou rapporte : "\\?\C:\x" -> "C:\x", "\\?\UNC\s\p" -> "\\s\p".
static void to_plain(const wchar_t *x, wchar_t *out, int cap) {
    if (x[0] == L'\\' && x[1] == L'\\' && x[2] == L'?' && x[3] == L'\\') {
        if (x[4] == L'U' && x[5] == L'N' && x[6] == L'C' && x[7] == L'\\') {
            _snwprintf_s(out, (size_t)cap, _TRUNCATE, L"\\\\%s", x + 8);
            return;
        }
        x += 4;
    }
    wcsncpy_s(out, (size_t)cap, x, _TRUNCATE);
}

// Ajoute "\nom" a un chemin bati en place. 0 si ca ne tient pas (on n'invente pas un nom tronque).
static int path_push(wchar_t *p, int len, int cap, const wchar_t *name) {
    int nl = len;
    if (nl > 0 && p[nl - 1] != L'\\') { if (nl >= cap - 1) return 0; p[nl++] = L'\\'; }
    while (*name && nl < cap - 1) p[nl++] = *name++;
    if (*name) return 0;
    p[nl] = 0;
    return nl;
}

static const wchar_t *leaf_w(const wchar_t *p) {
    const wchar_t *bs = wcsrchr(p, L'\\');
    return bs ? bs + 1 : p;
}

static void set_cur(CopyProgress *p, const wchar_t *path) {
    if (!p) return;
    AcquireSRWLockExclusive(&p->lock);
    wcsncpy_s(p->cur, sizeof(p->cur) / sizeof(p->cur[0]), leaf_w(path), _TRUNCATE);
    ReleaseSRWLockExclusive(&p->lock);
}

// Point d'arret : suspend tant que la pause est demandee (le depart recule d'autant), et dit
// s'il faut continuer.
static int ce_gate(CopyProgress *p) {
    if (!p) return 1;
    if (p->pause && !p->cancel) {
        ULONGLONG a = GetTickCount64();
        p->paused_at = a;
        while (p->pause && !p->cancel) Sleep(40);
        p->t0 += GetTickCount64() - a;
        p->paused_at = 0;
    }
    return !p->cancel;
}

// Un lien (symbolique, jonction) ? Les "substituts de nom" seulement : les fichiers de stockage
// en ligne (OneDrive, Dropbox) sont aussi des points de reparse, mais ce sont de vrais fichiers,
// que la copie rapatrie comme le ferait l'Explorateur.
static int fd_is_link(const WIN32_FIND_DATAW *fd) {
    return (fd->dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && IsReparseTagNameSurrogate(fd->dwReserved0);
}

static int is_dots(const wchar_t *n) { return n[0] == L'.' && (n[1] == 0 || (n[1] == L'.' && n[2] == 0)); }

// Efface un fichier meme en lecture seule.
static int del_file(const wchar_t *p) {
    DWORD a = GetFileAttributesW(p);
    if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_READONLY))
        SetFileAttributesW(p, a & ~(DWORD)FILE_ATTRIBUTE_READONLY);
    return DeleteFileW(p) != 0;
}

// Retire un dossier vide (meme en lecture seule). Echoue sans bruit s'il ne l'est pas.
static void rm_dir(const wchar_t *p) {
    DWORD a = GetFileAttributesW(p);
    if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_READONLY))
        SetFileAttributesW(p, a & ~(DWORD)FILE_ATTRIBUTE_READONLY);
    RemoveDirectoryW(p);
}

// --- Releve : octets et fichiers a copier, liens interdits ---------------------------------------
typedef struct { unsigned long long bytes; long files; int link, deep; } Scan;

static void scan_dir(wchar_t *p, int len, int cap, int depth, Scan *s, CopyProgress *pr) {
    if (depth >= CE_DEPTH_MAX) { s->deep = 1; return; }
    int wl = path_push(p, len, cap, L"*");
    if (!wl) { s->deep = 1; return; }
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW(p, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
    p[len] = 0;
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (is_dots(fd.cFileName)) continue;
        if (fd_is_link(&fd)) { s->link = 1; break; }
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            int nl = path_push(p, len, cap, fd.cFileName);
            if (!nl) { s->deep = 1; break; }
            scan_dir(p, nl, cap, depth + 1, s, pr);
            p[len] = 0;
            if (s->link || s->deep) break;
        } else {
            s->bytes += ((unsigned long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
            s->files++;
        }
    } while (!(pr && pr->cancel) && FindNextFileW(h, &fd));
    FindClose(h);
}

// --- Effacement definitif (ce qu'on vient de poser, ou "remplacer" sans Corbeille) -----------------
// Ne suit jamais un lien (on retire le lien, pas sa cible) et leve la lecture seule.
static int del_tree(wchar_t *p, int len, int cap, int depth) {
    DWORD att = GetFileAttributesW(p);
    if (att == INVALID_FILE_ATTRIBUTES) return 1;
    if (att & FILE_ATTRIBUTE_READONLY) SetFileAttributesW(p, att & ~(DWORD)FILE_ATTRIBUTE_READONLY);
    if (!(att & FILE_ATTRIBUTE_DIRECTORY)) return DeleteFileW(p) != 0;
    if (att & FILE_ATTRIBUTE_REPARSE_POINT) return RemoveDirectoryW(p) != 0;
    if (depth >= CE_DEPTH_MAX) return 0;
    int ok = 1;
    int wl = path_push(p, len, cap, L"*");
    if (!wl) return 0;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW(p, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL, 0);
    p[len] = 0;
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (is_dots(fd.cFileName)) continue;
            int nl = path_push(p, len, cap, fd.cFileName);
            if (!nl) { ok = 0; continue; }
            if (!del_tree(p, nl, cap, depth + 1)) ok = 0;
            p[len] = 0;
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    if (!RemoveDirectoryW(p)) ok = 0;
    return ok;
}

// --- Noms -----------------------------------------------------------------------------------------
// "stem (k).ext" -- le "garder les deux" de l'Explorateur. Un dossier n'a pas d'extension.
static void keep_name(const wchar_t *leaf, int k, int isdir, wchar_t *out, int cap) {
    const wchar_t *dot = isdir ? NULL : wcsrchr(leaf, L'.');
    if (dot == leaf) dot = NULL;   // ".gitignore" : tout est le nom
    if (dot) _snwprintf_s(out, (size_t)cap, _TRUNCATE, L"%.*s (%d)%s", (int)(dot - leaf), leaf, k, dot);
    else     _snwprintf_s(out, (size_t)cap, _TRUNCATE, L"%s (%d)", leaf, k);
}

// Deux elements du MEME lot peuvent viser le meme nom (deux "readme.txt" pris dans une recherche) :
// le disque ne le dit pas encore. Table a adressage ouvert, sans casse comme le systeme de fichiers.
// Les noms sont pris pour leur CHEMIN d'arrivee : en mode Reessayer, les dossiers different.
typedef struct { wchar_t **slot; unsigned mask; } NameTab;

static unsigned name_hash(const wchar_t *s) {
    unsigned h = 2166136261u;
    for (; *s; s++) { h ^= (unsigned)towupper(*s); h *= 16777619u; }
    return h;
}

// 1 = chemin nouveau (retenu), 0 = deja pris dans le lot (ou memoire refusee : on se tait).
static int nametab_take(NameTab *t, const wchar_t *path) {
    if (!t->slot) return 1;
    for (unsigned i = name_hash(path) & t->mask;; i = (i + 1) & t->mask) {
        if (!t->slot[i]) { t->slot[i] = _wcsdup(path); return 1; }
        if (CompareStringOrdinal(t->slot[i], -1, path, -1, TRUE) == CSTR_EQUAL) return 0;
    }
}

// --- Le travail ----------------------------------------------------------------------------------
typedef enum { R_OK = 0, R_CANCEL, R_FATAL, R_DENIED } Rc;

typedef struct {
    const CopyReq     *r;
    CopyProgress      *pr;
    unsigned long long base;      // octets comptes (copie, et relecture si verification)
    int                move, verify;
    int                wrote;     // au moins une ecriture a reussi
    int                failed, verified;
    DWORD              err;       // erreur qui arrete tout (R_FATAL / R_DENIED)
    wchar_t            errpath[1024];
    wchar_t           *tmp;       // tampon de travail (Corbeille, effacement)
    unsigned char     *vb1, *vb2; // tampons de verification, alignes
} Eng;

static void eng_log(Eng *e, const wchar_t *sx, const wchar_t *dx) {
    if (!e->r->on_done) return;
    wchar_t a[1100], b[1100];
    to_plain(sx, a, 1100); to_plain(dx, b, 1100);
    e->r->on_done(e->r->ctx, a, b);
}

// Un element n'a pas pu etre fait. La copie CONTINUE, sauf trois cas : l'arret demande, le disque
// plein (tout le reste echouerait de meme), et un acces refuse avant toute ecriture (dossier
// protege : Windows sait demander l'elevation, on lui rend la main).
static Rc fail_item(Eng *e, const wchar_t *sx, const wchar_t *dx, DWORD err) {
    if (e->pr && e->pr->cancel) return R_CANCEL;
    if (err == ERROR_DISK_FULL || err == ERROR_HANDLE_DISK_FULL) {
        e->err = err; to_plain(dx, e->errpath, 1024);
        return R_FATAL;
    }
    if ((err == ERROR_ACCESS_DENIED || err == ERROR_PRIVILEGE_NOT_HELD) && !e->wrote && !e->failed) {
        e->err = err; to_plain(dx, e->errpath, 1024);
        return R_DENIED;
    }
    if (e->r->on_fail) {
        wchar_t a[1100], b[1100];
        to_plain(sx, a, 1100); to_plain(dx, b, 1100);
        e->r->on_fail(e->r->ctx, a, b, err);
    }
    e->failed++;
    return R_OK;
}

// L'element existant que l'on remplace : a la Corbeille (rappel de l'appelant), sinon efface.
static int replace_out(Eng *e, const wchar_t *dx) {
    if (e->r->recycle) {
        to_plain(dx, e->tmp, CE_CAP);
        return e->r->recycle(e->r->ctx, e->tmp);
    }
    wcsncpy_s(e->tmp, CE_CAP, dx, _TRUNCATE);
    return del_tree(e->tmp, (int)wcslen(e->tmp), CE_CAP, 0);
}

static COPYFILE2_MESSAGE_ACTION CALLBACK cf2_cb(const COPYFILE2_MESSAGE *m, PVOID ctx) {
    Eng *e = (Eng *)ctx;
    if (!e->pr) return COPYFILE2_PROGRESS_CONTINUE;
    if (m->Type == COPYFILE2_CALLBACK_CHUNK_FINISHED)
        e->pr->done = (LONG64)(e->base + m->Info.ChunkFinished.uliTotalBytesTransferred.QuadPart);
    return ce_gate(e->pr) ? COPYFILE2_PROGRESS_CONTINUE : COPYFILE2_PROGRESS_CANCEL;
}

// Relit la copie DEPUIS LE DISQUE (sans le cache, sinon on relirait ce qu'on vient d'ecrire en
// memoire) et la compare a l'original. 0 = identiques, CE_ERR_MISMATCH, une erreur de lecture, ou
// ERROR_CANCELLED.
static DWORD verify_file(Eng *e, const wchar_t *s, const wchar_t *d) {
    HANDLE hs = CreateFileW(s, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (hs == INVALID_HANDLE_VALUE) return GetLastError();
    HANDLE hd = CreateFileW(d, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                            FILE_FLAG_NO_BUFFERING | FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (hd == INVALID_HANDLE_VALUE) { DWORD err = GetLastError(); CloseHandle(hs); return err; }
    DWORD res = 0;
    for (;;) {
        if (!ce_gate(e->pr)) { res = ERROR_CANCELLED; break; }
        DWORD a = 0, b = 0;
        if (!ReadFile(hs, e->vb1, CE_VBUF, &a, NULL) || !ReadFile(hd, e->vb2, CE_VBUF, &b, NULL)) { res = GetLastError(); break; }
        if (a != b || memcmp(e->vb1, e->vb2, a) != 0) { res = CE_ERR_MISMATCH; break; }
        if (a == 0) break;
        e->base += a;
        if (e->pr) e->pr->done = (LONG64)e->base;
    }
    CloseHandle(hs); CloseHandle(hd);
    return res;
}

// Un fichier. `replace` : un fichier du meme nom a l'arrivee part a la Corbeille (fusion).
// *made = 1 si le fichier est arrive.
static Rc copy_file(Eng *e, const wchar_t *s, const wchar_t *d, unsigned long long size, int replace, int *made) {
    *made = 0;
    set_cur(e->pr, s);
    if (replace) {   // un DOSSIER porte le nom : CopyFile2 dirait "acces refuse", pas "existe"
        DWORD a = GetFileAttributesW(d);
        if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) && !replace_out(e, d))
            return fail_item(e, s, d, GetLastError() ? GetLastError() : ERROR_ACCESS_DENIED);
    }
    COPYFILE2_EXTENDED_PARAMETERS xp;
    memset(&xp, 0, sizeof(xp));
    xp.dwSize = sizeof(xp);
    xp.dwCopyFlags = COPY_FILE_FAIL_IF_EXISTS;
    xp.pProgressRoutine = cf2_cb;
    xp.pvCallbackContext = e;
    unsigned long long base0 = e->base;
    HRESULT hr = CopyFile2(s, d, &xp);
    DWORD err = FAILED(hr) ? (HRESULT_FACILITY(hr) == FACILITY_WIN32 ? (DWORD)HRESULT_CODE(hr) : (DWORD)hr) : 0;
    if (err && replace && (err == ERROR_FILE_EXISTS || err == ERROR_ALREADY_EXISTS)) {
        if (!replace_out(e, d)) err = GetLastError() ? GetLastError() : ERROR_ACCESS_DENIED;
        else {
            e->base = base0;
            hr = CopyFile2(s, d, &xp);
            err = FAILED(hr) ? (HRESULT_FACILITY(hr) == FACILITY_WIN32 ? (DWORD)HRESULT_CODE(hr) : (DWORD)hr) : 0;
        }
    }
    // Ce fichier compte comme traite, reussi ou non : la barre avance d'autant.
    unsigned long long span = size * (e->verify ? 2u : 1u);
    if (err) {
        if (e->pr && e->pr->cancel) return R_CANCEL;   // CopyFile2 a retire le fichier entame
        if (err != ERROR_FILE_EXISTS && err != ERROR_ALREADY_EXISTS) del_file(d);   // un reste a nous
        e->base = base0 + span;
        if (e->pr) { e->pr->done = (LONG64)e->base; InterlockedIncrement(&e->pr->files_done); }
        return fail_item(e, s, d, err);
    }
    e->wrote = 1;
    e->base = base0 + size;
    if (e->pr) e->pr->done = (LONG64)e->base;
    if (e->verify) {
        if (e->pr) e->pr->verifying = 1;
        DWORD v = verify_file(e, s, d);
        if (e->pr) e->pr->verifying = 0;
        if (v == ERROR_CANCELLED) { *made = 1; return R_CANCEL; }
        if (v) {
            del_file(d);   // une copie fausse ne reste pas
            e->base = base0 + span;
            if (e->pr) { e->pr->done = (LONG64)e->base; InterlockedIncrement(&e->pr->files_done); }
            return fail_item(e, s, d, v);
        }
        e->verified++;
    }
    *made = 1;
    if (e->pr) InterlockedIncrement(&e->pr->files_done);
    // Deplacement : la source part une fois SA copie arrivee (et verifiee). Un echec ici laisse
    // deux exemplaires -- on le dit, rien n'est perdu.
    if (e->move && !del_file(s)) return fail_item(e, s, d, GetLastError());
    return R_OK;
}

// Un dossier et son contenu. `merge` : `d` existe peut-etre deja (fusion) -- les elements deja
// presents sont remplaces, et le journal recoit chaque element NOUVEAU ou REMPLACE (jamais un
// dossier qui existait avant nous). *made = 1 si `d` a ete CREE ici.
static Rc copy_dir(Eng *e, wchar_t *s, int sl, wchar_t *d, int dl, int depth, int merge, int *made) {
    *made = 0;
    if (depth >= CE_DEPTH_MAX) return fail_item(e, s, d, ERROR_FILENAME_EXCED_RANGE);
    // Le dossier d'origine sert de modele : attributs (cache, compresse...) repris.
    if (CreateDirectoryExW(s, d, NULL)) { *made = 1; e->wrote = 1; merge = 0; }
    else {
        DWORD err = GetLastError();
        DWORD at = GetFileAttributesW(d);
        if (!(merge && at != INVALID_FILE_ATTRIBUTES)) return fail_item(e, s, d, err);
        if (!(at & FILE_ATTRIBUTE_DIRECTORY)) {   // un FICHIER porte le nom : il est remplace
            if (!replace_out(e, d) || !CreateDirectoryExW(s, d, NULL)) return fail_item(e, s, d, GetLastError());
            *made = 1; e->wrote = 1; merge = 0;
        }
    }
    int wl = path_push(s, sl, CE_CAP, L"*");
    if (!wl) return fail_item(e, s, d, ERROR_FILENAME_EXCED_RANGE);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW(s, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
    s[sl] = 0;
    if (h == INVALID_HANDLE_VALUE) {
        DWORD err = GetLastError();
        if (err == ERROR_FILE_NOT_FOUND) { if (e->move) rm_dir(s); return R_OK; }   // vide
        return fail_item(e, s, d, err);
    }
    Rc rc = R_OK;
    do {
        if (is_dots(fd.cFileName)) continue;
        if (!ce_gate(e->pr)) { rc = R_CANCEL; break; }
        int ns = path_push(s, sl, CE_CAP, fd.cFileName);
        int nd = ns ? path_push(d, dl, CE_CAP, fd.cFileName) : 0;
        if (!ns || !nd) {
            s[sl] = 0; d[dl] = 0;
            rc = fail_item(e, s, d, ERROR_FILENAME_EXCED_RANGE);
            if (rc != R_OK) break;
            continue;
        }
        int child_made = 0;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            int cm = merge && GetFileAttributesW(d) != INVALID_FILE_ATTRIBUTES;
            rc = copy_dir(e, s, ns, d, nd, depth + 1, cm, &child_made);
        } else {
            rc = copy_file(e, s, d, ((unsigned long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow, merge, &child_made);
        }
        if (merge && child_made) eng_log(e, s, d);   // fusion : nouvel element (ou remplace)
        s[sl] = 0; d[dl] = 0;
        if (rc != R_OK) break;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    if (rc == R_OK && e->move) rm_dir(s);   // vide si tout est parti ; sinon ce qui a echoue y reste
    return rc;
}

// Deplacement sur le MEME volume dans un dossier existant (fusion) : chaque element est renomme
// a sa place ; un element du meme nom part a la Corbeille ; deux dossiers se fusionnent a leur tour.
static Rc move_merge(Eng *e, wchar_t *s, int sl, wchar_t *d, int dl, int depth) {
    if (depth >= CE_DEPTH_MAX) return fail_item(e, s, d, ERROR_FILENAME_EXCED_RANGE);
    int wl = path_push(s, sl, CE_CAP, L"*");
    if (!wl) return fail_item(e, s, d, ERROR_FILENAME_EXCED_RANGE);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW(s, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL, 0);
    s[sl] = 0;
    if (h == INVALID_HANDLE_VALUE) {
        DWORD err = GetLastError();
        if (err == ERROR_FILE_NOT_FOUND) { rm_dir(s); return R_OK; }
        return fail_item(e, s, d, err);
    }
    Rc rc = R_OK;
    do {
        if (is_dots(fd.cFileName)) continue;
        if (!ce_gate(e->pr)) { rc = R_CANCEL; break; }
        int ns = path_push(s, sl, CE_CAP, fd.cFileName);
        int nd = ns ? path_push(d, dl, CE_CAP, fd.cFileName) : 0;
        if (!ns || !nd) {
            s[sl] = 0; d[dl] = 0;
            rc = fail_item(e, s, d, ERROR_FILENAME_EXCED_RANGE);
            if (rc != R_OK) break;
            continue;
        }
        set_cur(e->pr, s);
        DWORD da = GetFileAttributesW(d);
        int sdir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        if (da != INVALID_FILE_ATTRIBUTES && sdir && (da & FILE_ATTRIBUTE_DIRECTORY) && !fd_is_link(&fd)) {
            rc = move_merge(e, s, ns, d, nd, depth + 1);
        } else if (da != INVALID_FILE_ATTRIBUTES && !replace_out(e, d)) {
            rc = fail_item(e, s, d, GetLastError() ? GetLastError() : ERROR_ACCESS_DENIED);
        } else if (MoveFileExW(s, d, 0)) {
            e->wrote = 1;
            eng_log(e, s, d);
        } else {
            rc = fail_item(e, s, d, GetLastError());
        }
        s[sl] = 0; d[dl] = 0;
        if (rc != R_OK) break;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    if (rc == R_OK) rm_dir(s);
    return rc;
}

// --- Pilotage ------------------------------------------------------------------------------------
enum { PLAN_SKIP = 0, PLAN_RENAME, PLAN_COPY };

static void notify_new(const wchar_t *dst, int dir) {
    SHChangeNotify(dir ? SHCNE_MKDIR : SHCNE_CREATE, SHCNF_PATHW, dst, NULL);
}

// Chemin d'arrivee de l'element i sous le nom `name` : dans `dest`, ou dans le dossier de dsts[i].
static int make_dst(const CopyReq *r, int i, const wchar_t *name, wchar_t *out) {
    if (r->dsts) {
        wcsncpy_s(out, CE_CAP, r->dsts[i], _TRUNCATE);
        wchar_t *bs = wcsrchr(out, L'\\');
        if (!bs) return 0;
        bs[1] = 0;
    } else {
        wcsncpy_s(out, CE_CAP, r->dest, _TRUNCATE);
    }
    return path_push(out, (int)wcslen(out), CE_CAP, name) != 0;
}

static const wchar_t *base_name(const CopyReq *r, int i) {
    if (r->dsts) return leaf_w(r->dsts[i]);
    if (r->names && r->names[i]) return r->names[i];
    return leaf_w(r->src[i]);
}

static int exists_w(const wchar_t *plain_path, wchar_t *xbuf) {
    return ext_w(plain_path, xbuf, CE_CAP) && GetFileAttributesW(xbuf) != INVALID_FILE_ATTRIBUTES;
}

CeStatus copyeng_run(const CopyReq *r, CopyResult *res) {
    memset(res, 0, sizeof(*res));
    CopyProgress *pr = r->pr;
    if (r->n <= 0) return res->st = CE_OK;
    Eng e;
    memset(&e, 0, sizeof(e));
    e.r = r; e.pr = pr; e.move = r->move; e.verify = r->verify;
    NameTab taken = { NULL, 0 };
    wchar_t **rename = NULL;   // nom d'arrivee choisi (garder les deux, copie sur soi), sinon NULL

    wchar_t *s = (wchar_t *)malloc(sizeof(wchar_t) * CE_CAP);
    wchar_t *d = (wchar_t *)malloc(sizeof(wchar_t) * CE_CAP);
    wchar_t *dp = (wchar_t *)malloc(sizeof(wchar_t) * CE_CAP);   // arrivee, sans prefixe
    e.tmp = (wchar_t *)malloc(sizeof(wchar_t) * CE_CAP);
    unsigned char *plan = (unsigned char *)calloc((size_t)r->n, 1);
    unsigned char *isdir = (unsigned char *)calloc((size_t)r->n, 1);
    unsigned char *conf = (unsigned char *)calloc((size_t)r->n, 1);    // 1 = nom pris, 2 = pris par un dossier
    unsigned char *act = (unsigned char *)calloc((size_t)r->n, 1);     // CE_ACT_REPLACE ou 0
    unsigned long long *size = (unsigned long long *)calloc((size_t)r->n, sizeof(unsigned long long));
    rename = (wchar_t **)calloc((size_t)r->n, sizeof(wchar_t *));
    {
        unsigned cap = 16;
        while (cap < (unsigned)r->n * 2u) cap <<= 1;
        taken.slot = (wchar_t **)calloc(cap, sizeof(wchar_t *));
        taken.mask = cap - 1;
    }
    if (r->verify) {
        e.vb1 = (unsigned char *)VirtualAlloc(NULL, CE_VBUF, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        e.vb2 = (unsigned char *)VirtualAlloc(NULL, CE_VBUF, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    }
    if (!s || !d || !dp || !e.tmp || !plan || !isdir || !conf || !act || !size || !rename || !taken.slot ||
        (r->verify && (!e.vb1 || !e.vb2))) {
        res->st = CE_ERROR; res->err = ERROR_NOT_ENOUGH_MEMORY;
        goto out;
    }
    if (!r->dsts) {   // dossier d'arrivee : il doit exister
        DWORD da = GetFileAttributesW(r->dest);
        if (da == INVALID_FILE_ATTRIBUTES || !(da & FILE_ATTRIBUTE_DIRECTORY)) {
            res->st = CE_ERROR; res->err = ERROR_PATH_NOT_FOUND;
            wcsncpy_s(res->path, 1024, r->dest, _TRUNCATE);
            goto out;
        }
    }
    if (pr) pr->scanning = 1;

    // 1) Examen, SANS rien toucher.
    int nconf = 0;
    for (int i = 0; i < r->n && res->st == CE_OK; i++) {
        const wchar_t *src = r->src[i];
        const wchar_t *name = base_name(r, i);
        if (!name[0] || !ext_w(src, s, CE_CAP)) { res->st = CE_FALLBACK; res->why = CEF_PATH; break; }
        // La source : disparue depuis la demande = ecartee sans bruit (le prochain affichage le dira).
        WIN32_FIND_DATAW fd;
        HANDLE fh = FindFirstFileExW(s, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL, 0);
        if (fh == INVALID_HANDLE_VALUE) { plan[i] = PLAN_SKIP; continue; }
        FindClose(fh);
        if (fd_is_link(&fd)) { res->st = CE_FALLBACK; res->why = CEF_LINK; break; }
        isdir[i] = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        size[i] = ((unsigned long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
        if (!make_dst(r, i, name, dp) || !ext_w(dp, d, CE_CAP)) { res->st = CE_FALLBACK; res->why = CEF_PATH; break; }
        // Un dossier copie dans lui-meme (ou un de ses sous-dossiers) ne finirait jamais.
        if (isdir[i]) {
            size_t sl = wcslen(src);
            while (sl > 0 && src[sl - 1] == L'\\') sl--;
            if (_wcsnicmp(dp, src, sl) == 0 && dp[sl] == L'\\') { res->st = CE_FALLBACK; res->why = CEF_INSIDE; break; }
        }
        // Sur lui-meme : un deplacement n'a rien a faire, une copie prend un nom de copie.
        if (_wcsicmp(dp, src) == 0) {
            if (r->move) { plan[i] = PLAN_SKIP; continue; }
            wchar_t nm[MAX_PATH];
            for (int k = 1; k < 10000; k++) {
                if (r->self_name) r->self_name(r->ctx, leaf_w(src), k, nm, MAX_PATH);
                else keep_name(leaf_w(src), k + 1, isdir[i], nm, MAX_PATH);
                if (make_dst(r, i, nm, dp) && !exists_w(dp, d) && nametab_take(&taken, dp)) break;
            }
            rename[i] = _wcsdup(nm);
            if (!rename[i]) { res->st = CE_ERROR; res->err = ERROR_NOT_ENOUGH_MEMORY; goto out; }   // sinon : le nom d'origine
        } else if (GetFileAttributesW(d) != INVALID_FILE_ATTRIBUTES) {
            DWORD da = GetFileAttributesW(d);
            conf[i] = (da & FILE_ATTRIBUTE_DIRECTORY) ? 2 : 1;
            nconf++;
        } else if (!nametab_take(&taken, dp)) {
            // Deux elements du lot visent le meme nom : le second prend un nom de copie.
            wchar_t nm[MAX_PATH];
            for (int k = 1; k < 10000; k++) {
                if (r->self_name) r->self_name(r->ctx, name, k, nm, MAX_PATH);
                else keep_name(name, k + 1, isdir[i], nm, MAX_PATH);
                if (make_dst(r, i, nm, dp) && !exists_w(dp, d) && nametab_take(&taken, dp)) break;
            }
            rename[i] = _wcsdup(nm);
            if (!rename[i]) { res->st = CE_ERROR; res->err = ERROR_NOT_ENOUGH_MEMORY; goto out; }   // sinon : le nom d'origine
        }
        plan[i] = PLAN_COPY;
        // Deplacement sur le meme volume : un simple renommage.
        if (r->move && !r->force_copy) {
            wchar_t vs[MAX_PATH], vd[MAX_PATH], par[MAX_PATH];
            wcsncpy_s(par, MAX_PATH, dp, _TRUNCATE);
            wchar_t *bs = wcsrchr(par, L'\\');
            if (bs) bs[1] = 0;
            if (GetVolumePathNameW(src, vs, MAX_PATH) && GetVolumePathNameW(par, vd, MAX_PATH) && _wcsicmp(vs, vd) == 0)
                plan[i] = PLAN_RENAME;
        }
    }
    if (res->st != CE_OK) goto out;

    // 2) Les questions, toutes maintenant : la copie tournera ensuite sans rien demander.
    for (int i = 0, k = 0; i < r->n && nconf > 0; i++) {
        if (!conf[i] || plan[i] == PLAN_SKIP) continue;
        k++;
        if (!r->ask) { res->st = CE_FALLBACK; res->why = CEF_CONFLICT; goto out; }
        make_dst(r, i, base_name(r, i), dp);
        CeAct a = r->ask(r->ctx, r->src[i], dp, isdir[i], conf[i] == 2, nconf - k);
        if (a == CE_ACT_CANCEL) { res->st = CE_CANCELED; goto out; }
        if (a == CE_ACT_SKIP) { plan[i] = PLAN_SKIP; res->skipped++; continue; }
        if (a == CE_ACT_REPLACE) {
            if (!nametab_take(&taken, dp)) a = CE_ACT_KEEP;   // deja vise par un autre element du lot
            else { act[i] = CE_ACT_REPLACE; continue; }
        }
        // Garder les deux : "nom (2)", libre sur le disque ET dans le lot.
        wchar_t nm[MAX_PATH];
        for (int kk = 2; kk < 10000; kk++) {
            keep_name(base_name(r, i), kk, isdir[i], nm, MAX_PATH);
            if (make_dst(r, i, nm, dp) && !exists_w(dp, d) && nametab_take(&taken, dp)) break;
        }
        rename[i] = _wcsdup(nm);
        if (!rename[i]) { res->st = CE_ERROR; res->err = ERROR_NOT_ENOUGH_MEMORY; goto out; }   // sinon : le nom d'origine
    }

    // 3) Releve des tailles (copies seulement : un renommage ne deplace aucun octet).
    unsigned long long total = 0;
    long files = 0;
    for (int i = 0; i < r->n; i++) {
        if (plan[i] != PLAN_COPY) continue;
        if (isdir[i]) {
            Scan sc = { 0, 0, 0, 0 };
            ext_w(r->src[i], s, CE_CAP);
            scan_dir(s, (int)wcslen(s), CE_CAP, 0, &sc, pr);
            if (sc.link) { res->st = CE_FALLBACK; res->why = CEF_LINK; goto out; }
            if (sc.deep) { res->st = CE_FALLBACK; res->why = CEF_PATH; goto out; }
            size[i] = sc.bytes;
            files += sc.files;
        } else files++;
        total += size[i];
        if (pr && pr->cancel) { res->st = CE_CANCELED; goto out; }
    }
    if (pr) {
        pr->total = (LONG64)(total * (r->verify ? 2u : 1u));
        pr->files_total = files;
        pr->scanning = 0;
    }
    // Place libre : refuser d'emblee plutot qu'apres avoir rempli le disque.
    if (total > 0 && !r->dsts) {
        ULARGE_INTEGER avail;
        if (GetDiskFreeSpaceExW(r->dest, &avail, NULL, NULL) && avail.QuadPart < total) {
            res->st = CE_ERROR; res->err = ERROR_DISK_FULL;
            wcsncpy_s(res->path, 1024, r->dest, _TRUNCATE);
            goto out;
        }
    }

    // 4) Execution, element par element. Le chronometre part maintenant : le temps passe a
    //    repondre aux questions n'a rien a faire dans le debit.
    if (pr) pr->t0 = GetTickCount64();
    for (int i = 0; i < r->n; i++) {
        if (plan[i] == PLAN_SKIP) continue;
        res->at = i;
        if (!ce_gate(pr)) { res->st = CE_CANCELED; goto out; }
        const wchar_t *src = r->src[i];
        make_dst(r, i, rename[i] ? rename[i] : base_name(r, i), dp);   // rename[i] nul = pas de conflit
        int sl = ext_w(src, s, CE_CAP), dl = ext_w(dp, d, CE_CAP);
        set_cur(pr, src);
        int merge = act[i] == CE_ACT_REPLACE && isdir[i] && conf[i] == 2;
        Rc rc = R_OK;

        if (plan[i] == PLAN_RENAME) {
            if (merge) {
                rc = move_merge(&e, s, sl, d, dl, 0);
                if (rc == R_OK) { res->done++; continue; }
                goto stop;
            }
            if (act[i] == CE_ACT_REPLACE && !replace_out(&e, d)) {
                rc = fail_item(&e, s, d, GetLastError() ? GetLastError() : ERROR_ACCESS_DENIED);
                if (rc == R_OK) continue;
                goto stop;
            }
            if (MoveFileExW(s, d, 0)) {
                e.wrote = 1;
                SHChangeNotify(isdir[i] ? SHCNE_RENAMEFOLDER : SHCNE_RENAMEITEM, SHCNF_PATHW, src, dp);
                eng_log(&e, s, d);
                res->done++;
                continue;
            }
            DWORD err = GetLastError();
            if (err != ERROR_NOT_SAME_DEVICE) {
                rc = fail_item(&e, s, d, err);
                if (rc == R_OK) continue;
                goto stop;
            }
            // Volume monte dans un dossier, par exemple : ce n'etait pas le meme volume. On copie.
        } else if (act[i] == CE_ACT_REPLACE && !merge && !replace_out(&e, d)) {
            rc = fail_item(&e, s, d, GetLastError() ? GetLastError() : ERROR_ACCESS_DENIED);
            if (rc == R_OK) continue;
            goto stop;
        }

        int made = 0;
        if (isdir[i]) rc = copy_dir(&e, s, sl, d, dl, 0, merge, &made);
        else          rc = copy_file(&e, s, d, size[i], 0, &made);
        if (rc == R_OK) {
            if (!merge && made) {
                notify_new(dp, isdir[i]);
                if (e.move) SHChangeNotify(isdir[i] ? SHCNE_RMDIR : SHCNE_DELETE, SHCNF_PATHW, src, NULL);
                eng_log(&e, s, d);
            }
            if (made || merge) res->done++;
            continue;
        }
        // Arret au milieu d'un element. Une COPIE retire ce qu'elle avait commence (une moitie de
        // dossier ne vaut pas mieux que rien, et l'original est intact). Un DEPLACEMENT ne le peut
        // pas : ses sources sont deja parties fichier par fichier -- la partie arrivee reste, au
        // journal, et Ctrl+Z la ramene.
        if (made && !merge) {
            if (!e.move && rc != R_DENIED) { ext_w(dp, d, CE_CAP); del_tree(d, (int)wcslen(d), CE_CAP, 0); }
            else eng_log(&e, s, d);
        }
    stop:
        res->st = rc == R_CANCEL ? CE_CANCELED : rc == R_DENIED ? CE_DENIED : CE_ERROR;
        if (rc == R_FATAL || rc == R_DENIED) { res->err = e.err; wcsncpy_s(res->path, 1024, e.errpath, _TRUNCATE); }
        goto out;
    }
    res->at = r->n;
    res->st = CE_OK;

out:
    res->failed = e.failed;
    res->verified = e.verified;
    if (pr) { pr->scanning = 0; pr->verifying = 0; }
    if (taken.slot) { for (unsigned i = 0; i <= taken.mask; i++) free(taken.slot[i]); free(taken.slot); }
    if (rename) { for (int i = 0; i < r->n; i++) free(rename[i]); free(rename); }
    if (e.vb1) VirtualFree(e.vb1, 0, MEM_RELEASE);
    if (e.vb2) VirtualFree(e.vb2, 0, MEM_RELEASE);
    free(s); free(d); free(dp); free(e.tmp); free(plan); free(isdir); free(conf); free(act); free(size);
    return res->st;
}
