/* Sessions and their tabs: create and free, open, close, select, reconnect,
 * local shells, and the user's writes to a session. */
#ifdef _WIN32

#include "window_internal.h"
#include "reconnect_platform.h"
#include "dlog.h"
#include "conpty_anchor.h"
#include "xmalloc.h"
#include <string.h>
#include <stdlib.h>
#include "ssh_timeout.h"
#include "session_manager.h"
#include "settings_entry.h"
#include "local_shell.h"
#include "local_shell_probe.h"
#include "local_pty.h"
#include "custom_scrollbar.h"
#include "cmd_classify.h"
#include "profile_kind.h"
#include "ai_dock.h"

/* Nutshell's own status text goes through a parser reset first: a connection
 * lost mid DCS/OSC would otherwise swallow it and the next session. */
void term_say(Terminal *t, const char *text, size_t len)
{
    term_reset_parser(t);
    term_process(t, text, len);
}

/* Debug log (spec 2026-10-17-debug-logging-design.md). */
static unsigned g_next_log_id = 0;        /* Session.log_id counter */

Session *g_active_session = NULL;
Session *g_session_list = NULL;

void session_mark_user_active(void) {
    if (g_active_session) {
        g_active_session->last_user_input_tick = GetTickCount();
    }
}

/* A narrower version of session_mark_user_active() for the handlers that
 * actually write a keystroke or a paste to the active session's terminal
 * -- also bumps last_term_input_tick (see the Session field's comment),
 * which is all the AI dispatcher's no-prefix keystroke guard reads. Every
 * call site here already called session_mark_user_active() before this
 * function existed; this replaces that call, not adds to it, so the two
 * ticks never drift apart at a real terminal keystroke. */
void session_mark_terminal_input(void) {
    if (g_active_session) {
        DWORD now = GetTickCount();
        g_active_session->last_user_input_tick = now;
        g_active_session->last_term_input_tick = now;
    }
}

/* Record the outcome of a user keystroke/paste write for Mark Issue
 * (issue.term: last_write_rc, write_fails) and say so when it failed or was
 * short. `want` is the byte count asked for, `fails` how many of the writes in
 * this call failed (a paste is many one-byte writes: one WARN per call, never
 * one per byte), `rc` the last failing return code, or the last one if none
 * failed. The repeat collapser folds identical WARNs from a stuck session. */
static void session_log_write_fail(Session *s, int rc, size_t want, const char *src)
{
    /* No running total here: it would change every line and stop the repeat
     * collapser folding a stuck session's WARNs. issue.term carries it. */
    DLOG(DLOG_TERM, DLOG_WARN, s->log_id, "term.write_fail",
         "src=%s rc=%d want=%zu", src, rc, want);
}

/* A user write to an SSH session went through: arm the unanswered-input check
 * (src/core/input_stall.h). Local shells and telnet are not covered. */
static void session_arm_input_stall(Session *s)
{
    if (!s || s->io.kind != SESSION_SSH || !s->ssh) return;
    const unsigned long now = (unsigned long)GetTickCount();
    if (input_stall_note_write(&s->input_stall, now, s->ssh->bytes_read_total))
        DLOG(DLOG_SSH, DLOG_DEBUG, s->log_id, "ssh.input_stall.arm",
             "rx=%llu", (unsigned long long)s->ssh->bytes_read_total);
}

/* One write call: the bookkeeping is src/core/write_stats.h. */
void session_note_write(Session *s, int rc, size_t want, const char *src)
{
    if (!s) return;
    if (write_stats_note(&s->wstats, rc, want, (unsigned long)GetTickCount()))
        session_log_write_fail(s, rc, want, src);
    else if (want > 0)
        session_arm_input_stall(s);
}

/* A paste's aggregate of one-byte writes counts as one call. */
void session_note_write_agg(Session *s, const WriteAgg *a, const char *src)
{
    if (!s) return;
    if (write_stats_note_agg(&s->wstats, a, (unsigned long)GetTickCount()))
        session_log_write_fail(s, a->rc, 1u, src);
    else
        session_arm_input_stall(s);
}

/* io.write plus session_note_write() for a single call. */
int session_write_noted(Session *s, const char *data, size_t len,
                               const char *src)
{
    int rc = s->io.write(s->io.ctx, data, len);
    session_note_write(s, rc, len, src);
    return rc;
}

/* Settings that reach a live terminal: applied when a session is created and
 * again for every open tab after Settings saves. */
void apply_terminal_settings(Session *s) {
    if (!s || !s->term) return;
    s->term->ed3_clears = !g_config || g_config->settings.clear_erases_scrollback != 0;
    term_set_alt_scroll_default(s->term, g_config &&
                                g_config->settings.alt_screen_wheel == ALT_WHEEL_ARROWS);
}

/* Sends the replies the parser queued (OSC colour queries) to the host. They
 * are the terminal's, not the user's: no write accounting, no input tick, no
 * scroll to the bottom. Runs after every io.poll. */
