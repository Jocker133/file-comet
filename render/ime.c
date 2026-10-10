// app/ime.c -- placement des fenetres de l'IME au curseur du champ actif. Voir ime.h.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <imm.h>
#include "ime.h"

#pragma comment(lib, "imm32.lib")

static int   g_has;               // un curseur a ete signale cette frame
static float g_x, g_y, g_h;       // ... ou
static int   g_ax = -1, g_ay = -1, g_ah = -1;   // derniere position APPLIQUEE (px entiers)

void ime_frame_begin(void) { g_has = 0; }

void ime_caret(float x, float y, float h) {
    g_has = 1; g_x = x; g_y = y; g_h = h;
}

static void apply(HWND hwnd, int force) {
    if (!g_has) return;   // aucun champ actif : l'IME garde sa derniere position
    int x = (int)(g_x + 0.5f), y = (int)(g_y + 0.5f), h = (int)(g_h + 0.5f);
    if (!force && x == g_ax && y == g_ay && h == g_ah) return;
    HIMC imc = ImmGetContext(hwnd);
    if (!imc) return;     // pas d'IME sur ce thread (disposition latine) : rien a placer
    // Composition : le texte en cours de saisie s'ecrit AU curseur.
    COMPOSITIONFORM cf;
    cf.dwStyle = CFS_POINT;
    cf.ptCurrentPos.x = x; cf.ptCurrentPos.y = y;
    SetRectEmpty(&cf.rcArea);
    ImmSetCompositionWindow(imc, &cf);
    // Candidats : sous la ligne, sans jamais la recouvrir (CFS_EXCLUDE ecarte ce rectangle).
    CANDIDATEFORM cand;
    cand.dwIndex = 0;
    cand.dwStyle = CFS_EXCLUDE;
    cand.ptCurrentPos.x = x; cand.ptCurrentPos.y = y + h;
    cand.rcArea.left = x; cand.rcArea.top = y; cand.rcArea.right = x + 1; cand.rcArea.bottom = y + h;
    ImmSetCandidateWindow(imc, &cand);
    // Police de composition a la hauteur de NOTRE texte : sinon l'IME ecrit en police systeme,
    // plus grande ou plus petite que le champ dans lequel le texte va atterrir.
    LOGFONTW lf;
    ZeroMemory(&lf, sizeof(lf));
    lf.lfHeight = -h;
    lf.lfCharSet = DEFAULT_CHARSET;
    lstrcpynW(lf.lfFaceName, L"Segoe UI", LF_FACESIZE);
    ImmSetCompositionFontW(imc, &lf);
    ImmReleaseContext(hwnd, imc);
    g_ax = x; g_ay = y; g_ah = h;
}

void ime_frame_end(void *hwnd) { apply((HWND)hwnd, 0); }
void ime_on_start(void *hwnd)  { apply((HWND)hwnd, 1); }
