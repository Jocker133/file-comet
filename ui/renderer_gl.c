// Backend OPENGL du renderer (voir renderer.h pour le contrat). Possede le contexte WGL,
// la presentation (SwapBuffers + vsync), les textures et le pipeline instancie.
// NB : un backend Direct3D 11 (renderer_d3d11.cpp) implemente la meme API ; un seul des
// deux est compile dans build.bat (D3D11 par defaut). Ce backend-ci sert de base au futur
// portage Linux -- D3D est propre a Windows, GL est portable. build-gl.bat le construit
// (build\FileComet-gl.exe) pour verifier qu'il suit l'interface : sans compilation
// reguliere, un backend hors build derive en silence.
//
// ECART CONNU AVEC LE BACKEND D3D11 : le blending GAMMA-CORRECT.
// La version D3D11 (RENDERER_SRGB) presente sa cible en sRGB : le materiel convertit
// sRGB <-> lineaire, les melanges alpha se calculent en LINEAIRE (physiquement juste), et
// le shader linearise les couleurs de theme (courbe sRGB) avant ecriture. Ici, les melanges se
// font directement en sRGB. Consequence MESUREE (diff pixel des deux binaires sur la meme
// vue) : les aplats sont identiques, l'ecart se concentre sur les bords ANTI-ALIASES
// (glyphes, icones, filets) -- exactement la ou l'alpha intervient. ~4,6 % des pixels.
// Pour combler : demander un format de pixel sRGB (chemin d'extension WGL_ARB_pixel_format,
// donc fenetre factice + wglChoosePixelFormatARB -- le ChoosePixelFormat historique utilise
// plus bas ne sait pas l'exprimer), puis glEnable(GL_FRAMEBUFFER_SRGB) et ajouter la
// linearisation dans le fragment shader. Sous Linux l'equivalent passe par GLX/EGL.

#include "renderer.h"

void (*renderer_log)(const char *fmt, ...) = 0;   // cf. renderer.h (ce backend ne journalise pas)
#include "gl_loader.h"
#include <stdio.h>
#include <stddef.h>   // offsetof
#include <stdlib.h>
#include <assert.h>

#pragma comment(lib, "opengl32.lib")   // OpenGL 1.1 + wgl*, le reste via gl_loader

static HWND  g_hwnd_r = NULL;
static HDC   g_hdc    = NULL;
static HGLRC g_glrc   = NULL;

typedef BOOL (WINAPI *wglSwapIntervalEXT_t)(int interval);
static wglSwapIntervalEXT_t g_swap_interval = NULL;   // vsync (extension WGL, peut manquer)

static GLuint g_program       = 0;
static GLuint g_vao           = 0;
static GLuint g_quad_vbo      = 0;   // geometrie partagee (un carre unite)
static GLuint g_instance_vbo  = 0;   // une Shape par instance
static GLint  g_u_screen      = -1;  // uniform u_screen
static GLint  g_u_dual        = -1;  // uniform u_dual (melange a deux sources, cf. renderer_draw)
static GLint  g_u_atlas       = -1;  // uniform sampler u_atlas (glyphes)
static GLint  g_u_icons       = -1;  // uniform sampler u_icons (icones RGBA)
static GLint  g_u_preview     = -1;  // uniform sampler u_preview (image inspector)
static GLint  g_u_thumbs      = -1;  // uniform sampler u_thumbs (atlas des miniatures)
static GLuint g_atlas         = 0;   // texture de l'atlas de glyphes
static GLuint g_icon_atlas    = 0;   // texture de l'atlas d'icones
static GLuint g_preview       = 0;   // texture de l'image de preview
static GLuint g_thumbs        = 0;   // texture de l'atlas des MINIATURES (vue grille)

#ifndef GL_TEXTURE1
#define GL_TEXTURE1 0x84C1
#endif
#ifndef GL_TEXTURE2
#define GL_TEXTURE2 0x84C2
#endif
#ifndef GL_TEXTURE3
#define GL_TEXTURE3 0x84C3
#endif
#ifndef GL_RGBA8
#define GL_RGBA8 0x8058
#endif
#ifndef GL_BGRA
#define GL_BGRA 0x80E1
#endif
#ifndef GL_LINEAR_MIPMAP_LINEAR
#define GL_LINEAR_MIPMAP_LINEAR 0x2703
#endif

