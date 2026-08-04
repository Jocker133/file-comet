#include "prof.h"

// Tampon circulaire : une ligne par phase, PROF_WINDOW frames de profondeur.
// Pas d'allocation, pas de verrou -- ce module n'est touche que par le thread UI,
// une frame a la fois.
static float s_ms[PROF_COUNT][PROF_WINDOW];
static float s_cur[PROF_COUNT];   // accumulation de la frame en cours
static int   s_head;              // prochaine case a ecrire
static int   s_n;                 // echantillons valides (monte jusqu'a PROF_WINDOW)

void prof_add(ProfPhase p, double ms) {
    if (p < 0 || p >= PROF_COUNT) return;
    if (ms < 0.0) return;   // horloge non monotone : on ignore plutot que de fausser
    s_cur[p] += (float)ms;
}

void prof_frame_end(void) {
    for (int p = 0; p < PROF_COUNT; p++) {
        s_ms[p][s_head] = s_cur[p];
        s_cur[p] = 0.0f;
    }
    s_head = (s_head + 1) % PROF_WINDOW;
    if (s_n < PROF_WINDOW) s_n++;
}

float prof_avg(ProfPhase p) {
    if (p < 0 || p >= PROF_COUNT || s_n == 0) return 0.0f;
    // Somme en double : PROF_WINDOW additions de flottants courts s'accumulent
    // sans probleme, mais la moyenne sert de base a des comparaisons -- autant ne
    // pas y laisser d'erreur evitable.
    double sum = 0.0;
    for (int i = 0; i < s_n; i++) sum += s_ms[p][i];
    return (float)(sum / (double)s_n);
}

float prof_peak(ProfPhase p) {
    if (p < 0 || p >= PROF_COUNT || s_n == 0) return 0.0f;
    float m = s_ms[p][0];
    for (int i = 1; i < s_n; i++) if (s_ms[p][i] > m) m = s_ms[p][i];
    return m;
}

float prof_last(ProfPhase p) {
    if (p < 0 || p >= PROF_COUNT || s_n == 0) return 0.0f;
    int i = (s_head - 1 + PROF_WINDOW) % PROF_WINDOW;
    return s_ms[p][i];
}

float prof_covered(void) {
    double sum = 0.0;
    for (int p = 0; p < PROF_COUNT; p++)
        if (p != PROF_TOTAL) sum += prof_avg((ProfPhase)p);
    return (float)sum;
}

int prof_frames(void) { return s_n; }

void prof_reset(void) {
    for (int p = 0; p < PROF_COUNT; p++) {
        s_cur[p] = 0.0f;
        for (int i = 0; i < PROF_WINDOW; i++) s_ms[p][i] = 0.0f;
    }
    s_head = 0;
    s_n = 0;
}

const char *prof_name(ProfPhase p) {
    switch (p) {
        case PROF_PRE:     return "preambule";
        case PROF_CONSUME: return "consommation";
        case PROF_FILTER:  return "filtre";
        case PROF_BUILD:   return "construction";
        case PROF_ACTIONS: return "actions";
        case PROF_WATCH:   return "surveillance";
        case PROF_DRAW:    return "dessin";
        case PROF_PRESENT: return "presentation";
        case PROF_TOTAL:   return "TOTAL";
        default:           return "?";
    }
}
