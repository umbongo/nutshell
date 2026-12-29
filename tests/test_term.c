#include "test_framework.h"
#include "term.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "edit_scroll.h"
#include "selection.h"

// Helper to get a cell from the screen (0-based row/col)
static TermCell get_cell(Terminal *term, int row, int col) {
    // Re-implement logic from parser.c for testing
    int top_logical = (term->lines_count >= term->rows) ? (term->lines_count - term->rows) : 0;
    int logical_idx = top_logical + row;
    int physical_idx = (term->lines_start + logical_idx) % term->lines_capacity;
    return term->lines[physical_idx]->cells[col];
}

int test_term_buffer(void) {
    TEST_BEGIN();
    
    // Init with 24 rows, 80 cols, 5 lines of scrollback
    Terminal *term = term_init(24, 80, 5);
    ASSERT_TRUE(term != NULL);
    ASSERT_EQ(term->rows, 24);
    ASSERT_EQ(term->lines_capacity, 29); // 24 + 5
    ASSERT_EQ(term->lines_count, 24);    // Initial screen
    ASSERT_EQ(term->lines_start, 0);
    
    // Scroll 10 times.
    // First 5 scrolls fill the scrollback buffer (count goes 24 -> 29).
    // Next 5 scrolls recycle lines (start moves 0 -> 5).
    for (int i = 0; i < 10; i++) {
        term_scroll(term);
    }
    
    ASSERT_EQ(term->lines_count, 29); // Capped at capacity
    ASSERT_EQ(term->lines_start, 5);  // Shifted by 5 (10 total - 5 capacity fill)
    
    term_free(term);
    
    TEST_END();
}

int test_term_parser(void) {
    TEST_BEGIN();
    
    Terminal *term = term_init(24, 80, 100);
    
    // 1. Basic text
    term_process(term, "Hello", 5);
    ASSERT_EQ(term->cursor.col, 5);
    ASSERT_EQ(get_cell(term, 0, 0).codepoint, 'H');
    ASSERT_EQ(get_cell(term, 0, 4).codepoint, 'o');
    
    // 2. Newline
    term_process(term, "\r\n", 2);
    ASSERT_EQ(term->cursor.row, 1);
    ASSERT_EQ(term->cursor.col, 0);
    
    // 3. Colors (Red FG)
    term_process(term, "\x1B[31mRed", 8);
    TermCell c = get_cell(term, 1, 0);
    ASSERT_EQ(c.codepoint, 'R');
    ASSERT_EQ(c.attr.fg, 0xCC3333); // Red from palette (index 1)
    
    // 4. Cursor Movement (Up 1)
    term_process(term, "\x1B[A", 3);
    ASSERT_EQ(term->cursor.row, 0);
    
    // 5. Cursor Position (Row 5, Col 10) -> 1-based args
    term_process(term, "\x1B[5;10H", 7);
    ASSERT_EQ(term->cursor.row, 4); // 0-based
    ASSERT_EQ(term->cursor.col, 9); // 0-based
    
    // 6. Erase Display (Clear Screen)
    // VT100/xterm: ESC[2J clears screen but does NOT move cursor.
    // Cursor stays at row=4,col=9 (from step 5's ESC[5;10H).
    term_process(term, "\x1B[2J", 4);
    ASSERT_EQ(get_cell(term, 0, 0).codepoint, 0); // Cleared
    ASSERT_EQ(term->cursor.row, 4); // Cursor unchanged (was at row 4 from step 5)
    ASSERT_EQ(term->cursor.col, 9); // Cursor unchanged (was at col 9 from step 5)

    // 7. Split Escape Sequence — move cursor home first so the 'G' lands at (0,0)
    term_process(term, "\x1B[H", 3); // ESC[H = cursor home
    term_process(term, "\x1B[3", 3);
    term_process(term, "2mGreen", 7);
    TermCell c2 = get_cell(term, 0, 0); // 'G'
    ASSERT_EQ(c2.codepoint, 'G');
    ASSERT_EQ(c2.attr.fg, 0x4CB84C); // Green (32)

    // 8. Tab Character
    term->cursor.col = 0;
    term_process(term, "\t", 1);
    ASSERT_EQ(term->cursor.col, 8);
    term_process(term, "\t", 1);
    ASSERT_EQ(term->cursor.col, 16);

    // 9. Erase Line (BCE check)
    // Set BG to Red (41)
    term_process(term, "\x1B[41m", 5);
    // Erase Line
    term_process(term, "\x1B[2K", 4);
    // Check cell has Red BG
    TermCell bce_cell = get_cell(term, term->cursor.row, 0);
    ASSERT_EQ(bce_cell.attr.bg, 0xCC3333);

    term_free(term);

    // 10. Scrolling Test
    Terminal *t2 = term_init(3, 10, 2);
    // Write 1, 2, 3
    term_process(t2, "1\r\n2\r\n3", 7);
    // Screen:
    // 1
    // 2
    // 3 (cursor here)
    ASSERT_EQ(get_cell(t2, 0, 0).codepoint, '1');
    ASSERT_EQ(get_cell(t2, 2, 0).codepoint, '3');
    
    // Write 4 -> Scroll
    term_process(t2, "\r\n4", 3);
    // Screen:
    // 2
    // 3
    // 4
    ASSERT_EQ(get_cell(t2, 0, 0).codepoint, '2');
    ASSERT_EQ(get_cell(t2, 2, 0).codepoint, '4');

    // Write 5 -> Scroll
    term_process(t2, "\r\n5", 3);
    ASSERT_EQ(get_cell(t2, 0, 0).codepoint, '3');
    ASSERT_EQ(get_cell(t2, 2, 0).codepoint, '5');

    term_free(t2);

    TEST_END();
}

int test_term_cursor_moves(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    
    // Move to 10, 10
    term_process(t, "\x1B[11;11H", 8);
    ASSERT_EQ(t->cursor.row, 10);
    ASSERT_EQ(t->cursor.col, 10);
    
    // Up 2 (A)
    term_process(t, "\x1B[2A", 4);
    ASSERT_EQ(t->cursor.row, 8);
    
    // Down 1 (B)
    term_process(t, "\x1B[B", 3);
    ASSERT_EQ(t->cursor.row, 9);
    
    // Right 2 (C)
    term_process(t, "\x1B[2C", 4);
    ASSERT_EQ(t->cursor.col, 12);
    
    // Left 1 (D)
    term_process(t, "\x1B[D", 3);
    ASSERT_EQ(t->cursor.col, 11);
    
    // Next Line (E) - down and to col 0
    term_process(t, "\x1B[E", 3);
    ASSERT_EQ(t->cursor.row, 10);
    ASSERT_EQ(t->cursor.col, 0);
    
    // Prev Line (F) - up and to col 0
    term_process(t, "\x1B[F", 3);
    ASSERT_EQ(t->cursor.row, 9);
    ASSERT_EQ(t->cursor.col, 0);
    
    // End (4~) - to end of line (79)
    term_process(t, "\x1B[4~", 4);
    ASSERT_EQ(t->cursor.col, 79);
    
    term_free(t);
    TEST_END();
}

int test_term_extended_moves(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    
    // CHA (G) - Absolute column 5
    term_process(t, "\x1B[5G", 4);
    ASSERT_EQ(t->cursor.col, 4); 

    // VPA (d) - Absolute row 3
    term_process(t, "\x1B[3d", 4);
    ASSERT_EQ(t->cursor.row, 2); 
    
    term_free(t);
    TEST_END();
}

// CBT (CSI Z): back to the previous 8-column tab stop, Ps times.
static int cbt_col(const char *setup, const char *seq, int *row_out) {
    Terminal *t = term_init(24, 80, 100);
    term_process(t, setup, strlen(setup));
    term_process(t, seq, strlen(seq));
    int col = t->cursor.col;
    if (row_out) *row_out = t->cursor.row;
    term_free(t);
    return col;
}

int test_term_cbt(void) {
    TEST_BEGIN();
    int row = -1;
    ASSERT_EQ(cbt_col("\x1B[1;50H", "\x1B[Z", NULL), 48);
    ASSERT_EQ(cbt_col("\x1B[1;50H", "\x1B[2Z", NULL), 40);
    ASSERT_EQ(cbt_col("\x1B[1;9H", "\x1B[Z", NULL), 0);
    // Already on a stop (col 48): goes to the one before.
    ASSERT_EQ(cbt_col("\x1B[1;49H", "\x1B[Z", NULL), 40);
    // 0 and a missing parameter both mean 1.
    ASSERT_EQ(cbt_col("\x1B[1;50H", "\x1B[0Z", NULL), 48);
    // A large count clamps at column 0.
    ASSERT_EQ(cbt_col("\x1B[1;50H", "\x1B[999Z", NULL), 0);
    // Already at column 0: stays.
    ASSERT_EQ(cbt_col("\x1B[H", "\x1B[Z", NULL), 0);
    // The row never changes.
    ASSERT_EQ(cbt_col("\x1B[6;30H", "\x1B[Z", &row), 24);
    ASSERT_EQ(row, 5);
    TEST_END();
}

int test_term_cbt_nano_sequence(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    const char *seq = "\x1B[2J\x1B[HABCDEFGHIJ\b \b\x1B[Z \x1B[Z";
    term_process(t, seq, strlen(seq));
    ASSERT_EQ(t->cursor.row, 0);
    ASSERT_EQ(t->cursor.col, 8);
    const char *want = "ABCDEFGH";
    for (int c = 0; c < 8; c++)
        ASSERT_EQ((int)get_cell(t, 0, c).codepoint, (int)want[c]);
    uint32_t cp = get_cell(t, 0, 8).codepoint;
    ASSERT_TRUE(cp == ' ' || cp == 0);
    term_free(t);
    TEST_END();
}

