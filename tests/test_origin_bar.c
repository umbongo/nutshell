/* test_origin_bar.c -- the AI command bar's pure geometry. */
#include "test_framework.h"
#include "origin_bar.h"

static TermOriginRun mkrun(int first, int last, bool starts, bool ends) {
    TermOriginRun r;
    r.id = 1;
    r.first_row = first;
    r.last_row = last;
    r.starts_here = starts;
    r.ends_here = ends;
    return r;
}

/* Every pixel of [y0, y0 + rows * ch) is in exactly one segment, in order. */
static int covers_exactly(const OriginBarSeg *s, int n, int y0, int end) {
    int y = y0;
    for (int i = 0; i < n; i++) {
        if (s[i].top != y) return 0;
        if (s[i].bottom <= s[i].top) return 0;
        y = s[i].bottom;
    }
    return y == end;
}

int test_origin_bar_no_runs(void) {
    TEST_BEGIN();
    OriginBarSeg s[4];
    int n = origin_bar_layout(NULL, 0, 24, 30, 16, 1, s, 4);
    ASSERT_EQ(n, 1);
    ASSERT_EQ(s[0].top, 30);
    ASSERT_EQ(s[0].bottom, 30 + 24 * 16);
    ASSERT_EQ(s[0].run, -1);
    TEST_END();
}

int test_origin_bar_one_run(void) {
    TEST_BEGIN();
    TermOriginRun r = mkrun(3, 4, true, true);
    OriginBarSeg s[8];
    int n = origin_bar_layout(&r, 1, 24, 30, 16, 1, s, 8);
    ASSERT_EQ(n, 3);
    ASSERT_EQ(s[0].top, 30);  ASSERT_EQ(s[0].bottom, 79);  ASSERT_EQ(s[0].run, -1);
    ASSERT_EQ(s[1].top, 79);  ASSERT_EQ(s[1].bottom, 110); ASSERT_EQ(s[1].run, 0);
    ASSERT_EQ(s[2].top, 110); ASSERT_EQ(s[2].bottom, 414); ASSERT_EQ(s[2].run, -1);
    TEST_END();
}

int test_origin_bar_adjacent_runs_split(void) {
    TEST_BEGIN();
    TermOriginRun r[2] = { mkrun(3, 3, true, true), mkrun(4, 4, true, true) };
    OriginBarSeg s[8];
    int n = origin_bar_layout(r, 2, 24, 0, 16, 1, s, 8);
    ASSERT_EQ(n, 5);
    ASSERT_EQ(s[1].run, 0);
    ASSERT_EQ(s[1].bottom, 64);
    ASSERT_EQ(s[2].run, -1);
    ASSERT_EQ(s[2].top, 64);
    ASSERT_EQ(s[2].bottom, 65);
    ASSERT_EQ(s[3].run, 1);
    ASSERT_EQ(s[3].top, 65);
    ASSERT_EQ(s[3].bottom, 80);
    ASSERT_TRUE(covers_exactly(s, n, 0, 24 * 16));
    TEST_END();
}

int test_origin_bar_run_continues_above(void) {
    TEST_BEGIN();
    TermOriginRun r = mkrun(0, 1, false, true);
    OriginBarSeg s[8];
    int n = origin_bar_layout(&r, 1, 24, 30, 16, 1, s, 8);
    ASSERT_EQ(n, 2);
    ASSERT_EQ(s[0].run, 0);
    ASSERT_EQ(s[0].top, 30);
    ASSERT_EQ(s[0].bottom, 62);
    ASSERT_EQ(s[1].run, -1);
    ASSERT_TRUE(covers_exactly(s, n, 30, 30 + 24 * 16));
    TEST_END();
}

int test_origin_bar_run_at_last_row(void) {
    TEST_BEGIN();
    TermOriginRun r = mkrun(23, 23, true, true);
    OriginBarSeg s[8];
    int n = origin_bar_layout(&r, 1, 24, 30, 16, 1, s, 8);
    ASSERT_EQ(n, 2);
    ASSERT_EQ(s[1].run, 0);
    ASSERT_EQ(s[1].top, 30 + 23 * 16 + 1);
    ASSERT_EQ(s[1].bottom, 30 + 24 * 16);
    TEST_END();
}

