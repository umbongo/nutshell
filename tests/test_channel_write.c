#include "test_framework.h"
#include "out_queue.h"
#include "ssh_drain.h"
#include "pty_size.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define EAGAIN_RC (-37L)

/* A scripted data sender: returns rcs[] in order (the last one repeats) and
 * records each call's pointer and length. */
typedef struct {
    long        rcs[80];
    int         nrc;
    int         calls;
    const char *ptrs[80];
    size_t      lens[80];
    int         order;       /* shared call counter */
    int         at[80];
} Script;

static int g_order;

static long script_send(void *ctx, const char *data, size_t len)
{
    Script *s = (Script *)ctx;
    int i = s->calls < 80 ? s->calls : 79;
    s->ptrs[i] = data;
    s->lens[i] = len;
    s->at[i] = ++g_order;
    long rc = s->rcs[s->calls < s->nrc ? s->calls : s->nrc - 1];
    s->calls++;
    return rc;
}

typedef struct { int rc; int calls; int at; int cols, rows; } PtyScript;

static int pty_script_send(void *ctx, int cols, int rows)
{
    PtyScript *p = (PtyScript *)ctx;
    p->calls++;
    p->at = ++g_order;
    p->cols = cols; p->rows = rows;
    return p->rc;
}

static void script_init(Script *s, long rc)
{
    memset(s, 0, sizeof *s);
    s->rcs[0] = rc; s->nrc = 1;
}

static SshDrainResult drain(OutQueue *q, PtySizeState *pty, PtyScript *ps, Script *s)
{
    return ssh_drain(q, pty, pty_script_send, ps, script_send, s, EAGAIN_RC, 100);
}

int test_ssh_drain_sends_all(void)
{
    TEST_BEGIN();
    OutQueue q; outq_init(&q, 0);
    PtySizeState pty; pty_size_init(&pty);
    PtyScript ps = {0}; Script s; script_init(&s, 5);
    outq_push(&q, "hello", 5, 1);
    SshDrainResult r = drain(&q, &pty, &ps, &s);
    ASSERT_EQ(r.sent, (size_t)5);
    ASSERT_EQ(r.writes, 1);
    ASSERT_EQ(r.dead, 0);
    ASSERT_EQ(outq_len(&q), (size_t)0);
    outq_free(&q);
    TEST_END();
}

int test_ssh_drain_eagain_repeats_same_span(void)
{
    TEST_BEGIN();
    OutQueue q; outq_init(&q, 0);
    PtySizeState pty; pty_size_init(&pty);
    PtyScript ps = {0}; Script s; script_init(&s, EAGAIN_RC);
    outq_push(&q, "hello", 5, 1);
    SshDrainResult r = drain(&q, &pty, &ps, &s);
    ASSERT_EQ(r.sent, (size_t)0);
    ASSERT_EQ(r.dead, 0);
    ASSERT_EQ(outq_len(&q), (size_t)5);
    outq_push(&q, "more", 4, 2);
    r = drain(&q, &pty, &ps, &s);
    ASSERT_EQ(s.calls, 2);
    ASSERT_TRUE(s.ptrs[1] == s.ptrs[0]);
    ASSERT_EQ(s.lens[1], (size_t)5);
    outq_free(&q);
    TEST_END();
}

int test_ssh_drain_partial_write(void)
{
    TEST_BEGIN();
    OutQueue q; outq_init(&q, 0);
    PtySizeState pty; pty_size_init(&pty);
    PtyScript ps = {0}; Script s; script_init(&s, 4);
    s.rcs[1] = EAGAIN_RC; s.nrc = 2;
    outq_push(&q, "0123456789", 10, 1);
    SshDrainResult r = drain(&q, &pty, &ps, &s);
    ASSERT_EQ(r.sent, (size_t)4);
    ASSERT_EQ(outq_len(&q), (size_t)6);
    s.rcs[2] = 6; s.nrc = 3;
    r = drain(&q, &pty, &ps, &s);
    ASSERT_TRUE(s.ptrs[2] == s.ptrs[0] + 4);
    ASSERT_EQ(s.lens[2], (size_t)6);
    outq_free(&q);
    TEST_END();
}

