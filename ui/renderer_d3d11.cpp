// Backend DIRECT3D 11 du renderer (voir renderer.h pour le contrat). Pourquoi D3D11 plutot
// qu'OpenGL sur Windows : drivers de premiere classe (moins de bugs sur iGPU), repli WARP
// integre (rasterizer logiciel : l'app marche sans GPU/driver, y compris en Bureau a
// distance), presentation moderne DXGI "flip model" (vsync propre, basse latence), et debug
// layer parlante. L'ancien backend OpenGL est conserve dans renderer_gl.c (hors build).
//
// Correspondances avec le backend GL, pour s'y retrouver :
//   contexte WGL            -> ID3D11Device + IDXGISwapChain (flip model)
//   SwapBuffers + vsync EXT -> Present(1, 0)  (le 1 = attendre la synchro verticale)
//   shaders GLSL            -> HLSL compile au lancement (D3DCompile)
//   VAO + 2 VBO             -> input layout + 2 vertex buffers (slot 0 quad, slot 1 instances)
//   glBufferData(DYNAMIC)   -> Map(DISCARD) + memcpy + Unmap
//   glTexSubImage2D         -> UpdateSubresource
//   glGenerateMipmap        -> GenerateMips (sur la vue shader de la texture)
//
// Compile en C++ (COM s'ecrit naturellement) ; l'API exposee est C (guards de renderer.h).

#include "renderer.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>  // IDXGIFactory2 / CreateSwapChainForHwnd (controle du Scaling)
#include <dxgi1_3.h>  // IDXGISwapChainMedia : mode de presentation (compose / scan direct)
#include <d3dcompiler.h>
#include <stddef.h>   // offsetof
#include <stdio.h>
#include <math.h>     // powf (conversion sRGB du clear)

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "d3dcompiler.lib")
#pragma comment(lib, "dxgi.lib")

// 1 = blending GAMMA-CORRECT : la cible de rendu est vue en sRGB (le materiel convertit
// lineaire <-> sRGB), les melanges alpha (survols, selections, ombres, anti-aliasing) se
// calculent en LINEAIRE -- physiquement juste, degrades plus propres. Les couleurs des
// themes restant des valeurs sRGB, le shader les linearise avant ecriture -- avec la courbe
// sRGB EXACTE, celle que le materiel applique au retour : une approximation (pow 2.2) ne se
// compense pas a l'encodage et assombrissait les tons fonces (#17191A affiche #101213).
// Mettre a 0 pour retrouver exactement l'ancien rendu (blending direct en sRGB).
#define RENDERER_SRGB 1

#if RENDERER_SRGB
// La meme courbe que le shader (to_lin), pour la couleur d'effacement.
static float srgb_to_lin(float c) {
    return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f);
}
#endif

// --- Etat global du backend (une seule fenetre, comme le backend GL) ---
static ID3D11Device           *g_dev    = NULL;
static ID3D11DeviceContext    *g_ctx    = NULL;
static IDXGISwapChain         *g_swap   = NULL;
static ID3D11RenderTargetView *g_rtv    = NULL;

static ID3D11VertexShader     *g_vs     = NULL;
static ID3D11PixelShader      *g_ps     = NULL;
static ID3D11InputLayout      *g_layout = NULL;
static ID3D11Buffer           *g_quad   = NULL;   // 6 sommets (coins du carre unite)
static ID3D11Buffer           *g_inst   = NULL;   // une Shape par instance (dynamique)
static int                     g_inst_cap = 0;    // capacite (en Shapes) du buffer d'instances
static ID3D11Buffer           *g_cb     = NULL;   // constant buffer : taille d'ecran
static ID3D11BlendState       *g_blend  = NULL;   // melange alpha habituel
static ID3D11BlendState       *g_blend2 = NULL;   // melange a deux sources (texte ClearType)
static ID3D11RasterizerState  *g_rast   = NULL;
static ID3D11SamplerState     *g_samp   = NULL;

static unsigned int g_atlas      = 0;   // handle courant (atlas de glyphes)
static unsigned int g_icon_atlas = 0;   // handle courant (atlas d'icones)
static unsigned int g_thumbs     = 0;   // handle courant (atlas de MINIATURES, vue grille)
static unsigned int g_preview    = 0;   // handle courant (image de preview de l'inspector)

// --- Table des textures (handle opaque = index ; 0 = invalide) ---
typedef struct RTex {
    ID3D11Texture2D          *tex;
    ID3D11ShaderResourceView *srv;
    int format;
} RTex;
#define MAX_RTEX 33
static RTex g_textures[MAX_RTEX];   // slot 0 jamais utilise

