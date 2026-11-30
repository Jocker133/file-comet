// app/grepop.c -- le popup de recherche dans le contenu : etat + orchestration. Voir grepop.h.

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "arena.h"     // xstrdup
#include "grepop.h"
#include "i18n.h"       // libelles des filtres
#include "ui_state.h"   // g_dirty
#include "files.h"      // files_long_wpath, files_path_join, files_path_within
#include "settings.h"   // settings_dir : ou vivent les index
#include "pool.h"

int       g_grepop_open = 0;
char      g_grepop_query[GREP_NEEDLE] = "";
char      g_grepop_mask[128] = "";
EditField g_grepop_ef, g_grepop_mask_ef;
int       g_grepop_focus = 0;
int       g_grepop_pf_open = 0;
char      g_grepop_pf_q[GREP_NEEDLE] = "";
EditField g_grepop_pf_ef;

// L'apercu (focus 2) n'a pas de champ : la frappe y repart dans la phrase (cf. main.c).
char      g_grepop_root_buf[1024] = "";
EditField g_grepop_root_ef;
int       g_grepop_root_bad = 0;

EditField *grepop_focus_ef(void) {
    if (g_grepop_focus == 1) return &g_grepop_mask_ef;
    if (g_grepop_focus == 3) return &g_grepop_pf_ef;
    if (g_grepop_focus == 4) return &g_grepop_root_ef;
    return &g_grepop_ef;
}
char *grepop_focus_buf(int *cap) {
    if (g_grepop_focus == 1) { *cap = (int)sizeof(g_grepop_mask); return g_grepop_mask; }
    if (g_grepop_focus == 3) { *cap = (int)sizeof(g_grepop_pf_q); return g_grepop_pf_q; }
    if (g_grepop_focus == 4) { *cap = (int)sizeof(g_grepop_root_buf); return g_grepop_root_buf; }
    *cap = (int)sizeof(g_grepop_query); return g_grepop_query;
}

// --- Filtres ----------------------------------------------------------------------------------
// DOSSIERS, coches pour les quatre premiers : le depot git et node_modules qu'aucune recherche ne
// vise, la corbeille et le dossier de restauration de Windows -- ce qu'on a jete n'est presque
// jamais ce qu'on cherche, et il ressortait en tete des resultats.
// TYPES, tous coches : lire une image ou une archive ne rend rien, mais c'est a l'utilisateur de
// dire s'il veut aussi laisser les PDF et les documents, ou l'on trouve du texte.
// Le bit d'un choix est son rang ici : une table ne se reordonne pas, elle s'allonge (le masque
// coche est persiste).
static const GrepChoice s_dirs[] = {
    { 0, ".git",                       1 },
    { 0, "node_modules",               1 },
    { 0, "$Recycle.Bin",               1 },
    { 0, "System Volume Information",  1 },
    { 0, "__pycache__",                0 },
    { 0, ".vs, .idea, .vscode",        0 },
    { 0, "target, build, dist, out",   0 },
    { 0, "bin, obj",                   0 },
};
static const GrepChoice s_types[] = {
    { STR_GREP_TYPE_OTHER,    NULL, 1 },
    { STR_GREP_EXCL_IMAGES,   "*.png, *.jpg, *.jpeg, *.gif, *.bmp, *.webp, *.avif, *.svg, *.ico, *.tif, *.tiff, *.heic, *.psd", 1 },
    { STR_GREP_EXCL_PDF,      "*.pdf", 1 },
    { STR_GREP_EXCL_OFFICE,   "*.docx, *.xlsx, *.pptx, *.doc, *.xls, *.ppt, *.odt, *.ods, *.odp", 1 },
    { STR_GREP_EXCL_ARCHIVES, "*.zip, *.7z, *.rar, *.tar, *.gz, *.bz2, *.xz, *.zst, *.cab, *.iso", 1 },
    { STR_GREP_EXCL_MEDIA,    "*.mp3, *.flac, *.wav, *.ogg, *.m4a, *.aac, *.wma, *.mp4, *.mkv, *.avi, *.mov, *.webm, *.wmv", 1 },
    { STR_GREP_EXCL_BIN,      "*.exe, *.dll, *.sys, *.msi, *.obj, *.lib, *.pdb, *.o, *.a, *.so, *.class, *.pyc", 1 },
    { STR_GREP_EXCL_FONTS,    "*.ttf, *.otf, *.woff, *.woff2", 1 },
};
#define NDIRS  ((int)(sizeof(s_dirs) / sizeof(s_dirs[0])))
#define NTYPES ((int)(sizeof(s_types) / sizeof(s_types[0])))
const GrepChoice *const g_grepop_pick_tab[2] = { s_dirs, s_types };
const int g_grepop_pick_n[2] = { NDIRS, NTYPES };
unsigned  g_grepop_pick[2] = { 0x0Fu, 0xFFu };   // = grepop_pick_default() (verifie au chargement)
int       g_grepop_pick_open = -1;
float g_grepop_pick_bx[2], g_grepop_pick_by[2], g_grepop_pick_bw[2], g_grepop_pick_bh[2];
float g_grepop_pick_lx, g_grepop_pick_ly, g_grepop_pick_lw, g_grepop_pick_lh;

