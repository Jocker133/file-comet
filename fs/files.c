#include "files.h"
#include "i18n.h"
#include "unc.h"        // unc_is_server
#include "neterr.h"     // cause d'un echec reseau (files_diagnose n'a pas a la reverifier)

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winnetwk.h>   // WNetOpenEnumW / WNetEnumResourceW (enfants d'un serveur)
#include <shellapi.h>   // SHGetFileInfoW, SHGFI_TYPENAME (nom de type convivial Windows)

#pragma comment(lib, "mpr.lib")
#include <stdio.h>
#include <stdlib.h>   // qsort
#include <string.h>   // strlen, strrchr

// Comparaison de noms UTF-8 selon la langue de l'utilisateur (accents bien classes,
// insensible a la casse, nombres par valeur : cf. FILES_NAME_COLLATE). On convertit en UTF-16
// pour CompareStringW.
static int name_cmp(const char *a, const char *b) {
    wchar_t wa[768], wb[768];
    MultiByteToWideChar(CP_UTF8, 0, a, -1, wa, 768);
    MultiByteToWideChar(CP_UTF8, 0, b, -1, wb, 768);
    int r = CompareStringW(LOCALE_USER_DEFAULT, FILES_NAME_COLLATE, wa, -1, wb, -1);
    return r - 2;   // CSTR_LESS_THAN=1 -> -1, EQUAL=2 -> 0, GREATER=3 -> 1
}

const char *files_extension(const char *name) {
    // FileEntry.name est un POINTEUR vers l'arene de chaines, pas un tableau : rien ne
    // garantit structurellement qu'il soit pose. Un analyseur de nom qui dereference sans
    // verifier est la forme exacte d'un plantage observe ailleurs -- une comparaison sur le
    // premier caractere d'une chaine nulle. La garde coute un test, et remplace un crash par
    // un resultat vide.
    if (!name) return "";
    const char *dot = NULL;
    for (const char *p = name; *p; p++) if (*p == '.') dot = p;
    if (!dot || dot == name) return "";   // aucune extension (ou nom commencant par '.')
    return dot + 1;
}

// --- Noms de type CONVIVIAUX Windows ("Document texte", "Microsoft Edge PDF Document"...) ---
// On demande au shell (SHGetFileInfoW + SHGFI_TYPENAME) le libelle qu'il
// affiche dans l'Explorateur. SHGFI_USEFILEATTRIBUTES = on passe un chemin FICTIF + des
// attributs (aucun acces disque). On met en cache par extension (cle ".txt" / "\\dir" /
// "\\file") : ~1 appel shell par type distinct. Thread UI uniquement (rendu + tri + popup),
// donc pas de verrou. Le libelle suit la langue de l'OS (comme l'Explorateur).
typedef struct { char key[24]; char name[80]; } TypeNameEntry;
static TypeNameEntry g_tn_cache[256];
static int           g_tn_cache_n = 0;

static const char *typename_lookup(const char *key, const wchar_t *fake, DWORD attr) {
    for (int i = 0; i < g_tn_cache_n; i++)
        if (strcmp(g_tn_cache[i].key, key) == 0) return g_tn_cache[i].name;
    char nm[80] = "";
    SHFILEINFOW sfi = {0};
    if (SHGetFileInfoW(fake, attr, &sfi, sizeof(sfi), SHGFI_USEFILEATTRIBUTES | SHGFI_TYPENAME))
        WideCharToMultiByte(CP_UTF8, 0, sfi.szTypeName, -1, nm, (int)sizeof(nm), NULL, NULL);
    if (g_tn_cache_n < 256) {
        snprintf(g_tn_cache[g_tn_cache_n].key,  sizeof(g_tn_cache[0].key),  "%s", key);
        snprintf(g_tn_cache[g_tn_cache_n].name, sizeof(g_tn_cache[0].name), "%s", nm);
        return g_tn_cache[g_tn_cache_n++].name;
    }
    static char tmp[80]; snprintf(tmp, sizeof(tmp), "%s", nm); return tmp;   // cache plein
}

int files_path_chain(const char *dir, char (*out)[1024], int max) {
    char d[1024];
    snprintf(d, sizeof(d), "%s", dir);
    int len = (int)strlen(d);
    int root_end;   // fin de la racine dans d (exclue)
    if (len >= 2 && d[1] == ':' && ((d[0] >= 'A' && d[0] <= 'Z') || (d[0] >= 'a' && d[0] <= 'z'))) {
        root_end = 2;
    } else if (len > 2 && d[0] == '\\' && d[1] == '\\') {   // \\serveur\partage
        int k = 2, seps = 0;
        while (k < len && seps < 2) { if (d[k] == '\\') seps++; if (seps < 2) k++; }
        root_end = k;
        if (root_end <= 2 || seps < 1) return 0;
    } else {
        return 0;
    }
    while (len > root_end && d[len - 1] == '\\') d[--len] = 0;   // pas de "\" final
    // Les bornes : la racine, puis chaque "\" qui suit, puis la fin.
    int ends[256], n = 0;
    ends[n++] = root_end;
    for (int k = root_end + 1; k < len && n < 255; k++) if (d[k] == '\\') ends[n++] = k;
    if (len > root_end) ends[n++] = len;
    int first = n > max ? n - max : 0, w = 0;
    for (int i = first; i < n; i++, w++) {
        int e = ends[i];
        if (i == 0 && d[1] == ':') snprintf(out[w], 1024, "%c:\\", d[0]);   // "C:" -> "C:\"
        else                       snprintf(out[w], 1024, "%.*s", e, d);
    }
    return w;
}

void files_type_label(const FileEntry *e, char *out, int out_size) {
    const char *label;
    if (e->is_dir) {
        label = typename_lookup("\\dir", L"folder", FILE_ATTRIBUTE_DIRECTORY);
    } else {
        const char *ext = files_extension(e->name);
        if (ext[0] == 0) {
            label = typename_lookup("\\file", L"x", FILE_ATTRIBUTE_NORMAL);
        } else {
            char key[24];
            snprintf(key, sizeof(key), ".%s", ext);
            for (char *c = key; *c; c++) if (*c >= 'A' && *c <= 'Z') *c += 32;   // ".TXT" -> ".txt"
            wchar_t fake[40];
            fake[0] = L'x';
            if (MultiByteToWideChar(CP_UTF8, 0, key, -1, fake + 1, 38) <= 0) fake[1] = 0;  // "x.txt"
            label = typename_lookup(key, fake, FILE_ATTRIBUTE_NORMAL);
        }
    }
    if (label[0]) { snprintf(out, (size_t)out_size, "%s", label); return; }
    // Repli si le shell n'a rien renvoye : ancien comportement (extension / "Dossier" / "Fichier").
    if (e->is_dir) { snprintf(out, (size_t)out_size, "%s", tr(STR_TYPE_FOLDER)); return; }
    const char *ext = files_extension(e->name);
    if (ext[0] == 0) snprintf(out, (size_t)out_size, "%s", tr(STR_TYPE_FILE));
    else             snprintf(out, (size_t)out_size, "%s", ext);
}

