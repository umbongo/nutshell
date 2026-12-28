/* src/core/ai_settings.c -- the AI settings tool's allow list, never list and
 * value checks. See ai_settings.h. Portable: no windows.h, no call into
 * src/config/loader.c. */
#include "ai_settings.h"
#include "ai_prompt.h"
#include "app_font.h"
#include "voice_speed.h"
#include "log_format.h"
#include "settings_help.h"
#include "ui_theme.h"
#include "voice_config.h"
#include <stddef.h>
#include <stdio.h>
#include <string.h>

/* ---- Enum words and labels ------------------------------------------------ */

static const char *const k_tok_runcmd[]   = { "automatic", "on", "off" };
static const char *const k_lab_runcmd[]   = { "Automatic", "On", "Off" };
static const char *const k_tok_think[]    = { "auto", "collapsed", "compact", "open", "extended" };
static const char *const k_lab_think[]    = { "Automatic", "Always collapsed", "Always compact",
                                              "Always open", "Always extended" };
static const char *const k_tok_reason[]   = { "ask", "yes", "no" };
static const char *const k_lab_reason[]   = { "Ask each time", "Yes", "No" };
static const char *const k_tok_wheel[]    = { "nothing", "arrows" };
static const char *const k_lab_wheel[]    = { "Do nothing", "Send arrow keys" };
static const char *const k_tok_rclick[]  = { "off", "immediate", "hold_250ms", "hold_500ms", "hold_1s" };
static const char *const k_lab_rclick[]  = { "Off", "Immediately", "Hold 250 ms", "Hold 500 ms", "Hold 1 second" };
static const char *const k_tok_search[]   = { "none", "duckduckgo-api", "duckduckgo-html" };
static const char *const k_lab_search[]   = { "None", "DuckDuckGo (API)", "DuckDuckGo (HTML page)" };
/* To none A; to a built-in C. Between the two built-ins is B: that needs the
 * old value, so ai_settings_tier_for() (Task 3) applies it. */
static const AiSettingTier k_tier_search[] = { AIS_TIER_A, AIS_TIER_C, AIS_TIER_C };
static const char *const k_tok_level[]    = { "off", "errors", "info", "debug", "trace" };
static const char *const k_lab_level[]    = { "Off", "Errors", "Info", "Debug", "Trace" };
static const char *const k_tok_pttkey[]   = { "right_shift", "right_ctrl", "f8", "f9" };
static const char *const k_lab_pttkey[]   = { "Right Shift", "Right Ctrl", "F8", "F9" };
static const char *const k_tok_pttmode[]  = { "toggle", "hold" };
static const char *const k_lab_pttmode[]  = { "Press to start and stop", "Hold to talk" };
static const char *const k_tok_vmode[]    = { "dictation", "conversation" };
static const char *const k_lab_vmode[]    = { "Dictation", "Conversation" };
static const char *const k_tok_speech[]   = { "windows", "ai" };
static const char *const k_lab_speech[]   = { "Windows voice", "Provider's voice" };
/* Spec 6.4: to windows B, to ai C (reply text goes to a voice provider). */
static const AiSettingTier k_tier_speech[] = { AIS_TIER_B, AIS_TIER_C };

/* ---- The allow list ------------------------------------------------------- */

#define OFS(f) offsetof(Settings, f)
#define SZ(f)  sizeof(((Settings *)0)->f)

#define E_BOOL(k, sh, own, grp, up, dn, wid, ds, shw, f) \
    { .key = k, .sh_id = sh, .own_label = own, .group = grp, .type = AIS_T_BOOL, \
      .tier_up = up, .tier_down = dn, .widens = wid, .desc = ds, .shows = shw, \
      .off = OFS(f), .width = sizeof(int) }
#define E_INT(k, sh, grp, mn, mx, zero, up, dn, wid, ds, shw, f) \
    { .key = k, .sh_id = sh, .group = grp, .type = AIS_T_INT, .min = mn, .max = mx, \
      .zero_means_never = zero, .tier_up = up, .tier_down = dn, .widens = wid, \
      .desc = ds, .shows = shw, .off = OFS(f), .width = sizeof(int) }
#define E_ENUM(k, sh, own, grp, toks, labs, up, dn, to, ds, shw, f, w) \
    { .key = k, .sh_id = sh, .own_label = own, .group = grp, .type = AIS_T_ENUM, \
      .tokens = toks, .token_labels = labs, \
      .n_tokens = (int)(sizeof(toks) / sizeof((toks)[0])), \
      .tier_up = up, .tier_down = dn, .tier_to = to, .desc = ds, .shows = shw, \
      .off = OFS(f), .width = w, .cap = SZ(f) }
#define E_STR(k, sh, own, grp, ty, up, dn, wid, ds, shw, f) \
    { .key = k, .sh_id = sh, .own_label = own, .group = grp, .type = ty, \
      .tier_up = up, .tier_down = dn, .widens = wid, .desc = ds, .shows = shw, \
      .off = OFS(f), .width = 0, .cap = SZ(f) }

#define A AIS_TIER_A
#define B AIS_TIER_B
#define C AIS_TIER_C

