#ifndef NUTSHELL_PTY_RESIZE_THROTTLE_H
#define NUTSHELL_PTY_RESIZE_THROTTLE_H

/* One resize per PTY_RESIZE_INTERVAL_MS for a top-anchored session
 * (docs/superpowers/specs/2026-12-05-conpty-anchor-design.md section 5.1).
 * A top-anchored ConPTY redraws from the top on every size change, so a
 * window drag must not send one resize per WM_SIZE. The first request, and
 * the first after a quiet interval, go out at once (leading edge); requests
 * inside the interval are held, the newest wins, and are sent by prt_take()
 * once the interval has passed (trailing edge) or by prt_flush() at the end
 * of a drag. Times are a wrapping 32-bit millisecond clock (GetTickCount()).
 * Every new transport starts with prt_init(): a new connection must not
 * inherit what the last one was sent. */

#define PTY_RESIZE_INTERVAL_MS 100

typedef struct {
    int      sent_once;     /* a size has been sent since prt_init() */
    unsigned last_send_ms;  /* time of that send */
    int      pending;       /* a size is held, waiting for the interval */
    int      sent_cols, sent_rows;
    int      cols, rows;    /* the held size, valid while pending */
} PtyResizeThrottle;

void prt_init(PtyResizeThrottle *t);
/* 1 = send cols x rows now. 0 = held, or equal to what was sent, or invalid. */
int  prt_request(PtyResizeThrottle *t, int cols, int rows, unsigned now_ms);
/* 1 = send the held size (stored in *cols, *rows) now that the interval has passed. */
int  prt_take(PtyResizeThrottle *t, unsigned now_ms, int *cols, int *rows);
/* 1 = send the held size now, interval or not. */
int  prt_flush(PtyResizeThrottle *t, unsigned now_ms, int *cols, int *rows);

/* A local shell: the terminal takes a size only when ConPTY is sent it, never
 * at the request, so a repaint always meets the grid it was drawn for. */
typedef struct {
    /* Read what has already arrived, then resize the terminal. 0 = it could
     * not: nothing is sent, and the next request tries again. */
    int  (*term)(void *ctx, int cols, int rows);
    void (*send)(void *ctx, int cols, int rows);
} PrtPair;

/* 1 = both took the size; 0 = held, nothing new, or the terminal could not. */
int prt_pair_request(PtyResizeThrottle *t, int cols, int rows, unsigned now_ms,
                     const PrtPair *pair, void *ctx);
/* The held size, once its interval has passed (flush: at once). */
int prt_pair_take(PtyResizeThrottle *t, unsigned now_ms, int flush,
                  const PrtPair *pair, void *ctx);

#endif
