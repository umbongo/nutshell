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

size_t ai_window_title(const char *session_name, char *out, size_t cap)
{
    if (!out || cap == 0) return 0;
    static const char base[] = "AI Assist";
    size_t n = 0;
    for (const char *p = base; *p && n + 1 < cap; p++) out[n++] = *p;
    if (session_name && session_name[0] && n == sizeof(base) - 1) {
        static const char sep[] = " - ";
        for (const char *p = sep; *p && n + 1 < cap; p++) out[n++] = *p;
        size_t start = n;
        for (const char *p = session_name; *p && n + 1 < cap; p++) out[n++] = *p;
        /* Cut mid-character: back up to the lead byte and drop it. */
        if (session_name[n - start] != '\0') {
            while (n > start && ((unsigned char)out[n - 1] & 0xC0) == 0x80) n--;
            if (n > start && ((unsigned char)out[n - 1] & 0x80)) n--;
        }
    }
    out[n] = '\0';
    return n;
}
