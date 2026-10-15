#ifndef SHELLMENU_H
#define SHELLMENU_H

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

// Integration du menu contextuel du SHELL Windows (IContextMenu) : permet de recuperer
// les vrais verbes du systeme et des apps tierces (VLC, Git, 7-Zip, "Ouvrir avec",
// "Envoyer vers", "Proprietes"...) pour un fichier/dossier, et de les DECLENCHER.
//
// Strategie : on construit le HMENU du shell via QueryContextMenu, on en EXTRAIT les
// libelles/separateurs/sous-menus + l'offset de commande de chaque entree, puis File Comet
// les dessine dans SON propre menu (look maison) et invoque la commande choisie.

typedef struct ShellMenuItem {
    char  label[128];  // texte UTF-8 (vide pour un separateur)
    int   cmd;         // offset de commande pour l'invocation ; -1 = separateur ; -2 = sous-menu
    int   submenu;     // 1 = l'entree ouvre un sous-menu
    char  verb[48];    // verbe canonique ("open"/"cut"/"copy"/...) si dispo, sinon ""
    void *hsub;        // HMENU du sous-menu (si submenu) -- a passer a shellmenu_expand
    int   pos;         // position de l'entree dans son menu parent (pour WM_INITMENUPOPUP)
    void *hbmp;        // HBITMAP de l'icone de l'entree (NULL si aucune) -- a convertir avant shellmenu_free
} ShellMenuItem;

// Construit le menu contextuel shell pour le fichier/dossier `path` (UTF-8). Remplit
// items[] (jusqu'a `cap`) et renvoie le nombre d'entrees. Garde l'IContextMenu vivant en
// interne pour une invocation ulterieure -> appeler shellmenu_free() a la fermeture du menu.
// Renvoie 0 si indisponible (chemin invalide, echec COM...).
int  shellmenu_build(const char *path, ShellMenuItem *items, int cap);
// 1 si l'element du DERNIER shellmenu_build est introuvable (supprime ou deplace depuis qu'on
// l'affiche). Le test d'existence a tourne sur le thread du shell, jamais sur celui de l'UI.
int  shellmenu_last_missing(void);

// Menu shell pour PLUSIEURS elements (la selection), construit SANS que l'interface attende :
// des extensions examinent chaque element, et une selection de milliers de fichiers y passe du
// temps -- le menu s'ouvre avec nos actions et les verbes du shell s'y ajoutent a leur arrivee.
// paths[0] = l'element CLIQUE (c'est lui que vise le verdict "introuvable"). `notify` recoit
// WM_APP a la fin. Renvoie un ticket > 0, 0 si le thread est pris (a retenter), -1 si impossible.
// Le menu construit devient le menu COURANT : expand / invoke / free s'y appliquent ensuite.
int  shellmenu_build_multi_post(const char *const *paths, int n, HWND notify);
// 1 = pret (items recopies, *n, *missing = l'element clique est introuvable), 0 = encore en
// cours, -1 = abandonne ou perime.
int  shellmenu_build_multi_poll(int ticket, ShellMenuItem *items, int cap, int *n, int *missing);

// Idem mais pour le menu du FOND du dossier `folder` (clic droit dans le vide) : verbes
// "Ouvrir dans le Terminal", "Git Bash here", "Coller", etc. (via IShellFolder::CreateViewObject).
int  shellmenu_build_bg(const char *folder, ShellMenuItem *items, int cap);

// Prechauffage du DEMARRAGE : charge en fond les DLL d'extensions du shell (menus du fichier et
// du fond, sous-menu "Nouveau") pour `path`, afin que le premier vrai clic droit ne paie pas leur
// chargement. Poste SANS ATTENDRE sur le thread du shell, comme shellmenu_warm_dir_async.
// TOUTES les fonctions de ce module s'appellent depuis le thread de l'INTERFACE : leur etat
// (requete en composition, thread courant, requete en vol) n'est pas protege. Un ancien
// prechauffage les appelait d'un autre thread ; un clic droit pendant ce temps pouvait ecraser
// la requete en cours. `notify` recoit WM_APP a la fin. 0 = a retenter (une requete court).
int  shellmenu_startup_warm_async(const char *path, HWND notify);
// 1 quand ce prechauffage est fini (ou sans objet). L'interroger fait respecter le delai de garde.
int  shellmenu_startup_warmed(void);

// Prepare EN FOND le menu du fond et le sous-menu "Nouveau" de `folder`, SANS ATTENDRE : les
// extensions tierces y passent des centaines de ms au premier passage dans un dossier, et
// l'attente synchrone rendait la fenetre sourde aux clics pendant ce temps. `notify` recoit
// WM_APP a la fin. Renvoie 0 si une preparation court encore (a retenter plus tard), 1 sinon.
int  shellmenu_warm_dir_async(const char *folder, HWND notify);
// 1 tant qu'une preparation court. L'interroger fait aussi respecter le delai de garde.
int  shellmenu_async_busy(void);

// Peuple puis enumere le SOUS-MENU `hsub` (HMENU renvoye dans items[].hsub), situe a la
// position `pos` dans son parent. Remplit out[] (jusqu'a `cap`), renvoie le nombre d'items.
// Doit etre appele alors que le menu courant (shellmenu_build) est encore vivant.
int  shellmenu_expand(void *hsub, int pos, ShellMenuItem *out, int cap);

// Icone d'un verbe de menu de dossier ("git_shell", "AnyCode"...) lue dans le registre, comme
// l'Explorateur. Repli quand items[].hbmp est absent (les extensions ne le renseignent pas de
// facon fiable). Renvoie un HICON a DETRUIRE par l'appelant (DestroyIcon), ou NULL.
void *shellmenu_verb_icon(const char *verb);

// Invoque la commande d'offset `cmd` (valeur renvoyee dans items[].cmd) sur le menu courant.
void shellmenu_invoke(int cmd, HWND owner);

// Libere l'IContextMenu et le HMENU du menu courant (idempotent).
void shellmenu_free(void);

// --- Sous-menu "Nouveau" (handler shell CLSID_NewMenu, celui de l'Explorateur) ---
// Remplit items[] avec Dossier / Raccourci / separateur / modeles de fichiers, icones comprises.
// Contexte COM independant de shellmenu_build* -> les deux menus coexistent.
int  shellnew_build(const char *folder, ShellMenuItem *items, int cap);
void shellnew_invoke(int cmd, HWND owner);   // cmd = items[].cmd
void shellnew_free(void);
// Remplit items[].verb avec l'extension (".txt") deduite du libelle, pour les entrees du
// sous-menu "Nouveau" (le handler shell n'expose aucun verbe). Appelee par shellnew_build.
void shellnew_resolve_exts(ShellMenuItem *items, int n);
// Cree `dest_path` (UTF-8, ne doit pas exister) a partir du modele ShellNew de `ext` (".txt").
// Renvoie 1 si le fichier a ete cree.
int  shellnew_create(const char *ext, const char *dest_path);

#endif // SHELLMENU_H