// Contexte de tri, passe au comparateur par qsort_s. Plus de statics : le tri d'un listing tourne
// aussi sur le fil qui l'a lu (cf. scan_work), en meme temps que d'autres tris sur le fil de
// l'interface -- des variables partagees s'y melangeraient.
typedef struct SortCtx {
    const FileList *list;
    SortCol         key;
    int             desc;
    int             dirorder;   // 0=dossiers d'abord (defaut), 1=en dernier, 2=melanges
    unsigned char  *sk_blob;    // tri par nom : toutes les cles concatenees
    size_t         *sk_off;     // ...offset de la cle, par index d'entree
    int            *sk_len;     // ...longueur de la cle, par index d'entree
    const unsigned char *const *pk;   // tri par cles deja calculees (recherche)
} SortCtx;

// Ordre des dossiers des tris du fil de l'interface (les appelants le posent juste avant).
static int g_sort_dirorder;

void files_set_dir_order(int order) { g_sort_dirorder = order; }

int files_dir_order_for(SortCol col, int desc) {
    if (col == SORT_DATE || col == SORT_DATECREATED || col == SORT_DATEACCESSED) return 2;
    return desc ? 1 : 0;
}

// Regroupement dossiers/fichiers : renvoie l'ordre relatif (-1/+1), ou 0 si aucune
// separation (meme nature, ou mode "melanges") -> on enchaine alors sur la colonne.
static inline int dir_group(const SortCtx *s, int adir, int bdir) {
    if (s->dirorder == 2 || adir == bdir) return 0;
    if (s->dirorder == 1) return adir ? 1 : -1;   // dossiers en dernier
    return adir ? -1 : 1;                         // dossiers d'abord
}

static int cmp_u64(unsigned long long x, unsigned long long y) {
    return (x < y) ? -1 : (x > y) ? 1 : 0;
}

static int __cdecl index_cmp(void *ctx, const void *pa, const void *pb) {
    const SortCtx *s = (const SortCtx *)ctx;
    const FileEntry *a = &s->list->entries[*(const int *)pa];
    const FileEntry *b = &s->list->entries[*(const int *)pb];
    { int dg = dir_group(s, a->is_dir, b->is_dir); if (dg) return dg; }   // regroupement dossiers/fichiers

    int c = 0;
    switch (s->key) {
        case SORT_NAME: c = name_cmp(a->name, b->name); break;
        case SORT_TYPE: {
            char ta[80], tb[80];
            files_type_label(a, ta, sizeof(ta));   // tri par nom de type convivial (cache)
            files_type_label(b, tb, sizeof(tb));
            c = name_cmp(ta, tb);
            if (c == 0) c = name_cmp(a->name, b->name);
            break;
        }
        case SORT_DATE:         c = cmp_u64(a->mtime, b->mtime); break;
        case SORT_DATECREATED:  c = cmp_u64(a->ctime, b->ctime); break;
        case SORT_DATEACCESSED: c = cmp_u64(a->atime, b->atime); break;
        case SORT_SIZE:         c = cmp_u64(a->size,  b->size ); break;
    }
    // Departage par NOM des ex aequo : sans ca, qsort n'etant pas stable, deux entrees de meme
    // valeur sortaient dans un ordre arbitraire. C'est tres visible sur "Accede le", ou Windows
    // donne la MEME date a presque tout : la liste paraissait melangee au hasard.
    if (c == 0 && s->key != SORT_NAME) c = name_cmp(a->name, b->name);
    return s->desc ? -c : c;
}

// --- Tri par nom : par CLES ---
// On precalcule une CLE DE TRI binaire par entree (LCMapStringW/LCMAP_SORTKEY), puis on
// compare par memcmp : n appels NLS au lieu de ~n log n (CompareStringW a chaque comparaison).
// Mesure, nombres compares par valeur : 1,7 ms contre 3,9 sur les 4969 noms de System32,
// 46 ms contre 210 sur 100 000 noms -- plus rapide, meme, qu'une comparaison naturelle ecrite
// a la main en ASCII (2,5 et 150 ms). D'ou les cles pour TOUTE liste, sans seuil de taille.
static int __cdecl sortkey_cmp(void *ctx, const void *pa, const void *pb) {
    const SortCtx *s = (const SortCtx *)ctx;
    int ia = *(const int *)pa, ib = *(const int *)pb;
    const FileEntry *a = &s->list->entries[ia];
    const FileEntry *b = &s->list->entries[ib];
    { int dg = dir_group(s, a->is_dir, b->is_dir); if (dg) return dg; }   // regroupement dossiers/fichiers
    int la = s->sk_len[ia], lb = s->sk_len[ib];
    int m = la < lb ? la : lb;
    int c = memcmp(s->sk_blob + s->sk_off[ia], s->sk_blob + s->sk_off[ib], (size_t)m);
    if (c == 0) c = la - lb;
    return s->desc ? -c : c;
}

// Tri par nom via cles precalculees. Renvoie 1 si OK, 0 si echec d'allocation (-> fallback).
// `keep` (ou NULL) : les cles sont recopiees dans cette arene et decrites dans *kept, pour qu'un
// changement ulterieur du listing n'ait a calculer que celles des noms nouveaux.
static int sort_by_name_keys(SortCtx *s, int *indices, int count, Arena *keep, FileSortKeys *kept) {
    const FileList *list = s->list;
    s->sk_off = (size_t *)malloc((size_t)list->count * sizeof(size_t));
    s->sk_len = (int *)   malloc((size_t)list->count * sizeof(int));
    size_t cap = (size_t)count * 48 + 64, pos = 0;
    s->sk_blob = (unsigned char *)malloc(cap);
    if (!s->sk_off || !s->sk_len || !s->sk_blob) {
        free(s->sk_off); free(s->sk_len); free(s->sk_blob);
        return 0;
    }
    wchar_t wname[768];
    for (int k = 0; k < count; k++) {
        int i = indices[k];
        if (MultiByteToWideChar(CP_UTF8, 0, list->entries[i].name, -1, wname, 768) <= 0)
            wname[0] = 0;
        // cchDest=0 -> nombre d'OCTETS requis pour la cle (SORTKEY ecrit des octets).
        int klen = LCMapStringW(LOCALE_USER_DEFAULT, LCMAP_SORTKEY | FILES_NAME_COLLATE, wname, -1, NULL, 0);
        int ok = klen > 0;
        if (!ok) klen = 1;
        if (pos + (size_t)klen > cap) {
            size_t ncap = cap * 2;
            while (pos + (size_t)klen > ncap) ncap *= 2;
            unsigned char *nb = (unsigned char *)realloc(s->sk_blob, ncap);
            if (!nb) { free(s->sk_blob); free(s->sk_off); free(s->sk_len); return 0; }
            s->sk_blob = nb; cap = ncap;
        }
        if (ok) LCMapStringW(LOCALE_USER_DEFAULT, LCMAP_SORTKEY | FILES_NAME_COLLATE, wname, -1,
                             (wchar_t *)(s->sk_blob + pos), klen);
        else    s->sk_blob[pos] = 0;   // sans cle : un octet nul, toujours le meme
        s->sk_off[i] = pos; s->sk_len[i] = klen; pos += (size_t)klen;
    }
    qsort_s(indices, (size_t)count, sizeof(int), sortkey_cmp, s);
    if (keep && kept) {   // recopie dans l'arene du listing (indexee par entree, comme ici)
        int n = list->count;
        unsigned char *b = (unsigned char *)arena_push(keep, pos > 0 ? pos : 1, 1);
        size_t *o = arena_push_array(keep, size_t, n > 0 ? n : 1);
        int    *l = arena_push_array(keep, int, n > 0 ? n : 1);
        memcpy(b, s->sk_blob, pos);
        memset(l, 0, sizeof(int) * (size_t)(n > 0 ? n : 1));
        memset(o, 0, sizeof(size_t) * (size_t)(n > 0 ? n : 1));
        for (int k = 0; k < count; k++) { int i = indices[k]; o[i] = s->sk_off[i]; l[i] = s->sk_len[i]; }
        kept->blob = b; kept->off = o; kept->len = l; kept->count = n;
    }
    free(s->sk_blob); free(s->sk_off); free(s->sk_len);
    return 1;
}

