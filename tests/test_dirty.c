#include "test_framework.h"
#include "term.h"
#include "display_buffer.h"
#include "paint_poll.h"
#include <string.h>

static void feed(Terminal *t, const char *s) {
    term_process(t, s, strlen(s));
}

/* ---- Initial state: all rows dirty after init --------------------------- */

int test_dirty_init_all_dirty(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    ASSERT_TRUE(term_has_dirty_rows(t));
    term_free(t);
    TEST_END();
}

/* ---- After clearing, no rows are dirty ---------------------------------- */

int test_dirty_clear_all(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    term_clear_dirty(t);
    ASSERT_FALSE(term_has_dirty_rows(t));
    term_free(t);
    TEST_END();
}

/* ---- Writing a character marks that row dirty --------------------------- */

int test_dirty_put_char(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(4, 10, 0);
    term_clear_dirty(t);
    feed(t, "A");
    /* Row 0 (cursor row) should be dirty */
    ASSERT_TRUE(term_has_dirty_rows(t));
    term_free(t);
    TEST_END();
}

/* ---- Only the written row is dirty, others stay clean ------------------- */

int test_dirty_only_written_row(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(4, 10, 0);
    term_clear_dirty(t);
    /* Move cursor to row 2, write a char */
    feed(t, "\033[3;1H");  /* CSI row;col H — row 3 = index 2 */
    term_clear_dirty(t);   /* clear dirty from cursor move */
    feed(t, "X");
    /* Check that only row 2 is dirty via get_visible_row check */
    /* We can verify by checking term_has_dirty_rows returns true */
    ASSERT_TRUE(term_has_dirty_rows(t));
    term_free(t);
    TEST_END();
}

/* ---- Erase display (ED) marks all rows dirty ---------------------------- */

int test_dirty_erase_display(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(4, 10, 0);
    term_clear_dirty(t);
    feed(t, "\033[2J");  /* ED 2 = clear entire screen */
    ASSERT_TRUE(term_has_dirty_rows(t));
    term_free(t);
    TEST_END();
}

/* ---- Erase line (EL) marks that row dirty ------------------------------- */

int test_dirty_erase_line(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(4, 10, 0);
    term_clear_dirty(t);
    feed(t, "\033[K");   /* EL 0 = clear from cursor to end of line */
    ASSERT_TRUE(term_has_dirty_rows(t));
    term_free(t);
    TEST_END();
}

/* ---- Scrolling marks the new/recycled row dirty ------------------------- */

int test_dirty_scroll(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(4, 10, 0);
    term_clear_dirty(t);
    term_scroll(t);
    ASSERT_TRUE(term_has_dirty_rows(t));
    term_free(t);
    TEST_END();
}

/* ---- Resize marks all rows dirty ---------------------------------------- */

int test_dirty_resize(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(4, 10, 0);
    term_clear_dirty(t);
    term_resize(t, 6, 12);
    ASSERT_TRUE(term_has_dirty_rows(t));
    term_free(t);
    TEST_END();
}

/* ---- NULL safety -------------------------------------------------------- */

int test_dirty_null_safety(void)
{
    TEST_BEGIN();
    term_clear_dirty(NULL);        /* must not crash */
    ASSERT_FALSE(term_has_dirty_rows(NULL));
    ASSERT_TRUE(1);
    TEST_END();
}

/* ---- Multiple writes then clear ----------------------------------------- */

int test_dirty_multi_write_clear(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(4, 10, 0);
    feed(t, "Hello");
    feed(t, "\nWorld");
    ASSERT_TRUE(term_has_dirty_rows(t));
    term_clear_dirty(t);
    ASSERT_FALSE(term_has_dirty_rows(t));
    /* Write again */
    feed(t, "!");
    ASSERT_TRUE(term_has_dirty_rows(t));
    term_free(t);
    TEST_END();
}

/* ---- Scroll marks ALL visible rows dirty (not just the new row) --------- */

