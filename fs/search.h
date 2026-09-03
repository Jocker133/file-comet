#ifndef SEARCH_H
#define SEARCH_H

// Pipeline de recherche recursive PARALLELE (fork-join sur le threadpool), extrait de
// main.c dans search.c. main.c le pilote via l'API ci-dessous ; tout l'etat interne
// (workers locaux, SearchShared, merge final, counting-sort) est PRIVE a search.c.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>   // HWND, LONG, WM_APP
#include "app.h"       // Pane, SearchShared (forward), MAX_TABS

#define SEARCH_MAX     50000000   // plafond de resultats (effectivement illimite)
#define SEARCH_REL_W   1024       // longueur max d'un sous-chemin relatif (buffers worker)

// Generation de recherche PAR ONGLET (definie dans main.c) : chaque job la relit pour
// s'arreter tot des qu'une nouvelle recherche/navigation supersede l'ancienne.
extern volatile LONG g_search_cur_gen[MAX_TABS];   // g_hwnd : voir app.h

// --- API ---
void request_search(Pane *pane, int idx);                // lance l'indexation recursive
void cancel_search(Pane *pane, int idx);                 // sort du mode recherche, libere
void consume_search_results(void);                       // (thread UI) declenche le merge final
void apply_search_filter(Pane *pane, const char *newq);  // re-filtre en memoire (instantane)
// Re-filtre la MEME requete depuis le tri global, sans raccourci : les resultats de la passe
// de contenu viennent d'arriver (ou le mode a bascule), et l'ensemble peut S'ELARGIR.
void search_refilter(Pane *pane);
void search_shared_wait_then_free(SearchShared *sh);     // attend outstanding=0 puis libere
long search_outstanding(const SearchShared *sh);         // jobs en vol (heartbeat debug), 0 si NULL

#endif // SEARCH_H
