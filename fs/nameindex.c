// fs/nameindex.c — index global des noms (voir nameindex.h).
//
// Concurrence : UN SEUL thread ecrit (le thread d'index), le thread UI lit pendant la
// construction. Trois regles rendent ca sur SANS verrou :
//   1. Le stockage est en BLOCS fixes (entrees + pool de noms) : on n'agrandit jamais par
//      realloc, donc aucun pointeur lu par l'UI ne bouge.
//   2. Une entree n'est visible qu'apres publication du compteur (InterlockedIncrement =
//      barriere memoire complete) ; les lecteurs bornent leur balayage a ce compteur.
//   3. DEUX GENERATIONS : au lancement, le CACHE disque est recharge dans la gen 0 (resultats
//      instantanes) pendant que le re-scan construit la gen 1 en silence ; a la fin, g_idx_active
//      bascule. La gen delaissee n'est pas liberee par l'ecrivain -- il ne sait pas ou en est
//      le lecteur -- mais MARQUEE, et c'est le thread UI qui la ramasse entre deux frames
//      (nameindex_collect). Cela suppose l'invariant du point 4.
//   4. Aucun pointeur rendu par nameindex_search ne survit a la frame qui l'a lu. Les appelants
//      recopient ce dont ils ont besoin. Sans cet invariant il faudrait garder les deux
//      generations a vie, soit le double de la plus grosse allocation de l'application.
// Le scan saute les points de reparse (liens symboliques/jonctions) pour eviter les cycles,
// mais indexe quand meme leur entree.

#include <windows.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <intrin.h>   // _BitScanForward : parcours du bitmap de survivants
#include "nameindex.h"
#include "arena.h"   // mem_fatal
#include "ntdll_dir.h" // NtQueryDirectoryFile (charge par main.c au demarrage)
#include "query.h"
#include "app.h"      // g_hwnd (reveil de la boucle UI : c'est elle qui ramasse)

#define EBLOCK_SHIFT 16                      // 65536 entrees par bloc
#define EBLOCK_SIZE  (1u << EBLOCK_SHIFT)
#define EBLOCK_MASK  (EBLOCK_SIZE - 1)
#define EBLOCK_MAX   4096                    // plafond ~268 M d'entrees (jamais atteint)
#define SBLOCK_SHIFT 20                      // blocs de 1 Mo pour les noms
#define SBLOCK_SIZE  (1u << SBLOCK_SHIFT)
#define SBLOCK_MASK  (SBLOCK_SIZE - 1)
#define SBLOCK_MAX   4096

// L'octet `flags` : la nature, puis la CATEGORIE deduite de l'extension, calculee UNE FOIS a
// l'indexation. Sans elle, filtrer sur "type:document" obligeait a suivre le pointeur vers le
// pool de noms pour chacune des millions d'entrees du disque, puis a chercher l'extension dans
// une liste de mots -- soit un defaut de cache et un balayage de chaine par entree, pour n'en
// garder que quelques pour cent. Cachee ici, la question se tranche par un ET binaire, sans
// jamais toucher au nom. L'octet existait deja et ne servait qu'a dire "dossier".
#define IDX_ISDIR   0x80u
#define IDX_CATMASK 0x3Fu       // QC_IMAGE..QC_CODE, decales de 2 (cf. query.h)
#define IDX_CATSHIFT 2
#define IDX_DEAD    0x80u       // bit de poids fort de `depth` : entree DISPARUE (cf. Synchronisation)

typedef struct {
    unsigned name;          // offset encode du nom : (bloc << 20) | position
    int parent;             // index de l'entree parente ; -1 = racine de lecteur
    unsigned char flags;    // IDX_ISDIR + categorie du nom, cf. plus bas
    unsigned char depth;    // profondeur (racine = 0), CACHEE ici : le score n'a plus a remonter
    unsigned short mask;    // lettres presentes dans le nom (cf. idx_mask) -- LOGE DANS LE
                            // REMPLISSAGE : l'entree faisait deja 12 octets pour 10 utiles.
} IdxEntry;

typedef struct {
    IdxEntry     *eblk[EBLOCK_MAX];
    char         *sblk[SBLOCK_MAX];
    int           scur;                      // bloc de noms courant (-1 = aucun)
    unsigned      spos;                      // position d'ecriture dans le bloc courant
    volatile LONG count;                     // entrees PUBLIEES (seules lisibles par l'UI)
    // Table d'internement des noms. ECRIVAIN UNIQUEMENT : aucun lecteur ne la touche, et
    // elle est liberee des que la generation est close (cf. idx_ntab_free).
    unsigned     *ntab;                      // offsets de noms deja au pool ; ~0u = creneau vide
    unsigned      ntab_mask;                 // taille - 1 (puissance de deux)
    unsigned      ntab_used;
    // DATE DE CHANGEMENT (NTFS ChangeTime) de chaque DOSSIER, relevee au moment ou on l'a lu :
    // c'est elle qui permet au prochain re-scan de ne relire que les dossiers qui ont bouge
    // (cf. idx_scan_dir). ECRIVAIN UNIQUEMENT, comme ntab ; blocs alloues a la demande, et rendus
    // des que le cache est ecrit (rien d'autre ne s'en sert). Valeurs : 0 = inconnue (le dossier
    // sera relu), IDX_CT_NODESCEND = point de reparse (lien, jonction) : on n'y descend jamais.
    LONGLONG     *cblk[EBLOCK_MAX];
} IdxGen;

#define IDX_CT_NODESCEND ((LONGLONG)-1)

static IdxGen        g_gens[2];
static volatile LONG g_idx_active = 0;           // generation servie aux lecteurs
// Generation qui n'est PLUS servie et attend d'etre rendue (-1 = aucune). Elle n'est pas liberee
// sur place : le thread d'index ne sait pas si le thread UI est en plein balayage. C'est l'UI
// elle-meme qui la ramasse, entre deux frames, la ou aucune lecture n'est en cours.
static volatile LONG g_idx_retire = -1;
static volatile LONG g_busy = 0;
static LONG          g_started = 0;

static const IdxEntry *idx_get(const IdxGen *g, int i) { return &g->eblk[i >> EBLOCK_SHIFT][i & EBLOCK_MASK]; }
static const char     *idx_name(const IdxGen *g, unsigned o) { return g->sblk[o >> SBLOCK_SHIFT] + (o & SBLOCK_MASK); }

// --- Masque des lettres d'un nom -------------------------------------------------------------
// Un bit par lettre presente. Il tient dans le REMPLISSAGE que la structure d'entree avait deja
// (10 octets utiles alignes sur 12) : l'entree reste a 12 octets, le masque ne coute rien.
//
// L'alphabet est replie sur 16 cases, donc `a` et `q` partagent un bit, `b` et `r`, etc. Cela
// n'ajoute que des faux positifs -- des noms qu'on inspectera pour rien -- jamais de faux
// negatif. Un masque de 26 bits demanderait 4 octets de plus par entree, soit +9 Mo par
// generation ; le repli est gratuit.
//
// Les caracteres qui ne sont pas des lettres ASCII (chiffres, points, accents) n'allument rien,
// des deux cotes. Ils ne filtrent donc pas, mais ils ne peuvent pas non plus faire rejeter a
// tort : le test ne porte que sur les lettres, et il reste vrai quoi qu'il y ait entre elles.
static unsigned short idx_mask(const char *s) {
    unsigned short m = 0;
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c + 32);
        if (c >= 'a' && c <= 'z') m |= (unsigned short)(1u << ((c - 'a') & 15));
    }
    return m;
}

// --- Retrecissement incremental : bitmap de survivants ---------------------------------------
// Un nom qui contient "test" contient forcement "tes" : les survivants d'une requete plus longue
// sont toujours un sous-ensemble de ceux de la precedente. D'ou l'invariant vise -- pendant une
// frappe continue, chaque entree de l'index n'est examinee QU'UNE FOIS. La premiere lettre
// balaie tout, chaque lettre suivante ne regarde que les survivants de la precedente, quel
// qu'en soit le nombre.
//
// C'est ce "quel qu'en soit le nombre" qui impose un BITMAP -- un bit par entree -- plutot
// qu'une liste d'identifiants. Une liste coute 4 octets par survivant : sa taille depend de la
// requete, il faut donc la plafonner, donc rebalayer tout l'index des que la requete est large.
// C'est precisement ce qu'on cherche a eviter, et le plafond ne pourrait qu'etre arbitraire :
// le regler sur une machine ne le regle sur aucune autre. Le bitmap coute total/8 octets QUOI
// QU'IL ARRIVE -- 291 ko pour 2,33 M d'entrees, que la requete en retienne trois ou 1,26
// million -- et il suit la machine tout seul : 25 ko sur un disque de 200 000 fichiers.
//
// Ce qui force malgre tout un balayage complet :
//   - la requete ne PROLONGE pas la precedente (retour arriere, collage, edition au milieu) ;
//   - la generation a bascule : les identifiants ne designent plus les memes entrees.
// L'index qui GROSSIT, lui, ne force rien : les entrees deja examinees gardent leur bit, seules
// les nouvelles sont balayees. L'invariant tient donc aussi pendant le scan de fond.
//
// Contrepartie, assumee : quand les survivants sont rares, retrouver 1 183 entrees demande de
// parcourir 72 778 mots de 32 bits au lieu de lire 1 183 identifiants. Cela represente ~291 ko
// de lecture sequentielle -- quelques dizaines de microsecondes, et les mots vides se sautent
// d'un coup. Negligeable devant les millisecondes d'une recherche.
static unsigned *g_bm      = NULL;            // 1 bit par entree ; 1 = encore en lice
static size_t    g_bm_cap  = 0;               // capacite, en mots de 32 bits
static int       g_bm_upto = 0;               // nombre d'entrees couvertes par le bitmap
static int       g_bm_gen  = -1;
static int       g_bm_ok   = 0;
static char      g_bmq[128] = "";             // partie TAPEE (minuscules) a laquelle il repond
static char      g_bmtags[96] = "";           // et mots-cles qui l'accompagnaient

