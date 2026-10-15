#include "shellmenu.h"
#include <shlobj.h>      // IShellFolder, SHParseDisplayName, SHBindToParent, IContextMenu(2)
#include <stdio.h>       // snprintf
#include <string.h>
#include "app.h"         // LOG
#include <shlwapi.h>     // AssocQueryStringW (nom convivial d'un type de fichier)
#include <shellapi.h>    // ExtractIconExW (icone d'un verbe lue au registre)
#pragma comment(lib, "shlwapi.lib")

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")    // CoTaskMemFree
#pragma comment(lib, "uuid.lib")     // IID_IShellFolder / IID_IContextMenu(2)

// Plage d'identifiants de commande passee a QueryContextMenu. L'offset d'une commande =
// (wID de l'item) - ID_FIRST ; c'est cet offset qu'attendent GetCommandString/InvokeCommand.
#define ID_FIRST 1
#define ID_LAST  0x7FFF

// ===================== Thread dedie aux appels COM du shell =====================
// POURQUOI un thread a part : les extensions du shell appellent SetCursor(WAIT) pendant
// QueryContextMenu. Un SetCursor n'affecte le curseur AFFICHE que s'il vient du thread qui
// possede la fenetre sous le pointeur. Fait depuis le thread UI, il collait donc un curseur de
// chargement a chaque clic droit (~100-160 ms mesures sur le menu d'item) ; fait depuis un
// thread a part, il reste sans effet visible.
//
// Ce thread est une STA COM et devient le PROPRIETAIRE EXCLUSIF de tous les IContextMenu :
// build, expand, invoke et free passent par lui (un objet COM STA n'est utilisable que depuis
// le thread qui l'a cree). Le thread UI poste une requete et attend.
//
// --- Chien de garde ---------------------------------------------------------------------
// Ce menu charge les extensions du shell TIERCES dans notre processus, et rien n'oblige l'une
// d'elles a rendre la main : un partage reseau qui expire, une extension cloud cassee, une
// boite de dialogue ouverte au mauvais endroit, et QueryContextMenu ne revient jamais. Le
// thread UI attendait ici SANS limite -- l'application entiere gelait, definitivement.
//
// Meme remede que pour les miniatures (cf. render/thumbs.c) : passe le delai, on ABANDONNE le
// thread au lieu de le tuer. TerminateThread laisserait pris les verrous que le shell detient
// a cet instant, y compris ceux qu'il PARTAGE avec les autres applications de la session : on
// soignerait notre menu en cassant celui de tout le monde.
//
// Trois regles rendent l'abandon sur :
//   1. Le thread ecrit dans SON tampon et lit SA copie du chemin, jamais la memoire de
//      l'appelant -- sinon un revenant ecrirait dans un tableau que l'UI a deja repris.
//   2. La propriete du resultat bascule par un echange ATOMIQUE : un seul des deux le lit.
//   3. Tant que l'abandonne n'est pas revenu, on n'en demarre PAS un neuf. Il tient encore
//      g_cm / g_hmenu ; deux threads sur ces globales, c'est une double liberation.
//
// Pendant ce temps le clic droit perd les verbes du shell, mais garde les notres. Degradation
// visible, et de loin preferable a une fenetre qui ne repond plus.
enum { SHOP_NONE = 0, SHOP_BUILD, SHOP_BUILD_BG, SHOP_EXPAND, SHOP_INVOKE, SHOP_FREE,
       SHOP_NEW_BUILD, SHOP_NEW_INVOKE, SHOP_WARM_DIR, SHOP_BUILD_MULTI, SHOP_STARTUP_WARM,
       SHOP_QUIT };

#define SH_TIMEOUT_MS   5000   // large : un premier chargement d'extensions sur disque lent tient dedans
// Delai de garde d'une requete ASYNCHRONE. Personne ne l'attend : depasser 5 s ne fige rien, cela
// retarde seulement l'arrivee des verbes. Or des extensions examinent chaque element de la
// selection, et une selection de plusieurs milliers peut legitimement y passer davantage. On
// n'abandonne donc le thread que lorsqu'il est vraisemblablement BLOQUE, pas simplement occupe.
#define SH_ASYNC_TIMEOUT_MS 30000
#define SH_ABANDON_MAX  3      // au-dela, la chaine d'extensions de la machine est malade
#define SH_ITEMS_CAP    64     // >= la plus grande capacite demandee par les appelants

typedef struct ShellReq {
    int   op;
    const char    *path;      // BUILD / BUILD_BG / PREWARM / NEW_BUILD / NEW_PREWARM
    ShellMenuItem *items;     // cote UI seulement : ou recopier le resultat
    int            cap;
    void          *hsub;      // EXPAND
    int            pos;       // EXPAND
    int            cmd;       // INVOKE
    HWND           owner;     // INVOKE ; WARM_DIR / BUILD_MULTI : fenetre a reveiller (WM_APP)
    int            result;
    char          *multi;     // BUILD_MULTI : chemins UTF-8 bout a bout (separes par '\0'),
    int            multi_n;   //   sur le tas -- POSSEDES PAR LE THREAD, qui les libere (cf. regle 1)
} ShellReq;

typedef struct ShellCtx {
    HANDLE        go;                    // UI -> thread : du travail
    HANDLE        done;                  // thread -> UI : resultat pose
    ShellReq      req;                   // ecrite AVANT SetEvent(go)
    char          path[1024];            // COPIE du chemin (cf. regle 1)
    ShellMenuItem items[SH_ITEMS_CAP];   // tampon du THREAD (cf. regle 1)
    volatile LONG state;                 // 0 en cours | 1 le thread a rendu | 2 l'UI a renonce
    volatile LONG back;                  // 1 = l'abandonne est enfin revenu (donc inerte)
} ShellCtx;

static ShellCtx *g_sh       = NULL;   // contexte courant (NULL = aucun thread vivant)
static ShellCtx *g_sh_lost  = NULL;   // contexte abandonne, tant qu'il n'est pas revenu
static int       g_sh_ever  = 0;      // un thread a-t-il deja existe ? (shellmenu_free)
static int       g_sh_abandons = 0;
static ShellReq  g_pending;           // requete en cours de composition (facades -> shell_call)
// Requete partie SANS que l'UI l'attende (shellmenu_warm_dir_async). Tant qu'elle court, le
// thread est occupe : un appel synchrone commence par attendre sa fin (shell_async_settle).
static int       g_sh_async    = 0;
static ULONGLONG g_sh_async_t0 = 0;
static int       g_sh_async_op = 0;       // l'operation en vol (WARM_DIR / BUILD_MULTI)
static int       g_sh_async_ticket = 0;   // son numero (BUILD_MULTI)
// Resultat d'un BUILD_MULTI, RECOPIE cote interface des que sa fin est constatee -- par n'importe
// quel appel, pas seulement par celui qui l'attend : un appel synchrone qui passerait avant
// reutiliserait le tampon du thread et effacerait ces verbes.
// Prechauffage du demarrage : 0 jamais demande, 1 en vol, 2 termine (ou sans objet).
static int           s_startup_warm = 0;
static int           s_multi_seq = 0;
static int           s_multi_done_ticket = 0;      // ticket dont le resultat est ci-dessous
static int           s_multi_failed_ticket = 0;    // ticket abandonne (thread bloque)
static int           s_multi_n = 0;
static int           s_multi_missing = 0;
static ShellMenuItem s_multi_items[SH_ITEMS_CAP];
// L'element du dernier shellmenu_build est-il INTROUVABLE (disparu depuis son affichage) ? Ecrit
// par le thread du shell, lu par l'interface APRES le retour de l'appel synchrone.
static volatile LONG s_last_missing = 0;

// Implementations REELLES (executees sur le thread dedie uniquement).
static int  shellmenu_build_impl(const char *path, ShellMenuItem *items, int cap);
static int  shellmenu_build_multi_impl(const char *multi, int n, ShellMenuItem *items, int cap);
static int  shellmenu_fill_from_cm(const char *what, const char *label, ShellMenuItem *items, int cap);
static int  shellmenu_build_bg_impl(const char *folder, ShellMenuItem *items, int cap);
static int  shellmenu_expand_impl(void *hsub, int pos, ShellMenuItem *out, int cap);
static void shellmenu_invoke_impl(int cmd, HWND owner);
static void shellmenu_free_impl(void);
static void shellmenu_prewarm_impl(const char *path);
static int  shellnew_build_impl(const char *folder, ShellMenuItem *items, int cap);
static void shellnew_invoke_impl(int cmd, HWND owner);
static void shellnew_prewarm_impl(const char *folder);
static void shell_forget_state(void);   // defini avec les globales qu'il oublie

// ISOLATION DES EXTENSIONS TIERCES. Tout ce que le shell execute pour nous -- QueryContextMenu,
// GetCommandString, InvokeCommand, les sous-menus, le menu "Nouveau" -- tourne DANS NOTRE
// PROCESSUS, avec le code de n'importe quel logiciel qui s'est inscrit dans le menu contextuel.
// L'un d'eux plante, et l'application entiere meurt, sans qu'on ait rien fait. Le filtre ci-dessous
// rattrape l'exception sur ce thread, NOMME LE MODULE fautif dans le journal (c'est ce qu'un
// utilisateur ne peut pas obtenir autrement qu'en analysant un dump), et rend une reponse vide :
// le menu s'affiche sans les verbes du shell, l'application continue.
//
// Apres l'exception, les objets COM sont dans un etat inconnu : on les OUBLIE (shell_forget_state)
// plutot que de les liberer -- un Release sur un objet dont le code vient de planter est le
// meilleur moyen de planter une seconde fois. La fuite est assumee, et rare.
static LONG shell_guard_filter(EXCEPTION_POINTERS *ep) {
    unsigned code = (ep && ep->ExceptionRecord) ? (unsigned)ep->ExceptionRecord->ExceptionCode : 0u;
    void *addr = (ep && ep->ExceptionRecord) ? ep->ExceptionRecord->ExceptionAddress : NULL;
    char modu[512] = "?";
    HMODULE hm = NULL;
    if (addr && GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                   (LPCWSTR)addr, &hm) && hm) {
        wchar_t w[512];
        if (GetModuleFileNameW(hm, w, 512)) WideCharToMultiByte(CP_UTF8, 0, w, -1, modu, sizeof(modu), NULL, NULL);
    }
    LOG("EXTENSION DU SHELL PLANTEE : exception 0x%08X a %p dans %s -- menu rendu sans ses verbes", code, addr, modu);
    return EXCEPTION_EXECUTE_HANDLER;
}

