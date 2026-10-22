#include "pool.h"
#include "arena.h"   // xmalloc, mem_fatal
#include <assert.h>
#include <stdlib.h>   // malloc/free (contexte du trampoline)

// Pool PRIVE avec un PLAFOND de threads. Le pool PAR DEFAUT de Windows grossit
// agressivement quand les callbacks bloquent sur l'I/O (jusqu'a ~500 threads) ; or la
// recherche n'enregistre que 64 workers (sh->workers[]) -- au-dela, les resultats des
// threads surnumeraires etaient PERDUS en silence (couverture d'index variable d'un
// run a l'autre sur C:\). Le plafond borne aussi la memoire (arenes par worker) et le
// thrash disque. 2x les coeurs (I/O bloquante), borne a 4..48 (48 << 64, marge sure).
//
// DEUX pools, pas un. Une seule file servait tout le monde dans l'ordre d'arrivee : le dossier
// dans lequel on venait d'entrer attendait derriere les lots d'indexation d'une recherche (jusqu'a
// 256 en file) ou derriere les taches d'une passe dans le contenu, qui gardent leur thread toute
// la passe -- 16 taches, soit TOUT le pool d'une machine a 4 coeurs, plus d'une minute sur un
// disque entier. Mesure ici (20 coeurs, SSD) pendant l'indexation de C:\ : 391 ms en file pour
// 0 ms de lecture. Les gestes ont donc leurs propres threads (pool_submit_interactive).
typedef struct PoolSlot {
    INIT_ONCE           once;
    PTP_POOL            pool;
    TP_CALLBACK_ENVIRON env;
    DWORD               min_t, max_t;   // 0 = calcule d'apres les coeurs (fond)
} PoolSlot;

static PoolSlot s_bg = { INIT_ONCE_STATIC_INIT, NULL, { 0 }, 2, 0 };
// Interactif : peu de threads suffisent, chaque geste est court. Assez pour qu'un dossier sur
// un partage qui ne repond plus (qui tient son thread le temps du delai reseau) n'empeche pas
// d'ouvrir les suivants.
static PoolSlot s_ui = { INIT_ONCE_STATIC_INIT, NULL, { 0 }, 1, 8 };
// Vue : la taille des dossiers affiches (6 au plus a la fois, cf. sizes.c) et la verification
// des resultats de recherche a l'ecran. Jamais derriere une indexation.
static PoolSlot s_view = { INIT_ONCE_STATIC_INIT, NULL, { 0 }, 0, 8 };

static BOOL CALLBACK pool_init_once(PINIT_ONCE io, void *param, void **ctx) {
    (void)io; (void)ctx;
    PoolSlot *ps = (PoolSlot *)param;
    ps->pool = CreateThreadpool(NULL);
    if (ps->pool) {
        DWORD n = ps->max_t;
        if (n == 0) {
            SYSTEM_INFO si;
            GetSystemInfo(&si);
            n = si.dwNumberOfProcessors * 2;
            if (n < 4)  n = 4;
            if (n > 48) n = 48;
        }
        SetThreadpoolThreadMaximum(ps->pool, n);
        SetThreadpoolThreadMinimum(ps->pool, ps->min_t);
        InitializeThreadpoolEnvironment(&ps->env);
        SetThreadpoolCallbackPool(&ps->env, ps->pool);
    }
    return TRUE;
}

// --- Comptage des jobs en vol (pour l'attente d'arret) ---
// Le contrat "le callback ferme lui-meme son PTP_WORK" empeche d'utiliser un cleanup group
// (il faudrait que le pool garde la propriete des objets). On compte donc a la main, via un
// TRAMPOLINE : il enrobe l'appel du vrai callback pour decrementer APRES son retour. Un seul
// compte pour les deux pools : l'arret attend tout le monde.
static volatile LONG s_inflight = 0;
static volatile LONG s_abort    = 0;

typedef struct { PTP_WORK_CALLBACK fn; void *ctx; } PoolJob;

static void CALLBACK pool_trampoline(PTP_CALLBACK_INSTANCE inst, void *ctx, PTP_WORK work) {
    PoolJob job = *(PoolJob *)ctx;
    free(ctx);
    job.fn(inst, job.ctx, work);   // c'est LUI qui fait CloseThreadpoolWork(work)
    InterlockedDecrement(&s_inflight);
}

static void submit_to(PoolSlot *ps, PTP_WORK_CALLBACK fn, void *context) {
    InitOnceExecuteOnce(&ps->once, pool_init_once, ps, NULL);
    // Un travail qu'on ne peut pas soumettre ne peut pas non plus etre abandonne en silence :
    // l'appelant a deja pose son etat "en cours" (scan, recherche, construction...) et attend
    // sa fin -- deux d'entre eux en bouclant sur le fil d'interface. Sans travail, plus de fin,
    // et l'application se figeait. Une allocation de 16 octets refusee signale une machine
    // deja a bout : on s'arrete PAR LE RAPPORT (cf. xmalloc).
    PoolJob *job = (PoolJob *)xmalloc(sizeof(PoolJob));
    job->fn = fn; job->ctx = context;
    InterlockedIncrement(&s_inflight);   // AVANT la soumission : jamais de trou dans le compte
    // Environnement = notre pool plafonne (repli : pool par defaut si la creation a rate).
    PTP_WORK work = CreateThreadpoolWork(pool_trampoline, job, ps->pool ? &ps->env : NULL);
    if (!work) mem_fatal(sizeof(PoolJob));   // meme raison : l'appelant attendrait sans fin
    SubmitThreadpoolWork(work);   // met le travail en file ; un thread du pool le prendra
}

void pool_submit(PTP_WORK_CALLBACK fn, void *context)             { submit_to(&s_bg, fn, context); }
void pool_submit_interactive(PTP_WORK_CALLBACK fn, void *context) { submit_to(&s_ui, fn, context); }
void pool_submit_view(PTP_WORK_CALLBACK fn, void *context)        { submit_to(&s_view, fn, context); }

void pool_begin_shutdown(void) { InterlockedExchange(&s_abort, 1); }
int  pool_aborting(void)       { return s_abort != 0; }

int pool_wait_idle(DWORD ms) {
    // Sondage plutot qu'un evenement : on est sur le chemin de fermeture, la simplicite prime
    // et un evenement aurait lui-meme un probleme de duree de vie.
    for (DWORD waited = 0; ; waited += 5) {
        if (InterlockedCompareExchange(&s_inflight, 0, 0) == 0) return 1;
        if (waited >= ms) return 0;
        Sleep(5);
    }
}
