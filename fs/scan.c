// fs/scan.c — scan de dossier asynchrone + navigation. Extrait de main.c (VERBATIM).
// Producteur (scan_work) sur thread du pool ; le consommateur consume_scan_result reste
// dans main.c. Voir scan.h pour le modele "boite aux lettres" et l'API de navigation.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "scan.h"
#include "app.h"
#include "ui_state.h"
#include "files.h"     // files_scan, files_path_up, files_sort_indices, files_set_dir_order
#include "filter.h"
#include "tfpop.h"     // tfilter_reset, g_tfpop_open
#include "menu.h"      // g_menu_open
#include "tree.h"      // tree_free_all
#include "search.h"    // cancel_search
#include "places.h"    // THISPC_PATH
#include "pool.h"      // pool_submit
#include "itemorder.h" // ordre manuel d'un dossier (prime sur le tri par colonne)
#include "zipfmt.h"    // navigation DANS les archives .zip (chemins virtuels)
#include "arena.h"

// --- Boite aux lettres worker -> UI (verrou Initialize/Delete dans main()) ---
CRITICAL_SECTION g_mailbox_lock;
ScanSlot g_mailbox[MAX_TABS];

void crumb_apply_dead(Pane *pane) {
    if (!pane->crumb_dead[0]) return;
    int cut = files_crumb_cut(pane->crumb, pane->crumb_dead, pane->dir);
    if (cut < 0) return;               // pas encore : on s'y tient toujours (ou rien a retirer)
    pane->crumb[cut]    = 0;
    pane->crumb_dead[0] = 0;
}

void crumb_note_dead(Pane *pane, const char *dead) {
    if (!dead || !dead[0] || !pane->crumb[0]) return;
    if (!files_path_within(pane->crumb, dead)) return;   // ce fil-la ne passe pas par le mort
    // On retient le mort le MOINS profond : couper la efface aussi tout ce qui est en dessous,
    // et un sous-dossier d'un dossier supprime a disparu avec lui.
    if (!pane->crumb_dead[0] || strlen(dead) < strlen(pane->crumb_dead))
        snprintf(pane->crumb_dead, sizeof(pane->crumb_dead), "%s", dead);
    crumb_apply_dead(pane);
}

void sort_listing(Pane *pane) {
    files_set_dir_order(pane->dir_order);
    if (itemorder_has(pane->dir))
        itemorder_sort(pane->dir, &pane->files, pane->filtered, pane->filtered_count,
                       pane->sort_col, pane->sort_desc);
    else
        files_sort_indices(&pane->files, pane->filtered, pane->filtered_count,
                           pane->sort_col, pane->sort_desc);
}

void sort_current_view(Pane *pane) {
    files_set_dir_order(pane->dir_order);
    if (pane->search_mode) {
        // La recherche rassemble des fichiers de dossiers differents : un ordre range dans l'un
        // d'eux n'a rien a y dire. Elle garde son tri par colonne.
        if (pane->sort_col != SORT_NAME || pane->sort_desc) {
            files_sort_indices(&pane->search_files, pane->search_filtered, pane->search_filtered_count,
                               pane->sort_col, pane->sort_desc);
        }
        // else : asc par nom -> deja trie par les buckets, rien a faire.
    } else {
        sort_listing(pane);
    }
}

void pane_sort_by(Pane *pane, SortCol col, int toggle) {
    if (toggle && pane->sort_col == col) pane->sort_desc = !pane->sort_desc;
    else { pane->sort_col = col; pane->sort_desc = 0; }
    itemorder_clear(pane->dir);   // trier, c'est renoncer a l'arrangement
    sort_current_view(pane);
}

// Remet la vue d'un panneau a zero : liste filtree = tout, filtre vide.
void reset_view_to_all(Pane *pane) {
    pane->filtered = arena_push_array(&pane->data_arena, int, pane->files.count > 0 ? pane->files.count : 1);
    // "Tout" au sens du FILTRE TEXTE : les entrees masquees par leurs attributs (caches /
    // systeme) restent exclues -- sans ce test, chaque navigation les faisait reapparaitre,
    // le reglage ne tenant alors que jusqu'au changement de dossier.
    int w = 0;
    for (int i = 0; i < pane->files.count; i++)
        if (!entry_hidden(pane, &pane->files.entries[i])) pane->filtered[w++] = i;
    pane->filtered_count = w;
    sort_current_view(pane);
    pane->filter[0]       = 0;
    pane->filter_input[0] = 0;
    pane->scroll_y = 0;
    pane->selected = -1;
    pane->anchor   = -1;
    g_menu_open = 0;
}

// === Scan asynchrone ===

