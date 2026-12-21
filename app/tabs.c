// app/tabs.c — onglets + arbre de panneaux (layout) : primitives. Extrait de main.c (VERBATIM).
// Voir tabs.h pour le modele (pool d'onglets a indices stables + arbre NODE_LEAF/NODE_SPLIT).

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlobj.h>     // SHGetKnownFolderPath (dossier personnel du nouvel onglet)
#include <string.h>
#include <stdio.h>
#include "tabs.h"
#include "app.h"
#include "ui_state.h"   // g_rename_active
#include "scan.h"       // reset_view_to_all, kick_scan, g_mailbox, g_mailbox_lock
#include "tree.h"       // tree_free_all
#include "search.h"     // g_search_cur_gen, search_shared_wait_then_free
#include "menu.h"       // g_menu_open
#include "i18n.h"       // tr, STR_SIDEBAR_DRIVES
#include "places.h"     // THISPC_PATH
#include "binview.h"    // BIN_PATH : la corbeille aussi
#include "collections.h" // une collection porte son nom sur son onglet
#include "files.h"      // files_path_hint : ce qui distingue deux onglets homonymes
#include "arena.h"
#include "mtp.h"        // un telephone porte son nom, pas son adresse ::mtp:
#include "commands.h"   // CMDA_TAB_* (tabs_run_pending)

static void tab_closed_push(int idx);   // historique des fermetures (bas du fichier)
static int  s_closed_mute = 0;          // 1 = l'onglet ne se ferme pas, il part ailleurs

// Libelle d'un onglet = dernier segment du chemin ("C:\Projets" -> "Projets", "C:\" -> "C:").
void tab_label(const char *dir, char *out, int cap) {
    if (strcmp(dir, THISPC_PATH) == 0) { snprintf(out, (size_t)cap, "%s", tr(STR_SIDEBAR_DRIVES)); return; }
    // Une collection porte SON nom sur l'onglet. Sans ca, l'onglet afficherait son adresse
    // interne ("::col:1") -- une chaine que l'utilisateur n'a jamais choisie et qui ne lui dit
    // rien de ce qu'il regarde.
    {   int cid = col_path_id(dir);
        if (cid >= 0) { snprintf(out, (size_t)cap, "%s", col_name(cid)); return; } }
    if (strcmp(dir, BIN_PATH) == 0) { snprintf(out, (size_t)cap, "%s", tr(STR_FOLDER_RECYCLEBIN)); return; }
    if (mtp_label(dir, out, cap)) return;            // racine d'un telephone -> son nom
    if (places_drive_label(dir, out, cap)) return;   // racine de lecteur -> "Disque local (C:)"
    if (places_known_label(dir, out, cap)) return;   // dossier connu -> son nom dans la langue ("Telechargements")
    int len = (int)strlen(dir);
    while (len > 0 && dir[len - 1] == '\\') len--;          // ignore le backslash final
    int start = len;
    while (start > 0 && dir[start - 1] != '\\') start--;
    int n = len - start;
    if (n <= 0) { snprintf(out, (size_t)cap, "%s", dir); return; }
    if (n > cap - 1) n = cap - 1;
    memcpy(out, dir + start, (size_t)n);
    out[n] = 0;
}

// Deux chemins designent-ils le meme dossier ? Casse ignoree, '\' final ignore.
static int same_dir(const char *a, const char *b) {
    size_t la = strlen(a), lb = strlen(b);
    while (la > 3 && (a[la - 1] == '\\' || a[la - 1] == '/')) la--;
    while (lb > 3 && (b[lb - 1] == '\\' || b[lb - 1] == '/')) lb--;
    return la == lb && _strnicmp(a, b, la) == 0;
}

