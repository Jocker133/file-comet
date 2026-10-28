#ifndef ICONS_H
#define ICONS_H

// Atlas d'icones systeme (shell). On recupere les vraies icones Windows via
// SHGetFileInfo (par extension pour les fichiers, generique pour les dossiers),
// on les met en cache dans une texture RGBA, et on renvoie leurs coords UV.

// A appeler une fois, apres que le contexte GL est courant.
// `dpi_scale` : 1.0 a 96 ppp, 2.0 a 200 %. Passe explicitement car GetSystemMetrics repond
// pour le DPI SYSTEME, pas celui de la fenetre (cf. icons_init).
void icons_init(float dpi_scale);

// Texture GL de l'atlas d'icones (a passer au renderer).
unsigned int icons_atlas_tex(void);

// Taille (cote, en pixels) d'une icone dans l'atlas.
int icons_size(void);
// Regenere les mips de l atlas SI des cellules ont ete posees. A appeler une fois par frame,
// APRES l'emission et avant de dessiner : sans mips a jour, une grande cellule s efface quand on
// la montre petite. Marque aussi la fin du tour d'image, qui borne le recyclage des cases : une
// case servie pendant l'image en cours n'est jamais reprise avant la suivante.
void icons_pump(void);
// Etat de l'atlas, pour le journal : cases jamais rendues (petites/grandes, compteur de montee,
// sur leur maximum), cases libres en attente de reutilisation, entrees du cache par chemin, et
// nombre total d'entrees evincees pour faire de la place.
typedef struct IconStats {
    int sm_top, sm_max, sm_free;
    int lg_top, lg_max, lg_free;
    int ficache_n, evicted;
} IconStats;
void icons_stats(IconStats *out);

// Demarre le thread d'extraction des icones PAR FICHIER (exe/lnk/ico...). `msg` est poste a
// `hwnd` quand une icone est prete, pour reveiller le rendu. Sans cet appel, ces icones ne
// sont jamais demandees et l'icone generique du type reste affichee -- jamais de blocage.
void icons_start_async(void *hwnd, unsigned int msg);

// Remplit les UV de l'icone correspondant a l'entree (nom UTF-8, dossier ou non).
// `want_big` = 1 -> icone jumbo (grandes vignettes, nette en grand) ; 0 -> petite icone NATIVE
// (nette et lisible en 16-24 px : "PDF" reste lisible, comme l'Explorateur).
// Recupere + met en cache les deux versions au besoin (par extension / type).
void icons_get(const char *name, int is_dir, int want_big, float *u0, float *v0, float *u1, float *v1);

// Comme icons_get mais avec le CHEMIN complet du fichier : pour les exe/lnk/ico... (icone
// embarquee propre a chaque fichier), interroge le vrai fichier et cache par fichier ; pour
// les autres types, retombe sur l'icone par extension. `name` = nom (pour l'extension).
void icons_get_file(const char *path, const char *name, int is_dir, int want_big,
                    float *u0, float *v0, float *u1, float *v1);

// Icone shell NATIVE du dossier virtuel "Ce PC" (celle de l'Explorateur), via son PIDL.
void icons_get_thispc(float *u0, float *v0, float *u1, float *v1);
// Meme chose pour la CORBEILLE (pleine ou vide selon son etat au moment de l'appel).
void icons_get_bin(float *u0, float *v0, float *u1, float *v1);

// Remplit les UV de l'icone REELLE d'un chemin existant (lecteur, dossier connu...), sur le
// thread d'interface. Pour les appelants qui GARDENT les UV (barre laterale, marque-pages) : la
// case est epinglee, jamais recyclee. Les autres appelants doivent redemander a chaque image.
void icons_get_path(const char *path, float *u0, float *v0, float *u1, float *v1);
// Meme icone, SANS BLOQUER : pour les appelants qui la redemandent a chaque image. L'extraction
// part au thread de fond ; en attendant (ou si le cache est plein), l'icone generique du dossier
// (`is_dir`) ou du type, obtenue sans toucher au disque. A preferer pour tout chemin qui peut
// etre sur un lecteur lent ou injoignable -- tape par l'utilisateur, recent, resultat d'index.
void icons_get_path_lazy(const char *path, int is_dir, float *u0, float *v0, float *u1, float *v1);

// Le watcher a vu `dir` (UTF-8) changer : oublie les icones par-fichier de ce dossier
// (exe/lnk/ico ecrases ou renommes reprennent leur VRAIE icone a la frame suivante).
void icons_invalidate_dir(const char *dir);

// Apres une PERTE du device GPU : recree l'atlas et vide tous les caches d'icones.
// L'appelant doit ensuite re-fournir l'atlas au renderer et re-extraire les UV figees.
void icons_reset_gpu(void);

// Ajoute un HBITMAP (ex: icone d'un verbe du menu shell) dans l'atlas et renvoie ses UV.
// 1 si succes, 0 sinon. Deduplique par contenu : une image deja posee reprend sa case, donc
// rouvrir un menu ne consomme rien (destine au menu contextuel, cases a demeure).
int icons_add_bitmap(void *hbitmap, float *u0, float *v0, float *u1, float *v1);

// Idem, mais MEMORISE le resultat sous `key` (verbe du shell : "git_shell", ".txt"...). Le
// menu se rouvrant souvent, sans cache chaque ouverture consommerait de nouvelles cellules
// jusqu'a saturer l'atlas -- les icones se mettaient alors a disparaitre une a une.
int icons_add_bitmap_keyed(const char *key, void *hbitmap, float *u0, float *v0, float *u1, float *v1);
void icons_menu_cache_clear(void);   // appele par icons_reset_gpu
// Meme chose depuis un HICON (icone d'un verbe shell extraite du registre).
int icons_add_hicon_keyed(const char *key, void *hicon, float *u0, float *v0, float *u1, float *v1);

// Icone GENERIQUE de dossier, obtenue SANS toucher au disque ni au reseau. A utiliser pour
// toute entree dont le chemin peut etre lent ou injoignable : icons_get_path interroge le
// shell sur le chemin REEL, ce qui sur un partage reseau qui ne repond plus bloque le thread
// UI le temps du delai SMB. Ici on decrit juste "un dossier" et le shell rend son icone.
void icons_get_folder(float *u0, float *v0, float *u1, float *v1);
// Icone STANDARD du lecteur reseau, sans aucune I/O (cf. icons.c).
void icons_get_drivenet(float *u0, float *v0, float *u1, float *v1);
// Icone de STOCK d'un type de lecteur (valeur de GetDriveType), sans aucune I/O : celle qu'on
// affiche tant que le lecteur n'a pas ete sonde au fond (un plateau endormi met des secondes
// a repondre, le demarrage ne l'attend plus).
void icons_get_drive_stock(unsigned drive_type, float *u0, float *v0, float *u1, float *v1);
// Hors des types de GetDriveType : l'icone de stock d'un telephone (appareils portables).
#define ICONS_STOCK_PHONE 7

#endif // ICONS_H
