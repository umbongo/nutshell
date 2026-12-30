/* tests/http_loopback_win.c -- see http_loopback_win.h. Built only by `make wintest`. */

#ifdef _WIN32

#include <winsock2.h>
#include <windows.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "http_loopback_win.h"

struct HttpLoop {
    int              mode;
    HlAudio          audio;
    char             sse_path[512];
    SOCKET           ls;
    int              port;
    HANDLE           thread;
    volatile LONG    stop;
    volatile LONG    requests;
    volatile LONG64  endless_sent;   /* bytes an endless mode wrote */
    CRITICAL_SECTION lock;
    char             head[4096];
    char             location[256];   /* the redirect modes' Location, "" for /elsewhere here */
    const char      *err_body;        /* HLS_ERRBODY */
    size_t           err_piece;
    unsigned char   *body;       /* the last request body */
    size_t           body_len;
};

/* RIFF header, fmt chunk, LIST chunk, data chunk header */
#define HL_WAV_HDR_LEN (12 + 24 + 20 + 8)
#define HL_SSE_DEFAULT "tests/fixtures/voice_tts/provisional_mistral_wav.sse"
#define HL_SSE_ERRFILE "tests/fixtures/voice_tts/provisional_mistral_error.sse"

static int send_all(SOCKET s, const void *p, size_t n)
{
    const char *c = (const char *)p;
    while (n) {
        int k = send(s, c, (int)(n > 65536 ? 65536 : n), 0);
        if (k <= 0) return -1;
        c += k;
        n -= (size_t)k;
    }
    return 0;
}

static void put_u16(unsigned char *p, unsigned v) { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); }
static void put_u32(unsigned char *p, unsigned long v)
{
    p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24);
}

unsigned char *hl_wav_build(const HlAudio *a, int rate, size_t *len)
{
    int ch = (a && a->channels > 0) ? a->channels : 1;
    int fl = a ? a->float32 : 0;
    double sec = (a && a->seconds > 0) ? a->seconds : 0.25;
    size_t frames = (size_t)(sec * rate);
    size_t bps = fl ? 4 : 2;
    size_t data = frames * (size_t)ch * bps;
    size_t total = HL_WAV_HDR_LEN + data;
    unsigned char *w = (unsigned char *)calloc(1, total);
    if (!w) return NULL;
    memcpy(w, "RIFF", 4);
    put_u32(w + 4, 0xFFFFFFFFul);
    memcpy(w + 8, "WAVE", 4);
    memcpy(w + 12, "fmt ", 4);
    put_u32(w + 16, 16);
    put_u16(w + 20, fl ? 3u : 1u);
    put_u16(w + 22, (unsigned)ch);
    put_u32(w + 24, (unsigned long)rate);
    put_u32(w + 28, (unsigned long)((size_t)rate * (size_t)ch * bps));
    put_u16(w + 32, (unsigned)((size_t)ch * bps));
    put_u16(w + 34, (unsigned)(bps * 8));
    memcpy(w + 36, "LIST", 4);
    put_u32(w + 40, 12);
    memcpy(w + 44, "INFO", 4);
    memcpy(w + 48, "ISFT", 4);
    put_u32(w + 52, 0);                         /* an empty ISFT entry */
    memcpy(w + 56, "data", 4);
    put_u32(w + 60, 0xFFFFFFFFul);
    unsigned char *d = w + 64;
    for (size_t i = 0; i < frames; i++) {
        double v = 0.5 * sin(2.0 * 3.14159265358979 * 440.0 * (double)i / (double)rate);
        for (int c = 0; c < ch; c++) {
            if (fl) {
                float f = (float)v;
                memcpy(d, &f, 4);
                d += 4;
            } else {
                short s = (short)(v * 32767.0);
                put_u16(d, (unsigned)(unsigned short)s);
                d += 2;
            }
        }
    }
    *len = total;
    return w;
}

