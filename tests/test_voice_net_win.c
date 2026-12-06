/* tests/test_voice_net_win.c -- the one voice network opener. Built only by
 * `make wintest`. */

#ifdef _WIN32

#include <winsock2.h>
#include <windows.h>
#include <string.h>
#include "test_framework.h"
#include "voice_net_win.h"
#include "voice_gate.h"
#include "ai_gate.h"
#include "ai_http.h"
#include "ai_netcancel.h"
#include "http_loopback_win.h"
#include <stdio.h>
#include <stdlib.h>

int test_voice_net_counts(void)
{
    TEST_BEGIN();
    voice_net_test_reset_count();
    /* gate off: no session, no count */
    ai_gate_set_enabled(0);
    voice_gate_set_enabled(0);
    SetLastError(0);
    HINTERNET h = voice_net_open(VNK_STT_UPLOAD);
    ASSERT_TRUE(h == NULL);
    ASSERT_EQ((int)GetLastError(), (int)ERROR_ACCESS_DENIED);
    ASSERT_TRUE(voice_winhttp_open() == NULL);
    ASSERT_EQ((int)voice_net_open_count(), 0);
    /* voice on but the assistant off: still closed (voice needs the AI gate) */
    voice_gate_set_enabled(1);
    ASSERT_TRUE(voice_net_open(VNK_LIVE_WS) == NULL);
    ASSERT_EQ((int)voice_net_open_count(), 0);
    /* both on: two opens, two counts */
    ai_gate_set_enabled(1);
    HINTERNET a = voice_net_open(VNK_STT_UPLOAD);
    HINTERNET b = voice_net_open(VNK_LIVE_WS);
    ASSERT_TRUE(a != NULL);
    ASSERT_TRUE(b != NULL);
    ASSERT_EQ((int)voice_net_open_count(), 2);
    if (a) WinHttpCloseHandle(a);
    if (b) WinHttpCloseHandle(b);
    /* the chat path never counts as a voice open */
    AiHttpResponse resp;
    (void)ai_http_post("http://127.0.0.1:1/", NULL, "{}", 2, &resp, NULL);
    ai_http_response_free(&resp);
    ASSERT_EQ((int)voice_net_open_count(), 2);
    voice_net_test_reset_count();
    ASSERT_EQ((int)voice_net_open_count(), 0);
    voice_gate_set_enabled(0);
    ai_gate_set_enabled(0);
    TEST_END();
}

/* VNK_LIST is a voice opener like the others: counted, refused with voice or the AI assistant off. */
int test_voice_net_list_kind(void)
{
    TEST_BEGIN();
    voice_net_test_reset_count();
    ai_gate_set_enabled(1);
    voice_gate_set_enabled(0);
    SetLastError(0);
    ASSERT_TRUE(voice_net_open(VNK_LIST) == NULL);
    ASSERT_EQ((int)GetLastError(), (int)ERROR_ACCESS_DENIED);
    voice_gate_set_enabled(1);
    ai_gate_set_enabled(0);
    ASSERT_TRUE(voice_net_open(VNK_LIST) == NULL);
    ASSERT_EQ((int)voice_net_open_count(), 0);
    ai_gate_set_enabled(1);
    HINTERNET s = voice_net_open(VNK_LIST);
    ASSERT_TRUE(s != NULL);
    ASSERT_EQ((int)voice_net_open_count(), 1);
    if (s) WinHttpCloseHandle(s);
    voice_net_test_reset_count();
    voice_gate_set_enabled(0);
    ai_gate_set_enabled(0);
    TEST_END();
}

/* ---- ai_http_post_stream_ex: the streaming POST on a voice session ---- */

typedef struct { unsigned char *p; size_t n, cap; int calls; } Sink;

static int sink_cb(const char *d, size_t n, void *u)
{
    Sink *s = (Sink *)u;
    if (s->n + n > s->cap) {
        size_t cap = (s->n + n) * 2;
        unsigned char *np = (unsigned char *)realloc(s->p, cap);
        if (!np) return 1;                      /* abort the stream */
        s->p = np;
        s->cap = cap;
    }
    memcpy(s->p + s->n, d, n);
    s->n += n;
    s->calls++;
    return 0;
}

