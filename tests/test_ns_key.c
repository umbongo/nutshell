#include "test_framework.h"
#include "ns_key.h"
#include "ns_scale.h"
#include "ns_type.h"
#include "theme.h"
#include "ui_theme.h"

/* ===========================================================================
 * ns_key tests (Tactile UI, task 1) -- see
 * docs/superpowers/specs/2026-12-21-tactile-ui-design.md section 1.
 * ===========================================================================
 */

static const int k_dpis[3] = { 96, 144, 192 };

typedef struct { const char *name; const ThemeSurface *s; } Surf;

static int collect_surfaces(const ThemeTokens *t, Surf *out, ThemeSurface *chat)
{
    int n = 0;
    ns_key_surface_from(t->chat.send_btn, t, &chat[0]);
    ns_key_surface_from(t->chat.stop_btn, t, &chat[1]);
    out[n++] = (Surf){ "raised",  &t->raised };
    out[n++] = (Surf){ "accent",  &t->accent };
    out[n++] = (Surf){ "success", &t->success };
    out[n++] = (Surf){ "danger",  &t->danger };
    out[n++] = (Surf){ "warning", &t->warning };
    out[n++] = (Surf){ "info",    &t->info };
    out[n++] = (Surf){ "send_btn", &chat[0] };
    out[n++] = (Surf){ "stop_btn", &chat[1] };
    return n;
}

static double face_mean_lstar(const NsKeyColours *c)
{
    return (theme_lstar(c->face_top) + theme_lstar(c->face_bottom)) / 2.0;
}

int test_ns_key_depth_scales(void)
{
    TEST_BEGIN();
    ASSERT_EQ(ns_key_depth(96), SZ_KEY_LIP + SZ_KEY_SHADOW);
    for (int i = 0; i < 3; i++)
        ASSERT_EQ(ns_key_depth(k_dpis[i]),
                  ns_scale(SZ_KEY_LIP, k_dpis[i]) + ns_scale(SZ_KEY_SHADOW, k_dpis[i]));
    ASSERT_TRUE(ns_key_depth(192) > ns_key_depth(96));
    TEST_END();
}

int test_ns_key_geom_rest_adds_up(void)
{
    TEST_BEGIN();
    for (int i = 0; i < 3; i++) {
        int dpi = k_dpis[i];
        NsRect r = { 10, 20, 120, ns_scale(36, dpi) };
        NsKeyGeom g;
        ns_key_geom(r, dpi, NS_KEY_REST, &g);
        ASSERT_EQ(g.face.h + ns_key_depth(dpi), r.h);
        ASSERT_EQ(g.face.x, r.x); ASSERT_EQ(g.face.y, r.y); ASSERT_EQ(g.face.w, r.w);
        ASSERT_EQ(g.lip.y, g.face.y + g.face.h);
        ASSERT_EQ(g.lip.h, ns_scale(SZ_KEY_LIP, dpi));
        ASSERT_EQ(g.shadow.y, g.lip.y + g.lip.h);
        ASSERT_EQ(g.shadow.h, ns_scale(SZ_KEY_SHADOW, dpi));
        ASSERT_EQ(g.shadow.y + g.shadow.h, r.y + r.h);   /* nothing outside r */
    }
    TEST_END();
}

int test_ns_key_geom_pressed_sinks_by_lip(void)
{
    TEST_BEGIN();
    for (int i = 0; i < 3; i++) {
        int dpi = k_dpis[i];
        NsRect r = { 0, 0, 100, ns_scale(36, dpi) };
        NsKeyGeom rest, pr, la;
        ns_key_geom(r, dpi, NS_KEY_REST, &rest);
        ns_key_geom(r, dpi, NS_KEY_PRESSED, &pr);
        ns_key_geom(r, dpi, NS_KEY_LATCHED, &la);
        ASSERT_EQ(pr.face.y, rest.face.y + ns_scale(SZ_KEY_LIP, dpi));
        ASSERT_EQ(pr.face.h, rest.face.h);
        ASSERT_EQ(pr.lip.h, 0); ASSERT_EQ(pr.shadow.h, 0);
        ASSERT_EQ(la.face.y, pr.face.y); ASSERT_EQ(la.face.h, pr.face.h);
        ASSERT_EQ(la.lip.h, 0);
        /* the pressed face stays inside r */
        ASSERT_TRUE(pr.face.y + pr.face.h <= r.y + r.h);
    }
    TEST_END();
}

