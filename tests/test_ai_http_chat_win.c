/* tests/test_ai_http_chat_win.c -- the AI chat's own requests (ai_http_post_stream,
 * ai_http_post, ai_http_post_ct) against the loopback server. Built only by `make wintest`. */
#ifdef _WIN32

#include <windows.h>
#include <winhttp.h>
#include <stdio.h>
#include <string.h>

#include "ai_http.h"
#include "ai_gate.h"
#include "ai_prompt.h"
#include "ai_stream_end.h"
#include "ai_tools.h"
#include "run_command.h"
#include "test_framework.h"
#include "http_loopback_win.h"

/* Not a key: the text a test looks for at the server a redirect points at. */
#define TAH_KEY "test-key-not-real"

static const char *const k_tah_headers[] = {
    "Authorization: Bearer " TAH_KEY,
    "x-api-key: " TAH_KEY,
    NULL
};

static int tah_ignore(const char *data, size_t len, void *userdata)
{
    (void)data; (void)len; (void)userdata;
    return 0;
}

enum { TAH_STREAM, TAH_POST, TAH_POST_CT };
static const char *const k_tah_names[] = { "post_stream", "post", "post_ct" };

/* One request answered with a redirect to another server: the other server must hear
 * nothing, and the caller must get the status and an error that says what to do. */
static int tah_redirect_case(int which, int mode, int code, const char *target_ip)
{
    int ok = 1;
    HttpLoop *origin = hl_start(mode, NULL);
    HttpLoop *target = hl_start_on(HLS_404, NULL, target_ip);
    if (!origin || !target) {
        printf("  %s %d: the loopback servers did not start\n", k_tah_names[which], code);
        hl_stop(origin);
        hl_stop(target);
        return 0;
    }
    char url[128], loc[128], error[512] = "";
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/v1/chat/completions", hl_port(origin));
    snprintf(loc, sizeof(loc), "http://%s:%d/stolen", target_ip, hl_port(target));
    hl_set_location(origin, loc);

    int status = 0, rc;
    if (which == TAH_STREAM) {
        rc = ai_http_post_stream(url, k_tah_headers, "{}", 2, tah_ignore, NULL,
                                 &status, error, sizeof(error), NULL);
    } else {
        AiHttpResponse resp;
        rc = which == TAH_POST
             ? ai_http_post(url, k_tah_headers, "{}", 2, &resp, NULL)
             : ai_http_post_ct(url, k_tah_headers, "application/json", "{}", 2, &resp, NULL);
        status = resp.status_code;
        snprintf(error, sizeof(error), "%s", resp.error);
        ai_http_response_free(&resp);
    }

    if (hl_requests(target) != 0) {
        const char *head = hl_request_head(target);
        printf("  %s %d to %s: LEAK: the redirect target got the request "
               "(Authorization %s, x-api-key %s)\n", k_tah_names[which], code, target_ip,
               strstr(head, "Authorization: Bearer " TAH_KEY) ? "SENT" : "not sent",
               strstr(head, "x-api-key: " TAH_KEY) ? "SENT" : "not sent");
        ok = 0;
    }
    if (rc != -1 || status != code) {
        printf("  %s %d to %s: rc %d status %d, want -1 and %d\n", k_tah_names[which], code,
               target_ip, rc, status, code);
        ok = 0;
    }
    if (!strstr(error, "edirect") || strstr(error, "stolen") || strstr(error, TAH_KEY)) {
        printf("  %s %d to %s: error \"%s\"\n", k_tah_names[which], code, target_ip, error);
        ok = 0;
    }
    hl_stop(origin);
    hl_stop(target);
    return ok;
}

static int tah_redirects(int which)
{
    static const int modes[3] = { HLS_302, HLS_307, HLS_308 };
    static const int codes[3] = { 302, 307, 308 };
    int ok = 1;
    ai_gate_set_enabled(1);
    for (int i = 0; i < 3; i++) {
        /* the same host on another port, then another host */
        ok &= tah_redirect_case(which, modes[i], codes[i], "127.0.0.1");
        ok &= tah_redirect_case(which, modes[i], codes[i], "127.0.0.2");
    }
    ai_gate_set_enabled(0);
    return ok;
}

int test_ai_http_chat_stream_never_follows_a_redirect(void)
{
    TEST_BEGIN();
    ASSERT_TRUE(tah_redirects(TAH_STREAM));
    TEST_END();
}

int test_ai_http_post_never_follows_a_redirect(void)
{
    TEST_BEGIN();
    ASSERT_TRUE(tah_redirects(TAH_POST));
    TEST_END();
}

