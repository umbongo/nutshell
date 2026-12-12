/* tests/test_ai_settings.c -- the AI settings tool's allow list, never list
 * and value checks (src/core/ai_settings.c). */
#include "test_framework.h"
#include "ai_settings.h"
#include "ai_prompt.h"
#include "app_font.h"
#include "settings_help.h"
#include "voice_config.h"
#include "ui_theme.h"
#include <stdio.h>
#include <string.h>

static int g_font_ok = 1;
static int env_font(const char *face, void *ctx) { (void)face; (void)ctx; return g_font_ok; }
static int env_profile_none(const char *name, void *ctx) { (void)name; (void)ctx; return 0; }
static int env_profile_prod(const char *name, void *ctx) { (void)ctx; return strcmp(name, "prod") == 0; }

static AiSettingsEnv make_env(int speech)
{
    AiSettingsEnv env;
    memset(&env, 0, sizeof env);
    env.font_installed = env_font;
    env.profile_exists = env_profile_prod;
    env.ai_speech_ready = speech;
    env.provider = "openai";
    return env;
}

static int chk_int(const char *key, int v, char *err, size_t cap)
{
    const AiSettingEntry *e = ai_settings_find(key);
    AiSettingValue val;
    memset(&val, 0, sizeof val);
    val.i = v;
    AiSettingsEnv env = make_env(0);
    return e ? ai_settings_check(e, &val, &env, err, cap) : -1;
}

static int chk_str(const char *key, const char *s, const AiSettingsEnv *env, char *err, size_t cap)
{
    const AiSettingEntry *e = ai_settings_find(key);
    AiSettingValue val;
    memset(&val, 0, sizeof val);
    snprintf(val.s, sizeof val.s, "%s", s);
    return e ? ai_settings_check(e, &val, env, err, cap) : -1;
}

int test_ais_complete(void)
{
    TEST_BEGIN();
    size_t nkeys = 0, nallow = 0, nnever = 0;
    const ConfigSettingKey *keys = config_setting_keys(&nkeys);
    const AiSettingEntry *allow = ai_settings_entries(&nallow);
    const AiSettingNever *never = ai_settings_never(&nnever);
    ASSERT_EQ(nkeys, (size_t)76);
    ASSERT_EQ(nallow, (size_t)47);
    ASSERT_EQ(nnever, (size_t)30);
    for (size_t i = 0; i < nkeys; i++) {
        int a = ai_settings_find(keys[i].key) != NULL;
        int n = ai_settings_never_find(keys[i].key) != NULL;
        if (a + n != 1) printf("  key in %d lists: %s\n", a + n, keys[i].key);
        ASSERT_EQ(a + n, 1);
    }
    int live = 0;
    for (size_t i = 0; i < nallow; i++) {
        int is_cfg = 0;
        for (size_t k = 0; k < nkeys; k++)
            if (strcmp(allow[i].key, keys[k].key) == 0) is_cfg = 1;
        if (allow[i].live) {
            live++;
            ASSERT_STR_EQ(allow[i].key, "session_approval");
            ASSERT_FALSE(is_cfg);
        } else {
            ASSERT_TRUE(is_cfg);
        }
        ASSERT_TRUE(allow[i].desc != NULL && allow[i].desc[0]);
        ASSERT_TRUE(allow[i].tier_up < AIS_TIER_N && allow[i].tier_down < AIS_TIER_N);
        int any_c = allow[i].tier_up == AIS_TIER_C || allow[i].tier_down == AIS_TIER_C;
        for (int t = 0; allow[i].tier_to && t < allow[i].n_tokens; t++)
            if (allow[i].tier_to[t] == AIS_TIER_C) any_c = 1;
        if (any_c)
            ASSERT_TRUE(allow[i].widens != NULL && allow[i].widens[0]);
        for (size_t j = i + 1; j < nallow; j++) ASSERT_TRUE(strcmp(allow[i].key, allow[j].key) != 0);
    }
    ASSERT_EQ(live, 1);
    for (size_t i = 0; i < nnever; i++) {
        int is_cfg = 0;
        for (size_t k = 0; k < nkeys; k++)
            if (strcmp(never[i].key, keys[k].key) == 0) is_cfg = 1;
        ASSERT_TRUE(is_cfg);
        ASSERT_TRUE(never[i].reason && never[i].reason[0]);
        ASSERT_TRUE(never[i].where && never[i].where[0]);
    }
    ASSERT_NULL(ai_settings_find("ai_api_key"));
    ASSERT_NULL(ai_settings_never_find("font"));
    ASSERT_NULL(ai_settings_find(NULL));
    TEST_END();
}