int test_ns_key_geom_disabled_flat_and_tiny_rect(void)
{
    TEST_BEGIN();
    NsRect r = { 0, 0, 80, 28 };
    NsKeyGeom g;
    ns_key_geom(r, 96, NS_KEY_DISABLED, &g);
    ASSERT_EQ(g.face.y, 0);
    ASSERT_EQ(g.face.h, 28 - ns_key_depth(96));
    ASSERT_EQ(g.lip.h, 0); ASSERT_EQ(g.shadow.h, 0);

    NsRect t = { 0, 0, 80, 1 };            /* shorter than the depth */
    ns_key_geom(t, 96, NS_KEY_REST, &g);
    ASSERT_EQ(g.face.h, 0);
    TEST_END();
}

int test_ns_key_face_gradient_order(void)
{
    TEST_BEGIN();
    for (int th = 0; th < NUM_UI_THEMES; th++) {
        ThemeTokens t; ThemeSurface chat[2]; Surf sv[8];
        ui_theme_resolve(ui_theme_get(th), &t);
        int n = collect_surfaces(&t, sv, chat);
        for (int i = 0; i < n; i++) {
            NsKeyColours rest, pr;
            ns_key_colours(sv[i].s, t.bg_primary.base, t.is_dark, NS_KEY_REST, &rest);
            ns_key_colours(sv[i].s, t.bg_primary.base, t.is_dark, NS_KEY_PRESSED, &pr);
            if (!(theme_lstar(rest.face_top) > theme_lstar(rest.face_bottom)) ||
                !(theme_lstar(pr.face_top) < theme_lstar(pr.face_bottom)))
                printf("  theme %d %s: rest %.1f/%.1f pressed %.1f/%.1f\n", th, sv[i].name,
                       theme_lstar(rest.face_top), theme_lstar(rest.face_bottom),
                       theme_lstar(pr.face_top), theme_lstar(pr.face_bottom));
            ASSERT_TRUE(theme_lstar(rest.face_top) > theme_lstar(rest.face_bottom));
            ASSERT_TRUE(theme_lstar(pr.face_top) < theme_lstar(pr.face_bottom));
        }
    }
    TEST_END();
}

int test_ns_key_pressed_darker_than_rest_all_themes(void)
{
    TEST_BEGIN();
    for (int th = 0; th < NUM_UI_THEMES; th++) {
        ThemeTokens t; ThemeSurface chat[2]; Surf sv[8];
        ui_theme_resolve(ui_theme_get(th), &t);
        int n = collect_surfaces(&t, sv, chat);
        for (int i = 0; i < n; i++) {
            NsKeyColours rest, pr, la;
            ns_key_colours(sv[i].s, t.bg_primary.base, t.is_dark, NS_KEY_REST, &rest);
            ns_key_colours(sv[i].s, t.bg_primary.base, t.is_dark, NS_KEY_PRESSED, &pr);
            ns_key_colours(sv[i].s, t.bg_primary.base, t.is_dark, NS_KEY_LATCHED, &la);
            if (!(face_mean_lstar(&pr) < face_mean_lstar(&rest)))
                printf("  theme %d %s: pressed %.1f not darker than rest %.1f\n", th,
                       sv[i].name, face_mean_lstar(&pr), face_mean_lstar(&rest));
            ASSERT_TRUE(face_mean_lstar(&pr) < face_mean_lstar(&rest));
            ASSERT_TRUE(theme_lstar(pr.face_bottom) < theme_lstar(rest.face_bottom) + 0.001 ||
                        theme_lstar(pr.face_top) < theme_lstar(rest.face_top));
            ASSERT_EQ(la.face_top, pr.face_top);
            ASSERT_EQ(la.face_bottom, pr.face_bottom);
        }
    }
    TEST_END();
}

