/* State, types and functions shared by window.c and the files split out of
 * it (window_*.c). Not a public interface: only those files include it. State
 * that one file uses stays static there. Everything here belongs to the UI
 * thread, except ConnJob and ConnUiRequest, whose comments say who may touch
 * them and when. Functions are described where they are defined. */
#ifndef NUTSHELL_WINDOW_INTERNAL_H
#define NUTSHELL_WINDOW_INTERNAL_H

#include <winsock2.h>   /* Must come before windows.h */
#include <windows.h>
#include "ui.h"
#include "renderer.h"
#include "term.h"
#include "session_io.h"
#include "admin_pty.h"
#include "pty_resize_throttle.h"
#include "tabs.h"
#include "config.h"
#include <stdio.h>
#include <stdint.h>
#include "notice_dlg.h"
#include "ssh_session.h"
#include "ssh_channel.h"
#include "write_stats.h"
#include "input_stall.h"
#include "link_watch.h"
#include "render_stuck.h"
#include "write_stall.h"
#include "ai_chat.h"
#include "selection.h"
#include "mouse_report.h"
#include "rclick_paste.h"
#include "ui_theme.h"
#include "term_origin.h"
#include "origin_bar.h"
#include "ns_motion.h"
#include "key_encode.h"
#include "worker_life.h"
#include "conn_prompt.h"
#include "telnet_io.h"
#include "telnet_status.h"
#include "main_chords.h"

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
 * sample (info), 1 = the invalid-config sample (warning), 2 = the session log
 * that cannot be written. */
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
/* Posted by the WM_TIMER poll when a session log that cannot be written has
 * had no notice yet (log_notice_poll()). */
#define WM_LOG_NOTICE           (WM_USER + 12)
/* One-shot timer that puts the window title back after Mark Issue's flash. */
#define IDT_ISSUE_TITLE         5
/* One-shot timer for a right-click paste held for its set time. */
#define IDT_RCLICK_PASTE        6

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
    LinkWatch link;                   /* SSH only: is the server still answering (link_watch.h) */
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

/* ---- Animation timer (Design-System Foundation, task 8) ----
 * One 16ms WM_TIMER for the whole main window, driving a small NsAnimList.
 * Each animated element (currently just the AI dock slide) gets an id in
 * ANIM_ID_AI_DOCK below; the timer steps every tracked animation, applies
 * whatever changed, and kills itself once the list goes empty. */
#define ANIM_TIMER_ID        4
#define ANIM_TIMER_INTERVAL 16           /* ~60fps */
enum { ANIM_ID_AI_DOCK = 0 };

/* Paint cooldown: cap repaints at ~60fps to prevent thrashing on heavy output */
#define PAINT_COOLDOWN_MS 16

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

/* ---- window.c -------------------------------------------------------------- */

extern int g_dpi;                           /* set on create and WM_DPICHANGED; every measurement reads it */
extern int g_tab_height;                    /* the top edge of the terminal, px */
extern int g_left_margin;                   /* the left edge of the text, px */
extern DWORD g_last_wm_paint_tick;          /* set by WM_PAINT, read by Mark Issue */
extern HWND g_hwndTabs;                     /* the tab strip */
extern Renderer g_renderer;                 /* the terminal renderer: font, cell size, display buffer */
extern HINSTANCE g_hInst;                   /* for windows and classes created later */
extern char g_startup_demo_state[CLI_DEMO_STATE_MAX]; /* --ui-demo, read by create_demo_session() */
extern char g_startup_theme[CLI_THEME_MAX]; /* --theme, read by create_demo_session() */
extern HWND g_hwndScrollbar;                /* the terminal scrollbar */
extern const ThemeColors *g_theme;          /* the theme in use */
extern ThemeTokens g_tokens;                /* g_theme resolved; read it through ns_tokens() */
extern bool g_iconic;                       /* set by WM_SIZE, read by Mark Issue */

/* ---- window_connect.c ------------------------------------------------------ */

void conn_job_release(ConnJob *j);
void conn_ui_request_cancel(ConnJob *j);
int start_connection(Session *s, HWND hwnd);
int conn_jobs_done(void);

/* ---- window_session.c ------------------------------------------------------ */

extern Session *g_active_session;           /* the selected tab; NULL when there is none */
extern Session *g_session_list;             /* every open tab */

