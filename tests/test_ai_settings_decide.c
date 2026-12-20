/* tests/test_ai_settings_decide.c -- parse, decide and plan a change_settings
 * call (src/core/ai_settings_decide.c). */
#include "test_framework.h"
#include "ai_settings_decide.h"
#include "tool_decision.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int d_font_ok(const char *face, void *ctx) { (void)face; (void)ctx; return 1; }
static int d_profile(const char *name, void *ctx) { (void)ctx; return strcmp(name, "prod") == 0; }

static AiSettingsEnv d_env(void)
{
    AiSettingsEnv env;
    memset(&env, 0, sizeof env);
    env.font_installed = d_font_ok;
    env.profile_exists = d_profile;
    env.provider = "openai";
    return env;
}

static CmdPolicy pol(int level, int auto_on)
{
    CmdPolicy p = cmd_policy_default();
    cmd_policy_set_allowed(&p, level);
    cmd_policy_set_auto(&p, auto_on);
    return p;
}

static AiSettingsCtx d_ctx(void)
{
    AiSettingsCtx c;
    c.live = cmd_policy_default();
    c.attended = 0;
    c.displayed = 1;
    c.enabled = 1;
    c.settings_open = 0;
    return c;
}

static AiSettingValue vi(int i)
{
    AiSettingValue v;
    memset(&v, 0, sizeof v);
    v.i = i;
    return v;
}

static AiSettingValue vp(int level, int auto_on, int has_level, int has_auto)
{
    AiSettingValue v;
    memset(&v, 0, sizeof v);
    v.p = pol(level, auto_on);
    v.has_level = has_level;
    v.has_auto = has_auto;
    return v;
}

static AiSettingValue vs(const char *s)
{
    AiSettingValue v;
    memset(&v, 0, sizeof v);
    snprintf(v.s, sizeof v.s, "%s", s);
    return v;
}

static AiSettingValue venum(const char *key, const char *tok)
{
    AiSettingValue v = vi(ai_settings_enum_parse(ai_settings_find(key), tok));
    return v;
}

static AiSettingTier tier(const char *key, const AiSettingValue *o, const AiSettingValue *n)
{
    const AiSettingEntry *e = ai_settings_find(key);
    return e ? ai_settings_tier_for(e, o, n) : AIS_TIER_N;
}

static AiSettingsDecision dec(const char *key, const AiSettingValue *o, const AiSettingValue *n,
                              CmdPolicy p, int attended, int displayed)
{
    const AiSettingEntry *e = ai_settings_find(key);
    const char *reason = NULL;
    return ai_settings_decide(e, o, n, p, attended, displayed, 1, 0, &reason);
}

static int plan_of(const char *json, const Settings *cur, const AiSettingsCtx *ctx, AiSettingsPlan *plan)
{
    AiSettingsRequest req;
    char err[160];
    AiSettingsEnv env = d_env();
    if (ai_settings_parse(json, &req, err, sizeof err) != 0) return -1;
    return ai_settings_plan_build(&req, cur, ctx, &env, plan);
}

int test_ais_parse_ok(void)
{
    TEST_BEGIN();
    AiSettingsRequest r;
    char err[160];
    ASSERT_EQ(ai_settings_parse("{\"changes\":[{\"key\":\"font_size\",\"value\":14},"
                                "{\"key\":\"logging_enabled\",\"value\":true}],"
                                "\"note\":\"Make it\\nbigger\\u0007 \\u202e!\"}",
                                &r, err, sizeof err), 0);
    ASSERT_EQ(r.n, 2);
    ASSERT_STR_EQ(r.items[0].key, "font_size");
    ASSERT_EQ(r.items[0].invalid, 0);
    ASSERT_EQ(r.items[0].value.i, 14);
    ASSERT_EQ(r.items[1].value.i, 1);
    ASSERT_STR_EQ(r.note, "Make it bigger !");
    /* a note cut at 200 bytes on a UTF-8 boundary */
    char big[1200];
    strcpy(big, "{\"changes\":[{\"key\":\"font_size\",\"value\":14}],\"note\":\"");
    for (int i = 0; i < 150; i++) strcat(big, "\xc3\xa9");
    strcat(big, "\"}");
    ASSERT_EQ(ai_settings_parse(big, &r, err, sizeof err), 0);
    ASSERT_TRUE(strlen(r.note) <= AIS_NOTE_MAX);
    ASSERT_EQ((int)(strlen(r.note) % 2), 0);
    /* an enum, a string, an unknown key all parse */
    ASSERT_EQ(ai_settings_parse("{\"changes\":[{\"key\":\"colour_scheme\",\"value\":\"Onyx Light\"},"
                                "{\"key\":\"ai_thinking_mode\",\"value\":\"open\"},"
                                "{\"key\":\"nope\",\"value\":[1]}]}", &r, err, sizeof err), 0);
    ASSERT_STR_EQ(r.items[0].value.s, "Onyx Light");
    ASSERT_EQ(r.items[1].value.i, ai_settings_enum_parse(ai_settings_find("ai_thinking_mode"), "open"));
    ASSERT_EQ(r.items[2].invalid, 0);
    TEST_END();
}

int test_ais_parse_refused_whole(void)
{
    TEST_BEGIN();
    AiSettingsRequest r;
    char err[160];
    const char *bad[] = {
        "not json",
        "[1,2]",
        "{}",
        "{\"changes\":3}",
        "{\"changes\":{}}",
        "{\"changes\":[]}",
        "{\"changes\":[{\"key\":\"font_size\",\"value\":14},{\"key\":\"font_size\",\"value\":16}]}",
        "{\"changes\":[{\"value\":14}]}",
        "{\"changes\":[{\"key\":5,\"value\":14}]}",
        "{\"changes\":[7]}",
        "{\"changes\":[{\"key\":\"a\",\"value\":1},{\"key\":\"b\",\"value\":1},{\"key\":\"c\",\"value\":1},"
        "{\"key\":\"d\",\"value\":1},{\"key\":\"e\",\"value\":1},{\"key\":\"f\",\"value\":1},"
        "{\"key\":\"g\",\"value\":1},{\"key\":\"h\",\"value\":1},{\"key\":\"i\",\"value\":1}]}",
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        err[0] = '\0';
        if (ai_settings_parse(bad[i], &r, err, sizeof err) != -1) printf("  not refused: %s\n", bad[i]);
        ASSERT_EQ(ai_settings_parse(bad[i], &r, err, sizeof err), -1);
        ASSERT_TRUE(err[0] != '\0');
    }
    ASSERT_EQ(ai_settings_parse(NULL, &r, err, sizeof err), -1);
    /* exactly 8 is fine */
    ASSERT_EQ(ai_settings_parse("{\"changes\":[{\"key\":\"a\",\"value\":1},{\"key\":\"b\",\"value\":1},"
                                "{\"key\":\"c\",\"value\":1},{\"key\":\"d\",\"value\":1},"
                                "{\"key\":\"e\",\"value\":1},{\"key\":\"f\",\"value\":1},"
                                "{\"key\":\"g\",\"value\":1},{\"key\":\"h\",\"value\":1}]}",
                                &r, err, sizeof err), 0);
    ASSERT_EQ(r.n, 8);
    TEST_END();
}

