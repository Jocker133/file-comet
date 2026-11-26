// app/ctxlayout.c -- disposition du menu d'un element (voir ctxlayout.h).

#include <string.h>
#include <stdio.h>
#include "ctxlayout.h"

CtxLayout g_ctxl;

static const char *const s_keys[CE_COUNT] = {
    "open", "openwith", "cut", "copy", "paste", "rename", "saferename", "delete", "deleteperm",
    "orderup", "orderdown", "color", "tags", "copypath", "compare", "zip", "tgz",
    "extracthere", "extractto", "opentarget", "shell", "properties",
};

const char *ctxl_key(int e) {
    if (e == CE_SEP) return "-";
    return (e >= 0 && e < CE_COUNT) ? s_keys[e] : "";
}

int ctxl_from_key(const char *key) {
    if (!key) return -2;
    if (strcmp(key, "-") == 0) return CE_SEP;
    for (int i = 0; i < CE_COUNT; i++) if (strcmp(key, s_keys[i]) == 0) return i;
    return -2;   // inconnue (entree retiree d'une version a l'autre) : ignoree
}

int ctxl_strip_ok(int e) {
    return e >= 0 && e < CE_COUNT && e != CE_COLOR && e != CE_TAGS && e != CE_SHELL
        && e != CE_OPENWITH;   // souvent un sous-menu
}

// Disposition par defaut : les actions de tous les jours en icones, comme dans l'Explorateur ;
// le reste dans l'ordre que le menu avait jusqu'ici. Rien dans "Plus" : c'est a l'utilisateur
// de decider de ce qui lui sert peu.
static const signed char s_def_strip[] = { CE_CUT, CE_COPY, CE_PASTE, CE_RENAME, CE_DELETE };
static const signed char s_def_menu[]  = {
    CE_OPEN, CE_OPENWITH, CE_SAFERENAME, CE_SEP,
    CE_DELETEPERM, CE_SEP,
    CE_ORDERUP, CE_ORDERDOWN, CE_SEP,
    CE_COLOR, CE_TAGS, CE_SEP,
    CE_COPYPATH, CE_COMPARE, CE_ZIP, CE_TGZ, CE_EXTRACTHERE, CE_EXTRACTTO, CE_OPENTARGET, CE_SEP,
    CE_SHELL, CE_SEP,
    CE_PROPERTIES,
};

void ctxl_default(CtxLayout *L) {
    memset(L, 0, sizeof(*L));
    for (size_t i = 0; i < sizeof(s_def_strip); i++) L->slot[CZ_STRIP][L->n[CZ_STRIP]++] = s_def_strip[i];
    for (size_t i = 0; i < sizeof(s_def_menu); i++)  L->slot[CZ_MENU][L->n[CZ_MENU]++]   = s_def_menu[i];
}

int ctxl_find(const CtxLayout *L, int e, int *zone, int *idx) {
    for (int z = 0; z < CZ_COUNT; z++)
        for (int i = 0; i < L->n[z]; i++)
            if (L->slot[z][i] == e) { if (zone) *zone = z; if (idx) *idx = i; return 1; }
    return 0;
}

static int insert_at(CtxLayout *L, int z, int i, int v) {
    if (L->n[z] >= CTXL_SLOTS) return 0;
    if (i < 0) i = 0;
    if (i > L->n[z]) i = L->n[z];
    memmove(&L->slot[z][i + 1], &L->slot[z][i], (size_t)(L->n[z] - i));
    L->slot[z][i] = (signed char)v;
    L->n[z]++;
    return 1;
}

static void remove_at(CtxLayout *L, int z, int i) {
    if (i < 0 || i >= L->n[z]) return;
    memmove(&L->slot[z][i], &L->slot[z][i + 1], (size_t)(L->n[z] - i - 1));
    L->n[z]--;
}