int test_ssh_drain_pty_first(void)
{
    TEST_BEGIN();
    g_order = 0;
    OutQueue q; outq_init(&q, 0);
    PtySizeState pty; pty_size_init(&pty);
    pty.pending_cols = 100; pty.pending_rows = 30;
    PtyScript ps = {0}; Script s; script_init(&s, 2);
    outq_push(&q, "hi", 2, 1);
    SshDrainResult r = drain(&q, &pty, &ps, &s);
    ASSERT_EQ(ps.calls, 1);
    ASSERT_EQ(ps.cols, 100);
    ASSERT_EQ(ps.rows, 30);
    ASSERT_EQ(s.calls, 1);
    ASSERT_TRUE(ps.at < s.at[0]);
    ASSERT_EQ(pty_size_pending(&pty), 0);
    ASSERT_EQ(r.sent, (size_t)2);
    outq_free(&q);
    TEST_END();
}

int test_ssh_drain_pty_pending_holds_data(void)
{
    TEST_BEGIN();
    OutQueue q; outq_init(&q, 0);
    PtySizeState pty; pty_size_init(&pty);
    pty.pending_cols = 100; pty.pending_rows = 30;
    PtyScript ps = {0}; ps.rc = (int)EAGAIN_RC;
    Script s; script_init(&s, 2);
    outq_push(&q, "hi", 2, 1);
    SshDrainResult r = drain(&q, &pty, &ps, &s);
    ASSERT_EQ(s.calls, 0);
    ASSERT_EQ(r.sent, (size_t)0);
    ASSERT_EQ(r.dead, 0);
    ASSERT_EQ(outq_len(&q), (size_t)2);
    outq_free(&q);
    TEST_END();
}

int test_ssh_drain_pty_pending_retries_inflight_span(void)
{
    TEST_BEGIN();
    OutQueue q; outq_init(&q, 0);
    PtySizeState pty; pty_size_init(&pty);
    pty.pending_cols = 100; pty.pending_rows = 30;
    PtyScript ps = {0}; ps.rc = (int)EAGAIN_RC;
    Script s; script_init(&s, EAGAIN_RC);
    outq_push(&q, "hi", 2, 1);
    size_t n = 0;
    const char *first = outq_head(&q, &n);   /* in flight from an earlier -37 */
    ASSERT_NOT_NULL(first);
    SshDrainResult r = drain(&q, &pty, &ps, &s);
    ASSERT_EQ(s.calls, 1);
    ASSERT_TRUE(s.ptrs[0] == first);
    ASSERT_EQ(s.lens[0], n);
    ASSERT_EQ(r.dead, 0);
    ASSERT_EQ(r.sent, (size_t)0);
    ASSERT_EQ(outq_len(&q), (size_t)2);
    outq_free(&q);
    TEST_END();
}

int test_ssh_drain_pty_pending_retry_progress(void)
{
    TEST_BEGIN();
    OutQueue q; outq_init(&q, 0);
    PtySizeState pty; pty_size_init(&pty);
    pty.pending_cols = 100; pty.pending_rows = 30;
    PtyScript ps = {0}; ps.rc = (int)EAGAIN_RC;
    Script s; script_init(&s, 2);
    outq_push(&q, "abcd", 4, 1);
    size_t n = 0;
    ASSERT_NOT_NULL(outq_head(&q, &n));      /* span in flight */
    SshDrainResult r = drain(&q, &pty, &ps, &s);
    ASSERT_EQ(s.calls, 1);                   /* one retry, no further span */
    ASSERT_EQ(r.sent, (size_t)2);
    ASSERT_EQ(r.dead, 0);
    ASSERT_EQ(outq_len(&q), (size_t)2);
    ASSERT_EQ(outq_stalled_ms(&q, 100), 0UL); /* the progress tick moved to 100 */
    outq_free(&q);
    TEST_END();
}

int test_ssh_drain_pty_pending_retry_hard_error(void)
{
    TEST_BEGIN();
    OutQueue q; outq_init(&q, 0);
    PtySizeState pty; pty_size_init(&pty);
    pty.pending_cols = 100; pty.pending_rows = 30;
    PtyScript ps = {0}; ps.rc = (int)EAGAIN_RC;
    Script s; script_init(&s, -9);
    outq_push(&q, "hi", 2, 1);
    size_t n = 0;
    ASSERT_NOT_NULL(outq_head(&q, &n));
    SshDrainResult r = drain(&q, &pty, &ps, &s);
    ASSERT_EQ(s.calls, 1);
    ASSERT_EQ(r.dead, 1);
    ASSERT_EQ(r.sent, (size_t)0);
    ASSERT_EQ(outq_len(&q), (size_t)2);
    outq_free(&q);
    TEST_END();
}

