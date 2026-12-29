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

/* Append s to b (cap bytes) at o; returns the new length, never past cap - 1
 * (a cut append stops there), so the next append is always in bounds. */
static size_t r8_put(char *b, size_t cap, size_t o, const char *s)
{
    if (o >= cap) return cap - 1;
    int r = snprintf(b + o, cap - o, "%s", s);
    if (r < 0) return o;
    return (size_t)r >= cap - o ? cap - 1 : o + (size_t)r;
}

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
    int got = (m & CMD_MASK_SECRETS) != 0;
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

/* A time bound for an input the rules must finish promptly: generous, since
 * the suite also runs under sanitizers on a loaded machine. The rules' work
 * budget is what bounds them; this only catches a runaway. */
#define R8_SLOW_MS 2000.0

/* Classifies `cmd` under both rulesets; 1 when it took at most R8_SLOW_MS
 * and carried the marker (a line the rules cannot finish fails closed). */
static int r8_prompt_and_marked(const char *cmd)
{
    clock_t a = clock();
    unsigned ml = cmd_classify_mask_session_ex(cmd, CMD_PLATFORM_LINUX, 0, NULL, 0);
    unsigned mu = cmd_classify_mask_session_ex(cmd, CMD_PLATFORM_UNKNOWN, 0, NULL, 0);
    double ms = r8_ms_since(a);
    if (ms > R8_SLOW_MS) printf("  r8 slow input: %.1f ms (both rulesets)\n", ms);
    if (!(ml & CMD_MASK_SECRETS) || !(mu & CMD_MASK_SECRETS))
        printf("  r8 unmarked hostile input [%.60s...]\n", cmd);
    return ms <= R8_SLOW_MS && (ml & CMD_MASK_SECRETS) && (mu & CMD_MASK_SECRETS);
}

/* ----- A: a secret path named through a glob ----- */

static const R8Row r8_glob_rows[] = {
    /* a bracket class split at '=' or ':' */
    { "cat /etc/shado[w:]", CMD_SENSITIVE, 1 },
    { "cat /etc/[=s]hadow", CMD_SENSITIVE, 1 },
    { "cat /etc/shado[[:alpha:]]", CMD_SENSITIVE, 1 },
    { "cat .en[v=]", CMD_SENSITIVE, 1 },
    { "cat /etc/shado[[=w=]]", CMD_SENSITIVE, 1 },
    { "cat /etc/shado[[:lower:][:digit:]]", CMD_SENSITIVE, 1 },
    { "cat ~/.ss[h:]/id_rsa", CMD_SENSITIVE, 1 },
    { "cat --file=/etc/shado[w:]", R8_ANY, 1 },
    /* a glob in both the parent and the leaf */
    { "cat /e?c/shado?", CMD_SENSITIVE, 1 },
    { "cat /pro?/self/environ", CMD_SENSITIVE, 1 },
    { "cat /e*/shado?", CMD_SENSITIVE, 1 },
    { "cat /[e]tc/[s]hadow", CMD_SENSITIVE, 1 },
    { "cat /pro[c]/1/environ", CMD_SENSITIVE, 1 },
    { "cat /p*/self/environ", CMD_SENSITIVE, 1 },
    { "cat /e?c/sudoer?", CMD_SENSITIVE, 1 },
    { "cat ~/.a?s/credential?", CMD_SENSITIVE, 1 },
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
    /* ANSI-C quoting inside or beside a group, and double negation */
    { "cat /etc/@($'shadow')", R8_ANY, 1 },
    { "cat /etc/@(sha$'d'ow)", R8_ANY, 1 },
    { "cat /etc/sha@(d)o@($'w')", R8_ANY, 1 },
    { "cat /etc/@(sha$'\\x64'ow)", R8_ANY, 1 },
    { "cat /etc/@(sha$'\\144'ow)", R8_ANY, 1 },
    { "cat /etc/@($'shadow\\0x')", R8_ANY, 1 },
    { "cat /etc/!(!(shadow))", R8_ANY, 1 },
    { "cat /etc/!(x|!(shadow))", R8_ANY, 1 },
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
    { "ls /etc/@($'hosts')", R8_ANY, 0 },
    { "ls !(*.log|*.gz)", R8_ANY, 0 },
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
    size_t o = r8_put(b, 2048, 0, "cat /etc/");
    for (int i = 0; i < 300; i++) { b[o++] = '@'; b[o++] = '('; }
    o = r8_put(b, 2048, o, "shadow");
    for (int i = 0; i < 300; i++) b[o++] = ')';
    b[o] = '\0';
    ASSERT_TRUE(r8_prompt_and_marked(b));
    o = r8_put(b, 2048, 0, "cat /etc/shado");
    for (int i = 0; i < 400; i++) { b[o++] = '['; b[o++] = '['; b[o++] = ':'; }
    b[o] = '\0';
    clock_t a = clock();
    (void)cmd_classify_mask_session_ex(b, CMD_PLATFORM_LINUX, 0, NULL, 0);
    ASSERT_TRUE(r8_ms_since(a) <= R8_SLOW_MS);
    /* many groups of ANSI-C text, each read in every decoded reading: the
     * work budget bounds them (a generous time bound, not a tight one) */
    o = r8_put(b, 2048, 0, "cat /etc/");
    for (int i = 0; i < 150; i++) o = r8_put(b, 2048, o, "@($'\\x73'|a)");
    a = clock();
    unsigned mg = cmd_classify_mask_session_ex(b, CMD_PLATFORM_LINUX, 0, NULL, 0);
    ASSERT_TRUE(r8_ms_since(a) <= R8_SLOW_MS);
    ASSERT_TRUE((mg & CMD_MASK_SECRETS) != 0);
    free(b);
    TEST_END();
}

/* ----- B: an everyday printf format word is not a "-v" ----- */

