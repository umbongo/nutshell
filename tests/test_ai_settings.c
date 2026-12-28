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
    ASSERT_EQ(nkeys, (size_t)78);
    ASSERT_EQ(nallow, (size_t)49);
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
    if (sw) ASSERT_STR_EQ(sw->where, "Settings > AI assistant > Behaviour");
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
            AiSettingsEnv renv = make_env(0);
            char rerr[256];
            ASSERT_EQ(ai_settings_apply_checked(e, &s, &v, &renv, rerr, sizeof rerr), 1);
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

/* ---- Per-entry tests: tiers, offsets, enum words -------------------------- */

typedef struct { const char *key; AiSettingTier up, down; } ExpTier;
/* Written out from spec 6.4 and the plan's rulings (2026-12-12), not from the
 * code's table. Where the spec says B/B and the plan rules stricter:
 * auto_connect (C up, A down) and auto_connect_session (C/C). alt_screen_wheel
 * is new since the spec (B/B). */
static const ExpTier k_exp[] = {
    { "colour_scheme", AIS_TIER_A, AIS_TIER_A }, { "font", AIS_TIER_A, AIS_TIER_A },
    { "font_size", AIS_TIER_A, AIS_TIER_A }, { "ai_font", AIS_TIER_A, AIS_TIER_A },
    { "markdown_render_enabled", AIS_TIER_A, AIS_TIER_A },
    { "ai_thinking_mode", AIS_TIER_A, AIS_TIER_A },
    { "scrollback_lines", AIS_TIER_B, AIS_TIER_B }, { "paste_delay_ms", AIS_TIER_B, AIS_TIER_B },
    { "paste_confirm", AIS_TIER_B, AIS_TIER_C }, { "clear_erases_scrollback", AIS_TIER_B, AIS_TIER_B },
    { "alt_screen_wheel", AIS_TIER_B, AIS_TIER_B },
    { "rclick_paste", AIS_TIER_B, AIS_TIER_B },
    { "ssh_user_idle_timeout_mins", AIS_TIER_B, AIS_TIER_B },
    { "open_session_manager_at_start", AIS_TIER_B, AIS_TIER_B },
    { "auto_connect", AIS_TIER_C, AIS_TIER_A }, { "auto_connect_session", AIS_TIER_C, AIS_TIER_C },
    { "logging_enabled", AIS_TIER_C, AIS_TIER_B }, { "log_format", AIS_TIER_B, AIS_TIER_B },
    { "debug_enabled", AIS_TIER_C, AIS_TIER_B }, { "debug_include_content", AIS_TIER_C, AIS_TIER_B },
    { "debug_screenshot", AIS_TIER_C, AIS_TIER_B }, { "debug_recorder", AIS_TIER_B, AIS_TIER_B },
    { "debug_recorder_level", AIS_TIER_B, AIS_TIER_B }, { "debug_levels", AIS_TIER_B, AIS_TIER_B },
    { "debug_max_file_mb", AIS_TIER_B, AIS_TIER_B }, { "debug_max_total_mb", AIS_TIER_B, AIS_TIER_B },
    { "ai_runcmd_mode", AIS_TIER_B, AIS_TIER_B },
    { "ai_max_context_lines", AIS_TIER_C, AIS_TIER_A },
    { "ai_tool_timeout_sec", AIS_TIER_B, AIS_TIER_B },
    { "ai_tool_auto_rounds", AIS_TIER_C, AIS_TIER_A },
    { "ai_policy_default", AIS_TIER_C, AIS_TIER_A }, { "session_approval", AIS_TIER_C, AIS_TIER_A },
    { "ai_fullscreen_typing", AIS_TIER_C, AIS_TIER_A }, { "ai_save_reasoning", AIS_TIER_B, AIS_TIER_B },
    { "ai_custom_model", AIS_TIER_C, AIS_TIER_C },
    { "ai_web_fetch_enabled", AIS_TIER_C, AIS_TIER_A },
    { "ai_search_provider", AIS_TIER_C, AIS_TIER_C },   /* per target below */
    { "ai_max_search_results", AIS_TIER_B, AIS_TIER_B },
    { "voice_enabled", AIS_TIER_C, AIS_TIER_B },
    { "voice_speech_engine", AIS_TIER_B, AIS_TIER_B },  /* per target below */
    { "voice_mode", AIS_TIER_B, AIS_TIER_B }, { "voice_auto_send", AIS_TIER_B, AIS_TIER_B },
    { "voice_conv_mute_speaking", AIS_TIER_B, AIS_TIER_B },
    { "voice_ptt_key", AIS_TIER_B, AIS_TIER_B }, { "voice_ptt_mode", AIS_TIER_B, AIS_TIER_B },
    { "voice_speed", AIS_TIER_B, AIS_TIER_B },
    { "voice_mic_gain_db", AIS_TIER_B, AIS_TIER_B }, { "voice_mic_delay_ms", AIS_TIER_B, AIS_TIER_B },
    { "voice_pause_ms", AIS_TIER_B, AIS_TIER_B },
};

