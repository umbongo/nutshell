#include "test_framework.h"
#include "admin_shell.h"
#include <stdlib.h>
#include <string.h>

#define ID "0123456789abcdef0123456789abcdef"

static AdminShellArgs good_args(void)
{
    AdminShellArgs a;
    memset(&a, 0, sizeof(a));
    (void)snprintf(a.id, sizeof(a.id), "%s", ID);
    a.server_pid = 4321ul;
    a.cols = 120;
    a.rows = 40;
    (void)snprintf(a.shell, sizeof(a.shell), "%s", "C:\\x\\cmd.exe");
    return a;
}

int test_admin_shell_args_build_text(void)
{
    TEST_BEGIN();
    AdminShellArgs a = good_args();
    char out[256];
    ASSERT_EQ(admin_shell_args_build(&a, out, sizeof(out)), 1);
    ASSERT_STR_EQ(out, "--admin-shell " ID " 4321 120 40 \"C:\\x\\cmd.exe\"");
    (void)snprintf(a.shell, sizeof(a.shell), "%s",
                   "\"C:\\Program Files\\x y\\sh.exe\" -c a\\");
    ASSERT_EQ(admin_shell_args_build(&a, out, sizeof(out)), 1);
    ASSERT_STR_EQ(out, "--admin-shell " ID " 4321 120 40 "
                       "\"\\\"C:\\Program Files\\x y\\sh.exe\\\" -c a\\\\\"");
    TEST_END();
}

int test_admin_shell_quote_arg_rules(void)
{
    TEST_BEGIN();
    char out[64];
    ASSERT_EQ(admin_shell_quote_arg("a\\\\\"b", out, sizeof(out)), strlen("\"a\\\\\\\\\\\"b\""));
    ASSERT_STR_EQ(out, "\"a\\\\\\\\\\\"b\"");       /* 2 slashes + quote: 4 + \" */
    ASSERT_TRUE(admin_shell_quote_arg("a\\b", out, sizeof(out)) > 0u);
    ASSERT_STR_EQ(out, "\"a\\b\"");
    /* Exact fit, then one byte short. */
    ASSERT_EQ(admin_shell_quote_arg("abc", out, 6u), (size_t)5);
    ASSERT_STR_EQ(out, "\"abc\"");
    ASSERT_EQ(admin_shell_quote_arg("abc", out, 5u), (size_t)0);
    ASSERT_STR_EQ(out, "");
    ASSERT_EQ(admin_shell_quote_arg("", out, 3u), (size_t)2);
    ASSERT_EQ(admin_shell_quote_arg("", out, 2u), (size_t)0);
    ASSERT_EQ(admin_shell_quote_arg(NULL, out, sizeof(out)), (size_t)0);
    TEST_END();
}

int test_admin_shell_args_build_refuses_bad(void)
{
    TEST_BEGIN();
    char out[256];
    AdminShellArgs a = good_args();
    a.id[5] = 'G';
    ASSERT_EQ(admin_shell_args_build(&a, out, sizeof(out)), 0);
    ASSERT_STR_EQ(out, "");
    a = good_args(); a.id[31] = '\0';
    ASSERT_EQ(admin_shell_args_build(&a, out, sizeof(out)), 0);
    a = good_args(); a.server_pid = 0ul;
    ASSERT_EQ(admin_shell_args_build(&a, out, sizeof(out)), 0);
    a = good_args(); a.cols = 0;
    ASSERT_EQ(admin_shell_args_build(&a, out, sizeof(out)), 0);
    a = good_args(); a.rows = 0x8000;
    ASSERT_EQ(admin_shell_args_build(&a, out, sizeof(out)), 0);
    a = good_args(); a.shell[0] = '\0';
    ASSERT_EQ(admin_shell_args_build(&a, out, sizeof(out)), 0);
    a = good_args();
    ASSERT_EQ(admin_shell_args_build(&a, out, 40u), 0);
    ASSERT_STR_EQ(out, "");
    TEST_END();
}

int test_admin_shell_cmd_is_absolute(void)
{
    TEST_BEGIN();
    ASSERT_TRUE(admin_shell_cmd_is_absolute("C:\\a\\b.exe -x"));
    ASSERT_TRUE(admin_shell_cmd_is_absolute("\"d:/a b/c.exe\" -x"));
    ASSERT_TRUE(admin_shell_cmd_is_absolute("\\\\server\\share\\c.exe"));
    ASSERT_TRUE(!admin_shell_cmd_is_absolute(NULL));
    ASSERT_TRUE(!admin_shell_cmd_is_absolute("\""));
    ASSERT_TRUE(!admin_shell_cmd_is_absolute("C:"));
    ASSERT_TRUE(!admin_shell_cmd_is_absolute("1:\\a.exe"));
    ASSERT_TRUE(!admin_shell_cmd_is_absolute("\\\\"));
    ASSERT_TRUE(!admin_shell_cmd_is_absolute("powershell.exe -c C:\\x"));
    TEST_END();
}

