#include <stdlib.h>
#include <string.h>
#include "test_framework.h"
#include "../src/core/voice_playq.h"
#include "../src/core/voice_stretch.h"

static int16_t *mk(size_t n, int start)
{
    int16_t *s = (int16_t *)malloc(n * sizeof(int16_t));
    size_t i;
    if (!s) return NULL;
    for (i = 0; i < n; i++) s[i] = (int16_t)(start + (int)i);
    return s;
}

int test_vplayq_order_and_pos(void)
{
    TEST_BEGIN();
    VoicePlayQ *q = voice_playq_new();
    int16_t out[120];
    VoicePlayPos pos = {99, 99, 99};
    size_t i, got;
    int ok = 1;
    ASSERT_NOT_NULL(q);
    ASSERT_EQ(voice_playq_push(q, 5, 0, mk(100, 0), 100), 1);
    ASSERT_EQ(voice_playq_push(q, 5, 1, mk(50, 1000), 50), 1);
    got = voice_playq_read(q, out, 120, &pos);
    ASSERT_EQ(got, 120);
    for (i = 0; i < 100; i++) if (out[i] != (int16_t)i) ok = 0;
    for (i = 100; i < 120; i++) if (out[i] != (int16_t)(1000 + (i - 100))) ok = 0;
    ASSERT_TRUE(ok);
    ASSERT_EQ(pos.reply_id, 5);
    ASSERT_EQ(pos.chunk, 1);
    ASSERT_EQ(pos.frames_in_chunk, 20);
    voice_playq_free(q);
    TEST_END();
}

int test_vplayq_flush_drops_late_data(void)
{
    TEST_BEGIN();
    VoicePlayQ *q = voice_playq_new();
    int16_t out[10];
    ASSERT_EQ(voice_playq_push(q, 1, 0, mk(10, 1), 10), 1);
    voice_playq_flush(q, 2);
    ASSERT_EQ(voice_playq_push(q, 1, 1, mk(10, 1), 10), 0);
    ASSERT_EQ(voice_playq_read(q, out, 10, NULL), 0);
    ASSERT_EQ(voice_playq_push(q, 2, 0, mk(10, 7), 10), 1);
    ASSERT_EQ(voice_playq_read(q, out, 10, NULL), 10);
    ASSERT_EQ(out[0], 7);
    /* a stale end marker never fires take_end */
    voice_playq_end(q, 1);
    ASSERT_EQ(voice_playq_read(q, out, 10, NULL), 0);
    ASSERT_EQ(voice_playq_take_end(q, NULL), 0);
    /* flush also discards a reached-but-untaken end */
    voice_playq_end(q, 2);
    voice_playq_read(q, NULL, 0, NULL);
    voice_playq_flush(q, 3);
    ASSERT_EQ(voice_playq_take_end(q, NULL), 0);
    voice_playq_free(q);
    TEST_END();
}

int test_vplayq_underrun_not_done(void)
{
    TEST_BEGIN();
    VoicePlayQ *q = voice_playq_new();
    int16_t out[200];
    unsigned id = 0;
    voice_playq_push(q, 3, 0, mk(100, 0), 100);
    ASSERT_EQ(voice_playq_read(q, out, 200, NULL), 100);
    ASSERT_EQ(voice_playq_take_end(q, &id), 0);
    voice_playq_push(q, 3, 1, mk(50, 0), 50);
    voice_playq_end(q, 3);
    ASSERT_EQ(voice_playq_read(q, out, 200, NULL), 50);
    ASSERT_EQ(voice_playq_take_end(q, &id), 1);
    ASSERT_EQ(id, 3);
    ASSERT_EQ(voice_playq_take_end(q, &id), 0);
    voice_playq_free(q);
    TEST_END();
}

int test_vplayq_gain(void)
{
    TEST_BEGIN();
    VoicePlayQ *q = voice_playq_new();
    int16_t out[3];
    int16_t *s = mk(3, 0);
    s[0] = 10000; s[1] = -32768; s[2] = 32767;
    voice_playq_set_gain(q, 18);   /* Q16 11796; truncating shift: 10000 -> 1799 */
    voice_playq_push(q, 1, 0, s, 3);
    ASSERT_EQ(voice_playq_read(q, out, 3, NULL), 3);
    ASSERT_EQ(out[0], 1799);
    ASSERT_TRUE(out[1] < 0 && out[1] > -6000);
    s = mk(3, 0);
    s[0] = 10000; s[1] = -32768; s[2] = 32767;
    voice_playq_set_gain(q, 100);
    voice_playq_push(q, 1, 1, s, 3);
    ASSERT_EQ(voice_playq_read(q, out, 3, NULL), 3);
    ASSERT_EQ(out[0], 10000);
    ASSERT_EQ(out[1], -32768);
    ASSERT_EQ(out[2], 32767);
    /* clamping */
    s = mk(1, 0); s[0] = 1000;
    voice_playq_set_gain(q, 250);
    voice_playq_push(q, 1, 2, s, 1);
    voice_playq_read(q, out, 1, NULL);
    ASSERT_EQ(out[0], 1000);
    s = mk(1, 0); s[0] = 1000;
    voice_playq_set_gain(q, -5);
    voice_playq_push(q, 1, 3, s, 1);
    voice_playq_read(q, out, 1, NULL);
    ASSERT_EQ(out[0], 0);
    voice_playq_free(q);
    TEST_END();
}