// Precision d'un onglet HOMONYME. Plusieurs onglets ouverts sur des dossiers differents qui
// portent le meme nom -- "output" dans quatre projets -- sont indiscernables : le nom ne montre
// que la feuille, et ce qui les distingue est plus haut dans le chemin. On cherche parmi TOUS les
// onglets ouverts, tous panneaux confondus (la confusion ne s'arrete pas a une barre d'onglets),
// et on rend le plus proche dossier parent qui distingue celui-ci des autres. Un onglet sans
// homonyme n'a pas de precision : son nom reste court.
//
// Seuls les vrais chemins sont concernes : une adresse "::" (Ce PC, collection, corbeille) porte
// un nom choisi, pas une feuille de chemin. Deux onglets sur le MEME dossier n'ont rien a
// distinguer et ne s'en precisent pas l'un l'autre.
const char *tab_custom_name(int idx) {
    if (idx < 0 || idx >= MAX_TABS || !g_tab_used[idx]) return NULL;
    const Pane *p = &g_tabs[idx];
    if (!p->tab_name[0] || !p->tab_name_root[0]) return NULL;
    return files_path_within(p->dir, p->tab_name_root) ? p->tab_name : NULL;
}

void tab_display_label(int idx, char *out, int cap) {
    if (!out || cap <= 0) return;
    out[0] = 0;
    if (idx < 0 || idx >= MAX_TABS || !g_tab_used[idx]) return;
    const char *nm = tab_custom_name(idx);
    if (nm) snprintf(out, (size_t)cap, "%s", nm);
    else    tab_label(g_tabs[idx].dir, out, cap);
}

void tab_set_name(int idx, const char *name) {
    if (idx < 0 || idx >= MAX_TABS || !g_tab_used[idx]) return;
    Pane *p = &g_tabs[idx];
    // Espaces de tete et de fin retires : un nom fait de blancs n'est pas un nom.
    while (name && (*name == ' ' || *name == '\t')) name++;
    char nm[128];
    snprintf(nm, sizeof(nm), "%s", name ? name : "");
    size_t n = strlen(nm);
    while (n > 0 && (nm[n - 1] == ' ' || nm[n - 1] == '\t')) nm[--n] = 0;
    char autolbl[80];
    tab_label(p->dir, autolbl, sizeof(autolbl));
    if (!nm[0] || strcmp(nm, autolbl) == 0) { p->tab_name[0] = 0; p->tab_name_root[0] = 0; return; }
    snprintf(p->tab_name, sizeof(p->tab_name), "%s", nm);
    snprintf(p->tab_name_root, sizeof(p->tab_name_root), "%s", p->dir);
}

int tab_label_hint(int idx, char *hint, int cap) {
    if (!hint || cap <= 0) return 0;
    hint[0] = 0;
    if (idx < 0 || idx >= MAX_TABS || !g_tab_used[idx]) return 0;
    // Un onglet NOMME se distingue deja par son nom : pas de precision.
    if (tab_custom_name(idx)) return 0;
    const char *dir = g_tabs[idx].dir;
    if (!dir[0] || (dir[0] == ':' && dir[1] == ':')) return 0;
    char lbl[80];
    tab_label(dir, lbl, sizeof(lbl));
    const char *others[MAX_TABS];
    int n = 0;
    for (int j = 0; j < MAX_TABS; j++) {
        if (j == idx || !g_tab_used[j] || tab_custom_name(j)) continue;   // nomme : pas un homonyme
        const char *dj = g_tabs[j].dir;
        if (!dj[0] || (dj[0] == ':' && dj[1] == ':') || same_dir(dir, dj)) continue;
        char lj[80];
        tab_label(dj, lj, sizeof(lj));
        if (_stricmp(lj, lbl) == 0) others[n++] = dj;
    }
    return n > 0 && files_path_hint(dir, others, n, hint, cap);
}

void tab_label_full(int idx, char *out, int cap) {
    if (!out || cap <= 0) return;
    out[0] = 0;
    if (idx < 0 || idx >= MAX_TABS || !g_tab_used[idx]) return;
    char lbl[128], hint[80];
    tab_display_label(idx, lbl, sizeof(lbl));
    if (tab_label_hint(idx, hint, sizeof(hint))) snprintf(out, (size_t)cap, "%s \xC2\xB7 %s", lbl, hint);
    else                                         snprintf(out, (size_t)cap, "%s", lbl);
}

// === Onglets : pool a indices stables ===

