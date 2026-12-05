/* tests/test_send_window.c -- the send marker (src/core/ai_send_window.c, the
 * readers in ai_prompt.c, run_command.c and ai_conv_guard.c). Expected numbers
 * are worked out by hand from the 4-chars-per-token estimate. */
#include "test_framework.h"
#include "ai_send_window.h"
#include "ai_prompt.h"
#include "ai_agentic.h"
#include "ai_conv_guard.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MIB (1024u * 1024u)

/* A text of `chars` chars that starts with `tag`. */
static char *text_of(const char *tag, int chars, int extra)
{
    int n = chars + extra;
    char *s = (char *)malloc((size_t)n + 1);
    if (!s) return NULL;
    memset(s, 'x', (size_t)n);
    size_t tl = strlen(tag);
    if (tl <= (size_t)n) memcpy(s, tag, tl);
    s[n] = '\0';
    return s;
}

/* A 400-char system message (100 tokens), then per turn a user and an
 * assistant message of `chars` chars each, tagged "Ut<k>:" and "At<k>:"; the
 * last message is `last_extra` chars longer. */
static int fill_conv(AiConversation *c, int turns, int chars, int last_extra)
{
    ai_conv_init(c, "m");
    char *sys = text_of("SYS:", 400, 0);
    if (!sys) return -1;
    int rc = ai_conv_add(c, AI_ROLE_SYSTEM, sys);
    free(sys);
    for (int t = 1; t <= turns && rc == 0; t++) {
        char tag[16];
        snprintf(tag, sizeof(tag), "Ut%d:", t);
        char *u = text_of(tag, chars, 0);
        rc = u ? ai_conv_add(c, AI_ROLE_USER, u) : -1;
        free(u);
        if (rc) break;
        snprintf(tag, sizeof(tag), "At%d:", t);
        char *a = text_of(tag, chars, t == turns ? last_extra : 0);
        rc = a ? ai_conv_add(c, AI_ROLE_ASSISTANT, a) : -1;
        free(a);
    }
    return rc;
}

static int make_conv(AiConversation *c, int turns, int chars)
{
    return fill_conv(c, turns, chars, 0);
}

static AiSendBudget budget(int limit)
{
    AiSendBudget b;
    memset(&b, 0, sizeof(b));
    b.context_limit = limit;
    b.provider = "openai";
    b.body_max = 64u * MIB;
    return b;
}

int test_send_window_moves_to_under_70(void)
{
    TEST_BEGIN();
    AiConversation c;
    ASSERT_EQ(make_conv(&c, 5, 4000), 0);
    ASSERT_EQ(ai_context_estimate_tokens(&c), 10100);
    AiSendBudget b = budget(10000);
    ASSERT_EQ(ai_send_window_advance(&c, &b), 1);
    ASSERT_EQ(c.sent_from, 5);            /* 8,100 is not under 7,000; 6,100 is */
    ASSERT_EQ(ai_context_estimate_tokens(&c), 6100);
    ASSERT_EQ(ai_send_window_advance(&c, &b), 0);   /* now under 85 % */
    ai_conv_reset(&c);
    TEST_END();
}

int test_send_window_under_85_no_move(void)
{
    TEST_BEGIN();
    AiConversation c;
    ASSERT_EQ(make_conv(&c, 4, 4000), 0);
    AiSendBudget b = budget(10000);
    ASSERT_EQ(ai_send_window_advance(&c, &b), 0);
    ASSERT_EQ(ai_conv_sent_start(&c), 1);
    ai_conv_reset(&c);
    TEST_END();
}

int test_send_window_threshold_is_strictly_over_85(void)
{
    TEST_BEGIN();
    AiConversation c;
    AiSendBudget b = budget(10000);
    ASSERT_EQ(make_conv(&c, 4, 4200), 0);
    ASSERT_EQ(ai_context_estimate_tokens(&c), 8500);
    ASSERT_EQ(ai_send_window_advance(&c, &b), 0);
    ai_conv_reset(&c);
    ASSERT_EQ(fill_conv(&c, 4, 4200, 4), 0);
    ASSERT_EQ(ai_context_estimate_tokens(&c), 8501);
    ASSERT_EQ(ai_send_window_advance(&c, &b), 1);
    ai_conv_reset(&c);
    TEST_END();
}

