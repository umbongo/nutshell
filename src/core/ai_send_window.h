/* src/core/ai_send_window.h -- the send marker: which part of a long
 * conversation is sent (spec 2026-12-05 section 6.2).
 *
 * Messages 1 .. sent_from - 1 stay in the conversation and on screen but are
 * not sent. The marker only moves forward, one turn start at a time, when the
 * request nears the model's context limit (85 %) or the request body limit,
 * and stops under 70 %. */
#ifndef AI_SEND_WINDOW_H
#define AI_SEND_WINDOW_H

#include <stddef.h>
#include "ai_prompt.h"

#define AI_SEND_HIGH_PCT 85
#define AI_SEND_LOW_PCT  70
#define AI_CONTEXT_LIMIT_FALLBACK 128000
#define AI_SEND_DIVIDER_TEXT "Earlier messages are no longer sent to the AI (context limit)."

typedef struct {
    int context_limit;     /* ai_model_context_limit(model); 0 = unknown, uses 128,000 */
    size_t snapshot_len;   /* the frozen snapshot the request carries */
    const char *provider;  /* for runcmd_request_estimate */
    size_t tools_json_len; /* the tools array the request offers */
    size_t body_max;       /* AI_BODY_MAX in the product */
} AiSendBudget;

/* 1 when message i is the start of a turn: a USER message the user typed
 * (not a Nutshell note) at i >= 1. */
int ai_conv_is_turn_start(const AiConversation *conv, int i);

/* ai_context_estimate_tokens_ex over the sent part, times input_ratio_pm / 1000
 * when that is above 1000 (a provider that counts more than we estimate). */
int ai_send_scaled_tokens(const AiConversation *conv, size_t snapshot_len);

/* Move conv->sent_from forward when the request is over 85 % of the context
 * limit or of body_max; stop at the first turn start under 70 % of both, never
 * past the newest turn's start. When the system message plus the newest turn
 * alone exceed 100 % the marker stays. Returns 1 when sent_from moved. */
int ai_send_window_advance(AiConversation *conv, const AiSendBudget *b);

#endif