/* One chunk of a chunked body. */
static int send_chunk(SOCKET s, const void *p, size_t n)
{
    char hdr[24];
    int k = snprintf(hdr, sizeof(hdr), "%zx\r\n", n);
    if (send_all(s, hdr, (size_t)k) != 0 || send_all(s, p, n) != 0 ||
        send_all(s, "\r\n", 2) != 0) return -1;
    return 0;
}

static int send_head(SOCKET s, const char *status, const char *ctype, const char *extra,
                     long content_length)
{
    char b[512];
    int k;
    if (content_length >= 0)
        k = snprintf(b, sizeof(b), "HTTP/1.1 %s\r\nContent-Type: %s\r\n%sContent-Length: %ld\r\n"
                     "Connection: close\r\n\r\n", status, ctype, extra, content_length);
    else
        k = snprintf(b, sizeof(b), "HTTP/1.1 %s\r\nContent-Type: %s\r\n%sTransfer-Encoding: chunked\r\n"
                     "Connection: close\r\n\r\n", status, ctype, extra);
    return send_all(s, b, (size_t)k);
}

static void send_status_body(SOCKET s, const char *status, const char *body)
{
    if (send_head(s, status, "application/json", "", (long)strlen(body)) == 0)
        send_all(s, body, strlen(body));
}

/* The chunked WAV, in writes of 1, 7, 4095 and the rest. */
static void send_wavs(SOCKET s, const unsigned char *w, size_t n, int times, const char *ctype)
{
    if (send_head(s, "200 OK", ctype, "", -1) != 0) return;
    static const size_t cuts[3] = { 1, 7, 4095 };
    for (int t = 0; t < times; t++) {
        size_t off = 0;
        for (int i = 0; i < 3 && off < n; i++) {
            size_t k = cuts[i] < n - off ? cuts[i] : n - off;
            if (send_chunk(s, w + off, k) != 0) return;
            off += k;
            Sleep(2);                           /* a separate segment, a separate read */
        }
        if (off < n && send_chunk(s, w + off, n - off) != 0) return;
    }
    send_all(s, "0\r\n\r\n", 5);
}

static void send_sse(SOCKET s, const unsigned char *p, size_t n)
{
    if (send_head(s, "200 OK", "text/event-stream", "Cache-Control: no-cache\r\n", -1) != 0) return;
    for (size_t off = 0; off < n; off += 2048) {
        size_t k = n - off < 2048 ? n - off : 2048;
        if (send_chunk(s, p + off, k) != 0) return;
        Sleep(1);
    }
    send_all(s, "0\r\n\r\n", 5);
}

/* The endless modes: zero-filled 32 KiB chunks until a send fails (the client closed) or stop. */
static void send_endless(HttpLoop *h, SOCKET s)
{
    static unsigned char zeros[32768];
    while (!h->stop) {
        if (send_chunk(s, zeros, sizeof(zeros)) != 0) return;
        InterlockedExchangeAdd64(&h->endless_sent, (LONG64)sizeof(zeros));
    }
}

static unsigned char *read_file(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0) { fclose(f); return NULL; }
    unsigned char *b = (unsigned char *)malloc((size_t)sz + 1);
    if (b && fread(b, 1, (size_t)sz, f) != (size_t)sz) { free(b); b = NULL; }
    fclose(f);
    if (b) *n = (size_t)sz;
    return b;
}

/* Waits up to 50 ms for s to be readable. 1 readable, 0 timeout. */
static int readable(SOCKET s)
{
    fd_set fds;
    FD_ZERO(&fds);
    FD_SET(s, &fds);
    struct timeval tv = { 0, 50000 };
    return select(0, &fds, NULL, NULL, &tv) > 0;
}