int test_ais_parse_wrong_types(void)
{
    TEST_BEGIN();
    AiSettingsRequest r;
    char err[160];
    const char *bad[] = {
        "{\"changes\":[{\"key\":\"font_size\",\"value\":\"14\"}]}",
        "{\"changes\":[{\"key\":\"paste_confirm\",\"value\":1}]}",
        "{\"changes\":[{\"key\":\"colour_scheme\",\"value\":3}]}",
        "{\"changes\":[{\"key\":\"ai_thinking_mode\",\"value\":3}]}",
        "{\"changes\":[{\"key\":\"font\",\"value\":\"Con\\u0000solas\"}]}",
        "{\"changes\":[{\"key\":\"font_size\",\"value\":14.5}]}",
        "{\"changes\":[{\"key\":\"font_size\",\"value\":null}]}",
        "{\"changes\":[{\"key\":\"font_size\"}]}",
        "{\"changes\":[{\"key\":\"font_size\",\"value\":[14]}]}",
        "{\"changes\":[{\"key\":\"ai_custom_model\",\"value\":true}]}",
        "{\"changes\":[{\"key\":\"paste_confirm\",\"value\":\"true\"}]}",
        "{\"changes\":[{\"key\":\"font_size\",\"value\":1e300}]}",
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        ASSERT_EQ(ai_settings_parse(bad[i], &r, err, sizeof err), 0);
        if (!r.items[0].invalid) printf("  not invalid: %s\n", bad[i]);
        ASSERT_EQ(r.items[0].invalid, 1);
        ASSERT_TRUE(r.items[0].err[0] != '\0');
    }
    /* the valid values are in the message */
    ASSERT_EQ(ai_settings_parse(bad[0], &r, err, sizeof err), 0);
    ASSERT_TRUE(strstr(r.items[0].err, "6") != NULL && strstr(r.items[0].err, "20") != NULL);
    ASSERT_EQ(ai_settings_parse(bad[3], &r, err, sizeof err), 0);
    ASSERT_TRUE(strstr(r.items[0].err, "\"open\"") != NULL);
    /* a string longer than any setting holds */
    char big[800];
    strcpy(big, "{\"changes\":[{\"key\":\"ai_custom_model\",\"value\":\"");
    for (int i = 0; i < 300; i++) strcat(big, "a");
    strcat(big, "\"}]}");
    ASSERT_EQ(ai_settings_parse(big, &r, err, sizeof err), 0);
    ASSERT_EQ(r.items[0].invalid, 1);
    /* a key longer than 63 bytes */
    strcpy(big, "{\"changes\":[{\"key\":\"");
    for (int i = 0; i < 100; i++) strcat(big, "k");
    strcat(big, "\",\"value\":1}]}");
    ASSERT_EQ(ai_settings_parse(big, &r, err, sizeof err), 0);
    ASSERT_EQ(r.items[0].invalid, 1);
    TEST_END();
}

int test_ais_parse_policy(void)
{
    TEST_BEGIN();
    AiSettingsRequest r;
    char err[160];
    ASSERT_EQ(ai_settings_parse("{\"changes\":[{\"key\":\"ai_policy_default\",\"value\":{\"level\":\"write\"}}]}",
                                &r, err, sizeof err), 0);
    ASSERT_EQ(r.items[0].invalid, 0);
    ASSERT_EQ(r.items[0].value.has_level, 1);
    ASSERT_EQ(r.items[0].value.has_auto, 0);
    ASSERT_EQ(r.items[0].value.p.allowed, CMD_WRITE);
    ASSERT_EQ(ai_settings_parse("{\"changes\":[{\"key\":\"session_approval\",\"value\":{\"auto_approve\":true}}]}",
                                &r, err, sizeof err), 0);
    ASSERT_EQ(r.items[0].invalid, 0);
    ASSERT_EQ(r.items[0].value.has_level, 0);
    ASSERT_EQ(r.items[0].value.has_auto, 1);
    ASSERT_EQ(cmd_policy_auto_on(r.items[0].value.p), 1);
    ASSERT_EQ(ai_settings_parse("{\"changes\":[{\"key\":\"session_approval\",\"value\":"
                                "{\"level\":\"critical\",\"auto_approve\":false}}]}", &r, err, sizeof err), 0);
    ASSERT_EQ(r.items[0].invalid, 0);
    ASSERT_EQ(r.items[0].value.has_level, 1);
    ASSERT_EQ(r.items[0].value.has_auto, 1);
    ASSERT_EQ(r.items[0].value.p.allowed, CMD_CRITICAL);
    ASSERT_EQ(cmd_policy_auto_on(r.items[0].value.p), 0);
    const char *bad[] = { "{}", "{\"level\":\"bogus\"}", "{\"level\":\"none\"}",
                          "{\"auto_approve\":\"yes\"}", "{\"level\":\"read\",\"x\":1}",
                          "{\"level\":2}", "5", "\"read\"", "[]" };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        char j[200];
        snprintf(j, sizeof j, "{\"changes\":[{\"key\":\"ai_policy_default\",\"value\":%s}]}", bad[i]);
        ASSERT_EQ(ai_settings_parse(j, &r, err, sizeof err), 0);
        if (!r.items[0].invalid) printf("  not invalid: %s\n", bad[i]);
        ASSERT_EQ(r.items[0].invalid, 1);
    }
    /* debug levels: an object of category to level */
    ASSERT_EQ(ai_settings_parse("{\"changes\":[{\"key\":\"debug_levels\",\"value\":{\"ai\":\"debug\",\"ssh\":\"info\"}}]}",
                                &r, err, sizeof err), 0);
    ASSERT_EQ(r.items[0].invalid, 0);
    ASSERT_EQ(r.items[0].value.levels_mask, (1u << DLOG_AI) | (1u << DLOG_SSH));
    ASSERT_EQ(r.items[0].value.levels[DLOG_AI], DLOG_LVL_DEBUG);
    ASSERT_EQ(ai_settings_parse("{\"changes\":[{\"key\":\"debug_levels\",\"value\":{\"nope\":\"debug\"}}]}",
                                &r, err, sizeof err), 0);
    ASSERT_EQ(r.items[0].invalid, 1);
    ASSERT_EQ(ai_settings_parse("{\"changes\":[{\"key\":\"debug_levels\",\"value\":{}}]}", &r, err, sizeof err), 0);
    ASSERT_EQ(r.items[0].invalid, 1);
    TEST_END();
}