void session_send_reply(Session *s)
{
    if (!s || !s->term) return;
    char buf[256];
    size_t n = term_take_reply(s->term, buf, sizeof(buf));
    if (n == 0 || !s->io.ctx) return;
    int w = -1;
    if (s->io.write_reply) w = s->io.write_reply(s->io.ctx, buf, n);
    else if (s->io.write)  w = s->io.write(s->io.ctx, buf, n);
    if (w < 0)
        DLOG(DLOG_TERM, DLOG_DEBUG, s->log_id, "term.reply_dropped",
             "bytes=%d", (int)n);
}

Session *create_session(int rows, int cols) {
    Session *s = xmalloc(sizeof(Session));
    s->term = term_init(rows, cols,
                        settings_scrollback_for_new_tab(g_config ? &g_config->settings : NULL));
    s->log_id = ++g_next_log_id;
    s->term->log_id = s->log_id;
    apply_terminal_settings(s);
    if (g_theme) term_set_default_colors(s->term, g_theme->terminal_fg, g_theme->terminal_bg);
    render_stuck_init(&s->poll_stuck);
    render_storm_init(&s->poll_storm);
    s->last_poll_paint_tick = 0;
    DLOG(DLOG_GENERAL, DLOG_INFO, s->log_id, "session.new", "rows=%d cols=%d", rows, cols);
    s->ssh = NULL;
    s->channel = NULL;
    memset(&s->io, 0, sizeof(s->io));
    memset(&s->sel, 0, sizeof(s->sel));   /* xmalloc() does not zero */
    prt_init(&s->resize_thr);
    s->resize_why = NULL;
    s->session_log = NULL;
    s->conn_state = CONN_IDLE;
    s->conn_job = NULL;
    s->admin_start = NULL;
    s->conn_error[0] = '\0';
    s->conn_start_ms = 0;
    s->conn_dots = 0;
    memset(&s->ai_state, 0, sizeof(s->ai_state));
    cmd_batch_set_init(&s->ai_state.batches);
    cmd_run_log_init(&s->ai_state.run_log);
    /* Unconnected/pre-detect state must be the safe one, not Linux (value 0). */
    s->ai_state.platform = (int)CMD_PLATFORM_UNKNOWN;
    s->shell_name[0] = '\0';
    s->platform_locked = 0;
    s->platform_scanned = 0;
    s->platform_scan_ticks = 0;
    /* xmalloc() does not zero: every DWORD/uint64_t tick field left out of
     * this list is indeterminate heap content until its own code path
     * first assigns it. That was harmless for last_user_input_tick (every
     * real session gets a keystroke, a wheel scroll or an AI-panel
     * keypress within moments, self-healing the garbage before anything
     * reads it) and for the SSH-only last_keepalive_tick and link (nothing
     * reads them before WM_CONN_DONE sets them).
     * last_term_input_tick is different: a session driven entirely from
     * the AI panel may never
     * get a single terminal keystroke, and ai_chat_dispatch_tick()'s no-prefix
     * safety check (SessionIo.last_input_tick, src/term/session_io.h)
     * reads it on the very first command of such a session -- an
     * indeterminate value there is compared against GetTickCount() as if
     * it meant something. Zero reads as "long ago", the correct default
     * for "never". */
    link_watch_init(&s->link, 0, 0);
    s->last_keepalive_tick   = 0;
    s->last_user_input_tick  = 0;
    s->last_term_input_tick  = 0;
    s->last_recv_tick        = 0;
    write_stats_init(&s->wstats);
    input_stall_init(&s->input_stall);
    s->ka_applied_s          = SSH_KEEPALIVE_IDLE_S;
    s->wheel_accum           = 0;
    s->hwheel_accum          = 0;
    mouse_tracker_forget(&s->mouse);
    s->next = g_session_list;
    g_session_list = s;
    return s;
}

/* The pointer the AI panel is handed: NULL unless this session actually has
 * a transport, so "no session" reads exactly as it did when the panel was
 * given s->channel. */
SessionIo *session_io_ptr(Session *s)
{
    return (s && s->io.ctx) ? &s->io : NULL;
}

/* Back to idle: unarmed, the idle keepalive interval assumed (a new transport
 * starts at SSH_KEEPALIVE_IDLE_S), and the tab's warning off. */
void session_input_stall_reset(Session *s)
{
    if (!s) return;
    input_stall_init(&s->input_stall);
    s->ka_applied_s = SSH_KEEPALIVE_IDLE_S;
    if (g_hwndTabs) {
        const int ti = tabs_find(g_hwndTabs, s);
        if (ti >= 0) tabs_set_unanswered(g_hwndTabs, ti, 0);
    }
}

/* Tear the transport down through the vtable and put the SSH-specific fields
 * back in sync: io.close() releases the channel and the SSH session together
 * (session_io_ssh(), src/config/ssh_io.c), so both pointers are cleared here.
 * A session that got as far as ssh_session_new() but never opened a channel
 * has no io at all; its session is freed directly. */
