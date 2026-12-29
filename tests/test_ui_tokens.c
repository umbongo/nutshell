#include "test_framework.h"
#include "ui_theme.h"
#include "theme.h"
#include "test_blend.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <dirent.h>
#include <ctype.h>

/* ===========================================================================
 * ui_theme_resolve() / ThemeTokens tests (Design-System Foundation, task 2)
 * ===========================================================================
 *
 * Two themes are dark (Onyx Synapse=0, Sage & Sand=2), two are light
 * (Onyx Light=1, Moss & Mist=3).  See src/core/ui_theme.c for the exact
 * intent-colour values and why each was tuned the way it was.
 */

#define MIN_CONTRAST 4.5

/* ---- Contrast ------------------------------------------------------------- */

/* text_main and text_dim must read at >= 4.5:1 against bg_primary,
 * bg_secondary and raised (bg_secondary shifted one UI_THEME_STEP
 * lighter/darker) in EVERY theme.  UI_THEME_STEP is now a fixed CIE L*
 * delta (6 units) rather than a relative-luminance delta, which keeps the
 * "raised" jump visually comparable across dark and light themes and lets
 * text_dim clear 4.5:1 on both polarities -- each theme's text_dim was
 * nudged just enough for this in src/core/ui_theme.c (see the comments
 * there for the before/after numbers). */
int test_ui_tokens_text_contrast_on_backgrounds(void)
{
    TEST_BEGIN();
    for (int i = 0; i < NUM_UI_THEMES; i++) {
        const ThemeColors *base = ui_theme_get(i);
        ThemeTokens tok;
        ui_theme_resolve(base, &tok);

        ASSERT_TRUE(theme_contrast(tok.text_main, tok.bg_primary.base) >= MIN_CONTRAST);
        ASSERT_TRUE(theme_contrast(tok.text_dim,  tok.bg_primary.base) >= MIN_CONTRAST);
        ASSERT_TRUE(theme_contrast(tok.text_main, tok.bg_secondary.base) >= MIN_CONTRAST);
        ASSERT_TRUE(theme_contrast(tok.text_dim,  tok.bg_secondary.base) >= MIN_CONTRAST);
        ASSERT_TRUE(theme_contrast(tok.text_main, tok.raised.base) >= MIN_CONTRAST);
        ASSERT_TRUE(theme_contrast(tok.text_dim,  tok.raised.base) >= MIN_CONTRAST);
    }
    TEST_END();
}

/* Each surface's resolved `label` -- whichever of white, bg_primary or
 * text_main has the best contrast against `base` (ui_theme_resolve's
 * resolve_label()) -- must read at >= 4.5:1 on accent and every intent
 * colour, in all four themes.  Each light theme now has its own accent
 * (spec section 1: Onyx Light 0x0A5FD6, Moss & Mist keeps 0x84A98C-family)
 * and Moss & Mist's accent was lightened slightly so its label clears the
 * bar too (see src/core/ui_theme.c). */
int test_ui_tokens_intent_label_contrast(void)
{
    TEST_BEGIN();
    for (int i = 0; i < NUM_UI_THEMES; i++) {
        const ThemeColors *base = ui_theme_get(i);
        ThemeTokens tok;
        ui_theme_resolve(base, &tok);

        ASSERT_TRUE(theme_contrast(tok.accent.label,  tok.accent.base)  >= MIN_CONTRAST);
        ASSERT_TRUE(theme_contrast(tok.success.label, tok.success.base) >= MIN_CONTRAST);
        ASSERT_TRUE(theme_contrast(tok.warning.label, tok.warning.base) >= MIN_CONTRAST);
        ASSERT_TRUE(theme_contrast(tok.danger.label,  tok.danger.base)  >= MIN_CONTRAST);
        ASSERT_TRUE(theme_contrast(tok.info.label,    tok.info.base)    >= MIN_CONTRAST);
        ASSERT_TRUE(theme_contrast(tok.link.label,    tok.link.base)    >= MIN_CONTRAST);
    }
    TEST_END();
}

/* text_dim_label -- the label to draw when text_dim itself is used as a
 * chip/badge background (e.g. the "SAFE" safety tag, task 10) -- must read
 * at >= 4.5:1 against text_dim in every theme, and be one of the three
 * documented candidates. */
int test_ui_tokens_text_dim_label_contrast(void)
{
    TEST_BEGIN();
    for (int i = 0; i < NUM_UI_THEMES; i++) {
        const ThemeColors *base = ui_theme_get(i);
        ThemeTokens tok;
        ui_theme_resolve(base, &tok);
        ASSERT_TRUE(theme_contrast(tok.text_dim_label, tok.text_dim) >= MIN_CONTRAST);
        ASSERT_TRUE(tok.text_dim_label == 0xFFFFFFu
                    || tok.text_dim_label == base->bg_primary
                    || tok.text_dim_label == base->text_main);
    }
    TEST_END();
}

/* label is always one of the three documented candidates. */
int test_ui_tokens_label_is_one_of_the_three_candidates(void)
{
    TEST_BEGIN();
    for (int i = 0; i < NUM_UI_THEMES; i++) {
        const ThemeColors *base = ui_theme_get(i);
        ThemeTokens tok;
        ui_theme_resolve(base, &tok);
        ThemeSurface surfaces[] = { tok.bg_primary, tok.bg_secondary, tok.raised,
                                     tok.accent, tok.success, tok.warning,
                                     tok.danger, tok.info, tok.link };
        for (size_t k = 0; k < sizeof(surfaces) / sizeof(surfaces[0]); k++) {
            unsigned int lbl = surfaces[k].label;
            ASSERT_TRUE(lbl == 0xFFFFFFu || lbl == base->bg_primary || lbl == base->text_main);
        }
    }
    TEST_END();
}

