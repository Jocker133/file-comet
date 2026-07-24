// Fuzzer maison (zero dependance) facon SQLite : on bombarde les fonctions PURES avec des
// entrees aleatoires et on verifie des INVARIANTS (proprietes qui doivent toujours tenir),
// plutot que des valeurs attendues fixes. Combine avec AddressSanitizer (cf. fuzz.bat), il
// debusque les debordements/OOB sur des millions d'entrees imprevues.
//
// REPRODUCTIBLE : tout est pilote par un PRNG a graine. En cas d'echec, on affiche la
// graine + l'iteration -> relancer `fuzz.exe <graine>` rejoue exactement la meme sequence.
//
//   Usage : fuzz.exe [graine] [iterations]

#include "test.h"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>     // WideCharToMultiByte (inv_long_wpath)
#include "arena.h"
#include "files.h"
#include "filter.h"
#include "search_match.h"
#include "utf8.h"
#include "ui.h"
#include "fileops.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <wchar.h>

int g_check_count = 0;
int g_fail_count  = 0;

// ---- PRNG PCG32 (domaine public, ~10 lignes, deterministe & seedable) ----
static uint64_t pcg_state, pcg_inc = 0xda3e39cb94b95bdbULL;
static uint32_t pcg32(void) {
    uint64_t old = pcg_state;
    pcg_state = old * 6364136223846793005ULL + pcg_inc;
    uint32_t xs = (uint32_t)(((old >> 18) ^ old) >> 27);
    uint32_t rot = (uint32_t)(old >> 59);
    return (xs >> rot) | (xs << ((0u - rot) & 31));
}
static void pcg_seed(uint64_t s) { pcg_state = 0; pcg32(); pcg_state += s; pcg32(); }
static uint32_t rnd(uint32_t n) { return n ? pcg32() % n : 0; }

// Un code point UTF-8 valide aleatoire (1 a 4 octets), JAMAIS un surrogate.
static unsigned rand_cp(void) {
    switch (rnd(4)) {
        case 0: return 0x20 + rnd(0x5F);          // ASCII imprimable
        case 1: return 0x80 + rnd(0x780);         // 2 octets
        case 2: { unsigned cp = 0x800 + rnd(0xF800);
                  if (cp >= 0xD800 && cp <= 0xDFFF) cp += 0x800;   // saute les surrogates
                  return cp; }
        default: return 0x10000 + rnd(0x100000);  // 4 octets (astral)
    }
}

// Construit une chaine UTF-8 VALIDE aleatoire (via utf8_insert_cp lui-meme). Renvoie la
// longueur en octets. `cap` doit laisser de la marge (insert refuse si pas la place).
static int rand_utf8(char *buf, int cap, int max_cp) {
    buf[0] = 0;
    int caret = 0, ncp = (int)rnd((uint32_t)max_cp + 1);
    for (int k = 0; k < ncp; k++) caret = utf8_insert_cp(buf, cap, caret, rand_cp());
    return (int)strlen(buf);
}

// Reference NAIVE : sous-chaine ASCII insensible a la casse (l'ancien filter_match).
static int naive_ci_contains(const char *hay, const char *needle) {
    if (!needle[0]) return 1;
    for (const char *s = hay; *s; s++) {
        const char *a = s, *b = needle;
        while (*a && *b) {
            int ca = (*a >= 'A' && *a <= 'Z') ? *a + 32 : (unsigned char)*a;
            int cb = (*b >= 'A' && *b <= 'Z') ? *b + 32 : (unsigned char)*b;
            if (ca != cb) break;
            a++; b++;
        }
        if (!*b) return 1;
    }
    return 0;
}
static int is_ascii(const char *s) {
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) if (*p >= 0x80) return 0;
    return 1;
}

// === Invariants par iteration ===

// 1) Decodage : parcourir une chaine valide aleatoire ne sort jamais des bornes (ASan le
//    verifie) et avance toujours d'au moins 1.
static void inv_utf8_walk(void) {
    char buf[512];
    rand_utf8(buf, sizeof(buf), 60);
    const char *p = buf;
    while (*p) {
        const char *before = p;
        unsigned cp = utf8_decode(&p);
        CHECK(p > before);                    // progresse toujours
        CHECK(cp != 0 || p > before);
    }
    CHECK(*p == 0);                           // s'arrete pile sur le terminateur
}

