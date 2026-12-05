#include "ssh_io.h"
#include "string_utils.h"
#include "dlog.h"
#include "ssh_timeout.h"
#include "../term/ssh_pty.h"
#include <libssh2.h>
#include <stdio.h>
#include <string.h>

/* Write data to the log file with ANSI escapes stripped. */
static void log_chunk(FILE *f, const char *data, size_t len)
{
    if (!f || len == 0u) return;
    char strip_buf[4096];
    while (len > 0u) {
        size_t slice = (len < sizeof(strip_buf) - 1u)
                         ? len : (sizeof(strip_buf) - 1u);
        size_t stripped = ansi_strip(strip_buf, sizeof(strip_buf), data, slice);
        if (stripped > 0u) {
            fwrite(strip_buf, 1u, stripped, f);
        }
        data += slice;
        len  -= slice;
    }
    fflush(f);
}

int ssh_io_poll(SSHChannel *channel, Terminal *term, FILE *log_file) {
    if (!channel || !term) return -1;

    /* Keep the remote pty at the size the window last asked for
     * (channel->want_*, set by every ssh_pty_resize() call), not at
     * term->cols/rows: a top-anchored session's resizes are throttled, and
     * the terminal's grid runs ahead of what has been sent. A size request
     * that got EAGAIN is finished here, and so is a size wanted while that
     * one was still in flight: ssh_pty_resize() sends nothing when the
     * remote already has this size (a few integer tests). Silent: every
     * tick. */
    if (channel->want_cols > 0 && channel->want_rows > 0)
        (void)ssh_pty_resize(channel, channel->want_cols, channel->want_rows);

    char buf[4096];
    size_t total_read = 0;  /* L-5: use size_t to avoid int overflow */
    int loops = 0;
    const int MAX_LOOPS = 10;
    int read_err = 0;

    while (loops < MAX_LOOPS) {
        int work_done = 0;

        /* Read stdout */
        ssize_t rc = libssh2_channel_read(channel->channel, buf, sizeof(buf));
        if (rc > 0) {
            term_process(term, buf, (size_t)rc);
            log_chunk(log_file, buf, (size_t)rc);
            DLOG_CONTENT(DLOG_TERM, DLOG_TRACE, term->log_id, "term.rx", "data",
                         buf, (size_t)rc);
            total_read += (size_t)rc;
            work_done = 1;
        } else if (rc == LIBSSH2_ERROR_EAGAIN || rc == 0) {
            if (libssh2_channel_eof(channel->channel))
                return ssh_poll_verdict(total_read, 1, 0, 0); /* EOF */
        } else {
            read_err = 1;
            break;
        }

        /* Read stderr */
        rc = libssh2_channel_read_stderr(channel->channel, buf, sizeof(buf));
        if (rc > 0) {
            term_process(term, buf, (size_t)rc);
            log_chunk(log_file, buf, (size_t)rc);
            DLOG_CONTENT(DLOG_TERM, DLOG_TRACE, term->log_id, "term.rx", "data",
                         buf, (size_t)rc);
            total_read += (size_t)rc;
            work_done = 1;
        }

        if (!work_done) break;
        loops++;
    }

    /* Move queued output into the transport; never blocks. */
    int dead = channel->dead || ssh_channel_drain(channel) < 0;

    /* Output and EOF read above win over a dead channel (ssh_poll_verdict). */
    return ssh_poll_verdict(total_read, 0, read_err, dead);
}

/* ---- SessionIo vtable (spec section 2) ---------------------------------- *
 * The context is the SSHChannel: it carries a back-pointer to the SshSession
 * it was opened on (ssh_channel_open() sets ch->ssh), so one void * is enough
 * to poll, write, resize and tear the whole transport down.
 * Each wrapper is a straight forward to the function the call sites used
 * before the seam existed, so behaviour is unchanged. */

static int ssh_io_vt_poll(void *ctx, Terminal *term, FILE *log_file)
{
    return ssh_io_poll((SSHChannel *)ctx, term, log_file);
}

static int ssh_io_vt_write(void *ctx, const char *data, size_t len)
{
    return ssh_channel_write((SSHChannel *)ctx, data, len);
}

static int ssh_io_vt_resize(void *ctx, int cols, int rows)
{
    return ssh_pty_resize((SSHChannel *)ctx, cols, rows);
}

static size_t ssh_io_vt_queued(void *ctx, unsigned long now_tick, unsigned long *stalled_ms)
{
    SSHChannel *ch = (SSHChannel *)ctx;
    if (stalled_ms) *stalled_ms = 0;
    if (!ch) return 0;
    if (stalled_ms) *stalled_ms = outq_stalled_ms(&ch->outq, now_tick);
    return outq_len(&ch->outq);
}

/* Releases the channel and then the session it was opened on -- the two
 * halves the close paths in window.c used to free one after the other. */
static void ssh_io_vt_close(void *ctx)
{
    SSHChannel *ch = (SSHChannel *)ctx;
    if (!ch) return;
    SshSession *ssh = ch->ssh;
    ssh_channel_free(ch);
    ssh_session_free(ssh);   /* tolerates NULL */
}

SessionIo session_io_ssh(SshSession *ssh, SSHChannel *channel)
{
    SessionIo io;
    memset(&io, 0, sizeof(io));
    io.kind = SESSION_SSH;
    if (!channel) return io;          /* ctx stays NULL: no transport */
    /* ssh is the session the channel was opened on; the channel's own
     * back-pointer is what close() uses, so keep the two in agreement. */
    if (ssh && channel->ssh != ssh) channel->ssh = ssh;
    io.poll   = ssh_io_vt_poll;
    io.write  = ssh_io_vt_write;
    io.resize = ssh_io_vt_resize;
    io.close  = ssh_io_vt_close;
    io.queued = ssh_io_vt_queued;
    io.ctx    = channel;
    return io;
}
