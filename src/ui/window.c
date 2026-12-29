#ifdef _WIN32

#include <winsock2.h>   /* Must come before windows.h */
#include "ui.h"
#include "dll_hook_win.h"
#include "dlog.h"
#include "open_dir.h"
#include "renderer.h"
#include "term.h"
#include "conpty_anchor.h"
#include "session_io.h"
#include "admin_pty.h"
#include "pty_resize_throttle.h"
#include "tabs.h"
#include "xmalloc.h"
#include "config.h"
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <stdio.h>
#include <time.h>
#include <stdint.h>
#include "ssh_timeout.h"
#include "utf16_input.h"
#include "resource.h"
#include "session_manager.h"
#include "settings_dlg.h"
#include "settings_entry.h"
#include "help_guide.h"
#include "cheatsheet_dlg.h"
#include "notice_dlg.h"
#include "shortcuts.h"
#include "ssh_session.h"
#include "ssh_auth_plan.h"
#include "ssh_pty.h"
#include "ssh_io.h"
#include "local_shell.h"
#include "local_shell_probe.h"
#include "local_pty.h"
#include "knownhosts.h"
#include "log_format.h"
#include "edit_scroll.h"
#include "write_stats.h"
#include "input_stall.h"
#include "write_stall.h"
#include "caption_text.h"
#include "paste_dlg.h"
#include "clipboard.h"
#include "paste_filter.h"
#include "paste_write.h"
#include "log_open_error.h"
#include "private_file.h"
#include "paint_poll.h"
#include "ai_chat.h"
#include "ai_gate.h"
#include "ai_approval_menu_win.h"
#include "voice_audio_win.h"
#include "voice_live_win.h"
#include "voice_stt_win.h"
#include "voice_gate.h"
#include "settings_layout.h"
#include "voice_win.h"
#include "voice_read_win.h"
#include "voice_conv_win.h"
#include "voice_tts_win.h"
#include "voice_aispeech_win.h"
#include "winhttp_open.h"
#include "thinking_mode.h"
#include "ai_chat_testable.h"
#include "ui_demo.h"
#include "cmd_policy.h"
#include "selection.h"
#include "mouse_report.h"
#include "rclick_paste.h"
#include "app_font.h"
#include "ns_font.h"
#include "ns_scale.h"
#include "ns_draw.h"
#include "ui_theme.h"
#include "ns_tokens.h"
#include "themed_button.h"
#include "ns_tip.h"
#include "ns_hover.h"
#include "ns_type.h"
#include "term_origin.h"
#include "origin_bar.h"
#include "pw_prompt.h"
#include "ns_show.h"
#include "about_layout.h"
#include "build_info.h"
#include "ns_motion.h"
#include "ns_reduced_motion.h"
#include "blink.h"
#include "custom_scrollbar.h"
#include "menubar_line.h"
#include "dpi_util.h"
#include "gdip_png.h"
#include "cmd_classify.h"
#include "cmd_detect.h"
#include "term_extract.h"
#include "key_encode.h"
#include "worker_life.h"
#include "ai_stream.h"
#include "secure_zero.h"
#include "conn_prompt.h"
#include "telnet_io.h"
#include "telnet_status.h"
#include "profile_kind.h"
#include <shellapi.h>   /* ShellExecuteA: Help > Open Debug Log Folder */
#include <windowsx.h>  /* GET_X_LPARAM, GET_Y_LPARAM */
#include <gdiplus.h>       /* GDI+ flat API (includes gdiplusflat.h) */

/* Nutshell's own status text goes through a parser reset first: a connection
 * lost mid DCS/OSC would otherwise swallow it and the next session. */
static void term_say(Terminal *t, const char *text, size_t len)
{
    term_reset_parser(t);
    term_process(t, text, len);
}


static void hide_ai_panel(HWND parent);

static const wchar_t *CLASS_NAME = L"Nutshell_Window";   /* a Unicode class: WM_CHAR is UTF-16 */
static const char *APP_TITLE = "Nutshell v" APP_VERSION;
#define NS_WIDEN2(x) L##x
#define NS_WIDEN(x) NS_WIDEN2(x)
static const wchar_t *APP_TITLE_W = L"Nutshell v" NS_WIDEN(APP_VERSION);


#define TAB_HEIGHT_BASE 32
#define TERM_LEFT_MARGIN 6
static int g_dpi = 96;
static int g_tab_height = TAB_HEIGHT_BASE;
static int g_left_margin = TERM_LEFT_MARGIN;

/* The AI command bar's tooltip: created on the first hover over a bar, torn
 * down whenever the theme or the DPI changes (origin_tip_destroy). */
#define ORIGIN_TIP_ID 1
static HWND    g_origin_tip = NULL;
static NsHover g_origin_hover = { -1, -1 };
static RECT    g_origin_tip_rc = { 0, 0, 0, 0 };   /* where the tip's rectangle was last put */
static void origin_tip_destroy(void);

/* Debug log (spec 2026-10-17-debug-logging-design.md). */
static unsigned g_next_log_id = 0;        /* Session.log_id counter */
static unsigned g_cooldown_skips = 0;     /* poll ticks inside the paint cooldown since the last paint (render.stats) */
static DWORD    g_last_wm_paint_tick = 0; /* GetTickCount() at the last WM_PAINT, 0 = none yet */

#define WM_SHOW_SESSION_MANAGER (WM_USER + 1)
#define WM_CONN_DONE            (WM_USER + 2)
#define WM_STARTUP_CONNECT      (WM_USER + 3)
/* --self-report: posted at the end of the launch-notice step of
 * WM_STARTUP_CONNECT; writes the DLL record and closes the window. */
#define WM_SELF_REPORT          (WM_USER + 9)
/* Posted by connection_thread (worker) to ask the UI thread to show the
 * host-key or passphrase dialog for the job and slot generation packed
 * into `wParam` (CONN_PROMPT_WPARAM() below); lParam is the
 * ConnUiRequest* the worker is blocked on (see conn_ui_ask() below). */
#define WM_CONN_PROMPT          (WM_USER + 4)
/* --ui-demo=settings-debug: posted once the demo session exists, to open
 * Settings on the Debugging page (debugging ticked in memory only). */
#define WM_OPEN_DEMO_SETTINGS   (WM_USER + 5)
/* --ui-demo=shortcuts: posted once the demo session exists, to open the
 * keyboard shortcuts sheet over it. */
#define WM_OPEN_DEMO_SHORTCUTS  (WM_USER + 6)
/* --ui-demo=notice-info / notice-warning: posted once the demo session
 * exists, to open the themed notice dialog over it. wParam 0 = the upgrade
 * sample (info), 1 = the invalid-config sample (warning). */
#define WM_OPEN_DEMO_NOTICE     (WM_USER + 8)
/* --ui-demo=settings-voice: posted once the demo session exists, to open
 * Settings on the Voice page (voice and AI ticked in memory only). */
#define WM_OPEN_DEMO_SETTINGS_VOICE (WM_USER + 10)
/* Posted by the WM_TIMER poll when a telnet session's auto-login has no saved
 * password and the device asked for one: wParam is the Session*, lParam the
 * transport's serial. The handler re-resolves both before it answers. */
#define WM_TELNET_PASSWORD      (WM_USER + 7)
/* A fixed notice raised where a modal loop must not run (the poll tick, a
 * shell being started): wParam is the NoticeMsgId, lParam its heap text. */
#define WM_NOTICE_LATER         (WM_USER + 11)
/* One-shot timer that puts the window title back after Mark Issue's flash. */
#define IDT_ISSUE_TITLE         5
/* One-shot timer for a right-click paste held for its set time. */
#define IDT_RCLICK_PASTE        6

/* Bound on platform-detection attempts per session: counts poll ticks that
 * delivered new bytes (the transport poll returning > 0), not raw timer ticks, so a
 * quiet session doesn't burn through the budget while idle. A login banner
 * that hasn't shown up within this many data-bearing reads isn't coming --
 * give up and stay on CMD_PLATFORM_UNKNOWN (still safe: see cmd_classify's
 * unknown-platform overlay) rather than scanning every poll forever. */
#define PLATFORM_DETECT_MAX_TICKS 40

typedef enum { CONN_IDLE, CONN_CONNECTING } ConnState;

typedef struct Session {
    Terminal   *term;
    /* ssh/channel now exist only for the SSH-specific paths -- the
     * connection thread, the host-key prompt, keepalive/idle timeout and
     * bytes_read_total -- everything else goes through io. */
    SshSession *ssh;
    SSHChannel *channel;
    SessionIo   io;            /* transport vtable; io.ctx != NULL is the "connected" predicate */
    FILE       *session_log;   /* NULL when logging disabled */
    unsigned    log_id;        /* debug-log session id: prints as s<N> (0 = none) */
    DWORD       last_poll_paint_tick; /* this session's last poll-driven invalidate (the cooldown is per session) */
    RenderStorm poll_storm;    /* render.poll_storm: poll invalidates with no output (scrolled back) */
    RenderStuck poll_stuck;    /* render.stuck_dirty from the poll tick: a background tab's dirty row */
    /* Connection thread state */
    ConnState       conn_state;
    struct ConnJob *conn_job;      /* the attempt in flight, or NULL; this
                                     * session holds the UI's reference */
    AdminPty       *admin_start;   /* an administrator shell not yet running, or NULL */
    Profile         conn_profile;  /* the profile; the thread gets a copy */
    char            conn_error[512]; /* last connection error (UI thread only) */
    ULONGLONG       conn_start_ms;
    int             conn_dots;     /* dots appended so far */
    AiSessionState ai_state;       /* per-session AI conversation */
    /* Local sessions only: which shell the resolver picked, as the AI system
     * prompt names it ("PowerShell", "Git bash", "MSYS2", "cmd", "custom").
     * Empty for an SSH session, which is what the panel is told then. */
    char      shell_name[32];
    int       platform_locked;   /* profile named an explicit platform -- detection may not override it */
    int       platform_scanned;  /* detection is done (resolved via banner, or gave up after the tick bound) */
    int       platform_scan_ticks; /* data-bearing poll ticks spent scanning so far; bounds platform_scanned */
    DWORD     last_socket_data_tick;  /* GetTickCount() of last libssh2 recv() */
    DWORD     last_keepalive_tick;    /* GetTickCount() of last keepalive_send() */
    DWORD     last_user_input_tick;   /* GetTickCount() of last user activity */
    /* GetTickCount() of the last keystroke or paste actually written to
     * *this* session's terminal -- a narrower subset of
     * last_user_input_tick above, which also counts AI-panel typing and
     * mouse-wheel scrolling. Bumped only from session_mark_terminal_input()
     * (the WM_CHAR/WM_SYSCHAR/WM_KEYDOWN/WM_SYSKEYDOWN handlers and the
     * paste path). SessionIo.last_input_tick points here, not at
     * last_user_input_tick, so the AI dispatcher's no-prefix keystroke
     * guard (dispatch_keystroke_too_recent(), src/core/dispatch_line_clear.h)
     * cannot be triggered by typing the AI's next question or scrolling
     * the terminal to look at earlier output. */
    DWORD     last_term_input_tick;
    /* Diagnostics for Mark Issue (issue.term): GetTickCount() of the last
     * poll that delivered bytes (0 = never), and the outcome of the user's
     * keystroke/paste writes (src/core/write_stats.h: last rc, failed or
     * short calls, tick of the last write itself -- not of the key press,
     * which last_term_input_tick records). Zeroed in create_session(). */
    DWORD      last_recv_tick;
    WriteStats wstats;
    /* The tab's stall warning: the outgoing queue holds bytes the server has
     * not accepted for WRITE_STALL_MS (src/core/write_stall.h). Zero = idle. */
    WriteStall wstall;
    /* Unanswered input (src/core/input_stall.h): armed by a keystroke or paste
     * written to an SSH session, disarmed by any received byte. ka_applied_s is
     * the SSH keepalive interval last handed to libssh2, so it is changed only
     * when the wanted one changes. */
    InputStall input_stall;
    int        ka_applied_s;
    /* Mouse-wheel remainder in WHEEL_DELTA units: precision touchpads and
     * smooth-scroll mice send deltas below one notch, which would truncate to
     * zero lines each time (term_wheel_lines()). */
    int       wheel_accum;
    int       hwheel_accum;     /* the horizontal wheel's own remainder */
    /* Mouse buttons a program has been told are down (xterm mouse
     * reporting, src/core/mouse_report.h). Reset in create_session(). */
    MouseTracker mouse;
    uint64_t  prev_bytes_read;        /* SshSession.bytes_read_total snapshot */
    /* The terminal selection, PuTTY style (spec
     * docs/superpowers/specs/2026-10-20-putty-selection-design.md): per
     * session, buffer-absolute, zeroed in create_session(). */
    Selection sel;
    /* Throttle for a top-anchored session's transport resizes (spec section
     * 5.2): prt_init() in create_session() and again wherever a transport is
     * published, so no connection inherits the last one's state. */
    PtyResizeThrottle resize_thr;
    const char *resize_why;           /* why= of the size resize_thr holds */
    struct Session *next;
} Session;

/* One SSH connection attempt. The connection thread works only on this --
 * never on the Session -- so closing the tab or exiting while it is still
 * connecting (host-key prompt, passphrase prompt, slow TCP connect) cannot
 * free memory under it. Two references (src/core/worker_life.h): the
 * session's (Session.conn_job) and the thread's. WM_CONN_DONE carries the
 * job id, which the UI resolves against the session list; a session that
 * is gone just orphans its job, and the thread frees it on the way out,
 * together with any SSH session it opened. */
typedef struct ConnJob {
    WorkerLife  life;
    unsigned    id;
    HWND        hwnd;           /* main window: PostMessage and prompt owner */
    unsigned    log_id;         /* the session's debug-log id (Session.log_id) */
    Profile     profile;        /* copy, wiped on free */
    int         hostkey_strict; /* host_key_verification == "strict", snapshotted
                                  * on the UI thread -- the thread never reads
                                  * g_config */
    int         cols, rows;     /* PTY size at start */
    SshSession *ssh;            /* results: handed to the Session on success */
    SSHChannel *channel;
    int         result;         /* 0=ok, 1=tcp/ssh, 2=auth, 3=channel */
    char        error[512];
    int         is_telnet;      /* the profile is a telnet one: no libssh2 */
    SOCKET      tn_sock;        /* telnet: the connected socket until WM_CONN_DONE
                                 * takes it (INVALID_SOCKET otherwise) */
    TnConnOutcome tn_outcome;
    /* The ConnUiRequest the worker is currently blocked on (conn_ui_ask()),
     * if any -- see src/core/conn_prompt.h for the ownership protocol this
     * slot implements and conn_ui_request_cancel()/the WM_CONN_PROMPT
     * handler below for how it's used. This slot says nothing about
     * whether `job` itself (this ConnJob) is still alive: showing a modal
     * dialog pumps the whole thread's message queue, so anything can
     * happen underneath it, including this job being cancelled and freed.
     * Never hold a ConnJob* across a call that can pump messages -- always
     * re-resolve it from the live session list by job id first. */
    ConnPromptSlot pending_req;
    /* A password the user typed into the SSH password box with "Save password
     * to this profile" ticked. Set by the worker only after authentication
     * succeeded; WM_CONN_DONE saves it and wipes it (conn_job_free wipes it
     * on every other path). Never kept for a reconnect. */
    char        save_password[256];
    int         save_requested;
} ConnJob;

/* Connection jobs allocated and not yet freed, process-wide. Exit waits a
 * bounded time for orphaned ones to finish (see WM_DESTROY and ui_run). */
static volatile LONG g_live_conn_jobs = 0;

static void conn_job_free(ConnJob *j)
{
    if (!j) return;
    if (j->channel) {
        /* A channel still here was never handed to a Session (a failed or
         * abandoned attempt). ssh_channel_free() waits for the server's close
         * on a blocking session; on a hung server that would stall this
         * thread (often the UI thread) for the whole 15 s setup limit, so
         * shorten it. libssh2 checks in whole seconds and the free makes two
         * calls: expect about 2-4 s at worst. Never 0, which waits without end.
         * A handed-off job has channel == NULL and is not touched. */
        ssh_session_set_timeout(j->ssh, 1);
        ssh_channel_free(j->channel);
    }
    if (j->ssh) ssh_session_free(j->ssh);
    if (j->tn_sock != INVALID_SOCKET) closesocket(j->tn_sock);
    secure_zero(&j->profile, sizeof(j->profile));
    secure_zero(j->save_password, sizeof(j->save_password));
    free(j);
    InterlockedDecrement(&g_live_conn_jobs);
}

/* Drop one side's reference; the last one frees the job. */
static void conn_job_release(ConnJob *j)
{
    if (j && worker_life_release(&j->life))
        conn_job_free(j);
}

/* ---- Connect-thread UI prompts (host-key decision, passphrase) --------- */
/*
 * The connection thread cannot show a modal dialog itself -- a window
 * owned by the main (UI) thread's hwnd must be created and pumped on that
 * thread, not on a background thread. Instead it fills in a ConnUiRequest,
 * publishes it on the job's slot (ConnJob.pending_req, src/core/conn_prompt.h)
 * and posts WM_CONN_PROMPT, then blocks on `done_event`. The UI thread's
 * WM_CONN_PROMPT handler (see WndProc) shows the same dialog it always
 * has, writes the answer into the request and signals the event.
 *
 * If the window is closing, the connection is cancelled, or the tab is
 * closed while the worker waits, conn_ui_request_cancel() -- called from
 * the same places that already call worker_life_cancel() on the job, in
 * that order (see the comment there) -- claims the request itself,
 * resolves it as rejected and signals the event, so the worker never
 * hangs. conn_prompt_slot_claim()/conn_prompt_slot_cancel_and_claim()
 * (src/core/conn_prompt.h) are what make it safe for either side to touch
 * the request's memory at all: whichever one wins the claim is its sole,
 * exclusive owner from then on. See the WM_CONN_PROMPT handler for why
 * the UI side must still re-derive both the ConnJob and the request from
 * scratch (by job id, then conn_prompt_slot_holds()) after showing the
 * dialog, rather than trust the pointers it started with.
 *
 * WM_CONN_PROMPT's wParam packs both the job id and the slot's generation
 * number for this publish (conn_prompt_slot_publish()'s return value)
 * into one 64-bit WPARAM -- see CONN_PROMPT_WPARAM()/_JOB_ID()/_SEQ()
 * below. The generation is what stops a stale message from matching a
 * request it doesn't belong to: connection_thread can ask twice in a row
 * on the same job (host-key, then passphrase), each from a `ConnUiRequest
 * req` local at the very same call site, which a compiler is free to
 * place at the exact same stack address once the first call has
 * returned. A message carrying only the address and the job id could
 * then, in principle, be read as referring to the second request even
 * though it was posted for the first -- the generation number, carried
 * in the message itself rather than read back out of the (possibly
 * already-reused) request memory, rules that out.
 *
 * Two jobs can end up with prompts nested inside each other's dialogs
 * (GetMessage pumps the whole thread, so WM_CONN_PROMPT for job B can be
 * dispatched from inside job A's own modal loop). Nesting isn't prevented
 * -- each prompt's loop now watches only its own window (see
 * pw_prompt_show()), so one closing can no longer be confused for the
 * other closing, and each job's slot/claim protocol is independent of
 * every other job's. Deferring the second prompt until the first closes
 * would avoid the double dialog on screen, but needs its own queue and
 * its own interaction with cancellation (what happens to a deferred
 * request for a job that gets cancelled before its turn?) for a rare
 * case (two connections needing a decision at nearly the same moment)
 * that is already correct, just not the prettiest possible UI -- not
 * worth it here.
 */

typedef struct ConnUiRequest {
    ConnUiKind kind;
    /* CONN_UI_HOSTKEY: dlg_msg/title/flags are stack buffers owned by the
     * worker, valid for the request's whole lifetime (the worker only
     * frees its stack frame after done_event is signalled). */
    const char *title;
    const char *message;
    UINT        mb_flags;
    /* CONN_UI_KBDINT: the server's prompt (spec section 5). `message` is the
     * detail line, as for the password box; kb_name is the caption suffix,
     * kb_text the text area and kb_prompt the label, all sanitised. These
     * are pointers into the worker's SshKbdAsk, safe for the same reason
     * `title`/`message` are: the worker's frame outlives the request until
     * done_event is signalled. kb_offer_save is the matcher's verdict; the
     * UI thread adds the profile-match condition before showing the tick. */
    const char *kb_name;
    const char *kb_text;
    const char *kb_prompt;
    int         kb_echo;
    int         kb_offer_save;
    /* CONN_UI_PASSPHRASE / CONN_UI_PASSWORD / CONN_UI_KBDINT (the latter two's
     * `message` is the detail line): filled by the UI thread iff it resolves
     * the request with answer=1 (OK pressed); wiped by whichever side last
     * touches it. The "Save password to this profile" tick lands in `save`. */
    char        passphrase[256];
    int         save;
    HANDLE      done_event;
    /* Written by whichever side wins the slot claim, always *before*
     * SetEvent(done_event) -- that ordering (a plain write, then the
     * Win32 event) is what makes it safe for conn_ui_ask() to read this
     * back after WaitForSingleObject() returns without its own atomics:
     * the claim already guarantees exclusive access, so there is nothing
     * left to race. */
    int         answer;
} ConnUiRequest;

/* WPARAM is 64-bit on this project's one target (x86_64-w64-mingw32, per
 * CLAUDE.md) -- plenty of room for two 32-bit values. */
#define CONN_PROMPT_WPARAM(job_id, seq) \
    (((WPARAM)(seq) << 32) | (WPARAM)(unsigned)(job_id))
#define CONN_PROMPT_WPARAM_JOB_ID(wp) ((unsigned)((wp) & 0xFFFFFFFFu))
#define CONN_PROMPT_WPARAM_SEQ(wp)    ((unsigned)((wp) >> 32))

/* Take ownership of job `j`'s currently pending request, if any, resolve it
 * as rejected and wake whichever thread is waiting on it. Idempotent and
 * safe to call from either thread, any number of times (a second call
 * after the request has already been claimed -- by this same cancel, or by
 * the UI thread resolving it with a real answer -- is a no-op, per
 * conn_prompt_slot_cancel_and_claim()), which is also what performs the
 * "cancel the slot, then claim" ordering this depends on -- see its doc
 * in src/core/conn_prompt.h for why that has to be one function. */
static void conn_ui_request_cancel(ConnJob *j)
{
    if (!j) return;
    ConnUiRequest *owned =
        (ConnUiRequest *)conn_prompt_slot_cancel_and_claim(&j->pending_req);
    if (!owned) return;
    if (conn_ui_kind_has_secret(owned->kind))
        secure_zero(owned->passphrase, sizeof(owned->passphrase));
    owned->answer = 0;
    SetEvent(owned->done_event);
}

/* Worker-thread side: publish the filled request, post WM_CONN_PROMPT and
 * block until the UI thread answers it or the job is cancelled. Returns the
 * dialog's answer (e.g. IDYES/IDNO for the host-key box, 1/0 for "text
 * entered") or 0 (reject) if the request was cancelled instead of answered,
 * including a PostMessage failure -- treated the same as a cancel, fail
 * closed. For a kind that carries a typed secret, `secret_out` (a
 * caller-owned buffer of `cap` bytes, at most 256 are used) receives the
 * entered text iff the return value is nonzero, and the tick goes to
 * *save_out; the request's own copy is always wiped with secure_zero()
 * before returning, whether or not it was used. `req` is the caller's stack
 * object. */
static int conn_ui_run(ConnJob *j, ConnUiRequest *req, char *secret_out, size_t cap,
                       int *save_out)
{
    req->answer = 0;

    req->done_event = CreateEventA(NULL, TRUE, FALSE, NULL);
    if (!req->done_event) return 0; /* fail closed: can't wait, so reject */

    /* Publish before checking whether we've been cancelled -- see
     * conn_prompt_slot_publish()'s doc for why that order is required.
     * Checked two ways, belt and suspenders: the slot's own sticky flag
     * (self-contained -- correct regardless of call-site ordering, since
     * conn_ui_request_cancel() always cancels its slot before claiming)
     * and WorkerLife's (which free_session()/start_connection() set
     * *before* calling conn_ui_request_cancel(), specifically so this
     * check sees it too). */
    unsigned seq = conn_prompt_slot_publish(&j->pending_req, req);

    if (worker_life_cancelled(&j->life) ||
        conn_prompt_slot_cancelled(&j->pending_req) ||
        !PostMessage(j->hwnd, WM_CONN_PROMPT,
                      CONN_PROMPT_WPARAM(j->id, seq), (LPARAM)req)) {
        /* Either already cancelled, or the post failed (window gone) --
         * reclaim it ourselves; a no-op if a concurrent UI-thread cancel
         * already claimed it first (conn_prompt_slot_claim() is safe to
         * call either way). */
        if (conn_prompt_slot_claim(&j->pending_req, req, seq)) {
            req->answer = 0;
            SetEvent(req->done_event);
        }
    }

    WaitForSingleObject(req->done_event, INFINITE);
    CloseHandle(req->done_event);

    int answer = req->answer;
    if (conn_ui_kind_has_secret(req->kind) && secret_out && cap > 0 && answer) {
        size_t n = cap < sizeof(req->passphrase) ? cap : sizeof(req->passphrase);
        strncpy(secret_out, req->passphrase, n - 1u);
        secret_out[n - 1u] = '\0';
        if (save_out) *save_out = req->save;
    }
    secure_zero(req->passphrase, sizeof(req->passphrase));
    return answer;
}

/* Worker-thread side: ask the UI thread to show the host-key, passphrase or
 * password dialog and block until it is answered or the job is cancelled
 * (conn_ui_run() has the contract). On CONN_UI_PASSPHRASE / _PASSWORD,
 * `passphrase_out` (a caller-owned buffer of at least 256 bytes) receives
 * the entered text iff the return value is nonzero. */
static int conn_ui_ask(ConnJob *j, ConnUiKind kind, const char *title,
                        const char *message, UINT mb_flags,
                        char *passphrase_out, int *save_out)
{
    ConnUiRequest req;
    memset(&req, 0, sizeof(req));
    req.kind     = kind;
    req.title    = title;
    req.message  = message;
    req.mb_flags = mb_flags;
    return conn_ui_run(j, &req, passphrase_out, 256, save_out);
}

/* What conn_kbd_ask() needs besides the job: the "profile -- user@host"
 * detail line, built once per connection (the password box shows the same
 * line). It lives in conn_authenticate()'s frame, which outlives every
 * prompt that function asks. */
typedef struct {
    ConnJob *j;
    char     detail[512];
} ConnKbdUi;

/* SshKbdCtx.ask: shows one keyboard-interactive prompt. `ui_user` is the
 * ConnKbdUi. Returns 1 for OK (answer and *save filled), 0 for Cancel or a
 * cancelled request. The kb_* pointers go straight into the request, which
 * is safe because the round's SshKbdAsk, like this frame, outlives the
 * request until done_event is signalled. */
static int conn_kbd_ask(void *ui_user, const SshKbdAsk *q, char *answer, size_t cap, int *save)
{
    ConnKbdUi *ui = (ConnKbdUi *)ui_user;
    ConnUiRequest req;
    int tick = 0;
    memset(&req, 0, sizeof(req));
    req.kind          = CONN_UI_KBDINT;
    req.message       = ui->detail;
    req.kb_name       = q->name;
    req.kb_text       = q->text;
    req.kb_prompt     = q->label;
    req.kb_echo       = q->echo;
    req.kb_offer_save = q->offer_save;
    if (save) *save = 0;
    int ok = conn_ui_run(ui->j, &req, answer, cap, &tick);
    if (ok && save) *save = tick;
    return ok;
}

/* Build the known_hosts file path: %APPDATA%\sshclient\known_hosts.
 * Returns -1 if APPDATA is unset/empty or the resulting path would be
 * truncated -- callers must not fall back to a relative "known_hosts": that
 * would read/write whatever happens to be in the process's current
 * directory, silently trusting or losing host keys. Returns 0 on success. */
static int get_knownhosts_path(char *buf, size_t n)
{
    char appdata[MAX_PATH];
    DWORD len = GetEnvironmentVariableA("APPDATA", appdata, sizeof(appdata));
    if (len == 0 || len >= sizeof(appdata)) {
        return -1;
    }
    int written = snprintf(buf, n, "%s\\sshclient\\known_hosts", appdata);
    if (written <= 0 || (size_t)written >= n) {
        return -1;
    }
    /* Create the directory if it doesn't exist -- its failure surfaces
     * later as a write error from knownhosts_add(). */
    char dir[MAX_PATH];
    snprintf(dir, sizeof(dir), "%s\\sshclient", appdata);
    CreateDirectoryA(dir, NULL); /* OK if already exists */
    return 0;
}

static HWND g_hwndTabs = NULL;
static Renderer g_renderer = {0};
static Config *g_config = NULL;
static HINSTANCE g_hInst = NULL;
static Session *g_active_session = NULL;
static Session *g_session_list = NULL;
static char g_config_path[MAX_PATH]; /* M-8: absolute path resolved at startup */
/* M3: set at startup when nutshell.config exists but this process could not
 * read it (locked by another program or AV, larger than the size limit, a
 * permissions problem) -- as opposed to no file being there at all, the
 * ordinary first-run case. Saving over a file this process merely failed
 * to open would replace the user's real config with defaults for no
 * reason; every save site (this file, session_manager.c, settings.c) is
 * passed an empty config_path instead of g_config_path whenever this is
 * set, which config_save() already refuses to write to (see its own top-of
 * -function comment), so nothing needs to check this flag directly. */
static int g_config_save_disabled = 0;
/* Launch notices queued by WM_CREATE (by value), shown at the top of
 * WM_STARTUP_CONNECT once the window and theme exist. */
static NoticeQueue g_launch_notices;
static CliAction g_startup_action = CLI_RUN;
static char g_startup_arg[256];
static char g_startup_demo_state[CLI_DEMO_STATE_MAX];
static char g_startup_theme[CLI_THEME_MAX];
static char g_self_report_path[CLI_REPORT_MAX];
static int  g_self_report_failed;
static int  g_self_report_sapi;       /* --self-report-sapi */
static HWND g_hwndAiChat = NULL;
static HMENU g_hAiApprovalMenu = NULL;   /* View > AI Approval, NULL while the AI is off */
static HFONT g_hMenuFont = NULL;
static HWND g_hwndScrollbar = NULL;

/* Right-click paste hold in progress, and the session it began in: a tab
 * switch before the timer fires must not paste into the new tab. */
static RclickPaste g_rclick;
static void       *g_rclick_session = NULL;

/* Ends a hold: release, focus loss, deactivation, tab change or destruction. */
/* True while the right button is really down. GetKeyState is this thread's
 * logical state: press in the terminal, drag out and release over another
 * program and we never see the release, so it stays "down". The physical
 * state (GetAsyncKeyState, the left button when the buttons are swapped)
 * catches that. */
static bool rclick_button_still_down(void)
{
    int phys = GetSystemMetrics(SM_SWAPBUTTON) ? VK_LBUTTON : VK_RBUTTON;
    return (GetKeyState(VK_RBUTTON) & 0x8000) &&
           (GetAsyncKeyState(phys) & 0x8000);
}

/* The terminal is drawn in hwnd itself; the AI panel, scrollbar and tab bar
 * are child windows, so a pointer over one of them is not over the terminal. */
static bool rclick_cursor_over_terminal(HWND hwnd)
{
    POINT pt;
    if (!GetCursorPos(&pt)) return false;
    return WindowFromPoint(pt) == hwnd;
}

/* Whether a program has the mouse for the active tab (Shift ignored). */
static int rclick_reporting_now(void)
{
    Session *rs = g_active_session;
    return rs && rs->term &&
           mouse_reporting(&rs->term->mouse, rs->term->scrollback_offset == 0);
}

static void rclick_paste_abort(HWND hwnd)
{
    rclick_paste_cancel(&g_rclick);
    g_rclick_session = NULL;
    if (hwnd) KillTimer(hwnd, IDT_RCLICK_PASTE);
}
static const ThemeColors *g_theme = NULL;
static ThemeTokens g_tokens; /* resolved from g_theme wherever g_theme is (re)assigned */

const ThemeTokens *ns_tokens(void) { return &g_tokens; }

static void update_scrollbar(HWND hwnd); /* forward declaration */
static void paste_cancel(void);          /* forward declaration */
static void notice_later(HWND hwnd, NoticeMsgId id, const char *text); /* forward declaration */
static HMENU create_app_menu(void);      /* forward declaration */
static void on_ai_clicked(void);         /* forward declaration */
static void ai_feature_on(HWND hwnd);    /* forward declaration */
static void ai_feature_off(HWND hwnd);   /* forward declaration */
static void key_oneshot_clear(void);     /* forward declaration */
/* g_char_in is the one decoder for the window: a UTF-16 unit from WM_CHAR or
 * WM_SYSCHAR, a surrogate pair arriving as two of them. WM_IME_CHAR reaches
 * DefWindowProcW, which turns it into WM_CHARs for this window, so IME text
 * takes the same path. */
static Utf16Input g_char_in;

/* ---- Docked AI panel state ---- */
#include "ai_dock.h"
static int g_ai_docked = 1;           /* 1=docked (default), 0=floating */
static int g_ai_panel_width = 0;      /* current docked panel width in px, 0=closed */
static int g_ai_target_width = 0;     /* animation target width */
static int g_ai_last_width = 0;       /* remembered width for re-open (resets on app start) */
static int g_ai_anim_from = 0;        /* animation start width (for close: current, open: 0) */
static int g_ai_caret_due = 0;        /* 1: scroll the message box to its caret after the slide */
static int g_ai_splitter_dragging = 0;
static int g_ai_reopen_after_connect = 0; /* reopen AI panel after first session connects */

/* The width the docked panel takes from a client area this wide, 0 when it
 * takes none (closed, or floating). */
static int docked_panel_width(int client_w)
{
    if (!g_ai_docked || !g_hwndAiChat || !IsWindowVisible(g_hwndAiChat)) return 0;
    return ai_dock_shown_width(g_ai_panel_width, client_w);
}

/* ---- Acorn watermark state ---- */
static ULONG_PTR g_gdip_token = 0;
static GpImage  *g_acorn_image = NULL;

/* ---- Animation timer (Design-System Foundation, task 8) ----
 * One 16ms WM_TIMER for the whole main window, driving a small NsAnimList.
 * Each animated element (currently just the AI dock slide) gets an id in
 * ANIM_ID_AI_DOCK below; the timer steps every tracked animation, applies
 * whatever changed, and kills itself once the list goes empty. */
#define ANIM_TIMER_ID        4
#define ANIM_TIMER_INTERVAL 16           /* ~60fps */
enum { ANIM_ID_AI_DOCK = 0 };
static NsAnimList g_anim_list = {0};

/* Reduced-motion flag: read at startup and on WM_SETTINGCHANGE via
 * SPI_GETCLIENTAREAANIMATION. Non-zero means animations should snap
 * straight to their end state. */
static int g_reduced_motion = 0;

int ns_reduced_motion(void) { return g_reduced_motion; }

/* Read the current system "client area animation" setting into
 * g_reduced_motion. Called at WM_CREATE and on every WM_SETTINGCHANGE. */
static void refresh_reduced_motion(void)
{
    BOOL anim_enabled = TRUE;
    SystemParametersInfoA(SPI_GETCLIENTAREAANIMATION, 0, &anim_enabled, 0);
    g_reduced_motion = anim_enabled ? 0 : 1;
}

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
static void session_mark_terminal_input(void) {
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
static void session_note_write(Session *s, int rc, size_t want, const char *src)
{
    if (!s) return;
    if (write_stats_note(&s->wstats, rc, want, (unsigned long)GetTickCount()))
        session_log_write_fail(s, rc, want, src);
    else if (want > 0)
        session_arm_input_stall(s);
}

/* A paste's aggregate of one-byte writes counts as one call. */
static void session_note_write_agg(Session *s, const WriteAgg *a, const char *src)
{
    if (!s) return;
    if (write_stats_note_agg(&s->wstats, a, (unsigned long)GetTickCount()))
        session_log_write_fail(s, a->rc, 1u, src);
    else
        session_arm_input_stall(s);
}

/* io.write plus session_note_write() for a single call. */
static int session_write_noted(Session *s, const char *data, size_t len,
                               const char *src)
{
    int rc = s->io.write(s->io.ctx, data, len);
    session_note_write(s, rc, len, src);
    return rc;
}

/* The window that takes terminal keystrokes is the main window: the terminal
 * click handler (WM_LBUTTONDOWN) reclaims focus with SetFocus(hwnd). If focus
 * sits in the AI panel (or any child of it) move it there. Called as the
 * panel hides: Win32 leaves focus on a hidden child, so without this every
 * key and Enter went to the invisible AI input box. `why` goes to the log. */
static void ai_panel_release_focus(HWND hwnd, const char *why)
{
    if (!g_hwndAiChat || !IsWindow(g_hwndAiChat) || !hwnd) return;
    const char *role = ai_chat_focus_role(g_hwndAiChat, GetFocus());
    if (!role) return;
    SetFocus(hwnd);
    DLOG(DLOG_GENERAL, DLOG_DEBUG, g_active_session ? g_active_session->log_id : 0u,
         "ui.focus", "from=%s to=main why=%s", role, why);
}

/* Invalidate only the terminal area (below the tab strip), not the tabs.
 * `why` names the caller in the render "invalidate" log event. */
static void invalidate_terminal_why(HWND hwnd, const char *why)
{
    RECT rc;
    GetClientRect(hwnd, &rc);
    rc.top = g_tab_height;
    DLOG(DLOG_RENDER, DLOG_TRACE, g_active_session ? g_active_session->log_id : 0u,
         "invalidate", "rect=%ld,%ld,%ld,%ld why=%s",
         (long)rc.left, (long)rc.top, (long)rc.right, (long)rc.bottom, why);
    InvalidateRect(hwnd, &rc, FALSE);
}

static void invalidate_terminal(HWND hwnd)
{
    invalidate_terminal_why(hwnd, "other");
}

/* Force a full repaint: marks every terminal row dirty AND invalidates the
 * display-buffer shadow, so the next WM_PAINT redraws every cell. Use for
 * state transitions outside WM_SIZE — tab switch, disconnect, reconnect —
 * because InvalidateRect alone is not enough: the renderer's cell-level
 * dirty check would still skip cells that match the stale shadow. */
static void force_full_terminal_repaint(HWND hwnd, Terminal *term)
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
static void session_send_resize(Session *s, int cols, int rows)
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
static bool session_resize_term(Session *s, int cols, int rows, const char *why)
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
static void session_fit_grid(Session *s, int cols, int rows, const char *why)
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
static void session_take_resize(HWND hwnd, Session *s, int flush)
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
        update_scrollbar(hwnd);
    }
}