// Capacite pour `n` entrees. HEAP_ZERO_MEMORY ne met a zero que l'EXTENSION lors d'un
// reagrandissement : les bits deja calcules sont conserves, ce qui est exactement voulu.
static int bm_reserve(int n) {
    size_t need = ((size_t)n + 31) / 32;
    if (need <= g_bm_cap) return 1;
    size_t ncap = g_bm_cap ? g_bm_cap : 4096;
    while (ncap < need) ncap *= 2;
    unsigned *nb = g_bm
        ? (unsigned *)HeapReAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, g_bm, ncap * sizeof(unsigned))
        : (unsigned *)HeapAlloc  (GetProcessHeap(), HEAP_ZERO_MEMORY,       ncap * sizeof(unsigned));
    if (!nb) return 0;
    g_bm = nb; g_bm_cap = ncap;
    return 1;
}

// --- Internement des noms (CONSTRUCTION uniquement) ------------------------------------------
// Deux tiers des noms d'un disque sont des doublons : sur cette machine, `index.js` revient
// 22 308 fois, `package.json` 19 972, `LICENSE` 13 522 -- 2,33 M d'entrees pour seulement 781 k
// noms distincts. Une entree ne stockant qu'un OFFSET dans le pool, deux entrees peuvent
// partager le meme nom sans rien changer au chemin de LECTURE : le pool reste append-only,
// aucun octet ne bouge, et un lecteur sans verrou ne voit aucune difference.
//
// La table ne sert qu'a ECRIRE et disparait des que la generation est close. Elle coute ~8 Mo
// le temps du scan pour en economiser ~30 par generation.
//
// Pourquoi ca compte au-dela de l'empreinte : une recherche est LINEAIRE, elle touche donc tout
// le pool. Mesure, apres eviction complete de l'ensemble de travail, une seule recherche faisait
// revenir 87 Mo et 22 000 defauts de page. Retrecir le pool retrecit ce prix-la, a chaque
// recherche -- pas seulement le nombre affiche par le gestionnaire des taches.
//
// Case SIGNIFICATIVE : `README.md` et `Readme.md` restent deux noms. On compare les octets, pas
// les lettres -- l'index doit restituer le nom tel qu'il est sur le disque.
#define NTAB_MIN 16u                          // 65536 creneaux au depart (256 Ko)

static unsigned idx_hash(const char *s) {
    unsigned h = 2166136261u;                 // FNV-1a
    for (; *s; s++) { h ^= (unsigned char)*s; h *= 16777619u; }
    return h;
}

// Creneaux VIDES = ~0u, qui est deja la valeur d'echec d'un offset : aucun offset legitime ne
// peut la prendre. (Un simple zero ne conviendrait pas : l'offset 0 est valide, c'est le tout
// premier nom du pool.)
static unsigned *idx_ntab_alloc(unsigned cap) {
    unsigned *t = (unsigned *)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)cap * sizeof(unsigned));
    if (t) memset(t, 0xFF, (size_t)cap * sizeof(unsigned));
    return t;
}

// Double la table et redistribue. Continuer avec l'ancienne quand l'agrandissement est refuse
// ne tenait pas : la table se remplit, et la sonde lineaire d'une table PLEINE ne trouve jamais
// de case vide -- le fil d'index tournait sans fin. Memoire refusee : arret par le rapport.
static void idx_ntab_grow(IdxGen *g) {
    unsigned ncap = (g->ntab_mask + 1) * 2;
    unsigned *nt = idx_ntab_alloc(ncap);
    if (!nt) mem_fatal((size_t)ncap * sizeof(unsigned));
    unsigned nmask = ncap - 1;
    for (unsigned i = 0; i <= g->ntab_mask; i++) {
        unsigned v = g->ntab[i];
        if (v == ~0u) continue;
        unsigned h = idx_hash(idx_name(g, v)) & nmask;
        while (nt[h] != ~0u) h = (h + 1) & nmask;
        nt[h] = v;
    }
    HeapFree(GetProcessHeap(), 0, g->ntab);
    g->ntab = nt; g->ntab_mask = nmask;
}

// Generation close : la table d'internement n'a plus d'utilite (le pool, lui, reste).
static void idx_ntab_free(IdxGen *g) {
    if (g->ntab) HeapFree(GetProcessHeap(), 0, g->ntab);
    g->ntab = NULL; g->ntab_mask = 0; g->ntab_used = 0;
}

// --- Dates de changement des dossiers (cf. IdxGen.cblk) ---
static LONGLONG idx_ctime(const IdxGen *g, int i) {
    const LONGLONG *b = g->cblk[i >> EBLOCK_SHIFT];
    return b ? b[i & EBLOCK_MASK] : 0;
}
static void idx_set_ctime(IdxGen *g, int i, LONGLONG v) {
    LONGLONG **b = &g->cblk[i >> EBLOCK_SHIFT];
    if (!*b) {
        if (!v) return;                      // 0 = inconnue : c'est deja ce que vaut l'absence
        *b = (LONGLONG *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, (SIZE_T)EBLOCK_SIZE * sizeof(LONGLONG));
        if (!*b) return;                     // faute de memoire : la date reste inconnue (relue)
    }
    (*b)[i & EBLOCK_MASK] = v;
}
static void idx_ctime_free(IdxGen *g) {
    for (int i = 0; i < EBLOCK_MAX; i++)
        if (g->cblk[i]) { HeapFree(GetProcessHeap(), 0, g->cblk[i]); g->cblk[i] = NULL; }
}

// Generation RETIREE : on rend tout, entrees et pool de noms. Le compteur tombe EN PREMIER --
// c'est lui que tout lecteur consulte avant d'indexer quoi que ce soit, si bien qu'un appel
// tardif sur cette generation ne trouve plus rien a lire au lieu de lire du vide.
static void idx_gen_free(IdxGen *g) {
    InterlockedExchange(&g->count, 0);
    for (int i = 0; i < EBLOCK_MAX; i++)
        if (g->eblk[i]) { HeapFree(GetProcessHeap(), 0, g->eblk[i]); g->eblk[i] = NULL; }
    for (int i = 0; i < SBLOCK_MAX; i++)
        if (g->sblk[i]) { HeapFree(GetProcessHeap(), 0, g->sblk[i]); g->sblk[i] = NULL; }
    idx_ctime_free(g);
    g->scur = -1; g->spos = SBLOCK_SIZE;
}

// Ajoute un nom (UTF-8) au pool de `g`, ou REND l'offset d'un nom identique deja present ;
// ~0u si plein.
static unsigned idx_addname(IdxGen *g, const char *s) {
    unsigned len = (unsigned)strlen(s) + 1;
    if (len > SBLOCK_SIZE) return ~0u;

    // Deja au pool ? On rend son offset et on n'ecrit rien.
    unsigned slot = 0;
    if (!g->ntab) {                          // premiere utilisation de cette generation
        g->ntab = idx_ntab_alloc(1u << NTAB_MIN);
        g->ntab_mask = g->ntab ? (1u << NTAB_MIN) - 1 : 0;
        g->ntab_used = 0;
    }
    if (g->ntab) {
        slot = idx_hash(s) & g->ntab_mask;
        while (g->ntab[slot] != ~0u) {
            if (strcmp(idx_name(g, g->ntab[slot]), s) == 0) return g->ntab[slot];
            slot = (slot + 1) & g->ntab_mask;
        }
    }
    if (g->scur < 0 || g->spos + len > SBLOCK_SIZE) {
        if (g->scur + 1 >= SBLOCK_MAX) return ~0u;
        if (!g->sblk[g->scur + 1]) {         // (reutilise le bloc s'il existe deja)
            char *b = (char *)HeapAlloc(GetProcessHeap(), 0, SBLOCK_SIZE);
            if (!b) return ~0u;
            g->sblk[g->scur + 1] = b;
        }
        g->scur++; g->spos = 0;
    }
    memcpy(g->sblk[g->scur] + g->spos, s, len);
    unsigned off = ((unsigned)g->scur << SBLOCK_SHIFT) | g->spos;
    g->spos += len;
    if (g->ntab && off != ~0u) {
        // `slot` a ete positionne par la sonde ci-dessus, sur le premier creneau libre de la
        // sequence -- rien n'a pu s'y glisser entre-temps, un seul thread ecrit.
        g->ntab[slot] = off;
        if (++g->ntab_used * 10u >= (g->ntab_mask + 1u) * 7u) idx_ntab_grow(g);
    }
    return off;
}

