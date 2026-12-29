/* The mouse over the terminal: selection and copy, right-click paste hold,
 * xterm mouse reporting and the AI command bar's tooltip. */
#ifdef _WIN32

#include "window_internal.h"
#include "dlog.h"
#include <string.h>
#include <stdlib.h>
#include "clipboard.h"
#include "ns_font.h"
#include "ns_scale.h"
#include "ns_tokens.h"
#include "ns_tip.h"
#include "ns_hover.h"
#include "ns_type.h"
#include <windowsx.h>  /* GET_X_LPARAM, GET_Y_LPARAM */

/* The AI command bar's tooltip: created on the first hover over a bar, torn
 * down whenever the theme or the DPI changes (origin_tip_destroy). */
#define ORIGIN_TIP_ID 1
HWND    g_origin_tip = NULL;
static NsHover g_origin_hover = { -1, -1 };
static RECT    g_origin_tip_rc = { 0, 0, 0, 0 };   /* where the tip's rectangle was last put */

/* Right-click paste hold in progress, and the session it began in: a tab
 * switch before the timer fires must not paste into the new tab. */
RclickPaste g_rclick;
void       *g_rclick_session = NULL;

/* Ends a hold: release, focus loss, deactivation, tab change or destruction. */
/* True while the right button is really down. GetKeyState is this thread's
 * logical state: press in the terminal, drag out and release over another
 * program and we never see the release, so it stays "down". The physical
 * state (GetAsyncKeyState, the left button when the buttons are swapped)
 * catches that. */
bool rclick_button_still_down(void)
{
    int phys = GetSystemMetrics(SM_SWAPBUTTON) ? VK_LBUTTON : VK_RBUTTON;
    return (GetKeyState(VK_RBUTTON) & 0x8000) &&
           (GetAsyncKeyState(phys) & 0x8000);
}

/* The terminal is drawn in hwnd itself; the AI panel, scrollbar and tab bar
 * are child windows, so a pointer over one of them is not over the terminal. */
bool rclick_cursor_over_terminal(HWND hwnd)
{
    POINT pt;
    if (!GetCursorPos(&pt)) return false;
    return WindowFromPoint(pt) == hwnd;
}

/* Whether a program has the mouse for the active tab (Shift ignored). */
int rclick_reporting_now(void)
{
    Session *rs = g_active_session;
    return rs && rs->term &&
           mouse_reporting(&rs->term->mouse, rs->term->scrollback_offset == 0);
}

void rclick_paste_abort(HWND hwnd)
{
    rclick_paste_cancel(&g_rclick);
    g_rclick_session = NULL;
    if (hwnd) KillTimer(hwnd, IDT_RCLICK_PASTE);
}

/* The session whose terminal drag holds the mouse capture, or NULL. A tab
 * switch or close mid-drag ends that drag and releases the capture through
 * it (spec section 2.5). */
Session *g_drag_session = NULL;

/* The button that owns that drag, MK_LBUTTON or MK_MBUTTON (0 with no drag).
 * The other button's press is ignored and its release does not end the drag,
 * so a left drag is not hijacked by a stray middle click. */
int g_drag_button = 0;

/* The last press in the terminal, from either message, so the next press can
 * continue the click cycle 1, 2, 3, 1, ... (spec section 1). A Shift or
 * middle-click extend is not a press of the cycle and leaves it alone. */
LastPress g_last_press = { 0, 0, 0, 0 };

/* ---- Terminal selection (spec 2026-10-20-putty-selection-design.md 2.7) ---- */

/* End the drag that holds the capture. Forget it first, so the
 * WM_CAPTURECHANGED that ReleaseCapture() sends synchronously finds no drag;
 * then release only if this window still holds the capture. */
void end_terminal_drag(HWND hwnd)
{
    g_drag_session = NULL;
    g_drag_button = 0;
    /* A reported button still held keeps the capture; its release gives it up. */
    if (g_active_session && g_active_session->mouse.buttons_down != 0) return;
    if (hwnd && GetCapture() == hwnd) ReleaseCapture();
}

/* selection_sync() for one session, plus the window's side of it: say why a
 * selection was cleared, end a drag the terminal ended (an epoch change),
 * and repaint when a highlight went away. Returns true when it cleared. */
