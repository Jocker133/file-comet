// app/gotopop.c -- popup ALLER A : emplacements (recents, marque-pages, lecteurs, dossiers) et
// recherche dans l'index des noms. Etat, liste et dessin ; le clavier est dans main.c.

#include <stdio.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "ui.h"          // push_rect, push_ring4, push_icon
#include "widgets.h"     // cartes, boutons
#include "field.h"       // champ de saisie dessine
#include "popup.h"       // animation d'ouverture
#include "palkit.h"      // outils communs des palettes
#include "menu.h"        // icones (ICON_M_*, glyphs.h)
#include "i18n.h"
#include "utf8.h"
#include "ui_state.h"    // souris, arenes, polices
#include "query.h"       // analyse de la requete
#include "icons.h"       // icones du systeme (lecteurs, dossiers)
#include "places.h"      // lecteurs et emplacements
#include "collections.h" // etiquettes
#include "nameindex.h"   // index des noms (recherche "tout le disque")
#include "gotopop.h"

// Fichier ou dossier, au moment de l'ACTIVER : un seul chemin, celui qu'on vient de choisir. Un
// element introuvable est traite en fichier -- l'ouvrir dit qu'il manque, naviguer dedans non.
int goto_is_file(int kind, const char *path) {
    if (kind != GOTO_KIND_UNKNOWN) return kind;
    wchar_t w[1024];
    DWORD a = files_long_wpath(path, w, 1024) ? GetFileAttributesW(w) : INVALID_FILE_ATTRIBUTES;
    return a == INVALID_FILE_ATTRIBUTES || !(a & FILE_ATTRIBUTE_DIRECTORY);
}

// Pour l'icone seulement : un membre d'etiquette sans extension est vraisemblablement un dossier.
int goto_dir_hint(const GotoRow *r) {
    if (r->is_file != GOTO_KIND_UNKNOWN) return !r->is_file;
    return strchr(r->label, '.') == NULL;
}

// Ecart entre le BAS du nom d'un lecteur et sa jauge de remplissage. Le nom ne se centre pas
// dans la ligne, ce qui ne laisserait rien sous lui : sur un lecteur il se pose AU-DESSUS DE LA
// JAUGE, et c'est cet ecart-la qui decide de sa hauteur.
#define DRIVE_GAUGE_GAP (4.0f * g_dpi_scale)

// =============================== § Etat ====================================

// Popup "Aller a..." (Go To) : grosse boite centree, recherche + liste des emplacements
// (marque-pages + raccourcis), navigation clavier. Etat lu par window_proc (clavier modal).
int   g_goto_open = 0;
static char  g_goto_query[128] = "";
static EditField g_goto_fld;     // le champ (dessin seulement, cf. palette_field)
// Ce qui se SURLIGNE dans les resultats : le premier terme de nom de la requete analysee, pas la
// frappe entiere -- "rapport 2024" ou "b.bat -tag:x" ne se trouvent jamais d'un bloc dans un nom.
static char  g_goto_hl[128] = "";
// Jetons ECRITS PAR LES PASTILLES, tenus a l'ecart de la frappe. Ils vivaient dans le champ, ou
// ils encombraient la lecture et, surtout, se collaient a la lettre suivante : taper "n" apres
// avoir clique Documents donnait "type:documentn", qui ne veut plus rien dire. Le bandeau montre
// deja l'etat des filtres juste sous le champ -- les cacher du texte ne les rend pas invisibles.
// Une requete TAPEE a la main ("type:image") continue de marcher : les deux sources sont
// concatenees avant l'analyse.
static char  g_goto_ftags[96] = "";
// Derniere recherche NON VIDE. Rouvrir le panneau repart d'un champ vide -- c'est le bon defaut,
// on l'ouvre presque toujours pour chercher autre chose. Mais quand on l'a ferme par erreur, ou
// qu'on veut rejouer la meme recherche apres avoir navigue, tout retaper est une punition.
// Fleche haut sur un champ VIDE la restitue : c'est le geste du terminal, que personne n'a besoin
// d'apprendre.
static char  g_goto_lastq[128] = "";
static int   g_goto_caret = 0;          // curseur dans le champ (offset d'octet)
static int   g_goto_sel = 0;            // index selectionne (dans la liste filtree)
static int   g_goto_count = 0;          // nb d'entrees filtrees (pose a la frame)
static unsigned char g_goto_hdr[BOOKMARK_MAX + 128] = {0};  // 1 = ligne k est un en-tete de section
static signed char   g_goto_sec[BOOKMARK_MAX + 128] = {0};  // index de section de la ligne k (en-tete) ; -1 = item

static unsigned char g_goto_collapsed[GS_COUNT] = { 0 };
static char  g_goto_sel_path[1024] = "";// chemin de l'entree selectionnee (pose a la frame)
static int   g_goto_sel_isfile = 0;     // 1 = l'entree selectionnee est un FICHIER (Entree = ouvrir)
static ScrollView g_goto_sv;
static float g_goto_scroll = 0.0f;
static float g_goto_h = 0.0f;           // hauteur ANIMEE du popup (s'ajuste au contenu ; 0 = a (re)initialiser)
static float g_goto_open_t = 0.0f;      // progression de l'animation d'OUVERTURE (0 -> 1 ; fondu + glissement)
static int   g_goto_fresh = 0;          // popup juste ouvert -> poser le focus sur le 1er ITEM (pas un en-tete)
static float g_goto_rx, g_goto_ry, g_goto_rw, g_goto_rh;   // rect du popup (frame courante)
static int   g_goto_page = 8;           // lignes par page (PgUp / PgDn), pose au dessin

// =============================== § Liste ===================================

int mouse_over_goto(void) {
    return g_goto_open && g_mouse_x >= g_goto_rx && g_mouse_x < g_goto_rx + g_goto_rw &&
           g_mouse_y >= g_goto_ry && g_mouse_y < g_goto_ry + g_goto_rh;
}

// Sous-chaine insensible a la casse (ASCII) : 1 si `needle` est dans `hay`.
int goto_ci_contains(const char *hay, const char *needle) {
    if (!needle[0]) return 1;
    for (const char *h = hay; *h; h++) {
        const char *a = h, *b = needle;
        while (*a && *b) {
            char ca = (*a >= 'A' && *a <= 'Z') ? (char)(*a + 32) : *a;
            char cb = (*b >= 'A' && *b <= 'Z') ? (char)(*b + 32) : *b;
            if (ca != cb) break;
            a++; b++;
        }
        if (!*b) return 1;
    }
    return 0;
}

