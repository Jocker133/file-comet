#include "treefind.h"
#include "pool.h"
#include "filter.h"
#include "app.h"      // g_hwnd

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

// --- Etat partage jobs <-> thread UI ---------------------------------------------------------
static CRITICAL_SECTION g_lock;

// Generation : incrementee a chaque nouvelle demande. Un job dont la generation n'est plus la
// courante depose quand meme son resultat, mais il sera jete -- l'utilisateur a tape une lettre
// de plus entre-temps, sa reponse ne concerne plus la question posee.
static volatile LONG g_gen;
static volatile LONG g_busy;

// Question en cours (ecrite par l'UI, lue par l'UI seule : le job en recoit une copie).
static char g_req_dir[1024];
static char g_req_filter[256];

// Reponse deposee par le job.
static char g_out[TREEFIND_MAX][1024];
static int  g_out_n;
static int  g_out_trunc;
static int  g_out_gen;
static int  g_out_ready;

// Reponse publiee (thread UI).
static char g_pub[TREEFIND_MAX][1024];
static int  g_pub_n;
static int  g_pub_trunc;

void treefind_init(void)     { InitializeCriticalSection(&g_lock); }
void treefind_shutdown(void) { DeleteCriticalSection(&g_lock); }

int treefind_count(void)     { return g_pub_n; }
const char *treefind_at(int i) { return (i >= 0 && i < g_pub_n) ? g_pub[i] : ""; }
int treefind_truncated(void) { return g_pub_trunc; }
int treefind_busy(void)      { return InterlockedCompareExchange(&g_busy, 0, 0) != 0; }

typedef struct {
    char  dir[1024];
    char  filter[256];
    LONG  gen;
} FindReq;

// Contexte du parcours : ce qui doit vivre a travers toute la recursion.
typedef struct {
    const char *filter;
    LONG        gen;
    int         n;        // dossiers retenus
    int         trunc;
    int         visited;
    char      (*out)[1024];
} FindCtx;

