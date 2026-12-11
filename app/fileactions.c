// app/fileactions.c — operations sur fichiers + dispatch du menu contextuel. Extrait de main.c (VERBATIM).
// Voir fileactions.h (+ menu.h pour menu_action). S'appuie sur fileops.* et l'etat d'edition de ui_state.h.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlobj.h>     // IShellLinkW (resolution de la cible d'un .lnk)
#include <string.h>
#include <stdio.h>
#include "fileactions.h"
#include "app.h"
#include "ui_state.h"   // g_rename_*, g_nav_into, g_tree_open_*, g_nav_path, g_dirty, g_frame_arena
#include "files.h"      // files_path_join, FileList
#include "fileops.h"    // fileops_* (appels shell)
#include "scan.h"       // request_scan
#include "search.h"     // cancel_search
#include "menu.h"       // ACT_*, g_menu_*, menu_action
#include "i18n.h"       // tr, i18n_set_lang, Lang, STR_MENU_*
#include "places.h"     // places_init
#include "binview.h"    // BIN_PATH : dans la corbeille, seules ramener et purger ont un sens
#include "tree.h"       // tree_rescan_path (rechargement d'une branche apres renommage)
#include "labelcolor.h"  // ACT_LABEL_* : couleur de reperage posee sur la selection
#include "collections.h" // ACT_COL_*   : rangement de la selection dans une collection
#include "itemorder.h"  // le rang suit l'element renomme
#include "renamebatch.h" // RbLine, rb_lines_check, codes RB_*
#include "commands.h"   // command_app_action (renommage multiple securise depuis le menu)
#include "undo.h"       // journal d'annulation
#include "zipops.h"     // ecrire DANS une archive .zip ouverte comme un dossier
#include "arcclip.h"    // copier / couper des elements d'archive pour les autres applications
#include "dragdrop.h"   // coller des fichiers virtuels (session Bureau a distance...)
#include "foldercmp.h"  // vue de comparaison de dossiers : ses propres actions
#include "settings.h"   // settings_mark_dirty (la couleur est persistee)
#include "arena.h"

void refresh_current_dir(void) {
    char tmp[1024];
    snprintf(tmp, sizeof(tmp), "%s", P->dir);
    request_scan(tmp);
}

// Rassemble les chemins UTF-8 des entrees selectionnees dans l'arene de frame.
// Renvoie le nombre d'entrees ; *out pointe vers un tableau de `count` chemins.
// Raccourci "etiquette n" (commandes tag.toggle1..9) : meme geste que la case du menu, sur la
// selection. Rang 0 = la premiere etiquette de la barre laterale.
void tag_toggle_rank(int rank) {
    int id = col_id_at(rank);
    if (id < 0) return;
    const char **sel = NULL;
    int sn = collect_selected_paths(&sel);
    if (sn <= 0) return;
    int r = col_toggle(id, sel, sn);
    if (r < 0 && col_path_id(P->dir) == id) refresh_current_dir();
    if (r) { settings_mark_dirty(); g_dirty = 1; }
}

int collect_selected_paths(const char ***out) {
    // Mode arbre (Details) : on parcourt l'affichage aplati, chaque ligne porte son chemin
    // absolu (racine OU enfant d'un dossier deplie) -- indispensable pour les enfants.
    if (P->disp_active) {
        int count = 0;
        // Les en-tetes de section (regroupement par date) n'ont pas d'entree : e == NULL.
        for (int i = 0; i < P->disp_count; i++) if (P->disp[i].e && P->disp[i].e->selected) count++;
        if (count == 0) { *out = NULL; return 0; }
        const char **arr = arena_push_array(&g_frame_arena, const char *, count);
        int w = 0;
        for (int i = 0; i < P->disp_count; i++) {
            if (!P->disp[i].e || !P->disp[i].e->selected) continue;
            char *p = arena_push_array(&g_frame_arena, char, 1024);
            snprintf(p, 1024, "%s", P->disp[i].path);
            arr[w++] = p;
        }
        *out = arr;
        return count;
    }

    // Vues PLATES (icones, liste, colonnes) et recherche. On parcourt les lignes VISIBLES,
    // via l'index de filtrage, et non toutes les entrees du listing : un filtre masque des
    // lignes sans les deselectionner, et copier/couper/supprimer emportait alors des fichiers
    // absents de l'ecran. Mesure avant correction : 5 lignes affichees, 10 chemins collectes.
    // La branche arbre ci-dessus suivait deja cette regle -- les deux ne s'accordaient pas.
    FileList *fl  = pane_list(P);   // listing normal OU resultats de recherche selon le mode
    int      *flt = pane_filt(P);
    int       fc  = pane_fcount(P);
    int count = 0;
    for (int k = 0; k < fc; k++) if (fl->entries[flt[k]].selected) count++;
    if (count == 0) { *out = NULL; return 0; }

    const char **arr = arena_push_array(&g_frame_arena, const char *, count);
    int w = 0;
    for (int k = 0; k < fc; k++) {
        // `i` reste l'index d'ENTREE : search_reldir est indexe comme le listing, pas comme
        // l'affichage filtre.
        int i = flt[k];
        if (!fl->entries[i].selected) continue;
        char *p = arena_push_array(&g_frame_arena, char, 1024);
        if (P->search_mode) {
            // Chemin absolu d'un resultat = search_root + reldir[i] + name.
            char dir[1024];
            const char *rel = P->search_reldir[i];
            if (rel && rel[0]) files_path_join(dir, sizeof(dir), P->search_root, rel);
            else               snprintf(dir, sizeof(dir), "%s", P->search_root);
            files_path_join(p, 1024, dir, fl->entries[i].name);
        } else {
            files_path_join(p, 1024, P->dir, fl->entries[i].name);
        }
        arr[w++] = p;
    }
    *out = arr;
    return count;
}

