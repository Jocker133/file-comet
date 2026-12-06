#ifndef NETERR_H
#define NETERR_H

// POURQUOI UN CHEMIN RESEAU NE SE LIT PAS. Windows renvoie un code precis (accès invite bloque,
// signature exigee, SMB1 desactive, identifiant refuse...), puis l'Explorateur comme une liste
// vide le noient dans un "introuvable" ou un ecran vierge. Le code est la, il suffit de le lire :
// ce module le ramene a une CAUSE que l'interface sait expliquer, avec ce qu'il faut faire.
//
// Les codes ont ete releves sur une vraie machine (sonde WNetOpenEnum / FindFirstFile), pas
// devines : 1272 invite bloque, 0x80090006 signature exigee, 384 SMB1, 5 au niveau d'un serveur
// qui veut un identifiant, 1326 identifiant refuse, 1203 / 53 serveur introuvable, 67 partage
// introuvable.

typedef enum NetErr {
    NETERR_NONE = 0,   // pas d'erreur, ou code sans rapport avec le reseau
    NETERR_GUEST,      // connexion invite refusee par la strategie de Windows
    NETERR_SIGNING,    // Windows exige la signature SMB, le serveur ne la fournit pas
    NETERR_SMB1,       // le serveur ne parle que SMB1, desactive dans Windows
    NETERR_DENIED,     // acces refuse (au niveau d'un serveur ou d'un partage : identifiant attendu)
    NETERR_LOGIN,      // identifiant ou mot de passe refuse, compte bloque ou expire
    NETERR_CONFLICT,   // une connexion au meme serveur existe deja avec un autre identifiant
    NETERR_NOHOST,     // serveur introuvable ou injoignable
    NETERR_NOSHARE,    // le serveur repond, ce partage n'existe pas
    NETERR_DROPPED,    // la connexion s'est coupee en route
    NETERR_OTHER       // un echec, mais d'une cause que ce module ne nomme pas
} NetErr;

// Code d'erreur Windows (Win32, HRESULT ou NTSTATUS tels que les API reseau les rendent) -> cause.
// Pur : aucun appel systeme. 0 -> NETERR_NONE.
NetErr neterr_kind(unsigned long err);

// Texte SYSTEME du code (langue de Windows), en UTF-8, sans fin de ligne. 0 si Windows n'en a pas.
int neterr_system_text(unsigned long err, char *out, int cap);

#endif // NETERR_H
