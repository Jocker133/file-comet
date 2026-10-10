// render/ui_frame.c -- l'etat de frame du kit d'interface. Voir ui_frame.h.

#include "ui_frame.h"

float g_dpi_scale     = 1.0f;
int   g_mouse_x       = 0, g_mouse_y = 0;
int   g_click         = 0, g_dblclick = 0, g_rclick = 0;
int   g_click_ctrl    = 0, g_click_shift = 0;
int   g_hover_link    = 0;
int   g_hover_text    = 0;

Arena g_frame_arena;
Arena g_small_arena;
Font  g_font;
Font  g_menu_font;
int   g_overlay_start = 0;

int   g_dirty         = 1;
