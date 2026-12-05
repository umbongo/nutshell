/* tests/test_utf16_input.c -- typed UTF-16 units to UTF-8 (src/core/utf16_input.h). */
#include "test_framework.h"
#include "utf16_input.h"
#include <string.h>

int test_utf16_input_ascii(void)
{
    TEST_BEGIN();
    Utf16Input st; utf16_input_reset(&st);
    unsigned char o[8];
    ASSERT_EQ((int)utf16_input_feed(&st, 'a', o), 1);
    ASSERT_EQ(o[0], 0x61);
    TEST_END();
}

int test_utf16_input_latin1(void)
{
    TEST_BEGIN();
    Utf16Input st; utf16_input_reset(&st);
    unsigned char o[8];
    ASSERT_EQ((int)utf16_input_feed(&st, 0x00E9, o), 2);
    ASSERT_EQ(o[0], 0xC3); ASSERT_EQ(o[1], 0xA9);
    TEST_END();
}

int test_utf16_input_cjk(void)
{
    TEST_BEGIN();
    Utf16Input st; utf16_input_reset(&st);
    unsigned char o[8];
    ASSERT_EQ((int)utf16_input_feed(&st, 0x4E2D, o), 3);
    ASSERT_EQ(o[0], 0xE4); ASSERT_EQ(o[1], 0xB8); ASSERT_EQ(o[2], 0xAD);
    TEST_END();
}

int test_utf16_input_surrogate_pair(void)
{
    TEST_BEGIN();
    Utf16Input st; utf16_input_reset(&st);
    unsigned char o[8];
    ASSERT_EQ((int)utf16_input_feed(&st, 0xD83D, o), 0);
    ASSERT_EQ((int)utf16_input_feed(&st, 0xDE00, o), 4);
    ASSERT_EQ(o[0], 0xF0); ASSERT_EQ(o[1], 0x9F); ASSERT_EQ(o[2], 0x98); ASSERT_EQ(o[3], 0x80);
    /* the state is clear again */
    ASSERT_EQ((int)utf16_input_feed(&st, 'b', o), 1);
    TEST_END();
}

int test_utf16_input_lone_low(void)
{
    TEST_BEGIN();
    Utf16Input st; utf16_input_reset(&st);
    unsigned char o[8];
    ASSERT_EQ((int)utf16_input_feed(&st, 0xDE00, o), 3);
    ASSERT_EQ(o[0], 0xEF); ASSERT_EQ(o[1], 0xBF); ASSERT_EQ(o[2], 0xBD);
    TEST_END();
}

int test_utf16_input_high_then_ascii(void)
{
    TEST_BEGIN();
    Utf16Input st; utf16_input_reset(&st);
    unsigned char o[8];
    ASSERT_EQ((int)utf16_input_feed(&st, 0xD83D, o), 0);
    ASSERT_EQ((int)utf16_input_feed(&st, 'a', o), 4);
    ASSERT_EQ(o[0], 0xEF); ASSERT_EQ(o[1], 0xBF); ASSERT_EQ(o[2], 0xBD); ASSERT_EQ(o[3], 0x61);
    TEST_END();
}

int test_utf16_input_high_then_high(void)
{
    TEST_BEGIN();
    Utf16Input st; utf16_input_reset(&st);
    unsigned char o[8];
    ASSERT_EQ((int)utf16_input_feed(&st, 0xD83D, o), 0);
    ASSERT_EQ((int)utf16_input_feed(&st, 0xD83D, o), 3);   /* the first is broken */
    ASSERT_EQ(o[0], 0xEF);
    ASSERT_EQ((int)utf16_input_feed(&st, 0xDE00, o), 4);   /* the second pairs */
    ASSERT_EQ(o[0], 0xF0);
    TEST_END();
}

int test_utf16_input_control_bytes_unchanged(void)
{
    TEST_BEGIN();
    Utf16Input st; utf16_input_reset(&st);
    unsigned char o[8];
    static const unsigned short u[3] = { 0x03, 0x0D, 0x1B };
    for (int i = 0; i < 3; i++) {
        ASSERT_EQ((int)utf16_input_feed(&st, u[i], o), 1);
        ASSERT_EQ(o[0], u[i]);
    }
    TEST_END();
}
