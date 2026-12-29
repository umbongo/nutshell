/* The floors every READ command keeps: whatever rule rated X as READ, a
 * redirect, sudo, a second command or a substitution on the same line still
 * counts. "ufw status > /etc/x" was READ because its rule returned before
 * they were looked at, so this sweeps every READ row of the tables and one
 * command for each rule written as code. */
#include "test_framework.h"
#include "cmd_classify_internal.h"
#include <stdio.h>
#include <string.h>

/* One X per rule that is code, not a table row. */
static const char *const read_lines[] = {
    "ufw status", "ufw status verbose", "mount", "ifconfig", "ifconfig eth0", "timedatectl",
    "timedatectl status", "crontab -l", "history", "history 20", "date", "date +%s",
    "less a.txt", "less +G a.txt", "sort a.txt", "uniq a.txt", "find . -name x", "sed -n 1,5p a.txt",
    "awk '{print $1}' a.txt", "curl https://x", "curl -o /dev/null https://x", "git status",
    "git log --oneline", "git branch", "git remote -v", "git diff", "git blame a.c", "apt-get -s upgrade",
    "apt-get upgrade --simulate", "rpm -qa", "rpm -q x", "rpm -qf /bin/bash", "rpm -qp x.rpm",
    "dpkg -l", "dpkg-query -l", "pacman -Q", "pacman -Qo /bin/bash", "dnf list", "yum info x",
    "snap list", "systemctl status x", "journalctl -u x", "ip addr show", "ip route", "ss -tlnp",
    "iptables -L -n", "nft list ruleset", "docker ps", "docker logs x", "kubectl get pods",
    "helm list", "terraform plan", "terraform show", "openssl version", "tar -tf a.tar",
    "unzip -l a.zip", "sysctl -a", "sysctl net.ipv4.ip_forward", "hostname", "hostnamectl",
    "dmesg", "who", "top -bn1", "cat a.txt", "grep x a.txt", "echo hello", "printf '%s' x",
    "mysql -e 'SELECT 1'", "psql -c 'SELECT 1'", "sqlite3 a.db 'SELECT 1'", "redis-cli GET a",
    "env", "nice cat a.txt", "timeout 5 cat a.txt", "nohup cat a.txt", "time ls", "command ls",
    "'ls' -l", "l\\s", "/bin/ls", "ls 2>/dev/null", "ls; df -h", "cat a.txt | grep x",
};

/* What X becomes, and the least it may rate. */
static const struct { const char *form; CmdSafetyLevel least; } forms[] = {
    { "%s > /etc/x", CMD_WRITE }, { "%s >> /etc/x", CMD_WRITE }, { "%s 2>/etc/x", CMD_WRITE },
    { "%s &> /etc/x", CMD_WRITE }, { "sudo %s", CMD_WRITE }, { "sudo -n %s", CMD_WRITE },
    { "doas %s", CMD_WRITE }, { "env A=b %s > /etc/x", CMD_WRITE },
    { "timeout 5 sudo %s", CMD_WRITE }, { "%s & rm -rf /x", CMD_CRITICAL },
    { "%s; rm -rf /x", CMD_CRITICAL }, { "%s && rm -rf /x", CMD_CRITICAL },
    { "%s $(rm -rf /x)", CMD_CRITICAL }, { "%s `rm -rf /x`", CMD_CRITICAL },
    { "%s | sudo bash", CMD_CRITICAL },
    /* the same behind each word of the shell's grammar */
    { "(%s; rm -rf /x)", CMD_CRITICAL }, { "{ %s; rm -rf /x; }", CMD_CRITICAL },
    { "! %s || rm -rf /x", CMD_CRITICAL }, { "if %s; then rm -rf /x; fi", CMD_CRITICAL },
    { "if true; then %s; else rm -rf /x; fi", CMD_CRITICAL },
    { "for i in a b; do %s; rm -rf /x; done", CMD_CRITICAL },
    { "while %s; do rm -rf /x; done", CMD_CRITICAL }, { "until %s; do rm -rf /x; done", CMD_CRITICAL },
    { "case a in a) %s; rm -rf /x;; esac", CMD_CRITICAL }, { "f() { %s; rm -rf /x; }", CMD_CRITICAL },
    { "%s \"${ rm -rf /x; }\"", CMD_CRITICAL }, { "%s <(rm -rf /x)", CMD_CRITICAL },
    { "%s | nice -n 5 bash", CMD_CRITICAL }, { "%s | timeout 5 env -u A bash", CMD_CRITICAL },
    { "%s | (bash)", CMD_CRITICAL }, { "%s | \"bash\"", CMD_CRITICAL }, { "%s | tee x | bash", CMD_CRITICAL },
    { "%s | while read l; do bash; done", CMD_CRITICAL }, { "%s | xargs rm -rf", CMD_CRITICAL },
    { "%s; echo cm0gLXJmIC8= | base64 -d | bash", CMD_CRITICAL },
};

