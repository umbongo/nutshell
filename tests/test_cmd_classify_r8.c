/* tests/test_cmd_classify_r8.c
 *
 * The classifier's deferred follow-ups after PR #151 (the Open list), one
 * test per item:
 *  A. a secret named through a glob: a bracket class split at '=' or ':',
 *     a POSIX class inside a bracket, a glob in both the parent and the leaf,
 *     and extglob ("@(shadow)");
 *  B. everyday printf format words that open with an expansion are not a
 *     "-v" they could turn into;
 *  C. ANSI-C quoting cut at a NUL, and locale quoting ($"...");
 *  D. ANSI-C quoting inside a double-quoted "${x:-$'...'}";
 *  E. a letter brace sequence with a long zero-padded step;
 *  F. a UNC path hidden by the option parsing of a pattern slot;
 *  G. secrets read through names (env:NAME for Get-Content, ps e, more
 *     secret variable names, kubectl's resource.version.group form).
 * Every row is checked under the LINUX and UNKNOWN rulesets. */
#include "test_framework.h"
#include "cmd_classify.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define R8_ANY ((CmdSafetyLevel)-1)

typedef struct {
    const char *cmd;
    CmdSafetyLevel level;   /* R8_ANY: only the marker is checked */
    int marker;
} R8Row;

static int r8_check(const char *cmd, CmdPlatform plat, CmdSafetyLevel level, int marker)
{
    char r[CMD_REASON_MAX * 2];
    r[0] = '\0';
    unsigned m = cmd_classify_mask_session_ex(cmd, plat, 0, r, sizeof r);
    CmdSafetyLevel worst = CMD_READ;
    for (int i = 0; i < 4; i++)
        if (m & CMD_MASK_OF(i)) worst = (CmdSafetyLevel)i;
    int got = (m & CMD_MASK_SENSITIVE) != 0;
    int ok = (level == R8_ANY || worst == level) && got == marker;
    if (!ok)
        printf("  r8 mismatch: [%.120s] platform %d: class %d marker %d reason \"%s\"; want %d %d\n",
               cmd, (int)plat, (int)worst, got, r, (int)level, marker);
    return ok;
}

static int r8_rows(const R8Row *rows)
{
    int bad = 0;
    for (int i = 0; rows[i].cmd; i++) {
        if (!r8_check(rows[i].cmd, CMD_PLATFORM_LINUX, rows[i].level, rows[i].marker)) bad++;
        if (!r8_check(rows[i].cmd, CMD_PLATFORM_UNKNOWN, rows[i].level, rows[i].marker)) bad++;
    }
    return bad;
}

static double r8_ms_since(clock_t a)
{
    return (double)(clock() - a) * 1000.0 / (double)CLOCKS_PER_SEC;
}

/* Classifies `cmd` under both rulesets; 1 when it took at most 50 ms and
 * carried the marker (a line the rules cannot finish fails closed). */
static int r8_prompt_and_marked(const char *cmd)
{
    clock_t a = clock();
    unsigned ml = cmd_classify_mask_session_ex(cmd, CMD_PLATFORM_LINUX, 0, NULL, 0);
    unsigned mu = cmd_classify_mask_session_ex(cmd, CMD_PLATFORM_UNKNOWN, 0, NULL, 0);
    double ms = r8_ms_since(a);
    if (ms > 50.0) printf("  r8 slow input: %.1f ms (both rulesets)\n", ms);
    if (!(ml & CMD_MASK_SENSITIVE) || !(mu & CMD_MASK_SENSITIVE))
        printf("  r8 unmarked hostile input [%.60s...]\n", cmd);
    return ms <= 50.0 && (ml & CMD_MASK_SENSITIVE) && (mu & CMD_MASK_SENSITIVE);
}

/* ----- A: a secret path named through a glob ----- */