int test_ui_tokens_onyx_light_accent_contrast(void)
{
    TEST_BEGIN();
    const ThemeColors *base = ui_theme_get(ui_theme_find("Onyx Light"));
    ASSERT_EQ((int)base->accent, (int)0x0A5FD6);
    ThemeTokens tok;
    ui_theme_resolve(base, &tok);
    ASSERT_TRUE(theme_contrast(tok.accent.label, tok.accent.base) >= MIN_CONTRAST);
    TEST_END();
}

/* Onyx Synapse's accent used to be 0x007AFF -- a fully saturated signal
 * blue (R=0x00, B=0xFF) that glared against the 0x121212 ground.  It is now
 * a steel/denim blue of the same hue but roughly half the chroma; this test
 * pins the value and the properties that make it calm:
 *   - the channel spread (a stand-in for chroma) is well below 0x007AFF's,
 *     and the red channel is lifted off the floor;
 *   - CIE L* stays in the mid range, so it did not get brighter to
 *     compensate;
 *   - it still clears 4.5:1 against bg_primary (it is painted as a flat
 *     mark: the AI glyph, the command-block bar, the focus ring) and its
 *     resolved label clears 4.5:1 on it.
 * The chat block carries the same blue, so the AI avatar's sparkle glyph --
 * drawn with ns_tokens()->accent.label over chat.ai_accent in
 * chat_listview.c -- keeps its contrast. */
int test_ui_tokens_onyx_synapse_accent_calm(void)
{
    TEST_BEGIN();
    const ThemeColors *base = ui_theme_get(ui_theme_find("Onyx Synapse"));
    ASSERT_EQ((int)base->accent, (int)0x5C88C4);

    /* Calmer than the old 0x007AFF: less chroma, red lifted off zero. */
    unsigned int a = base->accent;
    unsigned int ar = (a >> 16) & 0xFF, ag = (a >> 8) & 0xFF, ab = a & 0xFF;
    unsigned int amax = ar > ag ? (ar > ab ? ar : ab) : (ag > ab ? ag : ab);
    unsigned int amin = ar < ag ? (ar < ab ? ar : ab) : (ag < ab ? ag : ab);
    ASSERT_TRUE(amax - amin < 0x80u);          /* old spread was the full 0xFF */
    ASSERT_TRUE(ar > 0x20u);                   /* old red channel was 0x00 */

    /* Not brighter: L* stays mid-range (old 0x007AFF was L* 53.1). */
    double lstar = theme_lstar(a);
    ASSERT_TRUE(lstar >= 48.0);
    ASSERT_TRUE(lstar <= 58.0);

    /* Readable as a flat mark on the dark ground, and its label on it. */
    ThemeTokens tok;
    ui_theme_resolve(base, &tok);
    ASSERT_TRUE(theme_contrast(a, base->bg_primary) >= MIN_CONTRAST);
    ASSERT_TRUE(theme_contrast(tok.accent.label, tok.accent.base) >= MIN_CONTRAST);

    /* The chat block speaks the same blue. */
    ASSERT_EQ((int)base->chat.user_bubble, (int)a);
    ASSERT_EQ((int)base->chat.ai_accent, (int)a);
    ASSERT_EQ((int)base->chat.thinking_border, (int)a);

    /* User-bubble text over that fill, and white over chat.send_btn, both
     * clear 4.5:1. (The Send key is `raised` since v1.3.40; the token stays.) */
    ASSERT_TRUE(theme_contrast(base->chat.user_text, base->chat.user_bubble) >= MIN_CONTRAST);
    ASSERT_TRUE(theme_contrast(0xFFFFFFu, base->chat.send_btn) >= MIN_CONTRAST);
    /* send_btn is a deeper shade of the accent, not the old 0x6BAAFF. */
    ASSERT_TRUE(theme_luminance(base->chat.send_btn) < theme_luminance(a));
    TEST_END();
}

/* Links must be readable and, on light themes, visibly darker than the
 * theme's own accent (spec section 1). */
int test_ui_tokens_link_darker_than_accent_on_light_themes(void)
{
    TEST_BEGIN();
    for (int i = 0; i < NUM_UI_THEMES; i++) {
        const ThemeColors *base = ui_theme_get(i);
        ThemeTokens tok;
        ui_theme_resolve(base, &tok);
        if (!tok.is_dark) {
            ASSERT_TRUE(theme_luminance(tok.link.base) < theme_luminance(tok.accent.base));
        }
    }
    TEST_END();
}

/* ---- Colour-by-role render-time contrast (AI reply markdown colour) ------ */

/* md_render.c paints two intent hues as flat text: base->link (the
 * "structure" hue -- headings, list/blockquote markers, table header text)
 * and base->info (the "code" hue -- inline code text, fenced-code left bar).
 * It paints them through ui_theme_md_role(), which starts at the hue and walks
 * it (2 L* at a time, away from the background) until it reads at least
 * UI_TEXT_MIN_RATIO (4.7) on every surface of its role: structure on
 * bg_primary, the table header fill and the selection tint over bg_primary;
 * code on bg_primary (the [EXEC] command text), chat.cmd_bg (inline code) and
 * the selection tint over both.
 * Falling back to text_main is only for a hue no shade of which can do it.
 *
 * The raw tokens alone fall short on bg_primary in two of the four themes
 * (Onyx Synapse: link 4.158, info 4.148; Sage & Sand: link 3.099, info
 * 3.095), and more on the other surfaces.  This test holds the resolved,
 * actually-painted colour to >= 4.5:1 on bg_primary, never the plain text
 * colour (the hue is kept), and >= 4.7:1 on every surface of its role. */
