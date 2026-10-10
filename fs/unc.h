#ifndef UNC_H
#define UNC_H

// Chemins UNC ("\\serveur\partage") : manipulation PURE de chaines, sans I/O ni dependance
// Windows. Sert au libelle des lecteurs reseau (fs/places.c) et, plus tard, a l'enumeration
// des partages d'un serveur. Garde ce module sans appel systeme : c'est ce qui le rend
// testable directement dans fc_tests.exe.

// Decoupe "\\serveur\partage" -> server = "\\serveur" (antislashs de tete GARDES, c'est ce
// qu'attendent les API reseau) et *share = "partage" (pointeur DANS `unc`, pas une copie).
// 1 si la chaine a bien cette forme, 0 sinon (server vide, *share = ""). Un serveur seul
// ("\\serveur") est refuse : il n'y a pas d'emplacement a designer.
int unc_split(const char *unc, char *server, int server_cap, const char **share);

// Le chemin designe-t-il un SERVEUR seul ("\\serveur" ou "\\serveur\"), sans partage ?
// Ce n'est pas un dossier : on n'y lit rien par l'API fichier, on demande ses partages au
// reseau (ou ses distributions, pour "\\wsl.localhost"). Les prefixes "\\?\" et "\\.\"
// (chemins longs, peripheriques) n'en sont pas.
int unc_is_server(const char *path);

#endif // UNC_H
