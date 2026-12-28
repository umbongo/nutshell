#include "voice_stretch.h"

#include <math.h>
#include <string.h>

#include "secure_zero.h"

#define HOP  ((size_t)VOICE_ST_HOP)
#define SEG  (2u * HOP)
#define SEEK ((size_t)VOICE_ST_SEEK)
/* A whole hop is made only while at least this much output is still due, so
 * that enough is left for the tail to end on the input's last sample. The
 * amount due only grows as input arrives, so how it is cut cannot matter. */
#define TAIL_DUE (2u * HOP)
/* Samples kept behind the search, for the tail to choose from. */
#define KEEP 1200u

void voice_st_init(VoiceStretch *s, int percent)
{
    memset(s, 0, sizeof *s);
    if (percent < 50) percent = 50;
    if (percent > 200) percent = 200;
    s->percent = percent;
}

void voice_st_wipe(VoiceStretch *s)
{
    int percent = s->percent;
    secure_zero(s, sizeof *s);
    voice_st_init(s, percent);
}

/* Drops what no later hop or tail can ask for. */
static void compact(VoiceStretch *s)
{
    size_t want = (size_t)(s->want_num / 100u);
    size_t lo = want > SEEK ? want - SEEK : 0;
    size_t drop;
    if (s->natural < lo) lo = s->natural;
    if (lo <= KEEP) return;
    drop = lo - KEEP;
    memmove(s->in, s->in + drop, (s->in_n - drop) * sizeof s->in[0]);
    s->in_n -= drop;
    s->natural -= drop;
    s->want_num -= (uint64_t)drop * 100u;
}

size_t voice_st_feed(VoiceStretch *s, const int16_t *in, size_t n)
{
    size_t room;
    if (s->ended || !in) return 0;
    if (n > VOICE_ST_IN_MAX - s->in_n) compact(s);
    room = VOICE_ST_IN_MAX - s->in_n;
    if (n > room) n = room;
    memcpy(s->in + s->in_n, in, n * sizeof *in);
    s->in_n += n;
    s->fed += n;
    return n;
}

void voice_st_end(VoiceStretch *s)
{
    s->ended = 1;
    if (s->fed == 0) s->done = 1;
}

/* How alike the hop at c is to the hop that would have followed the last one.
 * Every second sample is enough and halves the work. */
static double match(const VoiceStretch *s, size_t c)
{
    int64_t xy = 0, yy = 1;
    size_t i;
    for (i = 0; i < HOP; i += 2) {
        int64_t a = s->in[s->natural + i], b = s->in[c + i];
        xy += a * b;
        yy += b * b;
    }
    return (double)xy / sqrt((double)yy);
}

/* The best start in lo..hi; `nominal` wins a tie, as in silence. */
static size_t best_start(const VoiceStretch *s, size_t lo, size_t hi, size_t nominal)
{
    size_t c, best = nominal;
    double top = match(s, nominal);
    for (c = lo; c <= hi; c++) {
        double v = match(s, c);
        if (v > top) { top = v; best = c; }
    }
    return best;
}

/* out[0..len): from what would have followed into the segment at c, with a
 * raised-cosine cross-fade whose two weights sum to one. */
static void cross_fade(VoiceStretch *s, size_t c, size_t len)
{
    size_t i;
    for (i = 0; i < len; i++) {
        double r = 0.5 - 0.5 * cos(3.14159265358979323846 * ((double)i + 0.5) / (double)len);
        int32_t w = (int32_t)(r * 32768.0 + 0.5);
        int32_t v = s->in[s->natural + i] * (32768 - w) + s->in[c + i] * w;
        s->out[i] = (int16_t)((v + 16384) >> 15);
    }
}

static void take(VoiceStretch *s, size_t n)
{
    s->out_n = n;
    s->out_pos = 0;
}

