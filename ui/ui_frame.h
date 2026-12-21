#ifndef UI_FRAME_H
#define UI_FRAME_H

// ETAT DE FRAME DU KIT D'INTERFACE : ce que tout element (carte, bouton, champ...) lit pendant
// le dessin d'une frame -- echelle de l'ecran, souris et clics de la frame, arenes de formes,
// polices. Le KIT le possede (defini dans ui_frame.c) ; l'application le REMPLIT (boucle de
// messages, debut et fin de frame) et le lit comme les elements.
//
// Ce fichier ne depend de rien d'une application : c'est la frontiere du kit. L'etat propre a
// une application (navigation, renommage...) vit dans ses propres en-tetes.

#include "arena.h"   // Arena
#include "font.h"    // Font

// --- Echelle de l'ecran (per-monitor v2) ---
// 1.0 = 96 DPI (100 %), 1.5 = 144 DPI (150 %)... Mise a jour au changement d'ecran. Toutes les
// metriques en pixels "de design" passent par elle, et les polices sont rasterisees a
// (taille_design * g_dpi_scale) : texte net, jamais etire en bitmap.
extern float g_dpi_scale;

// --- Entree (valable pour la frame courante ; remise a zero en fin de frame) ---
extern int g_mouse_x, g_mouse_y;            // position du curseur (pixels client)
extern int g_click, g_dblclick, g_rclick;   // clic gauche / double-clic / clic droit cette frame
extern int g_click_ctrl, g_click_shift;     // modificateurs enfonces lors du clic
extern int g_release;                       // bouton gauche RELACHE cette frame
// Bouton arme par un appui et qui attend le relachement (0 : aucun) -- cf. ButtonStyle.on_release.
// L'application garde la souris capturee tant qu'il est pose (le relachement peut avoir lieu hors
// de la fenetre), le remet a zero si la capture lui est retiree, et a la fin d'une frame de
// relachement (qu'un bouton l'ait pris ou non).
extern unsigned g_btn_armed;
extern int g_hover_link;                    // survol d'un element cliquable -> curseur "main"
extern int g_hover_text;                    // survol d'un champ texte -> curseur I-beam

// --- Rendu (mode immediat : on accumule des Shape puis on les envoie au GPU par bandes) ---
extern Arena g_frame_arena;    // bande principale (police g_font), reconstruite a chaque frame
extern Arena g_small_arena;    // bande de la petite police (g_menu_font)
extern Font  g_font;           // police principale
extern Font  g_menu_font;      // petite police, nette : menus, listes
// Police de TITRES (grande, semi-grasse) et sa bande. Creee seulement quand une vue en a besoin
// (atlas_tex == 0 sinon) : sans elle, la bande reste vide et sa passe ne coute rien.
extern Arena g_title_arena;
extern Font  g_title_font;
extern int   g_overlay_start;  // 1er index des formes d'overlay (menu + popups) dans la bande principale

extern int   g_dirty;          // 1 = il faut redessiner (invalidation de frame)

// --- Animations ---
// g_anim_dt : duree de la frame precedente en secondes, bornee (un delta COURT : un float
// suffit). g_anim_enabled : le reglage de l'utilisateur.
extern float g_anim_dt;
extern int   g_anim_enabled;
// A appeler en debut de chaque frame avec l'heure courante (ms, horloge monotone : cf.
// appwin_clock_ms) : pose g_anim_dt. Borne a 0,1 s -- apres une pause, une animation reprend
// la ou elle en etait au lieu de sauter a sa fin.
void ui_anim_tick(double now_ms);
extern double g_anim_now_ms;   // heure de la frame en cours (ms), posee par ui_anim_tick
// REVEIL : un element qui change avec le TEMPS sans que rien d'autre ne bouge (un curseur qui
// pulse) demande la frame suivante a l'heure voulue, au lieu de redessiner en continu -- au repos,
// une frame par echeance, pas une par periode de la dalle. Oublie a chaque frame : qui veut encore
// etre reveille le redemande. ui_wake_due_ms : ms avant le reveil demande, -1 si aucun.
void   ui_wake_in(double ms);
double ui_wake_due_ms(double now_ms);
// Fait avancer *v vers `target` par lissage exponentiel (ease-out), au meme rythme quelle que
// soit la cadence d'images. `speed` : constante de vitesse (1/s) ; `snap` : ecart sous lequel on
// accroche la cible. Animations coupees : saut immediat. Renvoie 1 tant que ca bouge -- poser
// alors g_dirty pour que la frame suivante continue.
int ui_anim(float *v, float target, float speed, float snap);
// Le meme, pour le PREMIER pas d'une animation qui part du repos : le delta contient alors tout le
// temps ou rien ne bougeait (jusqu'a 0,1 s), et une animation courte serait finie avant d'etre vue.
// Il est ramene a une image de 60 Hz.
int ui_anim_start(float *v, float target, float speed, float snap);

// --- Journal ---
// Le kit n'a pas de journal a lui : l'application y branche le sien. NULL = silence.
extern void (*ui_log)(const char *fmt, ...);

// --- Debut de frame ---
// Oublie ce que la frame precedente avait constate : arenes de formes videes, survols (lien,
// texte) et champ modal remis a zero -- chacun se re-declare pendant le dessin. A appeler
// avant toute emission.
void ui_frame_begin(void);

// --- Champs de saisie du popup MODAL ouvert ---
// A declarer CHAQUE frame par le popup qui en possede (quatre au plus : un popup peut avoir
// plusieurs champs, ou du texte qu'on selectionne). Tant qu'un modal est ouvert, la
// fenetre impose la fleche a tout le reste (cf. appwin_modal_cursor) ; sans ce rectangle, le
// champ du popup n'aurait jamais son I-beam. Il est hit-teste EN DIRECT, a la position reelle
// du pointeur : la position de frame a une image de retard au moment ou Windows demande le
// curseur.
void ui_modal_field(float x, float y, float w, float h);
int  ui_modal_field_hit(int x, int y);   // 1 = (x, y) tombe dans un champ declare cette frame

#endif // UI_FRAME_H