static DWORD WINAPI shell_thread_run(void *arg) {
    ShellCtx *c = (ShellCtx *)arg;
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    for (;;) {
        // Une STA DOIT pomper ses messages : sans ca, InvokeCommand (qui fait du marshaling, et
        // parfois du DDE pour les verbes shell) se bloque -- observe, l'appli entiere figeait.
        for (;;) {
            DWORD wr = MsgWaitForMultipleObjects(1, &c->go, FALSE, INFINITE, QS_ALLINPUT);
            if (wr == WAIT_OBJECT_0) break;              // requete a traiter
            MSG m;
            while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
        }
        ShellReq *r = &c->req;
        if (r->op == SHOP_QUIT) { SetEvent(c->done); break; }
        __try {
            switch (r->op) {
                case SHOP_BUILD:       r->result = shellmenu_build_impl(c->path, c->items, r->cap); break;
                case SHOP_BUILD_BG:    r->result = shellmenu_build_bg_impl(c->path, c->items, r->cap); break;
                case SHOP_EXPAND:      r->result = shellmenu_expand_impl(r->hsub, r->pos, c->items, r->cap); break;
                case SHOP_INVOKE:      shellmenu_invoke_impl(r->cmd, r->owner); break;
                case SHOP_FREE:        shellmenu_free_impl(); break;
                case SHOP_NEW_BUILD:   r->result = shellnew_build_impl(c->path, c->items, r->cap); break;
                case SHOP_NEW_INVOKE:  shellnew_invoke_impl(r->cmd, r->owner); break;
                case SHOP_WARM_DIR:    // resultats jetes : seuls comptent les caches ainsi remplis
                    shellmenu_build_bg_impl(c->path, c->items, r->cap);
                    shellnew_build_impl(c->path, c->items, r->cap);
                    r->result = 0;
                    break;
                case SHOP_BUILD_MULTI: r->result = shellmenu_build_multi_impl(r->multi, r->multi_n, c->items, r->cap); break;
                case SHOP_STARTUP_WARM:   // charge les DLL d'extensions ; resultats jetes
                    shellmenu_prewarm_impl(c->path);
                    shellnew_prewarm_impl(c->path);
                    r->result = 0;
                    break;
                default: break;
            }
        } __except (shell_guard_filter(GetExceptionInformation())) {
            r->result = 0;
            shell_forget_state();
        }
        if (r->multi) { free(r->multi); r->multi = NULL; }   // a nous, quoi qu'il soit arrive
        // Bascule ATOMIQUE : elle designe lequel des deux threads possede le resultat. Si l'UI
        // a deja renonce (state == 2), plus personne ne viendra le lire -- on se declare
        // inerte et on quitte la boucle. Notre evenement `go` n'est plus signale par personne,
        // et c'est ce retour qui autorise l'UI a repartir sur un thread neuf.
        if (InterlockedCompareExchange(&c->state, 1, 0) != 0) {
            InterlockedExchange(&c->back, 1);
            break;
        }
        SetEvent(c->done);
        // Personne n'attend une requete asynchrone : on reveille la boucle, qui dort peut-etre.
        if ((r->op == SHOP_WARM_DIR || r->op == SHOP_BUILD_MULTI || r->op == SHOP_STARTUP_WARM) && r->owner)
            PostMessageW(r->owner, WM_APP, 0, 0);
    }
    CoUninitialize();
    return 0;
}

// Recupere un thread abandonne s'il est enfin revenu. 1 = on peut travailler.
static int shell_thread_ready(void) {
    if (g_sh_lost) {
        if (!InterlockedCompareExchange(&g_sh_lost->back, 0, 0)) return 0;   // toujours dedans
        CloseHandle(g_sh_lost->go);
        CloseHandle(g_sh_lost->done);
        free(g_sh_lost);
        g_sh_lost = NULL;
        // Ses objets COM partent avec lui : un objet d'STA ne se libere QUE depuis le thread
        // qui l'a cree, donc on ne peut pas les rendre -- on oublie les pointeurs et le thread
        // neuf repart d'un menu vierge.
        shell_forget_state();
        LOG("shellmenu: le thread abandonne est enfin revenu, contexte recupere");
    }
    if (g_sh_abandons >= SH_ABANDON_MAX) return 0;   // machine malade : on n'insiste plus
    if (g_sh) return 1;

    ShellCtx *c = (ShellCtx *)calloc(1, sizeof(ShellCtx));
    if (!c) return 0;
    c->go   = CreateEventW(NULL, FALSE, FALSE, NULL);   // auto-reset : un reveil = un travail
    c->done = CreateEventW(NULL, FALSE, FALSE, NULL);
    HANDLE t = (c->go && c->done) ? CreateThread(NULL, 0, shell_thread_run, c, 0, NULL) : NULL;
    if (!t) {
        if (c->go)   CloseHandle(c->go);
        if (c->done) CloseHandle(c->done);
        free(c);
        return 0;
    }
    CloseHandle(t);   // on ne rejoint jamais ce thread : il peut avoir a etre abandonne
    g_sh = c;
    g_sh_ever = 1;
    return 1;
}

// Le thread n'a pas rendu dans les temps : on RENONCE a son resultat. 1 = abandonne ; 0 = il a
// fini dans l'intervalle (l'echange atomique a echoue), son resultat est donc lisible.
static int shell_abandon(ShellCtx *c) {
    if (InterlockedCompareExchange(&c->state, 2, 0) == 0) {
        g_sh_abandons++;
        LOG("shellmenu: extension bloquee au-dela de %d ms, thread abandonne (%d/%d)",
            SH_TIMEOUT_MS, g_sh_abandons, SH_ABANDON_MAX);
        if (g_sh_abandons >= SH_ABANDON_MAX)
            LOG("shellmenu: %d abandons -- la chaine d'extensions de la machine est malade, "
                "les verbes du shell sont abandonnes pour cette session", SH_ABANDON_MAX);
        g_sh_lost = c;
        g_sh = NULL;
        return 1;
    }
    // Course perdue de justesse : son SetEvent est l'instruction suivante.
    WaitForSingleObject(c->done, 1000);
    return 0;
}

// Attend au plus `wait_ms` la fin de la requete asynchrone en vol, sans jamais depasser le delai
// de garde compte depuis son depart. 1 = plus rien en vol (finie ou abandonnee) ; 0 = elle court.
// Fin d'une requete asynchrone constatee (thread revenu) : le resultat d'un BUILD_MULTI est
// recopie TOUT DE SUITE, avant que le tampon du thread ne serve a autre chose.
static void shell_async_finished(ShellCtx *c) {
    if (g_sh_async_op == SHOP_BUILD_MULTI) {
        int n = c->req.result;
        if (n < 0) n = 0;
        if (n > SH_ITEMS_CAP) n = SH_ITEMS_CAP;
        if (n > 0) memcpy(s_multi_items, c->items, (size_t)n * sizeof(ShellMenuItem));
        s_multi_n = n;
        s_multi_missing = (int)s_last_missing;
        s_multi_done_ticket = g_sh_async_ticket;
    }
    if (g_sh_async_op == SHOP_STARTUP_WARM) s_startup_warm = 2;
    g_sh_async = 0;
}

// Requete asynchrone perdue (thread disparu ou abandonne) : ceux qui l'attendaient le savent.
static void shell_async_dropped(void) {
    if (g_sh_async_op == SHOP_BUILD_MULTI)  s_multi_failed_ticket = g_sh_async_ticket;
    if (g_sh_async_op == SHOP_STARTUP_WARM) s_startup_warm = 2;   // rien a attendre de plus
    g_sh_async = 0;
}

static int shell_async_settle(DWORD wait_ms) {
    if (!g_sh_async) return 1;
    ShellCtx *c = g_sh;
    if (!c) { shell_async_dropped(); return 1; }
    ULONGLONG el = GetTickCount64() - g_sh_async_t0;
    DWORD left = el >= SH_ASYNC_TIMEOUT_MS ? 0 : (DWORD)(SH_ASYNC_TIMEOUT_MS - el);
    if (wait_ms > left) wait_ms = left;
    int ok;
    if (wait_ms == 0) {
        ok = (WaitForSingleObject(c->done, 0) == WAIT_OBJECT_0);
    } else {
        DWORD idx = 0;
        HRESULT hr = CoWaitForMultipleHandles(COWAIT_DEFAULT, wait_ms, 1, &c->done, &idx);
        if      (hr == RPC_S_CALLPENDING) ok = 0;
        else if (SUCCEEDED(hr))           ok = 1;
        else ok = (WaitForSingleObject(c->done, wait_ms) == WAIT_OBJECT_0);
    }
    if (ok) { shell_async_finished(c); return 1; }
    if (wait_ms < left) return 0;   // encore dans les temps
    if (!shell_abandon(c)) { shell_async_finished(c); return 1; }   // revenu de justesse
    shell_async_dropped();
    return 1;
}

// Poste la requete composee dans g_pending et attend sa fin, DELAI BORNE.
static int shell_call(void) {
    // Une requete asynchrone court encore : le thread ne prend qu'une requete a la fois. On attend
    // sa fin (au plus le delai synchrone) -- et si elle court TOUJOURS, on renonce : poster par-
    // dessus ecraserait la requete que le thread est en train de traiter.
    if (!shell_async_settle(SH_TIMEOUT_MS)) return 0;
    if (!shell_thread_ready()) return 0;
    ShellCtx *c = g_sh;

    c->req = g_pending;
    c->req.items = NULL;                 // le thread ecrit dans c->items, jamais chez l'appelant
    c->req.path  = NULL;                 // ... et lit c->path, jamais la chaine de l'appelant
    if (c->req.cap > SH_ITEMS_CAP) c->req.cap = SH_ITEMS_CAP;
    c->path[0] = 0;
    if (g_pending.path) snprintf(c->path, sizeof(c->path), "%s", g_pending.path);
    InterlockedExchange(&c->state, 0);
    SetEvent(c->go);

    // Le thread UI est lui aussi une STA : il doit continuer a servir les messages COM pendant
    // qu'il attend, sinon un appel du thread shell vers l'apartment UI ne peut pas aboutir et
    // les deux s'attendent. CoWaitForMultipleHandles fait exactement ca (pompe ce qu'il faut,
    // et seulement ca -- pas les entrees utilisateur, donc pas de re-entrance dans notre UI).
    DWORD   idx = 0;
    HRESULT hr  = CoWaitForMultipleHandles(COWAIT_DEFAULT, SH_TIMEOUT_MS, 1, &c->done, &idx);
    int ok;
    if      (hr == RPC_S_CALLPENDING) ok = 0;                 // delai depasse
    else if (SUCCEEDED(hr))           ok = 1;
    else ok = (WaitForSingleObject(c->done, SH_TIMEOUT_MS) == WAIT_OBJECT_0);   // repli

    // On renonce -- sauf si le thread a fini dans l'intervalle, auquel cas l'echange atomique
    // echoue et le resultat nous revient normalement.
    if (!ok && shell_abandon(c)) return 0;

    if (g_pending.items && c->req.cap > 0) {
        int n = c->req.result;
        if (n > c->req.cap) n = c->req.cap;
        if (n > 0) memcpy(g_pending.items, c->items, (size_t)n * sizeof(ShellMenuItem));
    }
    return c->req.result;
}