int test_term_sgr_flags(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    
    // Bold
    term_process(t, "\x1B[1m", 4);
    ASSERT_EQ(t->current_attr.flags & TERM_ATTR_BOLD, TERM_ATTR_BOLD);
    
    // Underline
    term_process(t, "\x1B[4m", 4);
    ASSERT_EQ(t->current_attr.flags & TERM_ATTR_UNDERLINE, TERM_ATTR_UNDERLINE);
    
    // Reset
    term_process(t, "\x1B[0m", 4);
    ASSERT_EQ(t->current_attr.flags, 0);
    
    term_free(t);
    TEST_END();
}

int test_term_resize_basic(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    
    term_resize(t, 30, 100);
    ASSERT_EQ(t->rows, 30);
    ASSERT_EQ(t->cols, 100);
    
    term_free(t);
    TEST_END();
}

int test_term_resize_reflow(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 100);
    
    // Write "123456789012345" (15 chars)
    // Should wrap:
    // Line 0: "1234567890" (wrapped=false)
    // Line 1: "12345"      (wrapped=true)
    term_process(t, "123456789012345", 15);
    
    ASSERT_EQ(get_cell(t, 0, 0).codepoint, '1');
    ASSERT_EQ(get_cell(t, 0, 9).codepoint, '0');
    ASSERT_EQ(get_cell(t, 1, 0).codepoint, '1');
    ASSERT_EQ(get_cell(t, 1, 4).codepoint, '5');
    
    // Resize to 20 cols. Should unwrap to single line.
    term_resize(t, 5, 20);
    ASSERT_EQ(t->cols, 20);
    ASSERT_EQ(get_cell(t, 0, 0).codepoint, '1');
    ASSERT_EQ(get_cell(t, 0, 14).codepoint, '5');
    // Line 1 should be empty/new (codepoint 0)
    ASSERT_EQ(get_cell(t, 1, 0).codepoint, 0);
    
    // Resize to 5 cols. Should wrap to 3 lines.
    term_resize(t, 5, 5);
    ASSERT_EQ(t->cols, 5);
    ASSERT_EQ(get_cell(t, 0, 4).codepoint, '5');
    ASSERT_EQ(get_cell(t, 1, 0).codepoint, '6');
    ASSERT_EQ(get_cell(t, 2, 0).codepoint, '1');
    
    term_free(t);
    TEST_END();
}

int test_term_resize_cursor_edge(void) {
    TEST_BEGIN();
    Terminal *t = term_init(10, 10, 100);
    
    // Write 10 chars "0123456789". Cursor should be at col 10.
    term_process(t, "0123456789", 10);
    
    ASSERT_EQ(t->cursor.row, 0);
    ASSERT_EQ(t->cursor.col, 10);
    
    // Resize to 20 cols. Cursor should remain at col 10.
    term_resize(t, 10, 20);
    ASSERT_EQ(t->cursor.row, 0);
    ASSERT_EQ(t->cursor.col, 10);
    
    // Resize to 5 cols: "01234" / "56789", and no blank third row. The
    // cursor was exactly at the content's end, so it keeps its pending wrap
    // at col 5 == new cols (resize spec section 2).
    term_resize(t, 10, 5);
    ASSERT_EQ(t->cursor.row, 1);
    ASSERT_EQ(t->cursor.col, 5);
    
    term_free(t);

    // The same narrowing straight from the deferred-wrap column gives the same
    // result: cursor at col 5 == new cols, and still no blank third row.
    t = term_init(10, 10, 100);
    ASSERT_NOT_NULL(t);
    term_process(t, "0123456789", 10);
    ASSERT_EQ(t->cursor.col, 10);
    term_resize(t, 10, 5);
    ASSERT_EQ(t->cursor.row, 1);
    ASSERT_EQ(t->cursor.col, 5);

    term_free(t);
    TEST_END();
}

int test_term_resize_keeps_screen_within_lines_count(void) {
    TEST_BEGIN();
    Terminal *t = term_init(10, 20, 100);
    term_process(t, "hello\r\nworld", 12);

    term_resize(t, 10, 15);
    ASSERT_TRUE(t->lines_count >= t->rows);

    term_resize(t, 6, 15);
    ASSERT_TRUE(t->lines_count >= t->rows);

    term_resize(t, 12, 30);
    ASSERT_TRUE(t->lines_count >= t->rows);

    term_free(t);
    TEST_END();
}

int test_term_resize_then_scroll_does_not_wipe_midscreen(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 20, 100);
    term_process(t, "A\r\nB", 4);
    ASSERT_EQ(t->cursor.row, 1);

    term_resize(t, 5, 10);

    const char *more = "\r\nC\r\nD\r\nE\r\nF\r\nG";
    term_process(t, more, (int)strlen(more));

    ASSERT_EQ(get_cell(t, 0, 0).codepoint, 'C');
    ASSERT_EQ(get_cell(t, 1, 0).codepoint, 'D');
    ASSERT_EQ(get_cell(t, 2, 0).codepoint, 'E');
    ASSERT_EQ(get_cell(t, 3, 0).codepoint, 'F');
    ASSERT_EQ(get_cell(t, 4, 0).codepoint, 'G');
    ASSERT_EQ(t->cursor.row, 4);
    ASSERT_EQ(t->lines_count, 7);

    term_free(t);
    TEST_END();
}

int test_term_double_resize_preserves_cursor_row(void) {
    TEST_BEGIN();
    Terminal *t = term_init(10, 20, 100);
    term_process(t, "line1\r\nline2\r\n", 14);
    ASSERT_EQ(t->cursor.row, 2);
    ASSERT_EQ(t->cursor.col, 0);

    term_resize(t, 10, 15);

    term_process(t, "line3\r\nline4\r\n", 14);
    ASSERT_EQ(t->cursor.row, 4);

    term_resize(t, 10, 12);

    ASSERT_EQ(t->cursor.row, 4);
    ASSERT_EQ(t->cursor.col, 0);
    ASSERT_EQ(get_cell(t, 3, 0).codepoint, 'l');
    ASSERT_EQ(get_cell(t, 3, 4).codepoint, '4');

    term_free(t);
    TEST_END();
}

int test_term_utf8(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);

    // Euro sign €: E2 82 AC
    term_process(t, "\xE2\x82\xAC", 3);

    ASSERT_EQ(get_cell(t, 0, 0).codepoint, 0x20AC);

    term_free(t);
    TEST_END();
}

/* ---- Hardening: UTF-8 decoder corner cases ------------------------------ */

/* Overlong 2-byte encoding of NUL (C0 80): both bytes are individually
 * invalid lead bytes (0xC0/0xC1 never start a valid sequence), so each
 * gets its own replacement character. */
int test_term_utf8_reject_overlong_2byte(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);

    term_process(t, "\xC0\x80" "A", 3);

    ASSERT_EQ(get_cell(t, 0, 0).codepoint, 0xFFFDu);
    ASSERT_EQ(get_cell(t, 0, 1).codepoint, 0xFFFDu);
    ASSERT_EQ(get_cell(t, 0, 2).codepoint, (uint32_t)'A');

    term_free(t);
    TEST_END();
}

/* Overlong 3-byte encoding (E0 80 80 would be U+0000): the lead byte's
 * maximal subpart is itself alone (second byte out of the E0-specific
 * A0-BF range), then each remaining byte is its own stray continuation. */
int test_term_utf8_reject_overlong_3byte(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);

    term_process(t, "\xE0\x80\x80", 3);

    ASSERT_EQ(get_cell(t, 0, 0).codepoint, 0xFFFDu);
    ASSERT_EQ(get_cell(t, 0, 1).codepoint, 0xFFFDu);
    ASSERT_EQ(get_cell(t, 0, 2).codepoint, 0xFFFDu);

    term_free(t);
    TEST_END();
}

/* Classic surrogate-encoding attack: ED A0 80 would encode U+D800 (a UTF-16
 * high surrogate) if the second-byte range weren't restricted to 80-9F for
 * lead byte ED. */
int test_term_utf8_reject_surrogate(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);

    term_process(t, "\xED\xA0\x80" "A", 4);

    ASSERT_EQ(get_cell(t, 0, 0).codepoint, 0xFFFDu);
    ASSERT_EQ(get_cell(t, 0, 1).codepoint, 0xFFFDu);
    ASSERT_EQ(get_cell(t, 0, 2).codepoint, 0xFFFDu);
    ASSERT_EQ(get_cell(t, 0, 3).codepoint, (uint32_t)'A');

    term_free(t);
    TEST_END();
}

/* U+D7FF is the highest codepoint before the surrogate range -- must still
 * decode normally. */
int test_term_utf8_surrogate_boundary_valid(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);

    term_process(t, "\xED\x9F\xBF", 3);

    ASSERT_EQ(get_cell(t, 0, 0).codepoint, 0xD7FFu);

    term_free(t);
    TEST_END();
}

/* U+10FFFF is the highest valid Unicode codepoint -- must still decode. */
int test_term_utf8_max_codepoint_valid(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);

    term_process(t, "\xF4\x8F\xBF\xBF", 4);

    ASSERT_EQ(get_cell(t, 0, 0).codepoint, 0x10FFFFu);

    term_free(t);
    TEST_END();
}

/* One past the maximum: F4 90 80 80 would encode U+110000. The lead byte's
 * maximal subpart is itself alone, then three more stray bytes. */
int test_term_utf8_reject_above_max_codepoint(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);

    term_process(t, "\xF4\x90\x80\x80" "A", 5);

    ASSERT_EQ(get_cell(t, 0, 0).codepoint, 0xFFFDu);
    ASSERT_EQ(get_cell(t, 0, 1).codepoint, 0xFFFDu);
    ASSERT_EQ(get_cell(t, 0, 2).codepoint, 0xFFFDu);
    ASSERT_EQ(get_cell(t, 0, 3).codepoint, 0xFFFDu);
    ASSERT_EQ(get_cell(t, 0, 4).codepoint, (uint32_t)'A');

    term_free(t);
    TEST_END();
}