int test_ais_decide_tiers(void)
{
    TEST_BEGIN();
    const AiSettingEntry *a = ai_settings_find("font_size");
    const AiSettingEntry *b = ai_settings_find("paste_delay_ms");
    const AiSettingEntry *c = ai_settings_find("logging_enabled");
    AiSettingValue o = vi(10), n = vi(14), on = vi(1), off = vi(0), b1 = vi(5), b2 = vi(9);
    const char *reason = NULL;
    CmdPolicy pols[] = { cmd_policy_default(), pol(CMD_UNKNOWN, 1), pol(CMD_CRITICAL, 1), pol(CMD_WRITE, 0) };
    for (int att = 0; att < 2; att++)
        for (size_t i = 0; i < 4; i++) {
            ASSERT_EQ(ai_settings_decide(a, &o, &n, pols[i], att, 1, 1, 0, &reason), AIS_APPLY);
            ASSERT_EQ(ai_settings_decide(c, &off, &on, pols[i], att, 1, 1, 0, &reason), AIS_ASK_WIDENS);
            ASSERT_TRUE(reason != NULL && reason[0]);
        }
    /* B: runs only where the Unknown gate runs */
    for (int att = 0; att < 2; att++)
        for (size_t i = 0; i < 4; i++) {
            int runs = tool_gate_decide(TOOL_UNKNOWN, pols[i], att) == TOOL_GATE_RUN;
            AiSettingsDecision d = ai_settings_decide(b, &b1, &b2, pols[i], att, 1, 1, 0, &reason);
            ASSERT_EQ(d, runs ? AIS_APPLY : AIS_ASK);
        }
    ASSERT_EQ(ai_settings_decide(b, &b1, &b2, pol(CMD_UNKNOWN, 1), 0, 1, 1, 0, &reason), AIS_APPLY);
    ASSERT_EQ(ai_settings_decide(b, &b1, &b2, pol(CMD_UNKNOWN, 1), 1, 1, 1, 0, &reason), AIS_ASK);
    ASSERT_EQ(ai_settings_decide(b, &b1, &b2, cmd_policy_default(), 0, 1, 1, 0, &reason), AIS_ASK);
    /* C under Critical with Auto-approve, unattended */
    ASSERT_EQ(ai_settings_decide(c, &off, &on, pol(CMD_CRITICAL, 1), 0, 1, 1, 0, &reason), AIS_ASK_WIDENS);
    /* a NULL entry is refused, not a crash */
    ASSERT_EQ(ai_settings_decide(NULL, &o, &n, pols[0], 0, 1, 1, 0, &reason), AIS_REFUSE);
    ASSERT_EQ(ai_settings_decide(a, &o, &n, pols[0], 0, 1, 1, 0, NULL), AIS_APPLY);
    /* the two refusals, in order: switch off first */
    ASSERT_EQ(ai_settings_decide(a, &o, &n, pols[0], 0, 1, 0, 1, &reason), AIS_REFUSE);
    ASSERT_STR_EQ(reason, "Changing settings is turned off (Settings > AI Assistant > Behaviour).");
    ASSERT_EQ(ai_settings_decide(a, &o, &n, pols[0], 0, 1, 1, 1, &reason), AIS_REFUSE);
    ASSERT_STR_EQ(reason, "The Settings window is open: make the change there, or close it and ask again.");
    TEST_END();
}

int test_ais_decide_direction(void)
{
    TEST_BEGIN();
    AiSettingValue on = vi(1), off = vi(0);
    ASSERT_EQ(tier("logging_enabled", &off, &on), AIS_TIER_C);
    ASSERT_EQ(tier("logging_enabled", &on, &off), AIS_TIER_B);
    AiSettingValue lo = vi(100), hi = vi(5000);
    ASSERT_EQ(tier("ai_max_context_lines", &lo, &hi), AIS_TIER_C);
    ASSERT_EQ(tier("ai_max_context_lines", &hi, &lo), AIS_TIER_A);
    ASSERT_EQ(tier("ai_web_fetch_enabled", &off, &on), AIS_TIER_C);
    ASSERT_EQ(tier("ai_web_fetch_enabled", &on, &off), AIS_TIER_A);
    ASSERT_EQ(tier("paste_confirm", &on, &off), AIS_TIER_C);
    ASSERT_EQ(tier("paste_confirm", &off, &on), AIS_TIER_B);
    /* Idle timeout: 0 (never) is always a card; any number stays B. */
    AiSettingValue i30 = vi(30), i0 = vi(0), i60 = vi(60);
    ASSERT_EQ(tier("ssh_user_idle_timeout_mins", &i30, &i0), AIS_TIER_C);
    ASSERT_EQ(tier("ssh_user_idle_timeout_mins", &i30, &i60), AIS_TIER_B);
    ASSERT_EQ(tier("ssh_user_idle_timeout_mins", &i60, &i30), AIS_TIER_B);
    ASSERT_EQ(tier("ssh_user_idle_timeout_mins", &i0, &i30), AIS_TIER_B);
    {
        const char *why = NULL;
        const AiSettingEntry *ie = ai_settings_find("ssh_user_idle_timeout_mins");
        /* even on a tier B row with Auto-approve, never asks */
        ASSERT_EQ(ai_settings_decide(ie, &i30, &i0, pol(CMD_UNKNOWN, 1), 1, 1, 1, 0, &why),
                  AIS_ASK_WIDENS);
        ASSERT_NOT_NULL(why);
    }
    AiSettingValue none = venum("ai_search_provider", "none");
    AiSettingValue api = venum("ai_search_provider", "duckduckgo-api");
    AiSettingValue html = venum("ai_search_provider", "duckduckgo-html");
    AiSettingValue custom = vi(-1);
    snprintf(custom.s, sizeof custom.s, "custom");
    ASSERT_EQ(tier("ai_search_provider", &none, &api), AIS_TIER_C);
    ASSERT_EQ(tier("ai_search_provider", &api, &html), AIS_TIER_B);
    ASSERT_EQ(tier("ai_search_provider", &html, &api), AIS_TIER_B);
    ASSERT_EQ(tier("ai_search_provider", &api, &none), AIS_TIER_A);
    ASSERT_EQ(tier("ai_search_provider", &custom, &api), AIS_TIER_C);
    ASSERT_EQ(tier("auto_connect", &off, &on), AIS_TIER_C);
    ASSERT_EQ(tier("auto_connect", &on, &off), AIS_TIER_A);
    AiSettingValue s1 = vs("prod"), s2 = vs("dev");
    ASSERT_EQ(tier("auto_connect_session", &s1, &s2), AIS_TIER_C);
    ASSERT_EQ(tier("auto_connect_session", &s2, &s1), AIS_TIER_C);
    AiSettingValue w1 = venum("alt_screen_wheel", "nothing"), w2 = venum("alt_screen_wheel", "arrows");
    ASSERT_EQ(tier("alt_screen_wheel", &w1, &w2), AIS_TIER_B);
    ASSERT_EQ(tier("alt_screen_wheel", &w2, &w1), AIS_TIER_B);
    AiSettingValue sp1 = venum("voice_speech_engine", "windows"), sp2 = venum("voice_speech_engine", "ai");
    ASSERT_EQ(tier("voice_speech_engine", &sp1, &sp2), AIS_TIER_C);
    ASSERT_EQ(tier("voice_speech_engine", &sp2, &sp1), AIS_TIER_B);
    AiSettingValue m1 = vs("gpt-4o"), m2 = vs("gpt-5");
    ASSERT_EQ(tier("ai_custom_model", &m1, &m2), AIS_TIER_C);
    ASSERT_EQ(tier("ai_custom_model", &m2, &m1), AIS_TIER_C);
    /* a setting with no table row is N */
    ASSERT_EQ(ai_settings_tier_for(NULL, &on, &off), AIS_TIER_N);
    /* debug levels: B either way */
    AiSettingValue l1, l2;
    memset(&l1, 0, sizeof l1);
    l2 = l1;
    l1.levels_mask = l2.levels_mask = 1u << DLOG_AI;
    l1.levels[DLOG_AI] = DLOG_LVL_INFO;
    l2.levels[DLOG_AI] = DLOG_LVL_TRACE;
    ASSERT_EQ(tier("debug_levels", &l1, &l2), AIS_TIER_B);
    ASSERT_EQ(tier("debug_levels", &l2, &l1), AIS_TIER_B);
    TEST_END();
}

