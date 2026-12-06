/* tests/test_mouse_report.c */
#include "test_framework.h"
#include "mouse_report.h"
#include <string.h>

static int bytes_eq(const char *out, size_t len, const char *expect, size_t elen)
{
    return len == elen && memcmp(out, expect, elen) == 0;
}
#define BEQ(out, n, lit) bytes_eq((out), (n), (lit), sizeof(lit) - 1)

static MouseEvent ev(MouseEvKind kind, int button, int row, int col)
{
    MouseEvent e;
    memset(&e, 0, sizeof(e));
    e.kind = kind; e.button = button; e.row = row; e.col = col;
    return e;
}

static void modes_with(MouseModes *m, int tracking_mode, bool sgr)
{
    mouse_modes_reset(m, true);
    mouse_modes_set(m, tracking_mode, true);
    if (sgr) mouse_modes_set(m, 1006, true);
}

int test_mouse_modes_defaults(void)
{
    TEST_BEGIN();
    MouseModes m;
    memset(&m, 0xAA, sizeof(m));
    mouse_modes_reset(&m, true);
    ASSERT_EQ(m.tracking, MOUSE_TRACK_NONE);
    ASSERT_TRUE(!m.sgr);
    ASSERT_TRUE(!m.utf8);
    ASSERT_TRUE(!m.urxvt);
    ASSERT_TRUE(m.alt_scroll);
    mouse_modes_reset(&m, false);
    ASSERT_TRUE(!m.alt_scroll);
    ASSERT_EQ(m.tracking, MOUSE_TRACK_NONE);
    TEST_END();
}

int test_mouse_modes_last_set_wins(void)
{
    TEST_BEGIN();
    MouseModes m;
    mouse_modes_reset(&m, true);
    ASSERT_TRUE(mouse_modes_set(&m, 1000, true));
    ASSERT_EQ(m.tracking, MOUSE_TRACK_NORMAL);
    ASSERT_TRUE(mouse_modes_set(&m, 1003, true));
    ASSERT_EQ(m.tracking, MOUSE_TRACK_ANY);
    ASSERT_TRUE(mouse_modes_set(&m, 1000, false));
    ASSERT_EQ(m.tracking, MOUSE_TRACK_NONE);
    mouse_modes_set(&m, 9, true);
    ASSERT_EQ(m.tracking, MOUSE_TRACK_X10);
    mouse_modes_set(&m, 1002, true);
    ASSERT_EQ(m.tracking, MOUSE_TRACK_BUTTON);
    mouse_modes_set(&m, 1002, false);
    ASSERT_EQ(m.tracking, MOUSE_TRACK_NONE);
    mouse_modes_set(&m, 1006, true);
    mouse_modes_set(&m, 1005, true);
    mouse_modes_set(&m, 1015, true);
    mouse_modes_set(&m, 1007, false);
    ASSERT_TRUE(m.sgr && m.utf8 && m.urxvt && !m.alt_scroll);
    mouse_modes_set(&m, 1006, false);
    ASSERT_TRUE(!m.sgr);
    TEST_END();
}

int test_mouse_modes_unknown(void)
{
    TEST_BEGIN();
    MouseModes m, before;
    mouse_modes_reset(&m, true);
    mouse_modes_set(&m, 1002, true);
    before = m;
    ASSERT_TRUE(!mouse_modes_set(&m, 1004, true));
    ASSERT_TRUE(memcmp(&m, &before, sizeof(m)) == 0);
    ASSERT_TRUE(mouse_modes_set(&m, 1001, true));
    ASSERT_TRUE(memcmp(&m, &before, sizeof(m)) == 0);
    ASSERT_TRUE(mouse_modes_set(&m, 1001, false));
    ASSERT_TRUE(memcmp(&m, &before, sizeof(m)) == 0);
    TEST_END();
}