static void sink_free(Sink *s) { free(s->p); memset(s, 0, sizeof(*s)); }

static int running_under_wine_tts(void)
{
    HMODULE nt = GetModuleHandleA("ntdll.dll");
    return nt && GetProcAddress(nt, "wine_get_version") != NULL;
}

static void tts_gates(int on)
{
    ai_gate_set_enabled(on);
    voice_gate_set_enabled(on);
}

/* One request through voice_net_open(VNK_TTS) against `port`. Returns the call's rc. */
static int tts_post(int port, Sink *sink, int *status, char *err, size_t errn, AiNetCancel *nc)
{
    char url[64];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/v1/audio/speech", port);
    static const char *hdrs[] = { "Authorization: Bearer test-key-0000", NULL };
    static const char body[] = "{\"input\":\"hi\"}";
    HINTERNET s = voice_net_open(VNK_TTS);
    if (!s) { snprintf(err, errn, "no session"); return -2; }
    int rc = ai_http_post_stream_ex(s, url, hdrs, body, sizeof(body) - 1, 5000, sink_cb, sink,
                                    status, err, errn, nc);
    WinHttpCloseHandle(s);
    return rc;
}

int test_ai_stream_ex_wav_bytes(void)
{
    TEST_BEGIN();
    tts_gates(1);
    voice_net_test_reset_count();
    HlAudio a = { 1, 0, 0.5, NULL };
    HttpLoop *h = hl_start(HLS_WAV, &a);
    ASSERT_NOT_NULL(h);
    if (h) {
        Sink sk;
        memset(&sk, 0, sizeof(sk));
        int status = 0;
        char err[256];
        int rc = tts_post(hl_port(h), &sk, &status, err, sizeof(err), NULL);
        ASSERT_EQ(rc, 0);
        ASSERT_EQ(status, 200);
        size_t wn = 0;
        unsigned char *w = hl_wav_build(&a, 24000, &wn);
        ASSERT_NOT_NULL(w);
        ASSERT_EQ((int)sk.n, (int)wn);
        ASSERT_TRUE(w && sk.n == wn && memcmp(sk.p, w, wn) == 0);
        ASSERT_TRUE(sk.calls > 1);                      /* it arrived across callbacks */
        ASSERT_TRUE(sk.n > 64 && memcmp(sk.p + 36, "LIST", 4) == 0);
        ASSERT_EQ((int)voice_net_open_count(), 1);
        ASSERT_EQ(hl_requests(h), 1);
        ASSERT_TRUE(strstr(hl_request_head(h), "Authorization: Bearer test-key-0000") != NULL);
        ASSERT_TRUE(strstr(hl_request_head(h), "POST /v1/audio/speech") != NULL);
        size_t bn = 0;
        (void)hl_request_body(h, &bn);
        ASSERT_EQ((int)bn, 14);
        free(w);
        sink_free(&sk);
        hl_stop(h);
    }
    tts_gates(0);
    TEST_END();
}

int test_ai_stream_ex_sse(void)
{
    TEST_BEGIN();
    tts_gates(1);
    voice_net_test_reset_count();
    HttpLoop *h = hl_start(HLS_SSE, NULL);
    ASSERT_NOT_NULL(h);
    if (h) {
        Sink sk;
        memset(&sk, 0, sizeof(sk));
        int status = 0;
        char err[256];
        int rc = tts_post(hl_port(h), &sk, &status, err, sizeof(err), NULL);
        ASSERT_EQ(rc, 0);
        ASSERT_EQ(status, 200);
        FILE *f = fopen("tests/fixtures/voice_tts/provisional_mistral_wav.sse", "rb");
        ASSERT_NOT_NULL(f);
        if (f) {
            fseek(f, 0, SEEK_END);
            long fn = ftell(f);
            fseek(f, 0, SEEK_SET);
            unsigned char *fb = (unsigned char *)malloc((size_t)fn);
            ASSERT_TRUE(fb && fread(fb, 1, (size_t)fn, f) == (size_t)fn);
            ASSERT_EQ((int)sk.n, (int)fn);
            ASSERT_TRUE(fb && sk.n == (size_t)fn && memcmp(sk.p, fb, sk.n) == 0);
            free(fb);
            fclose(f);
        }
        ASSERT_EQ((int)voice_net_open_count(), 1);
        sink_free(&sk);
        hl_stop(h);
    }
    tts_gates(0);
    TEST_END();
}