static const R8Row r8_printf_rows[] = {
    /* a double-quoted word stays one word, and a literal tail with a
     * character no variable name holds ("\n") rules out "-v" and "-vNAME" */
    { "printf \"$HOME\\n\"", CMD_READ, 0 },
    { "printf \"${GREEN}ok${NC}\\n\"", CMD_READ, 0 },
    { "printf $'a\\tb\\n'", CMD_READ, 0 },
    /* a substitution is SENSITIVE on its own ("echo \"$(date)\""), not WRITE */
    { "printf \"$(date)\\n\"", CMD_SENSITIVE, 0 },
    { "printf \"$(date '+%F %T')\\n\"", CMD_SENSITIVE, 0 },
    { "printf \"$(hostname)\\n\"", CMD_SENSITIVE, 0 },
    { "printf $'\\e[1mbold\\e[0m\\n'", CMD_READ, 0 },
    { "printf \"$x\"$'\\n'", CMD_READ, 0 },
    { "printf \"$x: done\\n\"", CMD_READ, 0 },
    { "printf \"$x\"'\\n'", CMD_READ, 0 },
    { "printf \"${x:-none}\\n\"", CMD_READ, 0 },
    { "printf \"${#arr[*]} items\\n\"", CMD_READ, 0 },
    { "printf \"-$x\\n\"", CMD_READ, 0 },
    { "printf \"${RED}error${NC}\\n\" >&2", CMD_READ, 0 },
    { "printf \"$HOME\\n\" | cat", CMD_READ, 0 },
    { "printf 'ok\\n'", CMD_READ, 0 },
    { "printf \"%s\\n\" \"$x\"", CMD_READ, 0 },
    /* a word that can still be "-v" or split into "-v NAME" stays WRITE */
    { "printf $x y", CMD_WRITE, 0 },
    { "printf \"$x\" y", CMD_WRITE, 0 },
    { "printf \"$x-v\" NAME y", CMD_WRITE, 0 },
    { "printf \"$x-vNAME\" y", CMD_WRITE, 0 },
    { "printf \"${x}NAME\" y", CMD_WRITE, 0 },
    { "printf \"$x]\" y", CMD_WRITE, 0 },
    { "printf \"$x[k]\" y", CMD_WRITE, 0 },
    { "printf \"$@\\n\" y", CMD_WRITE, 0 },
    { "printf \"${a[@]}\\n\" y", CMD_WRITE, 0 },
    { "printf \"${!p@}\\n\" y", CMD_WRITE, 1 },
    { "printf \"$x\"\\n y", CMD_WRITE, 0 },
    { "printf \"$x\"* y", CMD_WRITE, 0 },
    { "printf \"$x\"{a,b}\\n y", CMD_WRITE, 0 },
    { "printf $\"$x\\n\" y", CMD_WRITE, 0 },
    { "printf $\"ok\\n\" y", CMD_WRITE, 0 },
    { "printf $'\\x2dv' NAME y", CMD_WRITE, 0 },
    { "printf $'-v' NAME y", CMD_WRITE, 0 },
    { "printf $'\\x2dvNAME\\n' y", CMD_WRITE, 0 },
    { "printf \"$x\"$'\\0\\n' y", CMD_WRITE, 0 },
    { "printf \"$x\"$'\\x00\\n' y", CMD_WRITE, 0 },
    { "printf \"`id`\\n\" y", R8_ANY, 0 },
    { "printf \"$(case $x in a) echo -v;; esac)\" NAME y", R8_ANY, 0 },
    { "printf \"$(echo -v)\" NAME y", CMD_WRITE, 0 },
    { "printf \"$x\\n\" -v NAME", CMD_WRITE, 0 },
    { "printf -v NAME \"$x\\n\"", CMD_WRITE, 0 },
    { "printf -v \"$x\\n\" y", CMD_WRITE, 0 },
    { NULL, CMD_READ, 0 }
};

/* A format word that itself assigns: an indirect "${!name:=...}", an
 * assignment or increment inside a subscript or an offset (both arithmetic),
 * and the old "$[...]" arithmetic. The same words under echo and as a
 * printf argument assign too. */
static const R8Row r8_printf_assign_rows[] = {
    { "printf \"${!x:=5}\\n\"", CMD_WRITE, 0 },
    { "printf \"${!_:=shutdown -h now}\\n\"", CMD_WRITE, 0 },
    { "printf \"${a[CAN=5]}\\n\"", CMD_WRITE, 0 },
    { "printf \"${a[CAN++]}\\n\"", CMD_WRITE, 0 },
    { "printf \"${x:-${a[CAN=5]}}\\n\"", CMD_WRITE, 0 },
    { "printf \"${x:CAN=1}\\n\"", CMD_WRITE, 0 },
    { "printf \"${x:0:CAN=2}\\n\"", CMD_WRITE, 0 },
    { "printf \"$[CAN++]\\n\"", CMD_WRITE, 0 },
    { "printf \"$[++CAN]\\n\"", CMD_WRITE, 0 },
    { "printf \"$x$[CAN++]\\n\"", CMD_WRITE, 0 },
    { "echo \"${!_:=cmd}\"", CMD_WRITE, 0 },
    { "echo \"${a[N=5]}\"", CMD_WRITE, 0 },
    { "echo \"$[N++]\"", CMD_WRITE, 0 },
    { "printf '%s\\n' \"${!x:=5}\"", CMD_WRITE, 0 },
    { "echo \"${!x=5}\"", CMD_WRITE, 0 },
    { "echo \"${#a[N=5]}\"", CMD_WRITE, 0 },
    { "echo \"${a[N<<=1]}\"", CMD_WRITE, 0 },
    { "echo \"${a[N*=2]}\"", CMD_WRITE, 0 },
    { "echo \"${a[--N]}\"", CMD_WRITE, 0 },
    { "echo \"${@:N=1}\"", CMD_WRITE, 0 },
    { "echo \"${x: N+=1}\"", CMD_WRITE, 0 },
    { "echo \"$[a[1]=5]\"", CMD_WRITE, 0 },
    { "echo \"$[LANG=5]\"", CMD_WRITE, 0 },
    /* zsh splits "${=x}" inside double quotes; "${~x}", "${^x}" likewise
     * change what the word is */
    { "printf \"${=x}\\n\" y", CMD_WRITE, 0 },
    { "printf \"${~x}\\n\" y", CMD_WRITE, 0 },
    { "printf \"${^x}\\n\" y", CMD_WRITE, 0 },
    /* ... and what stays as it was */
    { "echo \"${x:-default}\"", CMD_READ, 0 },
    { "echo \"${x:0:3}\"", CMD_READ, 0 },
    { "echo \"${x: -3}\"", CMD_READ, 0 },
    { "echo \"${a[0]}\"", CMD_READ, 0 },
    { "echo \"${a[i]}\"", CMD_READ, 0 },
    { "echo \"${a[i-1]}\"", CMD_READ, 0 },
    { "echo \"${#x}\"", CMD_READ, 0 },
    { "echo \"$[1+2]\"", CMD_READ, 0 },
    { "echo \"$[x==2]\"", CMD_READ, 0 },
    { "echo \"$[x<=2]\"", CMD_READ, 0 },
    { "echo $((1+2))", CMD_SENSITIVE, 0 },
    { "printf \"${x:-default}\\n\"", CMD_READ, 0 },
    { "printf \"${x:0:3}\\n\"", CMD_READ, 0 },
    { "printf \"${a[0]}\\n\"", CMD_READ, 0 },
    { "printf \"${a[i]}\\n\"", CMD_READ, 0 },
    { "printf \"${#x}\\n\"", CMD_READ, 0 },
    { "printf \"$((1+2))\\n\"", CMD_WRITE, 0 },
    { NULL, CMD_READ, 0 }
};

/* printf's "%n" stores a count in the variable its argument names; a line
 * continuation is removed before printf's options are read. */
static const R8Row r8_printf_n_rows[] = {
    { "printf '%n' NAME", CMD_WRITE, 0 },
    { "printf 'abc%n' NAME", CMD_WRITE, 0 },
    { "printf \"$x%n\" NAME", CMD_WRITE, 0 },
    { "printf %5n NAME", CMD_WRITE, 0 },
    { "printf '%ln' NAME", CMD_WRITE, 0 },
    { "printf '%*n' 3 NAME", CMD_WRITE, 0 },
    { "printf '%s%n' a NAME", CMD_WRITE, 0 },
    { "printf $'\\x25n' NAME", CMD_WRITE, 0 },
    { "printf $'%n' NAME", CMD_WRITE, 0 },
    { "printf {%n,NAME}", CMD_WRITE, 0 },
    { "printf -- '%n' NAME", CMD_WRITE, 0 },
    { "printf -- \"$x\" y", CMD_WRITE, 0 },
    { "printf \"$x\\n\" y", CMD_WRITE, 0 },
    { "printf \\\n-v NAME value", CMD_WRITE, 0 },
    { "printf -\\\nv NAME value", CMD_WRITE, 0 },
    { "printf -v\\\n NAME value", CMD_WRITE, 0 },
    { "printf '%%n' NAME", CMD_READ, 0 },
    { "printf '%s\\n' x", CMD_READ, 0 },
    { "printf '100%%\\n' x", CMD_READ, 0 },
    { "printf '%s: %d\\n' a 1", CMD_READ, 0 },
    { "printf '[%s]\\n' a", CMD_READ, 0 },
    { "printf '%n'", CMD_READ, 0 },
    { "printf '\\045n' NAME", CMD_READ, 0 },
    { "printf \\\n'%s\\n' x", CMD_READ, 0 },
    { NULL, CMD_READ, 0 }
};