void files_sort_indices_ex(const FileList *list, int *indices, int count, SortCol col, int desc,
                           int dirorder) {
    SortCtx s;
    memset(&s, 0, sizeof(s));
    s.list = list; s.key = col; s.desc = desc; s.dirorder = dirorder;
    // Par nom : les cles, quelle que soit la taille. La comparaison directe (index_cmp) ne sert
    // plus qu'en repli si l'allocation des cles echoue, et a departager les ex aequo des autres
    // colonnes.
    if (col == SORT_NAME && count > 1 && sort_by_name_keys(&s, indices, count, NULL, NULL))
        return;
    qsort_s(indices, (size_t)count, sizeof(int), index_cmp, &s);
}

int files_sort_indices_keep(const FileList *list, int *indices, int count, SortCol col, int desc,
                            int dirorder, Arena *keep, FileSortKeys *kept) {
    memset(kept, 0, sizeof(*kept));
    if (col != SORT_NAME) { files_sort_indices_ex(list, indices, count, col, desc, dirorder); return 1; }
    SortCtx s;
    memset(&s, 0, sizeof(s));
    s.list = list; s.key = col; s.desc = desc; s.dirorder = dirorder;
    if (count > 0 && sort_by_name_keys(&s, indices, count, keep, kept)) return 1;
    files_sort_indices_ex(list, indices, count, col, desc, dirorder);   // repli : trie, sans cles
    return count == 0;
}

// Cle de tri d'UN nom (memes drapeaux que le tri). `dst` NULL : rend la taille requise.
static int name_sortkey(const char *name, unsigned char *dst, int cap) {
    wchar_t w[768];
    if (MultiByteToWideChar(CP_UTF8, 0, name, -1, w, 768) <= 0) w[0] = 0;
    return LCMapStringW(LOCALE_USER_DEFAULT, LCMAP_SORTKEY | FILES_NAME_COLLATE, w, -1,
                        (wchar_t *)dst, dst ? cap : 0);
}

int files_keys_extend(FileSortKeys *out, Arena *a, const FileList *nl, const int *old_of_new,
                      const FileSortKeys *old) {
    memset(out, 0, sizeof(*out));
    int n = nl->count;
    int    *len = arena_push_array(a, int, n > 0 ? n : 1);
    size_t *off = arena_push_array(a, size_t, n > 0 ? n : 1);
    size_t total = 0;
    for (int i = 0; i < n; i++) {
        int o = old_of_new[i];
        if (o >= 0) { if (!old || o >= old->count) return 0; len[i] = old->len[o]; }
        else { int k = name_sortkey(nl->entries[i].name, NULL, 0); len[i] = k > 0 ? k : 1; }
        total += (size_t)len[i];
    }
    unsigned char *blob = (unsigned char *)arena_push(a, total > 0 ? total : 1, 1);
    size_t pos = 0;
    for (int i = 0; i < n; i++) {
        int o = old_of_new[i];
        off[i] = pos;
        if (o >= 0) memcpy(blob + pos, old->blob + old->off[o], (size_t)len[i]);
        else if (name_sortkey(nl->entries[i].name, blob + pos, len[i]) <= 0) blob[pos] = 0;
        pos += (size_t)len[i];
    }
    out->blob = blob; out->off = off; out->len = len; out->count = n;
    return 1;
}

int files_order_merge(const FileList *list, const int *order, int n, int *add, int k,
                      SortCol col, int desc, int dirorder, const FileSortKeys *keys, int *out) {
    SortCtx s;
    memset(&s, 0, sizeof(s));
    s.list = list; s.key = col; s.desc = desc; s.dirorder = dirorder;
    int (__cdecl *cmp)(void *, const void *, const void *) = index_cmp;
    if (col == SORT_NAME) {
        if (!keys || keys->count != list->count) return 0;
        s.sk_blob = (unsigned char *)keys->blob; s.sk_off = (size_t *)keys->off; s.sk_len = (int *)keys->len;
        cmp = sortkey_cmp;
    }
    if (k > 1) qsort_s(add, (size_t)k, sizeof(int), cmp, &s);
    // Fusion : a egalite, l'element deja place passe d'abord. L'ordre est total (le nom departage
    // tout, et deux noms identiques ne cohabitent pas dans un dossier) : le resultat est celui
    // qu'aurait donne un tri complet.
    int i = 0, j = 0, w = 0;
    while (i < n && j < k) {
        if (cmp(&s, &order[i], &add[j]) <= 0) out[w++] = order[i++];
        else                                  out[w++] = add[j++];
    }
    while (i < n) out[w++] = order[i++];
    while (j < k) out[w++] = add[j++];
    return 1;
}

void files_sort_indices(const FileList *list, int *indices, int count, SortCol col, int desc) {
    files_sort_indices_ex(list, indices, count, col, desc, g_sort_dirorder);
}

// Tri par cles DEJA calculees : aucune construction ici (juste des memcmp) -> instantane,
// utilise pour la recherche dont les cles sont baties au fil de l'eau (pas de gel a la fin).
static int __cdecl prekey_cmp(void *ctx, const void *pa, const void *pb) {
    const SortCtx *s = (const SortCtx *)ctx;
    int ia = *(const int *)pa, ib = *(const int *)pb;
    const FileEntry *a = &s->list->entries[ia];
    const FileEntry *b = &s->list->entries[ib];
    { int dg = dir_group(s, a->is_dir, b->is_dir); if (dg) return dg; }   // regroupement dossiers/fichiers
    const unsigned char *ra = s->pk[ia], *rb = s->pk[ib];
    int la, lb;
    memcpy(&la, ra, sizeof(int));
    memcpy(&lb, rb, sizeof(int));
    int m = la < lb ? la : lb;
    int c = memcmp(ra + sizeof(int), rb + sizeof(int), (size_t)m);
    if (c == 0) c = la - lb;
    return s->desc ? -c : c;
}