void session_close_io(Session *s)
{
    if (!s) return;
    /* A dead transport cannot take the program's mouse: the tab goes back to
     * local selection and wheel, and any capture a held button took is let go. */
    if (s->term) term_reset_mouse(s->term);
    /* A reply owed to the dead host must not reach the next connection. */
    if (s->term) term_drop_reply(s->term);
    mouse_tracker_forget(&s->mouse);
    /* A size still held for a local shell: the terminal takes it alone. */
    int held_cols = 0, held_rows = 0;
    if (s->term && s->io.kind == SESSION_LOCAL &&
        prt_flush(&s->resize_thr, (unsigned)GetTickCount(), &held_cols, &held_rows))
        (void)session_resize_term(s, held_cols, held_rows, s->resize_why);
    if (!g_active_session || g_active_session == s || g_active_session->mouse.buttons_down == 0)
        mouse_release_capture(g_hwndTabs ? GetParent(g_hwndTabs) : NULL, s);
    if (s->io.ctx && s->io.close) {
        s->io.close(s->io.ctx);
        s->channel = NULL;
        s->ssh     = NULL;
    }
    memset(&s->io, 0, sizeof(s->io));
    session_input_stall_reset(s);
    write_stall_init(&s->wstall);
    if (s->ssh) { ssh_session_free(s->ssh); s->ssh = NULL; }
    s->channel = NULL;
}

void free_session(Session *s) {
    if (s) {
        key_oneshot_clear();
        /* A drag in this session ends with it, and gives the capture back.
         * end_terminal_drag() forgets the drag even with no window to hand
         * the capture back through. */
        if (g_drag_session == s)
            end_terminal_drag(g_hwndTabs ? GetParent(g_hwndTabs) : NULL);
        if (s->sel.valid || s->sel.active)
            DLOG(DLOG_GENERAL, DLOG_DEBUG, s->log_id, "sel.clear", "reason=%s", "close");
        /* Never free a session under its connection thread: cancel the
         * attempt and let go of it. The thread frees the job (and any SSH
         * session it opened) when it finishes. worker_life_cancel() must
         * run *before* conn_ui_request_cancel(): the worker's conn_ui_ask()
         * publishes its request and only then checks whether it has been
         * cancelled (conn_prompt_slot_publish()'s doc explains why that
         * order matters on its side); cancelling the WorkerLife first
         * guarantees that check -- whenever it runs -- observes the
         * cancellation even if conn_ui_request_cancel()'s own claim raced
         * ahead of the worker's publish and found nothing pending yet.
         * Reversing these two calls reopens a window where the worker
         * ends up PostMessage'd and waiting with nobody left to answer it. */
        if (s->conn_job) {
            worker_life_cancel(&s->conn_job->life);
            conn_ui_request_cancel(s->conn_job);
            conn_job_release(s->conn_job);
            s->conn_job = NULL;
        }
        if (s->admin_start) {
            admin_pty_close(s->admin_start);
            s->admin_start = NULL;
        }
        mouse_release_all(GetParent(g_hwndTabs), s);   /* before the transport goes */
        session_close_io(s);
        if (s->session_log) fclose(s->session_log);
        DLOG_EV(DLOG_GENERAL, DLOG_INFO, s->log_id, "session.free");
        /* A tool card's call is answered before its batch goes (spec
         * decision 20). */
        ai_chat_cancel_tool_batches_for(g_hwndAiChat, &s->ai_state);
        cmd_batch_set_free(&s->ai_state.batches);
        cmd_run_log_free(&s->ai_state.run_log);
        ai_session_settings_undo_free(&s->ai_state);
        free(s->ai_state.stream_content);
        free(s->ai_state.stream_thinking);
        ai_conv_reset(&s->ai_state.conv);   /* its overflow/attachment buffers */
        term_free(s->term);
        free(s);
    }
}

void on_tab_select(int index, void *user_data) {
    (void)index;
    key_oneshot_clear();
    rclick_paste_abort(GetParent(g_hwndTabs));
    /* A drag belongs to the tab it started in: switching away ends it where
     * it stands, uncopied, and releases the capture. */
    if (g_drag_session && g_drag_session != (Session *)user_data) {
        if (g_drag_session->term)
            (void)selection_finish(&g_drag_session->sel, g_drag_session->term);
        end_terminal_drag(GetParent(g_hwndTabs));
    }
    /* A program that was told a button is down is told it is up before the
     * tab changes. */
    if (g_active_session && g_active_session != (Session *)user_data)
        mouse_release_all(GetParent(g_hwndTabs), g_active_session);
    g_active_session = (Session *)user_data;
    origin_tip_destroy();      /* the bars of the other tab's terminal are gone */
    if (g_active_session)
        g_active_session->last_user_input_tick = GetTickCount();
    HWND hParent = GetParent(g_hwndTabs);
    window_caption_refresh(hParent, false);
    /* WM_SIZE only resizes the active session, so a tab that sat in the
     * background during a resize still has the old grid and PTY size.
     * Bring it up to date before painting it. */
    sync_session_grid(hParent, g_active_session);
    window_update_scrollbar(hParent);
    force_full_terminal_repaint(hParent,
        g_active_session ? g_active_session->term : NULL);
    SetFocus(hParent);

    /* Switch AI chat to the new session's conversation */
    if (g_hwndAiChat && IsWindow(g_hwndAiChat) && g_active_session) {
        ai_chat_switch_session(g_hwndAiChat,
                               &g_active_session->ai_state,
                               g_active_session->term,
                               session_io_ptr(g_active_session),
                               g_active_session->conn_profile.ai_notes,
                               g_config->settings.ai_system_notes,
                               g_active_session->conn_profile.name);
        ai_chat_set_shell_name(g_hwndAiChat,
                               g_active_session->shell_name[0]
                                 ? g_active_session->shell_name : NULL);
    }
}

