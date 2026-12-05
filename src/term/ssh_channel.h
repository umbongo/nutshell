#ifndef NUTSHELL_SSH_CHANNEL_H
#define NUTSHELL_SSH_CHANNEL_H

#include "ssh_session.h"
#include <libssh2.h>

typedef struct {
    LIBSSH2_CHANNEL *channel;
    SshSession *ssh;          /* back-pointer for waitsocket in writes */
    int last_cols;
    int last_rows;
    int pending_cols;         /* a size request that returned EAGAIN; see pty_size.h */
    int pending_rows;
    int want_cols;            /* the size the window wants; ssh_io_poll() keeps the pty at it */
    int want_rows;
} SSHChannel;

SSHChannel *ssh_channel_open(SshSession *session);
void ssh_channel_free(SSHChannel *channel);
int ssh_channel_write(SSHChannel *channel, const char *data, size_t len);

#endif