int test_send_window_ratio_scales(void)
{
    TEST_BEGIN();
    AiConversation c;
    ASSERT_EQ(make_conv(&c, 4, 4000), 0);
    ai_conv_record_input_ratio(&c, 9720, 8100);
    ASSERT_EQ(c.input_ratio_pm, 1200);
    AiSendBudget b = budget(10000);
    ASSERT_EQ(ai_send_window_advance(&c, &b), 1);
    ASSERT_EQ(c.sent_from, 5);            /* 7,320 then 4,920 */
    ai_conv_reset(&c);
    TEST_END();
}

int test_send_window_ratio_below_one_ignored(void)
{
    TEST_BEGIN();
    AiConversation c;
    ASSERT_EQ(make_conv(&c, 4, 4000), 0);
    ai_conv_record_input_ratio(&c, 4050, 8100);
    ASSERT_EQ(c.input_ratio_pm, 500);
    AiSendBudget b = budget(9000);
    ASSERT_EQ(ai_send_window_advance(&c, &b), 1);
    ASSERT_EQ(c.sent_from, 3);            /* 8,100 > 7,650; 6,100 < 6,300 */
    ai_conv_reset(&c);
    TEST_END();
}

int test_send_window_ratio_ignores_unknown(void)
{
    TEST_BEGIN();
    AiConversation c;
    ai_conv_init(&c, "m");
    ai_conv_record_input_ratio(&c, 100, 0);
    ai_conv_record_input_ratio(&c, 0, 100);
    ai_conv_record_input_ratio(&c, -5, 100);
    ASSERT_EQ(c.input_ratio_pm, 0);
    ai_conv_record_input_ratio(&c, 150, 100);
    ASSERT_EQ(c.input_ratio_pm, 1500);
    ai_conv_record_input_ratio(&c, 0, 100);   /* leaves it */
    ASSERT_EQ(c.input_ratio_pm, 1500);
    ai_conv_reset(&c);
    TEST_END();
}

int test_send_window_fallback_128k(void)
{
    TEST_BEGIN();
    AiConversation c;
    ASSERT_EQ(make_conv(&c, 30, 8000), 0);
    ASSERT_EQ(ai_context_estimate_tokens(&c), 120100);
    AiSendBudget b = budget(0);
    ASSERT_EQ(ai_send_window_advance(&c, &b), 1);
    ASSERT_EQ(c.sent_from, 17);   /* over 108,800; under 89,600 after 8 turns */
    ai_conv_reset(&c);
    TEST_END();
}

int test_send_window_body_budget(void)
{
    TEST_BEGIN();
    AiConversation c;
    AiSendBudget b = budget(1000000);
    b.body_max = 100000;
    ASSERT_EQ(make_conv(&c, 12, 4000), 0);
    ASSERT_EQ(ai_send_window_advance(&c, &b), 1);
    ASSERT_EQ(c.sent_from, 9);    /* 96,400 > 85,000; 64,400 < 70,000 after 4 turns */
    ai_conv_reset(&c);
    ASSERT_EQ(make_conv(&c, 10, 4000), 0);
    ASSERT_EQ(ai_send_window_advance(&c, &b), 0);   /* 80,400 */
    ASSERT_EQ(ai_conv_sent_start(&c), 1);
    ai_conv_reset(&c);
    TEST_END();
}

