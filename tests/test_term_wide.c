/* tests/test_term_wide.c -- the cell model of src/term/term_wide.c: the mark
 * store, the pair repair and the pair queries (docs/superpowers/specs/
 * 2026-12-05-wide-characters-design.md sections 6.1 and 6.2). Native. */

#include "test_framework.h"
#include "term.h"
#include "term_wide.h"
#include "unicode_width.h"
#include <stdlib.h>
#include <string.h>

#define LEAD 0x4E00u

static TermRow *srow(Terminal *t, int r) {
    return t->lines[term_screen_to_phys(t, r)];
}

static void *failing_calloc(size_t n, size_t size) {
    (void)n; (void)size;
    return NULL;
}

static int marks_at(const TermRow *row, int col) {
    return term_marks_get(row, col, NULL);
}

int test_marks_attach_get_order(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    TermRow *row = srow(t, 0);
    ASSERT_EQ(term_marks_attach(row, 10, 3, 0x301), 0);
    ASSERT_EQ(term_marks_attach(row, 10, 3, 0x302), 0);
    const uint32_t *m = NULL;
    ASSERT_EQ(term_marks_get(row, 3, &m), 2);
    ASSERT_TRUE(m != NULL && m[0] == 0x301 && m[1] == 0x302);
    ASSERT_EQ(term_marks_get(row, 2, &m), 0);
    term_free(t);
    TEST_END();
}

int test_marks_cap_16(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    TermRow *row = srow(t, 0);
    for (int i = 0; i < 16; i++)
        ASSERT_EQ(term_marks_attach(row, 10, 1, 0x300u + (uint32_t)i), 0);
    ASSERT_EQ(term_marks_attach(row, 10, 1, 0x340), -1);
    ASSERT_EQ(marks_at(row, 1), 16);
    term_free(t);
    TEST_END();
}

int test_marks_attach_oom_drops_one(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    TermRow *row = srow(t, 0);
    term_set_calloc(failing_calloc);
    ASSERT_EQ(term_marks_attach(row, 10, 1, 0x301), -1);
    ASSERT_NULL(row->marks);
    term_set_calloc(NULL);
    ASSERT_EQ(term_marks_attach(row, 10, 1, 0x301), 0);
    for (int c = 2; c <= 4; c++) ASSERT_EQ(term_marks_attach(row, 10, c, 0x301), 0);
    term_set_calloc(failing_calloc);      /* the store is full (4 entries): growth fails */
    ASSERT_EQ(term_marks_attach(row, 10, 5, 0x302), -1);
    term_set_calloc(NULL);
    ASSERT_EQ(marks_at(row, 1), 1);
    ASSERT_EQ(marks_at(row, 4), 1);
    ASSERT_EQ(marks_at(row, 5), 0);
    term_free(t);
    TEST_END();
}

int test_marks_clear_range(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    TermRow *row = srow(t, 0);
    for (int c = 1; c <= 3; c++) term_marks_attach(row, 10, c, 0x301);
    term_marks_clear(row, 2, 4);
    ASSERT_EQ(marks_at(row, 1), 1);
    ASSERT_EQ(marks_at(row, 2), 0);
    ASSERT_EQ(marks_at(row, 3), 0);
    term_marks_clear(row, 0, 10);
    ASSERT_NULL(row->marks);
    term_free(t);
    TEST_END();
}

int test_marks_shift_right_left(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    TermRow *row = srow(t, 0);
    term_marks_attach(row, 10, 2, 0x301);
    term_marks_attach(row, 10, 9, 0x302);
    term_marks_shift(row, 10, 2, 2);
    ASSERT_EQ(marks_at(row, 2), 0);
    ASSERT_EQ(marks_at(row, 4), 1);
    ASSERT_EQ(marks_at(row, 9), 0);
    term_marks_shift(row, 10, 2, -2);
    ASSERT_EQ(marks_at(row, 2), 1);
    ASSERT_EQ(marks_at(row, 4), 0);
    term_marks_shift(row, 10, 2, -3);   /* drops columns 2 to 4 */
    ASSERT_EQ(marks_at(row, 2), 0);
    ASSERT_NULL(row->marks);
    term_free(t);
    TEST_END();
}

int test_marks_copy_between_rows(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    TermRow *a = srow(t, 0), *b = srow(t, 1);
    term_marks_attach(a, 10, 3, 0x301);
    term_marks_attach(a, 10, 3, 0x302);
    ASSERT_EQ(term_marks_copy(a, 3, b, 0), 0);
    const uint32_t *m = NULL;
    ASSERT_EQ(term_marks_get(b, 0, &m), 2);
    ASSERT_TRUE(m != NULL && m[0] == 0x301 && m[1] == 0x302);
    for (int c = 1; c <= 3; c++) term_marks_attach(b, 10, c, 0x303);   /* b's store is full */
    term_set_calloc(failing_calloc);
    ASSERT_EQ(term_marks_copy(a, 3, b, 6), -1);
    term_set_calloc(NULL);
    ASSERT_EQ(marks_at(b, 6), 0);
    ASSERT_EQ(marks_at(b, 0), 2);
    term_free(t);
    TEST_END();
}