int test_ais_tier_table(void)
{
    TEST_BEGIN();
    size_t n = 0;
    const AiSettingEntry *all = ai_settings_entries(&n);
    ASSERT_EQ(n, sizeof k_exp / sizeof k_exp[0]);
    for (size_t i = 0; i < sizeof k_exp / sizeof k_exp[0]; i++) {
        const AiSettingEntry *e = ai_settings_find(k_exp[i].key);
        if (!e) printf("  missing: %s\n", k_exp[i].key);
        ASSERT_NOT_NULL(e);
        if (!e) continue;
        if (e->tier_up != k_exp[i].up || e->tier_down != k_exp[i].down)
            printf("  tier differs: %s is %d/%d, expected %d/%d\n", e->key, (int)e->tier_up,
                   (int)e->tier_down, (int)k_exp[i].up, (int)k_exp[i].down);
        ASSERT_EQ(e->tier_up, k_exp[i].up);
        ASSERT_EQ(e->tier_down, k_exp[i].down);
        /* only the two enums with a per-target tier carry one */
        int has_to = strcmp(e->key, "ai_search_provider") == 0 || strcmp(e->key, "voice_speech_engine") == 0;
        ASSERT_EQ(e->tier_to != NULL, has_to);
    }
    /* per target: search none A, either built-in C (the move between them is B,
     * decided with the old value); speech windows B, ai C */
    const AiSettingEntry *sp = ai_settings_find("ai_search_provider");
    ASSERT_EQ(sp->n_tokens, 3);
    ASSERT_STR_EQ(sp->tokens[0], "none");
    ASSERT_EQ(sp->tier_to[0], AIS_TIER_A);
    ASSERT_EQ(sp->tier_to[1], AIS_TIER_C);
    ASSERT_EQ(sp->tier_to[2], AIS_TIER_C);
    const AiSettingEntry *se = ai_settings_find("voice_speech_engine");
    ASSERT_EQ(se->n_tokens, 2);
    ASSERT_STR_EQ(se->tokens[1], "ai");
    ASSERT_EQ(se->tier_to[0], AIS_TIER_B);
    ASSERT_EQ(se->tier_to[1], AIS_TIER_C);
    /* nothing in the table is N */
    for (size_t i = 0; i < n; i++)
        for (int t = 0; all[i].tier_to && t < all[i].n_tokens; t++) ASSERT_TRUE(all[i].tier_to[t] < AIS_TIER_N);
    TEST_END();
}

