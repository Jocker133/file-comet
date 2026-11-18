#ifndef PICKFOLDER_H
#define PICKFOLDER_H

// La fenetre "Choisir un dossier" de Windows (IFileOpenDialog en mode dossier).
//
// MODALE : elle fait tourner sa propre boucle de messages, donc des images de l'application.
// A appeler HORS de la construction d'une image (apres elle) -- l'arene ou vivent les chaines de
// la frame serait recyclee sous nos pieds.

#include <windows.h>

// Ouvre la fenetre sur `start` (UTF-8 ; NULL ou "" = l'emplacement par defaut de Windows).
// Rend 1 et le chemin choisi (UTF-8, dossier du systeme de fichiers) dans `out` ; 0 si
// l'utilisateur annule ou si la fenetre ne peut pas s'ouvrir.
int pick_folder(HWND owner, const char *start, char *out, int cap);

#endif // PICKFOLDER_H