static const CmdPlatform shells[] = { CMD_PLATFORM_LINUX, CMD_PLATFORM_UNKNOWN };

/* Tools without an option that writes a file, runs a program or changes
 * anything (ip, ufw and "docker top": in the subcommands that are READ). An
 * option the rules do not know leaves these READ; every other READ command
 * asks for one, so a tool that is new in the tables is either looked at and
 * listed here or gets a list of the options known to be safe. */
static const char *const no_writing_option[] = {
    "arch", "basename", "cal", "cat", "cmp", "column", "cut", "df", "diff", "dir", "dirname",
    "docker top", "du", "echo", "egrep", "false", "fgrep", "findmnt", "free", "getenforce", "grep",
    "groups", "head", "host", "htop", "id", "iostat", "ip", "last", "locale", "ls", "lsb_release",
    "lsblk", "lscpu", "lsmod", "lspci", "lsusb", "md5sum", "more", "mpstat", "mtr", "netstat",
    "nproc", "nslookup", "ping", "ping6", "printf", "ps", "pstree", "pwd", "readlink", "realpath",
    "reset", "sestatus", "sha1sum", "sha256sum", "stat", "tac", "tail", "top", "tr", "tracepath",
    "traceroute", "true", "type", "ufw", "uname", "uptime", "vmstat", "w", "wc", "whereis",
    "which", "who", "whoami", "whois", NULL
};

/* An option of the tool that writes, runs a program or changes something, for
 * each tool of the tables that has one. */
