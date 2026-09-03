// fs/grepsearch.c -- la seconde passe (contenu) sur l'index de recherche. Voir grepsearch.h.

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "grepsearch.h"
#include "search.h"    // search_refilter
#include "files.h"     // files_path_join
#include "pool.h"      // pool_submit, pool_aborting
#include "arena.h"

volatile LONG g_grep_cur_gen[MAX_TABS];

typedef struct GrepShared GrepShared;   // opaque pour app.h, concret ici

#define GREP_CHUNK  64    // entrees prises d'un coup par un worker : assez pour amortir
                          // l'atomique, assez peu pour que les gros fichiers se repartissent
#define GREP_JOBS   16    // taches soumises au pool ; chacune boucle sur les tranches

typedef struct GrepRec { int entry; int off; int n; } GrepRec;   // une entree qui a des hits

typedef struct GrepWorker {
    int      gen;
    Arena    hits_arena;   // GrepHit[] contigus
    GrepHit *hits;
    int      hit_count;
    Arena    rec_arena;    // GrepRec[] contigus
    GrepRec *recs;
    int      rec_count;
    int      files_scanned, files_hit, skip_bin, skip_size;
} GrepWorker;

struct GrepShared {
    int              gen, pane;
    volatile LONG    next;          // prochaine entree a distribuer
    volatile LONG    outstanding;   // taches en vol ; 0 => fin
    volatile LONG    done;
    volatile LONG    total_hits;    // pour le plafond global
    volatile LONG    truncated;
    int              count;
    GrepNeedle       needle;
    const FileEntry *entries;       // instantane des tableaux de l'index (le proprietaire
    char           **reldir;        // -- le panneau -- ne les remplace qu'apres grep_cancel)
    char             root[1024];
    CRITICAL_SECTION lock;
    GrepWorker      *workers[64];
    int              worker_count;
};

__declspec(thread) static GrepWorker *t_gw;
__declspec(thread) static int         t_gw_gen;

static int grep_aborted(const GrepShared *sh) {
    return pool_aborting() || g_grep_cur_gen[sh->pane] != (LONG)sh->gen || sh->truncated;
}

static GrepWorker *acquire_worker(GrepShared *sh) {
    if (t_gw && t_gw_gen == sh->gen) return t_gw;
    GrepWorker *w = (GrepWorker *)calloc(1, sizeof(GrepWorker));
    if (!w) return NULL;
    w->gen = sh->gen;
    w->hits_arena = arena_create((size_t)GREP_HITS_MAX * sizeof(GrepHit));   // reserve, commit a la demande
    w->rec_arena  = arena_create((size_t)GREP_HITS_MAX * sizeof(GrepRec));
    EnterCriticalSection(&sh->lock);
    if (sh->worker_count < 64) sh->workers[sh->worker_count++] = w;
    else LOG("grep: workers[] PLEIN -- resultats du thread %lu perdus", GetCurrentThreadId());
    LeaveCriticalSection(&sh->lock);
    t_gw = w; t_gw_gen = sh->gen;
    return w;
}

static void worker_free(GrepWorker *w) {
    if (!w) return;
    if (w->hits_arena.base) arena_destroy(&w->hits_arena);
    if (w->rec_arena.base)  arena_destroy(&w->rec_arena);
    free(w);
}

static void shared_free(GrepShared *sh) {
    for (int i = 0; i < sh->worker_count; i++) worker_free(sh->workers[i]);
    DeleteCriticalSection(&sh->lock);
    free(sh);
}