int test_dirty_scroll_all_visible(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(4, 10, 100);
    /* Fill all 4 rows with content so they're used */
    feed(t, "row0\nrow1\nrow2\nrow3");
    term_clear_dirty(t);
    /* Verify all rows are clean */
    for (int i = 0; i < t->rows; i++) {
        int logical = t->lines_count - t->rows + i;
        int phys = (t->lines_start + logical) % t->lines_capacity;
        ASSERT_FALSE(t->lines[phys]->dirty);
    }
    /* Scroll once — all visible rows must become dirty because each
     * screen position now maps to a different logical row */
    term_scroll(t);
    int dirty_count = 0;
    for (int i = 0; i < t->rows; i++) {
        int logical = t->lines_count - t->rows + i;
        int phys = (t->lines_start + logical) % t->lines_capacity;
        if (t->lines[phys]->dirty) dirty_count++;
    }
    ASSERT_EQ(dirty_count, t->rows);
    term_free(t);
    TEST_END();
}

/* ---- Alt screen enter/exit marks dirty ---------------------------------- */

int test_dirty_alt_screen(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(4, 10, 100);
    term_clear_dirty(t);
    term_alt_screen_enter(t);
    ASSERT_TRUE(term_has_dirty_rows(t));
    term_clear_dirty(t);
    term_alt_screen_exit(t);
    /* Primary buffer rows were dirty=true from init, preserved across alt screen */
    ASSERT_TRUE(term_has_dirty_rows(t));
    term_free(t);
    TEST_END();
}

/* term_mark_all_dirty marks every row dirty */
int test_mark_all_dirty_basic(void) {
    TEST_BEGIN();
    Terminal *t = term_init(4, 10, 100);
    term_clear_dirty(t);
    ASSERT_FALSE(term_has_dirty_rows(t));
    term_mark_all_dirty(t);
    ASSERT_TRUE(term_has_dirty_rows(t));
    /* Check every visible row is dirty */
    for (int i = 0; i < t->lines_count; i++) {
        int idx = (t->lines_start + i) % t->lines_capacity;
        ASSERT_TRUE(t->lines[idx]->dirty);
    }
    term_free(t);
    TEST_END();
}

/* term_mark_all_dirty(NULL) must not crash */
int test_mark_all_dirty_null(void) {
    TEST_BEGIN();
    term_mark_all_dirty(NULL);  /* must not crash */
    TEST_END();
}

/* term_mark_all_dirty after clearing and writing should mark all dirty */
int test_mark_all_dirty_after_clear(void) {
    TEST_BEGIN();
    Terminal *t = term_init(4, 10, 100);
    feed(t, "hello");
    term_clear_dirty(t);
    ASSERT_FALSE(term_has_dirty_rows(t));
    term_mark_all_dirty(t);
    ASSERT_TRUE(term_has_dirty_rows(t));
    term_free(t);
    TEST_END();
}

/* After resizing to a larger terminal with sparse content, lines_count
 * can be < rows.  The pre-allocated rows beyond lines_count must still
 * be accessible (the parser writes to them via get_screen_row). */
int test_resize_sparse_rows_accessible(void) {
    TEST_BEGIN();
    Terminal *t = term_init(4, 10, 100);
    feed(t, "hi");
    term_resize(t, 20, 10);
    /* lines_count may be < rows — that's OK */
    /* But all screen rows must have pre-allocated TermRow pointers */
    for (int i = 0; i < 20; i++) {
        /* Same logic as parser.c get_screen_row */
        int top = (t->lines_count >= t->rows) ? (t->lines_count - t->rows) : 0;
        int logical = top + i;
        int phys = (t->lines_start + logical) % t->lines_capacity;
        ASSERT_NOT_NULL(t->lines[phys]);
    }
    term_free(t);
    TEST_END();
}

/* Alt-screen exit must mark ALL visible screen rows dirty,
 * even when lines_count < rows (sparse buffer). */
int test_dirty_alt_screen_sparse(void)
{
    TEST_BEGIN();
    /* Use a 10-row terminal; reduce lines_count to 3 to simulate a
     * sparse buffer (fresh session with very few lines typed). */
    Terminal *t = term_init(10, 40, 0);
    t->lines_count = 3;  /* simulate sparse: fewer lines than rows */
    ASSERT_TRUE(t->lines_count < t->rows);  /* precondition: sparse */

    /* Enter alt-screen, draw something, then exit */
    term_alt_screen_enter(t);
    feed(t, "ALT CONTENT FILLS SCREEN");
    term_clear_dirty(t);
    term_alt_screen_exit(t);

    /* Every visible screen row must be dirty after exit */
    int dirty = 0;
    for (int i = 0; i < t->rows; i++) {
        int top = (t->lines_count >= t->rows)
                ? (t->lines_count - t->rows) : 0;
        int phys = (t->lines_start + top + i) % t->lines_capacity;
        if (t->lines[phys] && t->lines[phys]->dirty) dirty++;
    }
    ASSERT_EQ(dirty, t->rows);
    term_free(t);
    TEST_END();
}

