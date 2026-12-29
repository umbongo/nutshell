/* tests/test_cmd_netrules.c
 *
 * The matcher behind the network-device rule tables (cmd_netrules.h): the
 * pattern language, the rule that wins, the flags, the reason templates, and
 * the shape of every shipped table. What the tables say about real commands
 * is tested in the test_cmd_classify*.c files. */
#include "test_framework.h"
#include "cmd_netrules.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NR_MAX_WORDS 40

/* Splits on single spaces; the words point into `line`. */
static size_t nr_split(const char *line, NetWord *w)
{
    size_t n = 0;
    while (*line && n < NR_MAX_WORDS) {
        const char *s = line;
        while (*line && *line != ' ') line++;
        w[n].s = s;
        w[n].len = (size_t)(line - s);
        n++;
        if (*line) line++;
    }
    return n;
}

static int nr_m(const char *pattern, const char *line)
{
    NetWord w[NR_MAX_WORDS];
    size_t n = nr_split(line, w);
    return netrules_match(pattern, w, n);
}

static CmdSafetyLevel nr_c(const NetRuleset *rs, const char *line, char *reason, size_t cap,
                           const char **secret)
{
    NetWord w[NR_MAX_WORDS];
    size_t n = nr_split(line, w);
    return netrules_classify(rs, w, n, reason, cap, secret);
}

/* ----- The pattern language ----- */

int test_netrules_words_and_abbreviations(void) {
    TEST_BEGIN();
    ASSERT_TRUE(nr_m("reload", "reload"));
    ASSERT_TRUE(nr_m("reload", "RELOAD"));
    ASSERT_FALSE(nr_m("reload", "rel"));        /* no capitals: spelled in full */
    ASSERT_FALSE(nr_m("reload", "reloads"));
    ASSERT_FALSE(nr_m("reload", ""));

    ASSERT_FALSE(nr_m("CONFigure Terminal", "con t"));
    ASSERT_TRUE(nr_m("CONFigure Terminal", "conf t"));
    ASSERT_TRUE(nr_m("CONFigure Terminal", "CoNfI TeRm"));
    ASSERT_TRUE(nr_m("CONFigure Terminal", "configure terminal"));
    ASSERT_FALSE(nr_m("CONFigure Terminal", "configures terminal"));
    ASSERT_FALSE(nr_m("CONFigure Terminal", "config x"));
    ASSERT_FALSE(nr_m("CONFigure Terminal", "conf"));

    /* the last capital marks it, past digits and hyphens too */
    ASSERT_TRUE(nr_m("RUNning-config", "run"));
    ASSERT_TRUE(nr_m("system:RUNning-config", "system:run"));
    ASSERT_FALSE(nr_m("system:RUNning-config", "system:ru"));
    TEST_END();
}

int test_netrules_prefix_any_and_choice(void) {
    TEST_BEGIN();
    ASSERT_TRUE(nr_m("show*", "show"));
    ASSERT_TRUE(nr_m("show*", "SHOWfoo"));
    ASSERT_FALSE(nr_m("show*", "sho"));

    ASSERT_TRUE(nr_m("no * x", "no anything x"));
    ASSERT_FALSE(nr_m("no * x", "no x"));

    ASSERT_TRUE(nr_m("clear {bgp|isis}", "clear bgp"));
    ASSERT_TRUE(nr_m("clear {bgp|isis}", "clear ISIS"));
    ASSERT_FALSE(nr_m("clear {bgp|isis}", "clear bgp|isis"));
    ASSERT_FALSE(nr_m("clear {bgp|isis}", "clear ospf"));
    ASSERT_TRUE(nr_m("{RELoad|nat*|@fs} x", "relo x"));
    ASSERT_TRUE(nr_m("{RELoad|nat*|@fs} x", "nat64 x"));
    ASSERT_TRUE(nr_m("{RELoad|nat*|@fs} x", "flash:a x"));
    ASSERT_FALSE(nr_m("{RELoad|nat*|@fs} x", "re x"));
    TEST_END();
}

