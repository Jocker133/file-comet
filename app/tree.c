// app/tree.c — vue arborescente (mode Details) : pliage/depliage de dossiers en place.
// Extrait de main.c. Code deplace VERBATIM ; voir tree.h.

#include <stdlib.h>
#include <string.h>
#include <stdio.h>    // snprintf
#include "tree.h"
#include "app.h"
#include "files.h"
#include "filter.h"
#include "tfpop.h"   // entry_attr_hidden, type_is_hidden
#include "arena.h"
#include "i18n.h"     // libelles des sections de la chronologie (tr)
#include "zipfmt.h"   // une archive se parcourt comme un dossier (cascade)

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

TreeDir *miller_dir(Pane *p, const char *path) {
    for (TreeDir *t = p->miller_head; t; t = t->next)
        if (_stricmp(t->path, path) == 0) return t;
    TreeDir *t = (TreeDir *)calloc(1, sizeof(TreeDir));
    if (!t) return NULL;
    snprintf(t->path, sizeof(t->path), "%s", path);
    t->arena     = arena_create(256 * 1024 * 1024);
    t->str_arena = arena_create(256 * 1024 * 1024);
    // Une archive (ou un dossier DANS une archive) se liste comme un dossier : meme chemin que
    // le listage du panneau (scan.c).
    char zp[1024], zin[1024];
    if (zip_split_path(path, zp, sizeof(zp), zin, sizeof(zin)))
        t->files = zip_scan(&t->arena, &t->str_arena, zp, zin);
    else
        t->files = files_scan(&t->arena, &t->str_arena, path);
    t->sorted = arena_push_array(&t->arena, int, t->files.count > 0 ? t->files.count : 1);
    int n = 0;
    for (int i = 0; i < t->files.count; i++)
        if (!entry_attr_hidden(p, &t->files.entries[i])) t->sorted[n++] = i;
    files_set_dir_order(p->dir_order);
    files_sort_indices(&t->files, t->sorted, n, p->sort_col, p->sort_desc);
    t->count = n;
    t->next = p->miller_head;
    p->miller_head = t;
    return t;
}

void miller_keep(Pane *p, char (*keep)[1024], int nkeep) {
    TreeDir **pp = &p->miller_head;
    while (*pp) {
        TreeDir *t = *pp;
        int kept = 0;
        for (int i = 0; i < nkeep && !kept; i++) kept = _stricmp(t->path, keep[i]) == 0;
        if (kept) { pp = &t->next; continue; }
        *pp = t->next;
        if (t->arena.base)     arena_destroy(&t->arena);
        if (t->str_arena.base) arena_destroy(&t->str_arena);
        free(t);
    }
}

void miller_free_all(Pane *p) { miller_keep(p, NULL, 0); }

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

// Recharge le contenu d'un dossier DEJA deplie, en place. Sans cela, l'arbre garde sa liste en
// cache : un renommage dans une branche se fait bien sur le disque mais l'ancien nom reste
// affiche, ce qui donne l'impression que l'action a echoue.
//
// En place, et pas un repli/deploiement : replier libere AUSSI les descendants (path_under),
// donc les sous-branches ouvertes se refermeraient au passage. Ici les autres TreeDir sont
// intacts -- ils sont indexes par CHEMIN, que le rechargement d'un parent ne change pas.
void tree_rescan_path(Pane *p, const char *path) {
    TreeDir *t = tree_find(p, path);
    if (!t) return;
    arena_reset(&t->arena);
    arena_reset(&t->str_arena);
    t->files  = files_scan(&t->arena, &t->str_arena, path);
    t->count  = t->files.count;
    t->sorted = arena_push_array(&t->arena, int, t->count > 0 ? t->count : 1);
    for (int i = 0; i < t->count; i++) t->sorted[i] = i;
    files_set_dir_order(p->dir_order);
    files_sort_indices(&t->files, t->sorted, t->count, p->sort_col, p->sort_desc);
    // IMPERATIF : p->disp porte des FileEntry* vers l'arene qu'on vient de reinitialiser.
    // Le laisser tel quel serait un usage apres liberation des la frame suivante.
    tree_flatten(p);
}