void files_sort_prekeyed(const FileList *list, int *indices, int count, int desc,
                         const unsigned char *const *keyp) {
    SortCtx s;
    memset(&s, 0, sizeof(s));
    s.list = list; s.desc = desc; s.dirorder = g_sort_dirorder; s.pk = keyp;
    qsort_s(indices, (size_t)count, sizeof(int), prekey_cmp, &s);
}

void files_format_time(unsigned long long filetime, char *out, int out_size) {
    if (filetime == 0) { snprintf(out, (size_t)out_size, " "); return; }
    FILETIME ft;
    ft.dwLowDateTime  = (DWORD)(filetime & 0xFFFFFFFFu);
    ft.dwHighDateTime = (DWORD)(filetime >> 32);
    FILETIME local;
    SYSTEMTIME st;
    if (!FileTimeToLocalFileTime(&ft, &local) || !FileTimeToSystemTime(&local, &st)) {
        snprintf(out, (size_t)out_size, " ");
        return;
    }
    // Format des REGLAGES SYSTEME (date courte + heure sans secondes), comme l'Explorateur.
    // (Bug corrige : jj/mm/aaaa hh:mm code en dur, faux hors locale FR.)
    wchar_t wd[64], wt[64];
    if (GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, &st, NULL, wd, 64, NULL) > 0 &&
        GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS,  &st, NULL, wt, 64) > 0) {
        char d8[96], t8[96];
        if (WideCharToMultiByte(CP_UTF8, 0, wd, -1, d8, sizeof(d8), NULL, NULL) > 0 &&
            WideCharToMultiByte(CP_UTF8, 0, wt, -1, t8, sizeof(t8), NULL, NULL) > 0) {
            snprintf(out, (size_t)out_size, "%s %s", d8, t8);
            return;
        }
    }
    snprintf(out, (size_t)out_size, "%02d/%02d/%04d %02d:%02d",   // repli : ancien format fixe
             st.wDay, st.wMonth, st.wYear, st.wHour, st.wMinute);
}

// La date seule, au format court du systeme : la forme repliee d'une colonne de date trop
// etroite pour l'heure.
void files_format_date(unsigned long long filetime, char *out, int out_size) {
    if (filetime == 0) { snprintf(out, (size_t)out_size, " "); return; }
    FILETIME ft, local;
    SYSTEMTIME st;
    ft.dwLowDateTime  = (DWORD)(filetime & 0xFFFFFFFFu);
    ft.dwHighDateTime = (DWORD)(filetime >> 32);
    if (!FileTimeToLocalFileTime(&ft, &local) || !FileTimeToSystemTime(&local, &st)) {
        snprintf(out, (size_t)out_size, " ");
        return;
    }
    wchar_t wd[64];
    if (GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, &st, NULL, wd, 64, NULL) > 0 &&
        WideCharToMultiByte(CP_UTF8, 0, wd, -1, out, out_size, NULL, NULL) > 0)
        return;
    snprintf(out, (size_t)out_size, "%02d/%02d/%04d", st.wDay, st.wMonth, st.wYear);
}

void files_format_size(unsigned long long bytes, char *out, int out_size) {
    const char *units[] = { "B", "kB", "MB", "GB", "TB" };
    if (bytes < 1024ULL) {
        snprintf(out, (size_t)out_size, "%llu B", bytes);
        return;
    }
    double v = (double)bytes;
    int u = 0;
    while (v >= 1024.0 && u < 4) { v /= 1024.0; u++; }
    snprintf(out, (size_t)out_size, "%.1f %s", v, units[u]);
}

void files_format_size_short(unsigned long long bytes, char *out, int out_size) {
    const char *units[] = { "B", "kB", "MB", "GB", "TB" };
    double v = (double)bytes;
    int u = 0;
    while (v >= 1024.0 && u < 4) { v /= 1024.0; u++; }
    // Arrondi a l'entier : 1023,6 kB deviendrait "1024kB", on passe alors a l'unite suivante.
    if (v >= 1023.5 && u < 4) { v /= 1024.0; u++; }
    snprintf(out, (size_t)out_size, "%.0f%s", v, units[u]);
}

void files_format_count(unsigned n, char *out, int out_size) {
    size_t cap = (size_t)out_size;
    // Troncature (pas d'arrondi) ; une decimale tant que l'unite est < 10.
    if (n < 1000u)             snprintf(out, cap, "%u", n);
    else if (n < 1000000u) {
        if (n < 10000u)        snprintf(out, cap, "%u.%uK", n / 1000u, (n / 100u) % 10u);
        else                   snprintf(out, cap, "%uK", n / 1000u);
    } else if (n < 1000000000u) {
        if (n < 10000000u)     snprintf(out, cap, "%u.%uM", n / 1000000u, (n / 100000u) % 10u);
        else                   snprintf(out, cap, "%uM", n / 1000000u);
    } else {
        snprintf(out, cap, "%u.%uG", n / 1000000000u, (n / 100000000u) % 10u);
    }
}

// Copie directe plutot que snprintf : appelee deux fois par element a chaque aplatissement de la
// liste, elle en etait le poste principal sur un gros dossier. Meme resultat, troncature comprise
// (au plus out_size - 1 octets, toujours termine).
void files_path_join(char *out, int out_size, const char *dir, const char *name) {
    if (out_size <= 0) return;
    size_t cap = (size_t)out_size - 1, pos = 0;
    size_t dl = strlen(dir), nl = strlen(name);
    size_t c = dl < cap ? dl : cap;
    memcpy(out, dir, c); pos = c;
    if (!(dl > 0 && dir[dl - 1] == '\\') && pos < cap) out[pos++] = '\\';
    c = nl < cap - pos ? nl : cap - pos;
    memcpy(out + pos, name, c); pos += c;
    out[pos] = 0;
}

void files_path_normalize(const char *in, char *out, int cap) {
    if (cap <= 0) return;
    out[0] = 0;
    if (!in) return;
    if ((in[0] == ':' && in[1] == ':') ||
        (in[0] == '\\' && in[1] == '\\' && in[2] == '?' && in[3] == '\\')) {
        snprintf(out, (size_t)cap, "%s", in);
        return;
    }
    int n = 0;
    for (const char *p = in; *p && n < cap - 1; p++) {
        char c = (*p == '/') ? '\\' : *p;
        if (c == '\\' && n > 0 && out[n - 1] == '\\' && n > 1) continue;   // double (sauf "\\" de tete)
        out[n++] = c;
    }
    out[n] = 0;
    if (n == 2 && out[1] == ':' && n < cap - 1) { out[n++] = '\\'; out[n] = 0; }   // "C:" -> "C:\"
    while (n > 3 && out[n - 1] == '\\') out[--n] = 0;   // pas de '\' final (racine "C:\" gardee)
}