/* Reads the request head and body. 0 ok, -1 failed or stopped. */
static int read_request(HttpLoop *h, SOCKET c)
{
    char head[4096];
    size_t have = 0;
    char *end = NULL;
    while (!end) {
        if (h->stop) return -1;
        if (!readable(c)) continue;
        if (have >= sizeof(head) - 1) return -1;
        int k = recv(c, head + have, (int)(sizeof(head) - 1 - have), 0);
        if (k <= 0) return -1;
        have += (size_t)k;
        head[have] = '\0';
        end = strstr(head, "\r\n\r\n");
    }
    size_t head_len = (size_t)(end - head) + 4;
    long cl = 0;
    for (const char *p = head; p < end; p++) {
        if (_strnicmp(p, "Content-Length:", 15) == 0) { cl = atol(p + 15); break; }
        const char *nl = strstr(p, "\r\n");
        if (!nl) break;
        p = nl + 1;
    }
    if (cl < 0 || cl > (4L << 20)) return -1;
    unsigned char *body = (unsigned char *)malloc((size_t)cl + 1);
    if (!body) return -1;
    size_t got = have - head_len;
    if (got > (size_t)cl) got = (size_t)cl;
    memcpy(body, head + head_len, got);
    while (got < (size_t)cl) {
        if (h->stop) { free(body); return -1; }
        if (!readable(c)) continue;
        int k = recv(c, (char *)body + got, (int)((size_t)cl - got), 0);
        if (k <= 0) { free(body); return -1; }
        got += (size_t)k;
    }
    EnterCriticalSection(&h->lock);
    memcpy(h->head, head, head_len);
    h->head[head_len] = '\0';
    free(h->body);
    h->body = body;
    h->body_len = (size_t)cl;
    h->body[cl] = '\0';
    LeaveCriticalSection(&h->lock);
    InterlockedIncrement(&h->requests);
    return 0;
}

/* The HLS_CHAT modes: a chunked text/event-stream, one event to a chunk. */
static void send_chat(HttpLoop *h, SOCKET s)
{
    static const char *const events[3] = { HL_CHAT_A, HL_CHAT_B, HL_CHAT_DONE };
    const int slow = h->mode == HLS_CHAT_SLOW;
    for (int i = 0; slow && i < 30 && !h->stop; i++) Sleep(50);
    if (send_head(s, "200 OK", "text/event-stream", "Cache-Control: no-cache\r\n", -1) != 0) return;
    for (int i = 0; i < 3; i++) {
        if (send_chunk(s, events[i], strlen(events[i])) != 0) return;
        if (h->mode == HLS_CHAT_CUT) {
            (void)send_chunk(s, events[1], strlen(events[1]) / 2);
            return;                             /* no final chunk */
        }
        if (h->mode == HLS_CHAT_STALL) {
            while (!h->stop) Sleep(20);
            return;
        }
        for (int k = 0; k < (slow ? 12 : 1) && !h->stop; k++) Sleep(slow ? 50 : 30);
    }
    send_all(s, "0\r\n\r\n", 5);
}