void tree_toggle_path(Pane *p, const char *path) {
    if (tree_find(p, path)) tree_collapse(p, path);
    else                    tree_expand(p, path);
}
int  tree_is_expanded(Pane *p, const char *path)   { return tree_find(p, path) != NULL; }
void tree_expand_path(Pane *p, const char *path)   { if (!tree_find(p, path)) tree_expand(p, path); }

void tree_expand_auto(Pane *p, const char *path) {
    if (tree_find(p, path)) return;          // deja ouvert (par l'utilisateur) : on n'y touche pas
    tree_expand(p, path);
    TreeDir *t = tree_find(p, path);
    if (t) t->auto_open = 1;
}

int tree_collapse_auto(Pane *p) {
    int n = 0;
    for (;;) {                               // tree_collapse defait le chainage : on reprend a zero
        TreeDir *victim = NULL;
        for (TreeDir *t = p->tree_head; t; t = t->next) if (t->auto_open) { victim = t; break; }
        if (!victim) break;
        char path[1024];
        snprintf(path, sizeof(path), "%s", victim->path);
        tree_collapse(p, path);
        n++;
    }
    return n;
}
void tree_collapse_path(Pane *p, const char *path) { tree_collapse(p, path); }

// --- Filtrage EN VUE ARBRE ---------------------------------------------------------------
// La hierarchie est un INVARIANT : filtrer ne remonte rien et ne reorganise rien, ca ne fait
// que decider ce qui reste visible a sa place. Trois etats par ligne :
//   correspond          -> affichee normalement ;
//   ancetre d'une corr. -> affichee ATTENUEE (DispRow.dim), c'est du contexte, pas un resultat ;
//   ni l'un ni l'autre  -> masquee.
// Sans ca, un dossier au nom non correspondant disparaissait meme s'il contenait la cible, ce
// qui rendait le filtre incapable de repondre a la seule question qui compte ici : OU est ce
// fichier. Un dossier qui correspond, lui, est un resultat en soi : tout son contenu s'affiche
// tel quel (`exempt`), sans quoi on filtrerait a l'interieur d'un resultat.
//
// Portee : les branches DEPLIEES. Une branche repliee n'est pas scannee, donc une
// correspondance qui s'y trouve reste invisible -- c'est l'objet de l'etape suivante.

// L'entree passe-t-elle les filtres qui, eux, sont tri-etats (texte et type) ?
static int tree_entry_matches(Pane *p, const FileEntry *e) {
    if (p->filter[0] && !filter_match_entry(e->name, e->is_dir, p->filter)) return 0;
    if (type_is_hidden(p, e)) return 0;
    return 1;
}

// Dossier PARENT d'une entree du listing. Le listing le PORTE lui-meme quand ses entrees viennent
// de plusieurs endroits (une collection) ; sinon c'est le dossier de base du niveau. Les quatre
// endroits qui fabriquent un chemin de ligne passent par ici : accoler le nom au dossier du
// panneau donnait "::col:1\photo.jpg" a tout ce qui agit sur la ligne -- menu, renommage,
// suppression, icone, couleur -- et un chemin faux ne rate pas bruyamment, il agit sur rien.
static const char *entry_base(const FileList *fl, int ei, const char *base) {
    return (fl->dirs && fl->dirs[ei]) ? fl->dirs[ei] : base;
}

// Une branche DEPLIEE mene-t-elle a au moins une correspondance ? Meme predicat que l'emission,
// sinon un ancetre serait garde alors que rien ne s'afficherait dessous (ligne fantome).
static int tree_any_kept(Pane *p, const char *base, FileList *fl, int *order, int count) {
    char path[1024];
    for (int i = 0; i < count; i++) {
        FileEntry *e = &fl->entries[order[i]];
        if (entry_attr_hidden(p, e)) continue;          // cache/systeme : binaire, jamais un resultat
        if (tree_entry_matches(p, e)) return 1;
        if (e->is_dir) {
            files_path_join(path, sizeof(path), entry_base(fl, order[i], base), e->name);
            TreeDir *t = tree_find(p, path);
            if (t && tree_any_kept(p, t->path, &t->files, t->sorted, t->count)) return 1;
        }
    }
    return 0;
}