int test_ui_tokens_md_role_color_contrast(void)
{
    TEST_BEGIN();
    for (int i = 0; i < NUM_UI_THEMES; i++) {
        const ThemeColors *base = ui_theme_get(i);

        double link_c = theme_contrast(base->link, base->bg_primary);
        double info_c = theme_contrast(base->info, base->bg_primary);
        printf("  [md role colour] %-14s link=%.3f info=%.3f\n",
               base->name, link_c, info_c);

        unsigned int resolved_link = ui_theme_md_role(base, UI_MD_STRUCTURE);
        unsigned int resolved_info = ui_theme_md_role(base, UI_MD_CODE);

        /* What the renderer paints must clear 4.5:1 on bg_primary and stay
         * the theme's own hue: a legible shade of link/info, never the plain
         * text colour ("keep to the selected theme"). */
        ASSERT_TRUE(theme_contrast(resolved_link, base->bg_primary) >= MIN_CONTRAST);
        ASSERT_TRUE(theme_contrast(resolved_info, base->bg_primary) >= MIN_CONTRAST);
        ASSERT_TRUE(resolved_link != base->text_main);
        ASSERT_TRUE(resolved_info != base->text_main);

        /* The hue is held on every surface it is painted on, not only on
         * bg_primary: >= UI_TEXT_MIN_RATIO on each surface of its role. */
        ThemeTokens tok;
        ui_theme_resolve(base, &tok);
        unsigned int sel = ui_theme_sel_hue(&tok, 0);
        unsigned int dim_fill = test_blend(base->text_dim, base->bg_primary, UI_DIM_TINT_ALPHA);
        unsigned int sel_bgp = test_blend(sel, base->bg_primary, UI_SEL_ALPHA);
        unsigned int sel_cmd = test_blend(sel, base->chat.cmd_bg, UI_SEL_ALPHA);
        ASSERT_TRUE(theme_contrast(resolved_link, dim_fill) >= UI_TEXT_MIN_RATIO);
        ASSERT_TRUE(theme_contrast(resolved_link, sel_bgp) >= UI_TEXT_MIN_RATIO);
        ASSERT_TRUE(theme_contrast(resolved_info, base->chat.cmd_bg) >= UI_TEXT_MIN_RATIO);
        ASSERT_TRUE(theme_contrast(resolved_info, sel_cmd) >= UI_TEXT_MIN_RATIO);
        ASSERT_TRUE(theme_contrast(resolved_info, sel_bgp) >= UI_TEXT_MIN_RATIO);
        ASSERT_TRUE(theme_contrast(resolved_link, base->bg_primary) >= UI_TEXT_MIN_RATIO);
        ASSERT_TRUE(theme_contrast(resolved_info, base->bg_primary) >= UI_TEXT_MIN_RATIO);

        /* Hue preserved: the dominant channel of the shade is the dominant
         * channel of the original (a blue link stays blue, not grey). */
        unsigned int orig[2] = { base->link, base->info };
        unsigned int got[2]  = { resolved_link, resolved_info };
        for (int k = 0; k < 2; k++) {
            unsigned int oc[3] = { (orig[k] >> 16) & 0xFFu, (orig[k] >> 8) & 0xFFu, orig[k] & 0xFFu };
            unsigned int gc[3] = { (got[k] >> 16) & 0xFFu,  (got[k] >> 8) & 0xFFu,  got[k] & 0xFFu };
            int omax = 0, gmax = 0;
            for (int ch = 1; ch < 3; ch++) {
                if (oc[ch] > oc[omax]) omax = ch;
                if (gc[ch] > gc[gmax]) gmax = ch;
            }
            ASSERT_EQ(gmax, omax);
        }
    }
    TEST_END();
}

/* The three chat health colours (activity dot and word, one token per state)
 * must be told apart by lightness as well as hue, so the traffic-light
 * reading survives colour-vision deficiency: on every light theme they sit
 * at least 8 L* from each other and each still reads 4.5:1 on bg_primary.
 * Dark themes are not held to the spacing: their yellow, green and red
 * already differ widely in lightness (the lightness walk only ever squeezed
 * the light themes, which had to be darkened to reach 4.5:1). */
#define INDICATOR_MIN_LSTAR_GAP 8.0

int test_ui_tokens_light_indicators_distinct_lightness(void)
{
    TEST_BEGIN();
    int light_seen = 0;
    for (int i = 0; i < NUM_UI_THEMES; i++) {
        const ThemeColors *base = ui_theme_get(i);
        ThemeTokens tok;
        ui_theme_resolve(base, &tok);
        if (tok.is_dark) continue;
        light_seen++;
        unsigned int c[3] = { base->chat.indicator_green,
                              base->chat.indicator_yellow,
                              base->chat.indicator_red };
        static const char *const nm[3] = { "green", "yellow", "red" };
        for (int a = 0; a < 3; a++) {
            double cr = theme_contrast(c[a], base->bg_primary);
            printf("  [indicators] %-12s %-6s L*=%.1f on bg_primary %.2f\n",
                   base->name, nm[a], theme_lstar(c[a]), cr);
            ASSERT_TRUE(cr >= MIN_CONTRAST);
            for (int b = a + 1; b < 3; b++) {
                double gap = fabs(theme_lstar(c[a]) - theme_lstar(c[b]));
                if (gap < INDICATOR_MIN_LSTAR_GAP)
                    printf("  %s: %s and %s are only %.1f L* apart\n",
                           base->name, nm[a], nm[b], gap);
                ASSERT_TRUE(gap >= INDICATOR_MIN_LSTAR_GAP);
            }
        }
    }
    ASSERT_EQ(light_seen, 2);
    TEST_END();
}