static const R8Row r8_glob_rows[] = {
    /* a bracket class split at '=' or ':' */
    { "cat /etc/shado[w:]", CMD_READ, 1 },
    { "cat /etc/[=s]hadow", CMD_READ, 1 },
    { "cat /etc/shado[[:alpha:]]", CMD_READ, 1 },
    { "cat .en[v=]", CMD_READ, 1 },
    { "cat /etc/shado[[=w=]]", CMD_READ, 1 },
    { "cat /etc/shado[[:lower:][:digit:]]", CMD_READ, 1 },
    { "cat ~/.ss[h:]/id_rsa", CMD_READ, 1 },
    { "cat --file=/etc/shado[w:]", R8_ANY, 1 },
    /* a glob in both the parent and the leaf */
    { "cat /e?c/shado?", CMD_READ, 1 },
    { "cat /pro?/self/environ", CMD_READ, 1 },
    { "cat /e*/shado?", CMD_READ, 1 },
    { "cat /[e]tc/[s]hadow", CMD_READ, 1 },
    { "cat /pro[c]/1/environ", CMD_READ, 1 },
    { "cat /p*/self/environ", CMD_READ, 1 },
    { "cat /e?c/sudoer?", CMD_READ, 1 },
    { "cat ~/.a?s/credential?", CMD_READ, 1 },
    /* extglob */
    { "cat /etc/@(shadow)", R8_ANY, 1 },
    { "cat /etc/+(shadow)", R8_ANY, 1 },
    { "cat /etc/?(shadow)", R8_ANY, 1 },
    { "cat /etc/*(shadow)", R8_ANY, 1 },
    { "cat /etc/@(passwd|shadow)", R8_ANY, 1 },
    { "cat /etc/sh@(a)dow", R8_ANY, 1 },
    { "cat .@(env)", R8_ANY, 1 },
    { "cat @(.env|x)", R8_ANY, 1 },
    { "cat /etc/@(@(shadow))", R8_ANY, 1 },
    { "cat \"/etc/\"@(shadow)", R8_ANY, 1 },
    /* ... and what must stay as it was */
    { "cat /etc/hosts[12]", CMD_READ, 0 },
    { "cat /etc/host[s:]", CMD_READ, 0 },
    { "cat /e?c/hosts", CMD_READ, 0 },
    { "cat /pro?/cpuinfo", CMD_READ, 0 },
    { "cat /pro?/self/status", CMD_READ, 0 },
    { "cat /proc/self/status", CMD_READ, 0 },
    { "ls /var/log/[a-c]*", CMD_READ, 0 },
    { "ls -l /etc/*.conf", CMD_READ, 0 },
    { "cat /etc/@(hosts|passwd)", R8_ANY, 0 },
    { "ls -d /etc/!(shadow)", R8_ANY, 0 },
    { "ls !(*.txt)", R8_ANY, 0 },
    { "grep -E 'a|b' /etc/hosts", CMD_READ, 0 },
    { "awk -F: '{print $1}' /etc/passwd", R8_ANY, 0 },
    { "echo key=value:x", CMD_READ, 0 },
    { NULL, CMD_READ, 0 }
};

int test_r8_glob_names_a_secret(void) {
    TEST_BEGIN();
    ASSERT_EQ(r8_rows(r8_glob_rows), 0);
    /* extglob nested past the reading's depth, or a class that never
     * closes, still returns promptly; the deep one fails closed */
    char *b = (char *)malloc(2048);
    ASSERT_NOT_NULL(b);
    size_t o = (size_t)snprintf(b, 2048, "cat /etc/");
    for (int i = 0; i < 300; i++) { b[o++] = '@'; b[o++] = '('; }
    o += (size_t)snprintf(b + o, 2048 - o, "shadow");
    for (int i = 0; i < 300; i++) b[o++] = ')';
    b[o] = '\0';
    ASSERT_TRUE(r8_prompt_and_marked(b));
    o = (size_t)snprintf(b, 2048, "cat /etc/shado");
    for (int i = 0; i < 400; i++) { b[o++] = '['; b[o++] = '['; b[o++] = ':'; }
    b[o] = '\0';
    clock_t a = clock();
    (void)cmd_classify_mask_session_ex(b, CMD_PLATFORM_LINUX, 0, NULL, 0);
    ASSERT_TRUE(r8_ms_since(a) <= 50.0);
    free(b);
    TEST_END();
}