// Comme goto_ci_contains, mais renvoie la PLAGE d'octets du match dans `hay` (surlignage).
static int goto_ci_find(const char *hay, const char *needle, int *lo, int *hi) {
    if (!needle[0]) return 0;
    for (const char *h = hay; *h; h++) {
        const char *a = h, *b = needle;
        while (*a && *b) {
            char ca = (*a >= 'A' && *a <= 'Z') ? (char)(*a + 32) : *a;
            char cb = (*b >= 'A' && *b <= 'Z') ? (char)(*b + 32) : *b;
            if (ca != cb) break;
            a++; b++;
        }
        if (!*b) { *lo = (int)(h - hay); *hi = (int)(a - hay); return 1; }
    }
    return 0;
}

// Une ligne LOCALE (recent, marque-page, lecteur, emplacement) survit-elle a la requete ?
// Ces lignes sont TOUTES des dossiers : un filtre de categorie les ecarte donc en bloc, et c'est
// bien ce qu'on veut -- demander les images ne doit pas laisser trainer des lecteurs au milieu.
static int goto_q_keep(const Query *q, const char *label, const char *path) {
    if (!query_shape_ok(q, label, 1)) return 0;
    if (query_has_tags(q) && !query_tags_ok(q, path)) return 0;
    for (int t = 0; t < q->inc_n; t++)
        if (!goto_ci_contains(label, q->inc_raw[t]) && !goto_ci_contains(path, q->inc_raw[t])) return 0;
    for (int t = 0; t < q->exc_n; t++)
        if (goto_ci_contains(label, q->exc_raw[t]) || goto_ci_contains(path, q->exc_raw[t])) return 0;
    return 1;
}