// 2) Identite insert/delete : inserer un code point a une frontiere puis le supprimer
//    rend le buffer IDENTIQUE. Couvre la nouvelle voie 4 octets (astral).
static void inv_utf8_insert_delete(void) {
    char buf[512], orig[512];
    rand_utf8(buf, sizeof(buf) - 8, 50);
    snprintf(orig, sizeof(orig), "%s", buf);

    // Frontiere aleatoire (offset d'octet valide).
    int len = (int)strlen(buf), pos = 0, target = (int)rnd((uint32_t)len + 1);
    while (pos < target) pos = utf8_next(buf, pos);

    int after = utf8_insert_cp(buf, sizeof(buf), pos, rand_cp());
    if (after != pos) {                       // l'insertion a eu lieu (sinon: pas la place)
        int back = utf8_delete_before(buf, after);
        CHECK(back == pos);
        CHECK_STR(buf, orig);                 // round-trip parfait
    } else {
        CHECK_STR(buf, orig);                 // refus -> buffer intact
    }
}

// 3) prev/next : toujours dans [0,len], monotones, et inverses l'un de l'autre sur une
//    frontiere.
static void inv_utf8_navigate(void) {
    char buf[256];
    rand_utf8(buf, sizeof(buf), 40);
    int len = (int)strlen(buf), pos = (int)rnd((uint32_t)len + 1);
    int nx = utf8_next(buf, pos), pv = utf8_prev(buf, pos);
    CHECK(nx >= pos && nx <= len);
    CHECK(pv >= 0 && pv <= pos);
    int b = 0; while (b < pos) b = utf8_next(buf, b);   // frontiere <= pos
    if (b > 0) CHECK(utf8_next(buf, utf8_prev(buf, b)) == b);
}

// 4) Matcher : propriétés + DIFFERENTIEL vs la reference naive sur entrees ASCII.
static void inv_match(void) {
    char name[256], needle[64];
    rand_utf8(name, sizeof(name), 40);
    rand_utf8(needle, sizeof(needle), 8);

    CHECK(smatch(name, ""));                  // requete vide -> tout
    CHECK(smatch(name, name));                // une chaine se contient elle-meme (modulo repli)
    CHECK(filter_match(name, ""));

    char f1[1024], f2[1024];
    smatch_fold(name, f1, sizeof(f1));
    smatch_fold(f1,   f2, sizeof(f2));        // repli IDEMPOTENT : fold(fold(x)) == fold(x)
    CHECK_STR(f1, f2);

    // Differentiel : sur des entrees ASCII, smatch == ancien matcher ASCII naif.
    if (is_ascii(name) && is_ascii(needle))
        CHECK(smatch(name, needle) == naive_ci_contains(name, needle));
}

// 5) Prefixage \\?\ : jamais de debordement, toujours termine, idempotent si deja prefixe.
static void inv_long_wpath(void) {
    char path[300];
    // Chemin pseudo-absolu : "X:\" + segments aleatoires.
    int i = 0; path[i++] = (char)('A' + rnd(26)); path[i++] = ':'; path[i++] = '\\';
    int segs = (int)rnd(6);
    for (int s = 0; s < segs && i < 250; s++) {
        int L = 1 + (int)rnd(12);
        for (int k = 0; k < L && i < 250; k++) path[i++] = (char)('a' + rnd(26));
        if (i < 250) path[i++] = '\\';
    }
    path[i] = 0;

    wchar_t wp[600];
    int n = files_long_wpath(path, wp, 600);
    CHECK(n >= 0 && n < 600);
    CHECK(wp[n] == 0);                        // termine
    CHECK(wcslen(wp) == (size_t)n);
    if (n >= 4) CHECK(wp[0]==L'\\'&&wp[1]==L'\\'&&wp[2]==L'?'&&wp[3]==L'\\');  // prefixe pose
    // Idempotent : re-prefixer un chemin deja prefixe ne change rien.
    wchar_t wp2[600]; char u8[1300];
    int nb = WideCharToMultiByte(CP_UTF8, 0, wp, -1, u8, sizeof(u8), NULL, NULL);
    if (nb > 0) {
        files_long_wpath(u8, wp2, 600);
        CHECK(wcscmp(wp, wp2) == 0);
    }
    // Buffer trop petit : pas de crash, termine (ASan veille au grain).
    wchar_t tiny[6]; files_long_wpath(path, tiny, 6); CHECK(tiny[5] == 0 || wcslen(tiny) < 6);
}

