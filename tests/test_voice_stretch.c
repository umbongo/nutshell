#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "test_framework.h"
#include "../src/core/voice_stretch.h"
#include "../src/core/voice_speed.h"

#define RATE 24000

/* A synthetic voiced sound: harmonics of a gliding-free 150 Hz pitch under a slow
 * syllable envelope. */
static int16_t *voiced(size_t n, double hz)
{
    int16_t *x = (int16_t *)malloc((n ? n : 1) * sizeof *x);
    size_t i;
    if (!x) return NULL;
    for (i = 0; i < n; i++) {
        double t = (double)i / RATE, w = 6.283185307179586 * hz * t;
        double env = 0.6 + 0.4 * sin(6.283185307179586 * 3.0 * t);
        x[i] = (int16_t)(env * (6000.0 * sin(w) + 3000.0 * sin(2 * w) + 1500.0 * sin(3 * w)));
    }
    return x;
}

/* Feeds x in blocks of `feed` and reads in blocks of `rd`; returns the output length. */
static size_t run(int percent, const int16_t *x, size_t n, size_t feed, size_t rd,
                  int16_t *y, size_t cap)
{
    static VoiceStretch s;
    size_t in = 0, out = 0, stuck = 0;
    voice_st_init(&s, percent);
    if (n == 0) voice_st_end(&s);
    while (!voice_st_drained(&s)) {
        size_t want = rd, got, took = 0;
        if (want > cap - out) want = cap - out;
        got = voice_st_read(&s, y + out, want);
        out += got;
        if (got == 0 && in < n) {
            size_t f = n - in < feed ? n - in : feed;
            took = voice_st_feed(&s, x + in, f);
            in += took;
            if (in == n) voice_st_end(&s);
        }
        if (got == 0 && took == 0) {
            if (++stuck > 4) return (size_t)-1;     /* deadlock */
        } else {
            stuck = 0;
        }
    }
    voice_st_wipe(&s);
    return out;
}

int test_vstretch_block_sizes_agree(void)
{
    TEST_BEGIN();
    static const size_t k_feed[] = { 1, 7, 360, 1000, 100000 };
    static const size_t k_read[] = { 100000, 1, 333, 1, 17 };
    static const int k_speed[] = { 70, 100, 125, 195 };
    const size_t n = 12000, cap = 30000;
    int16_t *x = voiced(n, 150.0);
    int16_t *a = (int16_t *)malloc(cap * sizeof *a), *b = (int16_t *)malloc(cap * sizeof *b);
    int sp, i;
    ASSERT_TRUE(x && a && b);
    for (sp = 0; sp < 4; sp++) {
        size_t na = run(k_speed[sp], x, n, n, cap, a, cap);
        for (i = 0; i < 5; i++) {
            size_t nb = run(k_speed[sp], x, n, k_feed[i], k_read[i], b, cap);
            ASSERT_EQ(nb, na);
            ASSERT_EQ(memcmp(a, b, na * sizeof *a), 0);
        }
    }
    free(x); free(a); free(b);
    TEST_END();
}

int test_vstretch_length(void)
{
    TEST_BEGIN();
    static const size_t k_n[] = { 0, 1, 2, 359, 360, 719, 720, 721, 800, 1000, 1439,
                                  1440, 1441, 1920, 2500, 4096, 5000, 24000, 50001 };
    const size_t cap = 80000;
    int16_t *x = voiced(50001, 150.0), *y = (int16_t *)malloc(cap * sizeof *y);
    int step, i;
    ASSERT_TRUE(x && y);
    for (step = VOICE_SPEED_STEP_MIN; step <= VOICE_SPEED_STEP_MAX; step++) {
        int p = voice_speed_percent(step);
        for (i = 0; i < (int)(sizeof k_n / sizeof *k_n); i++) {
            size_t n = k_n[i], m = run(p, x, n, 241, 512, y, cap);
            double want = (double)n * 100.0 / p;
            ASSERT_TRUE(m != (size_t)-1);
            ASSERT_TRUE(fabs((double)m - want) <= (double)VOICE_ST_HOP);
            if (n <= 1) ASSERT_EQ(m, n);
            /* the input's last samples are the output's last */
            if (n > 0) {
                size_t tail = n < 100 ? n : 100;
                ASSERT_TRUE(m >= tail);
                ASSERT_EQ(memcmp(y + m - tail, x + n - tail, tail * sizeof *y), 0);
            }
        }
    }
    free(x); free(y);
    TEST_END();
}

/* The period, by autocorrelation, of 40 ms from the middle. */
static double pitch_of(const int16_t *x, size_t n)
{
    size_t at = n / 2;
    int lag, best = 0;
    double top = 0;
    for (lag = 100; lag <= 240; lag++) {
        double xy = 0, xx = 1, yy = 1, c;
        int i;
        for (i = 0; i < 960; i++) {
            double a = x[at + (size_t)i], b = x[at + (size_t)(i + lag)];
            xy += a * b; xx += a * a; yy += b * b;
        }
        c = xy / sqrt(xx * yy);
        if (c > top) { top = c; best = lag; }
    }
    return best ? (double)RATE / best : 0;
}

int test_vstretch_keeps_pitch(void)
{
    TEST_BEGIN();
    const size_t n = 48000, cap = 80000;
    int16_t *x = voiced(n, 150.0), *y = (int16_t *)malloc(cap * sizeof *y);
    int step;
    ASSERT_TRUE(x && y);
    for (step = VOICE_SPEED_STEP_MIN; step <= VOICE_SPEED_STEP_MAX; step++) {
        size_t m = run(voice_speed_percent(step), x, n, 960, 960, y, cap);
        ASSERT_TRUE(m != (size_t)-1 && m > 4000);
        ASSERT_TRUE(fabs(pitch_of(y, m) - 150.0) <= 3.0);
    }
    free(x); free(y);
    TEST_END();
}