// --- Facades appelees par le reste de l'app (thread UI) ---
int shellmenu_build(const char *path, ShellMenuItem *items, int cap) {
    InterlockedExchange(&s_last_missing, 0);   // un appel abandonne ne doit pas rendre l'ancien verdict
    memset(&g_pending, 0, sizeof(g_pending));
    g_pending.op = SHOP_BUILD; g_pending.path = path; g_pending.items = items; g_pending.cap = cap;
    return shell_call();
}
int shellmenu_build_bg(const char *folder, ShellMenuItem *items, int cap) {
    memset(&g_pending, 0, sizeof(g_pending));
    g_pending.op = SHOP_BUILD_BG; g_pending.path = folder; g_pending.items = items; g_pending.cap = cap;
    return shell_call();
}
int shellmenu_expand(void *hsub, int pos, ShellMenuItem *out, int cap) {
    memset(&g_pending, 0, sizeof(g_pending));
    g_pending.op = SHOP_EXPAND; g_pending.hsub = hsub; g_pending.pos = pos;
    g_pending.items = out; g_pending.cap = cap;
    return shell_call();
}
void shellmenu_invoke(int cmd, HWND owner) {
    memset(&g_pending, 0, sizeof(g_pending));
    g_pending.op = SHOP_INVOKE; g_pending.cmd = cmd; g_pending.owner = owner;
    shell_call();
}
void shellmenu_free(void) {
    if (!g_sh_ever) return;   // rien n'a jamais ete construit
    // Une construction court encore (menu ferme avant l'arrivee de ses verbes) : on n'attend
    // PAS -- fermer un menu ne doit jamais figer. La prochaine construction commence de toute
    // facon par liberer le menu precedent.
    if (!shell_async_settle(0)) return;
    memset(&g_pending, 0, sizeof(g_pending));
    g_pending.op = SHOP_FREE;
    shell_call();
}
int shellnew_build(const char *folder, ShellMenuItem *items, int cap) {
    memset(&g_pending, 0, sizeof(g_pending));
    g_pending.op = SHOP_NEW_BUILD; g_pending.path = folder; g_pending.items = items; g_pending.cap = cap;
    return shell_call();
}
void shellnew_invoke(int cmd, HWND owner) {
    memset(&g_pending, 0, sizeof(g_pending));
    g_pending.op = SHOP_NEW_INVOKE; g_pending.cmd = cmd; g_pending.owner = owner;
    shell_call();
}
// Poste une requete ASYNCHRONE `op` sur `path` (resultats jetes : seuls comptent les caches et
// les DLL chargees). 1 = postee ; 0 = une autre court encore (a retenter) ; -1 = plus de thread.
static int shell_async_post(int op, const char *path, HWND notify) {
    if (!shell_async_settle(0)) return 0;
    if (!shell_thread_ready()) return -1;
    ShellCtx *c = g_sh;
    memset(&c->req, 0, sizeof(c->req));
    c->req.op    = op;
    c->req.cap   = SH_ITEMS_CAP;
    c->req.owner = notify;
    snprintf(c->path, sizeof(c->path), "%s", path);
    InterlockedExchange(&c->state, 0);
    g_sh_async    = 1;
    g_sh_async_op = op;
    g_sh_async_t0 = GetTickCount64();
    SetEvent(c->go);
    return 1;
}
int shellmenu_warm_dir_async(const char *folder, HWND notify) {
    return shell_async_post(SHOP_WARM_DIR, folder, notify) != 0;   // sans thread : ne pas insister
}
int shellmenu_startup_warm_async(const char *path, HWND notify) {
    int r = shell_async_post(SHOP_STARTUP_WARM, path, notify);
    if (r < 0) { s_startup_warm = 2; return 1; }   // pas de thread shell : rien a prechauffer
    if (r > 0) s_startup_warm = 1;
    return r;
}
int shellmenu_startup_warmed(void) {
    if (s_startup_warm == 1) shell_async_settle(0);   // constate une fin eventuelle
    return s_startup_warm == 2;
}
int shellmenu_async_busy(void) { return !shell_async_settle(0); }

int shellmenu_build_multi_post(const char *const *paths, int n, HWND notify) {
    if (!paths || n <= 0) return -1;
    if (!shell_async_settle(0)) return 0;   // le thread est pris : a retenter a l'image suivante
    if (!shell_thread_ready()) return -1;   // plus de thread shell : le menu restera sans ses verbes
    size_t total = 0;
    for (int i = 0; i < n; i++) total += strlen(paths[i]) + 1;
    char *blob = (char *)malloc(total ? total : 1);
    if (!blob) return -1;
    char *w = blob;
    for (int i = 0; i < n; i++) { size_t l = strlen(paths[i]) + 1; memcpy(w, paths[i], l); w += l; }
    ShellCtx *c = g_sh;
    memset(&c->req, 0, sizeof(c->req));
    c->req.op      = SHOP_BUILD_MULTI;
    c->req.cap     = SH_ITEMS_CAP;
    c->req.owner   = notify;
    c->req.multi   = blob;     // desormais au thread
    c->req.multi_n = n;
    c->path[0] = 0;
    InterlockedExchange(&s_last_missing, 0);
    InterlockedExchange(&c->state, 0);
    g_sh_async        = 1;
    g_sh_async_op     = SHOP_BUILD_MULTI;
    g_sh_async_ticket = ++s_multi_seq;
    g_sh_async_t0     = GetTickCount64();
    SetEvent(c->go);
    return g_sh_async_ticket;
}

int shellmenu_build_multi_poll(int ticket, ShellMenuItem *items, int cap, int *n, int *missing) {
    shell_async_settle(0);   // constate une fin eventuelle (et recopie son resultat)
    if (ticket == s_multi_done_ticket) {
        int k = s_multi_n < cap ? s_multi_n : cap;
        if (k > 0) memcpy(items, s_multi_items, (size_t)k * sizeof(ShellMenuItem));
        if (n) *n = k;
        if (missing) *missing = s_multi_missing;
        s_multi_done_ticket = 0;   // consomme
        return 1;
    }
    if (ticket == s_multi_failed_ticket) return -1;
    if (g_sh_async && g_sh_async_op == SHOP_BUILD_MULTI && g_sh_async_ticket == ticket) return 0;
    return -1;   // ni en vol ni rendu : perime (un autre build l'a remplace)
}

// Etat du menu d'ITEM (clic droit sur un fichier), conserve entre build / expand / invoke.
// Libere a la fermeture du menu.
static IContextMenu  *g_cm    = NULL;
static IContextMenu2 *g_cm2   = NULL;   // pour peupler les sous-menus (WM_INITMENUPOPUP)
static HMENU          g_hmenu = NULL;

// Etat du menu du FOND, dans son PROPRE contexte et GARDE EN CACHE pour un dossier donne.
// Raison : les extensions du shell posent un curseur d'attente pendant QueryContextMenu (~36 ms
// mesures a chaque clic droit, un petit rond de chargement bien visible sous le pointeur). En
// cachant le resultat par dossier, un re-clic droit au meme endroit ne fait plus AUCUN appel COM.
static IContextMenu  *g_bg_cm    = NULL;
static IContextMenu2 *g_bg_cm2   = NULL;
static HMENU          g_bg_menu  = NULL;
static char           g_bg_dir[1024] = "";
static ShellMenuItem  g_bg_items[64];
static int            g_bg_n = 0;

// Quel contexte les commandes du menu OUVERT designent-elles (invoke / expand) ?
static int g_shell_ctx_bg = 0;


static void shellmenu_free_bg(void) {
    if (g_bg_menu) { DestroyMenu(g_bg_menu); g_bg_menu = NULL; }
    if (g_bg_cm2)  { g_bg_cm2->lpVtbl->Release(g_bg_cm2); g_bg_cm2 = NULL; }
    if (g_bg_cm)   { g_bg_cm->lpVtbl->Release(g_bg_cm);   g_bg_cm  = NULL; }
    g_bg_dir[0] = 0; g_bg_n = 0;
}

static void shellmenu_free_impl(void) {
    // NB : ne libere QUE le menu d'item. Celui du fond reste en cache (cf. plus haut).
    if (g_hmenu) { DestroyMenu(g_hmenu); g_hmenu = NULL; }
    if (g_cm2)   { g_cm2->lpVtbl->Release(g_cm2); g_cm2 = NULL; }
    if (g_cm)    { g_cm->lpVtbl->Release(g_cm);   g_cm  = NULL; }
}