#ifndef GL_ONE_MINUS_SRC1_COLOR
#define GL_ONE_MINUS_SRC1_COLOR 0x88FA            // GL 3.3 (ARB_blend_func_extended), absent de gl.h 1.1
#endif

// glGenerateMipmap est moderne (absent de gl.h 1.1) : charge a la main comme le reste.
typedef void (__stdcall *PFN_glGenerateMipmap_)(GLenum target);
static PFN_glGenerateMipmap_ p_genmip;

// Format memorise par handle de texture (l'upload GL a besoin du format des pixels).
typedef struct TexInfo { GLuint id; int format; } TexInfo;
static TexInfo g_texinfo[32];
static int     g_texinfo_n = 0;

static int tex_format(GLuint id) {
    for (int i = 0; i < g_texinfo_n; i++) if (g_texinfo[i].id == id) return g_texinfo[i].format;
    return RTEX_R8;
}

static GLuint compile_shader(GLenum type, const char *src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);

    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetShaderInfoLog(s, sizeof(log), NULL, log);
        printf("Erreur compilation shader:\n%s\n", log);
        assert(0 && "shader compile failed");
    }
    return s;
}

static GLuint link_program(GLuint vs, GLuint fs) {
    GLuint p = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glLinkProgram(p);

    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetProgramInfoLog(p, sizeof(log), NULL, log);
        printf("Erreur link programme:\n%s\n", log);
        assert(0 && "program link failed");
    }
    return p;
}

