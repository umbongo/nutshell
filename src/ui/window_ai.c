/* The AI panel in the main window: docking and slide, the settings tools'
 * host, and the AI feature switched on and off. */
#ifdef _WIN32

#include "window_internal.h"
#include "dlog.h"
#include <string.h>
#include "settings_dlg.h"
#include "ai_gate.h"
#include "voice_win.h"
#include "voice_read_win.h"
#include "cmd_policy.h"
#include "ai_dock.h"
#include "voice_aispeech.h"

HWND g_hwndAiChat = NULL;

/* ---- Docked AI panel state ---- */
int g_ai_docked = 1;           /* 1=docked (default), 0=floating */
int g_ai_panel_width = 0;      /* current docked panel width in px, 0=closed */
int g_ai_target_width = 0;     /* animation target width */
int g_ai_last_width = 0;       /* remembered width for re-open (resets on app start) */
int g_ai_anim_from = 0;        /* animation start width (for close: current, open: 0) */
int g_ai_caret_due = 0;        /* 1: scroll the message box to its caret after the slide */
int g_ai_splitter_dragging = 0;
int g_ai_reopen_after_connect = 0; /* reopen AI panel after first session connects */

/* The width the docked panel takes from a client area this wide, 0 when it
 * takes none (closed, or floating). */
int docked_panel_width(int client_w)
{
    if (!g_ai_docked || !g_hwndAiChat || !IsWindowVisible(g_hwndAiChat)) return 0;
    return ai_dock_shown_width(g_ai_panel_width, client_w);
}

NsAnimList g_anim_list = {0};

/* The window that takes terminal keystrokes is the main window: the terminal
 * click handler (WM_LBUTTONDOWN) reclaims focus with SetFocus(hwnd). If focus
 * sits in the AI panel (or any child of it) move it there. Called as the
 * panel hides: Win32 leaves focus on a hidden child, so without this every
 * key and Enter went to the invisible AI input box. `why` goes to the log. */
void ai_panel_release_focus(HWND hwnd, const char *why)
{
    if (!g_hwndAiChat || !IsWindow(g_hwndAiChat) || !hwnd) return;
    const char *role = ai_chat_focus_role(g_hwndAiChat, GetFocus());
    if (!role) return;
    SetFocus(hwnd);
    DLOG(DLOG_GENERAL, DLOG_DEBUG, g_active_session ? g_active_session->log_id : 0u,
         "ui.focus", "from=%s to=main why=%s", role, why);
}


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
void relayout_main(HWND hwnd)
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

HWND create_ai_chat(HWND parent)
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
void on_ai_dock_toggle(HWND hwnd) {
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

/* Settings (and the --ui-demo override) turn the AI assistant on: load its
 * DLLs and classes once, open the gate, and show the menu items and the tab
 * button. The panel itself is built only when the user opens it. The gate
 * follows Settings.ai_enabled here; the demo override sits beside it. */
void ai_feature_on(HWND hwnd)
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
void ai_feature_off(HWND hwnd)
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

#endif /* _WIN32 */