/* The last piece: cross-fade into the input's own end and run to it. */
static void tail(VoiceStretch *s, size_t due)
{
    size_t n = s->in_n;
    size_t len = due > HOP ? due : HOP;
    size_t nominal = n - len;
    size_t lo = nominal > SEEK ? nominal - SEEK : 0;
    size_t hi = nominal + SEEK;
    size_t c, fade;
    if (hi > n - HOP) hi = n - HOP;
    /* stay within a hop of the length asked for */
    if (n >= due + (HOP - 1u) && lo < n - due - (HOP - 1u)) lo = n - due - (HOP - 1u);
    if (n + (HOP - 1u) >= due && hi > n + (HOP - 1u) - due) hi = n + (HOP - 1u) - due;
    c = best_start(s, lo, hi, nominal);
    /* a short piece fades over its first half only: its end is the input itself */
    fade = (n - c) / 2u < HOP ? (n - c) / 2u : HOP;
    cross_fade(s, c, fade);
    memcpy(s->out + fade, s->in + c + fade, (n - c - fade) * sizeof s->in[0]);
    take(s, n - c);
}

/* Fills out[] with the next piece. 0 when it needs more input, or is done. */
static int produce(VoiceStretch *s)
{
    uint64_t target, next;
    size_t want, lo, hi, c, due;

    if (s->done) return 0;
    if (!s->started) {
        if (s->in_n > SEG) {                 /* the first hop is the input's own */
            memcpy(s->out, s->in, HOP * sizeof s->in[0]);
            take(s, HOP);
            s->natural = HOP;
            s->started = 1;
            s->given = HOP;
            return 1;
        }
        if (!s->ended) return 0;             /* too short to stretch: as it is */
        memcpy(s->out, s->in, s->in_n * sizeof s->in[0]);
        take(s, s->in_n);
        s->given = s->in_n;
        s->done = 1;
        return 1;
    }

    target = (s->fed * 100u + (uint64_t)s->percent / 2u) / (uint64_t)s->percent;
    due = target > s->given ? (size_t)(target - s->given) : 0;
    next = s->want_num + (uint64_t)HOP * (uint64_t)s->percent;
    want = (size_t)(next / 100u);
    if (due >= TAIL_DUE) {
        lo = want > SEEK ? want - SEEK : 0;
        hi = want + SEEK;
        if (hi + SEG > s->in_n) {
            if (!s->ended) return 0;
            hi = s->in_n - SEG;
            if (lo > hi) lo = hi;
        }
        c = best_start(s, lo, hi, want < hi ? (want > lo ? want : lo) : hi);
        cross_fade(s, c, HOP);
        take(s, HOP);
        s->natural = c + HOP;
        s->want_num = next;
        s->given += HOP;
        return 1;
    }
    if (!s->ended) return 0;
    tail(s, due);
    s->given += s->out_n;
    s->done = 1;
    return 1;
}

size_t voice_st_read(VoiceStretch *s, int16_t *out, size_t cap)
{
    size_t got = 0;
    if (!out) return 0;
    while (got < cap) {
        size_t n;
        if (s->out_pos == s->out_n && !produce(s)) break;
        n = s->out_n - s->out_pos;
        if (n > cap - got) n = cap - got;
        memcpy(out + got, s->out + s->out_pos, n * sizeof *out);
        s->out_pos += n;
        got += n;
    }
    return got;
}

size_t voice_st_held(const VoiceStretch *s)
{
    uint64_t read, played;
    if (s->done && s->out_pos == s->out_n) return 0;
    if (s->fed == 0) return 0;
    /* what was read out, counted back into input samples */
    read = s->given - (uint64_t)(s->out_n - s->out_pos);
    played = read * (uint64_t)s->percent / 100u;
    /* never 0 while sound is still to come */
    return played < s->fed ? (size_t)(s->fed - played) : 1u;
}

int voice_st_drained(const VoiceStretch *s)
{
    return s->ended && s->done && s->out_pos == s->out_n;
}