int test_vplayq_end_without_data(void)
{
    TEST_BEGIN();
    VoicePlayQ *q = voice_playq_new();
    unsigned id = 0;
    voice_playq_end(q, 4);
    ASSERT_EQ(voice_playq_read(q, NULL, 0, NULL), 0);
    ASSERT_EQ(voice_playq_take_end(q, &id), 1);
    ASSERT_EQ(id, 4);
    ASSERT_EQ(voice_playq_take_end(q, &id), 0);
    voice_playq_free(q);
    TEST_END();
}

int test_vplayq_wrap_ids(void)
{
    TEST_BEGIN();
    VoicePlayQ *q = voice_playq_new();
    int16_t out[4];
    voice_playq_flush(q, 1);
    ASSERT_EQ(voice_playq_push(q, 0xFFFFFFFEu, 0, mk(4, 0), 4), 0);
    ASSERT_EQ(voice_playq_push(q, 1, 0, mk(4, 0), 4), 1);
    ASSERT_EQ(voice_playq_read(q, out, 4, NULL), 4);
    voice_playq_free(q);
    TEST_END();
}

int test_vplayq_queued_frames(void)
{
    TEST_BEGIN();
    VoicePlayQ *q = voice_playq_new();
    int16_t out[30];
    ASSERT_EQ(voice_playq_queued_frames(q), 0);
    voice_playq_push(q, 1, 0, mk(20, 0), 20);
    voice_playq_push(q, 1, 1, mk(30, 0), 30);
    ASSERT_EQ(voice_playq_queued_frames(q), 50);
    voice_playq_read(q, out, 30, NULL);
    ASSERT_EQ(voice_playq_queued_frames(q), 20);
    voice_playq_flush(q, 2);
    ASSERT_EQ(voice_playq_queued_frames(q), 0);
    voice_playq_free(q);
    TEST_END();
}

int test_vplayq_empty_push(void)
{
    TEST_BEGIN();
    VoicePlayQ *q = voice_playq_new();
    int16_t out[4];
    ASSERT_EQ(voice_playq_push(q, 1, 0, mk(4, 0), 0), 0);   /* n == 0: freed */
    ASSERT_EQ(voice_playq_push(q, 1, 0, NULL, 4), 0);
    ASSERT_EQ(voice_playq_queued_frames(q), 0);
    ASSERT_EQ(voice_playq_read(q, out, 4, NULL), 0);
    voice_playq_free(q);
    TEST_END();
}

int test_vplayq_pos_accumulates_across_blocks(void)
{
    TEST_BEGIN();
    VoicePlayQ *q = voice_playq_new();
    int16_t out[100];
    VoicePlayPos pos = {99, 99, 99};
    ASSERT_NOT_NULL(q);
    /* one chunk arrives as three blocks, then the next chunk's first block */
    ASSERT_EQ(voice_playq_push(q, 4, 0, mk(30, 1), 30), 1);
    ASSERT_EQ(voice_playq_push(q, 4, 0, mk(30, 1), 30), 1);
    ASSERT_EQ(voice_playq_push(q, 4, 0, mk(30, 1), 30), 1);
    ASSERT_EQ(voice_playq_push(q, 4, 1, mk(20, 1), 20), 1);
    /* a read ending in the third block, then a read across the block boundary */
    ASSERT_EQ(voice_playq_read(q, out, 70, &pos), 70);
    ASSERT_EQ(pos.chunk, 0);
    ASSERT_EQ(pos.frames_in_chunk, 70);
    ASSERT_EQ(voice_playq_read(q, out, 20, &pos), 20);
    ASSERT_EQ(pos.chunk, 0);
    ASSERT_EQ(pos.frames_in_chunk, 90);
    ASSERT_EQ(voice_playq_read(q, out, 5, &pos), 5);
    ASSERT_EQ(pos.chunk, 1);
    ASSERT_EQ(pos.frames_in_chunk, 5);
    /* after a flush the count starts over, even for the same reply and chunk */
    voice_playq_flush(q, 4);
    ASSERT_EQ(voice_playq_push(q, 4, 1, mk(10, 1), 10), 1);
    ASSERT_EQ(voice_playq_read(q, out, 10, &pos), 10);
    ASSERT_EQ(pos.frames_in_chunk, 10);
    voice_playq_free(q);
    TEST_END();
}