// --- Shaders HLSL (traduction directe du GLSL du backend GL) ---
static const char *HLSL_SRC =
"cbuffer CB : register(b0) { float2 u_screen; float u_dual; float _pad; };\n"
"struct VSIn {\n"
"    float2 corner  : CORNER;\n"
"    float4 rect    : IRECT;\n"
"    float4 color   : ICOLOR;\n"
"    float4 radius  : IRADIUS;\n"
"    float4 clip    : ICLIP;\n"
"    float4 uv      : IUV;\n"
"    float  use_tex : IUSETEX;\n"
"};\n"
"struct PSIn {\n"
"    float4 pos      : SV_Position;\n"
"    float4 color    : COLOR0;\n"
"    float2 local    : TEXCOORD0;\n"
"    float2 halfsize : TEXCOORD1;\n"
"    float4 radius   : TEXCOORD2;\n"
"    float2 pixel    : TEXCOORD3;\n"
"    float4 clip     : TEXCOORD4;\n"
"    float2 uv       : TEXCOORD5;\n"
"    float  use_tex  : TEXCOORD6;\n"
"};\n"
"PSIn vs_main(VSIn i) {\n"
"    PSIn o;\n"
"    float2 px = i.rect.xy + i.corner * i.rect.zw;\n"
"    o.pos      = float4(px.x / u_screen.x * 2.0 - 1.0,\n"
"                        1.0 - px.y / u_screen.y * 2.0, 0.0, 1.0);\n"
"    o.color    = i.color;\n"
"    o.halfsize = i.rect.zw * 0.5;\n"
"    o.local    = (i.corner - 0.5) * i.rect.zw;\n"
"    float m    = min(o.halfsize.x, o.halfsize.y);\n"
"    o.radius   = (i.use_tex > 5.5) ? i.radius : min(i.radius, float4(m, m, m, m));\n"   // mode 6 : radius = P0/P1 bruts (pas un rayon)
"    o.pixel    = px;\n"
"    o.clip     = i.clip;\n"
"    o.uv       = lerp(i.uv.xy, i.uv.zw, i.corner);\n"   // interpole les UV
"    o.use_tex  = i.use_tex;\n"
"    return o;\n"
"}\n"
"Texture2D    u_atlas   : register(t0);\n"
"Texture2D    u_icons   : register(t1);\n"
"Texture2D    u_preview : register(t2);\n"   // image de l'inspector (texture pleine, pas un atlas)
"Texture2D    u_thumbs  : register(t3);\n"   // atlas des miniatures de la vue grille
"SamplerState samp0     : register(s0);\n"
"#if SRGB\n"
"float3 to_lin(float3 c) {\n"   // couleurs de theme sRGB -> lineaire (courbe exacte, cf. en tete)
"    c = abs(c);\n"
"    return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);\n"
"}\n"
"#else\n"
"float3 to_lin(float3 c) { return c; }\n"
"#endif\n"
"float sd_round_box(float2 p, float2 b, float4 r) {\n"
"    // Choix du rayon selon le coin ou se trouve p (r = tl, tr, br, bl).\n"
"    float rr = (p.x > 0.0) ? ((p.y > 0.0) ? r.z : r.y) : ((p.y > 0.0) ? r.w : r.x);\n"
"    float2 q = abs(p) - b + rr;\n"
"    return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - rr;\n"
"}\n"
"float4 shade(PSIn i, inout float3 sub) {\n"
"    float2 duvx = ddx(i.uv), duvy = ddy(i.uv);\n"   // AVANT tout discard ou branche (cf. PREVIEW)
"    if (i.pixel.x < i.clip.x || i.pixel.x > i.clip.x + i.clip.z ||\n"
"        i.pixel.y < i.clip.y || i.pixel.y > i.clip.y + i.clip.w)\n"
"        discard;\n"
"    if (i.use_tex > 9.5) {\n"   // glyphe SOUS-PIXEL (ClearType) : une couverture par canal
"        float3 c = i.color.a * u_atlas.Sample(samp0, i.uv).rgb;\n"
"        float m = max(c.r, max(c.g, c.b));\n"
"        if (m <= 0.0) discard;\n"
"        sub = c;\n"
"        return float4(to_lin(i.color.rgb), m);\n"
"    }\n"
"    if (i.use_tex > 8.5) {\n"   // glyphe COULEUR (emoji) : couleurs premultipliees, sRGB, dans l'atlas
"        float4 t = u_atlas.Sample(samp0, i.uv);\n"
"        float a = i.color.a * t.a;\n"
"        if (a <= 0.0) discard;\n"
"        return float4(to_lin(t.rgb / max(t.a, 1e-4)), a);\n"
"    }\n"
"    if (i.use_tex > 7.5) {\n"   // MINIATURE (vue grille) : atlas dedie t3, alpha de la shape module
// Agrandie (petite image, sprite de jeu), elle passe aux pixels nets comme la PREVIEW plus bas ;
// reduite ou a sa taille, le filtrage ne change pas. q est borne aux texels de la vignette
// (radius = u0,v0,u1,v1) : le fondu du bord ne prend rien dans la case voisine de l'atlas.
"        uint tw, tht; u_thumbs.GetDimensions(tw, tht);\n"
"        float2 sz = float2(tw, tht);\n"
"        float2 q  = i.uv * sz - 0.5;\n"
"        float2 w  = max(min(abs(duvx * sz) + abs(duvy * sz), 1.0), 1e-4);\n"
"        float2 f  = frac(q);\n"
"        q = (q - f) + saturate((f - 0.5) / w + 0.5);\n"
"        q = clamp(q, i.radius.xy * sz, max(i.radius.zw * sz - 1.0, i.radius.xy * sz));\n"
"        float4 t = u_thumbs.SampleGrad(samp0, (q + 0.5) / sz, duvx, duvy);\n"
"        float a = i.color.a * t.a;\n"
"        if (a <= 0.0) discard;\n"
"        return float4(t.rgb, a);\n"
"    }\n"
"    if (i.use_tex > 6.5) {\n"   // CONTOUR de rect arrondi : trait AA (demi-ep. uv.x) centre a uv.y du bord de la
"        float d = sd_round_box(i.local, i.halfsize, i.radius);\n"   // geometrie ELARGIE (cf. push_ring4)
"        float a = i.color.a * (1.0 - smoothstep(0.0, 1.0, abs(d + i.uv.y) + 0.5 - i.uv.x));\n"
"        if (a <= 0.0) discard;\n"
"        return float4(to_lin(i.color.rgb), a);\n"
"    }\n"
"    if (i.use_tex > 5.5) {\n"   // SEGMENT : trait AA de P0 (radius.xy) a P1 (radius.zw), demi-epaisseur dans uv.x
"        float2 ba = i.radius.zw - i.radius.xy;\n"
"        float2 pa = i.pixel - i.radius.xy;\n"
"        float hseg = saturate(dot(pa, ba) / max(dot(ba, ba), 1e-4));\n"
"        float d = length(pa - ba * hseg) - i.uv.x;\n"
"        float a = i.color.a * (1.0 - smoothstep(0.0, 1.0, d));\n"
"        if (a <= 0.0) discard;\n"
"        return float4(to_lin(i.color.rgb), a);\n"
"    }\n"
"    if (i.use_tex > 4.5) {\n"   // DAMIER de transparence (procedural ; taille de case dans tex_u0)
"        float cell = max(i.uv.x, 4.0);\n"
"        float k = fmod(floor(i.pixel.x / cell) + floor(i.pixel.y / cell), 2.0);\n"
"        float3 c = i.color.rgb * (k < 0.5 ? 1.0 : 0.93);\n"   // 2 nuances de la couleur donnee
"        return float4(to_lin(c), i.color.a);\n"
"    }\n"
"    if (i.use_tex > 3.5) {\n"   // image de PREVIEW (l'alpha de la shape module la transparence)
// Agrandie, l'image passe du lisse aux pixels nets : entre deux texels, le fondu bilineaire est
// ramene a la largeur d'UN pixel d'ecran (w = texels par pixel d'ecran). A 1:1 et en dessous
// (w >= 1), la formule rend f tel quel : filtrage inchange. Les gradients d'origine gardent le
// choix du niveau de mip, que la coordonnee retouchee fausserait a chaque frontiere de texel.
"        uint tw, tht; u_preview.GetDimensions(tw, tht);\n"
"        float2 sz = float2(tw, tht);\n"
"        float2 q  = i.uv * sz - 0.5;\n"                                 // 0 = centre du 1er texel
"        float2 w  = max(min(abs(duvx * sz) + abs(duvy * sz), 1.0), 1e-4);\n"
"        float2 f  = frac(q);\n"
"        q = (q - f) + saturate((f - 0.5) / w + 0.5);\n"
"        float4 t = u_preview.SampleGrad(samp0, (q + 0.5) / sz, duvx, duvy);\n"
"        float a = i.color.a * t.a;\n"
"        if (a <= 0.0) discard;\n"
"        return float4(t.rgb, a);\n"
"    }\n"
"    if (i.use_tex > 2.5) {\n"   // OMBRE portee : halo doux autour du rect REEL (reduit du flou)
"        float blur = max(i.uv.x, 0.5);\n"               // rayon de flou (transporte dans tex_u0)
"        float d = sd_round_box(i.local, i.halfsize - blur, i.radius);\n"
"        float t = saturate(1.0 - (d + blur) / (2.0 * blur));\n"
"        float a = i.color.a * t * t;\n"                  // falloff quadratique (doux, credible)
"        if (a <= 0.003) discard;\n"
"        return float4(to_lin(i.color.rgb), a);\n"
"    }\n"
"    if (i.use_tex > 1.5) {\n"   // icone : texture RGBA (vue _SRGB : echantillon deja lineaire)
"        float4 t = u_icons.Sample(samp0, i.uv);\n"
"        float a = i.color.a * t.a;\n"
"        if (a <= 0.0) discard;\n"
"        return float4(to_lin(i.color.rgb) * t.rgb, a);\n"
"    }\n"
"    float alpha;\n"
"    if (i.use_tex > 0.5) {\n"
"        alpha = i.color.a * u_atlas.Sample(samp0, i.uv).a;\n"   // couverture du glyphe
"    } else {\n"
"        float d = sd_round_box(i.local, i.halfsize, i.radius);\n"
"        alpha = i.color.a * (1.0 - smoothstep(0.0, 1.0, d));\n"
"    }\n"
"    if (alpha <= 0.0) discard;\n"
"    return float4(to_lin(i.color.rgb), alpha);\n"
"}\n"
// MELANGE A DEUX SOURCES (u_dual = 1) : la 2e sortie dit, canal par canal, combien garder du
// fond (fond * (1 - c1)). Une forme ordinaire y met son alpha dans les trois canaux ; un glyphe
// ClearType y met la couverture de chaque sous-pixel. Sans glyphe ClearType dans l'image
// (u_dual = 0), le melange alpha habituel, couleur NON premultipliee : la cible sRGB arrondit
// la couleur sortie du nuanceur avant de melanger, et premultiplier deplacait cet arrondi d'un
// niveau sur les fonds translucides.
"struct PSOut { float4 c0 : SV_Target0; float4 c1 : SV_Target1; };\n"
"PSOut ps_main(PSIn i) {\n"
"    float3 sub = float3(-1.0, -1.0, -1.0);\n"
"    float4 c = shade(i, sub);\n"
"    PSOut o;\n"
"    if (u_dual < 0.5) { o.c0 = c; o.c1 = c.aaaa; return o; }\n"
"    float3 k = (sub.x < 0.0) ? c.aaa : sub;\n"
"    o.c0 = float4(c.rgb * k, c.a);\n"
"    o.c1 = float4(k, c.a);\n"
"    return o;\n"
"}\n";

