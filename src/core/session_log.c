/* src/core/session_log.c -- see session_log.h */
#include "session_log.h"
#include "dlog.h"
#include <errno.h>
#include <string.h>

void session_log_write(SessionLog *sl, FILE *f, unsigned sid,
                       const char *data, size_t len)
{
    SessionLog once;
    if (!sl) {
        memset(&once, 0, sizeof(once));
        sl = &once;
    }
    if (!f) {
        memset(sl, 0, sizeof(*sl));
        return;
    }
    if (sl->file != f || sl->end != ftell(f)) {
        memset(sl, 0, sizeof(*sl));
        sl->file = f;
    }

    char out[4096];
    int lost = 0;
    errno = 0;
    while (len > 0u) {
        size_t slice = (len < sizeof(out) - 1u) ? len : (sizeof(out) - 1u);
        size_t n = ansi_strip_feed(&sl->strip, out, sizeof(out), data, slice);
        if (n > 0u && fwrite(out, 1u, n, f) != n) lost = 1;
        data += slice;
        len  -= slice;
    }
    if (fflush(f) != 0) lost = 1;
    const int err = errno;
    sl->end = ftell(f);
    if (lost && !sl->failed) {
        sl->failed = 1;
        sl->err = err;
        DLOG(DLOG_GENERAL, DLOG_WARN, sid, "log.write.fail", "err=%d", err);
    }
}

void session_log_write_aside(SessionLog *sl, FILE *f, unsigned sid,
                             const char *data, size_t len)
{
    if (!sl || !f) {
        session_log_write(sl, f, sid, data, len);
        return;
    }
    session_log_write(sl, f, sid, data, 0u);  /* bind to this log */
    AnsiStripper stream = sl->strip;
    memset(&sl->strip, 0, sizeof(sl->strip));
    session_log_write(sl, f, sid, data, len);
    sl->strip = stream;
}

int session_log_failed(const SessionLog *sl)
{
    return sl ? sl->failed : 0;
}

int session_log_errno(const SessionLog *sl)
{
    return sl ? sl->err : 0;
}

void session_log_reset(SessionLog *sl)
{
    if (sl) memset(sl, 0, sizeof(*sl));
}

int session_log_notice_due(const SessionLog *sl)
{
    return (sl && sl->failed && !sl->told) ? 1 : 0;
}

void session_log_notice_told(SessionLog *sl)
{
    if (sl) sl->told = 1;
}

int session_log_notice_may_show(int closing, int dialog_up, unsigned long idle_ms)
{
    return (!closing && !dialog_up && idle_ms >= SESSION_LOG_NOTICE_QUIET_MS) ? 1 : 0;
}
