#include "search_match.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>     // NormalizeString, LCMapStringW, GetStringTypeW, MultiByteToWideChar
#include <string.h>      // strstr, strlen
#include <stdio.h>       // snprintf (cache de requete de smatch_find_range)

#pragma comment(lib, "Normaliz.lib")   // NormalizeString

// Coeur du repli, depuis de l'UTF-16 : NFKD -> minuscule -> suppression des diacritiques
// -> UTF-8. Partage par smatch_fold (UTF-8) et smatch_fold_w (UTF-16).
static int fold_wide(const wchar_t *w, char *out, int out_cap) {
    if (out_cap <= 0) return 0;
    out[0] = 0;
    if (!w || !w[0]) return 0;

    // Voie CHAUDE : nom ASCII -> aucun accent ni ligature, le repli = simple minuscule.
    // On evite les 3 appels NLS (NormalizeString + LCMapStringW + GetStringTypeW), ce qui
    // compte enormement quand on pre-replie CHAQUE fichier pendant le parcours de C:\ (la
    // grande majorite des noms sont ASCII). Resultat identique a la voie NLS pour l'ASCII.
    int ascii = 1;
    for (const wchar_t *p = w; *p; p++) if (*p >= 0x80) { ascii = 0; break; }
    if (ascii) {
        int i = 0;
        for (const wchar_t *p = w; *p && i < out_cap - 1; p++) {
            wchar_t c = *p;
            out[i++] = (char)((c >= L'A' && c <= L'Z') ? c + 32 : (char)c);
        }
        out[i] = 0;
        return i;
    }

    // 1) Decomposition NFKD : detache les accents, eclate les ligatures (ﬁ -> fi).
    wchar_t dec[1024];
    int dl = NormalizeString(NormalizationKD, w, -1, dec, 1024);
    if (dl <= 0) {                                   // echec -> on garde la forme d'origine
        int i = 0; for (; w[i] && i < 1023; i++) dec[i] = w[i]; dec[i] = 0;
    }

    // 2) Minuscule, locale INVARIANTE (reproductible, pas de surprise type Turc).
    wchar_t low[1024];
    int ll = LCMapStringW(LOCALE_INVARIANT, LCMAP_LOWERCASE, dec, -1, low, 1024);
    if (ll <= 0) { int i = 0; for (; dec[i] && i < 1023; i++) low[i] = dec[i]; low[i] = 0; }

    // 3) Retire les marques NON-ESPACANTES (= les diacritiques detaches a l'etape 1).
    int n = (int)wcslen(low);
    if (n > 1024) n = 1024;
    WORD ct[1024];
    if (n > 0 && GetStringTypeW(CT_CTYPE3, low, n, ct)) {
        int cn = 0;
        for (int i = 0; i < n; i++) if (!(ct[i] & C3_NONSPACING)) low[cn++] = low[i];
        low[cn] = 0;
    }

    // 4) UTF-16 -> UTF-8.
    int nb = WideCharToMultiByte(CP_UTF8, 0, low, -1, out, out_cap, NULL, NULL);
    if (nb <= 0) { out[0] = 0; return 0; }
    return nb - 1;
}

// Replie une chaine UTF-8 en forme de comparaison (minuscule, sans diacritiques).
int smatch_fold(const char *utf8, char *out, int out_cap) {
    if (out_cap <= 0) return 0;
    out[0] = 0;
    if (!utf8 || !utf8[0]) return 0;
    // UTF-8 -> UTF-16. Les noms de fichiers tiennent largement sous 300 wchar.
    wchar_t w[300];
    int wl = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, w, 300);
    if (wl <= 0) {                                   // trop long / invalide -> tronque proprement
        wl = MultiByteToWideChar(CP_UTF8, 0, utf8, 299, w, 300);
        if (wl <= 0) { w[0] = 0; } else w[wl < 300 ? wl : 299] = 0;
    }
    return fold_wide(w, out, out_cap);
}

int smatch_fold_w(const wchar_t *w16, char *out, int out_cap) {
    return fold_wide(w16, out, out_cap);
}

int smatch_test_folded(const SMatchNeedle *q, const char *folded_name) {
    if (q->empty) return 1;
    if (!folded_name) return 0;
    return strstr(folded_name, q->folded) != NULL;
}

void smatch_prepare(SMatchNeedle *q, const char *query) {
    q->empty = (query == NULL || query[0] == 0);
    q->folded[0] = 0;
    if (!q->empty) smatch_fold(query, q->folded, sizeof(q->folded));
}

