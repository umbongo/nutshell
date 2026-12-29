/* The config in use: where it is saved, and what a Settings save puts into
 * effect. */
#ifdef _WIN32

#include "window_internal.h"
#include "dlog.h"
#include <string.h>
#include "settings_dlg.h"
#include "voice_win.h"
#include "app_font.h"
#include "ns_font.h"
#include "themed_button.h"
#include "ns_type.h"
#include "custom_scrollbar.h"
#include "dpi_util.h"
#include "secure_zero.h"

Config *g_config = NULL;

char g_config_path[MAX_PATH]; /* M-8: absolute path resolved at startup */
/* M3: set at startup when nutshell.config exists but this process could not
 * read it (locked by another program or AV, larger than the size limit, a
 * permissions problem) -- as opposed to no file being there at all, the
 * ordinary first-run case. Saving over a file this process merely failed
 * to open would replace the user's real config with defaults for no
 * reason; every save site (this file, session_manager.c, settings.c) is
 * passed an empty config_path instead of g_config_path whenever this is
 * set, which config_save() already refuses to write to (see its own top-of
 * -function comment), so nothing needs to check this flag directly. */
int g_config_save_disabled = 0;

/* Return the directory that contains the running executable. */
void get_exe_dir(char *buf, size_t n)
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
void save_prompted_password(const Profile *session_profile, const char *password)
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

/* Everything a Save in the Settings window puts into effect (the window stays
 * open, and this one disabled behind it), and what the AI's settings tool runs after it changes a setting: the same code, so a change
 * made either way lands the same way. ai_was_enabled is the AI assistant
 * switch before the change (all the old Settings this reads; a copy would
 * duplicate the secrets). The tool can never change ai_enabled, so it passes
 * the current value. */
void apply_settings_now(HWND parent, int ai_was_enabled) {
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
void on_settings_clicked_page(int initial_page) {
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

void on_settings_clicked(void) {
    on_settings_clicked_page(-1);
}

const ThemeColors *ui_current_theme(void)
{
    return g_theme;
}

const Settings *ui_current_settings(void)
{
    return g_config ? &g_config->settings : NULL;
}

#endif /* _WIN32 */