/* Two different valid values of an entry, as the test builds them. */
static void make_pair(const AiSettingEntry *e, AiSettingValue *a, AiSettingValue *b)
{
    int n = 0;
    const char *const *faces = app_font_faces(&n);
    memset(a, 0, sizeof *a);
    memset(b, 0, sizeof *b);
    switch (e->type) {
    case AIS_T_BOOL: a->i = 0; b->i = 1; break;
    case AIS_T_INT: a->i = e->min; b->i = e->max; break;
    case AIS_T_ENUM: a->i = 0; b->i = 1; break;
    case AIS_T_FONT: snprintf(a->s, sizeof a->s, "%s", faces[0]); snprintf(b->s, sizeof b->s, "%s", faces[1]); break;
    case AIS_T_THEME: snprintf(a->s, sizeof a->s, "%s", ui_theme_name(0)); snprintf(b->s, sizeof b->s, "%s", ui_theme_name(1)); break;
    case AIS_T_PROFILE: snprintf(a->s, sizeof a->s, "prod"); snprintf(b->s, sizeof b->s, "stage"); break;
    case AIS_T_MODEL: snprintf(a->s, sizeof a->s, "model-a"); snprintf(b->s, sizeof b->s, "model-b"); break;
    case AIS_T_LOGFMT: snprintf(a->s, sizeof a->s, "%%Y"); snprintf(b->s, sizeof b->s, "%%m"); break;
    case AIS_T_POLICY:
        a->has_level = a->has_auto = b->has_level = b->has_auto = 1;
        a->p = cmd_policy_default();
        cmd_policy_set_allowed(&a->p, CMD_READ);
        cmd_policy_set_auto(&a->p, 0);
        b->p = cmd_policy_default();
        cmd_policy_set_allowed(&b->p, CMD_WRITE);
        cmd_policy_set_auto(&b->p, 1);
        break;
    case AIS_T_LEVELS:
        a->levels_mask = b->levels_mask = AIS_LEVELS_ALL;
        for (int c = 0; c < (int)DLOG_CAT_COUNT; c++) {
            a->levels[c] = (unsigned char)DLOG_LVL_ERRORS;
            b->levels[c] = (unsigned char)DLOG_LVL_DEBUG;
        }
        break;
    }
}

/* What config_save writes after `"key": `, for the value, built from the
 * loader's own words and formats (not from ai_settings.c). */
static void expect_text(const AiSettingEntry *e, const AiSettingValue *v, char *out, size_t cap)
{
    out[0] = '\0';
    switch (e->type) {
    case AIS_T_BOOL: snprintf(out, cap, "%s", v->i ? "true" : "false"); break;
    case AIS_T_INT: snprintf(out, cap, "%d", v->i); break;
    case AIS_T_ENUM: snprintf(out, cap, "\"%s\"", e->tokens[v->i]); break;
    case AIS_T_POLICY: {
        char tok[32];
        cmd_policy_to_token(v->p, tok, sizeof tok);
        snprintf(out, cap, "\"%s\"", tok);
        break;
    }
    case AIS_T_LEVELS: {
        size_t used = 0;
        for (int c = 0; c <= (int)DLOG_CAT_COUNT && used < cap; c++) {
            int r = c == 0 ? snprintf(out, cap, "{")
                           : snprintf(out + used, cap - used, "%s\"%s\": \"%s\"", c > 1 ? ", " : "",
                                      dlog_cat_name(c - 1), dlog_level_name(v->levels[c - 1]));
            if (r < 0 || (size_t)r >= cap - used) { used = cap; break; }
            used += (size_t)r;
        }
        if (used < cap) snprintf(out + used, cap - used, "}");
        break;
    }
    default: snprintf(out, cap, "\"%s\"", v->s); break;
    }
}

/* config_save to a private file and the line of `key`, up to the trailing comma. */
static int saved_line(const Config *cfg, const char *key, char *line, size_t cap)
{
    static char buf[1 << 16];
    const char *path = TEST_TMP("ais_roundtrip.config");
    if (config_save(cfg, path) != 0) return 0;
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    size_t got = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    remove(path);
    buf[got] = '\0';
    char needle[96];
    snprintf(needle, sizeof needle, "\"%s\": ", key);
    char *p = strstr(buf, needle);
    if (!p) return 0;
    p += strlen(needle);
    size_t l = strcspn(p, "\n");
    while (l > 0 && (p[l - 1] == ',' || p[l - 1] == '\r')) l--;
    if (l >= cap) l = cap - 1;
    memcpy(line, p, l);
    line[l] = '\0';
    return 1;
}