/* 0xFE and 0xFF never occur in UTF-8. The fuzz target takes them out of the
 * data stream as command bytes (tests/fuzz/fuzz_term.c), so pin what the
 * parser does with them: each is its own replacement character, and a lead
 * byte interrupted by one gets a replacement of its own first. */
int test_term_utf8_reject_fe_ff(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);

    term_process(t, "\xFE" "A", 2);
    ASSERT_EQ(get_cell(t, 0, 0).codepoint, 0xFFFDu);
    ASSERT_EQ(get_cell(t, 0, 1).codepoint, (uint32_t)'A');

    term_process(t, "\r\n\xFF" "B", 4);
    ASSERT_EQ(get_cell(t, 1, 0).codepoint, 0xFFFDu);
    ASSERT_EQ(get_cell(t, 1, 1).codepoint, (uint32_t)'B');

    term_process(t, "\r\n\xE2\xFE" "C", 5);
    ASSERT_EQ(get_cell(t, 2, 0).codepoint, 0xFFFDu);
    ASSERT_EQ(get_cell(t, 2, 1).codepoint, 0xFFFDu);
    ASSERT_EQ(get_cell(t, 2, 2).codepoint, (uint32_t)'C');

    term_free(t);
    TEST_END();
}

/* A 3-byte sequence cut short by an ASCII byte: the two consumed bytes
 * collapse into ONE replacement character (a single maximal subpart), not
 * one per byte -- distinct from the stray-continuation-byte cases above. */
int test_term_utf8_truncated_by_ascii(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);

    term_process(t, "\xE2\x82X", 3);

    ASSERT_EQ(get_cell(t, 0, 0).codepoint, 0xFFFDu);
    ASSERT_EQ(get_cell(t, 0, 1).codepoint, (uint32_t)'X');

    term_free(t);
    TEST_END();
}

/* An unexpected lone continuation byte with no pending sequence at all. */
int test_term_utf8_lone_continuation_byte(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);

    term_process(t, "\x80" "A", 2);

    ASSERT_EQ(get_cell(t, 0, 0).codepoint, 0xFFFDu);
    ASSERT_EQ(get_cell(t, 0, 1).codepoint, (uint32_t)'A');

    term_free(t);
    TEST_END();
}

/* A sequence genuinely truncated at the end of the buffer (more bytes due
 * later) must not emit anything early, and must leave the decoder state
 * pending rather than resetting it. */
int test_term_utf8_incomplete_stays_pending(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);

    term_process(t, "\xE2\x82", 2);

    ASSERT_EQ(t->utf8_remaining, 1);
    ASSERT_EQ(get_cell(t, 0, 0).codepoint, 0u);

    /* Completing it later in a second term_process() call still works. */
    term_process(t, "\xAC", 1);
    ASSERT_EQ(get_cell(t, 0, 0).codepoint, 0x20ACu);

    term_free(t);
    TEST_END();
}

/* Hardening: a pending sequence must not survive an intervening escape
 * sequence. Two bytes of a 3-byte euro sign, then a complete (and
 * otherwise harmless) SGR escape sequence, then the byte that would have
 * completed the euro sign had it not been interrupted. Before the fix this
 * byte (0x80, within the generic 0x80-0xBF continuation range the pending
 * state was left in) silently completed a codepoint built from bytes on
 * both sides of the escape sequence; after the fix the pending sequence is
 * flushed as one replacement character the moment ESC arrives, the escape
 * sequence is handled normally, and the leftover 0x80 is then decoded
 * fresh as its own (stray-continuation) replacement character. */
int test_term_utf8_pending_reset_by_escape_sequence(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);

    term_process(t, "\xE2\x82" "\x1B[31m" "\x80" "X", 9);

    ASSERT_EQ(get_cell(t, 0, 0).codepoint, 0xFFFDu);  /* flushed at ESC */
    ASSERT_EQ(get_cell(t, 0, 1).codepoint, 0xFFFDu);  /* stray 0x80, decoded fresh */
    ASSERT_EQ(get_cell(t, 0, 2).codepoint, (uint32_t)'X');
    ASSERT_EQ(t->utf8_remaining, 0);

    term_free(t);
    TEST_END();
}

/* Same hardening, but the intervening byte is a plain C0 control (LF)
 * rather than the start of an escape sequence -- LF is handled directly in
 * TERM_STATE_NORMAL and never calls term_put_char_utf8() either, so it
 * needs the same flush-before-handling treatment. */
int test_term_utf8_pending_reset_by_control_byte(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);

    term_process(t, "\xE2\x82" "\n", 3);

    ASSERT_EQ(get_cell(t, 0, 0).codepoint, 0xFFFDu);
    ASSERT_EQ(t->cursor.row, 1);   /* LF still advanced the cursor normally */
    ASSERT_EQ(t->utf8_remaining, 0);

    term_free(t);
    TEST_END();
}

int test_term_sgr_bold_off(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);

    term_process(t, "\x1B[1m", 4);
    ASSERT_EQ(t->current_attr.flags & TERM_ATTR_BOLD, TERM_ATTR_BOLD);

    term_process(t, "\x1B[22m", 5);
    ASSERT_EQ(t->current_attr.flags & TERM_ATTR_BOLD, 0);
    ASSERT_EQ(t->current_attr.flags, 0);

    term_free(t);
    TEST_END();
}

int test_term_sgr_underline_off(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);

    term_process(t, "\x1B[4m", 4);
    ASSERT_EQ(t->current_attr.flags & TERM_ATTR_UNDERLINE, TERM_ATTR_UNDERLINE);

    term_process(t, "\x1B[24m", 5);
    ASSERT_EQ(t->current_attr.flags & TERM_ATTR_UNDERLINE, 0);
    ASSERT_EQ(t->current_attr.flags, 0);

    term_free(t);
    TEST_END();
}

int test_term_sgr_blink_off(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);

    term_process(t, "\x1B[5m", 4);
    ASSERT_EQ(t->current_attr.flags & TERM_ATTR_BLINK, TERM_ATTR_BLINK);

    term_process(t, "\x1B[25m", 5);
    ASSERT_EQ(t->current_attr.flags & TERM_ATTR_BLINK, 0);
    ASSERT_EQ(t->current_attr.flags, 0);

    term_free(t);
    TEST_END();
}

int test_term_sgr_reverse_off(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);

    term_process(t, "\x1B[7m", 4);
    ASSERT_EQ(t->current_attr.flags & TERM_ATTR_REVERSE, TERM_ATTR_REVERSE);

    term_process(t, "\x1B[27m", 5);
    ASSERT_EQ(t->current_attr.flags & TERM_ATTR_REVERSE, 0);
    ASSERT_EQ(t->current_attr.flags, 0);

    term_free(t);
    TEST_END();
}

int test_term_sgr_selective_off(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);

    /* Set bold + underline */
    term_process(t, "\x1B[1;4m", 6);
    ASSERT_EQ(t->current_attr.flags & TERM_ATTR_BOLD, TERM_ATTR_BOLD);
    ASSERT_EQ(t->current_attr.flags & TERM_ATTR_UNDERLINE, TERM_ATTR_UNDERLINE);

    /* Turn off bold only — underline should remain */
    term_process(t, "\x1B[22m", 5);
    ASSERT_EQ(t->current_attr.flags & TERM_ATTR_BOLD, 0);
    ASSERT_EQ(t->current_attr.flags & TERM_ATTR_UNDERLINE, TERM_ATTR_UNDERLINE);

    /* Turn off underline — flags should be zero */
    term_process(t, "\x1B[24m", 5);
    ASSERT_EQ(t->current_attr.flags, 0);

    term_free(t);
    TEST_END();
}

int test_term_sgr_reverse_off_man_scenario(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);

    /* Simulate less: reverse on, write text, reverse off, write text */
    term_process(t, "\x1B[7m" "standout" "\x1B[27m" "normal", 23);

    /* 's' at col 0 should have reverse set */
    TermCell s_cell = get_cell(t, 0, 0);
    ASSERT_EQ(s_cell.attr.flags & TERM_ATTR_REVERSE, TERM_ATTR_REVERSE);

    /* 'n' at col 8 should NOT have reverse */
    TermCell n_cell = get_cell(t, 0, 8);
    ASSERT_EQ(n_cell.attr.flags & TERM_ATTR_REVERSE, 0);

    term_free(t);
    TEST_END();
}

int test_term_sgr_reset_after_turnoff(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);

    term_process(t, "\x1B[7m", 4);
    ASSERT_EQ(t->current_attr.flags & TERM_ATTR_REVERSE, TERM_ATTR_REVERSE);

    term_process(t, "\x1B[27m", 5);
    ASSERT_EQ(t->current_attr.flags, 0);

    /* Full reset on already-cleared flags is a no-op */
    term_process(t, "\x1B[0m", 4);
    ASSERT_EQ(t->current_attr.flags, 0);

    term_free(t);
    TEST_END();
}

int test_term_bracketed_paste_enable(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);

    ASSERT_EQ(t->bracketed_paste_mode, false);
    term_process(t, "\x1B[?2004h", 8);
    ASSERT_EQ(t->bracketed_paste_mode, true);

    term_free(t);
    TEST_END();
}

int test_term_bracketed_paste_disable(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);

    term_process(t, "\x1B[?2004h", 8);
    ASSERT_EQ(t->bracketed_paste_mode, true);
    term_process(t, "\x1B[?2004l", 8);
    ASSERT_EQ(t->bracketed_paste_mode, false);

    term_free(t);
    TEST_END();
}

int test_term_bracketed_paste_persists_after_reset(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);

    /* Enable bracketed paste, then send SGR reset — mode should survive */
    term_process(t, "\x1B[?2004h", 8);
    term_process(t, "\x1B[0m", 4);
    ASSERT_EQ(t->bracketed_paste_mode, true);

    term_free(t);
    TEST_END();
}

