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
#include "pdftext.h"
#include "officetext.h"
#include "mailtext.h"
#include "tgadec.h"
#include "ctxlayout.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <wchar.h>

int g_check_count = 0;
int g_fail_count  = 0;

// Les modules lies (fileops, undo) journalisent ; ici, personne n'ecoute.
void LOG(const char *fmt, ...);
void LOG(const char *fmt, ...) { (void)fmt; }
void app_toast(const char *fmt, ...);
void app_toast(const char *fmt, ...) { (void)fmt; }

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

// 12) Les extracteurs de documents lisent des fichiers HOSTILES par nature : un PDF vient
//     d'ailleurs, et un octet de travers ne doit jamais faire lire hors d'un tampon. On part de
//     PDF forges (classique ; moderne avec flux d'objets, police Type0, Flate) et on les abime
//     au hasard : octets retournes, troncatures, morceaux supprimes ou dupliques, nombres enormes
//     glisses dans la structure. Invariants : jamais de plantage (ASan veille), et ce qui sort
//     est de l'UTF-8 valide, sans caractere de controle, de la longueur annoncee.

static size_t zlib_stored_f(const unsigned char *src, size_t n, unsigned char *dst) {
    size_t w = 0;
    dst[w++] = 0x78; dst[w++] = 0x01; dst[w++] = 0x01;
    dst[w++] = (unsigned char)(n & 255); dst[w++] = (unsigned char)(n >> 8);
    dst[w++] = (unsigned char)(~n & 255); dst[w++] = (unsigned char)((~n >> 8) & 255);
    memcpy(dst + w, src, n); w += n;
    unsigned a = 1, b = 0;
    for (size_t i = 0; i < n; i++) { a = (a + src[i]) % 65521; b = (b + a) % 65521; }
    dst[w++] = (unsigned char)(b >> 8); dst[w++] = (unsigned char)b; dst[w++] = (unsigned char)(a >> 8); dst[w++] = (unsigned char)a;
    return w;
}

static unsigned char g_pdf_seed[2][4096]; static size_t g_pdf_seed_n[2];
static const char *g_xml_seed =
    "<?xml version=\"1.0\"?><w:document><w:body><w:p><w:r><w:t>Bonjour</w:t></w:r>"
    "<w:r><w:t xml:space=\"preserve\"> le </w:t></w:r><w:r><w:t>monde &amp; co &#233;t&#xE9;</w:t></w:r></w:p>"
    "<w:p><w:r><w:t>Deux</w:t><w:tab/><w:t>col</w:t><w:br/></w:r></w:p><!-- x --></w:body></w:document>";

