// app/inspector.c — panneau de PREVIEW. Voir inspector.h pour le modele.
// Decodage d'images via WIC (Windows Imaging Component) : le decodeur natif de Windows,
// qui lit PNG/JPEG/BMP/GIF/TIFF/ICO (+ WebP/AVIF/HEIF si les codecs systeme sont installes).
// Metadonnees completes via le PROPERTY STORE du shell (les memes proprietes, avec les memes
// libelles localises, que l'onglet "Details" de l'Explorateur).

#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <initguid.h>     // DEFINIT les GUID des headers suivants dans CE .obj (pas de lib GUID)
#include <wincodec.h>     // WIC : IWICImagingFactory & co
#include <shobjidl.h>     // SHGetPropertyStoreFromParsingName
#include <propsys.h>      // IPropertyStore, PSGetPropertyDescription, PSFormatForDisplayAlloc
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include "inspector.h"
#include "zipfmt.h"   // preview des entrees d'archive .zip (copie extraite dans %TEMP%)
#include "mtp.h"      // preview des fichiers d'un telephone (copie faite en fond)
#include "animimg.h"  // GIF / WebP animes : lecture dans un fil a part
#include "videoplay.h" // videos : Media Foundation
#include "mediacover.h" // pochette d'un fichier audio
#include "mailtext.h"   // mails (.eml, .msg) mis en texte
#include <limits.h>
#include "app.h"
#include "ui_state.h"
#include "ui.h"           // push_rect, push_shadow, shape_clip_clamp
#include "widgets.h"      // toolbar_button
#include "scroll.h"       // barre de defilement du texte
#include "font.h"
#include "theme.h"
#include "pool.h"        // decodage de region : threadpool partage
#include "glyphs.h"       // ICON_CLOSE, ICON_I_*, ICON_CHEVRON_*
#include "icons.h"        // icons_get_file (grande icone pour les non-images)
#include "files.h"        // files_format_size / files_format_time
#include "i18n.h"         // tr(STR_SEL_*) : libelles du recapitulatif de selection
#include "settings.h"     // settings_mark_dirty (critere de tri du recapitulatif)
#include "fileops.h"      // fileops_copy_text (copie de la selection texte)
#include "webui.h"        // g_web_ui : en version web, le panneau est une carte
#include "tooltip.h"      // infobulles des boutons-icones de la fiche web
#include "utf8.h"         // utf8_next (hit-test du caret dans le texte)
#include "renderer.h"     // renderer_texture_*, renderer_set_preview
#include "arena.h"
#include "tgadec.h"     // TGA : Windows n'a pas de decodeur pour ce format
#include <math.h>

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "propsys.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")

// ============================== Etat ==============================

static int   g_open  = 0;
static int   g_mode  = 0;        // placement : 0 = auto, 1 = force droite, 2 = force bas

// Reglage Options : impose la disposition par defaut. Les boutons de l'inspecteur ecrivent
// dans la meme variable -- le reglage donne l'etat de depart, l'utilisateur reste libre de
// le changer a la volee pour la session.
void inspector_set_layout(int mode) {
    if (mode < 0 || mode > 2) mode = 0;
    g_mode  = mode;
    g_dirty = 1;
}
static int   g_side_right = 1;   // cote EFFECTIF de la frame courante (1 = droite, 0 = bas)
static float g_ratio = 0.42f;    // part du contenu occupee par l'inspector

// Fichier courant.
static char  g_path[1024] = "";
static char  g_name[768]  = "";
static char  g_type[48]   = "";
static int   g_is_dir     = 0;
static unsigned long long g_size = 0;
static char  g_created[64]  = "";  // dates formatees (niveau 1 de la carte d'infos)
static char  g_modified[64] = "";

// Image decodee (0 si le fichier n'est pas une image decodable).
static unsigned int g_tex = 0;
static int   g_img_w = 0, g_img_h = 0;
// Rapport entre la texture qu'on affiche et l'image du FICHIER. Vaut 1 presque toujours ; il
// descend quand le plafond de 4096 a reduit la source (une image de 10000 de large donne 0,41).
// Sans lui, tout ce qu'on annonce a l'utilisateur porte sur une image qui n'existe que chez
// nous : le badge affichait « 14 % » la ou le rapport reel etait 5,7 %, et « 1:1 » ne montrait
// pas le pixel du fichier. Rotation comprise : le reducteur garde les proportions, donc le
// rapport est le meme sur les deux axes et survit a un quart de tour.
static float g_img_scale = 1.0f;

// Deplacement dans l'image, en pixels ECRAN, 0 = centree. N'a de sens que lorsque l'image
// depasse sa zone -- ce qui n'arrivait jamais avant que 1:1 vise le pixel du fichier : on
// affichait alors le centre, et rien d'autre n'etait atteignable.
static float g_pan_x = 0.0f, g_pan_y = 0.0f;
static int   g_pan_drag = 0;
static float g_pan_grab_x = 0.0f, g_pan_grab_y = 0.0f;   // souris et pan au moment de la prise
static float g_pan_from_x = 0.0f, g_pan_from_y = 0.0f;
// Amplitude autorisee, recalculee a chaque frame par la mise en page (l'image, la zone et le
// zoom bougent) : le bornage doit se faire la ou les trois sont connus.
static float g_pan_max_x = 0.0f, g_pan_max_y = 0.0f;

static void pan_reset(void) { g_pan_x = g_pan_y = 0.0f; g_pan_drag = 0; }

// Tuile de detail (§ plus bas) : son module a besoin de exif_transform, donc il vit apres
// ses appelants. Trois declarations avancees valent mieux qu'un deplacement de code.
static void tile_drop(void);
static void tile_pump(void);
static void tile_request(float fx, float fy, float fw, float fh);
static int   g_zoom_mode = 0;    // 0 = ajuste (agrandi par facteur ENTIER seulement), 1 = 1:1,
                                 // 2 = etendre (taille figee),
                                 // 3 = libre (molette)
static float g_ext_scale = 0.0f; // mode "etendre" : echelle FIGEE (= "ajuste" au moment du clic)
static int   g_ext_capture = 0;  // 1 = re-capturer g_ext_scale a la prochaine frame
// Zoom LIBRE, pose par la molette. L'echelle est tenue en pixels d'ecran par pixel du FICHIER,
// pas de texture : elle survit ainsi a un rechargement (rotation, sauvegarde par un editeur)
// qui reduirait la texture autrement. C'est un zoom de passage : changer de fichier rend le
// mode d'ou l'on etait parti.
static float g_free_spf  = 1.0f;
static int   g_zoom_prev = 0;
// Grille des pixels du fichier, dessinee seulement quand un pixel est assez grand pour qu'elle
// ne mange pas l'image : a 8 px d'ecran par pixel, le trait d'un pixel en couvre 1/8.
#define GRID_MIN_PX 8.0f
static int   g_grid = 0;
// Mise en page de la derniere frame, pour la molette : elle ancre le zoom sous le curseur et
// doit donc savoir ou l'image etait posee et a quelle echelle.
static float g_lay_ix, g_lay_iy, g_lay_dw, g_lay_dh;
static float g_lay_scale = 0.0f, g_lay_fit = 0.0f;   // pixels d'ecran par pixel de TEXTURE
// Rotation de la VUE, en quarts de tour horaires (0..3). Elle ne touche PAS le fichier :
// c'est un etat d'affichage, au meme titre que le zoom, et il se remet a zero en changeant
// d'image -- sinon on retrouverait la photo suivante de travers sans comprendre pourquoi.
static int   g_view_rot  = 0;
// Zone ou l'IMAGE est affichee, retenue pour le hit-test du clic droit. Largeur 0 = aucune
// image a l'ecran (texte, PDF, ou rien) : le clic droit n'a alors pas de cible ici.
static float g_img_ax, g_img_ay, g_img_aw, g_img_ah;
// Portion VISIBLE de l'image dessinee (intersection avec la zone) : c'est sur elle que se
// posent les boutons flottants, pas sur la zone entiere qui inclut le damier autour.
static float g_shown_x, g_shown_y, g_shown_w, g_shown_h;
// Luminance moyenne de l'image, 0 = noire, 1 = blanche. Mesuree UNE FOIS au chargement :
// elle decide de la couleur de la pastille des boutons. Par frame elle scintillerait au zoom.
static float g_img_luma = 0.5f;
static int   g_checker   = 1;    // damier de transparence
static int   g_dark_bg   = 0;    // fond sombre (quand le damier est coupe)

// PDF : rendu page a page via pdfview.cpp ; la page rendue DEVIENT l'image de preview
// (g_tex), donc les modes de zoom et la minimap marchent dessus gratuitement.
static int   g_pdf_pages = 0;    // > 0 : le fichier courant est un PDF
static int   g_pdf_page  = 0;    // page affichee (0-based)

// Texte (.txt & co) : contenu + index des debuts de ligne + defilement + selection.
#define TXT_MAX (1024 * 1024)    // on charge au plus 1 Mo (largement assez pour un apercu)
static char  *g_txt = NULL;          // contenu NORMALISE : UTF-8, \n seuls, tabs -> espaces
static int    g_txt_len = 0;
static int   *g_txt_lines = NULL;    // offset du DEBUT de chaque ligne dans g_txt
static int    g_txt_nlines = 0;
static int    g_txt_active = 0;      // 1 = le fichier courant s'affiche en mode texte
static float  g_txt_scroll = 0.0f;
static ScrollView g_txt_sv;          // sa barre (cf. ui/scroll.h)
static int    g_txt_sel_a = 0, g_txt_sel_b = 0;   // selection en offsets d'OCTETS (a = ancre)
// ALLER A UNE LIGNE (recherche dans le contenu). La demande peut preceder le chargement -- la
// navigation vers le dossier est asynchrone, le fichier arrive apres -- donc elle attend par
// CHEMIN, et ne s'applique qu'au fichier qu'elle nomme. Le defilement lui-meme se pose au dessin,
// seul endroit ou la hauteur du cadre et le decoupage en segments sont connus.
static char   g_goto_path[1024] = "";
static int    g_goto_line = 0;         // en attente (0 = rien)
static int    g_txt_goto = 0;          // a appliquer au prochain dessin
static int    g_txt_mark = 0;          // ligne marquee (bande discrete), 0 = aucune
static float  g_tx_x, g_tx_y, g_tx_w, g_tx_h;     // zone de texte de la derniere frame (hit-test)
// Un FICHIER texte (pas un mail mis en forme) se lit comme du code : numeros de ligne, et
// police a CHASSE FIXE pour que les colonnes s'alignent -- sauf s'il contient une ecriture
// complexe, que seule la voie shapee sait dessiner (cf. font_needs_shaping). Decide pour tout
// le fichier : decoupage, clic et selection doivent mesurer avec la MEME police que le dessin.
static int    g_txt_code = 0;          // 1 = fichier texte : gouttiere de numeros
static int    g_txt_mono = 0;          // 1 = chasse fixe

// LIGNES D'AFFICHAGE : les lignes du fichier, re-coupees a la largeur du cadre (word-wrap).
// Recalculees quand la largeur change (drag du separateur) ; la selection, en offsets
// GLOBAUX dans g_txt, survit telle quelle a un re-wrap.
// ln : numero (1..) de la ligne du FICHIER que ce segment commence, 0 pour la suite d'une
// ligne repliee -- un numero ne s'affiche qu'une fois par ligne, comme dans un editeur.
typedef struct WrapLine { int a, b, ln; } WrapLine;   // segment [a, b) dans g_txt
static WrapLine *g_wraps = NULL;
static int       g_nwraps = 0;
static float     g_wrap_w = -1.0f;   // largeur pour laquelle g_wraps est valide

// --- Recapitulatif de selection multiple (rempli par main.c, cf. inspector.h) ---
static InspSelType g_sel[INSP_SEL_TYPES_MAX];
static int  g_sel_ntypes = 0;
static int  g_sel_n = 0, g_sel_dirs = 0, g_sel_files = 0;
static unsigned long long g_sel_total = 0;
static int  g_sel_total_known = 1;
static int  g_sel_sort = 0;   // 0 = par nombre, 1 = par taille

// Carte d'infos : 0 = fermee, 1 = basique (chemin/type/taille/dates), 2 = complete (shell).
static int   g_info = 0;
#define META_MAX 40
static char  g_meta_label[META_MAX][64];
static char  g_meta_value[META_MAX][160];
static int   g_meta_n = 0;
static int   g_props_loaded = 0;   // les proprietes shell sont chargees PARESSEUSEMENT

// Rects de la frame courante (poses par inspector_split, lus par build/emit/divider).
static float g_ix, g_iy, g_iw, g_ih;       // zone de l'inspector
static float g_ox, g_oy, g_ow, g_oh;       // sa tranche entiere (version web : la carte y est posee)
// Coin bas-droit ou s'ancrent les controles FLOTTANTS (badge de zoom, pastilles de lecture) :
// celui de la zone d'apercu -- le bas de l'inspecteur, sauf quand la fiche web est dessous.
static float s_float_r, s_float_b;
static float g_dx, g_dy, g_dw, g_dh;       // separateur
static float g_ccx, g_ccy, g_ccw, g_cch;   // zone de contenu COMPLETE (pour le drag du separateur)

static IWICImagingFactory *g_wic = NULL;

// --- Image ANIMEE (GIF, WebP) : cf. animimg.h ----------------------------------------------
// La texture d'apercu est la meme que pour une image fixe ; seules ses donnees changent d'une
// image a l'autre. Tout le reste de l'apercu (zoom, deplacement, damier) l'ignore.
static AnimImg *g_anim = NULL;
static int    g_anim_n       = 0;    // nombre d'images
static int    g_anim_idx     = 0;    // image affichee
static int    g_anim_loops   = 0;    // tours prevus par le fichier (0 = sans fin)
static int    g_anim_turns   = 0;    // tours acheves
static int    g_anim_paused  = 0;    // pause demandee (ne survit pas a un changement de fichier)
static int    g_anim_over    = 0;    // tours epuises : arretee sur la derniere image
static int    g_anim_want    = -1;   // image demandee pas a pas (-1 = aucune)
static int    g_anim_waiting = 0;    // l'heure est passee avant que le fil ait fini : il reveillera
static int    g_anim_start   = 0;    // image de reprise au prochain chargement (rotation)
static double g_anim_due     = 0.0;  // heure de la prochaine image

// --- VIDEO : cf. videoplay.h ---------------------------------------------------------------
// Meme texture d'apercu que les images. Elle est a la taille AFFICHEE (g_vid_tw x g_vid_th),
// pas a celle du fichier, qui reste dans g_img_w / g_img_h pour la mise en page et le zoom :
// le dessin echantillonne la texture en coordonnees 0..1, sa resolution ne change rien a la
// place qu'elle occupe.
static VideoPlay *g_vid = NULL;
static int    g_vid_error   = 0;     // lecture impossible : le dire sous l'icone
static int    g_vid_started = 0;     // lancee au moins une fois : le grand bouton disparait
static int    g_vid_tw = 0, g_vid_th = 0;
static int    g_vid_seek_drag = 0;   // glissement sur la barre de temps
static int    g_vid_resume = 0;      // relancer la lecture au lacher de la barre
static double g_vid_drag_t = 0.0;    // position montree pendant le glissement
static float  g_vid_bar_x, g_vid_bar_y, g_vid_bar_w, g_vid_bar_h;   // barre de temps (hit-test)
// En lecture, la boucle se reveille a ce rythme pour demander au moteur s'il a une image
// nouvelle ; elle ne dessine que s'il en a une. Un reveil sans rendu coute quelques
// microsecondes ; dessiner a chaque reveil couterait une frame entiere.
#define VIDEO_POLL_MS 4.0
// Un SON n'a pas d'images a attendre : on ne redessine que pour faire avancer le temps affiche.
#define AUDIO_TICK_MS 250.0
#define COVER_PX      512      // pochette demandee au shell (cote maximal)
static int      g_vid_meta  = 0;       // dimensions / nature (image ou son) connues
static int      g_vid_audio = 0;       // un son : pochette ou icone, pas d'images
static wchar_t  g_vid_path[1024];      // pour demander la pochette une fois la nature connue
static MediaCover *g_cover  = NULL;
static double   g_aud_next  = 0.0;     // prochain rafraichissement du temps (son en lecture)
static int      g_vid_vol_drag = 0;    // glissement sur le curseur de volume
static float    g_vol_x, g_vol_w;      // curseur de volume (meme bande verticale que la barre)
static float    g_vol_zone_x, g_vol_zone_w;   // haut-parleur + curseur : zone de la molette
static HWND     g_prop_hwnd;         // (definis plus bas) : le message qui reveille la boucle
static unsigned g_prop_msg;

// ============================== Chargement ==============================

static void drop_image(void) {
    if (g_anim) { animimg_close(g_anim); g_anim = NULL; }
    if (g_vid)  { video_close(g_vid); g_vid = NULL; }   // arrete aussi le son
    if (g_cover) { cover_close(g_cover); g_cover = NULL; }
    g_vid_error = 0; g_vid_seek_drag = 0; g_vid_vol_drag = 0; g_vid_tw = g_vid_th = 0;
    g_vid_meta = 0; g_vid_audio = 0;
    g_anim_n = 0; g_anim_want = -1; g_anim_waiting = 0;
    if (g_tex) { renderer_texture_destroy(g_tex); renderer_set_preview(0); g_tex = 0; }
    g_img_w = g_img_h = 0;
    g_img_scale = 1.0f;
    g_lay_scale = 0.0f;
    pan_reset();
    tile_drop();   // la tuile decrivait l'image precedente
}

// Decode `wpath` via WIC -> texture GPU BGRA mipmappee. Echec silencieux (pas une image).
// --- Orientation EXIF -----------------------------------------------------------------------
// Un appareil photo n'oriente pas ses pixels : le capteur ne tourne pas avec le boitier. Une
// photo prise a la verticale est donc ENREGISTREE couchee, accompagnee d'un champ qui dit
// comment la redresser a l'affichage. Ne pas lire ce champ, c'est montrer la photo de travers
// -- ce que faisaient nos apercus, seuls a le faire face a l'Explorateur ou a un navigateur.
//
// Le champ vaut 1 a 8 : quatre rotations, chacune avec ou sans miroir. 1, 3, 6 et 8 couvrent
// l'immense majorite des cas ; les variantes miroir viennent des cameras frontales et des
// scanners.
static WICBitmapTransformOptions exif_transform(IWICBitmapFrameDecode *frame) {
    IWICMetadataQueryReader *qr = NULL;
    if (FAILED(IWICBitmapFrameDecode_GetMetadataQueryReader(frame, &qr)) || !qr)
        return WICBitmapTransformRotate0;

    unsigned o = 1;
    PROPVARIANT pv;
    PropVariantInit(&pv);
    // Chemin JPEG. Les autres conteneurs rangent le champ ailleurs (ou pas du tout) : l'echec
    // est le cas NORMAL pour un PNG ou une capture d'ecran, pas une erreur a signaler.
    if (SUCCEEDED(IWICMetadataQueryReader_GetMetadataByName(qr, L"/app1/ifd/{ushort=274}", &pv))
        && pv.vt == VT_UI2)
        o = pv.uiVal;
    PropVariantClear(&pv);
    IWICMetadataQueryReader_Release(qr);

    switch (o) {
        case 2: return WICBitmapTransformFlipHorizontal;
        case 3: return WICBitmapTransformRotate180;
        case 4: return WICBitmapTransformFlipVertical;
        case 5: return WICBitmapTransformRotate90  | WICBitmapTransformFlipHorizontal;
        case 6: return WICBitmapTransformRotate90;
        case 7: return WICBitmapTransformRotate270 | WICBitmapTransformFlipHorizontal;
        case 8: return WICBitmapTransformRotate270;
        default: return WICBitmapTransformRotate0;   // 1, absent, ou valeur aberrante
    }
}

// Luminance moyenne, echantillonnee : ~4000 points suffisent a trancher clair / sombre, et
// evitent de parcourir 12 megapixels pour une decision binaire.
static float image_luma(const unsigned char *px, int w, int h) {
    size_t total = (size_t)w * (size_t)h, step = total / 4096;
    if (step < 1) step = 1;
    double sum = 0.0; size_t n = 0;
    for (size_t i = 0; i < total; i += step) {
        const unsigned char *q = px + i * 4;   // BGRA
        sum += 0.114 * q[0] + 0.587 * q[1] + 0.299 * q[2];
        n++;
    }
    return n ? (float)(sum / (double)n / 255.0) : 0.5f;
}

static void anim_upload(const unsigned char *px) {
    renderer_texture_update(g_tex, 0, 0, g_img_w, g_img_h, px);
    renderer_texture_gen_mips(g_tex);
}

// Image animee ? La montre (premiere image) et lance la lecture ; 0 sinon -- une image fixe,
// meme en .gif, garde le chemin ordinaire. L'extension ne sert qu'a ne pas sonder chaque
// fichier : le CONTENU decide ensuite (cf. animimg.c).
static int load_anim(const wchar_t *wpath) {
    const wchar_t *dot = wcsrchr(wpath, L'.');
    int start = g_anim_start;
    g_anim_start = 0;
    if (!dot || (_wcsicmp(dot, L".gif") != 0 && _wcsicmp(dot, L".webp") != 0)) return 0;
    AnimImg *a = animimg_open(wpath, g_view_rot, start, g_prop_hwnd, g_prop_msg);
    if (!a) return 0;
    int w = 0, h = 0, idx = 0, d = 100;
    animimg_size(a, &w, &h);
    const unsigned char *px = animimg_take(a, &idx, &d);
    if (px && w > 0 && h > 0) g_tex = renderer_texture_create(w, h, RTEX_BGRA_MIPS);
    if (!g_tex) {
        if (px) animimg_release(a);
        animimg_close(a);
        return 0;
    }
    g_img_w = w; g_img_h = h;
    g_img_scale = 1.0f;
    g_img_luma = image_luma(px, w, h);
    anim_upload(px);
    animimg_release(a);
    g_anim = a;
    g_anim_n = animimg_frames(a);
    g_anim_loops = animimg_loops(a);
    g_anim_idx = idx;
    g_anim_turns = 0; g_anim_over = 0; g_anim_want = -1; g_anim_waiting = 0;
    g_anim_due = now_ms() + d;
    return 1;
}

