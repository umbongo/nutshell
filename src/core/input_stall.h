#ifndef NUTSHELL_CORE_INPUT_STALL_H
#define NUTSHELL_CORE_INPUT_STALL_H

#include <stdint.h>

/*
 * Unanswered input on an SSH session, as a pure state machine fed from the poll
 * tick (spec docs/superpowers/specs/2026-12-20-unanswered-input-design.md).
 *
 * A keystroke or paste written to the session arms it, remembering the tick and
 * the received-byte total. While armed the SSH keepalive runs at
 * INPUT_STALL_PROBE_S, so the server answers within a round trip whatever the
 * program in the session is doing. Any received byte (echo, output, a
 * keepalive reply) disarms it. No byte for INPUT_STALL_WARN_MS shows the tab
 * warning; none for INPUT_STALL_TIMEOUT_MS closes the session.
 *
 * Ticks are millisecond counts that wrap at 2^32 (GetTickCount); every
 * difference is taken modulo 2^32.
 */

#define INPUT_STALL_PROBE_S    2
/* Probing starts this long after the arming write, so a typing burst whose
 * echo returns at once sends no extra packet. */
#define INPUT_STALL_PROBE_AFTER_MS 1500u
/* A step later than this after the previous one (sleep, a blocked UI thread)
 * restarts the silence: no probe could have gone out meanwhile. */
#define INPUT_STALL_GAP_MS     2000u
#define INPUT_STALL_WARN_MS    6000u
#define INPUT_STALL_TIMEOUT_MS 20000u

typedef enum {
    INPUT_STALL_NONE,
    INPUT_STALL_CLEAR,    /* a byte arrived before the warning showed */
    INPUT_STALL_BEGIN,    /* the warning shows */
    INPUT_STALL_END,      /* a byte arrived after the warning showed */
    INPUT_STALL_TIMEOUT   /* close the session; the machine is reset */
} InputStallEvent;

typedef struct {
    int           armed;
    int           shown;
    unsigned long start_tick;
    unsigned long last_step_tick;
    uint64_t      rx_mark;
    int           queued;   /* the last step saw output queued */
} InputStall;

void            input_stall_init(InputStall *st);
/* A user write succeeded. Returns 1 when it armed the check, 0 when it was
 * already armed or st is NULL. While armed and not shown, a write that finds new
 * received bytes restarts the silence from now. */
int             input_stall_note_write(InputStall *st, unsigned long now, uint64_t rx_total);
/* out_queued: the outgoing queue is non-empty; the write-stall warning owns that
 * case, so a timeout is suppressed (NONE) while it is set. */
InputStallEvent input_stall_step(InputStall *st, unsigned long now, uint64_t rx_total,
                                 int out_queued);
/* The SSH keepalive interval to run: INPUT_STALL_PROBE_S while armed and silent
 * for INPUT_STALL_PROBE_AFTER_MS, else
 * idle_s. */
int             input_stall_keepalive_s(const InputStall *st, unsigned long now, int idle_s);
/* No keepalive can go out (link_watch_note_keepalive()): the silence so far
 * proves nothing and starts again from now. A warning already shown stays. */
void            input_stall_hold(InputStall *st, unsigned long now);
/* Ms since the arming write; 0 when not armed. */
unsigned long   input_stall_silent_ms(const InputStall *st, unsigned long now);

#endif
