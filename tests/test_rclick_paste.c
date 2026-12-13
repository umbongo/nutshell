#include "test_framework.h"
#include "rclick_paste.h"
#include <string.h>

int test_rclick_paste_hold_ms(void)
{
    TEST_BEGIN();
    ASSERT_EQ(rclick_paste_hold_ms(RCLICK_PASTE_OFF), 0);
    ASSERT_EQ(rclick_paste_hold_ms(RCLICK_PASTE_NOW), 0);
    ASSERT_EQ(rclick_paste_hold_ms(RCLICK_PASTE_HOLD_250), 250);
    ASSERT_EQ(rclick_paste_hold_ms(RCLICK_PASTE_HOLD_500), 500);
    ASSERT_EQ(rclick_paste_hold_ms(RCLICK_PASTE_HOLD_1000), 1000);
    ASSERT_EQ(rclick_paste_hold_ms(-1), 250);
    ASSERT_EQ(rclick_paste_hold_ms(99), 250);
    TEST_END();
}

int test_rclick_paste_off_does_nothing(void)
{
    TEST_BEGIN();
    RclickPaste rp;
    memset(&rp, 0, sizeof rp);
    ASSERT_EQ(rclick_paste_press(&rp, RCLICK_PASTE_OFF, 0), RCLICK_ACT_NONE);
    ASSERT_EQ(rclick_paste_fire(&rp), 0);
    TEST_END();
}

int test_rclick_paste_now_pastes_at_once(void)
{
    TEST_BEGIN();
    RclickPaste rp;
    memset(&rp, 0, sizeof rp);
    ASSERT_EQ(rclick_paste_press(&rp, RCLICK_PASTE_NOW, 0), RCLICK_ACT_PASTE);
    ASSERT_EQ(rclick_paste_fire(&rp), 0);
    TEST_END();
}

int test_rclick_paste_hold_arms_then_fires_once(void)
{
    TEST_BEGIN();
    RclickPaste rp;
    memset(&rp, 0, sizeof rp);
    ASSERT_EQ(rclick_paste_press(&rp, RCLICK_PASTE_HOLD_250, 0), RCLICK_ACT_ARM);
    ASSERT_EQ(rclick_paste_fire(&rp), 1);
    ASSERT_EQ(rclick_paste_fire(&rp), 0);
    TEST_END();
}

int test_rclick_paste_release_before_hold_cancels(void)
{
    TEST_BEGIN();
    RclickPaste rp;
    memset(&rp, 0, sizeof rp);
    ASSERT_EQ(rclick_paste_press(&rp, RCLICK_PASTE_HOLD_500, 0), RCLICK_ACT_ARM);
    rclick_paste_cancel(&rp);
    ASSERT_EQ(rclick_paste_fire(&rp), 0);
    TEST_END();
}

int test_rclick_paste_fire_after_cancel_does_nothing(void)
{
    TEST_BEGIN();
    RclickPaste rp;
    memset(&rp, 0, sizeof rp);
    ASSERT_EQ(rclick_paste_press(&rp, RCLICK_PASTE_HOLD_250, 0), RCLICK_ACT_ARM);
    rclick_paste_cancel(&rp);
    rclick_paste_cancel(&rp);
    ASSERT_EQ(rclick_paste_fire(&rp), 0);
    TEST_END();
}

int test_rclick_paste_press_while_pending_rearms(void)
{
    TEST_BEGIN();
    RclickPaste rp;
    memset(&rp, 0, sizeof rp);
    ASSERT_EQ(rclick_paste_press(&rp, RCLICK_PASTE_HOLD_250, 0), RCLICK_ACT_ARM);
    ASSERT_EQ(rclick_paste_press(&rp, RCLICK_PASTE_HOLD_250, 0), RCLICK_ACT_ARM);
    ASSERT_EQ(rclick_paste_fire(&rp), 1);
    ASSERT_EQ(rclick_paste_fire(&rp), 0);
    TEST_END();
}

int test_rclick_paste_second_press_rearms(void)
{
    TEST_BEGIN();
    RclickPaste rp;
    memset(&rp, 0, sizeof rp);
    ASSERT_EQ(rclick_paste_press(&rp, RCLICK_PASTE_HOLD_250, 0), RCLICK_ACT_ARM);
    rclick_paste_cancel(&rp);
    ASSERT_EQ(rclick_paste_press(&rp, RCLICK_PASTE_HOLD_250, 0), RCLICK_ACT_ARM);
    ASSERT_EQ(rclick_paste_fire(&rp), 1);
    ASSERT_EQ(rclick_paste_fire(&rp), 0);
    TEST_END();
}

int test_rclick_paste_press_off_clears_pending(void)
{
    TEST_BEGIN();
    RclickPaste rp;
    memset(&rp, 0, sizeof rp);
    ASSERT_EQ(rclick_paste_press(&rp, RCLICK_PASTE_HOLD_250, 0), RCLICK_ACT_ARM);
    ASSERT_EQ(rclick_paste_press(&rp, RCLICK_PASTE_OFF, 0), RCLICK_ACT_NONE);
    ASSERT_EQ(rclick_paste_fire(&rp), 0);
    TEST_END();
}

int test_rclick_paste_now_dblclk_does_not_paste(void)
{
    TEST_BEGIN();
    RclickPaste rp;
    memset(&rp, 0, sizeof rp);
    ASSERT_EQ(rclick_paste_press(&rp, RCLICK_PASTE_NOW, 0), RCLICK_ACT_PASTE);
    ASSERT_EQ(rclick_paste_press(&rp, RCLICK_PASTE_NOW, 1), RCLICK_ACT_NONE);
    ASSERT_EQ(rclick_paste_press(&rp, RCLICK_PASTE_OFF, 1), RCLICK_ACT_NONE);
    ASSERT_EQ(rclick_paste_fire(&rp), 0);
    TEST_END();
}

int test_rclick_paste_hold_dblclk_arms(void)
{
    TEST_BEGIN();
    RclickPaste rp;
    memset(&rp, 0, sizeof rp);
    ASSERT_EQ(rclick_paste_press(&rp, RCLICK_PASTE_HOLD_250, 1), RCLICK_ACT_ARM);
    ASSERT_EQ(rclick_paste_fire(&rp), 1);
    TEST_END();
}

int test_rclick_paste_should_fire_yields_to_new_reporting(void)
{
    TEST_BEGIN();
    RclickPaste rp;
    memset(&rp, 0, sizeof rp);
    ASSERT_EQ(rclick_paste_press(&rp, RCLICK_PASTE_HOLD_250, 0), RCLICK_ACT_ARM);
    rclick_paste_note_reporting(&rp, 0);
    ASSERT_EQ(rclick_paste_should_fire(&rp, 0), 1);
    ASSERT_EQ(rclick_paste_should_fire(&rp, 1), 0);
    /* Armed while reporting was on (a Shift hold): still fires. */
    ASSERT_EQ(rclick_paste_press(&rp, RCLICK_PASTE_HOLD_250, 0), RCLICK_ACT_ARM);
    rclick_paste_note_reporting(&rp, 1);
    ASSERT_EQ(rclick_paste_should_fire(&rp, 1), 1);
    ASSERT_EQ(rclick_paste_should_fire(&rp, 0), 1);
    /* A fresh press clears the recorded state. */
    ASSERT_EQ(rclick_paste_press(&rp, RCLICK_PASTE_HOLD_250, 0), RCLICK_ACT_ARM);
    ASSERT_EQ(rclick_paste_should_fire(&rp, 1), 0);
    TEST_END();
}