int smatch_test(const SMatchNeedle *q, const char *name) {
    if (q->empty) return 1;
    if (!name || !name[0]) return 0;

    // Voie CHAUDE : nom ASCII -> aucun accent, repli = simple minuscule (zero appel systeme).
    int ascii = 1;
    for (const unsigned char *p = (const unsigned char *)name; *p; p++)
        if (*p >= 0x80) { ascii = 0; break; }

    if (ascii) {
        char low[512];
        int i = 0;
        for (; name[i] && i < 511; i++) {
            char c = name[i];
            low[i] = (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
        }
        low[i] = 0;
        return strstr(low, q->folded) != NULL;
    }

    // Nom non-ASCII : repli complet (NLS) puis sous-chaine sur les formes repliees.
    char hf[1024];
    smatch_fold(name, hf, sizeof(hf));
    return strstr(hf, q->folded) != NULL;
}

int smatch(const char *name, const char *query) {
    SMatchNeedle q;
    smatch_prepare(&q, query);
    return smatch_test(&q, name);
}

// Plage d'octets du match dans le nom ORIGINAL (pour surligner les lettres a l'ecran).
// Le repli global (smatch_fold) perd la correspondance des offsets (NFKD eclate les
// ligatures, la suppression des diacritiques contracte) -> ici on replie CODEPOINT PAR
// CODEPOINT en notant, pour chaque octet replie, le codepoint source. La normalisation
// par codepoint suffit : le re-ordonnancement canonique ne deplace que des marques
// non-espacantes... qu'on supprime de toute facon.
int smatch_fold_map(const char *s, int len, char *out, int out_cap, int *src0, int *src1) {
    int fn = 0;
    if (!s || !out || out_cap <= 0) return 0;
    const unsigned char *u = (const unsigned char *)s;
    int i = 0;
    while (i < len && u[i]) {
        int cl = 1;                                    // longueur UTF-8 du codepoint
        unsigned b = u[i];
        if      ((b & 0xE0) == 0xC0) cl = 2;
        else if ((b & 0xF0) == 0xE0) cl = 3;
        else if ((b & 0xF8) == 0xF0) cl = 4;
        for (int k = 1; k < cl; k++) if (i + k >= len || !u[i + k]) { cl = k; break; }   // tronque -> robuste

        wchar_t w16[8];
        int wl = MultiByteToWideChar(CP_UTF8, 0, s + i, cl, w16, 4);
        char cf[64];
        int cfl = 0;
        if (wl > 0) { w16[wl] = 0; cfl = fold_wide(w16, cf, sizeof(cf)); }
        for (int k = 0; k < cfl && fn < out_cap - 1; k++) {   // 0 octet si pur diacritique (supprime)
            out[fn] = cf[k];
            src0[fn] = i;
            src1[fn] = i + cl;
            fn++;
        }
        i += cl;
    }
    out[fn] = 0;
    return fn;
}

int smatch_find_range(const char *name, const char *query, int *lo, int *hi) {
    if (!name || !name[0] || !query || !query[0]) return 0;

    // Cache de la requete repliee : l'affichage rappelle cette fonction en rafale avec la
    // MEME requete (une par ligne visible, chaque frame). Thread UI uniquement.
    static char s_q[256] = "", s_qf[512] = "";
    if (strcmp(query, s_q) != 0) {
        snprintf(s_q, sizeof(s_q), "%s", query);
        if (smatch_fold(query, s_qf, sizeof(s_qf)) <= 0) { s_qf[0] = 0; }
    }
    if (!s_qf[0]) return 0;
    int qlen = (int)strlen(s_qf);

    // Voie CHAUDE : nom ASCII -> le repli octet a octet PRESERVE les offsets.
    int ascii = 1;
    for (const unsigned char *p = (const unsigned char *)name; *p; p++)
        if (*p >= 0x80) { ascii = 0; break; }
    if (ascii) {
        char low[512];
        int i = 0;
        for (; name[i] && i < 511; i++) {
            char c = name[i];
            low[i] = (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
        }
        low[i] = 0;
        const char *m = strstr(low, s_qf);
        if (!m) return 0;
        *lo = (int)(m - low);
        *hi = *lo + qlen;
        return 1;
    }

    // Nom non-ASCII : repli codepoint par codepoint + carte octet replie -> codepoint source.
    char fold[1024];
    int  src0[1024], src1[1024];   // par octet replie : [debut, fin) du codepoint d'origine
    int  fn = smatch_fold_map(name, (int)strlen(name), fold, 1024, src0, src1);

    const char *m = strstr(fold, s_qf);
    if (!m) return 0;
    int f0 = (int)(m - fold);
    int f1 = f0 + qlen - 1;                            // dernier octet replie du match
    if (f1 >= fn) f1 = fn - 1;
    *lo = src0[f0];
    *hi = src1[f1];
    return 1;
}
