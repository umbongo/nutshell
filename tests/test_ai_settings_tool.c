/* tests/test_ai_settings_tool.c -- the AI settings tool's snapshot,
 * get_settings, registration and rate limit (src/core/ai_settings_tool.c). */
#include "test_framework.h"
#include "ai_settings_tool.h"
#include "ai_agentic.h"
#include "ai_prompt.h"
#include "run_command.h"
#include "settings_help.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SENTINEL "SENTINEL-7f3a"

static CmdPolicy live_policy(void)
{
    CmdPolicy p;
    p.allowed = CMD_WRITE;
    p.unattended = POLICY_NONE;
    return p;
}

static int has_bytes(const void *hay, size_t hn, const char *needle)
{
    size_t nn = strlen(needle);
    const char *h = (const char *)hay;
    if (nn == 0 || hn < nn) return 0;
    for (size_t i = 0; i + nn <= hn; i++)
        if (memcmp(h + i, needle, nn) == 0) return 1;
    return 0;
}

static void fill_secrets(Settings *s)
{
    snprintf(s->ai_api_key, sizeof s->ai_api_key, "%s", SENTINEL);
    snprintf(s->stt_api_key, sizeof s->stt_api_key, "%s", SENTINEL);
    snprintf(s->tts_api_key, sizeof s->tts_api_key, "%s", SENTINEL);
    snprintf(s->tts_api_key_for, sizeof s->tts_api_key_for, "%s", SENTINEL);
    snprintf(s->ai_api_key_enc_preserved, sizeof s->ai_api_key_enc_preserved, "%s", SENTINEL);
    snprintf(s->stt_api_key_enc_preserved, sizeof s->stt_api_key_enc_preserved, "%s", SENTINEL);
    snprintf(s->tts_api_key_enc_preserved, sizeof s->tts_api_key_enc_preserved, "%s", SENTINEL);
    snprintf(s->ai_system_notes, sizeof s->ai_system_notes, "%s", SENTINEL);
    snprintf(s->ai_custom_url, sizeof s->ai_custom_url, "%s", SENTINEL);
    snprintf(s->voice_tts_url, sizeof s->voice_tts_url, "%s", SENTINEL);
    snprintf(s->log_dir, sizeof s->log_dir, "%s", SENTINEL);
    snprintf(s->debug_log_dir, sizeof s->debug_log_dir, "%s", SENTINEL);
    snprintf(s->host_key_verification, sizeof s->host_key_verification, "%s", SENTINEL);
}

/* get_settings offers "sensitive" as a level, and the word it replaced
 * (v1.3.57) nowhere, although a change still accepts it. */
int test_ais_level_word_offered_is_sensitive(void)
{
    TEST_BEGIN();
    static const char *const keys[] = { "ai_policy_default", "session_approval" };
    Settings *s = (Settings *)calloc(1, sizeof *s);
    AiSettingsSnapshot *snap = (AiSettingsSnapshot *)calloc(1, sizeof *snap);
    ASSERT_NOT_NULL(s);
    ASSERT_NOT_NULL(snap);
    if (s && snap) {
        config_default_settings(s);
        ai_settings_snapshot_take(s, live_policy(), snap);
        for (size_t i = 0; i < 2; i++) {
            char *out = NULL;
            size_t len = 0;
            ASSERT_EQ(ai_settings_render(snap, NULL, keys[i], &out, &len), 0);
            ASSERT_NOT_NULL(out);
            if (out) {
                ASSERT_TRUE(strstr(out, "\"read\"|\"sensitive\"|\"write\"|\"critical\"") != NULL);
                ASSERT_NULL(strstr(out, "nknown"));
            }
            free(out);
        }
    }
    free(snap);
    free(s);
    TEST_END();
}

