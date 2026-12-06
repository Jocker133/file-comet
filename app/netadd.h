#ifndef NETADD_H
#define NETADD_H

// Carte « Ajouter un emplacement reseau » : une adresse \\serveur\partage que l'enumeration ne
// trouve pas (seuls les serveurs deja connus par une lettre montee y apparaissent) ne peut
// arriver que par la saisie. Elle s'ouvre depuis la ligne « Ajouter un emplacement... » de la
// section Reseau.

#include <windows.h>
#include "theme.h"

extern int g_netadd_open;

void netadd_open(void);                               // champ vide, curseur au debut
int  netadd_draw(const Theme *th, int w, int h);      // a chaque frame (arene de frame)
int  netadd_key(unsigned vk, int ctrl, int shift, HWND hwnd);   // 1 = touche consommee
int  netadd_char(unsigned c);                         // 1 = caractere consomme
int  netadd_over(void);                               // souris sur la carte
void netadd_close_request(void);                      // clic hors de la carte

#endif // NETADD_H
