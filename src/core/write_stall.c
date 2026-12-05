#include "write_stall.h"

void write_stall_init(WriteStall *st)
{
    if (!st) return;
    st->shown = 0;
    st->episode_ms = 0;
}

WriteStallEvent write_stall_step(WriteStall *st, size_t queued, unsigned long stalled_ms)
{
    if (!st) return WRITE_STALL_NONE;
    int stalled = queued > 0 && stalled_ms >= WRITE_STALL_MS;
    if (!st->shown) {
        if (!stalled) return WRITE_STALL_NONE;
        st->shown = 1;
        st->episode_ms = stalled_ms;
        return WRITE_STALL_BEGIN;
    }
    if (stalled) {
        st->episode_ms = stalled_ms;
        return WRITE_STALL_NONE;
    }
    st->shown = 0;
    return WRITE_STALL_END;
}

size_t write_stall_kb(size_t queued)
{
    return queued / 1024u + (queued % 1024u ? 1u : 0u);
}