void on_tab_close(int index, void *user_data) {
    Session *s = (Session *)user_data;
    key_oneshot_clear();

    if (s->conn_state == CONN_CONNECTING && !s->admin_start) {
        (void)notice_dlg_msg(GetParent(g_hwndTabs), NOTICE_MSG_CLOSE_CONNECTING,
                             NULL, g_theme);
        return;
    }

    rclick_paste_abort(GetParent(g_hwndTabs));

    /* A timed/chunked paste (WM_TIMER-driven, see paste_send_next_line())
     * keeps a raw io_ctx/io_write pair in g_paste that isn't freed until
     * the paste finishes or is cancelled. free_session() below tears down
     * s->io through session_close_io(), so an in-progress paste targeting
     * this tab must be cancelled first -- otherwise the next timer tick
     * writes through a transport that free_session() just released. */
    if (g_paste.io_ctx == s->io.ctx)
        paste_cancel();

    /* Remove from linked list */
    if (g_session_list == s) {
        g_session_list = s->next;
    } else {
        Session *prev = g_session_list;
        while (prev && prev->next != s) {
            prev = prev->next;
        }
        if (prev) {
            prev->next = s->next;
        }
    }

    if (g_active_session == s) {
        g_active_session = NULL;
        /* The panel must not keep pointers into a session about to be freed. */
        if (g_hwndAiChat && IsWindow(g_hwndAiChat)) {
            ai_chat_set_session(g_hwndAiChat, NULL, NULL);
            ai_chat_set_shell_name(g_hwndAiChat, NULL);
        }
    }

    /* Notify AI chat before freeing so it can clear dangling pointers */
    if (g_hwndAiChat && IsWindow(g_hwndAiChat))
        ai_chat_notify_session_closed(g_hwndAiChat, &s->ai_state);

    free_session(s);
    /* If s was the active tab, tabs_remove fires on_tab_select for the
     * neighbour that takes over, which re-points g_active_session at it and
     * repaints its terminal.  Closing a non-active tab leaves it untouched. */
    tabs_remove(g_hwndTabs, index);
    window_caption_refresh(GetParent(g_hwndTabs), false);

    /* Auto-hide AI panel when no active session remains */
    if (!g_active_session)
        hide_ai_panel(GetParent(g_hwndTabs));

    /* Force repaint of terminal area after tab close */
    force_full_terminal_repaint(GetParent(g_hwndTabs),
        g_active_session ? g_active_session->term : NULL);
}

/* ---- Local shell sessions (spec 2026-09-22-local-shell-design.md) -------- */

/* A local profile has kind "local"; everything else, including a profile
 * saved by a version that predates the key, is an SSH profile. */
static int profile_is_local(const Profile *p)
{
    return (p && strcmp(p->kind, "local") == 0) ? 1 : 0;
}

/* GetEnvironmentVariableA, for the "user@machine" tab status line only --
 * unrelated to local_shell_probe.c's LocalShellProbe callbacks, which are
 * asked only from local_shell_resolve()/local_shell_resolve_bare(). */
int window_env_str(const char *name, char *out, size_t out_size)
{
    if (!name || !out || out_size == 0u) return 0;
    out[0] = '\0';
    DWORD n = GetEnvironmentVariableA(name, out, (DWORD)out_size);
    if (n == 0u || n >= (DWORD)out_size) { out[0] = '\0'; return 0; }
    return out[0] ? 1 : 0;
}

/* The shell did not start: say why in the tab, which is DISCONNECTED now. */
static void local_shell_failed(Session *s, int tidx, const char *why)
{
    if (!why || !why[0]) why = "Could not start the local shell.";
    DLOG(DLOG_SHELL, DLOG_WARN, s->log_id, "shell.start_failed", "reason=%s", why);
    char msg[700];
    int n = snprintf(msg, sizeof(msg), "\r\n%s\r\n", why);
    if (n > 0) term_say(s->term, msg, strlen(msg));
    if (tidx >= 0) tabs_set_status(g_hwndTabs, tidx, TAB_DISCONNECTED);
}

