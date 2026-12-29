/* The in-memory config: defaults, validation, the known settings keys,
 * creating and freeing, and profile lookup. */
#include "config_internal.h"
#include "ai_prompt.h"
#include "thinking_mode.h"
#include "tool_decision.h"
#include "app_font.h"
#include "voice_speed.h"
#include "xmalloc.h"
#include "secure_zero.h"
#include "settings_entry.h"
#include "settings_help.h"
#include "voice_config.h"
#include "voice_stt.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

/* Settings.rclick_paste as written in the config, indexed by RCLICK_PASTE_*. */
const char *const k_rclick_words[RCLICK_PASTE_COUNT] = {
    "off", "immediate", "hold_250ms", "hold_500ms", "hold_1s"
};

/* ---- Known settings keys -------------------------------------------------- */

/* The keys config_save() writes, in file order (tests/test_config.c compares
 * this table with a saved file). `sh_id` names the Settings help entry whose
 * label the upgrade notice uses; where there is none, a plain label. */
#define CK(key, l0, l1, sh, label) { key, { l0, l1 }, sh, label }
static const ConfigSettingKey k_setting_keys[] = {
    CK("font",                          NULL, NULL, SH_TERMINAL_FONT, NULL),
    CK("ai_font",                       NULL, NULL, SH_AI_FONT, NULL),
    CK("font_size",                     NULL, NULL, SH_FONT_SIZE, NULL),
    CK("scrollback_lines",              NULL, NULL, SH_SCROLLBACK, NULL),
    CK("paste_delay_ms",                NULL, NULL, SH_PASTE_DELAY, NULL),
    CK("logging_enabled",               NULL, NULL, SH_NONE, "Session logging"),
    CK("debug_enabled",                 NULL, NULL, SH_DBG_ENABLE, NULL),
    CK("debug_levels",                  NULL, NULL, SH_NONE, "Debug log levels"),
    CK("debug_include_content",         NULL, NULL, SH_DBG_CONTENT, NULL),
    CK("debug_screenshot",              "debug_issue_screenshot", NULL, SH_DBG_SCREENSHOT, NULL),
    CK("debug_recorder",                NULL, NULL, SH_DBG_RECORDER, NULL),
    CK("debug_recorder_level",          NULL, NULL, SH_NONE, "Debug recorder level"),
    CK("debug_log_dir",                 NULL, NULL, SH_DBG_FOLDER, NULL),
    CK("debug_max_file_mb",             NULL, NULL, SH_DBG_MAX_FILE, NULL),
    CK("debug_max_total_mb",            NULL, NULL, SH_DBG_MAX_TOTAL, NULL),
    CK("log_format",                    NULL, NULL, SH_LOG_FORMAT, NULL),
    CK("log_dir",                       NULL, NULL, SH_LOG_DIR, NULL),
    CK("host_key_verification",         NULL, NULL, SH_NONE, "Host key verification"),
    CK("foreground_colour",             NULL, NULL, SH_NONE, "Foreground colour"),
    CK("background_colour",             NULL, NULL, SH_NONE, "Background colour"),
    CK("colour_scheme",                 NULL, NULL, SH_COLOUR_SCHEME, NULL),
    CK("ai_provider",                   NULL, NULL, SH_AI_PROVIDER, NULL),
    CK("ai_enabled",                    NULL, NULL, SH_AI_ENABLE, NULL),
    CK("ai_custom_url",                 NULL, NULL, SH_AI_BASE_URL, NULL),
    CK("ai_custom_model",               NULL, NULL, SH_AI_MODEL, NULL),
    CK("ai_api_key",                    NULL, NULL, SH_AI_KEY, NULL),
    CK("ai_system_notes",               NULL, NULL, SH_AI_SYSTEM_NOTES, NULL),
    CK("ai_runcmd_mode",                NULL, NULL, SH_AI_RUNCMD_MODE, NULL),
    CK("ai_thinking_mode",              NULL, NULL, SH_AI_THINKING_MODE, NULL),
    CK("ai_fullscreen_typing",          NULL, NULL, SH_AI_FULLSCREEN_TYPING, NULL),
    CK("ai_save_reasoning",             NULL, NULL, SH_AI_SAVE_REASONING, NULL),
    CK("ssh_user_idle_timeout_mins",    NULL, NULL, SH_SSH_IDLE, NULL),
    CK("markdown_render_enabled",       NULL, NULL, SH_AI_MARKDOWN, NULL),
    CK("ai_max_context_lines",          NULL, NULL, SH_AI_CONTEXT_LINES, NULL),
    CK("ai_tool_timeout_sec",           NULL, NULL, SH_AI_TOOL_TIMEOUT, NULL),
    CK("ai_tool_auto_rounds",           NULL, NULL, SH_AI_TOOL_ROUNDS, NULL),
    CK("ai_settings_tool_enabled",      NULL, NULL, SH_AI_SETTINGS_TOOL, NULL),
    CK("auto_connect",                  NULL, NULL, SH_AUTOCONNECT, NULL),
    CK("auto_connect_session",          NULL, NULL, SH_AUTOCONNECT_SESSION, NULL),
    CK("paste_confirm",                 NULL, NULL, SH_PASTE_CONFIRM, NULL),
    CK("clear_erases_scrollback",       NULL, NULL, SH_CLEAR_SCROLLBACK, NULL),
    CK("alt_screen_wheel",              NULL, NULL, SH_ALT_WHEEL, NULL),
    CK("rclick_paste",                  NULL, NULL, SH_RCLICK_PASTE, NULL),
    CK("open_session_manager_at_start", NULL, NULL, SH_SESSION_MGR_STARTUP, NULL),
    CK("ai_policy_default",             "ai_auto_approve_mode", "ai_auto_approve_default",
                                        SH_AI_POLICY_ALLOWED, NULL),
    CK("voice_enabled",                 NULL, NULL, SH_VOICE_ENABLE, "Voice"),
    CK("voice_stt_use_ai",              NULL, NULL, SH_VOICE_STT_USE_AI, "Voice: use the AI assistant's provider"),
    CK("voice_stt_provider",            NULL, NULL, SH_VOICE_STT_PROVIDER, "Voice: provider"),
    CK("voice_stt_url",                 NULL, NULL, SH_VOICE_STT_URL, "Voice: server address"),
    CK("voice_stt_model",               NULL, NULL, SH_VOICE_STT_MODEL, "Voice: speech-to-text model"),
    CK("voice_stt_live_model",          NULL, NULL, SH_VOICE_STT_LIVE_MODEL, "Voice: live text model"),
    CK("voice_stt_language",            NULL, NULL, SH_VOICE_LANGUAGE, "Voice: language"),
    CK("stt_api_key",                   NULL, NULL, SH_VOICE_STT_KEY, "Voice: API key"),
    CK("voice_input_device",            NULL, NULL, SH_VOICE_DEVICE, "Voice: microphone"),
    CK("voice_input_device_name",       NULL, NULL, SH_VOICE_DEVICE, "Voice: microphone name"),
    CK("voice_mic_gain_db",             NULL, NULL, SH_VOICE_MIC_GAIN, "Voice: microphone gain"),
    CK("voice_ptt_key",                 NULL, NULL, SH_VOICE_PTT_KEY, "Voice: talk key"),
    CK("voice_ptt_mode",                NULL, NULL, SH_VOICE_PTT_MODE, "Voice: talk key works by"),
    CK("voice_mic_delay_ms",            NULL, NULL, SH_VOICE_MIC_DELAY, "Voice: mic start delay"),
    CK("voice_auto_send",               NULL, NULL, SH_VOICE_AUTO_SEND, "Voice: send when I finish speaking"),
    CK("voice_mode",                    NULL, NULL, SH_VOICE_MODE, "Voice: when I finish speaking"),
    CK("voice_pause_ms",                NULL, NULL, SH_VOICE_PAUSE, "Voice: pause before sending"),
    CK("voice_conv_mute_speaking",      NULL, NULL, SH_VOICE_MUTE_SPEAKING, "Voice: mute the microphone during replies"),
    CK("voice_windows_voice",           NULL, NULL, SH_VOICE_WIN_VOICE, "Voice: Windows voice"),
    CK("voice_windows_voice_name",      NULL, NULL, SH_VOICE_WIN_VOICE_NAME, "Voice: Windows voice name"),
    CK("voice_speech_engine",           NULL, NULL, SH_VOICE_SPEECH, "Voice: who reads aloud"),
    CK("voice_tts_provider",            NULL, NULL, SH_VOICE_TTS_PROVIDER, "Voice: read aloud with"),
    CK("voice_tts_url",                 NULL, NULL, SH_VOICE_TTS_URL, "Voice: reading server address"),
    CK("voice_tts_base",                NULL, NULL, SH_VOICE_TTS_BASE, "Voice: reading base address"),
    CK("tts_api_key",                   NULL, NULL, SH_VOICE_TTS_KEY, "Voice: reading API key"),
    CK("voice_ai_voice",                NULL, NULL, SH_VOICE_AI_VOICE, "Voice: provider's voice"),
    CK("voice_speed",                   NULL, NULL, SH_VOICE_SPEED, "Voice: speed"),
    CK("voice_ai_tts_model",            NULL, NULL, SH_VOICE_AI_MODEL, "Voice: reading model"),
    CK("voice_ai_style",                NULL, NULL, SH_VOICE_AI_STYLE, "Voice: accent and style"),
};
#undef CK