/* ---- reading speed ------------------------------------------------------ */

#define CAP 40000
static const int k_speeds[] = { 70, 125, 195 };

/* A sawtooth with a 160-sample period: something for the stretcher to match. */
static int16_t *saw(size_t n, int start)
{
    int16_t *s = (int16_t *)malloc(n * sizeof *s);
    size_t i;
    if (!s) return NULL;
    for (i = 0; i < n; i++) s[i] = (int16_t)(((int)i + start) % 160 * 100 - 8000);
    return s;
}

/* What the stretcher alone makes of n samples of saw(). */
static size_t ref(int percent, size_t n, int start, int16_t *out)
{
    static VoiceStretch s;
    int16_t *x = saw(n, start);
    size_t in = 0, got = 0;
    if (!x) return 0;
    voice_st_init(&s, percent);
    while (!voice_st_drained(&s)) {
        got += voice_st_read(&s, out + got, CAP - got);
        in += voice_st_feed(&s, x + in, n - in);
        if (in == n) voice_st_end(&s);
    }
    free(x);
    return got;
}

/* Reads in odd sizes until nothing more comes. */
static size_t drain(VoicePlayQ *q, int16_t *out, VoicePlayPos *pos)
{
    size_t got = 0, n;
    while ((n = voice_playq_read(q, out + got, 333, pos)) != 0) got += n;
    return got;
}

int test_vplayq_speed_stretches_across_chunks(void)
{
    TEST_BEGIN();
    static int16_t a[CAP], b[CAP];
    int i;
    for (i = 0; i < 3; i++) {
        VoicePlayQ *q = voice_playq_new();
        VoicePlayPos pos = {0, 0, 0};
        unsigned id = 0;
        size_t na, nb;
        ASSERT_NOT_NULL(q);
        voice_playq_set_speed(q, k_speeds[i]);
        /* saw(n, start) continues across the two chunks */
        voice_playq_push(q, 1, 0, saw(5000, 0), 5000);
        voice_playq_push(q, 1, 1, saw(3000, 5000), 3000);
        voice_playq_end(q, 1);
        ASSERT_EQ(voice_playq_queued_frames(q), 8000);
        nb = drain(q, b, &pos);
        na = ref(k_speeds[i], 8000, 0, a);
        ASSERT_EQ(nb, na);
        ASSERT_EQ(memcmp(a, b, na * sizeof *a), 0);
        ASSERT_EQ(pos.chunk, 1);
        ASSERT_EQ(pos.frames_in_chunk, 3000);       /* exactly the chunk's total */
        ASSERT_EQ(voice_playq_queued_frames(q), 0);
        ASSERT_EQ(voice_playq_take_end(q, &id), 1);
        ASSERT_EQ(id, 1);
        voice_playq_free(q);
    }
    TEST_END();
}

int test_vplayq_speed_position(void)
{
    TEST_BEGIN();
    static int16_t out[CAP];
    int i;
    for (i = 0; i < 3; i++) {
        VoicePlayQ *q = voice_playq_new();
        VoicePlayPos pos = {0, 0, 0};
        uint64_t last = 0, heard = 0;
        size_t n;
        int ok = 1;
        voice_playq_set_speed(q, k_speeds[i]);
        voice_playq_push(q, 1, 0, saw(9000, 0), 9000);
        voice_playq_end(q, 1);
        while ((n = voice_playq_read(q, out, 500, &pos)) != 0) {
            heard += n;
            if (pos.frames_in_chunk < last || pos.frames_in_chunk > 9000) ok = 0;
            /* source frames: what was heard, at the speed */
            if (pos.frames_in_chunk < 9000 &&
                pos.frames_in_chunk > heard * (uint64_t)k_speeds[i] / 100u) ok = 0;
            last = pos.frames_in_chunk;
        }
        ASSERT_TRUE(ok);
        ASSERT_EQ(last, 9000);
        voice_playq_free(q);
    }
    TEST_END();
}