int test_ais_never_has_secrets_and_switches(void)
{
    TEST_BEGIN();
    const char *must[] = { "ai_api_key", "stt_api_key", "tts_api_key", "ai_enabled",
                           "ai_settings_tool_enabled", "ai_provider", "ai_custom_url",
                           "ai_system_notes" };
    for (size_t i = 0; i < sizeof must / sizeof must[0]; i++) {
        ASSERT_NOT_NULL(ai_settings_never_find(must[i]));
        ASSERT_NULL(ai_settings_find(must[i]));
    }
    const AiSettingNever *sw = ai_settings_never_find("ai_settings_tool_enabled");
    ASSERT_NOT_NULL(sw);
    if (sw) ASSERT_STR_EQ(sw->where, "Settings > AI Assistant > Behaviour");
    const AiSettingEntry *m = ai_settings_find("ai_custom_model");
    ASSERT_NOT_NULL(m);
    if (m) {
        ASSERT_EQ(m->tier_up, AIS_TIER_C);
        ASSERT_EQ(m->tier_down, AIS_TIER_C);
    }
    /* The tiers the plan's rulings and the spec fix */
    const AiSettingEntry *ac = ai_settings_find("auto_connect");
    ASSERT_TRUE(ac && ac->tier_up == AIS_TIER_C && ac->tier_down == AIS_TIER_A);
    const AiSettingEntry *as = ai_settings_find("auto_connect_session");
    ASSERT_TRUE(as && as->tier_up == AIS_TIER_C && as->tier_down == AIS_TIER_C);
    const AiSettingEntry *pc = ai_settings_find("paste_confirm");
    ASSERT_TRUE(pc && pc->tier_up == AIS_TIER_B && pc->tier_down == AIS_TIER_C);
    const AiSettingEntry *aw = ai_settings_find("alt_screen_wheel");
    ASSERT_TRUE(aw && aw->tier_up == AIS_TIER_B && aw->tier_down == AIS_TIER_B);
    const AiSettingEntry *pd = ai_settings_find("ai_policy_default");
    ASSERT_TRUE(pd && pd->tier_up == AIS_TIER_C && pd->tier_down == AIS_TIER_A);
    const AiSettingEntry *sa = ai_settings_find("session_approval");
    ASSERT_TRUE(sa && sa->live && sa->tier_up == AIS_TIER_C && sa->tier_down == AIS_TIER_A);
    const AiSettingEntry *lg = ai_settings_find("logging_enabled");
    ASSERT_TRUE(lg && lg->tier_up == AIS_TIER_C && lg->tier_down == AIS_TIER_B);
    const AiSettingEntry *sp = ai_settings_find("ai_search_provider");
    ASSERT_TRUE(sp && sp->tier_to != NULL && sp->n_tokens == 3);
    if (sp && sp->tier_to) ASSERT_EQ(sp->tier_to[0], AIS_TIER_A);
    TEST_END();
}

int test_ais_labels_match_config_keys(void)
{
    TEST_BEGIN();
    size_t nkeys = 0, n = 0;
    const ConfigSettingKey *keys = config_setting_keys(&nkeys);
    const AiSettingEntry *all = ai_settings_entries(&n);
    for (size_t i = 0; i < n; i++) {
        const char *lab = ai_settings_label(&all[i]);
        ASSERT_TRUE(lab && lab[0]);
        if (lab) ASSERT_TRUE(lab[strlen(lab) - 1] != ':');
        if (all[i].live) continue;
        for (size_t k = 0; k < nkeys; k++) {
            if (strcmp(all[i].key, keys[k].key) != 0) continue;
            ASSERT_EQ(all[i].sh_id, keys[k].sh_id);
            if (all[i].sh_id == SH_NONE) {
                ASSERT_TRUE(keys[k].label != NULL);
                if (keys[k].label) ASSERT_STR_EQ(lab, keys[k].label);
            } else {
                const SettingsHelp *h = settings_help_get(all[i].sh_id);
                ASSERT_NOT_NULL(h);
                if (h) {
                    char want[128];
                    snprintf(want, sizeof want, "%s", h->label);
                    size_t l = strlen(want);
                    if (l && want[l - 1] == ':') want[l - 1] = '\0';
                    ASSERT_STR_EQ(lab, want);
                }
            }
        }
    }
    TEST_END();
}

