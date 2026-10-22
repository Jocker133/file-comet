#ifndef SEARCHGONE_H
#define SEARCHGONE_H

// Resultats de recherche qui DISPARAISSENT du disque. Une recherche est une photo : rien ne la
// rafraichit (re-indexer couterait une passe complete), et un fichier supprime ou renomme
// ailleurs -- l'Explorateur, un autre programme -- y restait, ouvrable en apparence. On verifie
// donc, toutes les SG_PERIOD_MS et au retour dans la fenetre, les SEULES lignes a l'ecran
// (quelques dizaines de GetFileAttributes, hors partages reseau) ; une ligne disparue est
// retiree, et son entree marquee `is_missing` pour qu'un changement de filtre ne la ramene pas.

#include "app.h"

// A appeler a chaque tour de boucle (fil UI). 1 = une verification peut partir maintenant :
// l'appelant ajoute alors chaque panneau AFFICHE (searchgone_add) puis la lance (searchgone_submit).
int  searchgone_begin(void);
void searchgone_add(Pane *p, int pane_idx);
void searchgone_submit(void);
// Fil UI : applique le resultat d'une verification terminee. 1 = des lignes ont ete retirees.
int  searchgone_apply(void);
// Verifier sans attendre la periode (retour dans la fenetre).
void searchgone_poke(void);

// Retire de la vue de recherche les lignes dont `drop[k]` (indice d'AFFICHAGE) vaut 1, et marque
// leurs entrees disparues. Le focus et l'ancre suivent leur ligne ; compteurs mis a jour.
void search_rows_drop(Pane *p, const unsigned char *drop);

#endif // SEARCHGONE_H
