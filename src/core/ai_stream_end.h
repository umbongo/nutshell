/* src/core/ai_stream_end.h -- has a streamed reply arrived whole? */
#ifndef NUTSHELL_AI_STREAM_END_H
#define NUTSHELL_AI_STREAM_END_H

/* How one round of a streamed request ended. */
typedef enum {
    AI_ROUND_OK,                /* the end arrived, the read closed cleanly */
    AI_ROUND_OK_READ_FAILED,    /* the read failed after the end: nothing lost */
    AI_ROUND_LOST,              /* 2xx, but no end marker: the reply is cut */
    AI_ROUND_FAILED             /* transport failure or a non-2xx status */
} AiRoundEnd;

/* Does one stream line (the text after "data: ") end a reply? "[DONE]", a
 * non-empty choices[].finish_reason (OpenAI, DeepSeek, Moonshot, Gemini and
 * compatible servers), or Anthropic's message_stop or message_delta with a
 * stop_reason. 0 for anything else, NULL or text that is not whole JSON. */
int ai_stream_line_is_end(const char *json);

/* rc is the read's result (0: the server closed cleanly), status the HTTP
 * status, saw_end whether ai_stream_line_is_end() matched any line. */
AiRoundEnd ai_stream_round_end(int rc, int status, int saw_end);

#endif
