#include "test_framework.h"
#include "out_queue.h"

#include <stdlib.h>
#include <string.h>

/* Takes the head span fully and consumes it; returns its length. */
static size_t take_all(OutQueue *q, unsigned char *dst, size_t room)
{
    size_t n = 0;
    const char *p = outq_head(q, &n);
    if (!p || n > room) return 0;
    memcpy(dst, p, n);
    outq_consume_at(q, n, 0);
    return n;
}

int test_outq_order_across_blocks(void)
{
    TEST_BEGIN();
    OutQueue q; outq_init(&q, 0);
    unsigned char in[40000], out[40000];
    for (size_t i = 0; i < sizeof in; i++) in[i] = (unsigned char)(i % 251);
    ASSERT_EQ(outq_push(&q, in, sizeof in, 1), 40000L);
    size_t got = 0, n;
    int spans = 0;
    while ((n = take_all(&q, out + got, sizeof out - got)) > 0) {
        ASSERT_TRUE(n <= 16384u);
        got += n;
        spans++;
    }
    ASSERT_EQ(got, (size_t)40000);
    ASSERT_TRUE(spans >= 3);
    ASSERT_EQ(memcmp(in, out, sizeof in), 0);
    ASSERT_EQ(outq_len(&q), (size_t)0);
    outq_free(&q);
    TEST_END();
}

int test_outq_span_stable_across_pushes(void)
{
    TEST_BEGIN();
    OutQueue q; outq_init(&q, 0);
    outq_push(&q, "abc", 3, 1);
    size_t n = 0;
    const char *p = outq_head(&q, &n);
    ASSERT_EQ(n, (size_t)3);
    outq_push(&q, "def", 3, 2);
    size_t n2 = 0;
    const char *p2 = outq_head(&q, &n2);
    ASSERT_TRUE(p2 == p);
    ASSERT_EQ(n2, (size_t)3);
    outq_consume_at(&q, 3, 0);
    const char *p3 = outq_head(&q, &n);
    ASSERT_EQ(n, (size_t)3);
    ASSERT_TRUE(p3 != NULL && memcmp(p3, "def", 3) == 0);
    outq_free(&q);
    TEST_END();
}

int test_outq_partial_consume(void)
{
    TEST_BEGIN();
    OutQueue q; outq_init(&q, 0);
    outq_push(&q, "hello", 5, 1);
    size_t n = 0;
    const char *p = outq_head(&q, &n);
    outq_consume_at(&q, 2, 0);
    size_t n2 = 0;
    const char *p2 = outq_head(&q, &n2);
    ASSERT_TRUE(p2 == p + 2);
    ASSERT_EQ(n2, (size_t)3);
    outq_free(&q);
    TEST_END();
}

int test_outq_consume_out_of_range_ignored(void)
{
    TEST_BEGIN();
    OutQueue q; outq_init(&q, 0);
    outq_push(&q, "hello", 5, 1);
    size_t n = 0;
    const char *p = outq_head(&q, &n);
    outq_consume_at(&q, 0, 0);
    outq_consume_at(&q, 6, 0);
    ASSERT_EQ(outq_len(&q), (size_t)5);
    size_t n2 = 0;
    ASSERT_TRUE(outq_head(&q, &n2) == p);
    ASSERT_EQ(n2, (size_t)5);
    outq_free(&q);
    TEST_END();
}

int test_outq_cap_refuses_whole(void)
{
    TEST_BEGIN();
    OutQueue q; outq_init(&q, 1000);
    char buf[1000]; memset(buf, 'x', sizeof buf);
    ASSERT_EQ(outq_push(&q, buf, 900, 1), 900L);
    ASSERT_EQ(outq_push(&q, buf, 101, 1), -1L);
    ASSERT_EQ(outq_len(&q), (size_t)900);
    ASSERT_EQ(outq_push(&q, buf, 100, 1), 100L);
    outq_free(&q);
    TEST_END();
}

int test_outq_small_write_room(void)
{
    TEST_BEGIN();
    OutQueue q; outq_init(&q, 1000);
    char buf[1000]; memset(buf, 'x', sizeof buf);
    ASSERT_EQ(outq_push(&q, buf, 1000, 1), 1000L);
    int ok = 1;
    for (int i = 0; i < 1024; i++)
        if (outq_push(&q, buf, 64, 1) != 64) ok = 0;
    ASSERT_TRUE(ok);
    ASSERT_EQ(outq_len(&q), (size_t)(1000 + 65536));
    ASSERT_EQ(outq_push(&q, buf, 64, 1), -1L);
    ASSERT_EQ(outq_push(&q, buf, 1, 1), -1L);
    outq_free(&q);

    outq_init(&q, 1000);
    ASSERT_EQ(outq_push(&q, buf, 999, 1), 999L);
    ASSERT_EQ(outq_push(&q, buf, 65, 1), -1L);
    outq_free(&q);
    TEST_END();
}

int test_outq_default_cap(void)
{
    TEST_BEGIN();
    OutQueue q; outq_init(&q, 0);
    ASSERT_EQ(q.cap, (size_t)16777216);
    outq_free(&q);
    TEST_END();
}

int test_outq_zero_length_push(void)
{
    TEST_BEGIN();
    OutQueue q; outq_init(&q, 0);
    ASSERT_EQ(outq_push(&q, NULL, 0, 5), 0L);
    ASSERT_EQ(outq_len(&q), (size_t)0);
    ASSERT_EQ(outq_stalled_ms(&q, 9000), 0UL);
    outq_free(&q);
    TEST_END();
}

