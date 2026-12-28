/* src/core/voice_stretch.h -- changes the speed of 24 kHz mono PCM16 speech and
 * keeps its pitch: overlap-add with a waveform match (WSOLA). A stream: samples
 * are fed in blocks of any size and read out in blocks of any size, and how
 * they are cut never changes the output (byte for byte). Pure: no heap, no I/O,
 * no logging. The audio is user content: voice_st_wipe() clears it.
 *
 *   30 ms segments, half overlapped with a raised-cosine cross-fade that sums to
 *   one; each next segment is taken within 10 ms of where the speed puts it,
 *   where it matches best (normalised cross-correlation) what would have followed the last.
 *
 * Nothing is ever read past what was fed: with too little input, and no end
 * marked, voice_st_read() gives fewer samples and waits. */
#ifndef NUTSHELL_CORE_VOICE_STRETCH_H
#define NUTSHELL_CORE_VOICE_STRETCH_H

#include <stddef.h>
#include <stdint.h>

#define VOICE_ST_HOP  360u               /* 15 ms at 24 kHz: half a segment */
#define VOICE_ST_SEEK 240u               /* 10 ms either way */
#define VOICE_ST_IN_MAX 4096u            /* samples held at most */

typedef struct VoiceStretch {
    int percent;                         /* 50..200 */
    int ended;                           /* no more input: read out the tail */
    int16_t in[VOICE_ST_IN_MAX];
    size_t in_n;                         /* samples held in in[] */
    /* the rest is private to voice_stretch.c */
    int started;
    size_t natural;                      /* index in in[] of what follows the last segment */
    uint64_t want_num;                   /* nominal position, in 1/100 samples, relative to in[0] */
    int16_t out[4 * VOICE_ST_HOP];       /* the finished hop, or the tail, being read out */
    size_t out_n, out_pos;
    uint64_t fed, given;                 /* totals since init, input samples and output made */
    int done;                            /* the last piece is made */
} VoiceStretch;

/* percent is clamped to 50..200. */
void   voice_st_init(VoiceStretch *s, int percent);
/* Takes up to n samples; returns how many it took (less when its buffer is full, 0 after
 * voice_st_end). Taken samples are copied. */
size_t voice_st_feed(VoiceStretch *s, const int16_t *in, size_t n);
/* The input is complete: the rest comes out, nothing is lost and nothing is padded. */
void   voice_st_end(VoiceStretch *s);
/* Up to cap samples. 0 when more input is needed, or when it is drained. */
size_t voice_st_read(VoiceStretch *s, int16_t *out, size_t cap);
/* Input samples taken whose sound has not been read out yet. Exactly 0 when
 * drained after an end, and after init. Never more than voice_st fed. */
size_t voice_st_held(const VoiceStretch *s);
/* 1 after voice_st_end() once everything was read out. */
int    voice_st_drained(const VoiceStretch *s);
void   voice_st_wipe(VoiceStretch *s);

#endif
