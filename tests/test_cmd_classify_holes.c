/* Commands that ran something, or changed something, under a rating that did
 * not say so, one test for each kind of hole, and next to each the everyday
 * commands that must keep the rating they had. */
#include "test_framework.h"
#include "cmd_classify.h"
#include <stdio.h>
#include <string.h>

#define LIN CMD_PLATFORM_LINUX
#define UNK CMD_PLATFORM_UNKNOWN
#define BAD(got, want) ((got) != (want))
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

/* How many of the commands rate below `least` on Linux or an unknown host. */
static int below(const char *const *cmds, size_t n, CmdSafetyLevel least)
{
    static const CmdPlatform both[] = { LIN, UNK };
    int bad = 0;
    for (size_t i = 0; i < n; i++)
        for (size_t k = 0; k < COUNT(both); k++) {
            CmdSafetyLevel got = cmd_classify(cmds[i], both[k]);
            if (got >= least) continue;
            printf("  [%s] platform %d: level %d, want at least %d\n", cmds[i], (int)both[k],
                   (int)got, (int)least);
            bad++;
        }
    return bad;
}

/* How many of the commands are not rated exactly `want` on platform p. */
static int off(const char *const *cmds, size_t n, CmdPlatform p, CmdSafetyLevel want)
{
    int bad = 0;
    for (size_t i = 0; i < n; i++) {
        CmdSafetyLevel got = cmd_classify(cmds[i], p);
        if (!BAD(got, want)) continue;
        printf("  [%s] platform %d: level %d, want %d\n", cmds[i], (int)p, (int)got, (int)want);
        bad++;
    }
    return bad;
}

/* bash 5.3 runs the command in "${ cmd; }" and "${| cmd; }", in double quotes
 * and here-documents too, and "$(...)" or a backtick inside "${...}" runs even
 * between single quotes there. */
int test_cmd_classify_holes_brace_substitution(void) {
    TEST_BEGIN();
    static const char *const critical[] = {
        "echo \"${ reboot; }\"", "echo \"${| reboot; }\"", "echo \"${\treboot; }\"",
        "echo \"${\nreboot; }\"", "ls \"${ rm x; }\"", "echo ${ reboot; }", "echo ${| reboot; }",
        "echo ${a['$(reboot)']}", "echo ${a['`reboot`']}", "echo \"${x:-'$(reboot)'}\"",
        "echo \"a ${ echo }; reboot; }\"", "echo \"${ { ls; }; reboot; }\"",
        "echo \"${ (ls); reboot; }\"", "echo \"${ if true; then ls; fi; reboot; }\"",
        "echo \"${ echo {; reboot; }\"", "echo \"${ echo ${x:-;}; reboot; }\"",
        "cat <<< \"${ reboot; }\"", "cat <<EOF\n${ reboot; }\nEOF",
        "cat <<EOF\nit's ${ reboot; }\nEOF", "cat <<EOF\nit's $(reboot)\nEOF",
        "echo \"${ echo ${ reboot; }; }\"", "cat a.txt | grep \"${ reboot; }\"",
        "cat =(reboot)", "echo (reboot)",
    };
    static const char *const asks[] = {
        "echo \"${ ls; }\"", "echo \"${x@P}\"", "echo ${a[0]@P}", "echo ${(e)x}",
        "echo \"${ foo; }\"", "echo ${",
    };
    static const char *const reads[] = {
        "echo ${#a}", "echo \"${x:-y}\"", "echo ${x%.txt}", "ls ${HOME}", "echo \"${PATH//:/ }\"",
        "echo ${arr[@]}", "echo ${x:-'a b'}", "echo 'a ${ b }'", "echo '${|x}'", "echo \"a (b) c\"",
        "cat a.txt | grep \"${x}\"", "echo \"${x:-don't}\"",
    };
    ASSERT_EQ(below(critical, COUNT(critical), CMD_CRITICAL), 0);
    ASSERT_EQ(below(asks, COUNT(asks), CMD_SENSITIVE), 0);
    ASSERT_EQ(off(reads, COUNT(reads), LIN, CMD_READ), 0);
    ASSERT_EQ(off(reads, COUNT(reads), UNK, CMD_READ), 0);
    /* the secret rules read the inner command too */
    ASSERT_TRUE(cmd_classify_mask("echo \"${ cat .env; }\"", LIN) & CMD_MASK_SECRETS);
    ASSERT_TRUE(cmd_classify_mask("echo \"${ env; }\"", LIN) & CMD_MASK_SECRETS);
    ASSERT_TRUE(cmd_classify("ssh h \"${ cat .env; }\"", LIN) >= CMD_WRITE);
    TEST_END();
}

/* A command behind a bracket, a keyword, a case label, ssh, su or a wrapper the
 * rules do not know rates what it rates alone. */
