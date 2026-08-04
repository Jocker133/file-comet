#ifndef PROF_H
#define PROF_H

// Mesure du temps passe dans chaque phase d'une frame.
//
// But : arreter d'optimiser a l'aveugle. Tant qu'on ne sait pas ou part le temps,
// toute optimisation est une supposition -- y compris celles qui paraissent
// evidentes. Ce module ne juge rien, il compte.
//
// Les phases doivent SOMMER au total. C'est la seule discipline qui rend un
// profileur honnete : si les morceaux ne recouvrent pas l'ensemble, le temps
// manquant se cache dans l'angle mort, et on optimise ce qu'on mesure au lieu de
// ce qui coute. PROF_TOTAL est mesure independamment, precisement pour pouvoir
// verifier cette somme.

typedef enum {
    PROF_PRE = 0,     // animations, reconstruction de police, miniatures, debut de frame
    PROF_CONSUME,     // resultats de scan, tailles de dossiers, arbre, partages reseau
    PROF_FILTER,      // bascule du mode recherche et application du filtre
    PROF_BUILD,       // construction de l'interface (emission des shapes)
    PROF_ACTIONS,     // navigation, onglets, actions differees
    PROF_WATCH,       // mise a jour de l'ensemble surveille
    PROF_DRAW,        // envoi des lots au GPU
    PROF_PRESENT,     // presentation + recuperation de peripherique
    PROF_TOTAL,       // frame entiere, mesuree bout en bout
    PROF_COUNT
} ProfPhase;

// Fenetre glissante. 60 frames ~= 1 seconde a 60 im/s : assez long pour lisser le
// bruit d'ordonnancement, assez court pour qu'un ralentissement se voie tout de
// suite au lieu d'etre noye dans la moyenne.
#define PROF_WINDOW 60

// Ajoute un temps a la phase de la frame EN COURS. Plusieurs appels sur la meme
// phase s'additionnent -- utile si une phase est traversee en plusieurs morceaux.
//
// `ms` est un DELTA, pas un instant. Les instants absolus se gardent en double
// chez l'appelant (now_ms) ; ici on ne recoit qu'un ecart court, que le stockage
// en float represente sans perte utile.
void prof_add(ProfPhase p, double ms);

// Cloture la frame : verse les accumulations dans la fenetre et remet a zero.
void prof_frame_end(void);

float prof_avg(ProfPhase p);    // moyenne sur la fenetre
float prof_peak(ProfPhase p);   // pire frame de la fenetre
float prof_last(ProfPhase p);   // derniere frame close

// Somme des phases hors PROF_TOTAL. A comparer a prof_avg(PROF_TOTAL) : un ecart
// significatif signale du temps non couvert par le decoupage.
float prof_covered(void);

int prof_frames(void);          // echantillons valides (0..PROF_WINDOW)
void prof_reset(void);

const char *prof_name(ProfPhase p);

#endif
