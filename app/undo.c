// app/undo.c — journal d'annulation. Voir undo.h pour le contrat et ce qui est couvert.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "undo.h"
#include "app.h"        // LOG
#include "fileops.h"
#include "files.h"     // files_path_up : decoupe de chemin deja eprouvee
#include "labelcolor.h" // la couleur d'un element doit revenir avec lui

#define UNDO_DEPTH 32   // au-dela, la plus ancienne s'efface : personne ne remonte 32 gestes

typedef struct {
    UndoKind        kind;
    struct FopMove *pairs;   // src = avant, dst = apres
    unsigned       *colors;  // SUPPRESSION seulement : couleur de chaque element, 0 si aucune
    int             n;
} UndoEntry;

typedef struct {
    UndoEntry v[UNDO_DEPTH];
    int       n;
} UndoStack;

static UndoStack g_undo, g_redo;

// L'annulation soumet elle-meme des operations, qui reviennent par le meme chemin que les
// autres. Sans ce drapeau, l'annulation d'un deplacement s'enregistrerait comme un nouveau
// deplacement a annuler, et Ctrl+Z ferait un aller-retour sans fin.
static int g_applying = 0;

// ------------------------------------------------------------------ piles
static void entry_free(UndoEntry *e) {
    free(e->pairs);
    free(e->colors);
    e->pairs = NULL; e->colors = NULL; e->n = 0; e->kind = UNDO_NONE;
}

static void stack_clear(UndoStack *s) {
    for (int i = 0; i < s->n; i++) entry_free(&s->v[i]);
    s->n = 0;
}

// Empile une COPIE des paires. Renvoie 0 si l'allocation echoue -- auquel cas on n'empile
// rien plutot que d'empiler une entree a moitie remplie, qui annulerait de travers.
static int stack_push(UndoStack *s, UndoKind kind, const struct FopMove *pairs, int n) {
    if (n <= 0 || !pairs) return 0;
    struct FopMove *cp = (struct FopMove *)malloc(sizeof(struct FopMove) * (size_t)n);
    if (!cp) return 0;
    memcpy(cp, pairs, sizeof(struct FopMove) * (size_t)n);

    if (s->n == UNDO_DEPTH) {                 // la plus ancienne cede sa place
        entry_free(&s->v[0]);
        memmove(&s->v[0], &s->v[1], sizeof(UndoEntry) * (UNDO_DEPTH - 1));
        s->n--;
    }
    // Couleurs : relevees MAINTENANT, tant qu'elles existent. Le re-scan qui suit la
    // suppression elaguera celles des elements disparus, et il sera trop tard pour les lire.
    unsigned *cols = NULL;
    if (kind == UNDO_DELETE) {
        cols = (unsigned *)calloc((size_t)n, sizeof(unsigned));
        if (cols) for (int i = 0; i < n; i++) cols[i] = labelcolor_get(pairs[i].src);
    }

    s->v[s->n].kind   = kind;
    s->v[s->n].pairs  = cp;
    s->v[s->n].colors = cols;
    s->v[s->n].n      = n;
    s->n++;
    return 1;
}

void undo_record(UndoKind kind, const struct FopMove *pairs, int n) {
    if (g_applying) return;   // c'est nous qui l'avons declenchee : cf. g_applying
    if (!stack_push(&g_undo, kind, pairs, n)) return;
    stack_clear(&g_redo);     // une action neuve rend caduque toute reprise
}

void undo_reset(void) { stack_clear(&g_undo); stack_clear(&g_redo); }

int undo_available(void) { return g_undo.n > 0; }
int redo_available(void) { return g_redo.n > 0; }

// ------------------------------------------------------------------ couleurs en attente
// Reposees seulement quand la restauration a rendu les fichiers : avant, le re-scan les
// elaguerait de nouveau, puisqu'il ne trouverait toujours rien a ces chemins-la.
typedef struct { char path[1024]; unsigned argb; } PendingColor;
static PendingColor *g_pend;
static int           g_pend_n;

void undo_restore_colors(void) {
    for (int i = 0; i < g_pend_n; i++)
        if (g_pend[i].argb) labelcolor_set(g_pend[i].path, g_pend[i].argb);
    free(g_pend);
    g_pend = NULL; g_pend_n = 0;
}

// ------------------------------------------------------------------ decoupage de chemins
// Dossier parent d'un chemin. files_path_up sait deja le faire, s'arrete a la racine et est
// couvert par les tests : le refaire ici serait une deuxieme regle a maintenir juste.
static void path_parent(const char *path, char *out, int cap) {
    snprintf(out, (size_t)cap, "%s", path);
    files_path_up(out);
}

static const char *path_leaf(const char *path) {
    const char *leaf = path;
    for (const char *p = path; *p; p++) if ((*p == '\\' || *p == '/') && p[1]) leaf = p + 1;
    return leaf;
}