// 6) Formatages : jamais de crash, sortie toujours terminee dans la capacite.
static void inv_format(void) {
    unsigned long long bytes = ((unsigned long long)pcg32() << 32) | pcg32();
    char out[8]; out[7] = (char)0x7F;
    files_format_size(bytes, out, (int)sizeof(out));
    CHECK(memchr(out, 0, sizeof(out)) != NULL);   // terminee dans le buffer
    char c[8]; files_format_count(pcg32(), c, (int)sizeof(c));
    CHECK(memchr(c, 0, sizeof(c)) != NULL);
}

// 7) Tri : le resultat est une PERMUTATION (chaque indice une seule fois) et respecte le
//    regroupement dossiers-d'abord. Couvre la voie counting-sort (sortkeys) si N grand.
static void inv_sort(uint32_t big) {
    int n = big ? 6000 + (int)rnd(2000) : 1 + (int)rnd(300);
    Arena ea = arena_create(64u * 1024 * 1024);
    Arena sa = arena_create(64u * 1024 * 1024);
    FileEntry *ents = arena_push_array(&ea, FileEntry, n);
    FileList list = { ents, n };
    for (int i = 0; i < n; i++) {
        char nm[128]; rand_utf8(nm, sizeof(nm), 16);
        if (!nm[0]) { nm[0] = (char)('a' + rnd(26)); nm[1] = 0; }
        size_t L = strlen(nm) + 1;
        char *p = (char *)arena_push(&sa, L, 1); memcpy(p, nm, L);
        memset(&ents[i], 0, sizeof(ents[i]));
        ents[i].name = p; ents[i].is_dir = (int)rnd(2);
        ents[i].size = pcg32(); ents[i].mtime = pcg32();
    }
    int *idx = (int *)malloc((size_t)n * sizeof(int));
    for (int i = 0; i < n; i++) idx[i] = i;
    // On evite SORT_TYPE (qui appelle le shell) : on cible le tri/permutation, pas les libelles.
    SortCol cols[3] = { SORT_NAME, SORT_DATE, SORT_SIZE };
    SortCol col = cols[rnd(3)];
    files_set_dir_order(0);                    // dossiers d'abord
    files_sort_indices(&list, idx, n, col, (int)rnd(2));

    // Permutation : chaque indice 0..n-1 apparait exactement une fois.
    char *seen = (char *)calloc((size_t)n, 1);
    int ok_perm = 1;
    for (int i = 0; i < n; i++) {
        if (idx[i] < 0 || idx[i] >= n || seen[idx[i]]) { ok_perm = 0; break; }
        seen[idx[i]] = 1;
    }
    CHECK(ok_perm);
    // Regroupement : aucun dossier apres un fichier.
    int seen_file = 0, ok_group = 1;
    for (int i = 0; i < n; i++) {
        if (!ents[idx[i]].is_dir) seen_file = 1;
        else if (seen_file) { ok_group = 0; break; }
    }
    CHECK(ok_group);

    free(seen); free(idx);
    arena_destroy(&ea); arena_destroy(&sa);
}

// Flottant arbitraire (avec quelques valeurs limites) ; rand_dim() = dimension >= 0.
static float rand_f(void) {
    switch (rnd(8)) {
        case 0: return 0.0f;
        case 1: return -1.0f;
        default: return (float)((int)rnd(8000) - 1000) + (float)rnd(100) / 100.0f;
    }
}
static float rand_dim(void) {
    return (rnd(6) == 0) ? 0.0f : (float)rnd(8000) + (float)rnd(100) / 100.0f;
}

// 8) Geometrie UI : scroll borne, plage visible dans [0,count], ratio/largeur de split
//    bornes, drop zone dans {0..4}.
static void inv_ui(void) {
    float content = rand_dim(), vp = rand_dim(), row = rand_dim();
    if (row < 1.0f) row = 1.0f;                        // contrat : row_h > 0
    int count = (int)rnd(100000);

    float cs = ui_clamp_scroll(rand_f(), content, vp);
    float maxs = content - vp; if (maxs < 0) maxs = 0;
    CHECK(cs >= -0.01f && cs <= maxs + 0.01f);

    int first = -1, vis = -1;
    ui_visible_range(rand_dim(), vp, row, count, &first, &vis);
    CHECK(first >= 0 && first <= count);
    CHECK(vis >= 0 && first + vis <= count);

    float r = ui_scroll_to_reveal(rand_dim(), vp, row, (int)rnd((uint32_t)count + 1));
    CHECK(r >= -0.01f);

    float lo = rand_f(), hi = lo + (float)rnd(1000);
    float rat = ui_split_clamp_ratio(rand_f(), lo, hi);
    CHECK(rat >= lo - 0.01f && rat <= hi + 0.01f);

    float cw = rand_dim();
    float lw = ui_split_left_width(cw, (float)rnd(20), (float)rnd(101) / 100.0f, (float)rnd(200));
    CHECK(lw >= -0.01f && lw <= cw + 0.01f);

    int z = ui_drop_zone(rand_f(), rand_f(), rand_dim(), rand_dim(), rand_f(), rand_f(),
                         (float)rnd(50) / 100.0f);
    CHECK(z >= 0 && z <= 4);
}