// Ouvre le champ d'edition sur l'entree `ei` (index dans P->files).
void start_rename(int ei) {
    if (ei < 0 || ei >= P->files.count) return;
    if (strcmp(P->dir, BIN_PATH) == 0) return;   // un element de la corbeille n'a plus de nom a changer
    if (zipops_readonly(P->dir, 1)) return;      // ni un element d'un .7z / .tar.xz
    g_rename_active = 1;
    g_rename_creating = 0;   // par defaut un renommage n'est PAS une creation (F2/menu) ; le flux
                             // de creation (consume_scan_result) repositionne le flag a 1 apres.
    g_rename_index  = ei;
    snprintf(g_rename_buf, sizeof(g_rename_buf), "%s", P->files.entries[ei].name);
    files_path_join(g_rename_path, sizeof(g_rename_path), P->dir, P->files.entries[ei].name);

    // Curseur place juste avant l'extension (dernier '.' qui n'est pas en tete),
    // pour pouvoir editer le nom sans toucher au ".ext". Sinon, en fin de chaine.
    // Selectionne le radical (nom sans extension), comme l'Explorateur : le nom
    // apparait surligne, taper le remplace, et ".ext" est preserve.
    int len = (int)strlen(g_rename_buf);
    int dot = -1;
    for (int i = 1; i < len; i++) if (g_rename_buf[i] == '.') dot = i;
    int stem_end = (dot > 0) ? dot : len;
    g_rename_sel   = 0;          // ancre au debut
    g_rename_caret = stem_end;   // curseur en fin de radical -> tout le radical selectionne

    g_menu_open = 0;
}

// Renommage d'un element designe par son CHEMIN. C'est la voie de la vue arbre, ou une entree
// profonde n'a pas d'indice utilisable dans P->files -- et surtout, ou son dossier parent
// n'est PAS celui du panneau.
void start_rename_path(const char *abs_path) {
    if (!abs_path || !abs_path[0]) return;
    if (strcmp(P->dir, BIN_PATH) == 0) return;
    if (zipops_readonly(abs_path, 1)) return;
    const char *leaf = strrchr(abs_path, '\\');
    leaf = leaf ? leaf + 1 : abs_path;
    if (!leaf[0]) return;

    g_rename_active   = 1;
    g_rename_creating = 0;
    g_rename_index    = -1;   // aucune position dans la liste plate : l'identite est le chemin
    snprintf(g_rename_path, sizeof(g_rename_path), "%s", abs_path);
    snprintf(g_rename_buf,  sizeof(g_rename_buf),  "%s", leaf);

    // Meme selection qu'ailleurs : le radical surligne, l'extension preservee.
    int len = (int)strlen(g_rename_buf), dot = -1;
    for (int i = 1; i < len; i++) if (g_rename_buf[i] == '.') dot = i;
    g_rename_sel   = 0;
    g_rename_caret = (dot > 0) ? dot : len;

    g_menu_open = 0;
}

// Proprietes du shell, et DIT pourquoi si elles ne s'ouvrent pas. Le shell ne sait pas designer
// un nom qui finit par un espace ou un point : l'item de menu semblait simplement mort.
static void properties_reported(const char *path) {
    if (fileops_properties(path, g_hwnd)) return;
    if (files_name_shell_hostile(path)) app_toast("%s", tr(STR_NAME_BAD));
    LOG("proprietes indisponibles : \"%s\"", path);
}

const char *rb_why_str(int code) {
    switch (code) {
        case RB_EMPTY:    return tr(STR_RB_EMPTY);
        case RB_BADCHAR:  return tr(STR_RB_BADCHAR);
        case RB_TRAILING: return tr(STR_RB_TRAILING);
        case RB_RESERVED: return tr(STR_RB_RESERVED);
        case RB_TOOLONG:  return tr(STR_RB_TOOLONG);
        case RB_DUP:      return tr(STR_RB_DUP);
        default:          return "";
    }
}

