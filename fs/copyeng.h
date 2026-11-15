#ifndef COPYENG_H
#define COPYENG_H
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

// Moteur de copie et de deplacement : nos propres copies, fichier par fichier, au lieu de les
// confier a la boite de copie de Windows. Ce qu'on y gagne : une carte d'avancement a nous, la
// pause au milieu d'un gros fichier, les erreurs sautees (et reessayables), les conflits de noms
// tranches AVANT de copier, et la verification de ce qui a ete ecrit.
//
// La copie d'un fichier passe par CopyFile2 : c'est elle qui garde les dates, les attributs et
// les flux de donnees secondaires -- on ne reecrit pas ce que Windows fait deja bien. Ce module
// decide de l'ORDRE, des questions, de l'arret et du nettoyage.
//
// Deroulement : 1) examen du lot sans rien toucher (sources, noms d'arrivee, conflits) ; 2) les
// questions de conflit, toutes AVANT la copie -- ensuite elle tourne sans plus rien demander ;
// 3) releve des tailles ; 4) execution.
//
// Rendu a l'appelant (CE_FALLBACK, avant d'avoir rien touche) : un dossier copie dans lui-meme, et
// les liens (symboliques, jonctions) dont il faudrait decider s'il faut copier le lien ou sa
// cible. L'appelant les confie a Windows : le comportement reste juste, il n'est pas le notre.

// Avancement, ecrit par le moteur et lu par l'interface (autre fil).
typedef struct {
    volatile LONG64 done, total;              // octets ; total 0 pendant le releve. Avec la
                                              //   verification, chaque octet compte deux fois.
    volatile LONG   files_done, files_total;
    volatile LONG   cancel;                   // 1 = arreter (ecrit par l'interface)
    volatile LONG   pause;                    // 1 = suspendre (ecrit par l'interface)
    volatile LONG   scanning;                 // 1 pendant l'examen et le releve
    volatile LONG   verifying;                // 1 pendant la relecture d'un fichier copie
    // Instant de depart (GetTickCount64), RECULE de la duree de chaque pause : debit et temps
    // restant se calculent alors comme si les pauses n'avaient pas existe.
    volatile ULONGLONG t0;
    volatile ULONGLONG paused_at;             // debut de la pause en cours, 0 hors pause
    SRWLOCK         lock;                     // protege `cur`
    wchar_t         cur[260];                 // nom du fichier en cours
} CopyProgress;

void copyprogress_init(CopyProgress *p);

// Reponse a un conflit de nom.
typedef enum { CE_ACT_REPLACE = 1, CE_ACT_KEEP, CE_ACT_SKIP, CE_ACT_CANCEL } CeAct;

// Erreur propre au moteur : la copie relue ne correspond pas a l'original.
#define CE_ERR_MISMATCH 0xE0C0FFEEu

typedef struct {
    const wchar_t *const *src;     // n chemins (fichiers ou dossiers)
    const wchar_t *const *names;   // nom d'arrivee par element, ou NULL (nom d'origine)
    const wchar_t *const *dsts;    // OU chemin d'arrivee COMPLET par element (Reessayer) ; `dest`
                                   //   est alors ignore
    int                   n;
    const wchar_t        *dest;    // dossier d'arrivee
    int                   move;    // 1 = deplacer
    int                   verify;  // 1 = relire chaque fichier copie et le comparer a l'original
    int                   force_copy;   // tests : deplacer par copie + effacement meme sur le meme volume
    CopyProgress         *pr;      // facultatif

    void *ctx;
    // Un element est arrive : `src` -> `dst` (chemins sans prefixe). Element de premier niveau, ou,
    // dans une FUSION de dossiers, chaque element nouveau ou remplace -- le journal d'annulation
    // ne doit jamais designer un dossier qui existait avant nous.
    void  (*on_done)(void *ctx, const wchar_t *src, const wchar_t *dst);
    // Un element n'a pas pu etre fait (erreur Windows `err`, ou CE_ERR_MISMATCH) ; la copie continue.
    void  (*on_fail)(void *ctx, const wchar_t *src, const wchar_t *dst, DWORD err);
    // Conflit : `dst` existe deja. `left` = conflits restants apres celui-ci. NULL = pas de
    // question possible : le lot entier part en CE_FALLBACK (CEF_CONFLICT).
    CeAct (*ask)(void *ctx, const wchar_t *src, const wchar_t *dst, int src_dir, int dst_dir, int left);
    // Nom d'une copie sur ELLE-MEME (k = 1, 2...) : "x - Copie.txt". NULL = "x (k+1).txt".
    void  (*self_name)(void *ctx, const wchar_t *leaf, int k, wchar_t *out, int cap);
    // Envoie l'element existant remplace a la Corbeille. NULL = effacement definitif (tests).
    int   (*recycle)(void *ctx, const wchar_t *path);
} CopyReq;

typedef enum {
    CE_OK = 0,     // fait ; res.failed elements en echec (deja rapportes par on_fail)
    CE_CANCELED,   // arret demande (ou "Annuler" a une question)
    CE_FALLBACK,   // RIEN n'a ete fait : a confier en entier a Windows (cf. `why`)
    CE_DENIED,     // acces refuse des la premiere ecriture (dossier protege) : [at, n) a confier a
                   //   Windows, qui sait demander l'elevation
    CE_ERROR       // arret sur une erreur qui condamne la suite (disque plein, arrivee disparue)
} CeStatus;

typedef enum { CEF_NONE = 0, CEF_CONFLICT, CEF_INSIDE, CEF_LINK, CEF_PATH } CeWhy;

typedef struct {
    CeStatus st;
    CeWhy    why;          // CE_FALLBACK
    int      at;           // CE_DENIED : premier element non fait
    int      done;         // elements de premier niveau arrives
    int      failed;       // elements en echec (on_fail)
    int      skipped;      // elements ignores sur reponse a un conflit
    int      verified;     // fichiers relus et trouves identiques
    DWORD    err;          // CE_ERROR / CE_DENIED : code Windows
    wchar_t  path[1024];   // fichier en cause
} CopyResult;

CeStatus copyeng_run(const CopyReq *r, CopyResult *res);

#endif
