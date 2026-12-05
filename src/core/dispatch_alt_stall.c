#include "dispatch_alt_stall.h"

#include <stddef.h>

void dispatch_alt_stall_reset(DispatchAltStall *s)
{
    if (!s) return;
    s->since_ms = 0;
    s->waiting = 0;
    s->shown = 0;
}

const char *dispatch_alt_stall_step(DispatchAltStall *s, int blocked_on_alt,
                                    int fullscreen_typing,
                                    int output_seen,
                                    unsigned long long now_ms)
{
    if (!s) return NULL;
    if (!blocked_on_alt) {
        dispatch_alt_stall_reset(s);
        return NULL;
    }
    if (!s->waiting) {
        s->waiting = 1;
        s->shown = 0;
        s->since_ms = now_ms;
    }
    if (fullscreen_typing && output_seen) s->since_ms = now_ms;
    if (s->shown) return NULL;
    if (now_ms - s->since_ms < DISPATCH_ALT_STALL_MS) return NULL;
    s->shown = 1;
    return fullscreen_typing ? DISPATCH_ALT_STALL_ON_TEXT
                             : DISPATCH_ALT_STALL_OFF_TEXT;
}
