// app/tree.c — vue arborescente (mode Details) : pliage/depliage de dossiers en place.
// Extrait de main.c. Code deplace VERBATIM ; voir tree.h.

#include <stdlib.h>
#include <string.h>
#include <stdio.h>    // snprintf
#include "tree.h"
#include "app.h"
#include "files.h"
#include "filter.h"
#include "arena.h"
#include "i18n.h"     // libelles des sections de la chronologie (tr)

// =============================== § Tree view ==================================
// ============================ Vue arborescente (tree view) ============================
// TREE_INDENT / TREE_CHEV_W -> deplaces dans tree.h (partages avec le rendu de main.c).

static TreeDir *tree_find(Pane *p, const char *path) {
    for (TreeDir *t = p->tree_head; t; t = t->next)
        if (strcmp(t->path, path) == 0) return t;
    return NULL;
}

static void tree_dir_free(TreeDir *t) {
    if (t->arena.base)     arena_destroy(&t->arena);
    if (t->str_arena.base) arena_destroy(&t->str_arena);
    free(t);
}

void tree_free_all(Pane *p) {
    TreeDir *t = p->tree_head;
    while (t) { TreeDir *nx = t->next; tree_dir_free(t); t = nx; }
    p->tree_head = NULL;
}

// `path` est-il `parent` lui-meme ou un de ses descendants (parent\\...) ?
static int path_under(const char *path, const char *parent) {
    size_t n = strlen(parent);
    if (strncmp(path, parent, n) != 0) return 0;
    return path[n] == 0 || path[n] == '\\' || path[n] == '/';
}

// Replie `path` ET tous ses descendants deplies (sinon ils resteraient en memoire, orphelins).
static void tree_collapse(Pane *p, const char *path) {
    TreeDir **pp = &p->tree_head;
    while (*pp) {
        TreeDir *t = *pp;
        if (path_under(t->path, path)) { *pp = t->next; tree_dir_free(t); }
        else pp = &t->next;
    }
}

// Deplie `path` : scanne son contenu dans un cache TreeDir, trie comme la vue courante.
static void tree_expand(Pane *p, const char *path) {
    TreeDir *t = (TreeDir *)calloc(1, sizeof(TreeDir));
    if (!t) return;
    snprintf(t->path, sizeof(t->path), "%s", path);
    t->arena     = arena_create(256 * 1024 * 1024);
    t->str_arena = arena_create(256 * 1024 * 1024);
    t->files = files_scan(&t->arena, &t->str_arena, path);
    t->count = t->files.count;
    t->sorted = arena_push_array(&t->arena, int, t->count > 0 ? t->count : 1);
    for (int i = 0; i < t->count; i++) t->sorted[i] = i;
    files_set_dir_order(p->dir_order);
    files_sort_indices(&t->files, t->sorted, t->count, p->sort_col, p->sort_desc);
    t->next = p->tree_head;
    p->tree_head = t;
}

void tree_toggle_path(Pane *p, const char *path) {
    if (tree_find(p, path)) tree_collapse(p, path);
    else                    tree_expand(p, path);
}
int  tree_is_expanded(Pane *p, const char *path)   { return tree_find(p, path) != NULL; }
void tree_expand_path(Pane *p, const char *path)   { if (!tree_find(p, path)) tree_expand(p, path); }
void tree_collapse_path(Pane *p, const char *path) { tree_collapse(p, path); }

// Compte les lignes d'affichage : la liste `order` (de `fl`) + recursion dans les deplies.
static int tree_flatten_count(Pane *p, const char *base, FileList *fl, int *order, int count) {
    int total = 0;
    char path[1024];
    for (int i = 0; i < count; i++) {
        FileEntry *e = &fl->entries[order[i]];
        total++;
        if (e->is_dir) {
            files_path_join(path, sizeof(path), base, e->name);
            TreeDir *t = tree_find(p, path);
            if (t) total += tree_flatten_count(p, t->path, &t->files, t->sorted, t->count);
        }
    }
    return total;
}

