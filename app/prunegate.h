#ifndef PRUNEGATE_H
#define PRUNEGATE_H

// PORTE D'ELAGAGE : une marque posee sur un element (couleur de reperage, rang manuel) n'est
// retiree que si DEUX scans successifs du meme dossier ne voient pas l'element.
//
// Pourquoi deux et pas un : beaucoup de logiciels enregistrent en trois temps -- ecrire un fichier
// temporaire, supprimer l'original, renommer le temporaire. Entre les deux derniers, le chemin
// n'existe pas. Le veilleur reagit a la suppression, un scan part, et s'il tombe dans cette
// fenetre il voit le fichier absent. Elaguer sur ce seul scan effacait la marque d'un fichier qui,
// une milliseconde plus tard, etait de nouveau la. Le rapport d'origine venait de fichiers Excel.
//
// Le mecanisme : chaque panneau retient les noms du dernier scan reussi de son dossier. Au scan
// suivant du MEME dossier, l'elagage recoit l'UNION des deux listes -- un element present dans
// l'une ou l'autre survit. Le premier scan d'un dossier n'elague jamais : il n'a rien a quoi se
// comparer, et arriver dans un dossier pendant qu'un fichier s'y reecrit est le meme piege.
//
// Une vraie suppression, elle, est confirmee au scan suivant -- n'importe lequel : un F5, un
// retour dans le dossier, un changement signale par le veilleur. La marque survit un scan de
// plus qu'avant, et c'est tout.
//
// Module PUR (pas de disque, pas d'interface) : testable seul.

typedef struct PruneGate {
    char  dir[1024];   // dossier des noms retenus ("" = rien)
    char *blob;        // noms du dernier scan, mis bout a bout, chacun termine par 0
    int  *off;         // decalage de chaque nom dans blob
    int   n;
} PruneGate;

// Prepare la liste a donner aux elagages pour le scan courant de `dir`, et retient `names` pour
// le prochain. Renvoie -1 si AUCUN elagage ne doit avoir lieu (premier scan de ce dossier, ou
// memoire insuffisante) ; sinon le nombre d'entrees de *out, tableau alloue sur le tas que
// l'appelant libere avec free(). *out contient `names` puis les noms retenus : des doublons
// possibles, sans consequence pour un elagage qui teste l'appartenance.
int  prunegate_step(PruneGate *g, const char *dir, const char *const *names, int n,
                    const char ***out);

void prunegate_free(PruneGate *g);

#endif // PRUNEGATE_H
