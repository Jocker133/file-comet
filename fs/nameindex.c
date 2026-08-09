// fs/nameindex.c — index global des noms (voir nameindex.h).
//
// Concurrence : UN SEUL thread ecrit (le thread d'index), le thread UI lit pendant la
// construction. Trois regles rendent ca sur SANS verrou :
//   1. Le stockage est en BLOCS fixes (entrees + pool de noms) : on n'agrandit jamais par
//      realloc, donc aucun pointeur lu par l'UI ne bouge.
//   2. Une entree n'est visible qu'apres publication du compteur (InterlockedIncrement =
//      barriere memoire complete) ; les lecteurs bornent leur balayage a ce compteur.
//   3. DEUX GENERATIONS : au lancement, le CACHE disque est recharge dans la gen 0 (resultats
//      instantanes) pendant que le re-scan construit la gen 1 en silence ; a la fin, g_active
//      bascule (les 2 gens restent allouees -> aucun pointeur lecteur n'est jamais libere).
// Le scan saute les points de reparse (liens symboliques/jonctions) pour eviter les cycles,
// mais indexe quand meme leur entree.

#include <windows.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <intrin.h>   // _BitScanForward : parcours du bitmap de survivants
#include "nameindex.h"

#define EBLOCK_SHIFT 16                      // 65536 entrees par bloc
#define EBLOCK_SIZE  (1u << EBLOCK_SHIFT)
#define EBLOCK_MASK  (EBLOCK_SIZE - 1)
#define EBLOCK_MAX   4096                    // plafond ~268 M d'entrees (jamais atteint)
#define SBLOCK_SHIFT 20                      // blocs de 1 Mo pour les noms
#define SBLOCK_SIZE  (1u << SBLOCK_SHIFT)
#define SBLOCK_MASK  (SBLOCK_SIZE - 1)
#define SBLOCK_MAX   4096

typedef struct {
    unsigned name;          // offset encode du nom : (bloc << 20) | position
    int parent;             // index de l'entree parente ; -1 = racine de lecteur
    unsigned char isdir;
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
} IdxGen;

static IdxGen        g_gens[2];
static volatile LONG g_active = 0;           // generation servie aux lecteurs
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
static char      g_bmq[128] = "";             // requete (minuscules) a laquelle il repond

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

// Double la table et redistribue. Si l'agrandissement echoue on continue avec l'ancienne : une
// table saturee degrade la deduplication, elle ne compromet jamais la correction.
static void idx_ntab_grow(IdxGen *g) {
    unsigned ncap = (g->ntab_mask + 1) * 2;
    unsigned *nt = idx_ntab_alloc(ncap);
    if (!nt) return;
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
    e->name = off; e->parent = parent; e->isdir = (unsigned char)isdir;
    e->mask = idx_mask(name_utf8);
    e->depth = (parent >= 0) ? (unsigned char)(idx_get(g, parent)->depth + (idx_get(g, parent)->depth < 255)) : 0;
    InterlockedIncrement(&g->count);         // l'entree devient visible ICI
    return i;
}

// ---------- Cache disque (%LOCALAPPDATA%\FileComet-NameIndex.bin) ----------
// Format : "FCNI" u32=1 u32=count puis, par entree : i32 parent, u8 isdir, nom + NUL.

