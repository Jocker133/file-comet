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
// Meme chose pour des sources TEMPORAIRES, ecrites dans `tmpdir` (fichiers deposes par un
// navigateur) : le dossier est efface une fois l'ajout fait, abandonne ou refuse.
int  zipops_add_staged(const char *dest_dir, const char *const *srcs, int n, const char *tmpdir);
// Retire des elements (chemins virtuels d'une meme archive).
int  zipops_delete(const char *const *paths, int n);
// Renomme des elements (chemins virtuels, meme archive). 0 = refuse (et dit pourquoi).
int  zipops_rename(const char *const *from, const char *const *to, int n);
// Nouveau dossier (ou fichier texte vide) dans le dossier d'archive `dir`, nom en edition ensuite.
int  zipops_new(const char *dir, int is_dir);
// "Compresser en zip" : nouvelle archive a cote de `clicked` (nom tire de lui), nom en edition.
int  zipops_compress(const char *const *paths, int n, const char *clicked);
// Pareil, en .tar.gz.
int  zipops_compress_tgz(const char *const *paths, int n, const char *clicked);
// `path` est-il (dans) une archive qu'on sait lire mais pas ecrire (.7z, .tar.xz) ? Le dit alors
// d'un message si `say`.
int  zipops_readonly(const char *path, int say);

// EXTRAIT des elements d'archive (chemins virtuels) vers le dossier DISQUE `dest_dir` : coller,
// copier vers l'autre panneau, deposer. move = 1 : ils quittent ensuite l'archive. Un nom deja
// present ouvre la meme carte de choix ; un element remplace part a la Corbeille, et Ctrl+Z remet
// tout comme avant (journal UNDO_EXTRACT). Les sources qui ne sont pas dans une archive suivent la
// copie ordinaire. 0 = aucune source dans une archive (rien fait), 1 = pris en charge.
int  zipops_extract(const char *dest_dir, const char *const *srcs, int n, int move);
// Menu d'un fichier .zip : tout son contenu a cote de lui (into_folder = 0, carte en cas de
// conflit), ou dans un dossier neuf a son nom (into_folder = 1).
int  zipops_extract_all(const char *zip, int into_folder);

// Resultat d'un travail d'archive (FopDone kind 9) : journal, Corbeille des originaux deplaces,
// edition du nom, messages. Le rafraichissement des panneaux reste a l'appelant.
void zipops_done(const FopDone *d);
// Le dossier `dir` est-il dans l'archive `zip` (ou est-il l'archive) ?
int  zipops_inside(const char *dir, const char *zip);

// --- Carte d'AVANCEMENT (travail d'archive de plus d'une seconde) ---
// Non bloquante, en bas de la fenetre : nom de l'archive, barre, debit, temps restant, Annuler.
int    zipops_progress_draw(const Theme *th, int w, int h);
int    zipops_progress_over(void);       // la souris est sur la carte (rien dessous ne reagit)
double zipops_progress_due_ms(void);     // prochain redessin voulu (ms), -1 = rien en cours
float  zipops_progress_top(void);        // haut de la carte affichee, -1 = aucune

// --- Carte de conflit (popup modal) ---
extern int g_zc_open;
int  zipops_card_draw(const Theme *th, int w, int h);
int  zipops_card_key(unsigned vk);     // 1 = touche prise (toutes, tant que la carte est ouverte)
int  zipops_card_over(void);
void zipops_card_close(void);          // annule toute l'operation

#endif // ZIPOPS_H
