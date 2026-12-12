/* tests/test_chat_rebuild.c -- the rules of the rebuilt AI display
 * (src/core/chat_rebuild.c). Expected strings are literals. */
#include "test_framework.h"
#include "chat_rebuild.h"
#include "ai_conv_guard.h"
#include "ai_agentic.h"
#include "ui_demo.h"
#include "run_command.h"
#include "tool_decision.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The list as one string, a line per item: a letter for its kind and its text
 * (a command row's command): U user, A reply text, K command, S status,
 * C tool call, R tool result. */
static void dump(const ChatMsgList *list, char *out, size_t cap)
{
    size_t n = 0;
    out[0] = '\0';
    for (const ChatMsgItem *it = list->head; it; it = it->next) {
        char k = '?';
        const char *text = it->text ? it->text : "";
        switch (it->type) {
        case CHAT_ITEM_USER:        k = 'U'; break;
        case CHAT_ITEM_AI_TEXT:     k = 'A'; break;
        case CHAT_ITEM_COMMAND:     k = 'K'; text = it->u.cmd.command; break;
        case CHAT_ITEM_STATUS:      k = 'S'; break;
        case CHAT_ITEM_TOOL_CALL:   k = 'C'; break;
        case CHAT_ITEM_TOOL_RESULT: k = 'R'; break;
        }
        int w = snprintf(out + n, cap - n, "%c:%s\n", k, text ? text : "");
        if (w < 0 || (size_t)w >= cap - n) return;
        n += (size_t)w;
    }
}

/* ---- chat_rebuild_call_text ---- */

int test_rebuild_call_text_variants(void) {
    TEST_BEGIN();
    AiToolCall c;
    char out[256];
    memset(&c, 0, sizeof(c));

    snprintf(c.name, sizeof(c.name), "web_search");
    snprintf(c.input_json, sizeof(c.input_json), "{\"query\":\"x\"}");
    ASSERT_TRUE(chat_rebuild_call_text(&c, out, sizeof(out)) > 0);
    ASSERT_STR_EQ(out, "using tool: web_search");

    snprintf(c.name, sizeof(c.name), "web_fetch");
    snprintf(c.input_json, sizeof(c.input_json),
             "{\"url\":\"https://example.com/a\"}");
    chat_rebuild_call_text(&c, out, sizeof(out));
    ASSERT_STR_EQ(out, "using tool: web_fetch - https://example.com/a");

    snprintf(c.name, sizeof(c.name), "run_command");
    snprintf(c.input_json, sizeof(c.input_json),
             "{\"command\":\"ls -la /tmp\",\"note\":\"look\"}");
    chat_rebuild_call_text(&c, out, sizeof(out));
    ASSERT_STR_EQ(out, "using tool: run_command - ls -la /tmp");

    /* No usable command: the plain row. */
    snprintf(c.input_json, sizeof(c.input_json), "{}");
    chat_rebuild_call_text(&c, out, sizeof(out));
    ASSERT_STR_EQ(out, "using tool: run_command");

    /* A command that does not fit is cut on a UTF-8 boundary. */
    snprintf(c.input_json, sizeof(c.input_json),
             "{\"command\":\"echo \xC3\xA9\xC3\xA9\xC3\xA9\"}");
    char small[22];                /* "using tool: run_command - " is 26 */
    ASSERT_EQ((int)chat_rebuild_call_text(&c, small, sizeof(small)), 21);
    ASSERT_STR_EQ(small, "using tool: run_comma");
    char mid[34];                  /* 26 + "echo " + 2 bytes of the first e-acute */
    chat_rebuild_call_text(&c, mid, sizeof(mid));
    ASSERT_STR_EQ(mid, "using tool: run_command - echo \xC3\xA9");

    /* NULL arguments. */
    ASSERT_EQ((int)chat_rebuild_call_text(NULL, out, sizeof(out)), 0);
    ASSERT_STR_EQ(out, "");
    ASSERT_EQ((int)chat_rebuild_call_text(&c, NULL, 10), 0);
    ASSERT_EQ((int)chat_rebuild_call_text(&c, out, 0), 0);
    TEST_END();
}

int test_rebuild_is_cut(void) {
    TEST_BEGIN();
    ASSERT_EQ(chat_rebuild_is_cut("", 0), 0);
    ASSERT_EQ(chat_rebuild_is_cut(NULL, 0), 0);
    ASSERT_EQ(chat_rebuild_is_cut("ran", 0), 0);
    ASSERT_EQ(chat_rebuild_is_cut("ran", 5), 1);
    ASSERT_EQ(chat_rebuild_is_cut("[truncated by nutshell at 65536 bytes]", 0), 1);
    ASSERT_EQ(chat_rebuild_is_cut("fetched\n[truncated by nutshell at 65536 bytes]", 0), 1);
    ASSERT_EQ(chat_rebuild_is_cut("[truncated by nutshell at 5 bytes]", 0), 0);
    TEST_END();
}

/* ---- chat_rebuild_part_rows ---- */

int test_rebuild_part_other_tool_note_and_preview(void) {
    TEST_BEGIN();
    ChatMsgList list;
    chat_msg_list_init(&list);
    char out[1024];
    chat_rebuild_part_rows(&list, "web_fetch", "fetched 2 pages", "hello", 5, 0, 0);
    dump(&list, out, sizeof(out));
    ASSERT_STR_EQ(out, "S:fetched 2 pages\nR:hello\n");
    chat_msg_list_clear(&list);

    /* No note: only the preview. */
    chat_rebuild_part_rows(&list, "web_search", "", "results", 7, 0, 0);
    dump(&list, out, sizeof(out));
    ASSERT_STR_EQ(out, "R:results\n");
    chat_msg_list_clear(&list);
    TEST_END();
}

int test_rebuild_part_long_content_is_not_a_cut(void) {
    TEST_BEGIN();
    ChatMsgList list;
    chat_msg_list_init(&list);
    char content[301];
    memset(content, 'x', 300);
    content[300] = '\0';
    chat_rebuild_part_rows(&list, "web_fetch", "", content, 300, 0, 0);
    ASSERT_EQ(list.count, 1);              /* the preview only: no cut row */
    ASSERT_EQ(list.head->type, CHAT_ITEM_TOOL_RESULT);
    ASSERT_EQ((int)strlen(list.head->text), 200);
    chat_msg_list_clear(&list);
    TEST_END();
}

int test_rebuild_part_cut_rows(void) {
    TEST_BEGIN();
    ChatMsgList list;
    chat_msg_list_init(&list);
    char out[1024];

    /* A recorded count says how much. */
    chat_rebuild_part_rows(&list, "web_fetch", "", "abc", 3, 1234, 0);
    dump(&list, out, sizeof(out));
    ASSERT_STR_EQ(out, "S:[web_fetch output cut: 1234 bytes omitted]\nR:abc\n");
    chat_msg_list_clear(&list);

    /* No count, but the note holds the cap's line: it names the cap. The
     * note's own newline reads as a space in its row. */
    chat_rebuild_part_rows(&list, "web_fetch",
                           "fetched\n[truncated by nutshell at 65536 bytes]",
                           "abc", 3, 0, 0);
    dump(&list, out, sizeof(out));
    ASSERT_STR_EQ(out,
        "S:fetched [truncated by nutshell at 65536 bytes]\n"
        "S:[web_fetch output truncated at 64 KiB]\n"
        "R:abc\n");
    chat_msg_list_clear(&list);

    /* No count and no cap line: no cut row, whatever the note says. */
    chat_rebuild_part_rows(&list, "web_fetch", "cut short by the site", "abc",
                           3, 0, 0);
    dump(&list, out, sizeof(out));
    ASSERT_STR_EQ(out, "S:cut short by the site\nR:abc\n");
    chat_msg_list_clear(&list);
    TEST_END();
}

int test_rebuild_part_preview_cut_on_utf8_boundary(void) {
    TEST_BEGIN();
    ChatMsgList list;
    chat_msg_list_init(&list);
    char content[260];
    memset(content, 'a', 199);
    memcpy(content + 199, "\xC3\xA9\xC3\xA9", 4);   /* bytes 199-202 */
    content[203] = '\0';
    chat_rebuild_part_rows(&list, "web_fetch", "", content, 203, 0, 0);
    ASSERT_EQ(list.count, 1);
    ASSERT_EQ((int)strlen(list.head->text), 199);    /* never half an e-acute */
    ASSERT_EQ((unsigned char)list.head->text[198], 'a');
    chat_msg_list_clear(&list);

    /* Exactly 200 bytes of ASCII: kept whole. */
    memset(content, 'b', 200);
    content[200] = '\0';
    chat_rebuild_part_rows(&list, "web_fetch", "", content, 200, 0, 0);
    ASSERT_EQ((int)strlen(list.head->text), 200);
    chat_msg_list_clear(&list);
    TEST_END();
}

int test_rebuild_part_run_command_has_no_preview(void) {
    TEST_BEGIN();
    ChatMsgList list;
    chat_msg_list_init(&list);
    char out[1024];
    chat_rebuild_part_rows(&list, "run_command",
                           "ran; output cut: 40 bytes omitted from the middle",
                           "head tail", 9, 40, 0);
    dump(&list, out, sizeof(out));
    ASSERT_STR_EQ(out,
        "S:ran; output cut: 40 bytes omitted from the middle\n"
        "S:[run_command output cut: 40 bytes omitted]\n");
    chat_msg_list_clear(&list);

    chat_rebuild_part_rows(&list, "run_command", "ran", "out", 3, 0, 0);
    dump(&list, out, sizeof(out));
    ASSERT_STR_EQ(out, "S:ran\n");
    chat_msg_list_clear(&list);
    TEST_END();
}

int test_rebuild_part_empty_covered_and_null(void) {
    TEST_BEGIN();
    ChatMsgList list;
    chat_msg_list_init(&list);
    /* Nothing to say: no rows (the old rebuild drew an empty one). */
    chat_rebuild_part_rows(&list, "web_search", "", NULL, 0, 0, 0);
    chat_rebuild_part_rows(&list, "web_search", NULL, "", 0, 0, 0);
    ASSERT_EQ(list.count, 0);
    /* A covered run_command result: the card says it all. */
    chat_rebuild_part_rows(&list, "run_command", "ran", "out", 3, 9, 1);
    ASSERT_EQ(list.count, 0);
    /* NULL list, NULL name. */
    chat_rebuild_part_rows(NULL, "web_fetch", "n", "c", 1, 0, 0);
    chat_rebuild_part_rows(&list, NULL, "n", "c", 1, 0, 0);
    ASSERT_EQ(list.count, 2);
    chat_msg_list_clear(&list);
    TEST_END();
}

/* ---- chat_rebuild_replay ---- */

static void conv_start(AiConversation *conv)
{
    ai_conv_init(conv, "m");
    ai_conv_add(conv, AI_ROLE_SYSTEM, "SYSTEM PROMPT");
}

static void set_call(AiToolCall *c, const char *id, const char *name,
                     const char *input)
{
    memset(c, 0, sizeof(*c));
    snprintf(c->id, sizeof(c->id), "%s", id);
    snprintf(c->name, sizeof(c->name), "%s", name);
    snprintf(c->input_json, sizeof(c->input_json), "%s", input);
}

static void set_result(AiToolResult *r, const char *id, const char *note,
                       const char *content, size_t omitted)
{
    memset(r, 0, sizeof(*r));
    snprintf(r->tool_use_id, sizeof(r->tool_use_id), "%s", id);
    snprintf(r->tool_note, sizeof(r->tool_note), "%s", note);
    if (content) {
        r->content = strdup(content);
        r->content_len = strlen(content);
    }
    r->omitted_bytes = omitted;
}

static void free_results(AiToolResult *r, int n)
{
    for (int i = 0; i < n; i++) free(r[i].content);
}

/* Add an assistant tool turn and its results turn; returns the turn's index. */
static int add_tool_round(AiConversation *conv, const char *text,
                          const AiToolCall *calls, AiToolResult *res, int n)
{
    agentic_add_assistant_tool_msg(conv, text, calls, n);
    int idx = conv->msg_count - 1;
    if (res) agentic_add_tool_results(conv, conv->messages[idx].tool_calls, res, n);
    return idx;
}

int test_rebuild_replay_plain_turns(void) {
    TEST_BEGIN();
    AiConversation conv;
    conv_start(&conv);
    ai_conv_add(&conv, AI_ROLE_USER, "hello");
    ai_conv_add(&conv, AI_ROLE_ASSISTANT, "hi there");
    ai_conv_add(&conv, AI_ROLE_USER, "bye");
    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, NULL, NULL);
    char out[512];
    dump(&list, out, sizeof(out));
    ASSERT_STR_EQ(out, "U:hello\nA:hi there\nU:bye\n");
    chat_msg_list_clear(&list);
    ai_conv_reset(&conv);
    TEST_END();
}