int test_mouse_route_table(void)
{
    TEST_BEGIN();
    MouseModes m;
    MouseTracker t;
    MouseEvent p = ev(MOUSE_EV_PRESS, 0, 1, 1);
    MouseEvent r = ev(MOUSE_EV_RELEASE, 0, 1, 1);
    MouseEvent mo = ev(MOUSE_EV_MOTION, 0, 1, 1);
    MouseEvent w = ev(MOUSE_EV_WHEEL, 0, 1, 1);
    char out[MOUSE_REPORT_MAX];

    memset(&t, 0, sizeof(t));
    modes_with(&m, 1000, true);
    ASSERT_TRUE(mouse_reporting(&m, true));
    ASSERT_TRUE(!mouse_reporting(&m, false));
    ASSERT_EQ(mouse_route(&m, &t, &p, false, false, true), MOUSE_ROUTE_REPORT);
    ASSERT_EQ(mouse_route(&m, &t, &p, true, false, true), MOUSE_ROUTE_LOCAL);
    ASSERT_EQ(mouse_route(&m, &t, &p, false, false, false), MOUSE_ROUTE_LOCAL);
    ASSERT_EQ(mouse_route(&m, &t, &w, false, false, true), MOUSE_ROUTE_REPORT);
    ASSERT_EQ(mouse_route(&m, &t, &w, true, false, true), MOUSE_ROUTE_LOCAL);
    /* motion: not ANY and nothing held -> LOCAL */
    ASSERT_EQ(mouse_route(&m, &t, &mo, false, false, true), MOUSE_ROUTE_LOCAL);
    /* release without a reported press -> LOCAL */
    ASSERT_EQ(mouse_route(&m, &t, &r, false, false, true), MOUSE_ROUTE_LOCAL);
    /* press reported, then release follows it even with Shift */
    ASSERT_TRUE(mouse_report_event(&t, &m, &p, out, sizeof(out)) > 0);
    ASSERT_EQ(mouse_route(&m, &t, &r, true, false, true), MOUSE_ROUTE_REPORT);
    /* a held button makes motion REPORT, even with Shift */
    ASSERT_EQ(mouse_route(&m, &t, &mo, true, false, true), MOUSE_ROUTE_REPORT);
    /* other button's release is not ours */
    r.button = 2;
    ASSERT_EQ(mouse_route(&m, &t, &r, false, false, true), MOUSE_ROUTE_LOCAL);
    /* ANY motion with nothing held */
    memset(&t, 0, sizeof(t));
    modes_with(&m, 1003, true);
    ASSERT_EQ(mouse_route(&m, &t, &mo, false, false, true), MOUSE_ROUTE_REPORT);
    ASSERT_EQ(mouse_route(&m, &t, &mo, true, false, true), MOUSE_ROUTE_LOCAL);
    /* a release with no button held is LOCAL */
    r.button = 0;
    ASSERT_EQ(mouse_route(&m, &t, &r, false, false, true), MOUSE_ROUTE_LOCAL);
    TEST_END();
}

int test_mouse_route_wheel_arrows(void)
{
    TEST_BEGIN();
    MouseModes m;
    MouseTracker t;
    MouseEvent w = ev(MOUSE_EV_WHEEL, 1, 0, 0);
    memset(&t, 0, sizeof(t));
    mouse_modes_reset(&m, true);
    ASSERT_EQ(mouse_route(&m, &t, &w, false, true, true), MOUSE_ROUTE_ARROWS);
    ASSERT_EQ(mouse_route(&m, &t, &w, true, true, true), MOUSE_ROUTE_LOCAL);
    ASSERT_EQ(mouse_route(&m, &t, &w, false, false, true), MOUSE_ROUTE_LOCAL);
    mouse_modes_set(&m, 1007, false);
    ASSERT_EQ(mouse_route(&m, &t, &w, false, true, true), MOUSE_ROUTE_LOCAL);
    TEST_END();
}

int test_mouse_encode_sgr(void)
{
    TEST_BEGIN();
    MouseModes m;
    MouseTracker t;
    char out[MOUSE_REPORT_MAX];
    size_t n;
    MouseEvent e;
    memset(&t, 0, sizeof(t));
    modes_with(&m, 1000, true);

    e = ev(MOUSE_EV_PRESS, 0, 4, 9);
    n = mouse_report_event(&t, &m, &e, out, sizeof(out));
    ASSERT_TRUE(BEQ(out, n, "\x1b[<0;10;5M"));
    e = ev(MOUSE_EV_RELEASE, 0, 4, 9);
    n = mouse_report_event(&t, &m, &e, out, sizeof(out));
    ASSERT_TRUE(BEQ(out, n, "\x1b[<0;10;5m"));
    e = ev(MOUSE_EV_PRESS, 2, 4, 9);
    e.ctrl = true;
    n = mouse_report_event(&t, &m, &e, out, sizeof(out));
    ASSERT_TRUE(BEQ(out, n, "\x1b[<18;10;5M"));
    e = ev(MOUSE_EV_WHEEL, 1, 4, 9);
    e.alt = true;
    n = mouse_report_event(&t, &m, &e, out, sizeof(out));
    ASSERT_TRUE(BEQ(out, n, "\x1b[<73;10;5M"));
    ASSERT_EQ(t.buttons_down, 1u << 2);   /* wheel touched no bit */
    TEST_END();
}

