# Kit d'interface

Ce dossier est le **kit d'interface** : tout ce qu'il faut pour une application Windows
dessinee au GPU, en mode immediat, sans dependance externe. Il n'inclut rien hors de lui-meme.

## Regle

**Le kit se modifie dans File Comet, et nulle part ailleurs.** Les autres applications en
embarquent une COPIE dans leur propre depot, ce qui les laisse compilables seules, sans
recuperation au build ni bibliotheque partagee. La copie se met a jour par
`tools/ui-sync.ps1` (dans File Comet) :

```
powershell -ExecutionPolicy Bypass -File tools\ui-sync.ps1 -Target C:\chemin\de\l-application
powershell -ExecutionPolicy Bypass -File tools\ui-sync.ps1 -Target C:\chemin\de\l-application -Check
```

Le script copie le `ui/` du dernier commit de File Comet et pose dans la copie un manifeste
(`ui/.ui-sync` : commit d'origine + empreinte de chaque fichier). A la synchronisation suivante,
il **refuse** si la copie a ete modifiee sur place, et montre la difference : elle est a
rapatrier dans File Comet (ou a abandonner) avant de recommencer. `-Check` dit ou en est la
copie sans rien ecrire.

## Garde-fou

`check.bat` construit la demonstration (`demo/kit_demo.c`) avec les seuls fichiers de ce
dossier, pour les deux backends GPU. S'il casse, le kit depend de quelque chose qui n'est pas
a lui. A lancer apres chaque synchronisation, et dans les tests de chaque application.

## Contenu

| Fichiers | Role |
|---|---|
| `appwin` | Squelette d'application : fenetre, DPI, souris et double-clic, cadre sans barre de titre, redimensionnement, cadence, boucle, passes de rendu |
| `popup` | Comportement commun des popups : un seul a la fois, clic dehors, bande de titre, Echap, survol et molette bloques dessous ; placement dans la fenetre ; animations d'ouverture et de fermeture |
| `scroll` | Zone defilante : decalage borne, molette, barre (glisser, clic sur la piste), garder visible ; styles PANNEAU et CARTE |
| `dropdown` | Liste deroulante : declencheur (PILULE dans une liste de reglages, BOITE a cote de champs) et liste de valeurs (valeur courante allumee, defilement, choix ou fermeture au clic) |
| `ui_frame` | Etat de frame : echelle, souris, clics, arenes de formes, polices, invalidation, horloge des animations, journal |
| `ui` | Formes (`Shape`), primitives de dessin, flux de formes (`ShapeStream`) |
| `widgets`, `metrics.h` | Carte, boutons, ligne de menu, focus clavier, case a cocher, interrupteur, rouet... ; echelle d'espacements |
| `font` | Texte DirectWrite : atlas de glyphes, repli de police systeme (CJK, ecritures complexes), emoji en couleur, ClearType en option |
| `glyphs.h` | Codes des icones Segoe Fluent |
| `theme` | Palettes de couleurs |
| `editfield`, `textedit` | Champ de saisie : curseur, selection, mots, presse-papiers |
| `field` | Champ de saisie dessine : invite, selection (texte blanc sur accent), curseur net, defilement horizontal ; cadre |
| `ime` | Fenetres de l'IME placees au curseur du champ actif |
| `renderer.h`, `renderer_d3d11.cpp`, `renderer_gl.c`, `gl_loader` | Rendu GPU : Direct3D 11 (Windows), OpenGL (base du portage) |
| `crashdump` | Rapport de plantage (minidump + message) |
| `arena`, `utf8` | Allocateur a pile ; UTF-8 |
| `demo/kit_demo.c` | Application minimale : la reference de ce qu'une application doit fournir |

## Ce que l'application fournit

Voir `demo/kit_demo.c` : decrire sa fenetre (`AppWin`), creer ses deux polices et leurs arenes,
dessiner sa frame, traiter ses touches. Le reste vient du kit.
