// ui/crashdump.c -- minidump sur exception non rattrapee. Voir crashdump.h.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dbghelp.h>
#include <stdio.h>
#include <string.h>
#include "crashdump.h"
#include "arena.h"      // ARENA_EXC_CODE

#pragma comment(lib, "dbghelp.lib")

static wchar_t g_dump_dir[1024] = L"";
static wchar_t g_app_name[64]   = L"Application";
static wchar_t g_prefix[64]     = L"app";
static wchar_t g_join[160]      = L"";   // "Joignez-le ... a votre signalement."
static void (*g_log)(const char *fmt, ...);
static void (*g_flush)(void);
#define CLOG(...) do { if (g_log) g_log(__VA_ARGS__); } while (0)
// RESERVE DE SECOURS. Quand la memoire manque, le rapport en manque aussi : MiniDumpWriteDump
// echouait deux fois sur trois (E_OUTOFMEMORY), mesure sous un plafond de memoire engagee. On
// engage donc au demarrage un bloc qu'on ne touche jamais (des pages engagees jamais ecrites ne
// coutent pas de RAM, seulement leur part du plafond), et le filtre le rend a Windows avant
// toute chose. Avec elle : quatre rapports sur cinq, et la boite de message a chaque fois.
#define CRASH_RESERVE (16u << 20)
static void *g_crash_reserve = NULL;

static DWORD WINAPI crash_box_thread(LPVOID text) {
    MessageBoxW(NULL, (const wchar_t *)text, g_app_name, MB_OK | MB_ICONERROR | MB_SETFOREGROUND | MB_TOPMOST);
    return 0;
}

// FIL RAPPORTEUR. Le rapport s'ecrivait sur le fil qui venait de planter. Or quand la memoire
// manque, la cause la plus frequente de mort est un DEBORDEMENT DE PILE : la pile grandit en
// engageant des pages a la demande, le systeme les refuse, et le fil n'a plus de quoi executer
// quoi que ce soit -- ni MiniDumpWriteDump, ni nos quelques Ko de tampons. Mesure sous plafond :
// la plupart de ces morts etaient SILENCIEUSES (0xC00000FD, sans rapport ni message).
//
// Le travail est donc fait par un fil cree au demarrage, avec une pile DEJA engagee, qui dort
// sur un evenement. Le fil fautif ne fait que noter l'exception, le reveiller et attendre : de
// quoi tenir dans les quelques pages que le systeme lui laisse apres un debordement.
#define CRASH_REPORTER_STACK (256u << 10)
static HANDLE g_rep_go = NULL, g_rep_done = NULL;
static DWORD  g_rep_tid = 0;                       // le rapporteur lui-meme
static EXCEPTION_POINTERS *volatile g_rep_ep = NULL;
static volatile DWORD g_rep_fault_tid = 0;         // le fil qui a plante

