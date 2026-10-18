#ifndef QUICKLOOK_H
#define QUICKLOOK_H

// Pont vers QuickLook (projet libre QL-Win/QuickLook) : une application A PART, installee ou non
// par l'utilisateur, qui montre l'apercu d'un fichier dans une fenetre flottante. Elle sait lire
// la selection de l'Explorateur, pas la notre : c'est donc nous qui lui envoyons le chemin.
// Dependance OPTIONNELLE : QuickLook absent, rien ne change, sauf un message a la demande.
//
// Tout s'appelle du thread UI ; les envois partent d'un thread a soi (cf. quicklook.c).

// Ouvre l'apercu de `path`, ou le ferme s'il le montre deja. A partir de la, l'apercu suit
// l'element courant (quicklook_follow).
void quicklook_toggle(const char *path);

// 1 si un apercu a ete demande : l'appelant fournit alors l'element courant a chaque frame.
int  quicklook_following(void);

// Element courant du panneau actif ; n'envoie rien tant qu'il ne change pas.
void quicklook_follow(const char *path);

// 1, une seule fois, si la derniere demande n'a trouve personne (QuickLook pas lance).
int  quicklook_take_missing(void);

#endif // QUICKLOOK_H
