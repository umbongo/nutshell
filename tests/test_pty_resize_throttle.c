#include "test_framework.h"
#include "pty_resize_throttle.h"
#include "term.h"
#include <stdio.h>
#include <string.h>

typedef struct { unsigned ms; int cols, rows; } Req;

/* The drag of the spec: twelve requests, ms after 15:55:59, rows fixed at 40. */
static const Req k_drag[12] = {
    {  91, 157, 40 }, { 135, 150, 40 }, { 171, 144, 40 }, { 202, 140, 40 },
    { 234, 136, 40 }, { 284, 132, 40 }, { 323, 130, 40 }, { 354, 128, 40 },
    { 378, 126, 40 }, { 416, 124, 40 }, { 457, 122, 40 }, { 489, 121, 40 },
};

typedef struct { unsigned ms; int cols, rows; } Send;

int test_prt_drag_with_takes_five_sends(void)
{
    TEST_BEGIN();
    PtyResizeThrottle t;
    prt_init(&t);
    Send out[32];
    int n = 0, next = 0;
    for (unsigned now = 90; now <= 520; now += 10) {
        int c, r;
        if (prt_take(&t, now, &c, &r)) { out[n].ms = now; out[n].cols = c; out[n].rows = r; n++; }
        while (next < 12 && k_drag[next].ms <= now + 9 && k_drag[next].ms >= now) {
            const Req *q = &k_drag[next++];
            if (prt_request(&t, q->cols, q->rows, q->ms)) {
                out[n].ms = q->ms; out[n].cols = q->cols; out[n].rows = q->rows; n++;
            }
        }
    }
    ASSERT_EQ(next, 12);
    ASSERT_EQ(n, 5);
    {
        int fc, fr;
        ASSERT_EQ(prt_flush(&t, 520, &fc, &fr), 0);       /* nothing left held */
    }
    ASSERT_EQ(out[0].cols, 157); ASSERT_EQ((int)out[0].ms, 91);
    ASSERT_EQ(out[1].cols, 144); ASSERT_EQ((int)out[1].ms, 200);
    ASSERT_EQ(out[2].cols, 132); ASSERT_EQ((int)out[2].ms, 300);
    ASSERT_EQ(out[3].cols, 126); ASSERT_EQ((int)out[3].ms, 400);
    ASSERT_EQ(out[4].cols, 121); ASSERT_EQ((int)out[4].ms, 500);
    for (int i = 0; i < 5; i++) ASSERT_EQ(out[i].rows, 40);
    TEST_END();
}

int test_prt_drag_no_takes_flush(void)
{
    TEST_BEGIN();
    PtyResizeThrottle t;
    prt_init(&t);
    int cols[8], n = 0;
    unsigned ms[8];
    for (int i = 0; i < 12; i++) {
        if (prt_request(&t, k_drag[i].cols, k_drag[i].rows, k_drag[i].ms)) {
            cols[n] = k_drag[i].cols; ms[n] = k_drag[i].ms; n++;
        }
    }
    ASSERT_EQ(n, 4);
    ASSERT_EQ(cols[0], 157); ASSERT_EQ((int)ms[0], 91);
    ASSERT_EQ(cols[1], 140); ASSERT_EQ((int)ms[1], 202);
    ASSERT_EQ(cols[2], 130); ASSERT_EQ((int)ms[2], 323);
    ASSERT_EQ(cols[3], 122); ASSERT_EQ((int)ms[3], 457);
    int c = 0, r = 0;
    ASSERT_EQ(prt_flush(&t, 520, &c, &r), 1);
    ASSERT_EQ(c, 121);
    ASSERT_EQ(r, 40);
    ASSERT_EQ(prt_flush(&t, 520, &c, &r), 0);
    TEST_END();
}

int test_prt_lone_request_sends_at_once(void)
{
    TEST_BEGIN();
    PtyResizeThrottle t;
    prt_init(&t);
    ASSERT_EQ(prt_request(&t, 100, 30, 0), 1);
    ASSERT_EQ(prt_request(&t, 110, 30, 500), 1);
    TEST_END();
}

int test_prt_equal_to_sent_clears_pending(void)
{
    TEST_BEGIN();
    PtyResizeThrottle t;
    prt_init(&t);
    int c = 0, r = 0;
    ASSERT_EQ(prt_request(&t, 100, 30, 0), 1);
    ASSERT_EQ(prt_request(&t, 90, 30, 20), 0);
    ASSERT_EQ(prt_request(&t, 100, 30, 40), 0);
    ASSERT_EQ(prt_take(&t, 200, &c, &r), 0);
    ASSERT_EQ(prt_flush(&t, 200, &c, &r), 0);
    ASSERT_EQ(prt_request(&t, 100, 30, 500), 0);
    TEST_END();
}

