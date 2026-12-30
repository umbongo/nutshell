/* Session logs, and the debug log's Mark Issue and Open Debug Log Folder. */
#ifdef _WIN32

#include "window_internal.h"
#include "dlog.h"
#include "open_dir.h"
#include <string.h>
#include <errno.h>
#include <time.h>
#include "resource.h"
#include "log_format.h"
#include "log_open_error.h"
#include "private_file.h"
#include "cmd_policy.h"
#include "gdip_png.h"
#include "profile_kind.h"
#include "session_log.h"

static const char *APP_TITLE = "Nutshell v" APP_VERSION;

/* A session log for append, private to this user when Nutshell creates it
 * (src/core/private_file.h). Where the folder's volume would not take the
 * permissions the log is kept all the same, and the debug log says so once. */
static FILE *fopen_session_log(const char *path, unsigned log_id)
{
    static int said;
    int unrestricted = 0;
    FILE *f = private_fopen_append(path, &unrestricted);
    if (unrestricted && !said) {
        const int err = errno;
        said = 1;
        DLOG(DLOG_GENERAL, DLOG_WARN, log_id, "log.acl.none", "restricted=%d", 0);
        errno = err;
    }
    return f;
}

/* Open a timestamped session log file under log_dir.
 * name falls back to hostname (then "session") when empty.
 * Returns NULL if logging_enabled is false or on any error.
 * Caller is responsible for fclose(). */
FILE *open_session_log(Session *s, const char *name, const char *hostname)
{
    if (!g_config || !g_config->settings.logging_enabled) return NULL;

    /* Determine log directory — default to %APPDATA%\sshclient\logs */
    char log_dir[MAX_PATH];
    if (g_config->settings.log_dir[0] != '\0') {
        (void)snprintf(log_dir, sizeof(log_dir), "%s",
                       g_config->settings.log_dir);
    } else {
        get_exe_dir(log_dir, sizeof(log_dir));
        if (log_dir[0] == '\0')
            (void)snprintf(log_dir, sizeof(log_dir), ".");
    }

    /* Create the directory (OK if already exists; its permissions are left
     * alone then, and a new one is private) */
    (void)private_create_dir(log_dir);

    /* Prefer the profile name, then the host. A local profile has no host at
     * all, so the name is what names the log (spec section 5); "session" is
     * the last resort for a profile with neither. */
    const char *safe_name = (name && name[0]) ? name
                          : ((hostname && hostname[0]) ? hostname : "session");
    time_t now = time(NULL);
    char path[MAX_PATH];
    log_format_filename(safe_name, log_dir, g_config->settings.log_format,
                        localtime(&now), path, sizeof(path));

    errno = 0;
    FILE *f = fopen_session_log(path, s ? s->log_id : 0u);
    if (f && s && s->term) session_log_reset(&s->term->log);   /* a new log */
    if (!f) {
        /* Say so on the tab's own screen (a modal notice at connect would
         * stall the connect): the indicator stays off and the line says why.
         * Not in a local shell's tab: ConPTY clears the screen as it starts,
         * and a line it did not write is overwritten by its next repaint. The
         * shell is running by now, so there the notice of File > Start Logging
         * says it. */
        const int open_err = errno;
        const char *why = open_err ? strerror(open_err) : "unknown error";
        DLOG(DLOG_GENERAL, DLOG_WARN, s ? s->log_id : 0u, "log.open.fail",
             "err=%d", open_err);
        if (s && s->io.kind == SESSION_LOCAL) {
            char text[768];
            (void)log_open_error_text(path, open_err, text, sizeof(text));
            notice_later(GetParent(g_hwndTabs), NOTICE_MSG_LOG_START_FAILED, text);
        } else if (s && s->term) {
            char line[MAX_PATH + 160];
            int n = snprintf(line, sizeof(line),
                             "\r\n\x1b[33mLogging was not started: could not "
                             "open %s for writing (%s). Check the log folder "
                             "in Settings.\x1b[0m\r\n",
                             path, why ? why : "unknown error");
            if (n > 0)
                term_say(s->term, line,
                         (size_t)(n < (int)sizeof(line) ? n
                                  : (int)sizeof(line) - 1));
        }
    }
    return f;
}

