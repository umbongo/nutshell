#ifndef NUTSHELL_CORE_OUT_QUEUE_H
#define NUTSHELL_CORE_OUT_QUEUE_H

#include <stddef.h>

/*
 * The outgoing byte queue of an SSH channel: what the user typed or pasted
 * and the transport has not yet accepted. Fixed 16 KiB blocks that never
 * move, so a span handed to libssh2 stays valid (libssh2 must be called
 * again with the same buffer after "try again"). Consumed bytes are wiped
 * with secure_zero: a typed password sits here. Pure: no platform types.
 */

#define OUTQ_BLOCK_SIZE  16384u
#define OUTQ_CAP_DEFAULT (16u * 1024u * 1024u)
#define OUTQ_SMALL_WRITE 64u              /* pushes of at most this many bytes ... */
#define OUTQ_SMALL_ROOM  (64u * 1024u)    /* ... may go this far past the cap */

typedef struct OutBlock OutBlock;         /* private */

typedef struct {
    OutBlock *head, *tail;
    size_t len;                 /* queued total */
    size_t cap;
    const char *span;           /* in flight; NULL when none */
    size_t span_len;
    unsigned long progress_tick;
} OutQueue;

void          outq_init(OutQueue *q, size_t cap);     /* cap 0 = OUTQ_CAP_DEFAULT */

/* len when queued; 0 for len 0; -1 refused (cap) or out of memory: nothing queued. */
long          outq_push(OutQueue *q, const void *data, size_t len, unsigned long now_tick);

/* The unsent part of the head block, recorded as the in-flight span; the same
 * pointer and length again while the span is in flight. NULL and *len 0 when empty. */
const char   *outq_head(OutQueue *q, size_t *len);

/* Accepts the first n bytes of the span (n outside 1..span_len: ignored). Wipes
 * them and clears the span. outq_consume leaves the progress clock alone;
 * outq_consume_at also restarts it at now_tick (the drain uses this one). */
void          outq_consume(OutQueue *q, size_t n);
void          outq_consume_at(OutQueue *q, size_t n, unsigned long now_tick);

size_t        outq_len(const OutQueue *q);

/* Milliseconds since the last progress; 0 when empty. Wrap-safe. */
unsigned long outq_stalled_ms(const OutQueue *q, unsigned long now_tick);

void          outq_free(OutQueue *q);                 /* wipes and frees; leaves an empty queue */

/* Test hooks: NULL restores malloc / no hook. release sees a block's whole
 * data area (already wiped) before it is freed. */
void          outq_set_hooks_for_test(void *(*alloc)(size_t),
                                      void (*release)(const unsigned char *data, size_t n));

#endif
