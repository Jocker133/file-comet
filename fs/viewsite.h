#ifndef VIEWSITE_H
#define VIEWSITE_H

// "Site" d'ouverture : ce que l'Explorateur fournit a une application quand on y ouvre un
// fichier, et qu'un simple ShellExecute ne transmet pas. Le gestionnaire de lancement le
// consulte (SEE_MASK_FLAG_HINST_IS_SITE) pour connaitre la VUE d'ou vient le fichier : son
// dossier, son tri, ses colonnes. Il en tire les "fichiers voisins" -- c'est ainsi qu'une
// visionneuse comme Photos passe a l'image suivante avec les fleches, dans l'ordre de la vue.
//
// Mesure (sonde, 2026-11-22) : le lanceur demande SID_SFolderView -> IFolderView2, puis
// GetSelectedItem, IPersistIDList::GetIDList (le dossier), GetViewModeAndIconSize, GetGroupBy,
// GetSortColumnCount/GetSortColumns et IColumnManager::GetColumnCount/GetColumns. Il construit
// la liste lui-meme : la vue n'a pas a enumerer le dossier. Une requete WinRT
// (LauncherOptions.NeighboringFilesQuery) etait, elle, ignoree par Photos.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

// Cree le site pour `path` (fichier, UTF-16) : dossier = son parent, tri = `sort` (valeur de
// SortCol : nom, type, modifie, taille, cree, consulte) dans le sens `desc`. Renvoie un
// IServiceProvider* (compte de references a 1, a rendre par viewsite_release) ou NULL.
void *viewsite_create(const wchar_t *path, int sort, int desc);
// Rend la reference de l'appelant (le lanceur peut garder les siennes plus longtemps).
void  viewsite_release(void *site);

#endif // VIEWSITE_H