/* A shell runs behind `io`: publish it on `s` and show the tab connected.
 * `name` is local_shell_spec_name()'s, `lock` local_shell_platform_lock()'s. */
static void local_shell_running(HWND hwnd, Session *s, int tidx, SessionIo io,
                                const char *name, int lock)
{
    /* The constructors only have the transport, not this Session -- fill in
     * the keystroke-tick pointer the AI dispatcher's no-prefix safety check
     * reads (SessionIo.last_input_tick, src/term/session_io.h) on the local
     * copy, then publish s->io in one assignment rather than two, same as the
     * SSH connect path. Points at last_term_input_tick, not
     * last_user_input_tick: only a keystroke/paste actually written to this
     * terminal may hold the dispatcher back, not AI-panel typing or wheel
     * scrolling. */
    io.last_input_tick = &s->last_term_input_tick;
    s->io = io;
    prt_init(&s->resize_thr);   /* a new transport starts a fresh throttle */
    session_input_stall_reset(s);

    /* The shell's name, for the AI system prompt (spec section 6). A custom
     * powershell/pwsh command is named "PowerShell", so the model does not
     * write bash at it; the kind (and so the platform scan) is unchanged. */
    (void)snprintf(s->shell_name, sizeof(s->shell_name), "%s", name ? name : "");

    /* Platform. An explicit profile setting always wins (on_session_connect
     * already locked it). Otherwise a known POSIX-ish shell pins Linux with
     * no banner scan -- there is no login banner to scan. A known Windows
     * shell (PowerShell, cmd) is locked the other way: there is no Windows
     * ruleset for it to resolve to, and letting it auto-detect would mean
     * its own output -- something it printed, something piped through it --
     * could otherwise walk the session to a *looser* ruleset than the one it
     * starts on, which the invariant in CLAUDE.md never allows. A custom
     * command that isn't positively identified as one of the known POSIX
     * shells is locked the same strict way (H3): it could be anything, so
     * it never gets the looser auto-scan by default either.
     *
     * H3: `lock` comes from the spec after local_shell_resolve_bare(), which may
     * have reclassified a custom command whose executable turned out to be, or
     * to name, a known shell (local_shell.c, M2). The kind from before that let a
     * custom command pointing at PowerShell or cmd keep the profile's ruleset,
     * usually `auto`, rather than ever getting this strict lock. */
    if (!s->platform_locked) {
        if (lock == LOCAL_SHELL_LOCK_LINUX) {
            s->ai_state.platform  = (int)CMD_PLATFORM_LINUX;
            s->platform_locked    = 1;
            s->platform_scanned   = 1;
        } else if (lock == LOCAL_SHELL_LOCK_STRICT) {
            s->ai_state.platform  = (int)CMD_PLATFORM_UNKNOWN;
            s->platform_locked    = 1;
            s->platform_scanned   = 1;
        }
    }

    DLOG(DLOG_SHELL, DLOG_INFO, s->log_id, "shell.resolve",
         "shell=%s admin=%d platform_locked=%d profile=%s",
         s->shell_name[0] ? s->shell_name : "-", s->ai_state.admin_shell, s->platform_locked,
         s->conn_profile.name[0] ? s->conn_profile.name : "-");

    DWORD tick_now = GetTickCount();
    s->last_keepalive_tick   = tick_now;
    s->last_user_input_tick  = tick_now;
    s->conn_state            = CONN_IDLE;

    if (!s->session_log) {
        /* Host is empty for a local profile, so the log is named after the
         * profile (spec section 5). */
        s->session_log = open_session_log(s, s->conn_profile.name, "local");
    }

    if (tidx >= 0) {
        char user[256], machine[256];
        if (!window_env_str("USERNAME", user, sizeof(user)))
            (void)snprintf(user, sizeof(user), "%s", "local");
        if (!window_env_str("COMPUTERNAME", machine, sizeof(machine)))
            (void)snprintf(machine, sizeof(machine), "%s", "this PC");
        tabs_set_connect_info(g_hwndTabs, tidx, user, machine,
                              (unsigned long long)GetTickCount64());
        tabs_set_status(g_hwndTabs, tidx, TAB_CONNECTED);
        tabs_set_logging(g_hwndTabs, tidx, s->session_log ? 1 : 0);
    }

    if (s == g_active_session) ai_panel_attach(s);

    sync_session_grid(hwnd, s);
}

/* An administrator shell (spec 2026-12-26): Windows asks for permission first,
 * so the tab is connecting and admin_shell_step() picks up the result. */
static void start_admin_shell(HWND hwnd, Session *s, int tidx)
{
    char err[512];
    const AdminPtyOpts o = {
        .owner = hwnd, .shell = s->conn_profile.shell, .log_id = s->log_id,
        .cols = s->term ? s->term->cols : 0, .rows = s->term ? s->term->rows : 0,
    };
    s->admin_start = admin_pty_start(&o, err, sizeof(err));
    if (!s->admin_start) {
        local_shell_failed(s, tidx, err);
        return;
    }
    term_say(s->term, "Waiting for permission from Windows", 35);   /* dots follow */
    s->conn_state    = CONN_CONNECTING;
    s->conn_start_ms = GetTickCount64();
    s->conn_dots     = 0;
    if (tidx >= 0) tabs_set_status(g_hwndTabs, tidx, TAB_CONNECTING);
}