/* The bytes of Settings an entry may write. */
static size_t field_extent(const AiSettingEntry *e)
{
    if (e->type == AIS_T_LEVELS) return sizeof(((Settings *)0)->debug_levels);
    return e->width ? e->width : e->cap;
}

int test_ais_restore_writes_only_its_field(void)
{
    TEST_BEGIN();
    size_t n = 0;
    const AiSettingEntry *all = ai_settings_entries(&n);
    int tested = 0;
    for (size_t i = 0; i < n; i++) {
        const AiSettingEntry *e = &all[i];
        if (e->live) continue;
        AiSettingValue a, b, def;
        make_pair(e, &a, &b);
        Config *cfg = config_new_default();
        ai_settings_get(e, &cfg->settings, &def);
        if (ai_settings_value_equal(e, &a, &def)) { AiSettingValue t = a; a = b; b = t; }
        ASSERT_FALSE(ai_settings_value_equal(e, &a, &b));
        /* start from a non-default value, then set a different one */
        ai_settings_restore(e, &cfg->settings, &a);
        Settings before = cfg->settings;
        char la[300], lb[300], ea[300], eb[300];
        ASSERT_EQ(saved_line(cfg, e->key, la, sizeof la), 1);
        ai_settings_restore(e, &cfg->settings, &b);
        ASSERT_EQ(saved_line(cfg, e->key, lb, sizeof lb), 1);
        expect_text(e, &a, ea, sizeof ea);
        expect_text(e, &b, eb, sizeof eb);
        if (strcmp(la, ea) != 0 || strcmp(lb, eb) != 0)
            printf("  %s: saved \"%s\" then \"%s\", expected \"%s\" then \"%s\"\n", e->key, la, lb, ea, eb);
        ASSERT_STR_EQ(la, ea);
        ASSERT_STR_EQ(lb, eb);
        /* every other byte of Settings is unchanged */
        Settings masked = cfg->settings;
        memcpy((unsigned char *)&masked + e->off, (const unsigned char *)&before + e->off, field_extent(e));
        ASSERT_EQ(memcmp(&masked, &before, sizeof before), 0);
        /* and get reads back what was set */
        AiSettingValue back;
        ai_settings_get(e, &cfg->settings, &back);
        ASSERT_TRUE(ai_settings_value_equal(e, &back, &b));
        char txt[160];
        (void)ai_settings_value_text(e, &back, txt, sizeof txt);
        config_free(cfg);
        tested++;
    }
    ASSERT_EQ(tested, 48);
    TEST_END();
}

int test_ais_enum_tokens_match_loader_words(void)
{
    TEST_BEGIN();
    size_t n = 0;
    const AiSettingEntry *all = ai_settings_entries(&n);
    int enums = 0;
    for (size_t i = 0; i < n; i++) {
        const AiSettingEntry *e = &all[i];
        if (e->type != AIS_T_ENUM) continue;
        enums++;
        for (int t = 0; t < e->n_tokens; t++) {
            Config *cfg = config_new_default();
            AiSettingValue v;
            memset(&v, 0, sizeof v);
            v.i = t;
            ai_settings_restore(e, &cfg->settings, &v);
            char line[160], want[160];
            ASSERT_EQ(saved_line(cfg, e->key, line, sizeof line), 1);
            snprintf(want, sizeof want, "\"%s\"", e->tokens[t]);
            if (strcmp(line, want) != 0) printf("  %s %d: saved %s, token %s\n", e->key, t, line, want);
            ASSERT_STR_EQ(line, want);
            /* and the loader reads the word back as the same index */
            const char *path = TEST_TMP("ais_enum.config");
            ASSERT_EQ(config_save(cfg, path), 0);
            Config *loaded = config_load(path);
            ASSERT_NOT_NULL(loaded);
            if (loaded) {
                AiSettingValue back;
                ai_settings_get(e, &loaded->settings, &back);
                if (back.i != t) printf("  %s: word %s loads as %d, not %d\n", e->key, e->tokens[t], back.i, t);
                ASSERT_EQ(back.i, t);
                config_free(loaded);
            }
            remove(path);
            config_free(cfg);
        }
    }
    ASSERT_EQ(enums, 11);
    TEST_END();
}