static const AiSettingEntry k_entries[] = {
    /* Appearance and the panel's look */
    E_STR("colour_scheme", SH_COLOUR_SCHEME, NULL, "appearance", AIS_T_THEME, A, A, NULL,
          "The colour theme of the window, the terminal and the AI panel.", NULL, colour_scheme),
    E_STR("font", SH_TERMINAL_FONT, NULL, "appearance", AIS_T_FONT, A, A, NULL,
          "The terminal's font (one of Nutshell's list, installed on this PC).", NULL, font),
    { .key = "font_size", .sh_id = SH_FONT_SIZE, .group = "appearance", .type = AIS_T_INT,
      .min = 6, .max = 20, .discrete = AIS_D_FONT_SIZE, .tier_up = A, .tier_down = A,
      .desc = "The terminal's font size in points; only 6, 8, 10, 12, 14, 16, 18 or 20.",
      .off = OFS(font_size), .width = sizeof(int) },
    E_STR("ai_font", SH_AI_FONT, NULL, "appearance", AIS_T_FONT, A, A, NULL,
          "The AI panel's font (one of Nutshell's list, installed on this PC).",
          "after the panel is undocked or docked again", ai_font),
    E_BOOL("markdown_render_enabled", SH_AI_MARKDOWN, NULL, "appearance", A, A, NULL,
           "Whether the AI's replies are drawn as formatted text (markdown).", NULL,
           markdown_render_enabled),
    E_ENUM("ai_thinking_mode", SH_AI_THINKING_MODE, NULL, "appearance", k_tok_think, k_lab_think,
           A, A, NULL, "How the AI's thinking rows are shown in the panel.", NULL,
           ai_thinking_mode, sizeof(int)),

    /* Terminal, startup and SSH */
    E_INT("scrollback_lines", SH_SCROLLBACK, "terminal", 100, 50000, 0, B, B, NULL,
          "Lines of scrollback kept per tab.", "in tabs opened from now on", scrollback_lines),
    E_INT("paste_delay_ms", SH_PASTE_DELAY, "terminal", 0, 5000, 0, B, B, NULL,
          "Milliseconds of pause between pasted lines.", NULL, paste_delay_ms),
    E_BOOL("paste_confirm", SH_PASTE_CONFIRM, NULL, "terminal", B, C,
           "removes the guard against a pasted multi-line command",
           "Whether Nutshell asks before pasting text with several lines.", NULL, paste_confirm),
    E_BOOL("clear_erases_scrollback", SH_CLEAR_SCROLLBACK, NULL, "terminal", B, B, NULL,
           "Whether a program's clear command (ESC[3J) also erases the scrollback.", NULL,
           clear_erases_scrollback),
    E_ENUM("alt_screen_wheel", SH_ALT_WHEEL, NULL, "terminal", k_tok_wheel, k_lab_wheel, B, B, NULL,
           "What the mouse wheel does in a full-screen program that has no mouse tracking.", NULL,
           alt_screen_wheel, sizeof(int)),
    E_ENUM("rclick_paste", SH_RCLICK_PASTE, NULL, "terminal", k_tok_rclick, k_lab_rclick, B, B, NULL,
           "How a right-click in the terminal pastes: off, immediately, or after the button is held.", NULL,
           rclick_paste, sizeof(int)),
    { .key = "ssh_user_idle_timeout_mins", .sh_id = SH_SSH_IDLE, .group = "terminal",
      .type = AIS_T_INT, .min = 0, .max = 10080, .zero_means_never = 1, .never_is_c = 1,
      .tier_up = B, .tier_down = B,
      .widens = "turns off the idle disconnect, so an unattended SSH session stays open",
      .desc = "Minutes without typing before an SSH session is closed; 0 means never (always asks).",
      .off = OFS(ssh_user_idle_timeout_mins), .width = sizeof(int) },
    E_BOOL("open_session_manager_at_start", SH_SESSION_MGR_STARTUP, NULL, "startup", B, B, NULL,
           "Whether the Session Manager opens when Nutshell starts.", NULL,
           open_session_manager_at_start),
    E_BOOL("auto_connect", SH_AUTOCONNECT, NULL, "startup", C, A,
           "connects a saved session at every launch, without asking",
           "Whether Nutshell connects a saved session by itself at every launch.",
           "at the next launch", auto_connect),
    E_STR("auto_connect_session", SH_AUTOCONNECT_SESSION, NULL, "startup", AIS_T_PROFILE, C, C,
          "chooses which saved session connects at launch",
          "The exact name of the saved session that auto-connect opens.", "at the next launch",
          auto_connect_session),

    /* Logging and debugging */
    E_BOOL("logging_enabled", SH_NONE, "Session logging", "logging", C, B,
           "records every session's output to disk",
           "Whether each session's output is written to a log file.", NULL, logging_enabled),
    E_STR("log_format", SH_LOG_FORMAT, NULL, "logging", AIS_T_LOGFMT, B, B, NULL,
          "The session log's file name, as a date pattern (letters, digits, - _ . space and % codes only).",
          "for log files started from now on", log_format),
    E_BOOL("debug_enabled", SH_DBG_ENABLE, NULL, "debug", C, B,
           "records to disk and gives the AI read_debug_log",
           "Whether the debug log is written.", NULL, debug_enabled),
    E_BOOL("debug_include_content", SH_DBG_CONTENT, NULL, "debug", C, B,
           "puts terminal text, commands and chat into the log the AI can read",
           "Whether the debug log includes terminal text, commands and chat.", NULL,
           debug_include_content),
    E_BOOL("debug_screenshot", SH_DBG_SCREENSHOT, NULL, "debug", C, B,
           "saves screen images to disk",
           "Whether an issue mark also saves a screenshot.", NULL, debug_screenshot),
    E_BOOL("debug_recorder", SH_DBG_RECORDER, NULL, "debug", B, B, NULL,
           "Whether the in-memory recorder behind issue marks is on.", NULL, debug_recorder),
    E_ENUM("debug_recorder_level", SH_NONE, "Debug recorder level", "debug", k_tok_level, k_lab_level,
           B, B, NULL, "The level the in-memory recorder captures.", NULL, debug_recorder_level, 1),
    { .key = "debug_levels", .sh_id = SH_NONE, .own_label = "Debug log levels", .group = "debug",
      .type = AIS_T_LEVELS, .tier_up = B, .tier_down = B,
      .desc = "The debug log's level per category (render, term, ai, ssh, shell, general): off, errors, info, debug or trace.",
      .off = OFS(debug_levels), .width = 1 },
    E_INT("debug_max_file_mb", SH_DBG_MAX_FILE, "debug", 1, 100, 0, B, B, NULL,
          "Megabytes in one debug log file before a new one starts.", NULL, debug_max_file_mb),
    E_INT("debug_max_total_mb", SH_DBG_MAX_TOTAL, "debug", 5, 5000, 0, B, B, NULL,
          "Megabytes the whole debug log folder may hold.", NULL, debug_max_total_mb),

    /* The AI assistant's behaviour */
    E_ENUM("ai_runcmd_mode", SH_AI_RUNCMD_MODE, NULL, "ai", k_tok_runcmd, k_lab_runcmd, B, B, NULL,
           "Whether the AI proposes commands as tool calls: automatic, on or off.", NULL,
           ai_runcmd_mode, sizeof(int)),
    E_INT("ai_max_context_lines", SH_AI_CONTEXT_LINES, "ai", 1, 50000, 0, C, A,
          "sends more of the terminal to the provider with every message",
          "Terminal lines sent to the AI with each message.", NULL, ai_max_context_lines),
    E_INT("ai_tool_timeout_sec", SH_AI_TOOL_TIMEOUT, "ai", 15, 3600, 1, B, B, NULL,
          "Seconds an approval card waits before it expires; 0 means never.", NULL,
          ai_tool_timeout_sec),
    E_INT("ai_tool_auto_rounds", SH_AI_TOOL_ROUNDS, "ai", 1, 20, 0, C, A,
          "allows more automatic tool rounds before a call asks again",
          "Automatic tool rounds before the AI asks again.", NULL, ai_tool_auto_rounds),
    { .key = "ai_policy_default", .sh_id = SH_AI_POLICY_ALLOWED, .group = "ai",
      .type = AIS_T_POLICY, .tier_up = C, .tier_down = A,
      .widens = "makes new sessions start able to run more, or to run it without asking",
      .desc = "The approval level (read, unknown, write, critical) and Auto-approve that new AI sessions start with.",
      .shows = "in sessions started from now on", .off = OFS(ai_policy_default),
      .width = sizeof(CmdPolicy) },
    { .key = "session_approval", .sh_id = SH_NONE,
      .own_label = "Approval level and Auto-approve (this session)", .group = "ai",
      .type = AIS_T_POLICY, .tier_up = C, .tier_down = A,
      .widens = "lets this session run more, or run it without asking",
      .desc = "The displayed session's approval level (read, unknown, write, critical) and Auto-approve.",
      .live = 1 },
    E_BOOL("ai_fullscreen_typing", SH_AI_FULLSCREEN_TYPING, NULL, "ai", C, A,
           "lets the AI type into full-screen programs",
           "Whether queued AI commands also run at a shell prompt on the alternate screen (tmux).",
           NULL, ai_fullscreen_typing),
    E_ENUM("ai_save_reasoning", SH_AI_SAVE_REASONING, NULL, "ai", k_tok_reason, k_lab_reason, B, B,
           NULL, "Whether saving a chat includes the AI's thinking: ask, yes or no.", NULL,
           ai_save_reasoning, sizeof(int)),
    E_STR("ai_custom_model", SH_AI_MODEL, NULL, "ai", AIS_T_MODEL, C, C,
          "sends every later message, with the terminal text, to this model",
          "The model name the AI conversation uses.", "from the next message", ai_custom_model),

    /* Web access */
    E_BOOL("ai_web_fetch_enabled", SH_AI_WEB_FETCH, NULL, "web", C, A,
           "lets the AI fetch web pages it chooses",
           "Whether the AI may fetch web pages.", NULL, ai_web_fetch_enabled),
    { .key = "ai_search_provider", .sh_id = SH_AI_SEARCH, .group = "web", .type = AIS_T_ENUM,
      .tokens = k_tok_search, .token_labels = k_lab_search,
      .n_tokens = (int)(sizeof(k_tok_search) / sizeof(k_tok_search[0])),
      .tier_up = C, .tier_down = C, .tier_to = k_tier_search,
      .widens = "sends your searches to a web search provider (a new network destination)",
      .desc = "The web search provider: none, duckduckgo-api or duckduckgo-html.",
      .off = OFS(ai_search_provider), .width = 0, .cap = SZ(ai_search_provider) },
    E_INT("ai_max_search_results", SH_AI_MAX_RESULTS, "web", 1, 20, 0, B, B, NULL,
          "Search results returned per web search.", NULL, ai_max_search_results),

    /* Voice */
    E_BOOL("voice_enabled", SH_VOICE_ENABLE, NULL, "voice", C, B,
           "turns on the microphone and a voice provider",
           "Whether voice input is on.", NULL, voice_enabled),
    { .key = "voice_speech_engine", .sh_id = SH_VOICE_SPEECH, .group = "voice", .type = AIS_T_ENUM,
      .tokens = k_tok_speech, .token_labels = k_lab_speech,
      .n_tokens = (int)(sizeof(k_tok_speech) / sizeof(k_tok_speech[0])),
      .tier_up = B, .tier_down = B, .tier_to = k_tier_speech,
      .widens = "sends the AI's reply text to a voice provider",
      .desc = "Who speaks the AI's replies: windows or ai (ai needs the reading provider's key in Settings > Voice).",
      .off = OFS(voice_speech_engine), .width = sizeof(int), .cap = SZ(voice_speech_engine) },
    E_ENUM("voice_mode", SH_VOICE_MODE, NULL, "voice", k_tok_vmode, k_lab_vmode, B, B, NULL,
           "Where a transcript goes: dictation or conversation.", NULL, voice_mode, sizeof(int)),
    E_BOOL("voice_auto_send", SH_VOICE_AUTO_SEND, NULL, "voice", B, B, NULL,
           "Whether a transcript is sent as soon as it arrives.", NULL, voice_auto_send),
    E_BOOL("voice_conv_mute_speaking", SH_VOICE_MUTE_SPEAKING, NULL, "voice", B, B, NULL,
           "Whether the microphone is muted while a reply is spoken.", NULL,
           voice_conv_mute_speaking),
    E_ENUM("voice_ptt_key", SH_VOICE_PTT_KEY, NULL, "voice", k_tok_pttkey, k_lab_pttkey, B, B, NULL,
           "The talk key: right_shift, right_ctrl, f8 or f9.", NULL, voice_ptt_key,
           sizeof(int)),
    E_ENUM("voice_ptt_mode", SH_VOICE_PTT_MODE, NULL, "voice", k_tok_pttmode, k_lab_pttmode, B, B,
           NULL, "How the talk key works: press to start and stop, or hold.", NULL, voice_ptt_mode,
           sizeof(int)),
    E_INT("voice_mic_gain_db", SH_VOICE_MIC_GAIN, "voice", VOICE_GAIN_MIN_DB, VOICE_GAIN_MAX_DB, 0,
          B, B, NULL, "Microphone gain in dB.", NULL, voice_mic_gain_db),
    { .key = "voice_speed", .sh_id = SH_VOICE_SPEED, .group = "voice", .type = AIS_T_INT,
      .min = VOICE_SPEED_MIN, .max = VOICE_SPEED_MAX, .discrete = AIS_D_VOICE_SPEED,
      .tier_up = B, .tier_down = B,
      .desc = "How fast replies are read aloud, in percent: 100 is normal.",
      .off = OFS(voice_speed), .width = sizeof(int) },
    E_INT("voice_mic_delay_ms", SH_VOICE_MIC_DELAY, "voice", VOICE_MIC_DELAY_MIN, VOICE_MIC_DELAY_MAX,
          0, B, B, NULL, "Milliseconds before the microphone starts after the key.", NULL,
          voice_mic_delay_ms),
    E_INT("voice_pause_ms", SH_VOICE_PAUSE, "voice", VOICE_PAUSE_MIN_MS, VOICE_PAUSE_MAX_MS, 0, B, B,
          NULL, "Conversation mode: milliseconds of silence that end a turn.", NULL,
          voice_pause_ms),
};
#define N_ENTRIES ((size_t)(sizeof(k_entries) / sizeof(k_entries[0])))

