#include "test_framework.h"
#include "ai_prompt.h"
#include "term_wide.h"
#include <string.h>
#include <stdlib.h>
#include <limits.h>

/* --- ai_word_count tests --- */

int test_ai_word_count_basic(void) {
    TEST_BEGIN();
    ASSERT_EQ(ai_word_count("hello world"), 2);
    ASSERT_EQ(ai_word_count("one two three"), 3);
    ASSERT_EQ(ai_word_count("single"), 1);
    TEST_END();
}

int test_ai_word_count_multispace(void) {
    TEST_BEGIN();
    ASSERT_EQ(ai_word_count("  hello   world  "), 2);
    ASSERT_EQ(ai_word_count("\t\ttab\t\tseparated\t"), 2);
    TEST_END();
}

int test_ai_word_count_empty(void) {
    TEST_BEGIN();
    ASSERT_EQ(ai_word_count(""), 0);
    ASSERT_EQ(ai_word_count("   "), 0);
    ASSERT_EQ(ai_word_count("\n\t "), 0);
    TEST_END();
}

int test_ai_word_count_null(void) {
    TEST_BEGIN();
    ASSERT_EQ(ai_word_count(NULL), 0);
    TEST_END();
}

int test_ai_word_count_newlines(void) {
    TEST_BEGIN();
    ASSERT_EQ(ai_word_count("one\ntwo\nthree"), 3);
    ASSERT_EQ(ai_word_count("line one\r\nline two"), 4);
    TEST_END();
}

/* --- ai_model_context_limit tests --- */

int test_ai_model_context_limit_known(void) {
    TEST_BEGIN();
    ASSERT_EQ(ai_model_context_limit("deepseek-chat"), 64000);
    ASSERT_EQ(ai_model_context_limit("deepseek-coder"), 128000);
    ASSERT_EQ(ai_model_context_limit("deepseek-reasoner"), 64000);
    ASSERT_EQ(ai_model_context_limit("gpt-4o"), 128000);
    ASSERT_EQ(ai_model_context_limit("gpt-4o-mini"), 128000);
    ASSERT_EQ(ai_model_context_limit("gpt-3.5-turbo"), 16000);
    ASSERT_EQ(ai_model_context_limit("claude-sonnet-4-6"), 200000);
    ASSERT_EQ(ai_model_context_limit("claude-opus-4-6"), 200000);
    ASSERT_EQ(ai_model_context_limit("kimi-k3.1-pro"), 1000000);
    ASSERT_EQ(ai_model_context_limit("kimi-k2"), 0);   /* not on the model page any more */
    ASSERT_EQ(ai_model_context_limit("kimi-k3"), 1000000);
    ASSERT_EQ(ai_model_context_limit("moonshot-v1-8k"), 8000);
    ASSERT_EQ(ai_model_context_limit("moonshot-v1-128k"), 128000);
    TEST_END();
}

int test_ai_model_context_limit_unknown(void) {
    TEST_BEGIN();
    ASSERT_EQ(ai_model_context_limit("random-model-xyz"), 0);
    ASSERT_EQ(ai_model_context_limit(""), 0);
    TEST_END();
}

int test_ai_model_context_limit_null(void) {
    TEST_BEGIN();
    ASSERT_EQ(ai_model_context_limit(NULL), 0);
    TEST_END();
}

/* --- ai_context_estimate_tokens tests --- */

int test_ai_context_estimate_tokens(void) {
    TEST_BEGIN();
    AiConversation conv;
    ai_conv_init(&conv, "test");
    /* 20 chars / 4 = 5 tokens */
    ai_conv_add(&conv, AI_ROLE_USER, "12345678901234567890");
    ASSERT_EQ(ai_context_estimate_tokens(&conv), 5);
    /* Add another 40 chars -> total 60/4 = 15 */
    ai_conv_add(&conv, AI_ROLE_ASSISTANT,
                "1234567890123456789012345678901234567890");
    ASSERT_EQ(ai_context_estimate_tokens(&conv), 15);
    ai_conv_reset(&conv);
    TEST_END();
}

int test_ai_context_estimate_tokens_empty(void) {
    TEST_BEGIN();
    AiConversation conv;
    ai_conv_init(&conv, "test");
    ASSERT_EQ(ai_context_estimate_tokens(&conv), 0);
    TEST_END();
}

int test_ai_context_estimate_tokens_null(void) {
    TEST_BEGIN();
    ASSERT_EQ(ai_context_estimate_tokens(NULL), 0);
    TEST_END();
}