int test_ai_stream_ex_statuses(void)
{
    TEST_BEGIN();
    tts_gates(1);
    static const struct { int mode, status; const char *needle; } c[4] = {
        { HLS_401, 401, "invalid key" }, { HLS_404, 404, "no such model" },
        { HLS_422, 422, "unknown field" }, { HLS_429, 429, "slow down" } };
    for (int i = 0; i < 4; i++) {
        voice_net_test_reset_count();
        HttpLoop *h = hl_start(c[i].mode, NULL);
        ASSERT_NOT_NULL(h);
        if (!h) continue;
        Sink sk;
        memset(&sk, 0, sizeof(sk));
        int status = 0;
        char err[512];
        int rc = tts_post(hl_port(h), &sk, &status, err, sizeof(err), NULL);
        ASSERT_EQ(rc, -1);
        ASSERT_EQ(status, c[i].status);
        ASSERT_TRUE(strstr(err, c[i].needle) != NULL);
        ASSERT_EQ((int)sk.n, 0);                         /* the body is the error, not audio */
        ASSERT_EQ((int)voice_net_open_count(), 1);
        sink_free(&sk);
        hl_stop(h);
    }
    tts_gates(0);
    TEST_END();
}

int test_ai_stream_ex_no_redirect(void)
{
    TEST_BEGIN();
    tts_gates(1);
    voice_net_test_reset_count();
    HttpLoop *h = hl_start(HLS_302, NULL);
    ASSERT_NOT_NULL(h);
    if (h) {
        Sink sk;
        memset(&sk, 0, sizeof(sk));
        int status = 0;
        char err[256];
        int rc = tts_post(hl_port(h), &sk, &status, err, sizeof(err), NULL);
        ASSERT_EQ(rc, -1);
        ASSERT_EQ(status, 302);
        Sleep(100);                                      /* a follow-up request would be in by now */
        ASSERT_EQ(hl_requests(h), 1);
        ASSERT_EQ((int)voice_net_open_count(), 1);
        sink_free(&sk);
        hl_stop(h);
    }
    tts_gates(0);
    TEST_END();
}

typedef struct {
    int port, rc, status;
    char err[256];
    Sink sk;
    AiNetCancel nc;
    volatile LONG started, done;
} HangArg;

static DWORD WINAPI hang_thread(LPVOID p)
{
    HangArg *a = (HangArg *)p;
    InterlockedExchange(&a->started, 1);
    a->rc = tts_post(a->port, &a->sk, &a->status, a->err, sizeof(a->err), &a->nc);
    InterlockedExchange(&a->done, 1);
    return 0;
}

int test_ai_stream_ex_cancel_hang(void)
{
    TEST_BEGIN();
    tts_gates(1);
    HttpLoop *h = hl_start(HLS_HANG, NULL);
    ASSERT_NOT_NULL(h);
    static HangArg a;
    memset(&a, 0, sizeof(a));
    ai_nc_init(&a.nc);
    int skipped = 0;
    if (h) {
        a.port = hl_port(h);
        HANDLE t = CreateThread(NULL, 0, hang_thread, &a, 0, NULL);
        ASSERT_NOT_NULL(t);
        for (int i = 0; i < 200 && !a.started; i++) Sleep(10);
        for (int i = 0; i < 300 && hl_requests(h) == 0 && !a.done; i++) Sleep(10);  /* request in: it blocks */
        Sleep(200);
        DWORD f0 = GetTickCount();
        ai_nc_fire(&a.nc);
        while (!a.done && GetTickCount() - f0 < 2000) Sleep(10);
        if (!a.done && running_under_wine_tts()) {
            skipped = 1;
        } else {
            ASSERT_EQ((int)a.done, 1);
            ASSERT_EQ(a.rc, -1);
            ASSERT_STR_EQ(a.err, "cancelled");
        }
        hl_stop(h);                  /* closes the server side, which frees a Wine-blocked call */
        if (t) {
            DWORD w = WaitForSingleObject(t, 10000);
            ASSERT_EQ((int)w, (int)WAIT_OBJECT_0);
            if (w != WAIT_OBJECT_0) TerminateThread(t, 1);
            CloseHandle(t);
        }
    }
    sink_free(&a.sk);
    tts_gates(0);
    if (skipped) TEST_SKIP("Wine does not abort a synchronous WinHTTP call");
    TEST_END();
}

