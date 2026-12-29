#include "test_framework.h"
#include "ai_prompt.h"
#include "config.h"
#include "config_internal.h"
#include "thinking_mode.h"
#include "cmd_classify.h"
#include "conpty_anchor.h"
#include "crypto.h"
#include "crypto_dpapi.h"
#include "fake_dpapi.h"
#include "json_parser.h"
#include "settings_help.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <dirent.h>

#define TMP_CFG TEST_TMP("nutshell_test.config")
/* File name (no directory) a bad-config backup of TMP_CFG starts with. */
#define BAD_PREFIX_NAME TEST_TMP_NAME("nutshell_test.config.bad-")

/* Any config_load() of an unparseable TMP_CFG renames it to
 * "nutshell_test.config.bad-<timestamp>" beside it (config_backup_unparseable_file()
 * in config_file.c). Several tests below trigger that as a side effect without
 * caring about it -- these two helpers find/remove those backups so they
 * don't accumulate in TEST_TMP_DIR across runs. */
static int test_config_find_latest_bad_backup(char *out, size_t out_cap)
{
    if (out && out_cap > 0) out[0] = '\0';
    DIR *d = opendir(TEST_TMP_DIR);
    if (!d) return 0;
    char latest_name[300] = "";
    int found = 0;
    char bad_prefix[300];
    (void)snprintf(bad_prefix, sizeof(bad_prefix), "%s", BAD_PREFIX_NAME);
    size_t bad_len = strlen(bad_prefix);
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strncmp(de->d_name, bad_prefix, bad_len) != 0) continue;
        found = 1;
        if (strcmp(de->d_name, latest_name) > 0) {
            (void)snprintf(latest_name, sizeof(latest_name), "%s", de->d_name);
        }
    }
    closedir(d);
    if (found && out) {
        (void)snprintf(out, out_cap, "%s/%s", TEST_TMP_DIR, latest_name);
    }
    return found;
}

static void test_config_remove_all_bad_backups(void)
{
    DIR *d = opendir(TEST_TMP_DIR);
    if (!d) return;
    char bad_prefix[300];
    (void)snprintf(bad_prefix, sizeof(bad_prefix), "%s", BAD_PREFIX_NAME);
    size_t bad_len = strlen(bad_prefix);
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strncmp(de->d_name, bad_prefix, bad_len) != 0) continue;
        char full[600];
        (void)snprintf(full, sizeof(full), "%s/%s", TEST_TMP_DIR, de->d_name);
        (void)remove(full);
    }
    closedir(d);
}

/* ============================================================
 * Settings defaults
 * ============================================================ */

int test_config_default_settings(void)
{
    TEST_BEGIN();
    Settings s;
    config_default_settings(&s);
    ASSERT_STR_EQ(s.font, "Consolas");
    ASSERT_EQ(s.font_size, 10);
    ASSERT_EQ(s.scrollback_lines, 10000);
    ASSERT_EQ(s.paste_delay_ms, 350);
    ASSERT_EQ(s.logging_enabled, 0);
    ASSERT_STR_EQ(s.foreground_colour, "#E0E0E0");
    ASSERT_STR_EQ(s.background_colour, "#121212");
    ASSERT_STR_EQ(s.colour_scheme, "Onyx Synapse");
    ASSERT_STR_EQ(s.host_key_verification, "tofu");
    ASSERT_EQ(s.ai_max_context_lines, 1000);
    ASSERT_EQ(s.ai_tool_timeout_sec, 60);
    ASSERT_EQ(s.ai_tool_auto_rounds, 3);
    ASSERT_EQ(s.ai_runcmd_mode, AI_RUNCMD_AUTO);
    ASSERT_EQ(s.ai_thinking_mode, THINK_PREF_AUTO);
    TEST_END();
}

/* ============================================================
 * Profile lifecycle
 * ============================================================ */

int test_config_profile_new_free(void)
{
    TEST_BEGIN();
    Profile *p = config_profile_new();
    ASSERT_NOT_NULL(p);
    ASSERT_EQ(p->port, 22);
    ASSERT_EQ((int)p->auth_type, (int)AUTH_PASSWORD);
    config_profile_free(p);
    config_profile_free(NULL);  /* must not crash */
    ASSERT_TRUE(1);
    TEST_END();
}

/* ============================================================
 * Config new / free
 * ============================================================ */

int test_config_new_default_free(void)
{
    TEST_BEGIN();
    Config *cfg = config_new_default();
    ASSERT_NOT_NULL(cfg);
    ASSERT_STR_EQ(cfg->settings.font, "Consolas");
    ASSERT_EQ((int)vec_size(&cfg->profiles), 0);
    config_free(cfg);
    config_free(NULL);  /* must not crash */
    ASSERT_TRUE(1);
    TEST_END();
}

/* ============================================================
 * config_load error cases
 * ============================================================ */

int test_config_load_null_path(void)
{
    TEST_BEGIN();
    Config *cfg = config_load(NULL);
    ASSERT_NULL(cfg);
    TEST_END();
}

int test_config_load_nonexistent(void)
{
    TEST_BEGIN();
    Config *cfg = config_load("/tmp/does_not_exist_nutshell_xyz.json");
    ASSERT_NULL(cfg);
    TEST_END();
}

int test_config_load_invalid_json(void)
{
    TEST_BEGIN();
    /* Write invalid JSON to tmp file. */
    FILE *f = test_fopen_private(TMP_CFG);
    ASSERT_NOT_NULL(f);
    fputs("not valid json", f);
    fclose(f);

    Config *cfg = config_load(TMP_CFG);
    ASSERT_NULL(cfg);
    remove(TMP_CFG);
    /* config_load() renames the unparseable file to a ".bad-<timestamp>"
     * backup rather than just dropping it (see the backup tests further
     * down) -- clean that up here too, so it doesn't linger. */
    test_config_remove_all_bad_backups();
    TEST_END();
}

int test_config_load_empty_object(void)
{
    TEST_BEGIN();
    /* Valid JSON but no "settings" or "profiles" keys — should return
     * a Config with defaults and an empty profile list. */
    FILE *f = test_fopen_private(TMP_CFG);
    ASSERT_NOT_NULL(f);
    fputs("{}", f);
    fclose(f);

    Config *cfg = config_load(TMP_CFG);
    ASSERT_NOT_NULL(cfg);
    /* Defaults should be intact. */
    ASSERT_STR_EQ(cfg->settings.font, "Consolas");
    ASSERT_EQ((int)vec_size(&cfg->profiles), 0);
    config_free(cfg);
    remove(TMP_CFG);
    TEST_END();
}

/* ============================================================
 * Round-trip: save → load → compare
 * ============================================================ */