int test_admin_shell_set_command(void)
{
    TEST_BEGIN();
    AdminShellArgs a = good_args();
    ASSERT_EQ(admin_shell_set_command(&a, "C:\\w\\cmd.exe", "C:\\w\\cmd.exe /k rem x"), 1);
    ASSERT_STR_EQ(a.shell, "\"C:\\w\\cmd.exe\" /k rem x");
    ASSERT_EQ(admin_shell_set_command(&a, "C:\\w\\cmd.exe", "  C:\\w\\cmd.exe"), 1);
    ASSERT_STR_EQ(a.shell, "\"C:\\w\\cmd.exe\"");
    ASSERT_EQ(admin_shell_set_command(&a, "C:\\a b\\c.exe", "\"C:\\a b\\c.exe\" -i"), 1);
    ASSERT_STR_EQ(a.shell, "\"C:\\a b\\c.exe\" -i");
    /* Not a full path, or a line that does not start with the program. */
    ASSERT_EQ(admin_shell_set_command(&a, "cmd.exe", "cmd.exe"), 0);
    ASSERT_STR_EQ(a.shell, "");
    ASSERT_EQ(admin_shell_set_command(&a, "C:\\a", "C:\\ab"), 0);
    ASSERT_EQ(admin_shell_set_command(&a, "", "C:\\a"), 0);
    /* The two quotes no longer fit. */
    char big[ADMIN_SHELL_CMD_MAX];
    memset(big, 'x', sizeof(big) - 1u);
    memcpy(big, "C:\\", 3u);
    big[sizeof(big) - 1u] = '\0';
    ASSERT_EQ(admin_shell_set_command(&a, big, big), 0);
    big[sizeof(big) - 3u] = '\0';
    ASSERT_EQ(admin_shell_set_command(&a, big, big), 1);
    TEST_END();
}

int test_admin_shell_args_parse(void)
{
    TEST_BEGIN();
    char *ok[] = { "nutshell.exe", "--admin-shell", ID, "4321", "120", "40", "C:\\x\\cmd.exe /k dir" };
    AdminShellArgs a;
    ASSERT_EQ(admin_shell_is_helper(7, ok), 1);
    ASSERT_EQ(admin_shell_args_parse(7, ok, &a), 1);
    ASSERT_STR_EQ(a.id, ID);
    ASSERT_EQ(a.server_pid, 4321ul);
    ASSERT_EQ(a.cols, 120);
    ASSERT_EQ(a.rows, 40);
    ASSERT_STR_EQ(a.shell, "C:\\x\\cmd.exe /k dir");
    /* Nothing the helper would have to search for. */
    char *search[] = { "", "cmd.exe", "\"cmd.exe\"", ".\\cmd.exe", "C:cmd.exe", "\\cmd.exe" };
    for (size_t i = 0; i < sizeof(search) / sizeof(search[0]); i++) {
        char *w[7];
        memcpy(w, ok, sizeof(w));
        w[6] = search[i];
        ASSERT_EQ(admin_shell_args_parse(7, w, &a), 0);
    }
    ASSERT_EQ(admin_shell_args_parse(6, ok, &a), 0);
    char *bad_num[] = { "0", "-1", "+5", " 5", "5x", "", "99999999999999999999" };
    for (size_t i = 0; i < sizeof(bad_num) / sizeof(bad_num[0]); i++) {
        for (int slot = 3; slot <= 5; slot++) {
            char *v[7];
            memcpy(v, ok, sizeof(v));
            v[slot] = bad_num[i];
            ASSERT_EQ(admin_shell_args_parse(7, v, &a), 0);
        }
    }
    char *v[7];
    memcpy(v, ok, sizeof(v));
    v[4] = "32768";
    ASSERT_EQ(admin_shell_args_parse(7, v, &a), 0);
    memcpy(v, ok, sizeof(v));
    v[2] = "0123456789abcdef0123456789abcdef0";
    ASSERT_EQ(admin_shell_args_parse(7, v, &a), 0);
    char big[ADMIN_SHELL_CMD_MAX + 1];
    memset(big, 'x', sizeof(big) - 1u);
    memcpy(big, "C:\\", 3u);
    big[sizeof(big) - 1u] = '\0';
    memcpy(v, ok, sizeof(v));
    v[6] = big;
    ASSERT_EQ(admin_shell_args_parse(7, v, &a), 0);
    big[sizeof(big) - 2u] = '\0';
    ASSERT_EQ(admin_shell_args_parse(7, v, &a), 1);
    char *other[] = { "nutshell.exe", "--local" };
    ASSERT_EQ(admin_shell_is_helper(2, other), 0);
    ASSERT_EQ(admin_shell_is_helper(1, other), 0);
    TEST_END();
}