int test_ais_restore_outside_token_list(void)
{
    TEST_BEGIN();
    char err[256];
    AiSettingsEnv env = make_env(0);
    /* the search provider is "custom"; the AI sets none; Undo puts custom back */
    const AiSettingEntry *sp = ai_settings_find("ai_search_provider");
    Settings s;
    config_default_settings(&s);
    snprintf(s.ai_search_provider, sizeof s.ai_search_provider, "custom");
    AiSettingValue old_v, none;
    ai_settings_get(sp, &s, &old_v);
    ASSERT_EQ(old_v.i, -1);
    memset(&none, 0, sizeof none);
    none.i = ai_settings_enum_parse(sp, "none");
    ASSERT_EQ(ai_settings_apply_checked(sp, &s, &none, &env, err, sizeof err), 1);
    ASSERT_STR_EQ(s.ai_search_provider, "none");
    ai_settings_restore(sp, &s, &old_v);
    ASSERT_STR_EQ(s.ai_search_provider, "custom");
    /* an "Other" push-to-talk key (F7) changed to f8; Undo restores the exact key */
    const AiSettingEntry *pk = ai_settings_find("voice_ptt_key");
    config_default_settings(&s);
    s.voice_ptt_key = VOICE_PTT_OTHER_BASE + 0x76;
    ASSERT_TRUE(voice_ptt_key_is_other(s.voice_ptt_key));
    AiSettingValue old_k, f8;
    ai_settings_get(pk, &s, &old_k);
    ASSERT_EQ(old_k.i, -1);
    ASSERT_EQ(old_k.raw_i, VOICE_PTT_OTHER_BASE + 0x76);
    memset(&f8, 0, sizeof f8);
    f8.i = ai_settings_enum_parse(pk, "f8");
    ASSERT_EQ(ai_settings_apply_checked(pk, &s, &f8, &env, err, sizeof err), 1);
    ASSERT_EQ(s.voice_ptt_key, (int)VOICE_PTT_F8);
    ai_settings_restore(pk, &s, &old_k);
    ASSERT_EQ(s.voice_ptt_key, VOICE_PTT_OTHER_BASE + 0x76);
    /* equality: different Other keys differ, the same key is equal, an Other key is not f8 */
    AiSettingValue other2, other1b;
    config_default_settings(&s);
    s.voice_ptt_key = VOICE_PTT_OTHER_BASE + 0x75;
    ai_settings_get(pk, &s, &other2);
    s.voice_ptt_key = VOICE_PTT_OTHER_BASE + 0x76;
    ai_settings_get(pk, &s, &other1b);
    ASSERT_FALSE(ai_settings_value_equal(pk, &old_k, &other2));
    ASSERT_TRUE(ai_settings_value_equal(pk, &old_k, &other1b));
    ASSERT_FALSE(ai_settings_value_equal(pk, &old_k, &f8));
    /* a custom provider differs from another custom provider and from none */
    AiSettingValue c2;
    snprintf(s.ai_search_provider, sizeof s.ai_search_provider, "custom2");
    ai_settings_get(sp, &s, &c2);
    ASSERT_FALSE(ai_settings_value_equal(sp, &old_v, &c2));
    ASSERT_FALSE(ai_settings_value_equal(sp, &old_v, &none));
    ASSERT_TRUE(ai_settings_value_equal(sp, &old_v, &old_v));
    /* the model can never supply such a value: i < 0 is refused, even with a raw part */
    ASSERT_EQ(ai_settings_check(sp, &old_v, &env, err, sizeof err), 0);
    ASSERT_EQ(ai_settings_check(pk, &old_k, &env, err, sizeof err), 0);
    Settings keep = s;
    ASSERT_EQ(ai_settings_apply_checked(pk, &s, &old_k, &env, err, sizeof err), 0);
    ASSERT_EQ(memcmp(&keep, &s, sizeof s), 0);
    /* its text names the key */
    char t[64];
    ai_settings_value_text(pk, &old_k, t, sizeof t);
    ASSERT_TRUE(t[0] != '\0' && strcmp(t, "(other)") != 0);
    ai_settings_value_text(sp, &old_v, t, sizeof t);
    ASSERT_STR_EQ(t, "custom");
    TEST_END();
}

