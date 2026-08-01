#include "pool.h"
#include <assert.h>
#include <stdlib.h>   // malloc/free (contexte du trampoline)

// Pool PRIVE avec un PLAFOND de threads. Le pool PAR DEFAUT de Windows grossit
// agressivement quand les callbacks bloquent sur l'I/O (jusqu'a ~500 threads) ; or la
// recherche n'enregistre que 64 workers (sh->workers[]) -- au-dela, les resultats des
// threads surnumeraires etaient PERDUS en silence (couverture d'index variable d'un
// run a l'autre sur C:\). Le plafond borne aussi la memoire (arenes par worker) et le
// thrash disque. 2x les coeurs (I/O bloquante), borne a 4..48 (48 << 64, marge sure).
static INIT_ONCE           s_once = INIT_ONCE_STATIC_INIT;
static PTP_POOL            s_pool = NULL;
static TP_CALLBACK_ENVIRON s_env;

static BOOL CALLBACK pool_init_once(PINIT_ONCE io, void *param, void **ctx) {
    (void)io; (void)param; (void)ctx;
    s_pool = CreateThreadpool(NULL);
    if (s_pool) {
        SYSTEM_INFO si;
        GetSystemInfo(&si);
        DWORD n = si.dwNumberOfProcessors * 2;
        if (n < 4)  n = 4;
        if (n > 48) n = 48;
        SetThreadpoolThreadMaximum(s_pool, n);
        SetThreadpoolThreadMinimum(s_pool, 2);
        InitializeThreadpoolEnvironment(&s_env);
        SetThreadpoolCallbackPool(&s_env, s_pool);
    }
    return TRUE;
}

// --- Comptage des jobs en vol (pour l'attente d'arret) ---
// Le contrat "le callback ferme lui-meme son PTP_WORK" empeche d'utiliser un cleanup group
// (il faudrait que le pool garde la propriete des objets). On compte donc a la main, via un
// TRAMPOLINE : il enrobe l'appel du vrai callback pour decrementer APRES son retour.
static volatile LONG s_inflight = 0;
static volatile LONG s_abort    = 0;

typedef struct { PTP_WORK_CALLBACK fn; void *ctx; } PoolJob;

static void CALLBACK pool_trampoline(PTP_CALLBACK_INSTANCE inst, void *ctx, PTP_WORK work) {
    PoolJob job = *(PoolJob *)ctx;
    free(ctx);
    job.fn(inst, job.ctx, work);   // c'est LUI qui fait CloseThreadpoolWork(work)
    InterlockedDecrement(&s_inflight);
}

void pool_submit(PTP_WORK_CALLBACK fn, void *context) {
    InitOnceExecuteOnce(&s_once, pool_init_once, NULL, NULL);
    PoolJob *job = (PoolJob *)malloc(sizeof(PoolJob));
    // Sans le wrapper on ne peut pas compter le job : plutot que de le lancer NON COMPTE
    // (il echapperait a l'attente d'arret), on le soumet quand meme mais on n'a pas le choix
    // -- une allocation de 16 octets qui rate signale une machine deja perdue.
    assert(job != NULL && "allocation du job de pool");
    if (!job) return;
    job->fn = fn; job->ctx = context;
    InterlockedIncrement(&s_inflight);   // AVANT la soumission : jamais de trou dans le compte
    // Environnement = notre pool plafonne (repli : pool par defaut si la creation a rate).
    PTP_WORK work = CreateThreadpoolWork(pool_trampoline, job, s_pool ? &s_env : NULL);
    assert(work != NULL && "CreateThreadpoolWork a echoue");
    if (!work) { InterlockedDecrement(&s_inflight); free(job); return; }
    SubmitThreadpoolWork(work);   // met le travail en file ; un thread du pool le prendra
}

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