unsigned grepop_pick_default(int fam) {
    unsigned m = 0;
    for (int i = 0; i < g_grepop_pick_n[fam]; i++) if (g_grepop_pick_tab[fam][i].on_default) m |= 1u << i;
    return m;
}
// L'ancien masque rangeait les dossiers puis les types ECARTES, dans l'ordre de s_types sans sa
// premiere ligne (qui n'existait pas : tout le reste etait lu).
unsigned grepop_types_from_v1(unsigned excl) {
    unsigned m = grepop_pick_default(GREPOP_TYPES);
    for (int i = 1; i < NTYPES; i++) if (excl & (1u << (NDIRS + i - 1))) m &= ~(1u << i);
    return m;
}
const char *grepop_pick_label(int fam, int i) {
    if (i < 0 || i >= g_grepop_pick_n[fam]) return "";
    const GrepChoice *c = &g_grepop_pick_tab[fam][i];
    return c->label_id ? tr(c->label_id) : c->pattern;
}
void grepop_pick_toggle(int fam, int i) {
    if (i < 0 || i >= g_grepop_pick_n[fam]) return;
    g_grepop_pick[fam] ^= 1u << i;
}
// Concatene les motifs d'une famille dont la case vaut `on`. Chaque motif est SUIVI d'une
// virgule : un motif seul qui contient des espaces ("System Volume Information") resterait sinon
// sans virgule, et le masque se couperait sur ses espaces.
static int pick_join(char *out, int cap, int fam, int on) {
    int len = 0;
    out[0] = 0;
    for (int i = 0; i < g_grepop_pick_n[fam]; i++) {
        const GrepChoice *c = &g_grepop_pick_tab[fam][i];
        if (!c->pattern || (int)((g_grepop_pick[fam] >> i) & 1u) != on) continue;
        len += snprintf(out + len, (size_t)(cap - len), "%s%s,", len ? " " : "", c->pattern);
        if (len >= cap) { len = cap - 1; break; }
    }
    return len;
}
int grepop_skip_dirs(char *out, int cap)  { return pick_join(out, cap, GREPOP_DIRS, 1); }
int grepop_skip_files(char *out, int cap) { return pick_join(out, cap, GREPOP_TYPES, 0); }
int grepop_keep_files(char *out, int cap) {
    if (g_grepop_pick[GREPOP_TYPES] & 1u) { out[0] = 0; return -1; }   // le reste est lu : rien a restreindre
    return pick_join(out, cap, GREPOP_TYPES, 1);
}
static int pick_list(char *out, int cap, int fam, int on) {
    int len = 0;
    out[0] = 0;
    for (int i = 0; i < g_grepop_pick_n[fam]; i++) {
        if ((int)((g_grepop_pick[fam] >> i) & 1u) != on) continue;
        len += snprintf(out + len, (size_t)(cap - len), "%s%s", len ? ", " : "", grepop_pick_label(fam, i));
        if (len >= cap) { len = cap - 1; break; }
    }
    return len;
}
int grepop_pick_summary(int fam, char *out, int cap) {
    if (fam == GREPOP_DIRS) return pick_list(out, cap, fam, 1);
    unsigned all = (1u << NTYPES) - 1u, m = g_grepop_pick[fam] & all;
    if (m == all) return snprintf(out, (size_t)cap, "%s", tr(STR_GREP_TYPES_ALL));
    // Le reste lu et quelques types ecartes : dire ce qui manque est plus court que tout lister.
    if (m & 1u) {
        char off[400];
        pick_list(off, (int)sizeof(off), fam, 0);
        int len = snprintf(out, (size_t)cap, tr(STR_GREP_TYPES_BUT), off);
        return len < cap ? len : cap - 1;
    }
    return pick_list(out, cap, fam, 1);
}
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
int         g_grepop_res_gen = 0;

char g_grepop_go_dir[1024] = "";
char g_grepop_go_name[520] = "";
int  g_grepop_go_line = 0;
static char s_last_dest[1024];   // ou le popup nous a envoyes en dernier (cf. grepop_activate)

int   g_grepop_max_mb = GREPOP_MAX_MB_DEFAULT;
float g_grepop_split  = 0.5f;
int   g_grepop_pv_open = 0;
const int g_grepop_max_mb_steps[] = { 1, 2, 4, 8, 16, 32, 64, 128, 256, 512 };
const int g_grepop_max_mb_nsteps  = (int)(sizeof(g_grepop_max_mb_steps) / sizeof(g_grepop_max_mb_steps[0]));

static size_t max_bytes(void) {
    int mb = g_grepop_max_mb > 0 ? g_grepop_max_mb : GREPOP_MAX_MB_DEFAULT;
    return (size_t)mb << 20;
}

// --- Historique ---------------------------------------------------------------------------------
char g_grepop_hist[GREPOP_HIST_N][GREP_NEEDLE];
int  g_grepop_hist_n    = 0;
int  g_grepop_hist_open = 0;
int  g_grepop_hist_cur  = -1;

