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
//   - ARCHIVE    : une archive zip modifiee (app/zipops.c). pairs[0] = { ancienne version gardee
//                  -- "" pour une archive CREEE --, archive } ; les paires suivantes portent dans
//                  `src` les originaux d'un couper-coller, partis a la Corbeille -- ou, avec
//                  `dst` renseigne, { ancienne version, AUTRE archive } d'un deplacement
//                  d'archive a archive. Annuler remet
//                  l'ancienne version (ou envoie l'archive creee a la Corbeille) et ramene les
//                  originaux. Pas de retablissement, pour la meme raison que la copie.
//   - EXTRACTION : des elements sortis d'une archive (app/zipops.c). pairs[0] comme pour ARCHIVE
//                  (sauvegarde "" quand l'archive n'a pas change, c.-a-d. hors deplacement) ; puis
//                  { "", element pose } et { element remplace, "" }. Annuler retire les elements
//                  poses, ramene de la Corbeille ceux qu'ils avaient remplaces, et remet l'archive.
typedef enum { UNDO_NONE = 0, UNDO_RENAME, UNDO_MOVE, UNDO_COPY, UNDO_DELETE, UNDO_ZIP, UNDO_EXTRACT } UndoKind;

// Enregistre une operation reussie. `pairs[i].src` = etat AVANT, `.dst` = etat APRES.
// `failed` = elements que le shell n'a pas su traiter (0 = tout est passe).
// Vide la pile de retablissement : une nouvelle action rend caduque toute reprise.
void undo_record(UndoKind kind, const struct FopMove *pairs, int n, int failed);

// --- Lecture du journal, pour le MONTRER -------------------------------------------------------
// Le journal savait deja tout ce qu'il fallait ; il ne le disait a personne. Or une operation sur
// fichiers est silencieuse et invisible : on deplace deux cents elements dans le mauvais dossier
// et rien ne le signale, on renomme et l'ancien nom a disparu de l'ecran comme de la memoire.
// Ctrl+Z existe, mais en aveugle -- on ne sait ni ce qu'il defera, ni jusqu'ou on peut remonter :
// on appuie et on espere. Rendre la pile lisible transforme un pari en decision.
typedef struct {
    UndoKind kind;
    int      n;          // elements reellement traites
    int      failed;     // elements que le shell n'a pas su traiter
    double   when;       // now_ms() au moment de l'enregistrement
    char     dir[512];   // dossier ou ca s'est passe (celui de l'etat AVANT)
    char     dest[512];  // dossier d'arrivee ; vide si sans objet (renommage, suppression)
    char     leaf[256];  // nom du premier element -- suffit a nommer une operation a un seul
    char     leaf2[256]; // nom d'arrivee, pour un renommage
    int      undoable;   // 1 pour la plus recente SEULEMENT : annuler en cascade, ce sont N
                         // operations disque reelles, dont certaines peuvent echouer en route et
                         // laisser le disque dans un etat que personne n'a voulu.
} UndoInfo;

int  undo_history_count(void);              // 0..32 ; l'indice 0 est la plus RECENTE
int  undo_history_get(int i, UndoInfo *out);
// Retire UNE entree. Elle disparait du journal ET de ce que Ctrl+Z peut atteindre : le journal
// n'est pas un double de la pile d'annulation, c'est la MEME chose vue autrement. Oublier une
// operation, c'est renoncer a l'annuler -- et l'interface ne l'offre que sur les entrees qui ne
// sont deja plus annulables d'un seul geste.
void undo_history_dismiss(int i);

// Le journal est un enregistrement de ce que quelqu'un a fait de son disque. Il doit pouvoir
// disparaitre sur demande, sans qu'on ait a fermer l'application.
void undo_history_clear(void);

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
