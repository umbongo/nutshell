/* src/core/voice_speed.h -- how fast replies are read aloud: the ten stops of
 * the Speed slider, what Settings.voice_speed holds, and what each engine is
 * given for it. Pure. Design:
 * docs/superpowers/specs/2026-12-28-voice-speed-design.md
 *
 * A stop is a step from VOICE_SPEED_STEP_MIN to VOICE_SPEED_STEP_MAX, 0 being
 * normal speed. The steps are the Windows voice's own (ISpVoice::SetRate, each
 * 3^(1/10) times the one before), because it takes nothing between them. The
 * config holds the matching whole percentage. */
#ifndef NUTSHELL_VOICE_SPEED_H
#define NUTSHELL_VOICE_SPEED_H

#include <stddef.h>

#define VOICE_SPEED_STEP_MIN (-3)
#define VOICE_SPEED_STEP_MAX 6
#define VOICE_SPEED_NORMAL 100          /* percent */
#define VOICE_SPEED_MIN 70
#define VOICE_SPEED_MAX 195

/* What both Play buttons speak: about 8 seconds at normal speed. */
#define VOICE_SPEED_SAMPLE \
    "Hello. This is how replies will sound at this speed. If it feels too fast or too slow, " \
    "move the slider and press Play again."

/* 70 80 90 100 110 125 140 155 175 195 for steps -3 to 6; a step outside is clamped. */
int voice_speed_percent(int step);
/* The step whose percentage is nearest (a tie takes the slower one); anything
 * outside the range takes the end. */
int voice_speed_step(int percent);
/* percent moved to the nearest stop. */
int voice_speed_snap(int percent);
/* 1 when percent is exactly a stop. */
int voice_speed_is_stop(int percent);
/* "0.7x" "0.9x" "Normal" "1.1x" "1.25x" "1.95x", with the real multiplication sign (UTF-8). */
void voice_speed_label(int percent, char *out, size_t cap);
/* The ISpVoice rate for `percent`: `base`, the rate the user's Windows gives a
 * new voice (Control Panel), plus the step, within -10..10. Normal leaves it alone. */
int voice_speed_windows_rate(int percent, int base);

#endif /* NUTSHELL_VOICE_SPEED_H */