int test_ais_ranges_match_settings_help(void)
{
    TEST_BEGIN();
    size_t n = 0;
    const AiSettingEntry *all = ai_settings_entries(&n);
    int ints = 0;
    for (size_t i = 0; i < n; i++) {
        const AiSettingEntry *e = &all[i];
        if (e->type != AIS_T_INT) continue;
        ints++;
        const SettingsHelp *h = e->sh_id >= 0 ? settings_help_get(e->sh_id) : NULL;
        if (h && (h->min || h->max)) {
            ASSERT_EQ(e->min, h->min);
            ASSERT_EQ(e->max, h->max);
            ASSERT_EQ(e->zero_means_never, (h->flags & SH_F_ZERO_MEANS_NEVER) ? 1 : 0);
        }
        /* min and max survive settings_validate() */
        int vals[2] = { e->min, e->max };
        for (int k = 0; k < 2; k++) {
            Settings s;
            config_default_settings(&s);
            AiSettingValue v, back;
            memset(&v, 0, sizeof v);
            v.i = vals[k];
            ai_settings_set(e, &s, &v);
            settings_validate(&s);
            ai_settings_get(e, &s, &back);
            if (back.i != vals[k]) printf("  %s %d came back %d\n", e->key, vals[k], back.i);
            ASSERT_EQ(back.i, vals[k]);
        }
    }
    ASSERT_TRUE(ints >= 13);
    /* Voice ranges have no help-table range: pin them to voice_config.h */
    const AiSettingEntry *g = ai_settings_find("voice_mic_gain_db");
    ASSERT_TRUE(g && g->min == VOICE_GAIN_MIN_DB && g->max == VOICE_GAIN_MAX_DB);
    const AiSettingEntry *d = ai_settings_find("voice_mic_delay_ms");
    ASSERT_TRUE(d && d->min == VOICE_MIC_DELAY_MIN && d->max == VOICE_MIC_DELAY_MAX);
    const AiSettingEntry *p = ai_settings_find("voice_pause_ms");
    ASSERT_TRUE(p && p->min == VOICE_PAUSE_MIN_MS && p->max == VOICE_PAUSE_MAX_MS);
    const AiSettingEntry *f = ai_settings_find("font_size");
    ASSERT_TRUE(f && f->min == k_app_font_sizes[0] && f->max == k_app_font_sizes[APP_FONT_NUM_SIZES - 1]);
    TEST_END();
}

int test_ais_get_set_roundtrip(void)
{
    TEST_BEGIN();
    size_t n = 0;
    const AiSettingEntry *all = ai_settings_entries(&n);
    for (size_t i = 0; i < n; i++) {
        if (all[i].live) continue;
        Settings a, b;
        config_default_settings(&a);
        config_default_settings(&b);
        AiSettingValue v1, v2;
        ai_settings_get(&all[i], &a, &v1);
        ai_settings_set(&all[i], &b, &v1);
        ai_settings_get(&all[i], &b, &v2);
        if (!ai_settings_value_equal(&all[i], &v1, &v2)) printf("  roundtrip: %s\n", all[i].key);
        ASSERT_TRUE(ai_settings_value_equal(&all[i], &v1, &v2));
        ASSERT_TRUE(ai_settings_value_equal(&all[i], &v1, &v1));
        char txt[160];
        (void)ai_settings_value_text(&all[i], &v1, txt, sizeof txt);
    }
    /* A changed value is unequal, and writes only its own field */
    const AiSettingEntry *e = ai_settings_find("paste_confirm");
    Settings s;
    config_default_settings(&s);
    AiSettingValue on, off;
    memset(&on, 0, sizeof on);
    memset(&off, 0, sizeof off);
    on.i = 1;
    ASSERT_FALSE(ai_settings_value_equal(e, &on, &off));
    ai_settings_set(e, &s, &off);
    ASSERT_EQ(s.paste_confirm, 0);
    ai_settings_set(e, &s, &on);
    ASSERT_EQ(s.paste_confirm, 1);
    /* policy and levels */
    const AiSettingEntry *pol = ai_settings_find("ai_policy_default");
    AiSettingValue pv;
    memset(&pv, 0, sizeof pv);
    pv.p.allowed = CMD_WRITE;
    pv.p.unattended = POLICY_NONE;
    pv.has_level = 1;
    ai_settings_set(pol, &s, &pv);
    ASSERT_EQ(s.ai_policy_default.allowed, CMD_WRITE);
    ASSERT_EQ(cmd_policy_auto_on(s.ai_policy_default), 0);
    pv.has_level = 0;
    pv.has_auto = 1;
    pv.p.unattended = CMD_WRITE;
    ai_settings_set(pol, &s, &pv);
    ASSERT_EQ(s.ai_policy_default.allowed, CMD_WRITE);
    ASSERT_EQ(cmd_policy_auto_on(s.ai_policy_default), 1);
    const AiSettingEntry *lv = ai_settings_find("debug_levels");
    AiSettingValue lvv;
    memset(&lvv, 0, sizeof lvv);
    lvv.levels[DLOG_AI] = (unsigned char)DLOG_LVL_DEBUG;
    lvv.levels_mask = 1u << DLOG_AI;
    ai_settings_set(lv, &s, &lvv);
    ASSERT_EQ((int)s.debug_levels[DLOG_AI], (int)DLOG_LVL_DEBUG);
    ASSERT_EQ((int)s.debug_levels[DLOG_SSH], (int)DLOG_DEFAULT_LEVEL);
    TEST_END();
}

