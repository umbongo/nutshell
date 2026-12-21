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
    NS_KEY_LATCHED,      /* drawn like pressed */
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

/* Face = r minus the depth.  Pressed and latched move the face down by the
 * lip's height and drop the lip and shadow; disabled is a flat face of
 * r.h - depth with no lip or shadow.  r.h smaller than the depth gives a
 * zero-height face. */
void ns_key_geom(NsRect r, int dpi, NsKeyState s, NsKeyGeom *out);

typedef struct {
    unsigned int face_top, face_bottom;
    unsigned int highlight, lip, shadow;
    unsigned int label;
} NsKeyColours;

/* The key colours for `surf` sitting on `on_colour`.  The label is always
 * surf->label (disabled: that label blended halfway into the face).
 * The gradient is narrowed per surface/state whenever the full one would
 * take the label below 4.5:1 on either end of the face -- the label never
 * changes.  Pressed and latched are darker than rest on every theme. */
void ns_key_colours(const ThemeSurface *surf, unsigned int on_colour,
                    int is_dark, NsKeyState s, NsKeyColours *out);

/* A ThemeSurface for an arbitrary fill (the chat Send / Stop colours): the
 * same recipe ui_theme_resolve() uses for the filled surfaces -- label is
 * the best of white / bg_primary / text_main, hover and pressed step away
 * from it. */
void ns_key_surface_from(unsigned int base, const ThemeTokens *tok,
                         ThemeSurface *out);

#endif