// Enumere les entrees d'un HMENU vers un tableau d'items neutres (libelle, separateur,
// sous-menu, offset de commande). Utilise pour le niveau racine ET les sous-menus.
static int enum_hmenu(HMENU m, ShellMenuItem *items, int cap, IContextMenu *cm) {
    int out = 0;
    int n = GetMenuItemCount(m);
    for (int i = 0; i < n && out < cap; i++) {
        wchar_t buf[256]; buf[0] = 0;
        MENUITEMINFOW mii;
        memset(&mii, 0, sizeof(mii));
        mii.cbSize     = sizeof(mii);
        mii.fMask      = MIIM_FTYPE | MIIM_ID | MIIM_SUBMENU | MIIM_STRING | MIIM_BITMAP;
        mii.dwTypeData = buf;
        mii.cch        = 255;
        if (!GetMenuItemInfoW(m, (UINT)i, TRUE, &mii)) continue;

        ShellMenuItem *it = &items[out];
        memset(it, 0, sizeof(*it));
        it->pos = i;

        if (mii.fType & MFT_SEPARATOR) { it->cmd = -1; out++; continue; }
        if (buf[0] == 0) continue;   // entree owner-draw sans texte -> ignoree

        // Icone de l'entree. On NE peut PAS filtrer sur "handle > 32" : sur x64 les HBITMAP sont
        // des handles 32 bits etendus en 64 bits, donc ceux dont le bit de poids fort est a 1
        // apparaissent NEGATIFS -- ce test les rejetait, au hasard des handles distribues par le
        // systeme (c'est ce qui faisait disparaitre l'icone du Terminal une fois sur deux).
        // Seules vraies exclusions : les valeurs magiques HBMMENU_* (1..11 et -1). On tranche en
        // demandant a GDI si c'est un vrai bitmap.
        {
            INT_PTR hb = (INT_PTR)mii.hbmpItem;
            BITMAP bmv;
            if (hb && hb != -1 && !(hb >= 1 && hb <= 11) &&
                GetObject((HBITMAP)mii.hbmpItem, sizeof(bmv), &bmv) && bmv.bmWidth > 0)
                it->hbmp = (void *)mii.hbmpItem;
        }

        WideCharToMultiByte(CP_UTF8, 0, buf, -1, it->label, sizeof(it->label), NULL, NULL);
        // Retire les '&' mnemoniques ("&Ouvrir" -> "Ouvrir", "R&&D" -> "R&D").
        { char *s = it->label, *d = it->label;
          while (*s) { if (s[0] == '&' && s[1] == '&') { *d++ = '&'; s += 2; }
                       else if (s[0] == '&') { s++; }
                       else *d++ = *s++; }
          *d = 0; }
        // Retire un eventuel tab + raccourci ("Ouvrir\tEntree" -> "Ouvrir").
        { char *t = strchr(it->label, '\t'); if (t) *t = 0; }

        it->submenu = (mii.hSubMenu != NULL);
        if (it->submenu) {
            it->cmd  = -2;
            it->hsub = mii.hSubMenu;
        } else {
            int off = (int)mii.wID - ID_FIRST;
            it->cmd = off;
            if (off >= 0 && cm) {   // verbe canonique (pour filtrer les doublons cote appelant)
                // Certains handlers (dont "Nouveau", qui renvoie l'EXTENSION) n'implementent
                // que la variante Unicode -> on la tente d'abord, ANSI en repli.
                wchar_t vw[48] = {0};
                char    vb[48] = {0};
                if (SUCCEEDED(cm->lpVtbl->GetCommandString(cm, (UINT_PTR)off, GCS_VERBW,
                                                             NULL, (char *)vw, 48)) && vw[0])
                    WideCharToMultiByte(CP_UTF8, 0, vw, -1, it->verb, sizeof(it->verb), NULL, NULL);
                else if (SUCCEEDED(cm->lpVtbl->GetCommandString(cm, (UINT_PTR)off, GCS_VERBA,
                                                             NULL, vb, sizeof(vb))))
                    snprintf(it->verb, sizeof(it->verb), "%s", vb);
            }
        }
        out++;
    }
    return out;
}

// Trace de ce que le shell a rendu : le verdict de QueryContextMenu et les libelles, verbes
// compris. C'est la seule facon de savoir, sur la machine d'un utilisateur, si une extension
// manque au premier clic droit -- un symptome rapporte sans qu'on puisse le voir autrement.
static void log_items(const char *kind, const char *path, HRESULT qhr, const ShellMenuItem *items, int n) {
    char line[1500]; int w = 0;
    for (int i = 0; i < n && w < (int)sizeof(line) - 80; i++) {
        const char *lbl = items[i].cmd == -1 ? "---" : items[i].label;
        w += snprintf(line + w, sizeof(line) - (size_t)w, "%s%s%s%s%s", i ? " | " : "", lbl,
                      items[i].verb[0] ? " [" : "", items[i].verb, items[i].verb[0] ? "]" : "");
    }
    LOG("shellmenu: %s \"%s\" : QueryContextMenu=0x%08lX, %d entrees : %s", kind, path, (unsigned long)qhr, n, line);
}

int shellmenu_last_missing(void) { return (int)s_last_missing; }

static int shellmenu_build_impl(const char *path, ShellMenuItem *items, int cap) {
    shellmenu_free_impl();   // libere un eventuel menu precedent
    g_shell_ctx_bg = 0;   // les commandes du menu qui s'ouvre visent le contexte de l'ITEM
    InterlockedExchange(&s_last_missing, 0);
    if (!path || !path[0] || cap <= 0) return 0;

    wchar_t wpath[1024];
    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath, 1024) <= 0) return 0;

    // 1) Chemin -> PIDL absolu, puis bind au dossier PARENT + PIDL relatif de l'enfant.
    PIDLIST_ABSOLUTE pidl = NULL;
    if (FAILED(SHParseDisplayName(wpath, NULL, &pidl, 0, NULL)) || !pidl) {
        // Un nom finissant par un espace ou un point est INATTEIGNABLE pour le shell : le menu
        // s'ouvrira quand meme, mais ampute de tous ses verbes. Degradation visible et
        // inexplicable sans cette trace -- on ne toaste pas ici, un message a chaque clic droit
        // couterait plus qu'il ne rapporte.
        // Autre cause, plus frequente : l'element a DISPARU depuis qu'on l'affiche -- un resultat
        // de recherche est une photo, et un dossier comme %TEMP% se vide sous nos yeux. La trace
        // doit le dire, sans quoi on chercherait un probleme de nom. (Ce test d'existence tourne
        // sur le thread du shell, jamais sur celui de l'interface.)
        DWORD at = GetFileAttributesW(wpath);
        DWORD er = (at == INVALID_FILE_ATTRIBUTES) ? GetLastError() : 0;
        if (er == ERROR_FILE_NOT_FOUND || er == ERROR_PATH_NOT_FOUND) {
            InterlockedExchange(&s_last_missing, 1);
            LOG("shellmenu: element introuvable (disparu depuis son affichage ?), menu sans les verbes du shell -- \"%s\"", path);
        } else
            LOG("shellmenu: nom indesignable, menu sans les verbes du shell -- \"%s\"", path);
        return 0;
    }

    IShellFolder    *psf   = NULL;
    PCUITEMID_CHILD  child = NULL;
    if (FAILED(SHBindToParent(pidl, &IID_IShellFolder, (void **)&psf, &child)) || !psf) {
        CoTaskMemFree(pidl);
        return 0;
    }

    // 2) IContextMenu de l'enfant (= toutes les extensions shell qui s'appliquent a lui).
    HRESULT hr = psf->lpVtbl->GetUIObjectOf(psf, NULL, 1, &child, &IID_IContextMenu, NULL, (void **)&g_cm);
    psf->lpVtbl->Release(psf);
    CoTaskMemFree(pidl);
    if (FAILED(hr) || !g_cm) { g_cm = NULL; return 0; }
    return shellmenu_fill_from_cm("item", path, items, cap);
}

// Seconde moitie commune aux constructions de menu d'ELEMENT : g_cm est pose ; on le complete
// (IContextMenu2), on peuple un HMENU temporaire avec les verbes et on enumere son niveau racine.
// Thread du shell uniquement -- d'ou shellmenu_free_impl, jamais la facade (qui repasserait par
// shell_call depuis le thread meme qu'elle attend).
static int shellmenu_fill_from_cm(const char *what, const char *label, ShellMenuItem *items, int cap) {
    // IContextMenu2 (facultatif) : permet de PEUPLER les sous-menus a la demande.
    if (FAILED(g_cm->lpVtbl->QueryInterface(g_cm, &IID_IContextMenu2, (void **)&g_cm2))) g_cm2 = NULL;
    g_hmenu = CreatePopupMenu();
    if (!g_hmenu) { shellmenu_free_impl(); return 0; }
    HRESULT qhr = g_cm->lpVtbl->QueryContextMenu(g_cm, g_hmenu, 0, ID_FIRST, ID_LAST, CMF_NORMAL);
    if (g_cm2) g_cm2->lpVtbl->HandleMenuMsg(g_cm2, WM_INITMENUPOPUP, (WPARAM)g_hmenu, 0);
    int n = enum_hmenu(g_hmenu, items, cap, g_cm);
    log_items(what, label, qhr, items, n);
    return n;
}

// BHID_SFUIObject : defini localement (comme les autres GUID du module).
static const GUID s_BHID_SFUIObject =
    { 0x3981e225, 0xf559, 0x11d3, { 0x8e, 0x3a, 0x00, 0xc0, 0x4f, 0x68, 0x37, 0xd5 } };

// Longueur du dossier parent d'un chemin UTF-8 ("C:\a\b.txt" -> 4, "C:\b.txt" -> 3 : la racine
// garde sa barre). 0 si pas de separateur.
static size_t parent_len(const char *p) {
    const char *bs = strrchr(p, '\\');
    if (!bs) return 0;
    size_t l = (size_t)(bs - p);
    if (l == 2 && p[1] == ':') l = 3;
    return l;
}