void term_say(Terminal *t, const char *text, size_t len);
void session_mark_terminal_input(void);
void session_note_write(Session *s, int rc, size_t want, const char *src);
void session_note_write_agg(Session *s, const WriteAgg *a, const char *src);
int session_write_noted(Session *s, const char *data, size_t len,
                        const char *src);
void apply_terminal_settings(Session *s);
void session_send_reply(Session *s);
Session *create_session(int rows, int cols);
SessionIo *session_io_ptr(Session *s);
void session_input_stall_reset(Session *s);
void session_close_io(Session *s);
void free_session(Session *s);
void on_tab_select(int index, void *user_data);
void on_tab_close(int index, void *user_data);
int window_env_str(const char *name, char *out, size_t out_size);
void admin_shell_step(HWND hwnd, Session *s);
void on_session_connect(const Profile *info);
void on_tab_new(void);
void on_status_click(int index, void *user_data, TabStatus status);
void session_send_bytes_to(HWND hwnd, Session *s, const char *bytes, size_t n);
void session_send_bytes(HWND hwnd, const char *bytes, size_t n);
void close_active_tab(void);

/* ---- window_term.c --------------------------------------------------------- */

extern const char *g_size_why;              /* read by WM_SIZE for its log line */
extern bool g_issue_flash;                  /* Mark Issue's caption is showing */

void invalidate_terminal_why(HWND hwnd, const char *why);
void invalidate_terminal(HWND hwnd);
void force_full_terminal_repaint(HWND hwnd, Terminal *term);
void session_send_resize(Session *s, int cols, int rows);
bool session_resize_term(Session *s, int cols, int rows, const char *why);
void session_fit_grid(Session *s, int cols, int rows, const char *why);
void session_take_resize(HWND hwnd, Session *s, int flush);
void send_size_why(HWND hwnd, const char *why);
void sync_session_grid(HWND hwnd, Session *s);
void window_caption_refresh(HWND hwnd, bool force);
void window_caption_tick(HWND hwnd);
void apply_config_colors(void);
void window_update_scrollbar(HWND hwnd);
void apply_zoom_size(HWND hwnd, int new_size);
void apply_zoom(HWND hwnd, int delta);

/* ---- window_keys.c --------------------------------------------------------- */

void key_oneshot_clear(void);
void session_send_key(HWND hwnd, NsKey key, unsigned char ch,
                      unsigned int mods);
void main_chord_run(HWND hwnd, MainChord mc, bool is_repeat);
bool key_on_keydown(HWND hwnd, WPARAM vk, LPARAM lParam);
SysKeyDownResult key_on_syskeydown(HWND hwnd, WPARAM vk, LPARAM lParam);
bool key_on_syschar(HWND hwnd, WPARAM ch, LPARAM lParam);
void key_on_char(HWND hwnd, WPARAM wParam);
void key_on_send_menu(HWND hwnd, UINT id);

/* ---- window_mouse.c -------------------------------------------------------- */

typedef struct { DWORD tick; int x, y, count; } LastPress;   /* named so that window.c can see g_last_press */

extern HWND g_origin_tip;                   /* WndProc tests it before it calls the tip functions */
extern RclickPaste g_rclick;                /* armed by WM_RBUTTONDOWN, fired by its timer */
extern void *g_rclick_session;              /* the tab the hold began in */
extern Session *g_drag_session;             /* the selection drag that holds the capture */
extern int g_drag_button;                   /* the button that owns the drag */
extern LastPress g_last_press;              /* an Alt press in WM_LBUTTONDOWN resets its count */

bool rclick_button_still_down(void);
bool rclick_cursor_over_terminal(HWND hwnd);
int rclick_reporting_now(void);
void rclick_paste_abort(HWND hwnd);
void end_terminal_drag(HWND hwnd);
bool sync_selection(HWND hwnd, Session *s);
bool copy_terminal_selection(HWND hwnd, Session *s);
void start_terminal_drag(HWND hwnd, Session *s, int px, int py, int clicks, bool block);
void extend_terminal_drag_from(HWND hwnd, Session *s, int px, int py, int button);
void extend_terminal_drag(HWND hwnd, Session *s, int px, int py);
int terminal_press_clicks(int x, int y);
bool release_terminal_drag(HWND hwnd, LPARAM lParam, int button);
void selection_tick(HWND hwnd);
void do_copy(HWND hwnd);
void mouse_release_capture(HWND hwnd, const Session *s);
void mouse_release_all(HWND hwnd, Session *s);
MouseEvent mouse_make_event(const Session *s, MouseEvKind kind, int button,
                            int x, int y, bool ctrl);
