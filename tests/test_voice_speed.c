#include <limits.h>
#include <string.h>
#include "test_framework.h"
#include "../src/core/voice_speed.h"

static const int k_stops[] = { 70, 80, 90, 100, 110, 125, 140, 155, 175, 195 };

int test_vspeed_stops_round_trip(void)
{
    TEST_BEGIN();
    int i;
    for (i = 0; i < 10; i++) {
        int step = VOICE_SPEED_STEP_MIN + i;
        ASSERT_EQ(voice_speed_percent(step), k_stops[i]);
        ASSERT_EQ(voice_speed_step(k_stops[i]), step);
        ASSERT_EQ(voice_speed_snap(k_stops[i]), k_stops[i]);
        ASSERT_EQ(voice_speed_is_stop(k_stops[i]), 1);
    }
    ASSERT_EQ(voice_speed_percent(-4), VOICE_SPEED_MIN);
    ASSERT_EQ(voice_speed_percent(7), VOICE_SPEED_MAX);
    ASSERT_EQ(voice_speed_percent(INT_MIN), VOICE_SPEED_MIN);
    ASSERT_EQ(voice_speed_percent(INT_MAX), VOICE_SPEED_MAX);
    TEST_END();
}

int test_vspeed_snap(void)
{
    TEST_BEGIN();
    ASSERT_EQ(voice_speed_snap(75), 70);      /* a tie takes the slower stop */
    ASSERT_EQ(voice_speed_snap(105), 100);
    ASSERT_EQ(voice_speed_snap(165), 155);
    ASSERT_EQ(voice_speed_snap(185), 175);
    ASSERT_EQ(voice_speed_snap(76), 80);
    ASSERT_EQ(voice_speed_snap(117), 110);
    ASSERT_EQ(voice_speed_snap(118), 125);
    ASSERT_EQ(voice_speed_snap(69), 70);
    ASSERT_EQ(voice_speed_snap(0), 70);
    ASSERT_EQ(voice_speed_snap(-100), 70);
    ASSERT_EQ(voice_speed_snap(196), 195);
    ASSERT_EQ(voice_speed_snap(INT_MIN), 70);
    ASSERT_EQ(voice_speed_snap(INT_MAX), 195);
    ASSERT_EQ(voice_speed_is_stop(105), 0);
    ASSERT_EQ(voice_speed_is_stop(0), 0);
    ASSERT_EQ(voice_speed_is_stop(INT_MAX), 0);
    TEST_END();
}

int test_vspeed_labels(void)
{
    TEST_BEGIN();
    static const char *k_want[] = {
        "0.7\xC3\x97", "0.8\xC3\x97", "0.9\xC3\x97", "Normal", "1.1\xC3\x97",
        "1.25\xC3\x97", "1.4\xC3\x97", "1.55\xC3\x97", "1.75\xC3\x97", "1.95\xC3\x97" };
    char b[32];
    int i;
    for (i = 0; i < 10; i++) {
        voice_speed_label(k_stops[i], b, sizeof b);
        ASSERT_STR_EQ(b, k_want[i]);
    }
    voice_speed_label(1000, b, sizeof b);     /* not a stop: the nearest one's */
    ASSERT_STR_EQ(b, "1.95\xC3\x97");
    memset(b, 'x', sizeof b);
    voice_speed_label(100, b, 0);
    ASSERT_EQ(b[0], 'x');
    voice_speed_label(100, b, 4);
    ASSERT_STR_EQ(b, "Nor");
    voice_speed_label(100, NULL, 8);
    TEST_END();
}

int test_vspeed_windows_rate(void)
{
    TEST_BEGIN();
    int base;
    for (base = -10; base <= 10; base++)
        ASSERT_EQ(voice_speed_windows_rate(100, base), base);
    ASSERT_EQ(voice_speed_windows_rate(70, 0), -3);
    ASSERT_EQ(voice_speed_windows_rate(195, 0), 6);
    ASSERT_EQ(voice_speed_windows_rate(125, 2), 4);
    ASSERT_EQ(voice_speed_windows_rate(195, 8), 10);
    ASSERT_EQ(voice_speed_windows_rate(70, -9), -10);
    ASSERT_EQ(voice_speed_windows_rate(100, INT_MAX), 10);
    ASSERT_EQ(voice_speed_windows_rate(100, INT_MIN), -10);
    ASSERT_EQ(voice_speed_windows_rate(195, INT_MAX), 10);
    TEST_END();
}