void grepop_hist_push(const char *q) {
    if (!q || !q[0]) return;
    int at = g_grepop_hist_n < GREPOP_HIST_N ? g_grepop_hist_n : GREPOP_HIST_N - 1;   // la plus vieille s'en va
    for (int i = 0; i < g_grepop_hist_n; i++)
        if (strcmp(g_grepop_hist[i], q) == 0) { at = i; break; }                     // deja la : remonte
    if (at == g_grepop_hist_n) g_grepop_hist_n++;
    for (int i = at; i > 0; i--) memcpy(g_grepop_hist[i], g_grepop_hist[i - 1], GREP_NEEDLE);
    snprintf(g_grepop_hist[0], GREP_NEEDLE, "%s", q);
}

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
    for (int i = 0; i < count; i++) (*arr)[i] = xstrdup(src[i]);   // jamais NULL (lu ensuite tel quel)
    *n = count;
}

// Memoire du processus, pour les traces : ce qu'on occupe vraiment (working set), le pic, et ce
// qu'on a engage (commit). C'est la question qu'on se pose sur C:\ entier.
#define PSAPI_VERSION 2
#include <psapi.h>
static void log_mem(const char *when) {
    PROCESS_MEMORY_COUNTERS_EX pm; pm.cb = sizeof(pm);
    if (!GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&pm, sizeof(pm))) return;
    LOG("grepop: memoire [%s] : working set %llu Mo (pic %llu Mo), engage %llu Mo (pic %llu Mo)", when,
        (unsigned long long)pm.WorkingSetSize >> 20, (unsigned long long)pm.PeakWorkingSetSize >> 20,
        (unsigned long long)pm.PagefileUsage >> 20, (unsigned long long)pm.PeakPagefileUsage >> 20);
}

// --- L'ensemble et sa construction, sur un thread du pool ---------------------------------------
// La portee change rarement, la phrase change a chaque touche : l'ensemble se construit a part,
// une fois, et les passes le relisent -- y compris PENDANT sa construction (cf. grepset.h). Il vit
// sur le tas, a une adresse fixe : la passe en vol le pointe.
// --- L'index de la racine (cf. sigindex.h) ------------------------------------------------------
// Un fichier par racine, dans le dossier des reglages. Charge par le job de construction (un
// index de disque entier pese des centaines de mega-octets : pas sur le thread UI), pose dans
// `s_idx` d'un seul mouvement ; la passe le lit a chaque fichier. Il survit a la fermeture du
// popup et ne change qu'avec la racine.
static SigIndex *s_idx;
static char      s_idx_root[1024];
static volatile LONG s_idx_busy;   // un vidage sur disque est en cours : ne pas fermer

static unsigned long long fnv64_ci(const char *s) {
    unsigned long long h = 1469598103934665603ULL;
    for (; *s; s++) { unsigned char c = (unsigned char)*s; if (c >= 'A' && c <= 'Z') c += 32; h ^= c; h *= 1099511628211ULL; }
    return h;
}

static void index_path_for(const char *root, char *out, int cap) {
    char dir[1024];
    settings_dir(dir, sizeof(dir));
    char idir[1100];
    snprintf(idir, sizeof(idir), "%s\\index", dir);
    wchar_t w[1024];
    if (files_long_wpath(idir, w, 1024)) CreateDirectoryW(w, NULL);
    snprintf(out, (size_t)cap, "%s\\%016llx.fci", idir, fnv64_ci(root));
}

static void CALLBACK flush_job(PTP_CALLBACK_INSTANCE inst, void *ctx, PTP_WORK work) {
    (void)inst;
    SigIndex *ix = (SigIndex *)ctx;
    if (!sigindex_flush(ix)) LOG("grepop: index : ECHEC d'ecriture");
    InterlockedDecrement(&s_idx_busy);
    CloseThreadpoolWork(work);
}

typedef struct SetBuild {
    GrepSet       *set;
    char         **seeds; int n;
    int            recursive;
    char           skip[256];    // dossiers exclus, figes pour ce parcours
    char           skip_files[1024];   // types de fichiers ecartes, figes de meme
    char           keep_files[1024];   // les seuls types a lire, quand le reste ne l'est pas
    int            keep;               // keep_files s'applique
    char           idx_path[1200];   // index a charger avant le parcours ("" = deja la)
    volatile LONG  cancel, done;
    unsigned long long t0;
    volatile LONG  next_log;     // prochain jalon de trace (fichiers)
} SetBuild;

static GrepSet  *s_set;          // l'ensemble courant (NULL = aucun)
static SetBuild *s_build;        // sa construction en cours (NULL sinon)
static int       s_need_set = 1; // la portee a change : reconstruire
static unsigned long long s_set_excl;  // les filtres avec lesquels l'ensemble courant a ete bati
static unsigned long long s_seen_excl; // dernier etat vu des cases (anti-rebond : on en coche plusieurs)
static double    s_seen_excl_t;

// Les deux masques de cases en une cle : changer l'un ou l'autre rebatit l'ensemble.
static unsigned long long picks_key(void) {
    return ((unsigned long long)g_grepop_pick[GREPOP_TYPES] << 32) | g_grepop_pick[GREPOP_DIRS];
}

