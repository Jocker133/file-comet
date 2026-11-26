#ifndef I18N_H
#define I18N_H

// Localisation (i18n) : table de chaines en dur, indexee par [langue][id].
// Zero dependance, zero I/O, tout dans le binaire (meme esprit que les themes).
// L'UI etant immediate-mode, changer de langue prend effet a la frame suivante
// sans rien invalider : il suffit de changer la langue active.

// Langues supportees. LANG_COUNT = sentinelle (nombre total).
// L'indice est PERSISTE tel quel dans les reglages : les nouvelles langues s'ajoutent en FIN,
// jamais au milieu. Renumeroter ferait basculer l'interface d'un utilisateur sans qu'il touche
// a rien.
typedef enum {
    LANG_EN = 0,
    LANG_FR,
    LANG_DE,
    LANG_IT,
    LANG_ES,
    LANG_PT,
    // Ajoutees a la FIN : la langue est persistee par son NUMERO (cle "lang" du JSON).
    LANG_NL,
    LANG_PL,
    LANG_RU,
    LANG_UK,
    LANG_ZH,      // chinois SIMPLIFIE
    LANG_JA,
    LANG_KO,
    LANG_TR,
    LANG_CS,
    LANG_SV,
    LANG_DA,
    LANG_NB,
    LANG_FI,
    LANG_HU,
    LANG_RO,
    LANG_EL,
    LANG_VI,
    LANG_ID,
    LANG_TH,
    LANG_HI,
    LANG_ZH_TW,   // chinois TRADITIONNEL (Taiwan)
    LANG_PT_BR,   // portugais du Bresil (LANG_PT = Portugal)
    LANG_AR,      // ecrites de droite a gauche : texte seulement, interface NON miroir
    LANG_HE,
    LANG_FA,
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
    STR_MENU_COPYPATH, STR_MENU_PROPERTIES, STR_MENU_SEARCH, STR_MENU_OPENTARGET, STR_MENU_MISSING, STR_MENU_LOADING,
    // Sous-menu "Couleur" : l'ordre des six teintes suit labelcolor_palette[].
    STR_MENU_COLOR, STR_COLOR_NONE,
    STR_COLOR_RED, STR_COLOR_ORANGE, STR_COLOR_YELLOW,
    STR_COLOR_GREEN, STR_COLOR_BLUE, STR_COLOR_PURPLE,
    // Barre de statut (formats printf)
    STR_STATUS_ITEM_ONE, STR_STATUS_ITEM_MANY, STR_STATUS_SHOWN,
    STR_STATUS_SELECTED_ONE, STR_STATUS_SELECTED_MANY,
    STR_STATUS_SEARCH_FMT, STR_STATUS_MAXREACHED,
    // Sidebar
    STR_SIDEBAR_QUICKACCESS, STR_SIDEBAR_PLACES, STR_SIDEBAR_NETWORK, STR_SIDEBAR_CLOUD, STR_NET_ADD, STR_NET_ADD_TITLE, STR_NET_ADD_HINT,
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
    STR_VIEW_MILLER,
    // Commande arbre (plier/deplier un dossier en place)
    STR_TREE_TOGGLE,
    // Menu du hamburger (menu d'application)
    STR_HAM_GOTO, STR_HAM_COMMANDS, STR_HAM_LOADLAYOUT, STR_HAM_SAVELAYOUT, STR_HAM_OPTIONS, STR_HAM_SETUP,
    STR_HAM_GREP,   // entree du menu hamburger qui ouvre la recherche dans le contenu (libelle court)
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
    // Carte d'informations de l'apercu. Une seule chaine propre : ses quatre autres lignes
    // nomment les memes attributs que les colonnes et reutilisent donc STR_COLH_*.
    STR_INSP_PATH,
    // Apercu d'un mail : libelles des en-tetes (ponctuation comprise, "De :" / "From:")
    STR_MAIL_FROM, STR_MAIL_TO, STR_MAIL_CC, STR_MAIL_DATE, STR_MAIL_SUBJECT, STR_MAIL_ATTACH,
    // Journal d'annulation
    STR_CMDA_UNDO, STR_CMDA_REDO, STR_CMDD_UNDO, STR_CMDD_REDO,
    // Popup du cadenas : portee des reglages figes
    STR_LOCKPOP_TITLE, STR_LOCKPOP_NONE, STR_LOCKPOP_FOLDER, STR_LOCKPOP_TREE,
    STR_LOCKPOP_DEFAULT, STR_LOCKPOP_CLEARDEF,
    STR_CMDA_SPLITV, STR_CMDA_SPLITH, STR_CMDA_CLOSEPANEL, STR_CMDA_NEWTAB, STR_CMDA_CLOSETAB,
    STR_CMDA_BACK, STR_CMDA_FORWARD, STR_CMDA_UP, STR_CMDA_INSPECTOR, STR_CMDA_COPYTEXT,
    STR_CMDA_THEME, STR_CMDA_BOOKMARK, STR_CMDA_REFRESH,
    // Drag-and-drop : badge pres du curseur (formats %s) + libelles de touches
    STR_DND_MOVE_TO, STR_DND_COPY_TO, STR_DND_ADD_TO, STR_DND_BACK_TO, STR_DND_CANCEL,
    STR_DND_KEY_BACK, STR_DND_KEY_ESC,
    // Chronologie (groupement par date) + treemap
    STR_TL_GROUPDATE, STR_TL_TODAY, STR_TL_YESTERDAY, STR_TL_THISWEEK, STR_TL_LASTWEEK,
    STR_TL_THISMONTH, STR_TL_LASTMONTH, STR_TL_EARLIER, STR_TREEMAP,
    // Popup Options (titres de lignes ; les descriptions sont inline bilingues, comme la palette)
    STR_OPEN_FAIL, STR_OPEN_NOTFOUND, STR_OPEN_DENIED, STR_OPEN_INUSE, STR_OPEN_BADFILE,
    STR_RENAME_FAIL, STR_RENAME_EXISTS, STR_OP_SKIPPED, STR_NAME_BAD,
    // Phrases avec le NOM a sa place (%s) et les guillemets de la langue -- jamais colles
    // par le code : l'ordre des mots et les guillemets changent d'une langue a l'autre.
    STR_RENAME_FAIL_NAMED, STR_QUOTE,
    STR_RB_EMPTY, STR_RB_BADCHAR, STR_RB_TRAILING, STR_RB_RESERVED, STR_RB_TOOLONG, STR_RB_DUP,
    STR_SR_TITLE, STR_SR_COL_OLD, STR_SR_COL_NEW, STR_SR_ITEMS, STR_SR_CHANGED, STR_SR_PROBLEMS, STR_SR_HINT, STR_SR_REVIEW, STR_SR_RECAP, STR_SR_BACK, STR_SR_DO, STR_SR_NOCHANGE, STR_CMDD_SAFERENAME,
    STR_DELPERM_TITLE, STR_DELPERM_ASK, STR_DELPERM_NOBIN, STR_DELPERM_WARN, STR_DELPERM_DONE,
    STR_OPT_ATTACH, STR_OPTD_ATTACH,
    STR_OPT_STARTMENU, STR_OPTD_STARTMENU, STR_OPTK_STARTMENU, STR_OPTN_STARTMENU, STR_STARTMENU_FAIL,
    STR_COPY_WORKING, STR_MOVE_WORKING, STR_COPY_ITEMS, STR_COPY_PAUSED, STR_COPY_PAUSE, STR_COPY_RESUME,
    STR_COPY_PREPARING, STR_COPY_FILES, STR_COPY_CANCELED, STR_MOVE_CANCELED, STR_COPY_FAIL,
    STR_OPT_SHELLCOPY, STR_OPTD_SHELLCOPY, STR_OPTK_SHELLCOPY,
    STR_CP_CONFLICT, STR_CP_CONFLICT_DIR, STR_CP_REPLACE_NOTE, STR_CP_MERGE_NOTE, STR_CP_FAILED,
    STR_CP_FAILED_MOVE, STR_CP_MISMATCH, STR_CP_MORE, STR_CP_RETRY, STR_CP_CLOSE, STR_COPY_VERIFYING,
    STR_COPY_QUEUED, STR_COPY_VERIFIED, STR_OPT_VERIFY, STR_OPTD_VERIFY, STR_OPTK_VERIFY, STR_OPTN_VERIFY,
    STR_FQ_FILES, STR_FQ_FOLDERS, STR_FQ_IMAGES, STR_FQ_VIDEOS, STR_FQ_AUDIO,
    STR_FQ_DOCS, STR_FQ_ARCHIVES, STR_FQ_CODE,
    // Etat d'une liste vide : la cause, puis l'action qui en sort. Une liste sans ligne ne dit
    // rien par elle-meme -- cf. ScanStatus.
    STR_EMPTY_DIR, STR_EMPTY_GONE, STR_EMPTY_DENIED, STR_EMPTY_UNAVAIL, STR_EMPTY_UNAVAIL_NET,
    STR_EMPTY_FILTER, STR_EMPTY_HIDDEN, STR_EMPTY_LOADING,
    STR_EMPTY_GOUP, STR_EMPTY_RETRY, STR_EMPTY_CLEARFILTER, STR_EMPTY_SHOWHIDDEN,
    // Cadenas : reglages de vue figes pour le dossier courant. Le message n'existe que parce que
    // basculer le cadenas ne changeait RIEN de visible a part sa propre forme -- rien ne
    // permettait de faire le lien. Il pourra disparaitre le jour ou le clic ouvrira un menu
    // dont les entrees sont du texte.
    STR_SEL_ITEMS, STR_SEL_FOLDERS, STR_SEL_FILES, STR_SEL_SORT_COUNT, STR_SEL_SORT_SIZE,
    STR_SEL_MORE,
    STR_OPT_THEME, STR_OPT_LANG, STR_OPT_ANIM, STR_OPT_FONTSIZE, STR_OPT_VSYNC, STR_OPT_FPSCAP, STR_OPT_RECENTS, STR_OPT_RECENTS_SHOW, STR_OPT_RECENTS_N, STR_OPT_THUMBS,
    // Double panneau
    STR_CMD_COPYOTHER, STR_CMD_MOVEOTHER, STR_CMD_GREP, STR_CMD_QUICKLOOK, STR_QL_MISSING,
    // Recherche dans le contenu (le popup) : champ, portees, etats, bilan
    STR_GREP_PLACEHOLDER, STR_GREP_SCOPE_FOLDER, STR_GREP_SCOPE_TREE, STR_GREP_SCOPE_SEL,
    STR_GREP_MASK, STR_GREP_WALKING, STR_GREP_RUNNING, STR_GREP_SKIPPED,
    STR_GREP_TRUNC, STR_GREP_NONE, STR_GREP_NOFILES,
    STR_GREP_TIP_CASE, STR_GREP_TIP_WORD, STR_GREP_TIP_FOLDER, STR_GREP_TIP_TREE, STR_GREP_TIP_SEL,
    STR_GREP_EXCLUDE, STR_GREP_TIP_EXCLUDE, STR_GREP_TIP_MASK, STR_GREP_SKIPPED_INDEX,
    // Exclusions de la recherche dans le contenu : les deux familles, et les types proposes
    STR_GREP_TYPES, STR_GREP_TIP_TYPES, STR_GREP_TYPES_ALL, STR_GREP_TYPES_BUT, STR_GREP_TYPE_OTHER,
    STR_CMD_TAG1, STR_CMD_TAG2, STR_CMD_TAG3, STR_CMD_TAG4, STR_CMD_TAG5, STR_CMD_TAG6, STR_CMD_TAG7,
    STR_CMD_TAG8, STR_CMD_TAG9,
    STR_GREP_EXCL_IMAGES, STR_GREP_EXCL_PDF,
    STR_GREP_EXCL_OFFICE, STR_GREP_EXCL_ARCHIVES, STR_GREP_EXCL_MEDIA, STR_GREP_EXCL_BIN,
    STR_GREP_EXCL_FONTS,
    // Menu du fond de dossier (structure : sous-menus par categorie)
    STR_MENU_SORTBY, STR_MENU_GROUPBY, STR_MENU_NEW, STR_MENU_NONE,
    STR_MENU_FOLDER, STR_MENU_SHORTCUT, STR_NEW_FMT,
    // Options et palette de commandes : libelles et descriptions. Ils vivaient EN DUR dans
    // leurs tables, anglais et francais cote a cote -- une forme qui ne peut pas contenir une
    // troisieme langue. Ils passent par la table comme tout le reste.
    STR_OPTD_THEME, STR_OPTD_LANG, STR_OPTD_ANIM,
    STR_OPTD_FONTSIZE, STR_OPTD_VSYNC, STR_OPTD_FPSCAP,
    STR_OPTD_RECENTS, STR_OPTD_RECENTS_SHOW, STR_OPTD_RECENTS_N, STR_OPTD_THUMBS, STR_OPTL_FONT,
    STR_OPTD_FONT, STR_OPTL_SPACING, STR_OPTD_SPACING,
    STR_OPTL_ROUNDCORNERS, STR_OPTD_ROUNDCORNERS, STR_OPTL_CLEARTYPE, STR_OPTD_CLEARTYPE, STR_OPTL_SYSSCHEME,
    STR_OPTD_SYSSCHEME, STR_OPTL_SCHEME_LIGHT, STR_OPTD_SCHEME_LIGHT,
    STR_OPTL_SCHEME_DARK, STR_OPTD_SCHEME_DARK, STR_OPTL_ALTROWS,
    STR_OPTD_ALTROWS, STR_OPTL_INACTIVE_OPACITY, STR_OPTD_INACTIVE_OPACITY,
    STR_OPTL_SHOW_EXT, STR_OPTD_SHOW_EXT, STR_OPTL_LONGPATHS,
    STR_OPTD_LONGPATHS, STR_OPTL_COMPACT_PATHS, STR_OPTD_COMPACT_PATHS,
    STR_OPTL_BREADCRUMBS, STR_OPTD_BREADCRUMBS, STR_OPTL_HIDDEN_FILES,
    STR_OPTD_HIDDEN_FILES, STR_OPTL_SYSTEM_FILES, STR_OPTD_SYSTEM_FILES,
    STR_OPTL_SORT_RECENTS, STR_OPTD_SORT_RECENTS, STR_OPTL_CALC_SIZES,
    STR_OPTD_CALC_SIZES, STR_OPTL_CALC_SSD, STR_OPTD_CALC_SSD,
    STR_OPTL_CALC_HDD, STR_OPTD_CALC_HDD, STR_OPTL_CALC_NET,
    STR_OPTD_CALC_NET, STR_OPTL_TOOLTIPS, STR_OPTD_TOOLTIPS,
    STR_OPTL_CHECKBOXES, STR_OPTD_CHECKBOXES, STR_OPTL_SINGLECLICK,
    STR_OPTD_SINGLECLICK, STR_OPTL_SINGLECLICK_DIRS, STR_OPTD_SINGLECLICK_DIRS,
    STR_OPTL_HOVER_SELECT, STR_OPTD_HOVER_SELECT, STR_OPTL_HOVER_UNDERLINE,
    STR_OPTD_HOVER_UNDERLINE, STR_OPTL_DBLCLICK_PARENT, STR_OPTD_DBLCLICK_PARENT,
    STR_OPTL_OVERSCROLL, STR_OPTD_OVERSCROLL, STR_OPTL_REVERSE_SCROLL,
    STR_OPTD_REVERSE_SCROLL, STR_OPTL_CHARKEY, STR_OPTD_CHARKEY,
    STR_OPTL_INSPECTOR_LAYOUT, STR_OPTD_INSPECTOR_LAYOUT,
    STR_OPTL_VIDEO_AUTOPLAY, STR_OPTD_VIDEO_AUTOPLAY, STR_VID_UNSUPPORTED,
    STR_OPTL_GIT_STATUS, STR_OPTD_GIT_STATUS, STR_GIT_MODIFIED, STR_GIT_STAGED, STR_GIT_PARTIAL,
    STR_GIT_ADDED, STR_GIT_ADDED_MOD, STR_GIT_UNTRACKED, STR_GIT_CONFLICT, STR_GIT_DELETED,
    STR_GIT_NESTED, STR_GIT_N_MODIFIED, STR_GIT_N_DELETED, STR_GIT_N_STAGED, STR_GIT_N_UNTRACKED,
    STR_GIT_N_CONFLICT, STR_GIT_BRANCH, STR_GIT_DETACHED, STR_GIT_SCANNING, STR_GIT_CLEAN,
    STR_GIT_UNSUPPORTED,
    STR_MENU_ZIP_COMPRESS, STR_ZIP_CONFLICT, STR_ZIP_CONFLICT_DIR, STR_ZIP_REPLACE, STR_ZIP_KEEPBOTH, STR_ZIP_SKIP,
    STR_ZIP_CANCEL, STR_ZIP_ALL, STR_ZIP_WORKING, STR_ZIP_UPDATED, STR_ZIP_RESTORED, STR_ZIP_FAIL,
    STR_ZIP_ERR_SRC, STR_ZIP_ERR_READ, STR_ZIP_ERR_WRITE, STR_ZIP_ERR_BIG, STR_ZIP_ERR_REPLACE, STR_ZIP_ERR_MEM, STR_ZIP_NOEXTRACT, STR_HIST_ZIP, STR_MENU_EXTRACT_HERE, STR_MENU_EXTRACT_TO, STR_ZIPX_CONFLICT, STR_ZIPX_WORKING, STR_ZIPX_DONE, STR_ZIPX_DONE_ALL, STR_ZIPX_KEPT, STR_ZIPX_SKIPPED, STR_ZIP_ERR_CORRUPT, STR_ZIP_ERR_UNSUP, STR_ZIP_ERR_GONE, STR_HIST_EXTRACT, STR_ZIP_MULTI, STR_ZIP_COPY_KEPT, STR_DROP_WRITING, STR_DROP_WRITING_N, STR_DROP_DONE, STR_DROP_DONE_N, STR_DROP_FAILED, STR_ZIP_PROGRESS, STR_ZIP_PERCENT, STR_ZIP_CANCELING, STR_ZIP_CANCELED, STR_HIST_ZIP_MOVE, STR_MENU_TGZ_COMPRESS, STR_ARC_READONLY, STR_ARC_MOVE_COPY, STR_DROP_CANCELED, STR_CMP_TITLE, STR_CMP_DESC, STR_CMP_STATE, STR_CMP_CONTENT, STR_CMP_GO, STR_CMP_RUNNING, STR_CMP_NONE, STR_CMP_FAIL, STR_CMP_S_SAME, STR_CMP_S_LONLY, STR_CMP_S_RONLY, STR_CMP_S_LNEWER, STR_CMP_S_RNEWER, STR_CMP_S_DIFF, STR_CMP_S_ERROR, STR_CMP_TO_RIGHT, STR_CMP_TO_LEFT, STR_CMP_SHOW_LEFT, STR_CMP_SHOW_RIGHT, STR_CMP_SHOW_SAME, STR_CMP_ITEMS, STR_CMP_OPEN_LEFT, STR_CMP_OPEN_RIGHT, STR_CMP_WITH, STR_CMP_WITH_NAMED, STR_CMP_SECOND, STR_CMP_BOTH,
    STR_TABM_NEW, STR_TABM_DUP, STR_TABM_RENAME, STR_TABM_AUTONAME, STR_TABM_CLOSE,
    STR_TABM_CLOSE_OTHERS, STR_TABM_CLOSE_LEFT, STR_TABM_CLOSE_RIGHT,
    STR_CMD_MEDIA_PLAY, STR_CMD_MEDIA_BACK, STR_CMD_MEDIA_FWD, STR_CMD_MEDIA_VOLUP,
    STR_CMD_MEDIA_VOLDN, STR_CMD_MEDIA_MUTE, STR_CMDD_MEDIA_PLAY, STR_CMDD_MEDIA_BACK,
    STR_CMDD_MEDIA_FWD, STR_CMDD_MEDIA_VOLUP, STR_CMDD_MEDIA_VOLDN, STR_CMDD_MEDIA_MUTE,
    STR_OPTL_STARTUP,
    STR_OPTD_STARTUP, STR_OPTL_NEWTAB, STR_OPTD_NEWTAB,
    STR_CMDD_BOOKMARK, STR_CMDD_SELECTALL, STR_CMDD_COPY,
    STR_CMDD_CUT, STR_CMDD_PASTE, STR_CMDD_DELETE,
    STR_CMDD_NEWDIR, STR_CMDD_REFRESH, STR_CMDD_VIEW_XL,
    STR_CMDD_VIEW_L, STR_CMDD_VIEW_M, STR_CMDD_VIEW_COL, STR_CMDD_VIEW_MILLER,
    STR_CMD_MOUSE, STR_MOUSE_X1, STR_MOUSE_X2, STR_MOUSE_TILTL, STR_MOUSE_TILTR,
    STR_MOUSE_ADD, STR_MOUSE_ADD_DESC, STR_MOUSE_NONE, STR_MOUSE_PRESS, STR_MOUSE_PICK,
    STR_OPTL_SBT_FOLLOW, STR_OPTD_SBT_FOLLOW, STR_OPTK_SBT_FOLLOW,
    STR_MTP_READONLY, STR_MTP_MOVE_COPY, STR_MTP_COPYING, STR_MTP_OPENING, STR_MTP_DONE,
    STR_MTP_FAILED, STR_MTP_CANCELED, STR_MTP_BUSY, STR_MTP_NODRAG,
    STR_CMDD_VIEW_LIST, STR_CMDD_VIEW_DET, STR_CMDD_TREE,
    STR_CMDD_TIMELINE, STR_CMDD_TREEMAP, STR_CMDD_COPYOTHER,
    STR_CMDD_MOVEOTHER, STR_CMDD_QUICKLOOK, STR_CMDD_SIDEBAR, STR_CMDD_SORT_NAME,
    STR_CMDD_SORT_TYPE, STR_CMDD_SORT_DATE, STR_CMDD_SORT_SIZE,
    STR_CMDD_SORT_REV, STR_CMDD_DIRORDER, STR_CMDD_INSPECTOR,
    STR_CMDD_SPLITV, STR_CMDD_SPLITH, STR_CMDD_CLOSEPANEL,
    STR_CMDD_SAVELAYOUT, STR_CMDD_NEWTAB, STR_CMDD_CLOSETAB,
    STR_CMDD_BACK, STR_CMDD_FORWARD, STR_CMDD_UP,
    STR_CMDD_GOTO, STR_CMDD_THEME, STR_CMDD_RENAME,
    STR_CMDD_COPYTEXT,
    // Noms des langues DANS la langue courante (cf. i18n_lang_label). L'endonyme, lui, est en dur
    // dans i18n_lang_name : il ne se traduit pas, c'est tout son interet.
    STR_LANGNAME_EN, STR_LANGNAME_FR, STR_LANGNAME_DE,
    STR_LANGNAME_IT, STR_LANGNAME_ES, STR_LANGNAME_PT, STR_LANGNAME_NL, STR_LANGNAME_PL, STR_LANGNAME_RU, STR_LANGNAME_UK, STR_LANGNAME_ZH, STR_LANGNAME_JA, STR_LANGNAME_KO, STR_LANGNAME_TR,
    // Libelles d'EN-TETE de colonne. Ils vivaient dans app/columns.c, anglais et francais
    // cote a cote -- la troisieme table qui ne pouvait pas contenir une langue de plus.
    STR_COLH_NAME, STR_COLH_TYPE, STR_COLH_DATEMODIFIED,
    STR_COLH_TOTALITEMS, STR_COLH_SIZE, STR_COLH_DATECREATED,
    STR_COLH_DATEACCESSED, STR_COLH_VOLUMEUSAGE, STR_COLH_FOLDERUSAGE, STR_COLH_PATH,
    STR_COLH_EMPTY1, STR_COLH_EMPTY2, STR_COLH_EMPTY3,
    STR_COLH_EMPTY4,
    // Noms de TOUCHES. Un raccourci affiche est une instruction : "Strg + Entf" se tape,
    // "Ctrl + Suppr" ne se trouve pas sur un clavier allemand.
    STR_KEY_CTRL, STR_KEY_SHIFT, STR_KEY_ALT, STR_KEY_SPACE,
    STR_KEY_ENTER, STR_KEY_TAB, STR_KEY_DELETE, STR_KEY_BACKSPACE,
    STR_KEY_INSERT, STR_KEY_ESC, STR_KEY_UP, STR_KEY_DOWN,
    STR_KEY_LEFT, STR_KEY_RIGHT,
    // Popup d'options du chemin (bouton "..." du fil d'Ariane). Derniere table qui portait
    // ses libelles en dur, anglais et francais cote a cote.
    STR_PATH_SUBFOLDERS, STR_PATH_INSPECTOR, STR_PATH_SPLITRIGHT,
    STR_PATH_SPLITBOTTOM, STR_PATH_NEWTAB, STR_PATH_CLOSETAB,
    STR_PATH_EXPLORER, STR_PATH_CONSOLE, STR_PATH_TRACKRECENTS,
    // Historique des ACTIONS. Une operation sur fichiers est silencieuse : on deplace deux
    // cents elements dans le mauvais dossier et rien ne le signale. Ces libelles servent la
    // ligne de la barre d'etat et le panneau qui s'ouvre dessus.
    STR_HIST_RENAMED, STR_HIST_MOVED, STR_HIST_COPIED, STR_HIST_DELETED,
    STR_HIST_ITEMS, STR_HIST_REFUSED,
    STR_HIST_NOW, STR_HIST_MIN, STR_HIST_HOUR,
    STR_HIST_TITLE, STR_HIST_UNDO, STR_HIST_GOTO, STR_HIST_CLEAR, STR_HIST_EMPTY,
    STR_HIST_DISMISS, STR_HIST_FOOT,
    // COLLECTIONS : ensembles nommes d'elements, ranges a la main. Le mot est le meme en
    // francais et en anglais, ce qui tombe bien -- il ne dit pas ce que la chose n'est pas
    // ("dossier virtuel" est du vocabulaire d'implementation), il dit ce qu'elle est.
    STR_COL_TITLE, STR_COL_NEW, STR_COL_NEWNAME,
    STR_COL_ADD_TO, STR_COL_REMOVE, STR_COL_DELETE, STR_COL_MISSING,
    // Portee du listing : ce dossier seul, ou tout ce qu'il contient mis a plat. Ce n'est pas un
    // mode d'affichage de plus -- Details, Liste et Icones disent COMMENT les lignes sont
    // dessinees, la portee dit LESQUELLES existent.
    STR_SCOPE_FOLDER, STR_SCOPE_FLAT,
    STR_SCOPE_OTHER,
    // CORBEILLE : ramener, vider, et l'en-tete de la colonne qui porte la date de suppression.
    STR_BIN_RESTORE, STR_BIN_EMPTY, STR_BIN_DELETED_ON,
    // Mots-cles CACHES de chaque option : des synonymes que la recherche des Options accepte
    // sans qu'ils soient affiches ("zoom" trouve la taille de police). Separes par des
    // virgules, sans espace apres ; on evite de repeter les mots du titre et de la description.
    STR_OPTK_THEME, STR_OPTK_LANG, STR_OPTK_ANIM, STR_OPTK_FONTSIZE, STR_OPTK_VSYNC,
    STR_OPTK_FPSCAP, STR_OPTK_RECENTS, STR_OPTK_RECENTS_SHOW, STR_OPTK_RECENTS_N, STR_OPTK_THUMBS, STR_OPTK_ATTACH, STR_OPTK_FONT,
    STR_OPTK_CLEARTYPE, STR_OPTK_SPACING, STR_OPTK_ROUNDCORNERS, STR_OPTK_SYSSCHEME,
    STR_OPTK_SCHEME_LIGHT, STR_OPTK_SCHEME_DARK, STR_OPTK_ALTROWS, STR_OPTK_INACTIVE_OPACITY,
    STR_OPTK_SHOW_EXT, STR_OPTK_LONGPATHS, STR_OPTK_COMPACT_PATHS, STR_OPTK_BREADCRUMBS,
    STR_OPTK_HIDDEN_FILES, STR_OPTK_SYSTEM_FILES, STR_OPTK_GIT_STATUS, STR_OPTK_SORT_RECENTS,
    STR_OPTK_CALC_SIZES, STR_OPTK_CALC_SSD, STR_OPTK_CALC_HDD, STR_OPTK_CALC_NET,
    STR_OPTK_TOOLTIPS, STR_OPTK_CHECKBOXES, STR_OPTK_SINGLECLICK, STR_OPTK_SINGLECLICK_DIRS,
    STR_OPTK_HOVER_SELECT, STR_OPTK_HOVER_UNDERLINE, STR_OPTK_DBLCLICK_PARENT,
    STR_OPTK_OVERSCROLL, STR_OPTK_REVERSE_SCROLL, STR_OPTK_CHARKEY, STR_OPTK_INSPECTOR_LAYOUT,
    STR_OPTK_VIDEO_AUTOPLAY, STR_OPTK_STARTUP, STR_OPTK_NEWTAB,
    // Valeurs des reglages a choix fixe (demarrage, nouvel onglet, touches, inspecteur).
    STR_OPTV_LAST_SESSION, STR_OPTV_HOME, STR_OPTV_THISPC, STR_OPTV_CURRENT, STR_OPTV_FILTER,
    STR_OPTV_TYPEAHEAD, STR_OPTV_HOTKEY, STR_OPTV_AUTO, STR_OPTV_RIGHT, STR_OPTV_BOTTOM,
    // Infobulles des Options : la fleche "remettre par defaut", et les NOTES de certaines
    // lignes (une dependance a un autre reglage, une limite), montrees apres un temps de survol.
    STR_OPT_RESET_TIP, STR_OPTN_SIZES_OFF, STR_OPTN_SSD, STR_OPTN_NET, STR_OPTN_SINGLECLICK_DIRS,
    STR_OPTN_SCHEME, STR_OPTN_INACTIVE_OPACITY, STR_OPTN_LONGPATHS, STR_OPTN_LONGPATHS_ON,
    // Calcul de taille A LA DEMANDE (Alt+R, ou clic sur un "--").
    STR_CMDA_FOLDER_STATS,
    // Noms des langues ajoutees en meme temps que leurs tables (cf. i18n_lang_label).
    STR_LANGNAME_CS, STR_LANGNAME_SV, STR_LANGNAME_DA, STR_LANGNAME_NB, STR_LANGNAME_FI, STR_LANGNAME_HU, STR_LANGNAME_RO, STR_LANGNAME_EL, STR_LANGNAME_VI,
    STR_LANGNAME_ID, STR_LANGNAME_TH, STR_LANGNAME_HI, STR_LANGNAME_ZH_TW, STR_LANGNAME_PT_BR, STR_LANGNAME_AR, STR_LANGNAME_HE, STR_LANGNAME_FA,
    // Textes qui etaient ecrits en dur en francais / anglais dans le code.
    STR_OPT_HINT, STR_KEY_PRESS, STR_KEY_CONFLICT, STR_LOC_NOT_FOUND,
    // Recherche dans le contenu : popup remanie, historique, parcours, plafond de taille.
    STR_GREP_TITLE, STR_GREP_N_MATCHES, STR_GREP_N_FILES, STR_GREP_MASK_NONE, STR_GREP_HIST_TIP, STR_GREP_HIST_EMPTY, STR_GREP_TO_COL, STR_GREP_COL_NAME, STR_GREP_TIP_RERUN, STR_GREP_ROOT_HINT, STR_GREP_TIP_ROOT, STR_GREP_TIP_BROWSE, STR_GREP_ROOT_BAD, STR_CMD_GREP_NEXT, STR_CMD_GREP_PREV, STR_OPT_GREP_MAXSIZE, STR_OPTD_GREP_MAXSIZE, STR_OPTK_GREP_MAXSIZE,
    // Fichier de reglages illisible au lancement (cf. settings_take_notice).
    STR_UD_SET_ASIDE, STR_UD_LOCKED,
    // Menu d'un element : personnalisation (barre d'icones, sous-menu Plus, entrees masquees)
    STR_HAM_CTXMENU, STR_MENU_MORE, STR_CME_TITLE, STR_CME_SUB,
    STR_CME_STRIP, STR_CME_MENU, STR_CME_MORE, STR_CME_STRIP_EMPTY,
    STR_CME_MORE_EMPTY, STR_CME_SHELL, STR_CME_SHELL_NONE, STR_CME_SEP,
    STR_CME_RESET, STR_CME_SAVE, STR_CME_CANCEL, STR_CME_PREVIEW,
    STR_CME_PV_FILE, STR_CME_PV_DIR, STR_CME_PV_ARCHIVE, STR_CME_PV_LINK,
    STR_CME_HIDDEN_NOTE, STR_CME_TIP, STR_CME_EXTRACTTO, STR_CME_C_MULTI,
    STR_CME_C_NOSEARCH, STR_CME_C_ORDER, STR_CME_C_DIRS, STR_CME_C_ARCHIVES,
    STR_CME_C_LINKS, STR_CME_HIDE, STR_CME_SHOW, STR_CME_TO_MORE,
    STR_CME_TO_MENU, STR_CME_TO_STRIP, STR_CME_CUSTOMIZE,
    STR_CME_OPENWITH, STR_CME_C_FILES,
    STR_CMDD_SUBFOLDERS, STR_CMDD_GREP,
    STR_OPTL_ALT_STRENGTH, STR_OPTD_ALT_STRENGTH, STR_OPTK_ALT_STRENGTH, STR_OPTN_ALT_STRENGTH,
    STR_SBM_EXPAND, STR_SBM_COLLAPSE, STR_SBM_NEWTAB, STR_SBM_OTHER,
    STR_WEB_TO_WEB, STR_WEB_TO_CLASSIC, STR_WEB_NEW, STR_WEB_SEARCH, STR_CMD_WEBUI, STR_CMDD_WEBUI,
    STR_WEBNEW_DIR_D, STR_WEBNEW_FILE_D,
    STR_COUNT
} StrId;

