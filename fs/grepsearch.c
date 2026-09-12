// fs/grepsearch.c -- la passe (contenu) sur un ensemble de fichiers. Voir grepsearch.h.

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "grepsearch.h"
#include "files.h"     // files_path_join
#include "pool.h"      // pool_submit, pool_aborting
#include "app.h"       // g_hwnd, LOG
#include "search_match.h"   // smatch_fold_map (la phrase repliee pour l'index)

#define GREP_CHUNK  64    // fichiers pris d'un coup par un worker : assez pour amortir
                          // l'atomique, assez peu pour que les gros fichiers se repartissent
#define GREP_JOBS   16    // taches soumises au pool ; chacune boucle sur les tranches

typedef struct GrepRec { int file; int off; int n; } GrepRec;   // un fichier qui a des hits

// Ce qu'un worker PUBLIE : ses enregistrements, ecrits avant que `pub_recs` avance. Le thread UI
// lit le compte, puis les enregistrements en dessous -- jamais l'inverse. Les arenes ne bougent
// pas (reservees d'un coup), donc ce qui est publie reste la ou il est.
typedef struct GrepWorker {
    LONG     run_id;       // la passe a laquelle il appartient (cf. acquire_worker)
    Arena    hits_arena;   // GrepHit[] contigus
    GrepHit *hits;
    int      hit_count;
    Arena    rec_arena;    // GrepRec[] contigus
    GrepRec *recs;
    int      rec_count;
    volatile LONG pub_recs;      // enregistrements publies (lisibles par le thread UI)
    int      taken_recs;         // ...deja ramasses par le thread UI
    volatile LONG files_scanned, files_hit, skip_bin, skip_size, skip_mask, skip_index, indexed;
    unsigned long long bytes;          // octets des fichiers effectivement lus
    unsigned long long last_log_ms;    // trace de progression (par worker)
} GrepWorker;

struct GrepRun {
    LONG             id;            // unique, jamais reutilise
    const GrepSet   *set;
    GrepNeedle       needle;
    char             mask[128];
    SigIndex *volatile *idx;        // l'index de la portee, s'il est la (cf. grepsearch.h)
    SigQuery         sq;            // les trigrammes de la phrase repliee
    GrepNewRec      *newrecs;       // signatures produites, sous `lock`
    volatile LONG    newrec_text_bytes;   // octets des enregistrements TEXTE en attente : bornes
                                          // au budget, sinon la premiere passe sur un disque en
                                          // fabriquait un giga-octet que l'adoption jetait
    volatile LONG    cancel;
    volatile LONG    next;          // prochain fichier a distribuer
    volatile LONG    outstanding;   // taches en vol ; 0 => fin
    volatile LONG    done;
    volatile LONG    total_hits;    // pour le plafond global
    volatile LONG    truncated;
    unsigned long long t0;
    CRITICAL_SECTION lock;
    GrepWorker      *workers[64];
    volatile LONG    worker_count;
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
    w->hits = (GrepHit *)w->hits_arena.base;
    w->recs = (GrepRec *)w->rec_arena.base;
    EnterCriticalSection(&r->lock);
    if (r->worker_count < 64) { r->workers[r->worker_count] = w; MemoryBarrier(); r->worker_count++; }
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
    for (LONG i = 0; i < r->worker_count; i++) worker_free(r->workers[i]);
    for (GrepNewRec *n = r->newrecs; n; ) { GrepNewRec *nx = n->next; free(n->data); free(n); n = nx; }
    DeleteCriticalSection(&r->lock);
    free(r);
}

// Une signature produite par un worker : mise de cote pour l'index, sous le verrou.
static void rec_push(GrepRun *r, GrepWorker *w, const char *path, unsigned long long mtime,
                     unsigned long long size, int kind, const unsigned char *bloom, unsigned bits) {
    size_t len = 0;
    unsigned char *data = sigrec_make(path, mtime, size, kind, bloom, bits, &len);
    if (!data) return;
    GrepNewRec *n = (GrepNewRec *)calloc(1, sizeof(GrepNewRec));
    if (!n) { free(data); return; }
    n->data = data; n->len = len;
    EnterCriticalSection(&r->lock);
    n->next = r->newrecs; r->newrecs = n;
    LeaveCriticalSection(&r->lock);
    w->indexed++;
}