int test_outq_progress_clock(void)
{
    TEST_BEGIN();
    OutQueue q; outq_init(&q, 0);
    ASSERT_EQ(outq_stalled_ms(&q, 5000), 0UL);
    outq_push(&q, "ab", 2, 1000);
    ASSERT_EQ(outq_stalled_ms(&q, 1500), 500UL);
    outq_push(&q, "cd", 2, 2000);       /* non-empty: clock keeps running */
    ASSERT_EQ(outq_stalled_ms(&q, 2500), 1500UL);
    size_t n; (void)outq_head(&q, &n);
    outq_consume_at(&q, 1, 3000);
    ASSERT_EQ(outq_stalled_ms(&q, 3100), 100UL);
    (void)outq_head(&q, &n);
    outq_consume_at(&q, n, 3200);
    ASSERT_EQ(outq_len(&q), (size_t)0);
    ASSERT_EQ(outq_stalled_ms(&q, 4000), 0UL);
    outq_push(&q, "x", 1, 0xFFFFFF00UL);
    ASSERT_EQ(outq_stalled_ms(&q, 0x100UL), 0x200UL);
    outq_free(&q);
    TEST_END();
}

int test_outq_wipes_consumed_bytes(void)
{
    TEST_BEGIN();
    OutQueue q; outq_init(&q, 0);
    outq_push(&q, "secret", 6, 1);
    size_t n;
    const char *p = outq_head(&q, &n);
    outq_consume_at(&q, 3, 0);
    ASSERT_EQ(p[0], '\0');
    ASSERT_EQ(p[1], '\0');
    ASSERT_EQ(p[2], '\0');
    ASSERT_EQ(p[3], 'r');
    outq_free(&q);
    TEST_END();
}

static int g_rel_calls, g_rel_dirty;
static void rel_hook(const unsigned char *d, size_t n)
{
    g_rel_calls++;
    for (size_t i = 0; i < n; i++) if (d[i]) g_rel_dirty = 1;
}

int test_outq_wipes_freed_blocks(void)
{
    TEST_BEGIN();
    g_rel_calls = 0; g_rel_dirty = 0;
    outq_set_hooks_for_test(NULL, rel_hook);
    OutQueue q; outq_init(&q, 0);
    unsigned char in[20000]; memset(in, 0x5A, sizeof in);
    outq_push(&q, in, sizeof in, 1);
    size_t n;
    (void)outq_head(&q, &n);
    outq_consume_at(&q, n, 0);                 /* the whole first block */
    ASSERT_EQ(n, (size_t)16384);
    ASSERT_EQ(g_rel_calls, 1);
    ASSERT_EQ(g_rel_dirty, 0);
    outq_free(&q);                       /* the second block, still queued */
    ASSERT_EQ(g_rel_calls, 2);
    ASSERT_EQ(g_rel_dirty, 0);
    outq_set_hooks_for_test(NULL, NULL);
    TEST_END();
}

static int g_alloc_n, g_alloc_fail_at;
static void *alloc_hook(size_t n)
{
    g_alloc_n++;
    if (g_alloc_n == g_alloc_fail_at) return NULL;
    return malloc(n);
}

int test_outq_push_oom_leaves_queue(void)
{
    TEST_BEGIN();
    g_alloc_n = 0; g_alloc_fail_at = 2;
    outq_set_hooks_for_test(alloc_hook, NULL);
    OutQueue q; outq_init(&q, 0);
    unsigned char in[30000]; memset(in, 1, sizeof in);
    ASSERT_EQ(outq_push(&q, in, sizeof in, 1), -1L);
    ASSERT_EQ(outq_len(&q), (size_t)0);
    outq_set_hooks_for_test(NULL, NULL);
    ASSERT_EQ(outq_push(&q, "hello", 5, 1), 5L);
    /* and a failure with data already queued keeps that data */
    g_alloc_n = 0; g_alloc_fail_at = 1;
    outq_set_hooks_for_test(alloc_hook, NULL);
    ASSERT_EQ(outq_push(&q, in, 30000, 2), -1L);
    ASSERT_EQ(outq_len(&q), (size_t)5);
    outq_set_hooks_for_test(NULL, NULL);
    size_t n;
    const char *p = outq_head(&q, &n);
    ASSERT_EQ(n, (size_t)5);
    ASSERT_TRUE(memcmp(p, "hello", 5) == 0);
    outq_free(&q);
    TEST_END();
}

int test_outq_push_after_drain_to_empty(void)
{
    TEST_BEGIN();
    OutQueue q; outq_init(&q, 0);
    for (int round = 0; round < 3; round++) {
        outq_push(&q, "ab", 2, 10);
        size_t n;
        (void)outq_head(&q, &n);
        outq_consume_at(&q, 2, 0);
        ASSERT_EQ(outq_len(&q), (size_t)0);
        outq_push(&q, "cd", 2, 50);
        const char *p = outq_head(&q, &n);
        ASSERT_EQ(n, (size_t)2);
        ASSERT_TRUE(p != NULL && memcmp(p, "cd", 2) == 0);
        ASSERT_EQ(outq_stalled_ms(&q, 60), 10UL);
        outq_consume_at(&q, 2, 0);
    }
    outq_free(&q);
    TEST_END();
}
