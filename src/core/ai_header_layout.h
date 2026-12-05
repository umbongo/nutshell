#ifndef NUTSHELL_AI_HEADER_LAYOUT_H
#define NUTSHELL_AI_HEADER_LAYOUT_H

/*
 * ai_header_layout -- pure geometry for the AI panel's header row, laid out
 * so nothing the user needs to read is ever painted under something else:
 * the icon-button cluster sits at the right edge, and the status slot
 * (activity dot and/or text) starts at the left pad and takes its natural
 * width, narrowed to end a gap short of the buttons. The status is dropped
 * when that slot would be under `min_status_w`. Portable, no windows.h;
 * src/ui/ai_chat_view.c measures the text and paints into the rects this
 * returns.
 *
 * All inputs and outputs are device pixels in the header's own coordinate
 * space (the caller scales the SP_ and SZ_ sizes through ns_scale() first).
 */

#include "ns_layout.h"

#include <stddef.h>

typedef struct {
    NsRect header;     /* the header row, as ai_panel_layout() tiles it */
    int pad;           /* inset from the header's left and right edges */
    int gap;           /* between the status and the buttons */
    int buttons_w;     /* width of the whole button cluster; 0 = none */
    int btn_h;         /* height of a button */
    int status_w;      /* natural width of the status (dot + gap + text); 0 = nothing */
    int min_status_w;  /* a status slot narrower than this is dropped */
} AiHeaderMeasure;

typedef struct {
    NsRect buttons;        /* the cluster; w = 0 when there are none */
    NsRect status;         /* w = 0 when nothing to show or dropped */
    int    status_shown;   /* 1 when status holds a placed slot */
    int    status_clipped; /* 1 when status.w is narrower than status_w */
} AiHeaderLayout;

/* Places the two items: the buttons flush to the right pad, the status from
 * the left pad up to a gap short of the buttons. No two returned rects with
 * a non-zero size overlap. NULL `m` or `out` is a no-op; negative widths
 * count as 0. */
void ai_header_layout(const AiHeaderMeasure *m, AiHeaderLayout *out);

/* The text the header shows: the first non-empty of `transient` (a status
 * note), `voice_cue` (while recording or transcribing) and `activity_word`;
 * NULL when all are empty or NULL. */
const char *ai_header_status_pick(const char *transient, const char *voice_cue,
                                  const char *activity_word);

/* The undocked panel's window title: "AI Assist - <session_name>", or just
 * "AI Assist" when the name is NULL or empty. UTF-8, always NUL-terminated
 * and truncated to `cap` (a name cut mid-character is cut at a character
 * boundary). Returns the length written, 0 when out is NULL or cap is 0. */
size_t ai_window_title(const char *session_name, char *out, size_t cap);

#endif