// Prend une tranche de ce qui est DISPONIBLE : l'ensemble grandit peut-etre encore. Rien a
// prendre et rien a venir -> 0. Rien a prendre mais le producteur travaille -> on patiente.
static int claim_chunk(GrepRun *r, LONG *start, LONG *end) {
    for (;;) {
        if (run_aborted(r)) return 0;
        LONG cur = r->next;
        LONG avail = r->set->n;
        if (cur >= avail) {
            if (r->set->complete && cur >= r->set->n) return 0;   // relu APRES complete : le dernier compte
            Sleep(5);
            continue;
        }
        LONG e = cur + GREP_CHUNK; if (e > avail) e = avail;
        if (InterlockedCompareExchange(&r->next, e, cur) == cur) { *start = cur; *end = e; return 1; }
    }
}

static void CALLBACK grep_job_run(PTP_CALLBACK_INSTANCE inst, void *ctx, PTP_WORK work) {
    (void)inst;
    GrepRun *r = (GrepRun *)ctx;
    const GrepSet *set = r->set;
    // ARRIERE-PLAN : une passe sur un disque entier le lit a pleine vitesse, et tout ce que
    // l'utilisateur fait d'autre attendait derriere elle -- le disque a 100 %, le navigateur qui
    // se fige. En mode arriere-plan, les lectures, le processeur et la memoire de ce thread sont
    // servis apres ceux des applications au premier plan : machine libre, meme vitesse ; machine
    // occupee, c'est la recherche qui ralentit, pas l'utilisateur. C'est le mecanisme de
    // l'indexeur de Windows. Le thread appartient au pool : on rend son mode normal en sortant.
    int bg = SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);
    GrepWorker *w = run_aborted(r) ? NULL : acquire_worker(r);
    if (w) {
        GrepHit local[GREP_PER_FILE];
        LONG start, end;
        while (claim_chunk(r, &start, &end)) {
            for (LONG i = start; i < end; i++) {
                if (run_aborted(r)) break;
                const char *name = grepset_name(set, (int)i);
                if (r->mask[0] && !grepset_mask_match(name, r->mask)) { w->skip_mask++; continue; }
                if (r->needle.o.max_bytes && set->f[i].size > r->needle.o.max_bytes) { w->skip_size++; continue; }
                char path[1200];
                files_path_join(path, sizeof(path), grepset_dir(set, (int)i), name);
                unsigned long long t_file = GetTickCount64();
                if (t_file - w->last_log_ms >= 2000) {
                    w->last_log_ms = t_file;
                    LOG("grep: worker %lu : %ld lus (%llu Mo), %ld binaires, %ld trop gros, %ld hors masque, %ld par l'index, %ld signes, %d hits ; distribue %ld / %d%s, t=%llu ms",
                        GetCurrentThreadId(), (long)w->files_scanned, w->bytes >> 20, (long)w->skip_bin,
                        (long)w->skip_size, (long)w->skip_mask, (long)w->skip_index, (long)w->indexed, w->hit_count,
                        (long)r->next, set->n, set->complete ? "" : " (en construction)", GetTickCount64() - r->t0);
                }
                // L'INDEX d'abord : un fichier qu'il connait, a cette date et cette taille, se
                // juge sans etre ouvert -- binaire connu, ou signature qui exclut la phrase.
                SigIndex *idx = r->idx ? *r->idx : NULL;
                SigRec rec; memset(&rec, 0, sizeof(rec));
                int known = idx && sigindex_lookup(idx, path, set->f[i].mtime, set->f[i].size, &rec);
                if (known && rec.kind == SIG_NOTEXT) { w->skip_bin++; w->skip_index++; continue; }
                if (known && r->sq.n > 0 && !sig_may_contain(rec.bloom, rec.bits, &r->sq)) { w->skip_index++; continue; }

                size_t tn = 0; int err = 0;
                char *text = grep_load_text(path, r->needle.o.max_bytes, &tn, &err);
                w->files_scanned++;
                int learn = idx && !known && !sigindex_full(idx);   // l'index plein n'apprend plus : on ne signe plus
                if (!text) {
                    if (err == GREP_SKIP_BINARY) { w->skip_bin++; if (learn) rec_push(r, w, path, set->f[i].mtime, set->f[i].size, SIG_NOTEXT, NULL, 0); }
                    else if (err == GREP_SKIP_SIZE) w->skip_size++;
                    continue;
                }
                w->bytes += set->f[i].size;
                GrepStats st;
                int k = grep_buffer(text, tn, &r->needle, local, GREP_PER_FILE, &st);
                if (learn && (size_t)r->newrec_text_bytes < sigindex_budget()) {
                    unsigned char *bl = NULL; unsigned bits = 0, distinct = 0;
                    if (sig_build(text, tn, &bl, &bits, &distinct)) {
                        // Un filtre sature n'ecarte rien : on ne l'enregistre pas, le fichier
                        // sera lu comme sans index. Les autres comptent dans la borne de la passe.
                        if (!sig_saturated(bits, distinct)) {
                            InterlockedExchangeAdd(&r->newrec_text_bytes, (LONG)(bits / 8 + 128));
                            rec_push(r, w, path, set->f[i].mtime, set->f[i].size, SIG_TEXT, bl, bits);
                        }
                        free(bl);
                    }
                }
                free(text);
                unsigned long long dt = GetTickCount64() - t_file;
                // Un fichier LENT est nomme : c'est lui qu'on cherche quand "ca ne finit pas".
                if (dt >= 500)
                    LOG("grep: fichier lent %llu ms (%llu Ko, code %d) %s", dt, set->f[i].size >> 10, k, path);
                if (k <= 0) continue;
                // Plafond GLOBAL : on s'arrete net et on le dit, plutot que de rendre un
                // resultat "complet" qui ne l'est pas.
                if (InterlockedExchangeAdd(&r->total_hits, k) + k > GREP_HITS_MAX) {
                    InterlockedExchange(&r->truncated, 1);
                    break;
                }
                GrepHit *dst = arena_push_array(&w->hits_arena, GrepHit, k);
                memcpy(dst, local, (size_t)k * sizeof(GrepHit));
                GrepRec *rc = arena_push_struct(&w->rec_arena, GrepRec);
                rc->file = (int)i; rc->off = w->hit_count; rc->n = k;
                w->hit_count += k; w->rec_count++;
                w->files_hit++;
                MemoryBarrier();                                  // les donnees, puis le compte
                InterlockedExchange(&w->pub_recs, w->rec_count);  // publie : le thread UI peut lire
            }
        }
    }
    if (bg) SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_END);
    if (InterlockedDecrement(&r->outstanding) == 0) {
        InterlockedExchange(&r->done, 1);
        PostMessageA(g_hwnd, WM_APP, 0, 0);
    }
    CloseThreadpoolWork(work);
}

