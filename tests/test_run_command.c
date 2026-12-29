#include "test_framework.h"
#include "run_command.h"
#include "ai_prompt.h"
#include "term.h"
#include "term_extract.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* A valid UTF-8 string with no partial sequence at its end. */
static int utf8_whole(const char *s)
{
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        int n = (*p < 0x80u) ? 1 : ((*p & 0xE0u) == 0xC0u) ? 2
              : ((*p & 0xF0u) == 0xE0u) ? 3 : ((*p & 0xF8u) == 0xF0u) ? 4 : 0;
        if (n == 0) return 0;
        for (int i = 1; i < n; i++)
            if ((p[i] & 0xC0u) != 0x80u) return 0;
        p += n;
    }
    return 1;
}

int test_runcmd_parse_ok(void)
{
    TEST_BEGIN();
    char cmd[RUNCMD_COMMAND_MAX + 1];
    char note[RUNCMD_NOTE_MAX];

    ASSERT_EQ(runcmd_parse_input("{\"command\":\"ls -la\",\"note\":\"list\"}", cmd, note),
              RUNCMD_PARSE_OK);
    ASSERT_STR_EQ(cmd, "ls -la");
    ASSERT_STR_EQ(note, "list");

    /* no note: note is "" */
    memset(note, 'x', sizeof note);
    ASSERT_EQ(runcmd_parse_input("{\"command\":\"pwd\"}", cmd, note), RUNCMD_PARSE_OK);
    ASSERT_STR_EQ(cmd, "pwd");
    ASSERT_STR_EQ(note, "");

    /* a note that is not a string: "" and still OK */
    ASSERT_EQ(runcmd_parse_input("{\"command\":\"pwd\",\"note\":5}", cmd, note),
              RUNCMD_PARSE_OK);
    ASSERT_STR_EQ(note, "");

    /* nothing is trimmed: the command is the string as sent */
    ASSERT_EQ(runcmd_parse_input("{\"command\":\"  ls \"}", cmd, note), RUNCMD_PARSE_OK);
    ASSERT_STR_EQ(cmd, "  ls ");

    /* escaped quotes and non-ASCII text survive */
    ASSERT_EQ(runcmd_parse_input("{\"command\":\"echo \\\"h\xC3\xA9\\\"\"}", cmd, note),
              RUNCMD_PARSE_OK);
    ASSERT_STR_EQ(cmd, "echo \"h\xC3\xA9\"");
    TEST_END();
}

int test_runcmd_parse_no_command(void)
{
    TEST_BEGIN();
    char cmd[RUNCMD_COMMAND_MAX + 1];
    char note[RUNCMD_NOTE_MAX];
    const char *bad[] = {
        NULL, "", "{}", "{\"command\":\"\"}", "{\"command\":\"   \"}",
        "{\"command\":\" \\t \"}", "{\"command\":5}", "{\"command\":null}",
        "{\"command\":[\"ls\"]}", "[1]", "\"ls\"", "{\"command\":\"ls",
        "{\"note\":\"only a note\"}"
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        memset(cmd, 'x', sizeof cmd);
        memset(note, 'x', sizeof note);
        RunCmdParse p = runcmd_parse_input(bad[i], cmd, note);
        if (p != RUNCMD_PARSE_NO_COMMAND) {
            printf("  case %zu: got %d\n", i, (int)p);
            _tf_local_fail = 1;
        }
        /* both outputs are defined on a failure */
        ASSERT_STR_EQ(cmd, "");
        ASSERT_STR_EQ(note, "");
    }
    TEST_END();
}

int test_runcmd_parse_length(void)
{
    TEST_BEGIN();
    char cmd[RUNCMD_COMMAND_MAX + 1];
    char note[RUNCMD_NOTE_MAX];
    static char json[RUNCMD_COMMAND_MAX + 64];

    memcpy(json, "{\"command\":\"", 12);
    memset(json + 12, 'a', RUNCMD_COMMAND_MAX);
    memcpy(json + 12 + RUNCMD_COMMAND_MAX, "\"}", 3);
    ASSERT_EQ(runcmd_parse_input(json, cmd, note), RUNCMD_PARSE_OK);
    ASSERT_EQ(strlen(cmd), (size_t)RUNCMD_COMMAND_MAX);

    memset(json + 12, 'a', RUNCMD_COMMAND_MAX + 1);
    memcpy(json + 12 + RUNCMD_COMMAND_MAX + 1, "\"}", 3);
    ASSERT_EQ(runcmd_parse_input(json, cmd, note), RUNCMD_PARSE_TOO_LONG);
    ASSERT_STR_EQ(cmd, "");

    /* too long wins over unsafe: the model is told to split it first */
    memset(json + 12, 'a', RUNCMD_COMMAND_MAX + 2);
    memcpy(json + 12 + RUNCMD_COMMAND_MAX + 2, "\"}", 3);
    json[12] = '\\'; json[13] = 'n';   /* 1 newline + 1024 more: 1025 bytes */
    ASSERT_EQ(runcmd_parse_input(json, cmd, note), RUNCMD_PARSE_TOO_LONG);
    TEST_END();
}

int test_runcmd_parse_unsafe(void)
{
    TEST_BEGIN();
    char cmd[RUNCMD_COMMAND_MAX + 1];
    char note[RUNCMD_NOTE_MAX];
    const char *bad[] = {
        "{\"command\":\"ls\\nrm x\"}",
        "{\"command\":\"a\\tb\"}",
        "{\"command\":\"a\\rb\"}",
        "{\"command\":\"a\\u001b[0m\"}",
        "{\"command\":\"a\\u007fb\"}",
        "{\"command\":\"a\\u0085b\"}",
        "{\"command\":\"a\\u202eb\"}",
        "{\"command\":\"a\\u2066b\"}",
        "{\"command\":\"a\xE2\x80\xAEz\"}",
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        RunCmdParse p = runcmd_parse_input(bad[i], cmd, note);
        if (p != RUNCMD_PARSE_UNSAFE) {
            printf("  case %zu: got %d\n", i, (int)p);
            _tf_local_fail = 1;
        }
        ASSERT_STR_EQ(cmd, "");
    }
    /* ordinary non-ASCII text is not unsafe */
    ASSERT_EQ(runcmd_parse_input("{\"command\":\"echo \xE2\x82\xAC\"}", cmd, note),
              RUNCMD_PARSE_OK);
    TEST_END();
}

/* A \u0000 in the command makes the call NO_COMMAND: the decoded string would
 * end at the NUL and "rm -rf /home/u\u0000/build" would run "rm -rf /home/u"
 * (review of B1-B11, 2026-11-11). In the note it drops the note. A backslash
 * and the text u0000 are ordinary text. */
int test_runcmd_parse_nul_escape(void)
{
    TEST_BEGIN();
    char cmd[RUNCMD_COMMAND_MAX + 1];
    char note[RUNCMD_NOTE_MAX];

    ASSERT_EQ(runcmd_parse_input("{\"command\":\"rm -rf /home/u\\u0000/build\"}", cmd, note),
              RUNCMD_PARSE_NO_COMMAND);
    ASSERT_STR_EQ(cmd, "");
    ASSERT_EQ(runcmd_parse_input("{\"command\":\"\\u0000ls\"}", cmd, note),
              RUNCMD_PARSE_NO_COMMAND);
    ASSERT_EQ(runcmd_parse_input("{\"command\":\"ls\\u0000\"}", cmd, note),
              RUNCMD_PARSE_NO_COMMAND);
    ASSERT_EQ(runcmd_parse_input("{\"command\":\"ls\",\"note\":\"x\"}", cmd, note),
              RUNCMD_PARSE_OK);

    /* a key that would equal "command" up to a NUL is not "command" */
    ASSERT_EQ(runcmd_parse_input("{\"command\\u0000x\":\"ls\"}", cmd, note),
              RUNCMD_PARSE_NO_COMMAND);

    /* an escaped backslash then u0000 is text: the command keeps all of it */
    ASSERT_EQ(runcmd_parse_input("{\"command\":\"echo \\\\u0000\"}", cmd, note),
              RUNCMD_PARSE_OK);
    ASSERT_STR_EQ(cmd, "echo \\u0000");
    ASSERT_EQ(runcmd_parse_input("{\"command\":\"echo u0000\"}", cmd, note),
              RUNCMD_PARSE_OK);
    ASSERT_STR_EQ(cmd, "echo u0000");

    /* a NUL in the note drops the note, not the command */
    ASSERT_EQ(runcmd_parse_input("{\"command\":\"ls\",\"note\":\"look\\u0000here\"}", cmd, note),
              RUNCMD_PARSE_OK);
    ASSERT_STR_EQ(cmd, "ls");
    ASSERT_STR_EQ(note, "");
    /* a note with the text only keeps it */
    ASSERT_EQ(runcmd_parse_input("{\"command\":\"ls\",\"note\":\"look\\\\u0000here\"}", cmd, note),
              RUNCMD_PARSE_OK);
    ASSERT_STR_EQ(note, "look\\u0000here");

    char out[64];
    ASSERT_EQ(runcmd_describe("{\"command\":\"rm -rf /home/u\\u0000/build\"}", out, sizeof out), 0);
    ASSERT_STR_EQ(out, "");
    TEST_END();
}

int test_runcmd_parse_note_cut(void)
{
    TEST_BEGIN();
    char cmd[RUNCMD_COMMAND_MAX + 1];
    char note[RUNCMD_NOTE_MAX];
    static char json[1024];

    /* 300 two-byte characters: cut to 255 bytes on a boundary, so 254 */
    strcpy(json, "{\"command\":\"ls\",\"note\":\"");
    size_t at = strlen(json);
    for (int i = 0; i < 300; i++) { json[at++] = (char)0xC3; json[at++] = (char)0xA9; }
    strcpy(json + at, "\"}");
    ASSERT_EQ(runcmd_parse_input(json, cmd, note), RUNCMD_PARSE_OK);
    ASSERT_TRUE(strlen(note) <= 255);
    ASSERT_EQ(strlen(note), (size_t)254);
    ASSERT_TRUE(utf8_whole(note));

    /* three-byte characters: 255 is a multiple of 3, so exactly 255 */
    strcpy(json, "{\"command\":\"ls\",\"note\":\"");
    at = strlen(json);
    for (int i = 0; i < 200; i++) {
        json[at++] = (char)0xE2; json[at++] = (char)0x82; json[at++] = (char)0xAC;
    }
    strcpy(json + at, "\"}");
    ASSERT_EQ(runcmd_parse_input(json, cmd, note), RUNCMD_PARSE_OK);
    ASSERT_EQ(strlen(note), (size_t)255);
    ASSERT_TRUE(utf8_whole(note));

    /* four-byte characters: 63 of them fit (252 bytes) */
    strcpy(json, "{\"command\":\"ls\",\"note\":\"");
    at = strlen(json);
    for (int i = 0; i < 100; i++) {
        json[at++] = (char)0xF0; json[at++] = (char)0x9F;
        json[at++] = (char)0x98; json[at++] = (char)0x80;
    }
    strcpy(json + at, "\"}");
    ASSERT_EQ(runcmd_parse_input(json, cmd, note), RUNCMD_PARSE_OK);
    ASSERT_EQ(strlen(note), (size_t)252);
    ASSERT_TRUE(utf8_whole(note));

    /* an unsafe note is dropped, the command still runs */
    ASSERT_EQ(runcmd_parse_input("{\"command\":\"ls\",\"note\":\"a\\nb\"}", cmd, note),
              RUNCMD_PARSE_OK);
    ASSERT_STR_EQ(cmd, "ls");
    ASSERT_STR_EQ(note, "");
    ASSERT_EQ(runcmd_parse_input("{\"command\":\"ls\",\"note\":\"a\\u202eb\"}", cmd, note),
              RUNCMD_PARSE_OK);
    ASSERT_STR_EQ(note, "");
    TEST_END();
}

int test_runcmd_parse_error_texts(void)
{
    TEST_BEGIN();
    ASSERT_STR_EQ(runcmd_parse_error(RUNCMD_PARSE_OK), "");
    ASSERT_STR_EQ(runcmd_parse_error(RUNCMD_PARSE_NO_COMMAND),
                  "run_command needs a \"command\" string");
    ASSERT_STR_EQ(runcmd_parse_error(RUNCMD_PARSE_TOO_LONG),
                  "command longer than 1023 bytes: break the work into smaller steps");
    ASSERT_STR_EQ(runcmd_parse_error(RUNCMD_PARSE_UNSAFE),
                  "command contains control or bidirectional formatting characters: "
                  "send one single-line command");
    TEST_END();
}

int test_runcmd_describe(void)
{
    TEST_BEGIN();
    char out[64];

    ASSERT_EQ(runcmd_describe("{\"command\":\"uptime\"}", out, sizeof out), 1);
    ASSERT_STR_EQ(out, "uptime");

    memset(out, 'x', sizeof out);
    ASSERT_EQ(runcmd_describe("{}", out, sizeof out), 0);
    ASSERT_STR_EQ(out, "");

    memset(out, 'x', sizeof out);
    ASSERT_EQ(runcmd_describe("{\"command\":\"a\\nb\"}", out, sizeof out), 0);
    ASSERT_STR_EQ(out, "");

    ASSERT_EQ(runcmd_describe(NULL, out, sizeof out), 0);
    ASSERT_STR_EQ(out, "");

    /* a small buffer: cut on a UTF-8 boundary, still terminated */
    char small[5];
    ASSERT_EQ(runcmd_describe("{\"command\":\"ab\xC3\xA9\xC3\xA9\"}", small, sizeof small), 1);
    ASSERT_STR_EQ(small, "ab\xC3\xA9");

    /* no buffer: nothing written, no crash */
    ASSERT_EQ(runcmd_describe("{\"command\":\"ls\"}", NULL, 0), 1);
    TEST_END();
}

int test_runcmd_auto_default_table(void)
{
    TEST_BEGIN();
    ASSERT_EQ(ai_runcmd_auto_default("anthropic"), 1);
    ASSERT_EQ(ai_runcmd_auto_default("openai"), 1);
    ASSERT_EQ(ai_runcmd_auto_default("moonshot"), 1);
    ASSERT_EQ(ai_runcmd_auto_default("deepseek"), 0);
    ASSERT_EQ(ai_runcmd_auto_default("gemini"), 0);
    ASSERT_EQ(ai_runcmd_auto_default("custom"), 0);
    ASSERT_EQ(ai_runcmd_auto_default("other"), 0);
    ASSERT_EQ(ai_runcmd_auto_default(NULL), 0);
    TEST_END();
}

int test_provider_runcmd_gemini(void)
{
    TEST_BEGIN();
    /* spec section 1: Gemini's tools come only with On */
    ASSERT_EQ(ai_provider_tools("gemini", AI_RUNCMD_AUTO), 0);
    ASSERT_EQ(ai_provider_tools("gemini", AI_RUNCMD_ON), 1);
    ASSERT_EQ(ai_provider_tools("gemini", AI_RUNCMD_OFF), 0);
    ASSERT_EQ(ai_provider_runcmd("gemini", AI_RUNCMD_AUTO), 0);
    ASSERT_EQ(ai_provider_runcmd("gemini", AI_RUNCMD_ON), 1);
    ASSERT_EQ(ai_provider_runcmd("gemini", AI_RUNCMD_OFF), 0);
    TEST_END();
}

int test_provider_runcmd_modes(void)
{
    TEST_BEGIN();
    const char *all[] = { "anthropic", "openai", "deepseek", "moonshot", "gemini", "custom" };
    const int other_tools[] = { 1, 1, 1, 1, 0, 0 };   /* ai_provider_tools, AUTO */

    ASSERT_EQ((int)AI_RUNCMD_AUTO, 0);
    ASSERT_EQ((int)AI_RUNCMD_ON, 1);
    ASSERT_EQ((int)AI_RUNCMD_OFF, 2);

    for (int i = 0; i < 6; i++) {
        const char *p = all[i];
        /* Off: no run_command anywhere, the other tools unchanged */
        ASSERT_EQ(ai_provider_runcmd(p, AI_RUNCMD_OFF), 0);
        ASSERT_EQ(ai_provider_tools(p, AI_RUNCMD_OFF), other_tools[i]);
        /* On: every provider */
        ASSERT_EQ(ai_provider_runcmd(p, AI_RUNCMD_ON), 1);
        ASSERT_EQ(ai_provider_tools(p, AI_RUNCMD_ON), 1);
        /* Automatic: the table; the other tools as today */
        ASSERT_EQ(ai_provider_runcmd(p, AI_RUNCMD_AUTO), ai_runcmd_auto_default(p));
        ASSERT_EQ(ai_provider_tools(p, AI_RUNCMD_AUTO), other_tools[i]);
        ASSERT_EQ(ai_provider_supports_tools(p), other_tools[i]);
    }

    /* unknown providers and NULL never get tools, whatever the mode */
    for (int m = 0; m <= 2; m++) {
        ASSERT_EQ(ai_provider_runcmd("other", m), 0);
        ASSERT_EQ(ai_provider_runcmd(NULL, m), 0);
        ASSERT_EQ(ai_provider_tools("other", m), 0);
        ASSERT_EQ(ai_provider_tools(NULL, m), 0);
    }
    ASSERT_EQ(ai_provider_supports_tools("other"), 0);
    ASSERT_EQ(ai_provider_supports_tools(NULL), 0);
    TEST_END();
}

int test_runcmd_reject_hint(void)
{
    TEST_BEGIN();
    ASSERT_EQ(runcmd_reject_hint_applies(400, "tools is not supported"), 1);
    ASSERT_EQ(runcmd_reject_hint_applies(422, "Function calling is not enabled"), 1);
    ASSERT_EQ(runcmd_reject_hint_applies(400, "reasoning_content must be passed back"), 1);
    ASSERT_EQ(runcmd_reject_hint_applies(400, "Unknown parameter: TOOLS"), 1);
    ASSERT_EQ(runcmd_reject_hint_applies(400, "REASONING_CONTENT missing"), 1);

    ASSERT_EQ(runcmd_reject_hint_applies(401, "tools"), 0);
    ASSERT_EQ(runcmd_reject_hint_applies(402, "tools"), 0);
    ASSERT_EQ(runcmd_reject_hint_applies(429, "tools"), 0);
    ASSERT_EQ(runcmd_reject_hint_applies(500, "tools"), 0);
    ASSERT_EQ(runcmd_reject_hint_applies(400, "maximum context length is 8192 tokens"), 0);
    ASSERT_EQ(runcmd_reject_hint_applies(400, ""), 0);
    ASSERT_EQ(runcmd_reject_hint_applies(400, NULL), 0);
    /* in-stream error objects have no status */
    ASSERT_EQ(runcmd_reject_hint_applies(0, "overloaded"), 0);
    ASSERT_EQ(runcmd_reject_hint_applies(0, "tools"), 0);

    ASSERT_STR_EQ(runcmd_reject_hint(),
        "[If this provider does not accept Nutshell's tool calls, set Settings > "
        "AI assistant > Provider > Commands as tool calls to Off]");
    TEST_END();
}

/* ---- the planner (spec decisions 4 to 6) ---- */

static void set_call(AiToolCall *c, const char *id, const char *name, const char *input)
{
    memset(c, 0, sizeof(*c));
    snprintf(c->id, sizeof(c->id), "%s", id);
    snprintf(c->name, sizeof(c->name), "%s", name);
    snprintf(c->input_json, sizeof(c->input_json), "%s", input);
}

static void set_cmd_call(AiToolCall *c, int i)
{
    char id[32], in[64];
    snprintf(id, sizeof(id), "call_%d", i);
    snprintf(in, sizeof(in), "{\"command\":\"echo %d\"}", i);
    set_call(c, id, RUNCMD_TOOL_NAME, in);
}

static int g_plan_alloc_calls, g_plan_alloc_fail_at;
static void *plan_failing_alloc(size_t n)
{
    g_plan_alloc_calls++;
    if (g_plan_alloc_calls == g_plan_alloc_fail_at) return NULL;
    return malloc(n);
}

int test_runcmd_plan_order(void)
{
    TEST_BEGIN();
    AiToolCall *c = calloc(4, sizeof(*c));
    ASSERT_NOT_NULL(c);
    set_call(&c[0], "id0", RUNCMD_TOOL_NAME, "{\"command\":\"ls\",\"note\":\"list\"}");
    set_call(&c[1], "id1", "doc_fetch", "{\"url\":\"https://example.com\"}");
    set_call(&c[2], "id2", RUNCMD_TOOL_NAME, "{}");
    set_call(&c[3], "id3", RUNCMD_TOOL_NAME, "{\"command\":\"a\\nb\"}");

    RunCmdReply *r = runcmd_plan(c, 4);
    ASSERT_NOT_NULL(r);
    ASSERT_EQ(r->n_calls, 4);
    ASSERT_EQ(r->n_slot, 1);
    ASSERT_EQ(r->calls[0].kind, RUNCMD_KIND_SLOT);
    ASSERT_EQ(r->calls[1].kind, RUNCMD_KIND_OTHER_TOOL);
    ASSERT_EQ(r->calls[2].kind, RUNCMD_KIND_INVALID);
    ASSERT_EQ(r->calls[2].parse, RUNCMD_PARSE_NO_COMMAND);
    ASSERT_EQ(r->calls[3].kind, RUNCMD_KIND_INVALID);
    ASSERT_EQ(r->calls[3].parse, RUNCMD_PARSE_UNSAFE);
    ASSERT_STR_EQ(r->calls[0].tool_use_id, "id0");
    ASSERT_STR_EQ(r->calls[1].tool_use_id, "id1");
    ASSERT_STR_EQ(r->calls[2].tool_use_id, "id2");
    ASSERT_STR_EQ(r->calls[3].tool_use_id, "id3");
    ASSERT_STR_EQ(r->calls[1].tool_name, "doc_fetch");
    ASSERT_STR_EQ(r->calls[0].tool_name, RUNCMD_TOOL_NAME);
    ASSERT_STR_EQ(r->calls[0].command, "ls");
    ASSERT_STR_EQ(r->calls[0].note, "list");
    ASSERT_STR_EQ(r->calls[2].command, "");
    for (int i = 0; i < 4; i++) {
        ASSERT_EQ(r->calls[i].entry, -1);
        ASSERT_EQ(r->calls[i].cap.started, 0);
        ASSERT_EQ(r->calls[i].cap.captured, 0);
        ASSERT_NULL(r->calls[i].cap.head);
        ASSERT_NULL(r->calls[i].cap.tail);
    }
    runcmd_reply_free(r);

    free(c);
    TEST_END();
}

int test_runcmd_plan_over_cap(void)
{
    TEST_BEGIN();
    AiToolCall *c = calloc(17, sizeof(*c));
    ASSERT_NOT_NULL(c);
    for (int i = 0; i < 17; i++) set_cmd_call(&c[i], i);
    RunCmdReply *r = runcmd_plan(c, 17);
    ASSERT_NOT_NULL(r);
    ASSERT_EQ(r->n_calls, 17);
    ASSERT_EQ(r->n_slot, 16);
    for (int i = 0; i < 16; i++) ASSERT_EQ(r->calls[i].kind, RUNCMD_KIND_SLOT);
    ASSERT_EQ(r->calls[16].kind, RUNCMD_KIND_OVER_CAP);
    ASSERT_EQ(r->calls[16].parse, RUNCMD_PARSE_OK);
    ASSERT_STR_EQ(r->calls[16].command, "echo 16");
    runcmd_reply_free(r);

    /* the streamed list can reach AI_TOOL_STREAM_CALLS_MAX */
    free(c);
    c = calloc(AI_TOOL_STREAM_CALLS_MAX, sizeof(*c));
    ASSERT_NOT_NULL(c);
    for (int i = 0; i < AI_TOOL_STREAM_CALLS_MAX; i++) set_cmd_call(&c[i], i);
    r = runcmd_plan(c, AI_TOOL_STREAM_CALLS_MAX);
    ASSERT_NOT_NULL(r);
    ASSERT_EQ(r->n_slot, RUNCMD_SLOT_MAX);
    ASSERT_EQ(r->calls[AI_TOOL_STREAM_CALLS_MAX - 1].kind, RUNCMD_KIND_OVER_CAP);
    runcmd_reply_free(r);
    free(c);
    TEST_END();
}

int test_runcmd_plan_mixed_cap(void)
{
    TEST_BEGIN();
    AiToolCall *c = calloc(19, sizeof(*c));
    ASSERT_NOT_NULL(c);
    for (int i = 0; i < 3; i++) set_call(&c[i], "bad", RUNCMD_TOOL_NAME, "{}");
    for (int i = 3; i < 19; i++) set_cmd_call(&c[i], i);
    RunCmdReply *r = runcmd_plan(c, 19);
    ASSERT_NOT_NULL(r);
    ASSERT_EQ(r->n_slot, 16);
    for (int i = 0; i < 3; i++) ASSERT_EQ(r->calls[i].kind, RUNCMD_KIND_INVALID);
    for (int i = 3; i < 19; i++) ASSERT_EQ(r->calls[i].kind, RUNCMD_KIND_SLOT);
    runcmd_reply_free(r);
    free(c);
    TEST_END();
}

int test_runcmd_plan_edges(void)
{
    TEST_BEGIN();
    AiToolCall c;
    set_cmd_call(&c, 1);
    ASSERT_NULL(runcmd_plan(NULL, 1));
    ASSERT_NULL(runcmd_plan(&c, 0));
    ASSERT_NULL(runcmd_plan(&c, -3));
    runcmd_reply_free(NULL);                       /* NULL-safe */

    /* a stream that cut the input to {} is INVALID, not a slot */
    set_call(&c, "x", RUNCMD_TOOL_NAME, "{}");
    c.overflowed = 1;
    RunCmdReply *r = runcmd_plan(&c, 1);
    ASSERT_NOT_NULL(r);
    ASSERT_EQ(r->calls[0].kind, RUNCMD_KIND_INVALID);
    ASSERT_EQ(r->n_slot, 0);
    runcmd_reply_free(r);
    TEST_END();
}

int test_runcmd_plan_oom_returns_null(void)
{
    TEST_BEGIN();
    AiToolCall c;
    set_cmd_call(&c, 1);
    for (int at = 1; at <= 2; at++) {
        runcmd_set_alloc_for_test(plan_failing_alloc);
        g_plan_alloc_calls = 0;
        g_plan_alloc_fail_at = at;
        ASSERT_NULL(runcmd_plan(&c, 1));
    }
    runcmd_set_alloc_for_test(NULL);
    RunCmdReply *r = runcmd_plan(&c, 1);
    ASSERT_NOT_NULL(r);
    runcmd_reply_free(r);
    TEST_END();
}

