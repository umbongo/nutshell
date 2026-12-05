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

static int route_eq(const unsigned char *o, size_t n, const unsigned char *e, size_t en)
{
    return n == en && memcmp(o, e, en) == 0;
}

int test_utf16_route_alt_cyrillic(void)
{
    TEST_BEGIN();
    Utf16Input st; utf16_input_reset(&st);
    unsigned char o[10]; size_t n = 0;
    static const unsigned char e[] = { 0x1B, 0xD1, 0x84 };
    ASSERT_EQ((int)utf16_input_route(&st, 0x0444, true, o, &n), (int)UTF16_ROUTE_SEND);
    ASSERT_TRUE(route_eq(o, n, e, 3));
    TEST_END();
}

int test_utf16_route_alt_latin1(void)
{
    TEST_BEGIN();
    Utf16Input st; utf16_input_reset(&st);
    unsigned char o[10]; size_t n = 0;
    static const unsigned char e[] = { 0x1B, 0xC3, 0xB6 };
    ASSERT_EQ((int)utf16_input_route(&st, 0x00F6, true, o, &n), (int)UTF16_ROUTE_SEND);
    ASSERT_TRUE(route_eq(o, n, e, 3));
    TEST_END();
}

int test_utf16_route_alt_emoji_two_units(void)
{
    TEST_BEGIN();
    Utf16Input st; utf16_input_reset(&st);
    unsigned char o[10]; size_t n = 9;
    static const unsigned char e[] = { 0x1B, 0xF0, 0x9F, 0x98, 0x80 };
    ASSERT_EQ((int)utf16_input_route(&st, 0xD83D, true, o, &n), (int)UTF16_ROUTE_HELD);
    ASSERT_EQ((int)n, 0);
    ASSERT_EQ((int)utf16_input_route(&st, 0xDE00, true, o, &n), (int)UTF16_ROUTE_SEND);
    ASSERT_TRUE(route_eq(o, n, e, 5));
    TEST_END();
}

int test_utf16_route_ascii_uses_rules(void)
{
    TEST_BEGIN();
    Utf16Input st; utf16_input_reset(&st);
    unsigned char o[10]; size_t n = 0;
    ASSERT_EQ((int)utf16_input_route(&st, 'a', true, o, &n), (int)UTF16_ROUTE_RULES);
    ASSERT_EQ((int)n, 1); ASSERT_EQ(o[0], 'a');
    ASSERT_EQ((int)utf16_input_route(&st, 0x16, false, o, &n), (int)UTF16_ROUTE_RULES);
    ASSERT_EQ(o[0], 0x16);
    ASSERT_EQ((int)utf16_input_route(&st, 0x7F, false, o, &n), (int)UTF16_ROUTE_RULES);
    TEST_END();
}

int test_utf16_route_boundaries(void)
{
    TEST_BEGIN();
    Utf16Input st; utf16_input_reset(&st);
    unsigned char o[10]; size_t n = 0;
    static const unsigned char e80[]   = { 0xC2, 0x80 };
    static const unsigned char e7ff[]  = { 0xDF, 0xBF };
    static const unsigned char e800[]  = { 0xE0, 0xA0, 0x80 };
    static const unsigned char effff[] = { 0xEF, 0xBF, 0xBF };
    static const unsigned char emax[]  = { 0xF4, 0x8F, 0xBF, 0xBF };
    ASSERT_EQ((int)utf16_input_route(&st, 0x0080, false, o, &n), (int)UTF16_ROUTE_SEND);
    ASSERT_TRUE(route_eq(o, n, e80, 2));
    ASSERT_EQ((int)utf16_input_route(&st, 0x07FF, false, o, &n), (int)UTF16_ROUTE_SEND);
    ASSERT_TRUE(route_eq(o, n, e7ff, 2));
    ASSERT_EQ((int)utf16_input_route(&st, 0x0800, false, o, &n), (int)UTF16_ROUTE_SEND);
    ASSERT_TRUE(route_eq(o, n, e800, 3));
    ASSERT_EQ((int)utf16_input_route(&st, 0xFFFF, false, o, &n), (int)UTF16_ROUTE_SEND);
    ASSERT_TRUE(route_eq(o, n, effff, 3));
    ASSERT_EQ((int)utf16_input_route(&st, 0xDBFF, false, o, &n), (int)UTF16_ROUTE_HELD);
    ASSERT_EQ((int)utf16_input_route(&st, 0xDFFF, false, o, &n), (int)UTF16_ROUTE_SEND);
    ASSERT_TRUE(route_eq(o, n, emax, 4));
    TEST_END();
}

int test_utf16_route_reset_drops_held_high(void)
{
    TEST_BEGIN();
    Utf16Input st; utf16_input_reset(&st);
    unsigned char o[10]; size_t n = 0;
    ASSERT_EQ((int)utf16_input_route(&st, 0xD83D, false, o, &n), (int)UTF16_ROUTE_HELD);
    utf16_input_reset(&st);
    ASSERT_EQ((int)utf16_input_route(&st, 'x', false, o, &n), (int)UTF16_ROUTE_RULES);
    ASSERT_EQ((int)n, 1); ASSERT_EQ(o[0], 'x');
    TEST_END();
}