int test_row_fill_and_free_release_marks(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    for (int r = 0; r < 5; r++) term_marks_attach(srow(t, r), 10, r, 0x301);
    term_process(t, "\033c", 2);
    for (int r = 0; r < 5; r++) ASSERT_NULL(srow(t, r)->marks);
    term_marks_attach(srow(t, 0), 10, 1, 0x301);
    term_free(t);   /* the sanitizer build reports a leak */
    TEST_END();
}

int test_scroll_and_alt_screen_keep_marks(void) {
    TEST_BEGIN();
    Terminal *t = term_init(3, 10, 10);
    term_process(t, "\033[3;1H", 6);
    term_marks_attach(srow(t, 2), 10, 4, 0x301);
    term_process(t, "\n", 1);
    ASSERT_EQ(marks_at(srow(t, 1), 4), 1);
    term_marks_attach(srow(t, 0), 10, 2, 0x302);
    term_process(t, "\033[?1049h", 8);
    ASSERT_EQ(marks_at(srow(t, 0), 2), 0);
    term_process(t, "\033[?1049l", 8);
    ASSERT_EQ(marks_at(srow(t, 0), 2), 1);
    ASSERT_EQ(marks_at(srow(t, 1), 4), 1);
    term_free(t);
    TEST_END();
}

static void put_pair(TermRow *row, int col) {
    row->cells[col].codepoint = LEAD;
    row->cells[col + 1].codepoint = TERM_CELL_CONT;
}

int test_fix_pairs_orphan_cont_blanked(void) {
    TEST_BEGIN();
    Terminal *t = term_init(3, 10, 10);
    TermRow *row = srow(t, 0);
    put_pair(row, 2);
    row->cells[3].attr.fg_index = 7;
    row->cells[2].codepoint = 'x';
    term_row_fix_pairs(row, 10, 2, 3);
    ASSERT_EQ(row->cells[3].codepoint, 0u);
    ASSERT_EQ(row->cells[3].attr.fg_index, 0);   /* the blanked half keeps only its bg */
    ASSERT_EQ(row->cells[2].codepoint, (uint32_t)'x');
    term_free(t);
    TEST_END();
}

int test_fix_pairs_orphan_lead_blanked(void) {
    TEST_BEGIN();
    Terminal *t = term_init(3, 10, 10);
    TermRow *row = srow(t, 0);
    put_pair(row, 4);
    term_marks_attach(row, 10, 4, 0x301);
    row->cells[5].codepoint = 'y';
    row->len = 6;
    term_row_fix_pairs(row, 10, 5, 6);
    ASSERT_EQ(row->cells[4].codepoint, 0u);
    ASSERT_EQ(marks_at(row, 4), 0);
    ASSERT_EQ(row->cells[5].codepoint, (uint32_t)'y');
    ASSERT_EQ(row->len, 6);
    term_free(t);
    TEST_END();
}

int test_fix_pairs_lead_in_last_column(void) {
    TEST_BEGIN();
    Terminal *t = term_init(3, 10, 10);
    TermRow *row = srow(t, 0);
    row->cells[9].codepoint = LEAD;
    term_row_fix_pairs(row, 10, 9, 10);
    ASSERT_EQ(row->cells[9].codepoint, 0u);
    term_free(t);
    TEST_END();
}

int test_fix_pairs_narrow_row_untouched(void) {
    TEST_BEGIN();
    Terminal *t = term_init(3, 1, 10);
    TermRow *row = srow(t, 0);
    row->cells[0].codepoint = LEAD;
    term_row_fix_pairs(row, 1, 0, 1);
    ASSERT_EQ(row->cells[0].codepoint, LEAD);
    term_free(t);
    TEST_END();
}

int test_unit_start_and_cells(void) {
    TEST_BEGIN();
    Terminal *t = term_init(3, 10, 10);
    TermRow *row = srow(t, 0);
    put_pair(row, 4);
    ASSERT_EQ(term_unit_start(row, 10, 5), 4);
    ASSERT_EQ(term_unit_start(row, 10, 4), 4);
    ASSERT_EQ(term_unit_start(row, 10, 3), 3);
    ASSERT_EQ(term_unit_cells(row, 10, 4), 2);
    ASSERT_EQ(term_unit_cells(row, 10, 5), 1);
    ASSERT_EQ(term_unit_cells(row, 10, 3), 1);
    term_free(t);
    TEST_END();
}

int test_cell_has_cursor_pending_wrap_none(void) {
    TEST_BEGIN();
    Terminal *t = term_init(3, 10, 10);
    t->cursor.row = 1;
    t->cursor.col = 10;
    t->cursor.visible = true;
    for (int c = 0; c < 10; c++) ASSERT_FALSE(term_cell_has_cursor(t, 1, c));
    t->cursor.col = 9;
    ASSERT_TRUE(term_cell_has_cursor(t, 1, 9));
    term_free(t);
    TEST_END();
}