int test_runcmd_call_for_entry(void)
{
    TEST_BEGIN();
    AiToolCall *c = calloc(3, sizeof(*c));
    ASSERT_NOT_NULL(c);
    for (int i = 0; i < 3; i++) set_cmd_call(&c[i], i);
    RunCmdReply *r = runcmd_plan(c, 3);
    ASSERT_NOT_NULL(r);
    r->calls[2].entry = 5;
    ASSERT_TRUE(runcmd_call_for_entry(r, 5) == &r->calls[2]);
    ASSERT_NULL(runcmd_call_for_entry(r, -1));     /* unqueued calls are -1 */
    ASSERT_NULL(runcmd_call_for_entry(r, 4));
    ASSERT_NULL(runcmd_call_for_entry(NULL, 5));
    runcmd_reply_free(r);
    free(c);
    TEST_END();
}

int test_runcmd_reply_has_call(void)
{
    TEST_BEGIN();
    AiToolCall c[2];
    set_call(&c[0], "a", "doc_search", "{\"query\":\"x\"}");
    ASSERT_EQ(runcmd_reply_has_call(c, 1), 0);
    set_cmd_call(&c[1], 1);
    ASSERT_EQ(runcmd_reply_has_call(c, 2), 1);
    ASSERT_EQ(runcmd_reply_has_call(c, 0), 0);
    ASSERT_EQ(runcmd_reply_has_call(NULL, 2), 0);
    TEST_END();
}

/* ---- The stream thread's stop (Task B13) ---- */

int test_runcmd_round_plan_no_room_arg(void)
{
    TEST_BEGIN();
    AiToolCall other, cmd, both[2];
    set_call(&other, "a", "doc_search", "{\"query\":\"x\"}");
    set_cmd_call(&cmd, 1);
    both[0] = other; both[1] = cmd;
    /* a run_command call in a stream that registered the tool stops */
    ASSERT_EQ((int)runcmd_round_plan(1, &cmd, 1), (int)RUNCMD_ROUND_STOP);
    ASSERT_EQ((int)runcmd_round_plan(1, both, 2), (int)RUNCMD_ROUND_STOP);
    /* other tools only: today's loop */
    ASSERT_EQ((int)runcmd_round_plan(1, &other, 1), (int)RUNCMD_ROUND_LOOP);
    /* a stream that did not register run_command never stops for one: a call
     * to it is answered by the executor as an unknown tool, as before */
    ASSERT_EQ((int)runcmd_round_plan(0, &cmd, 1), (int)RUNCMD_ROUND_LOOP);
    ASSERT_EQ((int)runcmd_round_plan(0, both, 2), (int)RUNCMD_ROUND_LOOP);
    ASSERT_EQ((int)runcmd_round_plan(1, NULL, 0), (int)RUNCMD_ROUND_LOOP);
    ASSERT_EQ((int)runcmd_round_plan(1, &cmd, 0), (int)RUNCMD_ROUND_LOOP);
    TEST_END();
}

/* ---- The cap, the cut and the capture (spec decisions 10 and 11) ---- */

int test_runcmd_cap_bytes(void)
{
    TEST_BEGIN();
    ASSERT_EQ((int)runcmd_cap_bytes(1), 16384);
    ASSERT_EQ((int)runcmd_cap_bytes(2), 16384);
    ASSERT_EQ((int)runcmd_cap_bytes(3), 16384);   /* 65536 / 3 = 21845, capped */
    ASSERT_EQ((int)runcmd_cap_bytes(4), 16384);
    ASSERT_EQ((int)runcmd_cap_bytes(5), 13107);
    ASSERT_EQ((int)runcmd_cap_bytes(8), 8192);
    ASSERT_EQ((int)runcmd_cap_bytes(16), 4096);
    ASSERT_EQ((int)runcmd_cap_bytes(0), 16384);
    ASSERT_EQ((int)runcmd_cap_bytes(-4), 16384);
    ASSERT_TRUE(runcmd_cap_bytes(1000000) >= 1);  /* never 0 */
    TEST_END();
}

int test_runcmd_cut_uncut(void)
{
    TEST_BEGIN();
    char text[101];
    memset(text, 'x', 100);
    text[100] = '\0';
    RunCmdCapture c;
    memset(&c, 0, sizeof c);
    runcmd_cut(text, 100, 4096, &c);
    ASSERT_NOT_NULL(c.head);
    ASSERT_EQ((int)c.head_len, 100);
    ASSERT_STR_EQ(c.head, text);
    ASSERT_NULL(c.tail);
    ASSERT_EQ((int)c.tail_len, 0);
    ASSERT_EQ((int)c.omitted_bytes, 0);

    /* exactly the cap is still uncut; one more is cut (the cut replaces) */
    runcmd_cut(text, 100, 100, &c);
    ASSERT_EQ((int)c.head_len, 100);
    ASSERT_NULL(c.tail);
    runcmd_cut(text, 100, 99, &c);
    ASSERT_NOT_NULL(c.tail);
    ASSERT_EQ((int)(c.head_len + c.tail_len + c.omitted_bytes), 100);
    free(c.head);
    free(c.tail);
    TEST_END();
}

int test_runcmd_cut_head_tail(void)
{
    TEST_BEGIN();
    char *text = (char *)malloc(20001);
    ASSERT_NOT_NULL(text);
    memset(text, 'a', 20000);
    for (int i = 0; i < 3072; i++) text[i] = 'h';
    for (int i = 20000 - 1024; i < 20000; i++) text[i] = 't';
    text[20000] = '\0';
    RunCmdCapture c;
    memset(&c, 0, sizeof c);
    runcmd_cut(text, 20000, 4096, &c);
    ASSERT_EQ((int)c.head_len, 3072);
    ASSERT_EQ((int)c.tail_len, 1024);
    ASSERT_EQ((int)c.omitted_bytes, 15904);
    ASSERT_EQ((int)strlen(c.head), 3072);
    ASSERT_EQ((int)strlen(c.tail), 1024);
    ASSERT_TRUE(c.head[0] == 'h' && c.head[3071] == 'h');
    ASSERT_TRUE(c.tail[0] == 't' && c.tail[1023] == 't');
    ASSERT_EQ((int)c.flags, 0);                    /* the cut sets no flag */
    free(c.head);
    free(c.tail);
    free(text);
    TEST_END();
}

int test_runcmd_cut_multibyte(void)
{
    TEST_BEGIN();
    /* "a" then 7000 euro signs (3 bytes each): both cut points fall inside a
     * character. */
    size_t n = 7000, len = 1 + 3 * n;
    char *text = (char *)malloc(len + 1);
    ASSERT_NOT_NULL(text);
    text[0] = 'a';
    for (size_t i = 0; i < n; i++) memcpy(text + 1 + 3 * i, "\xE2\x82\xAC", 3);
    text[len] = '\0';
    RunCmdCapture c;
    memset(&c, 0, sizeof c);
    runcmd_cut(text, len, 4096, &c);
    ASSERT_NOT_NULL(c.head);
    ASSERT_NOT_NULL(c.tail);
    ASSERT_TRUE(c.head_len < 3072 && c.head_len > 3072 - 4);   /* stepped back */
    ASSERT_TRUE(c.tail_len < 1024 && c.tail_len > 1024 - 4);   /* stepped forward */
    ASSERT_TRUE(utf8_whole(c.head));
    ASSERT_TRUE(utf8_whole(c.tail));
    ASSERT_EQ((int)(c.head_len + c.tail_len + c.omitted_bytes), (int)len);
    ASSERT_EQ((int)strlen(c.head), (int)c.head_len);
    ASSERT_EQ((int)strlen(c.tail), (int)c.tail_len);
    free(c.head);
    free(c.tail);

    /* a four-byte character at both cut points, cap 100: 75 / 25 */
    char four[401];
    for (int i = 0; i < 100; i++) memcpy(four + 4 * i, "\xF0\x9F\x98\x80", 4);
    four[400] = '\0';
    memset(&c, 0, sizeof c);
    runcmd_cut(four, 400, 100, &c);
    ASSERT_TRUE(utf8_whole(c.head) && utf8_whole(c.tail));
    ASSERT_EQ((int)c.head_len, 72);
    ASSERT_EQ((int)c.tail_len, 24);
    ASSERT_EQ((int)(c.head_len + c.tail_len + c.omitted_bytes), 400);
    free(c.head);
    free(c.tail);
    free(text);
    TEST_END();
}

int test_runcmd_cut_combining_marks(void)
{
    TEST_BEGIN();
    /* cap 100: head 75 bytes, tail 25. U+0301 is "\xCC\x81", width 0. */
    char text[401];
    RunCmdCapture c;
    memset(text, 'a', 400);
    text[400] = '\0';

    /* The head cut falls between e (byte 74) and its mark (bytes 75-76):
     * the base goes with its marks, so the head stops before it. */
    text[74] = 'e';
    text[75] = '\xCC';
    text[76] = '\x81';
    memset(&c, 0, sizeof c);
    runcmd_cut(text, 400, 100, &c);
    ASSERT_EQ((int)c.head_len, 74);
    ASSERT_TRUE(utf8_whole(c.head));
    ASSERT_EQ((int)(c.head_len + c.tail_len + c.omitted_bytes), 400);
    free(c.head);
    free(c.tail);

    /* The tail cut falls on the mark itself (byte 375): the tail starts
     * after it, not on a mark with no base. */
    memset(text, 'a', 400);
    text[374] = 'e';
    text[375] = '\xCC';
    text[376] = '\x81';
    memset(&c, 0, sizeof c);
    runcmd_cut(text, 400, 100, &c);
    ASSERT_EQ((int)c.tail_len, 23);
    ASSERT_EQ((int)c.tail[0], 'a');
    ASSERT_EQ((int)(c.head_len + c.tail_len + c.omitted_bytes), 400);
    free(c.head);
    free(c.tail);
    TEST_END();
}

int test_runcmd_cut_replaces_and_edges(void)
{
    TEST_BEGIN();
    RunCmdCapture c;
    memset(&c, 0, sizeof c);
    char big[501];
    memset(big, 'b', 500);
    big[500] = '\0';
    runcmd_cut(big, 500, 100, &c);                 /* head and tail, heap */
    ASSERT_NOT_NULL(c.tail);
    runcmd_cut("short", 5, 100, &c);               /* replaces; SAN checks the frees */
    ASSERT_STR_EQ(c.head, "short");
    ASSERT_NULL(c.tail);
    ASSERT_EQ((int)c.tail_len, 0);
    ASSERT_EQ((int)c.omitted_bytes, 0);
    runcmd_cut("", 0, 100, &c);                    /* empty text: no excerpt */
    ASSERT_NULL(c.head);
    ASSERT_EQ((int)c.head_len, 0);
    runcmd_cut(NULL, 7, 100, &c);                  /* NULL text is empty text */
    ASSERT_NULL(c.head);
    ASSERT_EQ((int)c.omitted_bytes, 0);
    runcmd_cut("x", 1, 100, NULL);                 /* NULL capture: nothing */

    /* a cap of 0 omits it all, with no excerpt */
    runcmd_cut("abc", 3, 0, &c);
    ASSERT_NULL(c.head);
    ASSERT_NULL(c.tail);
    ASSERT_EQ((int)c.omitted_bytes, 3);
    /* a tiny cap: tail 0, head the cap's three quarters */
    runcmd_cut("abcdefgh", 8, 3, &c);
    ASSERT_EQ((int)(c.head_len + c.tail_len + c.omitted_bytes), 8);
    free(c.head);
    free(c.tail);
    TEST_END();
}

int test_runcmd_cut_oom(void)
{
    TEST_BEGIN();
    char *text = (char *)malloc(20001);
    ASSERT_NOT_NULL(text);
    memset(text, 'z', 20000);
    text[20000] = '\0';
    /* the cut allocates head then tail (uncut: one block); fail each in turn */
    for (int at = 1; at <= 2; at++) {
        RunCmdCapture c;
        memset(&c, 0, sizeof c);
        runcmd_cut("old", 3, 100, &c);             /* an excerpt to replace */
        runcmd_set_alloc_for_test(plan_failing_alloc);
        g_plan_alloc_calls = 0;
        g_plan_alloc_fail_at = at;
        runcmd_cut(text, 20000, 4096, &c);
        runcmd_set_alloc_for_test(NULL);
        ASSERT_NULL(c.head);                       /* well-formed: no excerpt... */
        ASSERT_NULL(c.tail);
        ASSERT_EQ((int)c.head_len, 0);
        ASSERT_EQ((int)c.tail_len, 0);
        ASSERT_EQ((int)c.omitted_bytes, 20000);    /* ...and the size says dropped */
        ASSERT_EQ((int)c.flags, 0);
    }
    RunCmdCapture u;
    memset(&u, 0, sizeof u);
    runcmd_set_alloc_for_test(plan_failing_alloc);
    g_plan_alloc_calls = 0;
    g_plan_alloc_fail_at = 1;
    runcmd_cut(text, 100, 4096, &u);               /* the uncut path */
    runcmd_set_alloc_for_test(NULL);
    ASSERT_NULL(u.head);
    ASSERT_EQ((int)u.omitted_bytes, 100);
    free(text);
    TEST_END();
}

/* Feed text to a terminal. */
static void rc_feed(Terminal *t, const char *s)
{
    term_process(t, s, strlen(s));
}

static void cap_free(RunCmdCapture *c)
{
    free(c->head);
    free(c->tail);
    c->head = c->tail = NULL;
}

int test_runcmd_capture_normal(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 40, 100);
    RunCmdCapture c;
    memset(&c, 0, sizeof c);
    rc_feed(t, "$ ");
    runcmd_capture_start(&c, t);
    ASSERT_EQ(c.started, 1);
    ASSERT_EQ((int)c.start_line, 0);
    ASSERT_EQ(c.start_alt, 0);
    rc_feed(t, "ls\r\nout1\r\nout2\r\n$ ");
    ASSERT_EQ(runcmd_capture_take(&c, t, "ls", 4096), 1);
    ASSERT_EQ(c.captured, 1);
    ASSERT_NOT_NULL(c.head);
    ASSERT_STR_EQ(c.head, "out1\nout2");
    ASSERT_EQ((int)c.head_len, 9);
    ASSERT_NULL(c.tail);
    ASSERT_EQ((int)c.omitted_bytes, 0);
    ASSERT_EQ((int)c.flags, 0);
    cap_free(&c);
    term_free(t);
    TEST_END();
}

int test_runcmd_capture_once(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 40, 100);
    RunCmdCapture c;
    memset(&c, 0, sizeof c);
    rc_feed(t, "$ ");
    runcmd_capture_start(&c, t);
    rc_feed(t, "ls\r\nout1\r\n$ ");
    ASSERT_EQ(runcmd_capture_take(&c, t, "ls", 4096), 1);
    char *first = c.head;
    ASSERT_STR_EQ(first, "out1");
    rc_feed(t, "typed\r\nmore output\r\n$ ");     /* keystrokes move the cursor */
    ASSERT_EQ(runcmd_capture_take(&c, t, "ls", 4096), 0);
    ASSERT_TRUE(c.head == first);
    ASSERT_STR_EQ(c.head, "out1");
    ASSERT_EQ((int)c.flags, 0);
    cap_free(&c);
    term_free(t);
    TEST_END();
}

int test_runcmd_capture_reflowed(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 40, 100);
    RunCmdCapture c;
    memset(&c, 0, sizeof c);
    rc_feed(t, "$ ");
    runcmd_capture_start(&c, t);
    rc_feed(t, "ls\r\nout1\r\nout2\r\n$ ");
    ASSERT_TRUE(term_resize(t, 10, 30));
    ASSERT_TRUE(t->reflow_seq != c.start_reflow_seq);
    ASSERT_EQ(runcmd_capture_take(&c, t, "ls", 4096), 1);
    ASSERT_EQ((int)c.flags, (int)RUNCMD_CAP_SCREEN);
    size_t want_len = 0;
    char *want = term_extract_last_n_dup(t, t->rows, &want_len);
    ASSERT_NOT_NULL(want);
    ASSERT_NOT_NULL(c.head);
    ASSERT_STR_EQ(c.head, want);                   /* the screen rows, echo kept */
    ASSERT_TRUE(strstr(c.head, "out1") != NULL);
    free(want);
    cap_free(&c);
    term_free(t);
    TEST_END();
}

int test_runcmd_capture_alt_round_trip(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 40, 100);
    RunCmdCapture c;
    memset(&c, 0, sizeof c);
    rc_feed(t, "$ ");
    runcmd_capture_start(&c, t);
    rc_feed(t, "less f\r\nout1\r\n");
    rc_feed(t, "\x1b[?1049h");
    ASSERT_TRUE(t->alt_screen_active);
    rc_feed(t, "pager text");
    rc_feed(t, "\x1b[?1049l");
    ASSERT_TRUE(!t->alt_screen_active);
    rc_feed(t, "out2\r\n$ ");
    ASSERT_EQ(runcmd_capture_take(&c, t, "less f", 4096), 1);
    ASSERT_EQ((int)c.flags, 0);                    /* the primary range, no flag */
    ASSERT_NOT_NULL(c.head);
    ASSERT_STR_EQ(c.head, "out1\nout2");
    cap_free(&c);
    term_free(t);
    TEST_END();
}

int test_runcmd_capture_inside_alt(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 40, 100);
    RunCmdCapture c;
    memset(&c, 0, sizeof c);
    rc_feed(t, "\x1b[?1049h");                     /* tmux: already on the alternate screen */
    rc_feed(t, "$ ");
    runcmd_capture_start(&c, t);
    ASSERT_EQ(c.start_alt, 1);
    rc_feed(t, "ls\r\nout\r\n$ ");
    ASSERT_EQ(runcmd_capture_take(&c, t, "ls", 4096), 1);
    ASSERT_EQ((int)c.flags, (int)RUNCMD_CAP_SCREEN);
    ASSERT_NOT_NULL(c.head);
    ASSERT_TRUE(strstr(c.head, "out") != NULL);
    ASSERT_TRUE(strstr(c.head, "$ ls") != NULL);   /* the visible rows as they are */
    cap_free(&c);

    /* and the alternate screen turned on during the command */
    RunCmdCapture d;
    memset(&d, 0, sizeof d);
    Terminal *u = term_init(10, 40, 100);
    rc_feed(u, "$ ");
    runcmd_capture_start(&d, u);
    ASSERT_EQ(d.start_alt, 0);
    rc_feed(u, "vi\r\n\x1b[?1049hfile text");
    ASSERT_EQ(runcmd_capture_take(&d, u, "vi", 4096), 1);
    ASSERT_EQ((int)d.flags, (int)RUNCMD_CAP_SCREEN);
    ASSERT_TRUE(d.head && strstr(d.head, "file text") != NULL);
    cap_free(&d);
    term_free(u);
    term_free(t);
    TEST_END();
}

int test_runcmd_capture_region_scroll(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(6, 40, 100);
    RunCmdCapture c;
    memset(&c, 0, sizeof c);
    rc_feed(t, "$ ");
    runcmd_capture_start(&c, t);
    rc_feed(t, "\x1b[1;3r\x1b[3;1H");              /* DECSTBM rows 1-3, cursor to row 3 */
    rc_feed(t, "a\r\nb\r\nc\r\nd\r\n");            /* scrolls the region in place */
    ASSERT_TRUE(t->region_scroll_seq != c.start_region_seq);
    ASSERT_EQ(runcmd_capture_take(&c, t, "ls", 4096), 1);
    ASSERT_EQ((int)c.flags, (int)RUNCMD_CAP_SCREEN);
    ASSERT_NOT_NULL(c.head);
    ASSERT_TRUE(strstr(c.head, "d") != NULL);
    cap_free(&c);
    term_free(t);
    TEST_END();
}

int test_runcmd_capture_cursor_up(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(8, 40, 100);
    RunCmdCapture c;
    memset(&c, 0, sizeof c);
    rc_feed(t, "L0\r\nL1\r\n$ ");
    runcmd_capture_start(&c, t);
    ASSERT_EQ((int)c.start_line, 2);
    rc_feed(t, "clear; ls\r\n\x1b[2J\x1b[Hout");   /* clear, then the listing from row 0 */
    ASSERT_TRUE(term_abs_cursor_line(t) <= c.start_line);   /* end <= start */
    ASSERT_EQ(runcmd_capture_take(&c, t, "clear; ls", 4096), 1);
    ASSERT_EQ((int)c.flags, (int)(RUNCMD_CAP_SCREEN | RUNCMD_CAP_REDRAWN));
    ASSERT_NOT_NULL(c.head);
    ASSERT_TRUE(strstr(c.head, "out") != NULL);
    cap_free(&c);
    term_free(t);

    /* the same on a blank screen: SCREEN and EMPTY, no REDRAWN (nothing there) */
    Terminal *u = term_init(8, 40, 100);
    RunCmdCapture d;
    memset(&d, 0, sizeof d);
    rc_feed(u, "L0\r\nL1\r\n$ ");
    runcmd_capture_start(&d, u);
    rc_feed(u, "\x1b[2J\x1b[H");
    ASSERT_EQ(runcmd_capture_take(&d, u, "cls", 4096), 1);
    ASSERT_EQ((int)d.flags, (int)(RUNCMD_CAP_SCREEN | RUNCMD_CAP_EMPTY));
    ASSERT_NULL(d.head);
    cap_free(&d);
    term_free(u);
    TEST_END();
}

int test_runcmd_capture_scrolled_out(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(5, 40, 50);
    RunCmdCapture c;
    memset(&c, 0, sizeof c);
    rc_feed(t, "$ ");
    runcmd_capture_start(&c, t);
    rc_feed(t, "seq 200\r\n");
    char b[32];
    for (int i = 0; i < 200; i++) {
        int k = snprintf(b, sizeof b, "o%d\r\n", i);
        term_process(t, b, (size_t)k);
    }
    rc_feed(t, "$ ");
    ASSERT_TRUE(t->lines_recycled > 0);
    ASSERT_EQ(runcmd_capture_take(&c, t, "seq 200", 4096), 1);
    ASSERT_EQ((int)c.flags, (int)RUNCMD_CAP_SCROLLED_OUT);
    ASSERT_NOT_NULL(c.head);
    ASSERT_TRUE(strstr(c.head, "o199") != NULL);
    ASSERT_TRUE(strstr(c.head, "o0\n") == NULL);   /* the start is gone */
    cap_free(&c);
    term_free(t);
    TEST_END();
}

int test_runcmd_capture_empty(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 40, 100);
    RunCmdCapture c;
    memset(&c, 0, sizeof c);
    rc_feed(t, "$ ");
    runcmd_capture_start(&c, t);
    rc_feed(t, "true\r\n$ ");                      /* the echo, no output */
    ASSERT_EQ(runcmd_capture_take(&c, t, "true", 4096), 1);
    ASSERT_EQ((int)c.flags, (int)RUNCMD_CAP_EMPTY);
    ASSERT_NULL(c.head);
    ASSERT_NULL(c.tail);
    ASSERT_EQ((int)c.omitted_bytes, 0);
    term_free(t);

    /* blank rows after the echo are trimmed: still EMPTY */
    Terminal *u = term_init(10, 40, 100);
    RunCmdCapture d;
    memset(&d, 0, sizeof d);
    rc_feed(u, "$ ");
    runcmd_capture_start(&d, u);
    rc_feed(u, "echo\r\n\r\n\r\n$ ");
    ASSERT_EQ(runcmd_capture_take(&d, u, "echo", 4096), 1);
    ASSERT_EQ((int)d.flags, (int)RUNCMD_CAP_EMPTY);
    ASSERT_NULL(d.head);
    term_free(u);
    TEST_END();
}

/* The same session with the view scrolled back at start and take. */
static char *scrolled_session(int offset)
{
    Terminal *t = term_init(5, 40, 50);
    char b[16];
    for (int i = 0; i < 12; i++) {
        int k = snprintf(b, sizeof b, "L%d\r\n", i);
        term_process(t, b, (size_t)k);
    }
    rc_feed(t, "$ ");
    t->scrollback_offset = offset;
    RunCmdCapture c;
    memset(&c, 0, sizeof c);
    runcmd_capture_start(&c, t);
    rc_feed(t, "ls\r\nout1\r\nout2\r\n$ ");
    t->scrollback_offset = offset;
    (void)runcmd_capture_take(&c, t, "ls", 4096);
    char *r = c.head ? strdup(c.head) : NULL;
    unsigned f = c.flags;
    cap_free(&c);
    term_free(t);
    if (f != 0u) { free(r); return NULL; }
    return r;
}

int test_runcmd_capture_scrolled_view(void)
{
    TEST_BEGIN();
    char *at0 = scrolled_session(0);
    char *at3 = scrolled_session(3);
    ASSERT_NOT_NULL(at0);
    ASSERT_NOT_NULL(at3);
    ASSERT_STR_EQ(at0, "out1\nout2");
    ASSERT_STR_EQ(at3, at0);
    free(at0);
    free(at3);
    TEST_END();
}

int test_runcmd_capture_not_started(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 40, 100);
    RunCmdCapture c;
    memset(&c, 0, sizeof c);
    rc_feed(t, "$ ls\r\nout\r\n$ ");
    ASSERT_EQ(runcmd_capture_take(&c, t, "ls", 4096), 0);   /* before start */
    ASSERT_EQ(c.captured, 0);
    ASSERT_NULL(c.head);
    ASSERT_EQ(c.flags, 0u);

    runcmd_capture_start(&c, NULL);                         /* no terminal: not started */
    ASSERT_EQ(c.started, 0);
    runcmd_capture_start(NULL, t);                          /* NULL-safe */
    runcmd_capture_start(&c, t);
    ASSERT_EQ(c.started, 1);
    ASSERT_EQ(runcmd_capture_take(&c, NULL, "ls", 4096), 0);   /* no terminal */
    ASSERT_EQ(c.captured, 0);
    ASSERT_EQ(runcmd_capture_take(NULL, t, "ls", 4096), 0);
    ASSERT_EQ(runcmd_capture_take(&c, t, "ls", 4096), 1);      /* and it still can */
    ASSERT_EQ(c.captured, 1);
    cap_free(&c);
    term_free(t);
    TEST_END();
}

/* A cell never yields a control byte, so the capture needs no strip of its
 * own: term_extract writes C0, DEL and C1 cells as spaces. */
int test_runcmd_capture_control_cells(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(6, 40, 100);
    RunCmdCapture c;
    memset(&c, 0, sizeof c);
    rc_feed(t, "$ ");
    runcmd_capture_start(&c, t);
    rc_feed(t, "ls\r\nabcdefgh\r\n$ ");
    /* write control codepoints straight into the output row's cells */
    int logical = 1;
    TermRow *row = t->lines[(t->lines_start + logical) % t->lines_capacity];
    ASSERT_NOT_NULL(row);
    row->cells[1].codepoint = 0x01u;
    row->cells[2].codepoint = 0x1Bu;
    row->cells[3].codepoint = 0x7Fu;
    row->cells[4].codepoint = 0x85u;
    row->cells[5].codepoint = 0x9Fu;
    ASSERT_EQ(runcmd_capture_take(&c, t, "ls", 4096), 1);
    ASSERT_NOT_NULL(c.head);
    ASSERT_STR_EQ(c.head, "a     gh");
    for (const unsigned char *p = (const unsigned char *)c.head; *p; p++)
        ASSERT_TRUE(*p == '\n' || (*p >= 0x20 && *p != 0x7F));
    cap_free(&c);
    term_free(t);
    TEST_END();
}

