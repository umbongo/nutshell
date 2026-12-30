#include "test_framework.h"
#include "input_stall.h"

/* Step the machine every 500 ms from `from` to from+span (the last step lands
 * on from+span exactly), so no step gap reaches INPUT_STALL_GAP_MS. Returns the
 * first event that is not NONE (the walk stops there), else NONE. Wrap-safe. */
static InputStallEvent walk(InputStall *st, unsigned long from, unsigned long span,
                            uint64_t rx, int queued)
{
    for (unsigned long d = 500; d < span; d += 500) {
        const InputStallEvent ev =
            input_stall_step(st, (unsigned long)(uint32_t)(from + d), rx, queued);
        if (ev != INPUT_STALL_NONE) return ev;
    }
    return input_stall_step(st, (unsigned long)(uint32_t)(from + span), rx, queued);
}

int test_input_stall_init_idle(void)
{
    TEST_BEGIN();
    InputStall st; input_stall_init(&st);
    ASSERT_EQ(st.armed, 0);
    ASSERT_EQ(input_stall_step(&st, 100000, 0, 0), INPUT_STALL_NONE);
    ASSERT_EQ(input_stall_silent_ms(&st, 100000), 0UL);
    TEST_END();
}

int test_input_stall_note_write_arms_once(void)
{
    TEST_BEGIN();
    InputStall st; input_stall_init(&st);
    ASSERT_EQ(input_stall_note_write(&st, 1000, 7), 1);
    ASSERT_EQ(st.start_tick, 1000UL);
    ASSERT_EQ(input_stall_note_write(&st, 3000, 7), 0);   /* write while armed */
    ASSERT_EQ(st.start_tick, 1000UL);                     /* no bytes back: start does not move */
    ASSERT_EQ(input_stall_silent_ms(&st, 4000), 3000UL);
    TEST_END();
}

int test_input_stall_byte_before_warning_clears(void)
{
    TEST_BEGIN();
    InputStall st; input_stall_init(&st);
    (void)input_stall_note_write(&st, 0, 10);
    ASSERT_EQ(input_stall_step(&st, 2000, 10, 0), INPUT_STALL_NONE);
    ASSERT_EQ(input_stall_step(&st, 2100, 11, 0), INPUT_STALL_CLEAR);
    ASSERT_EQ(st.armed, 0);
    ASSERT_EQ(input_stall_step(&st, 9000, 11, 0), INPUT_STALL_NONE);
    ASSERT_EQ(input_stall_silent_ms(&st, 9000), 0UL);
    TEST_END();
}

int test_input_stall_begin_exactly_at_warn(void)
{
    TEST_BEGIN();
    InputStall st; input_stall_init(&st);
    (void)input_stall_note_write(&st, 500, 0);
    ASSERT_EQ(walk(&st, 500, INPUT_STALL_WARN_MS - 1, 0, 0), INPUT_STALL_NONE);
    ASSERT_EQ(st.shown, 0);
    ASSERT_EQ(input_stall_step(&st, 500 + INPUT_STALL_WARN_MS, 0, 0), INPUT_STALL_BEGIN);
    ASSERT_EQ(st.shown, 1);
    ASSERT_EQ(input_stall_step(&st, 500 + INPUT_STALL_WARN_MS + 50, 0, 0), INPUT_STALL_NONE);
    TEST_END();
}

int test_input_stall_byte_after_warning_ends(void)
{
    TEST_BEGIN();
    InputStall st; input_stall_init(&st);
    (void)input_stall_note_write(&st, 0, 0);
    ASSERT_EQ(walk(&st, 0, 7000, 0, 0), INPUT_STALL_BEGIN);
    ASSERT_EQ(input_stall_step(&st, 8000, 3, 0), INPUT_STALL_END);
    ASSERT_EQ(st.armed, 0);
    ASSERT_EQ(st.shown, 0);
    ASSERT_EQ(input_stall_step(&st, 9000, 3, 0), INPUT_STALL_NONE);
    TEST_END();
}

