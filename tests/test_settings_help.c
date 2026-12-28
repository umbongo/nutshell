#include "test_framework.h"
#include "settings_help.h"
#include "voice_lang.h"
#include "settings_layout.h"
#include "ns_scale.h"
#include "ns_type.h"
#include "settings_debug.h"
#include "settings_entry.h"
#include "search_providers.h"
#include "cmd_policy.h"
#include "ai_prompt.h"
#include "tool_decision.h"
#include "app_font.h"
#include "config.h"
#include "thinking_mode.h"
#include "dlog_types.h"
#include "voice_config.h"
#include "voice_speed.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- local helpers ---------------------------------------------------- */

/* Writes v with thousands separators: 10080 -> "10,080". */
static void fmt_thousands(int v, char *buf, size_t n)
{
    char raw[32];
    (void)snprintf(raw, sizeof(raw), "%d", v);
    size_t len = strlen(raw);
    size_t o = 0;
    for (size_t i = 0; i < len && o + 2 < n; i++) {
        if (i > 0 && (len - i) % 3 == 0) buf[o++] = ',';
        buf[o++] = raw[i];
    }
    buf[o] = '\0';
}

/* The text after the first "\n\n", up to the "\nDefault: " line when there is
 * one. Returns a pointer into a static buffer; valid until the next call. */
static const char *body_of(const SettingsHelp *e)
{
    static char buf[SETTINGS_HELP_TEXT_MAX + 8];
    const char *p = strstr(e->text, "\n\n");
    if (p == NULL) { buf[0] = '\0'; return buf; }
    p += 2;
    const char *d = strstr(p, "\nDefault: ");
    size_t len = d != NULL ? (size_t)(d - p) : strlen(p);
    if (len >= sizeof(buf)) len = sizeof(buf) - 1;
    memcpy(buf, p, len);
    buf[len] = '\0';
    return buf;
}

static const char *heading_of(const SettingsHelp *e)
{
    return e->title != NULL ? e->title : e->label;
}

/* Debugging level rows, in SH_DBG_LEVEL_RENDER..GENERAL order. */
static const int k_level_cat[6] = {
    DLOG_RENDER, DLOG_TERM, DLOG_AI, DLOG_SSH, DLOG_SHELL, DLOG_GENERAL
};

static int level_index(int id)
{
    return id - (int)SH_DBG_LEVEL_RENDER;
}

static int is_level_id(int id)
{
    return id >= (int)SH_DBG_LEVEL_RENDER && id <= (int)SH_DBG_LEVEL_GENERAL;
}

static int count_substr(const char *s, const char *sub)
{
    int c = 0;
    size_t n = strlen(sub);
    for (const char *p = strstr(s, sub); p != NULL; p = strstr(p + n, sub)) c++;
    return c;
}

/* ---- tests ------------------------------------------------------------ */

#define N(x) { x, #x }
static const struct { SettingsHelpId id; const char *name; } k_names[] = {
    N(SH_COLOUR_SCHEME), N(SH_TERMINAL_FONT), N(SH_FONT_SIZE), N(SH_AI_FONT),
    N(SH_SCROLLBACK), N(SH_PASTE_DELAY), N(SH_PASTE_CONFIRM), N(SH_CLEAR_SCROLLBACK), N(SH_ALT_WHEEL), N(SH_RCLICK_PASTE),
    N(SH_LOG_DIR), N(SH_LOG_FORMAT),
    N(SH_SSH_IDLE),
    N(SH_SESSION_MGR_STARTUP), N(SH_AUTOCONNECT), N(SH_AUTOCONNECT_SESSION),
    N(SH_AI_ENABLE), N(SH_AI_PROVIDER), N(SH_AI_KEY), N(SH_AI_MODEL), N(SH_AI_REFRESH), N(SH_AI_BASE_URL),
    N(SH_AI_RUNCMD_MODE),
    N(SH_AI_CONTEXT_LINES), N(SH_AI_SYSTEM_NOTES), N(SH_AI_MARKDOWN), N(SH_AI_THINKING_MODE), N(SH_AI_FULLSCREEN_TYPING), N(SH_AI_SAVE_REASONING),
    N(SH_AI_POLICY_ALLOWED), N(SH_AI_POLICY_AUTO), N(SH_AI_TOOL_TIMEOUT), N(SH_AI_TOOL_ROUNDS), N(SH_AI_SETTINGS_TOOL),
    N(SH_VOICE_ENABLE), N(SH_VOICE_STT_USE_AI), N(SH_VOICE_STT_PROVIDER), N(SH_VOICE_STT_KEY),
    N(SH_VOICE_STT_URL), N(SH_VOICE_STT_MODEL), N(SH_VOICE_STT_LIVE_MODEL), N(SH_VOICE_LANGUAGE), N(SH_VOICE_LANGUAGE_OTHER), N(SH_VOICE_DEVICE),
    N(SH_VOICE_TEST), N(SH_VOICE_MIC_GAIN), N(SH_VOICE_PTT_KEY), N(SH_VOICE_PTT_KEY_OTHER), N(SH_VOICE_PTT_MODE), N(SH_VOICE_MIC_DELAY),
    N(SH_VOICE_AUTO_SEND),
    N(SH_VOICE_MODE), N(SH_VOICE_PAUSE), N(SH_VOICE_MUTE_SPEAKING), N(SH_VOICE_WIN_VOICE), N(SH_VOICE_WIN_VOICE_NAME),
    N(SH_VOICE_SPEECH), N(SH_VOICE_TTS_PROVIDER), N(SH_VOICE_TTS_URL), N(SH_VOICE_TTS_BASE), N(SH_VOICE_TTS_KEY),
    N(SH_VOICE_AI_VOICE), N(SH_VOICE_SPEED), N(SH_VOICE_AI_MODEL), N(SH_VOICE_AI_STYLE), N(SH_VOICE_PLAY_SAMPLE),
    N(SH_VOICE_STT_CHECK), N(SH_VOICE_TTS_CHECK), N(SH_VOICE_PLAY_AI_VOICE), N(SH_VOICE_DIFFERENT),
    N(SH_VOICE_ADVANCED),
    N(SH_AI_WEB_FETCH), N(SH_AI_SEARCH), N(SH_AI_SEARCH_URL), N(SH_AI_MAX_RESULTS),
    N(SH_DBG_ENABLE), N(SH_DBG_LEVEL_RENDER), N(SH_DBG_LEVEL_TERM), N(SH_DBG_LEVEL_AI),
    N(SH_DBG_LEVEL_SSH), N(SH_DBG_LEVEL_SHELL), N(SH_DBG_LEVEL_GENERAL),
    N(SH_DBG_RECORDER), N(SH_DBG_SCREENSHOT), N(SH_DBG_CONTENT), N(SH_DBG_FOLDER),
    N(SH_DBG_BROWSE), N(SH_DBG_OPEN), N(SH_DBG_MAX_FILE), N(SH_DBG_MAX_TOTAL), N(SH_DBG_USAGE),
    N(SH_DBG_CURRENT)
};
#undef N

int test_settings_help_table_matches_enum(void) {
    TEST_BEGIN();
    size_t n = 0;
    const SettingsHelp *t = settings_help_table(&n);
    ASSERT_NOT_NULL(t);
    ASSERT_EQ(n, (size_t)SH_COUNT);
    ASSERT_EQ(SH_COUNT, 92);
    ASSERT_EQ(sizeof(k_names) / sizeof(k_names[0]), (size_t)SH_COUNT);
    ASSERT_NOT_NULL(settings_help_table(NULL));
    if (t != NULL && n == (size_t)SH_COUNT) {
        for (size_t i = 0; i < n; i++) {
            ASSERT_EQ(t[i].id, (SettingsHelpId)i);
            ASSERT_NOT_NULL(t[i].name);
            if (t[i].name != NULL) ASSERT_STR_EQ(t[i].name, k_names[i].name);
            ASSERT_EQ(k_names[i].id, (SettingsHelpId)i);
        }
    }
    TEST_END();
}