static int build_aborted(void *ctx) {
    SetBuild *b = (SetBuild *)ctx;
    // Trace de progression du parcours, tous les 50 000 fichiers : on sait ou il en est, et ce
    // qu'il coute -- le seul moyen de repondre a "ca ne finit pas" autrement qu'en attendant.
    // Plusieurs marcheurs sondent en meme temps : le jalon se prend par echange atomique, une
    // seule trace par palier.
    int n = b->set->n, jalon = b->next_log;
    if (n >= jalon && InterlockedCompareExchange(&b->next_log, jalon + 50000, jalon) == jalon) {
        LOG("grepop: parcours : %d fichiers, %d dossiers, %llu Mo de noms, t=%llu ms", n, b->set->dirs,
            (unsigned long long)(b->set->strs.pos + b->set->files.pos) >> 20, GetTickCount64() - b->t0);
    }
    return b->cancel || pool_aborting();
}

static void CALLBACK build_run(PTP_CALLBACK_INSTANCE inst, void *ctx, PTP_WORK work) {
    (void)inst;
    SetBuild *b = (SetBuild *)ctx;
    if (b->idx_path[0] && !build_aborted(b)) {
        unsigned long long t0 = GetTickCount64();
        SigIndex *ix = sigindex_open(b->idx_path);
        InterlockedExchangePointer((void *volatile *)&s_idx, ix);
        LOG("grepop: index \"%s\" : %d enregistrements, %llu Mo, charge en %llu ms", b->idx_path,
            sigindex_count(ix), (unsigned long long)sigindex_bytes(ix) >> 20, GetTickCount64() - t0);
    }
    for (int i = 0; i < b->n && !build_aborted(b); i++) {
        const char *p = b->seeds[i];
        wchar_t w[1024];
        if (!files_long_wpath(p, w, 1024)) continue;
        WIN32_FILE_ATTRIBUTE_DATA fad;
        if (!GetFileAttributesExW(w, GetFileExInfoStandard, &fad)) continue;   // membre disparu
        if (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            grepset_walk(b->set, p, b->recursive, build_aborted, b, b->skip, b->skip_files,
                         b->keep ? b->keep_files : NULL);
        } else {
            char dir[1024]; snprintf(dir, sizeof(dir), "%s", p);
            char *bs = strrchr(dir, '\\');
            const char *name = bs ? bs + 1 : dir;
            if (bs) { if (bs == dir + 2 && dir[1] == ':') bs[1] = 0; else *bs = 0; }   // "C:\" garde sa barre
            grepset_add(b->set, dir, name,
                        ((unsigned long long)fad.nFileSizeHigh << 32) | fad.nFileSizeLow,
                        ((unsigned long long)fad.ftLastWriteTime.dwHighDateTime << 32) | fad.ftLastWriteTime.dwLowDateTime);
        }
    }
    grepset_seal(b->set);   // meme abandonne : les lecteurs qui attendent doivent s'arreter
    InterlockedExchange(&b->done, 1);
    PostMessageA(g_hwnd, WM_APP, 0, 0);
    CloseThreadpoolWork(work);
}

static void build_cancel(void) {
    if (!s_build) return;
    InterlockedExchange(&s_build->cancel, 1);
    while (!s_build->done) Sleep(1);
    strs_free(&s_build->seeds, &s_build->n);
    free(s_build);
    s_build = NULL;
}

// --- La passe ---------------------------------------------------------------------------------
static GrepRun *s_run;
static Arena    s_hits_arena, s_idx_arena;
static char     s_run_query[GREP_NEEDLE];   // ce que la passe en vol (ou finie) cherche
static char     s_run_mask[128];
static int      s_run_case, s_run_word, s_run_max_mb;
static char     s_seen_query[GREP_NEEDLE];  // derniere frappe vue, pour l'anti-rebond
static char     s_seen_mask[128];
static double   s_seen_t;

static void results_clear(void) {
    memset(&g_grepop_res, 0, sizeof(g_grepop_res));
    g_grepop_res_gen++;
    if (s_hits_arena.base) arena_reset(&s_hits_arena);
    if (s_idx_arena.base)  arena_reset(&s_idx_arena);
    g_grepop_sel = -1; g_grepop_scroll = 0.0f;
}

static void run_cancel(void) {
    if (s_run) { grep_run_cancel(s_run); s_run = NULL; }
}

// Tout ce qui tient a l'ensemble s'en va dans l'ordre : la passe qui le lit, sa construction,
// puis lui. Une passe qui survivrait a son ensemble lirait de la memoire rendue.
static void set_drop(void) {
    run_cancel();
    build_cancel();
    if (s_set) { grepset_free(s_set); free(s_set); s_set = NULL; }
    results_clear();
    s_run_query[0] = 0;
}

