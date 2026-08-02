#ifndef TREEFIND_H
#define TREEFIND_H

// "Quels dossiers faut-il deplier pour reveler les correspondances du filtre ?"
//
// Le filtrage de la vue arbre ne voit que les branches DEPLIEES : une correspondance dans une
// branche fermee est invisible, faute d'avoir scanne son contenu. Ce module parcourt le
// sous-arbre en tache de fond et rend la liste des dossiers a ouvrir.
//
// Il ne reutilise PAS l'index de recherche (fs/search.c) : celui-ci est solidaire du mode
// recherche (generation par panneau, arenes par worker, affichage a plat) et l'emprunter pour
// un autre usage melangerait deux etats qui n'ont pas la meme duree de vie. Un parcours dedie
// coute une soixantaine de lignes et ne peut rien casser d'autre.

#define TREEFIND_MAX     256      // dossiers deplies au maximum
#define TREEFIND_BUDGET  400000   // entrees visitees au maximum

// Demande un parcours pour (dir, filter). Sans effet si le meme couple est deja en cours ou
// deja abouti -- la fonction est appelee a chaque frame, elle doit etre gratuite au repos.
// Un filtre vide annule la demande courante.
void treefind_request(const char *dir, const char *filter);

// (thread UI) 1 si un resultat vient d'arriver et attend d'etre applique.
int  treefind_consume(void);

// Resultat courant : dossiers a deplier, du plus proche de la racine au plus profond.
int         treefind_count(void);
const char *treefind_at(int i);
// 1 si le parcours a bute sur un plafond (trop de dossiers, ou budget d'entrees epuise) :
// le resultat est alors PARTIEL, et l'interface doit le dire plutot que de laisser croire
// que tout a ete trouve.
int  treefind_truncated(void);
// 1 tant qu'un parcours tourne (l'interface peut le signaler discretement).
int  treefind_busy(void);

void treefind_init(void);
void treefind_shutdown(void);   // a n'appeler qu'apres pool_wait_idle

#endif // TREEFIND_H
