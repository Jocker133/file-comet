// app/grepop.c -- le popup de recherche dans le contenu : etat + orchestration. Voir grepop.h.

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "grepop.h"
#include "ui_state.h"   // g_dirty
#include "files.h"      // files_long_wpath, files_path_join, files_path_within
#include "pool.h"

int       g_grepop_open = 0;
char      g_grepop_query[GREP_NEEDLE] = "";
char      g_grepop_mask[128] = "";
EditField g_grepop_ef, g_grepop_mask_ef;
int       g_grepop_focus = 0;
int       g_grepop_case  = 0;
int       g_grepop_word  = 0;
int       g_grepop_scope = GREPOP_SCOPE_TREE;
int       g_grepop_sel   = -1;
float     g_grepop_scroll = 0.0f;
char      g_grepop_root[1024] = "";
int       g_grepop_selcount = 0;
float     g_grepop_x, g_grepop_y, g_grepop_w, g_grepop_h;
float     g_grepop_list_y, g_grepop_list_h;
float     g_grepop_rowh = 24.0f;
int       g_grepop_reveal = 0;

GrepResults g_grepop_res;
GrepNeedle  g_grepop_needle;

char g_grepop_go_dir[1024] = "";
char g_grepop_go_name[520] = "";
int  g_grepop_go_line = 0;

// --- Points de depart, copies a l'ouverture ---------------------------------------------------
static char **s_folders; static int s_nfolders;
static char **s_sel;     static int s_nsel;

static void strs_free(char ***arr, int *n) {
    for (int i = 0; i < *n; i++) free((*arr)[i]);
    free(*arr); *arr = NULL; *n = 0;
}
static void strs_copy(char ***arr, int *n, const char *const *src, int count) {
    strs_free(arr, n);
    if (count <= 0) return;
    *arr = (char **)calloc((size_t)count, sizeof(char *));
    if (!*arr) return;
    for (int i = 0; i < count; i++) (*arr)[i] = _strdup(src[i]);
    *n = count;
}

// --- Construction de l'ensemble, sur un thread du pool ------------------------------------------
// La portee change rarement, la phrase change a chaque touche : l'ensemble se construit a part,
// une fois, et les passes le relisent. Une construction en vol s'abandonne comme une passe.
typedef struct SetBuild {
    GrepSet        set;
    char         **seeds; int n;
    int            recursive;
    volatile LONG  cancel, done;
} SetBuild;

static SetBuild *s_build;        // en cours (NULL sinon)
static GrepSet   s_set;          // l'ensemble adopte (vide tant que rien n'est fini)
static int       s_set_ready;
static int       s_need_set = 1; // la portee a change : reconstruire

static int build_aborted(void *ctx) {
    SetBuild *b = (SetBuild *)ctx;
    return b->cancel || pool_aborting();
}

static void CALLBACK build_run(PTP_CALLBACK_INSTANCE inst, void *ctx, PTP_WORK work) {
    (void)inst;
    SetBuild *b = (SetBuild *)ctx;
    for (int i = 0; i < b->n && !build_aborted(b); i++) {
        const char *p = b->seeds[i];
        wchar_t w[1024];
        if (!files_long_wpath(p, w, 1024)) continue;
        WIN32_FILE_ATTRIBUTE_DATA fad;
        if (!GetFileAttributesExW(w, GetFileExInfoStandard, &fad)) continue;   // membre disparu
        if (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            grepset_walk(&b->set, p, b->recursive, build_aborted, b);
        } else {
            char dir[1024]; snprintf(dir, sizeof(dir), "%s", p);
            char *bs = strrchr(dir, '\\');
            const char *name = bs ? bs + 1 : dir;
            if (bs) { if (bs == dir + 2 && dir[1] == ':') bs[1] = 0; else *bs = 0; }   // "C:\" garde sa barre
            grepset_add(&b->set, dir, name,
                        ((unsigned long long)fad.nFileSizeHigh << 32) | fad.nFileSizeLow);
        }
    }
    InterlockedExchange(&b->done, 1);
    PostMessageA(g_hwnd, WM_APP, 0, 0);
    CloseThreadpoolWork(work);
}

