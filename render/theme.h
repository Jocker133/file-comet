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
    Color stripe;      // ligne alternee (alpha)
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
} Theme;

extern const Theme g_themes[];
extern const int   g_theme_count;

// Fond OPAQUE du survol (titres, lignes, fil d'Ariane, fleches, marque-page) : l'accent
// melange a 40% sur le panneau -> #99DEF8 pile sur le theme clair (et un voile d'accent
// coherent sur les themes sombres, puisque calcule depuis panel+accent et non en dur).
Color theme_hover_fill(const Theme *th);

#endif // THEME_H
