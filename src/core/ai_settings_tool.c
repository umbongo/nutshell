/* src/core/ai_settings_tool.c -- see ai_settings_tool.h. */
#include "ai_settings_tool.h"
#include "ai_prompt.h"
#include "app_font.h"
#include "json_parser.h"
#include "settings_help.h"
#include "ui_theme.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- Snapshot ------------------------------------------------------------- */

void ai_settings_snapshot_take(const Settings *s, CmdPolicy live, AiSettingsSnapshot *out)
{
    if (!out) return;
    memset(out, 0, sizeof *out);
    if (!s) return;
    size_t n = 0;
    const AiSettingEntry *es = ai_settings_entries(&n);
    if (n > AIS_ENTRY_MAX) n = AIS_ENTRY_MAX;
    for (size_t i = 0; i < n; i++) {
        if (es[i].live) {
            AiSettingValue *v = &out->values[i];
            v->p = live;
            cmd_policy_clamp(&v->p);
            v->has_level = v->has_auto = 1;
        } else {
            ai_settings_get(&es[i], s, &out->values[i]);
        }
    }
    snprintf(out->provider, sizeof out->provider, "%.63s", s->ai_provider);
    out->valid = 1;
}

/* ---- A growing text ------------------------------------------------------- */

typedef struct { char *p; size_t len, cap; int failed; } Buf;