int test_r8_printf_format_word_is_not_an_option(void) {
    TEST_BEGIN();
    ASSERT_EQ(r8_rows(r8_printf_rows), 0);
    ASSERT_EQ(r8_rows(r8_printf_assign_rows), 0);
    ASSERT_EQ(r8_rows(r8_printf_n_rows), 0);
    /* the case body above is never read as safe: whatever its level, it is
     * not READ */
    ASSERT_TRUE(cmd_classify("printf \"$(case $x in a) echo -v;; esac)\" NAME y",
                             CMD_PLATFORM_LINUX) != CMD_READ);
    ASSERT_TRUE(cmd_classify("printf \"`id`\\n\" y", CMD_PLATFORM_LINUX) != CMD_READ);
    /* a long format word is read in one pass, and is still the format */
    char *b = (char *)malloc(4096);
    ASSERT_NOT_NULL(b);
    size_t o = r8_put(b, 4096, 0, "printf \"");
    for (int i = 0; i < 300; i++) o = r8_put(b, 4096, o, "${x:-${y}}");
    snprintf(b + o, 4096 - o, "\\n\"");
    clock_t a = clock();
    CmdSafetyLevel l = cmd_classify(b, CMD_PLATFORM_LINUX);
    ASSERT_TRUE(r8_ms_since(a) <= R8_SLOW_MS);
    ASSERT_EQ((int)l, (int)CMD_READ);
    free(b);
    TEST_END();
}

/* ----- C: ANSI-C text cut at a NUL, and locale quoting ----- */

static const R8Row r8_quote_rows[] = {
    /* bash ends an ANSI-C string at a NUL: $'.env\0junk' is ".env" */
    { "cat $'.env\\0junk'", CMD_SENSITIVE, 1 },
    { "cat $'.env\\x00junk'", CMD_SENSITIVE, 1 },
    { "cat $'.env\\000.bak'", CMD_SENSITIVE, 1 },
    { "cat $'/etc/shadow\\0-'", CMD_SENSITIVE, 1 },
    { "cat ~/.ssh/$'id_rsa\\0.pub'", CMD_SENSITIVE, 1 },
    { "cat $'.e\\x6ev\\0x'", CMD_SENSITIVE, 1 },
    /* $"..." is a double-quoted string (translated, usually unchanged) */
    { "cat $\".env\"", CMD_SENSITIVE, 1 },
    { "cat /etc/$\"shadow\"", CMD_SENSITIVE, 1 },
    { "cat $\"/etc/shadow\"", CMD_SENSITIVE, 1 },
    { "cat ~/$\".aws\"/credentials", CMD_SENSITIVE, 1 },
    { "cat .$\"env\"", CMD_SENSITIVE, 1 },
    { "cat $\".e\"$'nv'", CMD_SENSITIVE, 1 },
    /* marked before (the reading that drops "$notes0" as a variable) */
    { "cat $'notes\\0.env'", CMD_SENSITIVE, 1 },
    /* ... and what must stay clean */
    { "cat $'README\\0'", CMD_READ, 0 },
    { "echo $\"hello\"", CMD_READ, 0 },
    { "echo \"cost: $\" .envelope", CMD_READ, 0 },
    { "cat $\"notes.txt\"", CMD_READ, 0 },
    { NULL, CMD_READ, 0 }
};

int test_r8_ansi_c_nul_and_locale_quoting(void) {
    TEST_BEGIN();
    ASSERT_EQ(r8_rows(r8_quote_rows), 0);
    /* many NULs and locale strings in one long line stay prompt */
    char *b = (char *)malloc(4096);
    ASSERT_NOT_NULL(b);
    size_t o = r8_put(b, 4096, 0, "cat");
    for (int i = 0; i < 200; i++) o = r8_put(b, 4096, o, " $'x\\0y'$\"z\"");
    snprintf(b + o, 4096 - o, " $'.env\\0'");
    ASSERT_TRUE(r8_prompt_and_marked(b));
    free(b);
    TEST_END();
}

/* ----- D: ANSI-C text inside a double-quoted "${...}" ----- */

static const R8Row r8_dq_ansi_rows[] = {
    /* bash 5.3 decodes $'...' in the word of a double-quoted ${x:-word} */
    { "cat \"${x:-$'/etc/sh\\x61dow'}\"", CMD_SENSITIVE, 1 },
    { "cat \"${x:-$'.e\\x6ev'}\"", CMD_SENSITIVE, 1 },
    { "cat \"${x-$'.e\\x6ev'}\"", CMD_SENSITIVE, 1 },
    { "cat \"${x:=$'/etc/shadow'}\"", R8_ANY, 1 },
    { "cat \"${x:+$'/etc/sh\\141dow'}\"", CMD_SENSITIVE, 1 },
    { "cat \"/etc/${x:-$'sh\\x61dow'}\"", CMD_SENSITIVE, 1 },
    { "cat \"${x:-$'~/.ss\\x68/id_rsa'}\"", CMD_SENSITIVE, 1 },
    { "cat \"${x:-$'.env\\0junk'}\"", CMD_SENSITIVE, 1 },
    /* ... and what must stay clean */
    { "cat \"${x:-$'notes.txt'}\"", CMD_READ, 0 },
    { "echo \"it's $'fine'\"", CMD_READ, 0 },
    { "echo \"x$'\" README.md", CMD_READ, 0 },
    { "echo \"${x:-$'a\\tb'}\"", CMD_READ, 0 },
    { NULL, CMD_READ, 0 }
};

int test_r8_ansi_c_inside_double_quoted_expansion(void) {
    TEST_BEGIN();
    ASSERT_EQ(r8_rows(r8_dq_ansi_rows), 0);
    /* an unclosed $' inside double quotes runs to the end, once */
    char *b = (char *)malloc(4096);
    ASSERT_NOT_NULL(b);
    size_t o = r8_put(b, 4096, 0, "cat \"");
    for (int i = 0; i < 300; i++) o = r8_put(b, 4096, o, "${x:-$'\\x");
    snprintf(b + o, 4096 - o, "\" .env");
    ASSERT_TRUE(r8_prompt_and_marked(b));
    free(b);
    TEST_END();
}

/* ----- E: a brace sequence with a long zero-padded step ----- */

static const R8Row r8_seq_rows[] = {
    /* bash reads a step with any number of leading zeros */
    { "cat /etc/shado{w..w..0000000001}", CMD_SENSITIVE, 1 },
    { "cat .en{v..v..0000000001}", CMD_SENSITIVE, 1 },
    { "cat /etc/shado{w..w..00000000000000000000001}", CMD_SENSITIVE, 1 },
    { "cat .en{v..v..+0000000001}", CMD_SENSITIVE, 1 },
    { "cat .en{v..v..-0000000001}", CMD_SENSITIVE, 1 },
    { "cat /etc/shado{v..x..0000000001}", CMD_SENSITIVE, 1 },
    { "cat /etc/shado{w..z..9999999999}", CMD_SENSITIVE, 1 },
    { "cat /etc/{x,shado}{w..w..0000000001}", CMD_SENSITIVE, 1 },
    { "cat cert.p1{2..2..0000000001}", CMD_SENSITIVE, 1 },
    { "cat /etc/shado{w..w..0001}", CMD_SENSITIVE, 1 },
    /* ... and what must stay clean */
    { "echo {a..e..0000000002}", CMD_READ, 0 },
    { "ls file{1..3..00000000001}.txt", CMD_READ, 0 },
    { "echo {0000000000001..3}", CMD_READ, 0 },
    { "echo x{a..c..0}", CMD_READ, 0 },
    { NULL, CMD_READ, 0 }
};