void on_log_toggle(int index, void *user_data) {
    Session *s = (Session *)user_data;
    if (!s) return;
    int tidx = tabs_find(g_hwndTabs, s);
    if (tidx < 0) return;

    if (s->session_log) {
        /* Logging is on — turn it off */
        fclose(s->session_log);
        s->session_log = NULL;
        tabs_set_logging(g_hwndTabs, tidx, 0);
    } else {
        /* Logging is off — turn it on */
        char dir_buf[MAX_PATH];
        const char *dir;
        if (g_config && g_config->settings.log_dir[0]) {
            dir = g_config->settings.log_dir;
        } else {
            get_exe_dir(dir_buf, sizeof(dir_buf));
            dir = dir_buf[0] ? dir_buf : ".";
        }
        const char *name = s->conn_profile.name[0]
                            ? s->conn_profile.name : s->conn_profile.host;
        time_t now = time(NULL);
        char path[512];
        /* As open_session_log() does: the folder may not exist yet. */
        (void)private_create_dir(dir);
        log_format_filename(name, dir,
                            g_config ? g_config->settings.log_format : NULL,
                            localtime(&now), path, sizeof(path));
        errno = 0;
        s->session_log = fopen_session_log(path, s->log_id);
        if (s->session_log) {
            if (s->term) session_log_reset(&s->term->log);
            tabs_set_logging(g_hwndTabs, tidx, 1);
        } else {
            /* Say so: the indicator stays off and the user is told why. */
            const int open_err = errno;
            char why[768];
            (void)log_open_error_text(path, open_err, why, sizeof(why));
            (void)notice_dlg_msg(GetParent(g_hwndTabs), NOTICE_MSG_LOG_START_FAILED, why, g_theme);
        }
    }
    (void)index;
}

/* ---- A session log that cannot be written ------------------------------- */

static int g_app_closing;

void log_notice_app_closing(void)
{
    g_app_closing = 1;
}

/* A tab that is logging and whose failure has not been told. A tab being
 * closed has left the list, so it is never named. */
static int log_notice_wanted(const Session *s)
{
    return s->session_log && s->term && session_log_notice_due(&s->term->log);
}

static int log_notice_may_show_now(HWND hwnd)
{
    /* A dialog, a notice, a menu or a window being dragged would have the
     * notice stacked on it; a minimised window would hide it. */
    GUITHREADINFO gti;
    memset(&gti, 0, sizeof(gti));
    gti.cbSize = sizeof(gti);
    const int in_modal_loop = GetGUIThreadInfo(GetCurrentThreadId(), &gti) &&
        (gti.flags & (GUI_INMENUMODE | GUI_POPUPMENUMODE |
                      GUI_SYSTEMMENUMODE | GUI_INMOVESIZE));
    const int busy = !IsWindowEnabled(hwnd) || IsIconic(hwnd) ||
                     notice_dlg_is_open() || in_modal_loop;
    LASTINPUTINFO lii = { sizeof(lii), 0 };
    const DWORD idle = GetLastInputInfo(&lii) ? GetTickCount() - lii.dwTime
                                              : SESSION_LOG_NOTICE_QUIET_MS;
    return session_log_notice_may_show(g_app_closing, busy, idle);
}

void log_notice_poll(HWND hwnd)
{
    for (const Session *s = g_session_list; s; s = s->next) {
        if (!log_notice_wanted(s)) continue;
        if (log_notice_may_show_now(hwnd))
            (void)PostMessage(hwnd, WM_LOG_NOTICE, 0, 0);
        return;
    }
}

/* One notice for every log that is failing now: a full disk takes them all. */
void log_notice_show(HWND hwnd)
{
    if (!log_notice_may_show_now(hwnd)) return;   /* the next tick asks again */
    const char *names[TABS_MAX];
    int errs[TABS_MAX];
    int count = 0;
    for (Session *s = g_session_list; s && count < TABS_MAX; s = s->next) {
        if (!log_notice_wanted(s)) continue;
        names[count] = s->conn_profile.name[0] ? s->conn_profile.name
                     : s->conn_profile.host[0] ? s->conn_profile.host : "Session";
        errs[count] = session_log_errno(&s->term->log);
        session_log_notice_told(&s->term->log);
        count++;
    }
    if (count == 0) return;
    Notice n;
    notice_log_write_failed(&n, names, errs, count);
    (void)notice_dlg_show(hwnd, &n, g_theme);
}

/* ---- Debug log: Mark Issue, Open Debug Log Folder ----------------------------
 * Spec 2026-10-17-debug-logging-design.md section 7. The mark is silent: no
 * dialog and no repaint, because either could heal the glitch being recorded.
 * The order is the point: the snapshot is read from the live state on this
 * thread first, then handed to dlog_issue_mark(), which writes the mark, the
 * snapshot lines and the recorder dump; the screenshot (if ticked) copies the
 * screen as it is; only then does the title bar flash. */

/* Fill the plain-struct snapshot the logger formats. `dirty` backs the
 * per-row flags of the active terminal; `policy` the AI policy token. */