int test_send_window_skips_notes_and_tool_pairs(void)
{
    TEST_BEGIN();
    AiConversation c;
    ai_conv_init(&c, "m");
    char *sys = text_of("SYS:", 400, 0);
    char *big = text_of("U1:", 36000, 0);
    char *mid = text_of("MID:", 4000, 0);
    ASSERT_NOT_NULL(sys);
    ASSERT_NOT_NULL(big);
    ASSERT_NOT_NULL(mid);
    ai_conv_add(&c, AI_ROLE_SYSTEM, sys);       /* 0 */
    ai_conv_add(&c, AI_ROLE_USER, big);         /* 1  U1 */
    AiToolCall calls[2];
    memset(calls, 0, sizeof(calls));
    for (int i = 0; i < 2; i++) {
        snprintf(calls[i].id, sizeof(calls[i].id), "id%d", i);
        snprintf(calls[i].name, sizeof(calls[i].name), "run_command");
        snprintf(calls[i].input_json, sizeof(calls[i].input_json), "{\"command\":\"ls\"}");
    }
    ASSERT_EQ(agentic_add_assistant_tool_msg(&c, "checking", calls, 2), 0);   /* 2 */
    AiToolResult r[2];
    char out[] = "out";
    memset(r, 0, sizeof(r));
    for (int i = 0; i < 2; i++) {
        snprintf(r[i].tool_use_id, sizeof(r[i].tool_use_id), "%s", calls[i].id);
        r[i].content = out;
        r[i].content_len = 3;
    }
    ASSERT_EQ(agentic_add_tool_results(&c, calls, r, 2), 0);                  /* 3 */
    ai_conv_add(&c, AI_ROLE_ASSISTANT, "A1 prime");                            /* 4 */
    ai_conv_add(&c, AI_ROLE_USER, "a note");                                   /* 5 */
    c.messages[5].nutshell_note = 1;
    ai_conv_add(&c, AI_ROLE_ASSISTANT, "A");                                   /* 6 */
    ai_conv_add(&c, AI_ROLE_USER, mid);                                        /* 7  U2 */
    ai_conv_add(&c, AI_ROLE_ASSISTANT, mid);                                   /* 8 */
    ai_conv_add(&c, AI_ROLE_USER, mid);                                        /* 9  U3 */
    ai_conv_add(&c, AI_ROLE_ASSISTANT, mid);                                   /* 10 */
    ASSERT_EQ(ai_conv_tool_pairs_well_formed(&c), 1);
    AiSendBudget b = budget(10000);
    ASSERT_EQ(ai_send_window_advance(&c, &b), 1);
    ASSERT_EQ(c.sent_from, 7);
    ASSERT_EQ((int)c.messages[c.sent_from].role, (int)AI_ROLE_USER);
    ASSERT_EQ(c.messages[c.sent_from].nutshell_note, 0);
    ASSERT_EQ(ai_conv_tool_pairs_well_formed(&c), 1);
    free(sys); free(big); free(mid);
    ai_conv_reset(&c);
    TEST_END();
}

int test_send_window_newest_turn_kept(void)
{
    TEST_BEGIN();
    AiConversation c;
    ai_conv_init(&c, "m");
    char *sys = text_of("SYS:", 400, 0);
    char *old = text_of("OLD:", 8000, 0);       /* 2 x 8,000 chars = 4,000 tokens */
    char *neu = text_of("NEW:", 12000, 0);      /* 2 x 12,000 chars = 6,000 tokens */
    ai_conv_add(&c, AI_ROLE_SYSTEM, sys);
    ai_conv_add(&c, AI_ROLE_USER, old);
    ai_conv_add(&c, AI_ROLE_ASSISTANT, old);
    ai_conv_add(&c, AI_ROLE_USER, neu);
    ai_conv_add(&c, AI_ROLE_ASSISTANT, neu);
    AiSendBudget b = budget(10000);
    ASSERT_EQ(ai_send_window_advance(&c, &b), 1);
    ASSERT_EQ(c.sent_from, 3);
    ai_conv_reset(&c);

    /* the newest turn alone at 110 %: the marker stays */
    char *huge = text_of("HUGE:", 22000, 0);   /* 2 x 22,000 chars = 11,000 tokens */
    ai_conv_init(&c, "m");
    ai_conv_add(&c, AI_ROLE_SYSTEM, sys);
    ai_conv_add(&c, AI_ROLE_USER, old);
    ai_conv_add(&c, AI_ROLE_ASSISTANT, old);
    ai_conv_add(&c, AI_ROLE_USER, huge);
    ai_conv_add(&c, AI_ROLE_ASSISTANT, huge);
    ASSERT_EQ(ai_send_window_advance(&c, &b), 0);
    ASSERT_EQ(c.sent_from, 0);
    free(sys); free(old); free(neu); free(huge);
    ai_conv_reset(&c);
    TEST_END();
}

int test_send_window_never_moves_back(void)
{
    TEST_BEGIN();
    AiConversation c;
    ASSERT_EQ(make_conv(&c, 5, 4000), 0);
    AiSendBudget b = budget(10000);
    ASSERT_EQ(ai_send_window_advance(&c, &b), 1);
    ASSERT_EQ(c.sent_from, 5);
    AiSendBudget big = budget(1000000);
    ASSERT_EQ(ai_send_window_advance(&c, &big), 0);
    ASSERT_EQ(c.sent_from, 5);
    ai_conv_reset(&c);
    TEST_END();
}

