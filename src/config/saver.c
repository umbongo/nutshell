/* config_save(): streams the config as JSON to a private temp file and renames
 * it over the target. */
#include "config_internal.h"
#include "ai_prompt.h"
#include "thinking_mode.h"
#include "xmalloc.h"
#include "secure_zero.h"
#include "crypto.h"
#include "file_replace.h"
#include "voice_config.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

/* Opens path for writing, first removing any stale file there so an old
 * file's wider mode is not inherited. On POSIX the new file is created
 * 0600 whatever the umask. On Windows _open with
 * _S_IREAD | _S_IWRITE is equivalent to fopen (an ordinary writable file
 * inheriting the folder's ACL); the secrets inside are protected by DPAPI.
 * Returns NULL on failure, like fopen(). */
static FILE *open_private_for_write(const char *path)
{
    (void)remove(path);
#ifdef _WIN32
    int fd = _open(path, _O_WRONLY | _O_CREAT | _O_TRUNC, _S_IREAD | _S_IWRITE);
    if (fd < 0) return NULL;
    FILE *f = _fdopen(fd, "w");
    if (!f) _close(fd);
#else
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, S_IRUSR | S_IWUSR);
    if (fd < 0) return NULL;
    FILE *f = fdopen(fd, "w");
    if (!f) close(fd);
#endif
    return f;
}

/* Sends what was written to f on to the disk itself. Without it the rename can
 * reach the disk before the data does, and a power cut right after a save leaves
 * an empty or half-written file under the real name. 0 when done. */
static int flush_to_disk(FILE *f)
{
    if (fflush(f) != 0) return -1;
#ifdef _WIN32
    return _commit(_fileno(f));
#else
    return fsync(fileno(f));
#endif
}

/* ---- JSON string output helper -------------------------------------------- */

/* Write s as a quoted, JSON-escaped string to f.
 * Format strings are fixed literals — no user-controlled format args. */
static void fprint_json_str(FILE *f, const char *s)
{
    fputc('"', f);
    for (const char *p = s; *p != '\0'; p++) {
        unsigned char c = (unsigned char)*p;
        switch (c) {
            case '"':  fputs("\\\"", f); break;
            case '\\': fputs("\\\\", f); break;
            case '\n': fputs("\\n",  f); break;
            case '\r': fputs("\\r",  f); break;
            case '\t': fputs("\\t",  f); break;
            default:
                if (c < 0x20) {
                    /* L-3: escape control characters below 0x20 per RFC 8259 */
                    fprintf(f, "\\u%04x", (unsigned int)c);
                } else {
                    fputc((int)c, f);
                }
                break;
        }
    }
    fputc('"', f);
}