int rename_lines_commit(const RbLine *v, const char *const *paths, const char *const *dirs,
                        const char *const *origs, int n, int *bad) {
    if (bad) *bad = -1;
    if (n <= 0) return 1;
    unsigned char *verdict = (unsigned char *)calloc((size_t)n, 1);
    struct FopMove *pairs  = (struct FopMove *)calloc((size_t)n, sizeof(struct FopMove));
    int            *lof    = (int *)calloc((size_t)n, sizeof(int));
    unsigned char  *ok     = (unsigned char *)calloc((size_t)n, 1);
    int ret = 1;
    if (!verdict || !pairs || !lof || !ok) goto done;
    rb_lines_check(v, origs, dirs, n, verdict);
    for (int i = 0; i < n; i++)
        if (verdict[i]) {
            app_toast(tr(STR_RENAME_FAIL_NAMED), v[i].name,
                      rb_why_str(verdict[i]));
            if (bad) *bad = i;
            ret = 0; goto done;
        }
    {
        // Elements d'ARCHIVE : un seul travail renomme tout le lot dans le zip.
        char zp_[1024], zi_[1024];
        if (zipops_item(paths[0], zp_, sizeof(zp_), zi_, sizeof(zi_))) {
            const char **fr = (const char **)malloc(sizeof(char *) * (size_t)n);
            const char **to = (const char **)malloc(sizeof(char *) * (size_t)n);
            int k = 0;
            if (fr && to) {
                for (int i = 0; i < n; i++) {
                    if (strcmp(v[i].name, origs[i]) == 0) continue;
                    fr[k] = paths[i];
                    files_path_join(pairs[k].dst, sizeof(pairs[k].dst), dirs[i], v[i].name);
                    to[k] = pairs[k].dst;
                    k++;
                }
                ret = k ? zipops_rename(fr, to, k) : 1;
            }
            free(fr); free(to);
            goto done;
        }
    }
    int np = 0;
    for (int i = 0; i < n; i++) {
        if (strcmp(v[i].name, origs[i]) == 0) continue;            // inchange
        snprintf(pairs[np].src, sizeof(pairs[np].src), "%s", paths[i]);
        files_path_join(pairs[np].dst, sizeof(pairs[np].dst), dirs[i], v[i].name);
        int in_lot = 0;
        for (int j = 0; j < n && !in_lot; j++)
            if (_stricmp(pairs[np].dst, paths[j]) == 0) in_lot = 1;
        if (!in_lot && fileops_exists(pairs[np].dst)) {
            app_toast(tr(STR_RENAME_FAIL_NAMED), v[i].name,
                      tr(STR_RENAME_EXISTS));
            if (bad) *bad = i;
            ret = 0; goto done;
        }
        lof[np++] = i;
    }
    if (np == 0) goto done;
    {
        int r = fileops_rename_set(pairs, np, ok, g_hwnd);
        if (r < 0) {
            LOG("renommage multiple refuse au premier temps (code %lu)",
                (unsigned long)fileops_rename_last_error());
            app_toast("%s", tr(STR_RENAME_FAIL));
            ret = 0; goto done;
        }
        int w = 0;
        for (int k = 0; k < np; k++) {
            if (!ok[k]) continue;
            labelcolor_rename(pairs[k].src, pairs[k].dst);
            itemorder_rename(dirs[lof[k]], origs[lof[k]], v[lof[k]].name);
            if (w != k) pairs[w] = pairs[k];
            w++;
        }
        if (w > 0) { undo_record(UNDO_RENAME, pairs, w, np - w); settings_mark_dirty(); }
        if (w < np) app_toast("%s (%d / %d)", tr(STR_RENAME_FAIL), np - w, np);
        refresh_current_dir();
    }
done:
    free(verdict); free(pairs); free(lof); free(ok);
    return ret;
}

void commit_rename(void) {
    if (!g_rename_active) return;
    g_rename_active = 0;
    g_rename_creating = 0;   // fin du mode creation (plus de grisage)
    // PLUSIEURS elements : chaque ligne porte son propre nom (multi-curseurs, main.c). Un nom
    // refuse garde la saisie ouverte -- le probleme est dit, rien n'a touche le disque.
    if (g_rename_batch) {
        if (multirename_commit()) g_rename_batch = 0;
        else                      g_rename_active = 1;
        return;
    }
    if (!g_rename_path[0] || g_rename_buf[0] == 0) return;   // pas de cible, ou nom vide

    // Le dossier vient du CHEMIN, pas de P->dir : en vue arbre l'element renomme est dans un
    // SOUS-dossier, et batir la cible sur le dossier du panneau renommerait a cote.
    const char *leaf = strrchr(g_rename_path, '\\');
    leaf = leaf ? leaf + 1 : g_rename_path;
    if (strcmp(g_rename_buf, leaf) == 0) return;   // inchange -> rien

    char dir[1024];
    int dl = (int)(leaf - g_rename_path);
    if (dl > 3) dl--;            // retire l'antislash separateur, sauf sur "X:\" (racine)
    if (dl <= 0 || dl >= (int)sizeof(dir)) return;
    memcpy(dir, g_rename_path, (size_t)dl);
    dir[dl] = 0;

    char newp[1024];
    files_path_join(newp, sizeof(newp), dir, g_rename_buf);
    {
        // Element d'ARCHIVE : le zip est reecrit (en tache de fond) ; le re-scan qui suit le
        // resultat montrera le nouveau nom.
        char zp_[1024], zi_[1024];
        if (zipops_item(g_rename_path, zp_, sizeof(zp_), zi_, sizeof(zi_))) {
            const char *f1 = g_rename_path, *t1 = newp;
            if (zipops_rename(&f1, &t1, 1) && strcmp(dir, P->dir) == 0) {
                // Comme pour un fichier : le re-scan cherchera la ligne sous son nouveau nom.
                snprintf(P->rename_from, sizeof(P->rename_from), "%s", leaf);
                snprintf(P->rename_to,   sizeof(P->rename_to),   "%s", g_rename_buf);
            }
            return;
        }
    }
    if (!fileops_rename(g_rename_path, newp, g_hwnd)) {
        // DIRE pourquoi. Le shell affichait sa propre boite de dialogue ; en renommant nous-memes
        // c'est a nous de parler, sans quoi la touche Entree n'aurait tout simplement aucun effet.
        DWORD e = fileops_rename_last_error();
        const char *why = (e == ERROR_ALREADY_EXISTS || e == ERROR_FILE_EXISTS) ? tr(STR_RENAME_EXISTS)
                        : (e == ERROR_ACCESS_DENIED)                            ? tr(STR_OPEN_DENIED)
                        : (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) ? tr(STR_OPEN_NOTFOUND)
                        : NULL;
        if (why) app_toast(tr(STR_RENAME_FAIL_NAMED),
                           g_rename_buf, why);
        if (e) LOG("renommage refuse : \"%s\" -> \"%s\" (code %lu)", g_rename_path, newp, (unsigned long)e);
        return;
    }
    {
        // Les marques posees par l'utilisateur suivent l'element : renommer ne fait pas de lui un
        // autre fichier. A faire AVANT le re-scan -- celui-ci elague ce qu'il ne retrouve pas, et
        // trouverait justement l'ancien nom absent.
        labelcolor_rename(g_rename_path, newp);
        itemorder_rename(dir, leaf, g_rename_buf);
        settings_mark_dirty();
        // Le rafraichissement qui suit va chercher chaque ligne par son NOM. On lui dit lequel a
        // change, sinon il conclura a une disparition. Seulement si l'element est dans le dossier
        // du panneau : en vue arbre il peut etre bien plus bas, et la traduction ne s'y applique
        // pas -- c'est le chemin, non le nom, qui y designe une ligne.
        if (strcmp(dir, P->dir) == 0) {
            snprintf(P->rename_from, sizeof(P->rename_from), "%s", leaf);
            snprintf(P->rename_to,   sizeof(P->rename_to),   "%s", g_rename_buf);
        }
        // Journal d'annulation. Un renommage est le seul cas ou les deux chemins sont connus
        // AVANT d'appeler le shell : il n'y a pas de collision a resoudre, donc rien a
        // apprendre de son sink.
        {
            struct FopMove mv;
            snprintf(mv.src, sizeof(mv.src), "%s", g_rename_path);
            snprintf(mv.dst, sizeof(mv.dst), "%s", newp);
            undo_record(UNDO_RENAME, &mv, 1, 0);
        }
        // Le dossier qui CONTIENT l'element renomme peut etre une branche depliee de l'arbre,
        // dont la liste est en cache : refresh_current_dir ne la touche pas. Sans ce rechargement
        // l'ancien nom resterait affiche alors que le disque a change.
        if (P->disp_active) tree_rescan_path(P, dir);
        refresh_current_dir();
    }
}

