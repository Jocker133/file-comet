#ifndef METRICS_H
#define METRICS_H

// ECHELLE DE L'INTERFACE, par ROLE. En px LOGIQUES : on multiplie par l'echelle de l'ecran a
// l'emploi (`UI_PAD_CARD * dpi`). Un role, une valeur : avant ce fichier, la marge d'une carte
// valait 8, 10 ou 14 selon le popup, et une ligne de menu 24, 25 ou 26 -- sans autre raison que
// l'ordre dans lequel ils avaient ete ecrits.
//
// Les valeurs de menu sont celles du menu de colonnes : lignes de 25 px,
// marge verticale de 5, bandeau de separateur de 10 (filet centre).

#define UI_PAD_CARD       10.0f   // marge interieure d'une carte : palette, dialogue
#define UI_PAD_MENU_V      5.0f   // marge verticale d'un menu (au-dessus de la 1re ligne, sous la derniere)
#define UI_H_MENU_ROW     25.0f   // ligne d'un menu ou d'une liste deroulante
#define UI_H_MENU_SEP     10.0f   // bandeau d'un separateur de menu ; le filet est centre dedans
#define UI_H_PALETTE_ROW  24.0f   // ligne de resultat d'une palette (Aller a)
#define UI_H_FIELD        32.0f   // champ de saisie d'une palette (Commandes, Options)
#define UI_W_BTN_CARD     28.0f   // bouton icone pose dans une carte (cf. BTN_CARD)

#define UI_POPUP_MARGIN    4.0f   // ecart minimal entre un popup et le bord de la fenetre (popup_place)

// Interrupteur (cf. toggle_switch) : piste en pilule, pouce rond CENTRE dans l'arrondi de
// chaque bout (sa course vaut donc UI_W_SWITCH - UI_H_SWITCH), qui grossit sous la souris.
#define UI_W_SWITCH       41.0f
#define UI_H_SWITCH       22.0f
#define UI_SWITCH_KNOB    16.0f
#define UI_SWITCH_KNOB_HOT 18.0f

// Pas-a-pas (cf. stepper_box) : un seul bloc cerne [ - | valeur | + ].
#define UI_H_STEPPER      22.0f
#define UI_W_STEPPER_BTN  30.0f   // bouton, lisere compris
#define UI_W_STEPPER_VAL 102.0f   // case de la valeur (s'elargit pour une valeur plus longue)

// Curseur a glisser (cf. slider_box) : piste en pilule, poignee ronde qui deborde de la piste.
#define UI_W_SLIDER      160.0f
#define UI_H_SLIDER       12.0f
#define UI_SLIDER_THUMB   20.0f

// Fleche "remettre par defaut" (cf. reset_icon) : son centre a UI_RESET_GAP du bord gauche du
// controle qu'elle accompagne ; UI_W_RESET x UI_H_RESET = zone cliquable (et fond au survol).
#define UI_RESET_GAP      20.0f
#define UI_W_RESET        26.0f
#define UI_H_RESET        22.0f

// Ligne de menu (cf. menu_row) : abscisses comptees depuis le bord gauche du menu.
#define UI_MENU_SEL_X      4.0f   // retrait lateral du surlignage
#define UI_MENU_SEL_R      5.0f   // rayon du surlignage
#define UI_MENU_SEP_X      8.0f   // retrait lateral du filet de separateur
#define UI_MENU_ICON_X    10.0f   // debut de la cellule d'icone...
#define UI_MENU_ICON_W    22.0f   // ...et sa largeur (glyphe centre dedans)
#define UI_MENU_LABEL_X   14.0f   // libelle, menu sans icones
#define UI_MENU_PAD_R     12.0f   // marge droite du contenu (raccourci, case, chevron)

#endif // METRICS_H
