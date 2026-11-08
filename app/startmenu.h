#pragma once
#include <wchar.h>

// Lancer l'application sans aller chercher l'exe : un raccourci dans le menu Demarrer (la
// recherche de Windows le trouve, on peut l'epingler) et une entree "App Paths" (Win+R,
// "filecomet"). L'application reste PORTABLE : pas d'installeur, juste ces deux traces, posees
// et retirees ensemble par une case des Options.
//
// La case ne se memorise pas dans les reglages : son etat, c'est l'existence du raccourci. Un
// raccourci retire a la main se voit donc decoche au lancement suivant, sans desaccord possible.

// --- Coeur, chemins en parametres (les tests travaillent dans un dossier et une cle a eux) ---
// `regkey` : sous-cle de HKEY_CURRENT_USER. Retour 1 = fait.
int sm_install(const wchar_t *lnk, const wchar_t *regkey, const wchar_t *exe);
int sm_uninstall(const wchar_t *lnk, const wchar_t *regkey);
int sm_read_target(const wchar_t *lnk, wchar_t *out, int cap);   // cible ENREGISTREE, sans resolution
// Exe deplace : le raccourci vise un fichier qui n'existe plus -> on le repointe sur `exe`.
// Un raccourci qui vise une AUTRE copie encore presente n'est pas touche (une copie de test
// lancee a cote ne doit pas s'approprier le raccourci). Retour 1 = repointe.
int sm_refresh(const wchar_t *lnk, const wchar_t *regkey, const wchar_t *exe);
// Epingles de la barre des taches : Windows en garde une COPIE a part du raccourci (dossier
// "User Pinned\TaskBar"), que sm_refresh ne touche pas. On repointe sur `exe` chaque .lnk de
// `dir` dont la cible a DISPARU et porte le meme nom de fichier que `exe` (une ancienne place
// de l'application). Le raccourci est modifie, pas recree : ce que Windows y a range reste.
// Retour = nombre d'epingles repointees.
int sm_refresh_pins(const wchar_t *dir, const wchar_t *exe);

// --- Emplacements reels (menu Demarrer de l'utilisateur, HKCU\...\App Paths) ---
int  startmenu_installed(void);
int  startmenu_set(int on);           // 1 = fait
void startmenu_startup_refresh(void);   // raccourci + epingles, sur un fil de fond