int test_runcmd_capture_cut_applied(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 200, 5000);
    RunCmdCapture c;
    memset(&c, 0, sizeof c);
    rc_feed(t, "$ ");
    runcmd_capture_start(&c, t);
    rc_feed(t, "big\r\n");
    char b[32];
    size_t total = 0;
    for (int i = 0; i < 400; i++) {
        int k = snprintf(b, sizeof b, "line %04d\r\n", i);
        term_process(t, b, (size_t)k);
        total += (size_t)k - 1;                    /* the \n between rows, the \r is not stored */
    }
    rc_feed(t, "$ ");
    ASSERT_EQ(runcmd_capture_take(&c, t, "big", 1000), 1);
    ASSERT_EQ((int)c.flags, 0);
    ASSERT_NOT_NULL(c.head);
    ASSERT_NOT_NULL(c.tail);
    ASSERT_EQ((int)c.head_len, 750);
    ASSERT_EQ((int)c.tail_len, 250);
    ASSERT_TRUE(c.omitted_bytes > 0);
    ASSERT_TRUE(strncmp(c.head, "line 0000\n", 10) == 0);
    ASSERT_TRUE(strstr(c.tail, "line 0399") != NULL);
    ASSERT_EQ((int)(c.head_len + c.tail_len + c.omitted_bytes), (int)(total - 1));
    cap_free(&c);
    term_free(t);
    TEST_END();
}

/* Spec 10: "less then q keeps the output before it". Scrolling the alternate
 * screen is not a region scroll of the primary ring. */
int test_runcmd_capture_alt_scroll_keeps_range(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 40, 100);
    RunCmdCapture c;
    memset(&c, 0, sizeof c);
    rc_feed(t, "$ ");
    runcmd_capture_start(&c, t);
    rc_feed(t, "less f\r\nout1\r\n");
    rc_feed(t, "\x1b[?1049h");
    char b[16];
    for (int i = 0; i < 25; i++) {                 /* scrolls the alternate screen */
        int k = snprintf(b, sizeof b, "pg%d\r\n", i);
        term_process(t, b, (size_t)k);
    }
    rc_feed(t, "\x1b[?1049l");
    rc_feed(t, "out2\r\n$ ");
    ASSERT_EQ((int)t->region_scroll_seq, (int)c.start_region_seq);
    ASSERT_EQ(runcmd_capture_take(&c, t, "less f", 4096), 1);
    ASSERT_EQ((int)c.flags, 0);
    ASSERT_NOT_NULL(c.head);
    ASSERT_STR_EQ(c.head, "out1\nout2");
    cap_free(&c);
    term_free(t);
    TEST_END();
}

/* The alternate screen on at the start only: still SCREEN (spec 10). */
int test_runcmd_capture_alt_at_start_only(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 40, 100);
    RunCmdCapture c;
    memset(&c, 0, sizeof c);
    rc_feed(t, "P1\r\n");
    rc_feed(t, "\x1b[?1049h$ ");
    runcmd_capture_start(&c, t);
    ASSERT_EQ(c.start_alt, 1);
    rc_feed(t, "ls\r\nout\r\n\x1b[?1049l");
    ASSERT_TRUE(!t->alt_screen_active);
    ASSERT_EQ(runcmd_capture_take(&c, t, "ls", 4096), 1);
    ASSERT_EQ((int)c.flags, (int)RUNCMD_CAP_SCREEN);
    ASSERT_TRUE(c.head && strstr(c.head, "P1") != NULL);
    cap_free(&c);
    term_free(t);
    TEST_END();
}

/* An allocation failure while taking is "dropped", never "no output". */
int test_runcmd_capture_take_oom(void)
{
    TEST_BEGIN();
    /* g_alloc call 1 is the cursor row's text, 2 the cut's head, 3 its tail */
    for (int at = 2; at <= 3; at++) {
        Terminal *t = term_init(10, 200, 5000);
        RunCmdCapture c;
        memset(&c, 0, sizeof c);
        rc_feed(t, "$ ");
        runcmd_capture_start(&c, t);
        rc_feed(t, "big\r\n");
        char b[32];
        for (int i = 0; i < 400; i++) {
            int k = snprintf(b, sizeof b, "line %04d\r\n", i);
            term_process(t, b, (size_t)k);
        }
        rc_feed(t, "$ ");
        runcmd_set_alloc_for_test(plan_failing_alloc);   /* the cut's head, then its tail */
        g_plan_alloc_calls = 0;
        g_plan_alloc_fail_at = at;
        ASSERT_EQ(runcmd_capture_take(&c, t, "big", 1000), 1);
        runcmd_set_alloc_for_test(NULL);
        ASSERT_EQ(c.captured, 1);
        ASSERT_NULL(c.head);
        ASSERT_NULL(c.tail);
        ASSERT_EQ((int)c.omitted_bytes, 3999);
        ASSERT_EQ((int)(c.flags & RUNCMD_CAP_EMPTY), 0);
        ASSERT_EQ((int)c.flags, 0);
        term_free(t);
    }
    TEST_END();
}

/* The take's OOM test for the screen reader rests on this: a one-row probe
 * writes a byte exactly when term_extract_last_n_dup finds content. */
int test_runcmd_capture_probe_matches_dup(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(6, 20, 50);
    char probe[8];
    size_t len = 0;
    char *s = term_extract_last_n_dup(t, t->rows, &len);        /* blank */
    ASSERT_NULL(s);
    ASSERT_EQ((int)term_extract_last_n(t, t->rows, probe, sizeof probe), 0);
    rc_feed(t, "\xF0\x9F\x98\x80");                             /* one 4-byte glyph */
    s = term_extract_last_n_dup(t, t->rows, &len);
    ASSERT_NOT_NULL(s);
    ASSERT_TRUE(term_extract_last_n(t, t->rows, probe, sizeof probe) > 0);
    free(s);
    rc_feed(t, "\r\n\r\n \x1b[1;31m\xE2\x82\xAC\xE2\x82\xAC\xE2\x82\xAC\xE2\x82\xAC\xE2\x82\xAC");
    s = term_extract_last_n_dup(t, t->rows, &len);
    ASSERT_NOT_NULL(s);
    ASSERT_TRUE(term_extract_last_n(t, t->rows, probe, sizeof probe) > 0);
    free(s);
    rc_feed(t, "\x1b[2J");                                      /* cleared: blank again */
    s = term_extract_last_n_dup(t, t->rows, &len);
    ASSERT_EQ(s == NULL, term_extract_last_n(t, t->rows, probe, sizeof probe) == 0);
    free(s);
    term_free(t);
    TEST_END();
}

/* ---- Results, notes, fit, aging (Task B8) --------------------------------- */

#include "ai_agentic.h"
#include "ai_conv_guard.h"
#include "ai_data_block.h"
#include "tool_decision.h"

#define NOTE_OTHER_TOOL \
    "not run: a reply that calls run_command may call no other tool; call it again in a reply of its own"
#define NOTE_STOP "stopped by the user; do not run it again unless the user asks"
#define NOTE_SCREEN \
    "the screen changed while the command ran; this is the screen as it ended"
#define NOTE_SCROLLED "the start of the output scrolled out of the terminal's history"

static char *rc_dup(const char *s)
{
    size_t n = strlen(s);
    char *p = (char *)malloc(n + 1);
    if (p) memcpy(p, s, n + 1);
    return p;
}

/* n valid run_command calls "r0".."r<n-1>", planned. */
static RunCmdReply *plan_runs(int n)
{
    AiToolCall *c = (AiToolCall *)calloc((size_t)n, sizeof(*c));
    if (!c) return NULL;
    for (int i = 0; i < n; i++) {
        char id[16];
        snprintf(id, sizeof(id), "r%d", i);
        set_call(&c[i], id, RUNCMD_TOOL_NAME, "{\"command\":\"cmd\"}");
    }
    RunCmdReply *r = runcmd_plan(c, n);
    free(c);
    return r;
}

/* Queue of n entries, entry i with status st[i]; call i gets entry i. */
static void queue_of(ApprovalQueue *q, RunCmdReply *r, const ApprovalStatus *st, int n)
{
    chat_approval_init(q);
    q->count = n;
    for (int i = 0; i < n; i++) {
        q->entries[i].status = st[i];
        snprintf(q->entries[i].command, sizeof(q->entries[i].command), "cmd");
        r->calls[i].entry = i;
    }
}

static void cap_excerpt(RunCmdCall *c, const char *head, const char *tail,
                        size_t omitted, unsigned flags)
{
    c->cap.started = 1;
    c->cap.captured = 1;
    c->cap.head = head ? rc_dup(head) : NULL;
    c->cap.head_len = head ? strlen(head) : 0;
    c->cap.tail = tail ? rc_dup(tail) : NULL;
    c->cap.tail_len = tail ? strlen(tail) : 0;
    c->cap.omitted_bytes = omitted;
    c->cap.flags = flags;
}

static void free_results(AiToolResult *res, int n)
{
    for (int i = 0; i < n; i++) free(res[i].content);
}

int test_runcmd_results_every_row(void)
{
    TEST_BEGIN();
    AiToolCall c[9];
    for (int i = 0; i < 7; i++) {
        char id[16];
        snprintf(id, sizeof(id), "r%d", i);
        set_call(&c[i], id, RUNCMD_TOOL_NAME, "{\"command\":\"cmd\"}");
    }
    set_call(&c[7], "bad", RUNCMD_TOOL_NAME, "{}");
    set_call(&c[8], "other", "doc_search", "{\"query\":\"q\"}");
    RunCmdReply *r = runcmd_plan(c, 9);
    ASSERT_NOT_NULL(r);
    r->calls[6].kind = RUNCMD_KIND_OVER_CAP;           /* valid, past the slots */
    const ApprovalStatus st[5] = { APPROVE_COMPLETED, APPROVE_DENIED, APPROVE_BLOCKED,
                                   APPROVE_APPROVED, APPROVE_PENDING };
    ApprovalQueue q;
    queue_of(&q, r, st, 5);                            /* call 5: entry -1 */
    cap_excerpt(&r->calls[0], "hello\n", NULL, 0, 0);

    AiToolResult res[9];
    ASSERT_EQ(runcmd_build_results(r, &q, RUNCMD_CAUSE_SETTLED, res), 9);
    const char *want[9] = {
        "ran",
        "not run (denied)",
        "not run (blocked by policy: above the command policy ceiling)",
        "cancelled before it was sent (the batch finished)",
        "not run (the batch finished without it)",
        "not run (refused by the approval queue)",
        "not run (too many commands in one reply; at most 16)",
        NULL,                                          /* runcmd_parse_error */
        NOTE_OTHER_TOOL };
    for (int i = 0; i < 9; i++) {
        ASSERT_STR_EQ(res[i].tool_use_id, r->calls[i].tool_use_id);
        ASSERT_TRUE(strlen(res[i].tool_note) < AI_TOOL_PART_NOTE_MAX);
        ASSERT_EQ(res[i].was_truncated, 0);
        if (i != 0) { ASSERT_NULL(res[i].content); ASSERT_EQ((int)res[i].content_len, 0); }
        ASSERT_EQ(res[i].is_error, (i == 7 || i == 8) ? 1 : 0);
        ASSERT_STR_EQ(res[i].tool_note, want[i] ? want[i] : runcmd_parse_error(RUNCMD_PARSE_NO_COMMAND));
    }
    ASSERT_NOT_NULL(res[0].content);
    ASSERT_STR_EQ(res[0].content, "hello\n");
    ASSERT_EQ((int)res[0].content_len, 6);
    ASSERT_EQ((int)res[0].omit_at, 0);
    ASSERT_EQ((int)res[0].omitted_bytes, 0);
    free_results(res, 9);
    runcmd_reply_free(r);
    TEST_END();
}

int test_runcmd_results_executing_each_cause(void)
{
    TEST_BEGIN();
    static const struct { RunCmdCause cause; const char *reason; } rows[] = {
        { RUNCMD_CAUSE_STOP, NOTE_STOP },
        { RUNCMD_CAUSE_TAB_SWITCH, "the user switched tabs" },
        { RUNCMD_CAUSE_SESSION_ENDED, "the session ended" },
        { RUNCMD_CAUSE_PANEL_CLOSED, "the AI panel was closed" },
        { RUNCMD_CAUSE_TIMEOUT, "the terminal did not show a prompt in time" } };
    for (size_t k = 0; k < sizeof(rows) / sizeof(rows[0]); k++) {
        RunCmdReply *r = plan_runs(1);
        ASSERT_NOT_NULL(r);
        const ApprovalStatus st[1] = { APPROVE_EXECUTING };
        ApprovalQueue q;
        queue_of(&q, r, st, 1);
        cap_excerpt(&r->calls[0], "rows so far", NULL, 0, 0);
        AiToolResult res[1];
        ASSERT_EQ(runcmd_build_results(r, &q, rows[k].cause, res), 1);
        char want[300];
        snprintf(want, sizeof(want),
                 "the panel stopped waiting; the command may still be running (%s)",
                 rows[k].reason);
        ASSERT_STR_EQ(res[0].tool_note, want);
        ASSERT_STR_EQ(res[0].content, "rows so far");
        ASSERT_EQ(res[0].is_error, 0);
        if (rows[k].cause == RUNCMD_CAUSE_STOP)
            ASSERT_NOT_NULL(strstr(res[0].tool_note, "do not run it again"));
        free_results(res, 1);
        runcmd_reply_free(r);
    }
    /* Retry: it ran, and the panel stopped waiting */
    RunCmdReply *r = plan_runs(2);
    ASSERT_NOT_NULL(r);
    const ApprovalStatus st[2] = { APPROVE_EXECUTING, APPROVE_PENDING };
    ApprovalQueue q;
    queue_of(&q, r, st, 2);
    cap_excerpt(&r->calls[0], "partial", NULL, 0, 0);
    AiToolResult res[2];
    ASSERT_EQ(runcmd_build_results(r, &q, RUNCMD_CAUSE_RETRY, res), 2);
    ASSERT_STR_EQ(res[0].tool_note,
        "ran; the panel stopped waiting; the command may still be running (the user retried)");
    ASSERT_STR_EQ(res[0].content, "partial");
    ASSERT_STR_EQ(res[1].tool_note, "not run (the user retried)");
    free_results(res, 2);
    runcmd_reply_free(r);

    /* APPROVED, never sent: Retry and the timeout/tab switch causes */
    r = plan_runs(1);
    const ApprovalStatus st1[1] = { APPROVE_APPROVED };
    queue_of(&q, r, st1, 1);
    AiToolResult one[1];
    ASSERT_EQ(runcmd_build_results(r, &q, RUNCMD_CAUSE_RETRY, one), 1);
    ASSERT_STR_EQ(one[0].tool_note, "not run (the user retried)");
    ASSERT_EQ(runcmd_build_results(r, &q, RUNCMD_CAUSE_TAB_SWITCH, one), 1);
    ASSERT_STR_EQ(one[0].tool_note, "cancelled before it was sent (the user switched tabs)");
    ASSERT_EQ(runcmd_build_results(r, &q, RUNCMD_CAUSE_TIMEOUT, one), 1);
    ASSERT_STR_EQ(one[0].tool_note,
        "cancelled before it was sent (the terminal did not show a prompt in time)");
    runcmd_reply_free(r);
    TEST_END();
}

int test_runcmd_results_typed_new_chat(void)
{
    TEST_BEGIN();
    RunCmdReply *r = plan_runs(2);
    ASSERT_NOT_NULL(r);
    const ApprovalStatus st[2] = { APPROVE_PENDING, APPROVE_BLOCKED };
    ApprovalQueue q;
    queue_of(&q, r, st, 2);
    AiToolResult res[2];
    ASSERT_EQ(runcmd_build_results(r, &q, RUNCMD_CAUSE_TYPED, res), 2);
    ASSERT_STR_EQ(res[0].tool_note, "not run (the user sent a new message instead)");
    ASSERT_STR_EQ(res[1].tool_note, "not run (the user sent a new message instead)");
    ASSERT_EQ(runcmd_build_results(r, &q, RUNCMD_CAUSE_NEW_CHAT, res), 2);
    ASSERT_STR_EQ(res[0].tool_note, "not run (never decided)");
    ASSERT_EQ(runcmd_build_results(r, &q, RUNCMD_CAUSE_EVICTED, res), 2);
    ASSERT_STR_EQ(res[0].tool_note, "not run (never decided)");
    /* a ceiling block stays a ceiling block unless the user typed instead */
    ASSERT_STR_EQ(res[1].tool_note,
                  "not run (blocked by policy: above the command policy ceiling)");
    runcmd_reply_free(r);
    TEST_END();
}

int test_runcmd_results_whole_reply(void)
{
    TEST_BEGIN();
    AiToolCall c[4];
    set_call(&c[0], "a", RUNCMD_TOOL_NAME, "{\"command\":\"ls\"}");
    set_call(&c[1], "b", RUNCMD_TOOL_NAME, "{\"command\":\"pwd\"}");
    set_call(&c[2], "bad", RUNCMD_TOOL_NAME, "{}");
    set_call(&c[3], "other", "doc_search", "{\"query\":\"q\"}");
    RunCmdReply *r = runcmd_plan(c, 4);
    ASSERT_NOT_NULL(r);
    AiToolResult res[4];

    ASSERT_EQ(runcmd_build_results(r, NULL, RUNCMD_CAUSE_SET_FULL, res), 4);
    ASSERT_STR_EQ(res[0].tool_note, "not run (too many pending cards)");
    ASSERT_STR_EQ(res[1].tool_note, "not run (too many pending cards)");
    ASSERT_STR_EQ(res[2].tool_note, runcmd_parse_error(RUNCMD_PARSE_NO_COMMAND));
    ASSERT_EQ(res[2].is_error, 1);
    ASSERT_STR_EQ(res[3].tool_note, NOTE_OTHER_TOOL);
    ASSERT_EQ(res[0].is_error, 0);

    ASSERT_EQ(runcmd_build_results(r, NULL, RUNCMD_CAUSE_SESSION_GONE, res), 4);
    ASSERT_STR_EQ(res[0].tool_note, "not run (session ended)");
    ASSERT_STR_EQ(res[1].tool_note, "not run (session ended)");
    ASSERT_STR_EQ(res[2].tool_note, runcmd_parse_error(RUNCMD_PARSE_NO_COMMAND));
    runcmd_reply_free(r);

    /* NO_SLOT: only calls with their own rows exist */
    r = runcmd_plan(&c[2], 2);
    ASSERT_NOT_NULL(r);
    ASSERT_EQ(r->n_slot, 0);
    ASSERT_EQ(runcmd_build_results(r, NULL, RUNCMD_CAUSE_NO_SLOT, res), 2);
    ASSERT_STR_EQ(res[0].tool_note, runcmd_parse_error(RUNCMD_PARSE_NO_COMMAND));
    ASSERT_EQ(res[0].is_error, 1);
    ASSERT_STR_EQ(res[1].tool_note, NOTE_OTHER_TOOL);
    ASSERT_EQ(res[1].is_error, 1);
    runcmd_reply_free(r);

    ASSERT_EQ(runcmd_build_results(NULL, NULL, RUNCMD_CAUSE_SETTLED, res), -1);
    TEST_END();
}

int test_runcmd_results_no_queue(void)
{
    TEST_BEGIN();
    RunCmdReply *r = plan_runs(2);
    ASSERT_NOT_NULL(r);
    AiToolResult res[2];
    /* no queue: a SLOT call has nothing to be looked up in, under any ordinary cause */
    static const RunCmdCause causes[] = { RUNCMD_CAUSE_SETTLED, RUNCMD_CAUSE_TYPED,
                                          RUNCMD_CAUSE_STOP, RUNCMD_CAUSE_NO_SLOT };
    for (size_t k = 0; k < sizeof(causes) / sizeof(causes[0]); k++) {
        r->calls[0].entry = 0;
        r->calls[1].entry = -1;
        ASSERT_EQ(runcmd_build_results(r, NULL, causes[k], res), 2);
        ASSERT_STR_EQ(res[0].tool_note, "not run (refused by the approval queue)");
        ASSERT_STR_EQ(res[1].tool_note, "not run (refused by the approval queue)");
        ASSERT_EQ(res[0].is_error, 0);
        ASSERT_NULL(res[0].content);
    }
    /* an entry past the queue's count is the same */
    ApprovalQueue q;
    chat_approval_init(&q);
    q.count = 1;
    q.entries[0].status = APPROVE_DENIED;
    r->calls[0].entry = 0;
    r->calls[1].entry = 1;
    ASSERT_EQ(runcmd_build_results(r, &q, RUNCMD_CAUSE_SETTLED, res), 2);
    ASSERT_STR_EQ(res[0].tool_note, "not run (denied)");
    ASSERT_STR_EQ(res[1].tool_note, "not run (refused by the approval queue)");
    r->calls[1].entry = 99;
    ASSERT_EQ(runcmd_build_results(r, &q, RUNCMD_CAUSE_TYPED, res), 2);
    ASSERT_STR_EQ(res[1].tool_note, "not run (refused by the approval queue)");
    runcmd_reply_free(r);
    TEST_END();
}

int test_runcmd_no_slot_does_not_relaunch(void)
{
    TEST_BEGIN();
    ASSERT_EQ(runcmd_cause_relaunches(RUNCMD_CAUSE_NO_SLOT), 0);
    ASSERT_EQ(runcmd_cause_relaunches(RUNCMD_CAUSE_DECIDED), 0);
    ASSERT_EQ(runcmd_cause_relaunches(RUNCMD_CAUSE_STOP), 0);
    TEST_END();
}

int test_runcmd_results_capture_notes(void)
{
    TEST_BEGIN();
    RunCmdReply *r = plan_runs(7);
    ASSERT_NOT_NULL(r);
    const ApprovalStatus st[7] = { APPROVE_COMPLETED, APPROVE_COMPLETED, APPROVE_COMPLETED,
        APPROVE_COMPLETED, APPROVE_COMPLETED, APPROVE_COMPLETED, APPROVE_COMPLETED };
    ApprovalQueue q;
    queue_of(&q, r, st, 7);
    cap_excerpt(&r->calls[0], "screen text", NULL, 0, RUNCMD_CAP_SCREEN);          /* resize or alt screen */
    cap_excerpt(&r->calls[1], "ab", "yz", 41213, RUNCMD_CAP_SCROLLED_OUT);          /* scrolled out + cut */
    cap_excerpt(&r->calls[2], NULL, NULL, 0, RUNCMD_CAP_EMPTY);                     /* nothing */
    cap_excerpt(&r->calls[3], NULL, NULL, 900, 0);                                  /* cut OOM (ruling R31) */
    cap_excerpt(&r->calls[4], "a", NULL, 5, 0);                                     /* a cap under 4: no tail */
    cap_excerpt(&r->calls[5], NULL, NULL, 0, RUNCMD_CAP_SCREEN | RUNCMD_CAP_REDRAWN | RUNCMD_CAP_EMPTY);
    cap_excerpt(&r->calls[6], NULL, NULL, 0, RUNCMD_CAP_SCREEN);                    /* read OOM, screen */
    AiToolResult res[7];
    ASSERT_EQ(runcmd_build_results(r, &q, RUNCMD_CAUSE_SETTLED, res), 7);

    ASSERT_STR_EQ(res[0].tool_note, "ran; " NOTE_SCREEN);
    ASSERT_STR_EQ(res[0].content, "screen text");

    ASSERT_STR_EQ(res[1].tool_note, "ran; " NOTE_SCROLLED
                  "; output cut: 41213 bytes omitted from the middle");
    ASSERT_STR_EQ(res[1].content, "abyz");
    ASSERT_EQ((int)res[1].content_len, 4);
    ASSERT_EQ((int)res[1].omit_at, 2);
    ASSERT_EQ((int)res[1].omitted_bytes, 41213);

    ASSERT_STR_EQ(res[2].tool_note, "ran; no output on the screen");
    ASSERT_NULL(res[2].content);

    ASSERT_STR_EQ(res[3].tool_note, "ran; output dropped: Nutshell ran out of memory");
    ASSERT_NULL(res[3].content);
    ASSERT_EQ((int)res[3].omitted_bytes, 0);

    ASSERT_STR_EQ(res[4].tool_note, "ran; output cut: 5 bytes omitted from the middle");
    ASSERT_STR_EQ(res[4].content, "a");
    ASSERT_EQ((int)res[4].omit_at, 1);
    ASSERT_EQ((int)res[4].omitted_bytes, 5);

    ASSERT_STR_EQ(res[5].tool_note, "ran; " NOTE_SCREEN "; no output on the screen");
    ASSERT_STR_EQ(res[6].tool_note, "ran; " NOTE_SCREEN "; output dropped: Nutshell ran out of memory");
    free_results(res, 7);
    runcmd_reply_free(r);
    TEST_END();
}

int test_runcmd_results_copy_oom(void)
{
    TEST_BEGIN();
    for (int at = 1; at <= 2; at++) {
        RunCmdReply *r = plan_runs(2);
        ASSERT_NOT_NULL(r);
        const ApprovalStatus st[2] = { APPROVE_COMPLETED, APPROVE_COMPLETED };
        ApprovalQueue q;
        queue_of(&q, r, st, 2);
        cap_excerpt(&r->calls[0], "one", NULL, 0, 0);
        cap_excerpt(&r->calls[1], "two", "end", 9, 0);
        AiToolResult res[2];
        runcmd_set_alloc_for_test(plan_failing_alloc);
        g_plan_alloc_calls = 0;
        g_plan_alloc_fail_at = at;
        int n = runcmd_build_results(r, &q, RUNCMD_CAUSE_SETTLED, res);
        runcmd_set_alloc_for_test(NULL);
        ASSERT_EQ(n, 2);                                         /* both calls still answered */
        int lost = at - 1;
        ASSERT_NULL(res[lost].content);
        ASSERT_STR_EQ(res[lost].tool_note, "ran; output dropped: Nutshell ran out of memory");
        ASSERT_NOT_NULL(res[1 - lost].content);
        ASSERT_TRUE(strncmp(res[1 - lost].tool_note, "ran", 3) == 0);
        free_results(res, 2);
        runcmd_reply_free(r);
    }
    TEST_END();
}