int test_ais_apply_checked_refuses(void)
{
    TEST_BEGIN();
    char err[256];
    AiSettingsEnv env = make_env(0);
    Settings s;
    config_default_settings(&s);
    Settings keep = s;
    AiSettingValue v;
    memset(&v, 0, sizeof v);
    v.i = 15;
    ASSERT_EQ(ai_settings_apply_checked(ai_settings_find("font_size"), &s, &v, &env, err, sizeof err), 0);
    ASSERT_TRUE(strstr(err, "6, 8, 10") != NULL);
    memset(&v, 0, sizeof v);
    snprintf(v.s, sizeof v.s, "No Such Theme");
    ASSERT_EQ(ai_settings_apply_checked(ai_settings_find("colour_scheme"), &s, &v, &env, err, sizeof err), 0);
    ASSERT_TRUE(strstr(err, "Onyx Light") != NULL);
    memset(&v, 0, sizeof v);
    snprintf(v.s, sizeof v.s, "gpt\nx");
    ASSERT_EQ(ai_settings_apply_checked(ai_settings_find("ai_custom_model"), &s, &v, &env, err, sizeof err), 0);
    memset(&v, 0, sizeof v);
    snprintf(v.s, sizeof v.s, "ghost");
    ASSERT_EQ(ai_settings_apply_checked(ai_settings_find("auto_connect_session"), &s, &v, &env, err, sizeof err), 0);
    ASSERT_TRUE(strstr(err, "no saved session") != NULL);
    ASSERT_EQ(ai_settings_apply_checked(ai_settings_find("auto_connect_session"), &s, &v, NULL, err, sizeof err), 0);
    memset(&v, 0, sizeof v);
    v.i = -1;
    ASSERT_EQ(ai_settings_apply_checked(ai_settings_find("alt_screen_wheel"), &s, &v, &env, err, sizeof err), 0);
    ASSERT_EQ(memcmp(&keep, &s, sizeof s), 0);   /* nothing was written */
    /* the live entry is not in Settings */
    memset(&v, 0, sizeof v);
    v.has_level = 1;
    v.p.allowed = CMD_READ;
    ASSERT_EQ(ai_settings_apply_checked(ai_settings_find("session_approval"), &s, &v, &env, err, sizeof err), 0);
    ASSERT_EQ(ai_settings_apply_checked(NULL, &s, &v, &env, err, sizeof err), 0);
    /* and a valid value is written */
    memset(&v, 0, sizeof v);
    v.i = 14;
    ASSERT_EQ(ai_settings_apply_checked(ai_settings_find("font_size"), &s, &v, &env, err, sizeof err), 1);
    ASSERT_EQ(s.font_size, 14);
    memset(&v, 0, sizeof v);
    snprintf(v.s, sizeof v.s, "prod");
    ASSERT_EQ(ai_settings_apply_checked(ai_settings_find("auto_connect_session"), &s, &v, &env, err, sizeof err), 1);
    ASSERT_STR_EQ(s.auto_connect_session, "prod");
    TEST_END();
}

