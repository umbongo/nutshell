#include "ns_key.h"
#include "ns_scale.h"
#include "ns_type.h"
#include "theme.h"
#include <string.h>

/* Gradient and lip amounts, in CIE L* units (UI_THEME_STEP = 6).  The
 * mockup's recipe was +5 on top, -4 on the bottom and a lip 3-4 steps down.
 * KEY_SHADE keeps 34% of that: the maintainer's ruling of 2026-12-22, "reduce
 * the shading for all buttons by 66%".  It scales the gradient, the
 * highlight, the lip and the shadow alike, for every key. */
#define KEY_SHADE      0.34
#define KEY_TOP_UP     (5.0 * KEY_SHADE)  /* rest: top of the face lighter than base */
#define KEY_BOT_DOWN   (4.0 * KEY_SHADE)  /* rest: bottom darker than base           */
#define KEY_PRESS_DROP 4.0   /* pressed: the top this much below rest's dark end, at most */
#define KEY_PRESS_FLIP 1.0   /* pressed: the bottom this much above the top, at most */
#define KEY_PRESS_GAP  2.25  /* pressed: mean at least this far below rest's (tested floor 2;
                              * 1.4 on warning, where no key is ever pressed) */
#define KEY_LIP_DARK   (3.5 * UI_THEME_STEP * KEY_SHADE)  /* dark themes  */
#define KEY_LIP_LIGHT  (2.0 * UI_THEME_STEP * KEY_SHADE)  /* light themes: softer */
#define KEY_GLINT_DARK   (0.22 * KEY_SHADE)  /* highlight: blend toward white */
#define KEY_GLINT_LIGHT  (0.40 * KEY_SHADE)
#define KEY_SHADOW_DARK  (0.50 * KEY_SHADE)  /* shadow: blend toward black */
#define KEY_SHADOW_LIGHT (0.20 * KEY_SHADE)
#define KEY_TEXT_RATIO 4.5   /* a text label */
#define KEY_ICON_RATIO 3.0   /* an icon glyph: WCAG 1.4.11 */
#define KEY_DIM_RATIO  3.0   /* a label dimmed on purpose (text_disabled) */
#define KEY_FIT_STEP   0.5   /* L* granularity of every search */
#define KEY_SLIDE_MAX  120   /* slide attempts: 60 L*, far past the clamps */

int ns_key_depth(int dpi)
{
    return ns_scale(SZ_KEY_LIP, dpi) + ns_scale(SZ_KEY_SHADOW, dpi);
}

void ns_key_geom(NsRect r, int dpi, NsKeyState s, NsKeyGeom *out)
{
    int total = r.h > 0 ? r.h : 0;
    int lip = ns_scale(SZ_KEY_LIP, dpi);
    int shd = ns_scale(SZ_KEY_SHADOW, dpi);
    int fh;
    NsRect none = { r.x, r.y, 0, 0 };

    /* A rect shorter than the depth loses the shadow first, then the lip. */
    if (lip > total) lip = total;
    if (shd > total - lip) shd = total - lip;
    fh = total - lip - shd;

    out->face = (NsRect){ r.x, r.y, r.w, fh };
    out->lip = out->shadow = none;
    if (s == NS_KEY_PRESSED) {
        out->face.y += lip;       /* sinks onto where the lip was */
    } else if (s != NS_KEY_LATCHED && s != NS_KEY_DISABLED) {
        out->lip    = (NsRect){ r.x, r.y + fh, r.w, lip };
        out->shadow = (NsRect){ r.x, r.y + fh + lip, r.w, shd };
    }
}

static unsigned int shift(unsigned int c, double dl)
{
    return dl == 0.0 ? c : theme_shift_lightness(c, dl);
}

/* The lower of the label's contrasts against the two ends of a face. */
static double face_worst(unsigned int label, unsigned int top, unsigned int bot)
{
    double a = theme_contrast(label, top), b = theme_contrast(label, bot);
    return a < b ? a : b;
}

/* The best attempt so far.  Defensive: the search only moves away from the
 * label, so the best is normally the last, but a failed fit is then never
 * left on whatever happened to be tried last. */
typedef struct {
    unsigned int hi, lo;
    double worst;
    int have;
} Best;

static int try_face(Best *b, unsigned int label, double ratio,
                    unsigned int hi, unsigned int lo)
{
    double w = face_worst(label, hi, lo);
    if (!b->have || w > b->worst) { b->hi = hi; b->lo = lo; b->worst = w; b->have = 1; }
    return w >= ratio;
}