// Parcours unique, en deux passes (compter puis remplir) : `out` NULL = on compte seulement.
// `exempt` = on est DANS un dossier qui correspond, donc plus rien n'est filtre en dessous.
static int tree_walk(Pane *p, const char *base, FileList *fl, int *order, int count,
                     int depth, int exempt, int filtering, DispRow *out, int *idx) {
    int emitted = 0;
    char tmp[1024];
    for (int i = 0; i < count; i++) {
        FileEntry *e = &fl->entries[order[i]];
        if (entry_attr_hidden(p, e)) continue;

        files_path_join(tmp, sizeof(tmp), entry_base(fl, order[i], base), e->name);
        TreeDir *t = e->is_dir ? tree_find(p, tmp) : NULL;

        int match = 1, dim = 0;
        if (filtering && !exempt) {
            match = tree_entry_matches(p, e);
            if (!match) {
                // Pas une correspondance : on ne le garde que s'il MENE a l'une d'elles.
                if (!t || !tree_any_kept(p, t->path, &t->files, t->sorted, t->count)) continue;
                dim = 1;
            }
        }

        if (out) {
            DispRow *r = &out[*idx];
            r->e = e; r->depth = depth; r->is_dir = e->is_dir;
            r->expanded = t ? 1 : 0; r->is_header = 0; r->dim = dim;
            int len = (int)strlen(tmp) + 1;
            char *path = arena_push_array(&p->disp_arena, char, len);
            memcpy(path, tmp, (size_t)len);
            r->path = path;
        }
        (*idx)++; emitted++;

        if (t) {
            // Un dossier qui CORRESPOND exempte tout son sous-arbre ; un simple ancetre, non.
            int child_exempt = exempt || (filtering && !dim);
            emitted += tree_walk(p, t->path, &t->files, t->sorted, t->count,
                                 depth + 1, child_exempt, filtering, out, idx);
        }
    }
    return emitted;
}

// Compte, sur l'arbre CONNU (racine + dossiers deplies), les entrees visibles et celles qui
// correspondent. Les compteurs de la barre de statut doivent porter sur la MEME population que
// ce qui est affiche : en vue arbre une correspondance peut etre profonde, la rapporter au seul
// contenu de la racine donnait "0/7" alors qu'un resultat etait bien a l'ecran.
// N'ALLOUE RIEN : compter ne depend pas de l'ordre, on parcourt donc les entrees dans l'ordre
// naturel. La premiere version empruntait p->disp_arena pour un tableau d'indices -- or c'est
// l'arene qui porte p->disp et ses chemins, et cette fonction tourne a chaque frame depuis la
// barre de statut : elle ecrasait l'affichage qu'elle etait censee decrire.
static void tree_count_rec(Pane *p, const char *base, FileList *fl,
                           int *nfold, int *nfil, int *sfold, int *sfil) {
    char path[1024];
    for (int i = 0; i < fl->count; i++) {
        FileEntry *e = &fl->entries[i];
        // Le TOTAL compte tout ce que le dossier contient, elements masques compris : c'est le
        // sens annonce du couple AFFICHES/TOTAL, et c'est ce que fait deja la vue en grille, qui
        // compte sur la liste brute. Ce recomptage-ci ecartait les masques AVANT de totaliser,
        // et les deux vues annoncaient donc des totaux differents pour le meme dossier ("5" ici,
        // "5/7" la-bas) -- l'ecart etant precisement le nombre de fichiers masques, la seule
        // information que le compteur devait donner.
        if (e->is_dir) (*nfold)++; else (*nfil)++;
        // Masque par ses attributs : ni compte comme affiche, ni parcouru. On ne descend pas
        // dans un dossier cache -- il n'est pas deplie, son contenu n'est pas a l'ecran.
        if (entry_attr_hidden(p, e)) continue;
        if (tree_entry_matches(p, e)) { if (e->is_dir) (*sfold)++; else (*sfil)++; }
        if (e->is_dir) {
            files_path_join(path, sizeof(path), entry_base(fl, i, base), e->name);
            TreeDir *t = tree_find(p, path);
            if (t) tree_count_rec(p, t->path, &t->files, nfold, nfil, sfold, sfil);
        }
    }
}