int test_cell_has_cursor_either_half(void) {
    TEST_BEGIN();
    Terminal *t = term_init(3, 10, 10);
    TermRow *row = srow(t, 1);
    put_pair(row, 4);
    t->cursor.row = 1;
    t->cursor.col = 5;
    t->cursor.visible = true;
    ASSERT_TRUE(term_cell_has_cursor(t, 1, 4));
    ASSERT_TRUE(term_cell_has_cursor(t, 1, 5));
    ASSERT_FALSE(term_cell_has_cursor(t, 1, 6));
    ASSERT_FALSE(term_cell_has_cursor(t, 0, 4));
    t->scrollback_offset = 1;
    ASSERT_FALSE(term_cell_has_cursor(t, 1, 4));
    t->scrollback_offset = 0;
    t->cursor.visible = false;
    ASSERT_FALSE(term_cell_has_cursor(t, 1, 4));
    term_free(t);
    TEST_END();
}

int test_check_pairs_detects_breaks(void) {
    TEST_BEGIN();
    Terminal *t = term_init(3, 10, 10);
    TermRow *row = srow(t, 0);
    ASSERT_TRUE(term_check_pairs(t));
    put_pair(row, 2);
    ASSERT_TRUE(term_check_pairs(t));
    row->cells[2].codepoint = 'x';
    ASSERT_FALSE(term_check_pairs(t));          /* lone continuation */
    row->cells[2].codepoint = LEAD;
    row->cells[3].codepoint = 'z';
    ASSERT_FALSE(term_check_pairs(t));          /* lead without continuation */
    row->cells[3].codepoint = TERM_CELL_CONT;
    ASSERT_TRUE(term_check_pairs(t));
    term_marks_attach(row, 10, 3, 0x301);
    ASSERT_FALSE(term_check_pairs(t));          /* marks on a continuation */
    term_marks_clear(row, 0, 10);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

static int g_allocs;
static void *counting_calloc(size_t n, size_t size) {
    g_allocs++;
    return calloc(n, size);
}

int test_marks_growth_is_geometric(void) {
    TEST_BEGIN();
    Terminal *t = term_init(2, 400, 10);
    TermRow *row = srow(t, 0);
    g_allocs = 0;
    term_set_calloc(counting_calloc);
    for (int c = 0; c < 400; c++) ASSERT_EQ(term_marks_attach(row, 400, c, 0x301), 0);
    term_set_calloc(NULL);
    ASSERT_TRUE(g_allocs <= 12);        /* the store, then 4, 8 ... 512 entries */
    for (int c = 0; c < 400; c++) ASSERT_EQ(marks_at(row, c), 1);
    term_free(t);
    TEST_END();
}

int test_marks_attach_rejects_out_of_range(void) {
    TEST_BEGIN();
    Terminal *t = term_init(2, 10, 10);
    TermRow *row = srow(t, 0);
    ASSERT_EQ(term_marks_attach(row, 10, -1, 0x301), -1);
    ASSERT_EQ(term_marks_attach(row, 10, 10, 0x301), -1);
    ASSERT_EQ(term_marks_attach(row, 10, 99, 0x301), -1);
    ASSERT_NULL(row->marks);
    ASSERT_EQ(term_marks_attach(row, 10, 9, 0x301), 0);
    term_free(t);
    TEST_END();
}

int test_fix_pairs_column_zero_orphan_cont_with_marks(void) {
    TEST_BEGIN();
    Terminal *t = term_init(2, 10, 10);
    TermRow *row = srow(t, 0);
    row->cells[0].codepoint = TERM_CELL_CONT;
    ASSERT_EQ(term_marks_attach(row, 10, 0, 0x301), 0);
    term_row_fix_pairs(row, 10, 0, 1);
    ASSERT_EQ(row->cells[0].codepoint, 0u);
    ASSERT_EQ(marks_at(row, 0), 0);
    ASSERT_NULL(row->marks);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

int test_alt_screen_marks_freed_on_exit(void) {
    TEST_BEGIN();
    Terminal *t = term_init(3, 10, 10);
    term_process(t, "\033[?1049h", 8);
    for (int r = 0; r < 3; r++) ASSERT_EQ(term_marks_attach(srow(t, r), 10, r, 0x301), 0);
    term_process(t, "\033[?1049l", 8);
    ASSERT_FALSE(t->alt_screen_active);
    term_free(t);   /* the sanitizer build reports a leak of the alt rows' stores */
    TEST_END();
}

int test_scrollback_eviction_and_clear_free_marks(void) {
    TEST_BEGIN();
    for (int n = 0; n <= 24; n++) {
        Terminal *t = term_init(3, 10, 5);        /* a ring of 8 slots */
        t->ed3_clears = true;
        term_process(t, "\033[3;1H", 6);
        for (int i = 0; i < n; i++) {
            ASSERT_EQ(term_marks_attach(srow(t, 2), 10, 3, 0x301), 0);
            ASSERT_EQ(term_marks_attach(srow(t, 2), 10, 4, 0x302), 0);
            term_process(t, "\n", 1);
        }
        ASSERT_TRUE(term_check_pairs(t));
        if (n % 2) term_clear_scrollback(t);
        else term_process(t, "\033[3J", 4);
        ASSERT_EQ(t->lines_count, 3);
        if (n > 0) {
            ASSERT_EQ(marks_at(srow(t, 1), 3), 1);
            ASSERT_EQ(marks_at(srow(t, 1), 4), 1);
        }
        ASSERT_TRUE(term_check_pairs(t));
        term_free(t);   /* the sanitizer build reports any leaked store */
    }
    TEST_END();
}

/* ---- Task 4: printing wide characters and marks ---- */

static TermCell cell(Terminal *t, int r, int c) {
    return srow(t, r)->cells[c];
}

static void feed(Terminal *t, const char *s) {
    term_process(t, s, strlen(s));
}

static bool pair_at(Terminal *t, int r, int c, uint32_t lead) {
    return cell(t, r, c).codepoint == lead && cell(t, r, c + 1).codepoint == TERM_CELL_CONT;
}

#define ZHONG "\xe4\xb8\xad"      /* U+4E2D */
#define WEN   "\xe6\x96\x87"      /* U+6587 */
#define ACUTE "\xcc\x81"          /* U+0301 */

int test_wide_advances_two(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    feed(t, ZHONG);
    ASSERT_EQ(cell(t, 0, 0).codepoint, 0x4E2Du);
    ASSERT_EQ(cell(t, 0, 1).codepoint, TERM_CELL_CONT);
    ASSERT_TRUE(memcmp(&srow(t, 0)->cells[0].attr, &srow(t, 0)->cells[1].attr, sizeof(TermAttr)) == 0);
    ASSERT_EQ(t->cursor.col, 2);
    ASSERT_EQ(srow(t, 0)->len, 2);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

int test_wide_at_last_column_pads(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    feed(t, "aaaaaaaaa" ZHONG);
    ASSERT_EQ(cell(t, 0, 9).codepoint, 0u);
    ASSERT_TRUE(srow(t, 0)->wide_pad);
    ASSERT_TRUE(srow(t, 1)->wrapped);
    ASSERT_TRUE(pair_at(t, 1, 0, 0x4E2Du));
    ASSERT_EQ(t->cursor.row, 1);
    ASSERT_EQ(t->cursor.col, 2);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

int test_wide_after_pending_wrap(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    feed(t, "aaaaaaaaaa" ZHONG);
    ASSERT_TRUE(pair_at(t, 1, 0, 0x4E2Du));
    ASSERT_FALSE(srow(t, 0)->wide_pad);
    ASSERT_EQ(cell(t, 0, 9).codepoint, (uint32_t)'a');
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

int test_wide_last_row_below_region(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 10);
    feed(t, "\033[1;1Hr1\033[2;1Hr2\033[3;1Hr3\033[4;1Hr4\033[5;1Hr5");
    feed(t, "\033[1;5r\033[24;80H");
    feed(t, ZHONG);
    ASSERT_EQ(t->cursor.row, 23);
    ASSERT_EQ(cell(t, 23, 79).codepoint, 0u);
    ASSERT_TRUE(srow(t, 23)->wide_pad);
    ASSERT_TRUE(pair_at(t, 23, 0, 0x4E2Du));
    ASSERT_FALSE(srow(t, 23)->wrapped);
    ASSERT_EQ(t->lines_count, 24);
    for (int r = 0; r < 5; r++)
        ASSERT_EQ(cell(t, r, 1).codepoint, (uint32_t)('1' + r));    /* the region did not scroll */
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

int test_wide_insert_mode_shifts_two(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    feed(t, "abc\033[1;2H\033[4h" ZHONG);
    ASSERT_EQ(cell(t, 0, 0).codepoint, (uint32_t)'a');
    ASSERT_TRUE(pair_at(t, 0, 1, 0x4E2Du));
    ASSERT_EQ(cell(t, 0, 3).codepoint, (uint32_t)'b');
    ASSERT_EQ(cell(t, 0, 4).codepoint, (uint32_t)'c');
    ASSERT_EQ(srow(t, 0)->len, 5);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

int test_wide_overwrite_lead(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    feed(t, ZHONG "\rx");
    ASSERT_EQ(cell(t, 0, 0).codepoint, (uint32_t)'x');
    ASSERT_EQ(cell(t, 0, 1).codepoint, 0u);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

int test_wide_overwrite_continuation(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    feed(t, ZHONG "\033[1;2Hx");
    ASSERT_EQ(cell(t, 0, 0).codepoint, 0u);
    ASSERT_EQ(cell(t, 0, 1).codepoint, (uint32_t)'x');
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

int test_wide_over_continuation(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    feed(t, ZHONG ZHONG "\033[1;2H" WEN);
    ASSERT_EQ(cell(t, 0, 0).codepoint, 0u);
    ASSERT_TRUE(pair_at(t, 0, 1, 0x6587u));
    ASSERT_EQ(cell(t, 0, 3).codepoint, 0u);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

int test_wide_bs_moves_one(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    feed(t, ZHONG "\b");
    ASSERT_EQ(t->cursor.col, 1);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

int test_wide_one_column_terminal(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 1, 0);
    feed(t, ZHONG);
    ASSERT_EQ(cell(t, 0, 0).codepoint, 0x4E2Du);
    ASSERT_EQ(t->cursor.col, 1);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

int test_wide_split_across_calls(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    const char *s = ZHONG;
    for (int i = 0; i < 3; i++) term_process(t, s + i, 1);
    ASSERT_TRUE(pair_at(t, 0, 0, 0x4E2Du));
    ASSERT_EQ(t->cursor.col, 2);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

int test_wide_mark_after_narrow(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    feed(t, "e" ACUTE);
    const uint32_t *m = NULL;
    ASSERT_EQ(cell(t, 0, 0).codepoint, (uint32_t)'e');
    ASSERT_EQ(term_marks_get(srow(t, 0), 0, &m), 1);
    ASSERT_EQ(m[0], 0x301u);
    ASSERT_EQ(t->cursor.col, 1);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

int test_wide_mark_after_pair(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    feed(t, ZHONG ACUTE);
    ASSERT_EQ(marks_at(srow(t, 0), 0), 1);
    ASSERT_EQ(marks_at(srow(t, 0), 1), 0);
    ASSERT_EQ(t->cursor.col, 2);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

int test_wide_mark_pending_wrap(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    feed(t, "aaaaaaaaaa" ACUTE);
    ASSERT_EQ(marks_at(srow(t, 0), 9), 1);
    ASSERT_EQ(t->cursor.col, 10);
    ASSERT_EQ(t->cursor.row, 0);
    ASSERT_FALSE(srow(t, 1)->wrapped);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

int test_wide_mark_pending_wrap_after_pair(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    feed(t, "aaaaaaaa" ZHONG ACUTE);
    ASSERT_EQ(t->cursor.col, 10);
    ASSERT_EQ(marks_at(srow(t, 0), 8), 1);
    ASSERT_EQ(marks_at(srow(t, 0), 9), 0);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

int test_wide_mark_after_blank(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    feed(t, "\033[1;3H" ACUTE);
    ASSERT_EQ(cell(t, 0, 1).codepoint, (uint32_t)' ');
    ASSERT_EQ(marks_at(srow(t, 0), 1), 1);
    ASSERT_EQ(srow(t, 0)->len, 2);
    ASSERT_EQ(t->cursor.col, 2);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

int test_wide_mark_col0_wrapped_row(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    feed(t, "aaaaaaaaaab\r" ACUTE);
    ASSERT_TRUE(srow(t, 1)->wrapped);
    ASSERT_EQ(marks_at(srow(t, 0), 9), 1);
    ASSERT_EQ(marks_at(srow(t, 1), 0), 0);
    ASSERT_EQ(t->cursor.col, 0);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

int test_wide_mark_col0_after_padded_row(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    feed(t, "aaaaaaa" ZHONG ZHONG "\r" ACUTE);
    ASSERT_TRUE(srow(t, 0)->wide_pad);
    ASSERT_EQ(marks_at(srow(t, 0), 7), 1);
    ASSERT_EQ(marks_at(srow(t, 0), 9), 0);
    ASSERT_EQ(marks_at(srow(t, 0), 8), 0);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

int test_wide_mark_col0_fresh_row(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    feed(t, ACUTE);
    ASSERT_EQ(cell(t, 0, 0).codepoint, 0x301u);
    ASSERT_EQ(marks_at(srow(t, 0), 0), 0);
    ASSERT_EQ(t->cursor.col, 1);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

int test_wide_mark_col0_no_stamp_on_cursor_row(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    feed(t, "aaaaaaaaaab\r");
    uint64_t cur_gen = srow(t, 1)->gen;
    uint64_t up_gen = srow(t, 0)->gen;
    feed(t, ACUTE);
    ASSERT_EQ(marks_at(srow(t, 0), 9), 1);
    ASSERT_TRUE(srow(t, 1)->gen == cur_gen);        /* unchanged row, unstamped */
    ASSERT_TRUE(srow(t, 0)->gen > up_gen);          /* the changed row is stamped */
    term_free(t);
    TEST_END();
}

int test_wide_mark_attach_failure_changes_nothing(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    feed(t, "\033[1;3H");
    uint64_t gen = srow(t, 0)->gen;
    int len = srow(t, 0)->len;
    term_set_calloc(failing_calloc);
    feed(t, ACUTE);
    term_set_calloc(NULL);
    ASSERT_EQ(cell(t, 0, 1).codepoint, 0u);
    ASSERT_EQ(srow(t, 0)->len, len);
    ASSERT_EQ(marks_at(srow(t, 0), 1), 0);
    ASSERT_TRUE(srow(t, 0)->gen == gen);
    ASSERT_EQ(t->cursor.col, 2);
    /* the cap: a 17th mark is dropped, the cell and len stay */
    feed(t, "\rx");
    for (int i = 0; i < 17; i++) feed(t, ACUTE);
    ASSERT_EQ(marks_at(srow(t, 0), 0), 16);
    ASSERT_EQ(srow(t, 0)->len, 1);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

int test_wide_mark_col0_row0_targets_scrollback(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    for (int i = 0; i < 8; i++) feed(t, "x\r\n");
    feed(t, "\033[1;1H");
    srow(t, 0)->wrapped = true;
    ASSERT_TRUE(t->lines_count > t->rows);
    int top = t->lines_count - t->rows;
    TermRow *prev = t->lines[(t->lines_start + top - 1) % t->lines_capacity];
    feed(t, ACUTE);
    ASSERT_EQ(marks_at(prev, 9), 1);
    ASSERT_EQ(prev->cells[9].codepoint, 0x20u);
    ASSERT_EQ(marks_at(srow(t, 0), 0), 0);
    ASSERT_EQ(t->cursor.col, 0);
    term_free(t);
    TEST_END();
}

int test_wide_mark_col0_row0_no_scrollback(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    srow(t, 0)->wrapped = true;
    feed(t, ACUTE);
    ASSERT_EQ(cell(t, 0, 0).codepoint, 0x301u);
    ASSERT_EQ(marks_at(srow(t, 0), 0), 0);
    ASSERT_EQ(t->cursor.col, 1);
    term_free(t);
    TEST_END();
}

int test_wide_mark_after_backspace_onto_cont(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    feed(t, ZHONG "\b" ACUTE);
    ASSERT_EQ(marks_at(srow(t, 0), 0), 1);
    ASSERT_EQ(marks_at(srow(t, 0), 1), 0);
    ASSERT_EQ(t->cursor.col, 1);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

int test_wide_no_wide_codepoint_below_1100(void) {
    TEST_BEGIN();
    const UcRange *r = NULL;
    size_t n = uc_width_ranges(2, &r);
    ASSERT_TRUE(n > 0 && r != NULL);
    ASSERT_TRUE(r[0].lo >= 0x1100u);
    for (uint32_t cp = 0; cp < 0x1100u; cp++) ASSERT_TRUE(uc_width(cp) != 2);
    TEST_END();
}

int test_wide_write_clears_marks(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    feed(t, "e" ACUTE "\rx");
    ASSERT_EQ(cell(t, 0, 0).codepoint, (uint32_t)'x');
    ASSERT_EQ(marks_at(srow(t, 0), 0), 0);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

int test_wide_zwj_family_three_pairs(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    feed(t, "\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x91\xa7");
    ASSERT_TRUE(pair_at(t, 0, 0, 0x1F468u));
    ASSERT_TRUE(pair_at(t, 0, 2, 0x1F469u));
    ASSERT_TRUE(pair_at(t, 0, 4, 0x1F467u));
    ASSERT_EQ(marks_at(srow(t, 0), 0), 1);
    ASSERT_EQ(marks_at(srow(t, 0), 2), 1);
    ASSERT_EQ(marks_at(srow(t, 0), 4), 0);
    ASSERT_EQ(t->cursor.col, 6);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

int test_wide_vs16_heart_one_cell(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    feed(t, "\xe2\x9d\xa4\xef\xb8\x8f");
    const uint32_t *m = NULL;
    ASSERT_EQ(cell(t, 0, 0).codepoint, 0x2764u);
    ASSERT_EQ(term_marks_get(srow(t, 0), 0, &m), 1);
    ASSERT_EQ(m[0], 0xFE0Fu);
    ASSERT_EQ(t->cursor.col, 1);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

int test_wide_ascii_unchanged(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 20, 10);
    feed(t, "hello\tworld\r\nhello\tworld\r\n");
    for (int r = 0; r < 2; r++) {
        const char *want = "hello\0\0\0world";
        for (int c = 0; c < 13; c++)
            ASSERT_EQ(cell(t, r, c).codepoint, (uint32_t)(unsigned char)want[c]);
        ASSERT_EQ(srow(t, r)->len, 13);
        ASSERT_EQ(marks_at(srow(t, r), 0), 0);
    }
    ASSERT_EQ(t->cursor.row, 2);
    ASSERT_EQ(t->cursor.col, 0);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

/* ---- Task 5: erases and shifts keep pairs whole ---- */

/* "a<中>b<中>" on 10 columns: pairs at 1-2 and 4-5, b at 3. */
static Terminal *erase_fixture(void) {
    Terminal *t = term_init(5, 10, 10);
    feed(t, "a" ZHONG "b" ZHONG);
    return t;
}

int test_wide_ech_on_lead(void) {
    TEST_BEGIN();
    Terminal *t = erase_fixture();
    feed(t, "\x1b[1;2H\x1b[1X");
    ASSERT_EQ(cell(t, 0, 1).codepoint, 0u);
    ASSERT_EQ(cell(t, 0, 2).codepoint, 0u);
    ASSERT_EQ(cell(t, 0, 0).codepoint, (uint32_t)'a');
    ASSERT_TRUE(pair_at(t, 0, 4, 0x4E2Du));
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

int test_wide_ech_on_continuation(void) {
    TEST_BEGIN();
    Terminal *t = erase_fixture();
    feed(t, "\x1b[1;3H\x1b[1X");
    ASSERT_EQ(cell(t, 0, 1).codepoint, 0u);
    ASSERT_EQ(cell(t, 0, 2).codepoint, 0u);
    ASSERT_EQ(cell(t, 0, 0).codepoint, (uint32_t)'a');
    ASSERT_EQ(cell(t, 0, 3).codepoint, (uint32_t)'b');
    ASSERT_TRUE(pair_at(t, 0, 4, 0x4E2Du));
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

int test_wide_el0_on_continuation(void) {
    TEST_BEGIN();
    Terminal *t = erase_fixture();
    feed(t, "\x1b[1;3H\x1b[0K");
    ASSERT_EQ(cell(t, 0, 0).codepoint, (uint32_t)'a');
    ASSERT_EQ(cell(t, 0, 1).codepoint, 0u);
    ASSERT_EQ(cell(t, 0, 2).codepoint, 0u);
    ASSERT_EQ(srow(t, 0)->len, 1);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

int test_wide_el1_on_lead(void) {
    TEST_BEGIN();
    Terminal *t = erase_fixture();
    feed(t, "\x1b[1;2H\x1b[1K");
    ASSERT_EQ(cell(t, 0, 0).codepoint, 0u);
    ASSERT_EQ(cell(t, 0, 1).codepoint, 0u);
    ASSERT_EQ(cell(t, 0, 2).codepoint, 0u);
    ASSERT_EQ(cell(t, 0, 3).codepoint, (uint32_t)'b');
    ASSERT_EQ(srow(t, 0)->len, 6);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

int test_wide_el2_frees_marks(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    feed(t, "e" ACUTE);
    srow(t, 0)->wide_pad = true;
    ASSERT_EQ(marks_at(srow(t, 0), 0), 1);
    feed(t, "\x1b[2K");
    ASSERT_NULL(srow(t, 0)->marks);
    ASSERT_TRUE(!srow(t, 0)->wide_pad);
    term_free(t);
    TEST_END();
}

int test_wide_ed0_ed1_on_continuation(void) {
    TEST_BEGIN();
    Terminal *t = erase_fixture();
    feed(t, "\x1b[1;3H\x1b[0J");
    ASSERT_EQ(cell(t, 0, 0).codepoint, (uint32_t)'a');
    ASSERT_EQ(cell(t, 0, 1).codepoint, 0u);
    ASSERT_EQ(cell(t, 0, 2).codepoint, 0u);
    ASSERT_EQ(srow(t, 0)->len, 1);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);

    t = erase_fixture();
    feed(t, "\x1b[1;5H\x1b[1J");
    ASSERT_EQ(cell(t, 0, 4).codepoint, 0u);
    ASSERT_EQ(cell(t, 0, 5).codepoint, 0u);
    ASSERT_EQ(srow(t, 0)->len, 0);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

int test_wide_erase_len_and_wrap_on_effective_end(void) {
    TEST_BEGIN();
    Terminal *t = erase_fixture();
    feed(t, "\x1b[1;2H\x1b[4X");
    ASSERT_EQ(cell(t, 0, 0).codepoint, (uint32_t)'a');
    ASSERT_EQ(cell(t, 0, 5).codepoint, 0u);
    ASSERT_EQ(srow(t, 0)->len, 1);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);

    t = term_init(5, 10, 10);
    feed(t, "aaaaaaaaaabbbbbbbb" ZHONG);
    ASSERT_TRUE(srow(t, 1)->wrapped);
    feed(t, "\x1b[2;9H\x1b[1K");
    ASSERT_EQ(cell(t, 1, 9).codepoint, 0u);
    ASSERT_EQ(srow(t, 1)->len, 0);
    ASSERT_FALSE(srow(t, 1)->wrapped);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

int test_wide_erase_unwrap_on_effective_start(void) {
    TEST_BEGIN();
    /* The cursor backs onto a continuation: the erase really starts at the
     * lead in column 0, so the whole row goes and the soft wrap with it. */
    Terminal *t = term_init(5, 10, 10);
    feed(t, "aaaaaaaaaa" ZHONG "\b\x1b[K");
    ASSERT_EQ(srow(t, 1)->len, 0);
    ASSERT_FALSE(srow(t, 1)->wrapped);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);

    t = term_init(5, 10, 10);
    feed(t, "aaaaaaaaaa" ZHONG "\b\x1b[J");
    ASSERT_EQ(srow(t, 1)->len, 0);
    ASSERT_FALSE(srow(t, 1)->wrapped);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);

    /* A lead at column 1 keeps its row's wrap: the erase starts at 1. */
    t = term_init(5, 10, 10);
    feed(t, "aaaaaaaaaaa" ZHONG "\b\x1b[K");
    ASSERT_TRUE(srow(t, 1)->wrapped);
    ASSERT_EQ(srow(t, 1)->len, 1);
    term_free(t);
    TEST_END();
}

int test_wide_ich_dch_marked_cells(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    feed(t, "aaaaaaaaae" ACUTE);
    ASSERT_EQ(marks_at(srow(t, 0), 9), 1);
    feed(t, "\x1b[1;1H\x1b[3@");
    ASSERT_EQ(marks_at(srow(t, 0), 9), 0);
    for (int c = 0; c < 10; c++) ASSERT_EQ(marks_at(srow(t, 0), c), 0);
    ASSERT_NULL(srow(t, 0)->marks);
    term_free(t);

    t = term_init(5, 10, 10);
    feed(t, "ae" ACUTE "e" ACUTE);
    ASSERT_EQ(marks_at(srow(t, 0), 1), 1);
    ASSERT_EQ(marks_at(srow(t, 0), 2), 1);
    feed(t, "\x1b[1;2H\x1b[1P");
    ASSERT_EQ(cell(t, 0, 1).codepoint, (uint32_t)'e');
    ASSERT_EQ(marks_at(srow(t, 0), 1), 1);
    ASSERT_EQ(marks_at(srow(t, 0), 2), 0);
    term_free(t);
    TEST_END();
}

int test_wide_ich_on_continuation(void) {
    TEST_BEGIN();
    Terminal *t = erase_fixture();
    feed(t, "\x1b[1;3H\x1b[1@");
    ASSERT_EQ(cell(t, 0, 0).codepoint, (uint32_t)'a');
    ASSERT_EQ(cell(t, 0, 1).codepoint, 0u);
    ASSERT_EQ(cell(t, 0, 2).codepoint, 0u);
    ASSERT_EQ(cell(t, 0, 4).codepoint, (uint32_t)'b');
    ASSERT_TRUE(pair_at(t, 0, 5, 0x4E2Du));
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

int test_wide_ich_pushes_pair_off(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    feed(t, "a" ZHONG "b" ACUTE ZHONG);
    ASSERT_EQ(marks_at(srow(t, 0), 3), 1);
    feed(t, "\x1b[1;1H\x1b[5@");
    ASSERT_EQ(cell(t, 0, 8).codepoint, (uint32_t)'b');
    ASSERT_EQ(marks_at(srow(t, 0), 8), 1);
    ASSERT_EQ(marks_at(srow(t, 0), 3), 0);
    ASSERT_EQ(cell(t, 0, 9).codepoint, 0u);
    ASSERT_TRUE(pair_at(t, 0, 6, 0x4E2Du));
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

int test_wide_dch_on_continuation(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    feed(t, "a" ZHONG "b" ACUTE ZHONG);
    feed(t, "\x1b[1;3H\x1b[1P");
    ASSERT_EQ(cell(t, 0, 1).codepoint, 0u);
    ASSERT_EQ(cell(t, 0, 2).codepoint, (uint32_t)'b');
    ASSERT_EQ(marks_at(srow(t, 0), 2), 1);
    ASSERT_EQ(marks_at(srow(t, 0), 3), 0);
    ASSERT_TRUE(pair_at(t, 0, 3, 0x4E2Du));
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}

int test_wide_erase_clears_marks(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    feed(t, "e" ACUTE);
    ASSERT_EQ(marks_at(srow(t, 0), 0), 1);
    feed(t, "\x1b[1;1H\x1b[1X");
    ASSERT_EQ(marks_at(srow(t, 0), 0), 0);
    ASSERT_NULL(srow(t, 0)->marks);
    term_free(t);
    TEST_END();
}

int test_wide_ich_dch_clear_wide_pad(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    feed(t, "abc");
    srow(t, 0)->wide_pad = true;
    feed(t, "\x1b[1;1H\x1b[1@");
    ASSERT_TRUE(!srow(t, 0)->wide_pad);
    srow(t, 0)->wide_pad = true;
    feed(t, "\x1b[1P");
    ASSERT_TRUE(!srow(t, 0)->wide_pad);
    term_free(t);
    TEST_END();
}

int test_wide_erase_pending_wrap_after_pair(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 10);
    feed(t, "aaaaaaaa" ZHONG);
    ASSERT_EQ(t->cursor.col, 10);
    feed(t, "\x1b[0K");
    ASSERT_EQ(cell(t, 0, 8).codepoint, 0u);
    ASSERT_EQ(cell(t, 0, 9).codepoint, 0u);
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);

    t = term_init(5, 10, 10);
    feed(t, "aaaaaaaa" ZHONG "\x1b[1X");
    ASSERT_TRUE(pair_at(t, 0, 8, 0x4E2Du));
    feed(t, "\x1b[1P");
    ASSERT_TRUE(pair_at(t, 0, 8, 0x4E2Du));
    ASSERT_TRUE(term_check_pairs(t));
    term_free(t);
    TEST_END();
}