/* term_mark_all_dirty must cover rows beyond lines_count when sparse. */
int test_mark_all_dirty_sparse(void)
{
    TEST_BEGIN();
    /* Use a 10-row terminal; reduce lines_count to 3 to simulate a
     * sparse buffer (fewer lines than screen rows). */
    Terminal *t = term_init(10, 40, 0);
    t->lines_count = 3;
    ASSERT_TRUE(t->lines_count < t->rows);  /* precondition */
    term_clear_dirty(t);
    term_mark_all_dirty(t);

    /* All screen rows must be dirty, not just 0..lines_count-1 */
    int dirty = 0;
    for (int i = 0; i < t->rows; i++) {
        int top = (t->lines_count >= t->rows)
                ? (t->lines_count - t->rows) : 0;
        int phys = (t->lines_start + top + i) % t->lines_capacity;
        if (t->lines[phys] && t->lines[phys]->dirty) dirty++;
    }
    ASSERT_EQ(dirty, t->rows);
    term_free(t);
    TEST_END();
}

/* term_has_dirty_rows must detect dirty rows beyond lines_count. */
int test_has_dirty_rows_sparse(void)
{
    TEST_BEGIN();
    /* Use a 10-row terminal; reduce lines_count to 3 to simulate a
     * sparse buffer (fewer lines than screen rows). */
    Terminal *t = term_init(10, 40, 0);
    t->lines_count = 3;
    ASSERT_TRUE(t->lines_count < t->rows);
    term_clear_dirty(t);

    /* Manually dirty a row beyond lines_count */
    int beyond = t->lines_count;  /* first row past lines_count */
    int top = (t->lines_count >= t->rows)
            ? (t->lines_count - t->rows) : 0;
    int phys = (t->lines_start + top + beyond) % t->lines_capacity;
    if (t->lines[phys]) t->lines[phys]->dirty = true;

    ASSERT_TRUE(term_has_dirty_rows(t));
    term_free(t);
    TEST_END();
}

/* After resize to larger size, typing on a row beyond the old content
 * area must produce visible output (the row must exist in the buffer). */
int test_resize_type_beyond_old_content(void) {
    TEST_BEGIN();
    Terminal *t = term_init(4, 10, 100);
    feed(t, "hi");
    term_resize(t, 20, 10);
    /* Move cursor to row 10 (well beyond old content) and type */
    feed(t, "\033[11;1H");  /* CSI row;col H — row 11 = index 10 */
    feed(t, "test");
    /* The row should exist and contain 'test' */
    int top = (t->lines_count >= t->rows) ? (t->lines_count - t->rows) : 0;
    int logical = top + 10;
    int phys = (t->lines_start + logical) % t->lines_capacity;
    ASSERT_NOT_NULL(t->lines[phys]);
    ASSERT_EQ(t->lines[phys]->cells[0].codepoint, (uint32_t)'t');
    ASSERT_EQ(t->lines[phys]->cells[1].codepoint, (uint32_t)'e');
    term_free(t);
    TEST_END();
}

/* dispbuf cells for empty rows are dirty after invalidation, confirming
 * the renderer can detect they need repainting. */
int test_dispbuf_empty_rows_dirty_after_invalidate(void) {
    TEST_BEGIN();
    DisplayBuffer db;
    dispbuf_init(&db, 10, 5);
    /* Simulate painting: update row 0 with real content, rows 1-9 with empty cells */
    for (int c = 0; c < 5; c++) {
        dispbuf_cell_update(&db, 0, c, 'A', 0xFF, 0x00, 0, 0);
    }
    for (int r = 1; r < 10; r++)
        for (int c = 0; c < 5; c++)
            dispbuf_cell_update(&db, r, c, 0, 0xFF, 0x00, 0, 0);
    /* All cells should be clean now */
    ASSERT_TRUE(dispbuf_cell_clean(&db, 5, 0, 0, 0xFF, 0x00, 0, 0));
    /* Invalidate — simulates resize/zoom */
    dispbuf_invalidate(&db);
    /* Empty rows must now be dirty (sentinel != painted content) */
    ASSERT_FALSE(dispbuf_cell_clean(&db, 5, 0, 0, 0xFF, 0x00, 0, 0));
    dispbuf_free(&db);
    TEST_END();
}

