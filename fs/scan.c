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
#include "binview.h"   // BIN_PATH, bin_scan
#include "pool.h"      // pool_submit
#include "itemorder.h" // ordre manuel d'un dossier (prime sur le tri par colonne)
#include "zipfmt.h"    // navigation DANS les archives .zip (chemins virtuels)
#include "collections.h" // ensembles nommes : leurs membres deviennent un listing
#include "foldercmp.h"   // anciennes adresses de comparaison (onglets enregistres)
#include "arena.h"
#include "mtp.h"       // appareils portables (telephones) : un cinquieme producteur
#include "folderview.h" // vue retenue d'un dossier (prediction du tri, cf. scan_predict_sort)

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

#ifndef SORT_LOG_MS
#define SORT_LOG_MS 20.0   // seuil du releve ci-dessous (0 = tout journaliser, pour une mesure)
#endif

static int presort_allowed(SortCol col, const char *dir);   // (plus bas, avec kick_scan)

// L'ordre trie par le fil de lecture (Pane.presort) vaut-il pour le tri DEMANDE maintenant ?
// Meme listing (pointeur ET taille : un listing vide en attente garde l'ancien pointeur), meme
// colonne, meme sens, et toujours un tri qu'on a le droit de garder.
static int presort_usable(const Pane *pane) {
    return pane->presort && pane->presort_entries == pane->files.entries &&
           pane->presort_n == pane->files.count &&
           pane->presort_col == (int)pane->sort_col && pane->presort_desc == pane->sort_desc &&
           presort_allowed(pane->sort_col, pane->dir);
}

// Range `filtered` dans l'ordre garde : on marque ce que le filtre laisse passer, puis on le
// relit dans l'ordre trie. Lineaire. 0 si la memoire manque (l'appelant trie alors lui-meme).
static int presort_apply(Pane *pane) {
    int n = pane->files.count, fc = pane->filtered_count;
    unsigned char *in  = (unsigned char *)calloc((size_t)(n > 0 ? n : 1), 1);
    int           *out = (int *)malloc(sizeof(int) * (size_t)(fc > 0 ? fc : 1));
    if (!in || !out) { free(in); free(out); return 0; }
    for (int k = 0; k < fc; k++) {
        int i = pane->filtered[k];
        if (i >= 0 && i < n) in[i] = 1;
    }
    int w = 0;
    for (int j = 0; j < n && w < fc; j++) {
        int i = pane->presort[j];
        if (in[i]) out[w++] = i;
    }
    // Toujours le compte exact (des indices uniques, tous dans l'ordre garde). S'il ne l'etait
    // pas, `filtered` n'a pas ete touche et l'appelant trie lui-meme.
    int ok = (w == fc);
    if (ok) memcpy(pane->filtered, out, sizeof(int) * (size_t)fc);
    free(in); free(out);
    return ok;
}

void sort_listing(Pane *pane) {
    double t0 = now_ms();
    pane_disp_invalidate(pane);   // l'ordre change sur place : meme tableau, autres lignes
    if (presort_usable(pane) && presort_apply(pane)) {
        double ms0 = now_ms() - t0;
        if (ms0 >= SORT_LOG_MS)
            LOG("tri: \"%s\" -- %d elements en %.1f ms (ordre deja trie)", pane->dir, pane->filtered_count, ms0);
        return;
    }
    files_set_dir_order(files_dir_order_for(pane->sort_col, pane->sort_desc));
    if (itemorder_has(pane->dir))
        itemorder_sort(pane->dir, &pane->files, pane->filtered, pane->filtered_count,
                       pane->sort_col, pane->sort_desc);
    else
        files_sort_indices(&pane->files, pane->filtered, pane->filtered_count,
                           pane->sort_col, pane->sort_desc);
    // Le tri tourne sur le fil de l'INTERFACE : au-dela de quelques ms, il se voit (la fenetre
    // ne repond plus pendant ce temps). Le dire, avec la taille du dossier.
    double ms = now_ms() - t0;
    if (ms >= SORT_LOG_MS)
        LOG("tri: \"%s\" -- %d elements en %.1f ms (fil de l'interface)", pane->dir, pane->filtered_count, ms);
}

