#ifndef COMET_LOGO_H
#define COMET_LOGO_H

// LE LOGO de File Comet, en pixels : un dossier bleu traverse par une comete blanche. Le dossier
// dit "gestionnaire de fichiers" avant meme qu'on lise le nom ; la comete dit lequel.
//
// Une seule source pour toutes les tailles et tous les usages : l'icone de l'executable
// (tools/make_ico.c) et celle de la fenetre (main.c, make_comet_icon). Le dessin est decrit sur
// une grille de 32 x 32 et echantillonne 8 x 8 fois par pixel : les bords restent nets a 16 px
// comme a 256, sans retouche par taille. Le dossier occupe toute la largeur de la grille et
// presque toute sa hauteur, comme les icones systeme : avec une marge, il paraissait plus petit
// que ses voisins dans la barre des taches (20 x 17 px dans une case de 24, contre 24 x 22).
//
// En-tete seul (fonctions statiques) : l'outil make_ico.c se compile sans le reste du projet.

#include <math.h>

#define COMET_LOGO_BODY  0x1C70F2   // bleu de marque : le corps du dossier
#define COMET_LOGO_TAB   0x5C9AF5   // l'onglet, un ton plus clair
#define COMET_LOGO_TAIL  0.55f      // opacite de la trainee blanche

// Dans un rectangle [x0,x1] x [y0,y1] aux coins arrondis de rayon r ?
static int comet_logo_in_rrect(float x, float y, float x0, float y0, float x1, float y1, float r) {
    if (x < x0 || x > x1 || y < y0 || y > y1) return 0;
    float cx = x < x0 + r ? x0 + r : x > x1 - r ? x1 - r : x;
    float cy = y < y0 + r ? y0 + r : y > y1 - r ? y1 - r : y;
    float dx = x - cx, dy = y - cy;
    return dx * dx + dy * dy <= r * r;
}

// Dans le triangle (a, b, c) ?
static int comet_logo_in_tri(float x, float y, float ax, float ay, float bx, float by, float cx, float cy) {
    float d1 = (x - bx) * (ay - by) - (ax - bx) * (y - by);
    float d2 = (x - cx) * (by - cy) - (bx - cx) * (y - cy);
    float d3 = (x - ax) * (cy - ay) - (cx - ax) * (y - ay);
    int neg = d1 < 0 || d2 < 0 || d3 < 0, pos = d1 > 0 || d2 > 0 || d3 > 0;
    return !(neg && pos);
}

// Couleur d'un point de la grille 32 x 32 : rgb (0..1) et couverture a (0..1), peints dans
// l'ordre onglet -> corps -> trainee -> tete.
static void comet_logo_sample(float x, float y, float *r, float *g, float *b, float *a) {
    *r = *g = *b = *a = 0.0f;
    // L'onglet : coin haut-gauche arrondi, bord droit en biais de (11.2, 2) a (14.2, 5.7), puis
    // le haut du dossier jusqu'au bord droit. Son bas passe sous le corps.
    int tab = (comet_logo_in_rrect(x, y, 0.5f, 2.0f, 14.2f, 10.7f, 3.0f) && (y >= 5.7f || x <= 11.2f + (y - 2.0f) * 0.8f)) ||
              comet_logo_in_rrect(x, y, 0.5f, 5.7f, 31.5f, 10.7f, 3.0f);
    if (tab) {
        *r = ((COMET_LOGO_TAB >> 16) & 0xFF) / 255.0f; *g = ((COMET_LOGO_TAB >> 8) & 0xFF) / 255.0f;
        *b = (COMET_LOGO_TAB & 0xFF) / 255.0f; *a = 1.0f;
    }
    if (comet_logo_in_rrect(x, y, 0.5f, 7.6f, 31.5f, 30.0f, 3.0f)) {
        *r = ((COMET_LOGO_BODY >> 16) & 0xFF) / 255.0f; *g = ((COMET_LOGO_BODY >> 8) & 0xFF) / 255.0f;
        *b = (COMET_LOGO_BODY & 0xFF) / 255.0f; *a = 1.0f;
    }
    // La comete : une trainee en pointe vers le bas-gauche, puis la tete pleine par-dessus.
    if (comet_logo_in_tri(x, y, 5.9f, 26.3f, 19.1f, 11.5f, 24.8f, 17.4f)) {
        float t = COMET_LOGO_TAIL;
        *r = *r * (1.0f - t) + t; *g = *g * (1.0f - t) + t; *b = *b * (1.0f - t) + t;
        *a = *a * (1.0f - t) + t;
    }
    float dx = x - 22.0f, dy = y - 14.4f;
    if (dx * dx + dy * dy <= 4.1f * 4.1f) { *r = *g = *b = 1.0f; *a = 1.0f; }
}

// Le logo en `sz` x `sz` pixels dans `bgra` (B, G, R, A ; lignes du haut vers le bas ; alpha
// DROIT, non premultiplie -- ce qu'attendent un .ico et CreateIconIndirect).
static void comet_logo_raster(unsigned char *bgra, int sz) {
    const int S = 8;   // echantillons par cote de pixel
    float k = 32.0f / (float)sz;
    for (int py = 0; py < sz; py++)
        for (int px = 0; px < sz; px++) {
            float pr = 0.0f, pg = 0.0f, pb = 0.0f, pa = 0.0f;   // somme PREMULTIPLIEE
            for (int sy = 0; sy < S; sy++)
                for (int sx = 0; sx < S; sx++) {
                    float r, g, b, a;
                    comet_logo_sample(((float)px + ((float)sx + 0.5f) / S) * k,
                                      ((float)py + ((float)sy + 0.5f) / S) * k, &r, &g, &b, &a);
                    pr += r * a; pg += g * a; pb += b * a; pa += a;
                }
            unsigned char *p = bgra + ((size_t)py * (size_t)sz + (size_t)px) * 4;
            if (pa <= 0.0f) { p[0] = p[1] = p[2] = p[3] = 0; continue; }
            p[0] = (unsigned char)(pb / pa * 255.0f + 0.5f);
            p[1] = (unsigned char)(pg / pa * 255.0f + 0.5f);
            p[2] = (unsigned char)(pr / pa * 255.0f + 0.5f);
            p[3] = (unsigned char)(pa / (float)(S * S) * 255.0f + 0.5f);
        }
}

#endif // COMET_LOGO_H