int test_ssh_drain_pty_hard_error_sends_data(void)
{
    TEST_BEGIN();
    OutQueue q; outq_init(&q, 0);
    PtySizeState pty; pty_size_init(&pty);
    pty.pending_cols = 100; pty.pending_rows = 30;
    PtyScript ps = {0}; ps.rc = -1;
    Script s; script_init(&s, 2);
    outq_push(&q, "hi", 2, 1);
    SshDrainResult r = drain(&q, &pty, &ps, &s);
    ASSERT_EQ(s.calls, 1);
    ASSERT_EQ(r.sent, (size_t)2);
    ASSERT_EQ(r.dead, 0);
    outq_free(&q);
    TEST_END();
}

int test_ssh_drain_hard_error_is_dead(void)
{
    TEST_BEGIN();
    OutQueue q; outq_init(&q, 0);
    PtySizeState pty; pty_size_init(&pty);
    PtyScript ps = {0}; Script s; script_init(&s, -7);
    outq_push(&q, "hello", 5, 1);
    SshDrainResult r = drain(&q, &pty, &ps, &s);
    ASSERT_EQ(r.dead, 1);
    ASSERT_EQ(r.last_rc, -7L);
    ASSERT_EQ(outq_len(&q), (size_t)5);
    outq_free(&q);
    TEST_END();
}

int test_ssh_drain_zero_is_try_later(void)
{
    TEST_BEGIN();
    OutQueue q; outq_init(&q, 0);
    PtySizeState pty; pty_size_init(&pty);
    PtyScript ps = {0}; Script s; script_init(&s, 0);
    outq_push(&q, "hello", 5, 1);
    SshDrainResult r = drain(&q, &pty, &ps, &s);
    ASSERT_EQ(s.calls, 1);
    ASSERT_EQ(r.sent, (size_t)0);
    ASSERT_EQ(r.dead, 0);
    ASSERT_EQ(outq_len(&q), (size_t)5);
    outq_free(&q);
    TEST_END();
}

int test_ssh_drain_bound_64(void)
{
    TEST_BEGIN();
    OutQueue q; outq_init(&q, 0);
    PtySizeState pty; pty_size_init(&pty);
    PtyScript ps = {0}; Script s; script_init(&s, 1);
    char buf[100]; memset(buf, 'a', sizeof buf);
    outq_push(&q, buf, sizeof buf, 1);
    SshDrainResult r = drain(&q, &pty, &ps, &s);
    ASSERT_EQ(s.calls, 64);
    ASSERT_EQ(r.writes, 64);
    ASSERT_EQ(outq_len(&q), (size_t)36);
    outq_free(&q);
    TEST_END();
}

int test_ssh_drain_empty_queue_no_calls(void)
{
    TEST_BEGIN();
    OutQueue q; outq_init(&q, 0);
    PtySizeState pty; pty_size_init(&pty);
    PtyScript ps = {0}; Script s; script_init(&s, 1);
    SshDrainResult r = drain(&q, &pty, &ps, &s);
    ASSERT_EQ(s.calls, 0);
    ASSERT_EQ(r.sent, (size_t)0);
    ASSERT_EQ(r.dead, 0);
    outq_free(&q);
    TEST_END();
}

int test_ssh_channel_source_never_blocks(void)
{
    TEST_BEGIN();
    FILE *f = fopen("src/term/ssh_channel.c", "rb");
    ASSERT_NOT_NULL(f);
    if (f) {
        static char src[65536];
        size_t n = fread(src, 1, sizeof src - 1, f);
        src[n] = '\0';
        fclose(f);
        ASSERT_TRUE(n > 0);
        ASSERT_NULL(strstr(src, "libssh2_session_set_blocking"));
        ASSERT_NULL(strstr(src, "setsockopt"));
        ASSERT_NULL(strstr(src, "SO_SNDTIMEO"));
    }
    TEST_END();
}
