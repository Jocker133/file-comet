#ifndef BINVIEW_H
#define BINVIEW_H

// La CORBEILLE, vue par le shell.
//
// Sur le disque, la corbeille n'est pas un dossier : c'est un dossier PAR VOLUME ($Recycle.Bin
// a la racine de chacun), ou les elements portent un nom interne ($R......ext) et ou leur
// emplacement d'avant suppression n'est plus qu'une propriete. Lister le $Recycle.Bin du lecteur
// systeme montrait donc des noms illisibles, et rien de ce qui a ete supprime sur les autres
// lecteurs. Seul le shell rassemble les corbeilles de tous les volumes en une seule -- celle de
// l'Explorateur -- et seul lui sait restaurer.
//
// Ce module ouvre cette corbeille-la, et en tire un listing (nom d'origine, dossier d'origine,
// date de suppression) et les proprietes dont la restauration a besoin.

#include "arena.h"
#include "files.h"   // FileList

// Adresse SENTINELLE de la vue corbeille (pas un dossier disque, comme THISPC_PATH).
#define BIN_PATH "::bin"

// Corbeille ouverte : les interfaces COM derriere, opaques pour l'appelant. Ouvrir initialise
// COM sur le thread courant (et le referme a la fermeture si c'est nous qui l'avions ouvert).
typedef struct BinFolder {
    void *pidl;      // LPITEMIDLIST de la corbeille
    void *desktop;   // IShellFolder * (bureau)
    void *folder;    // IShellFolder * (corbeille)
    void *folder2;   // IShellFolder2 * (colonnes : emplacement et date), ou NULL
    int   uninit;    // 1 = CoUninitialize a la fermeture
} BinFolder;

int  bin_open(BinFolder *b);    // 1 si la corbeille a pu etre ouverte
void bin_close(BinFolder *b);

// Proprietes d'une entree (`child` = LPCITEMIDLIST rendu par l'enumeration du dossier).
// Dossier d'AVANT suppression ("C:\Users\x\Documents"), 1 si connu.
int    bin_item_from(const BinFolder *b, const void *child, wchar_t *out, int cap);
// Nom AFFICHE de l'entree (le nom d'origine, tel que l'Explorateur le montre), 1 si connu.
int    bin_item_name(const BinFolder *b, const void *child, wchar_t *out, int cap);
// Chemin d'origine complet = dossier + nom, 1 si les deux sont connus.
int    bin_item_origin(const BinFolder *b, const void *child, wchar_t *out, int cap);
// Date de suppression, en jours depuis 1899 (le DATE de l'automation). 0 si absente.
double bin_item_deleted(const BinFolder *b, const void *child);

// Listing de la corbeille pour un panneau : une entree par element, `dirs[i]` = dossier
// d'origine, `mtime` = date de suppression (l'en-tete de colonne le dit), taille et dates de
// creation/acces d'origine. Tourne sur un thread du pool, comme les autres producteurs.
FileList bin_scan(Arena *ea, Arena *sa);

// --- Logique pure (testable) ------------------------------------------------------------------
// Choisit le nom a afficher entre le nom AFFICHE par le shell et le nom trouve dans les
// donnees de fichier de l'entree. Le shell peut cacher l'extension du premier (reglage
// "masquer les extensions") ; le second peut etre le nom INTERNE ($R......). On prend le second
// quand il prolonge le premier (meme radical, extension en plus), le premier sinon.
void bin_pick_name(const char *display, const char *found, char *out, int cap);
// DATE de l'automation (jours depuis 1899, heure LOCALE) -> FILETIME (UTC). 0 -> 0.
unsigned long long bin_vdate_to_filetime(double vdate);

#endif // BINVIEW_H
