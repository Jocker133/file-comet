// app/pane.c — accesseurs d'affichage d'un panneau + selection. Extrait de main.c (VERBATIM).
// La "source d'affichage" abstrait 3 cas : listing normal, resultats de recherche, arbre aplati
// (mode Details). Tout le hit-testing / la selection / le rendu passe par pane_disp_entry.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "app.h"
#include "ui_state.h"   // g_sb_sel_path

// Source d'affichage active d'un panneau : le listing normal, ou les resultats de
// recherche recursive quand `searching`. Toute la selection/le rendu passe par la.
FileList *pane_list(Pane *p)   { return p->search_mode ? &p->search_files     : &p->files; }   // extern app.h
int      *pane_filt(Pane *p)   { return p->search_mode ? p->search_filtered    : p->filtered; }
int       pane_fcount(Pane *p) { return p->search_mode ? p->search_filtered_count : p->filtered_count; }

// Source d'AFFICHAGE aplatie : en mode Details (hors recherche) on passe par `disp` (qui
// peut contenir des enfants de dossiers deplies) ; sinon c'est la liste filtree classique.
int pane_disp_count(Pane *p) { return p->disp_active ? p->disp_count : pane_fcount(p); }
FileEntry *pane_disp_entry(Pane *p, int di) {
    if (p->disp_active) {
        if (di < 0 || di >= p->disp_count) return NULL;
        return p->disp[di].e;
    }
    int fc = pane_fcount(p);
    if (di < 0 || di >= fc) return NULL;
    return &pane_list(p)->entries[pane_filt(p)[di]];
}

int pane_sel_count(Pane *p, int cap) {
    int n = pane_disp_count(p), k = 0;
    for (int i = 0; i < n && k < cap; i++) {
        FileEntry *e = pane_disp_entry(p, i);
        if (e && e->selected) k++;
    }
    return k;
}

// Sur quelle ligne AGIR : celle du curseur de liste, ou a defaut la premiere prise. Une commande
// qui part d'un seul element (renommer) ne peut pas dependre du seul curseur : plusieurs facons
// de selectionner ne le posent pas, et la commande echouait alors en silence sur une selection
// pourtant bien visible a l'ecran.
int pane_action_row(Pane *p) {
    if (p->selected >= 0) return p->selected;
    int n = pane_disp_count(p);
    for (int i = 0; i < n; i++) {
        FileEntry *e = pane_disp_entry(p, i);
        if (e && e->selected) return i;
    }
    return -1;
}

// Version de la SELECTION : incrementee par TOUT ce qui la modifie. Elle sert a ne recalculer
// un agregat (le recapitulatif multi-selection de l'inspecteur) que s'il a change -- comparer
// les NOMBRES d'elements ne suffirait pas, deux selections de meme taille pouvant porter sur
// des fichiers differents.
//
// INVARIANT : toute ecriture de FileEntry.selected passe par une fonction d'ici, ou incremente
// ce compteur elle-meme. L'oublier ne casse rien de visible sur le coup -- le recapitulatif
// reste simplement perime, ce qui est ensuite difficile a relier a sa cause.
unsigned g_sel_gen = 0;
unsigned g_view_gen = 0;   // cf. app.h

// Vide la selection de toutes les entrees affichees d'un panneau.
void selection_clear(Pane *p) {
    g_sel_gen++;
    int n = pane_disp_count(p);
    for (int i = 0; i < n; i++) { FileEntry *e = pane_disp_entry(p, i); if (e) e->selected = 0; }
}

// Photographie l'etat de selection de toutes les lignes affichees, une valeur par ligne.
// Retourne le nombre de lignes ecrites (borne par `cap`). Sert au balayage a la case a cocher :
// reculer doit DEFAIRE, et defaire suppose de savoir ce qu'il y avait avant.
// Nombre d'elements selectionnes VISIBLES. Un filtre (texte ou type) masque des lignes sans
// toucher a leur etat de selection : une entree selectionnee puis masquee reste selectionnee.
// Elle ne doit ni etre comptee, ni subir une action -- sinon l'application agit sur ce qui
// n'est pas a l'ecran. Tout ce qui compte ou collecte la selection passe par cette regle.
int selection_count_visible(Pane *p) {
    int n = pane_disp_count(p), c = 0;
    for (int i = 0; i < n; i++) { FileEntry *e = pane_disp_entry(p, i); if (e && e->selected) c++; }
    return c;
}