/* ---- Derivation ------------------------------------------------------------ */

static int surface_derivation_ok(ThemeSurface s, unsigned int bg_primary, int step_dir)
{
    double lstar_base = theme_lstar(s.base);
    double lstar_hover = theme_lstar(s.hover);
    double lstar_pressed = theme_lstar(s.pressed);
    double lbase = theme_luminance(s.base);
    double ldisabled = theme_luminance(s.disabled);
    double lbg = theme_luminance(bg_primary);

    double dl_hover = lstar_hover - lstar_base;
    double dl_pressed = lstar_pressed - lstar_base;

    /* Direction: hover/pressed move the way `step_dir` says -- the theme's
     * polarity (lighten on dark, darken on light) for a neutral surface, or
     * "away from the label" for a filled one (see filled_step_dir) -- i.e.
     * step_dir times the delta must be >= 0. */
    if (dl_hover * step_dir < -1e-9) return 0;
    if (dl_pressed * step_dir < -1e-9) return 0;

    /* Magnitude: at least half of one L* step. */
    if (fabs(dl_hover) < UI_THEME_STEP / 2.0 - 1e-9) return 0;
    if (fabs(dl_pressed) < UI_THEME_STEP / 2.0 - 1e-9) return 0;

    /* disabled is closer to bg_primary than base is (or equal, for
     * bg_primary's own surface, where base == bg_primary already). */
    if (fabs(ldisabled - lbg) > fabs(lbase - lbg) + 1e-9) return 0;

    /* Never clip to pure black/white on any channel. */
    unsigned int vals[3] = { s.hover, s.pressed, s.disabled };
    for (int k = 0; k < 3; k++) {
        unsigned int r = (vals[k] >> 16) & 0xFFu;
        unsigned int g = (vals[k] >> 8) & 0xFFu;
        unsigned int b = vals[k] & 0xFFu;
        if (r == 0 || g == 0 || b == 0) return 0;
        if (r == 255 || g == 255 || b == 255) return 0;
    }
    return 1;
}

/* The expected step direction of a filled surface (accent and the four
 * filled intents): away from its label, so the label does not lose contrast on
 * hover or pressed. +1 lightens (label is darker than the base), -1 darkens. */
static int filled_step_dir(ThemeSurface s)
{
    return theme_lstar(s.label) < theme_lstar(s.base) ? 1 : -1;
}

int test_ui_tokens_derivation_all_surfaces(void)
{
    TEST_BEGIN();
    for (int i = 0; i < NUM_UI_THEMES; i++) {
        const ThemeColors *base = ui_theme_get(i);
        ThemeTokens tok;
        ui_theme_resolve(base, &tok);
        int step_dir = tok.is_dark ? 1 : -1;

        ASSERT_TRUE(surface_derivation_ok(tok.bg_primary, tok.bg_primary.base, step_dir));
        ASSERT_TRUE(surface_derivation_ok(tok.bg_secondary, tok.bg_primary.base, step_dir));
        ASSERT_TRUE(surface_derivation_ok(tok.raised, tok.bg_primary.base, step_dir));
        ASSERT_TRUE(surface_derivation_ok(tok.accent, tok.bg_primary.base, filled_step_dir(tok.accent)));
        ASSERT_TRUE(surface_derivation_ok(tok.success, tok.bg_primary.base, filled_step_dir(tok.success)));
        ASSERT_TRUE(surface_derivation_ok(tok.warning, tok.bg_primary.base, filled_step_dir(tok.warning)));
        ASSERT_TRUE(surface_derivation_ok(tok.danger, tok.bg_primary.base, filled_step_dir(tok.danger)));
        ASSERT_TRUE(surface_derivation_ok(tok.info, tok.bg_primary.base, filled_step_dir(tok.info)));
        ASSERT_TRUE(surface_derivation_ok(tok.link, tok.bg_primary.base, step_dir));
    }
    TEST_END();
}

/* A filled surface's label must keep (or gain) contrast on hover and
 * pressed, and clear 4.5:1 there, on every theme. */
int test_ui_tokens_filled_label_contrast_on_states(void)
{
    TEST_BEGIN();
    for (int i = 0; i < NUM_UI_THEMES; i++) {
        ThemeTokens tok;
        ui_theme_resolve(ui_theme_get(i), &tok);
        const ThemeSurface *filled[5] = { &tok.accent, &tok.success, &tok.warning,
                                          &tok.danger, &tok.info };
        for (int k = 0; k < 5; k++) {
            const ThemeSurface *s = filled[k];
            double c_base    = theme_contrast(s->label, s->base);
            double c_hover   = theme_contrast(s->label, s->hover);
            double c_pressed = theme_contrast(s->label, s->pressed);
            ASSERT_TRUE(c_hover >= c_base);
            ASSERT_TRUE(c_pressed >= c_base);
            ASSERT_TRUE(c_hover >= 4.5);
            ASSERT_TRUE(c_pressed >= 4.5);
        }
    }
    TEST_END();
}

int test_ui_tokens_raised_derived_from_bg_secondary(void)
{
    TEST_BEGIN();
    for (int i = 0; i < NUM_UI_THEMES; i++) {
        const ThemeColors *base = ui_theme_get(i);
        ThemeTokens tok;
        ui_theme_resolve(base, &tok);
        int step_dir = tok.is_dark ? 1 : -1;
        unsigned int expect = theme_shift_lightness(base->bg_secondary,
                                                      step_dir * UI_THEME_STEP);
        ASSERT_EQ((int)tok.raised.base, (int)expect);
    }
    TEST_END();
}