bool sync_selection(HWND hwnd, Session *s)
{
    if (!s || !s->term || (!s->sel.valid && !s->sel.active)) return false;
    const Terminal *t = s->term;
    bool epoch_changed = s->sel.epoch != t->epoch;
    bool recycled = !epoch_changed && s->sel.end.line < t->lines_recycled;
    bool was_active = s->sel.active;
    if (!selection_sync(&s->sel, t)) return false;
    if (s->sel.valid || s->sel.active) return false;      /* only trimmed */
    DLOG(DLOG_GENERAL, DLOG_DEBUG, s->log_id, "sel.clear", "reason=%s",
         epoch_changed ? "epoch" : (recycled ? "recycled" : "stale"));
    if (was_active && g_drag_session == s) end_terminal_drag(hwnd);
    if (s == g_active_session) force_full_terminal_repaint(hwnd, s->term);
    return true;
}

/* Copy a session's terminal selection to the clipboard. It never touches
 * the clipboard for an empty copy (a click, or a selection of blanks), and
 * never copies a selection the output has since written over. */
bool copy_terminal_selection(HWND hwnd, Session *s)
{
    if (!s || !s->term) return false;
    (void)sync_selection(hwnd, s);
    if (!s->sel.valid) return false;
    size_t n = 0;
    char *text = selection_copy_text(&s->sel, s->term, &n);
    bool ok = n > 0 && clip_copy_utf8(hwnd, text, n) != 0;
    if (ok) {
        int lines = 1;
        for (size_t i = 0; i + 1 < n; i++)
            if (text[i] == '\r' && text[i + 1] == '\n') lines++;
        DLOG(DLOG_GENERAL, DLOG_DEBUG, s->log_id, "sel.copy", "lines=%d bytes=%zu",
             lines, n);
    }
    free(text);
    return ok;
}

static bool sel_point_same(SelPoint a, SelPoint b)
{
    return a.line == b.line && a.col == b.col;
}

/* The press in the terminal: clear what was selected, take the capture and
 * start a selection of `clicks` (1 cell, 2 word, 3 line) at client pixel
 * (px, py). px has the left margin already taken off. */
void start_terminal_drag(HWND hwnd, Session *s, int px, int py, int clicks, bool block)
{
    if (s->sel.valid || s->sel.active)
        DLOG(DLOG_GENERAL, DLOG_DEBUG, s->log_id, "sel.clear", "reason=%s", "click");
    if (g_drag_session && g_drag_session != s && g_drag_session->term)
        (void)selection_finish(&g_drag_session->sel, g_drag_session->term);
    g_drag_session = NULL;          /* a WM_CAPTURECHANGED from SetCapture finds no drag */
    if (GetCapture() != hwnd) SetCapture(hwnd);   /* may already hold a reported button's */
    g_drag_session = s;
    g_drag_button = MK_LBUTTON;
    int row = 0, col = 0;
    selection_pixel_to_cell(px, py, g_renderer.charWidth, g_renderer.charHeight,
                            g_tab_height, s->term->rows, s->term->cols, &row, &col);
    if (block && clicks == 1)       /* Alt+drag: a rectangle */
        selection_begin_block(&s->sel, s->term, row, col, px, py);
    else
        selection_begin(&s->sel, s->term, row, col, clicks, px, py);
    DLOG(DLOG_GENERAL, DLOG_DEBUG, s->log_id, "sel.begin", "line=%llu col=%d mode=%d",
         (unsigned long long)s->sel.anchor.line, s->sel.anchor.col, (int)s->sel.mode);
    force_full_terminal_repaint(hwnd, s->term);
}

/* Shift+click and middle-click: keep the selection, move its nearer end to
 * client pixel (px, py) and make it a live drag again, holding the capture
 * like start_terminal_drag(). `button` is the MK_ flag of the button held
 * (MK_LBUTTON for Shift+click, MK_MBUTTON for the middle one). px has the
 * left margin already taken off. */
void extend_terminal_drag_from(HWND hwnd, Session *s, int px, int py, int button)
{
    if (g_drag_session && g_drag_session != s && g_drag_session->term)
        (void)selection_finish(&g_drag_session->sel, g_drag_session->term);
    g_drag_session = NULL;          /* a WM_CAPTURECHANGED from SetCapture finds no drag */
    if (GetCapture() != hwnd) SetCapture(hwnd);   /* may already hold a reported button's */
    g_drag_session = s;
    g_drag_button = button;
    int row = 0, col = 0;
    selection_pixel_to_cell(px, py, g_renderer.charWidth, g_renderer.charHeight,
                            g_tab_height, s->term->rows, s->term->cols, &row, &col);
    /* With no selection of this epoch to extend, the call is a fresh press. */
    bool fresh = !s->sel.valid || s->sel.epoch != s->term->epoch;
    SelPoint old_start = s->sel.start, old_end = s->sel.end;
    selection_extend_from(&s->sel, s->term, row, col, px, py);
    if (fresh) {
        DLOG(DLOG_GENERAL, DLOG_DEBUG, s->log_id, "sel.begin", "line=%llu col=%d mode=%d",
             (unsigned long long)s->sel.anchor.line, s->sel.anchor.col, (int)s->sel.mode);
    } else {
        /* Which end the click moved; "none" when it landed inside the unit
         * already at that end (a word-mode click in the first word, say). */
        bool start_moved = !sel_point_same(old_start, s->sel.start);
        bool end_moved = !sel_point_same(old_end, s->sel.end);
        SelPoint moved = start_moved ? s->sel.start : s->sel.end;
        DLOG(DLOG_GENERAL, DLOG_DEBUG, s->log_id, "sel.extend",
             "moved=%s line=%llu col=%d mode=%d",
             start_moved ? "start" : (end_moved ? "end" : "none"),
             (unsigned long long)moved.line, moved.col, (int)s->sel.mode);
    }
    force_full_terminal_repaint(hwnd, s->term);
}

