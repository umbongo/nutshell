#include "test_framework.h"
#include "caption_text.h"
#include <string.h>

#define VER "9.8.7"
#define APP "Nutshell v" VER
#define PFX APP " - "

static size_t fmt(const char *title, char *out, size_t cap)
{
    return caption_format(title, VER, out, cap);
}

int test_caption_plain(void)
{
    TEST_BEGIN();
    char o[512];
    ASSERT_EQ((int)fmt("vim main.c", o, sizeof(o)), (int)strlen(PFX "vim main.c"));
    ASSERT_STR_EQ(o, PFX "vim main.c");
    TEST_END();
}

int test_caption_empty_gives_app_title(void)
{
    TEST_BEGIN();
    char o[512];
    fmt(NULL, o, sizeof(o));  ASSERT_STR_EQ(o, APP);
    fmt("", o, sizeof(o));    ASSERT_STR_EQ(o, APP);
    fmt("   ", o, sizeof(o)); ASSERT_STR_EQ(o, APP);
    TEST_END();
}

int test_caption_controls_removed(void)
{
    TEST_BEGIN();
    char o[512];
    fmt("a\x01" "b\x7f" "c\xc2\x85" "d\x1b", o, sizeof(o));
    ASSERT_STR_EQ(o, PFX "abcd");
    TEST_END();
}

int test_caption_bidi_removed(void)
{
    TEST_BEGIN();
    char o[512];
    fmt("x\xe2\x80\x8ey\xe2\x80\xaez\xe2\x81\xa9", o, sizeof(o));
    ASSERT_STR_EQ(o, PFX "xyz");
    fmt("\xe2\x80\xae\x01", o, sizeof(o));
    ASSERT_STR_EQ(o, APP);
    fmt("a\xd8\x9c" "b\xe2\x80\xa8" "c\xe2\x80\xa9" "d", o, sizeof(o));
    ASSERT_STR_EQ(o, PFX "abcd");
    TEST_END();
}

int test_caption_invalid_utf8(void)
{
    TEST_BEGIN();
    char o[512];
    fmt("a\xff" "b", o, sizeof(o));
    ASSERT_STR_EQ(o, PFX "a\xef\xbf\xbd" "b");
    fmt("\xff\xfe", o, sizeof(o));
    ASSERT_STR_EQ(o, PFX "\xef\xbf\xbd\xef\xbf\xbd");
    fmt("\xe2\x82x", o, sizeof(o));
    ASSERT_STR_EQ(o, PFX "\xef\xbf\xbdx");
    TEST_END();
}

int test_caption_trims_spaces(void)
{
    TEST_BEGIN();
    char o[512];
    fmt("  vim  ", o, sizeof(o));
    ASSERT_STR_EQ(o, PFX "vim");
    TEST_END();
}

int test_caption_cut_whole_code_point(void)
{
    TEST_BEGIN();
    char o[512];
    const char *emoji = "\xf0\x9f\x98\x80";
    ASSERT_EQ((int)fmt(emoji, o, sizeof(PFX) + 4), (int)sizeof(PFX) + 3);
    ASSERT_STR_EQ(o, PFX "\xf0\x9f\x98\x80");
    ASSERT_EQ((int)fmt(emoji, o, sizeof(PFX) + 3), (int)sizeof(PFX) - 1);
    ASSERT_STR_EQ(o, PFX);
    o[0] = 'Q';
    ASSERT_EQ((int)fmt(emoji, o, 0), 0);
    ASSERT_EQ(o[0], 'Q');
    TEST_END();
}

int test_caption_version_is_a_prefix_the_title_cannot_replace(void)
{
    TEST_BEGIN();
    char o[512];
    fmt("Nutshell v0.0.1 - fake", o, sizeof(o));
    ASSERT_TRUE(strncmp(o, PFX, strlen(PFX)) == 0);
    ASSERT_STR_EQ(o, PFX "Nutshell v0.0.1 - fake");
    /* no version: plain "Nutshell", no dangling " v" */
    ASSERT_EQ((int)caption_format(NULL, NULL, o, sizeof(o)), 8);
    ASSERT_STR_EQ(o, "Nutshell");
    ASSERT_EQ((int)caption_format("", "", o, sizeof(o)), 8);
    ASSERT_STR_EQ(o, "Nutshell");
    caption_format("x", NULL, o, sizeof(o));
    ASSERT_STR_EQ(o, "Nutshell - x");
    TEST_END();
}