#undef A
#undef B
#undef C

const AiSettingEntry *ai_settings_entries(size_t *n)
{
    if (n) *n = N_ENTRIES;
    return k_entries;
}

const AiSettingEntry *ai_settings_find(const char *key)
{
    if (!key) return NULL;
    for (size_t i = 0; i < N_ENTRIES; i++)
        if (strcmp(k_entries[i].key, key) == 0) return &k_entries[i];
    return NULL;
}

/* ---- The never list ------------------------------------------------------- */

#define PG_PROVIDER  "Settings > AI assistant > Provider"
#define PG_BEHAVIOUR "Settings > AI assistant > Behaviour"
#define PG_VOICE     "Settings > AI assistant > Voice"
#define PG_WEB       "Settings > AI assistant > Web access"

#define R_SECRET   "a secret: the AI never reads or writes keys"
#define R_ENDPOINT "an endpoint or provider: it decides where your conversation, terminal text or voice is sent"
#define R_DEVICE   "a device or voice identifier the AI cannot know or check"

static const AiSettingNever k_never[] = {
    { "ai_api_key",   R_SECRET, PG_PROVIDER },
    { "stt_api_key",  R_SECRET, PG_VOICE },
    { "tts_api_key",  R_SECRET, PG_VOICE },
    { "ai_enabled",
      "turning the assistant off from inside a reply would tear down the panel answering it",
      PG_PROVIDER },
    { "ai_settings_tool_enabled",
      "only you decide whether the AI may change settings", PG_BEHAVIOUR },
    { "ai_provider",  R_ENDPOINT, PG_PROVIDER },
    { "ai_custom_url", R_ENDPOINT, PG_PROVIDER },
    { "ai_search_url", R_ENDPOINT, PG_WEB },
    { "voice_stt_use_ai",      R_ENDPOINT, PG_VOICE },
    { "voice_stt_provider",    R_ENDPOINT, PG_VOICE },
    { "voice_stt_url",         R_ENDPOINT, PG_VOICE },
    { "voice_stt_model",       R_ENDPOINT, PG_VOICE },
    { "voice_stt_live_model",  R_ENDPOINT, PG_VOICE },
    { "voice_tts_provider",    R_ENDPOINT, PG_VOICE },
    { "voice_tts_url",         R_ENDPOINT, PG_VOICE },
    { "voice_tts_base",        R_ENDPOINT, PG_VOICE },
    { "voice_ai_tts_model",    R_ENDPOINT, PG_VOICE },
    { "ai_system_notes",
      "the AI would be writing its own instructions", PG_BEHAVIOUR },
    { "log_dir",
      "a folder the AI chooses to write files into", "Settings > Logging" },
    { "debug_log_dir",
      "a folder the AI chooses to write files into", "Settings > Debugging" },
    { "host_key_verification",
      "it is SSH trust and has no Settings control on purpose",
      "nutshell.config (no Settings control)" },
    { "voice_input_device",       R_DEVICE, PG_VOICE },
    { "voice_input_device_name",  R_DEVICE, PG_VOICE },
    { "voice_windows_voice",      R_DEVICE, PG_VOICE },
    { "voice_windows_voice_name", R_DEVICE, PG_VOICE },
    { "voice_ai_voice",           R_DEVICE, PG_VOICE },
    { "voice_ai_style",
      "free text that is sent to a voice provider", PG_VOICE },
    { "voice_stt_language",       R_DEVICE, PG_VOICE },
    { "foreground_colour",
      "it has no effect: the colour theme owns the terminal's colours",
      "Settings > Appearance > Colour scheme" },
    { "background_colour",
      "it has no effect: the colour theme owns the terminal's colours",
      "Settings > Appearance > Colour scheme" },
};
#define N_NEVER ((size_t)(sizeof(k_never) / sizeof(k_never[0])))