static ID3DBlob *compile_hlsl(const char *entry, const char *target) {
    ID3DBlob *code = NULL, *err = NULL;
    const D3D_SHADER_MACRO defines[] = {
        { "SRGB", RENDERER_SRGB ? "1" : "0" },
        { NULL, NULL }
    };
    HRESULT hr = D3DCompile(HLSL_SRC, strlen(HLSL_SRC), NULL, defines, NULL,
                            entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &err);
    if (FAILED(hr)) {
        printf("Erreur compilation HLSL (%s):\n%s\n", entry,
               err ? (const char *)err->GetBufferPointer() : "(pas de log)");
        if (err) err->Release();
        return NULL;
    }
    if (err) err->Release();
    return code;
}

// --- PRECHAUFFAGE ------------------------------------------------------------------------
// Mesure : D3D11CreateDevice coute ~130 ms et la compilation HLSL ~24 ms, soit 60 % du
// demarrage. Or ni l'un ni l'autre ne depend de la FENETRE : le device s'obtient sans HWND (seule
// la chaine de presentation en veut une), et D3DCompile ne parle meme pas au GPU. L'essentiel de
// ces 154 ms est du chargement de DLL -- le pilote graphique, puis d3dcompiler.
//
// On les lance donc des la premiere ligne du programme, sur un thread, pendant que le thread
// principal cree la fenetre, enumere les lecteurs et charge les reglages. renderer_create ne fait
// plus que recuperer le resultat. Le gain est borne par ce que le thread principal a d'autre a
// faire : on ne supprime pas le cout, on le met en regard d'un temps deja paye.
//
// Un device D3D11 est utilisable depuis n'importe quel thread (on ne demande PAS
// D3D11_CREATE_DEVICE_SINGLETHREADED) : le fabriquer ici et s'en servir ailleurs est legitime.
static HANDLE               s_warm      = NULL;
static ID3D11Device        *s_warm_dev  = NULL;
static ID3D11DeviceContext *s_warm_ctx  = NULL;
static D3D_FEATURE_LEVEL    s_warm_fl   = D3D_FEATURE_LEVEL_11_0;
static const char          *s_warm_drv  = "GPU materiel";
static ID3DBlob            *s_warm_vs   = NULL;
static ID3DBlob            *s_warm_ps   = NULL;

static DWORD WINAPI warm_run(LPVOID) {
    D3D_FEATURE_LEVEL fl[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
    HRESULT hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0,
                                   fl, 2, D3D11_SDK_VERSION, &s_warm_dev, &s_warm_fl, &s_warm_ctx);
    if (FAILED(hr)) {   // meme repli qu'avant : WARP quand aucun pilote materiel ne repond
        hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_WARP, NULL, 0,
                               fl, 2, D3D11_SDK_VERSION, &s_warm_dev, &s_warm_fl, &s_warm_ctx);
        s_warm_drv = "WARP (logiciel)";
    }
    if (FAILED(hr)) { s_warm_dev = NULL; s_warm_ctx = NULL; }
    // Les nuanceurs n'attendent pas le device : D3DCompile est purement logiciel.
    s_warm_vs = compile_hlsl("vs_main", "vs_4_0");
    s_warm_ps = compile_hlsl("ps_main", "ps_4_0");
    return 0;
}

extern "C" int renderer_blends_linear(void) { return RENDERER_SRGB; }

extern "C" void renderer_prewarm(void) {
    if (s_warm) return;                       // deja lance : une seule fois par processus
    s_warm = CreateThread(NULL, 0, warm_run, NULL, 0, NULL);
}

// (Re)cree la vue de rendu sur le backbuffer courant de la swap chain.
// sRGB : le flip model n'accepte pas un backbuffer _SRGB, mais on peut creer la VUE en
// _SRGB sur un backbuffer UNORM -- c'est la vue qui active la conversion materielle.
static int create_rtv(void) {
    ID3D11Texture2D *bb = NULL;
    if (FAILED(g_swap->GetBuffer(0, __uuidof(ID3D11Texture2D), (void **)&bb))) return 0;
#if RENDERER_SRGB
    D3D11_RENDER_TARGET_VIEW_DESC rd = {};
    rd.Format        = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    rd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    HRESULT hr = g_dev->CreateRenderTargetView(bb, &rd, &g_rtv);
#else
    HRESULT hr = g_dev->CreateRenderTargetView(bb, NULL, &g_rtv);
#endif
    bb->Release();
    return SUCCEEDED(hr);
}

// Raison du dernier echec de creation. Un echec ici laisse l'application sans fenetre : les
// printf de ce fichier ne vont nulle part (application fenetree, pas de console) et il ne reste
// rien a lire. On garde donc l'etape ET le code du systeme, pour l'appelant qui, lui, sait
// encore parler a l'utilisateur.
static char s_err[256] = "";
const char *renderer_last_error(void) { return s_err; }

