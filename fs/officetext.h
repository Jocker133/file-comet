#ifndef OFFICETEXT_H
#define OFFICETEXT_H

#include <stddef.h>

// LE TEXTE D'UN DOCUMENT OFFICE (docx, xlsx, pptx), sans dependance. Ces fichiers sont des
// archives zip (on sait deja les lire) dont le texte vit dans du XML : word/document.xml,
// xl/sharedStrings.xml, ppt/slides/slideN.xml. On ne fait qu'oter les balises -- un paragraphe
// devient une ligne, une tabulation un espace, les entites reprennent leur caractere. Pas de
// mise en forme, pas de tableaux reconstruits : du texte ou l'on peut chercher.

// Le nom est-il celui d'un document Office qu'on sait lire ? (casse ignoree)
int   officetext_is_name(const char *name);

// Rend le texte (malloc, termine par 0, a liberer par free) ou NULL si le fichier ne s'ouvre pas
// ou n'a pas de texte. `out_len` = longueur en octets.
char *officetext_extract(const char *abs_path, size_t *out_len);

// Pur, expose pour les tests : ote les balises d'un XML Office. Les fermetures de paragraphe
// (w:p, a:p, si) font une ligne ; w:tab un espace ; w:br et a:br une ligne.
char *officetext_strip(const char *xml, size_t n, size_t *out_len);

#endif // OFFICETEXT_H
