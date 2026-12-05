#include "ai_header_layout.h"

static int nonneg(int v) { return v < 0 ? 0 : v; }

void ai_header_layout(const AiHeaderMeasure *m, AiHeaderLayout *out)
{
    if (!m || !out) return;

    int pad = nonneg(m->pad), gap = nonneg(m->gap);
    int buttons_w = nonneg(m->buttons_w), btn_h = nonneg(m->btn_h);
    int status_w = nonneg(m->status_w), min_status = nonneg(m->min_status_w);

    int left = m->header.x + pad;
    int right = m->header.x + m->header.w - pad;

    /* Buttons: flush against the right pad. */
    out->buttons.x = right - buttons_w;
    out->buttons.y = m->header.y + (m->header.h - btn_h) / 2;
    out->buttons.w = buttons_w;
    out->buttons.h = btn_h;
    if (buttons_w > 0) right = out->buttons.x - gap;

    int avail = nonneg(right - left);

    out->status.x = left;
    out->status.y = m->header.y;
    out->status.w = 0;
    out->status.h = m->header.h;
    out->status_shown = 0;
    out->status_clipped = 0;

    if (status_w <= 0) return;
    int sw = status_w < avail ? status_w : avail;
    if (sw < min_status || sw <= 0) return;
    out->status.w = sw;
    out->status_shown = 1;
    out->status_clipped = sw < status_w;
}

const char *ai_header_status_pick(const char *transient, const char *voice_cue,
                                  const char *activity_word)
{
    if (transient && transient[0]) return transient;
    if (voice_cue && voice_cue[0]) return voice_cue;
    if (activity_word && activity_word[0]) return activity_word;
    return NULL;
}
