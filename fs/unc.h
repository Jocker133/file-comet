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

// Serveur seul ("\\serveur") ou RACINE d'un partage ("\\serveur\partage", antislash final
// admis) -- pas un dossier plus profond. C'est la qu'un acces refuse veut dire "identifiant
// attendu" ; plus bas, il vise ce dossier-la. Prefixes "\\?\" et "\\.\" exclus.
int unc_is_root(const char *path);

// Ce a quoi se CONNECTER pour lire `path` avec un identifiant : la racine de son partage
// ("\\serveur\partage"), ou "\\serveur\IPC$" pour un serveur seul -- c'est par ce partage
// special que passe la liste des partages. `host` recoit le nom nu du serveur ("serveur"), celui
// qu'on montre et sous lequel Windows range l'identifiant retenu. 0 si `path` n'est pas sur un
// serveur ("\\?\" et "\\.\" exclus).
int unc_connect_target(const char *path, char *target, int tcap, char *host, int hcap);

#endif // UNC_H
