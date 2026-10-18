#ifndef FILEACTIONS_H
#define FILEACTIONS_H

// Operations sur fichiers : collecte des chemins selectionnes, renommage en place
// (ouverture/validation), creation d'entree, et le DISPATCH du menu contextuel (menu_action,
// declare dans menu.h). S'appuie sur fileops.* (appels shell Win32) et sur l'etat d'edition
// partage de ui_state.h. Extrait de main.c dans app/fileactions.c.

// Rassemble les chemins UTF-8 des entrees selectionnees dans l'arene de frame.
// Renvoie le nombre d'entrees ; *out pointe vers un tableau de `count` chemins.
int  collect_selected_paths(const char ***out);

void refresh_current_dir(void);  // re-scanne le dossier courant (apres une operation fichier)
void start_rename(int ei);       // ouvre le champ d'edition sur l'entree `ei` (index P->files)
void commit_rename(void);        // valide le renommage (applique + re-scanne)
// Renommage de PLUSIEURS elements (defini dans main.c, qui tient l'etat des lignes) : 1 = fait,
// 0 = refuse (nom invalide, doublon, deja pris) -- la saisie reste alors ouverte.
int  multirename_commit(void);
void create_new_entry(int is_dir);
void create_new_from_template(int idx);   // "Nouveau > <modele>" (handler shell) // cree un dossier (1) ou un fichier vide (0), puis re-scanne

// menu_action(int) est declare dans menu.h (dispatcher des actions ACT_*).

#endif // FILEACTIONS_H
