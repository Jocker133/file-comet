#ifndef IME_H
#define IME_H

// SAISIE IME (chinois, japonais, coreen...) dans nos champs dessines a la main. Windows affiche
// la composition en cours et la liste des candidats dans ses propres fenetres ; sans indication,
// il les pose dans le coin de la fenetre, loin du champ. Chaque champ qui dessine son curseur le
// signale ici, et la fin de frame place ces fenetres au curseur, a la taille du texte.
// Le texte VALIDE arrive, lui, par WM_CHAR comme une frappe ordinaire.

// Debut de frame : aucun curseur signale pour l'instant.
void ime_frame_begin(void);
// Le champ qui a le focus dessine son curseur en (x, y), hauteur h, coordonnees client.
void ime_caret(float x, float y, float h);
// Fin de frame (thread UI) : applique la position si elle a change. `hwnd` = fenetre principale.
void ime_frame_end(void *hwnd);
// Debut d'une composition (WM_IME_STARTCOMPOSITION) : applique sans attendre la frame.
void ime_on_start(void *hwnd);

#endif // IME_H
