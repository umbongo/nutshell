#ifndef NUTSHELL_NS_KEY_H
#define NUTSHELL_NS_KEY_H

/* ns_key -- the tactile key: geometry and colours as pure functions.
 *
 * A key is a face (vertical gradient), a 1 px highlight inside the top of
 * the face, a lip (a darker band showing below the face) and a soft shadow
 * under the lip.  See docs/superpowers/specs/2026-12-21-tactile-ui-design.md
 * section 1.  Drawing lives in src/ui/ns_draw.c; everything here is
 * Win32-free so it is unit-tested natively. */

#include "ns_layout.h"   /* NsRect */
#include "ui_theme.h"    /* ThemeSurface, ThemeTokens */

typedef enum {
    NS_KEY_REST = 0,
    NS_KEY_HOVER,
    NS_KEY_PRESSED,
    NS_KEY_LATCHED,      /* the pressed face, but it does not sink */
    NS_KEY_DISABLED
} NsKeyState;

/* Lip + shadow height in px at `dpi` (SZ_KEY_LIP + SZ_KEY_SHADOW, each
 * through ns_scale).  A key's rect includes this depth. */
int ns_key_depth(int dpi);

typedef struct {
    NsRect face;     /* the gradient face */
    NsRect lip;      /* the band below the face (w/h 0 when pressed/disabled) */
    NsRect shadow;   /* the drop shadow below the lip (0 when pressed/disabled) */
} NsKeyGeom;

/* Face = r minus the depth.  Pressed moves the face down by the lip's height
 * and drops the lip and shadow.  Latched and disabled drop them too, but the
 * face stays at the top of r, so a latched key lines up with the standing
 * keys beside it.  When r.h is smaller than the depth the
 * face is zero-height and the lip, then the shadow, are clamped to what is
 * left of r: no rect is ever outside r. */
void ns_key_geom(NsRect r, int dpi, NsKeyState s, NsKeyGeom *out);

typedef struct {
    unsigned int face_top, face_bottom;
    unsigned int highlight, lip, shadow;
    int has_border;        /* 1 only for the disabled key (0 is black, so a value alone cannot mean "none") */
    unsigned int border;   /* the disabled key's hairline; meaningful only when has_border */
    unsigned int label;
} NsKeyColours;

/* The key colours for a text key: `surf` sitting on `on_colour`, in state
 * `s` (REST, HOVER, PRESSED or LATCHED).  NS_KEY_DISABLED passed here is
 * only a safe fallback: a flat face of surf->disabled (highlight, lip and
 * shadow equal to it, no border) with the label blended halfway toward the
 * face, so a live-looking key can never be produced.  Callers that have
 * ThemeTokens should use ns_key_disabled_colours(), the real disabled look.
 * The label is always surf->label and never changes.  It must reach 4.5:1 on both ends
 * of the face, in every state, and the face is fitted to make that so:
 *   1. Rest starts as the full gradient around surf->base (top +1.7 L*,
 *      bottom -1.4 L*; KEY_SHADE in ns_key.c).  If the label fails on an end, the end nearer the
 *      label is pulled back toward the base in 0.5 L* steps until it
 *      stops at the base itself; the far end keeps its full span.
 *   2. Only when the flat base itself fails does the whole face slide, away
 *      from the label, to the nearest centre where that narrowing succeeds.
 *   3. If nothing reaches the floor (a contrived surface), the attempt with
 *      the best worst-end contrast is used (defensive: the search only
 *      moves away from the label, so that is normally the last attempt).
 * Hover is the fitted rest face moved by the surface's own hover step,
 * L*(surf->hover) - L*(surf->base); it is refitted around surf->hover only
 * when that move breaks the floor: a channel clamp, or a neutral surface
 * whose hover moves toward its label.  Pressed and latched are the flipped
 * rest face (darker at the top) dropped further.  Pressed is at least 2 L*
 * darker than rest on every shipped surface a standing key uses (tested); on an arbitrary
 * surface the label's floor can leave less room, so the gap is relaxed
 * before the face is flattened, and a very narrow span may still flatten. */
void ns_key_colours(const ThemeSurface *surf, unsigned int on_colour,
                    int is_dark, NsKeyState s, NsKeyColours *out);

/* The same for a label that is dimmed on purpose (text_disabled on a key that
 * stands above the level ceiling): the label needs 3:1, not 4.5:1 (the floor
 * FLOOR_DIM of tests/test_theme_contrast.c).  Fitting is as ns_key_colours();
 * the label is surf->label.  NS_KEY_DISABLED is the same safe fallback. */
void ns_key_dim_colours(const ThemeSurface *surf, unsigned int on_colour,
                        int is_dark, NsKeyState s, NsKeyColours *out);

