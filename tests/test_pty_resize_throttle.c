#include "test_framework.h"
#include "pty_resize_throttle.h"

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