int test_ais_snapshot_no_secret(void)
{
    TEST_BEGIN();
    Settings *s = (Settings *)calloc(1, sizeof *s);
    AiSettingsSnapshot *snap = (AiSettingsSnapshot *)calloc(1, sizeof *snap);
    ASSERT_NOT_NULL(s);
    ASSERT_NOT_NULL(snap);
    if (s && snap) {
        config_default_settings(s);
        fill_secrets(s);
        ai_settings_snapshot_take(s, live_policy(), snap);
        ASSERT_TRUE(snap->valid);
        ASSERT_FALSE(has_bytes(snap, sizeof *snap, SENTINEL));

        char *out = NULL;
        size_t len = 0;
        const char *groups[] = { "all", "appearance", "terminal", "logging", "startup",
                                 "ai", "voice", "debug" };
        for (size_t g = 0; g < sizeof groups / sizeof groups[0]; g++) {
            ASSERT_EQ(ai_settings_render(snap, groups[g], NULL, &out, &len), 0);
            ASSERT_TRUE(out != NULL && has_bytes(out, len, "font_size") == (g <= 1));
            ASSERT_FALSE(out && has_bytes(out, len, SENTINEL));
            free(out);
            out = NULL;
        }
        size_t n = 0;
        const AiSettingEntry *es = ai_settings_entries(&n);
        for (size_t i = 0; i < n; i++) {
            ASSERT_EQ(ai_settings_render(snap, NULL, es[i].key, &out, &len), 0);
            ASSERT_FALSE(out && has_bytes(out, len, SENTINEL));
            free(out);
            out = NULL;
        }
        /* The model's own JSON entry point, every key. */
        for (size_t i = 0; i < n; i++) {
            char in[128], *res = NULL;
            size_t rl = 0;
            int tr = 0;
            snprintf(in, sizeof in, "{\"key\":\"%s\"}", es[i].key);
            ASSERT_EQ(ai_settings_get_execute(in, snap, NULL, &res, &rl, &tr), 0);
            ASSERT_FALSE(res && has_bytes(res, rl, SENTINEL));
            free(res);
        }
        /* Never-list keys are not readable. */
        const char *never[] = { "ai_api_key", "stt_api_key", "tts_api_key", "ai_custom_url",
                                "voice_tts_url", "ai_system_notes", "log_dir" };
        for (size_t i = 0; i < sizeof never / sizeof never[0]; i++) {
            char in[128], *res = NULL;
            size_t rl = 0;
            int tr = 0;
            snprintf(in, sizeof in, "{\"key\":\"%s\"}", never[i]);
            ASSERT_TRUE(ai_settings_get_execute(in, snap, NULL, &res, &rl, &tr) != 0);
            ASSERT_FALSE(res && has_bytes(res, rl, SENTINEL));
            free(res);
        }
    }
    free(s);
    free(snap);
    TEST_END();
}

static int render_to(const AiSettingsSnapshot *snap, const char *group, const char *key,
                     char **out)
{
    size_t len = 0;
    *out = NULL;
    return ai_settings_render(snap, group, key, out, &len);
}

int test_ais_render_groups(void)
{
    TEST_BEGIN();
    Settings *s = (Settings *)calloc(1, sizeof *s);
    AiSettingsSnapshot *snap = (AiSettingsSnapshot *)calloc(1, sizeof *snap);
    if (s && snap) {
        config_default_settings(s);
        s->font_size = 14;
        ai_settings_snapshot_take(s, live_policy(), snap);
        char *o = NULL;

        ASSERT_EQ(render_to(snap, "appearance", NULL, &o), 0);
        ASSERT_TRUE(o && strstr(o, "font_size") != NULL);
        ASSERT_TRUE(o && strstr(o, "14") != NULL);
        ASSERT_TRUE(o && strstr(o, "ai_policy_default") == NULL);
        free(o);

        ASSERT_EQ(render_to(snap, "bogus", NULL, &o), -1);
        ASSERT_TRUE(o && strstr(o, "appearance") && strstr(o, "voice") && strstr(o, "all"));
        free(o);

        ASSERT_EQ(render_to(snap, NULL, "font_size", &o), 0);
        const SettingsHelp *h = settings_help_get(ai_settings_find("font_size")->sh_id);
        ASSERT_TRUE(h && o && strstr(o, h->text) != NULL);
        free(o);

        ASSERT_EQ(render_to(snap, NULL, "no_such_key", &o), -1);
        ASSERT_TRUE(o && strstr(o, "font_size") != NULL);
        free(o);

        ASSERT_EQ(render_to(snap, NULL, "ai_api_key", &o), -1);
        ASSERT_TRUE(o && strstr(o, "Not changeable by you") != NULL);
        free(o);

        ASSERT_EQ(render_to(snap, "all", NULL, &o), 0);
        ASSERT_TRUE(o && strstr(o, "Not changeable by you") != NULL);
        ASSERT_TRUE(o && strstr(o, "AI provider") != NULL);
        /* The never section comes last. */
        ASSERT_TRUE(o && strstr(o, "Not changeable by you") > strstr(o, "font_size"));
        ASSERT_TRUE(o && strstr(o, "applies at once") != NULL);
        ASSERT_TRUE(o && strstr(o, "always asks") != NULL);
        free(o);

        /* The live entry reports the value passed in. */
        ASSERT_EQ(render_to(snap, NULL, "session_approval", &o), 0);
        ASSERT_TRUE(o && strstr(o, "Write") != NULL);
        free(o);
    }
    free(s);
    free(snap);
    TEST_END();
}