// Construit la liste FILTREE, groupee en SECTIONS. Chaque section = un en-tete (is_header=1,
// non selectionnable, repliable) suivi de ses items. Une section REPLIEE n'emet que son
// en-tete. Quand un filtre est actif, on APLATIT (aucun en-tete, juste les resultats). Une
// section sans aucun item voit son en-tete retire. Renvoie le nombre de lignes.
int goto_build(GotoRow *out, int cap, const char *q, const char *tags, char *hl, int hlcap) {
    int n = 0;
    // Ce sur quoi on cherche vraiment : ce qui est tape, plus ce que les pastilles ont pose.
    char effq[224];
    if (q[0] && tags[0]) snprintf(effq, sizeof(effq), "%s %s", q, tags);
    else snprintf(effq, sizeof(effq), "%s", tags[0] ? tags : q);
    int filtering = effq[0] != 0;
    Query gq; query_parse(&gq, effq);
    if (hl && hlcap > 0) snprintf(hl, (size_t)hlcap, "%s", gq.inc_n > 0 ? gq.inc_raw[0] : "");

    // --- Section "Recents" (dossiers recemment ouverts, plus recent en tete) ---
    {
        int hdr = -1, coll = g_goto_collapsed[GS_RECENTS];
        if (!filtering && n < cap) { hdr = n; out[n++] = (GotoRow){ tr(STR_SIDEBAR_RECENTS), "", 0,0,0,0, 0, 1, GS_RECENTS, ICON_CLOCK }; }
        // Libelles des recents (les lignes n'en gardent qu'un pointeur) : nom localise d'un dossier
        // connu, et precision d'un homonyme -- "output · disney", comme dans la barre laterale.
        // (Declare AVANT le test : place entre lui et la boucle, il etait seul gouverne par le if --
        // la boucle tournait toujours et "Recents" ne se repliait jamais.)
        static char rec_lbl[RECENTS_MAX][200];
        if (filtering || !coll)
        for (int i = 0; i < recents_count() && n < cap; i++) {
            const char *p = recents_at(i);
            int tp = (_stricmp(p, THISPC_PATH) == 0);           // recent "Ce PC" : libelle traduit + glyphe
            char lb[80], hint[80];
            const char *base = recent_label(i, lb, sizeof(lb));
            if (recent_hint(i, hint, sizeof(hint))) snprintf(rec_lbl[i], sizeof(rec_lbl[i]), "%s \xC2\xB7 %s", base, hint);
            else                                    snprintf(rec_lbl[i], sizeof(rec_lbl[i]), "%s", base);
            const char *label = rec_lbl[i];
            if (filtering && !goto_q_keep(&gq, label, p)) continue;
            float u0 = 0, v0 = 0, u1 = 0, v1 = 0;
            if (!tp) icons_get_path_lazy(p, 1, &u0, &v0, &u1, &v1);   // un recent peut etre sur un NAS endormi
            out[n++] = (GotoRow){ label, p, u0, v0, u1, v1, tp, 0, -1, 0 };
        }
        if (hdr >= 0 && recents_count() == 0) out[hdr].dim = 1;   // vide -> en-tete grisee
    }

    // --- Section "Marque-pages" ---
    {
        int hdr = -1, coll = g_goto_collapsed[GS_BOOKMARKS];
        if (!filtering && n < cap) { hdr = n; out[n++] = (GotoRow){ tr(STR_SIDEBAR_BOOKMARKS), "", 0,0,0,0, 0, 1, GS_BOOKMARKS, ICON_BOOKMARK }; }
        if (filtering || !coll)
        for (int i = 0; i < g_bm_n && n < cap; i++) {
            if (filtering && !goto_q_keep(&gq, g_bm[i].label, g_bm[i].path)) continue;
            out[n++] = (GotoRow){ g_bm[i].label, g_bm[i].path, g_bm[i].u0, g_bm[i].v0, g_bm[i].u1, g_bm[i].v1, g_bm[i].is_thispc, 0, -1, 0 };
        }
        if (hdr >= 0 && g_bm_n == 0) out[hdr].dim = 1;   // vide -> en-tete grisee (, plus retiree)
    }

    int np = 0; const Place *pl = places_list(&np);

    // --- Section "Stockage" : les lecteurs ---
    {
        int hdr = -1, coll = g_goto_collapsed[GS_STORAGE];
        if (!filtering && n < cap) { hdr = n; out[n++] = (GotoRow){ tr(STR_SIDEBAR_STORAGE), "", 0,0,0,0, 0, 1, GS_STORAGE, ICON_STORAGE }; }
        if (filtering || !coll)
        for (int i = 0; i < np && n < cap; i++) {
            if (!pl[i].is_drive || !pl[i].path[0]) continue;
            if (filtering && !goto_q_keep(&gq, pl[i].label, pl[i].path)) continue;
            // La JAUGE n'a de sens que dans la section "Stockage", ou l'on vient justement voir
            // l'etat des lecteurs. En resultat de RECHERCHE, la ligne repond a "ou veux-tu
            // aller ?" : le taux de remplissage n'est pas la reponse, et il forcait un lecteur a
            // se dessiner autrement que ses voisins dans une liste ou tout doit se lire pareil.
            // Sans jauge, la ligne redevient une ligne ordinaire -- icone et nom centres, plus
            // rien a caser sous le texte, donc plus rien qui puisse deborder.
            out[n++] = (GotoRow){ pl[i].label, pl[i].path, pl[i].u0, pl[i].v0, pl[i].u1, pl[i].v1,
                                  pl[i].is_thispc, 0, -1, 0, 0, !filtering, pl[i].fill, 0 };
        }
        if (hdr >= 0) { int has = 0; for (int i = 0; i < np; i++) if (pl[i].is_drive && pl[i].path[0]) { has = 1; break; }
                        if (!has) out[hdr].dim = 1; }
    }

    // --- Section "Emplacements" : Ce PC + dossiers utilisateur (ni en-tete, ni lecteur) ---
    {
        int hdr = -1, coll = g_goto_collapsed[GS_PLACES];
        if (!filtering && n < cap) { hdr = n; out[n++] = (GotoRow){ tr(STR_SIDEBAR_PLACES), "", 0,0,0,0, 0, 1, GS_PLACES, ICON_SB_QUICKACCESS }; }
        if (filtering || !coll)
        for (int i = 0; i < np && n < cap; i++) {
            if (pl[i].is_header || pl[i].is_drive || pl[i].is_netadd || !pl[i].path[0]) continue;
            if (filtering && !goto_q_keep(&gq, pl[i].label, pl[i].path)) continue;
            out[n++] = (GotoRow){ pl[i].label, pl[i].path, pl[i].u0, pl[i].v0, pl[i].u1, pl[i].v1, pl[i].is_thispc, 0, -1, 0 };
        }
        if (hdr >= 0) { int has = 0; for (int i = 0; i < np; i++) if (!pl[i].is_header && !pl[i].is_drive && !pl[i].is_netadd && pl[i].path[0]) { has = 1; break; }
                        if (!has) out[hdr].dim = 1; }
    }

    // --- Resultats de l'INDEX DISQUE (noms de TOUT le disque / Everything). Servis
    //     par le Go To (Ctrl+P) ET par le popup chemin du fil d'Ariane (il appelle goto_build).
    //     MEMOISE : la recherche lineaire (millions de noms) ne tourne que si la REQUETE change
    //     (ou si l'index a grossi, throttle 400 ms) -- jamais a chaque frame.
    if (filtering) {
        static NameHit ihits[300];
        static GotoRow irows[300];
        static char    ipool[300 * 300];   // chemins reconstruits (stables entre frames)
        static char    lastq[224] = "";
        static int     lastcount = -1, irn = 0;
        static unsigned lastgen = 0;
        static double  lastt = 0.0;
        int idxcount = nameindex_count();
        double nowt = now_ms();
        if (strcmp(lastq, effq) != 0 || lastgen != col_generation() ||
            (idxcount != lastcount && nowt - lastt > 400.0)) {
            snprintf(lastq, sizeof(lastq), "%s", effq);
            lastcount = idxcount; lastt = nowt; lastgen = col_generation();
            irn = 0;
            int pp = 0;
            if (query_has_tags(&gq) && gq.tag_inc_n > 0) {
                // ETIQUETTE exigee : les candidats sont ses membres, pas le disque entier. Le reste
                // de la requete (termes, nature, autres etiquettes) les trie ensuite.
                int first = -1;
                for (int b = 0; b < 64 && first < 0; b++) if ((gq.tag_inc_mask >> b) & 1u) first = b;
                int id = (first >= 0 && !gq.tag_never) ? col_id_at(first) : -1;
                for (int k = 0, m = col_item_count(id); k < m && irn < 300; k++) {
                    const char *mp = col_item(id, k);
                    const char *lbl = mp;
                    { const char *bs = strrchr(mp, '\\'); if (bs) lbl = bs + 1; }
                    // Fichier ou dossier ? Sans acces disque ici (un membre peut vivre sur un
                    // partage endormi) : l'extension pour le filtre, et la decision au clic.
                    int guess_dir = strchr(lbl, '.') == NULL;
                    if (!query_tags_ok(&gq, mp) || !query_match(&gq, lbl, guess_dir)) continue;
                    int fl = (int)strlen(mp) + 1;
                    if (pp + fl > (int)sizeof(ipool)) break;
                    memcpy(ipool + pp, mp, (size_t)fl);
                    lbl = ipool + pp + (lbl - mp);
                    irows[irn] = (GotoRow){ lbl, ipool + pp, 0, 0, 0, 0, 0, 0, -1, 0, GOTO_KIND_UNKNOWN };
                    irn++; pp += fl;
                }
            } else {
            // Sans etiquette exigee, l'index cherche sur le reste ; une etiquette EXCLUE ecarte
            // ensuite ses resultats, chemin par chemin.
            char needle[224], ftags[224];
            query_strip_tags(q, needle, (int)sizeof(needle));
            query_strip_tags(tags, ftags, (int)sizeof(ftags));
            int hn = nameindex_search(needle, ftags, ihits, 300);
            for (int k = 0; k < hn; k++) {
                char fullp[1024];
                if (!nameindex_path(ihits[k].gen, ihits[k].id, fullp, sizeof(fullp))) continue;
                if (gq.tag_exc_n > 0 && !query_tags_ok(&gq, fullp)) continue;
                int fl = (int)strlen(fullp) + 1;
                if (pp + fl > (int)sizeof(ipool)) break;
                memcpy(ipool + pp, fullp, (size_t)fl);
                // L'etiquette pointe dans NOTRE copie, pas dans le pool de l'index : le dernier
                // segment du chemin reconstruit EST le nom de l'entree, donc ca ne coute pas un
                // octet. Garder ihits[k].name ferait survivre un pointeur d'index a la frame qui
                // l'a lu, et interdirait a jamais de rendre la generation qui le porte.
                const char *lbl = ipool + pp;
                { const char *bs = strrchr(lbl, '\\'); if (bs) lbl = bs + 1; }
                irows[irn] = (GotoRow){ lbl, ipool + pp, 0, 0, 0, 0,
                                        0, 0, -1, 0, ihits[k].isdir ? 0 : 1 };
                irn++; pp += fl;
            }
            }
        }
        for (int k = 0; k < irn && n < cap; k++) out[n++] = irows[k];
    }
    return n;
}

// =============================== § Ouverture, clavier, molette ============

// Ouvre le popup sur un champ vide, la liste en tete (l'animation repart de zero).
void gotopop_open(void) {
    g_goto_open = 1; g_goto_query[0] = 0; g_goto_ftags[0] = 0; g_goto_caret = 0; g_goto_sel = 0;
    g_goto_scroll = 0.0f; g_goto_h = 0.0f; g_goto_open_t = 0.0f; g_goto_fresh = 1;
}

void goto_section_toggle(int sec) {
    if (sec >= 0 && sec < GS_COUNT) g_goto_collapsed[sec] = !g_goto_collapsed[sec];
}
int goto_section_collapsed(int sec) {
    return (sec >= 0 && sec < GS_COUNT) ? g_goto_collapsed[sec] : 0;
}

