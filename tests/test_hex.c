#include "test_framework.h"
#include "hex.h"
#include <string.h>

int test_hex_decode(void)
{
    TEST_BEGIN();
    unsigned char out[8];
    ASSERT_EQ((long)hex_decode("00ff7F", 6, out, sizeof out), 3L);
    ASSERT_EQ(out[0], 0x00);
    ASSERT_EQ(out[1], 0xFF);
    ASSERT_EQ(out[2], 0x7F);
    ASSERT_EQ((long)hex_decode("aBcD", 4, out, sizeof out), 2L);
    ASSERT_EQ(out[0], 0xAB);
    ASSERT_EQ(out[1], 0xCD);
    TEST_END();
}

int test_hex_decode_bad(void)
{
    TEST_BEGIN();
    unsigned char out[8];
    ASSERT_TRUE(hex_decode("abc", 3, out, sizeof out) == (size_t)-1);
    ASSERT_TRUE(hex_decode("0g", 2, out, sizeof out) == (size_t)-1);
    ASSERT_TRUE(hex_decode("0000", 4, out, 1) == (size_t)-1);
    ASSERT_EQ((long)hex_decode("", 0, out, sizeof out), 0L);
    /* a failure wipes what was written */
    memset(out, 0x55, sizeof out);
    ASSERT_TRUE(hex_decode("11zz", 4, out, sizeof out) == (size_t)-1);
    for (size_t i = 0; i < sizeof out; i++) ASSERT_EQ(out[i], 0);
    TEST_END();
}