int test_mouse_encode_default(void)
{
    TEST_BEGIN();
    MouseModes m;
    MouseTracker t;
    char out[MOUSE_REPORT_MAX];
    size_t n;
    MouseEvent e = ev(MOUSE_EV_PRESS, 0, 0, 0);
    memset(&t, 0, sizeof(t));
    modes_with(&m, 1000, false);
    n = mouse_report_event(&t, &m, &e, out, sizeof(out));
    ASSERT_TRUE(BEQ(out, n, "\x1b[M" "\x20\x21\x21"));
    e = ev(MOUSE_EV_RELEASE, 0, 0, 0);
    n = mouse_report_event(&t, &m, &e, out, sizeof(out));
    ASSERT_TRUE(BEQ(out, n, "\x1b[M" "\x23\x21\x21"));
    TEST_END();
}

int test_mouse_encode_default_limit(void)
{
    TEST_BEGIN();
    MouseModes m;
    MouseTracker t;
    char out[MOUSE_REPORT_MAX];
    size_t n;
    MouseEvent e = ev(MOUSE_EV_PRESS, 0, 0, 223);
    memset(&t, 0, sizeof(t));
    modes_with(&m, 1000, false);
    n = mouse_report_event(&t, &m, &e, out, sizeof(out));
    ASSERT_EQ(n, 0u);
    e = ev(MOUSE_EV_PRESS, 0, 0, 222);
    n = mouse_report_event(&t, &m, &e, out, sizeof(out));
    ASSERT_TRUE(BEQ(out, n, "\x1b[M\x20\xff\x21"));
    ASSERT_EQ(n, 6u);
    TEST_END();
}

int test_mouse_x10_filter(void)
{
    TEST_BEGIN();
    MouseModes m;
    MouseTracker t;
    char out[MOUSE_REPORT_MAX];
    size_t n;
    MouseEvent e = ev(MOUSE_EV_PRESS, 0, 0, 0);
    memset(&t, 0, sizeof(t));
    modes_with(&m, 9, true);
    e.ctrl = true; e.alt = true;
    n = mouse_report_event(&t, &m, &e, out, sizeof(out));
    ASSERT_TRUE(BEQ(out, n, "\x1b[<0;1;1M"));
    ASSERT_EQ(t.buttons_down, 1u);
    e = ev(MOUSE_EV_RELEASE, 0, 0, 0);
    n = mouse_report_event(&t, &m, &e, out, sizeof(out));
    ASSERT_EQ(n, 0u);
    ASSERT_EQ(t.buttons_down, 0u);
    e = ev(MOUSE_EV_MOTION, 0, 0, 1);
    n = mouse_report_event(&t, &m, &e, out, sizeof(out));
    ASSERT_EQ(n, 0u);
    TEST_END();
}

int test_mouse_motion_modes(void)
{
    TEST_BEGIN();
    MouseModes m;
    MouseTracker t;
    char out[MOUSE_REPORT_MAX];
    size_t n;
    MouseEvent mo = ev(MOUSE_EV_MOTION, 0, 1, 2);
    MouseEvent p = ev(MOUSE_EV_PRESS, 0, 0, 0);

    memset(&t, 0, sizeof(t));
    modes_with(&m, 1000, true);
    mouse_report_event(&t, &m, &p, out, sizeof(out));
    n = mouse_report_event(&t, &m, &mo, out, sizeof(out));
    ASSERT_EQ(n, 0u);                       /* NORMAL: no motion */

    memset(&t, 0, sizeof(t));
    modes_with(&m, 1002, true);
    mouse_report_event(&t, &m, &p, out, sizeof(out));
    n = mouse_report_event(&t, &m, &mo, out, sizeof(out));
    ASSERT_TRUE(BEQ(out, n, "\x1b[<32;3;2M"));
    n = mouse_report_event(&t, &m, &mo, out, sizeof(out));
    ASSERT_EQ(n, 0u);                       /* same cell */

    memset(&t, 0, sizeof(t));
    n = mouse_report_event(&t, &m, &mo, out, sizeof(out));
    ASSERT_EQ(n, 0u);                       /* BUTTON, nothing held */

    memset(&t, 0, sizeof(t));
    modes_with(&m, 1003, true);
    n = mouse_report_event(&t, &m, &mo, out, sizeof(out));
    ASSERT_TRUE(BEQ(out, n, "\x1b[<35;3;2M"));
    TEST_END();
}