int test_settings_help_get_out_of_range(void) {
    TEST_BEGIN();
    const SettingsHelp *t = settings_help_table(NULL);
    ASSERT_NULL(settings_help_get((int)SH_NONE));
    ASSERT_NULL(settings_help_get((int)SH_COUNT));
    ASSERT_NULL(settings_help_get(-5));
    ASSERT_TRUE(settings_help_get((int)SH_DBG_CURRENT) == &t[SH_DBG_CURRENT]);
    ASSERT_TRUE(settings_help_get((int)SH_COLOUR_SCHEME) == &t[SH_COLOUR_SCHEME]);
    TEST_END();
}

/* The Voice page words the provider's rows and the reading provider's alike;
 * only one of each pair shows, or they sit in separate blocks. */
static int twin_label(const char *label)
{
    static const char *const k[] = { "API key:", "Voice:", "Reading server address:",
                                     "Check", "Play" };
    for (size_t i = 0; i < sizeof k / sizeof k[0]; i++)
        if (strcmp(label, k[i]) == 0) return 1;
    return 0;
}

int test_settings_help_labels_and_pages(void) {
    TEST_BEGIN();
    size_t n = 0;
    const SettingsHelp *t = settings_help_table(&n);
    int per_page[SETTINGS_PAGE_COUNT];
    for (int p = 0; p < SETTINGS_PAGE_COUNT; p++) per_page[p] = 0;
    int prev_nav = -1;
    for (size_t i = 0; i < n; i++) {
        ASSERT_NOT_NULL(t[i].label);
        if (t[i].label == NULL) continue;
        ASSERT_TRUE(t[i].label[0] != '\0');
        ASSERT_TRUE(t[i].page >= SETTINGS_PAGE_APPEARANCE && t[i].page < SETTINGS_PAGE_COUNT);
        if (t[i].page < SETTINGS_PAGE_APPEARANCE || t[i].page >= SETTINGS_PAGE_COUNT) continue;
        per_page[t[i].page]++;
        for (size_t j = 0; j < i; j++) {
            if (t[j].page == t[i].page && t[j].label != NULL
                && strcmp(t[j].label, t[i].label) == 0 && !twin_label(t[i].label)) {
                printf("  duplicate label on page %d: \"%s\"\n", t[i].page, t[i].label);
                ASSERT_TRUE(0);
            }
        }
        int nav = settings_nav_index_of_page(t[i].page);
        ASSERT_TRUE(nav >= 0);
        ASSERT_TRUE(nav >= prev_nav);
        prev_nav = nav;
    }
    for (int p = SETTINGS_PAGE_APPEARANCE; p <= SETTINGS_PAGE_DEBUG; p++) {
        if (per_page[p] < 1) printf("  page %d has no entry\n", p);
        ASSERT_TRUE(per_page[p] >= 1);
    }
    ASSERT_EQ(per_page[SETTINGS_PAGE_ABOUT], 0);
    TEST_END();
}

int test_settings_help_text_shape(void) {
    TEST_BEGIN();
    size_t n = 0;
    const SettingsHelp *t = settings_help_table(&n);
    for (size_t i = 0; i < n; i++) {
        const SettingsHelp *e = &t[i];
        if (e->text == NULL) { ASSERT_NOT_NULL(e->text); continue; }
        int ok = 1;
        const char *h = heading_of(e);
        size_t hl = strlen(h);
        if (strncmp(e->text, h, hl) != 0 || e->text[hl] != '\n' || e->text[hl + 1] != '\n') {
            printf("  %s: first line is not the heading\n", e->name);
            ok = 0;
        }
        size_t len = strlen(e->text);
        if (len > SETTINGS_HELP_TEXT_MAX) {
            printf("  %s: %zu bytes, over %d\n", e->name, len, SETTINGS_HELP_TEXT_MAX);
            ok = 0;
        }
        const char *body = body_of(e);
        if (strlen(body) < 100) { printf("  %s: body under 100 bytes\n", e->name); ok = 0; }
        for (size_t k = 0; k < len; k++) {
            unsigned char c = (unsigned char)e->text[k];
            if (!((c >= 0x20 && c <= 0x7E) || c == '\n')) {
                printf("  %s: byte 0x%02X at %zu\n", e->name, c, k);
                ok = 0;
                break;
            }
        }
        if (strstr(e->text, "  ") != NULL) { printf("  %s: double space\n", e->name); ok = 0; }
        if (strstr(e->text, " \n") != NULL) { printf("  %s: trailing space\n", e->name); ok = 0; }
        if (len == 0 || e->text[len - 1] != '.') { printf("  %s: no final period\n", e->name); ok = 0; }
        if (e->kind == SH_KIND_SETTING) {
            int sentences = count_substr(body, ". ") + 1;
            int cap = e->id == SH_VOICE_TTS_BASE ? 8 : 6;
            if (sentences < 2 || sentences > cap) {
                printf("  %s: %d sentences\n", e->name, sentences);
                ok = 0;
            }
            if (e->default_text == NULL) { printf("  %s: no default_text\n", e->name); ok = 0; }
        } else {
            if (e->default_text != NULL) { printf("  %s: default_text on non-setting\n", e->name); ok = 0; }
            if (strstr(e->text, "\nDefault: ") != NULL) { printf("  %s: Default line on non-setting\n", e->name); ok = 0; }
        }
        ASSERT_TRUE(ok);
    }
    TEST_END();
}

/* The default of each setting, rendered from a Settings the way the table
 * writes it. Returns 0 for an id the test does not know. */
