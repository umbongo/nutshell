/* tests/test_link_watch.c -- src/core/link_watch.c on a fake clock: a server
 * that answers keepalives (or does not), a poll tick every 100 ms, and gaps in
 * the ticks where the PC slept or the UI thread was blocked. Native. */

#include "test_framework.h"
#include "link_watch.h"
#include "ssh_timeout.h"
#include "input_stall.h"

#define TICK 100u
#define MIN  60000u
#define HOUR 3600000u

typedef struct {
    LinkWatch lw;
    uint32_t  now;
    uint64_t  rx;
    int       alive;       /* the server answers */
    uint32_t  rtt;
    uint32_t  ka_sent;     /* tick of the last keepalive */
    int64_t   ahead;       /* ms the PC's clock was set back since then: libssh2 waits
                            * for its clock to pass the last keepalive's time again */
    int       held;        /* ticks at which the watch saw that */
    int       ka_count;
    int       pending;     /* an answer is on its way, due at `due` */
    uint32_t  due;
    int       closed;
    uint32_t  closed_at;
    int       wakes;
} Sim;

static void sim_open(Sim *s, uint32_t now, int alive)
{
    memset(s, 0, sizeof *s);
    s->now = now;
    s->alive = alive;
    s->rtt = 50;
    s->ka_sent = now;
    s->rx = 1000;
    link_watch_init(&s->lw, now, s->rx);
}

/* One poll tick `later` ms after the last: read, judge, then send a keepalive
 * when it is due, as the window's poll loop does. */
static void sim_tick(Sim *s, uint32_t later)
{
    if (s->closed) return;
    s->now += later;
    if (s->pending && (int32_t)(s->now - s->due) >= 0) {
        s->pending = 0;
        s->rx += 36;
    }
    const LinkWatchEvent ev = link_watch_step(&s->lw, s->now, s->rx);
    if (ev == LINK_WATCH_WAKE) s->wakes++;
    if (ev == LINK_WATCH_TIMEOUT) {
        s->closed = 1;
        s->closed_at = s->now;
        return;
    }
    const int every_s = link_watch_keepalive_s(&s->lw, SSH_KEEPALIVE_IDLE_S);
    int next_s = every_s;
    const int64_t left = (int64_t)every_s * 1000 + s->ahead - (int64_t)(uint32_t)(s->now - s->ka_sent);
    if (left <= 0) {
        s->ka_sent = s->now;
        s->ahead = 0;
        s->ka_count++;
        if (s->alive && !s->pending) { s->pending = 1; s->due = s->now + s->rtt; }
    } else {
        next_s = (int)((left + 999) / 1000);
    }
    s->held += link_watch_note_keepalive(&s->lw, s->now, next_s, every_s);
}

static void sim_run(Sim *s, uint32_t ms)
{
    for (uint32_t t = 0; t < ms && !s->closed; t += TICK) sim_tick(s, TICK);
}

/* Steady ticks: exactly the old rule, 90 s after the last byte. */
int test_link_watch_no_gap(void)
{
    TEST_BEGIN();
    Sim s;
    sim_open(&s, 5000, 0);
    sim_run(&s, 5 * MIN);
    ASSERT_TRUE(s.closed);
    ASSERT_EQ(s.closed_at - 5000u, NETWORK_FAILURE_TIMEOUT_MS + TICK);
    ASSERT_EQ(s.wakes, 0);

    sim_open(&s, 5000, 1);
    sim_run(&s, HOUR);
    ASSERT_FALSE(s.closed);
    ASSERT_EQ(s.ka_count, 120);         /* no extra keepalives */
    TEST_END();
}

/* The report: a healthy session, asleep for 2 minutes or 8 hours, wherever in
 * the keepalive interval the sleep began, the answer quick or slow (the Wi-Fi
 * has to come back first). */
