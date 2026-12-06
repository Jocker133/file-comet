#ifndef NETLOGIN_H
#define NETLOGIN_H

// Carte « Se connecter a SERVEUR » : identifiant, mot de passe, « Retenir ». Elle s'ouvre depuis
// l'ecran d'un serveur qui refuse l'acces (identifiant attendu, invite bloque, signature exigee)
// et connecte File Comet lui-meme -- l'Explorateur n'a plus a servir d'intermediaire.

#include <windows.h>
#include "theme.h"

extern int g_nl_open;

// Ouvre la carte pour le serveur de `dir` (chemin du panneau qui a echoue). Sans effet si `dir`
// n'est pas sur un serveur.
void netlogin_open(const char *dir);

int  netlogin_draw(const Theme *th, int w, int h);   // a chaque frame (formes de l'arene de frame)
int  netlogin_key(unsigned vk, int ctrl, int shift, HWND hwnd);   // 1 = touche consommee
int  netlogin_char(unsigned c);                      // 1 = caractere consomme
int  netlogin_over(void);                            // souris sur la carte
void netlogin_close_request(void);                   // clic hors de la carte

// A chaque frame : 1 quand une connexion vient de REUSSIR, avec le nom du serveur dans `host` --
// a l'appelant de relire les panneaux poses dessus. Un echec reste affiche dans la carte.
int  netlogin_pump(char *host, int cap);

#endif // NETLOGIN_H
