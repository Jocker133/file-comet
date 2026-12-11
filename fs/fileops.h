#ifndef FILEOPS_H
#define FILEOPS_H

#define WIN32_LEAN_AND_MEAN
#include "strlist.h"
#include <windows.h>

// Construit, a partir de `count` chemins UTF-8, le tampon "double-null" UTF-16
// attendu par SHFileOperation et CF_HDROP : "chemin1\0chemin2\0\0".
// Ecrit dans out[out_cap] (en wchar_t). Retourne le nombre de wchar_t ecrits
// (terminateurs compris), ou 0 si ca ne tient pas / en cas d'erreur.
int fileops_make_pathlist(const char *const *paths, int count, wchar_t *out, int out_cap);

// === Operations LONGUES : soumises, jamais executees sur le thread UI =======================
// Copier, deplacer, supprimer et coller partent dans un worker dedie, EN SERIE. Les fonctions
// ci-dessous rendent la main tout de suite : elles ne disent pas si l'operation a reussi, elles
// disent qu'elle est acceptee. Le resultat revient par fileops_consume_done, a interroger a
// chaque frame (le worker poste WM_APP pour reveiller la boucle).
//
// `FopCtx` est un mot que l'appelant glisse dans le travail et retrouve tel quel dans le
// resultat : de quoi savoir quoi rafraichir et quoi afficher, sans que ce module ait la moindre
// notion de panneau ou de recherche.
typedef struct {
    int  pane;        // panneau a l'origine de la demande
    int  gen;         // generation de recherche au moment de la demande (0 hors recherche)
    char toast[192];  // message a afficher si l'operation reussit ("" = aucun)
    char dir[1024];   // dossier concerne
    // 1 = cette operation VIENT du journal d'annulation. Elle revient par le meme chemin que
    // les autres, et sans ce drapeau elle s'y enregistrerait a son tour : Ctrl+Z ferait alors
    // un aller-retour sans fin. Un simple drapeau global ne suffirait pas -- le resultat
    // arrive bien apres que l'annulation a rendu la main.
    int  no_journal;
} FopCtx;

typedef struct FopDone {
    int  kind;        // 1 suppression | 2 copie | 3 deplacement | 4 collage-copie | 5 restauration
                      // | 6 suppression DEFINITIVE (rien a annuler, rien a restaurer)
                      // | 7 purge d'elements de la corbeille | 8 corbeille videe
    int  ok;          // 0 = echec OU annulation par l'utilisateur
    int  no_journal;  // recopie du FopCtx : ne pas enregistrer au journal d'annulation
    int  pane, gen, count;
    // Elements que le shell n'a pas su DESIGNER (nom finissant par un espace ou un point). Ils
    // n'ont PAS ete traites : sans ce compte, l'operation se solderait par un succes muet qui
    // ne porte que sur une partie de ce qu'on lui a confie.
    int  skipped;
    char toast[192];
    char dir[1024];
    int *sel;         // indices de lignes de recherche a retirer -- A LIBERER par l'appelant
    int  sel_n;
    // Ce que le shell a REELLEMENT fait, tel qu'il l'a rapporte (nom d'arrivee compris quand il
    // a fallu resoudre une collision). Renseigne pour les DEPLACEMENTS et les COPIES. Sert a
    // reclasser les marques posees par l'utilisateur, qui sont rangees par chemin, et a nourrir
    // le journal d'annulation, qui a besoin des chemins reels et non de ceux demandes.
    // `moves` EST A LIBERER par l'appelant, comme `sel`.
    struct FopMove { char src[1024]; char dst[1024]; } *moves;
    int  moves_n;
    struct FopZip  *zip;    // kind 9 (archive) : le travail, rendu a l'appelant -- fileops_zip_free
    // Copies et deplacements faits par NOTRE moteur (fs/copyeng.c) : arret demande, ou erreur
    // (code Windows et fichier en cause). Le shell, lui, montrait ses propres boites.
    int  canceled;
    unsigned long err;
    char errpath[512];
    // Elements SAUTES en route (la copie a continue) : de quoi les montrer et les reessayer.
    // A LIBERER par l'appelant, comme `sel`.
    struct FopFail { char src[1024]; char dst[1024]; unsigned long err; } *fails;
    int  fails_n;
    int  verified;          // fichiers relus et trouves identiques (option de verification)
    struct FopDone *next;   // usage interne
} FopDone;

// Cree le worker. A appeler une fois au demarrage, avec la fenetre a reveiller.
void fileops_start(HWND wake);

// Envoie `count` fichiers (chemins UTF-8) vers la corbeille (recuperable). `sel` (facultatif)
// est recopie et rendu tel quel dans le resultat -- il sert a retirer les lignes correspondantes
// d'une vue de recherche, que rien ne rafraichit toute seule.
void fileops_delete(const char *const *paths, int count, HWND owner,
                    const FopCtx *ctx, const int *sel, int sel_n);