// Tourne sur un THREAD DU POOL. Scanne dans SA PROPRE arene (shared-nothing),
// puis publie le resultat dans la mailbox et reveille l'UI.
void CALLBACK scan_work(PTP_CALLBACK_INSTANCE inst, void *ctx, PTP_WORK work) {
    (void)inst;
    ScanRequest *req = (ScanRequest *)ctx;

    // Deux arenes propres a ce job (entrees + noms). Reserve large (gratuit) ; committee a
    // la demande pendant le scan, donc une RAM reelle proportionnelle au dossier.
    Arena arena   = arena_create(256 * 1024 * 1024);   // entrees (FileEntry)
    Arena arena_s = arena_create(256 * 1024 * 1024);   // noms (longueur variable)
    FileList list;
    {   // Chemin VIRTUEL (un composant est une archive .zip) : lister l'archive.
        char zpath[1024], zinner[1024];
        if (zip_split_path(req->path, zpath, sizeof(zpath), zinner, sizeof(zinner)))
            list = zip_scan(&arena, &arena_s, zpath, zinner);
        else
            list = files_scan(&arena, &arena_s, req->path);
    }
    // (le tri se fait cote UI, sur les indices d'affichage)

    EnterCriticalSection(&g_mailbox_lock);
    ScanSlot *slot = &g_mailbox[req->pane];
    if (slot->full && req->gen <= slot->gen) {
        // Un resultat aussi recent ou plus recent attend deja pour ce panneau : on jette.
        LeaveCriticalSection(&g_mailbox_lock);
        arena_destroy(&arena);
        arena_destroy(&arena_s);
        free(req);
        CloseThreadpoolWork(work);
        return;
    }
    if (slot->full) { arena_destroy(&slot->arena); arena_destroy(&slot->arena_s); }  // remplace un plus vieux
    slot->arena   = arena;
    slot->arena_s = arena_s;
    slot->list    = list;
    slot->gen     = req->gen;
    slot->full    = 1;
    LeaveCriticalSection(&g_mailbox_lock);

    free(req);
    PostMessageA(g_hwnd, WM_APP, 0, 0);   // reveille la boucle UI
    CloseThreadpoolWork(work);
}

// Sauvegarde l'etat de vue (selection + scroll) du dossier courant d'un panneau, pour pouvoir
// le restaurer quand on y reviendra. Cle = pane->dir (a appeler AVANT de changer de dossier).
void viewstate_save(Pane *pane) {
    if (!pane->dir[0]) return;
    char sel[520]; sel[0] = 0;
    FileEntry *e = (pane->selected >= 0) ? pane_disp_entry(pane, pane->selected) : NULL;
    if (e) snprintf(sel, sizeof(sel), "%s", e->name);
    int slot = -1;
    for (int i = 0; i < pane->viewcache_n; i++)
        if (strcmp(pane->viewcache[i].path, pane->dir) == 0) { slot = i; break; }
    if (slot < 0) {
        if (pane->viewcache_n < VIEWCACHE_CAP) slot = pane->viewcache_n++;
        else {   // plein : on evince le plus ancien (decalage)
            memmove(&pane->viewcache[0], &pane->viewcache[1], (VIEWCACHE_CAP - 1) * sizeof(ViewState));
            slot = VIEWCACHE_CAP - 1;
        }
    }
    snprintf(pane->viewcache[slot].path, 1024, "%s", pane->dir);
    snprintf(pane->viewcache[slot].sel,  520,  "%s", sel);
    pane->viewcache[slot].scroll = pane->scroll_y;
}
ViewState *viewstate_find(Pane *pane, const char *path) {
    for (int i = 0; i < pane->viewcache_n; i++)
        if (strcmp(pane->viewcache[i].path, path) == 0) return &pane->viewcache[i];
    return NULL;
}