int test_prt_no_pending_no_send(void)
{
    TEST_BEGIN();
    PtyResizeThrottle t;
    int c = 0, r = 0;
    prt_init(&t);
    ASSERT_EQ(prt_take(&t, 1000, &c, &r), 0);
    ASSERT_EQ(prt_flush(&t, 1000, &c, &r), 0);
    ASSERT_EQ(prt_request(&t, 100, 30, 1000), 1);
    ASSERT_EQ(prt_take(&t, 2000, &c, &r), 0);
    ASSERT_EQ(prt_flush(&t, 2000, &c, &r), 0);
    ASSERT_EQ(prt_request(NULL, 100, 30, 0), 0);
    ASSERT_EQ(prt_request(&t, 0, 30, 5000), 0);
    ASSERT_EQ(prt_request(&t, 100, -1, 5000), 0);
    ASSERT_EQ(prt_take(NULL, 0, &c, &r), 0);
    ASSERT_EQ(prt_flush(NULL, 0, &c, &r), 0);
    TEST_END();
}

int test_prt_init_first_request_sends(void)
{
    TEST_BEGIN();
    PtyResizeThrottle t;
    prt_init(&t);
    ASSERT_EQ(prt_request(&t, 80, 24, 7), 1);
    TEST_END();
}

int test_prt_wraps_at_2_32(void)
{
    TEST_BEGIN();
    PtyResizeThrottle t;
    int c = 0, r = 0;
    prt_init(&t);
    ASSERT_EQ(prt_request(&t, 100, 30, 0xFFFFFFF0u), 1);
    ASSERT_EQ(prt_request(&t, 95, 30, 0xFFFFFFF8u), 0);   /* +8 ms, before the wrap */
    ASSERT_EQ(prt_request(&t, 90, 30, 0x10u), 0);
    ASSERT_EQ(prt_take(&t, 0x50u, &c, &r), 0);
    ASSERT_EQ(prt_take(&t, 0x54u, &c, &r), 1);
    ASSERT_EQ(c, 90);
    ASSERT_EQ(r, 30);
    TEST_END();
}

int test_prt_init_forgets_last_sent(void)
{
    TEST_BEGIN();
    PtyResizeThrottle t;
    prt_init(&t);
    ASSERT_EQ(prt_request(&t, 100, 30, 0), 1);
    prt_init(&t);
    ASSERT_EQ(prt_request(&t, 100, 30, 10), 1);
    TEST_END();
}

/* ---- the terminal takes a size when ConPTY is sent it ---------------------- */

/* A window 120 columns wide over a stand-in for ConPTY, whose screen is `host`
 * and which answers each size with a repaint of it, one line feed per row and
 * 30 ms later (what conhost sends: 2026-10-19-conpty-resize-probe-report.md). */
typedef struct {
    Terminal *term, *host;
    PtyResizeThrottle thr;
    int      follow;               /* 1 as the window does it, 0 the terminal at once */
    unsigned now;
    unsigned frame_at[8];
    char     frame[8][4096];
    int      n_frames, next_frame;
} ResizeRig;

static void rig_feed(ResizeRig *g, const char *s)
{
    term_process(g->term, s, strlen(s));
    term_process(g->host, s, strlen(s));
}

static int rig_term(void *ctx, int cols, int rows)
{
    ResizeRig *g = ctx;
    return g->follow ? term_resize(g->term, rows, cols) : 1;
}

/* Appends s to the frame f, which holds *n characters; what does not fit is
 * left out whole. */
static void frame_put(char *f, size_t *n, const char *s, size_t len)
{
    if (len >= 4096u - *n) return;
    memcpy(f + *n, s, len);
    *n += len;
    f[*n] = '\0';
}

static void rig_send(void *ctx, int cols, int rows)
{
    ResizeRig *g = ctx;
    (void)term_resize(g->host, rows, cols);
    char *f = g->frame[g->n_frames];
    char home[64];
    size_t n = 0;
    frame_put(f, &n, "\x1b[?25l\x1b[H", 9);
    for (int r = 0; r < rows; r++) {
        const TermRow *row = g->host->lines[term_screen_to_phys(g->host, r)];
        for (int c = 0; c < row->len && row->cells[c].codepoint; c++) {
            const char ch = (char)row->cells[c].codepoint;
            frame_put(f, &n, &ch, 1);
        }
        frame_put(f, &n, "\x1b[K\r\n", r + 1 < rows ? 5 : 3);
    }
    (void)snprintf(home, sizeof(home), "\x1b[%d;%dH\x1b[?25h",
                   g->host->cursor.row + 1, g->host->cursor.col + 1);
    frame_put(f, &n, home, strlen(home));
    g->frame_at[g->n_frames++] = g->now + 30u;
}

static const PrtPair k_rig = { rig_term, rig_send };

static void rig_tick(ResizeRig *g, unsigned now)
{
    g->now = now;
    (void)prt_pair_take(&g->thr, now, 0, &k_rig, g);
    while (g->next_frame < g->n_frames && g->frame_at[g->next_frame] <= now) {
        const char *f = g->frame[g->next_frame++];
        term_process(g->term, f, strlen(f));
    }
}

/* Runs the window through rows[0..n), a step every 7 ms, then lets it settle.
 * Returns how many of the lines N1..N120 the terminal then holds. */