// Ligne que les gestes EN MASSE (tout selectionner, inverser, case de l'en-tete) peuvent prendre :
// une vraie entree affichee. Pas un en-tete de section, ni un dossier PARENT que le filtre en
// arbre montre seulement pour situer une correspondance (DispRow.dim) : le prendre embarquait
// tout son contenu -- filtre "render" puis Ctrl+A selectionnait le dossier "ui" entier, et un
// Suppr derriere l'envoyait a la corbeille avec ses 43 fichiers. Un clic dessus reste possible :
// c'est alors un choix, pas un effet de bord.
int pane_row_bulk(Pane *p, int i) {
    if (p->disp_active) {
        if (i < 0 || i >= p->disp_count) return 0;
        if (p->disp[i].is_header || p->disp[i].dim) return 0;
    }
    return pane_disp_entry(p, i) != NULL;
}

// 1 si toutes les lignes prenables en masse sont selectionnees (et qu'il y en a) : etat de la
// case "tout selectionner" de l'en-tete.
int selection_all_on(Pane *p) {
    int n = pane_disp_count(p), any = 0;
    for (int i = 0; i < n; i++) {
        if (!pane_row_bulk(p, i)) continue;
        if (!pane_disp_entry(p, i)->selected) return 0;
        any = 1;
    }
    return any;
}

// Selectionne (on = 1) les lignes prenables en masse -- et elles SEULES : un parent pris avant
// est relache, "tout" veut dire les resultats --, ou deselectionne (on = 0) toutes les lignes.
void selection_all(Pane *p, int on) {
    g_sel_gen++;
    int n = pane_disp_count(p), first = -1;
    for (int i = 0; i < n; i++) {
        FileEntry *e = pane_disp_entry(p, i);
        if (!e) continue;
        e->selected = on ? pane_row_bulk(p, i) : 0;
        if (e->selected && first < 0) first = i;
    }
    // Tout selectionner doit aussi POSER un curseur de liste. Sans lui, la selection existe mais
    // aucune ligne n'est "celle sur laquelle on agit" : le renommage, qui part de cette ligne,
    // n'avait alors rien a ouvrir -- Ctrl+A puis F2 ne faisait rien. Une selection sans ligne
    // courante est un etat qu'aucune commande ne sait exploiter ; on ne le produit plus.
    if (on && first >= 0 && (p->selected < 0 || !pane_row_bulk(p, p->selected))) {
        p->selected = first; p->anchor = first;
    }
}

// Inverse la selection des lignes AFFICHEES : ce qui etait pris est laisse, le reste est pris.
// Les lignes masquees par un filtre ne bougent pas -- on n'agit pas sur ce qui n'est pas a
// l'ecran (cf. selection_count_visible).
//
// La ligne courante suit la selection : restee sur une ligne qui vient d'etre laissee, elle
// ferait agir les commandes qui partent d'elle (le renommage) sur un element non selectionne.
// Elle passe a la ligne selectionnee la plus proche, vers le bas d'abord.
void selection_invert(Pane *p) {
    g_sel_gen++;
    g_sb_sel_path[0] = 0;   // comme apply_selection : la sidebar perd son entree courante
    int n = pane_disp_count(p), first = -1;
    for (int i = 0; i < n; i++) {
        FileEntry *e = pane_disp_entry(p, i);
        if (!e) continue;
        // Un dossier parent montre pour le contexte n'est jamais pris par l'inversion (cf.
        // pane_row_bulk) : on le relache s'il l'etait, il ne bascule pas.
        e->selected = pane_row_bulk(p, i) ? !e->selected : 0;
        if (e->selected && first < 0) first = i;
    }
    if (first < 0) return;   // tout etait selectionne : plus rien ne l'est, la ligne courante reste
    int cur = p->selected;
    FileEntry *ce = (cur >= 0 && cur < n) ? pane_disp_entry(p, cur) : NULL;
    if (ce && ce->selected) return;
    int to = first;
    if (ce) {
        to = -1;
        for (int i = cur + 1; i < n && to < 0; i++) { FileEntry *e = pane_disp_entry(p, i); if (e && e->selected) to = i; }
        for (int i = cur - 1; i >= 0 && to < 0; i--) { FileEntry *e = pane_disp_entry(p, i); if (e && e->selected) to = i; }
    }
    if (to >= 0) { p->selected = to; p->anchor = to; }
}