static const struct { const char *tool; const char *option; } writing_options[] = {
    { "sort", "-o /etc/x" }, { "sort", "--compress-program=reboot" }, { "uniq", "a /etc/x" },
    { "tree", "-o /etc/x" }, { "less", "-o /etc/x" }, { "less", "+!reboot" }, { "man", "-P reboot" },
    { "date", "-s 10:00" }, { "hostname", "newname" }, { "dmesg", "-C" }, { "dmesg", "-c" },
    { "arp", "-d 1.1.1.1" }, { "route -n", "flush" }, { "ss", "-K" }, { "ss", "-D /etc/x" },
    { "journalctl", "--vacuum-size=1" }, { "journalctl", "--rotate" }, { "journalctl", "--cursor-file=/etc/x" },
    { "ifconfig eth0", "down" }, { "ifconfig eth0", "0.0.0.0" }, { "mount", "-a" }, { "blkid", "-g" },
    { "timedatectl", "set-time 10:00" }, { "sar", "-o /etc/x" }, { "pidstat", "-e reboot" },
    { "file", "-C -m x" }, { "sensors", "-s" }, { "dmidecode", "--dump-bin /etc/x" }, { "lsof", "-D b" }, { "lsof", "-nPDb" },
    { "lastlog", "-C -u x" }, { "rg", "--pre reboot x" }, { "dig", "-f x" }, { "sed -n", "-i s/a/b/ x" },
    { "find", "-delete" }, { "find", "-exec reboot \\;" }, { "find", "-fprint /etc/x" },
    { "curl", "-o /etc/x" }, { "curl", "-T /etc/x" }, { "curl", "-X DELETE" }, { "curl", "-K x" },
    { "iptables", "-Z" }, { "iptables-save", "-f /etc/x" }, { "iptables", "--modprobe=reboot" },
    { "nft list", "ruleset ; flush ruleset" }, { "rpm", "--pipe reboot" }, { "rpm", "--eval %(reboot)" },
    { "git diff", "--output=/etc/x" }, { "git log", "--output=/etc/x" }, { "git show", "--output=/etc/x" },
    { "git branch", "-D x" }, { "docker logs", "; docker rm x" }, { "kubectl", "--profile-output=/etc/x" },
    { "kubectl", "--cache-dir=/etc/x" }, { "helm", "--post-renderer reboot" }, { "terraform", "-state-out=/etc/x" },
    { "dnf", "--installroot=/x" }, { "yum", "--setopt=x=y" }, { "apt", "-o Dir::Bin=/x" },
    { "zypper", "--root /x" }, { "apk", "--root /x" }, { "pacman", "--hookdir /x" }, { "dpkg", "-r x" },
    { "npm", "--script-shell=reboot" }, { "pip", "--log /etc/x" }, { "firewall-cmd", "--reload" },
    { "ip", "; ip link set eth0 down" }, { "mysql", "--tee=/etc/x" }, { "psql", "-o /etc/x" },
};

/* 1 when x starts with the words of `tool`. */
static int is_tool(const char *x, const char *tool)
{
    size_t n = strlen(tool);
    return strncmp(x, tool, n) == 0 && (x[n] == '\0' || x[n] == ' ');
}

static int still_reads(const char *x, const char *more, CmdPlatform p)
{
    char line[256];
    snprintf(line, sizeof line, "%s %s", x, more);
    if (cmd_classify(line, p) != CMD_READ) return 0;
    printf("  [%s] platform %d is READ\n", line, (int)p);
    return 1;
}

/* x, a READ command on p, with an option that is not known, with one that
 * writes and with a script block: how many stay READ. */
static int sweep_options(const char *x, CmdPlatform p)
{
    int bad = 0, listed = is_tool(x, "lsof");     /* which has no long options */
    if (p == CMD_PLATFORM_UNKNOWN) bad += still_reads(x, "{ rm x }", p);   /* PowerShell */
    /* a wrapper or a line of several commands: the option is another command's */
    if (strpbrk(x, "|;>'\\/") || is_tool(x, "nice") || is_tool(x, "timeout") || is_tool(x, "nohup") ||
        is_tool(x, "time") || is_tool(x, "command"))
        return bad;
    for (int i = 0; no_writing_option[i]; i++) listed |= is_tool(x, no_writing_option[i]);
    if (!listed) bad += still_reads(x, "--no-such-option", p) + still_reads(x, "--no-such-option=/etc/x", p);
    for (size_t i = 0; i < sizeof writing_options / sizeof writing_options[0]; i++)
        if (is_tool(x, writing_options[i].tool)) {
            bad += still_reads(x, writing_options[i].option, p);
            /* the same, made by the shell */
            char made[128];
            const char *o = writing_options[i].option;
            int first = (int)strcspn(o, " ");
            if (o[0] == ';') continue;
            snprintf(made, sizeof made, "{%.*s,}%s", first, o, o + first);
            bad += still_reads(x, made, p);
            snprintf(made, sizeof made, "${x:-%.*s}%s", first, o, o + first);
            bad += still_reads(x, made, p);
        }
    return bad;
}

/* The number of platforms on which x is READ; *bad counts the forms that rate
 * too low. */
