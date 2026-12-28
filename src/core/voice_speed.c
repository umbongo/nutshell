#include "voice_speed.h"

#include <stdio.h>

/* Each about 3^(1/10) times the one before: the Windows voice's own steps. */
static const int k_percent[VOICE_SPEED_STEP_MAX - VOICE_SPEED_STEP_MIN + 1] = {
    70, 80, 90, 100, 110, 125, 140, 155, 175, 195
};

int voice_speed_percent(int step)
{
    if (step < VOICE_SPEED_STEP_MIN) step = VOICE_SPEED_STEP_MIN;
    if (step > VOICE_SPEED_STEP_MAX) step = VOICE_SPEED_STEP_MAX;
    return k_percent[step - VOICE_SPEED_STEP_MIN];
}

int voice_speed_step(int percent)
{
    int step = VOICE_SPEED_STEP_MIN;
    /* past the midpoint of two stops is the faster one; the midpoint is not */
    while (step < VOICE_SPEED_STEP_MAX &&
           percent > (voice_speed_percent(step) + voice_speed_percent(step + 1)) / 2)
        step++;
    return step;
}

int voice_speed_snap(int percent)
{
    return voice_speed_percent(voice_speed_step(percent));
}

int voice_speed_is_stop(int percent)
{
    return voice_speed_snap(percent) == percent;
}

void voice_speed_label(int percent, char *out, size_t cap)
{
    int p;
    if (!out || cap == 0) return;
    p = voice_speed_snap(percent);
    if (p == VOICE_SPEED_NORMAL)
        (void)snprintf(out, cap, "Normal");
    else if (p % 10 == 0)
        (void)snprintf(out, cap, "%d.%d\xC3\x97", p / 100, p % 100 / 10);
    else
        (void)snprintf(out, cap, "%d.%02d\xC3\x97", p / 100, p % 100);
}

int voice_speed_windows_rate(int percent, int base)
{
    int rate;
    if (base < -10) base = -10;
    if (base > 10) base = 10;
    rate = base + voice_speed_step(percent);
    if (rate < -10) rate = -10;
    if (rate > 10) rate = 10;
    return rate;
}
