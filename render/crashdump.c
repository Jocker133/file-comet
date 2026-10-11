// render/crashdump.c -- minidump sur exception non rattrapee. Voir crashdump.h.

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

static LONG WINAPI crash_filter(EXCEPTION_POINTERS *ep) {
    // Une seule fois : un 2e plantage pendant le rapport (ou sur un autre thread) arrete net.
    static volatile LONG s_once = 0;
    if (InterlockedExchange(&s_once, 1)) TerminateProcess(GetCurrentProcess(), 3);
    if (g_crash_reserve) { VirtualFree(g_crash_reserve, 0, MEM_RELEASE); g_crash_reserve = NULL; }
    // Tout ce qui suit tourne sur le thread qui vient de planter, avec un etat inconnu : on
    // fait le minimum, dans l'ordre du plus utile au moins utile, sans rien allouer sur le tas.
    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t path[1200];
    _snwprintf_s(path, 1200, _TRUNCATE, L"%ls\\%ls-crash-%04d%02d%02d-%02d%02d%02d.dmp",
                 g_dump_dir, g_prefix, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);

    int written = 0;
    HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        MINIDUMP_EXCEPTION_INFORMATION mei;
        mei.ThreadId = GetCurrentThreadId();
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
                                     "pages refusees par le systeme (memoire engagee epuisee)" };
        CLOG("PLANTAGE : arene -- %s : %llu octets demandes, %llu engages, %llu reserves, erreur %llu",
            why[ip[0] <= 3 ? ip[0] : 0], (unsigned long long)ip[1], (unsigned long long)ip[2],
            (unsigned long long)ip[3], (unsigned long long)ip[4]);
    }
    if (g_flush) g_flush();

    wchar_t msg[1600];
    if (oom && ep->ExceptionRecord->ExceptionInformation[0] == ARENA_FAIL_COMMIT)
        _snwprintf_s(msg, 1600, _TRUNCATE,
            L"%ls s'est arrete : Windows n'avait plus de memoire a lui donner.\n\n"
            L"Fermer d'autres applications, ou agrandir le fichier d'echange, peut suffire.\n\n"
            L"Rapport : %ls\n\n%ls",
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
    HANDLE box = CreateThread(NULL, 0, crash_box_thread, msg, 0, NULL);
    if (box) { WaitForSingleObject(box, INFINITE); CloseHandle(box); }
    else     crash_box_thread(msg);   // plus de quoi creer un thread : tant pis, sur place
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
}

void crashdump_selftest(void) {
    CLOG("plantage volontaire pour verifier le rapport");
    if (g_flush) g_flush();
    volatile int *p = NULL;
    *p = 1;                 // acces a l'adresse nulle : exception 0xC0000005
    ExitProcess(3);         // jamais atteint
}