/* ---- Smart scrolling: term_scroll keeps a scrolled-up view anchored ---- */

/* At the bottom (offset 0) new output must keep following. */
int test_term_scroll_follows_when_at_bottom(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 100);
    ASSERT_EQ(t->scrollback_offset, 0);
    for (int i = 0; i < 20; i++) term_scroll(t);
    ASSERT_EQ(t->scrollback_offset, 0);
    term_free(t);
    TEST_END();
}

/* Scrolled up: each new line pushed in moves the offset by one so the
 * same history lines stay on screen. */
int test_term_scroll_anchors_when_scrolled_up(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 100);
    for (int i = 0; i < 20; i++) term_scroll(t);   /* 20 lines of history */
    t->scrollback_offset = 7;
    term_scroll(t);
    ASSERT_EQ(t->scrollback_offset, 8);
    for (int i = 0; i < 5; i++) term_scroll(t);
    ASSERT_EQ(t->scrollback_offset, 13);
    term_free(t);
    TEST_END();
}

/* The anchor can never point past the oldest line the buffer still holds:
 * clamp to lines_count - rows once history is exhausted. */
int test_term_scroll_anchor_clamps_to_history(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 100);
    for (int i = 0; i < 10; i++) term_scroll(t);   /* lines_count = 15 */
    t->scrollback_offset = 10;                      /* at the very top */
    term_scroll(t);                                 /* lines_count = 16 */
    ASSERT_EQ(t->scrollback_offset, 11);            /* still the top */
    term_free(t);
    TEST_END();
}

/* With the ring buffer full the oldest line is evicted on every scroll,
 * so an anchor at the top stays at max_scrollback rather than growing. */
int test_term_scroll_anchor_clamps_to_max_scrollback(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 8);
    for (int i = 0; i < 30; i++) term_scroll(t);   /* buffer long since full */
    t->scrollback_offset = 8;
    term_scroll(t);
    ASSERT_EQ(t->scrollback_offset, 8);
    term_scroll(t);
    ASSERT_EQ(t->scrollback_offset, 8);
    term_free(t);
    TEST_END();
}

/* A region scroll (scroll region narrower than the screen) never touches
 * scrollback and so must not move the anchor either. */
int test_term_scroll_region_does_not_move_anchor(void) {
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 100);
    for (int i = 0; i < 20; i++) term_scroll(t);
    t->scrollback_offset = 4;
    term_scroll_up(t, 1, 3, 1);
    ASSERT_EQ(t->scrollback_offset, 4);
    term_free(t);
    TEST_END();
}

/* ---- term_at_prompt() / write_seq (prompt-gated command dispatch) ------- */

int test_term_at_prompt_simple_dollar(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    term_process(t, "thomas@tompi:~$ ", 17);
    ASSERT_EQ(term_at_prompt(t), 1);
    term_free(t);
    TEST_END();
}

int test_term_at_prompt_after_command_output(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    term_process(t, "Reading package lists...\r\n", 27);
    ASSERT_EQ(term_at_prompt(t), 0);
    term_free(t);
    TEST_END();
}

int test_term_at_prompt_password_prompt(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    term_process(t, "[sudo] password for thomas: ", 29);
    ASSERT_EQ(term_at_prompt(t), 0);
    term_free(t);
    TEST_END();
}

int test_term_at_prompt_text_typed_after_prompt(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    /* Cursor lands right after "ls" -- the line ends in 's', not a
     * prompt character, even though it started as "$ ". */
    term_process(t, "$ ls", 4);
    ASSERT_EQ(term_at_prompt(t), 0);
    term_free(t);
    TEST_END();
}

int test_term_at_prompt_alt_screen_active(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    term_process(t, "$ ", 2);
    ASSERT_EQ(term_at_prompt(t), 1);
    term_alt_screen_enter(t);
    ASSERT_EQ(term_at_prompt(t), 0);
    term_free(t);
    TEST_END();
}

/* ---- term_at_prompt_ex(): a shell prompt on the alternate screen (tmux) --- */

int test_term_alt_prompt_row_passes(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    term_process(t, "\x1b[?1049h", 8);
    term_process(t, "user@host:~$ ", 13);
    ASSERT_EQ(t->alt_screen_active, 1);
    ASSERT_EQ(term_at_prompt_ex(t, 1), 1);
    ASSERT_EQ(term_at_unambiguous_prompt_ex(t, 1), 1);
    ASSERT_EQ(term_at_continuation_prompt_ex(t, 1), 0);
    ASSERT_EQ(term_at_prompt_ex(t, 0), 0);
    ASSERT_EQ(term_at_unambiguous_prompt_ex(t, 0), 0);
    ASSERT_EQ(term_at_prompt(t), 0);
    term_free(t);
    TEST_END();
}

int test_term_alt_status_bar_row_fails(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    term_process(t, "\x1b[?1049h", 8);
    term_process(t, "$ ", 2);
    term_process(t, "\x1b[1;40H[0] 0:bash", 17);
    term_process(t, "\x1b[1;3H", 6);
    ASSERT_EQ(t->cursor.col, 2);
    ASSERT_EQ(term_at_prompt_ex(t, 1), 0);
    ASSERT_EQ(term_at_unambiguous_prompt_ex(t, 1), 0);
    term_free(t);
    TEST_END();
}

int test_term_alt_split_pane_neighbour_fails(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    term_process(t, "\x1b[?1049h", 8);
    term_process(t, "$ ", 2);
    const char *nb = "\x1b[1;42H\xe2\x94\x82 top - 10:00";
    term_process(t, nb, (int)strlen(nb));
    term_process(t, "\x1b[1;3H", 6);
    ASSERT_EQ(term_at_prompt_ex(t, 1), 0);
    term_free(t);
    TEST_END();
}

int test_term_alt_vim_row_fails(void) {
    TEST_BEGIN();
    const char *rows[] = { "~", "int main(void) {", "-- INSERT --" };
    for (int i = 0; i < 3; i++) {
        Terminal *t = term_init(24, 80, 100);
        term_process(t, "\x1b[?1049h", 8);
        term_process(t, rows[i], (int)strlen(rows[i]));
        ASSERT_EQ(t->alt_screen_active, 1);
        ASSERT_EQ(term_at_prompt_ex(t, 1), 0);
        ASSERT_EQ(term_at_unambiguous_prompt_ex(t, 1), 0);
        term_free(t);
    }
    TEST_END();
}

/* A row ending "<div>" with the cursor at its end and nothing after it passes
 * on the alternate screen. Accepted by spec section 6.1: the row cannot be
 * told from a prompt ending in ">", and the quiet wait plus the unambiguous
 * check bound the risk. */
int test_term_alt_row_ending_angle_bracket_accepted(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    term_process(t, "\x1b[?1049h", 8);
    term_process(t, "<div>", 5);
    ASSERT_EQ(t->alt_screen_active, 1);
    ASSERT_EQ(term_at_prompt_ex(t, 1), 1);
    term_free(t);
    TEST_END();
}

int test_term_main_screen_unchanged(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    term_process(t, "$ ", 2);
    ASSERT_EQ(term_at_prompt_ex(t, 0), 1);
    ASSERT_EQ(term_at_prompt_ex(t, 1), 1);
    ASSERT_EQ(term_at_prompt(t), 1);
    term_free(t);
    TEST_END();
}

int test_term_at_prompt_trailing_content_after_cursor(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    term_process(t, "$ ls", 4);
    /* Move the cursor back into the middle of the row -- "ls" is still
     * sitting on screen after it, so this must not read as a prompt. */
    t->cursor.col = 2;
    ASSERT_EQ(term_at_prompt(t), 0);
    term_free(t);
    TEST_END();
}

/* ---- term_at_continuation_prompt() ----------------------------------- */

/* Windows PowerShell 5.1 under ConPTY, started without -NoLogo: the banner,
 * then a primary prompt wrapped in the cursor hide/show ConPTY emits. */
int test_term_at_prompt_powershell_primary(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    static const char out[] =
        "Windows PowerShell\r\n"
        "Copyright (C) Microsoft Corporation. All rights reserved.\r\n"
        "\r\n"
        "Install the latest PowerShell for new features and improvements! "
        "https://aka.ms/PSWindows\r\n"
        "\r\n"
        "\x1b[?25lPS C:\\Users\\thoma> \x1b[?25h";
    term_process(t, out, sizeof(out) - 1);
    ASSERT_EQ(term_at_prompt(t), 1);
    ASSERT_EQ(term_at_continuation_prompt(t), 0);
    term_free(t);
    TEST_END();
}

/* An unfinished pipeline: PSReadLine moves to a new line and shows ">> ". */
int test_term_at_prompt_powershell_continuation(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    static const char out[] =
        "PS C:\\Users\\thoma> \x1b[93mGet-ChildItem\x1b[0m |\r\n"
        ">> ";
    term_process(t, out, sizeof(out) - 1);
    ASSERT_EQ(term_at_prompt(t), 0);
    ASSERT_EQ(term_at_continuation_prompt(t), 1);
    term_free(t);
    TEST_END();
}

int test_term_at_continuation_prompt_true(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    term_process(t, "printf 'abc'\r\n> ", 16);
    ASSERT_EQ(term_at_continuation_prompt(t), 1);
    term_free(t);
    TEST_END();
}

int test_term_at_continuation_prompt_false(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    term_process(t, "user@host:~$ ", 13);
    ASSERT_EQ(term_at_continuation_prompt(t), 0);
    term_free(t);
    TEST_END();
}

int test_term_at_prompt_dollar_still_positive(void) {
    TEST_BEGIN();
    /* term_at_prompt() is unchanged for an ordinary primary prompt. */
    Terminal *t = term_init(24, 80, 100);
    term_process(t, "$ ", 2);
    ASSERT_EQ(term_at_prompt(t), 1);
    term_free(t);
    TEST_END();
}