static void CALLBACK grep_job_run(PTP_CALLBACK_INSTANCE inst, void *ctx, PTP_WORK work) {
    (void)inst;
    GrepShared *sh = (GrepShared *)ctx;
    GrepWorker *w = grep_aborted(sh) ? NULL : acquire_worker(sh);
    if (w) {
        GrepHit local[GREP_PER_FILE];
        for (;;) {
            if (grep_aborted(sh)) break;
            LONG start = InterlockedExchangeAdd(&sh->next, GREP_CHUNK);
            if (start >= (LONG)sh->count) break;
            LONG end = start + GREP_CHUNK; if (end > (LONG)sh->count) end = (LONG)sh->count;
            for (LONG i = start; i < end; i++) {
                if (grep_aborted(sh)) break;
                const FileEntry *e = &sh->entries[i];
                if (e->is_dir) continue;
                if (sh->needle.o.max_bytes && e->size > sh->needle.o.max_bytes) { w->skip_size++; continue; }
                char dir[1024], path[1200];
                const char *rel = sh->reldir[i];
                if (rel && rel[0]) files_path_join(dir, sizeof(dir), sh->root, rel);
                else               snprintf(dir, sizeof(dir), "%s", sh->root);
                files_path_join(path, sizeof(path), dir, e->name);
                GrepStats st;
                int r = grep_file(path, &sh->needle, local, GREP_PER_FILE, &st);
                w->files_scanned++;
                if (r == GREP_SKIP_BINARY) { w->skip_bin++; continue; }
                if (r == GREP_SKIP_SIZE)   { w->skip_size++; continue; }
                if (r <= 0) continue;
                // Plafond GLOBAL : on s'arrete net et on le dit, plutot que de rendre un
                // resultat "complet" qui ne l'est pas.
                if (InterlockedExchangeAdd(&sh->total_hits, r) + r > GREP_HITS_MAX) {
                    InterlockedExchange(&sh->truncated, 1);
                    break;
                }
                GrepHit *dst = arena_push_array(&w->hits_arena, GrepHit, r);
                if (w->hit_count == 0) w->hits = dst;
                memcpy(dst, local, (size_t)r * sizeof(GrepHit));
                GrepRec *rc = arena_push_struct(&w->rec_arena, GrepRec);
                if (w->rec_count == 0) w->recs = rc;
                rc->entry = (int)i; rc->off = w->hit_count; rc->n = r;
                w->hit_count += r; w->rec_count++;
                w->files_hit++;
            }
        }
    }
    if (InterlockedDecrement(&sh->outstanding) == 0) {
        InterlockedExchange(&sh->done, 1);
        PostMessageA(g_hwnd, WM_APP, 0, 0);
    }
    CloseThreadpoolWork(work);
}

static void pane_results_reset(Pane *pane) {
    pane->grep_hits = NULL; pane->grep_off = NULL; pane->grep_n = NULL;
    pane->grep_files_hit = pane->grep_files_scanned = 0;
    pane->grep_skip_bin = pane->grep_skip_size = 0;
    pane->grep_total_hits = 0; pane->grep_truncated = 0;
}

void grep_cancel(Pane *pane, int idx) {
    pane->grep_gen++;
    InterlockedExchange(&g_grep_cur_gen[idx], (LONG)pane->grep_gen);
    if (pane->grep_shared) {
        GrepShared *sh = pane->grep_shared;
        while (sh->outstanding > 0) Sleep(1);   // les workers voient la generation et lachent vite
        shared_free(sh);
        pane->grep_shared = NULL;
    }
    pane->grep_running = 0;
    pane->grep_done    = 0;
    pane->grep_query[0] = 0;
    pane_results_reset(pane);
}

void grep_request(Pane *pane, int idx, const char *phrase) {
    grep_cancel(pane, idx);
    if (!phrase || !phrase[0] || !pane->search_done || pane->search_files.count <= 0) return;

    GrepShared *sh = (GrepShared *)calloc(1, sizeof(GrepShared));
    if (!sh) return;
    GrepOpts o; memset(&o, 0, sizeof(o));
    o.accents = 1; o.max_bytes = GREP_MAX_BYTES;
    grep_prepare(&sh->needle, phrase, &o);
    if (sh->needle.len <= 0) { free(sh); return; }

    sh->gen     = pane->grep_gen;
    sh->pane    = idx;
    sh->count   = pane->search_files.count;
    sh->entries = pane->search_files.entries;
    sh->reldir  = pane->search_reldir;
    snprintf(sh->root, sizeof(sh->root), "%s", pane->search_root);
    InitializeCriticalSection(&sh->lock);

    int jobs = (sh->count + GREP_CHUNK - 1) / GREP_CHUNK;
    if (jobs > GREP_JOBS) jobs = GREP_JOBS;
    if (jobs < 1) jobs = 1;
    sh->outstanding = jobs;

    pane->grep_shared  = sh;
    pane->grep_running = 1;
    pane->grep_done    = 0;
    pane->grep_t0_ms   = GetTickCount64();
    snprintf(pane->grep_query, sizeof(pane->grep_query), "%s", phrase);
    LOG("grep_request pane=%d \"%s\" sur %d entrees, %d taches", idx, phrase, sh->count, jobs);
    for (int j = 0; j < jobs; j++) pool_submit(grep_job_run, sh);
}