int test_netrules_rest_and_line_end(void) {
    TEST_BEGIN();
    /* without a final "..." the pattern is the whole line */
    ASSERT_FALSE(nr_m("shutdown", "shutdown now"));
    ASSERT_TRUE(nr_m("shutdown ...", "shutdown"));
    ASSERT_TRUE(nr_m("shutdown ...", "shutdown now please"));

    /* in the middle */
    ASSERT_TRUE(nr_m("hw-module ... reset ...", "hw-module reset"));
    ASSERT_TRUE(nr_m("hw-module ... reset ...", "hw-module module 1 reset hard"));
    ASSERT_FALSE(nr_m("hw-module ... reset ...", "hw-module module 1"));

    /* before the last word: only the last one counts */
    ASSERT_TRUE(nr_m("copy ... running-config", "copy tftp: running-config"));
    ASSERT_TRUE(nr_m("copy ... running-config", "copy running-config"));
    ASSERT_TRUE(nr_m("copy ... running-config", "copy running-config x running-config"));
    ASSERT_FALSE(nr_m("copy ... running-config", "copy running-config tftp:"));

    /* twice */
    ASSERT_TRUE(nr_m("a ... b ... c", "a x b y c"));
    ASSERT_TRUE(nr_m("a ... b ... c", "a b c b c"));
    ASSERT_FALSE(nr_m("a ... b ... c", "a c b"));
    TEST_END();
}

int test_netrules_word_classes(void) {
    TEST_BEGIN();
    ASSERT_TRUE(nr_m("delete ... @fs ...", "delete /force flash:x"));
    ASSERT_TRUE(nr_m("delete ... @fs ...", "delete BOOTFLASH: x"));
    ASSERT_FALSE(nr_m("delete ... @fs ...", "delete flash"));
    ASSERT_TRUE(netrules_is_fs_word("sup-bootflash:a", 15));
    ASSERT_FALSE(netrules_is_fs_word("flash:", 5));      /* the length bounds the word */

    ASSERT_TRUE(nr_m("copy * @url", "copy x tftp:"));
    ASSERT_TRUE(nr_m("copy * @url", "copy x tftp"));
    ASSERT_TRUE(nr_m("copy * @url", "copy x SCP://h/f"));
    ASSERT_TRUE(nr_m("copy * @url", "copy x https://h/f"));
    ASSERT_FALSE(nr_m("copy * @url", "copy x tftpd"));
    ASSERT_FALSE(nr_m("copy * @url", "copy x flash:tftp"));
    TEST_END();
}

int test_netrules_destination(void) {
    TEST_BEGIN();
    ASSERT_TRUE(nr_m("copy ... $config", "copy tftp: running-config"));
    ASSERT_TRUE(nr_m("copy ... $config", "copy tftp: running-config vrf mgmt"));
    ASSERT_TRUE(nr_m("copy ... $config", "copy tftp: start /noconfirm"));
    ASSERT_TRUE(nr_m("copy ... $config", "copy tftp: nvram:startup-config vrf m /noconfirm"));
    ASSERT_TRUE(nr_m("copy ... $config", "copy x system:run"));
    ASSERT_TRUE(nr_m("copy ... $config", "copy x flash:config.text"));
    /* the source position does not count */
    ASSERT_FALSE(nr_m("copy ... $config", "copy running-config tftp:"));
    ASSERT_FALSE(nr_m("copy ... $config", "copy running-config tftp: vrf mgmt"));

    ASSERT_TRUE(nr_m("copy RUNning-config $url", "copy running-config tftp: vrf mgmt"));
    ASSERT_FALSE(nr_m("copy RUNning-config $url", "copy running-config flash:x"));
    ASSERT_FALSE(nr_m("copy RUNning-config $url", "copy running-config tftp: x"));

    /* any word or choice can be anchored; the verb is never an option */
    ASSERT_TRUE(nr_m("copy ... ${tftp|usb}", "copy a usb /x"));
    ASSERT_FALSE(nr_m("copy ... $x", "copy vrf"));
    ASSERT_TRUE(nr_m("$/x", "/x"));
    TEST_END();
}