// Reserve un onglet du pool sur `dir` et lance son scan. Renvoie son index (stable),
// ou -1 si le pool est plein. `dir` ne doit pas aliaser un g_tabs[].dir.
int tab_alloc(const char *dir) {   // non-static : utilise par settings.c (extern dans app.h)
    int ni = -1;
    for (int i = 0; i < MAX_TABS; i++) if (!g_tab_used[i]) { ni = i; break; }
    if (ni < 0) return -1;
    g_tab_used[ni] = 1;
    Pane *np = &g_tabs[ni];
    memset(np, 0, sizeof(*np));
    np->data_arena = arena_create(1 * 1024 * 1024);
    snprintf(np->dir, sizeof(np->dir), "%s", dir);
    reset_view_to_all(np);
    kick_scan(np, ni, dir);      // scan tague pane = ni
    return ni;
}

// Libere un onglet du pool (dossier + scan en attente). L'index redevient disponible.
void tab_free(int idx) {
    if (idx < 0 || idx >= MAX_TABS || !g_tab_used[idx]) return;
    // Invalide tout worker de recherche en cours pour ce panneau (il jettera ses lots).
    InterlockedExchange(&g_search_cur_gen[idx], (LONG)(g_tabs[idx].search_gen + 1));
    tree_free_all(&g_tabs[idx]);
    miller_free_all(&g_tabs[idx]);
    prunegate_free(&g_tabs[idx].prune_gate);
    if (g_tabs[idx].disp_arena.base)     arena_destroy(&g_tabs[idx].disp_arena);
    arena_destroy(&g_tabs[idx].data_arena);
    if (g_tabs[idx].str_arena.base)      arena_destroy(&g_tabs[idx].str_arena);
    // Si une recherche est en vol, attendre que les workers s'arretent (ils voient le
    // gen bumpe juste avant et abortent au prochain check).
    if (g_tabs[idx].search_shared) {
        search_shared_wait_then_free(g_tabs[idx].search_shared);
        g_tabs[idx].search_shared = NULL;
    }
    if (g_tabs[idx].search_arena_e.base)      arena_destroy(&g_tabs[idx].search_arena_e);
    if (g_tabs[idx].search_arena_r.base)      arena_destroy(&g_tabs[idx].search_arena_r);
    if (g_tabs[idx].search_arena_kp.base)     arena_destroy(&g_tabs[idx].search_arena_kp);
    if (g_tabs[idx].search_arena_sorted.base) arena_destroy(&g_tabs[idx].search_arena_sorted);
    if (g_tabs[idx].search_arena_f.base)      arena_destroy(&g_tabs[idx].search_arena_f);
    if (g_tabs[idx].search_arena_fp.base)     arena_destroy(&g_tabs[idx].search_arena_fp);
    for (int i = 0; i < g_tabs[idx].search_worker_arenas_count; i++) {
        if (g_tabs[idx].search_worker_arenas[i].base)
            arena_destroy(&g_tabs[idx].search_worker_arenas[i]);
    }
    EnterCriticalSection(&g_mailbox_lock);
    if (g_mailbox[idx].full) {
        arena_destroy(&g_mailbox[idx].arena);
        arena_destroy(&g_mailbox[idx].arena_s);
        g_mailbox[idx].full = 0;
    }
    LeaveCriticalSection(&g_mailbox_lock);
    g_tab_used[idx] = 0;
}

// === Arbre de panneaux : primitives ===

PaneNode *node_alloc(void) {   // non-static : extern dans app.h (utilise par settings.c)
    for (int i = 0; i < MAX_NODES; i++)
        if (!g_nodes[i].used) {
            PaneNode *n = &g_nodes[i];
            *n = (PaneNode){0};
            n->used  = 1;
            n->ratio = 0.5f;
            n->nseen = -1;      // barre jamais dessinee : ses onglets ne sont pas "neufs"
            n->grow_tab = -1;
            return n;
        }
    return NULL;
}
void node_free(PaneNode *n) { if (n) n->used = 0; }   // non-static : extern dans app.h

// Feuille la plus a gauche/haut d'un sous-arbre (focus de repli apres fermeture).
PaneNode *leftmost_leaf(PaneNode *n) {   // non-static : extern dans app.h
    while (n && n->kind == NODE_SPLIT) n = n->a;
    return n;
}