static void load_image(const wchar_t *wpath) {
    drop_image();
    if (load_anim(wpath)) return;
    if (!g_wic &&
        FAILED(CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                                &IID_IWICImagingFactory, (void **)&g_wic))) return;

    IWICBitmapDecoder     *dec   = NULL;
    IWICBitmapFrameDecode *frame = NULL;
    IWICBitmapFlipRotator *rot   = NULL;   // redressement EXIF
    IWICBitmapFlipRotator *rot2  = NULL;   // rotation demandee par l'utilisateur
    IWICBitmap            *cache = NULL;   // frame decodee en RAM (prealable a la rotation)
    IWICBitmapSource      *src   = NULL;   // source courante (frame, puis scaler eventuel)
    IWICBitmapScaler      *scal  = NULL;
    IWICBitmapSource      *conv  = NULL;
    IWICBitmap            *mem   = NULL;   // image decodee par NOS soins (TGA), vue par WIC

    // NOTE : ce chemin s'execute pour TOUT fichier, pas seulement les images -- le texte n'est
    // tente qu'apres l'echec de WIC. C'est donc lui qui determine ce que l'apercu retient.
    //
    // WIC ouvre le fichier lui-meme, avec un partage qu'on ne choisit pas. On a essaye de lui
    // fournir notre propre flux pour desserrer ca : d'abord SHCreateStreamOnFileEx en
    // STGM_SHARE_DENY_NONE (sans effet -- le modele STGM n'accorde jamais le partage en
    // SUPPRESSION), puis un IStream maison ouvert avec les trois partages. MESURE : aucune
    // difference, ni avec ni sans anti-rebond (30/30 contre 29/30, puis 4/30 contre 3/30 sur
    // une reproduction de sauvegarde-par-remplacement). Ce n'est pas la duree de l'ouverture
    // qui genait, c'est la FREQUENCE des relectures -- traitee dans inspector_file_changed.
    // Les 160 lignes de flux maison ont donc ete retirees : de la complexite qui ne payait pas.
    if (SUCCEEDED(IWICImagingFactory_CreateDecoderFromFilename(g_wic, wpath, NULL, GENERIC_READ,
                                                               WICDecodeMetadataCacheOnDemand, &dec))) {
        if (FAILED(IWICBitmapDecoder_GetFrame(dec, 0, &frame))) { IWICBitmapDecoder_Release(dec); return; }
        src = (IWICBitmapSource *)frame;
    } else {
        // Pas un format connu de WIC. Un TGA (textures, sprites) passe par notre decodeur ; le
        // resultat devient un bitmap WIC en memoire, et toute la suite -- reduction, rotation,
        // conversion -- s'applique sans le savoir.
        const wchar_t *dot = wcsrchr(wpath, L'.');
        int tw = 0, th = 0;
        unsigned char *tpx = (dot && _wcsicmp(dot, L".tga") == 0) ? tga_load_file(wpath, &tw, &th) : NULL;
        if (tpx) {
            if (FAILED(IWICImagingFactory_CreateBitmapFromMemory(g_wic, (UINT)tw, (UINT)th,
                           &GUID_WICPixelFormat32bppBGRA, (UINT)tw * 4, (UINT)tw * 4 * (UINT)th, tpx, &mem)))
                mem = NULL;
            free(tpx);   // CreateBitmapFromMemory a copie les pixels
        }
        if (!mem) return;   // pas une image
        src = (IWICBitmapSource *)mem;
    }

    UINT w = 0, h = 0;
    IWICBitmapSource_GetSize(src, &w, &h);

    // --- REDUCTION D'ABORD -----------------------------------------------------------------
    // Tres grandes images : reduites a 4096 max (limite raisonnable de texture ET de RAM).
    // 4096 x 4096 x 4 = 64 Mo : c'est le plafond de ce qu'un apercu peut couter, quelle que
    // soit l'image. Le reducteur TIRE ses pixels du decodeur au fil de l'eau -- l'image
    // complete n'existe jamais en memoire.
    //
    // Cette etape passe AVANT la rotation, et l'ordre n'est pas indifferent : la rotation
    // materialise sa source (voir plus bas). La faire d'abord reviendrait a poser l'image
    // ENTIERE en RAM avant de la reduire -- sur une image de 80 000 pixels de cote, plusieurs
    // gigaoctets pour un apercu de 4096. Reduire d'abord borne ce tampon a 64 Mo.
    g_img_scale = 1.0f;
    if (w > 4096 || h > 4096) {
        float sc = (w > h) ? 4096.0f / (float)w : 4096.0f / (float)h;
        UINT nw = (UINT)((float)w * sc), nh = (UINT)((float)h * sc);
        g_img_scale = sc;   // ce qu'on montrera n'est plus l'image : le dire (cf. g_img_scale)
        if (nw < 1) nw = 1;
        if (nh < 1) nh = 1;
        if (SUCCEEDED(IWICImagingFactory_CreateBitmapScaler(g_wic, &scal)) &&
            SUCCEEDED(IWICBitmapScaler_Initialize(scal, src, nw, nh, WICBitmapInterpolationModeFant)))
            src = (IWICBitmapSource *)scal;
    }

    // --- ROTATION ENSUITE ------------------------------------------------------------------
    // Redressement EXIF, compose avec la rotation demandee par l'utilisateur. On enchaine deux
    // rotateurs plutot que de fusionner les transformations : combiner un quart de tour avec un
    // eventuel miroir demande une table de cas, alors que deux rotateurs successifs disent
    // exactement ce qu'ils font.
    WICBitmapTransformOptions topt = frame ? exif_transform(frame) : WICBitmapTransformRotate0;
    WICBitmapTransformOptions uopt = (g_view_rot == 1) ? WICBitmapTransformRotate90
                                   : (g_view_rot == 2) ? WICBitmapTransformRotate180
                                   : (g_view_rot == 3) ? WICBitmapTransformRotate270
                                                       : WICBitmapTransformRotate0;
    if (topt != WICBitmapTransformRotate0 || uopt != WICBitmapTransformRotate0) {
        // La source est d'abord MATERIALISEE en memoire. Faire pivoter directement une source
        // paresseuse est un piege : un JPEG se decode par bandes, de haut en bas, alors qu'une
        // rotation d'un quart de tour lit EN COLONNES. Le decodeur reprend alors l'image pour
        // chaque colonne demandee -- sur une photo de 12 megapixels, l'apercu ne rendait plus la
        // main. Materialisee une fois, la source offre un acces aleatoire et la rotation devient
        // immediate. Grace a la reduction faite AVANT, ce tampon ne depasse jamais 64 Mo.
        if (SUCCEEDED(IWICImagingFactory_CreateBitmapFromSource(g_wic, src, WICBitmapCacheOnLoad, &cache)))
            src = (IWICBitmapSource *)cache;
        if (topt != WICBitmapTransformRotate0 &&
            SUCCEEDED(IWICImagingFactory_CreateBitmapFlipRotator(g_wic, &rot)) &&
            SUCCEEDED(IWICBitmapFlipRotator_Initialize(rot, src, topt)))
            src = (IWICBitmapSource *)rot;
        if (uopt != WICBitmapTransformRotate0 &&
            SUCCEEDED(IWICImagingFactory_CreateBitmapFlipRotator(g_wic, &rot2)) &&
            SUCCEEDED(IWICBitmapFlipRotator_Initialize(rot2, src, uopt)))
            src = (IWICBitmapSource *)rot2;
    }

    // Dimensions FINALES, relues sur la chaine complete : un quart de tour a pu echanger
    // largeur et hauteur, et la reduction les a changees toutes deux.
    IWICBitmapSource_GetSize(src, &w, &h);

    // Conversion vers BGRA 8 bits (notre format de texture), quel que soit le format source.
    if (SUCCEEDED(WICConvertBitmapSource(&GUID_WICPixelFormat32bppBGRA, src, &conv)) && w > 0 && h > 0) {
        unsigned char *px = (unsigned char *)malloc((size_t)w * h * 4);
        if (px && SUCCEEDED(IWICBitmapSource_CopyPixels(conv, NULL, w * 4, w * h * 4, px))) {
            g_img_luma = image_luma(px, (int)w, (int)h);
            g_tex = renderer_texture_create((int)w, (int)h, RTEX_BGRA_MIPS);
            if (g_tex) {
                renderer_texture_update(g_tex, 0, 0, (int)w, (int)h, px);
                renderer_texture_gen_mips(g_tex);   // mips : reduction propre aux petits zooms
                g_img_w = (int)w; g_img_h = (int)h;
            }
        }
        free(px);
    }

    if (conv)  IWICBitmapSource_Release(conv);
    if (scal)  IWICBitmapScaler_Release(scal);
    if (rot2)  IWICBitmapFlipRotator_Release(rot2);
    if (rot)   IWICBitmapFlipRotator_Release(rot);
    if (cache) IWICBitmap_Release(cache);
    if (frame) IWICBitmapFrameDecode_Release(frame);
    if (dec)   IWICBitmapDecoder_Release(dec);
    if (mem)   IWICBitmap_Release(mem);
}

// Recharge l'image courante depuis le disque. Le moteur ne dessine que des quadrilateres
// alignes sur les axes : un quart de tour n'est pas exprimable par une zone de texture, il
// faudrait echantillonner en transpose. On repasse donc par le decodeur, qui compose la
// rotation avec le redressement EXIF. Mesure : ~94 ms sur une photo de 12 megapixels --
// imperceptible pour une action au clic, et cela evite d'ouvrir un mode de nuanceur dans les
// DEUX backends pour un gain que personne ne verrait.
static void reload_image(void) {
    if (!g_path[0]) return;
    wchar_t wp[1024];
    if (MultiByteToWideChar(CP_UTF8, 0, g_path, -1, wp, 1024) <= 0) return;
    if (g_anim) g_anim_start = g_anim_idx;   // une animation reprend ou elle en etait
    drop_image();
    load_image(wp);
}

// Quart de tour de la VUE. `dir` > 0 : horaire ; sinon antihoraire.
// L'image est-elle deplacable sous ce point ? Vrai seulement si elle deborde vraiment : sinon
// le curseur promettrait un mouvement qui n'arriverait pas.
int inspector_pan_at(int mx, int my) {
    if (!g_open || !g_tex) return 0;
    if (g_pan_max_x <= 0.5f && g_pan_max_y <= 0.5f) return 0;
    return inspector_image_at(mx, my);
}

void inspector_pan_down(int mx, int my) {
    g_pan_drag = 1;
    g_pan_grab_x = (float)mx; g_pan_grab_y = (float)my;
    g_pan_from_x = g_pan_x;   g_pan_from_y = g_pan_y;
}

// L'image SUIT la souris (on deplace l'image, pas une fenetre sur l'image) : c'est le sens que
// tout le monde attend d'une prise directe. Le bornage se fait dans la mise en page, qui seule
// connait la taille reelle a cette frame.
void inspector_pan_move(int mx, int my) {
    if (!g_pan_drag) return;
    g_pan_x = g_pan_from_x + ((float)mx - g_pan_grab_x);
    g_pan_y = g_pan_from_y + ((float)my - g_pan_grab_y);
}

void inspector_pan_up(void) { g_pan_drag = 0; }

void inspector_rotate(int dir) {
    pan_reset();
    tile_drop();
    if (!g_tex) return;                       // rien a faire hors image decodee
    g_view_rot = (g_view_rot + (dir > 0 ? 1 : 3)) & 3;
    reload_image();
    g_ext_capture = 1;   // largeur et hauteur ont pu s'echanger : "ajuster" se recalcule
    g_dirty = 1;
}

static void drop_text(void) {
    free(g_txt);       g_txt = NULL;       g_txt_len = 0;
    free(g_txt_lines); g_txt_lines = NULL; g_txt_nlines = 0;
    free(g_wraps);     g_wraps = NULL;     g_nwraps = 0;
    g_wrap_w = -1.0f;
    g_txt_active = 0;
    g_txt_code = g_txt_mono = 0;
    g_txt_scroll = 0.0f;
    g_txt_sel_a = g_txt_sel_b = 0;
    g_txt_goto = 0; g_txt_mark = 0;
}

// Mesure / dessin du texte de l'apercu, dans la police choisie pour le fichier (cf. g_txt_mono).
// TOUS les chemins passent par la : un decoupage mesure dans une police et un dessin dans une
// autre decaleraient la selection et le clic du texte vu.
static float txt_width(const char *s) {
    return g_txt_mono ? font_text_width_mono(&g_menu_font, s) : font_text_width(&g_menu_font, s);
}
static void txt_emit(const char *s, float x, float y, Color c, float cx, float cy, float cw, float ch) {
    if (g_txt_mono) font_emit_text_mono(&g_small_arena, &g_menu_font, s, x, y, COL(c), cx, cy, cw, ch);
    else            font_emit_text     (&g_small_arena, &g_menu_font, s, x, y, COL(c), cx, cy, cw, ch);
}

void inspector_goto_line(const char *abs_path, int line) {
    if (!abs_path || line <= 0) return;
    if (!g_open) g_open = 1;
    if (strcmp(abs_path, g_path) == 0 && g_txt_active) { g_txt_goto = line; g_dirty = 1; return; }
    snprintf(g_goto_path, sizeof(g_goto_path), "%s", abs_path);
    g_goto_line = line;
    // Le meme fichier deja affiche autrement qu'en texte (extension inconnue : grande icone) :
    // on oublie le memo pour que le prochain set_file le recharge, en texte cette fois.
    if (strcmp(abs_path, g_path) == 0) g_path[0] = 0;
}

// Avance d'UN caractere (pointe par s+off, longueur nx-off octets). Voie rapide ASCII via
// une petite table (l'essentiel d'un fichier texte), mesure par glyphe sinon.
static float g_adv_ascii[95];   // avances de ' ' (32) a '~' (126), remplies par wrap_rebuild
static float char_advance(const char *s, int off, int nx) {
    unsigned char c = (unsigned char)s[off];
    if (c >= 32 && c < 127) return g_adv_ascii[c - 32];
    char ch[8];
    int cl = nx - off;
    if (cl > 7) cl = 7;
    memcpy(ch, s + off, (size_t)cl);
    ch[cl] = 0;
    return txt_width(ch);
}

// (Re)decoupe toutes les lignes du fichier en SEGMENTS qui tiennent dans `width` px :
// word-wrap glouton (coupe au dernier espace, ou en plein mot si un mot depasse a lui
// seul la largeur). Appele quand la largeur du cadre change (drag du separateur).
static void wrap_rebuild(float width) {
    free(g_wraps); g_wraps = NULL; g_nwraps = 0;
    g_wrap_w = width;
    if (!g_txt || width < 8.0f) return;

    for (int i = 0; i < 95; i++) {   // table ASCII (rapide : les glyphes sont deja en cache)
        char ch[2] = { (char)(32 + i), 0 };
        g_adv_ascii[i] = txt_width(ch);
    }

    int cap = 512;
    g_wraps = (WrapLine *)malloc(sizeof(WrapLine) * (size_t)cap);
    if (!g_wraps) return;

    for (int li = 0; li < g_txt_nlines; li++) {
        int ls = g_txt_lines[li];
        int le = (li + 1 < g_txt_nlines) ? g_txt_lines[li + 1] - 1 : g_txt_len;

        int seg = ls;                 // debut du segment courant
        float pen = 0.0f;
        int last_sp = -1;             // dernier espace (point de coupe propre)
        for (int off = ls; off < le; ) {
            int nx = ((unsigned char)g_txt[off] < 0x80) ? off + 1 : utf8_next(g_txt, off);
            float adv = char_advance(g_txt, off, nx);
            if (pen + adv > width && off > seg) {
                int cut = (last_sp > seg) ? last_sp + 1 : off;   // apres l'espace, sinon plein mot
                if (g_nwraps == cap) {
                    cap *= 2;
                    WrapLine *nw = (WrapLine *)realloc(g_wraps, sizeof(WrapLine) * (size_t)cap);
                    if (!nw) return;
                    g_wraps = nw;
                }
                g_wraps[g_nwraps].a = seg;
                g_wraps[g_nwraps].b = cut;
                g_wraps[g_nwraps].ln = (seg == ls) ? li + 1 : 0;
                g_nwraps++;
                seg = cut;
                last_sp = -1;
                // re-mesurer le debut du nouveau segment (de cut a off exclus)
                pen = 0.0f;
                for (int k = seg; k < off; ) {
                    int kn = ((unsigned char)g_txt[k] < 0x80) ? k + 1 : utf8_next(g_txt, k);
                    pen += char_advance(g_txt, k, kn);
                    k = kn;
                }
            }
            if (g_txt[off] == ' ') last_sp = off;
            pen += adv;
            off = nx;
        }
        // dernier segment de la ligne (eventuellement vide : ligne vide du fichier)
        if (g_nwraps == cap) {
            cap *= 2;
            WrapLine *nw = (WrapLine *)realloc(g_wraps, sizeof(WrapLine) * (size_t)cap);
            if (!nw) return;
            g_wraps = nw;
        }
        g_wraps[g_nwraps].a = seg;
        g_wraps[g_nwraps].b = le;
        g_wraps[g_nwraps].ln = (seg == ls) ? li + 1 : 0;
        g_nwraps++;
    }
}

// Le nom a-t-il une extension de fichier TEXTE connue ?
static int is_text_ext(const char *name) {
    if (!name) return 0;   // strrchr(NULL) est indefini (cf. files_extension)
    const char *dot = strrchr(name, '.');
    if (!dot) return 0;
    static const char *exts[] = {
        ".txt", ".md", ".log", ".json", ".xml", ".html", ".htm", ".css", ".js", ".ts",
        ".c", ".h", ".cpp", ".hpp", ".cs", ".java", ".py", ".rs", ".go", ".lua",
        ".ini", ".cfg", ".conf", ".bat", ".cmd", ".ps1", ".sh", ".yml", ".yaml",
        ".toml", ".csv", ".sql", ".gitignore", ".rc",
        ".eml",   // un .eml qui n'est pas un mail lisible reste du texte (cf. load_mail)
    };
    for (int i = 0; i < (int)(sizeof(exts) / sizeof(exts[0])); i++)
        if (_stricmp(dot, exts[i]) == 0) return 1;
    return 0;
}

static void text_install(char *utf8, int ulen);

// Charge un fichier texte : detection d'encodage pragmatique (BOM UTF-8 / UTF-16 LE,
// sinon UTF-8 tente, sinon ANSI), puis NORMALISATION (\r\n -> \n, tab -> 4 espaces) et
// index des lignes. Au plus TXT_MAX octets (apercu, pas editeur).
static void load_text(const wchar_t *wpath) {
    drop_text();
// Un apercu ne doit RIEN empecher. Ouvrir un fichier en lecture le verrouille par defaut
// contre le renommage et la suppression : c'est le comportement d'un antivirus, pas d'un
// lecteur. Or beaucoup de programmes enregistrent en ECRIVANT UN TEMPORAIRE PUIS EN REMPLACANT
// l'original -- ce remplacement exige l'acces DELETE sur la cible, et echoue tant qu'on tient
// la poignee. Mesure sur une reproduction (remplacement toutes les 300 ms, apercu ouvert sur le
// fichier) : 29 echecs sur 30, en ERROR_ACCESS_DENIED. Sans l'apercu : 0 sur 30.
//
// D'ou le partage COMPLET, lecture + ecriture + suppression, partout ou l'on ouvre le fichier
// d'un autre. On lit ce qui passe ; on ne s'approprie rien.
    HANDLE f = CreateFileW(wpath, GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD got = 0;
    char *raw = (char *)malloc(TXT_MAX + 2);
    if (!raw || !ReadFile(f, raw, TXT_MAX, &got, NULL)) { free(raw); CloseHandle(f); return; }
    CloseHandle(f);
    raw[got] = 0;

    // --- Detection d'encodage -> tout converge vers de l'UTF-8 dans `utf8` ---
    char *utf8 = NULL;
    int   ulen = 0;
    if (got >= 2 && (unsigned char)raw[0] == 0xFF && (unsigned char)raw[1] == 0xFE) {
        // UTF-16 LE (BOM) -> UTF-8.
        int wchars = (int)(got - 2) / 2;
        ulen = WideCharToMultiByte(CP_UTF8, 0, (wchar_t *)(raw + 2), wchars, NULL, 0, NULL, NULL);
        utf8 = (char *)malloc((size_t)ulen + 1);
        if (utf8) WideCharToMultiByte(CP_UTF8, 0, (wchar_t *)(raw + 2), wchars, utf8, ulen, NULL, NULL);
    } else {
        const char *src = raw;
        int slen = (int)got;
        if (got >= 3 && (unsigned char)raw[0] == 0xEF && (unsigned char)raw[1] == 0xBB &&
            (unsigned char)raw[2] == 0xBF) { src += 3; slen -= 3; }   // BOM UTF-8 saute
        // UTF-8 valide ? (MB_ERR_INVALID_CHARS le dit). Sinon : c'est de l'ANSI.
        if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, src, slen, NULL, 0) > 0 || slen == 0) {
            utf8 = (char *)malloc((size_t)slen + 1);
            if (utf8) { memcpy(utf8, src, (size_t)slen); ulen = slen; }
        } else {
            int wn = MultiByteToWideChar(CP_ACP, 0, src, slen, NULL, 0);
            wchar_t *wbuf = (wchar_t *)malloc(sizeof(wchar_t) * (size_t)(wn + 1));
            if (wbuf) {
                MultiByteToWideChar(CP_ACP, 0, src, slen, wbuf, wn);
                ulen = WideCharToMultiByte(CP_UTF8, 0, wbuf, wn, NULL, 0, NULL, NULL);
                utf8 = (char *)malloc((size_t)ulen + 1);
                if (utf8) WideCharToMultiByte(CP_UTF8, 0, wbuf, wn, utf8, ulen, NULL, NULL);
                free(wbuf);
            }
        }
    }
    free(raw);
    text_install(utf8, ulen);
    g_txt_code = g_txt_active;
    g_txt_mono = g_txt_code && !font_needs_shaping(g_txt);
}

// Installe un texte UTF-8 dans la visionneuse (en prend possession : `utf8` est libere).
static void text_install(char *utf8, int ulen) {
    drop_text();
    if (!utf8) return;

    // --- Normalisation : \r jetes, \t -> 4 espaces (notre rendu n'a ni l'un ni l'autre) ---
    g_txt = (char *)malloc((size_t)ulen * 4 + 1);
    if (!g_txt) { free(utf8); return; }
    int w = 0;
    for (int i = 0; i < ulen; i++) {
        char c = utf8[i];
        if (c == '\r') continue;
        if (c == '\t') { for (int k = 0; k < 4; k++) g_txt[w++] = ' '; continue; }
        g_txt[w++] = c;
    }
    g_txt[w] = 0;
    g_txt_len = w;
    free(utf8);

    // --- Index des lignes ---
    int cap = 256, n = 0;
    g_txt_lines = (int *)malloc(sizeof(int) * (size_t)cap);
    if (!g_txt_lines) { drop_text(); return; }
    g_txt_lines[n++] = 0;
    for (int i = 0; i < g_txt_len; i++) {
        if (g_txt[i] == '\n') {
            if (n == cap) {
                cap *= 2;
                int *nl = (int *)realloc(g_txt_lines, sizeof(int) * (size_t)cap);
                if (!nl) break;
                g_txt_lines = nl;
            }
            g_txt_lines[n++] = i + 1;
        }
    }
    g_txt_nlines = n;
    g_txt_active = 1;
}

// Un mail (.eml, .msg) : ses en-tetes, ses pieces jointes et son corps, mis en texte. 1 si OK.
static int load_mail(const wchar_t *wpath) {
    MailDoc d;
    if (!mailtext_load(wpath, &d)) return 0;
    const char *lab[MAIL_LAB_COUNT] = {
        tr(STR_MAIL_FROM), tr(STR_MAIL_TO), tr(STR_MAIL_CC), tr(STR_MAIL_DATE), tr(STR_MAIL_SUBJECT),
        tr(STR_MAIL_ATTACH),
    };
    size_t n = 0;
    char *t = mailtext_format(&d, lab, &n);
    mailtext_free(&d);
    if (!t || n > (size_t)INT_MAX / 4) { free(t); return 0; }
    text_install(t, (int)n);
    return g_txt_active;
}

// Installe des pixels BGRA comme image de preview (mutualise images WIC et pages PDF).
static void set_preview_pixels(const unsigned char *px, int w, int h) {
    g_img_scale = 1.0f;   // page PDF : rendue directement a la taille voulue, rien de reduit
    g_tex = renderer_texture_create(w, h, RTEX_BGRA_MIPS);
    if (g_tex) {
        renderer_texture_update(g_tex, 0, 0, w, h, px);
        renderer_texture_gen_mips(g_tex);
        g_img_w = w; g_img_h = h;
    }
}

#include "pdfview.h"

// Rend la page `page` du PDF courant comme image de preview. 1 si OK.
static int load_pdf_page(const wchar_t *wpath, int page) {
    int w = 0, h = 0, pages = 0;
    char why[160];
    unsigned char *px = pdfview_render(wpath, page, 1600, &w, &h, &pages, why, sizeof(why));
    g_pdf_pages = pages;
    if (!px) {
        // Sans cette trace, un apercu absent (l'icone a la place) ne disait rien de sa cause.
        LOG("pdf: apercu impossible, page %d : %s -- \"%ls\"", page + 1, why, wpath);
        return 0;
    }
    drop_image();
    set_preview_pixels(px, w, h);
    free(px);
    g_pdf_page = page;
    return g_tex != 0;
}

// Proprietes que la carte affiche deja en tete, dans la langue de l'application. Windows les
// repete sous plusieurs noms -- "Nom", "Nom de fichier", "Dossier", "NomDossier",
// "Emplacement du fichier", et "Chemin d'acces" DEUX fois -- ce qui noyait celles qui, elles,
// apprennent quelque chose : dimensions, duree, appareil photo, auteur.
//
// Le tri se fait sur le NOM CANONIQUE ("System.Size"), jamais sur le libelle affiche : ce
// dernier suit la langue de Windows et changerait d'une machine a l'autre, le nom canonique
// jamais.
static int prop_is_redundant(const wchar_t *canon) {
    static const wchar_t *const skip[] = {
        L"System.ItemNameDisplay", L"System.ItemName", L"System.FileName",
        L"System.ItemFolderNameDisplay", L"System.ItemFolderPathDisplay",
        L"System.ItemFolderPathDisplayNarrow",
        L"System.ItemPathDisplay", L"System.ItemPathDisplayNarrow", L"System.ItemUrl",
        L"System.ItemTypeText", L"System.ItemType", L"System.FileExtension",
        L"System.Size", L"System.DateCreated", L"System.DateModified", L"System.DateAccessed",
        L"System.ComputerName",
        // "Partagee : Non" et "Etat de partage : Non partage" disent la meme chose ; le
        // second est le plus precis des deux, il reste. Aucun dommage collateral possible :
        // System.IsShared n'apprend jamais rien que System.SharedWith ne dise deja.
        L"System.IsShared",
    };
    for (int i = 0; i < (int)(sizeof(skip) / sizeof(skip[0])); i++)
        if (_wcsicmp(canon, skip[i]) == 0) return 1;
    return 0;
}