/* A Nutshell continue note (a USER message marked nutshell_note) draws no row:
 * live adds none either. An ordinary user message does. */
int test_chat_rebuild_skips_nutshell_note_rows(void) {
    TEST_BEGIN();
    AiConversation conv;
    conv_start(&conv);
    ai_conv_add(&conv, AI_ROLE_USER, "U1");
    ai_conv_add(&conv, AI_ROLE_ASSISTANT, "A1");
    ai_conv_add(&conv, AI_ROLE_USER, "continue");
    conv.messages[conv.msg_count - 1].nutshell_note = 1;
    ai_conv_add(&conv, AI_ROLE_ASSISTANT, "A2");
    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, NULL, NULL);
    char out[256];
    dump(&list, out, sizeof(out));
    ASSERT_STR_EQ(out, "U:U1\nA:A1\nA:A2\n");
    ASSERT_TRUE(strstr(out, "continue") == NULL);
    chat_msg_list_clear(&list);
    ai_conv_reset(&conv);
    TEST_END();
}

int test_rebuild_replay_thinking_and_empty_reply(void) {
    TEST_BEGIN();
    AiConversation conv;
    conv_start(&conv);
    ai_conv_add(&conv, AI_ROLE_USER, "q");
    ai_conv_add(&conv, AI_ROLE_ASSISTANT, "answer");
    char *thinking[8];
    memset(thinking, 0, sizeof(thinking));
    char why[] = "because";
    thinking[2] = why;
    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, thinking, 8, NULL, NULL);
    ASSERT_EQ(list.count, 2);
    ASSERT_EQ(list.tail->type, CHAT_ITEM_AI_TEXT);
    ASSERT_STR_EQ(list.tail->u.ai.thinking_text, "because");
    ASSERT_EQ(list.tail->u.ai.thinking_complete, 1);
    ASSERT_EQ(list.tail->u.ai.thinking_mode, THINK_MODE_COLLAPSED);
    chat_msg_list_clear(&list);
    ai_conv_reset(&conv);
    TEST_END();
}

int test_rebuild_replay_web_rounds_interleave_call_and_result(void) {
    TEST_BEGIN();
    AiConversation conv;
    conv_start(&conv);
    ai_conv_add(&conv, AI_ROLE_USER, "look it up");
    AiToolCall calls[2];
    set_call(&calls[0], "t1", "web_search", "{\"query\":\"q\"}");
    set_call(&calls[1], "t2", "web_fetch", "{\"url\":\"https://example.com/a\"}");
    AiToolResult res[2];
    set_result(&res[0], "t1", "", "three hits", 0);
    set_result(&res[1], "t2", "fetched", "page text", 0);
    add_tool_round(&conv, "", calls, res, 2);
    ai_conv_add(&conv, AI_ROLE_ASSISTANT, "done");
    free_results(res, 2);

    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, NULL, NULL);
    char out[1024];
    dump(&list, out, sizeof(out));
    ASSERT_STR_EQ(out,
        "U:look it up\n"
        "C:using tool: web_search\n"
        "R:three hits\n"
        "C:using tool: web_fetch - https://example.com/a\n"
        "S:fetched\n"
        "R:page text\n"
        "A:done\n");
    chat_msg_list_clear(&list);
    ai_conv_reset(&conv);
    TEST_END();
}

int test_rebuild_replay_results_matched_by_id_not_position(void) {
    TEST_BEGIN();
    AiConversation conv;
    conv_start(&conv);
    ai_conv_add(&conv, AI_ROLE_USER, "q");
    AiToolCall calls[2];
    set_call(&calls[0], "t1", "web_search", "{}");
    set_call(&calls[1], "t2", "web_fetch", "{}");
    AiToolResult res[2];
    set_result(&res[0], "t2", "", "second", 0);    /* answers arrive reordered */
    set_result(&res[1], "t1", "", "first", 0);
    add_tool_round(&conv, "", calls, res, 2);
    free_results(res, 2);

    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, NULL, NULL);
    char out[512];
    dump(&list, out, sizeof(out));
    ASSERT_STR_EQ(out,
        "U:q\n"
        "C:using tool: web_search\nR:first\n"
        "C:using tool: web_fetch\nR:second\n");
    chat_msg_list_clear(&list);
    ai_conv_reset(&conv);
    TEST_END();
}

int test_rebuild_replay_runcmd_without_record_shows_row_and_note(void) {
    TEST_BEGIN();
    AiConversation conv;
    conv_start(&conv);
    ai_conv_add(&conv, AI_ROLE_USER, "list files");
    AiToolCall call;
    set_call(&call, "r1", "run_command", "{\"command\":\"ls -la\"}");
    AiToolResult res;
    set_result(&res, "r1", "ran", "total 0\nfile", 0);
    add_tool_round(&conv, "", &call, &res, 1);
    free_results(&res, 1);

    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, NULL, NULL);
    char out[512];
    dump(&list, out, sizeof(out));
    /* The row, its note, and no preview of the output. */
    ASSERT_STR_EQ(out, "U:list files\nC:using tool: run_command - ls -la\nS:ran\n");
    chat_msg_list_clear(&list);
    ai_conv_reset(&conv);
    TEST_END();
}

/* A record of one run_command reply's batch, keyed to message `idx`. */
static void record_batch(CmdRunLog *log, const AiConversation *conv, int idx,
                         const char *cmd, int status)
{
    CmdBatchSet set;
    cmd_batch_set_init(&set);
    CmdBatch *b = cmd_batch_add(&set, NULL, NULL);
    chat_approval_add(&b->q, cmd, CMD_PLATFORM_LINUX);
    b->q.entries[0].status = (ApprovalStatus)status;
    b->reply_msg = idx;
    const AiMessage *m = &conv->messages[idx];
    cmd_run_log_record(log, b,
        cmd_run_log_reply_hash(ai_msg_content(m), m->content_len,
                               m->tool_calls, m->n_tool_calls), 0);
    cmd_batch_set_free(&set);
}

/* A reply whose recorded batch was keyed -1 (reply_msg unknown) is matched by
 * its reply hash. */
static void record_unkeyed(CmdRunLog *log, uint32_t hash, const char *cmd)
{
    CmdBatchSet set;
    cmd_batch_set_init(&set);
    CmdBatch *b = cmd_batch_add(&set, NULL, NULL);
    chat_approval_add(&b->q, cmd, CMD_PLATFORM_LINUX);
    b->q.entries[0].status = APPROVE_COMPLETED;
    b->reply_msg = -1;
    cmd_run_log_record(log, b, hash, 0);
    cmd_batch_set_free(&set);
}

int test_chat_rebuild_settled_rows_from_run_log(void) {
    TEST_BEGIN();
    AiConversation conv;
    conv_start(&conv);
    ai_conv_add(&conv, AI_ROLE_USER, "q");
    ai_conv_add(&conv, AI_ROLE_ASSISTANT, "Checking. [EXEC]ls[/EXEC]");
    ai_conv_add(&conv, AI_ROLE_USER, "done");
    conv.messages[conv.msg_count - 1].nutshell_note = 1;
    CmdRunLog log;
    cmd_run_log_init(&log);
    record_batch(&log, &conv, 2, "ls", APPROVE_COMPLETED);
    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, &log, NULL);
    char out[256];
    dump(&list, out, sizeof(out));
    ASSERT_STR_EQ(out, "U:q\nA:Checking. \nK:ls\n");
    const ChatMsgItem *k = list.head->next->next;
    ASSERT_EQ(k->type, CHAT_ITEM_COMMAND);
    ASSERT_EQ(k->u.cmd.settled, 1);
    ASSERT_EQ(k->u.cmd.batch, -1);
    chat_msg_list_clear(&list);
    cmd_run_log_free(&log);
    ai_conv_reset(&conv);
    TEST_END();
}

int test_chat_rebuild_record_without_reply_msg_matches_hash(void) {
    TEST_BEGIN();
    AiConversation conv;
    conv_start(&conv);
    ai_conv_add(&conv, AI_ROLE_USER, "q");
    ai_conv_add(&conv, AI_ROLE_ASSISTANT, "Checking. [EXEC]ls[/EXEC]");
    const AiMessage *m = &conv.messages[2];
    CmdRunLog log;
    cmd_run_log_init(&log);
    record_unkeyed(&log, cmd_run_log_reply_hash(ai_msg_content(m), m->content_len,
                                                NULL, 0), "ls");
    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, &log, NULL);
    char out[256];
    dump(&list, out, sizeof(out));
    /* the settled row after the text before the marker; no inline [EXEC] */
    ASSERT_STR_EQ(out, "U:q\nA:Checking. \nK:ls\n");
    ASSERT_TRUE(strstr(out, "[EXEC]") == NULL);
    chat_msg_list_clear(&list);
    cmd_run_log_free(&log);
    ai_conv_reset(&conv);
    TEST_END();
}

/* Two identical replies, two unkeyed records: the newest record takes the
 * newest reply, and no turn is claimed twice. */
