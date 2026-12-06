#ifndef NETCONN_H
#define NETCONN_H

// Connexion a un serveur reseau AVEC UN IDENTIFIANT, sans passer par l'Explorateur. La connexion
// vaut pour toute la session Windows : une fois etablie, l'API fichier lit le serveur comme
// n'importe quel dossier, dans tous les panneaux.
//
// Elle tourne sur un fil a part : un serveur lent a repondre (un NAS qui sort de veille, un nom
// inconnu) peut retenir l'appel une vingtaine de secondes, que l'interface ne doit pas subir.

// Lance la connexion a `target` (cf. unc_connect_target) sous `user` / `pass` (UTF-8). Avec
// `remember`, l'identifiant est confie au Gestionnaire d'identification de Windows sous le nom
// `host`, apres une connexion REUSSIE seulement : Windows le presentera de lui-meme aux
// connexions suivantes, apres un redemarrage aussi. Le fil travaille sur SA copie du mot de
// passe et l'efface en sortant. `wake` recoit WM_APP a la fin.
// 1 = lancee ; 0 = une connexion court deja.
int netconn_start(const char *target, const char *host, const char *user, const char *pass,
                  int remember, void *wake);

// 1 si une connexion est en cours.
int netconn_busy(void);

// Resultat d'une connexion terminee, une seule fois : 1 et *err (0 = connecte, sinon le code
// Windows, a lire avec neterr_kind) ; 0 tant qu'il n'y a rien de neuf.
int netconn_take(unsigned long *err);

#endif // NETCONN_H
