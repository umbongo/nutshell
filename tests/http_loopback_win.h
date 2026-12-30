#ifndef NUTSHELL_TESTS_HTTP_LOOPBACK_WIN_H
#define NUTSHELL_TESTS_HTTP_LOOPBACK_WIN_H

#include <stddef.h>

/*
 * http_loopback_win -- a small HTTP/1.1 server on 127.0.0.1 for the wintests
 * (the AI speech fetch, Task 5 onwards). One thread accepts and answers one
 * connection at a time; every answer closes the connection. Every thread it
 * starts is joined in hl_stop.
 *
 * Audio modes build their WAV in code: 24,000 Hz (HLS_WAV_BADRATE 22,050 Hz),
 * RIFF and data sizes 0xFFFFFFFF (a streaming server cannot know them), a LIST
 * chunk before data, sent chunked in writes of 1, 7, 4,095 and the rest.
 */

typedef struct HttpLoop HttpLoop;

enum {
    HLS_WAV = 0,        /* chunked WAV, unknown sizes, a LIST before data */
    HLS_WAV_BADRATE,    /* the same at 22,050 Hz */
    HLS_WAV_TWICE,      /* two WAVs back to back */
    HLS_EMPTY,          /* 200 with an empty body */
    HLS_SSE,            /* text/event-stream: the provisional Mistral fixture, or HlAudio.sse_file */
    HLS_SSE_ERROR,      /* an SSE stream that ends in an error event (the provisional error fixture) */
    HLS_SSE_DONE_ONLY,  /* an SSE stream that carries only speech.audio.done */
    HLS_401,            /* each answers its status with a small JSON error body */
    HLS_404,
    HLS_422,
    HLS_429,
    HLS_HANG,           /* reads the request, never answers (until hl_stop) */
    HLS_302,            /* answers every request with a 302 to another path */
    HLS_307,            /* the same with a 307 (a POST would be re-sent to the new path) */
    HLS_WAV_ENDLESS,    /* 200, a WAV header, then silence until the client goes away (or hl_stop) */
    HLS_NOTWAV,         /* 200 audio/mpeg whose body is an ID3 tag (HlAudio.sse_file: unused) */
    HLS_500_ENDLESS,    /* 500 with a body that never ends (until the client goes away or hl_stop) */
    HLS_SSE_KEEPALIVE,  /* 200 text/event-stream, then a keep-alive comment every 50 ms (no audio) until the client goes away or hl_stop */
    HLS_PCM16,          /* 200 application/octet-stream: the HlAudio samples as raw 16-bit LE PCM at 24 kHz, no header, the same writes as HLS_WAV */
    HLS_JSON,           /* 200 application/json; the body is the file at HlAudio.sse_file, in the usual writes (1, 7, 4,095 and the rest) */
    HLS_JSON_THEN_500,  /* HLS_JSON for the first request, a 500 for every later one */
    HLS_308,            /* HLS_307 with a 308 */
    HLS_CHAT,           /* a whole chat reply: each of HL_CHAT_A, _B, _DONE in a chunk of its own */
    HLS_CHAT_CUT,       /* HL_CHAT_A and half of the next line, then the connection closes unfinished */
    HLS_CHAT_STALL,     /* HL_CHAT_A, then silence until hl_stop */
    HLS_CHAT_SLOW,      /* HLS_CHAT with a 1.5 s wait before the head and 600 ms between events */
    HLS_ERRBODY         /* a 400 whose body is hl_set_body()'s, a chunk to each piece */
};

/* The events of the HLS_CHAT modes. */
#define HL_CHAT_A    "data: {\"choices\":[{\"delta\":{\"content\":\"Hello \"}}]}\n\n"
#define HL_CHAT_B    "data: {\"choices\":[{\"delta\":{\"content\":\"world\"},\"finish_reason\":\"stop\"}]}\n\n"
#define HL_CHAT_DONE "data: [DONE]\n\n"

typedef struct {
    int         channels;   /* 0 means 1 */
    int         float32;    /* 0: 16-bit PCM, 1: 32-bit float */
    double      seconds;    /* 0 means 0.25 */
    const char *sse_file;   /* HLS_SSE: a path, or NULL for the provisional fixture; HLS_JSON: the body's path */
} HlAudio;

/* Binds 127.0.0.1 port 0 and starts the server thread. `a` may be NULL. NULL on failure. */
HttpLoop *hl_start(int mode, const HlAudio *a);
/* hl_start on another loopback address ("127.0.0.2"): a second host for the redirect tests. */
HttpLoop *hl_start_on(int mode, const HlAudio *a, const char *ip);
int       hl_port(HttpLoop *h);
/* Where the redirect modes send the client, in place of /elsewhere on this server. Set before
 * the request. */
void      hl_set_location(HttpLoop *h, const char *url);
/* HLS_ERRBODY's body, sent in pieces of `piece` bytes. `body` must outlive the request. */
void      hl_set_body(HttpLoop *h, const char *body, size_t piece);
/* Closes everything and joins every thread; frees h. */
void      hl_stop(HttpLoop *h);

/* The raw head (up to the blank line) and the body of the last request read;
 * valid until hl_stop. Empty until a request has arrived. */
const char *hl_request_head(HttpLoop *h);
const char *hl_request_body(HttpLoop *h, size_t *len);
/* How many requests have been read (answered or not). */
int         hl_requests(HttpLoop *h);

/* Bytes an endless mode (HLS_WAV_ENDLESS, HLS_500_ENDLESS) has written to the client, for a
 * test that bounds it; 0 for every other mode. Valid until hl_stop. */
unsigned long long hl_bytes_sent(HttpLoop *h);

/* The WAV the audio modes send (one copy), so a test can compare byte for byte.
 * malloc'd; free() it. rate is in Hz. */
unsigned char *hl_wav_build(const HlAudio *a, int rate, size_t *len);

#endif