static void build_start(void) {
    set_drop();
    s_set = (GrepSet *)calloc(1, sizeof(GrepSet));
    SetBuild *b = (SetBuild *)calloc(1, sizeof(SetBuild));
    if (!s_set || !b) { free(s_set); s_set = NULL; free(b); return; }
    grepset_init(s_set);
    b->set = s_set;
    if (g_grepop_scope == GREPOP_SCOPE_SEL) {
        strs_copy(&b->seeds, &b->n, (const char *const *)s_sel, s_nsel);
        b->recursive = 1;
    } else {
        strs_copy(&b->seeds, &b->n, (const char *const *)s_folders, s_nfolders);
        b->recursive = (g_grepop_scope == GREPOP_SCOPE_TREE);
    }
    grepop_skip_dirs(b->skip, sizeof(b->skip));
    grepop_skip_files(b->skip_files, sizeof(b->skip_files));
    b->keep = grepop_keep_files(b->keep_files, sizeof(b->keep_files)) >= 0;
    s_set_excl = picks_key();
    // L'index suit la racine : une autre racine, un autre index. L'ancien se ferme quand plus
    // personne ne le lit (la passe est annulee) ni ne l'ecrit (le vidage est attendu).
    if (strcmp(s_idx_root, g_grepop_root) != 0 || !s_idx) {
        while (s_idx_busy) Sleep(1);
        if (s_idx) { sigindex_close(s_idx); s_idx = NULL; }
        snprintf(s_idx_root, sizeof(s_idx_root), "%s", g_grepop_root);
        if (g_grepop_root[0] && g_grepop_root[0] != ':') index_path_for(g_grepop_root, b->idx_path, sizeof(b->idx_path));
    }
    s_build = b;
    b->t0 = GetTickCount64(); b->next_log = 50000;
    LOG("grepop: ensemble en construction (portee %d, %d departs, recursif=%d, dossiers exclus \"%s\", types exclus \"%s\", seuls types lus \"%s\") depuis \"%s\"",
        g_grepop_scope, b->n, b->recursive, b->skip, b->skip_files, b->keep ? b->keep_files : "*",
        b->n > 0 ? b->seeds[0] : "");
    log_mem("avant parcours");
    pool_submit(build_run, b);
}

static void run_start(void) {
    run_cancel();
    results_clear();
    snprintf(s_run_query, sizeof(s_run_query), "%s", g_grepop_query);
    snprintf(s_run_mask,  sizeof(s_run_mask),  "%s", g_grepop_mask);
    s_run_case = g_grepop_case; s_run_word = g_grepop_word;
    if (!g_grepop_query[0] || !s_set) return;
    GrepOpts o; memset(&o, 0, sizeof(o));
    o.match_case = g_grepop_case; o.whole_word = g_grepop_word;
    o.accents = 1; o.max_bytes = max_bytes();
    s_run_max_mb = g_grepop_max_mb;
    grep_prepare(&g_grepop_needle, g_grepop_query, &o);
    if (g_grepop_needle.len <= 0) return;
    s_run = grep_run_start(s_set, &g_grepop_needle, g_grepop_mask, &s_idx);
}

// La passe a lu des fichiers que l'index ne connaissait pas : leurs signatures entrent dans
// l'index en memoire (personne ne le lit : la passe est finie), puis partent sur disque en
// tache de fond.
static void index_adopt(GrepRun *run) {
    GrepNewRec *recs = grep_run_take_records(run);
    int n = 0;
    for (GrepNewRec *r = recs; r; r = r->next) n++;
    unsigned char **arr = (unsigned char **)malloc(sizeof(void *) * (size_t)(n > 0 ? n : 1));
    size_t *lens = (size_t *)malloc(sizeof(size_t) * (size_t)(n > 0 ? n : 1));
    int k = 0;
    for (GrepNewRec *r = recs; r; ) {
        GrepNewRec *nx = r->next;
        if (arr && lens) { arr[k] = r->data; lens[k] = r->len; k++; } else free(r->data);
        free(r);
        r = nx;
    }
    // Le lot entre dans l'ordre de ce qu'il rapporte : binaires, puis textes par taille. Ce
    // n'est pas un pari sur ce qu'on cherche -- l'index n'a jamais decide ou l'on cherche --,
    // c'est ce qui epargne le plus d'ouvertures par octet quand le budget ne suffit pas.
    int added = (arr && lens) ? sigindex_add_sorted(s_idx, arr, lens, k) : 0;
    free(arr); free(lens);
    if (added > 0 && s_idx) {
        LOG("grepop: index +%d enregistrements sur %d produits -> %d, %llu Mo%s", added, k, sigindex_count(s_idx),
            (unsigned long long)sigindex_bytes(s_idx) >> 20, sigindex_full(s_idx) ? " (budget atteint)" : "");
        InterlockedIncrement(&s_idx_busy);
        pool_submit(flush_job, s_idx);
    }
}

// --- Apercu -----------------------------------------------------------------------------------
static char   s_pv_path[1200];
static char  *s_pv_text;
static size_t s_pv_len;
static int   *s_pv_lines, s_pv_nlines;
static int    s_pv_ok;
static int    s_pv_maxcols;   // cf. grepop_preview_maxcols

static int s_pv_gen = 0;   // cf. grepop_preview_gen

static void preview_drop(void) {
    free(s_pv_text); s_pv_text = NULL; s_pv_len = 0;
    free(s_pv_lines); s_pv_lines = NULL; s_pv_nlines = 0;
    s_pv_path[0] = 0; s_pv_ok = 0; s_pv_maxcols = 0;
    s_pv_gen++;
}

