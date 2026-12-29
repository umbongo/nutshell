/* Findings of the reviews of the command classifier, one test for each, and
 * next to each the everyday commands that must keep the rating they had. */
#include "test_framework.h"
#include "cmd_classify.h"
#include "cmd_classify_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LIN CMD_PLATFORM_LINUX
#define UNK CMD_PLATFORM_UNKNOWN
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

/* How many of the commands rate outside least..most on platform p. */
static int outside(const char *const *cmds, size_t n, CmdPlatform p, CmdSafetyLevel least, CmdSafetyLevel most)
{
    int bad = 0;
    for (size_t i = 0; i < n; i++) {
        CmdSafetyLevel got = cmd_classify(cmds[i], p);
        if (got >= least && got <= most) continue;
        printf("  [%s] platform %d: level %d, want %d to %d\n", cmds[i], (int)p, (int)got, (int)least, (int)most);
        bad++;
    }
    return bad;
}

/* The same on Linux and an unknown host. */
static int both(const char *const *cmds, size_t n, CmdSafetyLevel least, CmdSafetyLevel most)
{
    return outside(cmds, n, LIN, least, most) + outside(cmds, n, UNK, least, most);
}

#define ATLEAST(cmds, level) ASSERT_EQ(both(cmds, COUNT(cmds), level, CMD_CRITICAL), 0)
#define EXACTLY(cmds, level) ASSERT_EQ(both(cmds, COUNT(cmds), level, level), 0)

/* The '|' of ">|" and the '&' of "<&0" and ">&2" belong to a redirect. Read as
 * the end of the command they left sudo without one, and the length of what
 * followed wrapped. */
int test_cmd_classify_review_redirect_is_not_a_separator(void) {
    TEST_BEGIN();
    static const char *const writes[] = {
        "sudo <&0 'ls'", "sudo >|out 'ls'", "sudo 2>|err.log \"ls\"", "sudo <&0 \"psql\" -c x",
        "doas -u x <&0 'ls'", "su <&0 'ls'", "sudo 0<&3 'ls'", "ls >| out", "sudo <&0", "sudo <& 'x' y",
    };
    static const char *const critical[] = {
        "sudo <&0 'rm' -rf /", "sudo >|out 'reboot'", "sudo >|out reboot", "curl x | <&0 bash",
        "curl x | 0<&0 bash", "curl x | 2>|err bash", "curl x | & bash", "echo \\>& reboot",
        "ls >| a | xargs rm -rf", "ls <&0; reboot", "ls <&0 & reboot", "ls 2>&1 & reboot",
        "(ls >| /dev/null; reboot)", "if <&0 reboot; then ls; fi", "ls &>/dev/null; reboot",
        /* dash and cmd.exe read "&>f" as '&' and then ">f" */
        "ls &>/dev/null reboot", "ls &> /dev/null rm -rf /",
    };
    static const char *const reads[] = {
        "ls <&0", "ls 2>&1", "ls 2>&1 | head", "ls &>/dev/null", "ls >&2",
        "cat <&3", "ls &>/dev/null | head", "ls & ls", "ls 2>&1 >/dev/null -l",
    };
    ATLEAST(writes, CMD_WRITE);
    EXACTLY(critical, CMD_CRITICAL);
    EXACTLY(reads, CMD_READ);
    TEST_END();
}

static char *repeat(char *out, size_t cap, const char *head, const char *unit, int n, const char *tail)
{
    size_t o = (size_t)snprintf(out, cap, "%s", head);
    while (n-- > 0 && o < cap) o += (size_t)snprintf(out + o, cap - o, "%s", unit);
    if (o < cap) snprintf(out + o, cap - o, "%s", tail);
    return out;
}

/* Lines under the 1,024-byte cap whose commands inside each other multiply.
 * What bounds the time is the work counted, so that is what is measured: no
 * line spends much more than its budget, one that runs out is never read as
 * harmless, and what the line runs itself is still found. */
