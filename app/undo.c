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
    // Ce qu'il fallait ajouter pour que le journal puisse se MONTRER (cf. undo.h). Le reste --
    // nature, chemins reels avant/apres -- y etait deja, et deja juste.
    int             failed;  // elements que le shell n'a pas su traiter
    double          when;    // now_ms() a l'enregistrement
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
static int stack_push(UndoStack *s, UndoKind kind, const struct FopMove *pairs, int n, int failed) {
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
    s->v[s->n].failed = failed;
    // GetTickCount64 plutot que now_ms : ce module ne doit rien devoir a main.c -- il est lie
    // seul par le binaire de tests. Les deux comptent les millisecondes depuis le demarrage, et
    // quelques millisecondes d'ecart ne changent rien a un "il y a 2 min". En ULONGLONG puis
    // double : jamais en float, dont la mantisse quantifierait les ms au bout de quelques heures.
    s->v[s->n].when   = (double)GetTickCount64();
    s->n++;
    return 1;
}

void undo_record(UndoKind kind, const struct FopMove *pairs, int n, int failed) {
    if (g_applying) return;   // c'est nous qui l'avons declenchee : cf. g_applying
    if (!stack_push(&g_undo, kind, pairs, n, failed)) return;
    stack_clear(&g_redo);     // une action neuve rend caduque toute reprise
}

// ------------------------------------------------------------------ lecture (cf. undo.h)
// Decoupe un chemin en (dossier, feuille). files_path_up travaille en place sur une copie.
static void split_path(const char *full, char *dir, int dcap, char *leaf, int lcap) {
    if (dir)  dir[0] = 0;
    if (leaf) leaf[0] = 0;
    if (!full || !full[0]) return;
    const char *bs = NULL;
    for (const char *q = full; *q; q++) if (*q == '\\' && q[1]) bs = q;
    if (leaf) snprintf(leaf, (size_t)lcap, "%s", bs ? bs + 1 : full);
    if (dir) {
        if (bs) {
            int len = (int)(bs - full);
            if (len >= dcap) len = dcap - 1;
            memcpy(dir, full, (size_t)len); dir[len] = 0;
        } else snprintf(dir, (size_t)dcap, "%s", full);
    }
}

int undo_history_count(void) { return g_undo.n; }

int undo_history_get(int i, UndoInfo *out) {
    if (!out || i < 0 || i >= g_undo.n) return 0;
    // L'indice 0 est la plus RECENTE : une liste d'historique se lit du plus frais au plus vieux,
    // alors que la pile grandit dans l'autre sens.
    const UndoEntry *e = &g_undo.v[g_undo.n - 1 - i];
    memset(out, 0, sizeof(*out));
    out->kind     = e->kind;
    out->n        = e->n;
    out->failed   = e->failed;
    out->when     = e->when;
    out->undoable = (i == 0);
    if (e->kind == UNDO_ZIP && e->n > 0 && e->pairs) {
        // L'archive est dans `dst` ; `src` n'est que sa sauvegarde, sans interet a montrer.
        split_path(e->pairs[0].dst, out->dir, (int)sizeof(out->dir), out->leaf, (int)sizeof(out->leaf));
        // Deplacement d'une archive a l'AUTRE (une paire qui nomme une seconde archive) : les deux
        // changent, la phrase les nomme toutes les deux -- source dans `leaf`, arrivee dans `leaf2`.
        for (int k = 1; k < e->n; k++)
            if (e->pairs[k].src[0] && e->pairs[k].dst[0]) {
                snprintf(out->leaf2, sizeof(out->leaf2), "%s", out->leaf);
                split_path(e->pairs[k].dst, NULL, 0, out->leaf, (int)sizeof(out->leaf));
                break;
            }
    } else if (e->kind == UNDO_EXTRACT && e->n > 0 && e->pairs) {
        // "Extrait de <archive> -> <dossier d'arrivee>", et le compte des elements poses.
        split_path(e->pairs[0].dst, out->dir, (int)sizeof(out->dir), out->leaf, (int)sizeof(out->leaf));
        out->n = 0;
        for (int k = 1; k < e->n; k++) {
            if (!e->pairs[k].dst[0]) continue;
            if (!out->n) split_path(e->pairs[k].dst, out->dest, (int)sizeof(out->dest), NULL, 0);
            out->n++;
        }
        if (strcmp(out->dest, out->dir) == 0) out->dest[0] = 0;
    } else if (e->n > 0 && e->pairs) {
        split_path(e->pairs[0].src, out->dir,  (int)sizeof(out->dir),  out->leaf,  (int)sizeof(out->leaf));
        char d2[512];
        split_path(e->pairs[0].dst, d2, (int)sizeof(d2), out->leaf2, (int)sizeof(out->leaf2));
        // Le dossier d'arrivee n'a de sens que s'il DIFFERE du depart : un renommage se fait sur
        // place, et afficher "de X vers X" ne dirait rien de plus.
        if (d2[0] && strcmp(d2, out->dir) != 0) snprintf(out->dest, sizeof(out->dest), "%s", d2);
    }
    return 1;
}