// Lance un scan en arriere-plan pour le panneau `pane` (index `idx` dans g_tabs),
// SANS toucher au focus ni au watcher. `path` ne doit pas aliaser pane->dir.
void kick_scan(Pane *pane, int idx, const char *path) {
    // Vue virtuelle "Ce PC" : pas de scan disque, on affiche la liste des lecteurs.
    if (strcmp(path, THISPC_PATH) == 0) {
        viewstate_save(pane);
        tree_free_all(pane);
        pane->is_thispc = 1;
        snprintf(pane->dir, sizeof(pane->dir), "%s", path);
        pane->scan_gen++;            // invalide tout scan en vol
        pane->scanning = 0;
        pane->files.count = 0; pane->filtered_count = 0;
        pane->selected = -1; pane->anchor = -1; pane->scroll_y = 0.0f;
        return;
    }
    pane->is_thispc = 0;

    // La demande est allouee AVANT que quoi que ce soit ne bouge : c'est la seule etape de
    // cette fonction qui peut echouer, et la placer en tete evite d'avoir a defaire une
    // navigation deja engagee (dossier change, fil d'Ariane reecrit, voyant d'attente
    // allume). Si elle rate, on n'a rien touche et on reste ou on etait.
    ScanRequest *req = (ScanRequest *)malloc(sizeof(ScanRequest));
    if (!req) return;

    // Meme dossier + contenu deja charge => c'est un REFRESH : on preservera la vue
    // (scroll/selection/filtre). Dossier different => navigation : on reinitialisera.
    pane->preserve_next = (pane->files.count > 0 && strcmp(pane->dir, path) == 0);
    if (!pane->preserve_next) {
        viewstate_save(pane);    // memorise selection+scroll du dossier qu'on quitte
        tree_free_all(pane);     // navigation reelle : on replie tout l'arbre
    }
    // Re-selection facon Explorateur : si la cible est le PARENT du dossier qu'on quitte, on
    // memorise le sous-dossier quitte pour le re-selectionner dans le listing parent.
    pane->select_after[0] = 0;
    if (pane->dir[0] && !pane->preserve_next) {
        char up[1024];
        snprintf(up, sizeof(up), "%s", pane->dir);
        files_path_up(up);
        if (strcmp(up, path) == 0) {
            const char *leaf = pane->dir;
            for (const char *q = pane->dir; *q; q++)
                if ((*q == '\\' || *q == '/') && q[1]) leaf = q + 1;
            snprintf(pane->select_after,     sizeof(pane->select_after),     "%s", leaf);
            snprintf(pane->select_after_dir, sizeof(pane->select_after_dir), "%s", path);
        }
    }
    // Fil d'Ariane PERSISTANT : si la cible est un ANCETRE du trail affiche (prefixe avec
    // frontiere de segment), on garde le trail (remonter grise les segments au lieu de les
    // retirer) ; sinon le trail devient le nouveau chemin.
    {
        size_t pl = strlen(path);
        int keep = 0;
        if (pane->crumb[0] && _strnicmp(pane->crumb, path, pl) == 0) {
            char nxt = pane->crumb[pl];
            if (nxt == 0 || nxt == '\\' || (pl > 0 && path[pl - 1] == '\\')) keep = 1;
        }
        if (!keep) snprintf(pane->crumb, sizeof(pane->crumb), "%s", path);
    }
    snprintf(pane->dir, sizeof(pane->dir), "%s", path);
    // Le trail garde les sous-dossiers visites -- mais pas ceux qui ont disparu pendant qu'on
    // y etait. On quitte peut-etre a l'instant le dossier mort : c'est le moment de couper.
    crumb_apply_dead(pane);
    pane->scan_gen++;
    pane->scanning = 1;

    snprintf(req->path, sizeof(req->path), "%s", pane->dir);
    req->gen  = pane->scan_gen;
    req->pane = idx;          // ce scan appartient a cet onglet
    pool_submit(scan_work, req);
}

// Sur le thread UI : change de dossier de l'onglet ACTIF et lance un scan (non bloquant).
// (L'ensemble surveille par le watcher est recalcule en fin de frame, cf. update_watcher_set.)
void request_scan(const char *path) {
    kick_scan(P, g_active, path);
}

// --- Historique de navigation (precedent / suivant) : par panneau (dans Pane) ---
void hist_push(char stack[][1024], int *n, const char *path) {
    if (*n == HIST_MAX) {   // pile pleine : on jette le plus ancien
        memmove(stack[0], stack[1], (size_t)(HIST_MAX - 1) * 1024);
        (*n)--;
    }
    snprintf(stack[*n], 1024, "%s", path);
    (*n)++;
}

// Navigation utilisateur "neuve" : memorise d'ou on vient, efface la pile "suivant".
// Toute navigation sort du mode recherche ET libere l'index (le user veut le listing
// du nouveau dossier ; pour re-chercher il re-bascule en mode recherche).
void navigate_to(const char *path) {
    if (P->searching) cancel_search(P, g_active);
    P->search_mode = 0;
    if (strcmp(path, P->dir) == 0) return;   // deja la
    tfilter_reset(P); g_tfpop_open = 0;      // le filtre par type vaut pour le dossier courant
    hist_push(P->back, &P->back_n, P->dir);
    P->fwd_n = 0;
    request_scan(path);
}

void navigate_back(void) {
    if (P->searching) cancel_search(P, g_active);
    P->search_mode = 0;
    if (P->back_n == 0) return;
    tfilter_reset(P); g_tfpop_open = 0;
    hist_push(P->fwd, &P->fwd_n, P->dir);      // l'actuel devient un "suivant"
    P->back_n--;
    request_scan(P->back[P->back_n]);
}

void navigate_forward(void) {
    if (P->searching) cancel_search(P, g_active);
    P->search_mode = 0;
    if (P->fwd_n == 0) return;
    tfilter_reset(P); g_tfpop_open = 0;
    hist_push(P->back, &P->back_n, P->dir);
    P->fwd_n--;
    request_scan(P->fwd[P->fwd_n]);
}