// Construit le pipeline (shaders + VAO + VBOs). Appele par renderer_create.
static void renderer_init_pipeline(void) {
    const char *vs_src =
        "#version 330 core\n"
        "layout(location = 0) in vec2  a_corner;\n"
        "layout(location = 1) in vec4  a_rect;\n"
        "layout(location = 2) in vec4  a_color;\n"
        "layout(location = 3) in vec4  a_radius;\n"
        "layout(location = 4) in vec4  a_clip;\n"
        "layout(location = 5) in vec4  a_uv;\n"       // u0,v0,u1,v1
        "layout(location = 6) in float a_use_tex;\n"
        "uniform vec2 u_screen;\n"
        "out vec4  v_color;\n"
        "out vec2  v_local;\n"
        "out vec2  v_halfsize;\n"
        "out vec4  v_radius;\n"
        "out vec2  v_pixel;\n"
        "out vec4  v_clip;\n"
        "out vec2  v_uv;\n"
        "out float v_use_tex;\n"
        "void main() {\n"
        "    vec2 px  = a_rect.xy + a_corner * a_rect.zw;\n"
        "    vec2 ndc = vec2(px.x / u_screen.x * 2.0 - 1.0,\n"
        "                    1.0 - px.y / u_screen.y * 2.0);\n"
        "    gl_Position = vec4(ndc, 0.0, 1.0);\n"
        "    v_color    = a_color;\n"
        "    v_halfsize = a_rect.zw * 0.5;\n"
        "    v_local    = (a_corner - 0.5) * a_rect.zw;\n"
        // Mode 6 (SEGMENT) : a_radius transporte les points bruts P0/P1, pas un rayon -> ne
        // pas l'ecreter a la demi-taille, sinon les extremites du trait sont deplacees.
        "    float m    = min(v_halfsize.x, v_halfsize.y);\n"
        "    v_radius   = (a_use_tex > 5.5) ? a_radius : min(a_radius, vec4(m));\n"
        "    v_pixel    = px;\n"
        "    v_clip     = a_clip;\n"
        "    v_uv       = mix(a_uv.xy, a_uv.zw, a_corner);\n"   // interpole les UV
        "    v_use_tex  = a_use_tex;\n"
        "}\n";

    const char *fs_src =
        "#version 330 core\n"
        "in vec4  v_color;\n"
        "in vec2  v_local;\n"
        "in vec2  v_halfsize;\n"
        "in vec4  v_radius;\n"
        "in vec2  v_pixel;\n"
        "in vec4  v_clip;\n"
        "in vec2  v_uv;\n"
        "in float v_use_tex;\n"
        "uniform sampler2D u_atlas;\n"
        "uniform sampler2D u_icons;\n"
        "uniform sampler2D u_preview;\n"
        "uniform sampler2D u_thumbs;\n"
        "uniform float u_dual;\n"   // 1 = texte ClearType dans l'image : melange a deux sources
        "layout(location = 0, index = 0) out vec4 frag_color;\n"   // melange a deux sources (cf. main)
        "layout(location = 0, index = 1) out vec4 frag_blend;\n"
        "float sd_round_box(vec2 p, vec2 b, vec4 r) {\n"
        "    // Choix du rayon selon le coin ou se trouve p (r = tl, tr, br, bl).\n"
        "    float rr = (p.x > 0.0) ? ((p.y > 0.0) ? r.z : r.y) : ((p.y > 0.0) ? r.w : r.x);\n"
        "    vec2 q = abs(p) - b + rr;\n"
        "    return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - rr;\n"
        "}\n"
        "vec4 shade(inout vec3 sub) {\n"
        "    vec2 duvx = dFdx(v_uv), duvy = dFdy(v_uv);\n"   // AVANT tout discard ou branche
        "    if (v_pixel.x < v_clip.x || v_pixel.x > v_clip.x + v_clip.z ||\n"
        "        v_pixel.y < v_clip.y || v_pixel.y > v_clip.y + v_clip.w)\n"
        "        discard;\n"
        "    if (v_use_tex > 9.5) {\n"   // glyphe SOUS-PIXEL (ClearType) : une couverture par canal
        "        vec3 c = v_color.a * texture(u_atlas, v_uv).rgb;\n"
        "        float m = max(c.r, max(c.g, c.b));\n"
        "        if (m <= 0.0) discard;\n"
        "        sub = c;\n"
        "        return vec4(v_color.rgb, m);\n"
        "    }\n"
        "    if (v_use_tex > 8.5) {\n"   // glyphe COULEUR (emoji) : couleurs premultipliees dans l'atlas
        "        vec4 t = texture(u_atlas, v_uv);\n"
        "        float a = v_color.a * t.a;\n"
        "        if (a <= 0.0) discard;\n"
        "        return vec4(t.rgb / max(t.a, 1e-4), a);\n"
        "    }\n"
        "    if (v_use_tex > 7.5) {\n"   // MINIATURE (vue grille) : atlas dedie, l'alpha de la shape module
        // Pixels nets a l'agrandissement, bornes a la vignette : meme formule que le backend D3D11.
        "        vec2 sz = vec2(textureSize(u_thumbs, 0));\n"
        "        vec2 q  = v_uv * sz - 0.5;\n"
        "        vec2 w  = max(min(abs(duvx * sz) + abs(duvy * sz), vec2(1.0)), vec2(1e-4));\n"
        "        vec2 f  = fract(q);\n"
        "        q = (q - f) + clamp((f - 0.5) / w + 0.5, 0.0, 1.0);\n"
        "        q = clamp(q, v_radius.xy * sz, max(v_radius.zw * sz - 1.0, v_radius.xy * sz));\n"
        "        vec4 t = textureGrad(u_thumbs, (q + 0.5) / sz, duvx, duvy);\n"
        "        float a = v_color.a * t.a;\n"
        "        if (a <= 0.0) discard;\n"
        "        return vec4(t.rgb, a);\n"
        "    }\n"
        "    if (v_use_tex > 6.5) {\n"   // CONTOUR de rect arrondi : trait AA (demi-epaisseur uv.x)
        "        float d = sd_round_box(v_local, v_halfsize, v_radius);\n"   // geometrie ELARGIE (cf. push_ring4)
        "        float a = v_color.a * (1.0 - smoothstep(0.0, 1.0, abs(d + v_uv.y) + 0.5 - v_uv.x));\n"
        "        if (a <= 0.0) discard;\n"
        "        return vec4(v_color.rgb, a);\n"
        "    }\n"
        "    if (v_use_tex > 5.5) {\n"   // SEGMENT : trait AA de P0 (radius.xy) a P1 (radius.zw)
        "        vec2 ba = v_radius.zw - v_radius.xy;\n"
        "        vec2 pa = v_pixel - v_radius.xy;\n"
        "        float hseg = clamp(dot(pa, ba) / max(dot(ba, ba), 1e-4), 0.0, 1.0);\n"
        "        float d = length(pa - ba * hseg) - v_uv.x;\n"   // demi-epaisseur dans uv.x
        "        float a = v_color.a * (1.0 - smoothstep(0.0, 1.0, d));\n"
        "        if (a <= 0.0) discard;\n"
        "        return vec4(v_color.rgb, a);\n"
        "    }\n"
        "    if (v_use_tex > 4.5) {\n"   // DAMIER de transparence (procedural ; case dans tex_u0)
        "        float cell = max(v_uv.x, 4.0);\n"
        "        float k = mod(floor(v_pixel.x / cell) + floor(v_pixel.y / cell), 2.0);\n"
        "        vec3 c = v_color.rgb * (k < 0.5 ? 1.0 : 0.93);\n"
        "        return vec4(c, v_color.a);\n"
        "    }\n"
        "    if (v_use_tex > 3.5) {\n"   // image de PREVIEW
        // Lisse -> pixels nets en agrandissant : meme formule que le backend D3D11.
        "        vec2 sz = vec2(textureSize(u_preview, 0));\n"
        "        vec2 q  = v_uv * sz - 0.5;\n"
        "        vec2 w  = max(min(abs(duvx * sz) + abs(duvy * sz), vec2(1.0)), vec2(1e-4));\n"
        "        vec2 f  = fract(q);\n"
        "        q = (q - f) + clamp((f - 0.5) / w + 0.5, 0.0, 1.0);\n"
        "        vec4 t = textureGrad(u_preview, (q + 0.5) / sz, duvx, duvy);\n"
        "        float a = v_color.a * t.a;\n"
        "        if (a <= 0.0) discard;\n"
        "        return vec4(t.rgb, a);\n"
        "    }\n"
        "    if (v_use_tex > 2.5) {\n"   // OMBRE portee (halo doux ; flou dans tex_u0)
        "        float blur = max(v_uv.x, 0.5);\n"
        "        float d = sd_round_box(v_local, v_halfsize - blur, v_radius);\n"
        "        float t = clamp(1.0 - (d + blur) / (2.0 * blur), 0.0, 1.0);\n"
        "        float a = v_color.a * t * t;\n"
        "        if (a <= 0.003) discard;\n"
        "        return vec4(v_color.rgb, a);\n"
        "    }\n"
        "    if (v_use_tex > 1.5) {\n"                              // icone : texture RGBA
        "        vec4 t = texture(u_icons, v_uv);\n"
        "        float a = v_color.a * t.a;\n"
        "        if (a <= 0.0) discard;\n"
        "        return vec4(v_color.rgb * t.rgb, a);\n"
        "    }\n"
        "    float alpha;\n"
        "    if (v_use_tex > 0.5) {\n"
        "        alpha = v_color.a * texture(u_atlas, v_uv).a;\n"   // couverture du glyphe
        "    } else {\n"
        "        float d = sd_round_box(v_local, v_halfsize, v_radius);\n"
        "        alpha = v_color.a * (1.0 - smoothstep(0.0, 1.0, d));\n"
        "    }\n"
        "    if (alpha <= 0.0) discard;\n"
        "    return vec4(v_color.rgb, alpha);\n"
        "}\n"
        "void main() {\n"   // resultat = frag_color + fond * (1 - frag_blend), canal par canal
        "    vec3 sub = vec3(-1.0);\n"
        "    vec4 c = shade(sub);\n"
        "    if (u_dual < 0.5) { frag_color = c; frag_blend = vec4(c.a); return; }\n"   // melange habituel
        "    vec3 k = (sub.x < 0.0) ? vec3(c.a) : sub;\n"
        "    frag_color = vec4(c.rgb * k, c.a);\n"
        "    frag_blend = vec4(k, c.a);\n"
        "}\n";

    GLuint vs = compile_shader(GL_VERTEX_SHADER, vs_src);
    GLuint fs = compile_shader(GL_FRAGMENT_SHADER, fs_src);
    g_program = link_program(vs, fs);
    glDeleteShader(vs);
    glDeleteShader(fs);

    g_u_screen  = glGetUniformLocation(g_program, "u_screen");
    g_u_dual    = glGetUniformLocation(g_program, "u_dual");
    g_u_atlas   = glGetUniformLocation(g_program, "u_atlas");
    g_u_icons   = glGetUniformLocation(g_program, "u_icons");
    g_u_preview = glGetUniformLocation(g_program, "u_preview");
    g_u_thumbs  = glGetUniformLocation(g_program, "u_thumbs");

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);   // a deux sources s'il y a du ClearType (renderer_draw)

    float quad[] = {
        0.0f, 0.0f,   1.0f, 0.0f,   1.0f, 1.0f,
        0.0f, 0.0f,   1.0f, 1.0f,   0.0f, 1.0f,
    };

    glGenVertexArrays(1, &g_vao);
    glBindVertexArray(g_vao);

    glGenBuffers(1, &g_quad_vbo);
    glBindBuffer(GL_ARRAY_BUFFER, g_quad_vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), (void *)0);

    glGenBuffers(1, &g_instance_vbo);
    glBindBuffer(GL_ARRAY_BUFFER, g_instance_vbo);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(Shape), (void *)offsetof(Shape, x));
    glVertexAttribDivisor(1, 1);
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(Shape), (void *)offsetof(Shape, r));
    glVertexAttribDivisor(2, 1);
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, sizeof(Shape), (void *)offsetof(Shape, radius_tl));
    glVertexAttribDivisor(3, 1);
    glEnableVertexAttribArray(4);
    glVertexAttribPointer(4, 4, GL_FLOAT, GL_FALSE, sizeof(Shape), (void *)offsetof(Shape, clip_x));
    glVertexAttribDivisor(4, 1);
    glEnableVertexAttribArray(5);
    glVertexAttribPointer(5, 4, GL_FLOAT, GL_FALSE, sizeof(Shape), (void *)offsetof(Shape, tex_u0));
    glVertexAttribDivisor(5, 1);
    glEnableVertexAttribArray(6);
    glVertexAttribPointer(6, 1, GL_FLOAT, GL_FALSE, sizeof(Shape), (void *)offsetof(Shape, use_texture));
    glVertexAttribDivisor(6, 1);

    glBindVertexArray(0);
}

