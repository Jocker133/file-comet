#ifndef EDITFIELD_H
#define EDITFIELD_H

#include "font.h"   // Font

// Widget « champ texte editable » GENERIQUE, SANS proprietaire de buffer : l'etat d'edition
// (curseur + selection + glissement souris) vit dans cette struct, mais le TEXTE reste chez
// l'appelant (P->filter_input, g_tfpop_search, g_tabsw_query, ...). Mutualise le cablage
// clavier/souris jadis duplique champ par champ dans les handlers WM_* de main.c.
// Repose sur textedit.h (mesure/curseur/mots) et utf8.h (edition octet, UTF-8 sain).
typedef struct {
    int caret;              // curseur : offset d'OCTET dans le buffer
    int sel;                // ancre de selection (== caret -> pas de selection)
    int drag;               // glissement souris : 0=aucun, 1=par caractere, 2=par mot
    int word_lo, word_hi;   // mot d'ancrage (pour le glissement par mot)
    float scroll_x;         // decalage horizontal du texte (px) : le dessin (field_text) le tient
                            // pour garder le curseur visible ; la souris en tient compte
} EditField;

// --- Selection ---
int  ef_sel_lo(const EditField *e);
int  ef_sel_hi(const EditField *e);
int  ef_has_sel(const EditField *e);
void ef_clamp(EditField *e, const char *buf);   // borne caret/sel a [0, longueur(buf)]
void ef_collapse(EditField *e);                 // sel = caret (annule la selection, texte intact)
void ef_reset(EditField *e);                    // remet tout a zero (champ vide / reouverture)
void ef_select_all(EditField *e, const char *buf);
void ef_del_sel(EditField *e, char *buf);       // supprime [lo, hi) ; curseur -> lo

// --- Edition (le buffer doit avoir une capacite `cap`, terminateur compris) ---
void ef_insert_cp(EditField *e, char *buf, int cap, unsigned int cp);  // remplace la selection puis insere
void ef_insert_text(EditField *e, char *buf, int cap, const char *s); // idem, pour une CHAINE (collage)
void ef_backspace(EditField *e, char *buf);     // supprime la selection, sinon le caractere a GAUCHE
void ef_delete(EditField *e, char *buf);        // supprime la selection, sinon le caractere a DROITE

// --- Navigation clavier (word = Ctrl enfonce ; extend = Maj enfonce -> etend la selection) ---
void ef_left (EditField *e, const char *buf, int word, int extend);
void ef_right(EditField *e, const char *buf, int word, int extend);
void ef_home (EditField *e, int extend);
void ef_end  (EditField *e, const char *buf, int extend);

// --- Souris (relx = abscisse RELATIVE au debut du champ de texte, sans decalage : il est ajoute ici) ---
void ef_click     (EditField *e, Font *f, const char *buf, float relx);  // pose le curseur + glissement par caractere
void ef_click_word(EditField *e, Font *f, const char *buf, float relx);  // selectionne le mot + glissement par mot
void ef_drag_to   (EditField *e, Font *f, const char *buf, float relx);  // etend la selection selon e->drag

#endif // EDITFIELD_H