// Ce que grepop_preview_line ferait de la ligne, sans la copier : son nombre de CARACTERES
// affiches (tabulation = 4 espaces, CR ignores) dans la limite de GREP_PV_LINE, et si elle
// la depasse (*cut).
static int pv_line_cols(int line, int *cut) {
    int a = s_pv_lines[line - 1];
    int b = (line < s_pv_nlines) ? s_pv_lines[line] - 1 : (int)s_pv_len;
    int w = 0, cols = 0, k = a;
    *cut = 0;
    for (; k < b; k++) {
        unsigned char c = (unsigned char)s_pv_text[k];
        if (c == '\r') continue;
        int add = c == '\t' ? 4 : 1;
        if (w + add > GREP_PV_LINE - 1) { *cut = 1; break; }
        w += add;
        if (c == '\t') cols += 4;
        else if ((c & 0xC0) != 0x80) cols++;   // un octet de suite UTF-8 ne fait pas un caractere
    }
    return cols;
}

int grepop_preview_load(int i) {
    if (i < 0 || i >= g_grepop_res.n) { preview_drop(); return 0; }
    char path[1200];
    grepop_hit_path(i, path, sizeof(path));
    if (strcmp(path, s_pv_path) == 0) return s_pv_ok;
    preview_drop();
    snprintf(s_pv_path, sizeof(s_pv_path), "%s", path);
    int err = 0;
    s_pv_text = grep_load_text(path, max_bytes(), &s_pv_len, &err);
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
    s_pv_maxcols = 0;
    for (int line = 1; line <= n; line++) {
        int cut, c = pv_line_cols(line, &cut);
        if (c > s_pv_maxcols) s_pv_maxcols = c;
    }
    s_pv_ok = 1;
    s_pv_gen++;
    return 1;
}

int grepop_preview_maxcols(void) { return s_pv_ok ? s_pv_maxcols : 0; }
int grepop_preview_line_cut(int line) {
    if (!s_pv_ok || line < 1 || line > s_pv_nlines) return 0;
    int cut;
    pv_line_cols(line, &cut);
    return cut;
}

int grepop_preview_nlines(void) { return s_pv_ok ? s_pv_nlines : 0; }
int grepop_preview_gen(void)    { return s_pv_gen; }

int grepop_preview_find(const GrepNeedle *q, GrepPvMatch *out, int cap) {
    int total = 0, nl = grepop_preview_nlines();
    if (!q || q->len <= 0) return 0;
    for (int line = 1; line <= nl; line++) {
        char buf[GREP_PV_LINE];
        GrepHit h[32];
        GrepStats st;
        int ln = grepop_preview_line(line, buf, sizeof(buf));
        if (ln <= 0) continue;
        int k = grep_buffer(buf, (size_t)ln, q, h, 32, &st), last = 0;
        for (int m = 0; m < k; m++) {
            int lo = h[m].base + h[m].lo, hi = h[m].base + h[m].hi;
            if (lo < last || hi <= lo) continue;   // une occurrence ne chevauche pas la precedente
            last = hi;
            if (total < cap) { out[total].line = line; out[total].c0 = lo; out[total].c1 = hi; }
            total++;
        }
    }
    return total;
}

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

char *grepop_preview_copy(int l0, int c0, int l1, int c1) {
    if (!s_pv_ok || s_pv_nlines <= 0) return NULL;
    if (l0 < 1) { l0 = 1; c0 = 0; }
    if (l1 > s_pv_nlines) { l1 = s_pv_nlines; c1 = 1 << 30; }
    if (l1 < l0 || (l1 == l0 && c1 <= c0)) return NULL;
    // Les bornes, de colonnes d'AFFICHAGE en octets du fichier (cf. grep_display_to_raw).
    int a0 = s_pv_lines[l0 - 1], b0 = (l0 < s_pv_nlines) ? s_pv_lines[l0] - 1 : (int)s_pv_len;
    int a1 = s_pv_lines[l1 - 1], b1 = (l1 < s_pv_nlines) ? s_pv_lines[l1] - 1 : (int)s_pv_len;
    int from = a0 + grep_display_to_raw(s_pv_text + a0, b0 - a0, c0);
    int to   = a1 + grep_display_to_raw(s_pv_text + a1, b1 - a1, c1);
    if (to <= from) return NULL;
    // Fins de ligne rendues en CRLF (ce que colle le reste de Windows), quelles qu'elles soient
    // dans le fichier ; un CR isole avant LF ne se double pas.
    char *out = (char *)malloc((size_t)(to - from) * 2 + 1);
    if (!out) return NULL;
    int w = 0;
    for (int k = from; k < to; k++) {
        char c = s_pv_text[k];
        if (c == '\r') continue;
        if (c == '\n') out[w++] = '\r';
        out[w++] = c;
    }
    out[w] = 0;
    return out;
}

// --- API --------------------------------------------------------------------------------------
static int strs_same(char **a, int na, const char *const *b, int nb) {
    if (na != nb) return 0;
    for (int i = 0; i < na; i++) if (_stricmp(a[i], b[i]) != 0) return 0;
    return 1;
}