// Meme contrat que le backend D3D11 : un echec ici laisse l'application sans fenetre, donc sans
// moyen de dire quoi que ce soit. On garde l'etape et le code du systeme pour l'appelant.
static char s_err[256] = "";
const char *renderer_last_error(void) { return s_err; }

static void rerr(const char *stage) {
    _snprintf_s(s_err, sizeof(s_err), _TRUNCATE, "%s (0x%08lX)", stage, (unsigned long)GetLastError());
}

// Rien a prechauffer ici : un contexte WGL exige le HDC de la fenetre, donc la fenetre. Le
// contrat existe quand meme, pour que les deux backends s'appellent pareil.
void renderer_prewarm(void) { }

// Melanges faits directement en sRGB (cf. l'ecart connu en tete de fichier).
int renderer_blends_linear(void) { return 0; }

int renderer_create(void *hwnd) {
    s_err[0] = 0;
    g_hwnd_r = (HWND)hwnd;
    g_hdc    = GetDC(g_hwnd_r);

    PIXELFORMATDESCRIPTOR pfd = {0};
    pfd.nSize      = sizeof(pfd);
    pfd.nVersion   = 1;
    pfd.dwFlags    = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;

    int pf = ChoosePixelFormat(g_hdc, &pfd);
    if (pf == 0) { rerr("choix du format de pixel OpenGL"); return 0; }
    SetPixelFormat(g_hdc, pf, &pfd);

    g_glrc = wglCreateContext(g_hdc);
    if (!g_glrc) { rerr("creation du contexte OpenGL"); return 0; }
    wglMakeCurrent(g_hdc, g_glrc);

    printf("OpenGL pret : %s\n", (const char *)glGetString(GL_VERSION));
    gl_load_functions();

    // vsync : cale la presentation de SwapBuffers sur le rafraichissement de l'ecran
    // (plus de tearing pendant les scrolls). Si l'extension est absente (vieux driver,
    // RDP), rien ne casse : le plafonnement logiciel ~60 FPS de la boucle reste seul.
    g_swap_interval = (wglSwapIntervalEXT_t)(void *)wglGetProcAddress("wglSwapIntervalEXT");
    if (g_swap_interval) g_swap_interval(1);

    p_genmip = (PFN_glGenerateMipmap_)wglGetProcAddress("glGenerateMipmap");
    if (!p_genmip) p_genmip = (PFN_glGenerateMipmap_)wglGetProcAddress("glGenerateMipmapEXT");

    renderer_init_pipeline();
    return 1;
}

