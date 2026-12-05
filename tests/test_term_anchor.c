/* tests/test_term_anchor.c -- the top-anchored reflow of src/term/buffer.c
 * (docs/superpowers/specs/2026-12-05-conpty-anchor-design.md section 3) and
 * term_push_screen_to_scrollback(). A top-mode terminal is term_init() then
 * anchor = TERM_ANCHOR_TOP. Native, `make test`. */

#include "test_framework.h"
#include "term.h"
#include "term_extract.h"
#include "conpty_expect.h"
#include "dlog.h"
#include "fake_dlog.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void feed(Terminal *t, const char *s)
{
    term_process(t, s, strlen(s));
}

/* The text of ring row `logical`, trailing blanks trimmed. */
static void logical_row_text(const Terminal *t, int logical, char *buf, size_t cap)
{
    const TermRow *row = t->lines[(t->lines_start + logical) % t->lines_capacity];
    size_t k = 0;
    for (int c = 0; row && c < t->cols && k + 1 < cap; c++) {
        uint32_t cp = row->cells[c].codepoint;
        buf[k++] = cp == 0u ? ' ' : (char)cp;
    }
    while (k > 0 && buf[k - 1] == ' ') k--;
    buf[k] = '\0';
}

static int screen_top(const Terminal *t)
{
    return t->lines_count >= t->rows ? t->lines_count - t->rows : 0;
}

static void screen_row_text(const Terminal *t, int r, char *buf, size_t cap)
{
    logical_row_text(t, screen_top(t) + r, buf, cap);
}

static bool screen_row_wrapped(const Terminal *t, int r)
{
    return t->lines[term_screen_to_phys(t, r)]->wrapped;
}

static int history_count(const Terminal *t, const char *needle)
{
    size_t len = 0;
    char *s = term_extract_last_n_dup(t, term_logical_rows(t), &len);
    int n = 0;
    if (!s) return 0;
    for (const char *p = s; (p = strstr(p, needle)) != NULL; p += strlen(needle))
        n++;
    free(s);
    return n;
}

/* Lines L000..L<n-1> separated by "\r\n", the cursor left after the last. */
static Terminal *make_numbered(int rows, int cols, int n)
{
    Terminal *t = term_init(rows, cols, 1000);
    char line[16];
    for (int i = 0; i < n; i++) {
        (void)snprintf(line, sizeof line, i ? "\r\nL%03d" : "L%03d", i);
        feed(t, line);
    }
    return t;
}

static Terminal *top_numbered(int rows, int cols, int n)
{
    Terminal *t = make_numbered(rows, cols, n);
    t->anchor = TERM_ANCHOR_TOP;
    return t;
}

static bool row_is(const Terminal *t, int r, const char *want)
{
    char buf[256];
    screen_row_text(t, r, buf, sizeof buf);
    return strcmp(buf, want) == 0;
}

static bool row_blank(const Terminal *t, int r) { return row_is(t, r, ""); }

int test_anchor_default_is_bottom(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 20, 10);
    ASSERT_EQ((int)t->anchor, (int)TERM_ANCHOR_BOTTOM);
    ASSERT_EQ((int)TERM_ANCHOR_BOTTOM, 0);
    ASSERT_EQ((int)TERM_ANCHOR_TOP, 1);
    term_free(t);
    TEST_END();
}

int test_anchor_top_grow_cursor_bottom(void)
{
    TEST_BEGIN();
    Terminal *t = top_numbered(10, 20, 30);
    ASSERT_EQ(t->cursor.row, 9);
    int hist = t->lines_count - t->rows;
    ASSERT_TRUE(row_is(t, 0, "L020"));
    ASSERT_TRUE(term_resize(t, 20, 20));
    ASSERT_TRUE(row_is(t, 0, "L020"));
    ASSERT_TRUE(row_is(t, 9, "L029"));
    ASSERT_EQ(t->cursor.row, 9);
    for (int r = 10; r < 20; r++) ASSERT_TRUE(row_blank(t, r));
    ASSERT_EQ(t->lines_count - t->rows, hist);
    term_free(t);
    TEST_END();
}

int test_anchor_top_grow_cursor_mid(void)
{
    TEST_BEGIN();
    Terminal *t = top_numbered(24, 20, 5);
    feed(t, "\r\n");
    ASSERT_EQ(t->cursor.row, 5);
    ASSERT_TRUE(term_resize(t, 40, 20));
    ASSERT_EQ(t->cursor.row, 5);
    ASSERT_TRUE(row_is(t, 0, "L000"));
    ASSERT_EQ(t->lines_count, 40);
    term_free(t);
    TEST_END();
}