// Langue active (lecture / ecriture).
Lang i18n_get_lang(void);
void i18n_set_lang(Lang l);

// Traduit un id dans la langue active. Fallback EN si la traduction manque
// (et "?" si meme l'EN manque -> signale un trou a corriger).
const char *tr(StrId id);

// Nom NATIF d'une langue (endonyme) : "English", "Francais", "Deutsch".
// Toujours dans sa propre langue, jamais traduit.
const char *i18n_lang_name(Lang l);

// Libelle du SELECTEUR : endonyme, puis le nom dans la langue courante -- "Deutsch - Allemand".
//
// L'endonyme seul suffirait a qui sait deja lire la langue qu'il cherche, mais pas a qui vient de
// mettre l'interface en chinois par erreur : c'est justement lui qui doit pouvoir retrouver sa
// ligne dans une interface qu'il ne dechiffre plus. L'endonyme est la sortie de secours, le nom
// traduit dit de quelle langue il s'agit. La langue ACTIVE n'affiche que son endonyme -- se
// traduire soi-meme n'apprend rien.
const char *i18n_lang_label(Lang l);

// Forme plurielle de `n` dans la langue `l` (0, 1 ou 2 ; cf. i18n.c).
int i18n_plural_form(Lang l, int n);
// Texte a FORMES ("%d dossier|%d dossiers", trois en polonais/russe/ukrainien, une en CJK) :
// la forme qui convient a `n` dans la langue courante. Le nombre est DANS la phrase traduite --
// jamais colle par le code, l'accord et la place du nombre changent d'une langue a l'autre.
// Tampon tournant (8) : valable le temps de quelques appels.
const char *trn(StrId id, int n);

// Mappe un PRIMARYLANGID Windows vers notre Lang. Pure (testable sans Win32).
Lang i18n_lang_from_langid(unsigned short primary_langid);
// Meme chose a partir du LANGID COMPLET : distingue en plus les variantes qui ont leur propre
// table (chinois traditionnel, portugais du Bresil). C'est ce que lit i18n_detect_default.
Lang i18n_lang_from_langid_full(unsigned short langid);

// Detecte la langue par defaut depuis la locale UI Windows (appelle le systeme).
Lang i18n_detect_default(void);

#endif // I18N_H