const AiSettingNever *ai_settings_never(size_t *n)
{
    if (n) *n = N_NEVER;
    return k_never;
}

const AiSettingNever *ai_settings_never_find(const char *key)
{
    if (!key) return NULL;
    for (size_t i = 0; i < N_NEVER; i++)
        if (strcmp(k_never[i].key, key) == 0) return &k_never[i];
    return NULL;
}

/* ---- Labels --------------------------------------------------------------- */

/* The Settings labels, trailing ':' dropped, as string literals: nothing is
 * written at run time, so the stream thread and the UI thread may both call
 * ai_settings_label(). A native test compares each with settings_help.c. */
static const struct { const char *key; const char *label; } k_labels[] = {
    { "colour_scheme", "Colour Scheme" },
    { "font", "Terminal Font" },
    { "font_size", "Font Size" },
    { "ai_font", "AI Assist Font" },
    { "markdown_render_enabled", "Render AI markdown" },
    { "ai_thinking_mode", "Thinking display" },
    { "scrollback_lines", "Scrollback Lines" },
    { "paste_delay_ms", "Paste Delay (ms)" },
    { "paste_confirm", "Confirm before pasting" },
    { "clear_erases_scrollback", "Let clear erase the scrollback" },
    { "alt_screen_wheel", "Wheel in full-screen apps" },
    { "rclick_paste", "Right-click paste" },
    { "ssh_user_idle_timeout_mins", "Idle Timeout (mins)" },
    { "open_session_manager_at_start", "Open Session Manager at startup" },
    { "auto_connect", "Auto-connect at startup" },
    { "auto_connect_session", "Session" },
    { "log_format", "Log Name Format" },
    { "debug_enabled", "Enable debugging" },
    { "debug_include_content", "Include terminal content" },
    { "debug_screenshot", "Save a screenshot with each issue mark" },
    { "debug_recorder", "Keep detail for issue marks, at" },
    { "debug_max_file_mb", "Max file size (MB)" },
    { "debug_max_total_mb", "Keep at most (MB)" },
    { "ai_runcmd_mode", "Commands as tool calls" },
    { "ai_max_context_lines", "Max Terminal Lines" },
    { "ai_tool_timeout_sec", "Approval timeout (seconds)" },
    { "ai_tool_auto_rounds", "Automatic tool rounds" },
    { "ai_policy_default", "Allowed" },
    { "ai_fullscreen_typing", "Let the AI type at a prompt in full-screen programs" },
    { "ai_save_reasoning", "Thinking in saved chats" },
    { "ai_custom_model", "Model" },
    { "ai_web_fetch_enabled", "Permit Web Fetch" },
    { "ai_search_provider", "Search Engine" },
    { "ai_max_search_results", "Max Results" },
    { "voice_enabled", "Enable voice" },
    { "voice_speech_engine", "Who reads aloud" },
    { "voice_mode", "When I finish speaking" },
    { "voice_auto_send", "Send when I finish speaking" },
    { "voice_conv_mute_speaking", "Mute the microphone during replies" },
    { "voice_ptt_key", "Talk key" },
    { "voice_ptt_mode", "Talk key works by" },
    { "voice_speed", "Speed" },
    { "voice_mic_gain_db", "Microphone gain" },
    { "voice_mic_delay_ms", "Mic start delay (ms)" },
    { "voice_pause_ms", "Pause before sending" },
};