// Feuille qui CONTIENT l'onglet `tab` (dans sa liste), ou NULL (au plus une).
PaneNode *leaf_with_tab(PaneNode *n, int tab) {
    if (!n) return NULL;
    if (n->kind == NODE_LEAF) {
        for (int i = 0; i < n->ntabs; i++) if (n->tabs[i] == tab) return n;
        return NULL;
    }
    PaneNode *r = leaf_with_tab(n->a, tab);
    return r ? r : leaf_with_tab(n->b, tab);
}

// Feuille dont le rectangle (calcule a la derniere frame) contient (mx,my).
PaneNode *leaf_at(PaneNode *n, int mx, int my) {
    if (!n) return NULL;
    if (n->kind == NODE_LEAF)
        return (mx >= n->x && mx < n->x + n->w && my >= n->y && my < n->y + n->h) ? n : NULL;
    PaneNode *r = leaf_at(n->a, mx, my);
    return r ? r : leaf_at(n->b, mx, my);
}

// Feuille dont la barre d'onglets (en haut, hauteur LEAF_TAB_H) contient (mx,my).
PaneNode *leaf_strip_at(PaneNode *n, int mx, int my) {
    if (!n) return NULL;
    if (n->kind == NODE_LEAF)
        return (mx >= n->hx && mx < n->x + n->w && my >= n->y && my < n->y + LEAF_TAB_H) ? n : NULL;
    PaneNode *r = leaf_strip_at(n->a, mx, my);
    return r ? r : leaf_strip_at(n->b, mx, my);
}

// Noeud split dont le separateur contient (mx,my), ou NULL.
PaneNode *divider_at(PaneNode *n, int mx, int my) {
    if (!n || n->kind != NODE_SPLIT) return NULL;
    float dx, dy, dw, dh;
    if (n->dir == SPLIT_V) { dx = n->a->x + n->a->w; dy = n->y; dw = DIV_W; dh = n->h; }
    else                   { dx = n->x; dy = n->a->y + n->a->h; dw = n->w; dh = DIV_W; }
    if (mx >= dx && mx < dx + dw && my >= dy && my < dy + dh) return n;
    PaneNode *r = divider_at(n->a, mx, my);
    return r ? r : divider_at(n->b, mx, my);
}

// Donne le focus a une feuille : P pointe sur son onglet actif.
// --- Panneau encore vivant ? ---------------------------------------------------------------
// Les noeuds viennent d'un POOL FIXE : node_free ne rend rien au systeme, il se contente
// d'eteindre `used`. Un pointeur vers un panneau ferme reste donc LISIBLE, avec ses anciennes
// valeurs -- ntabs, kind, parent pointent encore quelque part. Les gardes du genre
// `pos < leaf->ntabs` passent donc allegrement sur un panneau deja ferme, et l'operation
// s'applique a des indices d'onglets qui ont pu etre reattribues entre-temps.
//
// Or une douzaine de globales gardent un PaneNode* d'une frame a l'autre (fermeture d'onglet,
// duplication, menu d'onglets, glissement de separateur, spring du glisser-deposer...). Il
// suffit que deux demandes tombent dans la meme frame et que la premiere ferme le panneau que
// la seconde vise. Le garde etait pose sur UN seul site d'appel ; il l'est desormais dans les
// primitives, donc pour tout appelant present et a venir.
static int leaf_alive(const PaneNode *n) { return n && n->used; }

void focus_leaf_set(PaneNode *leaf) {
    if (!leaf_alive(leaf) || leaf->kind != NODE_LEAF || leaf->ntabs == 0) return;
    if (g_focus_leaf && g_focus_leaf != leaf) g_prev_leaf = g_focus_leaf;   // cible "autre panneau"
    if (leaf->active < 0 || leaf->active >= leaf->ntabs) leaf->active = 0;
    g_focus_leaf = leaf;
    g_active = leaf->tabs[leaf->active];
    P = &g_tabs[g_active];
    g_rename_active = 0;          // pas de renommage qui traine d'un panneau a l'autre
    g_menu_open = 0;
}

