// app/palkit.c -- outils de dessin COMMUNS des palettes : Aller a, palette de commandes, Options,
// liste du fil d'Ariane (cf. palkit.h).

#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "ui.h"          // push_rect
#include "i18n.h"        // tr, StrId
#include "query.h"       // jetons de requete, smatch_find_range
#include "textedit.h"    // tx_prefix_width
#include "tooltip.h"
#include "ui_state.h"    // souris, arenes, polices, echelle
#include "palkit.h"

// Champs des palettes : les fleches y pilotent la LISTE, pas le curseur, qui reste donc en fin
// de saisie. Leur EditField ne sert qu'au dessin (field_text), et garde le decalage d'une saisie
// plus longue que le champ.
EditField *palette_field(EditField *e, const char *buf) {
    e->caret = e->sel = (int)strlen(buf);
    return e;
}

// Couleur des LETTRES TAPEES dans une liste de resultats (palette, Aller a). Ligne normale :
// l'accent lisible comme texte (eclairci sur un theme sombre -- l'accent pur y disparaissait,
// "Marquer le d ssier"). Ligne choisie, sur la bande accent : un cyan clair, distinct du blanc
// du reste du libelle sans se fondre dans le bleu.
Color hl_letters(const Theme *th, int focused) {
    // (Sur une ligne allumee en accent DOUX, l'accent du theme reste lisible : pas d'inversion.)
    return (focused && !th->lit_soft) ? (Color){ 0.56f, 0.89f, 1.0f, 1.0f } : theme_accent_text(th);
}

// Texte avec SURLIGNAGE : la premiere occurrence de `needle` (casse ET accents ignores,
// memes regles que le moteur de recherche) dans `s` est dessinee en `hl`, le reste en
// `base` (3 passes clippees sur le meme rendu du texte).
void emit_text_hl(Font *f, const char *s, float x, float ty, Color base, Color hl,
                         const char *needle, float cx, float cy, float cw, float ch) {
    int lo, hi;
    float r = cx + cw;
    if (needle && needle[0] && smatch_find_range(s, needle, &lo, &hi)) {
        float x0 = x + tx_prefix_width(f, s, lo);
        float x1 = x + tx_prefix_width(f, s, hi);
        if (x0 > cx)
            font_emit_text(&g_small_arena, f, s, x, ty, COL(base), cx, cy, (x0 < r ? x0 : r) - cx, ch);
        {   float m0 = x0 > cx ? x0 : cx, m1 = x1 < r ? x1 : r;
            if (m1 > m0)
                font_emit_text(&g_small_arena, f, s, x, ty, COL(hl), m0, cy, m1 - m0, ch); }
        if (x1 < r) {
            float e0 = x1 > cx ? x1 : cx;
            font_emit_text(&g_small_arena, f, s, x, ty, COL(base), e0, cy, r - e0, ch);
        }
    } else
        font_emit_text(&g_small_arena, f, s, x, ty, COL(base), cx, cy, cw, ch);
}

// --- Bandeau de PASTILLES de filtre -----------------------------------------------------------
// Les pastilles n'ont pas d'etat a elles : elles lisent et ecrivent une petite chaine de jetons
// ("type:image type:video") tenue A COTE de la frappe. Elle a d'abord vecu DANS le champ, ce qui
// paraissait plus honnete -- le filtre s'y lisait en clair. Mais le champ sert a taper : le jeton
// s'y collait a la lettre suivante ("type:documentn"), et il fallait avoir remarque qu'un espace
// manquait pour comprendre pourquoi la recherche ne rendait plus rien. Le bandeau, lui, montre
// deja l'etat des filtres a l'endroit exact ou on les a poses : les sortir du texte ne les rend
// pas invisibles, ca leur donne juste leur propre place. Une requete tapee a la main marche
// toujours -- les deux sources sont concatenees avant l'analyse.
//
// Clic = EXCLUSIF (cette categorie SEULE), Ctrl+clic = cumul. C'est le geste le plus frequent :
// on veut presque toujours une categorie a la fois, et devoir d'abord DECOCHER la precedente
// double le nombre de gestes pour rien. Recliquer la pastille deja seule allumee l'eteint --
// l'aller-retour se fait au meme endroit, sans chercher un bouton "tout".
typedef struct { const char *val; StrId lbl; float gap; } FiltPill;

static const FiltPill FPILLS[] = {
    { "file",     STR_FQ_FILES,     6.0f },   // nature...
    { "folder",   STR_FQ_FOLDERS,  16.0f },   // ...puis un blanc : la categorie est une autre question
    { "image",    STR_FQ_IMAGES,    6.0f },
    { "video",    STR_FQ_VIDEOS,    6.0f },
    { "audio",    STR_FQ_AUDIO,     6.0f },
    { "document", STR_FQ_DOCS,      6.0f },
    { "archive",  STR_FQ_ARCHIVES,  6.0f },
    { "code",     STR_FQ_CODE,      6.0f },
};