const ConfigSettingKey *config_setting_keys(size_t *count)
{
    if (count) *count = sizeof(k_setting_keys) / sizeof(k_setting_keys[0]);
    return k_setting_keys;
}

/* ---- Public API ----------------------------------------------------------- */

void settings_validate(Settings *s)
{
    if (!s) return;
    if (s->font[0] == '\0') {
        (void)snprintf(s->font, sizeof(s->font), "%s", APP_FONT_DEFAULT);
    }
    if (s->ai_font[0] == '\0') {
        (void)snprintf(s->ai_font, sizeof(s->ai_font), "%s", APP_FONT_AI_DEFAULT);
    }
    s->font_size = app_font_snap_size(s->font_size);
    if (s->scrollback_lines < SETTINGS_SCROLLBACK_MIN)
        s->scrollback_lines = SETTINGS_SCROLLBACK_MIN;
    if (s->scrollback_lines > SETTINGS_SCROLLBACK_MAX)
        s->scrollback_lines = SETTINGS_SCROLLBACK_MAX;
    if (s->paste_delay_ms < 0)    s->paste_delay_ms = 0;
    if (s->paste_delay_ms > 5000) s->paste_delay_ms = 5000;
    if (s->ai_runcmd_mode != AI_RUNCMD_ON && s->ai_runcmd_mode != AI_RUNCMD_OFF)
        s->ai_runcmd_mode = AI_RUNCMD_AUTO;
    if (s->ai_thinking_mode < THINK_PREF_AUTO || s->ai_thinking_mode > THINK_PREF_MAX)
        s->ai_thinking_mode = THINK_PREF_AUTO;
    s->ai_fullscreen_typing = s->ai_fullscreen_typing ? 1 : 0;
    if (s->ai_save_reasoning != AI_SAVE_REASONING_YES &&
        s->ai_save_reasoning != AI_SAVE_REASONING_NO)
        s->ai_save_reasoning = AI_SAVE_REASONING_ASK;
    if (s->ai_max_context_lines < 1)     s->ai_max_context_lines = 1;
    if (s->ai_max_context_lines > 50000) s->ai_max_context_lines = 50000;
    /* 0 = never expire; 1..14 and negatives take the 15 s floor */
    if (s->ai_tool_timeout_sec != AI_TOOL_TIMEOUT_SEC_NEVER &&
        s->ai_tool_timeout_sec < AI_TOOL_TIMEOUT_SEC_MIN) s->ai_tool_timeout_sec = AI_TOOL_TIMEOUT_SEC_MIN;
    if (s->ai_tool_timeout_sec > AI_TOOL_TIMEOUT_SEC_MAX) s->ai_tool_timeout_sec = AI_TOOL_TIMEOUT_SEC_MAX;
    /* 0 and negatives take the floor of 1, above 20 the ceiling */
    s->ai_tool_auto_rounds = ai_tool_rounds_clamp(s->ai_tool_auto_rounds);
    s->ai_settings_tool_enabled = s->ai_settings_tool_enabled ? 1 : 0;
    if (s->ssh_user_idle_timeout_mins < 0)     s->ssh_user_idle_timeout_mins = 0;
    if (s->ssh_user_idle_timeout_mins > 10080) s->ssh_user_idle_timeout_mins = 10080;
    if (s->auto_connect != 0) s->auto_connect = 1;
    if (s->paste_confirm != 0) s->paste_confirm = 1;
    if (s->clear_erases_scrollback != 0) s->clear_erases_scrollback = 1;
    if (s->alt_screen_wheel != ALT_WHEEL_ARROWS) s->alt_screen_wheel = ALT_WHEEL_NOTHING;
    if (s->rclick_paste < RCLICK_PASTE_OFF || s->rclick_paste >= RCLICK_PASTE_COUNT)
        s->rclick_paste = RCLICK_PASTE_HOLD_250;
    if (s->open_session_manager_at_start != 0) s->open_session_manager_at_start = 1;
    cmd_policy_clamp(&s->ai_policy_default);
    /* A retired OpenAI speech model loads as its replacement. Done once the
     * whole object is read: when the assistant's provider transcribes, the
     * model is that provider's, not voice_stt_provider's. */
    {
        const char *eff = voice_stt_by_assistant(s) ? s->ai_provider : s->voice_stt_provider;
        voice_stt_model_migrate(eff, s->voice_stt_model,
                                s->voice_stt_model, sizeof(s->voice_stt_model));
    }
    voice_settings_validate(s);
    /* debug log */
    s->debug_enabled = s->debug_enabled ? 1 : 0;
    for (int i = 0; i < (int)DLOG_CAT_COUNT; i++)
        if (s->debug_levels[i] >= (unsigned char)DLOG_LVL_COUNT) s->debug_levels[i] = (unsigned char)DLOG_DEFAULT_LEVEL;
    if (s->debug_recorder_level >= (unsigned char)DLOG_LVL_COUNT) s->debug_recorder_level = (unsigned char)DLOG_LVL_TRACE;
    s->debug_include_content = s->debug_include_content ? 1 : 0;
    s->debug_screenshot = s->debug_screenshot ? 1 : 0;
    s->debug_recorder = s->debug_recorder ? 1 : 0;
    if (s->debug_log_dir[0] == '\0') (void)snprintf(s->debug_log_dir, sizeof(s->debug_log_dir), "logs");
    if (s->debug_max_file_mb < 1)    s->debug_max_file_mb = 1;
    if (s->debug_max_file_mb > 100)  s->debug_max_file_mb = 100;
    if (s->debug_max_total_mb < 5)    s->debug_max_total_mb = 5;
    if (s->debug_max_total_mb > 5000) s->debug_max_total_mb = 5000;
}