// Parcourt `wdir` et renvoie 1 si le sous-arbre contient au moins une correspondance.
// Un dossier n'est ajoute a la liste que si SON contenu en contient une : lui-meme, s'il
// correspond, s'affiche deja sans etre ouvert (un dossier qui correspond est un resultat, pas
// un chemin vers un resultat).
static int tf_scan(FindCtx *c, const wchar_t *wdir, const char *udir, int depth) {
    if (depth > 32) return 0;                    // garde-fou : chemins pathologiques
    if (c->gen != InterlockedCompareExchange(&g_gen, 0, 0)) return 0;   // question perimee
    if (pool_aborting()) return 0;

    wchar_t pat[1024];
    _snwprintf(pat, 1024, L"%ls\\*", wdir); pat[1023] = 0;

    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;

    int found = 0;
    do {
        if (fd.cFileName[0] == L'.' &&
            (fd.cFileName[1] == 0 || (fd.cFileName[1] == L'.' && fd.cFileName[2] == 0))) continue;
        if (++c->visited > TREEFIND_BUDGET) { c->trunc = 1; break; }
        if (pool_aborting()) break;

        char uname[520];
        if (WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, uname, sizeof(uname), NULL, NULL) == 0)
            continue;

        if (filter_match(uname, c->filter)) found = 1;

        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
            !(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {   // pas de boucle par jonction
            wchar_t wchild[1024];
            char    uchild[1024];
            _snwprintf(wchild, 1024, L"%ls\\%ls", wdir, fd.cFileName); wchild[1023] = 0;
            snprintf(uchild, sizeof(uchild), "%s\\%s", udir, uname);

            if (tf_scan(c, wchild, uchild, depth + 1)) {
                found = 1;
                if (c->n < TREEFIND_MAX) snprintf(c->out[c->n++], 1024, "%s", uchild);
                else                     c->trunc = 1;
            }
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return found;
}

static void CALLBACK tf_work(PTP_CALLBACK_INSTANCE inst, void *ctx, PTP_WORK work) {
    (void)inst;
    FindReq *req = (FindReq *)ctx;

    static char scratch[TREEFIND_MAX][1024];   // un seul job a la fois (voir treefind_request)
    FindCtx c = { req->filter, req->gen, 0, 0, 0, scratch };

    wchar_t wdir[1024];
    if (MultiByteToWideChar(CP_UTF8, 0, req->dir, -1, wdir, 1024) != 0) {
        size_t n = wcslen(wdir);
        while (n > 3 && wdir[n - 1] == L'\\') wdir[--n] = 0;   // pas d'antislash final
        tf_scan(&c, wdir, req->dir, 0);
    }

    EnterCriticalSection(&g_lock);
    // Les dossiers sont produits en ordre POST-fixe (enfant avant parent) : on les remet a
    // l'endroit, sinon deplier un enfant avant son parent ne revelerait rien.
    g_out_n = c.n;
    for (int i = 0; i < c.n; i++) snprintf(g_out[i], 1024, "%s", scratch[c.n - 1 - i]);
    g_out_trunc = c.trunc;
    g_out_gen   = (int)req->gen;
    g_out_ready = 1;
    LeaveCriticalSection(&g_lock);

    free(req);
    InterlockedExchange(&g_busy, 0);
    if (g_hwnd) PostMessageA(g_hwnd, WM_APP, 0, 0);
    CloseThreadpoolWork(work);
}

void treefind_request(const char *dir, const char *filter) {
    if (!filter || !filter[0]) {          // plus de filtre : la reponse n'a plus d'objet
        if (g_req_filter[0]) {
            g_req_dir[0] = g_req_filter[0] = 0;
            g_pub_n = 0; g_pub_trunc = 0;
            InterlockedIncrement(&g_gen);
        }
        return;
    }
    if (strcmp(g_req_dir, dir) == 0 && strcmp(g_req_filter, filter) == 0) return;   // deja pose

    snprintf(g_req_dir,    sizeof(g_req_dir),    "%s", dir);
    snprintf(g_req_filter, sizeof(g_req_filter), "%s", filter);
    g_pub_n = 0; g_pub_trunc = 0;

    LONG gen = InterlockedIncrement(&g_gen);
    // UN SEUL parcours a la fois : le precedent devient caduc des que la generation change, le
    // laisser finir ne sert a rien. C'est aussi ce qui autorise le tampon statique du job.
    if (InterlockedCompareExchange(&g_busy, 1, 0) != 0) return;

    FindReq *req = (FindReq *)malloc(sizeof(FindReq));
    if (!req) { InterlockedExchange(&g_busy, 0); return; }
    snprintf(req->dir,    sizeof(req->dir),    "%s", dir);
    snprintf(req->filter, sizeof(req->filter), "%s", filter);
    req->gen = gen;
    pool_submit(tf_work, req);
}

int treefind_consume(void) {
    int ready = 0, gen = 0;
    EnterCriticalSection(&g_lock);
    if (g_out_ready) {
        ready = 1; g_out_ready = 0;
        gen = g_out_gen;
        g_pub_n = g_out_n; g_pub_trunc = g_out_trunc;
        for (int i = 0; i < g_out_n; i++) snprintf(g_pub[i], 1024, "%s", g_out[i]);
    }
    LeaveCriticalSection(&g_lock);
    if (!ready) return 0;
    if (gen != (int)InterlockedCompareExchange(&g_gen, 0, 0)) {   // reponse a une question perimee
        g_pub_n = 0; g_pub_trunc = 0;
        // La question courante n'a pas encore ete posee (un seul job a la fois) : on la repose.
        char d[1024], f[256];
        snprintf(d, sizeof(d), "%s", g_req_dir);
        snprintf(f, sizeof(f), "%s", g_req_filter);
        g_req_dir[0] = g_req_filter[0] = 0;
        treefind_request(d, f);
        return 0;
    }
    return 1;
}