// Transforme `leaf` en SPLIT : un enfant `keep` herite de TOUS les onglets actuels de
// leaf, l'autre `fresh` ne contient que `one_tab`. `new_first` place fresh en a.
// Renvoie la nouvelle feuille `fresh` (ou NULL si plus de noeuds).
PaneNode *leaf_split_into(PaneNode *leaf, SplitDir dir, int new_first, int one_tab) {
    if (!leaf_alive(leaf) || leaf->kind != NODE_LEAF) return NULL;
    PaneNode *keep  = node_alloc();
    PaneNode *fresh = node_alloc();
    if (!keep || !fresh) { node_free(keep); node_free(fresh); return NULL; }
    *keep = *leaf;                       // herite des onglets (tabs/ntabs/active)
    keep->kind = NODE_LEAF; keep->parent = leaf; keep->a = keep->b = NULL;
    fresh->kind = NODE_LEAF; fresh->parent = leaf;
    fresh->ntabs = 1; fresh->tabs[0] = one_tab; fresh->active = 0;
    leaf->kind = NODE_SPLIT; leaf->dir = dir; leaf->ratio = 0.5f;
    leaf->a = new_first ? fresh : keep;
    leaf->b = new_first ? keep  : fresh;
    // Le focus pointait peut-etre sur `leaf` (devenu split) : on le recale sur keep.
    if (g_focus_leaf == leaf) g_focus_leaf = keep;
    return fresh;
}

// Ferme un panneau : son frere prend la place du parent. TOUS ses onglets sont
// liberes. Ne fait rien si c'est l'unique panneau.
void leaf_close(PaneNode *leaf) {
    if (!leaf_alive(leaf) || leaf->kind != NODE_LEAF) return;
    PaneNode *parent = leaf->parent;
    if (!parent) return;                       // racine = seul panneau : on ne ferme pas
    for (int i = 0; i < leaf->ntabs; i++) { tab_closed_push(leaf->tabs[i]); tab_free(leaf->tabs[i]); }
    PaneNode *sib = (parent->a == leaf) ? parent->b : parent->a;
    PaneNode *gp  = parent->parent;
    sib->parent = gp;
    if (!gp)                  g_root = sib;
    else if (gp->a == parent) gp->a = sib;
    else                      gp->b = sib;
    int was_focus = (g_focus_leaf == leaf);
    node_free(leaf);
    node_free(parent);
    if (was_focus) focus_leaf_set(leftmost_leaf(g_root));
}

// Sort une FEUILLE de l'arbre sans rien liberer (ni le noeud, ni ses onglets) : son
// frere prend la place du parent. Sert a RELOCALISER un panneau entier (drag de panneau).
void detach_leaf_keep(PaneNode *leaf) {
    PaneNode *parent = leaf->parent;
    if (!parent) return;                       // racine : rien a detacher
    PaneNode *sib = (parent->a == leaf) ? parent->b : parent->a;
    PaneNode *gp  = parent->parent;
    sib->parent = gp;
    if (!gp)                  g_root = sib;
    else if (gp->a == parent) gp->a = sib;
    else                      gp->b = sib;
    node_free(parent);
    leaf->parent = NULL; leaf->a = leaf->b = NULL;   // orpheline, prete a etre reinseree
}

// Retire l'onglet (index pool) de `leaf` SANS le liberer (deplacement). Si la feuille
// devient vide, on la ferme (ses onglets restants etant nuls, rien n'est libere).
void leaf_detach_tab(PaneNode *leaf, int tab) {
    if (!leaf_alive(leaf)) return;
    int pos = -1;
    for (int i = 0; i < leaf->ntabs; i++) if (leaf->tabs[i] == tab) { pos = i; break; }
    if (pos < 0) return;
    for (int k = pos; k < leaf->ntabs - 1; k++) leaf->tabs[k] = leaf->tabs[k + 1];
    leaf->ntabs--;
    if (leaf->active >= leaf->ntabs) leaf->active = leaf->ntabs > 0 ? leaf->ntabs - 1 : 0;
    else if (leaf->active > pos)     leaf->active--;
    if (leaf->ntabs == 0 && leaf->parent) leaf_close(leaf);   // vide -> ferme (rien a liberer)
}

// Scinde la feuille focus en ouvrant un NOUVEL onglet (clone du dossier courant) dans
// la nouvelle moitie. (F6 = vertical, Maj+F6 = horizontal, bouton split.)
void focus_split(SplitDir dir) {
    if (!g_focus_leaf) return;
    char start[1024];
    snprintf(start, sizeof(start), "%s", P->dir);
    int nt = tab_alloc(start);
    if (nt < 0) return;
    PaneNode *fresh = leaf_split_into(g_focus_leaf, dir, 0, nt);
    if (!fresh) { tab_free(nt); return; }
    focus_leaf_set(fresh);
}

