/* tests/test_term_origin.c -- the per-row command origin id (TermRow.origin):
 * the stamp, the auto-wrap that carries it and the erases that clear it.
 * docs/superpowers/specs/2026-12-05-ai-command-marker-design.md sections 5, 6.
 * Native, `make test`. */

#include "test_framework.h"
#include "term.h"
#include "term_origin.h"
#include "term_extract.h"
#include <stdio.h>
#include <string.h>

_Static_assert(sizeof(TermRow) == 40, "TermRow must stay 40 bytes");

static void feed(Terminal *t, const char *s)
{
    term_process(t, s, strlen(s));
}

static TermRow *screen_row(Terminal *t, int r)
{
    return t->lines[term_screen_to_phys(t, r)];
}

static void feed_n(Terminal *t, char c, int n)
{
    for (int i = 0; i < n; i++) term_process(t, &c, 1);
}

/* How many live ring rows (history and screen) carry `id`. */
static int ring_count(Terminal *t, uint16_t id)
{
    int n = 0;
    for (int i = 0; i < t->lines_count; i++) {
        TermRow *r = t->lines[(t->lines_start + i) % t->lines_capacity];
        if (r && r->origin == id) n++;
    }
    return n;
}

static bool all_screen_zero(Terminal *t)
{
    for (int r = 0; r < t->rows; r++)
        if (screen_row(t, r)->origin != 0) return false;
    return true;
}

int test_origin_row_size_unchanged(void)
{
    TEST_BEGIN();
    ASSERT_EQ((int)sizeof(TermRow), 40);
    TEST_END();
}

int test_origin_init_state(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 20, 10);
    ASSERT_EQ(t->origin_next, 1);
    ASSERT_EQ(t->origin_open, 0);
    ASSERT_TRUE(all_screen_zero(t));
    term_free(t);
    TEST_END();
}

int test_origin_stamp_cursor_row(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 20, 10);
    feed(t, "$ ");
    for (int r = 0; r < 5; r++) screen_row(t, r)->dirty = false;
    uint16_t id = term_origin_stamp(t);
    ASSERT_TRUE(id != 0);
    ASSERT_EQ(screen_row(t, 0)->origin, id);
    ASSERT_TRUE(screen_row(t, 0)->dirty);
    for (int r = 1; r < 5; r++) ASSERT_EQ(screen_row(t, r)->origin, 0);
    ASSERT_EQ(t->origin_open, id);
    term_free(t);
    TEST_END();
}

int test_origin_stamp_ids_differ_and_seal_previous(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 20, 10);
    uint16_t a = term_origin_stamp(t);
    feed(t, "\r\n");
    uint16_t b = term_origin_stamp(t);
    ASSERT_TRUE(a != 0 && b != 0 && a != b);
    ASSERT_EQ(t->origin_open, b);
    term_free(t);
    TEST_END();
}

int test_origin_stamp_wraps_to_one(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 20, 10);
    t->origin_next = 65535;
    ASSERT_EQ(term_origin_stamp(t), 65535);
    ASSERT_EQ(term_origin_stamp(t), 1);
    term_free(t);
    TEST_END();
}

int test_origin_stamp_refused(void)
{
    TEST_BEGIN();
    ASSERT_EQ(term_origin_stamp(NULL), 0);
    Terminal *t = term_init(5, 20, 10);
    feed(t, "\x1b[?1049h");
    ASSERT_EQ(term_origin_stamp(t), 0);
    ASSERT_EQ(ring_count(t, 1), 0);
    ASSERT_EQ(t->origin_open, 0);
    feed(t, "\x1b[?1049l");
    ASSERT_EQ(ring_count(t, 1), 0);
    t->cursor.row = t->rows;
    ASSERT_EQ(term_origin_stamp(t), 0);
    ASSERT_EQ(ring_count(t, 1), 0);
    term_free(t);
    TEST_END();
}

