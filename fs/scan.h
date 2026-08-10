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

typedef struct ScanRequest { char path[1024]; int gen; int pane; } ScanRequest;

// "Boite aux lettres" worker -> UI : UNE par panneau (resultat de scan en attente), protegees
// par un verrou. Chaque resultat est etiquete par son panneau + sa generation. Definies dans
// scan.c ; le verrou est Initialize/Delete dans main() (cycle de vie de l'app).
typedef struct ScanSlot { int full; int gen; Arena arena; Arena arena_s; FileList list; } ScanSlot;
extern CRITICAL_SECTION g_mailbox_lock;
extern ScanSlot g_mailbox[MAX_TABS];

// Fil d'Ariane persistant : un segment qui a DISPARU n'a plus lieu d'y figurer -- il n'existe
// que pour etre clique. La coupe est differee tant que le panneau se tient dans le dossier mort
// (le fil doit alors continuer de le montrer : il decrit ou on EST). crumb_note_dead enregistre
// la mort et tente la coupe ; crumb_apply_dead la retente, appele a chaque navigation.
void       crumb_note_dead(Pane *pane, const char *dead);
void       crumb_apply_dead(Pane *pane);

void       sort_current_view(Pane *pane);          // (re)trie la vue active selon sort_col/desc
void       reset_view_to_all(Pane *pane);          // filtre vide : liste filtree = tout
void       viewstate_save(Pane *pane);             // memorise scroll+selection du dossier courant
ViewState *viewstate_find(Pane *pane, const char *path);  // etat de vue memorise pour `path` (ou NULL)
void       kick_scan(Pane *pane, int idx, const char *path);  // lance un scan pour le panneau `idx`
void       request_scan(const char *path);         // scan de l'onglet ACTIF vers `path`
void       navigate_to(const char *path);          // navigation neuve (empile back, vide fwd)
void       navigate_back(void);
void       navigate_forward(void);

#endif // SCAN_H