/* The same for an icon-only key (Send, Stop, the microphone): the glyph needs
 * 3:1 (WCAG 1.4.11), not 4.5:1, and is white (0xFFFFFF) wherever white reaches 3:1
 * against surf->base, so the chat colours and today's white glyph stay.
 * Where white cannot, the glyph is surf->label.  Hover and pressed step away
 * from the glyph whenever it is white, whatever surf->label is.  Fitting is
 * as ns_key_colours(); NS_KEY_DISABLED is the same safe fallback. */
void ns_key_icon_colours(const ThemeSurface *surf, unsigned int on_colour,
                         int is_dark, NsKeyState s, NsKeyColours *out);

/* The disabled key, the same on every surface: a flat tok->bg_secondary.base
 * face, a hairline tok->border, the label tok->text_disabled, and no lip or
 * shadow (highlight, lip and shadow are the face colour). */
void ns_key_disabled_colours(const ThemeTokens *tok, NsKeyColours *out);

/* The label of a dialog's disabled primary button, which is off until there is
 * something to do (Settings' Save): quieter than text_disabled, down to the
 * 3:1 a label dimmed on purpose needs on the disabled face. */
unsigned int ns_key_quiet_label(const ThemeTokens *tok);

/* A ThemeSurface for an arbitrary fill (the chat Send / Stop colours): the
 * same recipe ui_theme_resolve() uses for the filled surfaces -- label is
 * the best of white / bg_primary / text_main, hover and pressed step away
 * from it. */
void ns_key_surface_from(unsigned int base, const ThemeTokens *tok,
                         ThemeSurface *out);

/* The same with an explicit label (a key whose text colour is fixed, such as
 * the latched level cell, which keeps text_main).  hover and pressed step
 * away from `label`. */
void ns_key_surface_with_label(unsigned int base, unsigned int label,
                               const ThemeTokens *tok, ThemeSurface *out);

/* The face of a latched level cell on the AI panel's strip: tok->raised.base
 * blended 30% of the way to the intent colour (theme_blend), packed
 * 0x00RRGGBB, not a COLORREF.  text_main reads at 4.5:1 or better on it on
 * every theme (test_ns_key_latched_cell_label_contrast). */
unsigned int ns_key_latched_cell_face(const ThemeTokens *tok, unsigned int intent);

/* One key of the AI panel's level strip or its Auto-approve key
 * (docs/superpowers/specs/2026-12-21-tactile-ui-design.md section 2): the
 * surface to pass to ns_draw_key and how.  `latched` keys are drawn
 * NS_KEY_LATCHED whatever the pointer does; the others stand and take
 * REST / HOVER / PRESSED.  `dim` marks a label held to 3:1 instead of 4.5:1:
 * draw it with ns_key_dim_colours (NS_KEY_KIND_DIM in ns_draw.h). */
typedef struct {
    ThemeSurface surface;
    int latched;
    int dim;
} NsKeyCell;

/* A level cell.  `intent` is the cell's intent surface (success for Read,
 * info for Sensitive, warning for Write, danger for Critical).  `allowed` is
 * "this cell's level is at or below the ceiling".
 *   allowed, !auto_on: latched, the 0.30 tint face (ns_key_latched_cell_face)
 *                      with the label text_main;
 *   allowed,  auto_on: latched, the intent's own face and label;
 *   above the ceiling: standing, a `raised` key with the label text_disabled
 *                      (dim: 3:1).
 * `hot` moves a latched cell's face a full UI_THEME_STEP (mean L*) away from
 * its label, label floor intact (a standing key moves through NS_KEY_HOVER). */
void ns_key_level_cell(const ThemeTokens *tok, const ThemeSurface *intent,
                       int allowed, int auto_on, int hot, NsKeyCell *out);

/* The Auto-approve key.  On: latched, the ceiling's intent face and label.
 * Off: standing, a `raised` key with the label text_dim (4.5:1). */
void ns_key_auto_cell(const ThemeTokens *tok, const ThemeSurface *intent,
                      int on, int hot, NsKeyCell *out);

/* The Auto-approve key's LED dot (SZ_LED): lit (on), the intent's label
 * colour, which reads at 3:1 or better on the latched face; unlit (off),
 * text_dim blended 40% over tok->bg_secondary.base. */
unsigned int ns_key_led_colour(const ThemeTokens *tok, const ThemeSurface *intent,
                               int on);

/* The keyboard-focus ring colour on a key drawn with `c`: tok->focus when it
 * reaches 3:1 (WCAG 1.4.11) against both ends of the face, else c->label,
 * which reaches 4.5:1 on both ends.  tok->focus is the accent on every
 * theme, so it would vanish on an accent key. */
unsigned int ns_key_focus_colour(const ThemeTokens *tok, const NsKeyColours *c);

#endif