int test_chat_rebuild_unkeyed_records_take_distinct_turns(void) {
    TEST_BEGIN();
    AiConversation conv;
    conv_start(&conv);
    ai_conv_add(&conv, AI_ROLE_USER, "q");
    ai_conv_add(&conv, AI_ROLE_ASSISTANT, "Run [EXEC]ls[/EXEC]");
    ai_conv_add(&conv, AI_ROLE_USER, "again");
    ai_conv_add(&conv, AI_ROLE_ASSISTANT, "Run [EXEC]ls[/EXEC]");
    const AiMessage *m = &conv.messages[2];
    const uint32_t h = cmd_run_log_reply_hash(ai_msg_content(m), m->content_len, NULL, 0);
    CmdRunLog log;
    cmd_run_log_init(&log);
    record_unkeyed(&log, h, "ls");
    record_unkeyed(&log, h, "ls");
    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, &log, NULL);
    char out[256];
    dump(&list, out, sizeof(out));
    ASSERT_STR_EQ(out, "U:q\nA:Run \nK:ls\nU:again\nA:Run \nK:ls\n");
    chat_msg_list_clear(&list);
    cmd_run_log_free(&log);
    ai_conv_reset(&conv);
    TEST_END();
}

/* 40 recorded batches (spec: the log grows like the conversation), each
 * unkeyed and each reply distinct: every one draws its settled row at
 * rebuild, none as inline [EXEC] text. */
int test_chat_rebuild_40_records_each_matched(void) {
    TEST_BEGIN();
    AiConversation conv;
    conv_start(&conv);
    CmdRunLog log;
    cmd_run_log_init(&log);
    for (int i = 0; i < 40; i++) {
        char q[32], a[64], cmd[32];
        snprintf(q, sizeof(q), "q%d", i);
        snprintf(a, sizeof(a), "Run %d [EXEC]cmd%d[/EXEC]", i, i);
        snprintf(cmd, sizeof(cmd), "cmd%d", i);
        ai_conv_add(&conv, AI_ROLE_USER, q);
        ai_conv_add(&conv, AI_ROLE_ASSISTANT, a);
        const AiMessage *m = &conv.messages[conv.msg_count - 1];
        record_unkeyed(&log, cmd_run_log_reply_hash(ai_msg_content(m),
                                                    m->content_len, NULL, 0), cmd);
    }
    ASSERT_EQ(log.count, 40);
    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, &log, NULL);
    int rows = 0, ai_rows = 0;
    for (const ChatMsgItem *it = list.head; it; it = it->next) {
        if (it->type == CHAT_ITEM_COMMAND) {
            char want[32];
            snprintf(want, sizeof(want), "cmd%d", rows);
            ASSERT_STR_EQ(it->u.cmd.command, want);
            rows++;
        }
        if (it->type == CHAT_ITEM_AI_TEXT) {
            ASSERT_TRUE(strstr(it->text, "[EXEC]") == NULL);
            ai_rows++;
        }
    }
    ASSERT_EQ(rows, 40);
    ASSERT_EQ(ai_rows, 40);
    chat_msg_list_clear(&list);
    cmd_run_log_free(&log);
    ai_conv_reset(&conv);
    TEST_END();
}

int test_rebuild_replay_runcmd_with_record_is_shown_once(void) {
    TEST_BEGIN();
    AiConversation conv;
    conv_start(&conv);
    ai_conv_add(&conv, AI_ROLE_USER, "list files");
    AiToolCall call;
    set_call(&call, "r1", "run_command", "{\"command\":\"ls -la\"}");
    AiToolResult res;
    set_result(&res, "r1", "ran", "total 0", 0);
    int idx = add_tool_round(&conv, "", &call, &res, 1);
    free_results(&res, 1);
    ai_conv_add(&conv, AI_ROLE_ASSISTANT, "there they are");

    CmdRunLog log;
    cmd_run_log_init(&log);
    record_batch(&log, &conv, idx, "ls -la", APPROVE_COMPLETED);
    ASSERT_EQ(log.count, 1);

    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, &log, NULL);
    char out[512];
    dump(&list, out, sizeof(out));
    /* Only the replayed command row: no "using tool" row, no note, no
     * preview. */
    ASSERT_STR_EQ(out, "U:list files\nK:ls -la\nA:there they are\n");
    ASSERT_EQ(list.head->next->u.cmd.settled, 1);
    ASSERT_EQ(list.head->next->u.cmd.batch, -1);
    chat_msg_list_clear(&list);
    cmd_run_log_free(&log);
    ai_conv_reset(&conv);
    TEST_END();
}

int test_rebuild_replay_stale_record_does_not_hide_the_call(void) {
    TEST_BEGIN();
    AiConversation conv;
    conv_start(&conv);
    ai_conv_add(&conv, AI_ROLE_USER, "list files");
    AiToolCall call;
    set_call(&call, "r1", "run_command", "{\"command\":\"ls -la\"}");
    AiToolResult res;
    set_result(&res, "r1", "ran", NULL, 0);
    int idx = add_tool_round(&conv, "", &call, &res, 1);
    free_results(&res, 1);

    /* A record keyed to the same index by a reply whose call had another id
     * (Retry popped it, a new reply landed here): it must not match. */
    AiToolCall old;
    set_call(&old, "OLD", "run_command", "{\"command\":\"ls -la\"}");
    CmdRunLog log;
    cmd_run_log_init(&log);
    CmdBatchSet set;
    cmd_batch_set_init(&set);
    CmdBatch *b = cmd_batch_add(&set, NULL, NULL);
    chat_approval_add(&b->q, "ls -la", CMD_PLATFORM_LINUX);
    b->q.entries[0].status = APPROVE_COMPLETED;
    b->reply_msg = idx;
    cmd_run_log_record(&log, b, cmd_run_log_reply_hash("", 0, &old, 1), 0);
    cmd_batch_set_free(&set);
    ASSERT_EQ(log.count, 1);

    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, &log, NULL);
    char out[512];
    dump(&list, out, sizeof(out));
    ASSERT_STR_EQ(out, "U:list files\nC:using tool: run_command - ls -la\nS:ran\n");
    chat_msg_list_clear(&list);
    cmd_run_log_free(&log);
    ai_conv_reset(&conv);
    TEST_END();
}

int test_rebuild_replay_runcmd_with_live_batch_is_shown_once(void) {
    TEST_BEGIN();
    AiConversation conv;
    conv_start(&conv);
    ai_conv_add(&conv, AI_ROLE_USER, "run it");
    AiToolCall call;
    set_call(&call, "r1", "run_command", "{\"command\":\"uptime\"}");
    int idx = add_tool_round(&conv, "", &call, NULL, 1);   /* waiting on its card */

    CmdBatchSet set;
    cmd_batch_set_init(&set);
    CmdBatch *b = cmd_batch_add(&set, NULL, NULL);
    chat_approval_add(&b->q, "uptime", CMD_PLATFORM_LINUX);
    b->q.entries[0].status = APPROVE_PENDING;
    const AiMessage *m = &conv.messages[idx];
    b->reply_msg = idx;
    b->reply_hash = cmd_run_log_reply_hash(ai_msg_content(m), m->content_len,
                                           m->tool_calls, m->n_tool_calls);

    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, NULL, &set);
    char out[512];
    dump(&list, out, sizeof(out));
    ASSERT_STR_EQ(out, "U:run it\nK:uptime\n");   /* the card, once, last */
    ASSERT_EQ(list.tail->u.cmd.batch, b->id);
    chat_msg_list_clear(&list);
    cmd_batch_set_free(&set);
    ai_conv_reset(&conv);
    TEST_END();
}

int test_rebuild_replay_live_batch_of_another_reply_keeps_the_row(void) {
    TEST_BEGIN();
    AiConversation conv;
    conv_start(&conv);
    ai_conv_add(&conv, AI_ROLE_USER, "run it");
    AiToolCall call;
    set_call(&call, "r1", "run_command", "{\"command\":\"uptime\"}");
    add_tool_round(&conv, "", &call, NULL, 1);

    CmdBatchSet set;
    cmd_batch_set_init(&set);
    CmdBatch *b = cmd_batch_add(&set, NULL, NULL);
    chat_approval_add(&b->q, "df", CMD_PLATFORM_LINUX);
    b->reply_msg = 2;                 /* the right index, a different reply */
    b->reply_hash = 12345u;
    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, NULL, &set);
    char out[512];
    dump(&list, out, sizeof(out));
    ASSERT_STR_EQ(out, "U:run it\nC:using tool: run_command - uptime\nK:df\n");
    chat_msg_list_clear(&list);
    cmd_batch_set_free(&set);
    ai_conv_reset(&conv);
    TEST_END();
}

int test_rebuild_replay_status_record_follows_the_reply(void) {
    TEST_BEGIN();
    AiConversation conv;
    conv_start(&conv);
    ai_conv_add(&conv, AI_ROLE_USER, "go");
    AiToolCall call;
    set_call(&call, "r1", "run_command", "{\"command\":\"ls\"}");
    AiToolResult res;
    set_result(&res, "r1", "not run (the batch finished without it)", NULL, 0);
    int idx = add_tool_round(&conv, "", &call, &res, 1);
    free_results(&res, 1);
    const AiMessage *m = &conv.messages[idx];

    CmdRunLog log;
    cmd_run_log_init(&log);
    const char *texts[1] = { "[reply too large: results reduced]" };
    ASSERT_EQ(cmd_run_log_record_status(&log, idx,
        cmd_run_log_reply_hash(ai_msg_content(m), m->content_len, m->tool_calls,
                               m->n_tool_calls), texts, 1, 0), 0);

    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, &log, NULL);
    char out[512];
    dump(&list, out, sizeof(out));
    /* A status-only record shows no command, so the call keeps its row; the
     * status row comes after the results, as live. */
    ASSERT_STR_EQ(out,
        "U:go\n"
        "C:using tool: run_command - ls\n"
        "S:not run (the batch finished without it)\n"
        "S:[reply too large: results reduced]\n");
    chat_msg_list_clear(&list);
    cmd_run_log_free(&log);
    ai_conv_reset(&conv);
    TEST_END();
}

int test_rebuild_replay_invalid_call_in_a_covered_reply_keeps_row_and_note(void) {
    TEST_BEGIN();
    AiConversation conv;
    conv_start(&conv);
    ai_conv_add(&conv, AI_ROLE_USER, "go");
    AiToolCall calls[2];
    set_call(&calls[0], "r1", "run_command", "{\"command\":\"ls\"}");
    set_call(&calls[1], "r2", "run_command", "{}");
    AiToolResult res[2];
    set_result(&res[0], "r1", "ran", "a", 0);
    set_result(&res[1], "r2", "run_command needs a \"command\" string", NULL, 0);
    int idx = add_tool_round(&conv, "", calls, res, 2);
    free_results(res, 2);
    CmdRunLog log;
    cmd_run_log_init(&log);
    record_batch(&log, &conv, idx, "ls", APPROVE_COMPLETED);

    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, &log, NULL);
    char out[512];
    dump(&list, out, sizeof(out));
    ASSERT_STR_EQ(out,
        "U:go\n"
        "C:using tool: run_command\n"
        "S:run_command needs a \"command\" string\n"
        "K:ls\n");
    chat_msg_list_clear(&list);
    cmd_run_log_free(&log);
    ai_conv_reset(&conv);
    TEST_END();
}

