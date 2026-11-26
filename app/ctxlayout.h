#ifndef CTXLAYOUT_H
#define CTXLAYOUT_H

// DISPOSITION DU MENU D'UN ELEMENT (clic droit sur un fichier ou un dossier), choisie par
// l'utilisateur : quelles entrees vont dans la BARRE D'ICONES du haut, lesquelles dans le menu,
// lesquelles dans le sous-menu "Plus", dans quel ordre, avec quels separateurs, et lesquelles
// sont masquees.
//
// Le modele ne sait rien du dessin ni de Windows : il range des identifiants. Le menu (menu.c)
// construit les entrees qui ont un sens pour l'element vise, puis les place selon ce modele ;
// l'editeur (ctxedit.c) le modifie ; les reglages (settings.c) le lisent et l'ecrivent.
//
// Une entree MASQUEE n'est pas supprimee : la recherche du menu la retrouve toujours. Masquer
// desencombre, sans faire perdre une commande.
//
// Les entrees de Windows et des applications (7-Zip, "Ouvrir avec Code"...) forment UN bloc,
// deplacable comme une entree : elles changent d'un fichier a l'autre et arrivent en differe, on
// ne peut pas les ranger une a une. On peut en revanche en masquer certaines, reperees par leur
// libelle. Une seule en sort : "Ouvrir avec", rangee comme une entree a part (CE_OPENWITH), a
// cote d'"Ouvrir" par defaut -- Windows la fournit, mais c'est le prolongement d'"Ouvrir".

#include <stddef.h>

typedef enum {
    CE_OPEN = 0, CE_OPENWITH, CE_CUT, CE_COPY, CE_PASTE, CE_RENAME, CE_SAFERENAME, CE_DELETE, CE_DELETEPERM,
    CE_ORDERUP, CE_ORDERDOWN, CE_COLOR, CE_TAGS, CE_COPYPATH, CE_COMPARE, CE_ZIP, CE_TGZ,
    CE_EXTRACTHERE, CE_EXTRACTTO, CE_OPENTARGET, CE_SHELL, CE_PROPERTIES,
    CE_COUNT
} CtxEntry;
#define CE_SEP (-1)          // un separateur dans une zone

enum { CZ_STRIP = 0, CZ_MENU, CZ_MORE, CZ_COUNT };

#define CTXL_SLOTS      64   // entrees + separateurs par zone
#define CTXL_SHELL_MAX  48   // libelles d'entrees de Windows masques
#define CTXL_LABEL_MAX 128

typedef struct CtxLayout {
    signed char slot[CZ_COUNT][CTXL_SLOTS];   // CtxEntry ou CE_SEP
    int         n[CZ_COUNT];
    unsigned    hidden;                       // bit (1u << CtxEntry) : entree masquee
    char        shell_hidden[CTXL_SHELL_MAX][CTXL_LABEL_MAX];
    int         nshell;
} CtxLayout;

extern CtxLayout g_ctxl;   // la disposition en vigueur (lue au demarrage, ecrite par l'editeur)

// Cle STABLE de chaque entree pour le JSON ("cut", "copypath"...), et l'inverse (-1 si inconnue).
// Le separateur s'ecrit "-".
const char *ctxl_key(int e);
int         ctxl_from_key(const char *key);
// L'entree peut-elle aller dans la barre d'icones ? (pas les sous-menus, pas le bloc de Windows)
int         ctxl_strip_ok(int e);

void ctxl_default(CtxLayout *L);
// Remet d'aplomb une disposition lue (ou bricolee) : chaque entree une fois et une seule, les
// entrees manquantes (ajoutees par une version plus recente) a leur place par defaut, rien
// d'interdit dans la barre (separateurs, sous-menus), pas de libelle de Windows en double.
void ctxl_normalize(CtxLayout *L);
int  ctxl_equal(const CtxLayout *a, const CtxLayout *b);

// Ou est l'entree `e` ? 1 si trouvee (*zone, *idx poses).
int  ctxl_find(const CtxLayout *L, int e, int *zone, int *idx);
// Deplace l'element (zone, idx) pour qu'il occupe le rang `to_idx` de `to_zone` (rang compte
// AVANT le retrait). 0 si refuse (separateur ou entree interdite dans la barre, zone pleine).
int  ctxl_move(CtxLayout *L, int zone, int idx, int to_zone, int to_idx);
int  ctxl_insert_sep(CtxLayout *L, int zone, int idx);   // 0 si refuse
// Rang ou poser l'entree `e` qui ARRIVE dans `zone` (depuis une autre) : juste apres l'entree de
// la zone qui la precede dans l'ordre naturel du menu (celui de CtxEntry), sinon en tete.
int  ctxl_insert_pos(const CtxLayout *L, int e, int zone);
void ctxl_remove_at(CtxLayout *L, int zone, int idx);    // separateurs seulement
int  ctxl_hidden(const CtxLayout *L, int e);
void ctxl_set_hidden(CtxLayout *L, int e, int hide);

// Deux libelles de menu designent-ils la meme entree ? (casse ASCII et '&' ignores)
int  ctxl_label_eq(const char *a, const char *b);

// Entrees de Windows masquees, par libelle (insensible a la casse, '&' ignore).
int  ctxl_shell_hidden(const CtxLayout *L, const char *label);
void ctxl_shell_set_hidden(CtxLayout *L, const char *label, int hide);

// Ce que la zone AFFICHE pour un element donne : `present[e]` dit si l'entree a un sens ici
// (Extraire sur une archive...). Les entrees masquees ou absentes sautent, et leurs separateurs
// avec : jamais de separateur en tete, en queue, ni deux de suite. Ecrit au plus `cap` valeurs
// (CtxEntry ou CE_SEP) dans `out`, renvoie leur nombre.
int  ctxl_resolve(const CtxLayout *L, int zone, const unsigned char present[CE_COUNT],
                  signed char *out, int cap);

// Libelles des entrees de Windows VUS pendant la session (dans l'ordre d'arrivee, sans doublon) :
// l'editeur les propose a masquer. On ne peut pas les connaitre sans ouvrir un menu.
void        ctxl_seen_add(const char *label);
int         ctxl_seen_count(void);
const char *ctxl_seen_at(int i);

#endif // CTXLAYOUT_H
