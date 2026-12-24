#include "test_framework.h"
#include <math.h>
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

#define N_DPIS 5
static const int k_dpis[N_DPIS] = { 96, 120, 144, 168, 192 };

#define TEXT_FLOOR 4.5   /* a text label */
#define ICON_FLOOR 3.0   /* an icon glyph (WCAG 1.4.11) */

/* One surface under test.  `icon` surfaces (send_btn / stop_btn) are drawn
 * with ns_key_icon_colours(), the rest with ns_key_colours(). */
typedef struct { const char *name; const ThemeSurface *s; int icon; } Surf;

static int collect_surfaces(const ThemeTokens *t, Surf *out, ThemeSurface *chat)
{
    int n = 0;
    ns_key_surface_from(t->chat.send_btn, t, &chat[0]);
    ns_key_surface_from(t->chat.stop_btn, t, &chat[1]);
    out[n++] = (Surf){ "raised",  &t->raised, 0 };
    out[n++] = (Surf){ "accent",  &t->accent, 0 };
    out[n++] = (Surf){ "success", &t->success, 0 };
    out[n++] = (Surf){ "danger",  &t->danger, 0 };
    out[n++] = (Surf){ "warning", &t->warning, 0 };
    out[n++] = (Surf){ "info",    &t->info, 0 };
    out[n++] = (Surf){ "send_btn", &chat[0], 1 };
    out[n++] = (Surf){ "stop_btn", &chat[1], 1 };
    return n;
}

/* The shipped surfaces plus the four latched level cells (text_main label on
 * ns_key_latched_cell_face), the latched policy cells.  `store` holds 6. */
static int collect_with_cells(const ThemeTokens *t, Surf *out, ThemeSurface *store)
{
    static const char *nm[4] = { "cell_success", "cell_warning", "cell_danger", "cell_info" };
    unsigned int intent[4];
    int n = collect_surfaces(t, out, store);
    intent[0] = t->success.base; intent[1] = t->warning.base;
    intent[2] = t->danger.base;  intent[3] = t->info.base;
    for (int i = 0; i < 4; i++) {
        ns_key_surface_with_label(ns_key_latched_cell_face(t, intent[i]), t->text_main, t, &store[2 + i]);
        out[n++] = (Surf){ nm[i], &store[2 + i], 0 };
    }
    return n;
}

static void colours(const Surf *sv, const ThemeTokens *t, NsKeyState st, NsKeyColours *c)
{
    if (sv->icon) ns_key_icon_colours(sv->s, t->bg_primary.base, t->is_dark, st, c);
    else          ns_key_colours(sv->s, t->bg_primary.base, t->is_dark, st, c);
}

static double floor_of(const Surf *sv) { return sv->icon ? ICON_FLOOR : TEXT_FLOOR; }

static double face_mean_lstar(const NsKeyColours *c)
{
    return (theme_lstar(c->face_top) + theme_lstar(c->face_bottom)) / 2.0;
}

static double worst_of(const NsKeyColours *c)
{
    double a = theme_contrast(c->label, c->face_top), b = theme_contrast(c->label, c->face_bottom);
    return a < b ? a : b;
}

static double dabs(double v) { return v < 0 ? -v : v; }

/* HSV hue in degrees, and whether the colour has enough chroma for a hue. */
static int chromatic(unsigned int c)
{
    int r = (int)((c >> 16) & 0xFF), g = (int)((c >> 8) & 0xFF), b = (int)(c & 0xFF);
    int mx = r > g ? (r > b ? r : b) : (g > b ? g : b);
    int mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
    return mx - mn >= 24;
}

/* Hue (HSV, degrees) of the colour's linear-light channels: the space in
 * which theme_shift_lightness() rescales, so a pure lightness move leaves it
 * unchanged and only clamping or 8-bit rounding can move it. */
static double lin(unsigned int v)
{
    double c = (double)v / 255.0;
    return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
}

static double hue_of(unsigned int c)
{
    double r = lin((c >> 16) & 0xFF), g = lin((c >> 8) & 0xFF), b = lin(c & 0xFF);
    double mx = r > g ? (r > b ? r : b) : (g > b ? g : b);
    double mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
    double d = mx - mn, h;
    if (d == 0.0) return 0.0;
    if (mx == r)      h = (g - b) / d;
    else if (mx == g) h = 2.0 + (b - r) / d;
    else              h = 4.0 + (r - g) / d;
    h *= 60.0;
    if (h < 0.0) h += 360.0;
    return h;
}

static double hue_diff(unsigned int a, unsigned int b)
{
    double d = dabs(hue_of(a) - hue_of(b));
    return d > 180.0 ? 360.0 - d : d;
}

int test_ns_key_depth_scales(void)
{
    TEST_BEGIN();
    ASSERT_EQ(ns_key_depth(96), SZ_KEY_LIP + SZ_KEY_SHADOW);
    for (int i = 0; i < N_DPIS; i++)
        ASSERT_EQ(ns_key_depth(k_dpis[i]),
                  ns_scale(SZ_KEY_LIP, k_dpis[i]) + ns_scale(SZ_KEY_SHADOW, k_dpis[i]));
    /* 168 DPI: 4 + 2, not ns_scale(3) = 5 */
    ASSERT_EQ(ns_key_depth(168), 6);
    ASSERT_TRUE(ns_key_depth(192) > ns_key_depth(96));
    TEST_END();
}