int test_runcmd_note_fits_512(void)
{
    TEST_BEGIN();
    RunCmdReply *r = plan_runs(2);
    ASSERT_NOT_NULL(r);
    const ApprovalStatus st[2] = { APPROVE_EXECUTING, APPROVE_EXECUTING };
    ApprovalQueue q;
    queue_of(&q, r, st, 2);
    cap_excerpt(&r->calls[0], "head", "tail", (size_t)123456789,
                RUNCMD_CAP_SCROLLED_OUT | RUNCMD_CAP_SCREEN);
    cap_excerpt(&r->calls[1], "head", "tail", (size_t)123456789,
                RUNCMD_CAP_SCROLLED_OUT | RUNCMD_CAP_SCREEN);
    AiToolResult res[2];
    ASSERT_EQ(runcmd_build_results(r, &q, RUNCMD_CAUSE_STOP, res), 2);
    size_t n = strlen(res[0].tool_note);
    ASSERT_TRUE(n < AI_TOOL_PART_NOTE_MAX);
    ASSERT_TRUE(n > 200);
    ASSERT_NOT_NULL(strstr(res[0].tool_note, NOTE_STOP));
    ASSERT_NOT_NULL(strstr(res[0].tool_note, NOTE_SCROLLED));
    ASSERT_NOT_NULL(strstr(res[0].tool_note, "output cut: 123456789 bytes omitted from the middle"));
    free_results(res, 2);
    ASSERT_EQ(runcmd_build_results(r, &q, RUNCMD_CAUSE_RETRY, res), 2);
    ASSERT_TRUE(strlen(res[0].tool_note) < AI_TOOL_PART_NOTE_MAX);
    free_results(res, 2);
    runcmd_reply_free(r);
    TEST_END();
}

int test_runcmd_cause_tables(void)
{
    TEST_BEGIN();
    static const struct { RunCmdCause c; int relaunch, appends; } t[] = {
        { RUNCMD_CAUSE_SETTLED, 1, 1 },      { RUNCMD_CAUSE_DECIDED, 0, 1 },
        { RUNCMD_CAUSE_TIMEOUT, 1, 1 },      { RUNCMD_CAUSE_RETRY, 1, 1 },
        { RUNCMD_CAUSE_NOT_SENT, 1, 1 },
        { RUNCMD_CAUSE_STOP, 0, 1 },         { RUNCMD_CAUSE_TAB_SWITCH, 0, 1 },
        { RUNCMD_CAUSE_SESSION_ENDED, 0, 1 }, { RUNCMD_CAUSE_TYPED, 0, 1 },
        { RUNCMD_CAUSE_NEW_CHAT, 0, 0 },     { RUNCMD_CAUSE_SESSION_CLOSED, 0, 0 },
        { RUNCMD_CAUSE_PANEL_CLOSED, 0, 1 }, { RUNCMD_CAUSE_EVICTED, 0, 1 },
        { RUNCMD_CAUSE_NO_SLOT, 0, 1 },      { RUNCMD_CAUSE_SESSION_GONE, 0, 1 },
        { RUNCMD_CAUSE_SET_FULL, 0, 1 } };
    for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
        ASSERT_EQ(runcmd_cause_relaunches(t[i].c), t[i].relaunch);
        ASSERT_EQ(runcmd_cause_appends(t[i].c), t[i].appends);
    }
    /* the APPROVED-never-sent note at Stop (spec decision 13) */
    RunCmdReply *r = plan_runs(2);
    ASSERT_NOT_NULL(r);
    const ApprovalStatus st[2] = { APPROVE_APPROVED, APPROVE_PENDING };
    ApprovalQueue q;
    queue_of(&q, r, st, 2);
    AiToolResult res[2];
    ASSERT_EQ(runcmd_build_results(r, &q, RUNCMD_CAUSE_STOP, res), 2);
    ASSERT_STR_EQ(res[0].tool_note, "not run: " NOTE_STOP);
    ASSERT_STR_EQ(res[1].tool_note, "not run: " NOTE_STOP);
    runcmd_reply_free(r);
    TEST_END();
}

#include "json_validate.h"

#define FRAME_DELIM "----nutshell-data-00000000000000dd"      /* 34 bytes, as ai_delim_make makes */

/* The JSON-escaped size of what the body carries for one result, measured by
 * building it (runcmd_frame_result with a real delimiter). */
static size_t emitted_escaped(const AiToolResult *r)
{
    AiToolPart p;
    memset(&p, 0, sizeof(p));
    snprintf(p.tool_name, sizeof(p.tool_name), RUNCMD_TOOL_NAME);
    snprintf(p.tool_note, sizeof(p.tool_note), "%s", r->tool_note);
    p.content = r->content;
    p.content_len = r->content_len;
    p.omit_at = r->omit_at;
    p.omitted_bytes = r->omitted_bytes;
    size_t n = 0, e = 0;
    char *f = runcmd_frame_result(&p, FRAME_DELIM, &n);
    if (!f) return 0;
    for (size_t i = 0; i < n; i++) e += json_escaped_byte_len((unsigned char)f[i]);
    free(f);
    return e;
}

/* n results of len bytes of 'x' (a line break every 64), uncut. */
static void fill_results(AiToolResult *res, int n, size_t len)
{
    memset(res, 0, (size_t)n * sizeof(*res));
    for (int i = 0; i < n; i++) {
        res[i].content = (char *)malloc(len + 1);
        for (size_t k = 0; k < len; k++) res[i].content[k] = (k % 64 == 63) ? 'y' : 'x';
        res[i].content[len] = '\0';
        res[i].content_len = len;
        snprintf(res[i].tool_note, sizeof(res[i].tool_note), "ran");
    }
}

static size_t sum_escaped(const AiToolResult *res, int n)
{
    size_t sum = 0;
    for (int i = 0; i < n; i++) sum += emitted_escaped(&res[i]);   /* the fill is plain ASCII */
    return sum;
}

int test_runcmd_fit_to_notes(void)
{
    TEST_BEGIN();
    AiToolResult res[4];
    size_t budget = runcmd_budget(AI_BODY_MAX, 0);
    ASSERT_EQ((int)budget, AI_BODY_MAX - RUNCMD_BODY_HEADROOM);

    /* already fits: nothing touched */
    fill_results(res, 4, 1000);
    ASSERT_EQ(runcmd_fit(res, 4, 1000, budget), 0);
    ASSERT_EQ((int)res[0].content_len, 1000);
    ASSERT_EQ((int)res[0].omitted_bytes, 0);
    ASSERT_STR_EQ(res[0].tool_note, "ran");
    free_results(res, 4);

    /* 8 KiB over the line: halved until within the budget */
    fill_results(res, 4, 16384);
    size_t estimate = AI_BODY_MAX - 40000;
    int h = runcmd_fit(res, 4, estimate, budget);
    ASSERT_TRUE(h >= 1);
    ASSERT_TRUE(estimate + sum_escaped(res, 4) <= budget);
    for (int i = 0; i < 4; i++) {
        ASSERT_NOT_NULL(res[i].content);
        ASSERT_TRUE(res[i].content_len > 0);
        ASSERT_EQ((int)(res[i].content_len + res[i].omitted_bytes), 16384);
        ASSERT_TRUE(res[i].omit_at > 0 && res[i].omit_at <= res[i].content_len);
        char want[96];
        snprintf(want, sizeof(want), "ran; output cut: %zu bytes omitted from the middle",
                 res[i].omitted_bytes);
        ASSERT_STR_EQ(res[i].tool_note, want);                  /* the number follows the halving */
        /* the head still starts the output, the tail still ends it */
        ASSERT_EQ(res[i].content[0], 'x');
        ASSERT_EQ(res[i].content[res[i].content_len - 1],
                  (16384 - 1) % 64 == 63 ? 'y' : 'x');
    }
    free_results(res, 4);

    /* no room at all: every excerpt goes, a note says so */
    fill_results(res, 4, 16384);
    h = runcmd_fit(res, 4, AI_BODY_MAX, budget);
    ASSERT_TRUE(h >= 1);
    for (int i = 0; i < 4; i++) {
        ASSERT_NULL(res[i].content);
        ASSERT_EQ((int)res[i].content_len, 0);
        ASSERT_EQ((int)res[i].omit_at, 0);
        ASSERT_EQ((int)res[i].omitted_bytes, 0);
        ASSERT_STR_EQ(res[i].tool_note, "ran; output dropped: no room left in this conversation");
    }

    /* a result with no excerpt gets no fit note; a pre-cut one keeps cutting */
    memset(res, 0, sizeof(res));
    snprintf(res[0].tool_note, sizeof(res[0].tool_note), "not run (denied)");
    res[1].content = rc_dup("HEADtail");
    res[1].content_len = 8;
    res[1].omit_at = 4;
    res[1].omitted_bytes = 100;
    snprintf(res[1].tool_note, sizeof(res[1].tool_note),
             "ran; output cut: 100 bytes omitted from the middle");
    ASSERT_EQ(runcmd_fit(res, 2, 0, budget), 0);
    ASSERT_STR_EQ(res[1].content, "HEADtail");
    /* one halving brings it within the budget: head "HE", tail "il". The
     * room is what that state emits (framing and notes included), measured
     * by building the frame, not by the function under test. */
    AiToolResult after[2];
    memset(after, 0, sizeof(after));
    snprintf(after[0].tool_note, sizeof(after[0].tool_note), "not run (denied)");
    after[1].content_len = 4;
    after[1].omit_at = 2;
    after[1].omitted_bytes = 104;
    snprintf(after[1].tool_note, sizeof(after[1].tool_note),
             "ran; output cut: 104 bytes omitted from the middle");
    char *keep = rc_dup("HEil");
    after[1].content = keep;
    size_t room = emitted_escaped(&after[0]) + emitted_escaped(&after[1]);
    free(keep);
    ASSERT_EQ(runcmd_fit(res, 2, budget - room, budget), 1);
    ASSERT_STR_EQ(res[0].tool_note, "not run (denied)");     /* no excerpt: no fit note, no change */
    ASSERT_NOT_NULL(res[1].content);
    ASSERT_STR_EQ(res[1].content, "HEil");
    ASSERT_EQ((int)res[1].omit_at, 2);
    ASSERT_EQ((int)res[1].omitted_bytes, 104);
    ASSERT_STR_EQ(res[1].tool_note, "ran; output cut: 104 bytes omitted from the middle");
    free_results(res, 2);
    TEST_END();
}

/* Halve text (unit repeated reps times) down to nothing: every step is whole glyphs. */
static int fit_whole_glyphs(const char *unit, size_t reps)
{
    AiToolResult res[1];
    memset(res, 0, sizeof(res));
    size_t ul = strlen(unit), total = ul * reps;
    res[0].content = (char *)malloc(total + 1);
    for (size_t i = 0; i < reps; i++) memcpy(res[0].content + i * ul, unit, ul);
    res[0].content[total] = '\0';
    res[0].content_len = total;
    snprintf(res[0].tool_note, sizeof(res[0].tool_note), "ran");
    int ok = 1;
    for (int round = 0; round < 20 && res[0].content; round++) {
        /* a budget one byte under what is there forces a halving */
        if (runcmd_fit(res, 1, 0, runcmd_result_bytes(&res[0]) - 1) < 1) { ok = 0; break; }
        if (!res[0].content) break;
        char *head = (char *)malloc(res[0].omit_at + 1);
        memcpy(head, res[0].content, res[0].omit_at);
        head[res[0].omit_at] = '\0';
        char *tail = rc_dup(res[0].content + res[0].omit_at);
        if (!utf8_whole(head) || !utf8_whole(tail)) ok = 0;
        if (res[0].content_len + res[0].omitted_bytes != total) ok = 0;
        free(head);
        free(tail);
    }
    free_results(res, 1);
    return ok;
}

int test_runcmd_fit_multibyte(void)
{
    TEST_BEGIN();
    ASSERT_TRUE(fit_whole_glyphs("\xE2\x82\xAC", 5000));                  /* 3-byte */
    ASSERT_TRUE(fit_whole_glyphs("\xC3\xA9", 7001));                       /* 2-byte, odd count */
    ASSERT_TRUE(fit_whole_glyphs("\xF0\x9F\x98\x80", 3333));              /* 4-byte */
    ASSERT_TRUE(fit_whole_glyphs("a\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80", 1777));  /* mixed widths */
    ASSERT_TRUE(fit_whole_glyphs("\xF0\x9F\x98\x80", 1));                /* one glyph: gone, not split */
    TEST_END();
}

int test_runcmd_fit_note_near_cap(void)
{
    TEST_BEGIN();
    AiToolResult res[1];
    memset(res, 0, sizeof(res));
    /* a note of 490 bytes holding the cut note: its count grows, the note stays under the cap */
    res[0].content = rc_dup("HEADtailHEADtail");
    res[0].content_len = 16;
    res[0].omit_at = 8;
    res[0].omitted_bytes = 99;
    char filler[441];
    memset(filler, 'n', 440);
    filler[440] = '\0';
    snprintf(res[0].tool_note, sizeof(res[0].tool_note), "%s; output cut: 99 bytes omitted from the middle", filler);
    ASSERT_TRUE(runcmd_fit(res, 1, 0, runcmd_result_bytes(&res[0]) - 1) >= 1);
    ASSERT_TRUE(strlen(res[0].tool_note) < AI_TOOL_PART_NOTE_MAX);
    ASSERT_NOT_NULL(strstr(res[0].tool_note, "; output cut: 1"));   /* 99 grew to three digits */
    ASSERT_TRUE(strncmp(res[0].tool_note, filler, 440) == 0);
    /* nothing fits: the content goes, and the fit note replaces the cut note */
    ASSERT_TRUE(runcmd_fit(res, 1, 100000, 10) >= 1);
    ASSERT_NULL(res[0].content);
    ASSERT_NULL(strstr(res[0].tool_note, "output cut"));
    ASSERT_STR_EQ(res[0].tool_note + 440, "; output dropped: no room left in this conversation");
    free_results(res, 1);

    /* a note too long for the fit note to be added whole: it is left out, never cut, never overrun */
    memset(res, 0, sizeof(res));
    res[0].content = rc_dup("abcdefgh");
    res[0].content_len = 8;
    char big[491];
    memset(big, 'm', 490);
    big[490] = '\0';
    snprintf(res[0].tool_note, sizeof(res[0].tool_note), "%s", big);
    ASSERT_TRUE(runcmd_fit(res, 1, 100000, 10) >= 1);
    ASSERT_NULL(res[0].content);
    ASSERT_STR_EQ(res[0].tool_note, big);
    free_results(res, 1);
    TEST_END();
}

int test_runcmd_result_bytes_exact(void)
{
    TEST_BEGIN();
    /* what the fit counts is what the frame emits: uncut, cut (both sides, head
     * only, tail only), with and without a note, a note alone, newlines in the data */
    static const struct { const char *content; size_t omit_at, omitted; const char *note; } rows[] = {
        { "plain output", 0, 0, "ran" },
        { "plain output", 0, 0, "" },
        { "a\nb\nc\n", 0, 0, "ran" },
        { "HEADTAIL", 4, 41213, "ran; output cut: 41213 bytes omitted from the middle" },
        { "HEADTAIL", 4, 7, "" },
        { "HEAD", 4, 99, "n" },
        { "TAIL", 0, 99, "n" },
        { "HEAD\nTAIL\n", 5, 12, "n" },
        { NULL, 0, 0, "not run (denied)" },
        { NULL, 0, 0, "" } };
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); i++) {
        AiToolResult r;
        memset(&r, 0, sizeof(r));
        if (rows[i].content) {
            r.content = rc_dup(rows[i].content);
            r.content_len = strlen(rows[i].content);
        }
        r.omit_at = rows[i].omit_at;
        r.omitted_bytes = rows[i].omitted;
        snprintf(r.tool_note, sizeof(r.tool_note), "%s", rows[i].note);
        ASSERT_EQ((int)runcmd_result_bytes(&r), (int)emitted_escaped(&r));
        /* the meter's unescaped count: the frame's length less the content and the note */
        if (rows[i].content) {
            AiToolPart p;
            memset(&p, 0, sizeof(p));
            snprintf(p.tool_name, sizeof(p.tool_name), RUNCMD_TOOL_NAME);
            snprintf(p.tool_note, sizeof(p.tool_note), "%s", rows[i].note);
            p.content = r.content; p.content_len = r.content_len;
            p.omit_at = r.omit_at; p.omitted_bytes = r.omitted_bytes;
            size_t n = 0;
            char *f = runcmd_frame_result(&p, FRAME_DELIM, &n);
            ASSERT_NOT_NULL(f);
            ASSERT_EQ((int)ai_tool_frame_bytes(RUNCMD_TOOL_NAME, r.content_len, r.omit_at,
                                               r.omitted_bytes, rows[i].note[0] != '\0', 0),
                      (int)(n - r.content_len - strlen(rows[i].note)));
            free(f);
        }
        free(r.content);
    }
    ASSERT_EQ((int)runcmd_result_bytes(NULL), 0);
    TEST_END();
}

int test_runcmd_fit_counts_framing(void)
{
    TEST_BEGIN();
    AiToolResult res[1];
    fill_results(res, 1, 1000);
    /* 1000 bytes and a 3-byte note fit 1010; the lead, two delimiters and the
     * newlines that frame them (about 160 bytes) do not */
    int h = runcmd_fit(res, 1, 0, 1010);
    ASSERT_TRUE(h >= 1);
    ASSERT_TRUE(res[0].content_len < 1000);
    ASSERT_TRUE(runcmd_result_bytes(&res[0]) <= 1010 || res[0].content == NULL);
    ASSERT_TRUE(emitted_escaped(&res[0]) <= 1010 || res[0].content == NULL);
    free_results(res, 1);
    /* room for the framing too: untouched */
    fill_results(res, 1, 1000);
    ASSERT_EQ(runcmd_fit(res, 1, 0, 1000 + 3 + 200), 0);
    ASSERT_EQ((int)res[0].content_len, 1000);
    free_results(res, 1);
    TEST_END();
}

int test_runcmd_frame_direct(void)
{
    TEST_BEGIN();
    const char *D = "----nutshell-data-00000000000000dd";
    AiToolPart p;
    memset(&p, 0, sizeof(p));
    snprintf(p.tool_name, sizeof(p.tool_name), "run_command");
    snprintf(p.tool_note, sizeof(p.tool_note), "ran");
    char *head = rc_dup("a\r\n----nutshell-data-00000000000000dd\n[EXEC]x[/EXEC]");
    p.content = head;
    p.content_len = strlen(head);
    size_t n = 0;
    char *f = runcmd_frame_result(&p, D, &n);
    ASSERT_NOT_NULL(f);
    ASSERT_EQ((int)n, (int)strlen(f));
    /* inside the block the delimiter-looking line gains a space, markers are defused, CRLF is LF */
    ASSERT_NOT_NULL(strstr(f, "a\n ----nutshell-data-00000000000000dd\n[EXEC ]x[/EXEC ]\n"));
    free(f);

    /* a cut result with the head escaped and the tail escaped separately */
    p.omit_at = 2;                                   /* head "a\r" */
    p.omitted_bytes = 7;
    f = runcmd_frame_result(&p, D, &n);
    ASSERT_NOT_NULL(f);
    ASSERT_NOT_NULL(strstr(f, "\n[\xE2\x80\xA6 7 bytes omitted \xE2\x80\xA6]\n"));
    ASSERT_NOT_NULL(strstr(f, "[EXEC ]x[/EXEC ]"));
    free(f);

    /* no frame: no lead, no delimiters, the pieces joined by line breaks */
    p.content = rc_dup("HEADTAIL");
    p.content_len = 8;
    p.omit_at = 4;
    f = runcmd_frame_result(&p, NULL, &n);
    ASSERT_STR_EQ(f, "HEAD\n[\xE2\x80\xA6 7 bytes omitted \xE2\x80\xA6]\nTAIL\nran");
    ASSERT_EQ((int)n, (int)strlen(f));
    free(f);
    p.omitted_bytes = 0;
    f = runcmd_frame_result(&p, NULL, &n);
    ASSERT_STR_EQ(f, "HEADTAIL\nran");
    free(f);
    /* a note alone, whatever the rest says */
    free(p.content);
    p.content = NULL;
    p.content_len = 0;
    p.omitted_bytes = 99;
    f = runcmd_frame_result(&p, D, &n);
    ASSERT_STR_EQ(f, "ran");
    free(f);
    ASSERT_NULL(runcmd_frame_result(NULL, D, &n));
    free(head);
    TEST_END();
}

int test_runcmd_frame_alloc_failure(void)
{
    TEST_BEGIN();
    const char *D = FRAME_DELIM;
    AiToolPart p;
    memset(&p, 0, sizeof(p));
    snprintf(p.tool_name, sizeof(p.tool_name), "run_command");
    snprintf(p.tool_note, sizeof(p.tool_note), "ran");
    char *content = rc_dup("HEADTAIL");
    p.content = content;
    p.content_len = 8;
    size_t n = 7;
    /* the note alone, an uncut unframed result, a cut one with and without a delimiter: the
     * allocation made here fails, the answer is NULL, nothing leaks (the sanitizer run checks) */
    struct { const char *delim; size_t omit_at, omitted; int content; } rows[] = {
        { D, 0, 0, 0 }, { NULL, 0, 0, 1 }, { D, 4, 5, 1 }, { NULL, 4, 5, 1 } };
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); i++) {
        p.content = rows[i].content ? content : NULL;
        p.content_len = rows[i].content ? 8 : 0;
        p.omit_at = rows[i].omit_at;
        p.omitted_bytes = rows[i].omitted;
        runcmd_set_alloc_for_test(plan_failing_alloc);
        g_plan_alloc_calls = 0;
        g_plan_alloc_fail_at = 1;
        char *f = runcmd_frame_result(&p, rows[i].delim, &n);
        runcmd_set_alloc_for_test(NULL);
        ASSERT_NULL(f);
        f = runcmd_frame_result(&p, rows[i].delim, &n);          /* and the same call works */
        ASSERT_NOT_NULL(f);
        free(f);
    }
    free(content);
    TEST_END();
}

int test_runcmd_budget_context_limit(void)
{
    TEST_BEGIN();
    ASSERT_EQ((int)runcmd_budget(AI_BODY_MAX, 100000), 3 * 100000 - RUNCMD_BODY_HEADROOM);
    ASSERT_EQ((int)runcmd_budget(AI_BODY_MAX, 0), AI_BODY_MAX - RUNCMD_BODY_HEADROOM);
    ASSERT_EQ((int)runcmd_budget(AI_BODY_MAX, -5), AI_BODY_MAX - RUNCMD_BODY_HEADROOM);
    ASSERT_EQ((int)runcmd_budget(AI_BODY_MAX, 8000), 0);        /* 24000 is under the headroom: saturates */
    ASSERT_EQ((int)runcmd_budget(AI_BODY_MAX, 1000000), AI_BODY_MAX - RUNCMD_BODY_HEADROOM);
    ASSERT_EQ((int)runcmd_budget(RUNCMD_BODY_HEADROOM, 0), 0);
    ASSERT_EQ((int)runcmd_budget(1000, 0), 0);
    TEST_END();
}

/* One round: an assistant turn calling every name in names[], then results with
 * the given contents (NULL: a notes-only part). */
static void add_round(AiConversation *c, int round, int n, const char *const *names,
                      const char *const *contents)
{
    AiToolCall calls[4];
    AiToolResult res[4];
    memset(calls, 0, sizeof(calls));
    memset(res, 0, sizeof(res));
    for (int i = 0; i < n; i++) {
        snprintf(calls[i].id, sizeof(calls[i].id), "t%d_%d", round, i);
        snprintf(calls[i].name, sizeof(calls[i].name), "%s", names[i]);
        snprintf(calls[i].input_json, sizeof(calls[i].input_json),
                 strcmp(names[i], RUNCMD_TOOL_NAME) == 0 ? "{\"command\":\"ls\"}" : "{\"query\":\"q\"}");
        snprintf(res[i].tool_use_id, sizeof(res[i].tool_use_id), "%s", calls[i].id);
        if (contents[i]) { res[i].content = rc_dup(contents[i]); res[i].content_len = strlen(contents[i]); }
        if (strcmp(names[i], RUNCMD_TOOL_NAME) == 0)
            snprintf(res[i].tool_note, sizeof(res[i].tool_note), "ran");
    }
    agentic_add_assistant_tool_msg_ex(c, "", NULL, NULL, NULL, calls, n, NULL);
    agentic_add_tool_results(c, calls, res, n);
    for (int i = 0; i < n; i++) free(res[i].content);
}

int test_runcmd_age_results(void)
{
    TEST_BEGIN();
    AiConversation *c = (AiConversation *)calloc(1, sizeof(*c));
    ASSERT_NOT_NULL(c);
    ai_conv_init(c, "m");
    ai_conv_add(c, AI_ROLE_USER, "go");
    char big[201], tiny[11];
    memset(big, 'o', 200); big[200] = '\0';
    memset(tiny, 't', 10); tiny[10] = '\0';
    const char *names[3] = { RUNCMD_TOOL_NAME, "doc_search", RUNCMD_TOOL_NAME };
    for (int round = 1; round <= 5; round++) {
        /* part 2 is a run_command part: short in round 1, notes-only in round 2, else long */
        const char *c2 = round == 1 ? tiny : round == 2 ? NULL : big;
        const char *contents[3] = { big, "search results", c2 };
        add_round(c, round, 3, names, contents);
    }
    ASSERT_TRUE(ai_conv_tool_pairs_well_formed(c));
    /* parts aged: rounds 1-3 hold run_command parts 0 and 2: 6, less the short one and the notes-only one */
    ASSERT_EQ(runcmd_age_results(c), 4);
    ASSERT_EQ(runcmd_age_results(c), 0);                        /* idempotent */

    int round = 0;
    for (int m = 0; m < c->msg_count; m++) {
        const AiMessage *msg = &c->messages[m];
        if (msg->role != AI_ROLE_TOOL) continue;
        round++;
        ASSERT_EQ(msg->n_parts, 3);
        for (int k = 0; k < 3; k++) {
            const AiToolPart *p = &msg->parts[k];
            ASSERT_EQ(p->is_error, 0);
            if (k == 1) {                                       /* another tool: untouched */
                ASSERT_STR_EQ(p->content, "search results");
                continue;
            }
            ASSERT_STR_EQ(p->tool_note, "ran");                 /* the note stays */
            if (round <= 3 && !(k == 2 && round <= 2)) {
                ASSERT_STR_EQ(p->content, RUNCMD_AGED_STUB);
                ASSERT_EQ((int)p->content_len, (int)strlen(RUNCMD_AGED_STUB));
            } else if (round <= 3 && round == 1) {
                ASSERT_STR_EQ(p->content, tiny);                /* shorter than the stub: as it was */
            } else if (round == 2) {
                ASSERT_NULL(p->content);                        /* notes-only: untouched */
            } else {
                ASSERT_STR_EQ(p->content, big);                 /* the newest two rounds */
                ASSERT_EQ((int)p->content_len, 200);
            }
            ASSERT_EQ((int)p->omit_at, 0);
            ASSERT_EQ((int)p->omitted_bytes, 0);
        }
    }
    ASSERT_EQ(round, 5);
    ai_conv_reset(c);
    free(c);

    /* fewer than the aged-round limit: nothing to do; NULL is safe */
    ASSERT_EQ(runcmd_age_results(NULL), 0);
    TEST_END();
}

