#include "test_framework.h"
#include "write_stall.h"

int test_write_stall_begins_at_5s(void)
{
    TEST_BEGIN();
    WriteStall st; write_stall_init(&st);
    ASSERT_EQ(write_stall_step(&st, 100, 4999), WRITE_STALL_NONE);
    ASSERT_EQ(write_stall_step(&st, 100, 5000), WRITE_STALL_BEGIN);
    ASSERT_EQ(write_stall_step(&st, 100, 9000), WRITE_STALL_NONE);
    ASSERT_EQ(write_stall_step(&st, 80, 10), WRITE_STALL_END);
    ASSERT_EQ(write_stall_step(&st, 0, 0), WRITE_STALL_NONE);
    ASSERT_EQ(st.episode_ms, 9000UL);
    TEST_END();
}

int test_write_stall_empty_queue_ends(void)
{
    TEST_BEGIN();
    WriteStall st; write_stall_init(&st);
    ASSERT_EQ(write_stall_step(&st, 10, 6000), WRITE_STALL_BEGIN);
    ASSERT_EQ(write_stall_step(&st, 0, 0), WRITE_STALL_END);
    ASSERT_EQ(st.shown, 0);
    TEST_END();
}

int test_write_stall_empty_never_begins(void)
{
    TEST_BEGIN();
    WriteStall st; write_stall_init(&st);
    ASSERT_EQ(write_stall_step(&st, 0, 60000), WRITE_STALL_NONE);
    ASSERT_EQ(st.shown, 0);
    TEST_END();
}

int test_write_stall_kb(void)
{
    TEST_BEGIN();
    ASSERT_EQ(write_stall_kb(0), (size_t)0);
    ASSERT_EQ(write_stall_kb(1), (size_t)1);
    ASSERT_EQ(write_stall_kb(1024), (size_t)1);
    ASSERT_EQ(write_stall_kb(1025), (size_t)2);
    ASSERT_EQ(write_stall_kb(8000000), (size_t)7813);
    TEST_END();
}