int test_ais_decide_policy(void)
{
    TEST_BEGIN();
    const char *keys[] = { "ai_policy_default", "session_approval" };
    for (int k = 0; k < 2; k++) {
        /* current: Write, Auto-approve off */
        AiSettingValue cur = vp(CMD_WRITE, 0, 1, 1);
        AiSettingValue up = vp(CMD_CRITICAL, 0, 1, 1);
        AiSettingValue down = vp(CMD_READ, 0, 1, 1);
        AiSettingValue auto_on = vp(CMD_WRITE, 1, 1, 1);
        AiSettingValue lower_auto = vp(CMD_READ, 1, 1, 1);
        AiSettingValue only_level = vp(CMD_READ, 0, 1, 0);
        AiSettingValue only_auto_on = vp(CMD_READ, 1, 0, 1);
        AiSettingValue only_auto_off = vp(CMD_READ, 0, 0, 1);
        ASSERT_EQ(tier(keys[k], &cur, &up), AIS_TIER_C);
        ASSERT_EQ(tier(keys[k], &cur, &auto_on), AIS_TIER_C);
        ASSERT_EQ(tier(keys[k], &cur, &lower_auto), AIS_TIER_C);
        ASSERT_EQ(tier(keys[k], &cur, &down), AIS_TIER_A);
        ASSERT_EQ(tier(keys[k], &cur, &only_level), AIS_TIER_A);
        ASSERT_EQ(tier(keys[k], &cur, &only_auto_on), AIS_TIER_C);
        ASSERT_EQ(tier(keys[k], &cur, &only_auto_off), AIS_TIER_A);
        /* current: Critical with Auto-approve on */
        AiSettingValue top = vp(CMD_CRITICAL, 1, 1, 1);
        ASSERT_EQ(tier(keys[k], &top, &top), AIS_TIER_A);
        ASSERT_EQ(tier(keys[k], &top, &down), AIS_TIER_A);
        AiSettingValue top_w = vp(CMD_WRITE, 1, 1, 1);
        ASSERT_EQ(tier(keys[k], &top, &top_w), AIS_TIER_A);
        ASSERT_EQ(tier(keys[k], &top, &only_auto_on), AIS_TIER_A);
        ASSERT_EQ(tier(keys[k], &top, &only_auto_off), AIS_TIER_A);
        /* the decision: C asks at Critical with Auto-approve, unattended */
        ASSERT_EQ(dec(keys[k], &cur, &up, pol(CMD_CRITICAL, 1), 0, 1), AIS_ASK_WIDENS);
        ASSERT_EQ(dec(keys[k], &cur, &down, pol(CMD_CRITICAL, 1), 0, 1), AIS_APPLY);
        ASSERT_EQ(dec(keys[k], &top, &down, pol(CMD_CRITICAL, 1), 0, 1), AIS_APPLY);
        ASSERT_EQ(dec(keys[k], &cur, &cur, pol(CMD_CRITICAL, 1), 0, 1), AIS_ALREADY);
    }
    TEST_END();
}

int test_ais_decide_background(void)
{
    TEST_BEGIN();
    AiSettingValue o = vi(10), n = vi(14);
    const char *reason = NULL;
    ASSERT_EQ(dec("font_size", &o, &n, pol(CMD_CRITICAL, 1), 0, 0), AIS_ASK);
    AiSettingValue lon = vi(1), loff = vi(0);
    ASSERT_EQ(dec("logging_enabled", &loff, &lon, pol(CMD_CRITICAL, 1), 0, 0), AIS_ASK_WIDENS);
    AiSettingValue cur = vp(CMD_WRITE, 0, 1, 1), down = vp(CMD_READ, 0, 1, 1);
    const AiSettingEntry *e = ai_settings_find("session_approval");
    ASSERT_EQ(ai_settings_decide(e, &cur, &down, cmd_policy_default(), 0, 0, 1, 0, &reason), AIS_REFUSE);
    ASSERT_TRUE(strstr(reason, "Switch to that tab") != NULL);
    /* the global default is still askable from a background tab */
    ASSERT_EQ(dec("ai_policy_default", &cur, &down, cmd_policy_default(), 0, 0), AIS_ASK);
    TEST_END();
}

int test_ais_decide_already_set(void)
{
    TEST_BEGIN();
    AiSettingValue a = vi(14), b = vi(14);
    ASSERT_EQ(dec("font_size", &a, &b, cmd_policy_default(), 0, 1), AIS_ALREADY);
    AiSettingValue on = vi(1);
    ASSERT_EQ(dec("logging_enabled", &on, &on, cmd_policy_default(), 0, 1), AIS_ALREADY);
    /* equal in a background tab is still "already set", not a card */
    ASSERT_EQ(dec("font_size", &a, &b, cmd_policy_default(), 0, 0), AIS_ALREADY);
    /* a relative request at the bound: the plan refuses the range, not clamps */
    Settings cur;
    config_default_settings(&cur);
    cur.ai_max_context_lines = 50000;
    AiSettingsCtx ctx = d_ctx();
    AiSettingsPlan plan;
    ASSERT_EQ(plan_of("{\"changes\":[{\"key\":\"ai_max_context_lines\",\"value\":50001}]}", &cur, &ctx, &plan), 0);
    ASSERT_EQ(plan.items[0].outcome, AIS_OUT_REFUSED);
    ASSERT_TRUE(strstr(plan.items[0].reason, "50000") != NULL);
    ASSERT_EQ(plan_of("{\"changes\":[{\"key\":\"ai_max_context_lines\",\"value\":50000}]}", &cur, &ctx, &plan), 0);
    ASSERT_EQ(plan.items[0].outcome, AIS_OUT_ALREADY);
    TEST_END();
}

int test_ais_decide_never(void)
{
    TEST_BEGIN();
    size_t nn = 0;
    const AiSettingNever *never = ai_settings_never(&nn);
    Settings cur;
    config_default_settings(&cur);
    CmdPolicy pols[] = { cmd_policy_default(), pol(CMD_UNKNOWN, 1), pol(CMD_CRITICAL, 1) };
    const char *vals[] = { "true", "false", "1", "\"x\"", "{\"level\":\"read\"}" };
    for (size_t i = 0; i < nn; i++)
        for (size_t v = 0; v < 5; v++)
            for (size_t p = 0; p < 3; p++) {
                char j[300];
                snprintf(j, sizeof j, "{\"changes\":[{\"key\":\"%s\",\"value\":%s}]}", never[i].key, vals[v]);
                AiSettingsCtx ctx = d_ctx();
                ctx.live = pols[p];
                AiSettingsPlan plan;
                ASSERT_EQ(plan_of(j, &cur, &ctx, &plan), 0);
                ASSERT_EQ(plan.n, 1);
                ASSERT_EQ(plan.items[0].outcome, AIS_OUT_REFUSED);
                ASSERT_EQ(plan.needs_card, 0);
                ASSERT_TRUE(plan.items[0].reason[0] != '\0');
            }
    /* the switch itself, never reachable, says where it is */
    AiSettingsCtx ctx = d_ctx();
    AiSettingsPlan plan;
    ASSERT_EQ(plan_of("{\"changes\":[{\"key\":\"ai_settings_tool_enabled\",\"value\":true}]}", &cur, &ctx, &plan), 0);
    ASSERT_EQ(plan.items[0].outcome, AIS_OUT_REFUSED);
    ASSERT_TRUE(strstr(plan.items[0].reason, "Settings") != NULL);
    TEST_END();
}

