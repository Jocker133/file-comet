#ifndef NTDLL_DIR_H
#define NTDLL_DIR_H

// API NTDLL pour l'enumeration de dossiers haute performance (NtQueryDirectoryFile).
// PARTAGEE par le calcul de tailles (dir_stats_w) et la recherche recursive (search_walk) :
// NtQueryDirectoryFile remplit un GROS buffer (64 Ko) avec PLUSIEURS entrees par syscall,
// la ou FindNextFileW en ramene une a la fois -> ~1,5-2x plus rapide sur les gros scans.
// winternl.h etant incomplet/instable, on declare les types nous-memes ; la fonction est
// chargee via GetProcAddress(ntdll.dll) au demarrage (pNtQueryDirectoryFile, defini dans main.c).

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

typedef LONG NTSTATUS;
#define NT_SUCCESS(s)        (((NTSTATUS)(s)) >= 0)
#define STATUS_NO_MORE_FILES 0x80000006L

typedef struct _IO_STATUS_BLOCK_LOCAL {
    union { NTSTATUS Status; PVOID Pointer; };
    ULONG_PTR Information;
} IO_STATUS_BLOCK_LOCAL;

typedef struct _UNICODE_STRING_LOCAL {
    USHORT Length;
    USHORT MaximumLength;
    PWSTR  Buffer;
} UNICODE_STRING_LOCAL;

typedef VOID (NTAPI *PIO_APC_ROUTINE_LOCAL)(PVOID, IO_STATUS_BLOCK_LOCAL *, ULONG);

typedef NTSTATUS (NTAPI *NtQueryDirectoryFile_t)(
    HANDLE, HANDLE, PIO_APC_ROUTINE_LOCAL, PVOID, IO_STATUS_BLOCK_LOCAL *,
    PVOID, ULONG, ULONG /* FILE_INFORMATION_CLASS */, BOOLEAN,
    UNICODE_STRING_LOCAL *, BOOLEAN);

#define FileDirectoryInformation 1

typedef struct _FILE_DIRECTORY_INFORMATION_LOCAL {
    ULONG         NextEntryOffset;   // offset (octets) vers l'entree suivante, 0 = fin
    ULONG         FileIndex;
    LARGE_INTEGER CreationTime;
    LARGE_INTEGER LastAccessTime;
    LARGE_INTEGER LastWriteTime;
    LARGE_INTEGER ChangeTime;
    LARGE_INTEGER EndOfFile;         // taille du fichier (octets)
    LARGE_INTEGER AllocationSize;
    ULONG         FileAttributes;
    ULONG         FileNameLength;    // en OCTETS, pas en wchars
    WCHAR         FileName[1];       // nom inline (FileNameLength/2 wchars)
} FILE_DIRECTORY_INFORMATION_LOCAL;

// Defini dans main.c, charge via GetProcAddress(ntdll.dll) au demarrage. NULL avant init.
extern NtQueryDirectoryFile_t pNtQueryDirectoryFile;

#endif // NTDLL_DIR_H
