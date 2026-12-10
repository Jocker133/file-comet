#include "theme.h"

// Palettes nommees d'apres des etoiles. Toutes "sombres" :
// le texte reste clair, donc lisible aussi bien sur le fond que sur la surbrillance
// de selection (pas besoin d'inverser le texte selon l'etat de la ligne).
const Theme g_themes[] = {
    {
        .name = "Vega",                           // clair (#F8F8F8 / blanc / bleu-violet)
        .base       = { 0.973f, 0.973f, 0.973f, 1.0f },  // chrome (barre d'onglets) = #F8F8F8
        .sidebar    = { 0.973f, 0.973f, 0.973f, 1.0f },  // sidebar = #F8F8F8
        .panel      = { 1.00f, 1.00f, 1.00f, 1.0f },     // liste/contenu = blanc
        // Accent = #4B54C6, bleu-violet. Les quatre autres palettes avaient deja le leur ; cette
        // palette-ci, qui est celle par defaut en clair, portait encore le cyan systeme #00ADEE
        // -- la couleur que l'oeil associe a l'Explorateur avant meme d'avoir lu quoi que ce soit.
        // Une couleur d'accent n'est pas un detail de palette : c'est la signature qu'on retient
        // d'une application. Autant qu'elle soit la notre.
        .accent     = { 0.294f, 0.329f, 0.776f, 1.0f },
        .accent_dim = { 0.898f, 0.906f, 0.976f, 1.0f },  // teinte douce (survol/courant)
        .hover      = { 0.294f, 0.329f, 0.776f, 0.10f }, // voile accent au survol
        .stripe       = { 0.00f, 0.00f, 0.00f, 0.045f },  // voile NOIR : sur blanc, 255 -> 250
        .row_rule     = { 0.00f, 0.00f, 0.00f, 0.07f },   // 255 -> 247
        .scroll_track = { 0.00f, 0.00f, 0.00f, 0.0f },    // piste invisible en clair
        .menu_bg    = { 0.973f, 0.973f, 0.973f, 1.0f },  // menus/popups = #F8F8F8
        .separator  = { 0.78f, 0.78f, 0.80f, 1.0f },     // #C7C7CC -- valeur historique
        .text       = { 0.13f, 0.13f, 0.14f, 1.0f },     // quasi noir neutre
        .text_dim   = { 0.40f, 0.40f, 0.42f, 1.0f },
        .text_faint = { 0.58f, 0.58f, 0.60f, 1.0f },
        // dir/file valent text dans TOUS les themes : un nom de dossier reste un nom, l'icone
        // seule porte la couleur. Les themes sombres teintaient les noms (or, cyan, menthe) --
        // le meme dossier changeait de couleur en changeant de palette, alors que la lisibilite
        // demande l'inverse : clair sur sombre, sombre sur clair, et rien de plus.
        .dir        = { 0.13f, 0.13f, 0.14f, 1.0f },
        .file       = { 0.13f, 0.13f, 0.14f, 1.0f },
    },
    {
        .name = "Umbra",                          // bleu-gris (sombre)
        .base       = { 0.10f, 0.11f, 0.14f, 1.0f },
        .sidebar    = { 0.15f, 0.16f, 0.20f, 1.0f },
        .panel      = { 0.13f, 0.14f, 0.17f, 1.0f },
        .accent     = { 0.26f, 0.42f, 0.66f, 1.0f },
        .accent_dim = { 0.20f, 0.34f, 0.55f, 1.0f },
        .hover      = { 1.0f, 1.0f, 1.0f, 0.08f },
        .stripe       = { 1.0f, 1.0f, 1.0f, 0.0044f },   // voile BLANC : sur 28, +6 niveaux
        .row_rule     = { 1.0f, 1.0f, 1.0f, 0.008f },    // +8 niveaux (etait 0,07 -> +53)
        .scroll_track = { 1.0f, 1.0f, 1.0f, 0.03f },     // la piste, elle, doit se voir
        .menu_bg    = { 0.18f, 0.19f, 0.23f, 1.0f },
        .separator  = { 0.30f, 0.32f, 0.38f, 1.0f },     // bien SOUS text_dim (0.70)
        .text       = { 0.90f, 0.90f, 0.95f, 1.0f },
        .text_dim   = { 0.70f, 0.72f, 0.78f, 1.0f },
        .text_faint = { 0.58f, 0.60f, 0.66f, 1.0f },
        .dir        = { 0.90f, 0.90f, 0.95f, 1.0f },
        .file       = { 0.90f, 0.90f, 0.95f, 1.0f },
    },
    {
        .name = "Sirius",                         // bleu froid, accent vif
        .base       = { 0.07f, 0.09f, 0.13f, 1.0f },
        .sidebar    = { 0.10f, 0.13f, 0.19f, 1.0f },
        .panel      = { 0.09f, 0.11f, 0.16f, 1.0f },
        .accent     = { 0.18f, 0.50f, 0.80f, 1.0f },
        .accent_dim = { 0.14f, 0.36f, 0.58f, 1.0f },
        .hover      = { 1.0f, 1.0f, 1.0f, 0.08f },
        .stripe       = { 1.0f, 1.0f, 1.0f, 0.0044f },   // voile BLANC : sur 28, +6 niveaux
        .row_rule     = { 1.0f, 1.0f, 1.0f, 0.008f },    // +8 niveaux (etait 0,07 -> +53)
        .scroll_track = { 1.0f, 1.0f, 1.0f, 0.03f },     // la piste, elle, doit se voir
        .menu_bg    = { 0.12f, 0.16f, 0.22f, 1.0f },
        .separator  = { 0.24f, 0.30f, 0.38f, 1.0f },
        .text       = { 0.88f, 0.92f, 0.97f, 1.0f },
        .text_dim   = { 0.66f, 0.72f, 0.80f, 1.0f },
        .text_faint = { 0.52f, 0.58f, 0.68f, 1.0f },
        .dir        = { 0.88f, 0.92f, 0.97f, 1.0f },
        .file       = { 0.88f, 0.92f, 0.97f, 1.0f },
    },
    {
        .name = "Pollux",                         // gris chaud, accent ambre
        .base       = { 0.13f, 0.12f, 0.10f, 1.0f },
        .sidebar    = { 0.19f, 0.17f, 0.14f, 1.0f },
        .panel      = { 0.16f, 0.15f, 0.12f, 1.0f },
        .accent     = { 0.72f, 0.48f, 0.18f, 1.0f },
        .accent_dim = { 0.48f, 0.32f, 0.14f, 1.0f },
        .hover      = { 1.0f, 1.0f, 1.0f, 0.07f },
        .stripe       = { 1.0f, 1.0f, 1.0f, 0.0044f },   // voile BLANC : sur 28, +6 niveaux
        .row_rule     = { 1.0f, 1.0f, 1.0f, 0.008f },    // +8 niveaux (etait 0,07 -> +53)
        .scroll_track = { 1.0f, 1.0f, 1.0f, 0.03f },     // la piste, elle, doit se voir
        .menu_bg    = { 0.22f, 0.20f, 0.16f, 1.0f },
        .separator  = { 0.34f, 0.31f, 0.26f, 1.0f },
        .text       = { 0.95f, 0.93f, 0.88f, 1.0f },
        .text_dim   = { 0.80f, 0.76f, 0.68f, 1.0f },
        .text_faint = { 0.66f, 0.62f, 0.54f, 1.0f },
        .dir        = { 0.95f, 0.93f, 0.88f, 1.0f },
        .file       = { 0.95f, 0.93f, 0.88f, 1.0f },
    },
    {
        .name = "Eridanus",                       // vert-sarcelle
        .base       = { 0.08f, 0.12f, 0.12f, 1.0f },
        .sidebar    = { 0.11f, 0.17f, 0.17f, 1.0f },
        .panel      = { 0.10f, 0.15f, 0.15f, 1.0f },
        .accent     = { 0.16f, 0.55f, 0.50f, 1.0f },
        .accent_dim = { 0.12f, 0.38f, 0.35f, 1.0f },
        .hover      = { 1.0f, 1.0f, 1.0f, 0.08f },
        .stripe       = { 1.0f, 1.0f, 1.0f, 0.0044f },   // voile BLANC : sur 28, +6 niveaux
        .row_rule     = { 1.0f, 1.0f, 1.0f, 0.008f },    // +8 niveaux (etait 0,07 -> +53)
        .scroll_track = { 1.0f, 1.0f, 1.0f, 0.03f },     // la piste, elle, doit se voir
        .menu_bg    = { 0.13f, 0.20f, 0.20f, 1.0f },
        .separator  = { 0.24f, 0.33f, 0.32f, 1.0f },
        .text       = { 0.88f, 0.95f, 0.93f, 1.0f },
        .text_dim   = { 0.66f, 0.78f, 0.75f, 1.0f },
        .text_faint = { 0.52f, 0.64f, 0.62f, 1.0f },
        .dir        = { 0.88f, 0.95f, 0.93f, 1.0f },
        .file       = { 0.88f, 0.95f, 0.93f, 1.0f },
    },
    {
        // Le pendant neutre d'Umbra : des gris SANS teinte, un accent bleu-cyan. Deux niveaux
        // de texte seulement a l'ecran (clair pour les noms, gris pour tout le reste), d'ou un
        // texte "tres attenue" a peine en dessous de l'attenue.
        .name = "Penumbra",                       // gris neutre (sombre)
        .base       = { 0.1216f, 0.1333f, 0.1373f, 1.0f },   // #1F2223 : barre d'onglets, en-tetes
        .sidebar    = { 0.1216f, 0.1333f, 0.1373f, 1.0f },   // #1F2223
        .panel      = { 0.0980f, 0.1059f, 0.1098f, 1.0f },   // #191B1C : la liste
        .accent     = { 0.0000f, 0.4745f, 0.6510f, 1.0f },   // #0079A6
        .accent_dim = { 0.0392f, 0.3255f, 0.4353f, 1.0f },   // #0A536F : l'accent a 60 % sur la liste
        .hover      = { 1.0f, 1.0f, 1.0f, 0.08f },
        .stripe       = { 0.1216f, 0.1333f, 0.1412f, 1.0f }, // #1F2224 OPAQUE : dessine sous tout le reste
        .row_rule     = { 1.0f, 1.0f, 1.0f, 0.008f },
        .scroll_track = { 1.0f, 1.0f, 1.0f, 0.03f },
        .menu_bg    = { 0.1216f, 0.1333f, 0.1373f, 1.0f },   // #1F2223 : popups = barre laterale
        .separator  = { 0.1686f, 0.1882f, 0.1882f, 1.0f },   // #2B3030
        .text       = { 0.8667f, 0.8706f, 0.8784f, 1.0f },   // #DDDEE0
        .text_dim   = { 0.4196f, 0.4392f, 0.4706f, 1.0f },   // #6B7078
        .text_faint = { 0.3529f, 0.3686f, 0.3961f, 1.0f },   // #5A5E65
        .dir        = { 0.8667f, 0.8706f, 0.8784f, 1.0f },
        .file       = { 0.8667f, 0.8706f, 0.8784f, 1.0f },
    },
};

