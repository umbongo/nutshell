/* Blinking text: the phase and the per-cell rule (src/core/blink.h). */
#include "test_framework.h"
#include "blink.h"
#include "term.h"

int test_blink_phase(void)
{
    TEST_BEGIN();
    ASSERT_EQ(blink_text_visible(0, 0), 1);
    ASSERT_EQ(blink_text_visible(499, 0), 1);
    ASSERT_EQ(blink_text_visible(500, 0), 0);
    ASSERT_EQ(blink_text_visible(999, 0), 0);
    ASSERT_EQ(blink_text_visible(1000, 0), 1);
    ASSERT_EQ(blink_text_visible(4294967296ULL, 0), 1);
    ASSERT_EQ(blink_text_visible(4294967796ULL, 0), 0);
    TEST_END();
}

int test_blink_reduced_motion_steady(void)
{
    TEST_BEGIN();
    ASSERT_EQ(blink_text_visible(500, 1), 1);
    ASSERT_EQ(blink_text_visible(999, 1), 1);
    TEST_END();
}

int test_blink_cell_apply(void)
{
    TEST_BEGIN();
    uint32_t cp = 'A';
    uint8_t fl = TERM_ATTR_BLINK | TERM_ATTR_UNDERLINE;
    blink_cell_apply(1, &cp, &fl);
    ASSERT_EQ(cp, 0u);
    ASSERT_EQ(fl, (uint8_t)TERM_ATTR_BLINK);

    cp = 'A';
    fl = TERM_ATTR_BLINK | TERM_ATTR_UNDERLINE;
    blink_cell_apply(0, &cp, &fl);
    ASSERT_EQ(cp, (uint32_t)'A');
    ASSERT_EQ(fl, (uint8_t)(TERM_ATTR_BLINK | TERM_ATTR_UNDERLINE));

    cp = 'A';
    fl = TERM_ATTR_UNDERLINE;
    blink_cell_apply(1, &cp, &fl);
    ASSERT_EQ(cp, (uint32_t)'A');
    ASSERT_EQ(fl, (uint8_t)TERM_ATTR_UNDERLINE);
    TEST_END();
}