int test_ai_stream_ex_null_session(void)
{
    TEST_BEGIN();
    Sink sk;
    memset(&sk, 0, sizeof(sk));
    int status = 99;
    char err[128];
    int rc = ai_http_post_stream_ex(NULL, "http://127.0.0.1:1/", NULL, "{}", 2, 1000,
                                    sink_cb, &sk, &status, err, sizeof(err), NULL);
    ASSERT_EQ(rc, -1);
    ASSERT_EQ(status, 0);
    ASSERT_STR_EQ(err, "No session");
    ASSERT_EQ((int)sk.n, 0);
    sink_free(&sk);
    TEST_END();
}

int test_ai_stream_ex_policy_refused(void)
{
    TEST_BEGIN();
    tts_gates(1);
    voice_net_test_reset_count();
    HttpLoop *h = hl_start(HLS_WAV, NULL);
    ASSERT_NOT_NULL(h);
    if (h) {
        Sink sk;
        memset(&sk, 0, sizeof(sk));
        int status = 0;
        char err[256];
        ai_http_test_fail_redirect_policy(1);
        int rc = tts_post(hl_port(h), &sk, &status, err, sizeof(err), NULL);
        ai_http_test_fail_redirect_policy(0);
        ASSERT_EQ(rc, -1);
        ASSERT_TRUE(strstr(err, "WinHTTP redirect policy refused") != NULL);
        ASSERT_EQ(status, 0);
        ASSERT_EQ((int)sk.n, 0);
        Sleep(100);
        ASSERT_EQ(hl_requests(h), 0);                    /* nothing was sent */
        ASSERT_EQ((int)voice_net_open_count(), 1);
        sink_free(&sk);
        hl_stop(h);
    }
    tts_gates(0);
    TEST_END();
}

int test_ai_stream_ex_bad_recv_timeout(void)
{
    TEST_BEGIN();
    tts_gates(1);
    HttpLoop *h = hl_start(HLS_WAV, NULL);
    ASSERT_NOT_NULL(h);
    if (h) {
        char url[64];
        snprintf(url, sizeof(url), "http://127.0.0.1:%d/v1/audio/speech", hl_port(h));
        static const int bad[2] = { 0, -5 };
        for (int i = 0; i < 2; i++) {
            Sink sk;
            memset(&sk, 0, sizeof(sk));
            int status = 0;
            char err[256];
            HINTERNET s = voice_net_open(VNK_TTS);
            ASSERT_TRUE(s != NULL);
            if (!s) continue;
            int rc = ai_http_post_stream_ex(s, url, NULL, "{}", 2, bad[i], sink_cb, &sk,
                                            &status, err, sizeof(err), NULL);
            WinHttpCloseHandle(s);
            ASSERT_EQ(rc, -1);
            ASSERT_TRUE(err[0] != '\0');
            ASSERT_EQ((int)sk.n, 0);
            sink_free(&sk);
        }
        Sleep(100);
        ASSERT_EQ(hl_requests(h), 0);
        hl_stop(h);
    }
    tts_gates(0);
    TEST_END();
}

int test_ai_stream_ex_session_kept(void)
{
    TEST_BEGIN();
    tts_gates(1);
    voice_net_test_reset_count();
    HlAudio a = { 1, 0, 0.1, NULL };
    HttpLoop *h = hl_start(HLS_WAV, &a);
    ASSERT_NOT_NULL(h);
    HINTERNET s = voice_net_open(VNK_TTS);
    ASSERT_TRUE(s != NULL);
    if (h && s) {
        char url[64];
        snprintf(url, sizeof(url), "http://127.0.0.1:%d/v1/audio/speech", hl_port(h));
        for (int i = 0; i < 2; i++) {                    /* the same session, twice */
            Sink sk;
            memset(&sk, 0, sizeof(sk));
            int status = 0;
            char err[256];
            int rc = ai_http_post_stream_ex(s, url, NULL, "{}", 2, 5000, sink_cb, &sk,
                                            &status, err, sizeof(err), NULL);
            ASSERT_EQ(rc, 0);
            ASSERT_EQ(status, 200);
            ASSERT_TRUE(sk.n > 64);
            sink_free(&sk);
        }
        ASSERT_EQ(hl_requests(h), 2);
        ASSERT_EQ((int)voice_net_open_count(), 1);
    }
    if (s) WinHttpCloseHandle(s);
    hl_stop(h);
    tts_gates(0);
    TEST_END();
}