static void fill_issue_snapshot(HWND hwnd, DlogSnapshot *snap, unsigned char *dirty,
                                int dirty_cap, char *policy, size_t policy_cap,
                                const char *via)
{
    memset(snap, 0, sizeof(*snap));

    RECT rc;
    GetClientRect(hwnd, &rc);
    DlogSnapWindow *w = &snap->window;
    w->client_w   = (int)rc.right;
    w->client_h   = (int)rc.bottom;
    w->dpi        = g_dpi;
    w->tab_height = g_tab_height;
    w->left_margin = g_left_margin;
    w->ai_docked  = g_ai_docked ? 1 : 0;
    w->ai_width   = g_ai_panel_width;
    w->scrollbar_visible = (g_hwndScrollbar && IsWindowVisible(g_hwndScrollbar)) ? 1 : 0;
    w->iconic     = (IsIconic(hwnd) || g_iconic) ? 1 : 0;
    w->fullscreen = (GetWindowLong(hwnd, GWL_STYLE) & WS_CAPTION) != WS_CAPTION ? 1 : 0;
    w->ms_since_last_paint = g_last_wm_paint_tick
        ? (long)(GetTickCount() - g_last_wm_paint_tick) : -1L;
    w->cooldown_ms = PAINT_COOLDOWN_MS;
    {
        HWND f = GetFocus();
        w->focus_hwnd = (unsigned long long)(ULONG_PTR)f;
        if (!f)
            w->focus_role = "none";
        else if (f == hwnd)
            w->focus_role = "main";
        else {
            const char *ar = g_hwndAiChat ? ai_chat_focus_role(g_hwndAiChat, f) : NULL;
            w->focus_role = ar ? ar : "other";
        }
        w->focus_visible = (f && IsWindowVisible(f)) ? 1 : 0;
        w->main_hwnd     = (unsigned long long)(ULONG_PTR)hwnd;
        HWND fg = GetForegroundWindow();
        w->foreground    = (fg && (fg == hwnd || GetWindowThreadProcessId(fg, NULL)
                                              == GetCurrentThreadId())) ? 1 : 0;
        HWND cap = GetCapture();
        w->capture       = !cap ? "none" : (cap == hwnd ? "main" : "other");
        w->key_ctrl      = (GetKeyState(VK_CONTROL) & 0x8000) ? 1 : 0;
        w->key_shift     = (GetKeyState(VK_SHIFT) & 0x8000) ? 1 : 0;
        w->key_alt       = (GetKeyState(VK_MENU) & 0x8000) ? 1 : 0;
        w->via           = via;
    }

    Session *act = g_active_session;
    if (act && act->term) {
        Terminal *t = act->term;
        DlogSnapTerm *st = &snap->term;
        snap->has_term = 1;
        st->sid       = act->log_id;
        st->kind      = session_kind_name(act->io.ctx ? act->io.kind
            : profile_kind_session(profile_kind_of(act->conn_profile.kind)));
        st->connected = act->io.ctx ? 1 : 0;
        st->rows = t->rows;
        st->cols = t->cols;
        st->lines_count    = t->lines_count;
        st->lines_start    = t->lines_start;
        st->lines_capacity = t->lines_capacity;
        st->scrollback_offset = t->scrollback_offset;
        st->cursor_row     = t->cursor.row;
        st->cursor_col     = t->cursor.col;
        st->cursor_visible = t->cursor.visible ? 1 : 0;
        st->alt_screen     = t->alt_screen_active ? 1 : 0;
        st->scroll_top     = t->scroll_top;
        st->scroll_bottom  = t->scroll_bot;
        st->full_redraw_needed = t->full_redraw_needed ? 1 : 0;
        st->write_seq      = (unsigned long long)t->write_seq;
        {
            const DWORD now = GetTickCount();
            st->ms_since_recv      = write_ms_since((unsigned long)now,
                                                    (unsigned long)act->last_recv_tick);
            st->ms_since_key_write = write_ms_since((unsigned long)now,
                                                    act->wstats.last_write_tick);
            st->last_write_rc      = act->wstats.last_rc;
            st->write_fail_count   = act->wstats.fail_count;
            if (act->io.ctx && act->io.queued) {
                unsigned long stalled = 0;
                st->out_queued = (unsigned long long)act->io.queued(
                    act->io.ctx, (unsigned long)now, &stalled);
                st->out_stalled_ms = stalled;
            }
            st->unanswered_ms = input_stall_silent_ms(&act->input_stall, (unsigned long)now);
        }
        (void)term_dirty_row_flags(t, dirty, dirty_cap);
        st->dirty   = dirty;
        st->dirty_n = t->rows < dirty_cap ? t->rows : dirty_cap;
        st->anchor  = t->anchor == TERM_ANCHOR_TOP ? "top" : "bottom";
    }

    snap->render.char_w = g_renderer.charWidth;
    snap->render.char_h = g_renderer.charHeight;
    snap->render.dispbuf_rows = g_renderer.dispbuf.rows;
    snap->render.dispbuf_cols = g_renderer.dispbuf.cols;
    snap->render.prev_cursor_row = g_renderer.prev_cursor_row;
    snap->render.prev_cursor_col = g_renderer.prev_cursor_col;

    for (Session *o = g_session_list; o && snap->nsessions < DLOG_SNAP_MAX_SESSIONS; o = o->next) {
        if (o == act || !o->term) continue;
        DlogSnapSession *ss = &snap->sessions[snap->nsessions++];
        ss->sid        = o->log_id;
        ss->kind       = session_kind_name(o->io.ctx ? o->io.kind
            : profile_kind_session(profile_kind_of(o->conn_profile.kind)));
        ss->connected  = o->io.ctx ? 1 : 0;
        ss->dirty_rows = term_dirty_row_flags(o->term, NULL, 0);
        ss->alt_screen = o->term->alt_screen_active ? 1 : 0;
    }

    snap->ai.panel_visible = (g_hwndAiChat && IsWindow(g_hwndAiChat) &&
                              IsWindowVisible(g_hwndAiChat)) ? 1 : 0;
    if (act) {
        snap->ai.stream_live     = act->ai_state.busy ? 1 : 0;
        snap->ai.dispatch_batch  = act->ai_state.batches.count;
        policy[0] = '\0';
        (void)cmd_policy_to_token(act->ai_state.policy, policy, policy_cap);
        snap->ai.policy = policy;
    }
}