static void rerr(const char *stage, HRESULT hr) {
    _snprintf_s(s_err, sizeof(s_err), _TRUNCATE, "%s (0x%08lX)", stage, (unsigned long)hr);
}

// Chronometrage des etapes de creation, ecrit au journal. C'est ce decoupage qui a montre que
// 60 % du demarrage tenait dans deux appels sans rapport avec la fenetre -- sans lui, on ne
// voyait qu'un bloc opaque de 160 ms.
void (*renderer_log)(const char *fmt, ...) = NULL;   // cf. renderer.h
#define LOG(...) do { if (renderer_log) renderer_log(__VA_ARGS__); } while (0)
static double rp_now(void) {
    LARGE_INTEGER f, c; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;
}
static double rp_t;
#define RP(nm) do { double _n = rp_now(); LOG("  gpu: %-22s %6.1f ms", nm, _n - rp_t); rp_t = _n; } while (0)

int renderer_create(void *hwnd) {
    rp_t = rp_now();
    s_err[0] = 0;
    D3D_FEATURE_LEVEL flevels[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
    D3D_FEATURE_LEVEL got = D3D_FEATURE_LEVEL_11_0;

    // GPU materiel d'abord ; sinon WARP (rasterizer LOGICIEL integre a Windows) : l'app
    // tourne meme sans driver GPU -- machine virtuelle, Bureau a distance, driver casse.
    HRESULT hr = S_OK;
    const char *driver = "GPU materiel";
    if (s_warm) {   // prechauffe : on attend sa fin, deja largement entamee voire terminee
        WaitForSingleObject(s_warm, INFINITE);
        CloseHandle(s_warm); s_warm = NULL;
        g_dev = s_warm_dev; g_ctx = s_warm_ctx; got = s_warm_fl; driver = s_warm_drv;
        s_warm_dev = NULL; s_warm_ctx = NULL;
        if (!g_dev) hr = E_FAIL;
    } else {        // pas de prechauffage (appel direct, ou re-creation apres perte du device)
        hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0,
                               flevels, 2, D3D11_SDK_VERSION, &g_dev, &got, &g_ctx);
        if (FAILED(hr)) {
            hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_WARP, NULL, 0,
                                   flevels, 2, D3D11_SDK_VERSION, &g_dev, &got, &g_ctx);
            driver = "WARP (logiciel)";
        }
    }
    if (FAILED(hr) || !g_dev) { rerr("creation du device D3D11 (materiel et WARP)", hr); return 0; }
    printf("Direct3D 11 pret : %s (feature level %x)\n", driver, (unsigned)got);
    RP("D3D11CreateDevice");

    // Swap chain "flip model" creee par l'API moderne (CreateSwapChainForHwnd) pour
    // controler le SCALING. DXGI_SCALING_NONE : le buffer est compose au PIXEL PRES (ancre
    // haut-gauche), jamais etire -- sinon, pendant un drag de resize, le decalage d'UNE frame
    // entre notre Present et la composition DWM etire le texte de 1-2px et le fait "trembler".
    // (Le backbuffer est redimensionne en continu par WM_SIZE ; la fine bande pas-encore-rendue
    // d'un drag rapide est comblee avec la couleur de fond posee ci-dessous, pas du noir.)
    // La creation de la swap chain est une CASCADE, du plus moderne au plus ancien. Chaque
    // palier a un plancher de version Windows, et sans repli l'application ne s'ouvre pas du
    // tout sur un systeme plus ancien -- pas de fenetre, pas de message, rien a diagnostiquer :
    //   1. flip discard    -> Windows 10 uniquement
    //   2. flip sequential -> Windows 8
    //   3. bitblt discard  -> Windows Vista (via l'IDXGIFactory d'origine)
    // Seule la CREATION differe : GetBuffer / ResizeBuffers / Present passent par l'interface
    // de base et se comportent pareil dans les trois cas.
    {
        IDXGIDevice   *dxdev = NULL;
        IDXGIAdapter  *adap  = NULL;
        HRESULT hq = g_dev->QueryInterface(__uuidof(IDXGIDevice), (void **)&dxdev);
        if (FAILED(hq) || !dxdev) { rerr("acces a l'interface DXGI du device", hq); return 0; }
        HRESULT ha = dxdev->GetAdapter(&adap);
        if (FAILED(ha) || !adap) { rerr("acces a l'adaptateur graphique", ha); dxdev->Release(); return 0; }

        const char *model = NULL;

        // --- Paliers 1 et 2 : modele FLIP, via l'API moderne (IDXGIFactory2, Windows 8+ ;
        // Windows 7 seulement avec la Platform Update). On y tient pour DXGI_SCALING_NONE :
        // le buffer est compose au PIXEL PRES (ancre haut-gauche), jamais etire -- sinon,
        // pendant un drag de resize, le decalage d'UNE frame entre notre Present et la
        // composition DWM etire le texte de 1-2px et le fait "trembler". (Le backbuffer est
        // redimensionne en continu par WM_SIZE ; la fine bande pas-encore-rendue d'un drag
        // rapide est comblee avec la couleur de fond posee ici, pas du noir.)
        IDXGIFactory2 *fact2 = NULL;
        if (SUCCEEDED(adap->GetParent(__uuidof(IDXGIFactory2), (void **)&fact2)) && fact2) {
            DXGI_SWAP_CHAIN_DESC1 sd1 = {};
            sd1.Format           = DXGI_FORMAT_B8G8R8A8_UNORM;   // vue _SRGB posee par create_rtv
            sd1.SampleDesc.Count = 1;
            sd1.BufferUsage      = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            sd1.BufferCount      = 2;
            sd1.SwapEffect       = DXGI_SWAP_EFFECT_FLIP_DISCARD;
            sd1.Scaling          = DXGI_SCALING_NONE;
            sd1.AlphaMode        = DXGI_ALPHA_MODE_IGNORE;

            IDXGISwapChain1 *sc1 = NULL;
            hr = fact2->CreateSwapChainForHwnd(g_dev, (HWND)hwnd, &sd1, NULL, NULL, &sc1);
            if (SUCCEEDED(hr) && sc1) { model = "flip discard"; }
            else {   // Windows 8 / 8.1 : le flip existe, mais seulement en sequentiel
                sd1.SwapEffect = DXGI_SWAP_EFFECT_SEQUENTIAL;
                hr = fact2->CreateSwapChainForHwnd(g_dev, (HWND)hwnd, &sd1, NULL, NULL, &sc1);
                if (SUCCEEDED(hr) && sc1) model = "flip sequential";
            }
            if (model) {
                g_swap = sc1;   // IDXGISwapChain1 IS-A IDXGISwapChain
                DXGI_RGBA bg = { 0.973f, 0.973f, 0.973f, 1.0f };   // bande transitoire du resize : fond CLAIR
                sc1->SetBackgroundColor(&bg);
            }
            // Pas de bascule plein-ecran exclusif sur Alt+Entree (comportement d'app bureau).
            fact2->MakeWindowAssociation((HWND)hwnd, DXGI_MWA_NO_ALT_ENTER);
            fact2->Release();
        }

        // --- Palier 3 : ancien modele BITBLT (Vista+). On perd DXGI_SCALING_NONE, donc le
        // texte peut trembler d'un pixel pendant un drag de resize -- c'est le prix a payer,
        // et il ne se paie que sur les systemes qui n'ont pas le modele flip.
        // Ici on demande directement un format _SRGB : la vue sRGB de create_rtv correspond
        // alors EXACTEMENT au format de la ressource (le tour "vue _SRGB sur ressource _UNORM"
        // est propre au modele flip).
        if (!g_swap) {
            IDXGIFactory *fact = NULL;
            if (SUCCEEDED(adap->GetParent(__uuidof(IDXGIFactory), (void **)&fact)) && fact) {
                DXGI_SWAP_CHAIN_DESC sd = {};
                sd.BufferDesc.Width  = 0;   // 0 = taille de la zone client de la fenetre
                sd.BufferDesc.Height = 0;
#if RENDERER_SRGB
                sd.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
#else
                sd.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
#endif
                sd.SampleDesc.Count  = 1;
                sd.BufferUsage       = DXGI_USAGE_RENDER_TARGET_OUTPUT;
                sd.BufferCount       = 1;
                sd.OutputWindow      = (HWND)hwnd;
                sd.Windowed          = TRUE;
                sd.SwapEffect        = DXGI_SWAP_EFFECT_DISCARD;

                IDXGISwapChain *sc = NULL;
                if (SUCCEEDED(fact->CreateSwapChain(g_dev, &sd, &sc)) && sc) {
                    g_swap = sc;
                    model  = "bitblt discard (systeme ancien)";
                }
                fact->MakeWindowAssociation((HWND)hwnd, DXGI_MWA_NO_ALT_ENTER);
                fact->Release();
            }
        }

        // Au plus 1 frame dans la file de presentation : input plus reactif, et pendant
        // un resize la frame affichee ne traine jamais loin derriere la souris.
        IDXGIDevice1 *dxdev1 = NULL;
        if (SUCCEEDED(dxdev->QueryInterface(__uuidof(IDXGIDevice1), (void **)&dxdev1)) && dxdev1) {
            dxdev1->SetMaximumFrameLatency(1);
            dxdev1->Release();
        }
        adap->Release();
        dxdev->Release();
        if (!g_swap) {
            // Les trois paliers ont echoue : on garde le code du DERNIER essai tente.
            rerr("creation de la chaine de presentation (flip et bitblt)", hr);
            return 0;
        }
        printf("Presentation : %s\n", model);
        RP("chaine de presentation");
    }

    if (!create_rtv()) { rerr("creation de la cible de rendu", E_FAIL); return 0; }
    RP("cible de rendu");

    // Shaders + input layout (le miroir du VAO GL : slot 0 = coin per-vertex,
    // slot 1 = la Shape entiere per-instance, decoupee en 6 attributs).
    // Deja compiles par le prechauffage, sauf si celui-ci n'a pas eu lieu.
    ID3DBlob *vsb = s_warm_vs ? s_warm_vs : compile_hlsl("vs_main", "vs_4_0");
    ID3DBlob *psb = s_warm_ps ? s_warm_ps : compile_hlsl("ps_main", "ps_4_0");
    s_warm_vs = NULL; s_warm_ps = NULL;
    if (!vsb || !psb) { rerr("compilation des nuanceurs", E_FAIL); return 0; }
    RP("compilation HLSL");
    g_dev->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), NULL, &g_vs);
    g_dev->CreatePixelShader(psb->GetBufferPointer(), psb->GetBufferSize(), NULL, &g_ps);

    D3D11_INPUT_ELEMENT_DESC layout[] = {
        { "CORNER",  0, DXGI_FORMAT_R32G32_FLOAT,       0, 0,                                 D3D11_INPUT_PER_VERTEX_DATA,   0 },
        { "IRECT",   0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, offsetof(Shape, x),                D3D11_INPUT_PER_INSTANCE_DATA, 1 },
        { "ICOLOR",  0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, offsetof(Shape, r),                D3D11_INPUT_PER_INSTANCE_DATA, 1 },
        { "IRADIUS", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, offsetof(Shape, radius_tl),        D3D11_INPUT_PER_INSTANCE_DATA, 1 },
        { "ICLIP",   0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, offsetof(Shape, clip_x),           D3D11_INPUT_PER_INSTANCE_DATA, 1 },
        { "IUV",     0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, offsetof(Shape, tex_u0),           D3D11_INPUT_PER_INSTANCE_DATA, 1 },
        { "IUSETEX", 0, DXGI_FORMAT_R32_FLOAT,          1, offsetof(Shape, use_texture),      D3D11_INPUT_PER_INSTANCE_DATA, 1 },
    };
    g_dev->CreateInputLayout(layout, 7, vsb->GetBufferPointer(), vsb->GetBufferSize(), &g_layout);
    vsb->Release();
    psb->Release();
    if (!g_vs || !g_ps || !g_layout) { rerr("creation des nuanceurs et du format de sommet", E_FAIL); return 0; }
    RP("nuanceurs + layout");

    // Quad unite (6 sommets), immuable.
    {
        float quad[] = { 0,0, 1,0, 1,1,  0,0, 1,1, 0,1 };
        D3D11_BUFFER_DESC bd = {};
        bd.ByteWidth = sizeof(quad);
        bd.Usage     = D3D11_USAGE_IMMUTABLE;
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA init = { quad, 0, 0 };
        g_dev->CreateBuffer(&bd, &init, &g_quad);
    }

    // Constant buffer : taille d'ecran (mis a jour par draw).
    {
        D3D11_BUFFER_DESC bd = {};
        bd.ByteWidth      = 16;   // float2 + padding (les CB s'alignent sur 16 octets)
        bd.Usage          = D3D11_USAGE_DYNAMIC;
        bd.BindFlags      = D3D11_BIND_CONSTANT_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        g_dev->CreateBuffer(&bd, NULL, &g_cb);
    }

    // Blending alpha classique (premultiplie NON : memes equations que le backend GL).
    {
        D3D11_BLEND_DESC bd = {};
        bd.RenderTarget[0].BlendEnable           = TRUE;
        bd.RenderTarget[0].SrcBlend              = D3D11_BLEND_SRC_ALPHA;
        bd.RenderTarget[0].DestBlend             = D3D11_BLEND_INV_SRC_ALPHA;
        bd.RenderTarget[0].BlendOp               = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].SrcBlendAlpha         = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlendAlpha        = D3D11_BLEND_INV_SRC_ALPHA;
        bd.RenderTarget[0].BlendOpAlpha          = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        g_dev->CreateBlendState(&bd, &g_blend);
        // Melange a DEUX SOURCES (cf. ps_main) : resultat = c0 + fond * (1 - c1), canal par canal,
        // c0 premultiplie. Pris pour les images qui portent du texte ClearType. (Niveau 10_0
        // minimum : c'est le notre.)
        bd.RenderTarget[0].SrcBlend              = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlend             = D3D11_BLEND_INV_SRC1_COLOR;
        bd.RenderTarget[0].DestBlendAlpha        = D3D11_BLEND_INV_SRC1_ALPHA;
        g_dev->CreateBlendState(&bd, &g_blend2);
    }

    // Rasterizer : pas de culling (nos quads sont 2D, l'ordre d'enroulement importe peu).
    {
        D3D11_RASTERIZER_DESC rd = {};
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_NONE;
        rd.DepthClipEnable = TRUE;
        g_dev->CreateRasterizerState(&rd, &g_rast);
    }

    // Sampler bilineaire + mips (le texte est snappe au pixel, les icones ont des mips).
    {
        D3D11_SAMPLER_DESC sd = {};
        sd.Filter   = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sd.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.MaxLOD   = D3D11_FLOAT32_MAX;
        g_dev->CreateSamplerState(&sd, &g_samp);
    }

    return 1;
}