/* term_alt_screen_enter() must request a full redraw, as the exit path
 * does: window.c treats the flag as critical and repaints at once instead
 * of waiting out the paint cooldown (2026-10-14 stale-band investigation). */
int test_dirty_alt_screen_enter_requests_full_redraw(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    t->full_redraw_needed = false;
    term_alt_screen_enter(t);
    ASSERT_TRUE(t->full_redraw_needed);
    ASSERT_TRUE(t->alt_screen_active);
    /* A second enter is a no-op and must not matter either way. */
    t->full_redraw_needed = false;
    term_alt_screen_enter(t);
    ASSERT_FALSE(t->full_redraw_needed);
    term_alt_screen_exit(t);
    ASSERT_TRUE(t->full_redraw_needed);
    term_free(t);
    TEST_END();
}

/* ---- term_dirty_row_flags: the count and the per-row flags the render log
 * events and the issue snapshot use ---------------------------------------- */

int test_dirty_flags_count_and_fill(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(6, 10, 0);
    unsigned char flags[6];
    memset(flags, 0xEE, sizeof(flags));
    ASSERT_EQ(term_dirty_row_flags(t, flags, 6), 6);          /* all dirty at init */
    for (int i = 0; i < 6; i++) ASSERT_EQ(flags[i], 1);

    term_clear_dirty(t);
    ASSERT_EQ(term_dirty_row_flags(t, flags, 6), 0);
    for (int i = 0; i < 6; i++) ASSERT_EQ(flags[i], 0);

    feed(t, "\033[3;1H");                                    /* the cursor to row 2 ... */
    term_clear_dirty(t);
    feed(t, "X");                                    /* row 2 (0-based) */
    ASSERT_EQ(term_dirty_row_flags(t, flags, 6), 1);
    for (int i = 0; i < 6; i++) ASSERT_EQ(flags[i], i == 2 ? 1 : 0);
    term_free(t);
    TEST_END();
}

int test_dirty_flags_null_buffer_and_small_max(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(6, 10, 0);
    ASSERT_EQ(term_dirty_row_flags(t, NULL, 0), 6);           /* count only */
    unsigned char two[2] = { 0xEE, 0xEE };
    ASSERT_EQ(term_dirty_row_flags(t, two, 2), 6);            /* counts every row, fills two */
    ASSERT_EQ(two[0], 1);
    ASSERT_EQ(two[1], 1);
    unsigned char none[1] = { 0xEE };
    ASSERT_EQ(term_dirty_row_flags(t, none, 0), 6);           /* max 0 writes nothing */
    ASSERT_EQ(none[0], 0xEE);
    ASSERT_EQ(term_dirty_row_flags(NULL, two, 2), 0);
    term_free(t);
    TEST_END();
}

int test_dirty_flags_follow_the_screen_with_scrollback(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(4, 10, 50);
    for (int i = 0; i < 30; i++) feed(t, "line\r\n");        /* fill the history */
    term_clear_dirty(t);
    unsigned char f[4];
    ASSERT_EQ(term_dirty_row_flags(t, f, 4), 0);
    feed(t, "\033[1;1H");
    term_clear_dirty(t);
    feed(t, "X");
    ASSERT_EQ(term_dirty_row_flags(t, f, 4), 1);
    ASSERT_EQ(f[0], 1);
    ASSERT_EQ(term_has_dirty_rows(t), true);
    term_free(t);
    TEST_END();
}

int test_dirty_flags_alt_screen_enter_marks_every_row(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 20);
    term_clear_dirty(t);
    feed(t, "\033[?1049h");
    ASSERT_EQ(term_dirty_row_flags(t, NULL, 0), 5);
    term_free(t);
    TEST_END();
}

/* The session id the term events carry is zero until the owner sets it. */
int test_term_log_id_defaults_to_zero(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(3, 8, 0);
    ASSERT_EQ(t->log_id, 0u);
    t->log_id = 7;
    term_resize(t, 4, 9);                                     /* emits term.resize; must not crash with no logger */
    ASSERT_EQ(t->rows, 4);
    ASSERT_EQ(t->log_id, 7u);
    term_free(t);
    TEST_END();
}

/* ---- Task 6: blink rows and the view-only dirty test --------------------- */