int test_ais_value_text(void)
{
    TEST_BEGIN();
    char t[160];
    Settings s;
    config_default_settings(&s);
    AiSettingValue v;
    ai_settings_get(ai_settings_find("paste_confirm"), &s, &v);
    ASSERT_TRUE(ai_settings_value_text(ai_settings_find("paste_confirm"), &v, t, sizeof t) > 0);
    ASSERT_STR_EQ(t, "on");
    ai_settings_get(ai_settings_find("font_size"), &s, &v);
    ai_settings_value_text(ai_settings_find("font_size"), &v, t, sizeof t);
    ASSERT_STR_EQ(t, "10");
    ai_settings_get(ai_settings_find("alt_screen_wheel"), &s, &v);
    ai_settings_value_text(ai_settings_find("alt_screen_wheel"), &v, t, sizeof t);
    ASSERT_STR_EQ(t, "Do nothing");
    AiSettingValue pv;
    memset(&pv, 0, sizeof pv);
    pv.has_level = pv.has_auto = 1;
    pv.p.allowed = CMD_WRITE;
    pv.p.unattended = CMD_WRITE;
    ai_settings_value_text(ai_settings_find("ai_policy_default"), &pv, t, sizeof t);
    ASSERT_STR_EQ(t, "Write, Auto-approve on");
    AiSettingValue lv;
    memset(&lv, 0, sizeof lv);
    lv.levels[DLOG_AI] = (unsigned char)DLOG_LVL_DEBUG;
    lv.levels[DLOG_SSH] = (unsigned char)DLOG_LVL_INFO;
    lv.levels_mask = (1u << DLOG_AI) | (1u << DLOG_SSH);
    ai_settings_value_text(ai_settings_find("debug_levels"), &lv, t, sizeof t);
    ASSERT_STR_EQ(t, "ai: debug, ssh: info");
    AiSettingValue th;
    memset(&th, 0, sizeof th);
    snprintf(th.s, sizeof th.s, "Onyx Light");
    ai_settings_value_text(ai_settings_find("colour_scheme"), &th, t, sizeof t);
    ASSERT_STR_EQ(t, "Onyx Light");
    AiSettingValue none;
    memset(&none, 0, sizeof none);
    ASSERT_EQ(ai_settings_value_text(ai_settings_find("font"), &none, t, sizeof t), 0);
    TEST_END();
}

int test_ais_check_ranges(void)
{
    TEST_BEGIN();
    char err[256];
    ASSERT_EQ(chk_int("font_size", 14, err, sizeof err), 1);
    ASSERT_EQ(chk_int("font_size", 15, err, sizeof err), 0);
    ASSERT_TRUE(strstr(err, "6, 8, 10, 12, 14, 16, 18, 20") != NULL);
    ASSERT_EQ(chk_int("scrollback_lines", 99, err, sizeof err), 0);
    ASSERT_TRUE(strstr(err, "100") && strstr(err, "50000"));
    ASSERT_EQ(chk_int("scrollback_lines", 100, err, sizeof err), 1);
    ASSERT_EQ(chk_int("scrollback_lines", 50000, err, sizeof err), 1);
    ASSERT_EQ(chk_int("scrollback_lines", 50001, err, sizeof err), 0);
    ASSERT_EQ(chk_int("ai_tool_timeout_sec", 0, err, sizeof err), 1);
    ASSERT_EQ(chk_int("ai_tool_timeout_sec", 14, err, sizeof err), 0);
    ASSERT_EQ(chk_int("ai_tool_timeout_sec", 15, err, sizeof err), 1);
    ASSERT_EQ(chk_int("ai_tool_timeout_sec", 3601, err, sizeof err), 0);
    ASSERT_EQ(chk_int("ssh_user_idle_timeout_mins", 0, err, sizeof err), 1);
    ASSERT_EQ(chk_int("ssh_user_idle_timeout_mins", 10081, err, sizeof err), 0);
    ASSERT_EQ(chk_int("ssh_user_idle_timeout_mins", -1, err, sizeof err), 0);
    ASSERT_EQ(chk_int("voice_mic_gain_db", -13, err, sizeof err), 0);
    ASSERT_EQ(chk_int("voice_mic_gain_db", -12, err, sizeof err), 1);
    ASSERT_EQ(chk_int("voice_mic_gain_db", 31, err, sizeof err), 0);
    ASSERT_EQ(chk_int("ai_tool_auto_rounds", 20, err, sizeof err), 1);
    ASSERT_EQ(chk_int("ai_tool_auto_rounds", 21, err, sizeof err), 0);
    ASSERT_EQ(chk_int("ai_tool_auto_rounds", 0, err, sizeof err), 0);
    ASSERT_EQ(chk_int("ai_max_context_lines", 50001, err, sizeof err), 0);
    ASSERT_EQ(chk_int("voice_pause_ms", 499, err, sizeof err), 0);
    ASSERT_EQ(chk_int("debug_max_total_mb", 4, err, sizeof err), 0);
    /* a bool is 0 or 1 only */
    ASSERT_EQ(chk_int("paste_confirm", 1, err, sizeof err), 1);
    ASSERT_EQ(chk_int("paste_confirm", 2, err, sizeof err), 0);
    TEST_END();
}