// Ouvre un nouvel onglet (clone du dossier de l'onglet actif) dans le panneau `leaf`.
// Dossier d'ouverture d'un NOUVEL onglet, selon le reglage "Nouvel onglet affiche" :
// 0 = le dossier courant (clone), 1 = le dossier personnel, 2 = "Ce PC".
// Repli sur le dossier courant si le dossier personnel est introuvable.
void newtab_start_dir(const char *current, char *out, int cap) {
    if (g_newtab_show == 2) { snprintf(out, (size_t)cap, "%s", THISPC_PATH); return; }
    if (g_newtab_show == 1) {
        wchar_t *w = NULL;
        if (SHGetKnownFolderPath(&FOLDERID_Profile, 0, NULL, &w) == S_OK && w) {
            int ok = WideCharToMultiByte(CP_UTF8, 0, w, -1, out, cap, NULL, NULL) > 0;
            CoTaskMemFree(w);
            if (ok) return;
        }
    }
    snprintf(out, (size_t)cap, "%s", current ? current : "");
}

void leaf_new_tab(PaneNode *leaf) {
    if (!leaf_alive(leaf) || leaf->kind != NODE_LEAF || leaf->ntabs >= MAX_TABS) return;
    char start[1024];
    newtab_start_dir(g_tabs[leaf->tabs[leaf->active]].dir, start, (int)sizeof(start));
    int nt = tab_alloc(start);
    if (nt < 0) return;
    leaf->tabs[leaf->ntabs++] = nt;
    leaf->active = leaf->ntabs - 1;
    focus_leaf_set(leaf);
}

void leaf_new_tab_bg(PaneNode *leaf, const char *dir) {
    if (!leaf_alive(leaf) || leaf->kind != NODE_LEAF || leaf->ntabs >= MAX_TABS) return;
    if (!dir || !dir[0]) return;
    // Copie locale : tab_alloc interdit qu'on lui passe un g_tabs[].dir, et l'appelant tient
    // souvent un chemin bati dans l'arene de frame.
    char start[1024];
    snprintf(start, sizeof(start), "%s", dir);
    int nt = tab_alloc(start);
    if (nt < 0) return;
    leaf->tabs[leaf->ntabs++] = nt;
    // `active` et le focus ne bougent pas : c'est toute la difference avec leaf_new_tab.
}

// Active l'onglet en position `pos` du panneau `leaf` (et lui donne le focus).
void leaf_activate_tab(PaneNode *leaf, int pos) {
    if (!leaf_alive(leaf) || pos < 0 || pos >= leaf->ntabs) return;
    leaf->active = pos;
    focus_leaf_set(leaf);
}

// Ferme l'onglet en position `pos` du panneau `leaf`. Si c'etait son dernier onglet,
// on ferme le panneau (sauf si c'est l'unique panneau : on le garde alors).
void leaf_close_tab(PaneNode *leaf, int pos) {
    if (!leaf_alive(leaf) || pos < 0 || pos >= leaf->ntabs) return;
    if (leaf->ntabs == 1) {
        if (leaf->parent) leaf_close(leaf);                 // dernier onglet d'un panneau non-unique
        else PostMessageA(g_hwnd, WM_CLOSE, 0, 0);          // dernier onglet du dernier panneau -> quitter
        return;
    }
    int idx = leaf->tabs[pos];
    tab_closed_push(idx);
    tab_free(idx);
    for (int k = pos; k < leaf->ntabs - 1; k++) leaf->tabs[k] = leaf->tabs[k + 1];
    leaf->ntabs--;
    if (leaf->active >= leaf->ntabs) leaf->active = leaf->ntabs - 1;
    else if (leaf->active > pos)     leaf->active--;
    if (g_focus_leaf == leaf) focus_leaf_set(leaf);   // recale g_active/P
}

// Renvoie le panneau (Pane) sous la souris, sinon le panneau focus.
Pane *pane_at(int mx, int my) {
    PaneNode *lf = leaf_at(g_root, mx, my);
    return (lf && lf->ntabs > 0) ? &g_tabs[lf->tabs[lf->active]] : P;
}