void mark_issue(HWND hwnd, const char *via)
{
    static DlogSnapshot snap;                /* UI thread only; large, so not on the stack */
    unsigned char dirty[1024];
    char policy[32];
    fill_issue_snapshot(hwnd, &snap, dirty, (int)sizeof(dirty), policy, sizeof(policy), via);

    DlogIssue iss;
    memset(&iss, 0, sizeof(iss));
    const int marked = dlog_issue_mark(&snap, dlog_screenshot_enabled(), &iss);

    if (marked && iss.screenshot_path[0]) {
        const int ok = gdip_png_save_client(hwnd, iss.screenshot_path);
        DLOG(DLOG_GENERAL, DLOG_ISSUE, 0u, "issue.screenshot", "n=%u ok=%d", iss.n, ok);
    } else if (marked && iss.dump_failed && dlog_screenshot_enabled()) {
        /* No dump, so no path to save the PNG next to: say so rather than skip silently. */
        DLOG(DLOG_GENERAL, DLOG_ISSUE, 0u, "issue.screenshot", "n=%u ok=0 reason=dump_failed", iss.n);
    }

    /* The flash: the title bar is the only status surface that needs no
     * repaint of the terminal area. */
    char title[96];
    if (marked && iss.dump_failed)
        (void)snprintf(title, sizeof(title), "%s - Issue %u marked (dump not written)",
                       APP_TITLE, iss.n);
    else if (marked)
        (void)snprintf(title, sizeof(title), "%s - Issue %u marked", APP_TITLE, iss.n);
    else
        (void)snprintf(title, sizeof(title), "%s - Issue not marked (logger unavailable)", APP_TITLE);
    g_issue_flash = true;
    SetWindowTextA(hwnd, title);
    SetTimer(hwnd, IDT_ISSUE_TITLE, 2500, NULL);
}

/* Help > Open Debug Log Folder: the folder in use (the fallback one when the
 * configured folder could not be written), made if it does not exist yet. */
void open_debug_log_folder(HWND hwnd)
{
    DlogStatus st;
    dlog_status(&st);
    if (st.mem_only) {
        (void)notice_dlg_msg(hwnd, NOTICE_MSG_DEBUG_LOG_MEM_ONLY, NULL, g_theme);
        return;
    }
    char dir[DLOG_MAX_PATH];
    (void)snprintf(dir, sizeof(dir), "%s", st.dir);
    if (dir[0] == '\0') {
        char exe_dir[MAX_PATH];
        get_exe_dir(exe_dir, sizeof(exe_dir));
        if (!g_config || !dlog_resolve_dir(g_config->settings.debug_log_dir, exe_dir,
                                            dir, sizeof(dir))) {
            (void)notice_dlg_msg(hwnd, NOTICE_MSG_DEBUG_LOG_PATH_INVALID,
                                 NULL, g_theme);
            return;
        }
    }
    const DlogPlatform *pf = dlog_platform_system();
    if (pf && pf->mkdir_p) (void)pf->mkdir_p(dir);
    (void)open_dir_in_explorer(hwnd, dir, "Debug Log Folder", g_theme);
}

#endif /* _WIN32 */