int test_term_at_prompt_continuation_negative(void) {
    TEST_BEGIN();
    /* A zsh continuation prompt is not a primary prompt. */
    Terminal *t = term_init(24, 80, 100);
    term_process(t, "dquote> ", 8);
    ASSERT_EQ(term_at_prompt(t), 0);
    term_free(t);
    TEST_END();
}

/* ---- term_at_prompt() in the sparse-buffer state after a resize -------
 *
 * Regression (2026-09-25, from the maintainer's diagnostic log against a
 * real local PowerShell tab, window 29x76): term_at_prompt() stayed false
 * forever after a resize left lines_count < rows -- term_cursor_row_text()
 * (src/term/buffer.c) rejected any cursor row at or past lines_count,
 * even though term_resize()/term_reflow_buffer() pre-allocate, fill and
 * write to every row of the new screen regardless of lines_count. A
 * shrink from a taller terminal reproduces it reliably: term_reflow_buffer()
 * strips a blank buffer down to just the cursor's own row (lines_count =
 * cursor row + 1) whenever the "push content to the bottom" padding does
 * not apply, which it never does on a shrink (it is gated on
 * new_rows > old_rows).
 *
 * Since the term_reflow_buffer() fix that keeps lines_count >= rows, a
 * resize no longer produces this state on its own. These tests therefore
 * force it by hand (t->lines_count = 1 after the resize, as test_dirty.c
 * does) so the consumer-side tolerance of a cursor row at or past
 * lines_count stays pinned. */

int test_term_at_prompt_sparse_after_resize_shrink(void) {
    TEST_BEGIN();
    /* 50 rows, blank, so the whole buffer is the trivial single-line
     * cursor row after reflow -- then shrink to 29x76, the exact
     * dimensions from the diagnostic log. */
    Terminal *t = term_init(50, 76, 3000);
    term_resize(t, 29, 76);
    ASSERT_EQ(t->rows, 29);
    ASSERT_EQ(t->cols, 76);
    /* term_reflow_buffer() now keeps lines_count >= rows, so force the
     * sparse state manually; the consumer tolerance is still worth pinning. */
    t->lines_count = 1;
    ASSERT_TRUE(t->lines_count < t->rows);
    ASSERT_EQ(t->lines_count, 1);

    /* Two lines of ordinary output, then a prompt -- cursor lands on
     * screen row 2, at or past lines_count either way. */
    static const char out[] =
        "line one\r\n"
        "line two\r\n"
        "PS C:\\Users\\thoma> ";
    term_process(t, out, sizeof(out) - 1);
    ASSERT_EQ(t->cursor.row, 2);
    ASSERT_TRUE(t->cursor.row >= t->lines_count);

    ASSERT_EQ(term_at_prompt(t), 1);
    ASSERT_EQ(term_at_unambiguous_prompt(t), 1);
    ASSERT_EQ(term_at_continuation_prompt(t), 0);

    term_free(t);
    TEST_END();
}

/* A second cursor position within the same sparse buffer -- row 1 rather
 * than row 2 -- so the fix is pinned at more than one point past
 * lines_count, not just the specific row the diagnostic log happened to
 * report (cursor row 7 there, out of a differently-sized window). */
int test_term_at_prompt_sparse_after_resize_shrink_row1(void) {
    TEST_BEGIN();
    Terminal *t = term_init(50, 76, 3000);
    term_resize(t, 29, 76);
    /* Forced manually: term_reflow_buffer() keeps lines_count >= rows now. */
    t->lines_count = 1;
    ASSERT_EQ(t->lines_count, 1);

    static const char out[] = "line one\r\nPS C:\\Users\\thoma> ";
    term_process(t, out, sizeof(out) - 1);
    ASSERT_EQ(t->cursor.row, 1);
    ASSERT_TRUE(t->cursor.row >= t->lines_count);

    ASSERT_EQ(term_at_prompt(t), 1);
    ASSERT_EQ(term_at_unambiguous_prompt(t), 1);

    term_free(t);
    TEST_END();
}

/* The plain fresh-terminal case must keep working exactly as before:
 * lines_count == rows, no sparse gap, term_screen_to_phys() alone (no
 * lines_count check) must still agree with shell_prompt_line(). */
int test_term_at_prompt_fresh_terminal_not_sparse(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    ASSERT_EQ(t->lines_count, t->rows);
    term_process(t, "thomas@tompi:~$ ", 17);
    ASSERT_EQ(term_at_prompt(t), 1);
    ASSERT_EQ(term_at_unambiguous_prompt(t), 1);
    term_free(t);
    TEST_END();
}

/* ---- term_at_unambiguous_prompt() (dispatch_line_clear.h no-prefix
 * safety check) ----------------------------------------------------- */

int test_term_at_unambiguous_prompt_bare_powershell(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    static const char out[] = "PS C:\\Users\\thoma> ";
    term_process(t, out, sizeof(out) - 1);
    ASSERT_EQ(term_at_prompt(t), 1);
    ASSERT_EQ(term_at_unambiguous_prompt(t), 1);
    term_free(t);
    TEST_END();
}

int test_term_at_unambiguous_prompt_typed_redirect_negative(void) {
    TEST_BEGIN();
    /* The bug case: the user paused mid-command after typing a trailing
     * '>' redirection -- term_at_prompt() alone reads this row as
     * prompt-shaped, which is exactly the gap term_at_unambiguous_prompt()
     * closes for a no-prefix shell. */
    Terminal *t = term_init(24, 80, 100);
    static const char out[] = "PS C:\\Users\\thoma> ls -la >";
    term_process(t, out, sizeof(out) - 1);
    ASSERT_EQ(term_at_prompt(t), 1);
    ASSERT_EQ(term_at_unambiguous_prompt(t), 0);
    term_free(t);
    TEST_END();
}

int test_term_at_unambiguous_prompt_cmd_bare(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    static const char out[] = "C:\\Users\\thoma>";
    term_process(t, out, sizeof(out) - 1);
    ASSERT_EQ(term_at_unambiguous_prompt(t), 1);
    term_free(t);
    TEST_END();
}

int test_term_at_unambiguous_prompt_bash_bare(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    static const char out[] = "thomas@tompi:~$ ";
    term_process(t, out, sizeof(out) - 1);
    ASSERT_EQ(term_at_unambiguous_prompt(t), 1);
    term_free(t);
    TEST_END();
}

int test_term_at_unambiguous_prompt_trailing_typed_text_negative(void) {
    TEST_BEGIN();
    /* Cursor lands right after "ls" -- not even term_at_prompt() reads
     * this as a prompt, and term_at_unambiguous_prompt() agrees. */
    Terminal *t = term_init(24, 80, 100);
    term_process(t, "$ ls", 4);
    ASSERT_EQ(term_at_unambiguous_prompt(t), 0);
    term_free(t);
    TEST_END();
}

int test_term_at_unambiguous_prompt_alt_screen_active(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    term_process(t, "$ ", 2);
    ASSERT_EQ(term_at_unambiguous_prompt(t), 1);
    term_alt_screen_enter(t);
    ASSERT_EQ(term_at_unambiguous_prompt(t), 0);
    term_free(t);
    TEST_END();
}

/* ---- term_cursor_row_is_windows_prompt() (dispatch_line_clear.h no-
 * prefix-at-a-Windows-prompt override) ------------------------------- */

int test_term_cursor_row_is_windows_prompt_powershell(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    static const char out[] = "PS C:\\Users\\thoma> ";
    term_process(t, out, sizeof(out) - 1);
    ASSERT_EQ(term_cursor_row_is_windows_prompt(t), 1);
    term_free(t);
    TEST_END();
}

int test_term_cursor_row_is_windows_prompt_cmd(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    static const char out[] = "C:\\Users\\thoma>";
    term_process(t, out, sizeof(out) - 1);
    ASSERT_EQ(term_cursor_row_is_windows_prompt(t), 1);
    term_free(t);
    TEST_END();
}

int test_term_cursor_row_is_windows_prompt_bash_negative(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    static const char out[] = "thomas@tompi:~$ ";
    term_process(t, out, sizeof(out) - 1);
    ASSERT_EQ(term_cursor_row_is_windows_prompt(t), 0);
    term_free(t);
    TEST_END();
}

int test_term_cursor_row_is_windows_prompt_alt_screen_active(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    static const char out[] = "C:\\Users\\thoma>";
    term_process(t, out, sizeof(out) - 1);
    ASSERT_EQ(term_cursor_row_is_windows_prompt(t), 1);
    term_alt_screen_enter(t);
    ASSERT_EQ(term_cursor_row_is_windows_prompt(t), 0);
    term_free(t);
    TEST_END();
}

int test_term_write_seq_increments_on_data(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    ASSERT_EQ(t->write_seq, 0);
    term_process(t, "a", 1);
    ASSERT_EQ(t->write_seq, 1);
    term_process(t, "bcd", 3);
    ASSERT_EQ(t->write_seq, 2);
    term_free(t);
    TEST_END();
}

int test_term_write_seq_unchanged_on_zero_len(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    term_process(t, "a", 1);
    unsigned long before = t->write_seq;
    term_process(t, "", 0);
    ASSERT_EQ(t->write_seq, before);
    term_free(t);
    TEST_END();
}

/* Read the first visible screen row the renderer would draw, honouring
 * scrollback_offset the same way renderer.c's get_visible_row() does. */
static void get_top_visible_text(Terminal *t, char *out, int out_len) {
    int top = (t->lines_count >= t->rows)
            ? (t->lines_count - t->rows - t->scrollback_offset)
            : -t->scrollback_offset;
    if (top < 0) top = 0;
    TermRow *row = t->lines[(t->lines_start + top) % t->lines_capacity];
    int n = 0;
    for (int c = 0; c < row->len && n < out_len - 1; c++)
        out[n++] = (char)(row->cells[c].codepoint ? row->cells[c].codepoint : ' ');
    out[n] = '\0';
}

