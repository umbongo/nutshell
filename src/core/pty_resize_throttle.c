#include "pty_resize_throttle.h"
#include <string.h>

void prt_init(PtyResizeThrottle *t)
{
    if (t) memset(t, 0, sizeof(*t));
}

static void prt_sent(PtyResizeThrottle *t, int cols, int rows, unsigned now_ms)
{
    t->sent_once    = 1;
    t->last_send_ms = now_ms;
    t->sent_cols    = cols;
    t->sent_rows    = rows;
    t->pending      = 0;
}

static int prt_due(const PtyResizeThrottle *t, unsigned now_ms)
{
    return !t->sent_once ||
           (unsigned)(now_ms - t->last_send_ms) >= (unsigned)PTY_RESIZE_INTERVAL_MS;
}

int prt_request(PtyResizeThrottle *t, int cols, int rows, unsigned now_ms)
{
    if (!t || cols <= 0 || rows <= 0) return 0;
    if (t->sent_once && cols == t->sent_cols && rows == t->sent_rows) {
        t->pending = 0;
        return 0;
    }
    if (prt_due(t, now_ms)) {
        prt_sent(t, cols, rows, now_ms);
        return 1;
    }
    t->pending = 1;
    t->cols    = cols;
    t->rows    = rows;
    return 0;
}

static int prt_release(PtyResizeThrottle *t, unsigned now_ms, int *cols, int *rows)
{
    if (!t->pending) return 0;
    if (t->sent_once && t->cols == t->sent_cols && t->rows == t->sent_rows) {
        t->pending = 0;
        return 0;
    }
    if (cols) *cols = t->cols;
    if (rows) *rows = t->rows;
    prt_sent(t, t->cols, t->rows, now_ms);
    return 1;
}

int prt_take(PtyResizeThrottle *t, unsigned now_ms, int *cols, int *rows)
{
    if (!t || !t->pending || !prt_due(t, now_ms)) return 0;
    return prt_release(t, now_ms, cols, rows);
}

int prt_flush(PtyResizeThrottle *t, unsigned now_ms, int *cols, int *rows)
{
    if (!t) return 0;
    return prt_release(t, now_ms, cols, rows);
}

static int pair_set(PtyResizeThrottle *t, int cols, int rows,
                    const PrtPair *pair, void *ctx)
{
    if (!pair->term(ctx, cols, rows)) {
        prt_init(t);
        return 0;
    }
    pair->send(ctx, cols, rows);
    return 1;
}

int prt_pair_request(PtyResizeThrottle *t, int cols, int rows, unsigned now_ms,
                     const PrtPair *pair, void *ctx)
{
    return prt_request(t, cols, rows, now_ms) && pair_set(t, cols, rows, pair, ctx);
}

int prt_pair_take(PtyResizeThrottle *t, unsigned now_ms, int flush,
                  const PrtPair *pair, void *ctx)
{
    int cols = 0, rows = 0;
    if (!(flush ? prt_flush(t, now_ms, &cols, &rows)
                : prt_take(t, now_ms, &cols, &rows)))
        return 0;
    return pair_set(t, cols, rows, pair, ctx);
}