void files_path_up(char *path) {
    if (!path) return;   // meme raison que files_extension : strrchr(NULL) est indefini
    char *last = strrchr(path, '\\');
    if (!last) return;
    // Un serveur seul ("\\serveur") n'a pas de parent. Sans cette garde, le dernier antislash
    // trouve etait le second des deux de tete, et le "parent" devenait "\" -- la racine du
    // lecteur COURANT. Elle existe : le serveur passait alors pour un dossier supprime.
    if (path[0] == '\\' && path[1] == '\\' && last <= path + 1) return;
    if (last == path + 2) last[1] = '\0';   // "C:\..." -> garde "C:\"
    else                  *last   = '\0';
}

// --- Noms que le shell ne sait pas DESIGNER --------------------------------------------------
// Le parseur de chemins du shell replie les espaces et les points de FIN avant de resoudre : un
// element dont le nom se termine ainsi lui est litteralement inatteignable
// (SHParseDisplayName et SHCreateItemFromParsingName rendent 0x80070002 dessus). Toute action
// qui passe par lui -- suppression, copie, deplacement, glisser sortant, menu contextuel,
// proprietes -- ecarte donc l'element. L'API FICHIER, elle, les manipule sans broncher : c'est
// par la que passe notre renommage, et c'est la sortie qu'on propose a l'utilisateur.
//
// La regle porte sur le DERNIER segment seulement : mesure faite, "C:\sub \fichier.txt" se
// resout, alors que le dossier "C:\sub " lui-meme echoue. Un parent malade n'empeche pas
// d'atteindre ses enfants.
//
// Fonction PURE (aucun acces disque) : elle decide avant l'operation, sans payer un aller-retour
// COM par element -- sur une suppression de dix mille fichiers, ce serait le prix du dixieme.
static int name_hostile_end(unsigned last) { return last == ' ' || last == '.'; }

int files_name_shell_hostile(const char *path) {
    if (!path || !path[0]) return 0;
    int n = (int)strlen(path);
    while (n > 0 && (path[n - 1] == '\\' || path[n - 1] == '/')) n--;   // "C:\dir \" -> "C:\dir "
    int start = 0;
    for (int i = 0; i < n; i++) if (path[i] == '\\' || path[i] == '/') start = i + 1;
    if (start >= n) return 0;                                          // racine "C:\" : rien a juger
    // Octet de fin sur du UTF-8 : sans ambiguite, une continuation vaut toujours >= 0x80.
    return name_hostile_end((unsigned char)path[n - 1]);
}

int files_name_shell_hostile_w(const wchar_t *path) {
    if (!path || !path[0]) return 0;
    int n = (int)wcslen(path);
    while (n > 0 && (path[n - 1] == L'\\' || path[n - 1] == L'/')) n--;
    int start = 0;
    for (int i = 0; i < n; i++) if (path[i] == L'\\' || path[i] == L'/') start = i + 1;
    if (start >= n) return 0;
    return name_hostile_end((unsigned)path[n - 1]);
}

// Prefixe "\\?\" un chemin UTF-8 absolu et le convertit en wide (debride MAX_PATH). Pur.
int files_long_wpath(const char *utf8_dir, wchar_t *out, int out_cap) {
    if (out_cap <= 1) { if (out_cap > 0) out[0] = 0; return 0; }
    out[0] = 0;
    int i = 0;
    const char *src = utf8_dir;
    int has = (utf8_dir[0] == '\\' && utf8_dir[1] == '\\' && utf8_dir[2] == '?' && utf8_dir[3] == '\\');
    if (!has && utf8_dir[0] && utf8_dir[1] == ':') {                 // "C:\..." -> "\\?\C:\..."
        const wchar_t *p = L"\\\\?\\";
        while (*p && i < out_cap - 1) out[i++] = *p++;
    } else if (!has && utf8_dir[0] == '\\' && utf8_dir[1] == '\\') { // "\\srv\p" -> "\\?\UNC\srv\p"
        const wchar_t *p = L"\\\\?\\UNC\\";
        while (*p && i < out_cap - 1) out[i++] = *p++;
        src = utf8_dir + 2;                                          // saute le "\\" initial
    }
    int wl = MultiByteToWideChar(CP_UTF8, 0, src, -1, out + i, out_cap - i);
    if (wl <= 0) { out[0] = 0; return 0; }
    return i + wl - 1;   // wl inclut le '\0'
}

// Ouvre l'enumeration d'un dossier (chemin UTF-8). Renvoie le handle FindFirst + la
// premiere entree dans *fd, ou INVALID_HANDLE_VALUE. (Sert aux deux passes du scan.)
// Chemin PREFIXE "\\?\" -> les dossiers a chemin > 260 caracteres s'ouvrent enfin.
static HANDLE files_open_dir(const char *dir_path, WIN32_FIND_DATAW *fd) {
    wchar_t pat[32768];
    int n = files_long_wpath(dir_path, pat, (int)(sizeof(pat) / sizeof(pat[0])) - 2);
    if (n <= 0) return INVALID_HANDLE_VALUE;
    size_t i = (size_t)n;
    if (i == 0 || pat[i - 1] != L'\\') pat[i++] = L'\\';  // pas de double backslash
    pat[i++] = L'*';
    pat[i]   = 0;
    return FindFirstFileExW(pat, FindExInfoBasic, fd, FindExSearchNameMatch, NULL,
                            FIND_FIRST_EX_LARGE_FETCH);   // gros paquets
}

unsigned char files_cloud_bits(unsigned long a) {
    // Un fichier dont le contenu est ailleurs porte RECALL_ON_DATA_ACCESS (le lire le rapatrie),
    // ou l'ancien OFFLINE ; un DOSSIER dont le contenu n'a pas encore ete rapatrie porte
    // RECALL_ON_OPEN. PINNED = l'utilisateur a demande de toujours le garder sur l'appareil.
    unsigned char c = 0;
    if (a & (0x00400000u | 0x00040000u | 0x00001000u)) c |= CLOUD_ONLINE;   // RECALL_ON_DATA_ACCESS, RECALL_ON_OPEN, OFFLINE
    if (a & 0x00080000u) c |= CLOUD_PINNED;                                  // PINNED
    return c;
}

static int files_is_dotdot(const wchar_t *n) {
    return n[0] == L'.' && (n[1] == 0 || (n[1] == L'.' && n[2] == 0));
}

