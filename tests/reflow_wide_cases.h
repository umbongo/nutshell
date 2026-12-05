/* tests/reflow_wide_cases.h -- reflow of wide pairs and combining marks
 * (docs/superpowers/specs/2026-12-05-wide-characters-design.md 6.6.5), one set
 * of cases compiled twice: into test_reflow_fixes.c (bottom anchor, names
 * test_reflow_*) and into test_term_anchor.c (top anchor, names
 * test_anchor_top_*). The includer defines RW_NAME(x) and RW_ANCHOR before
 * including this file. */

#include "term_extract.h"
#include "term_wide.h"
#include "unicode_width.h"
#include <stdlib.h>

#define RW_LEAD(cp) (cp)

static void rw_feed(Terminal *t, const char *s)
{
    term_process(t, s, strlen(s));
}

static Terminal *rw_init(int rows, int cols, int scrollback)
{
    Terminal *t = term_init(rows, cols, scrollback);
    if (t) t->anchor = RW_ANCHOR;
    return t;
}

static const TermRow *rw_row(const Terminal *t, int r)
{
    return t->lines[term_screen_to_phys(t, r)];
}

static void rw_visible(const Terminal *t, char *out, size_t cap)
{
    size_t n = term_extract_visible(t, out, cap - 1);
    out[n] = '\0';
}

static int rw_calls, rw_fail_at;
static void *rw_calloc(size_t n, size_t sz)
{
    rw_calls++;
    if (rw_calls == rw_fail_at) return NULL;
    return calloc(n, sz);
}

#define RW_ZHONG "\xE4\xB8\xAD"   /* U+4E2D, width 2 */

