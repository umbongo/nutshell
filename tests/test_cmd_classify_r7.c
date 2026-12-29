/* tests/test_cmd_classify_r7.c
 *
 * Security review 2026-12-05, round 7 (fixes for a claude-fable-5-2
 * re-review of 8f55c2d). The rules behind the rows:
 *  - ANSI-C quoting ($'...') opens only at a real start: a "$'" outside any
 *    quotes, its '$' not escaped. The '$' that ends a single-quoted string
 *    ('^$') or sits inside double quotes ("x$'") opens nothing, so the path
 *    after it is still read. The plain reading (no decoding) is always
 *    scanned too; the decoded one is an extra reading;
 *  - finding a brace group is one pass, so a word of a thousand unclosed
 *    braces costs no more than its length; with the work budget gone, a
 *    printf word counts as holding a brace list (fail closed). */
#include "test_framework.h"
#include "cmd_classify.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <stdarg.h>

/* Appends a formatted string at offset o of b (capacity cap). A truncated or
 * failed write leaves o unchanged, so the offset never passes the buffer. */
static size_t r7_appendf(char *b, size_t cap, size_t o, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
static size_t r7_appendf(char *b, size_t cap, size_t o, const char *fmt, ...) {
    if (o >= cap) return o;
    va_list ap;
    va_start(ap, fmt);
    int w = vsnprintf(b + o, cap - o, fmt, ap);
    va_end(ap);
    if (w < 0 || (size_t)w >= cap - o) return o;
    return o + (size_t)w;
}

#define R7_ANY_LEVEL ((CmdSafetyLevel)-1)

typedef struct {
    const char *cmd;
    CmdSafetyLevel level;   /* R7_ANY_LEVEL: only the marker is checked */
    int marker;
} R7Row;

static const R7Row r7_rows[] = {
    /* NEW 1: a '$' closing a single-quoted string, or inside double quotes */
    { "grep -v '^$' \"/etc/shadow\"", CMD_SENSITIVE, 1 },
    { "grep -c 'bash$' /etc/sh\\adow", CMD_SENSITIVE, 1 },
    { "grep 'nologin$' \"$HOME/.aws/credentials\"", CMD_SENSITIVE, 1 },
    { "tail -n1 '$' \".env\"", CMD_SENSITIVE, 1 },
    { "grep -v '^$' ~/.\"netrc\"", CMD_SENSITIVE, 1 },
    { "grep -v '^$' \"/proc/self/environ\"", CMD_SENSITIVE, 1 },
    { "echo \"x$'\" \"/etc/shadow\"", CMD_SENSITIVE, 1 },
    { "sudo grep -v '^$' \"/etc/shadow\"", CMD_WRITE, 1 },
    { "echo \"$(grep -v '^$' \"/etc/shadow\")\"", CMD_SENSITIVE, 1 },
    /* the same, from the review's first probe set */
    { "cat '$' /etc/sh\\adow", CMD_SENSITIVE, 1 },
    { "cat '$' /etc/sh\\adow ''", CMD_SENSITIVE, 1 },
    { "cat '$' .e\\nv", CMD_SENSITIVE, 1 },
    { "cat '$' .e\\\\nv", CMD_SENSITIVE, 1 },
    { "cat '$' ~/.aws/cr\\edentials", CMD_SENSITIVE, 1 },
    { "cat '$' ~/.\\aws/credentials", CMD_SENSITIVE, 1 },
    { "grep -c '$' /etc/sh\\adow", CMD_SENSITIVE, 1 },
    { "grep '^root:.*$' /etc/sh\\adow", CMD_SENSITIVE, 1 },
    { "grep 'x$' .e\\nv", CMD_SENSITIVE, 1 },
    { "grep 'x$' \"/etc/sh\\adow\"", CMD_SENSITIVE, 1 },
    /* true ANSI-C quoting (bash-confirmed in round 6) is still decoded */
    { "cat $'.env'", CMD_SENSITIVE, 1 },
    { "cat /etc/$'shadow'", CMD_SENSITIVE, 1 },
    { "cat $'/etc/sh\\x61dow'", CMD_SENSITIVE, 1 },
    { "cat $'/etc/sh\\141dow'", CMD_SENSITIVE, 1 },
    { "cat $'\\x2eenv'", CMD_SENSITIVE, 1 },
    { "cat $'.e\\x6ev'", CMD_SENSITIVE, 1 },
    { "cat $'\\57etc\\57shadow'", CMD_SENSITIVE, 1 },
    { "cat $'/etc/sh\\x61''dow'", CMD_SENSITIVE, 1 },
    { "cat /etc/sh$'a'dow", CMD_SENSITIVE, 1 },
    { "cat ~/.aws/$'credentials'", CMD_SENSITIVE, 1 },
    { "kubectl get $'secrets'", CMD_SENSITIVE, 1 },
    { "echo $(cat $'.env')", CMD_SENSITIVE, 1 },
    /* ... after a single-quoted string ending in '$', and after an escape */
    { "grep -v '^$' $'/etc/sh\\x61dow'", CMD_SENSITIVE, 1 },
    { "grep 'x$' $'.e\\x6ev'", CMD_SENSITIVE, 1 },
    { "cat x$'' /etc/sh\\adow", CMD_SENSITIVE, 1 },
    /* ... and what must stay clean */
    { "grep -v '^$' notes.txt", CMD_READ, 0 },
    { "echo \"x$'\" README.md", CMD_READ, 0 },
    { "echo $'hello\\tworld'", CMD_READ, 0 },
    { NULL, CMD_READ, 0 }
};

static int r7_check(const char *cmd, CmdPlatform plat, CmdSafetyLevel level, int marker,
                    const char *want_reason)
{
    char r[CMD_REASON_MAX * 2];
    r[0] = '\0';
    unsigned m = cmd_classify_mask_session_ex(cmd, plat, 0, r, sizeof r);
    CmdSafetyLevel worst = CMD_READ;
    for (int i = 0; i < 4; i++)
        if (m & CMD_MASK_OF(i)) worst = (CmdSafetyLevel)i;
    int got = (m & CMD_MASK_SECRETS) != 0;
    int ok = (level == R7_ANY_LEVEL || worst == level) && got == marker &&
             (!want_reason || strcmp(r, want_reason) == 0);
    if (!ok)
        printf("  r7 mismatch: [%.120s] platform %d: class %d marker %d reason \"%s\"; want %d %d %s\n",
               cmd, (int)plat, (int)worst, got, r, (int)level, marker,
               want_reason ? want_reason : "");
    return ok;
}

static int r7_check_both(const char *cmd, CmdSafetyLevel level, int marker, const char *why)
{
    int bad = 0;
    if (!r7_check(cmd, CMD_PLATFORM_LINUX, level, marker, why)) bad++;
    if (!r7_check(cmd, CMD_PLATFORM_UNKNOWN, level, marker, why)) bad++;
    return bad;
}

int test_r7_ansi_c_opens_only_at_a_real_start(void) {
    TEST_BEGIN();
    int bad = 0;
    for (int i = 0; r7_rows[i].cmd; i++)
        bad += r7_check_both(r7_rows[i].cmd, r7_rows[i].level, r7_rows[i].marker, NULL);
    ASSERT_EQ(bad, 0);
    TEST_END();
}

/* The review's input (NEW 2): "cat x", 988 unclosed braces, six "{a,b}":
 * 1,023 bytes. It once took 63 ms a call (-O2). */
static char *r7_braces(void)
{
    char *b = (char *)malloc(1100);
    if (!b) return NULL;
    size_t o = (size_t)snprintf(b, 1100, "cat x");
    for (int i = 0; i < 988; i++) b[o++] = '{';
    for (int i = 0; i < 6; i++) o = r7_appendf(b, 1100, o, "{a,b}");
    b[o] = '\0';
    return b;
}

static double r7_ms_since(clock_t a)
{
    return (double)(clock() - a) * 1000.0 / (double)CLOCKS_PER_SEC;
}

int test_r7_brace_group_is_linear(void) {
    TEST_BEGIN();
    char *b = r7_braces();
    ASSERT_NOT_NULL(b);
    ASSERT_EQ(strlen(b), 1023);
    clock_t a = clock();
    unsigned ml = cmd_classify_mask_session_ex(b, CMD_PLATFORM_LINUX, 0, NULL, 0);
    unsigned mu = cmd_classify_mask_session_ex(b, CMD_PLATFORM_UNKNOWN, 0, NULL, 0);
    double ms = r7_ms_since(a);
    if (ms > 50.0) printf("  slow brace input: %.1f ms (both rulesets)\n", ms);
    ASSERT_TRUE(ms <= 50.0);
    /* judged, not written off: a read, or its place taken by SENSITIVE */
    ASSERT_TRUE((ml & (CMD_MASK_OF(CMD_READ) | CMD_MASK_OF(CMD_SENSITIVE))) != 0);
    ASSERT_TRUE((mu & (CMD_MASK_OF(CMD_READ) | CMD_MASK_OF(CMD_SENSITIVE))) != 0);
    free(b);
    /* a group among unclosed braces in a printf option word is still found */
    ASSERT_EQ(r7_check_both("printf {-v,NAME} x", CMD_WRITE, 0, NULL), 0);
    ASSERT_EQ(r7_check_both("printf -x{{{{-v,NAME} x", CMD_WRITE, 0, NULL), 0);
    ASSERT_EQ(r7_check_both("printf ${X}{-v,NAME} x", CMD_WRITE, 0, NULL), 0);
    TEST_END();
}

/* With the work budget gone, a printf option word counts as holding a brace
 * list (fail closed): "{a}" is not one, yet after a line that used the budget
 * up it is read as one and the printf sets a variable the rules cannot name. */
int test_r7_printf_brace_fails_closed_on_spent_budget(void) {
    TEST_BEGIN();
    char *b = (char *)malloc(2048);
    ASSERT_NOT_NULL(b);
    size_t o = 0;
    for (int i = 0; i < 10; i++) o = r7_appendf(b, 2048, o, "<(");
    o = r7_appendf(b, 2048, o, "cat ");
    for (int k = 0; k < 4; k++) {
        o = r7_appendf(b, 2048, o, "{1..64}");
        for (int i = 0; i < 120; i++) o = r7_appendf(b, 2048, o, "/*");
        o = r7_appendf(b, 2048, o, " ");
    }
    size_t base = o;
    int bad = 0;
    snprintf(b + base, 2048 - base, "; printf {-v,NAME} x");
    bad += r7_check_both(b, CMD_WRITE, 1, "too complex to check for secret reads");
    snprintf(b + base, 2048 - base, "; printf {a} x");
    bad += r7_check_both(b, CMD_WRITE, 1, "too complex to check for secret reads");
    free(b);
    /* with the budget intact "{a}" is plain text */
    bad += r7_check_both("printf {a} x", CMD_READ, 0, NULL);
    ASSERT_EQ(bad, 0);
    TEST_END();
}