MouseRoute mouse_route_of(const Session *s, const MouseEvent *ev, WPARAM wParam);
void mouse_send_event(HWND hwnd, Session *s, const MouseEvent *ev);
int origin_margin_layout(const Terminal *term, TermOriginRun *runs,
                         int max_runs, int *n_runs, OriginBarSeg *segs,
                         int max_segs);
int origin_bar_width(void);
void origin_tip_destroy(void);
void origin_hover_update(HWND hwnd, int x, int y);
void origin_tip_revalidate(HWND hwnd);

/* ---- window_paste.c -------------------------------------------------------- */

extern PasteState g_paste;                  /* its target is checked before a session closes */

void paste_cancel(void);
void notice_later(HWND hwnd, NoticeMsgId id, const char *text);
void paste_connection_lost(const Session *s);
void paste_timer_tick(void);
void do_paste(HWND hwnd);

/* ---- window_ai.c ----------------------------------------------------------- */

extern HWND g_hwndAiChat;                   /* the AI panel; NULL when there is none */
extern int g_ai_docked;                     /* docked or floating */
extern int g_ai_panel_width;                /* WM_TIMER slides it, WM_MOUSEMOVE drags it */
extern int g_ai_target_width;               /* read by the slide in WM_TIMER */
extern int g_ai_last_width;                 /* kept by the splitter drag and WM_DPICHANGED */
extern int g_ai_anim_from;                  /* read by the slide in WM_TIMER */
extern int g_ai_caret_due;                  /* cleared when the slide ends */
extern int g_ai_splitter_dragging;          /* the splitter drag holds the capture */
extern int g_ai_reopen_after_connect;       /* set at connect, used at WM_CONN_DONE */
extern NsAnimList g_anim_list;              /* stepped by WM_TIMER */

int docked_panel_width(int client_w);
void ai_panel_release_focus(HWND hwnd, const char *why);
void ai_panel_detach(Session *s);
void ai_panel_attach(Session *s);
void ai_panel_reopen_if_due(const Session *s);
void relayout_main(HWND hwnd);
HWND create_ai_chat(HWND parent);
void hide_ai_panel(HWND parent);
void on_ai_clicked(void);
void on_ai_dock_toggle(HWND hwnd);
void ai_feature_on(HWND hwnd);
void ai_feature_off(HWND hwnd);

/* ---- window_settings.c ----------------------------------------------------- */

extern Config *g_config;                    /* the loaded config; NULL once the window is destroyed */
extern char g_config_path[MAX_PATH];        /* set by WM_CREATE; use active_config_path() */
extern int g_config_save_disabled;          /* set by WM_CREATE; use active_config_path() */

void get_exe_dir(char *buf, size_t n);
const char *active_config_path(void);
void save_prompted_password(const Profile *session_profile, const char *password);
void apply_settings_now(HWND parent, int ai_was_enabled);
void on_settings_clicked_page(int initial_page);
void on_settings_clicked(void);

/* ---- window_demo.c --------------------------------------------------------- */

void create_demo_session(HWND hwnd);
void show_demo_notice(HWND hwnd, int which);

/* ---- window_menu.c --------------------------------------------------------- */

extern HMENU g_hAiApprovalMenu;             /* compared by WM_INITMENUPOPUP */
extern HFONT g_hMenuFont;                   /* the menu font, from the ns_font cache */

void rebuild_app_menu(HWND hwnd);
COLORREF menu_tc(unsigned int rgb);
HMENU create_app_menu(void);
void show_shortcuts(HWND hwnd);

/* ---- window_about.c -------------------------------------------------------- */

void show_about_dialog(HWND parent);

/* ---- window_log.c ---------------------------------------------------------- */

FILE *open_session_log(Session *s, const char *name, const char *hostname);
void on_log_toggle(int index, void *user_data);
/* The notice of session logs that cannot be written: the poll tick asks, the
 * WM_LOG_NOTICE handler shows. Once per log; see session_log.h. */
void log_notice_poll(HWND hwnd);
void log_notice_show(HWND hwnd);
void log_notice_app_closing(void);
void mark_issue(HWND hwnd, const char *via);
void open_debug_log_folder(HWND hwnd);

#endif /* NUTSHELL_WINDOW_INTERNAL_H */