int test_anchor_top_shrink_cursor_bottom(void)
{
    TEST_BEGIN();
    Terminal *t = top_numbered(24, 20, 24);
    ASSERT_EQ(t->cursor.row, 23);
    int hist = t->lines_count - t->rows;
    ASSERT_TRUE(term_resize(t, 14, 20));
    ASSERT_EQ(t->lines_count - t->rows, hist + 10);
    ASSERT_TRUE(row_is(t, 0, "L010"));
    ASSERT_EQ(t->cursor.row, 13);
    term_free(t);
    TEST_END();
}

int test_anchor_top_shrink_blank_below(void)
{
    TEST_BEGIN();
    Terminal *t = top_numbered(24, 20, 5);
    feed(t, "\r\n");
    ASSERT_EQ(t->cursor.row, 5);
    int hist = t->lines_count - t->rows;
    ASSERT_TRUE(term_resize(t, 14, 20));
    for (int r = 0; r < 5; r++) {
        char want[8];
        (void)snprintf(want, sizeof want, "L%03d", r);
        ASSERT_TRUE(row_is(t, r, want));
    }
    ASSERT_EQ(t->cursor.row, 5);
    ASSERT_EQ(t->lines_count - t->rows, hist);
    term_free(t);
    TEST_END();
}

int test_anchor_top_shrink_below_fits(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(12, 20, 100);
    t->anchor = TERM_ANCHOR_TOP;
    feed(t, "R0\r\nR1\r\nR2\r\nR3\r\nR4\r\nR5\r\nP>");
    feed(t, "\x1b[11;1HBELOW");
    feed(t, "\x1b[7;3H");
    ASSERT_EQ(t->cursor.row, 6);
    ASSERT_TRUE(term_resize(t, 8, 20));
    char buf[64];
    /* old rows 0-2 are scrollback now */
    logical_row_text(t, 0, buf, sizeof buf); ASSERT_STR_EQ(buf, "R0");
    logical_row_text(t, 2, buf, sizeof buf); ASSERT_STR_EQ(buf, "R2");
    ASSERT_TRUE(row_is(t, 0, "R3"));
    ASSERT_TRUE(row_is(t, 7, "BELOW"));
    ASSERT_EQ(t->cursor.row, 3);
    term_free(t);
    TEST_END();
}

int test_anchor_top_shrink_below_pushes_cursor_out(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(24, 20, 100);
    t->anchor = TERM_ANCHOR_TOP;
    static const int rows[] = { 0, 1, 2, 3, 4, 5, 7, 20 };
    for (size_t i = 0; i < sizeof rows / sizeof rows[0]; i++) {
        char s[32];
        (void)snprintf(s, sizeof s, "\x1b[%d;1HR%02d", rows[i] + 1, rows[i]);
        feed(t, s);
    }
    feed(t, "\x1b[6;1H");
    ASSERT_EQ(t->cursor.row, 5);
    ASSERT_TRUE(term_resize(t, 14, 20));
    ASSERT_TRUE(row_is(t, 0, "R07"));
    ASSERT_TRUE(row_is(t, 13, "R20"));
    ASSERT_EQ(t->cursor.row, 0);
    term_free(t);
    TEST_END();
}

int test_anchor_top_stale_len_extent(void)
{
    TEST_BEGIN();
    char sixty[61];
    memset(sixty, 'x', 60);
    sixty[60] = '\0';

    Terminal *t = term_init(10, 80, 100);
    t->anchor = TERM_ANCHOR_TOP;
    feed(t, sixty);
    feed(t, "\rab\x1b[K");
    /* EL lowers len in this parser, but a ConPTY screen cannot be trusted to
     * have it right (the spec's premise): force the stale state. */
    t->lines[term_screen_to_phys(t, 0)]->len = 60;
    ASSERT_TRUE(term_resize(t, 10, 30));
    ASSERT_TRUE(row_is(t, 0, "ab"));
    ASSERT_TRUE(row_blank(t, 1));
    ASSERT_FALSE(screen_row_wrapped(t, 1));
    term_free(t);

    t = term_init(10, 80, 100);
    t->anchor = TERM_ANCHOR_TOP;
    feed(t, sixty);
    feed(t, "\rPS C:\\> \x1b[K");
    ASSERT_EQ(t->cursor.col, 8);
    t->lines[term_screen_to_phys(t, 0)]->len = 60;
    ASSERT_TRUE(term_resize(t, 10, 30));
    ASSERT_EQ(t->cursor.row, 0);
    ASSERT_EQ(t->cursor.col, 8);
    ASSERT_TRUE(row_blank(t, 1));
    ASSERT_FALSE(screen_row_wrapped(t, 1));
    term_free(t);

    /* a row of zero cells is blank, whatever its len says */
    t = term_init(10, 80, 100);
    t->anchor = TERM_ANCHOR_TOP;
    feed(t, sixty);
    feed(t, "\r\x1b[2K");
    t->lines[term_screen_to_phys(t, 0)]->len = 60;
    feed(t, "\r\ntail");
    ASSERT_TRUE(term_resize(t, 10, 30));
    ASSERT_TRUE(row_blank(t, 0));
    ASSERT_TRUE(row_is(t, 1, "tail"));
    term_free(t);
    TEST_END();
}

