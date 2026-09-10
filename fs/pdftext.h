#ifndef PDFTEXT_H
#define PDFTEXT_H

#include <stddef.h>

// LE TEXTE D'UN PDF, sans dependance. Un PDF ne contient pas son texte en clair : il le range
// dans des flux compresses (FlateDecode, le meme deflate que le zip -- on a deja l'inflate),
// en octets qui ne sont pas des caracteres mais des CODES propres a chaque police, que seule la
// table ToUnicode de la police ramene a des lettres. Un grep octet a octet n'y trouve rien, et
// le fichier passe meme pour binaire.
//
// Ce que fait l'extracteur : il retrouve les objets par BALAYAGE du fichier ("N G obj"), ce qui
// dispense de lire la table xref -- et survit aux fichiers reparés ou mis a jour par ajout. Il
// ouvre les flux d'objets (ObjStm, PDF 1.5+), remonte le catalogue jusqu'aux pages dans l'ordre,
// resout les polices de chaque page (ToUnicode, encodage WinAnsi, /Differences pour les noms de
// glyphes courants), puis INTERPRETE les flux de contenu : Tj, TJ, ' et " posent du texte ; Td,
// T*, Tm et ET changent de ligne ; les formulaires (Do) sont suivis. Le resultat est de l'UTF-8,
// une ligne par ligne de texte, une ligne vide entre deux pages.
//
// Ce qu'il ne fait pas : les PDF chiffres, les polices CID sans ToUnicode (le texte de ces
// pages manque), les images (un PDF scanne n'a pas de texte -- il rend NULL), les filtres
// autres que Flate. Pur : un tampon en entree, un tampon en sortie, testable seul.

// Rend le texte (malloc, termine par 0, a liberer par free) ou NULL si ce n'est pas un PDF ou
// s'il n'a aucun texte. `out_len` = longueur en octets.
char *pdftext_extract(const unsigned char *buf, size_t len, size_t *out_len);

#endif // PDFTEXT_H
