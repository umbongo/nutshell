/* --ui-demo: the canned session and the sample notices. */
#ifdef _WIN32

#include "window_internal.h"
#include <string.h>
#include "resource.h"
#include "ai_gate.h"
#include "voice_gate.h"
#include "ui_demo.h"
#include <errno.h>
#include "themed_button.h"
#include "custom_scrollbar.h"
#include "ai_dock.h"

/* --ui-demo: build a fake "demo" tab with canned terminal output and an AI
 * panel populated from a fixed script -- no SSH, no network, no API key.
 * (Design-System Foundation, spec section 5 / plan task 9.) */
void create_demo_session(HWND hwnd)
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
    if (strcmp(state, "notice-log-failed") == 0)
        PostMessage(hwnd, WM_OPEN_DEMO_NOTICE, 2, 0);
    if (strcmp(state, "notice-warning") == 0)
        PostMessage(hwnd, WM_OPEN_DEMO_NOTICE, 1, 0);
    /* --ui-demo=settings-voice: Settings on the Voice page, posted for the
     * same reason. */
    if (strcmp(state, "settings-voice") == 0)
        PostMessage(hwnd, WM_OPEN_DEMO_SETTINGS_VOICE, 0, 0);
}

/* --ui-demo=notice-info (which 0), notice-warning (which 1) and
 * notice-log-failed (which 2): the sample
 * notices built by the real builders, with a fake report that lists
 * ai_enabled (decided on) and a sample backup name. The action button's
 * result is ignored: nothing opens Settings from a demo. */
void show_demo_notice(HWND hwnd, int which)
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
    } else if (which == 2) {
        const char *const names[1] = { "demo" };
        const int errs[1] = { ENOSPC };
        notice_log_write_failed(&n, names, errs, 1);
    } else {
        notice_invalid(&n, "nutshell.config.bad-20261123-101500");
    }
    (void)notice_dlg_show(hwnd, &n, g_theme);
}

#endif /* _WIN32 */