void renderer_resize(int w, int h) {
    (void)w; (void)h;   // GL : le framebuffer par defaut suit la fenetre tout seul
}

void renderer_begin(int w, int h, float r, float g, float b, float a) {
    glViewport(0, 0, w, h);
    glClearColor(r, g, b, a);
    glClear(GL_COLOR_BUFFER_BIT);
}

void renderer_present(void) {
    SwapBuffers(g_hdc);
}

void renderer_set_vsync(int on) {
    if (g_swap_interval) g_swap_interval(on ? 1 : 0);
}

void renderer_destroy(void) {
    wglMakeCurrent(NULL, NULL);
    if (g_glrc) wglDeleteContext(g_glrc);
    g_glrc = NULL;
}

unsigned int renderer_texture_create(int w, int h, int format) {
    GLuint t = 0;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    if (format == RTEX_R8) {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, w, h, 0, GL_RED, GL_UNSIGNED_BYTE, NULL);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    } else if (format == RTEX_BGRA) {   // atlas de glyphes : lineaire, sans mips
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_BGRA, GL_UNSIGNED_BYTE, NULL);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    } else {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_BGRA, GL_UNSIGNED_BYTE, NULL);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
                        p_genmip ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
        if (p_genmip) p_genmip(GL_TEXTURE_2D);   // chaine de mips valide des le depart
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    if (g_texinfo_n < 32) { g_texinfo[g_texinfo_n].id = t; g_texinfo[g_texinfo_n].format = format; g_texinfo_n++; }
    return t;
}

