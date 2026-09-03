#ifndef CRASHDUMP_H
#define CRASHDUMP_H

// RAPPORT DE PLANTAGE. Un plantage sans rapport est un plantage qu'on ne corrigera jamais : le
// signalement dit "l'application se ferme toute seule", et rien de plus. Windows n'ecrit un
// dump de lui-meme que si une cle de registre l'y autorise -- sur la machine d'un utilisateur,
// elle ne l'est presque jamais, et le dossier CrashDumps reste vide.
//
// On s'en charge donc nous-memes : sur une exception non rattrapee, un minidump est ecrit A
// COTE DE L'EXECUTABLE (la ou vit deja fc_debug.log), le journal est vide sur disque, et un
// message dit ou est le rapport et quoi en faire. Puis le processus meurt, comme il l'aurait
// fait de toute facon.
//
// Ce que ca ne couvre pas, et qu'il faut savoir : un debordement de pile (il ne reste pas de
// pile pour ecrire quoi que ce soit), et une extension tierce qui appelle ExitProcess ou pose
// son propre filtre. Pour les extensions du menu contextuel, l'isolation se fait en amont, sur
// leur thread (cf. shellmenu.c).

// Installe le filtre. `exe_dir` = dossier ou ecrire les rapports (UTF-8) ; NULL = celui de
// l'executable.
void crashdump_install(const char *exe_dir);

// Provoque volontairement un plantage. Sert a VERIFIER, sur n'importe quelle machine, que le
// rapport s'ecrit bien -- "--crash-test" en ligne de commande. Ne revient jamais.
void crashdump_selftest(void);

#endif // CRASHDUMP_H