int test_ns_key_geom_rest_adds_up(void)
{
    TEST_BEGIN();
    for (int i = 0; i < N_DPIS; i++) {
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
    for (int i = 0; i < N_DPIS; i++) {
        int dpi = k_dpis[i];
        NsRect r = { 0, 0, 100, ns_scale(36, dpi) };
        NsKeyGeom rest, pr, la;
        ns_key_geom(r, dpi, NS_KEY_REST, &rest);
        ns_key_geom(r, dpi, NS_KEY_PRESSED, &pr);
        ns_key_geom(r, dpi, NS_KEY_LATCHED, &la);
        ASSERT_EQ(pr.face.y, rest.face.y + ns_scale(SZ_KEY_LIP, dpi));
        ASSERT_EQ(pr.face.h, rest.face.h);
        ASSERT_EQ(pr.lip.h, 0); ASSERT_EQ(pr.shadow.h, 0);
        /* latched does not sink: it lines up with a standing key beside it */
        ASSERT_EQ(la.face.y, rest.face.y); ASSERT_EQ(la.face.h, rest.face.h);
        ASSERT_EQ(la.lip.h, 0); ASSERT_EQ(la.shadow.h, 0);
        /* the pressed face stays inside r */
        ASSERT_TRUE(pr.face.y + pr.face.h <= r.y + r.h);
    }
    TEST_END();
}

static int inside(NsRect in, NsRect r)
{
    if (in.w == 0 || in.h == 0) return in.h >= 0 && in.w >= 0 &&
                                       in.y >= r.y && in.y <= r.y + r.h;
    return in.x >= r.x && in.x + in.w <= r.x + r.w &&
           in.y >= r.y && in.y + in.h <= r.y + r.h;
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

    /* Every height from 0 to just past the depth, every DPI and state:
     * the face, lip and shadow are never outside r, and a rect shorter than
     * the depth has a zero-height face. */
    for (int i = 0; i < N_DPIS; i++) {
        int dpi = k_dpis[i], depth = ns_key_depth(dpi);
        for (int h = 0; h <= depth + 2; h++)
            for (int s = NS_KEY_REST; s <= NS_KEY_DISABLED; s++) {
                NsRect q = { 5, 7, 40, h };
                NsKeyGeom k;
                ns_key_geom(q, dpi, (NsKeyState)s, &k);
                if (!inside(k.face, q) || !inside(k.lip, q) || !inside(k.shadow, q) ||
                    k.face.h < 0 || k.lip.h < 0 || k.shadow.h < 0)
                    printf("  dpi %d h %d state %d: face %d+%d lip %d+%d shadow %d+%d outside r\n",
                           dpi, h, s, k.face.y, k.face.h, k.lip.y, k.lip.h, k.shadow.y, k.shadow.h);
                ASSERT_TRUE(inside(k.face, q));
                ASSERT_TRUE(inside(k.lip, q));
                ASSERT_TRUE(inside(k.shadow, q));
                ASSERT_TRUE(k.face.h >= 0 && k.lip.h >= 0 && k.shadow.h >= 0);
                if (h < depth) ASSERT_EQ(k.face.h, 0);
                if (h >= depth) ASSERT_EQ(k.face.h, h - depth);
            }
    }
    TEST_END();
}

int test_ns_key_face_gradient_order(void)
{
    TEST_BEGIN();
    for (int th = 0; th < NUM_UI_THEMES; th++) {
        ThemeTokens t; ThemeSurface chat[6]; Surf sv[12];
        ui_theme_resolve(ui_theme_get(th), &t);
        int n = collect_with_cells(&t, sv, chat);
        for (int i = 0; i < n; i++) {
            NsKeyColours rest, pr;
            colours(&sv[i], &t, NS_KEY_REST, &rest);
            colours(&sv[i], &t, NS_KEY_PRESSED, &pr);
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

#define PRESSED_FLOOR 2.0   /* L*: pressed's mean at least this far below rest's */
/* The warning surface's dark label leaves less room under a lightly shaded
 * face. No standing key uses that surface (it is only a latched level or
 * Auto-approve face), so nothing is ever pressed on it. */
#define PRESSED_FLOOR_WARNING 1.4

int test_ns_key_pressed_darker_than_rest_all_themes(void)
{
    TEST_BEGIN();
    double min_gap = 99.0; char where[64] = "";
    for (int th = 0; th < NUM_UI_THEMES; th++) {
        ThemeTokens t; ThemeSurface chat[6]; Surf sv[12];
        ui_theme_resolve(ui_theme_get(th), &t);
        int n = collect_with_cells(&t, sv, chat);
        for (int i = 0; i < n; i++) {
            NsKeyColours rest, pr, la;
            colours(&sv[i], &t, NS_KEY_REST, &rest);
            colours(&sv[i], &t, NS_KEY_PRESSED, &pr);
            colours(&sv[i], &t, NS_KEY_LATCHED, &la);
            double gap = face_mean_lstar(&rest) - face_mean_lstar(&pr);
            double floor = strcmp(sv[i].name, "warning") == 0 ? PRESSED_FLOOR_WARNING
                                                              : PRESSED_FLOOR;
            if (gap < min_gap) { min_gap = gap; snprintf(where, sizeof where, "theme %d %s", th, sv[i].name); }
            if (!(gap >= floor))
                printf("  theme %d %s: pressed %.2f only %.2f L* below rest %.2f\n", th,
                       sv[i].name, face_mean_lstar(&pr), gap, face_mean_lstar(&rest));
            ASSERT_TRUE(gap >= floor);
            ASSERT_EQ(la.face_top, pr.face_top);
            ASSERT_EQ(la.face_bottom, pr.face_bottom);
        }
    }
    printf("  minimum pressed gap: %.3f L* (%s)\n", min_gap, where);
    TEST_END();
}

int test_ns_key_label_contrast_all_states(void)
{
    TEST_BEGIN();
    static const NsKeyState st[4] = { NS_KEY_REST, NS_KEY_HOVER, NS_KEY_PRESSED, NS_KEY_LATCHED };
    double worst_text = 99.0, worst_icon = 99.0; char wt[64] = "", wi[64] = "";
    for (int th = 0; th < NUM_UI_THEMES; th++) {
        ThemeTokens t; ThemeSurface chat[2]; Surf sv[8];
        ui_theme_resolve(ui_theme_get(th), &t);
        int n = collect_surfaces(&t, sv, chat);
        for (int i = 0; i < n; i++)
            for (int k = 0; k < 4; k++) {
                NsKeyColours c;
                colours(&sv[i], &t, st[k], &c);
                double m = theme_contrast(c.label, c.face_top);
                double b = theme_contrast(c.label, c.face_bottom);
                if (b < m) m = b;
                if (sv[i].icon) {
                    if (m < worst_icon) { worst_icon = m; snprintf(wi, sizeof wi, "theme %d %s state %d", th, sv[i].name, k); }
                } else if (m < worst_text) {
                    worst_text = m; snprintf(wt, sizeof wt, "theme %d %s state %d", th, sv[i].name, k);
                }
                if (m < floor_of(&sv[i]))
                    printf("  theme %d %s state %d: label %.2f:1\n", th, sv[i].name, k, m);
                ASSERT_TRUE(m >= floor_of(&sv[i]));
                if (sv[i].icon && theme_contrast(0xFFFFFFu, sv[i].s->base) >= ICON_FLOOR) {
                    ASSERT_EQ(c.label, 0xFFFFFFu);           /* the glyph stays white */
                } else {
                    ASSERT_EQ(c.label, sv[i].s->label);      /* the label never changes */
                }
            }
    }
    printf("  worst text label contrast: %.3f:1 (%s)\n", worst_text, wt);
    printf("  worst icon glyph contrast: %.3f:1 (%s)\n", worst_icon, wi);
    TEST_END();
}

int test_ns_key_icon_keys_keep_chat_colours(void)
{
    TEST_BEGIN();
    for (int th = 0; th < NUM_UI_THEMES; th++) {
        ThemeTokens t; ThemeSurface chat[2]; Surf sv[8];
        ui_theme_resolve(ui_theme_get(th), &t);
        collect_surfaces(&t, sv, chat);
        for (int i = 6; i < 8; i++) {
            NsKeyColours rest, hov, pr;
            double white = theme_contrast(0xFFFFFFu, sv[i].s->base);
            colours(&sv[i], &t, NS_KEY_REST, &rest);
            colours(&sv[i], &t, NS_KEY_HOVER, &hov);
            colours(&sv[i], &t, NS_KEY_PRESSED, &pr);
            printf("  theme %d %-8s base L* %.1f white:base %.2f:1 -> glyph %06X | worst rest %.2f hover %.2f pressed %.2f | rest mean L* %.2f (base %.2f)\n",
                   th, sv[i].name, theme_lstar(sv[i].s->base), white, rest.label,
                   worst_of(&rest), worst_of(&hov), worst_of(&pr),
                   face_mean_lstar(&rest), theme_lstar(sv[i].s->base));
            if (white >= ICON_FLOOR) ASSERT_EQ(rest.label, 0xFFFFFFu);
        }
    }
    TEST_END();
}

int test_ns_key_face_stays_near_base(void)
{
    TEST_BEGIN();
    double worst = 0.0; char where[64] = "";
    for (int th = 0; th < NUM_UI_THEMES; th++) {
        ThemeTokens t; ThemeSurface chat[2]; Surf sv[8];
        ui_theme_resolve(ui_theme_get(th), &t);
        int n = collect_surfaces(&t, sv, chat);
        for (int i = 0; i < n; i++) {
            NsKeyColours c;
            colours(&sv[i], &t, NS_KEY_REST, &c);
            double drift = dabs(face_mean_lstar(&c) - theme_lstar(sv[i].s->base));
            if (drift > worst) { worst = drift; snprintf(where, sizeof where, "theme %d %s", th, sv[i].name); }
            /* text surfaces stay within 3 L* at rest (the pre-fix slide drifted
             * about 4.5); icon surfaces, fitted to 3:1, within one step */
            double bound = sv[i].icon ? UI_THEME_STEP : 3.0;
            if (!(drift <= bound))
                printf("  theme %d %s: rest face mean %.2f vs base %.2f\n", th, sv[i].name,
                       face_mean_lstar(&c), theme_lstar(sv[i].s->base));
            ASSERT_TRUE(drift <= bound);
        }
    }
    printf("  largest rest drift from base: %.3f L* (%s)\n", worst, where);
    TEST_END();
}

/* Guards against channel clamping shifting the hue: theme_shift_lightness()
 * rescales linear light, so only a clamp (or rounding) can move it.  Measured
 * in the same linear-light HSV space. */
int test_ns_key_face_hue_not_shifted_by_clamping(void)
{
    TEST_BEGIN();
    static const NsKeyState st[3] = { NS_KEY_REST, NS_KEY_HOVER, NS_KEY_PRESSED };
    double worst = 0.0; char where[64] = ""; int checked = 0;
    for (int th = 0; th < NUM_UI_THEMES; th++) {
        ThemeTokens t; ThemeSurface chat[2]; Surf sv[8];
        ui_theme_resolve(ui_theme_get(th), &t);
        int n = collect_surfaces(&t, sv, chat);
        for (int i = 0; i < n; i++) {
            if (!chromatic(sv[i].s->base)) continue;
            for (int k = 0; k < 3; k++) {
                NsKeyColours c;
                colours(&sv[i], &t, st[k], &c);
                double d1 = hue_diff(c.face_top, sv[i].s->base);
                double d2 = hue_diff(c.face_bottom, sv[i].s->base);
                double d = d1 > d2 ? d1 : d2;
                if (chromatic(c.face_top) && chromatic(c.face_bottom)) checked++;
                if (d > worst) { worst = d; snprintf(where, sizeof where, "theme %d %s state %d", th, sv[i].name, k); }
                if (!(d <= 4.0))
                    printf("  theme %d %s state %d: hue off by %.2f deg\n", th, sv[i].name, k, d);
                ASSERT_TRUE(d <= 4.0);
            }
        }
    }
    ASSERT_TRUE(checked > 0);
    printf("  largest hue change: %.3f deg (%s)\n", worst, where);
    TEST_END();
}

/* CIE L*a*b* (D65) of an sRGB colour. */
static void lab_of(unsigned int c, double *L, double *a, double *b)
{
    double r = lin((c >> 16) & 0xFF), g = lin((c >> 8) & 0xFF), bl = lin(c & 0xFF);
    double x = (0.4124564 * r + 0.3575761 * g + 0.1804375 * bl) / 0.95047;
    double y = 0.2126729 * r + 0.7151522 * g + 0.0721750 * bl;
    double z = (0.0193339 * r + 0.1191920 * g + 0.9503041 * bl) / 1.08883;
    double fx = x > 0.008856 ? cbrt(x) : 7.787 * x + 16.0 / 116.0;
    double fy = y > 0.008856 ? cbrt(y) : 7.787 * y + 16.0 / 116.0;
    double fz = z > 0.008856 ? cbrt(z) : 7.787 * z + 16.0 / 116.0;
    *L = 116.0 * fy - 16.0; *a = 500.0 * (fx - fy); *b = 200.0 * (fy - fz);
}

static double lab_chroma(unsigned int c)
{
    double L, a, b; lab_of(c, &L, &a, &b);
    return sqrt(a * a + b * b);
}

static double lab_hue_diff(unsigned int p, unsigned int q)
{
    double L, a1, b1, a2, b2, d;
    lab_of(p, &L, &a1, &b1); lab_of(q, &L, &a2, &b2);
    d = dabs(atan2(b1, a1) - atan2(b2, a2)) * 180.0 / 3.14159265358979323846;
    return d > 180.0 ? 360.0 - d : d;
}

int test_ns_key_face_keeps_cielab_hue(void)
{
    TEST_BEGIN();
    static const NsKeyState st[3] = { NS_KEY_REST, NS_KEY_HOVER, NS_KEY_PRESSED };
    double worst = 0.0; char where[64] = ""; int checked = 0;
    for (int th = 0; th < NUM_UI_THEMES; th++) {
        ThemeTokens t; ThemeSurface chat[6]; Surf sv[12];
        ui_theme_resolve(ui_theme_get(th), &t);
        int n = collect_with_cells(&t, sv, chat);
        for (int i = 0; i < n; i++) {
            if (lab_chroma(sv[i].s->base) < 15.0) continue;
            for (int k = 0; k < 3; k++) {
                NsKeyColours c;
                colours(&sv[i], &t, st[k], &c);
                double d1 = lab_hue_diff(c.face_top, sv[i].s->base);
                double d2 = lab_hue_diff(c.face_bottom, sv[i].s->base);
                double d = d1 > d2 ? d1 : d2;
                checked++;
                if (d > worst) { worst = d; snprintf(where, sizeof where, "theme %d %s state %d", th, sv[i].name, k); }
                if (!(d <= 6.0))
                    printf("  theme %d %s state %d: CIELAB hue off by %.2f deg\n", th, sv[i].name, k, d);
                ASSERT_TRUE(d <= 6.0);
            }
        }
    }
    ASSERT_TRUE(checked > 0);
    printf("  largest CIELAB hue change: %.3f deg (%s), %d faces checked\n", worst, where, checked);
    TEST_END();
}

/* The hover face moves the same way the surface's own hover does. */
int test_ns_key_hover_direction_follows_surface(void)
{
    TEST_BEGIN();
    for (int th = 0; th < NUM_UI_THEMES; th++) {
        ThemeTokens t; ThemeSurface chat[6]; Surf sv[12];
        ui_theme_resolve(ui_theme_get(th), &t);
        int n = collect_with_cells(&t, sv, chat);
        for (int i = 0; i < n; i++) {
            NsKeyColours rest, hov;
            colours(&sv[i], &t, NS_KEY_REST, &rest);
            colours(&sv[i], &t, NS_KEY_HOVER, &hov);
            double face = face_mean_lstar(&hov) - face_mean_lstar(&rest);
            /* an icon key with a white glyph steps away from white (darker) */
            int white_glyph = sv[i].icon && theme_contrast(0xFFFFFFu, sv[i].s->base) >= ICON_FLOOR;
            double want = white_glyph ? -1.0
                        : theme_lstar(sv[i].s->hover) - theme_lstar(sv[i].s->base);
            if ((face > 0) != (want > 0) || face == 0.0 || want == 0.0)
                printf("  theme %d %s: hover face %+.2f, surface hover %+.2f\n", th, sv[i].name, face, want);
            ASSERT_TRUE(face != 0.0 && want != 0.0);
            ASSERT_TRUE((face > 0) == (want > 0));
        }
    }
    TEST_END();
}

/* ns_key_colours / ns_key_icon_colours given NS_KEY_DISABLED must not give a
 * live-looking key: a flat face of surf->disabled, no highlight/lip/shadow
 * difference, no border, label dimmed toward the face. */
int test_ns_key_disabled_state_is_safe_from_surfaces(void)
{
    TEST_BEGIN();
    for (int th = 0; th < NUM_UI_THEMES; th++) {
        ThemeTokens t; ThemeSurface chat[6]; Surf sv[12];
        ui_theme_resolve(ui_theme_get(th), &t);
        int n = collect_with_cells(&t, sv, chat);
        for (int i = 0; i < n; i++) {
            NsKeyColours c, rest;
            colours(&sv[i], &t, NS_KEY_DISABLED, &c);
            colours(&sv[i], &t, NS_KEY_REST, &rest);
            ASSERT_EQ(c.face_top, sv[i].s->disabled);
            ASSERT_EQ(c.face_bottom, sv[i].s->disabled);
            ASSERT_EQ(c.highlight, c.face_top);
            ASSERT_EQ(c.lip, c.face_top);
            ASSERT_EQ(c.shadow, c.face_top);
            ASSERT_EQ(c.has_border, 0);
            ASSERT_TRUE(c.face_top != rest.face_top);
            /* the label is between the face and its live colour */
            ASSERT_TRUE(theme_contrast(c.label, c.face_top) <
                        theme_contrast(rest.label, c.face_top) + 1e-9);
            ASSERT_TRUE(c.label != rest.label || rest.label == c.face_top);
        }
    }
    TEST_END();
}

/* A greyed Save is plainly dimmer than text_disabled and still readable. */
int test_ns_key_quiet_label(void)
{
    TEST_BEGIN();
    for (int i = 0; i < NUM_UI_THEMES; i++) {
        ThemeTokens t;
        ui_theme_resolve(ui_theme_get(i), &t);
        double c = theme_contrast(ns_key_quiet_label(&t), t.bg_secondary.base);
        ASSERT_TRUE(c >= 3.0 && c < 4.0);
        ASSERT_TRUE(c < theme_contrast(t.text_disabled, t.bg_secondary.base));
    }
    TEST_END();
}

/* has_border is set for the disabled key only (0 is black, not "none"). */
int test_ns_key_has_border_only_when_disabled(void)
{
    TEST_BEGIN();
    for (int th = 0; th < NUM_UI_THEMES; th++) {
        ThemeTokens t; ThemeSurface chat[6]; Surf sv[12];
        NsKeyColours d;
        ui_theme_resolve(ui_theme_get(th), &t);
        ns_key_disabled_colours(&t, &d);
        ASSERT_EQ(d.has_border, 1);
        int n = collect_with_cells(&t, sv, chat);
        for (int i = 0; i < n; i++)
            for (int s = NS_KEY_REST; s <= NS_KEY_DISABLED; s++) {
                NsKeyColours c;
                colours(&sv[i], &t, (NsKeyState)s, &c);
                ASSERT_EQ(c.has_border, 0);
            }
    }
    TEST_END();
}

/* A contrived surface where the 2.25 L* pressed gap cannot be met: the gap is
 * relaxed, not the face flattened.  Pressed stays flipped and darker. */
int test_ns_key_pressed_relaxes_gap_before_flattening(void)
{
    TEST_BEGIN();
    ThemeTokens t;
    ui_theme_resolve(ui_theme_get(0), &t);
    /* Found by sweeping greys: label 0x7D7D7D on base 0x101010 fits at the
     * contrast limit, so no bottom gives the 2.25 L* gap, but a lighter
     * bottom with a smaller gap holds -- the old code flattened here. */
    ThemeSurface s; NsKeyColours rest, pr;
    ns_key_surface_with_label(0x101010u, 0x7D7D7Du, &t, &s);
    ns_key_colours(&s, t.bg_primary.base, t.is_dark, NS_KEY_REST, &rest);
    ns_key_colours(&s, t.bg_primary.base, t.is_dark, NS_KEY_PRESSED, &pr);
    double gap = face_mean_lstar(&rest) - face_mean_lstar(&pr);
    printf("  contrived surface: pressed gap %.2f L*, pressed %.2f/%.2f\n", gap,
           theme_lstar(pr.face_top), theme_lstar(pr.face_bottom));
    ASSERT_TRUE(gap < 2.25);                                  /* the full gap is out of reach */
    ASSERT_TRUE(gap > 0.0);                                   /* but pressed is still darker */
    ASSERT_TRUE(theme_lstar(pr.face_top) < theme_lstar(pr.face_bottom));   /* and not flat */
    ASSERT_TRUE(worst_of(&pr) >= TEXT_FLOOR);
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

int test_ns_key_hover_is_visible_everywhere(void)
{
    TEST_BEGIN();
    double min_sep = 99.0; char where[64] = "";
    for (int th = 0; th < NUM_UI_THEMES; th++) {
        ThemeTokens t; ThemeSurface chat[6]; Surf sv[12];
        ui_theme_resolve(ui_theme_get(th), &t);
        int n = collect_with_cells(&t, sv, chat);
        for (int i = 0; i < n; i++) {
            NsKeyColours rest, hov;
            colours(&sv[i], &t, NS_KEY_REST, &rest);
            colours(&sv[i], &t, NS_KEY_HOVER, &hov);
            double sep = dabs(face_mean_lstar(&hov) - face_mean_lstar(&rest));
            if (sep < min_sep) { min_sep = sep; snprintf(where, sizeof where, "theme %d %s", th, sv[i].name); }
            if (!(sep >= 0.75 * UI_THEME_STEP))
                printf("  theme %d %s: hover %.2f vs rest %.2f (%.2f L*)\n", th, sv[i].name,
                       face_mean_lstar(&hov), face_mean_lstar(&rest), sep);
            ASSERT_TRUE(sep >= 0.75 * UI_THEME_STEP);
        }
        /* The Auto-approve and level cells (ns_key_level_cell / auto_cell):
         * a latched cell, hot against not hot; a standing one (Auto off, a
         * cell above the ceiling), hover against rest.  The hot latched face
         * must also keep the 4.5:1 label floor. */
        {
            const ThemeSurface *intents[4] = { &t.success, &t.warning, &t.danger, &t.info };
            static const char *inm[4] = { "success", "warning", "danger", "info" };
            for (int k = 0; k < 4; k++) {
                for (int mode = 0; mode < 4; mode++) {
                    NsKeyCell a, b; NsKeyColours ca, cb; char nm[48];
                    int standing = 0;
                    if (mode < 2) {          /* level cell, auto off / on */
                        ns_key_level_cell(&t, intents[k], 1, mode, 0, &a);
                        ns_key_level_cell(&t, intents[k], 1, mode, 1, &b);
                        snprintf(nm, sizeof nm, "level %s auto %d", inm[k], mode);
                    } else if (mode == 2) {  /* the Auto key, on */
                        ns_key_auto_cell(&t, intents[k], 1, 0, &a);
                        ns_key_auto_cell(&t, intents[k], 1, 1, &b);
                        snprintf(nm, sizeof nm, "auto on %s", inm[k]);
                    } else {                 /* standing: Auto off, a dim cell */
                        if (k == 0) { ns_key_auto_cell(&t, intents[k], 0, 0, &a); standing = 1; }
                        else if (k == 1) { ns_key_level_cell(&t, intents[k], 0, 0, 0, &a); standing = 2; }
                        else continue;
                        b = a;
                        snprintf(nm, sizeof nm, standing == 1 ? "auto off" : "dim cell");
                    }
                    if (standing == 2) {
                        ns_key_dim_colours(&a.surface, t.bg_primary.base, t.is_dark, NS_KEY_REST, &ca);
                        ns_key_dim_colours(&a.surface, t.bg_primary.base, t.is_dark, NS_KEY_HOVER, &cb);
                    } else if (standing == 1) {
                        ns_key_colours(&a.surface, t.bg_primary.base, t.is_dark, NS_KEY_REST, &ca);
                        ns_key_colours(&a.surface, t.bg_primary.base, t.is_dark, NS_KEY_HOVER, &cb);
                        ASSERT_TRUE(worst_of(&cb) >= TEXT_FLOOR);
                    } else {
                        ASSERT_EQ(a.latched, 1);
                        ns_key_colours(&a.surface, t.bg_primary.base, t.is_dark, NS_KEY_LATCHED, &ca);
                        ns_key_colours(&b.surface, t.bg_primary.base, t.is_dark, NS_KEY_LATCHED, &cb);
                        ASSERT_TRUE(worst_of(&cb) >= TEXT_FLOOR);
                    }
                    double sep = dabs(face_mean_lstar(&cb) - face_mean_lstar(&ca));
                    if (sep < min_sep) { min_sep = sep; snprintf(where, sizeof where, "theme %d %s", th, nm); }
                    if (!(sep >= 0.75 * UI_THEME_STEP))
                        printf("  theme %d %s: hot %.2f vs not %.2f (%.2f L*)\n", th, nm,
                               face_mean_lstar(&cb), face_mean_lstar(&ca), sep);
                    ASSERT_TRUE(sep >= 0.75 * UI_THEME_STEP);
                }
            }
        }
    }
    printf("  minimum hover separation: %.3f L* (%s)\n", min_sep, where);
    TEST_END();
}

int test_ns_key_disabled_is_flat(void)
{
    TEST_BEGIN();
    for (int th = 0; th < NUM_UI_THEMES; th++) {
        ThemeTokens t;
        NsKeyColours c;
        NsKeyGeom g;
        NsRect r = { 0, 0, 80, 30 };
        ui_theme_resolve(ui_theme_get(th), &t);
        ns_key_disabled_colours(&t, &c);
        ASSERT_EQ(c.face_top, c.face_bottom);
        ASSERT_EQ(c.face_top, t.bg_secondary.base);
        ASSERT_EQ(c.has_border, 1);
        ASSERT_EQ(c.border, t.border);
        ASSERT_EQ(c.label, t.text_disabled);
        ASSERT_EQ(c.highlight, c.face_top);          /* no lip, shadow or highlight */
        ASSERT_EQ(c.lip, c.face_top);
        ASSERT_EQ(c.shadow, c.face_top);
        ns_key_geom(r, 96, NS_KEY_DISABLED, &g);
        ASSERT_EQ(g.lip.h, 0); ASSERT_EQ(g.shadow.h, 0);
    }
    TEST_END();
}

int test_ns_key_fit_failure_uses_best_attempt(void)
{
    TEST_BEGIN();
    /* A mid-grey label on a mid-grey fill: no face reaches 4.5:1 (the best
     * is the darkest clamp, about 4.4:1).  This proves a failed fit is not
     * left at the flat base (1:1): it ends at the best contrast the search
     * found.  (It cannot tell best from last: the search only moves away
     * from the label, so the best-attempt tracking is defensive.) */
    ThemeTokens t;
    ThemeSurface s;
    NsKeyColours c;
    ui_theme_resolve(ui_theme_get(0), &t);
    ns_key_surface_with_label(0x777777u, 0x777777u, &t, &s);
    ASSERT_EQ(s.label, 0x777777u);
    ns_key_colours(&s, t.bg_primary.base, t.is_dark, NS_KEY_REST, &c);
    double worst = theme_contrast(c.label, c.face_top);
    double b = theme_contrast(c.label, c.face_bottom);
    if (b < worst) worst = b;
    double best_possible = theme_contrast(0x777777u, 0x080808u);
    double lt = theme_contrast(0x777777u, 0xF7F7F7u);
    if (lt > best_possible) best_possible = lt;
    printf("  contrived surface: worst %.3f:1, best possible %.3f:1, flat base %.3f:1\n",
           worst, best_possible, theme_contrast(0x777777u, 0x777777u));
    ASSERT_TRUE(best_possible < 4.5);               /* really unreachable */
    ASSERT_TRUE(worst > theme_contrast(0x777777u, 0x777777u));
    ASSERT_TRUE(worst >= best_possible - 0.001);
    TEST_END();
}

int test_ns_key_latched_cell_label_contrast(void)
{
    TEST_BEGIN();
    double worst = 99.0; char where[64] = "";
    for (int th = 0; th < NUM_UI_THEMES; th++) {
        ThemeTokens t;
        unsigned int intent[4];
        static const char *nm[4] = { "success", "warning", "danger", "info" };
        ui_theme_resolve(ui_theme_get(th), &t);
        intent[0] = t.success.base; intent[1] = t.warning.base;
        intent[2] = t.danger.base;  intent[3] = t.info.base;
        for (int i = 0; i < 4; i++) {
            unsigned int face = ns_key_latched_cell_face(&t, intent[i]);
            ASSERT_EQ(face, theme_blend(t.raised.base, intent[i], 0.30));
            ASSERT_EQ(face & 0xFF000000u, 0u);               /* packed 0x00RRGGBB */
            double m = theme_contrast(t.text_main, face);
            /* and the key drawn latched on that face, label text_main */
            ThemeSurface s; NsKeyColours c;
            ns_key_surface_with_label(face, t.text_main, &t, &s);
            ns_key_colours(&s, t.bg_primary.base, t.is_dark, NS_KEY_LATCHED, &c);
            double a = theme_contrast(c.label, c.face_top), bb = theme_contrast(c.label, c.face_bottom);
            if (a < m) m = a;
            if (bb < m) m = bb;
            if (m < worst) { worst = m; snprintf(where, sizeof where, "theme %d %s", th, nm[i]); }
            if (m < TEXT_FLOOR) printf("  theme %d %s cell: text_main %.2f:1\n", th, nm[i], m);
            ASSERT_TRUE(m >= TEXT_FLOOR);
        }
    }
    printf("  worst latched cell contrast: %.3f:1 (%s)\n", worst, where);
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

int test_ns_key_focus_ring_contrast(void)
{
    TEST_BEGIN();
    int kept = 0, swapped = 0;
    for (int th = 0; th < NUM_UI_THEMES; th++) {
        ThemeTokens t;
        Surf sv[16];
        ThemeSurface store[6];
        ui_theme_resolve(ui_theme_get(th), &t);
        int n = collect_with_cells(&t, sv, store);
        for (int i = 0; i < n; i++) {
            for (int st = NS_KEY_REST; st <= NS_KEY_LATCHED; st++) {
                NsKeyColours c;
                colours(&sv[i], &t, (NsKeyState)st, &c);
                unsigned int ring = ns_key_focus_colour(&t, &c);
                double a = theme_contrast(ring, c.face_top);
                double b = theme_contrast(ring, c.face_bottom);
                if (a < 3.0 || b < 3.0)
                    printf("  theme %d %s state %d: ring %.2f / %.2f\n", th, sv[i].name, st, a, b);
                ASSERT_TRUE(a >= 3.0 && b >= 3.0);
                if (ring == t.focus) kept++; else swapped++;
            }
        }
    }
    printf("  focus ring: tokens->focus kept %d times, label used %d times\n", kept, swapped);
    ASSERT_TRUE(swapped > 0);   /* the accent key really needs the fallback */
    TEST_END();
}

/* ===========================================================================
 * The level strip's keys (Tactile UI, task 4) -- spec section 2.
 * ===========================================================================
 */

#define DIM_FLOOR 3.0    /* a label dimmed on purpose (text_disabled) */

/* The colours ns_draw_policy / ns_draw_auto_button really draw for a cell. */
static void cell_colours(const ThemeTokens *t, const NsKeyCell *c, NsKeyState st,
                         NsKeyColours *out)
{
    if (c->dim) ns_key_dim_colours(&c->surface, t->bg_primary.base, t->is_dark, st, out);
    else        ns_key_colours(&c->surface, t->bg_primary.base, t->is_dark, st, out);
}

static double worst_vs(unsigned int fg, const NsKeyColours *c)
{
    double a = theme_contrast(fg, c->face_top), b = theme_contrast(fg, c->face_bottom);
    return a < b ? a : b;
}

static const ThemeSurface *intent_of(const ThemeTokens *t, int i)
{
    switch (i) {
    case 0:  return &t->success;
    case 1:  return &t->info;
    case 2:  return &t->warning;
    default: return &t->danger;
    }
}

int test_ns_key_level_cell_surfaces(void)
{
    TEST_BEGIN();
    for (int th = 0; th < NUM_UI_THEMES; th++) {
        ThemeTokens t;
        ui_theme_resolve(ui_theme_get(th), &t);
        for (int i = 0; i < 4; i++) {
            const ThemeSurface *in = intent_of(&t, i);
            NsKeyCell c;
            /* allowed, auto off: the latched 0.30 tint with text_main */
            ns_key_level_cell(&t, in, 1, 0, 0, &c);
            ASSERT_TRUE(c.latched && !c.dim);
            ASSERT_EQ(c.surface.base, ns_key_latched_cell_face(&t, in->base));
            ASSERT_EQ(c.surface.label, t.text_main);
            /* allowed, auto on: the intent's solid face and label */
            ns_key_level_cell(&t, in, 1, 1, 0, &c);
            ASSERT_TRUE(c.latched && !c.dim);
            ASSERT_EQ(c.surface.base, in->base);
            ASSERT_EQ(c.surface.label, in->label);
            /* hot: the same key, its face moved away from the label */
            NsKeyCell hot;
            ns_key_level_cell(&t, in, 1, 1, 1, &hot);
            ASSERT_TRUE(hot.latched);
            ASSERT_TRUE(hot.surface.base != c.surface.base);
            ASSERT_EQ(hot.surface.label, in->label);
            /* above the ceiling: standing, raised, text_disabled, whatever auto is */
            for (int a = 0; a < 2; a++) {
                ns_key_level_cell(&t, in, 0, a, 0, &c);
                ASSERT_TRUE(!c.latched && c.dim);
                ASSERT_EQ(c.surface.base, t.raised.base);
                ASSERT_EQ(c.surface.hover, t.raised.hover);
                ASSERT_EQ(c.surface.label, t.text_disabled);
            }
            /* the Auto-approve key */
            ns_key_auto_cell(&t, in, 1, 0, &c);
            ASSERT_TRUE(c.latched && !c.dim);
            ASSERT_EQ(c.surface.base, in->base);
            ASSERT_EQ(c.surface.label, in->label);
            ns_key_auto_cell(&t, in, 0, 0, &c);
            ASSERT_TRUE(!c.latched && !c.dim);
            ASSERT_EQ(c.surface.base, t.raised.base);
            ASSERT_EQ(c.surface.label, t.text_dim);
            /* the LED */
            ASSERT_EQ(ns_key_led_colour(&t, in, 1), in->label);
            ASSERT_EQ(ns_key_led_colour(&t, in, 0),
                      theme_blend(t.bg_secondary.base, t.text_dim, 0.4));
        }
    }
    TEST_END();
}

/* Every cell state x every theme x every intent: the label holds its floor on
 * both gradient ends of the face as drawn -- 4.5 for the latched tint, the
 * latched solid face (at rest and hot) and the Auto-approve key off, 3.0
 * (the spec's text_disabled threshold) for a standing key above the ceiling
 * at rest, hot and held -- and the standing key keeps its raised look (its
 * face stays within a step of raised.base). */
int test_ns_key_level_cell_contrast_every_state(void)
{
    TEST_BEGIN();
    double worst_text = 99.0, worst_dim = 99.0;
    for (int th = 0; th < NUM_UI_THEMES; th++) {
        ThemeTokens t;
        ui_theme_resolve(ui_theme_get(th), &t);
        for (int i = 0; i < 4; i++) {
            const ThemeSurface *in = intent_of(&t, i);
            for (int auto_on = 0; auto_on < 2; auto_on++) {
                for (int hot = 0; hot < 2; hot++) {
                    NsKeyCell c; NsKeyColours k;
                    ns_key_level_cell(&t, in, 1, auto_on, hot, &c);       /* latched */
                    cell_colours(&t, &c, NS_KEY_LATCHED, &k);
                    double w = worst_vs(k.label, &k);
                    if (w < worst_text) worst_text = w;
                    if (w < TEXT_FLOOR)
                        printf("  theme %d intent %d auto %d hot %d latched: %.2f:1\n", th, i, auto_on, hot, w);
                    ASSERT_TRUE(w >= TEXT_FLOOR);
                }
                NsKeyCell c; NsKeyColours k;
                ns_key_level_cell(&t, in, 0, auto_on, 0, &c);             /* standing */
                for (int st = NS_KEY_REST; st <= NS_KEY_PRESSED; st++) {
                    cell_colours(&t, &c, (NsKeyState)st, &k);
                    ASSERT_EQ(k.label, t.text_disabled);
                    double w = worst_vs(k.label, &k);
                    if (w < worst_dim) worst_dim = w;
                    if (w < DIM_FLOOR)
                        printf("  theme %d intent %d standing state %d: %.2f:1\n", th, i, st, w);
                    ASSERT_TRUE(w >= DIM_FLOOR);
                    double mean = (theme_lstar(k.face_top) + theme_lstar(k.face_bottom)) / 2.0;
                    double d = mean - theme_lstar(t.raised.base);
                    if (d < 0) d = -d;
                    if (st != NS_KEY_PRESSED && d > 2.0 * UI_THEME_STEP)
                        printf("  theme %d standing state %d: face moved %.1f L*\n", th, st, d);
                    if (st != NS_KEY_PRESSED) ASSERT_TRUE(d <= 2.0 * UI_THEME_STEP);
                }
            }
            /* the Auto-approve key */
            NsKeyCell c; NsKeyColours k;
            ns_key_auto_cell(&t, in, 0, 0, &c);                           /* off: standing, text_dim */
            for (int st = NS_KEY_REST; st <= NS_KEY_PRESSED; st++) {
                cell_colours(&t, &c, (NsKeyState)st, &k);
                double w = worst_vs(k.label, &k);
                if (w < worst_text) worst_text = w;
                if (w < TEXT_FLOOR)
                    printf("  theme %d intent %d auto key off state %d: %.2f:1\n", th, i, st, w);
                ASSERT_TRUE(w >= TEXT_FLOOR);
            }
            for (int hot = 0; hot < 2; hot++) {                           /* on: latched, intent */
                ns_key_auto_cell(&t, in, 1, hot, &c);
                cell_colours(&t, &c, NS_KEY_LATCHED, &k);
                double w = worst_vs(k.label, &k);
                if (w < worst_text) worst_text = w;
                ASSERT_TRUE(w >= TEXT_FLOOR);
            }
        }
    }
    printf("  worst level-key contrast: text %.3f:1, dim %.3f:1\n", worst_text, worst_dim);
    TEST_END();
}

/* The LED against the key face it sits on: lit, the intent's label on the
 * latched intent face (3:1, WCAG 1.4.11 -- it carries the "on" state next to
 * the label); unlit, text_dim at 40% over bg_secondary on the standing raised
 * key, which is an off indicator and is held only to being visible against
 * the face (1.2:1) -- the on/off state is also carried by the key being
 * latched down and by its colours. */
int test_ns_key_led_contrast(void)
{
    TEST_BEGIN();
    double worst_on = 99.0, worst_off = 99.0;
    for (int th = 0; th < NUM_UI_THEMES; th++) {
        ThemeTokens t;
        ui_theme_resolve(ui_theme_get(th), &t);
        for (int i = 0; i < 4; i++) {
            const ThemeSurface *in = intent_of(&t, i);
            NsKeyCell c; NsKeyColours k;
            for (int hot = 0; hot < 2; hot++) {
                ns_key_auto_cell(&t, in, 1, hot, &c);
                cell_colours(&t, &c, NS_KEY_LATCHED, &k);
                double w = worst_vs(ns_key_led_colour(&t, in, 1), &k);
                if (w < worst_on) worst_on = w;
                if (w < 3.0) printf("  theme %d intent %d lit LED hot %d: %.2f:1\n", th, i, hot, w);
                ASSERT_TRUE(w >= 3.0);
            }
            ns_key_auto_cell(&t, in, 0, 0, &c);
            for (int st = NS_KEY_REST; st <= NS_KEY_PRESSED; st++) {
                cell_colours(&t, &c, (NsKeyState)st, &k);
                double w = worst_vs(ns_key_led_colour(&t, in, 0), &k);
                if (w < worst_off) worst_off = w;
                if (w < 1.2) printf("  theme %d unlit LED state %d: %.2f:1\n", th, st, w);
                ASSERT_TRUE(w >= 1.2);
            }
        }
    }
    printf("  worst LED contrast: lit %.3f:1, unlit %.3f:1\n", worst_on, worst_off);
    TEST_END();
}

/* The maintainer's ruling of 2026-12-22, "reduce the shading for all buttons
 * by 66%": on every theme and surface the face's gradient, its highlight, the
 * lip and the shadow are at most 34% of the first design's (9 L* of gradient;
 * highlight blend 0.22 / 0.40; lip 21 / 12 L*; shadow blend 0.50 / 0.20). */
int test_ns_key_shading_is_a_third_of_the_first_design(void)
{
    TEST_BEGIN();
    const double keep = 0.34, slack = 0.6;   /* 8-bit rounding, in L* */
    for (int th = 0; th < NUM_UI_THEMES; th++) {
        ThemeTokens t; ThemeSurface chat[6]; Surf sv[12];
        ui_theme_resolve(ui_theme_get(th), &t);
        int n = collect_with_cells(&t, sv, chat);
        for (int i = 0; i < n; i++) {
            NsKeyColours c;
            colours(&sv[i], &t, NS_KEY_REST, &c);
            double grad = theme_lstar(c.face_top) - theme_lstar(c.face_bottom);
            double lip  = theme_lstar(c.face_bottom) - theme_lstar(c.lip);
            /* The highlight is a blend toward white and the shadow one toward
             * black: neither goes past the same blend at 34% strength. */
            double hl  = theme_lstar(c.highlight);
            double hl_max = theme_lstar(theme_blend(c.face_top, 0xFFFFFFu,
                                                    (t.is_dark ? 0.22 : 0.40) * keep));
            double sh  = theme_lstar(c.shadow);
            double sh_min = theme_lstar(theme_blend(t.bg_primary.base, 0x000000u,
                                                    (t.is_dark ? 0.50 : 0.20) * keep));
            if (grad > 9.0 * keep + slack || hl > hl_max + 0.2 || sh < sh_min - 0.2 ||
                lip > (t.is_dark ? 21.0 : 12.0) * keep + slack)
                printf("  theme %d %s: gradient %.2f lip %.2f highlight %.2f (max %.2f) shadow %.2f (min %.2f)\n",
                       th, sv[i].name, grad, lip, hl, hl_max, sh, sh_min);
            ASSERT_TRUE(grad <= 9.0 * keep + slack);
            ASSERT_TRUE(lip <= (t.is_dark ? 21.0 : 12.0) * keep + slack);
            ASSERT_TRUE(lip > 0.0);                  /* still there */
            ASSERT_TRUE(hl <= hl_max + 0.2);
            ASSERT_TRUE(sh >= sh_min - 0.2);
        }
    }
    TEST_END();
}