const char *ai_settings_label(const AiSettingEntry *e)
{
    if (!e) return "";
    if (e->own_label) return e->own_label;
    for (size_t i = 0; i < sizeof k_labels / sizeof k_labels[0]; i++)
        if (strcmp(k_labels[i].key, e->key) == 0) return k_labels[i].label;
    return e->key;
}

/* ---- Get, set, equal, text ------------------------------------------------ */

static const unsigned char *field_ptr(const AiSettingEntry *e, const Settings *s)
{
    return (const unsigned char *)s + e->off;
}

static int read_num(const AiSettingEntry *e, const Settings *s)
{
    if (e->width == 1) return (int)*field_ptr(e, s);
    int v;
    memcpy(&v, field_ptr(e, s), sizeof v);
    return v;
}

void ai_settings_get(const AiSettingEntry *e, const Settings *s, AiSettingValue *out)
{
    if (!out) return;
    memset(out, 0, sizeof *out);
    if (!e || !s || e->live) return;
    switch (e->type) {
    case AIS_T_BOOL:
        out->i = read_num(e, s) ? 1 : 0;
        break;
    case AIS_T_INT:
        out->i = read_num(e, s);
        break;
    case AIS_T_ENUM:
        out->has_raw = 1;
        if (e->width == 0) {
            (void)snprintf(out->s, sizeof out->s, "%s", (const char *)field_ptr(e, s));
            out->i = ai_settings_enum_parse(e, out->s);
        } else {
            int v = read_num(e, s);
            out->raw_i = v;
            out->i = (v >= 0 && v < e->n_tokens) ? v : -1;
        }
        break;
    case AIS_T_FONT: case AIS_T_THEME: case AIS_T_PROFILE: case AIS_T_MODEL: case AIS_T_LOGFMT:
        (void)snprintf(out->s, sizeof out->s, "%s", (const char *)field_ptr(e, s));
        break;
    case AIS_T_POLICY:
        out->p = s->ai_policy_default;
        cmd_policy_clamp(&out->p);
        out->has_level = out->has_auto = 1;
        break;
    case AIS_T_LEVELS:
        for (int c = 0; c < (int)DLOG_CAT_COUNT; c++) out->levels[c] = s->debug_levels[c];
        out->levels_mask = AIS_LEVELS_ALL;
        break;
    }
}