/* Two frames cut at every possible place come out the same. */
int test_admin_frame_split_anywhere(void)
{
    TEST_BEGIN();
    unsigned char s[64];
    size_t n = 0;
    admin_frame_head(s, ADMIN_FRAME_OUTPUT, 5u); n += 5u;
    memcpy(s + n, "hello", 5u); n += 5u;
    admin_frame_head(s + n, ADMIN_FRAME_EXIT, 4u); n += 5u;
    admin_put_u32(s + n, 0xC000013Au); n += 4u;
    AdminFrameDec *d = (AdminFrameDec *)calloc(1u, sizeof(*d));
    ASSERT_NOT_NULL(d);
    for (size_t cut = 0; d && cut <= n; cut++) {
        memset(d, 0, sizeof(*d));
        int seen = 0;
        for (int part = 0; part < 2; part++) {
            const unsigned char *p = part ? s + cut : s;
            size_t left = part ? n - cut : cut;
            int type = 0, rc;
            const unsigned char *body = NULL;
            size_t len = 0;
            while ((rc = admin_frame_next(d, &p, &left, &type, &body, &len)) == 1) {
                if (seen == 0) {
                    ASSERT_EQ(type, (int)ADMIN_FRAME_OUTPUT);
                    ASSERT_EQ(len, (size_t)5);
                    ASSERT_STR_EQ((const char *)body, "hello");
                } else {
                    ASSERT_EQ(type, (int)ADMIN_FRAME_EXIT);
                    ASSERT_EQ(len, (size_t)4);
                    ASSERT_EQ(admin_get_u32(body), 0xC000013Au);
                }
                seen++;
            }
            ASSERT_EQ(rc, 0);
            ASSERT_EQ(left, (size_t)0);
        }
        ASSERT_EQ(seen, 2);
    }
    free(d);
    TEST_END();
}

int test_admin_frame_limits(void)
{
    TEST_BEGIN();
    AdminFrameDec *d = (AdminFrameDec *)calloc(1u, sizeof(*d));
    ASSERT_NOT_NULL(d);
    if (!d) { TEST_END(); }
    int type = 0;
    const unsigned char *body = NULL;
    size_t len = 0;
    unsigned char h[5];

    /* An empty frame is whole as soon as its header is. */
    admin_frame_head(h, ADMIN_FRAME_READY, 0u);
    const unsigned char *p = h;
    size_t n = sizeof(h);
    ASSERT_EQ(admin_frame_next(d, &p, &n, &type, &body, &len), 1);
    ASSERT_EQ(type, (int)ADMIN_FRAME_READY);
    ASSERT_EQ(len, (size_t)0);

    /* The largest payload is taken, NUL included. */
    unsigned char *big = (unsigned char *)malloc(5u + ADMIN_FRAME_MAX);
    ASSERT_NOT_NULL(big);
    if (big) {
        admin_frame_head(big, ADMIN_FRAME_INPUT, ADMIN_FRAME_MAX);
        memset(big + 5, 'a', ADMIN_FRAME_MAX);
        p = big; n = 5u + ADMIN_FRAME_MAX;
        ASSERT_EQ(admin_frame_next(d, &p, &n, &type, &body, &len), 1);
        ASSERT_EQ(len, ADMIN_FRAME_MAX);
        ASSERT_EQ((int)body[len], 0);
        free(big);
    }

    /* One more is refused, and the stream stays broken. */
    admin_frame_head(h, ADMIN_FRAME_INPUT, ADMIN_FRAME_MAX + 1u);
    p = h; n = sizeof(h);
    ASSERT_EQ(admin_frame_next(d, &p, &n, &type, &body, &len), -1);
    admin_frame_head(h, ADMIN_FRAME_READY, 0u);
    p = h; n = sizeof(h);
    ASSERT_EQ(admin_frame_next(d, &p, &n, &type, &body, &len), -1);

    memset(d, 0, sizeof(*d));
    h[0] = 99;
    p = h; n = sizeof(h);
    ASSERT_EQ(admin_frame_next(d, &p, &n, &type, &body, &len), -1);
    free(d);
    TEST_END();
}

int test_admin_shell_numbers(void)
{
    TEST_BEGIN();
    unsigned char b[4];
    admin_put_u16(b, 0x1234u);
    ASSERT_EQ((int)b[0], 0x34);
    ASSERT_EQ(admin_get_u16(b), 0x1234u);
    admin_put_u32(b, 0x89ABCDEFu);
    ASSERT_EQ((int)b[0], 0xEF);
    ASSERT_EQ(admin_get_u32(b), 0x89ABCDEFu);
    TEST_END();
}