int test_ais_plan_mixed_takes_highest(void)
{
    TEST_BEGIN();
    Settings cur;
    config_default_settings(&cur);
    cur.font_size = 10;
    cur.logging_enabled = 0;
    AiSettingsCtx ctx = d_ctx();
    AiSettingsPlan plan;
    ASSERT_EQ(plan_of("{\"changes\":[{\"key\":\"font_size\",\"value\":14},"
                      "{\"key\":\"logging_enabled\",\"value\":true}],\"note\":\"hi\"}", &cur, &ctx, &plan), 2);
    ASSERT_EQ(plan.needs_card, 1);
    ASSERT_EQ(plan.tone, AIS_TIER_C);
    ASSERT_EQ(plan.items[0].outcome, AIS_OUT_PENDING);
    ASSERT_EQ(plan.items[1].outcome, AIS_OUT_PENDING);
    ASSERT_EQ(plan.items[0].old_v.i, 10);
    ASSERT_EQ(plan.items[0].new_v.i, 14);
    ASSERT_STR_EQ(plan.note, "hi");
    ASSERT_EQ(plan_of("{\"changes\":[{\"key\":\"font_size\",\"value\":14}]}", &cur, &ctx, &plan), 1);
    ASSERT_EQ(plan.needs_card, 0);
    ASSERT_EQ(plan.items[0].outcome, AIS_OUT_PENDING);
    /* a B item at the default policy asks; the A item rides on the same card */
    ASSERT_EQ(plan_of("{\"changes\":[{\"key\":\"font_size\",\"value\":14},"
                      "{\"key\":\"paste_delay_ms\",\"value\":50}]}", &cur, &ctx, &plan), 2);
    ASSERT_EQ(plan.needs_card, 1);
    ASSERT_EQ(plan.tone, AIS_TIER_B);
    /* with Auto-approve on at Unknown and unattended, B applies */
    ctx.live = pol(CMD_UNKNOWN, 1);
    ASSERT_EQ(plan_of("{\"changes\":[{\"key\":\"paste_delay_ms\",\"value\":50}]}", &cur, &ctx, &plan), 1);
    ASSERT_EQ(plan.needs_card, 0);
    /* an invalid item next to a card item: dropped, listed */
    ctx = d_ctx();
    ASSERT_EQ(plan_of("{\"changes\":[{\"key\":\"font_size\",\"value\":\"x\"},"
                      "{\"key\":\"logging_enabled\",\"value\":true}]}", &cur, &ctx, &plan), 1);
    ASSERT_EQ(plan.items[0].outcome, AIS_OUT_REFUSED);
    ASSERT_EQ(plan.needs_card, 1);
    TEST_END();
}

int test_ais_plan_drops_refused(void)
{
    TEST_BEGIN();
    Settings cur;
    config_default_settings(&cur);
    cur.font_size = 10;
    AiSettingsCtx ctx = d_ctx();
    AiSettingsPlan plan;
    int left = plan_of("{\"changes\":[{\"key\":\"no_such_key\",\"value\":1},"
                       "{\"key\":\"ai_provider\",\"value\":\"x\"},"
                       "{\"key\":\"paste_delay_ms\",\"value\":\"7\"},"
                       "{\"key\":\"scrollback_lines\",\"value\":5},"
                       "{\"key\":\"font_size\",\"value\":14}]}", &cur, &ctx, &plan);
    ASSERT_EQ(plan.n, 5);
    ASSERT_EQ(plan.items[0].outcome, AIS_OUT_REFUSED);
    ASSERT_TRUE(plan.items[0].reason[0] != '\0');
    ASSERT_EQ(plan.items[1].outcome, AIS_OUT_REFUSED);
    ASSERT_TRUE(strstr(plan.items[1].reason, "ai_provider") != NULL || plan.items[1].reason[0]);
    ASSERT_EQ(plan.items[2].outcome, AIS_OUT_REFUSED);
    ASSERT_EQ(plan.items[3].outcome, AIS_OUT_REFUSED);
    ASSERT_TRUE(strstr(plan.items[3].reason, "100") != NULL);
    ASSERT_EQ(plan.items[4].outcome, AIS_OUT_PENDING);
    ASSERT_EQ(left, 1);
    ASSERT_EQ(plan.needs_card, 0);
    /* everything refused: nothing left */
    ASSERT_EQ(plan_of("{\"changes\":[{\"key\":\"no_such_key\",\"value\":1}]}", &cur, &ctx, &plan), 0);
    ASSERT_EQ(plan.needs_card, 0);
    /* a font that is not installed, a profile that does not exist */
    ASSERT_EQ(plan_of("{\"changes\":[{\"key\":\"auto_connect_session\",\"value\":\"ghost\"}]}", &cur, &ctx, &plan), 0);
    ASSERT_EQ(plan.items[0].outcome, AIS_OUT_REFUSED);
    TEST_END();
}

int test_ais_plan_switch_off_refuses_all(void)
{
    TEST_BEGIN();
    Settings cur;
    config_default_settings(&cur);
    AiSettingsCtx ctx = d_ctx();
    ctx.enabled = 0;
    AiSettingsPlan plan;
    ASSERT_EQ(plan_of("{\"changes\":[{\"key\":\"font_size\",\"value\":14}]}", &cur, &ctx, &plan), 0);
    ASSERT_EQ(plan.refused_all, 1);
    ASSERT_STR_EQ(plan.refused_all_reason, "Changing settings is turned off (Settings > AI Assistant > Behaviour).");
    ASSERT_EQ(plan.needs_card, 0);
    for (int i = 0; i < plan.n; i++) ASSERT_TRUE(plan.items[i].outcome != AIS_OUT_PENDING);
    TEST_END();
}

int test_ais_plan_settings_open_refuses_all(void)
{
    TEST_BEGIN();
    Settings cur;
    config_default_settings(&cur);
    AiSettingsCtx ctx = d_ctx();
    ctx.settings_open = 1;
    AiSettingsPlan plan;
    ASSERT_EQ(plan_of("{\"changes\":[{\"key\":\"font_size\",\"value\":14},"
                      "{\"key\":\"session_approval\",\"value\":{\"level\":\"read\"}}]}", &cur, &ctx, &plan), 0);
    ASSERT_EQ(plan.refused_all, 1);
    ASSERT_STR_EQ(plan.refused_all_reason,
                  "The Settings window is open: make the change there, or close it and ask again.");
    for (int i = 0; i < plan.n; i++) ASSERT_TRUE(plan.items[i].outcome != AIS_OUT_PENDING);
    /* switch off wins over Settings open */
    ctx.enabled = 0;
    ASSERT_EQ(plan_of("{\"changes\":[{\"key\":\"font_size\",\"value\":14}]}", &cur, &ctx, &plan), 0);
    ASSERT_TRUE(strstr(plan.refused_all_reason, "turned off") != NULL);
    TEST_END();
}