static int g_dev_lost = 0;   // le device a ete perdu (veille/hibernation, reset/TDR du driver)

// Un redimensionnement peut TOMBER sur un device perdu : le driver vient d'etre reinitialise
// (une autre application a fait sauter le GPU), l'ecran se reconfigure et la fenetre recoit
// son WM_SIZE au milieu de ca. ResizeBuffers echoue alors, GetBuffer ne rend rien, et un code
// qui enchainerait sans regarder tiendrait un backbuffer NUL et s'ecraserait dessus. Ici chaque
// etape est testee, et une perte constatee est signalee comme apres un Present : tout sera
// recree.
static void keep_drop(void);   // l'image gardee pour le scan direct (definie plus bas)

// Perte SIMULEE (test) : 1 = le prochain Present, 2 = le prochain ResizeBuffers. Le vrai appel
// a lieu et reussit ; seul son resultat est remplace, comme le rendrait un pilote qui vient de
// tomber. Le device reel est intact, et c'est ce qui rend le test sans danger.
static int g_sim_loss = 0;
void renderer_simulate_loss(int where) { g_sim_loss = where; }
static int hr_device_lost(HRESULT hr) {
    return hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET ||
           hr == DXGI_ERROR_DRIVER_INTERNAL_ERROR;
}

void renderer_resize(int w, int h) {
    if (!g_swap || w <= 0 || h <= 0) return;   // minimisee : rien a faire
    if (g_rtv) { g_rtv->Release(); g_rtv = NULL; }
    keep_drop();   // l'image gardee n'a plus la bonne taille
    // ResizeBuffers EXIGE que plus aucune reference au backbuffer ne traine. ClearState
    // delie tout du contexte (re-lie de toute facon a chaque frame par begin/draw) et
    // Flush vide les destructions differees -- sinon, pendant un redimensionnement
    // energique, ResizeBuffers echoue par intermittence et on presente des buffers
    // jamais dessines (fenetre NOIRE).
    g_ctx->ClearState();
    g_ctx->Flush();
    HRESULT hr = g_swap->ResizeBuffers(0, (UINT)w, (UINT)h, DXGI_FORMAT_UNKNOWN, 0);
    if (g_sim_loss == 2) { g_sim_loss = 0; hr = DXGI_ERROR_DEVICE_REMOVED; LOG("gpu: perte SIMULEE sur ResizeBuffers"); }
    if (FAILED(hr) && !hr_device_lost(hr)) {   // tentative unique de rattrapage
        g_ctx->Flush();
        hr = g_swap->ResizeBuffers(0, (UINT)w, (UINT)h, DXGI_FORMAT_UNKNOWN, 0);
    }
    if (hr_device_lost(hr)) {
        LOG("gpu: ResizeBuffers -> device perdu (0x%08lx, raison 0x%08lx)",
            (unsigned long)hr, (unsigned long)g_dev->GetDeviceRemovedReason());
        g_dev_lost = 1;   // pas de cible cette frame ; main.c recree tout apres le present
        return;
    }
    if (!create_rtv()) {
        HRESULT why = g_dev->GetDeviceRemovedReason();
        LOG("gpu: pas de cible de rendu apres ResizeBuffers (0x%08lx, raison 0x%08lx)",
            (unsigned long)hr, (unsigned long)why);
        if (FAILED(why)) g_dev_lost = 1;
    }
}