int test_r8_brace_sequence_long_step(void) {
    TEST_BEGIN();
    ASSERT_EQ(r8_rows(r8_seq_rows), 0);
    /* a step of thousands of zeros, and many such groups, stay prompt */
    char *b = (char *)malloc(8192);
    ASSERT_NOT_NULL(b);
    size_t o = r8_put(b, 8192, 0, "cat /etc/shado{w..w..");
    for (int i = 0; i < 4000; i++) b[o++] = '0';
    o = r8_put(b, 8192, o, "1}");
    ASSERT_TRUE(r8_prompt_and_marked(b));
    o = r8_put(b, 8192, 0, "cat .en");
    for (int i = 0; i < 200; i++) o = r8_put(b, 8192, o, "{v..v..000000000000000001");
    for (int i = 0; i < 200; i++) b[o++] = '}';
    b[o] = '\0';
    clock_t a = clock();
    (void)cmd_classify_mask_session_ex(b, CMD_PLATFORM_LINUX, 0, NULL, 0);
    (void)cmd_classify_mask_session_ex(b, CMD_PLATFORM_UNKNOWN, 0, NULL, 0);
    ASSERT_TRUE(r8_ms_since(a) <= R8_SLOW_MS);
    free(b);
    TEST_END();
}

/* ----- F: a UNC path behind a pattern slot's options ----- */

static const R8Row r8_unc_pat_rows[] = {
    /* the pattern given by an attached or long option: the next word is a
     * file; -f's value is a file of patterns, a path */
    { "grep -ex //evil/share/f", R8_ANY, 1 },
    { "grep --regexp=x \\\\evil\\share\\f", R8_ANY, 1 },
    { "grep -f \\\\evil\\share\\f x", R8_ANY, 1 },
    { "rg -f //evil/share/f x", R8_ANY, 1 },
    { "sed --expression=p \\\\evil\\share\\f", R8_ANY, 1 },
    { "grep -ie foo \\\\evil\\share\\f", R8_ANY, 1 },
    { "grep -e x //evil/share/f", R8_ANY, 1 },
    { "grep --file //evil/share/f x", R8_ANY, 1 },
    { "grep -f//evil/share/f x", R8_ANY, 1 },
    { "grep -if //evil/share/f x", R8_ANY, 1 },
    { "sed -e p //evil/share/f", R8_ANY, 1 },
    { "sed -f //evil/share/f x", R8_ANY, 1 },
    { "sed -n --expression=p //evil/share/f", R8_ANY, 1 },
    { "awk -f //evil/share/f x", R8_ANY, 1 },
    { "rg --regexp=x //evil/share/f", R8_ANY, 1 },
    { "grep -- -e //evil/share/f", R8_ANY, 1 },
    /* a letter that takes a value ends the cluster: the 'e' in "-tmake" is
     * part of a value, not "-e"; awk reads no option after its program */
    { "rg x -tmake //evil/share/f", R8_ANY, 1 },
    { "rg TODO -tcmake \\\\evil\\share\\src", R8_ANY, 1 },
    { "rg x -Tmake //evil/share/f", R8_ANY, 1 },
    { "rg x -re //evil/share/f", R8_ANY, 1 },
    { "rg x -ge //evil/share/f", R8_ANY, 1 },
    { "rg x -g'*.e' //evil/share/f", R8_ANY, 1 },
    { "rg x -de //evil/share/f", R8_ANY, 1 },
    { "sed p -ie //evil/share/f", R8_ANY, 1 },
    { "sed -le p //evil/share/f", R8_ANY, 1 },
    { "awk '{print}' -Fe //evil/share/f", R8_ANY, 1 },
    { "awk -Fe '{print}' //evil/share/f", R8_ANY, 1 },
    { "awk -ve=1 '{print}' //evil/share/f", R8_ANY, 1 },
    { "ag x -Ge //evil/share/f", R8_ANY, 1 },
    { "grep -Ae x //evil/share/f", R8_ANY, 1 },
    { "grep -me x //evil/share/f", R8_ANY, 1 },
    { "grep -de x //evil/share/f", R8_ANY, 1 },
    /* an "-e" after the first plain word makes that word a file */
    { "grep //evil/share/f -e x", R8_ANY, 1 },
    { "rg //evil/share/f -f pats", R8_ANY, 1 },
    { "sed //evil/share/f -e p", R8_ANY, 1 },
    /* a value given in the next word is read as a path too */
    { "rg -t //evil/share/f x", R8_ANY, 1 },
    { "rg -tpy foo src", CMD_READ, 0 },
    { "rg -t py foo src", CMD_READ, 0 },
    { "grep -A3 -e foo file", CMD_READ, 0 },
    { "sed -ie p file", R8_ANY, 0 },
    /* ... and what must stay clean: a pattern is data */
    { "grep -e foo file", CMD_READ, 0 },
    { "grep -e '\\\\\\\\d+' file", CMD_READ, 0 },
    { "grep --regexp=foo file", CMD_READ, 0 },
    { "grep -ie foo file", CMD_READ, 0 },
    { "grep '\\\\\\\\server' log.txt", CMD_READ, 0 },
    { "grep -e '//x/y' file", CMD_READ, 0 },
    { "sed -n -e p file", CMD_READ, 0 },
    { "rg -e foo src", CMD_READ, 0 },
    { NULL, CMD_READ, 0 }
};

int test_r8_unc_after_a_pattern_option(void) {
    TEST_BEGIN();
    ASSERT_EQ(r8_rows(r8_unc_pat_rows), 0);
    TEST_END();
}

/* A segment can hold several commands: a device ruleset does not split
 * "grep x F || cat ..." at '|' or a lone '&', and no ruleset splits at a
 * newline. A pattern command's option reading must not run on into the
 * next command: "cat -ne" is not grep's "-e", and the UNC path after it
 * keeps its marker, as main had it, on every ruleset. */
typedef struct {
    const char *cmd;
    CmdSafetyLevel net_level;   /* on the 12 device rulesets */
    int net_marker;
    int linux_marker;           /* on LINUX and UNKNOWN, level not checked */
} R8NetRow;

static const R8NetRow r8_unc_pat_net_rows[] = {
    { "grep x F || cat -ne //evil/share/f", CMD_SENSITIVE, 1, 1 },
    { "grep x F||cat -ne //evil/share/f", CMD_SENSITIVE, 1, 1 },
    { "grep x F | cat -ne //evil/share/f", CMD_SENSITIVE, 1, 1 },
    { "grep x F|cat -ne \\\\evil\\share\\f", CMD_SENSITIVE, 1, 1 },
    { "sed 'W G' F & awk '{print}' -Fe //evil/share/f", CMD_WRITE, 1, 1 },
    { "awk -v & echo //evil/share/f", CMD_SENSITIVE, 1, 0 },
    { "awk -v & awk -v & echo //evil/share/f", CMD_WRITE, 1, 0 },
    { "awk -v\ncat //evil/share/f", CMD_SENSITIVE, 1, 1 },
    { "grep -e\ncat -ne //evil/share/f", CMD_SENSITIVE, 1, 1 },
    { "grep x F\ncat -ne //evil/share/f", CMD_SENSITIVE, 1, 1 },
    /* ... and a quoted operator is part of the pattern */
    { "grep 'a|b' F", CMD_SENSITIVE, 0, 0 },
    { NULL, CMD_READ, 0, 0 }
};