int test_config_roundtrip_settings(void)
{
    TEST_BEGIN();
    Config *orig = config_new_default();
    ASSERT_NOT_NULL(orig);

    /* Modify a few settings. */
    (void)snprintf(orig->settings.font, sizeof(orig->settings.font),
                   "%s", "Consolas");
    orig->settings.font_size        = 16;
    orig->settings.scrollback_lines = 5000;
    orig->settings.logging_enabled  = 1;
    (void)snprintf(orig->settings.foreground_colour,
                   sizeof(orig->settings.foreground_colour), "%s", "#FFFFFF");
    orig->settings.ai_max_context_lines = 2500;
    orig->settings.ai_tool_timeout_sec = 300;
    orig->settings.ai_tool_auto_rounds = 7;

    int rc = config_save(orig, TMP_CFG);
    ASSERT_EQ(rc, 0);

    Config *loaded = config_load(TMP_CFG);
    ASSERT_NOT_NULL(loaded);

    ASSERT_STR_EQ(loaded->settings.font, "Consolas");
    ASSERT_EQ(loaded->settings.font_size, 16);
    ASSERT_EQ(loaded->settings.scrollback_lines, 5000);
    ASSERT_EQ(loaded->settings.logging_enabled, 1);
    ASSERT_STR_EQ(loaded->settings.foreground_colour, "#FFFFFF");
    ASSERT_EQ(loaded->settings.ai_max_context_lines, 2500);
    ASSERT_EQ(loaded->settings.ai_tool_timeout_sec, 300);
    ASSERT_EQ(loaded->settings.ai_tool_auto_rounds, 7);

    config_free(orig);
    config_free(loaded);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_roundtrip_profile(void)
{
    TEST_BEGIN();
    Config *orig = config_new_default();
    ASSERT_NOT_NULL(orig);

    Profile *p = config_profile_new();
    (void)snprintf(p->name,     sizeof(p->name),     "%s", "My Server");
    (void)snprintf(p->host,     sizeof(p->host),     "%s", "example.com");
    p->port = 2222;
    (void)snprintf(p->username, sizeof(p->username), "%s", "admin");
    p->auth_type = AUTH_KEY;
    (void)snprintf(p->key_path, sizeof(p->key_path), "%s", "/home/user/.ssh/id_rsa");
    vec_push(&orig->profiles, p);

    int rc = config_save(orig, TMP_CFG);
    ASSERT_EQ(rc, 0);

    Config *loaded = config_load(TMP_CFG);
    ASSERT_NOT_NULL(loaded);
    ASSERT_EQ((int)vec_size(&loaded->profiles), 1);

    Profile *lp = (Profile *)vec_get(&loaded->profiles, 0u);
    ASSERT_NOT_NULL(lp);
    ASSERT_STR_EQ(lp->name,     "My Server");
    ASSERT_STR_EQ(lp->host,     "example.com");
    ASSERT_EQ(lp->port, 2222);
    ASSERT_STR_EQ(lp->username, "admin");
    ASSERT_EQ((int)lp->auth_type, (int)AUTH_KEY);
    ASSERT_STR_EQ(lp->key_path, "/home/user/.ssh/id_rsa");

    config_free(orig);
    config_free(loaded);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_roundtrip_multiple_profiles(void)
{
    TEST_BEGIN();
    Config *orig = config_new_default();
    ASSERT_NOT_NULL(orig);

    for (int i = 0; i < 3; i++) {
        Profile *p = config_profile_new();
        char buf[CFG_STR_MAX];
        (void)snprintf(buf, sizeof(buf), "Server%d", i);
        (void)snprintf(p->name, sizeof(p->name), "%s", buf);
        (void)snprintf(buf, sizeof(buf), "host%d.example.com", i);
        (void)snprintf(p->host, sizeof(p->host), "%s", buf);
        p->port = 22 + i;
        vec_push(&orig->profiles, p);
    }

    int rc = config_save(orig, TMP_CFG);
    ASSERT_EQ(rc, 0);

    Config *loaded = config_load(TMP_CFG);
    ASSERT_NOT_NULL(loaded);
    ASSERT_EQ((int)vec_size(&loaded->profiles), 3);

    for (int i = 0; i < 3; i++) {
        Profile *lp = (Profile *)vec_get(&loaded->profiles, (size_t)i);
        ASSERT_NOT_NULL(lp);
        char expected_name[CFG_STR_MAX];
        (void)snprintf(expected_name, sizeof(expected_name), "Server%d", i);
        ASSERT_STR_EQ(lp->name, expected_name);
        ASSERT_EQ(lp->port, 22 + i);
    }

    config_free(orig);
    config_free(loaded);
    remove(TMP_CFG);
    TEST_END();
}

/* ============================================================
 * AI settings
 * ============================================================ */

int test_config_default_ai_provider(void)
{
    TEST_BEGIN();
    Settings s;
    config_default_settings(&s);
    ASSERT_STR_EQ(s.ai_provider, AI_DEFAULT_PROVIDER);
    TEST_END();
}

int test_config_default_ai_key_empty(void)
{
    TEST_BEGIN();
    Settings s;
    config_default_settings(&s);
    ASSERT_STR_EQ(s.ai_api_key, "");
    TEST_END();
}

int test_config_roundtrip_ai_settings(void)
{
    TEST_BEGIN();
    Config *orig = config_new_default();
    (void)snprintf(orig->settings.ai_provider,
                   sizeof(orig->settings.ai_provider), "%s", "openai");
    (void)snprintf(orig->settings.ai_api_key,
                   sizeof(orig->settings.ai_api_key), "%s", "sk-test-key-12345");

    ASSERT_EQ(config_save(orig, TMP_CFG), 0);

    Config *loaded = config_load(TMP_CFG);
    ASSERT_NOT_NULL(loaded);
    ASSERT_STR_EQ(loaded->settings.ai_provider, "openai");
    ASSERT_STR_EQ(loaded->settings.ai_api_key, "sk-test-key-12345");

    config_free(orig);
    config_free(loaded);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_ai_key_encrypted_on_disk(void)
{
    TEST_BEGIN();
    Config *cfg = config_new_default();
    (void)snprintf(cfg->settings.ai_api_key,
                   sizeof(cfg->settings.ai_api_key), "%s", "secret-api-key");
    ASSERT_EQ(config_save(cfg, TMP_CFG), 0);

    /* Read raw file and check the key is NOT in plaintext */
    FILE *f = fopen(TMP_CFG, "r");
    ASSERT_NOT_NULL(f);
    char raw[4096];
    size_t n = fread(raw, 1, sizeof(raw) - 1, f);
    raw[n] = '\0';
    fclose(f);

    ASSERT_TRUE(strstr(raw, "secret-api-key") == NULL);
    /* Should contain the DPAPI encryption prefix instead -- every new
     * write uses DPAPI; the legacy AES-256-GCM prefix is load-only, for
     * migrating an older config. */
    ASSERT_TRUE(strstr(raw, "$dpapi$v1$") != NULL);
    ASSERT_TRUE(strstr(raw, "$aes256gcm$v1$") == NULL);

    /* Verify round-trip: load should decrypt back to original */
    Config *loaded = config_load(TMP_CFG);
    ASSERT_NOT_NULL(loaded);
    ASSERT_STR_EQ(loaded->settings.ai_api_key, "secret-api-key");
    config_free(loaded);

    config_free(cfg);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_custom_provider_defaults(void)
{
    TEST_BEGIN();
    Settings s;
    config_default_settings(&s);
    ASSERT_STR_EQ(s.ai_custom_url, "");
    ASSERT_STR_EQ(s.ai_custom_model, "");
    TEST_END();
}

int test_config_roundtrip_custom_provider(void)
{
    TEST_BEGIN();
    Config *orig = config_new_default();
    (void)snprintf(orig->settings.ai_provider,
                   sizeof(orig->settings.ai_provider), "%s", "custom");
    (void)snprintf(orig->settings.ai_custom_url,
                   sizeof(orig->settings.ai_custom_url), "%s",
                   "http://localhost:11434/v1/chat/completions");
    (void)snprintf(orig->settings.ai_custom_model,
                   sizeof(orig->settings.ai_custom_model), "%s", "llama3");
    (void)snprintf(orig->settings.ai_api_key,
                   sizeof(orig->settings.ai_api_key), "%s", "ollama-key");

    ASSERT_EQ(config_save(orig, TMP_CFG), 0);

    Config *loaded = config_load(TMP_CFG);
    ASSERT_NOT_NULL(loaded);
    ASSERT_STR_EQ(loaded->settings.ai_provider, "custom");
    ASSERT_STR_EQ(loaded->settings.ai_custom_url,
                  "http://localhost:11434/v1/chat/completions");
    ASSERT_STR_EQ(loaded->settings.ai_custom_model, "llama3");

    config_free(orig);
    config_free(loaded);
    remove(TMP_CFG);
    TEST_END();
}

/* ============================================================
 * Settings validation
 * ============================================================ */

int test_config_validate_null(void)
{
    TEST_BEGIN();
    settings_validate(NULL);  /* must not crash */
    ASSERT_TRUE(1);
    TEST_END();
}

int test_config_validate_font_size_snap(void)
{
    TEST_BEGIN();
    Settings s;
    config_default_settings(&s);

    /* Exact match */
    s.font_size = 12;
    settings_validate(&s);
    ASSERT_EQ(s.font_size, 12);

    /* Snaps to nearest: 7 -> 6 (equidistant, picks first match) */
    s.font_size = 7;
    settings_validate(&s);
    ASSERT_EQ(s.font_size, 6);

    /* Snaps to nearest: 0 -> 6 */
    s.font_size = 0;
    settings_validate(&s);
    ASSERT_EQ(s.font_size, 6);

    /* Snaps to nearest: 100 -> 20 */
    s.font_size = 100;
    settings_validate(&s);
    ASSERT_EQ(s.font_size, 20);

    /* Negative -> 6 */
    s.font_size = -5;
    settings_validate(&s);
    ASSERT_EQ(s.font_size, 6);
    TEST_END();
}

int test_config_validate_scrollback_clamp(void)
{
    TEST_BEGIN();
    Settings s;
    config_default_settings(&s);

    s.scrollback_lines = 50;
    settings_validate(&s);
    ASSERT_EQ(s.scrollback_lines, 100);

    s.scrollback_lines = 99999;
    settings_validate(&s);
    ASSERT_EQ(s.scrollback_lines, 50000);

    s.scrollback_lines = 5000;
    settings_validate(&s);
    ASSERT_EQ(s.scrollback_lines, 5000);
    TEST_END();
}

int test_config_validate_paste_delay_clamp(void)
{
    TEST_BEGIN();
    Settings s;
    config_default_settings(&s);

    s.paste_delay_ms = -10;
    settings_validate(&s);
    ASSERT_EQ(s.paste_delay_ms, 0);

    s.paste_delay_ms = 9999;
    settings_validate(&s);
    ASSERT_EQ(s.paste_delay_ms, 5000);

    s.paste_delay_ms = 200;
    settings_validate(&s);
    ASSERT_EQ(s.paste_delay_ms, 200);
    TEST_END();
}

int test_config_validate_empty_font(void)
{
    TEST_BEGIN();
    Settings s;
    config_default_settings(&s);
    s.font[0] = '\0';
    settings_validate(&s);
    ASSERT_STR_EQ(s.font, "Consolas");
    TEST_END();
}

/* ============================================================
 * Load realistic config (reproduces user's exact file)
 * ============================================================ */

int test_config_load_realistic(void)
{
    TEST_BEGIN();
    FILE *f = test_fopen_private(TMP_CFG);
    ASSERT_NOT_NULL(f);
    fputs(
        "{\n"
        "  \"settings\": {\n"
        "    \"font\": \"Consolas\",\n"
        "    \"font_size\": 10,\n"
        "    \"scrollback_lines\": 10000,\n"
        "    \"paste_delay_ms\": 350,\n"
        "    \"logging_enabled\": false,\n"
        "    \"log_format\": \"%Y-%m-%d_%H-%M-%S\",\n"
        "    \"log_dir\": \"C:\\\\Users\\\\user\\\\Desktop\",\n"
        "    \"host_key_verification\": \"tofu\",\n"
        "    \"foreground_colour\": \"#000000\",\n"
        "    \"background_colour\": \"#FFFFFF\",\n"
        "    \"ai_provider\": \"deepseek\",\n"
        "    \"ai_custom_url\": \"https://api.deepseek.com/v1\",\n"
        "    \"ai_custom_model\": \"deepseek-chat\",\n"
        "    \"ai_api_key\": \"sk-test-placeholder-not-a-real-key\"\n"
        "  },\n"
        "  \"profiles\": [\n"
        "  ]\n"
        "}\n", f);
    fclose(f);

    Config *cfg = config_load(TMP_CFG);
    ASSERT_NOT_NULL(cfg);
    ASSERT_STR_EQ(cfg->settings.font, "Consolas");
    ASSERT_EQ(cfg->settings.font_size, 10);
    ASSERT_EQ(cfg->settings.scrollback_lines, 10000);
    ASSERT_EQ(cfg->settings.paste_delay_ms, 350);
    ASSERT_EQ(cfg->settings.logging_enabled, 0);
    ASSERT_STR_EQ(cfg->settings.foreground_colour, "#000000");
    ASSERT_STR_EQ(cfg->settings.background_colour, "#FFFFFF");
    ASSERT_STR_EQ(cfg->settings.ai_provider, "deepseek");
    ASSERT_STR_EQ(cfg->settings.ai_custom_url, "https://api.deepseek.com/v1");
    ASSERT_STR_EQ(cfg->settings.ai_custom_model, "deepseek-chat");
    ASSERT_STR_EQ(cfg->settings.ai_api_key, "sk-test-placeholder-not-a-real-key");
    /* Legacy config has no colour_scheme — migration fills in default */
    ASSERT_STR_EQ(cfg->settings.colour_scheme, "Onyx Synapse");
    ASSERT_EQ((int)vec_size(&cfg->profiles), 0);

    config_free(cfg);
    remove(TMP_CFG);
    TEST_END();
}

/* ============================================================
 * Load config with missing optional fields (defaults)
 * ============================================================ */

int test_config_load_missing_ai_fields(void)
{
    TEST_BEGIN();
    FILE *f = test_fopen_private(TMP_CFG);
    ASSERT_NOT_NULL(f);
    fputs(
        "{\n"
        "  \"settings\": {\n"
        "    \"font\": \"Consolas\",\n"
        "    \"font_size\": 10\n"
        "  }\n"
        "}\n", f);
    fclose(f);

    Config *cfg = config_load(TMP_CFG);
    ASSERT_NOT_NULL(cfg);
    /* AI fields should be defaults */
    ASSERT_STR_EQ(cfg->settings.ai_provider, AI_DEFAULT_PROVIDER);
    ASSERT_STR_EQ(cfg->settings.ai_api_key, "");
    ASSERT_STR_EQ(cfg->settings.ai_custom_url, "");
    ASSERT_STR_EQ(cfg->settings.ai_custom_model, "");

    config_free(cfg);
    remove(TMP_CFG);
    TEST_END();
}

/* ============================================================
 * Load config with unknown/extra fields (should be ignored)
 * ============================================================ */

int test_config_load_unknown_fields(void)
{
    TEST_BEGIN();
    FILE *f = test_fopen_private(TMP_CFG);
    ASSERT_NOT_NULL(f);
    fputs(
        "{\n"
        "  \"settings\": {\n"
        "    \"font\": \"Hack\",\n"
        "    \"font_size\": 14,\n"
        "    \"unknown_field\": \"should be ignored\",\n"
        "    \"another_bogus\": 42\n"
        "  }\n"
        "}\n", f);
    fclose(f);

    Config *cfg = config_load(TMP_CFG);
    ASSERT_NOT_NULL(cfg);
    ASSERT_STR_EQ(cfg->settings.font, "Hack");
    ASSERT_EQ(cfg->settings.font_size, 14);

    config_free(cfg);
    remove(TMP_CFG);
    TEST_END();
}

/* The four keys of the web tools (removed in v1.3.56): a config that still
 * holds them loads as before, and the next save leaves them out. */
int test_config_removed_web_keys_load_and_are_dropped(void)
{
    TEST_BEGIN();
    static const char *const gone[] = { "ai_search_provider", "ai_search_url",
                                        "ai_max_search_results", "ai_web_fetch_enabled" };
    FILE *f = test_fopen_private(TMP_CFG);
    ASSERT_NOT_NULL(f);
    fputs(
        "{\n"
        "  \"settings\": {\n"
        "    \"font\": \"Hack\",\n"
        "    \"ai_search_provider\": \"custom\",\n"
        "    \"ai_search_url\": \"https://search.example/api\",\n"
        "    \"ai_max_search_results\": 7,\n"
        "    \"ai_web_fetch_enabled\": true,\n"
        "    \"font_size\": 14\n"
        "  }\n"
        "}\n", f);
    fclose(f);

    Config *cfg = config_load(TMP_CFG);
    ASSERT_NOT_NULL(cfg);
    ASSERT_STR_EQ(cfg->settings.font, "Hack");
    ASSERT_EQ(cfg->settings.font_size, 14);
    ASSERT_EQ(config_save(cfg, TMP_CFG), 0);
    config_free(cfg);

    static char text[65536];
    f = fopen(TMP_CFG, "rb");
    ASSERT_NOT_NULL(f);
    size_t n = fread(text, 1, sizeof(text) - 1, f);
    fclose(f);
    text[n] = '\0';
    ASSERT_NOT_NULL(strstr(text, "\"font_size\": 14"));
    for (size_t i = 0; i < sizeof(gone) / sizeof(gone[0]); i++)
        ASSERT_NULL(strstr(text, gone[i]));
    remove(TMP_CFG);
    TEST_END();
}

/* A key with a \u0000 escape no longer fails the whole parse (review of the
 * fix wave, 2026-11-11): the member is kept, never matches a name, and the
 * other settings load. */
int test_config_load_nul_key_member_ignored(void)
{
    TEST_BEGIN();
    FILE *f = test_fopen_private(TMP_CFG);
    ASSERT_NOT_NULL(f);
    fputs(
        "{\n"
        "  \"settings\": {\n"
        "    \"font\\u0000x\": \"Evil\",\n"
        "    \"font\": \"Hack\",\n"
        "    \"font_size\": 14\n"
        "  }\n"
        "}\n", f);
    fclose(f);

    ConfigLoadStatus st = CONFIG_LOAD_MISSING;
    Config *cfg = config_load_ex(TMP_CFG, &st);
    ASSERT_EQ((int)st, (int)CONFIG_LOAD_OK);
    ASSERT_NOT_NULL(cfg);
    if (cfg) {
        ASSERT_STR_EQ(cfg->settings.font, "Hack");
        ASSERT_EQ(cfg->settings.font_size, 14);
        config_free(cfg);
    }
    remove(TMP_CFG);
    TEST_END();
}

/* ============================================================
 * Load config with out-of-range values (validate clamps them)
 * ============================================================ */

int test_config_load_out_of_range(void)
{
    TEST_BEGIN();
    FILE *f = test_fopen_private(TMP_CFG);
    ASSERT_NOT_NULL(f);
    fputs(
        "{\n"
        "  \"settings\": {\n"
        "    \"font_size\": 999,\n"
        "    \"scrollback_lines\": -50,\n"
        "    \"paste_delay_ms\": 99999\n"
        "  }\n"
        "}\n", f);
    fclose(f);

    Config *cfg = config_load(TMP_CFG);
    ASSERT_NOT_NULL(cfg);
    /* settings_validate should have clamped these */
    ASSERT_EQ(cfg->settings.font_size, 20);       /* nearest to 999 */
    ASSERT_EQ(cfg->settings.scrollback_lines, 100); /* min clamp */
    ASSERT_EQ(cfg->settings.paste_delay_ms, 5000);  /* max clamp */

    config_free(cfg);
    remove(TMP_CFG);
    TEST_END();
}

/* ai_tool_timeout_sec: absent keeps the 60 s default, 0 stays 0 (never),
 * 1..14 and negatives clamp to 15, above 3600 clamps to 3600. */
int test_config_load_tool_timeout(void)
{
    TEST_BEGIN();
    const char *cases[] = { "", "\"ai_tool_timeout_sec\": 5", "\"ai_tool_timeout_sec\": 99999",
                            "\"ai_tool_timeout_sec\": 240", "\"ai_tool_timeout_sec\": -1",
                            "\"ai_tool_timeout_sec\": 0", "\"ai_tool_timeout_sec\": 1",
                            "\"ai_tool_timeout_sec\": 14", "\"ai_tool_timeout_sec\": 15",
                            "\"ai_tool_timeout_sec\": 3600", "\"ai_tool_timeout_sec\": 3601" };
    const int want[] = { 60, 15, 3600, 240, 15, 0, 15, 15, 15, 3600, 3600 };
    for (int i = 0; i < 11; i++) {
        FILE *f = test_fopen_private(TMP_CFG);
        ASSERT_NOT_NULL(f);
        fprintf(f, "{\n  \"settings\": {\n    \"font_size\": 10%s%s\n  }\n}\n",
                cases[i][0] ? ",\n    " : "", cases[i]);
        fclose(f);
        Config *cfg = config_load(TMP_CFG);
        ASSERT_NOT_NULL(cfg);
        if (cfg) {
            ASSERT_EQ(cfg->settings.ai_tool_timeout_sec, want[i]);
            config_free(cfg);
        }
        remove(TMP_CFG);
    }
    TEST_END();
}

/* 0 (never expire) survives save and load: it is not mistaken for unset. */
int test_config_roundtrip_tool_timeout_never(void)
{
    TEST_BEGIN();
    Config *orig = config_new_default();
    ASSERT_NOT_NULL(orig);
    orig->settings.ai_tool_timeout_sec = 0;
    ASSERT_EQ(config_save(orig, TMP_CFG), 0);
    Config *loaded = config_load(TMP_CFG);
    ASSERT_NOT_NULL(loaded);
    if (loaded) ASSERT_EQ(loaded->settings.ai_tool_timeout_sec, 0);
    config_free(orig);
    config_free(loaded);
    remove(TMP_CFG);
    TEST_END();
}

/* ai_tool_auto_rounds: absent keeps the default 3; 0 and negatives clamp to 1
 * (the nearest bound, as the other numeric settings do), above 20 clamps to 20. */
int test_config_load_tool_rounds(void)
{
    TEST_BEGIN();
    const char *cases[] = { "", "\"ai_tool_auto_rounds\": 0", "\"ai_tool_auto_rounds\": -4",
                            "\"ai_tool_auto_rounds\": 1", "\"ai_tool_auto_rounds\": 5",
                            "\"ai_tool_auto_rounds\": 20", "\"ai_tool_auto_rounds\": 21",
                            "\"ai_tool_auto_rounds\": 99999" };
    const int want[] = { 3, 1, 1, 1, 5, 20, 20, 20 };
    for (int i = 0; i < 8; i++) {
        FILE *f = test_fopen_private(TMP_CFG);
        ASSERT_NOT_NULL(f);
        fprintf(f, "{\n  \"settings\": {\n    \"font_size\": 10%s%s\n  }\n}\n",
                cases[i][0] ? ",\n    " : "", cases[i]);
        fclose(f);
        Config *cfg = config_load(TMP_CFG);
        ASSERT_NOT_NULL(cfg);
        if (cfg) {
            ASSERT_EQ(cfg->settings.ai_tool_auto_rounds, want[i]);
            config_free(cfg);
        }
        remove(TMP_CFG);
    }
    TEST_END();
}

int test_config_roundtrip_tool_rounds(void)
{
    TEST_BEGIN();
    const int vals[] = { 1, 3, 12, 20 };
    for (int i = 0; i < 4; i++) {
        Config *orig = config_new_default();
        ASSERT_NOT_NULL(orig);
        orig->settings.ai_tool_auto_rounds = vals[i];
        ASSERT_EQ(config_save(orig, TMP_CFG), 0);
        Config *loaded = config_load(TMP_CFG);
        ASSERT_NOT_NULL(loaded);
        if (loaded) ASSERT_EQ(loaded->settings.ai_tool_auto_rounds, vals[i]);
        config_free(orig);
        config_free(loaded);
        remove(TMP_CFG);
    }
    TEST_END();
}

/* "Commands as tool calls": the key is a string ("automatic", "on", "off");
 * a file without it, or with a value the loader does not know, loads as
 * Automatic. */
int test_config_load_runcmd_mode(void)
{
    TEST_BEGIN();
    const char *cases[] = { "", "\"ai_runcmd_mode\": \"automatic\"",
                            "\"ai_runcmd_mode\": \"on\"", "\"ai_runcmd_mode\": \"off\"",
                            "\"ai_runcmd_mode\": \"bogus\"", "\"ai_runcmd_mode\": \"\"",
                            "\"ai_runcmd_mode\": \"ON\"", "\"ai_runcmd_mode\": 2" };
    const int want[] = { AI_RUNCMD_AUTO, AI_RUNCMD_AUTO, AI_RUNCMD_ON, AI_RUNCMD_OFF,
                         AI_RUNCMD_AUTO, AI_RUNCMD_AUTO, AI_RUNCMD_AUTO, AI_RUNCMD_AUTO };
    for (int i = 0; i < 8; i++) {
        FILE *f = test_fopen_private(TMP_CFG);
        ASSERT_NOT_NULL(f);
        fprintf(f, "{\n  \"settings\": {\n    \"font_size\": 10%s%s\n  }\n}\n",
                cases[i][0] ? ",\n    " : "", cases[i]);
        fclose(f);
        Config *cfg = config_load(TMP_CFG);
        ASSERT_NOT_NULL(cfg);
        if (cfg) {
            ASSERT_EQ(cfg->settings.ai_runcmd_mode, want[i]);
            config_free(cfg);
        }
        remove(TMP_CFG);
    }
    TEST_END();
}

int test_config_roundtrip_runcmd_mode(void)
{
    TEST_BEGIN();
    const int vals[] = { AI_RUNCMD_AUTO, AI_RUNCMD_ON, AI_RUNCMD_OFF };
    const char *keys[] = { "\"ai_runcmd_mode\": \"automatic\"",
                           "\"ai_runcmd_mode\": \"on\"", "\"ai_runcmd_mode\": \"off\"" };
    for (int i = 0; i < 3; i++) {
        Config *orig = config_new_default();
        ASSERT_NOT_NULL(orig);
        orig->settings.ai_runcmd_mode = vals[i];
        ASSERT_EQ(config_save(orig, TMP_CFG), 0);
        /* The file holds the string, not a number. */
        FILE *f = fopen(TMP_CFG, "r");
        ASSERT_NOT_NULL(f);
        if (f) {
            char buf[16384];
            size_t n = fread(buf, 1, sizeof(buf) - 1, f);
            buf[n] = '\0';
            fclose(f);
            ASSERT_NOT_NULL(strstr(buf, keys[i]));
        }
        Config *loaded = config_load(TMP_CFG);
        ASSERT_NOT_NULL(loaded);
        if (loaded) ASSERT_EQ(loaded->settings.ai_runcmd_mode, vals[i]);
        config_free(orig);
        config_free(loaded);
        remove(TMP_CFG);
    }
    TEST_END();
}

/* "Thinking display": the key is a string ("auto", "collapsed", "compact",
 * "open"); a file without it, or with a value the loader does not know,
 * loads as Automatic. */
int test_config_load_thinking_mode(void)
{
    TEST_BEGIN();
    const char *cases[] = { "", "\"ai_thinking_mode\": \"auto\"",
                            "\"ai_thinking_mode\": \"collapsed\"",
                            "\"ai_thinking_mode\": \"compact\"",
                            "\"ai_thinking_mode\": \"open\"",
                            "\"ai_thinking_mode\": \"bogus\"", "\"ai_thinking_mode\": \"\"",
                            "\"ai_thinking_mode\": \"OPEN\"", "\"ai_thinking_mode\": 2",
                            "\"ai_thinking_mode\": \"extended\"",
                            "\"ai_thinking_mode\": \"Extended\"" };
    const int want[] = { THINK_PREF_AUTO, THINK_PREF_AUTO, THINK_PREF_COLLAPSED,
                         THINK_PREF_COMPACT, THINK_PREF_OPEN, THINK_PREF_AUTO,
                         THINK_PREF_AUTO, THINK_PREF_AUTO, THINK_PREF_AUTO, THINK_PREF_EXTENDED,
                         THINK_PREF_AUTO };
    for (int i = 0; i < 11; i++) {
        FILE *f = test_fopen_private(TMP_CFG);
        ASSERT_NOT_NULL(f);
        fprintf(f, "{\n  \"settings\": {\n    \"font_size\": 10%s%s\n  }\n}\n",
                cases[i][0] ? ",\n    " : "", cases[i]);
        fclose(f);
        Config *cfg = config_load(TMP_CFG);
        ASSERT_NOT_NULL(cfg);
        if (cfg) {
            ASSERT_EQ(cfg->settings.ai_thinking_mode, want[i]);
            config_free(cfg);
        }
        remove(TMP_CFG);
    }
    TEST_END();
}

int test_config_roundtrip_thinking_mode(void)
{
    TEST_BEGIN();
    const int vals[] = { THINK_PREF_AUTO, THINK_PREF_COLLAPSED, THINK_PREF_COMPACT,
                         THINK_PREF_OPEN, THINK_PREF_EXTENDED };
    const char *keys[] = { "\"ai_thinking_mode\": \"auto\"",
                           "\"ai_thinking_mode\": \"collapsed\"",
                           "\"ai_thinking_mode\": \"compact\"",
                           "\"ai_thinking_mode\": \"open\"",
                           "\"ai_thinking_mode\": \"extended\"" };
    for (int i = 0; i < 5; i++) {
        Config *orig = config_new_default();
        ASSERT_NOT_NULL(orig);
        orig->settings.ai_thinking_mode = vals[i];
        ASSERT_EQ(config_save(orig, TMP_CFG), 0);
        /* The file holds the string, not a number. */
        FILE *f = fopen(TMP_CFG, "r");
        ASSERT_NOT_NULL(f);
        if (f) {
            char buf[16384];
            size_t n = fread(buf, 1, sizeof(buf) - 1, f);
            buf[n] = '\0';
            fclose(f);
            ASSERT_NOT_NULL(strstr(buf, keys[i]));
        }
        Config *loaded = config_load(TMP_CFG);
        ASSERT_NOT_NULL(loaded);
        if (loaded) ASSERT_EQ(loaded->settings.ai_thinking_mode, vals[i]);
        config_free(orig);
        config_free(loaded);
        remove(TMP_CFG);
    }
    TEST_END();
}

int test_config_validate_thinking_mode(void)
{
    TEST_BEGIN();
    Settings s;
    config_default_settings(&s);
    for (int v = THINK_PREF_AUTO; v <= THINK_PREF_MAX; v++) {
        s.ai_thinking_mode = v;
        settings_validate(&s);
        ASSERT_EQ(s.ai_thinking_mode, v);
    }
    s.ai_thinking_mode = -1;
    settings_validate(&s);
    ASSERT_EQ(s.ai_thinking_mode, THINK_PREF_AUTO);
    s.ai_thinking_mode = THINK_PREF_MAX + 1;
    settings_validate(&s);
    ASSERT_EQ(s.ai_thinking_mode, THINK_PREF_AUTO);
    s.ai_thinking_mode = 99;
    settings_validate(&s);
    ASSERT_EQ(s.ai_thinking_mode, THINK_PREF_AUTO);
    TEST_END();
}

/* ============================================================
 * Roundtrip: all fields including custom provider
 * ============================================================ */

int test_config_roundtrip_all_fields(void)
{
    TEST_BEGIN();
    Config *orig = config_new_default();
    Settings *s = &orig->settings;

    (void)snprintf(s->font, sizeof(s->font), "%s", "JetBrains Mono");
    s->font_size = 14;
    s->scrollback_lines = 20000;
    s->paste_delay_ms = 500;
    s->logging_enabled = 1;
    (void)snprintf(s->log_format, sizeof(s->log_format), "%s", "sess_%Y%m%d");
    (void)snprintf(s->log_dir, sizeof(s->log_dir), "%s", "/var/log/nutshell");
    (void)snprintf(s->foreground_colour, sizeof(s->foreground_colour), "%s", "#839496");
    (void)snprintf(s->background_colour, sizeof(s->background_colour), "%s", "#002B36");
    (void)snprintf(s->ai_provider, sizeof(s->ai_provider), "%s", "custom");
    (void)snprintf(s->ai_api_key, sizeof(s->ai_api_key), "%s", "my-secret-key");
    (void)snprintf(s->ai_custom_url, sizeof(s->ai_custom_url), "%s",
                   "http://localhost:11434/v1/chat/completions");
    (void)snprintf(s->ai_custom_model, sizeof(s->ai_custom_model), "%s", "llama3:70b");
    s->ai_thinking_mode = THINK_PREF_COMPACT;
    s->ai_enabled = 1;

    ASSERT_EQ(config_save(orig, TMP_CFG), 0);

    Config *loaded = config_load(TMP_CFG);
    ASSERT_NOT_NULL(loaded);
    const Settings *ls = &loaded->settings;

    ASSERT_STR_EQ(ls->font, "JetBrains Mono");
    ASSERT_EQ(ls->font_size, 14);
    ASSERT_EQ(ls->scrollback_lines, 20000);
    ASSERT_EQ(ls->paste_delay_ms, 500);
    ASSERT_EQ(ls->logging_enabled, 1);
    ASSERT_STR_EQ(ls->log_format, "sess_%Y%m%d");
    ASSERT_STR_EQ(ls->log_dir, "/var/log/nutshell");
    ASSERT_STR_EQ(ls->foreground_colour, "#839496");
    ASSERT_STR_EQ(ls->background_colour, "#002B36");
    ASSERT_STR_EQ(ls->ai_provider, "custom");
    ASSERT_STR_EQ(ls->ai_custom_url,
                  "http://localhost:11434/v1/chat/completions");
    ASSERT_STR_EQ(ls->ai_custom_model, "llama3:70b");
    ASSERT_EQ(ls->ai_thinking_mode, THINK_PREF_COMPACT);
    ASSERT_EQ(ls->ai_enabled, 1);

    config_free(orig);
    config_free(loaded);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_save_null(void)
{
    TEST_BEGIN();
    int rc = config_save(NULL, TMP_CFG);
    ASSERT_EQ(rc, -1);
    Config *cfg = config_new_default();
    rc = config_save(cfg, NULL);
    ASSERT_EQ(rc, -1);
    config_free(cfg);
    TEST_END();
}

int test_config_default_colour_scheme(void)
{
    TEST_BEGIN();
    Settings s;
    config_default_settings(&s);
    ASSERT_STR_EQ(s.colour_scheme, "Onyx Synapse");
    TEST_END();
}

int test_config_roundtrip_colour_scheme(void)
{
    TEST_BEGIN();
    Config *cfg = config_new_default();
    (void)snprintf(cfg->settings.colour_scheme,
                   sizeof(cfg->settings.colour_scheme),
                   "%s", "Moss & Mist");
    int rc = config_save(cfg, TMP_CFG);
    ASSERT_EQ(rc, 0);
    config_free(cfg);

    Config *loaded = config_load(TMP_CFG);
    ASSERT_NOT_NULL(loaded);
    ASSERT_STR_EQ(loaded->settings.colour_scheme, "Moss & Mist");
    config_free(loaded);
    remove(TMP_CFG);
    TEST_END();
}

/* ============================================================
 * AI Assist font settings
 * ============================================================ */

int test_config_default_ai_font(void)
{
    TEST_BEGIN();
    Settings s;
    config_default_settings(&s);
    ASSERT_STR_EQ(s.ai_font, "Consolas");
    TEST_END();
}

int test_config_roundtrip_ai_font(void)
{
    TEST_BEGIN();
    Config *cfg = config_new_default();
    (void)snprintf(cfg->settings.ai_font,
                   sizeof(cfg->settings.ai_font),
                   "%s", "Inter");
    ASSERT_EQ(config_save(cfg, TMP_CFG), 0);
    config_free(cfg);

    Config *loaded = config_load(TMP_CFG);
    ASSERT_NOT_NULL(loaded);
    ASSERT_STR_EQ(loaded->settings.ai_font, "Inter");
    config_free(loaded);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_validate_empty_ai_font(void)
{
    TEST_BEGIN();
    Settings s;
    config_default_settings(&s);
    s.ai_font[0] = '\0';
    settings_validate(&s);
    ASSERT_STR_EQ(s.ai_font, "Consolas");
    TEST_END();
}

/* ============================================================
 * Profile lookup (config_find_profile_by_name / _by_host)
 * ============================================================ */

static Config *make_lookup_cfg(void)
{
    Config *cfg = config_new_default();
    Profile *a = config_profile_new();
    snprintf(a->name, sizeof(a->name), "Automaton");
    snprintf(a->host, sizeof(a->host), "automaton.local");
    vec_push(&cfg->profiles, a);
    Profile *b = config_profile_new();
    /* unnamed profile — host only */
    snprintf(b->host, sizeof(b->host), "backup.example.com");
    vec_push(&cfg->profiles, b);
    Profile *c = config_profile_new();
    snprintf(c->name, sizeof(c->name), "automaton");  /* duplicate name, different case */
    snprintf(c->host, sizeof(c->host), "other.host");
    vec_push(&cfg->profiles, c);
    return cfg;
}

int test_find_profile_by_name_exact(void)
{
    TEST_BEGIN();
    Config *cfg = make_lookup_cfg();
    Profile *p = config_find_profile_by_name(cfg, "Automaton");
    ASSERT_NOT_NULL(p);
    ASSERT_STR_EQ(p->host, "automaton.local");
    config_free(cfg);
    TEST_END();
}

int test_find_profile_by_name_case_insensitive(void)
{
    TEST_BEGIN();
    Config *cfg = make_lookup_cfg();
    Profile *p = config_find_profile_by_name(cfg, "AUTOMATON");
    ASSERT_NOT_NULL(p);
    /* first match wins: profile 'a', not the duplicate 'c' */
    ASSERT_STR_EQ(p->host, "automaton.local");
    config_free(cfg);
    TEST_END();
}

int test_find_profile_by_name_absent(void)
{
    TEST_BEGIN();
    Config *cfg = make_lookup_cfg();
    ASSERT_NULL(config_find_profile_by_name(cfg, "nosuch"));
    config_free(cfg);
    TEST_END();
}

int test_find_profile_null_and_empty(void)
{
    TEST_BEGIN();
    Config *cfg = make_lookup_cfg();
    ASSERT_NULL(config_find_profile_by_name(NULL, "x"));
    ASSERT_NULL(config_find_profile_by_name(cfg, NULL));
    ASSERT_NULL(config_find_profile_by_name(cfg, ""));
    ASSERT_NULL(config_find_profile_by_host(NULL, "x"));
    ASSERT_NULL(config_find_profile_by_host(cfg, NULL));
    ASSERT_NULL(config_find_profile_by_host(cfg, ""));
    config_free(cfg);
    TEST_END();
}

int test_find_profile_empty_name_never_matches(void)
{
    TEST_BEGIN();
    Config *cfg = make_lookup_cfg();
    /* profile 'b' has empty name — empty query must not match it */
    ASSERT_NULL(config_find_profile_by_name(cfg, ""));
    config_free(cfg);
    TEST_END();
}

int test_find_profile_by_host_case_insensitive(void)
{
    TEST_BEGIN();
    Config *cfg = make_lookup_cfg();
    Profile *p = config_find_profile_by_host(cfg, "BACKUP.example.COM");
    ASSERT_NOT_NULL(p);
    ASSERT_STR_EQ(p->host, "backup.example.com");
    config_free(cfg);
    TEST_END();
}

int test_find_profile_no_partial_match(void)
{
    TEST_BEGIN();
    Config *cfg = make_lookup_cfg();
    ASSERT_NULL(config_find_profile_by_name(cfg, "Auto"));       /* prefix */
    ASSERT_NULL(config_find_profile_by_host(cfg, "backup"));     /* prefix */
    config_free(cfg);
    TEST_END();
}

/* ============================================================
 * SSH user-idle timeout setting
 * ============================================================ */

int test_config_default_ssh_user_idle(void)
{
    TEST_BEGIN();
    Settings s;
    config_default_settings(&s);
    ASSERT_EQ(s.ssh_user_idle_timeout_mins, 0);
    TEST_END();
}

int test_config_validate_ssh_user_idle_clamp(void)
{
    TEST_BEGIN();
    Settings s;
    config_default_settings(&s);

    s.ssh_user_idle_timeout_mins = -5;
    settings_validate(&s);
    ASSERT_EQ(s.ssh_user_idle_timeout_mins, 0);

    s.ssh_user_idle_timeout_mins = 99999;
    settings_validate(&s);
    ASSERT_EQ(s.ssh_user_idle_timeout_mins, 10080);

    s.ssh_user_idle_timeout_mins = 180;
    settings_validate(&s);
    ASSERT_EQ(s.ssh_user_idle_timeout_mins, 180);

    s.ssh_user_idle_timeout_mins = 0;
    settings_validate(&s);
    ASSERT_EQ(s.ssh_user_idle_timeout_mins, 0);

    s.ssh_user_idle_timeout_mins = 10080;
    settings_validate(&s);
    ASSERT_EQ(s.ssh_user_idle_timeout_mins, 10080);
    TEST_END();
}

int test_config_roundtrip_ssh_user_idle(void)
{
    TEST_BEGIN();
    Config *orig = config_new_default();
    ASSERT_NOT_NULL(orig);
    orig->settings.ssh_user_idle_timeout_mins = 240;

    int rc = config_save(orig, TMP_CFG);
    ASSERT_EQ(rc, 0);

    Config *loaded = config_load(TMP_CFG);
    ASSERT_NOT_NULL(loaded);
    ASSERT_EQ(loaded->settings.ssh_user_idle_timeout_mins, 240);

    config_free(orig);
    config_free(loaded);
    remove(TMP_CFG);
    TEST_END();
}

/* ============================================================
 * Auto-connect settings
 * ============================================================ */

int test_config_default_auto_connect(void)
{
    TEST_BEGIN();
    Settings s;
    config_default_settings(&s);
    ASSERT_EQ(s.auto_connect, 0);
    ASSERT_STR_EQ(s.auto_connect_session, "");
    TEST_END();
}

int test_config_validate_auto_connect_clamp(void)
{
    TEST_BEGIN();
    Settings s;
    config_default_settings(&s);
    s.auto_connect = 7;
    settings_validate(&s);
    ASSERT_EQ(s.auto_connect, 1);
    s.auto_connect = -3;
    settings_validate(&s);
    ASSERT_EQ(s.auto_connect, 1);
    s.auto_connect = 0;
    settings_validate(&s);
    ASSERT_EQ(s.auto_connect, 0);
    TEST_END();
}

int test_config_roundtrip_auto_connect(void)
{
    TEST_BEGIN();
    Config *cfg = config_new_default();
    cfg->settings.auto_connect = 1;
    snprintf(cfg->settings.auto_connect_session,
             sizeof(cfg->settings.auto_connect_session), "automaton");
    ASSERT_EQ(config_save(cfg, TMP_CFG), 0);
    config_free(cfg);

    Config *re = config_load(TMP_CFG);
    ASSERT_NOT_NULL(re);
    ASSERT_EQ(re->settings.auto_connect, 1);
    ASSERT_STR_EQ(re->settings.auto_connect_session, "automaton");
    config_free(re);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_load_legacy_no_auto_connect(void)
{
    TEST_BEGIN();
    /* A config written before these fields existed must default them. */
    FILE *f = test_fopen_private(TMP_CFG);
    ASSERT_NOT_NULL(f);
    fputs("{\"settings\": {\"font\": \"Consolas\"}, \"profiles\": []}", f);
    fclose(f);

    Config *cfg = config_load(TMP_CFG);
    ASSERT_NOT_NULL(cfg);
    ASSERT_EQ(cfg->settings.auto_connect, 0);
    ASSERT_STR_EQ(cfg->settings.auto_connect_session, "");
    config_free(cfg);
    remove(TMP_CFG);
    TEST_END();
}

/* ============================================================
 * Review-fixes settings: paste_confirm, open_session_manager_at_start,
 * ai_policy_default
 * ============================================================ */

int test_config_default_review_fix_settings(void)
{
    TEST_BEGIN();
    Settings s;
    config_default_settings(&s);
    ASSERT_EQ(s.paste_confirm, 1);
    ASSERT_EQ(s.open_session_manager_at_start, 1);   /* default on since 2026-12-05 */
    ASSERT_EQ(s.auto_connect, 0);                    /* security review M1: off */
    ASSERT_EQ(s.ai_policy_default.allowed, (int)CMD_READ);
    ASSERT_EQ(s.ai_policy_default.unattended, POLICY_NONE);
    TEST_END();
}

int test_config_validate_review_fix_settings_clamp(void)
{
    TEST_BEGIN();
    Settings s;
    config_default_settings(&s);

    s.paste_confirm = 7;
    s.open_session_manager_at_start = -3;
    s.ai_policy_default.allowed = 42;
    s.ai_policy_default.unattended = 42;
    settings_validate(&s);
    ASSERT_EQ(s.paste_confirm, 1);
    ASSERT_EQ(s.open_session_manager_at_start, 1);
    ASSERT_EQ(s.ai_policy_default.allowed, (int)CMD_CRITICAL);
    ASSERT_EQ(s.ai_policy_default.unattended, (int)CMD_CRITICAL);

    s.paste_confirm = 0;
    s.open_session_manager_at_start = 0;
    s.ai_policy_default.allowed = -1;
    s.ai_policy_default.unattended = -9;
    settings_validate(&s);
    ASSERT_EQ(s.paste_confirm, 0);
    ASSERT_EQ(s.open_session_manager_at_start, 0);
    ASSERT_EQ(s.ai_policy_default.allowed, (int)CMD_READ);
    ASSERT_EQ(s.ai_policy_default.unattended, POLICY_NONE);

    /* The invariant survives validation: an unattended marker above the
     * ceiling comes down to it, and the ceiling is never raised. */
    s.ai_policy_default.allowed = CMD_SENSITIVE;
    s.ai_policy_default.unattended = CMD_CRITICAL;
    settings_validate(&s);
    ASSERT_EQ(s.ai_policy_default.allowed, (int)CMD_SENSITIVE);
    ASSERT_EQ(s.ai_policy_default.unattended, (int)CMD_SENSITIVE);

    /* A split marker rounds down to "button off"; a matched pair passes
     * through untouched (spec 2026-10-18 section 2). */
    s.ai_policy_default.allowed = CMD_WRITE;
    s.ai_policy_default.unattended = CMD_READ;
    settings_validate(&s);
    ASSERT_EQ(s.ai_policy_default.allowed, (int)CMD_WRITE);
    ASSERT_EQ(s.ai_policy_default.unattended, POLICY_NONE);

    s.ai_policy_default.allowed = CMD_WRITE;
    s.ai_policy_default.unattended = CMD_WRITE;
    settings_validate(&s);
    ASSERT_EQ(s.ai_policy_default.allowed, (int)CMD_WRITE);
    ASSERT_EQ(s.ai_policy_default.unattended, (int)CMD_WRITE);
    TEST_END();
}

int test_config_roundtrip_review_fix_settings(void)
{
    TEST_BEGIN();
    Config *orig = config_new_default();
    ASSERT_NOT_NULL(orig);
    orig->settings.paste_confirm = 0;
    orig->settings.open_session_manager_at_start = 0;
    orig->settings.ai_policy_default.allowed = CMD_WRITE;
    orig->settings.ai_policy_default.unattended = CMD_WRITE;

    int rc = config_save(orig, TMP_CFG);
    ASSERT_EQ(rc, 0);

    Config *loaded = config_load(TMP_CFG);
    ASSERT_NOT_NULL(loaded);
    ASSERT_EQ(loaded->settings.paste_confirm, 0);
    ASSERT_EQ(loaded->settings.open_session_manager_at_start, 0);
    ASSERT_EQ(loaded->settings.ai_policy_default.allowed, (int)CMD_WRITE);
    ASSERT_EQ(loaded->settings.ai_policy_default.unattended, (int)CMD_WRITE);

    config_free(orig);
    config_free(loaded);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_load_legacy_no_review_fix_settings(void)
{
    TEST_BEGIN();
    /* A config written before these fields existed must default them. */
    FILE *f = test_fopen_private(TMP_CFG);
    ASSERT_NOT_NULL(f);
    fputs("{\"settings\": {\"font\": \"Consolas\"}, \"profiles\": []}", f);
    fclose(f);

    Config *cfg = config_load(TMP_CFG);
    ASSERT_NOT_NULL(cfg);
    ASSERT_EQ(cfg->settings.paste_confirm, 1);
    ASSERT_EQ(cfg->settings.open_session_manager_at_start, 1);
    ASSERT_EQ(cfg->settings.ai_policy_default.allowed, (int)CMD_READ);
    ASSERT_EQ(cfg->settings.ai_policy_default.unattended, POLICY_NONE);
    config_free(cfg);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_load_ignores_old_auto_approve_all_key(void)
{
    TEST_BEGIN();
    /* The oldest boolean key is dropped with no migration: a config file
     * that still has it must fall back to the default policy, not
     * read/coerce the stale key into a permissive one. */
    FILE *f = test_fopen_private(TMP_CFG);
    ASSERT_NOT_NULL(f);
    fputs("{\"settings\": {\"font\": \"Consolas\", "
          "\"ai_auto_approve_all\": true}, \"profiles\": []}", f);
    fclose(f);

    Config *cfg = config_load(TMP_CFG);
    ASSERT_NOT_NULL(cfg);
    ASSERT_EQ(cfg->settings.ai_policy_default.allowed, (int)CMD_READ);
    ASSERT_EQ(cfg->settings.ai_policy_default.unattended, POLICY_NONE);
    config_free(cfg);
    remove(TMP_CFG);
    TEST_END();
}

/* ============================================================
 * ai_policy_default: the one policy key, and migration from the two
 * settings it replaces
 * (2026-09-11-status-policy-control-design.md section 6)
 * ============================================================ */

int test_config_policy_token_round_trips_every_pair(void)
{
    TEST_BEGIN();
    /* All 14 (allowed, unattended) pairs save and load; the 8 legal ones
     * come back unchanged and the 6 split ones come back with the button
     * off (spec 2026-10-18 section 2). */
    int pairs = 0;
    for (int a = 0; a < POLICY_STOP_COUNT; a++) {
        for (int u = POLICY_NONE; u <= a; u++) {
            Config *orig = config_new_default();
            ASSERT_NOT_NULL(orig);
            orig->settings.ai_policy_default.allowed = a;
            orig->settings.ai_policy_default.unattended = u;

            int rc = config_save(orig, TMP_CFG);
            ASSERT_EQ(rc, 0);

            Config *loaded = config_load(TMP_CFG);
            ASSERT_NOT_NULL(loaded);
            int want_u = (u == POLICY_NONE || u == a) ? u : POLICY_NONE;
            if (loaded->settings.ai_policy_default.allowed != a ||
                loaded->settings.ai_policy_default.unattended != want_u) {
                printf("  {%d,%d} round-tripped as {%d,%d}, expected {%d,%d}\n", a, u,
                       loaded->settings.ai_policy_default.allowed,
                       loaded->settings.ai_policy_default.unattended, a, want_u);
                _tf_local_fail = 1;
            }
            config_free(orig);
            config_free(loaded);
            remove(TMP_CFG);
            pairs++;
        }
    }
    ASSERT_EQ(pairs, 14);
    TEST_END();
}

int test_config_save_writes_policy_key_and_neither_old_key(void)
{
    TEST_BEGIN();
    Config *orig = config_new_default();
    ASSERT_NOT_NULL(orig);
    orig->settings.ai_policy_default.allowed = CMD_WRITE;
    orig->settings.ai_policy_default.unattended = CMD_WRITE;
    int rc = config_save(orig, TMP_CFG);
    ASSERT_EQ(rc, 0);

    FILE *f = fopen(TMP_CFG, "r");
    ASSERT_NOT_NULL(f);
    char buf[8192];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    buf[n] = '\0';
    fclose(f);

    ASSERT_TRUE(strstr(buf, "\"ai_policy_default\": \"write/write\"") != NULL);
    /* Neither superseded key is written back. */
    ASSERT_NULL(strstr(buf, "ai_auto_approve_mode"));
    ASSERT_NULL(strstr(buf, "ai_auto_approve_default"));

    config_free(orig);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_load_migrates_v1_1_16_auto_approve_mode(void)
{
    TEST_BEGIN();
    /* A v1.1.16 config carries an auto-approve mode and no ceiling of its
     * own, because the old permit-write flag was per session and always
     * started off. So every mode migrates to ceiling `read`, and to
     * unattended `read` unless the mode was "off" -- READ was the only
     * category such a session could ever actually run unattended. Migrating
     * the mode's top category onto the new ceiling would start new sessions
     * MORE permissively than the same config starts them today, which a
     * migration must never do. */
    static const char *const modes[6] = {
        "off", "safe", "safe+unknown", "safe+write", "safe+unknown+write", "all"
    };
    for (int i = 0; i < 6; i++) {
        char json[256];
        snprintf(json, sizeof(json),
                 "{\"settings\": {\"font\": \"Consolas\", "
                 "\"ai_auto_approve_mode\": \"%s\"}, \"profiles\": []}", modes[i]);
        FILE *f = test_fopen_private(TMP_CFG);
        ASSERT_NOT_NULL(f);
        fputs(json, f);
        fclose(f);

        Config *cfg = config_load(TMP_CFG);
        ASSERT_NOT_NULL(cfg);
        int want_u = (i == 0) ? POLICY_NONE : (int)CMD_READ;
        if (cfg->settings.ai_policy_default.allowed != (int)CMD_READ ||
            cfg->settings.ai_policy_default.unattended != want_u) {
            printf("  \"%s\" -> {%d,%d}, expected {%d,%d}\n", modes[i],
                   cfg->settings.ai_policy_default.allowed,
                   cfg->settings.ai_policy_default.unattended,
                   (int)CMD_READ, want_u);
            _tf_local_fail = 1;
        }
        config_free(cfg);
        remove(TMP_CFG);
    }
    TEST_END();
}

int test_config_load_migrates_pre_v1_1_16_numeric_auto_approve(void)
{
    TEST_BEGIN();
    /* Older still: the numeric key, 0 = off and 1..3 = on at some level.
     * Same rule -- ceiling `read`, unattended `read` unless it was off.
     * An out-of-range number is treated as off, never as on. */
    static const int legacy[6]  = { 0, 1, 2, 3, 4, -1 };
    static const int want_on[6] = { 0, 1, 1, 1, 0,  0 };
    for (int i = 0; i < 6; i++) {
        char json[256];
        snprintf(json, sizeof(json),
                 "{\"settings\": {\"font\": \"Consolas\", "
                 "\"ai_auto_approve_default\": %d}, \"profiles\": []}", legacy[i]);
        FILE *f = test_fopen_private(TMP_CFG);
        ASSERT_NOT_NULL(f);
        fputs(json, f);
        fclose(f);

        Config *cfg = config_load(TMP_CFG);
        ASSERT_NOT_NULL(cfg);
        int want_u = want_on[i] ? (int)CMD_READ : POLICY_NONE;
        if (cfg->settings.ai_policy_default.allowed != (int)CMD_READ ||
            cfg->settings.ai_policy_default.unattended != want_u) {
            printf("  legacy %d -> {%d,%d}, expected {%d,%d}\n", legacy[i],
                   cfg->settings.ai_policy_default.allowed,
                   cfg->settings.ai_policy_default.unattended,
                   (int)CMD_READ, want_u);
            _tf_local_fail = 1;
        }
        config_free(cfg);
        remove(TMP_CFG);
    }
    TEST_END();
}

int test_config_load_policy_key_wins_over_both_old_keys(void)
{
    TEST_BEGIN();
    /* All three present: the new key is authoritative, and neither old key
     * is merged into it. */
    FILE *f = test_fopen_private(TMP_CFG);
    ASSERT_NOT_NULL(f);
    fputs("{\"settings\": {\"font\": \"Consolas\", "
          "\"ai_auto_approve_default\": 1, "
          "\"ai_auto_approve_mode\": \"all\", "
          "\"ai_policy_default\": \"write/write\"}, \"profiles\": []}", f);
    fclose(f);

    Config *cfg = config_load(TMP_CFG);
    ASSERT_NOT_NULL(cfg);
    ASSERT_EQ(cfg->settings.ai_policy_default.allowed, (int)CMD_WRITE);
    ASSERT_EQ(cfg->settings.ai_policy_default.unattended, (int)CMD_WRITE);
    config_free(cfg);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_load_garbage_policy_token_is_the_default(void)
{
    TEST_BEGIN();
    /* Garbage must fall back to read-only/nothing-unattended -- never to
     * something more permissive, and never leave the field uninitialised. */
    static const char *const bad[] = {
        "nonsense", "", "critical", "safe+write", "none/none", "critical/"
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        char json[256];
        snprintf(json, sizeof(json),
                 "{\"settings\": {\"font\": \"Consolas\", "
                 "\"ai_policy_default\": \"%s\"}, \"profiles\": []}", bad[i]);
        FILE *f = test_fopen_private(TMP_CFG);
        ASSERT_NOT_NULL(f);
        fputs(json, f);
        fclose(f);

        Config *cfg = config_load(TMP_CFG);
        ASSERT_NOT_NULL(cfg);
        if (cfg->settings.ai_policy_default.allowed != (int)CMD_READ ||
            cfg->settings.ai_policy_default.unattended != POLICY_NONE) {
            printf("  \"%s\" -> {%d,%d}\n", bad[i],
                   cfg->settings.ai_policy_default.allowed,
                   cfg->settings.ai_policy_default.unattended);
            _tf_local_fail = 1;
        }
        config_free(cfg);
        remove(TMP_CFG);
    }
    TEST_END();
}

int test_config_load_inverted_policy_token_clamps_down(void)
{
    TEST_BEGIN();
    /* A hand-edited config asking to run Critical unattended under a Write
     * ceiling gets the unattended marker clamped DOWN to the ceiling, not
     * the ceiling raised. */
    FILE *f = test_fopen_private(TMP_CFG);
    ASSERT_NOT_NULL(f);
    fputs("{\"settings\": {\"font\": \"Consolas\", "
          "\"ai_policy_default\": \"write/critical\"}, \"profiles\": []}", f);
    fclose(f);

    Config *cfg = config_load(TMP_CFG);
    ASSERT_NOT_NULL(cfg);
    ASSERT_EQ(cfg->settings.ai_policy_default.allowed, (int)CMD_WRITE);
    ASSERT_EQ(cfg->settings.ai_policy_default.unattended, (int)CMD_WRITE);
    config_free(cfg);
    remove(TMP_CFG);
    TEST_END();
}

/* ============================================================
 * ai_policy_default after the Auto-approve button
 * (2026-10-18-ai-auto-approve-button-design.md section 2)
 * ============================================================ */

static Config *load_policy_token(const char *token)
{
    char json[256];
    snprintf(json, sizeof(json),
             "{\"settings\": {\"font\": \"Consolas\", "
             "\"ai_policy_default\": \"%s\"}, \"profiles\": []}", token);
    FILE *f = test_fopen_private(TMP_CFG);
    if (!f) return NULL;
    fputs(json, f);
    fclose(f);
    return config_load(TMP_CFG);
}

int test_config_load_split_policy_token_turns_auto_off(void)
{
    TEST_BEGIN();
    Config *cfg = load_policy_token("write/read");   /* an older exe's split */
    ASSERT_NOT_NULL(cfg);
    if (cfg) {
        ASSERT_EQ(cfg->settings.ai_policy_default.allowed, (int)CMD_WRITE);
        ASSERT_EQ(cfg->settings.ai_policy_default.unattended, POLICY_NONE);
        config_free(cfg);
    }
    remove(TMP_CFG);
    TEST_END();
}

int test_config_load_matched_policy_token_is_auto_on(void)
{
    TEST_BEGIN();
    Config *cfg = load_policy_token("write/write");
    ASSERT_NOT_NULL(cfg);
    if (cfg) {
        ASSERT_EQ(cfg->settings.ai_policy_default.allowed, (int)CMD_WRITE);
        ASSERT_EQ(cfg->settings.ai_policy_default.unattended, (int)CMD_WRITE);
        config_free(cfg);
    }
    remove(TMP_CFG);
    TEST_END();
}

int test_config_load_read_none_policy_token_unchanged(void)
{
    TEST_BEGIN();
    Config *cfg = load_policy_token("read/none");
    ASSERT_NOT_NULL(cfg);
    if (cfg) {
        ASSERT_EQ(cfg->settings.ai_policy_default.allowed, (int)CMD_READ);
        ASSERT_EQ(cfg->settings.ai_policy_default.unattended, POLICY_NONE);
        config_free(cfg);
    }
    remove(TMP_CFG);
    TEST_END();
}

int test_config_save_after_load_writes_the_normalised_token(void)
{
    TEST_BEGIN();
    Config *cfg = load_policy_token("critical/sensitive");
    ASSERT_NOT_NULL(cfg);
    if (cfg) {
        ASSERT_EQ(config_save(cfg, TMP_CFG), 0);
        config_free(cfg);
        FILE *f = fopen(TMP_CFG, "r");
        ASSERT_NOT_NULL(f);
        if (f) {
            char buf[8192];
            size_t n = fread(buf, 1, sizeof(buf) - 1, f);
            buf[n] = '\0';
            fclose(f);
            ASSERT_TRUE(strstr(buf, "\"ai_policy_default\": \"critical/none\"") != NULL);
            ASSERT_NULL(strstr(buf, "critical/sensitive"));
        }
    }
    remove(TMP_CFG);
    TEST_END();
}

/* A config from before v1.3.57 calls the level Sensitive "unknown". It loads
 * as Sensitive, and every save writes the new word, which loads the same. */
int test_config_policy_old_level_word_loads_and_is_rewritten(void)
{
    TEST_BEGIN();
    static const struct { const char *old_tok; int unattended; const char *line; } rows[] = {
        { "unknown/none",    POLICY_NONE,   "\"ai_policy_default\": \"sensitive/none\"" },
        { "unknown/unknown", CMD_SENSITIVE, "\"ai_policy_default\": \"sensitive/sensitive\"" },
    };
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); i++) {
        Config *cfg = load_policy_token(rows[i].old_tok);
        ASSERT_NOT_NULL(cfg);
        if (!cfg) continue;
        ASSERT_EQ(cfg->settings.ai_policy_default.allowed, (int)CMD_SENSITIVE);
        ASSERT_EQ(cfg->settings.ai_policy_default.unattended, rows[i].unattended);
        ASSERT_EQ(config_save(cfg, TMP_CFG), 0);
        config_free(cfg);
        FILE *f = fopen(TMP_CFG, "r");
        ASSERT_NOT_NULL(f);
        if (f) {
            char buf[8192];
            size_t n = fread(buf, 1, sizeof(buf) - 1, f);
            buf[n] = '\0';
            fclose(f);
            ASSERT_TRUE(strstr(buf, rows[i].line) != NULL);
            ASSERT_NULL(strstr(buf, rows[i].old_tok));
        }
        cfg = config_load(TMP_CFG);
        ASSERT_NOT_NULL(cfg);
        if (!cfg) continue;
        ASSERT_EQ(cfg->settings.ai_policy_default.allowed, (int)CMD_SENSITIVE);
        ASSERT_EQ(cfg->settings.ai_policy_default.unattended, rows[i].unattended);
        config_free(cfg);
    }
    remove(TMP_CFG);
    TEST_END();
}

/* ============================================================
 * Profile platform (device platform setting, audit H2)
 * ============================================================ */

int test_config_profile_platform_missing_defaults_to_auto(void)
{
    TEST_BEGIN();
    /* A profile written before "platform" existed must default to "auto",
     * same as config_profile_new() does for a brand-new profile. */
    FILE *f = test_fopen_private(TMP_CFG);
    ASSERT_NOT_NULL(f);
    fputs("{\"settings\": {}, \"profiles\": ["
          "{\"name\": \"Old Box\", \"host\": \"old.example.com\"}"
          "]}", f);
    fclose(f);

    Config *cfg = config_load(TMP_CFG);
    ASSERT_NOT_NULL(cfg);
    ASSERT_EQ((int)vec_size(&cfg->profiles), 1);
    Profile *p = (Profile *)vec_get(&cfg->profiles, 0u);
    ASSERT_NOT_NULL(p);
    ASSERT_STR_EQ(p->platform, "auto");
    config_free(cfg);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_profile_platform_roundtrip(void)
{
    TEST_BEGIN();
    Config *orig = config_new_default();
    ASSERT_NOT_NULL(orig);

    Profile *p = config_profile_new();
    (void)snprintf(p->host,     sizeof(p->host),     "%s", "switch.example.com");
    (void)snprintf(p->platform, sizeof(p->platform), "%s", "cisco-nxos");
    vec_push(&orig->profiles, p);

    int rc = config_save(orig, TMP_CFG);
    ASSERT_EQ(rc, 0);

    Config *loaded = config_load(TMP_CFG);
    ASSERT_NOT_NULL(loaded);
    ASSERT_EQ((int)vec_size(&loaded->profiles), 1);

    Profile *lp = (Profile *)vec_get(&loaded->profiles, 0u);
    ASSERT_NOT_NULL(lp);
    ASSERT_STR_EQ(lp->platform, "cisco-nxos");

    config_free(orig);
    config_free(loaded);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_profile_platform_garbage_maps_unknown(void)
{
    TEST_BEGIN();
    Config *orig = config_new_default();
    ASSERT_NOT_NULL(orig);

    Profile *p = config_profile_new();
    (void)snprintf(p->host,     sizeof(p->host),     "%s", "mystery.example.com");
    (void)snprintf(p->platform, sizeof(p->platform), "%s", "not-a-real-platform");
    vec_push(&orig->profiles, p);

    int rc = config_save(orig, TMP_CFG);
    ASSERT_EQ(rc, 0);

    Config *loaded = config_load(TMP_CFG);
    ASSERT_NOT_NULL(loaded);
    Profile *lp = (Profile *)vec_get(&loaded->profiles, 0u);
    ASSERT_NOT_NULL(lp);
    /* Config storage doesn't validate -- the garbage string round-trips
     * as-is... */
    ASSERT_STR_EQ(lp->platform, "not-a-real-platform");
    /* ...but resolving it at connect time maps it safely to UNKNOWN rather
     * than mis-detecting some real platform. */
    ASSERT_EQ((int)cmd_platform_from_name(lp->platform), (int)CMD_PLATFORM_UNKNOWN);

    config_free(orig);
    config_free(loaded);
    remove(TMP_CFG);
    TEST_END();
}

/* ============================================================
 * Profile kind / shell (local shell design, section 5)
 * ============================================================ */

int test_config_profile_new_defaults_kind_ssh_shell_empty(void)
{
    TEST_BEGIN();
    Profile *p = config_profile_new();
    ASSERT_NOT_NULL(p);
    ASSERT_STR_EQ(p->kind, "ssh");
    ASSERT_STR_EQ(p->shell, "");
    config_profile_free(p);
    TEST_END();
}

int test_config_profile_kind_missing_defaults_to_ssh(void)
{
    TEST_BEGIN();
    FILE *f = test_fopen_private(TMP_CFG);
    ASSERT_NOT_NULL(f);
    fputs("{\"settings\": {}, \"profiles\": ["
          "{\"name\": \"Old Box\", \"host\": \"old.example.com\"}"
          "]}", f);
    fclose(f);

    Config *cfg = config_load(TMP_CFG);
    ASSERT_NOT_NULL(cfg);
    ASSERT_EQ((int)vec_size(&cfg->profiles), 1);
    Profile *p = (Profile *)vec_get(&cfg->profiles, 0u);
    ASSERT_NOT_NULL(p);
    ASSERT_STR_EQ(p->kind, "ssh");
    config_free(cfg);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_profile_kind_local_allows_empty_host_user_password(void)
{
    TEST_BEGIN();
    FILE *f = test_fopen_private(TMP_CFG);
    ASSERT_NOT_NULL(f);
    fputs("{\"settings\": {}, \"profiles\": ["
          "{\"name\": \"Local shell\", \"kind\": \"local\", "
          "\"host\": \"\", \"username\": \"\", \"password\": \"\"}"
          "]}", f);
    fclose(f);

    Config *cfg = config_load(TMP_CFG);
    ASSERT_NOT_NULL(cfg);
    ASSERT_EQ((int)vec_size(&cfg->profiles), 1);
    Profile *p = (Profile *)vec_get(&cfg->profiles, 0u);
    ASSERT_NOT_NULL(p);
    ASSERT_STR_EQ(p->kind, "local");
    ASSERT_STR_EQ(p->host, "");
    ASSERT_STR_EQ(p->username, "");
    ASSERT_STR_EQ(p->password, "");
    config_free(cfg);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_profile_shell_roundtrip_with_backslashes_and_spaces(void)
{
    TEST_BEGIN();
    Config *orig = config_new_default();
    ASSERT_NOT_NULL(orig);

    Profile *p = config_profile_new();
    (void)snprintf(p->name, sizeof(p->name), "%s", "Local shell");
    (void)snprintf(p->kind, sizeof(p->kind), "%s", "local");
    (void)snprintf(p->shell, sizeof(p->shell), "%s",
                   "C:\\Program Files\\Git\\bin\\bash.exe --login -i");
    vec_push(&orig->profiles, p);

    int rc = config_save(orig, TMP_CFG);
    ASSERT_EQ(rc, 0);

    Config *loaded = config_load(TMP_CFG);
    ASSERT_NOT_NULL(loaded);
    ASSERT_EQ((int)vec_size(&loaded->profiles), 1);
    Profile *lp = (Profile *)vec_get(&loaded->profiles, 0u);
    ASSERT_NOT_NULL(lp);
    ASSERT_STR_EQ(lp->shell, "C:\\Program Files\\Git\\bin\\bash.exe --login -i");

    config_free(orig);
    config_free(loaded);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_profile_kind_shell_roundtrip_multiple_profiles(void)
{
    TEST_BEGIN();
    Config *orig = config_new_default();
    ASSERT_NOT_NULL(orig);

    Profile *a = config_profile_new();
    (void)snprintf(a->name, sizeof(a->name), "%s", "Server A");
    (void)snprintf(a->host, sizeof(a->host), "%s", "a.example.com");
    vec_push(&orig->profiles, a);

    Profile *b = config_profile_new();
    (void)snprintf(b->name, sizeof(b->name), "%s", "Local shell");
    (void)snprintf(b->kind, sizeof(b->kind), "%s", "local");
    (void)snprintf(b->shell, sizeof(b->shell), "%s", "/bin/zsh -l");
    vec_push(&orig->profiles, b);

    Profile *c = config_profile_new();
    (void)snprintf(c->name, sizeof(c->name), "%s", "Server C");
    (void)snprintf(c->host, sizeof(c->host), "%s", "c.example.com");
    vec_push(&orig->profiles, c);

    int rc = config_save(orig, TMP_CFG);
    ASSERT_EQ(rc, 0);

    Config *loaded = config_load(TMP_CFG);
    ASSERT_NOT_NULL(loaded);
    ASSERT_EQ((int)vec_size(&loaded->profiles), 3);

    Profile *la = (Profile *)vec_get(&loaded->profiles, 0u);
    Profile *lb = (Profile *)vec_get(&loaded->profiles, 1u);
    Profile *lc = (Profile *)vec_get(&loaded->profiles, 2u);
    ASSERT_NOT_NULL(la);
    ASSERT_NOT_NULL(lb);
    ASSERT_NOT_NULL(lc);
    ASSERT_STR_EQ(la->kind, "ssh");
    ASSERT_STR_EQ(la->shell, "");
    ASSERT_STR_EQ(lb->kind, "local");
    ASSERT_STR_EQ(lb->shell, "/bin/zsh -l");
    ASSERT_STR_EQ(lc->kind, "ssh");
    ASSERT_STR_EQ(lc->shell, "");

    config_free(orig);
    config_free(loaded);
    remove(TMP_CFG);
    TEST_END();
}

/* ============================================================
 * config_ensure_local_profile
 * ============================================================ */

int test_config_ensure_local_profile_inserts_when_absent(void)
{
    TEST_BEGIN();
    Config *cfg = config_new_default();
    ASSERT_NOT_NULL(cfg);
    Profile *first = config_profile_new();
    (void)snprintf(first->name, sizeof(first->name), "%s", "Server A");
    (void)snprintf(first->host, sizeof(first->host), "%s", "a.example.com");
    vec_push(&cfg->profiles, first);

    int rc = config_ensure_local_profile(cfg);
    ASSERT_EQ(rc, 1);
    ASSERT_EQ((int)vec_size(&cfg->profiles), 2);

    Profile *p0 = (Profile *)vec_get(&cfg->profiles, 0u);
    ASSERT_NOT_NULL(p0);
    ASSERT_STR_EQ(p0->name, "Local shell");
    ASSERT_STR_EQ(p0->kind, "local");
    ASSERT_STR_EQ(p0->shell, "");

    Profile *p1 = (Profile *)vec_get(&cfg->profiles, 1u);
    ASSERT_EQ(p1, first);
    ASSERT_STR_EQ(p1->name, "Server A");

    config_free(cfg);
    TEST_END();
}

int test_config_ensure_local_profile_second_call_is_noop(void)
{
    TEST_BEGIN();
    Config *cfg = config_new_default();
    ASSERT_NOT_NULL(cfg);

    ASSERT_EQ(config_ensure_local_profile(cfg), 1);
    ASSERT_EQ((int)vec_size(&cfg->profiles), 1);
    ASSERT_EQ(config_ensure_local_profile(cfg), 0);
    ASSERT_EQ((int)vec_size(&cfg->profiles), 1);

    config_free(cfg);
    TEST_END();
}

int test_config_ensure_local_profile_noop_when_local_already_first(void)
{
    TEST_BEGIN();
    Config *cfg = config_new_default();
    ASSERT_NOT_NULL(cfg);
    Profile *local = config_profile_new();
    (void)snprintf(local->name, sizeof(local->name), "%s", "Local shell");
    (void)snprintf(local->kind, sizeof(local->kind), "%s", "local");
    vec_push(&cfg->profiles, local);

    int rc = config_ensure_local_profile(cfg);
    ASSERT_EQ(rc, 0);
    ASSERT_EQ((int)vec_size(&cfg->profiles), 1);

    config_free(cfg);
    TEST_END();
}

int test_config_ensure_local_profile_noop_when_local_at_end(void)
{
    TEST_BEGIN();
    Config *cfg = config_new_default();
    ASSERT_NOT_NULL(cfg);
    Profile *a = config_profile_new();
    (void)snprintf(a->name, sizeof(a->name), "%s", "Server A");
    vec_push(&cfg->profiles, a);
    Profile *local = config_profile_new();
    (void)snprintf(local->name, sizeof(local->name), "%s", "My Terminal");
    (void)snprintf(local->kind, sizeof(local->kind), "%s", "local");
    vec_push(&cfg->profiles, local);

    int rc = config_ensure_local_profile(cfg);
    ASSERT_EQ(rc, 0);
    ASSERT_EQ((int)vec_size(&cfg->profiles), 2);

    config_free(cfg);
    TEST_END();
}

int test_config_ensure_local_profile_null(void)
{
    TEST_BEGIN();
    int rc = config_ensure_local_profile(NULL);
    ASSERT_EQ(rc, 0);
    TEST_END();
}

int test_config_ensure_local_profile_survives_save_load_roundtrip(void)
{
    TEST_BEGIN();
    Config *cfg = config_new_default();
    ASSERT_NOT_NULL(cfg);
    Profile *a = config_profile_new();
    (void)snprintf(a->name, sizeof(a->name), "%s", "Server A");
    (void)snprintf(a->host, sizeof(a->host), "%s", "a.example.com");
    vec_push(&cfg->profiles, a);

    ASSERT_EQ(config_ensure_local_profile(cfg), 1);
    ASSERT_EQ(config_save(cfg, TMP_CFG), 0);
    config_free(cfg);

    Config *loaded = config_load(TMP_CFG);
    ASSERT_NOT_NULL(loaded);
    ASSERT_EQ((int)vec_size(&loaded->profiles), 2);
    Profile *lp0 = (Profile *)vec_get(&loaded->profiles, 0u);
    ASSERT_NOT_NULL(lp0);
    ASSERT_STR_EQ(lp0->name, "Local shell");
    ASSERT_STR_EQ(lp0->kind, "local");

    config_free(loaded);
    remove(TMP_CFG);
    TEST_END();
}

/* ============================================================
 * Secrets: DPAPI encryption, legacy migration, foreign-blob preservation
 *
 * All of these rely on the deterministic fake DPAPI backend that
 * tests/runner.c installs for the whole run (see tests/fake_dpapi.h) --
 * real DPAPI is per-user/per-machine state a test binary cannot control.
 * ============================================================ */

int test_config_password_dpapi_encrypted_on_disk(void)
{
    TEST_BEGIN();
    Config *cfg = config_new_default();
    Profile *p = config_profile_new();
    (void)snprintf(p->name, sizeof(p->name), "%s", "box1");
    (void)snprintf(p->host, sizeof(p->host), "%s", "example.com");
    (void)snprintf(p->password, sizeof(p->password), "%s", "hunter2");
    vec_push(&cfg->profiles, p);

    ASSERT_EQ(config_save(cfg, TMP_CFG), 0);

    FILE *f = fopen(TMP_CFG, "r");
    ASSERT_NOT_NULL(f);
    char raw[4096];
    size_t n = fread(raw, 1, sizeof(raw) - 1, f);
    raw[n] = '\0';
    fclose(f);

    ASSERT_TRUE(strstr(raw, "hunter2") == NULL);
    ASSERT_TRUE(strstr(raw, "$dpapi$v1$") != NULL);
    ASSERT_TRUE(strstr(raw, "$aes256gcm$v1$") == NULL);

    Config *loaded = config_load(TMP_CFG);
    ASSERT_NOT_NULL(loaded);
    ASSERT_EQ((int)vec_size(&loaded->profiles), 1);
    Profile *lp = (Profile *)vec_get(&loaded->profiles, 0);
    ASSERT_NOT_NULL(lp);
    ASSERT_STR_EQ(lp->password, "hunter2");
    ASSERT_STR_EQ(lp->password_enc_preserved, "");
    config_free(loaded);

    config_free(cfg);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_ai_key_foreign_blob_preserved_through_load_save(void)
{
    TEST_BEGIN();
    fake_dpapi_set_identity(0x11);
    char enc[256];
    ASSERT_EQ(crypto_encrypt_dpapi("my-api-key", enc, sizeof(enc)), CRYPTO_OK);

    char json[1024];
    (void)snprintf(json, sizeof(json),
             "{\"settings\": {\"font\": \"Consolas\", \"ai_api_key\": \"%s\"}, "
             "\"profiles\": []}", enc);
    FILE *f = test_fopen_private(TMP_CFG);
    ASSERT_NOT_NULL(f);
    fputs(json, f);
    fclose(f);

    /* Switch identity: simulates the config file arriving on another
     * PC/user, where this blob cannot be decrypted. */
    fake_dpapi_set_identity(0x22);
    Config *cfg = config_load(TMP_CFG);
    ASSERT_NOT_NULL(cfg);
    ASSERT_STR_EQ(cfg->settings.ai_api_key, "");
    ASSERT_STR_EQ(cfg->settings.ai_api_key_enc_preserved, enc);

    ASSERT_EQ(config_save(cfg, TMP_CFG), 0);
    config_free(cfg);

    /* The file on disk must carry the original blob byte-for-byte -- not
     * re-encrypted, not dropped. */
    FILE *rf = fopen(TMP_CFG, "r");
    ASSERT_NOT_NULL(rf);
    char raw[4096];
    size_t n = fread(raw, 1, sizeof(raw) - 1, rf);
    raw[n] = '\0';
    fclose(rf);
    ASSERT_TRUE(strstr(raw, enc) != NULL);

    /* Switch back to the original identity: the preserved blob still
     * decrypts -- moving the config back to its original PC/user works. */
    fake_dpapi_set_identity(0x11);
    Config *cfg2 = config_load(TMP_CFG);
    ASSERT_NOT_NULL(cfg2);
    ASSERT_STR_EQ(cfg2->settings.ai_api_key, "my-api-key");
    config_free(cfg2);

    fake_dpapi_set_identity(0x42); /* restore default identity */
    remove(TMP_CFG);
    TEST_END();
}

int test_config_new_password_replaces_preserved_blob(void)
{
    TEST_BEGIN();
    fake_dpapi_set_identity(0x11);
    char enc[256];
    ASSERT_EQ(crypto_encrypt_dpapi("old-pw", enc, sizeof(enc)), CRYPTO_OK);

    char json[1024];
    (void)snprintf(json, sizeof(json),
             "{\"settings\": {\"font\": \"Consolas\"}, \"profiles\": ["
             "{\"name\": \"box1\", \"host\": \"example.com\", \"password\": \"%s\"}"
             "]}", enc);
    FILE *f = test_fopen_private(TMP_CFG);
    ASSERT_NOT_NULL(f);
    fputs(json, f);
    fclose(f);

    fake_dpapi_set_identity(0x22); /* foreign: cannot decrypt old-pw */
    Config *cfg = config_load(TMP_CFG);
    ASSERT_NOT_NULL(cfg);
    Profile *p = (Profile *)vec_get(&cfg->profiles, 0);
    ASSERT_NOT_NULL(p);
    ASSERT_STR_EQ(p->password, "");
    ASSERT_STR_EQ(p->password_enc_preserved, enc);

    /* The user enters a brand-new password. */
    (void)snprintf(p->password, sizeof(p->password), "%s", "new-pw");
    ASSERT_EQ(config_save(cfg, TMP_CFG), 0);
    config_free(cfg);

    /* Reload (still under the identity foreign to the OLD blob): the new
     * password decrypts, and the old blob is gone -- not written back. */
    Config *reloaded = config_load(TMP_CFG);
    ASSERT_NOT_NULL(reloaded);
    Profile *rp = (Profile *)vec_get(&reloaded->profiles, 0);
    ASSERT_NOT_NULL(rp);
    ASSERT_STR_EQ(rp->password, "new-pw");
    ASSERT_STR_EQ(rp->password_enc_preserved, "");
    config_free(reloaded);

    fake_dpapi_set_identity(0x42);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_cleared_password_drops_blob(void)
{
    TEST_BEGIN();
    Config *cfg = config_new_default();
    Profile *p = config_profile_new();
    (void)snprintf(p->name, sizeof(p->name), "%s", "box1");
    (void)snprintf(p->host, sizeof(p->host), "%s", "example.com");
    (void)snprintf(p->password, sizeof(p->password), "%s", "hunter2");
    vec_push(&cfg->profiles, p);
    ASSERT_EQ(config_save(cfg, TMP_CFG), 0);
    config_free(cfg);

    Config *loaded = config_load(TMP_CFG);
    ASSERT_NOT_NULL(loaded);
    Profile *lp = (Profile *)vec_get(&loaded->profiles, 0);
    ASSERT_NOT_NULL(lp);
    ASSERT_STR_EQ(lp->password, "hunter2");

    /* The user clears the password field (as session_manager.c's form_read
     * would leave pr->password) and saves. */
    lp->password[0] = '\0';
    ASSERT_EQ(config_save(loaded, TMP_CFG), 0);
    config_free(loaded);

    FILE *rf = fopen(TMP_CFG, "r");
    ASSERT_NOT_NULL(rf);
    char raw[4096];
    size_t n = fread(raw, 1, sizeof(raw) - 1, rf);
    raw[n] = '\0';
    fclose(rf);
    ASSERT_TRUE(strstr(raw, "$dpapi$v1$") == NULL);
    ASSERT_TRUE(strstr(raw, "\"password\": \"\"") != NULL);

    Config *reloaded = config_load(TMP_CFG);
    ASSERT_NOT_NULL(reloaded);
    Profile *rp = (Profile *)vec_get(&reloaded->profiles, 0);
    ASSERT_NOT_NULL(rp);
    ASSERT_STR_EQ(rp->password, "");
    ASSERT_STR_EQ(rp->password_enc_preserved, "");
    config_free(reloaded);

    remove(TMP_CFG);
    TEST_END();
}

int test_config_password_legacy_migrates_to_dpapi_on_save(void)
{
    TEST_BEGIN();
    char legacy[600];
    ASSERT_EQ(crypto_encrypt("legacy-pw", legacy, sizeof(legacy)), CRYPTO_OK);
    ASSERT_TRUE(strncmp(legacy, CRYPTO_ENC_PREFIX, strlen(CRYPTO_ENC_PREFIX)) == 0);

    char json[1024];
    (void)snprintf(json, sizeof(json),
             "{\"settings\": {\"font\": \"Consolas\"}, \"profiles\": ["
             "{\"name\": \"box1\", \"host\": \"example.com\", \"password\": \"%s\"}"
             "]}", legacy);
    FILE *f = test_fopen_private(TMP_CFG);
    ASSERT_NOT_NULL(f);
    fputs(json, f);
    fclose(f);

    Config *cfg = config_load(TMP_CFG);
    ASSERT_NOT_NULL(cfg);
    ASSERT_EQ((int)vec_size(&cfg->profiles), 1);
    Profile *p = (Profile *)vec_get(&cfg->profiles, 0);
    ASSERT_NOT_NULL(p);
    ASSERT_STR_EQ(p->password, "legacy-pw");
    config_free(cfg);

    /* config_load() must have re-saved once on its own: the file should
     * now carry the DPAPI prefix, and the legacy one must be gone. */
    FILE *rf = fopen(TMP_CFG, "r");
    ASSERT_NOT_NULL(rf);
    char raw[4096];
    size_t n = fread(raw, 1, sizeof(raw) - 1, rf);
    raw[n] = '\0';
    fclose(rf);
    ASSERT_TRUE(strstr(raw, "$dpapi$v1$") != NULL);
    ASSERT_TRUE(strstr(raw, "$aes256gcm$v1$") == NULL);

    Config *reloaded = config_load(TMP_CFG);
    ASSERT_NOT_NULL(reloaded);
    Profile *rp = (Profile *)vec_get(&reloaded->profiles, 0);
    ASSERT_NOT_NULL(rp);
    ASSERT_STR_EQ(rp->password, "legacy-pw");
    config_free(reloaded);

    remove(TMP_CFG);
    TEST_END();
}

int test_config_garbage_password_blob_does_not_crash_and_is_preserved(void)
{
    TEST_BEGIN();
    const char *garbage = "$dpapi$v1$!!!not-base64-and-also-way-too-short";
    char json[512];
    (void)snprintf(json, sizeof(json),
             "{\"settings\": {\"font\": \"Consolas\"}, \"profiles\": ["
             "{\"name\": \"box1\", \"host\": \"example.com\", \"password\": \"%s\"}"
             "]}", garbage);
    FILE *f = test_fopen_private(TMP_CFG);
    ASSERT_NOT_NULL(f);
    fputs(json, f);
    fclose(f);

    Config *cfg = config_load(TMP_CFG);
    ASSERT_NOT_NULL(cfg);
    Profile *p = (Profile *)vec_get(&cfg->profiles, 0);
    ASSERT_NOT_NULL(p);
    ASSERT_STR_EQ(p->password, "");
    ASSERT_STR_EQ(p->password_enc_preserved, garbage);

    ASSERT_EQ(config_save(cfg, TMP_CFG), 0);
    config_free(cfg);

    Config *reloaded = config_load(TMP_CFG);
    ASSERT_NOT_NULL(reloaded);
    Profile *rp = (Profile *)vec_get(&reloaded->profiles, 0);
    ASSERT_NOT_NULL(rp);
    ASSERT_STR_EQ(rp->password, "");
    ASSERT_STR_EQ(rp->password_enc_preserved, garbage);
    config_free(reloaded);

    remove(TMP_CFG);
    TEST_END();
}

int test_config_empty_password_writes_empty_no_prefix(void)
{
    TEST_BEGIN();
    Config *cfg = config_new_default();
    Profile *p = config_profile_new();
    (void)snprintf(p->name, sizeof(p->name), "%s", "box1");
    (void)snprintf(p->host, sizeof(p->host), "%s", "example.com");
    /* password left empty */
    vec_push(&cfg->profiles, p);
    ASSERT_EQ(config_save(cfg, TMP_CFG), 0);

    FILE *rf = fopen(TMP_CFG, "r");
    ASSERT_NOT_NULL(rf);
    char raw[4096];
    size_t n = fread(raw, 1, sizeof(raw) - 1, rf);
    raw[n] = '\0';
    fclose(rf);
    ASSERT_TRUE(strstr(raw, "$dpapi$v1$") == NULL);
    ASSERT_TRUE(strstr(raw, "\"password\": \"\"") != NULL);

    config_free(cfg);
    remove(TMP_CFG);
    TEST_END();
}

/* ============================================================
 * M-2: a DPAPI encrypt failure at save time must abort the save --
 * never write "" and wipe the secret.
 * ============================================================ */

int test_config_save_aborts_when_dpapi_encrypt_fails(void)
{
    TEST_BEGIN();
    remove(TMP_CFG);

    Config *cfg = config_new_default();
    Profile *p = config_profile_new();
    (void)snprintf(p->name, sizeof(p->name), "%s", "box1");
    (void)snprintf(p->host, sizeof(p->host), "%s", "example.com");
    (void)snprintf(p->password, sizeof(p->password), "%s", "hunter2");
    vec_push(&cfg->profiles, p);

    fake_dpapi_set_fail_protect(1);
    int rc = config_save(cfg, TMP_CFG);
    fake_dpapi_set_fail_protect(0);

    ASSERT_TRUE(rc != 0);
    /* The save must have aborted before ever opening the temp file --
     * neither the real config nor a stray ".tmp" exists. */
    FILE *f = fopen(TMP_CFG, "r");
    ASSERT_NULL(f);
    char tmp_path[300];
    (void)snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", TMP_CFG);
    FILE *tf = fopen(tmp_path, "r");
    ASSERT_NULL(tf);

    config_free(cfg);
    TEST_END();
}

int test_config_ai_key_save_aborts_when_dpapi_encrypt_fails(void)
{
    TEST_BEGIN();
    remove(TMP_CFG);

    Config *cfg = config_new_default();
    (void)snprintf(cfg->settings.ai_api_key, sizeof(cfg->settings.ai_api_key),
                    "%s", "sk-secret");

    fake_dpapi_set_fail_protect(1);
    int rc = config_save(cfg, TMP_CFG);
    fake_dpapi_set_fail_protect(0);

    ASSERT_TRUE(rc != 0);
    FILE *f = fopen(TMP_CFG, "r");
    ASSERT_NULL(f);

    config_free(cfg);
    TEST_END();
}

int test_config_migration_resave_failure_leaves_file_untouched(void)
{
    TEST_BEGIN();
    char legacy[600];
    ASSERT_EQ(crypto_encrypt("legacy-pw", legacy, sizeof(legacy)), CRYPTO_OK);

    char json[1024];
    (void)snprintf(json, sizeof(json),
             "{\"settings\": {\"font\": \"Consolas\"}, \"profiles\": ["
             "{\"name\": \"box1\", \"host\": \"example.com\", \"password\": \"%s\"}"
             "]}", legacy);
    FILE *f = test_fopen_private(TMP_CFG);
    ASSERT_NOT_NULL(f);
    fputs(json, f);
    fclose(f);

    /* config_load() must try its automatic migration re-save, have it fail,
     * and simply skip it -- not crash, and not corrupt the file it could
     * not rewrite. */
    fake_dpapi_set_fail_protect(1);
    Config *cfg = config_load(TMP_CFG);
    fake_dpapi_set_fail_protect(0);

    ASSERT_NOT_NULL(cfg);
    Profile *p = (Profile *)vec_get(&cfg->profiles, 0);
    ASSERT_NOT_NULL(p);
    ASSERT_STR_EQ(p->password, "legacy-pw");
    config_free(cfg);

    /* The file on disk must be exactly as it was: still the legacy blob,
     * not wiped, not partially rewritten. */
    FILE *rf = fopen(TMP_CFG, "r");
    ASSERT_NOT_NULL(rf);
    char raw[4096];
    size_t n = fread(raw, 1, sizeof(raw) - 1, rf);
    raw[n] = '\0';
    fclose(rf);
    ASSERT_TRUE(strstr(raw, legacy) != NULL);

    /* And now that DPAPI works again, a normal load does migrate it. */
    Config *reloaded = config_load(TMP_CFG);
    ASSERT_NOT_NULL(reloaded);
    FILE *rf2 = fopen(TMP_CFG, "r");
    ASSERT_NOT_NULL(rf2);
    char raw2[4096];
    size_t n2 = fread(raw2, 1, sizeof(raw2) - 1, rf2);
    raw2[n2] = '\0';
    fclose(rf2);
    ASSERT_TRUE(strstr(raw2, "$aes256gcm$v1$") == NULL);
    ASSERT_TRUE(strstr(raw2, "$dpapi$v1$") != NULL);
    config_free(reloaded);

    remove(TMP_CFG);
    TEST_END();
}

/* ============================================================
 * M-3: a bare (unencrypted) secret must be flagged for migration too,
 * same as a decrypted legacy blob -- not left in the clear.
 * ============================================================ */

int test_config_bare_plaintext_password_migrates_on_load(void)
{
    TEST_BEGIN();
    FILE *f = test_fopen_private(TMP_CFG);
    ASSERT_NOT_NULL(f);
    fputs(
        "{\"settings\": {\"font\": \"Consolas\"}, \"profiles\": ["
        "{\"name\": \"box1\", \"host\": \"example.com\", \"password\": \"plain-pw\"}"
        "]}", f);
    fclose(f);

    Config *cfg = config_load(TMP_CFG);
    ASSERT_NOT_NULL(cfg);
    Profile *p = (Profile *)vec_get(&cfg->profiles, 0);
    ASSERT_NOT_NULL(p);
    ASSERT_STR_EQ(p->password, "plain-pw");
    config_free(cfg);

    /* config_load() must have re-saved once on its own: the bare value is
     * gone from disk, replaced with a DPAPI-encrypted blob. */
    FILE *rf = fopen(TMP_CFG, "r");
    ASSERT_NOT_NULL(rf);
    char raw[4096];
    size_t n = fread(raw, 1, sizeof(raw) - 1, rf);
    raw[n] = '\0';
    fclose(rf);
    ASSERT_TRUE(strstr(raw, "plain-pw") == NULL);
    ASSERT_TRUE(strstr(raw, "$dpapi$v1$") != NULL);

    remove(TMP_CFG);
    TEST_END();
}

int test_config_bare_plaintext_ai_key_migrates_on_load(void)
{
    TEST_BEGIN();
    FILE *f = test_fopen_private(TMP_CFG);
    ASSERT_NOT_NULL(f);
    fputs(
        "{\"settings\": {\"font\": \"Consolas\", \"ai_api_key\": \"plain-key\"}, "
        "\"profiles\": []}", f);
    fclose(f);

    Config *cfg = config_load(TMP_CFG);
    ASSERT_NOT_NULL(cfg);
    ASSERT_STR_EQ(cfg->settings.ai_api_key, "plain-key");
    config_free(cfg);

    FILE *rf = fopen(TMP_CFG, "r");
    ASSERT_NOT_NULL(rf);
    char raw[4096];
    size_t n = fread(raw, 1, sizeof(raw) - 1, rf);
    raw[n] = '\0';
    fclose(rf);
    ASSERT_TRUE(strstr(raw, "plain-key") == NULL);
    ASSERT_TRUE(strstr(raw, "$dpapi$v1$") != NULL);

    remove(TMP_CFG);
    TEST_END();
}

/* ============================================================
 * L: a value shaped like an encrypted blob this build doesn't recognise
 * ("$name$vN$...") must be preserved verbatim, like a foreign/corrupt
 * blob -- never treated as plaintext and re-encrypted, which would
 * silently and permanently discard whatever program or future version
 * actually understands that format.
 * ============================================================ */

int test_config_unknown_blob_shape_preserved_not_reencrypted(void)
{
    TEST_BEGIN();
    FILE *f = test_fopen_private(TMP_CFG);
    ASSERT_NOT_NULL(f);
    fputs(
        "{\"settings\": {\"font\": \"Consolas\"}, \"profiles\": ["
        "{\"name\": \"box1\", \"host\": \"example.com\", "
        "\"password\": \"$futurefmt$v3$opaquepayload\"}"
        "]}", f);
    fclose(f);

    Config *cfg = config_load(TMP_CFG);
    ASSERT_NOT_NULL(cfg);
    Profile *p = (Profile *)vec_get(&cfg->profiles, 0);
    ASSERT_NOT_NULL(p);
    /* Not decrypted (this build doesn't know the format) -- plaintext
     * stays empty, exactly like an undecryptable DPAPI/legacy blob. */
    ASSERT_STR_EQ(p->password, "");
    ASSERT_STR_EQ(p->password_enc_preserved, "$futurefmt$v3$opaquepayload");
    config_free(cfg);

    remove(TMP_CFG);
    TEST_END();
}

int test_config_unknown_blob_shape_survives_a_save(void)
{
    TEST_BEGIN();
    /* The real-world consequence of the above: saving the config back
     * (nothing touched the password field) must write the foreign blob
     * back byte-for-byte, not something re-encrypted from an empty or
     * bogus plaintext. */
    FILE *f = test_fopen_private(TMP_CFG);
    ASSERT_NOT_NULL(f);
    fputs(
        "{\"settings\": {\"font\": \"Consolas\"}, \"profiles\": ["
        "{\"name\": \"box1\", \"host\": \"example.com\", "
        "\"password\": \"$futurefmt$v3$opaquepayload\"}"
        "]}", f);
    fclose(f);

    Config *cfg = config_load(TMP_CFG);
    ASSERT_NOT_NULL(cfg);
    ASSERT_EQ(config_save(cfg, TMP_CFG), 0);
    config_free(cfg);

    FILE *rf = fopen(TMP_CFG, "r");
    ASSERT_NOT_NULL(rf);
    char raw[4096];
    size_t n = fread(raw, 1, sizeof(raw) - 1, rf);
    raw[n] = '\0';
    fclose(rf);
    ASSERT_TRUE(strstr(raw, "$futurefmt$v3$opaquepayload") != NULL);

    remove(TMP_CFG);
    TEST_END();
}

int test_config_dollar_sign_password_still_plaintext(void)
{
    TEST_BEGIN();
    /* A password that merely starts with '$' but isn't shaped like
     * "$name$vN$..." (no second '$', or no "vN" after it) is an ordinary
     * plaintext password some user actually chose -- still migrated
     * (re-encrypted), same as any other bare value, not preserved as if it
     * were a foreign blob. */
    FILE *f = test_fopen_private(TMP_CFG);
    ASSERT_NOT_NULL(f);
    fputs(
        "{\"settings\": {\"font\": \"Consolas\"}, \"profiles\": ["
        "{\"name\": \"box1\", \"host\": \"example.com\", "
        "\"password\": \"$uper$ecret\"}"
        "]}", f);
    fclose(f);

    Config *cfg = config_load(TMP_CFG);
    ASSERT_NOT_NULL(cfg);
    Profile *p = (Profile *)vec_get(&cfg->profiles, 0);
    ASSERT_NOT_NULL(p);
    ASSERT_STR_EQ(p->password, "$uper$ecret");
    config_free(cfg);

    remove(TMP_CFG);
    test_config_remove_all_bad_backups();
    TEST_END();
}

/* ============================================================
 * M-4: entering a new secret value must drop any preserved foreign/
 * corrupt blob in memory, so a later clear-and-save doesn't resurrect it.
 * ============================================================ */

int test_config_secret_drop_stale_preserved_core(void)
{
    TEST_BEGIN();
    char preserved[CFG_BLOB_MAX];

    /* A non-empty new value drops the stale preserved blob. */
    (void)snprintf(preserved, sizeof(preserved), "%s", "$dpapi$v1$stale-blob");
    config_secret_drop_stale_preserved("new-value", preserved, sizeof(preserved));
    ASSERT_STR_EQ(preserved, "");

    /* An empty "new" value (nothing supplied) is a no-op. */
    (void)snprintf(preserved, sizeof(preserved), "%s", "$dpapi$v1$stale-blob");
    config_secret_drop_stale_preserved("", preserved, sizeof(preserved));
    ASSERT_STR_EQ(preserved, "$dpapi$v1$stale-blob");

    /* NULL plain is also a no-op, not a crash. */
    (void)snprintf(preserved, sizeof(preserved), "%s", "$dpapi$v1$stale-blob");
    config_secret_drop_stale_preserved(NULL, preserved, sizeof(preserved));
    ASSERT_STR_EQ(preserved, "$dpapi$v1$stale-blob");

    TEST_END();
}

/* Simulates session_manager.c's IDC_BTN_SAVE flow: an edited profile with a
 * preserved foreign blob gets a new password typed in, then (in the same
 * run, no reload) has that password cleared again -- the old blob must
 * NOT come back. */
int test_config_new_password_then_cleared_same_session_drops_blob(void)
{
    TEST_BEGIN();
    fake_dpapi_set_identity(0x11);
    char enc[256];
    ASSERT_EQ(crypto_encrypt_dpapi("old-pw", enc, sizeof(enc)), CRYPTO_OK);

    char json[1024];
    (void)snprintf(json, sizeof(json),
             "{\"settings\": {\"font\": \"Consolas\"}, \"profiles\": ["
             "{\"name\": \"box1\", \"host\": \"example.com\", \"password\": \"%s\"}"
             "]}", enc);
    FILE *f = test_fopen_private(TMP_CFG);
    ASSERT_NOT_NULL(f);
    fputs(json, f);
    fclose(f);

    fake_dpapi_set_identity(0x22); /* foreign: cannot decrypt old-pw */
    Config *cfg = config_load(TMP_CFG);
    ASSERT_NOT_NULL(cfg);
    Profile *p = (Profile *)vec_get(&cfg->profiles, 0);
    ASSERT_NOT_NULL(p);
    ASSERT_STR_EQ(p->password_enc_preserved, enc);

    /* Session 1: user types a new password. The session_manager.c/
     * settings.c fix drops the stale preserved blob at this point --
     * simulate that here at the core level. */
    (void)snprintf(p->password, sizeof(p->password), "%s", "new-pw");
    config_secret_drop_stale_preserved(p->password, p->password_enc_preserved,
                                        sizeof(p->password_enc_preserved));
    ASSERT_STR_EQ(p->password_enc_preserved, "");

    /* Session 2 (same run, no reload): user clears the password again. */
    p->password[0] = '\0';
    ASSERT_EQ(config_save(cfg, TMP_CFG), 0);
    config_free(cfg);

    /* The old foreign blob must not have resurfaced. */
    Config *reloaded = config_load(TMP_CFG);
    ASSERT_NOT_NULL(reloaded);
    Profile *rp = (Profile *)vec_get(&reloaded->profiles, 0);
    ASSERT_NOT_NULL(rp);
    ASSERT_STR_EQ(rp->password, "");
    ASSERT_STR_EQ(rp->password_enc_preserved, "");
    config_free(reloaded);

    fake_dpapi_set_identity(0x42);
    remove(TMP_CFG);
    TEST_END();
}

/* ============================================================
 * A preserved blob that doesn't fit the field must be dropped, not
 * truncated (which would silently corrupt it and write it back that way).
 * ============================================================ */

int test_config_oversized_preserved_blob_is_dropped_not_truncated(void)
{
    TEST_BEGIN();
    char oversized[1200];
    memcpy(oversized, "$dpapi$v1$", 10);
    memset(oversized + 10, 'A', sizeof(oversized) - 11u);
    oversized[sizeof(oversized) - 1u] = '\0';

    char json[2048];
    (void)snprintf(json, sizeof(json),
             "{\"settings\": {\"font\": \"Consolas\"}, \"profiles\": ["
             "{\"name\": \"box1\", \"host\": \"example.com\", \"password\": \"%s\"}"
             "]}", oversized);
    FILE *f = test_fopen_private(TMP_CFG);
    ASSERT_NOT_NULL(f);
    fputs(json, f);
    fclose(f);

    Config *cfg = config_load(TMP_CFG);
    ASSERT_NOT_NULL(cfg);
    Profile *p = (Profile *)vec_get(&cfg->profiles, 0);
    ASSERT_NOT_NULL(p);
    ASSERT_STR_EQ(p->password, "");
    /* Dropped, not a truncated (corrupt) copy of the oversized blob. */
    ASSERT_STR_EQ(p->password_enc_preserved, "");

    ASSERT_EQ(config_save(cfg, TMP_CFG), 0);
    config_free(cfg);

    FILE *rf = fopen(TMP_CFG, "r");
    ASSERT_NOT_NULL(rf);
    char raw[4096];
    size_t n = fread(raw, 1, sizeof(raw) - 1, rf);
    raw[n] = '\0';
    fclose(rf);
    ASSERT_TRUE(strstr(raw, "\"password\": \"\"") != NULL);

    remove(TMP_CFG);
    TEST_END();
}

/* ============================================================
 * A config file that fails to parse must be preserved under a
 * ".bad-<timestamp>" name, never silently destroyed by the caller's
 * fallback-to-defaults save.
 * ============================================================ */

int test_config_load_backs_up_unparseable_file(void)
{
    TEST_BEGIN();
    /* Start from a clean slate: other tests intentionally feed config_load()
     * unparseable content too and don't care about the resulting backup
     * (see test_config_load_invalid_json), which would otherwise make
     * "the latest backup" ambiguous here. */
    test_config_remove_all_bad_backups();

    FILE *f = test_fopen_private(TMP_CFG);
    ASSERT_NOT_NULL(f);
    fputs("this is not valid json at all {{{", f);
    fclose(f);

    Config *cfg = config_load(TMP_CFG);
    ASSERT_NULL(cfg);

    /* The original path no longer holds the bad content. */
    FILE *gone = fopen(TMP_CFG, "r");
    ASSERT_NULL(gone);

    /* Find the ".bad-<timestamp>" backup beside it, and check the original
     * content survived under the new name. */
    char backup_path[600];
    ASSERT_TRUE(test_config_find_latest_bad_backup(backup_path, sizeof(backup_path)));

    FILE *bf = fopen(backup_path, "r");
    ASSERT_NOT_NULL(bf);
    char raw[256];
    size_t n = fread(raw, 1, sizeof(raw) - 1, bf);
    raw[n] = '\0';
    fclose(bf);
    ASSERT_TRUE(strstr(raw, "this is not valid json") != NULL);

    test_config_remove_all_bad_backups();
    TEST_END();
}

int test_config_backup_unparseable_never_clobbers_same_second(void)
{
    TEST_BEGIN();
    /* M4: config_backup_unparseable_file() used to REPLACE_EXISTING onto a
     * plain "<path>.bad-<timestamp>" name, so a second unparseable load
     * within the same second silently destroyed the first backup. Two
     * loads back-to-back (whether or not they land in the same second --
     * either way each backup must survive) must leave BOTH backups behind,
     * never just one. */
    test_config_remove_all_bad_backups();

    FILE *f = test_fopen_private(TMP_CFG);
    ASSERT_NOT_NULL(f);
    fputs("first unparseable ((((", f);
    fclose(f);
    Config *cfg1 = config_load(TMP_CFG);
    ASSERT_NULL(cfg1);

    f = test_fopen_private(TMP_CFG);
    ASSERT_NOT_NULL(f);
    fputs("second unparseable ))))", f);
    fclose(f);
    Config *cfg2 = config_load(TMP_CFG);
    ASSERT_NULL(cfg2);

    DIR *d = opendir(TEST_TMP_DIR);
    ASSERT_NOT_NULL(d);
    int count = 0;
    char bad_prefix[300];
    (void)snprintf(bad_prefix, sizeof(bad_prefix), "%s", BAD_PREFIX_NAME);
    size_t bad_len = strlen(bad_prefix);
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strncmp(de->d_name, bad_prefix, bad_len) == 0) count++;
    }
    closedir(d);
    ASSERT_EQ(count, 2);

    test_config_remove_all_bad_backups();
    TEST_END();
}

/* ============================================================
 * config_load_ex(): M3 -- distinguishing "no file there" from "a file is
 * there but this process could not read it", so a caller never saves
 * defaults over a config it merely failed to open this run.
 * ============================================================ */

int test_config_load_ex_missing_reports_missing(void)
{
    TEST_BEGIN();
    ConfigLoadStatus st = CONFIG_LOAD_OK;
    Config *cfg = config_load_ex(TEST_TMP("nutshell_missing_xyz.json"), &st);
    ASSERT_NULL(cfg);
    ASSERT_EQ((int)st, (int)CONFIG_LOAD_MISSING);
    TEST_END();
}

int test_config_load_ex_null_path_reports_missing(void)
{
    TEST_BEGIN();
    ConfigLoadStatus st = CONFIG_LOAD_OK;
    Config *cfg = config_load_ex(NULL, &st);
    ASSERT_NULL(cfg);
    ASSERT_EQ((int)st, (int)CONFIG_LOAD_MISSING);
    TEST_END();
}

int test_config_load_ex_null_status_out_is_safe(void)
{
    TEST_BEGIN();
    Config *cfg = config_load_ex(TEST_TMP("nutshell_missing_xyz.json"), NULL);
    ASSERT_NULL(cfg);
    TEST_END();
}

int test_config_load_ex_valid_reports_ok(void)
{
    TEST_BEGIN();
    Config *saved = config_new_default();
    ASSERT_EQ(config_save(saved, TMP_CFG), 0);
    config_free(saved);

    ConfigLoadStatus st = CONFIG_LOAD_MISSING;
    Config *loaded = config_load_ex(TMP_CFG, &st);
    ASSERT_NOT_NULL(loaded);
    ASSERT_EQ((int)st, (int)CONFIG_LOAD_OK);
    config_free(loaded);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_load_ex_unparseable_reports_invalid(void)
{
    TEST_BEGIN();
    /* M4: the backup succeeded (this is a fresh, writable temp dir), so the
     * caller is told it's safe to save fresh defaults -- the original
     * survives under its ".bad-*" name either way. */
    test_config_remove_all_bad_backups();

    FILE *f = test_fopen_private(TMP_CFG);
    ASSERT_NOT_NULL(f);
    fputs("not json {{{", f);
    fclose(f);

    ConfigLoadStatus st = CONFIG_LOAD_OK;
    Config *cfg = config_load_ex(TMP_CFG, &st);
    ASSERT_NULL(cfg);
    ASSERT_EQ((int)st, (int)CONFIG_LOAD_INVALID);

    test_config_remove_all_bad_backups();
    TEST_END();
}

int test_config_load_ex_oversized_reports_unreadable(void)
{
    TEST_BEGIN();
    /* M3: bigger than the (raised, still generous) size limit -- reported
     * as UNREADABLE, not silently treated as if there were no file there at
     * all (which would let a caller save defaults right over it). */
    FILE *f = test_fopen_private(TMP_CFG);
    ASSERT_NOT_NULL(f);
    char chunk[65536];
    memset(chunk, 'a', sizeof(chunk));
    for (int i = 0; i < 129; i++) {
        ASSERT_EQ(fwrite(chunk, 1, sizeof(chunk), f), sizeof(chunk));
    }
    fclose(f);

    ConfigLoadStatus st = CONFIG_LOAD_OK;
    Config *cfg = config_load_ex(TMP_CFG, &st);
    ASSERT_NULL(cfg);
    ASSERT_EQ((int)st, (int)CONFIG_LOAD_UNREADABLE);

    remove(TMP_CFG);
    TEST_END();
}

/* ============================================================
 * config_fallback_path(): pure string helper for the absolute per-user
 * fallback location, used when the exe's own directory can't be found.
 * ============================================================ */

int test_config_fallback_path_core(void)
{
    TEST_BEGIN();
    char out[300];

    ASSERT_EQ(config_fallback_path("C:\\Users\\alice\\AppData\\Local", out, sizeof(out)), 1);
    ASSERT_STR_EQ(out, "C:\\Users\\alice\\AppData\\Local\\Nutshell\\nutshell.config");

    /* Empty or NULL local_appdata: refuse rather than build a bogus path
     * (the caller must fall back to refusing to save, never the CWD). */
    ASSERT_EQ(config_fallback_path("", out, sizeof(out)), 0);
    ASSERT_EQ(config_fallback_path(NULL, out, sizeof(out)), 0);

    /* Doesn't fit the output buffer: refuse rather than truncate into a
     * bogus (and possibly wrong-directory) path. */
    char tiny[8];
    ASSERT_EQ(config_fallback_path("C:\\Users\\alice\\AppData\\Local", tiny, sizeof(tiny)), 0);

    /* Forward-slash drive-absolute and UNC forms are still accepted. */
    ASSERT_EQ(config_fallback_path("C:/Users/alice/AppData/Local", out, sizeof(out)), 1);
    ASSERT_EQ(config_fallback_path("\\\\server\\share\\Local", out, sizeof(out)), 1);

    TEST_END();
}

int test_config_fallback_path_rejects_relative(void)
{
    TEST_BEGIN();
    /* L: a relative LOCALAPPDATA value (a hand-edited or hostile
     * environment) would make the "absolute, per-user" path this function
     * promises actually resolve against the current directory -- refuse
     * rather than silently build one. */
    char out[300];
    (void)snprintf(out, sizeof(out), "%s", "unset-before-call");

    ASSERT_EQ(config_fallback_path("AppData\\Local", out, sizeof(out)), 0);
    ASSERT_EQ(config_fallback_path(".\\AppData\\Local", out, sizeof(out)), 0);
    ASSERT_EQ(config_fallback_path("Local", out, sizeof(out)), 0);
    TEST_END();
}


int test_config_profile_kind_telnet_roundtrip_with_password(void)
{
    TEST_BEGIN();
    Config *orig = config_new_default();
    ASSERT_NOT_NULL(orig);
    Profile *p = config_profile_new();
    (void)snprintf(p->name, sizeof(p->name), "%s", "Switch");
    (void)snprintf(p->kind, sizeof(p->kind), "%s", "telnet");
    (void)snprintf(p->host, sizeof(p->host), "%s", "192.168.1.1");
    p->port = 23;
    (void)snprintf(p->username, sizeof(p->username), "%s", "admin");
    (void)snprintf(p->password, sizeof(p->password), "%s", "pw");
    vec_push(&orig->profiles, p);
    ASSERT_EQ(config_save(orig, TMP_CFG), 0);

    FILE *f = fopen(TMP_CFG, "r");
    ASSERT_NOT_NULL(f);
    char raw[8192];
    size_t n = fread(raw, 1, sizeof(raw) - 1, f);
    raw[n] = '\0';
    fclose(f);
    ASSERT_TRUE(strstr(raw, "$dpapi$v1$") != NULL);
    ASSERT_TRUE(strstr(raw, "\"pw\"") == NULL);

    Config *loaded = config_load(TMP_CFG);
    ASSERT_NOT_NULL(loaded);
    Profile *lp = NULL;
    for (size_t i = 0u; i < vec_size(&loaded->profiles); i++) {
        Profile *c = (Profile *)vec_get(&loaded->profiles, i);
        if (c && strcmp(c->name, "Switch") == 0) lp = c;
    }
    ASSERT_NOT_NULL(lp);
    ASSERT_STR_EQ(lp->kind, "telnet");
    ASSERT_EQ(lp->port, 23);
    ASSERT_STR_EQ(lp->username, "admin");
    ASSERT_STR_EQ(lp->password, "pw");
    config_free(orig);
    config_free(loaded);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_find_profile_match(void)
{
    TEST_BEGIN();
    Config *cfg = config_new_default();
    ASSERT_NOT_NULL(cfg);
    Profile *a = config_profile_new();
    (void)snprintf(a->name, sizeof(a->name), "%s", "A");
    (void)snprintf(a->kind, sizeof(a->kind), "%s", "telnet");
    (void)snprintf(a->host, sizeof(a->host), "%s", "10.0.0.1");
    (void)snprintf(a->username, sizeof(a->username), "%s", "admin");
    a->port = 22;
    vec_push(&cfg->profiles, a);
    Profile *b = config_profile_new();
    (void)snprintf(b->name, sizeof(b->name), "%s", "B");
    (void)snprintf(b->kind, sizeof(b->kind), "%s", "telnet");
    (void)snprintf(b->host, sizeof(b->host), "%s", "10.0.0.1");
    (void)snprintf(b->username, sizeof(b->username), "%s", "admin");
    b->port = 23;
    vec_push(&cfg->profiles, b);

    Profile key = *b;
    ASSERT_TRUE(config_find_profile_match(cfg, &key) == b);
    key.port = 22;
    ASSERT_TRUE(config_find_profile_match(cfg, &key) == a);
    key.port = 23;
    (void)snprintf(key.username, sizeof(key.username), "%s", "other");
    ASSERT_NULL(config_find_profile_match(cfg, &key));
    (void)snprintf(key.username, sizeof(key.username), "%s", "admin");
    (void)snprintf(key.kind, sizeof(key.kind), "%s", "ssh");
    ASSERT_NULL(config_find_profile_match(cfg, &key));
    ASSERT_NULL(config_find_profile_match(NULL, &key));
    ASSERT_NULL(config_find_profile_match(cfg, NULL));
    config_free(cfg);
    TEST_END();
}

/* ============================================================
 * ai_enabled, the known-key table and the load report
 * ============================================================ */

static int cfg_write_text(const char *text)
{
    FILE *f = test_fopen_private(TMP_CFG);
    if (!f) return 0;
    fputs(text, f);
    fclose(f);
    return 1;
}

static char *cfg_read_text(void)
{
    FILE *f = fopen(TMP_CFG, "r");
    if (!f) return NULL;
    char *buf = malloc(65536);
    if (!buf) { fclose(f); return NULL; }
    size_t n = fread(buf, 1, 65535, f);
    buf[n] = '\0';
    fclose(f);
    return buf;
}

/* Index of `key` in the known-key table, or -1. */
static int cfg_key_index(const char *key)
{
    size_t n = 0;
    const ConfigSettingKey *k = config_setting_keys(&n);
    for (size_t i = 0; i < n; i++)
        if (strcmp(k[i].key, key) == 0) return (int)i;
    return -1;
}

static int cfg_report_has_missing(const ConfigLoadReport *rep, const char *key)
{
    int idx = cfg_key_index(key);
    for (size_t i = 0; i < rep->missing_count; i++)
        if ((int)rep->missing[i] == idx) return 1;
    return 0;
}

/* Remove the line holding `"<key>":` from the saved file, as an older exe
 * that does not know the key would never write it. */
static int cfg_drop_key_line(const char *key)
{
    char *txt = cfg_read_text();
    if (!txt) return 0;
    char pat[96];
    (void)snprintf(pat, sizeof(pat), "    \"%s\":", key);
    char *p = strstr(txt, pat);
    if (!p) { free(txt); return 0; }
    char *eol = strchr(p, '\n');
    if (!eol) { free(txt); return 0; }
    memmove(p, eol + 1, strlen(eol + 1) + 1);
    int ok = cfg_write_text(txt);
    free(txt);
    return ok;
}

int test_config_ai_enabled_missing_no_key_off(void)
{
    TEST_BEGIN();
    ASSERT_TRUE(cfg_write_text("{\"settings\": {\"font\": \"Consolas\"}, \"profiles\": []}"));
    ConfigLoadReport rep;
    Config *cfg = config_load_report(TMP_CFG, &rep);
    ASSERT_NOT_NULL(cfg);
    ASSERT_EQ(cfg->settings.ai_enabled, 0);
    ASSERT_EQ(rep.ai_enabled_decided, 1);
    config_free(cfg);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_profile_top_anchor_default_auto(void)
{
    TEST_BEGIN();
    Profile *p = config_profile_new();
    ASSERT_NOT_NULL(p);
    ASSERT_STR_EQ(p->top_anchor, "auto");
    config_profile_free(p);
    TEST_END();
}

int test_config_profile_top_anchor_roundtrip(void)
{
    TEST_BEGIN();
    const char *vals[2] = { "on", "off" };
    for (int i = 0; i < 2; i++) {
        Config *orig = config_new_default();
        ASSERT_NOT_NULL(orig);
        Profile *p = config_profile_new();
        (void)snprintf(p->host, sizeof(p->host), "%s", "win.example.com");
        (void)snprintf(p->top_anchor, sizeof(p->top_anchor), "%s", vals[i]);
        vec_push(&orig->profiles, p);
        ASSERT_EQ(config_save(orig, TMP_CFG), 0);
        Config *loaded = config_load(TMP_CFG);
        ASSERT_NOT_NULL(loaded);
        Profile *lp = (Profile *)vec_get(&loaded->profiles, 0u);
        ASSERT_NOT_NULL(lp);
        ASSERT_STR_EQ(lp->top_anchor, vals[i]);
        config_free(orig);
        config_free(loaded);
        remove(TMP_CFG);
    }
    TEST_END();
}

int test_config_profile_top_anchor_missing_no_notice(void)
{
    TEST_BEGIN();
    ASSERT_TRUE(cfg_write_text("{\"settings\": {}, \"profiles\": ["
                               "{\"name\": \"A\", \"host\": \"a.example.com\"}]}"));
    ConfigLoadReport rep_missing;
    Config *c1 = config_load_report(TMP_CFG, &rep_missing);
    ASSERT_NOT_NULL(c1);
    Profile *p1 = (Profile *)vec_get(&c1->profiles, 0u);
    ASSERT_NOT_NULL(p1);
    ASSERT_STR_EQ(p1->top_anchor, "auto");
    config_free(c1);

    ASSERT_TRUE(cfg_write_text("{\"settings\": {}, \"profiles\": ["
                               "{\"name\": \"A\", \"host\": \"a.example.com\", "
                               "\"top_anchor\": \"auto\"}]}"));
    ConfigLoadReport rep_present;
    Config *c2 = config_load_report(TMP_CFG, &rep_present);
    ASSERT_NOT_NULL(c2);
    config_free(c2);
    remove(TMP_CFG);
    ASSERT_EQ((int)rep_missing.missing_count, (int)rep_present.missing_count);
    TEST_END();
}

int test_config_profile_top_anchor_unknown_kept(void)
{
    TEST_BEGIN();
    ASSERT_TRUE(cfg_write_text("{\"settings\": {}, \"profiles\": ["
                               "{\"name\": \"A\", \"host\": \"a.example.com\", "
                               "\"top_anchor\": \"sideways\"}]}"));
    Config *c = config_load(TMP_CFG);
    ASSERT_NOT_NULL(c);
    Profile *p = (Profile *)vec_get(&c->profiles, 0u);
    ASSERT_NOT_NULL(p);
    ASSERT_STR_EQ(p->top_anchor, "sideways");
    ASSERT_EQ((int)top_anchor_mode_from_name(p->top_anchor), (int)TOP_ANCHOR_AUTO);
    ASSERT_EQ(config_save(c, TMP_CFG), 0);
    config_free(c);
    Config *c2 = config_load(TMP_CFG);
    ASSERT_NOT_NULL(c2);
    Profile *p2 = (Profile *)vec_get(&c2->profiles, 0u);
    ASSERT_NOT_NULL(p2);
    ASSERT_STR_EQ(p2->top_anchor, "sideways");
    config_free(c2);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_ai_enabled_missing_with_key_on(void)
{
    TEST_BEGIN();
    char enc[256];
    ASSERT_EQ(crypto_encrypt_dpapi("my-api-key", enc, sizeof(enc)), CRYPTO_OK);
    char json[1024];
    (void)snprintf(json, sizeof(json),
                   "{\"settings\": {\"ai_api_key\": \"%s\"}, \"profiles\": []}", enc);
    ASSERT_TRUE(cfg_write_text(json));
    ConfigLoadReport rep;
    Config *cfg = config_load_report(TMP_CFG, &rep);
    ASSERT_NOT_NULL(cfg);
    ASSERT_STR_EQ(cfg->settings.ai_api_key, "my-api-key");
    ASSERT_EQ(cfg->settings.ai_enabled, 1);
    ASSERT_EQ(rep.ai_enabled_decided, 1);
    config_free(cfg);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_ai_enabled_missing_preserved_blob_on(void)
{
    TEST_BEGIN();
    fake_dpapi_set_identity(0x11);
    char enc[256];
    ASSERT_EQ(crypto_encrypt_dpapi("my-api-key", enc, sizeof(enc)), CRYPTO_OK);
    char json[1024];
    (void)snprintf(json, sizeof(json),
                   "{\"settings\": {\"ai_api_key\": \"%s\"}, \"profiles\": []}", enc);
    ASSERT_TRUE(cfg_write_text(json));
    fake_dpapi_set_identity(0x22);   /* this user cannot decrypt the blob */
    ConfigLoadReport rep;
    Config *cfg = config_load_report(TMP_CFG, &rep);
    ASSERT_NOT_NULL(cfg);
    ASSERT_STR_EQ(cfg->settings.ai_api_key, "");
    ASSERT_STR_EQ(cfg->settings.ai_api_key_enc_preserved, enc);
    ASSERT_EQ(cfg->settings.ai_enabled, 1);
    ASSERT_EQ(rep.ai_enabled_decided, 1);
    config_free(cfg);
    fake_dpapi_set_identity(0x42);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_ai_enabled_saved_false_wins_over_key(void)
{
    TEST_BEGIN();
    char enc[256];
    ASSERT_EQ(crypto_encrypt_dpapi("my-api-key", enc, sizeof(enc)), CRYPTO_OK);
    char json[1024];
    (void)snprintf(json, sizeof(json),
                   "{\"settings\": {\"ai_enabled\": false, \"ai_api_key\": \"%s\"}, "
                   "\"profiles\": []}", enc);
    ASSERT_TRUE(cfg_write_text(json));
    ConfigLoadReport rep;
    Config *cfg = config_load_report(TMP_CFG, &rep);
    ASSERT_NOT_NULL(cfg);
    ASSERT_STR_EQ(cfg->settings.ai_api_key, "my-api-key");
    ASSERT_EQ(cfg->settings.ai_enabled, 0);
    ASSERT_EQ(rep.ai_enabled_decided, 0);
    ASSERT_EQ(cfg_report_has_missing(&rep, "ai_enabled"), 0);
    config_free(cfg);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_ai_enabled_saved_true_without_key(void)
{
    TEST_BEGIN();
    ASSERT_TRUE(cfg_write_text("{\"settings\": {\"ai_enabled\": true}, \"profiles\": []}"));
    ConfigLoadReport rep;
    Config *cfg = config_load_report(TMP_CFG, &rep);
    ASSERT_NOT_NULL(cfg);
    ASSERT_EQ(cfg->settings.ai_enabled, 1);
    ASSERT_EQ(rep.ai_enabled_decided, 0);
    config_free(cfg);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_ai_enabled_default_off(void)
{
    TEST_BEGIN();
    Config *cfg = config_new_default();
    ASSERT_EQ(cfg->settings.ai_enabled, 0);
    Settings s;
    config_default_settings(&s);
    ASSERT_EQ(s.ai_enabled, 0);
    config_free(cfg);
    TEST_END();
}

int test_config_ai_enabled_roundtrip(void)
{
    TEST_BEGIN();
    Config *cfg = config_new_default();
    cfg->settings.ai_enabled = 1;
    ASSERT_EQ(config_save(cfg, TMP_CFG), 0);
    Config *back = config_load(TMP_CFG);
    ASSERT_NOT_NULL(back);
    ASSERT_EQ(back->settings.ai_enabled, 1);
    back->settings.ai_enabled = 0;
    ASSERT_EQ(config_save(back, TMP_CFG), 0);
    Config *back2 = config_load(TMP_CFG);
    ASSERT_NOT_NULL(back2);
    ASSERT_EQ(back2->settings.ai_enabled, 0);
    config_free(cfg);
    config_free(back);
    config_free(back2);
    remove(TMP_CFG);
    TEST_END();
}

/* An older exe saves only the fields it knows, dropping ai_enabled; the next
 * launch of this version decides it again by the first-load rule (spec 3,
 * "Older versions"): a user who had turned the assistant off but kept the key
 * gets it back on, and the report says so. Accepted behaviour, named here. */
int test_config_older_exe_drop_readds_on(void)
{
    TEST_BEGIN();
    Config *cfg = config_new_default();
    (void)snprintf(cfg->settings.ai_api_key, sizeof(cfg->settings.ai_api_key), "%s", "k-123");
    cfg->settings.ai_enabled = 0;
    ASSERT_EQ(config_save(cfg, TMP_CFG), 0);
    config_free(cfg);
    ASSERT_TRUE(cfg_drop_key_line("ai_enabled"));

    ConfigLoadReport rep;
    Config *back = config_load_report(TMP_CFG, &rep);
    ASSERT_NOT_NULL(back);
    ASSERT_EQ(back->settings.ai_enabled, 1);
    ASSERT_EQ(rep.ai_enabled_decided, 1);
    ASSERT_EQ(cfg_report_has_missing(&rep, "ai_enabled"), 1);
    config_free(back);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_report_complete_file_has_no_missing(void)
{
    TEST_BEGIN();
    Config *cfg = config_new_default();
    ASSERT_EQ(config_save(cfg, TMP_CFG), 0);
    config_free(cfg);
    ConfigLoadReport rep;
    Config *back = config_load_report(TMP_CFG, &rep);
    ASSERT_NOT_NULL(back);
    ASSERT_EQ(rep.status, CONFIG_LOAD_OK);
    ASSERT_EQ(rep.missing_count, 0u);
    ASSERT_EQ(rep.ai_enabled_decided, 0);
    ASSERT_STR_EQ(rep.bad_path, "");
    config_free(back);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_report_lists_missing_keys_in_order(void)
{
    TEST_BEGIN();
    Config *cfg = config_new_default();
    ASSERT_EQ(config_save(cfg, TMP_CFG), 0);
    config_free(cfg);
    ASSERT_TRUE(cfg_drop_key_line("ai_thinking_mode"));
    ASSERT_TRUE(cfg_drop_key_line("ai_enabled"));
    ConfigLoadReport rep;
    Config *back = config_load_report(TMP_CFG, &rep);
    ASSERT_NOT_NULL(back);
    ASSERT_EQ(rep.missing_count, 2u);
    /* ai_enabled precedes ai_thinking_mode in the table */
    ASSERT_EQ((int)rep.missing[0], cfg_key_index("ai_enabled"));
    ASSERT_EQ((int)rep.missing[1], cfg_key_index("ai_thinking_mode"));
    ASSERT_TRUE(rep.missing[0] < rep.missing[1]);
    config_free(back);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_fullscreen_typing_default_on(void)
{
    TEST_BEGIN();
    Settings s;
    memset(&s, 0, sizeof(s));
    config_default_settings(&s);
    ASSERT_EQ(s.ai_fullscreen_typing, 1);
    TEST_END();
}

int test_config_fullscreen_typing_roundtrip(void)
{
    TEST_BEGIN();
    Config *cfg = config_new_default();
    cfg->settings.ai_fullscreen_typing = 0;
    ASSERT_EQ(config_save(cfg, TMP_CFG), 0);
    config_free(cfg);
    char *txt = cfg_read_text();
    ASSERT_NOT_NULL(txt);
    if (txt) ASSERT_TRUE(strstr(txt, "\"ai_fullscreen_typing\": false") != NULL);
    free(txt);
    Config *back = config_load(TMP_CFG);
    ASSERT_NOT_NULL(back);
    if (back) ASSERT_EQ(back->settings.ai_fullscreen_typing, 0);
    config_free(back);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_fullscreen_typing_missing_is_reported(void)
{
    TEST_BEGIN();
    Config *cfg = config_new_default();
    cfg->settings.ai_fullscreen_typing = 0;
    ASSERT_EQ(config_save(cfg, TMP_CFG), 0);
    config_free(cfg);
    ASSERT_TRUE(cfg_drop_key_line("ai_fullscreen_typing"));
    ConfigLoadReport rep;
    Config *back = config_load_report(TMP_CFG, &rep);
    ASSERT_NOT_NULL(back);
    if (back) ASSERT_EQ(back->settings.ai_fullscreen_typing, 1);
    ASSERT_EQ(cfg_report_has_missing(&rep, "ai_fullscreen_typing"), 1);
    config_free(back);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_settings_tool_default_on(void)
{
    TEST_BEGIN();
    Settings s;
    memset(&s, 0, sizeof(s));
    config_default_settings(&s);
    ASSERT_EQ(s.ai_settings_tool_enabled, 1);
    s.ai_settings_tool_enabled = 7;
    settings_validate(&s);
    ASSERT_EQ(s.ai_settings_tool_enabled, 1);
    s.ai_settings_tool_enabled = -1;
    settings_validate(&s);
    ASSERT_EQ(s.ai_settings_tool_enabled, 1);
    s.ai_settings_tool_enabled = 0;
    settings_validate(&s);
    ASSERT_EQ(s.ai_settings_tool_enabled, 0);
    TEST_END();
}

int test_config_settings_tool_roundtrip(void)
{
    TEST_BEGIN();
    for (int v = 0; v <= 1; v++) {
        Config *cfg = config_new_default();
        cfg->settings.ai_settings_tool_enabled = v;
        ASSERT_EQ(config_save(cfg, TMP_CFG), 0);
        config_free(cfg);
        char *txt = cfg_read_text();
        ASSERT_NOT_NULL(txt);
        if (txt)
            ASSERT_TRUE(strstr(txt, v ? "\"ai_settings_tool_enabled\": true"
                                      : "\"ai_settings_tool_enabled\": false") != NULL);
        free(txt);
        Config *back = config_load(TMP_CFG);
        ASSERT_NOT_NULL(back);
        if (back) ASSERT_EQ(back->settings.ai_settings_tool_enabled, v);
        config_free(back);
        remove(TMP_CFG);
    }
    TEST_END();
}

int test_config_settings_tool_missing_reported_on(void)
{
    TEST_BEGIN();
    Config *cfg = config_new_default();
    cfg->settings.ai_settings_tool_enabled = 0;
    ASSERT_EQ(config_save(cfg, TMP_CFG), 0);
    config_free(cfg);
    ASSERT_TRUE(cfg_drop_key_line("ai_settings_tool_enabled"));
    ConfigLoadReport rep;
    Config *back = config_load_report(TMP_CFG, &rep);
    ASSERT_NOT_NULL(back);
    if (back) ASSERT_EQ(back->settings.ai_settings_tool_enabled, 1);
    ASSERT_EQ(cfg_report_has_missing(&rep, "ai_settings_tool_enabled"), 1);
    config_free(back);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_save_reasoning_default_ask(void)
{
    TEST_BEGIN();
    Settings s;
    memset(&s, 0, sizeof(s));
    config_default_settings(&s);
    ASSERT_EQ(s.ai_save_reasoning, AI_SAVE_REASONING_ASK);
    TEST_END();
}

int test_config_save_reasoning_roundtrip(void)
{
    TEST_BEGIN();
    static const struct { int v; const char *txt; } k[] = {
        { AI_SAVE_REASONING_ASK, "\"ai_save_reasoning\": \"ask\"" },
        { AI_SAVE_REASONING_YES, "\"ai_save_reasoning\": \"yes\"" },
        { AI_SAVE_REASONING_NO,  "\"ai_save_reasoning\": \"no\"" },
    };
    for (int i = 0; i < 3; i++) {
        Config *cfg = config_new_default();
        cfg->settings.ai_save_reasoning = k[i].v;
        ASSERT_EQ(config_save(cfg, TMP_CFG), 0);
        config_free(cfg);
        char *txt = cfg_read_text();
        ASSERT_NOT_NULL(txt);
        if (txt) ASSERT_TRUE(strstr(txt, k[i].txt) != NULL);
        free(txt);
        Config *back = config_load(TMP_CFG);
        ASSERT_NOT_NULL(back);
        if (back) ASSERT_EQ(back->settings.ai_save_reasoning, k[i].v);
        config_free(back);
        remove(TMP_CFG);
    }
    TEST_END();
}

int test_config_save_reasoning_invalid_is_ask(void)
{
    TEST_BEGIN();
    Config *cfg = config_new_default();
    cfg->settings.ai_save_reasoning = AI_SAVE_REASONING_NO;
    ASSERT_EQ(config_save(cfg, TMP_CFG), 0);
    config_free(cfg);
    char *txt = cfg_read_text();
    ASSERT_NOT_NULL(txt);
    if (txt) {
        char *p = strstr(txt, "\"ai_save_reasoning\": \"no\"");
        ASSERT_NOT_NULL(p);
        if (p) {
            /* "no" -> "maybe" */
            FILE *f = test_fopen_private(TMP_CFG);
            ASSERT_NOT_NULL(f);
            if (f) {
                fwrite(txt, 1, (size_t)(p - txt), f);
                fputs("\"ai_save_reasoning\": \"maybe\"", f);
                fputs(p + strlen("\"ai_save_reasoning\": \"no\""), f);
                fclose(f);
            }
        }
    }
    free(txt);
    Config *back = config_load(TMP_CFG);
    ASSERT_NOT_NULL(back);
    if (back) ASSERT_EQ(back->settings.ai_save_reasoning, AI_SAVE_REASONING_ASK);
    config_free(back);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_save_reasoning_missing_is_reported(void)
{
    TEST_BEGIN();
    Config *cfg = config_new_default();
    cfg->settings.ai_save_reasoning = AI_SAVE_REASONING_NO;
    ASSERT_EQ(config_save(cfg, TMP_CFG), 0);
    config_free(cfg);
    ASSERT_TRUE(cfg_drop_key_line("ai_save_reasoning"));
    ConfigLoadReport rep;
    Config *back = config_load_report(TMP_CFG, &rep);
    ASSERT_NOT_NULL(back);
    if (back) ASSERT_EQ(back->settings.ai_save_reasoning, AI_SAVE_REASONING_ASK);
    ASSERT_EQ(cfg_report_has_missing(&rep, "ai_save_reasoning"), 1);
    config_free(back);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_report_legacy_key_counts_present(void)
{
    TEST_BEGIN();
    /* Without a legacy key the policy is missing ... */
    ASSERT_TRUE(cfg_write_text("{\"settings\": {\"font\": \"Consolas\"}, \"profiles\": []}"));
    ConfigLoadReport rep;
    Config *back = config_load_report(TMP_CFG, &rep);
    ASSERT_NOT_NULL(back);
    ASSERT_EQ(cfg_report_has_missing(&rep, "ai_policy_default"), 1);
    ASSERT_EQ(cfg_report_has_missing(&rep, "font"), 0);
    config_free(back);

    /* ... with ai_auto_approve_mode, the key it is migrated from, it is not */
    ASSERT_TRUE(cfg_write_text("{\"settings\": {\"ai_auto_approve_mode\": \"safe\"}, \"profiles\": []}"));
    Config *back2 = config_load_report(TMP_CFG, &rep);
    ASSERT_NOT_NULL(back2);
    ASSERT_EQ(cfg_report_has_missing(&rep, "ai_policy_default"), 0);
    ASSERT_EQ(cfg_report_has_missing(&rep, "font"), 1);
    config_free(back2);

    /* the numeric pre-v1.1.16 spelling counts too */
    ASSERT_TRUE(cfg_write_text("{\"settings\": {\"ai_auto_approve_default\": 1}, \"profiles\": []}"));
    Config *back3 = config_load_report(TMP_CFG, &rep);
    ASSERT_NOT_NULL(back3);
    ASSERT_EQ(cfg_report_has_missing(&rep, "ai_policy_default"), 0);
    config_free(back3);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_report_no_settings_object_all_missing(void)
{
    TEST_BEGIN();
    ASSERT_TRUE(cfg_write_text("{\"profiles\": []}"));
    ConfigLoadReport rep;
    Config *cfg = config_load_report(TMP_CFG, &rep);
    ASSERT_NOT_NULL(cfg);
    size_t n = 0;
    (void)config_setting_keys(&n);
    ASSERT_TRUE(n > 0);
    ASSERT_EQ(rep.missing_count, n);
    for (size_t i = 0; i < rep.missing_count; i++) ASSERT_EQ((size_t)rep.missing[i], i);
    ASSERT_EQ(rep.ai_enabled_decided, 1);
    ASSERT_EQ(cfg->settings.ai_enabled, 0);
    config_free(cfg);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_voice_tts_base_roundtrip(void)
{
    TEST_BEGIN();
    Config *cfg = config_new_default();
    ASSERT_STR_EQ(cfg->settings.voice_tts_base, "");
    ASSERT_EQ(config_save(cfg, TMP_CFG), 0);
    char *txt0 = cfg_read_text();
    ASSERT_NOT_NULL(txt0);
    ASSERT_TRUE(strstr(txt0, "\"voice_tts_base\": \"\"") != NULL);
    free(txt0);
    snprintf(cfg->settings.voice_tts_base, sizeof cfg->settings.voice_tts_base,
             "https://uksouth.tts.speech.microsoft.com");
    ASSERT_EQ(config_save(cfg, TMP_CFG), 0);
    config_free(cfg);
    Config *back = config_load(TMP_CFG);
    ASSERT_NOT_NULL(back);
    ASSERT_STR_EQ(back->settings.voice_tts_base, "https://uksouth.tts.speech.microsoft.com");
    config_free(back);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_voice_ai_voice_69_roundtrip(void)
{
    TEST_BEGIN();
    static const char id[] = "speech:your-voice-name:cm04pf7az00061413w7kz5qxs:mjtkgbyuunvtybnsvbxd";
    ASSERT_EQ(strlen(id), (size_t)69);
    ASSERT_TRUE(sizeof(((Settings *)0)->voice_ai_voice) >= 128);
    Config *cfg = config_new_default();
    const char *volatile idp = id;      /* the field's size is the test, not the compiler's */
    snprintf(cfg->settings.voice_ai_voice, sizeof cfg->settings.voice_ai_voice, "%s", idp);
    ASSERT_STR_EQ(cfg->settings.voice_ai_voice, id);
    ASSERT_EQ(config_save(cfg, TMP_CFG), 0);
    config_free(cfg);
    Config *back = config_load(TMP_CFG);
    ASSERT_NOT_NULL(back);
    ASSERT_STR_EQ(back->settings.voice_ai_voice, id);
    config_free(back);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_voice_tts_base_kept_at_load(void)
{
    TEST_BEGIN();
    ASSERT_TRUE(cfg_write_text("{\"settings\": {\"voice_tts_provider\": \"mistral\", "
                               "\"voice_tts_base\": \"https://eu.example.com/v1\"}, \"profiles\": []}"));
    Config *c = config_load(TMP_CFG);
    ASSERT_NOT_NULL(c);
    ASSERT_STR_EQ(c->settings.voice_tts_provider, "mistral");
    ASSERT_STR_EQ(c->settings.voice_tts_base, "https://eu.example.com/v1");
    config_free(c);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_voice_tts_base_missing_reported(void)
{
    TEST_BEGIN();
    ASSERT_TRUE(cfg_write_text("{\"settings\": {\"font\": \"Consolas\"}, \"profiles\": []}"));
    ConfigLoadReport rep;
    Config *c = config_load_report(TMP_CFG, &rep);
    ASSERT_NOT_NULL(c);
    ASSERT_STR_EQ(c->settings.voice_tts_base, "");
    ASSERT_TRUE(cfg_key_index("voice_tts_base") >= 0);
    ASSERT_TRUE(cfg_report_has_missing(&rep, "voice_tts_base"));
    config_free(c);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_keys_match_saved_file(void)
{
    TEST_BEGIN();
    Config *cfg = config_new_default();
    ASSERT_EQ(config_save(cfg, TMP_CFG), 0);
    config_free(cfg);
    char *txt = cfg_read_text();
    ASSERT_NOT_NULL(txt);
    JsonNode *root = json_parse(txt);
    free(txt);
    ASSERT_NOT_NULL(root);
    const JsonNode *jset = json_obj_get(root, "settings");
    ASSERT_NOT_NULL(jset);
    size_t n = 0;
    const ConfigSettingKey *keys = config_setting_keys(&n);
    ASSERT_TRUE(n <= CFG_KEYS_MAX);
    ASSERT_EQ(n, (size_t)74);
    {
        int ir = cfg_key_index("ai_tool_auto_rounds");
        ASSERT_TRUE(ir >= 0);
        ASSERT_STR_EQ(keys[ir + 1].key, "ai_settings_tool_enabled");
    }
    {
        int iu = cfg_key_index("voice_tts_url");
        ASSERT_TRUE(iu >= 0);
        ASSERT_STR_EQ(keys[iu + 1].key, "voice_tts_base");
    }
    /* the table plus the internal voice_defaults_rev marker, always last */
    ASSERT_EQ(vec_size(&jset->as.obj.keys), n + 1u);
    ASSERT_STR_EQ((const char *)vec_get(&jset->as.obj.keys, n), "voice_defaults_rev");
    for (size_t i = 0; i < n && i < vec_size(&jset->as.obj.keys); i++) {
        const char *fk = (const char *)vec_get(&jset->as.obj.keys, i);
        if (strcmp(fk, keys[i].key) != 0)
            printf("  key %zu: file \"%s\", table \"%s\"\n", i, fk, keys[i].key);
        ASSERT_STR_EQ(fk, keys[i].key);
        /* the label is either the plain one or the help entry's; a key with
         * a help entry may still carry its own label (the voice keys do, so
         * the upgrade notice says "Voice: ..." rather than the bare "Model") */
        if (keys[i].sh_id >= 0) {
            ASSERT_NOT_NULL(settings_help_get(keys[i].sh_id));
            if (strncmp(keys[i].key, "voice_", 6) != 0 && strcmp(keys[i].key, "stt_api_key") != 0
                && strcmp(keys[i].key, "tts_api_key") != 0)
                ASSERT_NULL(keys[i].label);
        } else {
            ASSERT_NOT_NULL(keys[i].label);
        }
    }
    json_free(root);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_report_invalid_names_bad_path(void)
{
    TEST_BEGIN();
    ASSERT_TRUE(cfg_write_text("{ this is not json"));
    ConfigLoadReport rep;
    Config *cfg = config_load_report(TMP_CFG, &rep);
    ASSERT_NULL(cfg);
    ASSERT_EQ(rep.status, CONFIG_LOAD_INVALID);
    char bad_pre[400];
    snprintf(bad_pre, sizeof bad_pre, "%s.bad-", TMP_CFG);
    ASSERT_TRUE(strncmp(rep.bad_path, bad_pre, strlen(bad_pre)) == 0);
    FILE *f = fopen(rep.bad_path, "r");
    ASSERT_NOT_NULL(f);
    if (f) fclose(f);
    remove(rep.bad_path);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_report_missing_and_unreadable_status(void)
{
    TEST_BEGIN();
    remove(TMP_CFG);
    ConfigLoadReport rep;
    memset(&rep, 0xAB, sizeof(rep));
    Config *cfg = config_load_report(TMP_CFG, &rep);
    ASSERT_NULL(cfg);
    ASSERT_EQ(rep.status, CONFIG_LOAD_MISSING);
    ASSERT_STR_EQ(rep.bad_path, "");
    ASSERT_EQ(rep.missing_count, 0u);
    ASSERT_EQ(rep.ai_enabled_decided, 0);

    /* a directory where the file should be cannot be read as a file */
    ASSERT_NULL(config_load_report(TEST_TMP_DIR, &rep));
    ASSERT_EQ(rep.status, CONFIG_LOAD_UNREADABLE);
    ASSERT_STR_EQ(rep.bad_path, "");

    ASSERT_NULL(config_load_report(NULL, &rep));
    ASSERT_EQ(rep.status, CONFIG_LOAD_MISSING);
    /* a NULL report is allowed */
    ASSERT_NULL(config_load_report(TMP_CFG, NULL));
    TEST_END();
}

/* ---- config_save() failure paths (POSIX; Windows has no chmod/rlimit) ----- */
#ifndef _WIN32
#include <sys/resource.h>
#include <signal.h>
#include <unistd.h>
#include <fcntl.h>

static int cfg_file_has(const char *path, const char *text)
{
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    char buf[256] = {0};
    size_t n = fread(buf, 1, sizeof(buf) - 1u, f);
    buf[n] = '\0';
    fclose(f);
    return strcmp(buf, text) == 0;
}

static int cfg_exists(const char *path)
{
    FILE *f = fopen(path, "r");
    if (f) { fclose(f); return 1; }
    return 0;
}

/* The temp file cannot be created (directory not writable): save fails, the
 * existing config is untouched, no ".tmp" is left. Skipped as root, which
 * ignores directory permissions. */
int test_config_save_fails_when_dir_unwritable(void)
{
    TEST_BEGIN();
    if (geteuid() == 0) { TEST_END(); }
    const char *dir = TEST_TMP("nutshell_ro_dir");
    const char *path = TEST_TMP("nutshell_ro_dir/cfg");
    const char *tmp = TEST_TMP("nutshell_ro_dir/cfg.tmp");
    (void)mkdir(dir, 0700);
    remove(path);
    FILE *f = test_fopen_private(path);
    ASSERT_NOT_NULL(f);
    if (f) { fputs("ORIGINAL", f); fclose(f); }
    /* The directory is opened once and its mode changed through that handle, so
     * the object checked above is the object changed here. */
    int dfd = open(dir, O_RDONLY | O_DIRECTORY);
    ASSERT_TRUE(dfd >= 0);
    ASSERT_EQ(dfd >= 0 ? fchmod(dfd, 0500) : -1, 0);
    Config *cfg = config_new_default();
    int rc = config_save(cfg, path);
    if (dfd >= 0) { (void)fchmod(dfd, 0700); close(dfd); }
    ASSERT_EQ(rc, -1);
    ASSERT_TRUE(cfg_file_has(path, "ORIGINAL"));
    ASSERT_TRUE(!cfg_exists(tmp));
    config_free(cfg);
    remove(path);
    remove(tmp);
    (void)rmdir(dir);
    TEST_END();
}

/* The rename onto the real path fails (a directory sits there): save fails
 * and the ".tmp" is cleaned up rather than orphaned. */
int test_config_save_rename_failure_removes_tmp(void)
{
    TEST_BEGIN();
    const char *path = TEST_TMP("nutshell_rename_fail.config");
    const char *tmp = TEST_TMP("nutshell_rename_fail.config.tmp");
    remove(tmp);
    (void)rmdir(path);
    ASSERT_EQ(mkdir(path, 0700), 0);
    Config *cfg = config_new_default();
    int rc = config_save(cfg, path);
    ASSERT_EQ(rc, -1);
    ASSERT_TRUE(!cfg_exists(tmp));
    config_free(cfg);
    (void)rmdir(path);
    remove(tmp);
    TEST_END();
}

/* A write error that only surfaces at flush/close time (file size limit):
 * save fails, the existing config is untouched, the truncated ".tmp" is
 * removed. */
int test_config_save_write_failure_keeps_original(void)
{
    TEST_BEGIN();
    const char *path = TEST_TMP("nutshell_write_fail.config");
    const char *tmp = TEST_TMP("nutshell_write_fail.config.tmp");
    remove(tmp);
    FILE *f = test_fopen_private(path);
    ASSERT_NOT_NULL(f);
    if (f) { fputs("ORIGINAL", f); fclose(f); }
    Config *cfg = config_new_default();

    struct rlimit old, lim;
    ASSERT_EQ(getrlimit(RLIMIT_FSIZE, &old), 0);
    void (*old_h)(int) = signal(SIGXFSZ, SIG_IGN);
    lim = old;
    lim.rlim_cur = 64;
    int limited = (setrlimit(RLIMIT_FSIZE, &lim) == 0);
    ASSERT_TRUE(limited);
    int rc = config_save(cfg, path);
    (void)setrlimit(RLIMIT_FSIZE, &old);
    (void)signal(SIGXFSZ, old_h);

    ASSERT_EQ(rc, -1);
    ASSERT_TRUE(cfg_file_has(path, "ORIGINAL"));
    ASSERT_TRUE(!cfg_exists(tmp));
    config_free(cfg);
    remove(path);
    remove(tmp);
    TEST_END();
}
#endif

int test_config_clear_scrollback_default_on(void)
{
    TEST_BEGIN();
    Settings s;
    config_default_settings(&s);
    ASSERT_EQ(s.clear_erases_scrollback, 1);
    TEST_END();
}

int test_config_clear_scrollback_roundtrip(void)
{
    TEST_BEGIN();
    Config *orig = config_new_default();
    ASSERT_NOT_NULL(orig);
    orig->settings.clear_erases_scrollback = 0;
    ASSERT_EQ(config_save(orig, TMP_CFG), 0);
    char *txt = cfg_read_text();
    ASSERT_NOT_NULL(txt);
    ASSERT_TRUE(strstr(txt, "\"clear_erases_scrollback\": false") != NULL);
    free(txt);
    Config *loaded = config_load(TMP_CFG);
    ASSERT_NOT_NULL(loaded);
    ASSERT_EQ(loaded->settings.clear_erases_scrollback, 0);
    config_free(loaded);

    orig->settings.clear_erases_scrollback = 1;
    ASSERT_EQ(config_save(orig, TMP_CFG), 0);
    txt = cfg_read_text();
    ASSERT_NOT_NULL(txt);
    ASSERT_TRUE(strstr(txt, "\"clear_erases_scrollback\": true") != NULL);
    free(txt);
    loaded = config_load(TMP_CFG);
    ASSERT_NOT_NULL(loaded);
    ASSERT_EQ(loaded->settings.clear_erases_scrollback, 1);
    config_free(loaded);
    config_free(orig);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_clear_scrollback_normalised(void)
{
    TEST_BEGIN();
    Settings s;
    config_default_settings(&s);
    s.clear_erases_scrollback = 7;
    settings_validate(&s);
    ASSERT_EQ(s.clear_erases_scrollback, 1);
    TEST_END();
}

int test_config_clear_scrollback_missing_reported(void)
{
    TEST_BEGIN();
    ASSERT_TRUE(cfg_write_text("{\"settings\": {\"font\": \"Consolas\"}, \"profiles\": []}"));
    ConfigLoadReport rep;
    Config *cfg = config_load_report(TMP_CFG, &rep);
    ASSERT_NOT_NULL(cfg);
    ASSERT_EQ(cfg->settings.clear_erases_scrollback, 1);
    ASSERT_TRUE(cfg_report_has_missing(&rep, "clear_erases_scrollback"));
    config_free(cfg);
    remove(TMP_CFG);
    TEST_END();
}

/* "Wheel in full-screen apps": Do nothing (default) or Send arrow keys. */
int test_config_alt_screen_wheel_default_nothing(void)
{
    TEST_BEGIN();
    Settings s;
    memset(&s, 0xAA, sizeof(s));
    config_default_settings(&s);
    ASSERT_EQ(s.alt_screen_wheel, ALT_WHEEL_NOTHING);
    s.alt_screen_wheel = 7;
    settings_validate(&s);
    ASSERT_EQ(s.alt_screen_wheel, ALT_WHEEL_NOTHING);
    s.alt_screen_wheel = -1;
    settings_validate(&s);
    ASSERT_EQ(s.alt_screen_wheel, ALT_WHEEL_NOTHING);
    s.alt_screen_wheel = ALT_WHEEL_ARROWS;
    settings_validate(&s);
    ASSERT_EQ(s.alt_screen_wheel, ALT_WHEEL_ARROWS);
    TEST_END();
}

int test_config_alt_screen_wheel_roundtrip(void)
{
    TEST_BEGIN();
    Config *cfg = config_new_default();
    cfg->settings.alt_screen_wheel = ALT_WHEEL_ARROWS;
    ASSERT_EQ(config_save(cfg, TMP_CFG), 0);
    config_free(cfg);
    char *txt = cfg_read_text();
    ASSERT_NOT_NULL(txt);
    if (txt) ASSERT_TRUE(strstr(txt, "\"alt_screen_wheel\": \"arrows\"") != NULL);
    free(txt);
    Config *back = config_load(TMP_CFG);
    ASSERT_NOT_NULL(back);
    if (back) ASSERT_EQ(back->settings.alt_screen_wheel, ALT_WHEEL_ARROWS);
    if (back) {
        back->settings.alt_screen_wheel = ALT_WHEEL_NOTHING;
        ASSERT_EQ(config_save(back, TMP_CFG), 0);
    }
    config_free(back);
    txt = cfg_read_text();
    ASSERT_NOT_NULL(txt);
    if (txt) ASSERT_TRUE(strstr(txt, "\"alt_screen_wheel\": \"nothing\"") != NULL);
    free(txt);
    back = config_load(TMP_CFG);
    ASSERT_NOT_NULL(back);
    if (back) ASSERT_EQ(back->settings.alt_screen_wheel, ALT_WHEEL_NOTHING);
    config_free(back);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_alt_screen_wheel_missing_is_reported(void)
{
    TEST_BEGIN();
    Config *cfg = config_new_default();
    cfg->settings.alt_screen_wheel = ALT_WHEEL_ARROWS;
    ASSERT_EQ(config_save(cfg, TMP_CFG), 0);
    config_free(cfg);
    ASSERT_TRUE(cfg_drop_key_line("alt_screen_wheel"));
    ConfigLoadReport rep;
    Config *back = config_load_report(TMP_CFG, &rep);
    ASSERT_NOT_NULL(back);
    if (back) ASSERT_EQ(back->settings.alt_screen_wheel, ALT_WHEEL_NOTHING);
    ASSERT_EQ(cfg_report_has_missing(&rep, "alt_screen_wheel"), 1);
    config_free(back);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_rclick_paste_default_hold_250(void)
{
    TEST_BEGIN();
    Settings s;
    memset(&s, 0xAA, sizeof(s));
    config_default_settings(&s);
    ASSERT_EQ(s.rclick_paste, RCLICK_PASTE_HOLD_250);
    s.rclick_paste = 7;
    settings_validate(&s);
    ASSERT_EQ(s.rclick_paste, RCLICK_PASTE_HOLD_250);
    s.rclick_paste = -1;
    settings_validate(&s);
    ASSERT_EQ(s.rclick_paste, RCLICK_PASTE_HOLD_250);
    s.rclick_paste = RCLICK_PASTE_OFF;
    settings_validate(&s);
    ASSERT_EQ(s.rclick_paste, RCLICK_PASTE_OFF);
    ASSERT_TRUE(cfg_write_text("{\"settings\": {\"font\": \"Consolas\"}, \"profiles\": []}"));
    Config *cfg = config_load(TMP_CFG);
    ASSERT_NOT_NULL(cfg);
    if (cfg) ASSERT_EQ(cfg->settings.rclick_paste, RCLICK_PASTE_HOLD_250);
    config_free(cfg);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_rclick_paste_roundtrip(void)
{
    TEST_BEGIN();
    static const char *const words[] = { "off", "immediate", "hold_250ms", "hold_500ms", "hold_1s" };
    for (int m = 0; m < 5; m++) {
        Config *cfg = config_new_default();
        cfg->settings.rclick_paste = m;
        ASSERT_EQ(config_save(cfg, TMP_CFG), 0);
        config_free(cfg);
        char *txt = cfg_read_text();
        ASSERT_NOT_NULL(txt);
        if (txt) {
            char want[64];
            (void)snprintf(want, sizeof want, "\"rclick_paste\": \"%s\"", words[m]);
            ASSERT_TRUE(strstr(txt, want) != NULL);
        }
        free(txt);
        Config *back = config_load(TMP_CFG);
        ASSERT_NOT_NULL(back);
        if (back) ASSERT_EQ(back->settings.rclick_paste, m);
        config_free(back);
    }
    remove(TMP_CFG);
    TEST_END();
}

int test_config_rclick_paste_unknown_is_default(void)
{
    TEST_BEGIN();
    static const char *const bad[] = {
        "{\"settings\": {\"rclick_paste\": \"garbage\"}, \"profiles\": []}",
        "{\"settings\": {\"rclick_paste\": 3}, \"profiles\": []}"
    };
    for (int i = 0; i < 2; i++) {
        ASSERT_TRUE(cfg_write_text(bad[i]));
        Config *cfg = config_load(TMP_CFG);
        ASSERT_NOT_NULL(cfg);
        if (cfg) {
            ASSERT_EQ(cfg->settings.rclick_paste, RCLICK_PASTE_HOLD_250);
            ASSERT_EQ(config_save(cfg, TMP_CFG), 0);
        }
        config_free(cfg);
        char *txt = cfg_read_text();
        ASSERT_NOT_NULL(txt);
        if (txt) ASSERT_TRUE(strstr(txt, "\"rclick_paste\": \"hold_250ms\"") != NULL);
        free(txt);
    }
    remove(TMP_CFG);
    TEST_END();
}

int test_config_rclick_paste_missing_is_reported(void)
{
    TEST_BEGIN();
    Config *cfg = config_new_default();
    cfg->settings.rclick_paste = RCLICK_PASTE_OFF;
    ASSERT_EQ(config_save(cfg, TMP_CFG), 0);
    config_free(cfg);
    ASSERT_TRUE(cfg_drop_key_line("rclick_paste"));
    ConfigLoadReport rep;
    Config *back = config_load_report(TMP_CFG, &rep);
    ASSERT_NOT_NULL(back);
    if (back) ASSERT_EQ(back->settings.rclick_paste, RCLICK_PASTE_HOLD_250);
    ASSERT_EQ(cfg_report_has_missing(&rep, "rclick_paste"), 1);
    config_free(back);
    remove(TMP_CFG);
    TEST_END();
}

int test_config_session_manager_at_start_missing_reported(void)
{
    TEST_BEGIN();
    ASSERT_TRUE(cfg_write_text("{\"settings\": {\"font\": \"Consolas\"}, \"profiles\": []}"));
    ConfigLoadReport rep;
    Config *cfg = config_load_report(TMP_CFG, &rep);
    ASSERT_NOT_NULL(cfg);
    ASSERT_EQ(cfg->settings.open_session_manager_at_start, 1);
    ASSERT_TRUE(cfg_report_has_missing(&rep, "open_session_manager_at_start"));
    config_free(cfg);
    remove(TMP_CFG);
    TEST_END();
}

/* A saved "off" stays off: the new default of on never overrides a value the
 * config already holds. */
int test_config_saved_session_manager_off_stays_off(void)
{
    TEST_BEGIN();
    FILE *f = test_fopen_private(TMP_CFG);
    ASSERT_NOT_NULL(f);
    fputs("{\"settings\": {\"open_session_manager_at_start\": false, "
          "\"auto_connect\": false}, \"profiles\": []}", f);
    fclose(f);
    Config *cfg = config_load(TMP_CFG);
    ASSERT_NOT_NULL(cfg);
    ASSERT_EQ(cfg->settings.open_session_manager_at_start, 0);
    ASSERT_EQ(cfg->settings.auto_connect, 0);
    config_free(cfg);
    remove(TMP_CFG);
    TEST_END();
}

/* ---- run_as_admin: a local shell that runs as administrator -------------- */

int test_config_profile_admin_default_off(void)
{
    TEST_BEGIN();
    Profile *p = config_profile_new();
    ASSERT_NOT_NULL(p);
    ASSERT_EQ(p->run_as_admin, 0);
    config_profile_free(p);
    TEST_END();
}

int test_config_profile_admin_roundtrip(void)
{
    TEST_BEGIN();
    Config *orig = config_new_default();
    ASSERT_NOT_NULL(orig);
    for (int i = 0; i < 2; i++) {
        Profile *p = config_profile_new();
        (void)snprintf(p->name, sizeof(p->name), "%s", i ? "Admin" : "Plain");
        (void)snprintf(p->kind, sizeof(p->kind), "%s", "local");
        p->run_as_admin = i;
        vec_push(&orig->profiles, p);
    }
    ASSERT_EQ(config_save(orig, TMP_CFG), 0);
    config_free(orig);
    /* Twice: what was loaded is saved and loaded again. */
    for (int round = 0; round < 2; round++) {
        Config *c = config_load(TMP_CFG);
        ASSERT_NOT_NULL(c);
        ASSERT_EQ(vec_size(&c->profiles), (size_t)2);
        for (size_t i = 0; i < 2u; i++) {
            Profile *lp = (Profile *)vec_get(&c->profiles, i);
            ASSERT_NOT_NULL(lp);
            ASSERT_EQ(lp->run_as_admin, (int)i);
            ASSERT_EQ(config_profile_as_admin(lp), (int)i);
        }
        ASSERT_EQ(config_save(c, TMP_CFG), 0);
        config_free(c);
    }
    remove(TMP_CFG);
    TEST_END();
}

int test_config_profile_admin_missing_or_bad_is_off(void)
{
    TEST_BEGIN();
    static const char *const k_tail[] = {
        "", ", \"run_as_admin\": \"yes\"", ", \"run_as_admin\": 1", ", \"run_as_admin\": null"
    };
    for (size_t i = 0; i < sizeof(k_tail) / sizeof(k_tail[0]); i++) {
        char text[256];
        (void)snprintf(text, sizeof(text), "{\"settings\": {}, \"profiles\": ["
                       "{\"name\": \"A\", \"kind\": \"local\"%s}]}", k_tail[i]);
        ASSERT_TRUE(cfg_write_text(text));
        Config *c = config_load(TMP_CFG);
        ASSERT_NOT_NULL(c);
        ASSERT_EQ(((Profile *)vec_get(&c->profiles, 0u))->run_as_admin, 0);
        config_free(c);
    }
    remove(TMP_CFG);
    TEST_END();
}

/* Only a local shell can run as administrator, whatever the file says. */
int test_config_profile_admin_only_for_local(void)
{
    TEST_BEGIN();
    Profile *p = config_profile_new();
    ASSERT_NOT_NULL(p);
    p->run_as_admin = 1;
    ASSERT_EQ(config_profile_as_admin(p), 0);   /* kind "ssh" */
    (void)snprintf(p->kind, sizeof(p->kind), "%s", "telnet");
    ASSERT_EQ(config_profile_as_admin(p), 0);
    (void)snprintf(p->kind, sizeof(p->kind), "%s", "local");
    ASSERT_EQ(config_profile_as_admin(p), 1);
    ASSERT_EQ(config_profile_as_admin(NULL), 0);
    config_profile_free(p);
    TEST_END();
}

/* Changing the voice provider and saving keeps the old key, bound to its provider. */
int test_config_stt_key_survives_provider_change(void)
{
    TEST_BEGIN();
    const char *path = TEST_TMP("nutshell_stt_bind.config");
    Config *cfg = config_new_default();
    Settings *s = &cfg->settings;
    s->voice_stt_use_ai = 0;
    snprintf(s->voice_stt_provider, sizeof s->voice_stt_provider, "groq");
    snprintf(s->stt_api_key, sizeof s->stt_api_key, "gsk-made-up");
    ASSERT_EQ(config_save(cfg, path), 0);
    config_free(cfg);
    Config *l = config_load(path);
    ASSERT_NOT_NULL(l);
    if (l) {
        ASSERT_STR_EQ(l->settings.stt_api_key_for, "groq");
        snprintf(l->settings.voice_stt_provider, sizeof l->settings.voice_stt_provider, "mistral");
        ASSERT_EQ(config_save(l, path), 0);
        config_free(l);
    }
    l = config_load(path);
    ASSERT_NOT_NULL(l);
    if (l) {
        ASSERT_STR_EQ(l->settings.voice_stt_provider, "mistral");
        ASSERT_STR_EQ(l->settings.stt_api_key, "gsk-made-up");
        ASSERT_STR_EQ(l->settings.stt_api_key_for, "groq");
        config_free(l);
    }
    remove(path);
    TEST_END();
}

/* A stored read-aloud key or binding one character too long for its field is
 * kept as the blob it came in: never cut, and saved back byte for byte. */
int test_config_tts_key_limits(void)
{
    TEST_BEGIN();
    const char *path = TEST_TMP("nutshell_tts_limits.config");
    static const struct { size_t for_len, key_len; int fits; } k[] = {
        { 0, 6, 1 },                                  /* a normal key */
        { 7, 6, 1 },
        { 0, CFG_STR_MAX - 1, 1 },                    /* exactly the maximum */
        { 7, CFG_STR_MAX - 1, 1 },
        { CFG_STR_MAX - 1, CFG_STR_MAX - 1, 1 },
        { 0, CFG_STR_MAX, 0 },                        /* one over */
        { 7, CFG_STR_MAX, 0 },
        { CFG_STR_MAX, 6, 0 },                        /* the binding one over */
    };
    for (size_t i = 0; i < sizeof k / sizeof k[0]; i++) {
        char bound_for[CFG_STR_MAX + 1], key[CFG_STR_MAX + 1], plain[2 * CFG_STR_MAX + 4];
        memset(bound_for, 'b', k[i].for_len);
        bound_for[k[i].for_len] = '\0';
        memset(key, 'k', k[i].key_len);
        key[k[i].key_len] = '\0';
        snprintf(plain, sizeof plain, "%s%s%s", bound_for, k[i].for_len ? "\n" : "", key);
        char blob[CFG_BLOB_MAX], json[CFG_BLOB_MAX + 128], want[CFG_BLOB_MAX + 32];
        ASSERT_EQ(crypto_encrypt_dpapi(plain, blob, sizeof blob), CRYPTO_OK);
        snprintf(json, sizeof json,
                 "{\"settings\": {\"tts_api_key\": \"%s\"}, \"profiles\": []}", blob);
        snprintf(want, sizeof want, "\"tts_api_key\": \"%s\"", blob);
        FILE *f = test_fopen_private(path);
        ASSERT_NOT_NULL(f);
        if (!f) break;
        fputs(json, f);
        fclose(f);
        /* load, save, load */
        for (int pass = 0; pass < 2; pass++) {
            Config *c = config_load(path);
            ASSERT_NOT_NULL(c);
            if (!c) break;
            ASSERT_STR_EQ(c->settings.tts_api_key, k[i].fits ? key : "");
            ASSERT_STR_EQ(c->settings.tts_api_key_for, k[i].fits ? bound_for : "");
            ASSERT_STR_EQ(c->settings.tts_api_key_enc_preserved, k[i].fits ? "" : blob);
            if (pass == 0) {
                ASSERT_EQ(config_save(c, path), 0);
                char text[8192] = "";
                f = fopen(path, "r");
                ASSERT_NOT_NULL(f);
                if (f) {
                    text[fread(text, 1, sizeof text - 1, f)] = '\0';
                    fclose(f);
                }
                if (!k[i].fits) ASSERT_TRUE(strstr(text, want) != NULL);
            }
            config_free(c);
        }
    }
    remove(path);
    TEST_END();
}

/* The text of the config file, unencrypted secrets and all, is zeroed before
 * it is freed: the file buffer and the parsed tree's strings. */
#define WIPE_SECRET "bare-plaintext-secret"
static size_t g_wipe_file_len;
static int g_wipe_seen[2], g_wipe_left, g_wipe_file_dirty;

static void wipe_probe(const char *p, size_t len, int wiped)
{
    const size_t n = strlen(WIPE_SECRET);
    int found = 0;
    for (size_t i = 0; i + n <= len; i++)
        if (memcmp(p + i, WIPE_SECRET, n) == 0) found = 1;
    const int is_file = len == g_wipe_file_len;
    if (!wiped) {
        if (found) g_wipe_seen[is_file] = 1;
        return;
    }
    if (found) g_wipe_left++;
    for (size_t i = 0; i < len; i++)
        if (p[i] != 0) { g_wipe_file_dirty += is_file; break; }
}

int test_config_load_wipes_file_text(void)
{
    TEST_BEGIN();
    const char *path = TEST_TMP("nutshell_wipe.config");
    static const struct { const char *text; int ok, tree; } k[] = {
        /* loads */
        { "{\"settings\": {\"ai_api_key\": \"" WIPE_SECRET "\"}, \"profiles\": []}", 1, 1 },
        /* does not parse */
        { "{\"settings\": {\"ai_api_key\": \"" WIPE_SECRET "\"", 0, 0 },
        /* parses, but is not a config */
        { "[{\"password\": \"" WIPE_SECRET "\"}]", 0, 1 },
    };
    for (size_t i = 0; i < sizeof k / sizeof k[0]; i++) {
        FILE *f = test_fopen_private(path);
        ASSERT_NOT_NULL(f);
        if (!f) break;
        fputs(k[i].text, f);
        fclose(f);
        g_wipe_file_len = strlen(k[i].text) + 1u;
        g_wipe_seen[0] = g_wipe_seen[1] = g_wipe_left = g_wipe_file_dirty = 0;
        ConfigLoadReport rep;
        g_config_wipe_hook = wipe_probe;
        Config *c = config_load_report(path, &rep);
        g_config_wipe_hook = NULL;
        ASSERT_EQ(c != NULL, k[i].ok);
        ASSERT_EQ(g_wipe_seen[1], 1);       /* the file buffer held it */
        ASSERT_EQ(g_wipe_seen[0], k[i].tree); /* and so did the tree */
        ASSERT_EQ(g_wipe_left, 0);
        ASSERT_EQ(g_wipe_file_dirty, 0);
        config_free(c);
        if (rep.bad_path[0]) remove(rep.bad_path);
        remove(path);
    }
    TEST_END();
}