int test_ai_http_post_ct_never_follows_a_redirect(void)
{
    TEST_BEGIN();
    ASSERT_TRUE(tah_redirects(TAH_POST_CT));
    TEST_END();
}

/* The chat's request fails closed as the others do: a refused redirect policy sends nothing. */
int test_ai_http_chat_refused_redirect_policy_sends_nothing(void)
{
    TEST_BEGIN();
    ai_gate_set_enabled(1);
    HttpLoop *h = hl_start(HLS_404, NULL);
    ASSERT_NOT_NULL(h);
    if (h) {
        char url[128], error[256] = "";
        snprintf(url, sizeof(url), "http://127.0.0.1:%d/v1", hl_port(h));
        int status = 0;
        AiHttpResponse resp;
        ai_http_test_fail_redirect_policy(1);
        int rc_stream = ai_http_post_stream(url, k_tah_headers, "{}", 2, tah_ignore, NULL,
                                            &status, error, sizeof(error), NULL);
        int rc_post = ai_http_post(url, k_tah_headers, "{}", 2, &resp, NULL);
        ai_http_test_fail_redirect_policy(0);
        ASSERT_EQ(rc_stream, -1);
        ASSERT_EQ(rc_post, -1);
        ASSERT_TRUE(strstr(error, "redirect policy") != NULL);
        ASSERT_TRUE(strstr(resp.error, "redirect policy") != NULL);
        ASSERT_EQ(hl_requests(h), 0);
        ai_http_response_free(&resp);
        hl_stop(h);
    }
    ai_gate_set_enabled(0);
    TEST_END();
}

/* ---- ai_http_post_stream as the chat calls it: the headers ai_build_auth_headers makes,
 * its own session and timeouts, a cancel token and the chat's 256-byte error buffer. ---- */

typedef struct {
    char    text[2048];
    size_t  len;
    int     chunks;
    HANDLE  first;      /* set on the first chunk, or NULL */
} TahReply;

static int tah_collect(const char *data, size_t len, void *userdata)
{
    TahReply *r = (TahReply *)userdata;
    if (len > sizeof(r->text) - 1 - r->len) len = sizeof(r->text) - 1 - r->len;
    memcpy(r->text + r->len, data, len);
    r->len += len;
    r->text[r->len] = '\0';
    r->chunks++;
    if (r->first) SetEvent(r->first);
    return 0;
}

typedef struct {
    int      rc, status;
    char     error[256];
    TahReply reply;
    char     head[2048];
    DWORD    ms;
} TahChat;

#define TAH_BODY "{\"model\":\"m\",\"stream\":true}"

static void tah_chat(int mode, AiNetCancel *nc, HANDLE first, TahChat *out)
{
    memset(out, 0, sizeof(*out));
    out->rc = -2;
    out->reply.first = first;
    ai_gate_set_enabled(1);
    HttpLoop *h = hl_start(mode, NULL);
    if (h) {
        char url[128], hdr0[300], hdr1[64];
        const char *headers[3];
        ai_build_auth_headers("openai", TAH_KEY, hdr0, sizeof(hdr0), hdr1, sizeof(hdr1), headers);
        snprintf(url, sizeof(url), "http://127.0.0.1:%d/v1/chat/completions", hl_port(h));
        DWORD t0 = GetTickCount();
        out->rc = ai_http_post_stream(url, headers, TAH_BODY, strlen(TAH_BODY), tah_collect,
                                      &out->reply, &out->status, out->error, sizeof(out->error), nc);
        out->ms = GetTickCount() - t0;
        snprintf(out->head, sizeof(out->head), "%s", hl_request_head(h));
        hl_stop(h);
    }
    ai_gate_set_enabled(0);
}

/* How the chat would read the round (ai_chat_stream.c). */
static AiRoundEnd tah_round(const TahChat *c)
{
    return ai_stream_round_end(c->rc, c->status, strstr(c->reply.text, HL_CHAT_DONE) != NULL);
}

int test_ai_http_chat_stream_whole_reply_in_chunks(void)
{
    TEST_BEGIN();
    static TahChat c;
    tah_chat(HLS_CHAT, NULL, NULL, &c);
    ASSERT_EQ(c.rc, 0);
    ASSERT_EQ(c.status, 200);
    ASSERT_STR_EQ(c.error, "");
    ASSERT_STR_EQ(c.reply.text, HL_CHAT_A HL_CHAT_B HL_CHAT_DONE);
    ASSERT_TRUE(c.reply.chunks >= 2);              /* handed over as they came */
    ASSERT_EQ(tah_round(&c), AI_ROUND_OK);
    ASSERT_TRUE(strstr(c.head, "POST /v1/chat/completions ") != NULL);
    ASSERT_TRUE(strstr(c.head, "Authorization: Bearer " TAH_KEY) != NULL);
    ASSERT_TRUE(strstr(c.head, "Content-Type: application/json") != NULL);
    TEST_END();
}