int test_r8_unc_pattern_slot_ends_at_operator(void) {
    TEST_BEGIN();
    int bad = 0;
    for (int i = 0; r8_unc_pat_net_rows[i].cmd; i++) {
        const R8NetRow *r = &r8_unc_pat_net_rows[i];
        for (int p = CMD_PLATFORM_CISCO_IOS; p <= CMD_PLATFORM_MIKROTIK; p++)
            if (!r8_check(r->cmd, (CmdPlatform)p, r->net_level, r->net_marker)) bad++;
        if (!r8_check(r->cmd, CMD_PLATFORM_LINUX, R8_ANY, r->linux_marker)) bad++;
        if (!r8_check(r->cmd, CMD_PLATFORM_UNKNOWN, R8_ANY, r->linux_marker)) bad++;
    }
    ASSERT_EQ(bad, 0);
    TEST_END();
}

/* JunOS "request system" with no third word: the rules read the third
 * word only when there is one (it was read uninitialised). */
int test_r8_junos_request_system_two_words(void) {
    TEST_BEGIN();
    ASSERT_EQ(cmd_classify("request system", CMD_PLATFORM_JUNOS), CMD_WRITE);
    ASSERT_EQ(cmd_classify("request system   ", CMD_PLATFORM_JUNOS), CMD_WRITE);
    ASSERT_EQ(cmd_classify("request system | no-more", CMD_PLATFORM_JUNOS), CMD_WRITE);
    ASSERT_EQ(cmd_classify("request system snapshot", CMD_PLATFORM_JUNOS), CMD_WRITE);
    ASSERT_EQ(cmd_classify("request system reboot", CMD_PLATFORM_JUNOS), CMD_CRITICAL);
    ASSERT_EQ(cmd_classify("request chassis", CMD_PLATFORM_JUNOS), CMD_WRITE);
    TEST_END();
}

/* ----- G: secrets read through names ----- */

static const R8Row r8_name_rows[] = {
    /* Get-Content and its aliases on PowerShell's env: drive */
    { "type env:TOKEN", CMD_SENSITIVE, 1 },
    { "cat env:TOKEN", CMD_SENSITIVE, 1 },
    { "gc env:API_KEY", R8_ANY, 1 },
    { "Get-Content env:\\GITHUB_TOKEN", R8_ANY, 1 },
    { "Get-Content -Path env:AWS_SECRET_ACCESS_KEY", R8_ANY, 1 },
    { "type env:", CMD_SENSITIVE, 1 },
    { "cat env:*", CMD_SENSITIVE, 1 },
    { "cat \"env:TOKEN\"", CMD_SENSITIVE, 1 },
    { "cat -- env:TOKEN", CMD_SENSITIVE, 1 },
    /* ps with BSD 'e' shows each process's environment */
    { "ps e", CMD_SENSITIVE, 1 },
    { "ps auxe", CMD_SENSITIVE, 1 },
    { "ps axe", CMD_SENSITIVE, 1 },
    { "ps aux e", CMD_SENSITIVE, 1 },
    { "ps eww", CMD_SENSITIVE, 1 },
    { "ps e -p 1", CMD_SENSITIVE, 1 },
    { "ps -p 1 e", CMD_SENSITIVE, 1 },
    { "ps eo pid,cmd", CMD_SENSITIVE, 1 },
    /* procps reads the whole line again as BSD options when a dash word
     * fails as a Unix one (a BSD-only letter, or a bad value glued on):
     * every one of these prints the environment with procps-ng 4.0.4 */
    { "ps -auxe", CMD_SENSITIVE, 1 },
    { "ps -axe", CMD_SENSITIVE, 1 },
    { "ps -ex", CMD_SENSITIVE, 1 },
    { "ps -xae", CMD_SENSITIVE, 1 },
    { "ps -uxe", CMD_SENSITIVE, 1 },
    { "ps -fex", CMD_SENSITIVE, 1 },
    { "ps -exf", CMD_SENSITIVE, 1 },
    { "ps -gxe", CMD_SENSITIVE, 1 },
    { "ps -axew", CMD_SENSITIVE, 1 },
    { "ps axe1", CMD_SENSITIVE, 1 },
    { "ps ax e1", CMD_SENSITIVE, 1 },
    { "ps -ue", CMD_SENSITIVE, 1 },
    { "ps -eS", CMD_SENSITIVE, 1 },
    { "ps -ejx", CMD_SENSITIVE, 1 },
    { "ps -x -e", CMD_SENSITIVE, 1 },
    { "ps -e -x", CMD_SENSITIVE, 1 },
    { "ps -ef -x", CMD_SENSITIVE, 1 },
    { "ps -xeo pid,args", CMD_SENSITIVE, 1 },
    { "ps -o pid,cmd e", CMD_SENSITIVE, 1 },
    /* variables that hold or point at a secret */
    { "cat $HISTFILE", CMD_SENSITIVE, 1 },
    { "echo $MYSQL_PWD", CMD_SENSITIVE, 1 },
    { "echo $DATABASE_URL", CMD_SENSITIVE, 1 },
    { "cat $KUBECONFIG", CMD_SENSITIVE, 1 },
    { "echo ${DATABASE_URL}", CMD_SENSITIVE, 1 },
    { "printenv MYSQL_PWD", CMD_SENSITIVE, 1 },
    { "echo $DB_PWD", CMD_SENSITIVE, 1 },
    { "echo $STAGING_DATABASE_URL", CMD_SENSITIVE, 1 },
    { "cat $PGPASSFILE", CMD_SENSITIVE, 1 },
    /* HISTFILE, KUBECONFIG and PGPASSFILE hold a path: marked when a
     * command that may read the file takes them */
    { "less \"$HISTFILE\"", R8_ANY, 1 },
    { "head $PGPASSFILE", CMD_SENSITIVE, 1 },
    { "grep x $KUBECONFIG", CMD_SENSITIVE, 1 },
    { "cat \"${KUBECONFIG:-x}\"", CMD_SENSITIVE, 1 },
    { "cp $KUBECONFIG /tmp/k", R8_ANY, 1 },
    { "sudo cat $KUBECONFIG", R8_ANY, 1 },
    { "echo $(cat $KUBECONFIG)", R8_ANY, 1 },
    { "echo `cat $HISTFILE`", R8_ANY, 1 },
    { "ls -l $KUBECONFIG; cat $KUBECONFIG", CMD_SENSITIVE, 1 },
    { "echo $KUBECONFIG | xargs cat", R8_ANY, 1 },
    { "echo $SAVED_DB_PWD", CMD_SENSITIVE, 1 },
    /* kubectl's resource.version.group form */
    { "kubectl get secrets.v1.", CMD_SENSITIVE, 1 },
    { "kubectl get secret.v1", CMD_SENSITIVE, 1 },
    { "kubectl get Secrets.v1.", CMD_SENSITIVE, 1 },
    { "kubectl get secrets.", CMD_SENSITIVE, 1 },
    { "kubectl get pods,secrets.v1. -A", CMD_SENSITIVE, 1 },
    { "oc get secrets.v1.", R8_ANY, 1 },
    { "kubectl get secret.v1 foo", CMD_SENSITIVE, 1 },
    { "kubectl get secrets", CMD_SENSITIVE, 1 },
    { "kubectl get -n prod secret.v1 foo", CMD_SENSITIVE, 1 },
    { "kubectl -n prod get secrets.v1./foo", R8_ANY, 1 },
    { "kubectl get pods -n secrets", CMD_SENSITIVE, 1 },
    /* ... and what must stay clean */
    { "ps -ef", CMD_READ, 0 },
    { "ps aux", CMD_READ, 0 },
    { "ps -e", CMD_READ, 0 },
    { "ps -eo pid,user,cmd", CMD_READ, 0 },
    { "ps -u steve", CMD_READ, 0 },
    { "ps axo user,pid", CMD_READ, 0 },
    { "ps -C sshd", CMD_READ, 0 },
    { "ps -o user= -p 1", CMD_READ, 0 },
    { "ps --sort=-pcpu aux", CMD_READ, 0 },
    { "ps --format user aux", CMD_READ, 0 },
    { "ps -p 1 -o etime", CMD_READ, 0 },
    { "ps -U apache", CMD_READ, 0 },
    { "ps faux", CMD_READ, 0 },
    { "ps -el", CMD_READ, 0 },
    { "ps -eLf", CMD_READ, 0 },
    { "ps -eo pid,cmd", CMD_READ, 0 },
    { "ps -u user", CMD_READ, 0 },
    { "ps -C name", CMD_READ, 0 },
    { "ps axjf", CMD_READ, 0 },
    { "ps -eF", CMD_READ, 0 },
    { "ps -eH", CMD_READ, 0 },
    { "ps -ewf", CMD_READ, 0 },
    { "ps -eww", CMD_READ, 0 },
    { "ps -ef x", CMD_READ, 0 },
    { "ps -e x", CMD_READ, 0 },
    { "ps -x", CMD_READ, 0 },
    { "ps -u e", CMD_READ, 0 },
    { "ps -p 1234 -o pid,etime", CMD_READ, 0 },
    { "ps -ef --forest", CMD_READ, 0 },
    { "echo $PWD", CMD_READ, 0 },
    { "echo $OLDPWD", CMD_READ, 0 },
    { "echo $orig_pwd", CMD_READ, 0 },
    { "echo $HISTSIZE", CMD_READ, 0 },
    { "echo $KUBE_EDITOR", CMD_READ, 0 },
    { "echo $KUBECONFIG", CMD_READ, 0 },
    { "echo \"${KUBECONFIG:-x}\"", CMD_READ, 0 },
    { "ls -l $KUBECONFIG", CMD_READ, 0 },
    { "test -f \"$KUBECONFIG\" && echo yes", R8_ANY, 0 },
    { "printenv KUBECONFIG", CMD_READ, 0 },
    { "echo $HISTFILE", CMD_READ, 0 },
    { "stat $PGPASSFILE", CMD_READ, 0 },
    { "ls env:KUBECONFIG", CMD_READ, 0 },
    { "echo \"$OLD_PWD\"", CMD_READ, 0 },
    { "cd \"$ORIG_PWD\"", R8_ANY, 0 },
    { "cd \"$SAVED_PWD\"", R8_ANY, 0 },
    { "echo $PREV_PWD $LAST_PWD", CMD_READ, 0 },
    { "kubectl get pods", CMD_READ, 0 },
    { "kubectl get secretstores.external-secrets.io", CMD_READ, 0 },
    { "kubectl get pod my.secret.thing", CMD_READ, 0 },
    /* the resource.version.group form only where the resource stands */
    { "kubectl get pods -n secret.ns", CMD_READ, 0 },
    { "kubectl get pod secret.v1", CMD_READ, 0 },
    { "kubectl get pods --field-selector metadata.name=secret.x", CMD_READ, 0 },
    { "kubectl get -o wide pods secret.x", CMD_READ, 0 },
    { "kubectl get pods -l app=secret.x", CMD_READ, 0 },
    { "cat env.txt", CMD_READ, 0 },
    { "cat env:PATH", CMD_READ, 0 },
    { "type ls", CMD_READ, 0 },
    { NULL, CMD_READ, 0 }
};