int test_ai_context_estimate_with_snapshot(void) {
    TEST_BEGIN();
    AiConversation conv;
    ai_conv_init(&conv, "test");
    ai_conv_add(&conv, AI_ROLE_USER, "12345678901234567890");
    int base = ai_context_estimate_tokens(&conv);
    ASSERT_EQ(ai_context_estimate_tokens_ex(&conv, 0), base);
    ASSERT_EQ(ai_context_estimate_tokens_ex(&conv, 4000), base + 1000);
    ASSERT_EQ(ai_context_estimate_tokens_ex(&conv, 3), base);
    ASSERT_EQ(ai_context_estimate_tokens_ex(NULL, 8), 2);
    ai_conv_reset(&conv);
    TEST_END();
}

/* --- ai_build_system_prompt with notes tests --- */

int test_ai_system_prompt_with_notes(void) {
    TEST_BEGIN();
    char buf[4096];
    ai_build_system_prompt(buf, sizeof(buf),
                           "Ubuntu 22.04 production DB server",
                           "Be concise. Use sudo sparingly.", SESSION_SSH, NULL);
    /* Base prompt present */
    ASSERT_TRUE(strstr(buf, "AI assistant") != NULL);
    /* System notes present */
    ASSERT_TRUE(strstr(buf, "Be concise. Use sudo sparingly.") != NULL);
    ASSERT_TRUE(strstr(buf, "system-wide instructions") != NULL);
    /* Session notes present */
    ASSERT_TRUE(strstr(buf, "Ubuntu 22.04 production DB server") != NULL);
    ASSERT_TRUE(strstr(buf, "About this server") != NULL);
    /* The system prompt carries settings only, never terminal text */
    ASSERT_TRUE(strstr(buf, "Current terminal output") == NULL);
    ASSERT_TRUE(strstr(buf, "file.txt") == NULL);
    TEST_END();
}

int test_ai_system_prompt_notes_null(void) {
    TEST_BEGIN();
    char buf[4096];
    /* NULL notes should work fine */
    ai_build_system_prompt(buf, sizeof(buf), NULL, NULL, SESSION_SSH, NULL);
    ASSERT_TRUE(strstr(buf, "AI assistant") != NULL);
    ASSERT_TRUE(strstr(buf, "Current terminal output") == NULL);
    ASSERT_TRUE(strstr(buf, "$ whoami") == NULL);
    /* No notes sections */
    ASSERT_TRUE(strstr(buf, "system-wide") == NULL);
    ASSERT_TRUE(strstr(buf, "About this server") == NULL);

    /* Empty string notes should also be skipped */
    ai_build_system_prompt(buf, sizeof(buf), "", "", SESSION_SSH, NULL);
    ASSERT_TRUE(strstr(buf, "AI assistant") != NULL);
    ASSERT_TRUE(strstr(buf, "system-wide") == NULL);
    TEST_END();
}

/* --- ai_context_clamp_lines tests --- */

int test_ai_context_clamp_lines_negative(void) {
    TEST_BEGIN();
    ASSERT_EQ(ai_context_clamp_lines(-1), 1);
    ASSERT_EQ(ai_context_clamp_lines(-1000), 1);
    TEST_END();
}

int test_ai_context_clamp_lines_zero(void) {
    TEST_BEGIN();
    ASSERT_EQ(ai_context_clamp_lines(0), 1);
    TEST_END();
}

int test_ai_context_clamp_lines_one(void) {
    TEST_BEGIN();
    ASSERT_EQ(ai_context_clamp_lines(1), 1);
    TEST_END();
}

int test_ai_context_clamp_lines_in_range(void) {
    TEST_BEGIN();
    ASSERT_EQ(ai_context_clamp_lines(999), 999);
    ASSERT_EQ(ai_context_clamp_lines(1000), 1000);
    ASSERT_EQ(ai_context_clamp_lines(49999), 49999);
    TEST_END();
}

int test_ai_context_clamp_lines_max_boundary(void) {
    TEST_BEGIN();
    ASSERT_EQ(ai_context_clamp_lines(50000), 50000);
    TEST_END();
}

int test_ai_context_clamp_lines_above_max(void) {
    TEST_BEGIN();
    ASSERT_EQ(ai_context_clamp_lines(50001), 50000);
    ASSERT_EQ(ai_context_clamp_lines(INT_MAX), 50000);
    TEST_END();
}

/* --- ai_context_buf_size tests --- */