// Place une entree MANQUANTE a cote de ses voisines par defaut, la ou l'utilisateur les a mises :
// juste apres celle qui la precede, sinon juste avant celle qui la suit, sinon au bout de sa zone
// par defaut. Jamais dans la barre d'icones par ce biais, sauf si c'est sa zone par defaut : un
// bouton ne s'y ajoute pas sans qu'on l'ait choisi.
static void place_missing(CtxLayout *L, int e) {
    CtxLayout D;
    ctxl_default(&D);
    int dz = CZ_MENU, di = 0;
    if (!ctxl_find(&D, e, &dz, &di)) dz = CZ_MENU, di = D.n[CZ_MENU];
    for (int k = di - 1; k >= 0; k--) {
        int p = D.slot[dz][k], z, i;
        if (p == CE_SEP) continue;
        if (ctxl_find(L, p, &z, &i) && (z == dz || z != CZ_STRIP) && insert_at(L, z, i + 1, e)) return;
        break;
    }
    for (int k = di + 1; k < D.n[dz]; k++) {
        int s = D.slot[dz][k], z, i;
        if (s == CE_SEP) continue;
        if (ctxl_find(L, s, &z, &i) && (z == dz || z != CZ_STRIP) && insert_at(L, z, i, e)) return;
        break;
    }
    if (!insert_at(L, dz, L->n[dz], e)) insert_at(L, CZ_MENU, L->n[CZ_MENU], e);
}

int ctxl_label_eq(const char *a, const char *b) {
    for (;;) {
        while (*a == '&') a++;
        while (*b == '&') b++;
        char ca = *a, cb = *b;
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca + 32);
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb + 32);
        if (ca != cb) return 0;
        if (!ca) return 1;
        a++; b++;
    }
}

void ctxl_normalize(CtxLayout *L) {
    unsigned char seen[CE_COUNT] = { 0 };
    for (int z = 0; z < CZ_COUNT; z++) {
        if (L->n[z] < 0) L->n[z] = 0;
        if (L->n[z] > CTXL_SLOTS) L->n[z] = CTXL_SLOTS;
        for (int i = 0; i < L->n[z]; ) {
            int v = L->slot[z][i];
            int bad = (v != CE_SEP && (v < 0 || v >= CE_COUNT)) || (v >= 0 && v < CE_COUNT && seen[v]);
            if (bad) { remove_at(L, z, i); continue; }
            if (v >= 0) seen[v] = 1;
            i++;
        }
    }
    // La barre : ni separateur, ni sous-menu, ni bloc de Windows -- renvoyes au bout du menu.
    for (int i = 0; i < L->n[CZ_STRIP]; ) {
        int v = L->slot[CZ_STRIP][i];
        if (v == CE_SEP) { remove_at(L, CZ_STRIP, i); continue; }
        if (!ctxl_strip_ok(v)) {
            remove_at(L, CZ_STRIP, i);
            if (!insert_at(L, CZ_MENU, L->n[CZ_MENU], v)) seen[v] = 0;
            continue;
        }
        i++;
    }
    for (int e = 0; e < CE_COUNT; e++) if (!seen[e]) place_missing(L, e);
    L->hidden &= (1u << CE_COUNT) - 1u;
    if (L->nshell < 0) L->nshell = 0;
    if (L->nshell > CTXL_SHELL_MAX) L->nshell = CTXL_SHELL_MAX;
    for (int i = 0; i < L->nshell; ) {
        L->shell_hidden[i][CTXL_LABEL_MAX - 1] = 0;
        int dup = !L->shell_hidden[i][0];
        for (int k = 0; k < i && !dup; k++) dup = ctxl_label_eq(L->shell_hidden[k], L->shell_hidden[i]);
        if (dup) {
            memmove(L->shell_hidden[i], L->shell_hidden[i + 1], (size_t)(L->nshell - i - 1) * CTXL_LABEL_MAX);
            L->nshell--;
            continue;
        }
        i++;
    }
}

int ctxl_equal(const CtxLayout *a, const CtxLayout *b) {
    if (a->hidden != b->hidden || a->nshell != b->nshell) return 0;
    for (int z = 0; z < CZ_COUNT; z++) {
        if (a->n[z] != b->n[z]) return 0;
        if (memcmp(a->slot[z], b->slot[z], (size_t)a->n[z]) != 0) return 0;
    }
    for (int i = 0; i < a->nshell; i++)
        if (strcmp(a->shell_hidden[i], b->shell_hidden[i]) != 0) return 0;
    return 1;
}