static int render_default(const Settings *s, int id, char *out, size_t n)
{
    const char *str = NULL;
    switch (id) {
    case SH_COLOUR_SCHEME:        str = s->colour_scheme; break;
    case SH_TERMINAL_FONT:        str = s->font; break;
    case SH_AI_FONT:              str = s->ai_font; break;
    case SH_LOG_DIR:              str = s->log_dir; break;
    case SH_LOG_FORMAT:           str = s->log_format; break;
    case SH_AUTOCONNECT_SESSION:  str = s->auto_connect_session; break;
    case SH_AI_PROVIDER:          str = s->ai_provider; break;
    case SH_AI_KEY:               str = s->ai_api_key; break;
    case SH_AI_MODEL:             str = s->ai_custom_model; break;
    case SH_AI_BASE_URL:          str = s->ai_custom_url; break;
    case SH_AI_SYSTEM_NOTES:      str = s->ai_system_notes; break;
    case SH_AI_SEARCH_URL:        str = s->ai_search_url; break;
    case SH_VOICE_STT_PROVIDER:   str = s->voice_stt_provider; break;
    case SH_VOICE_STT_KEY:        str = s->stt_api_key; break;
    case SH_VOICE_STT_URL:        str = s->voice_stt_url; break;
    case SH_VOICE_TTS_URL:
        (void)snprintf(out, n, "%s", s->voice_tts_url[0] != '\0' ? s->voice_tts_url : "none");
        return 1;
    case SH_VOICE_TTS_BASE:
        (void)snprintf(out, n, "%s",
                       s->voice_tts_base[0] != '\0' ? s->voice_tts_base : "the provider's default");
        return 1;
    case SH_VOICE_AI_STYLE:
        (void)snprintf(out, n, "%s", s->voice_ai_style[0] != '\0' ? s->voice_ai_style : "none");
        return 1;
    case SH_VOICE_TTS_KEY:
        (void)snprintf(out, n, "%s", s->tts_api_key[0] != '\0' ? s->tts_api_key
            : "none; the voice key is used when the provider is the same");
        return 1;
    case SH_VOICE_AI_VOICE:
        (void)snprintf(out, n, "%s", s->voice_ai_voice[0] != '\0' ? s->voice_ai_voice
            : "the provider's default");
        return 1;
    case SH_VOICE_AI_MODEL:
        (void)snprintf(out, n, "%s", s->voice_ai_tts_model[0] != '\0' ? s->voice_ai_tts_model
            : "the provider's default");
        return 1;
    case SH_VOICE_SPEECH:
        (void)snprintf(out, n, "%s", s->voice_speech_engine == VOICE_SPEECH_AI
                       ? "your provider's voice" : "the Windows voice");
        return 1;
    case SH_VOICE_TTS_PROVIDER:                 /* a new tick starts at the engine in use */
        (void)snprintf(out, n, "%s", s->voice_speech_engine == VOICE_SPEECH_AI
                       ? s->voice_tts_provider : "the Windows voice");
        return 1;
    case SH_VOICE_STT_MODEL:      str = s->voice_stt_model; break;
    case SH_VOICE_STT_LIVE_MODEL:
        (void)snprintf(out, n, "%s", s->voice_stt_live_model[0] != '\0'
                                     ? s->voice_stt_live_model : "the provider's default");
        return 1;
    case SH_DBG_FOLDER:           str = s->debug_log_dir; break;
    default: break;
    }
    if (str != NULL) {
        (void)snprintf(out, n, "%s", str[0] != '\0' ? str : "empty");
        return 1;
    }
    int num = 0, thousands = 0, isnum = 1;
    switch (id) {
    case SH_SCROLLBACK:        num = s->scrollback_lines; thousands = 1; break;
    case SH_PASTE_DELAY:       num = s->paste_delay_ms; thousands = 1; break;
    case SH_SSH_IDLE:          num = s->ssh_user_idle_timeout_mins; thousands = 1; break;
    case SH_AI_CONTEXT_LINES:  num = s->ai_max_context_lines; thousands = 1; break;
    case SH_AI_TOOL_TIMEOUT:   num = s->ai_tool_timeout_sec; thousands = 1; break;
    case SH_DBG_MAX_TOTAL:     num = s->debug_max_total_mb; thousands = 1; break;
    case SH_FONT_SIZE:         num = s->font_size; break;
    case SH_AI_TOOL_ROUNDS:    num = s->ai_tool_auto_rounds; break;
    case SH_AI_MAX_RESULTS:    num = s->ai_max_search_results; break;
    case SH_VOICE_MIC_DELAY:   num = s->voice_mic_delay_ms; break;
    case SH_DBG_MAX_FILE:      num = s->debug_max_file_mb; break;
    default: isnum = 0; break;
    }
    if (isnum) {
        if (thousands) fmt_thousands(num, out, n);
        else (void)snprintf(out, n, "%d", num);
        return 1;
    }
    int flag = -1;
    switch (id) {
    case SH_PASTE_CONFIRM:        flag = s->paste_confirm; break;
    case SH_CLEAR_SCROLLBACK:     flag = s->clear_erases_scrollback; break;
    case SH_SESSION_MGR_STARTUP:  flag = s->open_session_manager_at_start; break;
    case SH_AUTOCONNECT:          flag = s->auto_connect; break;
    case SH_AI_MARKDOWN:          flag = s->markdown_render_enabled; break;
    case SH_AI_FULLSCREEN_TYPING: flag = s->ai_fullscreen_typing; break;
    case SH_AI_SETTINGS_TOOL:     flag = s->ai_settings_tool_enabled; break;
    case SH_AI_POLICY_AUTO:       flag = cmd_policy_auto_on(s->ai_policy_default); break;
    case SH_AI_WEB_FETCH:         flag = s->ai_web_fetch_enabled; break;
    case SH_DBG_ENABLE:           flag = s->debug_enabled; break;
    case SH_DBG_SCREENSHOT:       flag = s->debug_screenshot; break;
    case SH_DBG_CONTENT:          flag = s->debug_include_content; break;
    default: break;
    }
    if (flag >= 0) {
        (void)snprintf(out, n, "%s", flag ? "on" : "off");
        return 1;
    }
    if (id == SH_AI_ENABLE) {
        (void)snprintf(out, n, "%s", s->ai_enabled ? "On" : "Off");
        return 1;
    }
    if (id == SH_VOICE_ENABLE || id == SH_VOICE_AUTO_SEND || id == SH_VOICE_STT_USE_AI
        || id == SH_VOICE_MUTE_SPEAKING) {
        int on = id == SH_VOICE_ENABLE ? s->voice_enabled
               : id == SH_VOICE_AUTO_SEND ? s->voice_auto_send
               : id == SH_VOICE_MUTE_SPEAKING ? s->voice_conv_mute_speaking
               : s->voice_stt_use_ai;
        (void)snprintf(out, n, "%s", on ? "On" : "Off");
        return 1;
    }
    if (id == SH_VOICE_LANGUAGE || id == SH_VOICE_LANGUAGE_OTHER) {
        int idx = voice_lang_find(s->voice_stt_language);
        const char *v = idx >= 0 ? (id == SH_VOICE_LANGUAGE ? voice_lang_table(NULL)[idx].label : "empty")
                                 : (id == SH_VOICE_LANGUAGE ? "Other" : s->voice_stt_language);
        (void)snprintf(out, n, "%s", v);
        return 1;
    }
    if (id == SH_VOICE_DEVICE) {
        (void)snprintf(out, n, "%s", s->voice_input_device[0] != '\0'
                                     ? s->voice_input_device_name : "Windows default");
        return 1;
    }
    if (id == SH_VOICE_SPEED) {
        voice_speed_label(s->voice_speed, out, n);
        return 1;
    }
    if (id == SH_VOICE_MIC_GAIN) {
        voice_gain_label(s->voice_mic_gain_db, out, n);
        return 1;
    }
    if (id == SH_VOICE_PTT_KEY) {
        (void)snprintf(out, n, "%s", voice_ptt_key_is_other(s->voice_ptt_key) ? "Other"
                                     : voice_ptt_key_label(s->voice_ptt_key));
        return 1;
    }
    if (id == SH_VOICE_PTT_KEY_OTHER) {
        (void)snprintf(out, n, "%s", voice_ptt_key_is_other(s->voice_ptt_key)
                                     ? voice_ptt_key_label(s->voice_ptt_key) : "empty");
        return 1;
    }
    if (id == SH_VOICE_PTT_MODE) {
        (void)snprintf(out, n, "%s", voice_ptt_mode_label(s->voice_ptt_mode));
        return 1;
    }
    if (id == SH_VOICE_MODE) {
        (void)snprintf(out, n, "%s", s->voice_mode == VOICE_MODE_CONVERSATION
                       ? "a hands-free conversation"
                       : "put the words in the message box");
        return 1;
    }
    if (id == SH_VOICE_PAUSE) {
        (void)snprintf(out, n, "%d.%d seconds", s->voice_pause_ms / 1000,
                       s->voice_pause_ms % 1000 / 100);
        return 1;
    }
    if (id == SH_VOICE_WIN_VOICE) {
        (void)snprintf(out, n, "%s", s->voice_windows_voice[0] != '\0'
                       ? s->voice_windows_voice_name
                       : "Automatic (an English (UK) woman's voice if one is installed)");
        return 1;
    }
    if (id == SH_VOICE_WIN_VOICE_NAME) {
        (void)snprintf(out, n, "%s", s->voice_windows_voice_name[0] != '\0'
                       ? s->voice_windows_voice_name : "none, as Automatic is used");
        return 1;
    }
    if (id == SH_AI_RUNCMD_MODE) {
        (void)snprintf(out, n, "%s", s->ai_runcmd_mode == AI_RUNCMD_ON ? "On"
                                     : s->ai_runcmd_mode == AI_RUNCMD_OFF ? "Off" : "Automatic");
        return 1;
    }
    if (id == SH_AI_SAVE_REASONING) {
        (void)snprintf(out, n, "%s", s->ai_save_reasoning == AI_SAVE_REASONING_YES ? "Yes"
                                     : s->ai_save_reasoning == AI_SAVE_REASONING_NO ? "No" : "Ask each time");
        return 1;
    }
    if (id == SH_AI_THINKING_MODE) {
        (void)snprintf(out, n, "%s",
                       s->ai_thinking_mode == THINK_PREF_COLLAPSED ? "Always collapsed"
                       : s->ai_thinking_mode == THINK_PREF_COMPACT ? "Always compact"
                       : s->ai_thinking_mode == THINK_PREF_OPEN ? "Always open"
                       : "Automatic");
        return 1;
    }
    if (id == SH_RCLICK_PASTE) {
        static const char *const lab[] = { "Off", "Immediately", "Hold 250 ms", "Hold 500 ms", "Hold 1 second" };
        (void)snprintf(out, n, "%s", s->rclick_paste >= 0 && s->rclick_paste < 5 ? lab[s->rclick_paste] : "?");
        return 1;
    }
    if (id == SH_ALT_WHEEL) {
        (void)snprintf(out, n, "%s", s->alt_screen_wheel == ALT_WHEEL_ARROWS
                                     ? "Send arrow keys" : "Do nothing");
        return 1;
    }
    if (id == SH_AI_POLICY_ALLOWED) {
        (void)snprintf(out, n, "%s", cmd_policy_stop_label(s->ai_policy_default.allowed));
        return 1;
    }
    if (id == SH_AI_SEARCH) {
        (void)snprintf(out, n, "%s",
                       search_provider_label(search_provider_index(s->ai_search_provider)));
        return 1;
    }
    if (is_level_id(id)) {
        (void)snprintf(out, n, "%s",
                       settings_debug_level_label(s->debug_levels[k_level_cat[level_index(id)]]));
        return 1;
    }
    if (id == SH_DBG_RECORDER) {
        (void)snprintf(out, n, "%s, at %s", s->debug_recorder ? "on" : "off",
                       settings_debug_level_label(s->debug_recorder_level));
        return 1;
    }
    return 0;
}

