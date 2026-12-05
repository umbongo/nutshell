#include "test_framework.h"
#include "term.h"
#include <string.h>

/* OSC 10/11 colour queries are answered into term->reply; OSC 0/2 set the
 * title (cut at 127 bytes on a whole UTF-8 character). */

static void feed(Terminal *t, const char *s) { term_process(t, s, strlen(s)); }

static void feed1(Terminal *t, const char *s)
{
    for (size_t i = 0; s[i]; i++) term_process(t, s + i, 1);
}

static Terminal *mk(void)
{
    Terminal *t = term_init(24, 80, 20);
    term_set_default_colors(t, 0xCDD6F4u, 0x1E1E2Eu);
    return t;
}

int test_osc11_query_bel(void)
{
    TEST_BEGIN();
    Terminal *t = mk();
    char buf[256];
    feed(t, "\x1b]11;?\x07");
    size_t n = term_take_reply(t, buf, sizeof(buf));
    ASSERT_EQ((int)n, 24);
    ASSERT_TRUE(memcmp(buf, "\x1b]11;rgb:1e1e/1e1e/2e2e\x07", 24) == 0);
    ASSERT_EQ((int)term_take_reply(t, buf, sizeof(buf)), 0);
    term_free(t);
    TEST_END();
}

int test_osc10_query_st(void)
{
    TEST_BEGIN();
    Terminal *t = mk();
    char buf[256];
    feed(t, "\x1b]10;?\x1b\\");
    size_t n = term_take_reply(t, buf, sizeof(buf));
    const char *exp = "\x1b]10;rgb:cdcd/d6d6/f4f4\x1b\\";
    ASSERT_EQ((int)n, (int)strlen(exp));
    ASSERT_TRUE(memcmp(buf, exp, n) == 0);
    ASSERT_EQ(t->lines[term_screen_to_phys(t, 0)]->len, 0);
    term_free(t);
    TEST_END();
}

int test_osc_query_split_reads(void)
{
    TEST_BEGIN();
    Terminal *t = mk();
    char buf[256];
    feed1(t, "\x1b]11;?\x07");
    size_t n = term_take_reply(t, buf, sizeof(buf));
    ASSERT_EQ((int)n, 24);
    ASSERT_TRUE(memcmp(buf, "\x1b]11;rgb:1e1e/1e1e/2e2e\x07", 24) == 0);
    feed1(t, "\x1b]10;?\x1b\\");
    const char *exp = "\x1b]10;rgb:cdcd/d6d6/f4f4\x1b\\";
    n = term_take_reply(t, buf, sizeof(buf));
    ASSERT_EQ((int)n, (int)strlen(exp));
    ASSERT_TRUE(memcmp(buf, exp, n) == 0);
    term_free(t);
    TEST_END();
}

int test_osc_reply_lower_case(void)
{
    TEST_BEGIN();
    Terminal *t = mk();
    term_set_default_colors(t, 0xCDD6F4u, 0xA0B0FFu);
    char buf[256];
    feed(t, "\x1b]11;?\x07");
    size_t n = term_take_reply(t, buf, sizeof(buf));
    ASSERT_TRUE(n > 0);
    buf[n] = '\0';
    ASSERT_TRUE(strstr(buf, "rgb:a0a0/b0b0/ffff") != NULL);
    term_free(t);
    TEST_END();
}

int test_osc_query_before_colors_set(void)
{
    TEST_BEGIN();
    Terminal *t = term_init(24, 80, 20);
    char buf[256];
    feed(t, "\x1b]11;?\x07\x1b]10;?\x07");
    ASSERT_EQ((int)term_take_reply(t, buf, sizeof(buf)), 0);
    term_free(t);
    TEST_END();
}

int test_osc_set_or_double_query_ignored(void)
{
    TEST_BEGIN();
    Terminal *t = mk();
    char buf[256];
    feed(t, "\x1b]11;#ffffff\x07");
    feed(t, "\x1b]11;?;?\x07");
    feed(t, "\x1b]11;rgb:0/0/0\x07");
    feed(t, "\x1b]12;?\x07");
    ASSERT_EQ((int)term_take_reply(t, buf, sizeof(buf)), 0);
    term_free(t);
    TEST_END();
}