void config_default_settings(Settings *s)
{
    memset(s, 0, sizeof(*s));
    field_copy(s->font,                 sizeof(s->font),                 APP_FONT_DEFAULT);
    field_copy(s->ai_font,              sizeof(s->ai_font),              APP_FONT_AI_DEFAULT);
    s->font_size        = APP_FONT_DEFAULT_SIZE;
    s->scrollback_lines = SETTINGS_SCROLLBACK_DEFAULT;
    s->paste_delay_ms   = 350;
    s->logging_enabled  = 0;
    s->debug_terminal   = 0;
    s->debug_enabled    = 0;
    for (int i = 0; i < (int)DLOG_CAT_COUNT; i++) s->debug_levels[i] = (unsigned char)DLOG_DEFAULT_LEVEL;
    s->debug_include_content = 0;
    s->debug_screenshot = 0;
    s->debug_recorder   = 1;
    s->debug_recorder_level = (unsigned char)DLOG_LVL_TRACE;
    field_copy(s->debug_log_dir, sizeof(s->debug_log_dir), "logs");
    s->debug_max_file_mb  = 10;
    s->debug_max_total_mb = 50;
    field_copy(s->log_format,           sizeof(s->log_format),           "%Y-%m-%d_%H-%M-%S");
    field_copy(s->host_key_verification,sizeof(s->host_key_verification),"tofu");
    field_copy(s->foreground_colour,    sizeof(s->foreground_colour),    "#E0E0E0");
    field_copy(s->background_colour,    sizeof(s->background_colour),    "#121212");
    field_copy(s->colour_scheme,        sizeof(s->colour_scheme),        "Onyx Synapse");
    field_copy(s->ai_provider,          sizeof(s->ai_provider),          AI_DEFAULT_PROVIDER);
    /* ai_api_key defaults to empty (already zeroed by memset) */
    s->ai_runcmd_mode = AI_RUNCMD_AUTO;
    s->ai_thinking_mode = THINK_PREF_AUTO;
    s->ai_fullscreen_typing = 1;
    s->ai_save_reasoning = AI_SAVE_REASONING_ASK;
    s->ssh_user_idle_timeout_mins = 0;
    s->markdown_render_enabled = 1;
    s->ai_max_context_lines = 1000;
    s->ai_tool_timeout_sec = AI_TOOL_TIMEOUT_SEC_DEFAULT;
    s->ai_tool_auto_rounds = AI_TOOL_ROUNDS_DEFAULT;
    s->ai_settings_tool_enabled = 1;
    s->auto_connect = 0;
    /* auto_connect_session defaults to empty (already zeroed by memset) */
    s->paste_confirm = 1;
    s->clear_erases_scrollback = 1;
    s->alt_screen_wheel = ALT_WHEEL_NOTHING;
    s->rclick_paste = RCLICK_PASTE_HOLD_250;
    s->open_session_manager_at_start = 1;
    s->ai_policy_default = cmd_policy_default();
    voice_settings_default(s);
}