// Popup MODAL : fleches naviguent, Entree ouvre, Echap ferme ; la frappe (filtre) arrive par
// gotopop_char. Tout le reste est avale par l'appelant.
void gotopop_key(int vk, int ctrl) {
    // La selection traverse TOUTES les lignes (en-tetes inclus).
    int sel = g_goto_sel;
    int on_hdr = (sel >= 0 && sel < g_goto_count && g_goto_hdr[sel]);
    int sec    = (on_hdr && g_goto_sec[sel] >= 0) ? g_goto_sec[sel] : -1;
    switch (vk) {
        case VK_ESCAPE: g_goto_open = 0; break;
        case VK_UP:
            // Champ vide : la fleche haut ne peut pas remonter dans une liste ou la
            // selection est deja en tete, autant lui donner le role qu'elle a partout
            // ailleurs -- rappeler ce qu'on a tape la fois d'avant.
            if (!g_goto_query[0] && g_goto_lastq[0]) {
                snprintf(g_goto_query, sizeof(g_goto_query), "%s", g_goto_lastq);
                g_goto_sel = 0; g_goto_scroll = 0.0f;
            } else if (g_goto_sel > 0) g_goto_sel--;
            break;
        case VK_DOWN:   if (g_goto_sel < g_goto_count - 1) g_goto_sel++; break;
        case VK_PRIOR:  g_goto_sel = g_goto_sel - g_goto_page < 0 ? 0 : g_goto_sel - g_goto_page; break;
        case VK_NEXT:   g_goto_sel = g_goto_sel + g_goto_page > g_goto_count - 1 ? g_goto_count - 1 : g_goto_sel + g_goto_page;
                        if (g_goto_sel < 0) g_goto_sel = 0;
                        break;
        case VK_TAB:    goto_section_toggle(sec); break;
        case VK_RETURN:
            if (on_hdr) {                       // en-tete focalise : Entree = plier/deplier
                goto_section_toggle(sec);
            } else if (g_goto_sel_path[0]) {    // item : ouvrir + fermer le popup
                if (goto_is_file(g_goto_sel_isfile, g_goto_sel_path))   // FICHIER : OUVRIR (pas naviguer)
                    open_file_reported(g_goto_sel_path);
                else if (ctrl)                          // Ctrl+Entree : ouvrir dans un NOUVEL onglet
                    snprintf(g_newtab_path, sizeof(g_newtab_path), "%s", g_goto_sel_path);
                else                                    // Entree : ouvrir dans l'onglet courant
                    snprintf(g_nav_path, sizeof(g_nav_path), "%s", g_goto_sel_path);
                g_goto_open = 0;
            } else {
                g_goto_open = 0;
            }
            break;
        default: break;
    }
}

// La frappe alimente le champ de recherche (filtre).
void gotopop_char(unsigned c) {
    if (c == '\b') {
        if (g_goto_query[0]) {
            int p = utf8_prev(g_goto_query, (int)strlen(g_goto_query));
            g_goto_query[p] = 0; g_goto_sel = 0;
        }
    } else if (c == 27) {
        g_goto_open = 0;
    } else if (c >= 32 && c != 127 && (c < 0xD800 || c > 0xDFFF)) {
        utf8_insert_cp(g_goto_query, (int)sizeof(g_goto_query), (int)strlen(g_goto_query), c);
        g_goto_sel = 0;
    }
    // La memoire suit la frappe et ne retient que du non-vide : effacer son champ ne
    // doit pas effacer ce qu'on pourra rappeler juste apres.
    if (g_goto_query[0]) snprintf(g_goto_lastq, sizeof(g_goto_lastq), "%s", g_goto_query);
}

// La molette defile SA liste (et jamais rien derriere). 1 = la liste a bouge.
int gotopop_wheel(int delta) {
    if (!mouse_over_goto()) return 0;
    scroll_wheel(&g_goto_sv, delta, UI_H_PALETTE_ROW * g_dpi_scale * 2.0f);
    return 1;
}

// =============================== § Dessin ==================================