// Ce chemin designe-t-il un dossier qui repond ? (cf. files.h)
int files_dir_exists(const char *path) {
    wchar_t w[32768];
    if (files_long_wpath(path, w, (int)(sizeof(w) / sizeof(w[0]))) <= 0) return 0;
    DWORD at = GetFileAttributesW(w);
    return at != INVALID_FILE_ATTRIBUTES && (at & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

// Un ANCETRE repond-il encore ? C'est ce qui separe "supprime" de "injoignable", que le code
// d'erreur seul ne separe pas : un dossier efface sur le disque systeme et une cle USB retiree
// echouent tous deux en ERROR_PATH_NOT_FOUND. Si un ancetre est vivant, ce qui manque a bien
// ete supprime ; si RIEN ne repond jusqu'en haut, c'est le support ou le partage qui est parti.
// Interroger la racine du volume aurait demande de savoir la calculer -- triviale pour "C:\a",
// pas pour "\\serveur\partage\a". Remonter jusqu'a une reponse evite ce calcul : les crans
// intermediaires d'un chemin UNC ("\\serveur", "\") ne repondent pas et ne faussent donc rien,
// au prix de deux appels perdus sur un chemin deja en erreur.
static int files_ancestor_alive(const char *dir_path) {
    char p[1024];
    snprintf(p, sizeof(p), "%s", dir_path);
    for (int step = 0; step < 64; step++) {        // borne : un chemin malforme ne doit pas boucler
        char prev[1024];
        snprintf(prev, sizeof(prev), "%s", p);
        files_path_up(p);
        if (strcmp(prev, p) == 0) break;           // files_path_up est un point fixe a la racine
        if (files_dir_exists(p)) return 1;
    }
    return 0;
}

int files_path_gone(const char *dir_path) {
    if (files_dir_exists(dir_path)) return 0;
    return files_ancestor_alive(dir_path);
}

int files_path_within(const char *sub, const char *path) {
    if (!sub || !path || !path[0]) return 0;
    size_t pl = strlen(path);
    while (pl > 3 && path[pl - 1] == '\\') pl--;   // "C:\a\" et "C:\a" designent le meme dossier
    if (_strnicmp(sub, path, pl) != 0) return 0;
    char nxt = sub[pl];
    // Frontiere : fin de chaine, separateur, ou `path` est une racine qui porte deja le sien.
    return nxt == 0 || nxt == '\\' || path[pl - 1] == '\\';
}

// Segments d'un chemin, du DERNIER au premier : seg[0] = feuille, seg[1] = son parent... Chaque
// segment est un (debut, longueur) dans `p` ; les separateurs repetes et le final sont ignores.
#define HINT_SEGS 64
static int path_segments_rev(const char *p, const char **seg, int *len, int cap) {
    int n = 0;
    size_t i = strlen(p);
    while (i > 0 && n < cap) {
        while (i > 0 && (p[i - 1] == '\\' || p[i - 1] == '/')) i--;
        size_t end = i;
        while (i > 0 && p[i - 1] != '\\' && p[i - 1] != '/') i--;
        if (end > i) { seg[n] = p + i; len[n] = (int)(end - i); n++; }
    }
    return n;
}

static int seg_eq(const char *a, int al, const char *b, int bl) {
    return al == bl && _strnicmp(a, b, (size_t)al) == 0;
}

int files_path_hint(const char *dir, const char *const *others, int nothers, char *out, int cap) {
    if (out && cap > 0) out[0] = 0;
    if (!dir || !out || cap <= 0 || nothers <= 0) return 0;
    const char *si[HINT_SEGS]; int li[HINT_SEGS];
    int ni = path_segments_rev(dir, si, li, HINT_SEGS);
    // On remonte d'un cran a la fois. Au cran k, `dir` est distingue d'un autre chemin des qu'UN
    // des segments 1..k differe (ou que l'autre n'a plus de segment) ; il faut l'etre de TOUS.
    // Le premier cran qui y parvient donne le segment le plus proche de la feuille qui suffise.
    for (int k = 1; k < ni; k++) {
        int all = 1;
        for (int j = 0; j < nothers && all; j++) {
            if (!others[j]) continue;
            const char *sj[HINT_SEGS]; int lj[HINT_SEGS];
            int nj = path_segments_rev(others[j], sj, lj, HINT_SEGS);
            int differs = 0;
            for (int m = 1; m <= k && !differs; m++)
                if (m >= nj || !seg_eq(si[m], li[m], sj[m], lj[m])) differs = 1;
            if (!differs) all = 0;
        }
        if (all) {
            int n = li[k] < cap - 1 ? li[k] : cap - 1;
            memcpy(out, si[k], (size_t)n);
            out[n] = 0;
            return 1;
        }
    }
    return 0;
}

int files_crumb_cut(const char *crumb, const char *dead, const char *dir) {
    if (!crumb || !crumb[0] || !dead || !dead[0]) return -1;
    if (!files_path_within(crumb, dead)) return -1;   // ce fil ne passe pas par le mort
    if (dir && files_path_within(dir, dead)) return -1;   // on s'y tient encore : on le montre

    size_t dl = strlen(dead);
    while (dl > 3 && dead[dl - 1] == '\\') dl--;
    while (dl > 0 && dead[dl - 1] != '\\') dl--;      // remonte jusqu'au separateur
    if (dl > 3) dl--;                                 // ote le '\' de jonction (sauf a la racine)
    size_t cur = dir ? strlen(dir) : 0;
    if (dl < cur) dl = cur;                           // jamais plus court que le dossier courant
    if (dl >= strlen(crumb)) return -1;               // il n'en resterait rien a retirer
    return (int)dl;
}

// Pourquoi l'enumeration a echoue.
//
// Le premier test n'est pas une precaution mais une correction : la RACINE d'un volume vide n'a
// pas d'entrees "." et ".." a renvoyer, et FindFirstFile y repond ERROR_FILE_NOT_FOUND -- le
// meme code que pour un chemin absent. Sans lui, une cle USB fraichement formatee serait
// annoncee comme un dossier supprime.
static ScanStatus files_diagnose(const char *dir_path, DWORD err) {
    // Chemin RESEAU dont l'echec porte deja une cause nommee (partage ou serveur introuvable,
    // invite bloque, identifiant refuse...) : la reverifier interroge encore le reseau, pour une
    // reponse qu'on a deja. Mesure : la lecture rend "partage introuvable" en 0,3 s, le test
    // d'existence qui suivait attendait 22 s de plus avant de dire la meme chose.
    if (dir_path[0] == '\\' && dir_path[1] == '\\') {
        NetErr ne = neterr_kind(err);
        if (ne != NETERR_NONE && ne != NETERR_OTHER && ne != NETERR_DENIED) return SCAN_UNAVAILABLE;
    }
    if (files_dir_exists(dir_path))   // le dossier repond : il n'a pas disparu
        return (err == ERROR_FILE_NOT_FOUND || err == ERROR_NO_MORE_FILES) ? SCAN_OK : SCAN_DENIED;
    if (err == ERROR_ACCESS_DENIED || err == ERROR_SHARING_VIOLATION) return SCAN_DENIED;
    return files_ancestor_alive(dir_path) ? SCAN_GONE : SCAN_UNAVAILABLE;
}

// Scanne un dossier en UNE passe. Chaque FileEntry est pousse dans
// `ea` (donc contigu, puisque SEULES des entrees y vont) et son nom (longueur exacte) dans
// `sa` ; l'entree pointe vers son nom. Les deux arenes distinctes evitent d'entrelacer
// entrees et noms (ce qui casserait la contiguite du tableau d'entrees).
// --- Enfants d'un serveur ---------------------------------------------------------------------
// Un serveur n'est pas un dossier : FindFirstFile("\\serveur\*") echoue, et le chemin passait
// pour un dossier supprime. Ce que l'Explorateur y montre vient des FOURNISSEURS RESEAU de
// Windows : le reseau Microsoft (SMB) y rend les partages, le fournisseur Plan 9 de WSL les
// distributions de "\\wsl.localhost". WNetOpenEnum les interroge tous ; NetShareEnum ne parle
// que SMB, et laisserait "\\wsl.localhost" vide.
// Code d'un echec WNet. ERROR_EXTENDED_ERROR ne dit rien par lui-meme : la cause est chez le
// FOURNISSEUR (le reseau Microsoft rend la sienne, ex. 1272 pour un invite bloque).
static unsigned long wnet_err(DWORD r) {
    if (r != ERROR_EXTENDED_ERROR) return r;
    DWORD pe = 0; wchar_t eb[8], pn[8];
    return (WNetGetLastErrorW(&pe, eb, 8, pn, 8) == NO_ERROR && pe) ? pe : r;
}

int files_server_children(const char *server, void (*cb)(const char *name, void *ctx), void *ctx,
                          unsigned long *err) {
    if (err) *err = 0;
    wchar_t ws[512];
    if (!server || !cb || MultiByteToWideChar(CP_UTF8, 0, server, -1, ws, 512) <= 0) return -1;
    size_t wl = wcslen(ws);
    while (wl > 2 && ws[wl - 1] == L'\\') ws[--wl] = 0;     // "\\serveur\" -> "\\serveur"

    NETRESOURCEW nr;
    memset(&nr, 0, sizeof(nr));
    nr.dwScope      = RESOURCE_GLOBALNET;
    nr.dwType       = RESOURCETYPE_DISK;
    nr.dwUsage      = RESOURCEUSAGE_CONTAINER;
    nr.lpRemoteName = ws;
    HANDLE he = NULL;
    DWORD ro = WNetOpenEnumW(RESOURCE_GLOBALNET, RESOURCETYPE_DISK, 0, &nr, &he);
    if (ro != NO_ERROR) { if (err) *err = wnet_err(ro); return -1; }

    DWORD cap = 16384;   // la taille que conseille la documentation
    void *buf = malloc(cap);
    if (!buf) { WNetCloseEnum(he); return -1; }
    int n = 0;
    for (;;) {
        DWORD cnt = (DWORD)-1, sz = cap;
        DWORD r = WNetEnumResourceW(he, &cnt, buf, &sz);
        if (r == ERROR_MORE_DATA && sz > cap) {   // pas meme UNE entree ne tient : agrandir
            void *nb = realloc(buf, sz);
            if (!nb) break;
            buf = nb; cap = sz;
            continue;
        }
        if (r != NO_ERROR && r != ERROR_MORE_DATA) {   // ERROR_NO_MORE_ITEMS, ou serveur parti
            // Un serveur qui refuse ou se tait AVANT la premiere entree n'est pas un serveur
            // sans partage : c'est un echec, et sa cause doit remonter.
            if (r != ERROR_NO_MORE_ITEMS && n == 0) {
                free(buf);
                WNetCloseEnum(he);
                if (err) *err = wnet_err(r);
                return -1;
            }
            break;
        }
        if (cnt == 0 || cnt == (DWORD)-1) break;
        const NETRESOURCEW *rs = (const NETRESOURCEW *)buf;
        for (DWORD i = 0; i < cnt; i++) {
            const wchar_t *rn = rs[i].lpRemoteName;   // "\\serveur\partage"
            if (!rn) continue;
            const wchar_t *leaf = wcsrchr(rn, L'\\');
            leaf = leaf ? leaf + 1 : rn;
            char name[520];
            if (!leaf[0] || WideCharToMultiByte(CP_UTF8, 0, leaf, -1, name, (int)sizeof(name), NULL, NULL) <= 0)
                continue;
            cb(name, ctx);
            n++;
        }
    }
    free(buf);
    WNetCloseEnum(he);
    return n;
}

typedef struct { Arena *ea, *sa; FileEntry *first; int count; } ServerScan;

static void server_scan_push(const char *name, void *p) {
    ServerScan *s = (ServerScan *)p;
    FileEntry *e = arena_push_struct(s->ea, FileEntry);   // contigu dans ea
    memset(e, 0, sizeof(*e));
    if (s->count == 0) s->first = e;
    size_t nl = strlen(name) + 1;
    char *nm = (char *)arena_push(s->sa, nl, 1);
    memcpy(nm, name, nl);
    e->name   = nm;
    e->is_dir = 1;   // partage ou distribution : un dossier, dont la taille se calcule ensuite
    s->count++;
}

FileList files_scan(Arena *ea, Arena *sa, const char *dir_path) {
    FileList list = { 0 };
    WIN32_FIND_DATAW fd;

    if (unc_is_server(dir_path)) {
        ServerScan s = { ea, sa, NULL, 0 };
        // Serveur muet : injoignable, jamais "supprime" -- il n'a pas d'ancetre qui puisse le dire.
        if (files_server_children(dir_path, server_scan_push, &s, &list.err) < 0) list.status = SCAN_UNAVAILABLE;
        list.entries = s.first;
        list.count   = s.count;
        return list;
    }

    HANDLE h = files_open_dir(dir_path, &fd);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        list.status = files_diagnose(dir_path, e);
        if (list.status != SCAN_OK) list.err = e;   // volume vide : pas un echec, pas de code
        return list;
    }

    FileEntry *first = NULL;
    int count = 0;
    do {
        if (files_is_dotdot(fd.cFileName)) continue;

        FileEntry *e = arena_push_struct(ea, FileEntry);   // contigu dans ea
        if (count == 0) first = e;
        files_entry_fill(e, &fd, sa);
        count++;
    } while (FindNextFileW(h, &fd));
    FindClose(h);

    list.entries = first;
    list.count   = count;
    return list;
}

void files_entry_fill(FileEntry *e, const WIN32_FIND_DATAW *fd, Arena *sa) {
    // Nom UTF-16 -> UTF-8, empaquete a sa longueur exacte dans sa.
    int nb = WideCharToMultiByte(CP_UTF8, 0, fd->cFileName, -1, NULL, 0, NULL, NULL);
    if (nb <= 0) nb = 1;
    char *nm = (char *)arena_push(sa, (size_t)nb, 1);
    nm[0] = 0;
    WideCharToMultiByte(CP_UTF8, 0, fd->cFileName, -1, nm, nb, NULL, NULL);

    e->name   = nm;
    e->is_dir = (fd->dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? 1 : 0;
    // Un nom commencant par '.' (.gitignore, .config) n'a pas l'attribut CACHE sous Windows
    // mais releve de la meme intention : on le traite comme cache.
    e->is_hidden = (fd->dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) ? 1 : (nm[0] == '.' ? 1 : 0);
    e->is_system = (fd->dwFileAttributes & FILE_ATTRIBUTE_SYSTEM) ? 1 : 0;
    e->cloud     = files_cloud_bits(fd->dwFileAttributes);
    ULARGE_INTEGER sz; sz.LowPart = fd->nFileSizeLow; sz.HighPart = fd->nFileSizeHigh;
    e->size       = e->is_dir ? 0 : (unsigned long long)sz.QuadPart;
    e->size_ready = e->is_dir ? 0 : 1;   // taille de dossier calculee plus tard
    e->selected   = 0;
    e->nfolders   = 0;
    e->nfiles     = 0;
    e->size_wanted = 0;
    e->is_missing  = 0;   // l'arena peut rendre une memoire deja servie : rien n'est a zero
    // Les 3 dates sont deja dans WIN32_FIND_DATAW : aucune I/O supplementaire.
    ULARGE_INTEGER t; t.LowPart = fd->ftLastWriteTime.dwLowDateTime;
                      t.HighPart = fd->ftLastWriteTime.dwHighDateTime;
    e->mtime = (unsigned long long)t.QuadPart;
    t.LowPart = fd->ftCreationTime.dwLowDateTime;
    t.HighPart = fd->ftCreationTime.dwHighDateTime;
    e->ctime = (unsigned long long)t.QuadPart;
    t.LowPart = fd->ftLastAccessTime.dwLowDateTime;
    t.HighPart = fd->ftLastAccessTime.dwHighDateTime;
    e->atime = (unsigned long long)t.QuadPart;
}

int files_stat_entry(const char *dir, const char *name, Arena *sa, FileEntry *out) {
    char path[1024];
    files_path_join(path, sizeof(path), dir, name);
    wchar_t w[1024];
    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 1024) <= 0) return 0;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW(w, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL, 0);
    if (h == INVALID_HANDLE_VALUE) return 0;
    FindClose(h);
    memset(out, 0, sizeof(*out));
    files_entry_fill(out, &fd, sa);
    return 1;
}