/* Minimise/restore: WM_SIZE(SIZE_MINIMIZED) used to drive the grid to 1x1
 * and back. Whatever the window layer does, the pure reflow round trip
 * through a degenerate geometry must leave a scrolled-back view anchored on
 * the same history line (the smart-scroll contract from term_scroll()). */
int test_term_resize_degenerate_round_trip_keeps_scroll_anchor(void) {
    TEST_BEGIN();
    Terminal *t = term_init(15, 80, 3000);
    char buf[32];
    for (int i = 1; i <= 200; i++) {
        int n = snprintf(buf, sizeof(buf), "%d\r\n", i);
        term_process(t, buf, (size_t)n);
    }
    term_process(t, "thomas@tompi:~$ ", 16);

    /* One PgUp: the same jump window_keys.c makes with scroll_page_up(). */
    t->scrollback_offset = 15;
    char before[96], after[96];
    get_top_visible_text(t, before, sizeof(before));
    ASSERT_STR_EQ(before, "172");

    term_resize(t, 1, 1);
    term_resize(t, 15, 80);

    ASSERT_EQ(t->rows, 15);
    ASSERT_EQ(t->cols, 80);
    ASSERT_EQ(t->scrollback_offset, 15);
    get_top_visible_text(t, after, sizeof(after));
    ASSERT_STR_EQ(after, before);

    term_free(t);
    TEST_END();
}

/* ---- SGR palette index and dim (spec 2026-10-19-light-theme-ansi-contrast-
 * design.md, section 5.2) ------------------------------------------------ */

static TermAttr attr_after(const char *seq)
{
    TermAttr a;
    Terminal *t = term_init(4, 20, 10);
    memset(&a, 0, sizeof(a));
    if (!t) return a;
    term_process(t, seq, strlen(seq));
    a = t->current_attr;
    term_free(t);
    return a;
}

/* 16-colour SGRs keep their palette index beside the RGB they always
 * stored, so the renderer can look the index up in the theme's table. */
int test_term_sgr16_keeps_palette_index(void)
{
    TEST_BEGIN();
    static const struct { const char *seq; int fg; int index; uint32_t rgb; } cases[] = {
        { "\x1b[30m",  1, 0,  0x000000u }, { "\x1b[33m",  1, 3,  0xCCAA33u },
        { "\x1b[37m",  1, 7,  0xC0C0C0u }, { "\x1b[90m",  1, 8,  0x808080u },
        { "\x1b[93m",  1, 11, 0xFFFF55u }, { "\x1b[97m",  1, 15, 0xFFFFFFu },
        { "\x1b[40m",  0, 0,  0x000000u }, { "\x1b[43m",  0, 3,  0xCCAA33u },
        { "\x1b[47m",  0, 7,  0xC0C0C0u }, { "\x1b[100m", 0, 8,  0x808080u },
        { "\x1b[103m", 0, 11, 0xFFFF55u }, { "\x1b[107m", 0, 15, 0xFFFFFFu },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        TermAttr a = attr_after(cases[i].seq);
        if (cases[i].fg) {
            ASSERT_EQ(a.fg_mode, COLOR_ANSI16);
            ASSERT_EQ(a.fg_index, cases[i].index);
            ASSERT_EQ(a.fg, cases[i].rgb);
        } else {
            ASSERT_EQ(a.bg_mode, COLOR_ANSI16);
            ASSERT_EQ(a.bg_index, cases[i].index);
            ASSERT_EQ(a.bg, cases[i].rgb);
        }
    }
    /* A later truecolour SGR switches the mode and leaves the index stale;
     * the mode is what says not to read it. 39/49 reset both. */
    TermAttr a = attr_after("\x1b[93;38;2;1;2;3m");
    ASSERT_EQ(a.fg_mode, COLOR_RGB);
    ASSERT_EQ(a.fg, 0x010203u);
    a = attr_after("\x1b[93;103m\x1b[39;49m");
    ASSERT_EQ(a.fg_mode, COLOR_DEFAULT);
    ASSERT_EQ(a.fg_index, 0);
    ASSERT_EQ(a.bg_mode, COLOR_DEFAULT);
    ASSERT_EQ(a.bg_index, 0);
    TEST_END();
}

/* SGR 2 sets dim; 22 ("normal intensity") clears dim and bold; 0 clears
 * everything. Italic (3) is not recorded. */
int test_term_sgr_dim_set_and_cleared(void)
{
    TEST_BEGIN();
    ASSERT_TRUE((attr_after("\x1b[2m").flags & TERM_ATTR_DIM) != 0);
    ASSERT_TRUE((attr_after("\x1b[97;2;3m").flags & TERM_ATTR_DIM) != 0);
    ASSERT_EQ(attr_after("\x1b[2m\x1b[22m").flags & TERM_ATTR_DIM, 0);
    ASSERT_EQ(attr_after("\x1b[1;2m\x1b[22m").flags & (TERM_ATTR_DIM | TERM_ATTR_BOLD), 0);
    ASSERT_EQ(attr_after("\x1b[2m\x1b[0m").flags & TERM_ATTR_DIM, 0);
    ASSERT_EQ(attr_after("\x1b[2m\x1b[m").flags & TERM_ATTR_DIM, 0);
    ASSERT_EQ(attr_after("\x1b[3m").flags, 0);
    /* Bold alone still sets and clears as before. */
    ASSERT_EQ(attr_after("\x1b[1m").flags, TERM_ATTR_BOLD);
    ASSERT_EQ(attr_after("\x1b[1m\x1b[22m").flags, 0);
    TEST_END();
}

/* Review focus 4: ConPTY and SSH deliver bytes in whatever pieces a read
 * returns, so an SGR split across two reads must still store its index
 * and dim. */
int test_term_sgr_split_across_reads_keeps_index_and_dim(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(4, 20, 10);
    ASSERT_NOT_NULL(t);
    if (!t) { TEST_END(); }
    term_process(t, "\x1b[9", 3);
    term_process(t, "3;2mX", 5);
    TermCell c = t->lines[term_screen_to_phys(t, 0)]->cells[0];
    ASSERT_EQ(c.codepoint, (uint32_t)'X');
    ASSERT_EQ(c.attr.fg_mode, COLOR_ANSI16);
    ASSERT_EQ(c.attr.fg_index, 11);
    ASSERT_TRUE((c.attr.flags & TERM_ATTR_DIM) != 0);
    term_process(t, "\x1b[4", 3);
    term_process(t, "3mY", 3);
    c = t->lines[term_screen_to_phys(t, 0)]->cells[1];
    ASSERT_EQ(c.attr.bg_mode, COLOR_ANSI16);
    ASSERT_EQ(c.attr.bg_index, 3);
    term_free(t);
    TEST_END();
}

/* ---- View mapping and scroll clamps (spec 2026-10-20-putty-selection-design.md 2.1) ---- */

static int phys_of_logical(const Terminal *t, int logical)
{
    return (t->lines_start + logical) % t->lines_capacity;
}

static void feed_x_lines(Terminal *t, int n)
{
    for (int i = 0; i < n; i++) term_process(t, "x\r\n", 3);
}

int test_term_view_to_logical_offset_zero_matches_live(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 20);          /* capacity 25 */
    feed_x_lines(t, 30);                         /* 4 cursor moves, 20 appends, 6 recycles */
    ASSERT_TRUE(t->lines_start != 0);            /* the ring has wrapped */
    for (int r = 0; r < t->rows; r++)
        ASSERT_EQ(phys_of_logical(t, term_view_to_logical(t, r)), term_screen_to_phys(t, r));
    ASSERT_EQ(term_view_to_logical(t, -1), -1);
    ASSERT_EQ(term_view_to_logical(t, t->rows), -1);
    term_free(t);
    TEST_END();
}

int test_term_view_to_logical_scrolled_back(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 20);
    feed_x_lines(t, 30);
    int live0 = term_view_to_logical(t, 0);
    t->scrollback_offset = 7;
    ASSERT_EQ(term_view_to_logical(t, 0), live0 - 7);
    ASSERT_EQ(term_view_to_logical(t, 4), live0 - 7 + 4);
    term_free(t);
    TEST_END();
}

int test_term_view_to_logical_fresh_tab_clamps_top(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 20);
    t->scrollback_offset = t->rows - 1;          /* stale: no history exists */
    ASSERT_EQ(term_view_to_logical(t, 0), 0);    /* not -1 */
    ASSERT_EQ(term_view_to_logical(t, 4), 4);
    term_free(t);
    TEST_END();
}

int test_term_resize_clamps_scrollback_offset(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 20);
    feed_x_lines(t, 8);                          /* lines_count 9: 4 lines of history */
    t->scrollback_offset = 50;                   /* more than the history held */
    term_resize(t, 6, 10);
    ASSERT_EQ(t->scrollback_offset, term_max_scroll_offset(t));
    ASSERT_EQ(t->scrollback_offset, 3);          /* 9 lines - 6 rows */
    term_free(t);
    TEST_END();
}

int test_term_max_scroll_offset_is_history_held(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 20);
    ASSERT_EQ(term_max_scroll_offset(t), 0);
    feed_x_lines(t, 6);                          /* 2 lines of history */
    ASSERT_EQ(term_max_scroll_offset(t), 2);
    /* Page Up clamps to the history held, not to max_scrollback (20). */
    ASSERT_EQ(scroll_page_up(0, t->rows, term_max_scroll_offset(t)), 2);
    feed_x_lines(t, 100);
    ASSERT_EQ(term_max_scroll_offset(t), 20);    /* capped by max_scrollback */
    term_free(t);
    TEST_END();
}

