#ifndef NUTSHELL_CORE_SSH_DRAIN_H
#define NUTSHELL_CORE_SSH_DRAIN_H

#include <stddef.h>
#include "out_queue.h"
#include "pty_size.h"

/*
 * The rule that moves an SSH channel's outgoing queue into the transport
 * without ever blocking: a pending pty-size request first, then up to
 * SSH_DRAIN_MAX_WRITES writes of the in-flight span. Written against
 * callbacks, as pty_size_apply is, so a native test can script libssh2's
 * answers without linking it (src/term/ssh_channel.c only adapts it).
 */

#define SSH_DRAIN_MAX_WRITES 64

/* One transport write of data[0..len): bytes taken (> 0), again_rc for "try
 * again", 0 for "no window, try later", any other negative value a hard error. */
typedef long (*OutqSendFn)(void *ctx, const char *data, size_t len);

typedef struct {
    size_t sent;      /* bytes the transport accepted in this drain */
    int    writes;    /* data sends made */
    int    dead;      /* 1: a hard error; nothing was consumed by that call */
    long   last_rc;   /* the last data send's return value */
} SshDrainResult;

SshDrainResult ssh_drain(OutQueue *q, PtySizeState *pty, PtySizeSendFn pty_send,
                         void *pty_ctx, OutqSendFn send, void *send_ctx,
                         long again_rc, unsigned long now_tick);

#endif
