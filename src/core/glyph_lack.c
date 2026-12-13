#include "glyph_lack.h"
#include <stdlib.h>

#define GLYPH_LACK_BYTES 16384u   /* 65536 code points x 2 bits */

GlyphState glyph_lack_get(const GlyphLack *g, uint32_t cp)
{
    if (!g || !g->bits || cp > 0xFFFFu) return GLYPH_UNKNOWN;
    unsigned shift = (unsigned)(cp & 3u) * 2u;
    return (GlyphState)((g->bits[cp >> 2] >> shift) & 3u);
}

bool glyph_lack_set(GlyphLack *g, uint32_t cp, bool lacks)
{
    if (!g || cp > 0xFFFFu) return false;
    if (!g->bits) {
        g->bits = (uint8_t *)calloc(GLYPH_LACK_BYTES, 1);
        if (!g->bits) return false;
    }
    unsigned shift = (unsigned)(cp & 3u) * 2u;
    unsigned v = lacks ? (unsigned)GLYPH_LACKS : (unsigned)GLYPH_HAS;
    g->bits[cp >> 2] = (uint8_t)((g->bits[cp >> 2] & ~(3u << shift)) | (v << shift));
    return true;
}

void glyph_lack_reset(GlyphLack *g)
{
    if (!g) return;
    free(g->bits);
    g->bits = NULL;
}