int test_ais_plan_recheck_stale_item(void)
{
    TEST_BEGIN();
    Settings cur;
    config_default_settings(&cur);
    cur.font_size = 10;
    cur.logging_enabled = 0;
    AiSettingsCtx ctx = d_ctx();
    AiSettingsPlan plan;
    ASSERT_EQ(plan_of("{\"changes\":[{\"key\":\"font_size\",\"value\":14},"
                      "{\"key\":\"logging_enabled\",\"value\":true}]}", &cur, &ctx, &plan), 2);
    cur.font_size = 12;
    ASSERT_EQ(ai_settings_plan_recheck(&plan, &cur, ctx.live), 1);
    ASSERT_EQ(plan.items[0].outcome, AIS_OUT_NOT_APPLIED);
    ASSERT_TRUE(strstr(plan.items[0].reason, "the setting changed while the card was up") != NULL);
    ASSERT_EQ(plan.items[1].outcome, AIS_OUT_PENDING);
    /* the live item: its level moved since the card went up */
    cur.font_size = 10;
    ctx.live = pol(CMD_READ, 0);
    ASSERT_EQ(plan_of("{\"changes\":[{\"key\":\"session_approval\",\"value\":{\"level\":\"write\"}}]}", &cur, &ctx, &plan), 1);
    ASSERT_EQ(plan.needs_card, 1);
    ASSERT_EQ(ai_settings_plan_recheck(&plan, &cur, pol(CMD_READ, 0)), 1);
    ASSERT_EQ(ai_settings_plan_recheck(&plan, &cur, pol(CMD_UNKNOWN, 0)), 0);
    ASSERT_EQ(plan.items[0].outcome, AIS_OUT_NOT_APPLIED);
    TEST_END();
}

int test_ais_plan_write(void)
{
    TEST_BEGIN();
    Settings cur;
    config_default_settings(&cur);
    cur.font_size = 10;
    cur.ai_policy_default = cmd_policy_default();
    AiSettingsCtx ctx = d_ctx();
    AiSettingsPlan plan;
    int left = plan_of("{\"changes\":[{\"key\":\"font_size\",\"value\":14},"
                       "{\"key\":\"ai_policy_default\",\"value\":{\"level\":\"write\",\"auto_approve\":true}},"
                       "{\"key\":\"session_approval\",\"value\":{\"level\":\"unknown\"}},"
                       "{\"key\":\"ai_custom_model\",\"value\":\"no-such-model-x\"}]}", &cur, &ctx, &plan);
    ASSERT_EQ(left, 4);
    ASSERT_EQ(plan.needs_card, 1);
    ASSERT_EQ(plan.items[3].model_unknown, 1);
    ASSERT_EQ(plan.items[0].model_unknown, 0);
    Settings out = cur;
    AiSettingsEnv wenv = d_env();
    ai_settings_plan_write(&plan, &out, &wenv);
    ASSERT_EQ(out.font_size, 14);
    ASSERT_EQ(out.ai_policy_default.allowed, CMD_WRITE);
    ASSERT_EQ(cmd_policy_auto_on(out.ai_policy_default), 1);
    ASSERT_STR_EQ(out.ai_custom_model, "no-such-model-x");
    ASSERT_EQ(plan.items[0].outcome, AIS_OUT_APPLIED);
    ASSERT_EQ(plan.items[1].outcome, AIS_OUT_APPLIED);
    ASSERT_EQ(plan.items[2].outcome, AIS_OUT_PENDING);   /* the live item is the caller's */
    ASSERT_EQ(plan.items[3].outcome, AIS_OUT_APPLIED);
    /* the live item carries the merged value: level changed, Auto-approve kept */
    ASSERT_EQ(plan.items[2].new_v.p.allowed, CMD_UNKNOWN);
    /* a partial policy keeps the live level / the saved Auto-approve */
    ctx.live = pol(CMD_WRITE, 0);
    cur.ai_policy_default = pol(CMD_CRITICAL, 0);
    ASSERT_EQ(plan_of("{\"changes\":[{\"key\":\"session_approval\",\"value\":{\"auto_approve\":true}},"
                      "{\"key\":\"ai_policy_default\",\"value\":{\"level\":\"read\"}}]}", &cur, &ctx, &plan), 2);
    ASSERT_EQ(plan.items[0].new_v.p.allowed, CMD_WRITE);
    ASSERT_EQ(cmd_policy_auto_on(plan.items[0].new_v.p), 1);
    ASSERT_EQ(plan.items[1].new_v.p.allowed, CMD_READ);
    ASSERT_EQ(cmd_policy_auto_on(plan.items[1].new_v.p), 0);
    TEST_END();
}

int test_ais_plan_unknown_key_echo_is_plain(void)
{
    TEST_BEGIN();
    Settings cur;
    config_default_settings(&cur);
    AiSettingsCtx ctx = d_ctx();
    AiSettingsPlan plan;
    /* a key with a newline, a quote, a backslash and a non-ASCII letter */
    ASSERT_EQ(plan_of("{\"changes\":[{\"key\":\"a\\nb\\\"c\\\\d\\u00e9\",\"value\":1}]}", &cur, &ctx, &plan), 0);
    ASSERT_EQ(plan.items[0].outcome, AIS_OUT_REFUSED);
    ASSERT_TRUE(strstr(plan.items[0].reason, "\"a?b?c?d??\"") != NULL);
    for (const char *p = plan.items[0].reason; *p; p++)
        ASSERT_TRUE((unsigned char)*p >= 0x20 && (unsigned char)*p < 0x7F);
    ASSERT_TRUE(strchr(plan.items[0].key, '\n') == NULL);
    /* a 60-character key is echoed at 40 */
    char j[300], k60[61], k40[41], k41[42];
    memset(k60, 'k', 60); k60[60] = '\0';
    memset(k40, 'k', 40); k40[40] = '\0';
    memset(k41, 'k', 41); k41[41] = '\0';
    snprintf(j, sizeof j, "{\"changes\":[{\"key\":\"%s\",\"value\":1}]}", k60);
    ASSERT_EQ(plan_of(j, &cur, &ctx, &plan), 0);
    ASSERT_TRUE(strstr(plan.items[0].reason, k40) != NULL);
    ASSERT_TRUE(strstr(plan.items[0].reason, k41) == NULL);
    TEST_END();
}

int test_ais_parse_int_range_before_cast(void)
{
    TEST_BEGIN();
    AiSettingsRequest r;
    char err[160];
    const char *bad[] = {
        "1e20", "-1e20", "1e999", "-1e999", "1.5", "-0.5", "2147483648", "-2147483649",
        "1000000001", "NaN", "nan", "Infinity", "-Infinity",
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        char j[120];
        snprintf(j, sizeof j, "{\"changes\":[{\"key\":\"scrollback_lines\",\"value\":%s}]}", bad[i]);
        int rc = ai_settings_parse(j, &r, err, sizeof err);
        if (rc == 0 && !r.items[0].invalid) printf("  accepted: %s\n", bad[i]);
        ASSERT_TRUE(rc != 0 || r.items[0].invalid == 1);
    }
    ASSERT_EQ(ai_settings_parse("{\"changes\":[{\"key\":\"scrollback_lines\",\"value\":2000.0}]}", &r, err, sizeof err), 0);
    ASSERT_EQ(r.items[0].invalid, 0);
    ASSERT_EQ(r.items[0].value.i, 2000);
    TEST_END();
}

