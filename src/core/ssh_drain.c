#include "ssh_drain.h"

SshDrainResult ssh_drain(OutQueue *q, PtySizeState *pty, PtySizeSendFn pty_send,
                         void *pty_ctx, OutqSendFn send, void *send_ctx,
                         long again_rc, unsigned long now_tick)
{
    SshDrainResult r = { 0, 0, 0, 0 };
    if (!q || !send) return r;

    if (pty && pty_send && pty_size_pending(pty)) {
        (void)pty_size_apply(pty, pty->pending_cols, pty->pending_rows,
                             pty_send, pty_ctx, (int)again_rc);
        if (pty_size_pending(pty)) return r;   /* still in flight: data waits */
    }

    while (r.writes < SSH_DRAIN_MAX_WRITES) {
        size_t n = 0;
        const char *p = outq_head(q, &n);
        if (!p) break;
        long rc = send(send_ctx, p, n);
        r.writes++;
        r.last_rc = rc;
        if (rc > 0) {
            size_t took = (size_t)rc;
            if (took > n) took = n;
            outq_consume_at(q, took, now_tick);
            r.sent += took;
        } else if (rc == again_rc || rc == 0) {
            break;
        } else {
            r.dead = 1;
            break;
        }
    }
    return r;
}