int test_origin_bar_inset_ge_char_h(void) {
    TEST_BEGIN();
    TermOriginRun r = mkrun(2, 2, true, true);
    OriginBarSeg s[8];
    int n = origin_bar_layout(&r, 1, 5, 0, 1, 1, s, 8);
    ASSERT_TRUE(n >= 1);
    for (int i = 0; i < n; i++) ASSERT_EQ(s[i].run, -1);
    ASSERT_TRUE(covers_exactly(s, n, 0, 5));
    TEST_END();
}

int test_origin_bar_bad_runs(void) {
    TEST_BEGIN();
    TermOriginRun r[5] = {
        mkrun(5, 8, true, true),
        mkrun(7, 10, false, true),   /* overlaps the previous */
        mkrun(2, 3, true, true),     /* out of order */
        mkrun(9, 6, true, true),     /* reversed */
        mkrun(20, 40, false, false), /* runs past the last row */
    };
    OriginBarSeg s[16];
    int n = origin_bar_layout(r, 5, 24, 10, 16, 1, s, 16);
    ASSERT_TRUE(n <= 2 * 5 + 1);
    ASSERT_TRUE(covers_exactly(s, n, 10, 10 + 24 * 16));
    /* a run entirely outside the rows draws nothing */
    TermOriginRun o[2] = { mkrun(30, 31, true, true), mkrun(-4, -2, true, true) };
    n = origin_bar_layout(o, 2, 24, 10, 16, 1, s, 16);
    ASSERT_EQ(n, 1);
    ASSERT_EQ(s[0].run, -1);
    ASSERT_TRUE(covers_exactly(s, n, 10, 10 + 24 * 16));
    TEST_END();
}

int test_origin_bar_max_truncates(void) {
    TEST_BEGIN();
    TermOriginRun r = mkrun(3, 4, true, true);
    OriginBarSeg s[8];
    for (int i = 0; i < 8; i++) { s[i].top = -7; s[i].bottom = -7; s[i].run = -7; }
    int n = origin_bar_layout(&r, 1, 24, 30, 16, 1, s, 2);
    ASSERT_EQ(n, 2);
    ASSERT_EQ(s[2].top, -7);
    ASSERT_EQ(s[2].run, -7);
    ASSERT_EQ(origin_bar_layout(&r, 1, 24, 30, 16, 1, s, 0), 0);
    ASSERT_EQ(origin_bar_layout(&r, 1, 24, 30, 16, 1, NULL, 0), 0);
    TEST_END();
}

int test_origin_bar_hit(void) {
    TEST_BEGIN();
    TermOriginRun r[2] = { mkrun(3, 4, true, true), mkrun(5, 5, true, true) };
    /* bars: [49,80) and [81,96) with y0 0, char_h 16, inset 1 */
    ASSERT_EQ(origin_bar_hit(r, 2, 0, 16, 1, 49), 0);
    ASSERT_EQ(origin_bar_hit(r, 2, 0, 16, 1, 79), 0);
    ASSERT_EQ(origin_bar_hit(r, 2, 0, 16, 1, 81), 1);
    ASSERT_EQ(origin_bar_hit(r, 2, 0, 16, 1, 95), 1);
    ASSERT_EQ(origin_bar_hit(r, 2, 0, 16, 1, 48), -1);  /* the inset pixel */
    ASSERT_EQ(origin_bar_hit(r, 2, 0, 16, 1, 80), -1);  /* the gap, also run 1's inset */
    ASSERT_EQ(origin_bar_hit(r, 2, 0, 16, 1, 96), -1);
    ASSERT_EQ(origin_bar_hit(r, 2, 0, 16, 1, -1), -1);
    ASSERT_EQ(origin_bar_hit(r, 2, 0, 16, 1, 112), -1);
    ASSERT_EQ(origin_bar_hit(NULL, 0, 0, 16, 1, 50), -1);
    TEST_END();
}