Profile *config_profile_new(void)
{
    Profile *p = xcalloc(1u, sizeof(Profile));
    p->port      = 22;
    p->auth_type = AUTH_PASSWORD;
    field_copy(p->kind, sizeof(p->kind), "ssh");
    field_copy(p->platform, sizeof(p->platform), "auto");
    field_copy(p->top_anchor, sizeof(p->top_anchor), "auto");
    return p;
}

void config_profile_free(Profile *p)
{
    if (!p) {
        return;
    }
    /* L-1: use volatile zero so the compiler cannot elide the wipe. */
    volatile char *vp = p->password;
    for (size_t i = 0; i < sizeof(p->password); i++) vp[i] = 0;
    free(p);
}

Config *config_new_default(void)
{
    Config *cfg = xcalloc(1u, sizeof(Config));
    config_default_settings(&cfg->settings);
    vec_init(&cfg->profiles);
    return cfg;
}

void config_free(Config *cfg)
{
    if (!cfg) {
        return;
    }
    size_t n = vec_size(&cfg->profiles);
    for (size_t i = 0u; i < n; i++) {
        config_profile_free((Profile *)vec_get(&cfg->profiles, i));
    }
    vec_free(&cfg->profiles);
    /* Wipe the one secret that lives directly in Settings (profile
     * passwords are wiped by config_profile_free() above already). */
    config_wipe_secrets(&cfg->settings);
    free(cfg);
}