/* Fit a face around `c`: hi = c + KEY_TOP_UP, lo = c - KEY_BOT_DOWN.  When
 * the label fails on an end, the end nearer the label (hi for a lighter
 * label, lo for a darker one) is pulled back toward c in 0.5 L* steps while
 * the other end keeps its full span.  Returns 1 on success; every attempt
 * is offered to `b`. */
static int fit_narrow(Best *b, unsigned int label, double ratio, unsigned int c,
                      unsigned int *hi, unsigned int *lo)
{
    int hi_near = theme_lstar(label) > theme_lstar(c);
    double e = hi_near ? KEY_TOP_UP : KEY_BOT_DOWN;
    for (;;) {
        *hi = shift(c, hi_near ? e : KEY_TOP_UP);
        *lo = shift(c, hi_near ? -KEY_BOT_DOWN : -e);
        if (try_face(b, label, ratio, *hi, *lo)) return 1;
        if (e <= 0.0) return 0;
        e -= KEY_FIT_STEP;
        if (e < 0.0) e = 0.0;
    }
}

/* Fit the rest face around `base`: narrow first; slide the whole face away
 * from the label only when the flat base itself fails; else the best attempt
 * (the narrowing at each centre, the flat centre included, is offered). */
static void fit_face(unsigned int label, double ratio, unsigned int base,
                     unsigned int *hi, unsigned int *lo)
{
    Best b = { 0, 0, 0.0, 0 };
    int away = theme_lstar(label) < theme_lstar(base) ? 1 : -1;
    for (int i = 0; i <= KEY_SLIDE_MAX; i++) {
        unsigned int c = shift(base, away * KEY_FIT_STEP * i);
        if (fit_narrow(&b, label, ratio, c, hi, lo)) return;
    }
    *hi = b.hi;
    *lo = b.lo;
}

static void key_colours(const ThemeSurface *surf, unsigned int label, double ratio,
                        unsigned int on_colour, int is_dark, NsKeyState s,
                        NsKeyColours *out)
{
    unsigned int hi, lo;

    out->label = label;
    out->has_border = 0;
    out->border = 0;

    if (s == NS_KEY_DISABLED) {
        /* A safe fallback: flat, no lip, a label dimmed toward the face. */
        unsigned int face = surf->disabled;
        out->face_top = out->face_bottom = face;
        out->highlight = out->lip = out->shadow = face;
        out->label = theme_blend(label, face, 0.5);
        return;
    }

    fit_face(label, ratio, surf->base, &hi, &lo);

    if (s == NS_KEY_PRESSED || s == NS_KEY_LATCHED) {
        /* Flipped (darker at the top) and sunk.  The top is rest's dark end
         * dropped by the largest d <= KEY_PRESS_DROP at which the label
         * still holds (d = 0 is rest's own end, which holds).  The bottom is
         * the lightest colour up to KEY_PRESS_FLIP above the top that holds
         * and keeps the face's mean at least KEY_PRESS_GAP below rest's, so
         * a rest face pinned at the contrast limit still has a visibly
         * darker pressed face.  When no bottom meets that gap it is relaxed
         * (any lighter bottom that holds) before the face is flattened. */
        double rest_mean = (theme_lstar(hi) + theme_lstar(lo)) / 2.0;
        unsigned int top = lo, bot;
        for (int i = (int)(KEY_PRESS_DROP / KEY_FIT_STEP); i >= 1; i--) {
            unsigned int t2 = shift(lo, -KEY_FIT_STEP * i);
            if (face_worst(label, t2, t2) >= ratio) { top = t2; break; }
        }
        bot = top;
        for (int pass = 0; pass < 2 && bot == top; pass++) {
            double need = pass == 0 ? KEY_PRESS_GAP : 0.0;
            for (int i = (int)(KEY_PRESS_FLIP / KEY_FIT_STEP); i >= 1; i--) {
                unsigned int b2 = shift(top, KEY_FIT_STEP * i);
                if (face_worst(label, top, b2) >= ratio &&
                    theme_lstar(b2) > theme_lstar(top) &&
                    rest_mean - (theme_lstar(top) + theme_lstar(b2)) / 2.0 >= need) {
                    bot = b2; break;
                }
            }
        }
        out->face_top = top;
        out->face_bottom = bot;
        out->highlight = top;            /* a pressed key has no highlight, */
        out->lip = bot;                  /* lip or shadow: the painter skips */
        out->shadow = on_colour;         /* them; these are inert fillers   */
        return;
    }

    if (s == NS_KEY_HOVER) {
        /* The rest face moved by the surface's own hover step; refitted only
         * when that breaks the floor (a channel clamp, or a neutral surface
         * whose hover moves toward its label). */
        double dl = theme_lstar(surf->hover) - theme_lstar(surf->base);
        unsigned int hh = shift(hi, dl), hl = shift(lo, dl);
        if (face_worst(label, hh, hl) >= ratio) { hi = hh; lo = hl; }
        else fit_face(label, ratio, surf->hover, &hi, &lo);
    }

    out->face_top = hi;
    out->face_bottom = lo;
    out->highlight = theme_blend(hi, 0xFFFFFFu, is_dark ? KEY_GLINT_DARK : KEY_GLINT_LIGHT);
    out->lip = theme_shift_lightness(lo, -(is_dark ? KEY_LIP_DARK : KEY_LIP_LIGHT));
    out->shadow = theme_blend(on_colour, 0x000000u,
                              is_dark ? KEY_SHADOW_DARK : KEY_SHADOW_LIGHT);
}