static void answer(HttpLoop *h, SOCKET c)
{
    size_t n = 0;
    switch (h->mode) {
    case HLS_WAV:
    case HLS_WAV_BADRATE:
    case HLS_WAV_TWICE: {
        unsigned char *w = hl_wav_build(&h->audio, h->mode == HLS_WAV_BADRATE ? 22050 : 24000, &n);
        if (w) { send_wavs(c, w, n, h->mode == HLS_WAV_TWICE ? 2 : 1, "audio/wav"); free(w); }
        break;
    }
    case HLS_PCM16: {
        HlAudio a = h->audio;
        a.channels = 1;
        a.float32 = 0;
        unsigned char *w = hl_wav_build(&a, 24000, &n);
        if (w) { send_wavs(c, w + HL_WAV_HDR_LEN, n - HL_WAV_HDR_LEN, 1, "application/octet-stream"); free(w); }
        break;
    }
    case HLS_EMPTY:
        send_head(c, "200 OK", "audio/wav", "", 0);
        break;
    case HLS_SSE:
    case HLS_SSE_ERROR: {
        const char *path = h->mode == HLS_SSE_ERROR ? HL_SSE_ERRFILE
                         : (h->sse_path[0] ? h->sse_path : HL_SSE_DEFAULT);
        unsigned char *b = read_file(path, &n);
        if (b) { send_sse(c, b, n); free(b); }
        else send_status_body(c, "500 Internal Server Error", "{\"error\":\"fixture missing\"}");
        break;
    }
    case HLS_JSON_THEN_500:
        if (h->requests > 1) { send_status_body(c, "500 Internal Server Error", "{\"error\":\"later\"}"); break; }
        /* fall through */
    case HLS_JSON: {
        unsigned char *b = h->sse_path[0] ? read_file(h->sse_path, &n) : NULL;
        if (b) { send_wavs(c, b, n, 1, "application/json"); free(b); }
        else send_status_body(c, "500 Internal Server Error", "{\"error\":\"fixture missing\"}");
        break;
    }
    case HLS_SSE_DONE_ONLY: {
        static const char done[] =
            "event: speech.audio.done\n"
            "data: {\"type\": \"speech.audio.done\", \"usage\": {\"prompt_tokens\": 1, "
            "\"total_tokens\": 1, \"completion_tokens\": 0}}\n\n";
        send_sse(c, (const unsigned char *)done, sizeof(done) - 1);
        break;
    }
    case HLS_WAV_ENDLESS: {
        HlAudio a;
        memset(&a, 0, sizeof(a));
        a.seconds = 0.01;
        unsigned char *w = hl_wav_build(&a, 24000, &n);
        if (!w) break;
        if (send_head(c, "200 OK", "audio/wav", "", -1) == 0 && send_chunk(c, w, n) == 0)
            send_endless(h, c);
        free(w);
        break;
    }
    case HLS_SSE_KEEPALIVE:
        /* Slow and audio-free: only a wall-clock cap can end it (an unthrottled audio stream
         * trips the frame cap first and queues minutes of audio). */
        if (send_head(c, "200 OK", "text/event-stream", "", -1) == 0) {
            while (!h->stop) {
                if (send_chunk(c, ": keep-alive\n\n", 14) != 0) break;
                Sleep(50);
            }
        }
        break;
    case HLS_NOTWAV: {
        static const char id3[] = "ID3\4\0\0\0\0\0\0 this is an mp3, not a WAV stream";
        if (send_head(c, "200 OK", "audio/mpeg", "", (long)sizeof(id3) - 1) == 0)
            send_all(c, id3, sizeof(id3) - 1);
        break;
    }
    case HLS_500_ENDLESS:
        if (send_head(c, "500 Internal Server Error", "text/plain", "", -1) == 0) send_endless(h, c);
        break;
    case HLS_401: send_status_body(c, "401 Unauthorized", "{\"error\":\"invalid key\"}"); break;
    case HLS_404: send_status_body(c, "404 Not Found", "{\"error\":\"no such model\"}"); break;
    case HLS_422: send_status_body(c, "422 Unprocessable Entity", "{\"error\":\"unknown field\"}"); break;
    case HLS_429: send_status_body(c, "429 Too Many Requests", "{\"error\":\"slow down\"}"); break;
    case HLS_302:
    case HLS_307:
    case HLS_308: {
        char loc[300];
        if (h->location[0])
            snprintf(loc, sizeof(loc), "Location: %s\r\n", h->location);
        else
            snprintf(loc, sizeof(loc), "Location: http://127.0.0.1:%d/elsewhere\r\n", h->port);
        send_head(c, h->mode == HLS_302 ? "302 Found"
                     : h->mode == HLS_307 ? "307 Temporary Redirect" : "308 Permanent Redirect",
                  "text/plain", loc, 0);
        break;
    }
    case HLS_CHAT:
    case HLS_CHAT_CUT:
    case HLS_CHAT_STALL:
    case HLS_CHAT_SLOW:
        send_chat(h, c);
        break;
    case HLS_ERRBODY: {
        const size_t len = h->err_body ? strlen(h->err_body) : 0;
        const size_t piece = h->err_piece ? h->err_piece : len;
        if (send_head(c, "400 Bad Request", "application/json", "", -1) != 0) break;
        for (size_t off = 0; off < len; off += piece) {
            const size_t k = len - off < piece ? len - off : piece;
            if (send_chunk(c, h->err_body + off, k) != 0) return;
            Sleep(3);                           /* a separate segment, a separate read */
        }
        send_all(c, "0\r\n\r\n", 5);
        break;
    }
    case HLS_HANG:
        while (!h->stop) Sleep(20);
        break;
    default:
        break;
    }
}