int test_rebuild_replay_exec_text_in_a_tool_round_is_split(void) {
    TEST_BEGIN();
    AiConversation conv;
    conv_start(&conv);
    ai_conv_add(&conv, AI_ROLE_USER, "check");
    /* A hidden tab's reply: text with an [EXEC] marker in a round that also
     * made a web tool call; its batch ended and was recorded. */
    AiToolCall call;
    set_call(&call, "t1", "web_search", "{}");
    AiToolResult res;
    set_result(&res, "t1", "", "hits", 0);
    int idx = add_tool_round(&conv,
        "Checking.\n[EXEC]uname -a[/EXEC]\nthen more text", &call, &res, 1);
    free_results(&res, 1);
    CmdRunLog log;
    cmd_run_log_init(&log);
    record_batch(&log, &conv, idx, "uname -a", APPROVE_COMPLETED);

    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, &log, NULL);
    char out[512];
    dump(&list, out, sizeof(out));
    ASSERT_STR_EQ(out,
        "U:check\n"
        "C:using tool: web_search\n"
        "R:hits\n"
        "A:Checking.\n\n"
        "K:uname -a\n");
    chat_msg_list_clear(&list);
    cmd_run_log_free(&log);
    ai_conv_reset(&conv);
    TEST_END();
}

int test_rebuild_replay_exec_text_with_live_card_is_split(void) {
    TEST_BEGIN();
    AiConversation conv;
    conv_start(&conv);
    ai_conv_add(&conv, AI_ROLE_USER, "check");
    ai_conv_add(&conv, AI_ROLE_ASSISTANT, "Running.\n[EXEC]df -h[/EXEC]");
    CmdBatchSet set;
    cmd_batch_set_init(&set);
    CmdBatch *b = cmd_batch_add(&set, NULL, NULL);
    chat_approval_add(&b->q, "df -h", CMD_PLATFORM_LINUX);
    b->q.entries[0].status = APPROVE_PENDING;
    b->reply_msg = 2;
    b->reply_hash = cmd_run_log_turn_hash("Running.\n[EXEC]df -h[/EXEC]",
                                          strlen("Running.\n[EXEC]df -h[/EXEC]"));
    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, NULL, &set);
    char out[512];
    dump(&list, out, sizeof(out));
    ASSERT_STR_EQ(out, "U:check\nA:Running.\n\nK:df -h\n");
    chat_msg_list_clear(&list);
    cmd_batch_set_free(&set);
    ai_conv_reset(&conv);
    TEST_END();
}

int test_rebuild_replay_plain_reply_text_is_kept_whole_with_a_record(void) {
    TEST_BEGIN();
    AiConversation conv;
    conv_start(&conv);
    ai_conv_add(&conv, AI_ROLE_USER, "q");
    AiToolCall call;
    set_call(&call, "r1", "run_command", "{\"command\":\"ls\"}");
    int idx = add_tool_round(&conv, "I will list them.", &call, NULL, 1);
    CmdRunLog log;
    cmd_run_log_init(&log);
    record_batch(&log, &conv, idx, "ls", APPROVE_COMPLETED);
    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, &log, NULL);
    char out[512];
    dump(&list, out, sizeof(out));
    ASSERT_STR_EQ(out, "U:q\nA:I will list them.\nK:ls\n");
    chat_msg_list_clear(&list);
    cmd_run_log_free(&log);
    ai_conv_reset(&conv);
    TEST_END();
}

int test_rebuild_replay_partless_tool_turn(void) {
    TEST_BEGIN();
    AiConversation conv;
    conv_start(&conv);
    ai_conv_add(&conv, AI_ROLE_USER, "q");
    AiToolCall call;
    set_call(&call, "t1", "web_fetch", "{\"url\":\"https://example.com/\"}");
    agentic_add_assistant_tool_msg(&conv, "", &call, 1);
    /* The older shape: one answer in the message's own fields. */
    ai_conv_add(&conv, AI_ROLE_TOOL, "old style output");
    AiMessage *t = &conv.messages[conv.msg_count - 1];
    snprintf(t->tool_call_id, sizeof(t->tool_call_id), "t1");
    snprintf(t->tool_name, sizeof(t->tool_name), "web_fetch");
    snprintf(t->tool_note, sizeof(t->tool_note), "fetched");

    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, NULL, NULL);
    char out[512];
    dump(&list, out, sizeof(out));
    ASSERT_STR_EQ(out,
        "U:q\n"
        "C:using tool: web_fetch - https://example.com/\n"
        "S:fetched\n"
        "R:old style output\n");
    chat_msg_list_clear(&list);
    ai_conv_reset(&conv);
    TEST_END();
}

int test_rebuild_replay_orphan_tool_turn_and_empty_part(void) {
    TEST_BEGIN();
    AiConversation conv;
    conv_start(&conv);
    ai_conv_add(&conv, AI_ROLE_USER, "q");
    /* A results turn with no assistant turn above it: its parts still draw. */
    AiToolCall call;
    set_call(&call, "t9", "web_search", "{}");
    AiToolResult res;
    set_result(&res, "t9", "no key set", NULL, 0);
    agentic_add_assistant_tool_msg(&conv, "", &call, 1);
    agentic_add_tool_results(&conv, conv.messages[2].tool_calls, &res, 1);
    free_results(&res, 1);
    /* Remove the assistant turn: the results turn moves down to its place. */
    AiMessage keep = conv.messages[3];
    ai_msg_free(&conv.messages[2]);
    conv.messages[2] = keep;
    conv.msg_count = 3;
    memset(&conv.messages[3], 0, sizeof(conv.messages[3]));

    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, NULL, NULL);
    char out[512];
    dump(&list, out, sizeof(out));
    ASSERT_STR_EQ(out, "U:q\nS:no key set\n");
    chat_msg_list_clear(&list);
    ai_conv_reset(&conv);
    TEST_END();
}

int test_rebuild_replay_live_cards_come_last_in_order(void) {
    TEST_BEGIN();
    AiConversation conv;
    conv_start(&conv);
    ai_conv_add(&conv, AI_ROLE_USER, "q");
    CmdBatchSet set;
    cmd_batch_set_init(&set);
    CmdBatch *b1 = cmd_batch_add(&set, NULL, NULL);
    chat_approval_add(&b1->q, "one", CMD_PLATFORM_LINUX);
    CmdBatch *b2 = cmd_batch_add(&set, NULL, NULL);
    chat_approval_add(&b2->q, "two", CMD_PLATFORM_LINUX);
    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, NULL, &set);
    char out[512];
    dump(&list, out, sizeof(out));
    ASSERT_STR_EQ(out, "U:q\nK:one\nK:two\n");
    ASSERT_EQ(list.tail->u.cmd.batch, b2->id);
    chat_msg_list_clear(&list);
    cmd_batch_set_free(&set);
    ai_conv_reset(&conv);

    /* An empty conversation and NULL arguments change nothing. */
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, NULL, NULL, 0, NULL, NULL);
    chat_rebuild_replay(NULL, &conv, NULL, 0, NULL, NULL);
    ASSERT_EQ(list.count, 0);
    TEST_END();
}

/* The --ui-demo=tool state replays with the rows of a real cut. */
int test_rebuild_replay_demo_tool_state_shows_the_cut(void) {
    TEST_BEGIN();
    AiConversation conv;
    ApprovalQueue approval, approval2;
    ai_conv_init(&conv, "m");
    ASSERT_EQ(ui_demo_build("tool", &conv, &approval, &approval2, NULL, 0), 0);
    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, NULL, NULL);
    char out[2048];
    dump(&list, out, sizeof(out));
    ASSERT_TRUE(strstr(out, "C:using tool: web_search\n"
                            "S:[truncated by nutshell at 65536 bytes]\n"
                            "S:[web_search output truncated at 64 KiB]\n"
                            "R:Rate limit dashboard") == out + strlen("U:Why are we hitting API rate limits again? Look it up.\n"));
    chat_msg_list_clear(&list);
    ai_conv_reset(&conv);
    TEST_END();
}

/* Production keys a hidden-tab reply's record to the FINAL turn; the earlier
 * web tool rounds are turns of their own, and their text, marker included,
 * must be split too so the command is drawn once. */
int test_rebuild_replay_record_on_final_turn_splits_earlier_rounds(void) {
    TEST_BEGIN();
    AiConversation conv;
    conv_start(&conv);
    ai_conv_add(&conv, AI_ROLE_USER, "check");
    AiToolCall call;
    set_call(&call, "t1", "web_search", "{}");
    AiToolResult res;
    set_result(&res, "t1", "", "hits", 0);
    add_tool_round(&conv, "Checking.\n[EXEC]uname -a[/EXEC]\nmore", &call, &res, 1);
    free_results(&res, 1);
    ai_conv_add(&conv, AI_ROLE_ASSISTANT, "Done.");
    const int final_idx = conv.msg_count - 1;
    CmdRunLog log;
    cmd_run_log_init(&log);
    record_batch(&log, &conv, final_idx, "uname -a", APPROVE_COMPLETED);
    ASSERT_EQ(log.count, 1);

    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, &log, NULL);
    char out[512];
    dump(&list, out, sizeof(out));
    ASSERT_STR_EQ(out,
        "U:check\n"
        "C:using tool: web_search\n"
        "R:hits\n"
        "A:Checking.\n\n"
        "A:Done.\n"
        "K:uname -a\n");
    chat_msg_list_clear(&list);
    cmd_run_log_free(&log);

    /* The same with the card still up (a live batch keyed to the final turn). */
    CmdBatchSet set;
    cmd_batch_set_init(&set);
    CmdBatch *b = cmd_batch_add(&set, NULL, NULL);
    chat_approval_add(&b->q, "uname -a", CMD_PLATFORM_LINUX);
    b->q.entries[0].status = APPROVE_PENDING;
    b->reply_msg = final_idx;
    b->reply_hash = cmd_run_log_turn_hash("Done.", 5);
    chat_rebuild_replay(&list, &conv, NULL, 0, NULL, &set);
    dump(&list, out, sizeof(out));
    ASSERT_STR_EQ(out,
        "U:check\nC:using tool: web_search\nR:hits\nA:Checking.\n\nA:Done.\nK:uname -a\n");
    chat_msg_list_clear(&list);
    cmd_batch_set_free(&set);

    /* Without a record or batch nothing is split. */
    chat_rebuild_replay(&list, &conv, NULL, 0, NULL, NULL);
    dump(&list, out, sizeof(out));
    ASSERT_TRUE(strstr(out, "[EXEC]uname -a[/EXEC]") != NULL);
    chat_msg_list_clear(&list);
    ai_conv_reset(&conv);
    TEST_END();
}

/* The earlier-round rule stops at the user's turn: an older reply's rounds
 * are not touched by a later reply's record. */