// Lit TOUTES les proprietes shell du fichier (libelles localises + valeurs formatees), comme
// l'onglet "Details" de l'Explorateur, et les ecrit dans les tampons FOURNIS -- jamais dans
// les globales de la carte. C'est ce qui permet de l'appeler depuis un autre thread : le
// resultat n'est publie qu'apres coup, et seulement s'il est encore d'actualite.
// Renvoie le nombre de lignes ecrites.
static int props_collect(const wchar_t *wpath, char (*lab)[64], char (*val)[160]) {
    int out_n = 0;
    IPropertyStore *ps = NULL;
    if (FAILED(SHGetPropertyStoreFromParsingName(wpath, NULL, GPS_DEFAULT,
                                                 &IID_IPropertyStore, (void **)&ps)) || !ps)
        return 0;
    DWORD n = 0;
    IPropertyStore_GetCount(ps, &n);
    for (DWORD i = 0; i < n && out_n < META_MAX; i++) {
        PROPERTYKEY key;
        if (FAILED(IPropertyStore_GetAt(ps, i, &key))) continue;

        PWSTR wcanon = NULL;
        if (SUCCEEDED(PSGetNameFromPropertyKey(&key, &wcanon)) && wcanon) {
            int skip = prop_is_redundant(wcanon);
            CoTaskMemFree(wcanon);
            if (skip) continue;
        }

        // Libelle : seules les proprietes qui ont un NOM D'AFFICHAGE sont montrees (les
        // proprietes systeme sans libelle n'apparaissent pas non plus dans l'Explorateur).
        IPropertyDescription *pd = NULL;
        PWSTR wlabel = NULL;
        if (FAILED(PSGetPropertyDescription(&key, &IID_IPropertyDescription, (void **)&pd)) || !pd)
            continue;
        if (FAILED(IPropertyDescription_GetDisplayName(pd, &wlabel)) || !wlabel || !wlabel[0]) {
            if (wlabel) CoTaskMemFree(wlabel);
            IPropertyDescription_Release(pd);
            continue;
        }

        PROPVARIANT v;
        PropVariantInit(&v);
        PWSTR wdisp = NULL;
        if (SUCCEEDED(IPropertyStore_GetValue(ps, &key, &v)) &&
            SUCCEEDED(PSFormatForDisplayAlloc(&key, &v, PDFF_DEFAULT, &wdisp)) &&
            wdisp && wdisp[0]) {
            WideCharToMultiByte(CP_UTF8, 0, wlabel, -1, lab[out_n], 64, NULL, NULL);
            WideCharToMultiByte(CP_UTF8, 0, wdisp,  -1, val[out_n], 160, NULL, NULL);
            out_n++;
        }
        if (wdisp) CoTaskMemFree(wdisp);
        PropVariantClear(&v);
        CoTaskMemFree(wlabel);
        IPropertyDescription_Release(pd);
    }
    IPropertyStore_Release(ps);
    return out_n;
}

// ============ Proprietes shell : la lecture quitte le thread d'interface ==================
// SHGetPropertyStoreFromParsingName charge les GESTIONNAIRES DE PROPRIETES tiers -- ceux des
// codecs video, des PDF, des formats RAW -- dans notre processus, puis les interroge. Sur un
// gros conteneur la lecture prend des centaines de millisecondes, sur un fichier distant le
// temps du reseau. On le faisait depuis l'emission de la frame, donc au prix d'images sautees.
//
// Comme pour les icones, la reponse est l'asynchronie plutot qu'un delai : personne n'a besoin
// de ces lignes pour dessiner le reste de la carte. Tant qu'elles n'arrivent pas, elle montre
// ce qu'elle sait deja -- nom, type, taille, dates -- et elles s'y ajoutent a l'arrivee.
//
// UNE demande a la fois, et une nouvelle REMPLACE celle qui attend : la carte ne montre qu'un
// fichier, et parcourir une liste au clavier ne doit pas mettre en file les proprietes de tout
// ce qu'on a traverse, seulement celles du fichier ou l'on s'arrete. Une generation tranche a
// l'arrivee : un resultat qui n'est plus celui du fichier affiche est jete.
static CRITICAL_SECTION   g_prop_lock;
static CONDITION_VARIABLE g_prop_cv;
static int      g_prop_started   = 0;
static HWND     g_prop_hwnd      = NULL;
static unsigned g_prop_msg       = 0;
static wchar_t  g_prop_want[1024];        // demande en attente ("" = rien a prendre)
static int      g_prop_gen       = 0;     // increment a chaque demande
static int      g_prop_ready_gen = -1;    // generation du resultat pose (-1 = aucun)
static char     g_prop_res_label[META_MAX][64];
static char     g_prop_res_value[META_MAX][160];
static int      g_prop_res_n     = 0;

static DWORD WINAPI prop_thread(LPVOID unused) {
    (void)unused;
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    for (;;) {
        wchar_t path[1024];
        int gen;
        EnterCriticalSection(&g_prop_lock);
        while (!g_prop_want[0]) SleepConditionVariableCS(&g_prop_cv, &g_prop_lock, INFINITE);
        _snwprintf_s(path, 1024, _TRUNCATE, L"%ls", g_prop_want);
        gen = g_prop_gen;
        g_prop_want[0] = 0;
        LeaveCriticalSection(&g_prop_lock);

        char lab[META_MAX][64];
        char val[META_MAX][160];
        int  n = props_collect(path, lab, val);

        EnterCriticalSection(&g_prop_lock);
        if (g_prop_gen == gen) {          // toujours le fichier affiche : on publie
            memcpy(g_prop_res_label, lab, sizeof(lab));
            memcpy(g_prop_res_value, val, sizeof(val));
            g_prop_res_n     = n;
            g_prop_ready_gen = gen;
        }
        LeaveCriticalSection(&g_prop_lock);
        if (g_prop_hwnd) PostMessageW(g_prop_hwnd, g_prop_msg, 0, 0);   // reveille le rendu
    }
}

void inspector_props_start(void *hwnd, unsigned int msg) {
    if (g_prop_started) return;
    g_prop_hwnd = (HWND)hwnd;
    g_prop_msg  = msg;
    InitializeCriticalSection(&g_prop_lock);
    InitializeConditionVariable(&g_prop_cv);
    HANDLE t = CreateThread(NULL, 0, prop_thread, NULL, 0, NULL);
    if (t) { CloseHandle(t); g_prop_started = 1; }
    else   { DeleteCriticalSection(&g_prop_lock); LOG("inspector: thread des proprietes non demarre"); }
}

// (thread UI) Demande les proprietes de `wpath`. Marque la carte comme "demandee" pour ne pas
// redemander a chaque frame ; les lignes apparaitront quand elles arriveront.
static void request_props(const wchar_t *wpath) {
    g_props_loaded = 1;
    g_meta_n = 0;
    if (!g_prop_started) return;   // sans thread, pas de proprietes -- mais jamais de blocage
    EnterCriticalSection(&g_prop_lock);
    g_prop_gen++;
    g_prop_ready_gen = -1;         // ce qui etait pose ne concerne plus le fichier courant
    _snwprintf_s(g_prop_want, 1024, _TRUNCATE, L"%ls", wpath);
    LeaveCriticalSection(&g_prop_lock);
    WakeConditionVariable(&g_prop_cv);
}

// Windows insere des marques de direction INVISIBLES dans les dates qu'il formate -- U+200E
// devant chaque groupe de chiffres, U+200F avant l'heure -- pour qu'elles restent lisibles
// quel que soit le sens d'ecriture du texte autour. Nos propres dates, passees par
// GetDateFormatEx, n'en portent aucune. Deux dates identiques A L'OEIL differaient donc de
// quatorze octets, et se comparer directement ne retirait rien.
static int is_bidi_mark(const unsigned char *p, int *len) {
    if (p[0] == 0xE2 && p[1] == 0x80) {                  // U+200E/U+200F, U+202A..U+202E
        unsigned char c = p[2];
        if (c == 0x8E || c == 0x8F || (c >= 0xAA && c <= 0xAE)) { *len = 3; return 1; }
    }
    if (p[0] == 0xD8 && p[1] == 0x9C) { *len = 2; return 1; }   // U+061C
    return 0;
}

// Egalite de ce qui est REELLEMENT lu a l'ecran : les marques ci-dessus n'y dessinent rien.
static int same_display_value(const char *a, const char *b) {
    for (;;) {
        int n;
        while (*a && is_bidi_mark((const unsigned char *)a, &n)) a += n;
        while (*b && is_bidi_mark((const unsigned char *)b, &n)) b += n;
        if (*a != *b) return 0;
        if (!*a)      return 1;
        a++; b++;
    }
}

// (thread UI) Ramasse un resultat pret et le pose dans la carte, sans les lignes qui
// repeteraient une des cinq de tete.
//
// Le tri se fait ici sur la VALEUR, la ou la liste de noms canoniques ne pouvait pas trancher.
// Windows expose plusieurs dates -- contenu cree, dernier enregistrement, date d'importation,
// "Date" -- qui, sur un fichier sans metadonnees propres, valent toutes celle du systeme de
// fichiers et qu'on vient d'afficher deux lignes plus haut. Les ecarter par leur nom les
// perdrait aussi sur un document ou une photo, ou elles different vraiment et disent quelque
// chose. Les ecarter par leur valeur ne les retire que quand elles n'apprennent rien.
//
// La comparaison ne porte QUE sur nos cinq lignes, jamais entre lignes du shell : deux
// proprietes sans rapport qui partagent une valeur -- une largeur et une hauteur toutes deux a
// 512 -- se mangeraient l'une l'autre.
static void props_pump(void) {
    if (!g_prop_started) return;
    int got = 0;
    EnterCriticalSection(&g_prop_lock);
    if (g_prop_ready_gen >= 0 && g_prop_ready_gen == g_prop_gen) {
        char szbuf[32];
        files_format_size(g_size, szbuf, sizeof(szbuf));
        const char *head[] = { g_path, g_type, szbuf, g_created, g_modified };
        int w = 0;
        for (int i = 0; i < g_prop_res_n; i++) {
            int dup = 0;
            for (int k = 0; k < (int)(sizeof(head) / sizeof(head[0])) && !dup; k++)
                if (head[k][0] && same_display_value(g_prop_res_value[i], head[k])) dup = 1;
            if (dup) continue;
            memcpy(g_meta_label[w], g_prop_res_label[i], sizeof(g_meta_label[0]));
            memcpy(g_meta_value[w], g_prop_res_value[i], sizeof(g_meta_value[0]));
            w++;
        }
        g_meta_n = w;
        g_prop_ready_gen = -1;
        got = 1;
    }
    LeaveCriticalSection(&g_prop_lock);
    if (got) g_dirty = 1;
}

// ============================== API ==============================

void inspector_set_selection(int nsel, int ndirs, int nfiles,
                             unsigned long long total, int total_known,
                             const InspSelType *types, int ntypes) {
    if (nsel > 1 && g_vid) video_pause(g_vid);   // le recapitulatif remplace la video
    if (ntypes < 0) ntypes = 0;
    if (ntypes > INSP_SEL_TYPES_MAX) ntypes = INSP_SEL_TYPES_MAX;
    // Rien de neuf : ne pas salir la frame. Le recapitulatif est recalcule par main.c des que
    // la selection change, mais il repasse aussi ici quand une taille de dossier arrive.
    int same = (nsel == g_sel_n && ntypes == g_sel_ntypes && total == g_sel_total &&
                total_known == g_sel_total_known);
    if (same)
        for (int i = 0; i < ntypes; i++)
            if (types[i].count != g_sel[i].count || types[i].size != g_sel[i].size ||
                strcmp(types[i].label, g_sel[i].label) != 0) { same = 0; break; }
    if (same) return;
    g_sel_n = nsel; g_sel_dirs = ndirs; g_sel_files = nfiles;
    g_sel_total = total; g_sel_total_known = total_known;
    g_sel_ntypes = ntypes;
    for (int i = 0; i < ntypes; i++) g_sel[i] = types[i];
    g_dirty = 1;
}

void inspector_clear_selection(void) {
    if (g_sel_n == 0 && g_sel_ntypes == 0) return;
    g_sel_n = g_sel_dirs = g_sel_files = 0;
    g_sel_ntypes = 0; g_sel_total = 0; g_sel_total_known = 1;
    g_dirty = 1;
}

int  inspector_sel_multi(void)     { return g_sel_n > 1; }
int  inspector_sel_sort(void)      { return g_sel_sort; }
void inspector_set_sel_sort(int m) { g_sel_sort = (m == 1) ? 1 : 0; }


int  inspector_is_open(void) { return g_open; }
// Une video qui disparait de l'ecran s'arrete : on n'entend pas un apercu qu'on ne voit plus.
void inspector_close(void)   { g_open = 0; if (g_vid) video_pause(g_vid); }
void inspector_toggle(void)  { g_open = !g_open; if (!g_open && g_vid) video_pause(g_vid); }

// Le watcher a vu `dir` changer : si le fichier AFFICHE est dedans, oublie le memo ->
// inspector_set_file (appele chaque frame avec la selection courante) rechargera tout
// (image, texte, PDF, proprietes). Un .txt edite ou une image ecrasee se met ainsi a
// jour dans la preview.
// Un fichier EN COURS D'ECRITURE notifie a chaque bloc. Recharger a chaque notification, c'est
// rouvrir et redecoder le fichier des dizaines de fois pendant que son auteur l'ecrit -- du
// travail jete, et surtout une COURSE : beaucoup de programmes enregistrent en ecrivant un
// temporaire puis en remplacant l'original, et ce remplacement echoue s'il tombe pendant qu'on
// lit. Mesure sur une reproduction (remplacement toutes les 300 ms, apercu ouvert) : 30 echecs
// sur 30 cote ecrivain. C'est le comportement d'un antivirus, pas d'un apercu.
//
// On attend donc que ca se CALME : le rechargement part QUIET_MS apres la derniere notification.
// Un fichier ecrit en continu (journal, sauvegarde automatique) n'est plus relu a chaque
// soubresaut. Le plafond MAX_MS evite l'autre extreme -- un fichier qui ne se tait jamais
// finirait par ne plus jamais s'afficher.
#define RELOAD_QUIET_MS  400.0
#define RELOAD_MAX_MS   2000.0
static double g_reload_quiet    = 0.0;   // instant a partir duquel on peut relire (0 = rien en attente)
static double g_reload_deadline = 0.0;

static int g_reload_force = 0;   // recharger a la prochaine frame, sans attendre (perte du GPU)

static void reload_arm(void) {
    double now = now_ms();
    g_reload_quiet = now + RELOAD_QUIET_MS;
    if (g_reload_deadline == 0.0) g_reload_deadline = now + RELOAD_MAX_MS;
}

void inspector_file_changed(const char *dir) {
    if (!g_path[0] || !dir || !dir[0]) return;
    const char *bs = strrchr(g_path, '\\');
    if (!bs) return;
    size_t pl = (size_t)(bs - g_path);
    size_t dl = strlen(dir);
    while (dl > 1 && (dir[dl - 1] == '\\' || dir[dl - 1] == '/')) dl--;   // normalise
    if (dl != pl || _strnicmp(g_path, dir, dl) != 0) return;   // pas notre dossier
    reload_arm();
}

// Le fichier AFFICHE a change (ou l'archive qui le contient). Un voisin qui bouge -- un
// telechargement en cours dans le meme dossier -- ne doit pas relire l'apercu : pour une video,
// ce serait la ramener au debut toutes les deux secondes.
void inspector_content_ready(const char *path) {
    if (g_path[0] && path && _stricmp(g_path, path) == 0) g_reload_force = 1;   // tout de suite : rien a attendre
}

void inspector_file_touched(const char *path) {
    if (!g_path[0] || !path || !path[0]) return;
    size_t n = strlen(path);
    if (_stricmp(g_path, path) != 0 &&
        !(_strnicmp(g_path, path, n) == 0 && g_path[n] == '\\')) return;
    reload_arm();
}

// 1 tant qu'un rechargement attend son heure. Indispensable : sans frame, pas de pump, et le
// rechargement differe n'aurait personne pour le declencher -- l'application se rendort et
// l'apercu reste perime jusqu'au prochain evenement quelconque. On garde donc la boucle
// eveillee pendant l'attente, qui dure au plus RELOAD_MAX_MS.
int inspector_reload_pending(void) { return g_reload_quiet != 0.0; }

// Animation visible ? Fermee, ou remplacee par le recapitulatif d'une selection multiple, elle
// ne doit couter ni decodage ni transfert vers le GPU.
static int anim_visible(void) { return g_anim && g_tex && g_open && g_sel_n <= 1; }

// Pose l'image suivante si son heure est venue (ou l'image demandee pas a pas). 1 = posee.
static int anim_pump(void) {
    if (!anim_visible()) return 0;
    int step = g_anim_want >= 0;
    double now = now_ms();
    if (!step && (g_anim_paused || g_anim_over || now < g_anim_due)) return 0;
    int idx = 0, d = 100;
    const unsigned char *px = animimg_take(g_anim, &idx, &d);
    if (!px) { g_anim_waiting = 1; return 0; }   // le fil postera son message une fois pret
    g_anim_waiting = 0;
    anim_upload(px);
    animimg_release(g_anim);
    g_anim_idx = idx;
    if (step) { g_anim_want = -1; return 1; }
    // L'heure de la suivante part de l'heure PREVUE de celle-ci, pas de maintenant : sinon chaque
    // retard de la boucle s'ajouterait au suivant et l'animation deriverait. Un vrai retard
    // (fenetre occupee) repart de maintenant, plutot que de rattraper en accelere.
    g_anim_due += d;
    if (g_anim_due < now) g_anim_due = now + d;
    if (idx == g_anim_n - 1) {
        g_anim_turns++;
        if (g_anim_loops > 0 && g_anim_turns >= g_anim_loops) g_anim_over = 1;
    }
    return 1;
}

double inspector_due_in_ms(void) {
    if (g_vid && g_open && g_sel_n <= 1 && (video_playing(g_vid) || g_vid_seek_drag)) {
        if (g_vid_audio) { double d = g_aud_next - now_ms(); return d < 0.0 ? 0.0 : d; }
        return video_frame_due(g_vid) ? 0.0 : VIDEO_POLL_MS;
    }
    if (!anim_visible() || g_anim_waiting || g_anim_want >= 0 || g_anim_paused || g_anim_over)
        return -1.0;
    double d = g_anim_due - now_ms();
    return d < 0.0 ? 0.0 : d;
}

// --- Video et son --------------------------------------------------------------------------
// L'extension ne fait que DESIGNER le fichier au moteur ; c'est lui qui dit ensuite s'il y a
// une image (video) ou seulement du son -- un .mp4 peut ne contenir que de la musique.
static int is_media_name(const char *name) {
    static const char *const ext[] = {
        ".mp4", ".m4v", ".mov", ".mkv", ".webm", ".avi", ".wmv", ".asf", ".mpg", ".mpeg", ".mts",
        ".m2ts", ".ts", ".3gp", ".3g2",                                              // video
        ".mp3", ".m4a", ".aac", ".wav", ".flac", ".wma", ".ogg", ".opus", ".aiff", ".aif", ".mka" };   // son
    const char *dot = strrchr(name, '.');
    if (!dot) return 0;
    for (int i = 0; i < (int)(sizeof(ext) / sizeof(ext[0])); i++)
        if (_stricmp(dot, ext[i]) == 0) return 1;
    return 0;
}

// Volume 0..100 -> gain. Au CARRE : l'oreille juge le volume sur une echelle logarithmique ;
// en lineaire, toute la moitie haute du curseur sonnerait pareil et tout se jouerait au bas.
static double media_gain(int vol) { double g = vol / 100.0; return g * g; }

static void media_apply(void) {
    if (!g_vid) return;
    video_set_volume(g_vid, media_gain(g_video_volume));
    video_set_muted(g_vid, g_video_muted);
}

// Regler le volume RETABLIT le son s'il etait coupe : qui monte le volume veut entendre.
static void media_set_volume(int v) {
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    g_video_volume = v;
    if (v > 0) g_video_muted = 0;
    media_apply();
    settings_mark_dirty();
    g_dirty = 1;
}

static void media_toggle_mute(void) {
    g_video_muted = !g_video_muted;
    // Retablir un son reste au volume ZERO serait un bouton sans effet : on rend un niveau audible.
    if (!g_video_muted && g_video_volume == 0) g_video_volume = 50;
    media_apply();
    settings_mark_dirty();
    g_dirty = 1;
}

// Lance le chargement ; l'image arrive plus tard (video_pump). Jusque-la, l'apercu montre
// l'icone du fichier -- c'est aussi ce qui reste si la video ne peut pas etre lue.
static void load_video(const wchar_t *wpath) {
    g_vid_started = 0;
    g_vid_meta = 0;
    g_vid_audio = 0;
    wcsncpy_s(g_vid_path, 1024, wpath, _TRUNCATE);
    g_vid = video_open(wpath, g_prop_hwnd, g_prop_msg);
    if (!g_vid) { g_vid_error = 1; return; }
    media_apply();
}

// Taille de transfert : celle a laquelle la video est MONTREE (mesuree a la frame precedente),
// jamais plus que le fichier. Arrondie a 32 px : redimensionner le panneau ne doit pas
// recreer les textures a chaque pixel.
static void video_target(int *tw, int *th) {
    int w = g_img_w, h = g_img_h;
    float sw = g_shown_w > 1.0f ? g_shown_w : 1280.0f;
    int want = ((int)(sw + 31.0f) / 32) * 32;
    if (want < w) w = want;
    if (w < 16) w = 16;
    h = (int)((double)w * g_img_h / g_img_w + 0.5);
    if (h < 16) h = 16;
    *tw = w; *th = h;
}

// Pochette arrivee : elle devient l'image de l'apercu (zoom, fond, grand bouton compris).
static void cover_pump(void) {
    if (!g_cover) return;
    const unsigned char *px = NULL;
    int w = 0, h = 0;
    int r = cover_take(g_cover, &px, &w, &h);
    if (r == 0) return;
    if (r > 0 && !g_tex) {
        g_tex = renderer_texture_create(w, h, RTEX_BGRA_MIPS);
        if (g_tex) {
            renderer_texture_update(g_tex, 0, 0, w, h, px);
            renderer_texture_gen_mips(g_tex);
            g_img_w = w; g_img_h = h;
            g_img_scale = 1.0f;
            g_ext_capture = 1;
            g_img_luma = image_luma(px, w, h);
        }
    }
    cover_close(g_cover);
    g_cover = NULL;
}

// Par frame, AVANT le dessin : etat du moteur, puis image nouvelle s'il y en a une.
static void video_pump(void) {
    if (!g_vid) return;
    int st = video_state(g_vid);
    if (st == VID_ERROR) {
        video_close(g_vid); g_vid = NULL;
        if (g_cover) { cover_close(g_cover); g_cover = NULL; }
        g_vid_error = 1;
        if (g_tex) { renderer_texture_destroy(g_tex); renderer_set_preview(0); g_tex = 0; }
        g_img_w = g_img_h = 0;
        return;
    }
    if (st != VID_READY) return;
    if (!g_vid_meta) {   // nature et dimensions tout juste connues
        g_vid_meta = 1;
        if (video_is_audio(g_vid)) {
            g_vid_audio = 1;
            g_cover = cover_request(g_vid_path, COVER_PX, g_prop_hwnd, g_prop_msg);
        } else {
            int w = 0, h = 0;
            video_size(g_vid, &w, &h);
            g_img_w = w; g_img_h = h;
            g_img_scale = 1.0f;
            g_ext_capture = 1;
        }
        if (g_video_autoplay) { video_play(g_vid); g_vid_started = 1; }
    }
    if (g_vid_audio) {
        g_aud_next = now_ms() + AUDIO_TICK_MS;
        cover_pump();
        return;
    }
    if (g_img_w <= 0 || g_img_h <= 0) return;
    int tw, th;
    video_target(&tw, &th);
    int resized = g_tex && (tw != g_vid_tw || th != g_vid_th);
    if (!resized && !video_frame_due(g_vid)) return;
    const unsigned char *px = video_grab(g_vid, tw, th);
    if (!px) return;
    if (!g_tex || resized) {
        int first = !g_tex;
        if (g_tex) { renderer_texture_destroy(g_tex); g_tex = 0; }
        g_tex = renderer_texture_create(tw, th, RTEX_BGRA_MIPS);
        if (!g_tex) return;
        g_vid_tw = tw; g_vid_th = th;
        if (first) g_img_luma = image_luma(px, tw, th);
    }
    renderer_texture_update(g_tex, 0, 0, tw, th, px);
    renderer_texture_gen_mips(g_tex);
}

static void fmt_time(double s, int hours, char *o, size_t n) {
    long t = (long)(s < 0.0 ? 0.0 : s);
    if (hours) snprintf(o, n, "%ld:%02ld:%02ld", t / 3600, (t / 60) % 60, t % 60);
    else       snprintf(o, n, "%ld:%02ld", t / 60, t % 60);
}