static void write_num(const AiSettingEntry *e, Settings *s, int v)
{
    unsigned char *p = (unsigned char *)s + e->off;
    if (e->width == 1) *p = (unsigned char)v;
    else memcpy(p, &v, sizeof v);
}

static const char *canonical_face(const char *name)
{
    int n = 0;
    const char *const *f = app_font_faces(&n);
    for (int i = 0; i < n; i++) {
        const char *a = f[i], *b = name;
        while (*a && *b) {
            char ca = *a, cb = *b;
            if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
            if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
            if (ca != cb) break;
            a++; b++;
        }
        if (*a == '\0' && *b == '\0') return f[i];
    }
    return name;
}

static void write_value(const AiSettingEntry *e, Settings *s, const AiSettingValue *v)
{
    if (!e || !s || !v || e->live) return;
    char *dst = (char *)s + e->off;
    switch (e->type) {
    case AIS_T_BOOL:
        write_num(e, s, v->i ? 1 : 0);
        break;
    case AIS_T_INT:
        write_num(e, s, v->i);
        break;
    case AIS_T_ENUM:
        if (v->i >= 0 && v->i < e->n_tokens) {
            if (e->width == 0) (void)snprintf(dst, e->cap, "%s", e->tokens[v->i]);
            else write_num(e, s, v->i);
        } else if (v->has_raw) {   /* a stored value outside the list, put back as it was */
            if (e->width == 0) (void)snprintf(dst, e->cap, "%s", v->s);
            else write_num(e, s, v->raw_i);
        }
        break;
    case AIS_T_FONT:
        (void)snprintf(dst, e->cap, "%s", canonical_face(v->s));
        break;
    case AIS_T_THEME: case AIS_T_PROFILE: case AIS_T_MODEL: case AIS_T_LOGFMT:
        (void)snprintf(dst, e->cap, "%s", v->s);
        break;
    case AIS_T_POLICY: {
        CmdPolicy c = s->ai_policy_default;
        CmdPolicy n = v->p;
        cmd_policy_clamp(&c);
        cmd_policy_clamp(&n);
        if (v->has_level) cmd_policy_set_allowed(&c, n.allowed);
        if (v->has_auto) cmd_policy_set_auto(&c, cmd_policy_auto_on(n));
        s->ai_policy_default = c;
        break;
    }
    case AIS_T_LEVELS:
        for (int c = 0; c < (int)DLOG_CAT_COUNT; c++)
            if ((v->levels_mask >> c) & 1u) s->debug_levels[c] = v->levels[c];
        break;
    }
}

int ai_settings_value_equal(const AiSettingEntry *e, const AiSettingValue *a, const AiSettingValue *b)
{
    if (!e || !a || !b) return 0;
    switch (e->type) {
    case AIS_T_BOOL:
        return (a->i ? 1 : 0) == (b->i ? 1 : 0);
    case AIS_T_INT:
        return a->i == b->i;
    case AIS_T_ENUM:
        if (a->i >= 0 && b->i >= 0) return a->i == b->i;
        if (a->i >= 0 || b->i >= 0) return 0;
        /* both outside the list: the stored values must match exactly */
        if (e->width == 0) return strcmp(a->s, b->s) == 0;
        return a->has_raw && b->has_raw && a->raw_i == b->raw_i;
    case AIS_T_FONT:
        return strcmp(canonical_face(a->s), canonical_face(b->s)) == 0;
    case AIS_T_THEME: case AIS_T_PROFILE: case AIS_T_MODEL: case AIS_T_LOGFMT:
        return strcmp(a->s, b->s) == 0;
    case AIS_T_POLICY: {
        CmdPolicy pa = a->p, pb = b->p;
        cmd_policy_clamp(&pa);
        cmd_policy_clamp(&pb);
        int common = 0;
        if (a->has_level && b->has_level) {
            common = 1;
            if (pa.allowed != pb.allowed) return 0;
        }
        if (a->has_auto && b->has_auto) {
            common = 1;
            if (cmd_policy_auto_on(pa) != cmd_policy_auto_on(pb)) return 0;
        }
        return common;
    }
    case AIS_T_LEVELS: {
        unsigned common = a->levels_mask & b->levels_mask;
        if (!common) return 0;
        for (int c = 0; c < (int)DLOG_CAT_COUNT; c++)
            if (((common >> c) & 1u) && a->levels[c] != b->levels[c]) return 0;
        return 1;
    }
    }
    return 0;
}

int ai_settings_enum_parse(const AiSettingEntry *e, const char *token)
{
    if (!e || !token || !e->tokens) return -1;
    for (int i = 0; i < e->n_tokens; i++)
        if (strcmp(e->tokens[i], token) == 0) return i;
    return -1;
}