int test_rebuild_replay_earlier_round_split_stops_at_user_turn(void) {
    TEST_BEGIN();
    AiConversation conv;
    conv_start(&conv);
    ai_conv_add(&conv, AI_ROLE_USER, "one");
    AiToolCall call;
    set_call(&call, "t1", "web_search", "{}");
    AiToolResult res;
    set_result(&res, "t1", "", "hits", 0);
    add_tool_round(&conv, "old [EXEC]ls[/EXEC] text", &call, &res, 1);
    free_results(&res, 1);
    ai_conv_add(&conv, AI_ROLE_ASSISTANT, "first answer");
    ai_conv_add(&conv, AI_ROLE_USER, "two");
    ai_conv_add(&conv, AI_ROLE_ASSISTANT, "second answer");
    CmdRunLog log;
    cmd_run_log_init(&log);
    record_batch(&log, &conv, conv.msg_count - 1, "pwd", APPROVE_COMPLETED);
    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, &log, NULL);
    char out[512];
    dump(&list, out, sizeof(out));
    ASSERT_TRUE(strstr(out, "A:old [EXEC]ls[/EXEC] text\n") != NULL);
    chat_msg_list_clear(&list);
    cmd_run_log_free(&log);
    ai_conv_reset(&conv);
    TEST_END();
}

/* A long URL is cut where the live row cuts it. */
int test_rebuild_call_text_web_fetch_url_cut_like_live(void) {
    TEST_BEGIN();
    AiToolCall c;
    memset(&c, 0, sizeof(c));
    snprintf(c.name, sizeof(c.name), "web_fetch");
    char url[400] = "https://example.com/";
    size_t n = strlen(url);
    memset(url + n, 'a', 300);
    url[n + 300] = '\0';
    snprintf(c.input_json, sizeof(c.input_json), "{\"url\":\"%s\"}", url);
    char out[512];
    chat_rebuild_call_text(&c, out, sizeof(out));
    /* "using tool: web_fetch - " is 24 bytes; the URL keeps at most 159 of
     * them, as the live row does (the display form may be shorter still). */
    ASSERT_TRUE(strlen(out) > 24);
    ASSERT_TRUE(strlen(out) <= 24 + 159);
    TEST_END();
}

/* ---- H3: a reply answered without a card, and a card's calls it did not show ---- */

static uint32_t reply_hash_of(const AiConversation *conv, int idx)
{
    const AiMessage *m = &conv->messages[idx];
    return cmd_run_log_reply_hash(ai_msg_content(m), m->content_len,
                                  m->tool_calls, m->n_tool_calls);
}

/* A run_command reply with one INVALID call and an [EXEC] marker in its text,
 * answered without a card (NO_SLOT). Live it shows the text up to the marker,
 * the status row, and "quoted, not run: ls"; after a tab switch the rebuild
 * shows the same rows, and no "using tool" row for the call. */
int test_rebuild_replay_no_card_reply_shows_the_live_rows(void) {
    TEST_BEGIN();
    AiConversation conv;
    conv_start(&conv);
    ai_conv_add(&conv, AI_ROLE_USER, "go");
    AiToolCall call;
    set_call(&call, "r1", "run_command", "{}");
    AiToolResult res;
    set_result(&res, "r1", "run_command needs a \"command\" string", NULL, 0);
    int idx = add_tool_round(&conv, "Try: [EXEC]ls[/EXEC] then more", &call, &res, 1);
    free_results(&res, 1);

    CmdRunLog log;
    cmd_run_log_init(&log);
    const uint32_t h = reply_hash_of(&conv, idx);
    const char *status[1] = {
        "[no command in this reply could run: 1 refused; type a message to carry on]" };
    ASSERT_EQ(cmd_run_log_record_status(&log, idx, h, status, 1, 1), 0);
    const char *quoted[1] = { "ls" };
    ASSERT_EQ(cmd_run_log_record_quoted(&log, idx, h, quoted, 1), 0);

    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, &log, NULL);
    char out[1024];
    dump(&list, out, sizeof(out));
    ASSERT_STR_EQ(out,
        "U:go\n"
        "A:Try: \n"
        "S:[no command in this reply could run: 1 refused; type a message to carry on]\n"
        "S:quoted, not run: ls\n");
    chat_msg_list_clear(&list);
    cmd_run_log_free(&log);
    ai_conv_reset(&conv);
    TEST_END();
}

/* A reply with markers and no run_command call at all (a plain reply in a
 * run_command chat): only the quoted record is kept, and it splits the text. */
int test_rebuild_replay_quoted_only_reply_is_split_with_its_rows(void) {
    TEST_BEGIN();
    AiConversation conv;
    conv_start(&conv);
    ai_conv_add(&conv, AI_ROLE_USER, "go");
    ai_conv_add(&conv, AI_ROLE_ASSISTANT,
                "Run [EXEC]uptime[/EXEC] and [EXEC]df -h[/EXEC] after");
    CmdRunLog log;
    cmd_run_log_init(&log);
    const char *quoted[2] = { "uptime", "df -h" };
    ASSERT_EQ(cmd_run_log_record_quoted(&log, 2, reply_hash_of(&conv, 2), quoted, 2), 0);
    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, &log, NULL);
    char out[1024];
    dump(&list, out, sizeof(out));
    ASSERT_STR_EQ(out,
        "U:go\n"
        "A:Run \n"
        "S:quoted, not run: uptime\n"
        "S:quoted, not run: df -h\n");
    chat_msg_list_clear(&list);
    cmd_run_log_free(&log);
    ai_conv_reset(&conv);
    TEST_END();
}

/* A quoted record of another reply at the same index shows nothing. */
int test_rebuild_replay_quoted_record_of_another_reply_is_skipped(void) {
    TEST_BEGIN();
    AiConversation conv;
    conv_start(&conv);
    ai_conv_add(&conv, AI_ROLE_USER, "go");
    ai_conv_add(&conv, AI_ROLE_ASSISTANT, "plain answer");
    CmdRunLog log;
    cmd_run_log_init(&log);
    const char *quoted[1] = { "ls" };
    ASSERT_EQ(cmd_run_log_record_quoted(&log, 2, 12345u, quoted, 1), 0);
    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, &log, NULL);
    char out[256];
    dump(&list, out, sizeof(out));
    ASSERT_STR_EQ(out, "U:go\nA:plain answer\n");
    chat_msg_list_clear(&list);
    cmd_run_log_free(&log);
    ai_conv_reset(&conv);
    TEST_END();
}

/* A reply of calls in a batch: queue them, leave `refuse_at` unqueued, keep
 * the planner's state on the batch. */
static CmdBatch *runcmd_card(CmdBatchSet *set, AiConversation *conv,
                             int n_calls, int refuse_at, int *idx_out)
{
    AiToolCall *calls = calloc((size_t)n_calls, sizeof(*calls));
    AiToolResult *res = calloc((size_t)n_calls, sizeof(*res));
    for (int i = 0; i < n_calls; i++) {
        char id[16], in[64];
        snprintf(id, sizeof(id), "c%d", i);
        snprintf(in, sizeof(in), "{\"command\":\"cmd%d\"}", i);
        set_call(&calls[i], id, "run_command", in);
    }
    *idx_out = add_tool_round(conv, "", calls, NULL, n_calls);
    (void)res;
    RunCmdReply *r = runcmd_plan(calls, n_calls, 1);
    cmd_batch_set_init(set);
    CmdBatch *b = cmd_batch_add(set, NULL, NULL);
    for (int i = 0; i < r->n_calls; i++) {
        RunCmdCall *c = &r->calls[i];
        if (c->kind != RUNCMD_KIND_SLOT || i == refuse_at) continue;
        c->entry = chat_approval_add_session(&b->q, c->command, CMD_PLATFORM_LINUX, 0);
    }
    b->runcmd = r;
    b->reply_msg = *idx_out;
    b->reply_hash = reply_hash_of(conv, *idx_out);
    free(calls);
    free(res);
    return b;
}

/* (b) The 17th call of a reply with a card is OVER_CAP: it is on no card
 * line, and the rebuild shows its row after the card's rows (live batch). */
int test_rebuild_replay_over_cap_call_is_shown_with_the_live_card(void) {
    TEST_BEGIN();
    AiConversation conv;
    conv_start(&conv);
    ai_conv_add(&conv, AI_ROLE_USER, "go");
    CmdBatchSet set;
    int idx;
    CmdBatch *b = runcmd_card(&set, &conv, 17, -1, &idx);
    ASSERT_NOT_NULL(b);
    ASSERT_EQ(b->q.count, 16);

    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, NULL, &set);
    char out[2048];
    dump(&list, out, sizeof(out));
    ASSERT_TRUE(strstr(out, "K:cmd15\n"
        "S:not run (too many commands in one reply; at most 16): cmd16\n") != NULL);
    ASSERT_TRUE(strstr(out, "C:using tool") == NULL);
    ASSERT_EQ(list.count, 1 + 16 + 1);
    ASSERT_EQ(list.tail->type, CHAT_ITEM_STATUS);
    chat_msg_list_clear(&list);
    cmd_batch_set_free(&set);
    ai_conv_reset(&conv);
    TEST_END();
}

/* (b), after the card ended: the record keeps the same row, before the
 * reply's status rows. */
int test_rebuild_replay_over_cap_call_is_shown_with_the_record(void) {
    TEST_BEGIN();
    AiConversation conv;
    conv_start(&conv);
    ai_conv_add(&conv, AI_ROLE_USER, "go");
    CmdBatchSet set;
    int idx;
    CmdBatch *b = runcmd_card(&set, &conv, 17, -1, &idx);
    ASSERT_NOT_NULL(b);
    for (int i = 0; i < b->q.count; i++) b->q.entries[i].status = APPROVE_COMPLETED;
    CmdRunLog log;
    cmd_run_log_init(&log);
    ASSERT_EQ(cmd_run_log_record(&log, b, b->reply_hash, 0), 0);
    const char *status[1] = { "[results reduced]" };
    ASSERT_EQ(cmd_run_log_record_status(&log, idx, b->reply_hash, status, 1, 0), 0);
    cmd_batch_set_free(&set);

    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, &log, NULL);
    char out[2048];
    dump(&list, out, sizeof(out));
    const char *tail = strstr(out, "K:cmd15\n");
    ASSERT_NOT_NULL(tail);
    ASSERT_STR_EQ(tail,
        "K:cmd15\n"
        "S:not run (too many commands in one reply; at most 16): cmd16\n"
        "S:[results reduced]\n");
    ASSERT_TRUE(strstr(out, "C:using tool") == NULL);
    chat_msg_list_clear(&list);
    cmd_run_log_free(&log);
    ai_conv_reset(&conv);
    TEST_END();
}