int test_origin_wrap_echo_three_rows(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 20, 10);
    feed(t, "$ ");
    uint16_t id = term_origin_stamp(t);
    feed_n(t, 'a', 45);
    for (int r = 0; r < 3; r++) ASSERT_EQ(screen_row(t, r)->origin, id);
    feed(t, "\r\n");
    feed_n(t, 'b', 50);
    ASSERT_EQ(screen_row(t, 3)->origin, 0);
    ASSERT_EQ(screen_row(t, 4)->origin, 0);
    ASSERT_EQ(ring_count(t, id), 3);
    term_free(t);
    TEST_END();
}

int test_origin_wrap_prompt_ends_at_edge(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 20, 10);
    feed_n(t, 'p', 18);
    feed(t, "$ ");
    uint16_t id = term_origin_stamp(t);
    feed(t, "ls");
    ASSERT_EQ(screen_row(t, 0)->origin, id);
    ASSERT_EQ(screen_row(t, 1)->origin, id);
    term_free(t);
    TEST_END();
}

int test_origin_wrap_wide_pad(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 20, 10);
    feed(t, "$ ");
    uint16_t id = term_origin_stamp(t);
    feed_n(t, 'a', 17);
    feed(t, "\xE6\x97\xA5");   /* U+65E5, width 2, one column left */
    ASSERT_TRUE(screen_row(t, 0)->wide_pad);
    ASSERT_EQ(screen_row(t, 0)->origin, id);
    ASSERT_EQ(screen_row(t, 1)->origin, id);
    term_free(t);
    TEST_END();
}

int test_origin_wrap_from_unmarked_leaves_target(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 20, 10);
    screen_row(t, 1)->origin = 7;
    feed(t, "\x1b[1;1H");
    feed_n(t, 'x', 25);
    ASSERT_EQ(screen_row(t, 1)->origin, 7);
    ASSERT_EQ(screen_row(t, 0)->origin, 0);
    term_free(t);
    TEST_END();
}

int test_origin_wrap_user_line_after_echo_unmarked(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 20, 10);
    uint16_t id = term_origin_stamp(t);
    feed(t, "ls\r\n");
    feed_n(t, 'u', 45);
    ASSERT_EQ(ring_count(t, id), 1);
    for (int r = 1; r < 5; r++) ASSERT_EQ(screen_row(t, r)->origin, 0);
    term_free(t);
    TEST_END();
}

int test_origin_erase_ed2_and_clear_wipe_open(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 20, 10);
    feed(t, "\r\n\r\n");
    ASSERT_TRUE(term_origin_stamp(t) != 0);
    feed(t, "\x1b[2J");
    ASSERT_TRUE(all_screen_zero(t));
    term_free(t);

    t = term_init(5, 20, 10);
    feed(t, "\r\n\r\n");
    ASSERT_TRUE(term_origin_stamp(t) != 0);
    feed(t, "\x1b[H\x1b[J");
    ASSERT_TRUE(all_screen_zero(t));
    term_free(t);
    TEST_END();
}

int test_origin_erase_transient_prompt_keeps_open(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 20, 10);
    feed(t, "\r\n\r\n$ ");
    uint16_t id = term_origin_stamp(t);
    feed(t, "cmd\r\n");
    feed(t, "\r\x1b[1A\x1b[J");
    ASSERT_EQ(screen_row(t, 2)->origin, id);
    term_free(t);
    TEST_END();
}

int test_origin_erase_ed0_ed1_clear_other_rows(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 20, 10);
    feed(t, "\r\n\r\n");
    uint16_t id = term_origin_stamp(t);
    screen_row(t, 0)->origin = 5;
    screen_row(t, 4)->origin = 5;
    feed(t, "\x1b[J");
    ASSERT_EQ(screen_row(t, 4)->origin, 0);
    ASSERT_EQ(screen_row(t, 2)->origin, id);
    ASSERT_EQ(screen_row(t, 0)->origin, 5);
    feed(t, "\x1b[1J");
    ASSERT_EQ(screen_row(t, 0)->origin, 0);
    ASSERT_EQ(screen_row(t, 2)->origin, id);
    /* An open id on a row below the cursor is kept. */
    screen_row(t, 3)->origin = id;
    feed(t, "\x1b[J");
    ASSERT_EQ(screen_row(t, 3)->origin, id);
    term_free(t);
    TEST_END();
}