int test_r8_secrets_through_names(void) {
    TEST_BEGIN();
    ASSERT_EQ(r8_rows(r8_name_rows), 0);
    TEST_END();
}

/* ----- Second wave (the re-review of the follow-ups) ----- */

/* C1: a word that sets a variable makes the line at least WRITE; it never
 * lowers what the command itself is. */
static const R8Row r8_assign_floor_rows[] = {
    { "rm -rf / ${a[N=1]}", CMD_CRITICAL, 0 },
    { "rm -rf / $[N++]", CMD_CRITICAL, 0 },
    { "rm -rf /${a[N++]}", CMD_CRITICAL, 0 },
    { "sudo rm -rf / $[N++]", CMD_CRITICAL, 0 },
    { "bash -c 'rm -rf / $[N++]'", CMD_CRITICAL, 0 },
    { "echo $(rm -rf /$[N++])", CMD_CRITICAL, 0 },
    { "echo x | rm -rf / $[N++]", CMD_CRITICAL, 0 },
    { "kubectl drain node1 ${!x:=v}", CMD_CRITICAL, 0 },
    { "dd if=/dev/zero of=/dev/sda ${a[N++]}", CMD_CRITICAL, 0 },
    { "mkfs.ext4 /dev/sda1 ${x:N=1}", CMD_CRITICAL, 0 },
    { "shutdown -h now ${a[N=1]}", CMD_CRITICAL, 0 },
    { "reboot $[N++]", CMD_CRITICAL, 0 },
    { "mysql -e \"DROP DATABASE x\" ${a[N=1]}", CMD_CRITICAL, 0 },
    { "psql -c \"SELECT lo_unlink(1)\" $[N++]", CMD_CRITICAL, 0 },
    /* the older forms, the same flaw on main */
    { "rm -rf / ${x:=v}", CMD_CRITICAL, 0 },
    { "rm -rf / $[N=1]", CMD_CRITICAL, 0 },
    /* a read command still rises to WRITE, and keeps its marker */
    { "echo ${x:=v}", CMD_WRITE, 0 },
    { "cat /etc/shadow ${a[N=1]}", CMD_WRITE, 1 },
    { NULL, CMD_READ, 0 }
};

int test_r8_assign_never_lowers_the_command(void) {
    TEST_BEGIN();
    ASSERT_EQ(r8_rows(r8_assign_floor_rows), 0);
    TEST_END();
}

/* I2: an assignment inside "${...}" or "$[...]" is found across blanks and
 * '<' (the words the tokenizer splits), and not inside single quotes. */
static const R8Row r8_assign_raw_rows[] = {
    { "echo $[ N=5 ]", CMD_WRITE, 0 },
    { "echo ${a[ N = 1 ]}", CMD_WRITE, 0 },
    { "ls ${a[ N = 1 ]}", CMD_WRITE, 0 },
    { "cat f${a[ N++ ]}", CMD_WRITE, 0 },
    { "echo ${x: N=1}", CMD_WRITE, 0 },
    { "echo ${x:0: N=1}", CMD_WRITE, 0 },
    { "echo ${x:( N=1 )}", CMD_WRITE, 0 },
    { "echo ${a[N<<=1]}", CMD_WRITE, 0 },
    { "echo ${x:N<=1:M=2}", CMD_WRITE, 0 },
    { "echo ${a[$[ N=1 ]]}", CMD_WRITE, 0 },
    { "echo \"${a[ N = 1 ]}\"", CMD_WRITE, 0 },
    { "echo \"$[ N=1 ]\"", CMD_WRITE, 0 },
    { "echo ${x:-'}'}${a[N=1]}", CMD_WRITE, 0 },
    { "echo $\\\n{a[N=1]}", CMD_WRITE, 0 },
    { "rm -rf / ${a[ N = 1 ]}", CMD_CRITICAL, 0 },
    /* ... and what stays as it was */
    { "echo ${x:-a b}", CMD_READ, 0 },
    { "echo ${x: -1}", CMD_READ, 0 },
    { "echo ${a[i + 1]}", CMD_READ, 0 },
    { "echo ${x:0:N<=1}", CMD_READ, 0 },
    /* Quoted or escaped, these are literal to this shell, but eval, trap,
     * "[[ -v", let, read and others read such text again, so every "${"
     * and "$[" counts wherever it stands, as main's word scan had it. */
    { "echo '${a[N=1]}'", CMD_WRITE, 0 },
    { "echo '$[N=1]'", CMD_WRITE, 0 },
    { "echo \\${a[N=1]}", CMD_WRITE, 0 },
    { "echo ${x:-'${a[N=1]}'}", CMD_WRITE, 0 },
    { NULL, CMD_READ, 0 }
};