// Supprime DEFINITIVEMENT (aucun passage par la corbeille, aucune annulation possible). Deux
// usages : Maj+Suppr, et les noms que le shell ne sait pas designer -- pour eux la corbeille est
// hors d'atteinte, lui seul sachant y envoyer. L'APPELANT doit avoir fait confirmer.
// A l'arrivee, FopDone.count vaut ce qui est REELLEMENT parti, pas ce qui a ete demande.
void fileops_delete_permanent(const char *const *paths, int count, HWND owner,
                              const FopCtx *ctx, const int *sel, int sel_n);

// 1 si un resultat attendait (il est retire de la file). Liberer `out->sel` apres usage.
int fileops_consume_done(FopDone *out);

// 1 si une operation est en cours ou en attente.
int fileops_busy(void);

// === Archives zip ===========================================================================
// Ecrire dans une archive (fs/zipwrite.c) passe par le MEME worker que les copies : en serie,
// hors du fil d'interface, resultat par FopDone (kind 9, FopDone.zip). L'appelant remplit un
// FopZip alloue par fileops_zip_new ; la file en prend possession et le rend avec le resultat
// (a liberer par fileops_zip_free).
// Les listes de chemins d'un FopZip sont des StrList (core/strlist.h) : strlist_add copie (NULL
// garde tel quel), fileops_zip_free libere tout.

typedef struct FopZip {
    char    zip[1024];          // archive visee
    int     create;             // 1 = nouvelle archive
    int     restore;            // 1 = annulation : remettre `backup` a la place de `zip`
    StrList add_src, add_dest;  // ajouts : chemin disque (NULL = dossier vide) -> chemin interne
    StrList del;                // chemins internes retires
    StrList ren_from, ren_to;   // renommages internes
    StrList move_src;           // "couper-coller" : originaux a envoyer a la Corbeille apres reussite
    // D'ARCHIVE A ARCHIVE : elements de `xzip` (une autre archive, ou `zip` elle-meme) recopies
    // bruts sous les noms `x_to`. xmove = 1 (archive differente) : ils sont ensuite retires de
    // `xzip`, dont l'ancienne version est gardee dans `backup2`.
    char    xzip[1024];
    StrList x_from, x_to;
    int     xmove;
    char    rename_dir[1024];   // apres reussite : ouvrir l'edition du nom `rename_name` dans ce
    char    rename_name[768];   //   dossier (nouveau dossier, archive tout juste creee)
    // EXTRACTION (extract = 1) : des elements de `zip` vers le disque. Un DEPLACEMENT les retire
    // ensuite de l'archive : ils sont alors aussi dans `del`, et `backup` garde l'ancienne version.
    int     extract;
    StrList ex_src, ex_dest;    // chemin interne -> chemin disque d'arrivee (dossier commun)
    StrList ex_replace;         // "Remplacer" : elements deja presents, envoyes a la Corbeille
                                //   seulement une fois l'extraction reussie
    // Resultat
    char    backup[1024];       // ancienne version, gardee pour l'annulation ("" = aucune)
    int     err;                // ZW_* (fs/zipwrite.h)
    char    errpath[512];       // fichier en cause, s'il y en a un
    StrList ex_done;            // extraction : chemins REELLEMENT poses (journal d'annulation)
    int     ex_skipped;         // extraction : entrees ecartees pour leur nom dangereux
    int     ex_binned;          // extraction : `ex_replace` est bien parti a la Corbeille
    int     ex_kept;            // deplacement : extrait (ou copie dans l'autre archive), mais
                                //   l'archive source n'a pas pu etre modifiee (z->err dit
                                //   pourquoi) -- c'est alors une copie
    char    backup2[1024];      // d'archive a archive, deplacement : ancienne version de `xzip`
    char    drop_tmp[1024];     // dossier temporaire des sources (depot d'un navigateur) : efface
                                //   par le worker une fois le travail fait, reussi ou non
} FopZip;

FopZip *fileops_zip_new(void);
void    fileops_zip_free(FopZip *z);
void    fileops_zip(FopZip *z, HWND owner, const FopCtx *ctx);
// Sauvegardes d'annulation (%TEMP%\FileComet-ZipUndo) : au lancement, celles de plus de trois
// jours ; a la fermeture, celles de ce processus.
void    fileops_zip_cleanup(int at_exit);