int test_ui_tokens_focus_is_accent_by_default(void)
{
    TEST_BEGIN();
    for (int i = 0; i < NUM_UI_THEMES; i++) {
        const ThemeColors *base = ui_theme_get(i);
        ThemeTokens tok;
        ui_theme_resolve(base, &tok);
        ASSERT_EQ((int)tok.focus, (int)base->accent);
    }
    TEST_END();
}

int test_ui_tokens_text_disabled_blend(void)
{
    TEST_BEGIN();
    for (int i = 0; i < NUM_UI_THEMES; i++) {
        const ThemeColors *base = ui_theme_get(i);
        ThemeTokens tok;
        ui_theme_resolve(base, &tok);
        unsigned int expect = theme_blend(base->text_main, base->text_dim, 0.5);
        ASSERT_EQ((int)tok.text_disabled, (int)expect);
    }
    TEST_END();
}

/* ---- Overrides -------------------------------------------------------------- */

int test_ui_tokens_override_raised_honoured(void)
{
    TEST_BEGIN();
    ThemeColors c = *ui_theme_get(0);
    c.overrides.raised = 0x123456;
    ThemeTokens tok;
    ui_theme_resolve(&c, &tok);
    ASSERT_EQ((int)tok.raised.base, (int)0x123456);
    TEST_END();
}

int test_ui_tokens_override_focus_honoured(void)
{
    TEST_BEGIN();
    ThemeColors c = *ui_theme_get(1);
    c.overrides.focus = 0xABCDEF;
    ThemeTokens tok;
    ui_theme_resolve(&c, &tok);
    ASSERT_EQ((int)tok.focus, (int)0xABCDEF);
    TEST_END();
}

int test_ui_tokens_no_override_still_derives(void)
{
    TEST_BEGIN();
    /* Zero overrides (the normal case) must still derive raised/focus,
     * not leave them at zero. */
    for (int i = 0; i < NUM_UI_THEMES; i++) {
        const ThemeColors *base = ui_theme_get(i);
        ASSERT_EQ((int)base->overrides.raised, 0);
        ASSERT_EQ((int)base->overrides.focus, 0);
        ThemeTokens tok;
        ui_theme_resolve(base, &tok);
        ASSERT_TRUE(tok.raised.base != 0);
        ASSERT_TRUE(tok.focus != 0);
    }
    TEST_END();
}

/* ---- Chat block + is_dark --------------------------------------------------- */

int test_ui_tokens_chat_copied_unchanged(void)
{
    TEST_BEGIN();
    for (int i = 0; i < NUM_UI_THEMES; i++) {
        const ThemeColors *base = ui_theme_get(i);
        ThemeTokens tok;
        ui_theme_resolve(base, &tok);
        ASSERT_EQ(memcmp(&tok.chat, &base->chat, sizeof(ThemeChatColors)), 0);
    }
    TEST_END();
}

int test_ui_tokens_is_dark_matches_theme_is_dark(void)
{
    TEST_BEGIN();
    for (int i = 0; i < NUM_UI_THEMES; i++) {
        const ThemeColors *base = ui_theme_get(i);
        ThemeTokens tok;
        ui_theme_resolve(base, &tok);
        ASSERT_EQ(tok.is_dark, theme_is_dark(base->bg_primary));
    }
    /* Known polarities: 0 and 2 dark, 1 and 3 light. */
    ThemeTokens t0, t1, t2, t3;
    ui_theme_resolve(ui_theme_get(0), &t0);
    ui_theme_resolve(ui_theme_get(1), &t1);
    ui_theme_resolve(ui_theme_get(2), &t2);
    ui_theme_resolve(ui_theme_get(3), &t3);
    ASSERT_TRUE(t0.is_dark);
    ASSERT_FALSE(t1.is_dark);
    ASSERT_TRUE(t2.is_dark);
    ASSERT_FALSE(t3.is_dark);
    TEST_END();
}

int test_ui_tokens_resolve_null_safe(void)
{
    TEST_BEGIN();
    ThemeTokens tok;
    memset(&tok, 0xAA, sizeof(tok));
    ui_theme_resolve(NULL, &tok);      /* must not crash */
    ui_theme_resolve(ui_theme_get(0), NULL); /* must not crash */
    TEST_END();
}

/* ===========================================================================
 * Colour gate + scale gate -- see docs/superpowers/plans/
 * 2026-09-07-design-system-foundation.md, Task 10, and section 6 of the
 * design spec.  Both scan src/ui/<file>.c relative to the repo root, which is
 * where `make test` runs from.
 *
 * Both gates started as "ratchet" tests (task 2): a baseline count that
 * each task lowered.  Task 10 (the last one) finished the migration and
 * turned them into exact-allow-list assertions: from here on, a new
 * literal colour or a new local DPI-scale macro anywhere in src/ui fails
 * the build, full stop -- there is no longer a baseline to creep under.
 * ===========================================================================
 */

/* ---- Colour gate ----------------------------------------------------------
 *
 * ns_draw.c (renamed from ui_draw.c in Task 4) is the shared drawing module
 * and is excluded entirely: it is allowed to call RGB() directly.
 *
 * Every other src/ui/<file>.c file is scanned for calls to "RGB(" and each call's
 * three arguments are classified:
 *
 *   - LITERAL: every argument is (optionally cast, optionally negated) a
 *     bare numeric constant, e.g. RGB(255, 255, 255) or RGB(0, 0x80, 0).
 *     This is a hardcoded colour and is what the gate counts.
 *
 *   - EXPRESSION: at least one argument references a variable or struct
 *     field (contains an identifier that isn't part of a numeric literal,
 *     or an operator like >>/&/+ combining one in).  This is a *conversion*
 *     -- unpacking an already-themed 0xRRGGBB value into a COLORREF, or
 *     blending two existing COLORREFs (GetRValue/GetGValue/GetBValue
 *     arithmetic) -- not a new hardcoded colour, so the gate does not count
 *     it.  This is also what naturally excludes every RGB_FROM_THEME-style
 *     macro *definition* (its body is RGB() applied to its own parameter,
 *     which is an expression) without needing a separate line-pattern
 *     exclusion for macro headers.
 *
 * The allow-list below is the only place LITERAL calls may remain: the
 * terminal's default fg/bg fallback colours in renderer.c (used only before
 * a theme or config colour is applied -- the same role a theme's own
 * terminal_fg/terminal_bg play afterward). Any file not listed here must
 * have zero literal RGB( calls; any count that doesn't match its listed
 * total (extra *or* missing) fails, so the table always reflects reality. */

