/* src/core/mouse_report.c -- xterm mouse reporting: modes, routing, encoding. */
#include "mouse_report.h"

#include <stdio.h>
#include <string.h>

#define BTN_MOTION 32
#define BTN_ALT    8
#define BTN_CTRL   16
#define BTN_WHEEL  64
#define BTN_NONE   3     /* default-encoding release, and motion with no button */
#define DEFAULT_MAX_CELL 223

void mouse_modes_reset(MouseModes *m, bool alt_scroll_default)
{
    m->tracking = MOUSE_TRACK_NONE;
    m->sgr = false;
    m->utf8 = false;
    m->urxvt = false;
    m->alt_scroll = alt_scroll_default;
}

bool mouse_modes_set(MouseModes *m, int mode, bool set)
{
    MouseTracking tr;
    switch (mode) {
    case 9:    tr = MOUSE_TRACK_X10;    break;
    case 1000: tr = MOUSE_TRACK_NORMAL; break;
    case 1002: tr = MOUSE_TRACK_BUTTON; break;
    case 1003: tr = MOUSE_TRACK_ANY;    break;
    case 1001: return true;                 /* accepted and ignored */
    case 1005: m->utf8 = set;       return true;
    case 1006: m->sgr = set;        return true;
    case 1007: m->alt_scroll = set; return true;
    case 1015: m->urxvt = set;      return true;
    default:   return false;
    }
    m->tracking = set ? tr : MOUSE_TRACK_NONE;
    return true;
}

bool mouse_reporting(const MouseModes *m, bool live_view)
{
    return live_view && m->tracking != MOUSE_TRACK_NONE;
}

MouseRoute mouse_route(const MouseModes *m, const MouseTracker *t, const MouseEvent *ev,
                       bool shift, bool alt_screen, bool live_view)
{
    bool rep = mouse_reporting(m, live_view) && !shift;

    switch (ev->kind) {
    case MOUSE_EV_RELEASE:
        if (ev->button >= 0 && ev->button < 32 &&
            (t->buttons_down & (1u << ev->button)))
            return MOUSE_ROUTE_REPORT;
        return MOUSE_ROUTE_LOCAL;
    case MOUSE_EV_MOTION:
        if (t->buttons_down != 0) return MOUSE_ROUTE_REPORT;
        if (rep && m->tracking == MOUSE_TRACK_ANY) return MOUSE_ROUTE_REPORT;
        return MOUSE_ROUTE_LOCAL;
    case MOUSE_EV_PRESS:
        return rep ? MOUSE_ROUTE_REPORT : MOUSE_ROUTE_LOCAL;
    case MOUSE_EV_WHEEL:
        if (rep) return MOUSE_ROUTE_REPORT;
        if (alt_screen && m->alt_scroll && m->tracking == MOUSE_TRACK_NONE && !shift)
            return MOUSE_ROUTE_ARROWS;
        return MOUSE_ROUTE_LOCAL;
    }
    return MOUSE_ROUTE_LOCAL;
}

/* Encodes one report of button code b at (row, col), 0-based. Returns the
 * length written, or 0 when it does not fit or is out of range. */
static size_t encode(const MouseModes *m, int b, bool release, int row, int col,
                     char *out, size_t cap)
{
    int x = col + 1, y = row + 1;
    if (m->sgr) {
        char buf[48];
        int n = snprintf(buf, sizeof(buf), "\x1b[<%d;%d;%d%c", b, x, y, release ? 'm' : 'M');
        if (n <= 0 || (size_t)n >= cap) return 0;
        memcpy(out, buf, (size_t)n);
        return (size_t)n;
    }
    if (release) {
        /* A release past the limit is sent at the limit, so the program
         * never keeps a button down. */
        if (col >= DEFAULT_MAX_CELL) col = DEFAULT_MAX_CELL - 1;
        if (row >= DEFAULT_MAX_CELL) row = DEFAULT_MAX_CELL - 1;
        x = col + 1;
        y = row + 1;
    }
    if (col < 0 || row < 0 || col >= DEFAULT_MAX_CELL || row >= DEFAULT_MAX_CELL) return 0;
    if (cap < 6) return 0;
    out[0] = '\x1b';
    out[1] = '[';
    out[2] = 'M';
    out[3] = (char)(32 + b);
    out[4] = (char)(32 + x);
    out[5] = (char)(32 + y);
    return 6;
}