int test_input_stall_timeout_exactly_at_limit(void)
{
    TEST_BEGIN();
    InputStall st; input_stall_init(&st);
    (void)input_stall_note_write(&st, 100, 0);
    ASSERT_EQ(walk(&st, 100, INPUT_STALL_WARN_MS, 0, 0), INPUT_STALL_BEGIN);
    ASSERT_EQ(walk(&st, 100 + INPUT_STALL_WARN_MS,
                   INPUT_STALL_TIMEOUT_MS - INPUT_STALL_WARN_MS - 1, 0, 0), INPUT_STALL_NONE);
    ASSERT_EQ(input_stall_step(&st, 100 + INPUT_STALL_TIMEOUT_MS, 0, 0), INPUT_STALL_TIMEOUT);
    ASSERT_EQ(st.armed, 0);                 /* the timeout resets the machine */
    ASSERT_EQ(st.shown, 0);
    ASSERT_EQ(input_stall_step(&st, 100 + INPUT_STALL_TIMEOUT_MS + 1, 0, 0), INPUT_STALL_NONE);
    TEST_END();
}

int test_input_stall_late_step_restarts_silence(void)
{
    TEST_BEGIN();
    InputStall st; input_stall_init(&st);
    (void)input_stall_note_write(&st, 0, 0);
    ASSERT_EQ(input_stall_step(&st, 1000, 0, 0), INPUT_STALL_NONE);
    /* A stalled poll loop (sleep, blocked UI thread): the silence is unproven,
     * so the late step restarts it rather than timing out. */
    ASSERT_EQ(input_stall_step(&st, 25000, 0, 0), INPUT_STALL_NONE);
    ASSERT_EQ(st.armed, 1);
    ASSERT_EQ(input_stall_silent_ms(&st, 25000), 0UL);
    ASSERT_EQ(walk(&st, 25000, INPUT_STALL_WARN_MS, 0, 0), INPUT_STALL_BEGIN);
    ASSERT_EQ(walk(&st, 25000 + INPUT_STALL_WARN_MS,
                   INPUT_STALL_TIMEOUT_MS - INPUT_STALL_WARN_MS - 1, 0, 0), INPUT_STALL_NONE);
    ASSERT_EQ(input_stall_step(&st, 25000 + INPUT_STALL_TIMEOUT_MS, 0, 0), INPUT_STALL_TIMEOUT);
    TEST_END();
}

int test_input_stall_gap_guard_keeps_shown(void)
{
    TEST_BEGIN();
    InputStall st; input_stall_init(&st);
    (void)input_stall_note_write(&st, 0, 0);
    ASSERT_EQ(walk(&st, 0, INPUT_STALL_WARN_MS, 0, 0), INPUT_STALL_BEGIN);
    ASSERT_EQ(input_stall_step(&st, 5 * INPUT_STALL_WARN_MS, 0, 0), INPUT_STALL_NONE);
    ASSERT_EQ(st.shown, 1);                 /* the warning stays up */
    ASSERT_EQ(input_stall_silent_ms(&st, 5 * INPUT_STALL_WARN_MS), 0UL);
    /* a gap of exactly INPUT_STALL_GAP_MS is not a gap */
    InputStall s2; input_stall_init(&s2);
    (void)input_stall_note_write(&s2, 0, 0);
    ASSERT_EQ(input_stall_step(&s2, INPUT_STALL_GAP_MS, 0, 0), INPUT_STALL_NONE);
    ASSERT_EQ(input_stall_silent_ms(&s2, INPUT_STALL_GAP_MS), (unsigned long)INPUT_STALL_GAP_MS);
    ASSERT_EQ(input_stall_step(&s2, 2 * INPUT_STALL_GAP_MS + 1, 0, 0), INPUT_STALL_NONE);
    ASSERT_EQ(input_stall_silent_ms(&s2, 2 * INPUT_STALL_GAP_MS + 1), 0UL);
    TEST_END();
}

int test_input_stall_rearm_after_disarm(void)
{
    TEST_BEGIN();
    InputStall st; input_stall_init(&st);
    (void)input_stall_note_write(&st, 0, 0);
    ASSERT_EQ(input_stall_step(&st, 100, 1, 0), INPUT_STALL_CLEAR);
    ASSERT_EQ(input_stall_note_write(&st, 5000, 1), 1);
    ASSERT_EQ(st.start_tick, 5000UL);
    ASSERT_EQ(st.rx_mark, (uint64_t)1);
    ASSERT_EQ(walk(&st, 5000, INPUT_STALL_WARN_MS, 1, 0), INPUT_STALL_BEGIN);
    TEST_END();
}