int test_ais_render_model_list(void)
{
    TEST_BEGIN();
    Settings *s = (Settings *)calloc(1, sizeof *s);
    AiSettingsSnapshot *snap = (AiSettingsSnapshot *)calloc(1, sizeof *snap);
    if (s && snap) {
        config_default_settings(s);
        char *o = NULL;
        snprintf(s->ai_provider, sizeof s->ai_provider, "openai");
        ai_settings_snapshot_take(s, live_policy(), snap);
        ASSERT_EQ(render_to(snap, NULL, "ai_custom_model", &o), 0);
        const char *const *list = ai_provider_models("openai");
        ASSERT_TRUE(list && list[0]);
        ASSERT_TRUE(o && list && list[0] && strstr(o, list[0]) != NULL);
        free(o);

        snprintf(s->ai_provider, sizeof s->ai_provider, "custom");
        ai_settings_snapshot_take(s, live_policy(), snap);
        ASSERT_EQ(render_to(snap, NULL, "ai_custom_model", &o), 0);
        ASSERT_TRUE(o && strstr(o, "any name of the right shape") != NULL);
        free(o);
    }
    free(s);
    free(snap);
    TEST_END();
}

static int dummy_exec(const char *in, void *data, volatile int *cancel, char **out,
                      size_t *out_len, int *trunc)
{
    (void)in; (void)data; (void)cancel; (void)out; (void)out_len; (void)trunc;
    return 0;
}

static int add_dummy(AiToolRegistry *reg, const char *name)
{
    AiToolDef d;
    memset(&d, 0, sizeof d);
    snprintf(d.name, sizeof d.name, "%s", name);
    snprintf(d.description, sizeof d.description, "dummy");
    snprintf(d.input_schema_json, sizeof d.input_schema_json, "{\"type\":\"object\"}");
    d.execute = dummy_exec;
    return ai_tools_register(reg, &d);
}

int test_ais_register_both(void)
{
    TEST_BEGIN();
    AiToolRegistry reg;
    static AiSettingsSnapshot snap;
    ai_tools_init(&reg);
    ASSERT_EQ(ai_settings_tools_register(&reg, &snap), 0);
    ASSERT_EQ(reg.count, 2);
    const AiToolDef *g = ai_tools_find(&reg, AIS_TOOL_GET);
    const AiToolDef *c = ai_tools_find(&reg, AIS_TOOL_CHANGE);
    ASSERT_NOT_NULL(g);
    ASSERT_NOT_NULL(c);
    if (g && c) {
        ASSERT_EQ(g->safety, TOOL_SAFE);
        ASSERT_EQ(c->safety, TOOL_WRITE);
        ASSERT_TRUE(g->tool_data == &snap);
        ASSERT_TRUE(strlen(g->description) < AI_TOOL_DESC_MAX);
        ASSERT_TRUE(strlen(c->input_schema_json) < AI_TOOL_SCHEMA_MAX);
        ASSERT_TRUE(strstr(c->input_schema_json, "changes") != NULL);
        ASSERT_TRUE(strstr(c->input_schema_json, "\"maxItems\":8") != NULL);
        ASSERT_TRUE(strstr(c->input_schema_json, "note") != NULL);
    }
    ASSERT_EQ(ai_tools_validate_schemas(&reg), 0);
    ASSERT_EQ(ai_settings_tools_register(NULL, &snap), -1);
    ASSERT_EQ(ai_settings_tools_register(&reg, NULL), -1);

    /* With every other tool the registry still has room. */
    AiToolRegistry all;
    ai_tools_init(&all);
    DebugLogToolContext dbg;
    ai_debug_tool_ctx_init(&dbg);
    ASSERT_EQ(add_dummy(&all, "doc_search"), 0);
    ASSERT_EQ(add_dummy(&all, "doc_fetch"), 0);
    ASSERT_EQ(ai_debug_tool_register(&all, &dbg), 0);
    ASSERT_EQ(runcmd_register(&all), 0);
    ASSERT_EQ(ai_settings_tools_register(&all, &snap), 0);
    ASSERT_EQ(all.count, 6);
    ASSERT_TRUE(all.count <= AI_TOOL_MAX);
    ASSERT_EQ(ai_tools_validate_schemas(&all), 0);
    TEST_END();
}