// Dessine le popup Go To + traite la souris (hover/clic). Le clavier est gere dans window_proc.
int draw_goto_popup(const Theme *th, int w, int h) {
    if (!g_goto_open) return 0;
    int   cnt = 0;
    float dpi = g_dpi_scale, lh = g_menu_font.line_height;
    float pad = UI_PAD_CARD * dpi;
    float searchh = 36.0f * dpi, footh = lh + 14.0f * dpi;   // champ = 36 px depuis le HAUT du popup
    float rowh = UI_H_PALETTE_ROW * dpi, ic = (float)icons_size(), listgap = 5.0f * dpi;   // pas de ligne : 24 px

    // Boite large (~960 px de large, a ~80 px du haut).
    float pw = 960.0f * dpi; if (pw > (float)w - 80.0f) pw = (float)w - 80.0f;
    float py = 80.0f * dpi;
    float px = ((float)w - pw) * 0.5f;
    // VERSION WEB : la recherche a la maniere d'un site -- fenetre centree sur un fond assombri,
    // grand champ, lignes hautes (icone dans une pastille, nom puis chemin), selection douce.
    const int web = g_web_ui;
    if (web) {
        searchh = 60.0f * dpi; rowh = 54.0f * dpi;
        pw = 720.0f * dpi; if (pw > (float)w - 48.0f * dpi) pw = (float)w - 48.0f * dpi;
        py = (float)h * 0.12f;
        px = ((float)w - pw) * 0.5f;
    }

    // --- Lignes construites AVANT de dimensionner : la hauteur s'ajuste EXACTEMENT au contenu
    //     (pas de zone vide en bas). ---
    GotoRow rows[BOOKMARK_MAX + 128];
    int nrows = goto_build(rows, (int)(sizeof(rows) / sizeof(rows[0])), g_goto_query, g_goto_ftags,
                           g_goto_hl, (int)sizeof(g_goto_hl));
    g_goto_count = nrows;
    for (int k = 0; k < nrows && k < (int)(sizeof(g_goto_hdr)); k++) {
        g_goto_hdr[k] = (unsigned char)rows[k].is_header;            // la selection peut se poser sur un en-tete
        g_goto_sec[k] = (signed char)(rows[k].is_header ? rows[k].sec : -1);
    }
    if (g_goto_sel >= nrows) g_goto_sel = nrows > 0 ? nrows - 1 : 0;
    if (g_goto_sel < 0) g_goto_sel = 0;
    // A l'ouverture : focus sur le 1er ITEM (pas un en-tete) -> pas de bande bleue collee sous le
    // champ. Ensuite Haut/Bas peuvent se poser sur les en-tetes librement.
    if (g_goto_fresh) {
        g_goto_fresh = 0;
        int s = 0;
        while (s < nrows && rows[s].is_header) s++;
        g_goto_sel = (s < nrows) ? s : 0;
    }

    // Cible d'Entree : resolue ICI, depuis la liste COMPLETE.
    //
    // Elle etait posee pendant le DESSIN, donc seulement pour les lignes visibles. Defiler a
    // la molette sort la ligne selectionnee de l'ecran sans deplacer la selection (c'est
    // voulu, cf. le recadrage plus bas qui ne joue que si la SELECTION bouge) -- et Entree
    // n'avait alors plus rien sur quoi agir : le popup se fermait sans rien faire. Constate,
    // puis reproduit : requete large, quinze crans de molette, Entree, aucune navigation.
    //
    // La selection est un etat a part entiere, pas un effet de bord du rendu : elle ne depend
    // pas de ce qui est a l'ecran. Un en-tete de section n'est pas une cible (Entree le plie).
    g_goto_sel_path[0] = 0;
    g_goto_sel_isfile  = 0;
    if (g_goto_sel >= 0 && g_goto_sel < nrows && !rows[g_goto_sel].is_header &&
        rows[g_goto_sel].path) {
        snprintf(g_goto_sel_path, sizeof(g_goto_sel_path), "%s", rows[g_goto_sel].path);
        g_goto_sel_isfile = rows[g_goto_sel].is_file;
    }

    // Hauteur CIBLE = contenu exact, bornee a l'ecran. La hauteur reelle GLISSE vers la cible
    // (animation de fermeture/ouverture du bas du popup).
    float pillsh = filter_pills_h();
    float contentH = searchh + pillsh + listgap + (float)nrows * rowh + 6.0f * dpi + footh;
    float maxH = (float)h - py - 16.0f * dpi;
    float targetH = contentH; if (targetH > maxH) targetH = maxH; if (targetH < 150.0f * dpi) targetH = 150.0f * dpi;
    if (g_goto_h <= 0.0f) g_goto_h = targetH;          // (re)ouverture : pas d'animation, on part a la bonne taille
    else {
        if (ui_anim(&g_goto_h, targetH, 21.0f, 0.5f)) g_dirty = 1;   // continue d'animer
    }
    float ph = g_goto_h;

    // --- Animation d'OUVERTURE : fondu + glissement vers le haut (cf. popup_open_anim). ---
    float slide;
    float ao = popup_open_anim(&g_goto_open_t, &slide);   // multiplicateur d'alpha (fondu)
    py += slide;

    g_goto_rx = px; g_goto_ry = py; g_goto_rw = pw; g_goto_rh = ph;

    if (web)   // le reste de la fenetre passe au second plan
        cnt += push_rect(&g_small_arena, 0, 0, (float)w, (float)h, 0.0f, 0.0f, 0.0f, 0.50f * ao, 0, 0, 0, (float)w, (float)h);
    cnt += push_card(&g_small_arena, th, &CARD_PALETTE, px, py, pw, ph, th->menu_bg, ao, 0, 0, (float)w, (float)h);

    float sx = px + pad, sy = py, sw = pw - 2.0f * pad;   // le champ COLLE au haut du popup (centre a 18 px)

    // --- Barre du haut : loupe + champ + (a droite) precedent / suivant / parent / fermer. ---
    // Version web : la croix seule (la navigation reste au clavier et dans la barre du panneau).
    float btnw = UI_W_BTN_CARD * dpi;
    float clusterx = sx + sw - (web ? 1.0f : 4.0f) * btnw;     // debut des boutons, colles a droite
    {
        // Fleches et croix DESSINEES (draw_nav_arrow / draw_cross_icon), pas des glyphes.
        for (int b = web ? 3 : 0; b < 4; b++) {
            float bx = clusterx + (float)(web ? 0 : b) * btnw;
            // Un bouton INDISPONIBLE ne repond a rien. L'etat se calcule donc AVANT le survol,
            // et le survol en depend : sinon la fleche grisee prenait un fond, son trait
            // foncait comme s'il etait cliquable, et le clic partait quand meme. Une commande
            // qui s'allume sous le curseur promet une action -- elle doit la tenir.
            int ben = (b == 0) ? (P->back_n > 0) : (b == 1) ? (P->fwd_n > 0) :
                      (b == 2) ? (!P->is_thispc && (int)strlen(P->dir) > 3) : 1;
            Color gc;
            int bst = button_frame(&g_small_arena, th, b == 3 ? &BTN_CARD_CLOSE : &BTN_CARD, bx, sy, btnw, searchh,
                                   ben ? 0 : BTN_DISABLED, ao, sx, sy, sw, searchh, &cnt, &gc, 0);
            if (b == 3) cnt += draw_cross_icon(&g_small_arena, bx + btnw * 0.5f, sy + searchh * 0.5f, gc, sx, sy, sw, searchh);
            else        cnt += draw_nav_arrow (&g_small_arena, bx + btnw * 0.5f, sy + searchh * 0.5f, b, gc, sx, sy, sw, searchh);
            if (bst & BTN_CLICKED) {
                if      (b == 0) g_nav_back = 1;
                else if (b == 1) g_nav_forward = 1;
                else if (b == 2) g_nav_up = 1;
                else           { g_goto_open = 0; g_dirty = 1; }
            }
        }
        // Fin separateur vertical entre la fleche "parent" et la croix.
        if (!web) { Color vs = th->text_faint; vs.a = 0.40f;
          cnt += push_rect(&g_small_arena, clusterx + 3.0f * btnw - 1.0f, sy + searchh * 0.24f, 1.0f, searchh * 0.52f,
                           COL(goa(vs, ao)), 0, sx, sy, sw, searchh); }
    }
    // Champ de recherche : loupe (glyphe vectoriel net) + texte (ou placeholder) + curseur. Le
    // texte est clippe a gauche du cluster de boutons.
    float fldw = clusterx - sx - 6.0f * dpi;    // largeur utile du champ (avant les boutons)
    ui_modal_field(sx, sy, fldw, searchh);      // -> I-beam au survol
    if (web) {   // le champ en vrai champ : cadre arrondi a l'accent
        float fr = 12.0f * dpi;
        cnt += push_ring4(&g_small_arena, sx, sy + 10.0f * dpi, fldw, searchh - 20.0f * dpi, COL(goa(th->accent, ao)),
                          fr, fr, fr, fr, 1.5f * dpi, px, py, pw, ph);
    }
    cnt += font_emit_icon_sized(&g_small_arena, &g_menu_font, ICON_M_SEARCH, sx + (web ? 10.0f : 4.0f) * dpi, sy, 24.0f * dpi, searchh,
                                (web ? 17.0f : 13.0f) * dpi, COL(goa(web ? th->accent : th->text_faint, ao)), sx, sy, fldw, searchh);
    float tx = sx + (web ? 44.0f : 32.0f) * dpi, tcy = sy + (searchh - lh) * 0.5f;
    field_text(&g_small_arena, &g_menu_font, th, palette_field(&g_goto_fld, g_goto_query), g_goto_query,
               web ? tr(STR_WEB_SEARCH) : tr(STR_GOTO_PLACEHOLDER), tx, sy, sx + fldw - tx - 8.0f * dpi, searchh,
               FIELD_FOCUS, ao, sx, sy, fldw, searchh, &cnt);
    if (!g_goto_query[0]) {
        // Le rappel ne s'annonce que quand il a quelque chose a rendre, et la ou on le cherchera :
        // au bout du champ vide. Un raccourci qui ne se decouvre pas n'existe pas.
        if (g_goto_lastq[0]) {
            const char *hint = tr(STR_GOTO_LASTQ_HINT);
            float hw2 = font_text_width(&g_menu_font, hint);
            Color hc2 = th->text_faint; hc2.a *= 0.7f;
            cnt += font_emit_text(&g_small_arena, &g_menu_font, hint, sx + fldw - hw2 - 8.0f * dpi, tcy,
                                  COL(goa(hc2, ao)), sx, sy, fldw, searchh);
        }
    }
    { Color sl = th->text_faint; sl.a = 0.25f;   // separateur sous le champ
      cnt += push_rect(&g_small_arena, sx, sy + searchh, sw, 1.0f, COL(goa(sl, ao)), 0, px, py, pw, ph); }

    {   int qch = 0;
        cnt += draw_filter_pills(th, g_goto_ftags, (int)sizeof(g_goto_ftags), sx, sy + searchh + 1.0f,
                                 sw, ao, g_click, g_click_ctrl, &qch);
        // La requete a change sous la liste deja construite pour CETTE image : on rembobine et on
        // laisse l'image suivante rebatir, plutot que de garder une selection qui designerait une
        // ligne d'un autre resultat.
        if (qch) { g_goto_sel = 0; g_goto_scroll = 0.0f; g_goto_fresh = 1; return cnt; }
    }

    // Liste (groupee en sections) -- les lignes sont deja construites en haut (rows/nrows).
    float listy = sy + searchh + pillsh + listgap;
    float listh = py + ph - footh - listy;
    int   nvis  = (int)(listh / rowh) + 1;
    g_goto_page = (int)(listh / rowh) - 1; if (g_goto_page < 1) g_goto_page = 1;
    // Defilement : garde la selection visible quand ELLE bouge (clavier) -- pas a chaque
    // frame, sinon la molette serait annulee par ce recadrage.
    // Au pixel : une ligne a moitie cachee en bas remonte entiere.
    { static int s_prev_sel = -999;
      if (g_goto_sel != s_prev_sel) {
          g_goto_scroll = scroll_reveal(g_goto_scroll, listh, (float)g_goto_sel * rowh, rowh);
          s_prev_sel = g_goto_sel;
      } }
    scroll_layout(&g_goto_sv, &SCROLL_CARD, &g_goto_scroll, px, listy, pw, listh, (float)nrows * rowh);
    scroll_input(&g_goto_sv, &SCROLL_CARD);   // glisser, clic sur la barre

    // Geometrie des lignes : bandes quasi PLEINE LARGEUR, faible inset.
    float bx0 = px + 5.0f * dpi, bw0 = pw - 10.0f * dpi, brnd = 5.0f * dpi;
    if (g_goto_sv.has_bar) bw0 -= scroll_gutter(&SCROLL_CARD);   // les lignes s'arretent AVANT la barre
    float hicx = px + 14.0f * dpi;             // x de l'icone d'en-tete
    float iticx = px + 24.0f * dpi;            // x de l'icone d'item (legerement indente)

    int first = (int)(g_goto_scroll / rowh);
    for (int k = first; k < first + nvis + 1 && k < nrows; k++) {
        GotoRow *r = &rows[k];
        float ry = listy + (float)k * rowh - g_goto_scroll;
        float rowclip = listy + listh - ry;   // borne BASSE de la liste : rien ne deborde sous le pied
        if (rowclip <= 0.0f) break;
        if (rowclip > rowh) rowclip = rowh;
        int hov = !scroll_is_dragging(&g_goto_sv) &&   // pas de survol pendant le glisser de la barre
                  g_mouse_x >= (int)bx0 && g_mouse_x < (int)(bx0 + bw0) &&   // s'arrete a la gouttiere
                  g_mouse_y >= (int)ry && g_mouse_y < (int)(ry + rowh);
        // : le SURVOL ne deplace PAS la selection (la bande bleue reste ou le
        // clavier l'a mise) ; il dessine sa propre bande CLAIRE (hover_fill + fin contour accent).
        int focused = (k == g_goto_sel);
        if (hov && !focused && web) {   // version web : un simple voile
            cnt += push_rect(&g_small_arena, bx0, ry + 2.0f, bw0, rowh - 4.0f, COL(goa(th->base, ao)), 10.0f * dpi, px, listy, pw, listh);
        } else
        if (hov && !focused) {   // clip = le POPUP entier (px/pw), pas la zone interne, sinon les coins arrondis sont coupes
            Color hf = theme_hover_fill(th);
            cnt += push_rect(&g_small_arena, bx0, ry + 1.0f, bw0, rowh - 2.0f, COL(goa(th->accent, ao)), brnd, px, listy, pw, listh);
            cnt += push_rect(&g_small_arena, bx0 + 1.0f, ry + 2.0f, bw0 - 2.0f, rowh - 4.0f, COL(goa(hf, ao)), brnd - 1.0f, px, listy, pw, listh);
        }

        // === En-tete de section : AUCUNE bande au repos, bande BLEUE pleine si focalise
        // (clavier) ; icone + libelle a gauche, chevron de pli a droite ; clic = plier/deplier. ===
        if (r->is_header) {
            float hcy = ry > listy ? ry : listy, hch = ry + rowclip - hcy;   // rien au-dessus de la liste
            if (hch <= 0.0f) continue;
            if (focused)
                cnt += push_rect(&g_small_arena, bx0, ry + 1.0f, bw0, rowh - 2.0f, COL(goa(web ? th->accent_dim : th->accent, ao)),
                                 web ? 10.0f * dpi : brnd, px, listy, pw, listh);
            int coll = (r->sec >= 0 && r->sec < GS_COUNT) ? g_goto_collapsed[r->sec] : 0;
            Color hc = (focused && !web) ? goa((Color){ 1, 1, 1, 1 }, ao)
                     : goa(r->dim ? th->text_faint : (hov ? th->text : th->text_dim), ao);
            cnt += font_emit_icon_sized(&g_small_arena, &g_menu_font, r->glyph, hicx, ry, ic, rowh, ic, COL(hc), px, hcy, pw, hch);
            cnt += font_emit_text(&g_small_arena, &g_menu_font, r->label, hicx + ic + 8.0f * dpi, ry + (rowh - lh) * 0.5f,
                                  COL(hc), px, hcy, pw, hch);
            cnt += font_emit_icon_sized(&g_small_arena, &g_menu_font, coll ? ICON_CHEVRON_RIGHT : ICON_CHEVRON_DOWN,
                                        bx0 + bw0 - 24.0f * dpi, ry, 16.0f * dpi, rowh, 11.0f * dpi, COL(hc), px, hcy, pw, hch);
            // Pli/depli au clic. On traite AUSSI g_dblclick (2e clic d'un double-clic = sa propre
            // action, comme dans la sidebar).
            if (hov && (g_click || g_dblclick) && r->sec >= 0 && r->sec < GS_COUNT) {
                g_goto_collapsed[r->sec] = !g_goto_collapsed[r->sec]; g_dirty = 1;
            }
            continue;
        }

        if (web) {   // === Item, version web : pastille d'icone, nom, chemin dessous ===
            // Decoupe au haut de la LISTE : une ligne a moitie defilee ne passe pas sur les pastilles.
            float wcy = ry > listy ? ry : listy, wch = ry + rowclip - wcy;
            if (wch <= 0.0f) continue;
            if (focused)
                cnt += push_rect(&g_small_arena, bx0, ry + 2.0f, bw0, rowh - 4.0f, COL(goa(th->accent_dim, ao)),
                                 10.0f * dpi, px, listy, pw, listh);
            float tile = 38.0f * dpi, tlx = px + 18.0f * dpi, tly = ry + (rowh - tile) * 0.5f;
            Color tc = focused ? th->panel : th->base;
            cnt += push_rect(&g_small_arena, tlx, tly, tile, tile, COL(goa(tc, ao)), 10.0f * dpi, px, wcy, pw, wch);
            float wix = tlx + (tile - ic) * 0.5f, wiy = tly + (tile - ic) * 0.5f;
            if (r->is_thispc) {
                float tu0, tv0, tu1, tv1; icons_get_thispc(&tu0, &tv0, &tu1, &tv1);
                if (tu1 > tu0) cnt += push_icon(&g_small_arena, wix, wiy, ic, tu0, tv0, tu1, tv1, px, wcy, pw, wch);
            } else {
                float iu0 = r->u0, iv0 = r->v0, iu1 = r->u1, iv1 = r->v1;
                if (iu1 <= iu0 && r->path[0]) icons_get_path_lazy(r->path, goto_dir_hint(r), &iu0, &iv0, &iu1, &iv1);
                if (iu1 > iu0) cnt += push_icon(&g_small_arena, wix, wiy, ic, iu0, iv0, iu1, iv1, px, wcy, pw, wch);
            }
            float wnx = tlx + tile + 14.0f * dpi, wmid = ry + rowh * 0.5f;
            Color whl = goa(hl_letters(th, 0), ao);
            int one = !r->path[0] || path_is_virtual(r->path);   // pas de chemin a montrer
            emit_text_hl(&g_menu_font, r->label, wnx, one ? wmid - lh * 0.5f : wmid - lh - 1.0f * dpi,
                         goa(th->text, ao), whl, g_goto_hl, px, wcy, bx0 + bw0 - 10.0f * dpi - px, wch);
            if (!one)
                emit_text_hl(&g_menu_font, r->path, wnx, wmid + 2.0f * dpi, goa(th->text_dim, ao), whl, g_goto_hl,
                             wnx, wcy, bx0 + bw0 - 10.0f * dpi - wnx, wch);
            if (hov && g_click) {
                if (goto_is_file(r->is_file, r->path)) open_file_reported(r->path);
                else if (g_click_ctrl) snprintf(g_newtab_path, sizeof(g_newtab_path), "%s", r->path);
                else                   snprintf(g_nav_path,    sizeof(g_nav_path),    "%s", r->path);
                g_goto_open = 0; g_dirty = 1;
            }
            continue;
        }
        // === Item : bande BLEUE pleine si focalise, sinon fond transparent. ===
        if (focused)   // (le chemin de la cible est resolu plus haut, hors du dessin)
            cnt += push_rect(&g_small_arena, bx0, ry + 1.0f, bw0, rowh - 2.0f, COL(goa(th->accent, ao)), brnd, px, listy, pw, listh);
        Color nc = goa(focused ? (Color){ 1, 1, 1, 1 } : th->text, ao);
        Color pc = goa(focused ? (Color){ 1, 1, 1, 0.85f } : th->text_faint, ao);
        // Un lecteur porte une jauge sous son nom : le contenu de la ligne (icone, nom, chemin)
        // se cale AU-DESSUS d'elle, a l'ecart partage, au lieu d'etre centre dans la ligne --
        // c'est ce centrage qui le collait a la jauge. `lift` est ce decalage, nul partout ailleurs.
        float gauge_y = ry + rowh - 5.0f * dpi;
        float ny_mid  = ry + (rowh - lh) * 0.5f;
        // Arrondi au pixel : la ligne est posee a une ordonnee fractionnaire (defilement continu),
        // et sans ca le meme ecart tombait tantot a 6 px tantot a 7 selon la position du popup.
        float lift    = r->is_drive ? (float)(int)(ny_mid - (gauge_y - DRIVE_GAUGE_GAP - lh) + 0.5f) : 0.0f;
        // Mais JAMAIS au point de sortir l'icone de la ligne : elle occupe un carre plein, et ce
        // qui depasse est rogne par le clip. Constate a l'ecran -- le haut du disque manquait, il
        // ne restait que 8 px d'encre contre 13 dans la barre laterale. La borne se lit sur les
        // deux seules mesures qui la decident : la hauteur de la ligne et celle de l'icone.
        float lift_max = (rowh - ic) * 0.5f;
        if (lift > lift_max) lift = lift_max;
        float ny      = ny_mid - lift;

        float ix = iticx, iy = ry + (rowh - ic) * 0.5f - lift;
        if (r->is_thispc) {   // icone shell NATIVE de "Ce PC" (celle de l'Explorateur)
            float tu0, tv0, tu1, tv1; icons_get_thispc(&tu0, &tv0, &tu1, &tv1);
            if (tu1 > tu0) cnt += push_icon(&g_small_arena, ix, iy, ic, tu0, tv0, tu1, tv1, px, ry, pw, rowclip);
        }
        else {
            float iu0 = r->u0, iv0 = r->v0, iu1 = r->u1, iv1 = r->v1;
            if (iu1 <= iu0 && r->path[0])   // resultat d'index : icone cherchee a l'affichage seulement
                icons_get_path_lazy(r->path, goto_dir_hint(r), &iu0, &iv0, &iu1, &iv1);
            if (iu1 > iu0) cnt += push_icon(&g_small_arena, ix, iy, ic, iu0, iv0, iu1, iv1, px, ry, pw, rowclip);
        }
        float nx = ix + ic + 8.0f * dpi;
        float nw = font_text_width(&g_menu_font, r->label);
        Color hlc = goa(hl_letters(th, focused), ao);   // lettres tapees en couleur
        emit_text_hl(&g_menu_font, r->label, nx, ny, nc, hlc, g_goto_hl, px, ry, pw, rowclip);
        // Chevron + chemin (a droite du nom) -- SAUF pour les vues virtuelles (Ce PC, Corbeille...).
        if (r->path[0] && !path_is_virtual(r->path)) {
            float chx = nx + nw + 10.0f * dpi;
            cnt += font_emit_icon_sized(&g_small_arena, &g_menu_font, ICON_CHEVRON_RIGHT, chx, ry - lift, 14.0f * dpi, rowh, 11.0f * dpi,
                                        COL(pc), px, ry, pw, rowclip);
            emit_text_hl(&g_menu_font, r->path, chx + 18.0f * dpi, ny, pc, hlc, g_goto_hl,
                         chx + 18.0f * dpi, ry, bx0 + bw0 - (chx + 18.0f * dpi), rowclip);
        }
        if (r->is_drive) {   // barre de remplissage sous le nom : piste + jauge accent/rouge
            // Elle SOULIGNE le nom : elle s'arrete donc avec lui. Sa largeur etait fixe (150 px)
            // sans jamais regarder le nom -- sur un intitule plus court, elle passait sous le
            // chevron puis sous le chemin, et se lisait comme un soulignement de la ligne entiere
            // plutot que comme une jauge attachee au lecteur. Les 150 px restent un PLAFOND, pour
            // qu'un nom tres long ne fasse pas courir la barre sur toute la largeur du popup.
            float bw = 150.0f * dpi; if (bw > nw) bw = nw;
            float bx = nx, by = gauge_y, bh = 3.0f * dpi;
            Color trk = focused ? (Color){ 1, 1, 1, 0.35f } : (Color){ th->text_faint.r, th->text_faint.g, th->text_faint.b, 0.22f };
            cnt += push_rect(&g_small_arena, bx, by, bw, bh, COL(goa(trk, ao)), bh * 0.5f, px, ry, pw, rowclip);
            if (r->fill >= 0.0f) {
                float fw = bw * r->fill; if (fw < 4.0f && r->fill > 0.0f) fw = 4.0f;
                Color barc = focused ? (Color){ 1, 1, 1, 0.9f }
                                     : ((r->fill > 0.9f) ? (Color){ 0.85f, 0.30f, 0.25f, 1.0f } : th->accent);
                cnt += push_rect(&g_small_arena, bx, by, fw, bh, COL(goa(barc, ao)), bh * 0.5f, px, ry, pw, rowclip);
            }
        }
        if (hov && g_click) {                       // clic : ouvrir + fermer (Ctrl+clic -> nouvel onglet)
            if (goto_is_file(r->is_file, r->path)) open_file_reported(r->path);   // FICHIER : OUVRIR
            else if (g_click_ctrl) snprintf(g_newtab_path, sizeof(g_newtab_path), "%s", r->path);
            else                   snprintf(g_nav_path,    sizeof(g_nav_path),    "%s", r->path);
            g_goto_open = 0; g_dirty = 1;
        }
    }

    // Barre de defilement dans SA gouttiere.
    scroll_draw(&g_small_arena, th, &SCROLL_CARD, &g_goto_sv, ao, px, listy, pw, listh, &cnt);

    // === Pied : ligne de demarcation + aides clavier dans des "touches" (keycaps), centrees. ===
    float footy0 = py + ph - footh;
    { Color sl = th->text_faint; sl.a = 0.22f;   // ligne de separation au-dessus du pied
      cnt += push_rect(&g_small_arena, px + 1.0f, footy0, pw - 2.0f, 1.0f, COL(goa(sl, ao)), 0, px, py, pw, ph); }

    char k_cent[64]; snprintf(k_cent, sizeof(k_cent), "%s+%s", tr(STR_KEY_CTRL), tr(STR_KEY_ENTER));
    struct { int cap; const char *s; float gap; } toks[] = {
        { 1, tr(STR_KEY_UP), 5.0f * dpi }, { 1, tr(STR_KEY_DOWN), 8.0f * dpi }, { 0, tr(STR_K_NAV), 18.0f * dpi },
        { 1, tr(STR_KEY_ENTER), 8.0f * dpi }, { 0, tr(STR_K_USE), 18.0f * dpi },
        { 1, tr(STR_KEY_TAB), 8.0f * dpi }, { 0, tr(STR_K_EXPAND), 18.0f * dpi },
        { 1, k_cent, 8.0f * dpi }, { 0, tr(STR_K_NEWTAB), 18.0f * dpi },   // Ctrl+Entree ouvre un dossier dans un nouvel onglet
        { 1, tr(STR_KEY_ESC), 8.0f * dpi }, { 0, tr(STR_K_CLOSE), 0.0f },
    };
    int ntok = (int)(sizeof(toks) / sizeof(toks[0]));
    float capvpad = 12.0f * dpi, caph = lh + 4.0f * dpi;
    float total = 0.0f;
    for (int t = 0; t < ntok; t++) {
        float tw = font_text_width(&g_menu_font, toks[t].s);
        total += (toks[t].cap ? tw + capvpad : tw) + toks[t].gap;
    }
    float fx = sx + (sw - total) * 0.5f; if (fx < sx) fx = sx;
    float capy = footy0 + (footh - caph) * 0.5f, ty = footy0 + (footh - lh) * 0.5f;
    Color fc = goa(th->text_faint, ao);
    for (int t = 0; t < ntok; t++) {
        float tw = font_text_width(&g_menu_font, toks[t].s);
        if (toks[t].cap) {
            // Pilule (meme style que les keycaps du menu hamburger) :
            // fin contour gris + remplissage gris clair, TRES arrondie (rayon = demi-hauteur).
            float capw = tw + capvpad, rad = caph * 0.5f;
            const float bf = 0.20f, ff = 0.05f;   // fond des keycaps plus clair
            Color kb = { th->panel.r*(1-bf)+th->text.r*bf, th->panel.g*(1-bf)+th->text.g*bf, th->panel.b*(1-bf)+th->text.b*bf, 1.0f };
            Color kf = { th->panel.r*(1-ff)+th->text.r*ff, th->panel.g*(1-ff)+th->text.g*ff, th->panel.b*(1-ff)+th->text.b*ff, 1.0f };
            cnt += push_rect_outlined(&g_small_arena, fx, capy, capw, caph, goa(kb, ao), goa(kf, ao), rad, px, py, pw, ph);
            cnt += font_emit_text(&g_small_arena, &g_menu_font, toks[t].s, fx + capvpad * 0.5f, ty, COL(goa(th->text_dim, ao)), px, py, pw, ph);
            fx += capw + toks[t].gap;
        } else {
            cnt += font_emit_text(&g_small_arena, &g_menu_font, toks[t].s, fx, ty, COL(fc), px, py, pw, ph);
            fx += tw + toks[t].gap;
        }
    }
    return cnt;
}