void tree_count_matches(Pane *p, int *nfold, int *nfil, int *sfold, int *sfil) {
    *nfold = *nfil = *sfold = *sfil = 0;
    tree_count_rec(p, p->dir, &p->files, nfold, nfil, sfold, sfil);
}

// (Re)construit p->disp depuis la racine + les dossiers deplies, et active l'affichage par
// `disp`. Appele a chaque pane_build du mode Details (hors recherche).
void tree_flatten(Pane *p) {
    if (!p->disp_arena.base) p->disp_arena = arena_create(64 * 1024 * 1024);
    arena_reset(&p->disp_arena);

    int filtering = (p->filter[0] != 0) || (p->tfilter_shown_n != 0);

    // Racine : p->filtered ne convient pas quand on filtre -- il a deja jete les ancetres, or
    // ce sont eux qui portent le contexte. On repart donc de la liste complete, attributs
    // caches/systeme exclus (eux restent binaires), et on tranche ligne par ligne.
    int *root = p->filtered;
    int  rootn = p->filtered_count;
    if (filtering) {
        root = arena_push_array(&p->disp_arena, int, p->files.count > 0 ? p->files.count : 1);
        rootn = 0;
        for (int i = 0; i < p->files.count; i++)
            if (!entry_attr_hidden(p, &p->files.entries[i])) root[rootn++] = i;
        files_set_dir_order(p->dir_order);
        files_sort_indices(&p->files, root, rootn, p->sort_col, p->sort_desc);
    }

    int probe = 0;
    tree_walk(p, p->dir, &p->files, root, rootn, 0, 0, filtering, NULL, &probe);
    p->disp = arena_push_array(&p->disp_arena, DispRow, probe > 0 ? probe : 1);
    int idx = 0;
    tree_walk(p, p->dir, &p->files, root, rootn, 0, 0, filtering, p->disp, &idx);
    p->disp_count  = idx;
    p->disp_active = 1;

    // Focus demande par chemin (cf. Pane.focus_after) : c'est ici, et seulement ici, qu'on peut
    // le convertir en indice -- les lignes viennent d'etre numerotees.
    if (p->focus_after[0]) {
        for (int i = 0; i < p->disp_count; i++) {
            if (p->disp[i].is_header || !p->disp[i].path) continue;
            if (_stricmp(p->disp[i].path, p->focus_after) == 0) { p->selected = i; p->anchor = i; break; }
        }
        p->focus_after[0] = 0;
    }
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
        files_path_join(tmp, sizeof(tmp), entry_base(&p->files, order[i], p->dir), e->name);
        int len = (int)strlen(tmp) + 1;
        char *path = arena_push_array(&p->disp_arena, char, len);
        memcpy(path, tmp, (size_t)len);
        r->path = path;
    }
    p->disp_count  = idx;
    p->disp_active = 1;
}

// =========================== § Regroupement par type ou par taille ===========================
// Meme forme que la chronologie : des en-tetes repliables, puis les elements de chaque section.
// Mais l'ordre DANS une section reste celui du tri courant -- seule la date imposait le sien.
// Les sections se suivent dans un ordre fixe : les dossiers d'abord, puis les types par ordre
// alphabetique, ou les tailles de la plus petite a la plus grande.

static unsigned grp_hash(const char *s) {   // FNV-1a : l'empreinte d'un libelle de type
    unsigned h = 2166136261u;
    for (; *s; s++) { h ^= (unsigned char)*s; h *= 16777619u; }
    return h;
}

static int grp_type_is_collapsed(const Pane *p, unsigned h) {
    for (int i = 0; i < p->grp_type_ncollapsed; i++) if (p->grp_type_collapsed[i] == h) return 1;
    return 0;
}