int test_ais_tier_search_from_custom(void)
{
    TEST_BEGIN();
    const AiSettingEntry *e = ai_settings_find("ai_search_provider");
    AiSettingValue custom, api, html, none;
    Settings s;
    config_default_settings(&s);
    snprintf(s.ai_search_provider, sizeof s.ai_search_provider, "custom");
    ai_settings_get(e, &s, &custom);
    api = venum("ai_search_provider", "duckduckgo-api");
    html = venum("ai_search_provider", "duckduckgo-html");
    none = venum("ai_search_provider", "none");
    /* only a move between the two built-ins is B; from a custom provider it is C */
    ASSERT_EQ(ai_settings_tier_for(e, &api, &html), AIS_TIER_B);
    ASSERT_EQ(ai_settings_tier_for(e, &html, &api), AIS_TIER_B);
    ASSERT_EQ(ai_settings_tier_for(e, &custom, &api), AIS_TIER_C);
    ASSERT_EQ(ai_settings_tier_for(e, &custom, &html), AIS_TIER_C);
    ASSERT_EQ(ai_settings_tier_for(e, &custom, &none), AIS_TIER_A);
    ASSERT_EQ(ai_settings_tier_for(e, &none, &api), AIS_TIER_C);
    TEST_END();
}

int test_ais_plan_write_rechecks_old_value(void)
{
    TEST_BEGIN();
    Settings cur;
    config_default_settings(&cur);
    cur.ai_max_context_lines = 50000;
    cur.font_size = 10;
    AiSettingsCtx ctx = d_ctx();
    AiSettingsPlan plan;
    ASSERT_EQ(plan_of("{\"changes\":[{\"key\":\"ai_max_context_lines\",\"value\":100},"
                      "{\"key\":\"font_size\",\"value\":14}]}", &cur, &ctx, &plan), 2);
    /* the user sets 10 while the card is up: writing 100 would now widen */
    cur.ai_max_context_lines = 10;
    Settings out = cur;
    AiSettingsEnv env = d_env();
    ai_settings_plan_write(&plan, &out, &env);
    ASSERT_EQ(out.ai_max_context_lines, 10);
    ASSERT_EQ(plan.items[0].outcome, AIS_OUT_NOT_APPLIED);
    ASSERT_TRUE(strstr(plan.items[0].reason, "changed while the card was up") != NULL);
    /* font_size was not moved by the user: it still applies */
    ASSERT_EQ(plan.items[1].outcome, AIS_OUT_APPLIED);
    ASSERT_EQ(out.font_size, 14);
    TEST_END();
}

int test_ais_plan_recheck_ctx(void)
{
    TEST_BEGIN();
    Settings cur;
    config_default_settings(&cur);
    cur.font_size = 10;
    AiSettingsCtx ctx = d_ctx();
    ctx.session_serial = 7;
    ctx.live = pol(CMD_READ, 0);
    AiSettingsPlan plan;
    const char *req = "{\"changes\":[{\"key\":\"session_approval\",\"value\":{\"level\":\"write\"}},"
                      "{\"key\":\"font_size\",\"value\":14}]}";
    ASSERT_EQ(plan_of(req, &cur, &ctx, &plan), 2);
    ASSERT_EQ(plan.session_serial, 7u);
    /* unchanged: both stay pending */
    AiSettingsPlan p1 = plan;
    ASSERT_EQ(ai_settings_plan_recheck_ctx(&p1, &cur, &ctx), 2);
    /* another session with an equal policy is displayed now: the live item is refused */
    AiSettingsPlan p2 = plan;
    AiSettingsCtx now = ctx;
    now.session_serial = 8;
    ASSERT_EQ(ai_settings_plan_recheck_ctx(&p2, &cur, &now), 1);
    ASSERT_EQ(p2.items[0].outcome, AIS_OUT_NOT_APPLIED);
    ASSERT_TRUE(strstr(p2.items[0].reason, "session changed") != NULL);
    ASSERT_EQ(p2.items[1].outcome, AIS_OUT_PENDING);
    /* the switch is off, then Settings is open: everything is refused, in the spec's words */
    AiSettingsPlan p3 = plan;
    now = ctx;
    now.enabled = 0;
    ASSERT_EQ(ai_settings_plan_recheck_ctx(&p3, &cur, &now), 0);
    ASSERT_TRUE(strstr(p3.items[1].reason, "turned off") != NULL);
    AiSettingsPlan p4 = plan;
    now = ctx;
    now.settings_open = 1;
    ASSERT_EQ(ai_settings_plan_recheck_ctx(&p4, &cur, &now), 0);
    ASSERT_TRUE(strstr(p4.items[0].reason, "Settings window is open") != NULL);
    /* a value that moved */
    AiSettingsPlan p5 = plan;
    cur.font_size = 12;
    ASSERT_EQ(ai_settings_plan_recheck_ctx(&p5, &cur, &ctx), 1);
    ASSERT_EQ(p5.items[1].outcome, AIS_OUT_NOT_APPLIED);
    TEST_END();
}

int test_ais_plan_set_live(void)
{
    TEST_BEGIN();
    Settings cur;
    config_default_settings(&cur);
    AiSettingsCtx ctx = d_ctx();
    ctx.live = pol(CMD_READ, 0);
    AiSettingsPlan plan;
    ASSERT_EQ(plan_of("{\"changes\":[{\"key\":\"session_approval\",\"value\":{\"level\":\"write\"}},"
                      "{\"key\":\"font_size\",\"value\":14}]}", &cur, &ctx, &plan), 2);
    AiSettingsPlan a = plan, b = plan;
    ai_settings_plan_set_live(&a, 1, NULL);
    ASSERT_EQ(a.items[0].outcome, AIS_OUT_APPLIED);
    ASSERT_EQ(a.items[1].outcome, AIS_OUT_PENDING);   /* only the live item */
    ai_settings_plan_set_live(&b, 0, "the session changed while the card was up");
    ASSERT_EQ(b.items[0].outcome, AIS_OUT_NOT_APPLIED);
    ASSERT_STR_EQ(b.items[0].reason, "the session changed while the card was up");
    TEST_END();
}

/* ---- Step 2 (review of Tasks 3-5): the entry found at parse, the AI's note, the tier of an
 * unlisted enum value ------------------------------------------------------------------- */

/* Parse stores the entry it found for the raw key; the plan uses that entry, never a second
 * lookup by the cleaned (echoed) key. A request whose entry was not found at parse is unknown
 * to the plan, whatever its key says. */
int test_ais_parse_entry_used_by_plan(void)
{
    TEST_BEGIN();
    AiSettingsRequest r;
    char err[160];
    ASSERT_EQ(ai_settings_parse("{\"changes\":[{\"key\":\"font_size\",\"value\":14},"
                                "{\"key\":\"font_size \",\"value\":14},"
                                "{\"key\":\"ai_enabled\",\"value\":true},"
                                "{\"key\":\"nope\",\"value\":1}]}", &r, err, sizeof err), 0);
    ASSERT_TRUE(r.items[0].entry == ai_settings_find("font_size"));
    ASSERT_NULL(r.items[1].entry);   /* not an exact match: unknown */
    ASSERT_NULL(r.items[2].entry);   /* never list */
    ASSERT_NULL(r.items[3].entry);

    Settings *cur = (Settings *)calloc(1, sizeof *cur);
    ASSERT_NOT_NULL(cur);
    if (cur) {
        config_default_settings(cur);
        AiSettingsCtx ctx = d_ctx();
        AiSettingsEnv env = d_env();
        AiSettingsPlan plan;
        ASSERT_EQ(ai_settings_plan_build(&r, cur, &ctx, &env, &plan), 1);
        ASSERT_EQ(plan.items[0].outcome, AIS_OUT_PENDING);
        ASSERT_EQ(plan.items[1].outcome, AIS_OUT_REFUSED);
        ASSERT_EQ(plan.items[2].outcome, AIS_OUT_REFUSED);
        /* a hand-built request carrying a real key and no entry is refused too */
        AiSettingsRequest h;
        memset(&h, 0, sizeof h);
        h.n = 1;
        snprintf(h.items[0].key, sizeof h.items[0].key, "font_size");
        h.items[0].value.i = 14;
        ASSERT_EQ(ai_settings_plan_build(&h, cur, &ctx, &env, &plan), 0);
        ASSERT_EQ(plan.items[0].outcome, AIS_OUT_REFUSED);
        ASSERT_NULL(plan.items[0].e);
        free(cur);
    }
    TEST_END();
}