/* (c) A call the approval queue refused (entry -1), live batch and record. */
int test_rebuild_replay_refused_call_is_shown_with_the_card(void) {
    TEST_BEGIN();
    AiConversation conv;
    conv_start(&conv);
    ai_conv_add(&conv, AI_ROLE_USER, "go");
    CmdBatchSet set;
    int idx;
    CmdBatch *b = runcmd_card(&set, &conv, 3, 1, &idx);   /* call 1 refused */
    ASSERT_NOT_NULL(b);
    ASSERT_EQ(b->q.count, 2);

    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, NULL, &set);
    char out[1024];
    dump(&list, out, sizeof(out));
    ASSERT_STR_EQ(out,
        "U:go\n"
        "K:cmd0\n"
        "K:cmd2\n"
        "S:not run (refused by the approval queue): cmd1\n");
    chat_msg_list_clear(&list);

    for (int i = 0; i < b->q.count; i++) b->q.entries[i].status = APPROVE_COMPLETED;
    CmdRunLog log;
    cmd_run_log_init(&log);
    ASSERT_EQ(cmd_run_log_record(&log, b, b->reply_hash, 0), 0);
    cmd_batch_set_free(&set);
    chat_rebuild_replay(&list, &conv, NULL, 0, &log, NULL);
    dump(&list, out, sizeof(out));
    ASSERT_STR_EQ(out,
        "U:go\n"
        "K:cmd0\n"
        "K:cmd2\n"
        "S:not run (refused by the approval queue): cmd1\n");
    chat_msg_list_clear(&list);
    cmd_run_log_free(&log);
    ai_conv_reset(&conv);
    TEST_END();
}

/* (d) A record made before this change (none of the new fields) rebuilds as
 * it did: the call keeps its row and note, the text is split, the status row
 * follows. */
int test_rebuild_replay_record_without_the_new_fields_rebuilds_as_before(void) {
    TEST_BEGIN();
    AiConversation conv;
    conv_start(&conv);
    ai_conv_add(&conv, AI_ROLE_USER, "go");
    AiToolCall call;
    set_call(&call, "r1", "run_command", "{}");
    AiToolResult res;
    set_result(&res, "r1", "run_command needs a \"command\" string", NULL, 0);
    int idx = add_tool_round(&conv, "Try: [EXEC]ls[/EXEC] then more", &call, &res, 1);
    free_results(&res, 1);

    CmdRunLog log;
    cmd_run_log_init(&log);
    const char *old_rows[1] = { "[old status row]" };
    ASSERT_EQ(cmd_run_log_record_status(&log, idx, reply_hash_of(&conv, idx),
                                        old_rows, 1, 0), 0);

    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, &log, NULL);
    char out[1024];
    dump(&list, out, sizeof(out));
    ASSERT_STR_EQ(out,
        "U:go\n"
        "C:using tool: run_command\n"
        "S:run_command needs a \"command\" string\n"
        "A:Try: \n"
        "S:[old status row]\n");
    chat_msg_list_clear(&list);
    cmd_run_log_free(&log);
    ai_conv_reset(&conv);
    TEST_END();
}

/* ---- stopped replies ---- */

/* Stop before any text: the history turn is the marker alone; the rebuild
 * draws the status row the live Stop shows, never AI text. */
int test_rebuild_replay_stopped_marker_only_is_a_status_row(void) {
    TEST_BEGIN();
    AiConversation conv;
    conv_start(&conv);
    ai_conv_add(&conv, AI_ROLE_USER, "go");
    ASSERT_EQ(ai_conv_add_stopped_reply(&conv, "", 0), 1);
    ai_conv_add(&conv, AI_ROLE_USER, "again");
    ai_conv_add(&conv, AI_ROLE_ASSISTANT, "done");
    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, NULL, NULL);
    char out[512];
    dump(&list, out, sizeof(out));
    ASSERT_STR_EQ(out, "U:go\nS:[cancelled]\nU:again\nA:done\n");
    ASSERT_TRUE(strstr(out, "reply stopped") == NULL);
    chat_msg_list_clear(&list);
    ai_conv_reset(&conv);
    TEST_END();
}

/* Stop after some text: the partial reply is AI text as live, then the same
 * status row. */
int test_rebuild_replay_stopped_partial_is_ai_text(void) {
    TEST_BEGIN();
    AiConversation conv;
    conv_start(&conv);
    ai_conv_add(&conv, AI_ROLE_USER, "go");
    ASSERT_EQ(ai_conv_add_stopped_reply(&conv, "The logs are under /var", 23), 1);
    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, NULL, NULL);
    char out[512];
    dump(&list, out, sizeof(out));
    ASSERT_STR_EQ(out, "U:go\nA:The logs are under /var\nS:[cancelled]\n");
    chat_msg_list_clear(&list);
    ai_conv_reset(&conv);
    TEST_END();
}

/* A finished [EXEC] block in the text of a stopped reply is never turned into
 * a command: the rebuild yields text and a status row and no command item,
 * even with the card of another reply in the log or the set. */
int test_rebuild_replay_stopped_partial_never_yields_a_command(void) {
    TEST_BEGIN();
    static const char *const texts[] = {
        "Checking.\n[EXEC]ls /tmp[/EXEC]\nthen more",
        "Checking.\n[EXEC]ls /tm",          /* unterminated */
        "```\n[EXEC]ls /tmp[/EXEC]",        /* open code fence */
    };
    for (int k = 0; k < 3; k++) {
        AiConversation conv;
        conv_start(&conv);
        ai_conv_add(&conv, AI_ROLE_USER, "go");
        ASSERT_EQ(ai_conv_add_stopped_reply(&conv, texts[k], strlen(texts[k])), 1);
        ChatMsgList list;
        chat_msg_list_init(&list);
        chat_rebuild_replay(&list, &conv, NULL, 0, NULL, NULL);
        int kinds = 0, cmds = 0, ai = 0, st = 0;
        for (const ChatMsgItem *it = list.head; it; it = it->next) {
            kinds++;
            if (it->type == CHAT_ITEM_COMMAND) cmds++;
            if (it->type == CHAT_ITEM_AI_TEXT) {
                ai++;
                ASSERT_STR_EQ(it->text, texts[k]);   /* as the stream showed it */
            }
            if (it->type == CHAT_ITEM_STATUS) st++;
        }
        ASSERT_EQ(cmds, 0);
        ASSERT_EQ(ai, 1);
        ASSERT_EQ(st, 1);
        ASSERT_EQ(kinds, 3);   /* user, text, status */
        chat_msg_list_clear(&list);
        ai_conv_reset(&conv);
    }
    TEST_END();
}

/* A lost reply is drawn with its own status row, not "[cancelled]". */
int test_rebuild_replay_lost_reply_row(void) {
    TEST_BEGIN();
    AiConversation conv;
    conv_start(&conv);
    ai_conv_add(&conv, AI_ROLE_USER, "go");
    ASSERT_EQ(ai_conv_add_ended_reply(&conv, "", 0, AI_REPLY_LOST), 1);
    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, NULL, NULL);
    char out[512];
    dump(&list, out, sizeof(out));
    ASSERT_STR_EQ(out, "U:go\nS:[the AI reply was lost]\n");
    chat_msg_list_clear(&list);
    ai_conv_reset(&conv);
    TEST_END();
}

int test_chat_rebuild_replay_200_messages(void)
{
    TEST_BEGIN();
    AiConversation conv;
    conv_start(&conv);
    char *thinking[200];
    memset(thinking, 0, sizeof(thinking));
    int users = 0;
    for (int i = 1; i < 200; i++) {
        /* odd indices from 3 on are replies: 151 is one */
        const int reply = i >= 2 && i % 2 == 1;
        char text[32];
        snprintf(text, sizeof(text), "%s %d", reply ? "reply" : "question", i);
        ASSERT_EQ(ai_conv_add(&conv, reply ? AI_ROLE_ASSISTANT : AI_ROLE_USER, text), 0);
        if (!reply) users++;
    }
    ASSERT_EQ(conv.msg_count, 200);
    char why[] = "reasoning for 151";
    thinking[151] = why;

    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, thinking, 200, NULL, NULL);
    int user_rows = 0, thinking_rows = 0;
    for (const ChatMsgItem *it = list.head; it; it = it->next) {
        if (it->type == CHAT_ITEM_USER) user_rows++;
        if (it->type == CHAT_ITEM_AI_TEXT && it->u.ai.thinking_text &&
            strcmp(it->u.ai.thinking_text, "reasoning for 151") == 0) {
            thinking_rows++;
            ASSERT_STR_EQ(it->text, "reply 151");
        }
    }
    ASSERT_EQ(user_rows, users);
    ASSERT_EQ(thinking_rows, 1);
    chat_msg_list_clear(&list);
    ai_conv_reset(&conv);
    TEST_END();
}

/* ---- the send marker's divider ---- */

#define DIV_TEXT "Earlier messages are no longer sent to the AI (context limit)."

/* sys, then n question/reply pairs: "question k" and "reply k". */
static void marker_conv(AiConversation *conv, int turns)
{
    conv_start(conv);
    for (int t = 1; t <= turns; t++) {
        char q[32], r[32];
        snprintf(q, sizeof(q), "question %d", t);
        snprintf(r, sizeof(r), "reply %d", t);
        ai_conv_add(conv, AI_ROLE_USER, q);
        ai_conv_add(conv, AI_ROLE_ASSISTANT, r);
    }
}

int test_chat_rebuild_divider_at_marker(void) {
    TEST_BEGIN();
    AiConversation conv;
    marker_conv(&conv, 5);
    conv.sent_from = 5;   /* message 5 is "question 3" */
    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, NULL, NULL);
    char out[1024];
    dump(&list, out, sizeof(out));
    ASSERT_STR_EQ(out,
        "U:question 1\nA:reply 1\nU:question 2\nA:reply 2\n"
        "S:" DIV_TEXT "\n"
        "U:question 3\nA:reply 3\nU:question 4\nA:reply 4\nU:question 5\nA:reply 5\n");
    chat_msg_list_clear(&list);
    ai_conv_reset(&conv);
    TEST_END();
}

int test_chat_rebuild_no_divider_without_marker(void) {
    TEST_BEGIN();
    AiConversation conv;
    marker_conv(&conv, 3);
    for (int from = 0; from <= 1; from++) {
        conv.sent_from = from;
        ChatMsgList list;
        chat_msg_list_init(&list);
        chat_rebuild_replay(&list, &conv, NULL, 0, NULL, NULL);
        char out[1024];
        dump(&list, out, sizeof(out));
        ASSERT_TRUE(strstr(out, DIV_TEXT) == NULL);
        ASSERT_TRUE(strstr(out, "U:question 1\n") != NULL);
        chat_msg_list_clear(&list);
    }
    ai_conv_reset(&conv);
    TEST_END();
}

/* ---- Finished command and tool cards survive a rebuild (note 2026-12-05) ---- */

static const ChatMsgItem *first_command(const ChatMsgList *list)
{
    for (const ChatMsgItem *it = list->head; it; it = it->next)
        if (it->type == CHAT_ITEM_COMMAND) return it;
    return NULL;
}

/* For every queue status, and quoted or not: the settled row a rebuild draws
 * from the record equals the row the live view settled the batch into. */