int test_input_stall_write_after_bytes_rearms(void)
{
    TEST_BEGIN();
    InputStall st; input_stall_init(&st);
    (void)input_stall_note_write(&st, 0, 10);
    ASSERT_EQ(input_stall_step(&st, 1000, 10, 0), INPUT_STALL_NONE);
    /* output arrived between the poll steps, then another keystroke */
    ASSERT_EQ(input_stall_note_write(&st, 1500, 11), 0);
    ASSERT_EQ(st.start_tick, 1500UL);
    ASSERT_EQ(st.rx_mark, (uint64_t)11);
    ASSERT_EQ(input_stall_step(&st, 2000, 11, 0), INPUT_STALL_NONE);   /* not CLEAR */
    ASSERT_EQ(st.armed, 1);
    ASSERT_EQ(input_stall_silent_ms(&st, 2000), 500UL);
    ASSERT_EQ(walk(&st, 2000, 1500 + INPUT_STALL_WARN_MS - 2000 - 1, 11, 0), INPUT_STALL_NONE);
    ASSERT_EQ(input_stall_step(&st, 1500 + INPUT_STALL_WARN_MS, 11, 0), INPUT_STALL_BEGIN);
    TEST_END();
}

int test_input_stall_write_after_bytes_while_shown_keeps_start(void)
{
    TEST_BEGIN();
    InputStall st; input_stall_init(&st);
    (void)input_stall_note_write(&st, 0, 0);
    ASSERT_EQ(walk(&st, 0, INPUT_STALL_WARN_MS, 0, 0), INPUT_STALL_BEGIN);
    ASSERT_EQ(input_stall_note_write(&st, 6500, 5), 0);
    ASSERT_EQ(st.start_tick, 0UL);
    ASSERT_EQ(st.rx_mark, (uint64_t)0);
    ASSERT_EQ(st.shown, 1);
    ASSERT_EQ(input_stall_step(&st, 7000, 5, 0), INPUT_STALL_END);
    TEST_END();
}

int test_input_stall_tick_wraps(void)
{
    TEST_BEGIN();
    InputStall st; input_stall_init(&st);
    const unsigned long start = 0xFFFFFFF0UL;
    (void)input_stall_note_write(&st, start, 0);
    /* 0xFFFFFFF0 + 6000 wraps past zero */
    const unsigned long warn_at = (unsigned long)(uint32_t)(start + INPUT_STALL_WARN_MS);
    ASSERT_EQ(walk(&st, start, INPUT_STALL_WARN_MS - 1, 0, 0), INPUT_STALL_NONE);
    ASSERT_EQ(input_stall_step(&st, warn_at, 0, 0), INPUT_STALL_BEGIN);
    ASSERT_EQ(input_stall_silent_ms(&st, warn_at), (unsigned long)INPUT_STALL_WARN_MS);
    const unsigned long out_at = (unsigned long)(uint32_t)(start + INPUT_STALL_TIMEOUT_MS);
    ASSERT_EQ(walk(&st, warn_at, INPUT_STALL_TIMEOUT_MS - INPUT_STALL_WARN_MS - 1, 0, 0),
              INPUT_STALL_NONE);
    ASSERT_EQ(input_stall_step(&st, out_at, 0, 0), INPUT_STALL_TIMEOUT);
    TEST_END();
}