/* A 30-character line on 20 columns with its continuation on screen row 0.
 * The cursor is left on the last row. */
static Terminal *make_straddle(void)
{
    Terminal *t = term_init(5, 20, 100);
    t->anchor = TERM_ANCHOR_TOP;
    feed(t, ".\r\n..\r\n...\r\n....\r\n");
    feed(t, "abcdefghijklmnopqrstuvwxyz0123");
    feed(t, "\r\n,\r\n,,\r\n,,,\r\n,,,,");
    return t;
}

static void straddle_chars_once(const Terminal *t, int *fail)
{
    const char *all = "abcdefghijklmnopqrstuvwxyz0123";
    for (const char *p = all; *p; p++) {
        char n[2] = { *p, '\0' };
        if (history_count(t, n) != 1) *fail = 1;
    }
}

int test_anchor_top_straddle_height_only(void)
{
    TEST_BEGIN();
    Terminal *t = make_straddle();
    ASSERT_TRUE(row_is(t, 0, "uvwxyz0123"));
    ASSERT_TRUE(screen_row_wrapped(t, 0));
    ASSERT_TRUE(term_resize(t, 10, 20));
    ASSERT_TRUE(row_is(t, 0, "uvwxyz0123"));
    ASSERT_FALSE(screen_row_wrapped(t, 0));
    char buf[64];
    logical_row_text(t, screen_top(t) - 1, buf, sizeof buf);
    ASSERT_STR_EQ(buf, "abcdefghijklmnopqrst");
    int fail = 0;
    straddle_chars_once(t, &fail);
    ASSERT_EQ(fail, 0);
    term_free(t);
    TEST_END();
}

int test_anchor_top_straddle_width(void)
{
    TEST_BEGIN();
    Terminal *t = make_straddle();
    ASSERT_TRUE(term_resize(t, 5, 10));
    ASSERT_TRUE(row_is(t, 0, "uvwxyz0123"));
    ASSERT_FALSE(screen_row_wrapped(t, 0));
    char buf[64];
    logical_row_text(t, screen_top(t) - 2, buf, sizeof buf);
    ASSERT_STR_EQ(buf, "abcdefghij");
    logical_row_text(t, screen_top(t) - 1, buf, sizeof buf);
    ASSERT_STR_EQ(buf, "klmnopqrst");
    ASSERT_TRUE(t->lines[(t->lines_start + screen_top(t) - 1) % t->lines_capacity]->wrapped);
    int fail = 0;
    straddle_chars_once(t, &fail);
    ASSERT_EQ(fail, 0);
    term_free(t);
    TEST_END();
}

int test_anchor_top_width_rewrap(void)
{
    TEST_BEGIN();
    const char *line = "abcdefghijklmnopqrstuvwxyz0123";
    Terminal *t = term_init(10, 20, 100);
    t->anchor = TERM_ANCHOR_TOP;
    feed(t, line);
    ASSERT_TRUE(term_resize(t, 10, 10));
    ASSERT_TRUE(row_is(t, 0, "abcdefghij"));
    ASSERT_TRUE(row_is(t, 1, "klmnopqrst"));
    ASSERT_TRUE(row_is(t, 2, "uvwxyz0123"));
    ASSERT_FALSE(screen_row_wrapped(t, 0));
    ASSERT_TRUE(screen_row_wrapped(t, 1));
    ASSERT_TRUE(screen_row_wrapped(t, 2));
    ASSERT_TRUE(row_blank(t, 3));
    term_free(t);

    t = term_init(10, 20, 100);
    t->anchor = TERM_ANCHOR_TOP;
    feed(t, line);
    ASSERT_TRUE(term_resize(t, 10, 40));
    ASSERT_TRUE(row_is(t, 0, line));
    ASSERT_TRUE(row_blank(t, 1));
    term_free(t);
    TEST_END();
}

