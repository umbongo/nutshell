#ifndef NUTSHELL_CONFIG_H
#define NUTSHELL_CONFIG_H

#include <stddef.h>

/* Config filename — single source of truth. */
#define CONFIG_FILENAME "nutshell.config"

#define CFG_STR_MAX ((size_t)256)

/* Settings.alt_screen_wheel: what the wheel does on the alternate screen when
 * the program has not turned mouse tracking on. A host's ESC[?1007h/l still
 * overrides it for the session. */
enum { ALT_WHEEL_NOTHING = 0, ALT_WHEEL_ARROWS = 1 };
#include "../core/rclick_paste.h"
#ifndef AI_NOTES_MAX
#define AI_NOTES_MAX ((size_t)2560)
#endif

#include "profile.h"
#include "../core/vector.h"
#include "../core/cmd_policy.h"
#include "../core/dlog_types.h"

typedef struct Settings {
    char font[CFG_STR_MAX];
    char ai_font[CFG_STR_MAX];
    int font_size;
    int scrollback_lines;
    int paste_delay_ms;
    int logging_enabled;
    char log_format[CFG_STR_MAX];
    char log_dir[CFG_STR_MAX];
    int debug_terminal;  /* LEGACY, read-only: a config with "debug_terminal": true migrates to
                          * debug_enabled + term=Trace + content on at load; it is never written.
                          * Kept only until the old raw-byte log is removed from the UI. */
    /* ---- Debug log (spec 2026-10-17-debug-logging-design.md) ---- */
    int  debug_enabled;                       /* "Enable debugging"; default 0 */
    unsigned char debug_levels[DLOG_CAT_COUNT]; /* DlogLevel per category (render, term, ai, ssh,
                                                 * shell, general); default all Info */
    int  debug_include_content;               /* terminal text, commands, chat; default 0 */
    int  debug_screenshot;                    /* PNG with each issue mark; default 0 */
    int  debug_recorder;                      /* in-memory recorder for issue marks; default 1 */
    unsigned char debug_recorder_level;       /* DlogLevel the recorder captures; default Trace */
    char debug_log_dir[CFG_STR_MAX];          /* default "logs" (beside the exe) */
    int  debug_max_file_mb;                   /* 1-100, default 10 */
    int  debug_max_total_mb;                  /* 5-5000, default 50 */
    char host_key_verification[CFG_STR_MAX]; /* "strict" refuses an unknown or changed
                                                 host key without prompting; anything
                                                 else (default "tofu") prompts. No UI. */
    char foreground_colour[CFG_STR_MAX];
    char background_colour[CFG_STR_MAX];
    char colour_scheme[CFG_STR_MAX];
    char ai_provider[CFG_STR_MAX];
    int  ai_enabled;                     /* "ai_enabled": the AI assistant switch. Off by default
                                          * on a new install; a file lacking the field gets it on
                                          * only when an API key (or a preserved blob) is present
                                          * (config_load_report()'s first-load rule). */
    char ai_api_key[CFG_STR_MAX];
    /* Verbatim copy of the last encrypted API-key blob this process could
     * NOT decrypt (moved from another user/PC, or corrupt). See
     * Profile.password_enc_preserved in profile.h for the exact rules --
     * this field follows the same load/save contract. */
    char ai_api_key_enc_preserved[CFG_BLOB_MAX];
    char ai_custom_url[CFG_STR_MAX];
    char ai_custom_model[CFG_STR_MAX];
    char ai_system_notes[AI_NOTES_MAX];
    char ai_search_provider[64];     /* "none", "duckduckgo-api", "duckduckgo-html", "custom" */
    char ai_search_url[256];         /* for custom search endpoint only */
    int  ai_max_search_results;      /* 1-20, default 7 */
    int  ai_web_fetch_enabled;       /* 0 = disabled (default), 1 = enabled */
    int  ai_runcmd_mode;             /* "Commands as tool calls": AI_RUNCMD_AUTO 0 (default), AI_RUNCMD_ON 1, AI_RUNCMD_OFF 2 (ai_prompt.h); JSON "automatic"/"on"/"off" */
    int  ai_fullscreen_typing;       /* "ai_fullscreen_typing" (JSON bool): 1 = queued AI commands also run at a shell prompt on the alternate screen (tmux), default on */
    int  ai_thinking_mode;           /* Thinking row display: a ThinkPref (thinking_mode.h), AUTO 0 (default), COLLAPSED 1, COMPACT 2, OPEN 3, EXTENDED 4; JSON "auto"/"collapsed"/"compact"/"open"/"extended" */
    int  ai_save_reasoning;          /* "Thinking in saved chats": AI_SAVE_REASONING_ASK 0 (default), _YES 1, _NO 2 (ai_prompt.h); JSON "ask"/"yes"/"no" */
    int  ssh_user_idle_timeout_mins; /* 0 = never; default 0 */
    int  markdown_render_enabled;    /* render AI replies as markdown */
    int  ai_max_context_lines;       /* terminal lines sent to the AI; 1-50000, default 1000 */
    int  ai_tool_timeout_sec;        /* seconds a tool approval card waits before it expires; 15-3600 or 0 for never, default 60 */
    int  ai_tool_auto_rounds;        /* automatic tool rounds before a call asks again; 1-20, default 3 */
    int  ai_settings_tool_enabled;   /* "ai_settings_tool_enabled" (JSON bool): 1 = the AI is offered get_settings and change_settings, default on (also when the file lacks it); never changeable by the AI */
    int  auto_connect;                       /* connect at startup: 0 = off (default) */
    char auto_connect_session[CFG_STR_MAX];  /* session name (or host) to auto-connect */
    int  paste_confirm;                  /* confirm before pasting: 1 = on (default) */
    int  clear_erases_scrollback;        /* ESC[3J erases the scrollback: 1 = on (default) */
    int  alt_screen_wheel;               /* wheel in a full-screen program that has no mouse tracking: ALT_WHEEL_NOTHING 0 (default) or ALT_WHEEL_ARROWS 1; JSON "nothing"/"arrows" */
    int  rclick_paste;                   /* right-click paste: RCLICK_PASTE_OFF 0, _NOW 1, _HOLD_250 2 (default), _HOLD_500 3, _HOLD_1000 4; JSON "off"/"immediate"/"hold_250ms"/"hold_500ms"/"hold_1s" */
    int  open_session_manager_at_start;  /* show Session Manager at startup: 1 = on (default) */
    CmdPolicy ai_policy_default;         /* Command policy a new AI session starts from:
                                           * the `allowed` ceiling and the `unattended`
                                           * marker. Default {read, none} -- read-only,
                                           * nothing runs without asking. Persisted as one
                                           * "<allowed>/<unattended>" token under
                                           * "ai_policy_default"; the v1.1.16
                                           * "ai_auto_approve_mode" key and the older
                                           * numeric "ai_auto_approve_default" are migrated
                                           * on load (see loader.c). */
    /* Voice input (push-to-talk speech-to-text); see voice_config.h. Off by
     * default, and unavailable while ai_enabled is off. */
    int  voice_enabled;                  /* "voice_enabled": the Voice switch */
    int  voice_stt_use_ai;               /* 1 = reuse the AI assistant's provider and key; default 1 */
    char voice_stt_provider[32];         /* "openai" (default), "groq", "mistral", "gemini", "custom" */
    char voice_stt_url[CFG_STR_MAX];     /* base URL, Custom only */
    char voice_stt_model[CFG_STR_MAX];   /* empty = the provider's default model */
    char voice_stt_live_model[CFG_STR_MAX]; /* live (as-you-speak) model, OpenAI/Mistral; empty = the provider's default */
    char voice_stt_language[16];         /* empty = auto-detect */
    char stt_api_key[CFG_STR_MAX];       /* the speech-to-text key, DPAPI-protected like ai_api_key */
    char stt_api_key_for[CFG_STR_MAX];   /* the provider the key belongs to; a JSON key only beside a blob that could not be read */
    char stt_api_key_enc_preserved[CFG_BLOB_MAX]; /* same contract as ai_api_key_enc_preserved */
    char voice_input_device[CFG_STR_MAX];      /* endpoint ID, empty = Windows default */
    char voice_input_device_name[CFG_STR_MAX]; /* its friendly name, for display */
    int  voice_mic_gain_db;              /* software gain, -12..30 dB, default 0 */
    int  voice_ptt_key;                  /* VoicePttKey; JSON "right_shift"/"right_ctrl"/"f8"/"f9" (default right_shift) */
    int  voice_ptt_mode;                 /* VoicePttMode; JSON "toggle"/"hold" (default toggle) */
    int  voice_mic_delay_ms;             /* 0-400, default 150 */
    int  voice_auto_send;                /* 1 = send a transcript as soon as it arrives; 0 = put it in the input for review */
    int  voice_mode;                     /* VOICE_MODE_DICTATION (0) or VOICE_MODE_CONVERSATION (1); JSON "dictation"/"conversation" */
    int  voice_pause_ms;                 /* Conversation: silence that ends a turn, 500-3000, default 1200 */
    int  voice_conv_mute_speaking;       /* Conversation: 1 = the microphone is not heard while a reply is spoken; default 0 */
    char voice_windows_voice[256];       /* SAPI token id of the spoken-reply voice; empty = Automatic */
    char voice_windows_voice_name[128];  /* its friendly name, for display */
    /* AI speech (PR 3): spoken replies from a speech provider instead of a Windows voice. */
    int  voice_speech_engine;            /* VOICE_SPEECH_WINDOWS (0) or VOICE_SPEECH_AI (1); JSON "windows"/"ai" */
    char voice_tts_provider[32];         /* "mistral" (default), "qwen", "azure", "elevenlabs", "google", "gemini", "minimax", "openai", "siliconflow" or "custom"; any other id is kept as stored */
    char voice_tts_url[CFG_STR_MAX];     /* base URL, Custom only */
    char voice_tts_base[CFG_STR_MAX];    /* base URL for the selected built-in provider; "" = its default */
    char tts_api_key[CFG_STR_MAX];       /* DPAPI; the plaintext on disk is "<binding>\n<key>" */
    char tts_api_key_for[CFG_STR_MAX];   /* runtime only, never a JSON key: the binding read with the key */
    char tts_api_key_enc_preserved[CFG_BLOB_MAX]; /* same contract as ai_api_key_enc_preserved */
    char voice_ai_voice[128];            /* empty = the provider's default */
    int  voice_speed;                    /* reading speed, percent: a voice_speed stop, default 100 */
    char voice_ai_tts_model[CFG_STR_MAX];/* empty = the provider's default */
    char voice_ai_style[1024];           /* accent and style instructions, default empty */
} Settings;