int test_ais_check_enums(void)
{
    TEST_BEGIN();
    char err[256];
    size_t n = 0;
    const AiSettingEntry *all = ai_settings_entries(&n);
    AiSettingsEnv env = make_env(1);
    int enums = 0;
    for (size_t i = 0; i < n; i++) {
        const AiSettingEntry *e = &all[i];
        if (e->type != AIS_T_ENUM) continue;
        enums++;
        ASSERT_TRUE(e->n_tokens >= 2 && e->tokens && e->token_labels);
        for (int t = 0; t < e->n_tokens; t++) {
            ASSERT_EQ(ai_settings_enum_parse(e, e->tokens[t]), t);
            AiSettingValue v;
            memset(&v, 0, sizeof v);
            v.i = t;
            ASSERT_EQ(ai_settings_check(e, &v, &env, err, sizeof err), 1);
        }
        AiSettingValue bad;
        memset(&bad, 0, sizeof bad);
        bad.i = e->n_tokens;
        ASSERT_EQ(ai_settings_check(e, &bad, &env, err, sizeof err), 0);
        bad.i = -1;
        ASSERT_EQ(ai_settings_check(e, &bad, &env, err, sizeof err), 0);
        ASSERT_EQ(ai_settings_enum_parse(e, "bogus"), -1);
        ASSERT_EQ(ai_settings_enum_parse(e, NULL), -1);
    }
    ASSERT_TRUE(enums >= 10);
    /* the tokens the config files use */
    const AiSettingEntry *a = ai_settings_find("alt_screen_wheel");
    ASSERT_TRUE(a && a->n_tokens == 2 && strcmp(a->tokens[0], "nothing") == 0 &&
                strcmp(a->tokens[1], "arrows") == 0);
    ASSERT_STR_EQ(a->token_labels[0], "Do nothing");
    ASSERT_STR_EQ(a->token_labels[1], "Send arrow keys");
    const AiSettingEntry *sp = ai_settings_find("ai_search_provider");
    ASSERT_TRUE(sp && sp->n_tokens == 3);
    ASSERT_EQ(ai_settings_enum_parse(sp, "custom"), -1);
    ASSERT_EQ(ai_settings_enum_parse(sp, "none"), 0);
    ASSERT_EQ(ai_settings_enum_parse(sp, "duckduckgo-api"), 1);
    ASSERT_EQ(ai_settings_enum_parse(sp, "duckduckgo-html"), 2);
    /* a stored "custom" reads as no token, with the string kept */
    Settings s;
    config_default_settings(&s);
    snprintf(s.ai_search_provider, sizeof s.ai_search_provider, "custom");
    AiSettingValue cv;
    ai_settings_get(sp, &s, &cv);
    ASSERT_EQ(cv.i, -1);
    ASSERT_STR_EQ(cv.s, "custom");
    /* themes by exact name */
    ASSERT_EQ(chk_str("colour_scheme", "light", &env, err, sizeof err), 0);
    ASSERT_EQ(chk_str("colour_scheme", "onyx light", &env, err, sizeof err), 0);
    ASSERT_EQ(chk_str("colour_scheme", "Onyx Light", &env, err, sizeof err), 1);
    for (int t = 0; t < NUM_UI_THEMES; t++)
        ASSERT_EQ(chk_str("colour_scheme", ui_theme_name(t), &env, err, sizeof err), 1);
    ASSERT_TRUE(strstr(err, "") != NULL);
    ASSERT_EQ(chk_str("colour_scheme", "light", &env, err, sizeof err), 0);
    ASSERT_TRUE(strstr(err, "Onyx Light") != NULL);
    /* AI speech needs a set-up provider */
    const AiSettingEntry *se = ai_settings_find("voice_speech_engine");
    ASSERT_NOT_NULL(se);
    AiSettingValue ai;
    memset(&ai, 0, sizeof ai);
    ai.i = ai_settings_enum_parse(se, "ai");
    ASSERT_EQ(ai.i, 1);
    AiSettingsEnv no = make_env(0);
    ASSERT_EQ(ai_settings_check(se, &ai, &no, err, sizeof err), 0);
    ASSERT_TRUE(strstr(err, "AI speech is not set up") != NULL);
    ASSERT_EQ(ai_settings_check(se, &ai, &env, err, sizeof err), 1);
    ai.i = 0;
    ASSERT_EQ(ai_settings_check(se, &ai, &no, err, sizeof err), 1);
    TEST_END();
}