/* Extend the drag to client pixel (px, py), px less the left margin, and
 * repaint when the selection changed. */
void extend_terminal_drag(HWND hwnd, Session *s, int px, int py)
{
    int row = 0, col = 0;
    selection_pixel_to_cell(px, py, g_renderer.charWidth, g_renderer.charHeight,
                            g_tab_height, s->term->rows, s->term->cols, &row, &col);
    bool was_valid = s->sel.valid;
    SelPoint old_start = s->sel.start, old_end = s->sel.end;
    selection_extend(&s->sel, s->term, row, col, px, py,
                     GetSystemMetrics(SM_CXDRAG), GetSystemMetrics(SM_CYDRAG));
    if (s->sel.valid != was_valid || !sel_point_same(old_start, s->sel.start) ||
        !sel_point_same(old_end, s->sel.end))
        force_full_terminal_repaint(hwnd, s->term);
}

/* The click count for a terminal press at client (x, y), and the record of
 * it. A press within the double-click time and rectangle of the last one
 * continues the cycle (1 cell, 2 word, 3 line, then a cell again) whichever
 * message Windows delivered it as: CS_DBLCLKS turns every second press into
 * WM_LBUTTONDBLCLK, and its own rule differs from ours after the third.
 * The press is timed by when it was queued (GetMessageTime), so a real
 * double-click that sat behind a long paint still counts as one; a sent
 * message (the harness sends its clicks) has no message time of its own, so
 * it is timed by the clock when it arrives (spec section 5). */
int terminal_press_clicks(int x, int y)
{
    DWORD now = InSendMessage() ? GetTickCount() : (DWORD)GetMessageTime();
    bool within = g_last_press.count > 0 &&
        now - g_last_press.tick <= (DWORD)GetDoubleClickTime() &&
        abs(x - g_last_press.x) <= GetSystemMetrics(SM_CXDOUBLECLK) / 2 &&
        abs(y - g_last_press.y) <= GetSystemMetrics(SM_CYDOUBLECLK) / 2;
    int clicks = selection_click_count(g_last_press.count, within);
    g_last_press.tick = now;
    g_last_press.x = x;
    g_last_press.y = y;
    g_last_press.count = clicks;
    return clicks;
}

/* The release of `button` (MK_LBUTTON or MK_MBUTTON) ending a terminal drag:
 * the release point is the end, finish and copy, then let go of the capture.
 * Returns false when no drag was in progress or the other button owns it. */
bool release_terminal_drag(HWND hwnd, LPARAM lParam, int button)
{
    Session *ds = g_drag_session;
    if (!ds || g_drag_button != button) return false;
    if (ds->term && ds->sel.active) {
        /* The release point is the end: WM_MOUSEMOVE may not have
         * reported it. */
        extend_terminal_drag(hwnd, ds, GET_X_LPARAM(lParam) - g_left_margin,
                             GET_Y_LPARAM(lParam));
        if (selection_finish(&ds->sel, ds->term))
            (void)copy_terminal_selection(hwnd, ds);
        force_full_terminal_repaint(hwnd, ds->term);
    }
    /* Copy first, then release: ReleaseCapture() sends
     * WM_CAPTURECHANGED synchronously (spec section 2.7). */
    end_terminal_drag(hwnd);
    return true;
}

/* Timer 1's selection work: every tick, for every session, outside the poll
 * loop's io.ctx/CONN_IDLE gate, so a closed session's history still selects.
 * It scrolls the view towards a drag whose stored pointer is past an edge
 * and follows with the selection end. It also clears any selection the
 * terminal has made stale. */
