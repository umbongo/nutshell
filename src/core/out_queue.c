#include "out_queue.h"
#include "secure_zero.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

struct OutBlock {
    OutBlock *next;
    size_t start;                       /* first unsent byte */
    size_t end;                         /* one past the last written byte */
    unsigned char data[OUTQ_BLOCK_SIZE];
};

static void *(*g_alloc)(size_t) = NULL;
static void (*g_release)(const unsigned char *, size_t) = NULL;

void outq_set_hooks_for_test(void *(*alloc)(size_t),
                             void (*release)(const unsigned char *data, size_t n))
{
    g_alloc = alloc;
    g_release = release;
}

static OutBlock *block_new(void)
{
    OutBlock *b = (OutBlock *)(g_alloc ? g_alloc(sizeof(OutBlock))
                                       : malloc(sizeof(OutBlock)));
    if (!b) return NULL;
    b->next = NULL;
    b->start = 0;
    b->end = 0;
    return b;
}

/* Wipes the whole data area, shows it to the test hook, frees the block. */
static void block_free(OutBlock *b)
{
    secure_zero(b->data, sizeof b->data);
    if (g_release) g_release(b->data, sizeof b->data);
    free(b);
}

void outq_init(OutQueue *q, size_t cap)
{
    if (!q) return;
    memset(q, 0, sizeof *q);
    q->cap = cap ? cap : OUTQ_CAP_DEFAULT;
}

long outq_push(OutQueue *q, const void *data, size_t len, unsigned long now_tick)
{
    if (!q) return -1;
    if (len == 0) return 0;
    if (!data) return -1;

    size_t limit = q->cap;
    if (len <= OUTQ_SMALL_WRITE) limit += OUTQ_SMALL_ROOM;
    if (len > limit || q->len > limit - len) return -1;

    size_t room = q->tail ? OUTQ_BLOCK_SIZE - q->tail->end : 0;
    size_t extra = len > room ? len - room : 0;
    size_t need = (extra + OUTQ_BLOCK_SIZE - 1) / OUTQ_BLOCK_SIZE;

    /* Allocate every new block first: a failure leaves the queue untouched. */
    OutBlock *first = NULL, *last = NULL;
    for (size_t i = 0; i < need; i++) {
        OutBlock *b = block_new();
        if (!b) {
            while (first) {
                OutBlock *n = first->next;
                free(first);            /* never written: nothing to wipe */
                first = n;
            }
            return -1;
        }
        if (last) last->next = b; else first = b;
        last = b;
    }

    const unsigned char *src = (const unsigned char *)data;
    size_t left = len;
    if (q->tail && room > 0) {
        size_t n = left < room ? left : room;
        memcpy(q->tail->data + q->tail->end, src, n);
        q->tail->end += n;
        src += n;
        left -= n;
    }
    if (first) {
        if (q->tail) q->tail->next = first; else q->head = first;
        q->tail = last;
        for (OutBlock *b = first; b && left > 0; b = b->next) {
            size_t n = left < OUTQ_BLOCK_SIZE ? left : OUTQ_BLOCK_SIZE;
            memcpy(b->data, src, n);
            b->end = n;
            src += n;
            left -= n;
        }
    }

    if (q->len == 0) q->progress_tick = now_tick;
    q->len += len;
    return (long)len;
}

const char *outq_head(OutQueue *q, size_t *len)
{
    if (len) *len = 0;
    if (!q) return NULL;
    if (q->span) {
        if (len) *len = q->span_len;
        return q->span;
    }
    if (!q->head || q->head->end == q->head->start) return NULL;
    q->span = (const char *)q->head->data + q->head->start;
    q->span_len = q->head->end - q->head->start;
    if (len) *len = q->span_len;
    return q->span;
}

static void consume_core(OutQueue *q, size_t n)
{
    if (!q || !q->span || n < 1 || n > q->span_len) return;
    OutBlock *b = q->head;
    secure_zero(b->data + b->start, n);
    b->start += n;
    q->len -= n;
    q->span = NULL;
    q->span_len = 0;
    if (b->start == b->end) {
        q->head = b->next;
        if (q->tail == b) q->tail = NULL;
        block_free(b);
    }
}

void outq_consume_at(OutQueue *q, size_t n, unsigned long now_tick)
{
    if (!q || !q->span || n < 1 || n > q->span_len) return;
    consume_core(q, n);
    q->progress_tick = now_tick;
}

size_t outq_len(const OutQueue *q)
{
    return q ? q->len : 0;
}

unsigned long outq_stalled_ms(const OutQueue *q, unsigned long now_tick)
{
    if (!q || q->len == 0) return 0;
    /* 32-bit wrap: GetTickCount wraps there on Windows, whatever the width of long */
    return (unsigned long)(uint32_t)((uint32_t)now_tick - (uint32_t)q->progress_tick);
}

void outq_free(OutQueue *q)
{
    if (!q) return;
    OutBlock *b = q->head;
    while (b) {
        OutBlock *n = b->next;
        block_free(b);
        b = n;
    }
    q->head = q->tail = NULL;
    q->len = 0;
    q->span = NULL;
    q->span_len = 0;
}