int test_netrules_pattern_check(void) {
    TEST_BEGIN();
    static const char *const good[] = {
        "reload", "SHow ...", "show* ...", "no * x", "copy ... $config", "{a|Bc|d*}",
        "a ... @fs ...", "copy ... ${a|b}", "...", "{ip|system:*} x", "$url", NULL
    };
    static const char *const bad[] = {
        "", " a", "a ", "a  b", "a ... ...", "{a|}", "{}", "{a", "a}", "a|b", "@disk",
        "a*b", "SHow*", "$config x", "$config ...", "$", "a ....", "\"a\"", "{a|{b}}",
        "a {b|...}", NULL
    };
    for (int i = 0; good[i]; i++) {
        if (!netrules_pattern_ok(good[i])) printf("  good pattern refused: \"%s\"\n", good[i]);
        ASSERT_TRUE(netrules_pattern_ok(good[i]));
    }
    for (int i = 0; bad[i]; i++) {
        if (netrules_pattern_ok(bad[i])) printf("  bad pattern accepted: \"%s\"\n", bad[i]);
        ASSERT_FALSE(netrules_pattern_ok(bad[i]));
    }
    TEST_END();
}

/* ----- The rule that wins ----- */

int test_netrules_most_specific_wins(void) {
    TEST_BEGIN();
    /* the same rows both ways round: the order of a table never matters */
    static const NetRule rows[] = {
        { "no ...", CMD_WRITE, 0, "one" },
        { "no ip ...", CMD_READ, 0, "two" },
        { "no * ...", CMD_CRITICAL, 0, "longer" },
        { "SHow ...", CMD_READ, 0, "show" },
        { "SHUTdown ...", CMD_CRITICAL, 0, "shutdown" },
        { "SHutter ...", CMD_WRITE, 0, "shutter" },
        { "copy tftp ...", CMD_CRITICAL, 0, "from" },
        { "copy ... tftp", CMD_WRITE, 0, "to" },
        { NULL, 0, 0, NULL }
    };
    enum { N = sizeof rows / sizeof rows[0] - 1 };
    NetRule back[N + 1];
    for (size_t i = 0; i < N; i++) back[i] = rows[N - 1 - i];
    back[N] = rows[N];
    const NetRuleset sets[2] = { { rows, NULL, "none: {1}" }, { back, NULL, "none: {1}" } };
    for (int i = 0; i < 2; i++) {
        char r[64] = "";
        /* more named words, at any level */
        ASSERT_EQ(nr_c(&sets[i], "no ip x", r, sizeof r, NULL), CMD_READ);
        ASSERT_STR_EQ(r, "two");
        /* as many named words: the longer pattern */
        ASSERT_EQ(nr_c(&sets[i], "no x", r, sizeof r, NULL), CMD_CRITICAL);
        ASSERT_STR_EQ(r, "longer");
        ASSERT_EQ(nr_c(&sets[i], "no", r, sizeof r, NULL), CMD_WRITE);
        /* an ambiguous abbreviation: the worst */
        ASSERT_EQ(nr_c(&sets[i], "sh x", r, sizeof r, NULL), CMD_WRITE);
        ASSERT_STR_EQ(r, "shutter");
        ASSERT_EQ(nr_c(&sets[i], "shut", r, sizeof r, NULL), CMD_CRITICAL);
        ASSERT_STR_EQ(r, "shutdown");
        ASSERT_EQ(nr_c(&sets[i], "sho", r, sizeof r, NULL), CMD_READ);
        ASSERT_EQ(nr_c(&sets[i], "copy tftp tftp", r, sizeof r, NULL), CMD_CRITICAL);
        ASSERT_EQ(nr_c(&sets[i], "copy x tftp", r, sizeof r, NULL), CMD_WRITE);
        /* nothing matches; no words at all */
        ASSERT_EQ(nr_c(&sets[i], "foo bar", r, sizeof r, NULL), CMD_SENSITIVE);
        ASSERT_STR_EQ(r, "none: foo");
        ASSERT_EQ(nr_c(&sets[i], "", r, sizeof r, NULL), CMD_READ);
        ASSERT_STR_EQ(r, "none: foo");
    }
    /* a full tie, which only differs in the reason: the first row */
    static const NetRule tie[] = {
        { "a b ...", CMD_WRITE, 0, "first" },
        { "a ... b", CMD_WRITE, 0, "second" },
        { NULL, 0, 0, NULL }
    };
    const NetRuleset ts = { tie, NULL, "none" };
    char tr[16] = "";
    ASSERT_EQ(nr_c(&ts, "a b", tr, sizeof tr, NULL), CMD_WRITE);
    ASSERT_STR_EQ(tr, "first");
    TEST_END();
}