int test_vplayq_speed_underrun_then_end(void)
{
    TEST_BEGIN();
    static int16_t a[CAP], b[CAP];
    int i;
    for (i = 0; i < 3; i++) {
        VoicePlayQ *q = voice_playq_new();
        VoicePlayPos pos = {0, 0, 0};
        unsigned id = 0;
        size_t na, nb;
        voice_playq_set_speed(q, k_speeds[i]);
        voice_playq_push(q, 1, 0, saw(6000, 0), 6000);
        nb = drain(q, b, &pos);                      /* underrun mid-reply */
        ASSERT_TRUE(nb > 0);
        ASSERT_TRUE(voice_playq_queued_frames(q) > 0);
        ASSERT_TRUE(pos.frames_in_chunk < 6000);
        ASSERT_EQ(voice_playq_take_end(q, &id), 0);
        voice_playq_end(q, 1);                       /* only held samples are left */
        ASSERT_EQ(voice_playq_read(q, NULL, 0, NULL), 0);
        ASSERT_EQ(voice_playq_take_end(q, &id), 0);  /* a walk skips no held audio */
        ASSERT_TRUE(voice_playq_queued_frames(q) > 0);
        nb += drain(q, b + nb, &pos);
        na = ref(k_speeds[i], 6000, 0, a);
        ASSERT_EQ(nb, na);
        ASSERT_EQ(memcmp(a, b, na * sizeof *a), 0);
        ASSERT_EQ(pos.frames_in_chunk, 6000);
        ASSERT_EQ(voice_playq_queued_frames(q), 0);
        ASSERT_EQ(voice_playq_take_end(q, &id), 1);
        voice_playq_free(q);
    }
    TEST_END();
}

int test_vplayq_speed_short_first_block(void)
{
    TEST_BEGIN();
    static int16_t out[CAP];
    VoicePlayQ *q = voice_playq_new();
    unsigned id = 0;
    voice_playq_set_speed(q, 125);
    voice_playq_push(q, 1, 0, saw(10, 0), 10);
    ASSERT_EQ(voice_playq_read(q, out, 100, NULL), 0);
    ASSERT_EQ(voice_playq_queued_frames(q), 10);
    voice_playq_end(q, 1);
    ASSERT_EQ(voice_playq_read(q, out, 100, NULL), 10);
    ASSERT_EQ(voice_playq_queued_frames(q), 0);
    ASSERT_EQ(voice_playq_take_end(q, &id), 1);
    /* an end with no data at all */
    voice_playq_end(q, 2);
    ASSERT_EQ(voice_playq_read(q, NULL, 0, NULL), 0);
    ASSERT_EQ(voice_playq_take_end(q, &id), 1);
    ASSERT_EQ(id, 2);
    voice_playq_free(q);
    TEST_END();
}

int test_vplayq_speed_replies_not_blended(void)
{
    TEST_BEGIN();
    static int16_t a[CAP], b[CAP];
    int i, ended;
    for (i = 0; i < 3; i++) {
        for (ended = 0; ended < 2; ended++) {        /* with and without the first end */
            VoicePlayQ *q = voice_playq_new();
            unsigned id = 0;
            size_t na, nb;
            voice_playq_set_speed(q, k_speeds[i]);
            voice_playq_push(q, 1, 0, saw(4000, 0), 4000);
            if (ended) voice_playq_end(q, 1);
            voice_playq_push(q, 2, 0, saw(3000, 77), 3000);
            voice_playq_end(q, 2);
            nb = drain(q, b, NULL);
            na = ref(k_speeds[i], 4000, 0, a);
            na += ref(k_speeds[i], 3000, 77, a + na);
            ASSERT_EQ(nb, na);
            ASSERT_EQ(memcmp(a, b, na * sizeof *a), 0);
            if (ended) {
                ASSERT_EQ(voice_playq_take_end(q, &id), 1);
                ASSERT_EQ(id, 1);
            }
            ASSERT_EQ(voice_playq_take_end(q, &id), 1);
            ASSERT_EQ(id, 2);
            voice_playq_free(q);
        }
    }
    TEST_END();
}

int test_vplayq_speed_exact_fill_ends_at_once(void)
{
    TEST_BEGIN();
    static int16_t a[CAP], b[CAP];
    VoicePlayQ *q = voice_playq_new();
    unsigned id = 0;
    size_t na = ref(125, 4000, 0, a);
    voice_playq_set_speed(q, 125);
    voice_playq_push(q, 1, 0, saw(4000, 0), 4000);
    voice_playq_end(q, 1);
    ASSERT_EQ(voice_playq_read(q, b, na, NULL), na);  /* the buffer ends where the reply does */
    ASSERT_EQ(voice_playq_queued_frames(q), 0);
    ASSERT_EQ(voice_playq_take_end(q, &id), 1);
    voice_playq_free(q);
    TEST_END();
}

