#ifndef ZIPOPS_H
#define ZIPOPS_H

// Ecrire dans les archives .zip depuis l'interface : coller, deposer, creer un dossier, supprimer,
// renommer DANS un zip ouvert comme un dossier, et "Compresser en zip" une selection.
//
// Chaque geste devient un travail d'archive (FopZip, fs/fileops.h) execute par le worker des
// operations sur fichiers ; son resultat revient par zipops_done. L'ancienne version de l'archive
// est gardee : Ctrl+Z la remet (journal UNDO_ZIP).
//
// Un nom deja present dans l'archive ouvre une CARTE de choix -- Remplacer, Garder les deux,
// Ignorer, avec "pareil pour les suivants" -- avant que quoi que ce soit ne parte.

#include <windows.h>
#include "theme.h"
#include "fileops.h"

// 1 si `path` designe un dossier (ou un element) DANS une archive : archive et chemin interne
// ('/', "" = racine) remplis.
int  zipops_split(const char *path, char *zp, int zcap, char *inner, int icap);
// Idem, mais pour un ELEMENT : l'archive elle-meme (chemin interne vide) n'en est pas un --
// supprimer ou renommer "a.zip" dans son dossier reste une operation de fichier ordinaire.
int  zipops_item(const char *path, char *zp, int zcap, char *inner, int icap);

// Ajoute des fichiers ou dossiers DU DISQUE dans le dossier d'archive `dest_dir`. move = 1 :
// couper-coller ou depot en deplacement -- les originaux partent a la Corbeille une fois
// l'archive ecrite (et reviennent avec Ctrl+Z). Renvoie 1 si la demande est prise en charge.
int  zipops_add(const char *dest_dir, const char *const *srcs, int n, int move);
// Retire des elements (chemins virtuels d'une meme archive).
int  zipops_delete(const char *const *paths, int n);
// Renomme des elements (chemins virtuels, meme archive). 0 = refuse (et dit pourquoi).
int  zipops_rename(const char *const *from, const char *const *to, int n);
// Nouveau dossier (ou fichier texte vide) dans le dossier d'archive `dir`, nom en edition ensuite.
int  zipops_new(const char *dir, int is_dir);
// "Compresser en zip" : nouvelle archive a cote de `clicked` (nom tire de lui), nom en edition.
int  zipops_compress(const char *const *paths, int n, const char *clicked);

// Resultat d'un travail d'archive (FopDone kind 9) : journal, Corbeille des originaux deplaces,
// edition du nom, messages. Le rafraichissement des panneaux reste a l'appelant.
void zipops_done(const FopDone *d);
// Le dossier `dir` est-il dans l'archive `zip` (ou est-il l'archive) ?
int  zipops_inside(const char *dir, const char *zip);

// --- Carte de conflit (popup modal) ---
extern int g_zc_open;
int  zipops_card_draw(const Theme *th, int w, int h);
int  zipops_card_key(unsigned vk);     // 1 = touche prise (toutes, tant que la carte est ouverte)
int  zipops_card_over(void);
void zipops_card_close(void);          // annule toute l'operation

#endif // ZIPOPS_H