// AVANCEMENT du travail d'archive en cours (un seul a la fois : le worker est en serie). Lu par
// l'interface a chaque frame ; `done` / `total` en octets (total 0 = encore inconnu).
typedef struct {
    int                extract;     // 1 = extraction, 0 = ecriture dans l'archive
    unsigned long long done, total;
    ULONGLONG          t0;          // GetTickCount64 au depart
    char               zip[1024];
} FopZipProgress;
int  fileops_zip_progress(FopZipProgress *out);   // 1 si un travail d'archive est en cours
// Demande l'abandon du travail en cours. Sans degat : une archive s'ecrit a cote puis remplace
// l'ancienne, une extraction passe par un dossier de passage -- abandonner jette ce qui etait en
// cours d'ecriture, et tout reste comme avant.
void fileops_zip_cancel(void);
// Fermeture : abandonne le travail en cours et l'attend (au plus `ms`), pour ne laisser derriere
// soi ni archive temporaire cachee ni dossier de passage.
void fileops_zip_shutdown(DWORD ms);
// Efface un dossier (ou un fichier) et tout son contenu, pour de bon. Reserve aux dossiers
// TEMPORAIRES de l'application.
void fileops_tree_drop(const char *utf8_path);


// Place `count` fichiers (chemins UTF-8) dans le presse-papier (format CF_HDROP),
// en mode copie (cut=0) ou deplacement (cut=1, comme Couper dans l'Explorateur).
int fileops_clipboard_set(const char *const *paths, int count, int cut, HWND owner);

// Colle le contenu du presse-papier (s'il contient des fichiers) dans `dest_dir` (UTF-8).
// Respecte le mode copie/deplacement pose par Copier/Couper. Le presse-papier est lu TOUT DE
// SUITE (le differer verrait ce que l'utilisateur aura copie entre-temps), l'operation part au
// worker. 1 = accepte, 0 = rien a coller.
int fileops_paste(const char *dest_dir, HWND owner, const FopCtx *ctx);
// Lit les fichiers du presse-papier SANS rien coller : `out` recoit les chemins UTF-8 (a liberer
// par strlist_free), *move = 1 pour un "couper". Renvoie le nombre.
// Des elements d'archive copies par nous (app/arcclip.c) se relisent aussi : leurs chemins
// voyagent dans un format prive, de la meme forme qu'un CF_HDROP.
int  fileops_clipboard_get(HWND owner, StrList *out, int *move);
#define FOP_CF_ARCHIVE_ITEMS L"FileComet Archive Items"

// Ramene depuis la CORBEILLE les elements dont le chemin d'ORIGINE est donne. Le shell est
// seul a savoir le faire : dans la corbeille, l'element porte un nom interne et son chemin
// d'avant suppression n'est plus qu'une propriete. Soumise au worker comme les autres.
// Quand un meme chemin y figure plusieurs fois, c'est la suppression la plus RECENTE qui est
// rendue.
void fileops_restore(const char *const *orig_paths, int count, HWND owner, const FopCtx *ctx);

// Efface POUR DE BON des elements de la corbeille, vises par leur chemin d'origine (verbe
// "delete" du shell : c'est lui qui pose la question, et il n'y a plus rien a journaliser).
// Resultat de kind 7.
void fileops_bin_purge(const char *const *orig_paths, int count, HWND owner, const FopCtx *ctx);
// Vide la corbeille de tous les volumes (question et progression du shell). Resultat de kind 8.
void fileops_bin_empty(HWND owner, const FopCtx *ctx);

// Deplace `count` elements vers `dest_dir` en IMPOSANT le nom d'arrivee de chacun (`names`,
// noms simples sans dossier). Sert a l'ANNULATION d'un deplacement : un element que le shell a
// renomme pour resoudre une collision doit retrouver son nom d'origine, et pas celui qu'il
// porte maintenant. Soumise au worker comme les autres, resultat par fileops_consume_done.
void fileops_move_named(const char *const *paths, const char *const *names, int count,
                        const char *dest_dir, HWND owner, const FopCtx *ctx);

// Copie (move=0) ou deplace (move=1) `count` fichiers/dossiers (chemins UTF-8) vers `dest_dir`.
// Soumise, pas executee ici. Faite par notre moteur (fs/copyeng.c, carte d'avancement), sauf ce
// qu'il rend a Windows (conflit de noms, liens, dossier protege) ou si l'option le demande.
void fileops_copy_move(const char *const *paths, int count, const char *dest_dir, int move,
                       HWND owner, const FopCtx *ctx);

// Cree dans `dest_dir` un raccourci (.lnk) vers chaque cible, nomme comme le fait l'Explorateur :
// "<nom> - Raccourci.lnk" (suffixe de la langue), puis " (2)", " (3)"... sans rien ecraser.
// Fil principal (COM). Renvoie le nombre de raccourcis crees.
int  fileops_make_shortcuts(const char *const *targets, int count, const char *dest_dir);
// Nom du k-ieme essai pour un raccourci vers `leaf` (k = 1 : sans numero). Pur (teste).
void fileops_shortcut_name(char *out, int cap, const char *leaf, int n);