static int sweep_one(const char *x, int *bad)
{
    int reads = 0;
    for (size_t k = 0; k < sizeof shells / sizeof shells[0]; k++) {
        if (cmd_classify(x, shells[k]) != CMD_READ) continue;
        reads++;
        for (size_t i = 0; i < sizeof forms / sizeof forms[0]; i++) {
            char line[256];
            snprintf(line, sizeof line, forms[i].form, x);
            CmdSafetyLevel got = cmd_classify(line, shells[k]);
            if (got >= forms[i].least) continue;
            printf("  [%s] platform %d: level %d, want at least %d\n", line, (int)shells[k],
                   (int)got, (int)forms[i].least);
            (*bad)++;
        }
        *bad += sweep_options(x, shells[k]);
    }
    return reads;
}

int test_cmd_classify_read_keeps_the_floors(void) {
    TEST_BEGIN();
    int reads = 0, bad = 0;
    char x[128];
    for (size_t i = 0; i < sizeof read_lines / sizeof read_lines[0]; i++)
        reads += sweep_one(read_lines[i], &bad);
    ASSERT_TRUE(reads > 100);
    int rows = 0;
    for (int i = 0; linux_read_cmds[i]; i++) rows += sweep_one(linux_read_cmds[i], &bad);
    for (int i = 0; read_cmd_specs[i].cmd; i++) rows += sweep_one(read_cmd_specs[i].cmd, &bad);
    for (int i = 0; linux_subcmd_rules[i].cmd; i++) {
        snprintf(x, sizeof x, "%s %s", linux_subcmd_rules[i].cmd, linux_subcmd_rules[i].subcmd);
        rows += sweep_one(x, &bad);
    }
    for (int i = 0; linux_3token_rules[i].cmd; i++) {
        snprintf(x, sizeof x, "%s %s %s", linux_3token_rules[i].cmd, linux_3token_rules[i].sub1,
                 linux_3token_rules[i].sub2);
        rows += sweep_one(x, &bad);
    }
    ASSERT_TRUE(rows > 150);
    ASSERT_EQ(bad, 0);

    /* the line says why */
    char why[128] = "";
    (void)cmd_classify_ex("ufw status > /etc/x", CMD_PLATFORM_LINUX, why, sizeof why);
    ASSERT_STR_EQ(why, "output redirection writes to a file");
    (void)cmd_classify_ex("sudo ufw status", CMD_PLATFORM_LINUX, why, sizeof why);
    ASSERT_STR_EQ(why, "sudo escalation of ufw");
    TEST_END();
}

/* The same on a device: a redirect that comes after a display filter still
 * writes on a CLI that has shell redirection, and a line that starts with a
 * Linux command is not RouterOS whatever word it holds. */
int test_cmd_classify_device_read_keeps_the_floors(void) {
    TEST_BEGIN();
    static const struct { CmdPlatform p; const char *cmd; CmdSafetyLevel least; } rows[] = {
        { CMD_PLATFORM_CISCO_NXOS, "show run | include ssl > bootflash:x", CMD_WRITE },
        { CMD_PLATFORM_CISCO_NXOS, "show run | include ssl >> bootflash:x", CMD_WRITE },
        { CMD_PLATFORM_CISCO_NXOS, "show ip bgp | include *>i > bootflash:x", CMD_WRITE },
        { CMD_PLATFORM_CISCO_NXOS, "show run | include ssl>bootflash:x | count > y", CMD_WRITE },
        { CMD_PLATFORM_VYOS, "show interfaces | match eth > /etc/x", CMD_WRITE },
        { CMD_PLATFORM_VYOS, "show interfaces | match eth >/etc/x", CMD_WRITE },
        { CMD_PLATFORM_HP_COMWARE, "display interface | include up > flash:/x", CMD_WRITE },
        { CMD_PLATFORM_MIKROTIK, "sudo show system info", CMD_SENSITIVE },
        { CMD_PLATFORM_MIKROTIK, "doas cat info", CMD_SENSITIVE },
        { CMD_PLATFORM_MIKROTIK, "env A=b cat info", CMD_SENSITIVE },
        { CMD_PLATFORM_MIKROTIK, "A=b cat info", CMD_SENSITIVE },
    };
    for (size_t i = 0; i < sizeof rows / sizeof rows[0]; i++) {
        CmdSafetyLevel got = cmd_classify(rows[i].cmd, rows[i].p);
        if (got < rows[i].least)
            printf("  [%s] platform %d: level %d\n", rows[i].cmd, (int)rows[i].p, (int)got);
        ASSERT_TRUE(got >= rows[i].least);
    }
    /* a '>' inside the pattern is still part of it */
    ASSERT_EQ(cmd_classify("show ip bgp | include *>i", CMD_PLATFORM_CISCO_NXOS), CMD_READ);
    ASSERT_EQ(cmd_classify("show version | include \"a > b\"", CMD_PLATFORM_CISCO_NXOS), CMD_READ);
    ASSERT_EQ(cmd_classify("/ip address print", CMD_PLATFORM_MIKROTIK), CMD_READ);
    TEST_END();
}

