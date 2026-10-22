// app/searchgone.c -- resultats de recherche disparus du disque. Cf. searchgone.h.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "searchgone.h"
#include "pool.h"    // pool_submit_view : jamais derriere une indexation
#include "files.h"   // files_path_join, files_long_wpath
#include "sizes.h"   // sizes_media_net

#define SG_MAX       128     // lignes verifiees par passe (tous panneaux affiches confondus)
#define SG_PERIOD_MS 2000

typedef struct {
    int           n;
    int           pane[SG_MAX], gen[SG_MAX], idx[SG_MAX];   // ligne : panneau, recherche, entree
    unsigned char gone[SG_MAX];
    char          path[SG_MAX][1024];
} SgJob;

static SgJob         *s_job;            // en construction (fil UI)
static volatile LONG  s_busy;           // une verification en vol
static SgJob *volatile s_done;          // resultat rendu par le pool, repris par le fil UI
static ULONGLONG      s_last;
static int            s_force;

static void CALLBACK sg_work(PTP_CALLBACK_INSTANCE inst, void *ctx, PTP_WORK work) {
    (void)inst;
    SgJob *j = (SgJob *)ctx;
    for (int i = 0; i < j->n && !pool_aborting(); i++) {
        wchar_t w[1100];
        if (files_long_wpath(j->path[i], w, 1100) <= 0) continue;
        if (GetFileAttributesW(w) != INVALID_FILE_ATTRIBUTES) continue;
        // Seule l'ABSENCE retire la ligne : un acces refuse ou un support occupe ne dit pas que
        // le fichier n'est plus la.
        DWORD e = GetLastError();
        j->gone[i] = (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND);
    }
    InterlockedExchangePointer((PVOID volatile *)&s_done, j);
    PostMessageA(g_hwnd, WM_APP, 0, 0);
    CloseThreadpoolWork(work);
}

void searchgone_poke(void) { s_force = 1; }

int searchgone_begin(void) {
    if (s_busy || s_job) return 0;
    ULONGLONG now = GetTickCount64();
    if (!s_force && now - s_last < SG_PERIOD_MS) return 0;
    s_job = (SgJob *)calloc(1, sizeof(SgJob));
    if (!s_job) return 0;
    s_last = now;
    s_force = 0;
    return 1;
}

void searchgone_add(Pane *p, int pane_idx) {
    SgJob *j = s_job;
    if (!j || !p || !p->search_mode || !p->search_done || p->disp_active || !p->search_filtered) return;
    // Partage reseau : un GetFileAttributes peut y attendre le delai du reseau, et le resultat
    // d'un serveur qui ne repond pas n'est pas une absence.
    if (sizes_media_net(p->search_root)) return;
    int a = p->vis_first, b = p->vis_first + p->vis_n;
    if (a < 0) a = 0;
    if (b > p->search_filtered_count) b = p->search_filtered_count;
    for (int k = a; k < b && j->n < SG_MAX; k++) {
        int i = p->search_filtered[k];
        const FileEntry *e = &p->search_files.entries[i];
        if (e->is_missing) continue;
        char dir[1024];
        const char *rel = p->search_reldir ? p->search_reldir[i] : NULL;
        if (rel && rel[0]) files_path_join(dir, sizeof(dir), p->search_root, rel);
        else               snprintf(dir, sizeof(dir), "%s", p->search_root);
        files_path_join(j->path[j->n], sizeof(j->path[0]), dir, e->name);
        j->pane[j->n] = pane_idx;
        j->gen[j->n]  = p->search_gen;
        j->idx[j->n]  = i;
        j->n++;
    }
}

void searchgone_submit(void) {
    SgJob *j = s_job;
    s_job = NULL;
    if (!j) return;
    if (!j->n) { free(j); return; }
    s_busy = 1;
    pool_submit_view(sg_work, j);
}

void search_rows_drop(Pane *p, const unsigned char *drop) {
    int w = 0, sel = p->selected, anc = p->anchor, nsel = -1, nanc = -1;
    for (int k = 0; k < p->search_filtered_count; k++) {
        int i = p->search_filtered[k];
        FileEntry *e = &p->search_files.entries[i];
        if (drop[k]) {
            e->is_missing = 1;
            e->selected = 0;
            if (e->is_dir) { if (p->search_match_folders > 0) p->search_match_folders--; }
            else           { if (p->search_match_files > 0)   p->search_match_files--; }
            continue;
        }
        // Le focus et l'ancre restent sur LEUR ligne ; si elle part, sur la suivante.
        if (sel >= 0 && nsel < 0 && k >= sel) nsel = w;
        if (anc >= 0 && nanc < 0 && k >= anc) nanc = w;
        p->search_filtered[w++] = i;
    }
    p->search_filtered_count = w;
    if (sel >= 0 && nsel < 0 && w > 0) nsel = w - 1;
    if (anc >= 0 && nanc < 0 && w > 0) nanc = w - 1;
    p->selected = nsel;
    p->anchor   = nanc;
}

int searchgone_apply(void) {
    SgJob *j = (SgJob *)InterlockedExchangePointer((PVOID volatile *)&s_done, NULL);
    if (!j) return 0;
    s_busy = 0;
    int changed = 0;
    for (int t = 0; t < MAX_TABS; t++) {
        Pane *p = &g_tabs[t];
        if (!g_tab_used[t] || !p->search_mode || !p->search_done || !p->search_filtered) continue;
        // Les entrees verifiees de CE panneau, pour CETTE recherche, et parties.
        int any = 0;
        for (int r = 0; r < j->n; r++)
            if (j->pane[r] == t && j->gen[r] == p->search_gen && j->gone[r]) {
                p->search_files.entries[j->idx[r]].is_missing = 1;
                any = 1;
            }
        if (!any) continue;
        unsigned char *drop = (unsigned char *)calloc((size_t)p->search_filtered_count + 1, 1);
        if (!drop) continue;
        int nd = 0;
        for (int k = 0; k < p->search_filtered_count; k++)
            if (p->search_files.entries[p->search_filtered[k]].is_missing) { drop[k] = 1; nd++; }
        search_rows_drop(p, drop);
        free(drop);
        LOG("recherche: %d resultat(s) disparu(s) du disque retire(s) (panneau %d)", nd, t);
        changed = 1;
    }
    free(j);
    return changed;
}