typedef struct {
    Settings settings;
    Vector profiles; /* Vector of Profile* */
    int loaded_migrated; /* runtime only, never saved: config_load_ex() read a legacy-
                          * encrypted secret and re-saved it as DPAPI (for the debug log's
                          * config.load line) */
} Config;

/* M3: why config_load_ex() returned NULL (or, on CONFIG_LOAD_INVALID,
 * still returned NULL but the original was preserved as a ".bad-*" backup
 * -- see loader.c's config_backup_unparseable_file()). Distinguishing
 * MISSING from UNREADABLE matters because a caller that then falls back to
 * config_new_default() must NOT save that over a file it could not read
 * (locked, too large, a permissions problem) -- there is nothing wrong
 * with the user's real config in that case, just this process's ability to
 * see it right now. Set even when the return is non-NULL (CONFIG_LOAD_OK)
 * so callers that only care about the success/failure boundary can ignore
 * it. */
typedef enum {
    CONFIG_LOAD_OK      = 0, /* parsed successfully; the returned Config is it */
    CONFIG_LOAD_MISSING = 1, /* no file there -- fine to write defaults */
    CONFIG_LOAD_UNREADABLE = 2, /* file exists but couldn't be safely read or
                                  * backed up -- do NOT save over it */
    CONFIG_LOAD_INVALID = 3, /* file existed, wasn't valid config JSON, and
                               * WAS backed up -- safe to save fresh defaults,
                               * the original survives as ".bad-*" */
} ConfigLoadStatus;

