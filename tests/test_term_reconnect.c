/* tests/test_term_reconnect.c -- one terminal, two connections:
 * term_end_connection() when the first drops, term_begin_connection() before
 * the second starts (src/term/buffer.c). Native, `make test`. */

#include "test_framework.h"
#include "term.h"
#include "term_extract.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VIM "\x1b[?1049h\x1b[?1h\x1b[?2004h\x1b[?25l\x1b[1;5r\x1b[7m"

static void feed(Terminal *t, const char *s)
{
    term_process(t, s, strlen(s));
}

static void feed_lines(Terminal *t, const char *prefix, int n)
{
    char line[32];
    for (int i = 0; i < n; i++) {
        (void)snprintf(line, sizeof line, "%s%03d\r\n", prefix, i);
        feed(t, line);
    }
}

static const char *row_text(const Terminal *t, int r)
{
    static char buf[400];
    const TermRow *row = t->lines[term_screen_to_phys(t, r)];
    size_t k = 0;
    for (int c = 0; row && c < t->cols && k + 1 < sizeof buf; c++) {
        uint32_t cp = row->cells[c].codepoint;
        buf[k++] = cp == 0u ? ' ' : (char)cp;
    }
    while (k > 0 && buf[k - 1] == ' ') k--;
    buf[k] = '\0';
    return buf;
}

/* How often `needle` is in the screen and its scrollback together. */
static int count_text(const Terminal *t, const char *needle)
{
    size_t len = 0;
    char *s = term_extract_last_n_dup(t, term_logical_rows(t), &len);
    int n = 0;
    if (!s) return 0;
    for (const char *p = s; (p = strstr(p, needle)) != NULL; p += strlen(needle)) n++;
    free(s);
    return n;
}

static bool attr_is_default(const TermAttr *a)
{
    return a->fg == 0 && a->bg == 0 && a->fg_mode == COLOR_DEFAULT &&
           a->bg_mode == COLOR_DEFAULT && a->fg_index == 0 && a->bg_index == 0 &&
           a->flags == 0;
}

/* The first state a program can set that is not as term_init() leaves it, or
 * "" when all of it is. */
static const char *leftover(const Terminal *t)
{
    Terminal *f = term_init(t->rows, t->cols, 10);
    const char *bad = "";
    if (t->alt_screen_active) bad = "alternate screen";
    else if (t->scroll_top != 0 || t->scroll_bot != t->rows - 1) bad = "scroll region";
    else if (t->primary_scroll_top != 0 || t->primary_scroll_bot != t->rows - 1)
        bad = "saved scroll region";
    else if (!t->cursor.visible) bad = "hidden cursor";
    else if (t->bracketed_paste_mode) bad = "bracketed paste";
    else if (t->app_cursor_keys) bad = "application cursor keys";
    else if (t->insert_mode) bad = "insert mode";
    else if (!attr_is_default(&t->current_attr)) bad = "attributes";
    else if (memcmp(t->tab_stops, f->tab_stops, sizeof f->tab_stops) != 0) bad = "tab stops";
    else if (t->saved_cursor.row != 0 || t->saved_cursor.col != 0 || !t->saved_cursor.visible)
        bad = "saved cursor";
    else if (t->mouse.tracking != MOUSE_TRACK_NONE || t->mouse.sgr || t->mouse.utf8 ||
             t->mouse.urxvt || t->mouse.alt_scroll != t->alt_scroll_default)
        bad = "mouse";
    else if (t->state != TERM_STATE_NORMAL || t->utf8_remaining != 0 || t->after_cup_home)
        bad = "parser";
    else if (t->title[0] != '\0') bad = "title";
    else if (t->reply_len != 0) bad = "reply";
    else if (t->closed_line[0] != '\0') bad = "closed line";
    term_free(f);
    return bad;
}

int test_reconnect_resets_every_mode(void)
{
    TEST_BEGIN();
    static const char *const seq[] = {
        "\x1b[?1049h", "\x1b[2;4r", "\x1b[?25l", "\x1b[?2004h", "\x1b[?1h", "\x1b[4h",
        "\x1b[7m", "\x1b[1;2;4;5m", "\x1b[31;42m", "\x1b[38;5;200m", "\x1b[48;2;1;2;3m",
        "\x1b[3g", "\x1b[3;3H\x1bH", "\x1b[3;3H\x1b" "7", "\x1b[3;3H\x1b[s",
        "\x1b[?25l\x1b" "7\x1b[?25h",
        "\x1b[?9h", "\x1b[?1000h", "\x1b[?1002h", "\x1b[?1003h", "\x1b[?1005h",
        "\x1b[?1006h", "\x1b[?1007h", "\x1b[?1015h",
        "\x1bP", "\x1b]0;half", "\x1b[3", "\x1b[?", "\x1b(", "\xe2\x82", "\x1b[1;1H",
        "\x1b]0;vim\x07", "\x1b]10;?\x07",
        "\x1b[2;4r\x1b[?1049h\x1b[2;3r",      /* a region on each screen */
        VIM,
    };
    for (int anchor = 0; anchor < 2; anchor++) {
        for (size_t i = 0; i < sizeof seq / sizeof seq[0]; i++) {
            Terminal *t = term_init(8, 40, 100);
            term_set_default_colors(t, 0xFFFFFFu, 0);
            t->anchor = anchor ? TERM_ANCHOR_TOP : TERM_ANCHOR_BOTTOM;
            feed(t, "shell$ prog\r\n");
            feed(t, seq[i]);
            term_begin_connection(t);
            const char *bad = leftover(t);
            if (bad[0]) printf("    anchor %d, sequence %d leaves: %s\n", anchor, (int)i, bad);
            ASSERT_STR_EQ(bad, "");
            term_free(t);
        }
    }
    TEST_END();
}