int config_save(const Config *cfg, const char *path)
{
    if (!cfg || !path || path[0] == '\0') {
        /* An empty path means the caller could not find anywhere safe to
         * write (see config_fallback_path()) -- never fall through to
         * building a relative ".tmp" path, which would silently land in
         * the process's current working directory. */
        return -1;
    }

    const Settings *s = &cfg->settings;
    size_t n = vec_size(&cfg->profiles);

    /* M-2: encrypt every secret BEFORE opening or writing the temp file,
     * and abort the whole save -- the file on disk is left completely
     * untouched -- the moment any of them fails. secret_prepare() used to
     * be called while streaming the file (as save_secret()) and fell back
     * to writing "" on a DPAPI failure, so a save (including the automatic
     * migration re-save inside config_load()) could silently wipe a
     * password or API key that had decrypted, or was preserved, just fine
     * a moment earlier. Preparing every blob up front also means each
     * secret is only ever encrypted once per save. */
    char ai_api_key_blob[CFG_BLOB_MAX];
    if (secret_prepare(s->ai_api_key, s->ai_api_key_enc_preserved,
                        ai_api_key_blob, sizeof(ai_api_key_blob)) != CRYPTO_OK) {
        secure_zero(ai_api_key_blob, sizeof(ai_api_key_blob));
        return -1;
    }

    char stt_api_key_blob[CFG_BLOB_MAX];
    if (stt_secret_prepare(s, stt_api_key_blob, sizeof(stt_api_key_blob)) != CRYPTO_OK) {
        secure_zero(stt_api_key_blob, sizeof(stt_api_key_blob));
        secure_zero(ai_api_key_blob, sizeof(ai_api_key_blob));
        return -1;
    }

    char tts_api_key_blob[CFG_BLOB_MAX];
    if (tts_secret_prepare(s, tts_api_key_blob, sizeof(tts_api_key_blob)) != CRYPTO_OK) {
        secure_zero(tts_api_key_blob, sizeof(tts_api_key_blob));
        secure_zero(stt_api_key_blob, sizeof(stt_api_key_blob));
        secure_zero(ai_api_key_blob, sizeof(ai_api_key_blob));
        return -1;
    }

    char (*pw_blobs)[CFG_BLOB_MAX] = NULL;
    if (n > 0u) {
        pw_blobs = xmalloc(n * sizeof(*pw_blobs));
        for (size_t i = 0u; i < n; i++) {
            const Profile *pr = (const Profile *)vec_get(&cfg->profiles, i);
            if (secret_prepare(pr->password, pr->password_enc_preserved,
                                pw_blobs[i], CFG_BLOB_MAX) != CRYPTO_OK) {
                for (size_t j = 0u; j <= i; j++) {
                    secure_zero(pw_blobs[j], CFG_BLOB_MAX);
                }
                free(pw_blobs);
                secure_zero(ai_api_key_blob, sizeof(ai_api_key_blob));
                secure_zero(stt_api_key_blob, sizeof(stt_api_key_blob));
                secure_zero(tts_api_key_blob, sizeof(tts_api_key_blob));
                return -1;
            }
        }
    }

    /* M-4: write to a temp file first, then atomically replace the target.
     * This prevents data loss if the process crashes mid-write. */
    size_t plen = strlen(path);
    char *tmp_path = xmalloc(plen + 5u);
    memcpy(tmp_path, path, plen);
    memcpy(tmp_path + plen, ".tmp", 5u);

    FILE *f = open_private_for_write(tmp_path);
    if (!f) {
        free(tmp_path);
        if (pw_blobs) {
            for (size_t i = 0u; i < n; i++) secure_zero(pw_blobs[i], CFG_BLOB_MAX);
            free(pw_blobs);
        }
        secure_zero(ai_api_key_blob, sizeof(ai_api_key_blob));
        secure_zero(stt_api_key_blob, sizeof(stt_api_key_blob));
        secure_zero(tts_api_key_blob, sizeof(tts_api_key_blob));
        return -1;
    }

    fputs("{\n  \"settings\": {\n", f);
    fputs("    \"font\": ", f);
    fprint_json_str(f, s->font);
    fputs(",\n", f);
    fputs("    \"ai_font\": ", f);
    fprint_json_str(f, s->ai_font);
    fputs(",\n", f);
    fprintf(f, "    \"font_size\": %d,\n", s->font_size);
    fprintf(f, "    \"scrollback_lines\": %d,\n", s->scrollback_lines);
    fprintf(f, "    \"paste_delay_ms\": %d,\n", s->paste_delay_ms);
    fprintf(f, "    \"logging_enabled\": %s,\n",
            s->logging_enabled ? "true" : "false");
    fprintf(f, "    \"debug_enabled\": %s,\n", s->debug_enabled ? "true" : "false");
    fputs("    \"debug_levels\": {", f);
    for (int di = 0; di < (int)DLOG_CAT_COUNT; di++) {
        const char *ln = dlog_level_name((int)s->debug_levels[di]);
        fprintf(f, "%s\"%s\": \"%s\"", di ? ", " : "", dlog_cat_name(di), ln ? ln : "info");
    }
    fputs("},\n", f);
    fprintf(f, "    \"debug_include_content\": %s,\n", s->debug_include_content ? "true" : "false");
    fprintf(f, "    \"debug_screenshot\": %s,\n", s->debug_screenshot ? "true" : "false");
    fprintf(f, "    \"debug_recorder\": %s,\n", s->debug_recorder ? "true" : "false");
    {
        const char *rl = dlog_level_name((int)s->debug_recorder_level);
        fprintf(f, "    \"debug_recorder_level\": \"%s\",\n", rl ? rl : "trace");
    }
    fputs("    \"debug_log_dir\": ", f);
    fprint_json_str(f, s->debug_log_dir);
    fputs(",\n", f);
    fprintf(f, "    \"debug_max_file_mb\": %d,\n", s->debug_max_file_mb);
    fprintf(f, "    \"debug_max_total_mb\": %d,\n", s->debug_max_total_mb);
    fputs("    \"log_format\": ", f);
    fprint_json_str(f, s->log_format);
    fputs(",\n", f);
    fputs("    \"log_dir\": ", f);
    fprint_json_str(f, s->log_dir);
    fputs(",\n", f);
    fputs("    \"host_key_verification\": ", f);
    fprint_json_str(f, s->host_key_verification);
    fputs(",\n", f);
    fputs("    \"foreground_colour\": ", f);
    fprint_json_str(f, s->foreground_colour);
    fputs(",\n", f);
    fputs("    \"background_colour\": ", f);
    fprint_json_str(f, s->background_colour);
    fputs(",\n", f);
    fputs("    \"colour_scheme\": ", f);
    fprint_json_str(f, s->colour_scheme);
    fputs(",\n", f);
    fputs("    \"ai_provider\": ", f);
    fprint_json_str(f, s->ai_provider);
    fputs(",\n", f);
    fprintf(f, "    \"ai_enabled\": %s,\n", s->ai_enabled ? "true" : "false");
    fputs("    \"ai_custom_url\": ", f);
    fprint_json_str(f, s->ai_custom_url);
    fputs(",\n", f);
    fputs("    \"ai_custom_model\": ", f);
    fprint_json_str(f, s->ai_custom_model);
    fputs(",\n", f);
    fputs("    \"ai_api_key\": ", f);
    fprint_json_str(f, ai_api_key_blob);
    fputs(",\n", f);
    fputs("    \"ai_system_notes\": ", f);
    fprint_json_str(f, s->ai_system_notes);
    fputs(",\n", f);
    fprintf(f, "    \"ai_runcmd_mode\": \"%s\",\n",
            s->ai_runcmd_mode == AI_RUNCMD_ON ? "on"
            : s->ai_runcmd_mode == AI_RUNCMD_OFF ? "off" : "automatic");
    fprintf(f, "    \"ai_thinking_mode\": \"%s\",\n",
            think_pref_name((ThinkPref)s->ai_thinking_mode));
    fprintf(f, "    \"ai_fullscreen_typing\": %s,\n",
            s->ai_fullscreen_typing ? "true" : "false");
    fprintf(f, "    \"ai_save_reasoning\": \"%s\",\n",
            s->ai_save_reasoning == AI_SAVE_REASONING_YES ? "yes"
            : s->ai_save_reasoning == AI_SAVE_REASONING_NO ? "no" : "ask");
    fprintf(f, "    \"ssh_user_idle_timeout_mins\": %d,\n",
            s->ssh_user_idle_timeout_mins);
    fprintf(f, "    \"markdown_render_enabled\": %s,\n",
            s->markdown_render_enabled ? "true" : "false");
    fprintf(f, "    \"ai_max_context_lines\": %d,\n", s->ai_max_context_lines);
    fprintf(f, "    \"ai_tool_timeout_sec\": %d,\n", s->ai_tool_timeout_sec);
    fprintf(f, "    \"ai_tool_auto_rounds\": %d,\n", s->ai_tool_auto_rounds);
    fprintf(f, "    \"ai_settings_tool_enabled\": %s,\n",
            s->ai_settings_tool_enabled ? "true" : "false");
    fprintf(f, "    \"auto_connect\": %s,\n",
            s->auto_connect ? "true" : "false");
    fputs("    \"auto_connect_session\": ", f);
    fprint_json_str(f, s->auto_connect_session);
    fputs(",\n", f);
    fprintf(f, "    \"paste_confirm\": %s,\n",
            s->paste_confirm ? "true" : "false");
    fprintf(f, "    \"clear_erases_scrollback\": %s,\n",
            s->clear_erases_scrollback ? "true" : "false");
    fprintf(f, "    \"alt_screen_wheel\": \"%s\",\n",
            s->alt_screen_wheel == ALT_WHEEL_ARROWS ? "arrows" : "nothing");
    fprintf(f, "    \"rclick_paste\": \"%s\",\n",
            k_rclick_words[s->rclick_paste >= 0 && s->rclick_paste < RCLICK_PASTE_COUNT
                           ? s->rclick_paste : RCLICK_PASTE_HOLD_250]);
    fprintf(f, "    \"open_session_manager_at_start\": %s,\n",
            s->open_session_manager_at_start ? "true" : "false");
    {
        char policy_tok[32];
        cmd_policy_to_token(s->ai_policy_default, policy_tok, sizeof(policy_tok));
        fputs("    \"ai_policy_default\": ", f);
        fprint_json_str(f, policy_tok);
    }
    fputs(",\n", f);
    fprintf(f, "    \"voice_enabled\": %s,\n", s->voice_enabled ? "true" : "false");
    fprintf(f, "    \"voice_stt_use_ai\": %s,\n", s->voice_stt_use_ai ? "true" : "false");
    fputs("    \"voice_stt_provider\": ", f);
    fprint_json_str(f, s->voice_stt_provider);
    fputs(",\n", f);
    fputs("    \"voice_stt_url\": ", f);
    fprint_json_str(f, s->voice_stt_url);
    fputs(",\n", f);
    fputs("    \"voice_stt_model\": ", f);
    fprint_json_str(f, s->voice_stt_model);
    fputs(",\n", f);
    fputs("    \"voice_stt_live_model\": ", f);
    fprint_json_str(f, s->voice_stt_live_model);
    fputs(",\n", f);
    fputs("    \"voice_stt_language\": ", f);
    fprint_json_str(f, s->voice_stt_language);
    fputs(",\n", f);
    fputs("    \"stt_api_key\": ", f);
    fprint_json_str(f, stt_api_key_blob);
    if (!s->stt_api_key[0] && s->stt_api_key_enc_preserved[0] && s->stt_api_key_for[0]) {
        fputs(",\n    \"stt_api_key_for\": ", f);
        fprint_json_str(f, s->stt_api_key_for);
    }
    fputs(",\n", f);
    fputs("    \"voice_input_device\": ", f);
    fprint_json_str(f, s->voice_input_device);
    fputs(",\n", f);
    fputs("    \"voice_input_device_name\": ", f);
    fprint_json_str(f, s->voice_input_device_name);
    fputs(",\n", f);
    fprintf(f, "    \"voice_mic_gain_db\": %d,\n", s->voice_mic_gain_db);
    fputs("    \"voice_ptt_key\": ", f);
    fprint_json_str(f, voice_ptt_key_json(s->voice_ptt_key));
    fputs(",\n", f);
    fputs("    \"voice_ptt_mode\": ", f);
    fprint_json_str(f, voice_ptt_mode_json(s->voice_ptt_mode));
    fputs(",\n", f);
    fprintf(f, "    \"voice_mic_delay_ms\": %d,\n", s->voice_mic_delay_ms);
    fprintf(f, "    \"voice_auto_send\": %s,\n", s->voice_auto_send ? "true" : "false");
    fputs("    \"voice_mode\": ", f);
    fprint_json_str(f, voice_mode_json(s->voice_mode));
    fputs(",\n", f);
    fprintf(f, "    \"voice_pause_ms\": %d,\n", voice_pause_round(s->voice_pause_ms));
    fprintf(f, "    \"voice_conv_mute_speaking\": %s,\n", s->voice_conv_mute_speaking ? "true" : "false");
    fputs("    \"voice_windows_voice\": ", f);
    fprint_json_str(f, s->voice_windows_voice);
    fputs(",\n", f);
    fputs("    \"voice_windows_voice_name\": ", f);
    fprint_json_str(f, s->voice_windows_voice_name);
    fputs(",\n", f);
    fputs("    \"voice_speech_engine\": ", f);
    fprint_json_str(f, voice_speech_json(s->voice_speech_engine));
    fputs(",\n", f);
    fputs("    \"voice_tts_provider\": ", f);
    fprint_json_str(f, s->voice_tts_provider);
    fputs(",\n", f);
    fputs("    \"voice_tts_url\": ", f);
    fprint_json_str(f, s->voice_tts_url);
    fputs(",\n", f);
    fputs("    \"voice_tts_base\": ", f);
    fprint_json_str(f, s->voice_tts_base);
    fputs(",\n", f);
    fputs("    \"tts_api_key\": ", f);
    fprint_json_str(f, tts_api_key_blob);
    fputs(",\n", f);
    fputs("    \"voice_ai_voice\": ", f);
    fprint_json_str(f, s->voice_ai_voice);
    fputs(",\n", f);
    fprintf(f, "    \"voice_speed\": %d,\n", s->voice_speed);
    fputs("    \"voice_ai_tts_model\": ", f);
    fprint_json_str(f, s->voice_ai_tts_model);
    fputs(",\n", f);
    fputs("    \"voice_ai_style\": ", f);
    fprint_json_str(f, s->voice_ai_style);
    fputs(",\n", f);
    /* Internal marker, last and not in k_setting_keys: see config_load_report. */
    fputs("    \"voice_defaults_rev\": 3\n", f);
    fputs("  },\n  \"profiles\": [\n", f);

    for (size_t i = 0u; i < n; i++) {
        const Profile *pr = (const Profile *)vec_get(&cfg->profiles, i);
        fputs("    {\n", f);
        fputs("      \"name\": ", f);
        fprint_json_str(f, pr->name);
        fputs(",\n", f);
        fputs("      \"kind\": ", f);
        fprint_json_str(f, pr->kind);
        fputs(",\n", f);
        fputs("      \"host\": ", f);
        fprint_json_str(f, pr->host);
        fputs(",\n", f);
        fprintf(f, "      \"port\": %d,\n", pr->port);
        fputs("      \"username\": ", f);
        fprint_json_str(f, pr->username);
        fputs(",\n", f);
        fprintf(f, "      \"auth_type\": \"%s\",\n",
                pr->auth_type == AUTH_KEY ? "key" : "password");
        fputs("      \"password\": ", f);
        fprint_json_str(f, pw_blobs[i]);
        fputs(",\n", f);
        fputs("      \"key_path\": ", f);
        fprint_json_str(f, pr->key_path);
        fputs(",\n", f);
        fputs("      \"shell\": ", f);
        fprint_json_str(f, pr->shell);
        fputs(",\n", f);
        fputs("      \"ai_notes\": ", f);
        fprint_json_str(f, pr->ai_notes);
        fputs(",\n", f);
        fputs("      \"platform\": ", f);
        fprint_json_str(f, pr->platform);
        fputs(",\n", f);
        fputs("      \"top_anchor\": ", f);
        fprint_json_str(f, pr->top_anchor);
        fprintf(f, ",\n      \"run_as_admin\": %s",
                pr->run_as_admin ? "true" : "false");
        fputs("\n    }", f);
        if (i + 1u < n) {
            fputc(',', f);
        }
        fputc('\n', f);
    }

    fputs("  ]\n}\n", f);

    /* M5: a write error anywhere above (disk full, a transient I/O error)
     * only ever shows up here, at fflush/fclose time -- stdio buffers
     * output and a single fputs()/fprintf() call has no useful return value
     * to check for it. ferror() must be read BEFORE fclose(), which resets
     * the stream's error indicator; fclose()'s own return additionally
     * catches the final flush failing. Either one means the temp file is
     * incomplete or corrupt: remove it (it holds nothing the real config
     * file at `path` doesn't already have -- only encrypted blobs, no
     * plaintext secrets, but still not worth leaving around) and leave the
     * real file at `path` completely untouched, rather than renaming
     * something broken over it. */
    int write_failed = ferror(f) || flush_to_disk(f) != 0;
    if (fclose(f) != 0) write_failed = 1;
    if (write_failed) {
        (void)remove(tmp_path);
        free(tmp_path);
        if (pw_blobs) {
            for (size_t i = 0u; i < n; i++) secure_zero(pw_blobs[i], CFG_BLOB_MAX);
            free(pw_blobs);
        }
        secure_zero(ai_api_key_blob, sizeof(ai_api_key_blob));
        secure_zero(stt_api_key_blob, sizeof(stt_api_key_blob));
        secure_zero(tts_api_key_blob, sizeof(tts_api_key_blob));
        return -1;
    }

    /* Atomically replace the real config file with the completed temp file. */
    int moved = file_replace(tmp_path, path);
    if (moved != 0) {
        /* The temp file never made it into place -- clean it up rather
         * than leaving an orphaned ".tmp" (holding the same encrypted
         * blobs as the real file) beside the config indefinitely. The real
         * file at `path`, if any, is untouched either way. */
        (void)remove(tmp_path);
    }
    free(tmp_path);

    if (pw_blobs) {
        for (size_t i = 0u; i < n; i++) secure_zero(pw_blobs[i], CFG_BLOB_MAX);
        free(pw_blobs);
    }
    secure_zero(ai_api_key_blob, sizeof(ai_api_key_blob));
    secure_zero(stt_api_key_blob, sizeof(stt_api_key_blob));
    secure_zero(tts_api_key_blob, sizeof(tts_api_key_blob));

    return moved;
}