typedef struct { const char *file; int count; } ColourAllowEntry;
static const ColourAllowEntry COLOUR_ALLOWLIST[] = {
    { "renderer.c", 2 },  /* defaultFg/defaultBg terminal fallback (0,0,0) / (255,255,255) */
};
#define COLOUR_ALLOWLIST_N (sizeof(COLOUR_ALLOWLIST) / sizeof(COLOUR_ALLOWLIST[0]))

#define SCALE_GATE_BASELINE 0

static char *read_whole_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long len = ftell(f);
    if (len < 0) { fclose(f); return NULL; }
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    char *buf = (char *)malloc((size_t)len + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t rd = fread(buf, 1, (size_t)len, f);
    buf[rd] = '\0';
    fclose(f);
    return buf;
}

static int count_occurrences(const char *hay, const char *needle)
{
    int count = 0;
    size_t nlen = strlen(needle);
    const char *p = hay;
    while ((p = strstr(p, needle)) != NULL) {
        count++;
        p += nlen;
    }
    return count;
}

/* True if `arg` (a single RGB() argument, whitespace allowed) is a bare
 * numeric literal: optional parenthesised cast(s) like "(BYTE)", optional
 * unary minus, then decimal digits or a 0x/0X hex constant -- nothing
 * else.  Any identifier character outside a cast or a 0x/hex digit makes
 * it an expression instead. */
static int is_literal_arg(const char *arg, size_t len)
{
    size_t i = 0, j = len;
    while (i < j && isspace((unsigned char)arg[i])) i++;
    while (j > i && isspace((unsigned char)arg[j - 1])) j--;
    if (i >= j) return 0;

    /* Skip any number of "(Identifier)" casts, e.g. "(BYTE)r" -- but a
     * cast wrapping a variable still leaves that variable's letters
     * behind, so this only strips the parens/type-name, not identifiers. */
    for (;;) {
        if (arg[i] != '(') break;
        size_t k = i + 1;
        while (k < j && arg[k] != ')') k++;
        if (k >= j) break; /* unbalanced -- bail, treat rest normally */
        /* Only treat as a cast if the inside is a plain identifier
         * (letters/digits/underscore), not a sub-expression. */
        size_t inner_start = i + 1;
        int looks_like_ident = (inner_start < k);
        for (size_t m = inner_start; m < k; m++) {
            if (!isalnum((unsigned char)arg[m]) && arg[m] != '_') {
                looks_like_ident = 0;
                break;
            }
        }
        if (!looks_like_ident) break;
        i = k + 1;
        while (i < j && isspace((unsigned char)arg[i])) i++;
    }
    if (i >= j) return 0;

    if (arg[i] == '-' || arg[i] == '+') i++;
    if (i >= j || !isxdigit((unsigned char)arg[i])) return 0;

    int is_hex = 0;
    if (j - i >= 2 && arg[i] == '0' && (arg[i + 1] == 'x' || arg[i + 1] == 'X')) {
        is_hex = 1;
        i += 2;
    }
    if (i >= j) return 0;
    for (; i < j; i++) {
        char c = arg[i];
        if (is_hex ? !isxdigit((unsigned char)c) : !isdigit((unsigned char)c))
            return 0;
    }
    return 1;
}

/* Scans one already-loaded RGB( call's argument text (between the outer
 * parens) and returns 1 if it is a LITERAL call (all 3 comma-separated
 * top-level arguments are bare numeric literals per is_literal_arg), 0 if
 * it is an EXPRESSION call or malformed (wrong arg count). */
static int rgb_call_is_literal(const char *args, size_t len)
{
    size_t starts[3];
    size_t ends[3];
    int nargs = 0;
    int depth = 0;
    size_t start = 0;
    for (size_t i = 0; i <= len; i++) {
        char c = (i < len) ? args[i] : ',';
        if (c == '(') depth++;
        else if (c == ')') depth--;
        else if (c == ',' && depth == 0) {
            if (nargs < 3) { starts[nargs] = start; ends[nargs] = i; }
            nargs++;
            start = i + 1;
        }
    }
    if (nargs != 3) return 0;
    for (int k = 0; k < 3; k++)
        if (!is_literal_arg(args + starts[k], ends[k] - starts[k]))
            return 0;
    return 1;
}

/* Counts LITERAL RGB( calls anywhere in `content` (balanced-paren scan, so
 * a call's arguments may themselves span multiple lines). */
