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
    st->last_step_tick = 0;
    st->rx_mark = 0;
}

int input_stall_note_write(InputStall *st, unsigned long now, uint64_t rx_total)
{
    if (!st) return 0;
    if (st->armed) {
        /* Bytes came back since the mark: the link answered, so the silence
         * restarts from this write. Not while shown: the poll code owns that. */
        if (!st->shown && rx_total != st->rx_mark) {
            st->start_tick = now;
            st->rx_mark = rx_total;
        }
        return 0;
    }
    st->armed = 1;
    st->shown = 0;
    st->start_tick = now;
    st->last_step_tick = now;
    st->rx_mark = rx_total;
    return 1;
}

InputStallEvent input_stall_step(InputStall *st, unsigned long now, uint64_t rx_total,
                                 int out_queued)
{
    if (!st || !st->armed) return INPUT_STALL_NONE;
    if (rx_total != st->rx_mark) {
        const InputStallEvent ev = st->shown ? INPUT_STALL_END : INPUT_STALL_CLEAR;
        input_stall_init(st);
        return ev;
    }
    /* A late poll (sleep, a blocked UI thread): no probe could have gone out,
     * so the silence so far proves nothing. */
    if (elapsed_ms(now, st->last_step_tick) > INPUT_STALL_GAP_MS)
        st->start_tick = now;
    /* Output still queued and no warning yet: the write-stall warning owns
     * this, and the silence counts from when the queue empties. */
    if (out_queued && !st->shown)
        st->start_tick = now;
    st->last_step_tick = now;
    const unsigned long silent = elapsed_ms(now, st->start_tick);
    /* Queued output is the write-stall warning's case, not ours. */
    if (silent >= INPUT_STALL_TIMEOUT_MS && !out_queued) {
        input_stall_init(st);
        return INPUT_STALL_TIMEOUT;
    }
    if (!st->shown && silent >= INPUT_STALL_WARN_MS) {
        st->shown = 1;
        return INPUT_STALL_BEGIN;
    }
    return INPUT_STALL_NONE;
}

int input_stall_keepalive_s(const InputStall *st, unsigned long now, int idle_s)
{
    return (st && st->armed && elapsed_ms(now, st->start_tick) >= INPUT_STALL_PROBE_AFTER_MS)
               ? INPUT_STALL_PROBE_S : idle_s;
}

unsigned long input_stall_silent_ms(const InputStall *st, unsigned long now)
{
    if (!st || !st->armed) return 0;
    return elapsed_ms(now, st->start_tick);
}
