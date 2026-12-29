/* The terminal area: repaint requests, grid size, scrollbar, zoom, colours and
 * the window caption. */
#ifdef _WIN32

#include "window_internal.h"
#include "dlog.h"
#include <string.h>
#include "resource.h"
#include "caption_text.h"
#include "app_font.h"
#include "themed_button.h"
#include "custom_scrollbar.h"
#include "dpi_util.h"
#include "ai_dock.h"

/* Invalidate only the terminal area (below the tab strip), not the tabs.
 * `why` names the caller in the render "invalidate" log event. */
void invalidate_terminal_why(HWND hwnd, const char *why)
{
    RECT rc;
    GetClientRect(hwnd, &rc);
    rc.top = g_tab_height;
    DLOG(DLOG_RENDER, DLOG_TRACE, g_active_session ? g_active_session->log_id : 0u,
         "invalidate", "rect=%ld,%ld,%ld,%ld why=%s",
         (long)rc.left, (long)rc.top, (long)rc.right, (long)rc.bottom, why);
    InvalidateRect(hwnd, &rc, FALSE);
}

void invalidate_terminal(HWND hwnd)
{
    invalidate_terminal_why(hwnd, "other");
}

/* Force a full repaint: marks every terminal row dirty AND invalidates the
 * display-buffer shadow, so the next WM_PAINT redraws every cell. Use for
 * state transitions outside WM_SIZE — tab switch, disconnect, reconnect —
 * because InvalidateRect alone is not enough: the renderer's cell-level
 * dirty check would still skip cells that match the stale shadow. */
void force_full_terminal_repaint(HWND hwnd, Terminal *term)
{
    if (term) term_mark_all_dirty(term);
    dispbuf_invalidate(&g_renderer.dispbuf);
    DLOG(DLOG_RENDER, DLOG_TRACE, term ? term->log_id : 0u, "dispbuf.invalidate",
         "why=full_repaint force_all_rows=0");
    invalidate_terminal_why(hwnd, "full");
}

/* Send a size to the transport now and log it (resize.send, spec 6.2). */
static void session_resize_now(Session *s, int cols, int rows, const char *edge)
{
    DLOG(s->io.kind == SESSION_LOCAL ? DLOG_SHELL : DLOG_SSH, DLOG_DEBUG, s->log_id,
         "resize.send", "cols=%d rows=%d edge=%s", cols, rows, edge);
    (void)s->io.resize(s->io.ctx, cols, rows);
}

/* The one way the window asks a transport to change size. A bottom-anchored
 * session sends at once. A top-anchored one (ConPTY redraws from the top on
 * every size change) goes through the throttle: at most one resize per
 * PTY_RESIZE_INTERVAL_MS, the newest size winning; the held one goes out
 * from the poll tick (session_take_resize) or WM_EXITSIZEMOVE. */
void session_send_resize(Session *s, int cols, int rows)
{
    if (!s || !s->io.ctx || !s->io.resize) return;
    if (s->term && s->term->anchor == TERM_ANCHOR_TOP) {
        if (prt_request(&s->resize_thr, cols, rows, (unsigned)GetTickCount()))
            session_resize_now(s, cols, rows, "lead");
    } else {
        session_resize_now(s, cols, rows, "direct");
    }
}

/* Reflow the terminal to a new grid. False when it could not allocate: it
 * keeps its old size, and so must the far end. */
bool session_resize_term(Session *s, int cols, int rows, const char *why)
{
    if (!term_resize_why(s->term, rows, cols, why ? why : "size")) return false;
    term_mark_all_dirty(s->term);
    if (s == g_active_session) dispbuf_resize(&g_renderer.dispbuf, rows, cols);
    return true;
}

/* A local shell changes size: the terminal and ConPTY together. ConPTY
 * answers with a repaint of its whole screen, one line feed per row, so a
 * repaint drawn for more rows than the terminal has by then scrolls lines into
 * the scrollback a second time. What has already arrived is therefore read
 * first, at the size it was drawn for (the poll tick may not run during a
 * window drag). */
typedef struct { Session *s; const char *edge; } LocalResize;

static int local_resize_term(void *ctx, int cols, int rows)
{
    Session *s = ((const LocalResize *)ctx)->s;
    if (cols == s->term->cols && rows == s->term->rows) return 1;
    if (s->io.poll && s->io.poll(s->io.ctx, s->term, s->session_log) > 0)
        s->last_recv_tick = GetTickCount();
    return session_resize_term(s, cols, rows, s->resize_why);
}

static void local_resize_send(void *ctx, int cols, int rows)
{
    const LocalResize *lr = ctx;
    session_resize_now(lr->s, cols, rows, lr->edge);
}

static const PrtPair k_local_resize = { local_resize_term, local_resize_send };

/* Give a session the grid that fits the window. A local shell's terminal
 * takes it at the throttle's pace, the last size always; any other at once. */
