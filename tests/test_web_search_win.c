/* tests/test_web_search_win.c -- web_search over a real socket: a custom
 * http:// address is asked in plain HTTP, as its scheme says. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "test_framework.h"
#include "ai_tool_web_search.h"
#include "ai_gate.h"
#include "http_loopback_win.h"

int test_web_search_win_custom_http(void)
{
    TEST_BEGIN();
    const char *path = TEST_TMP_DIR "/ws_http.json";
    FILE *f = fopen(path, "wb");
    ASSERT_NOT_NULL(f);
    if (!f) return 1;
    fputs("{\"Type\":\"A\",\"Heading\":\"Loopback\",\"AbstractText\":\"plain http answer\","
          "\"AbstractURL\":\"http://example.test/a\",\"RelatedTopics\":[]}", f);
    fclose(f);

    HlAudio a;
    memset(&a, 0, sizeof(a));
    a.sse_file = path;
    HttpLoop *h = hl_start(HLS_JSON, &a);
    ASSERT_NOT_NULL(h);
    if (!h) return 1;

    WebSearchContext ctx;
    memset(&ctx, 0, sizeof(ctx));
    snprintf(ctx.search_provider, sizeof(ctx.search_provider), "custom");
    snprintf(ctx.search_url, sizeof(ctx.search_url), "http://127.0.0.1:%d/find",
             hl_port(h));

    char *out = NULL;
    size_t out_len = 0;
    int cut = 0;
    volatile int cancel = 0;
    ai_gate_set_enabled(1);
    int rc = tool_web_search_execute("{\"query\":\"abc\"}", &ctx, &cancel,
                                     &out, &out_len, &cut);
    ai_gate_set_enabled(0);
    ASSERT_EQ(rc, 0);
    ASSERT_NOT_NULL(out);
    if (out) ASSERT_TRUE(strstr(out, "plain http answer") != NULL);
    ASSERT_EQ(hl_requests(h), 1);
    ASSERT_TRUE(strncmp(hl_request_head(h), "GET /find?q=abc", 15) == 0);
    free(out);
    hl_stop(h);
    remove(path);
    TEST_END();
}