#define FPILLS_N ((int)(sizeof(FPILLS) / sizeof(FPILLS[0])))

// Hauteur du bandeau, marges comprises. Les deux popups la reservent avant de placer leur liste.
float filter_pills_h(void) { return 34.0f * g_dpi_scale; }

// Dessine le bandeau et traite le clic. `query` est modifie SUR PLACE ; `*changed` passe a 1 si
// la requete a bouge (l'appelant rejoue alors sa recherche et rembobine sa liste). `click` dit
// si un clic gauche est a consommer cette image -- les deux popups ne l'apprennent pas au meme
// moment, l'un le traite pendant le dessin, l'autre le recoit de la boucle de messages.
int draw_filter_pills(const Theme *th, char *query, int qcap, float bx, float by,
                             float bw, float ao, int click, int ctrl, int *changed) {
    int   cnt = 0;
    float dpi = g_dpi_scale, lh = g_menu_font.line_height;
    float bh = filter_pills_h();
    float ph = 22.0f * dpi, py = by + (bh - ph) * 0.5f;
    float x  = bx;
    for (int i = 0; i < FPILLS_N; i++) {
        const char *txt = tr(FPILLS[i].lbl);
        float tw = font_text_width(&g_menu_font, txt);
        float pw = tw + 18.0f * dpi;
        if (x + pw > bx + bw) break;              // bandeau trop etroit : on s'arrete net
        int on  = query_token_has(query, "type", FPILLS[i].val);
        int hov = g_mouse_x >= (int)x && g_mouse_x < (int)(x + pw) &&
                  g_mouse_y >= (int)py && g_mouse_y < (int)(py + ph);

        Color bg = on ? th->accent : th->hover;
        if (!on) bg.a *= hov ? 0.95f : 0.40f;
        else if (hov) { bg.r += (1.0f - bg.r) * 0.18f; bg.g += (1.0f - bg.g) * 0.18f; bg.b += (1.0f - bg.b) * 0.18f; }
        bg.a *= ao;
        cnt += push_rect(&g_small_arena, x, py, pw, ph, COL(bg), ph * 0.5f, bx, by, bw, bh);

        Color tc = on ? (Color){ 1, 1, 1, 1 } : th->text;
        if (!on && !hov) tc.a *= 0.80f;
        tc.a *= ao;
        cnt += font_emit_text(&g_small_arena, &g_menu_font, txt, x + (pw - tw) * 0.5f,
                              py + (ph - lh) * 0.5f, COL(tc), bx, by, bw, bh);

        if (hov) {
            // Ce que la categorie couvre VRAIMENT, en clair. La liste est coupee en lignes pour
            // que la carte reste plus haute que large.
            const char *ex = query_cat_exts(FPILLS[i].val);
            if (ex && tooltip_hover(FPILLS[i].val, x, py + ph + 4.0f * dpi, TT_BELOW)) {
                char line[64]; int ln = 0, first = 1;
                for (const char *q = ex; ; ) {
                    while (*q == ' ') q++;
                    const char *s = q; while (*q && *q != ' ') q++;
                    int wl = (int)(q - s);
                    if (wl > 0 && ln && ln + 1 + wl >= (int)sizeof(line)) {
                        line[ln] = 0; tooltip_row(first ? txt : "", line); first = 0; ln = 0;
                    }
                    if (wl > 0) {
                        if (ln) line[ln++] = ' ';
                        memcpy(line + ln, s, (size_t)wl); ln += wl;
                    }
                    if (!*q) break;
                }
                if (ln) { line[ln] = 0; tooltip_row(first ? txt : "", line); }
            }
            if (click) {
                if (ctrl) query_token_toggle(query, qcap, "type", FPILLS[i].val);
                else {
                    // EXCLUSIF : on efface la cle avant de reposer la valeur -- sauf si cette
                    // pastille etait deja la seule allumee, auquel cas le clic l'eteint.
                    int alone = on && query_key_count(query, "type") == 1;
                    query_key_clear(query, qcap, "type");
                    if (!alone) query_token_toggle(query, qcap, "type", FPILLS[i].val);
                }
                *changed = 1; g_dirty = 1;
            }
        }
        x += pw + FPILLS[i].gap * dpi;
    }
    // Consomme le clic tombe SUR le bandeau : il ne doit pas retomber sur la liste en dessous.
    // Seulement celui-la : consommer tout clic avait rendu muets les clics sur la liste du
    // dessous (en-tetes de section qu'on repliait, lignes qu'on ouvrait a la souris).
    if (click && g_mouse_y >= (int)by && g_mouse_y < (int)(by + bh) &&
        g_mouse_x >= (int)bx && g_mouse_x < (int)(bx + bw)) g_click = 0;
    return cnt;
}

// Module l'alpha d'une couleur (pour le fondu d'ouverture du popup Go To).
Color goa(Color c, float a) { c.a *= a; return c; }