int test_netrules_first_word_after_a_gap(void) {
    TEST_BEGIN();
    static const NetRule rows[] = {
        { "ha ...", CMD_SENSITIVE, 0, "other" },
        { "ha ... failover ...", CMD_CRITICAL, NR_FIRST, "failover" },
        { "ha ... manage ...", CMD_WRITE, NR_FIRST, "manage" },
        { "ha ... flash ... format ...", CMD_CRITICAL, NR_FIRST, "format" },
        { NULL, 0, 0, NULL }
    };
    const NetRuleset rs = { rows, NULL, "none" };
    char r[64] = "";
    ASSERT_EQ(nr_c(&rs, "ha manage 1 failover", r, sizeof r, NULL), CMD_WRITE);
    ASSERT_STR_EQ(r, "manage");
    ASSERT_EQ(nr_c(&rs, "ha x failover manage", r, sizeof r, NULL), CMD_CRITICAL);
    ASSERT_STR_EQ(r, "failover");
    /* earlier beats more named words */
    ASSERT_EQ(nr_c(&rs, "ha manage flash format", r, sizeof r, NULL), CMD_WRITE);
    ASSERT_EQ(nr_c(&rs, "ha flash manage format", r, sizeof r, NULL), CMD_CRITICAL);
    ASSERT_STR_EQ(r, "format");
    ASSERT_EQ(nr_c(&rs, "ha flash manage", r, sizeof r, NULL), CMD_WRITE);
    ASSERT_EQ(nr_c(&rs, "ha x", r, sizeof r, NULL), CMD_SENSITIVE);
    ASSERT_STR_EQ(r, "other");
    TEST_END();
}

/* ----- Flags, parents and reasons ----- */

static const NetRule nr_base_rows[] = {
    { "do ...", CMD_READ, NR_INNER, NULL },
    { "action * cli command ...", CMD_WRITE, NR_INNER_FLOOR_W, "stored by action {2}" },
    { "show ...", CMD_READ, 0, NULL },
    { "nat ...", CMD_WRITE, 0, "base {1}" },
    { "reload ...", CMD_WRITE, 0, "base reload" },
    { "wipe ...", CMD_CRITICAL, 0, "base wipe" },
    { "export ...", CMD_WRITE, NR_SECRETS, "export" },
    { "quiet ...", CMD_WRITE, 0, NULL },
    { NULL, 0, 0, NULL }
};
static const NetRuleset nr_base = { nr_base_rows, NULL, "none: {1}" };
static const NetRule nr_own_rows[] = {
    { "nat ...", CMD_WRITE, 0, "own {1}" },
    { "reload ...", CMD_CRITICAL, 0, "own reload" },
    { "wipe ...", CMD_READ, 0, NULL },
    { NULL, 0, 0, NULL }
};
static const NetRuleset nr_own = { nr_own_rows, &nr_base, NULL };