int test_settings_help_defaults_match_config(void) {
    TEST_BEGIN();
    Settings s;
    config_default_settings(&s);
    size_t n = 0;
    const SettingsHelp *t = settings_help_table(&n);
    for (size_t i = 0; i < n; i++) {
        const SettingsHelp *e = &t[i];
        if (e->kind != SH_KIND_SETTING) continue;
        if (e->text == NULL || e->default_text == NULL) { ASSERT_TRUE(0); continue; }
        /* The text ends with "\nDefault: <default_text>." */
        char tail[512];
        (void)snprintf(tail, sizeof(tail), "\nDefault: %s.", e->default_text);
        size_t tl = strlen(tail), xl = strlen(e->text);
        if (xl < tl || strcmp(e->text + xl - tl, tail) != 0) {
            printf("  %s: text does not end with the default line\n", e->name);
            ASSERT_TRUE(0);
        }
        char want[256];
        if (!render_default(&s, (int)e->id, want, sizeof(want))) {
            printf("  %s: the test has no renderer for this setting\n", e->name);
            ASSERT_TRUE(0);
            continue;
        }
        size_t wl = strlen(want);
        if (strncmp(e->default_text, want, wl) != 0
            || (e->default_text[wl] != '\0' && strncmp(e->default_text + wl, " (", 2) != 0)) {
            printf("  %s: default_text \"%s\" does not start with \"%s\"\n",
                   e->name, e->default_text, want);
            ASSERT_TRUE(0);
        }
    }
    TEST_END();
}

int test_settings_help_model_names_default(void) {
    TEST_BEGIN();
    const SettingsHelp *e = settings_help_get((int)SH_AI_MODEL);
    ASSERT_NOT_NULL(e);
    if (e != NULL) ASSERT_TRUE(strstr(e->text, ai_provider_model("anthropic")) != NULL);
    TEST_END();
}

int test_settings_help_ranges_in_text(void) {
    TEST_BEGIN();
    size_t n = 0;
    const SettingsHelp *t = settings_help_table(&n);
    for (size_t i = 0; i < n; i++) {
        const SettingsHelp *e = &t[i];
        if (e->max <= 0) continue;
        char lo[32], hi[32], want[80];
        if (e->flags & SH_F_THOUSANDS) {
            fmt_thousands(e->min, lo, sizeof(lo));
            fmt_thousands(e->max, hi, sizeof(hi));
        } else {
            (void)snprintf(lo, sizeof(lo), "%d", e->min);
            (void)snprintf(hi, sizeof(hi), "%d", e->max);
        }
        (void)snprintf(want, sizeof(want), "%s to %s", lo, hi);
        if (strstr(body_of(e), want) == NULL) {
            printf("  %s: body lacks \"%s\"\n", e->name, want);
            ASSERT_TRUE(0);
        }
    }
    /* Pin the ranges to the constants the code enforces. */
    const SettingsHelp *e = settings_help_get((int)SH_AI_TOOL_TIMEOUT);
    ASSERT_EQ(e->min, AI_TOOL_TIMEOUT_SEC_MIN);
    ASSERT_EQ(e->max, AI_TOOL_TIMEOUT_SEC_MAX);
    e = settings_help_get((int)SH_AI_TOOL_ROUNDS);
    ASSERT_EQ(e->min, AI_TOOL_ROUNDS_MIN);
    ASSERT_EQ(e->max, AI_TOOL_ROUNDS_MAX);
    e = settings_help_get((int)SH_AI_CONTEXT_LINES);
    ASSERT_EQ(e->max, AI_CONTEXT_LINES_MAX);
    e = settings_help_get((int)SH_DBG_MAX_FILE);
    ASSERT_EQ(e->min, SETTINGS_DEBUG_FILE_MB_MIN);
    ASSERT_EQ(e->max, SETTINGS_DEBUG_FILE_MB_MAX);
    e = settings_help_get((int)SH_DBG_MAX_TOTAL);
    ASSERT_EQ(e->min, SETTINGS_DEBUG_TOTAL_MB_MIN);
    ASSERT_EQ(e->max, SETTINGS_DEBUG_TOTAL_MB_MAX);
    TEST_END();
}

/* The table's ranges for the settings whose limits settings_validate() holds
 * as bare literals: feeding the table's boundary values through it pins the
 * two together. In-range values are kept, values one outside are clamped. */
int test_settings_help_ranges_match_validate(void) {
    TEST_BEGIN();
    const SettingsHelp *sb = settings_help_get((int)SH_SCROLLBACK);
    ASSERT_NOT_NULL(sb);
    if (sb != NULL) {
        ASSERT_EQ(sb->min, SETTINGS_SCROLLBACK_MIN);
        ASSERT_EQ(sb->max, SETTINGS_SCROLLBACK_MAX);
    }
    const SettingsHelp *idle = settings_help_get((int)SH_SSH_IDLE);
    const SettingsHelp *res = settings_help_get((int)SH_AI_MAX_RESULTS);
    ASSERT_NOT_NULL(idle);
    ASSERT_NOT_NULL(res);
    if (idle == NULL || res == NULL) { TEST_END(); }
    Settings s;
    /* Idle Timeout */
    config_default_settings(&s);
    s.ssh_user_idle_timeout_mins = idle->min;
    settings_validate(&s);
    ASSERT_EQ(s.ssh_user_idle_timeout_mins, idle->min);
    s.ssh_user_idle_timeout_mins = idle->max;
    settings_validate(&s);
    ASSERT_EQ(s.ssh_user_idle_timeout_mins, idle->max);
    s.ssh_user_idle_timeout_mins = idle->min - 1;
    settings_validate(&s);
    ASSERT_EQ(s.ssh_user_idle_timeout_mins, idle->min);
    s.ssh_user_idle_timeout_mins = idle->max + 1;
    settings_validate(&s);
    ASSERT_EQ(s.ssh_user_idle_timeout_mins, idle->max);
    /* Max Results */
    s.ai_max_search_results = res->min;
    settings_validate(&s);
    ASSERT_EQ(s.ai_max_search_results, res->min);
    s.ai_max_search_results = res->max;
    settings_validate(&s);
    ASSERT_EQ(s.ai_max_search_results, res->max);
    s.ai_max_search_results = res->min - 1;
    settings_validate(&s);
    ASSERT_EQ(s.ai_max_search_results, res->min);
    s.ai_max_search_results = res->max + 1;
    settings_validate(&s);
    ASSERT_EQ(s.ai_max_search_results, res->max);
    TEST_END();
}