/* The poll tick of a tab whose administrator shell is starting. */
void admin_shell_step(HWND hwnd, Session *s)
{
    AdminPty *p = s->admin_start;
    const AdminPtyState st = admin_pty_state(p);
    if (st == ADMIN_PTY_STARTING) return;
    const int tidx = tabs_find(g_hwndTabs, s);
    s->admin_start = NULL;
    s->conn_state = CONN_IDLE;
    if (st == ADMIN_PTY_FAILED) {
        char why[600];
        (void)snprintf(why, sizeof(why), "%s\r\nClick the tab's status dot to try again.",
                       admin_pty_error(p));
        admin_pty_close(p);
        local_shell_failed(s, tidx, why);
    } else {
        local_shell_running(hwnd, s, tidx, session_io_admin(p), admin_pty_shell_name(p),
                            admin_pty_platform_lock(p));
        /* The window may have changed size while Windows was asking. */
        (void)s->io.resize(s->io.ctx, s->term->cols, s->term->rows);
        ai_panel_reopen_if_due(s);
    }
    window_update_scrollbar(hwnd);
    force_full_terminal_repaint(hwnd, s->term);
}

/* Resolve the shell, spawn it and publish the transport on `s`. Everything
 * happens on the UI thread: there is no handshake and no authentication to
 * wait for, so the connection thread the SSH path needs would only add a
 * round trip. Returns 1 when the shell is running, 0 when it is not (yet: an
 * administrator shell is starting, or the reason is already in the terminal and
 * the tab is DISCONNECTED).
 *
 * `tidx` is the session's tab index, or -1 if it has none. */
static int start_local_shell(HWND hwnd, Session *s, int tidx)
{
    if (!s) return 0;

    /* With the rights already here there is nothing to ask for. */
    if (config_profile_as_admin(&s->conn_profile) && !admin_is_elevated()) {
        start_admin_shell(hwnd, s, tidx);
        return 0;
    }

    /* LocalShellSpec carries a full PATH, so it is too big for the stack of
     * a thread with the Windows default reserve; the UI thread has room, but
     * the heap keeps it honest either way. */
    LocalShellSpec *spec = (LocalShellSpec *)calloc(1u, sizeof(*spec));
    if (!spec) {
        local_shell_failed(s, tidx, "Out of memory starting the local shell.");
        return 0;
    }

    char err[512];
    err[0] = '\0';
    LocalPty *pty = NULL;
    if (local_shell_prepare(s->conn_profile.shell, spec, err, sizeof(err))) {
        int cols = (s->term && s->term->cols > 0) ? s->term->cols : 80;
        int rows = (s->term && s->term->rows > 0) ? s->term->rows : 24;
        pty = local_pty_open_ex(spec, cols, rows, s->log_id, 0ul, err, sizeof(err));
    }
    if (pty)
        local_shell_running(hwnd, s, tidx, session_io_local(pty),
                            local_shell_spec_name(spec), (int)local_shell_platform_lock(spec));
    else
        local_shell_failed(s, tidx, err);
    free(spec);
    return pty != NULL;
}