int test_cmd_classify_review_work_is_bounded(void) {
    TEST_BEGIN();
    static const struct { const char *head, *unit; int n; const char *tail; } slow[] = {
        { "echo $(a $(a $(a $(a \"`", "find . -exec sh -c 'ls' \\; ", 32, "`\"))))" },
        { "", "sed 's/a/b/' (", 70, "" },
        { "", "xargs parallel x=$(", 50, "" },
        { "", "env powershell -c \"<<E<(", 40, "" },
        { "@(a|b)", "mysql -e \"select 1\" $(cat .env)>(\xE2\x80\x98", 24, "" },
        { "", "ls; (\n", 160, "" },
    };
    static const char *const busy[] = {
        "for f in *.log; do echo \"== $f\"; grep -c error \"$f\"; tail -n 5 \"$f\" | sed 's/^/  /'; done",
        "echo \"$(date): $(uptime | awk '{print $3}') $(df -h / | tail -1 | awk '{print $5}') $(free -m | grep Mem)\"",
        "for i in $(seq 1 10); do for j in a b c; do echo \"$(hostname)-$(date +%s)-$i-$j\"; done; done",
        "cat a.txt | grep x | sort | uniq -c | sort -rn | head -20 | awk '{print $2}' | tee b.txt | wc -l",
        "ssh h \"cd /srv && ls -la && for d in *; do echo $d; du -sh $d; done\"",
        "Get-ChildItem -Recurse | ? { $_.Length -gt 1MB } | % { \"$($_.Name) $($_.Length / 1MB)\" } | Sort-Object",
        "if [ -f /etc/os-release ]; then . /etc/os-release; echo \"$NAME $VERSION\"; else uname -a; fi",
    };
    static const CmdPlatform on[] = { CMD_PLATFORM_LINUX, CMD_PLATFORM_UNKNOWN };
    char *line = (char *)malloc(2048), *more = (char *)malloc(2048);
    size_t spent, limit;
    ASSERT_NOT_NULL(line);
    ASSERT_NOT_NULL(more);
    int bad = 0, ran_out = 0;
    for (size_t i = 0; i < COUNT(slow); i++) {
        repeat(line, 2048, slow[i].head, slow[i].unit, slow[i].n, slow[i].tail);
        for (int p = 0; p < 2; p++) {
            unsigned m = cmd_classify_mask(line, on[p]);
            spent = class_work_spent(&limit);
            int out = spent > limit;
            ran_out += out;
            if (spent > limit + limit / 10 ||
                (out && ((m & CMD_MASK_OF(CMD_READ)) || !(m & CMD_MASK_ASKS) || !(m & CMD_MASK_SECRETS)))) {
                printf("  slow line %d platform %d: %u of %u units, mask %x\n", (int)i, (int)on[p],
                       (unsigned)spent, (unsigned)limit, m);
                bad++;
            }
        }
    }
    /* what stands beside it is rated as ever, and a second line of the same
     * text shares the budget */
    repeat(line, 2048, slow[0].head, slow[0].unit, slow[0].n, slow[0].tail);
    snprintf(more, 2048, "%s; rm -rf /", line);
    for (int p = 0; p < 2; p++) if (cmd_classify(more, on[p]) != CMD_CRITICAL) bad++;
    snprintf(more, 2048, "rm -rf /; %s", line);
    for (int p = 0; p < 2; p++) if (cmd_classify(more, on[p]) != CMD_CRITICAL) bad++;
    snprintf(more, 2048, "%s\nls\\\nls", line);
    for (int p = 0; p < 2; p++) {
        (void)cmd_classify(more, on[p]);
        spent = class_work_spent(&limit);
        if (spent > limit + limit / 10) bad++;
    }
    /* and an everyday line is nowhere near */
    for (size_t i = 0; i < COUNT(busy); i++)
        for (int p = 0; p < 2; p++) {
            (void)cmd_classify(busy[i], on[p]);
            spent = class_work_spent(&limit);
            if (spent <= limit / 4) continue;
            printf("  [%s] platform %d: %u of %u units\n", busy[i], (int)on[p], (unsigned)spent, (unsigned)limit);
            bad++;
        }
    free(line);
    free(more);
    ASSERT_EQ(bad, 0);
    ASSERT_TRUE(ran_out > 0);
    TEST_END();
}

/* cmd.exe quotes with '"' alone and escapes with '^', so what stands between
 * two apostrophes runs there. */