int test_settings_help_keep_entries(void) {
    TEST_BEGIN();
    size_t n = 0;
    const SettingsHelp *t = settings_help_table(&n);
    for (size_t i = 0; i < n; i++) {
        const SettingsHelp *e = &t[i];
        int expect = e->id == SH_SSH_IDLE || e->id == SH_AI_TOOL_TIMEOUT
                  || e->id == SH_AI_TOOL_ROUNDS || e->id == SH_AI_MAX_RESULTS;
        int has = (e->flags & SH_F_KEEP_OUT_OF_RANGE) != 0;
        if (has != expect) printf("  %s: KEEP_OUT_OF_RANGE flag is %d\n", e->name, has);
        ASSERT_EQ(has, expect);
        if (!has) continue;
        ASSERT_TRUE(strstr(body_of(e), "not saved") != NULL);
        int zero_ok = (e->flags & SH_F_ZERO_MEANS_NEVER) != 0;
        int mid = (e->min + e->max) / 2;
        const int cur = 4242;
        ASSERT_EQ(settings_entry_or_keep(1, (unsigned)e->min, e->min, e->max, zero_ok, cur), e->min);
        ASSERT_EQ(settings_entry_or_keep(1, (unsigned)e->max, e->min, e->max, zero_ok, cur), e->max);
        ASSERT_EQ(settings_entry_or_keep(1, (unsigned)mid, e->min, e->max, zero_ok, cur), mid);
        ASSERT_EQ(settings_entry_or_keep(1, (unsigned)e->max + 1u, e->min, e->max, zero_ok, cur), cur);
        if (e->min > 0)
            ASSERT_EQ(settings_entry_or_keep(1, (unsigned)e->min - 1u, e->min, e->max, zero_ok, cur), cur);
        ASSERT_EQ(settings_entry_or_keep(0, (unsigned)mid, e->min, e->max, zero_ok, cur), cur);
    }
    TEST_END();
}

int test_settings_help_font_sizes_and_notes(void) {
    TEST_BEGIN();
    char list[96] = "";
    size_t used = 0;
    for (int i = 0; i < APP_FONT_NUM_SIZES; i++) {
        const char *sep = i == 0 ? "" : (i == APP_FONT_NUM_SIZES - 1 ? " or " : ", ");
        int w = snprintf(list + used, sizeof(list) - used, "%s%d", sep, k_app_font_sizes[i]);
        if (w < 0 || (size_t)w >= sizeof(list) - used) break;
        used += (size_t)w;
    }
    ASSERT_STR_EQ(list, "6, 8, 10, 12, 14, 16, 18 or 20");
    const SettingsHelp *e = settings_help_get((int)SH_FONT_SIZE);
    ASSERT_NOT_NULL(e);
    if (e != NULL) ASSERT_TRUE(strstr(body_of(e), list) != NULL);
    e = settings_help_get((int)SH_AI_SYSTEM_NOTES);
    ASSERT_NOT_NULL(e);
    char notes[32];
    fmt_thousands((int)AI_NOTES_MAX - 1, notes, sizeof(notes));
    ASSERT_STR_EQ(notes, "2,559");
    if (e != NULL) ASSERT_TRUE(strstr(body_of(e), notes) != NULL);
    TEST_END();
}

int test_settings_help_labels_match_sources(void) {
    TEST_BEGIN();
    for (int k = 0; k < 6; k++) {
        const SettingsHelp *e = settings_help_get((int)SH_DBG_LEVEL_RENDER + k);
        ASSERT_NOT_NULL(e);
        if (e == NULL) continue;
        char want[64];
        (void)snprintf(want, sizeof(want), "%s:", settings_debug_cat_label(k_level_cat[k]));
        ASSERT_STR_EQ(e->label, want);
        for (int l = 0; l < DLOG_LVL_COUNT; l++) {
            const char *name = settings_debug_level_label(l);
            if (strstr(e->text, name) == NULL)
                printf("  %s: text lacks level \"%s\"\n", e->name, name);
            ASSERT_TRUE(strstr(e->text, name) != NULL);
        }
    }
    const SettingsHelp *e = settings_help_get((int)SH_AI_POLICY_ALLOWED);
    ASSERT_NOT_NULL(e);
    if (e != NULL)
        for (int i = 0; i < POLICY_STOP_COUNT; i++) {
            if (strstr(e->text, cmd_policy_stop_label(i)) == NULL)
                printf("  Allowed text lacks \"%s\"\n", cmd_policy_stop_label(i));
            ASSERT_TRUE(strstr(e->text, cmd_policy_stop_label(i)) != NULL);
        }
    e = settings_help_get((int)SH_AI_SEARCH);
    ASSERT_NOT_NULL(e);
    if (e != NULL)
        for (int i = 0; i < search_provider_count(); i++) {
            if (strstr(e->text, search_provider_label(i)) == NULL)
                printf("  Search text lacks \"%s\"\n", search_provider_label(i));
            ASSERT_TRUE(strstr(e->text, search_provider_label(i)) != NULL);
        }
    /* gemini and custom get tools with Commands as tool calls On (the
     * Provider and Commands as tool calls tips say so); the Search Engine
     * tip must not claim they get none. */
    if (e != NULL) {
        ASSERT_TRUE(strstr(e->text, "get no tools") == NULL);
        ASSERT_TRUE(strstr(e->text, "Commands as tool calls") != NULL);
    }
    TEST_END();
}

/* ---- source scan ------------------------------------------------------- */

/* Whole file, as bytes; NULL when it cannot be read. */
static char *read_whole(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long len = ftell(f);
    if (len < 0 || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    char *buf = (char *)malloc((size_t)len + 1u);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1u, (size_t)len, f);
    fclose(f);
    buf[got] = '\0';
    return buf;
}

static int is_ident_char(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
           (c >= '0' && c <= '9') || c == '_';
}

/* name occurs in src as a whole identifier (SH_AI_SEARCH must not match
 * inside SH_AI_SEARCH_URL, nor FOO_SH_AI_SEARCH). */
static int has_identifier(const char *src, const char *name)
{
    size_t n = strlen(name);
    for (const char *p = strstr(src, name); p != NULL; p = strstr(p + 1, name)) {
        int before = p == src ? 0 : is_ident_char(p[-1]);
        int after = is_ident_char(p[n]);
        if (!before && !after) return 1;
    }
    return 0;
}

/* Every help id is named in src/ui/settings.c, so every control is created
 * with its id. make test runs from the repository root; run from elsewhere the
 * source is not there and the check skips -- except under CI, where it fails. */
int test_settings_help_every_id_in_settings_c(void) {
    TEST_BEGIN();
    char *src = read_whole("src/ui/settings.c");
    if (!src) {
        const char *ci = getenv("CI");
        if (ci && ci[0]) {
            printf("  src/ui/settings.c not readable from the working directory under CI\n");
            ASSERT_TRUE(0);
        } else {
            printf("  [settings_help] src/ui/settings.c not readable from cwd -- skipping\n");
        }
        TEST_END();
    }
    size_t count = 0;
    const SettingsHelp *tab = settings_help_table(&count);
    ASSERT_NOT_NULL(tab);
    for (size_t i = 0; tab != NULL && i < count; i++) {
        /* Ids whose controls a later Settings UI task adds. Once settings.c
         * names one, its skip must go: no skip can rot silently. */
        /* The last three have no row: the page sets them from Provider and
         * "When I finish speaking". */
        int skipped = tab[i].id == SH_VOICE_WIN_VOICE_NAME || tab[i].id == SH_VOICE_STT_USE_AI ||
                      tab[i].id == SH_VOICE_SPEECH || tab[i].id == SH_VOICE_AUTO_SEND;
        if (skipped) {
            int named = has_identifier(src, tab[i].name);
            if (named) printf("  %s is now in settings.c: remove its skip\n", tab[i].name);
            ASSERT_TRUE(!named);
            continue;
        }
        int found = has_identifier(src, tab[i].name);
        if (!found) printf("  src/ui/settings.c never names %s\n", tab[i].name);
        ASSERT_TRUE(found);
    }
    free(src);
    TEST_END();
}