int test_chat_rebuild_replayed_row_equals_live_row(void) {
    TEST_BEGIN();
    static const ApprovalStatus states[] = {
        APPROVE_PENDING, APPROVE_APPROVED, APPROVE_EXECUTING,
        APPROVE_COMPLETED, APPROVE_DENIED, APPROVE_BLOCKED
    };
    for (size_t si = 0; si < sizeof(states) / sizeof(states[0]); si++) {
        for (int quoted = 0; quoted <= 1; quoted++) {
            AiConversation conv;
            conv_start(&conv);
            ai_conv_add(&conv, AI_ROLE_USER, "q");
            ai_conv_add(&conv, AI_ROLE_ASSISTANT, "Looking. [EXEC]cat ~/.ssh/id_rsa[/EXEC]");
            const int idx = conv.msg_count - 1;

            CmdBatchSet set;
            cmd_batch_set_init(&set);
            CmdBatch *b = cmd_batch_add(&set, NULL, NULL);
            ASSERT_NOT_NULL(b);
            b->q.policy.allowed = CMD_CRITICAL;
            const int ei = chat_approval_add(&b->q, "cat ~/.ssh/id_rsa",
                                             CMD_PLATFORM_LINUX);
            ASSERT_TRUE(ei >= 0);
            chat_approval_set_note(&b->q, ei, "reads the key");
            b->q.entries[ei].quoted = quoted;
            b->q.entries[ei].status = states[si];
            b->reply_msg = idx;
            const AiMessage *m = &conv.messages[idx];
            b->reply_hash = cmd_run_log_reply_hash(ai_msg_content(m),
                                                   m->content_len, NULL, 0);

            /* live: the card's rows as the batch ends */
            ChatMsgList live;
            chat_msg_list_init(&live);
            chat_msg_append_batch_items(&live, b);
            chat_msg_batch_sync_run(&live, b->id, &b->q, 1);
            chat_msg_batch_settle(&live, b->id);

            CmdRunLog log;
            cmd_run_log_init(&log);
            ASSERT_EQ(cmd_run_log_record(&log, b, b->reply_hash, 1), 0);
            ChatMsgList list;
            chat_msg_list_init(&list);
            chat_rebuild_replay(&list, &conv, NULL, 0, &log, NULL);

            const ChatMsgItem *lv = first_command(&live);
            const ChatMsgItem *rv = first_command(&list);
            ASSERT_NOT_NULL(lv);
            ASSERT_NOT_NULL(rv);
            ASSERT_STR_EQ(rv->u.cmd.command, lv->u.cmd.command);
            ASSERT_STR_EQ(rv->u.cmd.note, lv->u.cmd.note);
            ASSERT_STR_EQ(rv->u.cmd.reason, lv->u.cmd.reason);
            ASSERT_STR_EQ(rv->u.cmd.why, lv->u.cmd.why);
            ASSERT_EQ((int)rv->u.cmd.safety, (int)lv->u.cmd.safety);
            ASSERT_EQ(rv->u.cmd.quoted, lv->u.cmd.quoted);
            ASSERT_EQ(rv->u.cmd.blocked, lv->u.cmd.blocked);
            ASSERT_EQ(rv->u.cmd.approved, lv->u.cmd.approved);
            ASSERT_EQ(rv->u.cmd.run, lv->u.cmd.run);
            ASSERT_EQ(rv->u.cmd.settled, 1);
            ASSERT_EQ(rv->u.cmd.tool, 0);

            chat_msg_list_clear(&live);
            chat_msg_list_clear(&list);
            cmd_run_log_free(&log);
            cmd_batch_set_free(&set);
            ai_conv_reset(&conv);
        }
    }
    TEST_END();
}

/* A conversation with one web_fetch call "t1" and its result. */
static void tool_conv(AiConversation *conv)
{
    conv_start(conv);
    ai_conv_add(conv, AI_ROLE_USER, "fetch it");
    AiToolCall call;
    set_call(&call, "t1", "web_fetch", "{\"url\":\"https://a.example/x\"}");
    AiToolResult res;
    set_result(&res, "t1", "fetched", "page text", 0);
    add_tool_round(conv, "", &call, &res, 1);
    free_results(&res, 1);
}

/* Record a tool card for call `id`, ended with `outcome`. */
static void record_tool_card(CmdRunLog *log, const char *id, int outcome)
{
    CmdBatchSet set;
    cmd_batch_set_init(&set);
    CmdBatch *b = cmd_batch_add(&set, NULL, NULL);
    b->tool_stream_id = 3;
    b->tool_gen = 1;
    snprintf(b->tool_call_id, sizeof(b->tool_call_id), "%s", id);
    chat_approval_add_tool(&b->q, "using tool: web_fetch - https://a.example/x",
                           "Address to fetch:\nhttps://a.example/x", CMD_READ);
    if (outcome == (int)TOOL_DECISION_APPROVED) chat_approval_approve(&b->q, 0);
    else if (outcome != (int)TOOL_DECISION_CANCELLED) chat_approval_deny(&b->q, 0);
    cmd_run_log_record_tool(log, b, outcome);
    cmd_batch_set_free(&set);
}

int test_chat_rebuild_tool_record_replays_by_call_id(void) {
    TEST_BEGIN();
    AiConversation conv;
    tool_conv(&conv);
    CmdRunLog log;
    cmd_run_log_init(&log);
    record_tool_card(&log, "t1", (int)TOOL_DECISION_APPROVED);

    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, &log, NULL);
    char out[1024];
    dump(&list, out, sizeof(out));
    /* the settled card where live drew it, then "using tool" once, then the
     * result */
    ASSERT_STR_EQ(out,
        "U:fetch it\n"
        "K:using tool: web_fetch - https://a.example/x\n"
        "C:using tool: web_fetch - https://a.example/x\n"
        "S:fetched\nR:page text\n");
    const ChatMsgItem *k = first_command(&list);
    ASSERT_NOT_NULL(k);
    ASSERT_EQ(k->u.cmd.tool, 1);
    ASSERT_EQ(k->u.cmd.tool_outcome, (int)TOOL_DECISION_APPROVED);
    ASSERT_EQ(k->u.cmd.settled, 1);
    ASSERT_EQ(k->u.cmd.approved, 1);
    ASSERT_EQ(k->u.cmd.batch, -1);
    ASSERT_STR_EQ(k->u.cmd.note, "Address to fetch:\nhttps://a.example/x");
    ASSERT_EQ((int)k->u.cmd.safety, (int)CMD_READ);
    chat_msg_list_clear(&list);
    cmd_run_log_free(&log);
    ai_conv_reset(&conv);
    TEST_END();
}

/* A refused, expired or cancelled call never ran: live drew no "using tool"
 * row and no result, so the rebuild draws only the settled card. */
int test_chat_rebuild_refused_tool_draws_no_using_tool_row(void) {
    TEST_BEGIN();
    static const int outcomes[] = {
        (int)TOOL_DECISION_NOT_APPROVED, (int)TOOL_DECISION_EXPIRED,
        (int)TOOL_DECISION_CANCELLED
    };
    for (size_t oi = 0; oi < sizeof(outcomes) / sizeof(outcomes[0]); oi++) {
        AiConversation conv;
        tool_conv(&conv);
        CmdRunLog log;
        cmd_run_log_init(&log);
        record_tool_card(&log, "t1", outcomes[oi]);
        ChatMsgList list;
        chat_msg_list_init(&list);
        chat_rebuild_replay(&list, &conv, NULL, 0, &log, NULL);
        char out[1024];
        dump(&list, out, sizeof(out));
        ASSERT_STR_EQ(out, "U:fetch it\nK:using tool: web_fetch - https://a.example/x\n");
        ASSERT_EQ(first_command(&list)->u.cmd.tool_outcome, outcomes[oi]);
        chat_msg_list_clear(&list);
        cmd_run_log_free(&log);
        ai_conv_reset(&conv);
    }
    TEST_END();
}

/* A record for a call id the conversation does not hold draws nothing, and the
 * call keeps today's rows (no card was recorded for it). */
int test_chat_rebuild_unknown_tool_call_id_draws_nothing(void) {
    TEST_BEGIN();
    AiConversation conv;
    tool_conv(&conv);
    CmdRunLog log;
    cmd_run_log_init(&log);
    record_tool_card(&log, "other", (int)TOOL_DECISION_APPROVED);
    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, &log, NULL);
    char out[1024];
    dump(&list, out, sizeof(out));
    ASSERT_STR_EQ(out,
        "U:fetch it\nC:using tool: web_fetch - https://a.example/x\n"
        "S:fetched\nR:page text\n");
    chat_msg_list_clear(&list);
    cmd_run_log_free(&log);
    ai_conv_reset(&conv);
    TEST_END();
}

/* Two web_fetch calls, two records: each lands under its own call. */
int test_chat_rebuild_tool_records_each_match_their_call(void) {
    TEST_BEGIN();
    AiConversation conv;
    conv_start(&conv);
    ai_conv_add(&conv, AI_ROLE_USER, "go");
    AiToolCall calls[2];
    set_call(&calls[0], "a", "web_fetch", "{\"url\":\"https://a.example/x\"}");
    set_call(&calls[1], "b", "web_fetch", "{\"url\":\"https://a.example/x\"}");
    AiToolResult res[2];
    set_result(&res[0], "a", "", "one", 0);
    set_result(&res[1], "b", "", "two", 0);
    add_tool_round(&conv, "", calls, res, 2);
    free_results(res, 2);
    CmdRunLog log;
    cmd_run_log_init(&log);
    record_tool_card(&log, "b", (int)TOOL_DECISION_NOT_APPROVED);
    record_tool_card(&log, "a", (int)TOOL_DECISION_APPROVED);
    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, &log, NULL);
    char out[1024];
    dump(&list, out, sizeof(out));
    ASSERT_STR_EQ(out,
        "U:go\n"
        "K:using tool: web_fetch - https://a.example/x\n"
        "C:using tool: web_fetch - https://a.example/x\nR:one\n"
        "K:using tool: web_fetch - https://a.example/x\n");
    chat_msg_list_clear(&list);
    cmd_run_log_free(&log);
    ai_conv_reset(&conv);
    TEST_END();
}

/* A tab rebuilt after a settings change: the "Settings changed" row is back
 * under the tool's answer, found by call id, with its Undo while the record is
 * unused; a row whose call is not in the conversation is dropped. */