int test_runcmd_estimate_reasoning_rules(void)
{
    TEST_BEGIN();
    AiConversation *c = (AiConversation *)calloc(1, sizeof(*c));
    ASSERT_NOT_NULL(c);
    ai_conv_init(c, "m");
    ai_conv_add(c, AI_ROLE_USER, "hello");
    AiToolCall call;
    set_call(&call, "t1", RUNCMD_TOOL_NAME, "{\"command\":\"ls\"}");
    agentic_add_assistant_tool_msg_ex(c, "", "aaaaaaaaaa", NULL, NULL, &call, 1, NULL);   /* 10 */
    AiToolResult res;
    memset(&res, 0, sizeof(res));
    snprintf(res.tool_use_id, sizeof(res.tool_use_id), "t1");
    res.content = rc_dup("out");
    res.content_len = 3;
    agentic_add_tool_results(c, &call, &res, 1);
    free(res.content);
    ai_conv_add(c, AI_ROLE_ASSISTANT, "done");
    ai_msg_set_reasoning(&c->messages[c->msg_count - 1], "bbbbb");            /* 5 */
    ai_conv_add(c, AI_ROLE_ASSISTANT, "again");                               /* none */

    size_t base = runcmd_request_estimate(c, "openai", 100, 0);
    /* moonshot: the tool-call turn's only; a plain turn's is never sent */
    ASSERT_EQ((int)(runcmd_request_estimate(c, "moonshot", 100, 0) - base), 10);
    /* deepseek with tools: every assistant turn's */
    ASSERT_EQ((int)(runcmd_request_estimate(c, "deepseek", 100, 0) - base), 15);
    /* deepseek without tools: none, and no tools is the length 0 */
    size_t base0 = runcmd_request_estimate(c, "openai", 0, 0);
    ASSERT_EQ((int)(runcmd_request_estimate(c, "deepseek", 0, 0) - base0), 0);
    /* the other providers: none */
    ASSERT_EQ((int)(runcmd_request_estimate(c, "anthropic", 100, 0) - base), 0);
    ASSERT_EQ((int)(runcmd_request_estimate(c, "gemini", 100, 0) - base), 0);
    ASSERT_EQ((int)(runcmd_request_estimate(c, "custom", 100, 0) - base), 0);
    ASSERT_EQ((int)(runcmd_request_estimate(c, NULL, 100, 0) - base), 0);
    ai_conv_reset(c);
    free(c);
    TEST_END();
}

int test_runcmd_estimate_counts_reasoning(void)
{
    TEST_BEGIN();
    AiConversation *c = (AiConversation *)calloc(1, sizeof(*c));
    ASSERT_NOT_NULL(c);
    ai_conv_init(c, "m");
    ai_conv_add(c, AI_ROLE_USER, "hello");
    char *reasoning = (char *)malloc(10241);
    for (int i = 0; i < 10240; i++) reasoning[i] = (i % 80 == 79) ? '\n' : 'r';
    reasoning[10240] = '\0';
    AiToolCall call;
    set_call(&call, "t1", RUNCMD_TOOL_NAME, "{\"command\":\"ls\"}");
    agentic_add_assistant_tool_msg_ex(c, "text", reasoning, NULL, NULL, &call, 1, NULL);
    AiToolResult res;
    memset(&res, 0, sizeof(res));
    snprintf(res.tool_use_id, sizeof(res.tool_use_id), "t1");
    res.content = rc_dup("output");
    res.content_len = 6;
    snprintf(res.tool_note, sizeof(res.tool_note), "ran");
    agentic_add_tool_results(c, &call, &res, 1);
    free(res.content);

    size_t base = runcmd_request_estimate(c, "openai", 100, 50);
    size_t moon = runcmd_request_estimate(c, "moonshot", 100, 50);
    size_t escaped = 10240 + 128;                               /* 128 line breaks escape to 2 bytes */
    ASSERT_EQ((int)(moon - base), (int)escaped);
    ASSERT_EQ((int)(runcmd_request_estimate(c, NULL, 100, 50)), (int)base);
    ASSERT_EQ((int)(runcmd_request_estimate(c, "anthropic", 100, 50)), (int)base);
    /* content: "hello" + "text" + part "output" + note "ran", tools 100, snapshot twice */
    /* ...plus what the tool turns carry: both turns' wrapper, the call's id, name and
     * escaped input (four quotes), the answer's id, its wrapper and its framing (the
     * lead, two delimiters, four newlines of two bytes each) */
    size_t wire = AI_TOOL_WIRE_MSG + (2 + 11 + 16 + 4 + AI_TOOL_WIRE_CALL) +
                  AI_TOOL_WIRE_MSG + (2 + AI_TOOL_WIRE_PART) +
                  ai_data_lead_tool("run_command", NULL, 0) + 2 * 34 + 4 * 2;
    ASSERT_EQ((int)base, (int)(5 + 4 + 6 + 3 + 100 + 100 + wire));
    ASSERT_EQ((int)runcmd_request_estimate(NULL, "moonshot", 7, 3), 7 + 6);
    free(reasoning);
    ai_conv_reset(c);
    free(c);
    TEST_END();
}

int test_runcmd_body_bounded_over_rounds(void)
{
    TEST_BEGIN();
    /* a 30000-token context: 90000 bytes, 57232 of them for results: room for
     * the two newest rounds (2 x 16.4 KB) and one more */
    const int limit_tokens = 30000;
    size_t body_max = (size_t)3 * limit_tokens;
    size_t budget = runcmd_budget(AI_BODY_MAX, limit_tokens);
    ASSERT_EQ((int)budget, (int)(body_max - RUNCMD_BODY_HEADROOM));
    AiConversation *c = (AiConversation *)calloc(1, sizeof(*c));
    char *body = (char *)malloc(AI_BODY_MAX);
    ASSERT_NOT_NULL(c);
    ASSERT_NOT_NULL(body);
    ai_conv_init(c, "m");
    ai_conv_add(c, AI_ROLE_SYSTEM, "You are an assistant.");
    ai_conv_add(c, AI_ROLE_USER, "keep checking the logs");
    AiBodyFrame frame = { NULL, "----nutshell-data-00000000000000cc", 0 };
    size_t worst = 0;
    for (int round = 1; round <= 20; round++) {
        AiToolCall call;
        char id[16];
        snprintf(id, sizeof(id), "t%d", round);
        set_call(&call, id, RUNCMD_TOOL_NAME, "{\"command\":\"journalctl\"}");
        ASSERT_EQ(agentic_add_assistant_tool_msg_ex(c, "", NULL, NULL, NULL, &call, 1, NULL), 0);

        RunCmdReply *r = runcmd_plan(&call, 1);
        ASSERT_NOT_NULL(r);
        const ApprovalStatus st[1] = { APPROVE_COMPLETED };
        ApprovalQueue q;
        queue_of(&q, r, st, 1);
        char *head = (char *)malloc(12289), *tail = (char *)malloc(4097);
        for (int i = 0; i < 12288; i++) head[i] = (i % 60 == 59) ? '\n' : (char)('a' + i % 26);
        for (int i = 0; i < 4096; i++) tail[i] = (i % 60 == 59) ? '\n' : (char)('A' + i % 26);
        head[12288] = '\0';
        tail[4096] = '\0';
        cap_excerpt(&r->calls[0], head, tail, 30000, 0);        /* a 16 KiB excerpt of a 46 KB output */
        free(head);
        free(tail);
        AiToolResult res[1];
        ASSERT_EQ(runcmd_build_results(r, &q, RUNCMD_CAUSE_SETTLED, res), 1);
        size_t est = runcmd_request_estimate(c, "anthropic", RUNCMD_TOOLS_ESTIMATE, 0);
        runcmd_fit(res, 1, est, budget);
        ASSERT_EQ(agentic_add_tool_results(c, &call, res, 1), 0);
        free_results(res, 1);
        runcmd_reply_free(r);
        runcmd_age_results(c);

        size_t n = ai_build_request_body_frame(c, NULL, NULL, &frame, body, AI_BODY_MAX, 0, "anthropic");
        ASSERT_TRUE(n > 0);
        ASSERT_TRUE(n <= body_max);
        if (n > worst) worst = n;
        double est_bytes = (double)ai_context_estimate_tokens(c) * 4.0;
        double ratio = est_bytes > (double)n ? est_bytes / (double)n : (double)n / est_bytes;
        ASSERT_TRUE(ratio <= 1.10);                              /* the meter tracks the body, every round */
    }
    /* the oldest 18 outputs are stubs, the newest 2 hold their excerpts */
    int stubs = 0, kept = 0;
    for (int m = 0; m < c->msg_count; m++) {
        if (c->messages[m].role != AI_ROLE_TOOL) continue;
        const AiToolPart *p = &c->messages[m].parts[0];
        if (p->content && strcmp(p->content, RUNCMD_AGED_STUB) == 0) stubs++;
        else if (p->content) kept++;
    }
    ASSERT_EQ(stubs, 18);
    ASSERT_EQ(kept, 2);
    ASSERT_TRUE(worst < body_max);
    ASSERT_TRUE(worst > 20000);                                  /* the bodies are real: two 16 KiB rounds */
    free(body);
    ai_conv_reset(c);
    free(c);
    TEST_END();
}

/* ---- The estimate counts what the body sends (R32, R33, the review) ---------- */

/* A results round for conv: one run_command call "t<round>" with content of len bytes. */
static void rc_round(AiConversation *c, int round, size_t len, const char *input)
{
    AiToolCall call;
    char id[16];
    snprintf(id, sizeof(id), "t%d", round);
    set_call(&call, id, RUNCMD_TOOL_NAME, input);
    agentic_add_assistant_tool_msg_ex(c, "", NULL, NULL, NULL, &call, 1, NULL);
    AiToolResult r;
    memset(&r, 0, sizeof(r));
    snprintf(r.tool_use_id, sizeof(r.tool_use_id), "%s", id);
    r.content = (char *)malloc(len + 1);
    memset(r.content, 'q', len);
    r.content[len] = '\0';
    r.content_len = len;
    snprintf(r.tool_note, sizeof(r.tool_note), "ran");
    agentic_add_tool_results(c, &call, &r, 1);
    free(r.content);
}

int test_runcmd_estimate_counts_aged_as_stub(void)
{
    TEST_BEGIN();
    /* conv A: four rounds of 300-byte outputs. conv B: the same, the first three
     * already the stub. The coming append ages everything with a results turn after it,
     * so A's estimate equals B's. */
    AiConversation *a = (AiConversation *)calloc(1, sizeof(*a));
    AiConversation *b = (AiConversation *)calloc(1, sizeof(*b));
    ASSERT_NOT_NULL(a);
    ASSERT_NOT_NULL(b);
    ai_conv_init(a, "m");
    ai_conv_init(b, "m");
    ai_conv_add(a, AI_ROLE_USER, "go");
    ai_conv_add(b, AI_ROLE_USER, "go");
    for (int round = 1; round <= 4; round++) {
        rc_round(a, round, 300, "{\"command\":\"ls\"}");
        rc_round(b, round, round < 4 ? strlen(RUNCMD_AGED_STUB) : 300, "{\"command\":\"ls\"}");
    }
    /* B's stub rounds hold 'q's of the stub's length: the same size */
    size_t ea = runcmd_request_estimate(a, "anthropic", 0, 0);
    size_t eb = runcmd_request_estimate(b, "anthropic", 0, 0);
    ASSERT_EQ((int)ea, (int)eb);
    /* the newest round counts in full: 100 more bytes there, 100 more in the estimate */
    AiConversation *c = (AiConversation *)calloc(1, sizeof(*c));
    ASSERT_NOT_NULL(c);
    ai_conv_init(c, "m");
    ai_conv_add(c, AI_ROLE_USER, "go");
    for (int round = 1; round <= 4; round++)
        rc_round(c, round, round < 4 ? 300 : 400, "{\"command\":\"ls\"}");
    ASSERT_EQ((int)runcmd_request_estimate(c, "anthropic", 0, 0), (int)ea + 100);
    /* a single round: nothing is old enough, the output counts as it is */
    AiConversation *one = (AiConversation *)calloc(1, sizeof(*one));
    ASSERT_NOT_NULL(one);
    ai_conv_init(one, "m");
    ai_conv_add(one, AI_ROLE_USER, "go");
    rc_round(one, 1, 300, "{\"command\":\"ls\"}");
    ASSERT_TRUE(runcmd_request_estimate(one, "anthropic", 0, 0) > 300);
    ai_conv_reset(a); ai_conv_reset(b); ai_conv_reset(c); ai_conv_reset(one);
    free(a); free(b); free(c); free(one);
    TEST_END();
}

int test_runcmd_estimate_counts_tool_inputs(void)
{
    TEST_BEGIN();
    /* script-heavy calls: four rounds whose inputs hold 3000 escaped quotes (6000 bytes
     * raw, 12000 JSON-escaped) each. They are never aged. */
    AiConversation *plain = (AiConversation *)calloc(1, sizeof(*plain));
    AiConversation *heavy = (AiConversation *)calloc(1, sizeof(*heavy));
    ASSERT_NOT_NULL(plain);
    ASSERT_NOT_NULL(heavy);
    ai_conv_init(plain, "m");
    ai_conv_init(heavy, "m");
    ai_conv_add(plain, AI_ROLE_USER, "go");
    ai_conv_add(heavy, AI_ROLE_USER, "go");
    char input[AI_TOOL_INPUT_MAX];
    size_t w = (size_t)snprintf(input, sizeof(input), "{\"note\":\"");
    for (int i = 0; i < 1500 && w + 8 < sizeof(input); i++) { input[w++] = '\\'; input[w++] = '"'; }
    w += (size_t)snprintf(input + w, sizeof(input) - w, "\"}");
    size_t raw = strlen(input);
    ASSERT_TRUE(raw > 2900);
    for (int round = 1; round <= 4; round++) {
        rc_round(plain, round, 100, "{\"command\":\"ls\"}");
        rc_round(heavy, round, 100, input);
    }
    size_t ep = runcmd_request_estimate(plain, "openai", 0, 0);
    size_t eh = runcmd_request_estimate(heavy, "openai", 0, 0);
    /* each input costs its escaped size: every byte of it is a quote or a backslash, so twice its length */
    size_t added = eh - ep;
    size_t per = (raw - strlen("{\"command\":\"ls\"}")) * 2;
    ASSERT_TRUE(added >= 4 * per - 4 * 16);
    ASSERT_TRUE(added <= 4 * per + 4 * 16);
    ai_conv_reset(plain); ai_conv_reset(heavy);
    free(plain); free(heavy);
    TEST_END();
}

int test_context_estimate_tool_less_unchanged(void)
{
    TEST_BEGIN();
    AiConversation *c = (AiConversation *)calloc(1, sizeof(*c));
    ASSERT_NOT_NULL(c);
    ai_conv_init(c, "m");
    ai_conv_add(c, AI_ROLE_SYSTEM, "You are an assistant.");        /* 21 */
    ai_conv_add(c, AI_ROLE_USER, "first question here");              /* 19 */
    ai_conv_add(c, AI_ROLE_ASSISTANT, "an answer of some length");    /* 24 */
    ai_conv_add(c, AI_ROLE_USER, "second");                           /* 6 */
    ASSERT_EQ(ai_context_estimate_tokens(c), (21 + 19 + 24 + 6) / 4);
    ASSERT_EQ((int)ai_tool_wire_bytes(c, 0, 0), 0);
    ASSERT_EQ((int)ai_tool_wire_bytes(c, 1, 1), 0);
    ASSERT_EQ((int)ai_tool_wire_bytes(NULL, 0, 0), 0);
    ai_conv_reset(c);
    free(c);
    TEST_END();
}

/* One scenario of the meter against the body. calls per round: nrc run_command calls
 * of out_len bytes (cut in the middle when cut) and, when other, one doc_search part of
 * 2000 bytes. Returns the worst ratio of the meter (tokens * 4) to the body over the
 * rounds, or a negative number when a body failed to build. */
static double meter_vs_body(const char *provider, int rounds, int nrc, size_t out_len,
                            int cut, int other)
{
    AiConversation *c = (AiConversation *)calloc(1, sizeof(*c));
    char *body = (char *)malloc(AI_BODY_MAX);
    char *text = (char *)malloc(out_len + 1);
    double worst = 1.0;
    if (!c || !body || !text) { free(c); free(body); free(text); return -1; }
    ai_conv_init(c, "m");
    ai_conv_add(c, AI_ROLE_SYSTEM, "You are an assistant.");
    ai_conv_add(c, AI_ROLE_USER, "keep checking the logs");
    for (size_t i = 0; i < out_len; i++) text[i] = (i % 60 == 59) ? '\n' : (char)('a' + i % 26);
    text[out_len] = '\0';
    AiBodyFrame frame = { NULL, FRAME_DELIM, 0 };
    for (int round = 1; round <= rounds; round++) {
        AiToolCall calls[4];
        AiToolResult res[4];
        int n = 0;
        memset(calls, 0, sizeof(calls));
        memset(res, 0, sizeof(res));
        for (int i = 0; i < nrc; i++, n++) {
            char id[48];
            snprintf(id, sizeof(id), "call_%d_%d", round, n);
            set_call(&calls[n], id, RUNCMD_TOOL_NAME, "{\"command\":\"journalctl -u app --since today\",\"note\":\"look\"}");
            snprintf(res[n].tool_use_id, sizeof(res[n].tool_use_id), "%s", id);
            res[n].content = rc_dup(text);
            res[n].content_len = out_len;
            snprintf(res[n].tool_note, sizeof(res[n].tool_note), "ran");
            if (cut) {
                res[n].omit_at = out_len * 3 / 4;
                res[n].omitted_bytes = 12345;
                snprintf(res[n].tool_note, sizeof(res[n].tool_note), "ran; output cut: 12345 bytes omitted from the middle");
            }
        }
        if (other) {
            char id[48];
            snprintf(id, sizeof(id), "call_%d_w", round);
            set_call(&calls[n], id, "doc_search", "{\"query\":\"kernel oops\"}");
            snprintf(res[n].tool_use_id, sizeof(res[n].tool_use_id), "%s", id);
            res[n].content = (char *)malloc(2001);
            memset(res[n].content, 's', 2000);
            res[n].content[2000] = '\0';
            res[n].content_len = 2000;
            n++;
        }
        int ok = agentic_add_assistant_tool_msg_ex(c, "", NULL, NULL, NULL, calls, n, NULL) == 0 &&
                 agentic_add_tool_results(c, calls, res, n) == 0;
        for (int i = 0; i < n; i++) free(res[i].content);
        if (!ok) { worst = -1; break; }
        runcmd_age_results(c);
        size_t len = ai_build_request_body_frame(c, NULL, "[{\"name\":\"run_command\"}]", &frame, body, AI_BODY_MAX, 0, provider);
        if (len == 0) { worst = -1; break; }
        double meter = (double)ai_context_estimate_tokens(c) * 4.0;
        double ratio = meter > (double)len ? meter / (double)len : (double)len / meter;
        if (ratio > worst) worst = ratio;
    }
    ai_conv_reset(c);
    free(c); free(body); free(text);
    return worst;
}

int test_context_meter_tracks_body_every_round(void)
{
    TEST_BEGIN();
    /* the meter counts the calls, ids, framing and JSON the body carries: within 10 % on every round */
    double w1 = meter_vs_body("anthropic", 20, 1, 16384, 1, 0);       /* one 16 KiB cut output a round */
    double w2 = meter_vs_body("openai", 20, 1, 16384, 1, 0);
    double w3 = meter_vs_body("anthropic", 20, 3, 6000, 1, 1);        /* three commands and a doc_search */
    double w4 = meter_vs_body("openai", 20, 3, 6000, 1, 1);
    double w5 = meter_vs_body("anthropic", 20, 2, 300, 0, 1);         /* small, uncut: the framing dominates */
    double w6 = meter_vs_body("openai", 20, 2, 300, 0, 1);
    ASSERT_TRUE(w1 > 0 && w1 <= 1.10);
    ASSERT_TRUE(w2 > 0 && w2 <= 1.10);
    ASSERT_TRUE(w3 > 0 && w3 <= 1.10);
    ASSERT_TRUE(w4 > 0 && w4 <= 1.10);
    ASSERT_TRUE(w5 > 0 && w5 <= 1.10);
    ASSERT_TRUE(w6 > 0 && w6 <= 1.10);
    TEST_END();
}

/* ---- The Retry plan and the removal table (spec decisions 8 and 9) ---- */

/* A conversation of n messages: system, user, then the given tail kinds
 * ('a' plain assistant, 'e' empty assistant, 't' assistant with a tool call,
 * 'r' its results, 'u' user). */
static AiConversation *retry_conv(const char *tail)
{
    AiConversation *c = (AiConversation *)calloc(1, sizeof(*c));
    if (!c) return NULL;
    ai_conv_init(c, "m");
    ai_conv_add(c, AI_ROLE_SYSTEM, "You are an assistant.");
    ai_conv_add(c, AI_ROLE_USER, "go");
    int round = 0;
    for (const char *p = tail; *p; p++) {
        if (*p == 'a') ai_conv_add(c, AI_ROLE_ASSISTANT, "an answer");
        else if (*p == 'e') ai_conv_add(c, AI_ROLE_ASSISTANT, "");
        else if (*p == 'u') ai_conv_add(c, AI_ROLE_USER, "more");
        else if (*p == 't' || *p == 'r') {
            const char *names[1] = { RUNCMD_TOOL_NAME };
            const char *contents[1] = { "out" };
            if (*p == 't') {
                AiToolCall call;
                memset(&call, 0, sizeof(call));
                snprintf(call.id, sizeof(call.id), "t%d", ++round);
                snprintf(call.name, sizeof(call.name), "%s", RUNCMD_TOOL_NAME);
                snprintf(call.input_json, sizeof(call.input_json), "{\"command\":\"ls\"}");
                agentic_add_assistant_tool_msg_ex(c, "", NULL, NULL, NULL, &call, 1, NULL);
            } else {
                /* a whole round: call and results (add_round) */
                add_round(c, ++round, 1, names, contents);
            }
        }
    }
    return c;
}

static RunCmdRetry plan_for(const char *tail, int has_batch)
{
    AiConversation *c = retry_conv(tail);
    RunCmdRetry r = runcmd_retry_plan(c, has_batch);
    ai_conv_reset(c);
    free(c);
    return r;
}

int test_runcmd_retry_plan(void)
{
    TEST_BEGIN();
    /* a batch: cancel it, whatever the conversation ends on */
    ASSERT_EQ(plan_for("a", 1), RUNCMD_RETRY_CANCEL_BATCH);
    ASSERT_EQ(plan_for("", 1), RUNCMD_RETRY_CANCEL_BATCH);
    ASSERT_EQ(runcmd_retry_plan(NULL, 1), RUNCMD_RETRY_CANCEL_BATCH);
    /* no batch: a plain assistant turn is popped */
    ASSERT_EQ(plan_for("a", 0), RUNCMD_RETRY_POP_ASSISTANT);
    ASSERT_EQ(plan_for("ua", 0), RUNCMD_RETRY_POP_ASSISTANT);
    ASSERT_EQ(plan_for("ra", 0), RUNCMD_RETRY_POP_ASSISTANT);
    /* a conversation ending on results, or on a user turn, relaunches */
    ASSERT_EQ(plan_for("r", 0), RUNCMD_RETRY_RELAUNCH);
    ASSERT_EQ(plan_for("", 0), RUNCMD_RETRY_RELAUNCH);          /* ends on the user turn "go" */
    ASSERT_EQ(plan_for("u", 0), RUNCMD_RETRY_RELAUNCH);
    /* an empty assistant turn without calls is still a plain turn */
    ASSERT_EQ(plan_for("e", 0), RUNCMD_RETRY_POP_ASSISTANT);
    TEST_END();
}

int test_runcmd_retry_plan_degenerate(void)
{
    TEST_BEGIN();
    /* NULL conversation, no batch: nothing to pop, relaunch */
    ASSERT_EQ(runcmd_retry_plan(NULL, 0), RUNCMD_RETRY_RELAUNCH);
    /* an empty conversation, and one holding only the system turn */
    AiConversation *c = (AiConversation *)calloc(1, sizeof(*c));
    ASSERT_NOT_NULL(c);
    ai_conv_init(c, "m");
    ASSERT_EQ(c->msg_count, 0);
    ASSERT_EQ(runcmd_retry_plan(c, 0), RUNCMD_RETRY_RELAUNCH);
    ai_conv_add(c, AI_ROLE_SYSTEM, "You are an assistant.");
    ASSERT_EQ(runcmd_retry_plan(c, 0), RUNCMD_RETRY_RELAUNCH);
    ASSERT_EQ(runcmd_retry_plan(c, 1), RUNCMD_RETRY_CANCEL_BATCH);
    /* the plan reads the conversation and changes nothing */
    ASSERT_EQ(c->msg_count, 1);
    ai_conv_reset(c);
    free(c);
    /* a long conversation ending on a plain assistant turn */
    c = (AiConversation *)calloc(1, sizeof(*c));
    ASSERT_NOT_NULL(c);
    ai_conv_init(c, "m");
    while (c->msg_count < 99) ai_conv_add(c, AI_ROLE_USER, "x");
    ai_conv_add(c, AI_ROLE_ASSISTANT, "last");
    ASSERT_EQ(c->msg_count, 100);
    ASSERT_EQ(runcmd_retry_plan(c, 0), RUNCMD_RETRY_POP_ASSISTANT);
    ai_conv_reset(c);
    free(c);
    TEST_END();
}

int test_runcmd_retry_never_pops_tool_turn(void)
{
    TEST_BEGIN();
    /* the last message is an assistant turn with a tool call (the tool_use a
     * running command answers): never popped, with or without its batch */
    AiConversation *c = retry_conv("t");
    ASSERT_NOT_NULL(c);
    ASSERT_EQ(c->messages[c->msg_count - 1].role, AI_ROLE_ASSISTANT);
    ASSERT_EQ(c->messages[c->msg_count - 1].n_tool_calls, 1);
    ASSERT_EQ(runcmd_retry_plan(c, 0), RUNCMD_RETRY_RELAUNCH);
    ASSERT_EQ(runcmd_retry_plan(c, 1), RUNCMD_RETRY_CANCEL_BATCH);
    ai_conv_reset(c);
    free(c);
    TEST_END();
}