/* Why the next WM_SIZE resizes the terminal, for the term.resize log line
 * (why=). NULL means a system WM_SIZE ("size"); the synthetic SendMessage
 * sites below set it around the call and restore what was there. */
static const char *g_size_why;

static void send_size_why(HWND hwnd, const char *why)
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
static void sync_session_grid(HWND hwnd, Session *s)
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

/* Paint cooldown: cap repaints at ~60fps to prevent thrashing on heavy output */
#define PAINT_COOLDOWN_MS 16

/* Set by WM_SIZE(SIZE_MINIMIZED), cleared by the next WM_SIZE. The window
 * surface does not survive the iconic state, but the renderer's
 * display-buffer shadow does, so the restore repaint would skip every
 * "unchanged" cell and leave the terminal band blank. */
static bool g_iconic;

/* ---- Paste state machine (timer-driven, non-blocking) ------------------- */
#define PASTE_TIMER_ID 3

typedef struct {
    char       *buf;       /* malloc'd copy of clipboard text */
    char       *pos;       /* current read position within buf */
    HWND        hwnd;      /* window to repaint */
    int         delay_ms;  /* inter-line delay */
    void       *io_ctx;    /* target transport, compared by identity (paste continues across tab switches) */
    int       (*io_write)(void *ctx, const char *data, size_t len);
    bool        bracketed; /* send \033[201~ when paste completes */
    bool        local;     /* send \r for a line end: a console child reads Enter, not LF */
    size_t      sent;      /* bytes the transport accepted so far, for the stopped-paste notice */
    size_t      total;     /* bytes the whole paste translates to */
    struct Session *session; /* the target, for write diagnostics only; valid while io_ctx is
                              * (a closing tab cancels its paste before the session is freed) */
} PasteState;

/* Send one clipboard line to a transport, mapping line ends the way that
 * transport expects. SSH gets what it always got -- \r dropped, \n sent. A
 * local session gets \r for the line end instead, because the console child
 * on the other side of the pseudo-console reads Enter, not LF (spec section
 * 3, "Writing"). */
static PasteWriteResult paste_chunk_write(void *ctx,
                              int (*write_fn)(void *, const char *, size_t),
                              const char *p, size_t chunk, bool local,
                              WriteAgg *agg)
{
    /* One write per chunk of the line instead of one per byte; the line-end
     * mapping above is done by paste_write_chunked_ex(). */
    return paste_write_chunked_ex(p, chunk, local ? 1 : 0, write_fn, ctx,
                                  PASTE_WRITE_CHUNK, agg);
}

static PasteState g_paste = {0};

/* The session whose terminal drag holds the mouse capture, or NULL. A tab
 * switch or close mid-drag ends that drag and releases the capture through
 * it (spec section 2.5). */
static Session *g_drag_session = NULL;

/* The button that owns that drag, MK_LBUTTON or MK_MBUTTON (0 with no drag).
 * The other button's press is ignored and its release does not end the drag,
 * so a left drag is not hijacked by a stray middle click. */
static int g_drag_button = 0;
static AltTap g_alt_tap;   /* a mouse press while Alt is down: its release must not open the menu */

/* The last press in the terminal, from either message, so the next press can
 * continue the click cycle 1, 2, 3, 1, ... (spec section 1). A Shift or
 * middle-click extend is not a press of the cycle and leaves it alone. */
static struct { DWORD tick; int x, y, count; } g_last_press = { 0, 0, 0, 0 };

/* Set in WM_KEYDOWN when Ctrl+Shift+C copies, so the WM_CHAR that
 * TranslateMessage still queues for 0x03 is swallowed instead of being sent
 * to the shell as SIGINT. Plain Ctrl+C never sets it: it always interrupts
 * (spec section 6.1). Same pattern as Ctrl+V's 0x16. */
static bool g_ctrlc_swallow_char = false;

/* ---- Terminal selection (spec 2026-10-20-putty-selection-design.md 2.7) ---- */

/* End the drag that holds the capture. Forget it first, so the
 * WM_CAPTURECHANGED that ReleaseCapture() sends synchronously finds no drag;
 * then release only if this window still holds the capture. */
static void end_terminal_drag(HWND hwnd)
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
static bool sync_selection(HWND hwnd, Session *s)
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
static bool copy_terminal_selection(HWND hwnd, Session *s)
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
static void start_terminal_drag(HWND hwnd, Session *s, int px, int py, int clicks, bool block)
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
static void extend_terminal_drag_from(HWND hwnd, Session *s, int px, int py, int button)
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
static void extend_terminal_drag(HWND hwnd, Session *s, int px, int py)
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
static int terminal_press_clicks(int x, int y)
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
static bool release_terminal_drag(HWND hwnd, LPARAM lParam, int button)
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
static void selection_tick(HWND hwnd)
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
                update_scrollbar(hwnd);
                force_full_terminal_repaint(hwnd, t);
            }
            extend_terminal_drag(hwnd, d, d->sel.last_x, d->sel.last_y);
        }
    }
    for (Session *s = g_session_list; s; s = s->next)
        (void)sync_selection(hwnd, s);
}

/* Settings that reach a live terminal: applied when a session is created and
 * again for every open tab after Settings saves. */
static void apply_terminal_settings(Session *s) {
    if (!s || !s->term) return;
    s->term->ed3_clears = !g_config || g_config->settings.clear_erases_scrollback != 0;
    term_set_alt_scroll_default(s->term, g_config &&
                                g_config->settings.alt_screen_wheel == ALT_WHEEL_ARROWS);
}

/* ---- Caption: the program's title (OSC 0/2) after "Nutshell v<version> - " ---------- */

static bool    g_issue_flash = false;       /* Mark Issue's caption is showing */
static Session *g_cap_session = NULL;       /* the pair the shown text was built from */
static uint32_t g_cap_seq     = 0;
static char    g_cap_text[512];             /* the text last set (or due) */
static bool    g_cap_have_text = false;

/* Rebuilds the caption from the active tab's title. Sets it only when the text
 * changed, or when force is set (the issue flash overwrote it). While the
 * flash shows, nothing is set. */
static void window_caption_refresh(HWND hwnd, bool force)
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
static void window_caption_tick(HWND hwnd)
{
    uint32_t seq = (g_active_session && g_active_session->term)
                       ? g_active_session->term->title_seq : 0u;
    if (g_active_session != g_cap_session || seq != g_cap_seq)
        window_caption_refresh(hwnd, false);
}

/* Sends the replies the parser queued (OSC colour queries) to the host. They
 * are the terminal's, not the user's: no write accounting, no input tick, no
 * scroll to the bottom. Runs after every io.poll. */
static void session_send_reply(Session *s)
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

static Session *create_session(int rows, int cols) {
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
     * reads it) and for the SSH-only last_socket_data_tick,
     * last_keepalive_tick and prev_bytes_read fields (nothing reads them
     * before session_connect() or the first successful recv() sets them).
     * last_term_input_tick is different: a session driven entirely from
     * the AI panel may never
     * get a single terminal keystroke, and ai_chat_dispatch_tick()'s no-prefix
     * safety check (SessionIo.last_input_tick, src/term/session_io.h)
     * reads it on the very first command of such a session -- an
     * indeterminate value there is compared against GetTickCount() as if
     * it meant something. Zero reads as "long ago", the correct default
     * for "never". */
    s->last_socket_data_tick = 0;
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
    s->prev_bytes_read       = 0;
    s->next = g_session_list;
    g_session_list = s;
    return s;
}

/* The pointer the AI panel is handed: NULL unless this session actually has
 * a transport, so "no session" reads exactly as it did when the panel was
 * given s->channel. */
static SessionIo *session_io_ptr(Session *s)
{
    return (s && s->io.ctx) ? &s->io : NULL;
}

/* Back to idle: unarmed, the idle keepalive interval assumed (a new transport
 * starts at SSH_KEEPALIVE_IDLE_S), and the tab's warning off. */
static void session_input_stall_reset(Session *s)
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
static void mouse_release_capture(HWND hwnd, const Session *s);
static void session_close_io(Session *s)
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

/* Defined with session_send_bytes(); the session teardown paths need them. */
static void session_send_bytes_to(HWND hwnd, Session *s, const char *bytes, size_t n);
static void mouse_release_all(HWND hwnd, Session *s);

/* Drop the AI panel's pointers into this session before its transport dies.
 * The panel holds a SessionIo * into the Session struct, so it must be
 * cleared BEFORE io.close() -- spec section 2, "EOF and close order". */
static void ai_panel_detach(Session *s)
{
    if (s == g_active_session && g_hwndAiChat && IsWindow(g_hwndAiChat)) {
        ai_chat_set_session(g_hwndAiChat, NULL, NULL);
        ai_chat_set_shell_name(g_hwndAiChat, NULL);
    }
}

