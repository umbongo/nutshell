#ifndef NUTSHELL_CORE_WRITE_STALL_H
#define NUTSHELL_CORE_WRITE_STALL_H

#include <stddef.h>

/*
 * The tab's "server stopped accepting input" warning, as a pure state machine
 * fed from the poll tick: shown once the outgoing queue holds bytes and has
 * not moved for WRITE_STALL_MS, cleared when it moves or empties.
 */

#define WRITE_STALL_MS 5000u

typedef struct { int shown; unsigned long episode_ms; } WriteStall;
typedef enum { WRITE_STALL_NONE, WRITE_STALL_BEGIN, WRITE_STALL_END } WriteStallEvent;

void            write_stall_init(WriteStall *st);
WriteStallEvent write_stall_step(WriteStall *st, size_t queued, unsigned long stalled_ms);
size_t          write_stall_kb(size_t queued);     /* KB rounded up: 0 -> 0, 1..1024 -> 1 */

#endif