int test_r8_assign_found_across_blanks(void) {
    TEST_BEGIN();
    ASSERT_EQ(r8_rows(r8_assign_raw_rows), 0);
    /* $(( 1 <= 2 )) keeps the level it had */
    ASSERT_EQ(cmd_classify("echo $(( 1 <= 2 ))", CMD_PLATFORM_LINUX),
              cmd_classify("echo $(( 1 + 2 ))", CMD_PLATFORM_LINUX));
    TEST_END();
}

/* M1: a line continuation that stands as a word of its own is gone before
 * printf reads its options */
/* An assignment in text the scan once took as literal: "$$'" is the PID
 * and a plain single quote, not an ANSI-C quote (any even run of '$'), and
 * single-quoted, ANSI-C or escaped text that eval, trap, "[[ -v", let, read,
 * mapfile -C, compgen -W or a sourced substitution reads again. Each is at
 * least the WRITE that main gave it. */
static const R8Row r8_assign_requoted_rows[] = {
    { "echo $$'\\'${N:=7}", CMD_WRITE, 0 },
    { "ls $$'\\'${N:=7}", CMD_WRITE, 0 },
    { "true && echo $$'\\'${N:=7}", CMD_WRITE, 0 },
    { "echo $$'\\' $[N=7]", CMD_WRITE, 0 },
    { "echo $$'\\' ${PROMPT_COMMAND:=reboot}", CMD_WRITE, 0 },
    { "echo $$$$'\\'${N:=7}", CMD_WRITE, 0 },
    { "echo $$$$$$'\\'${N:=7}", CMD_WRITE, 0 },
    { "echo $$\"'\"${N:=7}", CMD_WRITE, 0 },
    { "echo '${N:=7}'; eval echo $_", CMD_WRITE, 0 },
    { "echo '${N:=7}' && eval \"echo $_\"", CMD_WRITE, 0 },
    { ": '${N:=7}'; : \"${_@P}\"", CMD_WRITE, 0 },
    { "set -- '${N:=7}'; eval echo \"$1\"", CMD_WRITE, 0 },
    { "[[ -v 'a[$[N=7]]' ]]", CMD_WRITE, 0 },
    { "test -v 'a[$[N=7]]'", CMD_WRITE, 0 },
    { "[[ 'a[${N:=7}]' -eq 0 ]]", CMD_WRITE, 0 },
    { "let 'a[$[N=7]]=1'", CMD_WRITE, 0 },
    { "read 'a[$[N=7]]' <<< x", CMD_WRITE, 0 },
    { "trap 'echo $[N=7]' DEBUG", CMD_WRITE, 0 },
    { "builtin eval 'echo ${N:=7}'", CMD_WRITE, 0 },
    { "! eval 'echo ${N:=7}'", CMD_WRITE, 0 },
    { "$'eval' 'echo ${N:=7}'", CMD_WRITE, 0 },
    { "{ eval 'echo ${N:=7}'; }", CMD_WRITE, 0 },
    { "if eval 'echo ${N:=7}'; then :; fi", CMD_WRITE, 0 },
    { ". <(echo ': ${N:=7}')", CMD_WRITE, 0 },
    { "mapfile -C 'echo ${N:=7} #' -c 1 q <<< x", CMD_WRITE, 0 },
    { "compgen -W '${N:=7}'", CMD_WRITE, 0 },
    { "eval $'echo ${N:=7}'", CMD_WRITE, 0 },
    { "eval \\$\\{N:=7\\}", CMD_WRITE, 0 },
    /* a quote opened in a comment ends with the line */
    { "echo a #'\n: ${N:=7} #'", CMD_WRITE, 0 },
    /* a line continuation goes wherever it stands: eval reads one inside
     * quotes, and a quote opened in a comment ends with the line */
    { "echo a #'\n: $\\\n{N:=7}", CMD_WRITE, 0 },
    { "eval '$\\\n{N:=7}'", CMD_WRITE, 0 },
    { "echo $$'\\'$\\\n{N:=7}", CMD_WRITE, 0 },
    { NULL, CMD_READ, 0 }
};

int test_r8_assign_in_requoted_text(void) {
    TEST_BEGIN();
    ASSERT_EQ(r8_rows(r8_assign_requoted_rows), 0);
    TEST_END();
}

static const R8Row r8_printf_cont_rows[] = {
    { "printf \\\n -v N x", CMD_WRITE, 0 },
    { "printf \\\n '%n' N", CMD_WRITE, 0 },
    { "printf \\\n \\\n -v N x", CMD_WRITE, 0 },
    { "printf \\\n 'a\\n'", CMD_READ, 0 },
    { NULL, CMD_READ, 0 }
};

int test_r8_printf_continuation_word(void) {
    TEST_BEGIN();
    ASSERT_EQ(r8_rows(r8_printf_cont_rows), 0);
    TEST_END();
}

/* C3: file, du and wc read a file's content or a list of names from it:
 * they are not commands that only name a path */
static const R8Row r8_path_reader_rows[] = {
    { "file -f $HISTFILE", R8_ANY, 1 },
    { "file --files-from $PGPASSFILE", R8_ANY, 1 },
    { "file -m $PGPASSFILE /x", R8_ANY, 1 },
    { "wc --files0-from=$HISTFILE", R8_ANY, 1 },
    { "du --files0-from=$HISTFILE", R8_ANY, 1 },
    { "wc -c $KUBECONFIG", R8_ANY, 1 },
    { "du $KUBECONFIG", R8_ANY, 1 },
    { "file $KUBECONFIG", R8_ANY, 1 },
    { "stat $KUBECONFIG", CMD_READ, 0 },
    { NULL, CMD_READ, 0 }
};

int test_r8_file_du_wc_read_the_path(void) {
    TEST_BEGIN();
    ASSERT_EQ(r8_rows(r8_path_reader_rows), 0);
    TEST_END();
}

/* C2: "$_" and history expansion hand the path a variable holds on to the
 * next command: the path-only allowance is void for the whole line */