int test_runcmd_path_plan_table(void)
{
    TEST_BEGIN();
    /* spec decision 8: cause, capture, append, relaunch, reset_rounds. Capture
     * is 1 where active_term may still exist (not New Chat or a closed
     * session); reset_rounds is 1 only where today's [EXEC] path calls
     * ai_rounds_user_message (Stop, a typed message). */
    static const struct {
        RunCmdPath p; RunCmdCause cause; int capture, append, relaunch, reset;
    } t[] = {
        { RUNCMD_PATH_TICK_END,       RUNCMD_CAUSE_SETTLED,       1, 1, 1, 0 },
        { RUNCMD_PATH_DECIDED,        RUNCMD_CAUSE_DECIDED,       1, 1, 0, 0 },
        { RUNCMD_PATH_TIMEOUT,        RUNCMD_CAUSE_TIMEOUT,       1, 1, 1, 0 },
        { RUNCMD_PATH_NOT_SENT,       RUNCMD_CAUSE_NOT_SENT,      1, 1, 1, 0 },
        { RUNCMD_PATH_STOP,           RUNCMD_CAUSE_STOP,          1, 1, 0, 1 },
        { RUNCMD_PATH_SESSION_ENDED,  RUNCMD_CAUSE_SESSION_ENDED, 1, 1, 0, 0 },
        { RUNCMD_PATH_TAB_SWITCH,     RUNCMD_CAUSE_TAB_SWITCH,    1, 1, 0, 0 },
        { RUNCMD_PATH_RETRY,          RUNCMD_CAUSE_RETRY,         1, 1, 1, 0 },
        { RUNCMD_PATH_TYPED,          RUNCMD_CAUSE_TYPED,         1, 1, 0, 1 },
        { RUNCMD_PATH_NEW_CHAT,       RUNCMD_CAUSE_NEW_CHAT,      0, 0, 0, 0 },
        { RUNCMD_PATH_SESSION_CLOSED, RUNCMD_CAUSE_SESSION_CLOSED, 0, 0, 0, 0 },
        { RUNCMD_PATH_PANEL_CLOSED,   RUNCMD_CAUSE_PANEL_CLOSED,  1, 1, 0, 0 } };
    ASSERT_EQ((int)(sizeof(t) / sizeof(t[0])), (int)RUNCMD_PATH_COUNT);
    for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
        RunCmdPathPlan pl = runcmd_path_plan(t[i].p);
        ASSERT_EQ((int)pl.cause, (int)t[i].cause);
        ASSERT_EQ(pl.capture, t[i].capture);
        ASSERT_EQ(pl.append, t[i].append);
        ASSERT_EQ(pl.relaunch, t[i].relaunch);
        ASSERT_EQ(pl.reset_rounds, t[i].reset);
        /* one table of append and relaunch: the cause's */
        ASSERT_EQ(pl.append, runcmd_cause_appends(pl.cause));
        ASSERT_EQ(pl.relaunch, runcmd_cause_relaunches(pl.cause));
    }
    /* relaunch only the tick's end, the timeout, a refused write and Retry */
    int relaunching = 0;
    for (int p = 0; p < (int)RUNCMD_PATH_COUNT; p++)
        relaunching += runcmd_path_plan((RunCmdPath)p).relaunch;
    ASSERT_EQ(relaunching, 4);
    /* an out-of-range path answers the safest plan: no capture, no append, no relaunch, no reset */
    RunCmdPathPlan bad = runcmd_path_plan((RunCmdPath)99);
    ASSERT_EQ(bad.capture, 0);
    ASSERT_EQ(bad.append, 0);
    ASSERT_EQ(bad.relaunch, 0);
    ASSERT_EQ(bad.reset_rounds, 0);
    TEST_END();
}

/* ---- Capture after a clear, and output with no final newline (review of B1-B11, 2026-11-11) ---- */

/* head is non-NULL and equals the literal; a NULL head fails without crashing. */
#define ASSERT_HEAD(cap_, lit_) do { ASSERT_NOT_NULL((cap_).head); \
    ASSERT_TRUE((cap_).head != NULL && strcmp((cap_).head, lit_) == 0); } while (0)

/* A capture started at the term's cursor, a command's bytes fed, then taken. */
static void cap_run(Terminal *t, RunCmdCapture *c, const char *cmd, const char *bytes)
{
    runcmd_capture_start(c, t);
    rc_feed(t, bytes);
    (void)runcmd_capture_take(c, t, cmd, 4096);
}

/* The prompt on row 3 of 10, `clear; ls`, output taller than the start row:
 * the end line (5) is past the start (3), yet f1 and f2 sit above the start. */
int test_runcmd_capture_clear_taller_than_start(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 40, 100);
    RunCmdCapture c;
    memset(&c, 0, sizeof c);
    rc_feed(t, "a\r\nb\r\nc\r\n$ ");
    runcmd_capture_start(&c, t);
    ASSERT_EQ((int)c.start_line, 3);
    rc_feed(t, "clear; ls\r\n\x1b[H\x1b[2J" "f1\r\nf2\r\nf3\r\nf4\r\nf5\r\n$ ");
    ASSERT_TRUE(term_abs_cursor_line(t) > c.start_line);    /* not empty, not inverted */
    ASSERT_EQ(runcmd_capture_take(&c, t, "clear; ls", 4096), 1);
    ASSERT_EQ((int)c.flags, (int)(RUNCMD_CAP_SCREEN | RUNCMD_CAP_REDRAWN));
    ASSERT_HEAD(c, "f1\nf2\nf3\nf4\nf5\n$");
    cap_free(&c);
    term_free(t);
    TEST_END();
}

/* The prompt on row 0: the clear homes the cursor to the start line itself. */
int test_runcmd_capture_clear_from_row_zero(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 40, 100);
    RunCmdCapture c;
    memset(&c, 0, sizeof c);
    rc_feed(t, "$ ");
    cap_run(t, &c, "clear; ls", "clear; ls\r\n\x1b[H\x1b[2J" "f1\r\nf2\r\n$ ");
    ASSERT_EQ((int)c.flags, (int)(RUNCMD_CAP_SCREEN | RUNCMD_CAP_REDRAWN));
    ASSERT_HEAD(c, "f1\nf2\n$");
    cap_free(&c);
    term_free(t);
    TEST_END();
}

/* A clear that leaves the cursor where it is (ED 2 alone) after output began. */
int test_runcmd_capture_erase_display_alone(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 40, 100);
    RunCmdCapture c;
    memset(&c, 0, sizeof c);
    rc_feed(t, "a\r\n$ ");
    cap_run(t, &c, "demo", "demo\r\nold1\r\nold2\r\n\x1b[2Jnew\r\n$ ");
    ASSERT_EQ((int)c.flags, (int)(RUNCMD_CAP_SCREEN | RUNCMD_CAP_REDRAWN));
    /* the screen as it is: the cleared rows above, the cursor stayed on row 4 */
    ASSERT_HEAD(c, "\n\n\n\nnew\n$");
    cap_free(&c);
    term_free(t);
    TEST_END();
}

/* A home-and-repaint with no erase at all is not detected (spec section 10's
 * known limit): the take reads from the start row down, with no note. The
 * prompt decorations and apt-style progress bars that move the cursor above
 * the start row are far more common than a repaint that never erases. */
int test_runcmd_capture_cursor_home_redraw(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 40, 100);
    RunCmdCapture c;
    memset(&c, 0, sizeof c);
    rc_feed(t, "a\r\nb\r\n$ ");
    cap_run(t, &c, "redraw", "redraw\r\n\x1b[H" "x1\x1b[K\r\nx2\x1b[K\r\nx3\x1b[K\r\nx4\x1b[K\r\nx5\x1b[K\r\n$ ");
    ASSERT_EQ((int)c.flags, 0);
    ASSERT_HEAD(c, "x3\nx4\nx5");
    cap_free(&c);
    term_free(t);
    TEST_END();
}

/* `clear` as ESC[H ESC[J (ED 0 at the home position) is an erase: the screen
 * rows, with the note. */
int test_runcmd_capture_home_erase_below(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 40, 100);
    RunCmdCapture c;
    memset(&c, 0, sizeof c);
    rc_feed(t, "a\r\nb\r\nc\r\n$ ");
    cap_run(t, &c, "clear; ls", "clear; ls\r\n\x1b[H\x1b[J" "f1\r\nf2\r\nf3\r\nf4\r\nf5\r\n$ ");
    ASSERT_EQ((int)c.flags, 17);
    ASSERT_HEAD(c, "f1\nf2\nf3\nf4\nf5\n$");
    cap_free(&c);
    term_free(t);

    /* the prompt on row 0: the home never goes above the start row, only the
     * erase tells (the old output is gone, the screen is the result) */
    Terminal *u = term_init(10, 40, 100);
    RunCmdCapture d;
    memset(&d, 0, sizeof d);
    rc_feed(u, "$ ");
    cap_run(u, &d, "demo", "demo\r\nold1\r\nold2\r\n\x1b[H\x1b[J" "new\r\n$ ");
    ASSERT_EQ((int)d.flags, 17);
    ASSERT_HEAD(d, "new\n$");
    cap_free(&d);
    term_free(u);
    TEST_END();
}

/* A two-line prompt redrawn as a transient one (`\r ESC[1A ESC[J`) leaves the
 * cursor at the home position without a CUP: not a clear (C0). Prompt on rows 0
 * and 1 of 24, 40 lines of output: flags 0 and all 40 lines, then the new
 * prompt's first line `~/src main` as a 41st. That line is a complete row of the range: only the cursor row is compared
 * with the recorded prompt (a known limit, spec section 10). */
int test_runcmd_capture_transient_prompt_not_clear(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 1000);
    RunCmdCapture c;
    memset(&c, 0, sizeof c);
    rc_feed(t, "~/src main\r\n> ");
    cap_run(t, &c, "ls",
            "ls\r\x1b[1A\x1b[J> ls\r\n"
            "file00\r\nfile01\r\nfile02\r\nfile03\r\nfile04\r\nfile05\r\nfile06\r\nfile07\r\nfile08\r\nfile09\r\nfile10\r\nfile11\r\nfile12\r\nfile13\r\nfile14\r\nfile15\r\nfile16\r\nfile17\r\nfile18\r\nfile19\r\nfile20\r\nfile21\r\nfile22\r\nfile23\r\nfile24\r\nfile25\r\nfile26\r\nfile27\r\nfile28\r\nfile29\r\nfile30\r\nfile31\r\nfile32\r\nfile33\r\nfile34\r\nfile35\r\nfile36\r\nfile37\r\nfile38\r\nfile39\r\n"
            "~/src main\r\n> ");
    ASSERT_EQ((int)c.flags, 0);
    ASSERT_HEAD(c, "file00\nfile01\nfile02\nfile03\nfile04\nfile05\nfile06\nfile07\nfile08\nfile09\nfile10\nfile11\nfile12\nfile13\nfile14\nfile15\nfile16\nfile17\nfile18\nfile19\nfile20\nfile21\nfile22\nfile23\nfile24\nfile25\nfile26\nfile27\nfile28\nfile29\nfile30\nfile31\nfile32\nfile33\nfile34\nfile35\nfile36\nfile37\nfile38\nfile39\n~/src main");
    ASSERT_NULL(c.tail);
    cap_free(&c);
    term_free(t);
    TEST_END();
}

/* Three cursor moves that must not trigger the screen fallback (the
 * re-review's experiments; the outputs are what the tree before the cursor
 * test gave): none of them erases the screen, so none is a screen result. */
int test_runcmd_capture_prompt_decorations(void)
{
    TEST_BEGIN();
    /* a two-line prompt redrawn after the Enter (powerlevel10k's transient prompt) */
    Terminal *t = term_init(24, 80, 1000);
    RunCmdCapture c;
    memset(&c, 0, sizeof c);
    rc_feed(t, "old\r\n~/src main\r\n> ");
    runcmd_capture_start(&c, t);
    rc_feed(t, "ls\r\x1b[1A\x1b[J> ls\r\n");
    for (int i = 0; i < 40; i++) {
        char b[16];
        snprintf(b, sizeof b, "file%02d\r\n", i);
        rc_feed(t, b);
    }
    rc_feed(t, "~/src main\r\n> ");
    ASSERT_EQ(runcmd_capture_take(&c, t, "ls", 16384), 1);
    ASSERT_EQ((int)c.flags, 0);
    ASSERT_HEAD(c,
        "file00\nfile01\nfile02\nfile03\nfile04\nfile05\nfile06\nfile07\nfile08\nfile09\n"
        "file10\nfile11\nfile12\nfile13\nfile14\nfile15\nfile16\nfile17\nfile18\nfile19\n"
        "file20\nfile21\nfile22\nfile23\nfile24\nfile25\nfile26\nfile27\nfile28\nfile29\n"
        "file30\nfile31\nfile32\nfile33\nfile34\nfile35\nfile36\nfile37\nfile38\nfile39\n"
        "~/src main");
    cap_free(&c);
    term_free(t);

    /* a clock at the right margin of the first row, drawn with save and restore */
    Terminal *u = term_init(24, 80, 1000);
    RunCmdCapture d;
    memset(&d, 0, sizeof d);
    rc_feed(u, "a\r\nb\r\n$ ");
    runcmd_capture_start(&d, u);
    rc_feed(u, "ls\r\nf1\r\nf2\r\n\x1b" "7\x1b[1;70H12:00:01\x1b" "8$ ");
    ASSERT_EQ(runcmd_capture_take(&d, u, "ls", 16384), 1);
    ASSERT_EQ((int)d.flags, 0);
    ASSERT_HEAD(d, "f1\nf2");
    cap_free(&d);
    term_free(u);

    /* save, reset the scroll region (moves the cursor home), restore */
    Terminal *v = term_init(24, 80, 1000);
    RunCmdCapture e;
    memset(&e, 0, sizeof e);
    rc_feed(v, "a\r\nb\r\n$ ");
    runcmd_capture_start(&e, v);
    rc_feed(v, "prog\r\nline1\r\n\x1b" "7\x1b[r\x1b" "8line2\r\n$ ");
    ASSERT_EQ(runcmd_capture_take(&e, v, "prog", 16384), 1);
    ASSERT_EQ((int)e.flags, 0);
    ASSERT_HEAD(e, "line1\nline2");
    cap_free(&e);
    term_free(v);
    TEST_END();
}

/* Moving up inside the command's own rows (a progress line) is not a redraw,
 * and neither is an earlier command's clear: erase_seq is compared with its
 * value at each start. */
int test_runcmd_capture_cursor_up_inside_range(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 40, 100);
    RunCmdCapture c;
    memset(&c, 0, sizeof c);
    rc_feed(t, "$ ");
    cap_run(t, &c, "run", "run\r\nprog 1\r\n\x1b[Aprog 2\x1b[K\r\ndone\r\n$ ");
    ASSERT_EQ((int)c.flags, 0);
    ASSERT_HEAD(c, "prog 2\ndone");
    cap_free(&c);

    /* the first command cleared and homed; the second, started below, is plain */
    Terminal *u = term_init(10, 40, 100);
    RunCmdCapture d, e;
    memset(&d, 0, sizeof d);
    memset(&e, 0, sizeof e);
    rc_feed(u, "a\r\nb\r\n$ ");
    cap_run(u, &d, "clear", "clear\r\n\x1b[H\x1b[2J$ ");
    ASSERT_TRUE((d.flags & RUNCMD_CAP_SCREEN) != 0);
    cap_run(u, &e, "ls", "ls\r\nf1\r\nf2\r\n$ ");
    ASSERT_EQ((int)e.flags, 0);
    ASSERT_HEAD(e, "f1\nf2");
    cap_free(&d);
    cap_free(&e);
    term_free(u);
    term_free(t);
    TEST_END();
}

/* printf foo: the output shares the prompt's row; cat of a file with no final
 * newline loses nothing. */
int test_runcmd_capture_no_final_newline(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 40, 100);
    RunCmdCapture c;
    memset(&c, 0, sizeof c);
    rc_feed(t, "user@h:~$ ");
    cap_run(t, &c, "printf foo", "printf foo\r\nfoouser@h:~$ ");
    ASSERT_EQ((int)c.flags, 0);
    ASSERT_HEAD(c, "foo");
    cap_free(&c);
    term_free(t);

    Terminal *u = term_init(10, 40, 100);
    RunCmdCapture d;
    memset(&d, 0, sizeof d);
    rc_feed(u, "user@h:~$ ");
    cap_run(u, &d, "cat f", "cat f\r\nl1\r\nl2\r\nl3user@h:~$ ");
    ASSERT_EQ((int)d.flags, 0);
    ASSERT_HEAD(d, "l1\nl2\nl3");
    cap_free(&d);
    term_free(u);
    TEST_END();
}

/* A cancel while the command runs: the partial current row, no prompt there. */
int test_runcmd_capture_partial_row_at_cancel(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 40, 100);
    RunCmdCapture c;
    memset(&c, 0, sizeof c);
    rc_feed(t, "$ ");
    cap_run(t, &c, "run", "run\r\nstep 1\r\nprogress 50 of 80");
    ASSERT_EQ((int)c.flags, 0);
    ASSERT_HEAD(c, "step 1\nprogress 50 of 80");
    cap_free(&c);
    term_free(t);

    /* only the partial row, trailing blanks trimmed */
    Terminal *u = term_init(10, 40, 100);
    RunCmdCapture d;
    memset(&d, 0, sizeof d);
    rc_feed(u, "$ ");
    cap_run(u, &d, "run", "run\r\nwaiting   ");
    ASSERT_HEAD(d, "waiting");
    cap_free(&d);
    term_free(u);
    TEST_END();
}

/* An ordinary command leaves no prompt line; the prompt's trailing space is
 * part of the comparison; a changed prompt is not output; a prompt past the
 * buffer is never read (the cursor row stays out). */
int test_runcmd_capture_prompt_rules(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 60, 100);
    RunCmdCapture c;
    memset(&c, 0, sizeof c);
    rc_feed(t, "user@h:~$ ");
    cap_run(t, &c, "ls", "ls\r\nout1\r\nout2\r\nuser@h:~$ ");
    ASSERT_EQ((int)c.flags, 0);
    ASSERT_HEAD(c, "out1\nout2");
    ASSERT_EQ((int)c.prompt_len, 10);
    cap_free(&c);

    /* only the prompt on the row: nothing added, EMPTY */
    RunCmdCapture d;
    memset(&d, 0, sizeof d);
    cap_run(t, &d, "true", "true\r\nuser@h:~$ ");
    ASSERT_EQ((int)d.flags, 8);
    ASSERT_NULL(d.head);
    cap_free(&d);
    term_free(t);

    /* a prompt that changed (cd) is included as the last line (C0: dropping it
     * lost output that had no newline and hid a change of host from the model) */
    Terminal *u = term_init(10, 60, 100);
    RunCmdCapture e;
    memset(&e, 0, sizeof e);
    rc_feed(u, "user@h:~$ ");
    cap_run(u, &e, "cd /tmp", "cd /tmp\r\nuser@h:/tmp$ ");
    ASSERT_HEAD(e, "user@h:/tmp$");
    ASSERT_EQ((int)e.flags, 0);
    cap_free(&e);
    term_free(u);

    /* a prompt of 300 bytes is not recorded: the cursor row is left out */
    Terminal *w = term_init(10, 400, 100);
    RunCmdCapture f;
    memset(&f, 0, sizeof f);
    char longp[301];
    memset(longp, 'p', 300);
    longp[300] = '\0';
    rc_feed(w, longp);
    runcmd_capture_start(&f, w);
    ASSERT_EQ((int)f.prompt_len, 0);
    ASSERT_EQ(f.prompt_long, 1);
    rc_feed(w, "x\r\nout\r\n");
    rc_feed(w, longp);
    ASSERT_EQ(runcmd_capture_take(&f, w, "x", 4096), 1);
    ASSERT_HEAD(f, "out");
    cap_free(&f);
    term_free(w);
    TEST_END();
}

/* The cursor row's text (C0, replacing R49's prompt fallback): ends with the
 * recorded prompt -> strip it, keep the rest; equals it -> nothing; else the
 * whole text, last. A prompt that changed is therefore output, never dropped:
 * a change of host or a REPL shows, and so does output with no final newline.
 * Expected values are literals. */
int test_runcmd_capture_changing_prompt(void)
{
    TEST_BEGIN();
    /* `false` under a prompt that counts: the new prompt is the last line */
    Terminal *t = term_init(10, 40, 100);
    RunCmdCapture c;
    memset(&c, 0, sizeof c);
    rc_feed(t, "[0] $ ");
    cap_run(t, &c, "false", "false\r\n[1] $ ");
    ASSERT_HEAD(c, "[1] $");
    ASSERT_NULL(c.tail);
    ASSERT_EQ((int)c.omitted_bytes, 0);
    ASSERT_EQ((int)c.flags, 0);
    ASSERT_EQ(c.captured, 1);

    /* the next command starts from the prompt as it now is */
    RunCmdCapture d;
    memset(&d, 0, sizeof d);
    cap_run(t, &d, "false", "false\r\n[2] $ ");
    ASSERT_HEAD(d, "[2] $");
    ASSERT_EQ((int)d.flags, 0);

    /* with output, the changed prompt follows it as the last line */
    RunCmdCapture e;
    memset(&e, 0, sizeof e);
    cap_run(t, &e, "ls", "ls\r\nout1\r\nout2\r\n[3] $ ");
    ASSERT_EQ((int)e.flags, 0);
    ASSERT_HEAD(e, "out1\nout2\n[3] $");

    /* an unchanged prompt is still EMPTY */
    RunCmdCapture f;
    memset(&f, 0, sizeof f);
    cap_run(t, &f, "true", "true\r\n[3] $ ");
    ASSERT_NULL(f.head);
    ASSERT_EQ((int)f.flags, 8);

    /* a cursor row that is not a prompt is output: added whole, trimmed */
    RunCmdCapture g;
    memset(&g, 0, sizeof g);
    cap_run(t, &g, "apt x", "apt x\r\nProgress: 50  ");
    ASSERT_EQ((int)g.flags, 0);
    ASSERT_HEAD(g, "Progress: 50");
    cap_free(&c);
    cap_free(&d);
    cap_free(&e);
    cap_free(&f);
    cap_free(&g);
    term_free(t);

    /* a changed prompt that ends with the old one is stripped, the rest kept */
    Terminal *u = term_init(10, 40, 100);
    RunCmdCapture h;
    memset(&h, 0, sizeof h);
    rc_feed(u, "$ ");
    cap_run(u, &h, "printf foo", "printf foo\r\nfoo$ ");
    ASSERT_EQ((int)h.flags, 0);
    ASSERT_HEAD(h, "foo");
    cap_free(&h);

    /* output without a newline that reads like a prompt is kept */
    RunCmdCapture k;
    memset(&k, 0, sizeof k);
    cap_run(u, &k, "x", "x\r\n#1 > ");
    ASSERT_HEAD(k, "#1 >");
    ASSERT_EQ((int)k.flags, 0);
    cap_free(&k);

    /* and a progress line ending in '%' (a zsh prompt character) */
    RunCmdCapture m;
    memset(&m, 0, sizeof m);
    cap_run(u, &m, "run", "run\r\nprogress 50%");
    ASSERT_HEAD(m, "progress 50%");
    ASSERT_EQ((int)m.flags, 0);
    cap_free(&m);
    term_free(u);
    TEST_END();
}

/* The cases that made the old fallback lose output (C0): every capture's final
 * text, literal. */
int test_runcmd_capture_no_prompt_fallback(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 60, 100);
    RunCmdCapture c;
    memset(&c, 0, sizeof c);
    /* ssh to another host, no banner: the remote prompt is the answer */
    rc_feed(t, "u@local:~$ ");
    cap_run(t, &c, "ssh web1", "ssh web1\r\ndeploy@web1:~$ ");
    ASSERT_HEAD(c, "deploy@web1:~$");
    ASSERT_EQ((int)c.flags, 0);
    cap_free(&c);
    term_free(t);

    /* a REPL: its banner, then its prompt */
    Terminal *u = term_init(10, 60, 100);
    RunCmdCapture d;
    memset(&d, 0, sizeof d);
    rc_feed(u, "$ ");
    cap_run(u, &d, "python3", "python3\r\nPython 3.12.1\r\n>>> ");
    ASSERT_HEAD(d, "Python 3.12.1\n>>>");
    ASSERT_EQ((int)d.flags, 0);
    cap_free(&d);
    term_free(u);

    /* output with no final newline, and the directory changed */
    Terminal *v = term_init(10, 60, 100);
    RunCmdCapture e;
    memset(&e, 0, sizeof e);
    rc_feed(v, "u@h:~$ ");
    cap_run(v, &e, "cd /tmp && printf foo", "cd /tmp && printf foo\r\nfoou@h:/tmp$ ");
    ASSERT_HEAD(e, "foou@h:/tmp$");
    ASSERT_EQ((int)e.flags, 0);
    cap_free(&e);
    term_free(v);

    /* the same output, prompt unchanged: the prompt is stripped */
    Terminal *w = term_init(10, 60, 100);
    RunCmdCapture f;
    memset(&f, 0, sizeof f);
    rc_feed(w, "u@h:~$ ");
    cap_run(w, &f, "printf foo", "printf foo\r\nfoou@h:~$ ");
    ASSERT_HEAD(f, "foo");
    ASSERT_EQ((int)f.flags, 0);
    cap_free(&f);
    term_free(w);

    /* `false` under a prompt that shows the status */
    Terminal *x = term_init(10, 60, 100);
    RunCmdCapture g;
    memset(&g, 0, sizeof g);
    rc_feed(x, "[0] $ ");
    cap_run(x, &g, "false", "false\r\n[1] $ ");
    ASSERT_HEAD(g, "[1] $");
    ASSERT_EQ((int)g.flags, 0);
    cap_free(&g);
    term_free(x);

    /* a progress line left on the cursor row */
    Terminal *y = term_init(10, 60, 100);
    RunCmdCapture h;
    memset(&h, 0, sizeof h);
    rc_feed(y, "$ ");
    cap_run(y, &h, "run", "run\r\nprogress 50%");
    ASSERT_HEAD(h, "progress 50%");
    ASSERT_EQ((int)h.flags, 0);
    cap_free(&h);
    term_free(y);
    TEST_END();
}