void grepop_open(const char *root, const char *const *folders, int nfolders,
                 const char *const *sel, int nsel) {
    if (!root) root = "";
    // REPRENDRE plutot que recommencer : meme portee qu'avant, ou retour la ou le popup nous a
    // envoyes (on est alle voir un resultat, on revient a la liste). Ouvrir ailleurs, c'est une
    // autre recherche : l'ensemble se rebatit.
    int same_scope = _stricmp(root, g_grepop_root) == 0 && strs_same(s_folders, s_nfolders, folders, nfolders) &&
                     (g_grepop_scope != GREPOP_SCOPE_SEL || strs_same(s_sel, s_nsel, sel, nsel));
    int back = s_last_dest[0] && _stricmp(root, s_last_dest) == 0 && g_grepop_res.n > 0;
    int resume = s_set && (same_scope || back);
    if (!resume) {
        snprintf(g_grepop_root, sizeof(g_grepop_root), "%s", root);
        strs_copy(&s_folders, &s_nfolders, folders, nfolders);
        strs_copy(&s_sel, &s_nsel, sel, nsel);
        g_grepop_selcount = nsel;
        // Une selection sous la main est ce qu'on veut fouiller ; sinon, le sous-arbre.
        if (g_grepop_scope == GREPOP_SCOPE_SEL && nsel == 0) g_grepop_scope = GREPOP_SCOPE_TREE;
        s_need_set = 1;
    } else {
        g_grepop_reveal = 1;   // la ligne qu'on a quittee, a l'ecran
    }
    g_grepop_open  = 1;
    g_grepop_focus = 0;
    g_grepop_root_bad = 0;
    ef_select_all(&g_grepop_ef, g_grepop_query);
    ef_clamp(&g_grepop_mask_ef, g_grepop_mask);
    g_grepop_pick_open = -1;
    g_grepop_hist_open = 0;
    g_grepop_go_line = 0;
}

void grepop_close(void) {
    if (!g_grepop_open) return;
    g_grepop_open = 0;
    g_grepop_hist_open = 0;
    g_grepop_pf_open = 0;
    grepop_hist_push(g_grepop_query);
    settings_mark_dirty();   // phrase, masque, options : on les retrouve au prochain lancement
    // Les resultats et leur ensemble RESTENT (cf. grepop.h). Ce qui tournait encore s'arrete :
    // un parcours interrompu laisse un ensemble incomplet, qu'on rebatira ; une passe
    // interrompue garde ce qu'elle a trouve, et repartira a la reouverture.
    if (s_build) { set_drop(); s_need_set = 1; }
    else if (s_run) { run_cancel(); s_run_query[0] = 0; }
    preview_drop();
}

void grepop_root_edit(void) {
    if (g_grepop_focus != 4) {   // on ENTRE dans le champ : il repart du dossier actuel
        // Une collection n'a pas de chemin (":...") : le champ s'ouvre vide, sur son invite.
        snprintf(g_grepop_root_buf, sizeof(g_grepop_root_buf), "%s",
                 g_grepop_root[0] == ':' ? "" : g_grepop_root);
        g_grepop_focus = 4;
        ef_select_all(&g_grepop_root_ef, g_grepop_root_buf);
    }
}

void grepop_set_root(const char *dir) {
    if (!dir || !dir[0]) return;
    g_grepop_root_bad = 0;
    if (_stricmp(dir, g_grepop_root) == 0 && s_nfolders == 1 && _stricmp(s_folders[0], dir) == 0) return;
    snprintf(g_grepop_root, sizeof(g_grepop_root), "%s", dir);
    const char *one[1] = { dir };
    strs_copy(&s_folders, &s_nfolders, one, 1);
    strs_copy(&s_sel, &s_nsel, NULL, 0);   // la selection etait celle du dossier d'ou l'on venait
    g_grepop_selcount = 0;
    if (g_grepop_scope == GREPOP_SCOPE_SEL) g_grepop_scope = GREPOP_SCOPE_TREE;
    g_grepop_sel = -1; g_grepop_scroll = 0.0f;
    grepop_rerun();
}

void grepop_rerun(void) {
    s_need_set = 1;          // l'ensemble se rebatit (cf. grepop_tick), ce qui vide les resultats
    s_run_query[0] = 0;      // et la passe repart des qu'il commence
}

