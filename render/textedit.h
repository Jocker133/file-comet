#ifndef TEXTEDIT_H
#define TEXTEDIT_H

#include "font.h"   // Font, font_text_width

// Helpers GENERIQUES d'edition d'un champ texte (curseur / selection), partages par tous les
// champs de saisie de l'app (filtre du panneau, "Aller a...", popup filtre-type, popup selecteur
// d'onglet...). Aucune dependance a un etat global : on passe la police et la chaine UTF-8.
// (Avant, ces fonctions etaient dupliquees/codees en dur sur g_font dans main.c.)

// Largeur (px) des `n` premiers OCTETS de `s`, dans la police `f`.
float tx_prefix_width(Font *f, const char *s, int n);

// Offset d'octet du curseur sous l'abscisse `x` (relative au debut du texte), dans la police `f`.
int   tx_caret_at_x(Font *f, const char *s, float x);

// Bornes [*start, *end) du "mot" a l'offset `off` : suite de non-espaces, ou suite d'espaces si
// on est sur un espace. Les espaces sont ASCII -> bornes sur des frontieres de caractere UTF-8.
void  tx_word_bounds(const char *s, int off, int *start, int *end);

// Bord de mot PRECEDENT / SUIVANT a partir de `off` (Ctrl+gauche / Ctrl+droite).
int   tx_word_left(const char *s, int off);
int   tx_word_right(const char *s, int off);

#endif // TEXTEDIT_H