/* ---- ai_http_get_ex: the GET on a voice session (the list calls) ---- */

#define FIX_LIST_OPENAI "tests/fixtures/voice_tts/provisional_list_openai_models.json"
#define FIX_LIST_AZURE  "tests/fixtures/voice_tts/provisional_list_azure_voices.json"

static char *get_slurp(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = (char *)malloc((size_t)n + 1);
    if (b && fread(b, 1, (size_t)n, f) != (size_t)n) { free(b); b = NULL; }
    fclose(f);
    if (b) { b[n] = '\0'; *len = (size_t)n; }
    return b;
}

/* One GET through voice_net_open(VNK_TTS) against `port`. Returns the call's rc. */
static int get_ex(int port, size_t max_body, AiHttpResponse *resp, AiNetCancel *nc)
{
    char url[64];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/v1/models", port);
    static const char *hdrs[] = { "Authorization: Bearer test-key-0000", NULL };
    HINTERNET s = voice_net_open(VNK_TTS);
    if (!s) {
        memset(resp, 0, sizeof(*resp));
        snprintf(resp->error, sizeof(resp->error), "no session");
        return -2;
    }
    int rc = ai_http_get_ex(s, url, hdrs, max_body, 5000, resp, nc);
    WinHttpCloseHandle(s);
    return rc;
}

int test_ai_get_ex_reads_body(void)
{
    TEST_BEGIN();
    tts_gates(1);
    voice_net_test_reset_count();
    size_t fn = 0;
    char *fix = get_slurp(FIX_LIST_OPENAI, &fn);
    ASSERT_NOT_NULL(fix);
    HlAudio a;
    memset(&a, 0, sizeof(a));
    a.sse_file = FIX_LIST_OPENAI;
    HttpLoop *h = hl_start(HLS_JSON, &a);
    ASSERT_NOT_NULL(h);
    if (h && fix) {
        AiHttpResponse resp;
        int rc = get_ex(hl_port(h), 0, &resp, NULL);
        ASSERT_EQ(rc, 0);
        ASSERT_EQ(resp.status_code, 200);
        ASSERT_EQ((long)resp.body_len, (long)fn);
        ASSERT_TRUE(resp.body != NULL && resp.body_len == fn && memcmp(resp.body, fix, fn) == 0);
        ASSERT_TRUE(resp.body && resp.body[fn] == '\0');
        const char *head = hl_request_head(h);
        ASSERT_TRUE(strncmp(head, "GET /v1/models ", 15) == 0);
        ASSERT_TRUE(strstr(head, "Authorization: Bearer test-key-0000") != NULL);
        ASSERT_EQ((int)voice_net_open_count(), 1);
        ASSERT_EQ(hl_requests(h), 1);
        ai_http_response_free(&resp);
        /* a cap that is exactly the body fits; one byte less does not */
        rc = get_ex(hl_port(h), fn, &resp, NULL);
        ASSERT_EQ(rc, 0);
        ASSERT_EQ((long)resp.body_len, (long)fn);
        ai_http_response_free(&resp);
        rc = get_ex(hl_port(h), fn - 1, &resp, NULL);
        ASSERT_EQ(rc, -1);
        ASSERT_STR_EQ(resp.error, "Reply too large");
        ai_http_response_free(&resp);
    }
    if (h) hl_stop(h);
    free(fix);
    tts_gates(0);
    TEST_END();
}