void selection_tick(HWND hwnd)
{
    Session *d = g_drag_session;
    if (d && d->term && d->sel.active && d == g_active_session) {
        Terminal *t = d->term;
        int top = g_tab_height;
        int bottom = g_tab_height + t->rows * g_renderer.charHeight;
        int step = selection_autoscroll_step(d->sel.last_y, top, bottom,
                                             g_renderer.charHeight);
        if (step != 0) {
            int off = t->scrollback_offset - step;   /* above the top: back into history */
            int max_off = term_max_scroll_offset(t);
            if (off > max_off) off = max_off;
            if (off < 0) off = 0;
            if (off != t->scrollback_offset) {
                t->scrollback_offset = off;
                DLOG(DLOG_GENERAL, DLOG_DEBUG, d->log_id, "sel.scroll", "offset=%d", off);
                window_update_scrollbar(hwnd);
                force_full_terminal_repaint(hwnd, t);
            }
            extend_terminal_drag(hwnd, d, d->sel.last_x, d->sel.last_y);
        }
    }
    for (Session *s = g_session_list; s; s = s->next)
        (void)sync_selection(hwnd, s);
}

/* Copy the current selection to the clipboard: the AI panel's when its
 * message list has focus and a selection, else the active terminal's
 * (Edit > Copy, Ctrl+Shift+C). The terminal highlight stays. */
void do_copy(HWND hwnd)
{
    if (g_hwndAiChat && ai_chat_copy_selection(g_hwndAiChat)) return;
    if (!g_active_session) return;
    (void)copy_terminal_selection(hwnd, g_active_session);
}

/* ---- xterm mouse reporting (spec 2026-12-04-mouse-reporting-design.md) ---- */

/* Trace one event sent to the host. */
static void mouse_trace(const Session *s, const MouseEvent *ev, size_t len)
{
    DLOG(DLOG_TERM, DLOG_TRACE, s->log_id, "term.mouse_tx",
         "kind=%d button=%d row=%d col=%d len=%zu",
         (int)ev->kind, ev->button, ev->row, ev->col, len);
}

/* Give up the capture a reported press took, once no button is held and no
 * selection drag or splitter drag needs it. */
void mouse_release_capture(HWND hwnd, const Session *s)
{
    if (s->mouse.buttons_down == 0 && !g_drag_session && !g_ai_splitter_dragging &&
        hwnd && GetCapture() == hwnd)
        ReleaseCapture();
}

/* Tell the program every button it thinks is down is up (focus, capture,
 * tab or session lost), then let go of the capture. */
void mouse_release_all(HWND hwnd, Session *s)
{
    if (!s || !s->term || s->mouse.buttons_down == 0) return;
    char buf[MOUSE_REPORT_MAX];
    size_t n = mouse_report_release_all(&s->mouse, &s->term->mouse, buf, sizeof(buf));
    if (n > 0) {
        DLOG(DLOG_TERM, DLOG_TRACE, s->log_id, "term.mouse_tx",
             "kind=release_all len=%zu", n);
        session_send_bytes_to(hwnd, s, buf, n);
    }
    mouse_release_capture(hwnd, s);
}

/* The MouseEvent for a client-area point (x, y) of the active session. */
MouseEvent mouse_make_event(const Session *s, MouseEvKind kind, int button,
                                   int x, int y, bool ctrl)
{
    MouseEvent ev;
    memset(&ev, 0, sizeof(ev));
    ev.kind = kind;
    ev.button = button;
    ev.ctrl = ctrl;
    ev.alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
    selection_pixel_to_cell(x - g_left_margin, y, g_renderer.charWidth, g_renderer.charHeight,
                            g_tab_height, s->term->rows, s->term->cols, &ev.row, &ev.col);
    return ev;
}

/* Where an event goes; wParam's MK_SHIFT is the Shift state (the harness
 * posts its messages from another thread, so not GetKeyState). */
MouseRoute mouse_route_of(const Session *s, const MouseEvent *ev, WPARAM wParam)
{
    return mouse_route(&s->term->mouse, &s->mouse, ev, (wParam & MK_SHIFT) != 0,
                       s->term->alt_screen_active, s->term->scrollback_offset == 0);
}

/* Send a routed REPORT event: encode, write, trace, and keep the capture
 * while a reported button is held. An event the filters drop sends nothing
 * but is still swallowed by the caller. */