// Menu d'element pour TOUTE la selection. `multi` = n chemins UTF-8 bout a bout ; le premier est
// l'element CLIQUE. Le shell veut des elements d'un meme dossier pour GetUIObjectOf : ceux du
// dossier du clique (le cas courant -- une selection dans un listing) y passent, resolus par ce
// dossier (nom seul, moins couteux qu'un chemin complet a chaque fois). S'il y en a d'ailleurs
// (resultats de recherche), un tableau d'elements du shell les reunit ; s'il ne sait pas en faire
// un menu, on se replie sur ceux du dossier du clique. Les elements introuvables sont ignores.
static int shellmenu_build_multi_impl(const char *multi, int n, ShellMenuItem *items, int cap) {
    shellmenu_free_impl();
    g_shell_ctx_bg = 0;
    InterlockedExchange(&s_last_missing, 0);
    if (!multi || n <= 0 || cap <= 0) return 0;
    if (n == 1) return shellmenu_build_impl(multi, items, cap);   // un seul : le chemin habituel
    ULONGLONG t0 = GetTickCount64();
    LOG("shellmenu: menu de selection, %d elements a resoudre", n);

    wchar_t w[1024];
    PIDLIST_ABSOLUTE p0 = NULL;
    if (MultiByteToWideChar(CP_UTF8, 0, multi, -1, w, 1024) <= 0 ||
        FAILED(SHParseDisplayName(w, NULL, &p0, 0, NULL)) || !p0)
        return shellmenu_build_impl(multi, items, cap);   // clique introuvable : meme verdict qu'a l'unite
    IShellFolder *psf = NULL; PCUITEMID_CHILD c0 = NULL;
    if (FAILED(SHBindToParent(p0, &IID_IShellFolder, (void **)&psf, &c0)) || !psf) { CoTaskMemFree(p0); return 0; }
    PIDLIST_ABSOLUTE parent = ILClone(p0);
    if (parent) ILRemoveLastID((PUIDLIST_RELATIVE)parent);

    PIDLIST_RELATIVE *kids  = (PIDLIST_RELATIVE *)calloc((size_t)n, sizeof(PIDLIST_RELATIVE));
    PIDLIST_ABSOLUTE *other = (PIDLIST_ABSOLUTE *)calloc((size_t)n, sizeof(PIDLIST_ABSOLUTE));
    int nk = 0, no = 0, skipped = 0, nused = 0;
    if (kids && other) {
        kids[nk++] = ILClone((PCUIDLIST_RELATIVE)c0);
        size_t pl0 = parent_len(multi);
        const char *p = multi + strlen(multi) + 1;
        for (int i = 1; i < n; i++, p += strlen(p) + 1) {
            if (MultiByteToWideChar(CP_UTF8, 0, p, -1, w, 1024) <= 0) { skipped++; continue; }
            size_t pl = parent_len(p);
            if (pl == pl0 && _strnicmp(p, multi, pl) == 0) {   // meme dossier que le clique
                PIDLIST_RELATIVE k = NULL;
                const wchar_t *leaf = wcsrchr(w, L'\\');
                if (leaf && SUCCEEDED(psf->lpVtbl->ParseDisplayName(psf, NULL, NULL, (LPWSTR)(leaf + 1), NULL, &k, NULL)) && k)
                    kids[nk++] = k;
                else skipped++;
            } else {
                PIDLIST_ABSOLUTE a = NULL;
                if (SUCCEEDED(SHParseDisplayName(w, NULL, &a, 0, NULL)) && a) other[no++] = a;
                else skipped++;
            }
        }
        LOG("shellmenu: %d elements resolus en %llu ms (%d d'autres dossiers, %d introuvables)",
            nk + no, GetTickCount64() - t0, no, skipped);
        HRESULT hr = E_FAIL;
        if (no > 0 && parent) {
            // Plusieurs dossiers : un tableau d'elements du shell, qui sait reunir des parents
            // differents. Les enfants du dossier du clique y entrent en chemins absolus (combines
            // ici, liberes ici ; les autres le sont plus bas avec `other`).
            PIDLIST_ABSOLUTE *comb = (PIDLIST_ABSOLUTE *)calloc((size_t)nk, sizeof(PIDLIST_ABSOLUTE));
            PIDLIST_ABSOLUTE *all  = (PIDLIST_ABSOLUTE *)calloc((size_t)(nk + no), sizeof(PIDLIST_ABSOLUTE));
            if (comb && all) {
                int nc = 0, na = 0;
                for (int i = 0; i < nk; i++) { PIDLIST_ABSOLUTE a = ILCombine(parent, kids[i]); if (a) { comb[nc++] = a; all[na++] = a; } }
                for (int i = 0; i < no; i++) all[na++] = other[i];
                IShellItemArray *sia = NULL;
                if (SUCCEEDED(SHCreateShellItemArrayFromIDLists((UINT)na, (PCIDLIST_ABSOLUTE_ARRAY)all, &sia)) && sia) {
                    hr = sia->lpVtbl->BindToHandler(sia, NULL, &s_BHID_SFUIObject, &IID_IContextMenu, (void **)&g_cm);
                    sia->lpVtbl->Release(sia);
                }
                // Le tableau ne sait souvent faire qu'un menu a parent unique. Seconde voie : le
                // dossier RACINE du shell (le Bureau), dont tout element est descendant -- ses
                // chemins absolus sont, pour lui, des chemins relatifs, et ils peuvent venir de
                // dossiers differents.
                if (FAILED(hr) || !g_cm) {
                    LOG("shellmenu: tableau d'elements refuse (0x%08lX), essai par le dossier racine", (unsigned long)hr);
                    g_cm = NULL;
                    IShellFolder *desk = NULL;
                    if (SUCCEEDED(SHGetDesktopFolder(&desk)) && desk) {
                        hr = desk->lpVtbl->GetUIObjectOf(desk, NULL, (UINT)na, (PCUITEMID_CHILD_ARRAY)all,
                                                         &IID_IContextMenu, NULL, (void **)&g_cm);
                        desk->lpVtbl->Release(desk);
                    }
                }
                if (SUCCEEDED(hr) && g_cm) nused = na;
                for (int i = 0; i < nc; i++) CoTaskMemFree(comb[i]);
            }
            free(comb); free(all);
            if (FAILED(hr) || !g_cm) {
                g_cm = NULL;
                LOG("shellmenu: selection sur plusieurs dossiers refusee par le shell, repli sur le dossier de l'element clique");
            }
        }
        if (!g_cm) {
            hr = psf->lpVtbl->GetUIObjectOf(psf, NULL, (UINT)nk, (PCUITEMID_CHILD_ARRAY)kids, &IID_IContextMenu, NULL, (void **)&g_cm);
            if (FAILED(hr)) g_cm = NULL; else nused = nk;
        }
    }
    for (int i = 0; kids && i < n; i++) if (kids[i]) CoTaskMemFree(kids[i]);
    for (int i = 0; other && i < no; i++) CoTaskMemFree(other[i]);
    free(kids); free(other);
    if (parent) CoTaskMemFree(parent);
    psf->lpVtbl->Release(psf);
    CoTaskMemFree(p0);
    if (!g_cm) return 0;

    char label[1200];
    snprintf(label, sizeof(label), "%s (+%d autres, %d ignores)", multi, nused - 1, skipped);
    int r = shellmenu_fill_from_cm("selection", label, items, cap);
    LOG("shellmenu: menu de %d elements construit en %llu ms", nused, GetTickCount64() - t0);
    return r;
}

static int shellmenu_build_bg_impl(const char *folder, ShellMenuItem *items, int cap) {
    if (!folder || !folder[0] || cap <= 0) return 0;
    g_shell_ctx_bg = 1;   // les commandes du menu qui s'ouvre visent le contexte du FOND

    // Meme dossier qu'au dernier build : on rejoue le cache, SANS aucun appel COM (donc sans
    // le curseur d'attente que posent les extensions).
    if (g_bg_cm && strcmp(g_bg_dir, folder) == 0) {
        // Aucun appel au shell ici : certaines entrees n'ont legitimement pas d'icone, et une
        // passe de rattrapage systematique rappelait le handler a chaque ouverture -- donc son
        // curseur d'attente. Les icones sont fiables depuis la correction des handles etendus.
        int n = g_bg_n < cap ? g_bg_n : cap;
        memcpy(items, g_bg_items, (size_t)n * sizeof(ShellMenuItem));
        return n;
    }
    shellmenu_free_bg();   // dossier different : on repart de zero

    wchar_t wpath[1024];
    if (MultiByteToWideChar(CP_UTF8, 0, folder, -1, wpath, 1024) <= 0) return 0;

    PIDLIST_ABSOLUTE pidl = NULL;
    if (FAILED(SHParseDisplayName(wpath, NULL, &pidl, 0, NULL)) || !pidl) return 0;

    // IShellFolder du dossier LUI-MEME, puis menu du FOND via CreateViewObject.
    IShellFolder *psf = NULL;
    HRESULT hr = SHBindToObject(NULL, pidl, NULL, &IID_IShellFolder, (void **)&psf);
    CoTaskMemFree(pidl);
    if (FAILED(hr) || !psf) return 0;

    hr = psf->lpVtbl->CreateViewObject(psf, NULL, &IID_IContextMenu, (void **)&g_bg_cm);
    psf->lpVtbl->Release(psf);
    if (FAILED(hr) || !g_bg_cm) { g_bg_cm = NULL; return 0; }

    if (FAILED(g_bg_cm->lpVtbl->QueryInterface(g_bg_cm, &IID_IContextMenu2, (void **)&g_bg_cm2)))
        g_bg_cm2 = NULL;

    g_bg_menu = CreatePopupMenu();
    if (!g_bg_menu) { shellmenu_free_bg(); return 0; }
    HRESULT qhr = g_bg_cm->lpVtbl->QueryContextMenu(g_bg_cm, g_bg_menu, 0, ID_FIRST, ID_LAST, CMF_NORMAL);
    // Sans ce message, les extensions qui posent leur icone a l'ouverture du popup (Git, ...)
    // n'ont pas encore renseigne hbmpItem -> leur entree s'affichait sans icone, au hasard.
    if (g_bg_cm2) g_bg_cm2->lpVtbl->HandleMenuMsg(g_bg_cm2, WM_INITMENUPOPUP, (WPARAM)g_bg_menu, 0);
    int n = enum_hmenu(g_bg_menu, items, cap, g_bg_cm);
    log_items("fond", folder, qhr, items, n);
    // Icone encore absente (ex. Terminal, empaquete AppX : pas de cle registre exploitable) ?
    // On RENVOIE juste WM_INITMENUPOPUP et on re-enumere -- SANS refaire QueryContextMenu (le
    // cout lourd). Ca suffit souvent a ce que le handler pose enfin son bitmap.
    int missing = 0;
    for (int i = 0; i < n; i++) if (items[i].cmd >= 0 && !items[i].hbmp && items[i].verb[0] == '{') { missing = 1; break; }
    if (missing && g_bg_cm2) {
        g_bg_cm2->lpVtbl->HandleMenuMsg(g_bg_cm2, WM_INITMENUPOPUP, (WPARAM)g_bg_menu, 0);
        n = enum_hmenu(g_bg_menu, items, cap, g_bg_cm);
    }
    // Les icones manquantes restantes sont recuperees ailleurs (cache d'icones + repli registre).
    // Memorise pour les prochains clics droits dans ce meme dossier.
    int nc = n < (int)(sizeof(g_bg_items) / sizeof(g_bg_items[0])) ? n : (int)(sizeof(g_bg_items) / sizeof(g_bg_items[0]));
    memcpy(g_bg_items, items, (size_t)nc * sizeof(ShellMenuItem));
    g_bg_n = nc;
    snprintf(g_bg_dir, sizeof(g_bg_dir), "%s", folder);
    return n;
}

