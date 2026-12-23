/* tests/test_ai_stream_end.c -- what counts as the end of a streamed reply. */
#include "test_framework.h"
#include "ai_stream_end.h"

int test_ai_stream_end_openai_markers(void)
{
    TEST_BEGIN();
    ASSERT_EQ(ai_stream_line_is_end("[DONE]"), 1);
    static const char *const reasons[] = {
        "stop", "length", "tool_calls", "content_filter", "function_call",
        "insufficient_system_resource"
    };
    for (size_t i = 0; i < sizeof(reasons) / sizeof(reasons[0]); i++) {
        char line[160];
        snprintf(line, sizeof(line),
                 "{\"choices\":[{\"index\":0,\"delta\":{},\"finish_reason\":\"%s\"}]}",
                 reasons[i]);
        ASSERT_EQ(ai_stream_line_is_end(line), 1);
    }
    ASSERT_EQ(ai_stream_line_is_end(
        "{ \"choices\" : [ { \"finish_reason\" : \"stop\" } ] }"), 1);
    TEST_END();
}

int test_ai_stream_end_anthropic_markers(void)
{
    TEST_BEGIN();
    ASSERT_EQ(ai_stream_line_is_end("{\"type\":\"message_stop\"}"), 1);
    static const char *const reasons[] = {
        "end_turn", "max_tokens", "stop_sequence", "tool_use", "pause_turn",
        "refusal", "model_context_window_exceeded"
    };
    for (size_t i = 0; i < sizeof(reasons) / sizeof(reasons[0]); i++) {
        char line[160];
        snprintf(line, sizeof(line),
                 "{\"type\":\"message_delta\",\"delta\":{\"stop_reason\":\"%s\"}}",
                 reasons[i]);
        ASSERT_EQ(ai_stream_line_is_end(line), 1);
    }
    TEST_END();
}

int test_ai_stream_end_not_an_end(void)
{
    TEST_BEGIN();
    ASSERT_EQ(ai_stream_line_is_end(NULL), 0);
    ASSERT_EQ(ai_stream_line_is_end(""), 0);
    ASSERT_EQ(ai_stream_line_is_end(
        "{\"choices\":[{\"delta\":{\"content\":\"hi\"},\"finish_reason\":null}]}"), 0);
    ASSERT_EQ(ai_stream_line_is_end(
        "{\"choices\":[{\"delta\":{},\"finish_reason\":\"\"}]}"), 0);
    /* the words inside the reply's own text are not a marker */
    ASSERT_EQ(ai_stream_line_is_end(
        "{\"choices\":[{\"delta\":{\"content\":\"finish_reason stop message_stop [DONE]\"}}]}"), 0);
    ASSERT_EQ(ai_stream_line_is_end(
        "{\"type\":\"message_delta\",\"delta\":{\"stop_reason\":null}}"), 0);
    ASSERT_EQ(ai_stream_line_is_end("{\"type\":\"content_block_stop\"}"), 0);
    ASSERT_EQ(ai_stream_line_is_end("{\"type\":\"message_start\",\"message\":{\"stop_reason\":null}}"), 0);
    /* a line cut off by the close is not whole JSON */
    ASSERT_EQ(ai_stream_line_is_end("{\"choices\":[{\"finish_reason\":\"st"), 0);
    TEST_END();
}

int test_ai_stream_end_round(void)
{
    TEST_BEGIN();
    ASSERT_EQ(ai_stream_round_end(0, 200, 1), AI_ROUND_OK);
    ASSERT_EQ(ai_stream_round_end(-1, 200, 1), AI_ROUND_OK_READ_FAILED);
    ASSERT_EQ(ai_stream_round_end(0, 200, 0), AI_ROUND_LOST);   /* clean close, cut */
    ASSERT_EQ(ai_stream_round_end(-1, 200, 0), AI_ROUND_LOST);
    ASSERT_EQ(ai_stream_round_end(0, 500, 0), AI_ROUND_FAILED);
    ASSERT_EQ(ai_stream_round_end(0, 401, 1), AI_ROUND_FAILED);
    ASSERT_EQ(ai_stream_round_end(-1, 0, 0), AI_ROUND_FAILED);
    TEST_END();
}