int test_mouse_tracker_release_once(void)
{
    TEST_BEGIN();
    MouseModes m;
    MouseTracker t;
    char out[MOUSE_REPORT_MAX];
    size_t n;
    MouseEvent a = ev(MOUSE_EV_PRESS, 0, 1, 1);
    MouseEvent b = ev(MOUSE_EV_PRESS, 1, 2, 3);
    memset(&t, 0, sizeof(t));
    modes_with(&m, 1000, true);
    mouse_report_event(&t, &m, &a, out, sizeof(out));
    mouse_report_event(&t, &m, &b, out, sizeof(out));
    n = mouse_report_release_all(&t, &m, out, sizeof(out));
    ASSERT_TRUE(BEQ(out, n, "\x1b[<0;4;3m" "\x1b[<1;4;3m"));
    ASSERT_EQ(t.buttons_down, 0u);
    n = mouse_report_release_all(&t, &m, out, sizeof(out));
    ASSERT_EQ(n, 0u);
    TEST_END();
}

int test_mouse_tracker_motion_after_forget_cell(void)
{
    TEST_BEGIN();
    MouseModes m;
    MouseTracker t;
    char out[MOUSE_REPORT_MAX];
    MouseEvent e;
    memset(&t, 0, sizeof(t));
    modes_with(&m, 1002, true);
    e = ev(MOUSE_EV_PRESS, 0, 5, 5);
    ASSERT_TRUE(mouse_report_event(&t, &m, &e, out, sizeof(out)) > 0);
    e = ev(MOUSE_EV_MOTION, 0, 5, 6);
    ASSERT_TRUE(mouse_report_event(&t, &m, &e, out, sizeof(out)) > 0);
    mouse_tracker_forget(&t);
    ASSERT_EQ(t.buttons_down, 0u);
    ASSERT_TRUE(!t.have_last);
    e = ev(MOUSE_EV_MOTION, 0, 5, 7);
    ASSERT_EQ(mouse_report_event(&t, &m, &e, out, sizeof(out)), 0u);
    e = ev(MOUSE_EV_PRESS, 0, 5, 7);
    ASSERT_TRUE(mouse_report_event(&t, &m, &e, out, sizeof(out)) > 0);
    e = ev(MOUSE_EV_MOTION, 0, 5, 7);
    ASSERT_EQ(mouse_report_event(&t, &m, &e, out, sizeof(out)), 0u);
    e = ev(MOUSE_EV_MOTION, 0, 5, 8);
    ASSERT_TRUE(mouse_report_event(&t, &m, &e, out, sizeof(out)) > 0);
    TEST_END();
}

int test_mouse_release_all_tracking_off(void)
{
    TEST_BEGIN();
    MouseModes m;
    MouseTracker t;
    char out[MOUSE_REPORT_MAX];
    MouseEvent e = ev(MOUSE_EV_PRESS, 0, 1, 1);
    memset(&t, 0, sizeof(t));
    modes_with(&m, 1000, true);
    ASSERT_TRUE(mouse_report_event(&t, &m, &e, out, sizeof(out)) > 0);
    ASSERT_TRUE(t.buttons_down != 0);
    mouse_modes_set(&m, 1000, false);
    ASSERT_EQ(mouse_report_release_all(&t, &m, out, sizeof(out)), 0u);
    ASSERT_EQ(t.buttons_down, 0u);
    TEST_END();
}

int test_mouse_encode_small_buffer(void)
{
    TEST_BEGIN();
    MouseModes m;
    MouseTracker t;
    char out[4];
    MouseEvent e = ev(MOUSE_EV_PRESS, 0, 4, 9);
    memset(&t, 0, sizeof(t));
    modes_with(&m, 1000, true);
    ASSERT_EQ(mouse_report_event(&t, &m, &e, out, sizeof(out)), 0u);
    TEST_END();
}

