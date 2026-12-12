/* tests/test_siphash.c -- SipHash-2-4 against the reference vectors (key
 * 00 01 .. 0f, input 00 01 .. len-1) and ns_random_bytes. Native, `make test`. */

#include "test_framework.h"
#include "siphash.h"
#include "ns_random.h"
#include <string.h>

static void ref_key(uint8_t key[16])
{
    for (int i = 0; i < 16; i++) key[i] = (uint8_t)i;
}

int test_siphash_reference_vectors(void)
{
    TEST_BEGIN();
    uint8_t key[16], in[64];
    ref_key(key);
    for (int i = 0; i < 64; i++) in[i] = (uint8_t)i;
    /* From the reference implementation's vectors.h (little-endian bytes). */
    ASSERT_TRUE(siphash24(key, in, 0) == 0x726fdb47dd0e0e31ull);
    ASSERT_TRUE(siphash24(key, in, 1) == 0x74f839c593dc67fdull);
    ASSERT_TRUE(siphash24(key, in, 2) == 0x0d6c8009d9a94f5aull);
    ASSERT_TRUE(siphash24(key, in, 3) == 0x85676696d7fb7e2dull);
    ASSERT_TRUE(siphash24(key, in, 7) == 0xab0200f58b01d137ull);
    ASSERT_TRUE(siphash24(key, in, 8) == 0x93f5f5799a932462ull);
    /* The paper's appendix: 15 bytes. */
    ASSERT_TRUE(siphash24(key, in, 15) == 0xa129ca6149be45e5ull);
    TEST_END();
}

int test_siphash_streaming_matches_one_call(void)
{
    TEST_BEGIN();
    uint8_t key[16], in[64];
    ref_key(key);
    for (int i = 0; i < 64; i++) in[i] = (uint8_t)(i * 7 + 3);
    for (size_t n = 0; n <= 64; n++) {
        SipHash s;
        siphash_init(&s, key);
        for (size_t i = 0; i < n; i += 3)               /* uneven pieces */
            siphash_update(&s, in + i, (n - i) < 3 ? (n - i) : 3);
        ASSERT_TRUE(siphash_final(&s) == siphash24(key, in, n));
    }
    TEST_END();
}

int test_siphash_key_matters(void)
{
    TEST_BEGIN();
    uint8_t k1[16], k2[16];
    ref_key(k1);
    ref_key(k2);
    k2[15] ^= 1;
    ASSERT_TRUE(siphash24(k1, "abc", 3) != siphash24(k2, "abc", 3));
    TEST_END();
}

int test_ns_random_bytes_fills_and_varies(void)
{
    TEST_BEGIN();
    uint8_t a[16] = {0}, b[16] = {0};
    ASSERT_EQ(ns_random_bytes(a, sizeof a), 1);
    ASSERT_EQ(ns_random_bytes(b, sizeof b), 1);
    ASSERT_TRUE(memcmp(a, b, sizeof a) != 0);
    ASSERT_EQ(ns_random_bytes(a, 0), 1);
    TEST_END();
}