int selection_snapshot(Pane *p, unsigned char *out, int cap) {
    int n = pane_disp_count(p);
    if (n > cap) n = cap;
    for (int i = 0; i < n; i++) { FileEntry *x = pane_disp_entry(p, i); out[i] = (unsigned char)(x && x->selected); }
    return n;
}

// Rend a un intervalle l'etat qu'il avait au moment de la photo. Ce n'est PAS l'inverse de
// l'etat peint : une ligne deja selectionnee avant le geste, survolee puis quittee, doit
// rester selectionnee.
void selection_restore(Pane *p, int lo, int hi, const unsigned char *snap, int snap_n) {
    g_sel_gen++;
    int n = pane_disp_count(p);
    if (lo < 0) lo = 0;
    if (hi > n - 1)      hi = n - 1;
    if (hi > snap_n - 1) hi = snap_n - 1;
    for (int i = lo; i <= hi; i++) { FileEntry *x = pane_disp_entry(p, i); if (x) x->selected = snap[i]; }
}

// Force un INTERVALLE de lignes affichees a l'etat `on`, sans toucher au reste de la selection,
// et pose le focus sur `focus`. Sert au balayage a la case a cocher : la ligne pressee decide
// de l'etat, toutes celles que la souris survole ensuite le RECOIVENT. Un etat impose, et non
// une bascule par ligne : sinon le moindre va-et-vient du pointeur ferait clignoter la
// selection au lieu de l'etendre.
void selection_paint(Pane *p, int lo, int hi, int on, int focus) {
    g_sel_gen++;
    int n = pane_disp_count(p);
    if (lo < 0) lo = 0;
    if (hi > n - 1) hi = n - 1;
    for (int i = lo; i <= hi; i++) { FileEntry *x = pane_disp_entry(p, i); if (x) x->selected = on; }
    if (focus >= 0 && focus < n) { p->selected = focus; p->anchor = focus; }
    g_sb_sel_path[0] = 0;   // comme apply_selection : la sidebar perd son entree courante
}

// Applique une selection a l'index d'affichage `di` d'un panneau, selon les modificateurs :
// Maj = plage depuis l'ancre, Ctrl = bascule, sinon = unique. (L'entree reelle est resolue
// via pane_disp_entry : marche aussi bien pour la liste plate que pour l'arbre.)
void apply_selection(Pane *p, int di, int ctrl, int shift) {
    g_sel_gen++;
    p->presel_pending = 0;   // une selection choisie remplace la preselection automatique
    g_sb_sel_path[0] = 0;   // selectionner dans la liste defocalise la sidebar (l'entree courante repasse en gris)
    int n = pane_disp_count(p);
    if (di < 0 || di >= n) return;
    FileEntry *e = pane_disp_entry(p, di);

    if (shift && p->anchor >= 0 && p->anchor < n) {
        selection_clear(p);
        int lo = p->anchor < di ? p->anchor : di;
        int hi = p->anchor < di ? di : p->anchor;
        for (int i = lo; i <= hi; i++) { FileEntry *x = pane_disp_entry(p, i); if (x) x->selected = 1; }
        p->selected = di;                 // l'ancre ne bouge pas
    } else if (ctrl) {
        if (e) e->selected = !e->selected;
        p->selected = di;
        p->anchor   = di;
    } else {
        selection_clear(p);
        if (e) e->selected = 1;
        p->selected = di;
        p->anchor   = di;
    }
}