void undo_history_dismiss(int i) {
    if (i < 0 || i >= g_undo.n) return;
    int k = g_undo.n - 1 - i;              // l'indice 0 est la plus recente (cf. undo_history_get)
    entry_free(&g_undo.v[k]);
    memmove(&g_undo.v[k], &g_undo.v[k + 1], sizeof(UndoEntry) * (size_t)(g_undo.n - 1 - k));
    g_undo.n--;
    // La pile de retablissement ne veut plus rien dire : elle decrivait une suite d'annulations
    // dont un maillon vient de disparaitre.
    stack_clear(&g_redo);
}

void undo_history_clear(void) { stack_clear(&g_undo); stack_clear(&g_redo); }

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
            //
            // TOUTES les paires, et a REBOURS. Une entree de renommage n'en portait qu'une tant
            // qu'on renommait sur la ligne ; le renommage par lot en pose des dizaines, et
            // n'inverser que la premiere laissait les autres sous leur nouveau nom -- une
            // annulation qui n'annule qu'un sixieme est pire que pas d'annulation du tout. A
            // rebours parce qu'un lot pose ses noms dans l'ordre : les defaire dans l'autre sens
            // libere chaque nom avant qu'un autre ne le reclame.
            // Un ECHANGE ("a" <-> "b") ne se defait pas paire par paire : le premier retour
            // heurterait un nom encore pris. fileops_rename_set passe alors en deux temps.
            {
                struct FopMove *rv = (struct FopMove *)malloc(sizeof(struct FopMove) * (size_t)e->n);
                unsigned char  *ok = (unsigned char *)malloc((size_t)e->n);
                if (rv && ok) {
                    for (int i = 0; i < e->n; i++) {
                        snprintf(rv[i].src, sizeof(rv[i].src), "%s", e->pairs[e->n - 1 - i].dst);
                        snprintf(rv[i].dst, sizeof(rv[i].dst), "%s", e->pairs[e->n - 1 - i].src);
                    }
                    if (fileops_rename_set(rv, e->n, ok, owner) != e->n) keep_for_redo = 0;
                } else keep_for_redo = 0;
                free(rv); free(ok);
            }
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
        case UNDO_ZIP: {
            FopCtx ctx;
            memset(&ctx, 0, sizeof(ctx));
            ctx.pane = -1;
            ctx.no_journal = 1;
            path_parent(e->pairs[0].dst, ctx.dir, sizeof(ctx.dir));
            if (e->pairs[0].src[0]) {
                FopZip *z = fileops_zip_new();
                if (z) {
                    z->restore = 1;
                    snprintf(z->zip, sizeof(z->zip), "%s", e->pairs[0].dst);
                    snprintf(z->backup, sizeof(z->backup), "%s", e->pairs[0].src);
                    fileops_zip(z, owner, &ctx);
                }
            } else {
                // Archive CREEE : elle part a la Corbeille, comme les copies qu'on annule.
                const char *zp = e->pairs[0].dst;
                fileops_delete(&zp, 1, owner, &ctx, NULL, 0);
            }
            if (e->n > 1) {
                // Originaux d'un couper-coller : ils reviennent de la Corbeille. Une paire qui
                // nomme aussi une archive (`dst`) est l'AUTRE archive d'un deplacement d'archive a
                // archive : elle retrouve son ancienne version.
                const char **orig = (const char **)malloc(sizeof(char *) * (size_t)(e->n - 1));
                int no = 0;
                for (int i = 1; i < e->n; i++) {
                    if (e->pairs[i].dst[0] && e->pairs[i].src[0]) {
                        FopZip *z2 = fileops_zip_new();
                        if (z2) {
                            z2->restore = 1;
                            snprintf(z2->zip, sizeof(z2->zip), "%s", e->pairs[i].dst);
                            snprintf(z2->backup, sizeof(z2->backup), "%s", e->pairs[i].src);
                            fileops_zip(z2, owner, &ctx);
                        }
                    } else if (orig && e->pairs[i].src[0]) orig[no++] = e->pairs[i].src;
                }
                if (no) fileops_restore(orig, no, owner, &ctx);
                free(orig);
            }
            keep_for_redo = 0;
            break;
        }
        case UNDO_EXTRACT: {
            FopCtx ctx;
            memset(&ctx, 0, sizeof(ctx));
            ctx.pane = -1;
            ctx.no_journal = 1;
            const char **bin  = (const char **)malloc(sizeof(char *) * (size_t)e->n);
            const char **perm = (const char **)malloc(sizeof(char *) * (size_t)e->n);
            const char **back = (const char **)malloc(sizeof(char *) * (size_t)e->n);
            int nb = 0, np = 0, nr = 0;
            if (bin && perm && back) {
                for (int i = 1; i < e->n; i++) {
                    if (e->pairs[i].dst[0]) {
                        // Un element pose A LA PLACE d'un autre est efface pour de bon : envoye a la
                        // Corbeille, il y serait l'entree la plus RECENTE a ce chemin, et c'est lui
                        // que la restauration ramenerait au lieu de l'original. Rien n'est perdu --
                        // il est toujours dans l'archive (ou dans sa sauvegarde, qui revient).
                        int replaced = 0;
                        for (int k = 1; k < e->n && !replaced; k++)
                            replaced = !e->pairs[k].dst[0] && _stricmp(e->pairs[k].src, e->pairs[i].dst) == 0;
                        if (replaced) perm[np++] = e->pairs[i].dst;
                        else          bin[nb++]  = e->pairs[i].dst;
                    } else if (e->pairs[i].src[0]) back[nr++] = e->pairs[i].src;
                }
                // Dans cet ordre, et le worker les execute en serie : la place doit etre libre
                // avant que les originaux ne reviennent.
                if (nb) { path_parent(bin[0], ctx.dir, sizeof(ctx.dir)); fileops_delete(bin, nb, owner, &ctx, NULL, 0); }
                if (np) { path_parent(perm[0], ctx.dir, sizeof(ctx.dir)); fileops_delete_permanent(perm, np, owner, &ctx, NULL, 0); }
                if (nr) { path_parent(back[0], ctx.dir, sizeof(ctx.dir)); fileops_restore(back, nr, owner, &ctx); }
            }
            free(bin); free(perm); free(back);
            if (e->pairs[0].src[0]) {   // deplacement : l'archive retrouve les elements sortis
                FopZip *z = fileops_zip_new();
                if (z) {
                    z->restore = 1;
                    snprintf(z->zip, sizeof(z->zip), "%s", e->pairs[0].dst);
                    snprintf(z->backup, sizeof(z->backup), "%s", e->pairs[0].src);
                    path_parent(e->pairs[0].dst, ctx.dir, sizeof(ctx.dir));
                    fileops_zip(z, owner, &ctx);
                }
            }
            keep_for_redo = 0;
            break;
        }
        default: keep_for_redo = 0; break;
    }
    g_applying = 0;

    LOG("undo: %s de %d element(s)%s",
        e->kind == UNDO_RENAME ? "renommage" : e->kind == UNDO_MOVE ? "deplacement" :
        e->kind == UNDO_COPY   ? "copie"     : e->kind == UNDO_ZIP  ? "archive"     :
        e->kind == UNDO_EXTRACT ? "extraction" : "suppression",
        e->n, keep_for_redo ? "" : " (sans retablissement)");

    if (keep_for_redo && stack_push(&g_redo, e->kind, e->pairs, e->n, e->failed)) { /* transfere */ }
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
            // Meme raison qu'a l'annulation : un lot porte N paires. Ici dans l'ORDRE, puisqu'on
            // refait ce qui avait ete fait dans cet ordre-la.
            {
                unsigned char *dn = (unsigned char *)malloc((size_t)e->n);
                if (!dn || fileops_rename_set(e->pairs, e->n, dn, owner) != e->n) ok = 0;
                free(dn);
            }
            break;
        case UNDO_MOVE:
            move_back(e->pairs, e->n, 0, owner);   // de src vers dst
            break;
        default: ok = 0; break;
    }
    g_applying = 0;

    LOG("redo: %s de %d element(s)", e->kind == UNDO_RENAME ? "renommage" : "deplacement", e->n);

    if (ok) stack_push(&g_undo, e->kind, e->pairs, e->n, e->failed);
    entry_free(e);
    g_redo.n--;
}