void ns_key_colours(const ThemeSurface *surf, unsigned int on_colour,
                    int is_dark, NsKeyState s, NsKeyColours *out)
{
    key_colours(surf, surf->label, KEY_TEXT_RATIO, on_colour, is_dark, s, out);
}

void ns_key_dim_colours(const ThemeSurface *surf, unsigned int on_colour,
                        int is_dark, NsKeyState s, NsKeyColours *out)
{
    key_colours(surf, surf->label, KEY_DIM_RATIO, on_colour, is_dark, s, out);
}

void ns_key_icon_colours(const ThemeSurface *surf, unsigned int on_colour,
                         int is_dark, NsKeyState s, NsKeyColours *out)
{
    ThemeSurface w = *surf;
    if (theme_contrast(0xFFFFFFu, surf->base) >= KEY_ICON_RATIO) {
        /* Keep the white glyph: hover and pressed step away from it, always
         * (also when surf->label is already white), so they never depend on
         * how the caller built hover and pressed. */
        w.label = 0xFFFFFFu;
        w.hover = theme_shift_lightness(surf->base, -UI_THEME_STEP);
        w.pressed = theme_shift_lightness(surf->base, -2.0 * UI_THEME_STEP);
    }
    key_colours(&w, w.label, KEY_ICON_RATIO, on_colour, is_dark, s, out);
}

void ns_key_disabled_colours(const ThemeTokens *tok, NsKeyColours *out)
{
    unsigned int face = tok->bg_secondary.base;
    out->face_top = out->face_bottom = face;
    out->highlight = out->lip = out->shadow = face;
    out->has_border = 1;
    out->border = tok->border;
    out->label = tok->text_disabled;
}

unsigned int ns_key_quiet_label(const ThemeTokens *tok)
{
    unsigned int face = tok->bg_secondary.base, best = tok->text_disabled;
    for (int i = 1; i <= 20; i++) {
        unsigned int c = theme_blend(tok->text_disabled, face, 0.05 * i);
        if (theme_contrast(c, face) < KEY_DIM_RATIO) break;
        best = c;
    }
    return best;
}

void ns_key_surface_with_label(unsigned int base, unsigned int label,
                               const ThemeTokens *tok, ThemeSurface *out)
{
    int dir = theme_lstar(label) < theme_lstar(base) ? 1 : -1;
    out->label = label;
    out->base = base;
    out->hover = theme_shift_lightness(base, dir * UI_THEME_STEP);
    out->pressed = theme_shift_lightness(base, dir * 2.0 * UI_THEME_STEP);
    out->disabled = theme_blend(base, tok->bg_primary.base, 0.5);
}

void ns_key_surface_from(unsigned int base, const ThemeTokens *tok,
                         ThemeSurface *out)
{
    unsigned int best = 0xFFFFFFu, cand[2];
    double best_c = theme_contrast(best, base);
    cand[0] = tok->bg_primary.base;
    cand[1] = tok->text_main;
    for (int i = 0; i < 2; i++) {
        double c = theme_contrast(cand[i], base);
        if (c > best_c) { best_c = c; best = cand[i]; }
    }
    ns_key_surface_with_label(base, best, tok, out);
}