int test_input_stall_timeout_suppressed_while_queued(void)
{
    TEST_BEGIN();
    InputStall st; input_stall_init(&st);
    /* Warning already shown when output queues: no timeout while queued. */
    (void)input_stall_note_write(&st, 0, 0);
    ASSERT_EQ(walk(&st, 0, INPUT_STALL_WARN_MS, 0, 0), INPUT_STALL_BEGIN);
    ASSERT_EQ(walk(&st, INPUT_STALL_WARN_MS,
                   INPUT_STALL_TIMEOUT_MS - INPUT_STALL_WARN_MS, 0, 1), INPUT_STALL_NONE);
    ASSERT_EQ(st.armed, 1);                 /* no timeout: the write stall owns it */
    ASSERT_EQ(st.shown, 1);
    ASSERT_EQ(input_stall_step(&st, INPUT_STALL_TIMEOUT_MS + 500, 0, 1), INPUT_STALL_NONE);
    /* The queue empties at 21000: the warning stays, and the server gets
     * TIMEOUT - WARN more ms to answer before the session closes. */
    const unsigned long drained = INPUT_STALL_TIMEOUT_MS + 1000;
    ASSERT_EQ(input_stall_step(&st, drained, 0, 0), INPUT_STALL_NONE);
    ASSERT_EQ(st.shown, 1);
    ASSERT_EQ(input_stall_silent_ms(&st, drained), (unsigned long)INPUT_STALL_WARN_MS);
    ASSERT_EQ(walk(&st, drained, INPUT_STALL_TIMEOUT_MS - INPUT_STALL_WARN_MS - 1, 0, 0),
              INPUT_STALL_NONE);
    ASSERT_EQ(input_stall_step(&st, drained + INPUT_STALL_TIMEOUT_MS - INPUT_STALL_WARN_MS, 0, 0),
              INPUT_STALL_TIMEOUT);
    TEST_END();
}

int test_input_stall_queued_before_warning_restarts_silence(void)
{
    TEST_BEGIN();
    InputStall st; input_stall_init(&st);
    (void)input_stall_note_write(&st, 0, 0);
    /* Queued for 30 s from the start: never warns, never times out. */
    ASSERT_EQ(walk(&st, 0, 30000, 0, 1), INPUT_STALL_NONE);
    ASSERT_EQ(st.armed, 1);
    ASSERT_EQ(st.shown, 0);
    /* The queue empties at 30000: the silence counts from there. */
    ASSERT_EQ(walk(&st, 30000, INPUT_STALL_WARN_MS - 1, 0, 0), INPUT_STALL_NONE);
    ASSERT_EQ(input_stall_step(&st, 30000 + INPUT_STALL_WARN_MS, 0, 0), INPUT_STALL_BEGIN);
    ASSERT_EQ(walk(&st, 30000 + INPUT_STALL_WARN_MS,
                   INPUT_STALL_TIMEOUT_MS - INPUT_STALL_WARN_MS - 1, 0, 0), INPUT_STALL_NONE);
    ASSERT_EQ(input_stall_step(&st, 30000 + INPUT_STALL_TIMEOUT_MS, 0, 0), INPUT_STALL_TIMEOUT);
    TEST_END();
}

int test_input_stall_byte_on_timeout_tick_is_not_timeout(void)
{
    TEST_BEGIN();
    InputStall st; input_stall_init(&st);
    (void)input_stall_note_write(&st, 0, 0);
    ASSERT_EQ(walk(&st, 0, INPUT_STALL_WARN_MS, 0, 0), INPUT_STALL_BEGIN);
    ASSERT_EQ(walk(&st, INPUT_STALL_WARN_MS,
                   INPUT_STALL_TIMEOUT_MS - INPUT_STALL_WARN_MS - 1, 0, 0), INPUT_STALL_NONE);
    ASSERT_EQ(input_stall_step(&st, INPUT_STALL_TIMEOUT_MS, 1, 0), INPUT_STALL_END);
    ASSERT_EQ(st.armed, 0);
    TEST_END();
}

int test_input_stall_keepalive_per_state(void)
{
    TEST_BEGIN();
    InputStall st; input_stall_init(&st);
    ASSERT_EQ(input_stall_keepalive_s(&st, 5000, 30), 30);
    (void)input_stall_note_write(&st, 1000, 0);
    ASSERT_EQ(input_stall_keepalive_s(&st, 1000, 30), 30);                 /* grace */
    ASSERT_EQ(input_stall_keepalive_s(&st, 1000 + INPUT_STALL_PROBE_AFTER_MS - 1, 30), 30);
    ASSERT_EQ(input_stall_keepalive_s(&st, 1000 + INPUT_STALL_PROBE_AFTER_MS, 30),
              INPUT_STALL_PROBE_S);
    ASSERT_EQ(walk(&st, 1000, INPUT_STALL_WARN_MS, 0, 0), INPUT_STALL_BEGIN);   /* shown at 7000 */
    ASSERT_EQ(input_stall_keepalive_s(&st, 8000, 30), INPUT_STALL_PROBE_S);
    (void)input_stall_step(&st, 8100, 1, 0);              /* byte back */
    ASSERT_EQ(input_stall_keepalive_s(&st, 8200, 30), 30);
    TEST_END();
}