/* Starting again re-arms the capture: captured, flags and the excerpt reset. */
int test_runcmd_capture_start_resets(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 40, 100);
    RunCmdCapture c;
    memset(&c, 0, sizeof c);
    rc_feed(t, "$ ");
    cap_run(t, &c, "ls", "ls\r\nout\r\n$ ");
    ASSERT_EQ(c.captured, 1);
    ASSERT_NOT_NULL(c.head);
    runcmd_capture_start(&c, t);
    ASSERT_EQ(c.started, 1);
    ASSERT_EQ(c.captured, 0);
    ASSERT_EQ((int)c.flags, 0);
    ASSERT_NULL(c.head);
    ASSERT_NULL(c.tail);
    ASSERT_EQ((int)c.head_len, 0);
    rc_feed(t, "ls\r\nsecond\r\n$ ");
    ASSERT_EQ(runcmd_capture_take(&c, t, "ls", 4096), 1);
    ASSERT_HEAD(c, "second");
    cap_free(&c);
    term_free(t);
    TEST_END();
}

/* An allocation failure with output on the cursor's row: dropped, never
 * "no output", never a half-joined text. Call 1 is the cursor row's text,
 * call 2 the joined text, call 3 the cut's head. */
int test_runcmd_capture_take_oom_cursor_row(void)
{
    TEST_BEGIN();
    for (int at = 1; at <= 3; at++) {
        Terminal *t = term_init(10, 40, 100);
        RunCmdCapture c;
        memset(&c, 0, sizeof c);
        rc_feed(t, "user@h:~$ ");
        runcmd_capture_start(&c, t);
        rc_feed(t, "cat f\r\nl1\r\nl2user@h:~$ ");
        runcmd_set_alloc_for_test(plan_failing_alloc);
        g_plan_alloc_calls = 0;
        g_plan_alloc_fail_at = at;
        ASSERT_EQ(runcmd_capture_take(&c, t, "cat f", 4096), 1);
        runcmd_set_alloc_for_test(NULL);
        ASSERT_EQ(c.captured, 1);
        ASSERT_NULL(c.head);
        ASSERT_NULL(c.tail);
        ASSERT_EQ((int)c.flags, 0);                          /* no EMPTY, no SCREEN */
        ASSERT_EQ((int)c.omitted_bytes, at == 3 ? 5 : 0);    /* the joined "l1\nl2" when only the cut failed */
        term_free(t);
    }
    TEST_END();
}

/* A blank cursor row, a multi-byte prompt, the 255/256-byte boundary and
 * typed-ahead text after the prompt. */
int test_runcmd_capture_prompt_edges(void)
{
    TEST_BEGIN();
    /* the prompt not drawn yet: a blank cursor row adds nothing */
    Terminal *t = term_init(10, 40, 100);
    RunCmdCapture c;
    memset(&c, 0, sizeof c);
    rc_feed(t, "$ ");
    cap_run(t, &c, "ls", "ls\r\nout\r\n");
    ASSERT_EQ((int)c.flags, 0);
    ASSERT_HEAD(c, "out");
    cap_free(&c);
    term_free(t);

    /* a multi-byte prompt: stripped whole, and "foo" before it survives */
    Terminal *u = term_init(10, 40, 100);
    RunCmdCapture d, e;
    memset(&d, 0, sizeof d);
    memset(&e, 0, sizeof e);
    rc_feed(u, "\xc3\xa9> ");
    cap_run(u, &d, "ls", "ls\r\nout\r\n\xc3\xa9> ");
    ASSERT_EQ((int)d.prompt_len, 4);
    ASSERT_HEAD(d, "out");
    cap_run(u, &e, "printf foo", "printf foo\r\nfoo\xc3\xa9> ");
    ASSERT_HEAD(e, "foo");
    cap_free(&d);
    cap_free(&e);
    term_free(u);

    /* the boundary: 255 bytes is recorded, 256 is not */
    char p255[256], p256[257];
    memset(p255, 'p', 255); p255[255] = '\0';
    memset(p256, 'p', 256); p256[256] = '\0';
    for (int k = 0; k < 2; k++) {
        const char *pr = k == 0 ? p255 : p256;
        Terminal *w = term_init(10, 400, 100);
        RunCmdCapture f, g;
        memset(&f, 0, sizeof f);
        memset(&g, 0, sizeof g);
        rc_feed(w, pr);
        runcmd_capture_start(&f, w);
        ASSERT_EQ((int)f.prompt_len, k == 0 ? 255 : 0);
        ASSERT_EQ(f.prompt_long, k);
        rc_feed(w, "x\r\nout\r\n");
        rc_feed(w, pr);
        ASSERT_EQ(runcmd_capture_take(&f, w, "x", 4096), 1);
        ASSERT_HEAD(f, "out");
        cap_free(&f);

        /* output with no final newline: kept at 255, the documented loss at 256 */
        rc_feed(w, "\r\n");
        rc_feed(w, pr);
        runcmd_capture_start(&g, w);
        ASSERT_EQ(g.prompt_long, k);
        rc_feed(w, "y\r\nfoo");
        rc_feed(w, pr);
        ASSERT_EQ(runcmd_capture_take(&g, w, "y", 4096), 1);
        if (k == 0) {
            ASSERT_HEAD(g, "foo");
        } else {
            ASSERT_NULL(g.head);
            ASSERT_EQ((int)g.flags, (int)RUNCMD_CAP_EMPTY);
        }
        cap_free(&g);
        term_free(w);
    }

    /* 128 two-byte characters are 256 bytes: not recorded */
    Terminal *m = term_init(10, 400, 100);
    RunCmdCapture h;
    memset(&h, 0, sizeof h);
    for (int i = 0; i < 128; i++) rc_feed(m, "\xc3\xa9");
    runcmd_capture_start(&h, m);
    ASSERT_EQ(h.prompt_long, 1);
    ASSERT_EQ((int)h.prompt_len, 0);
    term_free(m);

    /* typed-ahead text after the prompt shows as a last line */
    Terminal *v = term_init(10, 40, 100);
    RunCmdCapture i2;
    memset(&i2, 0, sizeof i2);
    rc_feed(v, "$ ");
    cap_run(v, &i2, "run", "run\r\nout\r\n$ ls");
    ASSERT_HEAD(i2, "out\n$ ls");
    cap_free(&i2);
    term_free(v);
    TEST_END();
}

/* ---- Review of B1-B11 (FW4): one Stop wording, never-captured, aging by command rounds ---- */

/* The Stop wording is spec decision 13's table text, spelled out here (not
 * through the source's define): a semicolon, in the note and inside the
 * EXECUTING note's brackets alike. */
int test_runcmd_stop_wording_literals(void)
{
    TEST_BEGIN();
    RunCmdReply *r = plan_runs(3);
    ASSERT_NOT_NULL(r);
    const ApprovalStatus st[3] = { APPROVE_EXECUTING, APPROVE_APPROVED, APPROVE_PENDING };
    ApprovalQueue q;
    queue_of(&q, r, st, 3);
    cap_excerpt(&r->calls[0], "rows so far", NULL, 0, 0);
    AiToolResult res[3];
    ASSERT_EQ(runcmd_build_results(r, &q, RUNCMD_CAUSE_STOP, res), 3);
    ASSERT_STR_EQ(res[0].tool_note,
        "the panel stopped waiting; the command may still be running "
        "(stopped by the user; do not run it again unless the user asks)");
    ASSERT_STR_EQ(res[1].tool_note,
        "not run: stopped by the user; do not run it again unless the user asks");
    ASSERT_STR_EQ(res[2].tool_note,
        "not run: stopped by the user; do not run it again unless the user asks");
    free_results(res, 3);
    runcmd_reply_free(r);
    TEST_END();
}

/* A COMPLETED or EXECUTING call whose capture never ran says so; it is never
 * a bare "ran" (spec decision 13, review of B1-B11). */
int test_runcmd_never_captured_notes(void)
{
    TEST_BEGIN();
    RunCmdReply *r = plan_runs(2);
    ASSERT_NOT_NULL(r);
    const ApprovalStatus st[2] = { APPROVE_COMPLETED, APPROVE_EXECUTING };
    ApprovalQueue q;
    queue_of(&q, r, st, 2);                            /* no capture on either call */
    AiToolResult res[2];
    ASSERT_EQ(runcmd_build_results(r, &q, RUNCMD_CAUSE_SETTLED, res), 2);
    ASSERT_STR_EQ(res[0].tool_note, "ran; output not captured");
    ASSERT_STR_EQ(res[1].tool_note,
        "the panel stopped waiting; the command may still be running "
        "(the batch finished); output not captured");
    ASSERT_NULL(res[0].content);
    ASSERT_NULL(res[1].content);
    ASSERT_EQ(runcmd_build_results(r, &q, RUNCMD_CAUSE_RETRY, res), 2);
    ASSERT_STR_EQ(res[1].tool_note,
        "ran; the panel stopped waiting; the command may still be running "
        "(the user retried); output not captured");
    ASSERT_EQ(runcmd_build_results(r, &q, RUNCMD_CAUSE_STOP, res), 2);
    ASSERT_STR_EQ(res[1].tool_note,
        "the panel stopped waiting; the command may still be running "
        "(stopped by the user; do not run it again unless the user asks); "
        "output not captured");
    /* a call that was captured (an empty screen) keeps its own note */
    cap_excerpt(&r->calls[0], NULL, NULL, 0, RUNCMD_CAP_EMPTY);
    ASSERT_EQ(runcmd_build_results(r, &q, RUNCMD_CAUSE_SETTLED, res), 2);
    ASSERT_STR_EQ(res[0].tool_note, "ran; no output on the screen");
    runcmd_reply_free(r);
    TEST_END();
}

/* One tool round of a single call: name, content (NULL: notes-only), cut
 * (omit_at, omitted) and note. */
static void add_one_round(AiConversation *c, int round, const char *name,
                          const char *content, size_t omit_at, size_t omitted,
                          const char *note)
{
    AiToolCall call;
    AiToolResult res;
    char id[16];
    snprintf(id, sizeof(id), "t%d", round);
    set_call(&call, id, name,
             strcmp(name, RUNCMD_TOOL_NAME) == 0 ? "{\"command\":\"ls\"}" : "{\"query\":\"q\"}");
    memset(&res, 0, sizeof(res));
    snprintf(res.tool_use_id, sizeof(res.tool_use_id), "%s", id);
    if (content) { res.content = rc_dup(content); res.content_len = strlen(content); }
    res.omit_at = omit_at;
    res.omitted_bytes = omitted;
    snprintf(res.tool_note, sizeof(res.tool_note), "%s", note);
    agentic_add_assistant_tool_msg_ex(c, "", NULL, NULL, NULL, &call, 1, NULL);
    agentic_add_tool_results(c, &call, &res, 1);
    free(res.content);
}

/* The stub says the output is gone, so the note's "output cut: N bytes
 * omitted" goes with it; the rest of the note and its joins stay. */
int test_runcmd_age_removes_cut_note(void)
{
    TEST_BEGIN();
    AiConversation *c = (AiConversation *)calloc(1, sizeof(*c));
    ASSERT_NOT_NULL(c);
    ai_conv_init(c, "m");
    ai_conv_add(c, AI_ROLE_USER, "go");
    char big[201];
    memset(big, 'o', 200); big[200] = '\0';
    add_one_round(c, 1, RUNCMD_TOOL_NAME, big, 100, 5000,
                  "ran; output cut: 5000 bytes omitted from the middle");
    add_one_round(c, 2, RUNCMD_TOOL_NAME, big, 100, 5000,
                  "ran; the screen changed while the command ran; this is the screen as it ended; "
                  "output cut: 5000 bytes omitted from the middle");
    add_one_round(c, 3, RUNCMD_TOOL_NAME, big, 100, 5000,
                  "output cut: 5000 bytes omitted from the middle; later words");
    add_one_round(c, 4, RUNCMD_TOOL_NAME, big, 100, 5000,
                  "ran; output cut: 5000 bytes omitted from the middle");
    add_one_round(c, 5, RUNCMD_TOOL_NAME, big, 100, 5000,
                  "ran; output cut: 5000 bytes omitted from the middle");
    ASSERT_EQ(runcmd_age_results(c), 3);
    const AiMessage *m1 = &c->messages[2];
    ASSERT_EQ((int)m1->role, (int)AI_ROLE_TOOL);
    ASSERT_STR_EQ(m1->parts[0].content, RUNCMD_AGED_STUB);
    ASSERT_STR_EQ(m1->parts[0].tool_note, "ran");
    ASSERT_STR_EQ(c->messages[4].parts[0].content, RUNCMD_AGED_STUB);
    ASSERT_STR_EQ(c->messages[4].parts[0].tool_note,
        "ran; the screen changed while the command ran; this is the screen as it ended");
    ASSERT_STR_EQ(c->messages[6].parts[0].content, RUNCMD_AGED_STUB);
    ASSERT_STR_EQ(c->messages[6].parts[0].tool_note, "later words");
    /* the newest two rounds keep their output and their cut note */
    ASSERT_STR_EQ(c->messages[8].parts[0].tool_note,
                  "ran; output cut: 5000 bytes omitted from the middle");
    ASSERT_EQ((int)c->messages[8].parts[0].omitted_bytes, 5000);
    ASSERT_STR_EQ(c->messages[10].parts[0].tool_note,
                  "ran; output cut: 5000 bytes omitted from the middle");
    ASSERT_EQ(runcmd_age_results(c), 0);
    ai_conv_reset(c);
    free(c);
    TEST_END();
}

/* The two join shapes of the cut note that the test above does not reach: a
 * note that is only the cut note ends empty, and a cut note between two
 * phrases leaves them joined by one "; ". */
int test_runcmd_age_cut_note_joins(void)
{
    TEST_BEGIN();
    AiConversation *c = (AiConversation *)calloc(1, sizeof(*c));
    ASSERT_NOT_NULL(c);
    ai_conv_init(c, "m");
    ai_conv_add(c, AI_ROLE_USER, "go");
    char big[201];
    memset(big, 'o', 200); big[200] = '\0';
    add_one_round(c, 1, RUNCMD_TOOL_NAME, big, 100, 5000,
                  "output cut: 5000 bytes omitted from the middle");
    add_one_round(c, 2, RUNCMD_TOOL_NAME, big, 100, 5000,
                  "a; output cut: 5000 bytes omitted from the middle; b");
    add_one_round(c, 3, RUNCMD_TOOL_NAME, big, 0, 0, "ran");
    add_one_round(c, 4, RUNCMD_TOOL_NAME, big, 0, 0, "ran");
    ASSERT_EQ(runcmd_age_results(c), 2);
    ASSERT_STR_EQ(c->messages[2].parts[0].content, RUNCMD_AGED_STUB);
    ASSERT_STR_EQ(c->messages[2].parts[0].tool_note, "");
    ASSERT_STR_EQ(c->messages[4].parts[0].content, RUNCMD_AGED_STUB);
    ASSERT_STR_EQ(c->messages[4].parts[0].tool_note, "a; b");
    ai_conv_reset(c);
    free(c);
    TEST_END();
}

/* Aging counts run_command rounds: other results between them age nothing. */
int test_runcmd_age_counts_command_rounds(void)
{
    TEST_BEGIN();
    AiConversation *c = (AiConversation *)calloc(1, sizeof(*c));
    ASSERT_NOT_NULL(c);
    ai_conv_init(c, "m");
    ai_conv_add(c, AI_ROLE_USER, "go");
    char big[201];
    memset(big, 'o', 200); big[200] = '\0';
    add_one_round(c, 1, RUNCMD_TOOL_NAME, big, 0, 0, "ran");
    add_one_round(c, 2, "doc_search", "found", 0, 0, "");
    add_one_round(c, 3, RUNCMD_TOOL_NAME, big, 0, 0, "ran");
    add_one_round(c, 4, "doc_search", "found", 0, 0, "");
    add_one_round(c, 5, RUNCMD_TOOL_NAME, big, 0, 0, "ran");
    add_one_round(c, 6, "doc_search", "found", 0, 0, "");
    add_one_round(c, 7, "doc_search", "found", 0, 0, "");
    ASSERT_TRUE(ai_conv_tool_pairs_well_formed(c));
    ASSERT_EQ(runcmd_age_results(c), 1);               /* only the oldest of three command rounds */
    ASSERT_STR_EQ(c->messages[2].parts[0].content, RUNCMD_AGED_STUB);
    ASSERT_STR_EQ(c->messages[6].parts[0].content, big);
    ASSERT_STR_EQ(c->messages[10].parts[0].content, big);
    for (int m = 4; m < 14; m += 4)                    /* the other results are untouched */
        ASSERT_STR_EQ(c->messages[m].parts[0].content, "found");
    /* the part check agrees: the coming append (a command round) ages round 3 */
    ASSERT_EQ(runcmd_part_ages(c, 6, &c->messages[6].parts[0], 1), 1);
    ASSERT_EQ(runcmd_part_ages(c, 6, &c->messages[6].parts[0], 2), 0);
    ASSERT_EQ(runcmd_part_ages(c, 10, &c->messages[10].parts[0], 1), 0);
    ai_conv_reset(c);
    free(c);
    TEST_END();
}

/* The estimate follows the same rule: with other turns between command rounds
 * the newest command round counts in full, the two before it as the stub. */
int test_runcmd_estimate_follows_command_rounds(void)
{
    TEST_BEGIN();
    AiConversation *a = (AiConversation *)calloc(1, sizeof(*a));
    AiConversation *b = (AiConversation *)calloc(1, sizeof(*b));
    ASSERT_NOT_NULL(a);
    ASSERT_NOT_NULL(b);
    ai_conv_init(a, "m");
    ai_conv_init(b, "m");
    ai_conv_add(a, AI_ROLE_USER, "go");
    ai_conv_add(b, AI_ROLE_USER, "go");
    char big[201];
    memset(big, 'o', 200); big[200] = '\0';
    char stub[256];
    snprintf(stub, sizeof(stub), "%s", RUNCMD_AGED_STUB);
    for (int round = 1; round <= 7; round++) {
        int cmd = round <= 5 && round % 2 == 1;           /* command rounds 1, 3, 5; other 2, 4, 6, 7 */
        add_one_round(a, round, cmd ? RUNCMD_TOOL_NAME : "doc_search",
                      cmd ? big : "found", 0, 0, cmd ? "ran" : "");
        /* B: command rounds 1 and 3 already the stub */
        add_one_round(b, round, cmd ? RUNCMD_TOOL_NAME : "doc_search",
                      cmd ? (round < 5 ? stub : big) : "found", 0, 0, cmd ? "ran" : "");
    }
    ASSERT_EQ((int)runcmd_request_estimate(a, "anthropic", 0, 0),
              (int)runcmd_request_estimate(b, "anthropic", 0, 0));
    /* the newest command round counts in full: 100 more bytes there, 100
     * more in the estimate (other turns after it do not age it) */
    AiConversation *c = (AiConversation *)calloc(1, sizeof(*c));
    ASSERT_NOT_NULL(c);
    ai_conv_init(c, "m");
    ai_conv_add(c, AI_ROLE_USER, "go");
    char bigger[301];
    memset(bigger, 'o', 300); bigger[300] = '\0';
    for (int round = 1; round <= 7; round++) {
        int cmd = round <= 5 && round % 2 == 1;
        add_one_round(c, round, cmd ? RUNCMD_TOOL_NAME : "doc_search",
                      cmd ? (round == 5 ? bigger : big) : "found", 0, 0, cmd ? "ran" : "");
    }
    ASSERT_EQ((int)runcmd_request_estimate(c, "anthropic", 0, 0),
              (int)runcmd_request_estimate(a, "anthropic", 0, 0) + 100);
    ai_conv_reset(a); ai_conv_reset(b); ai_conv_reset(c);
    free(a); free(b); free(c);
    TEST_END();
}

/* ---- Task B15: calls are read from the stored turn; the planner-failure answer ---- */

/* The answer for a reply whose planner ran out of memory: one result per call,
 * the stored call's id, the note of spec decision 13's last row, is_error 0. */
int test_runcmd_oom_results(void)
{
    TEST_BEGIN();
    AiToolCall calls[3];
    AiToolResult res[3];
    set_call(&calls[0], "call_a", RUNCMD_TOOL_NAME, "{\"command\":\"ls\"}");
    set_call(&calls[1], "call_b", "doc_search", "{\"query\":\"q\"}");
    set_call(&calls[2], "call_c", RUNCMD_TOOL_NAME, "{}");
    memset(res, 0x55, sizeof(res));                 /* every element is zeroed first */
    ASSERT_EQ(runcmd_oom_results(calls, 3, res), 3);
    ASSERT_STR_EQ(res[0].tool_use_id, "call_a");
    ASSERT_STR_EQ(res[1].tool_use_id, "call_b");
    ASSERT_STR_EQ(res[2].tool_use_id, "call_c");
    for (int i = 0; i < 3; i++) {
        ASSERT_NULL(res[i].content);
        ASSERT_EQ((int)res[i].content_len, 0);
        ASSERT_EQ(res[i].is_error, 0);
        ASSERT_EQ((int)res[i].omit_at, 0);
        ASSERT_EQ((int)res[i].omitted_bytes, 0);
        ASSERT_STR_EQ(res[i].tool_note, "not run: Nutshell ran out of memory");
    }
    ASSERT_EQ(runcmd_oom_results(NULL, 3, res), -1);
    ASSERT_EQ(runcmd_oom_results(calls, 0, res), -1);
    ASSERT_EQ(runcmd_oom_results(calls, 3, NULL), -1);
    TEST_END();
}

/* The answer stores, pairs and builds a request body, whatever ids the
 * provider sent (C0 item 4). */
int test_runcmd_oom_results_store_and_pair(void)
{
    TEST_BEGIN();
    AiConversation *c = (AiConversation *)calloc(1, sizeof(*c));
    ASSERT_NOT_NULL(c);
    ai_conv_init(c, "m");
    ai_conv_add(c, AI_ROLE_SYSTEM, "You are an assistant.");
    ai_conv_add(c, AI_ROLE_USER, "go");
    AiToolCall calls[2];
    set_call(&calls[0], "", RUNCMD_TOOL_NAME, "{\"command\":\"ls\"}");
    set_call(&calls[1], "", RUNCMD_TOOL_NAME, "{\"command\":\"pwd\"}");
    ASSERT_EQ(agentic_add_assistant_tool_msg_ex(c, "", NULL, "anthropic", "m", calls, 2, NULL), 0);
    const AiMessage *turn = &c->messages[c->msg_count - 1];
    ASSERT_EQ(turn->n_tool_calls, 2);
    AiToolResult res[2];
    ASSERT_EQ(runcmd_oom_results(turn->tool_calls, turn->n_tool_calls, res), 2);
    ASSERT_EQ(agentic_add_tool_results(c, turn->tool_calls, res, 2), 0);
    ASSERT_TRUE(ai_conv_tool_pairs_well_formed(c));
    const AiMessage *rm = &c->messages[c->msg_count - 1];
    ASSERT_EQ((int)rm->role, (int)AI_ROLE_TOOL);
    ASSERT_EQ(rm->n_parts, 2);
    ASSERT_STR_EQ(rm->parts[0].tool_call_id, "call_1");
    ASSERT_STR_EQ(rm->parts[1].tool_call_id, "call_2");
    ai_conv_reset(c);
    free(c);
    TEST_END();
}

/* An id-less run_command call: the store makes the id up (call_1), the planner
 * reads that id from the stored turn, the results pair with it, and a request
 * body builds from the round. Reading the provider's own (empty) id instead
 * would plan a call with no id. `provider` is the one the turn is stored under
 * and the request goes to (another provider would render the turn as text). */
static int idless_round(const char *provider)
{
    AiConversation *c = (AiConversation *)calloc(1, sizeof(*c));
    char *body = (char *)malloc(AI_BODY_MAX);
    int ok = 0;
    RunCmdReply *r = NULL;
    if (!c || !body) goto done;
    ai_conv_init(c, "m");
    ai_conv_add(c, AI_ROLE_SYSTEM, "You are an assistant.");
    ai_conv_add(c, AI_ROLE_USER, "list the files");
    AiToolCall provider_calls[2];
    set_call(&provider_calls[0], "", RUNCMD_TOOL_NAME, "{\"command\":\"ls -la\",\"note\":\"list\"}");
    set_call(&provider_calls[1], "", RUNCMD_TOOL_NAME, "{\"command\":\"pwd\"}");
    if (agentic_add_assistant_tool_msg_ex(c, "", NULL, provider, "m", provider_calls, 2, NULL) != 0) goto done;

    /* the stored turn carries the made-up ids */
    const AiMessage *turn = &c->messages[c->msg_count - 1];
    if (turn->n_tool_calls != 2 || strcmp(turn->tool_calls[0].id, "call_1") != 0 ||
        strcmp(turn->tool_calls[1].id, "call_2") != 0 || !ai_conv_tool_calls_open(c)) goto done;

    /* plan from the stored calls: the ids are the stored ones */
    if (!runcmd_reply_has_call(turn->tool_calls, turn->n_tool_calls)) goto done;
    r = runcmd_plan(turn->tool_calls, turn->n_tool_calls);
    if (!r || r->n_slot != 2 || strcmp(r->calls[0].tool_use_id, "call_1") != 0 ||
        strcmp(r->calls[1].tool_use_id, "call_2") != 0 ||
        strcmp(r->calls[0].command, "ls -la") != 0) goto done;

    /* the whole-reply answer pairs by those ids */
    AiToolResult res[2];
    if (runcmd_build_results(r, NULL, RUNCMD_CAUSE_NO_SLOT, res) != 2) goto done;
    int rc = agentic_add_tool_results(c, turn->tool_calls, res, 2);
    for (int i = 0; i < 2; i++) free(res[i].content);
    if (rc != 0 || !ai_conv_tool_pairs_well_formed(c) || ai_conv_tool_calls_open(c)) goto done;
    const AiMessage *rm = &c->messages[c->msg_count - 1];
    if (rm->role != AI_ROLE_TOOL || rm->n_parts != 2 ||
        strcmp(rm->parts[0].tool_call_id, "call_1") != 0 ||
        strcmp(rm->parts[1].tool_call_id, "call_2") != 0 ||
        strcmp(rm->parts[0].tool_name, RUNCMD_TOOL_NAME) != 0) goto done;

    /* a request builds from the round, the ids in it, and is valid JSON */
    AiBodyFrame frame = { NULL, FRAME_DELIM, 0 };
    size_t len = ai_build_request_body_frame(c, NULL, "[{\"name\":\"run_command\"}]",
                                             &frame, body, AI_BODY_MAX, 0, provider);
    if (len == 0 || !json_validate(body, len, NULL, 0)) goto done;
    if (!strstr(body, "\"call_1\"") || !strstr(body, "\"call_2\"") ||
        strstr(body, "\"id\":\"\"")) goto done;
    ok = 1;
done:
    runcmd_reply_free(r);
    if (c) { ai_conv_reset(c); free(c); }
    free(body);
    return ok;
}

int test_runcmd_idless_call_stores_plans_pairs_builds(void)
{
    TEST_BEGIN();
    ASSERT_TRUE(idless_round("anthropic"));
    ASSERT_TRUE(idless_round("openai"));
    TEST_END();
}