int test_link_watch_sleep_answered_stays_open(void)
{
    TEST_BEGIN();
    static const uint32_t slept[] = { 40000u, 90000u, 2 * MIN, 8 * HOUR };
    static const uint32_t before[] = { 1000u, 15000u, 29900u, 30000u, 45000u };
    static const uint32_t rtt[] = { 50u, 3000u, 25000u };
    for (int i = 0; i < 4; i++)
        for (int b = 0; b < 5; b++)
            for (int r = 0; r < 3; r++) {
                Sim s;
                sim_open(&s, 777, 1);
                sim_run(&s, before[b]);
                s.rtt = rtt[r];
                s.pending = 0;                   /* an answer under way is lost */
                sim_tick(&s, slept[i]);
                ASSERT_FALSE(s.closed);
                ASSERT_EQ(s.now - s.ka_sent, 0u);   /* asked on the first tick */
                sim_run(&s, 10 * MIN);
                ASSERT_FALSE(s.closed);
                ASSERT_EQ(link_watch_keepalive_s(&s.lw, 30), 30);
            }
    TEST_END();
}

/* The link died during the sleep: said LINK_WATCH_CHANCE_MS after the wake. */
int test_link_watch_sleep_dead_link_reported(void)
{
    TEST_BEGIN();
    static const uint32_t slept[] = { 90000u, 2 * MIN, 8 * HOUR };
    for (int i = 0; i < 3; i++) {
        Sim s;
        sim_open(&s, 777, 1);
        sim_run(&s, 10000);
        s.alive = 0;
        sim_tick(&s, slept[i]);
        ASSERT_FALSE(s.closed);
        const uint32_t woke = s.now;
        ASSERT_EQ(link_watch_keepalive_s(&s.lw, 30), INPUT_STALL_PROBE_S);
        sim_run(&s, 5 * MIN);
        ASSERT_TRUE(s.closed);
        ASSERT_EQ(s.closed_at - woke, LINK_WATCH_CHANCE_MS);
        ASSERT_EQ(s.wakes, 1);
    }
    /* a sleep shorter than the 90 s: still 90 s after the last byte */
    Sim s;
    sim_open(&s, 777, 0);
    sim_run(&s, 10000);
    sim_tick(&s, 40000);
    sim_run(&s, 5 * MIN);
    ASSERT_EQ(s.closed_at - 777u, NETWORK_FAILURE_TIMEOUT_MS + TICK);
    TEST_END();
}

/* A blocked UI thread is the same gap; an answer that waited in the socket is
 * read on the first tick. */
int test_link_watch_blocked_ui_thread(void)
{
    TEST_BEGIN();
    Sim s;
    sim_open(&s, 777, 1);
    s.rtt = 3000;
    sim_run(&s, 30000);                 /* a keepalive has just gone out */
    ASSERT_EQ(s.pending, 1);
    sim_tick(&s, 100000);
    ASSERT_FALSE(s.closed);
    ASSERT_EQ(s.wakes, 0);              /* the answer was there: nothing to prove */
    ASSERT_EQ(link_watch_silent_ms(&s.lw, s.now), 0u);

    s.pending = 0;
    sim_run(&s, 10000);
    s.pending = 0;
    sim_tick(&s, 95000);                /* nothing waiting this time */
    ASSERT_FALSE(s.closed);
    ASSERT_EQ(s.wakes, 1);
    sim_run(&s, MIN);
    ASSERT_FALSE(s.closed);
    TEST_END();
}

/* Short gaps, however many, never put off the report of a dead link by more
 * than the gap it falls in, and never close a live one. */
int test_link_watch_repeated_short_gaps(void)
{
    TEST_BEGIN();
    static const uint32_t gap[] = { 2100u, 10000u, 20000u, LINK_WATCH_GAP_MS };
    for (int i = 0; i < 4; i++) {
        Sim s;
        sim_open(&s, 777, 0);
        for (int k = 0; k < 1000 && !s.closed; k++) { sim_tick(&s, gap[i]); sim_run(&s, 500); }
        ASSERT_TRUE(s.closed);
        ASSERT_TRUE(s.closed_at - 777u <= NETWORK_FAILURE_TIMEOUT_MS + gap[i] + TICK);
        ASSERT_EQ(s.wakes, 0);

        sim_open(&s, 777, 1);
        for (int k = 0; k < 200; k++) { sim_tick(&s, gap[i]); sim_run(&s, 500); }
        ASSERT_FALSE(s.closed);
    }
    TEST_END();
}

/* Asleep again before the chance is over: each wake starts a full one, so the
 * dead link is said 30 s after the last wake, and a live one stays. */
