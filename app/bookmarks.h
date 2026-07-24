#ifndef BOOKMARKS_H
#define BOOKMARKS_H

// Marque-pages (bookmarks) : dossiers / fichiers / lecteurs epingles par l'utilisateur.
// Ce module = le MODELE DE DONNEES uniquement (le store + les helpers). Le RENDU
// (section dans la sidebar, bouton de la barre d'outils, popup de confirmation) reste
// dans main.c et passe par les declarations ci-dessous.

#define BOOKMARK_MAX 128

typedef struct {
    char  path[1024];
    char  label[80];
    int   is_thispc;        // 1 = marque-page de la vue "Ce PC" (icone glyphe, pas atlas)
    float u0, v0, u1, v1;   // UV de l'icone (si !is_thispc)
} Bookmark;

// Etat global du module (defini dans bookmarks.c ; lu par le rendu dans main.c).
extern Bookmark g_bm[BOOKMARK_MAX];
extern int      g_bm_n;
extern int      g_bm_collapsed;     // section "Marque-pages" repliee dans la sidebar
extern int      g_bm_confirm;       // popup "retirer ce marque-page ?" ouvert
extern int      g_bm_confirm_idx;   // index du marque-page concerne
extern float    g_bm_confirm_x, g_bm_confirm_y;   // ancre du popup (icone poubelle)

// Libelle d'affichage d'un chemin : label de lecteur "(X:)", "Ce PC", sinon dernier composant.
void bm_make_label(const char *path, char *out, int cap);

int  bookmark_find(const char *path);    // index dans g_bm, ou -1 si absent
void bookmark_remove(int idx);
void bookmark_toggle(const char *path);  // epingle si absent, retire si deja present

// Geometrie du popup de confirmation (carte + boutons Oui/Annuler) depuis son ancre.
void bm_confirm_geom(int w, int h, float *px, float *py, float *pw, float *ph,
                     float *ox, float *oy, float *ow, float *oh,
                     float *ax, float *ay, float *aw, float *ah);

#endif // BOOKMARKS_H
