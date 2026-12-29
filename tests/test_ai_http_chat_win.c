/* tests/test_ai_http_chat_win.c -- the AI chat's own requests (ai_http_post_stream,
 * ai_http_post, ai_http_post_ct) against the loopback server. Built only by `make wintest`. */
#ifdef _WIN32

#include <windows.h>
#include <winhttp.h>
#include <stdio.h>
#include <string.h>

#include "ai_http.h"
#include "ai_gate.h"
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

#endif /* _WIN32 */