const int g_theme_count = (int)(sizeof(g_themes) / sizeof(g_themes[0]));

Color theme_stripe(const Theme *th, int pct) {
    Color s = th->stripe;
    if (pct <= 100) return s;
    float f = (float)pct / 100.0f;
    if (s.a >= 0.999f) {
        const Color p = th->panel;
        float c[3] = { p.r + (s.r - p.r) * f, p.g + (s.g - p.g) * f, p.b + (s.b - p.b) * f };
        for (int i = 0; i < 3; i++) c[i] = c[i] < 0.0f ? 0.0f : (c[i] > 1.0f ? 1.0f : c[i]);
        s.r = c[0]; s.g = c[1]; s.b = c[2];
        return s;
    }
    s.a *= f;
    if (s.a > 1.0f) s.a = 1.0f;
    return s;
}

Color theme_accent_text(const Theme *th) {
    float lum = 0.299f * th->panel.r + 0.587f * th->panel.g + 0.114f * th->panel.b;
    if (lum >= 0.5f) return th->accent;
    const float w = 0.45f;   // 45 % de blanc : le bleu reste un bleu, mais il sort du fond
    Color c = { th->accent.r * (1.0f - w) + w, th->accent.g * (1.0f - w) + w,
                th->accent.b * (1.0f - w) + w, 1.0f };
    return c;
}

Color theme_hover_fill(const Theme *th) {
    const float a = 0.40f;   // 40 % d'accent sur le fond du panneau
    Color c = { th->panel.r * (1.0f - a) + th->accent.r * a,
                th->panel.g * (1.0f - a) + th->accent.g * a,
                th->panel.b * (1.0f - a) + th->accent.b * a, 1.0f };
    return c;
}

Color theme_hover_ink(const Theme *th) {
    Color f = theme_hover_fill(th);
    float lum = 0.299f * f.r + 0.587f * f.g + 0.114f * f.b;
    if (lum < 0.5f) return th->text;
    // Nominal FONCE : l'anticrenelage d'un petit glyphe l'eclaircit a l'ecran.
    Color c = { th->accent.r * 0.33f, th->accent.g * 0.33f, th->accent.b * 0.33f, 1.0f };
    return c;
}
