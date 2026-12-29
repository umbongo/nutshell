/* The main window: its procedure, creation, layout and message loop. What it
 * calls is in the window_*.c files, by responsibility; window_internal.h holds
 * what they share. */
#ifdef _WIN32

#include "window_internal.h"
#include "dll_hook_win.h"
#include "dlog.h"
#include "open_dir.h"
#include "conpty_anchor.h"
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <time.h>
#include "ssh_timeout.h"
#include "resource.h"
#include "settings_dlg.h"
#include "help_guide.h"
#include "cheatsheet_dlg.h"
#include "shortcuts.h"
#include "ssh_io.h"
#include "local_pty.h"
#include "log_format.h"
#include "edit_scroll.h"
#include "log_open_error.h"
#include "private_file.h"
#include "paint_poll.h"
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
#include "app_font.h"
#include "ns_font.h"
#include "ns_scale.h"
#include "ns_draw.h"
#include "ns_tokens.h"
#include "themed_button.h"
#include "ns_type.h"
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
#include "ai_stream.h"
#include "secure_zero.h"
#include "profile_kind.h"
#include <windowsx.h>  /* GET_X_LPARAM, GET_Y_LPARAM */
#include <gdiplus.h>       /* GDI+ flat API (includes gdiplusflat.h) */
#include "ai_dock.h"
#include "snap.h"
#include "main_chord_win.h"
#include "connect_anim.h"

static const wchar_t *CLASS_NAME = L"Nutshell_Window";   /* a Unicode class: WM_CHAR is UTF-16 */
static const char *APP_TITLE = "Nutshell v" APP_VERSION;
#define NS_WIDEN2(x) L##x
#define NS_WIDEN(x) NS_WIDEN2(x)
static const wchar_t *APP_TITLE_W = L"Nutshell v" NS_WIDEN(APP_VERSION);


#define TAB_HEIGHT_BASE 32
#define TERM_LEFT_MARGIN 6
int g_dpi = 96;
int g_tab_height = TAB_HEIGHT_BASE;
int g_left_margin = TERM_LEFT_MARGIN;

static unsigned g_cooldown_skips = 0;     /* poll ticks inside the paint cooldown since the last paint (render.stats) */
static DWORD    g_last_wm_paint_tick = 0; /* GetTickCount() at the last WM_PAINT, 0 = none yet */

/* Bound on platform-detection attempts per session: counts poll ticks that
 * delivered new bytes (the transport poll returning > 0), not raw timer ticks, so a
 * quiet session doesn't burn through the budget while idle. A login banner
 * that hasn't shown up within this many data-bearing reads isn't coming --
 * give up and stay on CMD_PLATFORM_UNKNOWN (still safe: see cmd_classify's
 * unknown-platform overlay) rather than scanning every poll forever. */
#define PLATFORM_DETECT_MAX_TICKS 40

HWND g_hwndTabs = NULL;
Renderer g_renderer = {0};
Config *g_config = NULL;
HINSTANCE g_hInst = NULL;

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
HWND g_hwndAiChat = NULL;
static HMENU g_hAiApprovalMenu = NULL;   /* View > AI Approval, NULL while the AI is off */
static HFONT g_hMenuFont = NULL;
HWND g_hwndScrollbar = NULL;

const ThemeColors *g_theme = NULL;
static ThemeTokens g_tokens; /* resolved from g_theme wherever g_theme is (re)assigned */

const ThemeTokens *ns_tokens(void) { return &g_tokens; }

static HMENU create_app_menu(void);      /* forward declaration */

static void ai_feature_on(HWND hwnd);    /* forward declaration */
static void ai_feature_off(HWND hwnd);   /* forward declaration */

/* ---- Docked AI panel state ---- */
static int g_ai_docked = 1;           /* 1=docked (default), 0=floating */
static int g_ai_panel_width = 0;      /* current docked panel width in px, 0=closed */
static int g_ai_target_width = 0;     /* animation target width */
static int g_ai_last_width = 0;       /* remembered width for re-open (resets on app start) */
static int g_ai_anim_from = 0;        /* animation start width (for close: current, open: 0) */
static int g_ai_caret_due = 0;        /* 1: scroll the message box to its caret after the slide */
int g_ai_splitter_dragging = 0;
int g_ai_reopen_after_connect = 0; /* reopen AI panel after first session connects */

/* The width the docked panel takes from a client area this wide, 0 when it
 * takes none (closed, or floating). */
int docked_panel_width(int client_w)
{
    if (!g_ai_docked || !g_hwndAiChat || !IsWindowVisible(g_hwndAiChat)) return 0;
    return ai_dock_shown_width(g_ai_panel_width, client_w);
}

/* ---- Acorn watermark state ---- */
static ULONG_PTR g_gdip_token = 0;
static GpImage  *g_acorn_image = NULL;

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

/* Set by WM_SIZE(SIZE_MINIMIZED), cleared by the next WM_SIZE. The window
 * surface does not survive the iconic state, but the renderer's
 * display-buffer shadow does, so the restore repaint would skip every
 * "unchanged" cell and leave the terminal band blank. */
static bool g_iconic;

static AltTap g_alt_tap;   /* a mouse press while Alt is down: its release must not open the menu */


/* Drop the AI panel's pointers into this session before its transport dies.
 * The panel holds a SessionIo * into the Session struct, so it must be
 * cleared BEFORE io.close() -- spec section 2, "EOF and close order". */
void ai_panel_detach(Session *s)
{
    if (s == g_active_session && g_hwndAiChat && IsWindow(g_hwndAiChat)) {
        ai_chat_set_session(g_hwndAiChat, NULL, NULL);
        ai_chat_set_shell_name(g_hwndAiChat, NULL);
    }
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
const char *active_config_path(void)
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

/* Hand the AI panel this session's terminal, transport and shell name in one
 * place, so the three never drift apart. NULL detaches. */
void ai_panel_attach(Session *s)
{
    if (!g_hwndAiChat || !IsWindow(g_hwndAiChat)) return;
    ai_chat_set_session(g_hwndAiChat, s ? s->term : NULL, session_io_ptr(s));
    ai_chat_set_shell_name(g_hwndAiChat,
                           (s && s->shell_name[0]) ? s->shell_name : NULL);
}

/* Reopen the AI panel that was closed for the first session -- the SSH path
 * does this in WM_CONN_DONE, which a local session never reaches. */
void ai_panel_reopen_if_due(const Session *s)
{
    if (g_ai_reopen_after_connect && s == g_active_session) {
        g_ai_reopen_after_connect = 0;
        on_ai_clicked();
    }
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
        if (!window_env_str("USERNAME", user, sizeof(user)))
            (void)snprintf(user, sizeof(user), "%s", "local");
        if (!window_env_str("COMPUTERNAME", machine, sizeof(machine)))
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

void hide_ai_panel(HWND parent) {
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

void on_ai_clicked(void) {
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

/* ---- Cell-snapping helpers ----------------------------------------------- */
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

/* ---- Owner-draw menu for colour-scheme integration ---- */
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
                        window_update_scrollbar(hwnd);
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
                            window_update_scrollbar(hwnd);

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
            window_update_scrollbar(hwnd);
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
            window_update_scrollbar(hwnd);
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
                window_update_scrollbar(hwnd);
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
            window_update_scrollbar(hwnd);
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