int grepop_has_results(void) { return s_set && g_grepop_res.n > 0; }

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
    if (!s_hits_arena.base) {
        s_hits_arena = arena_create((size_t)GREP_HITS_MAX * sizeof(GrepHit) + 4096);
        s_idx_arena  = arena_create((size_t)GREP_HITS_MAX * sizeof(int) + 4096);
    }

    // Les filtres changent la PORTEE : l'ensemble se reconstruit, une fois les cases posees
    // (on en coche souvent plusieurs d'affilee ; un parcours par case serait du gaspillage).
    double tnow = now_ms();
    unsigned long long key = picks_key();
    if (s_seen_excl != key) { s_seen_excl = key; s_seen_excl_t = tnow; }
    if (s_set && s_set_excl != key) {
        if (tnow - s_seen_excl_t >= GREPOP_DEBOUNCE_MS) s_need_set = 1;
        else g_dirty = 1;
    }
    if (s_need_set) { s_need_set = 0; build_start(); }

    if (s_build && s_build->done) {
        LOG("grepop: ensemble pret, %d fichiers dans %d dossiers%s, %llu Mo de noms, en %llu ms", s_set->n,
            s_set->dirs, s_set->truncated ? " (TRONQUE)" : "",
            (unsigned long long)(s_set->strs.pos + s_set->files.pos) >> 20, GetTickCount64() - s_build->t0);
        log_mem("ensemble pret");
        strs_free(&s_build->seeds, &s_build->n);
        free(s_build); s_build = NULL;
        g_dirty = 1;
    }
    if (s_run) {
        // Ramasser ce qui est arrive : les lignes s'ajoutent au bas de la liste, rien ne bouge
        // au-dessus. La premiere selectionne la premiere ligne, comme a la fin d'une passe.
        int before = g_grepop_res.n;
        grep_run_snapshot(s_run, &g_grepop_res, &s_hits_arena, &s_idx_arena);
        if (g_grepop_res.n != before) g_dirty = 1;
        if (g_grepop_sel < 0 && g_grepop_res.n > 0) g_grepop_sel = 0;
        if (grep_run_done(s_run)) {
            log_mem("passe finie");
            index_adopt(s_run);
            grep_run_cancel(s_run);   // finie : le bilan est loggue, la memoire des workers rendue
            s_run = NULL;
            g_dirty = 1;
        }
    }

    // Anti-rebond : la frappe se pose, puis la passe part. Les options (casse, mot) partent tout
    // de suite : un clic n'est pas une frappe qui continue.
    double now = now_ms();
    if (strcmp(s_seen_query, g_grepop_query) != 0 || strcmp(s_seen_mask, g_grepop_mask) != 0) {
        snprintf(s_seen_query, sizeof(s_seen_query), "%s", g_grepop_query);
        snprintf(s_seen_mask,  sizeof(s_seen_mask),  "%s", g_grepop_mask);
        s_seen_t = now;
    }
    int opts_changed = s_run_case != g_grepop_case || s_run_word != g_grepop_word ||
                       (s_run_query[0] && s_run_max_mb != g_grepop_max_mb);
    int changed = strcmp(s_run_query, g_grepop_query) != 0 || strcmp(s_run_mask, g_grepop_mask) != 0 ||
                  opts_changed;
    if (changed) {
        int settled = (now - s_seen_t >= GREPOP_DEBOUNCE_MS) || opts_changed;
        if (!g_grepop_query[0]) run_start();          // vide : on efface sans attendre
        else if (settled && s_set) run_start();       // l'ensemble peut encore grandir : tant mieux
        g_dirty = 1;   // on attend encore (pose) : revenir voir
    }
    if (s_run || s_build) {
        g_dirty = 1;
        // Pendant que ca tourne : la memoire toutes les deux secondes.
        static double s_mem_t;
        if (now - s_mem_t >= 2000.0) { s_mem_t = now; log_mem(s_build ? "parcours en cours" : "passe en cours"); }
    }
}

int grepop_status(int *done, int *total) {
    if (done) *done = 0;
    if (total) *total = 0;
    if (s_run) {
        if (done)  *done  = grep_run_progress(s_run);
        if (total) *total = s_set ? s_set->n : 0;
        return 2;
    }
    if (s_build) return 1;
    return 0;
}

int grepop_walking(void) { return s_build != NULL; }
int grepop_busy(void)    { return g_grepop_open && (s_run != NULL || s_build != NULL); }
int grepop_set_count(void) { return (s_set && s_set->complete) ? s_set->n : -1; }

const char *grepop_hit_dir(int i) {
    if (i < 0 || i >= g_grepop_res.n || !s_set) return "";
    return grepset_dir(s_set, g_grepop_res.hit_file[i]);
}
const char *grepop_hit_name(int i) {
    if (i < 0 || i >= g_grepop_res.n || !s_set) return "";
    return grepset_name(s_set, g_grepop_res.hit_file[i]);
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

void grepop_remember_dest(const char *dir) {
    snprintf(s_last_dest, sizeof(s_last_dest), "%s", dir ? dir : "");
}

static void go_to_hit(int i) {
    snprintf(g_grepop_go_dir,  sizeof(g_grepop_go_dir),  "%s", grepop_hit_dir(i));
    snprintf(g_grepop_go_name, sizeof(g_grepop_go_name), "%s", grepop_hit_name(i));
    g_grepop_go_line = g_grepop_res.hits[i].line;
    grepop_remember_dest(g_grepop_go_dir);
}

void grepop_activate(int i) {
    if (i < 0 || i >= g_grepop_res.n) return;
    go_to_hit(i);
    grepop_close();
}

int grepop_step(int dir) {
    int n = g_grepop_res.n;
    if (!grepop_has_results() || n <= 0) return 0;
    int i = g_grepop_sel < 0 ? (dir > 0 ? 0 : n - 1) : (g_grepop_sel + (dir > 0 ? 1 : -1) + n) % n;
    g_grepop_sel = i;
    g_grepop_reveal = 1;
    go_to_hit(i);
    g_dirty = 1;
    return 1;
}

void grepop_hist_pick(int i) {
    if (i < 0 || i >= g_grepop_hist_n) return;
    snprintf(g_grepop_query, sizeof(g_grepop_query), "%s", g_grepop_hist[i]);
    ef_select_all(&g_grepop_ef, g_grepop_query);
    g_grepop_hist_open = 0;
    g_grepop_focus = 0;
    // Pas d'anti-rebond : on a choisi, on ne tape pas (cf. grepop_tick).
    snprintf(s_seen_query, sizeof(s_seen_query), "%s", g_grepop_query);
    s_seen_t = -1e9;
}