void on_session_connect(const Profile *info) {
    RECT rc;
    GetClientRect(GetParent(g_hwndTabs), &rc);
    const int ai_w = docked_panel_width(rc.right);
    int term_w = ai_dock_terminal_width(rc.right, ai_w, CSB_WIDTH, g_left_margin);
    int term_h = rc.bottom - g_tab_height;
    if (term_h < 1) term_h = 1;

    int cols = 80;
    int rows = 24;
    if (g_renderer.charWidth > 0 && g_renderer.charHeight > 0) {
        cols = term_w / g_renderer.charWidth;
        rows = term_h / g_renderer.charHeight;
    }

    /* First session: close AI panel during connection, reopen after */
    if (g_session_list == NULL && g_hwndAiChat && IsWindow(g_hwndAiChat)
        && IsWindowVisible(g_hwndAiChat)) {
        hide_ai_panel(GetParent(g_hwndTabs));
        g_ai_reopen_after_connect = 1;
    }

    /* Open the tab immediately so the user sees activity at once */
    Session *s = create_session(rows, cols);
    s->conn_profile  = *info; /* copy profile early — tab callbacks read it */

    /* A local shell is ConPTY, so it is top-anchored from creation (its error
     * text and every reconnect too); an SSH session is bottom while it
     * connects and decided from the server's banner at WM_CONN_DONE. */
    {
        ProfileKind anchor_kind = profile_kind_of(info->kind);
        s->term->anchor = (anchor_kind == PROFILE_KIND_SSH)
            ? TERM_ANCHOR_BOTTOM
            : session_anchor_for(anchor_kind, TOP_ANCHOR_AUTO, NULL);
    }

    /* An explicit profile setting always wins: lock the platform so the
     * poll-site detector (below) never overwrites what the operator chose.
     * "auto" (and any unrecognised token) maps to CMD_PLATFORM_UNKNOWN,
     * which leaves the session unlocked and awaiting detection. */
    s->ai_state.platform = (int)cmd_platform_from_name(s->conn_profile.platform);
    s->platform_locked   = (s->ai_state.platform != (int)CMD_PLATFORM_UNKNOWN);
    s->platform_scanned  = 0;
    s->platform_scan_ticks = 0;

    /* Before the tab exists: selecting it seeds the policy. */
    int is_local = profile_is_local(info);
    /* A Nutshell started as administrator gives every local shell those rights. */
    const int raised = is_local && (config_profile_as_admin(info) || admin_is_elevated());
    s->ai_state.admin_shell = raised;

    /* A local shell has nothing to connect to, so it never shows the
     * "Connecting..." animation -- start_local_shell() below either has a
     * running shell a moment later or an error line in the terminal. */
    if (!is_local) {
        if (profile_kind_of(info->kind) == PROFILE_KIND_TELNET) {
            char line[300];
            size_t n = tn_status_line(TN_LINE_CONNECTING, info->host, info->port,
                                      line, sizeof(line));
            term_say(s->term, line, n);   /* dots appended by 500ms timer */
        } else {
            term_say(s->term, "Connecting", 10); /* dots appended by 500ms timer */
        }
    }

    char title[32];
    snprintf(title, sizeof(title), "%s",
             info->name[0] ? info->name : (info->host[0] ? info->host : "Session"));

    int idx = tabs_add(g_hwndTabs, title, s);
    if (idx < 0) {
        /* I-3: tab limit reached — clean up and notify user */
        (void)notice_dlg_msg(GetParent(g_hwndTabs), NOTICE_MSG_TAB_LIMIT,
                             NULL, g_theme);
        if (g_session_list == s) g_session_list = s->next;
        free_session(s);
        return;
    }
    tabs_set_admin(g_hwndTabs, idx, raised);
    tabs_set_active(g_hwndTabs, idx);
    tabs_set_status(g_hwndTabs, idx, TAB_CONNECTING);
    invalidate_terminal(GetParent(g_hwndTabs));

    if (is_local) {
        HWND parent = GetParent(g_hwndTabs);
        s->conn_state = CONN_IDLE;
        if (start_local_shell(parent, s, idx)) ai_panel_reopen_if_due(s);
        window_update_scrollbar(parent);
        force_full_terminal_repaint(parent, s->term);
        return;
    }

    /* Store state for the worker thread */
    s->conn_state    = CONN_CONNECTING;
    s->conn_error[0] = '\0';
    s->conn_start_ms = GetTickCount64();
    s->conn_dots     = 0;

    if (!start_connection(s, GetParent(g_hwndTabs))) {
        term_say(s->term, "\r\nFailed to start connection thread.\r\n", 38);
        tabs_set_status(g_hwndTabs, idx, TAB_DISCONNECTED);
        s->conn_state = CONN_IDLE;
    }
}

void on_tab_new(void) {
    Profile p;
    memset(&p, 0, sizeof(Profile));

    if (SessionManager_Show(g_hInst, GetParent(g_hwndTabs), g_config,
                            active_config_path(), &p)) {
        on_session_connect(&p);
    }
}