static void build_cancel(void) {
    if (!s_build) return;
    InterlockedExchange(&s_build->cancel, 1);
    while (!s_build->done) Sleep(1);
    grepset_free(&s_build->set);
    strs_free(&s_build->seeds, &s_build->n);
    free(s_build);
    s_build = NULL;
}

static void build_start(void) {
    build_cancel();
    SetBuild *b = (SetBuild *)calloc(1, sizeof(SetBuild));
    if (!b) return;
    grepset_init(&b->set);
    if (g_grepop_scope == GREPOP_SCOPE_SEL) {
        strs_copy(&b->seeds, &b->n, (const char *const *)s_sel, s_nsel);
        b->recursive = 1;
    } else {
        strs_copy(&b->seeds, &b->n, (const char *const *)s_folders, s_nfolders);
        b->recursive = (g_grepop_scope == GREPOP_SCOPE_TREE);
    }
    s_build = b;
    LOG("grepop: ensemble en construction (portee %d, %d departs, recursif=%d)", g_grepop_scope, b->n, b->recursive);
    pool_submit(build_run, b);
}

// --- La passe ---------------------------------------------------------------------------------
static GrepRun *s_run;
static Arena    s_res_arena;
static char     s_run_query[GREP_NEEDLE];   // ce que la passe en vol (ou finie) cherche
static char     s_run_mask[128];
static int      s_run_case, s_run_word;
static char     s_seen_query[GREP_NEEDLE];  // derniere frappe vue, pour l'anti-rebond
static char     s_seen_mask[128];
static double   s_seen_t;

static void results_clear(void) {
    memset(&g_grepop_res, 0, sizeof(g_grepop_res));
    g_grepop_sel = -1; g_grepop_scroll = 0.0f;
}

static void run_cancel(void) {
    if (s_run) { grep_run_cancel(s_run); s_run = NULL; }
}

static void run_start(void) {
    run_cancel();
    snprintf(s_run_query, sizeof(s_run_query), "%s", g_grepop_query);
    snprintf(s_run_mask,  sizeof(s_run_mask),  "%s", g_grepop_mask);
    s_run_case = g_grepop_case; s_run_word = g_grepop_word;
    if (!g_grepop_query[0] || !s_set_ready) { results_clear(); return; }
    GrepOpts o; memset(&o, 0, sizeof(o));
    o.match_case = g_grepop_case; o.whole_word = g_grepop_word;
    o.accents = 1; o.max_bytes = GREP_MAX_BYTES;
    grep_prepare(&g_grepop_needle, g_grepop_query, &o);
    if (g_grepop_needle.len <= 0) { results_clear(); return; }
    s_run = grep_run_start(&s_set, &g_grepop_needle, g_grepop_mask);
}

// --- Apercu -----------------------------------------------------------------------------------
static char   s_pv_path[1200];
static char  *s_pv_text;
static size_t s_pv_len;
static int   *s_pv_lines, s_pv_nlines;
static int    s_pv_ok;

static void preview_drop(void) {
    free(s_pv_text); s_pv_text = NULL; s_pv_len = 0;
    free(s_pv_lines); s_pv_lines = NULL; s_pv_nlines = 0;
    s_pv_path[0] = 0; s_pv_ok = 0;
}

int grepop_preview_load(int i) {
    if (i < 0 || i >= g_grepop_res.n) { preview_drop(); return 0; }
    char path[1200];
    grepop_hit_path(i, path, sizeof(path));
    if (strcmp(path, s_pv_path) == 0) return s_pv_ok;
    preview_drop();
    snprintf(s_pv_path, sizeof(s_pv_path), "%s", path);
    int err = 0;
    s_pv_text = grep_load_text(path, GREP_MAX_BYTES, &s_pv_len, &err);
    if (!s_pv_text) return 0;
    int cap = 256, n = 0;
    s_pv_lines = (int *)malloc(sizeof(int) * (size_t)cap);
    if (!s_pv_lines) { preview_drop(); return 0; }
    s_pv_lines[n++] = 0;
    for (size_t k = 0; k < s_pv_len; k++) {
        if (s_pv_text[k] != '\n') continue;
        if (n == cap) {
            cap *= 2;
            int *nl = (int *)realloc(s_pv_lines, sizeof(int) * (size_t)cap);
            if (!nl) break;
            s_pv_lines = nl;
        }
        s_pv_lines[n++] = (int)k + 1;
    }
    s_pv_nlines = n;
    s_pv_ok = 1;
    return 1;
}

