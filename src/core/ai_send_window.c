/* src/core/ai_send_window.c -- the send marker's advance rule. */
#include "ai_send_window.h"
#include "run_command.h"

int ai_conv_is_turn_start(const AiConversation *conv, int i)
{
    if (!conv || !conv->messages || i < 1 || i >= conv->msg_count) return 0;
    const AiMessage *m = &conv->messages[i];
    return m->role == AI_ROLE_USER && !m->nutshell_note;
}

int ai_send_scaled_tokens(const AiConversation *conv, size_t snapshot_len)
{
    int tok = ai_context_estimate_tokens_ex(conv, snapshot_len);
    if (conv && conv->input_ratio_pm > 1000) {
        long long scaled = (long long)tok * conv->input_ratio_pm / 1000;
        tok = scaled > 0x7fffffffLL ? 0x7fffffff : (int)scaled;
    }
    return tok;
}

/* Both measures for the current marker. */
static void measure(const AiConversation *conv, const AiSendBudget *b,
                    long long *tokens, long long *body)
{
    *tokens = ai_send_scaled_tokens(conv, b->snapshot_len);
    *body = b->body_max > 0
        ? (long long)runcmd_request_estimate(conv, b->provider, b->tools_json_len,
                                             b->snapshot_len)
        : 0;
}

int ai_send_window_advance(AiConversation *conv, const AiSendBudget *b)
{
    if (!conv || !b || conv->msg_count < 2) return 0;
    const long long limit = b->context_limit > 0 ? b->context_limit
                                                  : AI_CONTEXT_LIMIT_FALLBACK;
    const long long body_max = (long long)b->body_max;

    long long tok, body;
    measure(conv, b, &tok, &body);
    if (!(tok > limit * AI_SEND_HIGH_PCT / 100 ||
          (body_max > 0 && body > body_max * AI_SEND_HIGH_PCT / 100)))
        return 0;

    int newest = -1;
    for (int i = conv->msg_count - 1; i >= 1; i--)
        if (ai_conv_is_turn_start(conv, i)) { newest = i; break; }
    if (newest < 0) return 0;

    const int original = conv->sent_from;
    if (ai_conv_sent_start(conv) >= newest) return 0;

    /* the system message plus the newest turn alone: already over 100 %? */
    conv->sent_from = newest;
    measure(conv, b, &tok, &body);
    conv->sent_from = original;
    if (tok > limit || (body_max > 0 && body > body_max)) return 0;

    for (;;) {
        int cur = ai_conv_sent_start(conv);
        if (cur >= newest) break;
        int next = -1;
        for (int i = cur + 1; i <= newest; i++)
            if (ai_conv_is_turn_start(conv, i)) { next = i; break; }
        if (next < 0) break;
        conv->sent_from = next;
        measure(conv, b, &tok, &body);
        if (tok < limit * AI_SEND_LOW_PCT / 100 &&
            (body_max <= 0 || body < body_max * AI_SEND_LOW_PCT / 100))
            break;
    }
    return conv->sent_from != original;
}