int test_ai_http_chat_stream_cut_off_reply(void)
{
    TEST_BEGIN();
    static TahChat c;
    tah_chat(HLS_CHAT_CUT, NULL, NULL, &c);
    ASSERT_EQ(c.status, 200);
    ASSERT_TRUE(strncmp(c.reply.text, HL_CHAT_A, strlen(HL_CHAT_A)) == 0);   /* what came is kept */
    ASSERT_TRUE(strstr(c.reply.text, HL_CHAT_DONE) == NULL);
    ASSERT_EQ(tah_round(&c), AI_ROUND_LOST);       /* never taken for a whole reply */
    if (c.rc != 0) ASSERT_STR_EQ(c.error, "connection lost during reply");
    TEST_END();
}

int test_ai_http_chat_stream_http_error_with_body(void)
{
    TEST_BEGIN();
    static TahChat c;
    tah_chat(HLS_401, NULL, NULL, &c);
    ASSERT_EQ(c.rc, -1);
    ASSERT_EQ(c.status, 401);
    ASSERT_STR_EQ(c.error, "{\"error\":\"invalid key\"}");
    ASSERT_EQ(c.reply.chunks, 0);                  /* an error is not a reply */
    ASSERT_EQ(tah_round(&c), AI_ROUND_FAILED);
    TEST_END();
}

static int tah_under_wine(void)
{
    HMODULE nt = GetModuleHandleA("ntdll.dll");
    return nt && GetProcAddress(nt, "wine_get_version") != NULL;
}

typedef struct { AiNetCancel *nc; HANDLE first; } TahStop;

static DWORD WINAPI tah_stop_thread(LPVOID p)
{
    TahStop *s = (TahStop *)p;
    if (WaitForSingleObject(s->first, 10000) == WAIT_OBJECT_0) Sleep(300);
    ai_nc_fire(s->nc);                             /* the Stop button */
    return 0;
}

int test_ai_http_chat_stream_stop_mid_reply(void)
{
    TEST_BEGIN();
    if (tah_under_wine()) {
        TEST_SKIP("Wine does not abort a synchronous WinHTTP call on handle close;"
                  " runs on a Windows host only");
    }
    static TahChat c;
    static AiNetCancel nc;
    ai_nc_init(&nc);
    TahStop s = { &nc, CreateEventW(NULL, TRUE, FALSE, NULL) };
    ASSERT_NOT_NULL(s.first);
    HANDLE t = CreateThread(NULL, 0, tah_stop_thread, &s, 0, NULL);
    ASSERT_NOT_NULL(t);
    tah_chat(HLS_CHAT_STALL, &nc, s.first, &c);
    ASSERT_EQ(c.rc, -1);
    ASSERT_STR_EQ(c.error, "cancelled");
    ASSERT_STR_EQ(c.reply.text, HL_CHAT_A);
    ASSERT_TRUE(c.ms < 5000);                      /* far inside the 5 minute receive timeout */
    WaitForSingleObject(t, 15000);
    CloseHandle(t);
    CloseHandle(s.first);
    TEST_END();
}

int test_ai_http_chat_stream_slow_server(void)
{
    TEST_BEGIN();
    static TahChat c;
    tah_chat(HLS_CHAT_SLOW, NULL, NULL, &c);
    ASSERT_EQ(c.rc, 0);
    ASSERT_EQ(c.status, 200);
    ASSERT_STR_EQ(c.reply.text, HL_CHAT_A HL_CHAT_B HL_CHAT_DONE);
    ASSERT_EQ(c.reply.chunks >= 3, 1);             /* each event on its own, as it arrived */
    ASSERT_TRUE(c.ms >= 2000);
    TEST_END();
}

/* ---- an error reply longer than the caller's buffer ---- */

/* A 400 with `body`, sent `piece` bytes at a time, into a buffer of `cap` bytes. */
static int tah_error_body(const char *body, size_t piece, char *error, size_t cap)
{
    int status = 0;
    ai_gate_set_enabled(1);
    HttpLoop *h = hl_start(HLS_ERRBODY, NULL);
    if (h) {
        char url[128];
        hl_set_body(h, body, piece);
        snprintf(url, sizeof(url), "http://127.0.0.1:%d/v1/chat/completions", hl_port(h));
        (void)ai_http_post_stream(url, k_tah_headers, "{}", 2, tah_ignore, NULL, &status,
                                  error, cap, NULL);
        hl_stop(h);
    }
    ai_gate_set_enabled(0);
    return status;
}

