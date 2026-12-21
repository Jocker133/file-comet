#ifndef FONT_H
#define FONT_H

#include "arena.h"
#include "renderer.h"    // Shape + handles de texture (aucune dependance API graphique ici)

// font.c est compile en C++ (DirectWrite n'a pas d'en-tete C propre) mais expose une
// API C : les declarations sont en linkage C pour que main.c (et co, en C) les appellent.
#ifdef __cplusplus
extern "C" {
#endif

// Un glyphe : ou il est dans l'atlas (UV) + comment le poser (metriques).
typedef struct Glyph {
    float u0, v0, u1, v1;     // coords dans l'atlas (0..1)
    float w, h;               // taille du bitmap du glyphe, en pixels
    float offset_x, offset_y; // decalage depuis le curseur (haut-gauche du glyphe)
    float advance;            // de combien avancer le curseur apres ce glyphe
    int   color;              // 0 = gris (teinte par la couleur du texte) ; 1 = COULEUR (emoji,
                              // couleurs dans l'atlas) ; 2 = SOUS-PIXEL (ClearType, une couverture par canal)
} Glyph;

#define FONT_MAX_GLYPHS 4096
// Cases de la table des codepoints hors BMP (emoji...). Puissance de 2 (masque de hachage).
// 512 pour quelques dizaines d'emoji distincts a l'ecran : taux de remplissage tres bas,
// donc sondage court. Au-dela l'atlas se vide de toute facon (FONT_MAX_GLYPHS).
#define FONT_ASTRAL_SLOTS 512
// Cases du cache de la voie SHAPING, cle (police, index de glyphe). Puissance de 2.
#define FONT_SHAPED_SLOTS 2048
// Polices de la voie shaping : la case 0 est la police de texte, les autres viennent du repli
// (thai, devanagari, emoji...). Pleine, on repart a zero (rare : une police par ecriture).
#define FONT_RUN_FACES 16

typedef struct Font {
    // BANDE de rendu de cette police : l'arene dessinee avec SON atlas. Un glyphe pousse dans
    // une autre bande sortirait avec les UV d'un autre atlas -- un caractere au hasard. Les
    // emissions y rangent donc d'office ce qu'on leur donne (cf. font_band_report). NULL :
    // l'appelant decide. Remise a zero par font_init : a reposer apres chaque (re)creation.
    Arena *band;
    unsigned int atlas_tex;   // texture GPU de l'atlas (handle opaque du renderer)
    int    atlas_w, atlas_h;
    float  ascent;            // hauteur au-dessus de la baseline
    float  line_height;       // hauteur d'une ligne

    // Etat DirectWrite garde vivant pour rasteriser a la demande (pointeurs COM opaques,
    // castes dans font.c -- evite de faire fuiter dwrite.h dans tout le projet).
    void  *dw_factory;        // IDWriteFactory*
    void  *dw_rt;             // IDWriteBitmapRenderTarget* (DIB ou DWrite rasterise)
    void  *dw_params;         // IDWriteRenderingParams* du texte (gamma / contraste / ClearType)
    void  *dw_params_gray;    // idem, toujours en niveaux de gris : icones (reduites a l'emission)
                              // et calques d'emoji (composes en couleur)
    void  *dw_face;           // IDWriteFontFace* (texte)
    void  *dw_analyzer;       // IDWriteTextAnalyzer* (shaping des ecritures complexes), cree a la demande
    float  em_size;           // taille de la police en pixels (= DIP, 1 DIP = 1 px)
    int    measuring;         // DWRITE_MEASURING_MODE utilise pour DrawGlyphRun (selon crisp)

    // Police d'ICONES vectorielles (Segoe Fluent Icons / MDL2 Assets) : 2e face, petit
    // cache dedie (codepoints PUA peu nombreux). Sert pour les fleches de nav, chevrons...
    void  *dw_icon_face;      // IDWriteFontFace* (icones), NULL si aucune police d'icones
    float  icon_em;           // taille de rasterisation des icones (px)
    Glyph  icon_glyphs[32];
    unsigned int icon_cps[32];
    int    icon_count;

    // Police EMOJI (repli) : les emoji ne sont pas dans la police de texte. Quand celle-ci
    // renvoie .notdef pour un codepoint, on re-tente sur cette face. NULL si absente.
    void  *dw_emoji_face;     // IDWriteFontFace* (emoji), NULL si aucune police d'emoji

    // REPLI SYSTEME : un caractere qu'aucune de nos faces n'a (ideogrammes, hangul, kana...)
    // est demande au repli de police de Windows, qui choisit la police qui le couvre. Les faces
    // ainsi trouvees sont gardees et essayees d'abord pour les caracteres suivants.
    void  *dw_fallback;       // IDWriteFontFallback*, NULL avant Windows 8.1
    void  *fb_faces[8];       // IDWriteFontFace* deja trouvees par le repli
    int    fb_count;
    wchar_t family[64];       // famille de texte : base du repli (meme style si possible)

    // Police a CHASSE FIXE : une face de plus dans le MEME atlas, a la meme taille, pour le
    // texte qu'on lit en colonnes -- extraits de code, apercu d'un fichier. Une police a part
    // (avec son atlas) aurait coute une passe de rendu de plus ; une face de plus ne coute que
    // sa table. NULL si aucune n'est installee : les emissions "mono" retombent sur le texte.
    void  *dw_mono_face;      // IDWriteFontFace* (chasse fixe)
    int    mono_lookup[0x10000];           // codepoint (BMP) -> index dans glyphs, face fixe

    int    pen_x, pen_y, row_h;            // packing courant dans l'atlas
    int    lookup[0x10000];                // codepoint (BMP) -> index dans glyphs (-1 = absent)
    // Codepoints HORS BMP (emoji, ecritures rares) : une table plate de 1,1 M d'entrees serait
    // absurde pour une poignee de caracteres. Petite table de hachage a adressage ouvert
    // (sondage lineaire), cle = codepoint (0 = case libre), valeur = index dans glyphs.
    unsigned int astral_key[FONT_ASTRAL_SLOTS];
    int          astral_val[FONT_ASTRAL_SLOTS];
    // 2e table pour la voie SHAPING : la, on ne connait plus le codepoint, seulement
    // l'INDEX DE GLYPHE choisi par le shaper (formes contextuelles arabes, ligatures...), et la
    // POLICE qui le porte (un nom thai melange la police de texte et celle du thai). Hachage a
    // adressage ouvert, cle = ((case de police + 1) << 16) | index (0 = case libre).
    unsigned int shaped_key[FONT_SHAPED_SLOTS];
    int          shaped_val[FONT_SHAPED_SLOTS];
    void  *run_faces[FONT_RUN_FACES];      // IDWriteFontFace* ; [0] = dw_face (non possedee)
    int    run_face_count;
    void  *shape_cache;                    // chaines deja shapees (font.cpp), cree a la demande
    Glyph  glyphs[FONT_MAX_GLYPHS];
    int    glyph_count;
    unsigned flushes;                   // fois ou l'atlas a ete vide : des coordonnees gardees d'avant ne valent plus

    // 1 si l'atlas a ete VIDE pendant cette frame (plein -> flush + repack a la demande).
    // Les shapes emises avant le flush referencent des UV perimees : la boucle de rendu
    // consulte ce drapeau apres la construction et redessine une frame propre.
    int    flushed;
} Font;

// Longueur max d'un nom de famille de police (UTF-8), terminateur compris.
#define FONT_FAMILY_MAX 64

// Liste les familles de polices INSTALLEES, triees par nom, dans `out` (au plus `cap`).
// Renvoie le nombre ecrit. Les familles dont le nom ne tient pas sont ignorees.
// Sert au selecteur de police des reglages ; independante de toute police deja construite.
int font_list_families(char out[][FONT_FAMILY_MAX], int cap);

// ClearType (lissage SOUS-PIXEL) : reglage global, lu par font_init -- a poser AVANT de
// (re)construire les polices. 0 par defaut : niveaux de gris.
void font_set_cleartype(int on);

// Construit la police (atlas vide ; les glyphes sont rasterises a la demande). `crisp` = 1
// -> rendu accroche a la grille de pixels (GDI_CLASSIC), recommande pour le PETIT texte UI
// (hampes nettes, pas "effacees") ; 0 -> rendu naturel/lisse (ideal a 14 px et plus).
void font_init(Font *f, const char *face_name, int pixel_height, int crisp);
// La meme, en choisissant la GRAISSE (poids DirectWrite : 600 = semi-gras ; 0 = celle du texte)
// et le cote de l'ATLAS en pixels (0 = selon la taille). Pour une police de TITRES : peu de
// glyphes a l'ecran, un petit atlas suffit -- s'il deborde, il se vide et se remplit a la demande.
void font_init_ex(Font *f, const char *face_name, int pixel_height, int crisp, int weight, int atlas);

// Libere tout ce que font_init a cree (objets DirectWrite + texture GL de l'atlas).
// Permet de RE-CREER la police a une autre taille (changement de DPI) sans fuite.
void font_shutdown(Font *f);

// Emet une Shape texturee par glyphe de `str` (UTF-8) dans l'arene. y_top = haut de ligne.
// Renvoie le nombre de Shapes ajoutees. Rasterise les glyphes manquants au passage.
int font_emit_text(Arena *arena, Font *f, const char *str,
                   float x, float y_top,
                   float r, float g, float b, float a,
                   float clip_x, float clip_y, float clip_w, float clip_h);

// Largeur en pixels qu'occuperait `str` (UTF-8).
float font_text_width(Font *f, const char *str);

// Les memes, en CHASSE FIXE (cf. dw_mono_face). Pas de shaping : c'est du texte qu'on lit en
// colonnes, pas une ecriture complexe ; un caractere absent de la face fixe prend son glyphe de
// texte. Meme baseline et meme hauteur de ligne que le texte : les deux se melangent sur une ligne.
int   font_emit_text_mono(Arena *arena, Font *f, const char *str,
                          float x, float y_top,
                          float r, float g, float b, float a,
                          float clip_x, float clip_y, float clip_w, float clip_h);
float font_text_width_mono(Font *f, const char *str);

// 1 si `str` contient une ecriture COMPLEXE (arabe, hebreu, indiennes, thai...) ou des controles
// bidi : un texte que seule la voie shapee (font_emit_text) sait dessiner -- l'emission "mono",
// sans shaping, en casserait les formes liees et le sens d'ecriture.
int   font_needs_shaping(const char *str);

// Dessine une ICONE vectorielle (codepoint de la police d'icones) CENTREE dans la boite
// (bx,by,bw,bh), teintee par (r,g,b,a). Renvoie le nb de Shapes ajoutees (0 si l'icone
// n'existe pas / pas de police d'icones). Rasterise + atlas a la demande.
int font_emit_icon(Arena *arena, Font *f, unsigned int cp,
                   float bx, float by, float bw, float bh,
                   float r, float g, float b, float a,
                   float clip_x, float clip_y, float clip_w, float clip_h);

// Comme font_emit_icon, mais REDUIT le glyphe pour que sa plus grande dimension fasse au
// plus `target` pixels (jamais d'agrandissement), puis le centre dans la boite. Sert aux
// petites icones (cases a cocher, croix de fermeture) que la taille fixe rendrait trop grosses.
int font_emit_icon_sized(Arena *arena, Font *f, unsigned int cp,
                   float bx, float by, float bw, float bh, float target,
                   float r, float g, float b, float a,
                   float clip_x, float clip_y, float clip_w, float clip_h);

// Appele quand une emission recoit une arene qui n'est pas la bande de sa police (le glyphe est
// range dans la bonne). `caller` = adresse de retour de l'appel fautif, pour le retrouver.
extern void (*font_band_report)(const Font *f, const Arena *got, const void *caller);

#ifdef __cplusplus
}   // extern "C"
#endif

#endif // FONT_H
