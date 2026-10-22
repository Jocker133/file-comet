#ifndef POOL_H
#define POOL_H

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

// Soumet un travail de FOND au threadpool. `fn` sera appelee sur un thread du pool, avec
// `context`. `fn` doit terminer par CloseThreadpoolWork(work).
void pool_submit(PTP_WORK_CALLBACK fn, void *context);

// Meme contrat, pour un travail qu'un utilisateur ATTEND devant l'ecran : lister le dossier dans
// lequel il vient d'entrer, celui qu'il tape, la region d'image qu'il regarde. Ces travaux ont
// leurs PROPRES threads : ils ne passent jamais derriere le fond (indexation, passe de recherche
// dans le contenu, calcul des tailles), dont la file peut compter des centaines de taches et dont
// certaines tiennent leur thread pendant toute une passe sur un disque entier. A reserver aux
// travaux courts et declenches par un geste -- un travail long ici volerait la place des gestes.
void pool_submit_interactive(PTP_WORK_CALLBACK fn, void *context);

// Meme contrat, pour un travail de fond dont le resultat s'AFFICHE dans la vue courante : la
// taille des dossiers a l'ecran, la verification des resultats de recherche visibles. Il peut
// etre long (la taille de C:\Windows), il n'a donc pas sa place parmi les gestes ; mais derriere
// les lots d'une indexation, une colonne de tailles restait a ".." pendant tout le parcours. Ses
// threads sont a lui, peu nombreux.
void pool_submit_view(PTP_WORK_CALLBACK fn, void *context);

// --- Arret propre ---
// Les jobs du pool touchent de l'etat PARTAGE qui leur survit mal : sections critiques
// (g_size_lock, g_mailbox_lock), arenes, g_hwnd. Detruire tout ca pendant qu'un job tourne
// encore = section critique deja liberee sous les pieds d'un EnterCriticalSection, donc
// plantage a la fermeture (rare, non reproductible, et invisible en debug ou la fenetre de
// course est plus courte). D'ou ces deux primitives, a appeler AVANT toute destruction.

// Leve le drapeau d'abandon : les boucles longues doivent s'arreter des que possible.
void pool_begin_shutdown(void);
// 1 si l'abandon a ete demande. A SONDER par tout parcours potentiellement long (un calcul
// recursif de taille peut durer des minutes sur C:\Windows ; sans sondage, l'attente
// ci-dessous expirerait systematiquement et on n'aurait rien gagne).
int  pool_aborting(void);
// Attend que plus aucun job ne soit en vol, au plus `ms` millisecondes.
// Retourne 1 si le pool est vide (destruction SURE), 0 si l'attente a expire (dans ce cas
// il faut RENONCER a detruire l'etat partage : fuir a la sortie du processus ne coute rien,
// planter si).
int  pool_wait_idle(DWORD ms);

#endif // POOL_H