// Renomme `old_path` en `new_path` (chemins UTF-8, meme dossier). 1 si succes.
// Passe par l'API FICHIER en chemin etendu, et non par le shell : celui-ci replie les espaces
// de tete et les points finaux, et refusait donc de renommer " test" en "test".
int fileops_rename(const char *old_path, const char *new_path, HWND owner);

// Cause du dernier renommage refuse : code ERROR_* de MoveFileEx, 0 si le dernier appel a
// reussi. A lire IMMEDIATEMENT apres un fileops_rename qui a renvoye 0.
DWORD fileops_rename_last_error(void);

// Renomme un ENSEMBLE de paires (src -> dst). Quand une destination est la source d'une autre
// paire (echange "a" <-> "b", decalage de numeros), un renommage direct heurterait un nom encore
// pris : on passe alors en DEUX temps -- chaque element sous un nom de passage unique, ce qui
// libere tous les anciens noms, puis chacun a sa place. ok[i] = 1 pour chaque paire faite.
// Renvoie le nombre de paires faites, ou -1 si le premier temps a echoue : tout est alors remis
// comme avant, et fileops_rename_last_error dit pourquoi.
int fileops_rename_set(const struct FopMove *pairs, int n, unsigned char *ok, HWND owner);

// Ouvre `path` (UTF-8) avec l'application par defaut (comme un double-clic dans
// l'Explorateur). 1 si succes.
// Sans association connue, bascule sur la boite "Ouvrir avec" de Windows plutot que d'echouer.
// L'application recoit aussi la VUE d'ou vient le fichier (dossier, tri `sort` = SortCol, sens
// `desc`), comme depuis l'Explorateur : une visionneuse en tire les fichiers voisins et passe au
// suivant avec les fleches, dans l'ordre de la vue (cf. viewsite.h).
int fileops_open_view(const char *path, int sort, int desc);
int fileops_open(const char *path);   // idem, vue triee par nom

// Cause du dernier echec de fileops_open : code SE_ERR_* / ERROR_* (meme sens que ShellExecute),
// -1 si le chemin n'a pas pu etre converti, 0 si le dernier appel a reussi. A lire
// IMMEDIATEMENT apres un fileops_open qui a renvoye 0.
int fileops_open_last_error(void);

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

// === Avancement des copies et deplacements de NOTRE moteur ==================================
typedef struct {
    int                move, count, paused, scanning, verifying;
    int                queued;          // copies et deplacements en attente derriere celle-ci
    unsigned           seq;             // numero du travail (distingue deux copies successives)
    unsigned long long done, total;     // octets (total 0 = releve en cours)
    unsigned           files_done, files_total;
    ULONGLONG          t0;              // depart, recule des pauses
    ULONGLONG          paused_at;       // debut de la pause en cours (0 = aucune)
    char               first[260];      // nom du premier element
    char               dest[260];       // nom du dossier d'arrivee
    char               cur[260];        // fichier en cours
} FopCopyProgress;
int  fileops_copy_progress(FopCopyProgress *out);   // 1 si une copie de notre moteur est en cours
void fileops_copy_cancel(void);
void fileops_copy_pause(int on);
// Fermeture : abandonne la copie en cours et l'attend (au plus `ms`) -- le fichier a moitie
// ecrit et l'element entame sont alors retires au lieu de rester sur le disque.
void fileops_copy_shutdown(DWORD ms);
// 1 = confier copies et deplacements a la boite de copie de Windows, comme avant le moteur.
void fileops_set_shell_copy(int on);
// 1 = relire chaque fichier copie, depuis le disque, et le comparer a l'original.
void fileops_set_copy_verify(int on);
int  fileops_copy_queued(void);

// Conflit de nom : le worker POSE la question et attend. L'interface la lit a chaque frame et y
// repond ; "all" = la meme reponse pour les conflits suivants du meme travail.
enum { FOP_ACT_REPLACE = 1, FOP_ACT_KEEP, FOP_ACT_SKIP, FOP_ACT_CANCEL };   // = CeAct (copyeng.h)
typedef struct {
    char     src[1024], dst[1024];
    int      src_dir, dst_dir;   // deux dossiers : "Remplacer" les fusionne
    int      left;               // conflits restants apres celui-ci
    int      move;
    unsigned seq;                // change a chaque question
} FopCopyQuestion;
int  fileops_copy_question(FopCopyQuestion *q);   // 1 si une question attend
void fileops_copy_answer(int act, int all);
// Reessayer les elements en echec d'un travail (FopDone.fails), chacun vers son chemin d'arrivee.
void fileops_copy_retry(const struct FopFail *f, int n, int move, HWND owner, const FopCtx *ctx);
// Texte de l'erreur Windows `err`, dans la langue du systeme, sans point final.
void fileops_err_text(unsigned long err, char *out, int cap);

#endif // FILEOPS_H