static DWORD WINAPI loop_thread(LPVOID p)
{
    HttpLoop *h = (HttpLoop *)p;
    while (!h->stop) {
        if (!readable(h->ls)) continue;
        SOCKET c = accept(h->ls, NULL, NULL);
        if (c == INVALID_SOCKET) continue;
        if (read_request(h, c) == 0) answer(h, c);
        shutdown(c, SD_SEND);
        closesocket(c);
    }
    return 0;
}

HttpLoop *hl_start(int mode, const HlAudio *a)
{
    return hl_start_on(mode, a, "127.0.0.1");
}

HttpLoop *hl_start_on(int mode, const HlAudio *a, const char *ip)
{
    WSADATA wd;
    if (WSAStartup(MAKEWORD(2, 2), &wd) != 0) return NULL;
    HttpLoop *h = (HttpLoop *)calloc(1, sizeof(*h));
    if (!h) { WSACleanup(); return NULL; }
    h->mode = mode;
    if (a) {
        h->audio = *a;
        h->audio.sse_file = NULL;
        if (a->sse_file) snprintf(h->sse_path, sizeof(h->sse_path), "%s", a->sse_file);
    }
    InitializeCriticalSection(&h->lock);
    h->ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = inet_addr(ip);
    int salen = (int)sizeof(sa);
    if (h->ls == INVALID_SOCKET || bind(h->ls, (struct sockaddr *)&sa, sizeof(sa)) != 0 ||
        listen(h->ls, 4) != 0 || getsockname(h->ls, (struct sockaddr *)&sa, &salen) != 0) {
        if (h->ls != INVALID_SOCKET) closesocket(h->ls);
        DeleteCriticalSection(&h->lock);
        free(h);
        WSACleanup();
        return NULL;
    }
    h->port = ntohs(sa.sin_port);
    h->thread = CreateThread(NULL, 0, loop_thread, h, 0, NULL);
    if (!h->thread) {
        closesocket(h->ls);
        DeleteCriticalSection(&h->lock);
        free(h);
        WSACleanup();
        return NULL;
    }
    return h;
}

int hl_port(HttpLoop *h) { return h ? h->port : 0; }

void hl_set_body(HttpLoop *h, const char *body, size_t piece)
{
    if (!h) return;
    h->err_body = body;
    h->err_piece = piece;
}

void hl_set_location(HttpLoop *h, const char *url)
{
    if (h) snprintf(h->location, sizeof(h->location), "%s", url);
}

void hl_stop(HttpLoop *h)
{
    if (!h) return;
    InterlockedExchange(&h->stop, 1);
    if (WaitForSingleObject(h->thread, 5000) != WAIT_OBJECT_0) {
        /* A server thread that will not stop would hang the whole run: say so, and end it. */
        printf("[FAIL] http_loopback: the server thread did not stop within 5 s\n");
        fflush(stdout);
        ExitProcess(1);
    }
    CloseHandle(h->thread);
    closesocket(h->ls);
    free(h->body);
    DeleteCriticalSection(&h->lock);
    free(h);
    WSACleanup();
}

const char *hl_request_head(HttpLoop *h) { return h ? h->head : ""; }

const char *hl_request_body(HttpLoop *h, size_t *len)
{
    if (len) *len = h ? h->body_len : 0;
    return h && h->body ? (const char *)h->body : "";
}

unsigned long long hl_bytes_sent(HttpLoop *h) { return h ? (unsigned long long)h->endless_sent : 0; }

int hl_requests(HttpLoop *h) { return h ? (int)h->requests : 0; }

#endif /* _WIN32 */
