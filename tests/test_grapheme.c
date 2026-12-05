/* tests/test_grapheme.c -- cluster boundaries in UTF-8 (src/core/grapheme.h). */
#include "test_framework.h"
#include "grapheme.h"
#include <string.h>

#define N(s) (sizeof(s) - 1)

int test_grapheme_ascii(void)
{
    TEST_BEGIN();
    const char *s = "abc";
    ASSERT_EQ((int)grapheme_next(s, 3, 0), 1);
    ASSERT_EQ((int)grapheme_prev(s, 3, 3), 2);
    ASSERT_EQ((int)grapheme_prev(s, 3, 0), 0);
    ASSERT_EQ((int)grapheme_next(s, 3, 3), 3);
    ASSERT_EQ((int)grapheme_floor(s, 3, 1), 1);
    ASSERT_EQ((int)grapheme_floor(s, 3, 3), 3);
    ASSERT_EQ((int)grapheme_next(s, 0, 0), 0);
    TEST_END();
}

int test_grapheme_combining(void)
{
    TEST_BEGIN();
    const char s[] = "e\xCC\x81x";
    ASSERT_EQ((int)grapheme_next(s, N(s), 0), 3);
    ASSERT_EQ((int)grapheme_floor(s, N(s), 1), 0);
    ASSERT_EQ((int)grapheme_floor(s, N(s), 2), 0);
    ASSERT_EQ((int)grapheme_floor(s, N(s), 3), 3);
    ASSERT_EQ((int)grapheme_prev(s, N(s), 3), 0);
    TEST_END();
}

int test_grapheme_zwj_family(void)
{
    TEST_BEGIN();
    const char s[] = "\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x91\xA7";
    ASSERT_EQ((int)N(s), 18);
    ASSERT_EQ((int)grapheme_next(s, N(s), 0), 18);
    ASSERT_EQ((int)grapheme_floor(s, N(s), 9), 0);
    ASSERT_EQ((int)grapheme_prev(s, N(s), 18), 0);
    TEST_END();
}

int test_grapheme_skin_tone(void)
{
    TEST_BEGIN();
    const char s[] = "\xF0\x9F\x91\x8B\xF0\x9F\x8F\xBD";
    ASSERT_EQ((int)N(s), 8);
    ASSERT_EQ((int)grapheme_next(s, N(s), 0), 8);
    ASSERT_EQ((int)grapheme_floor(s, N(s), 4), 0);
    {
        const char w[] = "a\xF0\x9F\x91\x8B\xF0\x9F\x8F\xBD" "b";
        ASSERT_EQ((int)grapheme_next(w, N(w), 2), 9);
        ASSERT_EQ((int)grapheme_next(w, N(w), 6), 9);
    }
    TEST_END();
}

int test_grapheme_flags(void)
{
    TEST_BEGIN();
    const char s[] = "\xF0\x9F\x87\xAC\xF0\x9F\x87\xA7\xF0\x9F\x87\xAB\xF0\x9F\x87\xB7";
    ASSERT_EQ((int)grapheme_next(s, N(s), 0), 8);
    ASSERT_EQ((int)grapheme_next(s, N(s), 8), 16);
    ASSERT_EQ((int)grapheme_floor(s, N(s), 4), 0);
    ASSERT_EQ((int)grapheme_floor(s, N(s), 12), 8);
    ASSERT_EQ((int)grapheme_next(s, N(s), 4), 8);   /* mid pair: its cluster's end */
    ASSERT_EQ((int)grapheme_prev(s, N(s), 16), 8);
    TEST_END();
}

int test_grapheme_vs16(void)
{
    TEST_BEGIN();
    const char s[] = "\xE2\x9D\xA4\xEF\xB8\x8F";
    ASSERT_EQ((int)N(s), 6);
    ASSERT_EQ((int)grapheme_next(s, N(s), 0), 6);
    ASSERT_EQ((int)grapheme_floor(s, N(s), 3), 0);
    TEST_END();
}

int test_grapheme_crlf(void)
{
    TEST_BEGIN();
    const char s[] = "a\r\nb";
    ASSERT_EQ((int)grapheme_next(s, N(s), 1), 3);
    ASSERT_EQ((int)grapheme_floor(s, N(s), 2), 1);
    ASSERT_EQ((int)grapheme_prev(s, N(s), 3), 1);
    TEST_END();
}

int test_grapheme_invalid_utf8(void)
{
    TEST_BEGIN();
    const char s[] = "a\x80z";
    ASSERT_EQ((int)grapheme_next(s, N(s), 1), 2);
    ASSERT_EQ((int)grapheme_prev(s, N(s), 2), 1);
    /* a sequence cut off by len is not read past it */
    const char t[] = "\xF0\x9F\x91\x8B";
    ASSERT_EQ((int)grapheme_next(t, 2, 0), 1);
    ASSERT_EQ((int)grapheme_next(t, 3, 0), 1);
    ASSERT_EQ((int)grapheme_next(t, 4, 0), 4);
    ASSERT_EQ((int)grapheme_floor(t, 2, 1), 1);
    /* a ZWJ at the very end takes nothing */
    const char z[] = "a\xE2\x80\x8D";
    ASSERT_EQ((int)grapheme_next(z, N(z), 0), 4);
    TEST_END();
}