void group_header_toggle(Pane *p, int id) {
    if (p->group_date != GROUP_TYPE) {
        if (id >= 0 && id < 32) p->tl_collapsed ^= (1u << id);
        return;
    }
    unsigned h = (unsigned)id;
    for (int i = 0; i < p->grp_type_ncollapsed; i++)
        if (p->grp_type_collapsed[i] == h) {   // replie : on le deplie
            p->grp_type_collapsed[i] = p->grp_type_collapsed[--p->grp_type_ncollapsed];
            return;
        }
    if (p->grp_type_ncollapsed < (int)(sizeof(p->grp_type_collapsed) / sizeof(p->grp_type_collapsed[0])))
        p->grp_type_collapsed[p->grp_type_ncollapsed++] = h;
}

// Tranche de taille d'un fichier : 1 vide, 2 < 16 Ko, 3 < 1 Mo, 4 < 128 Mo, 5 < 1 Go, 6 < 4 Go,
// 7 au-dela ; 0 = les dossiers, a part (leur taille n'est pas toujours calculee).
static const unsigned long long GRP_SIZE_EDGE[] = {
    0ULL, 0ULL, 16ULL << 10, 1ULL << 20, 128ULL << 20, 1ULL << 30, 4ULL << 30 };
static int grp_size_bucket(const FileEntry *e) {
    if (e->is_dir)    return 0;
    if (e->size == 0) return 1;
    for (int b = 2; b <= 6; b++) if (e->size < GRP_SIZE_EDGE[b]) return b;
    return 7;
}

// Une taille de borne, sans decimale inutile : "16 kB", "1 MB".
static void grp_size_text(unsigned long long v, char *out, int cap) {
    files_format_size(v, out, cap);
    char *dot = strstr(out, ".0 ");
    if (dot) memmove(dot, dot + 2, strlen(dot + 2) + 1);
}

static void grp_size_label(int b, const FileEntry *any_dir, char *out, int cap) {
    char lo[32], hi[32];
    if (b == 0) { files_type_label(any_dir, out, cap); return; }
    if (b == 1) { grp_size_text(0, out, cap); return; }
    if (b == 2) { grp_size_text(GRP_SIZE_EDGE[2], hi, sizeof(hi)); snprintf(out, (size_t)cap, "< %s", hi); return; }
    if (b == 7) { grp_size_text(GRP_SIZE_EDGE[6], lo, sizeof(lo)); snprintf(out, (size_t)cap, "\xe2\x89\xa5 %s", lo); return; }
    grp_size_text(GRP_SIZE_EDGE[b - 1], lo, sizeof(lo));
    grp_size_text(GRP_SIZE_EDGE[b], hi, sizeof(hi));
    snprintf(out, (size_t)cap, "%s \xe2\x80\x93 %s", lo, hi);
}

typedef struct { int ei, pos, key; const char *label; } GrpItem;   // key = taille ; label = type
static int grp_cmp_size(const void *a, const void *b) {
    const GrpItem *x = (const GrpItem *)a, *y = (const GrpItem *)b;
    if (x->key != y->key) return x->key < y->key ? -1 : 1;
    return x->pos - y->pos;   // stable : le tri courant tient dans la section
}
static int grp_cmp_type(const void *a, const void *b) {
    const GrpItem *x = (const GrpItem *)a, *y = (const GrpItem *)b;
    if (x->key != y->key) return x->key - y->key;   // 0 = dossiers d'abord
    int c = _stricmp(x->label, y->label);
    return c ? c : x->pos - y->pos;
}

void group_set_mode(Pane *p, int mode) {
    if (mode == p->group_date) return;
    if (p->disp_active && p->selected >= 0 && p->selected < p->disp_count &&
        !p->disp[p->selected].is_header && p->disp[p->selected].path)
        snprintf(p->focus_after, sizeof(p->focus_after), "%s", p->disp[p->selected].path);
    p->tl_collapsed = 0;
    p->grp_type_ncollapsed = 0;
    p->group_date = mode;
}

