#ifndef I18N_H
#define I18N_H

// Localisation (i18n) : table de chaines en dur, indexee par [langue][id].
// Zero dependance, zero I/O, tout dans le binaire (meme esprit que les themes).
// L'UI etant immediate-mode, changer de langue prend effet a la frame suivante
// sans rien invalider : il suffit de changer la langue active.

// Langues supportees. LANG_COUNT = sentinelle (nombre total).
typedef enum {
    LANG_EN = 0,
    LANG_FR,
    LANG_COUNT
} Lang;

// Identifiants de chaines traduisibles. STR_COUNT = sentinelle.
// Les chaines avec %d/%s sont des FORMATS printf (l'ordre des args doit rester
// coherent entre langues).
typedef enum {
    // Colonnes
    STR_COL_NAME = 0, STR_COL_TYPE, STR_COL_MODIFIED,
    STR_COL_FOLDERS, STR_COL_FILES, STR_COL_SIZE, STR_COL_LOCATION,
    // Champ de filtre / recherche
    STR_FILTER_PLACEHOLDER, STR_SEARCH_PLACEHOLDER,
    STR_TFILTER_PLACEHOLDER,   // placeholder du popup filtre par type (format : "%d types")
    STR_INDEXING, STR_SEARCHING, STR_SCANNING,
    // Menu contextuel
    STR_MENU_OPEN, STR_MENU_COPY, STR_MENU_CUT, STR_MENU_PASTE,
    STR_MENU_DELETE, STR_MENU_RENAME, STR_MENU_NEWDIR, STR_MENU_NEWFILE,
    STR_MENU_COPYPATH, STR_MENU_PROPERTIES, STR_MENU_SEARCH, STR_MENU_OPENTARGET,
    // Sous-menu "Couleur" : l'ordre des six teintes suit labelcolor_palette[].
    STR_MENU_COLOR, STR_COLOR_NONE,
    STR_COLOR_RED, STR_COLOR_ORANGE, STR_COLOR_YELLOW,
    STR_COLOR_GREEN, STR_COLOR_BLUE, STR_COLOR_PURPLE,
    // Barre de statut (formats printf)
    STR_STATUS_ITEM_ONE, STR_STATUS_ITEM_MANY, STR_STATUS_SHOWN,
    STR_STATUS_SELECTED_ONE, STR_STATUS_SELECTED_MANY,
    STR_STATUS_SEARCH_FMT, STR_STATUS_MAXREACHED,
    // Sidebar
    STR_SIDEBAR_QUICKACCESS, STR_SIDEBAR_PLACES, STR_SIDEBAR_NETWORK, STR_NET_ADD, STR_NET_ADD_TITLE, STR_NET_ADD_HINT,
    STR_NET_ADD_BAD, STR_NET_ADD_DUP, STR_SIDEBAR_STORAGE, STR_SIDEBAR_DRIVES, STR_SIDEBAR_BOOKMARKS,
    STR_SIDEBAR_RECENTS,
    STR_BM_CONFIRM, STR_BM_YES, STR_BM_CANCEL,
    STR_FOLDER_HOME, STR_FOLDER_DESKTOP, STR_FOLDER_DOWNLOADS,
    STR_FOLDER_DOCUMENTS, STR_FOLDER_PICTURES, STR_FOLDER_MUSIC, STR_FOLDER_VIDEOS,
    STR_FOLDER_FAVORITES, STR_FOLDER_RECYCLEBIN,
    STR_DRIVE_GENERIC, STR_LANG_LABEL, STR_SIDEBAR_THEME,
    // Libelles de la colonne Type
    STR_TYPE_FOLDER, STR_TYPE_FILE,
    // Modes d'affichage de la liste (popup "taille d'affichage", en bas a droite)
    STR_VIEW_XL, STR_VIEW_L, STR_VIEW_M, STR_VIEW_COLUMNS, STR_VIEW_LIST, STR_VIEW_DETAILS,
    // Commande arbre (plier/deplier un dossier en place)
    STR_TREE_TOGGLE,
    // Menu du hamburger (menu d'application)
    STR_HAM_GOTO, STR_HAM_COMMANDS, STR_HAM_LOADLAYOUT, STR_HAM_SAVELAYOUT, STR_HAM_OPTIONS, STR_HAM_SETUP,
    // Popup "Commandes" (palette hierarchique) : invite + categories de tete
    STR_CMD_PROMPT,
    STR_CMD_QUICK, STR_CMD_FOLDER, STR_CMD_VIEW, STR_CMD_SORT, STR_CMD_INSPECTOR, STR_CMD_PANELS,
    STR_CMD_TABS, STR_CMD_GOTO, STR_CMD_MISC, STR_CMD_OPTIONS, STR_CMD_RENAME, STR_CMD_TEXT, STR_CMD_SCROLL,
    // Actions de la palette (libelles propres ; le reste reutilise STR_VIEW_*/STR_MENU_*/STR_COL_*)
    STR_CMDA_SIDEBAR, STR_CMDA_SORTREV, STR_CMDA_DIRORDER, STR_CMDA_SELECTALL,
    STR_OPT_SEARCH,
    STR_CMDA_ROTATE_CW, STR_CMDA_ROTATE_CCW,
    STR_CMDA_ORDER_UP, STR_CMDA_ORDER_DOWN,
    // Infobulles de survol
    STR_TIP_NOTFOUND, STR_TIP_TYPE, STR_TIP_MODIFIED, STR_TIP_CREATED,
    STR_TIP_SIZE, STR_TIP_SUBFOLDERS, STR_TIP_SUBFILES, STR_TIP_CMD,
    STR_CMDA_SPLITV, STR_CMDA_SPLITH, STR_CMDA_CLOSEPANEL, STR_CMDA_NEWTAB, STR_CMDA_CLOSETAB,
    STR_CMDA_BACK, STR_CMDA_FORWARD, STR_CMDA_UP, STR_CMDA_INSPECTOR, STR_CMDA_COPYTEXT,
    STR_CMDA_THEME, STR_CMDA_BOOKMARK, STR_CMDA_REFRESH,
    // Drag-and-drop : badge pres du curseur (formats %s) + libelles de touches
    STR_DND_MOVE_TO, STR_DND_COPY_TO, STR_DND_BACK_TO, STR_DND_CANCEL,
    STR_DND_KEY_BACK, STR_DND_KEY_ESC,
    // Chronologie (groupement par date) + treemap
    STR_TL_GROUPDATE, STR_TL_TODAY, STR_TL_YESTERDAY, STR_TL_THISWEEK, STR_TL_LASTWEEK,
    STR_TL_THISMONTH, STR_TL_LASTMONTH, STR_TL_EARLIER, STR_TREEMAP,
    // Popup Options (titres de lignes ; les descriptions sont inline bilingues, comme la palette)
    STR_OPEN_FAIL, STR_OPEN_NOTFOUND, STR_OPEN_DENIED, STR_OPEN_INUSE, STR_OPEN_BADFILE,
    // Etat d'une liste vide : la cause, puis l'action qui en sort. Une liste sans ligne ne dit
    // rien par elle-meme -- cf. ScanStatus.
    STR_EMPTY_DIR, STR_EMPTY_GONE, STR_EMPTY_DENIED, STR_EMPTY_UNAVAIL,
    STR_EMPTY_FILTER, STR_EMPTY_HIDDEN,
    STR_EMPTY_GOUP, STR_EMPTY_RETRY, STR_EMPTY_CLEARFILTER, STR_EMPTY_SHOWHIDDEN,
    // Cadenas : reglages de vue figes pour le dossier courant. Le message n'existe que parce que
    // basculer le cadenas ne changeait RIEN de visible a part sa propre forme -- rien ne
    // permettait de faire le lien. Il pourra disparaitre le jour ou le clic ouvrira un menu
    // dont les entrees sont du texte.
    STR_LOCK_ON, STR_LOCK_OFF,
    STR_SEL_ITEMS, STR_SEL_FOLDERS, STR_SEL_FILES, STR_SEL_SORT_COUNT, STR_SEL_SORT_SIZE,
    STR_SEL_MORE,
    STR_OPT_THEME, STR_OPT_LANG, STR_OPT_ANIM, STR_OPT_FONTSIZE, STR_OPT_VSYNC, STR_OPT_FPSCAP, STR_OPT_RECENTS, STR_OPT_THUMBS,
    // Double panneau
    STR_CMD_COPYOTHER, STR_CMD_MOVEOTHER,
    // Menu du fond de dossier (structure : sous-menus par categorie)
    STR_MENU_SORTBY, STR_MENU_GROUPBY, STR_MENU_NEW, STR_MENU_NONE,
    STR_MENU_FOLDER, STR_MENU_SHORTCUT, STR_NEW_PREFIX,
    STR_COUNT
} StrId;

// Langue active (lecture / ecriture).
Lang i18n_get_lang(void);
void i18n_set_lang(Lang l);

// Traduit un id dans la langue active. Fallback EN si la traduction manque
// (et "?" si meme l'EN manque -> signale un trou a corriger).
const char *tr(StrId id);

// Nom NATIF d'une langue (endonyme), pour le selecteur : "English", "Francais".
// Toujours affiche dans sa propre langue, jamais traduit.
const char *i18n_lang_name(Lang l);

// Faut-il la forme plurielle pour `n` dans la langue active ? Les regles different :
// anglais -> pluriel des que n != 1 ("0 items") ; francais -> pluriel si n > 1
// ("0 élément", "1 élément", "2 éléments"). Sert a choisir entre STR_*_ONE/MANY.
int i18n_is_plural(int n);

// Mappe un PRIMARYLANGID Windows vers notre Lang. Pure (testable sans Win32).
Lang i18n_lang_from_langid(unsigned short primary_langid);

// Detecte la langue par defaut depuis la locale UI Windows (appelle le systeme).
Lang i18n_detect_default(void);

#endif // I18N_H