int test_ais_check_env(void)
{
    TEST_BEGIN();
    char err[256];
    AiSettingsEnv env = make_env(0);
    g_font_ok = 1;
    ASSERT_EQ(chk_str("font", "Consolas", &env, err, sizeof err), 1);
    ASSERT_EQ(chk_str("font", "consolas", &env, err, sizeof err), 1);
    ASSERT_EQ(chk_str("ai_font", "Hack", &env, err, sizeof err), 1);
    ASSERT_EQ(chk_str("font", "Comic Sans", &env, err, sizeof err), 0);
    ASSERT_TRUE(strstr(err, "Consolas") != NULL);
    ASSERT_EQ(chk_str("font", "", &env, err, sizeof err), 0);
    g_font_ok = 0;
    ASSERT_EQ(chk_str("font", "Consolas", &env, err, sizeof err), 0);
    ASSERT_TRUE(strstr(err, "not installed") != NULL);
    g_font_ok = 1;
    ASSERT_EQ(chk_str("font", "Consolas", NULL, err, sizeof err), 0);
    ASSERT_EQ(chk_str("auto_connect_session", "prod", &env, err, sizeof err), 1);
    ASSERT_EQ(chk_str("auto_connect_session", "nope", &env, err, sizeof err), 0);
    env.profile_exists = env_profile_none;
    ASSERT_EQ(chk_str("auto_connect_session", "prod", &env, err, sizeof err), 0);
    ASSERT_EQ(chk_str("auto_connect_session", "", &env, err, sizeof err), 0);
    ASSERT_EQ(chk_str("auto_connect_session", "prod", NULL, err, sizeof err), 0);
    /* a font set is stored with the list's spelling */
    Settings s;
    config_default_settings(&s);
    AiSettingValue v;
    memset(&v, 0, sizeof v);
    snprintf(v.s, sizeof v.s, "jetbrains mono");
    ai_settings_set(ai_settings_find("font"), &s, &v);
    ASSERT_STR_EQ(s.font, "JetBrains Mono");
    /* policy and levels */
    const AiSettingEntry *pol = ai_settings_find("session_approval");
    AiSettingValue pv;
    memset(&pv, 0, sizeof pv);
    ASSERT_EQ(ai_settings_check(pol, &pv, &env, err, sizeof err), 0);   /* nothing given */
    pv.has_level = 1;
    pv.p.allowed = 4;
    ASSERT_EQ(ai_settings_check(pol, &pv, &env, err, sizeof err), 0);
    pv.p.allowed = CMD_CRITICAL;
    ASSERT_EQ(ai_settings_check(pol, &pv, &env, err, sizeof err), 1);
    pv.p.allowed = POLICY_NONE;
    ASSERT_EQ(ai_settings_check(pol, &pv, &env, err, sizeof err), 0);
    AiSettingValue auto_only;
    memset(&auto_only, 0, sizeof auto_only);
    auto_only.has_auto = 1;
    ASSERT_EQ(ai_settings_check(pol, &auto_only, &env, err, sizeof err), 1);
    const AiSettingEntry *lv = ai_settings_find("debug_levels");
    AiSettingValue lvv;
    memset(&lvv, 0, sizeof lvv);
    ASSERT_EQ(ai_settings_check(lv, &lvv, &env, err, sizeof err), 0);
    lvv.levels_mask = 1u << DLOG_AI;
    lvv.levels[DLOG_AI] = (unsigned char)DLOG_LVL_TRACE;
    ASSERT_EQ(ai_settings_check(lv, &lvv, &env, err, sizeof err), 1);
    lvv.levels[DLOG_AI] = (unsigned char)DLOG_LVL_COUNT;
    ASSERT_EQ(ai_settings_check(lv, &lvv, &env, err, sizeof err), 0);
    lvv.levels[DLOG_AI] = (unsigned char)DLOG_LVL_INFO;
    lvv.levels_mask |= 1u << DLOG_CAT_COUNT;
    ASSERT_EQ(ai_settings_check(lv, &lvv, &env, err, sizeof err), 0);
    TEST_END();
}