static void group_flatten_sections(Pane *p);

void group_flatten(Pane *p) {
    if (p->group_date == GROUP_DATE) timeline_flatten(p);
    else                             group_flatten_sections(p);
    // Focus demande par chemin (cf. group_set_mode) : les lignes viennent d'etre numerotees.
    if (p->focus_after[0]) {
        for (int i = 0; i < p->disp_count; i++) {
            if (p->disp[i].is_header || !p->disp[i].path) continue;
            if (_stricmp(p->disp[i].path, p->focus_after) == 0) { p->selected = i; p->anchor = i; break; }
        }
        p->focus_after[0] = 0;
    }
}

static void group_flatten_sections(Pane *p) {
    if (!p->disp_arena.base) p->disp_arena = arena_create(64 * 1024 * 1024);
    arena_reset(&p->disp_arena);

    int n = p->filtered_count, by_type = p->group_date == GROUP_TYPE;
    GrpItem *it = arena_push_array(&p->disp_arena, GrpItem, n > 0 ? n : 1);
    const FileEntry *any_dir = NULL;
    for (int i = 0; i < n; i++) {
        const FileEntry *e = &p->files.entries[p->filtered[i]];
        it[i].ei = p->filtered[i]; it[i].pos = i; it[i].label = NULL;
        if (e->is_dir && !any_dir) any_dir = e;
        if (by_type) {
            char lb[128];
            files_type_label(e, lb, sizeof(lb));
            int len = (int)strlen(lb) + 1;
            char *copy = arena_push_array(&p->disp_arena, char, len);
            memcpy(copy, lb, (size_t)len);
            it[i].label = copy;
            it[i].key = e->is_dir ? 0 : 1;
        } else {
            it[i].key = grp_size_bucket(e);
        }
    }
    qsort(it, (size_t)n, sizeof(GrpItem), by_type ? grp_cmp_type : grp_cmp_size);

    // Au pire une section par element : en-tetes + elements.
    p->disp = arena_push_array(&p->disp_arena, DispRow, 2 * n > 0 ? 2 * n : 1);
    int idx = 0;
    for (int i = 0; i < n; ) {
        int j = i + 1;   // la section : [i, j)
        while (j < n && (by_type ? (it[j].key == it[i].key && _stricmp(it[j].label, it[i].label) == 0)
                                 : it[j].key == it[i].key)) j++;
        char lbl[160], base[128];
        int id, collapsed;
        if (by_type) {
            snprintf(base, sizeof(base), "%s", it[i].label);
            unsigned h = grp_hash(it[i].label);
            id = (int)h;
            collapsed = grp_type_is_collapsed(p, h);
        } else {
            grp_size_label(it[i].key, any_dir, base, sizeof(base));
            id = it[i].key;
            collapsed = (int)((p->tl_collapsed >> id) & 1u);
        }
        snprintf(lbl, sizeof(lbl), "%s (%d)", base, j - i);
        int len = (int)strlen(lbl) + 1;
        char *copy = arena_push_array(&p->disp_arena, char, len);
        memcpy(copy, lbl, (size_t)len);
        DispRow *hr = &p->disp[idx++];
        hr->e = NULL; hr->is_dir = 0; hr->is_header = 1; hr->dim = 0;
        hr->depth = id; hr->expanded = !collapsed; hr->path = copy;
        if (!collapsed)
            for (int k = i; k < j; k++) {
                FileEntry *e = &p->files.entries[it[k].ei];
                DispRow *r = &p->disp[idx++];
                r->e = e; r->depth = 0; r->is_dir = e->is_dir; r->expanded = 0; r->is_header = 0; r->dim = 0;
                char tmp[1024];
                files_path_join(tmp, sizeof(tmp), entry_base(&p->files, it[k].ei, p->dir), e->name);
                int pl = (int)strlen(tmp) + 1;
                char *path = arena_push_array(&p->disp_arena, char, pl);
                memcpy(path, tmp, (size_t)pl);
                r->path = path;
            }
        i = j;
    }
    p->disp_count  = idx;
    p->disp_active = 1;
}
