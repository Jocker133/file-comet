#ifndef SETTINGS_H
#define SETTINGS_H

// Persistance des reglages dans un FICHIER JSON ecrit/lu a la main (FileComet-UserData.json) :
// theme, langue, geometrie de fenetre, arbre de panneaux/onglets, marque-pages, recents.
// Emplacement : "portable" a cote de l'exe si le dossier est inscriptible, sinon
// %APPDATA%\FileComet\. Ecriture ATOMIQUE (fichier .tmp + rename) pour ne jamais corrompre.
// Au 1er lancement sans JSON, on migre une fois les anciens reglages du registre Windows.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>   // HWND

#define REG_PATH "Software\\FileComet"   // ancien stockage : lu UNE FOIS pour migration

void settings_save(HWND hwnd);   // serialise tout l'etat -> JSON (ecriture atomique) + cache des tailles
int  settings_save_json(HWND hwnd);   // le JSON SEUL ; 1 = ecrit. hwnd NULL : sans la cle "window"
// Fichier de reglages IMPOSE, au lieu de celui resolu au lancement (portable / %APPDATA%). Sert au
// test d'aller-retour (--settings-roundtrip) : appele avant settings_load, il garantit que le vrai
// fichier de l'utilisateur n'est jamais ouvert.
void settings_set_path(const char *path_utf8);
void settings_load(void);        // recharge layout + theme + bookmarks + recents au demarrage
// Le DOSSIER des reglages (portable a cote de l'exe, sinon %APPDATA%\FileComet), sans barre
// finale : c'est la que vivent aussi les autres fichiers persistants de l'application.
void settings_dir(char *out, int cap);
void restore_window(HWND hwnd);  // positionne/affiche la fenetre depuis le JSON (ou defaut)
int  settings_get_lang(void);    // langue sauvegardee (avant places_init) ; -1 si aucune

// Fichier de reglages trouve au lancement mais inexploitable. Lu UNE fois (remis a zero) par
// l'interface, qui previent l'utilisateur. `path` recoit le fichier concerne.
enum { UD_NOTICE_NONE = 0,
       UD_NOTICE_SET_ASIDE,   // pas du JSON valide : renomme a cote, intact ; defauts charges
       UD_NOTICE_LOCKED };    // illisible et pas deplacable : laisse en place, rien ne sera ecrit
int  settings_take_notice(char *path, int cap);

// Marque "etat modifie" -> sauvegarde differee (debounce) geree par la boucle principale.
void settings_mark_dirty(void);
// A appeler regulierement dans la boucle : ecrit si une modif attend depuis > delai d'inactivite.
void settings_flush_if_due(HWND hwnd);

#endif // SETTINGS_H