GrepRun *grep_run_start(const GrepSet *set, const GrepNeedle *needle, const char *mask,
                        SigIndex *volatile *idx) {
    if (!set || !needle || needle->len <= 0) return NULL;
    GrepRun *r = (GrepRun *)calloc(1, sizeof(GrepRun));
    if (!r) return NULL;
    r->id     = InterlockedIncrement(&s_run_seq);
    r->set    = set;
    r->needle = *needle;
    r->idx    = idx;
    if (mask) snprintf(r->mask, sizeof(r->mask), "%s", mask);
    // La phrase sous la forme que le grep cherche : repliee (casse, accents) quand la casse est
    // ignoree ; sinon repliee quand meme -- une correspondance exacte en est une repliee, donc
    // le filtre reste un sur-ensemble.
    if (!needle->o.match_case) sig_query(&r->sq, needle->folded.folded);
    else {
        char fb[2048]; int s0[2048], s1[2048];
        int fn = smatch_fold_map(needle->raw, needle->len, fb, 2048, s0, s1);
        if (fn > 0) sig_query(&r->sq, fb);
    }
    r->t0 = GetTickCount64();
    InitializeCriticalSection(&r->lock);

    // Autant de taches que de tranches connues, bornees ; un ensemble encore vide (le parcours
    // vient de partir) prend le plein effectif, il aura de quoi faire.
    int jobs = set->complete ? (set->n + GREP_CHUNK - 1) / GREP_CHUNK : GREP_JOBS;
    if (jobs > GREP_JOBS) jobs = GREP_JOBS;
    if (jobs < 1) jobs = 1;
    r->outstanding = jobs;
    LOG("grep_run \"%s\" sur %d fichiers%s, %d taches", needle->raw, set->n,
        set->complete ? "" : " (ensemble en construction)", jobs);
    for (int j = 0; j < jobs; j++) pool_submit(grep_job_run, r);
    return r;
}