/* A body of `len` 'a's into a 256-byte buffer: as much as fits, NUL-terminated. */
static int tah_cut_case(size_t len, size_t piece)
{
    static char body[6000];
    memset(body, 'a', len);
    body[len] = '\0';
    char error[256];
    memset(error, 'x', sizeof(error));
    const int status = tah_error_body(body, piece, error, sizeof(error));
    const size_t want = len < sizeof(error) - 1 ? len : sizeof(error) - 1;
    const size_t got = strnlen(error, sizeof(error));
    if (status == 400 && got == want && memcmp(error, body, want) == 0) return 1;
    printf("  body %u in pieces of %u: status %d, %u bytes kept, want %u\n",
           (unsigned)len, (unsigned)piece, status, (unsigned)got, (unsigned)want);
    return 0;
}

int test_ai_http_chat_error_body_fills_the_buffer(void)
{
    TEST_BEGIN();
    static const size_t lens[] = { 100, 254, 255, 256, 257, 5000 };
    static const size_t pieces[] = { 7, 255, 6000 };
    int ok = 1;
    for (size_t i = 0; i < sizeof(lens) / sizeof(lens[0]); i++)
        for (size_t p = 0; p < sizeof(pieces) / sizeof(pieces[0]); p++)
            if (lens[i] < 1000 || pieces[p] > 7) ok &= tah_cut_case(lens[i], pieces[p]);
    ASSERT_TRUE(ok);
    TEST_END();
}

/* A three-byte character that does not fit whole is left out whole, wherever the reads fall. */
int test_ai_http_chat_error_body_cut_on_a_character(void)
{
    TEST_BEGIN();
    static const size_t pieces[] = { 1, 7, 254, 255, 600 };
    for (size_t before = 253; before <= 254; before++) {
        char body[400];
        memset(body, 'a', before);
        snprintf(body + before, sizeof(body) - before, "\xE2\x82\xAC tail");
        for (size_t p = 0; p < sizeof(pieces) / sizeof(pieces[0]); p++) {
            char error[256];
            ASSERT_EQ(tah_error_body(body, pieces[p], error, sizeof(error)), 400);
            ASSERT_EQ(strlen(error), before);      /* no half character */
        }
    }
    TEST_END();
}

/* Long 400s about tools, in the two providers' shapes, as the chat reads them. The word
 * the hint looks for comes after byte 256. */
#define TAH_FILL \
    "The request could not be processed by the selected model because one of the fields " \
    "supplied in the request body is not accepted by this endpoint; see the API reference " \
    "for the list of parameters that this model and this account can use. "

#define TAH_OPENAI_400 \
    "{\n  \"error\": {\n    \"type\": \"invalid_request_error\",\n    \"code\": \"unsupported_value\",\n" \
    "    \"param\": null,\n    \"message\": \"" TAH_FILL "Function calling tools are not supported.\"\n  }\n}"

#define TAH_ANTHROPIC_400 \
    "{\"type\":\"error\",\"request_id\":\"req_000000000000000000000000\",\"error\":{\"details\":null," \
    "\"type\":\"invalid_request_error\",\"message\":\"" TAH_FILL "tools.0.input_schema is invalid.\"}}"

static int tah_tools_400(const char *provider, const char *body, const char *said)
{
    static char error[AI_HTTP_ERR_TEXT_CAP];
    char shown[1024];
    const int status = tah_error_body(body, 97, error, sizeof(error));
    ai_http_error_text(error, shown, sizeof(shown));
    if (status == 400 && runcmd_reject_hint_applies(status, error) &&
        strncmp(shown, "The request could not", 21) == 0 && strstr(shown, said))
        return 1;
    printf("  %s: status %d, hint %d, shown \"%s\"\n", provider, status,
           runcmd_reject_hint_applies(status, error), shown);
    return 0;
}

int test_ai_http_chat_long_tools_400_gives_the_hint(void)
{
    TEST_BEGIN();
    ASSERT_TRUE(tah_tools_400("openai", TAH_OPENAI_400, "tools are not supported."));
    ASSERT_TRUE(tah_tools_400("anthropic", TAH_ANTHROPIC_400, "input_schema is invalid."));
    TEST_END();
}

#endif /* _WIN32 */