int test_ai_context_buf_size_typical(void) {
    TEST_BEGIN();
    /* 1000 lines * (80*TERM_CELL_TEXT_MAX + 1) + 1: a base and 16 marks per cell */
    ASSERT_EQ(ai_context_buf_size(1000, 80), (size_t)1000 * (80u * (size_t)TERM_CELL_TEXT_MAX + 1u) + 1u);
    TEST_END();
}

int test_ai_context_buf_size_cols_floor(void) {
    TEST_BEGIN();
    /* cols <= 0 should use the 80-column floor */
    size_t at80 = ai_context_buf_size(1000, 80);
    ASSERT_EQ(ai_context_buf_size(1000, 0), at80);
    ASSERT_EQ(ai_context_buf_size(1000, -1), at80);
    ASSERT_EQ(ai_context_buf_size(1000, -500), at80);
    TEST_END();
}

int test_ai_context_buf_size_monotonic(void) {
    TEST_BEGIN();
    size_t prev = ai_context_buf_size(1, 80);
    int counts[] = {1, 10, 100, 1000, 5000, 10000, 50000};
    for (size_t i = 1; i < sizeof(counts) / sizeof(counts[0]); i++) {
        size_t cur = ai_context_buf_size(counts[i], 80);
        ASSERT_TRUE(cur >= prev);
        prev = cur;
    }
    TEST_END();
}

int test_ai_context_buf_size_ceiling(void) {
    TEST_BEGIN();
    /* 50000 * 501 + 1 = 25,050,001 bytes, far above the 8MB ceiling */
    size_t sz = ai_context_buf_size(50000, 500);
    ASSERT_EQ(sz, AI_CONTEXT_BYTES_MAX);
    TEST_END();
}

int test_ai_context_buf_size_never_zero(void) {
    TEST_BEGIN();
    ASSERT_TRUE(ai_context_buf_size(-1, -1) != 0);
    ASSERT_TRUE(ai_context_buf_size(0, 0) != 0);
    ASSERT_TRUE(ai_context_buf_size(1, 1) != 0);
    ASSERT_TRUE(ai_context_buf_size(INT_MAX, INT_MAX) != 0);
    ASSERT_TRUE(ai_context_buf_size(INT_MAX, 80) != 0);
    ASSERT_TRUE(ai_context_buf_size(1, INT_MAX) != 0);
    ASSERT_TRUE(ai_context_buf_size(INT_MIN, INT_MIN) != 0);
    TEST_END();
}

int test_ai_context_buf_size_no_overflow(void) {
    TEST_BEGIN();
    /* Large-but-in-range inputs must not wrap around to a tiny value;
     * the result must always be clamped sanely within the ceiling. */
    size_t sz = ai_context_buf_size(INT_MAX, INT_MAX);
    ASSERT_TRUE(sz <= AI_CONTEXT_BYTES_MAX);
    ASSERT_TRUE(sz > 0);
    TEST_END();
}

int test_ai_context_buf_size_utf8_worst_case(void) {
    TEST_BEGIN();
    ASSERT_TRUE(ai_context_buf_size(10, 80) >= (size_t)10 * (80u * (size_t)TERM_CELL_TEXT_MAX + 1u) + 1u);
    ASSERT_TRUE(ai_context_buf_size(1, 1) >= (size_t)6);
    ASSERT_EQ(ai_context_buf_size(AI_CONTEXT_LINES_MAX, 1000), AI_CONTEXT_BYTES_MAX);
    TEST_END();
}

/* --- ai_conv_add / ai_msg_set_content overflow preservation --- */

int test_ai_conv_add_preserves_large_content(void) {
    TEST_BEGIN();
    AiConversation conv;
    ai_conv_init(&conv, "test-model");

    size_t len = 3 * AI_MSG_MAX;
    char *s = (char *)malloc(len + 1);
    ASSERT_NOT_NULL(s);
    memset(s, 'x', len);
    s[len] = '\0';
    const char *marker = "TAIL-MARKER-7";
    size_t mlen = strlen(marker);
    memcpy(s + len - mlen, marker, mlen);

    int rc = ai_conv_add(&conv, AI_ROLE_SYSTEM, s);
    ASSERT_EQ(rc, 0);
    ASSERT_EQ((int)strlen(ai_msg_content(&conv.messages[0])), (int)len);
    ASSERT_TRUE(strstr(ai_msg_content(&conv.messages[0]), marker) != NULL);
    ASSERT_EQ((int)conv.messages[0].content_len, (int)len);

    free(s);
    ai_conv_reset(&conv);
    TEST_END();
}