int test_ns_key_label_contrast_all_states(void)
{
    TEST_BEGIN();
    static const NsKeyState st[3] = { NS_KEY_REST, NS_KEY_HOVER, NS_KEY_PRESSED };
    double worst = 99.0; char where[64] = "";
    for (int th = 0; th < NUM_UI_THEMES; th++) {
        ThemeTokens t; ThemeSurface chat[2]; Surf sv[8];
        ui_theme_resolve(ui_theme_get(th), &t);
        int n = collect_surfaces(&t, sv, chat);
        for (int i = 0; i < n; i++)
            for (int k = 0; k < 3; k++) {
                NsKeyColours c;
                ns_key_colours(sv[i].s, t.bg_primary.base, t.is_dark, st[k], &c);
                double a = theme_contrast(c.label, c.face_top);
                double b = theme_contrast(c.label, c.face_bottom);
                double m = a < b ? a : b;
                if (m < worst) { worst = m; snprintf(where, sizeof where, "theme %d %s state %d", th, sv[i].name, k); }
                if (m < 4.5)
                    printf("  theme %d %s state %d: label %.2f:1\n", th, sv[i].name, k, m);
                ASSERT_TRUE(m >= 4.5);
                ASSERT_EQ(c.label, sv[i].s->label);   /* the label never changes */
            }
    }
    printf("  worst label contrast: %.3f:1 (%s)\n", worst, where);
    TEST_END();
}

int test_ns_key_light_themes_get_softer_lip(void)
{
    TEST_BEGIN();
    double dark_drop = 0, light_drop = 0; int nd = 0, nl = 0;
    for (int th = 0; th < NUM_UI_THEMES; th++) {
        ThemeTokens t;
        NsKeyColours c;
        ui_theme_resolve(ui_theme_get(th), &t);
        ns_key_colours(&t.raised, t.bg_primary.base, t.is_dark, NS_KEY_REST, &c);
        double drop = theme_lstar(t.raised.base) - theme_lstar(c.lip);
        ASSERT_TRUE(drop > 0);                       /* the lip is darker than the key */
        if (t.is_dark) { dark_drop += drop; nd++; } else { light_drop += drop; nl++; }
    }
    ASSERT_TRUE(nd > 0 && nl > 0);
    ASSERT_TRUE(light_drop / nl < dark_drop / nd);
    TEST_END();
}

int test_ns_key_hover_uses_surface_hover(void)
{
    TEST_BEGIN();
    ThemeTokens t;
    NsKeyColours rest, hov;
    ui_theme_resolve(ui_theme_get(0), &t);
    ns_key_colours(&t.raised, t.bg_primary.base, t.is_dark, NS_KEY_REST, &rest);
    ns_key_colours(&t.raised, t.bg_primary.base, t.is_dark, NS_KEY_HOVER, &hov);
    ASSERT_TRUE(hov.face_top != rest.face_top);
    ASSERT_TRUE(face_mean_lstar(&hov) > face_mean_lstar(&rest));   /* raised: lighter */
    TEST_END();
}

int test_ns_key_disabled_is_flat(void)
{
    TEST_BEGIN();
    for (int th = 0; th < NUM_UI_THEMES; th++) {
        ThemeTokens t;
        NsKeyColours c;
        ui_theme_resolve(ui_theme_get(th), &t);
        ns_key_colours(&t.accent, t.bg_primary.base, t.is_dark, NS_KEY_DISABLED, &c);
        ASSERT_EQ(c.face_top, c.face_bottom);
        ASSERT_EQ(c.face_top, t.accent.disabled);
    }
    TEST_END();
}

int test_ns_key_surface_from_steps_away_from_label(void)
{
    TEST_BEGIN();
    ThemeTokens t;
    ThemeSurface s;
    ui_theme_resolve(ui_theme_get(0), &t);
    ns_key_surface_from(t.chat.send_btn, &t, &s);
    ASSERT_EQ(s.base, t.chat.send_btn);
    ASSERT_TRUE(theme_contrast(s.label, s.base) >= 4.5);
    ASSERT_TRUE(theme_contrast(s.label, s.pressed) >= theme_contrast(s.label, s.base) - 0.001);
    TEST_END();
}