// Ajoute une entree ; renvoie son index ou -1. La publication (Interlocked) vient en DERNIER.
static int idx_add(IdxGen *g, const char *name_utf8, int parent, int isdir) {
    int i = (int)g->count;                   // seul le thread d'index ecrit : lecture simple OK
    if ((i >> EBLOCK_SHIFT) >= EBLOCK_MAX) return -1;
    if (!g->eblk[i >> EBLOCK_SHIFT]) {
        IdxEntry *b = (IdxEntry *)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)EBLOCK_SIZE * sizeof(IdxEntry));
        if (!b) return -1;
        g->eblk[i >> EBLOCK_SHIFT] = b;
    }
    unsigned off = idx_addname(g, name_utf8);
    if (off == ~0u) return -1;
    IdxEntry *e = &g->eblk[i >> EBLOCK_SHIFT][i & EBLOCK_MASK];
    e->name = off; e->parent = parent;
    e->flags = (unsigned char)(isdir ? IDX_ISDIR
                                     : ((query_name_cats(name_utf8) >> IDX_CATSHIFT) & IDX_CATMASK));
    e->mask = idx_mask(name_utf8);
    e->depth = (parent >= 0) ? (unsigned char)(idx_get(g, parent)->depth + (idx_get(g, parent)->depth < 255)) : 0;
    InterlockedIncrement(&g->count);         // l'entree devient visible ICI
    return i;
}

// ---------- Cache disque (%LOCALAPPDATA%\FileComet-NameIndex.bin) ----------
// Format v2 : "FCNI" u32=2 u32=count puis, par entree : i32 parent, u8 isdir, [i64 date de
// changement, DOSSIERS seulement], nom + NUL. La v1 (sans dates) se relit encore : ses dossiers ont
// une date inconnue, donc le premier re-scan les relit tous -- c'est le parcours complet d'avant,
// une seule fois.

// Chemin du cache impose (banc de controle de build\lab seulement : il ne doit jamais toucher au
// vrai cache de l'utilisateur). NULL = l'emplacement normal.
static const wchar_t *g_cache_override = NULL;

static int idx_cache_path(wchar_t *out, int cap) {
    if (g_cache_override) { _snwprintf_s(out, (size_t)cap, _TRUNCATE, L"%s", g_cache_override); return 1; }
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", out, (DWORD)cap);
    if (!n || (int)n >= cap - 32) return 0;
    static const wchar_t suffix[] = L"\\FileComet-NameIndex.bin";
    memcpy(out + n, suffix, sizeof(suffix));
    return 1;
}

static void idx_save(const IdxGen *g) {
    wchar_t wp[MAX_PATH + 40];
    if (!idx_cache_path(wp, MAX_PATH + 40)) return;
    FILE *f = _wfopen(wp, L"wb");
    if (!f) return;
    setvbuf(f, NULL, _IOFBF, 1u << 20);
    unsigned magic = 0x494E4346u, ver = 2;   // "FCNI"
    int count = (int)g->count;
    fwrite(&magic, 4, 1, f); fwrite(&ver, 4, 1, f); fwrite(&count, 4, 1, f);
    for (int i = 0; i < count; i++) {
        const IdxEntry *e = idx_get(g, i);
        const char *nm = idx_name(g, e->name);
        fwrite(&e->parent, 4, 1, f);
        unsigned char d = (unsigned char)((e->flags & IDX_ISDIR) ? 1 : 0);
        fwrite(&d, 1, 1, f);       // la categorie se recalcule au chargement, elle ne se stocke pas
        if (d) { LONGLONG ct = idx_ctime(g, i); fwrite(&ct, 8, 1, f); }
        fwrite(nm, strlen(nm) + 1, 1, f);
    }
    fclose(f);
}

// Recharge le cache dans `g` (publication au fil de l'eau). Renvoie le nb d'entrees, 0 si absent/corrompu.
static int idx_load(IdxGen *g) {
    wchar_t wp[MAX_PATH + 40];
    if (!idx_cache_path(wp, MAX_PATH + 40)) return 0;
    FILE *f = _wfopen(wp, L"rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    if (sz < 12 || sz > 1500L * 1024 * 1024) { fclose(f); return 0; }
    char *buf = (char *)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)sz);
    if (!buf) { fclose(f); return 0; }
    long rd = (long)fread(buf, 1, (size_t)sz, f);
    fclose(f);
    int n = 0;
    unsigned ver = (rd == sz && *(unsigned *)buf == 0x494E4346u) ? *(unsigned *)(buf + 4) : 0;
    if (ver == 1 || ver == 2) {
        int count = *(int *)(buf + 8);
        long pos = 12;
        for (int i = 0; i < count; i++) {
            if (pos + 6 > sz) break;
            int parent = *(int *)(buf + pos);
            unsigned char isdir = (unsigned char)buf[pos + 4];
            long npos = pos + 5;
            LONGLONG ct = 0;
            if (ver == 2 && isdir) {                      // date de changement du dossier
                if (npos + 8 > sz) break;
                memcpy(&ct, buf + npos, 8);
                npos += 8;
            }
            const char *nm = buf + npos;
            long maxn = sz - npos;
            long nl = 0; while (nl < maxn && nm[nl]) nl++;
            if (nl >= maxn) break;                        // nom non termine : tronque/corrompu
            if (parent >= i || parent < -1) break;        // invariant parent<enfant viole
            int id = idx_add(g, nm, parent, isdir);
            if (id < 0) break;
            if (ct) idx_set_ctime(g, id, ct);
            pos = npos + nl + 1;
            n++;
        }
    }
    HeapFree(GetProcessHeap(), 0, buf);
    return n;
}

// ---------- Scan ----------
// Chaque dossier est ouvert RELATIVEMENT a la poignee de son parent (NtOpenFile, RootDirectory)
// puis lu par NtQueryDirectoryFile, 64 Ko d'entrees par appel. L'ancienne version passait le
// chemin COMPLET a FindFirstFileExW : le noyau re-analysait tout le chemin, niveau par niveau,
// pour chaque dossier. Mesure sur 370 859 dossiers : 16,3 s -> 14,7 s de CPU noyau.
// Second effet, plus gros sur la machine de mesure : un pilote de filtrage qui virtualise un
// dossier selon son CHEMIN (bac a sable d'antivirus) y presentait une vue fusionnee --
// 452 670 entrees fantomes, 18 % de l'index, doublons des fichiers systeme dans les resultats.
// Ouvert par la poignee de son parent, le dossier montre ce qu'il contient reellement (21).
typedef struct {
    ULONG                 Length;
    HANDLE                RootDirectory;
    UNICODE_STRING_LOCAL *ObjectName;
    ULONG                 Attributes;
    PVOID                 SecurityDescriptor;
    PVOID                 SecurityQualityOfService;
} IdxObjAttr;
typedef NTSTATUS (NTAPI *IdxNtOpenFile_t)(HANDLE *, ACCESS_MASK, IdxObjAttr *, IO_STATUS_BLOCK_LOCAL *,
                                          ULONG, ULONG);
typedef NTSTATUS (NTAPI *IdxNtClose_t)(HANDLE);
static IdxNtOpenFile_t pIdxNtOpenFile = NULL;
static IdxNtClose_t    pIdxNtClose    = NULL;

#define IDX_SCAN_DEPTH           96
#define IDX_DIRBUF               (64 * 1024)
#define IDX_OBJ_CASE_INSENSITIVE 0x40
#define IDX_FILE_DIRECTORY_FILE  0x1
#define IDX_FILE_SYNC_IO         0x20      // FILE_SYNCHRONOUS_IO_NONALERT
#define IDX_FILE_BACKUP_INTENT   0x4000    // FILE_OPEN_FOR_BACKUP_INTENT

// --- Rythme du re-scan ---
// Au lancement, le cache sert deja les resultats : le re-scan ne fait que rattraper ce qui a
// change pendant que l'application etait fermee. Rien ne presse -- et a pleine vitesse il
// occupait un coeur entier une vingtaine de secondes, puis la moitie d'un : un pic visible
// (ventilateur, batterie, gestionnaire des taches) pour un travail que personne n'attend. Il
// est donc plafonne a un QUART de coeur : temps CPU consomme x 4 <= temps ecoule, sinon on dort
// la difference. On compte le CPU du THREAD, pas l'horloge : un disque lent qui fait attendre ne
// coute rien et ne fait pas dormir. Le premier lancement (sans cache) n'est PAS plafonne : la,
// c'est l'index lui-meme qu'on attend.
#define IDX_PACE_DIV   4      // un quart de coeur
#define IDX_PACE_EVERY 32     // dossiers entre deux mesures (GetThreadTimes est un appel systeme)