int test_origin_erase_in_line_keeps(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 20, 10);
    feed(t, "abcdef");
    uint16_t id = term_origin_stamp(t);
    const char *seqs[] = {"\x1b[K", "\x1b[1K", "\x1b[2K", "\x1b[3X", "\x1b[2@", "\x1b[2P"};
    for (size_t i = 0; i < sizeof(seqs) / sizeof(seqs[0]); i++) {
        feed(t, seqs[i]);
        ASSERT_EQ(screen_row(t, 0)->origin, id);
    }
    term_free(t);
    TEST_END();
}

int test_origin_scroll_and_recycle(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(3, 10, 2);
    uint16_t id = term_origin_stamp(t);
    feed(t, "a\r\nb\r\nc\r\nd\r\n");
    ASSERT_EQ(ring_count(t, id), 1);
    ASSERT_EQ(screen_row(t, 0)->origin, 0);
    feed(t, "e\r\nf\r\ng\r\nh\r\n");
    ASSERT_EQ(ring_count(t, id), 0);
    term_free(t);
    TEST_END();
}

int test_origin_ris_clears_screen_keeps_history(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(3, 10, 5);
    uint16_t hist = term_origin_stamp(t);
    feed(t, "a\r\nb\r\nc\r\nd");
    uint16_t scr = term_origin_stamp(t);
    ASSERT_TRUE(scr != hist);
    ASSERT_EQ(screen_row(t, 2)->origin, scr);
    feed(t, "\x1b" "c");
    ASSERT_TRUE(all_screen_zero(t));
    ASSERT_EQ(ring_count(t, hist), 1);
    term_free(t);
    TEST_END();
}

int test_origin_ed3_drops_history_keeps_screen(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(3, 10, 5);
    t->ed3_clears = true;
    uint16_t hist = term_origin_stamp(t);
    feed(t, "a\r\nb\r\nc\r\nd");
    uint16_t scr = term_origin_stamp(t);
    feed(t, "\x1b[3J");
    ASSERT_EQ(ring_count(t, hist), 0);
    ASSERT_EQ(screen_row(t, 2)->origin, scr);
    term_free(t);
    TEST_END();
}

int test_origin_reconnect_push_keeps(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(3, 10, 10);
    uint16_t id = term_origin_stamp(t);
    term_push_screen_to_scrollback(t);
    ASSERT_EQ(ring_count(t, id), 1);
    ASSERT_EQ(screen_row(t, 0)->origin, 0);
    term_free(t);
    TEST_END();
}

int test_origin_alt_round_trip_keeps_primary(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(3, 10, 5);
    uint16_t id = term_origin_stamp(t);
    feed(t, "\x1b[?1049h");
    feed(t, "vim\x1b[2J");
    feed(t, "\x1b[?1049l");
    ASSERT_EQ(screen_row(t, 0)->origin, id);
    term_free(t);
    TEST_END();
}

int test_origin_extract_unchanged(void)
{
    TEST_BEGIN();
    char a[256], b[256];
    Terminal *t = term_init(5, 20, 10);
    feed(t, "$ ");
    feed(t, "ls\r\nfoo\r\n");
    term_extract_last_n(t, 10, a, sizeof a);
    term_free(t);
    t = term_init(5, 20, 10);
    feed(t, "$ ");
    ASSERT_TRUE(term_origin_stamp(t) != 0);
    feed(t, "ls\r\nfoo\r\n");
    term_extract_last_n(t, 10, b, sizeof b);
    term_free(t);
    ASSERT_STR_EQ(a, b);
    TEST_END();
}