int test_term_parser_writes_live_screen_while_scrolled_back(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 20);
    feed_x_lines(t, 12);
    t->scrollback_offset = 3;
    term_process(t, "\x1b[1;1HZ", 7);
    ASSERT_EQ(t->lines[term_screen_to_phys(t, 0)]->cells[0].codepoint, 'Z');
    int view0 = term_view_to_logical(t, 0);
    ASSERT_EQ(t->lines[phys_of_logical(t, view0)]->cells[0].codepoint, 'x');
    term_free(t);
    TEST_END();
}

/* ---- Line numbers, epoch and write stamps (spec 2026-10-20 2.2) ---- */

static TermRow *logical_row(Terminal *t, int logical)
{
    return t->lines[(t->lines_start + logical) % t->lines_capacity];
}

/* Bit r set when screen row r's stamp changed while `seq` was processed. */
static unsigned stamp_mask(Terminal *t, const char *seq)
{
    uint64_t before[16];
    for (int r = 0; r < t->rows; r++) before[r] = t->lines[term_screen_to_phys(t, r)]->gen;
    term_process(t, seq, strlen(seq));
    unsigned mask = 0;
    for (int r = 0; r < t->rows; r++)
        if (t->lines[term_screen_to_phys(t, r)]->gen != before[r]) mask |= 1u << r;
    return mask;
}

int test_term_lines_recycled_counts_only_recycles(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 76);         /* capacity 100, 24 lines held */
    for (int i = 0; i < 76; i++) term_scroll(t); /* appends only */
    ASSERT_EQ(t->lines_recycled, (uint64_t)0);
    term_scroll(t);                              /* the first recycle */
    ASSERT_EQ(t->lines_recycled, (uint64_t)1);
    term_free(t);
    TEST_END();
}

int test_term_lines_recycled_keeps_line_numbers_stable(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 20, 90);         /* capacity 100 */
    term_process(t, "\x1b[10;1HM", 8);           /* a marker on the bottom row */
    uint64_t marker = t->lines_recycled + (uint64_t)term_view_to_logical(t, 9);
    for (int i = 0; i < 50; i++) term_scroll(t);
    int logical = (int)(marker - t->lines_recycled);
    ASSERT_EQ(logical_row(t, logical)->cells[0].codepoint, 'M');
    for (int i = 0; i < 10000; i++) term_scroll(t);
    /* 10,050 scrolls: 90 appends filled the ring, the rest recycled. */
    ASSERT_EQ(t->lines_recycled, (uint64_t)(10050 - 90));
    ASSERT_TRUE(marker < t->lines_recycled);     /* the marked line is gone */
    term_free(t);
    TEST_END();
}

int test_term_alt_ring_has_its_own_recycle_count(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 2);           /* capacity 7 */
    for (int i = 0; i < 10; i++) term_scroll(t); /* 2 appends, 8 recycles */
    ASSERT_EQ(t->lines_recycled, (uint64_t)8);
    term_alt_screen_enter(t);
    ASSERT_EQ(t->lines_recycled, (uint64_t)0);
    for (int i = 0; i < 3; i++) term_scroll(t);  /* the alt ring is always full */
    ASSERT_EQ(t->lines_recycled, (uint64_t)3);
    term_alt_screen_exit(t);
    ASSERT_EQ(t->lines_recycled, (uint64_t)8);
    term_free(t);
    TEST_END();
}

int test_term_epoch_bumps_on_reflow_and_alt_switch_only(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 20);
    uint32_t e0 = t->epoch;
    term_process(t, "hello\r\nworld\x1b[2J\x1b[1;1H", 22);
    term_scroll(t);
    t->scrollback_offset = 1;
    term_resize(t, 5, 10);                       /* same size: no reflow */
    ASSERT_EQ(t->epoch, e0);
    term_resize(t, 6, 10);
    ASSERT_EQ(t->epoch, e0 + 1);
    term_alt_screen_enter(t);
    ASSERT_EQ(t->epoch, e0 + 2);
    term_resize(t, 6, 12);                       /* one resize on the alt screen: one bump */
    ASSERT_EQ(t->epoch, e0 + 3);
    term_alt_screen_exit(t);
    ASSERT_EQ(t->epoch, e0 + 4);
    term_free(t);
    TEST_END();
}

int test_term_stamp_cell_write_and_not_cursor_motion(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(8, 10, 20);
    ASSERT_EQ(stamp_mask(t, "\x1b[3;1HA"), 1u << 2);
    ASSERT_EQ(stamp_mask(t, "\x1b[5;5H\n\x1b[A\r"), 0u);   /* CUP, LF, CUU, CR */
    term_free(t);
    TEST_END();
}

int test_term_stamp_line_edits(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(8, 10, 20);
    ASSERT_EQ(stamp_mask(t, "\x1b[4h\x1b[3;1HB\x1b[4l"), 1u << 2); /* insert-mode shift */
    ASSERT_EQ(stamp_mask(t, "\x1b[3;1H\x1b[2@"), 1u << 2);          /* ICH */
    ASSERT_EQ(stamp_mask(t, "\x1b[3;1H\x1b[P"), 1u << 2);           /* DCH */
    ASSERT_EQ(stamp_mask(t, "\x1b[3;4H\x1b[K"), 1u << 2);           /* EL */
    ASSERT_EQ(stamp_mask(t, "\x1b[3;1H\x1b[3X"), 1u << 2);          /* ECH */
    term_free(t);
    TEST_END();
}

int test_term_stamp_erase_display(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(8, 10, 20);
    ASSERT_EQ(stamp_mask(t, "\x1b[6;1H\x1b[J"), 0xE0u);   /* ED 0: rows 5-7 */
    ASSERT_EQ(stamp_mask(t, "\x1b[3;2H\x1b[1J"), 0x07u);  /* ED 1: rows 0-2 */
    ASSERT_EQ(stamp_mask(t, "\x1b[2J"), 0xFFu);           /* ED 2: every row */
    term_free(t);
    TEST_END();
}

int test_term_stamp_region_scrolls(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(8, 10, 20);
    ASSERT_EQ(stamp_mask(t, "\x1b[6;1H\x1b[L"), 0xE0u);   /* IL at row 5: rows 5-7 */
    ASSERT_EQ(stamp_mask(t, "\x1b[6;1H\x1b[M"), 0xE0u);   /* DL at row 5 */
    ASSERT_EQ(stamp_mask(t, "\x1b[T"), 0xFFu);            /* SD: whole region */
    ASSERT_EQ(stamp_mask(t, "\x1b[3;6r\x1b[6;1H\n"), 0x3Cu); /* DECSTBM 2-5, LF at its bottom */
    term_free(t);
    TEST_END();
}

int test_term_stamp_full_screen_scroll_touches_only_the_new_row(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(8, 10, 20);
    term_process(t, "A\r\nB\r\nC", 7);
    int n = t->lines_count;
    uint64_t before[8];
    for (int i = 0; i < n; i++) before[i] = logical_row(t, i)->gen;
    term_process(t, "\x1b[S", 3);                /* SU on the primary: term_scroll() */
    ASSERT_EQ(t->lines_count, n + 1);
    for (int i = 0; i < n; i++) ASSERT_EQ(logical_row(t, i)->gen, before[i]);
    ASSERT_EQ(logical_row(t, n)->gen, t->write_gen);
    term_free(t);
    TEST_END();
}

int test_term_stamp_recycled_row_carries_its_new_number(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(4, 10, 2);           /* capacity 6 */
    term_scroll(t);
    term_scroll(t);                              /* full */
    TermRow *oldest = t->lines[t->lines_start];
    term_scroll(t);                              /* recycles it */
    ASSERT_EQ(t->lines_recycled, (uint64_t)1);
    int last = t->lines_count - 1;
    ASSERT_TRUE(logical_row(t, last) == oldest);
    ASSERT_EQ(oldest->gen, t->write_gen);
    ASSERT_EQ(t->lines_recycled + (uint64_t)last, (uint64_t)6); /* its new number */
    term_free(t);
    TEST_END();
}

/* ---- wrapped on erase (spec 2026-10-20 2.4) ---- */

static TermRow *trow(Terminal *t, int screen_row)
{
    return t->lines[term_screen_to_phys(t, screen_row)];
}

static void tfeed(Terminal *t, const char *s)
{
    term_process(t, s, strlen(s));
}

int test_term_wrapped_cleared_by_el2(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 20);
    tfeed(t, "0123456789AB");                    /* row 1 continues row 0 */
    ASSERT_TRUE(trow(t, 1)->wrapped);
    tfeed(t, "\x1b[2;1H\x1b[2K");
    ASSERT_FALSE(trow(t, 1)->wrapped);
    term_free(t);
    TEST_END();
}

int test_term_wrapped_cleared_by_el_from_column_0_only(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 20);
    tfeed(t, "0123456789AB");
    tfeed(t, "\x1b[2;4H\x1b[K");                 /* EL 0 from column 3: partial */
    ASSERT_TRUE(trow(t, 1)->wrapped);
    tfeed(t, "\x1b[2;1H\x1b[K");                 /* EL 0 from column 0: whole row */
    ASSERT_FALSE(trow(t, 1)->wrapped);
    term_free(t);
    TEST_END();
}

int test_term_wrapped_cleared_by_ed_whole_rows(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 20);
    tfeed(t, "0123456789AB");
    tfeed(t, "\x1b[1;6H\x1b[J");                 /* ED 0 from row 0: row 1 is a whole row */
    ASSERT_FALSE(trow(t, 1)->wrapped);
    term_free(t);

    t = term_init(5, 10, 20);
    tfeed(t, "0123456789AB\r\nx");
    tfeed(t, "\x1b[3;1H\x1b[1J");                /* ED 1 from row 2: row 1 is a whole row */
    ASSERT_FALSE(trow(t, 1)->wrapped);
    term_free(t);
    TEST_END();
}

