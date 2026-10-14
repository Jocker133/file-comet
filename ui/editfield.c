#include "editfield.h"
#include "textedit.h"   // tx_caret_at_x, tx_word_bounds, tx_word_left, tx_word_right
#include "utf8.h"       // utf8_prev/next, utf8_insert_cp, utf8_delete_before/at/range
#include <string.h>

int ef_sel_lo(const EditField *e)  { return e->sel < e->caret ? e->sel : e->caret; }
int ef_sel_hi(const EditField *e)  { return e->sel < e->caret ? e->caret : e->sel; }
int ef_has_sel(const EditField *e) { return e->sel != e->caret; }

void ef_clamp(EditField *e, const char *buf) {
    int n = (int)strlen(buf);
    if (e->caret > n) e->caret = n;  if (e->caret < 0) e->caret = 0;
    if (e->sel   > n) e->sel   = n;  if (e->sel   < 0) e->sel   = 0;
}
void ef_collapse(EditField *e)   { e->sel = e->caret; }
void ef_reset(EditField *e)      { e->caret = e->sel = e->drag = 0; e->word_lo = e->word_hi = 0; e->scroll_x = 0.0f; }
void ef_select_all(EditField *e, const char *buf) { e->sel = 0; e->caret = (int)strlen(buf); }

void ef_del_sel(EditField *e, char *buf) {
    int lo = ef_sel_lo(e);
    utf8_delete_range(buf, lo, ef_sel_hi(e));
    e->caret = lo; e->sel = lo;
}

void ef_insert_cp(EditField *e, char *buf, int cap, unsigned int cp) {
    if (ef_has_sel(e)) ef_del_sel(e, buf);          // remplace la selection
    e->caret = utf8_insert_cp(buf, cap, e->caret, cp);
    e->sel = e->caret;
}
// Insere une CHAINE UTF-8 au curseur (remplace la selection s'il y en a une). Les caracteres
// de CONTROLE sont ignores : un collage venu d'ailleurs traine souvent un retour a la ligne
// ou une tabulation, qui n'ont aucun sens dans un champ d'une seule ligne.
void ef_insert_text(EditField *e, char *buf, int cap, const char *s) {
    if (!s || !*s) return;
    if (ef_has_sel(e)) ef_del_sel(e, buf);
    const char *p = s;
    while (*p) {
        unsigned int cp = utf8_decode(&p);
        if (cp < 32 || cp == 127) continue;
        int before = e->caret;
        e->caret = utf8_insert_cp(buf, cap, e->caret, cp);
        if (e->caret == before) break;   // buffer plein : inutile d'insister
    }
    e->sel = e->caret;
}

void ef_backspace(EditField *e, char *buf) {
    if (ef_has_sel(e)) { ef_del_sel(e, buf); return; }
    if (e->caret > 0) e->caret = utf8_delete_before(buf, e->caret);
    e->sel = e->caret;
}
void ef_delete(EditField *e, char *buf) {
    if (ef_has_sel(e)) { ef_del_sel(e, buf); return; }
    if (e->caret < (int)strlen(buf)) utf8_delete_at(buf, e->caret);
    e->sel = e->caret;
}

void ef_left(EditField *e, const char *buf, int word, int extend) {
    if (!extend && ef_has_sel(e)) e->caret = ef_sel_lo(e);   // collapse a gauche de la selection
    else if (word)                e->caret = tx_word_left(buf, e->caret);
    else                          e->caret = utf8_prev(buf, e->caret);
    if (!extend) e->sel = e->caret;                          // Maj : on garde l'ancre (selection)
}
void ef_right(EditField *e, const char *buf, int word, int extend) {
    if (!extend && ef_has_sel(e)) e->caret = ef_sel_hi(e);
    else if (word)                e->caret = tx_word_right(buf, e->caret);
    else                          e->caret = utf8_next(buf, e->caret);
    if (!extend) e->sel = e->caret;
}
void ef_home(EditField *e, int extend)                 { e->caret = 0; if (!extend) e->sel = 0; }
void ef_end (EditField *e, const char *buf, int extend) { int n = (int)strlen(buf); e->caret = n; if (!extend) e->sel = n; }

void ef_click(EditField *e, Font *f, const char *buf, float relx) {
    int off = tx_caret_at_x(f, buf, relx + e->scroll_x);
    e->caret = off; e->sel = off; e->drag = 1;
}
void ef_click_word(EditField *e, Font *f, const char *buf, float relx) {
    int off = tx_caret_at_x(f, buf, relx + e->scroll_x);
    int ws, we; tx_word_bounds(buf, off, &ws, &we);
    e->sel = ws; e->caret = we; e->word_lo = ws; e->word_hi = we; e->drag = 2;
}
void ef_drag_to(EditField *e, Font *f, const char *buf, float relx) {
    int off = tx_caret_at_x(f, buf, relx + e->scroll_x);
    if (e->drag == 2) {   // granularite mot : union du mot courant et du mot d'ancrage
        int ws, we; tx_word_bounds(buf, off, &ws, &we);
        e->sel   = ws < e->word_lo ? ws : e->word_lo;
        e->caret = we > e->word_hi ? we : e->word_hi;
    } else {
        e->caret = off;   // l'ancre (sel) ne bouge pas
    }
}