// Ecrit le rapport de l'exception `ep`, survenue sur le fil `tid`, et affiche le message.
// `own_thread` : on tourne sur le rapporteur (pile saine) ; sinon sur le fil fautif lui-meme.
// Limite connue : le journal (g_log) passe par un FILE* et son verrou. Si le fil fautif est mort
// EN PLEINE ecriture du journal, le rapporteur attendrait ce verrou indefiniment. Le dump, ecrit
// avant toute ligne de journal, est alors deja sur le disque.
static void crash_report(EXCEPTION_POINTERS *ep, DWORD tid, int own_thread) {
    if (g_crash_reserve) { VirtualFree(g_crash_reserve, 0, MEM_RELEASE); g_crash_reserve = NULL; }
    // Dans l'ordre du plus utile au moins utile, sans rien allouer sur le tas : l'etat du
    // processus est inconnu.
    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t path[1200];
    _snwprintf_s(path, 1200, _TRUNCATE, L"%ls\\%ls-crash-%04d%02d%02d-%02d%02d%02d.dmp",
                 g_dump_dir, g_prefix, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);

    int written = 0;
    HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        MINIDUMP_EXCEPTION_INFORMATION mei;
        mei.ThreadId = tid;   // le fil FAUTIF, pas forcement celui-ci
        mei.ExceptionPointers = ep;
        mei.ClientPointers = FALSE;
        // Piles, registres, modules, threads, handles, et la memoire que les piles designent :
        // de quoi lire OU et POURQUOI, pour quelques centaines de kilo-octets. Surtout PAS les
        // segments de donnees : ils embarquent nos tableaux statiques (la table des couleurs
        // seule pese 4 Mo) et faisaient un rapport de 18 Mo mesures -- qu'on ne peut plus
        // joindre a un signalement, donc qui ne sert a rien.
        MINIDUMP_TYPE mt = (MINIDUMP_TYPE)(MiniDumpNormal | MiniDumpWithIndirectlyReferencedMemory |
                                           MiniDumpWithHandleData | MiniDumpWithThreadInfo);
        written = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), h, mt,
                                    ep ? &mei : NULL, NULL, NULL) ? 1 : 0;
        CloseHandle(h);
    }

    // Le journal d'abord dans le fichier : c'est lui qui dit ce que l'app faisait juste avant.
    char pathu[1200]; WideCharToMultiByte(CP_UTF8, 0, path, -1, pathu, sizeof(pathu), NULL, NULL);
    unsigned code = ep && ep->ExceptionRecord ? (unsigned)ep->ExceptionRecord->ExceptionCode : 0u;
    void *addr = ep && ep->ExceptionRecord ? ep->ExceptionRecord->ExceptionAddress : NULL;
    CLOG("PLANTAGE : exception 0x%08X a %p -- rapport %s : %s", code, addr, written ? "ecrit" : "NON ecrit", pathu);
    // Arena qui n'a pas pu grandir (cf. arena.h) : le chiffre utile est dans les parametres.
    // Un "memoire epuisee" sans tailles ne dirait pas si l'on a demande 4 Ko ou 3 Go -- la
    // difference entre une machine a bout et un calcul de taille absurde chez nous.
    int oom = (code == ARENA_EXC_CODE && ep->ExceptionRecord->NumberParameters >= 5);
    if (oom) {
        const ULONG_PTR *ip = ep->ExceptionRecord->ExceptionInformation;
        static const char *why[] = { "?", "reservation d'adresses refusee", "reserve de l'arene depassee",
                                     "pages refusees par le systeme (memoire engagee epuisee)",
                                     "allocation sur le tas refusee (memoire epuisee)" };
        CLOG("PLANTAGE : %s -- %s : %llu octets demandes, %llu engages, %llu reserves, erreur %llu",
            ip[0] == ARENA_FAIL_HEAP ? "tas" : "arene", why[ip[0] <= 4 ? ip[0] : 0], (unsigned long long)ip[1], (unsigned long long)ip[2],
            (unsigned long long)ip[3], (unsigned long long)ip[4]);
    }
    if (g_flush) g_flush();

    wchar_t msg[1600];
    if (oom && (ep->ExceptionRecord->ExceptionInformation[0] == ARENA_FAIL_COMMIT ||
                ep->ExceptionRecord->ExceptionInformation[0] == ARENA_FAIL_HEAP))
        _snwprintf_s(msg, 1600, _TRUNCATE,
            L"%ls s'est arrete : Windows n'avait plus de memoire a lui donner.\n\n"
            L"Fermer d'autres applications, ou agrandir le fichier d'echange, peut suffire.\n\n"
            L"Rapport : %ls\n\n%ls",
            g_app_name, written ? path : L"(non ecrit)", g_join);
    // Pile epuisee : sous manque de memoire c'est la mort la plus frequente -- la pile grandit en
    // engageant des pages, et le systeme les refuse bien avant sa vraie limite. Le dire autrement
    // qu'avec un code hexadecimal.
    else if (code == 0xC00000FDu)
        _snwprintf_s(msg, 1600, _TRUNCATE,
            L"%ls s'est arrete : sa pile d'execution s'est epuisee.\n\n"
            L"Le plus souvent, Windows n'avait plus de memoire a lui donner : fermer d'autres "
            L"applications peut suffire.\n\nRapport : %ls\n\n%ls",
            g_app_name, written ? path : L"(non ecrit)", g_join);
    else if (written)
        _snwprintf_s(msg, 1600, _TRUNCATE,
            L"%ls s'est arrete de facon inattendue (exception 0x%08X).\n\n"
            L"Un rapport a ete ecrit :\n%ls\n\n%ls", g_app_name, code, path, g_join);
    else
        _snwprintf_s(msg, 1600, _TRUNCATE,
            L"%ls s'est arrete de facon inattendue (exception 0x%08X).\n\n"
            L"Le rapport n'a pas pu etre ecrit dans :\n%ls", g_app_name, code, g_dump_dir);
    // Le message s'affiche depuis un AUTRE thread, pendant que celui-ci attend sans distribuer
    // de messages. Affiche ici, sa boucle modale redessinait notre fenetre cassee, qui replantait
    // aussitot -- le message disparaissait avant d'etre lu.
    // (Le rapporteur EST cet autre fil : il affiche lui-meme.)
    if (own_thread) { crash_box_thread(msg); return; }
    HANDLE box = CreateThread(NULL, 0, crash_box_thread, msg, 0, NULL);
    if (box) { WaitForSingleObject(box, INFINITE); CloseHandle(box); }
    else     crash_box_thread(msg);   // plus de quoi creer un thread : tant pis, sur place
}