int test_chat_rebuild_settings_undo_row(void) {
    TEST_BEGIN();
    AiConversation conv;
    conv_start(&conv);
    ai_conv_add(&conv, AI_ROLE_USER, "make the font bigger");
    AiToolCall call;
    set_call(&call, "cs1", "change_settings", "{}");
    AiToolResult res;
    set_result(&res, "cs1", "Applied: font_size 10 -> 14.", NULL, 0);
    add_tool_round(&conv, "", &call, &res, 1);
    free_results(&res, 1);
    ai_conv_add(&conv, AI_ROLE_ASSISTANT, "Done.");

    ChatRebuildSettingsRow rows[2] = {
        { "cs1", "Settings changed: Font Size 10 -> 14", CHAT_UNDO_SHOWN, NULL, 0 },
        { "gone", "Settings changed: Colour Scheme A -> B", CHAT_UNDO_SHOWN, NULL, 0 },
    };
    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay_settings(&list, &conv, NULL, 0, NULL, NULL, rows, 2);
    char out[1024];
    dump(&list, out, sizeof(out));
    ASSERT_STR_EQ(out,
        "U:make the font bigger\n"
        "C:using tool: change_settings\n"
        "S:Applied: font_size 10 -> 14.\n"
        "S:Settings changed: Font Size 10 -> 14\n"
        "A:Done.\n");
    ChatMsgItem *row = chat_msg_find_undo(&list, "cs1");
    ASSERT_NOT_NULL(row);
    if (row) ASSERT_EQ(row->u.status.undo_state, CHAT_UNDO_SHOWN);
    ASSERT_NULL(chat_msg_find_undo(&list, "gone"));
    chat_msg_list_clear(&list);

    /* after Undo: the row's own words, no button */
    rows[0].text = "Undone: Font Size 14 -> 10";
    rows[0].undo_state = CHAT_UNDO_DONE;
    chat_msg_list_init(&list);
    chat_rebuild_replay_settings(&list, &conv, NULL, 0, NULL, NULL, rows, 1);
    row = chat_msg_find_undo(&list, "cs1");
    ASSERT_NOT_NULL(row);
    if (row) {
        ASSERT_EQ(row->u.status.undo_state, CHAT_UNDO_DONE);
        ASSERT_STR_EQ(row->text, "Undone: Font Size 14 -> 10");
    }
    chat_msg_list_clear(&list);

    /* no rows: the plain replay, as before */
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, NULL, NULL);
    dump(&list, out, sizeof(out));
    ASSERT_TRUE(strstr(out, "Settings changed") == NULL);
    chat_msg_list_clear(&list);
    ai_conv_reset(&conv);
    TEST_END();
}

/* Two calls that reuse an id, and one with none: each group of rows goes under its own
 * answer, in order, once; the rows of a call (changed row, then its extras) stay together. */
int test_chat_rebuild_settings_rows_reused_ids(void) {
    TEST_BEGIN();
    AiConversation conv;
    conv_start(&conv);
    ai_conv_add(&conv, AI_ROLE_USER, "go");
    AiToolCall call;
    AiToolResult res;
    set_call(&call, "call_0", "change_settings", "{}");
    set_result(&res, "call_0", "first", NULL, 0);
    add_tool_round(&conv, "", &call, &res, 1);
    free_results(&res, 1);
    set_call(&call, "call_0", "change_settings", "{}");
    set_result(&res, "call_0", "second", NULL, 0);
    add_tool_round(&conv, "", &call, &res, 1);
    free_results(&res, 1);
    set_call(&call, "", "change_settings", "{}");
    set_result(&res, "", "third", NULL, 0);
    add_tool_round(&conv, "", &call, &res, 1);
    free_results(&res, 1);

    ChatRebuildSettingsRow rows[5] = {
        { "call_0", "changed A", CHAT_UNDO_SHOWN, "settings-undo-1", 1 },
        { "call_0", "refused A", CHAT_UNDO_NONE, NULL, 1 },
        { "call_0", "changed B", CHAT_UNDO_SHOWN, "settings-undo-2", 2 },
        { "", "changed C", CHAT_UNDO_SHOWN, "settings-undo-3", 3 },
        { "", "stray", CHAT_UNDO_NONE, NULL, 0 },
    };
    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay_settings(&list, &conv, NULL, 0, NULL, NULL, rows, 5);
    char out[1024];
    dump(&list, out, sizeof(out));
    ASSERT_TRUE(strstr(out, "S:first\nS:changed A\nS:refused A\n") != NULL);
    ASSERT_TRUE(strstr(out, "S:second\nS:changed B\n") != NULL);
    ASSERT_TRUE(strstr(out, "S:third\nS:changed C\n") != NULL);
    /* a standalone row with no answer left to take it is dropped, never doubled up */
    ASSERT_TRUE(strstr(out, "stray") == NULL);
    /* each row once */
    const char *p = strstr(out, "changed A");
    ASSERT_TRUE(p && strstr(p + 1, "changed A") == NULL);
    ChatMsgItem *r1 = chat_msg_find_undo(&list, "settings-undo-1");
    ChatMsgItem *r2 = chat_msg_find_undo(&list, "settings-undo-2");
    ChatMsgItem *r3 = chat_msg_find_undo(&list, "settings-undo-3");
    ASSERT_NOT_NULL(r1);
    ASSERT_NOT_NULL(r2);
    ASSERT_NOT_NULL(r3);
    if (r1 && r2 && r3) {
        ASSERT_STR_EQ(r1->text, "changed A");
        ASSERT_STR_EQ(r2->text, "changed B");
        ASSERT_STR_EQ(r3->text, "changed C");
    }
    chat_msg_list_clear(&list);
    ai_conv_reset(&conv);
    TEST_END();
}

/* A settled settings card with three rows: every row comes back after a
 * rebuild, with the settings flag and its own chip, whether the user applied
 * (one item refused at the write) or did not apply. */
static void settings_conv(AiConversation *conv)
{
    conv_start(conv);
    ai_conv_add(conv, AI_ROLE_USER, "tidy up");
    AiToolCall call;
    set_call(&call, "cs1", "change_settings", "{}");
    AiToolResult res;
    set_result(&res, "cs1", "done", NULL, 0);
    add_tool_round(conv, "", &call, &res, 1);
    free_results(&res, 1);
}

static int record_settings_card(CmdRunLog *log, int outcome, const int *items)
{
    CmdBatchSet set;
    cmd_batch_set_init(&set);
    CmdBatch *b = cmd_batch_add(&set, NULL, NULL);
    b->tool_stream_id = 3;
    b->tool_gen = 1;
    b->settings_card = 1;
    b->settings_tone = 2;
    snprintf(b->settings_opening, sizeof(b->settings_opening), "%s", "This lets the AI do more:");
    snprintf(b->tool_call_id, sizeof(b->tool_call_id), "%s", "cs1");
    chat_approval_add_tool(&b->q, "raise approval to Write", "d1", CMD_WRITE);
    chat_approval_add_tool(&b->q, "font size 10 to 14", "d2", CMD_WRITE);
    chat_approval_add_tool(&b->q, "colour scheme to Dark", "d3", CMD_WRITE);
    b->tool_outcome = outcome;
    for (int i = 0; i < 3; i++) {
        if (outcome == (int)TOOL_DECISION_APPROVED) chat_approval_approve(&b->q, i);
        else chat_approval_deny(&b->q, i);
    }
    int rc = cmd_run_log_record_tool(log, b, outcome);
    if (rc == 0 && items) rc = cmd_run_log_set_tool_outcomes(log, "cs1", items, 3);
    cmd_batch_set_free(&set);
    return rc;
}

int test_chat_rebuild_settled_settings_card_keeps_every_row(void) {
    TEST_BEGIN();
    const int A = (int)TOOL_DECISION_APPROVED, N = (int)TOOL_DECISION_NOT_APPROVED;
    for (int pass = 0; pass < 3; pass++) {
        AiConversation conv;
        settings_conv(&conv);
        CmdRunLog log;
        cmd_run_log_init(&log);
        const int applied[3] = { A, N, A };
        int out_exp[3];
        if (pass == 0) {
            ASSERT_EQ(record_settings_card(&log, A, applied), 0);
            out_exp[0] = A; out_exp[1] = N; out_exp[2] = A;
        } else {
            ASSERT_EQ(record_settings_card(&log, pass == 1 ? N : (int)TOOL_DECISION_EXPIRED, NULL), 0);
            for (int i = 0; i < 3; i++)
                out_exp[i] = pass == 1 ? N : (int)TOOL_DECISION_EXPIRED;
        }
        ChatMsgList list;
        chat_msg_list_init(&list);
        chat_rebuild_replay(&list, &conv, NULL, 0, &log, NULL);
        int n = 0;
        for (const ChatMsgItem *it = list.head; it; it = it->next) {
            if (it->type != CHAT_ITEM_COMMAND) continue;
            ASSERT_TRUE(n < 3);
            if (n >= 3) break;
            ASSERT_EQ(it->u.cmd.tool, 1);
            ASSERT_EQ(it->u.cmd.settings, 1);
            ASSERT_EQ(it->u.cmd.settings_tone, 2);
            ASSERT_STR_EQ(it->u.cmd.settings_opening, "This lets the AI do more:");
            ASSERT_EQ(it->u.cmd.tool_outcome, out_exp[n]);
            ASSERT_STR_EQ(chat_settings_chip_label(it->u.cmd.tool_outcome),
                          chat_settings_chip_label(out_exp[n]));
            n++;
        }
        ASSERT_EQ(n, 3);
        ASSERT_STR_EQ(first_command(&list)->u.cmd.command, "raise approval to Write");
        chat_msg_list_clear(&list);
        cmd_run_log_free(&log);
        ai_conv_reset(&conv);
    }
    TEST_END();
}

/* A reused call id: the "Settings changed" rows and Undo go under the answer
 * they belong to (the latest change_settings answer with that id), never an
 * earlier denied call or another tool's answer with the same id. */
int test_chat_rebuild_settings_rows_skip_other_answers_of_same_id(void) {
    TEST_BEGIN();
    for (int pass = 0; pass < 2; pass++) {
        AiConversation conv;
        conv_start(&conv);
        ai_conv_add(&conv, AI_ROLE_USER, "go");
        AiToolCall call;
        AiToolResult res;
        if (pass == 0) set_call(&call, "call_0", "change_settings", "{}");
        else           set_call(&call, "call_0", "web_fetch", "{\"url\":\"https://a.example/\"}");
        set_result(&res, "call_0", "earlier", NULL, 0);
        add_tool_round(&conv, "", &call, &res, 1);
        free_results(&res, 1);
        set_call(&call, "call_0", "change_settings", "{}");
        set_result(&res, "call_0", "later", NULL, 0);
        add_tool_round(&conv, "", &call, &res, 1);
        free_results(&res, 1);

        ChatRebuildSettingsRow rows[2] = {
            { "call_0", "changed A", CHAT_UNDO_SHOWN, "settings-undo-1", 1 },
            { "call_0", "refused A", CHAT_UNDO_NONE, NULL, 1 },
        };
        ChatMsgList list;
        chat_msg_list_init(&list);
        chat_rebuild_replay_settings(&list, &conv, NULL, 0, NULL, NULL, rows, 2);
        char out[1024];
        dump(&list, out, sizeof(out));
        ASSERT_TRUE(strstr(out, "S:later\nS:changed A\nS:refused A\n") != NULL);
        ASSERT_TRUE(strstr(out, "S:earlier\nS:changed A") == NULL);
        ASSERT_TRUE(strstr(out, "S:earlier\n") != NULL);
        chat_msg_list_clear(&list);
        ai_conv_reset(&conv);
    }
    TEST_END();
}