int test_ais_log_format(void)
{
    TEST_BEGIN();
    ASSERT_TRUE(ai_settings_log_format_ok("%Y-%m-%d_%H%M%S"));
    ASSERT_TRUE(ai_settings_log_format_ok("session log %Y.%m.%d"));
    ASSERT_FALSE(ai_settings_log_format_ok("a\\b"));
    ASSERT_FALSE(ai_settings_log_format_ok("a/b"));
    ASSERT_FALSE(ai_settings_log_format_ok("a:b"));
    ASSERT_FALSE(ai_settings_log_format_ok("a..b"));
    ASSERT_FALSE(ai_settings_log_format_ok(".."));
    ASSERT_FALSE(ai_settings_log_format_ok(""));
    ASSERT_FALSE(ai_settings_log_format_ok(NULL));
    ASSERT_FALSE(ai_settings_log_format_ok("a\"b"));
    ASSERT_FALSE(ai_settings_log_format_ok("a\x01" "b"));
    char b63[64], b64[65];
    memset(b63, 'a', 63); b63[63] = '\0';
    memset(b64, 'a', 64); b64[64] = '\0';
    ASSERT_TRUE(ai_settings_log_format_ok(b63));
    ASSERT_FALSE(ai_settings_log_format_ok(b64));
    /* the logger's own validator is the other half of the check */
    ASSERT_FALSE(ai_settings_log_format_ok("%D"));
    ASSERT_FALSE(ai_settings_log_format_ok("%c"));
    ASSERT_FALSE(ai_settings_log_format_ok("%-d"));
    ASSERT_FALSE(ai_settings_log_format_ok("abc%"));
    ASSERT_FALSE(ai_settings_log_format_ok("%Y%"));
    ASSERT_TRUE(ai_settings_log_format_ok("100%%"));
    char err[256];
    AiSettingsEnv env = make_env(0);
    ASSERT_EQ(chk_str("log_format", "%Y-%m-%d", &env, err, sizeof err), 1);
    ASSERT_EQ(chk_str("log_format", "%D", &env, err, sizeof err), 0);
    ASSERT_EQ(chk_str("log_format", "../x", &env, err, sizeof err), 0);
    TEST_END();
}

int test_ais_model_name(void)
{
    TEST_BEGIN();
    const char *provs[] = { "deepseek", "openai", "anthropic", "moonshot", "gemini" };
    for (size_t p = 0; p < sizeof provs / sizeof provs[0]; p++) {
        const char *const *list = ai_provider_models(provs[p]);
        ASSERT_NOT_NULL(list);
        for (size_t i = 0; list && list[i]; i++) {
            if (!ai_settings_model_name_ok(list[i])) printf("  model refused: %s\n", list[i]);
            ASSERT_TRUE(ai_settings_model_name_ok(list[i]));
            ASSERT_EQ(ai_settings_model_known(provs[p], list[i]), 1);
        }
    }
    ASSERT_TRUE(ai_settings_model_name_ok("llama3:8b"));
    ASSERT_TRUE(ai_settings_model_name_ok("org/model"));
    ASSERT_TRUE(ai_settings_model_name_ok("name@v1"));
    ASSERT_FALSE(ai_settings_model_name_ok(""));
    ASSERT_FALSE(ai_settings_model_name_ok(NULL));
    char b64[65], b63[64];
    memset(b64, 'a', 64); b64[64] = '\0';
    memset(b63, 'a', 63); b63[63] = '\0';
    ASSERT_FALSE(ai_settings_model_name_ok(b64));
    ASSERT_TRUE(ai_settings_model_name_ok(b63));
    ASSERT_FALSE(ai_settings_model_name_ok("-x"));
    ASSERT_FALSE(ai_settings_model_name_ok("/x"));
    ASSERT_FALSE(ai_settings_model_name_ok(".x"));
    ASSERT_FALSE(ai_settings_model_name_ok("a..b"));
    ASSERT_FALSE(ai_settings_model_name_ok("a b"));
    ASSERT_FALSE(ai_settings_model_name_ok("a\"b"));
    ASSERT_FALSE(ai_settings_model_name_ok("a\\b"));
    ASSERT_FALSE(ai_settings_model_name_ok("a?b"));
    ASSERT_FALSE(ai_settings_model_name_ok("a#b"));
    ASSERT_FALSE(ai_settings_model_name_ok("a\x01" "b"));
    const char *const *oai = ai_provider_models("openai");
    ASSERT_EQ(ai_settings_model_known("openai", oai[0]), 1);
    ASSERT_EQ(ai_settings_model_known("openai", "gpt-unknown-9"), 0);
    ASSERT_EQ(ai_settings_model_known("custom", "x"), -1);
    ASSERT_EQ(ai_settings_model_known(NULL, "x"), -1);
    char err[256];
    AiSettingsEnv env = make_env(0);
    ASSERT_EQ(chk_str("ai_custom_model", "llama3:8b", &env, err, sizeof err), 1);
    ASSERT_EQ(chk_str("ai_custom_model", "a b", &env, err, sizeof err), 0);
    TEST_END();
}

