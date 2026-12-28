#include "voice_playq.h"

#include <stdlib.h>

#include "secure_zero.h"
#include "voice_stretch.h"

#define ENDED_MAX 16
#define FEED_MAX 256    /* per feed: little more than is needed stays held */

typedef struct Blk {
    struct Blk *next;
    unsigned reply_id, chunk;
    int16_t *samples;
    size_t n, read;
    int is_end;
} Blk;

struct VoicePlayQ {
    Blk *head, *tail;
    int has_min;
    unsigned min_reply;
    uint32_t gain_q16;
    uint64_t queued;
    unsigned ended[ENDED_MAX];   /* ring of reached end markers */
    int ended_first, ended_count;
    int acc_valid;               /* frames_in_chunk accumulates across blocks (R31) */
    unsigned acc_reply, acc_chunk;
    uint64_t acc_frames;
    int in_reply;                /* something of the reply cur_reply was taken */
    unsigned cur_reply;
    int speed, next_speed;       /* percent; next_speed takes over between replies */
    VoiceStretch st;             /* used when speed is not 100 */
};

static int before(unsigned a, unsigned b) { return (int)(a - b) < 0; }

static void blk_free(Blk *b)
{
    if (b->samples) {
        secure_zero(b->samples, b->n * sizeof(int16_t));
        free(b->samples);
    }
    free(b);
}

static int stale(const VoicePlayQ *q, unsigned reply_id)
{
    return q->has_min && before(reply_id, q->min_reply);
}

static void append(VoicePlayQ *q, Blk *b)
{
    if (q->tail) q->tail->next = b; else q->head = b;
    q->tail = b;
}

/* Between replies: nothing of one is blended into the next, and a changed
 * speed takes over. */
static void restart(VoicePlayQ *q)
{
    voice_st_wipe(&q->st);
    voice_st_init(&q->st, q->next_speed);
    q->speed = q->next_speed;
    q->in_reply = 0;
}

static void clear(VoicePlayQ *q)
{
    while (q->head) {
        Blk *b = q->head;
        q->head = b->next;
        blk_free(b);
    }
    q->tail = NULL;
    q->queued = 0;
    q->ended_first = q->ended_count = 0;
    q->acc_valid = 0;
    restart(q);
}

VoicePlayQ *voice_playq_new(void)
{
    VoicePlayQ *q = (VoicePlayQ *)calloc(1, sizeof *q);
    if (q) {
        q->gain_q16 = 65536u;
        q->speed = q->next_speed = 100;
        voice_st_init(&q->st, q->speed);
    }
    return q;
}

void voice_playq_free(VoicePlayQ *q)
{
    if (!q) return;
    clear(q);
    free(q);
}

int voice_playq_push(VoicePlayQ *q, unsigned reply_id, unsigned chunk,
                     int16_t *s, size_t n)
{
    Blk *b;
    if (!s) return 0;
    if (!q || n == 0 || stale(q, reply_id) || !(b = (Blk *)calloc(1, sizeof *b))) {
        if (n) secure_zero(s, n * sizeof(int16_t));
        free(s);
        return 0;
    }
    b->reply_id = reply_id;
    b->chunk = chunk;
    b->samples = s;
    b->n = n;
    append(q, b);
    q->queued += n;
    return 1;
}

void voice_playq_end(VoicePlayQ *q, unsigned reply_id)
{
    Blk *b;
    if (!q || stale(q, reply_id)) return;
    b = (Blk *)calloc(1, sizeof *b);
    if (!b) return;
    b->reply_id = reply_id;
    b->is_end = 1;
    append(q, b);
}

void voice_playq_flush(VoicePlayQ *q, unsigned min_reply)
{
    if (!q) return;
    clear(q);
    q->has_min = 1;
    q->min_reply = min_reply;
}

void voice_playq_set_gain(VoicePlayQ *q, int percent)
{
    if (!q) return;
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    q->gain_q16 = (uint32_t)percent * 65536u / 100u;
}

static void note_end(VoicePlayQ *q, unsigned id)
{
    if (q->ended_count == ENDED_MAX) {   /* full: drop the oldest */
        q->ended_first = (q->ended_first + 1) % ENDED_MAX;
        q->ended_count--;
    }
    q->ended[(q->ended_first + q->ended_count) % ENDED_MAX] = id;
    q->ended_count++;
}

/* Pop end markers sitting at the head. A reply whose stretched tail is still
 * to be heard keeps its marker waiting. */
