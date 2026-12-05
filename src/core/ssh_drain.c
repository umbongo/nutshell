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
        if (pty_size_pending(pty)) {
            /* The size request is still refused. If a data packet is half sent,
             * libssh2 keeps it stored and refuses any other packet until it
             * flushes, so retry that same span once or neither ever goes. New
             * data (no span in flight) waits behind the size request. */
            if (q->span) {
                size_t sn = q->span_len;
                const char *sp = q->span;
                long rc = send(send_ctx, sp, sn);
                r.writes++;
                r.last_rc = rc;
                if (rc > 0) {
                    size_t took = (size_t)rc;
                    if (took > sn) took = sn;
                    outq_consume_at(q, took, now_tick);
                    r.sent += took;
                } else if (rc != again_rc && rc != 0) {
                    r.dead = 1;
                }
            }
            return r;
        }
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