RW_NAME(narrow_never_splits_pair)(void)
{
    TEST_BEGIN();
    Terminal *t = rw_init(5, 10, 100);
    rw_feed(t, "aaaaaaaa" RW_ZHONG);
    ASSERT_TRUE(term_resize(t, 5, 9));
    const TermRow *r0 = rw_row(t, 0);
    const TermRow *r1 = rw_row(t, 1);
    for (int c = 0; c < 8; c++) ASSERT_EQ(r0->cells[c].codepoint, (uint32_t)'a');
    ASSERT_EQ(r0->cells[8].codepoint, 0u);
    ASSERT_TRUE(r0->wide_pad);
    ASSERT_FALSE(r0->wrapped);
    ASSERT_TRUE(r1->wrapped);
    ASSERT_EQ(r1->cells[0].codepoint, 0x4E2Du);
    ASSERT_EQ(r1->cells[1].codepoint, TERM_CELL_CONT);
    ASSERT_EQ(r1->len, 2);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

RW_NAME(widen_drops_pad)(void)
{
    TEST_BEGIN();
    Terminal *t = rw_init(5, 10, 100);
    rw_feed(t, "aaaaaaaa" RW_ZHONG);
    ASSERT_TRUE(term_resize(t, 5, 9));
    ASSERT_TRUE(term_resize(t, 5, 10));
    const TermRow *r0 = rw_row(t, 0);
    ASSERT_EQ(r0->cells[8].codepoint, 0x4E2Du);
    ASSERT_EQ(r0->cells[9].codepoint, TERM_CELL_CONT);
    ASSERT_FALSE(r0->wide_pad);
    ASSERT_FALSE(rw_row(t, 1)->wrapped);
    ASSERT_EQ(rw_row(t, 1)->len, 0);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

RW_NAME(round_trip_same_text)(void)
{
    TEST_BEGIN();
    Terminal *t = rw_init(40, 80, 100);
    rw_feed(t, "\xE6\xBC\xA2\xE5\xAD\x97\xE3\x81\x8B\xE3\x81\xAA abc\xCC\x81 "
               "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E\xE3\x83\x86\xE3\x82\xAD\xE3\x82\xB9\xE3\x83\x88\r\n");
    rw_feed(t, "plain ascii line, then \xE4\xB8\xAD\xE6\x96\x87 mixed e\xCC\x81\xCC\x82 text "
               "\xE4\xB8\xAD\xE4\xB8\xAD\xE4\xB8\xAD\xE4\xB8\xAD\xE4\xB8\xAD\xE4\xB8\xAD\r\n");
    rw_feed(t, "z\xE4\xB8\xAD" "z\xE4\xB8\xAD" "z\xE4\xB8\xAD" "z\xE4\xB8\xAD" "z\xE4\xB8\xAD" "z");
    char before[2048], after[2048];
    rw_visible(t, before, sizeof before);
    ASSERT_TRUE(term_resize(t, 40, 7));
    ASSERT_TRUE(term_check_pairs(t));
    ASSERT_TRUE(term_resize(t, 40, 80));
    ASSERT_TRUE(term_check_pairs(t));
    rw_visible(t, after, sizeof after);
    ASSERT_STR_EQ(before, after);
    ASSERT_TRUE(strlen(before) > 100);
    term_free(t);
    TEST_END();
}

RW_NAME(marks_follow_cell)(void)
{
    TEST_BEGIN();
    Terminal *t = rw_init(5, 6, 100);
    rw_feed(t, "abcde\xCC\x81");
    ASSERT_TRUE(term_resize(t, 5, 3));
    const uint32_t *m = NULL;
    ASSERT_EQ(term_marks_get(rw_row(t, 1), 1, &m), 1);
    ASSERT_TRUE(m != NULL && m[0] == 0x301u);
    ASSERT_EQ(rw_row(t, 1)->cells[1].codepoint, (uint32_t)'e');
    ASSERT_EQ(term_marks_get(rw_row(t, 1), 0, NULL), 0);
    ASSERT_EQ(term_marks_get(rw_row(t, 0), 2, NULL), 0);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

RW_NAME(cursor_on_continuation)(void)
{
    TEST_BEGIN();
    Terminal *t = rw_init(5, 10, 100);
    rw_feed(t, "aaaaaaaa" RW_ZHONG "\x1b[1;10H");
    ASSERT_EQ(t->cursor.col, 9);
    ASSERT_TRUE(term_resize(t, 5, 9));
    ASSERT_EQ(t->cursor.row, 1);
    ASSERT_EQ(t->cursor.col, 1);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

RW_NAME(cursor_on_pad)(void)
{
    TEST_BEGIN();
    Terminal *t = rw_init(5, 10, 100);
    rw_feed(t, "aaaaaaaa" RW_ZHONG);
    ASSERT_TRUE(term_resize(t, 5, 9));
    rw_feed(t, "\x1b[1;9H");
    ASSERT_EQ(t->cursor.row, 0);
    ASSERT_EQ(t->cursor.col, 8);   /* on the pad */
    ASSERT_TRUE(term_resize(t, 5, 12));
    /* just after the last unit before the pad: where the pair now starts */
    ASSERT_EQ(t->cursor.row, 0);
    ASSERT_EQ(t->cursor.col, 8);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

RW_NAME(one_column_and_back)(void)
{
    TEST_BEGIN();
    Terminal *t = rw_init(5, 10, 100);
    rw_feed(t, RW_ZHONG "a");
    char before[64], after[64];
    rw_visible(t, before, sizeof before);
    ASSERT_STR_EQ(before, RW_ZHONG "a");
    ASSERT_TRUE(term_resize(t, 5, 1));
    ASSERT_TRUE(term_check_pairs(t));
    ASSERT_EQ(rw_row(t, 0)->cells[0].codepoint, 0x4E2Du);
    ASSERT_FALSE(rw_row(t, 0)->wide_pad);
    ASSERT_TRUE(term_resize(t, 5, 10));
    ASSERT_TRUE(term_check_pairs(t));
    ASSERT_EQ(rw_row(t, 0)->cells[0].codepoint, 0x4E2Du);
    ASSERT_EQ(rw_row(t, 0)->cells[1].codepoint, TERM_CELL_CONT);
    ASSERT_EQ(rw_row(t, 0)->cells[2].codepoint, (uint32_t)'a');
    rw_visible(t, after, sizeof after);
    ASSERT_STR_EQ(after, RW_ZHONG "a");
    term_free(t);
    TEST_END();
}

RW_NAME(drop_oldest_with_pads)(void)
{
    TEST_BEGIN();
    Terminal *t = rw_init(3, 10, 2);
    rw_feed(t, "\xE4\xB8\x80\xE4\xBA\x8C\xE4\xB8\x89\xE5\x9B\x9B\xE4\xBA\x94\r\n"   /* 一二三四五 */
               "\xE5\x85\xAD\xE4\xB8\x83\xE5\x85\xAB\xE4\xB9\x9D\xE5\x8D\x81\r\n"   /* 六七八九十 */
               "\xE7\x94\xB2\xE4\xB9\x99\xE4\xB8\x99\xE4\xB8\x81\xE6\x88\x8A\r\n"   /* 甲乙丙丁戊 */
               "\xE5\xB7\xB1\xE5\xBA\x9A\xE8\xBE\x9B\xE5\xA3\xAC\xE7\x99\xB8");     /* 己庚辛壬癸 */
    uint64_t rec0 = t->lines_recycled;
    ASSERT_TRUE(term_resize(t, 3, 9));
    ASSERT_EQ(t->lines_recycled - rec0, 3u);
    char txt[256];
    rw_visible(t, txt, sizeof txt);
    ASSERT_STR_EQ(txt, "\xE6\x88\x8A\n"
                       "\xE5\xB7\xB1\xE5\xBA\x9A\xE8\xBE\x9B\xE5\xA3\xAC\n"
                       "\xE7\x99\xB8");
    ASSERT_TRUE(rw_row(t, 1)->wide_pad);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

RW_NAME(mark_copy_oom_unchanged)(void)
{
    TEST_BEGIN();
    Terminal *t = rw_init(5, 10, 100);
    rw_feed(t, "a\xCC\x81" "b\xCC\x82" "c\xCC\x83" RW_ZHONG "\xCC\x84" "d");
    char before[256], after[256];
    rw_visible(t, before, sizeof before);
    int cr = t->cursor.row, cc = t->cursor.col;
    bool done = false;
    for (int k = 1; k < 400 && !done; k++) {
        rw_calls = 0;
        rw_fail_at = k;
        term_set_calloc(rw_calloc);
        bool ok = term_resize(t, 5, 4);
        term_set_calloc(NULL);
        if (ok) {
            done = true;
            ASSERT_EQ(t->cols, 4);
            ASSERT_TRUE(term_check_pairs(t));
            /* a b c [pad] / pair d: the mark of the pair is on its lead */
            ASSERT_EQ(term_marks_get(rw_row(t, 1), 0, NULL), 1);
            ASSERT_EQ(term_marks_get(rw_row(t, 0), 0, NULL), 1);
            ASSERT_TRUE(term_resize(t, 5, 10));
            rw_visible(t, after, sizeof after);
            ASSERT_STR_EQ(before, after);
        } else {
            ASSERT_EQ(t->cols, 10);
            ASSERT_EQ(t->rows, 5);
            ASSERT_EQ(t->cursor.row, cr);
            ASSERT_EQ(t->cursor.col, cc);
            rw_visible(t, after, sizeof after);
            ASSERT_STR_EQ(before, after);
            ASSERT_EQ(term_marks_get(rw_row(t, 0), 0, NULL), 1);
            ASSERT_EQ(term_marks_get(rw_row(t, 0), 1, NULL), 1);
            ASSERT_EQ(term_marks_get(rw_row(t, 0), 2, NULL), 1);
            ASSERT_EQ(term_marks_get(rw_row(t, 0), 3, NULL), 1);
            ASSERT_EQ(term_marks_get(rw_row(t, 0), 5, NULL), 0);
            ASSERT_TRUE(term_check_pairs(t));
        }
    }
    ASSERT_TRUE(done);
    term_free(t);
    TEST_END();
}

RW_NAME(alt_screen_and_saved_primary_keep_pairs)(void)
{
    TEST_BEGIN();
    Terminal *t = rw_init(5, 10, 100);
    rw_feed(t, RW_ZHONG RW_ZHONG "aaa " RW_ZHONG RW_ZHONG RW_ZHONG "ab\r\n");
    char p_before[512], a_before[512], p_after[512], a_after[512];
    rw_visible(t, p_before, sizeof p_before);
    rw_feed(t, "\x1b[?1049h\x1b[H"
               "\xE6\xBC\xA2\xE5\xAD\x97\xE6\xBC\xA2\xE5\xAD\x97\xE6\xBC\xA2"
               "\xE5\xAD\x97\xE6\xBC\xA2\xE5\xAD\x97");
    ASSERT_TRUE(t->alt_screen_active);
    rw_visible(t, a_before, sizeof a_before);
    ASSERT_TRUE(term_resize(t, 5, 9));
    ASSERT_TRUE(term_check_pairs(t));
    ASSERT_TRUE(rw_row(t, 0)->wide_pad);
    ASSERT_TRUE(term_resize(t, 5, 10));
    ASSERT_TRUE(term_check_pairs(t));
    rw_visible(t, a_after, sizeof a_after);
    ASSERT_STR_EQ(a_before, a_after);
    rw_feed(t, "\x1b[?1049l");
    ASSERT_FALSE(t->alt_screen_active);
    ASSERT_TRUE(term_check_pairs(t));
    rw_visible(t, p_after, sizeof p_after);
    ASSERT_STR_EQ(p_before, p_after);
    ASSERT_TRUE(strlen(p_before) > 10);
    term_free(t);
    TEST_END();
}