/* The results array may carry the provider's own empty ids: the store made the
 * ids up, so each result still pairs by position. */
int test_runcmd_idless_results_with_empty_ids_pair_by_position(void)
{
    TEST_BEGIN();
    AiConversation *c = (AiConversation *)calloc(1, sizeof(*c));
    ASSERT_NOT_NULL(c);
    ai_conv_init(c, "m");
    ai_conv_add(c, AI_ROLE_USER, "go");
    AiToolCall provider[1];
    set_call(&provider[0], "", RUNCMD_TOOL_NAME, "{\"command\":\"ls\"}");
    ASSERT_EQ(agentic_add_assistant_tool_msg_ex(c, "", NULL, "anthropic", "m", provider, 1, NULL), 0);
    AiToolResult res[1];
    memset(res, 0, sizeof(res));                     /* tool_use_id "" as the provider sent it */
    snprintf(res[0].tool_note, sizeof(res[0].tool_note), "ran");
    ASSERT_EQ(agentic_add_tool_results(c, provider, res, 1), 0);
    ASSERT_TRUE(ai_conv_tool_pairs_well_formed(c));
    ASSERT_STR_EQ(c->messages[c->msg_count - 1].parts[0].tool_call_id, "call_1");
    ai_conv_reset(c);
    free(c);
    TEST_END();
}

/* ---- Task B15 fix round: the rows of an answer without a card, one core text ---- */

int test_runcmd_status_text(void)
{
    TEST_BEGIN();
    char buf[200];
    ASSERT_TRUE(runcmd_status_text(RUNCMD_ROW_NO_SLOT, 3, buf, sizeof(buf)) > 0);
    ASSERT_STR_EQ(buf, "[no command in this reply could run: 3 refused; type a message to carry on]");
    ASSERT_TRUE(runcmd_status_text(RUNCMD_ROW_SESSION_GONE, 2, buf, sizeof(buf)) > 0);
    ASSERT_STR_EQ(buf, "[no command in this reply could run: the session ended; type a message to carry on]");
    ASSERT_TRUE(runcmd_status_text(RUNCMD_ROW_SET_FULL, 2, buf, sizeof(buf)) > 0);
    ASSERT_STR_EQ(buf, "[no command in this reply could run: too many pending cards; type a message to carry on]");
    ASSERT_TRUE(runcmd_status_text(RUNCMD_ROW_PLANNER_OOM, 2, buf, sizeof(buf)) > 0);
    ASSERT_STR_EQ(buf, "[no command in this reply could run: Nutshell ran out of memory; type a message to carry on]");
    ASSERT_TRUE(runcmd_status_text(RUNCMD_ROW_REDUCED, 2, buf, sizeof(buf)) > 0);
    ASSERT_STR_EQ(buf, "[some results were reduced to notes: Nutshell ran out of memory]");
    ASSERT_TRUE(runcmd_status_text(RUNCMD_ROW_STORE_FAILED, 2, buf, sizeof(buf)) > 0);
    ASSERT_STR_EQ(buf, "[the command results could not be stored: Nutshell ran out of memory]");
    /* none, NULL and a buffer too small give nothing */
    snprintf(buf, sizeof(buf), "stale");
    ASSERT_EQ(runcmd_status_text(RUNCMD_ROW_NONE, 2, buf, sizeof(buf)), 0);
    ASSERT_STR_EQ(buf, "");
    ASSERT_EQ(runcmd_status_text(RUNCMD_ROW_NO_SLOT, 2, NULL, 0), 0);
    snprintf(buf, sizeof(buf), "stale");
    ASSERT_EQ(runcmd_status_text(RUNCMD_ROW_NO_SLOT, 2, buf, 10), 0);
    ASSERT_STR_EQ(buf, "");
    TEST_END();
}

/* The batch builder and the rebuild hash the same stored turn: an id-less
 * run_command turn is keyed by its made-up ids, so what the batch recorded
 * matches the turn on replay, and a turn with other ids does not. */
int test_runcmd_idless_batch_and_rebuild_hashes_agree(void)
{
    TEST_BEGIN();
    AiConversation *c = (AiConversation *)calloc(1, sizeof(*c));
    ASSERT_NOT_NULL(c);
    ai_conv_init(c, "m");
    ai_conv_add(c, AI_ROLE_USER, "go");
    AiToolCall provider[1];
    set_call(&provider[0], "", RUNCMD_TOOL_NAME, "{\"command\":\"ls\"}");
    ASSERT_EQ(agentic_add_assistant_tool_msg_ex(c, "", NULL, "anthropic", "m", provider, 1, NULL), 0);
    const AiMessage *turn = ai_conv_open_tool_turn(c);
    ASSERT_NOT_NULL(turn);
    const int idx = (int)(turn - c->messages);
    /* the batch side: the stored turn's calls */
    uint32_t batch_hash = cmd_run_log_reply_hash(ai_msg_content(turn), turn->content_len,
                                                 turn->tool_calls, turn->n_tool_calls);
    CmdRunRecord rec;
    memset(&rec, 0, sizeof(rec));
    rec.reply_msg = idx;
    rec.turn_hash = batch_hash;
    /* the rebuild side: the assistant turn after the results were appended */
    AiToolResult res[1];
    ASSERT_EQ(runcmd_oom_results(turn->tool_calls, 1, res), 1);
    ASSERT_EQ(agentic_add_tool_results(c, turn->tool_calls, res, 1), 0);
    const AiMessage *m = &c->messages[idx];
    uint32_t rebuild_hash = cmd_run_log_reply_hash(ai_msg_content(m), m->content_len,
                                                   m->tool_calls, m->n_tool_calls);
    ASSERT_TRUE(rebuild_hash == batch_hash);
    ASSERT_EQ(cmd_run_record_matches_hash(&rec, idx, 1, rebuild_hash), 1);
    /* hashing the provider's own (empty) id would not have matched */
    ASSERT_TRUE(cmd_run_log_reply_hash("", 0, provider, 1) != batch_hash);
    ai_conv_reset(c);
    free(c);
    TEST_END();
}

/* ---- The finish function's decisions (Task B16) ---- */

int test_runcmd_cause_captures_table(void)
{
    TEST_BEGIN();
    /* the terminal may still exist for every cause but the two that clear or
     * lose the conversation */
    static const struct { RunCmdCause c; int captures; } t[] = {
        { RUNCMD_CAUSE_SETTLED, 1 },        { RUNCMD_CAUSE_DECIDED, 1 },
        { RUNCMD_CAUSE_TIMEOUT, 1 },        { RUNCMD_CAUSE_RETRY, 1 },
        { RUNCMD_CAUSE_NOT_SENT, 1 },
        { RUNCMD_CAUSE_STOP, 1 },           { RUNCMD_CAUSE_TAB_SWITCH, 1 },
        { RUNCMD_CAUSE_SESSION_ENDED, 1 },  { RUNCMD_CAUSE_TYPED, 1 },
        { RUNCMD_CAUSE_NEW_CHAT, 0 },       { RUNCMD_CAUSE_SESSION_CLOSED, 0 },
        { RUNCMD_CAUSE_PANEL_CLOSED, 1 },   { RUNCMD_CAUSE_EVICTED, 1 },
        { RUNCMD_CAUSE_NO_SLOT, 1 },        { RUNCMD_CAUSE_SESSION_GONE, 1 },
        { RUNCMD_CAUSE_SET_FULL, 1 } };
    for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++)
        ASSERT_EQ(runcmd_cause_captures(t[i].c), t[i].captures);
    /* the path table reads the same answer */
    for (int p = 0; p < (int)RUNCMD_PATH_COUNT; p++) {
        RunCmdPathPlan pl = runcmd_path_plan((RunCmdPath)p);
        ASSERT_EQ(pl.capture, runcmd_cause_captures(pl.cause));
    }
    TEST_END();
}

int test_runcmd_finish_relaunches_conditions(void)
{
    TEST_BEGIN();
    /* the four causes that relaunch do so only for the displayed, idle owner
     * whose results were stored (governing principle) */
    static const RunCmdCause relaunching[] = {
        RUNCMD_CAUSE_SETTLED, RUNCMD_CAUSE_TIMEOUT, RUNCMD_CAUSE_NOT_SENT,
        RUNCMD_CAUSE_RETRY };
    for (size_t i = 0; i < sizeof(relaunching) / sizeof(relaunching[0]); i++) {
        const RunCmdCause c = relaunching[i];
        ASSERT_EQ(runcmd_finish_relaunches(c, 1, 0, 1), 1);
        ASSERT_EQ(runcmd_finish_relaunches(c, 0, 0, 1), 0);   /* a background owner */
        ASSERT_EQ(runcmd_finish_relaunches(c, 1, 1, 1), 0);   /* a stream is running */
        ASSERT_EQ(runcmd_finish_relaunches(c, 1, 0, 0), 0);   /* results not stored */
    }
    /* every other cause never relaunches, whatever the conditions say */
    static const RunCmdCause quiet[] = {
        RUNCMD_CAUSE_DECIDED, RUNCMD_CAUSE_STOP, RUNCMD_CAUSE_TAB_SWITCH,
        RUNCMD_CAUSE_SESSION_ENDED, RUNCMD_CAUSE_TYPED, RUNCMD_CAUSE_NEW_CHAT,
        RUNCMD_CAUSE_SESSION_CLOSED, RUNCMD_CAUSE_PANEL_CLOSED,
        RUNCMD_CAUSE_EVICTED, RUNCMD_CAUSE_NO_SLOT, RUNCMD_CAUSE_SESSION_GONE,
        RUNCMD_CAUSE_SET_FULL };
    for (size_t i = 0; i < sizeof(quiet) / sizeof(quiet[0]); i++)
        ASSERT_EQ(runcmd_finish_relaunches(quiet[i], 1, 0, 1), 0);
    TEST_END();
}

/* A command the dispatcher never wrote (no session, refused characters) is
 * answered as not run, even though its entry went through EXECUTING and
 * COMPLETED (review of B16). */
int test_runcmd_results_unsent_command(void)
{
    TEST_BEGIN();
    RunCmdReply *r = plan_runs(5);
    ASSERT_NOT_NULL(r);
    const ApprovalStatus st[5] = { APPROVE_COMPLETED, APPROVE_EXECUTING,
        APPROVE_DENIED, APPROVE_COMPLETED, APPROVE_COMPLETED };
    ApprovalQueue q;
    queue_of(&q, r, st, 5);
    r->calls[0].unsent = RUNCMD_UNSENT_NO_SESSION;
    r->calls[1].unsent = RUNCMD_UNSENT_UNSAFE;
    r->calls[2].unsent = RUNCMD_UNSENT_NO_SESSION;   /* not run for another reason */
    r->calls[3].unsent = RUNCMD_UNSENT_NONE;         /* written: "ran" as before */
    r->calls[4].unsent = RUNCMD_UNSENT_UNSAFE;
    cap_excerpt(&r->calls[0], "stale", NULL, 0, 0);  /* no excerpt is sent for it */
    cap_excerpt(&r->calls[3], "hello\n", NULL, 0, 0);
    r->calls[4].cap.started = 0;                     /* never started, never taken */

    AiToolResult res[5];
    ASSERT_EQ(runcmd_build_results(r, &q, RUNCMD_CAUSE_SETTLED, res), 5);
    ASSERT_STR_EQ(res[0].tool_note, "not run (session ended)");
    ASSERT_EQ(res[0].is_error, 0);
    ASSERT_NULL(res[0].content);
    ASSERT_STR_EQ(res[1].tool_note, "not run (command rejected: control characters)");
    ASSERT_EQ(res[1].is_error, 1);
    ASSERT_NULL(res[1].content);
    ASSERT_STR_EQ(res[2].tool_note, "not run (denied)");
    ASSERT_EQ(res[2].is_error, 0);
    ASSERT_STR_EQ(res[3].tool_note, "ran");
    ASSERT_EQ(res[3].is_error, 0);
    ASSERT_STR_EQ(res[3].content, "hello\n");
    ASSERT_STR_EQ(res[4].tool_note, "not run (command rejected: control characters)");
    ASSERT_EQ(res[4].is_error, 1);
    free_results(res, 5);
    runcmd_reply_free(r);
    TEST_END();
}

/* The panel puts a refused command back to APPROVED (cmd_dispatch_not_sent()):
 * it says why it did not run, and the ones after it that it stopped them. */
int test_runcmd_results_refused_command(void)
{
    TEST_BEGIN();
    static const struct { RunCmdUnsent unsent; const char *note; int is_error; } rows[] = {
        { RUNCMD_UNSENT_REFUSED, "not run (the session did not accept the command)", 0 },
        { RUNCMD_UNSENT_UNSAFE, "not run (command rejected: control characters)", 1 },
        { RUNCMD_UNSENT_NO_SESSION, "not run (session ended)", 0 } };
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); i++) {
        RunCmdReply *r = plan_runs(4);
        ASSERT_NOT_NULL(r);
        const ApprovalStatus st[4] = { APPROVE_COMPLETED, APPROVE_APPROVED,
                                       APPROVE_APPROVED, APPROVE_DENIED };
        ApprovalQueue q;
        queue_of(&q, r, st, 4);
        cap_excerpt(&r->calls[0], "hello\n", NULL, 0, 0);
        r->calls[1].unsent = rows[i].unsent;
        AiToolResult res[4];
        ASSERT_EQ(runcmd_build_results(r, &q, RUNCMD_CAUSE_NOT_SENT, res), 4);
        ASSERT_STR_EQ(res[0].tool_note, "ran");
        ASSERT_STR_EQ(res[1].tool_note, rows[i].note);
        ASSERT_EQ(res[1].is_error, rows[i].is_error);
        ASSERT_NULL(res[1].content);
        ASSERT_STR_EQ(res[2].tool_note,
                      "cancelled before it was sent (an earlier command could not be sent)");
        ASSERT_STR_EQ(res[3].tool_note, "not run (denied)");
        free_results(res, 4);
        runcmd_reply_free(r);
    }
    TEST_END();
}

/* Only a finish that leaves the session in place and starts no request of its
 * own may start the next approved batch (review of B16, fix round 2). */
int test_runcmd_cause_starts_next_table(void)
{
    TEST_BEGIN();
    static const struct { RunCmdCause c; int starts; } t[] = {
        { RUNCMD_CAUSE_SETTLED, 1 },        { RUNCMD_CAUSE_DECIDED, 1 },
        { RUNCMD_CAUSE_TIMEOUT, 1 },        { RUNCMD_CAUSE_STOP, 1 },
        { RUNCMD_CAUSE_NOT_SENT, 1 },
        { RUNCMD_CAUSE_RETRY, 0 },          { RUNCMD_CAUSE_TYPED, 0 },
        { RUNCMD_CAUSE_TAB_SWITCH, 0 },     { RUNCMD_CAUSE_SESSION_ENDED, 0 },
        { RUNCMD_CAUSE_NEW_CHAT, 0 },       { RUNCMD_CAUSE_SESSION_CLOSED, 0 },
        { RUNCMD_CAUSE_PANEL_CLOSED, 0 },   { RUNCMD_CAUSE_EVICTED, 0 },
        { RUNCMD_CAUSE_NO_SLOT, 0 },        { RUNCMD_CAUSE_SESSION_GONE, 0 },
        { RUNCMD_CAUSE_SET_FULL, 0 } };
    for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++)
        ASSERT_EQ(runcmd_cause_starts_next(t[i].c), t[i].starts);
    TEST_END();
}

int test_runcmd_estimate_counts_gemini_signature(void)
{
    TEST_BEGIN();
    AiConversation *c = (AiConversation *)calloc(1, sizeof(*c));
    ASSERT_NOT_NULL(c);
    ai_conv_init(c, "m");
    ai_conv_add(c, AI_ROLE_USER, "go");
    AiToolCall call;
    set_call(&call, "t1", RUNCMD_TOOL_NAME, "{\"command\":\"ls\"}");
    agentic_add_assistant_tool_msg_ex(c, "", NULL, "gemini", "m", &call, 1, "abcdefghij");
    size_t base = runcmd_request_estimate(c, "openai", 100, 0);
    /* the 52-byte frame of the extra_content block plus the 10 signature bytes */
    ASSERT_EQ((int)(runcmd_request_estimate(c, "gemini", 100, 0) - base), 62);
    ASSERT_EQ((int)(runcmd_request_estimate(c, "moonshot", 100, 0) - base), 0);
    ai_conv_reset(c);
    free(c);
    TEST_END();
}

/* ---- H3: the rows of a call that is on no card line ---- */

int test_runcmd_unqueued_rows(void)
{
    TEST_BEGIN();
    AiToolCall *c = calloc(17, sizeof(*c));
    ASSERT_NOT_NULL(c);
    for (int i = 0; i < 17; i++) set_cmd_call(&c[i], i);
    RunCmdReply *r = runcmd_plan(c, 17);
    ASSERT_NOT_NULL(r);
    char out[RUNCMD_ROW_TEXT_MAX];

    /* A queued SLOT call is on the card: no row. */
    r->calls[0].entry = 0;
    ASSERT_EQ((int)runcmd_unqueued_note(&r->calls[0], out, sizeof(out)), 0);
    ASSERT_STR_EQ(out, "");
    ASSERT_EQ((int)runcmd_unqueued_row(&r->calls[0], out, sizeof(out)), 0);
    ASSERT_STR_EQ(out, "");

    /* A SLOT call the queue refused (entry -1). */
    ASSERT_EQ(r->calls[1].entry, -1);
    ASSERT_TRUE(runcmd_unqueued_note(&r->calls[1], out, sizeof(out)) > 0);
    ASSERT_STR_EQ(out, "not run (refused by the approval queue)");
    ASSERT_TRUE(runcmd_unqueued_row(&r->calls[1], out, sizeof(out)) > 0);
    ASSERT_STR_EQ(out, "not run (refused by the approval queue): echo 1");

    /* The 17th call is OVER_CAP. */
    ASSERT_EQ(r->calls[16].kind, RUNCMD_KIND_OVER_CAP);
    runcmd_unqueued_row(&r->calls[16], out, sizeof(out));
    ASSERT_STR_EQ(out,
        "not run (too many commands in one reply; at most 16): echo 16");

    /* The note is the one runcmd_build_results gives the call. */
    AiToolResult res[17];
    ASSERT_EQ(runcmd_build_results(r, NULL, RUNCMD_CAUSE_SETTLED, res), 17);
    char note[160];
    runcmd_unqueued_note(&r->calls[16], note, sizeof(note));
    ASSERT_STR_EQ(res[16].tool_note, note);
    runcmd_unqueued_note(&r->calls[1], note, sizeof(note));
    ASSERT_STR_EQ(res[1].tool_note, note);
    for (int i = 0; i < 17; i++) free(res[i].content);

    /* An INVALID call and an OTHER_TOOL call have no such row. */
    r->calls[2].kind = RUNCMD_KIND_INVALID;
    ASSERT_EQ((int)runcmd_unqueued_row(&r->calls[2], out, sizeof(out)), 0);
    r->calls[2].kind = RUNCMD_KIND_OTHER_TOOL;
    ASSERT_EQ((int)runcmd_unqueued_row(&r->calls[2], out, sizeof(out)), 0);

    /* The command is cut on a UTF-8 boundary to the buffer. */
    snprintf(r->calls[16].command, sizeof(r->calls[16].command),
             "\xC3\xA9\xC3\xA9\xC3\xA9");
    char small[58];   /* the 54-byte prefix, then room for 3 bytes: one e-acute */
    size_t n = runcmd_unqueued_row(&r->calls[16], small, sizeof(small));
    ASSERT_EQ((int)n, 56);
    ASSERT_EQ((int)strlen(small), 56);
    ASSERT_TRUE(utf8_whole(small));

    /* NULL and zero capacity. */
    ASSERT_EQ((int)runcmd_unqueued_row(NULL, out, sizeof(out)), 0);
    ASSERT_STR_EQ(out, "");
    ASSERT_EQ((int)runcmd_unqueued_row(&r->calls[16], NULL, 10), 0);
    ASSERT_EQ((int)runcmd_unqueued_row(&r->calls[16], out, 0), 0);
    runcmd_reply_free(r);
    free(c);
    TEST_END();
}

int test_runcmd_quoted_row(void)
{
    TEST_BEGIN();
    char out[RUNCMD_ROW_TEXT_MAX];
    ASSERT_EQ((int)runcmd_quoted_row("ls -la", out, sizeof(out)), 23);
    ASSERT_STR_EQ(out, "quoted, not run: ls -la");
    /* A 1023-byte command fits whole. */
    char big[1024];
    memset(big, 'x', 1023);
    big[1023] = '\0';
    ASSERT_EQ((int)runcmd_quoted_row(big, out, sizeof(out)), 17 + 1023);
    /* A small buffer cuts, on a UTF-8 boundary: 21 bytes leave room for 3 of
     * the command, so the cut falls between the lead and continuation byte of
     * the second e-acute and steps back to the whole first one. */
    char small[21];
    runcmd_quoted_row("\xC3\xA9\xC3\xA9\xC3\xA9", small, sizeof(small));
    ASSERT_STR_EQ(small, "quoted, not run: \xC3\xA9");
    ASSERT_EQ((int)runcmd_quoted_row(NULL, out, sizeof(out)), 0);
    ASSERT_STR_EQ(out, "");
    ASSERT_EQ((int)runcmd_quoted_row("ls", NULL, 10), 0);
    ASSERT_EQ((int)runcmd_quoted_row("ls", out, 0), 0);
    TEST_END();
}

/* The one-time note: which providers are told tools are not offered.
 * main told every provider without tools (gemini, custom, unknown) while
 * tools were configured; the branch must too, Custom with its own text. */
int test_provider_tools_note_table(void)
{
    TEST_BEGIN();
    /* mode: 0 Automatic, 1 On, 2 Off. Rows: provider, then the note for
     * each mode. 0 none, 1 general, 2 custom. */
    static const struct { const char *p; int want[3]; } t[] = {
        { "anthropic", { 0, 0, 0 } },
        { "openai",    { 0, 0, 0 } },
        { "deepseek",  { 0, 0, 0 } },
        { "moonshot",  { 0, 0, 0 } },
        { "gemini",    { 1, 0, 1 } },
        { "custom",    { 2, 0, 2 } },
        { "other",     { 1, 1, 1 } },
    };
    for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++)
        for (int m = 0; m < 3; m++)
            ASSERT_EQ(ai_provider_tools_note(t[i].p, m, 1), t[i].want[m]);

    /* no tools configured: never a note */
    for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++)
        for (int m = 0; m < 3; m++)
            ASSERT_EQ(ai_provider_tools_note(t[i].p, m, 0), 0);

    /* NULL is an unknown provider */
    ASSERT_EQ(ai_provider_tools_note(NULL, 0, 1), 1);
    ASSERT_EQ(ai_provider_tools_note(NULL, 0, 0), 0);

    ASSERT_NULL(ai_provider_tools_note_text(0));
    ASSERT_NULL(ai_provider_tools_note_text(3));
    ASSERT_NULL(ai_provider_tools_note_text(-1));
    ASSERT_STR_EQ(ai_provider_tools_note_text(2),
        "[Note: a Custom endpoint gets tools only with Settings > Provider > Commands as tool calls set to On]");
    ASSERT_STR_EQ(ai_provider_tools_note_text(1),
        "[Note: the assistant's tools are offered to Anthropic, OpenAI, DeepSeek and Moonshot; Gemini gets them with Settings > Provider > Commands as tool calls set to On]");
    TEST_END();
}

/* The row a cause adds when its results are stored: none for SESSION_ENDED
 * (the dispatcher tick draws the one "session ended" row), the whole-reply
 * causes keep theirs, everything else adds none. */
int test_runcmd_cancel_cause_row_session_ended(void)
{
    TEST_BEGIN();
    ASSERT_EQ((int)runcmd_cancel_cause_row(RUNCMD_CAUSE_SESSION_ENDED, 0),
              (int)RUNCMD_ROW_NONE);
    ASSERT_EQ((int)runcmd_cancel_cause_row(RUNCMD_CAUSE_SESSION_ENDED, 1),
              (int)RUNCMD_ROW_NONE);
    static const struct { RunCmdCause c; RunCmdStatusRow row; } table[] = {
        { RUNCMD_CAUSE_SETTLED,        RUNCMD_ROW_NONE },
        { RUNCMD_CAUSE_DECIDED,        RUNCMD_ROW_NONE },
        { RUNCMD_CAUSE_TIMEOUT,        RUNCMD_ROW_NONE },
        { RUNCMD_CAUSE_NOT_SENT,       RUNCMD_ROW_NONE },
        { RUNCMD_CAUSE_RETRY,          RUNCMD_ROW_NONE },
        { RUNCMD_CAUSE_STOP,           RUNCMD_ROW_NONE },
        { RUNCMD_CAUSE_TAB_SWITCH,     RUNCMD_ROW_NONE },
        { RUNCMD_CAUSE_TYPED,          RUNCMD_ROW_NONE },
        { RUNCMD_CAUSE_NEW_CHAT,       RUNCMD_ROW_NONE },
        { RUNCMD_CAUSE_SESSION_CLOSED, RUNCMD_ROW_NONE },
        { RUNCMD_CAUSE_PANEL_CLOSED,   RUNCMD_ROW_NONE },
        { RUNCMD_CAUSE_EVICTED,        RUNCMD_ROW_NONE },
        { RUNCMD_CAUSE_NO_SLOT,        RUNCMD_ROW_NO_SLOT },
        { RUNCMD_CAUSE_SESSION_GONE,   RUNCMD_ROW_SESSION_GONE },
        { RUNCMD_CAUSE_SET_FULL,       RUNCMD_ROW_SET_FULL },
    };
    for (size_t i = 0; i < sizeof(table) / sizeof(table[0]); i++) {
        ASSERT_EQ((int)runcmd_cancel_cause_row(table[i].c, 1), (int)table[i].row);
        ASSERT_EQ((int)runcmd_cancel_cause_row(table[i].c, 0), (int)table[i].row);
    }
    TEST_END();
}

int test_runcmd_capture_wide_and_marks(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(10, 40, 100);
    RunCmdCapture c;
    memset(&c, 0, sizeof c);
    rc_feed(t, "$ ");
    runcmd_capture_start(&c, t);
    rc_feed(t, "ls\r\n\xE4\xB8\xAD\xE6\x96\x87 e\xCC\x81\r\n$ ");
    ASSERT_EQ(runcmd_capture_take(&c, t, "ls", 4096), 1);
    ASSERT_NOT_NULL(c.head);
    ASSERT_STR_EQ(c.head, "\xE4\xB8\xAD\xE6\x96\x87 e\xCC\x81");
    cap_free(&c);
    term_free(t);
    TEST_END();
}