int test_anchor_top_capacity_drops_oldest(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 20, 2);
    t->anchor = TERM_ANCHOR_TOP;
    for (int i = 0; i < 10; i++) {
        char s[16];
        (void)snprintf(s, sizeof s, i ? "\r\nL%03d" : "L%03d", i);
        feed(t, s);
    }
    ASSERT_EQ(t->cursor.row, 9);
    uint64_t rec = t->lines_recycled;
    uint32_t epoch = t->epoch;
    uint32_t seq = t->reflow_seq;
    ASSERT_TRUE(term_resize(t, 5, 20));
    ASSERT_EQ((int)(t->lines_recycled - rec), 3);
    ASSERT_EQ((int)(t->epoch - epoch), 1);
    ASSERT_EQ((int)(t->reflow_seq - seq), 1);
    char buf[16];
    ASSERT_EQ(t->lines_count - t->rows, 2);
    logical_row_text(t, 0, buf, sizeof buf); ASSERT_STR_EQ(buf, "L003");
    logical_row_text(t, 1, buf, sizeof buf); ASSERT_STR_EQ(buf, "L004");
    ASSERT_TRUE(row_is(t, 0, "L005"));
    ASSERT_TRUE(row_is(t, 4, "L009"));
    ASSERT_EQ(t->cursor.row, 4);
    term_free(t);
    TEST_END();
}

static void view_top_text(const Terminal *t, char *buf, size_t cap)
{
    logical_row_text(t, term_view_to_logical(t, 0), buf, cap);
}

int test_anchor_top_scroll_offset_kept(void)
{
    TEST_BEGIN();
    char buf[32];

    /* height-only shrink: excess 10, offset 12 becomes 22 */
    Terminal *t = top_numbered(24, 20, 100);
    ASSERT_EQ(t->cursor.row, 23);
    t->scrollback_offset = 12;
    view_top_text(t, buf, sizeof buf);
    ASSERT_STR_EQ(buf, "L064");
    ASSERT_TRUE(term_resize(t, 14, 20));
    ASSERT_EQ(t->scrollback_offset, 22);
    view_top_text(t, buf, sizeof buf);
    ASSERT_STR_EQ(buf, "L064");
    term_free(t);

    /* a width change keeps the top source row on top */
    t = top_numbered(24, 20, 100);
    t->scrollback_offset = 12;
    ASSERT_TRUE(term_resize(t, 24, 3));
    view_top_text(t, buf, sizeof buf);
    ASSERT_STR_EQ(buf, "L06");
    logical_row_text(t, term_view_to_logical(t, 1), buf, sizeof buf);
    ASSERT_STR_EQ(buf, "4");
    term_free(t);

    /* a live view keeps following */
    t = top_numbered(24, 20, 100);
    ASSERT_TRUE(term_resize(t, 14, 20));
    ASSERT_EQ(t->scrollback_offset, 0);
    term_free(t);

    /* the top row was dropped: the maximum offset */
    t = term_init(24, 20, 30);
    t->anchor = TERM_ANCHOR_TOP;
    for (int i = 0; i < 100; i++) {
        char s[16];
        (void)snprintf(s, sizeof s, i ? "\r\nL%03d" : "L%03d", i);
        feed(t, s);
    }
    t->scrollback_offset = term_max_scroll_offset(t);
    ASSERT_TRUE(t->scrollback_offset > 0);
    ASSERT_TRUE(term_resize(t, 24, 3));
    ASSERT_EQ(t->scrollback_offset, term_max_scroll_offset(t));
    ASSERT_TRUE(t->scrollback_offset > 0);
    term_free(t);

    /* bottom mode: today's clamp-only result (witness) */
    t = make_numbered(24, 20, 100);
    t->scrollback_offset = 12;
    ASSERT_TRUE(term_resize(t, 14, 20));
    ASSERT_EQ(t->scrollback_offset, 12);
    term_free(t);
    TEST_END();
}