// 9) fileops (fonctions pures) : pas de debordement, sorties toujours terminees.
static void inv_fileops(void) {
    char a[128], b[128];
    rand_utf8(a, sizeof(a), 20); if (!a[0]) strcpy(a, "a");
    rand_utf8(b, sizeof(b), 20); if (!b[0]) strcpy(b, "b");
    const char *paths[2] = { a, b };
    int cap = 4 + (int)rnd(60);
    wchar_t wl[80];
    int n = fileops_make_pathlist(paths, 1 + (int)rnd(2), wl, cap);
    CHECK(n == 0 || (n <= cap && wl[n - 1] == 0));     // succes -> termine, dans la capacite

    char ext[16]; rand_utf8(ext, sizeof(ext), 4);
    char out[64]; int oc = 2 + (int)rnd(62);
    fileops_new_name(out, oc, a, ext, (int)rnd(10000));
    CHECK(memchr(out, 0, (size_t)oc) != NULL);         // toujours termine dans le buffer
    fileops_copy_name(out, oc, a, (int)rnd(10000));
    CHECK(memchr(out, 0, (size_t)oc) != NULL);
}

// 10) Chemins : join termine ; up ne fait que raccourcir (jamais d'allongement/debordement).
static void inv_paths(void) {
    char dir[160], name[80];
    rand_utf8(dir, sizeof(dir), 24); if (!dir[0]) strcpy(dir, "C:\\d");
    rand_utf8(name, sizeof(name), 16);
    char out[260];
    files_path_join(out, sizeof(out), dir, name);
    CHECK(memchr(out, 0, sizeof(out)) != NULL);

    char p[260]; snprintf(p, sizeof(p), "%s", out);
    size_t before = strlen(p);
    files_path_up(p);
    CHECK(strlen(p) <= before);                        // up raccourcit ou laisse egal
}

// 11) filter_relation : reflexif (a,a)=IDENTICAL ; EXTENSION/REDUCTION symetriques.
static void inv_filter_relation(void) {
    char a[64], b[64];
    rand_utf8(a, sizeof(a), 10);
    rand_utf8(b, sizeof(b), 10);
    CHECK(filter_relation(a, a) == FILTER_IDENTICAL);
    FilterRelation ab = filter_relation(a, b), ba = filter_relation(b, a);
    if (ab == FILTER_IDENTICAL) CHECK(strcmp(a, b) == 0);
    if (ab == FILTER_EXTENSION) CHECK(ba == FILTER_REDUCTION);
    if (ab == FILTER_REDUCTION) CHECK(ba == FILTER_EXTENSION);
}

int main(int argc, char **argv) {
    uint64_t seed = (argc > 1) ? strtoull(argv[1], NULL, 0) : 0xC0FFEEULL;
    int iters     = (argc > 2) ? atoi(argv[2]) : 200000;
    pcg_seed(seed);
    printf("fuzz: seed=%llu iterations=%d\n", (unsigned long long)seed, iters);

    for (int it = 0; it < iters; it++) {
        inv_utf8_walk();
        inv_utf8_insert_delete();
        inv_utf8_navigate();
        inv_match();
        inv_long_wpath();
        inv_format();
        inv_ui();
        inv_fileops();
        inv_paths();
        inv_filter_relation();
        if ((it & 0x3FF) == 0) inv_sort((it & 0x7FF) == 0);   // tri : moins souvent (cher)

        if (g_fail_count) {
            printf("\n*** ECHEC a l'iteration %d (seed=%llu) ***\n"
                   "    Rejouer : fuzz.exe %llu\n",
                   it, (unsigned long long)seed, (unsigned long long)seed);
            return 1;
        }
        if ((it & 0x3FFF) == 0) { printf("."); fflush(stdout); }
    }
    printf("\nfuzz OK : %d verifications, 0 echec\n", g_check_count);
    return 0;
}