// --- Barre de temps et curseur de volume : glissement relaye par main.c (capture) ---
static double seek_t_at(int mx) {
    double d = video_duration(g_vid);
    if (d <= 0.0 || g_vid_bar_w <= 0.0f) return 0.0;
    double f = ((double)mx - g_vid_bar_x) / g_vid_bar_w;
    if (f < 0.0) f = 0.0;
    if (f > 1.0) f = 1.0;
    return f * d;
}
static int vol_at(int mx) {
    if (g_vol_w <= 0.0f) return g_video_volume;
    double f = ((double)mx - g_vol_x) / g_vol_w;
    if (f < 0.0) f = 0.0;
    if (f > 1.0) f = 1.0;
    return (int)(f * 100.0 + 0.5);
}
// 1 = barre de temps, 2 = curseur de volume, 0 = ni l'un ni l'autre.
int inspector_seek_at(int mx, int my) {
    if (!g_vid || !g_open || my < g_vid_bar_y || my >= g_vid_bar_y + g_vid_bar_h) return 0;
    if (g_vid_bar_w > 0.0f && video_duration(g_vid) > 0.0 &&
        mx >= g_vid_bar_x - 4.0f && mx < g_vid_bar_x + g_vid_bar_w + 4.0f) return 1;
    if (g_vol_w > 0.0f && mx >= g_vol_x - 4.0f && mx < g_vol_x + g_vol_w + 4.0f) return 2;
    return 0;
}
// La lecture se suspend pendant qu'on cherche : sinon la position avancerait sous la souris.
void inspector_seek_down(int mx, int my) {
    if (!g_vid) return;
    if (inspector_seek_at(mx, my) == 2) { g_vid_vol_drag = 1; media_set_volume(vol_at(mx)); return; }
    g_vid_resume = video_playing(g_vid);
    video_pause(g_vid);
    g_vid_seek_drag = 1;
    g_vid_drag_t = seek_t_at(mx);
    video_seek(g_vid, g_vid_drag_t, 1);
}
void inspector_seek_move(int mx, int my) {
    (void)my;
    if (!g_vid) return;
    if (g_vid_vol_drag) { media_set_volume(vol_at(mx)); return; }
    if (!g_vid_seek_drag) return;
    double t = seek_t_at(mx);
    if (t != g_vid_drag_t) { g_vid_drag_t = t; video_seek(g_vid, t, 1); }   // approche : suit la souris
}
void inspector_seek_up(void) {
    if (g_vid_vol_drag) { g_vid_vol_drag = 0; return; }
    if (!g_vid || !g_vid_seek_drag) { g_vid_seek_drag = 0; return; }
    g_vid_seek_drag = 0;
    video_seek(g_vid, g_vid_drag_t, 0);   // position exacte au lacher
    if (g_vid_resume) { video_play(g_vid); g_vid_started = 1; }
}

// --- Raccourcis clavier (commandes media.*, touche Lecture/Pause du clavier) ---
int inspector_media_active(void) { return g_vid && g_open && g_sel_n <= 1 && video_ready(g_vid); }

void inspector_media_command(int what) {
    if (!inspector_media_active()) return;
    int playing = video_playing(g_vid);
    double dur = video_duration(g_vid), t = video_time(g_vid);
    switch (what) {
        case INSP_MEDIA_PLAYPAUSE:
        case INSP_MEDIA_PLAY:
        case INSP_MEDIA_PAUSE:
            if (playing && what != INSP_MEDIA_PLAY) video_pause(g_vid);
            else if (!playing && what != INSP_MEDIA_PAUSE) { video_play(g_vid); g_vid_started = 1; }
            break;
        case INSP_MEDIA_BACK:
        case INSP_MEDIA_FORWARD:
            t += what == INSP_MEDIA_BACK ? -5.0 : 5.0;
            if (t < 0.0) t = 0.0;
            if (dur > 0.0 && t > dur) t = dur;
            video_seek(g_vid, t, 0);
            break;
        case INSP_MEDIA_VOLUP:   media_set_volume(g_video_volume + 10); break;
        case INSP_MEDIA_VOLDOWN: media_set_volume(g_video_volume - 10); break;
        case INSP_MEDIA_MUTE:    media_toggle_mute(); break;
        default: break;
    }
    g_dirty = 1;
}

// A appeler une fois par frame. Rend 1 si l'apercu doit etre redessine.
// Relit le fichier affiche, EN PLACE. Vider la memoire du chemin en comptant sur le prochain
// inspector_set_file ne marchait pas : main.c ne le rappelle qu'au CHANGEMENT de selection, et
// l'apercu restait vide jusqu'au clic suivant.
static void reload_in_place(void) {
    char p[1024], n[768], t[48];
    if (!g_path[0]) return;
    snprintf(p, sizeof(p), "%s", g_path);
    snprintf(n, sizeof(n), "%s", g_name);
    snprintf(t, sizeof(t), "%s", g_type);
    int d = g_is_dir;
    unsigned long long sz = g_size;
    g_path[0] = 0;   // sinon set_file reconnaitrait le meme fichier et ne ferait rien
    inspector_set_file(p, n, t, d, sz);
}

int inspector_pump(void) {
    tile_pump();   // une tuile prete monte en texture (independant du rechargement)
    if (g_reload_force) { g_reload_force = 0; reload_in_place(); return 1; }
    if (g_reload_quiet == 0.0) return 0;
    double now = now_ms();
    if (now < g_reload_quiet && now < g_reload_deadline) return 0;
    g_reload_quiet = g_reload_deadline = 0.0;
    reload_in_place();
    return 1;
}

// Apres une PERTE du device GPU : notre handle de texture est mort (et son slot sera
// REUTILISE par les nouveaux atlas -- le garder afficherait l'atlas de glyphes en guise
// d'image). On oublie tout, et la frame suivante -- sur le nouveau device -- relit le fichier.
void inspector_gpu_reset(void) {
    if (g_anim) { animimg_close(g_anim); g_anim = NULL; }
    if (g_vid)  { video_close(g_vid); g_vid = NULL; }
    if (g_cover) { cover_close(g_cover); g_cover = NULL; }
    g_tex = 0;
    renderer_set_preview(0);
    g_reload_force = 1;
}

void inspector_set_file(const char *abs_path, const char *name,
                        const char *type_label, int is_dir, unsigned long long size) {
    if (strcmp(abs_path, g_path) == 0) return;   // meme fichier : rien a recharger
    snprintf(g_path, sizeof(g_path), "%s", abs_path);
    snprintf(g_name, sizeof(g_name), "%s", name);
    snprintf(g_type, sizeof(g_type), "%s", type_label);
    g_is_dir = is_dir;
    g_size   = size;
    g_props_loaded = 0;   // les proprietes shell se rechargeront a la demande
    g_meta_n = 0;
    g_ext_capture = 1;    // nouvelle image : la taille figee du mode "etendre" se recalcule
    g_view_rot = 0;       // la rotation de vue ne suit pas d'une image a l'autre
    if (g_zoom_mode == 3) g_zoom_mode = g_zoom_prev;   // le zoom libre non plus
    g_anim_paused = 0;    // ni la pause d'une animation
    g_anim_start = 0;

    wchar_t wpath[1024];
    {
        // Entree d'archive .zip : la preview travaille sur la COPIE extraite dans %TEMP%
        // (WIC/PDF/texte lisent un fichier reel). Extraction UNE fois par changement de
        // selection (garde strcmp ci-dessus).
        char mat[1024];
        const char *real = abs_path;
        if (!is_dir && zip_materialize(abs_path, mat, sizeof(mat))) real = mat;
        // Fichier d'un TELEPHONE : sa copie arrive en fond (la faire ici figerait l'interface le
        // temps du transfert). En attendant, la carte d'infos seule ; inspector_content_ready
        // recharge a l'arrivee.
        else if (!is_dir && mtp_is_path(abs_path)) {
            if (mtp_preview_get(abs_path, mat, sizeof(mat))) real = mat;
            else { mtp_preview_request(abs_path); real = ""; }
        }
        MultiByteToWideChar(CP_UTF8, 0, real, -1, wpath, 1024);
    }

    // Dates reelles (creation + modification) pour la carte d'infos basique.
    g_created[0] = g_modified[0] = 0;
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (GetFileAttributesExW(wpath, GetFileExInfoStandard, &fad)) {
        ULARGE_INTEGER c, m;
        c.LowPart = fad.ftCreationTime.dwLowDateTime;  c.HighPart = fad.ftCreationTime.dwHighDateTime;
        m.LowPart = fad.ftLastWriteTime.dwLowDateTime; m.HighPart = fad.ftLastWriteTime.dwHighDateTime;
        files_format_time(c.QuadPart, g_created,  sizeof(g_created));
        files_format_time(m.QuadPart, g_modified, sizeof(g_modified));
    }

    // Routage de la preview : PDF -> moteur Windows.Data.Pdf ; sinon image si WIC sait la
    // decoder ; sinon TEXTE si l'extension est connue ; sinon grande icone (fallback).
    drop_image();
    drop_text();
    g_pdf_pages = 0; g_pdf_page = 0;
    if (!is_dir) {
        const char *dot = strrchr(name, '.');
        if (dot && _stricmp(dot, ".pdf") == 0) {
            load_pdf_page(wpath, 0);
        } else if (is_media_name(name)) {
            load_video(wpath);
        } else {
            // Un fichier ou la recherche a trouve du texte EST du texte, quelle que soit son
            // extension : on le charge comme tel quand une ligne y est attendue. Un mail aussi --
            // la ligne trouvee est celle du fichier brut, pas celle de sa mise en page.
            int wanted = g_goto_line > 0 && strcmp(abs_path, g_goto_path) == 0;
            if (!wanted && mailtext_is_name(name) && load_mail(wpath)) { /* montre */ }
            else load_image(wpath);
            if (!g_tex && !g_txt_active && (is_text_ext(name) || wanted)) load_text(wpath);
            if (wanted && g_txt_active) { g_txt_goto = g_goto_line; g_goto_line = 0; g_goto_path[0] = 0; }
        }
    }
    if (g_props_loaded == 0 && g_info == 2) request_props(wpath);   // carte complete deja ouverte
}

void inspector_split(float *cx, float *cy, float *cw, float *ch, float top_reserved) {
    g_ccx = *cx; g_ccy = *cy; g_ccw = *cw; g_cch = *ch;
    float divw = 6.0f * g_dpi_scale;

    g_side_right = (g_mode == 1) ? 1 : (g_mode == 2) ? 0 : (*cw >= *ch);   // auto : selon l'espace

    if (g_side_right) {
        float iw = *cw * g_ratio;
        float min_w = 260.0f * g_dpi_scale, max_w = *cw - 320.0f * g_dpi_scale;
        if (iw < min_w) iw = min_w;
        if (iw > max_w) iw = max_w;
        // Le panneau demarre SOUS la bande des boutons de fenetre (cf. inspector.h).
        g_ix = *cx + *cw - iw; g_iy = *cy + top_reserved; g_iw = iw; g_ih = *ch - top_reserved;
        g_dx = g_ix - divw;    g_dy = g_iy;               g_dw = divw; g_dh = g_ih;
        *cw -= iw + divw;
    } else {
        float ih = *ch * g_ratio;
        float min_h = 220.0f * g_dpi_scale, max_h = *ch - 240.0f * g_dpi_scale;
        if (ih < min_h) ih = min_h;
        if (ih > max_h) ih = max_h;
        g_ix = *cx; g_iy = *cy + *ch - ih; g_iw = *cw; g_ih = ih;
        g_dx = *cx; g_dy = g_iy - divw;    g_dw = *cw; g_dh = divw;
        *ch -= ih + divw;
    }
    g_ox = g_ix; g_oy = g_iy; g_ow = g_iw; g_oh = g_ih;
    if (g_web_ui) {   // version web : une CARTE dans sa tranche, alignee sur celles des panneaux
        float m = 10.0f * g_dpi_scale, t = 14.0f * g_dpi_scale;   // (t = ecart sous la tete, comme les cartes)
        if (g_side_right) { g_iy += t; g_iw -= m; g_ih -= t + m; }
        else              { g_ix += m; g_iw -= 2.0f * m; g_ih -= m; }
    }
}

int inspector_divider_at(int mx, int my) {
    if (!g_open) return 0;
    float grab = 2.0f;   // marge de prise (le separateur est fin)
    if ((float)mx >= g_dx - grab && (float)mx < g_dx + g_dw + grab &&
        (float)my >= g_dy - grab && (float)my < g_dy + g_dh + grab)
        return g_side_right ? 1 : 2;
    return 0;
}

void inspector_divider_move(int mx, int my) {
    if (g_side_right) g_ratio = (g_ccx + g_ccw - (float)mx) / g_ccw;
    else              g_ratio = (g_ccy + g_cch - (float)my) / g_cch;
    if (g_ratio < 0.15f) g_ratio = 0.15f;
    if (g_ratio > 0.80f) g_ratio = 0.80f;
}

// ============================== Dessin + interactions ==============================


// =============================== § Tuile de detail ==========================================
// Le plafond de 4096 borne ce qu'un apercu peut couter, mais il coute aussi la finesse : a 1:1
// sur une grande image, on agrandit une texture reduite, donc c'est mou. Relever le plafond
// serait reprendre le bug qu'il corrige (une image de 80 000 pixels de cote, c'est 25 Go, et
// avant meme la memoire c'est un depassement d'entier dans le calcul de taille).
//
// On decode donc la REGION VISIBLE, a la resolution du fichier, dans une tuile a part. Son cout
// ne depend plus de l'image mais de la FENETRE : quelques megaoctets, quelle que soit la taille
// du fichier. Quand elle est prete et qu'elle couvre ce qu'on regarde, on l'affiche a la place
// de la texture reduite -- jamais les deux, elles occupent le meme emplacement de rendu.
//
// Le decodage part au threadpool : sur une image en bandes, extraire une region oblige le codec
// a relire depuis le debut, ce qui peut durer. Pendant ce temps l'image reduite reste affichee.
// Une demande depassee par un deplacement est jetee a l'arrivee (generation), sinon un
// glissement rapide ferait defiler des tuiles perimees.

#define TILE_MAX 4096   // borne de sécurité : la fenetre ne devrait jamais s'en approcher

typedef struct TileReq {
    wchar_t       path[1024];
    int           fx, fy, fw, fh;   // region voulue, en pixels de FICHIER, espace AFFICHE
    int           rot;              // g_view_rot au moment de la demande
    LONG          gen;
} TileReq;

static unsigned int g_tile_tex = 0;
static int          g_tile_tw = 0, g_tile_th = 0;                 // taille de la texture posee
static float        g_tile_fx, g_tile_fy, g_tile_fw, g_tile_fh;   // ce qu'elle couvre (affiche)
static int          g_tile_ok = 0;                                // une tuile est-elle posee ?
static volatile LONG g_tile_gen = 0;      // demande courante ; toute reponse plus ancienne est jetee
static int          g_tile_asked_gen = -1;
static int          g_tile_ax, g_tile_ay, g_tile_aw, g_tile_ah;   // derniere region DEMANDEE

// Resultat en attente (worker -> UI).
static CRITICAL_SECTION g_tile_lock;
static int              g_tile_lock_ready = 0;
static unsigned char   *g_tile_px = NULL;
static int              g_tile_px_w, g_tile_px_h;
static float            g_tile_px_fx, g_tile_px_fy, g_tile_px_fw, g_tile_px_fh;

// Region AFFICHEE -> region SOURCE. C'est le seul endroit du module ou l'on raisonne dans deux
// reperes a la fois, et le seul ou une erreur ne se verrait pas : on afficherait nettement le
// mauvais morceau d'image.
//
// Plutot que de composer analytiquement les transformations -- ou chaque miroir change le SENS
// des rotations qui le suivent, et ou une erreur de signe ne se voit qu'a l'ecran -- on defait
// une etape a la fois, dans l'ordre inverse exact de celui que suit l'affichage. Chaque
// primitive ci-dessous n'a donc qu'un seul cas a connaitre.

typedef struct TileRect { int x, y, w, h; } TileRect;

// Defait un miroir. Il n'echange pas les axes : seule l'origine se replie.
static TileRect tile_unflip(TileRect r, int W, int H, int fliph, int flipv) {
    if (fliph) r.x = W - r.x - r.w;
    if (flipv) r.y = H - r.y - r.h;
    return r;
}

// Defait `k` quarts de tour horaires. (W, H) sont les dimensions AVANT rotation, donc celles du
// repere qu'on veut retrouver ; un quart de tour impair echange largeur et hauteur.
static TileRect tile_unrotate(TileRect r, int W, int H, int k) {
    TileRect o = r;
    switch (k & 3) {
        case 1:  o.x = r.y;             o.y = H - r.x - r.w;  o.w = r.h; o.h = r.w; break;
        case 2:  o.x = W - r.x - r.w;   o.y = H - r.y - r.h;  o.w = r.w; o.h = r.h; break;
        case 3:  o.x = W - r.y - r.h;   o.y = r.x;            o.w = r.h; o.h = r.w; break;
        default: break;
    }
    return o;
}

static void CALLBACK tile_work(PTP_CALLBACK_INSTANCE inst, void *ctx, PTP_WORK work) {
    (void)inst;
    TileReq *rq = (TileReq *)ctx;
    CoInitializeEx(NULL, COINIT_MULTITHREADED);

    IWICImagingFactory    *fac  = NULL;
    IWICBitmapDecoder     *dec  = NULL;
    IWICBitmapFrameDecode *frm  = NULL;
    IWICBitmapSource      *conv = NULL;
    IWICBitmap            *tmp  = NULL;
    IWICBitmapFlipRotator *rot  = NULL;
    IWICBitmapFlipRotator *rot2 = NULL;   // second etage : la rotation demandee
    unsigned char *buf = NULL, *out = NULL;

    if (InterlockedCompareExchange(&g_tile_gen, 0, 0) != rq->gen) goto done;   // deja depasse
    if (FAILED(CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                                &IID_IWICImagingFactory, (void **)&fac)) || !fac) goto done;
    if (FAILED(IWICImagingFactory_CreateDecoderFromFilename(fac, rq->path, NULL, GENERIC_READ,
                                                            WICDecodeMetadataCacheOnDemand, &dec))) goto done;
    if (FAILED(IWICBitmapDecoder_GetFrame(dec, 0, &frm))) goto done;

    UINT Wn = 0, Hn = 0;
    IWICBitmapFrameDecode_GetSize(frm, &Wn, &Hn);

    // Les deux transformations que l'affichage applique, dans son ordre : d'abord le
    // redressement EXIF (qui peut contenir un miroir), puis la rotation demandee (jamais).
    WICBitmapTransformOptions topt = exif_transform(frm);
    WICBitmapTransformOptions uopt = (rq->rot == 1) ? WICBitmapTransformRotate90
                                   : (rq->rot == 2) ? WICBitmapTransformRotate180
                                   : (rq->rot == 3) ? WICBitmapTransformRotate270
                                                    : WICBitmapTransformRotate0;
    int kt = (int)(topt & 3), ku = (int)(uopt & 3);
    int fh_t = (topt & WICBitmapTransformFlipHorizontal) ? 1 : 0;
    int fv_t = (topt & WICBitmapTransformFlipVertical)   ? 1 : 0;

    // Dimensions apres le seul redressement EXIF (un miroir ne les change pas).
    int W1 = (kt & 1) ? (int)Hn : (int)Wn;
    int H1 = (kt & 1) ? (int)Wn : (int)Hn;

    // L'affichage fait : source --(rotation kt)--> --(miroir)--> --(rotation ku)--> affiche.
    // On remonte donc dans l'autre sens, une etape a la fois.
    TileRect rr = { rq->fx, rq->fy, rq->fw, rq->fh };
    rr = tile_unrotate(rr, W1, H1, ku);          // 3) la rotation demandee
    rr = tile_unflip(rr, W1, H1, fh_t, fv_t);    // 2) le miroir EXIF
    rr = tile_unrotate(rr, (int)Wn, (int)Hn, kt);// 1) la rotation EXIF
    int sx = rr.x, sy = rr.y, sw = rr.w, sh = rr.h;
    if (sx < 0) { sw += sx; sx = 0; }
    if (sy < 0) { sh += sy; sy = 0; }
    if (sx + sw > (int)Wn) sw = (int)Wn - sx;
    if (sy + sh > (int)Hn) sh = (int)Hn - sy;
    if (sw <= 0 || sh <= 0) goto done;

    // Format connu : CopyPixels exige une largeur de ligne, donc un format fixe.
    if (FAILED(WICConvertBitmapSource(&GUID_WICPixelFormat32bppPBGRA,
                                      (IWICBitmapSource *)frm, &conv)) || !conv) goto done;

    size_t stride = (size_t)sw * 4;
    buf = (unsigned char *)malloc(stride * (size_t)sh);
    if (!buf) goto done;
    {   // C'est ICI que tout se joue : on ne demande que le rectangle, jamais l'image.
        WICRect r; r.X = sx; r.Y = sy; r.Width = sw; r.Height = sh;
        if (FAILED(IWICBitmapSource_CopyPixels(conv, &r, (UINT)stride,
                                               (UINT)(stride * (size_t)sh), buf))) goto done;
    }
    if (InterlockedCompareExchange(&g_tile_gen, 0, 0) != rq->gen) goto done;   // depassee entre-temps

    int ow = sw, oh = sh;
    if (topt != WICBitmapTransformRotate0 || uopt != WICBitmapTransformRotate0) {
        // La tuile subit EXACTEMENT les memes transformations que l'image, dans le meme ordre,
        // et par le meme moyen : deux rotateurs enchaines. C'est ce qui garantit qu'elle
        // s'accorde a ce qu'elle remplace, sans qu'on ait a savoir comment WIC compose un
        // miroir avec une rotation. Et cela ne coute que quelques megaoctets : on transforme
        // la TUILE, jamais l'image.
        if (FAILED(IWICImagingFactory_CreateBitmapFromMemory(fac, (UINT)sw, (UINT)sh,
                        &GUID_WICPixelFormat32bppPBGRA, (UINT)stride,
                        (UINT)(stride * (size_t)sh), buf, &tmp)) || !tmp) goto done;
        IWICBitmapSource *cur = (IWICBitmapSource *)tmp;
        if (topt != WICBitmapTransformRotate0) {
            if (FAILED(IWICImagingFactory_CreateBitmapFlipRotator(fac, &rot)) ||
                FAILED(IWICBitmapFlipRotator_Initialize(rot, cur, topt))) goto done;
            cur = (IWICBitmapSource *)rot;
        }
        if (uopt != WICBitmapTransformRotate0) {
            if (FAILED(IWICImagingFactory_CreateBitmapFlipRotator(fac, &rot2)) ||
                FAILED(IWICBitmapFlipRotator_Initialize(rot2, cur, uopt))) goto done;
            cur = (IWICBitmapSource *)rot2;
        }
        UINT rw = 0, rh = 0;
        IWICBitmapSource_GetSize(cur, &rw, &rh);
        ow = (int)rw; oh = (int)rh;
        size_t ostride = (size_t)ow * 4;
        out = (unsigned char *)malloc(ostride * (size_t)oh);
        if (!out) goto done;
        if (FAILED(IWICBitmapSource_CopyPixels(cur, NULL, (UINT)ostride,
                                               (UINT)(ostride * (size_t)oh), out))) goto done;
    } else {
        out = buf; buf = NULL;
    }

    EnterCriticalSection(&g_tile_lock);
    if (InterlockedCompareExchange(&g_tile_gen, 0, 0) == rq->gen) {
        free(g_tile_px);                       // une reponse plus fraiche remplace la precedente
        g_tile_px    = out; out = NULL;
        g_tile_px_w  = ow;  g_tile_px_h = oh;
        g_tile_px_fx = (float)rq->fx; g_tile_px_fy = (float)rq->fy;
        g_tile_px_fw = (float)rq->fw; g_tile_px_fh = (float)rq->fh;
    }
    LeaveCriticalSection(&g_tile_lock);
    if (g_hwnd) PostMessageA(g_hwnd, WM_APP, 0, 0);

done:
    free(buf); free(out);
    if (rot2) IWICBitmapFlipRotator_Release(rot2);
    if (rot)  IWICBitmapFlipRotator_Release(rot);
    if (tmp)  IWICBitmap_Release(tmp);
    if (conv) IWICBitmapSource_Release(conv);
    if (frm)  IWICBitmapFrameDecode_Release(frm);
    if (dec)  IWICBitmapDecoder_Release(dec);
    if (fac)  IWICImagingFactory_Release(fac);
    CoUninitialize();
    free(rq);
    CloseThreadpoolWork(work);
}

// Toute tuile devient caduque : changement d'image, de rotation, de zoom. Incrementer la
// generation suffit -- les demandes en vol se jetteront d'elles-memes.
static void tile_drop(void) {
    InterlockedIncrement(&g_tile_gen);
    g_tile_ok = 0;
    g_tile_asked_gen = -1;
    g_tile_aw = g_tile_ah = 0;
}