int test_send_window_snapshot_turn_always_sent(void)
{
    TEST_BEGIN();
    AiConversation c;
    ASSERT_EQ(make_conv(&c, 5, 4000), 0);
    ASSERT_EQ(ai_conv_add(&c, AI_ROLE_USER, "what is on the screen"), 0);
    /* The launch's order (ai_chat_send.c): freeze the snapshot on the typed
     * turn, then move the marker, however tight the budget is. */
    const char snap[] = "SNAPSHOT-TEXT-OF-THE-SCREEN";
    ASSERT_EQ(ai_conv_freeze_snapshot(&c, snap, sizeof(snap) - 1, 1), 0);
    AiSendBudget b = budget(1000);
    b.snapshot_len = c.snapshot_len;
    ASSERT_EQ(ai_send_window_advance(&c, &b), 1);
    ASSERT_TRUE(c.snapshot_msg >= ai_conv_sent_start(&c));
    const char tools[] = "[{\"type\":\"function\",\"function\":{\"name\":\"run_command\","
                         "\"parameters\":{\"type\":\"object\"}}}]";
    AiBodyFrame f;
    memset(&f, 0, sizeof(f));
    ai_conv_snapshot_frame(&c, &f);
    f.delim = "DELIM";
    ASSERT_TRUE(f.snapshot_at > 0);
    char *buf = (char *)malloc(65536);
    ASSERT_NOT_NULL(buf);
    size_t n = ai_build_request_body_frame(&c, NULL, tools, &f, buf, 65536, 0, "openai");
    ASSERT_TRUE(n > 0);
    ASSERT_TRUE(strstr(buf, "SNAPSHOT-TEXT-OF-THE-SCREEN") != NULL);
    ASSERT_TRUE(strstr(buf, "what is on the screen") != NULL);
    free(buf);
    ai_conv_reset(&c);
    TEST_END();
}

int test_body_skips_unsent_keeps_system(void)
{
    TEST_BEGIN();
    const char *providers[] = { "openai", "anthropic" };
    for (int p = 0; p < 2; p++) {
        AiConversation c;
        ASSERT_EQ(make_conv(&c, 5, 4000), 0);
        c.sent_from = 5;
        char *buf = (char *)malloc(65536);
        ASSERT_NOT_NULL(buf);
        size_t n = ai_build_request_body_ex(&c, NULL, buf, 65536, 0, providers[p]);
        ASSERT_TRUE(n > 0);
        ASSERT_TRUE(strstr(buf, "SYS:") != NULL);
        ASSERT_TRUE(strstr(buf, "Ut3:") != NULL);      /* message 5 */
        ASSERT_TRUE(strstr(buf, "Ut1:") == NULL);      /* message 1 */
        ASSERT_TRUE(strstr(buf, "At2:") == NULL);
        ASSERT_EQ(ai_context_estimate_tokens(&c), 100 + 3 * 2000);
        free(buf);
        ai_conv_reset(&c);
    }
    TEST_END();
}

int test_conv_copy_take_carry_marker(void)
{
    TEST_BEGIN();
    AiConversation a, b, d;
    ASSERT_EQ(make_conv(&a, 3, 40), 0);
    a.sent_from = 3;
    a.input_ratio_pm = 1300;
    ai_conv_init(&b, "m");
    ASSERT_EQ(ai_conv_copy(&b, &a), 0);
    ASSERT_EQ(b.sent_from, 3);
    ASSERT_EQ(b.input_ratio_pm, 1300);
    ai_conv_init(&d, "m");
    ai_conv_take(&d, &b);
    ASSERT_EQ(d.sent_from, 3);
    ASSERT_EQ(d.input_ratio_pm, 1300);
    ASSERT_EQ(b.sent_from, 0);
    ASSERT_EQ(b.input_ratio_pm, 0);
    ai_conv_reset(&d);
    ASSERT_EQ(d.sent_from, 0);
    ASSERT_EQ(d.input_ratio_pm, 0);
    ai_conv_reset(&a);
    ai_conv_reset(&b);
    TEST_END();
}

int test_conv_sent_start_clamps(void)
{
    TEST_BEGIN();
    AiConversation c;
    ASSERT_EQ(make_conv(&c, 2, 40), 0);
    ASSERT_EQ(ai_conv_sent_start(NULL), 1);
    ASSERT_EQ(ai_conv_sent_start(&c), 1);
    c.sent_from = 1;
    ASSERT_EQ(ai_conv_sent_start(&c), 1);
    c.sent_from = 3;
    ASSERT_EQ(ai_conv_sent_start(&c), 3);
    c.sent_from = 99;
    ASSERT_EQ(ai_conv_sent_start(&c), c.msg_count);
    ai_conv_reset(&c);
    TEST_END();
}