void on_status_click(int index, void *user_data, TabStatus status) {
    Session *s = (Session *)user_data;
    if (!s) return;
    HWND hParent = GetParent(g_hwndTabs);

    if (status == TAB_CONNECTED) {
        /* Ask to disconnect */
        int ans = MessageBoxA(hParent,
                              "Disconnect this session?",
                              "Disconnect",
                              MB_YESNO | MB_ICONQUESTION);
        if (ans == IDYES) {
            if (g_paste.io_ctx == s->io.ctx)
                paste_cancel();
            term_end_connection(s->term, "[Disconnected by user]");
            ai_panel_detach(s);
            session_close_io(s);
            if (s->session_log) { fclose(s->session_log); s->session_log = NULL; }
            DLOG_EV(DLOG_GENERAL, DLOG_INFO, s->log_id, "session.disconnect_by_user");
            int tidx = tabs_find(g_hwndTabs, s);
            if (tidx >= 0) {
                tabs_set_status(g_hwndTabs, tidx, TAB_DISCONNECTED);
                tabs_set_logging(g_hwndTabs, tidx, 0);
            }
            force_full_terminal_repaint(hParent, s->term);
            window_caption_refresh(hParent, false);
        }
    } else if (status == TAB_DISCONNECTED) {
        /* Attempt reconnect using stored profile */
        int is_local = profile_is_local(&s->conn_profile);
        if (!is_local && s->conn_profile.host[0] == '\0') {
            (void)notice_dlg_msg(hParent, NOTICE_MSG_NO_RECONNECT_PROFILE,
                                 NULL, g_theme);
            return;
        }
        /* Clean up any leftover transport state */
        session_close_io(s);
        term_begin_connection(s->term);   /* none of the old program's modes carry over */
        window_update_scrollbar(hParent);
        window_caption_refresh(hParent, false);
        mouse_tracker_forget(&s->mouse);
        if (s->session_log) {
            fclose(s->session_log);
            s->session_log = NULL;
            /* Lit again only by a new log, so not by a failed attempt. */
            tabs_set_logging(g_hwndTabs, tabs_find(g_hwndTabs, s), 0);
        }
        DLOG_EV(DLOG_GENERAL, DLOG_INFO, s->log_id, "session.reconnect");

        if (!is_local) {
            /* Re-populate password from config — it was zeroed after first auth */
            const Profile *pr = config_find_profile_match(g_config, &s->conn_profile);
            if (pr)
                memcpy(s->conn_profile.password, pr->password,
                       sizeof(s->conn_profile.password));
            /* An edited Resize setting applies to the new connection. */
            if (pr)
                memcpy(s->conn_profile.top_anchor, pr->top_anchor,
                       sizeof(s->conn_profile.top_anchor));
        }

        /* So does an edited platform, a local shell's too (start_local_shell()
         * below then locks by the shell what the profile leaves open). */
        const Profile *own = reconnect_own_profile(g_config, &s->conn_profile);
        if (own) {
            memcpy(s->conn_profile.platform, own->platform,
                   sizeof(s->conn_profile.platform));
            reconnect_apply_platform(own->platform, &s->ai_state.platform,
                                     &s->platform_locked, &s->platform_scanned,
                                     &s->platform_scan_ticks);
        }

        int tidx = tabs_find(g_hwndTabs, s);

        /* A local profile re-spawns its shell instead of launching the
         * connection thread (spec section 2, "Reconnect"). */
        if (is_local) {
            s->conn_state = CONN_IDLE;
            s->conn_error[0] = '\0';
            s->shell_name[0] = '\0';
            term_say(s->term, "\r\n", 2);
            start_local_shell(hParent, s, tidx);
            window_update_scrollbar(hParent);
            force_full_terminal_repaint(hParent, s->term);
            return;
        }

        if (profile_kind_of(s->conn_profile.kind) == PROFILE_KIND_TELNET) {
            char line[304];
            line[0] = '\r'; line[1] = '\n';
            size_t n = tn_status_line(TN_LINE_CONNECTING, s->conn_profile.host,
                                      s->conn_profile.port, line + 2,
                                      sizeof(line) - 2);
            term_say(s->term, line, n + 2);
        } else {
            term_say(s->term, "\r\nReconnecting", 14);
        }

        if (tidx >= 0)
            tabs_set_status(g_hwndTabs, tidx, TAB_CONNECTING);

        s->conn_state    = CONN_CONNECTING;
        s->conn_error[0] = '\0';
        s->conn_start_ms = GetTickCount64();
        s->conn_dots     = 0;

        if (!start_connection(s, hParent)) {
            term_say(s->term, "\r\nFailed to start connection thread.\r\n", 38);
            if (tidx >= 0)
                tabs_set_status(g_hwndTabs, tidx, TAB_DISCONNECTED);
            s->conn_state = CONN_IDLE;
        }
        force_full_terminal_repaint(hParent, s->term);
    }
    /* TAB_CONNECTING and TAB_IDLE: no action */
    (void)index;
}

/* Write bytes to the session and return a scrolled-back view to the live
 * screen. The poll first is kept but is no longer needed for correctness: an
 * SSH write only queues the bytes and makes one non-blocking attempt (the
 * outgoing queue, src/core/out_queue.h), so it cannot block or drop a key
 * for want of a read. */
void session_send_bytes_to(HWND hwnd, Session *s, const char *bytes, size_t n)
{
    if (!s || !s->term || n == 0) return;
    if (s->io.ctx) {
        if (s->io.poll(s->io.ctx, s->term, s->session_log) > 0)
            s->last_recv_tick = GetTickCount();
        session_send_reply(s);
        (void)session_write_noted(s, bytes, n, "key");
    }
    if (s->term->scrollback_offset != 0) {
        s->term->scrollback_offset = 0;
        if (s == g_active_session) {
            window_update_scrollbar(hwnd);
            invalidate_terminal_why(hwnd, "scroll_to_live");
        }
    }
}

void session_send_bytes(HWND hwnd, const char *bytes, size_t n)
{
    session_send_bytes_to(hwnd, g_active_session, bytes, n);
}

void close_active_tab(void)
{
    /* Close the tab that owns g_active_session -- the same pair the X
     * button hands on_tab_close -- rather than pairing the strip's active
     * index with our session pointer and trusting they still agree. */
    if (!g_active_session) return;
    int idx = tabs_find(g_hwndTabs, g_active_session);
    if (idx >= 0) on_tab_close(idx, g_active_session);
}

#endif /* _WIN32 */