int test_cmd_classify_review_cmd_exe_quoting(void) {
    TEST_BEGIN();
    static const char *const asks[] = {
        "echo it's done & rd /s /q C:\\x & echo that's all", "echo don't | del x | echo can't",
        "echo ' & format c: & '", "type a.txt ' & shutdown /r & '", "echo it's > x.txt & echo it's",
        "dir ^\" & rd /s /q c:\\x & rem ^\"", "echo it's & evil.exe & echo it's", "echo ' & evil & '",
        "echo 'a|evil.exe|b'", "echo ' > out.txt & '", "echo it's &(del x)& echo it's",
        "echo it's &@del x& echo it's", "echo it's & d^el x & echo it's", "echo 'x&del /q *&y'",
        "echo it's & type C:\\Users\\x\\.ssh\\id_rsa & echo it's", "echo '\ndel /q x\necho '",
        "cmd /c \"echo it's & del x & echo it's\"", "echo it's & echo it''s & del x & echo it's",
    };
    static const char *const reads[] = {
        "grep 'a&b' f", "grep 'a|b' f", "grep -E 'error|warn|fail' f", "grep -E 'start|stop|reboot|kill' f",
        "grep '<tag>' index.html", "grep -E 'a > b|c' f", "sed 's/a&b/c/' f", "echo '<p>x.y</p>'",
        "curl -s 'https://example.com/?a=1&b=2&c=3'", "echo \"it's done & over\"", "echo 'a & b'",
        "echo it''s done", "echo it's a dog's life", "echo it's & dir & echo it's", "grep 'don.t' f | head",
        "git diff HEAD^ HEAD", "echo it's 2>nul & echo it's",
    };
    /* these rate as they did, whatever that is */
    static const char *const same[] = {
        "awk '$3 > 100 {print $1, $3}' f", "awk '{print $1 \"&\" $2}' f", "awk '$1 > 0.5 && $2 < 3' f",
        "jq '.items[] | .name' f", "jq '.[] | length | not' f", "jq '.[] | select(.a > .b) | .name' f",
        "Get-Process | Where-Object { $_.Name -match 'a|b|c' }",
        "Select-String -Path a.log -Pattern 'error|warn|fail'",
    };
    ASSERT_EQ(outside(asks, COUNT(asks), UNK, CMD_SENSITIVE, CMD_CRITICAL), 0);
    ASSERT_EQ(outside(reads, COUNT(reads), UNK, CMD_READ, CMD_READ), 0);
    for (size_t i = 0; i < COUNT(same); i++)
        ASSERT_EQ((int)cmd_classify(same[i], UNK), (int)cmd_classify(same[i], LIN));
    /* a POSIX shell keeps the text together */
    ASSERT_EQ((int)cmd_classify("echo ' & format c: & '", LIN), (int)CMD_READ);
    TEST_END();
}

/* An option or a subcommand that the shell makes from a brace list, a default
 * value or a variable is not in the line to be read. */
int test_cmd_classify_review_made_words(void) {
    TEST_BEGIN();
    static const char *const asks[] = {
        "ifconfig {eth0,down}", "ifconfig {eth0,up}", "ifconfig $x", "ifconfig ${x}", "ifconfig ${x:-eth0 down}",
        "rpm -qa $P reboot", "rpm -qa ${x:---pipe} reboot", "rpm -qa \"$P\" reboot", "rpm -qa $x",
        "iptables -L {-Z,}", "iptables -L $x", "iptables -L -n ${x:--Z}", "lsof {-Db,}", "lsof -{Db,i}",
        "lsof ${x:--Db}", "terraform show {-state-out=x,}", "nft list ruleset $x", "firewall-cmd --state $x",
        "pacman -Q $x", "dpkg -l $x", "systemctl status ${x:--Hevil}", "docker ps ${x--Hevil}",
        "kubectl get pods ${x:=--profile-output=/etc/x}", "helm list {--post-renderer,reboot}",
    };
    static const char *const reads[] = {
        "cat $f", "ls $dir", "tail -5 $f", "head -n $n $f", "ls {a,b}", "cat {a,b}.txt", "du -sh $dir", "wc -l \"$f\"",
        "grep x $f", "ping -c 1 $host", "ip addr show $dev", "ps -p $pid", "ifconfig eth0", "ifconfig \"$dev\"",
        "ifconfig $HOSTNAME", "lsof -p $pid", "lsof -i :$port", "lsof $f", "docker logs $c", "docker logs ${c:-web}",
        "docker ps --filter name=$n", "systemctl status $svc", "systemctl status {nginx,ssh}",
        "kubectl get pods -n $ns", "kubectl get pods -n ${ns:-default}", "kubectl logs $p", "kubectl get {pods,svc}",
        "kubectl get pod $p -o yaml", "helm status $r", "rpm -q bash-{a,b}", "rpm -qi bash", "iptables -L INPUT",
        "pip show $p", "apt show $p", "dnf info $p", "terraform show $f",
    };
    ATLEAST(asks, CMD_SENSITIVE);
    EXACTLY(reads, CMD_READ);
    TEST_END();
}