int test_ai_get_ex_no_redirect(void)
{
    TEST_BEGIN();
    tts_gates(1);
    voice_net_test_reset_count();
    HttpLoop *h = hl_start(HLS_302, NULL);
    ASSERT_NOT_NULL(h);
    if (h) {
        AiHttpResponse resp;
        int rc = get_ex(hl_port(h), 0, &resp, NULL);
        ASSERT_EQ(rc, -1);
        ASSERT_EQ(resp.status_code, 302);
        ASSERT_STR_EQ(resp.error, "Redirect refused (HTTP 302)");
        ASSERT_NULL(resp.body);
        Sleep(100);                                      /* a followed redirect would be in by now */
        ASSERT_EQ(hl_requests(h), 1);
        ai_http_response_free(&resp);
        hl_stop(h);
    }
    tts_gates(0);
    TEST_END();
}

int test_ai_get_ex_policy_refused(void)
{
    TEST_BEGIN();
    tts_gates(1);
    voice_net_test_reset_count();
    HlAudio a;
    memset(&a, 0, sizeof(a));
    a.sse_file = FIX_LIST_OPENAI;
    HttpLoop *h = hl_start(HLS_JSON, &a);
    ASSERT_NOT_NULL(h);
    if (h) {
        AiHttpResponse resp;
        ai_http_test_fail_redirect_policy(1);
        int rc = get_ex(hl_port(h), 0, &resp, NULL);
        ai_http_test_fail_redirect_policy(0);
        ASSERT_EQ(rc, -1);
        ASSERT_TRUE(strstr(resp.error, "WinHTTP redirect policy refused") != NULL);
        ASSERT_EQ(resp.status_code, 0);
        ASSERT_NULL(resp.body);
        Sleep(100);
        ASSERT_EQ(hl_requests(h), 0);                    /* nothing was sent */
        ai_http_response_free(&resp);
        hl_stop(h);
    }
    tts_gates(0);
    TEST_END();
}

int test_ai_get_ex_body_cap(void)
{
    TEST_BEGIN();
    tts_gates(1);
    voice_net_test_reset_count();
    HlAudio a;
    memset(&a, 0, sizeof(a));
    a.sse_file = FIX_LIST_AZURE;
    HttpLoop *h = hl_start(HLS_JSON, &a);
    ASSERT_NOT_NULL(h);
    if (h) {
        AiHttpResponse resp;
        int rc = get_ex(hl_port(h), 4096, &resp, NULL);
        ASSERT_EQ(rc, -1);
        ASSERT_EQ(resp.status_code, 200);                /* the status stays: the reply was read to its cap */
        ASSERT_STR_EQ(resp.error, "Reply too large");
        ASSERT_NULL(resp.body);
        ai_http_response_free(&resp);
        hl_stop(h);
    }
    tts_gates(0);
    TEST_END();
}

/* The POST variant (MiniMax's get_voice) has the same cap: a reply over it is refused in transport. */
int test_ai_post_ct_max_body_cap(void)
{
    TEST_BEGIN();
    tts_gates(1);
    voice_net_test_reset_count();
    HlAudio a;
    memset(&a, 0, sizeof(a));
    a.sse_file = FIX_LIST_AZURE;
    HttpLoop *h = hl_start(HLS_JSON, &a);
    ASSERT_NOT_NULL(h);
    if (h) {
        char url[64];
        snprintf(url, sizeof(url), "http://127.0.0.1:%d/v1/get_voice", hl_port(h));
        static const char *hdrs[] = { "Authorization: Bearer test-key-0000", NULL };
        static const char body[] = "{\"voice_type\":\"all\"}";
        HINTERNET s = voice_net_open(VNK_LIST);
        ASSERT_TRUE(s != NULL);
        if (s) {
            AiHttpResponse resp;
            int rc = ai_http_post_ct_max(s, url, hdrs, "application/json", body, strlen(body),
                                         5000, 5000, 4096, &resp, NULL);
            ASSERT_EQ(rc, -1);
            ASSERT_EQ(resp.status_code, 200);
            ASSERT_STR_EQ(resp.error, "Reply too large");
            ASSERT_NULL(resp.body);
            ai_http_response_free(&resp);
            rc = ai_http_post_ct_max(s, url, hdrs, "application/json", body, strlen(body),
                                     5000, 5000, 0, &resp, NULL);
            ASSERT_EQ(rc, 0);
            ASSERT_TRUE(resp.body_len > 4096);
            ai_http_response_free(&resp);
            WinHttpCloseHandle(s);
        }
        hl_stop(h);
    }
    tts_gates(0);
    TEST_END();
}