unsigned int ns_key_latched_cell_face(const ThemeTokens *tok, unsigned int intent)
{
    return theme_blend(tok->raised.base, intent, 0.30);
}

/* The hot look of a latched cell: the plain latched face moved a fixed
 * UI_THEME_STEP (mean L*) away from the label.  The face a latched key shows
 * is fitted to the label floor, and a surface already at the floor barely
 * moves when its own base is stepped, so the base is walked away from the
 * label in half-L* steps until the fitted latched face has moved a full
 * step.  Away from the label only ever adds contrast, so the 4.5:1 floor
 * holds; a channel clamp that stops short keeps the best face found. */
static double face_mean(const ThemeTokens *tok, const ThemeSurface *s, NsKeyState st)
{
    NsKeyColours c;
    ns_key_colours(s, tok->bg_primary.base, tok->is_dark, st, &c);
    return (theme_lstar(c.face_top) + theme_lstar(c.face_bottom)) / 2.0;
}

static double latched_mean(const ThemeTokens *tok, const ThemeSurface *s)
{
    return face_mean(tok, s, NS_KEY_LATCHED);
}

static void hot_surface(const ThemeTokens *tok, ThemeSurface *s)
{
    double m0 = latched_mean(tok, s), best_sep = 0.0;
    int dir = theme_lstar(s->label) < theme_lstar(s->base) ? 1 : -1;
    ThemeSurface best = *s, cand;

    for (int i = 1; i <= 24 && best_sep < UI_THEME_STEP; i++) {
        double sep;
        ns_key_surface_with_label(theme_shift_lightness(s->base, dir * 0.5 * i),
                                  s->label, tok, &cand);
        sep = latched_mean(tok, &cand) - m0;
        if (sep < 0.0) sep = -sep;
        if (sep > best_sep) { best_sep = sep; best = cand; }
    }
    *s = best;
}

void ns_key_level_cell(const ThemeTokens *tok, const ThemeSurface *intent,
                       int allowed, int auto_on, int hot, NsKeyCell *out)
{
    memset(out, 0, sizeof(*out));
    if (allowed) {
        out->latched = 1;
        if (auto_on)
            out->surface = *intent;
        else
            ns_key_surface_with_label(ns_key_latched_cell_face(tok, intent->base),
                                      tok->text_main, tok, &out->surface);
        if (hot) hot_surface(tok, &out->surface);
    } else {
        out->surface = tok->raised;
        out->surface.label = tok->text_disabled;
        out->dim = 1;
    }
}

void ns_key_auto_cell(const ThemeTokens *tok, const ThemeSurface *intent,
                      int on, int hot, NsKeyCell *out)
{
    memset(out, 0, sizeof(*out));
    if (on) {
        out->latched = 1;
        out->surface = *intent;
        if (hot) hot_surface(tok, &out->surface);
    } else {
        /* Hover steps away from the label, as the tab bar's L key does; where
         * that runs into a channel clamp (a light theme's raised face is
         * near white) it steps toward the label instead, which the face fit
         * holds at 4.5:1. */
        ThemeSurface *s = &out->surface;
        ns_key_surface_with_label(tok->raised.base, tok->text_dim, tok, s);
        double away = face_mean(tok, s, NS_KEY_HOVER) - face_mean(tok, s, NS_KEY_REST);
        if ((away < 0 ? -away : away) < UI_THEME_STEP) {
            ThemeSurface flip = *s;
            int dir = theme_lstar(s->label) < theme_lstar(s->base) ? 1 : -1;
            double back;
            flip.hover = theme_shift_lightness(s->base, -dir * UI_THEME_STEP);
            back = face_mean(tok, &flip, NS_KEY_HOVER) - face_mean(tok, &flip, NS_KEY_REST);
            if ((back < 0 ? -back : back) > (away < 0 ? -away : away)) *s = flip;
        }
    }
}

unsigned int ns_key_led_colour(const ThemeTokens *tok, const ThemeSurface *intent,
                               int on)
{
    return on ? intent->label
              : theme_blend(tok->bg_secondary.base, tok->text_dim, 0.4);
}

unsigned int ns_key_focus_colour(const ThemeTokens *tok, const NsKeyColours *c)
{
    if (theme_contrast(tok->focus, c->face_top) >= 3.0 &&
        theme_contrast(tok->focus, c->face_bottom) >= 3.0)
        return tok->focus;
    return c->label;
}