void renderer_begin(int w, int h, float r, float g, float b, float a) {
    if (!g_rtv) return;   // pas de cible (device perdu en plein redimensionnement) : rien a lier
    D3D11_VIEWPORT vp = {};
    vp.Width    = (float)w;
    vp.Height   = (float)h;
    vp.MaxDepth = 1.0f;
    g_ctx->RSSetViewports(1, &vp);
    g_ctx->OMSetRenderTargets(1, &g_rtv, NULL);
#if RENDERER_SRGB
    // La couleur de fond (theme) est une valeur sRGB ; la cible attend du lineaire.
    float col[4] = { srgb_to_lin(r), srgb_to_lin(g), srgb_to_lin(b), a };
#else
    float col[4] = { r, g, b, a };
#endif
    g_ctx->ClearRenderTargetView(g_rtv, col);
}

static int g_vsync = 1;

// MODE DE PRESENTATION, tel que DXGI le rapporte apres coup : COMPOSE (DWM recopie notre
// buffer dans sa propre image, a la cadence de l'ecran) ou OVERLAY (notre buffer est scanne
// DIRECTEMENT par l'ecran, sans DWM -- ce que Windows fait pour une fenetre qui couvre tout
// l'ecran). Le second cas est celui ou un ecran a rafraichissement variable (G-Sync, FreeSync)
// se cale sur NOS Present : une application qui ne redessine qu'a la demande le fait alors
// tomber a quelques hertz, souris comprise. On journalise chaque changement pour le voir.
static int g_present_mode = -1;
static IDXGISwapChainMedia *g_swap_media = NULL;
static int g_swap_media_tried = 0;
// La derniere image presentee, GARDEE tant que l'ecran nous scanne directement : c'est elle
// qu'on represente a cadence fixe sans rien redessiner (cf. renderer_present_repeat). Une copie
// GPU par image reelle, et seulement dans ce mode -- en composition par DWM, rien n'est copie.
static ID3D11Texture2D *g_keep = NULL;
static UINT g_keep_w = 0, g_keep_h = 0;
static long g_repeat_count = 0;
static int  g_keep_forced = 0;   // garder aussi en composition (cf. renderer_keep_frames)

static void present_mode_probe(void);   // definie plus bas, apres l'etat qu'elle sonde
int renderer_direct_scanout(void) {
    if (g_present_mode == (int)DXGI_FRAME_PRESENTATION_MODE_OVERLAY)  return 1;
    if (g_present_mode == (int)DXGI_FRAME_PRESENTATION_MODE_COMPOSED) return 0;
    return -1;   // pas encore su : DXGI ne repond qu'une fois la composition passee
}

