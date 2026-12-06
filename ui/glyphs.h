#ifndef GLYPHS_H
#define GLYPHS_H

// Codepoints d'icones de la police "Segoe Fluent Icons" / "Segoe MDL2 Assets" (glyphes
// vectoriels rendus via font_emit_icon*). Vocabulaire d'icones partage de l'UI (barre d'outils,
// barre du bas, popup taille d'affichage). Distinct de icons.h (atlas d'icones SHELL par fichier).
// Extrait de main.c pour etre partage avec ui/widgets.c.

#define ICON_BACK     0xE72B
#define ICON_FORWARD  0xE72A
#define ICON_UP       0xE74A
#define ICON_CHEVRON_UP   0xE70E   // chevron haut (fleche de tri ascendant)
#define ICON_FILTER   0xE71C   // entonnoir (filtre par type)
#define ICON_ADD      0xE710   // "+" (nouvel onglet)
#define ICON_CHECK    0xE73E   // coche
#define ICON_CLOUD    0xE753   // nuage (dossiers synchronises, fichiers en ligne seulement)
#define ICON_CANCEL   0xE711   // croix (tout decocher)
#define ICON_CLOSE    0xE8BB   // fermer
// --- Barre du bas (compteurs + ordre dossiers/fichiers + taille d'affichage) ---
#define ICON_BFOLDER  0xE8B7   // dossier (compteur de dossiers)
#define ICON_BFILE    0xE7C3   // page/fichier (compteur de fichiers)
#define ICON_ORDER    0xE8CB   // tri (bascule ordre dossiers/fichiers)
#define ICON_VIEWPHOTO 0xE8B9  // image/photo (modes "icones")
#define ICON_VIEWCOL  0xF246   // colonnes
#define ICON_VIEWLIST 0xE8FD   // liste
#define ICON_VIEWDET  0xE9D5   // details (liste detaillee)
#define ICON_CHEVRON_LEFT  0xE76B   // chevron gauche (double chevron du menu de colonnes)
#define ICON_CHEVRON_RIGHT 0xE76C   // chevron droite (sous-menu replie / sections sidebar / inspector)
#define ICON_CHEVRON_DOWN  0xE70D   // chevron bas (sous-menu deplie / fleche nav / inspector)
// --- Inspector (preview) ---
#define ICON_I_AUTO   0xE8A9   // placement automatique (droite ou bas selon l'espace)
#define ICON_I_RIGHT  0xE90D   // forcer a droite (dock right)
#define ICON_I_BOTTOM 0xE90E   // forcer en bas (dock bottom)
#define ICON_I_FIT    0xE9A6   // zoom : ajuster a la fenetre (sans agrandir)
#define ICON_I_FILL   0xE740   // zoom : remplir la fenetre (agrandissement permis)
#define ICON_I_INFO   0xE946   // bascule carte d'infos basique <-> complete
#define ICON_I_GRID   0xF0E2   // grille des pixels du fichier (zoom fort)
// --- Boutons de fenetre (frame custom, glyphes Segoe MDL2 "Chrome*") ---
#define ICON_WIN_MIN     0xE921   // reduire
#define ICON_WIN_MAX     0xE922   // agrandir (carre)
#define ICON_WIN_RESTORE 0xE923   // restaurer (2 carres)
#define ICON_WIN_CLOSE   0xE8BB   // fermer (croix)

// Rotation de l'apercu. Paire MIROIR voisine de l'icone de recadrage dans la police : les
// concepteurs y ont groupe les outils d'image, contrairement aux fleches courbes de la plage
// E10x qui vivent parmi les icones d'historique.
// Ecran : "mettre par defaut", c'est valoir pour l'application entiere et non pour ce dossier.
// L'icone de la vue Details disait "liste detaillee", ce qui n'est pas du tout la meme chose.
#define ICON_MONITOR 0xE7F4   // moniteur / affichage

#define ICON_I_ROT_R 0xE7A6   // quart de tour horaire
#define ICON_I_ROT_L 0xE7A7   // quart de tour antihoraire

// Lecture d'une animation / d'une video.
#define ICON_I_PLAY  0xE768   // lecture
#define ICON_I_PAUSE 0xE769   // pause
#define ICON_I_PREV  0xE892   // image precedente
#define ICON_I_NEXT  0xE893   // image suivante
#define ICON_I_VOLUME 0xE767  // son actif
#define ICON_I_MUTE   0xE74F  // son coupe
#define ICON_I_VOL1   0xE993  // haut-parleur, niveau bas
#define ICON_I_VOL2   0xE994  //               niveau moyen
#define ICON_I_VOL3   0xE995  //               niveau haut

// --- Barre laterale, marque-pages, Aller a ---
#define ICON_THISPC     0xE977   // "Ce PC" (tour + ecran)
#define ICON_BOOKMARK      0xE734   // etoile contour : marque-page INACTIF (page non epinglee)
#define ICON_BOOKMARK_FILL 0xE735   // etoile pleine : marque-page ACTIF (page epinglee)
#define ICON_TRASH         0xE74D   // poubelle : retirer un marque-page
#define ICON_SB_QUICKACCESS 0xE8B7  // dossier : en-tete "Acces rapide" dans la sidebar
#define ICON_STORAGE       0xEDA2   // disque dur : en-tete "Stockage" du popup Go To
#define ICON_CLOCK         0xE81C   // horloge/historique : en-tete "Recents" du popup Go To
#define ICON_NETWORK       0xE968   // reseau : dialogue d'ajout d'un emplacement reseau
#define ICON_LOCK          0xE72E   // cadenas : dialogue de connexion a un serveur
#define ICON_TAG          0xE8EC   // etiquette : les collections, vues comme des etiquettes

#endif // GLYPHS_H
