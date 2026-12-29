/* config_load() and its variants: parse the file, apply migrations and report
 * what was found. */
#include "config_internal.h"
#include "ai_prompt.h"
#include "thinking_mode.h"
#include "tool_decision.h"
#include "voice_speed.h"
#include "ui_theme.h"
#include "json_parser.h"
#include "xmalloc.h"
#include "secure_zero.h"
#include "voice_config.h"
#include "voice_lang.h"
#include "voice_stt.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The parsed tree holds its own copy of every string in the file, the secrets
 * among them: zero them before json_free(). Recursion is bounded by
 * JSON_MAX_DEPTH. */
static void wipe_json_strings(JsonNode *node)
{
    if (!node) return;
    if (node->type == JSON_STRING) {
        config_wipe(node->as.str_val, strlen(node->as.str_val));
    } else if (node->type == JSON_ARRAY) {
        for (size_t i = 0u; i < vec_size(&node->as.arr); i++)
            wipe_json_strings((JsonNode *)vec_get(&node->as.arr, i));
    } else if (node->type == JSON_OBJECT) {
        for (size_t i = 0u; i < vec_size(&node->as.obj.vals); i++)
            wipe_json_strings((JsonNode *)vec_get(&node->as.obj.vals, i));
    }
}

Config *config_load_report(const char *path, ConfigLoadReport *rep)
{
    ConfigLoadReport local;
    if (!rep) rep = &local;
    memset(rep, 0, sizeof(*rep));
    rep->status = CONFIG_LOAD_MISSING;
    ConfigLoadStatus *status_out = &rep->status;

    if (!path) {
        return NULL;
    }

    ConfigReadStatus rs;
    size_t src_len = 0u;
    char *src = read_file_status(path, &rs, &src_len);
    if (!src) {
        *status_out = (rs == CONFIG_READ_MISSING) ? CONFIG_LOAD_MISSING
                                                  : CONFIG_LOAD_UNREADABLE;
        return NULL;
    }

    JsonNode *root = json_parse(src);
    config_wipe_free(src, src_len);
    if (!root || root->type != JSON_OBJECT) {
        wipe_json_strings(root);
        json_free(root);
        /* The file exists (read_file_status() succeeded) but is not valid
         * config JSON: preserve it under a new name before the caller's
         * fallback to defaults gets a chance to overwrite it. See the
         * comment on config_backup_unparseable_file(). M4: only report this
         * as the (safe-to-overwrite) INVALID case when the backup actually
         * succeeded -- a failed backup leaves the original the only copy of
         * whatever was in it, exactly like an unreadable file, so the
         * caller must not save over it either. */
        int backed_up = config_backup_unparseable_file(path, rep->bad_path,
                                                       sizeof(rep->bad_path));
        *status_out = backed_up ? CONFIG_LOAD_INVALID : CONFIG_LOAD_UNREADABLE;
        return NULL;
    }

    *status_out = CONFIG_LOAD_OK;

    Config *cfg = config_new_default();

    /* Set by load_secret() when a legacy AES-GCM blob decrypted fine, so we
     * know to re-save once with DPAPI before returning -- see the bottom of
     * this function. Without that resave, a plaintext-equivalent legacy
     * blob (a MachineGuid-derived key is much weaker than DPAPI) could sit
     * in the file indefinitely if the user never happens to trigger a save
     * some other way. */
    int migrated = 0;

    /* ---- Settings ---- */
    const JsonNode *jset = json_obj_get(root, "settings");
    if (jset && jset->type == JSON_OBJECT) {
        Settings *s = &cfg->settings;
        const char *sv;

        if ((sv = json_obj_str(jset, "font"))) {
            field_copy(s->font, sizeof(s->font), sv);
        }
        if ((sv = json_obj_str(jset, "ai_font"))) {
            field_copy(s->ai_font, sizeof(s->ai_font), sv);
        }
        s->font_size = (int)json_obj_num(jset, "font_size",
                                         (double)s->font_size);
        s->scrollback_lines = (int)json_obj_num(jset, "scrollback_lines",
                                                (double)s->scrollback_lines);
        s->paste_delay_ms = (int)json_obj_num(jset, "paste_delay_ms",
                                              (double)s->paste_delay_ms);
        s->logging_enabled = json_obj_bool(jset, "logging_enabled",
                                           s->logging_enabled);
        s->debug_terminal  = json_obj_bool(jset, "debug_terminal",
                                           s->debug_terminal);
        if ((sv = json_obj_str(jset, "log_format"))) {
            field_copy(s->log_format, sizeof(s->log_format), sv);
        }
        if ((sv = json_obj_str(jset, "log_dir"))) {
            field_copy(s->log_dir, sizeof(s->log_dir), sv);
        }
        if ((sv = json_obj_str(jset, "host_key_verification"))) {
            field_copy(s->host_key_verification,
                       sizeof(s->host_key_verification), sv);
        }
        if ((sv = json_obj_str(jset, "foreground_colour"))) {
            field_copy(s->foreground_colour, sizeof(s->foreground_colour), sv);
        }
        if ((sv = json_obj_str(jset, "background_colour"))) {
            field_copy(s->background_colour, sizeof(s->background_colour), sv);
        }
        if ((sv = json_obj_str(jset, "colour_scheme"))) {
            field_copy(s->colour_scheme, sizeof(s->colour_scheme), sv);
        }
        /* Migration: if no colour_scheme was set (legacy config), derive
         * from the default theme and set the scheme name. */
        if (s->colour_scheme[0] == '\0') {
            const ThemeColors *def = ui_theme_get(0);
            field_copy(s->colour_scheme, sizeof(s->colour_scheme), def->name);
        }
        if ((sv = json_obj_str(jset, "ai_provider"))) {
            field_copy(s->ai_provider, sizeof(s->ai_provider), sv);
        }
        if ((sv = json_obj_str(jset, "ai_custom_url"))) {
            field_copy(s->ai_custom_url, sizeof(s->ai_custom_url), sv);
        }
        if ((sv = json_obj_str(jset, "ai_custom_model"))) {
            field_copy(s->ai_custom_model, sizeof(s->ai_custom_model), sv);
        }
        if ((sv = json_obj_str(jset, "ai_api_key"))) {
            load_secret(sv, s->ai_api_key, sizeof(s->ai_api_key),
                        s->ai_api_key_enc_preserved, sizeof(s->ai_api_key_enc_preserved),
                        &migrated, CFG_STR_MAX);
        }
        if ((sv = json_obj_str(jset, "ai_system_notes"))) {
            field_copy(s->ai_system_notes, sizeof(s->ai_system_notes), sv);
        }
        /* "Commands as tool calls": an unknown or absent value is Automatic. */
        s->ai_runcmd_mode = AI_RUNCMD_AUTO;
        if ((sv = json_obj_str(jset, "ai_runcmd_mode"))) {
            if (strcmp(sv, "on") == 0)       s->ai_runcmd_mode = AI_RUNCMD_ON;
            else if (strcmp(sv, "off") == 0) s->ai_runcmd_mode = AI_RUNCMD_OFF;
        }
        /* Thinking row display: an unknown, absent or non-string value is Automatic. */
        s->ai_thinking_mode = (int)think_pref_parse(json_obj_str(jset, "ai_thinking_mode"));
        s->ai_fullscreen_typing = json_obj_bool(jset, "ai_fullscreen_typing",
                                                s->ai_fullscreen_typing);
        /* Save AI Chat and the thinking: anything but "yes"/"no" is Ask. */
        s->ai_save_reasoning = AI_SAVE_REASONING_ASK;
        if ((sv = json_obj_str(jset, "ai_save_reasoning"))) {
            if (strcmp(sv, "yes") == 0)     s->ai_save_reasoning = AI_SAVE_REASONING_YES;
            else if (strcmp(sv, "no") == 0) s->ai_save_reasoning = AI_SAVE_REASONING_NO;
        }
        s->ssh_user_idle_timeout_mins =
            (int)json_obj_num(jset, "ssh_user_idle_timeout_mins",
                              (double)s->ssh_user_idle_timeout_mins);
        s->markdown_render_enabled = json_obj_bool(jset, "markdown_render_enabled",
                                                   s->markdown_render_enabled);
        s->ai_max_context_lines = (int)json_obj_num(jset, "ai_max_context_lines",
                                                     (double)s->ai_max_context_lines);
        s->ai_tool_timeout_sec = (int)json_obj_num(jset, "ai_tool_timeout_sec",
                                                   (double)s->ai_tool_timeout_sec);
        s->ai_tool_auto_rounds = (int)json_obj_num(jset, "ai_tool_auto_rounds",
                                                   (double)s->ai_tool_auto_rounds);
        s->ai_settings_tool_enabled = json_obj_bool(jset, "ai_settings_tool_enabled",
                                                    s->ai_settings_tool_enabled);
        s->auto_connect = json_obj_bool(jset, "auto_connect", s->auto_connect);
        if ((sv = json_obj_str(jset, "auto_connect_session"))) {
            field_copy(s->auto_connect_session,
                       sizeof(s->auto_connect_session), sv);
        }
        s->paste_confirm = json_obj_bool(jset, "paste_confirm", s->paste_confirm);
        s->clear_erases_scrollback = json_obj_bool(jset, "clear_erases_scrollback",
                                                   s->clear_erases_scrollback);
        {
            const char *aw = json_obj_str(jset, "alt_screen_wheel");
            if (aw) s->alt_screen_wheel = strcmp(aw, "arrows") == 0
                                              ? ALT_WHEEL_ARROWS : ALT_WHEEL_NOTHING;
        }
        {
            /* An unknown word, or a value that is not a string, is the default. */
            const char *rp = json_obj_str(jset, "rclick_paste");
            s->rclick_paste = RCLICK_PASTE_HOLD_250;
            for (int m = 0; rp && m < RCLICK_PASTE_COUNT; m++)
                if (strcmp(rp, k_rclick_words[m]) == 0) s->rclick_paste = m;
        }
        s->open_session_manager_at_start =
            json_obj_bool(jset, "open_session_manager_at_start",
                          s->open_session_manager_at_start);

        /* Debug log. Old configs simply lack these keys and keep the defaults. */
        const int has_debug_enabled = json_obj_get(jset, "debug_enabled") != NULL;
        s->debug_enabled = json_obj_bool(jset, "debug_enabled", s->debug_enabled);
        {
            const JsonNode *jl = json_obj_get(jset, "debug_levels");
            if (jl && jl->type == JSON_OBJECT) {
                for (int i = 0; i < (int)DLOG_CAT_COUNT; i++) {
                    const char *lv = json_obj_str(jl, dlog_cat_name(i));
                    int parsed = dlog_level_from_name(lv);   /* unknown name: keep the default */
                    if (parsed >= 0) s->debug_levels[i] = (unsigned char)parsed;
                }
            }
        }
        /* The flat spelling (debug_level_<category>, debug_issue_screenshot) is read too, so a
         * hand-edited config works whichever the docs show; only the nested form is written. */
        for (int i = 0; i < (int)DLOG_CAT_COUNT; i++) {
            char dkey[48];
            (void)snprintf(dkey, sizeof(dkey), "debug_level_%s", dlog_cat_name(i));
            int parsed = dlog_level_from_name(json_obj_str(jset, dkey));
            if (parsed >= 0) s->debug_levels[i] = (unsigned char)parsed;
        }
        s->debug_include_content = json_obj_bool(jset, "debug_include_content", s->debug_include_content);
        s->debug_screenshot = json_obj_bool(jset, "debug_screenshot", s->debug_screenshot);
        s->debug_screenshot = json_obj_bool(jset, "debug_issue_screenshot", s->debug_screenshot);
        s->debug_recorder = json_obj_bool(jset, "debug_recorder", s->debug_recorder);
        {
            int parsed = dlog_level_from_name(json_obj_str(jset, "debug_recorder_level"));
            if (parsed >= 0) s->debug_recorder_level = (unsigned char)parsed;
        }
        if ((sv = json_obj_str(jset, "debug_log_dir"))) {
            field_copy(s->debug_log_dir, sizeof(s->debug_log_dir), sv);
        }
        s->debug_max_file_mb = (int)json_obj_num(jset, "debug_max_file_mb", (double)s->debug_max_file_mb);
        s->debug_max_total_mb = (int)json_obj_num(jset, "debug_max_total_mb", (double)s->debug_max_total_mb);
        /* Migration: the old raw-byte switch "debug_terminal": true becomes debugging on, the
         * terminal category at Trace and content on (the user had already opted in to the
         * bytes). Only when the new switch is absent, so it happens once: debug_terminal is
         * never written back. */
        if (s->debug_terminal && !has_debug_enabled) {
            s->debug_enabled = 1;
            s->debug_levels[DLOG_TERM] = (unsigned char)DLOG_LVL_TRACE;
            s->debug_include_content = 1;
        }
        /* The old "ai_auto_approve_all" boolean key is dropped and ignored
         * on read -- no migration, callers get the default. */

        /* The session policy for new sessions. First match wins:
         *
         *   1. "ai_policy_default", the one key this version writes. Its
         *      level "sensitive" was "unknown" before v1.3.57; both are read
         *      (cmd_policy_stop_from_name()).
         *   2. "ai_auto_approve_mode" (v1.1.16): a five-mode auto-approve
         *      set, with no ceiling of its own.
         *   3. "ai_auto_approve_default" (pre-v1.1.16): the numeric form of
         *      the same thing, 0 -> off, 1 -> safe, 2 -> safe+write,
         *      3 -> all (old 2 lands on the *third* mode, not the second --
         *      inserting CMD_SENSITIVE shifted what the numbers mean).
         *
         * Rules 2 and 3 both land on ceiling `read`, and on unattended
         * `read` for any mode except "off". That looks lossy, and is -- but
         * only of intent that never took effect. The old permit-write flag
         * was per session and ALWAYS started off, so a fresh session blocked
         * everything above READ before the auto-approve gate ever saw it:
         * READ was the only category that could actually run unattended,
         * whatever the stored mode said. Migrating the mode's top category
         * onto the new ceiling instead would start new sessions more
         * permissively than the same config starts them today, and a
         * migration must never do that. The user raises the ceiling
         * deliberately, in Settings or in the status line.
         *
         * Save writes "ai_policy_default" only; neither old key is written
         * back.
         *
         * Since 2026-10-18 (2026-10-18-ai-auto-approve-button-design.md
         * section 2) cmd_policy_from_token() rounds a split marker down:
         * an older exe's "write/read" loads as "write/none" (Auto-approve
         * off) and is written back that way on the next save. Lossy and
         * one-way, by the maintainer's decision. The legacy migrations
         * above land on "read/none" or "read/read", both legal. */
        if ((sv = json_obj_str(jset, "ai_policy_default"))) {
            cmd_policy_from_token(sv, &s->ai_policy_default);
        } else {
            /* Was the superseded setting on at all? "off" and anything
             * unrecognised count as off, so a corrupt value can only ever
             * migrate to the safer state. */
            static const char *const k_legacy_on_modes[5] = {
                "safe", "safe+unknown", "safe+write", "safe+unknown+write", "all"
            };
            int legacy_on = 0;
            if ((sv = json_obj_str(jset, "ai_auto_approve_mode"))) {
                for (int i = 0; i < 5; i++)
                    if (strcmp(sv, k_legacy_on_modes[i]) == 0) { legacy_on = 1; break; }
            } else {
                int num = (int)json_obj_num(jset, "ai_auto_approve_default", 0.0);
                legacy_on = (num >= 1 && num <= 3);
            }
            s->ai_policy_default.allowed = CMD_READ;
            s->ai_policy_default.unattended = legacy_on ? CMD_READ : POLICY_NONE;
        }

        /* Voice. A file lacking "voice_enabled" keeps it off (the default):
         * unlike ai_enabled there is no first-load rule. */
        s->voice_enabled = json_obj_bool(jset, "voice_enabled", s->voice_enabled);
        s->voice_stt_use_ai = json_obj_bool(jset, "voice_stt_use_ai", s->voice_stt_use_ai);
        if ((sv = json_obj_str(jset, "voice_stt_provider"))) {
            field_copy(s->voice_stt_provider, sizeof(s->voice_stt_provider), sv);
        }
        if ((sv = json_obj_str(jset, "voice_stt_url"))) {
            field_copy(s->voice_stt_url, sizeof(s->voice_stt_url), sv);
        }
        if ((sv = json_obj_str(jset, "voice_stt_model"))) {
            field_copy(s->voice_stt_model, sizeof(s->voice_stt_model), sv);
        }
        if ((sv = json_obj_str(jset, "voice_stt_live_model"))) {
            field_copy(s->voice_stt_live_model, sizeof(s->voice_stt_live_model), sv);
        }
        if ((sv = json_obj_str(jset, "voice_stt_language"))) {
            field_copy(s->voice_stt_language, sizeof(s->voice_stt_language), sv);
        }
        if ((sv = json_obj_str(jset, "stt_api_key"))) {
            load_stt_key(sv, s, &migrated);
        }
        /* Written beside a blob that could not be read, so its provider is not
         * forgotten; a binding inside the value wins. settings_validate() falls
         * back to the stored provider. */
        if (!s->stt_api_key_for[0] && (s->stt_api_key[0] || s->stt_api_key_enc_preserved[0]) &&
            (sv = json_obj_str(jset, "stt_api_key_for"))) {
            field_copy(s->stt_api_key_for, sizeof(s->stt_api_key_for), sv);
        }
        if ((sv = json_obj_str(jset, "voice_input_device"))) {
            field_copy(s->voice_input_device, sizeof(s->voice_input_device), sv);
        }
        if ((sv = json_obj_str(jset, "voice_input_device_name"))) {
            field_copy(s->voice_input_device_name, sizeof(s->voice_input_device_name), sv);
        }
        s->voice_mic_gain_db = voice_gain_clamp((int)json_obj_num(jset, "voice_mic_gain_db",
                                                                  (double)s->voice_mic_gain_db));
        s->voice_ptt_key = voice_ptt_key_from_json(json_obj_str(jset, "voice_ptt_key"));
        s->voice_ptt_mode = voice_ptt_mode_from_json(json_obj_str(jset, "voice_ptt_mode"));
        s->voice_mic_delay_ms = (int)json_obj_num(jset, "voice_mic_delay_ms",
                                                  (double)s->voice_mic_delay_ms);
        s->voice_auto_send = json_obj_bool(jset, "voice_auto_send", s->voice_auto_send);
        s->voice_mode = voice_mode_from_json(json_obj_str(jset, "voice_mode"));
        s->voice_pause_ms = voice_pause_clamp((int)json_obj_num(jset, "voice_pause_ms",
                                                                (double)s->voice_pause_ms));
        s->voice_conv_mute_speaking = json_obj_bool(jset, "voice_conv_mute_speaking",
                                                    s->voice_conv_mute_speaking);
        if ((sv = json_obj_str(jset, "voice_windows_voice"))) {
            field_copy(s->voice_windows_voice, sizeof(s->voice_windows_voice), sv);
        }
        if ((sv = json_obj_str(jset, "voice_windows_voice_name"))) {
            field_copy(s->voice_windows_voice_name, sizeof(s->voice_windows_voice_name), sv);
        }
        s->voice_speech_engine = voice_speech_from_json(json_obj_str(jset, "voice_speech_engine"));
        if ((sv = json_obj_str(jset, "voice_tts_provider"))) {
            field_copy(s->voice_tts_provider, sizeof(s->voice_tts_provider), sv);
        }
        if ((sv = json_obj_str(jset, "voice_tts_url"))) {
            field_copy(s->voice_tts_url, sizeof(s->voice_tts_url), sv);
        }
        if ((sv = json_obj_str(jset, "voice_tts_base"))) {
            field_copy(s->voice_tts_base, sizeof(s->voice_tts_base), sv);
        }
        if ((sv = json_obj_str(jset, "tts_api_key"))) {
            load_tts_key(sv, s, &migrated);
        }
        {
            double v = json_obj_num(jset, "voice_speed", (double)s->voice_speed);
            if (v < 0.0) v = 0.0;           /* the cast below needs a number that fits */
            if (v > 1000.0) v = 1000.0;
            s->voice_speed = voice_speed_snap((int)v);
        }
        if ((sv = json_obj_str(jset, "voice_ai_voice"))) {
            field_copy(s->voice_ai_voice, sizeof(s->voice_ai_voice), sv);
        }
        if ((sv = json_obj_str(jset, "voice_ai_tts_model"))) {
            field_copy(s->voice_ai_tts_model, sizeof(s->voice_ai_tts_model), sv);
        }
        if ((sv = json_obj_str(jset, "voice_ai_style"))) {
            field_copy(s->voice_ai_style, sizeof(s->voice_ai_style), sv);
        }
        /* One-time migrations of untouched voice defaults, keyed on the internal
         * marker "voice_defaults_rev" (written by every save, not an upgrade-notice
         * key). Nothing is saved here (the demo and read-only callers load the
         * real config): the report says so, the launch path saves, and until a
         * save writes the marker a migration simply applies again on every load.
         * rev < 2 (1.2.92 and before): that build always wrote Right Ctrl + Hold
         * and re-saved every config it opened, so with voice off the old pair
         * says nothing about a choice: move to Right Shift + Toggle.
         * rev < 3: the language had no default (empty); an empty one becomes
         * English (UK). A chosen language is never touched, and rev 3 keeps a
         * deliberate Auto-detect. */
        double voice_rev = json_obj_num(jset, "voice_defaults_rev", 0.0);   /* a double: no int cast of NaN or 1e30 */
        if (voice_rev < 2 && !s->voice_enabled
            && s->voice_ptt_key == (int)VOICE_PTT_RIGHT_CTRL
            && s->voice_ptt_mode == (int)VOICE_MODE_HOLD) {
            s->voice_ptt_key = (int)VOICE_PTT_RIGHT_SHIFT;
            s->voice_ptt_mode = (int)VOICE_MODE_TOGGLE;
            rep->voice_migrated = 1;
        }
        if (voice_rev < 3 && s->voice_stt_language[0] == '\0') {
            field_copy(s->voice_stt_language, sizeof(s->voice_stt_language), VOICE_LANG_DEFAULT);
            rep->voice_migrated = 1;
            rep->voice_lang_migrated = 1;
        }
        settings_validate(s);
    }

    /* "ai_enabled": a saved value wins. A file that lacks it (a config from
     * before the switch, or one an older exe re-saved without it) gets the
     * first-load rule: on when an API key is set up, counting a blob this
     * user cannot decrypt (kept in ai_api_key_enc_preserved), else off.
     * This runs after load_secret() so the preserved blob counts. */
    {
        Settings *s = &cfg->settings;
        if (jset && jset->type == JSON_OBJECT && json_obj_get(jset, "ai_enabled")) {
            s->ai_enabled = json_obj_bool(jset, "ai_enabled", 0);
        } else {
            s->ai_enabled = (s->ai_api_key[0] != '\0'
                             || s->ai_api_key_enc_preserved[0] != '\0') ? 1 : 0;
            rep->ai_enabled_decided = 1;
        }
    }

    /* Which known keys the file lacks, for the upgrade notice. */
    {
        const int have_set = jset && jset->type == JSON_OBJECT;
        size_t nkeys = 0;
        const ConfigSettingKey *keys = config_setting_keys(&nkeys);
        for (size_t i = 0u; i < nkeys && rep->missing_count < CFG_KEYS_MAX; i++) {
            int present = 0;
            if (have_set) {
                present = json_obj_get(jset, keys[i].key) != NULL;
                for (int l = 0; !present && l < 2; l++) {
                    if (keys[i].legacy[l] && json_obj_get(jset, keys[i].legacy[l]))
                        present = 1;
                }
            }
            if (!present) rep->missing[rep->missing_count++] = (unsigned char)i;
        }
    }

    /* ---- Profiles ---- */
    JsonNode *jprofs = json_obj_get(root, "profiles");
    if (jprofs && jprofs->type == JSON_ARRAY) {
        size_t n = vec_size(&jprofs->as.arr);
        for (size_t i = 0u; i < n; i++) {
            const JsonNode *jp = (const JsonNode *)vec_get(&jprofs->as.arr, i);
            if (!jp || jp->type != JSON_OBJECT) {
                continue;
            }
            Profile *pr = config_profile_new();
            const char *sv;

            if ((sv = json_obj_str(jp, "name"))) {
                field_copy(pr->name, sizeof(pr->name), sv);
            }
            /* Missing key (older config) keeps the "ssh" default that
             * config_profile_new() already set. */
            if ((sv = json_obj_str(jp, "kind"))) {
                field_copy(pr->kind, sizeof(pr->kind), sv);
            }
            if ((sv = json_obj_str(jp, "host"))) {
                field_copy(pr->host, sizeof(pr->host), sv);
            }
            pr->port = (int)json_obj_num(jp, "port", 22.0);
            if ((sv = json_obj_str(jp, "username"))) {
                field_copy(pr->username, sizeof(pr->username), sv);
            }
            sv = json_obj_str(jp, "auth_type");
            if (sv && strcmp(sv, "key") == 0) {
                pr->auth_type = AUTH_KEY;
            } else {
                pr->auth_type = AUTH_PASSWORD;
            }
            if ((sv = json_obj_str(jp, "password"))) {
                load_secret(sv, pr->password, sizeof(pr->password),
                            pr->password_enc_preserved, sizeof(pr->password_enc_preserved),
                            &migrated, CFG_STR_MAX);
            }
            if ((sv = json_obj_str(jp, "key_path"))) {
                field_copy(pr->key_path, sizeof(pr->key_path), sv);
            }
            if ((sv = json_obj_str(jp, "shell"))) {
                field_copy(pr->shell, sizeof(pr->shell), sv);
            }
            if ((sv = json_obj_str(jp, "ai_notes"))) {
                field_copy(pr->ai_notes, sizeof(pr->ai_notes), sv);
            }
            /* Missing key (older config) keeps the "auto" default that
             * config_profile_new() already set. */
            if ((sv = json_obj_str(jp, "platform"))) {
                field_copy(pr->platform, sizeof(pr->platform), sv);
            }
            /* Missing key keeps "auto"; an unknown token is kept verbatim
             * and read as Auto (top_anchor_mode_from_name). */
            if ((sv = json_obj_str(jp, "top_anchor"))) {
                field_copy(pr->top_anchor, sizeof(pr->top_anchor), sv);
            }
            pr->run_as_admin = json_obj_bool(jp, "run_as_admin", 0) ? 1 : 0;
            vec_push(&cfg->profiles, pr);
        }
    }

    wipe_json_strings(root);
    json_free(root);

    /* At least one legacy-encrypted secret decrypted successfully above:
     * re-save immediately so it is written back as DPAPI rather than
     * lingering in the weaker MachineGuid-derived format. A failed save
     * here just means the migration is retried on the next load/save --
     * the config the caller gets back is correct either way. */
    cfg->loaded_migrated = migrated;
    if (migrated) {
        (void)config_save(cfg, path);
    }

    return cfg;
}

Config *config_load_ex(const char *path, ConfigLoadStatus *status_out)
{
    ConfigLoadReport rep;
    Config *cfg = config_load_report(path, &rep);
    if (status_out) *status_out = rep.status;
    return cfg;
}

Config *config_load(const char *path)
{
    return config_load_ex(path, NULL);
}