/* The settings keys config_save() writes, in file order, for the upgrade
 * notice. A key counts as present in a loaded file when it, or a legacy key
 * it is migrated from, is there. `sh_id` is a SettingsHelpId (or -1 for
 * none); `label` is NULL when that entry's label (trailing ':' dropped) is
 * the one to show, else the plain label. The read-only legacy
 * "debug_terminal" is not a key. */
#define CFG_KEYS_MAX 96
typedef struct {
    const char *key;
    const char *legacy[2];
    int sh_id;
    const char *label;
} ConfigSettingKey;
const ConfigSettingKey *config_setting_keys(size_t *count);

/* What a load found, beyond the Config itself. */
typedef struct {
    ConfigLoadStatus status;
    char bad_path[700];                 /* CONFIG_LOAD_INVALID: where the file went (".bad-*") */
    unsigned char missing[CFG_KEYS_MAX];/* indices into config_setting_keys(), file order */
    size_t missing_count;
    int ai_enabled_decided;             /* 1 when the first-load rule set ai_enabled */
    int voice_lang_migrated;            /* 1 when an empty voice language became English (UK) in memory: one upgrade-notice line (the marker itself never is) */
    int voice_migrated;                 /* 1 when untouched 1.2.92 voice defaults were moved to Right Shift/Toggle in memory (never an upgrade-notice item; the launch path saves) */
} ConfigLoadReport;

