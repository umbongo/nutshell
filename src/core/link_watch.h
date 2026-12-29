#ifndef NUTSHELL_CORE_LINK_WATCH_H
#define NUTSHELL_CORE_LINK_WATCH_H

#include <stdint.h>
#include "input_stall.h"

/*
 * Is an SSH connection still alive? A pure state machine fed from the poll
 * tick, one per session, with the received-byte total of its socket.
 *
 * The rule is NETWORK_FAILURE_TIMEOUT_MS (ssh_timeout.h): no byte for 90 s,
 * while a keepalive goes out every 30 s, and the link is dead. But the tick
 * counter also runs while the PC sleeps and while the UI thread is blocked,
 * when no keepalive could be sent and no answer read. So a step that comes more
 * than LINK_WATCH_GAP_MS after the previous one gives the link a fresh chance:
 * keepalives go out every INPUT_STALL_PROBE_S seconds, and the session is not
 * closed until LINK_WATCH_CHANCE_MS have passed without a byte. A link that
 * died meanwhile is therefore reported LINK_WATCH_CHANCE_MS after the wake, or
 * 90 s after its last byte if that is later.
 *
 * A shorter gap changes nothing, however often it comes: it counts as silence
 * like any other time, so a dead link is never reported later for it. A live
 * link cannot be closed by one: silent for at most the keepalive interval
 * before the gap, it still has LINK_WATCH_CHANCE_MS after it to answer
 * (30 + 30 + 30 = 90 s).
 *
 * Not the rule of input_stall.h, whose silence restarts at any gap over 2 s:
 * that one runs for 20 s after a keystroke, this one for as long as the
 * session lives, where repeated short gaps could put the report off for ever.
 *
 * The keepalives are libssh2's, and it times them by the PC's clock, not by the
 * tick counter: with the clock set back, none goes out until the clock is back
 * where it was, and a healthy idle session falls silent. While that lasts
 * (link_watch_keepalive()) the silence proves nothing and is not counted.
 * A link that dies in that time is still noticed by TCP, whose own keepalive
 * probes (ssh_session.c) run on another clock.
 *
 * Ticks are millisecond counts that wrap at 2^32 (GetTickCount); every
 * difference is taken modulo 2^32.
 */

#define LINK_WATCH_GAP_MS    30000u
#define LINK_WATCH_CHANCE_MS 30000u

typedef enum {
    LINK_WATCH_NONE,
    LINK_WATCH_WAKE,      /* a fresh chance starts: send a keepalive now */
    LINK_WATCH_TIMEOUT    /* the link is dead: close the session */
} LinkWatchEvent;

typedef struct {
    uint32_t rx_tick;      /* when the last byte was seen */
    uint32_t step_tick;    /* the previous step */
    uint32_t chance_tick;  /* when the current chance started */
    uint64_t rx_mark;
    int      chance;       /* a chance is running; any byte ends it */
    int      held;         /* the last keepalive call found the clock set back */
    uint32_t ka_tick;      /* the last keepalive call */
} LinkWatch;

/* A session connected at `now`. */
void           link_watch_init(LinkWatch *lw, uint32_t now, uint64_t rx_total);
/* Once per poll tick, after the socket was read. */
LinkWatchEvent link_watch_step(LinkWatch *lw, uint32_t now, uint64_t rx_total);
/* The SSH keepalive interval to run: INPUT_STALL_PROBE_S during a chance, else
 * idle_s. */
int            link_watch_keepalive_s(const LinkWatch *lw, int idle_s);
/* ssh_session_keepalive(): sends a keepalive when one is due and gives the
 * seconds to the next. */
typedef void (*LinkKeepaliveFn)(void *ctx, int *next_s);
#define LINK_KEEPALIVE_CALL_MS 1000u
/* Every poll tick, after both steps (`ev` is what link_watch_step() said): calls
 * `send` once a second; `interval_s` is the interval set. A reported wait longer
 * than the interval means that the PC's clock was set back: the silence of both
 * watches starts again from now and a timeout in `ev` is taken back. Returns that
 * wait when such a hold begins (to log), else 0. */
int            link_watch_keepalive(LinkWatch *lw, InputStall *st, uint32_t now, int interval_s,
                                    LinkKeepaliveFn send, void *ctx, LinkWatchEvent *ev);
/* Ms since the last byte. */
uint32_t       link_watch_silent_ms(const LinkWatch *lw, uint32_t now);

#endif