int test_term_wrapped_cleared_by_ed0_from_column_0(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 20);
    tfeed(t, "0123456789AB");
    ASSERT_TRUE(trow(t, 1)->wrapped);
    tfeed(t, "\x1b[2;1H\x1b[J");                /* ED 0 from the cursor row's column 0 */
    ASSERT_FALSE(trow(t, 1)->wrapped);
    term_free(t);
    TEST_END();
}

int test_term_wrapped_kept_by_ed0_from_nonzero_column(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 20);
    tfeed(t, "0123456789AB");
    tfeed(t, "\x1b[2;2H\x1b[J");                /* ED 0 from column 1: partial row */
    ASSERT_TRUE(trow(t, 1)->wrapped);
    term_free(t);
    TEST_END();
}

int test_term_wrapped_cleared_by_el1_to_last_column(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 20);
    tfeed(t, "0123456789AB");
    tfeed(t, "\x1b[2;4H\x1b[1K");               /* EL 1 to column 3: partial row */
    ASSERT_TRUE(trow(t, 1)->wrapped);
    tfeed(t, "\x1b[2;10H\x1b[1K");              /* EL 1 with the cursor in the last column */
    ASSERT_FALSE(trow(t, 1)->wrapped);
    term_free(t);
    TEST_END();
}

int test_term_wrapped_cleared_by_ed1_to_last_column(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 20);
    tfeed(t, "0123456789AB");
    tfeed(t, "\x1b[2;4H\x1b[1J");               /* ED 1 to column 3: partial cursor row */
    ASSERT_TRUE(trow(t, 1)->wrapped);
    tfeed(t, "\x1b[2;10H\x1b[1J");              /* ED 1 with the cursor in the last column */
    ASSERT_FALSE(trow(t, 1)->wrapped);
    term_free(t);
    TEST_END();
}

int test_term_wrapped_kept_by_readline_home_end(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 20);
    tfeed(t, "$ echo abcdefg");                  /* "$ echo abc" + "defg", cursor row 1 col 4 */
    ASSERT_TRUE(trow(t, 1)->wrapped);
    tfeed(t, "\x1b[A\r\x1b[2C");                 /* Home: CUU, CR, CUF */
    tfeed(t, "\n\x1b[5G");                       /* End: cud1 (a bare LF), CHA */
    tfeed(t, "\x1b[2;3H");                       /* CUP onto the row */
    ASSERT_TRUE(trow(t, 1)->wrapped);
    ASSERT_EQ(trow(t, 1)->cells[0].codepoint, 'd');
    term_free(t);
    TEST_END();
}

int test_term_wrapped_ctrl_u_leaves_next_output_unwrapped(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 10, 20);
    tfeed(t, "$ echo abcdefg");
    /* Readline's Ctrl+U redisplay: back to the prompt, clear the rest of
     * row 0, step down and clear the old continuation from column 0, back up. */
    tfeed(t, "\r\x1b[A\x1b[2C\x1b[K\n\r\x1b[K\x1b[A\r\x1b[2C");
    tfeed(t, "ls\r\na.txt\r\n");
    ASSERT_EQ(trow(t, 1)->cells[0].codepoint, 'a');
    ASSERT_FALSE(trow(t, 1)->wrapped);           /* "a.txt" is its own line */
    term_free(t);
    TEST_END();
}

/* ---- narrowing reflow drops the oldest rows ----------------------------- */

/* The whole terminal as selection_select_all() + selection_copy_text() give it. */
static char *all_text(const Terminal *t)
{
    Selection s;
    selection_select_all(&s, t);
    size_t n = 0;
    return selection_copy_text(&s, t, &n);
}

/* A full ring that narrowing needs more rows for than it has: the newest text
 * stays, the oldest rows go, and the recycled counter accounts for them. */
int test_term_reflow_narrow_overflow_drops_oldest(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(3, 10, 1);                       /* capacity 4 */
    tfeed(t, "AAAAAAAAAA\r\nBBBBBBBBBB\r\nCCCCCCCCCC\r\nDDDDDDDDDD\r\n$ ");
    ASSERT_EQ(t->lines_capacity, 4);
    ASSERT_EQ(t->lines_count, 4);
    ASSERT_EQ(t->lines_recycled, (uint64_t)1);
    term_resize(t, 3, 5);       /* B, C, D take 2 rows each and "$ " one: 7, room for 4 */
    ASSERT_EQ(t->lines_count, t->lines_capacity);
    ASSERT_EQ(t->lines_recycled, (uint64_t)4);               /* 1 + 3 dropped */
    ASSERT_EQ(t->cursor.row, 2);                             /* on the prompt row */
    ASSERT_EQ(t->cursor.col, 2);
    ASSERT_EQ(get_cell(t, 2, 0).codepoint, (uint32_t)'$');
    ASSERT_EQ(get_cell(t, 1, 0).codepoint, (uint32_t)'D');
    ASSERT_EQ(get_cell(t, 0, 0).codepoint, (uint32_t)'D');
    char *txt = all_text(t);
    ASSERT_STR_EQ(txt, "CCCCC\r\nDDDDDDDDDD\r\n$");          /* the newest text, not the oldest */
    free(txt);
    term_free(t);
    TEST_END();
}

/* Nothing to drop: the counter is untouched and every row survives. */
int test_term_reflow_narrow_no_overflow_keeps_recycled(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(3, 10, 1);
    tfeed(t, "abcdefgh\r\nxy\r\n$ ");
    ASSERT_EQ(t->lines_recycled, (uint64_t)0);
    term_resize(t, 3, 5);                                    /* abcde/fgh, xy, "$ ": 4 rows */
    ASSERT_EQ(t->lines_recycled, (uint64_t)0);
    ASSERT_EQ(t->lines_count, 4);
    char *txt = all_text(t);
    ASSERT_STR_EQ(txt, "abcdefgh\r\nxy\r\n$");
    free(txt);
    term_free(t);
    TEST_END();
}

/* The saved primary buffer reflows too: its recycled count grows by what it
 * dropped, so absolute line numbers stay monotonic across alt-screen exit. */
int test_term_reflow_narrow_overflow_primary_recycled_follows(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(3, 10, 1);
    tfeed(t, "AAAAAAAAAA\r\nBBBBBBBBBB\r\nCCCCCCCCCC\r\nDDDDDDDDDD\r\n$ ");
    ASSERT_EQ(t->lines_recycled, (uint64_t)1);
    tfeed(t, "\x1b[?1049h");
    ASSERT_TRUE(t->alt_screen_active);
    term_resize(t, 3, 5);
    tfeed(t, "\x1b[?1049l");
    ASSERT_FALSE(t->alt_screen_active);
    ASSERT_EQ(t->lines_recycled, (uint64_t)4);
    char *txt = all_text(t);
    ASSERT_STR_EQ(txt, "CCCCC\r\nDDDDDDDDDD\r\n$");
    free(txt);
    term_free(t);
    TEST_END();
}

int test_term_csi_empty_first_param_counts(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    term_process(t, "\x1B[;5H", 5);
    ASSERT_EQ(t->cursor.row, 0);
    ASSERT_EQ(t->cursor.col, 4);
    term_free(t);
    TEST_END();
}

int test_term_non_sgr_csi_with_colon_is_ignored(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    term_process(t, "\x1B[5;7H", 6);
    ASSERT_EQ(t->cursor.row, 4);
    ASSERT_EQ(t->cursor.col, 6);
    term_process(t, "\x1B[2:3H", 6);
    ASSERT_EQ(t->cursor.row, 4);
    ASSERT_EQ(t->cursor.col, 6);
    term_process(t, "\x1B[2;3H", 6);
    ASSERT_EQ(t->cursor.row, 1);
    ASSERT_EQ(t->cursor.col, 2);
    term_free(t);
    TEST_END();
}

int test_term_private_mode_with_colon_is_ignored(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    term_process(t, "\x1B[?1000:1h", sizeof("\x1B[?1000:1h") - 1);
    ASSERT_EQ((int)t->mouse.tracking, (int)MOUSE_TRACK_NONE);
    term_process(t, "\x1B[?1:1000h", sizeof("\x1B[?1:1000h") - 1);
    ASSERT_FALSE(t->app_cursor_keys);
    ASSERT_EQ((int)t->mouse.tracking, (int)MOUSE_TRACK_NONE);
    term_process(t, "\x1B[?25:1l", sizeof("\x1B[?25:1l") - 1);
    ASSERT_TRUE(t->cursor.visible);
    term_process(t, "\x1B[?1000h", 8);
    ASSERT_TRUE(t->mouse.tracking != MOUSE_TRACK_NONE);
    term_process(t, "\x1B[?1000:1l", sizeof("\x1B[?1000:1l") - 1);
    ASSERT_TRUE(t->mouse.tracking != MOUSE_TRACK_NONE);
    term_process(t, "\x1B[?1000l", 8);
    ASSERT_EQ((int)t->mouse.tracking, (int)MOUSE_TRACK_NONE);
    term_free(t);
    TEST_END();
}

int test_term_at_prompt_wide(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    const char *p = "\xE4\xB8\xAD\xE6\x96\x87$ ";
    term_process(t, p, strlen(p));
    ASSERT_EQ(term_at_prompt(t), 1);
    char text[64];
    ASSERT_EQ(term_cursor_row_prompt_text(t, text, sizeof text), 1);
    ASSERT_STR_EQ(text, "??$ ");   /* one ? per wide character */
    term_free(t);
    TEST_END();
}

int test_term_at_prompt_cursor_on_continuation(void) {
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 100);
    const char *p = "\xE4\xB8\xAD\xE6\x96\x87$ ";
    term_process(t, p, strlen(p));
    term_process(t, "\x1b[1;4H", 6);   /* col index 3: the continuation of the second wide char */
    ASSERT_EQ(t->cursor.col, 3);
    ASSERT_EQ(term_at_prompt(t), 0);
    term_free(t);
    TEST_END();
}