int test_mouse_release_clears_bit_when_nothing_sent(void)
{
    TEST_BEGIN();
    MouseModes m;
    MouseTracker t;
    char out[MOUSE_REPORT_MAX];
    MouseEvent e;

    /* tracking reset while held: the next event forgets the buttons */
    memset(&t, 0, sizeof(t));
    modes_with(&m, 1000, true);
    e = ev(MOUSE_EV_PRESS, 0, 1, 1);
    ASSERT_TRUE(mouse_report_event(&t, &m, &e, out, sizeof(out)) > 0);
    mouse_modes_set(&m, 1000, false);
    e = ev(MOUSE_EV_RELEASE, 0, 1, 1);
    ASSERT_EQ(mouse_report_event(&t, &m, &e, out, sizeof(out)), 0u);
    ASSERT_EQ(t.buttons_down, 0u);
    ASSERT_TRUE(!t.have_last);

    /* default encoding: release past the 223 limit is clamped, bit clears */
    memset(&t, 0, sizeof(t));
    modes_with(&m, 1000, false);
    e = ev(MOUSE_EV_PRESS, 0, 1, 1);
    ASSERT_TRUE(mouse_report_event(&t, &m, &e, out, sizeof(out)) > 0);
    e = ev(MOUSE_EV_RELEASE, 0, 1, 223);
    ASSERT_EQ(mouse_report_event(&t, &m, &e, out, sizeof(out)), 6u);
    ASSERT_EQ((unsigned char)out[4], 255u);
    ASSERT_EQ(t.buttons_down, 0u);
    TEST_END();
}

int test_mouse_default_release_clamped(void)
{
    TEST_BEGIN();
    MouseModes m;
    MouseTracker t;
    char out[MOUSE_REPORT_MAX];
    MouseEvent e;

    memset(&t, 0, sizeof(t));
    modes_with(&m, 1000, false);
    e = ev(MOUSE_EV_PRESS, 0, 5, 222);
    ASSERT_EQ(mouse_report_event(&t, &m, &e, out, sizeof(out)), 6u);
    e = ev(MOUSE_EV_RELEASE, 0, 5, 300);
    ASSERT_EQ(mouse_report_event(&t, &m, &e, out, sizeof(out)), 6u);
    ASSERT_EQ(out[0], '\x1b');
    ASSERT_EQ(out[1], '[');
    ASSERT_EQ(out[2], 'M');
    ASSERT_EQ(out[3], '\x23');
    ASSERT_EQ((unsigned char)out[4], 255u);
    ASSERT_EQ((unsigned char)out[5], 32u + 6u);
    ASSERT_EQ(t.buttons_down, 0u);

    /* a press or motion past the limit is still dropped */
    e = ev(MOUSE_EV_PRESS, 0, 5, 300);
    ASSERT_EQ(mouse_report_event(&t, &m, &e, out, sizeof(out)), 0u);
    TEST_END();
}

int test_mouse_clamped_release_stores_clamped_cell(void)
{
    TEST_BEGIN();
    MouseModes m;
    MouseTracker t;
    char out[MOUSE_REPORT_MAX];
    MouseEvent e;

    memset(&t, 0, sizeof(t));
    modes_with(&m, 1003, false);
    e = ev(MOUSE_EV_PRESS, 0, 5, 222);
    ASSERT_EQ(mouse_report_event(&t, &m, &e, out, sizeof(out)), 6u);
    e = ev(MOUSE_EV_RELEASE, 0, 5, 300);
    ASSERT_EQ(mouse_report_event(&t, &m, &e, out, sizeof(out)), 6u);
    ASSERT_EQ(t.last_col, 222);
    ASSERT_EQ(t.last_row, 5);
    /* the program already sits at the limit: motion there is a repeat */
    e = ev(MOUSE_EV_MOTION, 0, 5, 222);
    ASSERT_EQ(mouse_report_event(&t, &m, &e, out, sizeof(out)), 0u);
    /* SGR keeps the true cell */
    memset(&t, 0, sizeof(t));
    modes_with(&m, 1003, true);
    e = ev(MOUSE_EV_PRESS, 0, 5, 10);
    mouse_report_event(&t, &m, &e, out, sizeof(out));
    e = ev(MOUSE_EV_RELEASE, 0, 5, 300);
    ASSERT_TRUE(mouse_report_event(&t, &m, &e, out, sizeof(out)) > 0);
    ASSERT_EQ(t.last_col, 300);
    TEST_END();
}