int test_osc_two_queries_in_order(void)
{
    TEST_BEGIN();
    Terminal *t = mk();
    char buf[256];
    feed(t, "\x1b]10;?\x07\x1b]11;?\x07");
    size_t n = term_take_reply(t, buf, sizeof(buf));
    const char *exp = "\x1b]10;rgb:cdcd/cdcd/d6d6\x07";
    (void)exp;
    const char *e1 = "\x1b]10;rgb:cdcd/d6d6/f4f4\x07";
    const char *e2 = "\x1b]11;rgb:1e1e/1e1e/2e2e\x07";
    ASSERT_EQ((int)n, (int)(strlen(e1) + strlen(e2)));
    ASSERT_TRUE(memcmp(buf, e1, strlen(e1)) == 0);
    ASSERT_TRUE(memcmp(buf + strlen(e1), e2, strlen(e2)) == 0);
    term_free(t);
    TEST_END();
}

int test_osc_reply_full_drops_whole(void)
{
    TEST_BEGIN();
    Terminal *t = mk();
    char buf[512];
    feed(t, "\x1b]11;?\x07\x1b]11;?\x07\x1b]11;?\x07\x1b]11;?\x07\x1b]11;?\x07"
            "\x1b]11;?\x07\x1b]11;?\x07\x1b]11;?\x07\x1b]11;?\x07\x1b]11;?\x07"
            "\x1b]11;?\x07");
    ASSERT_EQ((int)t->reply_len, 240);
    ASSERT_EQ((int)term_take_reply(t, buf, sizeof(buf)), 240);
    for (int i = 0; i < 10; i++)
        ASSERT_TRUE(memcmp(buf + i * 24, "\x1b]11;rgb:1e1e/1e1e/2e2e\x07", 24) == 0);
    term_free(t);
    TEST_END();
}

int test_term_take_reply_small_cap_keeps(void)
{
    TEST_BEGIN();
    Terminal *t = mk();
    char buf[10];
    feed(t, "\x1b]11;?\x07");
    ASSERT_EQ((int)term_take_reply(t, buf, 10), 0);
    ASSERT_EQ((int)t->reply_len, 24);
    term_free(t);
    TEST_END();
}

int test_term_drop_reply(void)
{
    TEST_BEGIN();
    Terminal *t = mk();
    char buf[256];
    feed(t, "\x1b]11;?\x07");
    term_drop_reply(t);
    ASSERT_EQ((int)term_take_reply(t, buf, sizeof(buf)), 0);
    feed(t, "\x1b]11;?\x07");
    ASSERT_EQ((int)term_take_reply(t, buf, sizeof(buf)), 24);
    term_free(t);
    TEST_END();
}

int test_osc_title_utf8_cut_whole_char(void)
{
    TEST_BEGIN();
    Terminal *t = mk();
    char seq[512] = "\x1b]2;";
    for (int i = 0; i < 100; i++) strcat(seq, "\xc3\xa9");
    strcat(seq, "\x07");
    uint32_t before = t->title_seq;
    feed(t, seq);
    ASSERT_EQ((int)strlen(t->title), 126);
    ASSERT_TRUE(t->title_seq == before + 1u);
    term_free(t);
    TEST_END();
}

int test_osc_title_empty_clears(void)
{
    TEST_BEGIN();
    Terminal *t = mk();
    uint32_t before = t->title_seq;
    feed(t, "\x1b]2;abc\x07\x1b]2;\x07");
    ASSERT_STR_EQ(t->title, "");
    ASSERT_TRUE(t->title_seq == before + 2u);
    term_free(t);
    TEST_END();
}

int test_osc0_sets_title(void)
{
    TEST_BEGIN();
    Terminal *t = mk();
    feed(t, "\x1b]0;x\x07");
    ASSERT_STR_EQ(t->title, "x");
    term_free(t);
    TEST_END();
}

int test_title_survives_ris_cleared_by_clear_title(void)
{
    TEST_BEGIN();
    Terminal *t = mk();
    feed(t, "\x1b]2;keep\x07");
    feed(t, "\x1b" "c");
    ASSERT_STR_EQ(t->title, "keep");
    uint32_t before = t->title_seq;
    term_clear_title(t);
    ASSERT_STR_EQ(t->title, "");
    ASSERT_TRUE(t->title_seq == before + 1u);
    term_free(t);
    TEST_END();
}