int test_link_watch_repeated_sleeps(void)
{
    TEST_BEGIN();
    Sim s;
    sim_open(&s, 777, 0);
    for (int k = 0; k < 5; k++) { sim_tick(&s, HOUR); sim_run(&s, 5000); }
    ASSERT_FALSE(s.closed);
    sim_tick(&s, HOUR);
    const uint32_t woke = s.now;
    sim_run(&s, 5 * MIN);
    ASSERT_TRUE(s.closed);
    ASSERT_EQ(s.closed_at - woke, LINK_WATCH_CHANCE_MS);

    sim_open(&s, 777, 1);
    for (int k = 0; k < 5; k++) { s.pending = 0; sim_tick(&s, HOUR); sim_run(&s, 200); }
    sim_run(&s, 5 * MIN);
    ASSERT_FALSE(s.closed);
    TEST_END();
}

/* The tick counter wraps at 2^32 (49.7 days): in the sleep, in the chance, and
 * in an ordinary silence. */
int test_link_watch_tick_wraps(void)
{
    TEST_BEGIN();
    Sim s;
    sim_open(&s, 0xFFFFFFFFu - 20000u, 0);          /* wraps in the silence */
    sim_run(&s, 5 * MIN);
    ASSERT_TRUE(s.closed);
    ASSERT_EQ((uint32_t)(s.closed_at - (0xFFFFFFFFu - 20000u)), NETWORK_FAILURE_TIMEOUT_MS + TICK);

    static const uint32_t left[] = { 60000u, 125000u };   /* in the sleep; in the chance */
    for (int i = 0; i < 2; i++) {
        for (int alive = 0; alive < 2; alive++) {
            sim_open(&s, 0xFFFFFFFFu - left[i], alive);
            sim_run(&s, 1000);
            s.pending = 0;
            sim_tick(&s, 2 * MIN);
            ASSERT_FALSE(s.closed);
            const uint32_t woke = s.now;
            sim_run(&s, 5 * MIN);
            ASSERT_EQ(s.closed, !alive);
            if (!alive) ASSERT_EQ((uint32_t)(s.closed_at - woke), LINK_WATCH_CHANCE_MS);
        }
    }
    TEST_END();
}

/* The PC's clock set back by 20 s to a day, at any point of the keepalive
 * interval: a healthy idle session stays open, and once keepalives go out again
 * a dead link is reported as ever. */
int test_link_watch_clock_set_back(void)
{
    TEST_BEGIN();
    static const uint32_t back[] = { 1000u, 20000u, 61000u, 2 * MIN, HOUR, 24 * HOUR };
    static const uint32_t before[] = { 1000u, 29900u, 45000u };
    for (int i = 0; i < 6; i++)
        for (int b = 0; b < 3; b++) {
            Sim s;
            sim_open(&s, 777, 1);
            sim_run(&s, before[b]);
            s.ahead = back[i];
            sim_run(&s, back[i] + 10 * MIN);
            ASSERT_FALSE(s.closed);
            ASSERT_EQ(s.held > 0, back[i] > before[b] % 30000u);
            ASSERT_EQ(s.ahead, 0);                       /* keepalives run again */
            const int held = s.held;
            s.alive = 0;
            s.pending = 0;
            const uint32_t died = s.now;
            sim_run(&s, 5 * MIN);
            ASSERT_TRUE(s.closed);
            ASSERT_TRUE(s.closed_at - died <= NETWORK_FAILURE_TIMEOUT_MS + TICK);
            ASSERT_EQ(s.held, held);
        }
    TEST_END();
}

/* Set back while the PC slept (the clock corrected on waking), and asleep while
 * no keepalive can go out: the wake is still seen, and the session stays. */
int test_link_watch_clock_set_back_and_sleep(void)
{
    TEST_BEGIN();
    for (int first = 0; first <= 1; first++) {
        Sim s;
        sim_open(&s, 777, 1);
        sim_run(&s, 10000);
        if (first) { s.ahead = HOUR; sim_run(&s, MIN); }
        s.pending = 0;
        sim_tick(&s, 5 * MIN);
        ASSERT_EQ(s.wakes, 1);
        if (!first) s.ahead = HOUR;
        sim_run(&s, 30 * MIN);
        ASSERT_FALSE(s.closed);
        sim_run(&s, HOUR);
        ASSERT_FALSE(s.closed);
        s.alive = 0;
        s.pending = 0;
        sim_run(&s, 5 * MIN);
        ASSERT_TRUE(s.closed);
    }
    TEST_END();
}