int test_netrules_parent_and_inner(void) {
    TEST_BEGIN();
    char r[64] = "";
    /* a table's own rows come before its parent's, whatever the level */
    ASSERT_EQ(nr_c(&nr_own, "nat x", r, sizeof r, NULL), CMD_WRITE);
    ASSERT_STR_EQ(r, "own nat");
    ASSERT_EQ(nr_c(&nr_own, "wipe x", r, sizeof r, NULL), CMD_READ);
    ASSERT_EQ(nr_c(&nr_own, "foo x", r, sizeof r, NULL), CMD_SENSITIVE);
    ASSERT_STR_EQ(r, "none: foo");

    /* an inner command: any number of carriers, {1} counts from the command */
    ASSERT_EQ(nr_c(&nr_base, "do show x", r, sizeof r, NULL), CMD_READ);
    ASSERT_EQ(nr_c(&nr_base, "do do DO nat x", r, sizeof r, NULL), CMD_WRITE);
    ASSERT_STR_EQ(r, "base nat");
    /* nothing to carry */
    ASSERT_EQ(nr_c(&nr_base, "do", r, sizeof r, NULL), CMD_SENSITIVE);
    ASSERT_STR_EQ(r, "none: do");
    ASSERT_EQ(nr_c(&nr_base, "do do", r, sizeof r, NULL), CMD_SENSITIVE);

    /* with a parent both judge it: the stricter wins, the parent on a tie */
    ASSERT_EQ(nr_c(&nr_own, "do reload", r, sizeof r, NULL), CMD_CRITICAL);
    ASSERT_STR_EQ(r, "own reload");
    ASSERT_EQ(nr_c(&nr_own, "do wipe", r, sizeof r, NULL), CMD_CRITICAL);
    ASSERT_STR_EQ(r, "base wipe");
    ASSERT_EQ(nr_c(&nr_own, "do nat", r, sizeof r, NULL), CMD_WRITE);
    ASSERT_STR_EQ(r, "base nat");
    TEST_END();
}

int test_netrules_stored_command_floor(void) {
    TEST_BEGIN();
    char r[64] = "";
    ASSERT_EQ(nr_c(&nr_base, "action 1.0 cli command show x", r, sizeof r, NULL), CMD_WRITE);
    ASSERT_STR_EQ(r, "stored by action 1.0");
    ASSERT_EQ(nr_c(&nr_base, "action 1.0 cli command foo", r, sizeof r, NULL), CMD_WRITE);
    ASSERT_EQ(nr_c(&nr_base, "action 1.0 cli command wipe", r, sizeof r, NULL), CMD_CRITICAL);
    ASSERT_STR_EQ(r, "base wipe");
    ASSERT_EQ(nr_c(&nr_base, "do action 2 cli command do show", r, sizeof r, NULL), CMD_WRITE);
    ASSERT_STR_EQ(r, "stored by action 2");
    ASSERT_EQ(nr_c(&nr_own, "action 1 cli command reload", r, sizeof r, NULL), CMD_CRITICAL);
    /* nothing stored */
    ASSERT_EQ(nr_c(&nr_base, "action 1 cli command", r, sizeof r, NULL), CMD_SENSITIVE);
    TEST_END();
}

int test_netrules_secrets_flag(void) {
    TEST_BEGIN();
    const char *s = "x";
    (void)nr_c(&nr_base, "show x", NULL, 0, &s);
    ASSERT_NULL(s);
    ASSERT_EQ(nr_c(&nr_base, "export x", NULL, 0, &s), CMD_WRITE);
    ASSERT_STR_EQ(s, "export");
    (void)nr_c(&nr_own, "do export x", NULL, 0, &s);
    ASSERT_STR_EQ(s, "export");
    (void)nr_c(&nr_base, "action 1 cli command export x", NULL, 0, &s);
    ASSERT_STR_EQ(s, "export");
    (void)nr_c(&nr_base, "", NULL, 0, &s);
    ASSERT_NULL(s);
    TEST_END();
}

int test_netrules_reason_template(void) {
    TEST_BEGIN();
    static const NetRule rows[] = {
        { "set ... {ip|mask} ...", CMD_WRITE, 0, "{1} sets {+}, not {9}{x}{" },
        { "exact", CMD_WRITE, 0, "[{+}]" },
        { NULL, 0, 0, NULL }
    };
    const NetRuleset rs = { rows, NULL, "none" };
    char r[64] = "";
    (void)nr_c(&rs, "SET a b Mask ip", r, sizeof r, NULL);
    ASSERT_STR_EQ(r, "SET sets Mask, not {x}{");
    (void)nr_c(&rs, "exact", r, sizeof r, NULL);
    ASSERT_STR_EQ(r, "[]");

    /* cut to the buffer, always terminated */
    char small[9];
    memset(small, 'z', sizeof small);
    (void)nr_c(&rs, "SET mask", small, sizeof small - 1, NULL);
    ASSERT_STR_EQ(small, "SET set");
    ASSERT_EQ(small[8], 'z');
    char one[2] = "z";
    (void)nr_c(&rs, "SET mask", one, 1, NULL);
    ASSERT_STR_EQ(one, "");
    ASSERT_EQ(nr_c(&rs, "SET mask", NULL, 0, NULL), CMD_WRITE);

    /* no reason given: the buffer is left alone */
    strcpy(r, "kept");
    ASSERT_EQ(nr_c(&nr_base, "quiet", r, sizeof r, NULL), CMD_WRITE);
    ASSERT_STR_EQ(r, "kept");
    TEST_END();
}