// "Nouveau > <modele>" : le handler shell nous a donne la LISTE (libelles localises, icones,
// extension via son verbe) ; la CREATION est a nous -- son InvokeCommand renvoie E_FAIL tant
// qu'on ne lui fournit pas un site IShellView. On produit le meme resultat que l'Explorateur :
// "Nouveau <libelle><ext>" en nom unique, contenu issu du modele ShellNew, puis renommage inline.
void create_new_from_template(int idx) {
    if (zipops_new(P->dir, 0)) { (void)idx; return; }
    if (idx < 0 || idx >= g_shellnew_n || P->search_mode) return;
    const char *ext = g_shellnew_ext[idx];
    if (ext[0] != '.') {   // "Raccourci" & co : pas d'extension exploitable -> assistant du shell
        shellnew_invoke(g_shellnew_cmd[idx], g_hwnd);
        refresh_current_dir();
        return;
    }
    char stem[256];
    snprintf(stem, sizeof(stem), tr(STR_NEW_FMT), g_shellnew_label[idx]);   // "Nouveau %s" : l'ordre est celui de la langue

    char name[768], path[1024];
    int n = 1;
    do {
        fileops_new_name(name, sizeof(name), stem, ext, n);
        files_path_join(path, sizeof(path), P->dir, name);
        n++;
    } while (fileops_exists(path));

    if (shellnew_create(ext, path)) {
        snprintf(g_rename_pending, sizeof(g_rename_pending), "%s", name);
        snprintf(g_rename_pending_dir, sizeof(g_rename_pending_dir), "%s", P->dir);
        refresh_current_dir();
    }
}

// Cree un dossier (is_dir=1) ou un fichier vide dans le dossier courant, avec un
// nom unique, puis re-scanne. La nouvelle entree sera selectionnee + renommee a
// l'arrivee du scan (g_rename_pending, consomme dans consume_scan_result).
void create_new_entry(int is_dir) {
    if (P->dir[0] == ':' && P->dir[1] == ':') return;   // "Ce PC", une collection, la corbeille : rien ne s'y cree
    if (zipops_new(P->dir, is_dir)) return;             // dans une archive : ecrit dans le zip
    const char *stem = is_dir ? tr(STR_MENU_NEWDIR) : tr(STR_MENU_NEWFILE);
    const char *ext  = is_dir ? "" : ".txt";

    char name[768], path[1024];
    int n = 1;
    do {
        fileops_new_name(name, sizeof(name), stem, ext, n);
        files_path_join(path, sizeof(path), P->dir, name);
        n++;
    } while (fileops_exists(path));

    int ok = is_dir ? fileops_create_dir(path) : fileops_create_file(path);
    if (ok) {
        snprintf(g_rename_pending, sizeof(g_rename_pending), "%s", name);
        snprintf(g_rename_pending_dir, sizeof(g_rename_pending_dir), "%s", P->dir);
        refresh_current_dir();   // le re-scan (ou celui du watcher) ouvrira le renommage
    }
}