// (thread UI) Monte une tuile prete en texture.
static void tile_pump(void) {
    if (!g_tile_lock_ready) return;   // rien n'a encore ete demande
    unsigned char *px = NULL; int pw = 0, ph = 0;
    float fx = 0, fy = 0, fw = 0, fh = 0;
    EnterCriticalSection(&g_tile_lock);
    if (g_tile_px) {
        px = g_tile_px; pw = g_tile_px_w; ph = g_tile_px_h;
        fx = g_tile_px_fx; fy = g_tile_px_fy; fw = g_tile_px_fw; fh = g_tile_px_fh;
        g_tile_px = NULL;
    }
    LeaveCriticalSection(&g_tile_lock);
    if (!px) return;

    if (g_tile_tex && (g_tile_tw != pw || g_tile_th != ph)) {
        renderer_texture_destroy(g_tile_tex); g_tile_tex = 0;
    }
    if (!g_tile_tex) {
        g_tile_tex = renderer_texture_create(pw, ph, RTEX_BGRA_MIPS);
        g_tile_tw = pw; g_tile_th = ph;
    }
    if (g_tile_tex) {
        renderer_texture_update(g_tile_tex, 0, 0, pw, ph, px);
        g_tile_fx = fx; g_tile_fy = fy; g_tile_fw = fw; g_tile_fh = fh;
        g_tile_ok = 1;
        g_dirty = 1;
    }
    free(px);
}

// (thread UI, pendant la mise en page) Demande la region visible si elle a bouge.
static void tile_request(float fx, float fy, float fw, float fh) {
    // Init paresseuse : la section critique n'existe que si une tuile est un jour demandee
    // (thread UI uniquement, donc pas de course a la creation).
    if (!g_tile_lock_ready) { InitializeCriticalSection(&g_tile_lock); g_tile_lock_ready = 1; }
    int ix = (int)fx, iy = (int)fy;
    int iw = (int)(fw + 0.999f), ih = (int)(fh + 0.999f);
    if (iw < 1 || ih < 1) return;
    if (iw > TILE_MAX) iw = TILE_MAX;
    if (ih > TILE_MAX) ih = TILE_MAX;
    // Meme region que la derniere demande : ne rien relancer (sinon un simple redessin
    // relancerait un decodage a chaque frame).
    if (g_tile_asked_gen >= 0 && ix == g_tile_ax && iy == g_tile_ay &&
        iw == g_tile_aw && ih == g_tile_ah) return;

    TileReq *rq = (TileReq *)calloc(1, sizeof(TileReq));
    if (!rq) return;
    if (MultiByteToWideChar(CP_UTF8, 0, g_path, -1, rq->path, 1024) <= 0) { free(rq); return; }
    rq->fx = ix; rq->fy = iy; rq->fw = iw; rq->fh = ih;
    rq->rot = g_view_rot;
    rq->gen = InterlockedIncrement(&g_tile_gen);

    g_tile_ax = ix; g_tile_ay = iy; g_tile_aw = iw; g_tile_ah = ih;
    g_tile_asked_gen = (int)rq->gen;
    pool_submit(tile_work, rq);
}

// Petit bouton TEXTE ("1:1"...) d'un groupe de la barre (BTN_SEGMENT). 1 si clique.
// `f` choisit la police ET, avec elle, la bande de rendu (Font::band) : le fond part dans
// g_frame_arena, le texte dans la bande de sa police.
static int text_button(const Theme *th, float x, float y, float bw, float bh,
                       const char *txt, int active, Font *f,
                       float clx, float cly, float clw, float clh, int *cnt) {
    Color c;
    int st = button_frame(&g_frame_arena, th, &BTN_SEGMENT, x, y, bw, bh, active ? BTN_ACTIVE : 0,
                          1.0f, clx, cly, clw, clh, cnt, &c, 0);
    float tw = font_text_width(f, txt);
    float tx = x + (bw - tw) * 0.5f, ty = y + (bh - f->line_height) * 0.5f;
    if (f == &g_font) *cnt += font_emit_text(&g_frame_arena, f, txt, tx, ty, COL(c), clx, cly, clw, clh);
    else              font_emit_text(&g_small_arena, f, txt, tx, ty, COL(c), clx, cly, clw, clh);
    return (st & BTN_CLICKED) != 0;
}

// Bouton FLOTTANT pose SUR l'image. Sa couleur est imposee par l'appelant, pas prise au theme :
// une icone sombre disparait sur une photo sombre, et une claire sur une photo claire. Le survol
// se contente d'un voile de la meme teinte, qui reste lisible dans les deux cas.
static int float_button(float x, float y, float sz, unsigned int cp, Color ic,
                        float clx, float cly, float clw, float clh, int *cnt) {
    int hov = g_mouse_x >= x && g_mouse_x < x + sz && g_mouse_y >= y && g_mouse_y < y + sz;
    if (hov) {
        Color hv = ic; hv.a = 0.20f;
        *cnt += push_rect(&g_frame_arena, x, y, sz, sz, COL(hv), 5.0f * g_dpi_scale,
                          clx, cly, clw, clh);
    }
    *cnt += font_emit_icon_sized(&g_frame_arena, &g_font, cp, x, y, sz, sz, sz * 0.62f,
                                 COL(ic), clx, cly, clw, clh);
    return hov && (g_click || g_dblclick);
}

// Bouton ICONE avec etat actif (les toolbar_button de la barre d'outils n'en ont pas).
// --- Recapitulatif d'une selection multiple ------------------------------------------------
// Bloc centre : le compte, sa ventilation dossiers/fichiers, le poids total, puis une ligne par
// type. Le tri se fait ICI, a l'affichage, et non a la construction : changer de critere ne doit
// pas obliger main.c a reparcourir la selection.
static int draw_selection_summary(const Theme *th, float ax, float ay, float aw, float ah,
                                  float clx, float cly, float clw, float clh) {
    int cnt = 0;
    float dpi = g_dpi_scale;
    float lh  = g_menu_font.line_height;

    // Ordre d'affichage : on trie des INDEX, la table reste telle que main.c l'a donnee.
    int ord[INSP_SEL_TYPES_MAX];
    for (int i = 0; i < g_sel_ntypes; i++) ord[i] = i;
    for (int i = 1; i < g_sel_ntypes; i++) {          // tri par insertion : 32 elements au plus
        int v = ord[i], j = i - 1;
        while (j >= 0) {
            const InspSelType *a = &g_sel[ord[j]], *b = &g_sel[v];
            // Critere principal, puis l'autre en departage : deux types de meme compte se
            // rangent par poids, et inversement. Sans ce second critere l'ordre dependrait de
            // l'ordre de decouverte, donc du tri de la liste -- il changerait sans raison.
            int swap = (g_sel_sort == 0)
                     ? (a->count <  b->count || (a->count == b->count && a->size < b->size))
                     : (a->size  <  b->size  || (a->size  == b->size  && a->count < b->count));
            if (!swap) break;
            ord[j + 1] = ord[j]; j--;
        }
        ord[j + 1] = v;
    }

    // --- Mesures : la hauteur du bloc decide de son centrage vertical ---
    float rowh  = 26.0f * dpi;
    float headh = g_font.line_height + 4.0f * dpi + lh + 10.0f * dpi + lh + 14.0f * dpi;
    int   shown = g_sel_ntypes;
    float availh = ah - headh - 8.0f * dpi;
    int   fits = (int)(availh / rowh);
    if (fits < 1) fits = 1;
    int   hidden = 0;
    if (shown > fits) { shown = fits - 1; hidden = g_sel_ntypes - shown; if (shown < 0) shown = 0; }
    float blockh = headh + (float)(shown + (hidden ? 1 : 0)) * rowh;
    float y = ay + (ah - blockh) * 0.5f;
    if (y < ay) y = ay;

    // Largeur du tableau : bornee, mais jamais plus large que la zone.
    float tw = 340.0f * dpi; if (tw > aw - 16.0f * dpi) tw = aw - 16.0f * dpi;
    float tx = ax + (aw - tw) * 0.5f;

    // --- En-tete : "12 elements selectionnes" ---
    char buf[160];
    snprintf(buf, sizeof(buf), trn(STR_SEL_ITEMS, g_sel_n), g_sel_n);
    float w = font_text_width(&g_font, buf);
    cnt += font_emit_text(&g_frame_arena, &g_font, buf, ax + (aw - w) * 0.5f, y,
                          COL(th->text), clx, cly, clw, clh);
    y += g_font.line_height + 4.0f * dpi;

    // Ventilation dossiers / fichiers : seulement si les deux existent, sinon elle repete
    // l'evidence ("9 elements selectionnes / 9 fichiers").
    if (g_sel_dirs > 0 && g_sel_files > 0) {
        char nd[96], nf[96];
        snprintf(nd, sizeof(nd), trn(STR_SEL_FOLDERS, g_sel_dirs), g_sel_dirs);
        snprintf(nf, sizeof(nf), trn(STR_SEL_FILES, g_sel_files), g_sel_files);
        snprintf(buf, sizeof(buf), "%s \xC2\xB7 %s", nd, nf);
        w = font_text_width(&g_menu_font, buf);
        font_emit_text(&g_small_arena, &g_menu_font, buf, ax + (aw - w) * 0.5f, y,
                       COL(th->text_dim), clx, cly, clw, clh);
    }
    y += lh + 10.0f * dpi;

    // Poids total. Une taille de dossier n'est connue qu'apres parcours recursif : tant qu'il en
    // manque une, on le DIT au lieu d'afficher un total silencieusement faux.
    char szb[32];
    files_format_size(g_sel_total, szb, sizeof(szb));
    snprintf(buf, sizeof(buf), g_sel_total_known ? "%s" : "%s +\xE2\x80\xA6", szb);
    w = font_text_width(&g_menu_font, buf);
    font_emit_text(&g_small_arena, &g_menu_font, buf, ax + (aw - w) * 0.5f, y,
                   COL(th->text_faint), clx, cly, clw, clh);
    y += lh + 14.0f * dpi;

    // --- Une ligne par type : icone, libelle, compte, poids ---
    float isz = (float)icons_size();
    float cntw = 46.0f * dpi;                     // colonne "compte", alignee a droite
    float szw  = 86.0f * dpi;                     // colonne "poids",  alignee a droite
    for (int k = 0; k < shown; k++) {
        const InspSelType *t = &g_sel[ord[k]];
        float ry = y + (float)k * rowh;
        float u0, v0, u1, v1;
        icons_get_file(t->repr, t->label, t->is_dir, 0, &u0, &v0, &u1, &v1);
        if (u1 > u0)
            cnt += push_icon(&g_frame_arena, tx, (float)(int)(ry + (rowh - isz) * 0.5f + 0.5f), isz,
                             u0, v0, u1, v1, clx, cly, clw, clh);
        float lx = tx + isz + 8.0f * dpi;
        float lw = tw - (isz + 8.0f * dpi) - cntw - szw;
        font_emit_text(&g_small_arena, &g_menu_font, t->label, lx, ry + (rowh - lh) * 0.5f,
                       COL(th->text), lx, ry, lw, rowh);

        snprintf(buf, sizeof(buf), "%d", t->count);
        w = font_text_width(&g_menu_font, buf);
        font_emit_text(&g_small_arena, &g_menu_font, buf, tx + tw - szw - w, ry + (rowh - lh) * 0.5f,
                       COL(th->text_dim), clx, cly, clw, clh);

        // Un dossier dont la taille n'est pas encore connue affiche un tiret cadratin, pas 0.
        if (t->size_known) files_format_size(t->size, szb, sizeof(szb));
        else               snprintf(szb, sizeof(szb), "\xE2\x80\x94");
        w = font_text_width(&g_menu_font, szb);
        font_emit_text(&g_small_arena, &g_menu_font, szb, tx + tw - w, ry + (rowh - lh) * 0.5f,
                       COL(th->text_faint), clx, cly, clw, clh);
    }

    // Ce qui ne tient pas est ANNONCE : une liste tronquee en silence se lit comme une liste
    // complete.
    if (hidden > 0) {
        snprintf(buf, sizeof(buf), trn(STR_SEL_MORE, hidden), hidden);
        float ry = y + (float)shown * rowh;
        font_emit_text(&g_small_arena, &g_menu_font, buf, tx + isz + 8.0f * dpi,
                       ry + (rowh - lh) * 0.5f, COL(th->text_faint), clx, cly, clw, clh);
    }
    return cnt;
}

// --- Bascules de fond (damier, fond sombre) : icones DESSINEES ---------------------------
// Deux raisons de ne pas les rendre comme du texte. La taille d'abord :
// font_emit_icon_sized ne sait que REDUIRE un glyphe, jamais l'agrandir, donc un caractere
// plafonne a la taille de la police -- et a cette taille ces deux-la etaient illisibles. L'etat
// ensuite : un fond bleu qui reste allume ne dit pas CE QUE fait le bouton. Un symbole BARRE,
// si. Le trace maison donne les deux, et le projet le fait deja ailleurs (marque-page).
//
// `r` = demi-etendue du symbole. `on` = fonction active ; sinon on la barre.
static void toggle_glyph(float cx, float cy, float r, int kind, int on, Color c,
                         float clx, float cly, float clw, float clh, int *cnt) {
    // 1 px : c'est l'epaisseur des glyphes de la police dans les groupes voisins (mesuree a
    // #878787 sur un seul pixel). A 1,5 la capsule SDF en couvrait deux, et ces deux symboles
    // paraissaient gras a cote de leurs voisins.
    float t = 1.0f * g_dpi_scale;
    if (kind == 0) {                     // DIESE : deux barres verticales, deux horizontales
        // Barres CALEES sur la grille : un trait de 1 px n'est net que centre sur un
        // demi-pixel. Sans ce calage, une barre couvrait deux pixels pleins et sa voisine un
        // plein plus un attenue -- le diese paraissait de guingois.
        float q  = r * 0.44f;
        float vx1 = floorf(cx - q) + 0.5f, vx2 = floorf(cx + q) + 0.5f;
        float hy1 = floorf(cy - q) + 0.5f, hy2 = floorf(cy + q) + 0.5f;
        *cnt += push_line(&g_frame_arena, vx1, cy - r, vx1, cy + r, t, COL(c), clx, cly, clw, clh);
        *cnt += push_line(&g_frame_arena, vx2, cy - r, vx2, cy + r, t, COL(c), clx, cly, clw, clh);
        *cnt += push_line(&g_frame_arena, cx - r, hy1, cx + r, hy1, t, COL(c), clx, cly, clw, clh);
        *cnt += push_line(&g_frame_arena, cx - r, hy2, cx + r, hy2, t, COL(c), clx, cly, clw, clh);
    } else {                             // LOSANGE : quatre aretes
        *cnt += push_line(&g_frame_arena, cx,     cy - r, cx + r, cy,     t, COL(c), clx, cly, clw, clh);
        *cnt += push_line(&g_frame_arena, cx + r, cy,     cx,     cy + r, t, COL(c), clx, cly, clw, clh);
        *cnt += push_line(&g_frame_arena, cx,     cy + r, cx - r, cy,     t, COL(c), clx, cly, clw, clh);
        *cnt += push_line(&g_frame_arena, cx - r, cy,     cx,     cy - r, t, COL(c), clx, cly, clw, clh);
    }
    if (!on) {                           // coupe : on barre, de bas-gauche a haut-droite
        float d = r * 1.25f;
        *cnt += push_line(&g_frame_arena, cx - d, cy + d, cx + d, cy - d, t + 0.3f,
                          COL(c), clx, cly, clw, clh);
    }
}

// Bouton d'une bascule. PAS de pastille persistante : c'est le symbole qui porte l'etat, et
// deux signaux pour la meme information se contrediraient a l'oeil. Le survol reste bleu, comme
// partout ailleurs.
static int toggle_button(const Theme *th, float x, float y, float bw, float bh, int kind, int on,
                         float clx, float cly, float clw, float clh, int *cnt) {
    int st = button_frame(&g_frame_arena, th, &BTN_SEGMENT, x, y, bw, bh, 0, 1.0f,
                          clx, cly, clw, clh, cnt, NULL, 0);
    // Meme POIDS VISUEL que les icones voisines. Elles recoivent th->text et sortent a
    // #878787 : leur trait, dessine par la police, est plus FIN qu'un pixel et s'eclaircit
    // donc tout seul par couverture partielle. Notre capsule SDF, elle, couvre le pixel
    // entier et sortirait au nominal, soit quasi noir. On reproduit cette couverture par
    // l'alpha -- et non par une couleur grise en dur, qui serait fausse en theme sombre.
    // 0,73 : valeur INTERPOLEE entre deux mesures, parce que le rendu ne suit pas l alpha
    // proportionnellement -- le melange est gamma-correct, et une capsule SDF disperse une part
    // de son encre dans ses halos. Releves : alpha 0,53 -> #B8B8B8, alpha 0,90 -> #5E5E5F ;
    // la cible #878787 (le poids des glyphes voisins) tombe entre les deux.
    Color gc = th->text; gc.a = 0.73f;
    toggle_glyph(x + bw * 0.5f, y + bh * 0.5f, bh * 0.25f, kind, on, gc,
                 clx, cly, clw, clh, cnt);
    return (st & BTN_CLICKED) != 0;
}

// Cadre d'un GROUPE de boutons (placement, zoom) : cf. button_group.
static void group_frame(const Theme *th, float x, float y, float w, float h,
                        float clx, float cly, float clw, float clh, int *cnt) {
    button_group(&g_frame_arena, th, x, y, w, h, clx, cly, clw, clh, cnt);
}

// Bouton ICONE d'un groupe de la barre, avec etat actif.
static int icon_button(const Theme *th, float x, float y, float w, float h, unsigned int cp,
                       int active, float clx, float cly, float clw, float clh, int *cnt) {
    return (button_icon(&g_frame_arena, &g_font, th, &BTN_SEGMENT, x, y, w, h, cp, 0.0f,
                        active ? BTN_ACTIVE : 0, 1.0f, clx, cly, clw, clh, cnt, 0) & BTN_CLICKED) != 0;
}

// Bouton ICONE dessine ENTIEREMENT dans la bande "petite police" (g_small_arena). La carte
// d'infos doit passer AU-DESSUS du texte d'apercu .txt -- qui vit lui aussi dans la bande
// small, emise avant elle : tout ce qui compose la carte (fonds compris -- les rects pleins
// ne dependent d'aucun atlas) part donc dans cette bande. `st` : BTN_TOOLBAR dans la barre,
// BTN_CARD dans la carte.
static int sm_icon_button(const Theme *th, const ButtonStyle *st, float x, float y, float sz,
                          unsigned int cp, int active, float clx, float cly, float clw, float clh) {
    return (button_icon(&g_small_arena, &g_menu_font, th, st, x, y, sz, sz, cp, sz * 0.6f,
                        active ? BTN_ACTIVE : 0, 1.0f, clx, cly, clw, clh, NULL, 0) & BTN_CLICKED) != 0;
}

// Une ligne "libelle a gauche (gris), valeur a droite (noir)" de la carte d'infos.
// Tout son texte part en bande small -> rien a compter dans la bande principale.
static void info_row(const Theme *th, float x, float y, float w, float rh,
                     const char *label, const char *value,
                     float clx, float cly, float clw, float clh) {
    float ty = y + (rh - g_menu_font.line_height) * 0.5f;
    // La valeur prend au plus 62 % de la ligne ; le libelle, la place qui reste. Des libelles
    // de Windows ("ID principal de la classe de media") passaient sinon sous la valeur.
    char val[192], lab[192];
    text_ellide(&g_menu_font, val, sizeof(val), value, w * 0.62f);
    float vw = font_text_width(&g_menu_font, val);
    text_ellide(&g_menu_font, lab, sizeof(lab), label, w - vw - 12.0f * g_dpi_scale);
    font_emit_text(&g_small_arena, &g_menu_font, lab, x, ty,
                   COL(th->text_dim), clx, cly, clw, clh);
    font_emit_text(&g_small_arena, &g_menu_font, val, x + w - vw, ty,
                   COL(th->text), clx, cly, clw, clh);
}

// Ce qui occupe la DROITE de la barre du haut -- la pastille du nom (avec son chevron) ou la
// carte d'infos -- et que la rangee de boutons ne doit pas atteindre. Une seule definition,
// lue par la barre ET par leur dessin.
static void name_pill(float bsz, char *nm, int cap, float *chx, float *nw) {
    *chx = g_ix + g_iw - bsz - 6.0f;
    name_ellide(nm, cap, g_name, g_iw * 0.45f);
    *nw = font_text_width(&g_menu_font, nm);
}
static float info_card_w(float dpi) {
    float cw2 = (g_info == 2 ? 360.0f : 320.0f) * dpi;
    if (cw2 > g_iw - 16.0f * dpi) cw2 = g_iw - 16.0f * dpi;
    return cw2;
}

// --- Pastille de lecture d'une video ou d'un son ------------------------------------------
// Lecture/pause, temps, barre de temps, haut-parleur et curseur de volume ; grand bouton de
// lecture sur l'image tant que rien n'a ete lance. Centree sur la zone g_img_a*, sur la ligne du
// badge de zoom, dont `zw` donne la largeur a eviter (0 sans badge). Faute de place, le temps
// cede d'abord, puis le curseur de volume.
static int media_pill(const Theme *th, float zw, float clx, float cly, float clw, float clh) {
    int cnt = 0;
    float dpi = g_dpi_scale;
    float ph2 = g_menu_font.line_height + 8.0f;   // meme hauteur que le badge de zoom
    float pd  = 2.0f * dpi;
    float bs  = ph2 - 2.0f * pd;
    float gp  = 6.0f * dpi;
    double dur = video_duration(g_vid);
    double cur = g_vid_seek_drag ? g_vid_drag_t : video_time(g_vid);
    if (dur > 0.0 && cur > dur) cur = dur;
    int hours = dur >= 3600.0;
    char tc[24], td[24], tt[56], widest[56];
    fmt_time(cur, hours, tc, sizeof(tc));
    fmt_time(dur, hours, td, sizeof(td));
    snprintf(tt, sizeof(tt), "%s / %s", tc, td);
    // Largeur FIXE (chiffres les plus larges) : la barre ne doit pas bouger a chaque seconde.
    snprintf(widest, sizeof(widest), "%s / %s", td, td);
    for (char *c = widest; *c; c++) if (*c >= '0' && *c <= '9') *c = '0';
    float tw = font_text_width(&g_menu_font, widest);
    int audio = video_has_audio(g_vid);
    float volw = 64.0f * dpi, volgap = 4.0f * dpi;
    float avail = g_img_aw - 2.0f * (zw + 12.0f * dpi);
    float pw2 = avail < 620.0f * dpi ? avail : 620.0f * dpi;
    int show_time = 1, show_vol = audio;
    float fixed = pd * 2.0f + bs + gp + tw + gp + (audio ? gp + bs + volgap + volw : 0.0f);
    if (pw2 - fixed < 60.0f * dpi) { show_time = 0; fixed -= tw + gp; }
    if (show_vol && pw2 - fixed < 60.0f * dpi) { show_vol = 0; fixed -= volgap + volw; }
    float barw = pw2 - fixed;
    if (barw < 24.0f * dpi) { barw = 24.0f * dpi; pw2 = fixed + barw; }
    float pxp = (float)(int)(g_img_ax + (g_img_aw - pw2) * 0.5f + 0.5f);
    float pyp = (float)(int)(s_float_b - ph2 + 0.5f);
    float bcx = pxp + pw2 * 0.5f, bcy = pyp + ph2 * 0.5f;
    int   over_img = (g_shown_w > 0.0f &&
                      bcx >= g_shown_x && bcx < g_shown_x + g_shown_w &&
                      bcy >= g_shown_y && bcy < g_shown_y + g_shown_h);
    int   dark = over_img ? (g_img_luma < 0.5f) : g_dark_bg;
    Color pill = dark ? (Color){ 1.0f, 1.0f, 1.0f, 0.88f } : (Color){ 0.0f, 0.0f, 0.0f, 0.96f };
    Color icc  = dark ? (Color){ 0.11f, 0.11f, 0.12f, 1.0f } : (Color){ 1.0f, 1.0f, 1.0f, 1.0f };
    cnt += push_rect(&g_frame_arena, pxp, pyp, pw2, ph2, COL(pill), ph2 * 0.5f, clx, cly, clw, clh);
    float bx = pxp + pd;
    int playing = video_playing(g_vid);
    if (float_button(bx, pyp + pd, bs, playing ? ICON_I_PAUSE : ICON_I_PLAY, icc,
                     clx, cly, clw, clh, &cnt)) {
        if (playing) video_pause(g_vid);
        else { video_play(g_vid); g_vid_started = 1; }
        g_dirty = 1;
    }
    bx += bs + gp;
    if (show_time) {
        font_emit_text(&g_small_arena, &g_menu_font, tt, bx, pyp + (ph2 - g_menu_font.line_height) * 0.5f,
                       icc.r, icc.g, icc.b, icc.a, clx, cly, clw, clh);   // bande small : pas compte
        bx += tw + gp;
    }
    // Barre de temps : piste, partie lue (accent), poignee. La zone sensible prend toute la
    // hauteur de la pastille -- une piste de 4 px se viserait mal.
    g_vid_bar_x = bx; g_vid_bar_y = pyp; g_vid_bar_w = barw; g_vid_bar_h = ph2;
    float trh = (float)(int)(4.0f * dpi + 0.5f);
    float try_ = (float)(int)(pyp + (ph2 - trh) * 0.5f + 0.5f);
    float frac = dur > 0.0 ? (float)(cur / dur) : 0.0f;
    int hov_kind = inspector_seek_at(g_mouse_x, g_mouse_y);
    Color trc = icc; trc.a = 0.30f;
    cnt += push_rect(&g_frame_arena, bx, try_, barw, trh, COL(trc), trh * 0.5f, clx, cly, clw, clh);
    if (frac > 0.0f)
        cnt += push_rect(&g_frame_arena, bx, try_, barw * frac, trh, COL(th->accent), trh * 0.5f,
                         clx, cly, clw, clh);
    float kr = (hov_kind == 1 || g_vid_seek_drag ? 6.0f : 5.0f) * dpi;
    float kx = (float)(int)(bx + barw * frac + 0.5f), ky = pyp + ph2 * 0.5f;
    cnt += push_rect(&g_frame_arena, kx - kr, ky - kr, kr * 2.0f, kr * 2.0f, COL(icc), kr, clx, cly, clw, clh);
    if (hov_kind) g_hover_link = 1;
    bx += barw + gp;
    if (audio) {
        // Haut-parleur : coupe / retablit le son ; son icone suit le niveau.
        unsigned spk = (g_video_muted || g_video_volume == 0) ? ICON_I_MUTE
                     : g_video_volume < 34 ? ICON_I_VOL1 : g_video_volume < 67 ? ICON_I_VOL2 : ICON_I_VOL3;
        g_vol_zone_x = bx;
        if (float_button(bx, pyp + pd, bs, spk, icc, clx, cly, clw, clh, &cnt)) media_toggle_mute();
        bx += bs;
        if (show_vol) {
            bx += volgap;
            g_vol_x = bx; g_vol_w = volw;
            float vf = g_video_volume / 100.0f;
            Color vc = th->accent;
            if (g_video_muted) vc.a = 0.35f;   // son coupe : le niveau reste lisible, eteint
            cnt += push_rect(&g_frame_arena, bx, try_, volw, trh, COL(trc), trh * 0.5f, clx, cly, clw, clh);
            if (vf > 0.0f)
                cnt += push_rect(&g_frame_arena, bx, try_, volw * vf, trh, COL(vc), trh * 0.5f, clx, cly, clw, clh);
            float vr = (hov_kind == 2 || g_vid_vol_drag ? 6.0f : 5.0f) * dpi;
            float vx = (float)(int)(bx + volw * vf + 0.5f);
            cnt += push_rect(&g_frame_arena, vx - vr, ky - vr, vr * 2.0f, vr * 2.0f, COL(icc), vr,
                             clx, cly, clw, clh);
            bx += volw;
        }
        g_vol_zone_w = bx - g_vol_zone_x;
    }

    // Grand bouton de lecture, au centre de la partie VISIBLE de l'image (video, ou pochette d'un
    // son), tant que rien n'a ete lance -- et de nouveau a la fin, pour rejouer.
    if (!playing && !g_vid_seek_drag && (!g_vid_started || video_ended(g_vid)) && g_shown_w > 0.0f) {
        float vx0 = g_shown_x > g_img_ax ? g_shown_x : g_img_ax;
        float vy0 = g_shown_y > g_img_ay ? g_shown_y : g_img_ay;
        float vx1 = g_shown_x + g_shown_w < g_img_ax + g_img_aw ? g_shown_x + g_shown_w : g_img_ax + g_img_aw;
        float vy1 = g_shown_y + g_shown_h < g_img_ay + g_img_ah ? g_shown_y + g_shown_h : g_img_ay + g_img_ah;
        float r = 32.0f * dpi;
        if (vx1 - vx0 > r * 2.5f && vy1 - vy0 > r * 2.5f) {
            float cx = (float)(int)((vx0 + vx1) * 0.5f), cy = (float)(int)((vy0 + vy1) * 0.5f);
            float dx = (float)g_mouse_x - cx, dy = (float)g_mouse_y - cy;
            int hov = dx * dx + dy * dy <= r * r;
            Color bg = { 0.0f, 0.0f, 0.0f, hov ? 0.72f : 0.55f };
            cnt += push_rect(&g_frame_arena, cx - r, cy - r, r * 2.0f, r * 2.0f, COL(bg), r, clx, cly, clw, clh);
            // Le triangle est decale vers la droite : centre sur sa boite, il parait pousse a
            // gauche (sa masse est a gauche, sa pointe a droite).
            cnt += font_emit_icon_sized(&g_frame_arena, &g_font, ICON_I_PLAY, cx - r + 3.0f * dpi, cy - r,
                                        r * 2.0f, r * 2.0f, r * 0.85f, 1.0f, 1.0f, 1.0f, 1.0f,
                                        clx, cly, clw, clh);
            if (hov) g_hover_link = 1;
            if (hov && g_click) { video_play(g_vid); g_vid_started = 1; g_dirty = 1; }
        }
    }
    return cnt;
}


