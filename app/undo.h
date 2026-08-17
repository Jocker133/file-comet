#ifndef UNDO_H
#define UNDO_H

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "fileops.h"   // struct FopMove : une paire (etat avant, etat apres)

// Journal d'annulation des operations sur fichiers.
//
// Ce qu'on enregistre n'est PAS ce qu'on a demande au shell, mais ce qu'il a REELLEMENT fait :
// les paires viennent de son sink de progression (cf. FopDone.moves). La difference compte
// exactement dans les cas ou l'annulation compte -- l'utilisateur a pu repondre "conserver les
// deux" sur une collision, et Windows a ecrit "photo (2).png". Annuler d'apres le nom DEMANDE
// remettrait alors un fichier qui n'existe pas.
//
// Ce qui est couvert :
//   - RENOMMAGE  : annule et refait, exactement, dans les deux sens.
//   - DEPLACEMENT: annule et refait, exactement. Chaque element retrouve son nom d'ORIGINE,
//                  meme si le shell l'avait renomme (cf. fileops_move_named).
//   - COPIE      : annulable -- les copies creees partent a la CORBEILLE, jamais de suppression
//                  definitive. Pas de retablissement : refaire une copie peut produire d'autres
//                  noms d'arrivee, et le journal designerait alors des fichiers qui ne sont pas
//                  ceux qu'il croit. Recopier a la main est sans danger, pas ce raccourci-la.
//
//   - SUPPRESSION: annulable -- les elements reviennent de la corbeille (cf. fileops_restore).
//                  Pas de retablissement : resupprimer creerait une AUTRE entree de corbeille,
//                  et le journal ne saurait plus laquelle il designe. Ce qui est parti d'un
//                  Maj+Suppr, ou d'un fichier trop gros pour la corbeille, n'y est jamais
//                  entre : rien ne peut le rendre, et l'annulation ne fera simplement rien.
typedef enum { UNDO_NONE = 0, UNDO_RENAME, UNDO_MOVE, UNDO_COPY, UNDO_DELETE } UndoKind;

// Enregistre une operation reussie. `pairs[i].src` = etat AVANT, `.dst` = etat APRES.
// Vide la pile de retablissement : une nouvelle action rend caduque toute reprise.
void undo_record(UndoKind kind, const struct FopMove *pairs, int n);

// 1 s'il y a quelque chose a annuler / a retablir.
int undo_available(void);
int redo_available(void);

// Annule la derniere operation (ou retablit la derniere annulee). Les operations longues
// partent au worker comme les autres ; `owner` sert aux boites du shell.
void undo_apply(HWND owner);
void redo_apply(HWND owner);

// Repose les couleurs de reperage des elements qu'on vient de ramener de la corbeille.
//
// Elles ne survivent pas toutes seules : une couleur est rangee par CHEMIN, et le re-scan qui
// suit une suppression elague ce qu'il ne retrouve pas -- a raison, sans quoi les couleurs
// s'accumuleraient indefiniment. Le journal les met donc de cote au moment ou il enregistre la
// suppression, alors qu'elles existent encore.
//
// A appeler quand le resultat d'une restauration revient, et pas avant : les fichiers doivent
// etre de retour pour que le re-scan suivant les retrouve, sinon il elaguerait a nouveau.
void undo_restore_colors(void);

// Vide les deux piles. A appeler quand les chemins memorises ne veulent plus rien dire.
void undo_reset(void);

#endif // UNDO_H