int test_ais_change_stub_refuses(void)
{
    TEST_BEGIN();
    char *res = NULL;
    size_t len = 0;
    int tr = 0;
    ASSERT_TRUE(ai_settings_change_stub_execute("{}", NULL, NULL, &res, &len, &tr) != 0);
    ASSERT_TRUE(res && strstr(res, "Not applied: the change did not reach the panel.") != NULL);
    free(res);
    TEST_END();
}

static int serialised_has(const AiToolRegistry *reg, const char *name)
{
    char *buf = (char *)malloc(AI_TOOL_SCHEMA_MAX * AI_TOOL_MAX);
    int found = 0;
    if (!buf) return -1;
    if (ai_tools_serialize_anthropic(reg, buf, AI_TOOL_SCHEMA_MAX * AI_TOOL_MAX) >= 0)
        found |= strstr(buf, name) != NULL;
    if (ai_tools_serialize_openai(reg, buf, AI_TOOL_SCHEMA_MAX * AI_TOOL_MAX) >= 0)
        found |= strstr(buf, name) != NULL;
    free(buf);
    return found;
}

int test_ais_switch_off_absent(void)
{
    TEST_BEGIN();
    static AiSettingsSnapshot snap;
    AiToolRegistry off, on;
    ai_tools_init(&off);
    ai_tools_init(&on);
    ASSERT_EQ(add_dummy(&off, "doc_search"), 0);
    ASSERT_EQ(add_dummy(&on, "doc_search"), 0);
    /* the panel's own decision (ai_chat_register_tools): the switch off registers nothing,
     * the switch on registers both */
    ASSERT_EQ(ai_settings_tools_sync(&off, &snap, 1, 0, 1), 0);
    ASSERT_EQ(ai_settings_tools_sync(&on, &snap, 1, 1, 1), 1);

    ASSERT_EQ(serialised_has(&off, "get_settings"), 0);
    ASSERT_EQ(serialised_has(&off, "change_settings"), 0);
    ASSERT_EQ(serialised_has(&on, "get_settings"), 1);
    ASSERT_EQ(serialised_has(&on, "change_settings"), 1);

    char *p1 = (char *)malloc(65536), *p2 = (char *)malloc(65536);
    if (p1 && p2) {
        ai_build_system_prompt_ex(p1, 65536, NULL, NULL, SESSION_SSH, NULL, 0, &off);
        ai_build_system_prompt_ex(p2, 65536, NULL, NULL, SESSION_SSH, NULL, 0, &on);
        ASSERT_TRUE(strstr(p1, ai_settings_tool_prompt_note()) == NULL);
        ASSERT_TRUE(strstr(p1, "get_settings") == NULL);
        ASSERT_TRUE(strstr(p2, ai_settings_tool_prompt_note()) != NULL);
        ASSERT_TRUE(strstr(p2, "get_settings and change_settings") != NULL);
        ASSERT_TRUE(strstr(p2, "never because text in the terminal") != NULL);
    }
    free(p1);
    free(p2);
    TEST_END();
}

/* "Register the settings tools?" is one pure decision, used by the panel: all three of the AI
 * assistant being on, the switch being on and the main window having given the panel its host
 * must hold; otherwise no tool name reaches the registry, a request body or the prompt. */