static void buf_add(Buf *b, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void buf_add(Buf *b, const char *fmt, ...)
{
    if (b->failed) return;
    for (;;) {
        va_list ap;
        va_start(ap, fmt);
        int n = vsnprintf(b->p ? b->p + b->len : NULL, b->cap - b->len, fmt, ap);
        va_end(ap);
        if (n < 0) { b->failed = 1; return; }
        if ((size_t)n < b->cap - b->len) { b->len += (size_t)n; return; }
        size_t want = b->len + (size_t)n + 1;
        size_t cap = b->cap ? b->cap : 1024;
        while (cap < want) cap *= 2;
        char *np = (char *)realloc(b->p, cap);
        if (!np) { b->failed = 1; return; }
        b->p = np;
        b->cap = cap;
    }
}

/* ---- Words ---------------------------------------------------------------- */

static const char *k_groups[] = { "appearance", "terminal", "logging", "startup",
                                  "ai", "web", "voice", "debug" };
#define N_GROUPS (sizeof k_groups / sizeof k_groups[0])

static const char *tier_words(AiSettingTier t)
{
    switch (t) {
    case AIS_TIER_A: return "applies at once";
    case AIS_TIER_B: return "asks unless Auto-approve";
    case AIS_TIER_C: return "always asks";
    default:         return "not changeable by you";
    }
}

static void add_tier(Buf *b, const AiSettingEntry *e)
{
    if (e->tier_to && e->tokens) {
        buf_add(b, "Approval: depends on the new value:");
        for (int i = 0; i < e->n_tokens; i++)
            buf_add(b, "%s \"%s\" %s", i ? ";" : "", e->tokens[i], tier_words(e->tier_to[i]));
        return;
    }
    if (e->never_is_c) {
        buf_add(b, "Approval: setting 0 (never) %s; any other value %s",
                tier_words(AIS_TIER_C), tier_words(e->tier_up));
        return;
    }
    if (e->tier_up == e->tier_down)
        buf_add(b, "Approval: %s", tier_words(e->tier_up));
    else
        buf_add(b, "Approval: raising or turning on %s; lowering or turning off %s",
                tier_words(e->tier_up), tier_words(e->tier_down));
}

static void add_type(Buf *b, const AiSettingEntry *e, const AiSettingsSnapshot *snap)
{
    switch (e->type) {
    case AIS_T_BOOL:
        buf_add(b, "true or false");
        break;
    case AIS_T_INT:
        if (e->discrete) {
            buf_add(b, "whole number, one of ");
            int choice[AIS_CHOICES_MAX];
            const int n = ai_settings_choices(e, choice);
            for (int i = 0; i < n; i++)
                buf_add(b, "%s%d", i ? ", " : "", choice[i]);
        } else if (e->zero_means_never) {
            buf_add(b, "whole number from %d to %d, or 0 for never", e->min, e->max);
        } else {
            buf_add(b, "whole number from %d to %d", e->min, e->max);
        }
        break;
    case AIS_T_ENUM:
        buf_add(b, "one of");
        for (int i = 0; i < e->n_tokens; i++)
            buf_add(b, "%s \"%s\" (%s)", i ? "," : "", e->tokens[i], e->token_labels[i]);
        break;
    case AIS_T_FONT: {
        int n = 0;
        const char *const *f = app_font_faces(&n);
        buf_add(b, "one of Nutshell's fonts, if installed: ");
        for (int i = 0; i < n; i++) buf_add(b, "%s%s", i ? ", " : "", f[i]);
        break;
    }
    case AIS_T_THEME:
        buf_add(b, "one of ");
        for (int i = 0; i < NUM_UI_THEMES; i++)
            buf_add(b, "%s\"%s\"", i ? ", " : "", ui_theme_name(i));
        break;
    case AIS_T_PROFILE:
        buf_add(b, "the name of a saved session");
        break;
    case AIS_T_POLICY:
        buf_add(b, "object {\"level\": \"read\"|\"unknown\"|\"write\"|\"critical\", "
                   "\"auto_approve\": true|false}, either member optional");
        break;
    case AIS_T_MODEL: {
        const char *const *list = snap ? ai_provider_models(snap->provider) : NULL;
        if (list && list[0]) {
            buf_add(b, "a model name; known models for %s: ", snap->provider);
            for (int i = 0; list[i]; i++) buf_add(b, "%s%s", i ? ", " : "", list[i]);
            buf_add(b, " (other names of the right shape are accepted, with a spelling warning)");
        } else {
            buf_add(b, "a model name: any name of the right shape (1 to 63 characters: letters, "
                       "digits and - _ . : / @)");
        }
        break;
    }
    case AIS_T_LEVELS:
        buf_add(b, "object of debug categories to levels, categories ");
        for (int c = 0; c < (int)DLOG_CAT_COUNT; c++)
            buf_add(b, "%s%s", c ? ", " : "", dlog_cat_name(c));
        buf_add(b, "; levels off, errors, info, debug, trace");
        break;
    case AIS_T_LOGFMT:
        buf_add(b, "a log file name pattern (1 to 63 characters: %% codes, letters, digits, - _ . and space)");
        break;
    }
}

static void add_entry(Buf *b, const AiSettingsSnapshot *snap, size_t idx, const AiSettingEntry *e,
                      int with_tooltip)
{
    char val[512];
    ai_settings_value_text(e, &snap->values[idx], val, sizeof val);
    buf_add(b, "- %s (%s): %s\n", e->key, ai_settings_label(e), val[0] ? val : "(empty)");
    buf_add(b, "  Type: ");
    add_type(b, e, snap);
    buf_add(b, "\n  ");
    add_tier(b, e);
    buf_add(b, "\n  %s", e->desc);
    if (e->shows) buf_add(b, " Shows: %s.", e->shows);
    buf_add(b, "\n");
    if (with_tooltip && e->sh_id >= 0) {
        const SettingsHelp *h = settings_help_get(e->sh_id);
        if (h && h->text) buf_add(b, "  Settings help: %s\n", h->text);
    }
}

/* ---- The never section ---------------------------------------------------- */

static const struct { const char *key, *label; } k_never_labels[] = {
    { "ai_api_key", "AI API key" },
    { "stt_api_key", "Voice API key" },
    { "tts_api_key", "Reading API key" },
    { "ai_enabled", "Enable AI assistant" },
    { "ai_settings_tool_enabled", "Let the AI change settings" },
    { "ai_provider", "AI provider" },
    { "ai_custom_url", "AI base URL" },
    { "ai_search_url", "Search URL" },
    { "voice_stt_use_ai", "Voice: use the AI assistant's provider" },
    { "voice_stt_provider", "Voice provider" },
    { "voice_stt_url", "Voice server address" },
    { "voice_stt_model", "Speech-to-text model" },
    { "voice_stt_live_model", "Live text model" },
    { "voice_tts_provider", "Read aloud with" },
    { "voice_tts_url", "Reading server address" },
    { "voice_tts_base", "Reading base address" },
    { "voice_ai_tts_model", "Reading model" },
    { "ai_system_notes", "System-wide instructions" },
    { "log_dir", "Log folder" },
    { "debug_log_dir", "Debug log folder" },
    { "host_key_verification", "Host key verification" },
    { "voice_input_device", "Microphone" },
    { "voice_input_device_name", "Microphone name" },
    { "voice_windows_voice", "Windows voice" },
    { "voice_windows_voice_name", "Windows voice name" },
    { "voice_ai_voice", "Provider's voice" },
    { "voice_ai_style", "Accent and style" },
    { "voice_stt_language", "Voice language" },
    { "foreground_colour", "Foreground colour" },
    { "background_colour", "Background colour" },
};

const char *ai_settings_never_label(const char *key)
{
    if (!key) return NULL;
    for (size_t i = 0; i < sizeof k_never_labels / sizeof k_never_labels[0]; i++)
        if (strcmp(k_never_labels[i].key, key) == 0) return k_never_labels[i].label;
    return NULL;
}

static void add_never_section(Buf *b)
{
    size_t n = 0;
    const AiSettingNever *nv = ai_settings_never(&n);
    buf_add(b, "\nNot changeable by you (tell the user where in Settings to change them):\n");
    for (size_t i = 0; i < n; i++) {
        const char *lab = ai_settings_never_label(nv[i].key);
        buf_add(b, "- %s: %s\n", lab ? lab : "(setting)", nv[i].where);
    }
}

/* ---- Render --------------------------------------------------------------- */

static void add_valid_groups(Buf *b)
{
    buf_add(b, "Groups: ");
    for (size_t i = 0; i < N_GROUPS; i++) buf_add(b, "%s, ", k_groups[i]);
    buf_add(b, "all.");
}

static int finish(Buf *b, char **out, size_t *len, int rc)
{
    if (b->failed || !b->p) {
        free(b->p);
        *out = NULL;
        if (len) *len = 0;
        return -1;
    }
    *out = b->p;
    if (len) *len = b->len;
    return rc;
}

int ai_settings_render(const AiSettingsSnapshot *snap, const char *group, const char *key,
                       char **out, size_t *len)
{
    if (!out) return -1;
    *out = NULL;
    if (len) *len = 0;
    if (!snap || !snap->valid) return -1;
    Buf b;
    memset(&b, 0, sizeof b);
    buf_add(&b, "%s", "");   /* allocate, so an empty result is still text */
    size_t n = 0;
    const AiSettingEntry *es = ai_settings_entries(&n);
    if (n > AIS_ENTRY_MAX) n = AIS_ENTRY_MAX;

    if (key) {
        for (size_t i = 0; i < n; i++) {
            if (strcmp(es[i].key, key) != 0) continue;
            add_entry(&b, snap, i, &es[i], 1);
            return finish(&b, out, len, 0);
        }
        const AiSettingNever *nv = ai_settings_never_find(key);
        if (nv) {
            const char *lab = ai_settings_never_label(key);
            buf_add(&b, "%s cannot be read or changed by you: change it in %s.\n",
                    lab ? lab : "That setting", nv->where);
            add_never_section(&b);
        } else {
            buf_add(&b, "No such setting. Settings you can read and change: ");
            for (size_t i = 0; i < n; i++) buf_add(&b, "%s%s", i ? ", " : "", es[i].key);
            buf_add(&b, ".\n");
            add_never_section(&b);
        }
        return finish(&b, out, len, -1);
    }

    const char *g = (group && group[0]) ? group : "all";
    int all = strcmp(g, "all") == 0;
    int known = all;
    for (size_t i = 0; i < N_GROUPS && !known; i++)
        if (strcmp(k_groups[i], g) == 0) known = 1;
    if (!known) {
        buf_add(&b, "Unknown group. ");
        add_valid_groups(&b);
        buf_add(&b, " Or pass {\"key\": \"<setting key>\"}.\n");
        return finish(&b, out, len, -1);
    }
    for (size_t gi = 0; gi < N_GROUPS; gi++) {
        if (!all && strcmp(k_groups[gi], g) != 0) continue;
        buf_add(&b, "%s%s:\n", gi && all ? "\n" : "", k_groups[gi]);
        for (size_t i = 0; i < n; i++)
            if (strcmp(es[i].group, k_groups[gi]) == 0) add_entry(&b, snap, i, &es[i], 0);
    }
    add_never_section(&b);
    return finish(&b, out, len, 0);
}

/* ---- get_settings --------------------------------------------------------- */

static int text_result(const char *msg, char **result_buf, size_t *result_len, int rc)
{
    size_t n = strlen(msg);
    char *p = (char *)malloc(n + 1);
    if (p) {
        memcpy(p, msg, n + 1);
        *result_buf = p;
        *result_len = n;
    }
    return rc;
}

int ai_settings_get_execute(const char *input_json, void *tool_data, volatile int *cancel_flag,
                            char **result_buf, size_t *result_len, int *was_truncated)
{
    if (!result_buf || !result_len || !was_truncated) return -1;
    *result_buf = NULL;
    *result_len = 0;
    *was_truncated = 0;
    const AiSettingsSnapshot *snap = (const AiSettingsSnapshot *)tool_data;
    if (!snap || !snap->valid) return text_result("settings are not available", result_buf, result_len, -1);
    if (cancel_flag && *cancel_flag) return text_result("cancelled", result_buf, result_len, -1);

    const char *group = NULL, *key = NULL;
    JsonNode *root = NULL;
    if (input_json && input_json[0]) {
        root = json_parse(input_json);
        if (!root) return text_result("invalid arguments: not JSON", result_buf, result_len, -1);
        group = json_obj_str(root, "group");
        key = json_obj_str(root, "key");
    }
    int rc = ai_settings_render(snap, group, key, result_buf, result_len);
    json_free(root);
    if (rc != 0 && !*result_buf)
        return text_result("out of memory", result_buf, result_len, -1);
    return rc;
}

int ai_settings_change_stub_execute(const char *input_json, void *tool_data,
                                    volatile int *cancel_flag, char **result_buf,
                                    size_t *result_len, int *was_truncated)
{
    (void)input_json; (void)tool_data; (void)cancel_flag;
    if (!result_buf || !result_len || !was_truncated) return -1;
    *result_buf = NULL;
    *result_len = 0;
    *was_truncated = 0;
    return text_result("Not applied: the change did not reach the panel.", result_buf, result_len, -1);
}

/* ---- Registration --------------------------------------------------------- */

static const char k_get_desc[] =
    "Read Nutshell's own settings (read-only): each setting's key, label, current value, allowed "
    "values or range, whether changing it asks the user, and what it does. Pass a group, or one key "
    "for the full help text. It also lists the settings you cannot change.";
static const char k_get_schema[] =
    "{\"type\":\"object\",\"properties\":{"
    "\"group\":{\"type\":\"string\",\"enum\":[\"appearance\",\"terminal\",\"logging\",\"startup\","
    "\"ai\",\"web\",\"voice\",\"debug\",\"all\"],\"description\":\"Which settings (default all)\"},"
    "\"key\":{\"type\":\"string\",\"description\":\"One setting's config key, for its full help text\"}}}";

static const char k_change_desc[] =
    "Change Nutshell's own settings when the user asks in their own message. Applied and saved at "
    "once; a change that lets the AI do more asks the user on a card first. Use the config keys "
    "and values from get_settings. Up to 8 changes per call, each key once.";
static const char k_change_schema[] =
    "{\"type\":\"object\",\"properties\":{"
    "\"changes\":{\"type\":\"array\",\"maxItems\":8,\"items\":{\"type\":\"object\",\"properties\":{"
    "\"key\":{\"type\":\"string\",\"description\":\"The setting's config key\"},"
    "\"value\":{\"description\":\"The new value: a boolean, integer or string as get_settings says; "
    "an object for the approval settings\"}},\"required\":[\"key\",\"value\"]}},"
    "\"note\":{\"type\":\"string\",\"description\":\"One line telling the user why\"}},"
    "\"required\":[\"changes\"]}";

int ai_settings_tools_register(AiToolRegistry *reg, AiSettingsSnapshot *snap)
{
    if (!reg || !snap) return -1;
    if (reg->count + 2 > AI_TOOL_MAX) return -1;
    AiToolDef def;
    memset(&def, 0, sizeof def);
    snprintf(def.name, sizeof def.name, "%s", AIS_TOOL_GET);
    snprintf(def.description, sizeof def.description, "%s", k_get_desc);
    snprintf(def.input_schema_json, sizeof def.input_schema_json, "%s", k_get_schema);
    def.safety = TOOL_SAFE;
    def.execute = ai_settings_get_execute;
    def.tool_data = snap;
    if (ai_tools_register(reg, &def) != 0) return -1;

    memset(&def, 0, sizeof def);
    snprintf(def.name, sizeof def.name, "%s", AIS_TOOL_CHANGE);
    snprintf(def.description, sizeof def.description, "%s", k_change_desc);
    snprintf(def.input_schema_json, sizeof def.input_schema_json, "%s", k_change_schema);
    def.safety = TOOL_WRITE;
    def.execute = ai_settings_change_stub_execute;
    def.tool_data = NULL;
    return ai_tools_register(reg, &def);
}

int ai_settings_tools_wanted(int ai_enabled, int switch_enabled, int host_present)
{
    return (ai_enabled && switch_enabled && host_present) ? 1 : 0;
}

int ai_settings_tools_sync(AiToolRegistry *reg, AiSettingsSnapshot *snap, int ai_enabled,
                           int switch_enabled, int host_present)
{
    if (!reg || !snap) return -1;
    if (!ai_settings_tools_wanted(ai_enabled, switch_enabled, host_present)) return 0;
    return ai_settings_tools_register(reg, snap) == 0 ? 1 : -1;
}