/* ----- The shipped tables ----- */

int test_netrules_tables_are_well_formed(void) {
    TEST_BEGIN();
    static const struct { const char *name; const NetRuleset *rs; } all[] = {
        { "ios", &netrules_cisco_ios }, { "nxos", &netrules_cisco_nxos },
        { "asa", &netrules_cisco_asa }, { "aos-cx", &netrules_aruba_cx },
        { "arubaos", &netrules_aruba_os }, { "procurve", &netrules_hp_procurve },
        { "panos", &netrules_panos }, { "fortios", &netrules_fortios },
    };
    for (size_t t = 0; t < sizeof all / sizeof all[0]; t++) {
        const NetRuleset *rs = all[t].rs;
        ASSERT_TRUE(rs->parent != NULL || rs->no_match_reason != NULL);
        for (const NetRule *r = rs->rules; r->pattern; r++) {
            int ok = netrules_pattern_ok(r->pattern) && r->level <= CMD_CRITICAL;
            /* the words every matching line has at a fixed place */
            const char *gap = strstr(r->pattern, "...");
            size_t fixed = 0;
            for (const char *p = r->pattern; *p && (!gap || p < gap); p++)
                fixed += p == r->pattern || p[-1] == ' ';
            for (const char *p = r->reason ? r->reason : ""; *p; p++) {
                if (*p != '{') continue;
                /* {n} names one of those words, {+} needs a "..." with a word
                 * after it */
                if (p[1] == '+') ok = ok && strstr(r->pattern, "... ") != NULL;
                else ok = ok && p[1] >= '1' && (size_t)(p[1] - '0') <= fixed;
                ok = ok && p[2] == '}';
            }
            /* printed on the card after "Exposes secrets:" */
            if (r->flags & NR_SECRETS)
                ok = ok && r->reason && r->reason[0] && !strchr(r->reason, '{') &&
                     strlen(r->reason) + sizeof "; opens a network share" <= CMD_REASON_MAX &&
                     r->level >= CMD_SENSITIVE;
            if (r->flags & NR_FIRST) ok = ok && strstr(r->pattern, "... ") != NULL;
            if (r->flags & (NR_INNER | NR_INNER_FLOOR_W))
                ok = ok && strcmp(r->pattern + strlen(r->pattern) - 4, " ...") == 0;
            for (const NetRule *q = rs->rules; q != r; q++)
                ok = ok && strcmp(q->pattern, r->pattern) != 0;
            if (!ok) printf("  %s: bad row \"%s\"\n", all[t].name, r->pattern);
            ASSERT_TRUE(ok);
        }
    }
    TEST_END();
}