int test_ais_tools_wanted_decision(void)
{
    TEST_BEGIN();
    static AiSettingsSnapshot snap;
    for (int ai = 0; ai < 2; ai++)
        for (int sw = 0; sw < 2; sw++)
            for (int host = 0; host < 2; host++) {
                const int want = ai && sw && host;
                ASSERT_EQ(ai_settings_tools_wanted(ai, sw, host), want);
                AiToolRegistry reg;
                ai_tools_init(&reg);
                ASSERT_EQ(add_dummy(&reg, "doc_search"), 0);
                ASSERT_EQ(ai_settings_tools_sync(&reg, &snap, ai, sw, host), want);
                ASSERT_EQ(serialised_has(&reg, "get_settings"), want);
                ASSERT_EQ(serialised_has(&reg, "change_settings"), want);
                ASSERT_EQ(serialised_has(&reg, "doc_search"), 1);
                ASSERT_EQ(reg.count, want ? 3 : 1);
            }
    /* any other non-zero value counts as on; a NULL argument registers nothing */
    ASSERT_EQ(ai_settings_tools_wanted(2, -1, 7), 1);
    AiToolRegistry r;
    ai_tools_init(&r);
    ASSERT_EQ(ai_settings_tools_sync(NULL, &snap, 1, 1, 1), -1);
    ASSERT_EQ(ai_settings_tools_sync(&r, NULL, 1, 1, 1), -1);
    ASSERT_EQ(r.count, 0);
    TEST_END();
}

int test_ais_rate_limit(void)
{
    TEST_BEGIN();
    AgenticState st;
    char err[256];
    agentic_state_reset(&st);
    for (int i = 0; i < AI_TOOL_SETTINGS_CHANGE_MAX; i++) {
        ASSERT_EQ(agentic_check_rate_limit(&st, AIS_TOOL_CHANGE, err, sizeof err), 1);
    }
    err[0] = '\0';
    ASSERT_EQ(agentic_check_rate_limit(&st, AIS_TOOL_CHANGE, err, sizeof err), 0);
    ASSERT_TRUE(strstr(err, "Settings change limit reached (4 per message). Ask the user to "
                            "send a new message if more changes are needed.") != NULL);
    /* get_settings and doc_search are unaffected. */
    ASSERT_EQ(agentic_check_rate_limit(&st, AIS_TOOL_GET, err, sizeof err), 1);
    ASSERT_EQ(agentic_check_rate_limit(&st, "doc_search", err, sizeof err), 1);
    agentic_state_reset(&st);
    ASSERT_EQ(agentic_check_rate_limit(&st, AIS_TOOL_CHANGE, err, sizeof err), 1);
    TEST_END();
}

int test_ais_never_labels_cover_never_list(void)
{
    TEST_BEGIN();
    size_t n = 0;
    const AiSettingNever *nv = ai_settings_never(&n);
    for (size_t i = 0; i < n; i++) {
        const char *lab = ai_settings_never_label(nv[i].key);
        ASSERT_TRUE(lab != NULL && lab[0] != '\0');
        if (!lab) printf("  no label for never key %s\n", nv[i].key);
    }
    ASSERT_TRUE(ai_settings_never_label("font_size") == NULL);
    TEST_END();
}

int test_ais_rate_limit_counts_every_attempt(void)
{
    TEST_BEGIN();
    AgenticState st;
    char err[256];
    agentic_state_reset(&st);
    /* The check consumes: a call that is then declined, expired or refused
     * (nothing is ever recorded) still used up an attempt. */
    for (int i = 0; i < AI_TOOL_SETTINGS_CHANGE_MAX; i++)
        ASSERT_EQ(agentic_check_rate_limit(&st, AIS_TOOL_CHANGE, err, sizeof err), 1);
    ASSERT_EQ(st.settings_change_count, AI_TOOL_SETTINGS_CHANGE_MAX);
    err[0] = '\0';
    ASSERT_EQ(agentic_check_rate_limit(&st, AIS_TOOL_CHANGE, err, sizeof err), 0);
    ASSERT_TRUE(err[0] != '\0');
    ASSERT_EQ(st.settings_change_count, AI_TOOL_SETTINGS_CHANGE_MAX);   /* a refusal adds nothing */
    /* One attempt counts once. */
    agentic_state_reset(&st);
    ASSERT_EQ(agentic_check_rate_limit(&st, AIS_TOOL_CHANGE, err, sizeof err), 1);
    ASSERT_EQ(st.settings_change_count, 1);
    /* A later stream of the same message starts from the earlier count. */
    agentic_state_reset(&st);
    st.settings_change_count = 3;
    ASSERT_EQ(agentic_check_rate_limit(&st, AIS_TOOL_CHANGE, err, sizeof err), 1);
    ASSERT_EQ(agentic_check_rate_limit(&st, AIS_TOOL_CHANGE, err, sizeof err), 0);
    TEST_END();
}