static void grep_merge(Pane *pane, int idx) {
    GrepShared *sh = pane->grep_shared;
    int count = sh->count;
    int total = 0, recs = 0;
    int fs = 0, fh = 0, sb = 0, ss = 0;
    for (int w = 0; w < sh->worker_count; w++) {
        GrepWorker *gw = sh->workers[w];
        total += gw->hit_count; recs += gw->rec_count;
        fs += gw->files_scanned; fh += gw->files_hit; sb += gw->skip_bin; ss += gw->skip_size;
    }
    if (!pane->grep_arena_h.base) {
        pane->grep_arena_h = arena_create((size_t)GREP_HITS_MAX * sizeof(GrepHit));
        pane->grep_arena_i = arena_create((size_t)SEARCH_MAX * 2u * sizeof(int));
    } else {
        arena_reset(&pane->grep_arena_h);
        arena_reset(&pane->grep_arena_i);
    }
    GrepHit *hits = (GrepHit *)arena_push_array(&pane->grep_arena_h, GrepHit, total > 0 ? total : 1);
    int *off = arena_push_array(&pane->grep_arena_i, int, count > 0 ? count : 1);
    int *n   = arena_push_array(&pane->grep_arena_i, int, count > 0 ? count : 1);
    memset(n, 0, sizeof(int) * (size_t)(count > 0 ? count : 1));
    int g = 0;
    for (int w = 0; w < sh->worker_count; w++) {
        GrepWorker *gw = sh->workers[w];
        if (gw->hit_count > 0) memcpy(hits + g, gw->hits, (size_t)gw->hit_count * sizeof(GrepHit));
        for (int r = 0; r < gw->rec_count; r++) {
            GrepRec *rc = &gw->recs[r];
            if (rc->entry >= 0 && rc->entry < count) { off[rc->entry] = g + rc->off; n[rc->entry] = rc->n; }
        }
        g += gw->hit_count;
    }
    pane->grep_hits = hits; pane->grep_off = off; pane->grep_n = n;
    pane->grep_total_hits = total; pane->grep_files_hit = fh; pane->grep_files_scanned = fs;
    pane->grep_skip_bin = sb; pane->grep_skip_size = ss;
    pane->grep_truncated = sh->truncated ? 1 : 0;
    pane->grep_ms = GetTickCount64() - pane->grep_t0_ms;
    LOG("grep: \"%s\" -> %d correspondances dans %d fichiers (%d lus, %d binaires, %d trop gros%s) en %llu ms",
        pane->grep_query, total, fh, fs, sb, ss, sh->truncated ? ", TRONQUE" : "",
        (unsigned long long)pane->grep_ms);
    shared_free(sh);
    pane->grep_shared  = NULL;
    pane->grep_running = 0;
    pane->grep_done    = 1;
    search_refilter(pane);
    (void)idx; (void)recs;
}

void grep_consume(void) {
    for (int i = 0; i < MAX_TABS; i++) {
        if (!g_tab_used[i]) continue;
        Pane *pn = &g_tabs[i];
        if (pn->grep_shared && pn->grep_shared->done) grep_merge(pn, i);
    }
}

void grep_tick(Pane *pane, int idx) {
    if (!pane->grep_mode || !pane->search_done) return;
    if (strcmp(pane->grep_pending, pane->grep_query) == 0) return;   // deja lancee ou faite
    if (now_ms() - pane->grep_pending_t < GREP_DEBOUNCE_MS) return;  // la phrase bouge encore
    if (!pane->grep_pending[0]) { grep_cancel(pane, idx); search_refilter(pane); return; }
    grep_request(pane, idx, pane->grep_pending);
}

int grep_entry_hits(const Pane *pane, int ei, const GrepHit **out) {
    if (out) *out = NULL;
    if (!pane->grep_n || !pane->grep_hits || ei < 0 || ei >= pane->search_files.count) return 0;
    int n = pane->grep_n[ei];
    if (n <= 0) return 0;
    if (out) *out = pane->grep_hits + pane->grep_off[ei];
    return n;
}

void grep_free_pane(Pane *pane, int idx) {
    grep_cancel(pane, idx);
    if (pane->grep_arena_h.base) arena_destroy(&pane->grep_arena_h);
    if (pane->grep_arena_i.base) arena_destroy(&pane->grep_arena_i);
}
