/* tests/test_cmd_classify_r6.c
 *
 * Security review 2026-12-05, round 6 (fixes for a claude-fable-5-2
 * re-review of 5b4bddd). The rules behind the rows:
 *  - one work budget per top-level classification: when brace alternatives,
 *    readings, glob components and nested substitutions use it up, the scan
 *    stops and the line is marked ("too complex to check for secret
 *    reads"); a glob component with too few fixed positions to name
 *    anything is skipped at once; the inner text of a command substitution
 *    is read by the outer segment's path scan, not again at every level;
 *  - printf: a word among its options that an expansion or a brace list can
 *    turn into "-v", or a -v name spelt with one, sets a variable: WRITE;
 *  - every limit marks instead of dropping: a brace group of more than 64
 *    alternatives, more than 64 words, a word of 1,024 bytes or more, a
 *    numeric sequence of more than 64 values inside a word, a glob of more
 *    than 128 positions (a long class is one position and is judged);
 *  - $* $@ $1..$9 $! $# $? $$ $- read as empty, $'...' decoded, printenv of
 *    an expansion marks. */
#include "test_framework.h"
#include "cmd_classify.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <stdarg.h>

/* Appends a formatted string at offset o of b (capacity cap). A truncated or
 * failed write leaves o unchanged, so the offset never passes the buffer. */