// Execute l'action du menu contextuel (par id ACT_*, pas par position).
void menu_action(int action) {
    // COMPARER : retenir un dossier (l'element vise, ou le dossier courant pour le menu du fond),
    // ou comparer les deux dossiers selectionnes.
    if (action == ACT_CMP_PICK) {
        foldercmp_pick(g_menu_target >= 0 && g_menu_path[0] ? g_menu_path : P->dir);
        return;
    }
    if (action == ACT_CMP_BOTH) {
        const char **pp = NULL;
        if (collect_selected_paths(&pp) == 2) foldercmp_pick_both(pp[0], pp[1]);
        return;
    }
    // CORBEILLE. Les chemins qu'on y rassemble sont des chemins d'ORIGINE : ils ne designent
    // plus rien sur le disque. Copier, couper, ouvrir, renommer, en lire les proprietes
    // agiraient sur un fantome -- on ne garde que ce qui parle a la corbeille elle-meme.
    // Supprimer (la touche, le menu) y veut dire effacer pour de bon : c'est ce que fait
    // l'Explorateur, et il n'y a pas d'autre corbeille ou aller.
    if (strcmp(P->dir, BIN_PATH) == 0) {
        if (action == ACT_DELETE || action == ACT_DELETE_PERM) action = ACT_BIN_PURGE;
        if (action == ACT_BIN_RESTORE || action == ACT_BIN_PURGE) {
            const char **orig = NULL;
            int on = collect_selected_paths(&orig);
            if (on > 0) {
                FopCtx c = {0};
                c.pane = g_active;
                c.no_journal = 1;   // rien a annuler : ramener est deja l'annulation, purger est sans retour
                snprintf(c.dir, sizeof(c.dir), "%s", P->dir);
                if (action == ACT_BIN_RESTORE) fileops_restore(orig, on, g_hwnd, &c);
                else                           fileops_bin_purge(orig, on, g_hwnd, &c);
            }
            return;
        }
        if (action == ACT_BIN_EMPTY) {
            FopCtx c = {0};
            c.pane = g_active; c.no_journal = 1;
            snprintf(c.dir, sizeof(c.dir), "%s", P->dir);
            fileops_bin_empty(g_hwnd, &c);
            return;
        }
        if (action != ACT_REFRESH && action != ACT_COPYPATH) return;
    }
    // Selection de langue : action >= ACT_LANG_BASE. On change la langue, on reconstruit
    // la sidebar (ses libelles sont batis via tr() dans places_init) et on redessine.
    // L'UI etant immediate-mode, tout le reste se retraduit a la frame suivante.
    // "Nouveau > <modele>" : action = ACT_NEWFROM_BASE + index du modele. A tester AVANT
    // les plages plus basses (ACT_LANG_BASE...), sinon leur borne ouverte l'avale.
    // Popup d'options du CHEMIN : teste AVANT ACT_NEWFROM_BASE, dont la plage est ouverte vers
    // le haut et avalerait ces codes. On ne fait que poser la demande : les cibles (onglets,
    // volets, nouvelle fenetre) appartiennent a main.c, qui la consomme en fin de frame.
    if ((action >= ACT_PATH_SUBFOLDERS && action <= ACT_PATH_RECENTS) ||
        (action >= ACT_SB_EXPAND && action <= ACT_SB_COPYPATH)) {   // + menu de la barre laterale
        g_path_req = action;
        snprintf(g_path_req_dir, sizeof(g_path_req_dir), "%s", g_menu_path);
        return;
    }
    // Couleur de reperage. Testee AVANT ACT_NEWFROM_BASE, pour la meme raison que la popup du
    // chemin juste au-dessus : cette plage-la est ouverte vers le haut et avalerait nos codes.
    // Elle porte sur la SELECTION, comme copier/couper/supprimer -- un clic droit sur une ligne
    // deja selectionnee doit teindre tout le lot, pas la seule ligne visee. Repli sur
    // g_menu_path pour les menus sans selection (arbre, lecteur de la barre laterale).
    if (action >= ACT_LABEL_BASE && action <= ACT_LABEL_NONE) {
        unsigned argb = (action == ACT_LABEL_NONE) ? 0 : labelcolor_palette[action - ACT_LABEL_BASE];
        const char **sel = NULL;
        int sn = collect_selected_paths(&sel);
        if (sn > 0) for (int i = 0; i < sn; i++) labelcolor_set(sel[i], argb);
        else if (g_menu_path[0])                 labelcolor_set(g_menu_path, argb);
        settings_mark_dirty();
        g_dirty = 1;
        return;
    }
    // COLLECTIONS. Meme regle de portee que les couleurs : le menu agit sur la SELECTION, avec
    // repli sur l'element vise quand il n'y en a pas -- un clic droit sur une ligne deja prise
    // range tout le lot, pas la seule ligne pointee.
    if (action >= ACT_COL_BASE && action <= ACT_COL_REMOVE) {
        const char **sel = NULL;
        int sn = collect_selected_paths(&sel);
        if (action == ACT_COL_NEW) {
            // On ne cree pas ici : creer ouvre le panneau sur un champ de nom, et cette sequence
            // appartient a l'interface. On la DEMANDE, comme tout ce qui change l'etat pendant
            // qu'un menu se referme. La selection sera relue la-bas -- le menu ne l'a pas touchee.
            g_col_new_from_sel = 1;
            return;
        }
        int id = (action == ACT_COL_REMOVE) ? col_path_id(P->dir) : col_id_at(action - ACT_COL_BASE);
        if (id >= 0) {
            if (action == ACT_COL_REMOVE) {
                if (sn > 0) for (int i = 0; i < sn; i++) col_remove(id, sel[i]);
                else if (g_menu_path[0])                 col_remove(id, g_menu_path);
                refresh_current_dir();   // on est DEDANS : le listing doit perdre les lignes retirees
            } else {
                // Case du menu : pose sur tout le lot, ou retire si tout le lot l'avait deja.
                const char *one = g_menu_path;
                int r = (sn > 0) ? col_toggle(id, sel, sn) : (one[0] ? col_toggle(id, &one, 1) : 0);
                // Retiree de l'etiquette qu'on regarde : le listing doit perdre ces lignes.
                if (r < 0 && col_path_id(P->dir) == id) refresh_current_dir();
            }
            settings_mark_dirty();
        }
        g_dirty = 1;
        return;
    }
    // Rangement manuel : meme precaution de plage que ci-dessus, et differe (cf. g_order_req).
    if (action == ACT_ORDER_UP || action == ACT_ORDER_DOWN) {
        g_order_req = (action == ACT_ORDER_UP) ? -1 : +1;
        return;
    }
    if (action >= ACT_NEWFROM_BASE) { create_new_from_template(action - ACT_NEWFROM_BASE); return; }
    if (action >= ACT_LANG_BASE && action < ACT_LANG_BASE + LANG_COUNT) {
        i18n_set_lang((Lang)(action - ACT_LANG_BASE));
        g_lang_explicit = 1;
        places_init();
        g_dirty = 1;
        return;
    }

    int t = g_menu_target;
    const char **paths = NULL;
    int n;
    switch (action) {
        case ACT_OPEN:
            if (g_menu_tree) {                                       // arbre : ouvrir via le chemin (gere les enfants)
                snprintf(g_tree_open_path, sizeof(g_tree_open_path), "%s", g_menu_path);
                g_tree_open_is_dir = g_menu_is_dir;
            } else if (t >= 0 && t < pane_list(P)->count) g_nav_into = t;   // dossier -> entrer ; fichier -> ouvrir (gere la recherche)
            else if (g_menu_path[0]) snprintf(g_nav_path, sizeof(g_nav_path), "%s", g_menu_path);  // pas d'entree (ex: lecteur "Ce PC") -> naviguer vers le chemin
            break;
        case ACT_COPY:
        case ACT_CUT:
            // Elements d'archive : publies en fichiers virtuels, que l'Explorateur sait coller.
            n = collect_selected_paths(&paths);
            if (n > 0 && !(arcclip_wanted(paths, n) && arcclip_set(paths, n, action == ACT_CUT)))
                fileops_clipboard_set(paths, n, action == ACT_CUT, g_hwnd);
            break;
        case ACT_PASTE_SHORTCUT: {
            // Dossier ordinaire seulement : un raccourci se range sur un disque, pas dans une
            // archive, une collection, "Ce PC" ou une liste de resultats.
            char zp_[1024], zi_[1024];
            if (P->search_mode || P->is_thispc || P->dir[0] == ':' ||
                zipops_split(P->dir, zp_, sizeof(zp_), zi_, sizeof(zi_))) break;
            StrList cl;
            int cmove = 0, cn = fileops_clipboard_get(g_hwnd, &cl, &cmove);
            if (cn > 0 && fileops_make_shortcuts((const char *const *)cl.v, cn, P->dir) > 0)
                refresh_current_dir();
            strlist_free(&cl);
            break;
        }
        case ACT_DUPLICATE: {
            // Chaque element est copie DANS SON PROPRE dossier : le moteur nomme alors la copie
            // "x - Copie", comme un collage au meme endroit, et l'annulation la connait. En
            // recherche, les elements viennent de dossiers differents -- un envoi par dossier,
            // en regroupant les voisins (les resultats arrivent dossier par dossier).
            char zp_[1024], zi_[1024];
            if (P->is_thispc || (!P->search_mode && (P->dir[0] == ':' ||
                zipops_split(P->dir, zp_, sizeof(zp_), zi_, sizeof(zi_))))) break;
            n = collect_selected_paths(&paths);
            for (int i = 0; i < n; ) {
                char par[1024];
                snprintf(par, sizeof(par), "%s", paths[i]);
                char *bs = strrchr(par, '\\');
                if (!bs) { i++; continue; }
                if (bs > par && bs[-1] == ':') bs[1] = 0; else *bs = 0;   // "C:\x" -> "C:\"
                size_t pl = strlen(par);
                int j = i + 1;
                while (j < n && _strnicmp(paths[j], par, pl) == 0 &&
                       (paths[j][pl] == '\\' ? strchr(paths[j] + pl + 1, '\\') == NULL
                                             : par[pl - 1] == '\\' && strchr(paths[j] + pl, '\\') == NULL)) j++;
                FopCtx c = {0};
                c.pane = g_active;
                snprintf(c.dir, sizeof(c.dir), "%s", par);
                fileops_copy_move(paths + i, j - i, par, 0, g_hwnd, &c);
                i = j;
            }
            break;
        }
        case ACT_PASTE: {
            // Destination : le dossier clique si "Coller" vient de SON menu (g_paste_dest, a
            // usage unique), sinon le dossier courant.
            char dst[1024];
            snprintf(dst, sizeof(dst), "%s", g_paste_dest[0] ? g_paste_dest : P->dir);
            int into_cur = !g_paste_dest[0] || _stricmp(g_paste_dest, P->dir) == 0;
            g_paste_dest[0] = 0;
            // Dossier d'ARCHIVE : c'est nous qui ecrivons dans le zip (app/zipops.c). Elements
            // d'archive dans le presse-papier : c'est nous qui les extrayons (Couper = deplacer).
            {
                char zp_[1024], zi_[1024];
                StrList cl;
                int cmove = 0, cn = fileops_clipboard_get(g_hwnd, &cl, &cmove);
                char **cp = cl.v;
                int virt = 0;
                for (int i = 0; i < cn && !virt; i++) virt = zipops_item(cp[i], zp_, sizeof(zp_), zi_, sizeof(zi_));
                int into = cn > 0 && zipops_split(dst, zp_, sizeof(zp_), zi_, sizeof(zi_));
                if (into)      zipops_add(dst, (const char *const *)cp, cn, cmove);
                else if (virt) zipops_extract(dst, (const char *const *)cp, cn, cmove);
                strlist_free(&cl);
                if (into || virt) break;
            }
            // Fichiers VIRTUELS (copies dans une session Bureau a distance, RustDesk, une piece
            // jointe...) : ils n'existent sur aucun disque d'ici, c'est nous qui les ecrivons.
            if (!IsClipboardFormatAvailable(CF_HDROP) && dragdrop_paste_virtual(dst)) break;
            FopCtx c = {0};
            c.pane = g_active;
            snprintf(c.dir, sizeof(c.dir), "%s", dst);
            if (fileops_paste(dst, g_hwnd, &c)) {
                if (P->search_mode && into_cur) {
                    // Le fichier est colle dans le dossier de depart de la recherche
                    // (search_root = P->dir), INVISIBLE dans la vue resultats. On QUITTE donc
                    // la recherche pour que le user voie le collage. Cette sortie est
                    // IMMEDIATE : elle repond a l'intention de l'utilisateur, pas au resultat
                    // de l'operation. Le rafraichissement, lui, attend la fin (fileops_pump).
                    cancel_search(P, g_active);
                    P->search_mode = 0;
                }
            }
            break;
        }
        case ACT_DELETE_PERM:
            // Maj+Suppr : tout part, sans corbeille. On ne fait que DEMANDER -- la question se
            // pose hors frame, et c'est elle qui soumettra.
            n = collect_selected_paths(&paths);
            if (n > 0 && zipops_delete(paths, n)) break;   // dans une archive : annulable, sans question
            if (n > 0) {
                int *sel = NULL, sel_n = 0;
                if (P->search_mode) {
                    sel = (int *)malloc(sizeof(int) * (size_t)P->search_filtered_count);
                    if (sel)
                        for (int i = 0; i < P->search_filtered_count; i++)
                            if (P->search_files.entries[P->search_filtered[i]].selected)
                                sel[sel_n++] = i;
                }
                delperm_request(paths, n, 0, sel, sel_n);
                free(sel);
            }
            break;
        case ACT_DELETE:
            n = collect_selected_paths(&paths);
            if (n > 0 && zipops_delete(paths, n)) break;   // dans une archive : retire du zip
            if (n > 0) {
                FopCtx c = {0};
                c.pane = g_active;
                c.gen  = P->search_mode ? P->search_gen : 0;
                snprintf(c.dir, sizeof(c.dir), "%s", P->dir);
                // En recherche, rien ne rafraichit la vue toute seule (re-indexer coute une
                // passe complete). On capture donc MAINTENANT les lignes visees, et on les
                // retirera a l'arrivee du resultat -- pas "celles qui seront selectionnees a
                // ce moment-la", qui peuvent etre tout autre chose : l'interface reste vivante
                // pendant l'operation, l'utilisateur peut selectionner ailleurs entre-temps.
                int *sel = NULL, sel_n = 0;
                if (P->search_mode) {
                    sel = (int *)malloc(sizeof(int) * (size_t)P->search_filtered_count);
                    if (sel)
                        for (int i = 0; i < P->search_filtered_count; i++)
                            if (P->search_files.entries[P->search_filtered[i]].selected)
                                sel[sel_n++] = i;
                }
                // PARTITION. La corbeille pour ce que le shell sait designer ; pour le reste elle
                // est hors d'atteinte -- lui seul sait y envoyer -- donc on POSE LA QUESTION au
                // lieu d'ecarter en silence. Les deux tableaux avancent du meme pas : `sel` est
                // bati dans l'ordre exact ou collect_selected_paths a pose les chemins.
                const char **keep = (const char **)malloc(sizeof(char *) * (size_t)n);
                const char **hard = (const char **)malloc(sizeof(char *) * (size_t)n);
                int *ksel = (sel_n > 0) ? (int *)malloc(sizeof(int) * (size_t)n) : NULL;
                int *hsel = (sel_n > 0) ? (int *)malloc(sizeof(int) * (size_t)n) : NULL;
                if (keep && hard) {
                    int kn = 0, hn = 0;
                    for (int i = 0; i < n; i++) {
                        int bad = files_name_shell_hostile(paths[i]);
                        int   *dn  = bad ? &hn   : &kn;
                        const char **dst = bad ? hard : keep;
                        int   *ds  = bad ? hsel : ksel;
                        dst[*dn] = paths[i];
                        if (ds && i < sel_n) ds[*dn] = sel[i];
                        (*dn)++;
                    }
                    if (kn > 0) fileops_delete(keep, kn, g_hwnd, &c, ksel, ksel ? kn : 0);
                    if (hn > 0) delperm_request(hard, hn, 1, hsel, hsel ? hn : 0);
                } else {
                    fileops_delete(paths, n, g_hwnd, &c, sel, sel_n);   // repli : rien de trie
                }
                free(keep); free(hard); free(ksel); free(hsel);
                free(sel);
            }
            break;
        case ACT_RENAME:
            g_rename_batch = (pane_sel_count(P, 2) >= 2);
            // En arbre, g_menu_path porte deja le chemin absolu de la ligne visee, a n'importe
            // quelle profondeur : plus besoin d'un indice, donc plus de limite a la racine.
            if (g_menu_tree) start_rename_path(g_menu_path);
            else             start_rename(t);
            break;
        case ACT_SAFERENAME: command_app_action(CMDA_SAFERENAME); break;
        case ACT_ZIP_EXTRACT_HERE:
        case ACT_ZIP_EXTRACT_TO:
            if (g_menu_path[0]) zipops_extract_all(g_menu_path, action == ACT_ZIP_EXTRACT_TO);
            break;
        case ACT_ZIP_COMPRESS:
        case ACT_TGZ_COMPRESS: {
            int (*fn)(const char *const *, int, const char *) = action == ACT_TGZ_COMPRESS ? zipops_compress_tgz : zipops_compress;
            n = collect_selected_paths(&paths);
            if (n > 0) fn(paths, n, g_menu_path);
            else if (g_menu_path[0]) { const char *one = g_menu_path; fn(&one, 1, g_menu_path); }
            break;
        }
        case ACT_NEWDIR:  create_new_entry(1); break;
        case ACT_NEWFILE: create_new_entry(0); break;
        case ACT_REFRESH: refresh_current_dir(); break;
        case ACT_COPYPATH: {
            n = collect_selected_paths(&paths);
            if (n > 0) {
                int cap = n * 1100 + 1;
                char *buf = arena_push_array(&g_frame_arena, char, cap);
                int off = 0;
                for (int i = 0; i < n; i++)   // un chemin par ligne, entre guillemets (facon Explorateur)
                    off += snprintf(buf + off, (size_t)(cap - off), "%s\"%s\"", i ? "\r\n" : "", paths[i]);
                fileops_copy_text(buf, g_hwnd);
            }
            break;
        }
        case ACT_PROPERTIES: {
            // Menu du FOND (target < 0) : proprietes du DOSSIER COURANT (g_menu_path), meme si
            // des lignes sont encore selectionnees --/l'Explorateur.
            if (t < 0 && !g_menu_tree && g_menu_path[0]) { properties_reported(g_menu_path); break; }
            n = collect_selected_paths(&paths);
            if (n > 0) properties_reported(paths[0]);
            else if (g_menu_path[0]) properties_reported(g_menu_path);  // pas de selection (vue "Ce PC") -> proprietes du chemin
            break;
        }
        case ACT_OPENTARGET: {   // .lnk : resoudre la CIBLE, aller a son dossier, l'y selectionner
            // GUID locaux (uuid.lib pas garanti au link, meme parade que dragdrop.c).
            static const GUID s_CLSID_ShellLink =
                { 0x00021401, 0x0000, 0x0000, { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
            static const GUID s_IID_IShellLinkW =
                { 0x000214F9, 0x0000, 0x0000, { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
            static const GUID s_IID_IPersistFile =
                { 0x0000010b, 0x0000, 0x0000, { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
            if (!g_menu_path[0]) break;
            wchar_t wl[1024];
            if (MultiByteToWideChar(CP_UTF8, 0, g_menu_path, -1, wl, 1024) <= 0) break;
            IShellLinkW *sl = NULL;
            if (SUCCEEDED(CoCreateInstance(&s_CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER,
                                           &s_IID_IShellLinkW, (void **)&sl)) && sl) {
                IPersistFile *pf = NULL;
                if (SUCCEEDED(sl->lpVtbl->QueryInterface(sl, &s_IID_IPersistFile, (void **)&pf)) && pf) {
                    wchar_t wt[1024]; wt[0] = 0;
                    if (SUCCEEDED(pf->lpVtbl->Load(pf, wl, 0)) &&
                        SUCCEEDED(sl->lpVtbl->GetPath(sl, wt, 1024, NULL, SLGP_UNCPRIORITY)) && wt[0]) {
                        char full[1024];
                        if (WideCharToMultiByte(CP_UTF8, 0, wt, -1, full, sizeof(full), NULL, NULL) > 0) {
                            char *bs = strrchr(full, '\\');
                            if (bs) {
                                char tname[520];
                                snprintf(tname, sizeof(tname), "%s", bs + 1);
                                int keep = (int)(bs - full);
                                if (keep == 2 && full[1] == ':') keep = 3;   // racine : garder "C:\"
                                full[keep] = 0;
                                locnav_request(full, tname);
                            }
                        }
                    }
                    pf->lpVtbl->Release(pf);
                }
                sl->lpVtbl->Release(sl);
            }
            break;
        }
        default: break;
    }
}