void renderer_texture_update(unsigned int tex, int x, int y, int w, int h, const void *pixels) {
    glBindTexture(GL_TEXTURE_2D, tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    if (tex_format(tex) == RTEX_R8)
        glTexSubImage2D(GL_TEXTURE_2D, 0, x, y, w, h, GL_RED, GL_UNSIGNED_BYTE, pixels);
    else
        glTexSubImage2D(GL_TEXTURE_2D, 0, x, y, w, h, GL_BGRA, GL_UNSIGNED_BYTE, pixels);
}

void renderer_texture_gen_mips(unsigned int tex) {
    if (!p_genmip) return;
    glBindTexture(GL_TEXTURE_2D, tex);
    p_genmip(GL_TEXTURE_2D);
}

void renderer_texture_destroy(unsigned int tex) {
    GLuint t = (GLuint)tex;
    glDeleteTextures(1, &t);
    for (int i = 0; i < g_texinfo_n; i++)
        if (g_texinfo[i].id == t) { g_texinfo[i] = g_texinfo[--g_texinfo_n]; break; }
}

void renderer_set_atlas(unsigned int atlas_tex) {
    g_atlas = (GLuint)atlas_tex;
}

void renderer_set_icon_atlas(unsigned int icon_tex) {
    g_icon_atlas = (GLuint)icon_tex;
}

void renderer_set_preview(unsigned int preview_tex) {
    g_preview = (GLuint)preview_tex;
}

void renderer_set_thumbs(unsigned int thumbs_tex) {
    g_thumbs = (GLuint)thumbs_tex;
}

// Perte de device : notion propre a Direct3D (TDR, changement de carte, mise en veille).
// En OpenGL le contexte survit a ces evenements sauf extension de robustesse ; on ne
// signale donc jamais de perte, et la boucle de rendu ne re-cree rien.
int renderer_device_lost(void) {
    return 0;
}

void renderer_simulate_loss(int where) { (void)where; }   // pas de perte de device en GL

// Pas de scan direct connu en GL : la composition du bureau fait le travail.
int renderer_direct_scanout(void) { return 0; }
int renderer_present_repeat(void) { return 0; }
void renderer_keep_frames(int on) { (void)on; }
double renderer_vblank_interval_ms(void) { return -1.0; }

void renderer_draw(const Shape *shapes, int count, int screen_w, int screen_h) {
    if (count <= 0) return;

    glUseProgram(g_program);
    glUniform2f(g_u_screen, (float)screen_w, (float)screen_h);
    int dual = 0;   // du texte ClearType dans l'image ? (cf. le nuanceur)
    for (int i = 0; i < count && !dual; i++) dual = shapes[i].use_texture > 9.5f;
    glUniform1f(g_u_dual, dual ? 1.0f : 0.0f);
    if (dual) glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC1_COLOR);
    else      glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    // Atlas de glyphes sur l'unite 0, atlas d'icones sur l'unite 1.
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, g_atlas);
    glUniform1i(g_u_atlas, 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, g_icon_atlas);
    glUniform1i(g_u_icons, 1);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, g_preview);
    glUniform1i(g_u_preview, 2);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, g_thumbs);
    glUniform1i(g_u_thumbs, 3);

    glBindBuffer(GL_ARRAY_BUFFER, g_instance_vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(count * (int)sizeof(Shape)), shapes, GL_DYNAMIC_DRAW);

    glBindVertexArray(g_vao);
    glDrawArraysInstanced(GL_TRIANGLES, 0, 6, count);
    glBindVertexArray(0);
}
