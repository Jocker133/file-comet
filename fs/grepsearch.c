// fs/grepsearch.c -- la passe (contenu) sur un ensemble de fichiers. Voir grepsearch.h.

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "grepsearch.h"
#include "files.h"     // files_path_join
#include "pool.h"      // pool_submit, pool_aborting
#include "app.h"       // g_hwnd, LOG

#define GREP_CHUNK  64    // fichiers pris d'un coup par un worker : assez pour amortir
                          // l'atomique, assez peu pour que les gros fichiers se repartissent
#define GREP_JOBS   16    // taches soumises au pool ; chacune boucle sur les tranches

typedef struct GrepRec { int file; int off; int n; } GrepRec;   // un fichier qui a des hits

typedef struct GrepWorker {
    LONG     run_id;       // la passe a laquelle il appartient (cf. acquire_worker)
    Arena    hits_arena;   // GrepHit[] contigus
    GrepHit *hits;
    int      hit_count;
    Arena    rec_arena;    // GrepRec[] contigus
    GrepRec *recs;
    int      rec_count;
    int      files_scanned, files_hit, skip_bin, skip_size, skip_mask;
} GrepWorker;

struct GrepRun {
    LONG             id;            // unique, jamais reutilise
    const GrepSet   *set;
    GrepNeedle       needle;
    char             mask[128];
    volatile LONG    cancel;
    volatile LONG    next;          // prochain fichier a distribuer
    volatile LONG    outstanding;   // taches en vol ; 0 => fin
    volatile LONG    done;
    volatile LONG    total_hits;    // pour le plafond global
    volatile LONG    truncated;
    unsigned long long t0;
    CRITICAL_SECTION lock;
    GrepWorker      *workers[64];
    int              worker_count;
};

// Le worker d'un thread est retrouve par le NUMERO de la passe, jamais par son adresse : la
// passe precedente est liberee avec ses workers, et calloc rend volontiers la meme adresse a la
// suivante -- comparer des pointeurs aurait fait ecrire les resultats dans un worker mort.
__declspec(thread) static GrepWorker *t_gw;
__declspec(thread) static LONG        t_gw_id;
static volatile LONG s_run_seq;

static int run_aborted(const GrepRun *r) {
    return pool_aborting() || r->cancel || r->truncated;
}

static GrepWorker *acquire_worker(GrepRun *r) {
    if (t_gw && t_gw_id == r->id) return t_gw;
    GrepWorker *w = (GrepWorker *)calloc(1, sizeof(GrepWorker));
    if (!w) return NULL;
    w->run_id = r->id;
    w->hits_arena = arena_create((size_t)GREP_HITS_MAX * sizeof(GrepHit));   // reserve, commit a la demande
    w->rec_arena  = arena_create((size_t)GREP_HITS_MAX * sizeof(GrepRec));
    EnterCriticalSection(&r->lock);
    if (r->worker_count < 64) r->workers[r->worker_count++] = w;
    else LOG("grep: workers[] PLEIN -- resultats du thread %lu perdus", GetCurrentThreadId());
    LeaveCriticalSection(&r->lock);
    t_gw = w; t_gw_id = r->id;
    return w;
}

static void worker_free(GrepWorker *w) {
    if (!w) return;
    if (w->hits_arena.base) arena_destroy(&w->hits_arena);
    if (w->rec_arena.base)  arena_destroy(&w->rec_arena);
    free(w);
}

static void run_free(GrepRun *r) {
    for (int i = 0; i < r->worker_count; i++) worker_free(r->workers[i]);
    DeleteCriticalSection(&r->lock);
    free(r);
}

static void CALLBACK grep_job_run(PTP_CALLBACK_INSTANCE inst, void *ctx, PTP_WORK work) {
    (void)inst;
    GrepRun *r = (GrepRun *)ctx;
    const GrepSet *set = r->set;
    GrepWorker *w = run_aborted(r) ? NULL : acquire_worker(r);
    if (w) {
        GrepHit local[GREP_PER_FILE];
        for (;;) {
            if (run_aborted(r)) break;
            LONG start = InterlockedExchangeAdd(&r->next, GREP_CHUNK);
            if (start >= (LONG)set->n) break;
            LONG end = start + GREP_CHUNK; if (end > (LONG)set->n) end = (LONG)set->n;
            for (LONG i = start; i < end; i++) {
                if (run_aborted(r)) break;
                const char *name = grepset_name(set, (int)i);
                if (r->mask[0] && !grepset_mask_match(name, r->mask)) { w->skip_mask++; continue; }
                if (r->needle.o.max_bytes && set->f[i].size > r->needle.o.max_bytes) { w->skip_size++; continue; }
                char path[1200];
                files_path_join(path, sizeof(path), grepset_dir(set, (int)i), name);
                GrepStats st;
                int k = grep_file(path, &r->needle, local, GREP_PER_FILE, &st);
                w->files_scanned++;
                if (k == GREP_SKIP_BINARY) { w->skip_bin++; continue; }
                if (k == GREP_SKIP_SIZE)   { w->skip_size++; continue; }
                if (k <= 0) continue;
                // Plafond GLOBAL : on s'arrete net et on le dit, plutot que de rendre un
                // resultat "complet" qui ne l'est pas.
                if (InterlockedExchangeAdd(&r->total_hits, k) + k > GREP_HITS_MAX) {
                    InterlockedExchange(&r->truncated, 1);
                    break;
                }
                GrepHit *dst = arena_push_array(&w->hits_arena, GrepHit, k);
                if (w->hit_count == 0) w->hits = dst;
                memcpy(dst, local, (size_t)k * sizeof(GrepHit));
                GrepRec *rc = arena_push_struct(&w->rec_arena, GrepRec);
                if (w->rec_count == 0) w->recs = rc;
                rc->file = (int)i; rc->off = w->hit_count; rc->n = k;
                w->hit_count += k; w->rec_count++;
                w->files_hit++;
            }
        }
    }
    if (InterlockedDecrement(&r->outstanding) == 0) {
        InterlockedExchange(&r->done, 1);
        PostMessageA(g_hwnd, WM_APP, 0, 0);
    }
    CloseThreadpoolWork(work);
}

