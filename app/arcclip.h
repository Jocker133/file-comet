#ifndef ARCCLIP_H
#define ARCCLIP_H

// Elements d'ARCHIVE (zip, tar, 7z...) vers les autres applications : presse-papier et glisser.
//
// Un element d'archive n'existe sur aucun disque : un CF_HDROP qui le nomme ("a.zip\x.txt") fait
// echouer l'Explorateur. On publie donc des fichiers VIRTUELS, comme un navigateur ou une
// messagerie : un descripteur (noms relatifs, tailles, dates, dossiers d'abord) et, pour chaque
// fichier, un flux extrait AU VOL quand la cible le lit. Rien n'est ecrit d'avance, rien ne reste
// derriere -- et rien ne survit a la fermeture de l'application.

#include <windows.h>
#include <ole2.h>

// 1 si un des chemins est un element d'archive (c'est alors a ce module de les publier).
int arcclip_wanted(const char *const *paths, int n);

// Presse-papier. `cut` : couper -- les elements quitteront l'archive quand la cible aura colle.
int arcclip_set(const char *const *paths, int n, int cut);

// Objet de glisser pour ces chemins (une reference, a liberer). NULL si rien a publier.
IDataObject *arcclip_dataobject(const char *const *paths, int n);

// Fil de l'interface, a chaque tour : les suites d'un couper (retirer de l'archive ce qu'une
// autre application a colle).
void arcclip_pump(void);

// Fermeture : nos elements quittent le presse-papier (leurs flux ne seraient plus servis).
void arcclip_shutdown(void);

#endif // ARCCLIP_H