static int count_literal_rgb_calls(const char *content)
{
    int count = 0;
    size_t len = strlen(content);
    const char *needle = "RGB(";
    size_t nlen = strlen(needle);
    for (size_t i = 0; i + nlen <= len; i++) {
        if (strncmp(content + i, needle, nlen) != 0) continue;
        if (i > 0 && (isalnum((unsigned char)content[i - 1]) || content[i - 1] == '_'))
            continue; /* part of a longer identifier, e.g. RGB_FROM_THEME( */

        size_t paren_start = i + nlen - 1; /* index of the '(' */
        int depth = 0;
        size_t j = paren_start;
        size_t args_start = paren_start + 1;
        size_t args_end = args_start;
        for (; j < len; j++) {
            if (content[j] == '(') depth++;
            else if (content[j] == ')') {
                depth--;
                if (depth == 0) { args_end = j; break; }
            }
        }
        if (depth != 0) continue; /* unbalanced to EOF -- ignore */
        if (rgb_call_is_literal(content + args_start, args_end - args_start))
            count++;
        i = args_end; /* resume scanning after this call */
    }
    return count;
}

static int scale_line_matches(const char *line)
{
    if (strstr(line, "#define S(")) return 1;
    if (strstr(line, "#define CLV_SCALE")) return 1;
    if (strstr(line, "MulDiv(") && strstr(line, "96)")) return 1;
    return 0;
}

static int count_scale_lines(const char *content)
{
    int count = 0;
    char linebuf[4096];
    const char *p = content;
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        if (len >= sizeof(linebuf)) len = sizeof(linebuf) - 1;
        memcpy(linebuf, p, len);
        linebuf[len] = '\0';
        if (scale_line_matches(linebuf)) count++;
        if (!nl) break;
        p = nl + 1;
    }
    return count;
}

static int allowlisted_count_for(const char *filename)
{
    for (size_t i = 0; i < COLOUR_ALLOWLIST_N; i++)
        if (strcmp(COLOUR_ALLOWLIST[i].file, filename) == 0)
            return COLOUR_ALLOWLIST[i].count;
    return 0;
}

/* Scans src/ui/<file>.c: per-file literal-RGB() counts (printed and checked
 * against the allow-list table) and the total scale-macro line count.
 * Returns 0 on success (directory found and scanned), -1 if src/ui could
 * not be opened (e.g. wrong working directory) so callers can skip rather
 * than false-fail. */
static int scan_ui_gates(int *out_colour_mismatches, int *out_scale)
{
    DIR *d = opendir("src/ui");
    if (!d) return -1;

    int mismatches = 0, scale = 0;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        const char *name = ent->d_name;
        size_t nlen = strlen(name);
        if (nlen < 3 || strcmp(name + nlen - 2, ".c") != 0)
            continue;

        char path[600];
        snprintf(path, sizeof(path), "src/ui/%s", name);
        char *content = read_whole_file(path);
        if (!content) continue;

        int is_draw_module = (strcmp(name, "ns_draw.c") == 0);
        if (!is_draw_module) {
            int literal = count_literal_rgb_calls(content);
            int allowed = allowlisted_count_for(name);
            printf("  [colour gate] %-20s literal RGB(): %d (allowed %d)\n",
                   name, literal, allowed);
            if (literal != allowed) mismatches++;
        }

        scale += count_scale_lines(content);

        free(content);
    }
    closedir(d);

    *out_colour_mismatches = mismatches;
    *out_scale = scale;
    return 0;
}

int test_ui_tokens_colour_gate(void)
{
    TEST_BEGIN();
    int mismatches = 0, scale = 0;
    if (scan_ui_gates(&mismatches, &scale) != 0) {
        printf("  [colour gate] src/ui not found from cwd -- skipping\n");
        TEST_END();
    }
    ASSERT_EQ(mismatches, 0);
    TEST_END();
}

int test_ui_tokens_scale_gate(void)
{
    TEST_BEGIN();
    int mismatches = 0, scale = 0;
    if (scan_ui_gates(&mismatches, &scale) != 0) {
        printf("  [scale gate] src/ui not found from cwd -- skipping\n");
        TEST_END();
    }
    printf("  [scale gate] #define S(/#define CLV_SCALE/MulDiv(...96) lines in src/ui/*.c: %d (expected %d)\n",
           scale, SCALE_GATE_BASELINE);
    ASSERT_EQ(scale, SCALE_GATE_BASELINE);
    TEST_END();
}

/* ===========================================================================
 * MessageBox gate: src/ui holds MessageBox calls to an exact allow-list
 * ===========================================================================
 *
 * An OK-only box is never added: a new notice uses notice_dlg_msg() or
 * notice_dlg_show() (src/ui/notice_dlg.h). A new yes/no prompt is added to
 * this list deliberately, with its entry commented. Comments and string or
 * char literals are blanked before counting, so prose that mentions
 * MessageBox is not a call. A count that is too high or too low fails. */

typedef struct { const char *file; int count; } MsgBoxAllowEntry;
static const MsgBoxAllowEntry MSGBOX_ALLOWLIST[] = {
    /* the WM_CONN_PROMPT host-key prompt, and the two NULL-owner
     * registration/creation failures */
    { "window.c", 3 },
    /* the Disconnect yes/no (on_status_click) */
    { "window_session.c", 1 },
    /* settings_ask(), the yes/no before a save (AI off, CMD_POLICY_CONFIRM_TEXT) */
    { "settings.c", 1 },
    /* "Delete Session" and "Save Profile" yes/no */
    { "session_manager.c", 2 },
    /* the Auto-approve confirm */
    { "ai_chat_status.c", 1 },
};
#define MSGBOX_ALLOWLIST_N (sizeof(MSGBOX_ALLOWLIST) / sizeof(MSGBOX_ALLOWLIST[0]))

static int msgbox_allowed_for(const char *name)
{
    for (size_t i = 0; i < MSGBOX_ALLOWLIST_N; i++)
        if (strcmp(MSGBOX_ALLOWLIST[i].file, name) == 0)
            return MSGBOX_ALLOWLIST[i].count;
    return 0;
}

static int msgbox_ident_char(char c)
{
    return isalnum((unsigned char)c) || c == '_';
}