static DWORD WINAPI crash_reporter(LPVOID unused) {
    (void)unused;
    WaitForSingleObject(g_rep_go, INFINITE);
    crash_report(g_rep_ep, g_rep_fault_tid, 1);
    SetEvent(g_rep_done);
    return 0;
}

static LONG WINAPI crash_filter(EXCEPTION_POINTERS *ep) {
    static volatile LONG s_once = 0;
    if (InterlockedExchange(&s_once, 1)) {
        // Deuxieme exception. Sur le rapporteur lui-meme : plus personne pour ecrire, on arrete.
        // Sur un autre fil : on attend -- le premier rapport s'acheve en terminant le processus.
        if (!g_rep_go || GetCurrentThreadId() == g_rep_tid) TerminateProcess(GetCurrentProcess(), 3);
        Sleep(INFINITE);
    }
    unsigned code = ep && ep->ExceptionRecord ? (unsigned)ep->ExceptionRecord->ExceptionCode : 0u;
    if (g_rep_go) {
        g_rep_ep = ep;
        g_rep_fault_tid = GetCurrentThreadId();
        SetEvent(g_rep_go);
        WaitForSingleObject(g_rep_done, INFINITE);
    } else {
        crash_report(ep, GetCurrentThreadId(), 0);   // pas de rapporteur (creation refusee)
    }
    // On termine NOUS-MEMES. "EXECUTE_HANDLER" ne suffit pas : levee pendant le traitement d'un
    // message de fenetre, l'exception est avalee par le rappel de fenetre, et l'application
    // reprenait -- pour replanter a l'image suivante. Mesure : une trentaine de rapports en
    // quelques secondes, jusqu'au debordement de pile.
    TerminateProcess(GetCurrentProcess(), code ? code : 3);
    return EXCEPTION_EXECUTE_HANDLER;
}

void crashdump_install(const CrashConfig *cfg) {
    if (cfg->app_name)    wcsncpy_s(g_app_name, 64, cfg->app_name, _TRUNCATE);
    if (cfg->dump_prefix) wcsncpy_s(g_prefix, 64, cfg->dump_prefix, _TRUNCATE);
    if (cfg->log_name) _snwprintf_s(g_join, 160, _TRUNCATE, L"Joignez-le, avec %ls, a votre signalement.", cfg->log_name);
    else               wcsncpy_s(g_join, 160, L"Joignez-le a votre signalement.", _TRUNCATE);
    g_log = cfg->log; g_flush = cfg->flush;
    const char *exe_dir = cfg->dir;
    if (exe_dir && exe_dir[0]) {
        MultiByteToWideChar(CP_UTF8, 0, exe_dir, -1, g_dump_dir, 1024);
    } else {
        DWORD n = GetModuleFileNameW(NULL, g_dump_dir, 1024);
        wchar_t *bs = (n > 0 && n < 1024) ? wcsrchr(g_dump_dir, L'\\') : NULL;
        if (bs) *bs = 0; else wcscpy_s(g_dump_dir, 1024, L".");
    }
    // Pas de boite d'erreur systeme par-dessus la notre, et les erreurs de lecteur (disque
    // retire) restent des erreurs de fonction, pas des dialogues bloquants.
    SetErrorMode(SetErrorMode(0) | SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    SetUnhandledExceptionFilter(crash_filter);
    g_crash_reserve = VirtualAlloc(NULL, CRASH_RESERVE, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    // Rapporteur : sa pile (taille passee SANS STACK_SIZE_PARAM_IS_A_RESERVATION = pages engagees
    // tout de suite) existe deja le jour ou la memoire manque.
    g_rep_go   = CreateEventW(NULL, TRUE, FALSE, NULL);
    g_rep_done = CreateEventW(NULL, TRUE, FALSE, NULL);
    HANDLE rt = (g_rep_go && g_rep_done)
              ? CreateThread(NULL, CRASH_REPORTER_STACK, crash_reporter, NULL, 0, &g_rep_tid) : NULL;
    if (rt) CloseHandle(rt);
    else {
        if (g_rep_go)   { CloseHandle(g_rep_go);   g_rep_go = NULL; }
        if (g_rep_done) { CloseHandle(g_rep_done); g_rep_done = NULL; }
    }
    // Le fil d'interface (celui qui installe) se garde une marge de pile pour son propre
    // filtre : apres un debordement, c'est elle qui permet de reveiller le rapporteur.
    ULONG guarantee = 32u << 10;
    SetThreadStackGuarantee(&guarantee);
}

void crashdump_selftest(void) {
    CLOG("plantage volontaire pour verifier le rapport");
    if (g_flush) g_flush();
    volatile int *p = NULL;
    *p = 1;                 // acces a l'adresse nulle : exception 0xC0000005
    ExitProcess(3);         // jamais atteint
}
