#ifndef FIELD_H
#define FIELD_H

// CHAMP DE SAISIE DESSINE. editfield.h porte l'edition (curseur, selection, clavier, souris) ;
// ce module la DESSINE, avec une seule regle pour tous les champs :
//   - invite (text_faint) tant que le champ est vide, meme quand il a le focus ;
//   - selection en accent plein, texte BLANC dedans (comme les champs de Windows) ;
//   - curseur fin et net : un trait de pixels entiers, juste a gauche de la frontiere de glyphe
//     (il ne mord pas la premiere lettre de l'invite) ;
//   - texte trop long : il DEFILE pour garder le curseur visible (EditField.scroll_x).
// Le cadre est a part (field_frame) : beaucoup de champs n'en ont pas (posees sur une palette).

#include "arena.h"
#include "font.h"
#include "theme.h"
#include "editfield.h"

#define UI_FIELD_PAD_X 8.0f   // retrait du texte dans un champ encadre (px logiques)

enum { FIELD_FOCUS = 1 };     // le champ recoit la frappe : selection, curseur, IME

// Texte du champ dans la zone (x, y, w, h) : le texte commence en x, centre verticalement dans
// (y, h), coupe a [x, x + w] et au clip de l'appelant. `e` donne curseur et selection, et garde le
// decalage horizontal ; `hint` (peut etre NULL) s'affiche quand `buf` est vide. Avec FIELD_FOCUS,
// la fenetre de l'IME suit le curseur. `opacity` multiplie tout. Renvoie le nombre de shapes.
int field_text(Arena *a, Font *f, const Theme *th, EditField *e, const char *buf, const char *hint,
               float x, float y, float w, float h, int flags, float opacity,
               float clx, float cly, float clw, float clh, int *cnt);

// Cadre d'un champ (BOITE) : fond, trait d'un pixel net, accent quand il a le focus. C'est aussi le
// cadre d'une liste deroulante posee a cote (cf. DROP_BOX).
int field_frame(Arena *a, const Theme *th, float x, float y, float w, float h, int focused,
                float opacity, float clx, float cly, float clw, float clh, int *cnt);

#endif // FIELD_H