int test_ais_value_text_unknown_level(void)
{
    TEST_BEGIN();
    char t[160];
    AiSettingValue lv;
    memset(&lv, 0, sizeof lv);
    lv.levels[DLOG_AI] = 200;   /* out of range: dlog_level_name() returns NULL */
    lv.levels[DLOG_SSH] = (unsigned char)DLOG_LVL_INFO;
    lv.levels_mask = (1u << DLOG_AI) | (1u << DLOG_SSH);
    ASSERT_TRUE(ai_settings_value_text(ai_settings_find("debug_levels"), &lv, t, sizeof t) > 0);
    ASSERT_STR_EQ(t, "ai: ?, ssh: info");
    TEST_END();
}

int test_ais_refusal_echo_is_plain(void)
{
    TEST_BEGIN();
    char err[256];
    AiSettingsEnv env = make_env(0);
    /* a newline and a quote in a model-supplied name */
    ASSERT_EQ(chk_str("auto_connect_session", "ab\ncd\"ef\\gh\xc3\xa9", &env, err, sizeof err), 0);
    ASSERT_TRUE(strchr(err, '\n') == NULL);
    ASSERT_TRUE(strstr(err, "named \"ab?cd?ef?gh??\"") != NULL);
    for (const char *p = err; *p; p++) ASSERT_TRUE((unsigned char)*p >= 0x20 && (unsigned char)*p < 0x7F);
    /* capped at 40 characters */
    char longname[121];
    memset(longname, 'x', 120);
    longname[120] = '\0';
    ASSERT_EQ(chk_str("auto_connect_session", longname, &env, err, sizeof err), 0);
    char forty[41], fortyone[42];
    memset(forty, 'x', 40); forty[40] = '\0';
    memset(fortyone, 'x', 41); fortyone[41] = '\0';
    ASSERT_TRUE(strstr(err, forty) != NULL);
    ASSERT_TRUE(strstr(err, fortyone) == NULL);
    /* the helper itself */
    char out[64];
    ai_settings_echo("a\tb", out, sizeof out);
    ASSERT_STR_EQ(out, "a?b");
    ai_settings_echo(NULL, out, sizeof out);
    ASSERT_STR_EQ(out, "");
    ai_settings_echo(longname, out, 10);
    ASSERT_EQ((int)strlen(out), 9);
    TEST_END();
}

int test_app_font_faces(void)
{
    TEST_BEGIN();
    int n = 0;
    const char *const *f = app_font_faces(&n);
    ASSERT_EQ(n, 11);
    ASSERT_NOT_NULL(f);
    for (int i = 0; f && i < n; i++) ASSERT_TRUE(f[i] && f[i][0]);
    ASSERT_TRUE(app_font_face_known("Consolas"));
    ASSERT_TRUE(app_font_face_known("consolas"));
    ASSERT_TRUE(app_font_face_known("JetBrains Mono"));
    ASSERT_FALSE(app_font_face_known("Comic Sans"));
    ASSERT_FALSE(app_font_face_known("Consolas "));
    ASSERT_FALSE(app_font_face_known(""));
    ASSERT_FALSE(app_font_face_known(NULL));
    ASSERT_NOT_NULL(app_font_faces(NULL));
    TEST_END();
}