int test_anchor_top_round_trip(void)
{
    TEST_BEGIN();
    Terminal *t = top_numbered(24, 20, 5);
    feed(t, "\r\nabcdefghijklmnopqrstuvwxyz");
    ASSERT_EQ(t->cursor.row, 6);
    feed(t, "\x1b[6;1H");
    ASSERT_EQ(t->cursor.row, 5);
    char before[24][40];
    bool wrapped[24];
    for (int r = 0; r < 24; r++) {
        screen_row_text(t, r, before[r], sizeof before[r]);
        wrapped[r] = screen_row_wrapped(t, r);
    }
    int count = t->lines_count;
    TermCursor cur = t->cursor;
    ASSERT_TRUE(term_resize(t, 40, 20));
    ASSERT_TRUE(term_resize(t, 24, 20));
    for (int r = 0; r < 24; r++) {
        char now[40];
        screen_row_text(t, r, now, sizeof now);
        ASSERT_STR_EQ(now, before[r]);
        ASSERT_EQ((int)screen_row_wrapped(t, r), (int)wrapped[r]);
    }
    ASSERT_EQ(t->cursor.row, cur.row);
    ASSERT_EQ(t->cursor.col, cur.col);
    ASSERT_EQ(t->lines_count, count);
    term_free(t);
    TEST_END();
}

int test_anchor_top_alt_screen(void)
{
    TEST_BEGIN();
    Terminal *top = top_numbered(10, 20, 3);
    Terminal *bot = make_numbered(10, 20, 3);
    feed(top, "\x1b[?1049h\x1b[2J\x1b[3;4HALT\x1b[5;1Hmore");
    feed(bot, "\x1b[?1049h\x1b[2J\x1b[3;4HALT\x1b[5;1Hmore");
    ASSERT_TRUE(term_resize(top, 14, 16));
    ASSERT_TRUE(term_resize(bot, 14, 16));
    for (int r = 0; r < 14; r++) {
        char a[64], b[64];
        screen_row_text(top, r, a, sizeof a);
        screen_row_text(bot, r, b, sizeof b);
        ASSERT_STR_EQ(a, b);
        ASSERT_EQ((int)screen_row_wrapped(top, r), (int)screen_row_wrapped(bot, r));
    }
    ASSERT_EQ(top->cursor.row, bot->cursor.row);
    ASSERT_EQ(top->cursor.col, bot->cursor.col);
    ASSERT_EQ(top->lines_count, bot->lines_count);

    feed(top, "\x1b[?1049l");
    ASSERT_TRUE(row_is(top, 0, "L000"));
    ASSERT_TRUE(row_is(top, 2, "L002"));
    ASSERT_TRUE(row_blank(top, 3));
    ASSERT_EQ(top->rows, 14);
    ASSERT_EQ(top->cursor.row, 2);
    term_free(top);
    term_free(bot);
    TEST_END();
}

int test_anchor_push_screen_to_scrollback(void)
{
    TEST_BEGIN();
    term_push_screen_to_scrollback(NULL);

    Terminal *t = term_init(10, 20, 100);
    t->anchor = TERM_ANCHOR_TOP;
    feed(t, "AA0\r\nAA1\r\nAA2\r\nAA3\r\nAA4\r\n");
    ASSERT_EQ(t->cursor.row, 5);
    uint32_t epoch = t->epoch;
    term_push_screen_to_scrollback(t);
    ASSERT_EQ((int)(t->epoch - epoch), 0);
    feed(t, "\x1b[2J\x1b[m\x1b[2;1H");
    for (int i = 0; i < 5; i++) {
        char n[8];
        (void)snprintf(n, sizeof n, "AA%d", i);
        ASSERT_EQ(history_count(t, n), 1);
    }
    for (int r = 0; r < 10; r++) ASSERT_TRUE(row_blank(t, r));
    ASSERT_EQ((int)(t->epoch - epoch), 0);
    term_free(t);

    /* the alternate screen is left first */
    t = term_init(10, 20, 100);
    t->anchor = TERM_ANCHOR_TOP;
    feed(t, "AA0\r\nAA1\r\n\x1b[?1049h\x1b[2J\x1b[HALTTEXT");
    ASSERT_TRUE(t->alt_screen_active);
    term_push_screen_to_scrollback(t);
    ASSERT_FALSE(t->alt_screen_active);
    feed(t, "\x1b[2J\x1b[m\x1b[2;1H");
    ASSERT_EQ(history_count(t, "AA0"), 1);
    ASSERT_EQ(history_count(t, "AA1"), 1);
    ASSERT_EQ(history_count(t, "ALTTEXT"), 0);
    for (int r = 0; r < 10; r++) ASSERT_TRUE(row_blank(t, r));
    term_free(t);

    /* at capacity: lines_recycled grows by the rows pushed (0..5) */
    t = term_init(10, 20, 2);
    t->anchor = TERM_ANCHOR_TOP;
    for (int i = 0; i < 30; i++) feed(t, "x\r\n");
    feed(t, "\x1b[2J\x1b[H");
    feed(t, "AA0\r\nAA1\r\nAA2\r\nAA3\r\nAA4\r\n");
    ASSERT_EQ(t->cursor.row, 5);
    ASSERT_EQ(t->lines_count, t->lines_capacity);
    uint64_t rec = t->lines_recycled;
    term_push_screen_to_scrollback(t);
    ASSERT_EQ((int)(t->lines_recycled - rec), 6);
    term_free(t);
    TEST_END();
}