// =============================== Onglets fermes recemment ===============================
static ClosedTab s_closed[TAB_CLOSED_MAX];   // du plus ancien au plus recent
static int       s_closed_n = 0;

static void tab_closed_push(int idx) {
    if (s_closed_mute || idx < 0 || idx >= MAX_TABS || !g_tab_used[idx] || !g_tabs[idx].dir[0]) return;
    if (s_closed_n == TAB_CLOSED_MAX) {   // pleine : le plus ancien s'en va
        memmove(&s_closed[0], &s_closed[1], (size_t)(TAB_CLOSED_MAX - 1) * sizeof(ClosedTab));
        s_closed_n--;
    }
    ClosedTab *c = &s_closed[s_closed_n++];
    snprintf(c->dir,  sizeof(c->dir),  "%s", g_tabs[idx].dir);
    snprintf(c->name, sizeof(c->name), "%s", g_tabs[idx].tab_name);
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    c->when = ((unsigned long long)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
}

int tab_closed_count(void) { return s_closed_n; }

const ClosedTab *tab_closed_at(int k) {
    return (k >= 0 && k < s_closed_n) ? &s_closed[s_closed_n - 1 - k] : NULL;
}

void tab_closed_reopen(PaneNode *leaf, int k) {
    if (!leaf_alive(leaf) || leaf->kind != NODE_LEAF || leaf->ntabs >= MAX_TABS) return;
    if (k < 0 || k >= s_closed_n) return;
    int at = s_closed_n - 1 - k;
    ClosedTab c = s_closed[at];
    int nt = tab_alloc(c.dir);
    if (nt < 0) return;   // pool plein : l'entree reste, on pourra reessayer
    memmove(&s_closed[at], &s_closed[at + 1], (size_t)(s_closed_n - at - 1) * sizeof(ClosedTab));
    s_closed_n--;
    if (c.name[0]) tab_set_name(nt, c.name);
    leaf->tabs[leaf->ntabs++] = nt;
    leaf->active = leaf->ntabs - 1;
    focus_leaf_set(leaf);
}

// =============================== Commandes d'onglet ======================================
int g_tabcmd_req = 0;

int app_launch_window(const char *dir) {
    // Un dossier VIRTUEL (Ce PC, collection, telephone) n'a pas d'existence hors de ce processus :
    // la ligne de commande ne saurait pas le designer.
    if (!dir || !dir[0] || dir[0] == ':') return 0;
    wchar_t exe[1024], wdir[1024], cmd[2400];
    if (!GetModuleFileNameW(NULL, exe, 1024)) return 0;
    if (MultiByteToWideChar(CP_UTF8, 0, dir, -1, wdir, 1024) <= 0) return 0;
    // Regle des arguments de Windows : des '\' juste avant un guillemet se DOUBLENT, sans quoi
    // "C:\" se lirait C:" (le guillemet passerait pour echappe).
    int n = (int)wcslen(wdir), bs = 0;
    while (bs < n && wdir[n - 1 - bs] == L'\\') bs++;
    if (n + bs >= 1024) return 0;
    for (int i = 0; i < bs; i++) wdir[n + i] = L'\\';
    wdir[n + bs] = 0;
    _snwprintf_s(cmd, 2400, _TRUNCATE, L"\"%ls\" --new-window \"%ls\"", exe, wdir);
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si)); si.cb = sizeof(si);
    memset(&pi, 0, sizeof(pi));
    if (!CreateProcessW(exe, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) return 0;
    AllowSetForegroundWindow(pi.dwProcessId);   // la nouvelle fenetre peut passer devant
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 1;
}

static void tab_move_active(PaneNode *l, int d) {
    int i = l->active, j = i + d;
    if (j < 0 || j >= l->ntabs) return;
    int t = l->tabs[i]; l->tabs[i] = l->tabs[j]; l->tabs[j] = t;
    l->active = j;
}

