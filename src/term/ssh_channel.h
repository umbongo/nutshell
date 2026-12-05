#ifndef NUTSHELL_SSH_CHANNEL_H
#define NUTSHELL_SSH_CHANNEL_H

#include "ssh_session.h"
#include <libssh2.h>
#include "../core/out_queue.h"

typedef struct {
    LIBSSH2_CHANNEL *channel;
    SshSession *ssh;          /* back-pointer for waitsocket in writes */
    int last_cols;
    int last_rows;
    int pending_cols;         /* a size request that returned EAGAIN; see pty_size.h */
    int pending_rows;
    int want_cols;            /* the size the window wants; ssh_io_poll() keeps the pty at it */
    int want_rows;
    OutQueue outq;            /* bytes accepted for sending, not yet in the transport */
    int dead;                 /* the drain met a hard error; the next poll reports it */
} SSHChannel;

SSHChannel *ssh_channel_open(SshSession *session);
void ssh_channel_free(SSHChannel *channel);
/* Queues data and makes one non-blocking attempt to send. Returns len when
 * queued, -1 for a NULL or dead channel or a full queue. Never blocks. */
int ssh_channel_write(SSHChannel *channel, const char *data, size_t len);
/* Moves the queue into the transport without blocking (a pending pty-size
 * request first). 0, or -1 when the channel is dead. */
int ssh_channel_drain(SSHChannel *channel);

#endif