// ============================== Fiche web ==============================
// Version web : sous l'apercu, la FICHE de l'element -- son nom en grand, son type, trois
// attributs, et les actions courantes en boutons. La carte d'infos complete reste a un clic
// (bouton "i" en haut a droite).
static int s_web_req = 0;
int inspector_take_request(void) { int r = s_web_req; s_web_req = 0; return r; }

#define SHEET_PAD   (16.0f * g_dpi_scale)
#define SHEET_BTN1  (38.0f * g_dpi_scale)   // "Ouvrir"
#define SHEET_BTN2  (34.0f * g_dpi_scale)   // "Copier le chemin" | "Renommer"
#define SHEET_GAP   (8.0f  * g_dpi_scale)
#define SHEET_W     (300.0f * g_dpi_scale)  // largeur quand la fiche est a cote (inspecteur en bas)

static Font *sheet_title_font(void) { return g_title_font.dw_factory ? &g_title_font : &g_font; }
static float sheet_row_h(void) { return g_menu_font.line_height + 9.0f * g_dpi_scale; }
// compact = les trois actions sur UNE ligne ("Ouvrir" + deux boutons-icones) : la fiche posee a
// cote d'un inspecteur en bas n'a pas la hauteur de deux rangees de boutons.
static float web_sheet_h(int compact) {
    return SHEET_PAD + sheet_title_font()->line_height + 2.0f * g_dpi_scale + g_menu_font.line_height
         + 12.0f * g_dpi_scale + 3.0f * sheet_row_h()
         + 12.0f * g_dpi_scale + SHEET_BTN1 + (compact ? 0.0f : SHEET_GAP + SHEET_BTN2) + 6.0f * g_dpi_scale;
}

// Texte raccourci avec "..." a la largeur voulue, dans une police donnee.
static void sheet_ellide(Font *f, char *out, int cap, const char *src, float maxw) {
    if (font_text_width(f, src) <= maxw || cap < 8) { snprintf(out, (size_t)cap, "%s", src); return; }
    float ew = font_text_width(f, "...");
    char tmp[768]; int len = 0;
    for (int i = 0; src[i] && len < (int)sizeof(tmp) - 6 && len < cap - 6; ) {
        int j = utf8_next(src, i);
        if (j <= i) break;
        memcpy(tmp + len, src + i, (size_t)(j - i));
        tmp[len + (j - i)] = 0;
        if (font_text_width(f, tmp) > maxw - ew) { tmp[len] = 0; break; }
        len += j - i; i = j;
    }
    snprintf(out, (size_t)cap, "%s...", tmp);
}

// Bouton de la fiche : plein (accent) ou au trait. Renvoie 1 au clic (consomme).
static int sheet_button(const Theme *th, float x, float y, float w, float h, const char *lbl, int primary,
                        float clx, float cly, float clw, float clh, int *cnt) {
    const float k = g_dpi_scale;
    int hov = g_mouse_x >= x && g_mouse_x < x + w && g_mouse_y >= y && g_mouse_y < y + h;
    float r = 10.0f * k;
    if (primary) {
        Color f = th->accent;
        if (hov) { f.r *= 0.88f; f.g *= 0.88f; f.b *= 0.88f; }
        *cnt += push_rect(&g_frame_arena, x, y, w, h, COL(f), r, clx, cly, clw, clh);
    } else {
        *cnt += push_rect(&g_frame_arena, x, y, w, h, COL(th->separator), r, clx, cly, clw, clh);
        *cnt += push_rect(&g_frame_arena, x + 1.0f, y + 1.0f, w - 2.0f, h - 2.0f,
                          COL(hov ? th->base : th->panel), r - 1.0f, clx, cly, clw, clh);
    }
    char t[160];
    sheet_ellide(&g_menu_font, t, (int)sizeof(t), lbl, w - 16.0f * k);
    float tw = font_text_width(&g_menu_font, t);
    Color tc = primary ? (Color){ 1, 1, 1, 1 } : th->text;
    font_emit_text(&g_small_arena, &g_menu_font, t, x + (w - tw) * 0.5f,
                   y + (h - g_menu_font.line_height) * 0.5f, COL(tc), clx, cly, clw, clh);
    if (hov) g_hover_link = 1;
    if (hov && g_click) { g_click = 0; return 1; }
    return 0;
}

// Bouton-icone au trait de la fiche compacte, avec son infobulle. Renvoie 1 au clic (consomme).
static int sheet_icon_button(const Theme *th, float x, float y, float sz, unsigned int cp, const char *tip,
                             const char *key, float clx, float cly, float clw, float clh, int *cnt) {
    const float k = g_dpi_scale;
    int hov = g_mouse_x >= x && g_mouse_x < x + sz && g_mouse_y >= y && g_mouse_y < y + sz;
    float r = 10.0f * k;
    *cnt += push_rect(&g_frame_arena, x, y, sz, sz, COL(th->separator), r, clx, cly, clw, clh);
    *cnt += push_rect(&g_frame_arena, x + 1.0f, y + 1.0f, sz - 2.0f, sz - 2.0f,
                      COL(hov ? th->base : th->panel), r - 1.0f, clx, cly, clw, clh);
    *cnt += font_emit_icon_sized(&g_frame_arena, &g_font, cp, x, y, sz, sz, 15.0f * k,
                                 COL(th->text), clx, cly, clw, clh);
    if (hov) {
        g_hover_link = 1;
        if (tooltip_hover(key, x, y + sz + 4.0f * k, TT_BELOW)) tooltip_cmd("", tip, "", NULL);
        if (g_click) { g_click = 0; return 1; }
    }
    return 0;
}

static int draw_web_sheet(const Theme *th, float x, float y, float w, float h, int compact,
                          float clx, float cly, float clw, float clh) {
    int cnt = 0;
    const float k = g_dpi_scale;
    float cx = x + 4.0f * k, cw = w - 8.0f * k;
    float sy = y + SHEET_PAD;
    // clip : la fiche, dans la carte
    float fx = x, fy = y, fw = w, fh = h;
    if (fy < cly) { fh -= cly - fy; fy = cly; }
    if (fy + fh > cly + clh) fh = cly + clh - fy;
    (void)clx; (void)clw;

    // Nom + type
    Font *tf = sheet_title_font();
    Arena *ta = tf == &g_title_font ? &g_title_arena : &g_frame_arena;
    char nm[768];
    sheet_ellide(tf, nm, (int)sizeof(nm), g_name, cw);
    int n = font_emit_text(ta, tf, nm, cx, sy, COL(th->text), fx, fy, fw, fh);
    if (ta == &g_frame_arena) cnt += n;
    sy += tf->line_height + 2.0f * k;
    font_emit_text(&g_small_arena, &g_menu_font, g_type, cx, sy, COL(th->text_dim), fx, fy, fw, fh);
    sy += g_menu_font.line_height + 12.0f * k;

    // Attributs : libelles alignes, valeurs a la suite
    char szbuf[32], where[1024];
    if (g_is_dir) snprintf(szbuf, sizeof(szbuf), "\xE2\x80\x94");
    else          files_format_size(g_size, szbuf, sizeof(szbuf));
    snprintf(where, sizeof(where), "%s", g_path);
    { char *bs = strrchr(where, '\\');
      if (bs && bs > where && bs[-1] != ':') *bs = 0; else if (bs) bs[1] = 0; }
    const char *lab[3] = { tr(STR_COLH_SIZE), tr(STR_COL_MODIFIED), tr(STR_COL_LOCATION) };
    const char *val[3] = { szbuf, g_modified, where };
    float lw = 0.0f;
    for (int i = 0; i < 3; i++) { float t = font_text_width(&g_menu_font, lab[i]); if (t > lw) lw = t; }
    float vx = cx + lw + 16.0f * k, rh = sheet_row_h();
    for (int i = 0; i < 3; i++) {
        float ty = sy + (rh - g_menu_font.line_height) * 0.5f;
        font_emit_text(&g_small_arena, &g_menu_font, lab[i], cx, ty, COL(th->text_dim), fx, fy, fw, fh);
        char v[1024];
        sheet_ellide(&g_menu_font, v, (int)sizeof(v), val[i], cx + cw - vx);
        font_emit_text(&g_small_arena, &g_menu_font, v, vx, ty, COL(th->text), fx, fy, fw, fh);
        sy += rh;
    }
    sy += 12.0f * k;

    // Actions
    if (compact) {
        float isz = SHEET_BTN1, ow = cw - 2.0f * (isz + SHEET_GAP);
        if (sheet_button(th, cx, sy, ow, SHEET_BTN1, tr(STR_MENU_OPEN), 1, fx, fy, fw, fh, &cnt))
            { s_web_req = INSP_REQ_OPEN; g_dirty = 1; }
        if (sheet_icon_button(th, cx + ow + SHEET_GAP, sy, isz, 0xE71Bu, tr(STR_MENU_COPYPATH), "insp.copypath",
                              fx, fy, fw, fh, &cnt))
            { s_web_req = INSP_REQ_COPYPATH; g_dirty = 1; }
        if (sheet_icon_button(th, cx + ow + isz + 2.0f * SHEET_GAP, sy, isz, 0xE8ACu, tr(STR_MENU_RENAME), "insp.rename",
                              fx, fy, fw, fh, &cnt))
            { s_web_req = INSP_REQ_RENAME; g_dirty = 1; }
        return cnt;
    }
    if (sheet_button(th, cx, sy, cw, SHEET_BTN1, tr(STR_MENU_OPEN), 1, fx, fy, fw, fh, &cnt))
        { s_web_req = INSP_REQ_OPEN; g_dirty = 1; }
    sy += SHEET_BTN1 + SHEET_GAP;
    float hw = (cw - SHEET_GAP) * 0.5f;
    if (sheet_button(th, cx, sy, hw, SHEET_BTN2, tr(STR_MENU_COPYPATH), 0, fx, fy, fw, fh, &cnt))
        { s_web_req = INSP_REQ_COPYPATH; g_dirty = 1; }
    if (sheet_button(th, cx + hw + SHEET_GAP, sy, hw, SHEET_BTN2, tr(STR_MENU_RENAME), 0, fx, fy, fw, fh, &cnt))
        { s_web_req = INSP_REQ_RENAME; g_dirty = 1; }
    return cnt;
}