static void doc_seeds_init(void) {
    const char *pdf1 =
        "%PDF-1.4\n1 0 obj << /Type /Catalog /Pages 2 0 R >> endobj\n"
        "2 0 obj << /Type /Pages /Kids [3 0 R] /Count 1 >> endobj\n"
        "3 0 obj << /Type /Page /Parent 2 0 R /Resources << /Font << /F1 4 0 R >> >> /Contents 5 0 R >> endobj\n"
        "4 0 obj << /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding << /Differences [200 /eacute] >> >> endobj\n"
        "5 0 obj << /Length 6 0 R >> stream\n"
        "BT /F1 12 Tf 50 700 Td (Bonjour caf\\310) Tj 0 -14 Td [(deux) -300 (mots) 20 (colles)] TJ ET\n"
        "endstream endobj\n6 0 obj 92 endobj\ntrailer << /Root 1 0 R >>\n%%EOF\n";
    g_pdf_seed_n[0] = strlen(pdf1); memcpy(g_pdf_seed[0], pdf1, g_pdf_seed_n[0]);

    unsigned char *p2 = g_pdf_seed[1]; size_t w = 0;
    #define PUT(s) do { size_t l_ = strlen(s); memcpy(p2 + w, s, l_); w += l_; } while (0)
    const char *cmap = "/CIDInit /ProcSet findresource begin begincmap\n1 begincodespacerange <0000> <FFFF> endcodespacerange\n"
                       "1 beginbfchar <0001> <0042> endbfchar\n1 beginbfrange <0002> <0003> <0061> endbfrange\n"
                       "1 beginbfrange <0004> <0004> [<00660069>] endbfrange\nendcmap\n";
    const char *objstm_body = "<< /Type /Font /Subtype /Type0 /ToUnicode 8 0 R >>";
    const char *c1 = "BT /F2 10 Tf 1 0 0 1 20 100 Tm <000100020003> Tj", *c2 = " 1 0 0 1 20 80 Tm <0004> Tj ET";
    unsigned char z1[256], z2[256]; char hdr[128];
    size_t z1n = zlib_stored_f((const unsigned char *)c1, strlen(c1), z1), z2n = zlib_stored_f((const unsigned char *)c2, strlen(c2), z2);
    PUT("%PDF-1.5\n1 0 obj << /Type /Catalog /Pages 2 0 R >> endobj\n2 0 obj << /Type /Pages /Kids [3 0 R] /Count 1 >> endobj\n"
        "3 0 obj << /Type /Page /Parent 2 0 R /Resources << /Font << /F2 7 0 R >> >> /Contents [5 0 R 6 0 R] >> endobj\n");
    snprintf(hdr, sizeof(hdr), "5 0 obj << /Length %d /Filter /FlateDecode >> stream\n", (int)z1n); PUT(hdr);
    memcpy(p2 + w, z1, z1n); w += z1n; PUT("\nendstream endobj\n");
    snprintf(hdr, sizeof(hdr), "6 0 obj << /Length %d /Filter [/FlateDecode] >> stream\n", (int)z2n); PUT(hdr);
    memcpy(p2 + w, z2, z2n); w += z2n; PUT("\nendstream endobj\n");
    snprintf(hdr, sizeof(hdr), "8 0 obj << /Length %d >> stream\n", (int)strlen(cmap)); PUT(hdr); PUT(cmap); PUT("endstream endobj\n");
    snprintf(hdr, sizeof(hdr), "9 0 obj << /Type /ObjStm /N 1 /First 4 /Length %d >> stream\n", (int)(4 + strlen(objstm_body))); PUT(hdr);
    PUT("7 0 "); PUT(objstm_body); PUT("\nendstream endobj\ntrailer << /Root 1 0 R >>\n%%EOF\n");
    #undef PUT
    g_pdf_seed_n[1] = w;
}

// Abime `buf` (n octets, capacite cap) : une a quatre operations. Renvoie la nouvelle longueur.
static size_t mutate(unsigned char *buf, size_t n, size_t cap) {
    static const char special[] = "<>()[]/\\%0123456789 \n\rRobjstream";
    int ops = 1 + (int)rnd(4);
    for (int k = 0; k < ops && n > 0; k++) {
        size_t at = rnd((uint32_t)n);
        switch (rnd(8)) {
            case 0: buf[at] ^= (unsigned char)(1u << rnd(8)); break;
            case 1: buf[at] = (unsigned char)rnd(256); break;
            case 2: buf[at] = (unsigned char)special[rnd((uint32_t)(sizeof(special) - 1))]; break;
            case 3: n = at; break;                                                    // troncature
            case 4: { size_t len = 1 + rnd(64); if (at + len > n) len = n - at;       // suppression
                      memmove(buf + at, buf + at + len, n - at - len); n -= len; break; }
            case 5: { size_t len = 1 + rnd(64); if (at + len > n) len = n - at;       // duplication
                      if (n + len <= cap) { size_t to = rnd((uint32_t)n + 1);
                          unsigned char tmp[64]; memcpy(tmp, buf + at, len);
                          memmove(buf + to + len, buf + to, n - to); memcpy(buf + to, tmp, len); n += len; }
                      break; }
            case 6: { size_t len = 1 + rnd(8);                                        // insertion
                      if (n + len <= cap) { memmove(buf + at + len, buf + at, n - at);
                          for (size_t i = 0; i < len; i++) buf[at + i] = (unsigned char)rnd(256); n += len; }
                      break; }
            default: { const char *big = "99999999999"; size_t len = strlen(big);     // un nombre enorme
                       if (buf[at] >= '0' && buf[at] <= '9' && n + len <= cap) {
                           memmove(buf + at + len, buf + at, n - at); memcpy(buf + at, big, len); n += len; }
                       break; }
        }
    }
    return n;
}