void session_fit_grid(Session *s, int cols, int rows, const char *why)
{
    const bool same = (cols == s->term->cols && rows == s->term->rows);
    if (s->io.kind == SESSION_LOCAL && s->io.ctx && s->io.resize) {
        if (same && !s->resize_thr.sent_once) return;
        s->resize_why = why;
        LocalResize lr = { s, "lead" };
        (void)prt_pair_request(&s->resize_thr, cols, rows,
                               (unsigned)GetTickCount(), &k_local_resize, &lr);
    } else if (!same && session_resize_term(s, cols, rows, why)) {
        session_send_resize(s, cols, rows);
    }
}

/* Take the size the throttle held, once its interval has passed (flush: at
 * once). */
void session_take_resize(HWND hwnd, Session *s, int flush)
{
    if (!s || !s->io.ctx || !s->io.resize) return;
    unsigned now = (unsigned)GetTickCount();
    if (s->io.kind != SESSION_LOCAL) {
        int cols = 0, rows = 0;
        if (flush ? prt_flush(&s->resize_thr, now, &cols, &rows)
                  : prt_take(&s->resize_thr, now, &cols, &rows))
            session_resize_now(s, cols, rows, flush ? "flush" : "trail");
        return;
    }
    LocalResize lr = { s, flush ? "flush" : "trail" };
    if (prt_pair_take(&s->resize_thr, now, flush, &k_local_resize, &lr) &&
        s == g_active_session) {
        InvalidateRect(hwnd, NULL, FALSE);   /* the gutters moved too */
        window_update_scrollbar(hwnd);
    }
}

/* Why the next WM_SIZE resizes the terminal, for the term.resize log line
 * (why=). NULL means a system WM_SIZE ("size"); the synthetic SendMessage
 * sites below set it around the call and restore what was there. */
const char *g_size_why;

void send_size_why(HWND hwnd, const char *why)
{
    RECT rc;
    GetClientRect(hwnd, &rc);
    const char *saved = g_size_why;
    g_size_why = why;
    SendMessage(hwnd, WM_SIZE, SIZE_RESTORED, MAKELPARAM(rc.right, rc.bottom));
    g_size_why = saved;
}

/* Bring a session's terminal grid and remote PTY up to the current client
 * area. WM_SIZE only touches the active session, so this is needed whenever a
 * session becomes visible after the window may have changed size without it:
 * on tab switch, and when a connection completes (auth can take seconds and
 * WM_SIZE skips the PTY while io.ctx is NULL). No-op when nothing changed. */
void sync_session_grid(HWND hwnd, Session *s)
{
    if (!s || !s->term)
        return;

    /* GetClientRect reports 0x0 while the window is iconic; the helper
     * refuses to fit a grid to that and we keep the current one (see the
     * SIZE_MINIMIZED note in WM_SIZE). */
    RECT rc;
    GetClientRect(hwnd, &rc);
    const int ai_w = docked_panel_width(rc.right);
    int rows, cols;
    if (!ai_dock_terminal_grid(rc.right, rc.bottom, g_tab_height,
                               ai_w, CSB_WIDTH, g_left_margin,
                               g_renderer.charWidth, g_renderer.charHeight,
                               &rows, &cols))
        return;

    if (cols != s->term->cols || rows != s->term->rows)
        DLOG(DLOG_RENDER, DLOG_TRACE, s->log_id, "grid.sync",
             "rows_before=%d rows=%d cols_before=%d cols=%d client_w=%ld client_h=%ld",
             s->term->rows, rows, s->term->cols, cols, (long)rc.right, (long)rc.bottom);
    /* A resize that could not allocate leaves the terminal at its old size:
     * the display buffer and the remote end keep it too, and the next grid
     * sync tries again. */
    session_fit_grid(s, cols, rows, "sync");
}

/* ---- Caption: the program's title (OSC 0/2) after "Nutshell v<version> - " ---------- */

bool    g_issue_flash = false;       /* Mark Issue's caption is showing */
static Session *g_cap_session = NULL;       /* the pair the shown text was built from */
static uint32_t g_cap_seq     = 0;
static char    g_cap_text[512];             /* the text last set (or due) */
static bool    g_cap_have_text = false;

/* Rebuilds the caption from the active tab's title. Sets it only when the text
 * changed, or when force is set (the issue flash overwrote it). While the
 * flash shows, nothing is set. */
void window_caption_refresh(HWND hwnd, bool force)
{
    char text[512];
    const char *title = (g_active_session && g_active_session->term)
                            ? g_active_session->term->title : "";
    (void)caption_format(title, APP_VERSION, text, sizeof(text));
    g_cap_session = g_active_session;
    g_cap_seq = (g_active_session && g_active_session->term)
                    ? g_active_session->term->title_seq : 0u;
    if (g_issue_flash || !hwnd) return;
    if (!force && g_cap_have_text && strcmp(text, g_cap_text) == 0) return;
    wchar_t wide[512];
    int n = MultiByteToWideChar(CP_UTF8, 0, text, -1, wide, 512);
    if (n <= 0) return;
    /* The window class is ANSI, so SetWindowTextW would thunk through the code
     * page; DefWindowProcW stores the Unicode text and repaints the caption. */
    (void)DefWindowProcW(hwnd, WM_SETTEXT, 0, (LPARAM)wide);
    memcpy(g_cap_text, text, sizeof(g_cap_text));
    g_cap_have_text = true;
}