typedef struct {
    void     *buf[IDX_SCAN_DEPTH + 1];   // un tampon par NIVEAU : on descend au milieu de la
                                         // lecture du parent, son tampon doit rester intact
    int       pace;                      // 1 = plafonne (cf. ci-dessus)
    unsigned  dirs;                      // dossiers lus, pour espacer les mesures
    ULONGLONG t0;                        // fenetre de mesure (~1 s) : debut...
    double    c0;                        // ...et CPU du thread a ce moment (ms)
    int       trust;                     // 1 = les dates de ce volume sont fiables (NTFS, ReFS)
    int       full;                      // 1 = index plein : on s'arrete
    unsigned  listed, reused;            // dossiers RELUS / REPRIS de l'ancien index
} IdxScan;

static double idx_thread_cpu_ms(void) {
    FILETIME c, e, k, u;
    if (!GetThreadTimes(GetCurrentThread(), &c, &e, &k, &u)) return 0;
    ULARGE_INTEGER kk, uu;
    kk.LowPart = k.dwLowDateTime; kk.HighPart = k.dwHighDateTime;
    uu.LowPart = u.dwLowDateTime; uu.HighPart = u.dwHighDateTime;
    return (double)(kk.QuadPart + uu.QuadPart) / 10000.0;   // unites de 100 ns -> ms
}

// Un sommeil trop long (resolution de l'horloge) laisse de l'avance au lieu d'une dette : la
// mesure suivante ne dort pas tant qu'elle n'est pas rattrapee. Le plafond tient en moyenne.
static void idx_pace(IdxScan *s) {
    if (!s->pace || (++s->dirs % IDX_PACE_EVERY) != 0) return;
    double used = idx_thread_cpu_ms() - s->c0;
    double wall = (double)(GetTickCount64() - s->t0);
    if (used * IDX_PACE_DIV > wall) Sleep((DWORD)(used * IDX_PACE_DIV - wall));
    if (wall >= 1000) { s->t0 = GetTickCount64(); s->c0 = idx_thread_cpu_ms(); }
}

// --- Re-scan INCREMENTAL ---------------------------------------------------------------------
// Relire tout le disque a chaque lancement pour y trouver le peu qui a change coutait ~30 s de CPU
// (1,8 M d'entrees). Or la DATE DE CHANGEMENT d'un dossier bouge des qu'on y cree, supprime,
// renomme ou deplace un element -- verifie, cas par cas, sur NTFS. Chaque dossier garde donc la
// sienne (cache v2) ; au re-scan, un dossier dont la date n'a pas bouge reprend ses entrees de
// l'ANCIEN index sans etre liste. On descend quand meme dans ses sous-dossiers : un changement
// plus bas ne remonte pas jusqu'a lui. Le cout passe de "lister chaque entree" a "lire la date de
// chaque dossier", plus la lecture des seuls dossiers qui ont bouge.
// Mesure sur un disque systeme (2,1 M d'entrees, 412 000 dossiers, 3 a 8 relus) : 22 s -> 14 s de
// CPU. Ouvrir chaque dossier reste le gros du cout ; ne plus les toucher demanderait le journal USN.
//
// On compare la date de CHANGEMENT, pas celle de modification : un outil qui ajoute un fichier
// puis remet l'ancienne date de modification du dossier (copie, sauvegarde) est trahi par elle
// seule -- verifie lui aussi.

// L'ancien index, avec la liste des enfants de chaque entree (dans leur ordre d'origine).
typedef struct {
    const IdxGen *g;      // NULL = pas d'ancien index (premier lancement) : tout est lu
    int *first, *next;    // premier enfant / frere suivant de chaque entree (-1 = aucun)
    int  root_first;      // premiere racine (lecteur)
} IdxOld;

static void idx_old_build(IdxOld *o, const IdxGen *g) {
    memset(o, 0, sizeof(*o));
    o->root_first = -1;
    int n = g ? (int)g->count : 0;
    if (n <= 0) return;
    o->first = (int *)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)n * sizeof(int));
    o->next  = (int *)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)n * sizeof(int));
    if (!o->first || !o->next) {             // sans memoire : pas d'ancien index, tout est relu
        if (o->first) HeapFree(GetProcessHeap(), 0, o->first);
        if (o->next)  HeapFree(GetProcessHeap(), 0, o->next);
        o->first = o->next = NULL;
        return;
    }
    for (int i = 0; i < n; i++) o->first[i] = -1;
    for (int i = n - 1; i >= 0; i--) {       // a reculons : chaque liste garde l'ordre d'origine
        const IdxEntry *e = idx_get(g, i);
        o->next[i] = -1;
        if (e->depth & IDX_DEAD) continue;   // disparue : rien a reprendre
        if (e->parent < 0) { o->next[i] = o->root_first; o->root_first = i; }
        else               { o->next[i] = o->first[e->parent]; o->first[e->parent] = i; }
    }
    o->g = g;
}

static void idx_old_free(IdxOld *o) {
    if (o->first) HeapFree(GetProcessHeap(), 0, o->first);
    if (o->next)  HeapFree(GetProcessHeap(), 0, o->next);
    memset(o, 0, sizeof(*o));
}

// Sous-DOSSIERS d'un dossier de l'ancien index, retrouves par nom (casse ignoree) quand ce
// dossier doit etre relu : chaque sous-dossier qui existait deja pourra etre repris plus bas.
typedef struct { int *slot; unsigned mask; } IdxKidMap;

static unsigned idx_ihash(const char *s) {
    unsigned h = 2166136261u;
    for (; *s; s++) { unsigned char c = (unsigned char)*s; if (c >= 'A' && c <= 'Z') c += 32; h = (h ^ c) * 16777619u; }
    return h;
}

static void idx_kidmap_build(IdxKidMap *m, const IdxOld *o, int oid) {
    m->slot = NULL; m->mask = 0;
    if (!o->g || oid < 0) return;
    unsigned n = 0;
    for (int k = o->first[oid]; k >= 0; k = o->next[k])
        if (idx_get(o->g, k)->flags & IDX_ISDIR) n++;
    if (!n) return;
    unsigned cap = 8; while (cap < n * 2) cap <<= 1;
    m->slot = (int *)HeapAlloc(GetProcessHeap(), 0, cap * sizeof(int));
    if (!m->slot) return;                    // sans memoire : ses sous-dossiers seront relus
    m->mask = cap - 1;
    for (unsigned i = 0; i < cap; i++) m->slot[i] = -1;
    for (int k = o->first[oid]; k >= 0; k = o->next[k]) {
        if (!(idx_get(o->g, k)->flags & IDX_ISDIR)) continue;
        unsigned h = idx_ihash(idx_name(o->g, idx_get(o->g, k)->name)) & m->mask;
        while (m->slot[h] >= 0) h = (h + 1) & m->mask;
        m->slot[h] = k;
    }
}

static int idx_kidmap_find(const IdxKidMap *m, const IdxOld *o, const char *name) {
    if (!m->slot) return -1;
    for (unsigned h = idx_ihash(name) & m->mask; m->slot[h] >= 0; h = (h + 1) & m->mask)
        if (_stricmp(idx_name(o->g, idx_get(o->g, m->slot[h])->name), name) == 0) return m->slot[h];
    return -1;
}

static void idx_kidmap_free(IdxKidMap *m) { if (m->slot) HeapFree(GetProcessHeap(), 0, m->slot); m->slot = NULL; }

typedef struct { LARGE_INTEGER Creation, LastAccess, LastWrite, Change; ULONG Attributes; } IdxBasicInfo;
typedef NTSTATUS (NTAPI *IdxNtQueryInformationFile_t)(HANDLE, IO_STATUS_BLOCK_LOCAL *, PVOID, ULONG, ULONG);
static IdxNtQueryInformationFile_t pIdxNtQueryInformationFile = NULL;
#define IDX_FILE_BASIC_INFORMATION 4
// Cran de l'horloge systeme, en 100 ns (15,625 ms d'ordinaire) : lu aupres de Windows, pas suppose.
static LONGLONG g_idx_tick = 0;

#define IDX_FILE_OPEN_REPARSE_POINT 0x00200000