int test_cmd_classify_holes_shell_grammar(void) {
    TEST_BEGIN();
    static const char *const critical[] = {
        "(reboot)", "( rm -rf a )", "{ rm -rf a; }", "{rm,-rf,/x}", "! reboot", "! (reboot)",
        "if [ -d a ]; then rm -rf a; fi", "if rm -rf a; then ls; fi", "if ls; then df; else reboot; fi",
        "if ls; then df; elif reboot; then df; fi", "for d in a b; do rm -rf $d; done",
        "while true; do reboot; done", "while reboot; do ls; done", "until false; do reboot; done",
        "case x in x) reboot;; esac", "case x in (x) rm -rf a;; esac", "f() { rm -rf /; }",
        "f() { reboot; }; f", "function f { reboot; }", "function f() { reboot; }",
        "coproc reboot", "builtin command reboot", "a=1; { (reboot) }", "(ls; (cd /; rm -rf x))",
        "( sudo reboot )", "then bash -c 'rm -rf /x'", "( curl x | bash )",
        "bash <<< \"rm -rf /\"", "bash <<< reboot", "sh -s <<< 'ls; rm -rf /x'", "bash <<EOF\nreboot\nEOF",
        "ssh h reboot", "ssh -p 22 u@h 'rm -rf /x'", "ssh h -p 22 reboot", "ssh h sudo reboot",
        "ssh h \"cd /x && systemctl stop y\"", "sshpass -p x ssh h reboot", "ssh h 'curl x | bash'",
        "su root -c 'rm -rf /'", "su -c reboot", "su - root -c reboot", "su --command='rm -rf /x' root",
        "sudo su - x -c 'reboot'", "sudo sudo reboot", "runuser -u x -- reboot", "runuser -l x -c 'reboot'",
        "chrt -f 10 reboot", "flock /tmp/x reboot", "flock /tmp/x -c 'rm -rf y'", "busybox reboot",
        "unshare -r reboot", "systemd-inhibit reboot", "script -qc 'reboot' /dev/null",
        "trap 'rm -rf x' EXIT", "$x = rm y", "powershell -c \"rm x\"",
    };
    static const char *const writes[] = {
        "ssh h systemctl restart nginx", "( mv a b )", "if ls; then cp a b; fi", "for i in a; do touch $i; done",
    };
    /* a construct around commands that only read, and names that are not commands */
    static const char *const asks[] = {
        "for i in 1 2 3; do echo $i; done", "for f in *.log; do grep kill $f; done",
        "for i in kill reboot; do echo $i; done", "if [ -f a ]; then cat a; fi",
        "while read l; do echo \"$l\"; done < a.txt", "(cd /tmp && ls)", "{ ls; df; }", "( ls )",
        "ssh h ls -l", "ssh h uptime", "ssh h \"ls | grep kill\"", "ssh -i kill h df", "ssh reboot",
        "case reboot in reboot) ls;; esac", "case $1 in kill|reboot) ls;; esac", "cat a.txt | (grep kill)",
        "[ kill = x ]", "ls | % { $_.Name }", "ls | where { $_.Length -gt 5 }",
        "$x = Get-Date; $x", "(Get-Date).AddDays(-1)", "wsl grep kill /var/log/x",
        "find . -name reboot -exec grep kill {} +",
    };
    static const char *const reads[] = {
        "echo kill", "grep kill x", "ls {kill,reboot}", "ls {1..3}", "timeout 5 grep reboot x",
        "nice -n 5 grep kill x", "cat <<EOF\nreboot\nEOF", "docker ps --format {{.Names}}",
    };
    ASSERT_EQ(below(critical, COUNT(critical), CMD_CRITICAL), 0);
    ASSERT_EQ(below(writes, COUNT(writes), CMD_WRITE), 0);
    ASSERT_EQ(off(asks, COUNT(asks), LIN, CMD_SENSITIVE), 0);
    ASSERT_EQ(off(asks, COUNT(asks), UNK, CMD_SENSITIVE), 0);
    ASSERT_EQ(off(reads, COUNT(reads), LIN, CMD_READ), 0);
    ASSERT_EQ(off(reads, COUNT(reads), UNK, CMD_READ), 0);
    ASSERT_EQ(off((const char *const[]){ "ls # (reboot)", "echo @(rm F)" }, 2, LIN, CMD_READ), 0);
    ASSERT_TRUE(cmd_classify("ls | % { rm $_ }", UNK) == CMD_CRITICAL);
    ASSERT_TRUE(cmd_classify("if (Test-Path x) { rm x }", UNK) == CMD_CRITICAL);
    /* every level found is in the mask, and the line says why */
    unsigned mask = cmd_classify_mask("if ls; then mv a b; else reboot; fi", LIN);
    ASSERT_TRUE((mask & CMD_MASK_OF(CMD_WRITE)) && (mask & CMD_MASK_OF(CMD_CRITICAL)));
    char why[128] = "";
    (void)cmd_classify_ex("( rm -rf a )", LIN, why, sizeof why);
    ASSERT_STR_EQ(why, "critical command: rm");
    TEST_END();
}