static int rig_lines(int follow, const int *rows, int n, int *in_order)
{
    static ResizeRig g;
    memset(&g, 0, sizeof(g));
    g.follow = follow;
    prt_init(&g.thr);
    g.term = term_init(37, 120, 1000);
    g.host = term_init(37, 120, 1000);
    g.term->anchor = g.host->anchor = TERM_ANCHOR_TOP;
    for (int i = 1; i <= 120; i++) {
        char line[16];
        (void)snprintf(line, sizeof(line), "N%d\r\n", i);
        rig_feed(&g, line);
    }
    rig_feed(&g, "C:\\>");
    unsigned now = 1000;
    (void)prt_request(&g.thr, 120, 37, 0);
    for (int i = 0; i < n; i++, now += 7) {
        rig_tick(&g, now);
        if (!g.follow) (void)term_resize(g.term, rows[i], 120);
        (void)prt_pair_request(&g.thr, 120, rows[i], now, &k_rig, &g);
    }
    for (unsigned end = now + 400; now < end; now += 10) rig_tick(&g, now);

    int found = 0;
    *in_order = 1;
    for (int i = 0; i < g.term->lines_count; i++) {
        const TermRow *row = g.term->lines[(g.term->lines_start + i) % g.term->lines_capacity];
        if (!row || row->len < 2 || row->cells[0].codepoint != 'N') continue;
        int v = 0;
        for (int c = 1; c < row->len && row->cells[c].codepoint; c++)
            v = v * 10 + (int)row->cells[c].codepoint - '0';
        if (v != ++found) *in_order = 0;
    }
    term_free(g.term);
    term_free(g.host);
    return found;
}

int test_prt_terminal_follows_sends_keeps_lines_once(void)
{
    TEST_BEGIN();
    static const int k_down[5] = { 35, 32, 29, 27, 24 };             /* the harness's burst */
    static const int k_back[4] = { 33, 25, 29, 37 };                 /* down and back in one interval */
    static const int k_down_up[10] = { 35, 32, 29, 27, 24, 27, 29, 32, 35, 37 };
    int order = 0;
    ASSERT_EQ(rig_lines(1, k_down, 5, &order), 120);
    ASSERT_TRUE(order);
    ASSERT_EQ(rig_lines(1, k_back, 4, &order), 120);
    ASSERT_TRUE(order);
    ASSERT_EQ(rig_lines(1, k_down_up, 10, &order), 120);
    ASSERT_TRUE(order);
    /* The rig sees the fault: a terminal that takes every size at once gets
     * the repaint for 35 rows on 24, which scrolls 11 lines in twice. */
    ASSERT_EQ(rig_lines(0, k_down, 5, &order), 131);
    ASSERT_FALSE(order);
    TEST_END();
}

/* ---- the pair: what the window calls for a local shell --------------------- */

typedef struct { int refuse, terms, sends, cols, rows; } PairLog;

static int log_term(void *ctx, int cols, int rows)
{
    PairLog *l = ctx;
    if (l->refuse) return 0;
    l->terms++;
    l->cols = cols;
    l->rows = rows;
    return 1;
}

static void log_send(void *ctx, int cols, int rows)
{
    PairLog *l = ctx;
    (void)cols;
    (void)rows;
    l->sends++;
}

int test_prt_pair_holds_the_terminal_with_the_send(void)
{
    TEST_BEGIN();
    static const PrtPair pair = { log_term, log_send };
    PairLog l = { 0, 0, 0, 0, 0 };
    PtyResizeThrottle t;
    prt_init(&t);
    ASSERT_EQ(prt_pair_request(&t, 120, 37, 1000, &pair, &l), 1);
    /* inside the interval neither moves */
    ASSERT_EQ(prt_pair_request(&t, 120, 30, 1010, &pair, &l), 0);
    ASSERT_EQ(prt_pair_take(&t, 1050, 0, &pair, &l), 0);
    ASSERT_EQ(l.terms, 1);
    ASSERT_EQ(l.sends, 1);
    ASSERT_EQ(l.rows, 37);
    ASSERT_EQ(prt_pair_take(&t, 1100, 0, &pair, &l), 1);
    ASSERT_EQ(l.rows, 30);
    ASSERT_EQ(l.sends, 2);
    /* the end of a drag does not wait */
    ASSERT_EQ(prt_pair_request(&t, 100, 24, 1110, &pair, &l), 0);
    ASSERT_EQ(prt_pair_take(&t, 1111, 1, &pair, &l), 1);
    ASSERT_EQ(l.cols, 100);
    ASSERT_EQ(l.sends, 3);
    TEST_END();
}

int test_prt_pair_sends_nothing_the_terminal_refused(void)
{
    TEST_BEGIN();
    static const PrtPair pair = { log_term, log_send };
    PairLog l = { 1, 0, 0, 0, 0 };
    PtyResizeThrottle t;
    prt_init(&t);
    ASSERT_EQ(prt_pair_request(&t, 120, 37, 1000, &pair, &l), 0);
    ASSERT_EQ(l.sends, 0);
    /* the same size again is not taken for one already sent */
    l.refuse = 0;
    ASSERT_EQ(prt_pair_request(&t, 120, 37, 1001, &pair, &l), 1);
    ASSERT_EQ(l.sends, 1);
    TEST_END();
}