// "C:\prog.exe,3" / "%SystemRoot%\x.dll,-102" -> HICON petit format. index<0 = ressource par id.
static HICON icon_from_spec(const wchar_t *spec) {
    wchar_t buf[MAX_PATH * 2];
    if (!ExpandEnvironmentStringsW(spec, buf, MAX_PATH * 2)) lstrcpynW(buf, spec, MAX_PATH * 2);
    // Retire d'eventuels guillemets autour du chemin.
    wchar_t *p = buf;
    if (*p == L'"') { p++; wchar_t *q = wcschr(p, L'"'); if (q) *q = 0; }
    int index = 0;
    wchar_t *comma = wcsrchr(p, L',');
    if (comma && (comma > p) && (comma[1] == L'-' || (comma[1] >= L'0' && comma[1] <= L'9'))) {
        index = _wtoi(comma + 1);
        *comma = 0;
    }
    HICON hbig = NULL, hsmall = NULL;   // ("small" est un typedef des en-tetes RPC de Windows)
    if (ExtractIconExW(p, index, &hbig, &hsmall, 1) > 0 || hsmall || hbig) {
        if (hbig && hsmall) DestroyIcon(hbig);
        else if (hbig && !hsmall) hsmall = hbig;
        return hsmall;
    }
    return NULL;
}

// Icone d'un verbe de menu de dossier, lue dans le registre comme le fait l'Explorateur.
// Sert de repli : le HBITMAP du HMENU n'est pas fourni de maniere fiable par les extensions.
void *shellmenu_verb_icon(const char *verb) {
    if (!verb || !verb[0]) return NULL;
    wchar_t wv[128];
    if (MultiByteToWideChar(CP_UTF8, 0, verb, -1, wv, 128) <= 0) return NULL;

    // Handler COM ("{GUID}") : son icone est le DefaultIcon de la classe (cas du Terminal).
    if (verb[0] == '{') {
        wchar_t key[256];
        _snwprintf_s(key, 256, _TRUNCATE, L"CLSID\\%s\\DefaultIcon", wv);
        HKEY hk;
        if (RegOpenKeyExW(HKEY_CLASSES_ROOT, key, 0, KEY_READ, &hk) != ERROR_SUCCESS) return NULL;
        wchar_t val[MAX_PATH * 2];
        DWORD cb = sizeof(val), type = 0;
        HICON hic = NULL;
        if (RegQueryValueExW(hk, NULL, NULL, &type, (BYTE *)val, &cb) == ERROR_SUCCESS && cb > 2) {
            val[MAX_PATH * 2 - 1] = 0;
            hic = icon_from_spec(val);
        }
        RegCloseKey(hk);
        return hic;
    }

    static const wchar_t *roots[] = {
        L"Directory\\Background\\shell\\", L"Directory\\shell\\", L"Folder\\shell\\", L"*\\shell\\",
    };
    for (int r = 0; r < 4; r++) {
        wchar_t key[512];
        _snwprintf_s(key, 512, _TRUNCATE, L"%s%s", roots[r], wv);
        HKEY hk;
        if (RegOpenKeyExW(HKEY_CLASSES_ROOT, key, 0, KEY_READ, &hk) != ERROR_SUCCESS) continue;

        wchar_t val[MAX_PATH * 2];
        DWORD cb = sizeof(val), type = 0;
        HICON hic = NULL;
        if (RegQueryValueExW(hk, L"Icon", NULL, &type, (BYTE *)val, &cb) == ERROR_SUCCESS && cb > 2) {
            val[MAX_PATH * 2 - 1] = 0;
            hic = icon_from_spec(val);
        }
        RegCloseKey(hk);
        if (hic) return hic;

        // Pas de valeur "Icon" : on prend l'icone de l'executable de la commande.
        _snwprintf_s(key, 512, _TRUNCATE, L"%s%s\\command", roots[r], wv);
        if (RegOpenKeyExW(HKEY_CLASSES_ROOT, key, 0, KEY_READ, &hk) == ERROR_SUCCESS) {
            cb = sizeof(val);
            if (RegQueryValueExW(hk, NULL, NULL, &type, (BYTE *)val, &cb) == ERROR_SUCCESS && cb > 2) {
                val[MAX_PATH * 2 - 1] = 0;
                // Garde le seul chemin de l'exe (jusqu'au guillemet fermant, ou au 1er espace).
                wchar_t exe[MAX_PATH * 2];
                lstrcpynW(exe, val, MAX_PATH * 2);
                if (exe[0] == L'"') { wchar_t *q = wcschr(exe + 1, L'"'); if (q) q[1] = 0; }
                else { wchar_t *sp = wcschr(exe, L' '); if (sp) *sp = 0; }
                hic = icon_from_spec(exe);
            }
            RegCloseKey(hk);
        }
        if (hic) return hic;
    }
    return NULL;
}

static void shellmenu_prewarm_impl(const char *path) {
    // Auto-suffisant (variables LOCALES, ne touche pas g_cm/g_hmenu) : juste de quoi forcer le
    // chargement des DLL d'extensions shell dans le processus. Resultat jete aussitot.
    if (!path || !path[0]) return;
    wchar_t wpath[1024];
    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath, 1024) <= 0) return;

    PIDLIST_ABSOLUTE pidl = NULL;
    if (FAILED(SHParseDisplayName(wpath, NULL, &pidl, 0, NULL)) || !pidl) return;

    IShellFolder   *psf   = NULL;
    PCUITEMID_CHILD child = NULL;
    if (SUCCEEDED(SHBindToParent(pidl, &IID_IShellFolder, (void **)&psf, &child)) && psf) {
        IContextMenu *cm = NULL;
        if (SUCCEEDED(psf->lpVtbl->GetUIObjectOf(psf, NULL, 1, &child, &IID_IContextMenu, NULL, (void **)&cm)) && cm) {
            HMENU m = CreatePopupMenu();
            if (m) { cm->lpVtbl->QueryContextMenu(cm, m, 0, 1, 0x7FFF, CMF_NORMAL); DestroyMenu(m); }
            cm->lpVtbl->Release(cm);
        }
        psf->lpVtbl->Release(psf);
    }

    // Menu du FOND aussi : ses extensions (Terminal, Git, IDE) ne renseignent leur icone qu'une
    // fois reveillees. Sans ce tour de chauffe, le premier clic droit dans le vide affichait des
    // entrees sans icone -- l'icone n'apparaissait qu'aux ouvertures suivantes.
    IShellFolder *psf_bg = NULL;
    if (SUCCEEDED(SHBindToObject(NULL, pidl, NULL, &IID_IShellFolder, (void **)&psf_bg)) && psf_bg) {
        IContextMenu *cm = NULL;
        if (SUCCEEDED(psf_bg->lpVtbl->CreateViewObject(psf_bg, NULL, &IID_IContextMenu, (void **)&cm)) && cm) {
            IContextMenu2 *cm2 = NULL;
            if (FAILED(cm->lpVtbl->QueryInterface(cm, &IID_IContextMenu2, (void **)&cm2))) cm2 = NULL;
            HMENU m = CreatePopupMenu();
            if (m) {
                cm->lpVtbl->QueryContextMenu(cm, m, 0, ID_FIRST, ID_LAST, CMF_NORMAL);
                if (cm2) cm2->lpVtbl->HandleMenuMsg(cm2, WM_INITMENUPOPUP, (WPARAM)m, 0);
                DestroyMenu(m);
            }
            if (cm2) cm2->lpVtbl->Release(cm2);
            cm->lpVtbl->Release(cm);
        }
        psf_bg->lpVtbl->Release(psf_bg);
    }
    CoTaskMemFree(pidl);
}

static int shellmenu_expand_impl(void *hsub, int pos, ShellMenuItem *out, int cap) {
    if (!hsub || cap <= 0) return 0;
    HMENU m = (HMENU)hsub;
    // Le sous-menu appartient au menu ouvert : fond ou item selon le contexte courant.
    IContextMenu  *cm  = g_shell_ctx_bg ? g_bg_cm  : g_cm;
    IContextMenu2 *cm2 = g_shell_ctx_bg ? g_bg_cm2 : g_cm2;
    // Demande au shell de remplir le sous-menu (beaucoup le font seulement a cet instant).
    if (cm2)
        cm2->lpVtbl->HandleMenuMsg(cm2, WM_INITMENUPOPUP, (WPARAM)m, MAKELPARAM(pos, FALSE));
    return enum_hmenu(m, out, cap, cm);
}

// --- Sous-menu "Nouveau" (handler shell CLSID_NewMenu) --------------------------------------
// C'est le fournisseur que l'Explorateur utilise pour son menu "Nouveau". On l'instancie
// DIRECTEMENT plutot que de chercher le sous-menu "New" dans le menu du fond : on n'a alors
// aucune identification a faire (les sous-menus n'exposent pas de verbe canonique), et on
// obtient exactement la liste d'Explorateur -- y compris ses entrees INTEGREES (Document texte,
// Image bitmap...), absentes du registre ShellNew sur bien des machines.
// Contexte COM PROPRE (g_nm_*), pour ne pas perturber le menu contextuel en cours.
static const CLSID CLSID_NewMenu_ =
    { 0xD969A300, 0xE7FF, 0x11D0, { 0xA9, 0x3B, 0x00, 0xA0, 0xC9, 0x0F, 0x27, 0x19 } };
#define SHELLNEW_CAP_LOCAL 48

// Cache de session libelle -> extension (rempli par shellnew_resolve_exts, plus bas). La
// correspondance est GLOBALE a la machine, donc l'enorme enumeration HKCR ne se paie qu'UNE fois.
typedef struct { char label[128]; char ext[32]; } ExtCacheEntry;
static ExtCacheEntry g_ext_cache[64];
static int           g_ext_cache_n = 0;

static IContextMenu  *g_nm_cm   = NULL;
static IContextMenu2 *g_nm_cm2  = NULL;
static HMENU          g_nm_menu = NULL;