/* Forms the port to tables had to keep that no older test covers. */
int test_netrules_port_kept_these(void) {
    TEST_BEGIN();
    static const struct { CmdPlatform p; const char *cmd; CmdSafetyLevel l; const char *why; }
    rows[] = {
        /* the first subcommand on the line decides */
        { CMD_PLATFORM_FORTIOS, "execute ha manage 1 failover", CMD_WRITE, "execute ha manage" },
        { CMD_PLATFORM_FORTIOS, "execute ha failover manage", CMD_CRITICAL,
          "execute ha: HA state change" },
        { CMD_PLATFORM_FORTIOS, "diagnose sys top 5 kill", CMD_READ, "" },
        { CMD_PLATFORM_FORTIOS, "diagnose sys kill 9 top", CMD_CRITICAL,
          "diagnose sys kill: process kill" },
        { CMD_PLATFORM_FORTIOS, "diagnose sys top flash format", CMD_READ, "" },
        /* the last word of a copy, and nothing after it */
        { CMD_PLATFORM_CISCO_IOS, "copy tftp: running-config", CMD_CRITICAL,
          "copy to running-config: replaces device config" },
        { CMD_PLATFORM_CISCO_IOS, "copy tftp: running-config vrf mgmt", CMD_WRITE,
          "config command: copy" },
        { CMD_PLATFORM_HP_PROCURVE, "copy tftp tftp", CMD_CRITICAL,
          "copy tftp: imports config/image" },
        { CMD_PLATFORM_HP_PROCURVE, "copy running-config tftp", CMD_WRITE,
          "copy to tftp: export" },
        /* the reason shows the word as typed */
        { CMD_PLATFORM_CISCO_IOS, "hw-module subslot 0/1 RELOAD reset", CMD_CRITICAL,
          "hw-module RELOAD: hardware restart" },
        { CMD_PLATFORM_PANOS, "set deviceconfig system x netmask ip-address", CMD_CRITICAL,
          "set deviceconfig system netmask: can strand management session" },
        /* NX-OS and ASA: own rows first, then IOS; behind "do", IOS on a tie */
        { CMD_PLATFORM_CISCO_NXOS, "reload cancel", CMD_CRITICAL, "reload: device/module reboot" },
        { CMD_PLATFORM_CISCO_IOS, "reload cancel", CMD_READ, "" },
        { CMD_PLATFORM_CISCO_NXOS, "do guestshell enable", CMD_WRITE, "guestshell enable" },
        { CMD_PLATFORM_CISCO_ASA, "crypto map x", CMD_WRITE, "ASA config: crypto" },
        { CMD_PLATFORM_CISCO_ASA, "do crypto map x", CMD_WRITE, "config command: crypto" },
        { CMD_PLATFORM_CISCO_ASA, "do do", CMD_SENSITIVE, "unrecognised IOS command: do" },
        /* no abbreviation that was not accepted before */
        { CMD_PLATFORM_CISCO_IOS, "sh run", CMD_SENSITIVE, "reads stored secrets" },
        { CMD_PLATFORM_CISCO_IOS, "sh ip route", CMD_SENSITIVE, "unrecognised IOS command: sh" },
        { CMD_PLATFORM_CISCO_IOS, "conf t", CMD_WRITE, "configure terminal: enters config mode" },
        { CMD_PLATFORM_FORTIOS, "showfoo", CMD_SENSITIVE, "unrecognised FortiOS command: showfoo" },
    };
    for (size_t i = 0; i < sizeof rows / sizeof rows[0]; i++) {
        char r[128] = "";
        CmdSafetyLevel l = cmd_classify_ex(rows[i].cmd, rows[i].p, r, sizeof r);
        if (l != rows[i].l || strcmp(r, rows[i].why) != 0)
            printf("  \"%s\": %d \"%s\"\n", rows[i].cmd, (int)l, r);
        ASSERT_EQ(l, rows[i].l);
        ASSERT_STR_EQ(r, rows[i].why);
    }
    TEST_END();
}

/* A line of any length is read to its end. */
int test_netrules_long_line(void) {
    TEST_BEGIN();
    static const size_t counts[] = { 29, 30, 31, 32, 33, 64, 65, 5000 };
    for (size_t i = 0; i < sizeof counts / sizeof counts[0]; i++) {
        size_t n = counts[i];
        char *line = malloc(2 * n + 32);
        ASSERT_NOT_NULL(line);
        if (!line) break;
        size_t o = (size_t)sprintf(line, "delete");
        for (size_t k = 0; k < n; k++) { line[o++] = ' '; line[o++] = 'a'; }
        line[o] = '\0';
        ASSERT_EQ(cmd_classify(line, CMD_PLATFORM_CISCO_IOS), CMD_SENSITIVE);
        strcpy(line + o, " flash:x");
        ASSERT_EQ(cmd_classify(line, CMD_PLATFORM_CISCO_IOS), CMD_CRITICAL);
        free(line);
    }
    TEST_END();
}