int inspector_build_emit(const Theme *th, int w, int h) {
    props_pump();   // des proprietes sont peut-etre arrivees depuis la frame precedente
    if (!g_open) return 0;
    // Image suivante d'une animation : posee ICI, avant que la pastille ecrive son numero. Posee
    // dans inspector_pump -- qui tourne apres la construction de l'interface, juste avant le
    // dessin -- l'ecran montrait l'image N+1 sous le numero N. Et sans redemander de frame : on
    // est deja dans une frame qui dessine (redemander doublait les rendus : 24 par seconde
    // mesures pour une animation a 12,5 images).
    anim_pump();
    video_pump();
    int cnt = 0;
    float fw = (float)w, fh = (float)h;
    float dpi = g_dpi_scale;
    float clx = g_ix, cly = g_iy, clw = g_iw, clh = g_ih;   // tout clippe a l'inspector

    // Fond + le separateur (fin trait au survol/drag, sinon discret).
    if (g_web_ui) {
        // Fond de la tranche (separateur compris), puis la carte : filet + panneau arrondis.
        float ux = g_dx < g_ox ? g_dx : g_ox, uy = g_dy < g_oy ? g_dy : g_oy;
        float ux2 = g_ox + g_ow, uy2 = g_oy + g_oh;
        cnt += push_rect(&g_frame_arena, ux, uy, ux2 - ux, uy2 - uy, COL(th->base), 0, 0, 0, fw, fh);
        float cr = 14.0f * dpi;
        cnt += push_rect_outlined(&g_frame_arena, g_ix, g_iy, g_iw, g_ih, th->separator, th->panel, cr, 0, 0, fw, fh);
    } else
    cnt += push_rect(&g_frame_arena, g_ix, g_iy, g_iw, g_ih, COL(th->panel), 8.0f, 0, 0, fw, fh);
    {
        int dh_hov = inspector_divider_at(g_mouse_x, g_mouse_y) != 0;
        Color dc = th->text_faint; dc.a = dh_hov ? 0.45f : 0.18f;
        float pad = 8.0f * dpi;
        if (g_side_right)
            cnt += push_rect(&g_frame_arena, g_dx + g_dw * 0.5f - 1.0f, g_dy + pad, 2.0f, g_dh - 2 * pad,
                             COL(dc), 1.0f, 0, 0, fw, fh);
        else
            cnt += push_rect(&g_frame_arena, g_dx + pad, g_dy + g_dh * 0.5f - 1.0f, g_dw - 2 * pad, 2.0f,
                             COL(dc), 1.0f, 0, 0, fw, fh);
    }

    // --- Barre du haut : [X] [auto|droite|bas]   [ajuste|1:1|rempli] [#|fond]  ...  nom > ---
    float bar_y = g_iy + 8.0f * dpi;
    float bsz   = 24.0f * dpi;          // hauteur d'un bouton (et cote des boutons isoles)
    // Cellule plus LARGE que haute : c'est ce qui aere la rangee. A cellule carree les
    // boutons se touchent, et un groupe de trois ressemble a un bloc plutot qu'a un choix.
    float bcw   = 32.0f * dpi;          // largeur d'une cellule DANS un groupe
    float x     = g_ix + 8.0f * dpi;
    // Limite droite de la rangee. Un groupe qui n'y tient pas ENTIER n'est ni dessine ni
    // cliquable, ni ceux d'apres : dans un apercu etroit (grande echelle), les boutons passaient
    // sous la pastille opaque du nom -- encore cliquables -- ou depassaient a cote de la carte.
    float xlim;
    if (g_sel_n > 1) xlim = g_ix + g_iw - 8.0f * dpi;
    else if (g_info == 0) {
        char nm0[768]; float chx0, nw0;
        name_pill(bsz, nm0, (int)sizeof(nm0), &chx0, &nw0);
        xlim = chx0 - nw0 - 10.0f - 8.0f * dpi;
    } else xlim = g_ix + g_iw - info_card_w(dpi) - 6.0f - 8.0f * dpi;
    int room = 1;

    // Croix : boite REDUITE en hauteur. toolbar_button dimensionne son glyphe a 65 % de la
    // hauteur recue -- a 24 px cela donnait une croix de 16, nettement plus grosse que le reste
    // de la rangee. A 20 px on retombe sur les ~13 px que la fonction vise.
    if (toolbar_button(th, x, bar_y + 2.0f, bsz, bsz - 4.0f, ICON_CLOSE, 1, clx, cly, clw, clh, &cnt))
        { inspector_close(); g_dirty = 1; }
    x += bsz + 10.0f * dpi;

    {   // groupe placement
        float gw = bcw * 3 + 8.0f * dpi;
        if (x - 4.0f * dpi + gw > xlim) room = 0;
    }
    if (room) {
        float gw = bcw * 3 + 8.0f * dpi;
        group_frame(th, x - 4.0f * dpi, bar_y - 2.0f * dpi, gw, bsz + 4.0f * dpi, clx, cly, clw, clh, &cnt);
        if (icon_button(th, x, bar_y, bcw, bsz, ICON_I_AUTO, g_mode == 0, clx, cly, clw, clh, &cnt))
            { g_mode = 0; g_dirty = 1; }
        x += bcw;
        if (icon_button(th, x, bar_y, bcw, bsz, ICON_I_RIGHT, g_mode == 1, clx, cly, clw, clh, &cnt))
            { g_mode = 1; g_dirty = 1; }
        x += bcw;
        if (icon_button(th, x, bar_y, bcw, bsz, ICON_I_BOTTOM, g_mode == 2, clx, cly, clw, clh, &cnt))
            { g_mode = 2; g_dirty = 1; }
        x += bcw + 16.0f * dpi;
    }

    if (room && g_sel_n > 1) {
        // Critere de tri du recapitulatif. Deux cellules EXCLUSIVES plutot qu'un bouton dont
        // le libelle bascule : un tel bouton ne dit jamais s'il annonce l'etat courant ou
        // l'action a venir. Meme forme que les groupes placement et zoom de cette rangee.
        const char *l0 = tr(STR_SEL_SORT_COUNT), *l1 = tr(STR_SEL_SORT_SIZE);
        float w0 = font_text_width(&g_menu_font, l0) + 18.0f * dpi;
        float w1 = font_text_width(&g_menu_font, l1) + 18.0f * dpi;
        if (x - 4.0f * dpi + w0 + w1 + 8.0f * dpi > xlim) room = 0;
    }
    if (room && g_sel_n > 1) {
        const char *l0 = tr(STR_SEL_SORT_COUNT), *l1 = tr(STR_SEL_SORT_SIZE);
        float w0 = font_text_width(&g_menu_font, l0) + 18.0f * dpi;
        float w1 = font_text_width(&g_menu_font, l1) + 18.0f * dpi;
        group_frame(th, x - 4.0f * dpi, bar_y - 2.0f * dpi, w0 + w1 + 8.0f * dpi, bsz + 4.0f * dpi, clx, cly, clw, clh, &cnt);
        if (text_button(th, x, bar_y, w0, bsz, l0, g_sel_sort == 0, &g_menu_font, clx, cly, clw, clh, &cnt))
            { g_sel_sort = 0; settings_mark_dirty(); g_dirty = 1; }
        x += w0;
        if (text_button(th, x, bar_y, w1, bsz, l1, g_sel_sort == 1, &g_menu_font, clx, cly, clw, clh, &cnt))
            { g_sel_sort = 1; settings_mark_dirty(); g_dirty = 1; }
        x += w1 + 16.0f * dpi;
    }

    if (room && g_tex && x - 4.0f * dpi + bcw * 3 + 8.0f * dpi > xlim) room = 0;
    if (room && g_tex) {   // groupe zoom + habillage : seulement pour les images decodees
        float gw = bcw * 3 + 8.0f * dpi;
        group_frame(th, x - 4.0f * dpi, bar_y - 2.0f * dpi, gw, bsz + 4.0f * dpi, clx, cly, clw, clh, &cnt);
        if (icon_button(th, x, bar_y, bcw, bsz, ICON_I_FIT, g_zoom_mode == 0, clx, cly, clw, clh, &cnt))
            { g_zoom_mode = 0; pan_reset(); g_dirty = 1; }
        x += bcw;
        if (text_button(th, x, bar_y, bcw, bsz, "1:1", g_zoom_mode == 1, &g_menu_font, clx, cly, clw, clh, &cnt))
            { g_zoom_mode = 1; pan_reset(); g_dirty = 1; }
        x += bcw;
        if (icon_button(th, x, bar_y, bcw, bsz, ICON_I_FILL, g_zoom_mode == 2, clx, cly, clw, clh, &cnt))
            { g_zoom_mode = 2; g_ext_capture = 1; pan_reset(); g_dirty = 1; }   // fige la taille "ajuste" courante
        x += bcw + 16.0f * dpi;

        if (x + bsz > xlim) room = 0;
        if (room && toggle_button(th, x, bar_y, bsz, bsz, 0, g_checker, clx, cly, clw, clh, &cnt))
            { g_checker = !g_checker; g_dirty = 1; }
        x += bsz + 6.0f * dpi;
        if (x + bsz > xlim) room = 0;
        if (room && toggle_button(th, x, bar_y, bsz, bsz, 1, g_dark_bg, clx, cly, clw, clh, &cnt))
            { g_dark_bg = !g_dark_bg; g_dirty = 1; }
        x += bsz + 6.0f * dpi;
        if (x + bcw > xlim) room = 0;
        // Grille : le bouton n'apparait qu'au zoom ou elle se dessinerait. Ailleurs, le cliquer
        // ne changerait rien a l'ecran. L'echelle est celle de la frame d'avant -- la mise en
        // page de celle-ci vient apres la barre.
        if (room && g_lay_scale * g_img_scale >= GRID_MIN_PX &&
            icon_button(th, x, bar_y, bcw, bsz, ICON_I_GRID, g_grid, clx, cly, clw, clh, &cnt))
            { g_grid = !g_grid; g_dirty = 1; }
    }

    // --- Zone d'affichage (sous la barre) ---
    float ax = g_ix + 8.0f * dpi;
    float ay = bar_y + bsz + 8.0f * dpi;
    float aw = g_iw - 16.0f * dpi;
    float ah = g_iy + g_ih - 8.0f * dpi - ay;
    // Version web : la FICHE de l'element sous l'apercu (inspecteur a droite) ou a sa droite
    // (inspecteur en bas). L'apercu garde le reste, dans une boite arrondie teintee. Pas la
    // place : pas de fiche -- l'apercu d'abord, la carte d'infos reste a un clic.
    int sheet = g_web_ui && g_sel_n <= 1 && g_path[0], sheet_compact = !g_side_right;
    float shx = 0.0f, shy = 0.0f, shw = 0.0f, shh = 0.0f;
    if (sheet) {
        float need = web_sheet_h(sheet_compact);
        if (g_side_right && ah - need >= 140.0f * dpi) {
            shx = ax; shw = aw; shh = need; ah -= need; shy = ay + ah;
        } else if (!g_side_right && ah >= need && aw - SHEET_W - 8.0f * dpi >= 220.0f * dpi) {
            shw = SHEET_W; aw -= shw + 8.0f * dpi; shx = ax + aw + 8.0f * dpi; shy = ay; shh = ah;
        } else sheet = 0;
    }
    s_float_r = sheet ? ax + aw - 6.0f * dpi : g_ix + g_iw - 6.0f;
    s_float_b = sheet ? ay + ah - 6.0f * dpi : g_iy + g_ih - 6.0f;
    if (g_web_ui && g_sel_n <= 1 && aw > 4 && ah > 4)
        cnt += push_rect(&g_frame_arena, ax, ay, aw, ah, COL(th->base), 13.0f * dpi, clx, cly, clw, clh);
    float zoom_pct = 0.0f;
    g_tx_w = 0.0f;   // zone texte invalide par defaut (re-posee si on affiche du texte)
    g_img_aw = 0.0f; // idem pour la zone image
    g_shown_w = 0.0f;
    g_vid_bar_w = g_vol_w = g_vol_zone_w = 0.0f;   // reposes par la pastille si elle est dessinee

    if (g_sel_n > 1) {
        cnt += draw_selection_summary(th, ax, ay, aw, ah, clx, cly, clw, clh);
    } else if (g_tex && g_img_w > 0 && g_img_h > 0 && aw > 4 && ah > 4) {
        g_img_ax = ax; g_img_ay = ay; g_img_aw = aw; g_img_ah = ah;
        // Habillage : damier de transparence (mode 5), ou fond uni clair/sombre.
        if (g_checker) {
            size_t save = g_frame_arena.pos;
            Shape *s = arena_push_struct(&g_frame_arena, Shape);
            memset(s, 0, sizeof(*s));
            s->x = ax; s->y = ay; s->w = aw; s->h = ah;
            s->r = th->panel.r; s->g = th->panel.g; s->b = th->panel.b; s->a = 1.0f;
            s->clip_x = clx; s->clip_y = cly; s->clip_w = clw; s->clip_h = clh;
            // Carreaux LARGES : a 8 px la trame etait si fine qu'elle grisaillait le fond au lieu
        // de se lire comme un damier. 16 px donne une trame calme, qui reste un decor.
        s->tex_u0 = s->tex_u1 = 16.0f * dpi;   // taille de case (constante : u0 == u1)
            s->use_texture = 5.0f;
            if (shape_clip_clamp(s)) cnt++; else arena_pop_to(&g_frame_arena, save);
        } else {
            Color bgc = g_dark_bg ? (Color){ 0.13f, 0.13f, 0.15f, 1.0f } : g_web_ui ? th->base : th->panel;
            cnt += push_rect(&g_frame_arena, ax, ay, aw, ah, COL(bgc), g_web_ui ? 13.0f * dpi : 4.0f,
                             clx, cly, clw, clh);
        }

        // Echelle selon le mode :
        //   ajuste (0)  : contenir ; une image plus petite que la zone n'est agrandie que d'un
        //                 facteur ENTIER (x2, x3...) -- l'image rapetisse avec la zone ;
        //   1:1 (1)     : un pixel du FICHIER pour un pixel d'ecran (centre). Sur une image
  //                 qu'on a reduite, cela demande d'agrandir la texture : l'image est donc
  //                 molle a ce zoom-la, mais elle est a la bonne echelle. La rendre nette
  //                 demande de decoder la region visible en resolution native -- autre
  //                 chantier ; mentir sur l'echelle en attendant serait pire ;
        //   etendre (2) : l'echelle est FIGEE a la valeur "ajuste" du moment du clic ->
        //                 cliquer ne change RIEN visuellement. Mais retrecir la zone ne
        //                 rapetisse plus l'image : le separateur la POUSSE devant lui, et
        //                 elle passe "au dechiqueteur" au bord oppose de la fenetre (sa
        //                 fin disparait progressivement ; re-elargir la fait ressortir).
        //                 La minimap voile la partie avalee.
        float fit = aw / (float)g_img_w;
        if (ah / (float)g_img_h < fit) fit = ah / (float)g_img_h;
        // Plus petite que la zone : agrandie du plus grand facteur ENTIER qui tient. Un sprite
        // de 16 x 16 s'affichait en timbre-poste au milieu d'un grand vide ; un facteur entier
        // donne a chaque pixel du fichier la meme taille a l'ecran (le shader le rend net), la ou
        // x2,5 en ferait des colonnes de deux et trois pixels. Entre 1 et 2, cela reste 1:1.
        // Facteur exprime en pixels de TEXTURE, volontairement : une image reduite (g_img_scale
        // < 1) n'est jamais plus petite que la zone, et n'est donc pas concernee.
        if (fit > 1.0f) fit = floorf(fit);
        if (g_zoom_mode == 2 && (g_ext_capture || g_ext_scale <= 0.0f)) {
            g_ext_scale = fit;               // fige la taille "ajuste" courante
            g_ext_capture = 0;
        }
        // `scale` est en pixels d'ecran par pixel de TEXTURE ; `g_img_scale` fait le pont vers
        // le fichier. Le mode 1:1 vise donc 1/g_img_scale, et le badge multiplie par g_img_scale.
        float one_to_one = (g_img_scale > 0.0f) ? 1.0f / g_img_scale : 1.0f;
        float scale = (g_zoom_mode == 1) ? one_to_one
                    : (g_zoom_mode == 2) ? g_ext_scale
                    : (g_zoom_mode == 3) ? g_free_spf * one_to_one
                    : fit;
        zoom_pct = scale * g_img_scale * 100.0f;

        float dw2 = (float)g_img_w * scale, dh2 = (float)g_img_h * scale;

        // Amplitude du deplacement : la moitie du debordement de chaque cote. Une image qui
        // tient dans sa zone n'est pas deplacable -- la recentrer serait le seul mouvement
        // possible, autant l'y laisser.
        g_pan_max_x = (dw2 > aw) ? (dw2 - aw) * 0.5f : 0.0f;
        g_pan_max_y = (dh2 > ah) ? (dh2 - ah) * 0.5f : 0.0f;
        if (g_pan_x >  g_pan_max_x) g_pan_x =  g_pan_max_x;
        if (g_pan_x < -g_pan_max_x) g_pan_x = -g_pan_max_x;
        if (g_pan_y >  g_pan_max_y) g_pan_y =  g_pan_max_y;
        if (g_pan_y < -g_pan_max_y) g_pan_y = -g_pan_max_y;

        float ix2, iy2;
        if (g_zoom_mode == 2 && g_side_right && dw2 > aw)
            ix2 = ax;                        // POUSSEE par le separateur : colle a lui,
        else                                 // dechiquetee au bord DROIT de la fenetre
            ix2 = ax + (aw - dw2) * 0.5f + g_pan_x;
        if (g_zoom_mode == 2 && !g_side_right && dh2 > ah)
            iy2 = ay;                        // poussee vers le bas, dechiquetee en bas
        else
            iy2 = ay + (ah - dh2) * 0.5f + g_pan_y;
        // Un pour un (texture, ou fichier via la tuile) ou facteur ENTIER : l'image doit tomber
        // sur des pixels entiers. A un demi-pixel pres, le filtrage etale chaque pixel sur deux :
        // un trait d'un pixel sortait en deux pixels gris. Le centrage (zone impaire) et l'ancrage
        // de la molette sous le curseur donnent tous deux des positions fractionnaires.
        if ((scale >= 1.0f && fabsf(scale - floorf(scale + 0.5f)) < 1e-3f) ||
            fabsf(scale * g_img_scale - 1.0f) < 1e-3f) {
            ix2 = floorf(ix2 + 0.5f);
            iy2 = floorf(iy2 + 0.5f);
        }

        {   // Zoomee, l'image deborde de sa zone : on intersecte pour ne garder que ce qui
            // se voit reellement -- une barre centree sur la partie hors ecran serait absurde.
            float sx0 = ix2 > ax ? ix2 : ax;
            float sy0 = iy2 > ay ? iy2 : ay;
            float sx1 = (ix2 + dw2 < ax + aw) ? (ix2 + dw2) : (ax + aw);
            float sy1 = (iy2 + dh2 < ay + ah) ? (iy2 + dh2) : (ay + ah);
            g_shown_x = sx0; g_shown_y = sy0;
            g_shown_w = (sx1 > sx0) ? (sx1 - sx0) : 0.0f;
            g_shown_h = (sy1 > sy0) ? (sy1 - sy0) : 0.0f;
        }
        g_lay_ix = ix2; g_lay_iy = iy2; g_lay_dw = dw2; g_lay_dh = dh2;
        g_lay_scale = scale; g_lay_fit = fit;

        // --- Tuile de detail ---------------------------------------------------------------
        // On ne la demande QUE si l'on agrandirait la texture reduite (scale > 1) : en dessous,
        // celle-ci a plus de pixels que l'ecran n'en montre, decoder plus serait du gaspillage.
        // spf = pixels d'ecran par pixel de FICHIER ; a 1:1 il vaut 1, et la tuile fait donc
        // exactement la taille de la zone visible.
        // Une texture qui porte deja tous les pixels du fichier (g_img_scale == 1) n'a rien a
        // gagner d'une tuile : la decoder a chaque cran de molette ne montrerait rien de plus.
        float spf = scale * g_img_scale;
        int   want_tile = (g_tex && scale > 1.001f && spf > 0.0f && g_img_scale < 0.999f &&
                           g_shown_w > 1.0f && g_shown_h > 1.0f);
        float tfx = 0, tfy = 0, tfw = 0, tfh = 0;
        if (want_tile) {
            tfx = (g_shown_x - ix2) / spf;
            tfy = (g_shown_y - iy2) / spf;
            tfw = g_shown_w / spf;
            tfh = g_shown_h / spf;
            tile_request(tfx, tfy, tfw, tfh);
        } else {
            tile_drop();
        }
        // La tuile ne sert que si elle couvre VRAIMENT ce qu'on regarde : pendant un
        // deplacement, celle d'avant decrit une autre region -- l'image reduite reprend la
        // main le temps que la nouvelle arrive. Mieux vaut un instant de flou qu'un instant
        // de mauvais cadrage.
        int use_tile = (want_tile && g_tile_ok && g_tile_tex &&
                        tfx >= g_tile_fx - 0.5f && tfy >= g_tile_fy - 0.5f &&
                        tfx + tfw <= g_tile_fx + g_tile_fw + 0.5f &&
                        tfy + tfh <= g_tile_fy + g_tile_fh + 0.5f);

        renderer_set_preview(use_tile ? g_tile_tex : g_tex);
        size_t save = g_frame_arena.pos;
        Shape *s = arena_push_struct(&g_frame_arena, Shape);
        memset(s, 0, sizeof(*s));
        if (use_tile) {
            // Posee exactement sur la region qu'elle decrit, a l'echelle 1 pixel pour 1 pixel.
            s->x = ix2 + g_tile_fx * spf; s->y = iy2 + g_tile_fy * spf;
            s->w = g_tile_fw * spf;       s->h = g_tile_fh * spf;
        } else {
            s->x = ix2; s->y = iy2; s->w = dw2; s->h = dh2;
        }
        s->r = 1.0f; s->g = 1.0f; s->b = 1.0f; s->a = 1.0f;
        s->clip_x = ax; s->clip_y = ay; s->clip_w = aw; s->clip_h = ah;   // clippe a la zone
        s->tex_u0 = 0.0f; s->tex_v0 = 0.0f; s->tex_u1 = 1.0f; s->tex_v1 = 1.0f;
        s->use_texture = 4.0f;
        // (shape_clip_clamp rogne le rect ET les UV : en mode "recouvrir", le debordement
        //  devient un vrai crop de la texture, pas un etirement.)
        if (shape_clip_clamp(s)) cnt++; else arena_pop_to(&g_frame_arena, save);

        // --- Grille des pixels du FICHIER (zoom fort, sur demande). Un trait par frontiere
        //     visible, cale sur le pixel d'ecran le plus proche : un trait a cheval sur deux
        //     pixels sortirait a demi-teinte et flou. Le nombre de traits est borne par la
        //     zone (au plus une colonne tous les GRID_MIN_PX pixels). ---
        if (g_grid && spf >= GRID_MIN_PX && g_shown_w > 0.0f && g_shown_h > 0.0f) {
            // Trait sombre sur une image claire, clair sur une image sombre : la grille doit
            // se lire sans devenir le sujet.
            Color gc = (g_img_luma > 0.5f) ? (Color){ 0.0f, 0.0f, 0.0f, 0.22f }
                                           : (Color){ 1.0f, 1.0f, 1.0f, 0.22f };
            int c0 = (int)ceilf((g_shown_x - ix2) / spf);
            int c1 = (int)floorf((g_shown_x + g_shown_w - ix2) / spf);
            for (int c = c0; c <= c1; c++) {
                float lx = floorf(ix2 + (float)c * spf + 0.5f);
                cnt += push_rect(&g_frame_arena, lx, g_shown_y, 1.0f, g_shown_h, COL(gc), 0,
                                 ax, ay, aw, ah);
            }
            int r0 = (int)ceilf((g_shown_y - iy2) / spf);
            int r1 = (int)floorf((g_shown_y + g_shown_h - iy2) / spf);
            for (int r = r0; r <= r1; r++) {
                float ly = floorf(iy2 + (float)r * spf + 0.5f);
                cnt += push_rect(&g_frame_arena, g_shown_x, ly, g_shown_w, 1.0f, COL(gc), 0,
                                 ax, ay, aw, ah);
            }
        }

        // --- Minimap (mode "recouvrir", seulement si une partie est reellement coupee) :
        //     l'image entiere en petit, la partie HORS CHAMP voilee, la partie visible
        //     encadree. Reapparait/disparait selon la place que laisse le separateur. ---
        if (g_zoom_mode == 2 && (dw2 > aw + 0.5f || dh2 > ah + 0.5f)) {
            float mw2 = 140.0f * dpi;
            float mh2 = mw2 * (float)g_img_h / (float)g_img_w;
            float mmax = 100.0f * dpi;
            if (mh2 > mmax) { mh2 = mmax; mw2 = mh2 * (float)g_img_w / (float)g_img_h; }
            float mx2 = ax + aw - mw2 - 10.0f * dpi;
            float my2 = ay + ah - mh2 - 34.0f * dpi;   // au-dessus du badge de %

            // L'image entiere (2e shape sur la meme texture de preview).
            save = g_frame_arena.pos;
            s = arena_push_struct(&g_frame_arena, Shape);
            memset(s, 0, sizeof(*s));
            s->x = mx2; s->y = my2; s->w = mw2; s->h = mh2;
            s->r = 1.0f; s->g = 1.0f; s->b = 1.0f; s->a = 1.0f;
            s->clip_x = ax; s->clip_y = ay; s->clip_w = aw; s->clip_h = ah;
            s->tex_u0 = 0.0f; s->tex_v0 = 0.0f; s->tex_u1 = 1.0f; s->tex_v1 = 1.0f;
            s->use_texture = 4.0f;
            if (shape_clip_clamp(s)) cnt++; else arena_pop_to(&g_frame_arena, save);

            // Fractions VISIBLES de l'image (0..1) : c'est la FIN de l'image qui est
            // avalee (droite pour un inspector a droite, bas pour un inspector en bas) --
            // le debut reste colle au separateur qui la pousse.
            float fx0 = 0.0f;
            float fx1 = (g_side_right && dw2 > aw)  ? aw / dw2 : 1.0f;
            float fy0 = 0.0f;
            float fy1 = (!g_side_right && dh2 > ah) ? ah / dh2 : 1.0f;

            // Voile sur les parties COUPEES (bandes gauche/droite/haut/bas).
            Color veil = th->panel; veil.a = 0.62f;
            if (fx0 > 0.001f)
                cnt += push_rect(&g_frame_arena, mx2, my2, mw2 * fx0, mh2, COL(veil), 0, ax, ay, aw, ah);
            if (fx1 < 0.999f)
                cnt += push_rect(&g_frame_arena, mx2 + mw2 * fx1, my2, mw2 * (1.0f - fx1), mh2, COL(veil), 0, ax, ay, aw, ah);
            if (fy0 > 0.001f)
                cnt += push_rect(&g_frame_arena, mx2 + mw2 * fx0, my2, mw2 * (fx1 - fx0), mh2 * fy0, COL(veil), 0, ax, ay, aw, ah);
            if (fy1 < 0.999f)
                cnt += push_rect(&g_frame_arena, mx2 + mw2 * fx0, my2 + mh2 * fy1, mw2 * (fx1 - fx0), mh2 * (1.0f - fy1), COL(veil), 0, ax, ay, aw, ah);

            // Cadre fin autour de la partie VISIBLE + lisere autour de la minimap.
            float vx = mx2 + mw2 * fx0, vy = my2 + mh2 * fy0;
            float vw2 = mw2 * (fx1 - fx0), vh2 = mh2 * (fy1 - fy0);
            Color acc = th->accent; acc.a = 0.95f;
            cnt += push_rect(&g_frame_arena, vx, vy, vw2, 1.5f, COL(acc), 0, ax, ay, aw, ah);
            cnt += push_rect(&g_frame_arena, vx, vy + vh2 - 1.5f, vw2, 1.5f, COL(acc), 0, ax, ay, aw, ah);
            cnt += push_rect(&g_frame_arena, vx, vy, 1.5f, vh2, COL(acc), 0, ax, ay, aw, ah);
            cnt += push_rect(&g_frame_arena, vx + vw2 - 1.5f, vy, 1.5f, vh2, COL(acc), 0, ax, ay, aw, ah);
            Color edge = th->text_faint; edge.a = 0.50f;
            cnt += push_rect(&g_frame_arena, mx2 - 1.0f, my2 - 1.0f, mw2 + 2.0f, 1.0f, COL(edge), 0, ax, ay, aw, ah);
            cnt += push_rect(&g_frame_arena, mx2 - 1.0f, my2 + mh2, mw2 + 2.0f, 1.0f, COL(edge), 0, ax, ay, aw, ah);
            cnt += push_rect(&g_frame_arena, mx2 - 1.0f, my2, 1.0f, mh2, COL(edge), 0, ax, ay, aw, ah);
            cnt += push_rect(&g_frame_arena, mx2 + mw2, my2, 1.0f, mh2, COL(edge), 0, ax, ay, aw, ah);
        }
    } else if (g_txt_active && aw > 4 && ah > 4) {
        // --- Apercu TEXTE : carte blanche, lignes en petite police, defilement a la
        //     molette, SELECTION a la souris (Ctrl+C copie -- pas d'edition). ---
        float pad = 10.0f * dpi;
        float lh  = g_menu_font.line_height + 4.0f * dpi;
        // Fichier texte : GOUTTIERE de numeros a gauche, large du plus grand numero (chiffres en
        // chasse fixe : ils s'alignent a droite colonne par colonne). Le texte commence apres.
        float gut = 0.0f;
        if (g_txt_code) {
            int digits = 1;
            for (int nl = g_txt_nlines; nl >= 10; nl /= 10) digits++;
            if (digits < 2) digits = 2;   // un fichier court n'a pas une gouttiere riquiqui
            gut = (float)digits * font_text_width_mono(&g_menu_font, "0") + 14.0f * dpi;
        }
        // A droite, la gouttiere de la barre de defilement prend la place de la marge -- reservee
        // EN PERMANENCE : la reserver seulement quand le texte deborde changerait la largeur de
        // coupe, donc la hauteur, donc le besoin de barre.
        g_tx_x = ax + pad + gut; g_tx_y = ay + pad;
        g_tx_w = aw - pad - gut - scroll_gutter(&SCROLL_CARD); g_tx_h = ah - 2.0f * pad;

        Color tb = th->text_faint; tb.a = 0.25f;
        cnt += push_rect_outlined(&g_frame_arena, ax, ay, aw, ah, tb, th->panel, 6.0f, clx, cly, clw, clh);

        // Word-wrap a la largeur COURANTE du cadre : recalcule si le separateur a bouge.
        if (g_wrap_w != g_tx_w || !g_wraps) wrap_rebuild(g_tx_w);

        // Ligne demandee : son premier segment au tiers du cadre, ce qui laisse lire ce qui
        // precede sans reculer ; puis une bande discrete tant que le fichier reste affiche.
        if (g_txt_goto > 0 && g_wraps) {
            int target = (g_txt_goto <= g_txt_nlines) ? g_txt_lines[g_txt_goto - 1] : g_txt_len;
            int wi = 0;
            while (wi < g_nwraps && g_wraps[wi].a < target) wi++;
            g_txt_scroll = (float)wi * lh - g_tx_h * 0.33f;
            g_txt_mark = g_txt_goto; g_txt_goto = 0;
        }
        int mark_a = -1, mark_b = -1;
        if (g_txt_mark > 0 && g_txt_mark <= g_txt_nlines) {
            mark_a = g_txt_lines[g_txt_mark - 1];
            mark_b = (g_txt_mark < g_txt_nlines) ? g_txt_lines[g_txt_mark] : g_txt_len + 1;
        }

        // Barre de defilement (style CARTE) : bornes, glisser, clic sur la piste. La selection de
        // texte (prise avant, dans WM_LBUTTONDOWN) reste a la zone de texte, la barre est a cote.
        scroll_layout(&g_txt_sv, &SCROLL_CARD, &g_txt_scroll, ax, g_tx_y, aw, g_tx_h, (float)g_nwraps * lh);
        scroll_input(&g_txt_sv, &SCROLL_CARD);
        cnt += scroll_draw(&g_frame_arena, th, &SCROLL_CARD, &g_txt_sv, 1.0f, clx, cly, clw, clh, NULL);

        int first = (int)(g_txt_scroll / lh);
        int nvis  = (int)(g_tx_h / lh) + 2;
        int lo = g_txt_sel_a < g_txt_sel_b ? g_txt_sel_a : g_txt_sel_b;
        int hi = g_txt_sel_a < g_txt_sel_b ? g_txt_sel_b : g_txt_sel_a;

        for (int li = first; li < first + nvis && li < g_nwraps; li++) {
            int ls = g_wraps[li].a;
            int le = g_wraps[li].b;
            float y = g_tx_y + (float)li * lh - g_txt_scroll;

            if (mark_a >= 0 && ls >= mark_a && ls < mark_b) {
                Color mc = th->accent; mc.a = 0.14f;
                cnt += push_rect(&g_frame_arena, g_tx_x - 4.0f * dpi, y, g_tx_w + 8.0f * dpi, lh,
                                 COL(mc), 2.0f, g_tx_x - 4.0f * dpi, g_tx_y, g_tx_w + 8.0f * dpi, g_tx_h);
            }

            char line[1024];
            int n = le - ls;
            if (n > (int)sizeof(line) - 1) n = (int)sizeof(line) - 1;
            memcpy(line, g_txt + ls, (size_t)n);
            line[n] = 0;

            // Surlignage de la portion selectionnee de CETTE ligne.
            if (hi > lo && hi > ls && lo <= le) {
                int s0 = lo > ls ? lo - ls : 0;
                int s1 = (hi < le ? hi : le) - ls;
                if (s0 > n) s0 = n;
                if (s1 > n) s1 = n;
                if (s1 >= s0) {
                    char tmp[1024];
                    memcpy(tmp, line, (size_t)s0); tmp[s0] = 0;
                    float x0 = txt_width(tmp);
                    memcpy(tmp, line, (size_t)s1); tmp[s1] = 0;
                    float x1 = txt_width(tmp);
                    if (hi > le && li + 1 < g_nwraps) x1 += 6.0f;   // continue plus loin : petit debord
                    Color selc = th->accent; selc.a = 0.22f;
                    cnt += push_rect(&g_frame_arena, g_tx_x + x0, y, x1 - x0, lh, COL(selc), 2.0f,
                                     g_tx_x, g_tx_y, g_tx_w, g_tx_h);
                }
            }
            txt_emit(line, g_tx_x, y + 2.0f * dpi, th->text, g_tx_x, g_tx_y, g_tx_w, g_tx_h);   // bande small : pas compte
            // Numero de la ligne du fichier, aligne a droite dans la gouttiere -- une seule fois
            // par ligne (pas sur la suite d'une ligne repliee). Discret : c'est un repere.
            if (gut > 0.0f && g_wraps[li].ln > 0) {
                char num[16];
                snprintf(num, sizeof(num), "%d", g_wraps[li].ln);
                float nw = font_text_width_mono(&g_menu_font, num);
                float gx = g_tx_x - gut;
                font_emit_text_mono(&g_small_arena, &g_menu_font, num, g_tx_x - 10.0f * dpi - nw, y + 2.0f * dpi,
                                    COL(th->text_faint), gx, g_tx_y, gut, g_tx_h);
            }
        }

        // Curseur I-beam au survol de la zone de texte.
        if (g_mouse_x >= g_tx_x && g_mouse_x < g_tx_x + g_tx_w &&
            g_mouse_y >= g_tx_y && g_mouse_y < g_tx_y + g_tx_h)
            g_hover_text = 1;
    } else if (g_path[0]) {
        // Pas une image : grande icone du fichier, centree.
        float isz = 96.0f * dpi;
        float u0, v0, u1, v1;
        icons_get_file(g_path, g_name, g_is_dir, 1, &u0, &v0, &u1, &v1);
        cnt += push_icon(&g_frame_arena, ax + (aw - isz) * 0.5f, ay + (ah - isz) * 0.42f, isz,
                         u0, v0, u1, v1, clx, cly, clw, clh);
        float nw = font_text_width(&g_font, g_name);
        cnt += font_emit_text(&g_frame_arena, &g_font, g_name,
                              ax + (aw - nw) * 0.5f, ay + (ah - isz) * 0.42f + isz + 10.0f * dpi,
                              COL(th->text), clx, cly, clw, clh);
        if (g_vid && g_vid_audio) {   // son sans pochette : la pastille de lecture, en bas
            g_img_ax = ax; g_img_ay = ay; g_img_aw = aw; g_img_ah = ah;
            cnt += media_pill(th, 0.0f, clx, cly, clw, clh);
        }
        if (g_vid_error) {   // video illisible : le dire, plutot qu'une icone muette
            const char *m = tr(STR_VID_UNSUPPORTED);
            float mw = font_text_width(&g_font, m);
            cnt += font_emit_text(&g_frame_arena, &g_font, m, ax + (aw - mw) * 0.5f,
                                  ay + (ah - isz) * 0.42f + isz + 16.0f * dpi + g_font.line_height,
                                  COL(th->text_dim), clx, cly, clw, clh);
        }
    }

    // --- Badge de zoom (bas-droite), images seulement + numero de page pour un PDF ---
    if (zoom_pct > 0.0f) {
        char z[16];
        snprintf(z, sizeof(z), "%d%%", (int)(zoom_pct + 0.5f));
        float zw = font_text_width(&g_menu_font, z) + 14.0f;
        float zh = g_menu_font.line_height + 8.0f;
        float zx = s_float_r - zw, zy = s_float_b - zh;
        Color zb = th->accent; zb.a = 0.90f;
        cnt += push_rect(&g_frame_arena, zx, zy, zw, zh, COL(zb), 4.0f, clx, cly, clw, clh);
        font_emit_text(&g_small_arena, &g_menu_font, z, zx + 7.0f, zy + 4.0f,
                       1.0f, 1.0f, 1.0f, 1.0f, clx, cly, clw, clh);   // bande small : pas compte

        // Rotation de la VUE : barre FIXE en bas du panneau, sur la meme ligne que le badge de
        // zoom. Elle n'est pas accrochee a l'image : une grande image passera dessous, une petite
        // la laissera sur le fond -- dans les deux cas elle est a la meme place, ce qui vaut mieux
        // qu'une barre qui se deplace avec le contenu.
        //
        // Centree sur la ZONE d'affichage, donc elle suit le redimensionnement du panneau.
        //
        // Le fond se decide sur ce qu'il y a DERRIERE la barre, pas sur l'image. Depuis qu'elle
        // est fixe, elle peut aussi bien reposer sur l'image que sur le damier : choisir d'apres
        // la seule luminance de l'image donnerait une pastille claire sur un damier clair.
        //
        // Images seulement : pour un PDF la place est prise par le numero de page, et les deux
        // ne coexistent jamais.
        //
        // Animation : lecture/pause, image precedente/suivante et numero d'image viennent DEVANT
        // les rotations, separes par un filet. Faute de place, le numero cede d'abord, puis les
        // rotations : la lecture est ce qu'on cherche en premier sur une image qui bouge.
        if (g_vid) cnt += media_pill(th, zw, clx, cly, clw, clh);
        if (g_tex && !g_vid && g_pdf_pages == 0 && (g_img_aw > 120.0f * dpi || g_anim)) {
            float ph2 = g_menu_font.line_height + 8.0f;   // meme hauteur que le badge de zoom
            float pd  = 2.0f * dpi;
            float bs  = ph2 - 2.0f * pd;
            float gp  = 2.0f * dpi;
            float rotw = bs * 2.0f + gp;                  // les deux rotations
            float playw = 0.0f, numw = 0.0f, sepw = 0.0f;
            char num[32] = "", widest[32] = "";
            if (g_anim) {
                playw = bs * 3.0f + gp * 2.0f;
                sepw  = 9.0f * dpi;
                snprintf(num, sizeof(num), "%d/%d", g_anim_idx + 1, g_anim_n);
                // Largeur FIXE, celle du numero le plus long : sans elle, la pastille
                // changerait de largeur (et les boutons de place) au passage de 9 a 10.
                snprintf(widest, sizeof(widest), "%d/%d", g_anim_n, g_anim_n);
                for (char *c = widest; *c; c++) if (*c >= '0' && *c <= '9') *c = '0';
                numw = font_text_width(&g_menu_font, widest) + 10.0f * dpi;
            }
            float avail = g_img_aw - 12.0f * dpi;
            int show_num = g_anim != NULL, show_rot = 1;
            if (g_anim && playw + numw + sepw + rotw + pd * 2.0f > avail) show_num = 0;
            if (g_anim && playw + sepw + rotw + pd * 2.0f > avail) show_rot = 0;
            float pw2 = pd * 2.0f + (g_anim ? playw + (show_num ? numw : 0.0f) : 0.0f)
                      + (show_rot ? (g_anim ? sepw : 0.0f) + rotw : 0.0f);
            float pxp = (float)(int)(g_img_ax + (g_img_aw - pw2) * 0.5f + 0.5f);
            float pyp = (float)(int)(s_float_b - ph2 + 0.5f);   // meme ligne que le badge

            float bcx = pxp + pw2 * 0.5f, bcy = pyp + ph2 * 0.5f;
            int   over_img = (g_shown_w > 0.0f &&
                              bcx >= g_shown_x && bcx < g_shown_x + g_shown_w &&
                              bcy >= g_shown_y && bcy < g_shown_y + g_shown_h);
            int   dark = over_img ? (g_img_luma < 0.5f) : g_dark_bg;
            Color pill = dark ? (Color){ 1.0f, 1.0f, 1.0f, 0.88f }
                              : (Color){ 0.0f, 0.0f, 0.0f, 0.96f };   // mesure : 0.75 rendait 162 sur
                                                                       // moyen : du blanc dessus
                                                                       // manquait de mordant
            Color icc  = dark ? (Color){ 0.11f, 0.11f, 0.12f, 1.0f }
                              : (Color){ 1.0f, 1.0f, 1.0f, 1.0f };
            cnt += push_rect(&g_frame_arena, pxp, pyp, pw2, ph2, COL(pill), ph2 * 0.5f,
                             clx, cly, clw, clh);
            float bx = pxp + pd;
            if (g_anim) {
                int playing = !g_anim_paused && !g_anim_over;
                if (float_button(bx, pyp + pd, bs, playing ? ICON_I_PAUSE : ICON_I_PLAY, icc,
                                 clx, cly, clw, clh, &cnt)) {
                    if (g_anim_over) { g_anim_over = 0; g_anim_turns = 0; g_anim_paused = 0; }
                    else g_anim_paused = !g_anim_paused;
                    g_anim_due = now_ms();   // reprise : l'image d'avance est deja prete
                    g_dirty = 1;
                }
                bx += bs + gp;
                // Pas a pas : met en pause et demande l'image voisine. Des clics rapproches
                // s'enchainent depuis la derniere DEMANDEE, pas depuis l'image encore affichee.
                for (int k = 0; k < 2; k++) {
                    if (float_button(bx, pyp + pd, bs, k ? ICON_I_NEXT : ICON_I_PREV, icc,
                                     clx, cly, clw, clh, &cnt) && g_anim_n > 0) {
                        int from = g_anim_want >= 0 ? g_anim_want : g_anim_idx;
                        int to = (from + (k ? 1 : g_anim_n - 1)) % g_anim_n;
                        g_anim_paused = 1;
                        g_anim_over = 0;
                        g_anim_want = to;
                        animimg_seek(g_anim, to);
                        g_dirty = 1;
                    }
                    bx += bs + (k ? 0.0f : gp);
                }
                if (show_num) {
                    float tw = font_text_width(&g_menu_font, num);
                    font_emit_text(&g_small_arena, &g_menu_font, num,
                                   (float)(int)(bx + (numw - tw) * 0.5f + 0.5f),
                                   pyp + (ph2 - g_menu_font.line_height) * 0.5f,
                                   icc.r, icc.g, icc.b, icc.a, clx, cly, clw, clh);   // bande small : pas compte
                    bx += numw;
                }
                if (show_rot) {
                    Color sc = icc; sc.a = 0.30f;
                    cnt += push_rect(&g_frame_arena, (float)(int)(bx + sepw * 0.5f), pyp + ph2 * 0.25f,
                                     1.0f, ph2 * 0.5f, COL(sc), 0.0f, clx, cly, clw, clh);
                    bx += sepw;
                }
            }
            if (show_rot) {
                if (float_button(bx, pyp + pd, bs, ICON_I_ROT_L, icc, clx, cly, clw, clh, &cnt))
                    inspector_rotate(-1);
                if (float_button(bx + bs + gp, pyp + pd, bs, ICON_I_ROT_R, icc, clx, cly, clw, clh, &cnt))
                    inspector_rotate(+1);
            }
        }

        if (g_pdf_pages > 0) {   // "Page x/N" (la molette tourne les pages)
            char pg[32];
            snprintf(pg, sizeof(pg), "Page %d/%d", g_pdf_page + 1, g_pdf_pages);
            float pw2 = font_text_width(&g_menu_font, pg) + 14.0f;
            float px2 = zx - pw2 - 6.0f;
            Color pb = th->text_faint; pb.a = 0.85f;
            cnt += push_rect(&g_frame_arena, px2, zy, pw2, zh, COL(pb), 4.0f, clx, cly, clw, clh);
            font_emit_text(&g_small_arena, &g_menu_font, pg, px2 + 7.0f, zy + 4.0f,
                           1.0f, 1.0f, 1.0f, 1.0f, clx, cly, clw, clh);   // bande small : pas compte
        }
    }

    if (sheet) cnt += draw_web_sheet(th, shx, shy, shw, shh, sheet_compact, clx, cly, clw, clh);

    // --- En-tete droit : nom + chevron (carte fermee), ou la carte d'infos ---
    // ⚠️ TOUT (fonds compris) est dessine dans la bande SMALL : le texte d'apercu .txt vit
    // dans cette bande, emis AVANT -- c'est le seul moyen de passer dessus avec un fond
    // OPAQUE (un fond de la bande principale serait recouvert par le texte d'apercu).
    if (g_sel_n > 1) {
        // Ni nom ni carte d'infos : les deux parlent d'UN fichier, et il n'y en a pas un.
        // Le compte est deja en tete du recapitulatif, inutile de le repeter ici.
    } else if (g_info == 0 && sheet) {
        // Version web : le nom est dans la fiche ; reste le bouton qui ouvre la carte d'infos.
        char nm[768]; float chx, nw;
        name_pill(bsz, nm, (int)sizeof(nm), &chx, &nw);
        if (sm_icon_button(th, &BTN_TOOLBAR, chx, bar_y, bsz, ICON_I_INFO, 0, clx, cly, clw, clh))
            { g_info = 1; g_dirty = 1; }
    } else if (g_info == 0) {
        char nm[768]; float chx, nw;
        name_pill(bsz, nm, (int)sizeof(nm), &chx, &nw);
        // pastille de fond opaque (lisible meme au-dessus du texte d'apercu)
        push_rect(&g_small_arena, chx - nw - 10.0f, bar_y, nw + 10.0f + bsz, bsz,
                  COL(th->panel), 6.0f, clx, cly, clw, clh);
        font_emit_text(&g_small_arena, &g_menu_font, nm, chx - nw - 4.0f,
                       bar_y + (bsz - g_menu_font.line_height) * 0.5f,
                       COL(th->text), clx, cly, clw, clh);
        if (sm_icon_button(th, &BTN_TOOLBAR, chx, bar_y, bsz, ICON_CHEVRON_RIGHT, 0, clx, cly, clw, clh))
            { g_info = 1; g_dirty = 1; }
    } else {
        // Carte d'infos flottante (haut-droite, par-dessus l'apercu).
        float cw2 = info_card_w(dpi);
        float rh  = g_menu_font.line_height + 7.0f * dpi;       // hauteur d'une ligne
        int   rows = (g_info == 1) ? 5 : 5 + g_meta_n;
        float hd  = rh + 6.0f;                                   // en-tete de la carte
        float ch2 = hd + (float)rows * rh + 10.0f;
        float maxh = g_ih - (bar_y - g_iy) - 16.0f;
        if (ch2 > maxh) ch2 = maxh;                              // clippe (pas de scroll v1)
        float cx2 = g_ix + g_iw - cw2 - 6.0f, cy2 = bar_y - 2.0f;

        push_card(&g_small_arena, th, &CARD_POPUP, cx2, cy2, cw2, ch2, th->panel, 1.0f, clx, cly, clw, clh);
        float icx = cx2 + 4.0f, icy = cy2 + 4.0f, icw = cw2 - 8.0f, ich = ch2 - 8.0f;   // clip carte

        // En-tete de la carte : nom + [plus/moins d'infos] + [chevron pour fermer].
        char nm[768];
        name_ellide(nm, sizeof(nm), g_name, icw - 2.0f * bsz - 16.0f);
        font_emit_text(&g_small_arena, &g_menu_font, nm, icx + 6.0f,
                       icy + (bsz - g_menu_font.line_height) * 0.5f,
                       COL(th->text), icx, icy, icw, ich);
        if (sm_icon_button(th, &BTN_CARD, icx + icw - 2.0f * bsz - 4.0f, icy, bsz, ICON_I_INFO, g_info == 2,
                           icx, icy, icw, ich)) {
            g_info = (g_info == 2) ? 1 : 2;
            if (g_info == 2 && !g_props_loaded && g_path[0]) {
                wchar_t wpath[1024];
                MultiByteToWideChar(CP_UTF8, 0, g_path, -1, wpath, 1024);
                request_props(wpath);
            }
            g_dirty = 1;
        }
        if (sm_icon_button(th, &BTN_CARD, icx + icw - bsz, icy, bsz, ICON_CHEVRON_DOWN, 0,
                           icx, icy, icw, ich))
            { g_info = 0; g_dirty = 1; }

        // Lignes.
        float ry = icy + hd;
        float rx = icx + 6.0f, rw = icw - 12.0f;
        // Les cinq memes lignes dans les deux niveaux : la carte ne change pas de langue en
        // s'agrandissant, et ces quatre-la nomment les memes attributs que les colonnes de la
        // liste -- meme chaine, donc meme mot pour la meme chose d'un bout a l'autre.
        {
            char szbuf[32];
            files_format_size(g_size, szbuf, sizeof(szbuf));
            info_row(th, rx, ry, rw, rh, tr(STR_INSP_PATH),         g_path,     icx, icy, icw, ich); ry += rh;
            info_row(th, rx, ry, rw, rh, tr(STR_COLH_TYPE),         g_type,     icx, icy, icw, ich); ry += rh;
            info_row(th, rx, ry, rw, rh, tr(STR_COLH_SIZE),         szbuf,      icx, icy, icw, ich); ry += rh;
            info_row(th, rx, ry, rw, rh, tr(STR_COLH_DATECREATED),  g_created,  icx, icy, icw, ich); ry += rh;
            info_row(th, rx, ry, rw, rh, tr(STR_COLH_DATEMODIFIED), g_modified, icx, icy, icw, ich); ry += rh;
        }
        // Puis ce que le shell sait en PLUS. Ces libelles-la viennent de Windows et suivent la
        // langue du SYSTEME : IPropertyDescription n'expose aucun moyen d'en demander une
        // autre. Ils resteront donc dans la langue de Windows, quelle que soit la notre.
        if (g_info == 2) {
            for (int i = 0; i < g_meta_n && ry + rh <= icy + ich; i++) {
                info_row(th, rx, ry, rw, rh, g_meta_label[i], g_meta_value[i], icx, icy, icw, ich);
                ry += rh;
            }
        }
    }

    return cnt;
}