void tabs_run_pending(void) {
    int c = g_tabcmd_req;
    g_tabcmd_req = 0;
    if (!c) return;
    PaneNode *l = g_focus_leaf;
    if (!leaf_alive(l) || l->kind != NODE_LEAF || l->ntabs <= 0) return;
    switch (c) {
        case CMDA_TAB_NEW:         leaf_new_tab(l); break;
        case CMDA_TAB_CLOSE:       leaf_close_tab(l, l->active); break;
        case CMDA_TAB_REOPEN:      tab_closed_reopen(l, 0); break;
        case CMDA_TAB_MOVE_LEFT:   tab_move_active(l, -1); break;
        case CMDA_TAB_MOVE_RIGHT:  tab_move_active(l, +1); break;
        // De la fin vers le debut : fermer a droite de l'actif ne le deplace pas, fermer a
        // gauche le fait reculer -- `l->active` est donc relu a chaque tour.
        case CMDA_TAB_CLOSEOTHERS:
            for (int k = l->ntabs - 1; k >= 0; k--) if (k != l->active) leaf_close_tab(l, k);
            break;
        case CMDA_TAB_CLOSEALL: {
            // Tout fermer ne vide pas le panneau (il disparaitrait, ou l'application avec lui) :
            // il repart d'un seul onglet neuf, ouvert la ou s'ouvre un nouvel onglet. Les
            // anciens restent dans l'historique, a rouvrir un par un.
            char start[1024];
            newtab_start_dir(g_tabs[l->tabs[l->active]].dir, start, (int)sizeof(start));
            for (int k = l->ntabs - 1; k >= 1; k--) leaf_close_tab(l, k);
            int last = l->tabs[0];
            tab_closed_push(last);
            tab_free(last);                // libere une place du pool : tab_alloc ne peut echouer
            int nt = tab_alloc(start);
            l->tabs[0] = nt >= 0 ? nt : last;
            l->ntabs = 1;
            l->active = 0;
            focus_leaf_set(l);
            break;
        }
        case CMDA_TAB_NEWWINDOW: {
            // L'onglet DEMENAGE : il quitte cette fenetre une fois l'autre lancee. Pas dans
            // l'historique, il n'est pas ferme. Le dernier onglet du dernier panneau reste (le
            // fermer fermerait l'application).
            int t = l->tabs[l->active];
            if (!app_launch_window(g_tabs[t].dir)) break;
            if (l->ntabs > 1 || l->parent) {
                s_closed_mute = 1;
                leaf_close_tab(l, l->active);
                s_closed_mute = 0;
            }
            break;
        }
        default:
            if (c >= CMDA_TAB_SELECT1 && c <= CMDA_TAB_SELECT8 && c - CMDA_TAB_SELECT1 < l->ntabs)
                leaf_activate_tab(l, c - CMDA_TAB_SELECT1);
            break;
    }
}
// =============================== Panneaux au clavier =====================================
// Nombre de panneaux mis BOUT A BOUT dans la direction `d` : cote a cote ils s'additionnent,
// empiles dans l'autre sens c'est le plus nombreux des deux qui compte.
static int pane_span(const PaneNode *n, SplitDir d) {
    if (!n || n->kind != NODE_SPLIT) return 1;
    int a = pane_span(n->a, d), b = pane_span(n->b, d);
    return n->dir == d ? a + b : (a > b ? a : b);
}

static void panes_equalize_node(PaneNode *n) {
    if (!n || n->kind != NODE_SPLIT) return;
    int a = pane_span(n->a, n->dir), b = pane_span(n->b, n->dir);
    n->ratio = (float)a / (float)(a + b);   // trois colonnes : 1/3 puis 1/2, chacune un tiers
    panes_equalize_node(n->a);
    panes_equalize_node(n->b);
}

void panes_equalize(void) { panes_equalize_node(g_root); }

int panes_move_divider(int dx, int dy) {
    SplitDir want = dx ? SPLIT_V : SPLIT_H;
    float step = 0.05f * (float)(dx ? dx : dy);
    for (PaneNode *n = g_focus_leaf ? g_focus_leaf->parent : NULL; n; n = n->parent) {
        if (n->kind != NODE_SPLIT || n->dir != want) continue;
        float r = n->ratio + step;
        if (r < 0.1f) r = 0.1f;   // memes bornes que le glisser du separateur
        if (r > 0.9f) r = 0.9f;
        n->ratio = r;
        return 1;
    }
    return 0;
}