static void keep_drop(void) {
    if (g_keep) { g_keep->Release(); g_keep = NULL; }
    g_keep_w = g_keep_h = 0;
}

// Copie le backbuffer courant dans l'image gardee (creee ou recreee a sa taille).
static void keep_copy(void) {
    ID3D11Texture2D *bb = NULL;
    if (FAILED(g_swap->GetBuffer(0, __uuidof(ID3D11Texture2D), (void **)&bb)) || !bb) return;
    D3D11_TEXTURE2D_DESC d = {};
    bb->GetDesc(&d);
    if (g_keep && (d.Width != g_keep_w || d.Height != g_keep_h)) keep_drop();
    if (!g_keep) {
        D3D11_TEXTURE2D_DESC kd = {};
        kd.Width = d.Width; kd.Height = d.Height; kd.MipLevels = 1; kd.ArraySize = 1;
        kd.Format = d.Format; kd.SampleDesc.Count = 1; kd.Usage = D3D11_USAGE_DEFAULT;
        if (SUCCEEDED(g_dev->CreateTexture2D(&kd, NULL, &g_keep))) { g_keep_w = d.Width; g_keep_h = d.Height; }
    }
    if (g_keep) g_ctx->CopyResource(g_keep, bb);
    bb->Release();
}

double renderer_vblank_interval_ms(void) {
    if (!g_swap) return -1.0;
    IDXGIOutput *out = NULL;
    if (FAILED(g_swap->GetContainingOutput(&out)) || !out) return -1.0;
    LARGE_INTEGER f, t1, t2;
    QueryPerformanceFrequency(&f);
    HRESULT h1 = out->WaitForVBlank();
    QueryPerformanceCounter(&t1);
    HRESULT h2 = out->WaitForVBlank();
    QueryPerformanceCounter(&t2);
    out->Release();
    if (FAILED(h1) || FAILED(h2)) return -1.0;
    return 1000.0 * (double)(t2.QuadPart - t1.QuadPart) / (double)f.QuadPart;
}

int renderer_present_repeat(void) {
    if (!g_swap || !g_keep) return 0;
    ID3D11Texture2D *bb = NULL;
    if (FAILED(g_swap->GetBuffer(0, __uuidof(ID3D11Texture2D), (void **)&bb)) || !bb) return 0;
    D3D11_TEXTURE2D_DESC d = {};
    bb->GetDesc(&d);
    int ok = (d.Width == g_keep_w && d.Height == g_keep_h);
    if (ok) g_ctx->CopyResource(bb, g_keep);
    bb->Release();
    if (!ok) { keep_drop(); return 0; }   // la taille a change : il faut une vraie image
    // Sans attendre la synchro verticale : l'image est la meme, il n'y a rien a caler, et le
    // modele flip n'affiche jamais une image dechiree. Ce que ca epargne, c'est l'attente du
    // pilote a chaque repetition.
    HRESULT hr = g_swap->Present(0, 0);
    if (hr_device_lost(hr)) { g_dev_lost = 1; return 1; }
    if (++g_repeat_count % 300 == 0) LOG("gpu: %ld presentations repetees (scan direct)", g_repeat_count);
    present_mode_probe();   // le mode peut retomber en composition (fenetre restauree)
    return 1;
}

static void present_mode_probe(void) {
    if (!g_swap_media_tried) {
        g_swap_media_tried = 1;
        if (FAILED(g_swap->QueryInterface(__uuidof(IDXGISwapChainMedia), (void **)&g_swap_media))) g_swap_media = NULL;
    }
    if (!g_swap_media) return;
    DXGI_FRAME_STATISTICS_MEDIA st = {};
    if (FAILED(g_swap_media->GetFrameStatisticsMedia(&st))) return;
    int mode = (int)st.CompositionMode;
    if (mode != g_present_mode) {
        static const char *names[4] = { "compose par DWM", "OVERLAY (scan direct, sans DWM)", "aucun", "echec de composition" };
        LOG("gpu: presentation -> %s", (mode >= 0 && mode < 4) ? names[mode] : "?");
        g_present_mode = mode;
    }
}

void renderer_present(void) {
    // En scan direct -- ou tant qu'on ne sait pas encore --, l'image part aussi dans la copie
    // gardee AVANT le Present : apres, le modele flip ne garantit plus le contenu du backbuffer.
    // En composition, rien n'est copie.
    if (renderer_direct_scanout() != 0 || g_keep_forced) keep_copy();
    HRESULT hr = g_swap->Present(g_vsync ? 1 : 0, 0);   // 1 = attendre la synchro verticale (vsync)
    if (g_sim_loss == 1) { g_sim_loss = 0; hr = DXGI_ERROR_DEVICE_REMOVED; LOG("gpu: perte SIMULEE sur Present"); }
    if (hr_device_lost(hr))
        g_dev_lost = 1;   // consulte par main.c apres le present -> recreation complete
    else
        present_mode_probe();
}

int renderer_device_lost(void) { return g_dev_lost; }

void renderer_keep_frames(int on) {
    g_keep_forced = on;
    if (!on && renderer_direct_scanout() == 0) keep_drop();   // plus rien a representer
}

void renderer_set_vsync(int on) {
    g_vsync = on;
}

void renderer_destroy(void) {
    g_dev_lost = 0;   // un renderer_create qui suit repart sain
    if (g_swap_media) { g_swap_media->Release(); g_swap_media = NULL; }
    g_swap_media_tried = 0; g_present_mode = -1;
    keep_drop();
    for (int i = 1; i < MAX_RTEX; i++) {
        if (g_textures[i].srv) g_textures[i].srv->Release();
        if (g_textures[i].tex) g_textures[i].tex->Release();
        g_textures[i].srv = NULL; g_textures[i].tex = NULL;
    }
    // Chaque pointeur est REMIS A ZERO apres liberation, et la capacite du tampon d'instances
    // avec. Ce n'etait pas le cas : apres une perte du GPU, renderer_create recreait tout sauf
    // ce tampon, cree a la demande quand une image depasse la capacite connue -- or la capacite
    // gardee etait celle d'avant, et l'image suivante ecrivait dans le tampon libere. Plantage
    // dans d3d11.dll a chaque image, trouve en simulant la perte (--simulate-gpu-loss).
    if (g_samp)   { g_samp->Release();   g_samp   = NULL; }
    if (g_rast)   { g_rast->Release();   g_rast   = NULL; }
    if (g_blend)  { g_blend->Release();  g_blend  = NULL; }
    if (g_blend2) { g_blend2->Release(); g_blend2 = NULL; }
    if (g_cb)     { g_cb->Release();     g_cb     = NULL; }
    if (g_inst)   { g_inst->Release();   g_inst   = NULL; }
    g_inst_cap = 0;
    if (g_quad)   { g_quad->Release();   g_quad   = NULL; }
    if (g_layout) { g_layout->Release(); g_layout = NULL; }
    if (g_ps)     { g_ps->Release();     g_ps     = NULL; }
    if (g_vs)     { g_vs->Release();     g_vs     = NULL; }
    if (g_rtv)    { g_rtv->Release();    g_rtv    = NULL; }
    if (g_swap)   { g_swap->Release();   g_swap   = NULL; }
    if (g_ctx)    { g_ctx->Release();    g_ctx    = NULL; }
    if (g_dev)    { g_dev->Release();    g_dev    = NULL; }
}