int test_settings_help_ai_enable_entry(void) {
    TEST_BEGIN();
    const SettingsHelp *e = settings_help_get((int)SH_AI_ENABLE);
    ASSERT_NOT_NULL(e);
    if (e != NULL) {
        ASSERT_EQ(e->page, SETTINGS_PAGE_AI_PROVIDER);
        ASSERT_EQ(e->kind, SH_KIND_SETTING);
        ASSERT_STR_EQ(e->label, "Enable AI assistant");
        ASSERT_STR_EQ(e->default_text, "Off");
        ASSERT_TRUE(strstr(e->text, "\nDefault: Off.") != NULL);
    }
    /* first among the Provider entries */
    ASSERT_EQ(SH_AI_ENABLE + 1, SH_AI_PROVIDER);
    const SettingsHelp *prev = settings_help_get((int)SH_AI_ENABLE - 1);
    ASSERT_NOT_NULL(prev);
    if (prev != NULL) ASSERT_TRUE(prev->page != SETTINGS_PAGE_AI_PROVIDER);
    TEST_END();
}

int test_settings_help_voice_entries(void) {
    TEST_BEGIN();
    for (int id = (int)SH_VOICE_ENABLE; id <= (int)SH_VOICE_ADVANCED; id++) {
        const SettingsHelp *e = settings_help_get(id);
        ASSERT_NOT_NULL(e);
        if (e == NULL) continue;
        ASSERT_EQ(e->page, SETTINGS_PAGE_VOICE);
        ASSERT_EQ(e->kind, (id == (int)SH_VOICE_TEST || id == (int)SH_VOICE_PLAY_SAMPLE ||
                            id >= (int)SH_VOICE_STT_CHECK)
                         ? SH_KIND_ACTION : SH_KIND_SETTING);
    }
    ASSERT_EQ((int)SH_VOICE_WIN_VOICE_NAME - (int)SH_VOICE_ENABLE + 1, 22);
    ASSERT_EQ((int)SH_VOICE_PLAY_SAMPLE - (int)SH_VOICE_ENABLE + 1, 32);
    ASSERT_EQ((int)SH_VOICE_ADVANCED - (int)SH_VOICE_ENABLE + 1, 37);   /* the buttons and tickboxes follow */
    /* between the AI Behaviour and the AI Web entries */
    ASSERT_EQ(settings_help_get((int)SH_VOICE_ENABLE - 1)->page, SETTINGS_PAGE_AI_BEHAVIOUR);
    ASSERT_EQ(settings_help_get((int)SH_VOICE_ADVANCED + 1)->page, SETTINGS_PAGE_AI_WEB);
    const SettingsHelp *e = settings_help_get((int)SH_VOICE_ENABLE);
    ASSERT_STR_EQ(e->label, "Enable voice");
    ASSERT_STR_EQ(e->default_text, "Off");
    e = settings_help_get((int)SH_VOICE_MIC_DELAY);
    ASSERT_EQ(e->min, VOICE_MIC_DELAY_MIN);
    ASSERT_EQ(e->max, VOICE_MIC_DELAY_MAX);
    ASSERT_EQ(e->min, 0);
    ASSERT_EQ(e->max, 400);
    ASSERT_STR_EQ(e->default_text, "150");
    e = settings_help_get((int)SH_VOICE_STT_URL);
    ASSERT_TRUE(strstr(e->text, "base URL") != NULL);
    e = settings_help_get((int)SH_VOICE_MIC_GAIN);
    ASSERT_STR_EQ(e->label, "Microphone gain:");
    ASSERT_STR_EQ(e->default_text, "0 dB");
    ASSERT_EQ(e->min, VOICE_GAIN_MIN_DB);
    ASSERT_EQ(e->max, VOICE_GAIN_MAX_DB);
    ASSERT_EQ((int)SH_VOICE_MIC_GAIN, (int)SH_VOICE_TEST + 1);
    e = settings_help_get((int)SH_VOICE_LANGUAGE);
    ASSERT_STR_EQ(e->default_text, "English (UK)");
    ASSERT_TRUE(strstr(e->text, "Other") != NULL);
    ASSERT_EQ((int)SH_VOICE_LANGUAGE_OTHER, (int)SH_VOICE_LANGUAGE + 1);
    e = settings_help_get((int)SH_VOICE_LANGUAGE_OTHER);
    ASSERT_STR_EQ(e->label, "Other language:");
    ASSERT_STR_EQ(e->default_text, "empty");
    ASSERT_TRUE(strstr(e->text, "cy for Welsh") != NULL);
    e = settings_help_get((int)SH_VOICE_TEST);
    ASSERT_STR_EQ(e->label, "Test");
    ASSERT_NULL(e->default_text);
    TEST_END();
}

int test_settings_help_speech_both_modes(void) {
    TEST_BEGIN();
    const SettingsHelp *e = settings_help_get((int)SH_VOICE_SPEECH);
    ASSERT_TRUE(strstr(e->text, "Conversation mode only") == NULL);
    ASSERT_TRUE(strstr(e->text, "speaker button") != NULL);
    e = settings_help_get((int)SH_VOICE_WIN_VOICE);
    ASSERT_TRUE(strstr(e->text, "speaker button") != NULL);
    e = settings_help_get((int)SH_VOICE_MODE);
    ASSERT_TRUE(strstr(e->text, "speaker button") != NULL);
    TEST_END();
}

int test_settings_help_play_sample(void) {
    TEST_BEGIN();
    const SettingsHelp *e = settings_help_get((int)SH_VOICE_PLAY_SAMPLE);
    ASSERT_NOT_NULL(e);
    if (e != NULL) {
        ASSERT_EQ(e->page, SETTINGS_PAGE_VOICE);
        ASSERT_EQ(e->kind, SH_KIND_ACTION);
        ASSERT_STR_EQ(e->label, "Play");
        ASSERT_NULL(e->default_text);
    }
    TEST_END();
}

int test_settings_help_search_url_says_how_the_query_is_added(void) {
    TEST_BEGIN();
    const SettingsHelp *e = settings_help_get((int)SH_AI_SEARCH_URL);
    ASSERT_NOT_NULL(e);
    if (e != NULL) {
        ASSERT_TRUE(strstr(e->text, "without a query string") == NULL);
        ASSERT_TRUE(strstr(e->text, "q=") != NULL);
        ASSERT_TRUE(strstr(e->text, "after ?") != NULL);
        ASSERT_TRUE(strstr(e->text, "after &") != NULL);
        ASSERT_TRUE(strstr(e->text, "encode") != NULL);
        ASSERT_TRUE(strstr(e->text, "#") != NULL);
        ASSERT_TRUE(strstr(e->text, "spaces are not allowed") != NULL);
        ASSERT_TRUE(strlen(e->text) <= SETTINGS_HELP_TEXT_MAX);
    }
    TEST_END();
}

int test_settings_help_voice_mute_text(void) {
    TEST_BEGIN();
    const SettingsHelp *e = settings_help_get((int)SH_VOICE_MUTE_SPEAKING);
    ASSERT_NOT_NULL(e);
    if (e != NULL) {
        ASSERT_EQ(e->page, SETTINGS_PAGE_VOICE);
        ASSERT_EQ(e->kind, SH_KIND_SETTING);
        ASSERT_STR_EQ(e->label, "Mute the microphone during replies");
        ASSERT_STR_EQ(e->default_text, "Off");
        ASSERT_TRUE(strstr(e->text,
            "While the assistant is speaking, nothing the microphone picks up is used, "
            "so the assistant's own voice cannot interrupt it. Listening starts again "
            "when the reply ends. To interrupt a reply, press the talk key (Right Shift "
            "unless you changed it). Turn this on if replies keep cutting themselves off "
            "on this PC.") != NULL);
        ASSERT_TRUE(strlen(e->text) <= SETTINGS_HELP_TEXT_MAX);
    }
    TEST_END();
}