int ai_settings_value_text(const AiSettingEntry *e, const AiSettingValue *v, char *out, size_t cap)
{
    if (!out || cap == 0) return 0;
    out[0] = '\0';
    if (!e || !v) return 0;
    switch (e->type) {
    case AIS_T_BOOL:
        (void)snprintf(out, cap, "%s", v->i ? "on" : "off");
        break;
    case AIS_T_INT:
        (void)snprintf(out, cap, "%d", v->i);
        break;
    case AIS_T_ENUM:
        if (v->i >= 0 && v->i < e->n_tokens) (void)snprintf(out, cap, "%s", e->token_labels[v->i]);
        else if (v->s[0]) (void)snprintf(out, cap, "%s", v->s);
        else if (v->has_raw && strcmp(e->key, "voice_ptt_key") == 0)
            (void)snprintf(out, cap, "%s", voice_ptt_key_json(v->raw_i));
        else (void)snprintf(out, cap, "%s", "(other)");
        break;
    case AIS_T_FONT: case AIS_T_THEME: case AIS_T_PROFILE: case AIS_T_MODEL: case AIS_T_LOGFMT:
        (void)snprintf(out, cap, "%s", v->s);
        break;
    case AIS_T_POLICY: {
        CmdPolicy p = v->p;
        cmd_policy_clamp(&p);
        const char *auto_txt = cmd_policy_auto_on(p) ? "Auto-approve on" : "Auto-approve off";
        if (v->has_level && v->has_auto)
            (void)snprintf(out, cap, "%s, %s", cmd_policy_stop_label(p.allowed), auto_txt);
        else if (v->has_level)
            (void)snprintf(out, cap, "%s", cmd_policy_stop_label(p.allowed));
        else if (v->has_auto)
            (void)snprintf(out, cap, "%s", auto_txt);
        break;
    }
    case AIS_T_LEVELS: {
        size_t used = 0;
        for (int c = 0; c < (int)DLOG_CAT_COUNT; c++) {
            if (!((v->levels_mask >> c) & 1u)) continue;
            const char *lvl = dlog_level_name(v->levels[c]);
            int w = snprintf(out + used, cap - used, "%s%s: %s", used ? ", " : "",
                             dlog_cat_name(c), lvl ? lvl : "?");
            if (w < 0 || (size_t)w >= cap - used) break;
            used += (size_t)w;
        }
        break;
    }
    }
    return (int)strlen(out);
}

void ai_settings_echo(const char *in, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    size_t o = 0;
    if (in)
        for (; o < AIS_ECHO_MAX && o + 1 < cap && in[o]; o++) {
            unsigned char c = (unsigned char)in[o];
            out[o] = (c < 0x20 || c > 0x7E || c == '"' || c == '\\') ? '?' : (char)c;
        }
    out[o] = '\0';
}

void ai_settings_restore(const AiSettingEntry *e, Settings *s, const AiSettingValue *v)
{
    write_value(e, s, v);
}

/* ---- Checks --------------------------------------------------------------- */

#define REFUSE(...) do { if (err && cap) (void)snprintf(err, cap, __VA_ARGS__); return 0; } while (0)

static void join_tokens(const AiSettingEntry *e, char *out, size_t cap)
{
    size_t used = 0;
    out[0] = '\0';
    for (int i = 0; i < e->n_tokens; i++) {
        int w = snprintf(out + used, cap - used, "%s\"%s\"", i ? ", " : "", e->tokens[i]);
        if (w < 0 || (size_t)w >= cap - used) break;
        used += (size_t)w;
    }
}

static void join_faces(char *out, size_t cap)
{
    int n = 0;
    const char *const *f = app_font_faces(&n);
    size_t used = 0;
    out[0] = '\0';
    for (int i = 0; i < n; i++) {
        int w = snprintf(out + used, cap - used, "%s%s", i ? ", " : "", f[i]);
        if (w < 0 || (size_t)w >= cap - used) break;
        used += (size_t)w;
    }
}

int ai_settings_model_name_ok(const char *name)
{
    if (!name) return 0;
    size_t n = strlen(name);
    if (n < 1 || n > 63) return 0;
    if (name[0] == '-' || name[0] == '/' || name[0] == '.') return 0;
    for (size_t i = 0; i < n; i++) {
        char c = name[i];
        int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                 c == '-' || c == '_' || c == '.' || c == ':' || c == '/' || c == '@';
        if (!ok) return 0;
        if (c == '.' && i + 1 < n && name[i + 1] == '.') return 0;
    }
    return 1;
}

int ai_settings_model_known(const char *provider, const char *name)
{
    if (!provider || !name) return -1;
    const char *const *list = ai_provider_models(provider);
    if (!list) return -1;
    for (size_t i = 0; list[i]; i++)
        if (strcmp(list[i], name) == 0) return 1;
    return 0;
}