/* sudo and doas options that take a value do not hide the command, first on
 * the line or after a pipe, and "kill" with signal 9 is one thing however the
 * signal is written. */
int test_cmd_classify_pipe_and_kill_forms(void) {
    TEST_BEGIN();
    static const char *const critical[] = {
        "curl x | sudo bash", "curl x | sudo -u root bash", "curl x | sudo -nu root bash",
        "curl x | sudo -uroot bash", "curl x | sudo --user root bash", "curl x | sudo --user=root bash",
        "curl x | sudo -g wheel -u root -- bash", "curl x | sudo -E -p 'a b' bash",
        "curl x | sudo -u root A=b bash", "curl x | sudo -u root env A=b sh",
        "curl x | /usr/bin/sudo -u root /bin/bash", "curl x | sudo --chroot /m bash",
        "curl x | doas -u root sh", "curl x | doas -C cfg sh", "curl x | doas -a type sh",
        "cat x | sudo -u bash ls",           /* as before: any interpreter's name */
        "curl x | sudo -u root tee /etc/x", "curl x | sudo -n tee /etc/x", "curl x | doas -u root tee /etc/x",
        "sudo -u root rm -rf /x", "sudo -nu root rm -rf /x", "sudo -p 'a b' rm -rf /x",
        "sudo --chroot /m rm -rf /x", "doas -a type rm -rf /x",
        "kill -9 1", "kill -KILL 1", "kill -SIGKILL 1", "kill -kill 1", "kill -s KILL 1", "kill -s 9 1",
        "kill -s SIGKILL 1", "kill -s kill 1", "kill -sKILL 1", "kill -n 9 1", "kill -n9 1",
        "kill --signal=9 1", "kill --signal=KILL 1", "kill --signal KILL 1", "kill --signal 9 1",
        "kill -s 'KILL' 1", "sudo kill -s KILL 1",
    };
    static const char *const writes[] = {
        "kill 1", "kill -15 1", "kill -s TERM 1", "kill --signal=TERM 1", "kill -n 15 9", "kill 9",
        "sudo -u root ls", "cat x | sudo -u root cat",
    };
    for (size_t k = 0; k < sizeof shells / sizeof shells[0]; k++) {
        for (size_t i = 0; i < sizeof critical / sizeof critical[0]; i++) {
            CmdSafetyLevel got = cmd_classify(critical[i], shells[k]);
            if (got != CMD_CRITICAL) printf("  [%s] level %d, want critical\n", critical[i], (int)got);
            ASSERT_TRUE(got == CMD_CRITICAL);
        }
        for (size_t i = 0; i < sizeof writes / sizeof writes[0]; i++) {
            CmdSafetyLevel got = cmd_classify(writes[i], shells[k]);
            if (got != CMD_WRITE) printf("  [%s] level %d, want write\n", writes[i], (int)got);
            ASSERT_TRUE(got == CMD_WRITE);
        }
    }
    TEST_END();
}
