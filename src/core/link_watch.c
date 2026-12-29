#include "link_watch.h"
#include "input_stall.h"
#include "ssh_timeout.h"

void link_watch_init(LinkWatch *lw, uint32_t now, uint64_t rx_total)
{
    if (!lw) return;
    lw->rx_tick = now;
    lw->step_tick = now;
    lw->chance_tick = now;
    lw->rx_mark = rx_total;
    lw->chance = 0;
    lw->held = 0;
    lw->ka_tick = now;
}

int link_watch_keepalive(LinkWatch *lw, InputStall *st, uint32_t now, int interval_s,
                         LinkKeepaliveFn send, void *ctx, LinkWatchEvent *ev)
{
    if (!lw || !send || (uint32_t)(now - lw->ka_tick) < LINK_KEEPALIVE_CALL_MS) return 0;
    lw->ka_tick = now;
    int next_s = 0;
    send(ctx, &next_s);
    const int was_held = lw->held;
    lw->held = interval_s > 0 && next_s > interval_s;
    if (!lw->held) return 0;
    lw->rx_tick = now;
    lw->chance_tick = now;
    input_stall_hold(st, now);
    if (ev && *ev == LINK_WATCH_TIMEOUT) *ev = LINK_WATCH_NONE;
    return was_held ? 0 : next_s;
}

LinkWatchEvent link_watch_step(LinkWatch *lw, uint32_t now, uint64_t rx_total)
{
    if (!lw) return LINK_WATCH_NONE;
    const uint32_t gap = (uint32_t)(now - lw->step_tick);
    lw->step_tick = now;
    if (rx_total != lw->rx_mark) {
        lw->rx_mark = rx_total;
        lw->rx_tick = now;
        lw->chance = 0;
        return LINK_WATCH_NONE;
    }
    if (gap > LINK_WATCH_GAP_MS) {
        lw->chance = 1;
        lw->chance_tick = now;
        return LINK_WATCH_WAKE;
    }
    if (!ssh_network_should_timeout(now, lw->rx_tick, NETWORK_FAILURE_TIMEOUT_MS))
        return LINK_WATCH_NONE;
    if (lw->chance && (uint32_t)(now - lw->chance_tick) < LINK_WATCH_CHANCE_MS)
        return LINK_WATCH_NONE;
    return LINK_WATCH_TIMEOUT;
}

int link_watch_keepalive_s(const LinkWatch *lw, int idle_s)
{
    return (lw && lw->chance) ? INPUT_STALL_PROBE_S : idle_s;
}

uint32_t link_watch_silent_ms(const LinkWatch *lw, uint32_t now)
{
    return lw ? (uint32_t)(now - lw->rx_tick) : 0u;
}
