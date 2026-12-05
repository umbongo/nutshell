#include "test_framework.h"
#include "ai_header_layout.h"

#include <string.h>

/* The AI panel header: the status slot (activity dot and/or text) starts at
 * the left pad and runs up to the button cluster at the right edge. There is
 * no session name in the header. The status is never painted under the
 * buttons. */

static int overlaps(NsRect a, NsRect b)
{
    if (a.w <= 0 || a.h <= 0 || b.w <= 0 || b.h <= 0) return 0;
    return a.x < b.x + b.w && b.x < a.x + a.w &&
           a.y < b.y + b.h && b.y < a.y + a.h;
}

static AiHeaderMeasure base_measure(int header_w)
{
    AiHeaderMeasure m;
    m.header = (NsRect){ 0, 0, header_w, 28 };
    m.pad = 8;
    m.gap = 6;
    m.buttons_w = 120;
    m.btn_h = 24;
    m.status_w = 100;
    m.min_status_w = 30;
    return m;
}

int test_ai_header_layout_status_starts_at_left_pad(void)
{
    TEST_BEGIN();
    AiHeaderMeasure m = base_measure(400);
    AiHeaderLayout l;
    ai_header_layout(&m, &l);
    ASSERT_EQ(l.buttons.x, 272);
    ASSERT_EQ(l.status.x, 8);
    ASSERT_EQ(l.status.w, 100);
    ASSERT_EQ(l.status_shown, 1);
    ASSERT_EQ(l.status_clipped, 0);
    TEST_END();
}

int test_ai_header_layout_long_status_runs_to_buttons(void)
{
    TEST_BEGIN();
    AiHeaderMeasure m = base_measure(400);
    m.status_w = 1000;
    AiHeaderLayout l;
    ai_header_layout(&m, &l);
    ASSERT_EQ(l.status.x, 8);
    ASSERT_EQ(l.status.x + l.status.w, 266);
    ASSERT_EQ(l.status_shown, 1);
    ASSERT_EQ(l.status_clipped, 1);
    TEST_END();
}

int test_ai_header_layout_narrow_drops_status(void)
{
    TEST_BEGIN();
    AiHeaderMeasure m = base_measure(170);   /* buttons.x 42, slot 28 < 30 */
    AiHeaderLayout l;
    ai_header_layout(&m, &l);
    ASSERT_EQ(l.buttons.x, 42);
    ASSERT_EQ(l.status_shown, 0);
    ASSERT_EQ(l.status.w, 0);
    TEST_END();
}

int test_ai_header_layout_slot_equal_to_min_is_kept(void)
{
    TEST_BEGIN();
    AiHeaderMeasure m = base_measure(172);   /* buttons.x 44, slot 30 == min */
    AiHeaderLayout l;
    ai_header_layout(&m, &l);
    ASSERT_EQ(l.status_shown, 1);
    ASSERT_EQ(l.status.w, 30);
    ASSERT_EQ(l.status_clipped, 1);
    TEST_END();
}

int test_ai_window_title_names_the_session(void)
{
    TEST_BEGIN();
    char b[64];
    ai_window_title("prod-db", b, sizeof(b));
    ASSERT_STR_EQ(b, "AI Assist - prod-db");
    ai_window_title("", b, sizeof(b));
    ASSERT_STR_EQ(b, "AI Assist");
    ai_window_title(NULL, b, sizeof(b));
    ASSERT_STR_EQ(b, "AI Assist");
    ASSERT_EQ((int)ai_window_title("x", NULL, 8), 0);
    ASSERT_EQ((int)ai_window_title("x", b, 0), 0);
    /* Truncation stays terminated, and never splits a UTF-8 character. */
    char s[16];
    ASSERT_EQ((int)ai_window_title("prod-db", s, 14), 13);
    ASSERT_STR_EQ(s, "AI Assist - p");
    ai_window_title("\xC3\xA9t", s, 14);   /* cap cuts the e-acute in two */
    ASSERT_STR_EQ(s, "AI Assist - ");
    ai_window_title("ab", s, 5);
    ASSERT_STR_EQ(s, "AI A");
    TEST_END();
}

int test_ai_header_layout_no_status(void)
{
    TEST_BEGIN();
    AiHeaderMeasure m = base_measure(400);
    m.status_w = 0;
    AiHeaderLayout l;
    ai_header_layout(&m, &l);
    ASSERT_EQ(l.status_shown, 0);
    ASSERT_EQ(l.status.w, 0);
    TEST_END();
}

int test_ai_header_layout_never_overlaps(void)
{
    TEST_BEGIN();
    int bad = 0;
    for (int hw = 0; hw <= 600; hw += 7) {
        AiHeaderMeasure m = base_measure(hw);
        m.status_w = 250;
        AiHeaderLayout l;
        ai_header_layout(&m, &l);
        if (overlaps(l.status, l.buttons)) bad++;
        if (hw >= m.buttons_w + 2 * m.pad && l.buttons.x < 0) bad++;
        if (l.status_shown) {
            if (l.status.w > m.status_w) bad++;
            if (l.status_clipped != (l.status.w < m.status_w)) bad++;
            if (l.status.x + l.status.w + m.gap > l.buttons.x) bad++;
        }
        if (l.status.w > 0 &&
            (l.status.x < 0 || l.status.x + l.status.w > hw)) bad++;
        if (l.buttons.w > 0 && l.buttons.x + l.buttons.w > hw) bad++;
        if (l.status_shown && l.status.w < m.min_status_w) bad++;
    }
    ASSERT_EQ(bad, 0);
    TEST_END();
}

int test_ai_header_layout_null_arguments_do_nothing(void)
{
    TEST_BEGIN();
    AiHeaderLayout l;
    l.status.w = 77;
    ai_header_layout(NULL, &l);
    ASSERT_EQ(l.status.w, 77);
    AiHeaderMeasure m = base_measure(400);
    ai_header_layout(&m, NULL);   /* must not crash */
    TEST_END();
}

int test_ai_header_status_pick(void)
{
    TEST_BEGIN();
    ASSERT_STR_EQ(ai_header_status_pick("Retrying", "Listening", "Thinking"), "Retrying");
    ASSERT_STR_EQ(ai_header_status_pick("", "Listening", "Thinking"), "Listening");
    ASSERT_STR_EQ(ai_header_status_pick(NULL, "Listening", "Thinking"), "Listening");
    ASSERT_STR_EQ(ai_header_status_pick("", "", "Thinking"), "Thinking");
    ASSERT_STR_EQ(ai_header_status_pick(NULL, NULL, "Executing"), "Executing");
    ASSERT_NULL(ai_header_status_pick("", "", ""));
    ASSERT_NULL(ai_header_status_pick(NULL, NULL, NULL));
    TEST_END();
}