/* The poll tick: rebuild when the active tab or its title changed. */
void window_caption_tick(HWND hwnd)
{
    uint32_t seq = (g_active_session && g_active_session->term)
                       ? g_active_session->term->title_seq : 0u;
    if (g_active_session != g_cap_session || seq != g_cap_seq)
        window_caption_refresh(hwnd, false);
}

void apply_config_colors(void)
{
    /* g_theme is resolved in WM_CREATE before this window is ever painted
     * or apply_config_colors() is ever called (Design-System Foundation,
     * task 10) -- always use the theme's terminal colours, no raw-hex
     * config fallback needed. */
    unsigned int tfg = g_theme->terminal_fg;
    unsigned int tbg = g_theme->terminal_bg;
    g_renderer.defaultFg = RGB((tfg >> 16) & 0xFF, (tfg >> 8) & 0xFF, tfg & 0xFF);
    g_renderer.defaultBg = RGB((tbg >> 16) & 0xFF, (tbg >> 8) & 0xFF, tbg & 0xFF);
    for (Session *cs = g_session_list; cs; cs = cs->next)
        if (cs->term) term_set_default_colors(cs->term, tfg, tbg);
}

/* ---- Scrollbar helper ---------------------------------------------------- */

/* Sync the window's vertical scrollbar to the active terminal's state.
 * Scrollbar: top = oldest lines, bottom = newest (live view).
 * nPos = lines_count - rows - scrollback_offset  (first visible line index).
 *
 * Win64 note: SCROLLINFO fields are 32-bit (int/UINT) regardless of target
 * arch.  nTrackPos is an *output* field — SetScrollInfo ignores it. */
void window_update_scrollbar(HWND hwnd)
{
    if (!g_hwndScrollbar) return;

    const int vis_before = IsWindowVisible(g_hwndScrollbar) ? 1 : 0;

    if (!g_active_session || !g_active_session->term) {
        csb_set_range(g_hwndScrollbar, 0, 0, 1);
        csb_set_pos(g_hwndScrollbar, 0);
        if (IsWindowVisible(g_hwndScrollbar))
            ShowWindow(g_hwndScrollbar, SW_HIDE);
        DLOG(DLOG_RENDER, DLOG_TRACE, 0u, "scrollbar",
             "visible_before=%d visible=0 range=0 pos=0", vis_before);
        return;
    }

    Terminal *t = g_active_session->term;
    int total = t->lines_count;
    int rows  = (t->rows > 0) ? t->rows : 1;
    int nPos  = (total > rows) ? (total - rows - t->scrollback_offset) : 0;
    if (nPos < 0) nPos = 0;

    int nMax = (total > 1) ? (total - 1) : 0;
    csb_set_range(g_hwndScrollbar, 0, nMax, rows);
    csb_set_pos(g_hwndScrollbar, nPos);

    /* Auto show/hide: only display when content overflows */
    if (total > rows) {
        if (!IsWindowVisible(g_hwndScrollbar))
            ShowWindow(g_hwndScrollbar, SW_SHOWNOACTIVATE);
    } else {
        if (IsWindowVisible(g_hwndScrollbar))
            ShowWindow(g_hwndScrollbar, SW_HIDE);
    }
    DLOG(DLOG_RENDER, DLOG_TRACE, g_active_session->log_id, "scrollbar",
         "visible_before=%d visible=%d range=%d pos=%d", vis_before,
         total > rows ? 1 : 0, nMax, nPos);
    (void)hwnd;
}

/* ---- Zoom helper --------------------------------------------------------- */

/* Step to the next/previous discrete font size.
 * delta is +1 (zoom in / larger) or -1 (zoom out / smaller). */
void apply_zoom_size(HWND hwnd, int new_size)
{
    int cur = g_config->settings.font_size;
    if (new_size == cur)
        return;

    g_config->settings.font_size = new_size;
    renderer_free(&g_renderer);
    renderer_init(&g_renderer, g_config->settings.font, new_size,
                  get_window_dpi(hwnd));
    apply_config_colors();
    themed_apply_title_bar(hwnd, g_theme);
    origin_tip_destroy();

    /* Mark all rows dirty so the renderer repaints with the new font */
    if (g_active_session && g_active_session->term)
        term_mark_all_dirty(g_active_session->term);
    dispbuf_invalidate(&g_renderer.dispbuf);

    /* Send synthetic WM_SIZE so terminals resize to the new character grid. */
    send_size_why(hwnd, "zoom");
    invalidate_terminal(hwnd);
}

void apply_zoom(HWND hwnd, int delta)
{
    apply_zoom_size(hwnd, app_font_zoom(g_config->settings.font_size, delta));
}

#endif /* _WIN32 */
