/* tests/test_conpty_anchor.c -- the per-session anchor decision
 * (src/core/conpty_anchor.c, spec 2026-12-05-conpty-anchor-design.md 4.1). */

#include "test_framework.h"
#include "conpty_anchor.h"
#include <stdio.h>
#include <string.h>

int test_top_anchor_mode_names_round_trip(void)
{
    TEST_BEGIN();
    ASSERT_STR_EQ(top_anchor_mode_name(TOP_ANCHOR_AUTO), "auto");
    ASSERT_STR_EQ(top_anchor_mode_name(TOP_ANCHOR_OFF), "off");
    ASSERT_STR_EQ(top_anchor_mode_name(TOP_ANCHOR_ON), "on");
    ASSERT_STR_EQ(top_anchor_mode_name((TopAnchorMode)99), "auto");
    for (int m = TOP_ANCHOR_AUTO; m <= TOP_ANCHOR_ON; m++) {
        ASSERT_EQ((int)top_anchor_mode_from_name(top_anchor_mode_name((TopAnchorMode)m)), m);
    }
    ASSERT_EQ((int)TOP_ANCHOR_AUTO, 0);
    ASSERT_EQ((int)TOP_ANCHOR_OFF, 1);
    ASSERT_EQ((int)TOP_ANCHOR_ON, 2);
    TEST_END();
}

int test_top_anchor_mode_unknown_is_auto(void)
{
    TEST_BEGIN();
    ASSERT_EQ((int)top_anchor_mode_from_name(NULL), (int)TOP_ANCHOR_AUTO);
    ASSERT_EQ((int)top_anchor_mode_from_name(""), (int)TOP_ANCHOR_AUTO);
    ASSERT_EQ((int)top_anchor_mode_from_name("ON"), (int)TOP_ANCHOR_AUTO);
    ASSERT_EQ((int)top_anchor_mode_from_name("top"), (int)TOP_ANCHOR_AUTO);
    ASSERT_EQ((int)top_anchor_mode_from_name("off "), (int)TOP_ANCHOR_AUTO);
    TEST_END();
}

int test_ssh_banner_is_windows_accepts(void)
{
    TEST_BEGIN();
    ASSERT_TRUE(ssh_banner_is_windows("SSH-2.0-OpenSSH_for_Windows_9.5"));
    ASSERT_TRUE(ssh_banner_is_windows("OpenSSH_for_Windows_8.1"));
    ASSERT_TRUE(ssh_banner_is_windows("ssh-2.0-openssh_for_windows_9.5"));
    TEST_END();
}

int test_ssh_banner_is_windows_rejects(void)
{
    TEST_BEGIN();
    ASSERT_FALSE(ssh_banner_is_windows("SSH-2.0-OpenSSH_9.6p1 Ubuntu-3ubuntu13"));
    ASSERT_FALSE(ssh_banner_is_windows("SSH-2.0-Cisco-1.25"));
    ASSERT_FALSE(ssh_banner_is_windows("SSH-2.0-OpenSSH_for_Window"));
    ASSERT_FALSE(ssh_banner_is_windows(""));
    ASSERT_FALSE(ssh_banner_is_windows(NULL));
    TEST_END();
}

int test_session_anchor_for_table(void)
{
    TEST_BEGIN();
    const char *banners[] = { NULL, "SSH-2.0-OpenSSH_for_Windows_9.5",
                              "SSH-2.0-OpenSSH_9.6p1 Ubuntu-3ubuntu13" };
    for (int m = TOP_ANCHOR_AUTO; m <= TOP_ANCHOR_ON; m++) {
        for (int b = 0; b < 3; b++) {
            ASSERT_EQ((int)session_anchor_for(PROFILE_KIND_LOCAL, (TopAnchorMode)m, banners[b]),
                      (int)TERM_ANCHOR_TOP);
            ASSERT_EQ((int)session_anchor_for(PROFILE_KIND_TELNET, (TopAnchorMode)m, banners[b]),
                      (int)TERM_ANCHOR_BOTTOM);
        }
    }
    for (int b = 0; b < 3; b++) {
        ASSERT_EQ((int)session_anchor_for(PROFILE_KIND_SSH, TOP_ANCHOR_OFF, banners[b]),
                  (int)TERM_ANCHOR_BOTTOM);
        ASSERT_EQ((int)session_anchor_for(PROFILE_KIND_SSH, TOP_ANCHOR_ON, banners[b]),
                  (int)TERM_ANCHOR_TOP);
    }
    ASSERT_EQ((int)session_anchor_for(PROFILE_KIND_SSH, TOP_ANCHOR_AUTO, NULL),
              (int)TERM_ANCHOR_BOTTOM);
    ASSERT_EQ((int)session_anchor_for(PROFILE_KIND_SSH, TOP_ANCHOR_AUTO, banners[1]),
              (int)TERM_ANCHOR_TOP);
    ASSERT_EQ((int)session_anchor_for(PROFILE_KIND_SSH, TOP_ANCHOR_AUTO, banners[2]),
              (int)TERM_ANCHOR_BOTTOM);
    TEST_END();
}

int test_top_anchor_carry(void)
{
    TEST_BEGIN();
    char t[16] = "";
    top_anchor_carry(t, sizeof t, "on");
    ASSERT_STR_EQ(t, "on");
    snprintf(t, sizeof t, "%s", "off");
    top_anchor_carry(t, sizeof t, "on");
    ASSERT_STR_EQ(t, "off");
    t[0] = '\0';
    top_anchor_carry(t, sizeof t, NULL);
    ASSERT_STR_EQ(t, "auto");
    t[0] = '\0';
    top_anchor_carry(t, sizeof t, "");
    ASSERT_STR_EQ(t, "auto");
    t[0] = '\0';
    top_anchor_carry(t, sizeof t, "sideways");
    ASSERT_STR_EQ(t, "sideways");
    char small[4] = "";
    top_anchor_carry(small, sizeof small, "sideways");
    ASSERT_STR_EQ(small, "sid");
    top_anchor_carry(NULL, 0, "on");
    TEST_END();
}

int test_ssh_banner_for_log(void)
{
    TEST_BEGIN();
    char out[SSH_BANNER_LOG_MAX + 1];
    ssh_banner_for_log(NULL, out, sizeof out);
    ASSERT_STR_EQ(out, "-");

    ssh_banner_for_log("SSH-2.0-a\x01" "b\xC3", out, sizeof out);
    ASSERT_STR_EQ(out, "SSH-2.0-a?b?");

    char big[101];
    for (int i = 0; i < 100; i++) big[i] = (char)('a' + i % 26);
    big[100] = '\0';
    ssh_banner_for_log(big, out, sizeof out);
    ASSERT_EQ((int)strlen(out), 64);
    ASSERT_TRUE(strncmp(out, big, 64) == 0);

    char small[8];
    ssh_banner_for_log(big, small, sizeof small);
    ASSERT_EQ((int)strlen(small), 7);
    ASSERT_TRUE(strncmp(small, big, 7) == 0);

    char one[1] = { 'x' };
    ssh_banner_for_log(big, one, sizeof one);
    ASSERT_EQ((int)one[0], 0);
    ssh_banner_for_log(big, NULL, 0); /* no crash */
    TEST_END();
}