/* --- ai_conv_set_system --- */

int test_ai_conv_set_system_preserves_tail(void) {
    TEST_BEGIN();
    AiConversation conv;
    ai_conv_init(&conv, "test-model");
    ai_conv_add(&conv, AI_ROLE_SYSTEM, "old");
    ai_conv_add(&conv, AI_ROLE_USER, "hi");

    size_t len = 3 * AI_MSG_MAX;
    char *s = (char *)malloc(len + 1);
    ASSERT_NOT_NULL(s);
    memset(s, 'y', len);
    s[len] = '\0';
    const char *marker = "TAIL-MARKER-8";
    size_t mlen = strlen(marker);
    memcpy(s + len - mlen, marker, mlen);

    int rc = ai_conv_set_system(&conv, s);
    ASSERT_EQ(rc, 0);
    ASSERT_EQ(conv.msg_count, 2);
    ASSERT_EQ((int)conv.messages[0].role, (int)AI_ROLE_SYSTEM);
    ASSERT_TRUE(strstr(ai_msg_content(&conv.messages[0]), marker) != NULL);
    ASSERT_EQ((int)strlen(ai_msg_content(&conv.messages[0])), (int)len);
    ASSERT_STR_EQ(ai_msg_content(&conv.messages[1]), "hi");

    free(s);
    ai_conv_reset(&conv);
    TEST_END();
}

int test_ai_conv_set_system_shrink_clears_overflow(void) {
    TEST_BEGIN();
    AiConversation conv;
    ai_conv_init(&conv, "test-model");
    ai_conv_add(&conv, AI_ROLE_SYSTEM, "old");

    size_t len = 3 * AI_MSG_MAX;
    char *s = (char *)malloc(len + 1);
    ASSERT_NOT_NULL(s);
    memset(s, 'z', len);
    s[len] = '\0';
    ai_conv_set_system(&conv, s);
    free(s);

    int rc = ai_conv_set_system(&conv, "small");
    ASSERT_EQ(rc, 0);
    ASSERT_STR_EQ(ai_msg_content(&conv.messages[0]), "small");
    ASSERT_NULL(conv.messages[0].content_overflow);
    ASSERT_EQ((int)conv.messages[0].content_len, 5);

    ai_conv_reset(&conv);
    TEST_END();
}

int test_ai_conv_set_system_rejects_invalid(void) {
    TEST_BEGIN();
    ASSERT_EQ(ai_conv_set_system(NULL, "x"), -1);

    AiConversation conv;
    ai_conv_init(&conv, "test-model");
    ASSERT_EQ(ai_conv_set_system(&conv, "x"), -1); /* empty conversation */

    ai_conv_add(&conv, AI_ROLE_SYSTEM, "sys");
    ASSERT_EQ(ai_conv_set_system(&conv, NULL), -1);

    ai_conv_reset(&conv);
    ai_conv_add(&conv, AI_ROLE_USER, "not-system");
    ASSERT_EQ(ai_conv_set_system(&conv, "x"), -1);
    ASSERT_STR_EQ(ai_msg_content(&conv.messages[0]), "not-system");

    ai_conv_reset(&conv);
    TEST_END();
}

/* --- ai_build_request_body_ex with large system prompt --- */

int test_ai_build_body_large_system_prompt(void) {
    TEST_BEGIN();
    AiConversation conv;
    ai_conv_init(&conv, "claude-sonnet-4-6");

    size_t len = 3 * AI_MSG_MAX;
    char *s = (char *)malloc(len + 1);
    ASSERT_NOT_NULL(s);
    memset(s, 'w', len);
    s[len] = '\0';
    const char *marker = "TAIL-MARKER-9";
    size_t mlen = strlen(marker);
    memcpy(s + len - mlen, marker, mlen);

    ai_conv_add(&conv, AI_ROLE_SYSTEM, s);
    ai_conv_add(&conv, AI_ROLE_USER, "hello");
    free(s);

    char *buf = (char *)malloc(AI_BODY_MAX);
    ASSERT_NOT_NULL(buf);
    size_t n = ai_build_request_body_ex(&conv, NULL, buf, AI_BODY_MAX, 1, "anthropic");
    ASSERT_TRUE(n > 0);
    ASSERT_TRUE(strstr(buf, "TAIL-MARKER-9") != NULL);

    free(buf);
    ai_conv_reset(&conv);
    TEST_END();
}