int test_input_stall_keepalive_grace_wraps(void)
{
    TEST_BEGIN();
    InputStall st; input_stall_init(&st);
    const unsigned long start = 0xFFFFFFF0UL;
    (void)input_stall_note_write(&st, start, 0);
    ASSERT_EQ(input_stall_keepalive_s(
                  &st, (unsigned long)(uint32_t)(start + INPUT_STALL_PROBE_AFTER_MS - 1), 30), 30);
    ASSERT_EQ(input_stall_keepalive_s(
                  &st, (unsigned long)(uint32_t)(start + INPUT_STALL_PROBE_AFTER_MS), 30),
              INPUT_STALL_PROBE_S);
    TEST_END();
}

int test_input_stall_null_safe(void)
{
    TEST_BEGIN();
    input_stall_init(NULL);
    ASSERT_EQ(input_stall_note_write(NULL, 0, 0), 0);
    ASSERT_EQ(input_stall_step(NULL, 0, 0, 0), INPUT_STALL_NONE);
    ASSERT_EQ(input_stall_keepalive_s(NULL, 0, 30), 30);
    ASSERT_EQ(input_stall_silent_ms(NULL, 5), 0UL);
    TEST_END();
}

/* No keepalive can go out (the PC's clock was set back): a program that prints
 * nothing is not taken for a dead link, however long that lasts. */
int test_input_stall_held_neither_warns_nor_closes(void)
{
    TEST_BEGIN();
    InputStall st; input_stall_init(&st);
    (void)input_stall_note_write(&st, 0, 0);
    unsigned long now = 0;
    for (int i = 0; i < 3600; i++) {
        ASSERT_EQ(walk(&st, now, 1000, 0, 0), INPUT_STALL_NONE);
        now += 1000;
        input_stall_hold(&st, now);
    }
    ASSERT_EQ(st.armed, 1);
    /* keepalives run again, and still nothing comes back */
    ASSERT_EQ(walk(&st, now, INPUT_STALL_WARN_MS, 0, 0), INPUT_STALL_BEGIN);
    now += INPUT_STALL_WARN_MS;
    /* held with the warning up: it stays up, and the session open */
    for (int i = 0; i < 60; i++) {
        input_stall_hold(&st, now);
        ASSERT_EQ(walk(&st, now, 1000, 0, 0), INPUT_STALL_NONE);
        now += 1000;
    }
    ASSERT_EQ(st.shown, 1);
    ASSERT_EQ(input_stall_step(&st, now, 5, 0), INPUT_STALL_END);
    input_stall_hold(&st, now);                       /* not armed: no effect */
    ASSERT_EQ(st.armed, 0);
    ASSERT_EQ(input_stall_silent_ms(&st, now + 5), 0UL);
    input_stall_hold(NULL, now);
    TEST_END();
}

int test_input_stall_shown_skips_grace(void)
{
    TEST_BEGIN();
    InputStall st; input_stall_init(&st);
    (void)input_stall_note_write(&st, 0, 0);
    /* Queued and not shown: the silence restarts each step, so no probing. */
    ASSERT_EQ(walk(&st, 0, 3000, 0, 1), INPUT_STALL_NONE);
    ASSERT_EQ(input_stall_keepalive_s(&st, 3000, 30), 30);
    ASSERT_EQ(walk(&st, 3000, INPUT_STALL_WARN_MS, 0, 0), INPUT_STALL_BEGIN);
    /* A gap while shown restarts the silence but keeps probing at once. */
    const unsigned long late = 3000 + INPUT_STALL_WARN_MS + 5000;
    ASSERT_EQ(input_stall_step(&st, late, 0, 0), INPUT_STALL_NONE);
    ASSERT_EQ(st.shown, 1);
    ASSERT_EQ(input_stall_silent_ms(&st, late), 0UL);
    ASSERT_EQ(input_stall_keepalive_s(&st, late, 30), INPUT_STALL_PROBE_S);
    TEST_END();
}
