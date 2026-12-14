#ifndef RENDERER_H
#define RENDERER_H

// ============================ Frontiere du MOTEUR DE RENDU ============================
// Cette API est la SEULE chose que le reste de l'app connait du GPU. Tout passe par des
// Shapes (rectangles instancies) et des handles de texture opaques. Le backend (OpenGL
// hier, Direct3D 11 aujourd'hui) vit derriere ; le porter = reimplementer CE fichier.

// Inclus aussi par du C++ (font.cpp) : linkage C explicite.
#ifdef __cplusplus
extern "C" {
#endif

// Une Shape = un rectangle colore, l'unite de base du rendu.
typedef struct Shape {
    float x, y, w, h;                     // rectangle en pixels (origine haut-gauche)
    float r, g, b, a;                     // couleur, composantes 0..1
    // Rayon de chaque coin INDEPENDAMMENT (0 = coin droit). Ordre : haut-gauche, haut-droit,
    // bas-droit, bas-gauche. Permet p.ex. un onglet arrondi en haut, droit en bas.
    float radius_tl, radius_tr, radius_br, radius_bl;
    float clip_x, clip_y, clip_w, clip_h; // rect de decoupe : pixels hors zone = jetes
    float tex_u0, tex_v0, tex_u1, tex_v1; // coords dans l'atlas (texte ou icone)
    // 0 = rect plein ; 1 = glyphe (atlas de la police, .a = couverture, teinte par la couleur) ;
    // 2 = icone (atlas RGBA) ;
    // 3 = ombre portee (halo SDF, flou dans tex_u0) ; 4 = image de PREVIEW (texture t2, pleine) ;
    // 5 = damier de transparence (procedural ; taille de case dans tex_u0, 2 nuances de la couleur) ;
    // 6 = SEGMENT antialise : P0 dans (radius_tl,radius_tr), P1 dans (radius_br,radius_bl) en px
    //     ecran ; demi-epaisseur dans tex_u0 (== tex_u1 -> constante sous interpolation) ; x/y/w/h = bbox ;
    // 7 = contour de rect arrondi ; 8 = miniature (atlas t3) : bornes UV de la vignette dans
    //     (radius_tl,radius_tr)-(radius_br,radius_bl), cf. push_thumb ;
    // 9 = glyphe COULEUR (emoji) : couleurs prises dans l'atlas de la police (premultipliees,
    //     sRGB), l'alpha de la shape ne module que la transparence ;
    // 10 = glyphe SOUS-PIXEL (ClearType) : une couverture par canal (.rgb de l'atlas), melangee
    //     canal par canal (melange a deux sources, cf. les backends).
    float use_texture;
} Shape;

// --- Cycle de vie / presentation (le renderer POSSEDE le device et la presentation) ---

// Lance en ARRIERE-PLAN ce que la creation du renderer peut faire SANS la fenetre. A appeler le
// plus tot possible : le cout ainsi mis en parallele est du temps que le demarrage payait seul.
// Facultatif -- renderer_create marche sans, il fait alors le travail lui-meme.
void renderer_prewarm(void);

// 1 si les melanges alpha se calculent en espace LINEAIRE (cible sRGB, gamma-correct), 0 s'ils se
// font directement sur les valeurs sRGB. Un meme alpha n'attenue donc pas autant a l'oeil d'un
// backend a l'autre : qui vise une attenuation PERCUE precise doit compenser (cf. le voile des
// panneaux inactifs).
int renderer_blends_linear(void);

// Cree le device GPU + la chaine de presentation sur la fenetre. Renvoie 1 si OK.
// `hwnd` est un HWND (void* pour ne pas trainer windows.h ici).
int  renderer_create(void *hwnd);

// Cause du dernier renderer_create rate : etape atteinte + code du systeme, en clair. "" si le
// dernier appel a reussi. Un echec ici laisse l'application SANS fenetre : c'est le seul moment
// ou l'on ne peut RIEN afficher soi-meme, donc le seul ou taire la raison la rend introuvable.
const char *renderer_last_error(void);

// La fenetre a change de taille (WM_SIZE) : redimensionne les buffers de presentation.
void renderer_resize(int w, int h);

// Debut de frame : viewport + efface l'ecran a la couleur donnee.
void renderer_begin(int w, int h, float r, float g, float b, float a);

// Fin de frame : presente l'image (vsync gere par le backend).
void renderer_present(void);

// 1 si le device GPU a ete PERDU au dernier Present (veille/hibernation, reset du driver) :
// il faut TOUT recreer (renderer_destroy + renderer_create + re-upload des atlas).
int  renderer_device_lost(void);

// TEST SEULEMENT (argument --simulate-gpu-loss) : fait croire au renderer que le prochain
// Present (where = 1) ou le prochain ResizeBuffers (where = 2) a perdu le device, pour exercer
// la recreation complete sans toucher au vrai GPU ni au pilote -- rien hors de ce processus.
void renderer_simulate_loss(int where);

// 1 si l'ecran SCANNE NOTRE IMAGE DIRECTEMENT, sans passer par la composition du bureau --
// ce que Windows fait pour une fenetre qui couvre l'ecran (maximisee). Dans ce mode, un ecran a
// rafraichissement variable (G-Sync, FreeSync) se cale sur NOS Present ; une application qui ne
// redessine qu'a la demande le fait tomber a quelques hertz, souris comprise. L'appelant doit
// alors continuer a presenter a cadence fixe (renderer_present_repeat). -1 tant que ce n'est
// pas su : la reponse ne vient qu'apres une composition, et une fenetre qu'on vient de
// maximiser n'a presente qu'une image -- il faut alors representer a faible cadence pour que
// la reponse arrive. 0 = compose par le bureau, rien a faire. Toujours 0 en GL.
int  renderer_direct_scanout(void);
// Represente la DERNIERE image telle quelle, sans rien redessiner (une copie GPU). 1 si une
// image etait gardee ; 0 sinon, et il faut alors rendre une vraie frame.
int  renderer_present_repeat(void);
// Garder une copie de chaque image MEME en composition par le bureau (1), pour pouvoir la
// representer : c'est le cas d'un pilote qui cale l'ecran sur une fenetre ordinaire (G-Sync
// "fenetre"). 0 = seulement en scan direct, comme par defaut. Sans effet en GL.
void renderer_keep_frames(int on);
// Temps (ms) entre deux balayages de l'ecran qui porte la fenetre, MESURE en les attendant
// (bloque le temps de deux balayages). C'est ce qui dit si un ecran a rafraichissement
// variable s'est cale sur nous : au repos, l'intervalle s'allonge bien au-dela de la periode
// nominale de la dalle. -1 si la mesure est impossible (toujours en GL).
double renderer_vblank_interval_ms(void);

// Active/coupe l'attente de la synchro verticale au present. COUPER pendant un
// redimensionnement interactif (WM_ENTERSIZEMOVE) : un present bloquant prend du retard
// sur la souris et DWM comble les zones manquantes en NOIR ; sans vsync le rendu suit.
void renderer_set_vsync(int on);

// Liberation (fin de programme).
void renderer_destroy(void);

// --- Textures (handles opaques ; 0 = invalide) ---

enum { RTEX_R8 = 0,        // monochrome 8 bits (.r)
       RTEX_BGRA_MIPS = 1, // BGRA 8 bits sRGB + mipmaps (atlas d'icones, images)
       RTEX_BGRA = 2       // BGRA 8 bits LINEAIRE, sans mips (atlas de glyphes : couverture
                           // dans .a, couleurs d'emoji premultipliees dans .rgb)
};

// Cree une texture w x h du format donne (contenu initial : zero).
unsigned int renderer_texture_create(int w, int h, int format);

// Met a jour la sous-region (x,y,w,h). `pixels` est SERRE (pitch = w * taille_pixel).
void renderer_texture_update(unsigned int tex, int x, int y, int w, int h, const void *pixels);

// Regenere les mipmaps (apres une ou plusieurs mises a jour d'une texture RTEX_BGRA_MIPS).
void renderer_texture_gen_mips(unsigned int tex);

void renderer_texture_destroy(unsigned int tex);

// --- Dessin ---

// Texture de l'atlas de glyphes pour les Shapes use_texture=1 et 9.
void renderer_set_atlas(unsigned int atlas_tex);

// Texture de l'atlas d'icones (RGBA) pour les Shapes use_texture=2.
void renderer_set_icon_atlas(unsigned int icon_tex);

// Texture de l'image de PREVIEW (inspector) pour les Shapes use_texture=4 (0 = aucune).
void renderer_set_preview(unsigned int preview_tex);

// Atlas des MINIATURES (vue grille) pour les Shapes use_texture=8 (0 = aucun).
void renderer_set_thumbs(unsigned int thumbs_tex);

// Dessine TOUTES les shapes en un seul appel instancie.
void renderer_draw(const Shape *shapes, int count, int screen_w, int screen_h);

// Journal du renderer (device, perte du GPU, temps de creation). NULL : silencieux. L'application
// le branche sur le sien ; le renderer ne connait pas son journal (il doit vivre sans elle).
extern void (*renderer_log)(const char *fmt, ...);

#ifdef __cplusplus
}   // extern "C"
#endif

#endif // RENDERER_H