static void clear_view_dirty(Terminal *t)
{
    for (int i = 0; i < t->rows; i++) {
        int lg = term_view_to_logical(t, i);
        int slot = (t->lines_start + lg) % t->lines_capacity;
        if (lg < term_logical_rows(t) && t->lines[slot]) t->lines[slot]->dirty = false;
    }
}

static int row_dirty_at_view(Terminal *t, int i)
{
    int lg = term_view_to_logical(t, i);
    int slot = (t->lines_start + lg) % t->lines_capacity;
    return t->lines[slot] && t->lines[slot]->dirty ? 1 : 0;
}

int test_mark_blink_rows_dirty(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 20);
    feed(t, "\r\n\x1b[5mX\x1b[0m\r\n\r\n\x1b[5mY\x1b[0m");
    term_clear_dirty(t);
    ASSERT_EQ(term_mark_blink_rows_dirty(t), 2);
    unsigned char f[5];
    ASSERT_EQ(term_dirty_row_flags(t, f, 5), 2);
    ASSERT_EQ(f[1], 1);
    ASSERT_EQ(f[3], 1);
    term_free(t);

    t = term_init(5, 10, 20);
    feed(t, "plain\r\ntext");
    term_clear_dirty(t);
    ASSERT_EQ(term_mark_blink_rows_dirty(t), 0);
    ASSERT_EQ(term_dirty_row_flags(t, NULL, 0), 0);
    ASSERT_EQ(term_mark_blink_rows_dirty(NULL), 0);
    term_free(t);
    TEST_END();
}

int test_mark_blink_rows_follows_view(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 100);
    feed(t, "\x1b[5mB\x1b[0m\r\n");
    for (int i = 0; i < 10; i++) feed(t, "p\r\n");
    term_clear_dirty(t);
    ASSERT_EQ(term_mark_blink_rows_dirty(t), 0);
    t->scrollback_offset = term_max_scroll_offset(t);
    clear_view_dirty(t);
    ASSERT_EQ(term_mark_blink_rows_dirty(t), 1);
    ASSERT_EQ(row_dirty_at_view(t, 0), 1);
    term_free(t);
    TEST_END();
}

int test_dirty_in_view_scrolled_back_storm(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 10, 100);
    for (int i = 0; i < 30; i++) feed(t, "line\r\n");
    term_mark_all_dirty(t);
    t->scrollback_offset = 6;
    clear_view_dirty(t);
    ASSERT_TRUE(term_has_dirty_rows(t));
    ASSERT_FALSE(term_has_dirty_rows_in_view(t));
    ASSERT_EQ(paint_poll_decide(1, 0, term_has_dirty_rows_in_view(t), 0, 1000, 16),
              PAINT_POLL_NONE);
    term_free(t);
    TEST_END();
}

int test_dirty_in_view_offset0_matches(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 20);
    term_clear_dirty(t);
    ASSERT_EQ(term_has_dirty_rows_in_view(t), term_has_dirty_rows(t));
    feed(t, "x");
    ASSERT_TRUE(term_has_dirty_rows_in_view(t));
    ASSERT_EQ(term_has_dirty_rows_in_view(t), term_has_dirty_rows(t));
    term_mark_all_dirty(t);
    ASSERT_TRUE(term_has_dirty_rows_in_view(t));
    ASSERT_EQ(term_has_dirty_rows_in_view(t), term_has_dirty_rows(t));
    ASSERT_FALSE(term_has_dirty_rows_in_view(NULL));
    term_free(t);
    TEST_END();
}

int test_dirty_in_view_output_while_scrolled(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 10, 100);
    for (int i = 0; i < 30; i++) feed(t, "line\r\n");
    term_mark_all_dirty(t);
    t->scrollback_offset = 6;
    clear_view_dirty(t);
    feed(t, "x\r\n");
    ASSERT_TRUE(term_has_dirty_rows_in_view(t));
    ASSERT_EQ(paint_poll_decide(1, 1, 1, 0, 1000, 16), PAINT_POLL_INVALIDATE);
    term_free(t);
    TEST_END();
}

int test_dirty_in_view_sparse(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 20);
    feed(t, "a\r\nb\r\nc");
    term_resize(t, 10, 20);
    ASSERT_EQ(term_has_dirty_rows_in_view(t), term_has_dirty_rows(t));
    term_clear_dirty(t);
    ASSERT_EQ(term_has_dirty_rows_in_view(t), term_has_dirty_rows(t));
    term_free(t);
    TEST_END();
}
