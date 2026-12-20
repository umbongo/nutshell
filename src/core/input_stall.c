#include "input_stall.h"

static unsigned long elapsed_ms(unsigned long now, unsigned long start)
{
    return (unsigned long)(uint32_t)(now - start);
}

void input_stall_init(InputStall *st)
{
    if (!st) return;
    st->armed = 0;
    st->shown = 0;
    st->start_tick = 0;
    st->rx_mark = 0;
}

int input_stall_note_write(InputStall *st, unsigned long now, uint64_t rx_total)
{
    if (!st || st->armed) return 0;
    st->armed = 1;
    st->shown = 0;
    st->start_tick = now;
    st->rx_mark = rx_total;
    return 1;
}

InputStallEvent input_stall_step(InputStall *st, unsigned long now, uint64_t rx_total)
{
    if (!st || !st->armed) return INPUT_STALL_NONE;
    if (rx_total != st->rx_mark) {
        const InputStallEvent ev = st->shown ? INPUT_STALL_END : INPUT_STALL_CLEAR;
        input_stall_init(st);
        return ev;
    }
    const unsigned long silent = elapsed_ms(now, st->start_tick);
    if (silent >= INPUT_STALL_TIMEOUT_MS) {
        input_stall_init(st);
        return INPUT_STALL_TIMEOUT;
    }
    if (!st->shown && silent >= INPUT_STALL_WARN_MS) {
        st->shown = 1;
        return INPUT_STALL_BEGIN;
    }
    return INPUT_STALL_NONE;
}

int input_stall_keepalive_s(const InputStall *st, int idle_s)
{
    return (st && st->armed) ? INPUT_STALL_PROBE_S : idle_s;
}

unsigned long input_stall_silent_ms(const InputStall *st, unsigned long now)
{
    if (!st || !st->armed) return 0;
    return elapsed_ms(now, st->start_tick);
}