int test_anchor_bottom_witness_log_sequence(void)
{
    TEST_BEGIN();
    Terminal *bot = make_numbered(48, 124, 120);
    Terminal *top = top_numbered(48, 124, 120);
    feed(bot, "\r\nPS C:\\> ");
    feed(top, "\r\nPS C:\\> ");
    ASSERT_TRUE(term_resize(bot, 38, 103));
    ASSERT_TRUE(term_resize(bot, 87, 292));
    ASSERT_TRUE(term_resize(top, 38, 103));
    ASSERT_TRUE(term_resize(top, 87, 292));
    ASSERT_EQ(bot->cursor.row, 86);
    ASSERT_EQ(top->cursor.row, 37);
    term_free(bot);
    term_free(top);
    TEST_END();
}

static char *read_file(const char *path, size_t *len_out)
{
    *len_out = 0;
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long len = ftell(f);
    if (len <= 0 || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    char *buf = (char *)malloc((size_t)len + 1u);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1u, (size_t)len, f);
    fclose(f);
    buf[got] = '\0';
    *len_out = got;
    return buf;
}

/* Replays tests/fixtures/conpty_resize_<name>.bin: the head, the resize at the
 * marker, then the tail. Returns the difference before the tail (-1 when the
 * fixture is unreadable or malformed) and writes the one after it. */
static int replay(const char *name, TermAnchor anchor, int *after_tail, int *skipped)
{
    char path[128];
    (void)snprintf(path, sizeof path, "tests/fixtures/conpty_resize_%s.bin", name);
    *skipped = 0;
    size_t len = 0;
    char *bytes = read_file(path, &len);
    if (!bytes) {
        const char *ci = getenv("CI");
        if (ci && ci[0]) { printf("  %s not readable under CI\n", path); return -1; }
        printf("  [conpty fixture] %s not readable from cwd -- skipping\n", path);
        *skipped = 1;
        return 0;
    }
    const CpxScenario *s = cpx_scenario_find(name);
    const char *mark = "\x1b]9999;resize=";
    char *m = NULL;
    for (size_t i = 0; i + strlen(mark) <= len; i++)
        if (memcmp(bytes + i, mark, strlen(mark)) == 0) { m = bytes + i; break; }
    char *bel = m ? memchr(m, '\x07', (size_t)(bytes + len - m)) : NULL;
    if (!s || !m || !bel) { free(bytes); return -1; }

    Terminal *t = term_init(s->old_rows, s->old_cols, 1000);
    t->anchor = anchor;
    term_process(t, bytes, (size_t)(m - bytes));
    int ok = term_resize(t, s->new_rows, s->new_cols) ? 1 : 0;
    CpxView want, got;
    int bad = -1;
    if (ok && cpx_expected_after(s, &want) == 0) {
        cpx_model_view(t, &got);
        bad = cpx_view_diff(&want, &got);
        term_process(t, bel + 1, (size_t)(bytes + len - (bel + 1)));
        cpx_model_view(t, &got);
        *after_tail = cpx_view_diff(&want, &got);
    }
    term_free(t);
    free(bytes);
    return bad;
}

int test_anchor_fixture_replays(void)
{
    TEST_BEGIN();
    static const char *const NAMES[] = { "grow", "shrink_bottom", "shrink_below", "width" };
    for (size_t i = 0; i < sizeof NAMES / sizeof NAMES[0]; i++) {
        int after = -1, skipped = 0;
        int before = replay(NAMES[i], TERM_ANCHOR_TOP, &after, &skipped);
        if (skipped) continue;
        if (before != 0 || after != 0)
            printf("  %s: %d differences before the tail, %d after\n",
                   NAMES[i], before, after);
        ASSERT_EQ(before, 0);
        ASSERT_EQ(after, 0);
    }
    {
        int after = -1, skipped = 0;
        int before = replay("grow", TERM_ANCHOR_BOTTOM, &after, &skipped);
        if (!skipped) {
            if (before != 21) printf("  bottom grow: %d differences, not 21\n", before);
            ASSERT_EQ(before, 21);
        }
    }
    TEST_END();
}

