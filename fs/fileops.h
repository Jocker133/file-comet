#ifndef FILEOPS_H
#define FILEOPS_H

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

// Construit, a partir de `count` chemins UTF-8, le tampon "double-null" UTF-16
// attendu par SHFileOperation et CF_HDROP : "chemin1\0chemin2\0\0".
// Ecrit dans out[out_cap] (en wchar_t). Retourne le nombre de wchar_t ecrits
// (terminateurs compris), ou 0 si ca ne tient pas / en cas d'erreur.
int fileops_make_pathlist(const char *const *paths, int count, wchar_t *out, int out_cap);

// Envoie `count` fichiers (chemins UTF-8) vers la corbeille (recuperable).
// Affiche la confirmation Windows, modale sur `owner`. 1 si succes.
int fileops_delete(const char *const *paths, int count, HWND owner);

// Place `count` fichiers (chemins UTF-8) dans le presse-papier (format CF_HDROP),
// en mode copie (cut=0) ou deplacement (cut=1, comme Couper dans l'Explorateur).
int fileops_clipboard_set(const char *const *paths, int count, int cut, HWND owner);

// Colle le contenu du presse-papier (s'il contient des fichiers) dans `dest_dir`
// (UTF-8). Respecte le mode copie/deplacement pose par Copier/Couper. 1 si succes.
int fileops_paste(const char *dest_dir, HWND owner);

// Copie (move=0) ou deplace (move=1) `count` fichiers/dossiers (chemins UTF-8) vers
// `dest_dir`. Dialogue natif SHFileOperation (progression, conflits, annulation). 1 si succes.
int fileops_copy_move(const char *const *paths, int count, const char *dest_dir, int move, HWND owner);

// Renomme `old_path` en `new_path` (chemins UTF-8, meme dossier). 1 si succes.
int fileops_rename(const char *old_path, const char *new_path, HWND owner);

// Ouvre `path` (UTF-8) avec l'application par defaut (comme un double-clic dans
// l'Explorateur) via ShellExecuteW. 1 si succes.
int fileops_open(const char *path);

// Place le texte UTF-8 `text` dans le presse-papier (CF_UNICODETEXT). 1 si succes.
// Sert au "Copier en tant que chemin d'acces".
int fileops_copy_text(const char *text, HWND owner);

// Recupere le TEXTE du presse-papier (CF_UNICODETEXT) en UTF-8 dans `out` (tronque a une
// frontiere de code point si trop long). 1 si du texte a ete lu.
int fileops_paste_text(char *out, int cap);

// Ouvre la boite de dialogue "Proprietes" du shell pour `path` (UTF-8). 1 si succes.
int fileops_properties(const char *path, HWND owner);

// 1 si un fichier ou dossier existe au chemin `path` (UTF-8).
int fileops_exists(const char *path);

// Cree un dossier au chemin `path` (UTF-8). 1 si succes.
int fileops_create_dir(const char *path);

// Cree un fichier vide au chemin `path` (UTF-8), echoue s'il existe deja. 1 si succes.
int fileops_create_file(const char *path);

// Compose un nom : "stem ext" si n<=1, sinon "stem (n) ext" (le compteur s'insere
// AVANT l'extension). Ex: ("Nouveau fichier", ".txt", 3) -> "Nouveau fichier (3).txt".
void fileops_new_name(char *out, int cap, const char *stem, const char *ext, int n);

// Compose un nom de COPIE a partir du nom `leaf` (UTF-8), facon Explorateur :
//   n<=1 -> "<base> - Copie<ext>" ; n>=2 -> "<base> - Copie (n)<ext>".
// `base` = leaf sans extension, et sans un eventuel suffixe " - Copie [(k)]" deja
// present (pour indexer au lieu d'empiler les "- Copie"). Ex:
//   ("a.txt",1)->"a - Copie.txt" ; ("a - Copie.txt",2)->"a - Copie (2).txt".
void fileops_copy_name(char *out, int cap, const char *leaf, int n);

#endif // FILEOPS_H
