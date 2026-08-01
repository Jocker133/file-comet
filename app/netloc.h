#ifndef NETLOC_H
#define NETLOC_H

// Emplacements reseau AJOUTES A LA MAIN. L'enumeration (fs/shares.c) ne trouve que les
// serveurs deja connus par une lettre montee ; elle ne peut rien deviner d'un serveur dont
// l'utilisateur est le seul a connaitre l'adresse. Ce module garde la liste qu'il saisit,
// persistee avec le reste des reglages -- meme role que les marque-pages, pour le reseau.
//
// Ce module est du MODELE PUR : pas d'appel systeme, pas d'I/O, pas de rendu. C'est ce qui
// permet de tester la validation directement dans fc_tests.exe.

#define NETLOC_MAX 32

typedef struct NetLoc {
    char  path[1024];       // "\\serveur\partage" (eventuellement avec des sous-dossiers)
    char  label[80];        // libelle affiche, derive du chemin
    float u0, v0, u1, v1;   // UV de l'icone, remplis par la couche d'affichage
} NetLoc;

extern NetLoc g_nl[NETLOC_MAX];
extern int    g_nl_n;

// Un chemin saisi est-il utilisable ? Exige la forme "\\serveur\partage" : deux antislashs de
// tete, un nom de serveur, puis au moins un composant. Refuse les jokers, qui n'ont aucun sens
// pour un emplacement fixe et feraient echouer l'ouverture de facon obscure.
// Renvoie 1 si valide. Logique PURE (aucun acces au reseau : on ne teste pas l'existence ici,
// ce serait un aller-retour bloquant sur la saisie).
int  netloc_path_valid(const char *path);

// Nettoie une saisie : espaces de bord retires, "/" convertis en "\", antislashs de fin
// retires, doublons internes reduits (sauf les deux de tete). Ecrit dans `out`.
void netloc_normalize(const char *in, char *out, int cap);

// Libelle d'affichage : "partage (serveur)" -- deux serveurs peuvent exposer le meme nom.
void netloc_make_label(const char *path, char *out, int cap);

int  netloc_find(const char *path);        // index, ou -1
int  netloc_add(const char *path);         // 1 si ajoute ; 0 si invalide, doublon ou liste pleine
void netloc_remove(int idx);

#endif // NETLOC_H