int test_vstretch_silence_and_full_scale(void)
{
    TEST_BEGIN();
    const size_t n = 9000, cap = 20000;
    int16_t *x = (int16_t *)calloc(n, sizeof *x), *y = (int16_t *)malloc(cap * sizeof *y);
    size_t i, m;
    int ok = 1;
    ASSERT_TRUE(x && y);
    m = run(125, x, n, 500, 500, y, cap);
    for (i = 0; i < m; i++) if (y[i] != 0) ok = 0;
    ASSERT_TRUE(ok);
    /* full scale stays full scale: a cross-fade of equals is that value */
    for (i = 0; i < n; i++) x[i] = 32767;
    m = run(70, x, n, 500, 500, y, cap);
    for (i = 0; i < m; i++) if (y[i] != 32767) ok = 0;
    ASSERT_TRUE(ok);
    for (i = 0; i < n; i++) x[i] = -32768;
    m = run(195, x, n, 500, 500, y, cap);
    for (i = 0; i < m; i++) if (y[i] != -32768) ok = 0;
    ASSERT_TRUE(ok);
    free(x); free(y);
    TEST_END();
}

int test_vstretch_underrun_and_held(void)
{
    TEST_BEGIN();
    static VoiceStretch s;
    const size_t n = 9000, cap = 20000;
    int16_t *x = voiced(n, 150.0);
    int16_t *a = (int16_t *)malloc(cap * sizeof *a), *b = (int16_t *)malloc(cap * sizeof *b);
    size_t na, nb = 0, first, got, in = 0, held;
    ASSERT_TRUE(x && a && b);
    na = run(140, x, n, n, cap, a, cap);

    voice_st_init(&s, 140);
    ASSERT_EQ(voice_st_held(&s), 0);
    ASSERT_EQ(voice_st_read(&s, b, cap), 0);
    ASSERT_EQ(voice_st_drained(&s), 0);
    ASSERT_EQ(voice_st_feed(&s, x, 3000), 3000);
    ASSERT_EQ(voice_st_held(&s), 3000);
    first = voice_st_read(&s, b, cap);                 /* all that 3000 samples allow */
    ASSERT_TRUE(first > 0 && first < 3000);
    held = voice_st_held(&s);
    ASSERT_TRUE(held > 0 && held < 3000);
    ASSERT_EQ(voice_st_read(&s, b, cap), 0);
    ASSERT_EQ(voice_st_held(&s), held);
    nb = first;
    in = 3000;
    while (in < n) {
        in += voice_st_feed(&s, x + in, n - in);
        nb += voice_st_read(&s, b + nb, cap - nb);
    }
    voice_st_end(&s);
    ASSERT_EQ(voice_st_feed(&s, x, 1), 0);             /* nothing after the end */
    held = voice_st_held(&s);
    while ((got = voice_st_read(&s, b + nb, 100)) != 0) {
        ASSERT_TRUE(voice_st_held(&s) <= held);
        held = voice_st_held(&s);
        nb += got;
    }
    ASSERT_EQ(voice_st_drained(&s), 1);
    ASSERT_EQ(voice_st_held(&s), 0);
    ASSERT_EQ(nb, na);
    ASSERT_EQ(memcmp(a, b, na * sizeof *a), 0);
    free(x); free(a); free(b);
    TEST_END();
}

int test_vstretch_never_full(void)
{
    TEST_BEGIN();
    static VoiceStretch s;
    static const int k_speed[] = { 50, 70, 100, 195, 200 };
    int16_t *x = voiced(60000, 150.0), out[64];
    int sp;
    ASSERT_NOT_NULL(x);
    for (sp = 0; sp < 5; sp++) {
        size_t in = 0;
        int ok = 1;
        voice_st_init(&s, k_speed[sp]);
        while (in < 60000 && ok) {
            if (voice_st_read(&s, out, 64) == 0) {
                size_t took = voice_st_feed(&s, x + in, 60000 - in);
                if (took == 0) ok = 0;
                in += took;
            }
            if (voice_st_held(&s) > in) ok = 0;
        }
        ASSERT_TRUE(ok);
    }
    free(x);
    TEST_END();
}

int test_vstretch_init_end_wipe(void)
{
    TEST_BEGIN();
    static VoiceStretch s;
    int16_t x[4] = { 1, 2, 3, 4 }, out[8];
    voice_st_init(&s, 10);
    ASSERT_EQ(s.percent, 50);
    voice_st_init(&s, 1000);
    ASSERT_EQ(s.percent, 200);
    voice_st_init(&s, 125);
    voice_st_end(&s);                                   /* nothing fed */
    ASSERT_EQ(voice_st_drained(&s), 1);
    ASSERT_EQ(voice_st_held(&s), 0);
    ASSERT_EQ(voice_st_read(&s, out, 8), 0);
    voice_st_init(&s, 125);
    ASSERT_EQ(voice_st_feed(&s, x, 4), 4);
    voice_st_wipe(&s);
    ASSERT_EQ(s.in[0], 0);
    ASSERT_EQ(s.in_n, 0);
    ASSERT_EQ(voice_st_held(&s), 0);
    ASSERT_EQ(s.percent, 125);
    TEST_END();
}