void sort_current_view(Pane *pane) {
    files_set_dir_order(files_dir_order_for(pane->sort_col, pane->sort_desc));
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
    pane->sort_shown = 1;   // tri choisi : l'en-tete le montre desormais (cf. le chevron)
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

// La demande et, s'il y en a une, la copie des membres qu'elle transporte.
static void scanreq_free(ScanRequest *req) {
    if (!req) return;
    for (int i = 0; i < req->items_n; i++) free(req->items[i]);
    free(req->items);
    free(req);
}

// Listing d'une COLLECTION : les membres sont des chemins absolus pris un peu partout, donc
// chacun est interroge separement. C'est un producteur de FileList comme les deux autres, et il
// tourne pour la meme raison sur le thread de fond : un seul membre sur un partage reseau
// injoignable bloque plusieurs secondes, et l'interface ne doit pas l'attendre.
//
// Un membre introuvable N'EST PAS SAUTE : il entre dans la liste marque `is_missing`. Le taire
// reviendrait a vider la collection a l'ecran des qu'un disque externe est debranche, sans que
// l'utilisateur puisse savoir ce qu'elle contenait ni le retrouver au rebranchement.
static FileList col_scan(Arena *ea, Arena *sa, char **items, int n) {
    FileList list = { 0 };
    if (!items || n <= 0) return list;

    // Le tableau des dossiers parents va dans l'arene des CHAINES : l'arene des entrees ne doit
    // contenir que des FileEntry, sans quoi le tableau cesse d'etre contigu.
    char **dirs = arena_push_array(sa, char *, n);
    FileEntry *first = NULL;
    int count = 0;

    for (int k = 0; k < n; k++) {
        const char *abs = items[k];
        if (!abs || !abs[0]) continue;

        // Decoupe en dossier parent + feuille. Un membre sans separateur n'est pas un chemin
        // absolu : on le laisse de cote plutot que de fabriquer un chemin faux.
        const char *leaf = abs;
        for (const char *q = abs; *q; q++) if ((*q == '\\' || *q == '/') && q[1]) leaf = q + 1;
        if (leaf == abs) continue;
        size_t dlen = (size_t)(leaf - abs) - 1;   // sans le separateur
        if (dlen == 2 && abs[1] == ':') dlen = 3; // racine de lecteur : "C:\" garde sa barre

        char *dir = (char *)arena_push(sa, dlen + 1, 1);
        memcpy(dir, abs, dlen); dir[dlen] = 0;
        size_t llen = strlen(leaf) + 1;
        char *nm = (char *)arena_push(sa, llen, 1);
        memcpy(nm, leaf, llen);

        FileEntry *e = arena_push_struct(ea, FileEntry);
        if (count == 0) first = e;
        memset(e, 0, sizeof(*e));
        e->name = nm;

        WIN32_FILE_ATTRIBUTE_DATA fa = { 0 };
        wchar_t wp[1024];
        int ok = files_long_wpath(abs, wp, 1024) &&
                 GetFileAttributesExW(wp, GetFileExInfoStandard, &fa);
        if (ok) {
            e->is_dir     = (fa.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? 1 : 0;
            e->is_hidden  = (fa.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) ? 1 : (nm[0] == '.' ? 1 : 0);
            e->is_system  = (fa.dwFileAttributes & FILE_ATTRIBUTE_SYSTEM) ? 1 : 0;
            e->cloud      = files_cloud_bits(fa.dwFileAttributes);
            ULARGE_INTEGER sz; sz.LowPart = fa.nFileSizeLow; sz.HighPart = fa.nFileSizeHigh;
            e->size       = e->is_dir ? 0 : (unsigned long long)sz.QuadPart;
            e->size_ready = e->is_dir ? 0 : 1;
            ULARGE_INTEGER t;
            t.LowPart = fa.ftLastWriteTime.dwLowDateTime;  t.HighPart = fa.ftLastWriteTime.dwHighDateTime;
            e->mtime = (unsigned long long)t.QuadPart;
            t.LowPart = fa.ftCreationTime.dwLowDateTime;   t.HighPart = fa.ftCreationTime.dwHighDateTime;
            e->ctime = (unsigned long long)t.QuadPart;
            t.LowPart = fa.ftLastAccessTime.dwLowDateTime; t.HighPart = fa.ftLastAccessTime.dwHighDateTime;
            e->atime = (unsigned long long)t.QuadPart;
        } else {
            e->is_missing = 1;
            e->size_ready = 1;   // rien a calculer : ne pas lancer de job de taille sur un absent
        }
        dirs[count] = dir;
        count++;
    }

    list.entries = first;
    list.count   = count;
    list.dirs    = dirs;
    return list;
}

#ifndef SCAN_LOG_MS
#define SCAN_LOG_MS 250   // seuil du releve ci-dessous (0 = tout journaliser, pour une mesure)
#endif

// Tourne sur un THREAD DU POOL. Scanne dans SA PROPRE arene (shared-nothing),
// puis publie le resultat dans la mailbox et reveille l'UI.
void CALLBACK scan_work(PTP_CALLBACK_INSTANCE inst, void *ctx, PTP_WORK work) {
    (void)inst;
    ScanRequest *req = (ScanRequest *)ctx;
    unsigned long long t_start = GetTickCount64();

    // Deux arenes propres a ce job (entrees + noms). Reserve large (gratuit) ; committee a
    // la demande pendant le scan, donc une RAM reelle proportionnelle au dossier.
    Arena arena   = arena_create(256 * 1024 * 1024);   // entrees (FileEntry)
    Arena arena_s = arena_create(256 * 1024 * 1024);   // noms (longueur variable)
    FileList list;
    {   // Quatre producteurs, choisis par l'ADRESSE demandee : une collection, la corbeille, une
        // archive, ou un dossier. Aucun ne sait que les autres existent.
        char zpath[1024], zinner[1024];
        if (req->items)
            list = col_scan(&arena, &arena_s, req->items, req->items_n);
        else if (strcmp(req->path, BIN_PATH) == 0)
            list = bin_scan(&arena, &arena_s);
        else if (mtp_is_path(req->path))
            list = mtp_scan(&arena, &arena_s, req->path);
        else if (zip_split_path(req->path, zpath, sizeof(zpath), zinner, sizeof(zinner)))
            list = zip_scan(&arena, &arena_s, zpath, zinner);
        else
            list = files_scan(&arena, &arena_s, req->path);
    }
    // Un dossier qui tarde a s'afficher : dire OU est passe le temps. L'attente en file (le
    // travail est reste derriere d'autres taches du pool) et la lecture elle-meme (disque lent,
    // partage reseau) ne se soignent pas de la meme facon.
    {   unsigned long long t_end = GetTickCount64();
        unsigned long long waited = t_start - req->t_submit, read = t_end - t_start;
        if (waited + read >= SCAN_LOG_MS)
            LOG("scan: \"%s\" -- %llu ms en file, %llu ms de lecture (%d entrees)",
                req->path, waited, read, list.count);
    }

    // Le TRI, ici aussi : 50 a 60 ms pour 100 000 elements, qui figeaient l'interface a chaque
    // ouverture et a chaque rafraichissement. On trie TOUT le listing (le filtre, lui, est un
    // etat de l'interface) ; elle n'aura plus qu'a garder, dans cet ordre, ce que son filtre
    // laisse passer. Tri sans etat partage (files_sort_indices_ex), dans l'arene de ce travail.
    int *order = NULL;
    if (req->presort && list.count > 0) {
        double t0 = now_ms();
        order = arena_push_array(&arena, int, list.count);
        for (int i = 0; i < list.count; i++) order[i] = i;
        files_sort_indices_ex(&list, order, list.count, req->sort_col, req->sort_desc,
                              files_dir_order_for(req->sort_col, req->sort_desc));
        double ms = now_ms() - t0;
        if (ms >= SORT_LOG_MS)
            LOG("tri: \"%s\" -- %d elements en %.1f ms (fil de lecture)", req->path, list.count, ms);
    }

    EnterCriticalSection(&g_mailbox_lock);
    ScanSlot *slot = &g_mailbox[req->pane];
    if (slot->full && req->gen <= slot->gen) {
        // Un resultat aussi recent ou plus recent attend deja pour ce panneau : on jette.
        LeaveCriticalSection(&g_mailbox_lock);
        arena_destroy(&arena);
        arena_destroy(&arena_s);
        scanreq_free(req);
        CloseThreadpoolWork(work);
        return;
    }
    if (slot->full) { arena_destroy(&slot->arena); arena_destroy(&slot->arena_s); }  // remplace un plus vieux
    slot->arena   = arena;
    slot->arena_s = arena_s;
    slot->list    = list;
    slot->gen     = req->gen;
    slot->order      = order;
    slot->order_col  = req->sort_col;
    slot->order_desc = req->sort_desc;
    slot->full    = 1;
    LeaveCriticalSection(&g_mailbox_lock);

    scanreq_free(req);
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
// Le tri que `dir` aura en ARRIVANT dans le panneau : memes regles, dans le meme ordre, que
// l'application du listing (apply_scan_result_body, branche navigation) -- vue retenue du dossier
// ou de son ancetre, sinon vue par defaut, sinon Telechargements par date, sinon celle du
// panneau. Une prediction fausse ne coute que le tri d'avant (fait par l'interface), jamais un
// ordre faux : l'ordre calcule n'est employe que s'il correspond au tri effectif.
static void scan_predict_sort(const Pane *pane, const char *dir, int *col, int *desc) {
    int refresh = pane->files.count > 0 && strcmp(pane->dir, dir) == 0;
    *col = (int)pane->sort_col; *desc = pane->sort_desc;
    if (refresh) return;                                  // la vue reste ce qu'elle est
    int fi = folderview_effective(dir);
    if (fi >= 0)                { *col = g_fv[fi].sort_col; *desc = g_fv[fi].sort_desc; return; }
    if (g_fv_default_on)        { *col = g_fv_default.sort_col; *desc = g_fv_default.sort_desc; return; }
    const char *dl = places_downloads();
    if (dl[0] && _stricmp(dir, dl) == 0) { *col = SORT_DATE; *desc = 1; return; }
    if (pane->dl_saved)         { *col = pane->dl_sort_col; *desc = pane->dl_sort_desc; }   // on quitte Telechargements
}

// Ce tri peut-il etre fait par le fil de lecture, et son resultat garde ? Pas par TYPE (les
// libelles passent par un cache du fil de l'interface), pas par TAILLE (celle des dossiers arrive
// apres coup et le change), pas dans un dossier a ordre MANUEL (il ne suit aucune colonne).
static int presort_allowed(SortCol col, const char *dir) {
    return col != SORT_TYPE && col != SORT_SIZE && !itemorder_has(dir);
}

void kick_scan(Pane *pane, int idx, const char *path) {
    // Toute navigation passe ici : le chemin y prend sa forme canonique (cf. files_path_normalize).
    char norm[1024];
    files_path_normalize(path, norm, (int)sizeof(norm));
    path = norm;
    // Ancienne adresse de COMPARAISON (un onglet enregistre quand elle vivait dans un onglet) :
    // elle n'est plus une vue ; l'onglet s'ouvre sur son dossier de gauche.
    char cmpl[1024];
    if (foldercmp_left_of(path, cmpl, sizeof(cmpl))) path = cmpl;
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
    ScanRequest *req = (ScanRequest *)calloc(1, sizeof(ScanRequest));
    if (!req) return;

    // COLLECTION : la demande emporte une COPIE de ses membres. Le store vit sur ce thread-ci et
    // peut recevoir un depot pendant que le listing se construit ; le thread de fond ne doit donc
    // jamais le lire. Si la copie echoue, on repart sur une collection vide plutot que sur une
    // liste a moitie recopiee -- un listing incomplet se lirait comme un rangement qui a perdu
    // des elements.
    {   int cid = col_path_id(path);
        if (cid >= 0) {
            int n = col_item_count(cid);
            if (n > 0) {
                req->items = (char **)xcalloc((size_t)n, sizeof(char *));
                for (int k = 0; k < n; k++) {
                    const char *s = col_item(cid, k);
                    if (s) req->items[req->items_n++] = xstrdup(s);
                }
            }
            // Une collection VIDE reste une collection : le producteur doit etre choisi malgre
            // tout, sans quoi l'adresse "::col:3" partirait au scan de dossier et rendrait
            // "introuvable" a la place d'un rangement encore vide.
            if (!req->items) { req->items = (char **)xcalloc(1, sizeof(char *)); req->items_n = 0; }
        }
    }

    // Meme dossier + contenu deja charge => c'est un REFRESH : on preservera la vue
    // (scroll/selection/filtre). Dossier different => navigation : on reinitialisera.
    pane->preserve_next = (pane->files.count > 0 && strcmp(pane->dir, path) == 0);
    if (!pane->preserve_next) {
        viewstate_save(pane);    // memorise selection+scroll du dossier qu'on quitte
        tree_free_all(pane);     // navigation reelle : on replie tout l'arbre
        pane->patchq_n = 0;      // modifications en attente : elles visaient le dossier quitte
        // La liste du dossier QUITTE ne reste pas affichee sous le nom du suivant. Un chargement
        // lent (partage reseau, disque qui se reveille) la laissait a l'ecran, cliquable, sa
        // selection active -- et chaque action sur une ligne construit son chemin avec le dossier
        // COURANT : Suppr sur "notes.txt" de l'ancien dossier visait celui du nouveau. Les entrees
        // vivent jusqu'a l'arrivee du resultat (apply_scan_result libere leurs arenes) ; on ne
        // fait que cesser de les montrer. Un dossier local repond avant l'image suivante : cette
        // liste vide ne se voit que quand l'attente est reelle, et elle dit alors ce qu'on attend.
        pane->files.count    = 0;
        pane->filtered_count = 0;
        pane->disp_count     = 0;
        pane->selected = -1;
        pane->anchor   = -1;
        pane->scroll_y = 0.0f;
        g_sel_gen++;
        pane->nav_t0 = GetTickCount64();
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
        // Une adresse en "::" ne DESIGNE PAS un endroit du disque -- "Ce PC", une collection. Elle
        // n'a donc pas de segments, et la coller dans le trail ferait apparaitre "::col:1" comme
        // un dossier qu'on aurait traverse. Le trail du dernier vrai chemin est conserve tel quel :
        // il redevient juste en ressortant.
        if (path[0] == ':' && path[1] == ':') keep = 1;
        else if (pane->crumb[0] && _strnicmp(pane->crumb, path, pl) == 0) {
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
    req->t_submit = GetTickCount64();
    {   int col, desc;
        scan_predict_sort(pane, pane->dir, &col, &desc);
        req->sort_col  = (SortCol)col;
        req->sort_desc = desc;
        req->presort   = presort_allowed((SortCol)col, pane->dir);
    }
    pool_submit_interactive(scan_work, req);   // un geste : jamais derriere le travail de fond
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

