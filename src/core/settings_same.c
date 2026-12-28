/* settings_same.c -- see settings_same.h. */

#include "settings_same.h"
#include <string.h>

#define F(f, k) { #f, offsetof(Settings, f), sizeof(((Settings *)0)->f), k }

static const SettingsSameField k_fields[] = {
    F(font, SAME_STR),
    F(ai_font, SAME_STR),
    F(font_size, SAME_INT),
    F(scrollback_lines, SAME_INT),
    F(paste_delay_ms, SAME_INT),
    F(logging_enabled, SAME_INT),
    F(log_format, SAME_STR),
    F(log_dir, SAME_STR),
    F(debug_terminal, SAME_SKIP),
    F(debug_enabled, SAME_INT),
    F(debug_levels, SAME_BYTES),
    F(debug_include_content, SAME_INT),
    F(debug_screenshot, SAME_INT),
    F(debug_recorder, SAME_INT),
    F(debug_recorder_level, SAME_BYTES),
    F(debug_log_dir, SAME_STR),
    F(debug_max_file_mb, SAME_INT),
    F(debug_max_total_mb, SAME_INT),
    F(host_key_verification, SAME_STR),
    F(foreground_colour, SAME_STR),
    F(background_colour, SAME_STR),
    F(colour_scheme, SAME_STR),
    F(ai_provider, SAME_STR),
    F(ai_enabled, SAME_INT),
    F(ai_api_key, SAME_STR),
    F(ai_api_key_enc_preserved, SAME_SKIP),
    F(ai_custom_url, SAME_STR),
    F(ai_custom_model, SAME_STR),
    F(ai_system_notes, SAME_STR),
    F(ai_search_provider, SAME_STR),
    F(ai_search_url, SAME_STR),
    F(ai_max_search_results, SAME_INT),
    F(ai_web_fetch_enabled, SAME_INT),
    F(ai_runcmd_mode, SAME_INT),
    F(ai_fullscreen_typing, SAME_INT),
    F(ai_thinking_mode, SAME_INT),
    F(ai_save_reasoning, SAME_INT),
    F(ssh_user_idle_timeout_mins, SAME_INT),
    F(markdown_render_enabled, SAME_INT),
    F(ai_max_context_lines, SAME_INT),
    F(ai_tool_timeout_sec, SAME_INT),
    F(ai_tool_auto_rounds, SAME_INT),
    F(ai_settings_tool_enabled, SAME_INT),
    F(auto_connect, SAME_INT),
    F(auto_connect_session, SAME_STR),
    F(paste_confirm, SAME_INT),
    F(clear_erases_scrollback, SAME_INT),
    F(alt_screen_wheel, SAME_INT),
    F(rclick_paste, SAME_INT),
    F(open_session_manager_at_start, SAME_INT),
    F(ai_policy_default, SAME_BYTES),
    F(voice_enabled, SAME_INT),
    F(voice_stt_use_ai, SAME_INT),
    F(voice_stt_provider, SAME_STR),
    F(voice_stt_url, SAME_STR),
    F(voice_stt_model, SAME_STR),
    F(voice_stt_live_model, SAME_STR),
    F(voice_stt_language, SAME_STR),
    F(stt_api_key, SAME_STR),
    F(stt_api_key_for, SAME_SKIP),
    F(stt_api_key_enc_preserved, SAME_STR),
    F(voice_input_device, SAME_STR),
    F(voice_input_device_name, SAME_SKIP),
    F(voice_mic_gain_db, SAME_INT),
    F(voice_ptt_key, SAME_INT),
    F(voice_ptt_mode, SAME_INT),
    F(voice_mic_delay_ms, SAME_INT),
    F(voice_auto_send, SAME_INT),
    F(voice_mode, SAME_INT),
    F(voice_pause_ms, SAME_INT),
    F(voice_conv_mute_speaking, SAME_INT),
    F(voice_windows_voice, SAME_STR),
    F(voice_windows_voice_name, SAME_SKIP),
    F(voice_speech_engine, SAME_INT),
    F(voice_tts_provider, SAME_STR),
    F(voice_tts_url, SAME_STR),
    F(voice_tts_base, SAME_STR),
    F(tts_api_key, SAME_STR),
    F(tts_api_key_for, SAME_SKIP),
    F(tts_api_key_enc_preserved, SAME_SKIP),
    F(voice_ai_voice, SAME_STR),
    F(voice_speed, SAME_INT),
    F(voice_ai_tts_model, SAME_STR),
    F(voice_ai_style, SAME_STR),
};

const SettingsSameField *settings_same_fields(size_t *count)
{
    if (count) *count = sizeof(k_fields) / sizeof(k_fields[0]);
    return k_fields;
}

static int is_voice_field(const char *name)
{
    return strncmp(name, "voice_", 6) == 0 || strncmp(name, "stt_", 4) == 0 ||
           strncmp(name, "tts_", 4) == 0;
}

static int same_fields(const Settings *a, const Settings *b, int voice_only)
{
    if (!a || !b) return 0;
    const unsigned char *pa = (const unsigned char *)a;
    const unsigned char *pb = (const unsigned char *)b;
    for (size_t i = 0; i < sizeof(k_fields) / sizeof(k_fields[0]); i++) {
        const SettingsSameField *f = &k_fields[i];
        if (f->kind == SAME_SKIP || (voice_only && !is_voice_field(f->name))) continue;
        if (f->kind == SAME_STR) {
            if (strncmp((const char *)pa + f->off, (const char *)pb + f->off, f->size) != 0)
                return 0;
        } else if (memcmp(pa + f->off, pb + f->off, f->size) != 0) {
            return 0;
        }
    }
    if (a->stt_api_key[0] && strcmp(a->stt_api_key_for, b->stt_api_key_for) != 0) return 0;
    if (a->tts_api_key[0] && strcmp(a->tts_api_key_for, b->tts_api_key_for) != 0) return 0;
    return 1;
}

int settings_same(const Settings *a, const Settings *b)
{
    return same_fields(a, b, 0);
}

int settings_same_voice(const Settings *a, const Settings *b)
{
    return same_fields(a, b, 1);
}