static void tree_flatten_fill(Pane *p, const char *base, FileList *fl, int *order, int count,
                              int depth, int *idx) {
    for (int i = 0; i < count; i++) {
        FileEntry *e = &fl->entries[order[i]];
        DispRow *r = &p->disp[(*idx)++];
        r->e = e; r->depth = depth; r->is_dir = e->is_dir; r->expanded = 0; r->is_header = 0;
        char tmp[1024];
        files_path_join(tmp, sizeof(tmp), base, e->name);
        int len = (int)strlen(tmp) + 1;
        char *path = arena_push_array(&p->disp_arena, char, len);
        memcpy(path, tmp, (size_t)len);
        r->path = path;
        if (e->is_dir) {
            TreeDir *t = tree_find(p, path);
            if (t) {
                r->expanded = 1;
                tree_flatten_fill(p, t->path, &t->files, t->sorted, t->count, depth + 1, idx);
            }
        }
    }
}

// (Re)construit p->disp depuis la racine filtree + les dossiers deplies, et active l'affichage
// par `disp`. Appele a chaque pane_build du mode Details (hors recherche).
void tree_flatten(Pane *p) {
    if (!p->disp_arena.base) p->disp_arena = arena_create(64 * 1024 * 1024);
    arena_reset(&p->disp_arena);
    int total = tree_flatten_count(p, p->dir, &p->files, p->filtered, p->filtered_count);
    p->disp = arena_push_array(&p->disp_arena, DispRow, total > 0 ? total : 1);
    int idx = 0;
    tree_flatten_fill(p, p->dir, &p->files, p->filtered, p->filtered_count, 0, &idx);
    p->disp_count  = idx;
    p->disp_active = 1;
}


// =========================== § Chronologie (groupement par date) ===========================
// Vue "timeline" : la liste (mode Details, hors recherche) est triee par date DESC et coupee
// en SECTIONS (Aujourd'hui / Hier / Cette semaine / ... / annees) avec un en-tete repliable
// par section. Les en-tetes sont des DispRow speciales : is_header=1, e=NULL, path=libelle,
// depth=id de bucket (stable -> sert au pliage via p->tl_collapsed, bitmask 32 bits).

static FileList *g_tl_fl;
static int tl_cmp(const void *a, const void *b) {
    const FileEntry *ea = &g_tl_fl->entries[*(const int *)a];
    const FileEntry *eb = &g_tl_fl->entries[*(const int *)b];
    if (ea->mtime != eb->mtime) return (ea->mtime > eb->mtime) ? -1 : 1;   // recents d'abord
    return strcmp(ea->name, eb->name);
}

// Bucket d'un mtime, relatif a "maintenant" LOCAL. Ids stables, croissants = plus ancien :
// 0 aujourd'hui, 1 hier, 2 cette semaine (lundi), 3 semaine derniere, 4 ce mois-ci,
// 5 le mois dernier, 6 plus tot cette annee, 7+k = l'annee (courante-1-k), plafonne a 31.
// La correspondance jour->bucket est MONOTONE : trier par date desc suffit a grouper.
#define TL_YEAR_BASE 7
static int tl_bucket(unsigned long long mtime, const SYSTEMTIME *now, long long today, int *year) {
    *year = 0;
    if (mtime == 0) return 31;
    FILETIME ft, lf;
    ft.dwLowDateTime  = (DWORD)(mtime & 0xFFFFFFFFu);
    ft.dwHighDateTime = (DWORD)(mtime >> 32);
    if (!FileTimeToLocalFileTime(&ft, &lf)) return 31;
    unsigned long long lt = ((unsigned long long)lf.dwHighDateTime << 32) | lf.dwLowDateTime;
    long long day = (long long)(lt / 864000000000ULL);   // jours LOCAUX depuis 1601 (24h * 36e9 centaines de ns)
    SYSTEMTIME st;
    if (!FileTimeToSystemTime(&lf, &st)) return 31;      // lf est un "local filetime" -> champs locaux
    *year = st.wYear;
    long long diff = today - day;
    if (diff <= 0) return 0;                             // aujourd'hui (ou date future)
    if (diff == 1) return 1;
    int since_monday = (now->wDayOfWeek + 6) % 7;        // 0 = lundi (semaine europeenne)
    long long week_start = today - since_monday;
    if (day >= week_start) return 2;
    if (day >= week_start - 7) return 3;
    if (st.wYear == now->wYear && st.wMonth == now->wMonth) return 4;
    {
        int pm = (now->wMonth == 1) ? 12 : now->wMonth - 1;
        int py = (now->wMonth == 1) ? now->wYear - 1 : now->wYear;
        if (st.wYear == py && st.wMonth == pm) return 5;
    }
    if (st.wYear == now->wYear) return 6;
    int k = TL_YEAR_BASE + (now->wYear - st.wYear - 1);
    return (k > 31 || k < TL_YEAR_BASE) ? 31 : k;
}