// Oublie l'etat COM d'un thread abandonne. On ne LIBERE rien : un objet d'STA ne se relache
// que depuis le thread qui l'a cree, et ce thread est perdu -- appeler Release ici serait un
// appel inter-appartements sur un objet mort. On lache donc les pointeurs (ils partiront avec
// le processus) pour que le thread neuf reparte de menus vierges. Defini ICI, sous la derniere
// des globales qu'il oublie : en ajouter une plus bas sans l'ajouter a cette liste la laisserait
// pointer sur l'objet du thread perdu.
static void shell_forget_state(void) {
    g_cm     = NULL; g_cm2     = NULL; g_hmenu   = NULL;
    g_bg_cm  = NULL; g_bg_cm2  = NULL; g_bg_menu = NULL;
    g_bg_dir[0] = 0; g_bg_n = 0;
    g_shell_ctx_bg = 0;
    g_nm_cm  = NULL; g_nm_cm2  = NULL; g_nm_menu = NULL;
}

void shellnew_free(void) {
    if (g_nm_menu) { DestroyMenu(g_nm_menu); g_nm_menu = NULL; }
    if (g_nm_cm2)  { g_nm_cm2->lpVtbl->Release(g_nm_cm2); g_nm_cm2 = NULL; }
    if (g_nm_cm)   { g_nm_cm->lpVtbl->Release(g_nm_cm);   g_nm_cm  = NULL; }
}

// Cache du resultat de shellnew_build : la liste des modeles "Nouveau" (libelles, verbes,
// icones) est GLOBALE a la machine. On la construit une fois ; g_nm_cm reste vivant pour
// l'invocation du seul "Raccourci" (les fichiers modeles, eux, sont crees par shellnew_create).
static ShellMenuItem g_nm_cache[SHELLNEW_CAP_LOCAL];
static int           g_nm_cache_n = -1;   // -1 = pas encore construit
static char          g_nm_cache_dir[1024] = "";   // dossier ayant produit cette liste

static int shellnew_build_impl(const char *folder, ShellMenuItem *items, int cap) {
    // Le cache est valable POUR CE DOSSIER, pas en general. Le gestionnaire "Nouveau" est
    // initialise avec le PIDL d un dossier precis et adapte sa liste a lui : il retire les
    // modeles la ou l on ne peut pas ecrire. La racine de C: en est un cas -- elle ne rend que
    // "Dossier". Memoriser cette liste comme si elle etait globale la propageait partout des
    // qu on y passait en premier.
    if (g_nm_cache_n >= 0 && _stricmp(g_nm_cache_dir, folder) == 0) {
        int n = g_nm_cache_n < cap ? g_nm_cache_n : cap;
        memcpy(items, g_nm_cache, (size_t)n * sizeof(ShellMenuItem));
        return n;
    }
    shellnew_free();
    if (!folder || !folder[0] || cap <= 0) return 0;

    wchar_t wpath[1024];
    if (MultiByteToWideChar(CP_UTF8, 0, folder, -1, wpath, 1024) <= 0) return 0;
    PIDLIST_ABSOLUTE pidl = NULL;
    if (FAILED(SHParseDisplayName(wpath, NULL, &pidl, 0, NULL)) || !pidl) return 0;

    IShellExtInit *psei = NULL;
    HRESULT hr = CoCreateInstance(&CLSID_NewMenu_, NULL, CLSCTX_INPROC_SERVER,
                                  &IID_IShellExtInit, (void **)&psei);
    if (SUCCEEDED(hr) && psei) {
        hr = psei->lpVtbl->Initialize(psei, pidl, NULL, NULL);   // le dossier CIBLE de la creation
        if (SUCCEEDED(hr))
            hr = psei->lpVtbl->QueryInterface(psei, &IID_IContextMenu, (void **)&g_nm_cm);
        psei->lpVtbl->Release(psei);
    }
    CoTaskMemFree(pidl);
    if (FAILED(hr) || !g_nm_cm) { shellnew_free(); return 0; }

    if (FAILED(g_nm_cm->lpVtbl->QueryInterface(g_nm_cm, &IID_IContextMenu2, (void **)&g_nm_cm2)))
        g_nm_cm2 = NULL;

    g_nm_menu = CreatePopupMenu();
    if (!g_nm_menu) { shellnew_free(); return 0; }
    // CMF_NORMAL : le handler remplit le popup avec Dossier / Raccourci / --- / modeles.
    if (FAILED(g_nm_cm->lpVtbl->QueryContextMenu(g_nm_cm, g_nm_menu, 0, ID_FIRST, ID_LAST, CMF_NORMAL))) {
        shellnew_free(); return 0;
    }
    // Certains handlers ne peuplent qu'a l'ouverture du popup : on le leur signale.
    if (g_nm_cm2) g_nm_cm2->lpVtbl->HandleMenuMsg(g_nm_cm2, WM_INITMENUPOPUP, (WPARAM)g_nm_menu, 0);

    // Le handler "Nouveau" renvoie l'EXTENSION comme verbe (".txt", ".docx"...) : c'est ce qui
    // nous permet d'afficher la vraie icone du type de fichier.
    int n = enum_hmenu(g_nm_menu, items, cap, g_nm_cm);
    shellnew_resolve_exts(items, n);   // le handler ne donne pas l'extension -> on la deduit
    // Memorise la liste pour les prochaines ouvertures (les hbmp sont valides tant que g_nm_cm
    // vit -- il n'est jamais libere apres ce point, sciemment).
    int nc = n < SHELLNEW_CAP_LOCAL ? n : SHELLNEW_CAP_LOCAL;
    memcpy(g_nm_cache, items, (size_t)nc * sizeof(ShellMenuItem));
    g_nm_cache_n = nc;
    snprintf(g_nm_cache_dir, sizeof(g_nm_cache_dir), "%s", folder);
    return n;
}

// Rechauffe le cache libelle->extension SANS toucher aux globaux (objets COM LOCAUX) : peut
// donc tourner sur le thread de prechauffage, pour que le 1er clic droit ne paie pas les
// ~670 ms de l'enumeration HKCR. Le thread doit avoir fait CoInitializeEx.
static void shellnew_prewarm_impl(const char *folder) {
    if (!folder || !folder[0]) return;
    if (g_ext_cache_n > 0) return;   // deja rechauffe
    wchar_t wpath[1024];
    if (MultiByteToWideChar(CP_UTF8, 0, folder, -1, wpath, 1024) <= 0) return;
    PIDLIST_ABSOLUTE pidl = NULL;
    if (FAILED(SHParseDisplayName(wpath, NULL, &pidl, 0, NULL)) || !pidl) return;

    IShellExtInit *psei = NULL;
    IContextMenu  *cm   = NULL;
    IContextMenu2 *cm2  = NULL;
    HMENU m = NULL;
    if (SUCCEEDED(CoCreateInstance(&CLSID_NewMenu_, NULL, CLSCTX_INPROC_SERVER,
                                   &IID_IShellExtInit, (void **)&psei)) && psei) {
        if (SUCCEEDED(psei->lpVtbl->Initialize(psei, pidl, NULL, NULL)))
            psei->lpVtbl->QueryInterface(psei, &IID_IContextMenu, (void **)&cm);
        psei->lpVtbl->Release(psei);
    }
    CoTaskMemFree(pidl);
    if (cm) {
        if (FAILED(cm->lpVtbl->QueryInterface(cm, &IID_IContextMenu2, (void **)&cm2))) cm2 = NULL;
        m = CreatePopupMenu();
        if (m) {
            if (SUCCEEDED(cm->lpVtbl->QueryContextMenu(cm, m, 0, ID_FIRST, ID_LAST, CMF_NORMAL))) {
                if (cm2) cm2->lpVtbl->HandleMenuMsg(cm2, WM_INITMENUPOPUP, (WPARAM)m, 0);
                ShellMenuItem tmp[SHELLNEW_CAP_LOCAL];
                int n = enum_hmenu(m, tmp, SHELLNEW_CAP_LOCAL, cm);
                shellnew_resolve_exts(tmp, n);   // remplit g_ext_cache (le vrai objectif)
            }
            DestroyMenu(m);
        }
        if (cm2) cm2->lpVtbl->Release(cm2);
        cm->lpVtbl->Release(cm);
    }
}

static void shellnew_invoke_impl(int cmd, HWND owner) {
    if (!g_nm_cm || cmd < 0) return;
    CMINVOKECOMMANDINFO ici;
    memset(&ici, 0, sizeof(ici));
    ici.cbSize = sizeof(ici);
    ici.hwnd   = owner;
    ici.lpVerb = MAKEINTRESOURCEA(cmd);
    ici.nShow  = SW_SHOWNORMAL;
    g_nm_cm->lpVtbl->InvokeCommand(g_nm_cm, &ici);
}

// --- Creation d'un fichier depuis un modele "Nouveau" -------------------------------------
// On n'utilise PAS InvokeCommand du handler CLSID_NewMenu : sans site IShellView il renvoie
// E_FAIL (il veut enchainer sur le renommage dans la vue de l'Explorateur). On refait donc ce
// qu'il ferait, a partir de HKCR\<ext>\ShellNew :
//   FileName -> copier ce modele depuis le dossier Templates ; Data -> ecrire ces octets ;
//   NullFile / aucune valeur -> fichier vide (cas de .txt, .bmp... sur Windows recent, ou les
//   modeles sont integres au handler et absents du registre).
static int write_blob(const wchar_t *dest, const void *data, DWORD len) {
    HANDLE f = CreateFileW(dest, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return 0;
    DWORD wr = 0;
    int ok = (len == 0) || (WriteFile(f, data, len, &wr, NULL) && wr == len);
    CloseHandle(f);
    if (!ok) DeleteFileW(dest);
    return ok;
}

// Cherche le modele `name` (nom simple ou chemin) dans les dossiers Templates utilisateur puis
// commun. Renvoie 1 et remplit out[] si trouve.
static int find_template(const wchar_t *name, wchar_t *out, int cap) {
    wchar_t exp[MAX_PATH];
    if (!ExpandEnvironmentStringsW(name, exp, MAX_PATH)) lstrcpynW(exp, name, MAX_PATH);
    if (wcschr(exp, L'\\') && GetFileAttributesW(exp) != INVALID_FILE_ATTRIBUTES) {
        lstrcpynW(out, exp, cap); return 1;
    }
    const int folders[2] = { CSIDL_TEMPLATES, CSIDL_COMMON_TEMPLATES };
    for (int i = 0; i < 2; i++) {
        wchar_t dir[MAX_PATH];
        if (FAILED(SHGetFolderPathW(NULL, folders[i], NULL, 0, dir))) continue;
        wchar_t cand[MAX_PATH * 2];
        _snwprintf_s(cand, MAX_PATH * 2, _TRUNCATE, L"%s\\%s", dir, exp);
        if (GetFileAttributesW(cand) != INVALID_FILE_ATTRIBUTES) { lstrcpynW(out, cand, cap); return 1; }
    }
    return 0;
}

// Lit la valeur par defaut d'une cle HKCR (ex. HKCR\.txt -> "txtfile"). Renvoie 1 si non vide.
static int hkcr_default(const wchar_t *key, wchar_t *out, DWORD cch_out) {
    HKEY hk;
    if (RegOpenKeyExW(HKEY_CLASSES_ROOT, key, 0, KEY_READ, &hk) != ERROR_SUCCESS) return 0;
    DWORD cb = cch_out * sizeof(wchar_t), type = 0;
    LONG r = RegQueryValueExW(hk, NULL, NULL, &type, (BYTE *)out, &cb);
    RegCloseKey(hk);
    if (r != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ) || cb < sizeof(wchar_t)) return 0;
    out[cch_out - 1] = 0;
    return out[0] != 0;
}