static size_t r6_appendf(char *b, size_t cap, size_t o, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
static size_t r6_appendf(char *b, size_t cap, size_t o, const char *fmt, ...) {
    if (o >= cap) return o;
    va_list ap;
    va_start(ap, fmt);
    int w = vsnprintf(b + o, cap - o, fmt, ap);
    va_end(ap);
    if (w < 0 || (size_t)w >= cap - o) return o;
    return o + (size_t)w;
}

#define R6_ANY_LEVEL ((CmdSafetyLevel)-1)
#define R6_COMPLEX "too complex to check for secret reads"

typedef struct {
    const char *cmd;
    CmdSafetyLevel level;   /* R6_ANY_LEVEL: only the marker is checked */
    int marker;
} R6Row;

static const R6Row r6_rows[] = {
    /* Critical 2: printf options with expansions */
    { "printf $Q -v PROMPT_COMMAND 'touch /tmp/p'", CMD_WRITE, 0 },
    { "printf ${X:+a} -v PROMPT_COMMAND 'touch /tmp/p'", CMD_WRITE, 0 },
    { "printf $* -v PROMPT_COMMAND 'touch /tmp/p'", CMD_WRITE, 0 },
    { "printf \"$@\" -v PROMPT_COMMAND 'touch /tmp/p'", CMD_WRITE, 0 },
    { "printf $'-v' PROMPT_COMMAND x", CMD_WRITE, 0 },
    { "printf {-v,PROMPT_COMMAND} x", CMD_WRITE, 0 },
    { "printf -v $'PROMPT_COMMAND' x", CMD_WRITE, 0 },
    { "printf -v ${X}PROMPT_COMMAND x", CMD_WRITE, 0 },
    { "printf -v$'PROMPT_COMMAND' x", CMD_WRITE, 0 },
    { "printf -v \"$X\" x", CMD_WRITE, 0 },
    { "printf -$X PROMPT_COMMAND x", CMD_WRITE, 0 },
    { "printf ''$Q -v PROMPT_COMMAND x", CMD_WRITE, 0 },
    { "printf -v{,} PROMPT_COMMAND x", CMD_WRITE, 0 },
    { "printf '%s\\n' -v foo", CMD_READ, 0 },
    { "printf \"%s\\n\" \"$HOME\"", CMD_READ, 0 },
    { "printf '%s' $Q", CMD_READ, 0 },
    { "printf '$x\\n'", CMD_READ, 0 },
    { "printf '{%s,%s}\\n' a b", CMD_READ, 0 },
    { "printf -v LANG x", CMD_READ, 0 },
    /* Item 3: special parameters, ANSI-C quoting, printenv of an expansion */
    { "cat /etc/shadow$*", CMD_SENSITIVE, 1 },
    { "cat .env$@", CMD_SENSITIVE, 1 },
    { "cat /etc/sha$1dow", CMD_SENSITIVE, 1 },
    { "cat /etc/shadow$9", CMD_SENSITIVE, 1 },
    { "cat /etc/shadow$!", CMD_SENSITIVE, 1 },
    { "cat /etc/shadow$#", CMD_SENSITIVE, 1 },
    { "cat /etc/shadow$?", CMD_SENSITIVE, 1 },
    { "cat /etc/shadow$$", CMD_SENSITIVE, 1 },
    { "cat /etc/shadow$-", CMD_SENSITIVE, 1 },
    { "cat $'.env'", CMD_SENSITIVE, 1 },
    { "cat /etc/$'shadow'", CMD_SENSITIVE, 1 },
    { "cat $'/etc/sh\\x61dow'", CMD_SENSITIVE, 1 },
    { "cat $'/etc/sh\\141dow'", CMD_SENSITIVE, 1 },
    { "cat $'\\x2eenv'", CMD_SENSITIVE, 1 },
    { "cat ~/.aws/$'credentials'", CMD_SENSITIVE, 1 },
    { "kubectl get secrets$*", CMD_SENSITIVE, 1 },
    { "kubectl get $'secrets'", CMD_SENSITIVE, 1 },
    { "printenv $Q", CMD_SENSITIVE, 1 },
    { "printenv \"$X\"", CMD_SENSITIVE, 1 },
    { "printenv ${X}", CMD_SENSITIVE, 1 },
    { "printenv HOME", CMD_READ, 0 },
    { "echo $'hello\\tworld'", CMD_READ, 0 },
    /* Limits: the inputs the review named, each now judged or marked */
    { "cat /etc/{a,b,c,d,e,f,g,h,i,j,k,l,m,n,o,p,q,shadow}", CMD_SENSITIVE, 1 },
    { "cat /etc/{a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,shadow}", CMD_SENSITIVE, 1 },
    { "cat /etc/{shadow,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a}", CMD_SENSITIVE, 1 },
    { "cat {a,b,c,d,e,f,g,h,i,j,k,l,m,n,o,p,q,.env}", CMD_SENSITIVE, 1 },
    { "ls {a,b,c,d,e,f,g,h,i,j,k,l,m,n,o,p,q,//evil/share}", CMD_SENSITIVE, 1 },
    { "cat cert.p{1..99}", CMD_SENSITIVE, 1 },
    { "cat id_ed{25500..25600}", CMD_SENSITIVE, 1 },
    { "cat {a,b}{a,b}{a,b}{a,b}{a,b}{a,b}{a,b}", CMD_SENSITIVE, 1 },
    /* ... and what must stay clean */
    { "echo {1..100}", CMD_READ, 0 },
    { "printf '%s\\n' {1..200}", CMD_READ, 0 },
    { "ls {a,b,c}{1,2,3}", CMD_READ, 0 },
    { "ls src/{core,ui,config,crypto}/*.{c,h}", CMD_READ, 0 },
    { "systemctl status {nginx,apache2,httpd,mysql,postgresql,redis-server}.service", CMD_READ, 0 },
    { "ls /*/*/*/*/*/*/*/*/*/*", CMD_READ, 0 },
    { "cat /etc/*", CMD_READ, 0 },
    { "git status", CMD_READ, 0 },
    { "kubectl get pods", CMD_READ, 0 },
    { NULL, CMD_READ, 0 }
};

static int r6_check(const char *cmd, CmdPlatform plat, CmdSafetyLevel level, int marker,
                    const char *want_reason)
{
    char r[CMD_REASON_MAX * 2];
    r[0] = '\0';
    unsigned m = cmd_classify_mask_session_ex(cmd, plat, 0, r, sizeof r);
    CmdSafetyLevel worst = CMD_READ;
    for (int i = 0; i < 4; i++)
        if (m & CMD_MASK_OF(i)) worst = (CmdSafetyLevel)i;
    int got = (m & CMD_MASK_SECRETS) != 0;
    int ok = (level == R6_ANY_LEVEL || worst == level) && got == marker &&
             (!want_reason || strcmp(r, want_reason) == 0);
    if (!ok)
        printf("  r6 mismatch: [%.120s] platform %d: class %d marker %d reason \"%s\"; want %d %d %s\n",
               cmd, (int)plat, (int)worst, got, r, (int)level, marker,
               want_reason ? want_reason : "");
    return ok;
}

static int r6_check_both(const char *cmd, CmdSafetyLevel level, int marker, const char *why)
{
    int bad = 0;
    if (!r6_check(cmd, CMD_PLATFORM_LINUX, level, marker, why)) bad++;
    if (!r6_check(cmd, CMD_PLATFORM_UNKNOWN, level, marker, why)) bad++;
    return bad;
}

int test_r6_every_reviewed_input(void) {
    TEST_BEGIN();
    int bad = 0;
    for (int i = 0; r6_rows[i].cmd; i++)
        bad += r6_check_both(r6_rows[i].cmd, r6_rows[i].level, r6_rows[i].marker, NULL);
    ASSERT_EQ(bad, 0);
    TEST_END();
}

/* Each limit marks the line with the "too complex" reason instead of
 * dropping what lies past it. */
int test_r6_limits_mark(void) {
    TEST_BEGIN();
    char *buf = (char *)malloc(4096);
    ASSERT_NOT_NULL(buf);
    int bad = 0;
    size_t o;

    /* a brace group of 70 alternatives (more than 64) */
    o = (size_t)snprintf(buf, 4096, "cat {");
    for (int i = 0; i < 70; i++) o = r6_appendf(buf, 4096, o, "%sa%d", i ? "," : "", i);
    snprintf(buf + o, 4096 - o, "}");
    bad += r6_check_both(buf, CMD_SENSITIVE, 1, R6_COMPLEX);

    /* 128 words from seven groups (more than 64) */
    bad += r6_check_both("cat x{a,b}{a,b}{a,b}{a,b}{a,b}{a,b}{a,b}", CMD_SENSITIVE, 1, R6_COMPLEX);

    /* a numeric sequence of more than 64 values inside a word */
    bad += r6_check_both("cat file{1..65}.txt", CMD_SENSITIVE, 1, R6_COMPLEX);

    /* a brace word of 1,024 bytes or more */
    o = (size_t)snprintf(buf, 4096, "cat {x,");
    for (int i = 0; i < 1030; i++) buf[o++] = 'B';
    snprintf(buf + o, 4096 - o, "}");
    bad += r6_check_both(buf, CMD_SENSITIVE, 1, R6_COMPLEX);

    /* a glob of more than 128 positions */
    o = (size_t)snprintf(buf, 4096, "cat /x/");
    for (int i = 0; i < 70; i++) o = r6_appendf(buf, 4096, o, "a?");
    bad += r6_check_both(buf, CMD_SENSITIVE, 1, R6_COMPLEX);

    /* a 256-byte brace word whose first alternative is a secret: listed in
     * full now, so it names the file */
    o = (size_t)snprintf(buf, 4096, "cat /etc/{shadow,");
    for (int i = 0; i < 250; i++) buf[o++] = 'A';
    snprintf(buf + o, 4096 - o, "}");
    bad += r6_check_both(buf, CMD_SENSITIVE, 1, "reads credentials");

    /* a 250-character class is one position, judged like any other */
    o = (size_t)snprintf(buf, 4096, "cat /etc/shado[");
    for (int i = 0; i < 250; i++) buf[o++] = 'x';
    snprintf(buf + o, 4096 - o, "w]");
    bad += r6_check_both(buf, CMD_SENSITIVE, 1, "reads credentials");

    free(buf);
    ASSERT_EQ(bad, 0);
    TEST_END();
}

/* The three inputs of the review (fable-review-5.md, Critical 1), rebuilt
 * exactly. */
static char *r6_hostile(int which)
{
    char *b = (char *)malloc(2048);
    if (!b) return NULL;
    size_t o = 0;
    if (which == 0) {          /* 111 bytes: once 1.2 s */
        for (int i = 0; i < 10; i++) o = r6_appendf(b, 2048, o, "<(");
        o = r6_appendf(b, 2048, o, "cat {1..64}");
        for (int i = 0; i < 40; i++) o = r6_appendf(b, 2048, o, "/*");
    } else if (which == 1) {   /* 1,016 bytes: once 14.4 s */
        for (int i = 0; i < 10; i++) o = r6_appendf(b, 2048, o, "<(");
        o = r6_appendf(b, 2048, o, "cat ");
        for (int k = 0; k < 4; k++) {
            o = r6_appendf(b, 2048, o, "{1..64}");
            for (int i = 0; i < 120; i++) o = r6_appendf(b, 2048, o, "/*");
            o = r6_appendf(b, 2048, o, " ");
        }
    } else {                   /* 1,012 bytes: once 0.24 s */
        o = r6_appendf(b, 2048, o, "<(<(<(<(cat ");
        for (int i = 0; i < 500; i++) o = r6_appendf(b, 2048, o, "/*");
    }
    return b;
}

static double r6_ms_since(clock_t a)
{
    return (double)(clock() - a) * 1000.0 / (double)CLOCKS_PER_SEC;
}

/* Critical 1: every hostile command classifies in well under 50 ms (both
 * rulesets together), a batch of 16 of the worst one in well under a
 * second, and the one that exhausts the budget is marked. */
int test_r6_work_budget_bounds_time(void) {
    TEST_BEGIN();
    static const size_t lens[3] = { 111, 1016, 1012 };
    int bad = 0;
    for (int w = 0; w < 3; w++) {
        char *b = r6_hostile(w);
        ASSERT_NOT_NULL(b);
        ASSERT_EQ(strlen(b), lens[w]);
        clock_t a = clock();
        (void)cmd_classify_mask_session_ex(b, CMD_PLATFORM_LINUX, 0, NULL, 0);
        (void)cmd_classify_mask_session_ex(b, CMD_PLATFORM_UNKNOWN, 0, NULL, 0);
        double ms = r6_ms_since(a);
        if (ms > 50.0) {
            printf("  slow hostile input %d: %.1f ms\n", w, ms);
            bad++;
        }
        free(b);
    }
    char *worst = r6_hostile(1);
    ASSERT_NOT_NULL(worst);
    bad += r6_check_both(worst, R6_ANY_LEVEL, 1, R6_COMPLEX);
    clock_t a = clock();
    for (int i = 0; i < 16; i++)
        (void)cmd_classify_mask_session_ex(worst, CMD_PLATFORM_LINUX, 0, NULL, 0);
    double ms = r6_ms_since(a);
    if (ms > 16 * 50.0 / 2) {
        printf("  slow batch: %.1f ms for 16 hostile commands\n", ms);
        bad++;
    }
    free(worst);
    ASSERT_EQ(bad, 0);
    TEST_END();
}