void mouse_send_event(HWND hwnd, Session *s, const MouseEvent *ev)
{
    char buf[MOUSE_REPORT_MAX];
    size_t n = mouse_report_event(&s->mouse, &s->term->mouse, ev, buf, sizeof(buf));
    if (n > 0) {
        mouse_trace(s, ev, n);
        session_send_bytes_to(hwnd, s, buf, n);
        /* Reported clicks are user activity: the idle timeout and the AI
         * keystroke guard must see them like keys and the wheel. */
        s->last_user_input_tick = s->last_term_input_tick = GetTickCount();
    }
    /* Take the capture once (SetCapture on the window that holds it would
     * send WM_CAPTURECHANGED to itself); give it back whenever no button is
     * held, whatever the event was (tracking can go off while one is). */
    if (ev->kind == MOUSE_EV_PRESS && s->mouse.buttons_down != 0 && !g_drag_session) {
        if (GetCapture() != hwnd) SetCapture(hwnd);
    } else {
        mouse_release_capture(hwnd, s);
    }
}

/* Margin geometry of the active terminal's view, shared by the paint and the
 * hit test. Returns the number of segments (0 without a terminal). */
int origin_margin_layout(const Terminal *term, TermOriginRun *runs,
                                int max_runs, int *n_runs, OriginBarSeg *segs,
                                int max_segs)
{
    *n_runs = term_origin_view_runs(term, runs, max_runs);
    return origin_bar_layout(runs, *n_runs, term->rows, g_tab_height,
                             g_renderer.charHeight, STROKE_HAIRLINE, segs,
                             max_segs);
}

int origin_bar_width(void)
{
    int bw = ns_scale(SP_XS, g_dpi);
    return bw > g_left_margin ? g_left_margin : bw;
}

void origin_tip_destroy(void)
{
    if (g_origin_tip) {
        if (IsWindow(g_origin_tip)) DestroyWindow(g_origin_tip);
        g_origin_tip = NULL;
    }
    SetRectEmpty(&g_origin_tip_rc);
    ns_hover_init(&g_origin_hover);
}

/* WM_MOUSEMOVE: track the bar under the cursor and keep the tooltip's one
 * rectangle on it. Never consumes the message. */
void origin_hover_update(HWND hwnd, int x, int y)
{
    int hit_id = -1;
    RECT bar = { 0, 0, 0, 0 };
    const Terminal *term = (g_active_session && g_active_session->term)
                               ? g_active_session->term : NULL;
    if (term && x >= 0 && x < g_left_margin) {
        TermOriginRun runs[64];
        OriginBarSeg segs[129];
        int nr = 0;
        int ns = origin_margin_layout(term, runs, 64, &nr, segs, 129);
        int h = origin_bar_hit(runs, nr, g_tab_height, g_renderer.charHeight,
                               STROKE_HAIRLINE, y);
        if (h >= 0) {
            hit_id = runs[h].id;
            for (int i = 0; i < ns; i++) {
                if (segs[i].run == h) {
                    bar.left = 0;
                    bar.right = origin_bar_width();
                    bar.top = segs[i].top;
                    bar.bottom = segs[i].bottom;
                    break;
                }
            }
        }
    }
    if (hit_id < 0) {
        /* No bar under the pointer: a visible tip must not outlive its bar. */
        if (g_origin_tip) origin_tip_destroy();
        else (void)ns_hover_leave(&g_origin_hover);
        return;
    }
    NsHoverChange ch = ns_hover_move(&g_origin_hover, hit_id);
    if (ch.changed && !g_origin_tip) {
        g_origin_tip = ns_tip_create(hwnd, g_dpi, ns_font(FONT_BODY, g_dpi),
                                     ns_tokens());
        if (g_origin_tip)
            (void)ns_tip_add_rect(g_origin_tip, hwnd, ORIGIN_TIP_ID, NULL,
                                  "Sent by the AI assistant");
    }
    /* The rectangle follows the bar even when the hovered id did not change
     * (the view moved under a still pointer); it is sent only when it moved. */
    if (g_origin_tip && !EqualRect(&bar, &g_origin_tip_rc)) {
        ns_tip_move_rect(g_origin_tip, hwnd, ORIGIN_TIP_ID, &bar);
        g_origin_tip_rc = bar;
    }
}

/* The tip's rectangle follows the bar it was set on, and the view can move
 * under a still pointer (a key, output, a tab switch): with a tip showing,
 * re-read the bar under the pointer, which hides the tip when it is gone. A
 * flag check when no tip is up (final review of 2026-12-12). */
void origin_tip_revalidate(HWND hwnd)
{
    if (!g_origin_tip) return;
    POINT pt;
    if (!GetCursorPos(&pt) || !ScreenToClient(hwnd, &pt)) {
        origin_tip_destroy();
        return;
    }
    origin_hover_update(hwnd, pt.x, pt.y);
}

#endif /* _WIN32 */