int ctxl_move(CtxLayout *L, int zone, int idx, int to_zone, int to_idx) {
    if (zone < 0 || zone >= CZ_COUNT || to_zone < 0 || to_zone >= CZ_COUNT) return 0;
    if (idx < 0 || idx >= L->n[zone]) return 0;
    int v = L->slot[zone][idx];
    if (to_zone == CZ_STRIP && (v == CE_SEP || !ctxl_strip_ok(v))) return 0;
    if (to_zone != zone && L->n[to_zone] >= CTXL_SLOTS) return 0;
    remove_at(L, zone, idx);
    if (to_zone == zone && to_idx > idx) to_idx--;
    insert_at(L, to_zone, to_idx, v);
    return 1;
}

int ctxl_insert_pos(const CtxLayout *L, int e, int zone) {
    if (zone < 0 || zone >= CZ_COUNT) return 0;
    for (int p = e - 1; p >= 0; p--)
        for (int i = 0; i < L->n[zone]; i++)
            if (L->slot[zone][i] == p) return i + 1;
    return 0;
}

int ctxl_insert_sep(CtxLayout *L, int zone, int idx) {
    if (zone == CZ_STRIP || zone < 0 || zone >= CZ_COUNT) return 0;
    return insert_at(L, zone, idx, CE_SEP);
}

void ctxl_remove_at(CtxLayout *L, int zone, int idx) {
    if (zone < 0 || zone >= CZ_COUNT || idx < 0 || idx >= L->n[zone]) return;
    if (L->slot[zone][idx] != CE_SEP) return;   // une entree ne se supprime pas : elle se masque
    remove_at(L, zone, idx);
}

int ctxl_hidden(const CtxLayout *L, int e) {
    return e >= 0 && e < CE_COUNT && (L->hidden & (1u << e)) != 0;
}

void ctxl_set_hidden(CtxLayout *L, int e, int hide) {
    if (e < 0 || e >= CE_COUNT) return;
    if (hide) L->hidden |= 1u << e;
    else      L->hidden &= ~(1u << e);
}

int ctxl_shell_hidden(const CtxLayout *L, const char *label) {
    if (!label || !label[0]) return 0;
    for (int i = 0; i < L->nshell; i++) if (ctxl_label_eq(L->shell_hidden[i], label)) return 1;
    return 0;
}

void ctxl_shell_set_hidden(CtxLayout *L, const char *label, int hide) {
    if (!label || !label[0]) return;
    for (int i = 0; i < L->nshell; i++) {
        if (!ctxl_label_eq(L->shell_hidden[i], label)) continue;
        if (hide) return;
        memmove(L->shell_hidden[i], L->shell_hidden[i + 1], (size_t)(L->nshell - i - 1) * CTXL_LABEL_MAX);
        L->nshell--;
        return;
    }
    if (!hide || L->nshell >= CTXL_SHELL_MAX) return;
    snprintf(L->shell_hidden[L->nshell++], CTXL_LABEL_MAX, "%s", label);
}

int ctxl_resolve(const CtxLayout *L, int zone, const unsigned char present[CE_COUNT],
                 signed char *out, int cap) {
    if (zone < 0 || zone >= CZ_COUNT) return 0;
    int n = 0, pend = 0;
    for (int i = 0; i < L->n[zone]; i++) {
        int v = L->slot[zone][i];
        if (v == CE_SEP) { if (n > 0) pend = 1; continue; }
        if (v < 0 || v >= CE_COUNT || !present[v] || ctxl_hidden(L, v)) continue;
        if (pend && n < cap) out[n++] = CE_SEP;
        pend = 0;
        if (n < cap) out[n++] = (signed char)v;
    }
    return n;
}

// --- Libelles de Windows vus pendant la session ---
static char s_seen[CTXL_SHELL_MAX * 2][CTXL_LABEL_MAX];
static int  s_nseen = 0;

void ctxl_seen_add(const char *label) {
    if (!label || !label[0]) return;
    for (int i = 0; i < s_nseen; i++) if (ctxl_label_eq(s_seen[i], label)) return;
    if (s_nseen >= (int)(sizeof(s_seen) / sizeof(s_seen[0]))) return;
    snprintf(s_seen[s_nseen++], CTXL_LABEL_MAX, "%s", label);
}
int         ctxl_seen_count(void) { return s_nseen; }
const char *ctxl_seen_at(int i)   { return (i >= 0 && i < s_nseen) ? s_seen[i] : ""; }