// ============================ § Focus survivant a un refresh ============================
static unsigned refocus_hash(const char *s) {
    unsigned h = 2166136261u;
    for (; *s; s++) h = (h ^ (unsigned char)*s) * 16777619u;
    return h;
}

typedef struct { const char *name; int idx; } RefocusSlot;

int files_namemap_build(FileNameMap *m, const FileList *list) {
    files_namemap_free(m);
    if (!list || list->count <= 0) return 1;
    int cap = 16;
    while (cap < list->count * 2) cap <<= 1;   // toujours une case libre : les sondages s'arretent
    m->slot = (int *)calloc((size_t)cap, sizeof(int));
    if (!m->slot) return 0;
    m->mask = (unsigned)(cap - 1);
    for (int i = 0; i < list->count; i++) {
        unsigned p = refocus_hash(list->entries[i].name) & m->mask;
        while (m->slot[p]) p = (p + 1) & m->mask;
        m->slot[p] = i + 1;
    }
    m->entries = list->entries;
    m->count   = list->count;
    return 1;
}

int files_namemap_find(const FileNameMap *m, const char *name) {
    if (!m || !m->slot || !name) return -1;
    unsigned p = refocus_hash(name) & m->mask;
    while (m->slot[p]) {
        int i = m->slot[p] - 1;
        if (strcmp(m->entries[i].name, name) == 0) return i;
        p = (p + 1) & m->mask;
    }
    return -1;
}