static void pass_ends(VoicePlayQ *q)
{
    if (q->speed != 100 && q->in_reply) return;
    while (q->head && q->head->is_end) {
        Blk *b = q->head;
        q->head = b->next;
        if (!q->head) q->tail = NULL;
        note_end(q, b->reply_id);
        blk_free(b);
        restart(q);
    }
}

static void apply_gain(const VoicePlayQ *q, int16_t *out, const int16_t *in, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++) {
        int64_t v = ((int64_t)in[i] * (int64_t)q->gain_q16) >> 16;
        if (v > 32767) v = 32767;
        if (v < -32768) v = -32768;
        out[i] = (int16_t)v;
    }
}

/* n frames of the head block are used up. */
static void consume(VoicePlayQ *q, size_t n)
{
    Blk *b = q->head;
    if (q->acc_valid && q->acc_reply == b->reply_id && q->acc_chunk == b->chunk)
        q->acc_frames += n;
    else
        q->acc_frames = n;
    q->acc_valid = 1;
    q->acc_reply = b->reply_id;
    q->acc_chunk = b->chunk;
    q->in_reply = 1;
    q->cur_reply = b->reply_id;
    b->read += n;
    q->queued -= n;
    if (b->read == b->n) {
        q->head = b->next;
        if (!q->head) q->tail = NULL;
        blk_free(b);
    }
}

/* The place reached, in the provider's frames: what was taken from the chunk
 * less what the stretcher still holds. */
static void set_pos(const VoicePlayQ *q, VoicePlayPos *pos)
{
    uint64_t held = q->speed != 100 ? voice_st_held(&q->st) : 0;
    if (!pos) return;
    pos->reply_id = q->acc_reply;
    pos->chunk = q->acc_chunk;
    pos->frames_in_chunk = q->acc_frames > held ? q->acc_frames - held : 0;
}

size_t voice_playq_read(VoicePlayQ *q, int16_t *out, size_t frames, VoicePlayPos *pos)
{
    size_t got = 0;
    if (!q) return 0;
    if (!out) frames = 0;
    pass_ends(q);
    while (got < frames) {
        Blk *b = q->head;
        size_t take;
        if (q->speed != 100) {
            take = voice_st_read(&q->st, out + got, frames - got);
            if (take > 0) {
                apply_gain(q, out + got, out + got, take);
                got += take;
                set_pos(q, pos);
            }
            if (voice_st_drained(&q->st)) {     /* the reply is heard to its end */
                if (q->head && q->head->is_end) {
                    q->in_reply = 0;
                    pass_ends(q);
                } else {
                    restart(q);
                }
                continue;
            }
            if (take > 0) continue;
        }
        if (!b) break;
        /* an end marker, or another reply with none before it */
        if (q->in_reply && (b->is_end || b->reply_id != q->cur_reply)) {
            if (q->speed != 100) voice_st_end(&q->st);
            else restart(q);
            continue;
        }
        if (b->is_end) {
            pass_ends(q);
            continue;
        }
        take = b->n - b->read;
        if (q->speed != 100) {
            if (take > FEED_MAX) take = FEED_MAX;
            take = voice_st_feed(&q->st, b->samples + b->read, take);
            if (take == 0) break;              /* cannot happen: a waiting stretcher has room */
            consume(q, take);
        } else {
            if (take > frames - got) take = frames - got;
            apply_gain(q, out + got, b->samples + b->read, take);
            got += take;
            consume(q, take);
            set_pos(q, pos);
            pass_ends(q);
        }
    }
    return got;
}

int voice_playq_take_end(VoicePlayQ *q, unsigned *reply_id)
{
    if (!q || q->ended_count == 0) return 0;
    if (reply_id) *reply_id = q->ended[q->ended_first];
    q->ended_first = (q->ended_first + 1) % ENDED_MAX;
    q->ended_count--;
    return 1;
}

void voice_playq_set_speed(VoicePlayQ *q, int percent)
{
    if (!q) return;
    if (percent < 50) percent = 50;
    if (percent > 200) percent = 200;
    q->next_speed = percent;
    if (!q->in_reply) restart(q);
}

int voice_playq_speed(const VoicePlayQ *q)
{
    return q ? q->speed : 100;
}

uint64_t voice_playq_queued_frames(const VoicePlayQ *q)
{
    if (!q) return 0;
    return q->queued + (q->speed != 100 ? voice_st_held(&q->st) : 0);
}
