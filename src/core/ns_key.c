#include "ns_key.h"
#include "ns_scale.h"
#include "ns_type.h"
#include "theme.h"

/* Gradient and lip amounts, in CIE L* units (UI_THEME_STEP = 6).  The
 * mockup's recipe (face = base 78% white -> 90% black, lip = base 55% black)
 * is about +0.8 step on top, -0.7 step on the bottom, lip 3-4 steps down. */
#define KEY_TOP_UP     5.0   /* rest: top of the face lighter than base  */
#define KEY_BOT_DOWN   4.0   /* rest: bottom darker than base            */
#define KEY_PRESS_DROP 4.0   /* pressed: the whole face this much darker */
#define KEY_LIP_DARK   (3.5 * UI_THEME_STEP)  /* dark themes  */
#define KEY_LIP_LIGHT  (2.0 * UI_THEME_STEP)  /* light themes: softer */
#define KEY_MIN_RATIO  4.5

int ns_key_depth(int dpi)
{
    return ns_scale(SZ_KEY_LIP, dpi) + ns_scale(SZ_KEY_SHADOW, dpi);
}

void ns_key_geom(NsRect r, int dpi, NsKeyState s, NsKeyGeom *out)
{
    int lip = ns_scale(SZ_KEY_LIP, dpi);
    int shd = ns_scale(SZ_KEY_SHADOW, dpi);
    int fh = r.h - lip - shd;
    NsRect none = { r.x, r.y, 0, 0 };
    if (fh < 0) fh = 0;

    out->face = (NsRect){ r.x, r.y, r.w, fh };
    out->lip = out->shadow = none;
    if (s == NS_KEY_PRESSED || s == NS_KEY_LATCHED) {
        out->face.y += lip;       /* sinks onto where the lip was */
    } else if (s != NS_KEY_DISABLED) {
        out->lip    = (NsRect){ r.x, r.y + fh, r.w, lip };
        out->shadow = (NsRect){ r.x, r.y + fh + lip, r.w, shd };
    }
}

static unsigned int shift(unsigned int c, double dl)
{
    return dl == 0.0 ? c : theme_shift_lightness(c, dl);
}

static int label_ok(unsigned int label, unsigned int top, unsigned int bot)
{
    return theme_contrast(label, top) >= KEY_MIN_RATIO &&
           theme_contrast(label, bot) >= KEY_MIN_RATIO;
}

/* Fit a two-ended face around `base`: hi = base + up, lo = base - down, both
 * in L*.  If the label holds on both ends, that is the face.  Otherwise the
 * end on the label's side (the "unsafe" end: lighter for a light label on a
 * dark fill, darker for a dark label on a light fill) is pulled back to base
 * and then past it, in 0.5 L* steps, while the other end keeps the full
 * span -- so the gradient stays visible and the whole face moves away from
 * the label, never the label itself.  A face moved that way is darker (or
 * lighter) than `base` by the amount in ns_key.h's report; the contrast test
 * pins it. */
static void fit_face(unsigned int label, unsigned int base, double up,
                     double down, unsigned int *hi, unsigned int *lo)
{
    double span = up + down;
    int d = theme_lstar(label) < theme_lstar(base) ? 1 : -1;
    *hi = shift(base, up);
    *lo = shift(base, -down);
    if (label_ok(label, *hi, *lo)) return;
    for (int i = 0; i <= 120; i++) {
        double o = d * 0.5 * i;
        if (d < 0) { *hi = shift(base, o);        *lo = shift(base, o - span); }
        else       { *lo = shift(base, o);        *hi = shift(base, o + span); }
        if (label_ok(label, *hi, *lo)) return;
    }
}

void ns_key_colours(const ThemeSurface *surf, unsigned int on_colour,
                    int is_dark, NsKeyState s, NsKeyColours *out)
{
    unsigned int label = surf->label;
    unsigned int hi, lo, mid;

    out->label = label;
    if (s == NS_KEY_DISABLED) {
        out->face_top = out->face_bottom = surf->disabled;
        out->highlight = out->lip = out->shadow = surf->disabled;
        out->label = theme_blend(label, surf->disabled, 0.5);
        return;
    }

    if (s == NS_KEY_PRESSED || s == NS_KEY_LATCHED) {
        /* Flipped (darker at the top) and sunk.  Built from the rest face so
         * that pressed is darker than rest on every theme, even where the
         * label's contrast already pins rest's light end: the pressed face
         * spans rest's dark end up to rest's midpoint (both ends are inside
         * rest's passing range, so the label holds), then drops further by
         * up to KEY_PRESS_DROP L* while the label still holds. */
        unsigned int top, bot;
        fit_face(label, surf->base, KEY_TOP_UP, KEY_BOT_DOWN, &hi, &lo);
        mid = theme_blend(hi, lo, 0.5);
        top = lo; bot = mid;
        for (int dr = (int)KEY_PRESS_DROP; dr >= 1; dr--) {
            unsigned int t2 = shift(lo, -(double)dr), b2 = shift(mid, -(double)dr);
            if (label_ok(label, t2, b2)) { top = t2; bot = b2; break; }
        }
        out->face_top = top;
        out->face_bottom = bot;
        out->highlight = top;            /* a pressed key has no highlight, */
        out->lip = bot;                  /* lip or shadow: the painter skips */
        out->shadow = on_colour;         /* them; these are inert fillers   */
        return;
    }

    mid = (s == NS_KEY_HOVER) ? surf->hover : surf->base;
    fit_face(label, mid, KEY_TOP_UP, KEY_BOT_DOWN, &hi, &lo);
    out->face_top = hi;
    out->face_bottom = lo;
    out->highlight = theme_blend(hi, 0xFFFFFFu, is_dark ? 0.22 : 0.40);
    out->lip = theme_shift_lightness(lo, -(is_dark ? KEY_LIP_DARK : KEY_LIP_LIGHT));
    out->shadow = theme_blend(on_colour, 0x000000u, is_dark ? 0.50 : 0.20);
}

void ns_key_surface_from(unsigned int base, const ThemeTokens *tok,
                         ThemeSurface *out)
{
    unsigned int best = 0xFFFFFFu, cand[2];
    double best_c = theme_contrast(best, base);
    int dir;
    cand[0] = tok->bg_primary.base;
    cand[1] = tok->text_main;
    for (int i = 0; i < 2; i++) {
        double c = theme_contrast(cand[i], base);
        if (c > best_c) { best_c = c; best = cand[i]; }
    }
    out->label = best;
    dir = theme_lstar(best) < theme_lstar(base) ? 1 : -1;
    out->base = base;
    out->hover = theme_shift_lightness(base, dir * UI_THEME_STEP);
    out->pressed = theme_shift_lightness(base, dir * 2.0 * UI_THEME_STEP);
    out->disabled = theme_blend(base, tok->bg_primary.base, 0.5);
}