Config *config_new_default(void);
Config *config_load(const char *path);
/* config_load_ex() plus the report (may be NULL). */
Config *config_load_report(const char *path, ConfigLoadReport *rep);
/* Same as config_load(), plus *status_out (when non-NULL) is set to why,
 * on every return -- see ConfigLoadStatus above. */
Config *config_load_ex(const char *path, ConfigLoadStatus *status_out);
int config_save(const Config *cfg, const char *path);
void config_free(Config *cfg);

void config_default_settings(Settings *s);
void settings_validate(Settings *s);
/* Zeroes the keys held in Settings and their bindings; config_free() calls it. */
void config_wipe_secrets(Settings *s);
Profile *config_profile_new(void);
void config_profile_free(Profile *p);

/* Case-insensitive exact lookup. Empty fields never match; first match
 * wins on duplicates. Returns NULL when not found or on NULL/empty input. */
Profile *config_find_profile_by_name(const Config *cfg, const char *name);
Profile *config_find_profile_by_host(const Config *cfg, const char *host);

/* First saved profile whose kind, host, username and port equal key's
 * (exact, case-sensitive). NULL when none, or on NULL input. */
Profile *config_find_profile_match(const Config *cfg, const Profile *key);

/* 1 when the profile is a local shell saved to run as administrator. The flag
 * means nothing on any other kind. NULL-safe. */
int config_profile_as_admin(const Profile *p);

/* Insert a saved "Local shell" profile at index 0 when the config has no
 * profile of kind "local" yet (spec section 5). Returns 1 when it
 * inserted one (the caller should then config_save()), 0 when a local
 * profile already existed or cfg is NULL. This is a plain saved profile
 * like any other -- Edit and Delete act on it by index, and deleting it
 * means it does NOT come back unless the whole config has no local
 * profile at the next start. */
int config_ensure_local_profile(Config *cfg);

/* ---- Secret-field helpers (see loader.c's load/save contract comment) ---- */

/* M-4: when the caller has just stored a new, user-supplied value into a
 * secret's plaintext field (a password or API key edit box), call this to
 * drop any foreign/corrupt blob still sitting in the matching `preserved`
 * field. Without it, a value entered and then cleared again later in the
 * same run (without reloading the config from disk) would resurrect the
 * stale blob on save: save writes `preserved` back verbatim the moment
 * `plain` is empty, and nothing else clears it in memory between the two
 * saves. No-op when `plain` is empty (nothing new was supplied). */
void config_secret_drop_stale_preserved(const char *plain, char *preserved,
                                         size_t preserved_cap);

/* Build an absolute, per-user fallback config path,
 * "<local_appdata>\Nutshell\nutshell.config", for use when the caller
 * cannot determine the exe's own directory. Falling back to a bare
 * relative CONFIG_FILENAME instead would silently read or write into the
 * process's current working directory -- whatever that happens to be.
 * Returns 1 and fills `out` when `local_appdata` is non-empty and the
 * result fits; returns 0 (out untouched) otherwise, so the caller can
 * refuse to save rather than fall back to the CWD. Pure string logic --
 * no filesystem access -- so it is callable from a native test without
 * Windows APIs; the caller creates the "Nutshell" directory itself. */
int config_fallback_path(const char *local_appdata, char *out, size_t out_cap);

#endif