// ============================== Texte : selection / molette ==============================

// Souris sur l'image affichee ? Sert au clic droit, qui doit y ouvrir le MEME menu que sur
// le fichier dans la liste. Volontairement limite a l'image : la zone de texte a deja son
// propre comportement (selection), et lui voler le clic droit serait une regression.
int inspector_image_at(int mx, int my) {
    return g_open && g_img_aw > 0.0f &&
           (float)mx >= g_img_ax && (float)mx < g_img_ax + g_img_aw &&
           (float)my >= g_img_ay && (float)my < g_img_ay + g_img_ah;
}

int inspector_text_at(int mx, int my) {
    return g_open && g_txt_active && g_tx_w > 0.0f &&
           (float)mx >= g_tx_x && (float)mx < g_tx_x + g_tx_w &&
           (float)my >= g_tx_y && (float)my < g_tx_y + g_tx_h;
}

// Offset d'OCTET (global dans g_txt) le plus proche du point (mx,my). Marche caractere
// par caractere en sommant les avances (notre rendu n'a pas de kerning : la somme des
// avances par caractere == la largeur du prefixe).
static int text_offset_at(int mx, int my) {
    if (!g_txt_active || g_nwraps == 0) return 0;
    float lh = g_menu_font.line_height + 4.0f * g_dpi_scale;
    int li = (int)(((float)my - g_tx_y + g_txt_scroll) / lh);
    if (li < 0) li = 0;
    if (li >= g_nwraps) return g_txt_len;
    int ls = g_wraps[li].a;
    int le = g_wraps[li].b;

    float x = (float)mx - g_tx_x;
    if (x <= 0.0f) return ls;
    int   off = ls;
    float pen = 0.0f;
    while (off < le) {
        int nx = ((unsigned char)g_txt[off] < 0x80) ? off + 1 : utf8_next(g_txt, off);
        if (nx <= off) break;
        float adv = char_advance(g_txt, off, nx);
        if (x < pen + adv * 0.5f) return off;   // clic dans la 1re moitie du caractere
        pen += adv;
        off = nx;
    }
    return le;
}

void inspector_text_down(int mx, int my) {
    g_txt_sel_a = g_txt_sel_b = text_offset_at(mx, my);
}

void inspector_text_move(int mx, int my) {
    g_txt_sel_b = text_offset_at(mx, my);
}

int inspector_has_selection(void) {
    return g_open && g_txt_active && g_txt_sel_a != g_txt_sel_b;
}

void inspector_copy_selection(void *hwnd) {
    if (!inspector_has_selection()) return;
    int lo = g_txt_sel_a < g_txt_sel_b ? g_txt_sel_a : g_txt_sel_b;
    int hi = g_txt_sel_a < g_txt_sel_b ? g_txt_sel_b : g_txt_sel_a;
    if (hi > g_txt_len) hi = g_txt_len;
    char *buf = (char *)malloc((size_t)(hi - lo) + 1);
    if (!buf) return;
    memcpy(buf, g_txt + lo, (size_t)(hi - lo));
    buf[hi - lo] = 0;
    fileops_copy_text(buf, (HWND)hwnd);
    free(buf);
}

// Zoom libre a la molette, ancre sous le curseur : le point de l'image qu'on vise reste sous
// la souris, c'est ce qui permet d'aller chercher un detail en quelques crans.
//   - trois crans doublent l'echelle (une souris a crans comme un pave tactile, qui envoie des
//     fractions de cran, avancent ainsi au meme rythme) ;
//   - franchir 1:1 s'y arrete : c'est l'echelle ou l'on juge une image, on ne doit pas la
//     sauter ;
//   - en reculant jusqu'a la taille ajustee, on retombe sur le mode "ajuster", qui suit de
//     nouveau la zone ;
//   - on borne a l'echelle ou il reste 8 pixels du fichier sur le petit cote de la zone :
//     au-dela, on ne regarde plus une image mais un aplat.
static void zoom_wheel(float mx, float my, int delta) {
    if (g_lay_scale <= 0.0f || g_img_scale <= 0.0f || g_lay_dw <= 0.0f || g_lay_dh <= 0.0f)
        return;
    float s0 = g_lay_scale * g_img_scale;                  // ecran par pixel de FICHIER
    float s1 = s0 * powf(2.0f, (float)delta / (120.0f * 3.0f));
    if ((s0 < 0.999f && s1 > 1.001f) || (s0 > 1.001f && s1 < 0.999f)) s1 = 1.0f;
    float side = (g_img_aw < g_img_ah) ? g_img_aw : g_img_ah;
    float smax = side / 8.0f;
    if (smax < 1.0f) smax = 1.0f;
    if (s1 > smax) s1 = (s0 > smax) ? s0 : smax;
    if (g_lay_fit > 1.0f) {
        // Petite image que "ajuster" agrandit deja : la molette peut redescendre jusqu'au 1:1.
        // Revenir a "ajuster" en passant sous son echelle la ferait au contraire REGROSSIR.
        if (s1 < 1.0f) s1 = 1.0f;
        if (fabsf(s1 - s0) < 1e-4f) return;
    } else if (s1 <= g_lay_fit * g_img_scale * 1.001f) {
        if (g_zoom_mode != 0) { g_zoom_mode = 0; pan_reset(); }
        return;
    }
    if (g_zoom_mode != 3) g_zoom_prev = g_zoom_mode;

    // Fraction de l'image sous le curseur (bornee : hors de l'image, on ancre sur son bord).
    float u = (mx - g_lay_ix) / g_lay_dw, v = (my - g_lay_iy) / g_lay_dh;
    if (u < 0.0f) u = 0.0f;
    if (u > 1.0f) u = 1.0f;
    if (v < 0.0f) v = 0.0f;
    if (v > 1.0f) v = 1.0f;
    float k  = s1 / s0;
    float dw = g_lay_dw * k, dh = g_lay_dh * k;
    // Position voulue -> deplacement, dans la formule de la mise en page (image centree + pan).
    // Le bornage se fait la-bas : une image qui tient dans sa zone y est recentree.
    g_pan_x = (mx - u * dw) - g_img_ax - (g_img_aw - dw) * 0.5f;
    g_pan_y = (my - v * dh) - g_img_ay - (g_img_ah - dh) * 0.5f;
    // Molette pendant une prise : la prise repart d'ici, sinon le prochain mouvement de souris
    // ramenerait l'image a l'ancien deplacement.
    g_pan_grab_x = mx; g_pan_grab_y = my;
    g_pan_from_x = g_pan_x; g_pan_from_y = g_pan_y;
    g_free_spf  = s1;
    g_zoom_mode = 3;
}

int inspector_wheel(int mx, int my, int delta) {
    if (!g_open) return 0;
    if ((float)mx < g_ix || (float)mx >= g_ix + g_iw ||
        (float)my < g_iy || (float)my >= g_iy + g_ih) return 0;
    // Molette sur le haut-parleur ou le curseur de volume : le volume, par crans de 5.
    if (g_vid && g_vol_zone_w > 0.0f &&
        (float)mx >= g_vol_zone_x && (float)mx < g_vol_zone_x + g_vol_zone_w &&
        (float)my >= g_vid_bar_y && (float)my < g_vid_bar_y + g_vid_bar_h) {
        media_set_volume(g_video_volume + (delta > 0 ? 5 : -5));
        return 1;
    }
    if (g_txt_active) {   // texte : defilement (borne au rendu)
        float lh = g_menu_font.line_height + 4.0f * g_dpi_scale;
        scroll_wheel(&g_txt_sv, delta, lh * 3.0f);
        return 1;
    }
    if (g_pdf_pages > 1) {   // PDF : la molette TOURNE LES PAGES
        int np = g_pdf_page + (delta < 0 ? 1 : -1);
        if (np >= 0 && np < g_pdf_pages && np != g_pdf_page) {
            wchar_t wpath[1024];
            MultiByteToWideChar(CP_UTF8, 0, g_path, -1, wpath, 1024);
            load_pdf_page(wpath, np);
        }
        return 1;
    }
    if (g_tex && g_img_aw > 0.0f &&
        (float)mx >= g_img_ax && (float)mx < g_img_ax + g_img_aw &&
        (float)my >= g_img_ay && (float)my < g_img_ay + g_img_ah)
        zoom_wheel((float)mx, (float)my, delta);
    return g_tex != 0;   // image : consommee (sinon la liste defilerait derriere)
}