int grepop_preview_nlines(void) { return s_pv_ok ? s_pv_nlines : 0; }

int grepop_preview_line(int line, char *out, int cap) {
    out[0] = 0;
    if (!s_pv_ok || line < 1 || line > s_pv_nlines || cap < 2) return 0;
    int a = s_pv_lines[line - 1];
    int b = (line < s_pv_nlines) ? s_pv_lines[line] - 1 : (int)s_pv_len;
    int w = 0;
    for (int k = a; k < b && w < cap - 1; k++) {
        char c = s_pv_text[k];
        if (c == '\r') continue;
        if (c == '\t') { for (int t = 0; t < 4 && w < cap - 1; t++) out[w++] = ' '; continue; }
        out[w++] = c;
    }
    out[w] = 0;
    return w;
}

// --- API --------------------------------------------------------------------------------------
void grepop_open(const char *root, const char *const *folders, int nfolders,
                 const char *const *sel, int nsel) {
    snprintf(g_grepop_root, sizeof(g_grepop_root), "%s", root ? root : "");
    strs_copy(&s_folders, &s_nfolders, folders, nfolders);
    strs_copy(&s_sel, &s_nsel, sel, nsel);
    g_grepop_selcount = nsel;
    // Une selection sous la main est ce qu'on veut fouiller ; sinon, le sous-arbre.
    if (g_grepop_scope == GREPOP_SCOPE_SEL && nsel == 0) g_grepop_scope = GREPOP_SCOPE_TREE;
    g_grepop_open  = 1;
    g_grepop_focus = 0;
    ef_select_all(&g_grepop_ef, g_grepop_query);
    ef_clamp(&g_grepop_mask_ef, g_grepop_mask);
    s_need_set = 1;
    s_run_query[0] = 0;   // meme phrase qu'avant : elle se relance sur le nouvel ensemble
    results_clear();
    g_grepop_go_line = 0;
}

void grepop_close(void) {
    if (!g_grepop_open) return;
    g_grepop_open = 0;
    run_cancel();
    build_cancel();
    if (s_set.strs.base) grepset_free(&s_set);
    s_set_ready = 0;
    results_clear();
    preview_drop();
    strs_free(&s_folders, &s_nfolders);
    strs_free(&s_sel, &s_nsel);
}

void grepop_set_scope(int scope) {
    if (scope == GREPOP_SCOPE_SEL && g_grepop_selcount == 0) return;
    if (scope == g_grepop_scope) return;
    g_grepop_scope = scope;
    s_need_set = 1;
}

void grepop_toggle_case(void) { g_grepop_case = !g_grepop_case; }
void grepop_toggle_word(void) { g_grepop_word = !g_grepop_word; }

