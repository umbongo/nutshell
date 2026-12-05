#include "ssh_channel.h"
#include "../core/xmalloc.h"
#include "../core/ssh_drain.h"
#include "../core/pty_size.h"
#include <stdlib.h>

#ifdef _WIN32
#include <winsock2.h>
#include <windows.h>
#else
#include <time.h>
#endif

static unsigned long now_tick(void)
{
#ifdef _WIN32
    return (unsigned long)GetTickCount();
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long)ts.tv_sec * 1000UL + (unsigned long)(ts.tv_nsec / 1000000L);
#endif
}

SSHChannel *ssh_channel_open(SshSession *s) {
    if (!s || !s->session || !s->connected) return NULL;

    LIBSSH2_CHANNEL *c = libssh2_channel_open_session(s->session);
    if (!c) return NULL;

    SSHChannel *ch = xmalloc(sizeof(SSHChannel));
    ch->channel = c;
    ch->ssh = s;
    ch->last_cols = 0;
    ch->last_rows = 0;
    ch->pending_cols = 0;
    ch->pending_rows = 0;
    ch->want_cols = 0;
    ch->want_rows = 0;
    outq_init(&ch->outq, 0);
    ch->dead = 0;
    return ch;
}

void ssh_channel_free(SSHChannel *ch) {
    if (ch) {
        outq_free(&ch->outq);
        if (ch->channel) {
            libssh2_channel_close(ch->channel);
            libssh2_channel_free(ch->channel);
        }
        free(ch);
    }
}

static long drain_send(void *ctx, const char *data, size_t len)
{
    return (long)libssh2_channel_write((LIBSSH2_CHANNEL *)ctx, data, len);
}

static int drain_pty_send(void *ctx, int cols, int rows)
{
    return libssh2_channel_request_pty_size_ex((LIBSSH2_CHANNEL *)ctx, cols, rows, 0, 0);
}

int ssh_channel_drain(SSHChannel *ch)
{
    if (!ch || !ch->channel || ch->dead) return -1;
    PtySizeState st = { ch->last_cols, ch->last_rows,
                        ch->pending_cols, ch->pending_rows };
    SshDrainResult r = ssh_drain(&ch->outq, &st, drain_pty_send, ch->channel,
                                 drain_send, ch->channel,
                                 (long)LIBSSH2_ERROR_EAGAIN, now_tick());
    ch->last_cols = st.cols;
    ch->last_rows = st.rows;
    ch->pending_cols = st.pending_cols;
    ch->pending_rows = st.pending_rows;
    if (r.dead) {
        ch->dead = 1;
        return -1;
    }
    return 0;
}

int ssh_channel_write(SSHChannel *ch, const char *data, size_t len) {
    if (!ch || !ch->channel || ch->dead) return -1;
    if (outq_push(&ch->outq, data, len, now_tick()) < 0) return -1;
    /* A hard error found here sets dead; the next poll reports it. */
    (void)ssh_channel_drain(ch);
    return (int)len;
}
