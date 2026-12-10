#ifndef THEME_H
#define THEME_H

// Une couleur RGBA en flottants 0..1 (comme attendu par le renderer).
typedef struct Color { float r, g, b, a; } Color;

// Eclate une Color en 4 arguments r,g,b,a (pour push_rect/font_emit_* qui prennent des floats).
#define COL(c) (c).r, (c).g, (c).b, (c).a

// Un theme = une palette de couleurs semantiques. Les couleurs en dur du rendu
// sont remplacees par des references a ces champs ; changer de theme = pointer
// sur une autre entree de g_themes.
typedef struct Theme {
    const char *name;
    Color base;        // fond fenetre + en-tete des colonnes + fond du champ d'edition
    Color sidebar;     // barre laterale
    Color panel;       // zone de contenu (liste)
    Color accent;      // ligne focus/renommee + surlignage de selection texte + survol menu
    Color accent_dim;  // ligne selectionnee (sans focus)
    Color hover;       // survol d'une ligne (alpha)
    // Voiles poses sur les lignes de la liste. Chacun porte SON alpha, et les sites de dessin
    // ne le surchargent plus : notre melange est gamma-correct, donc un meme alpha ne donne
    // pas du tout le meme contraste selon le fond. Mesure a 4,5 % : +5 niveaux sur le blanc du
    // theme clair, +38 sur le fond a 28 d'un theme sombre. Sept fois plus fort la ou il faut
    // etre discret -- le zebrage y sautait aux yeux au lieu d'aider a suivre une ligne.
    Color stripe;        // fond d'une ligne sur deux (option "Lignes alternees")
    Color row_rule;      // filet d'un pixel entre deux lignes (dessine PAR-DESSUS la selection)
    Color scroll_track;  // piste de la barre de defilement de la liste
    Color menu_bg;     // fond du menu contextuel
    // Filets de separation (barres entre en-tetes de colonnes, contour de jauge, traits sous
    // un champ). Une COULEUR PAR THEME, et non une teinte attenuee derivee du texte : notre
    // melange est gamma-correct, donc un meme alpha ne produit pas le meme contraste sur fond
    // clair et sur fond sombre. Mesure : text_faint a 45 % laissait le filet a 184 sur un fond
    // a 24, soit aussi lumineux que le texte qu'il separe ; l'alpha qui aurait convenu au
    // sombre (~10 %) rendait le filet invisible en clair. Un seul reglage ne peut pas servir
    // les deux -- c'est exactement ce qu'un champ de theme est fait pour porter.
    Color separator;
    Color text;        // texte clair (titre, en-tetes, champ, curseur, menu)
    Color text_dim;    // texte attenue (chemin, type, date)
    Color text_faint;  // texte tres attenue (taille)
    Color dir;         // nom de dossier
    Color file;        // nom de fichier
    // --- FORME des surfaces (laisses a zero : la forme de base du kit) ---
    // Un theme peut changer la silhouette des popups en plus de leurs couleurs : c'est ce qui
    // fait passer tout le kit (cartes, boutons, menus) d'un design a l'autre sans toucher aux
    // sites de dessin.
    float round;       // multiplicateur des arrondis (cartes, boutons, lignes de menu) ; 0 = 1
    Color card_edge;   // bordure des cartes, opaque ; alpha 0 = text_faint a l'opacite du niveau
    int   lit_soft;    // ligne de menu allumee : accent DOUX + contenu accent (0 : accent plein + blanc)
} Theme;

// Multiplicateur d'arrondi effectif du theme (cf. Theme.round).
static inline float theme_round(const Theme *th) { return th->round > 0.0f ? th->round : 1.0f; }

extern const Theme g_themes[];
extern const int   g_theme_count;

// Fond OPAQUE du survol (titres, lignes, fil d'Ariane, fleches, marque-page) : l'accent
// melange a 40% sur le panneau -> #99DEF8 pile sur le theme clair (et un voile d'accent
// coherent sur les themes sombres, puisque calcule depuis panel+accent et non en dur).
Color theme_hover_fill(const Theme *th);

// Encre d'un petit glyphe pose SUR ce fond de survol (croix d'onglet...). Fond clair : l'accent
// fortement assombri, qui reste dans la teinte. Fond sombre : ce meme accent assombri y devenait
// du noir sur bleu nuit, illisible -- c'est alors le texte du theme, clair. Decide par la
// luminance du fond, pas par le nom du theme.
Color theme_hover_ink(const Theme *th);

// L'accent en tant que TEXTE sur le panneau : sur un fond sombre, l'accent pur est un bleu
// trop profond pour se lire (les en-tetes de la chronologie l'ont montre) ; il est eclairci
// vers le blanc. Sur un fond clair il se lit tel quel. Decide par la luminance du panneau,
// pas par le nom du theme.
Color theme_accent_text(const Theme *th);

// Le zebrage des lignes alternees, RENFORCE de `pct` % (100 = celui du theme). Un ecran en pleine
// lumiere ecrase les faibles ecarts : le voile du theme est multiplie, il garde donc son sens
// (assombrir en clair, eclaircir en sombre). Un theme a zebrage OPAQUE voit sa teinte s'eloigner
// d'autant du fond du panneau.
Color theme_stripe(const Theme *th, int pct);

#endif // THEME_H