int ai_settings_log_format_ok(const char *fmt)
{
    if (!fmt) return 0;
    size_t n = strlen(fmt);
    if (n < 1 || n > 63) return 0;
    if (!log_format_validate(fmt)) return 0;   /* the logger's own rule */
    for (size_t i = 0; i < n; i++) {
        char c = fmt[i];
        int ok = c == '%' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                 (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == ' ';
        if (!ok) return 0;
        if (c == '.' && i + 1 < n && fmt[i + 1] == '.') return 0;
    }
    return 1;
}

int ai_settings_choices(const AiSettingEntry *e, int out[AIS_CHOICES_MAX])
{
    int n = 0;
    if (e->discrete == AIS_D_FONT_SIZE) {
        for (; n < APP_FONT_NUM_SIZES && n < AIS_CHOICES_MAX; n++) out[n] = k_app_font_sizes[n];
    } else if (e->discrete == AIS_D_VOICE_SPEED) {
        for (int s = VOICE_SPEED_STEP_MIN; s <= VOICE_SPEED_STEP_MAX; s++)
            out[n++] = voice_speed_percent(s);
    }
    return n;
}

int ai_settings_check(const AiSettingEntry *e, const AiSettingValue *v, const AiSettingsEnv *env,
                      char *err, size_t cap)
{
    if (err && cap) err[0] = '\0';
    if (!e || !v) REFUSE("No such setting or value.");
    const char *label = ai_settings_label(e);
    char list[512];
    switch (e->type) {
    case AIS_T_BOOL:
        if (v->i != 0 && v->i != 1) REFUSE("%s must be true or false.", label);
        return 1;
    case AIS_T_INT:
        if (e->discrete) {
            int choice[AIS_CHOICES_MAX];
            const int n = ai_settings_choices(e, choice);
            for (int i = 0; i < n; i++)
                if (choice[i] == v->i) return 1;
            size_t used = 0;
            list[0] = '\0';
            for (int i = 0; i < n; i++) {
                int w = snprintf(list + used, sizeof list - used, "%s%d", i ? ", " : "",
                                 choice[i]);
                if (w < 0 || (size_t)w >= sizeof list - used) break;
                used += (size_t)w;
            }
            REFUSE("%s must be one of %s.", label, list);
        }
        if (e->zero_means_never && v->i == 0) return 1;
        if (v->i < e->min || v->i > e->max) {
            if (e->zero_means_never && e->min > 0)
                REFUSE("%s must be 0 (never) or a whole number from %d to %d.", label, e->min, e->max);
            if (e->zero_means_never)
                REFUSE("%s must be a whole number from %d to %d (0 means never).", label, e->min, e->max);
            REFUSE("%s must be a whole number from %d to %d.", label, e->min, e->max);
        }
        return 1;
    case AIS_T_ENUM:
        if (v->i < 0 || v->i >= e->n_tokens) {
            join_tokens(e, list, sizeof list);
            REFUSE("%s must be one of %s.", label, list);
        }
        if (strcmp(e->key, "voice_speech_engine") == 0 && strcmp(e->tokens[v->i], "ai") == 0 &&
            !(env && env->ai_speech_ready))
            REFUSE("Read aloud is not set up: choose a provider and key in Settings > Voice.");
        return 1;
    case AIS_T_FONT:
        if (!app_font_face_known(v->s)) {
            join_faces(list, sizeof list);
            REFUSE("%s must be one of Nutshell's fonts: %s.", label, list);
        }
        if (!env || !env->font_installed || !env->font_installed(canonical_face(v->s), env->ctx))
            {
            char shown[AIS_ECHO_MAX + 1];
            ai_settings_echo(v->s, shown, sizeof shown);
            REFUSE("The font \"%s\" is not installed on this PC.", shown);
        }
        return 1;
    case AIS_T_THEME:
        for (int i = 0; i < NUM_UI_THEMES; i++)
            if (strcmp(v->s, ui_theme_name(i)) == 0) return 1;
        {
            size_t used = 0;
            list[0] = '\0';
            for (int i = 0; i < NUM_UI_THEMES; i++) {
                int w = snprintf(list + used, sizeof list - used, "%s\"%s\"", i ? ", " : "",
                                 ui_theme_name(i));
                if (w < 0 || (size_t)w >= sizeof list - used) break;
                used += (size_t)w;
            }
        }
        REFUSE("%s must be one of %s.", label, list);
    case AIS_T_PROFILE:
        if (!v->s[0]) REFUSE("%s must name a saved session.", label);
        if (!env || !env->profile_exists || !env->profile_exists(v->s, env->ctx)) {
            char shown[AIS_ECHO_MAX + 1];
            ai_settings_echo(v->s, shown, sizeof shown);
            REFUSE("There is no saved session named \"%s\".", shown);
        }
        return 1;
    case AIS_T_POLICY:
        if (!v->has_level && !v->has_auto)
            REFUSE("%s needs a level (read, unknown, write or critical), auto_approve (true or false), or both.", label);
        if (v->has_level && (v->p.allowed < CMD_READ || v->p.allowed > CMD_CRITICAL))
            REFUSE("The level must be one of read, unknown, write or critical.");
        return 1;
    case AIS_T_MODEL:
        if (!ai_settings_model_name_ok(v->s))
            REFUSE("A model name is 1 to 63 characters: letters, digits and - _ . : / @ only, not starting with - / or ., and no \"..\".");
        return 1;
    case AIS_T_LEVELS:
        if (v->levels_mask == 0 || (v->levels_mask & ~AIS_LEVELS_ALL))
            REFUSE("%s needs at least one category (render, term, ai, ssh, shell, general) with a level.", label);
        for (int c = 0; c < (int)DLOG_CAT_COUNT; c++)
            if (((v->levels_mask >> c) & 1u) && v->levels[c] >= (unsigned char)DLOG_LVL_COUNT)
                REFUSE("The level for %s must be one of off, errors, info, debug or trace.",
                       dlog_cat_name(c));
        return 1;
    case AIS_T_LOGFMT:
        if (!ai_settings_log_format_ok(v->s))
            REFUSE("A log file name pattern is 1 to 63 characters: %% codes, letters, digits and - _ . space only, no \"..\".");
        return 1;
    }
    REFUSE("Unknown setting type.");
}

int ai_settings_apply_checked(const AiSettingEntry *e, Settings *s, const AiSettingValue *v,
                              const AiSettingsEnv *env, char *err, size_t cap)
{
    if (!e || !s || !v) REFUSE("No such setting or value.");
    if (e->live) REFUSE("%s is not stored in Settings.", ai_settings_label(e));
    if (!ai_settings_check(e, v, env, err, cap)) return 0;
    write_value(e, s, v);
    return 1;
}
