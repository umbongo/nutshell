/* tests/test_reconnect_platform.c -- an edited platform applies on reconnect
 * (src/core/reconnect_platform.c). */
#include "test_framework.h"
#include "reconnect_platform.h"
#include "cmd_classify.h"
#include <stdio.h>
#include <string.h>

static Profile *add(Config *cfg, const char *name, const char *kind,
                    const char *host, const char *platform)
{
    Profile *p = config_profile_new();
    (void)snprintf(p->name, sizeof(p->name), "%s", name);
    (void)snprintf(p->kind, sizeof(p->kind), "%s", kind);
    (void)snprintf(p->host, sizeof(p->host), "%s", host);
    (void)snprintf(p->platform, sizeof(p->platform), "%s", platform);
    vec_push(&cfg->profiles, p);
    return p;
}

int test_reconnect_own_profile_is_matched_by_name_too(void)
{
    TEST_BEGIN();
    Config *cfg = config_new_default();
    ASSERT_NOT_NULL(cfg);
    Profile *first  = add(cfg, "as-linux", "ssh", "10.0.0.1", "linux");
    Profile *second = add(cfg, "as-cisco", "ssh", "10.0.0.1", "cisco-ios");
    Profile *cmd    = add(cfg, "cmd", "local", "", "auto");
    Profile *wsl    = add(cfg, "wsl", "local", "", "linux");

    Profile tab = *second;
    ASSERT_TRUE(reconnect_own_profile(cfg, &tab) == second);
    tab = *first;
    ASSERT_TRUE(reconnect_own_profile(cfg, &tab) == first);
    tab = *wsl;
    ASSERT_TRUE(reconnect_own_profile(cfg, &tab) == wsl);
    tab = *cmd;
    ASSERT_TRUE(reconnect_own_profile(cfg, &tab) == cmd);

    /* Renamed, or pointed somewhere else: not this tab's profile any more. */
    tab = *second;
    (void)snprintf(tab.name, sizeof(tab.name), "%s", "old name");
    ASSERT_TRUE(reconnect_own_profile(cfg, &tab) == NULL);
    tab = *second;
    tab.port = 2222;
    ASSERT_TRUE(reconnect_own_profile(cfg, &tab) == NULL);
    tab = *second;
    (void)snprintf(tab.host, sizeof(tab.host), "%s", "10.0.0.2");
    ASSERT_TRUE(reconnect_own_profile(cfg, &tab) == NULL);
    ASSERT_TRUE(reconnect_own_profile(NULL, &tab) == NULL);
    ASSERT_TRUE(reconnect_own_profile(cfg, NULL) == NULL);
    config_free(cfg);
    TEST_END();
}

int test_reconnect_named_platform_is_set_and_locked(void)
{
    TEST_BEGIN();
    /* An auto session that had resolved to Linux, now pinned to a device. */
    int platform = CMD_PLATFORM_LINUX, locked = 0, scanned = 1, ticks = 7;
    reconnect_apply_platform("cisco-ios", &platform, &locked, &scanned, &ticks);
    ASSERT_EQ(platform, (int)cmd_platform_from_name("cisco-ios"));
    ASSERT_TRUE(platform != CMD_PLATFORM_UNKNOWN);
    ASSERT_EQ(locked, 1);
    ASSERT_EQ(scanned, 0);
    ASSERT_EQ(ticks, 0);
    TEST_END();
}

int test_reconnect_auto_releases_a_lock(void)
{
    TEST_BEGIN();
    int platform = (int)cmd_platform_from_name("cisco-ios");
    int locked = 1, scanned = 1, ticks = 3;
    reconnect_apply_platform("auto", &platform, &locked, &scanned, &ticks);
    ASSERT_EQ(platform, CMD_PLATFORM_UNKNOWN);
    ASSERT_EQ(locked, 0);
    ASSERT_EQ(scanned, 0);
    ASSERT_EQ(ticks, 0);
    TEST_END();
}

int test_reconnect_auto_keeps_a_detected_platform(void)
{
    TEST_BEGIN();
    int platform = CMD_PLATFORM_LINUX, locked = 0, scanned = 1, ticks = 5;
    reconnect_apply_platform("auto", &platform, &locked, &scanned, &ticks);
    ASSERT_EQ(platform, CMD_PLATFORM_LINUX);
    ASSERT_EQ(locked, 0);
    ASSERT_EQ(scanned, 1);
    ASSERT_EQ(ticks, 5);
    reconnect_apply_platform(NULL, &platform, &locked, &scanned, &ticks);
    ASSERT_EQ(platform, CMD_PLATFORM_LINUX);
    ASSERT_EQ(scanned, 1);
    TEST_END();
}