unsigned int renderer_texture_create(int w, int h, int format) {
    int slot = 0;
    for (int i = 1; i < MAX_RTEX; i++) if (!g_textures[i].tex) { slot = i; break; }
    if (!slot) return 0;

    D3D11_TEXTURE2D_DESC td = {};
    td.Width  = (UINT)w;
    td.Height = (UINT)h;
    td.ArraySize = 1;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    if (format == RTEX_R8 || format == RTEX_BGRA) {
        td.Format    = format == RTEX_R8 ? DXGI_FORMAT_R8_UNORM : DXGI_FORMAT_B8G8R8A8_UNORM;
        td.MipLevels = 1;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    } else {
#if RENDERER_SRGB
        td.Format    = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;   // pixels shell sRGB -> lus en lineaire
#else
        td.Format    = DXGI_FORMAT_B8G8R8A8_UNORM;
#endif
        td.MipLevels = 0;   // chaine de mips complete
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;  // requis par GenerateMips
        td.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
    }
    ID3D11Texture2D *tex = NULL;
    if (FAILED(g_dev->CreateTexture2D(&td, NULL, &tex)) || !tex) return 0;
    ID3D11ShaderResourceView *srv = NULL;
    if (FAILED(g_dev->CreateShaderResourceView(tex, NULL, &srv)) || !srv) { tex->Release(); return 0; }

    g_textures[slot].tex    = tex;
    g_textures[slot].srv    = srv;
    g_textures[slot].format = format;
    return (unsigned int)slot;
}

void renderer_texture_update(unsigned int tex, int x, int y, int w, int h, const void *pixels) {
    if (tex == 0 || tex >= MAX_RTEX || !g_textures[tex].tex) return;
    UINT pitch = (UINT)w * (g_textures[tex].format == RTEX_R8 ? 1 : 4);   // pixels SERRES
    D3D11_BOX box = { (UINT)x, (UINT)y, 0, (UINT)(x + w), (UINT)(y + h), 1 };
    g_ctx->UpdateSubresource(g_textures[tex].tex, 0, &box, pixels, pitch, 0);
}

void renderer_texture_gen_mips(unsigned int tex) {
    if (tex == 0 || tex >= MAX_RTEX || !g_textures[tex].srv) return;
    if (g_textures[tex].format != RTEX_BGRA_MIPS) return;
    g_ctx->GenerateMips(g_textures[tex].srv);
}

void renderer_texture_destroy(unsigned int tex) {
    if (tex == 0 || tex >= MAX_RTEX) return;
    if (g_textures[tex].srv) { g_textures[tex].srv->Release(); g_textures[tex].srv = NULL; }
    if (g_textures[tex].tex) { g_textures[tex].tex->Release(); g_textures[tex].tex = NULL; }
}

void renderer_set_atlas(unsigned int atlas_tex)     { g_atlas = atlas_tex; }
void renderer_set_icon_atlas(unsigned int icon_tex) { g_icon_atlas = icon_tex; }
void renderer_set_preview(unsigned int preview_tex) { g_preview = preview_tex; }
void renderer_set_thumbs(unsigned int thumbs_tex)   { g_thumbs = thumbs_tex; }

void renderer_draw(const Shape *shapes, int count, int screen_w, int screen_h) {
    if (count <= 0 || !g_rtv) return;   // sans cible de rendu, rien ne peut etre dessine

    // Buffer d'instances : agrandi a la demande (Map/DISCARD = l'equivalent de l'orphaning GL).
    if (count > g_inst_cap) {
        if (g_inst) { g_inst->Release(); g_inst = NULL; }
        int cap = g_inst_cap > 0 ? g_inst_cap : 8192;
        while (cap < count) cap *= 2;
        D3D11_BUFFER_DESC bd = {};
        bd.ByteWidth      = (UINT)cap * (UINT)sizeof(Shape);
        bd.Usage          = D3D11_USAGE_DYNAMIC;
        bd.BindFlags      = D3D11_BIND_VERTEX_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(g_dev->CreateBuffer(&bd, NULL, &g_inst))) { g_inst_cap = 0; return; }
        g_inst_cap = cap;
    }

    D3D11_MAPPED_SUBRESOURCE map;
    if (SUCCEEDED(g_ctx->Map(g_inst, 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) {
        memcpy(map.pData, shapes, (size_t)count * sizeof(Shape));
        g_ctx->Unmap(g_inst, 0);
    }
    // Du texte ClearType dans l'image ? Alors melange a deux sources (cf. ps_main), sinon l'habituel.
    int dual = 0;
    for (int i = 0; i < count && !dual; i++) dual = shapes[i].use_texture > 9.5f;
    if (dual && !g_blend2) dual = 0;
    if (SUCCEEDED(g_ctx->Map(g_cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) {
        float cb[4] = { (float)screen_w, (float)screen_h, dual ? 1.0f : 0.0f, 0 };
        memcpy(map.pData, cb, sizeof(cb));
        g_ctx->Unmap(g_cb, 0);
    }

    g_ctx->IASetInputLayout(g_layout);
    g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11Buffer *vbs[2]    = { g_quad, g_inst };
    UINT          strides[2] = { 2 * sizeof(float), sizeof(Shape) };
    UINT          offsets[2] = { 0, 0 };
    g_ctx->IASetVertexBuffers(0, 2, vbs, strides, offsets);

    g_ctx->VSSetShader(g_vs, NULL, 0);
    g_ctx->VSSetConstantBuffers(0, 1, &g_cb);
    g_ctx->PSSetShader(g_ps, NULL, 0);
    g_ctx->PSSetConstantBuffers(0, 1, &g_cb);
    g_ctx->PSSetSamplers(0, 1, &g_samp);

    // Glyphes sur t0, icones sur t1, preview sur t2, miniatures sur t3 (handles -> vues).
    ID3D11ShaderResourceView *srvs[4] = {
        (g_atlas      > 0 && g_atlas      < MAX_RTEX) ? g_textures[g_atlas].srv      : NULL,
        (g_icon_atlas > 0 && g_icon_atlas < MAX_RTEX) ? g_textures[g_icon_atlas].srv : NULL,
        (g_preview    > 0 && g_preview    < MAX_RTEX) ? g_textures[g_preview].srv    : NULL,
        (g_thumbs     > 0 && g_thumbs     < MAX_RTEX) ? g_textures[g_thumbs].srv     : NULL,
    };
    g_ctx->PSSetShaderResources(0, 4, srvs);

    float blend_factor[4] = { 0, 0, 0, 0 };
    g_ctx->OMSetBlendState(dual ? g_blend2 : g_blend, blend_factor, 0xFFFFFFFF);
    g_ctx->RSSetState(g_rast);

    g_ctx->DrawInstanced(6, (UINT)count, 0, 0);
}