/* Count MessageBox-family calls in C source text, ignoring comments and
 * string/char literals. */
static int count_msgbox_calls(const char *src)
{
    size_t n = strlen(src);
    char *s = (char *)malloc(n + 1);
    if (!s) return 0;
    memcpy(s, src, n + 1);

    size_t i = 0;
    while (i < n) {
        if (s[i] == '/' && i + 1 < n && s[i + 1] == '*') {
            s[i] = s[i + 1] = ' ';
            i += 2;
            while (i < n && !(s[i] == '*' && i + 1 < n && s[i + 1] == '/')) {
                if (s[i] != '\n') s[i] = ' ';
                i++;
            }
            if (i < n) { s[i] = ' '; i++; }
            if (i < n) { s[i] = ' '; i++; }
        } else if (s[i] == '/' && i + 1 < n && s[i + 1] == '/') {
            while (i < n && s[i] != '\n') s[i++] = ' ';
        } else if (s[i] == '"' || s[i] == '\'') {
            char q = s[i++];
            while (i < n && s[i] != q && s[i] != '\n') {
                if (s[i] == '\\' && i + 1 < n && s[i + 1] != '\n') s[i++] = ' ';
                s[i++] = ' ';
            }
            if (i < n && s[i] == q) i++;
        } else {
            i++;
        }
    }

    static const char *const names[] = {
        "MessageBoxIndirectA", "MessageBoxIndirectW", "MessageBoxExA",
        "MessageBoxExW", "MessageBoxTimeoutA", "MessageBoxTimeoutW",
        "MessageBoxA", "MessageBoxW", "MessageBox"
    };
    int count = 0;
    for (i = 0; i < n; i++) {
        if (i > 0 && msgbox_ident_char(s[i - 1])) continue;
        for (size_t k = 0; k < sizeof(names) / sizeof(names[0]); k++) {
            size_t l = strlen(names[k]);
            if (strncmp(s + i, names[k], l) != 0) continue;
            size_t j = i + l;
            if (j < n && msgbox_ident_char(s[j])) continue;
            while (j < n && (s[j] == ' ' || s[j] == '\t' || s[j] == '\n' || s[j] == '\r')) j++;
            if (j < n && s[j] == '(') { count++; i += l - 1; break; }
        }
    }
    free(s);
    return count;
}

int test_ui_tokens_msgbox_gate_counter(void)
{
    TEST_BEGIN();
    ASSERT_EQ(count_msgbox_calls("MessageBoxA(h,\"a\",\"b\",MB_OK);"), 1);
    ASSERT_EQ(count_msgbox_calls("/* a MessageBox( in a comment */ x = 1;"), 0);
    ASSERT_EQ(count_msgbox_calls("s = \"MessageBoxA(\";"), 0);
    ASSERT_EQ(count_msgbox_calls("MyMessageBoxA(h);"), 0);
    ASSERT_EQ(count_msgbox_calls("MessageBox (h, ...); MessageBoxW(h, ...);"), 2);
    ASSERT_EQ(count_msgbox_calls("// MessageBoxA(\n MessageBoxExA(h,0,0,0,0);"), 1);
    ASSERT_EQ(count_msgbox_calls("c = '\"'; MessageBoxA(h);"), 1);
    ASSERT_EQ(count_msgbox_calls("/* a\n MessageBox(\n */ MessageBoxIndirectW(&p);"), 1);
    ASSERT_EQ(count_msgbox_calls("s = \"a\\\"MessageBoxA(\"; MessageBoxA(h);"), 1);
    ASSERT_EQ(count_msgbox_calls("MessageBoxTimeoutA(h,0,0,0,0,0);"), 1);
    ASSERT_EQ(count_msgbox_calls("MessageBoxTimeoutW (h,0,0,0,0,0);"), 1);
    TEST_END();
}

int test_ui_tokens_msgbox_gate(void)
{
    TEST_BEGIN();
    DIR *d = opendir("src/ui");
    if (!d) {
        printf("  [msgbox gate] src/ui not found from cwd -- skipping\n");
        TEST_END();
    }
    int mismatches = 0;
    int seen[MSGBOX_ALLOWLIST_N];
    memset(seen, 0, sizeof(seen));
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        const char *name = ent->d_name;
        size_t nlen = strlen(name);
        if (nlen < 3) continue;
        if (strcmp(name + nlen - 2, ".c") != 0 && strcmp(name + nlen - 2, ".h") != 0)
            continue;
        for (size_t k = 0; k < MSGBOX_ALLOWLIST_N; k++)
            if (strcmp(MSGBOX_ALLOWLIST[k].file, name) == 0) seen[k] = 1;
        char path[600];
        snprintf(path, sizeof(path), "src/ui/%s", name);
        char *content = read_whole_file(path);
        if (!content) {
            if (msgbox_allowed_for(name) != 0) {
                printf("  [msgbox gate] %s is allow-listed but cannot be read\n", name);
                mismatches++;
            }
            continue;
        }
        int calls = count_msgbox_calls(content);
        int allowed = msgbox_allowed_for(name);
        if (calls != 0 || allowed != 0)
            if (calls != allowed)
                printf("  [msgbox gate] %s MessageBox calls: %d (allowed %d)\n",
                       name, calls, allowed);
        if (calls != allowed) mismatches++;
        free(content);
    }
    closedir(d);
    for (size_t k = 0; k < MSGBOX_ALLOWLIST_N; k++)
        if (!seen[k]) {
            printf("  [msgbox gate] %s is allow-listed but missing from src/ui\n",
                   MSGBOX_ALLOWLIST[k].file);
            mismatches++;
        }
    ASSERT_EQ(mismatches, 0);
    TEST_END();
}