// ------------------------------------------------------------------ execution
// Ramene chaque `from[i]` a l'emplacement exact de `to[i]`. Les elements sont regroupes par
// dossier d'arrivee : un deplacement part presque toujours d'un seul dossier, donc une seule
// operation shell -- et jamais une par fichier, ce qui ouvrirait autant de boites de
// progression qu'il y a d'elements.
static void move_back(const struct FopMove *pairs, int n, int from_dst, HWND owner) {
    unsigned char *done = (unsigned char *)calloc((size_t)n, 1);
    const char   **src  = (const char **)malloc(sizeof(char *) * (size_t)n);
    const char   **name = (const char **)malloc(sizeof(char *) * (size_t)n);
    if (!done || !src || !name) { free(done); free(src); free(name); return; }

    for (int i = 0; i < n; i++) {
        if (done[i]) continue;
        const char *target_i = from_dst ? pairs[i].src : pairs[i].dst;
        char dir[1024];
        path_parent(target_i, dir, sizeof(dir));

        int k = 0;
        for (int j = i; j < n; j++) {
            if (done[j]) continue;
            const char *target_j = from_dst ? pairs[j].src : pairs[j].dst;
            char dj[1024];
            path_parent(target_j, dj, sizeof(dj));
            if (_stricmp(dj, dir) != 0) continue;
            src[k]  = from_dst ? pairs[j].dst : pairs[j].src;
            name[k] = path_leaf(target_j);
            k++;
            done[j] = 1;
        }
        if (k > 0) {
            FopCtx ctx;
            memset(&ctx, 0, sizeof(ctx));
            snprintf(ctx.dir, sizeof(ctx.dir), "%s", dir);
            // Sans ce drapeau, ce deplacement-ci reviendrait s'inscrire au journal comme une
            // action neuve : elle viderait la pile de retablissement (Ctrl+Y sans effet) et
            // deux Ctrl+Z de suite feraient l'aller-retour indefiniment.
            ctx.no_journal = 1;
            fileops_move_named(src, name, k, dir, owner, &ctx);
        }
    }
    free(done); free(src); free(name);
}

void undo_apply(HWND owner) {
    if (g_undo.n <= 0) return;
    UndoEntry *e = &g_undo.v[g_undo.n - 1];

    g_applying = 1;
    int keep_for_redo = 1;
    switch (e->kind) {
        case UNDO_RENAME:
            // Synchrone : un renommage est instantane, et le passer au worker ne ferait
            // qu'ajouter un aller-retour avant de pouvoir rafraichir.
            if (!fileops_rename(e->pairs[0].dst, e->pairs[0].src, owner)) keep_for_redo = 0;
            break;
        case UNDO_MOVE:
            move_back(e->pairs, e->n, 1, owner);   // de dst vers src
            break;
        case UNDO_COPY: {
            // Les copies creees repartent a la CORBEILLE (fileops_delete), jamais en
            // suppression definitive : une annulation ne doit pas etre plus destructrice que
            // ce qu'elle annule.
            const char **dst = (const char **)malloc(sizeof(char *) * (size_t)e->n);
            if (dst) {
                for (int i = 0; i < e->n; i++) dst[i] = e->pairs[i].dst;
                FopCtx ctx;
                memset(&ctx, 0, sizeof(ctx));
                path_parent(e->pairs[0].dst, ctx.dir, sizeof(ctx.dir));
                ctx.no_journal = 1;
                fileops_delete(dst, e->n, owner, &ctx, NULL, 0);
                free(dst);
            }
            keep_for_redo = 0;   // cf. undo.h : refaire une copie ne redonne pas les memes noms
            break;
        }
        case UNDO_DELETE: {
            // `src` porte le chemin d'AVANT suppression : c'est la seule cle qui permet de
            // retrouver l'element dans la corbeille, ou il ne porte plus son nom.
            // Les couleurs partent en attente : elles seront reposees quand les fichiers
            // seront revenus (cf. undo_restore_colors).
            free(g_pend);
            g_pend = NULL; g_pend_n = 0;
            if (e->colors) {
                g_pend = (PendingColor *)calloc((size_t)e->n, sizeof(PendingColor));
                if (g_pend) {
                    for (int i = 0; i < e->n; i++) {
                        snprintf(g_pend[i].path, sizeof(g_pend[i].path), "%s", e->pairs[i].src);
                        g_pend[i].argb = e->colors[i];
                    }
                    g_pend_n = e->n;
                }
            }
            const char **orig = (const char **)malloc(sizeof(char *) * (size_t)e->n);
            if (orig) {
                for (int i = 0; i < e->n; i++) orig[i] = e->pairs[i].src;
                FopCtx ctx;
                memset(&ctx, 0, sizeof(ctx));
                path_parent(e->pairs[0].src, ctx.dir, sizeof(ctx.dir));
                ctx.no_journal = 1;
                fileops_restore(orig, e->n, owner, &ctx);
                free(orig);
            }
            keep_for_redo = 0;   // cf. undo.h : resupprimer creerait une autre entree
            break;
        }
        default: keep_for_redo = 0; break;
    }
    g_applying = 0;

    LOG("undo: %s de %d element(s)%s",
        e->kind == UNDO_RENAME ? "renommage" : e->kind == UNDO_MOVE ? "deplacement" :
        e->kind == UNDO_COPY   ? "copie"     : "suppression",
        e->n, keep_for_redo ? "" : " (sans retablissement)");

    if (keep_for_redo && stack_push(&g_redo, e->kind, e->pairs, e->n)) { /* transfere */ }
    entry_free(e);
    g_undo.n--;
}

void redo_apply(HWND owner) {
    if (g_redo.n <= 0) return;
    UndoEntry *e = &g_redo.v[g_redo.n - 1];

    g_applying = 1;
    int ok = 1;
    switch (e->kind) {
        case UNDO_RENAME:
            ok = fileops_rename(e->pairs[0].src, e->pairs[0].dst, owner);
            break;
        case UNDO_MOVE:
            move_back(e->pairs, e->n, 0, owner);   // de src vers dst
            break;
        default: ok = 0; break;
    }
    g_applying = 0;

    LOG("redo: %s de %d element(s)", e->kind == UNDO_RENAME ? "renommage" : "deplacement", e->n);

    if (ok) stack_push(&g_undo, e->kind, e->pairs, e->n);
    entry_free(e);
    g_redo.n--;
}