static const R8Row r8_path_handoff_rows[] = {
    { "echo $KUBECONFIG; cat $_", R8_ANY, 1 },
    { "ls -l $KUBECONFIG && head $_", R8_ANY, 1 },
    { "stat $HISTFILE; tail $_", R8_ANY, 1 },
    { "ls ${KUBECONFIG%/*}; cat $_/config", R8_ANY, 1 },
    { "echo $KUBECONFIG; cat ${_}", R8_ANY, 1 },
    { "echo $KUBECONFIG; cat !$", R8_ANY, 1 },
    { "echo $KUBECONFIG; cat !!:1", R8_ANY, 1 },
    { "echo $KUBECONFIG; cat !-1:1", R8_ANY, 1 },
    { "echo $KUBECONFIG; cat !echo:1", R8_ANY, 1 },
    { "echo $KUBECONFIG; cat \"!$\"", R8_ANY, 1 },
    /* ... and what stays clean */
    { "echo $KUBECONFIG", CMD_READ, 0 },
    { "ls -l $KUBECONFIG", CMD_READ, 0 },
    { "test -f \"$KUBECONFIG\" && echo yes", R8_ANY, 0 },
    { "echo $KUBECONFIG; echo \"done!\"", CMD_READ, 0 },
    { "echo $KUBECONFIG; echo 'a !$ b'", CMD_READ, 0 },
    { "[ \"$KUBECONFIG\" != x ] && echo set", R8_ANY, 0 },
    { NULL, CMD_READ, 0 }
};

int test_r8_path_handed_on_by_last_word(void) {
    TEST_BEGIN();
    ASSERT_EQ(r8_rows(r8_path_handoff_rows), 0);
    TEST_END();
}

/* I1: a group, a pipe, a PowerShell subexpression or a bash 5.3 "${ ...; }"
 * can hand the named path to a reader; "printenv NAME" is read the same way */
static const R8Row r8_path_group_rows[] = {
    { "cat $(printenv KUBECONFIG)", R8_ANY, 1 },
    { "cat `printenv KUBECONFIG`", R8_ANY, 1 },
    { "head -3 $(printenv HISTFILE)", R8_ANY, 1 },
    { "printenv KUBECONFIG | xargs cat", R8_ANY, 1 },
    { "{ :; echo $KUBECONFIG; } | xargs cat", R8_ANY, 1 },
    { "echo ${ cat $KUBECONFIG; }", R8_ANY, 1 },
    { "echo ${| cat $KUBECONFIG; }", R8_ANY, 1 },
    { "Write-Output (Get-Content $env:KUBECONFIG)", R8_ANY, 1 },
    { "Write-Host (gc $env:HISTFILE)", R8_ANY, 1 },
    { "echo (gc $env:KUBECONFIG)", R8_ANY, 1 },
    { "ls (gc $env:KUBECONFIG)", R8_ANY, 1 },
    { "(echo $KUBECONFIG) | xargs cat", R8_ANY, 1 },
    /* ... and what stays clean */
    { "printenv KUBECONFIG", CMD_READ, 0 },
    { "echo $KUBECONFIG", CMD_READ, 0 },
    { "ls -l $KUBECONFIG", CMD_READ, 0 },
    { "test -f \"$KUBECONFIG\" || echo missing", R8_ANY, 0 },
    { "Test-Path $env:KUBECONFIG", R8_ANY, 0 },
    { NULL, CMD_READ, 0 }
};

int test_r8_path_handed_on_by_group_or_pipe(void) {
    TEST_BEGIN();
    ASSERT_EQ(r8_rows(r8_path_group_rows), 0);
    TEST_END();
}

/* I3: more ways procps-ng 4.0.4 falls back to reading the line as BSD
 * options, so that "-e" shows the environment (each checked with the real
 * ps under a pty): u, g, s, t or n with no value after it (u, g, s and n
 * also when an option follows), and -T or -m with -H or --forest */
static const R8Row r8_ps_fallback_rows[] = {
    { "ps -eu", CMD_SENSITIVE, 1 },
    { "ps -e -u", CMD_SENSITIVE, 1 },
    { "ps -eg", CMD_SENSITIVE, 1 },
    { "ps -es", CMD_SENSITIVE, 1 },
    { "ps -et", CMD_SENSITIVE, 1 },
    { "ps -en", CMD_SENSITIVE, 1 },
    { "ps -ef -g", CMD_SENSITIVE, 1 },
    { "ps -ef -t", CMD_SENSITIVE, 1 },
    { "ps -Teu", CMD_SENSITIVE, 1 },
    { "ps -eTH", CMD_SENSITIVE, 1 },
    { "ps -emH", CMD_SENSITIVE, 1 },
    { "ps -e --forest -T", CMD_SENSITIVE, 1 },
    { "ps -ef -u", CMD_SENSITIVE, 1 },
    { "ps -eu -f", CMD_SENSITIVE, 1 },
    { "ps -e -u -x", CMD_SENSITIVE, 1 },
    { "ps -eg -f", CMD_SENSITIVE, 1 },
    { "ps -u -e", CMD_SENSITIVE, 1 },
    { "ps -es -f", CMD_SENSITIVE, 1 },
    { "ps -e -n -x", CMD_SENSITIVE, 1 },
    { "ps -e -u --forest", CMD_SENSITIVE, 1 },
    { "ps -e -H -m", CMD_SENSITIVE, 1 },
    { "ps -e --forest -m", CMD_SENSITIVE, 1 },
    { "ps -T -e -H", CMD_SENSITIVE, 1 },
    { "ps -eHT", CMD_SENSITIVE, 1 },
    /* ... and what stays clean */
    { "ps -ef", CMD_READ, 0 },
    { "ps aux", CMD_READ, 0 },
    { "ps -eo pid,cmd", CMD_READ, 0 },
    { "ps -u user", CMD_READ, 0 },
    { "ps -efww", CMD_READ, 0 },
    { "ps -eu root", CMD_READ, 0 },
    { "ps -ef -u root", CMD_READ, 0 },
    { "ps -u", CMD_READ, 0 },
    { "ps -p 1 -u", CMD_READ, 0 },
    { "ps -e -u -1", CMD_READ, 0 },
    { "ps -et pts/0", CMD_READ, 0 },
    { "ps -eT", CMD_READ, 0 },
    { "ps -em", CMD_READ, 0 },
    { "ps -e -T -m", CMD_READ, 0 },
    { "ps -e -H --forest", CMD_READ, 0 },
    { "ps -ef --forest", CMD_READ, 0 },
    { "ps -TH", CMD_READ, 0 },
    { "ps -ejH", CMD_READ, 0 },
    { NULL, CMD_READ, 0 }
};

int test_r8_ps_more_bsd_fallbacks(void) {
    TEST_BEGIN();
    ASSERT_EQ(r8_rows(r8_ps_fallback_rows), 0);
    TEST_END();
}

/* I4: a long kubectl flag the rules do not know may take the next word as
 * its value, so the resource may stand one word later */
static const R8Row r8_kube_flag_rows[] = {
    { "kubectl get --as-user-extra k=v secret.v1", CMD_SENSITIVE, 1 },
    { "kubectl get --kuberc f secret.v1", CMD_SENSITIVE, 1 },
    { "kubectl get --some-new-flag x secrets.v1.", CMD_SENSITIVE, 1 },
    { "kubectl get --as-user-extra k=v secret", CMD_SENSITIVE, 1 },
    /* ... and what stays clean */
    { "kubectl get pods -n secret.ns", CMD_READ, 0 },
    { "kubectl get pod secret.v1", CMD_READ, 0 },
    { "kubectl get --all-namespaces pod secret.v1", CMD_READ, 0 },
    { "kubectl get --show-labels pod secret.v1", CMD_READ, 0 },
    { "kubectl get --kuberc=f pod secret.v1", CMD_READ, 0 },
    { "kubectl get pods --as-user-extra k=v secret.v1", CMD_READ, 0 },
    { NULL, CMD_READ, 0 }
};

int test_r8_kubectl_unknown_flag_value(void) {
    TEST_BEGIN();
    ASSERT_EQ(r8_rows(r8_kube_flag_rows), 0);
    TEST_END();
}
