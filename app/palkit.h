#ifndef PALKIT_H
#define PALKIT_H

// Outils de dessin COMMUNS des palettes : Aller a, palette de commandes, Options, liste du fil
// d'Ariane (app/palkit.c). Rien d'etat ici : chaque palette garde le sien.

#include "theme.h"
#include "font.h"
#include "editfield.h"

// Champ d'une palette : les fleches y pilotent la LISTE, le curseur reste en fin de saisie.
EditField *palette_field(EditField *e, const char *buf);

// Couleur des LETTRES TAPEES dans une liste de resultats (`focused` = ligne choisie).
Color hl_letters(const Theme *th, int focused);

// Texte dont la premiere occurrence de `needle` (casse et accents ignores) est en `hl`.
void emit_text_hl(Font *f, const char *s, float x, float ty, Color base, Color hl,
                  const char *needle, float cx, float cy, float cw, float ch);

// La couleur `c`, alpha multiplie par `a` (fondu d'ouverture).
Color goa(Color c, float a);

// Bandeau de PASTILLES de filtre (Fichiers, Dossiers, Images...) : sa hauteur, et son dessin
// qui traite aussi le clic ; `query` est modifie sur place, `*changed` passe a 1 s'il a bouge.
float filter_pills_h(void);
int   draw_filter_pills(const Theme *th, char *query, int qcap, float bx, float by,
                        float bw, float ao, int click, int ctrl, int *changed);

#endif