int test_settings_help_tts_provider_texts(void) {
    TEST_BEGIN();
    const SettingsHelp *e = settings_help_get((int)SH_VOICE_AI_STYLE);
    ASSERT_NOT_NULL(e);
    if (e != NULL) {
        ASSERT_TRUE(strstr(e->text, "gpt-") != NULL);
        ASSERT_TRUE(strstr(e->text, "For Custom, OpenAI and Gemini") != NULL);
        ASSERT_TRUE(strlen(e->text) <= SETTINGS_HELP_TEXT_MAX);
    }
    e = settings_help_get((int)SH_VOICE_TTS_BASE);
    ASSERT_NOT_NULL(e);
    if (e != NULL) ASSERT_TRUE(strstr(e->text, "eastus") != NULL);
    if (e != NULL) ASSERT_TRUE(strstr(e->text, "own endpoint works too") != NULL);
    e = settings_help_get((int)SH_VOICE_TTS_KEY);
    ASSERT_NOT_NULL(e);
    if (e != NULL) {
        ASSERT_TRUE(strstr(e->text, "same base") != NULL);
        ASSERT_TRUE(strlen(e->text) <= SETTINGS_HELP_TEXT_MAX);
    }
    e = settings_help_get((int)SH_VOICE_TTS_BASE);
    e = settings_help_get((int)SH_VOICE_TTS_PROVIDER);
    ASSERT_NOT_NULL(e);
    if (e != NULL) ASSERT_TRUE(strlen(e->text) <= SETTINGS_HELP_TEXT_MAX);
    e = settings_help_get((int)SH_VOICE_AI_VOICE);
    ASSERT_NOT_NULL(e);
    if (e != NULL) {
        ASSERT_TRUE(strstr(e->text, "locale") != NULL);
        ASSERT_TRUE(strstr(e->text, "For Google and Azure the voice name starts with a locale") != NULL);
        ASSERT_TRUE(strstr(e->text, "and so chooses the language.") != NULL);
        ASSERT_TRUE(strstr(e->text, "ElevenLabs takes a voice ID") != NULL);
        ASSERT_TRUE(strlen(e->text) <= SETTINGS_HELP_TEXT_MAX);
    }
    e = settings_help_get((int)SH_VOICE_AI_MODEL);
    ASSERT_NOT_NULL(e);
    if (e != NULL) ASSERT_TRUE(strstr(e->text, "Hidden where the voice name already chooses the model.") != NULL);
    TEST_END();
}

int test_settings_help_alt_wheel_entry(void) {
    TEST_BEGIN();
    const SettingsHelp *e = settings_help_get((int)SH_ALT_WHEEL);
    ASSERT_NOT_NULL(e);
    if (e == NULL) { TEST_END(); }
    ASSERT_EQ(e->page, SETTINGS_PAGE_TERMINAL);
    ASSERT_STR_EQ(e->label, "Wheel in full-screen apps:");
    ASSERT_STR_EQ(e->default_text, "Do nothing");
    ASSERT_TRUE(strstr(e->text, "Do nothing") != NULL);
    ASSERT_TRUE(strstr(e->text, "Send arrow keys") != NULL);
    ASSERT_TRUE(strstr(e->text, "less") != NULL);
    ASSERT_TRUE(strstr(e->text, "screen") != NULL);
    ASSERT_TRUE(strstr(e->text, "Shift") != NULL);
    TEST_END();
}

int test_settings_help_rclick_paste_entry(void) {
    TEST_BEGIN();
    const SettingsHelp *e = settings_help_get((int)SH_RCLICK_PASTE);
    ASSERT_NOT_NULL(e);
    if (e == NULL) { TEST_END(); }
    ASSERT_EQ(e->page, SETTINGS_PAGE_TERMINAL);
    ASSERT_STR_EQ(e->label, "Right-click paste:");
    ASSERT_STR_EQ(e->default_text, "Hold 250 ms");
    ASSERT_TRUE(strstr(e->text, "Shift") != NULL);
    ASSERT_TRUE(strstr(e->text, "Off") != NULL);
    TEST_END();
}

/* The warning under Auto-connect at startup shows only while the box is
 * ticked, and says why it matters. */
int test_settings_autoconnect_warning_rule(void) {
    TEST_BEGIN();
    ASSERT_TRUE(settings_autoconnect_warning_visible(1));
    ASSERT_TRUE(!settings_autoconnect_warning_visible(0));
    const char *w = settings_autoconnect_warning_text();
    ASSERT_NOT_NULL(w);
    ASSERT_TRUE(strstr(w, "Security risk") != NULL);
    ASSERT_TRUE(strstr(w, "without asking") != NULL);
    /* the help entry names the risk too, and the defaults read as decided */
    const SettingsHelp *e = settings_help_get(SH_AUTOCONNECT);
    ASSERT_NOT_NULL(e);
    ASSERT_TRUE(strstr(e->text, "Security risk") != NULL);
    ASSERT_TRUE(strstr(e->text, "Default: off.") != NULL);
    e = settings_help_get(SH_SESSION_MGR_STARTUP);
    ASSERT_NOT_NULL(e);
    ASSERT_TRUE(strstr(e->text, "Default: on.") != NULL);
    TEST_END();
}

/* The warning under Include terminal content is a NOTE row, not a hint: its
 * short help is empty, and its text says what the long help says it adds. */
int test_settings_debug_content_note(void) {
    TEST_BEGIN();
    ASSERT_STR_EQ(settings_help_short(SH_DBG_CONTENT), "");
    const char *w = settings_debug_content_note_text();
    ASSERT_NOT_NULL(w);
    ASSERT_TRUE(strstr(w, "AI commands") != NULL);
    ASSERT_TRUE(strstr(w, "chat") != NULL);
    ASSERT_TRUE(strstr(w, "host names") != NULL);
    ASSERT_TRUE(strstr(w, "on screen") != NULL);
    ASSERT_TRUE(strlen(w) <= SETTINGS_HELP_SHORT_MAX);   /* two caption lines at min_w */
    const SettingsHelp *e = settings_help_get(SH_DBG_CONTENT);
    ASSERT_NOT_NULL(e);
    ASSERT_TRUE(strstr(e->text, "AI commands") != NULL);
    ASSERT_TRUE(strstr(e->text, "host names") != NULL);
    ASSERT_TRUE(strstr(e->text, "never recorded") != NULL);
    TEST_END();
}

int test_settings_help_settings_tool_entry(void) {
    TEST_BEGIN();
    const SettingsHelp *e = settings_help_get((int)SH_AI_SETTINGS_TOOL);
    ASSERT_NOT_NULL(e);
    if (e) {
        ASSERT_EQ((int)e->page, (int)SETTINGS_PAGE_AI_BEHAVIOUR);
        ASSERT_EQ((int)e->kind, (int)SH_KIND_SETTING);
        ASSERT_STR_EQ(e->label, "Let the AI change settings");
        ASSERT_STR_EQ(e->default_text, "on");
        ASSERT_STR_EQ(e->text,
            "Let the AI change settings\n\n"
            "Lets the AI assistant read and change Nutshell's settings when you ask it to. "
            "Changes that let it do more always ask you first. "
            "Off: the assistant is not offered the settings tools at all.\n"
            "Default: on.");
    }
    TEST_END();
}

/* ---- Short help (Task 7) ---- */