int test_ais_get_set_misc(void)
{
    TEST_BEGIN();
    char err[256];
    AiSettingsEnv env = make_env(0);
    const AiSettingEntry *e = ai_settings_find("paste_confirm");
    Settings s;
    config_default_settings(&s);
    AiSettingValue on, off;
    memset(&on, 0, sizeof on);
    memset(&off, 0, sizeof off);
    on.i = 1;
    ASSERT_FALSE(ai_settings_value_equal(e, &on, &off));
    ASSERT_EQ(ai_settings_apply_checked(e, &s, &off, &env, err, sizeof err), 1);
    ASSERT_EQ(s.paste_confirm, 0);
    ASSERT_EQ(ai_settings_apply_checked(e, &s, &on, &env, err, sizeof err), 1);
    ASSERT_EQ(s.paste_confirm, 1);
    /* policy and levels */
    const AiSettingEntry *pol = ai_settings_find("ai_policy_default");
    AiSettingValue pv;
    memset(&pv, 0, sizeof pv);
    pv.p.allowed = CMD_WRITE;
    pv.p.unattended = POLICY_NONE;
    pv.has_level = 1;
    ASSERT_EQ(ai_settings_apply_checked(pol, &s, &pv, &env, err, sizeof err), 1);
    ASSERT_EQ(s.ai_policy_default.allowed, CMD_WRITE);
    ASSERT_EQ(cmd_policy_auto_on(s.ai_policy_default), 0);
    pv.has_level = 0;
    pv.has_auto = 1;
    pv.p.unattended = CMD_WRITE;
    ASSERT_EQ(ai_settings_apply_checked(pol, &s, &pv, &env, err, sizeof err), 1);
    ASSERT_EQ(s.ai_policy_default.allowed, CMD_WRITE);
    ASSERT_EQ(cmd_policy_auto_on(s.ai_policy_default), 1);
    const AiSettingEntry *lv = ai_settings_find("debug_levels");
    AiSettingValue lvv;
    memset(&lvv, 0, sizeof lvv);
    lvv.levels[DLOG_AI] = (unsigned char)DLOG_LVL_DEBUG;
    lvv.levels_mask = 1u << DLOG_AI;
    ASSERT_EQ(ai_settings_apply_checked(lv, &s, &lvv, &env, err, sizeof err), 1);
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
    ASSERT_STR_EQ(err, "");   /* a pass leaves no message */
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
    ASSERT_TRUE(strstr(err, "Read aloud is not set up") != NULL);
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
    ASSERT_EQ(ai_settings_apply_checked(ai_settings_find("font"), &s, &v, &env, err, sizeof err), 1);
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

/* Only the slider's stops are accepted, as with the font sizes. */
int test_ais_voice_speed_stops_only(void)
{
    TEST_BEGIN();
    char err[256];
    const AiSettingEntry *e = ai_settings_find("voice_speed");
    ASSERT_NOT_NULL(e);
    ASSERT_STR_EQ(ai_settings_label(e), "Speed");
    ASSERT_STR_EQ(e->desc, "How fast replies are read aloud, in percent: 100 is normal.");
    ASSERT_EQ(e->min, 70);
    ASSERT_EQ(e->max, 195);
    ASSERT_EQ(chk_int("voice_speed", 70, err, sizeof err), 1);
    ASSERT_EQ(chk_int("voice_speed", 125, err, sizeof err), 1);
    ASSERT_EQ(chk_int("voice_speed", 195, err, sizeof err), 1);
    ASSERT_EQ(chk_int("voice_speed", 120, err, sizeof err), 0);
    ASSERT_TRUE(strstr(err, "70, 80, 90, 100, 110, 125, 140, 155, 175, 195") != NULL);
    ASSERT_EQ(chk_int("voice_speed", 0, err, sizeof err), 0);
    TEST_END();
}