/* Every tab is judged on its own link, all in the same tick after the wake. */
int test_link_watch_several_sessions(void)
{
    TEST_BEGIN();
    Sim s[4];
    for (int i = 0; i < 4; i++) {
        sim_open(&s[i], 777, i != 2);               /* the third one dies */
        sim_run(&s[i], 5000u * (uint32_t)(i + 1));
        s[i].now = 30000;
        link_watch_init(&s[i].lw, 30000, s[i].rx);
        s[i].pending = 0;
    }
    for (int i = 0; i < 4; i++) sim_tick(&s[i], 8 * HOUR);
    for (int i = 0; i < 4; i++) ASSERT_FALSE(s[i].closed);
    const uint32_t woke = s[0].now;
    for (uint32_t t = 0; t < 2 * MIN; t += TICK)
        for (int i = 0; i < 4; i++) sim_tick(&s[i], TICK);
    for (int i = 0; i < 4; i++) ASSERT_EQ(s[i].closed, i == 2);
    ASSERT_EQ(s[2].closed_at - woke, LINK_WATCH_CHANCE_MS);
    TEST_END();
}

int test_link_watch_limits(void)
{
    TEST_BEGIN();
    /* What lets a gap of up to LINK_WATCH_GAP_MS need no chance of its own. */
    ASSERT_TRUE(SSH_KEEPALIVE_IDLE_S * 1000u + LINK_WATCH_GAP_MS + LINK_WATCH_CHANCE_MS
                <= NETWORK_FAILURE_TIMEOUT_MS);
    LinkWatch lw;
    link_watch_init(&lw, 0, 9);
    ASSERT_EQ(link_watch_step(&lw, LINK_WATCH_GAP_MS, 9), LINK_WATCH_NONE);
    ASSERT_EQ(link_watch_step(&lw, 2 * LINK_WATCH_GAP_MS + 1, 9), LINK_WATCH_WAKE);
    /* a byte ends the chance, and the 90 s start again from it */
    ASSERT_EQ(link_watch_step(&lw, 61000, 10), LINK_WATCH_NONE);
    ASSERT_EQ(link_watch_keepalive_s(&lw, 30), 30);
    ASSERT_EQ(link_watch_silent_ms(&lw, 62000), 1000u);
    for (uint32_t t = 61100; t <= 151000; t += TICK)
        ASSERT_EQ(link_watch_step(&lw, t, 10), LINK_WATCH_NONE);
    ASSERT_EQ(link_watch_step(&lw, 151001, 10), LINK_WATCH_TIMEOUT);

    /* no wait longer than the interval, keepalives off, a failed call: not held */
    link_watch_init(&lw, 0, 9);
    ASSERT_EQ(link_watch_note_keepalive(&lw, 5000, 30, 30), 0);
    ASSERT_EQ(link_watch_note_keepalive(&lw, 5000, 0, 30), 0);
    ASSERT_EQ(link_watch_note_keepalive(&lw, 5000, 40, 0), 0);
    ASSERT_EQ(link_watch_silent_ms(&lw, 5000), 5000u);
    ASSERT_EQ(lw.held, 0);
    ASSERT_EQ(link_watch_note_keepalive(&lw, 5000, 31, 30), 1);
    ASSERT_EQ(link_watch_silent_ms(&lw, 5000), 0u);
    ASSERT_EQ(lw.held, 1);
    ASSERT_EQ(link_watch_note_keepalive(&lw, 6000, 30, 30), 0);
    ASSERT_EQ(lw.held, 0);
    ASSERT_EQ(link_watch_note_keepalive(NULL, 6000, 31, 30), 0);

    link_watch_init(NULL, 0, 0);
    ASSERT_EQ(link_watch_step(NULL, 0, 0), LINK_WATCH_NONE);
    ASSERT_EQ(link_watch_keepalive_s(NULL, 30), 30);
    ASSERT_EQ(link_watch_silent_ms(NULL, 5), 0u);
    TEST_END();
}