// Une date de changement `c` est-elle une PREUVE que rien n'a bouge depuis ? Deux operations dans
// le MEME cran d'horloge recoivent la meme date : un changement survenu juste apres notre lecture,
// dans le cran de la date relevee, ne la ferait pas bouger. Une date a moins d'un cran de
// maintenant n'est donc pas une preuve -- comme une date a venir (horloge recalee). 0 sinon.
static LONGLONG idx_ctime_proof(LONGLONG c) {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    LONGLONG now = ((LONGLONG)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    return (c <= 0 || c >= now - g_idx_tick) ? 0 : c;
}

// Date de changement du dossier ouvert `dir` (0 = pas une preuve, cf. ci-dessus) ; *attrs = ses
// attributs (0 si illisibles).
static LONGLONG idx_dir_ctime(HANDLE dir, ULONG *attrs) {
    IdxBasicInfo bi;
    IO_STATUS_BLOCK_LOCAL io;
    *attrs = 0;
    if (!pIdxNtQueryInformationFile ||
        !NT_SUCCESS(pIdxNtQueryInformationFile(dir, &io, &bi, sizeof(bi), IDX_FILE_BASIC_INFORMATION)))
        return 0;
    *attrs = bi.Attributes;
    return idx_ctime_proof(bi.Change.QuadPart);
}

// Ouvre le sous-dossier `name` (UTF-16, `bytes` octets) RELATIVEMENT a la poignee de son parent.
// Avec le droit de lire ses attributs (sa date) ; a defaut, comme avant -- sa date restera inconnue.
// Sans SUIVRE un lien : un dossier vide converti sur place en jonction ne change pas la date de son
// parent ; repris de l'ancien index, il serait ouvert ici -- et c'est la CIBLE qu'on aurait listee.
static HANDLE idx_open_child(HANDLE dir, const WCHAR *name, USHORT bytes) {
    UNICODE_STRING_LOCAL us = { bytes, bytes, (PWSTR)name };
    IdxObjAttr oa = { sizeof(oa), dir, &us, IDX_OBJ_CASE_INSENSITIVE, NULL, NULL };
    HANDLE ch;
    IO_STATUS_BLOCK_LOCAL io;
    ULONG share = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    ULONG opts  = IDX_FILE_DIRECTORY_FILE | IDX_FILE_SYNC_IO | IDX_FILE_BACKUP_INTENT | IDX_FILE_OPEN_REPARSE_POINT;
    if (NT_SUCCESS(pIdxNtOpenFile(&ch, FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES | SYNCHRONIZE, &oa, &io, share, opts)))
        return ch;
    if (NT_SUCCESS(pIdxNtOpenFile(&ch, FILE_LIST_DIRECTORY | SYNCHRONIZE, &oa, &io, share, opts)))
        return ch;
    return NULL;
}

static void idx_scan_dir(IdxGen *g, IdxScan *s, const IdxOld *o, HANDLE dir, int id, int oid, int depth);

// Sous-dossier `wn` (`bytes` octets) du dossier ouvert `dir`, deja ajoute sous `cid` ; `k` = lui
// dans l'ancien index (-1 si inconnu) : on l'ouvre et on le traite.
// Lire sa date SANS l'ouvrir (requete par nom relative au parent) a ete essaye et mesure : a peine
// moins cher (-10 %). C'est la recherche du nom par le noyau -- et les pilotes de filtrage -- qui
// coute, pas la poignee.
static void idx_scan_child(IdxGen *g, IdxScan *s, const IdxOld *o, HANDLE dir, const WCHAR *wn,
                           USHORT bytes, int cid, int k, int depth) {
    if (depth > IDX_SCAN_DEPTH || s->full) return;
    HANDLE ch = idx_open_child(dir, wn, bytes);
    if (ch) { idx_scan_dir(g, s, o, ch, cid, k, depth); pIdxNtClose(ch); }
}

// Reprend sous `id` les entrees de `oid` (ancien index), sans lister le dossier. `dir` = sa poignee
// ouverte, pour descendre dans ses sous-dossiers.
static void idx_reuse_kids(IdxGen *g, IdxScan *s, const IdxOld *o, HANDLE dir, int id, int oid, int depth) {
    s->reused++;
    for (int k = o->first[oid]; k >= 0; k = o->next[k]) {
        const IdxEntry *e = idx_get(o->g, k);
        const char *nm = idx_name(o->g, e->name);
        int isdir = (e->flags & IDX_ISDIR) ? 1 : 0;
        int cid = idx_add(g, nm, id, isdir);
        if (cid < 0) { s->full = 1; return; }
        if (!isdir) continue;
        if (idx_ctime(o->g, k) == IDX_CT_NODESCEND) { idx_set_ctime(g, cid, IDX_CT_NODESCEND); continue; }
        WCHAR wn[300];
        int wl = MultiByteToWideChar(CP_UTF8, 0, nm, -1, wn, 300);
        if (wl <= 1) continue;
        idx_scan_child(g, s, o, dir, wn, (USHORT)((wl - 1) * sizeof(WCHAR)), cid, k, depth + 1);
        if (s->full) return;
    }
}

// Traite le dossier ouvert `dir`, deja ajoute a `g` sous l'identifiant `id` : le REPREND de
// l'ancien index s'il n'a pas change (`oid` = son identifiant la-bas, -1 si inconnu), le LIT sinon,
// puis descend dans ses sous-dossiers.
static void idx_scan_dir(IdxGen *g, IdxScan *s, const IdxOld *o, HANDLE dir, int id, int oid, int depth) {
    if (depth > IDX_SCAN_DEPTH || s->full) return;
    idx_pace(s);
    // La date est relevee AVANT la lecture : un changement pendant la lecture la fera bouger, et le
    // dossier sera relu la prochaine fois.
    ULONG at;
    LONGLONG ct = idx_dir_ctime(dir, &at);
    if (!s->trust) ct = 0;
    if (depth > 0 && (at & FILE_ATTRIBUTE_REPARSE_POINT)) {
        // Devenu un lien sur place (ouvert sans le suivre) : indexe, jamais traverse.
        idx_set_ctime(g, id, IDX_CT_NODESCEND);
        return;
    }
    idx_set_ctime(g, id, ct);

    if (o->g && oid >= 0 && ct && idx_ctime(o->g, oid) == ct) {
        // INCHANGE : ses entrees sont celles de l'ancien index, sans le lister.
        idx_reuse_kids(g, s, o, dir, id, oid, depth);
        return;
    }

    // CHANGE (ou inconnu) : on le lit, comme le parcours complet.
    s->listed++;
    if (!s->buf[depth]) s->buf[depth] = HeapAlloc(GetProcessHeap(), 0, IDX_DIRBUF);
    const char *buf = (const char *)s->buf[depth];
    if (!buf) return;
    IdxKidMap km;
    idx_kidmap_build(&km, o, oid);
    IO_STATUS_BLOCK_LOCAL io;
    for (BOOLEAN first = TRUE; !s->full; first = FALSE) {
        NTSTATUS st = pNtQueryDirectoryFile(dir, NULL, NULL, NULL, &io, (PVOID)buf, IDX_DIRBUF,
                                            FileDirectoryInformation, FALSE, NULL, first);
        if (!NT_SUCCESS(st) || st == STATUS_NO_MORE_FILES) break;
        for (const char *p = buf;;) {
            const FILE_DIRECTORY_INFORMATION_LOCAL *e = (const FILE_DIRECTORY_INFORMATION_LOCAL *)p;
            int wl = (int)(e->FileNameLength / sizeof(WCHAR));
            int dots = e->FileName[0] == L'.' && (wl == 1 || (wl == 2 && e->FileName[1] == L'.'));
            char name[520];
            int n = dots ? 0 : WideCharToMultiByte(CP_UTF8, 0, e->FileName, wl, name, sizeof(name) - 1,
                                                   NULL, NULL);
            if (n > 0) {
                name[n] = 0;
                int isdir = (e->FileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? 1 : 0;
                int cid = idx_add(g, name, id, isdir);
                if (cid < 0) { s->full = 1; break; }      // index plein : on s'arrete
                if (isdir) {
                    if (e->FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {
                        // Lien ou jonction : on indexe l'entree sans y descendre (cycles). Note pour
                        // le prochain re-scan, qui le reprendrait sinon comme un dossier ordinaire.
                        idx_set_ctime(g, cid, IDX_CT_NODESCEND);
                    } else {
                        idx_scan_child(g, s, o, dir, e->FileName, (USHORT)e->FileNameLength, cid,
                                       idx_kidmap_find(&km, o, name), depth + 1);
                    }
                }
            }
            if (!e->NextEntryOffset) break;
            p += e->NextEntryOffset;
        }
    }
    idx_kidmap_free(&km);
}

// Ajoute la racine `name` (lecteur "C:", ou dossier quelconque pour le banc de controle) et la
// parcourt. `trust` : les dates de ce volume sont-elles fiables (NTFS, ReFS) ?
static void idx_scan_root(IdxGen *g, IdxScan *s, const IdxOld *o, const wchar_t *path, const char *name, int trust) {
    int rid = idx_add(g, name, -1, 1);
    if (rid < 0) { s->full = 1; return; }
    int orid = -1;
    if (o->g)
        for (int k = o->root_first; k >= 0; k = o->next[k])
            if (_stricmp(idx_name(o->g, idx_get(o->g, k)->name), name) == 0) { orid = k; break; }
    DWORD share = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    HANDLE h = CreateFileW(path, FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES, share, NULL, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (h == INVALID_HANDLE_VALUE)
        h = CreateFileW(path, FILE_LIST_DIRECTORY, share, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    s->trust = trust;
    idx_scan_dir(g, s, o, h, rid, orid, 0);
    CloseHandle(h);
}

static void idx_scan_init(IdxScan *s, int pace) {
    memset(s, 0, sizeof(*s));
    s->pace = pace;
    s->t0 = GetTickCount64();
    s->c0 = idx_thread_cpu_ms();
    if (!g_idx_tick) {
        DWORD adj = 0, inc = 0; BOOL dis = FALSE;
        g_idx_tick = (GetSystemTimeAdjustment(&adj, &inc, &dis) && inc) ? (LONGLONG)inc : 156250;
    }
}

static void idx_scan_done(IdxScan *s) {
    for (int i = 0; i <= IDX_SCAN_DEPTH; i++)
        if (s->buf[i]) { HeapFree(GetProcessHeap(), 0, s->buf[i]); s->buf[i] = NULL; }
}

static void idx_scan_drives(IdxGen *g, int pace, const IdxOld *o, unsigned *listed, unsigned *reused) {
    *listed = *reused = 0;
    if (!pNtQueryDirectoryFile || !pIdxNtOpenFile || !pIdxNtClose) return;
    IdxScan s;
    idx_scan_init(&s, pace);
    DWORD drives = GetLogicalDrives();
    for (int d = 0; d < 26 && !s.full; d++) {
        if (!(drives & (1u << d))) continue;
        wchar_t root[4] = { (wchar_t)(L'A' + d), L':', L'\\', 0 };
        if (GetDriveTypeW(root) != DRIVE_FIXED) continue;
        // Dates fiables seulement sur NTFS / ReFS : FAT et exFAT n'ont pas de date de changement
        // (et un cran de 2 s) -- leurs dossiers sont toujours relus, comme avant.
        wchar_t fs[32] = L"";
        GetVolumeInformationW(root, NULL, 0, NULL, NULL, NULL, fs, 32);
        int trust = (_wcsicmp(fs, L"NTFS") == 0 || _wcsicmp(fs, L"ReFS") == 0);
        char rootu[3] = { (char)('A' + d), ':', 0 };      // nom SANS '\' (chemin = "C:" + "\" + ...)
        wchar_t rp[8] = { L'\\', L'\\', L'?', L'\\', (wchar_t)(L'A' + d), L':', L'\\', 0 };
        idx_scan_root(g, &s, o, rp, rootu, trust);
    }
    *listed = s.listed; *reused = s.reused;
    idx_scan_done(&s);
}

// ============================== Synchronisation (surveillance) ==============================
// L'index etait un INSTANTANE : un fichier cree apres le scan restait introuvable jusqu'au
// prochain lancement (verifie -- creer un fichier puis le chercher ne donnait rien). L'UI
// surveille deja les dossiers de ses onglets ; on branche l'index dessus.
//
// Toute ecriture reste faite par le THREAD D'INDEX, qui ne meurt plus a la fin du scan mais
// attend des demandes. C'est ce qui preserve la regle fondatrice -- un seul ecrivain, des
// lecteurs sans verrou -- sans y ajouter le moindre verrou.
//
// Une entree ne peut pas etre RETIREE : le stockage est append-only, c'est precisement ce qui
// permet aux lecteurs de balayer sans se synchroniser. Une disparition se marque donc par un
// bit, que les lecteurs sautent.
// (IDX_DEAD, plus haut : le bit de poids fort de `depth` ; le scan ne depasse jamais 96.)
#define SYNC_MAX 64          // demandes en attente ; au-dela on jette (le dossier restera
                              // simplement perime jusqu'au changement suivant)
#define SYNC_KIDS 8192        // enfants pris en compte pour la detection des disparitions

static char             g_syncq[SYNC_MAX][1024];
static int              g_sync_n = 0, g_sync_rd = 0;
static CRITICAL_SECTION g_sync_cs;
static HANDLE           g_sync_ev = NULL;

// Petit cache chemin -> identifiant : les evenements se repetent sur les memes dossiers, et une
// resolution coute un balayage de l'index par segment de chemin.
#define RESOLVE_CACHE 16
static char g_rc_path[RESOLVE_CACHE][1024];
static int  g_rc_id[RESOLVE_CACHE];
static int  g_rc_n = 0;

// Enfant direct de `parent` portant ce nom (casse ignoree), ou -1. Les enfants ont toujours un
// identifiant SUPERIEUR a leur parent : le balayage peut demarrer juste apres.
static int idx_child(const IdxGen *g, int parent, const char *name) {
    int total = (int)g->count;
    for (int i = (parent < 0 ? 0 : parent + 1); i < total; i++) {
        const IdxEntry *e = idx_get(g, i);
        if (e->parent != parent) continue;
        if (_stricmp(idx_name(g, e->name), name) == 0) return i;
    }
    return -1;
}

// Chemin absolu ("C:\a\b") -> identifiant, ou -1. Segment par segment depuis la racine.
static int idx_resolve(const IdxGen *g, const char *path) {
    for (int i = 0; i < g_rc_n; i++)
        if (_stricmp(g_rc_path[i], path) == 0) return g_rc_id[i];

    char seg[1024];
    int id = -1, pos = 0;
    for (const char *p = path;; p++) {
        if (*p && *p != '\\') { if (pos < 1022) seg[pos++] = *p; continue; }
        seg[pos] = 0;
        if (pos > 0) {                        // "C:\" produit un segment vide en fin : on l'ignore
            id = idx_child(g, id, seg);
            if (id < 0) return -1;
        }
        pos = 0;
        if (!*p) break;
    }
    if (id >= 0) {                            // memorise, en anneau
        int k = g_rc_n < RESOLVE_CACHE ? g_rc_n++ : (id & (RESOLVE_CACHE - 1));
        snprintf(g_rc_path[k], sizeof(g_rc_path[k]), "%s", path);
        g_rc_id[k] = id;
    }
    return id;
}

// Un dossier vient de disparaitre : tout son sous-arbre disparait avec lui. Un seul passage
// AVANT en arriere suffit -- un enfant a toujours un identifiant superieur a son parent, donc
// en avancant, un parent est toujours deja marque quand on atteint ses enfants.
static void idx_kill_subtree(IdxGen *g, int root) {
    int total = (int)g->count;
    for (int i = root + 1; i < total; i++) {
        IdxEntry *e = &g->eblk[i >> EBLOCK_SHIFT][i & EBLOCK_MASK];
        if (e->parent < 0) continue;
        const IdxEntry *p = idx_get(g, e->parent);
        if (p->depth & IDX_DEAD) e->depth |= (unsigned char)IDX_DEAD;
    }
}

// Reconcilie UN dossier avec le disque : ce qui est apparu est ajoute, ce qui a disparu est
// marque mort. Tourne sur le thread d'index.
static void idx_sync_dir(IdxGen *g, const char *dir) {
    int did = idx_resolve(g, dir);
    if (did < 0) return;                      // dossier inconnu de l'index (cree depuis le scan)

    // Enfants connus de l'index, morts compris : un fichier recree doit RESSUSCITER son entree
    // plutot que d'en ajouter une seconde, sinon un cycle creer/supprimer fait enfler l'index.
    static int  kid[SYNC_KIDS];
    static char seen[SYNC_KIDS];
    int nk = 0, total = (int)g->count;
    for (int i = did + 1; i < total && nk < SYNC_KIDS; i++)
        if (idx_get(g, i)->parent == did) { kid[nk] = i; seen[nk] = 0; nk++; }

    wchar_t wpat[1100];
    {   wchar_t wdir[1024];
        if (MultiByteToWideChar(CP_UTF8, 0, dir, -1, wdir, 1024) <= 0) return;
        _snwprintf_s(wpat, 1100, _TRUNCATE, L"\\\\?\\%s\\*", wdir);
    }
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW(wpat, FindExInfoBasic, &fd, FindExSearchNameMatch,
                                NULL, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) return;    // dossier devenu illisible : on ne conclut rien
    do {
        if (fd.cFileName[0] == L'.' && (fd.cFileName[1] == 0 ||
            (fd.cFileName[1] == L'.' && fd.cFileName[2] == 0))) continue;
        char name[520];
        if (WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, name, sizeof(name), NULL, NULL) <= 0)
            continue;
        int isdir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? 1 : 0;
        int found = -1;
        for (int k = 0; k < nk; k++)
            if (_stricmp(idx_name(g, idx_get(g, kid[k])->name), name) == 0) { found = k; break; }
        if (found >= 0) {                     // deja connu : vivant, et on le note vu
            seen[found] = 1;
            IdxEntry *e = &g->eblk[kid[found] >> EBLOCK_SHIFT][kid[found] & EBLOCK_MASK];
            e->depth = (unsigned char)(e->depth & ~IDX_DEAD);
        } else {
            idx_add(g, name, did, isdir);     // apparu depuis le scan
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);

    for (int k = 0; k < nk; k++) {            // connus de l'index mais absents du disque
        if (seen[k]) continue;
        IdxEntry *e = &g->eblk[kid[k] >> EBLOCK_SHIFT][kid[k] & EBLOCK_MASK];
        if (e->depth & IDX_DEAD) continue;
        e->depth |= (unsigned char)IDX_DEAD;
        if (e->flags & IDX_ISDIR) idx_kill_subtree(g, kid[k]);
    }
}

void nameindex_notify_dir(const char *dir) {
    if (!g_sync_ev || !dir || !dir[0]) return;
    EnterCriticalSection(&g_sync_cs);
    if (g_sync_n < SYNC_MAX) {
        int w = (g_sync_rd + g_sync_n) % SYNC_MAX;
        snprintf(g_syncq[w], sizeof(g_syncq[w]), "%s", dir);
        g_sync_n++;
    }
    LeaveCriticalSection(&g_sync_cs);
    SetEvent(g_sync_ev);
}

static int sync_pop(char *out, int cap) {
    int got = 0;
    EnterCriticalSection(&g_sync_cs);
    if (g_sync_n > 0) {
        snprintf(out, (size_t)cap, "%s", g_syncq[g_sync_rd]);
        g_sync_rd = (g_sync_rd + 1) % SYNC_MAX;
        g_sync_n--;
        got = 1;
    }
    LeaveCriticalSection(&g_sync_cs);
    return got;
}

static DWORD WINAPI idx_thread(void *arg) {
    (void)arg;
    // Priorite FOND (CPU + E/S) : le scan ne doit affamer ni l'UI ni le disque pour l'app.
    SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);
    // 1) Cache disque -> gen 0 : resultats INSTANTANES des le lancement (publication au fil
    //    de l'eau, g_idx_active vaut deja 0).
    int cached = idx_load(&g_gens[0]);
    // Gen 0 close des lors que le re-scan ira dans la gen 1 : sa table ne sert plus a rien.
    if (cached) idx_ntab_free(&g_gens[0]);
    // 2) Re-scan COMPLET : dans la gen 1 en silence si le cache a fourni la gen 0, sinon
    //    directement dans la gen 0 (les resultats poussent en direct, premier lancement).
    IdxGen *fresh = cached ? &g_gens[1] : &g_gens[0];
    {   HMODULE nt = GetModuleHandleA("ntdll.dll");
        if (nt) {
            pIdxNtOpenFile = (IdxNtOpenFile_t)GetProcAddress(nt, "NtOpenFile");
            pIdxNtClose    = (IdxNtClose_t)GetProcAddress(nt, "NtClose");
            pIdxNtQueryInformationFile = (IdxNtQueryInformationFile_t)GetProcAddress(nt, "NtQueryInformationFile");
        }
    }
    ULONGLONG t0 = GetTickCount64();
    double    c0 = idx_thread_cpu_ms();
    // Le cache sert d'ANCIEN index : ses dossiers inchanges seront repris sans etre lus.
    IdxOld old;
    idx_old_build(&old, cached ? &g_gens[0] : NULL);
    unsigned listed = 0, reused = 0;
    idx_scan_drives(fresh, cached, &old, &listed, &reused);   // plafonne seulement si le cache sert deja
    idx_old_free(&old);
    if (cached) idx_ctime_free(&g_gens[0]);  // ses dates ne servaient qu'a la comparaison
    LOG("index: re-scan %d entrees en %.1f s, CPU %.1f s -- %u dossiers relus, %u repris du cache%s",
        (int)fresh->count, (double)(GetTickCount64() - t0) / 1000.0, (idx_thread_cpu_ms() - c0) / 1000.0,
        listed, reused, cached ? " (plafonne, le cache servait)" : "");
    idx_ntab_free(fresh);                    // generation complete : plus rien a interner
    if (cached && fresh->count > 0) {
        InterlockedExchange(&g_idx_active, 1);   // bascule vers l'index FRAIS
        InterlockedExchange(&g_idx_retire, 0);   // la gen 0 ne sert plus : elle attend le ramassage
    } else if (cached) {
        // Le re-scan n'a rien donne : on reste sur le cache, et c'est la gen FRAICHE qui est
        // morte-nee. Ses blocs partiels ne seront jamais lus (g_idx_active vaut toujours 0).
        InterlockedExchange(&g_idx_retire, 1);
    }
    // Reveil de la boucle UI : le ramassage a lieu dans sa frame, et sans message elle dort
    // indefiniment. Sans ce reveil, une application laissee tranquille apres son demarrage
    // garderait la generation morte jusqu'a ce qu'on la touche.
    if (g_hwnd) PostMessageA(g_hwnd, WM_APP, 0, 0);
    if (fresh->count > 0) idx_save(fresh);   // nouveau cache pour le prochain lancement
    idx_ctime_free(fresh);                   // les dates sont dans le cache : plus rien ne les lit
    InterlockedExchange(&g_busy, 0);

    // 3) Le thread NE MEURT PAS : il devient le service de synchronisation. C'est ce qui
    //    garde la regle d'un ecrivain unique -- l'UI ne fait que deposer un chemin.
    IdxGen *live = &g_gens[g_idx_active];
    for (;;) {
        WaitForSingleObject(g_sync_ev, INFINITE);
        char dir[1024];
        while (sync_pop(dir, sizeof(dir))) idx_sync_dir(live, dir);
    }
}

void nameindex_start(void) {
    if (InterlockedCompareExchange(&g_started, 1, 0) != 0) return;
    for (int i = 0; i < 2; i++) { g_gens[i].scur = -1; g_gens[i].spos = SBLOCK_SIZE; }
    InitializeCriticalSection(&g_sync_cs);
    g_sync_ev = CreateEventW(NULL, FALSE, FALSE, NULL);   // auto-reset
    InterlockedExchange(&g_busy, 1);
    // Pile de 4 Mo : la recursion peut descendre a ~96 niveaux (tampons de lecture sur le tas).
    HANDLE h = CreateThread(NULL, 4u * 1024 * 1024, idx_thread, NULL, 0, NULL);
    if (h) CloseHandle(h);
    else   InterlockedExchange(&g_busy, 0);
}

int nameindex_count(void) { return (int)g_gens[g_idx_active].count; }
int nameindex_busy(void)  { return (int)g_busy; }

void nameindex_collect(void) {
    LONG r = InterlockedExchange(&g_idx_retire, -1);   // une seule fois, meme appele a chaque frame
    if (r < 0) return;
    idx_gen_free(&g_gens[r & 1]);
}

// Sous-chaine ASCII casse-ignoree, `needle` DEJA en minuscules (pre-calcule une fois par
// recherche) ; renvoie 1 + la position du match (pour "prefixe d'abord").
static int idx_ci_find(const char *hay, const char *needle, int *lo) {
    char n0 = needle[0];
    for (const char *h = hay; *h; h++) {
        char c0 = (*h >= 'A' && *h <= 'Z') ? (char)(*h + 32) : *h;
        if (c0 != n0) continue;               // voie rapide : 1er caractere
        const char *a = h + 1, *b = needle + 1;
        while (*a && *b) {
            char ca = (*a >= 'A' && *a <= 'Z') ? (char)(*a + 32) : *a;
            if (ca != *b) break;
            a++; b++;
        }
        if (!*b) { *lo = (int)(h - hay); return 1; }
    }
    return 0;
}

// Score de PERTINENCE (plus petit = meilleur) : un match en PREFIXE bat tout,
// puis un chemin PEU PROFOND bat un chemin profond, puis un nom COURT bat un nom long.
static int idx_score(const IdxEntry *e, const char *nm, int lo) {
    int pen = (lo == 0) ? 0 : 256 + (lo > 15 ? 15 : lo) * 8;   // penalite de position du match
    return pen + (int)(e->depth & ~IDX_DEAD) * 8 + (int)strlen(nm);
}

typedef struct { int id; int score; } IdxCand;

static void idx_heap_down(IdxCand *h, int n, int i) {   // tas MAX sur score (pire a la racine)
    for (;;) {
        int l = 2 * i + 1, r = l + 1, m = i;
        if (l < n && h[l].score > h[m].score) m = l;
        if (r < n && h[r].score > h[m].score) m = r;
        if (m == i) break;
        IdxCand t = h[i]; h[i] = h[m]; h[m] = t;
        i = m;
    }
}

// Examine l'entree `i` et, si son nom contient la requete, la classe dans le top-K.
// Renvoie 1 si elle correspond. Utilisee par les trois parcours (retreci, extension, complet).
static int idx_try(const IdxGen *g, int i, const Query *q, unsigned short qm,
                   IdxCand *hp, int K, int *hn) {
    const IdxEntry *e = idx_get(g, i);
    if (e->depth & IDX_DEAD) return 0;     // disparue du disque depuis le scan
    // Rejet SANS toucher au nom : une lettre de la requete manque a ce nom, il ne peut donc pas
    // la contenir. C'est ce test qui evite le saut de pointeur vers le pool.
    if ((e->mask & qm) != qm) return 0;
    // Nature et categorie : tranchees elles aussi sans toucher au nom (cf. IDX_ISDIR). C'est ce
    // test qui rend "type:document" instantane -- il ecarte la grande majorite des entrees avant
    // le saut vers le pool de noms, la ou il fallait auparavant lire chaque nom du disque et y
    // chercher une extension pour n'en retenir que quelques pour cent.
    if (q->kinds) {
        unsigned bits = (e->flags & IDX_ISDIR)
                      ? QK_DIR
                      : (QK_FILE | (((unsigned)e->flags & IDX_CATMASK) << IDX_CATSHIFT));
        if (!(bits & q->kinds)) return 0;
    }
    const char *nm = idx_name(g, e->name);
    // Le PREMIER terme donne la position du match, qui sert au classement (un nom qui COMMENCE
    // par la requete passe devant). Les suivants ne font que confirmer.
    int lo = 0;
    if (q->inc_n > 0 && !idx_ci_find(nm, q->inc_raw[0], &lo)) return 0;
    for (int t = 1; t < q->inc_n; t++) { int d; if (!idx_ci_find(nm, q->inc_raw[t], &d)) return 0; }
    for (int t = 0; t < q->exc_n; t++) { int d; if ( idx_ci_find(nm, q->exc_raw[t], &d)) return 0; }
    // La forme complete ne sert plus qu'a "ext:" : la nature vient d'etre tranchee sur les bits.
    if (q->ext_n && !query_shape_ok(q, nm, (e->flags & IDX_ISDIR) ? 1 : 0)) return 0;
    int sc = idx_score(e, nm, lo);
    if (*hn < K) {
        hp[*hn].id = i; hp[*hn].score = sc; (*hn)++;
        if (*hn == K)                          // tas complet : on l'ordonne une fois
            for (int j = K / 2 - 1; j >= 0; j--) idx_heap_down(hp, K, j);
    } else if (sc < hp[0].score) {             // meilleur que le PIRE retenu : remplace
        hp[0].id = i; hp[0].score = sc;
        idx_heap_down(hp, K, 0);
    }
    return 1;
}

static int idx_cand_cmp(const void *a, const void *b) {
    const IdxCand *x = (const IdxCand *)a, *y = (const IdxCand *)b;
    if (x->score != y->score) return x->score - y->score;
    return x->id - y->id;                     // egalite : l'entree la plus HAUTE du scan d'abord
}

int nameindex_search(const char *needle, const char *tags, NameHit *out, int cap) {
    if (!needle) needle = "";
    if (!tags)   tags   = "";
    if (cap <= 0 || (!needle[0] && !tags[0])) return 0;
    static IdxCand hp[512];                   // top-K candidats (thread UI uniquement)
    char low[128];                            // needle en minuscules, UNE fois
    {   int i = 0;
        for (; needle[i] && i < 127; i++)
            low[i] = (needle[i] >= 'A' && needle[i] <= 'Z') ? (char)(needle[i] + 32) : needle[i];
        low[i] = 0; }
    int K = cap < 512 ? cap : 512;
    int gen = (int)g_idx_active;                  // SNAPSHOT : hits et chemins sur la meme generation
    const IdxGen *g = &g_gens[gen];
    int total = (int)g->count;                // borne publiee (barriere via Interlocked cote ecrivain)
    // La requete complete est la reunion des deux ; le SOUVENIR, lui, les distingue.
    char full[224];
    if (needle[0] && tags[0]) snprintf(full, sizeof(full), "%s %s", needle, tags);
    else                      snprintf(full, sizeof(full), "%s", needle[0] ? needle : tags);
    Query q; query_parse(&q, full);
    // Les etiquettes ne se verifient pas ici (l'index ne connait pas les chemins a l'avance) :
    // une requete qui n'aurait qu'elles ne filtrerait rien, et rendrait des noms au hasard.
    if (query_empty(&q) || !query_has_name_criteria(&q)) return 0;
    // Le masque de lettres est un pre-filtre : le nom doit porter toutes les lettres EXIGEES.
    // Seuls les termes inclus y contribuent -- un mot-cle ("type:image") ne dit rien des lettres
    // du nom, et l'y verser rejetterait tout ce qui ne contient pas "t", "y", "p"...
    unsigned short qm = 0;
    for (int t = 0; t < q.inc_n; t++) qm |= idx_mask(q.inc_raw[t]);

    // La frappe PROLONGE-t-elle la precedente ? Alors les survivants connus suffisent.
    // Les mots-cles doivent etre les MEMES : ils se cumulent en OU ("type:image type:video"
    // cherche les deux), donc en ajouter un ELARGIT le jeu et le souvenir ne vaut plus rien.
    // A mots-cles constants, en revanche, allonger la frappe ne peut que retirer des resultats
    // -- meme quand un filtre est actif, ce qui etait justement le cas perdu jusqu'ici.
    size_t ql = strlen(g_bmq);
    int narrow = (g_bm_ok && g_bm != NULL && g_bm_gen == gen &&
                  strcmp(g_bmtags, tags) == 0 && strncmp(low, g_bmq, ql) == 0);
    // Meme a mots-cles constants, la FRAPPE peut porter un mot-cle en cours de saisie : "type:ima"
    // ne matche rien (terme litteral), "type:image" matche les images -- le jeu s'elargit. Les
    // deux caracteres capables de changer la nature d'un jeton sont ':' et '-'.
    if (narrow && (strchr(low, ':') || strchr(g_bmq, ':') ||
                   strchr(low, '-') || strchr(g_bmq, '-'))) narrow = 0;
    if (!bm_reserve(total)) narrow = 0;        // pas de memoire : on balaie, sans garder d'etat

    int hn = 0;
    if (narrow) {
        // 1) Retrecir les survivants connus, EN PLACE : on ne fait qu'eteindre des bits.
        int wlast = (g_bm_upto > 0) ? (g_bm_upto - 1) >> 5 : -1;
        for (int w = 0; w <= wlast; w++) {
            unsigned bits = g_bm[w], keep = g_bm[w];
            while (bits) {
                unsigned long b;
                _BitScanForward(&b, bits);
                bits &= bits - 1;              // eteint le bit de poids faible deja traite
                int i = (w << 5) + (int)b;
                if (i >= g_bm_upto) break;
                if (!idx_try(g, i, &q, qm, hp, K, &hn)) keep &= ~(1u << b);
            }
            g_bm[w] = keep;
        }
        // 2) Entrees publiees DEPUIS la derniere frappe : jamais examinees, on les balaie.
        for (int i = g_bm_upto; i < total; i++)
            if (idx_try(g, i, &q, qm, hp, K, &hn)) g_bm[i >> 5] |= (1u << (i & 31));
    } else {
        if (g_bm) memset(g_bm, 0, ((size_t)total + 31) / 32 * sizeof(unsigned));
        for (int i = 0; i < total; i++)
            if (idx_try(g, i, &q, qm, hp, K, &hn) && g_bm) g_bm[i >> 5] |= (1u << (i & 31));
    }
    if (g_bm) {
        g_bm_upto = total; g_bm_gen = gen; g_bm_ok = 1;
        snprintf(g_bmq, sizeof(g_bmq), "%s", low);
        snprintf(g_bmtags, sizeof(g_bmtags), "%s", tags);
    }

    qsort(hp, (size_t)hn, sizeof(IdxCand), idx_cand_cmp);
    int n = hn < cap ? hn : cap;
    for (int k = 0; k < n; k++) {
        const IdxEntry *e = idx_get(g, hp[k].id);
        out[k].name = idx_name(g, e->name);
        out[k].isdir = (e->flags & IDX_ISDIR) ? 1 : 0;
        out[k].id = hp[k].id;
        out[k].gen = gen;
    }
    return n;
}

int nameindex_path(int gen, int id, char *out, int cap) {
    const IdxGen *g = &g_gens[gen & 1];
    if (id < 0 || id >= (int)g->count || cap < 4) return 0;
    int chain[128], n = 0;
    for (int i = id; i >= 0 && n < 128; i = idx_get(g, i)->parent) chain[n++] = i;
    int pos = 0;
    for (int k = n - 1; k >= 0; k--) {
        const char *nm = idx_name(g, idx_get(g, chain[k])->name);
        int l = (int)strlen(nm);
        if (pos + l + 2 > cap) return 0;
        if (pos) out[pos++] = '\\';
        memcpy(out + pos, nm, (size_t)l);
        pos += l;
    }
    out[pos] = 0;
    return 1;
}
