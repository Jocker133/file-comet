#ifndef PDFVIEW_H
#define PDFVIEW_H

// Rendu de PDF via le moteur NATIF de Windows (Windows.Data.Pdf, celui des previews
// d'Edge/Explorateur) : aucune dependance externe. Implemente en C++/WinRT-ABI dans
// pdfview.cpp ; tout le travail tourne sur un THREAD MTA dedie (l'attente des operations
// asynchrones WinRT sur notre thread UI STA risquerait l'interblocage), l'appel reste
// donc SYNCHRONE et sur pour l'appelant.

#ifdef __cplusplus
extern "C" {
#endif

// Rasterise la page `page` (0-based) de `path` en largeur ~target_w. Renvoie un buffer
// BGRA 8 bits (a liberer par free()), ou NULL. *out_w/h = dimensions du rendu,
// *out_pages = nombre de pages du document. En cas d'echec, `why` (facultatif) recoit l'etape
// qui a coince et son code d'erreur, pour le journal.
unsigned char *pdfview_render(const wchar_t *path, int page, int target_w,
                              int *out_w, int *out_h, int *out_pages,
                              char *why, int why_cap);

#ifdef __cplusplus
}
#endif

#endif // PDFVIEW_H
