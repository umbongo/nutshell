/* src/core/session_log.c -- see session_log.h */
#include "session_log.h"
#include <string.h>

void session_log_write(SessionLog *sl, FILE *f, const char *data, size_t len)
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
    while (len > 0u) {
        size_t slice = (len < sizeof(out) - 1u) ? len : (sizeof(out) - 1u);
        size_t n = ansi_strip_feed(&sl->strip, out, sizeof(out), data, slice);
        if (n > 0u) (void)fwrite(out, 1u, n, f);
        data += slice;
        len  -= slice;
    }
    (void)fflush(f);
    sl->end = ftell(f);
}

void session_log_write_aside(SessionLog *sl, FILE *f, const char *data, size_t len)
{
    if (!sl || !f) {
        session_log_write(sl, f, data, len);
        return;
    }
    session_log_write(sl, f, data, 0u);       /* bind to this log */
    AnsiStripper stream = sl->strip;
    memset(&sl->strip, 0, sizeof(sl->strip));
    session_log_write(sl, f, data, len);
    sl->strip = stream;
}
