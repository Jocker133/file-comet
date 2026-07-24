#include "pool.h"
#include <assert.h>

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

void pool_submit(PTP_WORK_CALLBACK fn, void *context) {
    InitOnceExecuteOnce(&s_once, pool_init_once, NULL, NULL);
    // Environnement = notre pool plafonne (repli : pool par defaut si la creation a rate).
    PTP_WORK work = CreateThreadpoolWork(fn, context, s_pool ? &s_env : NULL);
    assert(work != NULL && "CreateThreadpoolWork a echoue");
    SubmitThreadpoolWork(work);   // met le travail en file ; un thread du pool le prendra
    // NB: le callback fera CloseThreadpoolWork(work) une fois termine.
}