GrepNewRec *grep_run_take_records(GrepRun *r) {
    if (!r) return NULL;
    EnterCriticalSection(&r->lock);
    GrepNewRec *list = r->newrecs; r->newrecs = NULL;
    LeaveCriticalSection(&r->lock);
    return list;
}

int grep_run_done(const GrepRun *r)     { return r ? (r->done != 0) : 1; }
int grep_run_progress(const GrepRun *r) {
    if (!r) return 0;
    LONG n = r->next;
    return n > (LONG)r->set->n ? r->set->n : (int)n;
}

void grep_run_snapshot(GrepRun *r, GrepResults *out, Arena *hits_arena, Arena *idx_arena) {
    if (!r) return;
    if (!out->hits)     out->hits     = (GrepHit *)(hits_arena->base + hits_arena->pos);
    if (!out->hit_file) out->hit_file = (int *)(idx_arena->base + idx_arena->pos);
    int fs = 0, fh = 0, sb = 0, ss = 0, sm = 0, si = 0, ni = 0;
    LONG wc = r->worker_count;   // les workers deja inscrits ; un nouveau sera vu au prochain appel
    for (LONG w = 0; w < wc; w++) {
        GrepWorker *gw = r->workers[w];
        LONG pub = gw->pub_recs;
        for (int k = gw->taken_recs; k < pub; k++) {
            const GrepRec *rc = &gw->recs[k];
            GrepHit *dst = arena_push_array(hits_arena, GrepHit, rc->n);
            memcpy(dst, gw->hits + rc->off, (size_t)rc->n * sizeof(GrepHit));
            int *hf = arena_push_array(idx_arena, int, rc->n);
            for (int j = 0; j < rc->n; j++) hf[j] = rc->file;
            out->n += rc->n;
        }
        gw->taken_recs = (int)pub;
        fs += gw->files_scanned; fh += gw->files_hit; sb += gw->skip_bin; ss += gw->skip_size; sm += gw->skip_mask;
        si += gw->skip_index; ni += gw->indexed;
    }
    out->files_scanned = fs; out->files_hit = fh;
    out->skip_bin = sb; out->skip_size = ss; out->skip_mask = sm;
    out->skip_index = si; out->indexed = ni;
    out->truncated = r->truncated ? 1 : 0;
    out->ms = GetTickCount64() - r->t0;
}

void grep_run_cancel(GrepRun *r) {
    if (!r) return;
    InterlockedExchange(&r->cancel, 1);
    while (r->outstanding > 0) Sleep(1);   // les workers voient le drapeau et lachent vite
    unsigned long long bytes = 0; int fs = 0, fh = 0, sb = 0, ss = 0, sm = 0, si = 0, ni = 0, hits = 0;
    for (LONG w = 0; w < r->worker_count; w++) {
        GrepWorker *gw = r->workers[w];
        bytes += gw->bytes; fs += gw->files_scanned; fh += gw->files_hit;
        sb += gw->skip_bin; ss += gw->skip_size; sm += gw->skip_mask; si += gw->skip_index; ni += gw->indexed;
        hits += gw->hit_count;
    }
    LOG("grep: \"%s\" -> %d correspondances dans %d fichiers (%d lus = %llu Mo, %d binaires, %d trop gros, %d hors masque, %d ecartes par l'index, %d signes%s) en %llu ms, %ld workers%s",
        r->needle.raw, hits, fh, fs, bytes >> 20, sb, ss, sm, si, ni, r->truncated ? ", TRONQUE" : "",
        GetTickCount64() - r->t0, (long)r->worker_count, r->done ? "" : " (ANNULEE)");
    run_free(r);
}