int test_settings_help_short_shape(void) {
    TEST_BEGIN();
    size_t n = 0;
    const SettingsHelp *t = settings_help_table(&n);
    int with = 0;
    for (size_t i = 0; i < n; i++) {
        const char *s = settings_help_short((int)t[i].id);
        ASSERT_NOT_NULL(s);
        if (!s || !*s) continue;
        with++;
        size_t len = strlen(s);
        if (len > SETTINGS_HELP_SHORT_MAX || strchr(s, '\n') || strchr(s, '\r')
            || s[len - 1] == '.' || s[len - 1] == ' ' || s[0] == ' ' || strstr(s, ". ")
            || strstr(s, "  "))
            printf("  bad short help for %s: \"%s\"\n", t[i].name, s);
        ASSERT_TRUE(len <= SETTINGS_HELP_SHORT_MAX);
        ASSERT_TRUE(strchr(s, '\n') == NULL && strchr(s, '\r') == NULL);   /* one line */
        ASSERT_TRUE(s[len - 1] != '.');                                    /* no trailing full stop */
        ASSERT_TRUE(s[0] != ' ' && s[len - 1] != ' ');
        ASSERT_TRUE(strstr(s, ". ") == NULL);                              /* one sentence */
        ASSERT_TRUE(strstr(s, "  ") == NULL);
        for (size_t k = 0; k < len; k++)
            ASSERT_TRUE((unsigned char)s[k] >= 0x20 && (unsigned char)s[k] < 0x7f);
        /* A static control reads '&' as an accelerator prefix and eats it. */
        ASSERT_TRUE(strchr(s, '&') == NULL);
        /* Only a setting carries one; actions and read-only lines do not. */
        ASSERT_TRUE(t[i].kind == SH_KIND_SETTING);
        /* It is a hint beside the label, not a copy of it. */
        ASSERT_TRUE(strcmp(s, t[i].label) != 0);
    }
    /* Most settings have one. */
    ASSERT_TRUE(with >= 50);
    TEST_END();
}

int test_settings_help_short_where_the_label_cannot_say_it(void) {
    TEST_BEGIN();
    size_t n = 0;
    const SettingsHelp *t = settings_help_table(&n);
    for (size_t i = 0; i < n; i++) {
        const char *s = settings_help_short((int)t[i].id);
        /* A numeric range is exactly what a label does not say. */
        if (t[i].kind == SH_KIND_SETTING && (t[i].min != 0 || t[i].max != 0)) {
            if (!*s) printf("  ranged setting without short help: %s\n", t[i].name);
            ASSERT_TRUE(*s != '\0');
        }
        /* An action or read-only line has no hint. */
        if (t[i].kind != SH_KIND_SETTING) ASSERT_STR_EQ(s, "");
    }
    TEST_END();
}

int test_settings_help_short_out_of_range_is_empty(void) {
    TEST_BEGIN();
    ASSERT_STR_EQ(settings_help_short((int)SH_NONE), "");
    ASSERT_STR_EQ(settings_help_short((int)SH_COUNT), "");
    ASSERT_STR_EQ(settings_help_short(-9), "");
    ASSERT_STR_EQ(settings_help_short((int)SH_SCROLLBACK),
                  "100 to 50,000 lines; memory is used only as lines are kept");
    TEST_END();
}

/* True when `s` holds `v` as a whole number: digits with optional thousands
 * commas ("50,000"), a leading '-' for a negative, and not part of a decimal
 * ("0.5" holds neither 0 nor 5) or of a longer number. */
static int has_whole_number(const char *s, int v)
{
    size_t n = strlen(s);
    for (size_t i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '9') continue;
        if (i > 0 && ((s[i - 1] >= '0' && s[i - 1] <= '9') || s[i - 1] == '.')) continue;
        int neg = i > 0 && s[i - 1] == '-' && (i == 1 || s[i - 2] == ' ');
        long val = 0;
        size_t k = i;
        while (k < n) {
            if (s[k] >= '0' && s[k] <= '9') { val = val * 10 + (s[k] - '0'); k++; }
            else if (s[k] == ',' && k + 3 < n && s[k + 1] >= '0' && s[k + 1] <= '9'
                     && s[k + 2] >= '0' && s[k + 2] <= '9' && s[k + 3] >= '0' && s[k + 3] <= '9')
                k++;
            else break;
        }
        if (k < n && s[k] == '.' && k + 1 < n && s[k + 1] >= '0' && s[k + 1] <= '9') {
            while (k < n && (s[k] == '.' || (s[k] >= '0' && s[k] <= '9'))) k++;
            i = k;
            continue;
        }
        if ((neg ? -val : val) == (long)v) return 1;
        i = k;
    }
    return 0;
}

int test_settings_help_short_ranges_agree_with_the_range(void) {
    TEST_BEGIN();
    /* A hint that goes with a ranged setting states both ends, each as a whole
     * number (a plain "1" or "0" somewhere else in the sentence does not count). */
    ASSERT_TRUE(has_whole_number("1 to 50,000 lines", 1));
    ASSERT_TRUE(has_whole_number("1 to 50,000 lines", 50000));
    ASSERT_TRUE(!has_whole_number("1 to 50,000 lines", 50));
    ASSERT_TRUE(!has_whole_number("0.5 to 3 seconds", 5));
    ASSERT_TRUE(!has_whole_number("0.5 to 3 seconds", 0));
    ASSERT_TRUE(has_whole_number("0.5 to 3 seconds", 3));
    ASSERT_TRUE(has_whole_number("-12 to 30 dB", -12));
    ASSERT_TRUE(!has_whole_number("-12 to 30 dB", 12));
    ASSERT_TRUE(!has_whole_number("up to 100 MB", 10));
    size_t n = 0;
    const SettingsHelp *t = settings_help_table(&n);
    for (size_t i = 0; i < n; i++) {
        const SettingsHelp *e = &t[i];
        if (e->min == 0 && e->max == 0) continue;
        const char *s = settings_help_short((int)e->id);
        if (!*s) continue;   /* a ranged setting must have one: checked above */
        int has_min = has_whole_number(s, e->min);
        int has_max = has_whole_number(s, e->max);
        if (!has_min) printf("  min %d of %s not in its hint: %s\n", e->min, e->name, s);
        if (!has_max) printf("  max %d of %s not in its hint: %s\n", e->max, e->name, s);
        ASSERT_TRUE(has_min);
        ASSERT_TRUE(has_max);
    }
    TEST_END();
}

/* The narrowest control column the window allows (min_w, with a vertical
 * scrollbar of 17 px at 96 dpi on the page) holds two caption lines of
 * SETTINGS_HELP_SHORT_MAX characters: the caption face averages half its pixel
 * size per character, and wrapping at a word boundary can lose about 4. */
int test_settings_help_short_fits_two_caption_lines(void) {
    TEST_BEGIN();
    static const int dpis[] = { 96, 120, 144, 168, 192 };
    for (int i = 0; i < 5; i++) {
        int d = dpis[i];
        SettingsMetrics m;
        settings_metrics_init(&m, d);
        int usable = m.min_w - m.nav_w - ns_scale(17, d);
        int ctrl_w = usable - (m.pad + settings_label_col_w(&m, usable) + m.gap) - m.pad;
        int char_w = ns_type_font_px(FONT_CAPTION, d, 0) / 2;
        ASSERT_TRUE(char_w > 0);
        int per_line = ctrl_w / char_w;
        int capacity = 2 * per_line - 4;
        if (capacity < SETTINGS_HELP_SHORT_MAX)
            printf("  dpi %d: control column %d px, %d chars a line, capacity %d < %d\n",
                   d, ctrl_w, per_line, capacity, SETTINGS_HELP_SHORT_MAX);
        ASSERT_TRUE(capacity >= SETTINGS_HELP_SHORT_MAX);
        /* The row geometry agrees: a hint's text box is that wide. */
        SettingsPageRow rows[2] = { { SROW_FIELD, 1, { 0, 0, 0, 0, 0 }, 0u },
                                    { SROW_HINT, 2, { 0, 0, 0, 0, 0 }, 0u } };
        SettingsRowGeom g;
        settings_page_row_geom(&m, rows, 2, 1, usable, 0, &g);
        ASSERT_EQ(g.ctrl.w, ctrl_w);
    }
    TEST_END();
}