static int lowest_button(unsigned bits)
{
    int i;
    for (i = 0; i < 32; i++)
        if (bits & (1u << i)) return i;
    return -1;
}

size_t mouse_report_event(MouseTracker *t, const MouseModes *m, const MouseEvent *ev,
                          char *out, size_t cap)
{
    int b;
    bool release = false;
    bool x10 = (m->tracking == MOUSE_TRACK_X10);
    size_t n;

    if (m->tracking == MOUSE_TRACK_NONE) {
        mouse_tracker_forget(t);
        return 0;
    }

    switch (ev->kind) {
    case MOUSE_EV_PRESS:
        if (ev->button < 0 || ev->button > 2) return 0;
        b = ev->button;
        break;
    case MOUSE_EV_RELEASE:
        if (ev->button < 0 || ev->button > 2) return 0;
        t->buttons_down &= ~(1u << ev->button);   /* cleared even if nothing is sent */
        if (x10) return 0;
        b = m->sgr ? ev->button : BTN_NONE;
        release = true;
        break;
    case MOUSE_EV_WHEEL:
        if (ev->button < 0 || ev->button > 3) return 0;
        b = BTN_WHEEL + ev->button;
        break;
    case MOUSE_EV_MOTION: {
        int held;
        if (x10 || m->tracking == MOUSE_TRACK_NORMAL) return 0;
        held = lowest_button(t->buttons_down);
        if (held < 0 && m->tracking != MOUSE_TRACK_ANY) return 0;
        if (t->have_last && t->last_row == ev->row && t->last_col == ev->col) return 0;
        b = BTN_MOTION + (held < 0 ? BTN_NONE : held);
        break;
    }
    default:
        return 0;
    }

    if (!x10) {
        if (ev->alt) b += BTN_ALT;
        if (ev->ctrl) b += BTN_CTRL;
    }

    n = encode(m, b, release, ev->row, ev->col, out, cap);
    if (n == 0) return 0;

    if (ev->kind == MOUSE_EV_PRESS) t->buttons_down |= 1u << ev->button;
    t->last_row = ev->row;
    t->last_col = ev->col;
    if (release && !m->sgr) {
        /* The release went out at the limit (see encode): that is where the
         * program thinks the pointer is, so motion is deduplicated against it. */
        if (t->last_row >= DEFAULT_MAX_CELL) t->last_row = DEFAULT_MAX_CELL - 1;
        if (t->last_col >= DEFAULT_MAX_CELL) t->last_col = DEFAULT_MAX_CELL - 1;
    }
    t->have_last = true;
    return n;
}

size_t mouse_report_release_all(MouseTracker *t, const MouseModes *m, char *out, size_t cap)
{
    size_t total = 0;
    int row = t->have_last ? t->last_row : 0;
    int col = t->have_last ? t->last_col : 0;
    unsigned bits = t->buttons_down;
    int i;

    t->buttons_down = 0;
    if (m->tracking == MOUSE_TRACK_NONE || m->tracking == MOUSE_TRACK_X10) return 0;
    for (i = 0; i < 3; i++) {
        size_t n;
        if (!(bits & (1u << i))) continue;
        n = encode(m, m->sgr ? i : BTN_NONE, true, row, col, out + total, cap - total);
        total += n;
    }
    return total;
}

void mouse_tracker_forget(MouseTracker *t)
{
    t->buttons_down = 0;
    t->have_last = false;
}