/* The report: vim is running, the link drops, the tab reconnects. */
int test_reconnect_after_vim_scrolls_again(void)
{
    TEST_BEGIN();
    for (int anchor = 0; anchor < 2; anchor++) {
        Terminal *t = term_init(24, 80, 1000);
        t->anchor = anchor ? TERM_ANCHOR_TOP : TERM_ANCHOR_BOTTOM;
        feed_lines(t, "OLD", 40);
        feed(t, "$ vim" VIM "file text");
        term_end_connection(t, "[Connection lost]");
        term_begin_connection(t);
        ASSERT_STR_EQ(leftover(t), "");
        feed(t, "\r\nReconnecting...");
        feed_lines(t, "NEW", 100);
        ASSERT_TRUE(t->lines_count > 140);
        ASSERT_EQ(count_text(t, "OLD"), 40);
        ASSERT_EQ(count_text(t, "$ vim"), 1);
        ASSERT_EQ(count_text(t, "[Connection lost]"), 1);
        ASSERT_EQ(count_text(t, "Reconnecting..."), 1);
        ASSERT_EQ(count_text(t, "NEW"), 100);
        ASSERT_EQ(count_text(t, "file text"), 0);
        term_free(t);
    }
    TEST_END();
}

/* At the drop the program's last screen stays up to be read and copied. */
int test_disconnect_keeps_full_screen_program_on_view(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(6, 40, 100);
    feed(t, "$ less notes\r\n\x1b[?1049h");
    for (int r = 1; r <= 5; r++) {
        char line[32];
        (void)snprintf(line, sizeof line, "\x1b[%d;1Hpage line %d", r, r);
        feed(t, line);
    }
    feed(t, "\x1b[2;4r\x1b[4h\x1b[?25l\x1b[6;1H\x1b[7m:");     /* the cursor on the last row */
    term_end_connection(t, "[Connection lost]");
    ASSERT_TRUE(t->alt_screen_active);
    for (int r = 0; r < 5; r++) {
        char want[32];
        (void)snprintf(want, sizeof want, "page line %d", r + 1);
        ASSERT_STR_EQ(row_text(t, r), want);
    }
    ASSERT_STR_EQ(row_text(t, 5), "[Connection lost]");
    ASSERT_EQ(t->lines[term_screen_to_phys(t, 5)]->cells[0].attr.flags, 0);

    /* The window may be resized meanwhile. */
    ASSERT_TRUE(term_resize(t, 9, 30));
    term_begin_connection(t);
    ASSERT_STR_EQ(leftover(t), "");
    ASSERT_EQ(count_text(t, "$ less notes"), 1);
    ASSERT_EQ(count_text(t, "[Connection lost]"), 1);
    ASSERT_EQ(count_text(t, "page line"), 0);
    term_free(t);
    TEST_END();
}

/* A line wider than the screen is cut on the alternate screen, where wrapping
 * would scroll the program's text away, and whole on the main one. */
int test_disconnect_long_line_does_not_scroll_program(void)
{
    TEST_BEGIN();
    const char *line = "Connection closed by a-rather-long-host-name.example:23";
    Terminal *t = term_init(4, 20, 100);
    feed(t, "\x1b[?1049h\x1b[1;1Htop row\x1b[4;1Hstatus");
    term_end_connection(t, line);
    ASSERT_STR_EQ(row_text(t, 0), "top row");
    ASSERT_STR_EQ(row_text(t, 3), "Connection closed by");
    term_begin_connection(t);
    ASSERT_TRUE(term_resize(t, 4, 80));
    ASSERT_EQ(count_text(t, line), 1);
    term_free(t);

    /* longer than the terminal keeps: cut, not overrun */
    char huge[TERM_CLOSED_LINE_MAX * 2];
    memset(huge, 'x', sizeof huge - 1);
    huge[sizeof huge - 1] = '\0';
    t = term_init(4, 20, 100);
    feed(t, "\x1b[?1049h");
    term_end_connection(t, huge);
    ASSERT_EQ((int)strlen(t->closed_line), TERM_CLOSED_LINE_MAX - 1);
    term_begin_connection(t);
    ASSERT_STR_EQ(leftover(t), "");
    term_free(t);
    TEST_END();
}

/* A program that uses a scroll region on the main screen (apt's progress bar):
 * the text under the cursor is neither overwritten nor scrolled away. */