int test_vplayq_speed_flush_and_gain(void)
{
    TEST_BEGIN();
    static int16_t a[CAP], b[CAP];
    int i;
    for (i = 0; i < 3; i++) {
        VoicePlayQ *q = voice_playq_new();
        size_t na, nb, k;
        int ok = 1;
        voice_playq_set_speed(q, k_speeds[i]);
        voice_playq_push(q, 1, 0, saw(5000, 0), 5000);
        ASSERT_EQ(voice_playq_read(q, b, 500, NULL), 500);
        voice_playq_flush(q, 2);
        ASSERT_EQ(voice_playq_queued_frames(q), 0);
        ASSERT_EQ(voice_playq_read(q, b, 500, NULL), 0);
        voice_playq_push(q, 2, 0, saw(4000, 33), 4000);
        voice_playq_end(q, 2);
        na = ref(k_speeds[i], 4000, 33, a);
        nb = voice_playq_read(q, b, 500, NULL);
        for (k = 0; k < nb; k++) if (b[k] != a[k]) ok = 0;
        voice_playq_set_gain(q, 50);                 /* a duck acts on the next read */
        nb += drain(q, b + nb, NULL);
        ASSERT_EQ(nb, na);
        for (k = 500; k < nb; k++) if (b[k] != (int16_t)((a[k] * 32768) >> 16)) ok = 0;
        ASSERT_TRUE(ok);
        voice_playq_free(q);
    }
    TEST_END();
}

int test_vplayq_speed_change_waits_for_next_reply(void)
{
    TEST_BEGIN();
    static int16_t a[CAP], b[CAP];
    int i;
    for (i = 0; i < 3; i++) {
        VoicePlayQ *q = voice_playq_new();
        size_t na, nb;
        /* at normal speed, changed mid-reply */
        voice_playq_push(q, 1, 0, saw(3000, 0), 3000);
        voice_playq_end(q, 1);
        voice_playq_push(q, 2, 0, saw(3000, 5), 3000);
        voice_playq_end(q, 2);
        ASSERT_EQ(voice_playq_read(q, b, 100, NULL), 100);
        voice_playq_set_speed(q, k_speeds[i]);
        nb = 100 + drain(q, b + 100, NULL);
        {
            int16_t *x = saw(3000, 0);
            ASSERT_EQ(memcmp(b, x, 3000 * sizeof *x), 0);
            free(x);
        }
        na = ref(k_speeds[i], 3000, 5, a);
        ASSERT_EQ(nb, 3000 + na);
        ASSERT_EQ(memcmp(b + 3000, a, na * sizeof *a), 0);

        /* mid-reply while stretching: this reply keeps its speed */
        voice_playq_push(q, 3, 0, saw(3000, 9), 3000);
        voice_playq_end(q, 3);
        voice_playq_push(q, 4, 0, saw(2000, 1), 2000);
        voice_playq_end(q, 4);
        nb = voice_playq_read(q, b, 100, NULL);
        voice_playq_set_speed(q, 100);
        nb += drain(q, b + nb, NULL);
        na = ref(k_speeds[i], 3000, 9, a);
        ASSERT_EQ(nb, na + 2000);
        ASSERT_EQ(memcmp(b, a, na * sizeof *a), 0);

        /* nothing consumed yet: at once */
        voice_playq_push(q, 5, 0, saw(3000, 2), 3000);
        voice_playq_end(q, 5);
        voice_playq_set_speed(q, k_speeds[i]);
        nb = drain(q, b, NULL);
        ASSERT_EQ(nb, ref(k_speeds[i], 3000, 2, a));
        voice_playq_free(q);
    }
    TEST_END();
}

/* The speed the queued audio is being read at: a change waits for the next reply. */
int test_vplayq_speed_in_use(void)
{
    TEST_BEGIN();
    VoicePlayQ *q = voice_playq_new();
    int16_t out[100];
    ASSERT_EQ(voice_playq_speed(NULL), 100);
    ASSERT_EQ(voice_playq_speed(q), 100);
    voice_playq_set_speed(q, 195);
    ASSERT_EQ(voice_playq_speed(q), 195);
    voice_playq_push(q, 1, 0, saw(3000, 0), 3000);
    (void)voice_playq_read(q, out, 100, NULL);
    voice_playq_set_speed(q, 70);
    ASSERT_EQ(voice_playq_speed(q), 195);
    voice_playq_flush(q, 2);
    ASSERT_EQ(voice_playq_speed(q), 70);
    voice_playq_free(q);
    TEST_END();
}
