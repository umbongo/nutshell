#include "test_framework.h"
#include "unicode_width.h"

#include <stdint.h>
#include <stddef.h>

int test_uc_width_spec_values(void) {
    TEST_BEGIN();
    static const struct { uint32_t cp; int want; } t[] = {
        {0x41, 1}, {0xAD, 1}, {0x300, 0}, {0x600, 1}, {0x1100, 2},
        {0x1160, 0}, {0x200B, 0}, {0x200D, 0}, {0x2764, 1}, {0x3000, 2},
        {0x302A, 0}, {0x3099, 0}, {0x4E00, 2}, {0xAC00, 2}, {0xD7B0, 0},
        {0xE000, 1}, {0xFE0F, 0}, {0xFF01, 2}, {0xFF61, 1}, {0xFFFD, 1},
        {0x1F1E6, 1}, {0x1F600, 2}, {0x20000, 2}, {0x2FFFD, 2},
        {0x3FFFD, 2}, {0xE0100, 0}, {0x10FFFF, 1}, {0xA1, 1}
    };
    for (size_t i = 0; i < sizeof t / sizeof t[0]; i++) {
        if (uc_width(t[i].cp) != t[i].want)
            printf("  codepoint U+%04X\n", (unsigned)t[i].cp);
        ASSERT_EQ(uc_width(t[i].cp), t[i].want);
    }
    TEST_END();
}

int test_uc_width_fast_path_below_0x300(void) {
    TEST_BEGIN();
    for (uint32_t cp = 0; cp < 0x300; cp++) {
        ASSERT_EQ(uc_width(cp), 1);
    }
    TEST_END();
}

int test_uc_width_tables_sorted_disjoint(void) {
    TEST_BEGIN();
    const UcRange *z = NULL, *w = NULL;
    size_t nz = uc_width_ranges(0, &z);
    size_t nw = uc_width_ranges(2, &w);
    ASSERT_TRUE(nz > 0 && z != NULL);
    ASSERT_TRUE(nw > 0 && w != NULL);
    for (int k = 0; k < 2; k++) {
        const UcRange *r = k ? w : z;
        size_t n = k ? nw : nz;
        for (size_t i = 0; i < n; i++) {
            ASSERT_TRUE(r[i].lo <= r[i].hi);
            ASSERT_TRUE(r[i].lo >= 0x300);
            if (i + 1 < n) ASSERT_TRUE(r[i].hi < r[i + 1].lo);
        }
    }
    for (size_t i = 0; i < nz; i++) {
        for (size_t j = 0; j < nw; j++) {
            ASSERT_TRUE(z[i].hi < w[j].lo || w[j].hi < z[i].lo);
        }
    }
    static const UcRange sentinel_range = {0, 0};
    const UcRange *o = &sentinel_range;
    ASSERT_EQ(uc_width_ranges(1, &o), 0);
    ASSERT_NULL(o);
    TEST_END();
}

int test_uc_width_version(void) {
    TEST_BEGIN();
    ASSERT_STR_EQ(uc_width_unicode_version(), "16.0.0");
    TEST_END();
}

int test_uc_hangul_compose(void) {
    TEST_BEGIN();
    ASSERT_EQ(uc_hangul_compose(0x1100u, 0x1161u), 0xAC00u);   /* first syllable */
    ASSERT_EQ(uc_hangul_compose(0x1112u, 0x1161u), 0xD558u);
    ASSERT_EQ(uc_hangul_compose(0xD558u, 0x11ABu), 0xD55Cu);   /* L+V+T: han */
    ASSERT_EQ(uc_hangul_compose(0x1112u, 0x1175u), 0xD788u);
    ASSERT_EQ(uc_hangul_compose(0xD788u, 0x11C2u), 0xD7A3u);   /* last syllable */
    ASSERT_EQ(uc_hangul_compose(0xD55Cu, 0x11ABu), 0u);        /* has a final already */
    ASSERT_EQ(uc_hangul_compose(0xAC00u, 0x11A7u), 0u);        /* below the finals */
    ASSERT_EQ(uc_hangul_compose(0xAC00u, 0x11C3u), 0u);        /* an old final */
    ASSERT_EQ(uc_hangul_compose(0x1113u, 0x1161u), 0u);        /* an old consonant */
    ASSERT_EQ(uc_hangul_compose(0x1100u, 0x1176u), 0u);        /* an old vowel */
    ASSERT_EQ(uc_hangul_compose(0x1100u, 0x11A8u), 0u);        /* no vowel */
    ASSERT_EQ(uc_hangul_compose('a', 0x0301u), 0u);
    TEST_END();
}
