#ifndef COPYUI_H
#define COPYUI_H

// Les deux cartes des copies et deplacements de notre moteur (fs/copyeng.c) :
//  - la carte de CONFLIT, modale : un nom deja pris a l'arrivee. Remplacer (l'ancien part a la
//    Corbeille ; deux dossiers se FUSIONNENT), Garder les deux, Ignorer, ou Annuler tout le
//    travail -- avec "pareil pour les suivants". Le worker attend la reponse : toutes les
//    questions viennent AVANT la copie, qui tourne ensuite sans plus rien demander.
//  - la carte des ECHECS, non modale, en bas : ce qui a ete saute en route, avec la raison, et
//    "Reessayer" pour ces elements-la seulement.

#include "theme.h"
#include "fileops.h"

extern int g_cq_open;                    // une question de conflit est affichee

int  copyui_draw(const Theme *th, int w, int h);   // les deux cartes
int  copyui_key(unsigned vk);            // 1 = touche prise (toutes, tant que la question est posee)
int  copyui_conflict_over(void);
void copyui_conflict_close(void);        // clic a cote : rien -- la question attend sa reponse
int  copyui_fails_over(void);            // la souris est sur la carte des echecs
// Resultat d'une copie ou d'un deplacement : ses echecs (s'il y en a) ouvrent la carte.
void copyui_done(const FopDone *d);

#endif // COPYUI_H