static int hkcr_has_subkey(const wchar_t *ext, const wchar_t *sub) {
    wchar_t key[192];
    _snwprintf_s(key, 192, _TRUNCATE, L"%s\\%s", ext, sub);
    HKEY hk;
    if (RegOpenKeyExW(HKEY_CLASSES_ROOT, key, 0, KEY_READ, &hk) != ERROR_SUCCESS) return 0;
    RegCloseKey(hk);
    return 1;
}

// Le handler "Nouveau" n'expose ni verbe ni extension pour ses modeles : ses entrees ne portent
// que le NOM CONVIVIAL du type ("Document texte", "Archive WinRAR ZIP"...). On fait le chemin
// inverse : parcourir les ".xxx" de HKCR et comparer leur nom de type au libelle du menu.
//
// Deux sources de nom, car aucune ne les couvre toutes : le nom brut du ProgID
// (HKCR\.zip -> WinRAR.ZIP -> "Archive WinRAR ZIP") et le FriendlyDocName calcule par le shell
// (.txt -> "Document texte"). Plusieurs extensions pouvant partager un nom (.txt et .log sont
// toutes deux "Document texte"), on classe les candidates :
//   +4 : l'extension a une cle ShellNew (c'est celle que le shell propose vraiment) ;
//   +2 : son ProgID commence par l'extension sans le point (.txt -> "txtfile", pas .log).
#define SHELLNEW_SCAN_CAP 64   // borne du tableau de scores (le sous-menu est bien plus court)

// HKCR compte des milliers de cles : on ne l'enumere QU'UNE FOIS pour tout le sous-menu, en
// confrontant chaque extension a tous les libelles encore a resoudre.
static void resolve_from_registry(ShellMenuItem *items, int n, int *score) {
    for (DWORD idx = 0; ; idx++) {
        wchar_t ext[128];
        DWORD cch = 128;
        if (RegEnumKeyExW(HKEY_CLASSES_ROOT, idx, ext, &cch, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) break;
        if (ext[0] != L'.' || !ext[1]) continue;

        // Les deux noms possibles de ce type, calcules une seule fois.
        wchar_t progid[256] = {0}, name[256] = {0}, friendly[256];
        char n_progid[512] = {0}, n_friendly[512] = {0};
        if (hkcr_default(ext, progid, 256) && hkcr_default(progid, name, 256))
            WideCharToMultiByte(CP_UTF8, 0, name, -1, n_progid, sizeof(n_progid), NULL, NULL);
        DWORD fl = 256;
        if (SUCCEEDED(AssocQueryStringW(ASSOCF_NOFIXUPS, ASSOCSTR_FRIENDLYDOCNAME, ext, NULL, friendly, &fl)))
            WideCharToMultiByte(CP_UTF8, 0, friendly, -1, n_friendly, sizeof(n_friendly), NULL, NULL);
        if (!n_progid[0] && !n_friendly[0]) continue;

        int sc = -1;   // calcule paresseusement : seulement si un libelle correspond
        for (int i = 0; i < n; i++) {
            ShellMenuItem *it = &items[i];
            if (it->cmd < 0 || it->submenu || !it->label[0]) continue;
            if (_stricmp(n_progid, it->label) != 0 && _stricmp(n_friendly, it->label) != 0) continue;
            if (sc < 0) {
                sc = 1;
                if (hkcr_has_subkey(ext, L"ShellNew")) sc += 4;
                if (progid[0] && _wcsnicmp(progid, ext + 1, wcslen(ext) - 1) == 0) sc += 2;
            }
            if (sc > score[i]) {
                score[i] = sc;
                WideCharToMultiByte(CP_UTF8, 0, ext, -1, it->verb, sizeof(it->verb), NULL, NULL);
            }
        }
    }
}

static const char *ext_cache_get(const char *label) {
    for (int i = 0; i < g_ext_cache_n; i++)
        if (_stricmp(g_ext_cache[i].label, label) == 0) return g_ext_cache[i].ext;
    return NULL;
}
static void ext_cache_put(const char *label, const char *ext) {
    if (ext_cache_get(label)) return;
    if (g_ext_cache_n >= (int)(sizeof(g_ext_cache) / sizeof(g_ext_cache[0]))) return;
    ExtCacheEntry *e = &g_ext_cache[g_ext_cache_n++];
    snprintf(e->label, sizeof(e->label), "%s", label);
    snprintf(e->ext,   sizeof(e->ext),   "%s", ext);
}

void shellnew_resolve_exts(ShellMenuItem *items, int n) {
    // Modeles INTEGRES au handler : leur libelle n'est le nom d'aucun type enregistre
    // ("Image bitmap" alors que .bmp s'appelle "Fichier BMP"). Repli explicite.
    static const struct { const char *label; const char *ext; } builtin[] = {
        { "Image bitmap", ".bmp" }, { "Bitmap image", ".bmp" },
    };
    if (n > SHELLNEW_SCAN_CAP) n = SHELLNEW_SCAN_CAP;

    // 1) Cache d'abord : chaque libelle deja resolu evite tout acces au registre.
    int need_scan = 0;
    for (int i = 0; i < n; i++) {
        ShellMenuItem *it = &items[i];
        if (it->cmd < 0 || it->submenu || it->verb[0] || !it->label[0]) continue;
        const char *c = ext_cache_get(it->label);
        if (c) snprintf(it->verb, sizeof(it->verb), "%s", c);
        else   need_scan = 1;
    }

    // 2) Il reste des libelles inconnus -> une (seule) passe HKCR, puis on memorise.
    if (need_scan) {
        int score[SHELLNEW_SCAN_CAP] = {0};
        for (int i = 0; i < n; i++) if (items[i].verb[0]) score[i] = 1000;   // deja resolu : intouchable
        resolve_from_registry(items, n, score);
        for (int i = 0; i < n; i++) {
            ShellMenuItem *it = &items[i];
            if (it->cmd < 0 || it->submenu || !it->label[0]) continue;
            if (it->verb[0] && it->verb[0] == '.' && score[i] < 1000) ext_cache_put(it->label, it->verb);
        }
    }

    // 3) Repli pour les modeles integres, mis en cache aussi.
    for (int i = 0; i < n; i++) {
        ShellMenuItem *it = &items[i];
        if (it->cmd < 0 || it->submenu || it->verb[0] || !it->label[0]) continue;
        for (size_t b = 0; b < sizeof(builtin) / sizeof(builtin[0]); b++)
            if (_stricmp(it->label, builtin[b].label) == 0) {
                snprintf(it->verb, sizeof(it->verb), "%s", builtin[b].ext);
                ext_cache_put(it->label, builtin[b].ext);
                break;
            }
    }
}

int shellnew_create(const char *ext, const char *dest_path) {
    if (!ext || !ext[0] || !dest_path || !dest_path[0]) return 0;
    wchar_t wdest[1024];
    if (MultiByteToWideChar(CP_UTF8, 0, dest_path, -1, wdest, 1024) <= 0) return 0;

    wchar_t wext[64];
    if (MultiByteToWideChar(CP_UTF8, 0, ext, -1, wext, 64) <= 0) return 0;
    wchar_t key[128];
    _snwprintf_s(key, 128, _TRUNCATE, L"%s\\ShellNew", wext);

    HKEY hk = NULL;
    if (RegOpenKeyExW(HKEY_CLASSES_ROOT, key, 0, KEY_READ, &hk) == ERROR_SUCCESS) {
        wchar_t tpl[MAX_PATH];
        DWORD cb = sizeof(tpl), type = 0;
        if (RegQueryValueExW(hk, L"FileName", NULL, &type, (BYTE *)tpl, &cb) == ERROR_SUCCESS && cb > 2) {
            wchar_t src[MAX_PATH * 2];
            if (find_template(tpl, src, MAX_PATH * 2) && CopyFileW(src, wdest, TRUE)) {
                SetFileAttributesW(wdest, FILE_ATTRIBUTE_NORMAL);   // les modeles sont souvent en lecture seule
                RegCloseKey(hk); return 1;
            }
        }
        cb = 0;
        if (RegQueryValueExW(hk, L"Data", NULL, &type, NULL, &cb) == ERROR_SUCCESS && cb > 0 && cb < (1u << 20)) {
            BYTE *buf = (BYTE *)HeapAlloc(GetProcessHeap(), 0, cb);
            if (buf) {
                int ok = 0;
                if (RegQueryValueExW(hk, L"Data", NULL, &type, buf, &cb) == ERROR_SUCCESS)
                    ok = write_blob(wdest, buf, cb);
                HeapFree(GetProcessHeap(), 0, buf);
                if (ok) { RegCloseKey(hk); return 1; }
            }
        }
        RegCloseKey(hk);
    }
    // NullFile, ou extension sans modele au registre : fichier vide.
    return write_blob(wdest, NULL, 0);
}

static void shellmenu_invoke_impl(int cmd, HWND owner) {
    // Le menu ouvert designe son contexte : celui du FOND (garde en cache) ou celui de l'item.
    IContextMenu *cm = g_shell_ctx_bg ? g_bg_cm : g_cm;
    if (!cm || cmd < 0) return;
    CMINVOKECOMMANDINFO ici;
    memset(&ici, 0, sizeof(ici));
    ici.cbSize = sizeof(ici);
    ici.hwnd   = owner;
    ici.lpVerb = MAKEINTRESOURCEA(cmd);   // l'offset de commande tient lieu de "verbe"
    ici.nShow  = SW_SHOWNORMAL;
    cm->lpVtbl->InvokeCommand(cm, &ici);
}
