#include "test_framework.h"
#include "input_stall.h"

int test_input_stall_init_idle(void)
{
    TEST_BEGIN();
    InputStall st; input_stall_init(&st);
    ASSERT_EQ(st.armed, 0);
    ASSERT_EQ(input_stall_step(&st, 100000, 0), INPUT_STALL_NONE);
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
    ASSERT_EQ(st.start_tick, 1000UL);                     /* start does not move */
    ASSERT_EQ(input_stall_silent_ms(&st, 4000), 3000UL);
    TEST_END();
}

int test_input_stall_byte_before_warning_clears(void)
{
    TEST_BEGIN();
    InputStall st; input_stall_init(&st);
    (void)input_stall_note_write(&st, 0, 10);
    ASSERT_EQ(input_stall_step(&st, 2000, 10), INPUT_STALL_NONE);
    ASSERT_EQ(input_stall_step(&st, 2100, 11), INPUT_STALL_CLEAR);
    ASSERT_EQ(st.armed, 0);
    ASSERT_EQ(input_stall_step(&st, 9000, 11), INPUT_STALL_NONE);
    ASSERT_EQ(input_stall_silent_ms(&st, 9000), 0UL);
    TEST_END();
}

int test_input_stall_begin_exactly_at_warn(void)
{
    TEST_BEGIN();
    InputStall st; input_stall_init(&st);
    (void)input_stall_note_write(&st, 500, 0);
    ASSERT_EQ(input_stall_step(&st, 500 + INPUT_STALL_WARN_MS - 1, 0), INPUT_STALL_NONE);
    ASSERT_EQ(st.shown, 0);
    ASSERT_EQ(input_stall_step(&st, 500 + INPUT_STALL_WARN_MS, 0), INPUT_STALL_BEGIN);
    ASSERT_EQ(st.shown, 1);
    ASSERT_EQ(input_stall_step(&st, 500 + INPUT_STALL_WARN_MS + 50, 0), INPUT_STALL_NONE);
    TEST_END();
}

int test_input_stall_byte_after_warning_ends(void)
{
    TEST_BEGIN();
    InputStall st; input_stall_init(&st);
    (void)input_stall_note_write(&st, 0, 0);
    ASSERT_EQ(input_stall_step(&st, 7000, 0), INPUT_STALL_BEGIN);
    ASSERT_EQ(input_stall_step(&st, 8000, 3), INPUT_STALL_END);
    ASSERT_EQ(st.armed, 0);
    ASSERT_EQ(st.shown, 0);
    ASSERT_EQ(input_stall_step(&st, 9000, 3), INPUT_STALL_NONE);
    TEST_END();
}

int test_input_stall_timeout_exactly_at_limit(void)
{
    TEST_BEGIN();
    InputStall st; input_stall_init(&st);
    (void)input_stall_note_write(&st, 100, 0);
    ASSERT_EQ(input_stall_step(&st, 100 + INPUT_STALL_WARN_MS, 0), INPUT_STALL_BEGIN);
    ASSERT_EQ(input_stall_step(&st, 100 + INPUT_STALL_TIMEOUT_MS - 1, 0), INPUT_STALL_NONE);
    ASSERT_EQ(input_stall_step(&st, 100 + INPUT_STALL_TIMEOUT_MS, 0), INPUT_STALL_TIMEOUT);
    ASSERT_EQ(st.armed, 0);                 /* the timeout resets the machine */
    ASSERT_EQ(st.shown, 0);
    ASSERT_EQ(input_stall_step(&st, 100 + INPUT_STALL_TIMEOUT_MS + 1, 0), INPUT_STALL_NONE);
    TEST_END();
}

int test_input_stall_timeout_without_begin(void)
{
    TEST_BEGIN();
    InputStall st; input_stall_init(&st);
    (void)input_stall_note_write(&st, 0, 0);
    ASSERT_EQ(input_stall_step(&st, 30000, 0), INPUT_STALL_TIMEOUT);   /* a stalled poll loop */
    TEST_END();
}

int test_input_stall_rearm_after_disarm(void)
{
    TEST_BEGIN();
    InputStall st; input_stall_init(&st);
    (void)input_stall_note_write(&st, 0, 0);
    ASSERT_EQ(input_stall_step(&st, 100, 1), INPUT_STALL_CLEAR);
    ASSERT_EQ(input_stall_note_write(&st, 5000, 1), 1);
    ASSERT_EQ(st.start_tick, 5000UL);
    ASSERT_EQ(st.rx_mark, (uint64_t)1);
    ASSERT_EQ(input_stall_step(&st, 5000 + INPUT_STALL_WARN_MS, 1), INPUT_STALL_BEGIN);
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
    ASSERT_EQ(input_stall_step(&st, (unsigned long)(uint32_t)(warn_at - 1), 0), INPUT_STALL_NONE);
    ASSERT_EQ(input_stall_step(&st, warn_at, 0), INPUT_STALL_BEGIN);
    ASSERT_EQ(input_stall_silent_ms(&st, warn_at), (unsigned long)INPUT_STALL_WARN_MS);
    const unsigned long out_at = (unsigned long)(uint32_t)(start + INPUT_STALL_TIMEOUT_MS);
    ASSERT_EQ(input_stall_step(&st, out_at, 0), INPUT_STALL_TIMEOUT);
    TEST_END();
}

int test_input_stall_keepalive_per_state(void)
{
    TEST_BEGIN();
    InputStall st; input_stall_init(&st);
    ASSERT_EQ(input_stall_keepalive_s(&st, 30), 30);
    (void)input_stall_note_write(&st, 0, 0);
    ASSERT_EQ(input_stall_keepalive_s(&st, 30), INPUT_STALL_PROBE_S);
    (void)input_stall_step(&st, 7000, 0);                 /* shown: still probing */
    ASSERT_EQ(input_stall_keepalive_s(&st, 30), INPUT_STALL_PROBE_S);
    (void)input_stall_step(&st, 7100, 1);                 /* byte back */
    ASSERT_EQ(input_stall_keepalive_s(&st, 30), 30);
    TEST_END();
}

int test_input_stall_null_safe(void)
{
    TEST_BEGIN();
    input_stall_init(NULL);
    ASSERT_EQ(input_stall_note_write(NULL, 0, 0), 0);
    ASSERT_EQ(input_stall_step(NULL, 0, 0), INPUT_STALL_NONE);
    ASSERT_EQ(input_stall_keepalive_s(NULL, 30), 30);
    ASSERT_EQ(input_stall_silent_ms(NULL, 5), 0UL);
    TEST_END();
}