static void check_text_out(const char *t, size_t n) {
    if (!t) return;
    CHECK(strlen(t) == n);
    CHECK(n > 0);
    int ctrl = 0;
    for (size_t i = 0; i < n; i++) if ((unsigned char)t[i] < 0x20 && t[i] != '\n') ctrl = 1;
    CHECK(!ctrl);
    CHECK(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, t, (int)n, NULL, 0) > 0);
}

// L'entree est posee JUSTE AVANT une page interdite : lire un octet au-dela du tampon fait
// planter sur-le-champ, avec ou sans sanitizer. C'est la faute qui compte pour un parseur --
// celle qu'un fichier hostile provoque -- et elle ne depend d'aucun composant a installer.
#define GUARD_CAP 8192
static unsigned char *guard_base;
static unsigned char *guarded_copy(const unsigned char *src, size_t n) {
    if (!guard_base) {
        guard_base = (unsigned char *)VirtualAlloc(NULL, GUARD_CAP + 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        DWORD old = 0;
        if (guard_base) VirtualProtect(guard_base + GUARD_CAP, 4096, PAGE_NOACCESS, &old);
    }
    if (!guard_base || n > GUARD_CAP) return NULL;
    unsigned char *in = guard_base + GUARD_CAP - n;
    memcpy(in, src, n);
    return in;
}

// TGA : un fichier VALIDE tire au hasard (tous les types geres), puis mute. Le decodeur ne doit
// jamais lire hors du tampon (page interdite juste apres) et, s'il accepte, rendre une image
// coherente avec ce qu'il annonce.
static size_t tga_seed(unsigned char *b, size_t cap) {
    static const int types[] = { 1, 2, 3, 9, 10, 11 };
    int type = types[rnd(6)], kind = type & 7, rle = type & 8;
    int bpp = kind == 2 ? (int)(rnd(2) ? 24 + 8 * rnd(2) : 15 + rnd(2)) : kind == 3 ? 8 << rnd(2) : 8;
    int w = 1 + (int)rnd(12), h = 1 + (int)rnd(12), cmlen = kind == 1 ? 1 + (int)rnd(8) : 0;
    memset(b, 0, 18);
    b[0] = (unsigned char)rnd(3);                         // champ d'identification
    b[1] = (unsigned char)(kind == 1); b[2] = (unsigned char)type;
    b[5] = (unsigned char)cmlen; b[7] = 24;
    b[12] = (unsigned char)w; b[14] = (unsigned char)h;
    b[16] = (unsigned char)bpp; b[17] = (unsigned char)(rnd(256) & 0x3F);
    size_t n = 18 + b[0] + (size_t)cmlen * 3, eb = (size_t)(bpp + 7) / 8;
    for (size_t i = 18; i < n; i++) b[i] = (unsigned char)rnd(256);
    for (int k = 0; k < w * h && n + 1 + 4 * eb < cap; ) {
        if (rle) {
            int cnt = 1 + (int)rnd(4), rep = (int)rnd(2);
            b[n++] = (unsigned char)((rep ? 0x80 : 0) | (cnt - 1));
            for (int i = 0; i < (rep ? 1 : cnt); i++) for (size_t j = 0; j < eb; j++) b[n++] = (unsigned char)rnd(256);
            k += cnt;
        } else { for (size_t j = 0; j < eb; j++) b[n++] = (unsigned char)rnd(256); k++; }
    }
    return n;
}

static void inv_tga(void) {
    unsigned char b[1024];
    size_t n = tga_seed(b, 512);
    if (rnd(4)) n = mutate(b, n, sizeof(b));
    const unsigned char *in = guarded_copy(b, n);
    if (!in) return;
    int w = -1, h = -1;
    unsigned char *o = tga_decode(in, n, &w, &h);
    if (o) {
        CHECK(w > 0 && h > 0 && (unsigned long long)w * h <= TGA_MAX_PIXELS);
        volatile unsigned char sink = o[(size_t)w * h * 4 - 1];   // tout le tampon est a nous
        (void)sink;
        free(o);
    }
}

// Disposition du menu : n'importe quelle suite de deplacements, d'ajouts de separateurs et de
// reparations garde chaque entree une fois et une seule, et une barre sans separateur ni sous-menu ;
// l'affichage n'a jamais de separateur en tete, en queue ou double.
static void inv_ctxlayout(void) {
    CtxLayout L;
    ctxl_default(&L);
    for (int k = 0; k < 24; k++) {
        int z = (int)rnd(CZ_COUNT), tz = (int)rnd(CZ_COUNT);
        switch (rnd(5)) {
            case 0: if (L.n[z]) ctxl_move(&L, z, (int)rnd((uint32_t)L.n[z]), tz, (int)rnd((uint32_t)L.n[tz] + 2)); break;
            case 1: ctxl_insert_sep(&L, z, (int)rnd((uint32_t)L.n[z] + 1)); break;
            case 2: if (L.n[z]) ctxl_remove_at(&L, z, (int)rnd((uint32_t)L.n[z])); break;
            case 3: ctxl_set_hidden(&L, (int)rnd(CE_COUNT), (int)rnd(2)); break;
            case 4: if (L.n[z]) L.slot[z][rnd((uint32_t)L.n[z])] = (signed char)((int)rnd(CE_COUNT + 3) - 2);
                    ctxl_normalize(&L); break;
        }
        for (int e = 0; e < CE_COUNT; e++) {
            int c = 0;
            for (int zz = 0; zz < CZ_COUNT; zz++) for (int i = 0; i < L.n[zz]; i++) c += (L.slot[zz][i] == e);
            CHECK(c == 1);
        }
        for (int i = 0; i < L.n[CZ_STRIP]; i++) CHECK(ctxl_strip_ok(L.slot[CZ_STRIP][i]));
        unsigned char pr[CE_COUNT];
        for (int e = 0; e < CE_COUNT; e++) pr[e] = (unsigned char)rnd(2);
        signed char out[CTXL_SLOTS];
        int n = ctxl_resolve(&L, (int)rnd(CZ_COUNT), pr, out, CTXL_SLOTS);
        for (int i = 0; i < n; i++) {
            if (out[i] != CE_SEP) { CHECK(pr[out[i]] && !ctxl_hidden(&L, out[i])); continue; }
            CHECK(i > 0 && i < n - 1 && out[i - 1] != CE_SEP);
        }
    }
}

// Pour retrouver un cas qui ne finit pas : `trace` ecrit l'iteration courante (sans tampon)
// avant chaque extraction, `dump` pose l'entree de l'iteration demandee dans build\.
static FILE *g_trace;
static int   g_dump_iter = -1;

static void dump_case(const char *name, const unsigned char *p, size_t n) {
    char path[260]; snprintf(path, sizeof(path), "build\\fuzz_case.%s", name);
    FILE *f = NULL; fopen_s(&f, path, "wb");
    if (f) { fwrite(p, 1, n, f); fclose(f); printf("cas ecrit : %s (%zu octets)\n", path, n); }
}

static void inv_doctext(int it) {
    unsigned char buf[4096 + 512];
    int which = (int)rnd(2);
    size_t n = g_pdf_seed_n[which];
    memcpy(buf, g_pdf_seed[which], n);
    if (rnd(16)) n = mutate(buf, n, sizeof(buf));   // une fois sur seize, la graine intacte
    size_t out = 0;
    const unsigned char *in = guarded_copy(buf, n);
    CHECK(in != NULL);
    if (!in) return;
    if (g_trace) { fprintf(g_trace, "%d pdf\n", it); fflush(g_trace); }
    if (it == g_dump_iter) dump_case("pdf", buf, n);
    char *t = pdftext_extract(in, n, &out);
    check_text_out(t, out);
    if (n == g_pdf_seed_n[which] && memcmp(buf, g_pdf_seed[which], n) == 0)   // intacte : le texte attendu
        CHECK(t && strcmp(t, which == 0 ? "Bonjour caf\xC3\xA9\ndeux motscolles" : "Bab\nfi") == 0);
    free(t);

    unsigned char xml[1024];
    size_t xn = strlen(g_xml_seed);
    memcpy(xml, g_xml_seed, xn);
    if (rnd(16)) xn = mutate(xml, xn, sizeof(xml));
    in = guarded_copy(xml, xn);
    if (!in) return;
    if (g_trace) { fprintf(g_trace, "%d xml\n", it); fflush(g_trace); }
    if (it == g_dump_iter) dump_case("xml", xml, xn);
    t = officetext_strip((const char *)in, xn, &out);
    check_text_out(t, out);
    free(t);

    // Mail : en-tetes plies et encodes, multipart imbrique, quoted-printable, base64, HTML.
    static const char eml_seed[] =
        "From: =?utf-8?Q?Ren=C3=A9?= <r@x.fr>\r\nTo: a@b.c,\r\n =?iso-8859-1?B?6XTp?= <d@e.f>\r\n"
        "Subject: =?utf-8?B?w6l0w6k=?= ok\r\nDate: Tue, 11 Nov 2026 10:00:00 +0100\r\n"
        "Content-Type: multipart/mixed; boundary=\"XX\"\r\n\r\npre\r\n--XX\r\n"
        "Content-Type: multipart/alternative; boundary=YY\r\n\r\n--YY\r\n"
        "Content-Type: text/plain; charset=iso-8859-1\r\nContent-Transfer-Encoding: quoted-printable\r\n\r\n"
        "Bonjour =E9t=E9=\r\n suite\r\n--YY\r\nContent-Type: text/html; charset=utf-8\r\n\r\n"
        "<p>a&eacute;<br>b &#x20AC;</p><li>c</li><style>x</style>\r\n--YY--\r\n--XX\r\n"
        "Content-Type: application/pdf; name=\"a.pdf\"\r\n"
        "Content-Disposition: attachment; filename*0*=utf-8''r%C3%A9; filename*1=s.pdf\r\n"
        "Content-Transfer-Encoding: base64\r\n\r\nAAECAwQ=\r\n--XX--\r\n";
    unsigned char em[2048];
    size_t en = sizeof(eml_seed) - 1;
    memcpy(em, eml_seed, en);
    if (rnd(16)) en = mutate(em, en, sizeof(em));
    in = guarded_copy(em, en);
    if (!in) return;
    if (g_trace) { fprintf(g_trace, "%d eml\n", it); fflush(g_trace); }
    if (it == g_dump_iter) dump_case("eml", em, en);
    MailDoc md;
    if (mailtext_parse_eml((const char *)in, en, &md)) {
        static const char *const lab[MAIL_LAB_COUNT] = { "De :", "A :", "Cc :", "Date :", "Objet :", "PJ :" };
        t = mailtext_format(&md, lab, &out);
        check_text_out(t, out);
        free(t);
        mailtext_free(&md);
    }
    t = mailtext_html_to_text((const char *)in, en, &out);   // les memes octets, vus comme du HTML
    check_text_out(t, out);
    free(t);
    char *hd = mailtext_decode_header((const char *)in, en < 200 ? en : 200);
    if (hd) { CHECK(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, hd, -1, NULL, 0) > 0); free(hd); }
}

int main(int argc, char **argv) {
    doc_seeds_init();
    uint64_t seed = (argc > 1) ? strtoull(argv[1], NULL, 0) : 0xC0FFEEULL;
    int iters     = (argc > 2) ? atoi(argv[2]) : 200000;
    if (argc > 3 && strcmp(argv[3], "trace") == 0) fopen_s(&g_trace, "build\\fuzz_trace.txt", "w");
    if (argc > 4) g_dump_iter = atoi(argv[4]);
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
        if ((it & 3) == 0) inv_doctext(it);
        inv_tga();                   // documents : un peu moins souvent (cher)
        inv_ctxlayout();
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