int test_mouse_two_held_buttons_motion_uses_lowest(void)
{
    TEST_BEGIN();
    MouseModes m;
    MouseTracker t;
    char out[MOUSE_REPORT_MAX];
    size_t n;
    MouseEvent p0 = ev(MOUSE_EV_PRESS, 0, 0, 0);
    MouseEvent p2 = ev(MOUSE_EV_PRESS, 2, 0, 0);
    MouseEvent r0 = ev(MOUSE_EV_RELEASE, 0, 0, 0);
    MouseEvent mo = ev(MOUSE_EV_MOTION, 0, 1, 2);

    memset(&t, 0, sizeof(t));
    modes_with(&m, 1002, true);
    mouse_report_event(&t, &m, &p0, out, sizeof(out));
    mouse_report_event(&t, &m, &p2, out, sizeof(out));
    n = mouse_report_event(&t, &m, &mo, out, sizeof(out));
    ASSERT_TRUE(BEQ(out, n, "\x1b[<32;3;2M"));       /* left is the lowest */
    mouse_report_event(&t, &m, &r0, out, sizeof(out));
    mo.row = 2;
    n = mouse_report_event(&t, &m, &mo, out, sizeof(out));
    ASSERT_TRUE(BEQ(out, n, "\x1b[<34;3;3M"));       /* right remains */
    TEST_END();
}

int test_mouse_default_encoding_modifiers_on_release_and_motion(void)
{
    TEST_BEGIN();
    MouseModes m;
    MouseTracker t;
    char out[MOUSE_REPORT_MAX];
    size_t n;
    MouseEvent e;

    memset(&t, 0, sizeof(t));
    modes_with(&m, 1002, false);
    e = ev(MOUSE_EV_PRESS, 0, 0, 0);
    mouse_report_event(&t, &m, &e, out, sizeof(out));
    /* motion with the left button held and Ctrl: 32 + 0 + 16 */
    e = ev(MOUSE_EV_MOTION, 0, 0, 1);
    e.ctrl = true;
    n = mouse_report_event(&t, &m, &e, out, sizeof(out));
    ASSERT_TRUE(BEQ(out, n, "\x1b[MP\x22\x21"));
    /* release with Ctrl: 3 + 16 */
    e = ev(MOUSE_EV_RELEASE, 0, 0, 1);
    e.ctrl = true;
    n = mouse_report_event(&t, &m, &e, out, sizeof(out));
    ASSERT_TRUE(BEQ(out, n, "\x1b[M3\x22\x21"));
    /* any-event motion with nothing held and Alt: 32 + 3 + 8 */
    memset(&t, 0, sizeof(t));
    modes_with(&m, 1003, false);
    e = ev(MOUSE_EV_MOTION, 0, 0, 1);
    e.alt = true;
    n = mouse_report_event(&t, &m, &e, out, sizeof(out));
    ASSERT_TRUE(BEQ(out, n, "\x1b[MK\x22\x21"));
    /* release with Alt: 3 + 8 */
    memset(&t, 0, sizeof(t));
    modes_with(&m, 1000, false);
    e = ev(MOUSE_EV_PRESS, 1, 0, 0);
    mouse_report_event(&t, &m, &e, out, sizeof(out));
    e = ev(MOUSE_EV_RELEASE, 1, 0, 0);
    e.alt = true;
    n = mouse_report_event(&t, &m, &e, out, sizeof(out));
    ASSERT_TRUE(BEQ(out, n, "\x1b[M+!!"));
    TEST_END();
}

int test_mouse_route_wheel_setting_nothing(void)
{
    TEST_BEGIN();
    MouseModes m;
    MouseTracker t;
    MouseEvent w = ev(MOUSE_EV_WHEEL, 1, 0, 0);
    memset(&t, 0, sizeof(t));
    mouse_modes_reset(&m, false);            /* "Do nothing", the default */
    ASSERT_EQ(mouse_route(&m, &t, &w, false, true, true), MOUSE_ROUTE_LOCAL);
    ASSERT_EQ(mouse_route(&m, &t, &w, true, true, true), MOUSE_ROUTE_LOCAL);
    mouse_modes_set(&m, 1007, true);         /* the host asks for arrows */
    ASSERT_EQ(mouse_route(&m, &t, &w, false, true, true), MOUSE_ROUTE_ARROWS);
    ASSERT_EQ(mouse_route(&m, &t, &w, true, true, true), MOUSE_ROUTE_LOCAL);
    mouse_modes_set(&m, 1007, false);
    ASSERT_EQ(mouse_route(&m, &t, &w, false, true, true), MOUSE_ROUTE_LOCAL);
    /* real tracking is untouched by the setting */
    mouse_modes_set(&m, 1000, true);
    ASSERT_EQ(mouse_route(&m, &t, &w, false, true, true), MOUSE_ROUTE_REPORT);
    TEST_END();
}