static int idx_cache_path(wchar_t *out, int cap) {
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
    unsigned magic = 0x494E4346u, ver = 1;   // "FCNI"
    int count = (int)g->count;
    fwrite(&magic, 4, 1, f); fwrite(&ver, 4, 1, f); fwrite(&count, 4, 1, f);
    for (int i = 0; i < count; i++) {
        const IdxEntry *e = idx_get(g, i);
        const char *nm = idx_name(g, e->name);
        fwrite(&e->parent, 4, 1, f);
        fwrite(&e->isdir, 1, 1, f);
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
    if (rd == sz && *(unsigned *)buf == 0x494E4346u && *(unsigned *)(buf + 4) == 1) {
        int count = *(int *)(buf + 8);
        long pos = 12;
        for (int i = 0; i < count; i++) {
            if (pos + 6 > sz) break;
            int parent = *(int *)(buf + pos);
            unsigned char isdir = (unsigned char)buf[pos + 4];
            const char *nm = buf + pos + 5;
            long maxn = sz - (pos + 5);
            long nl = 0; while (nl < maxn && nm[nl]) nl++;
            if (nl >= maxn) break;                        // nom non termine : tronque/corrompu
            if (parent >= i || parent < -1) break;        // invariant parent<enfant viole
            if (idx_add(g, nm, parent, isdir) < 0) break;
            pos += 5 + nl + 1;
            n++;
        }
    }
    HeapFree(GetProcessHeap(), 0, buf);
    return n;
}

// ---------- Scan ----------

// Scan recursif. `wpath` = buffer PARTAGE ("\\?\C:\...") : on ajoute/tronque en place.
static void idx_scan(IdxGen *g, wchar_t *wpath, int wlen, int parent, int depth) {
    if (depth > 96) return;
    wpath[wlen] = L'\\'; wpath[wlen + 1] = L'*'; wpath[wlen + 2] = 0;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW(wpath, FindExInfoBasic, &fd, FindExSearchNameMatch,
                                NULL, FIND_FIRST_EX_LARGE_FETCH);
    wpath[wlen] = 0;
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.cFileName[0] == L'.' && (fd.cFileName[1] == 0 ||
            (fd.cFileName[1] == L'.' && fd.cFileName[2] == 0))) continue;
        char name[520];
        if (WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, name, sizeof(name), NULL, NULL) <= 0)
            continue;
        int isdir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? 1 : 0;
        int id = idx_add(g, name, parent, isdir);
        if (id < 0) { FindClose(h); return; }             // index plein : on s'arrete
        if (isdir && !(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
            int nl = (int)wcslen(fd.cFileName);
            if (wlen + 1 + nl + 3 < 32000) {
                wpath[wlen] = L'\\';
                memcpy(wpath + wlen + 1, fd.cFileName, (size_t)(nl + 1) * sizeof(wchar_t));
                idx_scan(g, wpath, wlen + 1 + nl, id, depth + 1);
                wpath[wlen] = 0;
            }
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

static void idx_scan_drives(IdxGen *g) {
    wchar_t *wpath = (wchar_t *)HeapAlloc(GetProcessHeap(), 0, 32768 * sizeof(wchar_t));
    if (!wpath) return;
    DWORD drives = GetLogicalDrives();
    for (int d = 0; d < 26; d++) {
        if (!(drives & (1u << d))) continue;
        wchar_t root[4] = { (wchar_t)(L'A' + d), L':', L'\\', 0 };
        if (GetDriveTypeW(root) != DRIVE_FIXED) continue;
        char rootu[3] = { (char)('A' + d), ':', 0 };      // nom SANS '\' (chemin = "C:" + "\" + ...)
        int rid = idx_add(g, rootu, -1, 1);
        if (rid < 0) break;
        wpath[0] = L'\\'; wpath[1] = L'\\'; wpath[2] = L'?'; wpath[3] = L'\\';   // \\?\C: (chemins longs)
        wpath[4] = (wchar_t)(L'A' + d); wpath[5] = L':'; wpath[6] = 0;
        idx_scan(g, wpath, 6, rid, 0);
    }
    HeapFree(GetProcessHeap(), 0, wpath);
}

static DWORD WINAPI idx_thread(void *arg) {
    (void)arg;
    // Priorite FOND (CPU + E/S) : le scan ne doit affamer ni l'UI ni le disque pour l'app.
    SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);
    // 1) Cache disque -> gen 0 : resultats INSTANTANES des le lancement (publication au fil
    //    de l'eau, g_active vaut deja 0).
    int cached = idx_load(&g_gens[0]);
    // Gen 0 close des lors que le re-scan ira dans la gen 1 : sa table ne sert plus a rien.
    if (cached) idx_ntab_free(&g_gens[0]);
    // 2) Re-scan COMPLET : dans la gen 1 en silence si le cache a fourni la gen 0, sinon
    //    directement dans la gen 0 (les resultats poussent en direct, premier lancement).
    IdxGen *fresh = cached ? &g_gens[1] : &g_gens[0];
    idx_scan_drives(fresh);
    idx_ntab_free(fresh);                    // generation complete : plus rien a interner
    if (cached && fresh->count > 0)
        InterlockedExchange(&g_active, 1);   // bascule vers l'index FRAIS (gen 0 reste allouee :
                                             // un lecteur en plein balayage ne crashe jamais)
    if (fresh->count > 0) idx_save(fresh);   // nouveau cache pour le prochain lancement
    InterlockedExchange(&g_busy, 0);
    return 0;
}

void nameindex_start(void) {
    if (InterlockedCompareExchange(&g_started, 1, 0) != 0) return;
    for (int i = 0; i < 2; i++) { g_gens[i].scur = -1; g_gens[i].spos = SBLOCK_SIZE; }
    InterlockedExchange(&g_busy, 1);
    // Pile de 4 Mo : la recursion peut descendre a ~96 niveaux avec des buffers locaux.
    HANDLE h = CreateThread(NULL, 4u * 1024 * 1024, idx_thread, NULL, 0, NULL);
    if (h) CloseHandle(h);
    else   InterlockedExchange(&g_busy, 0);
}

int nameindex_count(void) { return (int)g_gens[g_active].count; }
int nameindex_busy(void)  { return (int)g_busy; }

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
    return pen + (int)e->depth * 8 + (int)strlen(nm);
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
static int idx_try(const IdxGen *g, int i, const char *low, unsigned short qm,
                   IdxCand *hp, int K, int *hn) {
    const IdxEntry *e = idx_get(g, i);
    // Rejet SANS toucher au nom : une lettre de la requete manque a ce nom, il ne peut donc pas
    // la contenir. C'est ce test qui evite le saut de pointeur vers le pool.
    if ((e->mask & qm) != qm) return 0;
    const char *nm = idx_name(g, e->name);
    int lo;
    if (!idx_ci_find(nm, low, &lo)) return 0;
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

int nameindex_search(const char *needle, NameHit *out, int cap) {
    if (!needle || !needle[0] || cap <= 0) return 0;
    static IdxCand hp[512];                   // top-K candidats (thread UI uniquement)
    char low[128];                            // needle en minuscules, UNE fois
    {   int i = 0;
        for (; needle[i] && i < 127; i++)
            low[i] = (needle[i] >= 'A' && needle[i] <= 'Z') ? (char)(needle[i] + 32) : needle[i];
        low[i] = 0; }
    int K = cap < 512 ? cap : 512;
    int gen = (int)g_active;                  // SNAPSHOT : hits et chemins sur la meme generation
    const IdxGen *g = &g_gens[gen];
    int total = (int)g->count;                // borne publiee (barriere via Interlocked cote ecrivain)
    unsigned short qm = idx_mask(low);        // lettres exigees par la requete

    // La frappe PROLONGE-t-elle la precedente ? Alors les survivants connus suffisent.
    size_t ql = strlen(g_bmq);
    int narrow = (g_bm_ok && g_bm != NULL && g_bm_gen == gen &&
                  ql > 0 && strncmp(low, g_bmq, ql) == 0);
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
                if (!idx_try(g, i, low, qm, hp, K, &hn)) keep &= ~(1u << b);
            }
            g_bm[w] = keep;
        }
        // 2) Entrees publiees DEPUIS la derniere frappe : jamais examinees, on les balaie.
        for (int i = g_bm_upto; i < total; i++)
            if (idx_try(g, i, low, qm, hp, K, &hn)) g_bm[i >> 5] |= (1u << (i & 31));
    } else {
        if (g_bm) memset(g_bm, 0, ((size_t)total + 31) / 32 * sizeof(unsigned));
        for (int i = 0; i < total; i++)
            if (idx_try(g, i, low, qm, hp, K, &hn) && g_bm) g_bm[i >> 5] |= (1u << (i & 31));
    }
    if (g_bm) {
        g_bm_upto = total; g_bm_gen = gen; g_bm_ok = 1;
        snprintf(g_bmq, sizeof(g_bmq), "%s", low);
    }

    qsort(hp, (size_t)hn, sizeof(IdxCand), idx_cand_cmp);
    int n = hn < cap ? hn : cap;
    for (int k = 0; k < n; k++) {
        const IdxEntry *e = idx_get(g, hp[k].id);
        out[k].name = idx_name(g, e->name);
        out[k].isdir = e->isdir;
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