/* ---- Profile lookup ------------------------------------------------------- */

/* ASCII case-insensitive equality (config matching is exact, not prefix). */
static int str_ieq(const char *a, const char *b)
{
    while (*a != '\0' && *b != '\0') {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) {
            return 0;
        }
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

Profile *config_find_profile_by_name(const Config *cfg, const char *name)
{
    if (!cfg || !name || name[0] == '\0') {
        return NULL;
    }
    size_t n = vec_size(&cfg->profiles);
    for (size_t i = 0u; i < n; i++) {
        Profile *p = (Profile *)vec_get(&cfg->profiles, i);
        if (p && p->name[0] != '\0' && str_ieq(p->name, name)) {
            return p;
        }
    }
    return NULL;
}

Profile *config_find_profile_by_host(const Config *cfg, const char *host)
{
    if (!cfg || !host || host[0] == '\0') {
        return NULL;
    }
    size_t n = vec_size(&cfg->profiles);
    for (size_t i = 0u; i < n; i++) {
        Profile *p = (Profile *)vec_get(&cfg->profiles, i);
        if (p && p->host[0] != '\0' && str_ieq(p->host, host)) {
            return p;
        }
    }
    return NULL;
}

Profile *config_find_profile_match(const Config *cfg, const Profile *key)
{
    if (!cfg || !key) {
        return NULL;
    }
    size_t n = vec_size(&cfg->profiles);
    for (size_t i = 0u; i < n; i++) {
        Profile *p = (Profile *)vec_get(&cfg->profiles, i);
        if (p && p->port == key->port &&
            strcmp(p->kind, key->kind) == 0 &&
            strcmp(p->host, key->host) == 0 &&
            strcmp(p->username, key->username) == 0) {
            return p;
        }
    }
    return NULL;
}

int config_profile_as_admin(const Profile *p)
{
    return p && p->run_as_admin && strcmp(p->kind, "local") == 0;
}

int config_ensure_local_profile(Config *cfg)
{
    if (!cfg) {
        return 0;
    }
    size_t n = vec_size(&cfg->profiles);
    for (size_t i = 0u; i < n; i++) {
        Profile *p = (Profile *)vec_get(&cfg->profiles, i);
        if (p && strcmp(p->kind, "local") == 0) {
            return 0;
        }
    }

    Profile *p = config_profile_new();
    field_copy(p->name, sizeof(p->name), "Local shell");
    field_copy(p->kind, sizeof(p->kind), "local");
    vec_insert(&cfg->profiles, 0u, p);
    return 1;
}