static void free_session(Session *s) {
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

static void on_tab_select(int index, void *user_data) {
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
    update_scrollbar(hParent);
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

static void on_tab_close(int index, void *user_data) {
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

/* The ordinary "not handled specially" step of a message loop --
 * ui_run()'s main loop and every nested modal loop in this file
 * (show_about_dialog() has its own, smaller variant since it has no
 * fallback-dispatch branch to share; pw_prompt_show() in pw_prompt.c
 * keeps a local TranslateMessage/DispatchMessage pair, as this is static) call this
 * for a message they don't intercept themselves, so they can never drift
 * apart on what "just pump it" means. */
static void pump_dispatch(MSG *m)
{
    /* Push-to-talk: NULL while voice is off, so nothing is hooked then. */
    if (g_voice_filter && g_voice_filter(m)) return;
    TranslateMessage(m);
    DispatchMessageW(m);
}

/* Return the directory that contains the running executable. */
static void get_exe_dir(char *buf, size_t n)
{
    if (!buf || n == 0) return;
    /* L: GetModuleFileNameA returns the buffer's own length (not 0, and not
     * an error GetLastError() reliably reports pre-Vista) when the path
     * was truncated to fit -- and does not guarantee NUL termination in
     * that case either. A truncated path is not safe to derive a
     * directory from: strrchr() below could find a '\\' that belongs to a
     * completely different, shorter, wrong directory (e.g. nutshell.exe
     * sitting under a very deeply nested path). Refuse rather than guess,
     * same as every other caller of this function already does when it
     * comes back empty. */
    DWORD len = GetModuleFileNameA(NULL, buf, (DWORD)n);
    if (len == 0u || len >= (DWORD)n) {
        buf[0] = '\0';
        return;
    }
    char *last = strrchr(buf, '\\');
    if (last) *last = '\0';
    else buf[0] = '\0';
}

/* M3: the config path to hand a dialog that may go on to config_save() --
 * "" (never g_config_path) once g_config_save_disabled is set, so every
 * such dialog's own config_save() call refuses to write (config_save()
 * already treats an empty path as "nowhere safe to save", see its own
 * top-of-function comment) instead of overwriting a config file this
 * process only failed to READ this run. */
static const char *active_config_path(void)
{
    return g_config_save_disabled ? "" : g_config_path;
}

/* Save a password the user typed into a prompt box onto the saved profile
 * that matches `session_profile` (kind, host, username, port). Logs only the
 * outcome, never the password. The local copy is wiped on every path. */
static void save_prompted_password(const Profile *session_profile, const char *password)
{
    int ok = 0;
    Profile *pr = (g_config && session_profile && password)
                      ? config_find_profile_match(g_config, session_profile) : NULL;
    if (pr) {
        char pw[sizeof(pr->password)];
        snprintf(pw, sizeof(pw), "%s", password);
        memcpy(pr->password, pw, sizeof(pr->password));
        secure_zero(pw, sizeof(pw));
        config_secret_drop_stale_preserved(pr->password, pr->password_enc_preserved,
                                           sizeof(pr->password_enc_preserved));
        ok = (config_save(g_config, active_config_path()) == 0);
    }
    DLOG(DLOG_GENERAL, DLOG_INFO, 0, "profile.password_saved", "ok=%d", ok);
}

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
static FILE *open_session_log(Session *s, const char *name, const char *hostname)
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
static int env_str(const char *name, char *out, size_t out_size)
{
    if (!name || !out || out_size == 0u) return 0;
    out[0] = '\0';
    DWORD n = GetEnvironmentVariableA(name, out, (DWORD)out_size);
    if (n == 0u || n >= (DWORD)out_size) { out[0] = '\0'; return 0; }
    return out[0] ? 1 : 0;
}

/* Hand the AI panel this session's terminal, transport and shell name in one
 * place, so the three never drift apart. NULL detaches. */
static void ai_panel_attach(Session *s)
{
    if (!g_hwndAiChat || !IsWindow(g_hwndAiChat)) return;
    ai_chat_set_session(g_hwndAiChat, s ? s->term : NULL, session_io_ptr(s));
    ai_chat_set_shell_name(g_hwndAiChat,
                           (s && s->shell_name[0]) ? s->shell_name : NULL);
}

/* Reopen the AI panel that was closed for the first session -- the SSH path
 * does this in WM_CONN_DONE, which a local session never reaches. */
static void ai_panel_reopen_if_due(const Session *s)
{
    if (g_ai_reopen_after_connect && s == g_active_session) {
        g_ai_reopen_after_connect = 0;
        on_ai_clicked();
    }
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
    s->last_socket_data_tick = tick_now;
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
        if (!env_str("USERNAME", user, sizeof(user)))
            (void)snprintf(user, sizeof(user), "%s", "local");
        if (!env_str("COMPUTERNAME", machine, sizeof(machine)))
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
static void admin_shell_step(HWND hwnd, Session *s)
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
    update_scrollbar(hwnd);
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

/* ---- Background connection thread --------------------------------------- */

static DWORD WINAPI connection_thread(LPVOID param);
static void telnet_connect_job(ConnJob *j);

/* Start the connection thread for `s` on a ConnJob of its own. Returns 1 if
 * it is running (s->conn_job holds the UI's reference), 0 if it could not
 * be started. */
static int start_connection(Session *s, HWND hwnd)
{
    if (!s) return 0;
    if (s->conn_job) {                    /* never two attempts at once */
        /* worker_life_cancel() before conn_ui_request_cancel() -- see the
         * matching comment in free_session(). */
        worker_life_cancel(&s->conn_job->life);
        conn_ui_request_cancel(s->conn_job);
        conn_job_release(s->conn_job);
        s->conn_job = NULL;
    }
    ConnJob *j = (ConnJob *)calloc(1, sizeof(*j));
    if (!j) return 0;
    InterlockedIncrement(&g_live_conn_jobs);
    worker_life_init(&j->life);
    conn_prompt_slot_init(&j->pending_req);
    j->id      = worker_life_next_id();
    j->hwnd    = hwnd;
    j->log_id  = s->log_id;
    j->profile = s->conn_profile;
    j->is_telnet = (profile_kind_of(s->conn_profile.kind) == PROFILE_KIND_TELNET);
    j->tn_sock   = INVALID_SOCKET;   /* calloc's 0 is a valid socket */
    /* Snapshot on the UI thread -- the worker thread never reads g_config. */
    j->hostkey_strict = (g_config &&
        _stricmp(g_config->settings.host_key_verification, "strict") == 0) ? 1 : 0;
    j->cols = (s->term && s->term->cols > 0) ? s->term->cols : 80;
    j->rows = (s->term && s->term->rows > 0) ? s->term->rows : 24;

    HANDLE h = CreateThread(NULL, 0, connection_thread, j, 0, NULL);
    if (!h) {
        conn_job_free(j);                 /* never shared */
        return 0;
    }
    CloseHandle(h);
    s->conn_job = j;
    return 1;
}

/* A telnet job: resolve and connect only. No libssh2, no known hosts, no
 * prompts. The socket goes to the Session in WM_CONN_DONE. */
static void telnet_connect_job(ConnJob *j)
{
    const ULONGLONG t_start = GetTickCount64();
    dlog_set_thread_tag("telnet");
    DLOG(DLOG_SSH, DLOG_INFO, j->log_id, "telnet.connect.start", "profile=%s",
         j->profile.name[0] ? j->profile.name : "-");
    if (dlog_content_enabled())
        DLOG(DLOG_SSH, DLOG_INFO, j->log_id, "telnet.connect.target",
             "host=%s port=%d", j->profile.host, j->profile.port);
    j->tn_outcome = telnet_io_connect(j->profile.host, j->profile.port, 4000,
                                      &j->tn_sock);
    j->result = (j->tn_outcome == TN_CONN_OK) ? 0 : 1;
    if (j->result == 0) {
        DLOG(DLOG_SSH, DLOG_INFO, j->log_id, "telnet.connect.done", "ms=%llu",
             (unsigned long long)(GetTickCount64() - t_start));
    } else {
        const char *oc = j->tn_outcome == TN_CONN_REFUSED ? "refused"
                       : j->tn_outcome == TN_CONN_TIMEOUT ? "timeout"
                       : j->tn_outcome == TN_CONN_RESOLVE ? "resolve" : "other";
        DLOG(DLOG_SSH, DLOG_WARN, j->log_id, "telnet.connect.fail",
             "outcome=%s ms=%llu", oc,
             (unsigned long long)(GetTickCount64() - t_start));
    }
    if (!worker_life_cancelled(&j->life))
        PostMessage(j->hwnd, WM_CONN_DONE, (WPARAM)j->id, 0);
    conn_job_release(j);
}

/* After a failed setup step: when libssh2 gave up on the limit in force
 * (`limit_ms`: the 15 s setup limit, or the 60 s a keyboard-interactive
 * answer earns, spec section 6), puts "Timed out after N s waiting for
 * host:port <stage>." into j->error and returns 1. Returns 0 (j->error
 * untouched) when the failure was something else, or the text did not fit,
 * so the caller's own message stands. */
static int conn_setup_timeout_error(ConnJob *j, SshSetupStage stage, long limit_ms)
{
    if (!ssh_session_timed_out(j->ssh)) return 0;
    return ssh_setup_timeout_text(stage, j->profile.host, j->profile.port,
                                  limit_ms, j->error,
                                  sizeof(j->error)) != 0;
}

/* ---- Authentication (spec sections 1-3, 6) ---------------------------- */

/* A short name for the log: which plan step an attempt ran. */
static const char *conn_auth_step_name(SshAuthStep step)
{
    switch (step) {
    case SSH_STEP_PUBLICKEY:      return "publickey";
    case SSH_STEP_KBDINT:         return "keyboard-interactive";
    case SSH_STEP_PASSWORD_SAVED: return "password-saved";
    case SSH_STEP_KBDINT_RETRY:   return "keyboard-interactive-retry";
    case SSH_STEP_PASSWORD_ASK:   return "password-typed";
    default:                      return "none";
    }
}

/* The parsed method set as bit names ("publickey,password"), for the log:
 * the raw server reply is never logged. */
static void conn_auth_method_names(unsigned offered, char *buf, size_t cap)
{
    static const struct { unsigned bit; const char *name; } k_names[] = {
        { SSH_AM_PUBLICKEY, "publickey" },
        { SSH_AM_PASSWORD,  "password" },
        { SSH_AM_KBDINT,    "keyboard-interactive" },
        { SSH_AM_OTHER,     "other" },
    };
    size_t n = 0;
    if (!buf || cap == 0) return;
    buf[0] = '\0';
    for (size_t i = 0; i < sizeof(k_names) / sizeof(k_names[0]); i++) {
        if (!(offered & k_names[i].bit)) continue;
        int w = snprintf(buf + n, cap - n, "%s%s", n ? "," : "", k_names[i].name);
        if (w < 0 || (size_t)w >= cap - n) { buf[n] = '\0'; return; }
        n += (size_t)w;
    }
    if (n == 0) snprintf(buf, cap, "none");
}

static void conn_log_auth_methods(ConnJob *j, unsigned offered)
{
    char names[64];
    conn_auth_method_names(offered, names, sizeof(names));
    DLOG(DLOG_SSH, DLOG_INFO, j->log_id, "connect.auth.methods", "offered=%s", names);
}

/* One INFO line per libssh2 authentication call. `k` is the keyboard-
 * interactive context of that call, NULL for every other method. */
static void conn_log_auth_attempt(ConnJob *j, const char *method, int rc, int timed_out,
                                  const SshKbdCtx *k)
{
    DLOG(DLOG_SSH, DLOG_INFO, j->log_id, "connect.auth.attempt",
         "method=%s result=%s rc=%d rounds=%d prompts=%d auto_answered=%d cancelled=%d aborted=%d",
         method, rc == 0 ? "ok" : (timed_out ? "timeout" : "fail"), rc,
         k ? k->rounds : 0, k ? k->prompts : 0, k ? k->auto_answered : 0,
         k ? k->cancelled : 0, k ? k->aborted : 0);
}

/* 1 when a publickey result means "the key file could not be used, so ask
 * for its passphrase": LIBSSH2_ERROR_FILE (-16) or, harmlessly,
 * LIBSSH2_ERROR_KEYFILE_AUTH_FAILED (-48). -18/-19 are the server refusing
 * a usable key and never open the box (spec section 3). */
static int conn_key_needs_passphrase(int rc)
{
    return rc == LIBSSH2_ERROR_FILE || rc == LIBSSH2_ERROR_KEYFILE_AUTH_FAILED;
}

/* Sets the auth timeout text for `limit_ms`; the fallback keeps j->error
 * non-empty if the host name made the proper text too long. */
static void conn_auth_timeout(ConnJob *j, long limit_ms)
{
    if (!conn_setup_timeout_error(j, SSH_STAGE_AUTH, limit_ms))
        snprintf(j->error, sizeof(j->error), "Timed out during authentication.");
}

/* The last-errno value the plan's transport-dead test should see. libssh2
 * 1.11 overwrites socket errors with -18 / -19 inside the keyboard-interactive
 * and publickey calls, so a dead transport never shows there: ask the socket
 * itself and report -13 (LIBSSH2_ERROR_SOCKET_DISCONNECT) when the peer has
 * closed. */
static int conn_auth_errno(const ConnJob *j)
{
    return ssh_session_peer_closed(j->ssh) ? -13 : ssh_session_last_errno(j->ssh);
}

/* Authenticates the connected, host-key-checked session: asks the server
 * which methods it offers, then runs the plan (src/core/ssh_auth_plan.h)
 * until one succeeds or nothing is left. Returns 0 on success, else a
 * CONN_FAIL code (2 = failed, 4 = the user cancelled) with j->error set.
 * Every exit wipes the typed answers and the save candidate. A password the
 * user asked to save lands in j->save_password only on success. The saved
 * password (j->profile.password) was registered with dlog_secret_add by the
 * caller; typed answers are registered here for the length of the call that
 * uses them (keyboard-interactive answers by the round itself). */
static int conn_authenticate(ConnJob *j)
{
    const Profile *info = &j->profile;
    const int is_key = (info->auth_type == AUTH_KEY);
    int code = 2;
    int rc = -1;
    SshAuthPlan p;
    SshKbdCtx kctx;
    ConnKbdUi ui;
    ConnSaveCandidate cand;
    char pw[256];
    char pp[256];
    char display[SSH_AUTH_DISPLAY_MAX];
    char extra[256];
    unsigned offered;
    const char *list;

    memset(&p, 0, sizeof(p));
    memset(&kctx, 0, sizeof(kctx));
    memset(&cand, 0, sizeof(cand));
    memset(pw, 0, sizeof(pw));
    memset(pp, 0, sizeof(pp));
    display[0] = '\0';
    extra[0] = '\0';

    /* The "profile -- user@host" line, once per connection: the password box
     * and every keyboard-interactive prompt show it. */
    ui.j = j;
    if (info->name[0])
        snprintf(ui.detail, sizeof(ui.detail), "%s \xE2\x80\x94 %s@%s",
                 info->name, info->username, info->host);
    else
        snprintf(ui.detail, sizeof(ui.detail), "%s@%s", info->username, info->host);

    list = ssh_auth_list(j->ssh, info->username);
    if (!list) {
        if (ssh_session_timed_out(j->ssh)) {
            conn_auth_timeout(j, ssh_setup_timeout_ms());
        } else if (ssh_session_authenticated(j->ssh)) {
            code = 0;                          /* the server accepted "none" */
        } else {
            snprintf(j->error, sizeof(j->error),
                     "Could not get the authentication methods from host.");
        }
        goto out;
    }
    offered = ssh_auth_methods_parse(list, display, sizeof(display));
    conn_log_auth_methods(j, offered);

    ssh_auth_plan_init(&p, is_key, info->password, offered);
    if (is_key && !ssh_auth_key_file_given(info->key_path))
        ssh_auth_plan_no_key_file(&p);   /* no key file: never ask for its passphrase */
    kctx.ask            = conn_kbd_ask;
    kctx.ui_user        = &ui;
    kctx.is_key         = is_key;
    kctx.setup_limit_ms = ssh_setup_timeout_ms();
    kctx.save           = &cand;
    kctx.log_id         = j->log_id;

    for (;;) {
        SshAuthStep step;
        int last_kbd = 0;
        int timed_out;

        /* Ask the server for its methods again once: when nothing is left to
         * try, or right after a refused saved password (the set may have
         * shrunk or moved on to the next method of an AuthenticationMethods
         * chain). */
        if (ssh_auth_should_requery(&p, rc, ssh_session_timed_out(j->ssh),
                                    conn_auth_errno(j))) {
            list = ssh_auth_list(j->ssh, info->username);
            if (!list) {
                if (ssh_session_timed_out(j->ssh)) {
                    conn_auth_timeout(j, ssh_setup_timeout_ms());
                    goto out;
                }
                if (ssh_session_authenticated(j->ssh)) goto success;
                break;                          /* the previous attempt's error stands */
            }
            offered = ssh_auth_methods_parse(list, display, sizeof(display));
            conn_log_auth_methods(j, offered);
            ssh_auth_plan_requeried(&p, offered);
            continue;
        }

        step = ssh_auth_next(&p);
        if (step == SSH_STEP_DONE) break;

        extra[0] = '\0';                        /* only the last attempt's text is kept */

        if (worker_life_cancelled(&j->life)) {
            snprintf(j->error, sizeof(j->error), "Cancelled.");
            goto out;
        }

        switch (step) {
        case SSH_STEP_PUBLICKEY:
            rc = ssh_auth_key(j->ssh, info->username, info->key_path, info->password);
            ssh_auth_plan_record(&p, step, 0);
            conn_log_auth_attempt(j, conn_auth_step_name(step), rc,
                                  ssh_session_timed_out(j->ssh), NULL);
            if (conn_key_needs_passphrase(rc)) {
                /* The key file needs (another) passphrase: ask once. */
                if (!conn_ui_ask(j, CONN_UI_PASSPHRASE, NULL, NULL, 0, pp, NULL)) {
                    snprintf(j->error, sizeof(j->error), "Passphrase entry cancelled.");
                    code = 4;
                    goto out;
                }
                const int pp_registered = dlog_secret_add(pp);
                rc = ssh_auth_key(j->ssh, info->username, info->key_path, pp);
                if (pp_registered) dlog_secret_remove(pp);
                ssh_auth_plan_count_retry(&p);     /* counted, not recorded */
                conn_log_auth_attempt(j, "publickey-passphrase", rc,
                                      ssh_session_timed_out(j->ssh), NULL);
                if (rc == 0) {
                    strncpy(j->ssh->cached_passphrase, pp,
                            sizeof(j->ssh->cached_passphrase) - 1u);
                    j->ssh->cached_passphrase[sizeof(j->ssh->cached_passphrase) - 1u] = '\0';
                } else if (conn_key_needs_passphrase(rc)) {
                    snprintf(j->error, sizeof(j->error), "Wrong passphrase for %s.",
                             info->key_path);
                    goto out;
                }
            }
            break;

        case SSH_STEP_PASSWORD_SAVED: {
            const char *saved = ssh_auth_saved_for(&p, step, info->password);
            rc = saved ? ssh_auth_password(j->ssh, info->username, saved) : -1;
            ssh_auth_plan_record(&p, step, 1);
            conn_log_auth_attempt(j, conn_auth_step_name(step), rc,
                                  ssh_session_timed_out(j->ssh), NULL);
            break;
        }

        case SSH_STEP_PASSWORD_ASK: {
            int want_save = 0;
            if (!conn_ui_ask(j, CONN_UI_PASSWORD, NULL, ui.detail, 0, pw, &want_save)) {
                snprintf(j->error, sizeof(j->error), "Password entry cancelled.");
                code = 4;
                goto out;
            }
            const int pw_registered = dlog_secret_add(pw);
            rc = ssh_auth_password(j->ssh, info->username, pw);
            if (pw_registered) dlog_secret_remove(pw);
            conn_save_note(&cand, pw, want_save);
            secure_zero(pw, sizeof(pw));
            ssh_auth_plan_record(&p, step, 0);
            conn_log_auth_attempt(j, conn_auth_step_name(step), rc,
                                  ssh_session_timed_out(j->ssh), NULL);
            break;
        }

        case SSH_STEP_KBDINT:
        case SSH_STEP_KBDINT_RETRY:
            last_kbd = 1;
            kctx.saved = ssh_auth_saved_for(&p, step, info->password);
            rc = ssh_auth_kbdint(j->ssh, info->username, &kctx);
            ssh_auth_plan_record(&p, step, kctx.saved_sent);
            conn_log_auth_attempt(j, conn_auth_step_name(step), rc,
                                  ssh_session_timed_out(j->ssh), &kctx);
            /* What the server said that the user may need for the final
             * message (already sanitised): too many prompts in one round, or
             * the last zero-prompt round's text. */
            if (kctx.too_many)
                snprintf(extra, sizeof(extra), "Too many authentication prompts.");
            else if (kctx.zero_instruction[0])
                (void)ssh_kbd_sanitize(kctx.zero_instruction, strlen(kctx.zero_instruction),
                                       extra, sizeof(extra), 1);
            if (kctx.cancelled) {
                snprintf(j->error, sizeof(j->error), "Authentication cancelled.");
                code = 4;
                goto out;
            }
            if (kctx.aborted) {
                snprintf(j->error, sizeof(j->error), "Too many authentication prompts.");
                goto out;
            }
            break;

        default:
            goto out;                           /* not reachable: next() never returns it */
        }

        /* After every attempt: a timeout first, then success, then whether
         * the transport and the result let the plan go on. Never a box after
         * a timeout or on a dead transport. */
        timed_out = ssh_session_timed_out(j->ssh);
        if (timed_out) {
            conn_auth_timeout(j, last_kbd ? kctx.limit_in_force_ms : ssh_setup_timeout_ms());
            goto out;
        }
        if (rc == 0) goto success;
        if (!ssh_auth_may_continue(rc, timed_out, conn_auth_errno(j)))
            break;
    }

    /* Nothing left to try, or the transport is gone. */
    ssh_auth_note_no_key_file(is_key, info->key_path, extra, sizeof(extra));
    if (ssh_auth_fail_text(info->username, info->host, is_key, p.offered, display, extra,
                           j->error, sizeof(j->error)) == 0 &&
        ssh_auth_fail_text(info->username, info->host, is_key, p.offered, display, NULL,
                           j->error, sizeof(j->error)) == 0)
        snprintf(j->error, sizeof(j->error), "Authentication failed for %s@%s.",
                 info->username, info->host);
    goto out;

success:
    /* The latest typed password-like answer, if its own tick said save. */
    if (cand.ticked && cand.pw[0]) {
        strncpy(j->save_password, cand.pw, sizeof(j->save_password) - 1u);
        j->save_password[sizeof(j->save_password) - 1u] = '\0';
        j->save_requested = 1;
    }
    code = 0;

out:
    conn_save_clear(&cand);
    secure_zero(&cand, sizeof(cand));
    secure_zero(pw, sizeof(pw));
    secure_zero(pp, sizeof(pp));
    secure_zero(kctx.answer, sizeof(kctx.answer));
    return code;
}

/* The connection thread. It reads and writes only its ConnJob -- the
 * profile copy, the PTY size and the results -- and drops its reference on
 * the way out, after posting WM_CONN_DONE (with the job id) unless the
 * session has already let go of it. */
static DWORD WINAPI connection_thread(LPVOID param)
{
    ConnJob *j = (ConnJob *)param;
    if (j->is_telnet) {
        telnet_connect_job(j);
        return 0;
    }
    const Profile *info = &j->profile;
    HWND hwnd = j->hwnd;

#define CONN_FAIL(code) do { j->result = (code); goto done; } while (0)
#define CONN_CANCELLED() worker_life_cancelled(&j->life)

    /* Debug log: the stage names where a failure happened; the profile name
     * and session id are logged at any setting, host/port/user only with
     * "Include terminal content" on (spec section 6). */
    const char *stage = "tcp";
    const ULONGLONG t_start = GetTickCount64();
    dlog_set_thread_tag("ssh");
    /* The profile's password (or a key's stored passphrase) is a known secret
     * for as long as this thread can log: any content line that happens to
     * carry it is scrubbed. Removed on every exit (done:) -- or earlier, just
     * before the buffer is wiped. info->password stays valid until then: it
     * lives in the ConnJob, which this thread holds a reference to. */
    int secret_registered = (info->password[0] != '\0') && dlog_secret_add(info->password);
    DLOG(DLOG_SSH, DLOG_INFO, j->log_id, "connect.start",
         "profile=%s auth_method=%s strict_hostkey=%d",
         info->name[0] ? info->name : "-",
         info->auth_type == AUTH_KEY ? "key" : "login", j->hostkey_strict);
    if (dlog_content_enabled())
        DLOG(DLOG_SSH, DLOG_INFO, j->log_id, "connect.target", "host=%s port=%d user=%s",
             info->host, info->port, info->username);

    /* TCP connect + SSH handshake */
    j->ssh = ssh_session_new();
    if (!j->ssh) {
        snprintf(j->error, sizeof(j->error), "Out of memory.");
        CONN_FAIL(1);
    }
    if (ssh_connect(j->ssh, info->host, info->port) != 0) {
        snprintf(j->error, sizeof(j->error),
                 "Cannot connect to %s:%d\n\n%s",
                 info->host, info->port, j->ssh->last_error);
        CONN_FAIL(1);
    }

    if (CONN_CANCELLED()) { snprintf(j->error, sizeof(j->error), "Cancelled."); CONN_FAIL(1); }
    stage = "hostkey";

    /* Host key verification. The decision dialog is shown by the UI thread
     * (conn_ui_ask() below posts WM_CONN_PROMPT and blocks) -- never a
     * modal window created directly on this thread, even though its owner
     * (hwnd) belongs to the UI thread.
     * j->hostkey_strict was snapshotted on the UI thread from
     * g_config->settings.host_key_verification before this thread started --
     * "strict" refuses an unknown or changed key outright; anything else
     * (default "tofu") prompts, as before. */
    {
        size_t key_len = 0;
        int    key_type = 0;
        const char *key = libssh2_session_hostkey(j->ssh->session, &key_len, &key_type);
        if (!key || key_len == 0) {
            snprintf(j->error, sizeof(j->error), "Could not retrieve host key.");
            CONN_FAIL(1);
        }

        char kh_path[MAX_PATH];
        if (get_knownhosts_path(kh_path, sizeof(kh_path)) != 0) {
            snprintf(j->error, sizeof(j->error),
                "Cannot locate the known hosts file because the APPDATA environment "
                "variable is not set.\n\nThe server's host key cannot be verified, "
                "so the connection was stopped.");
            CONN_FAIL(1);
        }

        KnownHosts kh;
        if (knownhosts_init(&kh, j->ssh->session, kh_path) != KNOWNHOSTS_OK) {
            snprintf(j->error, sizeof(j->error),
                "Cannot read the known hosts file:\n%s\n\nThe server's host key "
                "cannot be verified, so the connection was stopped. Check that "
                "the file is readable and not damaged.", kh_path);
            knownhosts_free(&kh);
            CONN_FAIL(1);
        }

        KnownHostsResult res;
        int lookup_rc = knownhosts_lookup(&kh, info->host, info->port,
                                          key, key_len, key_type, &res);

        if (lookup_rc == KNOWNHOSTS_ERROR) {
            snprintf(j->error, sizeof(j->error),
                "Cannot read the known hosts file:\n%s\n\nThe server's host key "
                "cannot be verified, so the connection was stopped. Check that "
                "the file is readable and not damaged.", kh_path);
            knownhosts_free(&kh);
            CONN_FAIL(1);
        }

        DLOG(DLOG_SSH, DLOG_INFO, j->log_id, "connect.hostkey",
             "result=%s key_type=%s strict=%d",
             lookup_rc == KNOWNHOSTS_NEW ? "new"
                 : (lookup_rc == KNOWNHOSTS_MISMATCH ? "mismatch" : "known"),
             res.key_type, j->hostkey_strict);

        if (lookup_rc == KNOWNHOSTS_NEW || lookup_rc == KNOWNHOSTS_MISMATCH) {
            if (j->hostkey_strict) {
                if (lookup_rc == KNOWNHOSTS_NEW) {
                    snprintf(j->error, sizeof(j->error),
                        "The host '%s:%d' is not in the known hosts file:\n%s\n\n"
                        "Host key checking is set to strict, so the connection "
                        "was stopped without prompting.\n\nKey type: %s\nFingerprint: %s",
                        info->host, info->port, kh_path, res.key_type, res.fingerprint);
                } else {
                    snprintf(j->error, sizeof(j->error),
                        "The host key for '%s:%d' does not match the known hosts "
                        "file:\n%s\n\nHost key checking is set to strict, so the "
                        "connection was stopped without prompting.\n\n"
                        "Presented key: %s %s\nStored key:    %s %s",
                        info->host, info->port, kh_path,
                        res.key_type, res.fingerprint,
                        res.stored_key_type, res.stored_fingerprint);
                }
                knownhosts_free(&kh);
                CONN_FAIL(1);
            }

            char dlg_msg[2048];
            const char *title;
            UINT flags;
            if (lookup_rc == KNOWNHOSTS_NEW) {
                snprintf(dlg_msg, sizeof(dlg_msg),
                    "The authenticity of host '%s:%d' can't be established.\n\n"
                    "Key type: %s\nFingerprint: %s\n\n"
                    "Do you want to trust this host and continue connecting?",
                    info->host, info->port, res.key_type, res.fingerprint);
                title = "Unknown Host";
                flags = (UINT)MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2;
            } else {
                /* snprintf's return value can exceed the buffer size to report
                 * how much it would have written -- that's fine here, since a
                 * truncated dialog is still legible; we only need it to not
                 * overflow, which snprintf already guarantees. */
                snprintf(dlg_msg, sizeof(dlg_msg),
                    "WARNING: the host key for %s (port %d) has changed.\n\n"
                    "The server presented a different key from the one stored "
                    "for it. The connection may be intercepted, or the server's "
                    "key may have been replaced.\n\n"
                    "Presented key: %s %s\nStored key:    %s %s\n"
                    "Known hosts file: %s\n\n"
                    "The connection will not be made unless you choose Yes. "
                    "Choose Yes only if you have confirmed the new fingerprint "
                    "with the server's administrator; Yes replaces the stored key.",
                    info->host, info->port,
                    res.key_type, res.fingerprint,
                    res.stored_key_type, res.stored_fingerprint,
                    kh_path);
                title = "Host key changed";
                flags = (UINT)MB_YESNO | MB_ICONSTOP | MB_DEFBUTTON2;
            }

            int ans = conn_ui_ask(j, CONN_UI_HOSTKEY, title, dlg_msg, flags, NULL, NULL);
            DLOG(DLOG_SSH, DLOG_INFO, j->log_id, "connect.hostkey.answer", "accepted=%d",
                 ans == IDYES ? 1 : 0);
            if (ans == IDYES) {
                if (knownhosts_add(&kh, info->host, info->port, key, key_len, key_type)
                    != KNOWNHOSTS_OK) {
                    snprintf(j->error, sizeof(j->error),
                        "The host key was accepted but could not be saved to:\n%s\n\n"
                        "The connection was stopped. Check that the folder is writable.",
                        kh_path);
                    knownhosts_free(&kh);
                    CONN_FAIL(1);
                }
            } else {
                snprintf(j->error, sizeof(j->error), "Connection aborted by user.");
                knownhosts_free(&kh);
                CONN_FAIL(1);
            }
        }

        knownhosts_free(&kh);
    }

    if (CONN_CANCELLED()) { snprintf(j->error, sizeof(j->error), "Cancelled."); CONN_FAIL(1); }

    /* Authentication: ask the server which methods it offers and try them in
     * the plan's order (conn_authenticate()). Its result is 0 or a CONN_FAIL
     * code with j->error set; failing here runs the same done: cleanup. */
    stage = "auth";
    {
        const int auth_code = conn_authenticate(j);
        if (auth_code != 0) CONN_FAIL(auth_code);
    }

    if (CONN_CANCELLED()) { snprintf(j->error, sizeof(j->error), "Cancelled."); CONN_FAIL(2); }

    /* Open channel, request PTY, start shell */
    stage = "channel";
    j->channel = ssh_channel_open(j->ssh);
    if (!j->channel) {
        if (!conn_setup_timeout_error(j, SSH_STAGE_SESSION, ssh_setup_timeout_ms()))
            snprintf(j->error, sizeof(j->error),
                     "Could not open SSH channel to %s.", info->host);
        CONN_FAIL(3);
    }
    /* A PTY or shell request that fails for any reason but the setup timeout
     * is ignored, as before; a timeout fails the connection (the shell
     * request is skipped after a PTY timeout). */
    if (ssh_pty_request(j->channel, "xterm", j->cols, j->rows) != 0 &&
        conn_setup_timeout_error(j, SSH_STAGE_SESSION, ssh_setup_timeout_ms()))
        CONN_FAIL(3);
    if (ssh_pty_shell(j->channel) != 0 &&
        conn_setup_timeout_error(j, SSH_STAGE_SESSION, ssh_setup_timeout_ms()))
        CONN_FAIL(3);
    /* Setup is over: the 15 s limit must never reach the interactive
     * session. This is the only path that goes interactive. */
    ssh_session_set_timeout(j->ssh, 0);
    /* SSH keepalive was off during setup so that it could not cut a re-armed
     * authentication wait short (spec section 6); the session is interactive
     * now, so switch it on, 30 s as ssh_connect() used to. */
    ssh_session_set_keepalive(j->ssh, SSH_KEEPALIVE_IDLE_S);
    ssh_session_set_blocking(j->ssh, false); /* non-blocking for I/O loop */

    /* H-3: zero plaintext password from memory once auth is complete (the
     * session's own copy is wiped when WM_CONN_DONE hands the result over) */
    if (secret_registered) {
        dlog_secret_remove(j->profile.password);
        secret_registered = 0;
    }
    SecureZeroMemory(j->profile.password, sizeof(j->profile.password));

    j->result = 0;

done:
    if (secret_registered) {          /* a failure path: the buffer is still intact */
        dlog_secret_remove(j->profile.password);
        secret_registered = 0;
    }
    if (j->result == 0) {
        DLOG(DLOG_SSH, DLOG_INFO, j->log_id, "connect.done", "ms=%llu",
             (unsigned long long)(GetTickCount64() - t_start));
    } else {
        DLOG(DLOG_SSH, DLOG_WARN, j->log_id, "connect.fail",
             "stage=%s code=%d cancelled=%d ms=%llu", stage, j->result,
             CONN_CANCELLED() ? 1 : 0, (unsigned long long)(GetTickCount64() - t_start));
        DLOG_CONTENT(DLOG_SSH, DLOG_WARN, j->log_id, "connect.fail.detail", "text",
                     j->error, strlen(j->error));
    }
    /* The last message: after it the thread touches nothing but its own
     * reference. If the session let go meanwhile, nobody is listening. */
    if (!CONN_CANCELLED())
        PostMessage(hwnd, WM_CONN_DONE, (WPARAM)j->id, 0);
    conn_job_release(j);
    return 0;

#undef CONN_CANCELLED
#undef CONN_FAIL
}

static void on_session_connect(const Profile *info) {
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
        update_scrollbar(parent);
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

static void on_tab_new(void) {
    Profile p;
    memset(&p, 0, sizeof(Profile));

    if (SessionManager_Show(g_hInst, GetParent(g_hwndTabs), g_config,
                            active_config_path(), &p)) {
        on_session_connect(&p);
    }
}

static void apply_config_colors(void)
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

/* Everything a Save in the Settings window puts into effect (the window stays
 * open, and this one disabled behind it), and what the AI's settings tool runs after it changes a setting: the same code, so a change
 * made either way lands the same way. ai_was_enabled is the AI assistant
 * switch before the change (all the old Settings this reads; a copy would
 * duplicate the secrets). The tool can never change ai_enabled, so it passes
 * the current value. */
static void apply_settings_now(HWND parent, int ai_was_enabled) {
    dlog_configure(&g_config->settings);
    for (Session *ts = g_session_list; ts; ts = ts->next)
        apply_terminal_settings(ts);

    /* The Enable AI assistant switch: apply a change at once, no restart.
     * Off tears the panel and every conversation down; on builds nothing
     * until the user opens the panel. */
    if (g_config->settings.ai_enabled && !ai_was_enabled)
        ai_feature_on(parent);
    else if (!g_config->settings.ai_enabled && ai_was_enabled)
        ai_feature_off(parent);
    /* Voice follows the AI decision (it needs the assistant) and its own
     * switch: the gate is set from the saved settings. */
    voice_feature_apply(parent);

    /* Reload theme from config (colour scheme may have changed) */
    {
        int idx = ui_theme_find(g_config->settings.colour_scheme);
        g_theme = ui_theme_get(idx);
        ui_theme_resolve(g_theme, &g_tokens);
        tabs_set_theme(g_hwndTabs, g_theme);
        if (g_hwndScrollbar) csb_set_theme(g_hwndScrollbar, g_theme);
        /* Rebuild menu bar with new theme colours */
        HMENU oldMenu = GetMenu(parent);
        SetMenu(parent, create_app_menu());
        if (oldMenu) DestroyMenu(oldMenu);
        DrawMenuBar(parent);
    }

    /* Reinitialise renderer — font or size may have changed */
    renderer_free(&g_renderer);
    renderer_init(&g_renderer, g_config->settings.font,
                  g_config->settings.font_size,
                  get_window_dpi(parent));
    apply_config_colors();
    themed_apply_title_bar(parent, g_theme);
    origin_tip_destroy();

    /* The terminal font/size feeds ns_font's FONT_MONO face too. This only
     * flushes the cache if something actually changed; either way, refetch
     * everything that keeps a font handle cached across paints below. */
    ns_font_set_faces(APP_FONT_UI_FACE, g_config->settings.font,
                      g_config->settings.font_size);
    g_hMenuFont = ns_font(FONT_BODY, g_dpi);
    if (g_hwndAiChat && IsWindow(g_hwndAiChat))
        ai_chat_refresh_fonts(g_hwndAiChat);

    /* Update tab strip font (may have changed) */
    tabs_set_font(g_hwndTabs, g_config->settings.font, 0);

    /* Update AI chat window with new key/provider/theme if open */
    if (g_hwndAiChat && IsWindow(g_hwndAiChat)) {
        ai_chat_update_key(g_hwndAiChat,
                           g_config->settings.ai_api_key,
                           g_config->settings.ai_provider,
                           g_config->settings.ai_custom_url,
                           g_config->settings.ai_custom_model);
        ai_chat_update_notes(g_hwndAiChat,
                            g_active_session ? g_active_session->conn_profile.ai_notes : NULL,
                            g_config->settings.ai_system_notes);
        ai_chat_set_markdown(g_hwndAiChat,
                             g_config->settings.markdown_render_enabled);
        ai_chat_set_policy_default(g_hwndAiChat,
                                   g_config->settings.ai_policy_default);
        ai_chat_set_theme(g_hwndAiChat,
                          g_config->settings.colour_scheme);
        ai_chat_update_tools(g_hwndAiChat,
                             g_config->settings.ai_settings_tool_enabled);
        ai_chat_set_context_lines(g_hwndAiChat,
                                  g_config->settings.ai_max_context_lines);
        ai_chat_set_tool_timeout(g_hwndAiChat,
                                 g_config->settings.ai_tool_timeout_sec);
        ai_chat_set_tool_rounds(g_hwndAiChat,
                                g_config->settings.ai_tool_auto_rounds);
        ai_chat_set_runcmd_mode(g_hwndAiChat,
                                g_config->settings.ai_runcmd_mode);
        ai_chat_set_thinking_pref(g_hwndAiChat,
                                  g_config->settings.ai_thinking_mode);
        ai_chat_set_fullscreen_typing(g_hwndAiChat,
                                      g_config->settings.ai_fullscreen_typing);
        ai_chat_set_save_reasoning(g_hwndAiChat,
                                   g_config->settings.ai_save_reasoning);
    }

    /* Resize all terminals to the new character grid */
    send_size_why(parent, "settings");
    /* WM_SIZE marks rows dirty only when the grid size changed, and
     * renderer_draw() skips clean rows before looking at a cell, so a theme
     * change alone (new terminal_fg/bg, new colour tables) would leave every
     * clean row in the old theme's colours. Repaint them all. Other tabs
     * repaint fully when selected (on_tab_select). */
    force_full_terminal_repaint(parent,
        g_active_session ? g_active_session->term : NULL);
    InvalidateRect(parent, NULL, TRUE);
    /* Force tab strip to repaint with new theme */
    InvalidateRect(g_hwndTabs, NULL, TRUE);
}

/* initial_page: a SETTINGS_PAGE_* to open Settings on, or -1 for the
 * default page (see settings_dlg_show()). Lets the AI Assist panel's
 * no-key state's "Open Settings" button land on Provider. */
static void on_settings_clicked_page(int initial_page) {
    HWND parent = GetParent(g_hwndTabs);
    /* Each Save applies itself (ui_settings_apply), so nothing is left to do
     * when it closes; the main window may be gone by then. */
    (void)settings_dlg_show(parent, g_config, active_config_path(), initial_page);
}

void ui_settings_apply(int ai_was_enabled)
{
    if (!g_config || !g_hwndTabs || !IsWindow(g_hwndTabs)) return;
    apply_settings_now(GetParent(g_hwndTabs), ai_was_enabled);
}

static void on_settings_clicked(void) {
    on_settings_clicked_page(-1);
}

/* Start the slide animation for the docked AI panel.
 * Animates from the current panel width to target_w. */
static void start_ai_panel_anim(HWND hwnd, int target_w)
{
    RECT rc;
    GetClientRect(hwnd, &rc);
    g_ai_anim_from = ai_dock_shown_width(g_ai_panel_width, rc.right);
    g_ai_target_width = target_w;
    ns_anim_list_add(&g_anim_list, ANIM_ID_AI_DOCK,
                      (unsigned long)GetTickCount(), MOTION_BASE);
    SetTimer(hwnd, ANIM_TIMER_ID, ANIM_TIMER_INTERVAL, NULL);
}

/* Helper: trigger relayout */
static void relayout_main(HWND hwnd)
{
    send_size_why(hwnd, "ai_dock");
}

/* ---- The AI settings tools' host ------------------------------------------
 * Plain functions the AI panel calls on this (the UI) thread. The panel never
 * holds a Settings copy (it holds secrets): every call reads g_config here. */

static int host_font_installed(const char *face, void *ctx)
{
    (void)ctx;
    return settings_font_installed(face);
}

static int host_profile_exists(const char *name, void *ctx)
{
    (void)ctx;
    return g_config && name && config_find_profile_by_name(g_config, name) != NULL;
}

static void host_env(AiSettingsEnv *env)
{
    VoiceAisTarget t;
    memset(env, 0, sizeof *env);
    env->font_installed = host_font_installed;
    env->profile_exists = host_profile_exists;
    env->ai_speech_ready = voice_ais_resolve(&g_config->settings, &t, NULL, 0) ? 1 : 0;
    env->provider = g_config->settings.ai_provider;
}

static void host_snapshot(AiSettingsSnapshot *out, CmdPolicy live, void *ctx)
{
    (void)ctx;
    if (!g_config) { memset(out, 0, sizeof *out); return; }
    ai_settings_snapshot_take(&g_config->settings, live, out);
}

static int host_plan(const AiSettingsRequest *req, const AiSettingsCtx *c,
                     AiSettingsPlan *out, void *ctx)
{
    (void)ctx;
    if (!g_config) return 0;
    AiSettingsEnv env;
    host_env(&env);
    return ai_settings_plan_build(req, &g_config->settings, c, &env, out);
}

static int host_recheck(AiSettingsPlan *p, const AiSettingsCtx *c, void *ctx)
{
    (void)ctx;
    if (!g_config) return 0;
    return ai_settings_plan_recheck_ctx(p, &g_config->settings, c);
}

/* After the values are in g_config->settings: validate, run Save's apply and
 * save the file. 1 saved, 0 applied but not saved (the change stays). */
static int host_apply_and_save(void)
{
    settings_validate(&g_config->settings);
    apply_settings_now(GetParent(g_hwndTabs), g_config->settings.ai_enabled);
    if (!g_config) return 0;   /* torn down meanwhile */
    return config_save(g_config, active_config_path()) == 0 ? 1 : 0;
}

static int host_apply(AiSettingsPlan *p, void *ctx)
{
    (void)ctx;
    if (!g_config) return 0;
    AiSettingsEnv env;
    host_env(&env);
    ai_settings_plan_write(p, &g_config->settings, &env);
    return host_apply_and_save();
}

static int host_undo_plan(const AiSettingsUndoRec *r, CmdPolicy live,
                          AiSettingsUndoPlan *out, void *ctx)
{
    (void)ctx;
    if (!g_config) return 0;
    return ai_settings_undo_plan(r, &g_config->settings, live, out);
}

static int host_undo_apply(const AiSettingsUndoPlan *u, void *ctx)
{
    (void)ctx;
    if (!g_config) return 0;
    (void)ai_settings_undo_write(u, &g_config->settings);
    return host_apply_and_save();
}

static int host_settings_open(void *ctx)
{
    (void)ctx;
    return settings_dlg_is_open();
}

static int host_ai_enabled(void *ctx)
{
    (void)ctx;
    return g_config && g_config->settings.ai_enabled;
}

static void host_session_label(char *out, size_t cap, void *ctx)
{
    (void)ctx;
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (g_active_session)
        snprintf(out, cap, "%s (%s)", g_active_session->conn_profile.name,
                 g_active_session->conn_profile.host);
}

static void host_provider(char *out, size_t cap, void *ctx)
{
    (void)ctx;
    if (!out || cap == 0) return;
    snprintf(out, cap, "%s", g_config ? g_config->settings.ai_provider : "");
}

static HWND create_ai_chat(HWND parent)
{
    if (!ai_gate_on()) return NULL;   /* the only panel constructor */
    HWND hwnd = ai_chat_show(parent,
                        g_config->settings.ai_api_key,
                        g_config->settings.ai_provider,
                        g_config->settings.ai_custom_url,
                        g_config->settings.ai_custom_model,
                        g_config->settings.paste_delay_ms,
                        g_config->settings.font,
                        g_config->settings.ai_font,
                        g_config->settings.colour_scheme,
                        g_active_session ? g_active_session->conn_profile.ai_notes : NULL,
                        g_config->settings.ai_system_notes,
                        g_active_session ? &g_active_session->ai_state : NULL,
                        g_active_session ? g_active_session->conn_profile.name : NULL,
                        g_ai_docked);
    if (hwnd) {
        /* The host goes in before the tools: get_settings and change_settings
         * are registered only once the panel has it. */
        static const AiSettingsHost k_settings_host = {
            host_snapshot, host_plan, host_recheck, host_apply, host_undo_plan,
            host_undo_apply, host_settings_open, host_ai_enabled, host_session_label,
            host_provider, NULL
        };
        ai_chat_set_settings_host(hwnd, &k_settings_host);
        ai_chat_update_tools(hwnd,
                             g_config->settings.ai_settings_tool_enabled);
        ai_chat_set_markdown(hwnd, g_config->settings.markdown_render_enabled);
        ai_chat_set_context_lines(hwnd, g_config->settings.ai_max_context_lines);
        ai_chat_set_tool_timeout(hwnd, g_config->settings.ai_tool_timeout_sec);
        ai_chat_set_tool_rounds(hwnd, g_config->settings.ai_tool_auto_rounds);
        ai_chat_set_runcmd_mode(hwnd, g_config->settings.ai_runcmd_mode);
        ai_chat_set_policy_default(hwnd, g_config->settings.ai_policy_default);
        ai_chat_set_thinking_pref(hwnd, g_config->settings.ai_thinking_mode);
        ai_chat_set_fullscreen_typing(hwnd, g_config->settings.ai_fullscreen_typing);
        ai_chat_set_save_reasoning(hwnd, g_config->settings.ai_save_reasoning);
        if (voice_feature_running())
            ai_chat_voice_attach(hwnd, 1);   /* the mic button, while voice is on */
        voice_read_win_view_sync(hwnd);      /* g_hwndAiChat is not set yet: tell the new panel */
    }
    return hwnd;
}

/* --ui-demo: build a fake "demo" tab with canned terminal output and an AI
 * panel populated from a fixed script -- no SSH, no network, no API key.
 * (Design-System Foundation, spec section 5 / plan task 9.) */
static void create_demo_session(HWND hwnd)
{
    RECT rc;
    GetClientRect(hwnd, &rc);
    int term_w = rc.right - g_left_margin - CSB_WIDTH;
    int term_h = rc.bottom - g_tab_height;
    if (term_h < 1) term_h = 1;
    int cols = 80, rows = 24;
    if (g_renderer.charWidth > 0 && g_renderer.charHeight > 0) {
        cols = term_w / g_renderer.charWidth;
        rows = term_h / g_renderer.charHeight;
    }

    /* The demo shows every state whatever the stored switch says: the
     * override opens the gate without touching Settings.ai_enabled, so a
     * Settings save inside a demo writes the tick box as it was. */
    ai_gate_set_demo_override(1);
    ai_feature_on(hwnd);

    const char *state = g_startup_demo_state[0] ? g_startup_demo_state : "all";
    /* "voice-recording", "voice-transcribing" and "settings-voice" show voice
     * as on, again without touching Settings: the gate's override only.
     * Nothing starts the audio thread, COM or the push-to-talk filter
     * (the demo itself does not call voice_feature_apply). "voice-read-aloud" sets its view
     * directly and needs no override. With Voice saved on in the config, create_demo_session
     * -> ai_feature_on -> voice_feature_apply runs as in normal use, so the reader is live and a
     * press on a demo button starts a real reading. */
    if (ui_demo_is_voice_input_state(state) || strcmp(state, "settings-voice") == 0)
        voice_gate_set_demo_override(1);
    int demo_local = (strcmp(state, "local") == 0);

    Session *s = create_session(rows, cols);
    memset(&s->conn_profile, 0, sizeof(s->conn_profile));
    snprintf(s->conn_profile.name, sizeof(s->conn_profile.name), "%s",
             demo_local ? "Local shell" : "demo");
    if (demo_local) {
        snprintf(s->conn_profile.kind, sizeof(s->conn_profile.kind), "local");
        snprintf(s->shell_name, sizeof(s->shell_name), "PowerShell");
    }
    /* s->channel / s->ssh are already NULL from create_session -- no
     * connection exists or ever will for this tab, local demo included:
     * the "local" state is tab chrome and a status line, no process
     * (spec section 5). */

    char term_buf[8192];
    ApprovalQueue demo_approval, demo_approval2;
    if (ui_demo_build(state, &s->ai_state.conv, &demo_approval, &demo_approval2,
                      term_buf, sizeof(term_buf)) != 0) {
        /* Unreachable in practice -- cli_parse already validated the
         * state -- but never launch with a half-built demo. */
        state = "all";
        ui_demo_build(state, &s->ai_state.conv, &demo_approval, &demo_approval2,
                      term_buf, sizeof(term_buf));
    }
    s->ai_state.valid = 1;

    /* The demo tab's policy: Write with Auto-approve off, so the gallery
     * shows tinted, plain and blocked cells; Write with it on for
     * --ui-demo=policy-auto, so the solid cells and the filled button
     * show. ui_demo_policy() already clamps, like every policy from
     * outside (spec 2026-10-18 section 2). The cards are static data with
     * their own queue policies, so this changes only what the status line
     * paints. */
    s->ai_state.policy = ui_demo_policy(state);
    s->ai_state.policy_seeded = 1;

    term_reset_parser(s->term);
    ui_demo_feed_terminal(s->term, state, term_buf);

    int idx = tabs_add(g_hwndTabs, demo_local ? "Local shell" : "demo", s);
    if (idx < 0) {
        if (g_session_list == s) g_session_list = s->next;
        free_session(s);
        return;
    }
    tabs_set_active(g_hwndTabs, idx);        /* -> on_tab_select: g_active_session = s */
    if (demo_local) {
        /* The local demo shows the chrome a live local session has: a
         * CONNECTED dot and a user@machine status line, from the real
         * environment, with no process behind it. */
        char user[256], machine[256];
        if (!env_str("USERNAME", user, sizeof(user)))
            (void)snprintf(user, sizeof(user), "%s", "local");
        if (!env_str("COMPUTERNAME", machine, sizeof(machine)))
            (void)snprintf(machine, sizeof(machine), "%s", "this PC");
        tabs_set_connect_info(g_hwndTabs, idx, user, machine,
                              (unsigned long long)GetTickCount64());
        tabs_set_status(g_hwndTabs, idx, TAB_CONNECTED);
    } else {
        tabs_set_status(g_hwndTabs, idx, TAB_IDLE); /* neutral -- never connects */
    }
    invalidate_terminal(hwnd);

    /* --theme <name>: apply only if it names a real theme; an unknown
     * name silently keeps whatever the config already selected. */
    if (g_startup_theme[0]) {
        for (int i = 0; i < NUM_UI_THEMES; i++) {
            if (strcmp(ui_theme_name(i), g_startup_theme) == 0) {
                g_theme = ui_theme_get(i);
                ui_theme_resolve(g_theme, &g_tokens);
                /* create_ai_chat() looks the theme up again from the config
                 * string (colour_scheme), not from g_theme -- update it too
                 * so the AI panel matches the terminal instead of staying
                 * on whatever the config file had. */
                snprintf(g_config->settings.colour_scheme,
                        sizeof(g_config->settings.colour_scheme),
                        "%s", ui_theme_name(i));
                tabs_set_theme(g_hwndTabs, g_theme);
                if (g_hwndScrollbar) csb_set_theme(g_hwndScrollbar, g_theme);
                apply_config_colors();
                themed_apply_title_bar(hwnd, g_theme);
                origin_tip_destroy();
                HMENU oldMenu = GetMenu(hwnd);
                SetMenu(hwnd, create_app_menu());
                if (oldMenu) DestroyMenu(oldMenu);
                DrawMenuBar(hwnd);
                break;
            }
        }
    }

    /* Open the AI panel docked -- bypassing on_ai_clicked()'s "no active
     * SSH session" and "no AI API key" gates entirely, since demo mode has
     * neither and needs neither. */
    if (!g_hwndAiChat) {
        g_hwndAiChat = create_ai_chat(hwnd);
    } else {
        ai_chat_switch_session(g_hwndAiChat, &s->ai_state, s->term, NULL,
                               NULL, NULL, "demo");
    }
    if (g_hwndAiChat) {
        ai_chat_apply_demo_extras(g_hwndAiChat, state, &demo_approval, &demo_approval2);

        if (g_ai_docked) {
            RECT rc2;
            GetClientRect(hwnd, &rc2);
            int target = ai_dock_pct_to_px(rc2.right, AI_DOCK_DEFAULT_PCT,
                                           AI_DOCK_MIN_PCT, AI_DOCK_MAX_PCT);
            /* --ui-demo=policy-compact and --ui-demo=ansi: dock the panel
             * narrow (policy-compact for the status line's compact labels,
             * ansi so the terminal keeps every swatch line whole), before it
             * is laid out. */
            int demo_w = ui_demo_panel_width_px(state, g_dpi);
            if (demo_w > 0) target = demo_w;
            int splitter = AI_DOCK_SPLITTER_W;
            SetWindowPos(g_hwndAiChat, NULL,
                rc2.right - target + splitter, g_tab_height,
                target - splitter, rc2.bottom - g_tab_height, SWP_NOZORDER);
            g_ai_panel_width = target;
            g_ai_target_width = target;
            ShowWindow(g_hwndAiChat, SW_SHOW);
        } else {
            ShowWindow(g_hwndAiChat, SW_SHOW);
        }
    }

    relayout_main(hwnd);
    force_full_terminal_repaint(hwnd, s->term);

    /* --ui-demo=settings-debug: open Settings on the Debugging page, with
     * debugging ticked in memory only. Posted, not called: the dialog runs
     * its own modal loop and must not start inside the startup message. */
    if (strcmp(state, "settings-debug") == 0)
        PostMessage(hwnd, WM_OPEN_DEMO_SETTINGS, 0, 0);
    /* --ui-demo=shortcuts: the keyboard shortcuts sheet over the demo
     * session, posted for the same reason. */
    if (strcmp(state, "shortcuts") == 0)
        PostMessage(hwnd, WM_OPEN_DEMO_SHORTCUTS, 0, 0);
    /* --ui-demo=notice-info / notice-warning: the themed notice dialog over
     * the demo session, posted for the same reason. */
    if (strcmp(state, "notice-info") == 0)
        PostMessage(hwnd, WM_OPEN_DEMO_NOTICE, 0, 0);
    if (strcmp(state, "notice-warning") == 0)
        PostMessage(hwnd, WM_OPEN_DEMO_NOTICE, 1, 0);
    /* --ui-demo=settings-voice: Settings on the Voice page, posted for the
     * same reason. */
    if (strcmp(state, "settings-voice") == 0)
        PostMessage(hwnd, WM_OPEN_DEMO_SETTINGS_VOICE, 0, 0);
}

static void hide_ai_panel(HWND parent) {
    if (!g_hwndAiChat || !IsWindow(g_hwndAiChat)) return;
    voice_on_panel_closed();   /* a conversation ends with its panel */
    if (g_ai_docked) {
        g_ai_last_width = g_ai_panel_width;
        /* Focus goes back to the terminal as the close STARTS, not when the
         * animation ends: keys typed during the slide belong to the terminal
         * the user is returning to, and the panel is already on its way out.
         * The end-of-animation hide checks again, in case a click put focus
         * back in the panel mid-slide. */
        ai_panel_release_focus(parent, "hide_start");
        /* Animate closed — ShowWindow(SW_HIDE) happens when anim finishes */
        start_ai_panel_anim(parent, 0);
    } else {
        ai_panel_release_focus(parent, "hide_floating");
        ShowWindow(g_hwndAiChat, SW_HIDE);
    }
}

static void on_ai_clicked(void) {
    HWND parent = GetParent(g_hwndTabs);

    /* The panel always opens now, session or API key or neither -- it
     * shows the empty/no-key/no-session state itself (ai_panel_states.h,
     * decided in ai_chat_view.c's ai_chat_update_panel_state()). No MessageBox gate
     * here any more (AI Assist Panel task 4). */
    if (g_hwndAiChat && IsWindow(g_hwndAiChat)) {
        if (g_ai_docked) {
            /* Docked toggle: hide and reclaim terminal space */
            if (IsWindowVisible(g_hwndAiChat)) {
                hide_ai_panel(parent);
            } else {
                ShowWindow(g_hwndAiChat, SW_SHOW);
                RECT rc;
                GetClientRect(parent, &rc);
                int target = g_ai_last_width > 0
                    ? g_ai_last_width
                    : ai_dock_pct_to_px(rc.right, AI_DOCK_DEFAULT_PCT,
                                        AI_DOCK_MIN_PCT, AI_DOCK_MAX_PCT);
                start_ai_panel_anim(parent, target);
            }
        } else {
            /* Floating toggle */
            if (IsWindowVisible(g_hwndAiChat)) {
                voice_on_panel_closed();   /* a conversation ends with its panel */
                ai_panel_release_focus(parent, "toggle_floating");
                ShowWindow(g_hwndAiChat, SW_HIDE);
            } else {
                ShowWindow(g_hwndAiChat, SW_SHOW);
                SetForegroundWindow(g_hwndAiChat);
            }
        }
        return;
    }

    g_hwndAiChat = create_ai_chat(parent);

    /* Set the active session if one exists */
    if (g_hwndAiChat && g_active_session) {
        ai_panel_attach(g_active_session);
    }

    if (g_ai_docked && g_hwndAiChat) {
        RECT rc;
        GetClientRect(parent, &rc);
        int target = g_ai_last_width > 0
            ? g_ai_last_width
            : ai_dock_pct_to_px(rc.right, AI_DOCK_DEFAULT_PCT,
                                AI_DOCK_MIN_PCT, AI_DOCK_MAX_PCT);
        /* Give the window a proper initial size before showing it,
         * so child controls are created/laid out at a valid size. */
        int splitter = AI_DOCK_SPLITTER_W;
        SetWindowPos(g_hwndAiChat, NULL,
            rc.right - target + splitter, g_tab_height,
            target - splitter, rc.bottom - g_tab_height,
            SWP_NOZORDER);
        ShowWindow(g_hwndAiChat, SW_SHOW);
        start_ai_panel_anim(parent, target);
    }
}

/* Toggle between docked and floating mode */
static void on_ai_dock_toggle(HWND hwnd) {
    g_ai_docked = !g_ai_docked;

    /* The panel itself goes over: a reply being written, its thinking, the
     * zoom and a half-typed message go with it. Speech and recording end. */
    voice_on_deactivate();
    voice_on_panel_closed();
    if (g_hwndAiChat && IsWindow(g_hwndAiChat))
        ai_chat_set_docked(g_hwndAiChat, hwnd, g_ai_docked,
                           g_config->settings.ai_font);
    g_ai_panel_width = 0;
    relayout_main(hwnd);

    /* Show it (or make it) in the new mode */
    on_ai_clicked();
    ai_chat_focus_input(g_hwndAiChat);
    /* Sliding in re-wraps the box at every width on the way. */
    g_ai_caret_due = g_ai_docked;
}

/* Swap the menu bar for a freshly built one (the AI items come and go with
 * the switch) and free the old one. Before WM_CREATE attaches the first bar
 * there is nothing to swap. */
static void rebuild_app_menu(HWND hwnd)
{
    HMENU oldMenu = GetMenu(hwnd);
    if (!oldMenu) return;
    SetMenu(hwnd, create_app_menu());
    DestroyMenu(oldMenu);
    DrawMenuBar(hwnd);
}

/* Settings (and the --ui-demo override) turn the AI assistant on: load its
 * DLLs and classes once, open the gate, and show the menu items and the tab
 * button. The panel itself is built only when the user opens it. The gate
 * follows Settings.ai_enabled here; the demo override sits beside it. */
static void ai_feature_on(HWND hwnd)
{
    static int inited = 0;
    if (!inited) {
        ai_chat_init(g_hInst);   /* Riched20/Msftedit, window classes */
        inited = 1;
    }
    ai_gate_set_enabled(g_config->settings.ai_enabled);
    voice_feature_apply(hwnd);   /* voice needs the assistant: its gate follows */
    if (g_hwndTabs) tabs_set_ai_visible(g_hwndTabs, 1);
    rebuild_app_menu(hwnd);
}

HWND ui_ai_panel(void)
{
    return (g_hwndAiChat && IsWindow(g_hwndAiChat)) ? g_hwndAiChat : NULL;
}

const ThemeColors *ui_current_theme(void)
{
    return g_theme;
}

const Settings *ui_current_settings(void)
{
    return g_config ? &g_config->settings : NULL;
}

/* 1 while the assistant is working: a reply streaming, a dispatch running,
 * or a tool/command card still waiting in any session. Settings asks before
 * turning the switch off then. */
int ui_ai_is_working(void)
{
    if (g_hwndAiChat && IsWindow(g_hwndAiChat) &&
        ai_chat_dispatch_running(g_hwndAiChat))
        return 1;
    for (Session *s = g_session_list; s; s = s->next) {
        if (s->ai_state.busy) return 1;
        for (int i = 0; i < s->ai_state.batches.count; i++)
            if (!cmd_batch_finished(s->ai_state.batches.b[i])) return 1;
    }
    return 0;
}

/* The switch goes off: no panel, no conversation, no menu items, no tab
 * button, and the gate closed so nothing starts a request. Replies in flight
 * are aborted and orphaned by the panel's WM_DESTROY, which fires each
 * stream's cancel token: the request handle a worker is blocked on is closed
 * at once, so its call returns. The worker threads are then joined for a
 * bounded 2 s; one still running after that is an orphan that frees itself
 * (WorkerLife) and posts nothing. */
static void ai_feature_off(HWND hwnd)
{
    ai_gate_set_enabled(0);
    voice_feature_apply(hwnd);   /* voice needs the assistant: its gate closes with it */
    if (ai_gate_on()) return;   /* --ui-demo override: the demo keeps its panel */

    if (g_hwndAiChat && IsWindow(g_hwndAiChat)) {
        /* Answer every waiting tool card while the panel can still do it. */
        for (Session *s = g_session_list; s; s = s->next)
            ai_chat_cancel_tool_batches_for(g_hwndAiChat, &s->ai_state);
        /* WM_DESTROY aborts every stream, ends the dispatch and saves the
         * conversation back into the active session ... */
        ai_chat_close(g_hwndAiChat);
    }
    g_hwndAiChat = NULL;
    g_ai_panel_width = 0;
    g_ai_target_width = 0;
    g_ai_last_width = 0;
    (void)ai_chat_join_streams(2000);   /* the panel's close above orphaned (and fired) every stream */
    /* ... so the discard comes after it, on every session. */
    for (Session *s = g_session_list; s; s = s->next)
        ai_session_discard(&s->ai_state);
    g_ai_reopen_after_connect = 0;

    if (g_hwndTabs) tabs_set_ai_visible(g_hwndTabs, 0);
    rebuild_app_menu(hwnd);
    relayout_main(hwnd);
}

static void on_status_click(int index, void *user_data, TabStatus status) {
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
            term_say(s->term, "\r\n[Disconnected by user]\r\n", 25);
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
        term_reset_mouse(s->term);     /* a new connection starts with the mouse off */
        term_clear_title(s->term);     /* and with no program title */
        window_caption_refresh(hParent, false);
        mouse_tracker_forget(&s->mouse);
        if (s->session_log) { fclose(s->session_log); s->session_log = NULL; }
        DLOG_EV(DLOG_GENERAL, DLOG_INFO, s->log_id, "session.reconnect");
        if (s->term->anchor == TERM_ANCHOR_TOP) term_push_screen_to_scrollback(s->term);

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

        int tidx = tabs_find(g_hwndTabs, s);

        /* A local profile re-spawns its shell instead of launching the
         * connection thread (spec section 2, "Reconnect"). */
        if (is_local) {
            s->conn_state = CONN_IDLE;
            s->conn_error[0] = '\0';
            s->shell_name[0] = '\0';
            term_say(s->term, "\r\n", 2);
            start_local_shell(hParent, s, tidx);
            update_scrollbar(hParent);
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

static void on_log_toggle(int index, void *user_data) {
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

/* ---- Paste helper -------------------------------------------------------- */

/* Send clipboard text to the active session. Shows a preview dialog first
 * when settings.paste_confirm is on. Multi-line content is sent one line
 * at a time, separated by paste_delay_ms milliseconds via a non-blocking
 * WM_TIMER, so the UI stays responsive. */

/* Send one line from g_paste.pos, advance pos past the '\n'.
 * Returns 1 if there is more data to send, 0 when the paste is done, and -1
 * when a write stopped: the rest of the line was dropped, so sending the next
 * line would glue it onto a cut-off one. The caller ends the paste. */
static int paste_send_next_line(void)
{
    if (!g_paste.buf || !g_paste.pos || !*g_paste.pos) return 0;
    if (!g_paste.io_ctx || !g_paste.io_write) return 0;

    const char *p = g_paste.pos;
    const char *nl = strchr(p, '\n');
    size_t chunk = nl ? (size_t)(nl - p) + 1u : strlen(p);

    WriteAgg wagg;
    write_agg_init(&wagg);
    PasteWriteResult pr = paste_chunk_write(g_paste.io_ctx, g_paste.io_write,
                                            p, chunk, g_paste.local, &wagg);
    session_note_write_agg(g_paste.session, &wagg, "paste");

    g_paste.pos += chunk;
    g_paste.sent += pr.accepted;
    if (pr.stopped) return -1;
    return *g_paste.pos != '\0' ? 1 : 0;
}

/* Cancel any in-progress paste and free state (no bracket-close sent) */
static void paste_cancel(void)
{
    if (g_paste.buf) {
        KillTimer(g_paste.hwnd, PASTE_TIMER_ID);
        free(g_paste.buf);
        g_paste.buf      = NULL;
        g_paste.pos      = NULL;
        g_paste.io_ctx   = NULL;
        g_paste.io_write = NULL;
        g_paste.session  = NULL;
        g_paste.bracketed = false;
        g_paste.local     = false;
        g_paste.sent      = 0;
        g_paste.total     = 0;
    }
}

/* Raise a fixed notice once the current message is done with. */
static void notice_later(HWND hwnd, NoticeMsgId id, const char *text)
{
    char *copy = _strdup(text);
    if (copy && !PostMessage(hwnd, WM_NOTICE_LATER, (WPARAM)id, (LPARAM)copy)) free(copy);
}

/* The transport of a session is gone. A paste still being sent to it ends
 * here and the user is told how much went: the caller is the poll tick, so
 * the notice waits. A tab the user closes calls paste_cancel() instead. */
static void paste_connection_lost(const Session *s)
{
    if (!g_paste.buf || g_paste.io_ctx != s->io.ctx) return;
    char why[256];
    (void)paste_stopped_text(g_paste.sent, g_paste.total, why, sizeof(why));
    HWND owner = g_paste.hwnd;
    paste_cancel();
    notice_later(owner, NOTICE_MSG_PASTE_STOPPED, why);
}

/* Called when paste completes naturally — sends bracket-close if needed, then cleans up */
static void paste_finish(void)
{
    static const char BRACKET_CLOSE[] = "\033[201~";
    if (g_paste.bracketed && g_paste.io_ctx)
    {
        int rc = g_paste.io_write(g_paste.io_ctx, BRACKET_CLOSE, sizeof(BRACKET_CLOSE) - 1);
        session_note_write(g_paste.session, rc, sizeof(BRACKET_CLOSE) - 1, "paste");
    }
    paste_cancel();
}

/* One notice for a paste that stopped before all of it was sent, with how
 * much went. Never for a cancelled or a complete paste. */
static void paste_notice_stopped(HWND owner, size_t sent, size_t total)
{
    char why[256];
    (void)paste_stopped_text(sent, total, why, sizeof(why));
    (void)notice_dlg_msg(owner, NOTICE_MSG_PASTE_STOPPED, why, g_theme);
}

/* Called by WM_TIMER when wParam == PASTE_TIMER_ID */
static void paste_timer_tick(void)
{
    session_mark_terminal_input();
    int more = paste_send_next_line();
    const bool stopped = (more < 0);
    const size_t sent = g_paste.sent, total = g_paste.total;
    HWND owner = g_paste.hwnd;
    if (g_active_session && g_active_session->term) {
        g_active_session->term->scrollback_offset = 0;
        invalidate_terminal(g_paste.hwnd);
    }
    if (more <= 0) paste_finish();   /* done, or a write stopped: cancel the rest */
    if (stopped) paste_notice_stopped(owner, sent, total);   /* after the timer is gone */
}

/* Read the clipboard as text, preferring CF_UNICODETEXT (converted to
 * UTF-8) so non-ASCII pastes survive intact; CF_TEXT (the system ANSI
 * codepage) is a fallback for a source that never offers Unicode.  Returns
 * a malloc'd, NUL-terminated UTF-8 buffer, or NULL if the clipboard has no
 * usable text. */
static char *read_clipboard_text_utf8(HWND hwnd)
{
    char *local = NULL;

    if (IsClipboardFormatAvailable(CF_UNICODETEXT)) {
        /* Busy is not "no Unicode text": the fallback below would garble it. */
        if (!clip_open(hwnd)) return NULL;
        HANDLE hClip = GetClipboardData(CF_UNICODETEXT);
        if (hClip) {
            const wchar_t *wraw = (const wchar_t *)GlobalLock(hClip);
            if (wraw) {
                int need = WideCharToMultiByte(CP_UTF8, 0, wraw, -1,
                                               NULL, 0, NULL, NULL);
                if (need > 0) {
                    local = (char *)malloc((size_t)need);
                    if (local && WideCharToMultiByte(CP_UTF8, 0, wraw, -1,
                                     local, need, NULL, NULL) <= 0) {
                        free(local);
                        local = NULL;
                    }
                }
                GlobalUnlock(hClip);
            }
        }
        CloseClipboard();
    }

    if (local) return local;

    /* Fallback: CF_TEXT only, which Windows hands out in the system ANSI
     * codepage (CP_ACP), not UTF-8. Convert it the same way
     * clip_set_utf8() converts the other direction: ANSI -> UTF-16
     * (MultiByteToWideChar(CP_ACP)) -> UTF-8 (WideCharToMultiByte(CP_UTF8))
     * -- a raw _strdup() here would hand non-ASCII ANSI bytes to code that
     * expects UTF-8 throughout (paste_filter_controls(), the terminal
     * write, the confirm dialog), mangling anything outside plain ASCII. */
    if (!IsClipboardFormatAvailable(CF_TEXT)) return NULL;
    if (!clip_open(hwnd)) return NULL;

    HANDLE hClip = GetClipboardData(CF_TEXT);
    if (!hClip) { CloseClipboard(); return NULL; }

    const char *raw = (const char *)GlobalLock(hClip);
    if (!raw) { CloseClipboard(); return NULL; }

    int wneed = MultiByteToWideChar(CP_ACP, 0, raw, -1, NULL, 0);
    if (wneed > 0) {
        wchar_t *wraw = (wchar_t *)malloc((size_t)wneed * sizeof(wchar_t));
        if (wraw && MultiByteToWideChar(CP_ACP, 0, raw, -1, wraw, wneed) > 0) {
            int need = WideCharToMultiByte(CP_UTF8, 0, wraw, -1,
                                           NULL, 0, NULL, NULL);
            if (need > 0) {
                local = (char *)malloc((size_t)need);
                if (local && WideCharToMultiByte(CP_UTF8, 0, wraw, -1,
                                 local, need, NULL, NULL) <= 0) {
                    free(local);
                    local = NULL;
                }
            }
        }
        free(wraw);
    }

    GlobalUnlock(hClip);
    CloseClipboard();
    return local;
}

static void do_paste(HWND hwnd)
{
    if (!g_active_session || !g_active_session->io.ctx) return;
    session_mark_terminal_input();

    /* Cancel any in-progress paste */
    paste_cancel();

    /* The session this paste targets. Captured up front and re-checked
     * after the confirm dialog returns (below) -- the dialog runs its own
     * modal message loop, during which a background event (idle/network
     * timeout) can still disconnect this session's transport even though
     * the tab itself cannot be closed (the main window is disabled while
     * the dialog is up). */
    Session *target = g_active_session;

    char *local = read_clipboard_text_utf8(hwnd);
    if (!local) return;

    /* Count newlines (pre-filter — TAB/LF/CR survive filtering unchanged,
     * so this count is the same before and after). */
    int line_count = 0;
    for (size_t i = 0; local[i]; i++) {
        if (local[i] == '\n') line_count++;
    }

    /* Ask for confirmation before pasting, unless disabled in settings.
     * The dialog shows the raw text (control characters rendered visibly)
     * and a warning of how many will be stripped -- see paste_dlg.c. */
    int confirmed = 1;
    if (g_config->settings.paste_confirm) {
        confirmed = paste_preview_show(hwnd, local,
            g_config->settings.foreground_colour,
            g_config->settings.background_colour,
            g_config->settings.font,
            g_config->settings.font_size,
            g_config->settings.colour_scheme);
    }

    if (!confirmed) {
        free(local);
        return;
    }

    /* Re-check the target tab still exists (by identity, via the tab list
     * -- never by dereferencing `target` first: that's the whole point)
     * and is still connected before sending anything or touching its
     * fields. Nothing today can free a session tab while this dialog's
     * modal loop is running (the main window is disabled), but the check
     * costs nothing and stops this from becoming a use-after-free if that
     * ever changes. */
    if (tabs_find(g_hwndTabs, target) < 0 || !target->io.ctx) {
        free(local);
        return;
    }

    /* Hardening: strip ESC, other C0 controls (except TAB/LF/CR), DEL and
     * C1 controls from the paste in place, always -- not just under
     * bracketed paste mode. This is what stops a hostile clipboard from
     * embedding the bracketed-paste close sequence (or any other control
     * sequence) to make part of the paste run as if it were typed; xterm
     * and Windows Terminal filter every paste the same way. */
    size_t filtered_len = paste_filter_controls(local, strlen(local), local, NULL);
    local[filtered_len] = '\0';

    bool bpm = target->term &&
               target->term->bracketed_paste_mode;
    bool local_line_ends = (target->io.kind == SESSION_LOCAL);
    int  delay_ms = g_config ? g_config->settings.paste_delay_ms : 0;

    static const char BRACKET_OPEN[]  = "\033[200~";
    static const char BRACKET_CLOSE[] = "\033[201~";

    /* Debug log: how much was pasted, never what. */
    DLOG(DLOG_TERM, DLOG_DEBUG, target->log_id, "term.paste",
         "bytes=%zu lines=%d bracketed=%d paced=%d", filtered_len, line_count,
         bpm ? 1 : 0, (line_count > 0 && delay_ms > 0 && !bpm) ? 1 : 0);

    /* Bracketed paste mode: send the whole block at once — the remote app
     * receives it as a unit and handles newlines itself, so inter-line delay
     * would only add pointless latency. */
    if (line_count == 0 || delay_ms <= 0 || bpm) {
        if (bpm)
            (void)session_write_noted(target, BRACKET_OPEN,
                                      sizeof(BRACKET_OPEN) - 1, "paste");
        WriteAgg wagg;
        write_agg_init(&wagg);
        /* The whole block in chunks of up to PASTE_WRITE_CHUNK bytes. */
        PasteWriteResult pr = paste_write_chunked_ex(local, filtered_len,
                                  local_line_ends ? 1 : 0, target->io.write,
                                  target->io.ctx, PASTE_WRITE_CHUNK, &wagg);
        session_note_write_agg(target, &wagg, "paste");  /* one WARN per paste */
        if (bpm)
            (void)session_write_noted(target, BRACKET_CLOSE,
                                      sizeof(BRACKET_CLOSE) - 1, "paste");
        target->term->scrollback_offset = 0;
        invalidate_terminal(hwnd);
        free(local);
        if (pr.stopped) paste_notice_stopped(hwnd, pr.accepted, pr.expected);
    } else {
        /* Multi-line with delay: use timer-driven paste (takes ownership of local) */
        g_paste.buf       = local;
        g_paste.pos       = g_paste.buf;
        g_paste.hwnd      = hwnd;
        g_paste.delay_ms  = delay_ms;
        g_paste.io_ctx    = target->io.ctx;
        g_paste.io_write  = target->io.write;
        g_paste.bracketed = bpm;
        g_paste.local     = local_line_ends;
        g_paste.session   = target;
        g_paste.sent      = 0;
        g_paste.total     = paste_translated_len(local, filtered_len,
                                                 local_line_ends ? 1 : 0);

        /* Send the first line immediately */
        int first = paste_send_next_line();
        target->term->scrollback_offset = 0;
        invalidate_terminal(hwnd);

        /* Start timer for remaining lines, or finish if buffer exhausted or
         * the first line's write stopped */
        if (first > 0 && g_paste.pos && *g_paste.pos) {
            SetTimer(hwnd, PASTE_TIMER_ID, (UINT)delay_ms, NULL);
        } else {
            const size_t sent = g_paste.sent, total = g_paste.total;
            paste_finish();
            if (first < 0) paste_notice_stopped(hwnd, sent, total);
        }
    }
}

/* ---- Scrollbar helper ---------------------------------------------------- */

/* Sync the window's vertical scrollbar to the active terminal's state.
 * Scrollbar: top = oldest lines, bottom = newest (live view).
 * nPos = lines_count - rows - scrollback_offset  (first visible line index).
 *
 * Win64 note: SCROLLINFO fields are 32-bit (int/UINT) regardless of target
 * arch.  nTrackPos is an *output* field — SetScrollInfo ignores it. */
static void update_scrollbar(HWND hwnd)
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

/* ---- Cell-snapping helpers ----------------------------------------------- */
#include "snap.h"
#include "zoom.h"
#include "main_chords.h"
#include "main_chord_win.h"
#include "connect_anim.h"


/* Return total non-client pixel size (border + title bar) for hwnd. */
static void get_nc_size(HWND hwnd, int *nc_w, int *nc_h)
{
    RECT nc = {0, 0, 0, 0};
    AdjustWindowRectEx(&nc,
                       (DWORD)GetWindowLong(hwnd, GWL_STYLE),
                       FALSE,
                       (DWORD)GetWindowLong(hwnd, GWL_EXSTYLE));
    *nc_w = nc.right  - nc.left;
    *nc_h = nc.bottom - nc.top;
}

/* ---- Zoom helper --------------------------------------------------------- */

/* Step to the next/previous discrete font size.
 * delta is +1 (zoom in / larger) or -1 (zoom out / smaller). */
static void apply_zoom_size(HWND hwnd, int new_size)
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

static void apply_zoom(HWND hwnd, int delta)
{
    apply_zoom_size(hwnd, app_font_zoom(g_config->settings.font_size, delta));
}

/* ---- Owner-draw menu for colour-scheme integration ---- */

/* Per-item data attached via MF_OWNERDRAW */
typedef struct {
    UINT   id;           /* command ID (or 0 for popup) */
    HMENU  hSub;         /* submenu handle, or NULL */
    char   text[64];     /* display text */
    char   accel[32];    /* accelerator text (after \t), or "" */
    int    is_separator; /* 1 = separator line */
    int    nested;       /* 1 = a submenu inside a drop-down, not on the bar */
    int    mark;         /* AI_APPROVAL_MARK_*: a dot / tick drawn for ODS_CHECKED */
} MenuItemData;

/* Small pool of MenuItemData — never freed (lives for app lifetime) */
#define MAX_MENU_ITEMS 128
static MenuItemData g_menu_items[MAX_MENU_ITEMS];
static int g_menu_item_count;

static MenuItemData *alloc_menu_item(void)
{
    if (g_menu_item_count >= MAX_MENU_ITEMS) {
        static int warned;
        if (!warned) {
            warned = 1;
            DLOG(DLOG_GENERAL, DLOG_ERROR, 0u, "menu.pool_full",
                 "max=%d", MAX_MENU_ITEMS);
        }
        return NULL;
    }
    /* Slots are reused on every menu rebuild: clear the whole slot so no
     * field (mark, nested) survives from the item that held it before. */
    MenuItemData *mi = &g_menu_items[g_menu_item_count++];
    memset(mi, 0, sizeof(*mi));
    return mi;
}

/* Helper: add an owner-draw item to a menu. The accelerator text is the
 * shortcuts table's (src/core/shortcuts.c), never part of the label, so a
 * menu cannot name a chord the cheat sheet and README do not. */
static void menu_add_item(HMENU menu, UINT id, const char *label)
{
    MenuItemData *mi = alloc_menu_item();
    if (!mi) { AppendMenu(menu, MF_STRING, id, label); return; }
    mi->id   = id;
    mi->hSub = NULL;
    mi->is_separator = 0;
    mi->nested = 0;
    (void)snprintf(mi->text, sizeof(mi->text), "%s", label);
    (void)snprintf(mi->accel, sizeof(mi->accel), "%s",
                   shortcuts_menu_accel((int)id));
    AppendMenu(menu, MF_OWNERDRAW, id, (LPCSTR)mi);
}

/* The data callback for ai_approval_menu_make_ownerdraw(): the same pool and
 * the same drawing as every other menu item, plus the check/radio mark. */
static void *ai_menu_item_data(UINT id, int mark, const char *label, void *ctx)
{
    (void)ctx;
    MenuItemData *mi = alloc_menu_item();
    if (!mi) return NULL;
    mi->id = id;
    mi->hSub = NULL;
    mi->is_separator = (mark == AI_APPROVAL_MARK_NONE);
    mi->nested = 0;
    mi->mark = mark;
    mi->accel[0] = '\0';
    (void)snprintf(mi->text, sizeof(mi->text), "%s", label ? label : "");
    return mi;
}

static void menu_add_separator(HMENU menu)
{
    MenuItemData *mi = alloc_menu_item();
    if (!mi) { AppendMenu(menu, MF_SEPARATOR, 0, NULL); return; }
    mi->id = 0;
    mi->hSub = NULL;
    mi->is_separator = 1;
    mi->nested = 0;
    mi->text[0] = '\0';
    mi->accel[0] = '\0';
    AppendMenu(menu, MF_OWNERDRAW | MF_SEPARATOR, 0, (LPCSTR)mi);
}

static MenuItemData *menu_add_popup(HMENU bar, HMENU sub, const char *label)
{
    MenuItemData *mi = alloc_menu_item();
    if (!mi) { AppendMenu(bar, MF_POPUP, (UINT_PTR)sub, label); return NULL; }
    mi->id   = 0;
    mi->hSub = sub;
    mi->is_separator = 0;
    mi->nested = 0;
    mi->accel[0] = '\0';
    (void)snprintf(mi->text, sizeof(mi->text), "%s", label);
    AppendMenu(bar, MF_OWNERDRAW | MF_POPUP, (UINT_PTR)sub, (LPCSTR)mi);
    return mi;
}

/* A submenu inside a drop-down (Edit > Send Key): measured like an item,
 * with room for the arrow Windows draws, not like a menu-bar title. */
static void menu_add_submenu(HMENU menu, HMENU sub, const char *label)
{
    MenuItemData *mi = menu_add_popup(menu, sub, label);
    if (mi) mi->nested = 1;
}

/* Apply theme background to a menu handle */
static void menu_set_bg(HMENU menu, COLORREF bg)
{
    MENUINFO mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    mi.fMask  = MIM_BACKGROUND;
    mi.hbrBack = CreateSolidBrush(bg);
    SetMenuInfo(menu, &mi);
}

/* Convert 0xRRGGBB to COLORREF */
static COLORREF menu_tc(unsigned int rgb)
{
    return RGB((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
}

/* Build the application menu bar */
static HMENU create_app_menu(void)
{
    g_menu_item_count = 0;

    HMENU hMenu = CreateMenu();
    HMENU hFile = CreatePopupMenu();
    menu_add_item(hFile, IDM_FILE_NEW_SESSION, "New Session");
    menu_add_item(hFile, IDM_FILE_CLOSE_TAB, "Close Tab");
    menu_add_separator(hFile);
    menu_add_item(hFile, IDM_FILE_CONNECT, "Session Manager...");
    menu_add_item(hFile, IDM_FILE_DISCONNECT, "Disconnect");
    menu_add_separator(hFile);
    menu_add_item(hFile, IDM_FILE_LOG_START, "Start Logging");
    menu_add_item(hFile, IDM_FILE_LOG_STOP, "Stop Logging");
    menu_add_separator(hFile);
    if (ai_gate_on()) {
        menu_add_item(hFile, IDM_FILE_SAVE_AI, "Save AI Chat...");
        menu_add_separator(hFile);
    }
    menu_add_item(hFile, IDM_FILE_EXIT, "Exit");
    menu_add_popup(hMenu, hFile, "File");

    HMENU hEdit = CreatePopupMenu();
    menu_add_item(hEdit, IDM_EDIT_COPY, "Copy");
    menu_add_item(hEdit, IDM_EDIT_PASTE, "Paste");
    menu_add_item(hEdit, IDM_EDIT_SELECT_ALL, "Select All");
    /* Send Key: the keys Nutshell or Windows keep for themselves, and
     * the function row a compact keyboard lacks (special-keys spec,
     * section 4A). */
    HMENU hSendKey = CreatePopupMenu();
    for (int f = 0; f < 12; f++) {
        char label[8];
        (void)snprintf(label, sizeof(label), "F%d", f + 1);
        menu_add_item(hSendKey, (UINT)(IDM_SENDKEY_F1 + f), label);
    }
    menu_add_separator(hSendKey);
    menu_add_item(hSendKey, IDM_SENDKEY_PGUP, "Page Up");
    menu_add_item(hSendKey, IDM_SENDKEY_PGDN, "Page Down");
    menu_add_separator(hSendKey);
    menu_add_item(hSendKey, IDM_SENDKEY_CTRL_V, "Ctrl+V");
    menu_add_item(hSendKey, IDM_SENDKEY_SHIFT_INSERT, "Shift+Insert");
    menu_add_item(hSendKey, IDM_SENDKEY_CTRL_EQUALS, "Ctrl+=");
    menu_add_item(hSendKey, IDM_SENDKEY_CTRL_MINUS, "Ctrl+-");
    menu_add_separator(hSendKey);
    menu_add_item(hSendKey, IDM_SENDKEY_RAW_NEXT, "Send Next Key Raw");
    menu_add_item(hSendKey, IDM_SENDKEY_ALT_NEXT, "Send Next Key with Alt");
    menu_add_submenu(hEdit, hSendKey, "Send Key");
    menu_add_item(hEdit, IDM_EDIT_RESET_MODES, "Reset Terminal Modes");
    menu_add_separator(hEdit);
    menu_add_item(hEdit, IDM_EDIT_SETTINGS, "Settings...");
    menu_add_popup(hMenu, hEdit, "Edit");

    HMENU hView = CreatePopupMenu();
    if (ai_gate_on()) {
        menu_add_item(hView, IDM_VIEW_AI_CHAT, "AI Assist");
        menu_add_item(hView, IDM_VIEW_AI_UNDOCK, "Undock AI Assist");
        AiApprovalMenuItem ai_items[AI_APPROVAL_MENU_ITEMS];
        int ai_n = ai_approval_menu_build(1, 0, cmd_policy_default(), ai_items);
        g_hAiApprovalMenu = ai_approval_menu_create(ai_items, ai_n);
        if (g_hAiApprovalMenu)
            ai_approval_menu_make_ownerdraw(g_hAiApprovalMenu,
                                            ai_menu_item_data, NULL);
        if (g_hAiApprovalMenu)
            menu_add_submenu(hView, g_hAiApprovalMenu, "AI Approval");
    } else {
        g_hAiApprovalMenu = NULL;
    }
    menu_add_item(hView, IDM_VIEW_FULLSCREEN, "Fullscreen");
    menu_add_popup(hMenu, hView, "View");

    HMENU hHelp = CreatePopupMenu();
    menu_add_item(hHelp, IDM_HELP_SHORTCUTS, "Keyboard Shortcuts...");
    menu_add_item(hHelp, IDM_HELP_GUIDE, "User Guide");
    menu_add_separator(hHelp);
    menu_add_item(hHelp, IDM_HELP_MARK_ISSUE, "Mark Issue");
    menu_add_item(hHelp, IDM_HELP_LOG_FOLDER, "Open Debug Log Folder");
    menu_add_separator(hHelp);
    menu_add_item(hHelp, IDM_ABOUT, "About");
    menu_add_popup(hMenu, hHelp, "Help");

    /* Apply theme background to all menus */
    if (g_theme) {
        COLORREF bg = menu_tc(g_theme->bg_secondary);
        menu_set_bg(hMenu, bg);
        menu_set_bg(hFile, bg);
        menu_set_bg(hEdit, bg);
        menu_set_bg(hSendKey, bg);
        menu_set_bg(hView, bg);
        if (g_hAiApprovalMenu) menu_set_bg(g_hAiApprovalMenu, bg);
        menu_set_bg(hHelp, bg);
    }

    return hMenu;
}

/* Copy the current selection to the clipboard: the AI panel's when its
 * message list has focus and a selection, else the active terminal's
 * (Edit > Copy, Ctrl+Shift+C). The terminal highlight stays. */
static void do_copy(HWND hwnd)
{
    if (g_hwndAiChat && ai_chat_copy_selection(g_hwndAiChat)) return;
    if (!g_active_session) return;
    (void)copy_terminal_selection(hwnd, g_active_session);
}

/* ---- Custom About dialog with acorn icon ---- */

#define ABOUT_CLASS     "Nutshell_About"
#define ABOUT_TAGLINE   "Windows SSH terminal with built-in AI assistance."
#define ABOUT_COPYRIGHT "Copyright \xC2\xA9 2027 Thomas Sulkiewicz"   /* UTF-8 */

/* The About window's content stack, measured from the type ramp. */
static void about_compute_layout(AboutLayout *out, int dpi)
{
    about_layout_compute(out, dpi, ns_scale(ABOUT_ICON_96, dpi),
                         ns_type_line_px(FONT_HEADING, dpi),
                         ns_type_line_px(FONT_BODY, dpi),
                         ns_type_line_px(FONT_CAPTION, dpi),
                         ns_type_line_px(FONT_CAPTION, dpi));
}

/* Draw one centred text row of the About stack. The row spans the real
 * client width so the text stays centred whatever the window ended up. */
static void about_draw_row(HDC hdc, const AboutRect *row, int client_w,
                           NsFontRole role, unsigned int colour, int dpi,
                           const char *text)
{
    WCHAR wide[BUILD_INFO_DEPS_MAX];
    if (!MultiByteToWideChar(CP_UTF8, 0, text, -1, wide, BUILD_INFO_DEPS_MAX))
        return;
    RECT rc = { 0, row->y, client_w, row->y + row->h };
    HFONT font = ns_font(role, dpi);
    HGDIOBJ old = font ? SelectObject(hdc, (HGDIOBJ)font) : NULL;
    SetTextColor(hdc, theme_cr(colour));
    DrawTextW(hdc, wide, -1, &rc,
              DT_CENTER | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX |
                  DT_END_ELLIPSIS);
    if (old) SelectObject(hdc, old);
}

/* Centre the OK button on the current client width, at the layout's y. */
static void about_place_button(HWND hwnd)
{
    HWND hBtn = GetDlgItem(hwnd, IDOK);
    if (!hBtn) return;
    AboutLayout lay;
    about_compute_layout(&lay, get_window_dpi(hwnd));
    RECT cr;
    GetClientRect(hwnd, &cr);
    MoveWindow(hBtn, (cr.right - lay.button.w) / 2, lay.button.y,
               lay.button.w, lay.button.h, TRUE);
}

/* Size the window so that its client area is exactly the layout at its DPI,
 * keeping it centred where `at` (its current or suggested rectangle) is.
 * AdjustWindowRectEx sizes the caption at the system DPI, so the difference is
 * measured on the window itself. */
static void about_fit(HWND hwnd, const RECT *at)
{
    AboutLayout lay;
    about_compute_layout(&lay, get_window_dpi(hwnd));
    RECT cr, outer;
    GetClientRect(hwnd, &cr);
    GetWindowRect(hwnd, &outer);
    int w = lay.client_w + (int)((outer.right - outer.left) - cr.right);
    int h = lay.client_h + (int)((outer.bottom - outer.top) - cr.bottom);
    int x = (int)at->left + ((int)(at->right - at->left) - w) / 2;
    SetWindowPos(hwnd, NULL, x, at->top, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}

static LRESULT CALLBACK AboutDlgProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CREATE: {
            int dpi = get_window_dpi(hwnd);
            /* Themed owner-draw button; WM_SIZE does the placing. */
            HWND hBtn = CreateWindowA("BUTTON", "OK",
                          WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                          0, 0, 10, 10, hwnd, (HMENU)IDOK, g_hInst, NULL);
            if (hBtn) {
                HFONT font = ns_font(FONT_BODY, dpi);
                if (font)
                    SendMessage(hBtn, WM_SETFONT, (WPARAM)font, TRUE);
            }
            about_place_button(hwnd);
            if (g_theme)
                themed_apply_title_bar(hwnd, g_theme);
            return 0;
        }
        case WM_SIZE:
            about_place_button(hwnd);
            return 0;
        case WM_DPICHANGED: {
            /* Moved to a monitor with another scale. */
            const RECT *sug = (const RECT *)lParam;
            HWND hBtn = GetDlgItem(hwnd, IDOK);
            HFONT font = ns_font(FONT_BODY, (int)HIWORD(wParam));
            if (hBtn && font)
                SendMessage(hBtn, WM_SETFONT, (WPARAM)font, TRUE);
            /* Onto the new monitor first, so the frame is measured at its
             * scale. */
            SetWindowPos(hwnd, NULL, sug->left, sug->top,
                         sug->right - sug->left, sug->bottom - sug->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            about_fit(hwnd, sug);
            about_place_button(hwnd);
            InvalidateRect(hwnd, NULL, TRUE);
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc;
            GetClientRect(hwnd, &rc);
            int dpi = get_window_dpi(hwnd);
            const ThemeTokens *tk = ns_tokens();
            AboutLayout lay;
            about_compute_layout(&lay, dpi);

            /* Background */
            HBRUSH bgBrush = CreateSolidBrush(theme_cr(tk->bg_primary.base));
            FillRect(hdc, &rc, bgBrush);
            DeleteObject(bgBrush);

            /* Acorn icon, centred at the top */
            HICON hIcon = (HICON)LoadImage(g_hInst, MAKEINTRESOURCE(IDI_APPICON),
                                           IMAGE_ICON, lay.icon.w, lay.icon.h,
                                           LR_DEFAULTCOLOR);
            if (hIcon) {
                DrawIconEx(hdc, (rc.right - lay.icon.w) / 2, lay.icon.y,
                           hIcon, lay.icon.w, lay.icon.h, 0, NULL, DI_NORMAL);
                DestroyIcon(hIcon);
            }

            /* Title, tagline, copyright, dependency versions */
            char deps_text[BUILD_INFO_DEPS_MAX];
            (void)build_info_deps(deps_text, sizeof(deps_text));
            SetBkMode(hdc, TRANSPARENT);
            about_draw_row(hdc, &lay.title, rc.right, FONT_HEADING,
                           tk->text_main, dpi, "Nutshell v" APP_VERSION);
            about_draw_row(hdc, &lay.tagline, rc.right, FONT_BODY,
                           tk->text_main, dpi, ABOUT_TAGLINE);
            about_draw_row(hdc, &lay.copyright, rc.right, FONT_CAPTION,
                           tk->text_dim, dpi, ABOUT_COPYRIGHT);
            about_draw_row(hdc, &lay.deps, rc.right, FONT_CAPTION,
                           tk->text_dim, dpi, deps_text);

            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_DRAWITEM: {
            LPDRAWITEMSTRUCT dis = (LPDRAWITEMSTRUCT)lParam;
            if (g_theme && dis && (int)dis->CtlID == IDOK) {
                draw_themed_button(dis, g_theme, 1);
                return TRUE;
            }
            return DefWindowProc(hwnd, msg, wParam, lParam);
        }
        case WM_COMMAND:
            if (LOWORD(wParam) == IDOK || LOWORD(wParam) == IDCANCEL)
                DestroyWindow(hwnd);
            return 0;
        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE || wParam == VK_RETURN)
                DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            EnableWindow(GetParent(hwnd), TRUE);
            SetForegroundWindow(GetParent(hwnd));
            return 0;
        default:
            return DefWindowProc(hwnd, msg, wParam, lParam);
    }
    return 0;
}

static void show_about_dialog(HWND parent) {
    static int registered = 0;
    if (!registered) {
        WNDCLASSEXA wc = {0};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = AboutDlgProc;
        wc.hInstance = g_hInst;
        wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        wc.lpszClassName = ABOUT_CLASS;
        RegisterClassExA(&wc);
        registered = 1;
    }

    /* Size the window from its content, not a magic constant. */
    int dpi = get_window_dpi(parent);
    AboutLayout lay;
    about_compute_layout(&lay, dpi);

    const DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU;
    RECT wr = { 0, 0, lay.client_w, lay.client_h };
    AdjustWindowRectEx(&wr, style, FALSE, WS_EX_DLGMODALFRAME);
    int dlgW = wr.right - wr.left;
    int dlgH = wr.bottom - wr.top;

    RECT parentRc;
    GetWindowRect(parent, &parentRc);
    int x = parentRc.left + (parentRc.right - parentRc.left - dlgW) / 2;
    int y = parentRc.top + (parentRc.bottom - parentRc.top - dlgH) / 2;

    HWND dlg = CreateWindowExA(
        WS_EX_DLGMODALFRAME, ABOUT_CLASS, "About Nutshell",
        style | WS_VISIBLE,
        x, y, dlgW, dlgH,
        parent, NULL, g_hInst, NULL);
    if (!dlg) return;

    /* Trim to the computed layout (see about_fit). */
    RECT at = { x, y, x + dlgW, y + dlgH };
    about_fit(dlg, &at);

    EnableWindow(parent, FALSE);

    /* Focus the OK button now the popup is shown and activated -- doing it
     * in WM_CREATE would be undone by the activation that follows. */
    {
        HWND hBtn = GetDlgItem(dlg, IDOK);
        if (hBtn) SetFocus(hBtn);
    }

    MSG m;
    while (IsWindow(dlg) && GetMessageW(&m, NULL, 0, 0) > 0) {
        /* Enter/Escape close the dialog wherever the focus is: once the OK
         * button has focus the key goes to the button, not here, and
         * IsDialogMessage's default-button handling never reaches an
         * owner-draw button. */
        if (m.message == WM_KEYDOWN &&
            (m.wParam == VK_ESCAPE || m.wParam == VK_RETURN) &&
            (m.hwnd == dlg || IsChild(dlg, m.hwnd))) {
            DestroyWindow(dlg);
            continue;
        }
        if (!IsDialogMessageW(dlg, &m)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    }
}

/* Help > Keyboard Shortcuts (and --ui-demo=shortcuts): the modal sheet,
 * owned by the main window, with the floating AI panel disabled too. */
static void show_shortcuts(HWND hwnd)
{
    HWND floating = (!g_ai_docked && g_hwndAiChat && IsWindow(g_hwndAiChat))
                        ? g_hwndAiChat : NULL;
    cheatsheet_show(hwnd, floating, g_theme);
}

/* --ui-demo=notice-info (which 0) and notice-warning (which 1): the sample
 * notices built by the real builders, with a fake report that lists
 * ai_enabled (decided on) and a sample backup name. The action button's
 * result is ignored: nothing opens Settings from a demo. */
static void show_demo_notice(HWND hwnd, int which)
{
    Notice n;
    if (which == 0) {
        ConfigLoadReport rep;
        memset(&rep, 0, sizeof(rep));
        size_t nkeys = 0;
        const ConfigSettingKey *keys = config_setting_keys(&nkeys);
        for (size_t i = 0; i < nkeys && rep.missing_count < CFG_KEYS_MAX; i++) {
            if (strcmp(keys[i].key, "ai_enabled") == 0)
                rep.missing[rep.missing_count++] = (unsigned char)i;
        }
        rep.ai_enabled_decided = 1;
        Settings s;
        memset(&s, 0, sizeof(s));
        s.ai_enabled = 1;
        (void)notice_upgrade(&n, APP_VERSION, &rep, &s);
    } else {
        notice_invalid(&n, "nutshell.config.bad-20261123-101500");
    }
    (void)notice_dlg_show(hwnd, &n, g_theme);
}

/* ---- Keyboard: what each key sends (special-keys spec, 2026-09-23) -------
 *
 * The bytes come from key_encode() (src/core/key_encode.c, xterm's
 * encoding); this block only maps Win32 onto it and decides which message
 * handles which key:
 *
 *   - keys that never produce a character (arrows, Home, End, Insert,
 *     Delete, PgUp, PgDn, F1-F12) are encoded from WM_KEYDOWN /
 *     WM_SYSKEYDOWN;
 *   - keys that do are encoded from WM_CHAR / WM_SYSCHAR, where Windows has
 *     already applied the layout, AltGr, dead keys and the IME;
 *   - a key-down that is handled here and must not be followed by its
 *     character (Backspace, Shift+Tab, Ctrl+Shift+W/T/Space) removes that
 *     character from the queue: ui_run() calls TranslateMessage before
 *     DispatchMessage, so by the time WndProc sees the key-down the WM_CHAR
 *     is already queued and returning 0 does not stop it. A dead-key layout
 *     can queue two characters off one key-down (the accent, then the
 *     key's own character), both sharing that key-down's scan code, so
 *     drop_queued_char() loops rather than dropping just the first;
 *   - an Alt chord that key_on_syskeydown sends to the shell still lets its
 *     WM_SYSKEYDOWN reach DefWindowProc afterward (key_on_syskeydown
 *     returns SYSKEYDOWN_SENT_AND_PASS, not SYSKEYDOWN_HANDLED), so
 *     Windows' own "Alt pressed alone" tracking clears the same way it
 *     would for a key it handled itself; there is no g_alt_consumed flag to
 *     swallow the matching WM_SYSKEYUP any more. WM_SYSCHAR for the
 *     character itself stays fully consumed, since passing that on to
 *     DefWindowProc is what would open menu mode;
 *   - g_key_oneshot / g_key_oneshot_char are cleared together, via
 *     key_oneshot_clear(), whenever the active session changes or focus
 *     leaves the terminal, so an armed one-shot never lands on a key meant
 *     for a different tab or window.
 */

/* Edit > Send Key's two one-shot items. g_key_oneshot is armed by the menu
 * and consumed by the next non-modifier key-down; when that key produces a
 * character, the key-down hands the state on to g_key_oneshot_char for the
 * WM_CHAR that follows. A key-down Windows keeps for itself (Alt+F4,
 * Alt+Space, Alt+Esc, Alt+Enter, Alt+Tab, Alt+numpad) leaves the one-shot
 * armed rather than consuming it: the raw one-shot bypasses Nutshell's own
 * shortcuts, not the chords Windows keeps. */
typedef enum { KEY_ONESHOT_NONE = 0, KEY_ONESHOT_RAW, KEY_ONESHOT_ALT } KeyOneShot;
static KeyOneShot g_key_oneshot      = KEY_ONESHOT_NONE;
static KeyOneShot g_key_oneshot_char = KEY_ONESHOT_NONE;

/* Clears both one-shots when the active session changes or focus leaves the
 * terminal (on_tab_select, on_tab_close, free_session, WM_KILLFOCUS), so a
 * stale arm from a previous tab or window never reaches an unrelated key. */
static void key_oneshot_clear(void)
{
    g_key_oneshot      = KEY_ONESHOT_NONE;
    g_key_oneshot_char = KEY_ONESHOT_NONE;
    utf16_input_reset(&g_char_in);   /* a held high surrogate dies with it */
}

static bool key_is_down(int vk)
{
    return (GetKeyState(vk) & 0x8000) != 0;
}

static unsigned int key_mods(bool shift, bool ctrl, bool alt)
{
    return (shift ? NSK_MOD_SHIFT : 0u) | (alt ? NSK_MOD_ALT : 0u) |
           (ctrl ? NSK_MOD_CTRL : 0u);
}

/* Keys that only change the state of others: their key-downs never consume
 * a one-shot and never reach the encoder. */
static bool key_is_modifier(WPARAM vk)
{
    switch (vk) {
        case VK_SHIFT: case VK_CONTROL: case VK_MENU:
        case VK_LSHIFT: case VK_RSHIFT: case VK_LCONTROL: case VK_RCONTROL:
        case VK_LMENU: case VK_RMENU: case VK_LWIN: case VK_RWIN:
        case VK_CAPITAL: case VK_NUMLOCK: case VK_SCROLL: case VK_PROCESSKEY:
            return true;
        default:
            return false;
    }
}

/* The keys that never produce a character, or NSK_NONE. */
static NsKey key_special_from_vk(WPARAM vk)
{
    switch (vk) {
        case VK_UP:     return NSK_UP;
        case VK_DOWN:   return NSK_DOWN;
        case VK_RIGHT:  return NSK_RIGHT;
        case VK_LEFT:   return NSK_LEFT;
        case VK_HOME:   return NSK_HOME;
        case VK_END:    return NSK_END;
        case VK_INSERT: return NSK_INSERT;
        case VK_DELETE: return NSK_DELETE;
        case VK_PRIOR:  return NSK_PGUP;
        case VK_NEXT:   return NSK_PGDN;
        default: break;
    }
    if (vk >= VK_F1 && vk <= VK_F12)
        return (NsKey)((int)NSK_F1 + (int)(vk - VK_F1));
    return NSK_NONE;
}

/* Write bytes to the session and return a scrolled-back view to the live
 * screen. The poll first is kept but is no longer needed for correctness: an
 * SSH write only queues the bytes and makes one non-blocking attempt (the
 * outgoing queue, src/core/out_queue.h), so it cannot block or drop a key
 * for want of a read. */
static void session_send_bytes_to(HWND hwnd, Session *s, const char *bytes, size_t n)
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
            update_scrollbar(hwnd);
            invalidate_terminal_why(hwnd, "scroll_to_live");
        }
    }
}

static void session_send_bytes(HWND hwnd, const char *bytes, size_t n)
{
    session_send_bytes_to(hwnd, g_active_session, bytes, n);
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
static void mouse_release_capture(HWND hwnd, const Session *s)
{
    if (s->mouse.buttons_down == 0 && !g_drag_session && !g_ai_splitter_dragging &&
        hwnd && GetCapture() == hwnd)
        ReleaseCapture();
}

/* Tell the program every button it thinks is down is up (focus, capture,
 * tab or session lost), then let go of the capture. */
static void mouse_release_all(HWND hwnd, Session *s)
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
static MouseEvent mouse_make_event(const Session *s, MouseEvKind kind, int button,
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
static MouseRoute mouse_route_of(const Session *s, const MouseEvent *ev, WPARAM wParam)
{
    return mouse_route(&s->term->mouse, &s->mouse, ev, (wParam & MK_SHIFT) != 0,
                       s->term->alt_screen_active, s->term->scrollback_offset == 0);
}

/* Send a routed REPORT event: encode, write, trace, and keep the capture
 * while a reported button is held. An event the filters drop sends nothing
 * but is still swallowed by the caller. */
static void mouse_send_event(HWND hwnd, Session *s, const MouseEvent *ev)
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

/* Encode one key for the active session and send it. */
static void session_send_key(HWND hwnd, NsKey key, unsigned char ch,
                             unsigned int mods)
{
    Session *s = g_active_session;
    if (!s || !s->term) return;
    unsigned int flags = 0;
    if (s->term->app_cursor_keys)   flags |= NSK_FLAG_APP_CURSOR;
    if (s->io.kind == SESSION_LOCAL) flags |= NSK_FLAG_LOCAL;
    char buf[KEY_ENCODE_MAX];
    size_t n = key_encode(key, ch, mods, flags, buf, sizeof(buf));
    /* Debug log: a special key by name, never a character (spec section 6). */
    if (key != NSK_CHAR && n > 0)
        DLOG(DLOG_TERM, DLOG_TRACE, s->log_id, "term.key", "name=%s mods=%s",
             key_name(key), key_mods_name(mods));
    if (n > 0) session_send_bytes(hwnd, buf, n);
}

/* Remove the character(s) TranslateMessage queued for a key-down this
 * window has handled itself. Matched on the scan code (and extended bit)
 * that the WM_CHAR copies from the key-down's lParam, so a character
 * belonging to some other key is never eaten. A dead-key layout can queue
 * two messages off a single key-down -- the dead accent, then the key's own
 * character -- both stamped with that key-down's scan code, so each range
 * is drained in a loop rather than dropping only the first match. */
static void drop_queued_char(HWND hwnd, LPARAM keydown_lparam)
{
    const ULONG_PTR scan = ((ULONG_PTR)keydown_lparam >> 16) & 0x1FFu;
    static const UINT ranges[2][2] = {
        { WM_CHAR,    WM_DEADCHAR },
        { WM_SYSCHAR, WM_SYSDEADCHAR },
    };
    for (int i = 0; i < 2; i++) {
        MSG m;
        while (PeekMessageW(&m, hwnd, ranges[i][0], ranges[i][1], PM_NOREMOVE) &&
               (((ULONG_PTR)m.lParam >> 16) & 0x1FFu) == scan) {
            (void)PeekMessageW(&m, hwnd, ranges[i][0], ranges[i][1], PM_REMOVE);
        }
    }
}

/* Ctrl+Alt+key: is it AltGr on this layout (a character, which the WM_CHAR
 * that follows sends), or a Ctrl+Alt chord for the shell? Asks the layout
 * with ToUnicodeEx's "do not change keyboard state" flag (0x4, honoured
 * from Windows 10 1607 -- older than anything ConPTY runs on), so a pending
 * dead key survives the question. If the keyboard state cannot be read,
 * answer "a character": that leaves the key to WM_CHAR, today's behaviour. */
static bool key_layout_has_char(WPARAM vk, LPARAM lParam)
{
    BYTE ks[256];
    if (!GetKeyboardState(ks)) return true;
    WCHAR buf[8];
    UINT scan = (UINT)(((ULONG_PTR)lParam >> 16) & 0xFFu);
    int rc = ToUnicodeEx((UINT)vk, scan, ks, buf, 8, 0x4u, GetKeyboardLayout(0));
    if (rc < 0) return true;              /* a dead key: the layout is composing */
    return rc > 0 && buf[0] >= 0x20;      /* a control character is not AltGr */
}

static void close_active_tab(void)
{
    /* Close the tab that owns g_active_session -- the same pair the X
     * button hands on_tab_close -- rather than pairing the strip's active
     * index with our session pointer and trusting they still agree. */
    if (!g_active_session) return;
    int idx = tabs_find(g_hwndTabs, g_active_session);
    if (idx >= 0) on_tab_close(idx, g_active_session);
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

static void mark_issue(HWND hwnd, const char *via)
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
static void open_debug_log_folder(HWND hwnd)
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

/* Perform main-window chord `mc`. The one place a chord's action lives: the
 * keyboard (key_on_keydown) and the AI panel's forwarded chords
 * (WM_APP_MAIN_CHORD) both call it, so a forwarded chord never touches the
 * key encoder, the Send Next Key one-shot or the terminal-input mark. The
 * toggles and the new/close actions fire once per press (`is_repeat` is the
 * key's auto-repeat bit); switching tabs and zoom reset repeat while held. */
static void main_chord_run(HWND hwnd, MainChord mc, bool is_repeat)
{
    switch (mc) {
    case MCHORD_FULLSCREEN:
        if (!is_repeat) SendMessage(hwnd, WM_COMMAND, IDM_VIEW_FULLSCREEN, 0);
        break;
    case MCHORD_NEW_TAB:
        if (!is_repeat) on_tab_new();
        break;
    case MCHORD_CLOSE_TAB:
        if (!is_repeat) close_active_tab();
        break;
    case MCHORD_AI_PANEL:
        if (!is_repeat) on_ai_clicked();
        break;
    case MCHORD_MARK_ISSUE:
        if (!is_repeat) mark_issue(hwnd, "key");
        break;
    case MCHORD_TAB_NEXT:
    case MCHORD_TAB_PREV: {
        int to = tab_chord_target(tabs_count(g_hwndTabs), tabs_get_active(g_hwndTabs),
                                  mc == MCHORD_TAB_NEXT ? 1 : -1);
        if (to >= 0) tabs_set_active(g_hwndTabs, to);
        break;
    }
    case MCHORD_ZOOM_RESET:
        apply_zoom_size(hwnd, zoom_reset_size(0));
        break;
    case MCHORD_NONE:
        break;
    }
}

/* WM_KEYDOWN. Returns true when the key was handled (WndProc returns 0). */
static bool key_on_keydown(HWND hwnd, WPARAM vk, LPARAM lParam)
{
    if (key_is_modifier(vk)) return false;

    const bool shift = key_is_down(VK_SHIFT);
    const bool ctrl  = key_is_down(VK_CONTROL);
    const bool alt   = key_is_down(VK_MENU);
    /* The AltGr guard: during an AltGr character GetKeyState(VK_CONTROL)
     * is down too, so every Ctrl shortcut requires Alt up. */
    const bool ctrl_only = ctrl && !alt;
    /* Auto-repeat (lParam bit 30, "the key was already down"): the toggle
     * shortcuts below must fire once per press, not once per repeated
     * WM_KEYDOWN while the chord is held. */
    const bool is_repeat = (lParam & (1L << 30)) != 0;

    /* The previous key's character has been dispatched by now. */
    g_key_oneshot_char = KEY_ONESHOT_NONE;

    /* Edit > Send Key's one-shots: this key bypasses every shortcut. */
    if (g_key_oneshot != KEY_ONESHOT_NONE) {
        KeyOneShot shot = g_key_oneshot;
        g_key_oneshot = KEY_ONESHOT_NONE;
        unsigned int mods = key_mods(shift, ctrl, alt) |
                            (shot == KEY_ONESHOT_ALT ? NSK_MOD_ALT : 0u);
        NsKey k = key_special_from_vk(vk);
        if (vk == VK_BACK) k = NSK_BACKSPACE;
        if (vk == VK_TAB)  k = NSK_TAB;
        if (k != NSK_NONE) {
            drop_queued_char(hwnd, lParam);
            session_send_key(hwnd, k, 0, mods);
        } else {
            g_key_oneshot_char = shot;   /* WM_CHAR finishes the job */
        }
        return true;
    }

    /* The main window's own chords (F11, Ctrl+Shift+T/W/M/Space, Ctrl+Tab,
     * Ctrl+Shift+Tab, Ctrl+0): one table in main_chords.c decides which key
     * is one, main_chord_run() performs it, taken before the key encoder so
     * none reaches the shell. Each drops the queued character, also on
     * auto-repeat, so it never leaks to the shell. */
    {
        const MainChord mc = main_chord_classify((unsigned)vk, shift, ctrl, alt, ai_gate_on());
        if (mc != MCHORD_NONE) {
            if (mc != MCHORD_FULLSCREEN) drop_queued_char(hwnd, lParam);
            main_chord_run(hwnd, mc, is_repeat);
            return true;
        }
    }
    /* Ctrl+Shift+C copies the selection (nothing if none) and never reaches
     * the shell. Plain Ctrl+C always falls through, so WM_CHAR sends 0x03
     * (SIGINT), selection or not, as in PuTTY (spec section 6.1). */
    if (ctrl_only && shift && vk == (WPARAM)'C') {
        do_copy(hwnd);
        g_ctrlc_swallow_char = true;
        return true;
    }
    /* Ctrl+V / Ctrl+Shift+V -- paste with confirmation (WM_CHAR swallows
     * the 0x16). */
    if (ctrl_only && vk == (WPARAM)'V') {
        do_paste(hwnd);
        return true;
    }
    /* Shift+Insert -- alternative paste shortcut */
    if (shift && !alt && vk == VK_INSERT) {
        do_paste(hwnd);
        return true;
    }
    /* Ctrl+= / Ctrl+- zoom */
    if (ctrl_only) {
        if (vk == VK_OEM_PLUS || vk == (WPARAM)'=') {
            apply_zoom(hwnd, 1);
            return true;
        }
        if (vk == VK_OEM_MINUS || vk == (WPARAM)'-') {
            apply_zoom(hwnd, -1);
            return true;
        }
    }

    if (!g_active_session || !g_active_session->term) return false;
    Terminal *t = g_active_session->term;

    /* PgUp/PgDn: the local scrollback on the primary screen, the program on
     * the alternate screen (less, vim, man, Edit -- it has no scrollback);
     * Shift+PgUp/PgDn always scroll back. */
    if (vk == VK_PRIOR || vk == VK_NEXT) {
        bool scroll = !ctrl && !alt && (shift || !t->alt_screen_active);
        if (scroll) {
            if (vk == VK_PRIOR)
                t->scrollback_offset = scroll_page_up(t->scrollback_offset,
                                                      t->rows,
                                                      term_max_scroll_offset(t));
            else
                t->scrollback_offset = scroll_page_down(t->scrollback_offset,
                                                        t->rows);
            update_scrollbar(hwnd);
            invalidate_terminal(hwnd);
            return true;
        }
    }
    /* Backspace: DEL (with Alt, ESC first). Ctrl+Backspace: BS over SSH
     * or telnet, DEL for a local session. The encoder decides; the queued
     * WM_CHAR (0x08, or 0x7F with Ctrl) is dropped. Ctrl with Alt (AltGr)
     * is left to its WM_CHAR as before. */
    if (vk == VK_BACK && (!ctrl || ctrl_only)) {
        drop_queued_char(hwnd, lParam);
        session_send_key(hwnd, NSK_BACKSPACE, 0, key_mods(shift, ctrl, alt));
        return true;
    }
    /* Shift+Tab: back-tab, CSI Z. Plain Tab is its WM_CHAR. */
    if (vk == VK_TAB && shift && !ctrl) {
        drop_queued_char(hwnd, lParam);
        session_send_key(hwnd, NSK_TAB, 0, NSK_MOD_SHIFT);
        return true;
    }
    /* Ctrl+Alt+letter the layout does not turn into a character: ESC then
     * the control byte. When it is AltGr, the WM_CHAR sends the character. */
    if (ctrl && alt && vk >= (WPARAM)'A' && vk <= (WPARAM)'Z' &&
        !key_layout_has_char(vk, lParam)) {
        drop_queued_char(hwnd, lParam);
        session_send_key(hwnd, NSK_CHAR, (unsigned char)('a' + (vk - 'A')),
                         NSK_MOD_CTRL | NSK_MOD_ALT);
        return true;
    }

    NsKey k = key_special_from_vk(vk);
    if (k != NSK_NONE) {
        session_send_key(hwnd, k, 0, key_mods(shift, ctrl, alt));
        return true;
    }
    return false;   /* a character key: its WM_CHAR does the sending */
}

/* WM_SYSKEYDOWN's outcome: whether -- and how -- the key was handled.
 * SENT_AND_PASS exists because an Alt chord sent to the shell must still
 * reach DefWindowProc afterward, so Windows' own "Alt pressed alone"
 * tracking clears the same way it would for a key it handled itself; only
 * HANDLED (F10 and Shift+F10) fully consumes the key-down. */
typedef enum {
    SYSKEYDOWN_NOT_HANDLED = 0,  /* DefWindowProc runs, nothing was sent */
    SYSKEYDOWN_HANDLED,          /* consumed: WndProc returns 0 */
    SYSKEYDOWN_SENT_AND_PASS     /* sent to the shell, DefWindowProc still runs */
} SysKeyDownResult;

/* WM_SYSKEYDOWN: Alt held without Ctrl, or F10. */
static SysKeyDownResult key_on_syskeydown(HWND hwnd, WPARAM vk, LPARAM lParam)
{
    const bool alt_ctx  = (lParam & (1L << 29)) != 0;
    const bool extended = (lParam & (1L << 24)) != 0;

    if (key_is_modifier(vk)) return SYSKEYDOWN_NOT_HANDLED;
    /* No transport (a disconnected tab): Alt behaves as before -- untouched
     * by any of this, straight to DefWindowProc. */
    if (!g_active_session || !g_active_session->term || !g_active_session->io.ctx)
        return SYSKEYDOWN_NOT_HANDLED;

    const bool shift = key_is_down(VK_SHIFT);
    const bool ctrl  = key_is_down(VK_CONTROL);

    if (!alt_ctx) {
        /* F10 and Shift+F10 arrive here without Alt: the shell's, not the
         * menu bar's (and Shift+F10 no longer becomes WM_CONTEXTMENU). */
        if (vk == VK_F10) {
            KeyOneShot shot = g_key_oneshot;
            g_key_oneshot = KEY_ONESHOT_NONE;
            g_key_oneshot_char = KEY_ONESHOT_NONE;
            const unsigned int shot_alt = shot == KEY_ONESHOT_ALT ? NSK_MOD_ALT : 0u;
            session_send_key(hwnd, NSK_F10, 0,
                             key_mods(shift, ctrl, false) | shot_alt);
            return SYSKEYDOWN_HANDLED;
        }
        return SYSKEYDOWN_NOT_HANDLED;
    }

    /* Left to Windows, one-shot armed or not: Alt+F4 (close), Alt+Space
     * (system menu; its WM_SYSCHAR is passed too), Alt+Esc (window
     * cycling), Alt+Enter, Alt+Tab, and Alt with a numpad key or a
     * non-extended navigation key, so Alt+0233 still composes a character.
     * A one-shot armed for one of these key-downs is left armed rather than
     * consumed: the raw one-shot bypasses Nutshell's own shortcuts, not the
     * chords Windows keeps for itself. */
    switch (vk) {
        case VK_F4: case VK_SPACE: case VK_ESCAPE: case VK_RETURN: case VK_TAB:
        case VK_CLEAR:
            return SYSKEYDOWN_NOT_HANDLED;
        case VK_INSERT: case VK_DELETE: case VK_HOME: case VK_END:
        case VK_PRIOR: case VK_NEXT:
        case VK_UP: case VK_DOWN: case VK_LEFT: case VK_RIGHT:
            if (!extended) return SYSKEYDOWN_NOT_HANDLED;
            break;
        default:
            if (vk >= VK_NUMPAD0 && vk <= VK_DIVIDE) return SYSKEYDOWN_NOT_HANDLED;
            break;
    }

    /* Past this point the key-down is ours: any armed one-shot has done its
     * job (this key already reaches the shell) and is consumed. */
    g_key_oneshot = KEY_ONESHOT_NONE;
    g_key_oneshot_char = KEY_ONESHOT_NONE;

    NsKey k = key_special_from_vk(vk);
    if (k != NSK_NONE) {
        session_send_key(hwnd, k, 0, key_mods(shift, ctrl, true));
        return SYSKEYDOWN_SENT_AND_PASS;
    }
    if (vk == VK_BACK) {
        drop_queued_char(hwnd, lParam);
        session_send_key(hwnd, NSK_BACKSPACE, 0, NSK_MOD_ALT);
        return SYSKEYDOWN_SENT_AND_PASS;
    }
    /* A character key: its WM_SYSCHAR sends ESC and the character. The
     * key-down itself still reaches DefWindowProc (SYSKEYDOWN_SENT_AND_PASS)
     * so Windows' Alt-alone tracking clears, but WM_SYSCHAR stays fully
     * consumed below so the character itself never opens menu mode. */
    return SYSKEYDOWN_SENT_AND_PASS;
}

/* WM_SYSCHAR: an Alt+character. Returns true when sent to the shell (and
 * therefore consumed, not passed to DefWindowProc). */
static bool key_on_syschar(HWND hwnd, WPARAM ch, LPARAM lParam)
{
    if (ch == (WPARAM)' ') return false;             /* Alt+Space: system menu */
    if (!(lParam & (1L << 29))) return false;         /* not an Alt character */
    /* No transport (a disconnected tab): Alt behaves as before. */
    if (!g_active_session || !g_active_session->term || !g_active_session->io.ctx)
        return false;
    if (ch == (WPARAM)'\r' || ch == (WPARAM)0x1B) return false;  /* Alt+Enter, Alt+Esc */
    /* Alt+numpad composition keys (non-extended scan codes 0x47-0x53). */
    UINT scan = (UINT)(((ULONG_PTR)lParam >> 16) & 0xFFu);
    if (!(lParam & (1L << 24)) && scan >= 0x47u && scan <= 0x53u) return false;

    {
        unsigned char ob[10];
        size_t on = 0;
        Utf16Route rt = utf16_input_route(&g_char_in, (uint16_t)ch, true, ob, &on);
        if (rt == UTF16_ROUTE_HELD) return true;      /* a high surrogate, held */
        g_key_oneshot_char = KEY_ONESHOT_NONE;
        if (rt == UTF16_ROUTE_SEND) {
            session_send_bytes(hwnd, (const char *)ob, on);   /* ESC + UTF-8 */
            return true;
        }
    }
    session_send_key(hwnd, NSK_CHAR, (unsigned char)ch, NSK_MOD_ALT);
    return true;
}

/* WM_CHAR: a character from the layout -- printable, Ctrl+letter's control
 * byte, Enter, Tab, Escape; any character from U+0080 up goes to the host as
 * UTF-8, one write per character. */
static void key_on_char(HWND hwnd, WPARAM wParam)
{
    if (!g_active_session || !g_active_session->term) return;
    unsigned char u8[10];
    size_t u8n = 0;
    Utf16Route rt = utf16_input_route(&g_char_in, (uint16_t)wParam,
                                      g_key_oneshot_char == KEY_ONESHOT_ALT,
                                      u8, &u8n);
    if (rt == UTF16_ROUTE_HELD) return;      /* a high surrogate, held */
    KeyOneShot shot = g_key_oneshot_char;
    g_key_oneshot_char = KEY_ONESHOT_NONE;
    if (rt == UTF16_ROUTE_SEND) {
        session_send_bytes(hwnd, (const char *)u8, u8n);
        return;
    }
    unsigned char c = u8[0];

    if (shot == KEY_ONESHOT_NONE) {
        if (c == 0x16) return;  /* Ctrl+V -- handled via do_paste in WM_KEYDOWN */
        if (c == 0x03 && g_ctrlc_swallow_char) {
            /* Ctrl+Shift+C copied in WM_KEYDOWN -- don't send SIGINT */
            g_ctrlc_swallow_char = false;
            return;
        }
    }
    unsigned int mods = 0;
    /* Ctrl+Space arrives as 0x20 with Ctrl down: NUL (Emacs set-mark, a
     * common tmux prefix). The AltGr guard keeps an AltGr space a space. */
    if (c == 0x20 && key_is_down(VK_CONTROL) && !key_is_down(VK_MENU))
        mods |= NSK_MOD_CTRL;
    if (shot == KEY_ONESHOT_ALT) mods |= NSK_MOD_ALT;
    session_send_key(hwnd, NSK_CHAR, c, mods);
}

/* Edit > Send Key. */
static void key_on_send_menu(HWND hwnd, UINT id)
{
    if (id >= IDM_SENDKEY_F1 && id <= IDM_SENDKEY_F12) {
        session_send_key(hwnd, (NsKey)((int)NSK_F1 + (int)(id - IDM_SENDKEY_F1)),
                         0, 0);
        return;
    }
    switch (id) {
        case IDM_SENDKEY_PGUP:
            session_send_key(hwnd, NSK_PGUP, 0, 0);
            break;
        case IDM_SENDKEY_PGDN:
            session_send_key(hwnd, NSK_PGDN, 0, 0);
            break;
        case IDM_SENDKEY_CTRL_V:
            session_send_key(hwnd, NSK_CHAR, (unsigned char)'v', NSK_MOD_CTRL);
            break;
        case IDM_SENDKEY_SHIFT_INSERT:
            session_send_key(hwnd, NSK_INSERT, 0, NSK_MOD_SHIFT);
            break;
        case IDM_SENDKEY_CTRL_EQUALS:
            session_send_key(hwnd, NSK_CHAR, (unsigned char)'=', NSK_MOD_CTRL);
            break;
        case IDM_SENDKEY_CTRL_MINUS:
            session_send_key(hwnd, NSK_CHAR, (unsigned char)'-', NSK_MOD_CTRL);
            break;
        case IDM_SENDKEY_RAW_NEXT:
            g_key_oneshot = KEY_ONESHOT_RAW;
            break;
        case IDM_SENDKEY_ALT_NEXT:
            g_key_oneshot = KEY_ONESHOT_ALT;
            break;
        default:
            break;
    }
}

/* Wait up to timeout_ms for is_done() to become true, pumping this
 * thread's inbound *sent* messages the whole time instead of blocking in
 * Sleep(). Used only in the WM_DESTROY exit path, waiting for background
 * workers (a connection thread, an AI stream) this window orphaned to
 * finish on their own.
 *
 * A plain Sleep loop here can deadlock: a connection thread can be
 * blocked showing a host-key or passphrase MessageBox owned by hwnd, and
 * Windows delivers some of that dialog's own housekeeping (WM_ENABLE and
 * similar) to the owner via a cross-thread SendMessage -- which blocks
 * the sending thread until hwnd's thread (this one) calls
 * GetMessage/PeekMessage/WaitMessage and lets the system dispatch it.
 * While this thread sits in Sleep(), that dispatch never happens, so the
 * dialog can never finish, so the worker never reaches the code that
 * would let is_done() become true: the wait -- and thus the whole
 * shutdown -- hangs for its full timeout, or a very long time, every time.
 *
 * MsgWaitForMultipleObjects(..., QS_SENDMESSAGE) both wakes promptly when
 * such a message arrives and, like any of the wait/peek/get calls, causes
 * the system to dispatch it. The explicit PeekMessage drain right after is
 * a belt-and-braces catch for anything the wait alone didn't already
 * hand off; it is filtered to PM_QS_SENDMESSAGE so it can never pick up an
 * ordinary posted message (WM_PAINT, WM_TIMER, ...) and re-enter state
 * that is mid-teardown here. */
static void pump_wait_ms(DWORD timeout_ms, int (*is_done)(void))
{
    DWORD start = GetTickCount();
    for (;;) {
        if (is_done()) return;
        DWORD elapsed = GetTickCount() - start;
        if (elapsed >= timeout_ms) return;
        DWORD slice = timeout_ms - elapsed;
        if (slice > 20) slice = 20;   /* re-check is_done() often */

        MsgWaitForMultipleObjects(0, NULL, FALSE, slice, QS_SENDMESSAGE);

        MSG msg;
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE | PM_QS_SENDMESSAGE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
}

static int conn_jobs_done(void)
{
    return InterlockedCompareExchange(&g_live_conn_jobs, 0, 0) <= 0 &&
           admin_pty_live_count() == 0;
}

/* Margin geometry of the active terminal's view, shared by the paint and the
 * hit test. Returns the number of segments (0 without a terminal). */
static int origin_margin_layout(const Terminal *term, TermOriginRun *runs,
                                int max_runs, int *n_runs, OriginBarSeg *segs,
                                int max_segs)
{
    *n_runs = term_origin_view_runs(term, runs, max_runs);
    return origin_bar_layout(runs, *n_runs, term->rows, g_tab_height,
                             g_renderer.charHeight, STROKE_HAIRLINE, segs,
                             max_segs);
}

static int origin_bar_width(void)
{
    int bw = ns_scale(SP_XS, g_dpi);
    return bw > g_left_margin ? g_left_margin : bw;
}

static void origin_tip_destroy(void)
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
static void origin_hover_update(HWND hwnd, int x, int y)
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
static void origin_tip_revalidate(HWND hwnd)
{
    if (!g_origin_tip) return;
    POINT pt;
    if (!GetCursorPos(&pt) || !ScreenToClient(hwnd, &pt)) {
        origin_tip_destroy();
        return;
    }
    origin_hover_update(hwnd, pt.x, pt.y);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CREATE:
            /* M-8: resolve config file to an absolute path at startup so
             * GetOpenFileNameA (file browse dialogs) cannot change CWD and
             * cause saves to go to the wrong directory. */
            {
                char exe_dir[MAX_PATH];
                get_exe_dir(exe_dir, sizeof(exe_dir));
                if (exe_dir[0] != '\0') {
                    (void)snprintf(g_config_path, sizeof(g_config_path),
                                   "%s\\" CONFIG_FILENAME, exe_dir);
                } else {
                    /* Could not determine the exe's own directory: fall
                     * back to an absolute per-user location instead of a
                     * bare relative CONFIG_FILENAME, which would silently
                     * read/write into whatever the process's current
                     * working directory happens to be. If even
                     * %LOCALAPPDATA% is unavailable, refuse to guess --
                     * leave g_config_path empty so config_save() (which
                     * itself refuses an empty path) never writes to the
                     * CWD either. */
                    char local_appdata[MAX_PATH];
                    DWORD la_len = GetEnvironmentVariableA(
                        "LOCALAPPDATA", local_appdata, (DWORD)sizeof(local_appdata));
                    if (la_len > 0 && la_len < sizeof(local_appdata) &&
                        config_fallback_path(local_appdata, g_config_path,
                                             sizeof(g_config_path))) {
                        char nutshell_dir[MAX_PATH];
                        (void)snprintf(nutshell_dir, sizeof(nutshell_dir),
                                       "%s\\Nutshell", local_appdata);
                        CreateDirectoryA(nutshell_dir, NULL);
                    } else {
                        g_config_path[0] = '\0';
                    }
                }

                ConfigLoadReport load_rep;
                memset(&load_rep, 0, sizeof(load_rep));
                load_rep.status = CONFIG_LOAD_MISSING;
                g_config = (g_config_path[0] != '\0')
                          ? config_load_report(g_config_path, &load_rep)
                          : NULL;
                ConfigLoadStatus load_status = load_rep.status;
                int launch_no_folder = 0;
                int launch_need_save = 0;
                if (!g_config) {
                    if (g_config_path[0] == '\0') {
                        launch_no_folder = 1;
                        g_config_save_disabled = 1;
                    } else if (load_status == CONFIG_LOAD_UNREADABLE) {
                        /* M3/M4: the file is there, but this process could
                         * not safely read it (or, for an unparseable file,
                         * could not even back it up first) -- there is
                         * nothing wrong with the user's real config, only
                         * with this run's ability to see it. Saving
                         * defaults over it would destroy it for good, so
                         * saving is refused for the rest of this run
                         * instead (every save site is passed "" in place
                         * of g_config_path -- see g_config_save_disabled's
                         * own comment). */
                        g_config_save_disabled = 1;
                    } else {
                        /* CONFIG_LOAD_MISSING (first run) or CONFIG_LOAD_INVALID
                         * (unparseable, but backed up successfully): safe to
                         * save fresh defaults over `path`. */
                        launch_need_save = 1;
                    }
                    g_config = config_new_default();
                } else if (load_rep.missing_count > 0) {
                    /* An upgrade: the file lacks settings this version
                     * knows; add them to the file now. */
                    launch_need_save = 1;
                }

                /* Untouched 1.2.92 voice defaults were migrated in memory: the
                 * save writes the marker (notice_launch_save_wanted still
                 * refuses it in demo mode). The Right Shift move shows no notice;
                 * an empty language that became English (UK) does: notice_upgrade
                 * adds that one line from load_rep.voice_lang_migrated. */
                if (load_rep.voice_migrated) launch_need_save = 1;

                /* Default log_dir to the exe directory when not set */
                if (g_config->settings.log_dir[0] == '\0' && exe_dir[0] != '\0')
                    (void)snprintf(g_config->settings.log_dir,
                                   sizeof(g_config->settings.log_dir),
                                   "%s", exe_dir);

                /* First start by a version that knows about local shells:
                 * give the user a real saved "Local shell" profile at the
                 * top of the list (spec section 5). It is an ordinary row
                 * from then on -- rename it, edit it, delete it. M5: report
                 * it if this fails to save -- silently doing nothing here
                 * would leave the profile showing for this run only, gone
                 * again the moment Nutshell restarts, with no indication
                 * why. */
                launch_need_save = notice_launch_save_wanted(
                    g_startup_action == CLI_UI_DEMO, launch_need_save,
                    config_ensure_local_profile(g_config));

                /* One save covers the new file, the added settings and the
                 * Local shell profile. The notices are only queued here (the
                 * theme is not resolved yet); WM_STARTUP_CONNECT shows them. */
                {
                    NoticeLaunch nl;
                    char fb_folder[MAX_PATH];
                    memset(&nl, 0, sizeof(nl));
                    nl.status = load_status;
                    nl.no_folder = launch_no_folder;
                    nl.rep = &load_rep;
                    nl.version = APP_VERSION;
                    nl.s = &g_config->settings;
                    fb_folder[0] = '\0';
                    if (exe_dir[0] == '\0' && g_config_path[0] != '\0') {
                        char *sep = strrchr(g_config_path, '\\');
                        size_t flen = sep ? (size_t)(sep - g_config_path) : 0u;
                        if (flen > 0u && flen < sizeof(fb_folder)) {
                            memcpy(fb_folder, g_config_path, flen);
                            fb_folder[flen] = '\0';
                            nl.fallback_folder = fb_folder;
                        }
                    }
                    if (launch_need_save && !g_config_save_disabled) {
                        nl.saved = 1;
                        nl.save_ok = (config_save(g_config, g_config_path) == 0);
                    }
                    notice_launch_plan(&g_launch_notices, &nl);
                }

                /* The debug log follows the saved settings (hand-edited until the
                 * Settings > Debugging page exists). */
                dlog_configure(&g_config->settings);

                /* What was loaded, and the debug settings now in effect. The
                 * path, status and counts only: no setting's value that could
                 * be a secret ever reaches the log. */
                {
                    int preserved = g_config->settings.ai_api_key_enc_preserved[0] != '\0';
                    for (size_t pi = 0; pi < g_config->profiles.size && !preserved; pi++) {
                        const Profile *pp = (const Profile *)vec_get(&g_config->profiles, pi);
                        if (pp && pp->password_enc_preserved[0] != '\0') preserved = 1;
                    }
                    const Settings *cs = &g_config->settings;
                    DLOG(DLOG_GENERAL, DLOG_INFO, 0u, "config.load",
                         "path=%s status=%s profiles=%d migrated=%d other_pc_blobs=%d "
                         "debug=%d content=%d recorder=%d screenshot=%d "
                         "max_file_mb=%d max_total_mb=%d",
                         g_config_path[0] ? g_config_path : "-",
                         load_status == CONFIG_LOAD_OK ? "ok"
                             : load_status == CONFIG_LOAD_MISSING ? "missing"
                             : load_status == CONFIG_LOAD_INVALID ? "invalid" : "unreadable",
                         (int)g_config->profiles.size, g_config->loaded_migrated,
                         preserved, cs->debug_enabled, cs->debug_include_content,
                         cs->debug_recorder, cs->debug_screenshot,
                         cs->debug_max_file_mb, cs->debug_max_total_mb);
                }
            }

            g_hInst = ((LPCREATESTRUCT)lParam)->hInstance;

            /* Read the system "reduced motion" preference once at
             * startup; WM_SETTINGCHANGE keeps it current afterward. */
            refresh_reduced_motion();

            /* Look up colour theme from config */
            {
                int idx = ui_theme_find(g_config->settings.colour_scheme);
                g_theme = ui_theme_get(idx);
                ui_theme_resolve(g_theme, &g_tokens);
            }

            /* Compute DPI-scaled tab height and terminal left margin */
            g_dpi = get_window_dpi(hwnd);
            DLOG(DLOG_GENERAL, DLOG_INFO, 0u, "app.env",
                 "dpi=%d theme=%s monitors=%d font_size=%d", g_dpi,
                 g_config->settings.colour_scheme, GetSystemMetrics(SM_CMONITORS),
                 g_config->settings.font_size);
            g_tab_height = ns_scale(TAB_HEIGHT_BASE, g_dpi);
            g_left_margin = ns_scale(TERM_LEFT_MARGIN, g_dpi);

            app_font_load_ui();

            /* Configure the ns_font cache's faces before anything asks it
             * for a font: proportional Inter for chrome, the configured
             * terminal font/size for FONT_MONO. */
            ns_font_set_faces(APP_FONT_UI_FACE,
                              g_config->settings.font[0]
                                  ? g_config->settings.font : APP_FONT_DEFAULT,
                              g_config->settings.font_size > 0
                                  ? g_config->settings.font_size : 12);

            /* UI font for owner-drawn menus */
            g_hMenuFont = ns_font(FONT_BODY, g_dpi);

            tabs_init(g_hInst);
            csb_register(g_hInst);

            RECT rc;
            GetClientRect(hwnd, &rc);

            g_hwndTabs = tabs_create(hwnd, 0, 0, rc.right, g_tab_height);

            /* Custom themed scrollbar on the right edge */
            g_hwndScrollbar = csb_create(hwnd,
                rc.right - CSB_WIDTH, g_tab_height,
                CSB_WIDTH, rc.bottom - g_tab_height,
                g_theme, g_hInst);
            tabs_set_callbacks(g_hwndTabs, on_tab_select, on_tab_new, on_tab_close, on_settings_clicked, on_log_toggle);
            tabs_set_ai_callback(g_hwndTabs, on_ai_clicked);
            tabs_set_status_click_callback(g_hwndTabs, on_status_click);
            tabs_set_theme(g_hwndTabs, g_theme);
            /* Nothing of the AI assistant (its panel, its DLLs, its menu
             * items, its tab button) exists while the switch is off. */
            if (g_config->settings.ai_enabled)
                ai_feature_on(hwnd);
            voice_feature_apply(hwnd);   /* after the AI decision; voice is off unless saved on */
            tabs_set_ai_visible(g_hwndTabs, ai_gate_on());

            renderer_init(&g_renderer,
                          g_config->settings.font[0]
                              ? g_config->settings.font : APP_FONT_DEFAULT,
                          g_config->settings.font_size > 0
                              ? g_config->settings.font_size : 12,
                          get_window_dpi(hwnd));
            apply_config_colors();
            themed_apply_title_bar(hwnd, g_theme);
            origin_tip_destroy();

            /* Start I/O timer (10ms) and animation timer (500ms) */
            SetTimer(hwnd, 1, 10,  NULL);
            SetTimer(hwnd, 2, 500, NULL);
            
            /* Attach menu bar */
            SetMenu(hwnd, create_app_menu());

            /* Initialize GDI+ for acorn watermark rendering */
            {
                GdiplusStartupInput gdip_input;
                gdip_input.GdiplusVersion = 1;
                gdip_input.DebugEventCallback = NULL;
                gdip_input.SuppressBackgroundThread = FALSE;
                gdip_input.SuppressExternalCodecs = FALSE;
                if (GdiplusStartup(&g_gdip_token, &gdip_input, NULL) == 0) {
                    /* Load acorn PNG from embedded RCDATA resource */
                    HRSRC hRes = FindResource(g_hInst,
                                              MAKEINTRESOURCE(IDR_ACORN_PNG),
                                              RT_RCDATA);
                    if (hRes) {
                        DWORD sz = SizeofResource(g_hInst, hRes);
                        HGLOBAL hMem = LoadResource(g_hInst, hRes);
                        if (hMem && sz > 0) {
                            const void *data = LockResource(hMem);
                            HGLOBAL hBuf = GlobalAlloc(GMEM_MOVEABLE, sz);
                            if (hBuf) {
                                void *buf = GlobalLock(hBuf);
                                memcpy(buf, data, sz);
                                GlobalUnlock(hBuf);
                                IStream *stream = NULL;
                                if (CreateStreamOnHGlobal(hBuf, TRUE,
                                                         &stream) == S_OK) {
                                    GdipCreateBitmapFromStream(stream,
                                        (GpBitmap **)&g_acorn_image);
                                    stream->lpVtbl->Release(stream);
                                }
                            }
                        }
                    }
                }
            }

            PostMessage(hwnd, WM_STARTUP_CONNECT, 0, 0);

            return 0;

        case WM_INITMENUPOPUP: {
            /* View > AI Approval: the panel's current level and Auto state */
            if (g_hAiApprovalMenu && (HMENU)wParam == g_hAiApprovalMenu) {
                int open = g_hwndAiChat && IsWindow(g_hwndAiChat)
                           && IsWindowVisible(g_hwndAiChat);
                CmdPolicy pol = cmd_policy_default();
                if (open && !ai_chat_get_policy(g_hwndAiChat, &pol)) open = 0;
                AiApprovalMenuItem ai_items[AI_APPROVAL_MENU_ITEMS];
                int ai_n = ai_approval_menu_build(ai_gate_on(), open, pol, ai_items);
                ai_approval_menu_sync(g_hAiApprovalMenu, ai_items, ai_n);
                break;
            }
            /* Grey out "Save AI Chat..." when no content or panel hidden */
            HMENU hBar = GetMenu(hwnd);
            if (hBar) {
                int has = g_hwndAiChat && IsWindow(g_hwndAiChat)
                          && ai_chat_has_content(g_hwndAiChat);
                EnableMenuItem(hBar, IDM_FILE_SAVE_AI,
                               (UINT)(MF_BYCOMMAND
                                      | (has ? MF_ENABLED : MF_GRAYED)));
            }
            break;
        }

        case WM_COMMAND:
            if (LOWORD(wParam) >= IDM_SENDKEY_F1 &&
                LOWORD(wParam) <= IDM_SENDKEY_ALT_NEXT) {
                key_on_send_menu(hwnd, LOWORD(wParam));
                return 0;
            }
            switch (LOWORD(wParam)) {
                case IDC_CHAT_THINKING_MODE:
                    /* A click on a Thinking row cycled the display (sent by
                     * the chat panel; lParam = the new ThinkPref). Store it
                     * as the saved choice. --ui-demo keeps it in memory only
                     * (the demo runs on the user's real config). */
                    if (g_config && g_startup_action != CLI_UI_DEMO) {
                        int tpref = (int)lParam;
                        if (tpref < THINK_PREF_AUTO || tpref > THINK_PREF_MAX)
                            tpref = THINK_PREF_AUTO;
                        g_config->settings.ai_thinking_mode = tpref;
                        config_save(g_config, active_config_path());
                    }
                    return 0;
                case IDM_FILE_NEW_SESSION:
                    on_tab_new();
                    return 0;
                case IDM_FILE_CLOSE_TAB:
                    close_active_tab();
                    return 0;
                case IDM_FILE_CONNECT:
                    PostMessage(hwnd, WM_SHOW_SESSION_MANAGER, 0, 0);
                    return 0;
                case IDM_FILE_DISCONNECT:
                    if (g_active_session) {
                        int tidx = tabs_find(g_hwndTabs, g_active_session);
                        if (tidx >= 0)
                            on_status_click(tidx, g_active_session,
                                            tabs_get_status(g_hwndTabs, tidx));
                    }
                    return 0;
                case IDM_FILE_LOG_START:
                    if (g_active_session) {
                        int tidx = tabs_find(g_hwndTabs, g_active_session);
                        if (tidx >= 0 && !tabs_get_logging(g_hwndTabs, tidx))
                            on_log_toggle(tidx, g_active_session);
                    }
                    return 0;
                case IDM_FILE_LOG_STOP:
                    if (g_active_session) {
                        int tidx = tabs_find(g_hwndTabs, g_active_session);
                        if (tidx >= 0 && tabs_get_logging(g_hwndTabs, tidx))
                            on_log_toggle(tidx, g_active_session);
                    }
                    return 0;
                case IDM_FILE_EXIT:
                    PostMessage(hwnd, WM_CLOSE, 0, 0);
                    return 0;
                case IDM_EDIT_COPY:
                    do_copy(hwnd);
                    return 0;
                case IDM_EDIT_PASTE:
                    do_paste(hwnd);
                    return 0;
                case IDM_EDIT_SELECT_ALL:
                    if (g_active_session && g_active_session->term) {
                        Session *as = g_active_session;
                        if (g_drag_session == as) end_terminal_drag(hwnd);
                        if (as->sel.valid || as->sel.active)
                            DLOG(DLOG_GENERAL, DLOG_DEBUG, as->log_id, "sel.clear",
                                 "reason=%s", "click");
                        selection_select_all(&as->sel, as->term);
                        force_full_terminal_repaint(hwnd, as->term);
                        (void)copy_terminal_selection(hwnd, as);
                    }
                    return 0;
                case IDM_EDIT_RESET_MODES:
                    /* The way out of a stuck state: leave the alternate
                     * screen and turn off the mouse, application cursor
                     * keys, bracketed paste and insert mode. The text on
                     * screen and the history stay. */
                    if (g_active_session && g_active_session->term) {
                        Session *as = g_active_session;
                        mouse_release_all(hwnd, as);
                        term_reset_modes(as->term);
                        mouse_tracker_forget(&as->mouse);
                        mouse_release_capture(hwnd, as);
                        update_scrollbar(hwnd);
                        force_full_terminal_repaint(hwnd, as->term);
                    }
                    return 0;
                case IDM_EDIT_SETTINGS:
                    /* lParam carries a SETTINGS_PAGE_* override when this
                     * is posted synthetically (ai_chat.c's no-key state
                     * wants Provider) rather than a real menu click,
                     * which always has lParam 0 -- indistinguishable from
                     * "no override" here since page 0 (Appearance) is
                     * also the default settings_nav_first_page() opens
                     * on. */
                    on_settings_clicked_page(lParam ? (int)lParam : -1);
                    return 0;
                case IDM_FILE_SAVE_AI:
                    if (!ai_gate_on()) return 0;
                    /* Forward to the AI chat's save button (IDC_CHAT_SAVE) */
                    if (g_hwndAiChat && IsWindow(g_hwndAiChat))
                        SendMessage(g_hwndAiChat, WM_COMMAND,
                                    MAKEWPARAM(4010 /*IDC_CHAT_SAVE*/,
                                               BN_CLICKED), 0);
                    return 0;
                case IDM_VIEW_AI_CHAT:
                    if (!ai_gate_on()) return 0;
                    on_ai_clicked();
                    return 0;
                case IDM_VIEW_AI_UNDOCK:
                    if (!ai_gate_on()) return 0;
                    on_ai_dock_toggle(hwnd);
                    return 0;
                case IDM_VIEW_AI_LEVEL_BASE:
                case IDM_VIEW_AI_LEVEL_BASE + 1:
                case IDM_VIEW_AI_LEVEL_BASE + 2:
                case IDM_VIEW_AI_LEVEL_BASE + 3:
                case IDM_VIEW_AI_AUTO:
                    if (!ai_gate_on() || !g_hwndAiChat || !IsWindow(g_hwndAiChat)
                        || !IsWindowVisible(g_hwndAiChat))
                        return 0;
                    if (LOWORD(wParam) == IDM_VIEW_AI_AUTO)
                        ai_chat_toggle_auto(g_hwndAiChat);
                    else
                        ai_chat_set_level(g_hwndAiChat,
                                          (int)LOWORD(wParam) - IDM_VIEW_AI_LEVEL_BASE);
                    return 0;
                case IDM_VIEW_FULLSCREEN: {
                    static WINDOWPLACEMENT wp_prev;
                    static int wp_init = 0;
                    if (!wp_init) { memset(&wp_prev, 0, sizeof(wp_prev)); wp_prev.length = sizeof(wp_prev); wp_init = 1; }
                    LONG style = GetWindowLong(hwnd, GWL_STYLE);
                    if (style & WS_OVERLAPPEDWINDOW) {
                        MONITORINFO mi;
                        mi.cbSize = sizeof(mi);
                        if (GetWindowPlacement(hwnd, &wp_prev) &&
                            GetMonitorInfo(MonitorFromWindow(hwnd,
                                           MONITOR_DEFAULTTOPRIMARY), &mi)) {
                            SetWindowLong(hwnd, GWL_STYLE,
                                          (LONG)((DWORD)style & ~(DWORD)WS_OVERLAPPEDWINDOW));
                            SetWindowPos(hwnd, HWND_TOP,
                                (int)mi.rcMonitor.left, (int)mi.rcMonitor.top,
                                (int)(mi.rcMonitor.right - mi.rcMonitor.left),
                                (int)(mi.rcMonitor.bottom - mi.rcMonitor.top),
                                SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
                        }
                    } else {
                        SetWindowLong(hwnd, GWL_STYLE,
                                      (LONG)((DWORD)style | (DWORD)WS_OVERLAPPEDWINDOW));
                        SetWindowPlacement(hwnd, &wp_prev);
                        SetWindowPos(hwnd, NULL, 0, 0, 0, 0,
                            SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER |
                            SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
                    }
                    return 0;
                }
                case IDM_HELP_SHORTCUTS:
                    show_shortcuts(hwnd);
                    return 0;
                case IDM_HELP_GUIDE:
                    help_guide_show(hwnd, g_config->settings.colour_scheme);
                    return 0;
                case IDM_ABOUT:
                    show_about_dialog(hwnd);
                    return 0;
                case IDM_HELP_MARK_ISSUE:
                    mark_issue(hwnd, "menu");
                    return 0;
                case IDM_HELP_LOG_FOLDER:
                    open_debug_log_folder(hwnd);
                    return 0;
            }
            break;

        case WM_MEASUREITEM: {
            MEASUREITEMSTRUCT *mis = (MEASUREITEMSTRUCT *)lParam;
            if (mis->CtlType == ODT_MENU) {
                MenuItemData *mi = (MenuItemData *)(ULONG_PTR)mis->itemData;
                if (mi && mi->is_separator) {
                    mis->itemHeight = (UINT)ns_scale(6, g_dpi);
                    mis->itemWidth  = 0;
                    return TRUE;
                }
                if (mi) {
                    HDC hdc = GetDC(hwnd);
                    HFONT oldFont = g_hMenuFont ? (HFONT)SelectObject(hdc, g_hMenuFont) : NULL;
                    SIZE sz = {0, 0};
                    GetTextExtentPoint32A(hdc, mi->text, (int)strlen(mi->text), &sz);
                    /* Top-level menu bar items: tighter padding */
                    int hpad = (mi->hSub && !mi->nested) ? ns_scale(10, g_dpi)
                                                         : ns_scale(24, g_dpi);
                    mis->itemWidth = (UINT)sz.cx + (UINT)hpad;
                    if (mi->mark) mis->itemWidth += (UINT)ns_scale(SZ_MENU_MARK_COL, g_dpi);
                    if (mi->accel[0]) {
                        SIZE az;
                        GetTextExtentPoint32A(hdc, mi->accel, (int)strlen(mi->accel), &az);
                        mis->itemWidth += (UINT)az.cx + (UINT)ns_scale(12, g_dpi);
                    }
                    mis->itemHeight = (UINT)sz.cy + (UINT)ns_scale(4, g_dpi);
                    if (oldFont) SelectObject(hdc, oldFont);
                    ReleaseDC(hwnd, hdc);
                    return TRUE;
                }
            }
            break;
        }

        case WM_DRAWITEM: {
            DRAWITEMSTRUCT *dis = (DRAWITEMSTRUCT *)lParam;
            if (dis->CtlType == ODT_MENU) {
                MenuItemData *mid = (MenuItemData *)(ULONG_PTR)dis->itemData;
                if (!mid) break;
                HDC hdc = dis->hDC;
                HFONT oldFont = g_hMenuFont ? (HFONT)SelectObject(hdc, g_hMenuFont) : NULL;
                RECT rcItem = dis->rcItem;
                int grayed = (dis->itemState & ODS_GRAYED) != 0;
                int selected = (dis->itemState & ODS_SELECTED) != 0 && !grayed;

                /* Theme colours */
                COLORREF cBg   = g_theme ? menu_tc(g_theme->bg_secondary) : GetSysColor(COLOR_MENU);
                COLORREF cFg   = g_theme ? menu_tc(g_theme->text_main)    : GetSysColor(COLOR_MENUTEXT);
                COLORREF cSel  = g_theme ? menu_tc(g_theme->accent)       : GetSysColor(COLOR_HIGHLIGHT);
                COLORREF cDim  = g_theme ? menu_tc(g_theme->text_dim)     : GetSysColor(COLOR_GRAYTEXT);
                COLORREF cBord = g_theme ? menu_tc(g_theme->border)       : GetSysColor(COLOR_MENUHILIGHT);
                /* Text on the selected (accent-filled) row: the token
                 * system's contrast-optimal label for accent, and a
                 * slightly dimmed version of it for the accelerator
                 * column (Design-System Foundation, task 10). */
                COLORREF cSelFg    = g_theme ? menu_tc(ns_tokens()->accent.label)
                                             : GetSysColor(COLOR_HIGHLIGHTTEXT);
                COLORREF cSelFgDim = g_theme ? rgb_alpha(cSelFg, cSel, 0.75f)
                                             : cSelFg;

                if (mid->is_separator) {
                    HBRUSH bgBr = CreateSolidBrush(cBg);
                    FillRect(hdc, &rcItem, bgBr);
                    DeleteObject(bgBr);
                    int my = (rcItem.top + rcItem.bottom) / 2;
                    HPEN sepPen = CreatePen(PS_SOLID, 1, cBord);
                    HPEN oldPen = (HPEN)SelectObject(hdc, sepPen);
                    MoveToEx(hdc, rcItem.left + ns_scale(4, g_dpi), my, NULL);
                    LineTo(hdc, rcItem.right - ns_scale(4, g_dpi), my);
                    SelectObject(hdc, oldPen);
                    DeleteObject(sepPen);
                    if (oldFont) SelectObject(hdc, oldFont);
                    return TRUE;
                }

                /* Background */
                HBRUSH itemBr = CreateSolidBrush(selected ? cSel : cBg);
                FillRect(hdc, &rcItem, itemBr);
                DeleteObject(itemBr);

                SetBkMode(hdc, TRANSPARENT);
                COLORREF cText = grayed ? cDim : (selected ? cSelFg : cFg);
                SetTextColor(hdc, cText);

                /* Text — left aligned with padding */
                int xPad = ns_scale(8, g_dpi);
                RECT rcText = rcItem;
                rcText.left += xPad;
                if (mid->mark) {
                    /* A mark column before the text: a dot for the radio
                     * group, a tick for a check, drawn when ODS_CHECKED. */
                    if (dis->itemState & ODS_CHECKED) {
                        int col = ns_scale(SZ_MENU_MARK_COL, g_dpi);
                        int cx = rcText.left + col / 2 - ns_scale(SP_XS, g_dpi);
                        int cy = (rcItem.top + rcItem.bottom) / 2;
                        int r = ns_scale(3, g_dpi);
                        if (mid->mark == AI_APPROVAL_MARK_RADIO) {
                            HBRUSH dot = CreateSolidBrush(cText);
                            HPEN nop = (HPEN)SelectObject(hdc, GetStockObject(NULL_PEN));
                            HGDIOBJ ob = SelectObject(hdc, dot);
                            Ellipse(hdc, cx - r, cy - r, cx + r + 1, cy + r + 1);
                            SelectObject(hdc, ob);
                            SelectObject(hdc, nop);
                            DeleteObject(dot);
                        } else {
                            HPEN tick = CreatePen(PS_SOLID, ns_scale(STROKE_RULE, g_dpi), cText);
                            HPEN op = (HPEN)SelectObject(hdc, tick);
                            MoveToEx(hdc, cx - r, cy, NULL);
                            LineTo(hdc, cx - r / 3, cy + r);
                            LineTo(hdc, cx + r + 1, cy - r);
                            SelectObject(hdc, op);
                            DeleteObject(tick);
                        }
                    }
                    rcText.left += ns_scale(SZ_MENU_MARK_COL, g_dpi);
                }
                DrawTextA(hdc, mid->text, -1, &rcText,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE);

                /* Accelerator — right aligned */
                if (mid->accel[0]) {
                    SetTextColor(hdc, selected ? cSelFgDim : cDim);
                    RECT rcAccel = rcItem;
                    rcAccel.right -= xPad;
                    DrawTextA(hdc, mid->accel, -1, &rcAccel,
                              DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
                }
                if (oldFont) SelectObject(hdc, oldFont);
                return TRUE;
            }
            break;
        }

        case WM_TIMER:
            if (wParam == 1) {
                /* Poll connected sessions only (skip those still connecting) */
                Session *s = g_session_list;
                while (s) {
                    if (s->admin_start) admin_shell_step(hwnd, s);
                    if (s->io.ctx && s->conn_state == CONN_IDLE) {
                        session_take_resize(hwnd, s, 0);
                        int poll_rc = s->io.poll(s->io.ctx, s->term,
                                                      s->session_log);
                        session_send_reply(s);

                        /* ConPTY never delivers a real pipe EOF just because
                         * the shell exited -- conhost keeps the session
                         * alive until ClosePseudoConsole runs (local_pty.c,
                         * local_pty_close()), so local_pty_poll() correctly
                         * never reports -2 for that by itself any more. A
                         * local session's "disconnected" signal is instead
                         * the shell process itself, watched here once this
                         * tick's pending output (if any) has been drained. */
                        const LocalPty *lpty = local_pty_from_io(&s->io);
                        if (poll_rc == 0 && lpty && local_pty_child_exited(lpty)) {
                            DLOG(DLOG_SHELL, DLOG_INFO, s->log_id, "shell.exit", "code=%ld",
                                 local_pty_exit_code(lpty));
                            poll_rc = -2;
                        }

                        if (s->io.kind == SESSION_TELNET && s->io.ctx &&
                            telnet_io_take_password_request(s->io.ctx))
                            PostMessage(hwnd, WM_TELNET_PASSWORD, (WPARAM)s,
                                        (LPARAM)telnet_io_serial(s->io.ctx));

                        if (poll_rc > 0) {
                            s->last_recv_tick = GetTickCount();
                            update_scrollbar(hwnd);

                            /* Platform auto-detect: only while the profile
                             * didn't pin an explicit platform (platform_locked,
                             * item 4 -- an operator's choice is never
                             * overridden by anything below). Re-scanning every
                             * data-bearing tick during the initial window is
                             * what lets a banner split across multiple reads
                             * still be caught. */
                            if (!s->platform_locked && !s->platform_scanned) {
                                /* Sized to the rows' content, not a fixed
                                 * buffer: a fixed one cut a wide last row
                                 * short and lost the prompt at its end. The
                                 * step only ever moves an unresolved session
                                 * to a platform; a resolved one that reads
                                 * differently is marked contradicted instead
                                 * of moved (cmd_detect.h). */
                                size_t detect_len = 0;
                                char *detect_buf = term_extract_last_n_dup(
                                    s->term, 40, &detect_len);
                                CmdPlatform plat = (CmdPlatform)s->ai_state.platform;
                                CmdDetectConfidence detect_conf = cmd_detect_scan_step(
                                    detect_buf, detect_len, &plat,
                                    &s->ai_state.platform_contradicted);
                                s->ai_state.platform = (int)plat;
                                free(detect_buf);

                                s->platform_scan_ticks++;
                                if (detect_conf == CMD_DETECT_BANNER ||
                                    s->platform_scan_ticks >= PLATFORM_DETECT_MAX_TICKS)
                                    s->platform_scanned = 1;
                            } else if (!s->platform_locked) {
                                /* Resolved (or gave up) once already. The
                                 * invariant from here on (CLAUDE.md): host
                                 * output may only make the session's
                                 * classification STRICTER, never looser. The
                                 * platform never changes again: a last row
                                 * that contradicts it sets the sticky
                                 * contradicted flag, and from then on the
                                 * session's commands are judged under the
                                 * worse of its platform's ruleset and
                                 * UNKNOWN's (cmd_classify_session()) --
                                 * UNKNOWN alone is looser than every device
                                 * ruleset somewhere. Cheap on purpose: only
                                 * the last non-empty row, no banner scan,
                                 * sized to its content so a wide row keeps
                                 * its prompt. */
                                size_t last_len = 0;
                                char *last_row = term_extract_last_n_dup(
                                    s->term, 1, &last_len);
                                cmd_detect_watch_step(
                                    last_row, last_len,
                                    (CmdPlatform)s->ai_state.platform,
                                    &s->ai_state.platform_contradicted);
                                free(last_row);
                            }
                        }

                        /* Keepalive, the socket-liveness counter and the two
                         * timeout rails are libssh2-specific and are skipped
                         * for a local session (spec section 2). */
                        if (s->io.kind == SESSION_SSH) {
                            DWORD now_tick = GetTickCount();

                            /* Track socket-level liveness via the libssh2 RECV
                             * callback's byte counter.  Any change since last
                             * tick — including silently-consumed keepalive
                             * replies — proves the link is alive. */
                            if (s->ssh) {
                                uint64_t curr = s->ssh->bytes_read_total;
                                if (curr != s->prev_bytes_read) {
                                    s->last_socket_data_tick = now_tick;
                                    s->prev_bytes_read = curr;
                                }
                            }

                            /* Unanswered input (src/core/input_stall.h): a keystroke
                             * written with no byte back -- echo, output or a
                             * keepalive reply -- warns after INPUT_STALL_WARN_MS
                             * and closes the session after INPUT_STALL_TIMEOUT_MS.
                             * Once armed for 1.5 s the keepalive runs at 2 s so the
                             * server answers within a round trip. */
                            if (poll_rc != -2 && s->io.ctx && s->ssh) {
                                const unsigned long now_ul = (unsigned long)now_tick;
                                const unsigned long silent_ms =
                                    input_stall_silent_ms(&s->input_stall, now_ul);
                                /* Queued output is the write-stall warning's case: no
                                 * input timeout while the server is not accepting bytes. */
                                unsigned long q_stalled = 0;
                                const int out_queued = (s->io.queued &&
                                    s->io.queued(s->io.ctx, now_ul, &q_stalled) > 0) ? 1 : 0;
                                const InputStallEvent iev = input_stall_step(
                                    &s->input_stall, now_ul, s->ssh->bytes_read_total, out_queued);
                                const int tidx_in = (iev != INPUT_STALL_NONE || s->input_stall.shown)
                                                  ? tabs_find(g_hwndTabs, s) : -1;
                                if (iev == INPUT_STALL_BEGIN) {
                                    DLOG(DLOG_SSH, DLOG_WARN, s->log_id, "ssh.input_stall.begin",
                                         "silent_ms=%lu", silent_ms);
                                } else if (iev == INPUT_STALL_END) {
                                    DLOG(DLOG_SSH, DLOG_WARN, s->log_id, "ssh.input_stall.end",
                                         "silent_ms=%lu", silent_ms);
                                } else if (iev == INPUT_STALL_CLEAR) {
                                    DLOG(DLOG_SSH, DLOG_DEBUG, s->log_id, "ssh.input_stall.clear",
                                         "silent_ms=%lu", silent_ms);
                                }
                                if (iev == INPUT_STALL_TIMEOUT) {
                                    s->term->full_redraw_needed = true;
                                    paste_connection_lost(s);
                                    DLOG(DLOG_SSH, DLOG_WARN, s->log_id, "ssh.timeout.input",
                                         "silent_ms=%lu", silent_ms);
                                    term_say(s->term,
                                                 "\r\n[Connection timed out]\r\n", 26);
                                    ai_panel_detach(s);
                                    session_close_io(s);   /* also clears the tab's warning */
                                    if (tidx_in >= 0)
                                        tabs_set_status(g_hwndTabs, tidx_in, TAB_DISCONNECTED);
                                    if (s == g_active_session) hide_ai_panel(hwnd);
                                } else {
                                    if (tidx_in >= 0) {
                                        /* After the step: a gap restart moves the start, and 0
                                         * would turn the dot off while the warning is shown. */
                                        const unsigned long shown_ms =
                                            input_stall_silent_ms(&s->input_stall, now_ul);
                                        if (s->input_stall.shown)
                                            tabs_set_unanswered(g_hwndTabs, tidx_in,
                                                                shown_ms ? shown_ms : 1UL);
                                        else if (iev == INPUT_STALL_END)
                                            tabs_set_unanswered(g_hwndTabs, tidx_in, 0);
                                    }
                                    const int want_ka = input_stall_keepalive_s(
                                        &s->input_stall, now_ul, SSH_KEEPALIVE_IDLE_S);
                                    if (want_ka != s->ka_applied_s) {
                                        ssh_session_set_keepalive(s->ssh, want_ka);
                                        s->ka_applied_s = want_ka;
                                    }
                                }
                            }

                            /* Drive libssh2 keepalive ~once per second.  The
                             * library handles the 30s send cadence internally;
                             * we just need to give it CPU time. */
                            if (now_tick - s->last_keepalive_tick >= 1000u) {
                                int next_secs = 0;
                                /* Called even while a packet is half sent: libssh2 then
                                 * returns EAGAIN for a different packet and leaves the
                                 * pending one alone, and a pending keepalive can only be
                                 * finished by this call, so skipping it could wedge the
                                 * outbound side (libssh2 1.11 transport.c send_existing). */
                                if (s->ssh && s->ssh->session)
                                    libssh2_keepalive_send(s->ssh->session,
                                                           &next_secs);
                                s->last_keepalive_tick = now_tick;
                            }

                            /* Network-failure rail: no socket bytes at all
                             * (not even keepalive replies) for the threshold. */
                            if (poll_rc != -2 && s->io.ctx &&
                                ssh_network_should_timeout(now_tick,
                                                           s->last_socket_data_tick,
                                                           NETWORK_FAILURE_TIMEOUT_MS)) {
                                s->term->full_redraw_needed = true;
                                paste_connection_lost(s);
                                DLOG(DLOG_SSH, DLOG_WARN, s->log_id, "ssh.timeout.network",
                                     "silent_ms=%lu", (unsigned long)(now_tick - s->last_socket_data_tick));
                                term_say(s->term,
                                             "\r\n[Connection timed out]\r\n", 26);
                                ai_panel_detach(s);
                                session_close_io(s);
                                int tidx_net = tabs_find(g_hwndTabs, s);
                                if (tidx_net >= 0)
                                    tabs_set_status(g_hwndTabs, tidx_net, TAB_DISCONNECTED);
                                if (s == g_active_session) hide_ai_panel(hwnd);
                            }

                            /* User-idle rail: configurable, 0 = disabled. */
                            if (poll_rc != -2 && s->io.ctx &&
                                ssh_idle_should_timeout(
                                    now_tick,
                                    s->last_user_input_tick,
                                    g_config->settings.ssh_user_idle_timeout_mins)) {
                                char banner[64];
                                int n = snprintf(banner, sizeof(banner),
                                                 "\r\n[Disconnected after %d min idle]\r\n",
                                                 g_config->settings.ssh_user_idle_timeout_mins);
                                if (n < 0) n = 0;
                                if (n > (int)sizeof(banner)) n = (int)sizeof(banner) - 1;
                                s->term->full_redraw_needed = true;
                                paste_connection_lost(s);
                                DLOG(DLOG_SSH, DLOG_INFO, s->log_id, "ssh.timeout.idle", "mins=%d",
                                     g_config->settings.ssh_user_idle_timeout_mins);
                                term_say(s->term, banner, (size_t)n);
                                ai_panel_detach(s);
                                session_close_io(s);
                                int tidx_idle = tabs_find(g_hwndTabs, s);
                                if (tidx_idle >= 0)
                                    tabs_set_status(g_hwndTabs, tidx_idle, TAB_DISCONNECTED);
                                if (s == g_active_session) hide_ai_panel(hwnd);
                            }
                        }

                        if (poll_rc == -1 && s->io.kind == SESSION_SSH && s->io.ctx) {
                            /* A dead channel or a transport error: the link is
                             * gone, so say so now rather than leaving the tab
                             * connected until the network rail times out. */
                            s->term->full_redraw_needed = true;
                            paste_connection_lost(s);
                            DLOG(DLOG_SSH, DLOG_WARN, s->log_id, "ssh.connection_lost",
                                 "kind=%s", session_kind_name(s->io.kind));
                            term_say(s->term, "\r\n[Connection lost]\r\n", 21);
                            ai_panel_detach(s);
                            session_close_io(s);
                            int tidx_lost = tabs_find(g_hwndTabs, s);
                            if (tidx_lost >= 0)
                                tabs_set_status(g_hwndTabs, tidx_lost, TAB_DISCONNECTED);
                            if (s == g_active_session)
                                hide_ai_panel(hwnd);
                        }

                        if (poll_rc == -2) {
                            /* EOF — the final data chunk (e.g. alt-screen-exit
                             * sequence) was already fed to term_process by
                             * the transport poll, so force a full display-buffer
                             * invalidation before handling the disconnect. */
                            s->term->full_redraw_needed = true;
                            paste_connection_lost(s);
                            DLOG(s->io.kind == SESSION_LOCAL ? DLOG_SHELL : DLOG_SSH, DLOG_INFO,
                                 s->log_id, "session.eof", "kind=%s",
                                 session_kind_name(s->io.kind));
                            if (s->io.kind == SESSION_TELNET) {
                                char line[304];
                                line[0] = '\r'; line[1] = '\n';
                                size_t n = tn_status_line(TN_LINE_CLOSED,
                                    s->conn_profile.host, s->conn_profile.port,
                                    line + 2, sizeof(line) - 4);
                                line[n + 2] = '\r'; line[n + 3] = '\n';
                                term_say(s->term, line, n + 4);
                            } else {
                                term_say(s->term, "\r\n[Connection Closed]\r\n", 23);
                            }
                            ai_panel_detach(s);
                            session_close_io(s);
                            int tidx = tabs_find(g_hwndTabs, s);
                            if (tidx >= 0)
                                tabs_set_status(g_hwndTabs, tidx, TAB_DISCONNECTED);
                            /* Auto-hide AI panel when the active session disconnects */
                            if (s == g_active_session)
                                hide_ai_panel(hwnd);
                        }
                        /* render.stuck_dirty for a session nothing paints: the
                         * paint-path counter (renderer_draw) only ever sees the
                         * active tab, so a background tab whose dirty row keeps
                         * this poll invalidating (2026-10-14) is counted here,
                         * per session. Output arriving (poll_rc > 0) is ordinary
                         * and resets the streak; only a dirty tab with nothing
                         * arriving counts. One line per episode, at Info: nothing paints a
                         * background tab, so its rows stay dirty until it is
                         * activated, and a WARN here would create an errors file
                         * for anyone with two tabs even with debugging off. */
                        {
                            const int bg_dirty = term_dirty_row_flags(s->term, NULL, 0);
                            int stuck_ticks = 0;
                            if (render_stuck_poll(&s->poll_stuck, s->log_id, bg_dirty,
                                                  s == g_active_session ? 1 : 0,
                                                  poll_rc > 0 ? 1 : 0, &stuck_ticks))
                                DLOG(DLOG_RENDER, DLOG_INFO, s->log_id, "render.stuck_dirty",
                                     "src=poll rows=%d ticks=%d active=0", bg_dirty, stuck_ticks);
                        }
                        /* The stall warning: queued bytes the server has not
                         * accepted for WRITE_STALL_MS put a warning dot and a
                         * tooltip line on the tab; it clears when the queue
                         * moves or empties. */
                        if (s->io.ctx && s->io.queued) {
                            unsigned long stalled = 0;
                            const size_t queued = s->io.queued(s->io.ctx,
                                                               (unsigned long)GetTickCount(),
                                                               &stalled);
                            const WriteStallEvent ev = write_stall_step(&s->wstall, queued, stalled);
                            const int tidx_st = (ev != WRITE_STALL_NONE || s->wstall.shown)
                                              ? tabs_find(g_hwndTabs, s) : -1;
                            if (ev == WRITE_STALL_BEGIN)
                                DLOG(DLOG_SSH, DLOG_INFO, s->log_id, "session.write_stalled",
                                     "queued=%llu", (unsigned long long)queued);
                            else if (ev == WRITE_STALL_END)
                                DLOG(DLOG_SSH, DLOG_INFO, s->log_id, "session.write_resumed",
                                     "queued=%llu stalled_ms=%lu",
                                     (unsigned long long)queued, s->wstall.episode_ms);
                            if (tidx_st >= 0) {
                                if (s->wstall.shown)
                                    tabs_set_stalled(g_hwndTabs, tidx_st, queued);
                                else if (ev == WRITE_STALL_END)
                                    tabs_set_stalled(g_hwndTabs, tidx_st, 0);
                            }
                        }
                        /* Only the active session's terminal is painted, so
                         * only it may ask for a paint (paint_poll_decide()):
                         * a background tab's rows stay dirty until it is
                         * activated, and on_tab_select() redraws it in full
                         * then. The cooldown runs on this session's own tick,
                         * so another session's paints cannot delay it. */
                        {
                            const DWORD now = GetTickCount();
                            const bool is_active = (s == g_active_session);
                            const bool critical = is_active &&
                                                  s->term->full_redraw_needed;
                            const unsigned long since =
                                (unsigned long)(DWORD)(now - s->last_poll_paint_tick);
                            const PaintPollAction act = paint_poll_decide(
                                is_active ? 1 : 0, poll_rc > 0 ? 1 : 0,
                                term_has_dirty_rows_in_view(s->term) ? 1 : 0,
                                critical ? 1 : 0, since, PAINT_COOLDOWN_MS);
                            if (is_active) {
                                int storm_n = 0;
                                if (render_storm_poll(&s->poll_storm, act, poll_rc > 0 ? 1 : 0,
                                                      &storm_n))
                                    DLOG(DLOG_RENDER, DLOG_INFO, s->log_id, "render.poll_storm",
                                         "rows=%d offset=%d",
                                         term_dirty_row_flags(s->term, NULL, 0),
                                         s->term->scrollback_offset);
                            }
                            if (act == PAINT_POLL_INVALIDATE) {
                                /* Only reaches dirty rows, which are painted anyway;
                                 * a full redraw goes through full_redraw_needed. */
                                if (poll_rc > 0 || critical)
                                    dispbuf_invalidate(&g_renderer.dispbuf);
                                DLOG(DLOG_RENDER, DLOG_TRACE, s->log_id, "poll.invalidate",
                                     "poll_rc=%d dirty_rows=%d critical=%d since_paint_ms=%lu",
                                     poll_rc, term_dirty_row_flags(s->term, NULL, 0),
                                     critical ? 1 : 0, since);
                                invalidate_terminal_why(hwnd, "poll");
                                s->last_poll_paint_tick = now;
                            } else if (act == PAINT_POLL_COOLDOWN_SKIP) {
                                /* The v1.2.34 diagnosis had to infer this one: a poll
                                 * tick that wanted a paint but fell inside the cooldown. */
                                g_cooldown_skips++;
                                DLOG(DLOG_RENDER, DLOG_TRACE, s->log_id, "poll.cooldown_skip",
                                     "poll_rc=%d dirty_rows=%d critical=0 since_paint_ms=%lu",
                                     poll_rc, term_dirty_row_flags(s->term, NULL, 0),
                                     since);
                            }
                        }
                    }
                    s = s->next;
                }
                /* Outside the per-session io.ctx/CONN_IDLE gate above. */
                selection_tick(hwnd);
                window_caption_tick(hwnd);
            } else if (wParam == 2) {
                /* 500ms animation: append dots to each connecting session */
                BOOL needs_repaint = FALSE;
                Session *s = g_session_list;
                while (s) {
                    if (s->conn_state == CONN_CONNECTING) {
                        ULONGLONG now_ms = GetTickCount64();
                        unsigned long elapsed =
                            (unsigned long)(now_ms - s->conn_start_ms);
                        int expected = connect_anim_dots(elapsed, 500, 20);
                        for (int i = s->conn_dots; i < expected; i++) {
                            term_process(s->term, ".", 1);
                        }
                        if (expected > s->conn_dots) {
                            s->conn_dots = expected;
                            needs_repaint = TRUE;
                        }
                    }
                    s = s->next;
                }
                if (needs_repaint) invalidate_terminal_why(hwnd, "connect_anim");

                /* Blink phase: flips on every tick of this 500 ms timer;
                 * steady when the system's animation effects are off. Only
                 * rows holding a blink cell are repainted. */
                {
                    static unsigned long long s_blink_ticks;
                    const int vis = blink_text_visible(s_blink_ticks++,
                                                       ns_reduced_motion());
                    if (g_renderer.blink_hidden == (vis != 0)) {
                        g_renderer.blink_hidden = !vis;
                        if (g_active_session && g_active_session->term &&
                            term_mark_blink_rows_dirty(g_active_session->term) > 0)
                            invalidate_terminal_why(hwnd, "blink");
                    }
                }
            } else if (wParam == IDT_RCLICK_PASTE) {
                KillTimer(hwnd, IDT_RCLICK_PASTE);
                /* The hold counts only if the button is still down and the
                 * tab it began in is still the active one. */
                void *held_in = g_rclick_session;
                g_rclick_session = NULL;
                if (rclick_paste_fire(&g_rclick) &&
                    rclick_paste_should_fire(&g_rclick, rclick_reporting_now()) &&
                    rclick_button_still_down() &&
                    rclick_cursor_over_terminal(hwnd) &&
                    held_in && held_in == (void *)g_active_session)
                    do_paste(hwnd);
            } else if (wParam == IDT_ISSUE_TITLE) {
                KillTimer(hwnd, IDT_ISSUE_TITLE);
                g_issue_flash = false;
                window_caption_refresh(hwnd, true);
            } else if (wParam == VOICE_TIMER_ID) {
                voice_on_timer();
            } else if (wParam == VOICE_CONV_TIMER_ID) {
                voice_on_conv_timer();
            } else if (wParam >= VOICE_AIS_TIMER_BASE && wParam < VOICE_AIS_TIMER_BASE + VOICE_AIS_TIMER_COUNT) {
                voice_on_ais_timer(wParam);
            } else if (wParam == PASTE_TIMER_ID) {
                paste_timer_tick();
            } else if (wParam == ANIM_TIMER_ID) {
                unsigned long now = (unsigned long)GetTickCount();
                int active = ns_anim_list_step(&g_anim_list, now,
                                                g_reduced_motion);
                int slid = 0;

                NsAnimStep step;
                if (ns_anim_list_get(&g_anim_list, ANIM_ID_AI_DOCK, now,
                                      g_reduced_motion, &step)) {
                    g_ai_panel_width = g_ai_anim_from
                        + (int)((g_ai_target_width - g_ai_anim_from) * step.t);
                } else {
                    /* No longer tracked: the slide just finished (or was
                     * never running) -- snap to the exact target. */
                    g_ai_panel_width = g_ai_target_width;
                    slid = 1;
                    /* Hide the window after close animation finishes */
                    /* g_ai_docked: a docked close followed by an undock
                     * mid-slide leaves this tick pending, and it must not
                     * release focus from or hide the new floating panel. */
                    if (g_ai_docked && g_ai_target_width == 0
                        && g_hwndAiChat && IsWindow(g_hwndAiChat)) {
                        ai_panel_release_focus(hwnd, "hide_end");
                        ShowWindow(g_hwndAiChat, SW_HIDE);
                    }
                }
                if (active == 0)
                    KillTimer(hwnd, ANIM_TIMER_ID);
                relayout_main(hwnd);
                if (slid && g_ai_caret_due) {
                    g_ai_caret_due = 0;
                    ai_chat_show_caret(g_hwndAiChat);
                }
            }
            return 0;

        case WM_SHOW_SESSION_MANAGER:
            on_tab_new();
            return 0;

        case WM_APP_MAIN_CHORD:
            /* A chord the AI panel forwarded: its action only, never the
             * key path (no one-shot, no terminal-input mark, no encoder).
             * Ignored while a modal has this window disabled. */
            if (IsWindowEnabled(hwnd))
                main_chord_run(hwnd, (MainChord)wParam, lParam != 0);
            return 0;

        case WM_OPEN_DEMO_SETTINGS:
            settings_dlg_show_demo_debug(hwnd, g_config);
            return 0;

        case WM_OPEN_DEMO_SETTINGS_VOICE:
            settings_dlg_show_demo_page(hwnd, g_config, SETTINGS_PAGE_VOICE);
            return 0;

        case WM_OPEN_DEMO_SHORTCUTS:
            show_shortcuts(hwnd);
            return 0;

        case WM_OPEN_DEMO_NOTICE:
            show_demo_notice(hwnd, (int)wParam);
            return 0;

        case WM_NOTICE_LATER: {
            char *text = (char *)lParam;
            /* Under an open dialog the notice belongs to the dialog, or it
             * would open behind it. */
            HWND over = IsWindowEnabled(hwnd) ? hwnd : GetLastActivePopup(hwnd);
            (void)notice_dlg_msg(over, (NoticeMsgId)wParam, text, g_theme);
            free(text);
            return 0;
        }

        case WM_TELNET_PASSWORD: {
            Session *s = g_session_list;
            while (s && s != (Session *)wParam) s = s->next;
            if (!s || s->io.kind != SESSION_TELNET || !s->io.ctx ||
                telnet_io_serial(s->io.ctx) != (unsigned)lParam)
                return 0;
            char detail[300];
            if (s->conn_profile.name[0])
                snprintf(detail, sizeof(detail), "%s \xE2\x80\x94 %s",
                         s->conn_profile.name, s->conn_profile.host);
            else
                snprintf(detail, sizeof(detail), "%s", s->conn_profile.host);
            /* Offer "save" only when a saved profile still matches at this moment. */
            const int can_save = g_config &&
                config_find_profile_match(g_config, &s->conn_profile) != NULL;
            PwPromptOpts po = { "Password", "Enter password:", g_theme, detail, can_save, NULL, 0 };
            char buf[256];
            int save = 0;
            buf[0] = '\0';
            int ok = pw_prompt_show(hwnd, &po, buf, (int)sizeof(buf), &save);
            /* The box pumped messages: the tab may have closed or reconnected. */
            s = g_session_list;
            while (s && s != (Session *)wParam) s = s->next;
            if (s && s->io.kind == SESSION_TELNET && s->io.ctx &&
                telnet_io_serial(s->io.ctx) == (unsigned)lParam) {
                const int sent = telnet_io_answer_password(s->io.ctx, s->term,
                                                           ok ? buf : NULL);
                if (sent && save)
                    save_prompted_password(&s->conn_profile, buf);
            }
            secure_zero(buf, sizeof(buf));
            return 0;
        }

        case WM_VOICE_AUDIO:
            voice_on_audio_msg(wParam, lParam);
            return 0;

        case WM_VOICE_STT:
            voice_on_stt(lParam);
            return 0;

        case WM_VOICE_LIVE:
            voice_on_live(lParam);
            return 0;

        case WM_VOICE_CHAT:
            voice_on_chat_changed_msg();
            return 0;

        case WM_VOICE_TTS:
            voice_on_tts(lParam);
            return 0;

        case WM_VOICE_AIS:
            voice_on_ais(lParam);
            return 0;

        case WM_VOICE_TURN_IDLE:
            voice_on_turn_idle();
            return 0;

        case WM_VOICE_CARD:
            voice_on_card(wParam);
            return 0;

        case WM_VOICE_NOTICE:
            voice_on_notice();
            return 0;

        case WM_VOICE_ACTIVATION:
            voice_on_activation();
            return 0;

        case WM_WTSSESSION_CHANGE:
            voice_on_session_change(wParam);
            break;   /* on to DefWindowProc */

        case WM_SELF_REPORT:
            /* Hidden --self-report=<path> (spec section 6): the record is
             * complete once WM_STARTUP_CONNECT has run. A failed write is
             * reported through the exit code of the run. */
            /* The control: with the gate on, open and close one WinHTTP
             * session (no request), so the delay-load hook has to fire. */
            if (ai_gate_on()) {
                HINTERNET h = ns_winhttp_open(NULL);
                if (h) WinHttpCloseHandle(h);
            }
            /* The audio thread notes mmdevapi.dll as it starts: wait for it
             * (bounded) so the record is complete. Nothing waits with voice off. */
            if (voice_gate_on())
                (void)voice_audio_wait_ready(5000);
            /* --self-report-sapi: the one constructor creates an SpVoice and
             * holds it while the report is written, so sapi.dll is requested
             * and mapped. Voice off: nothing is created (hold returns 0). A
             * report that carries `sapi-control: unavailable` tells check.sh
             * Wine could not create the object. */
            int sapi_state = -1;   /* -1 not asked, 0 unavailable, 1 held */
            if (g_self_report_sapi && voice_gate_on())
                sapi_state = voice_tts_selftest_hold();
            if (!ns_self_report_write(g_self_report_path, sapi_state))
                g_self_report_failed = 1;
            if (sapi_state == 1) voice_tts_selftest_release();
            PostMessage(hwnd, WM_CLOSE, 0, 0);
            return 0;

        case WM_STARTUP_CONNECT: {
            if (g_startup_action == CLI_UI_DEMO) {
                notice_queue_init(&g_launch_notices);
            } else if (g_launch_notices.count > 0) {
                /* Warnings first (the queue is in show order), one at a
                 * time. An action result opens Settings only after every
                 * notice has been shown and closed. */
                int open_settings = 0, open_page = -1;
                NoticeQueue q = g_launch_notices;
                notice_queue_init(&g_launch_notices);
                for (int ni = 0; ni < q.count; ni++) {
                    if (!IsWindow(hwnd)) break;
                    if (notice_dlg_show(hwnd, &q.n[ni], g_theme) &&
                        !open_settings) {
                        open_settings = 1;
                        open_page = q.n[ni].action_page;
                    }
                }
                /* A WM_CLOSE posted while a notice's loop ran has destroyed
                 * the window (and freed g_config): touch nothing more. */
                if (!IsWindow(hwnd)) return 0;
                if (open_settings) {
                    /* Called directly, so Settings closes before startup
                     * goes on (auto-connect, Session Manager). */
                    on_settings_clicked_page(open_page > 0 ? open_page : -1);
                    if (!IsWindow(hwnd)) return 0;
                }
            }
            if (g_self_report_path[0])
                PostMessage(hwnd, WM_SELF_REPORT, 0, 0);
            if (g_startup_action == CLI_UI_DEMO) {
                create_demo_session(hwnd);
                return 0;
            }
            if (g_startup_action == CLI_CONNECT_LOCAL) {
                /* --local starts from a transient profile and never looks a
                 * name up, so a saved profile called "Local shell" that
                 * points at a host cannot hijack the flag (spec section 5).
                 * Nothing is saved: this profile exists for one session. */
                Profile local_pr;
                memset(&local_pr, 0, sizeof(local_pr));
                (void)snprintf(local_pr.name, sizeof(local_pr.name), "%s",
                               "Local shell");
                (void)snprintf(local_pr.kind, sizeof(local_pr.kind), "%s",
                               "local");
                (void)snprintf(local_pr.platform, sizeof(local_pr.platform),
                               "%s", "auto");
                local_pr.port = 22;
                local_pr.auth_type = AUTH_PASSWORD;
                on_session_connect(&local_pr);
                return 0;
            }
            const Profile *pr = NULL;
            const char *wanted = NULL;
            if (g_startup_action == CLI_CONNECT_NAME) {
                wanted = g_startup_arg;
                pr = config_find_profile_by_name(g_config, wanted);
            } else if (g_startup_action == CLI_CONNECT_HOST) {
                wanted = g_startup_arg;
                pr = config_find_profile_by_host(g_config, wanted);
            } else if (g_startup_action == CLI_RUN
                       && g_config->settings.auto_connect
                       && g_config->settings.auto_connect_session[0] != '\0') {
                /* Settings dropdown shows host for unnamed sessions, so the
                 * stored string may be either: name first, then host. */
                wanted = g_config->settings.auto_connect_session;
                pr = config_find_profile_by_name(g_config, wanted);
                if (!pr) pr = config_find_profile_by_host(g_config, wanted);
            } else {
                /* Nothing to auto-connect. Open the Session Manager if the
                 * user asked for that at startup — but not for -nc
                 * (CLI_RUN_NO_CONNECT), which explicitly suppresses it. */
                if (g_startup_action == CLI_RUN
                    && g_config->settings.open_session_manager_at_start) {
                    PostMessage(hwnd, WM_SHOW_SESSION_MANAGER, 0, 0);
                }
                return 0;
            }
            if (pr) {
                on_session_connect(pr);
            } else {
                (void)notice_dlg_msg(hwnd, NOTICE_MSG_SESSION_NOT_FOUND,
                                     wanted, g_theme);
                PostMessage(hwnd, WM_SHOW_SESSION_MANAGER, 0, 0);
            }
            return 0;
        }

        case WM_CONN_PROMPT: {
            /* Posted by connection_thread (a worker) to have the UI thread
             * show the host-key or passphrase dialog it is blocked on --
             * see the ConnUiRequest comment above ConnJob and conn_ui_ask().
             * wParam packs the job id and the slot generation this request
             * was published under (CONN_PROMPT_WPARAM()); lParam is a
             * ConnUiRequest* that is only safe to dereference for as long
             * as this job's slot still holds it *on that generation*
             * (src/core/conn_prompt.h -- the generation is what tells a
             * stale message for an address-reused request apart from a
             * live one) -- so this handler never trusts it (or the
             * ConnJob it belongs to) without checking first, and checks
             * *again* after showing the dialog: that call pumps this
             * thread's whole message queue, and a nested WM_CLOSE/
             * WM_DESTROY (the window closing, Task Manager "End task") can
             * run free_session() for this very job in the middle of it,
             * which cancels and may drop the job's last reference --
             * freeing it -- before this handler gets control back. Holding
             * onto the ConnJob* or reading req's fields across that gap
             * would be a use-after-free.
             *
             * Known UX gap, not a correctness one: if job B's prompt gets
             * dispatched nested inside job A's still-open passphrase
             * dialog (see the section comment above), B's dialog closing
             * re-enables the main window (was_disabled inside
             * pw_prompt_show() only tracks *that* call's own disable,
             * not any outer one) while A's is still on screen. This
             * handler holds no pointers across that gap either way, and
             * on_tab_close() refuses to close a tab that is still
             * CONN_CONNECTING, so the prematurely-enabled window cannot be
             * used to tear down a job whose prompt is up -- just a window
             * that looks more interactive than it safely is for a moment. */
            unsigned job_id = CONN_PROMPT_WPARAM_JOB_ID(wParam);
            unsigned seq    = CONN_PROMPT_WPARAM_SEQ(wParam);
            ConnUiRequest *req = (ConnUiRequest *)lParam;

            Session *s = g_session_list;
            while (s && !(s->conn_job && s->conn_job->id == job_id))
                s = s->next;
            if (!s || !conn_prompt_slot_holds(&s->conn_job->pending_req, req, seq))
                return 0;   /* already claimed by a cancellation, or stale */

            int ans = 0;
            char passbuf[256];
            passbuf[0] = '\0';

            /* MessageBoxA manages its owner's enabled state itself;
             * pw_prompt_show() does the same for its own parent
             * (restoring only the state it found, not unconditionally --
             * see its own comment) -- neither needs an extra wrap here,
             * and an extra one here could only prematurely re-enable hwnd
             * out from under some other modal still on screen (Settings,
             * WM_CONN_DONE's error box, another tab's prompt). */
            int save = 0;
            if (req->kind == CONN_UI_HOSTKEY) {
                ans = MessageBoxA(hwnd, req->message, req->title, req->mb_flags);
            } else if (req->kind == CONN_UI_PASSWORD) {
                ans = pw_prompt_show(hwnd,
                    &(PwPromptOpts){ .title = "SSH Password",
                                     .label = "Enter password:",
                                     .theme = g_theme,
                                     .detail = req->message,
                                     .offer_save = (g_config &&
                                         config_find_profile_match(g_config, &s->conn_profile)) ? 1 : 0 },
                    passbuf, (int)sizeof(passbuf), &save);
            } else if (req->kind == CONN_UI_KBDINT) {
                /* kb_*, message and the caption buffer are read here, while
                 * the dialog is built; pw_prompt_show() keeps none of them
                 * once its modal loop runs (a nested free_session() may end
                 * the worker frame they point into). */
                char caption[160];
                if (req->kb_name && req->kb_name[0])
                    snprintf(caption, sizeof(caption), "SSH Authentication - %s", req->kb_name);
                else
                    snprintf(caption, sizeof(caption), "SSH Authentication");
                ans = pw_prompt_show(hwnd,
                    &(PwPromptOpts){ .title = caption,
                                     .label = req->kb_prompt,
                                     .theme = g_theme,
                                     .detail = req->message,
                                     .text = (req->kb_text && req->kb_text[0]) ? req->kb_text : NULL,
                                     .echo = req->kb_echo,
                                     .offer_save = (req->kb_offer_save && g_config &&
                                         config_find_profile_match(g_config, &s->conn_profile)) ? 1 : 0 },
                    passbuf, (int)sizeof(passbuf), &save);
            } else {
                ans = pw_prompt_show(hwnd,
                    &(PwPromptOpts){ .title = "SSH Key Passphrase",
                                     .label = "Enter key passphrase:",
                                     .theme = g_theme,
                                     .detail = NULL, .offer_save = 0 },
                    passbuf, (int)sizeof(passbuf), NULL);
            }

            /* Re-resolve from scratch -- do not reuse `s`/its conn_job from
             * above, per the comment at the top of this handler. */
            Session *s2 = g_session_list;
            while (s2 && !(s2->conn_job && s2->conn_job->id == job_id))
                s2 = s2->next;
            if (s2 && conn_prompt_slot_claim(&s2->conn_job->pending_req, req, seq)) {
                if (conn_ui_kind_has_secret(req->kind) && ans)
                    strncpy(req->passphrase, passbuf, sizeof(req->passphrase) - 1);
                if ((req->kind == CONN_UI_PASSWORD || req->kind == CONN_UI_KBDINT) && ans)
                    req->save = save;
                req->answer = ans;
                SetEvent(req->done_event);
            }
            /* Else: a cancellation already claimed and resolved it while
             * the dialog was up -- nothing left for us to do, and nothing
             * above was unsafe to reach (s2/its conn_job, not the stale
             * s/job from before the dialog). */
            secure_zero(passbuf, sizeof(passbuf));
            return 0;
        }

        case WM_CONN_DONE: {
            /* wParam is the job id. Resolve it against the live sessions:
             * if the tab was closed meanwhile, its job was orphaned and the
             * thread has already freed (or is freeing) it -- nothing to do. */
            Session *s = g_session_list;
            while (s && !(s->conn_job && s->conn_job->id == (unsigned)wParam))
                s = s->next;
            (void)lParam;
            if (!s) return 0;

            /* The thread posted this as its last act on the job: take the
             * results, then drop the session's reference. */
            ConnJob *job = s->conn_job;
            s->conn_job = NULL;
            int conn_result  = job->result;
            char conn_error[512];
            memcpy(conn_error, job->error, sizeof(conn_error));
            memcpy(s->conn_error, job->error, sizeof(s->conn_error));
            const int is_tn = job->is_telnet;
            TnConnOutcome tn_outcome = job->tn_outcome;
            SOCKET tn_sock = INVALID_SOCKET;
            if (is_tn && conn_result == 0) {
                tn_sock = job->tn_sock;           /* ours now; the job must not close it */
                job->tn_sock = INVALID_SOCKET;
            }
            if (!is_tn && conn_result == 0) {
                s->ssh     = job->ssh;
                s->channel = job->channel;
                job->ssh     = NULL;
                job->channel = NULL;
                /* The server's banner decides the anchor, before the
                 * transport is published and the grid is synced. */
                {
                    const TopAnchorMode anchor_mode =
                        top_anchor_mode_from_name(s->conn_profile.top_anchor);
                    const char *anchor_banner = ssh_session_banner(s->ssh);
                    s->term->anchor = session_anchor_for(PROFILE_KIND_SSH, anchor_mode,
                                                         anchor_banner);
                    char banner_log[SSH_BANNER_LOG_MAX + 1];
                    /* The server's banner is content: only with the
                     * "Include terminal content" option. */
                    if (dlog_content_enabled())
                        ssh_banner_for_log(anchor_banner, banner_log, sizeof(banner_log));
                    else
                        snprintf(banner_log, sizeof(banner_log), "-");
                    DLOG(DLOG_SSH, DLOG_INFO, s->log_id, "ssh.anchor",
                         "mode=%s windows=%s banner=%s anchor=%s",
                         top_anchor_mode_name(anchor_mode),
                         ssh_banner_is_windows(anchor_banner) ? "yes" : "no",
                         banner_log,
                         s->term->anchor == TERM_ANCHOR_TOP ? "top" : "bottom");
                }
                /* H-3: the session's copy of the password is not needed
                 * until a reconnect, which re-reads it from the config. */
                SecureZeroMemory(s->conn_profile.password,
                                 sizeof(s->conn_profile.password));
            }
            if (conn_result == 0 && job->save_requested) {
                save_prompted_password(&s->conn_profile, job->save_password);
                secure_zero(job->save_password, sizeof(job->save_password));
                job->save_requested = 0;
            }
            conn_job_release(job);   /* a failed attempt's SSH session goes with it */

            s->conn_state = CONN_IDLE;
            DWORD tick_now = GetTickCount();
            s->last_socket_data_tick = tick_now;
            s->last_keepalive_tick   = tick_now;
            s->last_user_input_tick  = tick_now;
            s->prev_bytes_read       = (s->ssh ? s->ssh->bytes_read_total : 0);

            if (is_tn && conn_result == 0) {
                /* The engine copies the credentials; the session's own copy
                 * of the password goes right after (a reconnect re-reads it
                 * from the config, never from the password box). */
                TnSessionOpts opts;
                opts.username = s->conn_profile.username;
                opts.password = s->conn_profile.password;
                opts.cols     = (s->term && s->term->cols > 0) ? s->term->cols : 80;
                opts.rows     = (s->term && s->term->rows > 0) ? s->term->rows : 24;
                opts.log_id   = s->log_id;
                opts.now_ms   = GetTickCount();
                SessionIo tio = session_io_telnet(tn_sock, &opts);   /* owns tn_sock now */
                SecureZeroMemory(s->conn_profile.password,
                                 sizeof(s->conn_profile.password));
                if (!tio.ctx) {
                    conn_result = 1;
                    tn_outcome  = TN_CONN_OTHER;
                } else {
                    tio.last_input_tick = &s->last_term_input_tick;
                    s->io = tio;
                    prt_init(&s->resize_thr);
                    session_input_stall_reset(s);
                }
            }

            int tidx = tabs_find(g_hwndTabs, s);
            if (conn_result != 0 && is_tn) {
                /* Reported in the tab only: no message box. */
                char line[304];
                line[0] = '\r'; line[1] = '\n';
                size_t n = tn_status_line(tn_line_for_outcome(tn_outcome),
                                          s->conn_profile.host, s->conn_profile.port,
                                          line + 2, sizeof(line) - 4);
                line[n + 2] = '\r'; line[n + 3] = '\n';
                term_say(s->term, line, n + 4);
                if (tidx >= 0)
                    tabs_set_status(g_hwndTabs, tidx, TAB_DISCONNECTED);
            } else if (conn_result != 0) {
                char errmsg[600];
                snprintf(errmsg, sizeof(errmsg), "\r\n%s\r\n", conn_error);
                term_say(s->term, errmsg, strlen(errmsg));
                if (conn_result != 4)   /* 4 = the user cancelled the password box */
                    (void)notice_dlg_msg(hwnd, NOTICE_MSG_CONNECTION_ERROR,
                                         conn_error, g_theme);
                if (tidx >= 0)
                    tabs_set_status(g_hwndTabs, tidx, TAB_DISCONNECTED);
            } else {
                /* Publish the transport here, on the UI thread, so no other
                 * UI-thread reader (WM_SIZE, sync_session_grid) can see a
                 * half-copied SessionIo with ctx set and resize NULL. The
                 * channel and session were opened by the connection thread,
                 * which has posted this message and touches neither again.
                 * session_io_ssh() only has the channel/session handles,
                 * not this Session -- fill in the keystroke-tick pointer
                 * (SessionIo.last_input_tick, src/term/session_io.h) on the
                 * local copy first, so s->io is still published in one
                 * assignment. Points at last_term_input_tick, not
                 * last_user_input_tick: only a keystroke/paste actually
                 * written to this terminal may hold the dispatcher back. */
                if (is_tn) {
                    char line[304];
                    line[0] = '\r'; line[1] = '\n';
                    size_t n = tn_status_line(TN_LINE_CONNECTED, s->conn_profile.host,
                                              s->conn_profile.port, line + 2,
                                              sizeof(line) - 4);
                    line[n + 2] = '\r'; line[n + 3] = '\n';
                    term_say(s->term, line, n + 4);
                } else {
                    SessionIo io = session_io_ssh(s->ssh, s->channel);
                    io.last_input_tick = &s->last_term_input_tick;
                    s->io = io;
                    prt_init(&s->resize_thr);
                    session_input_stall_reset(s);
                    /* The grid may have changed while connecting: the pty was
                     * requested with the size snapshotted at connect start and
                     * resizes in between were skipped (no transport yet). Send
                     * the current size; ssh_pty_resize() sends nothing when it
                     * is the size the pty already has. */
                    session_send_resize(s, s->term->cols, s->term->rows);
                    term_say(s->term, "\r\nConnected.\r\n", 14);
                }
                /* Keep a log the user already started from the File menu
                 * while the tab was still connecting; only auto-open one
                 * (per the logging_enabled setting) if none is open. */
                if (!s->session_log)
                    s->session_log = open_session_log(s, s->conn_profile.name,
                                                      s->conn_profile.host);
                if (tidx >= 0) {
                    tabs_set_connect_info(g_hwndTabs, tidx,
                                         s->conn_profile.username,
                                         s->conn_profile.host,
                                         (unsigned long long)GetTickCount64());
                    tabs_set_status(g_hwndTabs, tidx, TAB_CONNECTED);
                    window_caption_refresh(hwnd, false);
                    /* Sync L indicator with actual logging state */
                    tabs_set_logging(g_hwndTabs, tidx,
                                     s->session_log ? 1 : 0);
                }

                /* Update AI chat channel — fixes commands failing when
                 * the AI window was opened before the session connected. */
                if (ai_chat_should_update_channel(
                        g_hwndAiChat != NULL,
                        NULL,  /* don't care about current chat channel */
                        s->io.ctx,
                        s == g_active_session)) {
                    ai_chat_set_session(g_hwndAiChat, s->term, session_io_ptr(s));
                    /* SSH: no shell name, so the prompt keeps its SSH text. */
                    ai_chat_set_shell_name(g_hwndAiChat, NULL);
                }

                /* Reopen AI panel that was closed before first session */
                if (g_ai_reopen_after_connect && s == g_active_session) {
                    g_ai_reopen_after_connect = 0;
                    on_ai_clicked();
                }
            }
            /* Sync PTY size to actual window dimensions — the window may have
             * been resized while the connection thread was running (auth can
             * take several seconds), and WM_SIZE skips the transport resize
             * while io.ctx is NULL. Without this, TUI apps like nano start with
             * the pre-connection window size and appear blank until the user
             * manually resizes. */
            if (conn_result == 0)
                sync_session_grid(hwnd, s);
            update_scrollbar(hwnd);
            force_full_terminal_repaint(hwnd, s ? s->term : NULL);
            return 0;
        }

        case WM_SIZING: {
            /* Snap the proposed window rect to whole character cells. */
            if (g_renderer.charWidth <= 0 || g_renderer.charHeight <= 0)
                break;

            RECT *wr = (RECT *)lParam;
            int nc_w, nc_h;
            get_nc_size(hwnd, &nc_w, &nc_h);
            /* Account for the custom scrollbar width and left margin */
            nc_w += CSB_WIDTH + g_left_margin;

            int client_w = (wr->right  - wr->left) - nc_w;
            int client_h = (wr->bottom - wr->top)  - nc_h;

            int snapped_w, snapped_h;
            snap_calc(client_w, client_h,
                      g_renderer.charWidth, g_renderer.charHeight,
                      nc_w, nc_h, g_tab_height,
                      NULL, NULL, &snapped_w, &snapped_h);

            int l = (int)wr->left, t = (int)wr->top,
                r = (int)wr->right, b = (int)wr->bottom;
            snap_adjust(&l, &t, &r, &b, snapped_w, snapped_h, (int)wParam);
            wr->left = l; wr->top = t; wr->right = r; wr->bottom = b;
            return TRUE;
        }

        case WM_EXITSIZEMOVE: {
            /* The drag is over: send any size the throttle still holds, then
             * let DefWindowProc finish the modal loop as before. A local
             * shell's waits for the poll tick: ConPTY may still be repainting
             * for the size before it (local_resize_term). */
            for (Session *fs = g_session_list; fs; fs = fs->next) {
                if (fs->io.ctx && fs->conn_state == CONN_IDLE && fs->io.kind != SESSION_LOCAL)
                    session_take_resize(hwnd, fs, 1);
            }
            break;
        }

        case WM_SIZE: {
            /* Minimise reports a 0x0 client. Fitting the grid to that
             * (1x1) and pushing it to the remote PTY made the shell redraw
             * its prompt one column wide while iconic; each wrapped
             * character scrolled the buffer and, via term_scroll()'s
             * smart-scroll anchor, moved a scrolled-back view up a line,
             * so the view came back a page higher after restore. Nothing
             * is visible while iconic, and SW_RESTORE delivers a proper
             * WM_SIZE, so leave layout, grid and PTY exactly as they are. */
            if (wParam == SIZE_MINIMIZED) {
                g_iconic = true;
                return 0;
            }
            if (g_iconic) {
                g_iconic = false;
                force_full_terminal_repaint(hwnd,
                    g_active_session ? g_active_session->term : NULL);
            }

            int width = LOWORD(lParam);
            int height = HIWORD(lParam);

            /* Docked AI panel — leave a splitter gap between terminal and panel */
            const int ai_w = docked_panel_width(width);
            if (g_ai_docked && g_hwndAiChat && IsWindowVisible(g_hwndAiChat)) {
                int splitter = AI_DOCK_SPLITTER_W;
                SetWindowPos(g_hwndAiChat, NULL,
                    width - ai_w + splitter, g_tab_height,
                    ai_w - splitter, height - g_tab_height,
                    SWP_NOZORDER | SWP_NOCOPYBITS);
            }

            if (g_hwndTabs) {
                SetWindowPos(g_hwndTabs, NULL, 0, 0, width, g_tab_height, SWP_NOZORDER);
            }

            /* Reposition custom scrollbar (left of AI panel if docked).
             * When docked, make the rightmost SPLITTER_PAD pixels of the
             * scrollbar fall through to the parent so the splitter is
             * grabbable from the scrollbar side. */
            if (g_hwndScrollbar) {
                SetWindowPos(g_hwndScrollbar, NULL,
                    width - ai_w - CSB_WIDTH, g_tab_height,
                    CSB_WIDTH, height - g_tab_height,
                    SWP_NOZORDER);
                csb_set_right_pad(g_hwndScrollbar,
                    g_ai_docked ? AI_DOCK_SPLITTER_PAD : 0);
            }

            int rows, cols;
            if (g_active_session && g_active_session->term &&
                ai_dock_terminal_grid(width, height, g_tab_height,
                                      ai_w, CSB_WIDTH, g_left_margin,
                                      g_renderer.charWidth, g_renderer.charHeight,
                                      &rows, &cols))
                session_fit_grid(g_active_session, cols, rows,
                                 g_size_why ? g_size_why : "size");
            /* Always repaint the full window on resize so gutter areas
             * (below/right of the character grid) get filled with the
             * background colour instead of showing GDI artifacts. */
            InvalidateRect(hwnd, NULL, FALSE);
            update_scrollbar(hwnd);
            /* What a child gained is white until it is painted, and the main
             * area's own paint can come first and be slow. Dragging an edge
             * paints only the tab strip here, which is cheap: a long chat in
             * the AI panel is not, and it catches up between the steps. */
            GUITHREADINFO gti;
            memset(&gti, 0, sizeof(gti));
            gti.cbSize = sizeof(gti);
            if (GetGUIThreadInfo(GetCurrentThreadId(), &gti) &&
                (gti.flags & GUI_INMOVESIZE)) {
                if (g_hwndTabs)
                    RedrawWindow(g_hwndTabs, NULL, NULL, RDW_UPDATENOW | RDW_ALLCHILDREN);
            } else if (!g_size_why) {
                /* Maximise, restore, full screen: one jump. The main area is
                 * filled first, for the children's paint can take a frame;
                 * the fill covers the text, so every row is drawn again. Not
                 * for the app's own relayouts (g_size_why): the panel's slide
                 * sends one a step, and the text would flicker. */
                HDC dc = GetDC(hwnd);
                if (dc) {
                    RECT all = { 0, 0, width, height };
                    HBRUSH bg = CreateSolidBrush(g_renderer.defaultBg);
                    FillRect(dc, &all, bg);
                    DeleteObject(bg);
                    ReleaseDC(hwnd, dc);
                }
                force_full_terminal_repaint(hwnd,
                    g_active_session ? g_active_session->term : NULL);
                ns_paint_children(hwnd);
            }
            return 0;
        }

        case WM_DPICHANGED: {
            int oldDpi = g_dpi;
            int newDpi = (int)HIWORD(wParam);
            g_dpi = newDpi;
            g_tab_height = ns_scale(TAB_HEIGHT_BASE, g_dpi);
            g_left_margin = ns_scale(TERM_LEFT_MARGIN, g_dpi);

            /* Rescale docked AI panel width proportionally */
            if (g_ai_panel_width > 0)
                g_ai_panel_width = MulDiv(g_ai_panel_width, newDpi, oldDpi);
            if (g_ai_last_width > 0)
                g_ai_last_width = MulDiv(g_ai_last_width, newDpi, oldDpi);

            /* The fonts are rebuilt before SetWindowPos so the synchronous
             * WM_SIZE it causes fits the grid with the new character size:
             * one resize for the move, not a transient one at the old size
             * first. No message is pumped in between. */
            renderer_free(&g_renderer);
            renderer_init(&g_renderer, g_config->settings.font,
                          g_config->settings.font_size, newDpi);
            apply_config_colors();
            themed_apply_title_bar(hwnd, g_theme);
            origin_tip_destroy();
            /* The grid may stay the same size, so the WM_SIZE below need not
             * mark any row dirty: repaint every row at the new DPI. */
            if (g_active_session && g_active_session->term)
                force_full_terminal_repaint(hwnd, g_active_session->term);

            /* DPI changed: the cache is keyed by (role, dpi, face), so the
             * slots for the new DPI are different slots, created on the
             * first ns_font() below. Nothing is flushed: an open dialog
             * (Settings, a notice) still holds old-DPI fonts, and deleting
             * them under it breaks its next paint. The old-DPI slots stay
             * until a font-setting change or exit flushes the cache (a
             * handful of handles at most: one set per DPI step visited). */
            g_hMenuFont = ns_font(FONT_BODY, g_dpi);
            tabs_set_font(g_hwndTabs, g_config->settings.font, newDpi);
            if (g_hwndAiChat && IsWindow(g_hwndAiChat))
                ai_chat_refresh_fonts(g_hwndAiChat);

            RECT *suggested = (RECT *)lParam;
            const char *saved_why = g_size_why;
            g_size_why = "dpi";
            SetWindowPos(hwnd, NULL,
                suggested->left, suggested->top,
                suggested->right - suggested->left,
                suggested->bottom - suggested->top,
                SWP_NOZORDER | SWP_NOACTIVATE);
            g_size_why = saved_why;

            /* Recalculate terminal grid via WM_SIZE */
            send_size_why(hwnd, "dpi");
            InvalidateRect(hwnd, NULL, TRUE);
            return 0;
        }

        case WM_SETTINGCHANGE:
            refresh_reduced_motion();
            /* Animation effects just went off while the text was hidden:
             * show it now rather than at the next blink tick. */
            if (ns_reduced_motion() && g_renderer.blink_hidden) {
                g_renderer.blink_hidden = false;
                if (g_active_session && g_active_session->term &&
                    term_mark_blink_rows_dirty(g_active_session->term) > 0)
                    invalidate_terminal_why(hwnd, "blink");
            }
            return 0;

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            g_last_wm_paint_tick = GetTickCount();

            /* Determine terminal area right edge (excludes docked AI panel) */
            RECT client;
            GetClientRect(hwnd, &client);
            const int ai_w = docked_panel_width(client.right);
            int term_right_edge = client.right - ai_w;

            if (g_active_session && g_active_session->term) {
                {
                    Terminal *pt = g_active_session->term;
                    DLOG(DLOG_RENDER, DLOG_TRACE, g_active_session->log_id, "paint",
                         "rect=%ld,%ld,%ld,%ld dirty_rows=%d full_redraw=%d alt=%d sb=%d",
                         (long)ps.rcPaint.left, (long)ps.rcPaint.top,
                         (long)ps.rcPaint.right, (long)ps.rcPaint.bottom,
                         term_dirty_row_flags(pt, NULL, 0), pt->full_redraw_needed ? 1 : 0,
                         pt->alt_screen_active ? 1 : 0, pt->scrollback_offset);
                }
                g_renderer.log_sid = g_active_session->log_id;
                renderer_draw(&g_renderer, hdc, g_active_session->term, g_left_margin, g_tab_height, &ps.rcPaint, &g_active_session->sel);
                DLOG(DLOG_RENDER, DLOG_DEBUG, g_active_session->log_id, "render.stats",
                     "rows_painted=%d rows_skipped=%d cooldown_skips=%u",
                     g_renderer.stat_rows_painted, g_renderer.stat_rows_skipped,
                     g_cooldown_skips);
                g_cooldown_skips = 0;

                /* Fill gutter areas not covered by complete character cells. */
                HBRUSH bg = CreateSolidBrush(g_renderer.defaultBg);

                int text_bottom = g_tab_height +
                    g_active_session->term->rows * g_renderer.charHeight;
                if (text_bottom < client.bottom) {
                    RECT r = { 0, text_bottom, term_right_edge, client.bottom };
                    FillRect(hdc, &r, bg);
                }

                int text_right = g_left_margin +
                    g_active_session->term->cols * g_renderer.charWidth;
                if (text_right < term_right_edge) {
                    RECT r = { text_right, g_tab_height, term_right_edge, text_bottom };
                    FillRect(hdc, &r, bg);
                }

                /* Left margin gutter */
                if (g_left_margin > 0) {
                    TermOriginRun oruns[64];
                    OriginBarSeg osegs[129];
                    int onr = 0;
                    int ons = origin_margin_layout(g_active_session->term, oruns, 64,
                                                   &onr, osegs, 129);
                    if (g_origin_tip) origin_tip_revalidate(hwnd);
                    if (ons > 0) {
                        renderer_draw_origin_margin(hdc, 0, g_left_margin,
                                                    origin_bar_width(), osegs, ons,
                                                    g_renderer.defaultBg,
                                                    theme_cr(ns_tokens()->info.base));
                    } else {
                        RECT r = { 0, g_tab_height, g_left_margin, text_bottom };
                        FillRect(hdc, &r, bg);
                    }
                }

                DeleteObject(bg);
            } else {
                HBRUSH brush = CreateSolidBrush(g_renderer.defaultBg);
                RECT fill = { ps.rcPaint.left, ps.rcPaint.top,
                              term_right_edge < ps.rcPaint.right ? term_right_edge : ps.rcPaint.right,
                              ps.rcPaint.bottom };
                FillRect(hdc, &fill, brush);
                DeleteObject(brush);

                /* Draw ghosted acorn watermark centered with 15% margins */
                if (g_acorn_image) {
                    int area_w = term_right_edge;
                    int area_h = client.bottom - g_tab_height;
                    /* 15% inset on each side => 70% usable */
                    int box_w = area_w * 70 / 100;
                    int box_h = area_h * 70 / 100;
                    /* Fit square (locked aspect ratio) to shorter dimension */
                    int img_sz = box_w < box_h ? box_w : box_h;
                    if (img_sz > 0) {
                        int cx = (area_w - img_sz) / 2;
                        int cy = g_tab_height + (area_h - img_sz) / 2;

                        GpGraphics *gfx = NULL;
                        GdipCreateFromHDC(hdc, &gfx);
                        if (gfx) {
                            GdipSetInterpolationMode(gfx, 7); /* HighQualityBicubic */

                            /* Color matrix: grayscale (luminance weights)
                             * with alpha = 0.06 for a subtle watermark. */
                            ColorMatrix cm = {{
                                {0.299f, 0.299f, 0.299f, 0,      0},
                                {0.587f, 0.587f, 0.587f, 0,      0},
                                {0.114f, 0.114f, 0.114f, 0,      0},
                                {0,      0,      0,      0.06f,  0},
                                {0,      0,      0,      0,      0}
                            }};
                            GpImageAttributes *attr = NULL;
                            GdipCreateImageAttributes(&attr);
                            if (attr) {
                                GdipSetImageAttributesColorMatrix(attr,
                                    0, TRUE, &cm, NULL, 0);

                                UINT src_w = 0, src_h = 0;
                                GdipGetImageWidth(g_acorn_image, &src_w);
                                GdipGetImageHeight(g_acorn_image, &src_h);

                                GdipDrawImageRectRectI(gfx, g_acorn_image,
                                    cx, cy, img_sz, img_sz,
                                    0, 0, (INT)src_w, (INT)src_h,
                                    2, /* UnitPixel */
                                    attr, NULL, NULL);
                                GdipDisposeImageAttributes(attr);
                            }
                            GdipDeleteGraphics(gfx);
                        }
                    }
                }

                /* Version label at bottom-right, same opacity as logo */
                {
                    int vpad = ns_scale(10, g_dpi);
                    HFONT vfont = ns_font(FONT_CAPTION, g_dpi);
                    HGDIOBJ old_vf = SelectObject(hdc, vfont);
                    SetBkMode(hdc, TRANSPARENT);
                    /* Blend text color at 6% against background */
                    COLORREF bg_cr = g_renderer.defaultBg;
                    int vr = GetRValue(bg_cr) + (int)((255 - GetRValue(bg_cr)) * 0.10);
                    int vg = GetGValue(bg_cr) + (int)((255 - GetGValue(bg_cr)) * 0.10);
                    int vb = GetBValue(bg_cr) + (int)((255 - GetBValue(bg_cr)) * 0.10);
                    SetTextColor(hdc, RGB(vr, vg, vb));
                    RECT vrc;
                    vrc.left   = 0;
                    vrc.top    = 0;
                    vrc.right  = term_right_edge - vpad;
                    vrc.bottom = client.bottom - vpad;
                    DrawTextA(hdc, "v" APP_VERSION, -1, &vrc,
                              DT_SINGLELINE | DT_RIGHT | DT_BOTTOM | DT_NOPREFIX);
                    SelectObject(hdc, old_vf);
                    /* vfont comes from the ns_font cache — no delete. */
                }
            }

            /* Fill the splitter gap between terminal and docked AI panel */
            if (ai_w > 0 && g_theme) {
                int splitter = AI_DOCK_SPLITTER_W;
                /* Fill entire gap with bg_primary so no white shows through */
                unsigned int bg_rgb = g_theme->bg_primary;
                HBRUSH gapBr = CreateSolidBrush(RGB((bg_rgb >> 16) & 0xFF,
                                                     (bg_rgb >>  8) & 0xFF,
                                                      bg_rgb        & 0xFF));
                RECT gr = { term_right_edge, g_tab_height,
                            term_right_edge + splitter, client.bottom };
                FillRect(hdc, &gr, gapBr);
                DeleteObject(gapBr);

                /* Draw 1px splitter line at the left edge of the gap */
                unsigned int sc = g_theme->border;
                HBRUSH sbr = CreateSolidBrush(RGB((sc >> 16) & 0xFF,
                                                   (sc >>  8) & 0xFF,
                                                    sc        & 0xFF));
                RECT sr = { term_right_edge, g_tab_height,
                            term_right_edge + 1, client.bottom };
                FillRect(hdc, &sr, sbr);
                DeleteObject(sbr);
            }

            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_NCPAINT: {
            /* Let Windows paint the non-client area first */
            DefWindowProcW(hwnd, msg, wParam, lParam);

            /* Paint over the bright 1px line at the bottom of the menu bar.
             * Windows draws this line in the system highlight color, which
             * is jarring on dark themes. */
            unsigned int line_rgb = menubar_line_color(g_theme, 0xF0F0F0);
            COLORREF line_cr = RGB((line_rgb >> 16) & 0xFF,
                                   (line_rgb >>  8) & 0xFF,
                                    line_rgb        & 0xFF);

            /* Get the 1px rect just above the client area */
            RECT wrc;
            GetWindowRect(hwnd, &wrc);
            POINT client_org = {0, 0};
            ClientToScreen(hwnd, &client_org);

            int lx, ly, lw, lh;
            menubar_line_rect(wrc.left, wrc.top, client_org.y,
                              wrc.right - wrc.left, &lx, &ly, &lw, &lh);

            /* Paint in screen coordinates using the window DC */
            HDC hdc = GetWindowDC(hwnd);
            if (hdc) {
                RECT lr = { lx - wrc.left, ly - wrc.top,
                            lx - wrc.left + lw, ly - wrc.top + lh };
                HBRUSH br = CreateSolidBrush(line_cr);
                FillRect(hdc, &lr, br);
                DeleteObject(br);
                ReleaseDC(hwnd, hdc);
            }
            return 0;
        }

        case WM_ACTIVATEAPP:
        case WM_ENABLE:
            /* Losing activation, or a modal dialog disabling this window,
             * ends a push-to-talk recording; a conversation pauses (and resumes
             * when either comes back). */
            if (!wParam) voice_on_deactivate();
            if (msg == WM_ACTIVATEAPP && !wParam) mouse_release_all(hwnd, g_active_session);
            if (msg == WM_ACTIVATEAPP) voice_on_activateapp(wParam != 0);
            if (msg == WM_ENABLE && wParam) PostMessage(hwnd, WM_VOICE_ACTIVATION, 0, 0);
            else voice_on_activation();
            break;

        case WM_NCACTIVATE: {
            /* Repaint non-client area on activation change to keep the
             * menu bar line covered after Windows redraws it. */
            LRESULT res = DefWindowProcW(hwnd, msg, wParam, lParam);
            SendMessage(hwnd, WM_NCPAINT, 0, 0);
            return res;
        }

        case WM_CHAR:
            session_mark_terminal_input();
            key_on_char(hwnd, wParam);
            return 0;

        case WM_SYSCHAR:
            session_mark_terminal_input();
            if (key_on_syschar(hwnd, wParam, lParam)) return 0;
            break;  /* Alt+Space, Alt+Enter, ... : DefWindowProc */

        case WM_KEYDOWN:
            session_mark_terminal_input();
            if (key_on_keydown(hwnd, wParam, lParam)) return 0;
            break;  /* a character key: TranslateMessage has queued its WM_CHAR */

        case WM_KEYUP:
            /* With Ctrl also held (Ctrl+Alt, AltGr) Alt's key-up is not a
             * system message: forget the tap state it would have ended. */
            if (wParam == VK_MENU) alt_tap_reset(&g_alt_tap);
            break;

        case WM_SYSKEYDOWN: {
            session_mark_terminal_input();
            if (wParam == VK_MENU) alt_tap_key_down(&g_alt_tap, (lParam & (1 << 30)) != 0);
            SysKeyDownResult r = key_on_syskeydown(hwnd, wParam, lParam);
            if (r == SYSKEYDOWN_HANDLED) return 0;
            if (r == SYSKEYDOWN_SENT_AND_PASS)
                /* Sent to the shell, but the key-down still reaches
                 * DefWindowProc so Windows' "Alt pressed alone" tracking
                 * clears as it would for any key it handled itself. */
                return DefWindowProcW(hwnd, msg, wParam, lParam);
            break;  /* SYSKEYDOWN_NOT_HANDLED: Alt+F4, Alt+numpad, a lone Alt, ... */
        }

        case WM_SYSKEYUP:
            /* Alt released after a mouse press made it a modifier (Alt+drag):
             * not a lone tap, so DefWindowProc must not open the menu bar. */
            if (wParam == VK_MENU && alt_tap_key_up(&g_alt_tap)) return 0;
            /* F10's key-up is where DefWindowProc would enter menu mode for
             * it; keep it consumed like the key-down. A lone Alt tap's
             * release, and the release after a chord passed through above,
             * both reach DefWindowProc -- there is no swallow flag for Alt
             * any more. */
            if (wParam == VK_F10 && g_active_session && g_active_session->term &&
                g_active_session->io.ctx)
                return 0;
            break;

        case WM_KILLFOCUS:
            /* Focus leaving the terminal (e.g. to the AI panel or another
             * window) must not leave an armed one-shot for a keystroke that
             * lands somewhere else entirely. */
            key_oneshot_clear();
            alt_tap_reset(&g_alt_tap);
            mouse_release_all(hwnd, g_active_session);
            rclick_paste_abort(hwnd);
            break;

        case WM_ACTIVATE:
            if (LOWORD(wParam) == WA_INACTIVE) rclick_paste_abort(hwnd);
            break;

        case WM_MOUSEWHEEL: {
            /* Ctrl+Scroll zooms the font */
            if (GetKeyState(VK_CONTROL) & 0x8000) {
                int delta = GET_WHEEL_DELTA_WPARAM(wParam);
                /* One step per notch; a precision touchpad's pinch sends many
                 * tiny deltas, which collect here (own remainder, not the
                 * scroll one) instead of zooming a full step each. */
                static int zoom_accum = 0;
                int steps = term_wheel_lines(delta, WHEEL_DELTA, 1, &zoom_accum);
                for (; steps > 0; steps--) apply_zoom(hwnd, 1);
                for (; steps < 0; steps++) apply_zoom(hwnd, -1);
                return 0;
            }
            /* Plain scroll: scroll 3 lines per notch */
            if (g_active_session && g_active_session->term) {
                g_active_session->last_user_input_tick = GetTickCount();
                Terminal *t = g_active_session->term;
                int delta = GET_WHEEL_DELTA_WPARAM(wParam);
                /* A program that has the mouse gets one wheel event per
                 * notch; on the alternate screen with none, the wheel sends
                 * arrow keys. WM_MOUSEWHEEL's lParam is in screen pixels. */
                {
                    Session *ms = g_active_session;
                    POINT wp = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
                    ScreenToClient(hwnd, &wp);
                    MouseEvent wev = mouse_make_event(ms, MOUSE_EV_WHEEL, delta > 0 ? 0 : 1,
                                                      wp.x, wp.y, false);
                    MouseRoute wr = mouse_route_of(ms, &wev, wParam);
                    if (wr == MOUSE_ROUTE_REPORT) {
                        int notches = term_wheel_lines(delta, WHEEL_DELTA, 1, &ms->wheel_accum);
                        wev.button = notches > 0 ? 0 : 1;
                        for (int i = 0; i < abs(notches); i++)
                            mouse_send_event(hwnd, ms, &wev);
                        return 0;
                    }
                    if (wr == MOUSE_ROUTE_ARROWS) {
                        /* A dead tab has no connection to send them to. */
                        if (!ms->io.ctx) return 0;
                        int lines = term_wheel_lines(delta, WHEEL_DELTA, 3, &ms->wheel_accum);
                        DLOG(DLOG_GENERAL, DLOG_DEBUG, ms->log_id, "ui.wheel.arrows",
                             "delta=%d lines=%d alt=%d alt_scroll=%d tracking=%d app_cursor=%d",
                             delta, lines, t->alt_screen_active ? 1 : 0,
                             t->mouse.alt_scroll ? 1 : 0, (int)t->mouse.tracking,
                             t->app_cursor_keys ? 1 : 0);
                        for (int i = 0; i < abs(lines); i++)
                            session_send_key(hwnd, lines > 0 ? NSK_UP : NSK_DOWN, 0, 0);
                        return 0;
                    }
                }
                /* 3 lines per notch, with sub-notch deltas (precision
                 * touchpads, smooth-scroll mice) accumulated per session
                 * rather than truncated to zero. */
                int lines = term_wheel_lines(delta, WHEEL_DELTA, 3,
                                             &g_active_session->wheel_accum);
                int max_off = term_max_scroll_offset(t);
                int off = t->scrollback_offset + lines;
                if (off < 0) off = 0;
                if (off > max_off) off = max_off;
                DLOG(DLOG_GENERAL, DLOG_DEBUG, g_active_session->log_id, "ui.wheel",
                     "delta=%d lines=%d rem=%d offset=%d max=%d", delta, lines,
                     g_active_session->wheel_accum, off, max_off);
                t->scrollback_offset = off;
                if (g_origin_tip) origin_tip_destroy();   /* the rows moved */
                update_scrollbar(hwnd);
                invalidate_terminal(hwnd);
            }
            return 0;
        }

        case WM_MOUSEHWHEEL: {
            /* Horizontal wheel: only a program that has the mouse wants it. */
            Session *ms = g_active_session;
            if (!ms || !ms->term) break;
            POINT wp = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            ScreenToClient(hwnd, &wp);
            MouseEvent wev = mouse_make_event(ms, MOUSE_EV_WHEEL, 3, wp.x, wp.y,
                                              (wParam & MK_CONTROL) != 0);
            if (mouse_route_of(ms, &wev, wParam) != MOUSE_ROUTE_REPORT) break;
            int notches = term_wheel_lines(GET_WHEEL_DELTA_WPARAM(wParam), WHEEL_DELTA, 1,
                                           &ms->hwheel_accum);
            wev.button = notches > 0 ? 3 : 2;
            for (int i = 0; i < abs(notches); i++)
                mouse_send_event(hwnd, ms, &wev);
            return 0;
        }

        case WM_RBUTTONDOWN:
        case WM_RBUTTONDBLCLK:
        case WM_RBUTTONUP: {
            bool rpress = (msg != WM_RBUTTONUP);
            if (rpress && (GetKeyState(VK_MENU) & 0x8000)) alt_tap_mouse_press(&g_alt_tap);
            Session *ms = g_active_session;
            if (ms && ms->term) {
                MouseEvent rev = mouse_make_event(ms,
                    rpress ? MOUSE_EV_PRESS : MOUSE_EV_RELEASE, 2,
                    GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam), (wParam & MK_CONTROL) != 0);
                if (mouse_route_of(ms, &rev, wParam) == MOUSE_ROUTE_REPORT) {
                    /* A press that goes to the program ends any local hold. */
                    if (rpress) rclick_paste_abort(hwnd);
                    /* A drag in progress owns the capture: no reported press. */
                    if (!(rev.kind == MOUSE_EV_PRESS && g_drag_session))
                        mouse_send_event(hwnd, ms, &rev);
                    return 0;
                }
            }
            if (msg == WM_RBUTTONUP) {
                rclick_paste_abort(hwnd);
                break;
            }
            /* Right-click pastes the clipboard: at once, or once the button
             * has been held for the time set in Settings (the timer). */
            {
                int rmode = g_config ? g_config->settings.rclick_paste
                                     : RCLICK_PASTE_HOLD_250;
                switch (rclick_paste_press(&g_rclick, rmode, msg == WM_RBUTTONDBLCLK)) {
                case RCLICK_ACT_PASTE:
                    do_paste(hwnd);
                    break;
                case RCLICK_ACT_ARM:
                    g_rclick_session = g_active_session;
                    rclick_paste_note_reporting(&g_rclick, rclick_reporting_now());
                    SetTimer(hwnd, IDT_RCLICK_PASTE,
                             (UINT)rclick_paste_hold_ms(rmode), NULL);
                    break;
                default:
                    break;
                }
            }
            return 0;
        }

        case WM_SETCURSOR: {
            if (g_ai_docked && g_ai_panel_width > 0 && g_hwndAiChat) {
                POINT pt;
                GetCursorPos(&pt);
                ScreenToClient(hwnd, &pt);
                RECT crc;
                GetClientRect(hwnd, &crc);
                int splitter_x = crc.right - ai_dock_shown_width(g_ai_panel_width, crc.right);
                if (ai_dock_splitter_hit(pt.x, splitter_x,
                                          AI_DOCK_SPLITTER_W,
                                          AI_DOCK_SPLITTER_PAD,
                                          pt.y, g_tab_height)) {
                    SetCursor(LoadCursor(NULL, IDC_SIZEWE));
                    return TRUE;
                }
            }
            break;
        }

        case WM_LBUTTONDOWN:
        case WM_LBUTTONDBLCLK: {
            int mx = GET_X_LPARAM(lParam), my = GET_Y_LPARAM(lParam);
            /* Alt is a modifier of every press, the splitter's included: no menu on release. */
            const bool alt_press = (GetKeyState(VK_MENU) & 0x8000) != 0;
            if (alt_press) alt_tap_mouse_press(&g_alt_tap);
            /* Splitter drag first. CS_DBLCLKS turns a quick second press
             * into WM_LBUTTONDBLCLK, so the double-click repeats the test. */
            if (g_ai_docked && g_ai_panel_width > 0 && g_hwndAiChat) {
                RECT crc;
                GetClientRect(hwnd, &crc);
                int splitter_x = crc.right - ai_dock_shown_width(g_ai_panel_width, crc.right);
                if (ai_dock_splitter_hit(mx, splitter_x,
                                          AI_DOCK_SPLITTER_W,
                                          AI_DOCK_SPLITTER_PAD,
                                          my, g_tab_height)) {
                    g_ai_splitter_dragging = 1;
                    if (GetCapture() != hwnd) SetCapture(hwnd);   /* a reported button may hold it */
                    return 0;
                }
            }
            if (!g_active_session || !g_active_session->term) break;
            SetFocus(hwnd);  /* reclaim keyboard focus from AI panel */
            {
                MouseEvent lev = mouse_make_event(g_active_session, MOUSE_EV_PRESS, 0, mx, my,
                                                  (wParam & MK_CONTROL) != 0);
                if (mouse_route_of(g_active_session, &lev, wParam) == MOUSE_ROUTE_REPORT) {
                    /* A drag in progress owns the capture: no reported press. */
                    if (!g_drag_session) mouse_send_event(hwnd, g_active_session, &lev);
                    return 0;
                }
            }
            if (g_drag_session && g_drag_button != MK_LBUTTON) return 0;  /* the middle button's drag */
            const bool block_press = selection_block_modifiers(alt_press, (GetKeyState(VK_CONTROL) & 0x8000) != 0);
            /* Shift+click extends the selection (PuTTY); with none it is a
             * plain press. Shift comes from the message, not GetKeyState:
             * the harness posts its clicks from another thread. */
            if ((wParam & MK_SHIFT) &&
                !mouse_reporting(&g_active_session->term->mouse,
                                 g_active_session->term->scrollback_offset == 0)) {
                (void)sync_selection(hwnd, g_active_session);
                if (g_active_session->sel.valid) {
                    extend_terminal_drag_from(hwnd, g_active_session,
                                              mx - g_left_margin, my, MK_LBUTTON);
                    return 0;
                }
            }
            int clicks = terminal_press_clicks(mx, my);
            if (block_press) {          /* an Alt press is never a double or triple click */
                clicks = selection_press_clicks(true, clicks);
                g_last_press.count = 0;
            }
            start_terminal_drag(hwnd, g_active_session, mx - g_left_margin, my, clicks, block_press);
            return 0;
        }

        case WM_MBUTTONDOWN:
        case WM_MBUTTONDBLCLK: {   /* CS_DBLCLKS: a quick second press arrives as this */
            /* Middle-click extends the selection like Shift+click; with none
             * it starts a cell press. */
            int mx = GET_X_LPARAM(lParam), my = GET_Y_LPARAM(lParam);
            if (GetKeyState(VK_MENU) & 0x8000) alt_tap_mouse_press(&g_alt_tap);
            if (g_ai_docked && g_ai_panel_width > 0 && g_hwndAiChat) {
                RECT crc;
                GetClientRect(hwnd, &crc);
                int splitter_x = crc.right - ai_dock_shown_width(g_ai_panel_width, crc.right);
                if (ai_dock_splitter_hit(mx, splitter_x,
                                          AI_DOCK_SPLITTER_W,
                                          AI_DOCK_SPLITTER_PAD,
                                          my, g_tab_height))
                    return 0;
            }
            if (!g_active_session || !g_active_session->term) break;
            SetFocus(hwnd);
            {
                MouseEvent mev = mouse_make_event(g_active_session, MOUSE_EV_PRESS, 1, mx, my,
                                                  (wParam & MK_CONTROL) != 0);
                if (mouse_route_of(g_active_session, &mev, wParam) == MOUSE_ROUTE_REPORT) {
                    if (!g_drag_session) mouse_send_event(hwnd, g_active_session, &mev);
                    return 0;
                }
            }
            if (g_drag_session && g_drag_button != MK_MBUTTON) return 0;  /* the left button's drag */
            (void)sync_selection(hwnd, g_active_session);
            extend_terminal_drag_from(hwnd, g_active_session, mx - g_left_margin, my, MK_MBUTTON);
            return 0;
        }

        case WM_MOUSEMOVE: {
            origin_hover_update(hwnd, GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            if (g_ai_splitter_dragging) {
                RECT crc;
                GetClientRect(hwnd, &crc);
                int mx = GET_X_LPARAM(lParam);
                int new_w = crc.right - mx;
                new_w = ai_dock_clamp_width(new_w, crc.right,
                                             AI_DOCK_MIN_PCT, AI_DOCK_MAX_PCT);
                g_ai_panel_width = new_w;
                g_ai_last_width = new_w;
                relayout_main(hwnd);
                /* Force synchronous repaint so no ghosting between frames */
                RedrawWindow(hwnd, NULL, NULL,
                             RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
                return 0;
            }
            /* A program tracking motion gets it, unless a selection drag is
             * running (the drag keeps its own moves). */
            if (!g_drag_session && g_active_session && g_active_session->term) {
                Session *ms = g_active_session;
                MouseEvent mev = mouse_make_event(ms, MOUSE_EV_MOTION, 0,
                                                  GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam),
                                                  (wParam & MK_CONTROL) != 0);
                if (mouse_route_of(ms, &mev, wParam) == MOUSE_ROUTE_REPORT) {
                    mouse_send_event(hwnd, ms, &mev);
                    return 0;
                }
            }
            Session *ds = g_drag_session;
            if (!ds || !ds->term || !ds->sel.active) break;
            /* A move without the button (the one Windows synthesises when
             * capture changes, or a stray) is not a drag point. */
            if (!(wParam & (unsigned)g_drag_button)) break;
            extend_terminal_drag(hwnd, ds, GET_X_LPARAM(lParam) - g_left_margin,
                                 GET_Y_LPARAM(lParam));
            return 0;
        }

        case WM_LBUTTONUP: {
            if (g_ai_splitter_dragging) {
                g_ai_splitter_dragging = 0;
                /* A reported button still held keeps the capture (as end_terminal_drag). */
                if (!g_active_session || g_active_session->mouse.buttons_down == 0)
                    ReleaseCapture();
                return 0;
            }
            if (g_active_session && g_active_session->term) {
                Session *ms = g_active_session;
                MouseEvent rev = mouse_make_event(ms, MOUSE_EV_RELEASE, 0, GET_X_LPARAM(lParam),
                                                  GET_Y_LPARAM(lParam), (wParam & MK_CONTROL) != 0);
                if (mouse_route_of(ms, &rev, wParam) == MOUSE_ROUTE_REPORT) {
                    mouse_send_event(hwnd, ms, &rev);
                    return 0;
                }
            }
            if (!release_terminal_drag(hwnd, lParam, MK_LBUTTON)) break;
            return 0;
        }

        case WM_MBUTTONUP: {
            if (g_active_session && g_active_session->term) {
                Session *ms = g_active_session;
                MouseEvent rev = mouse_make_event(ms, MOUSE_EV_RELEASE, 1, GET_X_LPARAM(lParam),
                                                  GET_Y_LPARAM(lParam), (wParam & MK_CONTROL) != 0);
                if (mouse_route_of(ms, &rev, wParam) == MOUSE_ROUTE_REPORT) {
                    mouse_send_event(hwnd, ms, &rev);
                    return 0;
                }
            }
            if (!release_terminal_drag(hwnd, lParam, MK_MBUTTON)) break;
            return 0;
        }

        case WM_CAPTURECHANGED: {
            /* The capture moved to this very window (a second SetCapture, a
             * selection drag starting while a reported button is held): it
             * has not been lost, so neither the drag nor the program's
             * buttons end. */
            if ((HWND)lParam == hwnd) break;
            /* Capture taken away mid-drag (a dialog, Alt+Tab, another
             * SetCapture): end the drag where it stands, without copying.
             * With no drag (our own end_terminal_drag(), the splitter) it is
             * ignored. */
            Session *ds = g_drag_session;
            if (ds) {
                g_drag_session = NULL;
                g_drag_button = 0;
                if (ds->term) {
                    (void)selection_finish(&ds->sel, ds->term);
                    force_full_terminal_repaint(hwnd, ds->term);
                }
            }
            /* The capture a reported press holds is gone: the program is told
             * its buttons are up (a no-op when our own release caused this). */
            mouse_release_all(hwnd, g_active_session);
            break;
        }

        case WM_VSCROLL: {
            if (!g_active_session || !g_active_session->term) return 0;
            Terminal *t = g_active_session->term;
            int max_off = term_max_scroll_offset(t);
            int off = t->scrollback_offset;
            switch (LOWORD(wParam)) {
            case SB_LINEUP:       off++; break;
            case SB_LINEDOWN:     off--; break;
            case SB_PAGEUP:       off += t->rows; break;
            case SB_PAGEDOWN:     off -= t->rows; break;
            case SB_TOP:          off = max_off; break;
            case SB_BOTTOM:       off = 0; break;
            case SB_THUMBTRACK:
            case SB_THUMBPOSITION: {
                /* Custom scrollbar stores the full 32-bit position internally,
                 * so no HIWORD(wParam) truncation issue (unlike WS_VSCROLL). */
                int trackpos = csb_get_trackpos(g_hwndScrollbar);
                /* nPos = lines_count - rows - off  =>  off = lines_count - rows - nPos */
                off = t->lines_count - t->rows - trackpos;
                break;
            }
            default: return 0;
            }
            if (off < 0) off = 0;
            if (off > max_off) off = max_off;
            t->scrollback_offset = off;
            if (g_origin_tip) origin_tip_destroy();       /* the rows moved */
            update_scrollbar(hwnd);
            invalidate_terminal(hwnd);
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_DESTROY:
            rclick_paste_abort(hwnd);
            origin_tip_destroy();
            /* The AI panel first: its WM_DESTROY saves the conversation into
             * the active session and aborts every reply in flight, so the
             * sessions must still be alive. Then give the aborted stream
             * threads a moment to free their own state. */
            if (g_hwndAiChat && IsWindow(g_hwndAiChat))
                ai_chat_close(g_hwndAiChat);
            g_hwndAiChat = NULL;
            voice_feature_shutdown();   /* joins the audio thread, drops a posted capture's buffer */
            (void)ai_chat_join_streams(2000);   /* ai_chat_close above orphaned (and fired) every stream */
            {
                Session *s = g_session_list;
                while (s) {
                    Session *next = s->next;
                    free_session(s);
                    s = next;
                }
                g_session_list = NULL;
                g_active_session = NULL;
            }
            /* free_session() cancelled and orphaned any connection still in
             * progress; give those threads a moment to notice and leave
             * libssh2/OpenSSL before the exit handlers and WSACleanup run.
             * ui_run() deals with one that is still stuck after this.
             * Pumps sent messages while waiting -- see pump_wait_ms(): a
             * plain Sleep loop here can deadlock against a connection
             * thread blocked in a host-key MessageBox owned by hwnd. */
            pump_wait_ms(3000, conn_jobs_done);
            if (g_config) config_free(g_config);
            g_config = NULL;
            renderer_free(&g_renderer);
            g_hMenuFont = NULL;
            ns_font_flush();
            app_font_free_ui();
            if (g_acorn_image) {
                GdipDisposeImage(g_acorn_image);
                g_acorn_image = NULL;
            }
            if (g_gdip_token) {
                GdiplusShutdown(g_gdip_token);
                g_gdip_token = 0;
            }
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void ui_set_startup_action(CliAction action, const char *arg,
                           const char *demo_state, const char *theme)
{
    g_startup_action = action;
    (void)snprintf(g_startup_arg, sizeof(g_startup_arg), "%s",
                   arg ? arg : "");
    (void)snprintf(g_startup_demo_state, sizeof(g_startup_demo_state), "%s",
                   demo_state ? demo_state : "");
    (void)snprintf(g_startup_theme, sizeof(g_startup_theme), "%s",
                   theme ? theme : "");
}

void ui_set_self_report(const char *path)
{
    (void)snprintf(g_self_report_path, sizeof(g_self_report_path), "%s",
                   path ? path : "");
}

void ui_set_self_report_sapi(int on)
{
    g_self_report_sapi = on ? 1 : 0;
}

int ui_self_report_failed(void)
{
    return g_self_report_failed;
}

void ui_init(HINSTANCE instance) {
    WNDCLASSEXW wc = {0};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hIcon = (HICON)LoadImage(instance, MAKEINTRESOURCE(IDI_APPICON),
                                IMAGE_ICON,
                                GetSystemMetrics(SM_CXICON),
                                GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR);
    wc.hIconSm = (HICON)LoadImage(instance, MAKEINTRESOURCE(IDI_APPICON),
                                   IMAGE_ICON,
                                   GetSystemMetrics(SM_CXSMICON),
                                   GetSystemMetrics(SM_CYSMICON),
                                   LR_DEFAULTCOLOR);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1); /* Will be overwritten by WM_PAINT */
    wc.lpszClassName = CLASS_NAME;

    if (!RegisterClassExW(&wc)) {
        DLOG_EV(DLOG_GENERAL, DLOG_ERROR, 0, "window.register_failed");
        MessageBox(NULL, "Window Registration Failed!", "Error", MB_ICONEXCLAMATION | MB_OK);
        return;
    }

    /* Initial size: slightly larger than the Session Manager dialog
     * (530×317 DLU ≈ 795×513 px at 96 DPI).  Add ~10% margin. */
    int screenW = GetSystemMetrics(SM_CXSCREEN);
    int screenH = GetSystemMetrics(SM_CYSCREEN);
    int dpi = get_window_dpi(NULL);
    int winW = ns_scale(880, dpi);
    int winH = ns_scale(570, dpi);
    if (winW > screenW) winW = screenW;
    if (winH > screenH) winH = screenH;
    int x = (screenW - winW) / 2;
    int y = (screenH - winH) / 2;

    HWND hwnd = CreateWindowExW(
        0,
        CLASS_NAME,
        APP_TITLE_W,
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        x, y, winW, winH,
        NULL, NULL, instance, NULL
    );

    if (hwnd == NULL) {
        DLOG_EV(DLOG_GENERAL, DLOG_ERROR, 0, "window.create_failed");
        MessageBox(NULL, "Window Creation Failed!", "Error", MB_ICONEXCLAMATION | MB_OK);
        return;
    }

    ns_show_painted(hwnd);
}

void ui_run(void) {
    MSG msg;
    /* A wide loop: a Unicode window (the AI message box) gets the typed
     * character itself; the main window is one too, so WM_CHAR and WM_SYSCHAR
     * carry UTF-16 units. */
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        pump_dispatch(&msg);
    }
    /* A worker still running after the bounded waits in WM_DESTROY -- a
     * connection blocked in a slow TCP connect or on an unanswered host-key
     * prompt, an administrator shell waiting for Windows's prompt, or an AI stream blocked in a network read -- must not have
     * WSACleanup and the CRT/OpenSSL exit handlers run under it. Everything
     * worth saving is already saved and closed, so end the process here. The
     * debug log is the exception: this path skips dlog_shutdown(), so give the
     * writer a bounded moment to put the last lines on disk first. */
    if (!conn_jobs_done() ||
        ai_stream_live_count() > 0) {
        (void)dlog_flush_wait(500);
        TerminateProcess(GetCurrentProcess(), 0);
    }
}

#endif /* _WIN32 */