void files_namemap_free(FileNameMap *m) {
    if (!m) return;
    free(m->slot);
    memset(m, 0, sizeof(*m));
}

int files_select_names(FileList *list, const char *const *names, int n) {
    if (!list || n <= 0 || list->count <= 0) return 0;
    int marked = 0;
    // Table des noms CHERCHES (souvent bien moins nombreux que la liste) ; puis un seul passage
    // sur la liste. Au moins deux fois plus de cases que de noms : il reste toujours une case
    // libre, les sondages s'arretent.
    int cap = 16;
    while (cap < n * 2) cap <<= 1;
    RefocusSlot *tab = (RefocusSlot *)calloc((size_t)cap, sizeof(RefocusSlot));
    if (!tab) {   // repli : meme resultat, quadratique -- lent plutot que faux
        for (int k = 0; k < n; k++)
            for (int i = 0; i < list->count; i++)
                if (strcmp(list->entries[i].name, names[k]) == 0) {
                    if (!list->entries[i].selected) { list->entries[i].selected = 1; marked++; }
                    break;
                }
        return marked;
    }
    unsigned mask = (unsigned)(cap - 1);
    for (int k = 0; k < n; k++) {
        unsigned p = refocus_hash(names[k]) & mask;
        while (tab[p].name) p = (p + 1) & mask;
        tab[p].name = names[k];
    }
    for (int i = 0; i < list->count; i++) {
        const char *nm = list->entries[i].name;
        unsigned p = refocus_hash(nm) & mask;
        while (tab[p].name) {
            if (strcmp(tab[p].name, nm) == 0) {
                if (!list->entries[i].selected) { list->entries[i].selected = 1; marked++; }
                break;
            }
            p = (p + 1) & mask;
        }
    }
    free(tab);
    return marked;
}

// Balayage direct, sans table : meme resultat, seulement quadratique. Sert de repli quand
// l'allocation echoue -- un rafraichissement lent vaut mieux qu'un focus perdu.
static int refocus_scan(const char *const *oldnames, int oldn, int oldsel,
                        const char *const *newnames, int newn) {
    for (int step = 0; step < 2; step++) {
        int dir = step ? -1 : 1;
        for (int oi = step ? oldsel - 1 : oldsel; oi >= 0 && oi < oldn; oi += dir)
            for (int di = 0; di < newn; di++)
                if (strcmp(newnames[di], oldnames[oi]) == 0) return di;
    }
    return -1;
}

int files_refocus(const char *const *oldnames, int oldn, int oldsel,
                  const char *const *newnames, int newn) {
    if (oldsel < 0 || oldsel >= oldn || newn <= 0) return -1;

    // Table a adressage ouvert, au moins deux fois plus grande que le nombre de noms : elle
    // garde donc toujours une case libre, ce qui borne les sondages et interdit la boucle
    // infinie sur une table pleine.
    int cap = 16;
    while (cap < newn * 2) cap <<= 1;
    RefocusSlot *tab = (RefocusSlot *)calloc((size_t)cap, sizeof(RefocusSlot));
    if (!tab) return refocus_scan(oldnames, oldn, oldsel, newnames, newn);

    unsigned mask = (unsigned)(cap - 1);
    for (int di = 0; di < newn; di++) {
        unsigned p = refocus_hash(newnames[di]) & mask;
        while (tab[p].name) p = (p + 1) & mask;
        tab[p].name = newnames[di];
        tab[p].idx  = di;
    }

    int found = -1;
    for (int step = 0; step < 2 && found < 0; step++) {
        int dir = step ? -1 : 1;
        for (int oi = step ? oldsel - 1 : oldsel; oi >= 0 && oi < oldn; oi += dir) {
            const char *nm = oldnames[oi];
            unsigned p = refocus_hash(nm) & mask;
            while (tab[p].name) {
                if (strcmp(tab[p].name, nm) == 0) { found = tab[p].idx; break; }
                p = (p + 1) & mask;
            }
            if (found >= 0) break;
        }
    }
    free(tab);
    return found;
}
