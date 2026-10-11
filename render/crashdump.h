#ifndef CRASHDUMP_H
#define CRASHDUMP_H

// RAPPORT DE PLANTAGE. Un plantage sans rapport est un plantage qu'on ne corrigera jamais : le
// signalement dit "l'application se ferme toute seule", et rien de plus. Windows n'ecrit un
// dump de lui-meme que si une cle de registre l'y autorise -- sur la machine d'un utilisateur,
// elle ne l'est presque jamais, et le dossier CrashDumps reste vide.
//
// On s'en charge donc nous-memes : sur une exception non rattrapee, un minidump est ecrit A
// COTE DE L'EXECUTABLE (la ou vit deja le journal), le journal est vide sur disque, et un
// message dit ou est le rapport et quoi en faire. Puis le processus meurt, comme il l'aurait
// fait de toute facon.
//
// Ce que ca ne couvre pas, et qu'il faut savoir : un debordement de pile (il ne reste pas de
// pile pour ecrire quoi que ce soit), et du code tiers qui appelle ExitProcess ou pose son
// propre filtre. Pour du code tiers charge dans le processus, l'isolation se fait en amont, sur
// son propre thread.

#include <wchar.h>

typedef struct CrashConfig {
    const wchar_t *app_name;      // titre de la boite et sujet des messages
    const wchar_t *dump_prefix;   // rapports : <prefixe>-crash-AAAAMMJJ-hhmmss.dmp
    const wchar_t *log_name;      // journal a joindre au signalement ; NULL = aucun
    const char    *dir;           // dossier des rapports (UTF-8) ; NULL = celui de l'executable
    void (*log)(const char *fmt, ...);   // journal de l'application ; NULL = aucun
    void (*flush)(void);                 // vide le journal sur disque ; NULL = rien a vider
} CrashConfig;

// Installe le filtre. La configuration est copiee.
void crashdump_install(const CrashConfig *cfg);

// Provoque volontairement un plantage. Sert a VERIFIER, sur n'importe quelle machine, que le
// rapport s'ecrit bien (une option de ligne de commande, par exemple). Ne revient jamais.
void crashdump_selftest(void);

#endif // CRASHDUMP_H
