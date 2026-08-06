#ifndef SHARES_H
#define SHARES_H

// Partages d'un serveur SMB. Monter une lettre reseau ne donne acces qu'a UN partage ; le
// serveur en expose souvent une dizaine. Ce module demande la liste complete a chaque serveur
// connu, pour qu'on puisse proposer les autres sans que l'utilisateur ait a les monter.
//
// L'enumeration part obligatoirement en tache de fond : interroger un serveur qui ne repond
// plus bloque sur le delai SMB, soit des dizaines de secondes. Elle passe donc par le pool
// (core/pool.h), qui sait l'abandonner a la fermeture.
//
// Cadence : UNE passe par serveur, au demarrage, et rien d'autre. La liste des partages d'un
// serveur bouge a l'echelle du mois, alors que chaque sondage coute un aller-retour reseau
// qui peut pendre -- un rafraichissement periodique depenserait beaucoup pour ne presque
// jamais rien apprendre. Une nouvelle passe se demande explicitement (shares_rescan).

#define SHARE_MAX       128
#define SHARE_NAME_MAX  128

typedef struct NetShare {
    char server[128];              // "\\serveur"
    char name[SHARE_NAME_MAX];     // "photos"
    char unc[1024];                // "\\serveur\photos" -- directement navigable
    char remark[160];              // commentaire declare par le serveur ("" si aucun)
    unsigned long long free_bytes, total_bytes;   // 0 si le serveur n'a pas repondu
} NetShare;

// --- Tri des types de partage ---
// Le type renvoye par l'enumeration melange un type de BASE dans les bits faibles et des
// DRAPEAUX dans les bits forts. Comparer l'entier entier a zero marcherait par accident (les
// partages d'administration ont le bit SPECIAL a 1, donc un type non nul) mais masquerait
// l'intention ; on separe donc explicitement les deux.
#define SHARE_TYPE_MASK     0x000000FFu
#define SHARE_TYPE_DISK     0x00000000u
#define SHARE_TYPE_SPECIAL  0x80000000u

// 1 si ce partage est un dossier que l'utilisateur a une raison d'ouvrir. Ecarte les
// imprimantes, les peripheriques et les canaux IPC (type de base different), ainsi que les
// partages d'administration C$ / ADMIN$ / IPC$ (drapeau SPECIAL) : ils ne sont pas faits pour
// etre parcourus et demandent de toute facon des droits qu'on n'a generalement pas.
static int share_is_folder(unsigned type) {
    if ((type & SHARE_TYPE_MASK) != SHARE_TYPE_DISK) return 0;
    if (type & SHARE_TYPE_SPECIAL) return 0;
    return 1;
}

void shares_init(void);        // section critique du module (au demarrage)
void shares_shutdown(void);    // a n'appeler qu'apres pool_wait_idle

// Met un serveur ("\\serveur") en file d'enumeration. Sans effet s'il est deja connu.
void shares_scan_server(const char *server);
// Oublie tout et relance une passe sur les serveurs deja vus (rafraichissement explicite).
// Parcourt le VOISINAGE reseau (machines visibles), puis demande leurs partages. C'est la
// source de l'Explorateur : les lettres montees ne disent que les serveurs qu'on utilise
// deja, pas ceux qui existent.
void shares_browse(void);

void shares_rescan(void);

// (thread UI) Integre les resultats prets. Renvoie 1 si la liste a change.
int  shares_consume(void);
// Liste courante, triee par serveur puis par nom.
const NetShare *shares_list(int *count);
// Nombre d'enumerations encore en vol (0 = tout est retombe).
int  shares_pending(void);

#endif // SHARES_H