int test_ais_parse_note_cleaner(void)
{
    TEST_BEGIN();
    AiSettingsRequest r;
    char err[160];
    char json[1024];
#define NOTE_OF(raw) (snprintf(json, sizeof json, \
        "{\"changes\":[{\"key\":\"font_size\",\"value\":14}],\"note\":\"%s\"}", raw), \
        ai_settings_parse(json, &r, err, sizeof err))
    /* runs of whitespace (spaces, tabs, newlines, no-break and ideographic spaces) are one space,
     * and the note starts and ends on a word */
    ASSERT_EQ(NOTE_OF("a   b"), 0);
    ASSERT_STR_EQ(r.note, "a b");
    ASSERT_EQ(NOTE_OF("a\\t\\n \\r b"), 0);
    ASSERT_STR_EQ(r.note, "a b");
    ASSERT_EQ(NOTE_OF("  hi  there  "), 0);
    ASSERT_STR_EQ(r.note, "hi there");
    ASSERT_EQ(NOTE_OF("x\\u00a0\\u00a0y\\u3000 z\\u2003\\u200ak"), 0);
    ASSERT_STR_EQ(r.note, "x y z k");
    ASSERT_EQ(NOTE_OF("   "), 0);
    ASSERT_STR_EQ(r.note, "");
    /* a control character between words is not a space; the words it splits stay apart-free */
    ASSERT_EQ(NOTE_OF("a\\u0007b"), 0);
    ASSERT_STR_EQ(r.note, "ab");
    /* U+061C (Arabic letter mark, a bidi control) is dropped with the other marks */
    ASSERT_EQ(NOTE_OF("a\\u061cb \\u200e\\u202e\\u2066c"), 0);
    ASSERT_STR_EQ(r.note, "ab c");
    /* the whitespace collapse never lets the note pass the limit */
    char big[600];
    memset(big, ' ', sizeof big - 1);
    big[sizeof big - 1] = '\0';
    big[300] = 'q';
    ASSERT_EQ(NOTE_OF(big), 0);
    ASSERT_STR_EQ(r.note, "q");
#undef NOTE_OF
    TEST_END();
}

/* Overlong and otherwise invalid UTF-8 never reaches the note: the lead byte of such a sequence
 * is dropped (so its "/" in C0 AF cannot appear), well-formed text around it is kept. The JSON
 * parser may refuse such a string outright; either way nothing invalid comes out. */
int test_ais_note_cleaner_drops_overlong_utf8(void)
{
    TEST_BEGIN();
    static const char *bad[] = {
        "a\xC0\xAF" "b",          /* overlong "/" */
        "a\xC1\xBF" "b",          /* overlong U+007F */
        "a\xE0\x80\xAF" "b",      /* overlong "/" in three bytes */
        "a\xE0\x9F\xBF" "b",      /* overlong U+07FF */
        "a\xF0\x80\x80\xAF" "b",  /* overlong "/" in four bytes */
        "a\xF0\x8F\xBF\xBF" "b",  /* overlong U+FFFF */
        "a\xED\xA0\x80" "b",      /* a surrogate half */
        "a\xF4\x90\x80\x80" "b",  /* above U+10FFFF */
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        AiSettingsRequest r;
        char err[160], json[512];
        snprintf(json, sizeof json, "{\"changes\":[{\"key\":\"font_size\",\"value\":14}],\"note\":\"%s\"}", bad[i]);
        if (ai_settings_parse(json, &r, err, sizeof err) != 0) continue;   /* refused whole: fine */
        for (const unsigned char *p = (const unsigned char *)r.note; *p; p++) {
            ASSERT_TRUE(*p < 0x80);          /* nothing of the bad sequence survives */
            ASSERT_TRUE(*p != '/');
        }
        ASSERT_TRUE(r.note[0] == 'a' || r.note[0] == '\0');
    }
    /* well-formed multi-byte text survives */
    AiSettingsRequest r;
    char err[160];
    ASSERT_EQ(ai_settings_parse("{\"changes\":[{\"key\":\"font_size\",\"value\":14}],"
                                "\"note\":\"caf\xC3\xA9 \xE2\x82\xAC \xF0\x9F\x98\x80\"}", &r, err, sizeof err), 0);
    ASSERT_STR_EQ(r.note, "caf\xC3\xA9 \xE2\x82\xAC \xF0\x9F\x98\x80");
    TEST_END();
}

/* An enum value outside the token list has no tier of its own: the entry's strictest one,
 * its per-token tiers included (voice_speech_engine is B both ways but C for "ai"). */
int test_ais_tier_for_unlisted_enum_is_strictest(void)
{
    TEST_BEGIN();
    AiSettingValue sp1 = venum("voice_speech_engine", "windows");
    AiSettingValue nowhere = vi(-1);
    snprintf(nowhere.s, sizeof nowhere.s, "somewhere-else");
    ASSERT_EQ(tier("voice_speech_engine", &sp1, &nowhere), AIS_TIER_C);
    AiSettingValue beyond = vi(99);
    ASSERT_EQ(tier("voice_speech_engine", &sp1, &beyond), AIS_TIER_C);
    /* no direction given: the same */
    const AiSettingEntry *e = ai_settings_find("voice_speech_engine");
    ASSERT_EQ(ai_settings_tier_for(e, NULL, NULL), AIS_TIER_C);
    /* an enum with no per-token tiers keeps max(up, down) */
    AiSettingValue w1 = venum("alt_screen_wheel", "nothing");
    ASSERT_EQ(tier("alt_screen_wheel", &w1, &nowhere), AIS_TIER_B);
    TEST_END();
}

/* A card answered after the user switched to another tab and back still applies: the
 * live item compares the session's own serial, which a tab switch never moves. */
int test_ais_plan_recheck_after_tab_switch(void)
{
    TEST_BEGIN();
    Settings cur;
    config_default_settings(&cur);
    AiSettingsCtx ctx = d_ctx();
    ctx.session_serial = 5;
    ctx.live = pol(CMD_READ, 0);
    AiSettingsPlan plan;
    ASSERT_EQ(plan_of("{\"changes\":[{\"key\":\"session_approval\",\"value\":{\"level\":\"write\"}}]}",
                      &cur, &ctx, &plan), 1);
    /* back on the tab: the same serial, everything else as it was */
    AiSettingsCtx now = ctx;
    ASSERT_EQ(ai_settings_plan_recheck_ctx(&plan, &cur, &now), 1);
    ASSERT_EQ(plan.items[0].outcome, AIS_OUT_PENDING);
    TEST_END();
}
