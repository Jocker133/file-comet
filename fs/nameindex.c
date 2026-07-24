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
} IdxEntry;

typedef struct {
    IdxEntry     *eblk[EBLOCK_MAX];
    char         *sblk[SBLOCK_MAX];
    int           scur;                      // bloc de noms courant (-1 = aucun)
    unsigned      spos;                      // position d'ecriture dans le bloc courant
    volatile LONG count;                     // entrees PUBLIEES (seules lisibles par l'UI)
} IdxGen;

static IdxGen        g_gens[2];
static volatile LONG g_active = 0;           // generation servie aux lecteurs
static volatile LONG g_busy = 0;
static LONG          g_started = 0;

static const IdxEntry *idx_get(const IdxGen *g, int i) { return &g->eblk[i >> EBLOCK_SHIFT][i & EBLOCK_MASK]; }
static const char     *idx_name(const IdxGen *g, unsigned o) { return g->sblk[o >> SBLOCK_SHIFT] + (o & SBLOCK_MASK); }

// Ajoute un nom (UTF-8) au pool de `g` ; renvoie son offset encode, ~0u si plein.
static unsigned idx_addname(IdxGen *g, const char *s) {
    unsigned len = (unsigned)strlen(s) + 1;
    if (len > SBLOCK_SIZE) return ~0u;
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
    // 2) Re-scan COMPLET : dans la gen 1 en silence si le cache a fourni la gen 0, sinon
    //    directement dans la gen 0 (les resultats poussent en direct, premier lancement).
    IdxGen *fresh = cached ? &g_gens[1] : &g_gens[0];
    idx_scan_drives(fresh);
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
    int hn = 0;
    for (int i = 0; i < total; i++) {
        const IdxEntry *e = idx_get(g, i);
        const char *nm = idx_name(g, e->name);
        int lo;
        if (!idx_ci_find(nm, low, &lo)) continue;
        int sc = idx_score(e, nm, lo);
        if (hn < K) {
            hp[hn].id = i; hp[hn].score = sc; hn++;
            if (hn == K)                       // tas complet : on l'ordonne une fois
                for (int j = K / 2 - 1; j >= 0; j--) idx_heap_down(hp, K, j);
        } else if (sc < hp[0].score) {         // meilleur que le PIRE retenu : remplace
            hp[0].id = i; hp[0].score = sc;
            idx_heap_down(hp, K, 0);
        }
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