int test_anchor_top_cursor_in_straddling_line(void)
{
    TEST_BEGIN();
    const char *line = "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMN";
    Terminal *t = term_init(3, 20, 100);
    t->anchor = TERM_ANCHOR_TOP;
    feed(t, line);
    feed(t, "\r\nZ\x1b[2;6H");
    ASSERT_TRUE(row_is(t, 0, "klmnopqrstuvwxyzABCD"));
    ASSERT_EQ(t->cursor.row, 1);
    ASSERT_EQ(t->cursor.col, 5);
    char want = line[45];
    char under[64];
    screen_row_text(t, 1, under, sizeof under);
    ASSERT_EQ(under[5], want);
    ASSERT_TRUE(term_resize(t, 3, 10));
    screen_row_text(t, t->cursor.row, under, sizeof under);
    ASSERT_EQ(under[t->cursor.col], want);
    term_free(t);
    TEST_END();
}

int test_anchor_top_one_row_and_back(void)
{
    TEST_BEGIN();
    Terminal *t = top_numbered(24, 20, 40);
    ASSERT_EQ(t->cursor.row, 23);
    ASSERT_TRUE(term_resize(t, 1, 20));
    ASSERT_TRUE(term_resize(t, 24, 20));
    for (int i = 0; i < 40; i++) {
        char n[8];
        (void)snprintf(n, sizeof n, "L%03d", i);
        ASSERT_EQ(history_count(t, n), 1);
    }
    ASSERT_TRUE(row_is(t, 0, "L039"));
    for (int r = 1; r < 24; r++) ASSERT_TRUE(row_blank(t, r));
    term_free(t);
    TEST_END();
}

int test_anchor_top_pending_wrap_matches_bottom(void)
{
    TEST_BEGIN();
    Terminal *top = term_init(10, 20, 100);
    Terminal *bot = term_init(10, 20, 100);
    top->anchor = TERM_ANCHOR_TOP;
    const char *text = "L0\r\nL1\r\nL2\r\nL3\r\nL4\r\nL5\r\nL6\r\nL7\r\nL8\r\nabcdefghijklmnopqrst";
    feed(top, text);
    feed(bot, text);
    ASSERT_EQ(top->cursor.row, 9);
    ASSERT_EQ(top->cursor.col, 20);
    ASSERT_TRUE(term_resize(top, 10, 13));
    ASSERT_TRUE(term_resize(bot, 10, 13));
    ASSERT_EQ(top->lines_count, bot->lines_count);
    for (int r = 0; r < 10; r++) {
        char a[64], b[64];
        screen_row_text(top, r, a, sizeof a);
        screen_row_text(bot, r, b, sizeof b);
        ASSERT_STR_EQ(a, b);
        ASSERT_EQ((int)screen_row_wrapped(top, r), (int)screen_row_wrapped(bot, r));
    }
    ASSERT_EQ(top->cursor.row, bot->cursor.row);
    ASSERT_EQ(top->cursor.col, bot->cursor.col);
    term_free(top);
    term_free(bot);
    TEST_END();
}

int test_anchor_top_stale_wrapped_past_segment(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 30, 100);
    t->anchor = TERM_ANCHOR_TOP;
    feed(t, "\r\n\r\n\r\nabc");
    ASSERT_EQ(t->cursor.row, 3);
    t->lines[term_screen_to_phys(t, 4)]->wrapped = true;
    ASSERT_TRUE(term_resize(t, 10, 10));
    ASSERT_TRUE(row_is(t, 3, "abc"));
    ASSERT_TRUE(row_blank(t, 4));
    ASSERT_EQ(t->cursor.row, 3);
    ASSERT_EQ(t->cursor.col, 3);
    term_free(t);
    TEST_END();
}

/* ---- term.resize log fields and why (spec 6.2) ---- */

static bool log_begin(void)
{
    fk_reset();
    if (!fk_start(0, 0)) return false;
    DlogConfig c;
    dlog_config_defaults(&c);
    c.enabled = 1;
    for (int i = 0; i < DLOG_CAT_COUNT; i++) c.levels[i] = DLOG_LVL_DEBUG;
    dlog_apply(&c);
    return true;
}