GrepRun *grep_run_start(const GrepSet *set, const GrepNeedle *needle, const char *mask) {
    if (!set || !needle || needle->len <= 0) return NULL;
    GrepRun *r = (GrepRun *)calloc(1, sizeof(GrepRun));
    if (!r) return NULL;
    r->id     = InterlockedIncrement(&s_run_seq);
    r->set    = set;
    r->needle = *needle;
    if (mask) snprintf(r->mask, sizeof(r->mask), "%s", mask);
    r->t0 = GetTickCount64();
    InitializeCriticalSection(&r->lock);

    int jobs = (set->n + GREP_CHUNK - 1) / GREP_CHUNK;
    if (jobs > GREP_JOBS) jobs = GREP_JOBS;
    if (jobs < 1) jobs = 1;
    r->outstanding = jobs;
    LOG("grep_run \"%s\" sur %d fichiers, %d taches", needle->raw, set->n, jobs);
    for (int j = 0; j < jobs; j++) pool_submit(grep_job_run, r);
    return r;
}

int grep_run_done(const GrepRun *r)     { return r ? (r->done != 0) : 1; }
int grep_run_progress(const GrepRun *r) {
    if (!r) return 0;
    LONG n = r->next;
    return n > (LONG)r->set->n ? r->set->n : (int)n;
}

void grep_run_cancel(GrepRun *r) {
    if (!r) return;
    InterlockedExchange(&r->cancel, 1);
    while (r->outstanding > 0) Sleep(1);   // les workers voient le drapeau et lachent vite
    run_free(r);
}

// Les enregistrements de tous les workers, tries par fichier : c'est ce qui rend la liste
// groupee, et dans l'ordre de l'ensemble, quel que soit l'ordre d'arrivee des tranches.
typedef struct RecRef { int file; int worker; int off; int n; } RecRef;
static int recref_cmp(const void *a, const void *b) {
    const RecRef *x = (const RecRef *)a, *y = (const RecRef *)b;
    return (x->file > y->file) - (x->file < y->file);
}

void grep_run_collect(GrepRun *r, GrepResults *out, Arena *arena) {
    memset(out, 0, sizeof(*out));
    if (!r) return;
    while (r->outstanding > 0) Sleep(1);   // grep_run_done a ete vu ; ceinture

    int total = 0, recs = 0;
    for (int w = 0; w < r->worker_count; w++) {
        GrepWorker *gw = r->workers[w];
        total += gw->hit_count; recs += gw->rec_count;
        out->files_scanned += gw->files_scanned; out->files_hit += gw->files_hit;
        out->skip_bin += gw->skip_bin; out->skip_size += gw->skip_size; out->skip_mask += gw->skip_mask;
    }
    RecRef *refs = (RecRef *)malloc(sizeof(RecRef) * (size_t)(recs > 0 ? recs : 1));
    int k = 0;
    if (refs) {
        for (int w = 0; w < r->worker_count; w++) {
            GrepWorker *gw = r->workers[w];
            for (int i = 0; i < gw->rec_count; i++) {
                refs[k].file = gw->recs[i].file; refs[k].worker = w;
                refs[k].off = gw->recs[i].off;   refs[k].n = gw->recs[i].n; k++;
            }
        }
        qsort(refs, (size_t)k, sizeof(RecRef), recref_cmp);
    }
    arena_reset(arena);
    GrepHit *hits = arena_push_array(arena, GrepHit, total > 0 ? total : 1);
    int *hf = arena_push_array(arena, int, total > 0 ? total : 1);
    int g = 0;
    for (int i = 0; i < k; i++) {
        GrepWorker *gw = r->workers[refs[i].worker];
        memcpy(hits + g, gw->hits + refs[i].off, (size_t)refs[i].n * sizeof(GrepHit));
        for (int j = 0; j < refs[i].n; j++) hf[g + j] = refs[i].file;
        g += refs[i].n;
    }
    free(refs);
    out->hits = hits; out->hit_file = hf; out->n = g;
    out->truncated = r->truncated ? 1 : 0;
    out->ms = GetTickCount64() - r->t0;
    LOG("grep: \"%s\" -> %d correspondances dans %d fichiers (%d lus, %d binaires, %d trop gros, %d hors masque%s) en %llu ms",
        r->needle.raw, g, out->files_hit, out->files_scanned, out->skip_bin, out->skip_size,
        out->skip_mask, out->truncated ? ", TRONQUE" : "", (unsigned long long)out->ms);
    run_free(r);
}