void grepop_tick(void) {
    if (!g_grepop_open) return;
    if (!s_res_arena.base)
        s_res_arena = arena_create((size_t)GREP_HITS_MAX * (sizeof(GrepHit) + sizeof(int)) + 4096);

    if (s_need_set) {
        s_need_set = 0;
        run_cancel();
        results_clear();
        s_run_query[0] = 0;
        build_start();
    }
    if (s_build && s_build->done) {
        // Adoption : l'ensemble fini remplace l'ancien. La passe en vol lisait l'ancien et a deja
        // ete annulee au changement de portee.
        if (s_set.strs.base) grepset_free(&s_set);
        s_set = s_build->set;
        memset(&s_build->set, 0, sizeof(s_build->set));
        s_set.f = (GrepSetFile *)s_set.files.base;
        strs_free(&s_build->seeds, &s_build->n);
        free(s_build); s_build = NULL;
        s_set_ready = 1;
        s_run_query[0] = 0;   // force la passe sur le nouvel ensemble
        LOG("grepop: ensemble pret, %d fichiers dans %d dossiers%s", s_set.n, s_set.dirs,
            s_set.truncated ? " (TRONQUE)" : "");
        g_dirty = 1;
    }
    if (s_run && grep_run_done(s_run)) {
        grep_run_collect(s_run, &g_grepop_res, &s_res_arena);
        s_run = NULL;
        g_grepop_sel = g_grepop_res.n > 0 ? 0 : -1;
        g_grepop_scroll = 0.0f;
        g_dirty = 1;
    }

    // Anti-rebond : la frappe se pose, puis la passe part. Les options (casse, mot) partent tout
    // de suite : un clic n'est pas une frappe qui continue.
    double now = now_ms();
    if (strcmp(s_seen_query, g_grepop_query) != 0 || strcmp(s_seen_mask, g_grepop_mask) != 0) {
        snprintf(s_seen_query, sizeof(s_seen_query), "%s", g_grepop_query);
        snprintf(s_seen_mask,  sizeof(s_seen_mask),  "%s", g_grepop_mask);
        s_seen_t = now;
    }
    int changed = strcmp(s_run_query, g_grepop_query) != 0 || strcmp(s_run_mask, g_grepop_mask) != 0 ||
                  s_run_case != g_grepop_case || s_run_word != g_grepop_word;
    if (changed) {
        int settled = (now - s_seen_t >= GREPOP_DEBOUNCE_MS) ||
                      s_run_case != g_grepop_case || s_run_word != g_grepop_word;
        if (!g_grepop_query[0]) { run_start(); }              // vide : on efface sans attendre
        else if (settled && s_set_ready && !s_build) run_start();
        g_dirty = 1;   // on attend encore (pose, ou ensemble) : revenir voir
    }
    if (s_run || s_build) g_dirty = 1;
}

int grepop_status(int *done, int *total) {
    if (done) *done = 0;
    if (total) *total = 0;
    if (s_build) return 1;
    if (s_run) {
        if (done)  *done  = grep_run_progress(s_run);
        if (total) *total = s_set.n;
        return 2;
    }
    return 0;
}

int grepop_busy(void) { return g_grepop_open && (s_run != NULL || s_build != NULL); }
int grepop_set_count(void) { return s_set_ready ? s_set.n : -1; }

const char *grepop_hit_dir(int i) {
    if (i < 0 || i >= g_grepop_res.n) return "";
    return grepset_dir(&s_set, g_grepop_res.hit_file[i]);
}
const char *grepop_hit_name(int i) {
    if (i < 0 || i >= g_grepop_res.n) return "";
    return grepset_name(&s_set, g_grepop_res.hit_file[i]);
}
void grepop_hit_path(int i, char *out, int cap) {
    out[0] = 0;
    if (i < 0 || i >= g_grepop_res.n) return;
    files_path_join(out, cap, grepop_hit_dir(i), grepop_hit_name(i));
}
void grepop_hit_reldir(int i, char *out, int cap) {
    const char *d = grepop_hit_dir(i);
    size_t rl = strlen(g_grepop_root);
    if (rl && files_path_within(d, g_grepop_root)) {
        const char *r = d + rl;
        while (*r == '\\') r++;
        snprintf(out, (size_t)cap, "%s", r);   // "" = la racine elle-meme
    } else snprintf(out, (size_t)cap, "%s", d);
}

void grepop_activate(int i) {
    if (i < 0 || i >= g_grepop_res.n) return;
    snprintf(g_grepop_go_dir,  sizeof(g_grepop_go_dir),  "%s", grepop_hit_dir(i));
    snprintf(g_grepop_go_name, sizeof(g_grepop_go_name), "%s", grepop_hit_name(i));
    g_grepop_go_line = g_grepop_res.hits[i].line;
    grepop_close();
}
