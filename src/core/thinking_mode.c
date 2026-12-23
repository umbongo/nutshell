#include "thinking_mode.h"
#include "stick_scroll.h"

#include <string.h>

ThinkMode think_mode_next(ThinkMode m)
{
    switch (m) {
    case THINK_MODE_COLLAPSED: return THINK_MODE_COMPACT;
    case THINK_MODE_COMPACT:   return THINK_MODE_EXTENDED;
    case THINK_MODE_EXTENDED:  return THINK_MODE_OPEN;
    case THINK_MODE_OPEN:      return THINK_MODE_COLLAPSED;
    default:                   return THINK_MODE_COMPACT;
    }
}

ThinkMode think_mode_effective(ThinkPref pref, int streaming)
{
    switch (pref) {
    case THINK_PREF_COLLAPSED: return THINK_MODE_COLLAPSED;
    case THINK_PREF_COMPACT:   return THINK_MODE_COMPACT;
    case THINK_PREF_OPEN:      return THINK_MODE_OPEN;
    case THINK_PREF_EXTENDED:  return THINK_MODE_EXTENDED;
    default:
        return streaming ? THINK_MODE_EXTENDED : THINK_MODE_COLLAPSED;
    }
}

ThinkPref think_pref_from_mode(ThinkMode m)
{
    switch (m) {
    case THINK_MODE_COMPACT: return THINK_PREF_COMPACT;
    case THINK_MODE_EXTENDED: return THINK_PREF_EXTENDED;
    case THINK_MODE_OPEN:    return THINK_PREF_OPEN;
    default:                 return THINK_PREF_COLLAPSED;
    }
}

const char *think_pref_name(ThinkPref p)
{
    switch (p) {
    case THINK_PREF_COLLAPSED: return "collapsed";
    case THINK_PREF_COMPACT:   return "compact";
    case THINK_PREF_OPEN:      return "open";
    case THINK_PREF_EXTENDED:  return "extended";
    default:                   return "auto";
    }
}

ThinkPref think_pref_parse(const char *s)
{
    if (!s) return THINK_PREF_AUTO;
    if (strcmp(s, "collapsed") == 0) return THINK_PREF_COLLAPSED;
    if (strcmp(s, "compact") == 0)   return THINK_PREF_COMPACT;
    if (strcmp(s, "open") == 0)      return THINK_PREF_OPEN;
    if (strcmp(s, "extended") == 0)  return THINK_PREF_EXTENDED;
    return THINK_PREF_AUTO;
}

int think_mode_body_cap(ThinkMode m, int line_h, int open_cap)
{
    switch (m) {
    case THINK_MODE_COMPACT: return THINK_COMPACT_LINES * line_h;
    case THINK_MODE_EXTENDED: return THINK_EXTENDED_LINES * line_h;
    case THINK_MODE_OPEN:    return open_cap;
    default:                 return 0;
    }
}

int think_mode_follows_tail(ThinkMode m)
{
    return m == THINK_MODE_COMPACT || m == THINK_MODE_EXTENDED;
}

int think_mode_wheel_scrolls(ThinkMode m)
{
    return m == THINK_MODE_COMPACT || m == THINK_MODE_EXTENDED ||
           m == THINK_MODE_OPEN;
}

int think_box_settle_scroll(ThinkMode m, int stick, int scroll_y, int full_h,
                            int vis_h)
{
    if (!think_mode_wheel_scrolls(m)) return 0;
    return stick_scroll_on_layout(stick, scroll_y,
                                  think_compact_offset(full_h, vis_h));
}

int think_autoscroll_on_pref(int autoscroll, ThinkMode prev, ThinkPref pref)
{
    if (pref == THINK_PREF_COLLAPSED || prev == THINK_MODE_COLLAPSED) return 1;
    return autoscroll;
}

int think_wheel_takes(ThinkMode m, int streaming, int overflows,
                      unsigned now_ms, int thread_scrolled, unsigned last_ms)
{
    if (m == THINK_MODE_OPEN) return 1;
    if (m != THINK_MODE_COMPACT && m != THINK_MODE_EXTENDED) return 0;
    if (!streaming || !overflows) return 0;
    if (thread_scrolled && (unsigned)(now_ms - last_ms) < THINK_WHEEL_LATCH_MS)
        return 0;
    return 1;
}

int think_compact_offset(int full_h, int vis_h)
{
    return full_h > vis_h ? full_h - vis_h : 0;
}

int think_scroll_lines(int scroll_y, int lines, int line_h, int full_h, int body_h)
{
    int max_scroll = full_h - body_h;
    if (max_scroll <= 0) return scroll_y;
    int sy = scroll_y + lines * line_h;
    if (sy > max_scroll) sy = max_scroll;
    if (sy < 0) sy = 0;
    return sy;
}

int think_thumb(int vis_h, int full_h, int min_h, int scroll, int *y, int *h)
{
    if (vis_h <= 0 || full_h <= vis_h || !y || !h) return 0;
    const int max_scroll = full_h - vis_h;
    int th = (int)((long long)vis_h * vis_h / full_h);
    if (th < min_h) th = min_h;
    if (th > vis_h) th = vis_h;
    if (scroll > max_scroll) scroll = max_scroll;
    if (scroll < 0) scroll = 0;
    *y = (int)((long long)scroll * (vis_h - th) / max_scroll);
    *h = th;
    return 1;
}

int think_thumb_scroll(int vis_h, int full_h, int thumb_h, int y)
{
    const int max_scroll = full_h - vis_h;
    const int travel = vis_h - thumb_h;
    if (max_scroll <= 0 || travel <= 0 || y <= 0) return 0;
    if (y >= travel) return max_scroll;
    return (int)(((long long)y * max_scroll + travel / 2) / travel);
}

unsigned int think_mode_label_colour(const ThemeChatColors *chat, ThinkMode m)
{
    switch (m) {
    case THINK_MODE_COMPACT: return chat->thinking_compact;
    case THINK_MODE_EXTENDED: return chat->thinking_extended;
    case THINK_MODE_OPEN:    return chat->thinking_open;
    default:                 return chat->thinking_collapsed;
    }
}

unsigned int think_mode_pill_colour(const ThemeChatColors *chat, ThinkMode m)
{
    switch (m) {
    case THINK_MODE_COMPACT:  return chat->thinking_compact_pill;
    case THINK_MODE_EXTENDED: return chat->thinking_extended_pill;
    case THINK_MODE_OPEN:     return chat->thinking_open_pill;
    default:                  return chat->thinking_collapsed_pill;
    }
}

size_t think_trimmed_len(const char *s, size_t len)
{
    if (!s) return 0;
    while (len > 0) {
        char c = s[len - 1];
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n' &&
            c != '\f' && c != '\v')
            break;
        len--;
    }
    return len;
}
