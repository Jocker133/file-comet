#ifndef DRAGDROP_H
#define DRAGDROP_H

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

// Drag-and-drop OLE — phase 1 : DROP ENTRANT (recevoir des fichiers de l'Explorateur & co).
// IDropTarget implemente en C pur (vtable a la main, comme IContextMenu dans shellmenu.c).
// La fenetre ENTIERE est enregistree comme cible ; le dossier vise (panneau sous la souris)
// est resolu par main.c via les hooks ci-dessous, et surligne par le rendu via l'etat expose.

// A appeler apres la creation de la fenetre (OleInitialize doit avoir ete fait avant).
int  dragdrop_register(HWND hwnd);
void dragdrop_unregister(HWND hwnd);   // attend aussi (3 s au plus) les ecritures de depot en cours
// Fil UI : reprend les depots de fichiers VIRTUELS ecrits en fond (messages, rafraichissement).
void dragdrop_pump(void);

// Coller des fichiers VIRTUELS (presse-papier d'une session Bureau a distance, de RustDesk, d'une
// piece jointe...) dans `dest` (dossier, ou dossier d'archive) : ecrits en fond, comme un depot.
// 1 = pris en charge (ou refuse avec un message), 0 = le presse-papier n'en porte pas.
int  dragdrop_paste_virtual(const char *dest);
// Avancement de la plus ancienne ecriture de fichiers virtuels en cours (depot ou collage), pour
// la carte d'avancement. 1 si une tourne et se montre.
int  dragdrop_progress(char *title, size_t cap, unsigned long long *done, unsigned long long *total, ULONGLONG *t0);
// Annuler sur la carte : l'ecriture s'arrete et retire tout ce qu'elle avait pose.
void dragdrop_cancel(void);

// Demarre un drag OLE SORTANT des chemins donnes (UTF-8). BLOQUE (boucle modale DoDragDrop)
// jusqu'au lacher ; notre fenetre continue de rendre (messages pompes). Les chemins doivent
// etre STABLES pendant l'appel (pas l'arene de frame !). Renvoie 0=annule, 1=copie, 2=deplace.
int  dragdrop_begin(const char *const *paths, int count, HWND hwnd);
// Variante BOUTON DROIT : le lacher n'execute rien, il pose une attente (g_rdrop_*) que
// main.c resout via un menu "Copier ici / Deplacer ici / Annuler" -> dnd_rdrop_finish.
int  dragdrop_begin_right(const char *const *paths, int count, HWND hwnd);

// --- Drop par BOUTON DROIT en attente (pose par dragdrop.c, lu/resolu par main.c) ---
extern int   g_rdrop_pending;        // 1 = un drop droit attend son menu
extern float g_rdrop_x, g_rdrop_y;   // point du lacher (coords CLIENT) = ancre du menu
extern int   g_rdrop_move_default;   // action par defaut (meme lecteur) : 1 = deplacer
void dnd_rdrop_finish(int action);   // 0 = annuler, 1 = copier, 2 = deplacer

// --- Etat courant, lu par le rendu (main.c) ---
extern int  g_dnd_active;          // 1 = un drag OLE avec des fichiers survole la fenetre
extern char g_dnd_target[1024];    // dossier cible resolu (UTF-8) ; vide = pas de cible valide
extern float g_dnd_px, g_dnd_py;   // position du curseur du drag (coords CLIENT, pour le badge)
extern int  g_dnd_effect;          // effet courant : 0 = aucun, 1 = copier, 2 = deplacer

// --- Hooks fournis par main.c (appeles sur le thread UI, pendant le drag) ---
// Resout le dossier cible sous (cx,cy) (coords CLIENT). 1 si cible valide (out rempli).
int  dnd_resolve_target(int cx, int cy, char *out, int cap);
// Redessine (l'etat du drag a change : survol, entree/sortie).
void dnd_repaint(void);
// Apres un drop reussi dans `dest` : rafraichir la vue.
void dnd_after_drop(const char *dest);
// Auto-scroll des listes pres des bords pendant le drag (coords CLIENT).
void dnd_autoscroll(int cx, int cy);
// Molette pendant le drag (coords CLIENT, delta multiple de 120) : defile le panneau vise.
void dnd_wheel(int cx, int cy, int delta);
// Spring-loading : survol prolonge d'une cible dossier = y naviguer (+ touches Espace/Ret.arr.).
void dnd_spring_tick(int cx, int cy);
// Fin du drag : dropped=1 si un depot a eu lieu, 0 sinon (annule/parti) -> restaure la vue.
void dnd_drag_end(int dropped);
// Depot sur une COLLECTION : cible "::col:<id>", ou "::col:new" pour en creer une. Les chemins
// sont RANGES ; rien n'est copie ni deplace, et la source ne doit toucher a rien.
void dnd_drop_collection(const char *dest, const char *const *paths, int n);

#endif // DRAGDROP_H
