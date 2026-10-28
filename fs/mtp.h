#ifndef MTP_H
#define MTP_H

// APPAREILS PORTABLES (telephones, appareils photo) branches en USB, via l'API Windows Portable
// Devices (WPD) -- le protocole MTP. Un tel appareil ne prete pas son stockage a Windows : il n'a
// ni lettre ni chemins, seulement des OBJETS a identifiant qu'on lui demande un par un. Ce module
// les fait voir comme des dossiers, sous une adresse virtuelle :
//
//     ::mtp:<nom de l'appareil>\<stockage>\<dossier>\...
//
// LECTURE SEULE, et pas seulement par omission : l'appareil est ouvert en GENERIC_READ, si bien
// que le PILOTE refuserait une ecriture meme si un appel en demandait une. Les operations de
// fichiers (fileops) refusent d'ailleurs en amont toute adresse ::mtp: comme destination.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stddef.h>
#include "files.h"   // FileList, Arena

#define MTP_PREFIX "::mtp:"

int  mtp_is_path(const char *path);                       // l'adresse designe-t-elle un appareil ?
int  mtp_any(const char *const *paths, int n);            // au moins une ?
// Libelle d'une RACINE d'appareil ("::mtp:Pixel" -> "Pixel"). 1 si c'en est une.
int  mtp_label(const char *path, char *out, int cap);

// Inventaire des appareils, sur un fil a part (l'enumeration WPD peut prendre du temps).
void mtp_start(HWND hwnd);
void mtp_devices_rescan(void);                            // WM_DEVICECHANGE : refaire l'inventaire
int  mtp_device_count(void);
const char *mtp_device_name(int i);                       // nom affiche = racine de l'adresse

// Contenu d'un dossier de l'appareil (thread du pool). Liste vide si injoignable.
FileList mtp_scan(Arena *entries, Arena *strs, const char *path);
// Miniature d'un fichier (thread des miniatures) : BGRA serre, malloc, au plus `cell` de cote.
int  mtp_thumbnail(const char *path, int cell, unsigned char **px, int *w, int *h);

// COPIE vers le PC (thread UI) : les elements de l'appareil parmi `srcs` partent dans `dest_dir`,
// sur un fil a part, avec la carte d'avancement. 1 = pris en charge (ou refuse avec un message),
// 0 = aucun element de l'appareil. Un deplacement est refuse : on ne retire rien de l'appareil.
int  mtp_extract(const char *dest_dir, const char *const *srcs, int n, int move);
// Ouvre un fichier de l'appareil : copie temporaire, puis l'application par defaut.
int  mtp_open(const char *path);
// APERCU de l'inspecteur : copie temporaire faite en fond. `get` rend la copie prete de `path`
// (1), `request` la demande (une seule a la fois, la derniere gagne), `take` signale une fois
// chaque copie arrivee (thread UI : l'inspecteur la recharge).
int  mtp_preview_get(const char *path, char *out, int cap);
void mtp_preview_request(const char *path);
int  mtp_preview_take(char *path, int cap);
// Presse-papier interne : Ctrl+C sur des elements de l'appareil, Ctrl+V dans un dossier du PC.
void mtp_clip_set(const char *const *paths, int n);
int  mtp_clip_paste(const char *dest_dir);                 // 1 = colle depuis l'appareil

// Thread UI, une fois par image : inventaire change (barre a rebatir -> 1), fin de copie (message),
// fichier pret a ouvrir.
int  mtp_pump(void);
// Carte d'avancement de la copie en cours.
int  mtp_progress(char *title, size_t cap, unsigned long long *done, unsigned long long *total, ULONGLONG *t0);
void mtp_cancel(void);

#endif // MTP_H