void timeline_flatten(Pane *p) {
    if (!p->disp_arena.base) p->disp_arena = arena_create(64 * 1024 * 1024);
    arena_reset(&p->disp_arena);

    int n = p->filtered_count;
    int *order = arena_push_array(&p->disp_arena, int, n > 0 ? n : 1);
    for (int i = 0; i < n; i++) order[i] = p->filtered[i];
    g_tl_fl = &p->files;
    qsort(order, (size_t)n, sizeof(int), tl_cmp);

    SYSTEMTIME now;
    GetLocalTime(&now);
    FILETIME lnow;
    SystemTimeToFileTime(&now, &lnow);   // GetLocalTime est deja local -> "local filetime"
    long long today = (long long)((((unsigned long long)lnow.dwHighDateTime << 32)
                                   | lnow.dwLowDateTime) / 864000000000ULL);

    // 1re passe : bucket par entree + compte par bucket (pour afficher "libelle (n)").
    int *bk = arena_push_array(&p->disp_arena, int, n > 0 ? n : 1);
    int cnt[32] = {0};
    int yr[32]  = {0};
    for (int i = 0; i < n; i++) {
        int y = 0;
        int b = tl_bucket(p->files.entries[order[i]].mtime, &now, today, &y);
        bk[i] = b;
        cnt[b]++;
        if (!yr[b]) yr[b] = y;
    }
    int nheaders = 0;
    for (int b = 0; b < 32; b++) if (cnt[b]) nheaders++;

    p->disp = arena_push_array(&p->disp_arena, DispRow, (n + nheaders) > 0 ? n + nheaders : 1);
    int idx = 0, cur = -1;
    static const StrId lbl_ids[TL_YEAR_BASE] = {
        STR_TL_TODAY, STR_TL_YESTERDAY, STR_TL_THISWEEK, STR_TL_LASTWEEK,
        STR_TL_THISMONTH, STR_TL_LASTMONTH, STR_TL_EARLIER,
    };
    for (int i = 0; i < n; i++) {
        int b = bk[i];
        if (b != cur) {                                    // nouvelle section -> son en-tete
            cur = b;
            char lbl[96];
            if (b < TL_YEAR_BASE) snprintf(lbl, sizeof(lbl), "%s (%d)", tr(lbl_ids[b]), cnt[b]);
            else if (yr[b] > 0)   snprintf(lbl, sizeof(lbl), "%d (%d)", yr[b], cnt[b]);
            else                  snprintf(lbl, sizeof(lbl), "? (%d)", cnt[b]);
            int len = (int)strlen(lbl) + 1;
            char *copy = arena_push_array(&p->disp_arena, char, len);
            memcpy(copy, lbl, (size_t)len);
            DispRow *hr = &p->disp[idx++];
            hr->e = NULL; hr->is_dir = 0; hr->is_header = 1;
            hr->depth    = b;                              // depth = id de bucket (pliage)
            hr->expanded = !((p->tl_collapsed >> b) & 1u);
            hr->path     = copy;                           // path = libelle affiche
        }
        if ((p->tl_collapsed >> b) & 1u) continue;         // section repliee : items caches
        FileEntry *e = &p->files.entries[order[i]];
        DispRow *r = &p->disp[idx++];
        r->e = e; r->depth = 0; r->is_dir = e->is_dir; r->expanded = 0; r->is_header = 0;
        char tmp[1024];
        files_path_join(tmp, sizeof(tmp), p->dir, e->name);
        int len = (int)strlen(tmp) + 1;
        char *path = arena_push_array(&p->disp_arena, char, len);
        memcpy(path, tmp, (size_t)len);
        r->path = path;
    }
    p->disp_count  = idx;
    p->disp_active = 1;
}
