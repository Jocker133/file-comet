#ifndef SCAN_H
#define SCAN_H

// Scan de dossier ASYNCHRONE + navigation. Un scan tourne sur un thread du pool, dans ses
// propres arenes (shared-nothing), puis depose son resultat dans une "boite aux lettres" par
// panneau et reveille l'UI (WM_APP). Le thread UI consomme via consume_scan_result (qui reste
// dans main.c, car il touche au renommage/watcher). Cote navigation : historique back/fwd par
// panneau + sauvegarde/restauration de l'etat de vue (scroll+selection) par dossier.
// Extrait de main.c dans fs/scan.c.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "app.h"    // Pane, FileList, ViewState, MAX_TABS

// La demande porte TOUT ce dont le thread de fond a besoin. Une collection ajoute la COPIE de ses
// membres : le store vit sur le thread de l'interface, qui peut y deposer un element pendant que
// le listing se construit. Lire le store depuis le fond serait une course -- et une course sur
// une liste chainee qu'on est en train de reallouer ne se manifeste pas par un mauvais resultat,
// mais par un plantage. Le worker libere la copie en repartant.
typedef struct ScanRequest {
    char   path[1024];
    int    gen, pane;
    char **items;   // membres de la collection (blocs du tas), ou NULL
    int    items_n;
    unsigned long long t_submit;   // GetTickCount64 a la soumission (temps passe en file)
    // Tri a faire SUR PLACE, par le fil qui lit (cf. Pane.presort) : le tri que le dossier aura a
    // l'arrivee, predit a la soumission. 0 = rien a trier ici (type, taille, ordre manuel).
    int    presort;
    SortCol sort_col;
    int    sort_desc;
} ScanRequest;

// "Boite aux lettres" worker -> UI : UNE par panneau (resultat de scan en attente), protegees
// par un verrou. Chaque resultat est etiquete par son panneau + sa generation. Definies dans
// scan.c ; le verrou est Initialize/Delete dans main() (cycle de vie de l'app).
// `order` : TOUTES les entrees, triees par le fil de lecture (dans `arena`), ou NULL.
typedef struct ScanSlot {
    int full; int gen; Arena arena; Arena arena_s; FileList list;
    int *order; SortCol order_col; int order_desc;
    FileSortKeys keys;   // cles du tri par nom, gardees (cf. Pane.sortkeys) ; count 0 = aucune
    unsigned *cats;      // categorie de chaque entree (cf. Pane.cats), dans `arena`, ou NULL
} ScanSlot;
extern CRITICAL_SECTION g_mailbox_lock;
extern ScanSlot g_mailbox[MAX_TABS];

// Fil d'Ariane persistant : un segment qui a DISPARU n'a plus lieu d'y figurer -- il n'existe
// que pour etre clique. La coupe est differee tant que le panneau se tient dans le dossier mort
// (le fil doit alors continuer de le montrer : il decrit ou on EST). crumb_note_dead enregistre
// la mort et tente la coupe ; crumb_apply_dead la retente, appele a chaque navigation.
void       crumb_note_dead(Pane *pane, const char *dead);
void       crumb_apply_dead(Pane *pane);

void       sort_current_view(Pane *pane);          // (re)trie la vue active selon sort_col/desc
// (Re)trie le LISTING d'un panneau (pane->filtered), ordre manuel compris. A appeler partout ou
// l'on retriait `pane->filtered` a la main : c'est le seul endroit qui sait qu'un dossier peut
// avoir un ordre range plutot qu'un tri.
void       sort_listing(Pane *pane);
// L'ordre trie par le fil de lecture (Pane.presort) vaut-il pour le listing et le tri courants ?
int        pane_presort_usable(const Pane *pane);
// Changement de tri VOULU par l'utilisateur (en-tete de colonne, menu "Trier par"). Passe par
// ici, et par ici seulement : c'est ce qui garantit qu'un tri abandonne toujours l'ordre manuel
// du dossier. Cinq endroits changeaient le tri ; en oublier un aurait laisse une vue triee
// par-dessus un ordre range qui serait revenu au rafraichissement suivant.
// `toggle` : si la colonne est deja la colonne de tri, inverser le sens plutot que la reposer.
void       pane_sort_by(Pane *pane, SortCol col, int toggle);
// (thread UI, chaque image) Installe les tris faits en fond qui sont arrives. 1 si l'un d'eux a
// change un panneau.
int        sort_pump(void);
// Libere le resultat d'un tri en fond garde par le panneau (Pane.sortjob), devenu inutile.
void       pane_sortjob_release(Pane *pane);
void       reset_view_to_all(Pane *pane);          // filtre vide : liste filtree = tout
void       viewstate_save(Pane *pane);             // memorise scroll+selection du dossier courant
ViewState *viewstate_find(Pane *pane, const char *path);  // etat de vue memorise pour `path` (ou NULL)
void       kick_scan(Pane *pane, int idx, const char *path);  // lance un scan pour le panneau `idx`
// LECTURE A L'AVANCE (thread UI) : lit en fond ces dossiers (les sous-dossiers visibles de
// `pane`), pour qu'y entrer soit immediat. Ignore ceux deja lus ou en lecture ; borne.
void       prefetch_dirs(Pane *pane, const char *const *paths, int n);
void       request_scan(const char *path);         // scan de l'onglet ACTIF vers `path`
void       scan_wait_fresh(int idx, double frame_ms);   // l'image attend une lecture a peine lancee (cf. scan.c)
void       navigate_to(const char *path);          // navigation neuve (empile back, vide fwd)
void       navigate_back(void);
void       navigate_forward(void);

#endif // SCAN_H