int test_ai_get_ex_no_session(void)
{
    TEST_BEGIN();
    AiHttpResponse resp;
    memset(&resp, 0x5a, sizeof(resp));
    int rc = ai_http_get_ex(NULL, "http://127.0.0.1:1/", NULL, 0, 1000, &resp, NULL);
    ASSERT_EQ(rc, -1);
    ASSERT_EQ(resp.status_code, 0);
    ASSERT_STR_EQ(resp.error, "No session");
    ASSERT_NULL(resp.body);
    ASSERT_EQ(ai_http_get_ex(NULL, "http://127.0.0.1:1/", NULL, 0, 1000, NULL, NULL), -1);
    TEST_END();
}

/* The speech-to-text upload (a caller's session through ai_http_post_ct_ex) never follows a
 * redirect: the bearer key would be re-sent to wherever the server points. */
static int stt_upload(int port, AiHttpResponse *resp)
{
    char url[64];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/v1/audio/transcriptions", port);
    static const char *hdrs[] = { "Authorization: Bearer test-key-0000", NULL };
    static const char body[] = "--b\r\nx\r\n--b--\r\n";
    HINTERNET s = voice_net_open(VNK_STT_UPLOAD);
    if (!s) return -2;
    int rc = ai_http_post_ct_ex(s, url, hdrs, "multipart/form-data; boundary=b", body,
                                sizeof(body) - 1, 5000, 5000, resp, NULL);
    WinHttpCloseHandle(s);
    return rc;
}

int test_stt_upload_no_redirect(void)
{
    TEST_BEGIN();
    tts_gates(1);
    HttpLoop *h = hl_start(HLS_307, NULL);
    ASSERT_NOT_NULL(h);
    if (h) {
        AiHttpResponse resp;
        int rc = stt_upload(hl_port(h), &resp);
        ASSERT_EQ(rc, -1);
        ASSERT_EQ(resp.status_code, 307);
        ASSERT_TRUE(resp.error[0] != '\0');             /* it says so: never an empty error */
        ASSERT_TRUE(strstr(resp.error, "307") != NULL);
        Sleep(100);                                      /* a re-sent request would be in by now */
        ASSERT_EQ(hl_requests(h), 1);
        ai_http_response_free(&resp);
        hl_stop(h);
    }
    tts_gates(0);
    TEST_END();
}

int test_stt_upload_policy_refused(void)
{
    TEST_BEGIN();
    tts_gates(1);
    HttpLoop *h = hl_start(HLS_WAV, NULL);
    ASSERT_NOT_NULL(h);
    if (h) {
        AiHttpResponse resp;
        ai_http_test_fail_redirect_policy(1);
        int rc = stt_upload(hl_port(h), &resp);
        ai_http_test_fail_redirect_policy(0);
        ASSERT_EQ(rc, -1);
        ASSERT_TRUE(strstr(resp.error, "redirect policy refused") != NULL);
        ASSERT_EQ(hl_requests(h), 0);                    /* failed closed: nothing was sent */
        ai_http_response_free(&resp);
        hl_stop(h);
    }
    tts_gates(0);
    TEST_END();
}

/* The upload still works when nothing redirects, and keeps its key. */
int test_stt_upload_plain_still_works(void)
{
    TEST_BEGIN();
    tts_gates(1);
    HttpLoop *h = hl_start(HLS_401, NULL);
    ASSERT_NOT_NULL(h);
    if (h) {
        AiHttpResponse resp;
        int rc = stt_upload(hl_port(h), &resp);
        ASSERT_EQ(rc, 0);                                /* an ordinary status stays an ordinary reply */
        ASSERT_EQ(resp.status_code, 401);
        ASSERT_TRUE(strstr(hl_request_head(h), "Authorization: Bearer test-key-0000") != NULL);
        ai_http_response_free(&resp);
        hl_stop(h);
    }
    tts_gates(0);
    TEST_END();
}

#endif /* _WIN32 */
