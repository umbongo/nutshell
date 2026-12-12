/* tests/test_glyph_lack.c -- the renderer's per-font "primary font lacks this
 * glyph" memory, src/core/glyph_lack.c. */

#include "test_framework.h"
#include "glyph_lack.h"

int test_glyph_lack_unknown_until_set(void) {
    TEST_BEGIN();
    GlyphLack g = { NULL };
    ASSERT_EQ((int)glyph_lack_get(&g, 0x26A0u), (int)GLYPH_UNKNOWN);
    ASSERT_EQ((int)glyph_lack_get(NULL, 0x26A0u), (int)GLYPH_UNKNOWN);
    ASSERT_TRUE(glyph_lack_set(&g, 0x26A0u, true));
    ASSERT_EQ((int)glyph_lack_get(&g, 0x26A0u), (int)GLYPH_LACKS);
    ASSERT_EQ((int)glyph_lack_get(&g, 0x26A1u), (int)GLYPH_UNKNOWN);
    ASSERT_EQ((int)glyph_lack_get(&g, 0x269Fu), (int)GLYPH_UNKNOWN);
    glyph_lack_reset(&g);
    TEST_END();
}

int test_glyph_lack_has_lacks_and_neighbours(void) {
    TEST_BEGIN();
    GlyphLack g = { NULL };
    /* four code points share a byte: setting one leaves the others alone */
    ASSERT_TRUE(glyph_lack_set(&g, 0x2500u, false));
    ASSERT_TRUE(glyph_lack_set(&g, 0x2501u, true));
    ASSERT_TRUE(glyph_lack_set(&g, 0x2503u, false));
    ASSERT_EQ((int)glyph_lack_get(&g, 0x2500u), (int)GLYPH_HAS);
    ASSERT_EQ((int)glyph_lack_get(&g, 0x2501u), (int)GLYPH_LACKS);
    ASSERT_EQ((int)glyph_lack_get(&g, 0x2502u), (int)GLYPH_UNKNOWN);
    ASSERT_EQ((int)glyph_lack_get(&g, 0x2503u), (int)GLYPH_HAS);
    ASSERT_TRUE(glyph_lack_set(&g, 0x2501u, false));   /* an answer can change */
    ASSERT_EQ((int)glyph_lack_get(&g, 0x2501u), (int)GLYPH_HAS);
    ASSERT_TRUE(glyph_lack_set(&g, 0xFFFFu, true));    /* the last BMP code point */
    ASSERT_EQ((int)glyph_lack_get(&g, 0xFFFFu), (int)GLYPH_LACKS);
    ASSERT_TRUE(glyph_lack_set(&g, 0u, true));
    ASSERT_EQ((int)glyph_lack_get(&g, 0u), (int)GLYPH_LACKS);
    glyph_lack_reset(&g);
    TEST_END();
}

int test_glyph_lack_reset_and_range(void) {
    TEST_BEGIN();
    GlyphLack g = { NULL };
    ASSERT_FALSE(glyph_lack_set(&g, 0x10000u, true));  /* above the BMP: not cached */
    ASSERT_NULL(g.bits);
    ASSERT_EQ((int)glyph_lack_get(&g, 0x1F600u), (int)GLYPH_UNKNOWN);
    ASSERT_TRUE(glyph_lack_set(&g, 0x26A0u, true));
    ASSERT_NOT_NULL(g.bits);
    glyph_lack_reset(&g);                              /* a font change forgets */
    ASSERT_NULL(g.bits);
    ASSERT_EQ((int)glyph_lack_get(&g, 0x26A0u), (int)GLYPH_UNKNOWN);
    glyph_lack_reset(&g);                              /* twice is harmless */
    glyph_lack_reset(NULL);
    TEST_END();
}
