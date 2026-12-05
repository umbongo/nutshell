/* tests/test_term_wide.c -- the cell model of src/term/term_wide.c: the mark
 * store, the pair repair and the pair queries (docs/superpowers/specs/
 * 2026-12-05-wide-characters-design.md sections 6.1 and 6.2). Native. */

#include "test_framework.h"
#include "term.h"
#include "term_wide.h"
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
    ASSERT_EQ(row->cells[3].attr.fg_index, 7);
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