static void log_end(void)
{
    dlog_shutdown();
    fk_free();
}

/* The last line of the log containing "term.resize ", copied to out. */
static bool last_resize_line(char *out, size_t cap)
{
    (void)dlog_pump();
    const char *text = fk_text(FK_LOG_FILE);
    const char *hit = NULL;
    if (!text) return false;
    for (const char *p = text; (p = strstr(p, " term.resize ")) != NULL; p++)
        hit = p;
    if (!hit) return false;
    const char *e = strchr(hit, '\n');
    size_t n = e ? (size_t)(e - hit) : strlen(hit);
    if (n >= cap) n = cap - 1;
    memcpy(out, hit, n);
    out[n] = '\0';
    return true;
}

int test_anchor_resize_log_fields(void)
{
    TEST_BEGIN();
    ASSERT_TRUE(log_begin());
    Terminal *t = term_init(10, 20, 100);
    t->anchor = TERM_ANCHOR_TOP;
    feed(t, "\r\n\r\n\r\n\r\n\r\nabc");
    ASSERT_EQ(t->cursor.row, 5);
    ASSERT_EQ(t->cursor.col, 3);
    ASSERT_TRUE(term_resize(t, 8, 20));
    char line[512];
    ASSERT_TRUE(last_resize_line(line, sizeof line));
    const char *head = "rows_before=10 rows=8 cols_before=20 cols=20 lines_before=";
    const char *h = strstr(line, head);
    ASSERT_NOT_NULL(h);
    const char *alt = strstr(h, " alt=0 cursor_before=5,3 cursor=");
    ASSERT_NOT_NULL(alt);
    char want[64];
    (void)snprintf(want, sizeof want, " cursor=%d,%d anchor=top dropped=0 why=other",
                   t->cursor.row, t->cursor.col);
    ASSERT_TRUE(strstr(alt, want) != NULL);
    ASSERT_TRUE(strstr(alt, " cursor=5,3 anchor=top dropped=0 why=other") != NULL);
    term_free(t);
    log_end();
    TEST_END();
}

int test_anchor_resize_why_log(void)
{
    TEST_BEGIN();
    ASSERT_TRUE(log_begin());
    char line[512];

    Terminal *t = term_init(10, 20, 100);
    t->anchor = TERM_ANCHOR_TOP;
    ASSERT_TRUE(term_resize_why(t, 12, 20, "dpi"));
    ASSERT_TRUE(last_resize_line(line, sizeof line));
    ASSERT_TRUE(strstr(line, "anchor=top dropped=0 why=dpi") != NULL);
    ASSERT_TRUE(term_resize_why(t, 11, 20, NULL));
    ASSERT_TRUE(last_resize_line(line, sizeof line));
    ASSERT_TRUE(strstr(line, "why=other") != NULL);
    term_free(t);

    Terminal *b = term_init(10, 20, 100);
    ASSERT_TRUE(term_resize_why(b, 12, 20, "zoom"));
    ASSERT_TRUE(last_resize_line(line, sizeof line));
    ASSERT_TRUE(strstr(line, "anchor=bottom") != NULL);
    ASSERT_TRUE(strstr(line, "why=zoom") != NULL);
    term_free(b);

    /* capacity overflow: 4 rows of scrollback, 30 lines narrowed to wrap */
    Terminal *o = term_init(5, 20, 4);
    for (int i = 0; i < 12; i++) {
        char l[32];
        (void)snprintf(l, sizeof l, i ? "\r\nline-number-%02d-xxx" : "line-number-%02d-xxx", i);
        feed(o, l);
    }
    const long rec_before = (long)o->lines_recycled;
    ASSERT_TRUE(term_resize_why(o, 5, 5, "sync"));
    ASSERT_TRUE(last_resize_line(line, sizeof line));
    char dwant[32];
    (void)snprintf(dwant, sizeof dwant, " dropped=%ld ", (long)o->lines_recycled - rec_before);
    ASSERT_TRUE((long)o->lines_recycled - rec_before > 0);
    ASSERT_TRUE(strstr(line, dwant) != NULL);
    ASSERT_TRUE(strstr(line, "why=sync") != NULL);
    term_free(o);
    log_end();
    TEST_END();
}

/* ---- wide pairs and marks (shared cases, top anchor) ---- */
#define RW_NAME(x) int test_anchor_top_##x
#define RW_ANCHOR TERM_ANCHOR_TOP
#include "reflow_wide_cases.h"
#undef RW_NAME
#undef RW_ANCHOR
