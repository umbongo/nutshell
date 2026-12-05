#include "test_framework.h"
#include "dispatch_alt_stall.h"

#include <string.h>

#define LIT_OFF \
    "A full-screen program (tmux, vim...) is open, so the AI won't type into it. " \
    "Leave the program, press Stop, or turn on \"Let the AI type at a prompt inside " \
    "full-screen programs\" in Settings > AI Assistant > Behaviour."
#define LIT_ON \
    "Waiting for a shell prompt inside the full-screen program. Leave the program " \
    "or press Stop."

int test_alt_stall_waits_3s(void)
{
    TEST_BEGIN();
    DispatchAltStall s;
    dispatch_alt_stall_reset(&s);
    ASSERT_NULL(dispatch_alt_stall_step(&s, 1, 1, 0, 0));
    ASSERT_NULL(dispatch_alt_stall_step(&s, 1, 1, 0, 2999));
    const char *t = dispatch_alt_stall_step(&s, 1, 1, 0, 3000);
    ASSERT_NOT_NULL(t);
    if (t) ASSERT_STR_EQ(t, LIT_ON);
    TEST_END();
}

int test_alt_stall_off_text(void)
{
    TEST_BEGIN();
    DispatchAltStall s;
    dispatch_alt_stall_reset(&s);
    ASSERT_NULL(dispatch_alt_stall_step(&s, 1, 0, 0, 100));
    const char *t = dispatch_alt_stall_step(&s, 1, 0, 0, 3100);
    ASSERT_NOT_NULL(t);
    if (t) {
        ASSERT_STR_EQ(t, DISPATCH_ALT_STALL_OFF_TEXT);
        ASSERT_EQ(strcmp(t, LIT_OFF), 0);
    }
    TEST_END();
}

int test_alt_stall_once_per_wait(void)
{
    TEST_BEGIN();
    DispatchAltStall s;
    dispatch_alt_stall_reset(&s);
    ASSERT_NULL(dispatch_alt_stall_step(&s, 1, 1, 0, 0));
    ASSERT_NOT_NULL(dispatch_alt_stall_step(&s, 1, 1, 0, 3000));
    ASSERT_NULL(dispatch_alt_stall_step(&s, 1, 1, 0, 5000));
    ASSERT_NULL(dispatch_alt_stall_step(&s, 1, 1, 0, 60000));
    TEST_END();
}

int test_alt_stall_resets_after_leaving_alt_screen(void)
{
    TEST_BEGIN();
    DispatchAltStall s;
    dispatch_alt_stall_reset(&s);
    ASSERT_NULL(dispatch_alt_stall_step(&s, 1, 1, 0, 0));
    ASSERT_NOT_NULL(dispatch_alt_stall_step(&s, 1, 1, 0, 3000));
    ASSERT_NULL(dispatch_alt_stall_step(&s, 0, 1, 0, 4000));
    ASSERT_EQ(s.waiting, 0);
    ASSERT_EQ(s.shown, 0);
    ASSERT_NULL(dispatch_alt_stall_step(&s, 1, 1, 0, 5000));
    ASSERT_NULL(dispatch_alt_stall_step(&s, 1, 1, 0, 7999));
    ASSERT_NOT_NULL(dispatch_alt_stall_step(&s, 1, 1, 0, 8000));
    TEST_END();
}

/* ON: the 3 s count silence only. */
int test_alt_stall_on_counts_silence(void)
{
    TEST_BEGIN();
    DispatchAltStall s;
    dispatch_alt_stall_reset(&s);
    for (unsigned long long t = 0; t <= 10000; t += 1000)
        ASSERT_NULL(dispatch_alt_stall_step(&s, 1, 1, 1, t));
    ASSERT_NULL(dispatch_alt_stall_step(&s, 1, 1, 0, 12999));
    ASSERT_NOT_NULL(dispatch_alt_stall_step(&s, 1, 1, 0, 13000));
    /* output after firing does not re-fire in the same wait */
    ASSERT_NULL(dispatch_alt_stall_step(&s, 1, 1, 1, 14000));
    ASSERT_NULL(dispatch_alt_stall_step(&s, 1, 1, 0, 20000));
    TEST_END();
}

/* OFF: output does not restart the clock. */
int test_alt_stall_off_ignores_output(void)
{
    TEST_BEGIN();
    DispatchAltStall s;
    dispatch_alt_stall_reset(&s);
    ASSERT_NULL(dispatch_alt_stall_step(&s, 1, 0, 1, 0));
    ASSERT_NULL(dispatch_alt_stall_step(&s, 1, 0, 1, 2000));
    ASSERT_NOT_NULL(dispatch_alt_stall_step(&s, 1, 0, 1, 3000));
    TEST_END();
}
