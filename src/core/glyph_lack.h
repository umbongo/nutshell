#ifndef GLYPH_LACK_H
#define GLYPH_LACK_H

/* Per-font memory of which BMP code points the primary font has or lacks, so
 * the renderer asks GDI once per code point and not once per cell per paint.
 * Two bits per code point (unknown, has, lacks), 16 KB, allocated on the
 * first answer. One cache belongs to one font: the renderer resets it
 * whenever the fonts are recreated (font change, zoom, DPI). */

#include <stdbool.h>
#include <stdint.h>

typedef enum { GLYPH_UNKNOWN = 0, GLYPH_HAS = 1, GLYPH_LACKS = 2 } GlyphState;

typedef struct { uint8_t *bits; } GlyphLack;

/* The remembered state; GLYPH_UNKNOWN for an empty cache or a code point
 * above U+FFFF (never cached). */
GlyphState glyph_lack_get(const GlyphLack *g, uint32_t cp);

/* Remember an answer. False when cp is above U+FFFF or memory is short, in
 * which case nothing is remembered. */
bool glyph_lack_set(GlyphLack *g, uint32_t cp, bool lacks);

/* Forget everything and free the table. */
void glyph_lack_reset(GlyphLack *g);

#endif