int test_disconnect_region_on_main_screen_loses_nothing(void)
{
    TEST_BEGIN();
    for (int anchor = 0; anchor < 2; anchor++) {
        Terminal *t = term_init(6, 40, 100);
        t->anchor = anchor ? TERM_ANCHOR_TOP : TERM_ANCHOR_BOTTOM;
        feed(t, "row1\r\nrow2\r\nrow3\r\nrow4\r\nrow5\x1b[6;1Hprogress 50%");
        feed(t, "\x1b[1;5r\x1b[5;5H\x1b[42m");
        term_end_connection(t, "[Connection lost]");
        term_begin_connection(t);
        ASSERT_STR_EQ(leftover(t), "");
        feed(t, "\r\nReconnecting\r\n");
        feed_lines(t, "NEW", 20);
        ASSERT_EQ(count_text(t, "row"), 5);
        ASSERT_EQ(count_text(t, "progress 50%\n[Connection lost]\n"), 1);
        ASSERT_EQ(count_text(t, "NEW"), 20);
        term_free(t);
    }
    /* the same when nothing was said at the drop */
    Terminal *t = term_init(6, 40, 100);
    feed(t, "row1\r\nrow2\r\nrow3\x1b[1;1H");
    term_begin_connection(t);
    feed(t, "\r\nReconnecting");
    ASSERT_EQ(count_text(t, "row"), 3);
    ASSERT_STR_EQ(row_text(t, 3), "Reconnecting");
    term_free(t);
    TEST_END();
}

/* The ordinary reconnect at a shell prompt looks as it always did. */
int test_reconnect_plain_shell_layout_unchanged(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(8, 40, 100);
    feed(t, "$ exit\r\nlogout\r\n");
    term_end_connection(t, "[Connection Closed]");
    term_begin_connection(t);
    feed(t, "\r\nReconnecting");
    ASSERT_STR_EQ(row_text(t, 0), "$ exit");
    ASSERT_STR_EQ(row_text(t, 1), "logout");
    ASSERT_STR_EQ(row_text(t, 2), "");
    ASSERT_STR_EQ(row_text(t, 3), "[Connection Closed]");
    ASSERT_STR_EQ(row_text(t, 4), "");
    ASSERT_STR_EQ(row_text(t, 5), "Reconnecting");
    ASSERT_EQ(t->cursor.row, 5);
    ASSERT_EQ(t->lines_count, 8);
    term_free(t);
    TEST_END();
}

/* Charsets, origin mode, no-wrap and the older alternate-screen modes are not
 * kept by this terminal, so there is nothing of theirs to carry over. */
int test_reconnect_unsupported_modes_leave_no_trace(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(4, 10, 100);
    feed(t, "\x1b(0\x1b)0\x0e\x1b[?6h\x1b[?7l\x1b[?5h\x1b[?12h\x1b[?47h\x1b[?1047h\x1b[?1048h\x1b=");
    term_begin_connection(t);
    ASSERT_STR_EQ(leftover(t), "");
    feed(t, "\x1b[1;1Hqqqqqqqqqqxx");
    ASSERT_STR_EQ(row_text(t, 0), "qqqqqqqqqq");
    ASSERT_STR_EQ(row_text(t, 1), "xx");
    term_free(t);
    TEST_END();
}

/* What belongs to the user, not to the program, stays. */
int test_reconnect_keeps_user_settings(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(4, 10, 100);
    t->ed3_clears = false;
    t->log_id = 7;
    t->anchor = TERM_ANCHOR_TOP;
    term_set_alt_scroll_default(t, true);
    term_set_default_colors(t, 0x112233u, 0x445566u);
    feed(t, "\x1b[?1007l");
    term_begin_connection(t);
    ASSERT_FALSE(t->ed3_clears);
    ASSERT_EQ((int)t->log_id, 7);
    ASSERT_EQ((int)t->anchor, (int)TERM_ANCHOR_TOP);
    ASSERT_TRUE(t->alt_scroll_default);
    ASSERT_TRUE(t->mouse.alt_scroll);
    ASSERT_TRUE(t->default_colors_set);
    ASSERT_EQ(t->default_fg, 0x112233u);
    ASSERT_EQ(t->max_scrollback, 100);
    term_begin_connection(t);                 /* twice, and nothing there */
    ASSERT_STR_EQ(leftover(t), "");
    term_begin_connection(NULL);
    term_end_connection(NULL, "x");
    term_end_connection(t, NULL);
    term_free(t);
    TEST_END();
}

/* Edit > Reset Terminal Modes on the dead tab leaves the program's screen too:
 * the line moves to the main screen then, and only once. */
int test_reset_modes_on_dead_tab_keeps_closed_line(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(6, 40, 100);
    feed(t, "$ vim" VIM "text");
    term_end_connection(t, "[Connection lost]");
    term_reset_modes(t);
    ASSERT_FALSE(t->alt_screen_active);
    ASSERT_EQ(count_text(t, "[Connection lost]"), 1);
    term_begin_connection(t);
    ASSERT_EQ(count_text(t, "[Connection lost]"), 1);
    ASSERT_EQ(count_text(t, "$ vim"), 1);
    term_free(t);
    TEST_END();
}
