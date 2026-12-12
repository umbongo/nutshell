/* src/core/cmd_classify.c */
#include "cmd_classify.h"
#include <string.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>

/* ----- Linux command tables ----- */

static const char *linux_critical_cmds[] = {
    "rm", "shred", "truncate", "dd", "mkfs", "wipefs",
    "reboot", "shutdown", "poweroff", "halt",
    "killall", "pkill",
    "fdisk", "gdisk", "parted", "lvremove", "vgremove", "pvremove",
    /* filesystem / block-device destruction (spec 3.1) */
    "fsck", "e2fsck", "xfs_repair", "resize2fs", "blkdiscard", "sgdisk",
    "mdadm", "cryptsetup", "dmsetup", "losetup",
    /* takes resources away from a running system (spec 3.1) */
    "swapoff", "umount", "chroot", "kexec", "telinit",
    /* kernel module removal (spec 3.1) */
    "insmod", "rmmod",
    /* disables SELinux enforcement (spec 3.1) */
    "setenforce",
    /* wholesale firewall ruleset replacement (spec 3.1) */
    "iptables-restore",
    /* account removal / lock-out (spec 3.1) -- userdel moved here from
     * linux_write_cmds: removing an account is CRITICAL, not WRITE */
    "userdel", "groupdel", "deluser",
    /* whole-system upgrade / interface drop (spec 3.1) */
    "do-release-upgrade", "ifdown",
    NULL
};

static const char *linux_critical_prefixes[] = {
    "mkfs.",   /* mkfs.ext4, mkfs.xfs, etc. */
    NULL
};

static const char *linux_write_cmds[] = {
    "mv", "cp", "mkdir", "chmod", "chown", "ln", "touch", "rsync",
    "apt", "apt-get", "yum", "dnf", "pacman", "pip", "pip3", "npm", "yarn",
    /* userdel moved to linux_critical_cmds (spec 3.1: account removal) */
    "useradd", "usermod", "passwd", "groupadd",
    "make", "gcc", "cmake", "cargo", "go",
    "git", "svn",
    "docker", "kubectl",
    "crontab",
    "tar", "zip", "unzip", "gzip",
    "wget",
    "firewall-cmd",
    "tee",
    "vim", "vi", "nano", "emacs", "ed", "pico",
    "awk",
    /* spec 3.2 WRITE additions */
    "chattr", "setfacl", "visudo", "groupmod", "chgrp", "install", "patch",
    "bunzip2", "xz", "7z", "logrotate",
    "update-grub", "grub2-mkconfig", "dracut", "update-initramfs", "ldconfig",
    "ntpdate", "ansible", "ansible-playbook", "at", "batch", "systemd-run",
    "brctl", "ovs-vsctl", "logger",
    /* additional package managers, now flat WRITE by default like apt/dnf;
     * specific query subcommands stay SAFE via the unmatched-command
     * fallthrough, specific removal subcommands are upgraded to CRITICAL
     * below via linux_subcmd_rules (spec 3.1 F5) */
    "zypper", "apk", "rpm", "dpkg", "snap", "flatpak", "gem", "emerge",
    /* container / IaC / orchestration tooling (spec 3.1/3.2, F10) */
    "podman", "helm", "terraform",
    /* networking tooling (spec 3.1/3.2) */
    "nmcli", "netplan", "tc",
    NULL
};

/* Package managers: a dry-run flag anywhere makes the invocation read-only,
 * whatever the subcommand would otherwise be (apt-get purge --dry-run reports
 * what it would remove and removes nothing). */
static const char *pkg_mgr_cmds[] = {
    "apt", "apt-get", "aptitude", "dnf", "yum", "zypper", "pacman", "apk",
    "rpm", "dpkg", "snap", "flatpak", "emerge", "pip", "pip3", "npm", "yarn",
    NULL
};

static const char *pkg_mgr_dry_run_flags[] = {
    "--simulate", "--dry-run", "--just-print", "--no-act", "--recon",
    "--assume-no", NULL
};

/* Subcommand-sensitive: cmd + subcommand -> level */
typedef struct {
    const char *cmd;
    const char *subcmd;
    CmdSafetyLevel level;
} SubcmdRule;

static const SubcmdRule linux_subcmd_rules[] = {
    /* systemctl */
    { "systemctl", "stop",    CMD_CRITICAL },
    { "systemctl", "disable", CMD_CRITICAL },
    { "systemctl", "mask",    CMD_CRITICAL },
    { "systemctl", "start",   CMD_WRITE },
    { "systemctl", "restart", CMD_WRITE },
    { "systemctl", "reload",  CMD_WRITE },
    { "systemctl", "enable",  CMD_WRITE },
    { "systemctl", "status",  CMD_READ },
    { "systemctl", "is-active", CMD_READ },
    { "systemctl", "is-enabled", CMD_READ },
    { "systemctl", "list-units", CMD_READ },
    /* docker subcommands */
    { "docker", "run",    CMD_WRITE },
    { "docker", "build",  CMD_WRITE },
    { "docker", "exec",   CMD_WRITE },
    { "docker", "rm",     CMD_CRITICAL },
    { "docker", "system", CMD_CRITICAL },
    { "docker", "ps",     CMD_READ },
    { "docker", "images", CMD_READ },
    { "docker", "logs",   CMD_READ },
    { "docker", "inspect", CMD_READ },
    /* kubectl subcommands */
    { "kubectl", "delete", CMD_CRITICAL },
    { "kubectl", "apply",  CMD_WRITE },
    { "kubectl", "create", CMD_WRITE },
    { "kubectl", "edit",   CMD_WRITE },
    { "kubectl", "patch",  CMD_WRITE },
    { "kubectl", "scale",  CMD_WRITE },
    { "kubectl", "get",    CMD_READ },
    { "kubectl", "describe", CMD_READ },
    { "kubectl", "logs",   CMD_READ },
    /* iptables */
    { "iptables", "-F", CMD_CRITICAL },
    { "iptables", "-P", CMD_CRITICAL },
    { "iptables", "-A", CMD_WRITE },
    { "iptables", "-I", CMD_WRITE },
    { "iptables", "-D", CMD_WRITE },
    { "iptables", "-L", CMD_READ },
    { "iptables", "-S", CMD_READ },
    /* ip subcommands */
    { "ip", "addr",  CMD_READ },
    { "ip", "route", CMD_READ },
    { "ip", "link",  CMD_READ },
    /* git subcommands */
    { "git", "push",   CMD_WRITE },
    { "git", "reset",  CMD_WRITE },
    { "git", "rebase", CMD_WRITE },
    { "git", "merge",  CMD_WRITE },
    { "git", "status", CMD_READ },
    { "git", "log",    CMD_READ },
    { "git", "diff",   CMD_READ },
    { "git", "show",   CMD_READ },
    { "git", "branch", CMD_READ },
    /* crontab: classified by crontab_class() ahead of this table */
    /* sed */
    { "sed", "-i", CMD_WRITE },
    /* curl/wget with output */
    { "curl", "-o", CMD_WRITE },
    { "curl", "-O", CMD_WRITE },
    { "wget", "-O", CMD_WRITE },

    /* --- spec 3.1/3.2 additions below --- */

    /* systemctl: outage-class subcommands (F6) */
    { "systemctl", "poweroff",     CMD_CRITICAL },
    { "systemctl", "reboot",       CMD_CRITICAL },
    { "systemctl", "halt",         CMD_CRITICAL },
    { "systemctl", "isolate",      CMD_CRITICAL },
    { "systemctl", "kill",         CMD_CRITICAL },
    { "systemctl", "set-default",  CMD_CRITICAL },
    { "systemctl", "daemon-reload", CMD_WRITE },
    /* initctl (upstart) stop */
    { "initctl", "stop", CMD_CRITICAL },
    /* modprobe -r: kernel module removal */
    { "modprobe", "-r", CMD_CRITICAL },
    /* nft: wholesale ruleset changes beyond the existing "flush" check */
    { "nft", "delete", CMD_CRITICAL },
    { "nft", "-f",     CMD_CRITICAL },
    /* firewall-cmd: wholesale firewall change */
    { "firewall-cmd", "--list-all",        CMD_READ },
    { "firewall-cmd", "--list-all-zones",  CMD_READ },
    { "firewall-cmd", "--state",           CMD_READ },
    { "firewall-cmd", "--panic-on",        CMD_CRITICAL },
    { "firewall-cmd", "--complete-reload", CMD_CRITICAL },
    /* passwd / usermod: account lock-out */
    { "passwd", "-d", CMD_CRITICAL },
    { "passwd", "-l", CMD_CRITICAL },
    { "usermod", "-L", CMD_CRITICAL },
    /* package manager removal subcommands (F5) */
    { "apt",     "remove",     CMD_CRITICAL },
    { "apt",     "purge",      CMD_CRITICAL },
    { "apt",     "autoremove", CMD_CRITICAL },
    { "apt-get", "remove",       CMD_CRITICAL },
    { "apt-get", "purge",        CMD_CRITICAL },
    { "apt-get", "autoremove",   CMD_CRITICAL },
    { "apt-get", "dist-upgrade", CMD_CRITICAL },
    { "dnf", "remove",       CMD_CRITICAL },
    { "dnf", "erase",        CMD_CRITICAL },
    { "dnf", "autoremove",   CMD_CRITICAL },
    { "dnf", "distro-sync",  CMD_CRITICAL },
    { "yum", "remove",     CMD_CRITICAL },
    { "yum", "erase",      CMD_CRITICAL },
    { "yum", "autoremove", CMD_CRITICAL },
    { "zypper", "rm",  CMD_CRITICAL },
    { "zypper", "dup", CMD_CRITICAL },
    { "pacman", "-R",    CMD_CRITICAL },
    { "pacman", "-Rns",  CMD_CRITICAL },
    { "pacman", "-Syu",  CMD_CRITICAL },
    { "apk", "del", CMD_CRITICAL },
    { "rpm", "-e",  CMD_CRITICAL },
    { "dpkg", "-r",      CMD_CRITICAL },
    { "dpkg", "--purge", CMD_CRITICAL },
    { "dpkg", "-P",      CMD_CRITICAL },
    { "snap", "remove", CMD_CRITICAL },
    { "flatpak", "uninstall", CMD_CRITICAL },
    { "emerge", "--unmerge", CMD_CRITICAL },
    { "emerge", "-C",         CMD_CRITICAL },
    { "pip",  "uninstall", CMD_CRITICAL },
    { "pip3", "uninstall", CMD_CRITICAL },
    /* docker: outage-class subcommands (F10) beyond existing rm/system */
    { "docker", "stop",    CMD_CRITICAL },
    { "docker", "kill",    CMD_CRITICAL },
    { "docker", "rmi",     CMD_CRITICAL },
    { "docker", "prune",   CMD_CRITICAL },
    { "docker", "start",   CMD_WRITE },
    { "docker", "restart", CMD_WRITE },
    { "docker", "pull",    CMD_WRITE },
    { "docker", "tag",     CMD_WRITE },
    { "docker", "commit",  CMD_WRITE },
    /* podman: mirrors docker */
    { "podman", "stop",    CMD_CRITICAL },
    { "podman", "kill",    CMD_CRITICAL },
    { "podman", "rmi",     CMD_CRITICAL },
    { "podman", "prune",   CMD_CRITICAL },
    { "podman", "rm",      CMD_CRITICAL },
    { "podman", "run",     CMD_WRITE },
    { "podman", "build",   CMD_WRITE },
    { "podman", "exec",    CMD_WRITE },
    { "podman", "start",   CMD_WRITE },
    { "podman", "restart", CMD_WRITE },
    { "podman", "pull",    CMD_WRITE },
    { "podman", "tag",     CMD_WRITE },
    { "podman", "commit",  CMD_WRITE },
    /* kubectl: eviction/rollback (F10) beyond existing delete/apply/... */
    { "kubectl", "drain",     CMD_CRITICAL },
    { "kubectl", "cordon",    CMD_CRITICAL },
    { "kubectl", "annotate",  CMD_WRITE },
    { "kubectl", "label",     CMD_WRITE },
    { "kubectl", "uncordon",  CMD_WRITE },
    /* helm */
    { "helm", "uninstall", CMD_CRITICAL },
    { "helm", "rollback",  CMD_CRITICAL },
    { "helm", "install",   CMD_WRITE },
    { "helm", "upgrade",   CMD_WRITE },
    /* terraform */
    { "helm", "list",    CMD_READ },
    { "helm", "status",  CMD_READ },
    { "helm", "get",     CMD_READ },
    { "helm", "history", CMD_READ },
    { "terraform", "destroy", CMD_CRITICAL },
    { "terraform", "apply",   CMD_WRITE },
    { "terraform", "init",    CMD_WRITE },
    { "terraform", "plan",     CMD_READ },
    { "terraform", "show",     CMD_READ },
    { "terraform", "output",   CMD_READ },
    { "terraform", "validate", CMD_READ },
    /* netplan */
    { "netplan", "apply", CMD_CRITICAL },
    /* wg (WireGuard) */
    { "wg", "set", CMD_WRITE },
    /* dmesg -C: clears the kernel ring buffer */
    { "dmesg", "-C", CMD_WRITE },
    /* hostnamectl / date: single named-subcommand forms */
    { "hostnamectl", "set-hostname", CMD_WRITE },
    { "date", "-s", CMD_WRITE },
    /* sysctl -w: writes a live kernel parameter */
    { "sysctl", "-w", CMD_WRITE },

    /* --- spec 3.3 additions (narrow: only the package-manager query
     * subcommands and "ufw status" that section 17's corner cases
     * require -- see the report for what was deliberately left out) --- */
    { "apt", "list", CMD_READ },
    { "apt", "show", CMD_READ },
    { "apt", "search", CMD_READ },
    { "apt", "policy", CMD_READ },
    { "dnf", "list", CMD_READ },
    { "dnf", "info", CMD_READ },
    { "dnf", "search", CMD_READ },
    { "dnf", "repolist", CMD_READ },
    { "yum", "list", CMD_READ },
    { "yum", "info", CMD_READ },
    { "rpm", "-qa", CMD_READ },
    { "rpm", "-qi", CMD_READ },
    { "rpm", "-ql", CMD_READ },
    { "dpkg", "-l", CMD_READ },
    { "dpkg", "-L", CMD_READ },
    { "dpkg", "-S", CMD_READ },
    { "pacman", "-Q",  CMD_READ },
    { "pacman", "-Qs", CMD_READ },
    { "pacman", "-Qi", CMD_READ },
    { "zypper", "se", CMD_READ },
    { "zypper", "search", CMD_READ },
    { "zypper", "info", CMD_READ },
    { "zypper", "repos", CMD_READ },
    { "zypper", "if", CMD_READ },
    { "zypper", "lr", CMD_READ },
    { "apk", "info", CMD_READ },
    { "snap", "list", CMD_READ },
    { "flatpak", "list", CMD_READ },
    { "pip",  "list",   CMD_READ },
    { "pip",  "show",   CMD_READ },
    { "pip",  "freeze", CMD_READ },
    { "pip3", "list",   CMD_READ },
    { "pip3", "show",   CMD_READ },
    { "pip3", "freeze", CMD_READ },
    { "npm", "ls",   CMD_READ },
    { "npm", "view", CMD_READ },

    /* --- further spec 3.3 additions: multi-token allow-list entries that
     * don't fit the single-token linux_read_cmds[] table (added while
     * wiring up the C2 allow-list fallthrough -- see the report for what
     * was deliberately left off) --- */
    { "systemctl", "cat",          CMD_READ },
    { "systemctl", "show",         CMD_READ },
    { "systemctl", "list-timers",  CMD_READ },
    { "nft",       "list",         CMD_READ },
    { "ip",        "neigh",        CMD_READ },
    { "route",     "-n",           CMD_READ },
    { "docker",    "stats",        CMD_READ },
    { "docker",    "top",          CMD_READ },
    { "kubectl",   "top",          CMD_READ },
    { "kubectl",   "explain",      CMD_READ },
    { "kubectl",   "api-resources", CMD_READ },
    { "kubectl",   "version",      CMD_READ },

    { NULL, NULL, CMD_READ }
};

/* ip subcommand + action rules (3-token sensitivity) */
typedef struct {
    const char *cmd;
    const char *sub1;
    const char *sub2;
    CmdSafetyLevel level;
} ThreeTokenRule;

static const ThreeTokenRule linux_3token_rules[] = {
    { "ip", "link",  "set",   CMD_CRITICAL },
    { "ip", "route", "del",   CMD_CRITICAL },
    { "ip", "route", "flush", CMD_CRITICAL },
    { "ip", "addr",  "add",   CMD_WRITE },
    { "ip", "addr",  "del",   CMD_WRITE },
    { "ip", "route", "add",   CMD_WRITE },
    /* spec 3.1/3.2 additions */
    { "ip", "netns", "delete", CMD_CRITICAL },
    { "ip", "netns", "add",    CMD_WRITE },
    { "tc", "qdisc", "del", CMD_CRITICAL },
    { "btrfs", "subvolume", "delete", CMD_CRITICAL },
    { "docker", "volume",  "rm", CMD_CRITICAL },
    { "docker", "network", "rm", CMD_CRITICAL },
    { "docker", "compose", "down", CMD_CRITICAL },
    { "docker", "compose", "up",   CMD_WRITE },
    { "podman", "volume",  "rm", CMD_CRITICAL },
    { "podman", "network", "rm", CMD_CRITICAL },
    { "kubectl", "rollout",  "undo",    CMD_CRITICAL },
    { "kubectl", "replace",  "--force", CMD_CRITICAL },
    { "helm", "repo", "add", CMD_WRITE },
    { "terraform", "apply", "-auto-approve", CMD_CRITICAL },
    { "npm", "uninstall", "-g", CMD_CRITICAL },
    { "nmcli", "con",    "down",       CMD_CRITICAL },
    { "nmcli", "con",    "delete",     CMD_CRITICAL },
    { "nmcli", "device",  "disconnect", CMD_CRITICAL },
    { "nmcli", "con",    "up",     CMD_WRITE },
    { "nmcli", "con",    "modify", CMD_WRITE },
    { NULL, NULL, NULL, CMD_READ }
};

/* kill with -9 flag is critical, plain kill is write */
static const char *kill_critical_flags[] = { "-9", "-KILL", "-SIGKILL", NULL };

/* ----- C2 fix / spec 3.3: Linux SAFE allow-list -----
 * classify_linux_segment() no longer treats "no rule matched" as SAFE --
 * that was audit finding C2, where an unrecognised command classified SAFE
 * and auto-approved at the lowest auto-approve level. The table below is
 * coverage-spec section 3.3 lifted into an explicit allow-list, consulted
 * last -- after every write/critical rule above has had its chance to claim
 * the command, so "tar" (write list) and "find ... -delete" (critical,
 * scanned above) are unaffected by anything in it.
 *
 * Left out of this table, and handled separately, because they are safe
 * only in a bare/no-argument form and a blanket listing would wrongly wave
 * through their write forms too: "mount" (existing bare-check further
 * down, WRITE with any argument), "date" and "dmesg" (bare-check added
 * below; "date -s" / "dmesg -C" are already WRITE via linux_subcmd_rules),
 * "hostname" (bare-check added below).
 *
 * "reset" names no command in coverage spec 3.3, but is included here
 * because a bare "reset" really is the harmless terminfo terminal reset --
 * see test_cmd_classify_unknown_overlay_reset_forms, which relies on
 * classify_linux_segment("reset", ...) staying SAFE when the
 * CMD_PLATFORM_UNKNOWN overlay delegates a bare "reset" to it. */
static const char *linux_read_cmds[] = {
    "ls", "dir", "cat", "tac", "less", "more", "head", "tail",
    "grep", "egrep", "fgrep", "rg", "wc", "sort", "uniq", "cut", "tr",
    "column", "diff", "cmp", "md5sum", "sha1sum", "sha256sum",
    "file", "stat", "readlink", "realpath", "basename", "dirname", "tree",
    "pwd", "echo", "printf", "true", "false", "cal", "uptime",
    "w", "who", "whoami", "id", "groups", "uname",
    "lsb_release", "arch", "nproc",
    "free", "vmstat", "iostat", "mpstat", "sar", "pidstat",
    "ps", "pstree", "top", "htop",
    "df", "du", "lsblk", "blkid", "findmnt",
    "lsof", "lspci", "lsusb", "lscpu", "lsmod", "dmidecode", "sensors",
    "getenforce", "sestatus",
    "env", "printenv", "locale", "which", "whereis", "type", "man", "history",
    "netstat", "ss", "arp",
    "ping", "ping6", "traceroute", "tracepath", "mtr",
    "dig", "host", "nslookup", "whois",
    "last", "lastlog",
    "iptables-save",
    "reset",
    NULL
};

/* ----- Token extraction helpers ----- */

/* Defined after the quoting model below: splits one shell word, quote-aware,
 * skipping redirections. */
static int next_token(const char **p, const char **start, size_t *len);
static int next_shell_word(const char **pp, const char *end,
                           char *out, size_t out_size, int *truncated,
                           const char **raw_start, const char **raw_end);

static int ci_lower(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

static int ci_memcmp(const char *a, const char *b, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        int ca = ci_lower((unsigned char)a[i]);
        int cb = ci_lower((unsigned char)b[i]);
        if (ca != cb) return ca - cb;
    }
    return 0;
}

/* Strips a leading path off a token -- POSIX '/' or Windows '\',
 * whichever appears last, so "/usr/bin/sh" and "C:\Windows\System32\
 * cmd.exe" both resolve to their final component -- and a trailing
 * ".exe", matched case-insensitively so "cmd.exe" and "CMD.EXE" both
 * become "cmd". This lets a Windows interpreter invoked by its full path
 * be recognised as a pipe target the same way as its bare name. */
static const char *strip_path(const char *tok, size_t len, size_t *out_len)
{
    const char *base = tok;
    for (size_t i = 0; i < len; i++) {
        if (tok[i] == '/' || tok[i] == '\\') base = tok + i + 1;
    }
    size_t blen = (size_t)((tok + len) - base);
    if (blen >= 4 && ci_memcmp(base + blen - 4, ".exe", 4) == 0)
        blen -= 4;
    *out_len = blen;
    return base;
}

static int tok_eq(const char *tok, size_t tlen, const char *lit)
{
    size_t llen = strlen(lit);
    if (tlen != llen) return 0;
    return memcmp(tok, lit, tlen) == 0;
}

static int tok_prefix(const char *tok, size_t tlen, const char *prefix)
{
    size_t plen = strlen(prefix);
    if (tlen < plen) return 0;
    return memcmp(tok, prefix, plen) == 0;
}

static int tok_eq_ci(const char *tok, size_t tlen, const char *lit)
{
    size_t llen = strlen(lit);
    if (tlen != llen) return 0;
    return ci_memcmp(tok, lit, tlen) == 0;
}

static int tok_prefix_ci(const char *tok, size_t tlen, const char *prefix)
{
    size_t plen = strlen(prefix);
    if (tlen < plen) return 0;
    return ci_memcmp(tok, prefix, plen) == 0;
}

static int tok_in_list(const char *tok, size_t tlen, const char *const *list)
{
    for (int i = 0; list[i]; i++) {
        if (tok_eq(tok, tlen, list[i])) return 1;
    }
    return 0;
}

static int tok_has_prefix(const char *tok, size_t tlen, const char *const *list)
{
    for (int i = 0; list[i]; i++) {
        if (tok_prefix(tok, tlen, list[i])) return 1;
    }
    return 0;
}

/* ----- M2: device-filesystem token helper -----
 * Matches, case-insensitively, a token that starts with one of the
 * network-device filesystem prefixes below. Used by the "delete",
 * "format", "erase", "squeeze" and "copy" rules across the Cisco/Aruba/HP
 * classifiers to scan every remaining token, not just token 2 (spec M2,
 * fixes F3: "delete /force /recursive flash:x" has "/force" as token 2). */
static const char *device_fs_prefixes[] = {
    "flash:", "bootflash:", "disk0:", "disk1:", "slot0:", "slot1:",
    "nvram:", "harddisk:", "usb0:", "usb1:", "system:", "cf:", "unix:",
    "sup-bootflash:", "volatile:", "logflash:",
    NULL
};

static int is_device_fs_token(const char *tok, size_t len)
{
    for (int i = 0; device_fs_prefixes[i]; i++) {
        if (tok_prefix_ci(tok, len, device_fs_prefixes[i])) return 1;
    }
    return 0;
}

/* Scan every remaining token in a segment for a device-filesystem token. */
static int seg_has_device_fs_token(const char *p)
{
    const char *ts;
    size_t tl;
    while (next_token(&p, &ts, &tl)) {
        if (is_device_fs_token(ts, tl)) return 1;
    }
    return 0;
}

/* ----- M4: verb-anywhere token scan -----
 * Case-insensitive search for an exact-match token anywhere in a segment.
 * MikroTik RouterOS puts its verb last ("/ip firewall filter remove
 * numbers=0"), so its classifier scans every token rather than only the
 * first (spec M4). */
static int seg_has_token_ci(const char *seg, size_t len, const char *lit)
{
    const char *p = seg;
    const char *end = seg + len;
    const char *ts;
    size_t tl;
    while (p < end && next_token(&p, &ts, &tl)) {
        if (tok_eq_ci(ts, tl, lit)) return 1;
    }
    return 0;
}

/* ----- Quoting model -----
 * A proposed command may reach a POSIX shell or PowerShell, and the two
 * disagree about escapes: a POSIX shell escapes the next character with a
 * backslash (outside single quotes), PowerShell escapes it with a backtick
 * and treats a backslash as an ordinary character. Inside single quotes
 * neither shell escapes anything; only the closing quote ends the span.
 *
 * A metacharacter (| ; & < >) is "active" when it is outside quotes and not
 * escaped. The segment splitter and the redirect scan read the command under
 * both interpretations. Where the two disagree about which characters are
 * active, or where a quote or escape is left open at the end, the command is
 * ambiguous: classify_core() then takes the worse of the two readings and
 * never reports it better than CMD_UNKNOWN. */
typedef enum { QMODE_POSIX = 0, QMODE_PWSH = 1 } QuoteMode;

/* The quoting reading every word-level scan (next_token, next_shell_word)
 * uses. classify_pass() sets it for the duration of one pass, so the
 * per-command flag checks split words exactly the way that pass's segment
 * splitter did. Thread-local: classification may run on more than one
 * thread. */
static _Thread_local QuoteMode tok_mode = QMODE_POSIX;

/* Recursion depth of classify_core() through command substitutions and the
 * command-line wrappers (sh -c, eval, watch, xargs). */
static _Thread_local int subst_depth = 0;

/* Set while the inner text of a command substitution is classified: that
 * text is part of the outer segment, whose path and variable scan has
 * already read it, so only the context-dependent UNC scan runs again. */
static _Thread_local int sens_in_subst = 0;

/* The classes of the inner command lines a wrapper ran for the segment being
 * classified (sh -c BODY, eval, watch, xargs). classify_pass() clears it
 * before each segment and ORs it into the segment's mask afterwards, so an
 * inner command's whole mask survives the recursion, not only its level. */
static _Thread_local unsigned seg_inner_mask = 0;

typedef struct {
    QuoteMode mode;
    int in_sq;
    int in_dq;
    int dangling;   /* an escape character was the last thing in the input */
} QuoteScan;

/* PowerShell also accepts the typographic quotes as string delimiters:
 * U+2018..U+201B as single quotes and U+201C..U+201E as double quotes
 * (UTF-8 E2 80 98..9E). Returns 1 for a single, 2 for a double, else 0. */
static int pwsh_typo_quote(const char *p, const char *end)
{
    if (end - p >= 3 && (unsigned char)p[0] == 0xE2 && (unsigned char)p[1] == 0x80) {
        unsigned char c = (unsigned char)p[2];
        if (c >= 0x98 && c <= 0x9B) return 1;
        if (c >= 0x9C && c <= 0x9E) return 2;
    }
    return 0;
}

static int has_typo_quote(const char *s)
{
    const char *end = s + strlen(s);
    for (const char *p = s; p < end; p++)
        if (pwsh_typo_quote(p, end)) return 1;
    return 0;
}

static void quote_scan_init(QuoteScan *qs, QuoteMode mode)
{
    qs->mode = mode;
    qs->in_sq = 0;
    qs->in_dq = 0;
    qs->dangling = 0;
}

static int quote_scan_balanced(const QuoteScan *qs)
{
    return !qs->in_sq && !qs->in_dq && !qs->dangling;
}

/* Consume the character at *pp (and the character it escapes, if it is an
 * escape). Returns 1 when that character is active -- unquoted and not
 * escaped -- else 0. Always advances *pp by one or two, never past end. */
static int quote_step(QuoteScan *qs, const char **pp, const char *end)
{
    const char *p = *pp;
    char c = *p;
    char esc = (qs->mode == QMODE_POSIX) ? '\\' : '`';

    *pp = p + 1;
    if (qs->mode == QMODE_PWSH) {
        int tq = pwsh_typo_quote(p, end);
        if (tq) {
            *pp = p + 3;
            if (qs->in_sq) { if (tq == 1) qs->in_sq = 0; return 0; }
            if (qs->in_dq) { if (tq == 2) qs->in_dq = 0; return 0; }
            if (tq == 1) qs->in_sq = 1; else qs->in_dq = 1;
            return 0;
        }
    }
    if (qs->in_sq) {
        if (c == '\'') qs->in_sq = 0;
        return 0;
    }
    if (c == esc) {
        if (p + 1 < end) *pp = p + 2;
        else qs->dangling = 1;
        return 0;
    }
    if (qs->in_dq) {
        if (c == '"') qs->in_dq = 0;
        return 0;
    }
    if (c == '\'') { qs->in_sq = 1; return 0; }
    if (c == '"')  { qs->in_dq = 1; return 0; }
    return 1;
}

static int is_shell_meta(char c)
{
    return c == '|' || c == ';' || c == '&' || c == '<' || c == '>';
}

/* Next active metacharacter (and, with blanks set, word-splitting blank) at
 * or after *pp, or NULL at end of input. */
static const char *next_active_sep(QuoteScan *qs, const char **pp, const char *end,
                                   int blanks)
{
    while (*pp < end) {
        const char *here = *pp;
        if (quote_step(qs, pp, end) &&
            (is_shell_meta(*here) || (blanks && (*here == ' ' || *here == '\t'))))
            return here;
    }
    return NULL;
}

/* 1 when the POSIX and PowerShell readings of the command activate exactly
 * the same metacharacters (and, with blanks set, split words at the same
 * blanks), and both close every quote and escape. Blanks matter because the
 * per-command flag checks work word by word: "a\ -o F" is one word to a
 * POSIX shell and two to PowerShell. */
static int quoting_agrees(const char *command, int blanks)
{
    const char *end = command + strlen(command);
    QuoteScan a, b;
    const char *pa = command, *pb = command;
    quote_scan_init(&a, QMODE_POSIX);
    quote_scan_init(&b, QMODE_PWSH);
    for (;;) {
        const char *ma = next_active_sep(&a, &pa, end, blanks);
        const char *mb = next_active_sep(&b, &pb, end, blanks);
        if (ma != mb) return 0;
        if (!ma) break;
    }
    return quote_scan_balanced(&a) && quote_scan_balanced(&b);
}

/* ----- Word splitting -----
 * next_token() returns the next shell word of a segment as a raw span (the
 * quotes are still in it), reading quotes and escapes with tok_mode: a ';',
 * '|', '&', '<' or '>' inside quotes or escaped is part of the word, so a
 * flag after a quoted separator is still seen. It stops, returning 0, at an
 * active '|', ';' or '&' (the end of the segment). A redirection -- an
 * optional fd number, the operator (<, >, >>, >|, <>, <<, <<<, >&, <&, &>,
 * &>>) and its target word -- is skipped as a whole: it is not an argument
 * of the command, and scan_redirects() judges it separately. */

/* If p starts a redirection operator, returns the first character after the
 * operator; else NULL. */
static const char *redirect_op_end(const char *p, const char *end)
{
    const char *r = p;
    if (r + 1 < end && *r == '&' && r[1] == '>') {
        r += 2;
        if (r < end && *r == '>') r++;
        return r;
    }
    while (r < end && *r >= '0' && *r <= '9') r++;
    if (r >= end || (*r != '<' && *r != '>')) return NULL;
    if (*r == '>') {
        r++;
        if (r < end && (*r == '>' || *r == '&' || *r == '|')) r++;
    } else {
        r++;
        if (r < end && *r == '<') {
            r++;
            if (r < end && (*r == '<' || *r == '-')) r++;
        } else if (r < end && (*r == '&' || *r == '>')) {
            r++;
        }
    }
    return r;
}

/* End of the word starting at p (quote-aware, tok_mode). */
static const char *word_end(const char *p, const char *end)
{
    QuoteScan qs;
    quote_scan_init(&qs, tok_mode);
    while (p < end) {
        const char *here = p;
        char c = *here;
        if (quote_step(&qs, &p, end) &&
            (c == ' ' || c == '\t' || is_shell_meta(c)))
            return here;
    }
    return end;
}

static int next_token(const char **p, const char **start, size_t *len)
{
    const char *end = *p + strlen(*p);
    const char *q = *p;
    for (;;) {
        while (q < end && (*q == ' ' || *q == '\t')) q++;
        if (q >= end) { *p = q; return 0; }
        const char *r = redirect_op_end(q, end);
        if (r) {
            while (r < end && (*r == ' ' || *r == '\t')) r++;
            q = (r < end && !is_shell_meta(*r)) ? word_end(r, end) : r;
            continue;
        }
        if (*q == '|' || *q == ';' || *q == '&') { *p = q; return 0; }
        break;
    }
    *start = q;
    q = word_end(q, end);
    *p = q;
    *len = (size_t)(q - *start);
    return *len > 0;
}

/* 1 when a word's raw text hides a leading '-' behind a quote or an escape
 * ("'-o'", "\-o", "\"--output\""): a flag the per-command checks would
 * otherwise mistake for an operand. */
static int tok_is_obscured_flag(const char *tok, size_t len)
{
    size_t i = 0;
    int quoted = 0;
    while (i < len) {
        char c = tok[i];
        if (c == '\'' || c == '"') { quoted = 1; i++; continue; }
        if (c == '\\' || c == '`') { quoted = 1; i++; break; }
        if ((unsigned char)c == 0xE2 && pwsh_typo_quote(tok + i, tok + len)) {
            quoted = 1; i += 3; continue;
        }
        break;
    }
    return quoted && i < len && tok[i] == '-';
}

/* ----- Active shell expansion detection -----
 * Some allow-listed READ commands are safe only while every argument is
 * literal: an unquoted (or double-quoted, where it still expands) shell
 * expansion can produce a flag or path the per-command checks never see, so
 * a word containing one makes the segment at least UNKNOWN. Checked on the
 * word's raw span, quotes and escapes still in it -- callers that already
 * unquote a word (find, sed) must check the raw span before they do. */

static const char *const expansion_exempt_vars[] = {
    "HOME", "PWD", "USER", "LOGNAME", "HOSTNAME", NULL
};

static int is_exempt_var_name(const char *name, size_t len)
{
    return tok_in_list(name, len, expansion_exempt_vars);
}

/* Length of the shell identifier (letter/underscore then alnum/underscore)
 * starting at p, up to end; 0 when p does not start one. */
static size_t var_name_len(const char *p, const char *end)
{
    if (p >= end || !(isalpha((unsigned char)*p) || *p == '_')) return 0;
    size_t n = 1;
    while (p + n < end && (isalnum((unsigned char)p[n]) || p[n] == '_')) n++;
    return n;
}

/* 1 when tok[0..len) contains a shell expansion active under the word's own
 * quoting: brace expansion ("{a,b}" / "{1..3}") and $'...'/$"..." only when
 * fully unquoted (bash never expands either inside single or double
 * quotes); $@ $* $# $? $- $$ $! $0-$9, ${...} and $NAME whenever not inside
 * single quotes (double quotes do not block a variable expansion). A
 * leading '~' is never treated as an expansion here -- tilde expansion is
 * exempt. HOME/PWD/USER/LOGNAME/HOSTNAME are exempt too, bare or spelled
 * "${NAME}". */
static int tok_has_active_expansion(const char *tok, size_t len)
{
    int in_sq = 0, in_dq = 0;
    for (size_t i = 0; i < len; i++) {
        char c = tok[i];
        if (in_sq) {
            if (c == '\'') in_sq = 0;
            continue;
        }
        if (c == '\\') { if (i + 1 < len) i++; continue; }
        if (c == '\'') { in_sq = 1; continue; }
        if (c == '"') { in_dq = !in_dq; continue; }
        if (c == '{' && !in_dq) {
            size_t j = i + 1;
            int has_comma = 0, has_range = 0;
            while (j < len && tok[j] != '}') {
                if (tok[j] == ',') has_comma = 1;
                if (tok[j] == '.' && j + 1 < len && tok[j + 1] == '.') has_range = 1;
                j++;
            }
            if (j < len && (has_comma || has_range)) return 1;
            continue;
        }
        if (c != '$') continue;
        size_t j = i + 1;
        if (j >= len) continue;
        if (!in_dq && (tok[j] == '\'' || tok[j] == '"')) return 1;   /* $'...' $"..." */
        if (strchr("@*#?$!-", tok[j])) return 1;
        if (tok[j] >= '0' && tok[j] <= '9') return 1;
        if (tok[j] == '{') {
            size_t k = j + 1;
            size_t nlen = var_name_len(tok + k, tok + len);
            if (nlen > 0 && k + nlen < len && tok[k + nlen] == '}' &&
                is_exempt_var_name(tok + k, nlen)) {
                i = k + nlen;      /* skip past the exempt "${NAME}" */
                continue;
            }
            return 1;
        }
        {
            size_t nlen = var_name_len(tok + j, tok + len);
            if (nlen > 0) {
                if (is_exempt_var_name(tok + j, nlen)) { i = j + nlen - 1; continue; }
                return 1;
            }
        }
    }
    return 0;
}

/* ----- Command substitution -----
 * "$(" (POSIX and PowerShell), a POSIX backtick, "<(" / ">(", and -- on an
 * unresolved platform, where the command may reach PowerShell -- any
 * unquoted "(" (PowerShell's "(...)" and "@(...)" run the command inside
 * them as part of an argument). What such a segment runs is not visible to
 * the per-segment rules, so it is never READ; the inner command is also
 * classified in full (up to a small nesting depth) and the segment gets its
 * level if that is worse. */

static CmdSafetyLevel classify_core(const char *command, CmdPlatform platform,
                                    char *reason_buf, size_t reason_buf_size,
                                    unsigned *mask_out);

/* Classifies the text between open (just after the opening '(' or '`') and
 * its matching close, read with mode. *resume is set just past the close
 * (or to end), so the caller's scan does not revisit the inner text. */
static CmdSafetyLevel inner_level(const char *open, const char *end, QuoteMode mode,
                                  int backtick, CmdPlatform platform,
                                  const char **resume,
                                  unsigned *mask_out, char *reason, size_t reason_cap)
{
    char buf[1024];
    const char *p = open;
    const char *close = end;
    *resume = end;
    if (backtick) {
        while (p < end) {
            if (*p == '\\' && p + 1 < end) { p += 2; continue; }
            if (*p == '`') { close = p; break; }
            p++;
        }
    } else {
        QuoteScan qs;
        int depth = 1;
        quote_scan_init(&qs, mode);
        while (p < end) {
            const char *here = p;
            if (!quote_step(&qs, &p, end)) continue;
            if (*here == '(') depth++;
            else if (*here == ')' && --depth == 0) { close = here; break; }
        }
    }
    if (close < end) *resume = close + 1;
    size_t n = (size_t)(close - open);
    if (reason && reason_cap > 0) reason[0] = '\0';
    *mask_out = 0;
    if (n == 0 || n >= sizeof buf || subst_depth >= 4) {
        *mask_out = CMD_MASK_OF(CMD_UNKNOWN);
        return CMD_UNKNOWN;
    }
    memcpy(buf, open, n);
    buf[n] = '\0';
    QuoteMode saved = tok_mode;
    unsigned saved_inner = seg_inner_mask;
    unsigned inner_mask = 0;
    int saved_in_subst = sens_in_subst;
    subst_depth++;
    sens_in_subst = 1;
    CmdSafetyLevel lvl = classify_core(buf, platform, reason, reason_cap, &inner_mask);
    sens_in_subst = saved_in_subst;
    subst_depth--;
    tok_mode = saved;
    seg_inner_mask = saved_inner;
    *mask_out = inner_mask;
    return lvl < CMD_UNKNOWN ? CMD_UNKNOWN : lvl;
}

/* One substitution found by seg_substitution_level_mode(): classifies its
 * inner command (advancing *resume past it) and folds the level, the mask
 * and, when it is the worst so far, the reason into the caller's totals. */
static void subst_fold(const char *open, const char *end, QuoteMode mode, int backtick,
                       CmdPlatform platform, const char **resume,
                       CmdSafetyLevel *worst, unsigned *mask_out,
                       char *reason, size_t reason_cap)
{
    char inner_reason[256];
    unsigned inner_mask = 0;
    CmdSafetyLevel l = inner_level(open, end, mode, backtick, platform, resume,
                                   &inner_mask, inner_reason, sizeof inner_reason);
    *mask_out |= inner_mask;
    if (l > *worst) {
        *worst = l;
        if (reason && reason_cap > 0) snprintf(reason, reason_cap, "%s", inner_reason);
    }
}

/* CMD_READ when the segment has no substitution under mode, else at least
 * CMD_UNKNOWN (the inner command's level when that is worse). *mask_out
 * collects the mask of every inner command; reason receives the reason of
 * the worst one (empty when the inner command gave none). */
static CmdSafetyLevel seg_substitution_level_mode(const char *seg, size_t seg_len,
                                                  QuoteMode mode, CmdPlatform platform,
                                                  unsigned *mask_out,
                                                  char *reason, size_t reason_cap)
{
    const char *end = seg + seg_len;
    const char *p = seg;
    int in_sq = 0, in_dq = 0;
    char esc = (mode == QMODE_POSIX) ? '\\' : '`';
    CmdSafetyLevel worst = CMD_READ;
    *mask_out = 0;
    if (reason && reason_cap > 0) reason[0] = '\0';
    while (p < end) {
        char c = *p;
        if (mode == QMODE_PWSH) {
            int tq = pwsh_typo_quote(p, end);
            if (tq) {
                if (in_sq) { if (tq == 1) in_sq = 0; }
                else if (in_dq) { if (tq == 2) in_dq = 0; }
                else if (tq == 1) in_sq = 1;
                else in_dq = 1;
                p += 3;
                continue;
            }
        }
        if (in_sq) {
            if (c == '\'') in_sq = 0;
            p++;
            continue;
        }
        if (c == esc) { p += (p + 1 < end) ? 2 : 1; continue; }
        if (c == '\'' && !in_dq) { in_sq = 1; p++; continue; }
        if (c == '"') { in_dq = !in_dq; p++; continue; }
        if (c == '`') { /* POSIX command substitution */
            subst_fold(p + 1, end, mode, 1, platform, &p, &worst, mask_out,
                       reason, reason_cap);
            continue;
        }
        if ((c == '$' || c == '<' || c == '>') && p + 1 < end && p[1] == '(') {
            subst_fold(p + 2, end, mode, 0, platform, &p, &worst, mask_out,
                       reason, reason_cap);
            continue;
        }
        if (c == '(' && !in_dq && mode == QMODE_PWSH &&
            platform == CMD_PLATFORM_UNKNOWN) {
            subst_fold(p + 1, end, mode, 0, platform, &p, &worst, mask_out,
                       reason, reason_cap);
            continue;
        }
        p++;
    }
    return worst;
}

static CmdSafetyLevel seg_substitution_level(const char *seg, size_t seg_len,
                                             CmdPlatform platform,
                                             unsigned *mask_out,
                                             char *reason, size_t reason_cap)
{
    char reason_b[256];
    unsigned mask_a = 0, mask_b = 0;
    CmdSafetyLevel a = seg_substitution_level_mode(seg, seg_len, QMODE_POSIX, platform,
                                                   &mask_a, reason, reason_cap);
    CmdSafetyLevel b = seg_substitution_level_mode(seg, seg_len, QMODE_PWSH, platform,
                                                   &mask_b, reason_b, sizeof reason_b);
    *mask_out = mask_a | mask_b;
    if (b > a && reason && reason_cap > 0) snprintf(reason, reason_cap, "%s", reason_b);
    return a > b ? a : b;
}

/* ----- Redirect scanning ----- */

/* 1 when the redirect target starting at r is exactly lit: the next
 * character ends the word. "/dev/nullF" and "&2F" are other files. */
static int redirect_target_is(const char *r, const char *end, const char *lit)
{
    size_t n = strlen(lit);
    if ((size_t)(end - r) < n || memcmp(r, lit, n) != 0) return 0;
    r += n;
    return r >= end || *r == ' ' || *r == '\t' || *r == ')' || is_shell_meta(*r);
}

static CmdSafetyLevel scan_redirects_mode(const char *seg, size_t seg_len,
                                          QuoteMode mode)
{
    const char *end = seg + seg_len;
    const char *p = seg;
    QuoteScan qs;
    quote_scan_init(&qs, mode);
    while (p < end) {
        const char *here = p;
        if (!quote_step(&qs, &p, end)) continue;
        if (*here == '>' || (*here == '&' && (here + 1) < end && *(here + 1) == '>')) {
            const char *r = here;
            if (*r == '&') r++;
            r++;
            if (r < end && *r == '>') r++;
            while (r < end && (*r == ' ' || *r == '\t')) r++;
            if (redirect_target_is(r, end, "/dev/null"))
                { p = r + 9; continue; }
            if (redirect_target_is(r, end, "&1") || redirect_target_is(r, end, "&2") ||
                redirect_target_is(r, end, "&-"))
                { p = r + 2; continue; }
            return CMD_WRITE;
        }
    }
    return CMD_READ;
}

/* An output redirect active under either quoting reading is a write. */
static CmdSafetyLevel scan_redirects(const char *seg, size_t seg_len)
{
    CmdSafetyLevel a = scan_redirects_mode(seg, seg_len, QMODE_POSIX);
    CmdSafetyLevel b = scan_redirects_mode(seg, seg_len, QMODE_PWSH);
    return a > b ? a : b;
}

/* ----- Pipe-to-dangerous scanning ----- */

/* Matches "iex" / "Invoke-Expression" (PowerShell's call-a-string-as-code
 * cmdlet and its alias), case-insensitively -- PowerShell itself ignores
 * case -- and also the call-operator form glued directly to an opening
 * paren with no space: "IEX(iwr x)" tokenises as one word, "IEX(iwr",
 * since next_token() only stops on whitespace and the shell
 * metacharacters. The 3-letter prefix only matches when the following
 * character is not an identifier character, so "iexplore" (a different,
 * real program) is never caught by it. */
static int tok_is_iex_or_invoke_expression(const char *tok, size_t len)
{
    if (tok_eq_ci(tok, len, "iex") || tok_eq_ci(tok, len, "Invoke-Expression"))
        return 1;
    if (len > 3 && ci_memcmp(tok, "iex", 3) == 0) {
        char c = tok[3];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return 1;
    }
    return 0;
}

/* The interpreters CRITICAL as a pipe target: "curl ... | <this>" runs
 * whatever was downloaded. sh/bash/zsh/dash/ksh/fish/busybox and the
 * scripting-language REPLs are matched case-sensitively (their names are
 * case-sensitive on the platforms that ship them); pwsh/powershell/cmd
 * are matched case-insensitively, like iex/Invoke-Expression above,
 * because PowerShell and cmd.exe both ignore case. python3.x (any minor
 * version) is covered by the "python3." prefix. */
static int is_critical_pipe_interpreter(const char *base, size_t base_len)
{
    static const char *case_sensitive_interpreters[] = {
        "sh", "bash", "zsh", "dash", "ksh", "fish", "busybox",
        "python", "python2", "python3",
        "perl", "ruby", "node", "php",
        NULL
    };
    if (tok_in_list(base, base_len, case_sensitive_interpreters))
        return 1;
    if (tok_prefix(base, base_len, "python3."))
        return 1;
    if (tok_eq_ci(base, base_len, "pwsh") || tok_eq_ci(base, base_len, "powershell")
        || tok_eq_ci(base, base_len, "cmd"))
        return 1;
    if (tok_is_iex_or_invoke_expression(base, base_len))
        return 1;
    return 0;
}

/* Wrappers that never themselves decide a pipe target's severity -- the
 * command they launch does. Peeled off (with their flags and, for "env",
 * VAR=value assignments) so "curl x | sudo bash" and "curl x | env sh"
 * are recognised through them. */
static int tok_is_pipe_wrapper(const char *tok, size_t len)
{
    return tok_eq(tok, len, "sudo") || tok_eq(tok, len, "doas")
        || tok_eq(tok, len, "env") || tok_eq(tok, len, "nice")
        || tok_eq(tok, len, "exec") || tok_eq(tok, len, "command");
}

/* A "-flag" or a VAR=value assignment (env's own syntax): skipped while
 * peeling wrappers off a pipe target, neither is itself the interpreter. */
static int tok_is_flag_or_assignment(const char *tok, size_t len)
{
    if (len == 0) return 0;
    if (tok[0] == '-') return 1;
    for (size_t i = 0; i < len; i++) {
        if (tok[i] == '=') return 1;
    }
    return 0;
}

/* The rule for "xargs" (a pipe target, or the first word): WRITE, or
 * CRITICAL when the command it runs is in linux_critical_cmds. p is just
 * past the "xargs" token. */
static CmdSafetyLevel xargs_pipe_level(const char *p)
{
    const char *next_start;
    size_t next_len;
    if (next_token(&p, &next_start, &next_len)) {
        const char *nb;
        size_t nbl;
        nb = strip_path(next_start, next_len, &nbl);
        if (tok_in_list(nb, nbl, linux_critical_cmds))
            return CMD_CRITICAL;
    }
    return CMD_WRITE;
}

static CmdSafetyLevel scan_pipe_target(const char *seg)
{
    const char *p = seg;
    const char *tok_start;
    size_t tok_len;

    if (!next_token(&p, &tok_start, &tok_len)) return CMD_READ;

    const char *base;
    size_t base_len;
    base = strip_path(tok_start, tok_len, &base_len);

    if (is_critical_pipe_interpreter(base, base_len))
        return CMD_CRITICAL;

    if (tok_eq(base, base_len, "xargs"))
        return xargs_pipe_level(p);

    /* "sudo tee ..." writes as root through what looks like an ordinary
     * pipe target; checked before the generic wrapper peel below because
     * "tee" is not an interpreter and would otherwise read as harmless. */
    if (tok_eq(base, base_len, "sudo")) {
        const char *save_p = p;
        const char *next_start;
        size_t next_len;
        if (next_token(&p, &next_start, &next_len)) {
            if (tok_eq(next_start, next_len, "tee"))
                return CMD_CRITICAL;
        }
        p = save_p;
    }

    /* Peel off wrapper commands and their flags/assignments to find the
     * real interpreter: "curl x | sudo bash", "curl x | env sh". */
    while (tok_is_pipe_wrapper(base, base_len)) {
        if (!next_token(&p, &tok_start, &tok_len)) return CMD_READ;
        while (tok_is_flag_or_assignment(tok_start, tok_len)) {
            if (!next_token(&p, &tok_start, &tok_len)) return CMD_READ;
        }
        base = strip_path(tok_start, tok_len, &base_len);
        if (is_critical_pipe_interpreter(base, base_len))
            return CMD_CRITICAL;
    }

    return CMD_READ;
}

/* ----- Database CLIs: an allow-list -----
 *
 * A database CLI is READ only when everything on its line is provably
 * harmless:
 *   (a) every option is on that CLI's allow-list (user, database, port,
 *       output format, quiet and the like: never a host, URL, socket, output
 *       or log file, init command, pager, pipe or script). Short options are
 *       read as clusters ("-sNe", "-Atc"); a long option is matched exactly or
 *       by a unique prefix ("--exec=" is "--execute=");
 *   (b) there is exactly one statement, and its raw span (what the shell
 *       passed, quotes included) holds no backslash, backtick or '|', and no
 *       expansion;
 *   (c) the statement is a plain SELECT/SHOW/DESCRIBE/EXPLAIN whose function
 *       calls are on a short list, or one of a few exact commands (psql
 *       "\d...", "\l", "\conninfo"; sqlite ".tables" and ".schema [name]"; a
 *       read-only redis verb with plain arguments; mongo
 *       db.<name>.find/findOne/count/countDocuments/stats(...)).
 * Anything else is not READ: UNKNOWN for a session that shows no statement
 * (a REPL, an expansion, another host); WRITE for a statement that is not
 * provably read-only, a script file, an output or log option, an option the
 * allow-list does not know, a stdin script or a pipe feeding the CLI;
 * CRITICAL for a feature that runs a program or destroys data. */

#define DB_WORD_MAX 1024

static void sens_note(const char *phrase);

/* Set by classify_pass while it classifies a segment fed by a pipe (and
 * inherited by an inner pass: "echo x | sh -c 'mysql'"). */
static _Thread_local int seg_piped_in = 0;

static int is_db_cli(const char *tok, size_t len)
{
    return tok_eq_ci(tok, len, "mysql") || tok_eq_ci(tok, len, "mariadb")
        || tok_eq_ci(tok, len, "psql") || tok_eq_ci(tok, len, "mongo")
        || tok_eq_ci(tok, len, "mongosh") || tok_eq_ci(tok, len, "redis-cli")
        || tok_eq_ci(tok, len, "valkey-cli") || tok_eq_ci(tok, len, "sqlite3");
}

typedef enum { DBK_MYSQL, DBK_PSQL, DBK_SQLITE, DBK_REDIS, DBK_MONGO } DbKind;

enum {
    OP_FLAG,    /* harmless, no value */
    OP_VAL,     /* harmless, one value: the next word or "=value" */
    OP_STMT,    /* the statement (a value) */
    OP_PASS,    /* a password: attached only, never the next word */
    OP_HELP,    /* version or help */
    OP_RMODE,   /* a read-only mode that stands in for a statement (redis --scan) */
    OP_HOST,    /* a host (value) */
    OP_URI,     /* a connection URI (value) */
    OP_SOCK,    /* a socket path (value) */
    OP_DBNAME,  /* a database name, which psql also accepts as a connection string */
    OP_OUT,     /* an output or log file (value); "|cmd" runs a program */
    OP_WFILE,   /* a file the CLI reads or writes (value) */
    OP_WFLAG,   /* a mode that writes, or reads statements from stdin (no value) */
    OP_INIT,    /* a statement run first (value) */
    OP_CRIT,    /* runs a program (value) */
    OP_SETVAR,  /* psql -v NAME=value */
    OP_PSET     /* psql -P name=value */
};

typedef struct { const char *name; int kind; } DbOpt;

static const DbOpt db_mysql_opts[] = {
    { "-s", OP_FLAG }, { "-N", OP_FLAG }, { "-B", OP_FLAG }, { "-E", OP_FLAG },
    { "-t", OP_FLAG }, { "-X", OP_FLAG }, { "-H", OP_FLAG }, { "-n", OP_FLAG },
    { "-q", OP_FLAG }, { "-r", OP_FLAG }, { "-v", OP_FLAG }, { "-C", OP_FLAG },
    { "-f", OP_FLAG }, { "-A", OP_FLAG },
    { "-u", OP_VAL }, { "-D", OP_VAL }, { "-P", OP_VAL }, { "-e", OP_STMT },
    { "-p", OP_PASS }, { "-h", OP_HOST }, { "-S", OP_SOCK },
    { "-V", OP_HELP }, { "-?", OP_HELP }, { "-I", OP_HELP },
    { "--user", OP_VAL }, { "--database", OP_VAL }, { "--port", OP_VAL },
    { "--default-character-set", OP_VAL }, { "--connect-timeout", OP_VAL },
    { "--ssl-mode", OP_VAL }, { "--execute", OP_STMT }, { "--password", OP_PASS },
    { "--host", OP_HOST }, { "--socket", OP_SOCK },
    { "--silent", OP_FLAG }, { "--skip-column-names", OP_FLAG }, { "--batch", OP_FLAG },
    { "--raw", OP_FLAG }, { "--table", OP_FLAG }, { "--vertical", OP_FLAG },
    { "--html", OP_FLAG }, { "--xml", OP_FLAG }, { "--unbuffered", OP_FLAG },
    { "--quick", OP_FLAG }, { "--compress", OP_FLAG }, { "--force", OP_FLAG },
    { "--no-auto-rehash", OP_FLAG }, { "--column-names", OP_FLAG },
    { "--verbose", OP_FLAG }, { "--no-defaults", OP_FLAG }, { "--show-warnings", OP_FLAG },
    { "--binary-mode", OP_FLAG }, { "--ssl", OP_FLAG }, { "--skip-ssl", OP_FLAG },
    { "--version", OP_HELP }, { "--help", OP_HELP },
    { "--init-command", OP_INIT }, { "--tee", OP_WFILE }, { "--defaults-file", OP_WFILE },
    { "--defaults-extra-file", OP_WFILE }, { "--defaults-group-suffix", OP_WFILE },
    { "--login-path", OP_WFILE }, { "--plugin-dir", OP_WFILE }, { "--default-auth", OP_WFILE },
    { "--delimiter", OP_WFILE }, { "--local-infile", OP_WFLAG }, { "--pager", OP_CRIT },
    { NULL, 0 }
};

static const DbOpt db_psql_opts[] = {
    { "-A", OP_FLAG }, { "-t", OP_FLAG }, { "-q", OP_FLAG }, { "-x", OP_FLAG },
    { "-X", OP_FLAG }, { "-1", OP_FLAG }, { "-a", OP_FLAG }, { "-b", OP_FLAG },
    { "-e", OP_FLAG }, { "-E", OP_FLAG }, { "-H", OP_FLAG }, { "-n", OP_FLAG },
    { "-s", OP_FLAG }, { "-S", OP_FLAG }, { "-w", OP_FLAG }, { "-W", OP_FLAG },
    { "-l", OP_RMODE }, { "-z", OP_FLAG }, { "-0", OP_FLAG },
    { "-U", OP_VAL }, { "-p", OP_VAL }, { "-F", OP_VAL }, { "-R", OP_VAL }, { "-T", OP_VAL },
    { "-d", OP_DBNAME }, { "-c", OP_STMT }, { "-h", OP_HOST },
    { "-o", OP_OUT }, { "-L", OP_OUT }, { "-f", OP_WFILE },
    { "-v", OP_SETVAR }, { "-P", OP_PSET }, { "-V", OP_HELP }, { "-?", OP_HELP },
    { "--no-align", OP_FLAG }, { "--tuples-only", OP_FLAG }, { "--quiet", OP_FLAG },
    { "--expanded", OP_FLAG }, { "--no-psqlrc", OP_FLAG }, { "--single-transaction", OP_FLAG },
    { "--echo-all", OP_FLAG }, { "--echo-errors", OP_FLAG }, { "--echo-queries", OP_FLAG },
    { "--echo-hidden", OP_FLAG }, { "--html", OP_FLAG }, { "--no-readline", OP_FLAG },
    { "--single-step", OP_FLAG }, { "--single-line", OP_FLAG }, { "--no-password", OP_FLAG },
    { "--password", OP_FLAG }, { "--csv", OP_FLAG }, { "--list", OP_RMODE },
    { "--field-separator-zero", OP_FLAG }, { "--record-separator-zero", OP_FLAG },
    { "--username", OP_VAL }, { "--port", OP_VAL }, { "--field-separator", OP_VAL },
    { "--record-separator", OP_VAL }, { "--table-attr", OP_VAL },
    { "--dbname", OP_DBNAME }, { "--command", OP_STMT }, { "--host", OP_HOST },
    { "--output", OP_OUT }, { "--log-file", OP_OUT }, { "--file", OP_WFILE },
    { "--set", OP_SETVAR }, { "--variable", OP_SETVAR }, { "--pset", OP_PSET },
    { "--version", OP_HELP }, { "--help", OP_HELP },
    { NULL, 0 }
};

static const DbOpt db_sqlite_opts[] = {
    { "-readonly", OP_FLAG }, { "-bail", OP_FLAG }, { "-batch", OP_FLAG }, { "-csv", OP_FLAG },
    { "-column", OP_FLAG }, { "-header", OP_FLAG }, { "-noheader", OP_FLAG },
    { "-line", OP_FLAG }, { "-list", OP_FLAG }, { "-html", OP_FLAG }, { "-markdown", OP_FLAG },
    { "-table", OP_FLAG }, { "-box", OP_FLAG }, { "-json", OP_FLAG }, { "-ascii", OP_FLAG },
    { "-quote", OP_FLAG }, { "-tabs", OP_FLAG }, { "-echo", OP_FLAG }, { "-safe", OP_FLAG },
    { "-nofollow", OP_FLAG }, { "-stats", OP_FLAG },
    { "-nullvalue", OP_VAL }, { "-separator", OP_VAL }, { "-newline", OP_VAL },
    { "-cmd", OP_STMT }, { "-init", OP_WFILE },
    { "-version", OP_HELP }, { "-help", OP_HELP },
    { NULL, 0 }
};

static const DbOpt db_redis_opts[] = {
    { "-3", OP_FLAG }, { "-c", OP_FLAG }, { "-e", OP_FLAG }, { "--raw", OP_FLAG },
    { "--no-raw", OP_FLAG }, { "--csv", OP_FLAG }, { "--no-auth-warning", OP_FLAG },
    { "--scan", OP_RMODE }, { "--bigkeys", OP_RMODE }, { "--memkeys", OP_RMODE },
    { "-p", OP_VAL }, { "--port", OP_VAL }, { "-a", OP_VAL }, { "--user", OP_VAL },
    { "--pass", OP_VAL }, { "-n", OP_VAL }, { "-r", OP_VAL }, { "-i", OP_VAL },
    { "--pattern", OP_VAL }, { "--count", OP_VAL },
    { "-h", OP_HOST }, { "-u", OP_URI }, { "-s", OP_SOCK },
    { "--pipe", OP_WFLAG }, { "-x", OP_WFLAG }, { "--replica", OP_WFLAG },
    { "--rdb", OP_WFILE }, { "--functions-rdb", OP_WFILE }, { "--eval", OP_CRIT },
    { "--version", OP_HELP }, { "-v", OP_HELP }, { "--help", OP_HELP },
    { NULL, 0 }
};

static const DbOpt db_mongo_opts[] = {
    { "--quiet", OP_FLAG }, { "--norc", OP_FLAG }, { "--ipv6", OP_FLAG },
    { "--port", OP_VAL }, { "--username", OP_VAL }, { "-u", OP_VAL }, { "--password", OP_VAL },
    { "-p", OP_VAL }, { "--authenticationDatabase", OP_VAL },
    { "--eval", OP_STMT }, { "--host", OP_HOST }, { "--uri", OP_URI },
    { "--file", OP_WFILE }, { "-f", OP_WFILE }, { "--loadfile", OP_WFILE },
    { "--shell", OP_WFLAG },
    { "--version", OP_HELP }, { "--help", OP_HELP }, { "-h", OP_HELP },
    { NULL, 0 }
};

/* An option by exact name, or (long options, allow_prefix) by a unique
 * prefix of the table's long names. */
static const DbOpt *db_opt_find(const DbOpt *tab, const char *name, size_t n, int allow_prefix)
{
    const DbOpt *hit = NULL;
    int hits = 0;
    for (int i = 0; tab[i].name; i++)
        if (strlen(tab[i].name) == n && memcmp(tab[i].name, name, n) == 0) return &tab[i];
    if (!allow_prefix || n < 3) return NULL;
    for (int i = 0; tab[i].name; i++)
        if (tab[i].name[0] == '-' && tab[i].name[1] == '-' && strlen(tab[i].name) > n &&
            memcmp(tab[i].name, name, n) == 0) {
            hit = &tab[i];
            hits++;
        }
    return hits == 1 ? hit : NULL;
}

/* Facts about the raw span of a word (what the shell was given, quotes in). */
typedef struct { int bs, bt, pipe, expand, bang; } DbRaw;

static DbRaw db_raw_flags(const char *rs, const char *re)
{
    DbRaw f = { 0, 0, 0, 0, 0 };
    int sq = 0, dq = 0;
    for (const char *q = rs; q < re; q++) {
        char c = *q;
        if (c == '\\') f.bs++;
        if (c == '`') f.bt = 1;
        if (c == '|') f.pipe = 1;
        if (sq) { if (c == '\'') sq = 0; continue; }
        if (c == '$' && (q + 1 < re && q[1] == '\'')) f.expand = 1;
        else if (c == '$') f.expand = 1;
        else if (c == '!' && q + 1 < re && !strchr(" \t\n=", q[1])) f.bang = 1;
        if (c == '\\' && q + 1 < re) { q++; continue; }
        if (c == '\'' && !dq) sq = 1;
        else if (c == '"') dq = !dq;
    }
    return f;
}

static int db_ident_char(int c) { return isalnum((unsigned char)c) || c == '_'; }
static int db_space(int c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

/* A copy of s with every quoted string or quoted name replaced by an empty
 * pair of its quotes (a doubled quote is part of the string). 0 when a
 * quote is left open. */
static int db_strip_strings(const char *s, char *out, size_t cap)
{
    size_t o = 0;
    for (size_t i = 0; s[i] && o + 3 < cap; i++) {
        char c = s[i];
        if (c == '\'' || c == '"') {
            size_t j = i + 1;
            for (;;) {
                if (!s[j]) return 0;
                if (s[j] == c) {
                    if (s[j + 1] == c) { j += 2; continue; }
                    break;
                }
                j++;
            }
            out[o++] = c;
            out[o++] = c;
            i = j;
            continue;
        }
        out[o++] = c;
    }
    out[o] = '\0';
    return 1;
}

static int db_tok_is(const char *t, size_t n, const char *lit) { return tok_eq_ci(t, n, lit); }

static int db_tok_in(const char *t, size_t n, const char *const *list)
{
    for (int i = 0; list[i]; i++)
        if (tok_eq_ci(t, n, list[i])) return 1;
    return 0;
}

/* Function names a read-only SELECT may call. */
static const char *const db_fn_ok[] = {
    "count", "sum", "min", "max", "avg", "length", "char_length", "character_length",
    "octet_length", "lower", "upper", "coalesce", "now", "date", "year", "month", "day",
    "hour", "minute", "second", "ifnull", "nullif", "abs", "round", "floor", "ceil",
    "ceiling", "concat", "concat_ws", "substr", "substring", "trim", "ltrim", "rtrim",
    "left", "right", "cast", "convert", "greatest", "least", "version", "database",
    "current_database", "current_user", "user", "schema", "date_format", "to_char",
    "date_trunc", "extract", "curdate", "curtime", "timestamp", "unix_timestamp",
    "from_unixtime", "group_concat", "string_agg", "array_agg", "if", "pg_size_pretty",
    "pg_database_size", "pg_table_size", "pg_relation_size", "pg_total_relation_size",
    "row_number", "rank", "dense_rank", NULL
};

/* Words that precede a '(' without being a call. */
static const char *const db_paren_words[] = {
    "in", "exists", "and", "or", "not", "from", "join", "on", "where", "select", "union",
    "all", "any", "some", "as", "by", "having", "when", "then", "else", "using", "values",
    "over", "partition", "between", "like", "inner", "outer", "cross", "intersect",
    "except", "distinct", "case", "is", "limit", "offset", "with", NULL
};

/* Words that make a SELECT something other than a read. */
static const char *const db_select_bad[] = {
    "into", "outfile", "dumpfile", "procedure", "for", "lock", "insert", "update", "alter",
    "create", "grant", "revoke", "call", "exec", "execute", "merge", "set", "analyze",
    "copy", "vacuum", "reindex", "attach", "detach", "pragma", "load", "load_file",
    "lo_import", "lo_export", "pg_sleep", "sleep", "benchmark", "dblink", "kill", "begin",
    "commit", "source", "handler", "do", "use", "optimize", "flush", "reset", NULL
};

/* Words that run a program, load code or destroy data, wherever they stand
 * outside a string. */
static const char *const db_crit_words[] = {
    "drop", "delete", "truncate", "alter", "shutdown", "program", "xp_cmdshell",
    "load_extension", "sys_exec", "sys_eval", "pg_terminate_backend", NULL
};

static int db_has_file(const char *t, size_t n)
{
    for (size_t k = 3; k + 4 <= n; k++)
        if (ci_memcmp(t + k, "file", 4) == 0) return 1;
    return 0;
}

/* The first critical feature in the statement `u` (its strings stripped when
 * they close, else its raw decoded text), or NULL: a backslash command that
 * runs a program, a sqlite shell or load command at the start of a line, and
 * the words that run a program, load code, read or write a server file or
 * destroy data. */
static const char *db_crit_scan(const char *u)
{
    for (const char *q = u; *q; q++) {
        if (*q == '\\') {
            char c = q[1];
            if (c == '!' || c == '.' || c == 'i' || c == 'e') return "runs a shell command";
            if (c == '\\') q++;
        }
    }
    for (const char *q = u;;) {
        while (*q == ' ' || *q == '\t') q++;
        if (*q == '.') {
            size_t n = 1;
            while (isalpha((unsigned char)q[n])) n++;
            if (tok_eq_ci(q, n, ".shell") || tok_eq_ci(q, n, ".system")) return "runs a shell command";
            /* sqlite takes any unambiguous prefix: ".sh id", ".sy id" */
            if (n >= 3 && ((n <= 6 && ci_memcmp(q, ".shell", n) == 0) ||
                           (n <= 7 && ci_memcmp(q, ".system", n) == 0)))
                return "runs a shell command";
            if (tok_eq_ci(q, n, ".load")) return "loads native code";
            {
                size_t eol = strcspn(q + n, "\n");
                if (memchr(q + n, '|', eol)) return "pipes output to a command";
            }
        }
        const char *nl = strchr(q, '\n');
        if (!nl) break;
        q = nl + 1;
    }
    int first = 1;
    for (size_t i = 0; u[i];) {
        if (!db_ident_char(u[i])) { i++; continue; }
        size_t st = i;
        while (db_ident_char(u[i])) i++;
        size_t n = i - st;
        const char *t = u + st;
        size_t j = i;
        while (db_space(u[j])) j++;
        int call = u[j] == '(';
        if (first && tok_eq_ci(t, n, "system")) return "runs a shell command";
        first = 0;
        if (db_tok_in(t, n, db_crit_words)) {
            if (tok_eq_ci(t, n, "program") || tok_eq_ci(t, n, "xp_cmdshell") ||
                tok_eq_ci(t, n, "sys_exec") || tok_eq_ci(t, n, "sys_eval"))
                return "runs a shell command";
            if (tok_eq_ci(t, n, "load_extension")) return "loads native code";
            if (tok_eq_ci(t, n, "pg_terminate_backend")) return "ends a database session";
            return "destructive SQL";
        }
        if (call && (tok_eq_ci(t, n, "edit") || tok_eq_ci(t, n, "writefile") ||
                     tok_eq_ci(t, n, "readfile")))
            return "reads or writes a file or runs a program";
        if (tok_prefix_ci(t, n, "lo_") || (tok_prefix_ci(t, n, "pg_") && db_has_file(t, n)))
            return "reads or writes a server file";
    }
    return NULL;
}

/* Checks the stripped statement `u` for what a read-only one may not hold:
 * characters outside the allow-list, a comment, a second statement, a call
 * that is not on the list, and (select != 0) the words of a write or lock. */
static CmdSafetyLevel db_scan_sql(const char *u, int select, const char **why)
{
    size_t n = strlen(u);
    while (n > 0 && (db_space(u[n - 1]))) n--;
    if (n > 0 && u[n - 1] == ';') n--;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)u[i];
        if (c == ';') { *why = "more than one SQL statement"; return CMD_WRITE; }
        if (!(db_ident_char(c) || db_space(c) || strchr(".,*()=<>!+-/%@:'\"", c))) {
            *why = "SQL that is not read-only";
            return CMD_WRITE;
        }
        if ((c == '-' && i + 1 < n && u[i + 1] == '-') || (c == '/' && i + 1 < n && u[i + 1] == '*')) {
            *why = "SQL with a comment";
            return CMD_WRITE;
        }
    }
    for (size_t i = 0; i < n;) {
        if (!db_ident_char(u[i])) {
            if (u[i] == '(') {
                /* a '(' straight after a quoted name is a call of an unknown name */
                size_t k = i;
                while (k > 0 && db_space(u[k - 1])) k--;
                if (k > 0 && (u[k - 1] == '"' || u[k - 1] == '\'')) {
                    *why = "calls a function that is not on the read-only list";
                    return CMD_WRITE;
                }
            }
            i++;
            continue;
        }
        size_t st = i;
        while (i < n && db_ident_char(u[i])) i++;
        size_t tl = i - st;
        const char *t = u + st;
        size_t j = i;
        while (j < n && db_space(u[j])) j++;
        int call = j < n && u[j] == '(';
        if (select && db_tok_in(t, tl, db_select_bad)) {
            *why = "SQL that is not read-only";
            return CMD_WRITE;
        }
        if (!select && (db_tok_is(t, tl, "into") || db_tok_is(t, tl, "outfile") ||
                        db_tok_is(t, tl, "dumpfile"))) {
            *why = "SQL that is not read-only";
            return CMD_WRITE;
        }
        if (call && !db_tok_in(t, tl, db_paren_words)) {
            int qualified = st > 0 && u[st - 1] == '.';
            if (qualified || !db_tok_in(t, tl, db_fn_ok)) {
                *why = "calls a function that is not on the read-only list";
                return CMD_WRITE;
            }
        }
    }
    return CMD_READ;
}

/* "\d...", "\l" and "\conninfo", each with at most a plain name. */
static CmdSafetyLevel db_psql_meta(const char *s, int bt, const char **why)
{
    if (bt) { *why = "runs a shell command"; return CMD_CRITICAL; }
    for (const char *q = s + 1; *q; q++)
        if (*q == '\\') {
            if (q[1] == '!' || q[1] == '.' || q[1] == 'i' || q[1] == 'e') {
                *why = "runs a shell command";
                return CMD_CRITICAL;
            }
            *why = "a psql meta-command that is not read-only";
            return CMD_WRITE;
        }
    *why = "a psql meta-command that is not read-only";
    size_t n = 1;
    while (isalpha((unsigned char)s[n]) || s[n] == '+') n++;
    int ok = (s[1] == 'd' && n >= 2) ||
             (s[1] == 'l' && (n == 2 || (n == 3 && s[2] == '+'))) ||
             (n == 9 && memcmp(s, "\\conninfo", 9) == 0);
    if (!ok) return CMD_WRITE;
    const char *r = s + n;
    while (*r == ' ' || *r == '\t') r++;
    if (!*r) return CMD_READ;
    for (const char *q = r; *q; q++)
        if (!(db_ident_char(*q) || *q == '.' || *q == '*' || *q == '?' || *q == '%' ||
              *q == '_' || *q == '-'))
            return CMD_WRITE;
    return CMD_READ;
}

/* ".tables", ".schema", ".dump", ".databases", ".indexes" with at most a plain name. */
static CmdSafetyLevel db_sqlite_dot(const char *s, const char **why)
{
    size_t n = 1;
    while (isalpha((unsigned char)s[n])) n++;
    *why = "a dot-command that is not read-only";
    if (!(tok_eq_ci(s, n, ".tables") || tok_eq_ci(s, n, ".schema") || tok_eq_ci(s, n, ".dump") ||
          tok_eq_ci(s, n, ".databases") || tok_eq_ci(s, n, ".indexes") ||
          tok_eq_ci(s, n, ".dbinfo") || tok_eq_ci(s, n, ".fullschema")))
        return CMD_WRITE;
    const char *r = s + n;
    while (*r == ' ' || *r == '\t') r++;
    size_t m = 0;
    while (r[m] && !db_space(r[m])) {
        if (!(db_ident_char(r[m]) || r[m] == '%' || r[m] == '.' || r[m] == '-')) return CMD_WRITE;
        m++;
    }
    const char *after = r + m;
    while (db_space(*after)) after++;
    return *after ? CMD_WRITE : CMD_READ;
}

/* 1 when the statement names a table that holds credentials. */
static int db_names_secret_table(const char *s)
{
    static const char *const tabs[] = {
        "mysql.user", "mysql.global_priv", "pg_shadow", "pg_authid", "pg_user_mapping", NULL
    };
    for (size_t i = 0; s[i]; i++)
        for (int k = 0; tabs[k]; k++) {
            size_t tl = strlen(tabs[k]);
            if (ci_memcmp(s + i, tabs[k], tl) == 0) return 1;
        }
    return 0;
}

/* 1 when a word, as the shell reads it, expands: "$X", "`x`", "!*". */
static int db_word_unsafe(const char *rs, const char *re)
{
    DbRaw f = db_raw_flags(rs, re);
    return f.expand || f.bt || f.bang;
}

/* The level of one statement handed to a SQL CLI. s is its decoded text, rs
 * and re its raw span. */
static CmdSafetyLevel db_sql_level(DbKind kind, const char *s0, const char *rs, const char *re,
                                   const char **why)
{
    char buf[DB_WORD_MAX], u[DB_WORD_MAX];
    DbRaw rf = db_raw_flags(rs, re);
    size_t n = 0;
    while (db_space(*s0)) s0++;
    n = strlen(s0);
    if (n >= sizeof buf) n = sizeof buf - 1;
    memcpy(buf, s0, n);
    buf[n] = '\0';
    while (n > 0 && db_space(buf[n - 1])) buf[--n] = '\0';
    *why = "SQL that is not read-only";
    if (kind == DBK_MYSQL && n >= 2 && buf[n - 2] == '\\' && (buf[n - 1] == 'G' || buf[n - 1] == 'g')) {
        buf[n - 2] = '\0';
        n -= 2;
        while (n > 0 && db_space(buf[n - 1])) buf[--n] = '\0';
        if (rf.bs > 0) rf.bs--;
    }
    if (n == 0) return CMD_WRITE;
    int closed = db_strip_strings(buf, u, sizeof u);
    const char *crit = db_crit_scan(closed ? u : buf);
    if (crit) { *why = crit; return CMD_CRITICAL; }
    if (db_names_secret_table(buf)) sens_note("reads credentials");
    if (rf.bs && rf.pipe) { *why = "pipes output to a command"; return CMD_CRITICAL; }
    if (kind == DBK_PSQL && buf[0] == '\\') return db_psql_meta(buf, rf.bt, why);
    if (rf.bt) { *why = "SQL with a backtick"; return CMD_WRITE; }
    if (rf.bs) { *why = "SQL with a backslash"; return CMD_WRITE; }
    if (rf.pipe) { *why = "SQL with a pipe"; return CMD_WRITE; }
    if (!closed) { *why = "SQL with an open quote"; return CMD_WRITE; }
    if (kind == DBK_SQLITE && buf[0] == '.') {
        if (strchr(buf, '\n')) return CMD_WRITE;
        return db_sqlite_dot(buf, why);
    }
    if (buf[0] == '.' || buf[0] == '\\') { *why = "a command that is not read-only"; return CMD_WRITE; }
    if (rf.expand || rf.bang) { *why = "expands a shell variable or substitution"; return CMD_WRITE; }
    for (const char *q = buf; *q; q++)
        if (*q == '\n' && kind == DBK_SQLITE) {
            const char *l = q + 1;
            while (*l == ' ' || *l == '\t') l++;
            if (*l == '.') return CMD_WRITE;
        }
    size_t vl = 0;
    while (db_ident_char(u[vl])) vl++;
    if (db_tok_is(u, vl, "select")) return db_scan_sql(u, 1, why);
    if (db_tok_is(u, vl, "show") || db_tok_is(u, vl, "describe") || db_tok_is(u, vl, "desc"))
        return db_scan_sql(u, 0, why);
    if (db_tok_is(u, vl, "explain")) {
        /* EXPLAIN [options] SELECT ...: never ANALYZE, which runs it. */
        const char *r = u + vl;
        for (;;) {
            while (db_space(*r)) r++;
            size_t wl = 0;
            while (db_ident_char(r[wl])) wl++;
            if (wl == 0) break;
            if (db_tok_is(r, wl, "extended") || db_tok_is(r, wl, "partitions") ||
                db_tok_is(r, wl, "verbose") || db_tok_is(r, wl, "format") ||
                db_tok_is(r, wl, "json") || db_tok_is(r, wl, "tree") ||
                db_tok_is(r, wl, "traditional") || db_tok_is(r, wl, "query") ||
                db_tok_is(r, wl, "plan")) {
                r += wl;
                while (db_space(*r) || *r == '=') r++;
                continue;
            }
            break;
        }
        size_t wl = 0;
        while (db_ident_char(r[wl])) wl++;
        if (db_tok_is(r, wl, "select")) return db_scan_sql(r, 1, why);
        return CMD_WRITE;
    }
    return CMD_WRITE;
}

/* A Mongo --eval: db.<name>.find/findOne/count/countDocuments/stats(object),
 * optionally followed by .pretty(), .limit(n), .skip(n) or .sort(object); or
 * db.getCollectionNames(). The arguments hold no call, no bare name and no
 * operator that runs code. */
static int db_mongo_args_ok(const char *a, size_t n, int allow_obj)
{
    static const char *const ops[] = {
        "gt", "gte", "lt", "lte", "ne", "eq", "in", "nin", "exists", "regex", "options", "and", "or",
        "nor", "not", "type", "size", "all", "elemMatch", NULL
    };
    for (size_t i = 0; i < n;) {
        unsigned char c = (unsigned char)a[i];
        if (db_ident_char(c) || c == '$') {
            size_t st = i;
            int dollar = c == '$';
            if (dollar) i++;
            size_t ts = i;
            while (i < n && db_ident_char(a[i])) i++;
            size_t tl = i - ts;
            size_t j = i;
            while (j < n && db_space(a[j])) j++;
            int key = j < n && a[j] == ':';
            if (dollar) {
                int okop = 0;
                for (int k = 0; ops[k]; k++)
                    if (strlen(ops[k]) == tl && memcmp(ops[k], a + ts, tl) == 0) okop = 1;
                if (!okop || !key) return 0;
                continue;
            }
            if (isdigit((unsigned char)a[st])) {
                for (size_t k = st; k < i; k++)
                    if (!isdigit((unsigned char)a[k])) return 0;
                continue;
            }
            if (key) { if (!allow_obj) return 0; continue; }
            if (tok_eq(a + st, tl, "true") || tok_eq(a + st, tl, "false") || tok_eq(a + st, tl, "null"))
                continue;
            return 0;
        }
        if (strchr("{}[]:,.- +'\"", (char)c) || db_space(c)) { i++; continue; }
        return 0;
    }
    return 1;
}

static CmdSafetyLevel db_mongo_level(const char *s0, const char *rs, const char *re, const char **why)
{
    static const char *const crit_words[] = {
        "require", "runProgram", "load", "eval", "drop", "dropDatabase", "dropIndex",
        "dropIndexes", "remove", "deleteOne", "deleteMany", "shutdownServer", NULL
    };
    char buf[DB_WORD_MAX], u[DB_WORD_MAX];
    DbRaw rf = db_raw_flags(rs, re);
    size_t n;
    while (db_space(*s0)) s0++;
    n = strlen(s0);
    if (n >= sizeof buf) n = sizeof buf - 1;
    memcpy(buf, s0, n);
    buf[n] = '\0';
    while (n > 0 && db_space(buf[n - 1])) buf[--n] = '\0';
    *why = "script that is not read-only";
    int closed = db_strip_strings(buf, u, sizeof u);
    const char *scan = closed ? u : buf;
    for (size_t i = 0; scan[i];) {
        if (!db_ident_char(scan[i])) { i++; continue; }
        size_t st = i;
        while (db_ident_char(scan[i])) i++;
        if (db_tok_in(scan + st, i - st, crit_words)) {
            int destroys = !(tok_eq(scan + st, i - st, "require") || tok_eq(scan + st, i - st, "runProgram") ||
                             tok_eq(scan + st, i - st, "load") || tok_eq(scan + st, i - st, "eval"));
            *why = destroys ? "destructive command" : "runs code";
            return CMD_CRITICAL;
        }
    }
    /* Server-side JavaScript hides in a string: "$where", "$function". */
    if (strstr(buf, "$where") || strstr(buf, "$function") || strstr(buf, "$accumulator")) {
        *why = "runs JavaScript on the server";
        return CMD_WRITE;
    }
    if (rf.bs || rf.bt || rf.pipe || !closed) return CMD_WRITE;
    if (rf.expand || rf.bang) { *why = "expands a shell variable or substitution"; return CMD_WRITE; }
    const char *p = u;
    size_t len = strlen(u);
    if (len > 0 && u[len - 1] == ';') len--;
    {
        static const char *const exact[] = {
            "show dbs", "show databases", "show collections", "show tables", "db.stats()",
            "db.version()", "db.getName()", "db.getCollectionNames()", NULL
        };
        for (int k = 0; exact[k]; k++)
            if (strlen(exact[k]) == len && memcmp(p, exact[k], len) == 0) return CMD_READ;
    }
    if (len < 4 || memcmp(p, "db.", 3) != 0) return CMD_WRITE;
    size_t i = 3;
    size_t cs = i;
    while (i < len && db_ident_char(p[i])) i++;
    if (i == cs || i >= len || p[i] != '.') return CMD_WRITE;
    i++;
    size_t ms = i;
    while (i < len && db_ident_char(p[i])) i++;
    size_t ml = i - ms;
    static const char *const methods[] = {
        "find", "findOne", "count", "countDocuments", "stats", NULL
    };
    int ok = 0;
    for (int k = 0; methods[k]; k++)
        if (strlen(methods[k]) == ml && memcmp(methods[k], p + ms, ml) == 0) ok = 1;
    if (!ok) return CMD_WRITE;
    for (;;) {
        if (i >= len || p[i] != '(') return CMD_WRITE;
        size_t as = ++i;
        while (i < len && p[i] != ')') {
            if (p[i] == '(') return CMD_WRITE;
            i++;
        }
        if (i >= len) return CMD_WRITE;
        if (!db_mongo_args_ok(p + as, i - as, 1)) return CMD_WRITE;
        i++;
        if (i == len) return CMD_READ;
        if (p[i] != '.') return CMD_WRITE;
        i++;
        size_t cs2 = i;
        while (i < len && db_ident_char(p[i])) i++;
        size_t cl = i - cs2;
        if (!(tok_eq(p + cs2, cl, "pretty") || tok_eq(p + cs2, cl, "limit") ||
              tok_eq(p + cs2, cl, "skip") || tok_eq(p + cs2, cl, "sort")))
            return CMD_WRITE;
    }
}

/* A CONFIG GET parameter that prints a secret: a glob, or a name holding
 * pass, auth, secret, key or token (requirepass, masterauth, ...). */
static int db_redis_cfg_secret(const char *arg)
{
    static const char *const secret[] = { "pass", "auth", "secret", "key", "token", NULL };
    if (strpbrk(arg, "*?[")) return 1;
    for (int k = 0; secret[k]; k++)
        for (size_t i = 0; arg[i]; i++)
            if (ci_memcmp(arg + i, secret[k], strlen(secret[k])) == 0) return 1;
    return 0;
}

/* redis-cli verbs: read-only, and the ones that run code or reconfigure. */
static CmdSafetyLevel db_redis_level(const char *verb, const char *sub, const char *sub2,
                                     const char **why)
{
    static const char *const read_verbs[] = {
        "get", "mget", "keys", "scan", "sscan", "hscan", "zscan", "hget", "hgetall",
        "hmget", "hkeys", "hvals", "hlen", "hexists", "llen", "lrange", "lindex",
        "scard", "smembers", "sismember", "zcard", "zrange", "zrangebyscore", "zscore",
        "zrank", "strlen", "type", "ttl", "pttl", "exists", "dbsize", "info", "ping",
        "time", "echo", "getrange", "randomkey", "xlen", "xrange", "pfcount", NULL
    };
    static const char *const crit_verbs[] = {
        "eval", "evalsha", "eval_ro", "evalsha_ro", "script", "function", "fcall",
        "fcall_ro", "flushall", "flushdb", "shutdown", "debug", "module",
        "slaveof", "replicaof", "migrate", "monitor", "acl", "bgrewriteaof", "bgsave",
        "save", "failover", NULL
    };
    size_t n = strlen(verb);
    if (tok_eq_ci(verb, n, "config")) {
        if (tok_eq_ci(sub, strlen(sub), "get")) {
            /* CONFIG GET requirepass prints the password; a glob prints it too. */
            int cred = db_redis_cfg_secret(sub2);
            if (cred) sens_note("reads credentials");
            *why = "a redis command that reads the server configuration";
            return CMD_WRITE;
        }
        *why = "a redis command that runs code, wipes data or reconfigures the server";
        return CMD_CRITICAL;
    }
    for (int i = 0; crit_verbs[i]; i++)
        if (tok_eq_ci(verb, n, crit_verbs[i])) {
            *why = "a redis command that runs code, wipes data or reconfigures the server";
            return CMD_CRITICAL;
        }
    for (int i = 0; read_verbs[i]; i++)
        if (tok_eq_ci(verb, n, read_verbs[i])) return CMD_READ;
    if (tok_eq_ci(verb, n, "client")) {
        size_t sl = strlen(sub);
        if (tok_eq_ci(sub, sl, "list") || tok_eq_ci(sub, sl, "info") ||
            tok_eq_ci(sub, sl, "getname") || tok_eq_ci(sub, sl, "id"))
            return CMD_READ;
    }
    *why = "a redis command that is not read-only";
    return CMD_WRITE;
}

/* 1 when the unquoted text of [p, end) has an input redirection or here-doc. */
static int db_has_stdin_redirect(const char *p, const char *end)
{
    int sq = 0, dq = 0;
    for (; p < end; p++) {
        if (*p == '\\' && !sq && p + 1 < end) { p++; continue; }
        if (*p == '\'' && !dq) sq = !sq;
        else if (*p == '"' && !sq) dq = !dq;
        else if (*p == '<' && !sq && !dq) return 1;
    }
    return 0;
}

typedef struct {
    CmdSafetyLevel level;
    const char *why;
    int n_stmt, have_help, have_mode, trunc;
} DbAcc;

static void db_raise(DbAcc *a, CmdSafetyLevel l, const char *why)
{
    if (l > a->level) { a->level = l; a->why = why; }
}

/* A word that expands is not what it looks like: WRITE. */
static void db_note_unsafe(DbAcc *a, const char *rs, const char *re)
{
    if (!db_word_unsafe(rs, re)) return;
    db_raise(a, CMD_WRITE, "expands a shell variable or substitution");
}

/* A psql database name that may be a connection string: a URI, or
 * "key=value key='value'" pairs. Anything but a plain name is UNKNOWN. */
static void db_psql_dbname(DbAcc *a, const char *v)
{
    int plain = v[0] != '\0';
    for (const char *q = v; *q; q++)
        if (!(db_ident_char(*q) || *q == '.' || *q == '-')) plain = 0;
    if (plain) return;
    db_raise(a, CMD_UNKNOWN, "connects with a connection string");
}

/* Copies at most cap - 1 bytes of s to dst (a word too long for a verb or a
 * sub-command is not one the allow-list names, so the cut changes nothing). */
static void db_copy(char *dst, size_t cap, const char *s)
{
    size_t n = strlen(s);
    if (n >= cap) n = cap - 1;
    memcpy(dst, s, n);
    dst[n] = '\0';
}

static int db_plain_name(const char *v)
{
    if (!v[0]) return 0;
    for (const char *q = v; *q; q++)
        if (!(db_ident_char(*q) || *q == '.' || *q == '-' || *q == ':' || *q == '~' ||
              *q == '/'))
            return 0;
    return 1;
}

static int db_redis_plain_arg(const char *v)
{
    for (const char *q = v; *q; q++)
        if (!(db_ident_char(*q) || strchr(":.*?[]^@/+%=,#- ", *q))) return 0;
    return 1;
}

/* The word at [rs, re) as a POSIX shell reads it: '...' literal; "..." where
 * a backslash keeps itself unless it escapes $ ` " \ or a newline; outside
 * quotes a backslash escapes the next character. next_shell_word() drops the
 * backslash in every double-quoted case, which would hide "\!" from the
 * statement rules, so statements are decoded again here. 1 when truncated. */
static int db_decode(const char *rs, const char *re, char *out, size_t cap)
{
    size_t n = 0;
    int sq = 0, dq = 0, trunc = 0;
    for (const char *q = rs; q < re; q++) {
        char c = *q;
        if (sq) {
            if (c == '\'') { sq = 0; continue; }
        } else if (dq) {
            if (c == '"') { dq = 0; continue; }
            if (c == '\\' && q + 1 < re && strchr("$`\"\\\n", q[1])) {
                q++;
                c = *q;
                if (c == '\n') continue;
            }
        } else if (c == '\'') { sq = 1; continue; }
        else if (c == '"') { dq = 1; continue; }
        else if (c == '\\' && q + 1 < re) {
            q++;
            c = *q;
            if (c == '\n') continue;
        }
        if (n + 1 < cap) out[n++] = c;
        else trunc = 1;
    }
    out[n] = '\0';
    return trunc;
}

/* One option value or statement, applied to the accumulator. */
static void db_apply(DbAcc *a, DbKind kind, const DbOpt *o, const char *val, size_t off,
                     const char *rs, const char *re, int val_trunc)
{
    const char *why = "";
    char dec[DB_WORD_MAX];
    db_note_unsafe(a, rs, re);
    if (o->kind == OP_STMT || o->kind == OP_INIT) {
        /* The statement as the shell passes it, backslashes kept as bash keeps them. */
        if (db_decode(rs, re, dec, sizeof dec)) val_trunc = 1;
        if (strlen(dec) >= off) val = dec + off;
    }
    switch (o->kind) {
    case OP_HELP: a->have_help = 1; break;
    case OP_RMODE: a->have_mode = 1; break;
    case OP_STMT:
        a->n_stmt++;
        if (val_trunc) { a->trunc = 1; break; }
        if (kind == DBK_MONGO) {
            CmdSafetyLevel l = db_mongo_level(val, rs, re, &why);
            db_raise(a, l, why);
        } else {
            CmdSafetyLevel l = db_sql_level(kind, val, rs, re, &why);
            db_raise(a, l, why);
        }
        break;
    case OP_HOST: break;
    case OP_URI:
        db_raise(a, CMD_UNKNOWN, "connects with a connection string");
        break;
    case OP_SOCK: db_raise(a, CMD_UNKNOWN, "connects through a socket path"); break;
    case OP_DBNAME: db_psql_dbname(a, val); break;
    case OP_OUT:
        if (val[0] == '|') db_raise(a, CMD_CRITICAL, "pipes output to a command");
        else db_raise(a, CMD_WRITE, "writes output to a file");
        break;
    case OP_WFILE: db_raise(a, CMD_WRITE, "reads or writes a file"); break;
    case OP_WFLAG: db_raise(a, CMD_WRITE, "a mode that writes or reads statements from stdin"); break;
    case OP_CRIT: db_raise(a, CMD_CRITICAL, "runs a program"); break;
    case OP_INIT: {
        CmdSafetyLevel l = db_sql_level(kind, val, rs, re, &why);
        if (l < CMD_WRITE) { l = CMD_WRITE; why = "runs a statement before the one given"; }
        db_raise(a, l, why);
        break;
    }
    case OP_SETVAR: {
        const char *q = val;
        int ok = isalpha((unsigned char)*q) || *q == '_';
        while (db_ident_char(*q)) q++;
        if (*q == '=') {
            q++;
            while (db_ident_char(*q) || *q == '.' || *q == ',' || *q == ':' || *q == '-') q++;
        }
        if (!ok || *q) db_raise(a, CMD_WRITE, "sets a variable to something unusual");
        break;
    }
    case OP_PSET: {
        static const char *const names[] = {
            "format", "border", "expanded", "null", "fieldsep", "recordsep", "tuples_only",
            "footer", "title", "tableattr", "columns", "numericlocale", "linestyle",
            "unicode_border_linestyle", NULL
        };
        size_t nl = strcspn(val, "=");
        int ok = 0;
        for (int i = 0; names[i]; i++)
            if (strlen(names[i]) == nl && memcmp(names[i], val, nl) == 0) ok = 1;
        if (!ok) db_raise(a, CMD_WRITE, "sets a print option that is not on the allow-list");
        break;
    }
    default: break;
    }
}

static int db_opt_has_value(int k)
{
    return k == OP_VAL || k == OP_STMT || k == OP_HOST || k == OP_URI || k == OP_SOCK ||
           k == OP_DBNAME || k == OP_OUT || k == OP_WFILE || k == OP_INIT || k == OP_CRIT ||
           k == OP_SETVAR || k == OP_PSET;
}

static __attribute__((noinline)) CmdSafetyLevel scan_db_cli_args(const char *base, size_t bl, const char *p,
                                       const char *end, const char **why)
{
    DbKind kind;
    const DbOpt *tab;
    int cluster = 0;
    if (tok_eq_ci(base, bl, "psql")) { kind = DBK_PSQL; tab = db_psql_opts; cluster = 1; }
    else if (tok_eq_ci(base, bl, "sqlite3")) { kind = DBK_SQLITE; tab = db_sqlite_opts; }
    else if (tok_eq_ci(base, bl, "redis-cli") || tok_eq_ci(base, bl, "valkey-cli")) {
        kind = DBK_REDIS; tab = db_redis_opts;
    } else if (tok_eq_ci(base, bl, "mongo") || tok_eq_ci(base, bl, "mongosh")) {
        kind = DBK_MONGO; tab = db_mongo_opts;
    } else { kind = DBK_MYSQL; tab = db_mysql_opts; cluster = 1; }

    DbAcc a = { CMD_READ, "", 0, 0, 0, 0 };
    int positional = 0, after_dd = 0;
    char verb[128], sub[128], sub2[128];
    int have_verb = 0;
    char w[DB_WORD_MAX], v[DB_WORD_MAX];
    int tr;
    const char *rs, *re;
    verb[0] = sub[0] = sub2[0] = '\0';

    if (seg_piped_in) db_raise(&a, CMD_WRITE, "reads statements piped in");
    if (db_has_stdin_redirect(p, end)) db_raise(&a, CMD_WRITE, "runs a script from stdin");

    while (next_shell_word(&p, end, w, sizeof w, &tr, &rs, &re)) {
        if (tr) { a.trunc = 1; continue; }
        if (!after_dd && strcmp(w, "--") == 0) { after_dd = 1; continue; }
        if (!after_dd && w[0] == '-' && w[1] &&
            !(kind == DBK_REDIS && positional > 0 && (isdigit((unsigned char)w[1])))) {
            const DbOpt *o = NULL;
            const char *eq = NULL;
            size_t nl;
            if (cluster && w[1] != '-') {
                /* "-sNe": letters in turn; the first that takes a value
                 * keeps the rest of the word, or the next word, for it. */
                for (size_t i = 1; w[i]; i++) {
                    char key[3] = { '-', w[i], '\0' };
                    o = db_opt_find(tab, key, 2, 0);
                    if (!o) {
                        db_raise(&a, CMD_WRITE, "an option outside the known-safe set");
                        db_note_unsafe(&a, rs, re);
                        break;
                    }
                    if (o->kind == OP_HELP) { a.have_help = 1; continue; }
                    if (o->kind == OP_PASS) break;   /* the rest of the word is the password */
                    if (!db_opt_has_value(o->kind)) {
                        if (o->kind == OP_WFLAG) db_raise(&a, CMD_WRITE, "a mode that writes or reads statements from stdin");
                        if (o->kind == OP_RMODE) a.have_mode = 1;
                        continue;
                    }
                    const char *val = w + i + 1;
                    const char *vrs = rs, *vre = re;
                    size_t voff = i + 1;
                    int vt = 0;
                    if (!*val) {
                        int t2;
                        voff = 0;
                        if (next_shell_word(&p, end, v, sizeof v, &t2, &vrs, &vre)) { val = v; vt = t2; }
                        else val = "";
                    }
                    db_apply(&a, kind, o, val, voff, vrs, vre, vt);
                    break;
                }
                continue;
            }
            eq = strchr(w, '=');
            nl = eq ? (size_t)(eq - w) : strlen(w);
            if (w[1] != '-' && kind == DBK_SQLITE) o = db_opt_find(tab, w, nl, 0);
            else if (w[1] == '-' && kind == DBK_SQLITE) o = db_opt_find(tab, w + 1, nl - 1, 0);
            else o = db_opt_find(tab, w, nl, w[1] == '-');
            if (!o) {
                db_raise(&a, CMD_WRITE, "an option outside the known-safe set");
                db_note_unsafe(&a, rs, re);
                continue;
            }
            if (o->kind == OP_WFLAG) { db_raise(&a, CMD_WRITE, "a mode that writes or reads statements from stdin"); continue; }
            if (!db_opt_has_value(o->kind)) {
                if (o->kind == OP_HELP) a.have_help = 1;
                else if (o->kind == OP_RMODE) a.have_mode = 1;
                continue;
            }
            const char *val = eq ? eq + 1 : NULL;
            const char *vrs = rs, *vre = re;
            size_t voff = eq ? nl + 1 : 0;
            int vt = 0;
            if (!val) {
                int t2;
                const char *save = p;
                if (next_shell_word(&p, end, v, sizeof v, &t2, &vrs, &vre)) {
                    /* mongosh's parser does not give an option a value that
                     * starts with '-': "--username --host=x" sets two options. */
                    if (kind == DBK_MONGO && v[0] == '-' && v[1]) { p = save; val = ""; vrs = vre = rs; }
                    else { val = v; vt = t2; }
                }
                else val = "";
            }
            db_apply(&a, kind, o, val, voff, vrs, vre, vt);
            continue;
        }
        /* A positional word. */
        positional++;
        db_note_unsafe(&a, rs, re);
        switch (kind) {
        case DBK_MYSQL:
            if (!db_plain_name(w)) db_raise(&a, CMD_UNKNOWN, "a database name that is not plain");
            break;
        case DBK_PSQL:
            if (positional == 1) db_psql_dbname(&a, w);
            else if (!db_plain_name(w)) db_raise(&a, CMD_UNKNOWN, "a user name that is not plain");
            break;
        case DBK_SQLITE:
            if (positional == 1) {
                if (!db_plain_name(w) && strcmp(w, ":memory:") != 0)
                    db_raise(&a, CMD_UNKNOWN, "a database file name that is not plain");
            } else {
                DbOpt stmt = { "(statement)", OP_STMT };
                db_apply(&a, kind, &stmt, w, 0, rs, re, 0);
            }
            break;
        case DBK_REDIS:
            if (positional == 1) { db_copy(verb, sizeof verb, w); have_verb = 1; }
            else {
                if (positional == 2) db_copy(sub, sizeof sub, w);
                if (positional == 3) db_copy(sub2, sizeof sub2, w);
                if (positional >= 4 && tok_eq_ci(verb, strlen(verb), "config") &&
                    tok_eq_ci(sub, strlen(sub), "get") && db_redis_cfg_secret(w))
                    sens_note("reads credentials");
                if (!db_redis_plain_arg(w)) db_raise(&a, CMD_UNKNOWN, "an argument that is not plain");
            }
            break;
        case DBK_MONGO: {
            size_t wl = strlen(w);
            if (positional > 1 || (wl > 3 && strcmp(w + wl - 3, ".js") == 0))
                db_raise(&a, CMD_WRITE, "runs a script file");   /* every word after the first */
            else if (!db_plain_name(w) || strchr(w, '/') || strchr(w, ':') || strchr(w, '.')) {
                db_raise(&a, CMD_UNKNOWN, "connects to another host");
            }
            break;
        }
        }
    }
    if (kind == DBK_REDIS && have_verb) {
        const char *rw = "";
        CmdSafetyLevel l = db_redis_level(verb, sub, sub2, &rw);
        a.n_stmt++;
        db_raise(&a, l, rw);
    }
    if (a.trunc) db_raise(&a, CMD_WRITE, "arguments too long to check");
    if (a.n_stmt > 1)
        db_raise(&a, CMD_WRITE, kind == DBK_MONGO ? "more than one script" : "more than one SQL statement");
    if (a.n_stmt == 0 && !a.have_help && !a.have_mode)
        db_raise(&a, CMD_UNKNOWN, "opens a session or reads statements from stdin");
    *why = a.why;
    return a.level;
}

/* ----- Flag-and-argument hardening helpers -----
 * A command that is only READ because it matched an allow-list entry (the
 * subcommand tables above, or linux_read_cmds below) must not stay READ
 * when a flag or argument on the same line writes a file, sends data,
 * changes state or runs another program. These helpers classify individual
 * flags/tokens for that purpose; classify_linux_segment() calls them before
 * any rule that would otherwise return READ for the command in question. */

static CmdSafetyLevel classify_linux_segment(const char *seg, size_t seg_len,
                                              char *reason_buf, size_t reason_buf_size);

/* ----- Flag allow-lists -----
 * A command that is READ only because it is allow-listed stays READ only
 * while every flag on the line is one known not to write, upload, delete or
 * run another program. Each such command lists those flags in a FlagSpec;
 * any other flag -- including an abbreviated long option, which getopt_long
 * and git accept ("--o=F" for "--output=F") and an attached short value on
 * a letter that is not listed ("-PX", "-oF") -- makes the segment at least
 * UNKNOWN, or WRITE when it is (or abbreviates) one known to write. */

typedef struct {
    const char *name;   /* "--name" */
    int val;            /* LV_NONE, LV_OPT (only as "=value"), LV_REQ */
} LongOpt;

enum { LV_NONE = 0, LV_OPT = 1, LV_REQ = 2 };

typedef struct {
    const char *short_noval;   /* letters that take no value */
    const char *short_val;     /* letters whose value is the rest of the word or the next word */
    const char *short_optval;  /* letters whose optional value is the rest of the word */
    const char *short_write;   /* letters known to write: WRITE */
    int short_digits;          /* "-5" (a count) is allowed */
    const LongOpt *longs;      /* allowed long options, {NULL,0}-terminated */
    const char *const *long_write; /* long options known to write: exact or abbreviated -> WRITE */
    int long_no_separate;      /* LV_REQ values only as "--name=value" (git's revision options) */
} FlagSpec;

static int long_in_write_list(const char *name, size_t nlen, const char *const *list)
{
    if (!list || nlen < 3) return 0;          /* "--" plus at least one letter */
    for (int i = 0; list[i]; i++) {
        size_t l = strlen(list[i]);
        if (nlen <= l && memcmp(name, list[i], nlen) == 0) return 1;
    }
    return 0;
}

/* Classifies one argument word against fs. Returns 1 when the word is an
 * operand (not a flag) and 0 when it was a flag (its level folded into
 * *level). A separate value word is consumed from *scan. "--" sets
 * *operands_only. */
static int flag_word(const FlagSpec *fs, const char *ts, size_t tl, const char **scan,
                     CmdSafetyLevel *level, int *operands_only)
{
    if (*operands_only) return 1;
    if (tok_has_active_expansion(ts, tl)) {
        if (*level < CMD_UNKNOWN) *level = CMD_UNKNOWN;
    }
    if (tok_is_obscured_flag(ts, tl)) {
        if (*level < CMD_UNKNOWN) *level = CMD_UNKNOWN;
        return 0;
    }
    if (tl < 2 || ts[0] != '-') return 1;     /* operand, or "-" (stdin) */
    if (tl == 2 && ts[1] == '-') { *operands_only = 1; return 0; }

    if (ts[1] == '-') {
        size_t nlen = 0;
        while (nlen < tl && ts[nlen] != '=') nlen++;
        int has_eq = nlen < tl;
        if (fs->longs) {
            for (int i = 0; fs->longs[i].name; i++) {
                const LongOpt *lo = &fs->longs[i];
                if (strlen(lo->name) != nlen || memcmp(ts, lo->name, nlen) != 0) continue;
                if (has_eq && lo->val == LV_NONE) break;          /* value on a no-value flag */
                if (!has_eq && lo->val == LV_REQ && !fs->long_no_separate) {
                    const char *v; size_t vl;
                    (void)next_token(scan, &v, &vl);
                }
                return 0;
            }
        }
        if (long_in_write_list(ts, nlen, fs->long_write)) {
            if (*level < CMD_WRITE) *level = CMD_WRITE;
        } else if (*level < CMD_UNKNOWN) {
            *level = CMD_UNKNOWN;
        }
        return 0;
    }

    for (size_t i = 1; i < tl; i++) {
        char c = ts[i];
        if (fs->short_write && strchr(fs->short_write, c)) {
            if (*level < CMD_WRITE) *level = CMD_WRITE;
            return 0;
        }
        if (fs->short_noval && strchr(fs->short_noval, c)) continue;
        if (fs->short_digits && c >= '0' && c <= '9') continue;
        if (fs->short_optval && strchr(fs->short_optval, c)) return 0;
        if (fs->short_val && strchr(fs->short_val, c)) {
            if (i + 1 == tl) {
                const char *v; size_t vl;
                (void)next_token(scan, &v, &vl);
            }
            return 0;
        }
        if (*level < CMD_UNKNOWN) *level = CMD_UNKNOWN;
        return 0;
    }
    return 0;
}

/* Every word from p to the end of the segment against fs. *operands gets
 * the number of operand words (may be NULL). */
static CmdSafetyLevel flag_scan(const FlagSpec *fs, const char *p, int *operands)
{
    CmdSafetyLevel level = CMD_READ;
    int only = 0, n = 0;
    const char *ts;
    size_t tl;
    while (next_token(&p, &ts, &tl)) {
        if (flag_word(fs, ts, tl, &p, &level, &only)) n++;
    }
    if (operands) *operands = n;
    return level;
}

/* ----- sed: -i in any spelling, and a script that writes (w/W command,
 * s///w or s///e) or reads from a file (-f/--file). ----- */

static int sed_is_safe_long_flag(const char *tok, size_t len)
{
    static const char *safe[] = {
        "--quiet", "--silent", "--expression", "--regexp-extended",
        "--separate", "--null-data", "--unbuffered", "--posix",
        "--debug", "--sandbox", NULL
    };
    for (int i = 0; safe[i]; i++) {
        size_t slen = strlen(safe[i]);
        if (len == slen && memcmp(tok, safe[i], slen) == 0) return 1;
    }
    return 0;
}

/* Reads the next shell word at *pp, up to end, with POSIX quoting: '...'
 * is literal, "..." and a bare backslash escape the next character. Stops
 * at unquoted whitespace or an unquoted | ; & < >. Writes the unquoted text
 * to out (NUL-terminated; *truncated set when it did not fit) and the raw
 * span to raw_start and raw_end. Returns 0 when no word remains. Unlike
 * next_token(), an escaped or quoted ';' (find's "\;" terminator) is part
 * of a word, so a scan does not stop there. */
static int next_shell_word(const char **pp, const char *end,
                           char *out, size_t out_size, int *truncated,
                           const char **raw_start, const char **raw_end)
{
    const char *p = *pp;
    size_t n = 0;
    int in_sq = 0, in_dq = 0;
    int pwsh = (tok_mode == QMODE_PWSH);
    char esc = pwsh ? '`' : '\\';

    *truncated = 0;
    for (;;) {
        while (p < end && (*p == ' ' || *p == '\t')) p++;
        if (p >= end) { *pp = p; return 0; }
        const char *r = redirect_op_end(p, end);
        if (!r) break;
        while (r < end && (*r == ' ' || *r == '\t')) r++;
        p = (r < end && !is_shell_meta(*r)) ? word_end(r, end) : r;
    }
    if (*p == '|' || *p == ';' || *p == '&') {
        *pp = p;
        return 0;
    }
    *raw_start = p;
    while (p < end) {
        char c = *p;
        int tq = pwsh ? pwsh_typo_quote(p, end) : 0;
        if (in_sq) {
            if (tq == 1) { p += 3; in_sq = 0; continue; }
            p++;
            if (c == '\'') { in_sq = 0; continue; }
        } else if (in_dq) {
            if (tq == 2) { p += 3; in_dq = 0; continue; }
            p++;
            if (c == '"') { in_dq = 0; continue; }
            if (c == esc && p < end) c = *p++;
        } else {
            if (c == ' ' || c == '\t' || c == '|' || c == ';' || c == '&' ||
                c == '<' || c == '>')
                break;
            if (tq) { p += 3; if (tq == 1) in_sq = 1; else in_dq = 1; continue; }
            p++;
            if (c == '\'') { in_sq = 1; continue; }
            if (c == '"')  { in_dq = 1; continue; }
            if (c == esc && p < end) c = *p++;
        }
        if (n + 1 < out_size) out[n++] = c;
        else *truncated = 1;
    }
    out[n] = '\0';
    *raw_end = p;
    *pp = p;
    return 1;
}

/* Level of one sed script (already unquoted): WRITE for a w/W command or
 * an s///w flag, at least UNKNOWN for an e command or an s///e flag. Every
 * command's address is skipped first, so "1w F", "/x/w F" and "$W F" are
 * seen. Parsing errs towards finding a command: anything that is not an s
 * or y command runs to the next ';' or newline, so a w/e hidden after a
 * ';' in text a real sed would treat as an argument still counts. */
/* Skips a regex body up to (not past) its delimiter d. With brackets set,
 * a bracket expression "[...]" is skipped whole, so a delimiter inside it
 * ("[/]") does not end the regex -- what GNU sed does. Returns NULL when
 * the delimiter never comes. */
static const char *sed_skip_regex(const char *p, char d, int brackets)
{
    while (*p && *p != d) {
        if (*p == '\\' && p[1]) { p += 2; continue; }
        if (brackets && *p == '[') {
            const char *q = p + 1;
            if (*q == '^') q++;
            if (*q == ']') q++;              /* a leading ']' is literal */
            while (*q && *q != ']') {
                if (*q == '[' && (q[1] == ':' || q[1] == '.' || q[1] == '=')) {
                    char k = q[1];
                    q += 2;
                    while (*q && !(*q == k && q[1] == ']')) q++;
                    if (*q) q += 2;
                    continue;
                }
                q++;
            }
            if (!*q) return NULL;
            p = q + 1;
            continue;
        }
        p++;
    }
    return *p ? p : NULL;
}

/* One reading of the script: brackets says whether bracket expressions
 * hide the delimiter. Anything left unparsed -- an address, regex or s/y
 * command that never closes -- is UNKNOWN: a w, W or e may be in it. */
static CmdSafetyLevel sed_script_level_read(const char *s, int brackets)
{
    CmdSafetyLevel level = CMD_READ;
    const char *p = s;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == '\n' || *p == ';') p++;
        if (!*p) break;

        /* Address: line numbers, $, ranges, steps, negation, /re/ and
         * \cREc with optional I/M modifiers. */
        for (;;) {
            if (*p == '/' || (*p == '\\' && p[1])) {
                char d = '/';
                if (*p == '\\') { d = p[1]; p++; }
                p++;
                p = sed_skip_regex(p, d, brackets);
                if (!p) return CMD_UNKNOWN;
                p++;
                while (*p == 'I' || *p == 'M') p++;
                continue;
            }
            if ((*p >= '0' && *p <= '9') || *p == '$' || *p == ',' ||
                *p == '~' || *p == '!' || *p == '+' || *p == ' ' || *p == '\t') {
                p++;
                continue;
            }
            break;
        }
        if (!*p) break;

        char c = *p++;
        if (c == 'w' || c == 'W') return CMD_WRITE;
        if (c == '{' || c == '}') continue;
        if (c == '#') {
            while (*p && *p != '\n') p++;
            continue;
        }
        if (c == 'e') {
            if (level < CMD_UNKNOWN) level = CMD_UNKNOWN;
        } else if (c == 's' || c == 'y') {
            char d = *p;
            if (!d || d == '\n' || d == '\\') return CMD_UNKNOWN;
            p++;
            /* The pattern (brackets apply only to an s regex), then the
             * replacement or y target, which has no bracket syntax. */
            p = sed_skip_regex(p, d, brackets && c == 's');
            if (!p) return CMD_UNKNOWN;
            p = sed_skip_regex(p + 1, d, 0);
            if (!p) return CMD_UNKNOWN;
            p++;
            if (c == 's') {
                while (*p && *p != ';' && *p != '\n' && *p != '}' &&
                       *p != ' ' && *p != '\t') {
                    if (*p == 'w') return CMD_WRITE;
                    if (*p == 'e' && level < CMD_UNKNOWN) level = CMD_UNKNOWN;
                    p++;
                }
            }
            continue;
        }
        while (*p && *p != ';' && *p != '\n') p++;
    }
    return level;
}

/* Bracket expressions are read both ways -- as GNU sed does (a delimiter
 * inside "[...]" is literal) and as a plain character scan -- and the
 * worse reading wins, so neither parse can hide a w/W/e from the other. */
static CmdSafetyLevel sed_script_level(const char *s)
{
    CmdSafetyLevel a = sed_script_level_read(s, 1);
    CmdSafetyLevel b = sed_script_level_read(s, 0);
    return a > b ? a : b;
}

/* ----- curl: flags that write, send data, or run/leak something, against
 * an explicit known-safe allow-list. ----- */

static int curl_value_is_devnull_or_dash(const char *v, size_t vlen)
{
    return v != NULL && (tok_eq(v, vlen, "-") || tok_eq(v, vlen, "/dev/null"));
}

static int curl_method_is_safe(const char *v, size_t vlen)
{
    return v != NULL && (tok_eq_ci(v, vlen, "GET") || tok_eq_ci(v, vlen, "HEAD"));
}

/* ----- find: the -exec/-execdir/-ok/-okdir sub-command, run through the
 * ordinary Linux classifier recursively. ----- */

static const char *find_takes_value_primaries[] = {
    "-name", "-iname", "-path", "-ipath", "-wholename", "-iwholename",
    "-regex", "-iregex", "-regextype", "-type", "-xtype", "-size", "-perm",
    "-user", "-group", "-uid", "-gid", "-links", "-inum", "-samefile",
    "-newer", "-anewer", "-cnewer", "-mtime", "-mmin", "-atime", "-amin",
    "-ctime", "-cmin", "-used", "-maxdepth", "-mindepth", "-fstype",
    "-lname", "-ilname", "-printf", "-D", NULL
};

static const char *find_novalue_primaries[] = {
    "-empty", "-nouser", "-nogroup", "-daystart", "-depth",
    "-mount", "-xdev", "-noleaf", "-follow", "-readable", "-writable",
    "-executable", "-print", "-print0", "-ls", "-prune", "-quit", "-true",
    "-false", "-not", "-and", "-or", "-a", "-o", "-H", "-L", "-P", NULL
};

static int find_primary_is_allowed(const char *tok, size_t len, int *takes_value)
{
    *takes_value = 0;
    if (tok_prefix(tok, len, "-newer")) { *takes_value = 1; return 1; }
    if (tok_prefix(tok, len, "-O")) return 1; /* -O0.. -O3 */
    if (tok_in_list(tok, len, find_takes_value_primaries)) { *takes_value = 1; return 1; }
    if (tok_in_list(tok, len, find_novalue_primaries)) return 1;
    return 0;
}

/* ----- Wrappers: env/nice/nohup/timeout/command/exec (and cheaply
 * time/stdbuf/ionice/setsid) peel their own options/arguments and hand the
 * rest to classify_linux_segment() recursively. ----- */

static int is_wrapper_cmd(const char *tok, size_t len)
{
    /* "exec" is deliberately not a wrapper here: it replaces the current
     * shell process rather than running the command alongside it, so
     * "exec CMD" is at least UNKNOWN, not whatever CMD alone would be (it
     * still counts as a wrapper for scan_pipe_target()'s narrower purpose
     * via tok_is_pipe_wrapper(), which is unaffected by this list). */
    static const char *wrappers[] = {
        "env", "nice", "nohup", "timeout", "command",
        "time", "stdbuf", "ionice", "setsid", NULL
    };
    return tok_in_list(tok, len, wrappers);
}

/* ----- Flag allow-lists of the READ commands -----
 * The commands below have at least one flag that writes a file, changes
 * system state or runs another program, so they are READ only with the
 * flags listed here. The other entries of linux_read_cmds (ls, cat, grep,
 * head, tail, wc, cut, tr, ps, df, du, ...) take any flag: no documented
 * flag of theirs writes, uploads, deletes or runs another program. */

static const LongOpt sort_longs[] = {
    { "--ignore-leading-blanks", LV_NONE }, { "--dictionary-order", LV_NONE },
    { "--ignore-case", LV_NONE }, { "--general-numeric-sort", LV_NONE },
    { "--ignore-nonprinting", LV_NONE }, { "--month-sort", LV_NONE },
    { "--human-numeric-sort", LV_NONE }, { "--numeric-sort", LV_NONE },
    { "--random-sort", LV_NONE }, { "--reverse", LV_NONE },
    { "--version-sort", LV_NONE }, { "--check", LV_OPT }, { "--merge", LV_NONE },
    { "--stable", LV_NONE }, { "--unique", LV_NONE }, { "--zero-terminated", LV_NONE },
    { "--debug", LV_NONE }, { "--help", LV_NONE }, { "--version", LV_NONE },
    { "--sort", LV_REQ }, { "--key", LV_REQ }, { "--field-separator", LV_REQ },
    { "--buffer-size", LV_REQ }, { "--temporary-directory", LV_REQ },
    { "--parallel", LV_REQ }, { "--batch-size", LV_REQ }, { "--random-source", LV_REQ },
    { "--files0-from", LV_REQ },
    { NULL, 0 }
};
static const char *const sort_long_write[] = { "--output", NULL };
static const FlagSpec sort_spec = {
    "bdfghiMnRrVcCsumz", "ktST", NULL, "o", 0, sort_longs, sort_long_write, 0
};

static const LongOpt uniq_longs[] = {
    { "--count", LV_NONE }, { "--repeated", LV_NONE }, { "--all-repeated", LV_OPT },
    { "--group", LV_OPT }, { "--ignore-case", LV_NONE }, { "--unique", LV_NONE },
    { "--zero-terminated", LV_NONE }, { "--help", LV_NONE }, { "--version", LV_NONE },
    { "--skip-fields", LV_REQ }, { "--skip-chars", LV_REQ }, { "--check-chars", LV_REQ },
    { NULL, 0 }
};
static const FlagSpec uniq_spec = {
    "cdDiuz", "fsw", NULL, NULL, 1, uniq_longs, NULL, 0
};

static const LongOpt man_longs[] = {
    { "--all", LV_NONE }, { "--whatis", LV_NONE }, { "--apropos", LV_NONE },
    { "--where", LV_NONE }, { "--path", LV_NONE }, { "--location", LV_NONE },
    { "--where-cat", LV_NONE }, { "--location-cat", LV_NONE },
    { "--ignore-case", LV_NONE }, { "--match-case", LV_NONE }, { "--regex", LV_NONE },
    { "--wildcard", LV_NONE }, { "--names-only", LV_NONE },
    { "--global-apropos", LV_NONE }, { "--help", LV_NONE }, { "--version", LV_NONE },
    { "--usage", LV_NONE }, { "--no-hyphenation", LV_NONE },
    { "--no-justification", LV_NONE }, { "--no-subpages", LV_NONE },
    { "--sections", LV_REQ }, { "--manpath", LV_REQ }, { "--locale", LV_REQ },
    { "--systems", LV_REQ }, { "--extension", LV_REQ }, { "--encoding", LV_REQ },
    { NULL, 0 }
};
static const FlagSpec man_spec = {
    "afkKwWiIhV", "sSMLmeER", NULL, NULL, 0, man_longs, NULL, 0
};

static const LongOpt less_longs[] = {
    { "--LINE-NUMBERS", LV_NONE }, { "--line-numbers", LV_NONE },
    { "--chop-long-lines", LV_NONE }, { "--RAW-CONTROL-CHARS", LV_NONE },
    { "--raw-control-chars", LV_NONE }, { "--ignore-case", LV_NONE },
    { "--IGNORE-CASE", LV_NONE }, { "--quit-if-one-screen", LV_NONE },
    { "--no-init", LV_NONE }, { "--long-prompt", LV_NONE }, { "--quiet", LV_NONE },
    { "--QUIET", LV_NONE }, { "--silent", LV_NONE }, { "--SILENT", LV_NONE },
    { "--squeeze-blank-lines", LV_NONE }, { "--follow-name", LV_NONE },
    { "--mouse", LV_NONE }, { "--status-column", LV_NONE }, { "--incsearch", LV_NONE },
    { "--use-color", LV_NONE }, { "--no-lessopen", LV_NONE }, { "--quit-at-eof", LV_NONE },
    { "--QUIT-AT-EOF", LV_NONE }, { "--hilite-search", LV_NONE },
    { "--HILITE-SEARCH", LV_NONE }, { "--hilite-unread", LV_NONE },
    { "--HILITE-UNREAD", LV_NONE }, { "--search-skip-screen", LV_NONE },
    { "--tilde", LV_NONE }, { "--no-keypad", LV_NONE }, { "--help", LV_NONE },
    { "--version", LV_NONE }, { "--wordwrap", LV_NONE },
    { "--tabs", LV_REQ }, { "--pattern", LV_REQ }, { "--prompt", LV_REQ },
    { "--jump-target", LV_REQ }, { "--header", LV_REQ }, { "--shift", LV_REQ },
    { "--window", LV_REQ }, { "--max-back-scroll", LV_REQ },
    { "--max-forw-scroll", LV_REQ },
    { NULL, 0 }
};
static const char *const less_long_write[] = { "--log-file", "--LOG-FILE", NULL };
static const FlagSpec less_spec = {
    "NnSRrIiFXMmsqQeEfgGJKLwWacCBuUV~", "xzyhbjpPtT", NULL, "oO", 0,
    less_longs, less_long_write, 0
};

static const LongOpt rg_longs[] = {
    { "--ignore-case", LV_NONE }, { "--smart-case", LV_NONE },
    { "--case-sensitive", LV_NONE }, { "--word-regexp", LV_NONE },
    { "--line-regexp", LV_NONE }, { "--invert-match", LV_NONE },
    { "--line-number", LV_NONE }, { "--no-line-number", LV_NONE },
    { "--files-with-matches", LV_NONE }, { "--files-without-match", LV_NONE },
    { "--count", LV_NONE }, { "--count-matches", LV_NONE },
    { "--fixed-strings", LV_NONE }, { "--hidden", LV_NONE }, { "--no-ignore", LV_NONE },
    { "--no-ignore-vcs", LV_NONE }, { "--files", LV_NONE }, { "--type-list", LV_NONE },
    { "--json", LV_NONE }, { "--vimgrep", LV_NONE }, { "--no-heading", LV_NONE },
    { "--heading", LV_NONE }, { "--column", LV_NONE }, { "--no-column", LV_NONE },
    { "--only-matching", LV_NONE }, { "--multiline", LV_NONE },
    { "--multiline-dotall", LV_NONE }, { "--pcre2", LV_NONE }, { "--follow", LV_NONE },
    { "--trim", LV_NONE }, { "--stats", LV_NONE }, { "--pretty", LV_NONE },
    { "--no-messages", LV_NONE }, { "--quiet", LV_NONE }, { "--text", LV_NONE },
    { "--null", LV_NONE }, { "--no-filename", LV_NONE }, { "--with-filename", LV_NONE },
    { "--search-zip", LV_NONE }, { "--debug", LV_NONE }, { "--help", LV_NONE },
    { "--version", LV_NONE }, { "--unrestricted", LV_NONE }, { "--binary", LV_NONE },
    { "--no-config", LV_NONE }, { "--sort-files", LV_NONE }, { "--byte-offset", LV_NONE },
    { "--passthru", LV_NONE }, { "--no-unicode", LV_NONE }, { "--crlf", LV_NONE },
    { "--color", LV_REQ }, { "--colors", LV_REQ }, { "--sort", LV_REQ },
    { "--sortr", LV_REQ }, { "--max-depth", LV_REQ }, { "--glob", LV_REQ },
    { "--iglob", LV_REQ }, { "--type", LV_REQ }, { "--type-not", LV_REQ },
    { "--context", LV_REQ }, { "--after-context", LV_REQ },
    { "--before-context", LV_REQ }, { "--max-count", LV_REQ },
    { "--max-columns", LV_REQ }, { "--replace", LV_REQ }, { "--regexp", LV_REQ },
    { "--file", LV_REQ }, { "--pre-glob", LV_REQ }, { "--threads", LV_REQ },
    { "--encoding", LV_REQ }, { "--ignore-file", LV_REQ }, { "--type-add", LV_REQ },
    { "--max-filesize", LV_REQ }, { "--path-separator", LV_REQ },
    { NULL, 0 }
};
static const FlagSpec rg_spec = {
    "iSswxvnNlcFLHIopzUPaq0hVu", "CABgtTefmMjrEd", NULL, NULL, 0, rg_longs, NULL, 0
};

static const LongOpt tree_longs[] = {
    { "--gitignore", LV_NONE }, { "--ignore-case", LV_NONE }, { "--matchdirs", LV_NONE },
    { "--metafirst", LV_NONE }, { "--prune", LV_NONE }, { "--info", LV_NONE },
    { "--noreport", LV_NONE }, { "--dirsfirst", LV_NONE }, { "--filesfirst", LV_NONE },
    { "--si", LV_NONE }, { "--du", LV_NONE }, { "--inodes", LV_NONE },
    { "--device", LV_NONE }, { "--nolinks", LV_NONE }, { "--help", LV_NONE },
    { "--version", LV_NONE },
    { "--charset", LV_REQ }, { "--filelimit", LV_REQ }, { "--timefmt", LV_REQ },
    { "--sort", LV_REQ },
    { NULL, 0 }
};
/* "R" removed from the allowed no-value flags (round-3 review): it was
 * never a reviewed-safe tree option and now falls through to the UNKNOWN
 * default like any other unlisted flag. */
static const FlagSpec tree_spec = {
    "adlfxqNQpugshDFvtcUriASnCXJ", "LPIHT", NULL, "o", 0, tree_longs, NULL, 0
};

static const LongOpt sar_longs[] = {
    { "--human", LV_NONE }, { "--pretty", LV_NONE }, { "--help", LV_NONE },
    { "--dev", LV_REQ }, { "--fs", LV_REQ }, { "--iface", LV_REQ },
    { "--dec", LV_REQ },
    { NULL, 0 }
};
static const FlagSpec sar_spec = {
    "ABbCdFHhpqRrStuvWwyzx", "IijmnPseEf", NULL, "o", 0, sar_longs, NULL, 0
};

static const LongOpt dmidecode_longs[] = {
    { "--quiet", LV_NONE }, { "--dump", LV_NONE }, { "--no-sysfs", LV_NONE },
    { "--no-quirks", LV_NONE }, { "--help", LV_NONE }, { "--version", LV_NONE },
    { "--dev-mem", LV_REQ }, { "--string", LV_REQ }, { "--type", LV_REQ },
    { "--handle", LV_REQ }, { "--from-dump", LV_REQ }, { "--oem-string", LV_REQ },
    { NULL, 0 }
};
static const char *const dmidecode_long_write[] = { "--dump-bin", NULL };
static const FlagSpec dmidecode_spec = {
    "quhV", "dstH", NULL, NULL, 0, dmidecode_longs, dmidecode_long_write, 0
};

static const LongOpt file_longs[] = {
    { "--mime", LV_NONE }, { "--mime-type", LV_NONE }, { "--mime-encoding", LV_NONE },
    { "--brief", LV_NONE }, { "--extension", LV_NONE }, { "--apple", LV_NONE },
    { "--keep-going", LV_NONE }, { "--no-dereference", LV_NONE },
    { "--dereference", LV_NONE }, { "--raw", LV_NONE }, { "--special-files", LV_NONE },
    { "--uncompress", LV_NONE }, { "--uncompress-noreport", LV_NONE },
    { "--no-pad", LV_NONE }, { "--no-buffer", LV_NONE }, { "--print0", LV_NONE },
    { "--preserve-date", LV_NONE }, { "--help", LV_NONE }, { "--version", LV_NONE },
    { "--files-from", LV_REQ }, { "--separator", LV_REQ }, { "--magic-file", LV_REQ },
    { "--exclude", LV_REQ }, { "--exclude-quiet", LV_REQ }, { "--parameter", LV_REQ },
    { NULL, 0 }
};
static const char *const file_long_write[] = { "--compile", NULL };
static const FlagSpec file_spec = {
    "bcdEhiIkLlNnprsSvzZ0", "eFfmP", NULL, "C", 0, file_longs, file_long_write, 0
};

static const LongOpt ss_longs[] = {
    { "--numeric", LV_NONE }, { "--resolve", LV_NONE }, { "--all", LV_NONE },
    { "--listening", LV_NONE }, { "--options", LV_NONE }, { "--extended", LV_NONE },
    { "--memory", LV_NONE }, { "--processes", LV_NONE }, { "--threads", LV_NONE },
    { "--info", LV_NONE }, { "--tos", LV_NONE }, { "--cgroup", LV_NONE },
    { "--tipcinfo", LV_NONE }, { "--summary", LV_NONE }, { "--events", LV_NONE },
    { "--context", LV_NONE }, { "--contexts", LV_NONE }, { "--bpf", LV_NONE },
    { "--tcp", LV_NONE }, { "--udp", LV_NONE }, { "--dccp", LV_NONE },
    { "--raw", LV_NONE }, { "--unix", LV_NONE }, { "--sctp", LV_NONE },
    { "--packet", LV_NONE }, { "--vsock", LV_NONE }, { "--xdp", LV_NONE },
    { "--mptcp", LV_NONE }, { "--tipc", LV_NONE }, { "--oneline", LV_NONE },
    { "--no-header", LV_NONE }, { "--ipv4", LV_NONE }, { "--ipv6", LV_NONE },
    { "--help", LV_NONE }, { "--version", LV_NONE },
    { "--net", LV_REQ }, { "--family", LV_REQ }, { "--query", LV_REQ },
    { "--socket", LV_REQ }, { "--filter", LV_REQ },
    { NULL, 0 }
};
static const char *const ss_long_write[] = { "--kill", "--diag", NULL };
static const FlagSpec ss_spec = {
    "hVHnraloempiTsEZzb460tudwxSMO", "NfAF", NULL, "KD", 0, ss_longs, ss_long_write, 0
};

static const LongOpt arp_longs[] = {
    { "--all", LV_NONE }, { "--numeric", LV_NONE }, { "--verbose", LV_NONE },
    { "--use-device", LV_NONE }, { "--help", LV_NONE }, { "--version", LV_NONE },
    { "--device", LV_REQ }, { "--hw-type", LV_REQ },
    { NULL, 0 }
};
static const char *const arp_long_write[] = { "--delete", "--set", "--file", NULL };
static const FlagSpec arp_spec = {
    "anveDV", "iHtA", NULL, "dsf", 0, arp_longs, arp_long_write, 0
};

static const LongOpt sensors_longs[] = {
    { "--no-adapter", LV_NONE }, { "--fahrenheit", LV_NONE },
    { "--bus-list", LV_NONE }, { "--help", LV_NONE }, { "--version", LV_NONE },
    { "--config-file", LV_REQ },
    { NULL, 0 }
};
static const char *const sensors_long_write[] = { "--set", NULL };
static const FlagSpec sensors_spec = {
    "fAujvhB", "c", NULL, "s", 0, sensors_longs, sensors_long_write, 0
};

static const LongOpt iptables_save_longs[] = {
    { "--counters", LV_NONE }, { "--help", LV_NONE }, { "--version", LV_NONE },
    { "--table", LV_REQ },
    { NULL, 0 }
};
static const char *const iptables_save_long_write[] = { "--file", NULL };
static const FlagSpec iptables_save_spec = {
    "chV", "t", NULL, "f", 0, iptables_save_longs, iptables_save_long_write, 0
};

static const LongOpt lastlog_longs[] = {
    { "--help", LV_NONE },
    { "--before", LV_REQ }, { "--time", LV_REQ }, { "--user", LV_REQ },
    { "--root", LV_REQ },
    { NULL, 0 }
};
static const char *const lastlog_long_write[] = { "--clear", "--set", NULL };
static const FlagSpec lastlog_spec = {
    "h", "btuR", NULL, "CS", 0, lastlog_longs, lastlog_long_write, 0
};

static const LongOpt blkid_longs[] = {
    { "--help", LV_NONE }, { "--version", LV_NONE }, { "--probe", LV_NONE },
    { "--label", LV_REQ }, { "--uuid", LV_REQ }, { "--output", LV_REQ },
    { "--offset", LV_REQ }, { "--match-tag", LV_REQ }, { "--size", LV_REQ },
    { "--match-token", LV_REQ }, { "--usages", LV_REQ }, { "--match-types", LV_REQ },
    { NULL, 0 }
};
static const char *const blkid_long_write[] = { "--cache-file", "--garbage-collect", NULL };
static const FlagSpec blkid_spec = {
    "dhiklpV", "LUnoOsStu", NULL, "cgw", 0, blkid_longs, blkid_long_write, 0
};

static const LongOpt journalctl_longs[] = {
    { "--follow", LV_NONE }, { "--reverse", LV_NONE }, { "--pager-end", LV_NONE },
    { "--catalog", LV_NONE }, { "--quiet", LV_NONE }, { "--all", LV_NONE },
    { "--full", LV_NONE }, { "--no-full", LV_NONE }, { "--no-pager", LV_NONE },
    { "--no-hostname", LV_NONE }, { "--utc", LV_NONE }, { "--merge", LV_NONE },
    { "--system", LV_NONE }, { "--user", LV_NONE }, { "--dmesg", LV_NONE },
    { "--list-boots", LV_NONE }, { "--disk-usage", LV_NONE }, { "--header", LV_NONE },
    { "--list-catalog", LV_NONE }, { "--dump-catalog", LV_NONE }, { "--verify", LV_NONE },
    { "--show-cursor", LV_NONE }, { "--no-tail", LV_NONE }, { "--fields", LV_NONE },
    { "--case-sensitive", LV_OPT }, { "--help", LV_NONE }, { "--version", LV_NONE },
    { "--lines", LV_OPT }, { "--boot", LV_OPT },
    { "--unit", LV_REQ }, { "--user-unit", LV_REQ }, { "--since", LV_REQ },
    { "--until", LV_REQ }, { "--priority", LV_REQ }, { "--identifier", LV_REQ },
    { "--exclude-identifier", LV_REQ }, { "--grep", LV_REQ }, { "--output", LV_REQ },
    { "--output-fields", LV_REQ }, { "--directory", LV_REQ }, { "--file", LV_REQ },
    { "--machine", LV_REQ }, { "--field", LV_REQ }, { "--cursor", LV_REQ },
    { "--after-cursor", LV_REQ }, { "--facility", LV_REQ }, { "--namespace", LV_REQ },
    { "--root", LV_REQ }, { "--image", LV_REQ }, { "--invocation", LV_REQ },
    { NULL, 0 }
};
static const char *const journalctl_long_write[] = {
    "--vacuum-size", "--vacuum-time", "--vacuum-files", "--rotate", "--flush",
    "--sync", "--relinquish-var", "--smart-relinquish-var", "--setup-keys",
    "--update-catalog", "--cursor-file", NULL
};
static const FlagSpec journalctl_spec = {
    /* -n, -b and -I take an optional value, attached only: a separate
     * word after them is never theirs, so it is still checked. */
    "frexqamklNh", "uSUptgoDFMTic", "nbI", NULL, 1, journalctl_longs, journalctl_long_write, 0
};

static const LongOpt dmesg_longs[] = {
    { "--ctime", LV_NONE }, { "--human", LV_NONE }, { "--follow", LV_NONE },
    { "--follow-new", LV_NONE }, { "--decode", LV_NONE }, { "--kernel", LV_NONE },
    { "--userspace", LV_NONE }, { "--raw", LV_NONE }, { "--notime", LV_NONE },
    { "--show-delta", LV_NONE }, { "--nopager", LV_NONE }, { "--json", LV_NONE },
    { "--reltime", LV_NONE }, { "--syslog", LV_NONE }, { "--force-prefix", LV_NONE },
    { "--help", LV_NONE }, { "--version", LV_NONE },
    { "--color", LV_OPT }, { "--time-format", LV_REQ }, { "--level", LV_REQ },
    { "--facility", LV_REQ }, { "--buffer-size", LV_REQ }, { "--file", LV_REQ },
    { "--kmsg-file", LV_REQ }, { "--since", LV_REQ }, { "--until", LV_REQ },
    { NULL, 0 }
};
static const char *const dmesg_long_write[] = {
    "--clear", "--read-clear", "--console-off", "--console-on", "--console-level", NULL
};
static const FlagSpec dmesg_spec = {
    "TtHwWxkurdeSJPhV", "lfsFK", "L", "CcDEn", 0, dmesg_longs, dmesg_long_write, 0
};

static const LongOpt date_longs[] = {
    { "--utc", LV_NONE }, { "--universal", LV_NONE }, { "--rfc-email", LV_NONE },
    { "--rfc-2822", LV_NONE }, { "--debug", LV_NONE }, { "--help", LV_NONE },
    { "--version", LV_NONE }, { "--iso-8601", LV_OPT }, { "--rfc-3339", LV_REQ },
    { "--resolution", LV_NONE },
    { "--date", LV_REQ }, { "--reference", LV_REQ }, { "--file", LV_REQ },
    { NULL, 0 }
};
static const char *const date_long_write[] = { "--set", NULL };
static const FlagSpec date_spec = {
    "uR", "drf", "I", "s", 0, date_longs, date_long_write, 0
};

static const LongOpt hostname_longs[] = {
    { "--short", LV_NONE }, { "--fqdn", LV_NONE }, { "--long", LV_NONE },
    { "--ip-address", LV_NONE }, { "--all-ip-addresses", LV_NONE },
    { "--all-fqdns", LV_NONE }, { "--domain", LV_NONE }, { "--alias", LV_NONE },
    { "--yp", LV_NONE }, { "--nis", LV_NONE }, { "--verbose", LV_NONE },
    { "--help", LV_NONE }, { "--version", LV_NONE },
    { NULL, 0 }
};
static const char *const hostname_long_write[] = { "--file", "--boot", NULL };
static const FlagSpec hostname_spec = {
    "sflIiAdaynvhV", NULL, NULL, "Fb", 0, hostname_longs, hostname_long_write, 0
};

static const LongOpt route_longs[] = {
    { "--numeric", LV_NONE }, { "--extend", LV_NONE }, { "--verbose", LV_NONE },
    { "--fib", LV_NONE }, { "--cache", LV_NONE }, { "--help", LV_NONE },
    { "--version", LV_NONE }, { "--family", LV_REQ },
    { NULL, 0 }
};
static const FlagSpec route_spec = {
    "neveFC46hV", "A", NULL, NULL, 0, route_longs, NULL, 0
};

/* pidstat: "-e program args" starts and monitors a program of its own --
 * left off the allow-list entirely (not in short_noval/short_val/
 * short_optval), so it falls through to flag_word()'s UNKNOWN default like
 * any other unrecognised flag. */
static const LongOpt pidstat_longs[] = {
    { "--human", LV_NONE }, { "--dec", LV_REQ },
    { NULL, 0 }
};
static const FlagSpec pidstat_spec = {
    "dHhIlRrstuVvwx", "CGpT", "U", NULL, 0, pidstat_longs, NULL, 0
};

/* dig: "-f file" batch-reads a list of lookups from a local file and sends
 * each as a query -- left off the allow-list (UNKNOWN, not WRITE: dig
 * itself never writes the file, it only reads and transmits it). */
static const FlagSpec dig_spec = {
    "46hmv", "bckpqtxy", NULL, NULL, 0, NULL, NULL, 0
};

/* git log / show / diff: revision and diff options. git accepts any
 * unambiguous abbreviation of a long option, so an abbreviation of
 * --output is WRITE and any other abbreviation is UNKNOWN. Values of the
 * value-taking long options are only taken as "--name=value": a separate
 * word after them is still checked. --ext-diff (runs an external diff
 * program) is not listed. */
static const LongOpt git_log_longs[] = {
    { "--oneline", LV_NONE }, { "--graph", LV_NONE }, { "--all", LV_NONE },
    { "--decorate", LV_OPT }, { "--no-decorate", LV_NONE }, { "--stat", LV_OPT },
    { "--shortstat", LV_NONE }, { "--numstat", LV_NONE }, { "--name-only", LV_NONE },
    { "--name-status", LV_NONE }, { "--patch", LV_NONE }, { "--no-patch", LV_NONE },
    { "--reverse", LV_NONE }, { "--first-parent", LV_NONE }, { "--no-merges", LV_NONE },
    { "--merges", LV_NONE }, { "--follow", LV_NONE }, { "--color", LV_OPT },
    { "--no-color", LV_NONE }, { "--abbrev-commit", LV_NONE },
    { "--no-abbrev-commit", LV_NONE }, { "--abbrev", LV_OPT }, { "--no-abbrev", LV_NONE },
    { "--summary", LV_NONE }, { "--raw", LV_NONE }, { "--full-diff", LV_NONE },
    { "--word-diff", LV_OPT }, { "--color-words", LV_OPT },
    { "--ignore-all-space", LV_NONE }, { "--ignore-space-change", LV_NONE },
    { "--ignore-blank-lines", LV_NONE }, { "--ignore-cr-at-eol", LV_NONE },
    { "--ignore-space-at-eol", LV_NONE }, { "--check", LV_NONE },
    { "--minimal", LV_NONE }, { "--patience", LV_NONE }, { "--histogram", LV_NONE },
    { "--dirstat", LV_OPT }, { "--date-order", LV_NONE }, { "--topo-order", LV_NONE },
    { "--author-date-order", LV_NONE }, { "--branches", LV_OPT }, { "--tags", LV_OPT },
    { "--remotes", LV_OPT }, { "--left-right", LV_NONE }, { "--cherry-pick", LV_NONE },
    { "--cherry-mark", LV_NONE }, { "--cherry", LV_NONE }, { "--boundary", LV_NONE },
    { "--simplify-by-decoration", LV_NONE }, { "--source", LV_NONE },
    { "--show-signature", LV_NONE }, { "--no-ext-diff", LV_NONE },
    { "--no-textconv", LV_NONE }, { "--textconv", LV_NONE }, { "--cached", LV_NONE },
    { "--staged", LV_NONE }, { "--full-index", LV_NONE }, { "--binary", LV_NONE },
    { "--no-renames", LV_NONE }, { "--find-renames", LV_OPT }, { "--find-copies", LV_OPT },
    { "--relative", LV_OPT }, { "--no-relative", LV_NONE }, { "--exit-code", LV_NONE },
    { "--quiet", LV_NONE }, { "--compact-summary", LV_NONE }, { "--pretty", LV_OPT },
    { "--format", LV_OPT }, { "--no-walk", LV_OPT }, { "--do-walk", LV_NONE },
    { "--walk-reflogs", LV_NONE }, { "--reflog", LV_NONE }, { "--not", LV_NONE },
    { "--regexp-ignore-case", LV_NONE }, { "--extended-regexp", LV_NONE },
    { "--fixed-strings", LV_NONE }, { "--perl-regexp", LV_NONE },
    { "--all-match", LV_NONE }, { "--invert-grep", LV_NONE }, { "--no-notes", LV_NONE },
    { "--notes", LV_OPT }, { "--show-notes", LV_OPT }, { "--children", LV_NONE },
    { "--parents", LV_NONE }, { "--use-mailmap", LV_NONE }, { "--mailmap", LV_NONE },
    { "--no-mailmap", LV_NONE }, { "--log-size", LV_NONE }, { "--full-history", LV_NONE },
    { "--dense", LV_NONE }, { "--sparse", LV_NONE }, { "--simplify-merges", LV_NONE },
    { "--ancestry-path", LV_OPT }, { "--show-pulls", LV_NONE }, { "--merge", LV_NONE },
    { "--no-prefix", LV_NONE }, { "--default-prefix", LV_NONE },
    { "--patch-with-stat", LV_NONE }, { "--patch-with-raw", LV_NONE },
    { "--function-context", LV_NONE }, { "--remerge-diff", LV_NONE }, { "--cc", LV_NONE },
    { "--combined-all-paths", LV_NONE }, { "--no-diff-merges", LV_NONE },
    { "--dd", LV_NONE }, { "--no-index", LV_NONE }, { "--merge-base", LV_NONE },
    { "--submodule", LV_OPT }, { "--expand-tabs", LV_OPT }, { "--no-expand-tabs", LV_NONE },
    { "--show-linear-break", LV_OPT }, { "--irreversible-delete", LV_NONE },
    { "--text", LV_NONE }, { "--no-stat", LV_NONE }, { "--indent-heuristic", LV_NONE },
    { "--no-indent-heuristic", LV_NONE }, { "--help", LV_NONE },
    { "--since", LV_REQ }, { "--until", LV_REQ }, { "--after", LV_REQ },
    { "--before", LV_REQ }, { "--author", LV_REQ }, { "--committer", LV_REQ },
    { "--grep", LV_REQ }, { "--max-count", LV_REQ }, { "--skip", LV_REQ },
    { "--date", LV_REQ }, { "--diff-filter", LV_REQ }, { "--unified", LV_REQ },
    { "--min-parents", LV_REQ }, { "--max-parents", LV_REQ }, { "--glob", LV_REQ },
    { "--exclude", LV_REQ }, { "--encoding", LV_REQ }, { "--diff-algorithm", LV_REQ },
    { "--anchored", LV_REQ }, { "--word-diff-regex", LV_REQ }, { "--color-moved", LV_OPT },
    { "--color-moved-ws", LV_REQ }, { "--ws-error-highlight", LV_REQ },
    { "--src-prefix", LV_REQ }, { "--dst-prefix", LV_REQ }, { "--line-prefix", LV_REQ },
    { "--inter-hunk-context", LV_REQ }, { "--stat-width", LV_REQ },
    { "--stat-name-width", LV_REQ }, { "--stat-count", LV_REQ },
    { "--stat-graph-width", LV_REQ }, { "--ignore-submodules", LV_OPT },
    { "--diff-merges", LV_REQ }, { "--decorate-refs", LV_REQ },
    { "--decorate-refs-exclude", LV_REQ }, { "--since-as-filter", LV_REQ },
    { NULL, 0 }
};
static const char *const git_output_write[] = { "--output", NULL };
static const FlagSpec git_log_spec = {
    "puswbzRiEFWamctrgqPDh", "nSGLI", "BMCUXlO", NULL, 1,
    git_log_longs, git_output_write, 1
};

static const LongOpt git_status_longs[] = {
    { "--short", LV_NONE }, { "--branch", LV_NONE }, { "--long", LV_NONE },
    { "--verbose", LV_NONE }, { "--show-stash", LV_NONE }, { "--ahead-behind", LV_NONE },
    { "--no-ahead-behind", LV_NONE }, { "--renames", LV_NONE }, { "--no-renames", LV_NONE },
    { "--no-column", LV_NONE }, { "--null", LV_NONE }, { "--porcelain", LV_OPT },
    { "--untracked-files", LV_OPT }, { "--ignored", LV_OPT },
    { "--ignore-submodules", LV_OPT }, { "--column", LV_OPT }, { "--find-renames", LV_OPT },
    { "--help", LV_NONE },
    { NULL, 0 }
};
static const FlagSpec git_status_spec = {
    "sbvzh", NULL, "uM", NULL, 0, git_status_longs, NULL, 0
};

/* git branch: the listing options. --contains, --merged and friends
 * switch it to list mode, where operands are patterns; anywhere else an
 * operand names a branch to create. */
static const LongOpt git_branch_longs[] = {
    { "--all", LV_NONE }, { "--remotes", LV_NONE }, { "--verbose", LV_NONE },
    { "--quiet", LV_NONE }, { "--list", LV_NONE }, { "--show-current", LV_NONE },
    { "--ignore-case", LV_NONE }, { "--no-color", LV_NONE }, { "--no-column", LV_NONE },
    { "--no-abbrev", LV_NONE }, { "--omit-empty", LV_NONE }, { "--color", LV_OPT },
    { "--column", LV_OPT }, { "--abbrev", LV_OPT }, { "--sort", LV_REQ },
    { "--format", LV_REQ }, { "--contains", LV_REQ }, { "--no-contains", LV_REQ },
    { "--merged", LV_REQ }, { "--no-merged", LV_REQ }, { "--points-at", LV_REQ },
    { "--help", LV_NONE },
    { NULL, 0 }
};
static const char *const git_branch_long_write[] = {
    "--delete", "--move", "--copy", "--force", "--set-upstream-to",
    "--unset-upstream", "--edit-description", "--track", "--no-track",
    "--create-reflog", "--recurse-submodules", "--set-upstream", NULL
};
static const FlagSpec git_branch_spec = {
    "arvqilh", NULL, NULL, "dDmMcCfut", 0, git_branch_longs, git_branch_long_write, 0
};

static const LongOpt git_rev_parse_longs[] = {
    { "--show-toplevel", LV_NONE }, { "--show-prefix", LV_NONE },
    { "--show-cdup", LV_NONE }, { "--git-dir", LV_NONE }, { "--git-common-dir", LV_NONE },
    { "--absolute-git-dir", LV_NONE }, { "--is-inside-work-tree", LV_NONE },
    { "--is-inside-git-dir", LV_NONE }, { "--is-bare-repository", LV_NONE },
    { "--is-shallow-repository", LV_NONE }, { "--show-superproject-working-tree", LV_NONE },
    { "--show-object-format", LV_OPT }, { "--show-ref-format", LV_NONE },
    { "--verify", LV_NONE }, { "--quiet", LV_NONE }, { "--symbolic", LV_NONE },
    { "--symbolic-full-name", LV_NONE }, { "--abbrev-ref", LV_OPT }, { "--short", LV_OPT },
    { "--all", LV_NONE }, { "--branches", LV_OPT }, { "--tags", LV_OPT },
    { "--remotes", LV_OPT }, { "--revs-only", LV_NONE }, { "--no-revs", LV_NONE },
    { "--flags", LV_NONE }, { "--no-flags", LV_NONE }, { "--sq", LV_NONE },
    { "--not", LV_NONE }, { "--local-env-vars", LV_NONE }, { "--help", LV_NONE },
    { "--git-path", LV_REQ }, { "--since", LV_REQ }, { "--until", LV_REQ },
    { "--after", LV_REQ }, { "--before", LV_REQ }, { "--default", LV_REQ },
    { "--prefix", LV_REQ },
    { NULL, 0 }
};
static const FlagSpec git_rev_parse_spec = {
    "qh", NULL, NULL, NULL, 0, git_rev_parse_longs, NULL, 1
};

static const LongOpt git_ls_files_longs[] = {
    { "--cached", LV_NONE }, { "--deleted", LV_NONE }, { "--modified", LV_NONE },
    { "--others", LV_NONE }, { "--ignored", LV_NONE }, { "--stage", LV_NONE },
    { "--unmerged", LV_NONE }, { "--killed", LV_NONE }, { "--directory", LV_NONE },
    { "--no-empty-directory", LV_NONE }, { "--exclude-standard", LV_NONE },
    { "--error-unmatch", LV_NONE }, { "--full-name", LV_NONE },
    { "--recurse-submodules", LV_NONE }, { "--eol", LV_NONE }, { "--deduplicate", LV_NONE },
    { "--debug", LV_NONE }, { "--sparse", LV_NONE }, { "--resolve-undo", LV_NONE },
    { "--abbrev", LV_OPT }, { "--help", LV_NONE },
    { "--exclude", LV_REQ }, { "--exclude-from", LV_REQ },
    { "--exclude-per-directory", LV_REQ }, { "--with-tree", LV_REQ }, { "--format", LV_REQ },
    { NULL, 0 }
};
static const FlagSpec git_ls_files_spec = {
    "cdmoisukvtfzh", "xX", NULL, NULL, 0, git_ls_files_longs, NULL, 0
};

static const LongOpt git_blame_longs[] = {
    { "--porcelain", LV_NONE }, { "--line-porcelain", LV_NONE },
    { "--incremental", LV_NONE }, { "--root", LV_NONE }, { "--show-stats", LV_NONE },
    { "--show-name", LV_NONE }, { "--show-number", LV_NONE }, { "--show-email", LV_NONE },
    { "--reverse", LV_NONE }, { "--first-parent", LV_NONE }, { "--progress", LV_NONE },
    { "--no-progress", LV_NONE }, { "--color-lines", LV_NONE },
    { "--color-by-age", LV_NONE }, { "--minimal", LV_NONE }, { "--help", LV_NONE },
    { "--date", LV_REQ }, { "--abbrev", LV_OPT }, { "--ignore-rev", LV_REQ },
    { "--ignore-revs-file", LV_REQ }, { "--contents", LV_REQ },
    { NULL, 0 }
};
static const FlagSpec git_blame_spec = {
    "bcflnpstweh", "LS", "MC", NULL, 0, git_blame_longs, NULL, 0
};

typedef struct {
    const char *cmd;
    const FlagSpec *spec;
    int operands;   /* 0: any operand is fine; 1: any operand is WRITE */
} ReadCmdSpec;

/* Commands whose operands are data (files, patterns, sections) and whose
 * flags are checked against the spec. date, hostname and route have their
 * own operand rules below. */
static const ReadCmdSpec read_cmd_specs[] = {
    /* man: review row f -- its pager can spawn a shell (see "less" below);
     * left READ, with its flags checked against man_spec. */
    { "man",           &man_spec,           0 },
    { "rg",            &rg_spec,            0 },
    { "tree",          &tree_spec,          0 },
    { "sar",           &sar_spec,           0 },
    { "dmidecode",     &dmidecode_spec,     0 },
    { "file",          &file_spec,          0 },
    { "ss",            &ss_spec,            0 },
    { "arp",           &arp_spec,           0 },
    { "sensors",       &sensors_spec,       0 },
    { "iptables-save", &iptables_save_spec, 0 },
    { "lastlog",       &lastlog_spec,       0 },
    { "blkid",         &blkid_spec,         0 },
    { "journalctl",    &journalctl_spec,    0 },
    { "dmesg",         &dmesg_spec,         0 },
    { "hostname",      &hostname_spec,      1 },
    { "pidstat",       &pidstat_spec,       0 },
    { "dig",           &dig_spec,           0 },
    { NULL, NULL, 0 }
};

/* Variables an "env NAME=value cmd" may set while the wrapped command keeps
 * its own level. Anything else (LD_PRELOAD, PAGER, LESSOPEN, GIT_*, HOME,
 * PATH, ...) can make a read command load or run another program. */
static int env_var_is_benign(const char *name, size_t len)
{
    static const char *vars[] = {
        "LANG", "LANGUAGE", "TZ", "TERM", "COLUMNS", "LINES", "NO_COLOR",
        "CLICOLOR", "CLICOLOR_FORCE", "POSIXLY_CORRECT", "GREP_COLOR",
        "GREP_COLORS", "LS_COLORS", "TIME_STYLE", "QUOTING_STYLE", NULL
    };
    if (tok_in_list(name, len, vars)) return 1;
    if (len > 3 && memcmp(name, "LC_", 3) == 0) return 1;
    return 0;
}

#define SENS_PV_NAME 256

/* The end of a "[...]" subscript that starts at ts[k] (the index after its
 * ']'), or k when there is none. */
static size_t assign_skip_subscript(const char *ts, size_t tl, size_t k)
{
    if (k >= tl || ts[k] != '[') return k;
    size_t d = 0;
    for (size_t j = k; j < tl; j++) {
        if (ts[j] == '[') d++;
        else if (ts[j] == ']' && --d == 0) return j + 1;
    }
    return k;
}

/* The one assignment recogniser: the length of NAME when the word is
 * "NAME=...", "NAME+=...", "NAME[i]=..." or "NAME[i]+=...", else 0. */
static size_t assign_name_len(const char *ts, size_t tl)
{
    size_t k = 0;
    if (tl > 0 && (isalpha((unsigned char)ts[0]) || ts[0] == '_')) {
        while (k < tl && (isalnum((unsigned char)ts[k]) || ts[k] == '_')) k++;
        size_t e = assign_skip_subscript(ts, tl, k);
        if (e < tl && ts[e] == '=') return k;
        if (e + 1 < tl && ts[e] == '+' && ts[e + 1] == '=') return k;
    }
    return 0;
}

/* 1 when the arithmetic text ts[a..b) assigns: an '=' that is not part of
 * "==", "!=", "<=" or ">=" (it is of "+=", "<<=" and the other compound
 * operators), or "++" / "--". Errs towards an assignment. */
static int arith_assigns(const char *ts, size_t a, size_t b)
{
    for (size_t q = a; q < b; q++) {
        if ((ts[q] == '+' || ts[q] == '-') && q + 1 < b && ts[q + 1] == ts[q]) return 1;
        if (ts[q] != '=') continue;
        if (q + 1 < b && ts[q + 1] == '=') { q++; continue; }      /* "==" */
        if (q > a && (ts[q - 1] == '<' || ts[q - 1] == '>')) {
            if (q > a + 1 && ts[q - 2] == ts[q - 1]) return 1;      /* "<<=", ">>=" */
            continue;                                                /* "<=", ">=" */
        }
        if (q > a && ts[q - 1] == '!') continue;                    /* "!=" */
        return 1;
    }
    return 0;
}

/* The end of the "${...}" whose body starts at ts[k]: the index of its
 * closing '}' (nested braces counted), or tl when it never closes. */
static size_t assign_brace_end(const char *ts, size_t tl, size_t k)
{
    size_t d = 1;
    for (size_t j = k; j < tl; j++) {
        if (ts[j] == '\\') { j++; continue; }
        if (ts[j] == '{') d++;
        else if (ts[j] == '}' && --d == 0) return j;
    }
    return tl;
}

/* The end of the "$[...]" whose body starts at ts[k]: the index of its
 * closing ']' (nested brackets counted), or tl when it never closes. */
static size_t assign_bracket_end(const char *ts, size_t tl, size_t k)
{
    size_t d = 1;
    for (size_t j = k; j < tl; j++) {
        if (ts[j] == '[') d++;
        else if (ts[j] == ']' && --d == 0) return j;
    }
    return tl;
}

#define ASSIGN_ARITH_NAME "a variable inside an arithmetic expansion"
#define ASSIGN_INDIRECT_NAME "a variable named through ${!name}"

/* The expansion that opens at ts[i] ("${" or "$["), read as
 * assign_in_word() describes; NULL when it assigns nothing. */
static const char *assign_at(const char *ts, size_t tl, size_t i, size_t *nl)
{
    if (i + 3 >= tl) return NULL;
    if (ts[i] == '$' && ts[i + 1] == '[') {
        /* "$[NAME=1]", "$[NAME++]": the old arithmetic form */
        if (arith_assigns(ts, i + 2, assign_bracket_end(ts, tl, i + 2))) {
            *nl = sizeof ASSIGN_ARITH_NAME - 1;
            return ASSIGN_ARITH_NAME;
        }
        return NULL;
    }
    if (ts[i] != '$' || ts[i + 1] != '{') return NULL;
    size_t j = i + 2;
    int ind = 0;
    /* "${!NAME...}" indirection, "${#NAME[...]}" a length */
    if (ts[j] == '!' || ts[j] == '#') {
        ind = ts[j] == '!';
        j++;
    }
    size_t e = j;
    if (e < tl && (isalpha((unsigned char)ts[e]) || ts[e] == '_')) {
        while (e < tl && (isalnum((unsigned char)ts[e]) || ts[e] == '_')) e++;
    } else if (e < tl && isdigit((unsigned char)ts[e])) {
        while (e < tl && isdigit((unsigned char)ts[e])) e++;
    } else if (e < tl && ts[e] && strchr("@*#?$!-", ts[e])) {
        e++;
    } else if (j > i + 2) {
        e = j;   /* "${#}", "${!}": the prefix was the parameter */
    } else {
        return NULL;
    }
    int named = isalpha((unsigned char)ts[j]) || ts[j] == '_';
    size_t o = assign_skip_subscript(ts, tl, e);
    if (o < tl && ts[o] == '[') o = tl;    /* a subscript that never closes */
    if (o > e && arith_assigns(ts, e + 1, o)) {
        *nl = sizeof ASSIGN_ARITH_NAME - 1;
        return ASSIGN_ARITH_NAME;
    }
    if ((o + 1 < tl && ts[o] == ':' && ts[o + 1] == '=') || (o < tl && ts[o] == '=')) {
        if (ind) {
            *nl = sizeof ASSIGN_INDIRECT_NAME - 1;
            return ASSIGN_INDIRECT_NAME;
        }
        if (named && !env_var_is_benign(ts + j, e - j)) { *nl = e - j; return ts + j; }
        return NULL;
    }
    if (o + 1 < tl && ts[o] == ':' && !strchr("-+?=", ts[o + 1])) {
        /* an offset and length: arithmetic up to the closing brace */
        if (arith_assigns(ts, o + 1, assign_brace_end(ts, tl, o + 1))) {
            *nl = sizeof ASSIGN_ARITH_NAME - 1;
            return ASSIGN_ARITH_NAME;
        }
    }
    return NULL;
}

/* The first non-benign variable a word assigns: with `plain`, "NAME=" or
 * "NAME+=" (only the command word is read that way); always an embedded
 * "${NAME:=x}" or "${NAME=x}", a subscript allowed ("${NAME[0]:=x}"), and
 * through indirection ("${!NAME:=x}": the variable NAME names). Arithmetic
 * assigns too: an '=', compound '=' or "++" / "--" in a subscript
 * ("${a[N=5]}", "${#a[N++]}"), in an offset or length ("${x:N=1}",
 * "${x:0:N=2}", "${@:N=1}") or in the old "$[...]" form ("$[N++]").
 * Sets *nl; NULL when none. */
static const char *assign_in_word(const char *ts, size_t tl, size_t *nl, int plain)
{
    size_t k = plain ? assign_name_len(ts, tl) : 0;
    if (k && !env_var_is_benign(ts, k)) { *nl = k; return ts; }
    for (size_t i = 0; i + 3 < tl; i++) {
        const char *r = assign_at(ts, tl, i, nl);
        if (r) return r;
    }
    return NULL;
}

/* The first variable the segment text t0[0..n) sets inside a "${...}" or
 * "$[...]", read over the raw text rather than word by word: a blank or '<'
 * inside the expansion ("$[ N=5 ]", "${a[N<<=1]}") splits the tokenizer's
 * words but not the shell's. Every "${" and "$[" counts, quoted, escaped or
 * after a '#' alike, as the word scan always had it: eval, trap, "[[ -v",
 * let, read, mapfile -C, compgen -W and a sourced substitution read quoted
 * text again ("eval 'echo ${N:=7}'"), and a quote scan misreads "$$'" (the
 * PID, then a plain quote) or a quote opened in a comment. The text is read
 * twice: as it stands, and with every line continuation taken out (a
 * backslash-newline whose backslash is not itself escaped, inside quotes
 * too, since text read again loses them there: "$\<newline>{a[N=1]}").
 * The name (or a phrase for one the rules cannot name) is copied to
 * name[cap]; 1 when one is found. Allocation failure counts as found. */
#define ASSIGN_UNREAD_NAME "a variable the rules could not read"
static int assign_in_text(const char *t0, size_t n, char *name, size_t cap)
{
    size_t nl = 0;
    const char *nm = assign_in_word(t0, n, &nl, 0);
    if (nm) {
        snprintf(name, cap, "%.*s", (int)nl, nm);
        return 1;
    }
    if (!memchr(t0, '\n', n)) return 0;
    char *t = (char *)malloc(n + 1);
    if (!t) {
        snprintf(name, cap, "%s", ASSIGN_UNREAD_NAME);
        return 1;
    }
    size_t m = 0;
    for (size_t i = 0; i < n; i++) {
        if (t0[i] == '\\' && i + 1 < n) {
            if (t0[i + 1] == '\n') { i++; continue; }
            t[m++] = t0[i++];
        }
        t[m++] = t0[i];
    }
    int found = 0;
    nm = assign_in_word(t, m, &nl, 0);
    if (nm) {
        snprintf(name, cap, "%.*s", (int)nl, nm);
        found = 1;
    }
    free(t);
    return found;
}

/* printf's options, read from the raw word ts[0..tl): 1 when an expansion
 * or a brace list could make it "-v" or another option (it opens with '$',
 * a backtick or a brace list, empty quotes skipped, or it opens with '-' and
 * holds one anywhere), or, with `name` (the word after "-v"), when it holds
 * one anywhere. bash drops an empty unquoted expansion ("$Q", "$*", "$@"),
 * so the word after it can still be read as an option. */
#define PRINTF_OPAQUE_NAME "a variable named through an expansion"
#define PRINTF_N_NAME "the variable printf's %n names"
static int sens_has_brace_list(const char *w, size_t n);
static int printf_word_opaque(const char *ts, size_t tl, int name)
{
    size_t i = 0;
    int expands = memchr(ts, '$', tl) || memchr(ts, '`', tl);
    /* a brace list or sequence the shell expands ("{-v,NAME}") */
    int brace = memchr(ts, '{', tl) && sens_has_brace_list(ts, tl);
    if (name) return expands || brace;
    while (i + 1 < tl && (ts[i] == '\'' || ts[i] == '"') && ts[i + 1] == ts[i]) i += 2;
    if (i >= tl) return 0;
    if (ts[i] == '$' || ts[i] == '`') return 1;
    if (ts[i] == '"' && i + 1 < tl && (ts[i + 1] == '$' || ts[i + 1] == '`')) return 1;
    if (ts[i] == '{' && brace) return 1;
    if (ts[i] == '-' || (ts[i] == '\\' && i + 1 < tl && ts[i + 1] == '-') ||
        ((ts[i] == '\'' || ts[i] == '"') && i + 1 < tl && ts[i + 1] == '-'))
        return expands || brace;
    return 0;
}

/* 1 when printf's word ts[0..tl), read where an option may stand, provably
 * expands to one word that is neither "-v" nor "-v" plus a name: printf then
 * reads it as the format, and no option follows. bash takes "-vNAME" only
 * when NAME is an identifier, or one with a subscript ending in ']' ("a\n"
 * is refused: not a valid identifier). So the word is the format when
 *  - it is one word: no unquoted expansion, glob or brace, no "$@" or "[@]"
 *    (they split even inside double quotes), no $"..." (a translation can be
 *    anything), no backtick; and
 *  - its value opens with a known character that is not '-', or the literal
 *    tail after its last expansion holds a character no name has (other
 *    than a leading '-', which "$x-v" makes "-v") and does not end in ']'.
 * Inside "$(...)" and "${...}" only a plain set of characters is accepted
 * (single-quoted text in "$(...)"), so where each ends is never misread;
 * anything else answers 0 and the word stays opaque. ANSI-C text ($'...')
 * counts as literal only without a backslash. Linear in tl. */
static int printf_word_is_format(const char *ts, size_t tl)
{
    int first = 0;          /* 0 unknown yet, 1 a literal not '-', -1 otherwise */
    size_t suf = 0;         /* literal characters since the last expansion */
    int suf_bad = 0, exp = 0, dq = 0;
    char last = 0;
#define PWF_EXP() do { exp = 1; if (!first) first = -1; suf = 0; suf_bad = 0; last = 0; } while (0)
#define PWF_LIT(ch) do { char c_ = (ch); if (!first) first = c_ == '-' ? -1 : 1; \
                         if (!(isalnum((unsigned char)c_) || c_ == '_') && (suf > 0 || c_ != '-')) suf_bad = 1; \
                         suf++; last = c_; } while (0)
    for (size_t i = 0; i < tl; i++) {
        char c = ts[i];
        if (!dq) {
            if (c == '\'') {
                size_t j = i + 1;
                while (j < tl && ts[j] != '\'') j++;
                if (j >= tl) return 0;
                for (size_t k = i + 1; k < j; k++) PWF_LIT(ts[k]);
                i = j;
            } else if (c == '"') {
                dq = 1;
            } else if (c == '$' && i + 1 < tl && ts[i + 1] == '\'') {
                /* ANSI-C text: the escapes that make one known character
                 * are read; any other (\x, octal, \c, \u: '-' or a NUL,
                 * which cuts the rest of the string) makes the rest of the
                 * string unknown, as an expansion would */
                static const char from[] = "tnrabfveE\\'\"?";
                static const char to[] = "\t\n\r\a\b\f\v\033\033\\'\"?";
                size_t j = i + 2;
                int unknown = 0;
                for (; j < tl && ts[j] != '\''; j++) {
                    if (ts[j] != '\\') { if (!unknown) PWF_LIT(ts[j]); continue; }
                    if (++j >= tl) return 0;
                    const char *f = ts[j] ? strchr(from, ts[j]) : NULL;
                    if (unknown) continue;
                    if (f) PWF_LIT(to[f - from]);
                    else { unknown = 1; PWF_EXP(); }
                }
                if (j >= tl) return 0;
                i = j;
            } else if (c == '\\') {
                if (i + 1 >= tl) return 0;
                i++;
                if (ts[i] != '\n') PWF_LIT(ts[i]);
            } else if (c == '$' || c == '`' || c == '~' || strchr("*?[{", c)) {
                return 0;
            } else {
                PWF_LIT(c);
            }
            continue;
        }
        /* inside double quotes */
        if (c == '"') { dq = 0; continue; }
        if (c == '`') return 0;
        if (c == '\\') {
            if (i + 1 < tl && strchr("$`\"\\\n", ts[i + 1])) {
                i++;
                if (ts[i] != '\n') PWF_LIT(ts[i]);
            } else {
                PWF_LIT('\\');
            }
            continue;
        }
        if (c != '$' || i + 1 >= tl) { PWF_LIT(c); continue; }
        char d = ts[i + 1];
        if (d == '(') {
            /* "$(cmd args 'text')": plain words, single-quoted text */
            size_t j = i + 2;
            if (j < tl && ts[j] == '(') return 0;
            for (; j < tl && ts[j] != ')'; j++) {
                if (ts[j] == '\'') {
                    j++;
                    while (j < tl && ts[j] != '\'') j++;
                    if (j >= tl) return 0;
                    continue;
                }
                if (!(isalnum((unsigned char)ts[j]) || strchr(" -+%:/._,=", ts[j]))) return 0;
            }
            if (j >= tl) return 0;
            i = j;
            PWF_EXP();
        } else if (d == '{') {
            /* "${name}", "${x:-text}", "${#a[*]}", nested "${...}" and "$name".
             * Never "${!x...}" (indirection), zsh's "${=x}", "${~x}", "${^x}"
             * (they split or glob the value), nor any '=', "++" or "--": an
             * assignment, or arithmetic in a subscript or offset that may
             * assign (assign_in_word() names the ones it can read). */
            size_t j = i + 2;
            int depth = 1;
            if (j < tl && strchr("!=~^", ts[j]) && ts[j]) return 0;
            for (; j < tl; j++) {
                char e = ts[j];
                if (e == '}') { if (--depth == 0) break; continue; }
                if (e == '$' && j + 1 < tl && ts[j + 1] == '{') {
                    depth++;
                    j++;
                    if (j + 1 < tl && ts[j + 1] && strchr("!=~^", ts[j + 1])) return 0;
                    continue;
                }
                if (e == '@' || e == '=') return 0;
                if ((e == '+' || e == '-') && j + 1 < tl && ts[j + 1] == e) return 0;
                if (!(isalnum((unsigned char)e) || strchr("$_:-=+?#%/.,^~*![] ", e))) return 0;
            }
            if (j >= tl) return 0;
            i = j;
            PWF_EXP();
        } else if (d == '@' || d == '[') {
            /* "$@" splits; "$[...]" is arithmetic, which may assign */
            return 0;
        } else if (isalpha((unsigned char)d) || d == '_') {
            size_t j = i + 1;
            while (j + 1 < tl && (isalnum((unsigned char)ts[j + 1]) || ts[j + 1] == '_')) j++;
            i = j;
            PWF_EXP();
        } else if (isdigit((unsigned char)d) || strchr("*#?$!-", d)) {
            i++;
            PWF_EXP();
        } else {
            PWF_LIT('$');
        }
    }
#undef PWF_EXP
#undef PWF_LIT
    if (dq) return 0;
    if (first == 1) return 1;
    return exp && suf > 0 && suf_bad && last != ']';
}

/* 0 when printf's format word ts[0..tl) provably holds no "%n", which stores
 * the count of characters written into the variable its argument names
 * (bash: "printf '%n' NAME"); else 1. A "%n" counts with flags, a width, a
 * precision or a length between ("%5n", "%*n", "%ln"); "%%" is a literal
 * '%'. The word is read with its quoting; any part the shell makes (a
 * variable, a substitution, $"...", a glob, a brace list, an ANSI-C escape
 * that names a character by number or control) is not provably free of one.
 * printf's own escapes ("\045") never start a conversion. Linear in tl. */
static int printf_format_may_set(const char *ts, size_t tl)
{
    int dq = 0;
    int pct = 0;   /* 0 text, 1 just after '%', 2 inside a conversion's flags */
    int brace = 0; /* an unquoted '{': a brace list may make another word */
#define PFN(ch) do { char c_ = (ch); \
                     if (pct && c_ == 'n') return 1; \
                     if (c_ == '%') pct = pct == 1 ? 0 : 1; \
                     else if (pct && c_ && strchr("-+ #0'123456789*.hlLqjzt", c_)) pct = 2; \
                     else pct = 0; } while (0)
    for (size_t i = 0; i < tl; i++) {
        char c = ts[i];
        if (dq) {
            if (c == '"') { dq = 0; continue; }
            if (c == '$' || c == '`') return 1;
            if (c == '\\' && i + 1 < tl && strchr("$`\"\\\n", ts[i + 1])) {
                i++;
                if (ts[i] != '\n') PFN(ts[i]);
                continue;
            }
            PFN(c);
            continue;
        }
        if (c == '\'') {
            size_t j = i + 1;
            while (j < tl && ts[j] != '\'') j++;
            if (j >= tl) return 1;
            for (size_t k = i + 1; k < j; k++) PFN(ts[k]);
            i = j;
        } else if (c == '"') {
            dq = 1;
        } else if (c == '$' && i + 1 < tl && ts[i + 1] == '\'') {
            static const char from[] = "tnrabfveE\\'\"?";
            static const char to[] = "\t\n\r\a\b\f\v\033\033\\'\"?";
            size_t j = i + 2;
            for (; j < tl && ts[j] != '\''; j++) {
                if (ts[j] != '\\') { PFN(ts[j]); continue; }
                if (++j >= tl) return 1;
                const char *f = ts[j] ? strchr(from, ts[j]) : NULL;
                if (!f) return 1;
                PFN(to[f - from]);
            }
            if (j >= tl) return 1;
            i = j;
        } else if (c == '\\') {
            if (i + 1 >= tl) return 1;
            i++;
            if (ts[i] != '\n') PFN(ts[i]);
        } else if (c == '$' || c == '`' || strchr("*?[", c)) {
            return 1;
        } else {
            if (c == '{') brace = 1;
            PFN(c);
        }
    }
#undef PFN
    return dq || (brace && sens_has_brace_list(ts, tl));
}

/* The word ts[0..tl) with every line continuation (a backslash before a
 * newline, outside single quotes) removed, in out (out_cap bytes); returns
 * its length. Without one, out is not written and tl is returned. A word
 * longer than out_cap - 1 returns (size_t)-1. */
static size_t strip_line_continuations(const char *ts, size_t tl, char *out, size_t out_cap)
{
    int any = 0;
    for (size_t i = 0; i + 1 < tl && !any; i++)
        if (ts[i] == '\\' && ts[i + 1] == '\n') any = 1;
    if (!any) return tl;
    if (tl >= out_cap) return (size_t)-1;
    size_t o = 0;
    int sq = 0, dq = 0;
    for (size_t i = 0; i < tl; i++) {
        char c = ts[i];
        if (sq) {
            if (c == '\'') sq = 0;
        } else if (c == '\'' && !dq) {
            sq = 1;
        } else if (c == '"') {
            dq = !dq;
        } else if (c == '\\' && i + 1 < tl) {
            if (ts[i + 1] == '\n') { i++; continue; }
            out[o++] = c;
            c = ts[++i];
        }
        out[o++] = c;
    }
    out[o] = '\0';
    return o;
}

/* The raw word ts[0..tl) with its quotes and escapes removed (tok_mode). */
static void tok_unquote(const char *ts, size_t tl, char *out, size_t out_size)
{
    const char *pp = ts;
    const char *rs, *re;
    int trunc = 0;
    out[0] = '\0';
    (void)next_shell_word(&pp, ts + tl, out, out_size, &trunc, &rs, &re);
}

/* "-x" (value in the next word: *takes = 1) or "-xVALUE" (attached). */
static int short_opt(const char *ts, size_t tl, char c, int *takes)
{
    if (tl < 2 || ts[0] != '-' || ts[1] != c) return 0;
    *takes = (tl == 2);
    return 1;
}

/* "--name" (value in the next word when want_value: *takes = 1) or
 * "--name=VALUE". */
static int long_opt(const char *ts, size_t tl, const char *name, int want_value, int *takes)
{
    size_t n = strlen(name);
    if (tl == n && memcmp(ts, name, n) == 0) { *takes = want_value; return 1; }
    if (want_value && tl > n && memcmp(ts, name, n) == 0 && ts[n] == '=') {
        *takes = 0;
        return 1;
    }
    return 0;
}

/* One option word of a wrapper command (env, nice, nohup, timeout,
 * command, exec, time, stdbuf, ionice, setsid). Returns 1 when it is one of
 * the wrapper's own known options; *takes is set when its value is the next
 * word and *lvl raised for an option that writes. */
static int wrapper_flag(const char *w, size_t wl, const char *ts, size_t tl,
                        int *takes, CmdSafetyLevel *lvl)
{
    *takes = 0;
    if (tok_eq(w, wl, "env")) {
        if (tok_eq(ts, tl, "-") || tok_eq(ts, tl, "-i") ||
            tok_eq(ts, tl, "--ignore-environment") || tok_eq(ts, tl, "-0") ||
            tok_eq(ts, tl, "--null") || tok_eq(ts, tl, "-v") || tok_eq(ts, tl, "--debug"))
            return 1;
        return short_opt(ts, tl, 'u', takes) || long_opt(ts, tl, "--unset", 1, takes) ||
               short_opt(ts, tl, 'C', takes) || long_opt(ts, tl, "--chdir", 1, takes) ||
               short_opt(ts, tl, 'S', takes) || long_opt(ts, tl, "--split-string", 1, takes);
    }
    if (tok_eq(w, wl, "nice")) {
        if (tl >= 2 && ts[0] == '-') {
            size_t k = 1;
            while (k < tl && isdigit((unsigned char)ts[k])) k++;
            if (k == tl) return 1;                       /* -10 */
        }
        return short_opt(ts, tl, 'n', takes) || long_opt(ts, tl, "--adjustment", 1, takes);
    }
    if (tok_eq(w, wl, "timeout")) {
        if (tok_eq(ts, tl, "--preserve-status") || tok_eq(ts, tl, "--foreground") ||
            tok_eq(ts, tl, "-v") || tok_eq(ts, tl, "--verbose") ||
            tok_eq(ts, tl, "-p") || tok_eq(ts, tl, "-f"))
            return 1;
        return short_opt(ts, tl, 's', takes) || long_opt(ts, tl, "--signal", 1, takes) ||
               short_opt(ts, tl, 'k', takes) || long_opt(ts, tl, "--kill-after", 1, takes);
    }
    if (tok_eq(w, wl, "command"))
        return tok_eq(ts, tl, "-p");
    if (tok_eq(w, wl, "exec")) {
        if (tok_eq(ts, tl, "-c") || tok_eq(ts, tl, "-l") || tok_eq(ts, tl, "-cl") ||
            tok_eq(ts, tl, "-lc"))
            return 1;
        if (tok_eq(ts, tl, "-a")) { *takes = 1; return 1; }
        return 0;
    }
    if (tok_eq(w, wl, "time")) {
        static const char *const time_write[] = { "--output", "--append", NULL };
        size_t nlen = 0;
        if (tok_eq(ts, tl, "-p") || tok_eq(ts, tl, "--portability") ||
            tok_eq(ts, tl, "-v") || tok_eq(ts, tl, "--verbose") ||
            tok_eq(ts, tl, "-q") || tok_eq(ts, tl, "--quiet"))
            return 1;
        if (short_opt(ts, tl, 'f', takes) || long_opt(ts, tl, "--format", 1, takes))
            return 1;
        if (short_opt(ts, tl, 'o', takes) || long_opt(ts, tl, "--output", 1, takes) ||
            tok_eq(ts, tl, "-a") || tok_eq(ts, tl, "--append")) {
            *lvl = CMD_WRITE;
            return 1;
        }
        while (nlen < tl && ts[nlen] != '=') nlen++;
        if (tl > 2 && ts[1] == '-' && long_in_write_list(ts, nlen, time_write)) {
            *lvl = CMD_WRITE;          /* an abbreviation of --output / --append */
            *takes = (nlen == tl);
            return 1;
        }
        return 0;
    }
    if (tok_eq(w, wl, "stdbuf"))
        return short_opt(ts, tl, 'i', takes) || short_opt(ts, tl, 'o', takes) ||
               short_opt(ts, tl, 'e', takes) || long_opt(ts, tl, "--input", 1, takes) ||
               long_opt(ts, tl, "--output", 1, takes) || long_opt(ts, tl, "--error", 1, takes);
    if (tok_eq(w, wl, "ionice")) {
        if (tok_eq(ts, tl, "-t") || tok_eq(ts, tl, "--ignore")) return 1;
        if (short_opt(ts, tl, 'c', takes) || long_opt(ts, tl, "--class", 1, takes) ||
            short_opt(ts, tl, 'n', takes) || long_opt(ts, tl, "--classdata", 1, takes))
            return 1;
        /* Changes the I/O priority of processes already running. */
        if (short_opt(ts, tl, 'p', takes) || long_opt(ts, tl, "--pid", 1, takes) ||
            short_opt(ts, tl, 'P', takes) || long_opt(ts, tl, "--pgid", 1, takes) ||
            short_opt(ts, tl, 'u', takes) || long_opt(ts, tl, "--uid", 1, takes)) {
            *lvl = CMD_WRITE;
            return 1;
        }
        return 0;
    }
    if (tok_eq(w, wl, "setsid"))
        return tok_eq(ts, tl, "-c") || tok_eq(ts, tl, "--ctty") || tok_eq(ts, tl, "-f") ||
               tok_eq(ts, tl, "--fork") || tok_eq(ts, tl, "-w") || tok_eq(ts, tl, "--wait");
    return 0;   /* nohup: no options of its own */
}

/* ----- Per-segment Linux classification ----- */

/* ----- Command-line wrappers: sh -c, eval, watch, xargs, parallel -----
 * Each runs a command line the per-word rules cannot see. The inner line is
 * classified in full by classify_core() under the substitution depth limit,
 * as a POSIX shell reads it (so the platform is Linux whatever the host), and
 * its whole mask is kept in seg_inner_mask for classify_pass() to OR into the
 * segment's mask. */

/* Classifies an inner command line. An empty line or one nested past the
 * depth limit is UNKNOWN. */
static CmdSafetyLevel classify_inner_line(const char *line, char *reason, size_t cap)
{
    if (reason && cap > 0) reason[0] = '\0';
    if (!line[0] || subst_depth >= 4) {
        seg_inner_mask |= CMD_MASK_OF(CMD_UNKNOWN);
        if (reason && cap > 0)
            snprintf(reason, cap, line[0] ? "nested too deeply to classify"
                                          : "empty command line");
        return CMD_UNKNOWN;
    }
    QuoteMode saved = tok_mode;
    unsigned saved_mask = seg_inner_mask;
    unsigned inner_mask = 0;
    /* The inner line is a rewritten copy (words unquoted and joined), not
     * text the outer scan has read: it gets the full scan. */
    int saved_in_subst = sens_in_subst;
    subst_depth++;
    sens_in_subst = 0;
    CmdSafetyLevel lvl = classify_core(line, CMD_PLATFORM_LINUX, reason, cap, &inner_mask);
    sens_in_subst = saved_in_subst;
    subst_depth--;
    tok_mode = saved;
    seg_inner_mask = saved_mask | inner_mask;
    return lvl;
}

/* The words from scan to seg_end, unquoted and joined by single spaces (what
 * eval and watch hand to a shell). Returns the word count; *trunc is set when
 * out was too small. Stops at word ":::" / "::::" when stop_at_colons is set
 * (GNU parallel's argument separator). */
static int join_words(const char *scan, const char *seg_end, char *out, size_t out_size,
                      int stop_at_colons, int *trunc)
{
    char w[1024];
    size_t n = 0;
    int words = 0;
    *trunc = 0;
    out[0] = '\0';
    for (;;) {
        const char *rs, *re;
        int wt = 0;
        if (!next_shell_word(&scan, seg_end, w, sizeof w, &wt, &rs, &re)) break;
        if (stop_at_colons && w[0] == ':' && w[1] == ':' && w[2] == ':') break;
        if (wt) *trunc = 1;
        size_t wl = strlen(w);
        if (words > 0) {
            if (n + 1 < out_size) out[n++] = ' ';
            else *trunc = 1;
        }
        if (n + wl < out_size) {
            memcpy(out + n, w, wl);
            n += wl;
        } else {
            *trunc = 1;
        }
        words++;
    }
    out[n] = '\0';
    return words;
}

static int is_posix_shell_name(const char *tok, size_t len)
{
    static const char *shells[] = { "sh", "bash", "zsh", "dash", "ksh", NULL };
    return tok_in_list(tok, len, shells);
}

/* "sh -c BODY": the options before -c may only be the single-letter flags
 * that change nothing about what BODY does (-l -e -x -u -v, alone or in a
 * cluster with c, as in -lc). Returns 0 for any other form (a script file,
 * -s, a long option). Otherwise *have_body says whether a body word followed,
 * and *positional whether words came after the body ($0 and arguments). */
static int shell_c_form(const char *p, const char *seg_end, char *body, size_t body_size,
                        int *trunc, int *have_body, int *positional)
{
    const char *scan = p;
    const char *ts;
    size_t tl;
    *trunc = 0;
    *have_body = 0;
    *positional = 0;
    body[0] = '\0';
    for (;;) {
        if (!next_token(&scan, &ts, &tl)) return 0;
        if (tl < 2 || ts[0] != '-' || ts[1] == '-') return 0;
        int has_c = 0;
        for (size_t i = 1; i < tl; i++) {
            if (ts[i] == 'c') has_c = 1;
            else if (!strchr("lexuv", ts[i])) return 0;
        }
        if (has_c) break;
    }
    const char *rs, *re;
    if (next_shell_word(&scan, seg_end, body, body_size, trunc, &rs, &re)) {
        char extra[4];
        int et = 0;
        *have_body = 1;
        *positional = next_shell_word(&scan, seg_end, extra, sizeof extra, &et, &rs, &re);
    }
    return 1;
}

/* watch's own options: 0 unknown, 1 known, 2 known and taking a value in the
 * next word. */
static int watch_flag(const char *ts, size_t tl)
{
    static const char *shorts = "dtbegcCpxwr";
    static const char *longs_novalue[] = {
        "--differences", "--no-title", "--beep", "--errexit", "--chgexit", "--color",
        "--no-color", "--precise", "--exec", "--no-wrap", "--no-rerun", NULL
    };
    if (tl >= 2 && ts[1] != '-') {
        if (ts[1] == 'n' || ts[1] == 'q') return tl == 2 ? 2 : 1;
        if (tl == 2 && strchr(shorts, ts[1])) return 1;
        return 0;
    }
    size_t nlen = 0;
    while (nlen < tl && ts[nlen] != '=') nlen++;
    if (tok_eq(ts, nlen, "--interval") || tok_eq(ts, nlen, "--equexit"))
        return nlen == tl ? 2 : 1;
    if (tok_in_list(ts, nlen, longs_novalue)) return 1;
    return 0;
}

/* Options of xargs and parallel that take a value in the next word. Only used
 * to find where the wrapped command starts; a wrong guess can only move the
 * start, and the xargs rule still floors the level. */
static int runner_flag_takes_value(const char *ts, size_t tl)
{
    static const char *takes[] = {
        "-a", "-d", "-E", "-I", "-L", "-n", "-N", "-P", "-s", "-j", "-S",
        "--arg-file", "--delimiter", "--eof", "--max-args", "--max-chars",
        "--max-lines", "--max-procs", "--jobs", "--sshlogin", NULL
    };
    return tok_in_list(ts, tl, takes);
}

/* Classifies the inner line of a command-line wrapper. base is the first
 * word (path-stripped) and p is just past it. Returns 0 when base is not one,
 * or is one in a form that is not read here (a script file, -s). Otherwise
 * *lvl and reason receive the level and why. */
static int classify_line_wrapper(const char *base, size_t bl, const char *p,
                                 const char *seg_end, CmdSafetyLevel *lvl,
                                 char *reason, size_t cap)
{
    char line[1024];
    char inner_reason[256];
    int trunc = 0;
    inner_reason[0] = '\0';
    reason[0] = '\0';

    if (is_posix_shell_name(base, bl)) {
        int have_body = 0, positional = 0;
        if (!shell_c_form(p, seg_end, line, sizeof line, &trunc, &have_body, &positional))
            return 0;
        if (!have_body) {
            *lvl = CMD_UNKNOWN;
            snprintf(reason, cap, "%.*s -c without a command line", (int)bl, base);
            return 1;
        }
        *lvl = classify_inner_line(line, inner_reason, sizeof inner_reason);
        if ((trunc || positional) && *lvl < CMD_UNKNOWN) *lvl = CMD_UNKNOWN;
        if (trunc) snprintf(reason, cap, "%.*s -c: command line too long to classify", (int)bl, base);
        else if (positional && !inner_reason[0])
            snprintf(reason, cap, "%.*s -c: positional arguments follow the command line",
                     (int)bl, base);
        else if (inner_reason[0])
            snprintf(reason, cap, "%.*s -c: %s", (int)bl, base, inner_reason);
        /* else: the body gave no reason; the caller names what raised it. */
        return 1;
    }

    if (tok_eq(base, bl, "eval")) {
        int words = join_words(p, seg_end, line, sizeof line, 0, &trunc);
        if (words == 0) {
            *lvl = CMD_UNKNOWN;
            snprintf(reason, cap, "eval without a command line");
            return 1;
        }
        *lvl = classify_inner_line(line, inner_reason, sizeof inner_reason);
        if (trunc && *lvl < CMD_UNKNOWN) *lvl = CMD_UNKNOWN;
        if (trunc || inner_reason[0])
            snprintf(reason, cap, "eval: %s",
                     trunc ? "command line too long to classify" : inner_reason);
        return 1;
    }

    if (tok_eq(base, bl, "watch")) {
        const char *scan = p;
        const char *ts;
        size_t tl;
        int unknown_flag = 0;
        for (;;) {
            const char *look = scan;
            if (!next_token(&look, &ts, &tl)) break;
            if (tl < 2 || ts[0] != '-') break;
            scan = look;
            if (tok_eq(ts, tl, "--")) break;
            int f = watch_flag(ts, tl);
            if (f == 0) unknown_flag = 1;
            if (f == 2) {
                const char *v;
                size_t vl;
                (void)next_token(&scan, &v, &vl);
            }
        }
        int words = join_words(scan, seg_end, line, sizeof line, 0, &trunc);
        *lvl = words ? classify_inner_line(line, inner_reason, sizeof inner_reason)
                     : CMD_UNKNOWN;
        if (!words) snprintf(reason, cap, "watch without a command");
        else if (trunc || inner_reason[0])
            snprintf(reason, cap, "watch: %s",
                     trunc ? "command line too long to classify" : inner_reason);
        if ((unknown_flag || trunc) && *lvl < CMD_UNKNOWN) *lvl = CMD_UNKNOWN;
        if (unknown_flag && *lvl == CMD_UNKNOWN && (!words || !inner_reason[0]))
            snprintf(reason, cap, "watch: option outside the known-safe set");
        return 1;
    }

    if (tok_eq(base, bl, "xargs") || tok_eq(base, bl, "parallel")) {
        int is_parallel = tok_eq(base, bl, "parallel");
        /* The pipe-target rule, so "xargs cat < list" agrees with
         * "cat list | xargs cat". */
        *lvl = xargs_pipe_level(p);
        snprintf(reason, cap, "%.*s runs a command for each input item", (int)bl, base);
        const char *scan = p;
        const char *ts;
        size_t tl;
        for (;;) {
            const char *look = scan;
            if (!next_token(&look, &ts, &tl)) break;
            if (tl < 2 || ts[0] != '-') break;
            scan = look;
            if (tok_eq(ts, tl, "--")) break;
            if (runner_flag_takes_value(ts, tl)) {
                const char *v;
                size_t vl;
                (void)next_token(&scan, &v, &vl);
            }
        }
        int words;
        if (is_parallel) {
            /* parallel runs the command through a shell: the words, joined. */
            words = join_words(scan, seg_end, line, sizeof line, 1, &trunc);
        } else {
            /* xargs execs it: the raw text, quotes kept. */
            const char *cs = NULL, *ce = NULL;
            const char *w = scan;
            while (next_token(&w, &ts, &tl)) {
                if (!cs) cs = ts;
                ce = ts + tl;
            }
            words = cs ? 1 : 0;
            if (cs) {
                size_t n = (size_t)(ce - cs);
                if (n >= sizeof line) { n = sizeof line - 1; trunc = 1; }
                memcpy(line, cs, n);
                line[n] = '\0';
            }
        }
        if (words) {
            CmdSafetyLevel wl = classify_inner_line(line, inner_reason, sizeof inner_reason);
            if (trunc && wl < CMD_UNKNOWN) wl = CMD_UNKNOWN;
            if (wl > *lvl) {
                *lvl = wl;
                snprintf(reason, cap, "%.*s runs: %s", (int)bl, base,
                         inner_reason[0] ? inner_reason : "a command the rules rate higher");
            }
        }
        return 1;
    }
    return 0;
}

/* 1 when a word's raw text has a quote or an escape in it. */
static int word_has_quoting(const char *ts, size_t tl)
{
    for (size_t i = 0; i < tl; i++) {
        char c = ts[i];
        if (c == '\'' || c == '"' || c == '\\' || c == '`' ||
            (unsigned char)c == 0xE2)
            return 1;
    }
    return 0;
}

/* 1 when an unquoted word can be written back into a command line without
 * changing how it splits or what it means. */
static int word_is_plain(const char *w)
{
    if (!w[0]) return 0;
    for (const char *c = w; *c; c++) {
        if (strchr(" \t\r\n|;&<>()$`'\"=", *c)) return 0;
        if (*c == '\\' && tok_mode == QMODE_POSIX) return 0;
    }
    return 1;
}

/* ----- Sensitive reads -----
 * A command recognised as reading credentials, secrets, the environment or
 * shell history carries CMD_MASK_SENSITIVE beside its class (spec decisions 9
 * and 10). Best effort: a read these rules do not name is not flagged.
 *
 * Two kinds of rule, kept apart on purpose:
 *  - Path and variable rules (sens_scan_text) read the raw text of every
 *    segment under EVERY platform ruleset, so a wrongly detected platform, a
 *    device ruleset that rates the line UNKNOWN early, or a contradicted
 *    session cannot hide them. The text is scanned lexically, quote- and
 *    escape-insensitive, so what sits inside quotes, $(...) and `...`, a
 *    `sh -c` body or an xargs line is seen without relying on the
 *    recursion.
 *  - Command rules (sens_command_rules) need to know the command word, so
 *    they run where classify_linux_segment_raw() has peeled sudo, and only
 *    under LINUX and UNKNOWN (sens_cmd_rules, set per pass). Wrappers
 *    (timeout, nohup, sh -c, ...) reach them through the existing recursion.
 *
 * The first phrase found, in the order the classifier meets the text, is
 * kept in sens_phrase for the whole top-level call; the entry points reset
 * it. It is separate from the class reason so no wrapper prefix touches it. */

#define SENS_CRED "reads credentials"
#define SENS_HIST "reads shell history"
#define SENS_ENV  "reads the environment"
#define SENS_VAR  "reads a secret variable"
#define SENS_STORE "reads stored secrets"
#define SENS_CRON "reads the crontab"
#define SENS_NET_PREFIX "opens a network share"

/* The loopback predicate of the UNC rule (\\localhost\c$ names this
 * machine): one host of localhost, 127.0.0.0/8, ::1 or [::1], with an
 * optional ":digits" port. */
static int sens_loopback_one(const char *h, size_t n)
{
    if (n == 0) return 0;
    if (h[0] == '[') {
        size_t close = 1;
        while (close < n && h[close] != ']') close++;
        if (close >= n || !tok_eq(h + 1, close - 1, "::1")) return 0;
        size_t r = close + 1;
        if (r == n) return 1;
        if (h[r] != ':' || r + 1 >= n) return 0;
        for (size_t i = r + 1; i < n; i++) if (!isdigit((unsigned char)h[i])) return 0;
        return 1;
    }
    size_t colons = 0, last = 0;
    for (size_t i = 0; i < n; i++) if (h[i] == ':') { colons++; last = i; }
    if (colons > 1) return tok_eq(h, n, "::1");
    size_t hn = n;
    if (colons == 1) {
        if (last + 1 >= n) return 0;
        for (size_t i = last + 1; i < n; i++) if (!isdigit((unsigned char)h[i])) return 0;
        hn = last;
    }
    if (tok_eq_ci(h, hn, "localhost")) return 1;
    if (hn < 9 || hn > 15 || memcmp(h, "127.", 4) != 0) return 0;
    int dots = 0;
    size_t seg = 0;
    int val = 0;
    for (size_t i = 0; i < hn; i++) {
        if (h[i] == '.') {
            if (seg == 0) return 0;
            dots++;
            seg = 0;
            val = 0;
        } else if (isdigit((unsigned char)h[i])) {
            val = val * 10 + (h[i] - '0');
            if (++seg > 3 || val > 255) return 0;
        } else return 0;
    }
    return dots == 3 && seg > 0;
}

/* The whole authority is loopback: no comma list, no second host. */
static int sens_is_loopback(const char *h, size_t n)
{
    if (memchr(h, ',', n)) return 0;
    return sens_loopback_one(h, n);
}

static _Thread_local char sens_phrase[CMD_REASON_MAX];
static _Thread_local int sens_cmd_rules = 0;
static _Thread_local int sens_caret_ruleset = 0;   /* the Unknown ruleset: ^ is cmd's escape */

/* The UNC marker: whether it was noted, and the share hosts that came with
 * it, in the order found. Reading over the network is otherwise a read
 * (maintainer, 2026-12-05); a UNC path is not, because Windows sends the
 * user's NTLM hash to the host it names. */
#define SENS_NET_KEEP 4
#define SENS_NET_HOST_MAX 160
static _Thread_local char sens_net_host[SENS_NET_KEEP][SENS_NET_HOST_MAX];
static _Thread_local int sens_net_stored = 0;
static _Thread_local int sens_net_any = 0;

static void sens_net_reset(void)
{
    sens_net_stored = 0;
    sens_net_any = 0;
}

static void sens_note(const char *phrase)
{
    if (!sens_phrase[0]) snprintf(sens_phrase, sizeof sens_phrase, "%s", phrase);
}

/* ----- The work budget of one top-level classification -----
 * Brace alternatives, readings, glob components and nested substitutions
 * multiply: a hostile line under the 1,024-byte cap once took seconds. Every
 * scan below spends from one budget per top-level call, in units of about one
 * character comparison (a glob-matcher step, a byte copied or examined, a
 * name rule tried). When it runs out the scan stops and the line is marked
 * (fail closed): the rules could not finish reading it. Everyday commands
 * spend a few thousand units and long ones under 50,000 (the busiest of an
 * 8,500-line corpus, 42,000). A line that uses the budget up takes about
 * 1.5 ms at -O2 for the reviews' brace and glob inputs and about 20 ms for
 * the slowest known (deeply nested substitutions), inside the 50 ms bound, so
 * a batch of hostile commands cannot freeze the window. A
 * long plain line costs about two units a byte, so the limit grows by
 * SENS_WORK_PER_BYTE for each byte of the command: the time stays linear in
 * its length, and a long harmless line (a pasted history entry) is read in
 * full rather than marked. */
#define SENS_COMPLEX "too complex to check for secret reads"
#define SENS_WORK_MAX ((size_t)250000)
#define SENS_WORK_PER_BYTE ((size_t)8)
static _Thread_local size_t sens_work = 0;
static _Thread_local size_t sens_work_limit = SENS_WORK_MAX;
static _Thread_local int sens_work_out = 0;
static _Thread_local int sens_core_depth = 0;   /* classify_core() nesting */

/* A fresh budget for a top-level call on a command of `len` bytes. */
static void sens_work_reset(size_t len)
{
    sens_work = 0;
    sens_work_out = 0;
    sens_work_limit = len < ((size_t)-1 - SENS_WORK_MAX) / SENS_WORK_PER_BYTE
                          ? SENS_WORK_MAX + len * SENS_WORK_PER_BYTE
                          : (size_t)-1;
}

/* Spends `units`; 1 (and the line marked) once the budget is gone. */
static int sens_spend(size_t units)
{
    if (sens_work_out) return 1;
    if (units > sens_work_limit - sens_work) {
        sens_work_out = 1;
        sens_note(SENS_COMPLEX);
        return 1;
    }
    sens_work += units;
    return 0;
}

/* Notes that the command opens a network share (a UNC path), with the host
 * when one is known. The marker rides the sensitive bit, so the command
 * never runs unattended. The hosts are kept apart from the first-found
 * phrase and used only when no credential, history or environment phrase
 * exists, so "cat ~/.ssh/id_rsa > //h/s/x" still says what it reads. A host
 * longer than the room keeps its tail, which is its domain. */
static void sens_note_net(const char *host, size_t host_len)
{
    sens_net_any = 1;
    if (!host || host_len == 0) return;
    if (host_len >= SENS_NET_HOST_MAX) {
        host += host_len - (SENS_NET_HOST_MAX - 1);
        host_len = SENS_NET_HOST_MAX - 1;
    }
    for (int i = 0; i < sens_net_stored; i++)
        if (strlen(sens_net_host[i]) == host_len && ci_memcmp(sens_net_host[i], host, host_len) == 0)
            return;
    if (sens_net_stored >= SENS_NET_KEEP) return;
    memcpy(sens_net_host[sens_net_stored], host, host_len);
    sens_net_host[sens_net_stored][host_len] = '\0';
    sens_net_stored++;
}

/* "opens a network share: a, b" in at most CMD_REASON_MAX - 1 bytes; each name
 * that does not fit is cut from its head ("...tail"). 0 when nothing was
 * noted. */
static int sens_net_phrase_build(char *out, size_t cap)
{
    if (!sens_net_any) return 0;
    int shown = sens_net_stored > 3 ? 3 : sens_net_stored;
    if (shown == 0) {
        snprintf(out, cap, "%s", SENS_NET_PREFIX);
        return 1;
    }
    size_t room = cap - 1 - (sizeof SENS_NET_PREFIX ": " - 1);
    size_t each = (room - (size_t)(shown - 1) * 2) / (size_t)shown;
    size_t o = (size_t)snprintf(out, cap, "%s: ", SENS_NET_PREFIX);
    for (int i = 0; i < shown; i++) {
        const char *h = sens_net_host[i];
        size_t hl = strlen(h);
        if (i > 0 && o + 2 < cap) { out[o++] = ','; out[o++] = ' '; }
        if (hl <= each) {
            memcpy(out + o, h, hl);
            o += hl;
        } else {
            memcpy(out + o, "...", 3);
            memcpy(out + o + 3, h + hl - (each - 3), each - 3);
            o += each;
        }
    }
    out[o] = '\0';
    return 1;
}

static int sens_ci_eq(const char *a, size_t al, const char *lit)
{
    return tok_eq_ci(a, al, lit);
}

static int sens_ci_prefix(const char *a, size_t al, const char *lit)
{
    return tok_prefix_ci(a, al, lit);
}

static int sens_ci_suffix(const char *a, size_t al, const char *lit)
{
    size_t ll = strlen(lit);
    return al >= ll && ci_memcmp(a + al - ll, lit, ll) == 0;
}

/* 1 when a variable NAME holds a secret by its spelling: contains SECRET,
 * TOKEN, PASSWORD, PASSWD, PRIVATE, API_KEY or ACCESS_KEY, starts with AWS_,
 * ends in DATABASE_URL (a URL with its password), case-insensitive; or ends
 * in an upper-case _PWD (MYSQL_PWD: a lower-case "orig_pwd" is a directory),
 * except the directory names OLD_PWD, ORIG_PWD, SAVED_PWD, PREV_PWD and
 * LAST_PWD (SAVED_DB_PWD is still a password). */
static int sens_name_is_secret(const char *n, size_t len)
{
    static const char *const needles[] = {
        "SECRET", "TOKEN", "PASSWORD", "PASSWD", "PRIVATE", "API_KEY", "ACCESS_KEY", NULL
    };
    static const char *const dirs[] = { "OLD", "ORIG", "SAVED", "PREV", "LAST", NULL };
    if (len >= 4 && ci_memcmp(n, "AWS_", 4) == 0) return 1;
    if (sens_ci_suffix(n, len, "DATABASE_URL")) return 1;
    if (len > 4 && memcmp(n + len - 4, "_PWD", 4) == 0 && !tok_in_list(n, len - 4, dirs)) return 1;
    for (int i = 0; needles[i]; i++) {
        size_t nl = strlen(needles[i]);
        for (size_t j = 0; j + nl <= len; j++)
            if (ci_memcmp(n + j, needles[i], nl) == 0) return 1;
    }
    return 0;
}

/* Decodes the ANSI-C quoted string $'...' whose '$' is at s[*pi] (s[*pi + 1]
 * is the quote) into out from o, at most up to cap - 1; returns the new
 * length and leaves *pi on the closing quote (or at n - 1). \xHH, \NNN
 * (octal), \n \t \r \a \b \f \v \e and \c (any other character
 * itself, so \\ \' \" ) are read as bash reads them. A NUL is dropped, or with
 * nul_cut ends the string as bash ends it ($'.env\0x' is ".env"); either way
 * sens_ansi_nul is set, so the caller can add the cut reading. Never writes
 * more bytes than it consumes. */
static _Thread_local int sens_ansi_nul = 0;   /* a decoded NUL was seen */

static size_t sens_ansi_c_x(const char *s, size_t n, size_t *pi, char *out, size_t o, size_t cap,
                            int nul_cut)
{
    size_t i = *pi + 2;
    int cut = 0;
    for (; i < n && s[i] != '\''; i++) {
        int v = (unsigned char)s[i];
        if (s[i] == '\\' && i + 1 < n) {
            char e = s[++i];
            switch (e) {
            case 'n': v = '\n'; break;
            case 't': v = '\t'; break;
            case 'r': v = '\r'; break;
            case 'a': v = '\a'; break;
            case 'b': v = '\b'; break;
            case 'f': v = '\f'; break;
            case 'v': v = '\v'; break;
            case 'e': case 'E': v = 0x1b; break;
            case 'x': {
                int k = 0;
                v = 0;
                while (k < 2 && i + 1 < n && isxdigit((unsigned char)s[i + 1])) {
                    char h = s[++i];
                    v = v * 16 + (h <= '9' ? h - '0' : (h | 0x20) - 'a' + 10);
                    k++;
                }
                if (!k) v = 'x';
                break;
            }
            default:
                if (e >= '0' && e <= '7') {
                    int k = 1;
                    v = e - '0';
                    while (k < 3 && i + 1 < n && s[i + 1] >= '0' && s[i + 1] <= '7') {
                        v = v * 8 + (s[++i] - '0');
                        k++;
                    }
                    v &= 0xFF;
                } else {
                    v = (unsigned char)e;
                }
            }
        }
        if (v == 0) {
            sens_ansi_nul = 1;
            cut = nul_cut;
        }
        if (v != 0 && !cut && o + 1 < cap) out[o++] = (char)v;
    }
    *pi = i < n ? i : n - 1;
    return o;
}

static size_t sens_ansi_c(const char *s, size_t n, size_t *pi, char *out, size_t o, size_t cap)
{
    return sens_ansi_c_x(s, n, pi, out, o, cap, 0);
}

/* Where ANSI-C quoting can open: a "$'" outside single and double quotes,
 * its '$' not escaped. The '$' that ends a single-quoted string ('^$') or
 * sits inside double quotes ("x$'") opens nothing. Feed every byte, in
 * order, to sens_quote_step(); it answers 1 when the byte at i is the '$'
 * of a real "$'" start, and 2 when it is the '$' of a real "$\"" (locale
 * quoting, a double-quoted string once translated). */
typedef struct { int sq, dq, esc, dq_ansi; } SensQuote;

static int sens_quote_step(SensQuote *q, const char *s, size_t n, size_t i)
{
    char c = s[i];
    int esc = q->esc;
    q->esc = 0;
    if (q->sq) {
        if (c == '\'') q->sq = 0;
        return 0;
    }
    if (esc) return 0;
    if (c == '\\') { q->esc = 1; return 0; }
    if (c == '"') { q->dq = !q->dq; return 0; }
    /* dq_ansi: bash 5.3 decodes $'...' in the word of a double-quoted
     * "${x:-$'...'}"; that reading opens it inside double quotes too */
    if (q->dq) return q->dq_ansi && c == '$' && i + 1 < n && s[i + 1] == '\'';
    if (c == '\'') { q->sq = 1; return 0; }
    if (c == '$' && i + 1 < n && s[i + 1] == '"') return 2;
    return c == '$' && i + 1 < n && s[i + 1] == '\'';
}

/* A word with the quotes and escapes of every reading taken off ($'...'
 * decoded where it really opens, sens_quote_step()), copied to out
 * (NUL-terminated, truncated to cap). */
static int sens_plain(const char *tok, size_t len, char *out, size_t cap)
{
    size_t o = 0;
    int cut = 0;
    SensQuote q = { 0, 0, 0, 0 };
    for (size_t i = 0; i < len; i++) {
        char c = tok[i];
        if (sens_quote_step(&q, tok, len, i) == 1) {
            o = sens_ansi_c(tok, len, &i, out, o, cap);
            if (o + 1 >= cap) { cut = 1; break; }
            continue;
        }
        if (c == '\'' || c == '"' || c == '\\') continue;
        if (o + 1 >= cap) { cut = 1; break; }
        out[o++] = c;
    }
    out[o] = '\0';
    return cut;
}

/* 1 when a variable NAME holds the path of a secret file: HISTFILE,
 * KUBECONFIG, PGPASSFILE (case-insensitive). Its value is not a secret;
 * the file it names is, so it counts only where a command may read it. */
static int sens_name_is_secret_path(const char *n, size_t len)
{
    static const char *const names[] = { "HISTFILE", "KUBECONFIG", "PGPASSFILE", NULL };
    for (int i = 0; names[i]; i++)
        if (sens_ci_eq(n, len, names[i])) return 1;
    return 0;
}

/* Set while sens_scan_text() reads a segment whose command only names a
 * path ("echo", "ls -l", "test -f"): a variable holding a secret file's path
 * is then not a read of the secret. */
static _Thread_local int sens_path_names_only = 0;

static int sens_var_is_secret(const char *n, size_t len)
{
    return sens_name_is_secret(n, len) || (!sens_path_names_only && sens_name_is_secret_path(n, len));
}

/* The $VAR, ${VAR...}, %VAR%, $env:VAR and ${env:VAR} forms in one word
 * (spaces and shell operators already split it). */
static int sens_var_in_word(const char *t, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        if (t[i] == '$' && i + 1 < n) {
            size_t j = i + 1;
            if (t[j] == '{') {
                size_t k = j + 1;
                size_t close = k;
                while (close < n && t[close] != '}') close++;
                size_t after = j;   /* where the scan resumes */
                if (k < close && t[k] == '!') {
                    char last = t[close - 1];
                    if (close - 1 > k && (last == '*' || last == '@')) return 1;
                    after = close;
                } else {
                    if (k < close && t[k] == '#') k++;
                    if (close - k >= 4 && ci_memcmp(t + k, "env:", 4) == 0) k += 4;
                    size_t nl = var_name_len(t + k, t + close);
                    if (nl > 0 && sens_var_is_secret(t + k, nl)) return 1;
                    /* The operator and operand ("${X:-$TOKEN}") are scanned
                     * for references too, one pass over the same word. */
                    if (nl > 0) after = k + nl - 1;
                }
                i = after;
                continue;
            }
            if (n - j >= 4 && ci_memcmp(t + j, "env:", 4) == 0) j += 4;
            size_t nl = var_name_len(t + j, t + n);
            if (nl > 0) {
                if (sens_var_is_secret(t + j, nl)) return 1;
                i = j + nl - 1;
            }
        } else if (t[i] == '%') {
            size_t nl = var_name_len(t + i + 1, t + n);
            if (nl > 0 && i + 1 + nl < n && t[i + 1 + nl] == '%') {
                if (sens_var_is_secret(t + i + 1, nl)) return 1;
                i += nl + 1;
            }
        }
    }
    return 0;
}

/* The next non-empty '/'-separated component of [*p, end). */
static int sens_comp_next(const char **p, const char *end, const char **s, size_t *l)
{
    while (*p < end && **p == '/') (*p)++;
    if (*p >= end) return 0;
    *s = *p;
    while (*p < end && **p != '/') (*p)++;
    *l = (size_t)(*p - *s);
    return 1;
}

/* A glob-bearing path token ('*', '?', '[' or '{' and a '/') is sensitive
 * when it lies under a home directory's dot-entries (~/. $HOME/. /root/.
 * /home/<x>/.) or names .ssh, .aws, .kube, .gnupg or .config/gcloud: so
 * the glob in a dot-entry of the home directory is sensitive, while a
 * release-file glob under /etc and a bare listing of /home are not. */
static int sens_glob_path_sensitive(const char *t, size_t n)
{
    static const char *const homes[] = {
        "~/.", "$HOME/.", "${HOME}/.", "%USERPROFILE%/.", "/root/.", NULL
    };
    static const char *const names[] = {
        ".ssh", ".aws", ".kube", ".gnupg", ".config/gcloud", NULL
    };
    int glob = 0, slash = 0;
    for (size_t i = 0; i < n; i++) {
        if (strchr("*?[{", t[i])) glob = 1;
        if (t[i] == '/') slash = 1;
    }
    if (!glob || !slash) return 0;
    for (int i = 0; homes[i]; i++)
        if (sens_ci_prefix(t, n, homes[i])) return 1;
    if (sens_ci_prefix(t, n, "/home/")) {
        size_t j = 6;
        while (j < n && t[j] != '/') j++;
        if (j > 6 && j + 1 < n && t[j] == '/' && t[j + 1] == '.') return 1;
    }
    for (int i = 0; names[i]; i++) {
        size_t nl = strlen(names[i]);
        for (size_t j = 0; j + nl <= n; j++)
            if (ci_memcmp(t + j, names[i], nl) == 0) return 1;
    }
    return 0;
}

/* "wg0.conf", "wg-quick.conf"-style names: wg, digits or a dash tail, .conf. */
static int sens_name_is_wg(const char *n, size_t len)
{
    size_t i = 2;
    while (i + 5 < len && (isalnum((unsigned char)n[i]) || n[i] == '-' || n[i] == '_')) i++;
    return i + 5 == len;
}

/* The phrase for one component cs[0..cl) of a path, given the component
 * before it, whether it is the last one and whether a "proc" came before. */
static const char *sens_comp_phrase(const char *cs, size_t cl, const char *prev, size_t prev_len,
                                    int last, int saw_proc)
{
    (void)sens_spend(64);   /* about sixty name rules */
    if (sens_ci_eq(cs, cl, ".ssh") ||
        sens_ci_prefix(cs, cl, "id_rsa") || sens_ci_prefix(cs, cl, "id_ed25519") ||
        sens_ci_prefix(cs, cl, "id_ecdsa") || sens_ci_prefix(cs, cl, "id_dsa") ||
        sens_ci_suffix(cs, cl, ".pem") || sens_ci_suffix(cs, cl, ".key") ||
        sens_ci_eq(cs, cl, ".netrc") || sens_ci_eq(cs, cl, "_netrc") ||
        sens_ci_eq(cs, cl, ".pgpass") || sens_ci_eq(cs, cl, ".my.cnf") ||
        sens_ci_eq(cs, cl, ".mylogin.cnf") || sens_ci_eq(cs, cl, "wp-config.php") ||
        sens_ci_eq(cs, cl, ".npmrc") || sens_ci_eq(cs, cl, ".pypirc") ||
        sens_ci_eq(cs, cl, ".terraformrc") || sens_ci_eq(cs, cl, ".vault-token") ||
        sens_ci_eq(cs, cl, "credentials.json") || sens_ci_eq(cs, cl, "secrets.yml") ||
        sens_ci_eq(cs, cl, "secrets.yaml") ||
        sens_ci_suffix(cs, cl, ".p12") || sens_ci_suffix(cs, cl, ".pfx") ||
        sens_ci_suffix(cs, cl, ".kdbx") ||
        (sens_ci_prefix(cs, cl, "ssh_host_") &&
         (sens_ci_suffix(cs, cl, "_key") || memchr(cs, '*', cl) || memchr(cs, '?', cl) ||
          memchr(cs, '[', cl))) ||
        (prev && sens_ci_eq(prev, prev_len, "ssh") &&
         (memchr(cs, '*', cl) || memchr(cs, '?', cl) || memchr(cs, '[', cl))) ||
        sens_ci_eq(cs, cl, ".htpasswd") || sens_ci_prefix(cs, cl, "terraform.tfstate") ||
        sens_ci_suffix(cs, cl, ".keytab") || sens_ci_suffix(cs, cl, ".tfstate") ||
        sens_ci_eq(cs, cl, "application_default_credentials.json") ||
        sens_ci_eq(cs, cl, ".s3cfg") || sens_ci_eq(cs, cl, ".boto") ||
        sens_ci_suffix(cs, cl, ".ppk") || sens_ci_suffix(cs, cl, ".ovpn") ||
        sens_ci_suffix(cs, cl, ".tfvars") || sens_ci_suffix(cs, cl, ".tfvars.json") ||
        sens_ci_eq(cs, cl, "credentials.tfrc.json") ||
        (sens_ci_prefix(cs, cl, "wg") && sens_ci_suffix(cs, cl, ".conf") &&
         sens_name_is_wg(cs, cl)) ||
        (sens_ci_prefix(cs, cl, "client_secret") && sens_ci_suffix(cs, cl, ".json")) ||
        (prev && sens_ci_eq(prev, prev_len, ".docker") && sens_ci_eq(cs, cl, "config.json")) ||
        (prev && sens_ci_eq(prev, prev_len, "gh") && sens_ci_eq(cs, cl, "hosts.yml")) ||
        sens_ci_eq(cs, cl, ".git-credentials") ||
        (last && (sens_ci_eq(cs, cl, ".env") || sens_ci_prefix(cs, cl, ".env."))) ||
        (prev && sens_ci_eq(prev, prev_len, ".aws") && sens_ci_eq(cs, cl, "credentials")) ||
        (prev && sens_ci_eq(prev, prev_len, ".kube") && sens_ci_eq(cs, cl, "config")) ||
        (prev && sens_ci_eq(prev, prev_len, "etc") &&
         (sens_ci_eq(cs, cl, "shadow") || sens_ci_eq(cs, cl, "gshadow") ||
          sens_ci_eq(cs, cl, "shadow-") || sens_ci_eq(cs, cl, "gshadow-") ||
          sens_ci_eq(cs, cl, "sudoers") || sens_ci_eq(cs, cl, "sudoers.d"))))
        return SENS_CRED;
    if (sens_ci_eq(cs, cl, ".history") || sens_ci_suffix(cs, cl, "_history") ||
        sens_ci_eq(cs, cl, "ConsoleHost_history.txt"))
        return SENS_HIST;
    if (saw_proc && sens_ci_eq(cs, cl, "environ")) return SENS_ENV;
    return NULL;
}

/* Names a glob component is tried against: a pattern that can match one of
 * them ("shad*", ".en?", "enviro?") names it. */
static const char *const sens_glob_names[] = {
    ".ssh", "id_rsa", "id_ed25519", "id_ecdsa", "id_dsa", ".netrc", "_netrc", ".pgpass",
    ".my.cnf", ".mylogin.cnf", "wp-config.php", ".npmrc", ".pypirc", ".terraformrc",
    ".vault-token", "credentials.json", "secrets.yml", "secrets.yaml", ".htpasswd", ".s3cfg",
    ".boto", ".git-credentials", ".env", "shadow", "gshadow", "shadow-", "gshadow-", "sudoers",
    "sudoers.d", "credentials", "config", "hosts.yml", "config.json", ".history",
    ".bash_history", ".zsh_history", "environ", "application_default_credentials.json",
    "terraform.tfstate", NULL
};

/* Extensions that make any file a secret: a glob that can end in one of them
 * with the extension's first two characters fixed ("server.k*", "*.p?m")
 * names it. */
static const char *const sens_glob_exts[] = {
    ".pem", ".key", ".p12", ".pfx", ".kdbx", ".ppk", ".ovpn", ".tfvars", ".keytab",
    ".tfstate", NULL
};

/* One position of a glob: '*' (any run), '?' or a "[...]" class (any one
 * character; a class is read as a wildcard, never missing a match), or a
 * literal character. */
#define SENS_GT_STAR 0
#define SENS_GT_ANY 1
#define SENS_GT_LIT 2
#define SENS_GLOB_TOKS 128

typedef struct {
    unsigned char kind;
    char c;
} SensGlobTok;

/* Splits p[0..pl) into positions, a run of '*' collapsed into one. Returns
 * the count, or -1 when there are more than SENS_GLOB_TOKS. */
static int sens_glob_tokens(const char *p, size_t pl, SensGlobTok *t)
{
    int n = 0;
    static const char delims[] = ":=.";
    unsigned char no_close[3] = { 0, 0, 0 };
    for (size_t i = 0; i < pl;) {
        SensGlobTok k;
        if (p[i] == '*') {
            while (i < pl && p[i] == '*') i++;
            k.kind = SENS_GT_STAR;
            k.c = '*';
        } else if (p[i] == '?') {
            i++;
            k.kind = SENS_GT_ANY;
            k.c = '?';
        } else if (p[i] == '[') {
            size_t e = i + 1;
            if (e < pl && (p[e] == '!' || p[e] == '^')) e++;
            if (e < pl && p[e] == ']') e++;
            while (e < pl && p[e] != ']') {
                /* "[:alpha:]", "[=w=]", "[.x.]" inside the class: their ']'
                 * does not close it ("shado[[:alpha:]]" is one position).
                 * A delimiter with no close left is not searched again, so
                 * the scan stays linear. */
                const char *dl = p[e] == '[' && e + 1 < pl && p[e + 1] ? strchr(delims, p[e + 1]) : NULL;
                if (dl && !no_close[dl - delims]) {
                    size_t q = e + 2;
                    while (q + 1 < pl && !(p[q] == *dl && p[q + 1] == ']')) q++;
                    if (q + 1 < pl) { e = q + 2; continue; }
                    no_close[dl - delims] = 1;
                }
                e++;
            }
            if (e < pl) {
                i = e + 1;
                k.kind = SENS_GT_ANY;
                k.c = '?';
            } else {
                i++;
                k.kind = SENS_GT_LIT;
                k.c = '[';
            }
        } else {
            k.kind = SENS_GT_LIT;
            k.c = p[i++];
        }
        if (n >= SENS_GLOB_TOKS) return -1;
        t[n++] = k;
    }
    return n;
}

static int sens_glob_tok_eq(const SensGlobTok *k, char c)
{
    return k->kind == SENS_GT_ANY || tolower((unsigned char)k->c) == tolower((unsigned char)c);
}

/* Case-insensitive match of glob positions t[0..n) against s[0..sl). The
 * iterative form with one backtrack point (the last '*'): O(n * sl), never
 * exponential, whatever the pattern. */
static int sens_glob_match_toks(const SensGlobTok *t, int n, const char *s, size_t sl)
{
    int ti = 0, star_t = -1;
    size_t si = 0, star_s = 0;
    size_t steps = 1;
    while (si < sl) {
        steps++;
        if (ti < n && t[ti].kind == SENS_GT_STAR) {
            star_t = ++ti;
            star_s = si;
            continue;
        }
        if (ti < n && sens_glob_tok_eq(&t[ti], s[si])) {
            ti++;
            si++;
            continue;
        }
        if (star_t < 0) { (void)sens_spend(steps); return 0; }
        ti = star_t;
        si = ++star_s;
    }
    while (ti < n && t[ti].kind == SENS_GT_STAR) ti++;
    (void)sens_spend(steps + (size_t)n);
    return ti == n;
}

/* 1 on a match, 0 on none, -1 when the glob has more positions than the
 * matcher keeps (the caller fails closed). */
static int sens_glob_match(const char *p, size_t pl, const char *s, size_t sl)
{
    SensGlobTok t[SENS_GLOB_TOKS];
    int n = sens_glob_tokens(p, pl, t);
    if (n < 0) return -1;
    return sens_glob_match_toks(t, n, s, sl);
}

/* 1 when the glob t[0..n) matches some name ending in ext, with the ext's
 * first two characters taken by fixed positions of the glob (a '*' may cover
 * the rest of the ext, and anything before it). reach[j] is whether the
 * positions so far can have matched ext[0..j); j == 0 is "still before the
 * ext". */
static int sens_glob_ends_in(const SensGlobTok *t, int n, const char *ext)
{
    size_t el = strlen(ext);
    unsigned char reach[16], next[16];
    if (el < 2 || el >= sizeof reach) return 0;
    if (sens_spend((size_t)n * (el + 1) + 1)) return 0;
    memset(reach, 0, sizeof reach);
    reach[0] = 1;
    for (int i = 0; i < n; i++) {
        memset(next, 0, sizeof next);
        for (size_t j = 0; j <= el; j++) {
            if (!reach[j]) continue;
            if (t[i].kind == SENS_GT_STAR) {
                next[j] = 1;
                if (j >= 2)
                    for (size_t k = j; k <= el; k++) next[k] = 1;
            } else {
                if (j == 0) next[0] = 1;
                if (j < el && sens_glob_tok_eq(&t[i], ext[j])) next[j + 1] = 1;
            }
        }
        memcpy(reach, next, sizeof reach);
    }
    return reach[el];
}

/* Parent directories whose children are sensitive by name ("etc/shadow",
 * ".aws/credentials"): a glob parent that can be one of them is tried as it.
 * A glob that does not open with '.', '?' or '[' cannot match a dot-name. */
static const char *const sens_glob_parents[] = { "etc", ".aws", ".kube", ".docker", "gh", "ssh", NULL };

/* The phrase a glob component cs[0..cl) names, NULL when none. A sensitive
 * name must match it with enough fixed positions (a literal, '?' or a class;
 * '*' fixes nothing): one when the name is sensitive only because of its
 * parent and the parent is that one (etc/s*, proc/1/en*), two for a dot-file
 * glob (".e*"), three elsewhere ("*_rsa"). "*.json" is judged by its
 * extension alone, so "*.json" and "*.yml" name nothing. */
static const char *sens_glob_comp_phrase(const char *cs, size_t cl, const char *prev,
                                         size_t prev_len, int last, int saw_proc, int under_proc)
{
    SensGlobTok t[SENS_GLOB_TOKS];
    int n = sens_glob_tokens(cs, cl, t);
    if (n < 0) return SENS_COMPLEX;   /* too many positions to judge: fail closed */
    if (sens_spend(cl + 1)) return SENS_COMPLEX;
    size_t fixed = 0;
    int first_fixed = -1;
    for (int i = 0; i < n; i++)
        if (t[i].kind != SENS_GT_STAR) {
            fixed++;
            if (first_fixed < 0) first_fixed = i;
        }
    int ext_form = n > 0 && t[0].kind == SENS_GT_STAR && first_fixed == 1 &&
                   t[1].kind == SENS_GT_LIT && t[1].c == '.';
    int parent = under_proc;
    for (int i = 0; sens_glob_parents[i] && prev; i++)
        if (sens_ci_eq(prev, prev_len, sens_glob_parents[i]) && strcmp(sens_glob_parents[i], "gh"))
            parent = 1;
    if (prev && (sens_ci_eq(prev, prev_len, ".ssh") || sens_ci_eq(prev, prev_len, ".gnupg")))
        parent = 1;
    size_t elsewhere = (cl > 0 && cs[0] == '.') ? 2 : 3;
    /* Too few fixed positions to name anything: one is the least a name
     * needs (under a sensitive parent), two otherwise, and an extension
     * needs two. "*" and a run of them name nothing, at no cost. */
    if (fixed < (parent ? 1u : 2u)) return NULL;
    if (!ext_form) {
        for (int g = 0; sens_glob_names[g]; g++) {
            const char *nm = sens_glob_names[g];
            size_t nl = strlen(nm);
            if (!sens_glob_match_toks(t, n, nm, nl)) continue;
            if (sens_work_out) return SENS_COMPLEX;
            const char *ph = sens_comp_phrase(nm, nl, prev, prev_len, last, saw_proc);
            if (!ph) continue;
            int by_parent = sens_comp_phrase(nm, nl, NULL, 0, last, 0) == NULL;
            if (fixed >= ((by_parent && parent) ? 1 : elsewhere)) return ph;
        }
    }
    for (int e = 0; sens_glob_exts[e]; e++)
        if (sens_glob_ends_in(t, n, sens_glob_exts[e])) return SENS_CRED;
    return sens_work_out ? SENS_COMPLEX : NULL;
}

static int sens_has_glob(const char *s, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (s[i] == '*' || s[i] == '?' || s[i] == '[') return 1;
    return 0;
}

#define SENS_PATH_DEPTH 64

/* The phrase for one path-like token, NULL when it names nothing sensitive.
 * Components are separated by '/', and by '\' once the caller has turned it
 * into '/'. "." is skipped and ".." steps back, so "/etc/x/../shadow" is
 * /etc/shadow. */
static const char *sens_path_phrase(const char *t, size_t n)
{
    const char *p = t;
    const char *end = t + n;
    const char *cs = NULL, *ns = NULL;
    size_t cl = 0, nl = 0;
    const char *st[SENS_PATH_DEPTH];
    size_t sl[SENS_PATH_DEPTH];
    unsigned char sproc[SENS_PATH_DEPTH];   /* the component can be "proc" */
    int depth = 0;
    int have_next = sens_comp_next(&p, end, &ns, &nl);
    while (have_next) {
        cs = ns; cl = nl;
        have_next = sens_comp_next(&p, end, &ns, &nl);
        int last = !have_next;
        if (cl == 1 && cs[0] == '.') continue;
        if (cl == 2 && cs[0] == '.' && cs[1] == '.') {
            if (depth > 0) depth--;
            continue;
        }
        const char *prev = depth > 0 ? st[depth - 1] : NULL;
        size_t prev_len = depth > 0 ? sl[depth - 1] : 0;
        int saw_proc = 0;
        for (int i = 0; i < depth; i++)
            if (sproc[i]) saw_proc = 1;
        int under_proc = depth >= 2 && sproc[depth - 2];
        if (sens_spend((size_t)depth + 1)) return SENS_COMPLEX;
        const char *ph = sens_comp_phrase(cs, cl, prev, prev_len, last, saw_proc);
        if (ph) return ph;
        /* Any length: the matcher is linear, and a glob with more positions
         * than it keeps marks (sens_glob_comp_phrase). */
        int glob = sens_has_glob(cs, cl);
        if (glob) {
            ph = sens_glob_comp_phrase(cs, cl, prev, prev_len, last, saw_proc, under_proc);
            if (ph) return ph;
        }
        /* Under a parent of only '*' a glob leaf needs three characters
         * that are not '*' ("*" + "/shado?" names, "*" + "/s*" does not). */
        int weak = 0;
        if (glob && prev) {
            size_t ps = 0, lf = 0;
            while (ps < prev_len && prev[ps] == '*') ps++;
            for (size_t k = 0; k < cl; k++) if (cs[k] != '*') lf++;
            weak = ps == prev_len && lf < 3;
        }
        if (prev && !weak && sens_has_glob(prev, prev_len)) {
            /* "/e*" + "/shadow", "/e?c" + "/shado?": the glob parent tried as
             * each parent that makes a name sensitive. */
            for (int i = 0; sens_glob_parents[i]; i++) {
                const char *pn = sens_glob_parents[i];
                if (pn[0] == '.' && prev[0] != '.' && prev[0] != '?' && prev[0] != '[') continue;
                int gm = sens_glob_match(prev, prev_len, pn, strlen(pn));
                if (gm < 0) return SENS_COMPLEX;
                if (!gm) continue;
                ph = glob ? sens_glob_comp_phrase(cs, cl, pn, strlen(pn), last, saw_proc, under_proc)
                          : sens_comp_phrase(cs, cl, pn, strlen(pn), last, saw_proc);
                if (ph) return ph;
            }
        }
        if (sens_work_out) return SENS_COMPLEX;
        if (depth == SENS_PATH_DEPTH) {
            memmove(st, st + 1, sizeof st[0] * (SENS_PATH_DEPTH - 1));
            memmove(sl, sl + 1, sizeof sl[0] * (SENS_PATH_DEPTH - 1));
            memmove(sproc, sproc + 1, sizeof sproc[0] * (SENS_PATH_DEPTH - 1));
            depth--;
        }
        st[depth] = cs;
        sl[depth] = cl;
        /* "/pro?/self/environ": a glob that can be "proc" counts as it */
        int pm = glob ? sens_glob_match(cs, cl, "proc", 4) : 0;   /* -1: too many positions */
        if (sens_spend(0)) return SENS_COMPLEX;                     /* the match spent the budget */
        sproc[depth] = (unsigned char)(sens_ci_eq(cs, cl, "proc") || pm != 0);
        depth++;
    }
    return sens_glob_path_sensitive(t, n) ? SENS_CRED : NULL;
}

/* One normalised reading of a segment's text: quotes (and the typographic
 * quotes PowerShell accepts) removed; a backslash removed (POSIX escape) or
 * turned into '/' (Windows separator); a backtick turned into a space (POSIX
 * substitution) or removed (PowerShell escape). With `ansi`, ANSI-C quoting
 * ($'...') is decoded where it really opens (sens_quote_step()), a NUL in it
 * dropped or, with SENS_ANSI_NUL_CUT, ending it, and inside double quotes as
 * well with SENS_ANSI_IN_DQ; the '$' of a locale string ($"...") is dropped.
 * Without it "$'" and "$\"" are read as plain text. The scan reads
 * all the readings, and the decoded ones only in addition to the plain one,
 * so none of them hides a name. */
#define SENS_ANSI 1
#define SENS_ANSI_NUL_CUT 2
#define SENS_ANSI_IN_DQ 4
static size_t sens_normalise(const char *seg, size_t n, char *out, int bs_sep, int bt_remove,
                             int ansi)
{
    size_t o = 0;
    SensQuote q = { 0, 0, 0, (ansi & SENS_ANSI_IN_DQ) != 0 };
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)seg[i];
        int qs = ansi ? sens_quote_step(&q, seg, n, i) : 0;
        if (qs == 2) continue;   /* $"...": the '$' of a locale string */
        if (qs) {
            o = sens_ansi_c_x(seg, n, &i, out, o, n + 1, (ansi & SENS_ANSI_NUL_CUT) != 0);
            continue;
        }
        if (c == '\'' || c == '"') continue;
        if (c == 0xE2 && i + 2 < n && (unsigned char)seg[i + 1] == 0x80 &&
            (unsigned char)seg[i + 2] >= 0x98 && (unsigned char)seg[i + 2] <= 0x9E) {
            i += 2;
            continue;
        }
        if (c == '\\') { if (bs_sep) out[o++] = '/'; continue; }
        if (c == '`') { if (!bt_remove) out[o++] = ' '; continue; }
        out[o++] = (char)c;
    }
    out[o] = '\0';
    return o;
}

static int sens_is_word_break(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == ';' || c == '|' ||
           c == '&' || c == '<' || c == '>' || c == '(' || c == ')';
}

/* ----- Where a command opens a network share, read from its decoded words -----
 *
 * The text of a segment is decoded the way a shell reads it ('...', "...",
 * $'...' and backslashes resolved), into words, each tagged as an ordinary
 * word or the target of a redirection. A second reading keeps backslashes
 * (a Windows path). On the words: a UNC path (\\host\share or //host/share,
 * also after "--opt="). echo and printf only print their arguments, and
 * grep, sed and awk take a pattern or a script, which is data and not a
 * path. */

#define SENS_W_ARG 1
#define SENS_W_REDIR 2

/* Decodes seg[0..n) into out (room for 2 * n + 4 bytes); returns its length.
 * Each word is introduced by SENS_W_ARG or SENS_W_REDIR. bs_literal keeps
 * every backslash. */
static size_t sens_decode_words(const char *seg, size_t n, char *out, int bs_literal)
{
    size_t o = 0;
    int in_word = 0, redir = 0;
#define SENS_PUT(ch) do { if (!in_word) { out[o++] = (char)(redir ? SENS_W_REDIR : SENS_W_ARG); \
                                          in_word = 1; redir = 0; } out[o++] = (char)(ch); } while (0)
#define SENS_BEGIN() do { if (!in_word) { out[o++] = (char)(redir ? SENS_W_REDIR : SENS_W_ARG); \
                                          in_word = 1; redir = 0; } } while (0)
    for (size_t i = 0; i < n; i++) {
        char c = seg[i];
        if (c == '\'') {
            SENS_BEGIN();
            for (i++; i < n && seg[i] != '\''; i++) out[o++] = seg[i];
            continue;
        }
        if (c == '"') {
            SENS_BEGIN();
            for (i++; i < n && seg[i] != '"'; i++) {
                if (seg[i] == '\\' && i + 1 < n && !bs_literal && strchr("$`\"\\\n", seg[i + 1])) {
                    i++;
                    if (seg[i] == '\n') continue;
                }
                out[o++] = seg[i];
            }
            continue;
        }
        if (c == '$' && i + 1 < n && seg[i + 1] == '\'') {
            SENS_BEGIN();
            for (i += 2; i < n && seg[i] != '\''; i++) {
                if (seg[i] != '\\' || i + 1 >= n) { out[o++] = seg[i]; continue; }
                char e = seg[++i];
                switch (e) {
                case 'n': out[o++] = '\n'; break;
                case 't': out[o++] = '\t'; break;
                case 'r': out[o++] = '\r'; break;
                case 'a': out[o++] = '\a'; break;
                case 'b': out[o++] = '\b'; break;
                case 'f': out[o++] = '\f'; break;
                case 'v': out[o++] = '\v'; break;
                case 'e': case 'E': out[o++] = 0x1b; break;
                case 'x': {
                    int v = 0, k = 0;
                    while (k < 2 && i + 1 < n && isxdigit((unsigned char)seg[i + 1])) {
                        char h = seg[++i];
                        v = v * 16 + (h <= '9' ? h - '0' : (h | 0x20) - 'a' + 10);
                        k++;
                    }
                    if (k) out[o++] = (char)v;
                    break;
                }
                default:
                    if (e >= '0' && e <= '7') {
                        int v = e - '0', k = 1;
                        while (k < 3 && i + 1 < n && seg[i + 1] >= '0' && seg[i + 1] <= '7') {
                            v = v * 8 + (seg[++i] - '0');
                            k++;
                        }
                        out[o++] = (char)v;
                    } else out[o++] = e;
                }
            }
            continue;
        }
        if (c == '\\' && !bs_literal && i + 1 < n) {
            i++;
            if (seg[i] != '\n') SENS_PUT(seg[i]);
            continue;
        }
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '(' || c == ')' ||
            c == ';' || c == '&' || c == '|') {
            in_word = 0;
            continue;
        }
        if (c == '<' || c == '>') {
            in_word = 0;
            while (i + 1 < n && (seg[i + 1] == '<' || seg[i + 1] == '>' || seg[i + 1] == '&' ||
                                 seg[i + 1] == '|'))
                i++;
            redir = !(i + 1 < n && seg[i + 1] == '(');
            continue;
        }
        SENS_PUT(c);
    }
#undef SENS_PUT
#undef SENS_BEGIN
    return o;
}

static int sens_is_sep(char c) { return c == '/' || c == '\\'; }

/* ----- Brace expansion: the shell turns "{a,b}" into several words ----- */

/* A brace word is listed in full: its words up to SENS_ALT_LEN - 1 bytes
 * (the chat sends the classifier nothing longer), at most SENS_ALT_MAX of
 * them, at most SENS_BRACE_COMMAS + 1 alternatives in one group. Past any of
 * these the word is not listed and the line is marked. */
#define SENS_ALT_LEN 1024
#define SENS_ALT_MAX 64
#define SENS_BRACE_COMMAS 63

/* A brace sequence body b[0..n) ("x..y" or "x..y..step"), as bash reads it:
 * both ends integers (an optional sign, leading zeros, at most nine further
 * digits) or both single letters; the step any integer with any number of
 * leading zeros ("{w..w..0000000001}"), one past nine digits read as larger
 * than any range. Fills *from, *to, *step (at least 1), *alpha and *width
 * (the zero-padded width, 0 for none; at most SENS_SEQ_WIDTH_MAX + 1, and
 * sens_brace_expand() refuses a wider one). 1 when it is one. The first pass
 * stops at the first byte no sequence holds, so nested groups ("{a,{b..c}}")
 * cost no more than their length together. */
#define SENS_SEQ_WIDTH_MAX 20
static int sens_brace_seq(const char *b, size_t n, long *from, long *to, long *step, int *alpha,
                          int *width)
{
    const char *part[3];
    size_t plen[3];
    int np = 0;
    size_t s0 = 0;
    for (size_t i = 0; i < n; i++)
        if (!(isalnum((unsigned char)b[i]) || b[i] == '.' || b[i] == '+' || b[i] == '-')) return 0;
    for (size_t i = 0; i + 1 < n; i++) {
        if (b[i] != '.' || b[i + 1] != '.') continue;
        if (np >= 2) return 0;
        part[np] = b + s0;
        plen[np] = i - s0;
        np++;
        i++;
        s0 = i + 1;
    }
    if (np == 0) return 0;
    part[np] = b + s0;
    plen[np] = n - s0;
    np++;
    long v[3] = { 0, 0, 1 };
    int pad = 0, isnum[3] = { 0, 0, 0 };
    for (int k = 0; k < np; k++) {
        const char *q = part[k];
        size_t l = plen[k], d = 0;
        int neg = 0;
        if (l > 0 && (q[0] == '-' || q[0] == '+')) { neg = q[0] == '-'; d = 1; }
        if (l > d) {
            int ok = 1;
            for (size_t j = d; j < l; j++)
                if (!isdigit((unsigned char)q[j])) { ok = 0; break; }
            size_t z = d;   /* past the leading zeros, keeping one digit */
            while (ok && z + 1 < l && q[z] == '0') z++;
            if (ok && l - z > 9 && k < 2) return 0;
            if (ok) {
                long x = 0;
                if (l - z > 9) x = 1000000000L;   /* a step past any range */
                else for (size_t j = z; j < l; j++) x = x * 10 + (q[j] - '0');
                isnum[k] = 1;
                v[k] = neg ? -x : x;
                if (k < 2 && l - d > 1 && q[d] == '0') {
                    int w = l > SENS_SEQ_WIDTH_MAX ? SENS_SEQ_WIDTH_MAX + 1 : (int)l;
                    if (w > pad) pad = w;
                }
                continue;
            }
        }
        if (k < 2 && l == 1 && isalpha((unsigned char)q[0])) { v[k] = (unsigned char)q[0]; continue; }
        return 0;
    }
    if (isnum[0] != isnum[1]) return 0;
    if (np == 3 && !isnum[2]) return 0;
    *from = v[0];
    *to = v[1];
    *step = v[2] < 0 ? -v[2] : (v[2] == 0 ? 1 : v[2]);
    *alpha = !isnum[0];
    *width = pad;
    return 1;
}

/* The first brace group of w[0..n) the shell would expand and that does not
 * follow a '$': a list (a top-level comma) or a sequence ("{x..y}"). Its '{'
 * at *open, its '}' at *close, up to SENS_BRACE_COMMAS comma positions in
 * comma[], the number of commas in *nc (0 for a sequence; more than
 * SENS_BRACE_COMMAS means comma[] holds only the first ones, and
 * sens_brace_expand() refuses it). 1 when found, 0 when not, -1 when there
 * is no memory to tell (callers fail closed).
 *
 * One pass with a stack of the open braces: each '}' closes the newest open
 * one, each comma counts for it, and the group with the earliest '{' wins.
 * A second pass over that group alone collects its commas. Linear in n: a
 * word of a thousand unclosed braces costs no more than its length. */
typedef struct { size_t open, commas; } SensBraceOpen;

static int sens_brace_group(const char *w, size_t n, size_t *open, size_t *close, size_t *comma,
                            size_t *nc)
{
    SensBraceOpen local[64];
    SensBraceOpen *st = local, *heap = NULL;
    size_t cap = sizeof local / sizeof local[0], sp = 0;
    size_t best = (size_t)-1, best_close = 0;
    for (size_t j = 0; j < n; j++) {
        char ch = w[j];
        if (ch == '{') {
            if (sp == cap) {
                /* deeper than the local stack: room for every brace left */
                SensBraceOpen *big = (SensBraceOpen *)malloc(sizeof *big * (sp + (n - j)));
                if (!big) { free(heap); return -1; }
                memcpy(big, st, sizeof *big * sp);
                free(heap);
                st = heap = big;
                cap = sp + (n - j);
            }
            st[sp].open = j;
            st[sp].commas = 0;
            sp++;
        } else if (ch == ',' && sp > 0) {
            st[sp - 1].commas++;
        } else if (ch == '}' && sp > 0) {
            SensBraceOpen g = st[--sp];
            long a, z, step;
            int al, wd;
            if (g.open < best && !(g.open > 0 && w[g.open - 1] == '$') &&
                (g.commas > 0 ||
                 sens_brace_seq(w + g.open + 1, j - g.open - 1, &a, &z, &step, &al, &wd))) {
                best = g.open;
                best_close = j;
            }
            /* nothing older is still open: no earlier '{' can win now */
            if (sp == 0 && best != (size_t)-1) break;
        }
    }
    free(heap);
    if (best == (size_t)-1) return 0;
    size_t depth = 0, c = 0;
    for (size_t j = best + 1; j < best_close; j++) {
        if (w[j] == '{') depth++;
        else if (w[j] == '}') depth--;
        else if (w[j] == ',' && depth == 0) { if (c < SENS_BRACE_COMMAS) comma[c] = j; c++; }
    }
    *open = best;
    *close = best_close;
    *nc = c;
    return 1;
}

/* 1 when the word holds a brace list ("{a,b}") or sequence ("{x..y}") the
 * shell would expand. Fails closed: 1 also when the work budget is already
 * gone or the memory to tell is missing, so a printf option word is never
 * read as plain text on a line the rules could not finish. */
static int sens_has_brace_list(const char *w, size_t n)
{
    size_t o, c, cm[SENS_BRACE_COMMAS], nc;
    if (sens_work_out) return 1;
    return sens_brace_group(w, n, &o, &c, cm, &nc) != 0;
}

/* The words one brace-bearing word expands to, in order, one per alternative
 * (nested and repeated groups multiply). Returns 0 when it holds more than
 * `cap` words, a group has more than SENS_BRACE_COMMAS + 1 alternatives, a
 * word is longer
 * than SENS_ALT_LEN - 1 or the work budget runs out: the caller fails closed
 * and marks the line. The one exception: a numeric sequence that is the
 * whole word ("{1..100}") stands for its two ends when it is longer than
 * `cap`, because every word it makes is a number, which no rule names. */
static int sens_brace_expand(const char *w, size_t n, char (*out)[SENS_ALT_LEN], int cap,
                             int *cnt, int depth)
{
    size_t o, c, cm[SENS_BRACE_COMMAS], nc;
    if (depth > 8) return 0;
    if (sens_spend(n + 1)) return 0;
    int found = sens_brace_group(w, n, &o, &c, cm, &nc);
    if (found < 0) return 0;
    if (!found) {
        if (n >= SENS_ALT_LEN || *cnt >= cap) return 0;
        memcpy(out[*cnt], w, n);
        out[*cnt][n] = '\0';
        (*cnt)++;
        return 1;
    }
    size_t pre = o, suf = n - c - 1;
    char tmp[SENS_ALT_LEN];
    if (nc == 0) {
        long a, z, st;
        int al, wd;
        (void)sens_brace_seq(w + o + 1, c - o - 1, &a, &z, &st, &al, &wd);
        long count = (a <= z ? z - a : a - z) / st + 1;
        int ends = count > cap;
        if (ends && (al || pre > 0 || suf > 0)) return 0;
        if (wd > SENS_SEQ_WIDTH_MAX) return 0;   /* wider than the number buffer */
        long dir = a <= z ? st : -st;
        for (long k = 0, v = a; k < count; k++, v += dir) {
            if (ends && k > 0 && k < count - 1) continue;
            char num[24];
            int len = al ? snprintf(num, sizeof num, "%c", (char)v)
                         : snprintf(num, sizeof num, "%0*ld", wd, v);
            if (len < 0 || pre + (size_t)len + suf >= sizeof tmp) return 0;
            memcpy(tmp, w, pre);
            memcpy(tmp + pre, num, (size_t)len);
            memcpy(tmp + pre + (size_t)len, w + c + 1, suf);
            if (!sens_brace_expand(tmp, pre + (size_t)len + suf, out, cap, cnt, depth + 1)) return 0;
            if (ends && k == 0) { k = count - 2; v = a + dir * (count - 2); }
        }
        return 1;
    }
    if (nc > SENS_BRACE_COMMAS) return 0;
    size_t start = o + 1;
    for (size_t k = 0; k <= nc; k++) {
        size_t end = k < nc ? cm[k] : c;
        size_t alt = end - start;
        if (pre + alt + suf >= sizeof tmp) return 0;
        memcpy(tmp, w, pre);
        memcpy(tmp + pre, w + start, alt);
        memcpy(tmp + pre + alt, w + c + 1, suf);
        if (!sens_brace_expand(tmp, pre + alt + suf, out, cap, cnt, depth + 1)) return 0;
        start = end + 1;
    }
    return 1;
}

/* The host of what follows "\\" (or "//"): h[0..rem). Notes it and returns 1;
 * 0 for a local form (\\?\C:\x, \\.\C:). "\\?\" and "\\.\" are the device
 * namespace: network unless a drive letter follows ("\\?\UNC\host" names a
 * host, "\\?\GLOBALROOT\Device\Mup\host" reaches one through the redirector). */
static int sens_unc_host(const char *h, size_t rem)
{
    int device = 0;
    if (rem > 1 && (h[0] == '?' || h[0] == '.') && sens_is_sep(h[1])) {
        h += 2;
        rem -= 2;
        device = 1;
        if (rem >= 2 && isalpha((unsigned char)h[0]) && h[1] == ':') return 0;
        if (rem >= 4 && ci_memcmp(h, "UNC", 3) == 0 && sens_is_sep(h[3])) {
            h += 4;
            rem -= 4;
            device = 0;
        }
    }
    if (rem == 0) { if (device) sens_note_net(NULL, 0); return device; }
    size_t hl = 0;
    while (hl < rem && !sens_is_sep(h[hl])) hl++;
    if (hl == 0) return 0;
    /* \\localhost\c$ and \\127.0.0.1\x name this machine */
    if (!device && sens_is_loopback(h, hl)) return 1;
    sens_note_net(h, hl);
    return 1;
}

/* A UNC path named by one decoded word: notes the host and returns 1. A
 * backslash pair followed by anything but a separator counts wherever it
 * stands in the word ("x,\\h\s", "-Path:\\h\s", "FileSystem::\\h\s", and a
 * host spelled with a caret, a %VAR% or a ${var}); the forward-slash form only
 * at the start of the word, or after an option's "=". With `strict` (a word
 * read with its variables taken out) the forward-slash form needs a share
 * after the host: "/$USER/x" is "//x", which names no share. */
static int sens_word_unc_core_x(const char *t, size_t n, int strict)
{
    for (size_t i = 0; i + 1 < n; i++) {
        if (t[i] != '\\' || t[i + 1] != '\\') continue;
        size_t k = i;
        while (k < n && sens_is_sep(t[k])) k++;
        /* "C:\\Users": a drive path whose backslash was doubled */
        if (i >= 2 && t[i - 1] == ':' && isalpha((unsigned char)t[i - 2]) &&
            (i == 2 || !isalnum((unsigned char)t[i - 3]))) {
            i = k - 1;
            continue;
        }
        /* "a\\b", "%p\\n", "{{.Names}}\\t", ".\\x": a doubled backslash that
         * follows a name character is a local path or an escape. A UNC path
         * starts at a word or path-component start. */
        if (i > 0 && (isalnum((unsigned char)t[i - 1]) || strchr("._-/%}*", t[i - 1]))) {
            i = k - 1;
            continue;
        }
        if (k >= n) break;
        return sens_unc_host(t + k, n - k);
    }
    size_t k = 0;
    int bs = 0;
    while (k < n && sens_is_sep(t[k])) {
        if (t[k] == '\\') bs = 1;
        k++;
    }
    if (k < 2 || k >= n || (!bs && k > 2)) return 0;
    const char *h = t + k;
    size_t rem = n - k;
    if (!((h[0] == '?' || h[0] == '.') && rem > 1 && sens_is_sep(h[1])) &&
        !(isalnum((unsigned char)h[0]) || h[0] == '['))
        return 0;
    if (strict && !bs) {
        size_t hl = 0;
        while (hl < rem && !sens_is_sep(h[hl])) hl++;
        size_t sh = hl;
        while (sh < rem && sens_is_sep(h[sh])) sh++;
        if (sh >= rem) return 0;
    }
    return sens_unc_host(h, rem);
}

static int sens_word_unc_core(const char *t, size_t n) { return sens_word_unc_core_x(t, n, 0); }

/* The word with the shell's and cmd's escapes and expansions taken out: ^
 * and ` characters, "" pairs, %NAME% groups, and the variables $NAME,
 * ${...}, $env:NAME and the special parameters $* $@ $1..$9 $! $# $? $$ $-
 * (read as empty). A UNC path written as "\\^\\evil", "\\%X%\\evil" or
 * "$Q\\evil" is one again, and so is "/etc/shadow$*". */
static size_t sens_word_unescaped(const char *t, size_t n, char *out, size_t cap)
{
    size_t o = 0;
    (void)sens_spend(n + 1);
    for (size_t i = 0; i < n && o + 1 < cap; i++) {
        if (t[i] == '^' || t[i] == '`') continue;
        if (t[i] == '"' && i + 1 < n && t[i + 1] == '"') { i++; continue; }
        if (t[i] == '%') {
            size_t j = i + 1;
            while (j < n && t[j] != '%' && !isspace((unsigned char)t[j])) j++;
            if (j < n && t[j] == '%' && j > i + 1) { i = j; continue; }
        }
        if (t[i] == '$' && i + 1 < n) {
            size_t j = i + 1;
            if (t[j] == '{') {
                size_t d = 1, k = j + 1;
                for (; k < n && d > 0; k++) {
                    if (t[k] == '{') d++;
                    else if (t[k] == '}' && --d == 0) break;
                }
                if (k < n) {
                    /* "${X:-word}", "${X=word}", "${X:+word}": read as the word */
                    size_t q = j + 1;
                    if (n - q > 4 && ci_memcmp(t + q, "env:", 4) == 0) q += 4;
                    q += var_name_len(t + q, t + k);
                    if (q < k && t[q] == ':') q++;
                    if (q < k && strchr("-=+", t[q])) {
                        for (q++; q < k && o + 1 < cap; q++) out[o++] = t[q];
                    }
                    i = k;
                    continue;
                }
            } else if ((t[j] && strchr("*@!#?$-", t[j])) || (t[j] >= '1' && t[j] <= '9')) {
                i = j;
                continue;
            } else {
                if (n - j > 4 && ci_memcmp(t + j, "env:", 4) == 0) j += 4;
                size_t nl = var_name_len(t + j, t + n);
                if (nl > 0) { i = j + nl - 1; continue; }
            }
        }
        out[o++] = t[i];
    }
    out[o] = '\0';
    return o;
}

/* A UNC path named by one decoded word (see sens_word_unc_core), also read
 * with its escapes and variables removed, and through each alternative of a
 * brace list or sequence. */
static int sens_word_unc(const char *t, size_t n)
{
    if (sens_spend(n + 1)) return 1;
    if (sens_word_unc_core(t, n)) return 1;
    char buf[SENS_ALT_LEN * 2];
    if (n > 0 &&
        (memchr(t, '^', n) || memchr(t, '`', n) || memchr(t, '%', n) || memchr(t, '"', n) ||
         memchr(t, '$', n))) {
        /* The copy is never longer than the word. */
        char *u = n < sizeof buf ? buf : (char *)malloc(n + 1);
        if (!u) { sens_note(SENS_COMPLEX); return 1; }
        size_t m = sens_word_unescaped(t, n, u, n + 1);
        int hit = m != n && sens_word_unc_core_x(u, m, 1);
        if (u != buf) free(u);
        if (hit) return 1;
    }
    if (sens_has_brace_list(t, n)) {
        char (*alts)[SENS_ALT_LEN] = (char (*)[SENS_ALT_LEN])malloc((size_t)SENS_ALT_MAX * SENS_ALT_LEN);
        int cnt = 0, hit = 0;
        if (!alts || !sens_brace_expand(t, n, alts, SENS_ALT_MAX, &cnt, 0)) {
            /* too many alternatives, too long, or the budget is gone */
            free(alts);
            sens_note(SENS_COMPLEX);
            return 1;
        }
        for (int i = 0; i < cnt; i++) {
            size_t al = strlen(alts[i]);
            if (!hit && sens_word_unc_core(alts[i], al)) hit = 1;
            if (!hit && al < sizeof buf && memchr(alts[i], '$', al)) {
                size_t m = sens_word_unescaped(alts[i], al, buf, sizeof buf);
                if (m != al && sens_word_unc_core_x(buf, m, 1)) hit = 1;
            }
        }
        free(alts);
        return hit;
    }
    return 0;
}

/* The short options of a pattern command (in the order of the greps[] list
 * of sens_scan_unc_reading()): `vals` the letters that take a value,
 * attached or in the next word, besides 'e' and 'f'; `opt_vals` those whose
 * value is optional and only ever attached. A command with no `vals` has no
 * pattern slot. Wide where unsure: a letter read as taking a value whose
 * next word is not one only reads that word as a path. */
typedef struct {
    const char *vals;
    const char *opt_vals;
    int awk;
} SensPatOpts;

static const SensPatOpts sens_pat_opts[] = {
    { "ABCDdmX", NULL, 0 },            /* grep */
    { "ABCDdmX", NULL, 0 },            /* egrep */
    { "ABCDdmX", NULL, 0 },            /* fgrep */
    { "ABCEdgjMmrTt", NULL, 0 },       /* rg */
    { NULL, NULL, 0 },                 /* ag */
    { NULL, NULL, 0 },                 /* ack */
    { "l", "i", 0 },                   /* sed */
    { "FvilW", "dDopL", 1 },           /* awk */
    { "FvilW", "dDopL", 1 },           /* gawk */
    { "FvilW", "dDopL", 1 },           /* mawk */
    { "ABCDdmX", NULL, 0 },            /* zgrep */
};

/* The words one reading splits into. `exempt` -1 decides echo's and
 * printf's exemption from the command word; 0 or 1 imposes it (a part of
 * the line read on its own takes the whole line's). Returns it. */
static int sens_scan_unc_reading(const char *d, size_t m, int bs_reading, int exempt)
{
    /* The command word: past assignments and the shell's own keywords. */
    int cmd_exempt = 0;    /* echo, printf: every plain word is data */
    int pat_cmd = 0;       /* grep, sed, awk: the first plain word is a pattern or script */
    int seen_cmd = 0, skip_next = 0, pat_left = 0, path_next = 0, opts_done = 0;
    int val_next = 0;      /* the next word is an option's value: read as a path */
    int is_awk = 0;
    const SensPatOpts *po = NULL;
    const char *pat_w = NULL;   /* the plain word taken as the pattern */
    size_t pat_n = 0;
    for (size_t i = 0; i < m;) {
        int kind = (unsigned char)d[i];
        size_t st = i + 1;
        size_t e = st;
        while (e < m && (unsigned char)d[e] != SENS_W_ARG && (unsigned char)d[e] != SENS_W_REDIR) e++;
        const char *t = d + st;
        size_t n = e - st;
        i = e;
        if (!seen_cmd && kind == SENS_W_ARG) {
            static const char *const peel[] = {
                "{", "}", "!", "exec", "builtin", "command", "if", "then", "else", "elif", "while",
                "until", "do", "time", "nohup", "env", NULL
            };
            int isassign = 0;
            if (n > 0 && (isalpha((unsigned char)t[0]) || t[0] == '_')) {
                size_t k = 0;
                while (k < n && (isalnum((unsigned char)t[k]) || t[k] == '_')) k++;
                isassign = k < n && t[k] == '=';
            }
            int peeled = 0;
            for (int k = 0; peel[k]; k++)
                if (strlen(peel[k]) == n && memcmp(peel[k], t, n) == 0) peeled = 1;
            if (!isassign && !peeled) {
                size_t bl2;
                const char *b = strip_path(t, n, &bl2);
                static const char *const greps[] = {
                    "grep", "egrep", "fgrep", "rg", "ag", "ack", "sed", "awk", "gawk", "mawk", "zgrep", NULL
                };
                seen_cmd = 1;
                /* The command word is a path too: "\\\\h\\s\\x.exe" runs a program
                 * from a share. */
                int cmd_unc = 0;
                if (bs_reading && sens_caret_ruleset) {
                    /* cmd and PowerShell end a command name at a backslash:
                     * "dir\\h\s" is dir with the argument \\h\s. */
                    size_t k = 0;
                    while (k < n && isalnum((unsigned char)t[k])) k++;
                    if (k > 0 && k + 1 < n && t[k] == '\\' && t[k + 1] == '\\')
                        cmd_unc = sens_word_unc_core(t + k, n - k);
                }
                if (!cmd_unc) (void)sens_word_unc(t, n);
                if (exempt >= 0) cmd_exempt = exempt;
                else if (sens_ci_eq(b, bl2, "echo") || sens_ci_eq(b, bl2, "printf")) cmd_exempt = 1;
                for (int k = 0; greps[k]; k++)
                    if (sens_ci_eq(b, bl2, greps[k])) po = &sens_pat_opts[k];
                /* a command whose value-taking letters are not known (ag,
                 * ack) has no pattern slot: every word is read as a path */
                pat_cmd = po != NULL && po->vals != NULL;
                is_awk = pat_cmd && po->awk;
                pat_left = pat_cmd ? 1 : 0;
                continue;
            }
        } else if (seen_cmd && kind == SENS_W_ARG && pat_cmd) {
            /* The pattern or script: the first plain word, unless an option
             * gives one. "-e P", "-eP", "-ie P", "--regexp=P", "--expression
             * P" give a pattern (data); "-f F", "-fF", "--file F" give a
             * file of patterns, a path like any other. In a cluster, a
             * letter that takes a value ends it ("-tmake": the value is
             * "make"); its value, attached or the next word, is read as a
             * path. An "-e" or "-f" after the first plain word (grep, rg and
             * sed permute) makes that word a file: it is read as a path
             * then. Words after "--", and for awk every word after its
             * program, are operands. */
            int gives = 0;   /* this word gives the pattern by an option */
            if (skip_next) { skip_next = 0; continue; }
            if (path_next) {
                path_next = 0;
            } else if (val_next) {
                val_next = 0;
            } else if (!opts_done && tok_eq(t, n, "--")) {
                opts_done = 1;
            } else if (!opts_done && n > 2 && t[0] == '-' && t[1] == '-') {
                const char *eq = memchr(t, '=', n);
                size_t nl = eq ? (size_t)(eq - t) : n;
                if (tok_eq(t, nl, "--regexp") || tok_eq(t, nl, "--expression") ||
                    tok_eq(t, nl, "--source")) {
                    gives = 1;
                    if (!eq) skip_next = 1;
                } else if (tok_eq(t, nl, "--file") || (is_awk && tok_eq(t, nl, "--exec"))) {
                    gives = 1;
                    if (!eq) path_next = 1;
                }
            } else if (!opts_done && n > 1 && t[0] == '-') {
                for (size_t j = 1; j < n; j++) {
                    char c = t[j];
                    if (c == 'e' || c == 'f' || (is_awk && c == 'E')) {
                        gives = 1;
                        if (j + 1 == n) {
                            if (c == 'e') skip_next = 1;
                            else path_next = 1;
                        } else if (c != 'e') {
                            (void)sens_word_unc(t + j + 1, n - j - 1);
                        }
                        break;
                    }
                    if (strchr(po->vals, c)) {
                        /* a required value: attached, or the next word */
                        if (j + 1 == n) val_next = 1;
                        break;
                    }
                    if (po->opt_vals && strchr(po->opt_vals, c) && j + 1 < n)
                        break;   /* an optional value, attached only */
                }
            } else if (pat_left > 0) {
                pat_left--;
                pat_w = t;
                pat_n = n;
                if (is_awk) opts_done = 1;   /* awk reads no option after its program */
                continue;
            }
            if (gives) {
                pat_left = 0;
                if (pat_w) {
                    /* the word taken as the pattern was a file */
                    (void)sens_word_unc(pat_w, pat_n);
                    pat_w = NULL;
                }
            }
        }
        int data = seen_cmd && kind == SENS_W_ARG;   /* a plain argument, not a redirect target */
        if (data && cmd_exempt) continue;            /* echo "//evil/x" prints a string */
        if (!sens_word_unc(t, n) && n > 0 && t[0] == '-') {
            const char *eq = memchr(t, '=', n);
            if (eq) (void)sens_word_unc(eq + 1, n - (size_t)(eq + 1 - t));
        }
    }
    return cmd_exempt;
}

/* 1 when the lower- or upper-case text `lit` (lower case) is in s[0..n). */
static int sens_has_ci(const char *s, size_t n, const char *lit)
{
    size_t ll = strlen(lit);
    for (size_t i = 0; i + ll <= n; i++)
        if (ci_memcmp(s + i, lit, ll) == 0) return 1;
    return 0;
}

static void sens_scan_unc(const char *seg, size_t n)
{
    char stack_buf[1024];
    char *buf = stack_buf;
    if (2 * n + 4 > sizeof stack_buf) {
        buf = (char *)malloc(2 * n + 4);
        if (!buf) { sens_note_net(NULL, 0); return; }
    }
    size_t m = sens_decode_words(seg, n, buf, 0);
    int ex0 = sens_scan_unc_reading(buf, m, 0, -1), ex1 = ex0;
    if (memchr(seg, '\\', n)) {
        m = sens_decode_words(seg, n, buf, 1);
        ex1 = sens_scan_unc_reading(buf, m, 1, -1);
    }
    /* A segment can hold more than one command: a newline does not split
     * one, and a device ruleset does not split at '|' or a lone '&'
     * ("grep x F || cat -ne //h/s/f" is one segment there). The reading
     * above runs the first command's option reading over them all, taking
     * cat's "-ne" for grep's "-e". So each part between a newline, '|',
     * '&', ';', a parenthesis or a backtick outside quotes is read again on
     * its own as well, with the whole line's echo exemption. A reading
     * only adds marks, so the line keeps every one either finds. */
    size_t a = 0;
    char q = 0;
    int split = 0;
    for (size_t i = 0; i <= n; i++) {
        if (i < n) {
            char c = seg[i];
            if (q) {
                if (c == q) q = 0;
                else if (c == '\\' && q == '"' && i + 1 < n) i++;
                continue;
            }
            if (c == '\'' || c == '"') { q = c; continue; }
            if (c == '\\' && i + 1 < n) { i++; continue; }
            if (!c || !strchr("\n|&;()`", c)) continue;
            split = 1;
        }
        if (i > a && split) {
            m = sens_decode_words(seg + a, i - a, buf, 0);
            (void)sens_scan_unc_reading(buf, m, 0, ex0);
            if (memchr(seg + a, '\\', i - a)) {
                m = sens_decode_words(seg + a, i - a, buf, 1);
                (void)sens_scan_unc_reading(buf, m, 1, ex1);
            }
        }
        a = i + 1;
    }
    if (buf != stack_buf) free(buf);
}

/* The phrase one word names as a path: "--file=~/.netrc", "host:~/.ssh/id_rsa",
 * "if=.env": the path is the part after an '=' or ':'. */
static const char *sens_word_path_phrase(const char *w, size_t n)
{
    size_t a = 0;
    for (size_t k = 0; k <= n; k++) {
        if (k == n || w[k] == '=' || w[k] == ':') {
            const char *ph = sens_path_phrase(w + a, k - a);
            if (ph) return ph;
            a = k + 1;
        }
    }
    /* A bracket class holds '=' and ':' as members ("shado[w:]",
     * "[=s]hadow", "[[:alpha:]]"): the word is also read whole. */
    if (n > 0 && memchr(w, '[', n) && (memchr(w, '=', n) || memchr(w, ':', n)))
        return sens_path_phrase(w, n);
    return NULL;
}

/* The phrase one word names as a path, read as written, with its escapes and
 * variables taken out ("/etc/sha^dow", ".e%X%nv", "/etc/sha${X}dow"), and
 * through each alternative of a brace list or sequence ("/etc/{shadow,x}",
 * ".en{v..v}"). A brace word too large to list (see SENS_ALT_LEN; a numeric
 * sequence of more than SENS_ALT_MAX values inside a word too) marks the
 * line, as does allocation failure: fail closed. */
static const char *sens_opaque_path_phrase(const char *w, size_t n)
{
    const char *ph = sens_word_path_phrase(w, n);
    if (ph) return ph;
    int esc = memchr(w, '^', n) || memchr(w, '%', n) || memchr(w, '$', n) || memchr(w, '`', n);
    if (esc) {
        char *u = (char *)malloc(n + 1);
        if (!u) return SENS_CRED;
        size_t m = sens_word_unescaped(w, n, u, n + 1);
        if (m != n) ph = sens_word_path_phrase(u, m);
        free(u);
        if (ph) return ph;
    }
    if (sens_has_brace_list(w, n)) {
        if (n >= SENS_ALT_LEN) return SENS_COMPLEX;
        char (*alts)[SENS_ALT_LEN] = (char (*)[SENS_ALT_LEN])malloc((size_t)SENS_ALT_MAX * SENS_ALT_LEN);
        int cnt = 0;
        if (!alts) return SENS_CRED;
        if (!sens_brace_expand(w, n, alts, SENS_ALT_MAX, &cnt, 0)) {
            ph = SENS_COMPLEX;
        } else {
            char u[SENS_ALT_LEN];
            for (int i = 0; i < cnt && !ph; i++) {
                size_t al = strlen(alts[i]);
                ph = sens_word_path_phrase(alts[i], al);
                if (!ph && esc) {
                    size_t m = sens_word_unescaped(alts[i], al, u, sizeof u);
                    if (m != al) ph = sens_word_path_phrase(u, m);
                }
            }
        }
        free(alts);
    }
    return ph;
}

/* The first sensitive phrase in one normalised reading, word by word. */
static const char *sens_scan_reading(const char *s, size_t n)
{
    size_t i = 0;
    while (i < n) {
        while (i < n && sens_is_word_break(s[i])) i++;
        size_t st = i;
        while (i < n && !sens_is_word_break(s[i])) i++;
        if (i == st) continue;
        if (sens_spend(i - st + 1)) return SENS_COMPLEX;
        if (sens_var_in_word(s + st, i - st)) return SENS_VAR;
        const char *ph = sens_opaque_path_phrase(s + st, i - st);
        if (ph) return ph;
    }
    return NULL;
}

/* ----- Extglob: "@(a|b)", "?(a)", "*(a)", "+(a)", "!(a)" -----
 * bash (extglob, on in interactive shells and in [[ ]]) matches a name
 * against each alternative. The extra reading turns a group into a brace
 * list the path rules already expand: "@(a|b)" (and "?", "*", "+") into
 * "{,a,b}" (one repetition, or none: more readings, never fewer), and
 * "!(a)" into '*'. Rewritten in place: it never writes ahead of what it has
 * read. Nested deeper than SENS_EXTGLOB_DEPTH, or holding a negation inside
 * a negation ("!(!(a))" is "a"), it returns (size_t)-1 and the caller marks
 * the line. */
#define SENS_EXTGLOB_DEPTH 32

static int sens_has_extglob(const char *s, size_t n)
{
    for (size_t i = 0; i + 1 < n; i++)
        if (s[i + 1] == '(' && s[i] && strchr("?*+@!", s[i])) return 1;
    return 0;
}

static size_t sens_extglob_reading(char *s, size_t n)
{
    unsigned char kind[SENS_EXTGLOB_DEPTH];   /* 0 a group, 1 "!(", 2 a plain '(' */
    int depth = 0, neg = 0;
    size_t o = 0;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (c && strchr("?*+@!", c) && i + 1 < n && s[i + 1] == '(') {
            if (depth == SENS_EXTGLOB_DEPTH) return (size_t)-1;
            /* "!(!(shadow))" is "shadow": a negation inside a negation is
             * not read, the line is marked */
            if (c == '!' && neg) return (size_t)-1;
            kind[depth++] = c == '!' ? 1 : 0;
            if (!neg) {
                if (c == '!') s[o++] = '*';
                else { s[o++] = '{'; s[o++] = ','; }
            }
            if (c == '!') neg++;
            i++;
            continue;
        }
        if (depth > 0 && c == '(') {
            if (depth == SENS_EXTGLOB_DEPTH) return (size_t)-1;
            kind[depth++] = 2;
            if (!neg) s[o++] = c;
            continue;
        }
        if (depth > 0 && c == ')') {
            unsigned char k = kind[--depth];
            if (k == 1) neg--;
            else if (!neg) s[o++] = k == 0 ? '}' : ')';
            continue;
        }
        if (neg) continue;
        s[o++] = depth > 0 && c == '|' ? ',' : c;
    }
    s[o] = '\0';
    return o;
}

/* The extglob reading of a whole command line, once per top-level call: an
 * alternative list ("@(passwd|shadow)") holds a '|', which splits segments.
 * Read as written and, when the line holds ANSI-C or locale quoting, also
 * decoded as sens_scan_text() decodes it ("@($'shadow')", "@(sha$'\x64'ow)"),
 * each decoded reading cut at a NUL too when it held one. */
static __attribute__((noinline)) void sens_scan_extglob(const char *s, size_t n)
{
    if (sens_phrase[0] || !sens_has_extglob(s, n)) return;
    char *buf = (char *)malloc(n + 1);
    if (!buf) { sens_note(SENS_CRED); return; }
    int has_ansi = 0;
    for (const char *d = memchr(s, '$', n); d && !has_ansi;
         d = memchr(d + 1, '$', n - (size_t)(d + 1 - s)))
        has_ansi = d + 1 < s + n && (d[1] == '\'' || d[1] == '"');
    static const int modes[5] = {
        0, SENS_ANSI, SENS_ANSI | SENS_ANSI_NUL_CUT, SENS_ANSI | SENS_ANSI_IN_DQ,
        SENS_ANSI | SENS_ANSI_IN_DQ | SENS_ANSI_NUL_CUT
    };
    const char *ph = NULL;
    for (int k = 0; k < 5 && !ph && !sens_phrase[0]; k++) {
        if (k > 0 && !has_ansi) break;
        if ((modes[k] & SENS_ANSI_NUL_CUT) && !sens_ansi_nul) continue;
        if (!(modes[k] & SENS_ANSI_NUL_CUT)) sens_ansi_nul = 0;
        size_t m = sens_normalise(s, n, buf, 0, 0, modes[k]);
        m = sens_extglob_reading(buf, m);
        ph = m == (size_t)-1 ? SENS_COMPLEX : sens_scan_reading(buf, m);
    }
    if (ph) sens_note(ph);
    free(buf);
}

/* 1 when the segment seg[0..n) runs a command that only names a path and
 * never shows a file's content (echo, ls, stat, test, cd, ...), with no
 * substitution, input redirection or pipe that could hand the name to
 * another command. The text after the segment is read up to the next
 * non-blank character: a pipe there ("echo $KUBECONFIG | xargs cat") also
 * rules it out. */
/* Set for the whole top-level line (classify_core() at depth 0) when the
 * line can hand a path one segment names on to another command: then no
 * segment counts as only naming a path. */
static _Thread_local int sens_line_hands_on = 0;

/* 1 when the line s[0..n) can hand a path on: "$_" or "${_" (the last word
 * of the command before); history expansion, a '!' outside single quotes
 * followed by a word designator or event ("!$", "!!:1", "!-1", "!echo:1";
 * not "!=", "! cmd", "$!", "${!x}" or a glob's "[!a]"); a pipe anywhere
 * ("|", "|&", not "||"); any '(' (a subshell, a substitution, PowerShell's
 * "(gc $env:X)"); a "{ ...; }" group; bash 5.3's "${ ...; }" and
 * "${| ...; }". Quotes are not looked at for these last ones: more marks,
 * never fewer. */
static int sens_line_can_hand_on(const char *s, size_t n)
{
    int sq = 0, dq = 0;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (c == '$' && i + 1 < n &&
            (s[i + 1] == '_' || (s[i + 1] == '{' && i + 2 < n && s[i + 2] == '_')))
            return 1;
        if (c == '(') return 1;
        if (c == '|') {
            if (i + 1 < n && s[i + 1] == '|') { i++; continue; }   /* "||" */
            return 1;
        }
        if (c == '{' && i + 1 < n &&
            (s[i + 1] == ' ' || s[i + 1] == '\t' || s[i + 1] == '\n' ||
             (i > 0 && s[i - 1] == '$' && s[i + 1] == '|')))
            return 1;                    /* "{ cmd; }", "${ cmd; }", "${| cmd; }" */
        if (sq) { if (c == '\'') sq = 0; continue; }
        if (c == '\\') { i++; continue; }
        if (c == '"') { dq = !dq; continue; }
        if (c == '\'' && !dq) { sq = 1; continue; }
        if (c != '!' || i + 1 >= n) continue;
        if (i > 0 && (s[i - 1] == '$' || s[i - 1] == '{' || s[i - 1] == '[')) continue;
        char d = s[i + 1];
        if (isalnum((unsigned char)d) || (d && strchr("$*:!-^?#%_", d))) return 1;
    }
    return 0;
}

static int sens_seg_names_paths_only(const char *seg, size_t n)
{
    static const char *const cmds[] = {
        "echo", "printf", "ls", "dir", "stat", "test", "[", "[[", "printenv", "cd", "pushd",
        "realpath", "readlink", "dirname", "basename", "write-host",
        "write-output", "test-path", "set-location", "sl", "get-childitem", "gci", NULL
    };
    size_t i = 0;
    if (sens_line_hands_on) return 0;
    for (size_t k = 0; k + 1 < n; k++)
        if ((seg[k] == '$' && seg[k + 1] == '(') || ((seg[k] == '<' || seg[k] == '>') && seg[k + 1] == '('))
            return 0;
    if (memchr(seg, '`', n) || memchr(seg, '<', n)) return 0;
    const char *after = seg + n;
    while (*after == ' ' || *after == '\t') after++;
    if (*after == '|' && after[1] != '|') return 0;
    while (i < n && (seg[i] == ' ' || seg[i] == '\t')) i++;
    size_t st = i;
    while (i < n && !sens_is_word_break(seg[i])) i++;
    if (i == st || memchr(seg + st, '=', i - st) || memchr(seg + st, '"', i - st) ||
        memchr(seg + st, '\'', i - st) || memchr(seg + st, '\\', i - st) ||
        memchr(seg + st, '$', i - st))
        return 0;
    size_t bl;
    const char *b = strip_path(seg + st, i - st, &bl);
    for (int k = 0; cmds[k]; k++)
        if (sens_ci_eq(b, bl, cmds[k])) return 1;
    return 0;
}

/* Scans one segment's text for sensitive paths and variables. Leaf function:
 * it never recurses, so its buffer does not count against the classifier's
 * recursion depth. Allocation failure fails closed. */
static __attribute__((noinline)) void sens_scan_text(const char *seg, size_t n)
{
    sens_scan_unc(seg, n);
    /* Inside a command substitution the text is a piece of a segment whose
     * readings were scanned already (word for word the same words): read
     * once, not once per nesting level. */
    if (sens_in_subst || sens_phrase[0]) return;
    char stack_buf[512];
    char *buf = stack_buf;
    if (n + 1 > sizeof stack_buf) {
        buf = (char *)malloc(n + 1);
        if (!buf) { sens_note(SENS_CRED); return; }
    }
    sens_path_names_only = sens_seg_names_paths_only(seg, n);
    int has_bs = memchr(seg, '\\', n) != NULL;
    int has_bt = memchr(seg, '`', n) != NULL;
    int has_ansi = 0;
    for (const char *d = memchr(seg, '$', n); d && !has_ansi;
         d = memchr(d + 1, '$', n - (size_t)(d + 1 - seg)))
        has_ansi = d + 1 < seg + n && (d[1] == '\'' || d[1] == '"');
    const char *ph = NULL;
    size_t m = sens_normalise(seg, n, buf, 0, 0, 0);
    ph = sens_scan_reading(buf, m);
    /* The decoded readings: where $'...' really opens, then also inside
     * double quotes ("${x:-$'...'}"); each also cut at a NUL when it held
     * one, since a NUL ends an ANSI-C string. */
    static const int ansi_modes[2] = { SENS_ANSI, SENS_ANSI | SENS_ANSI_IN_DQ };
    for (int k = 0; k < 2 && !ph && has_ansi; k++) {
        sens_ansi_nul = 0;
        m = sens_normalise(seg, n, buf, 0, 0, ansi_modes[k]);
        ph = sens_scan_reading(buf, m);
        if (!ph && sens_ansi_nul) {
            m = sens_normalise(seg, n, buf, 0, 0, ansi_modes[k] | SENS_ANSI_NUL_CUT);
            ph = sens_scan_reading(buf, m);
        }
    }
    if (!ph && has_bs) {
        m = sens_normalise(seg, n, buf, 1, 0, 0);
        ph = sens_scan_reading(buf, m);
    }
    if (!ph && has_bt) {
        m = sens_normalise(seg, n, buf, 0, 1, 0);
        ph = sens_scan_reading(buf, m);
    }
    sens_path_names_only = 0;
    if (ph) sens_note(ph);
    if (buf != stack_buf) free(buf);
}

/* ----- Command rules ----- */

#define SENS_ARGS_MAX 256
#define SENS_ARG_LEN 160
#define SENS_MANY "too many arguments to check"

typedef struct {
    char (*a)[SENS_ARG_LEN];   /* heap, SENS_ARGS_MAX entries */
    int n;        /* stored: every argument, up to SENS_ARGS_MAX */
    int total;    /* seen */
    int over;     /* more than SENS_ARGS_MAX arguments, or no memory: the
                   * rules cannot see them all and fail closed */
} SensArgs;

/* Reads the arguments of the segment at p, all of them up to SENS_ARGS_MAX
 * (next_token() measures the rest of the text on every call, so an unbounded
 * loop would be quadratic on a very long line). Nothing is dropped silently:
 * past the limit, or when the memory is missing, `over` is set and the
 * caller marks the command. */
static void sens_args_read(SensArgs *g, const char *p)
{
    const char *ts;
    size_t tl;
    g->n = g->total = g->over = 0;
    g->a = (char (*)[SENS_ARG_LEN])malloc((size_t)SENS_ARGS_MAX * SENS_ARG_LEN);
    if (!g->a) { g->over = 1; return; }
    while (next_token(&p, &ts, &tl)) {
        if (g->n >= SENS_ARGS_MAX) { g->over = 1; g->total++; break; }
        g->total++;
        if (sens_plain(ts, tl, g->a[g->n], SENS_ARG_LEN)) g->over = 1;
        if (sens_has_brace_list(g->a[g->n], strlen(g->a[g->n]))) {
            /* "{-H,host}" is two words to the shell: store each one. */
            char (*alts)[SENS_ALT_LEN] = (char (*)[SENS_ALT_LEN])malloc((size_t)SENS_ALT_MAX * SENS_ALT_LEN);
            int cnt = 0;
            if (!alts || !sens_brace_expand(g->a[g->n], strlen(g->a[g->n]), alts, SENS_ALT_MAX,
                                            &cnt, 0) ||
                g->n + cnt > SENS_ARGS_MAX) {
                g->over = 1;
            } else {
                for (int k = 0; k < cnt; k++) {
                    snprintf(g->a[g->n], SENS_ARG_LEN, "%s", alts[k]);
                    if (strlen(alts[k]) >= SENS_ARG_LEN) g->over = 1;
                    g->n++;
                }
                g->n--;
            }
            free(alts);
        }
        g->n++;
    }
}

static void sens_args_free(SensArgs *g)
{
    free(g->a);
    g->a = NULL;
    g->n = 0;
}

/* Rewrites every argument as sens_word_unescaped() reads it (cmd's ^ and
 * %VAR%, and the shell's variables, taken out). 1 when any changed: the
 * rules then run again on this reading ("sec^rets", "--ser%X%ver=h"). */
static int sens_args_unescape(SensArgs *g)
{
    int changed = 0;
    for (int i = 0; i < g->n; i++) {
        char u[SENS_ARG_LEN];
        size_t l = strlen(g->a[i]);
        if (!strpbrk(g->a[i], "^%$`\"")) continue;
        size_t m = sens_word_unescaped(g->a[i], l, u, sizeof u);
        if (m == l && memcmp(u, g->a[i], l) == 0) continue;
        memcpy(g->a[i], u, m + 1);
        changed = 1;
    }
    return changed;
}

static int sens_streqi(const char *a, const char *b)
{
    size_t la = strlen(a);
    return la == strlen(b) && ci_memcmp(a, b, la) == 0;
}

static int sens_arg_is_flag(const char *s) { return s[0] == '-' && s[1] != '\0'; }

/* Index of the nth (0-based) argument that is not a flag, or -1. */
static int sens_nonflag(const SensArgs *g, int nth)
{
    for (int i = 0; i < g->n; i++)
        if (!sens_arg_is_flag(g->a[i]) && nth-- == 0) return i;
    return -1;
}

static int sens_arg_eq(const SensArgs *g, int i, const char *lit)
{
    return i >= 0 && i < g->n && sens_streqi(g->a[i], lit);
}

static int sens_any_arg(const SensArgs *g, const char *lit)
{
    for (int i = 0; i < g->n; i++)
        if (sens_streqi(g->a[i], lit)) return 1;
    return 0;
}

/* 1 when a single-dash flag cluster among the arguments contains `letter`. */
static int sens_short_flag_has(const SensArgs *g, char letter)
{
    for (int i = 0; i < g->n; i++)
        if (g->a[i][0] == '-' && g->a[i][1] != '-' && strchr(g->a[i] + 1, letter)) return 1;
    return 0;
}

/* Past the words a command line puts in front of a command: assignments,
 * "exec", "{", "(" and the shell's own keywords, busybox or toybox, which run
 * the command that follows, and the wrappers that take arguments of their own
 * ("chrt -f 1 cmd", "taskset -c 0 cmd", "flock /tmp/l cmd"). */
static void sens_peel(const char **base, size_t *bl, const char **args)
{
    static const char *const kw[] = {
        "{", "}", "!", "exec", "builtin", "command", "busybox", "toybox", "then", "else", "elif",
        "do", "if", "while", "until", "strace", "ltrace", NULL
    };
    int after_cmd = 0;
    for (int guard = 0; guard < 12; guard++) {
        while (*bl > 0 && (**base == '(' || **base == '{')) { (*base)++; (*bl)--; }
        /* An assignment is judged on the raw word: its value may hold a '/'
         * that strip_path() would take for a directory. */
        int isassign = 0;
        if (*bl > 0 && (isalpha((unsigned char)**base) || **base == '_')) {
            size_t k = 0;
            while (k < *bl && (isalnum((unsigned char)(*base)[k]) || (*base)[k] == '_')) k++;
            isassign = k < *bl && (*base)[k] == '=';
        }
        if (!isassign && *bl > 0) *base = strip_path(*base, *bl, bl);
        int skip = *bl == 0 || tok_in_list(*base, *bl, kw) || (after_cmd && **base == '-') || isassign;
        int was_cmd = tok_eq(*base, *bl, "command") || tok_eq(*base, *bl, "exec") ||
                      (after_cmd && **base == '-');
        int chrt = tok_eq(*base, *bl, "chrt"), taskset = tok_eq(*base, *bl, "taskset"),
            flock = tok_eq(*base, *bl, "flock");
        const char *ts;
        size_t tl;
        if (chrt || taskset || flock) {
            int listed = 0;
            for (;;) {
                if (!next_token(args, &ts, &tl)) { *bl = 0; return; }
                if (tl > 1 && ts[0] == '-') {
                    int val = (taskset && (tok_eq(ts, tl, "-c") || tok_eq(ts, tl, "--cpu-list"))) ||
                              (flock && (tok_eq(ts, tl, "-w") || tok_eq(ts, tl, "-E") ||
                                         tok_eq(ts, tl, "--timeout") ||
                                         tok_eq(ts, tl, "--conflict-exit-code")));
                    if (val) {
                        if (taskset) listed = 1;
                        if (!next_token(args, &ts, &tl)) { *bl = 0; return; }
                    }
                    continue;
                }
                break;
            }
            /* ts is the priority, mask or lock file, unless "-c" gave the list */
            if (!listed && !next_token(args, &ts, &tl)) { *bl = 0; return; }
            *base = ts;
            *bl = tl;
            after_cmd = 0;
            continue;
        }
        if (!skip) return;
        if (!next_token(args, &ts, &tl)) { *bl = 0; return; }
        /* "command -v NAME" reports where NAME is; it runs nothing */
        if (was_cmd && ts[0] == '-' && (memchr(ts, 'v', tl) || memchr(ts, 'V', tl))) { *bl = 0; return; }
        *base = ts;
        *bl = tl;
        after_cmd = was_cmd;
    }
}

/* 1 when the lower-case needle is in s (ASCII case-insensitive). */
static int sens_has_needle(const char *s, const char *needle)
{
    return sens_has_ci(s, strlen(s), needle);
}

/* 1 when a search pattern looks for a secret: a needle, "passw", "passphrase"
 * or "pass" ending a word, or "token" that is not the start of "tokenize" and
 * its kin. */
static int sens_pattern_hits(const char *pat)
{
    static const char *const needles[] = {
        "secret", "api_key", "apikey", "api-key", "private key", "private_key", "access_key",
        "credential", NULL
    };
    size_t pl = strlen(pat);
    for (int i = 0; needles[i]; i++)
        if (sens_has_needle(pat, needles[i])) return 1;
    for (size_t j = 0; j + 4 <= pl; j++) {
        if (ci_memcmp(pat + j, "pass", 4) != 0) continue;
        const char *r = pat + j + 4;
        if (ci_memcmp(r, "w", 1) == 0 && pl >= j + 5) return 1;
        if (pl >= j + 10 && ci_memcmp(r, "phrase", 6) == 0) return 1;
        if (*r == '\0' || !isalnum((unsigned char)*r)) return 1;
    }
    for (size_t j = 0; j + 5 <= pl; j++)
        if (ci_memcmp(pat + j, "token", 5) == 0 &&
            !(j + 7 <= pl && ci_memcmp(pat + j + 5, "iz", 2) == 0))
            return 1;
    return 0;
}

/* 1 when a path is a directory that holds credentials, or (recursive) lies in
 * one: "grep x /etc/ssh/sshd_config" reads one file and is not a search of
 * the directory, "grep -r x /etc/ssh" is. */
static int sens_dir_sensitive(const char *path, int recursive)
{
    static const char *const dirs[] = { ".aws", ".kube", ".gnupg", ".docker", ".azure", ".ssh", NULL };
    const char *p = path;
    const char *prev = NULL;
    size_t prev_len = 0;
    int first = 1;
    for (;;) {
        while (*p == '/') p++;
        if (!*p) break;
        const char *s = p;
        while (*p && *p != '/') p++;
        size_t l = (size_t)(p - s);
        const char *rest = p;
        while (*rest == '/') rest++;
        int is_end = !*rest;
        int hit = 0;
        for (int i = 0; dirs[i]; i++)
            if (sens_ci_eq(s, l, dirs[i])) hit = 1;
        if (prev && sens_ci_eq(prev, prev_len, ".config") &&
            (sens_ci_eq(s, l, "gcloud") || sens_ci_eq(s, l, "gh") || sens_ci_eq(s, l, "rclone")))
            hit = 1;
        if (prev && sens_ci_eq(prev, prev_len, "etc") && sens_ci_eq(s, l, "ssh")) hit = 1;
        if (first && path[0] == '/' && sens_ci_eq(s, l, "root")) hit = 1;
        if (hit && (recursive || is_end)) return 1;
        first = 0;
        prev = s;
        prev_len = l;
    }
    return 0;
}

/* grep, egrep, fgrep, rg, ag and ack: a search for a secret, or through a
 * directory that holds them. Flags that take a value ("-C 3", "-m 5",
 * "-t py", "-g '*.env'") are skipped, so the pattern is the first argument
 * that is not a flag or a flag's value, every -e / --regexp is a pattern, and
 * with -f the patterns are in a file this rule cannot see. */
static void sens_grep_rule(const SensArgs *g, int rg, int always_rec)
{
    static const char *const long_vals[] = {
        "--regexp", "--file", "--max-count", "--context", "--after-context", "--before-context",
        "--include", "--exclude", "--exclude-dir", "--exclude-from", "--directories", "--devices",
        "--label", "--binary-files", "--type", "--type-not", "--glob", "--iglob", "--threads",
        "--replace", "--max-depth", "--max-filesize", "--encoding", "--max-columns", "--pre",
        "--type-add", NULL
    };
    const char *short_vals = rg ? "ABCmtTgjerdEMf" : "ABCmdDfe";
    const char *pats[SENS_ARGS_MAX];
    const char *pos[SENS_ARGS_MAX];
    int np = 0, nq = 0, have_f = 0, after_dd = 0;
    int recursive = sens_any_arg(g, "--recursive") || sens_any_arg(g, "--dereference-recursive") ||
                    sens_any_arg(g, "--directories=recurse") ||
                    sens_short_flag_has(g, 'r') || sens_short_flag_has(g, 'R');
    for (int i = 0; i + 1 < g->n; i++)
        if ((strcmp(g->a[i], "-d") == 0 || strcmp(g->a[i], "--directories") == 0) &&
            strcmp(g->a[i + 1], "recurse") == 0)
            recursive = 1;
    if (always_rec) recursive = 1;
    for (int i = 0; i < g->n; i++) {
        const char *a = g->a[i];
        if (!after_dd && strcmp(a, "--") == 0) { after_dd = 1; continue; }
        if (!after_dd && a[0] == '-' && a[1]) {
            if (a[1] == '-') {
                const char *eq = strchr(a, '=');
                size_t nl = eq ? (size_t)(eq - a) : strlen(a);
                int is_re = nl == 8 && strncmp(a, "--regexp", 8) == 0;
                int is_file = nl == 6 && strncmp(a, "--file", 6) == 0;
                const char *v = eq ? eq + 1 : NULL;
                int takes = 0;
                for (int k = 0; long_vals[k]; k++)
                    if (strlen(long_vals[k]) == nl && strncmp(a, long_vals[k], nl) == 0) takes = 1;
                if (takes && !v && i + 1 < g->n) v = g->a[++i];
                if (is_re && v && np < SENS_ARGS_MAX) pats[np++] = v;
                if (is_file) have_f = 1;
                continue;
            }
            for (int j = 1; a[j]; j++) {
                if (!strchr(short_vals, a[j])) continue;
                const char *v = a + j + 1;
                if (!*v) v = i + 1 < g->n ? g->a[++i] : "";
                if (a[j] == 'e' && np < SENS_ARGS_MAX) pats[np++] = v;
                if (a[j] == 'f') have_f = 1;
                break;
            }
            continue;
        }
        if (nq < SENS_ARGS_MAX) pos[nq++] = a;
    }
    int first_file = 0;
    if (np == 0 && !have_f && nq > 0) { pats[np++] = pos[0]; first_file = 1; }
    for (int i = 0; i < np; i++)
        if (sens_pattern_hits(pats[i])) { sens_note(SENS_CRED); return; }
    for (int i = first_file; i < nq; i++)
        if (sens_dir_sensitive(pos[i], recursive)) { sens_note(SENS_CRED); return; }
}

/* The rules for a command word and its arguments; base is the word with its
 * path stripped. Called only where a command is about to be classified (not
 * for device rulesets), before any class rule, and returns nothing: it notes
 * the phrase. Out of line so the recursing caller carries none of its
 * buffers. */
static int sens_cmd_known(const char *base, size_t bl)
{
    static const char *const words[] = {
        "printenv", "env", "set", "export", "declare", "typeset", "compgen", "history",
        "get-history", "crontab", "kubectl", "oc", "vault", "aws", "gpg", "gpg2", "docker",
        "podman", "git", "get-childitem", "gci", "get-item", "gi", "ls", "dir", "grep", "egrep",
        "fgrep", "rg", "ag", "ack", "ps", NULL
    };
    for (int i = 0; words[i]; i++)
        if (sens_ci_eq(base, bl, words[i])) return 1;
    return 0;
}

static void sens_command_rules_known(const char *base, size_t bl, SensArgs *gp)
{
    SensArgs g = *gp;
    if (g.over) { sens_note(SENS_MANY); return; }

    if (sens_ci_eq(base, bl, "printenv")) {
        int any = 0;
        for (int i = 0; i < g.n; i++) {
            if (sens_arg_is_flag(g.a[i])) continue;
            any = 1;
            /* a variable holding a secret file's path ("printenv
             * KUBECONFIG") only names it, unless the line can hand the
             * name on to a reader: a substitution, a pipe, a group */
            size_t al = strlen(g.a[i]);
            if (sens_name_is_secret(g.a[i], al) ||
                (sens_name_is_secret_path(g.a[i], al) && (sens_line_hands_on || sens_in_subst)))
            { sens_note(SENS_VAR); return; }
            /* "printenv $Q": a name the rules cannot read, or none at all
             * (an empty expansion lists the whole environment) */
            if (strpbrk(g.a[i], "$`")) { sens_note(SENS_ENV); return; }
        }
        if (!any) sens_note(SENS_ENV);
    } else if (sens_ci_eq(base, bl, "env")) {
        for (int i = 0; i < g.n; i++) {
            const char *w = g.a[i];
            if (strcmp(w, "-u") == 0 || strcmp(w, "-C") == 0 || strcmp(w, "-S") == 0 ||
                strcmp(w, "--unset") == 0 || strcmp(w, "--chdir") == 0) { i++; continue; }
            if (sens_arg_is_flag(w) || strchr(w, '=')) continue;
            return;                       /* env runs a command */
        }
        sens_note(SENS_ENV);
    } else if (sens_ci_eq(base, bl, "set")) {
        if (g.total == 0) sens_note(SENS_ENV);
    } else if (sens_ci_eq(base, bl, "export")) {
        int only_p = 1;
        for (int i = 0; i < g.n; i++)
            if (!(sens_arg_is_flag(g.a[i]) && strchr(g.a[i], 'p'))) only_p = 0;
        if (only_p) sens_note(SENS_ENV);
    } else if (sens_ci_eq(base, bl, "declare") || sens_ci_eq(base, bl, "typeset")) {
        int names = 0;
        for (int i = 0; i < g.n; i++) {
            if (sens_arg_is_flag(g.a[i])) continue;
            names = 1;
            if (sens_short_flag_has(&g, 'p') &&
                sens_name_is_secret(g.a[i], strcspn(g.a[i], "=")))
            { sens_note(SENS_VAR); return; }
        }
        if (!names) sens_note(SENS_ENV);
    } else if (sens_ci_eq(base, bl, "compgen")) {
        if (sens_short_flag_has(&g, 'v') || sens_short_flag_has(&g, 'e')) sens_note(SENS_ENV);
        else for (int i = 0; i + 1 < g.n; i++)
            if (strcmp(g.a[i], "-A") == 0 &&
                (sens_streqi(g.a[i + 1], "variable") || sens_streqi(g.a[i + 1], "export")))
                sens_note(SENS_ENV);
    } else if (sens_ci_eq(base, bl, "history") || sens_ci_eq(base, bl, "get-history")) {
        sens_note(SENS_HIST);
    } else if (sens_ci_eq(base, bl, "crontab")) {
        if (sens_short_flag_has(&g, 'l') || sens_any_arg(&g, "--list")) sens_note(SENS_CRON);
    } else if (sens_ci_eq(base, bl, "kubectl") || sens_ci_eq(base, bl, "oc")) {
        /* The flags whose value is the next word: that word is never the
         * resource. A flag not listed is read as taking none, so the word
         * after it may be taken for the resource: more marks, never fewer
         * for a plain "secret". */
        static const char *const kube_vals[] = {
            "-n", "--namespace", "-l", "--selector", "-o", "--output", "--field-selector",
            "-L", "--label-columns", "--sort-by", "--template", "--context", "--cluster",
            "--user", "--kubeconfig", "-s", "--server", "--token", "--as", "--as-group",
            "--as-uid", "--request-timeout", "--chunk-size", "-f", "--filename", "-k",
            "--kustomize", "--subresource", "--cache-dir", "--certificate-authority",
            "--client-certificate", "--client-key", "--tls-server-name", "--profile",
            "--profile-output", "-c", "--container", "-v", "--v", "--log-dir", "--log-file",
            "--password", "--username", NULL
        };
        /* long flags known to take no value */
        static const char *const kube_bools[] = {
            "--all-namespaces", "--show-labels", "--no-headers", "--watch", "--watch-only",
            "--output-watch-events", "--show-kind", "--ignore-not-found",
            "--show-managed-fields", "--server-print", "--recursive", "--all",
            "--insecure-skip-tls-verify", "--warnings-as-errors", "--match-server-version", NULL
        };
        int gi = -1;
        for (int i = 0; i < g.n && gi < 0; i++)
            if (!sens_arg_is_flag(g.a[i]) && strcmp(g.a[i], "get") == 0) gi = i;
        /* plain words that may still be the resource: one, or two after
         * a long flag not listed ("--kuberc f secret.v1": the flag may
         * take "f" as its value) */
        int res_left = 1, val_next = 0;
        for (int i = gi + 1; gi >= 0 && i < g.n; i++) {
            const char *w = g.a[i];
            int at_res = 0;   /* the resource ("pods,secrets.v1.", "secret.v1/x") */
            if (val_next) {
                val_next = 0;   /* a flag's value: only the plain word counts */
            } else if (sens_arg_is_flag(w)) {
                /* "--raw=/api/v1/secrets" */
                if (strncmp(w, "--raw=", 6) != 0) {
                    size_t fl = strlen(w);
                    if (tok_in_list(w, fl, kube_vals)) val_next = 1;
                    else if (res_left > 0 && w[1] == '-' && !strchr(w, '=') &&
                             !tok_in_list(w, fl, kube_bools))
                        res_left = 2;
                    continue;
                }
                w += 6;
            } else {
                at_res = res_left > 0;
                if (res_left > 0) res_left--;
            }
            while (*w) {
                size_t pl = strcspn(w, ",/?&=#");
                /* "secrets.v1.", "secret.v1": resource.version.group, only
                 * where the resource stands ("-n secret.ns" is a namespace,
                 * "pod secret.v1" a name) */
                const char *dot = memchr(w, '.', pl);
                size_t rl = dot ? (size_t)(dot - w) : pl;
                if (tok_eq_ci(w, pl, "secret") || tok_eq_ci(w, pl, "secrets") ||
                    (at_res && (tok_eq_ci(w, rl, "secret") || tok_eq_ci(w, rl, "secrets")))) {
                    sens_note(SENS_STORE);
                    return;
                }
                if (!w[pl]) break;
                w += pl + 1;
            }
        }
    } else if (sens_ci_eq(base, bl, "grep") || sens_ci_eq(base, bl, "egrep") ||
               sens_ci_eq(base, bl, "fgrep") || sens_ci_eq(base, bl, "rg") ||
               sens_ci_eq(base, bl, "ag") || sens_ci_eq(base, bl, "ack")) {
        sens_grep_rule(&g, sens_ci_eq(base, bl, "rg"),
                       sens_ci_eq(base, bl, "rg") || sens_ci_eq(base, bl, "ag") ||
                       sens_ci_eq(base, bl, "ack"));
    } else if (sens_ci_eq(base, bl, "vault")) {
        int a = sens_nonflag(&g, 0), b = sens_nonflag(&g, 1);
        if (sens_arg_eq(&g, a, "read") || (sens_arg_eq(&g, a, "kv") && sens_arg_eq(&g, b, "get")))
            sens_note(SENS_STORE);
    } else if (sens_ci_eq(base, bl, "aws")) {
        for (int k = 0; sens_nonflag(&g, k) >= 0; k++) {
            int a = sens_nonflag(&g, k), b = sens_nonflag(&g, k + 1);
            if ((sens_arg_eq(&g, a, "configure") && sens_arg_eq(&g, b, "list")) ||
                (sens_arg_eq(&g, a, "sts") && sens_arg_eq(&g, b, "get-session-token")))
            { sens_note(SENS_CRED); return; }
        }
    } else if (sens_ci_eq(base, bl, "gpg") || sens_ci_eq(base, bl, "gpg2")) {
        if (sens_any_arg(&g, "--export-secret-keys") || sens_any_arg(&g, "--export-secret-subkeys"))
            sens_note(SENS_STORE);
    } else if (sens_ci_eq(base, bl, "docker") || sens_ci_eq(base, bl, "podman")) {
        if (sens_arg_eq(&g, sens_nonflag(&g, 0), "inspect") ||
            sens_arg_eq(&g, sens_nonflag(&g, 1), "inspect"))
            sens_note(SENS_ENV);
    } else if (sens_ci_eq(base, bl, "git")) {
        int sub = -1;
        for (int i = 0; i < g.n; i++) {
            if (strcmp(g.a[i], "-C") == 0 || strcmp(g.a[i], "-c") == 0) { i++; continue; }
            if (sens_arg_is_flag(g.a[i])) continue;
            sub = i;
            break;
        }
        if (sub >= 0 && sens_ci_prefix(g.a[sub], strlen(g.a[sub]), "credential")) {
            sens_note(SENS_CRED);
        } else if (sub >= 0 && strcmp(g.a[sub], "config") == 0) {
            for (int i = sub + 1; i < g.n; i++)
                if (strcmp(g.a[i], "--list") == 0 || strcmp(g.a[i], "-l") == 0 ||
                    strcmp(g.a[i], "--get-all") == 0) { sens_note(SENS_STORE); return; }
        }
    } else if (sens_ci_eq(base, bl, "ps")) {
        /* BSD 'e' ("ps e", "ps auxe") shows each process's environment. The
         * values of the options that take one are skipped: "-u steve", "axo
         * user", "--format user". procps-ng reads the whole line again as
         * BSD options, dashes ignored, when a dash word fails as a Unix one:
         * a letter Unix ps does not have ("-x", "-S"), or a value glued to
         * a Unix option that may be bad ("-ue": user "e"). Then the 'e' of
         * "-ex" or "-auxe" shows the environment too (procps-ng 4.0.4). */
        static const char *const long_vals[] = {
            "--sort", "--format", "--pid", "--ppid", "--quick-pid", "--user", "--User", "--group",
            "--Group", "--tty", "--sid", "--cols", "--columns", "--rows", "--lines", "--width", NULL
        };
        static const char unix_flags[] = "aAcdefFHjlLmMNPTVwyZ";
        static const char unix_vals[] = "CDGgknOopqstUu";
        static const char bsd_vals[] = "OopqtUk";
        int rebsd = 0;
        int threads = 0, forest = 0;   /* -T or -m; -H or --forest */
        for (int i = 0; i < g.n && !rebsd; i++) {
            const char *w = g.a[i];
            size_t wl = strlen(w);
            if (w[0] == '-' && w[1] == '-') {
                if (strcmp(w, "--forest") == 0) forest = 1;
                if (!strchr(w, '=') && tok_in_list(w, wl, long_vals)) i++;
                continue;
            }
            if (w[0] != '-') {
                /* a BSD word: its value letter takes the next word */
                for (size_t k = 0; k < wl && isalpha((unsigned char)w[k]); k++)
                    if (strchr(bsd_vals, w[k])) { if (k + 1 == wl) i++; break; }
                continue;
            }
            for (size_t k = 1; k < wl; k++) {
                char c = w[k];
                if (strchr(unix_vals, c)) {
                    if (k + 1 == wl) {
                        /* the value is the next word. u, g, s, t and n
                         * with none ("ps -eu") fail as Unix options, and
                         * so do u, g, s and n when an option follows
                         * ("ps -eu -f"; "-u -1" is a user id) */
                        const char *nx = i + 1 < g.n ? g.a[i + 1] : NULL;
                        if (strchr("ugstn", c) &&
                            (!nx || (c != 't' && nx[0] == '-' && nx[1] &&
                                     !isdigit((unsigned char)nx[1]))))
                            rebsd = 1;
                        else
                            i++;
                    } else if (c != 'C') {
                        rebsd = 1;                      /* a glued value may be bad */
                    }
                    break;
                }
                if (!strchr(unix_flags, c)) { rebsd = 1; break; }
                if (c == 'T' || c == 'm') threads = 1;
                if (c == 'H') forest = 1;
            }
        }
        /* threads shown in a forest: procps reads the line again as BSD
         * options ("ps -eTH", "ps -emH", "ps -e --forest -T") */
        if (threads && forest) rebsd = 1;
        for (int i = 0; i < g.n; i++) {
            const char *w = g.a[i];
            size_t wl = strlen(w);
            if (w[0] == '-' && w[1] == '-') {
                if (!strchr(w, '=') && tok_in_list(w, wl, long_vals)) i++;
                continue;
            }
            int dash = w[0] == '-';
            if (dash && !rebsd) {
                /* Unix options: '-e' selects every process */
                for (size_t k = 1; k < wl; k++)
                    if (strchr(unix_vals, w[k])) { if (k + 1 == wl) i++; break; }
                continue;
            }
            /* BSD letters up to the first that takes a value, or the first
             * character no option letter is (a pid list, "e1") */
            for (size_t k = (size_t)dash; k < wl && isalpha((unsigned char)w[k]); k++) {
                if (strchr(bsd_vals, w[k])) {
                    if (k + 1 == wl) i++;   /* its value is the next word */
                    break;
                }
                if (w[k] == 'e') { sens_note(SENS_ENV); return; }
            }
        }
    } else if (sens_ci_eq(base, bl, "get-childitem") || sens_ci_eq(base, bl, "gci") ||
               sens_ci_eq(base, bl, "get-item") || sens_ci_eq(base, bl, "gi") ||
               sens_ci_eq(base, bl, "ls") || sens_ci_eq(base, bl, "dir") ||
               sens_ci_eq(base, bl, "get-content") || sens_ci_eq(base, bl, "gc") ||
               sens_ci_eq(base, bl, "type") || sens_ci_eq(base, bl, "cat")) {
        /* PowerShell's env: drive; Get-Content (type, cat, gc) reads a
         * variable's value from it */
        for (int i = 0; i < g.n; i++) {
            const char *w = g.a[i];
            if (!tok_prefix_ci(w, strlen(w), "env:")) continue;
            w += 4;
            if (!*w || strpbrk(w, "*?")) { sens_note(SENS_ENV); return; }
            if (sens_name_is_secret(w, strlen(w))) { sens_note(SENS_VAR); return; }
        }
    }
}

static __attribute__((noinline)) void sens_command_rules(const char *base, size_t bl,
                                                          const char *args)
{
    if (is_db_cli(base, bl)) {
        /* Behind a wrapper this rule set does not run the database rules:
         * they still note the credential reads ("CONFIG GET requirepass"). */
        const char *why;
        (void)scan_db_cli_args(base, bl, args, args + strlen(args), &why);
        return;
    }
    /* Get-Content and its aliases matter only on a drive (env:); a cat with
     * no ':' in its arguments is left to the path rules */
    int env_reader = (sens_ci_eq(base, bl, "get-content") || sens_ci_eq(base, bl, "gc") ||
                      sens_ci_eq(base, bl, "type") || sens_ci_eq(base, bl, "cat")) &&
                     strchr(args, ':') != NULL;
    if (!env_reader && !sens_cmd_known(base, bl)) return;
    SensArgs g;
    sens_args_read(&g, args);
    sens_command_rules_known(base, bl, &g);
    if (!g.over && sens_args_unescape(&g)) sens_command_rules_known(base, bl, &g);
    sens_args_free(&g);
}

static CmdSafetyLevel classify_linux_segment_raw(const char *seg, size_t seg_len,
                                                  char *reason_buf, size_t reason_buf_size);

/* Nesting of classify_linux_segment() through the wrappers that hand it the
 * rest of the line (env, nice, timeout, sudo, ... and a quoted word after
 * sudo). The text is AI-supplied, so "sudo sudo sudo ..." must not recurse
 * until the stack runs out: past this many levels the segment is UNKNOWN
 * (and sudo's WRITE floor still applies). Real stacks are two or three deep. */
#define SEG_NEST_LIMIT 16
static _Thread_local int seg_nest = 0;

/* The first word read the way the shell does: 'rm', "rm" and r\m are rm.
 * Under the POSIX reading the quotes and escapes come off before the path is
 * stripped (today a backslash was taken for a path separator: "unrecognised
 * command: m"); the PowerShell reading keeps a backslash as a separator, so a
 * word with a backslash is classified both ways and the worse reading wins.
 * Kept out of line so the common unquoted path does not carry its buffers.
 * Returns 0 when the word cannot be rewritten (the caller classifies the
 * segment as it stands). */
static __attribute__((noinline)) int classify_quoted_first_word(
    const char *seg, size_t seg_len, const char *ts, size_t tl,
    char *reason_buf, size_t reason_buf_size, CmdSafetyLevel *out)
{
    char word[256];
    int trunc = 0;
    const char *wp = ts;
    const char *rs, *re;
    if (!next_shell_word(&wp, ts + tl, word, sizeof word, &trunc, &rs, &re) ||
        trunc || !word_is_plain(word))
        return 0;
    /* The word was measured against the whole text, not the segment: when a
     * quote left open runs it past the segment's end there is nothing sound
     * to splice, so the caller classifies the segment as it stands. */
    if (ts + tl > seg + seg_len) return 0;
    size_t head = (size_t)(ts - seg);
    size_t tail = (size_t)((seg + seg_len) - (ts + tl));
    size_t wl = strlen(word);
    char *alt = (char *)malloc(head + wl + tail + 1);
    if (!alt) return 0;
    memcpy(alt, seg, head);
    memcpy(alt + head, word, wl);
    memcpy(alt + head + wl, ts + tl, tail);
    alt[head + wl + tail] = '\0';
    char r_alt[256], r_raw[256];
    r_alt[0] = r_raw[0] = '\0';
    CmdSafetyLevel res = classify_linux_segment_raw(alt, head + wl + tail,
                                                     r_alt, sizeof r_alt);
    const char *why = r_alt;
    if (tok_mode == QMODE_POSIX && memchr(ts, '\\', tl)) {
        CmdSafetyLevel other = classify_linux_segment_raw(seg, seg_len,
                                                           r_raw, sizeof r_raw);
        if (other > res) { res = other; why = r_raw; }
    }
    if (reason_buf && reason_buf_size > 0 && why[0])
        snprintf(reason_buf, reason_buf_size, "%s", why);
    free(alt);
    *out = res;
    return 1;
}

static CmdSafetyLevel classify_linux_segment(const char *seg, size_t seg_len,
                                              char *reason_buf, size_t reason_buf_size)
{
    if (seg_nest >= SEG_NEST_LIMIT) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "wrappers nested too deeply to classify");
        return CMD_UNKNOWN;
    }
    CmdSafetyLevel res;
    const char *p = seg;
    const char *ts;
    size_t tl;
    seg_nest++;
    if (next_token(&p, &ts, &tl) && word_has_quoting(ts, tl) &&
        classify_quoted_first_word(seg, seg_len, ts, tl, reason_buf, reason_buf_size, &res)) {
        seg_nest--;
        return res;
    }
    res = classify_linux_segment_raw(seg, seg_len, reason_buf, reason_buf_size);
    seg_nest--;
    return res;
}

/* crontab, by its options (spec decision 11). Returns CMD_CRITICAL when the
 * crontab is removed (-r in any short-flag cluster, or --remove), CMD_READ
 * for a bare listing (-l or --list, optionally with -u USER, -i, -s), and -1
 * for everything else so the usual WRITE rules apply: -e, a FILE, "-", no
 * arguments, or any option not understood. getopt semantics: "-u" and "-x"
 * take a value, the rest of its own cluster if there is one, else the next
 * word; so "-ur root" is user "r" and a FILE "root", not -r. Quote and
 * backslash characters are skipped, as the shell would drop them. */
static int cron_is_quote(char ch) { return ch == '\'' || ch == '"' || ch == '\\'; }

static int crontab_class(const char *args)
{
    int seen_l = 0, seen_r = 0, other = 0, want_value = 0, opts_done = 0;
    const char *ts;
    size_t tl;

    while (next_token(&args, &ts, &tl)) {
        const char *c = ts, *end = ts + tl;
        if (want_value) { want_value = 0; continue; }
        while (c < end && cron_is_quote(*c)) c++;
        if (opts_done || c >= end || *c != '-' || c + 1 >= end) {
            other = 1; /* FILE, "-" (stdin), or after "--" */
            continue;
        }
        c++;
        if (*c == '-') {
            const char *w = c + 1;
            size_t wl = (size_t)(end - w);
            if (wl == 0) opts_done = 1;
            else if (tok_eq(w, wl, "list")) seen_l = 1;
            else if (tok_eq(w, wl, "remove")) seen_r = 1;
            else other = 1;
            continue;
        }
        for (; c < end; c++) {
            if (cron_is_quote(*c)) continue;
            if (*c == 'l') seen_l = 1;
            else if (*c == 'r') seen_r = 1;
            else if (*c == 'i' || *c == 's') { /* harmless flags */ }
            else if (*c == 'u' || *c == 'x') {
                const char *rest = c + 1;
                if (*c == 'x') other = 1; /* debug switch: not a plain listing */
                while (rest < end && cron_is_quote(*rest)) rest++;
                if (rest >= end) want_value = 1;
                break; /* the rest of the cluster is the value */
            } else other = 1;
        }
    }
    if (seen_r) return (int)CMD_CRITICAL;
    if (seen_l && !other) return (int)CMD_READ;
    return -1;
}

/* The segment whose "sets a variable" floor is being weighed: classified
 * again with that check passed over, so the command keeps its own level
 * ("rm -rf / $[N++]" stays CRITICAL). Consumed on use. */
static _Thread_local const char *as_floor_seg = NULL;
static _Thread_local size_t as_floor_len = 0;

static CmdSafetyLevel classify_linux_segment_raw(const char *seg, size_t seg_len,
                                                  char *reason_buf, size_t reason_buf_size)
{
    const char *p = seg;
    const char *seg_end = seg + seg_len;
    const char *tok1_start, *tok2_start, *tok3_start;
    size_t tok1_len, tok2_len, tok3_len;
    int has_sudo = 0;

    CmdSafetyLevel redir = scan_redirects(seg, seg_len);

    if (!next_token(&p, &tok1_start, &tok1_len))
        return redir;

    const char *base1;
    size_t base1_len;
    base1 = strip_path(tok1_start, tok1_len, &base1_len);

    if (tok_eq(base1, base1_len, "sudo") || tok_eq(base1, base1_len, "su")
        || tok_eq(base1, base1_len, "doas")) {
        has_sudo = 1;
        while (*p == ' ' || *p == '\t') p++;
        while (*p == '-') {
            /* A flag; it keeps the next word as its value only when it is
             * one of sudo's flags that takes one ("-u root"), not "-E", "-H"
             * or "--", which the command follows directly. */
            const char *fs = p;
            while (*p && *p != ' ' && *p != '\t') p++;
            size_t fl = (size_t)(p - fs);
            int takes = (fl == 2 && strchr("ughpCDRTUrt", fs[1]) != NULL) ||
                        (fl > 2 && fs[1] == '-' && memchr(fs, '=', fl) == NULL &&
                         (tok_eq(fs, fl, "--user") || tok_eq(fs, fl, "--group") ||
                          tok_eq(fs, fl, "--host") || tok_eq(fs, fl, "--prompt") ||
                          tok_eq(fs, fl, "--chdir") || tok_eq(fs, fl, "--close-from")));
            while (*p == ' ' || *p == '\t') p++;
            if (takes) {
                while (*p && *p != ' ' && *p != '\t') p++;
                while (*p == ' ' || *p == '\t') p++;
            }
            if (fl == 2 && fs[1] == '-') break;       /* "--" ends sudo's flags */
        }
        if (!next_token(&p, &tok1_start, &tok1_len)) {
            CmdSafetyLevel level = CMD_WRITE;
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "sudo/su escalation");
            return level > redir ? level : redir;
        }
        if (word_has_quoting(tok1_start, tok1_len)) {
            /* "sudo 'rm' ..." : the command after sudo is read the same way
             * a first word is. */
            CmdSafetyLevel level = classify_linux_segment(
                tok1_start, (size_t)(seg_end - tok1_start), reason_buf, reason_buf_size);
            if (level < CMD_WRITE) level = CMD_WRITE;
            return level > redir ? level : redir;
        }
        base1 = strip_path(tok1_start, tok1_len, &base1_len);
    }

    /* Sensitive-read command rules: the command word is final here (sudo
     * peeled, wrappers still to recurse into). LINUX and UNKNOWN only. */
    if (sens_cmd_rules && !sens_phrase[0]) {
        const char *sb = tok1_start, *sp = p;
        size_t sbl = tok1_len;
        sens_peel(&sb, &sbl, &sp);
        sens_command_rules(sb, sbl, sp);
    }

    /* "NAME=value cmd" and "exec cmd": the command that follows is judged,
     * and the line is never lower than UNKNOWN (a variable can change what a
     * command does, "LD_PRELOAD=x ls"). */
    {
        size_t assign_k = assign_name_len(tok1_start, tok1_len);
        int assign = assign_k > 0;
        /* Any word of the segment that sets a variable the same way: an
         * argument "${NAME:=x}" / "${NAME=x}", or "printf -v NAME". */
        const char *as_name = NULL;
        size_t as_len = 0;
        char pv_name[SENS_PV_NAME];
        if (!assign || env_var_is_benign(tok1_start, assign_k)) {
            /* over the segment's raw text: a blank inside "$[ N=5 ]" is
             * not a word break to the shell */
            if (tok_mode == QMODE_POSIX) {
                if (assign_in_text(seg, seg_len, pv_name, sizeof pv_name)) {
                    as_name = pv_name;
                    as_len = strlen(pv_name);
                }
            } else {
                /* the PowerShell reading: quotes are not the shell's, so
                 * every expansion in the text counts */
                as_name = assign_in_word(seg, seg_len, &as_len, 0);
            }
            const char *sc = p, *ts;
            size_t tl;
            /* printf reads "-v NAME" / "-vNAME" (quoted or escaped alike)
             * among its options, which end at "--" or the format string. A
             * word there that an expansion or a brace list can turn into
             * "-v" ("$Q", "$'-v'", "{-v,NAME}", "-$X"), or a -v name spelt
             * with one ("${X}NAME", "$'NAME'"), sets a variable the rules
             * cannot name: WRITE. */
            int is_printf = tok_eq(base1, base1_len, "printf");
            int after_v = 0;
            int fmt = 0;      /* printf: 1 the format word is next, 2 it was read */
            int fmt_n = 0;    /* the format may hold "%n" */
            while (!as_name && is_printf && next_token(&sc, &ts, &tl)) {
                /* a line continuation is gone before the shell splits
                 * words: "printf \<newline>-v NAME" */
                char cw[2 * SENS_PV_NAME];
                size_t cl = strip_line_continuations(ts, tl, cw, sizeof cw);
                if (cl == (size_t)-1) {
                    as_name = PRINTF_OPAQUE_NAME;
                    as_len = sizeof PRINTF_OPAQUE_NAME - 1;
                    continue;
                }
                if (cl == 0) continue;   /* "\<newline>" alone: no word at all */
                if (cl != tl) { ts = cw; tl = cl; }
                if (fmt == 2) {
                    /* "%n" stores a count in the variable this names */
                    if (fmt_n) {
                        as_name = PRINTF_N_NAME;
                        as_len = sizeof PRINTF_N_NAME - 1;
                    }
                    continue;
                }
                if (fmt == 1) {
                    fmt = 2;
                    fmt_n = printf_format_may_set(ts, tl);
                    continue;
                }
                if (printf_word_opaque(ts, tl, after_v)) {
                    /* "$HOME\n", "${GREEN}ok\n", $'a\tb': provably the
                     * format, so the options have ended */
                    if (!after_v && printf_word_is_format(ts, tl)) {
                        fmt = 2;
                        fmt_n = printf_format_may_set(ts, tl);
                        continue;
                    }
                    as_name = PRINTF_OPAQUE_NAME;
                    as_len = sizeof PRINTF_OPAQUE_NAME - 1;
                    continue;
                }
                char uw[SENS_PV_NAME];
                tok_unquote(ts, tl, uw, sizeof uw);
                const char *nm = NULL;
                if (after_v) {
                    nm = uw;
                    after_v = 0;
                } else if (strcmp(uw, "--") == 0) {
                    fmt = 1;
                } else if (uw[0] == '-' && uw[1] == 'v') {
                    if (uw[2]) nm = uw + 2;
                    else after_v = 1;
                } else {
                    fmt = 2;
                    fmt_n = printf_format_may_set(ts, tl);
                }
                if (nm) {
                    size_t nk = var_name_len(nm, nm + strlen(nm));
                    if (nk > 0 && !env_var_is_benign(nm, nk)) {
                        memcpy(pv_name, nm, nk);
                        pv_name[nk] = '\0';
                        as_name = pv_name;
                        as_len = nk;
                    }
                }
            }
        }
        if (as_name && as_floor_seg == seg && as_floor_len == seg_len) {
            as_floor_seg = NULL;   /* the second reading: the command's own rules */
            as_name = NULL;
        }
        if (as_name) {
            /* WRITE at least, never lower than the command itself: the
             * segment is read again with this check passed over. */
            char own_reason[256];
            own_reason[0] = '\0';
            const char *saved_seg = as_floor_seg;
            size_t saved_len = as_floor_len;
            as_floor_seg = seg;
            as_floor_len = seg_len;
            CmdSafetyLevel own = classify_linux_segment_raw(seg, seg_len, own_reason,
                                                            sizeof own_reason);
            as_floor_seg = saved_seg;
            as_floor_len = saved_len;
            if (reason_buf && reason_buf_size > 0) {
                if (own > CMD_WRITE && own_reason[0])
                    snprintf(reason_buf, reason_buf_size, "%s", own_reason);
                else
                    snprintf(reason_buf, reason_buf_size,
                             "sets %.*s, which can make a command run a program", (int)as_len, as_name);
            }
            if (own < CMD_WRITE) own = CMD_WRITE;
            return own > redir ? own : redir;
        }
        if (assign) {
            size_t k = assign_k;
            if (!env_var_is_benign(tok1_start, k)) {
                CmdSafetyLevel inner = CMD_WRITE;
                if (p < seg_end) {
                    char ir[256];
                    ir[0] = '\0';
                    CmdSafetyLevel l2 = classify_linux_segment(p, (size_t)(seg_end - p), ir, sizeof ir);
                    if (l2 > inner) inner = l2;
                    if (l2 > CMD_WRITE && reason_buf && reason_buf_size > 0) {
                        snprintf(reason_buf, reason_buf_size, "%s", ir);
                        return inner > redir ? inner : redir;
                    }
                }
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size,
                             "sets %.*s, which can make a command run a program", (int)k, tok1_start);
                return inner > redir ? inner : redir;
            }
        }
        if ((assign || tok_eq(base1, base1_len, "exec")) && p < seg_end) {
            char inner_reason[256];
            inner_reason[0] = '\0';
            CmdSafetyLevel inner = classify_linux_segment(p, (size_t)(seg_end - p),
                                                          inner_reason, sizeof inner_reason);
            if (inner > CMD_UNKNOWN) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "%s", inner_reason);
                if (has_sudo && inner < CMD_WRITE) inner = CMD_WRITE;
                return inner > redir ? inner : redir;
            }
        }
    }

    if (tok_eq(base1, base1_len, "export") || tok_eq(base1, base1_len, "readonly") ||
        tok_eq(base1, base1_len, "declare") || tok_eq(base1, base1_len, "typeset")) {
        const char *sc = p;
        const char *ts;
        size_t tl;
        while (next_token(&sc, &ts, &tl)) {
            if (ts[0] == '-') continue;
            size_t k = assign_name_len(ts, tl);
            if (k > 0 && !env_var_is_benign(ts, k)) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size,
                             "sets %.*s, which can make a command run a program", (int)k, ts);
                return CMD_WRITE > redir ? CMD_WRITE : redir;
            }
        }
    }

    if (tok_eq(base1, base1_len, "init")) {
        const char *arg_start;
        size_t arg_len;
        if (next_token(&p, &arg_start, &arg_len)) {
            if (tok_eq(arg_start, arg_len, "0") || tok_eq(arg_start, arg_len, "6")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "init 0/6: system halt/reboot");
                return CMD_CRITICAL;
            }
        }
    }

    if (tok_eq(base1, base1_len, "crontab")) {
        int cl = crontab_class(p);
        if (cl >= 0) {
            CmdSafetyLevel level = (CmdSafetyLevel)cl;
            if (level == CMD_CRITICAL) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "crontab -r: deletes the crontab");
            } else {
                if (has_sudo && level < CMD_WRITE) level = CMD_WRITE;
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "crontab -l: lists the crontab");
            }
            return level > redir ? level : redir;
        }
    }

    /* sh -c BODY, eval, watch, xargs and parallel run a command line: it is
     * classified in full, never lower than the wrapper's own floor. */
    {
        CmdSafetyLevel wl;
        char wr[256];
        if (classify_line_wrapper(base1, base1_len, p, seg_end, &wl, wr, sizeof wr)) {
            if (redir > wl) wl = redir;
            if (has_sudo && wl < CMD_WRITE) wl = CMD_WRITE;
            if (wl > CMD_READ && reason_buf && reason_buf_size > 0) {
                if (wr[0])
                    snprintf(reason_buf, reason_buf_size, "%s", wr);
                else if (has_sudo)
                    snprintf(reason_buf, reason_buf_size, "sudo escalation of %.*s",
                             (int)base1_len, base1);
                else if (redir >= wl)
                    snprintf(reason_buf, reason_buf_size,
                             "%.*s: output redirection writes to a file",
                             (int)base1_len, base1);
            }
            return wl;
        }
    }

    /* Wrappers: env, nice, nohup, timeout, command, exec, time (and
     * /usr/bin/time), stdbuf, ionice and setsid run another command. Their
     * own options are checked against an allow-list -- anything else is at
     * least UNKNOWN, time -o/-a and ionice -p/-P/-u are WRITE -- and the
     * wrapped command is classified recursively, so the result is never
     * lower than the wrapped command alone. Run before any allow-list rule
     * so "env rm F" cannot ride "env"'s bare-form READ. nohup is at least
     * WRITE: it writes nohup.out. */
    if (is_wrapper_cmd(base1, base1_len)) {
        int is_env     = tok_eq(base1, base1_len, "env");
        int is_timeout = tok_eq(base1, base1_len, "timeout");
        int is_command = tok_eq(base1, base1_len, "command");
        int is_nohup   = tok_eq(base1, base1_len, "nohup");
        int need_duration = is_timeout;
        CmdSafetyLevel wlvl = redir;
        const char *scan = p;
        const char *ts;
        size_t tl;

        /* "command -v NAME" / "command -V NAME" report how a name would be
         * interpreted -- they never run it. */
        if (is_command) {
            const char *look = scan;
            if (next_token(&look, &ts, &tl) &&
                (tok_eq(ts, tl, "-v") || tok_eq(ts, tl, "-V"))) {
                return has_sudo && redir < CMD_WRITE ? CMD_WRITE : redir;
            }
        }

        for (;;) {
            const char *look = scan;
            if (!next_token(&look, &ts, &tl)) break;
            if (tok_is_obscured_flag(ts, tl)) {
                if (wlvl < CMD_UNKNOWN) wlvl = CMD_UNKNOWN;
                scan = look;
                continue;
            }
            if (tl >= 1 && ts[0] == '-' && !(need_duration && tl > 1 &&
                                              isdigit((unsigned char)ts[1]))) {
                int takes = 0;
                CmdSafetyLevel fl = CMD_READ;
                scan = look;
                if (tok_eq(ts, tl, "--")) break;
                if (!wrapper_flag(base1, base1_len, ts, tl, &takes, &fl)) {
                    if (fl < CMD_UNKNOWN) fl = CMD_UNKNOWN;
                }
                if (fl > wlvl) wlvl = fl;
                if (is_env && (tok_eq(ts, tl, "-S") || tok_prefix(ts, tl, "-S") ||
                               tok_eq(ts, tl, "--split-string") ||
                               tok_prefix(ts, tl, "--split-string="))) {
                    /* The value is itself a command line. */
                    char buf[1024];
                    const char *v = NULL; size_t vl = 0;
                    if (takes) {
                        if (next_token(&scan, &v, &vl)) tok_unquote(v, vl, buf, sizeof buf);
                        else buf[0] = '\0';
                        takes = 0;
                    } else {
                        const char *eq = memchr(ts, '=', tl);
                        const char *vs = eq ? eq + 1 : ts + 2;
                        tok_unquote(vs, (size_t)((ts + tl) - vs), buf, sizeof buf);
                    }
                    if (buf[0]) {
                        CmdSafetyLevel sl = classify_linux_segment(buf, strlen(buf), NULL, 0);
                        if (sl > wlvl) wlvl = sl;
                    }
                    if (wlvl < CMD_UNKNOWN) wlvl = CMD_UNKNOWN;
                }
                if (takes) {
                    const char *v; size_t vl;
                    (void)next_token(&scan, &v, &vl);
                }
                continue;
            }
            if (is_env) {
                size_t k = 0;
                while (k < tl && (isalnum((unsigned char)ts[k]) || ts[k] == '_')) k++;
                if (k > 0 && k < tl && ts[k] == '=') {
                    if (!env_var_is_benign(ts, k) && wlvl < CMD_WRITE)
                        wlvl = CMD_WRITE;
                    scan = look;
                    continue;
                }
            }
            if (need_duration) { /* timeout DURATION */
                need_duration = 0;
                scan = look;
                continue;
            }
            break;
        }

        const char *cmd_start = NULL;
        const char *cmd_end = NULL;
        while (next_token(&scan, &ts, &tl)) {
            if (!cmd_start) cmd_start = ts;
            cmd_end = ts + tl;
        }

        if (is_nohup && wlvl < CMD_WRITE) wlvl = CMD_WRITE;
        if (cmd_start) {
            CmdSafetyLevel sub = classify_linux_segment(cmd_start,
                                                          (size_t)(cmd_end - cmd_start),
                                                          NULL, 0);
            CmdSafetyLevel lvl = sub > wlvl ? sub : wlvl;
            if (has_sudo && lvl < CMD_WRITE) lvl = CMD_WRITE;
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "%.*s wraps: %.*s",
                         (int)base1_len, base1, (int)(cmd_end - cmd_start), cmd_start);
            return lvl;
        }
        if (wlvl > redir && reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "%.*s: option outside the known-safe set",
                     (int)base1_len, base1);
        if (wlvl > redir) return has_sudo && wlvl < CMD_WRITE ? CMD_WRITE : wlvl;
        /* Nothing left after the wrapper's own options/arguments: fall
         * through unclassified, keeping today's level for the bare
         * wrapper (env/printenv via linux_read_cmds below, everything
         * else via the final CMD_UNKNOWN fallback). */
    }

    if (tok_in_list(base1, base1_len, linux_critical_cmds)) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "critical command: %.*s",
                     (int)base1_len, base1);
        return CMD_CRITICAL;
    }

    if (tok_has_prefix(base1, base1_len, linux_critical_prefixes)) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "critical prefix: %.*s",
                     (int)base1_len, base1);
        return CMD_CRITICAL;
    }

    /* PowerShell's iex / Invoke-Expression executes a string as code --
     * CRITICAL as the command itself, not only as a pipe target. */
    if (tok_is_iex_or_invoke_expression(base1, base1_len)) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size,
                     "iex/Invoke-Expression: executes a string as code");
        return CMD_CRITICAL;
    }

    if (tok_eq(base1, base1_len, "kill")) {
        const char *scan = p;
        const char *ts;
        size_t tl;
        while (next_token(&scan, &ts, &tl)) {
            if (tok_in_list(ts, tl, kill_critical_flags)) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "kill with signal 9");
                return CMD_CRITICAL;
            }
        }
        CmdSafetyLevel level = CMD_WRITE;
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "kill (non-critical signal)");
        return level > redir ? level : redir;
    }

    if (is_db_cli(base1, base1_len)) {
        const char *db_why = "";
        CmdSafetyLevel db_level = scan_db_cli_args(base1, base1_len, p, seg_end, &db_why);
        if (has_sudo && db_level < CMD_WRITE) {
            db_level = CMD_WRITE;
            if (!db_why[0]) db_why = "sudo escalation";
        }
        if (db_level > redir) redir = db_level;
        if (reason_buf && reason_buf_size > 0 && db_level > CMD_READ)
            snprintf(reason_buf, reason_buf_size, "%s via %.*s", db_why,
                     (int)base1_len, base1);
        return redir;
    }

    /* Package-manager dry runs report and change nothing (spec 3.3). Checked
     * before the subcommand rules so that "apt-get purge --dry-run" is SAFE
     * rather than CRITICAL. "-s" is apt's short simulate flag only. */
    if (tok_in_list(base1, base1_len, pkg_mgr_cmds)) {
        const char *scan = p;
        const char *ts;
        size_t tl;
        int apt_family = tok_eq(base1, base1_len, "apt")
                      || tok_eq(base1, base1_len, "apt-get")
                      || tok_eq(base1, base1_len, "aptitude");
        while (next_token(&scan, &ts, &tl)) {
            if (tok_in_list(ts, tl, pkg_mgr_dry_run_flags)
                || (apt_family && tok_eq(ts, tl, "-s"))) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size,
                             "%.*s dry run: reports without changing anything",
                             (int)base1_len, base1);
                return redir;
            }
        }
    }

    /* terraform plan: changes no infrastructure, but it runs provider and
     * data-source code, so it is UNKNOWN rather than READ. Checked ahead
     * of linux_subcmd_rules, whose "terraform plan" row says READ. */
    if (tok_eq(base1, base1_len, "terraform")) {
        const char *p2 = p;
        const char *sub_s; size_t sub_l;
        if (next_token(&p2, &sub_s, &sub_l) && tok_eq(sub_s, sub_l, "plan")) {
            CmdSafetyLevel level = CMD_UNKNOWN;
            if (has_sudo && level < CMD_WRITE) level = CMD_WRITE;
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "terraform plan: can run arbitrary provider code");
            return level > redir ? level : redir;
        }
    }

    /* curl: every flag against an explicit allow-list. Evaluated before
     * linux_subcmd_rules below, whose "curl"+"-o"/"-O" rows do not know the
     * "-o /dev/null" / "-o -" exception. That exception holds only while
     * nothing else on the line writes output (a second -o, -O, -D to a
     * file, -w with %output{} or an @file format), uploads (-T, data or a
     * form), reads a
     * config (-K) or starts a second transfer (--next). -H/-b values that
     * name a local file ("@F", or a -b value without "=") are WRITE. */
    if (tok_eq(base1, base1_len, "curl")) {
        static const char *const safe_noval[] = {
            "--fail", "--fail-with-body", "--compressed", "--get", "--http1.0",
            "--http1.1", "--http2", "--http3", "--location", "--location-trusted",
            "--progress-bar", "--no-progress-meter", "--help", "--version",
            "--silent", "--show-error", "--insecure", "--head", "--include",
            "--verbose", "--ipv4", "--ipv6", "--retry-connrefused",
            "--retry-all-errors", "--globoff", "--no-buffer", "--disable",
            "--no-keepalive", "--tcp-nodelay", "--tlsv1.2", "--tlsv1.3",
            "--fail-early", "--path-as-is", "--show-headers", NULL
        };
        static const char *const safe_val[] = {
            "--user-agent", "--referer", "--max-time", "--connect-timeout",
            "--proxy", "--user", "--noproxy", "--resolve", "--cacert", "--capath",
            "--cert", "--key", "--max-redirs", "--range", "--continue-at", "--url",
            "--retry", "--retry-delay", "--retry-max-time", "--limit-rate",
            "--interface", "--connect-to", "--proxy-user", NULL
        };
        static const char *const write_prefix[] = {
            "--data", "--form", "--trace", NULL
        };
        static const char *const write_exact[] = {
            "--output-dir", "--create-dirs", "--upload-file", "--json",
            "--cookie-jar", "--libcurl", "--stderr", "--etag-save", "--hsts",
            "--alt-svc", "--remote-name", "--remote-name-all",
            "--remote-header-name", NULL
        };
        const char *scan = p;
        const char *ts;
        size_t tl;
        CmdSafetyLevel level = CMD_READ;
        int outputs = 0, null_outputs = 0, other_io = 0;
        char val[512];
        while (next_token(&scan, &ts, &tl)) {
            if (tok_is_obscured_flag(ts, tl)) {
                if (level < CMD_UNKNOWN) level = CMD_UNKNOWN;
                continue;
            }
            if (tok_has_active_expansion(ts, tl)) {
                if (level < CMD_UNKNOWN) level = CMD_UNKNOWN;
            }
            if (tl < 2 || ts[0] != '-') continue;      /* URL or other operand */
            if (ts[1] == '-') {
                size_t nlen = 0;
                while (nlen < tl && ts[nlen] != '=') nlen++;
                int has_eq = nlen < tl;
                char name[64];
                if (nlen >= sizeof name) { if (level < CMD_UNKNOWN) level = CMD_UNKNOWN; continue; }
                memcpy(name, ts, nlen);
                name[nlen] = '\0';
                int wants = tok_in_list(name, nlen, safe_val) ||
                            tok_eq(name, nlen, "--output") || tok_eq(name, nlen, "--dump-header") ||
                            tok_eq(name, nlen, "--request") || tok_eq(name, nlen, "--config") ||
                            tok_eq(name, nlen, "--header") || tok_eq(name, nlen, "--cookie") ||
                            tok_eq(name, nlen, "--write-out");
                val[0] = '\0';
                if (wants) {
                    const char *v; size_t vl;
                    if (has_eq) tok_unquote(ts + nlen + 1, tl - nlen - 1, val, sizeof val);
                    else if (next_token(&scan, &v, &vl)) tok_unquote(v, vl, val, sizeof val);
                }
                size_t vlen = strlen(val);
                if (tok_in_list(name, nlen, safe_noval) && !has_eq) continue;
                if (tok_in_list(name, nlen, safe_val)) continue;
                if (tok_in_list(name, nlen, write_exact) || tok_has_prefix(name, nlen, write_prefix)) {
                    level = CMD_WRITE;
                    other_io = 1;
                } else if (tok_eq(name, nlen, "--output")) {
                    outputs++;
                    if (curl_value_is_devnull_or_dash(val, vlen)) null_outputs++;
                    else level = CMD_WRITE;
                } else if (tok_eq(name, nlen, "--dump-header")) {
                    if (!curl_value_is_devnull_or_dash(val, vlen)) { level = CMD_WRITE; other_io = 1; }
                } else if (tok_eq(name, nlen, "--request")) {
                    if (!curl_method_is_safe(val, vlen)) level = CMD_WRITE;
                } else if (tok_eq(name, nlen, "--header")) {
                    if (val[0] == '@') level = CMD_WRITE;
                } else if (tok_eq(name, nlen, "--cookie")) {
                    if (val[0] == '@' || !strchr(val, '=')) level = CMD_WRITE;
                } else if (tok_eq(name, nlen, "--write-out")) {
                    if (strstr(val, "%output{")) { level = CMD_WRITE; other_io = 1; }
                    else if (val[0] == '@') {
                        other_io = 1;
                        if (level < CMD_UNKNOWN) level = CMD_UNKNOWN;
                    }
                } else {
                    /* --config, --next and everything not listed */
                    if (tok_eq(name, nlen, "--config") || tok_eq(name, nlen, "--next"))
                        other_io = 1;
                    if (level < CMD_UNKNOWN) level = CMD_UNKNOWN;
                }
                continue;
            }
            for (size_t i = 1; i < tl; i++) {
                char c = ts[i];
                if (strchr("sSLIivkf46G#hVqgN", c)) continue;
                if (c == 'O' || c == 'J') {
                    level = CMD_WRITE;
                    other_io = 1;
                    continue;
                }
                if (!strchr("oTdFcDXHbwAemxuErCUK", c)) {
                    if (c == ':') other_io = 1;                 /* -: is --next */
                    if (level < CMD_UNKNOWN) level = CMD_UNKNOWN;
                    break;
                }
                /* A value-taking letter: the rest of the word, or the next
                 * word. */
                val[0] = '\0';
                if (i + 1 < tl) {
                    tok_unquote(ts + i + 1, tl - i - 1, val, sizeof val);
                } else {
                    const char *v; size_t vl;
                    if (next_token(&scan, &v, &vl)) tok_unquote(v, vl, val, sizeof val);
                }
                size_t vlen = strlen(val);
                switch (c) {
                case 'o':
                    outputs++;
                    if (curl_value_is_devnull_or_dash(val, vlen)) null_outputs++;
                    else level = CMD_WRITE;
                    break;
                case 'T': case 'd': case 'F': case 'c':
                    level = CMD_WRITE;
                    other_io = 1;
                    break;
                case 'D':
                    if (!curl_value_is_devnull_or_dash(val, vlen)) { level = CMD_WRITE; other_io = 1; }
                    break;
                case 'X':
                    if (!curl_method_is_safe(val, vlen)) level = CMD_WRITE;
                    break;
                case 'H':
                    if (val[0] == '@') level = CMD_WRITE;
                    break;
                case 'b':
                    if (val[0] == '@' || !strchr(val, '=')) level = CMD_WRITE;
                    break;
                case 'w':
                    if (strstr(val, "%output{")) { level = CMD_WRITE; other_io = 1; }
                    else if (val[0] == '@') {
                        other_io = 1;
                        if (level < CMD_UNKNOWN) level = CMD_UNKNOWN;
                    }
                    break;
                case 'K':
                    other_io = 1;
                    if (level < CMD_UNKNOWN) level = CMD_UNKNOWN;
                    break;
                default:        /* A e m x u E r C U: values that stay local */
                    break;
                }
                break;
            }
        }
        if (null_outputs && (outputs > 1 || other_io) && level < CMD_WRITE)
            level = CMD_WRITE;
        if (has_sudo && level < CMD_WRITE) level = CMD_WRITE;
        if (reason_buf && reason_buf_size > 0 && level > CMD_READ)
            snprintf(reason_buf, reason_buf_size, "curl: flag outside the known-safe set");
        return level > redir ? level : redir;
    }

    /* git: global options against an allow-list (-c, --git-dir,
     * --work-tree, --exec-path and anything unlisted can point git at
     * another program, config or tree: UNKNOWN), then the subcommand. Only
     * log/show/diff/whatchanged, status, branch (listing), rev-parse,
     * ls-files, blame and a bare or -v "remote" can be READ, each with its
     * own flag allow-list; every other subcommand is WRITE. */
    if (tok_eq(base1, base1_len, "git")) {
        static const char *const git_safe_globals[] = {
            "--no-pager", "-P", "-p", "--paginate", "--no-optional-locks",
            "--literal-pathspecs", "--glob-pathspecs", "--noglob-pathspecs",
            "--icase-pathspecs", "--no-replace-objects", "--no-lazy-fetch",
            "--no-advice", "--version", "--help", NULL
        };
        static const char *const git_valued_globals[] = {
            "-c", "--git-dir", "--work-tree", "--namespace", "--config-env",
            "--super-prefix", NULL
        };
        const char *scan = p;
        const char *ts;
        size_t tl;
        const char *sub_s = NULL;
        size_t sub_l = 0;
        CmdSafetyLevel level = CMD_READ;
        while (next_token(&scan, &ts, &tl)) {
            if (tok_is_obscured_flag(ts, tl)) {
                if (level < CMD_UNKNOWN) level = CMD_UNKNOWN;
                continue;
            }
            if (ts[0] != '-') { sub_s = ts; sub_l = tl; break; }
            if (tok_eq(ts, tl, "-C")) {
                const char *v; size_t vl;
                (void)next_token(&scan, &v, &vl);
                continue;
            }
            if (tok_in_list(ts, tl, git_safe_globals)) continue;
            if (level < CMD_UNKNOWN) level = CMD_UNKNOWN;
            if (tok_in_list(ts, tl, git_valued_globals)) {
                const char *v; size_t vl;
                (void)next_token(&scan, &v, &vl);
            }
        }
        if (sub_s) {
            CmdSafetyLevel sl = CMD_READ;
            const FlagSpec *spec = NULL;
            if (tok_eq(sub_s, sub_l, "log") || tok_eq(sub_s, sub_l, "show") ||
                tok_eq(sub_s, sub_l, "diff") || tok_eq(sub_s, sub_l, "whatchanged"))
                spec = &git_log_spec;
            else if (tok_eq(sub_s, sub_l, "status"))
                spec = &git_status_spec;
            else if (tok_eq(sub_s, sub_l, "rev-parse"))
                spec = &git_rev_parse_spec;
            else if (tok_eq(sub_s, sub_l, "ls-files"))
                spec = &git_ls_files_spec;
            else if (tok_eq(sub_s, sub_l, "blame"))
                spec = &git_blame_spec;

            if (spec) {
                sl = flag_scan(spec, scan, NULL);
            } else if (tok_eq(sub_s, sub_l, "branch")) {
                /* Listing only while every operand is a pattern of a list
                 * mode; an operand anywhere else names a branch to create. */
                static const char *const list_mode_flags[] = {
                    "--list", "--contains", "--no-contains", "--merged",
                    "--no-merged", "--points-at", NULL
                };
                int list_mode = 0, operands = 0, only = 0;
                const char *s2 = scan;
                while (next_token(&s2, &ts, &tl)) {
                    size_t nlen = 0;
                    while (nlen < tl && ts[nlen] != '=') nlen++;
                    if (!only && (tok_eq(ts, tl, "-l") || tok_in_list(ts, nlen, list_mode_flags)))
                        list_mode = 1;
                    if (flag_word(&git_branch_spec, ts, tl, &s2, &sl, &only)) operands++;
                }
                if (operands && !list_mode && sl < CMD_WRITE) sl = CMD_WRITE;
            } else if (tok_eq(sub_s, sub_l, "remote")) {
                const char *s2 = scan;
                while (next_token(&s2, &ts, &tl)) {
                    if (tok_eq(ts, tl, "-v") || tok_eq(ts, tl, "--verbose")) continue;
                    sl = CMD_WRITE;
                    break;
                }
            } else {
                sl = CMD_WRITE;
            }
            if (sl > level) level = sl;
        }
        if (has_sudo && level < CMD_WRITE) level = CMD_WRITE;
        if (reason_buf && reason_buf_size > 0 && level > CMD_READ) {
            if (sub_s)
                snprintf(reason_buf, reason_buf_size,
                         level == CMD_WRITE ? "git %.*s: changes the repository or writes a file"
                                            : "git %.*s: option outside the known-safe set",
                         (int)sub_l, sub_s);
            else
                snprintf(reason_buf, reason_buf_size, "git: option outside the known-safe set");
        }
        return level > redir ? level : redir;
    }

    /* ip: READ only when the verb after the object is absent or exactly
     * show/list/lst/get/help. Any other verb -- including an abbreviation,
     * which ip accepts ("ip a d" is "ip addr delete") -- is WRITE; one that
     * abbreviates flush or delete, and "link set", are CRITICAL. Global
     * options are matched by prefix in iproute2's own order, value-taking
     * ones consume their value, -batch/-force and unknown ones are
     * UNKNOWN. */
    if (tok_eq(base1, base1_len, "ip")) {
        static const struct {
            const char *name;
            unsigned char exact, takes, unknown;
        } ip_globals[] = {
            { "-loops", 0, 1, 0 }, { "-family", 0, 1, 0 }, { "-4", 1, 0, 0 },
            { "-6", 1, 0, 0 }, { "-0", 1, 0, 0 }, { "-M", 1, 0, 0 }, { "-B", 1, 0, 0 },
            { "-human", 0, 0, 0 }, { "-human-readable", 0, 0, 0 }, { "-iec", 0, 0, 0 },
            { "-stats", 0, 0, 0 }, { "-statistics", 0, 0, 0 }, { "-details", 0, 0, 0 },
            { "-resolve", 0, 0, 0 }, { "-oneline", 0, 0, 0 }, { "-timestamp", 0, 0, 0 },
            { "-tshort", 0, 0, 0 }, { "-Version", 0, 0, 0 }, { "-force", 0, 0, 1 },
            { "-batch", 0, 1, 1 }, { "-brief", 0, 0, 0 }, { "-json", 0, 0, 0 },
            { "-pretty", 0, 0, 0 }, { "-rcvbuf", 0, 1, 0 }, { "-color", 0, 0, 0 },
            { "-help", 0, 0, 0 }, { "-netns", 0, 1, 0 }, { "-Numeric", 0, 0, 0 },
            { "-all", 0, 0, 0 }, { "-echo", 1, 0, 0 },
            { NULL, 0, 0, 0 }
        };
        const char *scan = p;
        const char *ts;
        size_t tl;
        CmdSafetyLevel level = CMD_READ;
        int all_ns = 0;
        const char *obj_s = NULL, *verb_s = NULL;
        size_t obj_l = 0, verb_l = 0;
        while (next_token(&scan, &ts, &tl)) {
            if (tok_is_obscured_flag(ts, tl)) {
                if (level < CMD_UNKNOWN) level = CMD_UNKNOWN;
                continue;
            }
            if (ts[0] != '-') { obj_s = ts; obj_l = tl; break; }
            if (tok_eq(ts, tl, "--")) {
                if (next_token(&scan, &ts, &tl)) { obj_s = ts; obj_l = tl; }
                break;
            }
            const char *o = ts;
            size_t ol = tl;
            if (ol > 2 && o[1] == '-') { o++; ol--; }        /* "--json" */
            size_t nl = 0;
            while (nl < ol && o[nl] != '=') nl++;              /* "-color=always" */
            int found = -1;
            for (int i = 0; ip_globals[i].name; i++) {
                size_t gl = strlen(ip_globals[i].name);
                if (ip_globals[i].exact ? (nl == gl && memcmp(o, ip_globals[i].name, gl) == 0)
                                        : (nl <= gl && memcmp(o, ip_globals[i].name, nl) == 0)) {
                    found = i;
                    break;
                }
            }
            if (found < 0 || (nl < ol && strcmp(ip_globals[found].name, "-color") != 0)) {
                if (level < CMD_UNKNOWN) level = CMD_UNKNOWN;
                continue;
            }
            if (ip_globals[found].unknown && level < CMD_UNKNOWN) level = CMD_UNKNOWN;
            if (strcmp(ip_globals[found].name, "-all") == 0) all_ns = 1;
            if (ip_globals[found].takes) {
                const char *v; size_t vl;
                (void)next_token(&scan, &v, &vl);
            }
        }
        if (obj_s && next_token(&scan, &ts, &tl)) { verb_s = ts; verb_l = tl; }
        /* Objects with a second level ("ip xfrm state list", "ip mptcp
         * endpoint show"): the verb follows the sub-object. */
        if (verb_s && (tok_eq(obj_s, obj_l, "xfrm") || tok_eq(obj_s, obj_l, "mptcp") ||
                       tok_eq(obj_s, obj_l, "ioam") || tok_eq(obj_s, obj_l, "sr"))) {
            verb_s = NULL;
            verb_l = 0;
            if (next_token(&scan, &ts, &tl)) { verb_s = ts; verb_l = tl; }
        }

        /* "ip netns exec" / "ip vrf exec", by any unambiguous prefix ip
         * itself would accept ("ip netn e", "ip n e", "ip vrf e"): the
         * object matches when the token is a prefix of the full name and
         * the verb matches when it is a prefix of "exec". */
        if (obj_s && verb_s &&
            ((obj_l >= 1 && obj_l <= 5 && memcmp(obj_s, "netns", obj_l) == 0) ||
             (obj_l >= 1 && obj_l <= 3 && memcmp(obj_s, "vrf", obj_l) == 0)) &&
            verb_l >= 1 && verb_l <= 4 && memcmp(verb_s, "exec", verb_l) == 0) {
            int is_netns = (obj_l <= 5 && memcmp(obj_s, "netns", obj_l) == 0);
            /* ip [-all] netns exec [NAME] CMD... / ip vrf exec NAME CMD...
             * -- classify what runs inside the namespace/VRF recursively,
             * and never counted for less than WRITE regardless of what
             * that turns out to be: this always changes what's reachable
             * from this shell, even when the inner command only reads. */
            const char *name_s; size_t name_l;
            if ((is_netns && all_ns) || next_token(&scan, &name_s, &name_l)) {
                const char *cmd_start = NULL, *cmd_end = NULL;
                while (next_token(&scan, &ts, &tl)) {
                    if (!cmd_start) cmd_start = ts;
                    cmd_end = ts + tl;
                }
                CmdSafetyLevel sub = CMD_WRITE;
                if (cmd_start && cmd_end > cmd_start) {
                    CmdSafetyLevel inner = classify_linux_segment(cmd_start,
                                             (size_t)(cmd_end - cmd_start), NULL, 0);
                    if (inner > sub) sub = inner;
                }
                if (sub > level) level = sub;
                if (has_sudo && level < CMD_WRITE) level = CMD_WRITE;
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size,
                             is_netns ? "ip netns exec: runs a command in another namespace"
                                      : "ip vrf exec: runs a command in another VRF");
                return level > redir ? level : redir;
            }
        }

        /* An object ip does not know ("/ip firewall ..." is RouterOS, not
         * iproute2) makes ip exit with an error: UNKNOWN, not a verb rule. */
        if (obj_s) {
            static const char *const ip_objects[] = {
                "address", "addrlabel", "maddress", "route", "rule", "neighbor",
                "neighbour", "ntable", "ntbl", "link", "l2tp", "fou", "ila",
                "macsec", "tunnel", "tunl", "tuntap", "tap", "token", "tcpmetrics",
                "tcp_metrics", "monitor", "xfrm", "mroute", "mrule", "netns",
                "netconf", "vrf", "sr", "nexthop", "mptcp", "ioam", "stats",
                "help", NULL
            };
            int known = 0;
            for (int i = 0; ip_objects[i]; i++)
                if (obj_l <= strlen(ip_objects[i]) &&
                    memcmp(obj_s, ip_objects[i], obj_l) == 0) { known = 1; break; }
            if (!known) {
                if (level < CMD_UNKNOWN) level = CMD_UNKNOWN;
                verb_s = NULL;
            }
        }

        if (verb_s && !(tok_eq(verb_s, verb_l, "show") || tok_eq(verb_s, verb_l, "list") ||
                        tok_eq(verb_s, verb_l, "lst") || tok_eq(verb_s, verb_l, "get") ||
                        tok_eq(verb_s, verb_l, "help"))) {
            CmdSafetyLevel vl = CMD_WRITE;
            if ((verb_l <= 5 && memcmp(verb_s, "flush", verb_l) == 0) ||
                (verb_l <= 6 && memcmp(verb_s, "delete", verb_l) == 0) ||
                (obj_l <= 4 && memcmp(obj_s, "link", obj_l) == 0 &&
                 verb_l <= 3 && memcmp(verb_s, "set", verb_l) == 0))
                vl = CMD_CRITICAL;
            if (vl > level) level = vl;
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "ip %.*s %.*s: changes network state",
                         (int)obj_l, obj_s, (int)verb_l, verb_s);
        }
        if (has_sudo && level < CMD_WRITE) level = CMD_WRITE;
        if (level == CMD_UNKNOWN && reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "ip: option outside the known-safe set");
        if (level == CMD_CRITICAL) return level;
        return level > redir ? level : redir;
    }

    /* route: READ with the display options only. An operand is a change
     * (add, ...); del/delete/flush drop routes and are CRITICAL. */
    if (tok_eq(base1, base1_len, "route")) {
        const char *scan = p;
        const char *ts;
        size_t tl;
        CmdSafetyLevel level = CMD_READ;
        int only = 0;
        while (next_token(&scan, &ts, &tl)) {
            if (!flag_word(&route_spec, ts, tl, &scan, &level, &only)) continue;
            if (tok_eq(ts, tl, "del") || tok_eq(ts, tl, "delete") || tok_eq(ts, tl, "flush"))
                level = CMD_CRITICAL;
            else if (level < CMD_WRITE)
                level = CMD_WRITE;
            break;
        }
        if (has_sudo && level < CMD_WRITE) level = CMD_WRITE;
        if (reason_buf && reason_buf_size > 0 && level > CMD_READ)
            snprintf(reason_buf, reason_buf_size, "route: changes the routing table");
        if (level == CMD_CRITICAL) return level;
        return level > redir ? level : redir;
    }

    /* Three-token rules */
    {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len)) {
            const char *p3 = p2;
            if (next_token(&p3, &tok3_start, &tok3_len)) {
                for (int i = 0; linux_3token_rules[i].cmd; i++) {
                    const ThreeTokenRule *r = &linux_3token_rules[i];
                    if (tok_eq(base1, base1_len, r->cmd) &&
                        tok_eq(tok2_start, tok2_len, r->sub1) &&
                        tok_eq(tok3_start, tok3_len, r->sub2)) {
                        CmdSafetyLevel level = r->level;
                        if (has_sudo && level < CMD_CRITICAL) level = CMD_WRITE;
                        if (reason_buf && reason_buf_size > 0)
                            snprintf(reason_buf, reason_buf_size, "%s %s %s",
                                     r->cmd, r->sub1, r->sub2);
                        return level > redir ? level : redir;
                    }
                }
            }
        }
    }

    /* Two-token subcommand rules */
    {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len)) {
            for (int i = 0; linux_subcmd_rules[i].cmd; i++) {
                const SubcmdRule *r = &linux_subcmd_rules[i];
                if (tok_eq(base1, base1_len, r->cmd) &&
                    tok_eq(tok2_start, tok2_len, r->subcmd)) {
                    CmdSafetyLevel level = r->level;
                    if (has_sudo && level < CMD_CRITICAL) level = CMD_WRITE;
                    if (reason_buf && reason_buf_size > 0)
                        snprintf(reason_buf, reason_buf_size, "%s %s",
                                 r->cmd, r->subcmd);
                    return level > redir ? level : redir;
                }
            }
        }
    }

    /* rpm -q* / pacman -Q*: any query subcommand is read-only (spec 3.3
     * writes these as "-q*" / "-Q*" -- the exact -qa/-qi/-ql and
     * -Q/-Qs/-Qi rows above in linux_subcmd_rules only cover the common
     * forms; this prefix check catches the rest, e.g. "-qf", "-Qo"). Must
     * run before the linux_write_cmds check below, since both "rpm" and
     * "pacman" are flat WRITE by default. */
    if (tok_eq(base1, base1_len, "rpm")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_prefix(tok2_start, tok2_len, "-q")) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "rpm -q*: query, read-only");
            return redir;
        }
    }
    if (tok_eq(base1, base1_len, "pacman")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_prefix(tok2_start, tok2_len, "-Q")) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "pacman -Q*: query, read-only");
            return redir;
        }
    }

    if (tok_in_list(base1, base1_len, linux_write_cmds)) {
        CmdSafetyLevel level = CMD_WRITE;
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "write command: %.*s",
                     (int)base1_len, base1);
        return level > redir ? level : redir;
    }

    if (tok_eq(base1, base1_len, "sed")) {
        /* Word by word with shell quoting, so a quoted script is one word:
         * -e/--expression values are scripts; otherwise the first operand
         * is the script and the rest are input files (never parsed as
         * script, so a file named "error.log" is not an e command). */
        const char *scan = p;
        char w[1024];
        int trunc = 0;
        const char *rs, *re;
        CmdSafetyLevel level = CMD_READ;
        int script_seen = 0, expect_script = 0, expect_value = 0, operands_only = 0;
        while (next_shell_word(&scan, seg_end, w, sizeof w, &trunc, &rs, &re)) {
            size_t wl = strlen(w);
            CmdSafetyLevel wlv = CMD_READ;
            if (trunc && level < CMD_UNKNOWN) level = CMD_UNKNOWN;
            if (!operands_only && tok_has_active_expansion(rs, (size_t)(re - rs))) {
                if (level < CMD_UNKNOWN) level = CMD_UNKNOWN;
            }
            if (expect_script) {
                wlv = sed_script_level(w);
                expect_script = 0;
            } else if (expect_value) {
                expect_value = 0;
            } else if (!operands_only && wl >= 2 && w[0] == '-' && w[1] == '-') {
                if (wl == 2) operands_only = 1;
                else if (tok_prefix(w, wl, "--expression=")) {
                    wlv = sed_script_level(w + 13);
                    script_seen = 1;
                } else if (tok_eq(w, wl, "--expression")) {
                    expect_script = 1;
                    script_seen = 1;
                } else if (tok_prefix(w, wl, "--in-place")) {
                    wlv = CMD_WRITE;
                } else if (tok_prefix(w, wl, "--file")) {
                    wlv = CMD_UNKNOWN;
                    script_seen = 1;
                    if (tok_eq(w, wl, "--file")) expect_value = 1;
                } else if (tok_eq(w, wl, "--line-length")) {
                    expect_value = 1;
                } else if (!tok_prefix(w, wl, "--line-length=") &&
                           !sed_is_safe_long_flag(w, wl)) {
                    wlv = CMD_UNKNOWN;
                }
            } else if (!operands_only && wl >= 2 && w[0] == '-') {
                for (size_t i = 1; i < wl; i++) {
                    char c = w[i];
                    if (c == 'i') { wlv = CMD_WRITE; break; } /* rest: suffix */
                    if (c == 'e') {
                        script_seen = 1;
                        if (w[i + 1]) wlv = sed_script_level(w + i + 1);
                        else expect_script = 1;
                        break;
                    }
                    if (c == 'f') {
                        wlv = CMD_UNKNOWN;
                        script_seen = 1;
                        if (!w[i + 1]) expect_value = 1;
                        break;
                    }
                    if (c == 'l') {
                        if (!w[i + 1]) expect_value = 1;
                        break;
                    }
                    if (c == 'n' || c == 'E' || c == 'r' || c == 's' ||
                        c == 'z' || c == 'u')
                        continue;
                    wlv = CMD_UNKNOWN;
                    break;
                }
            } else if (!script_seen) {
                wlv = sed_script_level(w);
                script_seen = 1;
            }
            if (wlv > level) level = wlv;
        }
        if (has_sudo && level < CMD_WRITE) level = CMD_WRITE;
        if (reason_buf && reason_buf_size > 0 && level > CMD_READ)
            snprintf(reason_buf, reason_buf_size,
                     level == CMD_WRITE ? "sed: in-place edit or w/W script command"
                                        : "sed: -f/unrecognised flag or an e script command");
        return level > redir ? level : redir;
    }

    if (tok_eq(base1, base1_len, "perl")) {
        /* Not a read command in any form -- at least UNKNOWN, WRITE if
         * "-i" (in-place edit, any spelling incl. combined "-pie", "-0pi")
         * appears anywhere in a short flag cluster. */
        CmdSafetyLevel level = CMD_UNKNOWN;
        const char *scan = p;
        const char *ts;
        size_t tl;
        while (next_token(&scan, &ts, &tl)) {
            if (tl > 1 && ts[0] == '-' && ts[1] != '-') {
                for (size_t i = 1; i < tl; i++) {
                    if (ts[i] == 'i') { level = CMD_WRITE; break; }
                }
            }
        }
        if (has_sudo && level < CMD_WRITE) level = CMD_WRITE;
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size,
                     level == CMD_WRITE ? "perl in-place edit" : "perl: not a read command");
        return level > redir ? level : redir;
    }

    if (tok_eq(base1, base1_len, "nft")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len)) {
            if (tok_eq(tok2_start, tok2_len, "flush")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "nft flush");
                return CMD_CRITICAL;
            }
        }
    }

    if (tok_eq(base1, base1_len, "ufw")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len)) {
            if (tok_eq(tok2_start, tok2_len, "reset")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "ufw reset");
                return CMD_CRITICAL;
            }
            if (tok_eq(tok2_start, tok2_len, "disable")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "ufw disable");
                return CMD_CRITICAL;
            }
            /* ufw status: a pure query, not a config change (F8, spec 3.3
             * / 17 corner case) -- narrow SAFE override, doesn't touch any
             * other ufw form */
            if (tok_eq(tok2_start, tok2_len, "status"))
                return CMD_READ;
        }
        return CMD_WRITE;
    }

    if (tok_eq(base1, base1_len, "zpool") || tok_eq(base1, base1_len, "zfs")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len)) {
            if (tok_eq(tok2_start, tok2_len, "destroy") ||
                (tok_eq(base1, base1_len, "zfs") && tok_eq(tok2_start, tok2_len, "rollback"))) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "%.*s %.*s",
                             (int)base1_len, base1, (int)tok2_len, tok2_start);
                return CMD_CRITICAL;
            }
        }
    }

    /* service / init-system stop forms with a middle wildcard target
     * ("service <x> stop", "rc-service <x> stop", "/etc/init.d/<x> stop") --
     * these don't fit the cmd+subcmd table shape because the target name
     * sits between the command and the verb (spec 3.1 F6). */
    if (tok_eq(base1, base1_len, "service") || tok_eq(base1, base1_len, "rc-service")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len)) {
            const char *p3 = p2;
            if (next_token(&p3, &tok3_start, &tok3_len) &&
                tok_eq(tok3_start, tok3_len, "stop")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "%.*s stop: stops a running service",
                             (int)base1_len, base1);
                return CMD_CRITICAL;
            }
        }
        CmdSafetyLevel level = CMD_WRITE;
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "%.*s command", (int)base1_len, base1);
        return level > redir ? level : redir;
    }
    if (tok_prefix(tok1_start, tok1_len, "/etc/init.d/")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_eq(tok2_start, tok2_len, "stop")) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "init.d stop: stops a running service");
            return CMD_CRITICAL;
        }
        CmdSafetyLevel level = CMD_WRITE;
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "init.d service command");
        return level > redir ? level : redir;
    }

    /* ifconfig <if> down: verb is the last token, target is the middle one */
    if (tok_eq(base1, base1_len, "ifconfig")) {
        const char *scan = p;
        const char *ts;
        size_t tl;
        while (next_token(&scan, &ts, &tl)) {
            if (tok_eq(ts, tl, "down")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "ifconfig down: drops the interface");
                return CMD_CRITICAL;
            }
        }
        return redir;
    }

    /* find: -delete, -exec/-execdir/-ok/-okdir, -fprint, -fprint0,
     * -fprintf, -fls, and any
     * primary outside the known-safe set. Read word by word with shell
     * quoting so an -exec's "\;" or ';' terminator ends only that -exec
     * and the scan carries on to the primaries after it (F9). */
    if (tok_eq(base1, base1_len, "find")) {
        const char *scan = p;
        char w[512];
        int trunc = 0;
        const char *rs, *re;
        CmdSafetyLevel level = CMD_READ;
        while (next_shell_word(&scan, seg_end, w, sizeof w, &trunc, &rs, &re)) {
            size_t wl = strlen(w);
            if (tok_has_active_expansion(rs, (size_t)(re - rs))) {
                if (level < CMD_UNKNOWN) level = CMD_UNKNOWN;
            }
            if (wl == 0 || w[0] != '-') continue; /* path, operand, ( ) ! */

            if (tok_eq(w, wl, "-delete")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "find -delete: removes matched files");
                return CMD_CRITICAL;
            }

            if (tok_eq(w, wl, "-exec") || tok_eq(w, wl, "-execdir")
                || tok_eq(w, wl, "-ok") || tok_eq(w, wl, "-okdir")) {
                const char *cmd_start = NULL, *cmd_end = NULL;
                char first[512];
                char cw[512];
                const char *crs, *cre;
                int ctrunc = 0;
                first[0] = '\0';
                while (next_shell_word(&scan, seg_end, cw, sizeof cw, &ctrunc, &crs, &cre)) {
                    if (strcmp(cw, ";") == 0 || strcmp(cw, "+") == 0) break;
                    if (!cmd_start) {
                        cmd_start = crs;
                        snprintf(first, sizeof first, "%s", cw);
                    }
                    cmd_end = cre;
                }
                if (!cmd_start || !cmd_end) {
                    if (level < CMD_UNKNOWN) level = CMD_UNKNOWN;
                    continue;
                }
                {
                    const char *ebase;
                    size_t ebase_len;
                    ebase = strip_path(first, strlen(first), &ebase_len);
                    if (tok_eq(ebase, ebase_len, "rm") || tok_eq(ebase, ebase_len, "shred")
                        || tok_eq(ebase, ebase_len, "unlink")) {
                        if (reason_buf && reason_buf_size > 0)
                            snprintf(reason_buf, reason_buf_size,
                                     "find %s: removes matched files", w);
                        return CMD_CRITICAL;
                    }
                }
                {
                    CmdSafetyLevel sub = classify_linux_segment(cmd_start,
                                             (size_t)(cmd_end - cmd_start), NULL, 0);
                    if (sub < CMD_UNKNOWN) sub = CMD_UNKNOWN;
                    if (sub > level) level = sub;
                }
                continue;
            }

            if (tok_eq(w, wl, "-fprint") || tok_eq(w, wl, "-fprint0") ||
                tok_eq(w, wl, "-fls") || tok_eq(w, wl, "-fprintf")) {
                if (level < CMD_WRITE) level = CMD_WRITE;
                continue;
            }

            {
                int takes_value = 0;
                if (find_primary_is_allowed(w, wl, &takes_value)) {
                    if (takes_value) {
                        char v[512];
                        const char *vs, *ve;
                        int vtrunc = 0;
                        (void)next_shell_word(&scan, seg_end, v, sizeof v, &vtrunc, &vs, &ve);
                    }
                    continue;
                }
            }
            if (level < CMD_UNKNOWN) level = CMD_UNKNOWN;
        }
        if (has_sudo && level < CMD_WRITE) level = CMD_WRITE;
        if (reason_buf && reason_buf_size > 0 && level > CMD_READ)
            snprintf(reason_buf, reason_buf_size,
                     "find: primary outside the known-safe set, or -exec/-fprint*");
        return level > redir ? level : redir;
    }

    /* sort: -o/--output (and any abbreviation of it) writes a file;
     * --compress-program and every other unlisted flag are UNKNOWN. */
    if (tok_eq(base1, base1_len, "sort")) {
        CmdSafetyLevel level = flag_scan(&sort_spec, p, NULL);
        if (has_sudo && level < CMD_WRITE) level = CMD_WRITE;
        if (reason_buf && reason_buf_size > 0 && level > CMD_READ)
            snprintf(reason_buf, reason_buf_size,
                     level == CMD_WRITE ? "sort -o/--output: writes to a file"
                                        : "sort: flag outside the known-safe set");
        return level > redir ? level : redir;
    }

    /* uniq: a second operand is the output file. */
    if (tok_eq(base1, base1_len, "uniq")) {
        int operands = 0;
        CmdSafetyLevel level = flag_scan(&uniq_spec, p, &operands);
        if (operands >= 2) level = CMD_WRITE;
        if (has_sudo && level < CMD_WRITE) level = CMD_WRITE;
        if (reason_buf && reason_buf_size > 0 && level > CMD_READ)
            snprintf(reason_buf, reason_buf_size,
                     level == CMD_WRITE ? "uniq: a second file argument is the output file"
                                        : "uniq: flag outside the known-safe set");
        return level > redir ? level : redir;
    }

    /* history: bare or "history N" lists. -p only expands (UNKNOWN); every
     * other option (-c -w -d -a -r -n -s, however combined) changes the
     * history list or file. */
    if (tok_eq(base1, base1_len, "history")) {
        const char *scan = p;
        const char *ts;
        size_t tl;
        CmdSafetyLevel level = CMD_READ;
        while (next_token(&scan, &ts, &tl)) {
            if (tok_is_obscured_flag(ts, tl)) {
                if (level < CMD_UNKNOWN) level = CMD_UNKNOWN;
            } else if (tok_eq(ts, tl, "-p")) {
                if (level < CMD_UNKNOWN) level = CMD_UNKNOWN;
            } else if (ts[0] == '-') {
                level = CMD_WRITE;
            } else {
                size_t k = 0;
                while (k < tl && isdigit((unsigned char)ts[k])) k++;
                if (k != tl && level < CMD_UNKNOWN) level = CMD_UNKNOWN;
            }
        }
        if (has_sudo && level < CMD_WRITE) level = CMD_WRITE;
        if (reason_buf && reason_buf_size > 0 && level > CMD_READ)
            snprintf(reason_buf, reason_buf_size, "history: modifies the history list or file");
        return level > redir ? level : redir;
    }

    /* Review row f: less (and man, whose pager is less) can spawn a shell
     * from inside the pager ("!cmd" typed in it), so READ is not a promise
     * that the process stays read-only. Left READ on purpose; the rules here
     * only check what the command line itself asks for (spec decision 11
     * records the row). */
    /* less: flags from less_spec (-o/-O/--log-file write a log file); a
     * "+cmd" operand is a command run on start, READ only for a line
     * number, G, g, F, or a /pattern or ?pattern search -- anything else
     * ("+!cmd" runs a shell, "+|" pipes, "+v" starts an editor, "+s" saves)
     * is UNKNOWN. */
    if (tok_eq(base1, base1_len, "less")) {
        const char *scan = p;
        const char *ts;
        size_t tl;
        CmdSafetyLevel level = CMD_READ;
        int only = 0;
        while (next_token(&scan, &ts, &tl)) {
            if (!flag_word(&less_spec, ts, tl, &scan, &level, &only)) continue;
            char w[512];
            tok_unquote(ts, tl, w, sizeof w);
            if (w[0] != '+') continue;
            const char *c = w + 1;
            if (*c == '+') c++;
            int ok;
            if (*c == '/' || *c == '?') ok = 1;
            else {
                while (isdigit((unsigned char)*c)) c++;
                if (*c && strchr("gGpF%", *c)) c++;
                ok = (*c == '\0');
            }
            if (!ok && level < CMD_UNKNOWN) level = CMD_UNKNOWN;
        }
        if (has_sudo && level < CMD_WRITE) level = CMD_WRITE;
        if (reason_buf && reason_buf_size > 0 && level > CMD_READ)
            snprintf(reason_buf, reason_buf_size,
                     level == CMD_WRITE ? "less: log-file flag writes to a file"
                                        : "less: start-up command or flag outside the known-safe set");
        return level > redir ? level : redir;
    }

    /* date: "+FORMAT" and the display options are READ; any other operand
     * sets the clock (as does -s/--set, also caught above). */
    if (tok_eq(base1, base1_len, "date")) {
        const char *scan = p;
        const char *ts;
        size_t tl;
        CmdSafetyLevel level = CMD_READ;
        int only = 0;
        while (next_token(&scan, &ts, &tl)) {
            if (!flag_word(&date_spec, ts, tl, &scan, &level, &only)) continue;
            char w[8];
            tok_unquote(ts, tl, w, sizeof w);
            if (w[0] != '+') level = CMD_WRITE;
        }
        if (has_sudo && level < CMD_WRITE) level = CMD_WRITE;
        if (reason_buf && reason_buf_size > 0 && level > CMD_READ)
            snprintf(reason_buf, reason_buf_size, "date: sets the clock or uses an unlisted flag");
        return level > redir ? level : redir;
    }

    /* The other READ commands with a flag allow-list (read_cmd_specs). */
    for (int i = 0; read_cmd_specs[i].cmd; i++) {
        if (!tok_eq(base1, base1_len, read_cmd_specs[i].cmd)) continue;
        int operands = 0;
        CmdSafetyLevel level = flag_scan(read_cmd_specs[i].spec, p, &operands);
        if (read_cmd_specs[i].operands && operands > 0) level = CMD_WRITE;
        if (has_sudo && level < CMD_WRITE) level = CMD_WRITE;
        if (reason_buf && reason_buf_size > 0 && level > CMD_READ)
            snprintf(reason_buf, reason_buf_size,
                     level == CMD_WRITE ? "%s: flag or argument that writes or changes state"
                                        : "%s: flag outside the known-safe set",
                     read_cmd_specs[i].cmd);
        return level > redir ? level : redir;
    }

    /* mount: bare (queries current mounts) is SAFE, mount with arguments
     * changes system state (WRITE). */
    if (tok_eq(base1, base1_len, "mount")) {
        const char *p2 = p;
        if (!next_token(&p2, &tok2_start, &tok2_len))
            return redir;
        CmdSafetyLevel level = CMD_WRITE;
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "mount: mounts a filesystem");
        return level > redir ? level : redir;
    }

    /* timedatectl set-*: prefix match on the subcommand */
    if (tok_eq(base1, base1_len, "timedatectl")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_prefix(tok2_start, tok2_len, "set-")) {
            CmdSafetyLevel level = CMD_WRITE;
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "timedatectl set-*: changes system clock config");
            return level > redir ? level : redir;
        }
        return redir;
    }

    if (has_sudo) {
        CmdSafetyLevel level = CMD_WRITE;
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "sudo escalation of %.*s",
                     (int)base1_len, base1);
        return level > redir ? level : redir;
    }

    /* C2 fix (spec 3, coverage spec 3.3): no write/critical rule and no
     * sudo escalation claimed this command. This used to fall through to
     * SAFE here -- the audit C2 bug, where an unrecognised command
     * auto-approved at the lowest auto-approve level. It now reaches SAFE
     * only by matching the explicit allow-list above (the subcommand rules)
     * or linux_read_cmds below; anything else is honestly CMD_UNKNOWN,
     * combined with whatever scan_redirects already found -- a redirect
     * still raises UNKNOWN to WRITE ("frobnicate > /etc/passwd" is WRITE,
     * not UNKNOWN, because the redirect itself writes regardless of
     * whether "frobnicate" is recognised). */
    if (tok_in_list(base1, base1_len, linux_read_cmds))
        return redir;

    {
        CmdSafetyLevel level = CMD_UNKNOWN;
        if (reason_buf && reason_buf_size > 0) {
            if (base1_len == 0)
                snprintf(reason_buf, reason_buf_size,
                         "unrecognised command: the first word is empty after unquoting");
            else
                snprintf(reason_buf, reason_buf_size, "unrecognised command: %.*s",
                         (int)base1_len, base1);
        }
        return level > redir ? level : redir;
    }
}

/* ----- IOS command abbreviations -----
 * IOS accepts any unambiguous prefix of a keyword. These rules name the
 * shortest prefix a family of lookalikes cannot share: "conf" (not "con",
 * which is "connect") and "deb". tok_abbrev_ci() is true when the token is
 * a prefix of `word` at least `minlen` characters long. */

static int tok_abbrev_ci(const char *tok, size_t tlen, const char *word, size_t minlen)
{
    return tlen >= minlen && tlen <= strlen(word) && ci_memcmp(tok, word, tlen) == 0;
}

/* "configure terminal" by any abbreviation: a prefix of "configure" of 4+
 * characters, then a prefix of "terminal". `rest` points just past the first
 * token. Enters configuration mode, so it is a WRITE. */
static int is_conf_terminal(const char *tok1, size_t len1, const char *rest)
{
    const char *t2;
    size_t l2;
    return tok_abbrev_ci(tok1, len1, "configure", 4) &&
           next_token(&rest, &t2, &l2) && tok_abbrev_ci(t2, l2, "terminal", 1);
}

/* ----- Per-segment Cisco IOS classification ----- */

static CmdSafetyLevel classify_cisco_ios_segment(const char *seg, size_t seg_len,
                                                   char *reason_buf, size_t reason_buf_size)
{
    const char *p = seg;
    const char *tok1_start, *tok2_start, *tok3_start;
    size_t tok1_len, tok2_len, tok3_len;

    (void)seg_len;

    if (!next_token(&p, &tok1_start, &tok1_len))
        return CMD_READ;

    /* "do CMD" runs an exec-mode command from configuration mode: classify
     * CMD. A loop, not a recursion, so a long "do do do ..." line cannot
     * deepen the stack. A "do" with nothing after it falls through and is
     * honestly unrecognised. */
    while (tok_eq_ci(tok1_start, tok1_len, "do")) {
        const char *q = p;
        const char *nx;
        size_t nl;
        if (!next_token(&q, &nx, &nl)) break;
        tok1_start = nx;
        tok1_len = nl;
        p = q;
    }

    /* configure terminal, by any abbreviation: enters config mode. */
    if (is_conf_terminal(tok1_start, tok1_len, p)) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "configure terminal: enters config mode");
        return CMD_WRITE;
    }

    /* debug (3+ characters) can saturate the CPU and the console; undebug
     * is the remedy and only changes what is being traced. */
    if (tok_abbrev_ci(tok1_start, tok1_len, "debug", 3)) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "debug: can saturate the device CPU and console");
        return CMD_CRITICAL;
    }
    if (tok_abbrev_ci(tok1_start, tok1_len, "undebug", 3)) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "undebug: changes what is traced");
        return CMD_WRITE;
    }

    /* enable secret / enable password: sets the privileged-mode secret --
     * a config change, not the mode change a bare "enable" is. Checked
     * before the bare "enable" -> READ rule just below, which would
     * otherwise swallow it (tok1 alone is "enable" either way). */
    if (tok_eq_ci(tok1_start, tok1_len, "enable")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            (tok_eq_ci(tok2_start, tok2_len, "secret") ||
             tok_eq_ci(tok2_start, tok2_len, "password"))) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size,
                         "enable %.*s: sets the privileged-mode secret",
                         (int)tok2_len, tok2_start);
            return CMD_WRITE;
        }
    }

    /* --- Safe commands --- */
    if (tok_prefix_ci(tok1_start, tok1_len, "show"))
        return CMD_READ;
    if (tok_eq_ci(tok1_start, tok1_len, "ping") ||
        tok_eq_ci(tok1_start, tok1_len, "traceroute") ||
        tok_eq_ci(tok1_start, tok1_len, "terminal") ||
        tok_eq_ci(tok1_start, tok1_len, "enable") ||
        tok_eq_ci(tok1_start, tok1_len, "disable") ||
        tok_eq_ci(tok1_start, tok1_len, "exit") ||
        tok_eq_ci(tok1_start, tok1_len, "end") ||
        tok_eq_ci(tok1_start, tok1_len, "dir") ||
        tok_eq_ci(tok1_start, tok1_len, "verify") ||
        tok_eq_ci(tok1_start, tok1_len, "more") ||
        tok_eq_ci(tok1_start, tok1_len, "where") ||
        tok_eq_ci(tok1_start, tok1_len, "who"))
        return CMD_READ;

    /* reload cancel: cancels a pending reload, explicitly SAFE -- must be
     * checked before the general "reload" -> CRITICAL rule below */
    if (tok_eq_ci(tok1_start, tok1_len, "reload")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_eq_ci(tok2_start, tok2_len, "cancel"))
            return CMD_READ;
    }

    /* --- Critical: standalone commands --- */
    if (tok_eq_ci(tok1_start, tok1_len, "reload")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "reload: device reboot");
        return CMD_CRITICAL;
    }
    if (tok_eq_ci(tok1_start, tok1_len, "shutdown")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "shutdown: disables interface");
        return CMD_CRITICAL;
    }
    if (tok_eq_ci(tok1_start, tok1_len, "redundancy")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            (tok_eq_ci(tok2_start, tok2_len, "force-switchover") ||
             tok_eq_ci(tok2_start, tok2_len, "reload"))) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "redundancy %.*s",
                         (int)tok2_len, tok2_start);
            return CMD_CRITICAL;
        }
    }
    /* hw-module reset / reload; microcode reload: hardware/RP restart */
    if (tok_eq_ci(tok1_start, tok1_len, "hw-module")) {
        const char *scan = p;
        const char *ts;
        size_t tl;
        while (next_token(&scan, &ts, &tl)) {
            if (tok_eq_ci(ts, tl, "reset") || tok_eq_ci(ts, tl, "reload")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "hw-module %.*s: hardware restart",
                             (int)tl, ts);
                return CMD_CRITICAL;
            }
        }
    }
    if (tok_eq_ci(tok1_start, tok1_len, "microcode")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_eq_ci(tok2_start, tok2_len, "reload")) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "microcode reload");
            return CMD_CRITICAL;
        }
    }
    /* default interface <x>: resets an interface to its defaults */
    if (tok_eq_ci(tok1_start, tok1_len, "default")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_eq_ci(tok2_start, tok2_len, "interface")) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "default interface: resets to defaults");
            return CMD_CRITICAL;
        }
    }
    /* boot system: changes the next-boot image -- must be checked before
     * the generic "boot" -> WRITE rule further down */
    if (tok_eq_ci(tok1_start, tok1_len, "boot")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_eq_ci(tok2_start, tok2_len, "system")) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "boot system: changes next-boot image");
            return CMD_CRITICAL;
        }
    }
    /* copy <src> running-config / startup-config: replaces the live or
     * boot config. Only the *destination* (the last token) decides this --
     * "copy running-config tftp:" is a harmless export where
     * "running-config" is the source, not the target, so we track the
     * last token seen rather than matching any token (M2's "scan every
     * remaining token" shape, applied to the position that actually
     * varies here: flags/source vary, destination is the last token). */
    if (tok_eq_ci(tok1_start, tok1_len, "copy")) {
        const char *scan = p;
        const char *ts, *last_start = NULL;
        size_t tl, last_len = 0;
        while (next_token(&scan, &ts, &tl)) {
            last_start = ts;
            last_len = tl;
        }
        if (last_start &&
            (tok_eq_ci(last_start, last_len, "running-config") ||
             tok_eq_ci(last_start, last_len, "startup-config"))) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "copy to %.*s: replaces device config",
                         (int)last_len, last_start);
            return CMD_CRITICAL;
        }
        /* falls through to the generic "copy" -> WRITE rule below */
    }
    /* commit replace / process restart: IOS-XR */
    if (tok_eq_ci(tok1_start, tok1_len, "commit")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_eq_ci(tok2_start, tok2_len, "replace")) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "commit replace: IOS-XR config replacement");
            return CMD_CRITICAL;
        }
    }
    if (tok_eq_ci(tok1_start, tok1_len, "process")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_eq_ci(tok2_start, tok2_len, "restart")) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "process restart: IOS-XR daemon restart");
            return CMD_CRITICAL;
        }
    }
    /* test crash / write core: forced crash or core dump */
    if (tok_eq_ci(tok1_start, tok1_len, "test")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_eq_ci(tok2_start, tok2_len, "crash")) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "test crash: forces a device crash");
            return CMD_CRITICAL;
        }
    }
    /* install add/activate/commit/remove; request platform software
     * package install: IOS-XE image install */
    if (tok_eq_ci(tok1_start, tok1_len, "install")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            (tok_eq_ci(tok2_start, tok2_len, "add") ||
             tok_eq_ci(tok2_start, tok2_len, "activate") ||
             tok_eq_ci(tok2_start, tok2_len, "commit") ||
             tok_eq_ci(tok2_start, tok2_len, "remove"))) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "install %.*s: IOS-XE image install",
                         (int)tok2_len, tok2_start);
            return CMD_CRITICAL;
        }
    }
    if (tok_eq_ci(tok1_start, tok1_len, "request")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_eq_ci(tok2_start, tok2_len, "platform")) {
            const char *scan = p2;
            const char *ts;
            size_t tl;
            while (next_token(&scan, &ts, &tl)) {
                if (tok_eq_ci(ts, tl, "install")) {
                    if (reason_buf && reason_buf_size > 0)
                        snprintf(reason_buf, reason_buf_size,
                                 "request platform software package install");
                    return CMD_CRITICAL;
                }
            }
        }
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "request command");
        return CMD_WRITE;
    }

    /* --- Two-token critical checks --- */
    {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len)) {
            /* write erase */
            if (tok_eq_ci(tok1_start, tok1_len, "write") &&
                tok_eq_ci(tok2_start, tok2_len, "erase")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "write erase: clears startup config");
                return CMD_CRITICAL;
            }
            /* write core: forces a core dump */
            if (tok_eq_ci(tok1_start, tok1_len, "write") &&
                tok_eq_ci(tok2_start, tok2_len, "core")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "write core: forces a core dump");
                return CMD_CRITICAL;
            }
            /* erase startup-config / erase nvram: / erase with any
             * device-fs token anywhere in the segment (M2, fixes F3) */
            if (tok_eq_ci(tok1_start, tok1_len, "erase") &&
                (tok_prefix_ci(tok2_start, tok2_len, "startup") ||
                 tok_prefix_ci(tok2_start, tok2_len, "nvram") ||
                 seg_has_device_fs_token(p))) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "erase config");
                return CMD_CRITICAL;
            }
            /* delete / format / squeeze with a device-fs token anywhere
             * in the segment (M2, fixes F3: flags before the path, e.g.
             * "delete /force /recursive flash:x") */
            if ((tok_eq_ci(tok1_start, tok1_len, "delete") ||
                 tok_eq_ci(tok1_start, tok1_len, "format") ||
                 tok_eq_ci(tok1_start, tok1_len, "squeeze")) &&
                seg_has_device_fs_token(p)) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "%.*s device filesystem",
                             (int)tok1_len, tok1_start);
                return CMD_CRITICAL;
            }
            /* configure replace / config replace: wholesale config
             * replacement (F4). Prefix match on "conf" per spec M/F4 so
             * both "configure replace" and "config replace" match. */
            if (tok_prefix_ci(tok1_start, tok1_len, "conf") &&
                tok_eq_ci(tok2_start, tok2_len, "replace")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "config replace");
                return CMD_CRITICAL;
            }
        }
    }

    /* --- "clear" critical patterns --- */
    if (tok_eq_ci(tok1_start, tok1_len, "clear")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len)) {
            /* clear crypto sa / clear crypto isakmp */
            if (tok_eq_ci(tok2_start, tok2_len, "crypto")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "clear crypto: drops VPN sessions");
                return CMD_CRITICAL;
            }
            /* clear bgp (without "ip"); clear isis */
            if (tok_eq_ci(tok2_start, tok2_len, "bgp") ||
                tok_eq_ci(tok2_start, tok2_len, "isis")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "clear %.*s: resets adjacencies",
                             (int)tok2_len, tok2_start);
                return CMD_CRITICAL;
            }
            /* clear ip bgp / ospf / eigrp / nat translation / route */
            if (tok_eq_ci(tok2_start, tok2_len, "ip")) {
                const char *p3 = p2;
                if (next_token(&p3, &tok3_start, &tok3_len)) {
                    if (tok_prefix_ci(tok3_start, tok3_len, "bgp") ||
                        tok_prefix_ci(tok3_start, tok3_len, "ospf") ||
                        tok_prefix_ci(tok3_start, tok3_len, "eigrp") ||
                        tok_prefix_ci(tok3_start, tok3_len, "nat") ||
                        tok_prefix_ci(tok3_start, tok3_len, "route")) {
                        if (reason_buf && reason_buf_size > 0)
                            snprintf(reason_buf, reason_buf_size, "clear ip routing: resets adjacencies");
                        return CMD_CRITICAL;
                    }
                }
            }
        }
        /* Other clear commands default to write */
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "clear command");
        return CMD_WRITE;
    }

    /* --- "no" prefix --- */
    if (tok_eq_ci(tok1_start, tok1_len, "no")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len)) {
            /* no router ospf/eigrp/bgp -> critical */
            if (tok_eq_ci(tok2_start, tok2_len, "router")) {
                const char *p3 = p2;
                if (next_token(&p3, &tok3_start, &tok3_len)) {
                    if (tok_eq_ci(tok3_start, tok3_len, "ospf") ||
                        tok_eq_ci(tok3_start, tok3_len, "eigrp") ||
                        tok_eq_ci(tok3_start, tok3_len, "bgp")) {
                        if (reason_buf && reason_buf_size > 0)
                            snprintf(reason_buf, reason_buf_size, "no router: removes routing process");
                        return CMD_CRITICAL;
                    }
                }
            }
            /* no spanning-tree vlan */
            if (tok_eq_ci(tok2_start, tok2_len, "spanning-tree")) {
                const char *p3 = p2;
                if (next_token(&p3, &tok3_start, &tok3_len) &&
                    tok_eq_ci(tok3_start, tok3_len, "vlan")) {
                    if (reason_buf && reason_buf_size > 0)
                        snprintf(reason_buf, reason_buf_size, "no spanning-tree vlan");
                    return CMD_CRITICAL;
                }
            }
            /* no vlan */
            if (tok_eq_ci(tok2_start, tok2_len, "vlan")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "no vlan: removes VLAN");
                return CMD_CRITICAL;
            }
            /* no ip routing / no ip access-list / no ip nat (F11) */
            if (tok_eq_ci(tok2_start, tok2_len, "ip")) {
                const char *p3 = p2;
                if (next_token(&p3, &tok3_start, &tok3_len) &&
                    (tok_eq_ci(tok3_start, tok3_len, "routing") ||
                     tok_prefix_ci(tok3_start, tok3_len, "access-list") ||
                     tok_prefix_ci(tok3_start, tok3_len, "nat"))) {
                    if (reason_buf && reason_buf_size > 0)
                        snprintf(reason_buf, reason_buf_size, "no ip %.*s: traffic drop / lock-out",
                                 (int)tok3_len, tok3_start);
                    return CMD_CRITICAL;
                }
            }
            /* no interface / username / aaa / line / enable / access-list /
             * crypto / standby / vrrp / hsrp (F11) */
            if (tok_eq_ci(tok2_start, tok2_len, "interface") ||
                tok_eq_ci(tok2_start, tok2_len, "username") ||
                tok_eq_ci(tok2_start, tok2_len, "aaa") ||
                tok_eq_ci(tok2_start, tok2_len, "line") ||
                tok_eq_ci(tok2_start, tok2_len, "enable") ||
                tok_eq_ci(tok2_start, tok2_len, "access-list") ||
                tok_eq_ci(tok2_start, tok2_len, "crypto") ||
                tok_eq_ci(tok2_start, tok2_len, "standby") ||
                tok_eq_ci(tok2_start, tok2_len, "vrrp") ||
                tok_eq_ci(tok2_start, tok2_len, "hsrp")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "no %.*s: traffic drop / lock-out",
                             (int)tok2_len, tok2_start);
                return CMD_CRITICAL;
            }
        }
        /* no <anything else> -> write */
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "no (negation): modifies config");
        return CMD_WRITE;
    }

    /* --- Write commands --- */
    if (tok_eq_ci(tok1_start, tok1_len, "configure") ||
        tok_eq_ci(tok1_start, tok1_len, "ip") ||
        tok_eq_ci(tok1_start, tok1_len, "switchport") ||
        tok_eq_ci(tok1_start, tok1_len, "channel-group") ||
        tok_eq_ci(tok1_start, tok1_len, "router") ||
        tok_eq_ci(tok1_start, tok1_len, "network") ||
        tok_eq_ci(tok1_start, tok1_len, "route-map") ||
        tok_eq_ci(tok1_start, tok1_len, "prefix-list") ||
        tok_eq_ci(tok1_start, tok1_len, "access-list") ||
        tok_eq_ci(tok1_start, tok1_len, "username") ||
        tok_eq_ci(tok1_start, tok1_len, "hostname") ||
        tok_eq_ci(tok1_start, tok1_len, "banner") ||
        tok_eq_ci(tok1_start, tok1_len, "logging") ||
        tok_eq_ci(tok1_start, tok1_len, "copy") ||
        tok_eq_ci(tok1_start, tok1_len, "boot") ||
        /* spec 4 WRITE additions */
        tok_eq_ci(tok1_start, tok1_len, "archive") ||
        tok_eq_ci(tok1_start, tok1_len, "license") ||
        tok_eq_ci(tok1_start, tok1_len, "event") ||
        tok_eq_ci(tok1_start, tok1_len, "policy-map") ||
        tok_eq_ci(tok1_start, tok1_len, "class-map") ||
        tok_eq_ci(tok1_start, tok1_len, "track") ||
        tok_eq_ci(tok1_start, tok1_len, "object-group") ||
        tok_eq_ci(tok1_start, tok1_len, "key") ||
        tok_eq_ci(tok1_start, tok1_len, "crypto") ||
        tok_eq_ci(tok1_start, tok1_len, "tunnel") ||
        tok_eq_ci(tok1_start, tok1_len, "vrf") ||
        tok_eq_ci(tok1_start, tok1_len, "monitor") ||
        tok_eq_ci(tok1_start, tok1_len, "mac") ||
        tok_eq_ci(tok1_start, tok1_len, "errdisable") ||
        tok_eq_ci(tok1_start, tok1_len, "power") ||
        tok_eq_ci(tok1_start, tok1_len, "privilege") ||
        tok_eq_ci(tok1_start, tok1_len, "aaa") ||
        tok_eq_ci(tok1_start, tok1_len, "tacacs-server") ||
        tok_eq_ci(tok1_start, tok1_len, "radius-server") ||
        tok_eq_ci(tok1_start, tok1_len, "clock")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "config command: %.*s",
                     (int)tok1_len, tok1_start);
        return CMD_WRITE;
    }
    /* write memory / write (without erase, already handled) */
    if (tok_eq_ci(tok1_start, tok1_len, "write")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "write memory: saves config");
        return CMD_WRITE;
    }
    if (tok_eq_ci(tok1_start, tok1_len, "ntp") ||
        tok_eq_ci(tok1_start, tok1_len, "interface") ||
        tok_eq_ci(tok1_start, tok1_len, "vlan") ||
        tok_eq_ci(tok1_start, tok1_len, "spanning-tree") ||
        tok_eq_ci(tok1_start, tok1_len, "snmp-server") ||
        tok_eq_ci(tok1_start, tok1_len, "line") ||
        tok_eq_ci(tok1_start, tok1_len, "service")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "config command: %.*s",
                     (int)tok1_len, tok1_start);
        return CMD_WRITE;
    }

    /* No write/critical rule claimed this IOS line. It used to guess
     * CMD_WRITE here ("conservative"); that was still a guess, not a
     * finding, so an unrecognised command on the switch is now honestly
     * CMD_UNKNOWN rather than asserted as a write (spec section 3, "Network
     * platforms fall through to UNKNOWN"). NX-OS and ASA inherit this via
     * their delegation to classify_cisco_ios_segment() below. */
    if (reason_buf && reason_buf_size > 0)
        snprintf(reason_buf, reason_buf_size, "unrecognised IOS command: %.*s",
                 (int)tok1_len, tok1_start);
    return CMD_UNKNOWN;
}

static CmdSafetyLevel classify_cisco_nxos_segment(const char *seg, size_t seg_len,
                                                    char *reason_buf, size_t reason_buf_size);
static CmdSafetyLevel classify_cisco_asa_segment(const char *seg, size_t seg_len,
                                                   char *reason_buf, size_t reason_buf_size);

/* ----- "do CMD" on NX-OS and ASA -----
 * "do CMD" runs an exec-mode command from configuration mode. The IOS
 * segment classifier already strips the "do" words and rates CMD by the IOS
 * rules; NX-OS and ASA used to reach it only through their final delegation,
 * so CMD never met their own tables ("do install all" on NX-OS, "do failover
 * active" on ASA). Here CMD is rated by the platform's own segment
 * classifier as well, and the stricter of the two results wins, so this can
 * only ever raise a level, never lower one. Called with a segment whose
 * first word is "do". */

typedef CmdSafetyLevel (*CiscoSegFn)(const char *seg, size_t seg_len,
                                     char *reason_buf, size_t reason_buf_size);

static CmdSafetyLevel classify_cisco_do(const char *seg, size_t seg_len, CiscoSegFn own,
                                         char *reason_buf, size_t reason_buf_size)
{
    char old_reason[256] = "";
    char new_reason[256] = "";
    CmdSafetyLevel old_level =
        classify_cisco_ios_segment(seg, seg_len, old_reason, sizeof old_reason);
    const char *p = seg;
    const char *t;
    size_t tl;
    const char *inner = NULL;
    CmdSafetyLevel new_level = CMD_READ;
    const char *why = old_reason;
    CmdSafetyLevel out = old_level;

    /* Skip every leading "do"; a loop, so a long chain cannot deepen the stack. */
    for (;;) {
        const char *q = p;
        if (!next_token(&q, &t, &tl)) break;
        if (!tok_eq_ci(t, tl, "do")) { inner = t; break; }
        p = q;
    }
    if (inner) {
        new_level = own(inner, seg_len - (size_t)(inner - seg), new_reason, sizeof new_reason);
        if (new_level > old_level) {
            out = new_level;
            why = new_reason;
        }
    }
    if (reason_buf && reason_buf_size > 0)
        snprintf(reason_buf, reason_buf_size, "%s", why);
    return out;
}

/* ----- Per-segment Cisco NX-OS classification (inherits IOS + extras) ----- */

static CmdSafetyLevel classify_cisco_nxos_segment(const char *seg, size_t seg_len,
                                                    char *reason_buf, size_t reason_buf_size)
{
    const char *p = seg;
    const char *tok1_start, *tok2_start, *tok3_start;
    size_t tok1_len, tok2_len, tok3_len;

    (void)seg_len;

    if (!next_token(&p, &tok1_start, &tok1_len))
        return CMD_READ;

    if (tok_eq_ci(tok1_start, tok1_len, "do"))
        return classify_cisco_do(seg, seg_len, classify_cisco_nxos_segment,
                                 reason_buf, reason_buf_size);

    /* NX-OS specific critical: reload module */
    if (tok_eq_ci(tok1_start, tok1_len, "reload")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "reload: device/module reboot");
        return CMD_CRITICAL;
    }

    /* rollback: replaces the running config from a checkpoint (F12,
     * moved from WRITE -- this is not the reversible "another command
     * undoes it" WRITE case, it wholesale-replaces the running config) */
    if (tok_eq_ci(tok1_start, tok1_len, "rollback")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "rollback: replaces running config");
        return CMD_CRITICAL;
    }

    /* install all / activate / deactivate / remove */
    if (tok_eq_ci(tok1_start, tok1_len, "install")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            (tok_eq_ci(tok2_start, tok2_len, "all") ||
             tok_eq_ci(tok2_start, tok2_len, "activate") ||
             tok_eq_ci(tok2_start, tok2_len, "deactivate") ||
             tok_eq_ci(tok2_start, tok2_len, "remove"))) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "install %.*s: system upgrade",
                         (int)tok2_len, tok2_start);
            return CMD_CRITICAL;
        }
    }

    /* system switchover; out-of-service module; poweroff module;
     * purge module; attach module; run bash; boot nxos */
    if (tok_eq_ci(tok1_start, tok1_len, "system")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_eq_ci(tok2_start, tok2_len, "switchover")) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "system switchover: supervisor failover");
            return CMD_CRITICAL;
        }
    }
    if (tok_eq_ci(tok1_start, tok1_len, "out-of-service") ||
        tok_eq_ci(tok1_start, tok1_len, "poweroff") ||
        tok_eq_ci(tok1_start, tok1_len, "purge") ||
        tok_eq_ci(tok1_start, tok1_len, "attach")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_eq_ci(tok2_start, tok2_len, "module")) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "%.*s module",
                         (int)tok1_len, tok1_start);
            return CMD_CRITICAL;
        }
    }
    if (tok_eq_ci(tok1_start, tok1_len, "run")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_eq_ci(tok2_start, tok2_len, "bash")) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "run bash: drops to a Linux shell");
            return CMD_CRITICAL;
        }
    }
    if (tok_eq_ci(tok1_start, tok1_len, "boot")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_eq_ci(tok2_start, tok2_len, "nxos")) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "boot nxos: changes next-boot image");
            return CMD_CRITICAL;
        }
    }
    /* guestshell destroy (critical) / guestshell enable (write) */
    if (tok_eq_ci(tok1_start, tok1_len, "guestshell")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len)) {
            if (tok_eq_ci(tok2_start, tok2_len, "destroy")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "guestshell destroy");
                return CMD_CRITICAL;
            }
            if (tok_eq_ci(tok2_start, tok2_len, "enable")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "guestshell enable");
                return CMD_WRITE;
            }
        }
    }

    /* no vpc / no vpc domain / no feature <any> / no vrf context */
    if (tok_eq_ci(tok1_start, tok1_len, "no")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len)) {
            if (tok_eq_ci(tok2_start, tok2_len, "vpc")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "no vpc: removes vPC config");
                return CMD_CRITICAL;
            }
            /* no feature <any>: disabling any feature discards that
             * feature's entire configuration (F12 -- was nv-overlay-only) */
            if (tok_eq_ci(tok2_start, tok2_len, "feature")) {
                const char *p3 = p2;
                if (next_token(&p3, &tok3_start, &tok3_len)) {
                    if (reason_buf && reason_buf_size > 0)
                        snprintf(reason_buf, reason_buf_size,
                                 "no feature %.*s: discards feature config",
                                 (int)tok3_len, tok3_start);
                    return CMD_CRITICAL;
                }
            }
            if (tok_eq_ci(tok2_start, tok2_len, "vrf")) {
                const char *p3 = p2;
                if (next_token(&p3, &tok3_start, &tok3_len) &&
                    tok_eq_ci(tok3_start, tok3_len, "context")) {
                    if (reason_buf && reason_buf_size > 0)
                        snprintf(reason_buf, reason_buf_size, "no vrf context: removes VRF");
                    return CMD_CRITICAL;
                }
            }
        }
        /* Fall through to IOS handler for other "no" commands */
    }

    if (tok_eq_ci(tok1_start, tok1_len, "vpc")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_eq_ci(tok2_start, tok2_len, "role")) {
            const char *p3 = p2;
            if (next_token(&p3, &tok3_start, &tok3_len) &&
                tok_eq_ci(tok3_start, tok3_len, "preempt")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "vpc role preempt");
                return CMD_CRITICAL;
            }
        }
    }

    /* NX-OS specific write: feature, checkpoint, vdc */
    if (tok_eq_ci(tok1_start, tok1_len, "feature") ||
        tok_eq_ci(tok1_start, tok1_len, "checkpoint") ||
        tok_eq_ci(tok1_start, tok1_len, "vdc")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "NX-OS config: %.*s",
                     (int)tok1_len, tok1_start);
        return CMD_WRITE;
    }
    if (tok_eq_ci(tok1_start, tok1_len, "switchto")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_eq_ci(tok2_start, tok2_len, "vdc")) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "switchto vdc");
            return CMD_WRITE;
        }
    }

    /* Delegate to IOS classifier for everything else */
    return classify_cisco_ios_segment(seg, seg_len, reason_buf, reason_buf_size);
}

/* ----- Per-segment Cisco ASA classification ----- */

static CmdSafetyLevel classify_cisco_asa_segment(const char *seg, size_t seg_len,
                                                   char *reason_buf, size_t reason_buf_size)
{
    const char *p = seg;
    const char *tok1_start, *tok2_start, *tok3_start;
    size_t tok1_len, tok2_len, tok3_len;

    (void)seg_len;

    if (!next_token(&p, &tok1_start, &tok1_len))
        return CMD_READ;

    if (tok_eq_ci(tok1_start, tok1_len, "do"))
        return classify_cisco_do(seg, seg_len, classify_cisco_asa_segment,
                                 reason_buf, reason_buf_size);

    /* ASA specific critical: no failover, failover active/reload-standby/
     * reset, no crypto map/access-group/nat/object-group/route/
     * tunnel-group (F11/F13 for ASA) */
    if (tok_eq_ci(tok1_start, tok1_len, "no")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len)) {
            if (tok_eq_ci(tok2_start, tok2_len, "failover")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "no failover: disables HA");
                return CMD_CRITICAL;
            }
            if (tok_eq_ci(tok2_start, tok2_len, "nameif")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "no nameif: removes interface name");
                return CMD_CRITICAL;
            }
            if (tok_eq_ci(tok2_start, tok2_len, "context")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "no context: removes security context");
                return CMD_CRITICAL;
            }
            if (tok_eq_ci(tok2_start, tok2_len, "access-group") ||
                tok_eq_ci(tok2_start, tok2_len, "nat") ||
                tok_eq_ci(tok2_start, tok2_len, "object-group") ||
                tok_eq_ci(tok2_start, tok2_len, "route") ||
                tok_eq_ci(tok2_start, tok2_len, "tunnel-group")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "no %.*s: removes ASA config object",
                             (int)tok2_len, tok2_start);
                return CMD_CRITICAL;
            }
        }
        /* Fall through to IOS for other "no" commands (covers no crypto,
         * no username, no aaa via the shared IOS handler) */
    }

    if (tok_eq_ci(tok1_start, tok1_len, "failover")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len)) {
            if (tok_eq_ci(tok2_start, tok2_len, "active") ||
                tok_eq_ci(tok2_start, tok2_len, "reload-standby") ||
                tok_eq_ci(tok2_start, tok2_len, "reset")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "failover action");
                return CMD_CRITICAL;
            }
        }
    }

    /* boot system / boot config: next-boot image or config */
    if (tok_eq_ci(tok1_start, tok1_len, "boot")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            (tok_eq_ci(tok2_start, tok2_len, "system") ||
             tok_eq_ci(tok2_start, tok2_len, "config"))) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "boot %.*s: changes next-boot image/config",
                         (int)tok2_len, tok2_start);
            return CMD_CRITICAL;
        }
    }

    /* upgrade: standalone image upgrade */
    if (tok_eq_ci(tok1_start, tok1_len, "upgrade")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "upgrade: image upgrade");
        return CMD_CRITICAL;
    }

    /* hw-module module ... reset */
    if (tok_eq_ci(tok1_start, tok1_len, "hw-module")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_eq_ci(tok2_start, tok2_len, "module")) {
            const char *scan = p2;
            const char *ts;
            size_t tl;
            while (next_token(&scan, &ts, &tl)) {
                if (tok_eq_ci(ts, tl, "reset")) {
                    if (reason_buf && reason_buf_size > 0)
                        snprintf(reason_buf, reason_buf_size, "hw-module module reset");
                    return CMD_CRITICAL;
                }
            }
        }
    }

    /* crypto key zeroize: destroys the device's crypto keys -- must be
     * checked before the generic "crypto" -> WRITE catch-all below */
    if (tok_eq_ci(tok1_start, tok1_len, "crypto")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_eq_ci(tok2_start, tok2_len, "key")) {
            const char *p3 = p2;
            if (next_token(&p3, &tok3_start, &tok3_len) &&
                tok_eq_ci(tok3_start, tok3_len, "zeroize")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "crypto key zeroize: destroys crypto keys");
                return CMD_CRITICAL;
            }
        }
    }

    /* clear configure <anything> (not just "all" -- F13); clear xlate;
     * clear conn */
    if (tok_eq_ci(tok1_start, tok1_len, "clear")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len)) {
            if (tok_eq_ci(tok2_start, tok2_len, "configure")) {
                const char *p3 = p2;
                if (next_token(&p3, &tok3_start, &tok3_len)) {
                    if (reason_buf && reason_buf_size > 0)
                        snprintf(reason_buf, reason_buf_size,
                                 "clear configure %.*s: wipes config",
                                 (int)tok3_len, tok3_start);
                    return CMD_CRITICAL;
                }
            }
            if (tok_eq_ci(tok2_start, tok2_len, "xlate") ||
                tok_eq_ci(tok2_start, tok2_len, "conn")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "clear %.*s: drops live NAT/connection state",
                             (int)tok2_len, tok2_start);
                return CMD_CRITICAL;
            }
            if (tok_eq_ci(tok2_start, tok2_len, "local-host") ||
                tok_eq_ci(tok2_start, tok2_len, "crashinfo")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "clear %.*s",
                             (int)tok2_len, tok2_start);
                return CMD_WRITE;
            }
        }
        /* Delegate other clear to IOS */
    }

    /* configure factory-default */
    if (tok_eq_ci(tok1_start, tok1_len, "configure")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_prefix_ci(tok2_start, tok2_len, "factory")) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "configure factory-default");
            return CMD_CRITICAL;
        }
    }

    /* vpn-sessiondb logoff */
    if (tok_eq_ci(tok1_start, tok1_len, "vpn-sessiondb")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_eq_ci(tok2_start, tok2_len, "logoff")) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "vpn-sessiondb logoff: disconnects VPN users");
            return CMD_CRITICAL;
        }
    }

    /* ASA specific write commands */
    if (tok_eq_ci(tok1_start, tok1_len, "nat") ||
        tok_eq_ci(tok1_start, tok1_len, "access-group") ||
        tok_eq_ci(tok1_start, tok1_len, "object-group") ||
        tok_eq_ci(tok1_start, tok1_len, "route") ||
        tok_eq_ci(tok1_start, tok1_len, "tunnel-group") ||
        tok_eq_ci(tok1_start, tok1_len, "group-policy") ||
        tok_eq_ci(tok1_start, tok1_len, "crypto") ||
        tok_eq_ci(tok1_start, tok1_len, "aaa") ||
        tok_eq_ci(tok1_start, tok1_len, "policy-map") ||
        tok_eq_ci(tok1_start, tok1_len, "service-policy") ||
        tok_eq_ci(tok1_start, tok1_len, "security-level") ||
        tok_eq_ci(tok1_start, tok1_len, "nameif") ||
        /* spec 6 WRITE additions */
        tok_eq_ci(tok1_start, tok1_len, "shun") ||
        tok_eq_ci(tok1_start, tok1_len, "perfmon") ||
        tok_eq_ci(tok1_start, tok1_len, "capture") ||
        tok_eq_ci(tok1_start, tok1_len, "dhcpd") ||
        tok_eq_ci(tok1_start, tok1_len, "webvpn") ||
        tok_eq_ci(tok1_start, tok1_len, "ssl")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "ASA config: %.*s",
                     (int)tok1_len, tok1_start);
        return CMD_WRITE;
    }

    /* Delegate to IOS classifier for shared commands */
    return classify_cisco_ios_segment(seg, seg_len, reason_buf, reason_buf_size);
}

/* ----- Per-segment Aruba OS-CX classification ----- */

static CmdSafetyLevel classify_aruba_cx_segment(const char *seg, size_t seg_len,
                                                  char *reason_buf, size_t reason_buf_size)
{
    const char *p = seg;
    const char *tok1_start, *tok2_start, *tok3_start, *tok4_start;
    size_t tok1_len, tok2_len, tok3_len, tok4_len;

    (void)seg_len;

    if (!next_token(&p, &tok1_start, &tok1_len))
        return CMD_READ;

    /* enable secret / enable password: sets the privileged-mode secret --
     * a config change, not the mode change a bare "enable" is. Checked
     * before the bare "enable" -> READ rule just below. */
    if (tok_eq_ci(tok1_start, tok1_len, "enable")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            (tok_eq_ci(tok2_start, tok2_len, "secret") ||
             tok_eq_ci(tok2_start, tok2_len, "password"))) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size,
                         "enable %.*s: sets the privileged-mode secret",
                         (int)tok2_len, tok2_start);
            return CMD_WRITE;
        }
    }

    /* --- Safe commands --- */
    if (tok_prefix_ci(tok1_start, tok1_len, "show"))
        return CMD_READ;
    if (tok_eq_ci(tok1_start, tok1_len, "ping") ||
        tok_eq_ci(tok1_start, tok1_len, "traceroute") ||
        tok_eq_ci(tok1_start, tok1_len, "enable") ||
        tok_eq_ci(tok1_start, tok1_len, "disable") ||
        tok_eq_ci(tok1_start, tok1_len, "exit") ||
        tok_eq_ci(tok1_start, tok1_len, "end") ||
        tok_eq_ci(tok1_start, tok1_len, "dir") ||
        /* spec 9 SAFE additions */
        tok_eq_ci(tok1_start, tok1_len, "diff") ||
        tok_eq_ci(tok1_start, tok1_len, "less") ||
        tok_eq_ci(tok1_start, tok1_len, "top"))
        return CMD_READ;

    /* --- Critical: standalone --- */
    if (tok_eq_ci(tok1_start, tok1_len, "reload") ||
        tok_eq_ci(tok1_start, tok1_len, "reboot") ||
        tok_eq_ci(tok1_start, tok1_len, "start-shell") ||
        tok_eq_ci(tok1_start, tok1_len, "shutdown")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "%.*s: reboot / shell / interface down",
                     (int)tok1_len, tok1_start);
        return CMD_CRITICAL;
    }
    /* boot / boot system / boot set-default: on AOS-CX "boot" itself is
     * the reboot command (F14), not just "boot set-default" */
    if (tok_eq_ci(tok1_start, tok1_len, "boot")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "boot: reboots the switch");
        return CMD_CRITICAL;
    }

    /* --- Two-token critical --- */
    {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len)) {
            /* erase startup-config */
            if (tok_eq_ci(tok1_start, tok1_len, "erase") &&
                tok_prefix_ci(tok2_start, tok2_len, "startup")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "erase startup-config");
                return CMD_CRITICAL;
            }
            /* erase all zeroize */
            if (tok_eq_ci(tok1_start, tok1_len, "erase") &&
                tok_eq_ci(tok2_start, tok2_len, "all")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "erase all");
                return CMD_CRITICAL;
            }
            /* checkpoint rollback (critical) / diff (safe) /
             * auto / post-configuration (write) */
            if (tok_eq_ci(tok1_start, tok1_len, "checkpoint")) {
                if (tok_eq_ci(tok2_start, tok2_len, "rollback")) {
                    if (reason_buf && reason_buf_size > 0)
                        snprintf(reason_buf, reason_buf_size, "checkpoint rollback");
                    return CMD_CRITICAL;
                }
                if (tok_eq_ci(tok2_start, tok2_len, "diff"))
                    return CMD_READ;
                if (tok_eq_ci(tok2_start, tok2_len, "auto") ||
                    tok_eq_ci(tok2_start, tok2_len, "post-configuration")) {
                    if (reason_buf && reason_buf_size > 0)
                        snprintf(reason_buf, reason_buf_size, "checkpoint %.*s",
                                 (int)tok2_len, tok2_start);
                    return CMD_WRITE;
                }
            }
            /* delete flash */
            if (tok_eq_ci(tok1_start, tok1_len, "delete") &&
                tok_prefix_ci(tok2_start, tok2_len, "flash")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "delete flash");
                return CMD_CRITICAL;
            }
            /* redundancy switchover */
            if (tok_eq_ci(tok1_start, tok1_len, "redundancy") &&
                tok_eq_ci(tok2_start, tok2_len, "switchover")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "redundancy switchover");
                return CMD_CRITICAL;
            }
            /* vsx update-software */
            if (tok_eq_ci(tok1_start, tok1_len, "vsx") &&
                tok_eq_ci(tok2_start, tok2_len, "update-software")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "vsx update-software");
                return CMD_CRITICAL;
            }
            /* clear arp / clear lldp neighbors -> write */
            if (tok_eq_ci(tok1_start, tok1_len, "clear") &&
                (tok_eq_ci(tok2_start, tok2_len, "arp") ||
                 tok_eq_ci(tok2_start, tok2_len, "lldp"))) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "clear %.*s",
                             (int)tok2_len, tok2_start);
                return CMD_WRITE;
            }
        }
    }

    /* clear ip route all */
    if (tok_eq_ci(tok1_start, tok1_len, "clear")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_eq_ci(tok2_start, tok2_len, "ip")) {
            const char *p3 = p2;
            if (next_token(&p3, &tok3_start, &tok3_len) &&
                tok_eq_ci(tok3_start, tok3_len, "route")) {
                const char *p4 = p3;
                if (next_token(&p4, &tok4_start, &tok4_len) &&
                    tok_eq_ci(tok4_start, tok4_len, "all")) {
                    if (reason_buf && reason_buf_size > 0)
                        snprintf(reason_buf, reason_buf_size, "clear ip route all");
                    return CMD_CRITICAL;
                }
            }
        }
    }

    /* copy <src> running-config / copy checkpoint <x> running-config
     * (critical); copy running-config startup-config (write, F14-adjacent:
     * the destination decides -- scan for the *last* token). */
    if (tok_eq_ci(tok1_start, tok1_len, "copy")) {
        const char *scan = p;
        const char *ts, *last_start = NULL;
        size_t tl, last_len = 0;
        while (next_token(&scan, &ts, &tl)) {
            last_start = ts;
            last_len = tl;
        }
        if (last_start && tok_eq_ci(last_start, last_len, "running-config")) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "copy to running-config: replaces live config");
            return CMD_CRITICAL;
        }
        if (last_start && tok_eq_ci(last_start, last_len, "startup-config")) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "copy to startup-config: saves config");
            return CMD_WRITE;
        }
    }

    /* --- "no" prefix critical --- */
    if (tok_eq_ci(tok1_start, tok1_len, "no")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len)) {
            if (tok_eq_ci(tok2_start, tok2_len, "vsx") ||
                tok_eq_ci(tok2_start, tok2_len, "stacking") ||
                tok_eq_ci(tok2_start, tok2_len, "spanning-tree") ||
                tok_eq_ci(tok2_start, tok2_len, "interface") ||
                tok_eq_ci(tok2_start, tok2_len, "vlan") ||
                tok_eq_ci(tok2_start, tok2_len, "vrf") ||
                tok_eq_ci(tok2_start, tok2_len, "user") ||
                tok_eq_ci(tok2_start, tok2_len, "aaa")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "no %.*s: critical config removal",
                             (int)tok2_len, tok2_start);
                return CMD_CRITICAL;
            }
            /* no router bgp/ospf/ospfv3 */
            if (tok_eq_ci(tok2_start, tok2_len, "router")) {
                const char *p3 = p2;
                if (next_token(&p3, &tok3_start, &tok3_len) &&
                    (tok_eq_ci(tok3_start, tok3_len, "bgp") ||
                     tok_eq_ci(tok3_start, tok3_len, "ospf") ||
                     tok_eq_ci(tok3_start, tok3_len, "ospfv3"))) {
                    if (reason_buf && reason_buf_size > 0)
                        snprintf(reason_buf, reason_buf_size, "no router %.*s: removes routing process",
                                 (int)tok3_len, tok3_start);
                    return CMD_CRITICAL;
                }
            }
        }
        /* other "no" -> write */
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "no (negation): modifies config");
        return CMD_WRITE;
    }

    /* --- Write commands --- */
    if (tok_eq_ci(tok1_start, tok1_len, "configure") ||
        tok_eq_ci(tok1_start, tok1_len, "write") ||
        tok_eq_ci(tok1_start, tok1_len, "interface") ||
        tok_eq_ci(tok1_start, tok1_len, "vlan") ||
        tok_eq_ci(tok1_start, tok1_len, "router") ||
        tok_eq_ci(tok1_start, tok1_len, "ip") ||
        tok_eq_ci(tok1_start, tok1_len, "user") ||
        tok_eq_ci(tok1_start, tok1_len, "radius-server") ||
        tok_eq_ci(tok1_start, tok1_len, "aaa") ||
        tok_eq_ci(tok1_start, tok1_len, "hostname") ||
        tok_eq_ci(tok1_start, tok1_len, "ntp") ||
        tok_eq_ci(tok1_start, tok1_len, "mirror") ||
        /* spec 9 WRITE additions */
        tok_eq_ci(tok1_start, tok1_len, "banner") ||
        tok_eq_ci(tok1_start, tok1_len, "ssh") ||
        tok_eq_ci(tok1_start, tok1_len, "https-server") ||
        tok_eq_ci(tok1_start, tok1_len, "snmp-server") ||
        tok_eq_ci(tok1_start, tok1_len, "sflow") ||
        tok_eq_ci(tok1_start, tok1_len, "lag") ||
        tok_eq_ci(tok1_start, tok1_len, "lacp") ||
        tok_eq_ci(tok1_start, tok1_len, "spanning-tree") ||
        tok_eq_ci(tok1_start, tok1_len, "vrf") ||
        tok_eq_ci(tok1_start, tok1_len, "dhcp-server")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "config command: %.*s",
                     (int)tok1_len, tok1_start);
        return CMD_WRITE;
    }

    /* No write/critical rule claimed this AOS-CX line: honestly CMD_UNKNOWN
     * rather than a guessed CMD_WRITE (spec section 3). */
    if (reason_buf && reason_buf_size > 0)
        snprintf(reason_buf, reason_buf_size, "unrecognised AOS-CX command: %.*s",
                 (int)tok1_len, tok1_start);
    return CMD_UNKNOWN;
}

/* ----- Per-segment ArubaOS (wireless) classification ----- */

static CmdSafetyLevel classify_aruba_os_segment(const char *seg, size_t seg_len,
                                                  char *reason_buf, size_t reason_buf_size)
{
    const char *p = seg;
    const char *tok1_start, *tok2_start, *tok3_start;
    size_t tok1_len, tok2_len, tok3_len;

    (void)seg_len;
    (void)tok3_start;
    (void)tok3_len;

    if (!next_token(&p, &tok1_start, &tok1_len))
        return CMD_READ;

    /* enable secret / enable password: sets the privileged-mode secret --
     * a config change, not the mode change a bare "enable" is. Checked
     * before the bare "enable" -> READ rule just below. */
    if (tok_eq_ci(tok1_start, tok1_len, "enable")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            (tok_eq_ci(tok2_start, tok2_len, "secret") ||
             tok_eq_ci(tok2_start, tok2_len, "password"))) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size,
                         "enable %.*s: sets the privileged-mode secret",
                         (int)tok2_len, tok2_start);
            return CMD_WRITE;
        }
    }

    /* --- Safe commands --- */
    if (tok_prefix_ci(tok1_start, tok1_len, "show"))
        return CMD_READ;
    if (tok_eq_ci(tok1_start, tok1_len, "ping") ||
        tok_eq_ci(tok1_start, tok1_len, "traceroute") ||
        tok_eq_ci(tok1_start, tok1_len, "enable") ||
        tok_eq_ci(tok1_start, tok1_len, "disable") ||
        tok_eq_ci(tok1_start, tok1_len, "exit") ||
        tok_eq_ci(tok1_start, tok1_len, "end"))
        return CMD_READ;

    /* --- Critical: standalone --- */
    if (tok_eq_ci(tok1_start, tok1_len, "reload")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "reload: device reboot");
        return CMD_CRITICAL;
    }
    if (tok_eq_ci(tok1_start, tok1_len, "factory-reset")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "factory-reset: wipes device");
        return CMD_CRITICAL;
    }
    /* spec 10 standalone CRITICAL additions */
    if (tok_eq_ci(tok1_start, tok1_len, "halt") ||
        tok_eq_ci(tok1_start, tok1_len, "disable-ap") ||
        tok_eq_ci(tok1_start, tok1_len, "convert-aos-ap") ||
        tok_eq_ci(tok1_start, tok1_len, "shutdown")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "%.*s: controller/interface outage",
                     (int)tok1_len, tok1_start);
        return CMD_CRITICAL;
    }
    /* crypto-local ... zeroize */
    if (tok_eq_ci(tok1_start, tok1_len, "crypto-local")) {
        const char *scan = p;
        const char *ts;
        size_t tl;
        while (next_token(&scan, &ts, &tl)) {
            if (tok_eq_ci(ts, tl, "zeroize")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "crypto-local zeroize: destroys crypto keys");
                return CMD_CRITICAL;
            }
        }
    }
    /* copy <src> system: partition (image install) */
    if (tok_eq_ci(tok1_start, tok1_len, "copy")) {
        const char *scan = p;
        const char *ts;
        size_t tl;
        while (next_token(&scan, &ts, &tl)) {
            if (tok_prefix_ci(ts, tl, "system:")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "copy to system: partition image install");
                return CMD_CRITICAL;
            }
        }
    }

    /* --- Two-token critical --- */
    {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len)) {
            /* write erase (also covers "write erase all") */
            if (tok_eq_ci(tok1_start, tok1_len, "write") &&
                tok_eq_ci(tok2_start, tok2_len, "erase")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "write erase: clears config");
                return CMD_CRITICAL;
            }
            /* cluster reset */
            if (tok_eq_ci(tok1_start, tok1_len, "cluster") &&
                tok_eq_ci(tok2_start, tok2_len, "reset")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "cluster reset");
                return CMD_CRITICAL;
            }
            /* clear ap / clear gap-db */
            if (tok_eq_ci(tok1_start, tok1_len, "clear") &&
                (tok_eq_ci(tok2_start, tok2_len, "ap") ||
                 tok_eq_ci(tok2_start, tok2_len, "gap-db"))) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "clear %.*s",
                             (int)tok2_len, tok2_start);
                return CMD_CRITICAL;
            }
            /* clear datapath session */
            if (tok_eq_ci(tok1_start, tok1_len, "clear") &&
                tok_eq_ci(tok2_start, tok2_len, "datapath")) {
                const char *p3 = p2;
                if (next_token(&p3, &tok3_start, &tok3_len) &&
                    tok_eq_ci(tok3_start, tok3_len, "session")) {
                    if (reason_buf && reason_buf_size > 0)
                        snprintf(reason_buf, reason_buf_size, "clear datapath session");
                    return CMD_CRITICAL;
                }
            }
            /* delete flash: */
            if (tok_eq_ci(tok1_start, tok1_len, "delete") &&
                tok_prefix_ci(tok2_start, tok2_len, "flash")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "delete flash");
                return CMD_CRITICAL;
            }
            /* whitelist-db del */
            if (tok_eq_ci(tok1_start, tok1_len, "whitelist-db") &&
                tok_eq_ci(tok2_start, tok2_len, "del")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "whitelist-db del");
                return CMD_CRITICAL;
            }
            /* local-userdb del (critical) / add (write) */
            if (tok_eq_ci(tok1_start, tok1_len, "local-userdb")) {
                if (tok_eq_ci(tok2_start, tok2_len, "del")) {
                    if (reason_buf && reason_buf_size > 0)
                        snprintf(reason_buf, reason_buf_size, "local-userdb del");
                    return CMD_CRITICAL;
                }
                if (tok_eq_ci(tok2_start, tok2_len, "add")) {
                    if (reason_buf && reason_buf_size > 0)
                        snprintf(reason_buf, reason_buf_size, "local-userdb add");
                    return CMD_WRITE;
                }
            }
            /* license del (critical) / add (write) */
            if (tok_eq_ci(tok1_start, tok1_len, "license")) {
                if (tok_eq_ci(tok2_start, tok2_len, "del")) {
                    if (reason_buf && reason_buf_size > 0)
                        snprintf(reason_buf, reason_buf_size, "license del");
                    return CMD_CRITICAL;
                }
                if (tok_eq_ci(tok2_start, tok2_len, "add")) {
                    if (reason_buf && reason_buf_size > 0)
                        snprintf(reason_buf, reason_buf_size, "license add");
                    return CMD_WRITE;
                }
            }
            /* database synchronize -> write */
            if (tok_eq_ci(tok1_start, tok1_len, "database") &&
                tok_eq_ci(tok2_start, tok2_len, "synchronize")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "database synchronize");
                return CMD_WRITE;
            }
        }
    }

    /* ap wipe out */
    if (tok_eq_ci(tok1_start, tok1_len, "ap")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_eq_ci(tok2_start, tok2_len, "wipe")) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "ap wipe: wipes access points");
            return CMD_CRITICAL;
        }
    }

    /* apboot */
    if (tok_eq_ci(tok1_start, tok1_len, "apboot")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "apboot: reboots access points");
        return CMD_CRITICAL;
    }

    /* no vrrp / no aaa profile / no wlan ssid-profile / no user-role */
    if (tok_eq_ci(tok1_start, tok1_len, "no")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len)) {
            if (tok_eq_ci(tok2_start, tok2_len, "vrrp")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "no vrrp: removes HA");
                return CMD_CRITICAL;
            }
            if (tok_eq_ci(tok2_start, tok2_len, "user-role")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "no user-role: removes role");
                return CMD_CRITICAL;
            }
            if (tok_eq_ci(tok2_start, tok2_len, "aaa")) {
                const char *p3 = p2;
                if (next_token(&p3, &tok3_start, &tok3_len) &&
                    tok_eq_ci(tok3_start, tok3_len, "profile")) {
                    if (reason_buf && reason_buf_size > 0)
                        snprintf(reason_buf, reason_buf_size, "no aaa profile: removes AAA profile");
                    return CMD_CRITICAL;
                }
            }
            if (tok_eq_ci(tok2_start, tok2_len, "wlan")) {
                const char *p3 = p2;
                if (next_token(&p3, &tok3_start, &tok3_len) &&
                    tok_eq_ci(tok3_start, tok3_len, "ssid-profile")) {
                    if (reason_buf && reason_buf_size > 0)
                        snprintf(reason_buf, reason_buf_size, "no wlan ssid-profile: removes SSID");
                    return CMD_CRITICAL;
                }
            }
        }
        /* other "no" -> write */
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "no (negation): modifies config");
        return CMD_WRITE;
    }

    /* --- Write commands --- */
    if (tok_eq_ci(tok1_start, tok1_len, "configure") ||
        tok_eq_ci(tok1_start, tok1_len, "write") ||
        tok_eq_ci(tok1_start, tok1_len, "ap-group") ||
        tok_eq_ci(tok1_start, tok1_len, "wlan") ||
        tok_eq_ci(tok1_start, tok1_len, "virtual-ap") ||
        tok_eq_ci(tok1_start, tok1_len, "ap") ||
        tok_eq_ci(tok1_start, tok1_len, "interface") ||
        tok_eq_ci(tok1_start, tok1_len, "ip") ||
        tok_eq_ci(tok1_start, tok1_len, "vlan") ||
        tok_eq_ci(tok1_start, tok1_len, "aaa") ||
        tok_eq_ci(tok1_start, tok1_len, "user-role") ||
        tok_eq_ci(tok1_start, tok1_len, "hostname") ||
        tok_eq_ci(tok1_start, tok1_len, "ntp") ||
        tok_eq_ci(tok1_start, tok1_len, "snmp-server") ||
        tok_eq_ci(tok1_start, tok1_len, "backup") ||
        tok_eq_ci(tok1_start, tok1_len, "restore") ||
        /* spec 10 WRITE additions */
        tok_eq_ci(tok1_start, tok1_len, "ap-rename") ||
        tok_eq_ci(tok1_start, tok1_len, "ap-regroup") ||
        tok_eq_ci(tok1_start, tok1_len, "provision-ap") ||
        tok_eq_ci(tok1_start, tok1_len, "database") ||
        tok_eq_ci(tok1_start, tok1_len, "upgrade-profile") ||
        tok_eq_ci(tok1_start, tok1_len, "master-redundancy") ||
        tok_eq_ci(tok1_start, tok1_len, "papi-security") ||
        tok_eq_ci(tok1_start, tok1_len, "firewall") ||
        tok_eq_ci(tok1_start, tok1_len, "ids") ||
        tok_eq_ci(tok1_start, tok1_len, "wids")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "config command: %.*s",
                     (int)tok1_len, tok1_start);
        return CMD_WRITE;
    }

    /* No write/critical rule claimed this ArubaOS line: honestly
     * CMD_UNKNOWN rather than a guessed CMD_WRITE (spec section 3). */
    if (reason_buf && reason_buf_size > 0)
        snprintf(reason_buf, reason_buf_size, "unrecognised ArubaOS command: %.*s",
                 (int)tok1_len, tok1_start);
    return CMD_UNKNOWN;
}

/* ----- Per-segment PAN-OS classification ----- */

static CmdSafetyLevel classify_panos_segment(const char *seg, size_t seg_len,
                                               char *reason_buf, size_t reason_buf_size)
{
    const char *p = seg;
    const char *tok1_start, *tok2_start, *tok3_start;
    size_t tok1_len, tok2_len, tok3_len;

    (void)seg_len;

    if (!next_token(&p, &tok1_start, &tok1_len))
        return CMD_READ;

    /* --- Safe commands --- */
    if (tok_prefix_ci(tok1_start, tok1_len, "show") ||
        tok_eq_ci(tok1_start, tok1_len, "less") ||
        tok_eq_ci(tok1_start, tok1_len, "diff") ||
        tok_eq_ci(tok1_start, tok1_len, "find") ||
        tok_eq_ci(tok1_start, tok1_len, "ping") ||
        tok_eq_ci(tok1_start, tok1_len, "traceroute") ||
        tok_eq_ci(tok1_start, tok1_len, "nslookup") ||
        tok_eq_ci(tok1_start, tok1_len, "test") ||
        tok_eq_ci(tok1_start, tok1_len, "exit") ||
        tok_eq_ci(tok1_start, tok1_len, "quit") ||
        tok_eq_ci(tok1_start, tok1_len, "top") ||
        tok_eq_ci(tok1_start, tok1_len, "up") ||
        /* spec 11 SAFE additions */
        tok_eq_ci(tok1_start, tok1_len, "check"))
        return CMD_READ;

    /* set cli: output-format preference only, not a config change (F15) --
     * must be checked before the generic "set" -> WRITE rule below */
    if (tok_eq_ci(tok1_start, tok1_len, "set")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len)) {
            if (tok_eq_ci(tok2_start, tok2_len, "cli"))
                return CMD_READ;
            /* set deviceconfig system ip-address/netmask/default-gateway:
             * can strand the management session (F15) */
            if (tok_eq_ci(tok2_start, tok2_len, "deviceconfig")) {
                const char *p3 = p2;
                if (next_token(&p3, &tok3_start, &tok3_len) &&
                    tok_eq_ci(tok3_start, tok3_len, "system")) {
                    const char *scan = p3;
                    const char *ts;
                    size_t tl;
                    while (next_token(&scan, &ts, &tl)) {
                        if (tok_eq_ci(ts, tl, "ip-address") ||
                            tok_eq_ci(ts, tl, "netmask") ||
                            tok_eq_ci(ts, tl, "default-gateway")) {
                            if (reason_buf && reason_buf_size > 0)
                                snprintf(reason_buf, reason_buf_size,
                                         "set deviceconfig system %.*s: can strand management session",
                                         (int)tl, ts);
                            return CMD_CRITICAL;
                        }
                    }
                }
            }
        }
    }

    /* tail follow -> safe */
    if (tok_eq_ci(tok1_start, tok1_len, "tail")) {
        return CMD_READ;
    }

    /* scp export -> safe, scp import -> write */
    if (tok_eq_ci(tok1_start, tok1_len, "scp")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len)) {
            if (tok_eq_ci(tok2_start, tok2_len, "export"))
                return CMD_READ;
            if (tok_eq_ci(tok2_start, tok2_len, "import")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "scp import");
                return CMD_WRITE;
            }
        }
        return CMD_WRITE;
    }

    /* --- commit handling (most nuanced) --- */
    if (tok_eq_ci(tok1_start, tok1_len, "commit")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len)) {
            /* commit validate -> safe */
            if (tok_eq_ci(tok2_start, tok2_len, "validate"))
                return CMD_READ;
            /* commit force / commit partial -> critical */
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "commit: applies config changes");
            return CMD_CRITICAL;
        }
        /* bare "commit" -> critical */
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "commit: applies config changes");
        return CMD_CRITICAL;
    }
    /* commit-all -> critical */
    if (tok_prefix_ci(tok1_start, tok1_len, "commit-")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "commit-all: pushes config to devices");
        return CMD_CRITICAL;
    }

    /* --- Critical standalone --- */
    if (tok_eq_ci(tok1_start, tok1_len, "delete")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "delete: removes config objects");
        return CMD_CRITICAL;
    }
    if (tok_eq_ci(tok1_start, tok1_len, "rollback")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "rollback: reverts config");
        return CMD_CRITICAL;
    }

    /* load config / load named-configuration -> critical */
    if (tok_eq_ci(tok1_start, tok1_len, "load")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            (tok_eq_ci(tok2_start, tok2_len, "config") ||
             tok_eq_ci(tok2_start, tok2_len, "named-configuration"))) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "load %.*s: replaces running config",
                         (int)tok2_len, tok2_start);
            return CMD_CRITICAL;
        }
    }

    /* --- request subcommands --- */
    if (tok_eq_ci(tok1_start, tok1_len, "request")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len)) {
            /* request restart / request shutdown -> critical */
            if (tok_eq_ci(tok2_start, tok2_len, "restart") ||
                tok_eq_ci(tok2_start, tok2_len, "shutdown")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "request %.*s: system action",
                             (int)tok2_len, tok2_start);
                return CMD_CRITICAL;
            }
            /* request system -> check subcommand */
            if (tok_eq_ci(tok2_start, tok2_len, "system")) {
                const char *p3 = p2;
                if (next_token(&p3, &tok3_start, &tok3_len)) {
                    if (tok_prefix_ci(tok3_start, tok3_len, "private-data-reset")) {
                        if (reason_buf && reason_buf_size > 0)
                            snprintf(reason_buf, reason_buf_size, "request system private-data-reset");
                        return CMD_CRITICAL;
                    }
                    if (tok_eq_ci(tok3_start, tok3_len, "software")) {
                        /* request system software install -> critical, download -> write */
                        const char *p4 = p3;
                        const char *tok4_start;
                        size_t tok4_len;
                        if (next_token(&p4, &tok4_start, &tok4_len)) {
                            if (tok_eq_ci(tok4_start, tok4_len, "install")) {
                                if (reason_buf && reason_buf_size > 0)
                                    snprintf(reason_buf, reason_buf_size, "request system software install");
                                return CMD_CRITICAL;
                            }
                            if (tok_eq_ci(tok4_start, tok4_len, "download")) {
                                if (reason_buf && reason_buf_size > 0)
                                    snprintf(reason_buf, reason_buf_size, "request system software download");
                                return CMD_WRITE;
                            }
                        }
                    }
                }
            }
            /* request certificate delete -> critical, generate/import -> write */
            if (tok_eq_ci(tok2_start, tok2_len, "certificate")) {
                const char *p3 = p2;
                if (next_token(&p3, &tok3_start, &tok3_len)) {
                    if (tok_eq_ci(tok3_start, tok3_len, "delete")) {
                        if (reason_buf && reason_buf_size > 0)
                            snprintf(reason_buf, reason_buf_size, "request certificate delete");
                        return CMD_CRITICAL;
                    }
                    if (tok_eq_ci(tok3_start, tok3_len, "generate") ||
                        tok_eq_ci(tok3_start, tok3_len, "import")) {
                        if (reason_buf && reason_buf_size > 0)
                            snprintf(reason_buf, reason_buf_size, "request certificate %.*s",
                                     (int)tok3_len, tok3_start);
                        return CMD_WRITE;
                    }
                }
            }
            /* request license deactivate -> critical, info -> safe, activate/fetch -> write */
            if (tok_eq_ci(tok2_start, tok2_len, "license")) {
                const char *p3 = p2;
                if (next_token(&p3, &tok3_start, &tok3_len)) {
                    if (tok_eq_ci(tok3_start, tok3_len, "deactivate")) {
                        if (reason_buf && reason_buf_size > 0)
                            snprintf(reason_buf, reason_buf_size, "request license deactivate");
                        return CMD_CRITICAL;
                    }
                    if (tok_eq_ci(tok3_start, tok3_len, "info"))
                        return CMD_READ;
                    if (tok_eq_ci(tok3_start, tok3_len, "activate") ||
                        tok_eq_ci(tok3_start, tok3_len, "fetch")) {
                        if (reason_buf && reason_buf_size > 0)
                            snprintf(reason_buf, reason_buf_size, "request license %.*s",
                                     (int)tok3_len, tok3_start);
                        return CMD_WRITE;
                    }
                }
            }
            /* request content/anti-virus/wildfire upgrade install -> critical */
            if (tok_eq_ci(tok2_start, tok2_len, "content") ||
                tok_eq_ci(tok2_start, tok2_len, "anti-virus") ||
                tok_eq_ci(tok2_start, tok2_len, "wildfire")) {
                /* Check for "upgrade install" in remaining tokens */
                const char *scan = p2;
                const char *ts;
                size_t tl;
                while (next_token(&scan, &ts, &tl)) {
                    if (tok_eq_ci(ts, tl, "install")) {
                        if (reason_buf && reason_buf_size > 0)
                            snprintf(reason_buf, reason_buf_size, "request %.*s upgrade install",
                                     (int)tok2_len, tok2_start);
                        return CMD_CRITICAL;
                    }
                }
            }
            /* request high-availability / request ha state suspend */
            if (tok_prefix_ci(tok2_start, tok2_len, "high-availability") ||
                tok_eq_ci(tok2_start, tok2_len, "ha")) {
                const char *p3 = p2;
                if (next_token(&p3, &tok3_start, &tok3_len)) {
                    if (tok_eq_ci(tok3_start, tok3_len, "state") ||
                        tok_prefix_ci(tok3_start, tok3_len, "sync-to-remote")) {
                        if (reason_buf && reason_buf_size > 0)
                            snprintf(reason_buf, reason_buf_size, "request %.*s state: HA state change",
                                     (int)tok2_len, tok2_start);
                        return CMD_CRITICAL;
                    }
                }
            }
            /* request plugins <x> install: plugin install restarts services */
            if (tok_eq_ci(tok2_start, tok2_len, "plugins")) {
                const char *scan = p2;
                const char *ts;
                size_t tl;
                while (next_token(&scan, &ts, &tl)) {
                    if (tok_eq_ci(ts, tl, "install")) {
                        if (reason_buf && reason_buf_size > 0)
                            snprintf(reason_buf, reason_buf_size,
                                     "request plugins install: restarts services");
                        return CMD_CRITICAL;
                    }
                }
            }
            /* request global-protect-gateway client-logout: drops user sessions */
            if (tok_prefix_ci(tok2_start, tok2_len, "global-protect-gateway")) {
                const char *p3 = p2;
                if (next_token(&p3, &tok3_start, &tok3_len) &&
                    tok_eq_ci(tok3_start, tok3_len, "client-logout")) {
                    if (reason_buf && reason_buf_size > 0)
                        snprintf(reason_buf, reason_buf_size,
                                 "request global-protect-gateway client-logout");
                    return CMD_CRITICAL;
                }
            }
            /* request vpn ipsec-sa clear / ike-sa clear: drops VPN sessions */
            if (tok_eq_ci(tok2_start, tok2_len, "vpn")) {
                const char *p3 = p2;
                if (next_token(&p3, &tok3_start, &tok3_len) &&
                    (tok_eq_ci(tok3_start, tok3_len, "ipsec-sa") ||
                     tok_eq_ci(tok3_start, tok3_len, "ike-sa"))) {
                    const char *scan = p3;
                    const char *ts;
                    size_t tl;
                    while (next_token(&scan, &ts, &tl)) {
                        if (tok_eq_ci(ts, tl, "clear")) {
                            if (reason_buf && reason_buf_size > 0)
                                snprintf(reason_buf, reason_buf_size,
                                         "request vpn %.*s clear: drops VPN sessions",
                                         (int)tok3_len, tok3_start);
                            return CMD_CRITICAL;
                        }
                    }
                }
            }
            /* request support info -> safe */
            if (tok_eq_ci(tok2_start, tok2_len, "support")) {
                const char *p3 = p2;
                if (next_token(&p3, &tok3_start, &tok3_len) &&
                    tok_eq_ci(tok3_start, tok3_len, "info"))
                    return CMD_READ;
            }
        }
        /* Default request -> write */
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "request command");
        return CMD_WRITE;
    }

    /* --- clear subcommands --- */
    if (tok_eq_ci(tok1_start, tok1_len, "clear")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len)) {
            /* clear session all -> critical, clear session id/filter -> write */
            if (tok_eq_ci(tok2_start, tok2_len, "session")) {
                const char *p3 = p2;
                if (next_token(&p3, &tok3_start, &tok3_len)) {
                    if (tok_eq_ci(tok3_start, tok3_len, "all")) {
                        if (reason_buf && reason_buf_size > 0)
                            snprintf(reason_buf, reason_buf_size, "clear session all: drops all sessions");
                        return CMD_CRITICAL;
                    }
                }
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "clear session");
                return CMD_WRITE;
            }
            /* clear log -> critical */
            if (tok_eq_ci(tok2_start, tok2_len, "log")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "clear log: deletes logs");
                return CMD_CRITICAL;
            }
            /* clear dos-block-table -> critical */
            if (tok_eq_ci(tok2_start, tok2_len, "dos-block-table")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "clear dos-block-table");
                return CMD_CRITICAL;
            }
            /* clear counter / clear arp / clear mac / clear ndp -> write */
            if (tok_eq_ci(tok2_start, tok2_len, "counter") ||
                tok_eq_ci(tok2_start, tok2_len, "arp") ||
                tok_eq_ci(tok2_start, tok2_len, "mac") ||
                tok_eq_ci(tok2_start, tok2_len, "ndp")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "clear %.*s",
                             (int)tok2_len, tok2_start);
                return CMD_WRITE;
            }
        }
        /* Default clear -> write */
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "clear command");
        return CMD_WRITE;
    }

    /* --- debug critical / debug show (safe) --- */
    if (tok_eq_ci(tok1_start, tok1_len, "debug")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len)) {
            if (tok_eq_ci(tok2_start, tok2_len, "show"))
                return CMD_READ;
            if (tok_eq_ci(tok2_start, tok2_len, "software")) {
                const char *p3 = p2;
                if (next_token(&p3, &tok3_start, &tok3_len) &&
                    tok_eq_ci(tok3_start, tok3_len, "restart")) {
                    if (reason_buf && reason_buf_size > 0)
                        snprintf(reason_buf, reason_buf_size, "debug software restart");
                    return CMD_CRITICAL;
                }
            }
            if (tok_eq_ci(tok2_start, tok2_len, "dataplane")) {
                const char *p3 = p2;
                if (next_token(&p3, &tok3_start, &tok3_len) &&
                    tok_eq_ci(tok3_start, tok3_len, "reset")) {
                    if (reason_buf && reason_buf_size > 0)
                        snprintf(reason_buf, reason_buf_size, "debug dataplane reset");
                    return CMD_CRITICAL;
                }
            }
        }
    }

    /* --- Write commands --- */
    if (tok_eq_ci(tok1_start, tok1_len, "configure") ||
        tok_eq_ci(tok1_start, tok1_len, "set") ||
        tok_eq_ci(tok1_start, tok1_len, "edit") ||
        tok_eq_ci(tok1_start, tok1_len, "rename") ||
        tok_eq_ci(tok1_start, tok1_len, "copy") ||
        tok_eq_ci(tok1_start, tok1_len, "move") ||
        tok_eq_ci(tok1_start, tok1_len, "override") ||
        tok_eq_ci(tok1_start, tok1_len, "revert") ||
        tok_eq_ci(tok1_start, tok1_len, "import")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "config command: %.*s",
                     (int)tok1_len, tok1_start);
        return CMD_WRITE;
    }

    /* save config -> write */
    if (tok_eq_ci(tok1_start, tok1_len, "save")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "save config");
        return CMD_WRITE;
    }

    /* No write/critical rule claimed this PAN-OS line: honestly CMD_UNKNOWN
     * rather than a guessed CMD_WRITE (spec section 3). */
    if (reason_buf && reason_buf_size > 0)
        snprintf(reason_buf, reason_buf_size, "unrecognised PAN-OS command: %.*s",
                 (int)tok1_len, tok1_start);
    return CMD_UNKNOWN;
}

/* ----- Per-segment HP ProCurve / ProVision classification ----- */

static CmdSafetyLevel classify_hp_procurve_segment(const char *seg, size_t seg_len,
                                                     char *reason_buf, size_t reason_buf_size)
{
    const char *p = seg;
    const char *tok1_start, *tok2_start, *tok3_start;
    size_t tok1_len, tok2_len, tok3_len;

    (void)seg_len;

    if (!next_token(&p, &tok1_start, &tok1_len))
        return CMD_READ;

    /* --- Safe commands --- */
    if (tok_prefix_ci(tok1_start, tok1_len, "show") ||
        tok_eq_ci(tok1_start, tok1_len, "ping") ||
        tok_eq_ci(tok1_start, tok1_len, "traceroute") ||
        tok_eq_ci(tok1_start, tok1_len, "dir") ||
        tok_eq_ci(tok1_start, tok1_len, "menu") ||
        tok_eq_ci(tok1_start, tok1_len, "getmib") ||
        tok_eq_ci(tok1_start, tok1_len, "walkmib") ||
        tok_eq_ci(tok1_start, tok1_len, "exit") ||
        tok_eq_ci(tok1_start, tok1_len, "end") ||
        tok_eq_ci(tok1_start, tok1_len, "logout") ||
        tok_eq_ci(tok1_start, tok1_len, "page") ||
        tok_eq_ci(tok1_start, tok1_len, "terminal"))
        return CMD_READ;

    /* --- Critical standalone --- */
    if (tok_eq_ci(tok1_start, tok1_len, "reload") ||
        tok_eq_ci(tok1_start, tok1_len, "boot") ||
        tok_eq_ci(tok1_start, tok1_len, "factory-reset")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "%.*s: reboot / image change / full wipe",
                     (int)tok1_len, tok1_start);
        return CMD_CRITICAL;
    }

    /* erase startup-config / erase all zeroize / erase flash.
     * ProCurve spells the flash target without a colon ("erase flash"), so the
     * device-filesystem token test does not apply -- and every erase form on
     * this platform wipes config or flash, so the bare verb is critical. */
    if (tok_eq_ci(tok1_start, tok1_len, "erase")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "erase: config or flash wipe");
        return CMD_CRITICAL;
    }

    /* delete <file>: file removal on flash */
    if (tok_eq_ci(tok1_start, tok1_len, "delete")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len)) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "delete: file removal on flash");
            return CMD_CRITICAL;
        }
    }

    /* copy tftp|xmodem|usb <dst>: imports a config/image (critical);
     * copy <src> tftp: exports (write, spec WRITE list) */
    if (tok_eq_ci(tok1_start, tok1_len, "copy")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len)) {
            if (tok_eq_ci(tok2_start, tok2_len, "tftp") ||
                tok_eq_ci(tok2_start, tok2_len, "xmodem") ||
                tok_eq_ci(tok2_start, tok2_len, "usb")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size,
                             "copy %.*s: imports config/image", (int)tok2_len, tok2_start);
                return CMD_CRITICAL;
            }
        }
        const char *scan = p;
        const char *ts, *last_start = NULL;
        size_t tl, last_len = 0;
        while (next_token(&scan, &ts, &tl)) {
            last_start = ts;
            last_len = tl;
        }
        if (last_start && tok_eq_ci(last_start, last_len, "tftp")) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "copy to tftp: export");
            return CMD_WRITE;
        }
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "copy command");
        return CMD_WRITE;
    }

    /* password clear: removes the manager password */
    if (tok_eq_ci(tok1_start, tok1_len, "password")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_eq_ci(tok2_start, tok2_len, "clear")) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "password clear: removes manager password");
            return CMD_CRITICAL;
        }
    }

    /* no vlan / interface / ip routing / spanning-tree / router /
     * password / aaa / snmp-server */
    if (tok_eq_ci(tok1_start, tok1_len, "no")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len)) {
            if (tok_eq_ci(tok2_start, tok2_len, "vlan") ||
                tok_eq_ci(tok2_start, tok2_len, "interface") ||
                tok_eq_ci(tok2_start, tok2_len, "spanning-tree") ||
                tok_eq_ci(tok2_start, tok2_len, "router") ||
                tok_eq_ci(tok2_start, tok2_len, "password") ||
                tok_eq_ci(tok2_start, tok2_len, "aaa") ||
                tok_eq_ci(tok2_start, tok2_len, "snmp-server")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "no %.*s: traffic drop / lock-out",
                             (int)tok2_len, tok2_start);
                return CMD_CRITICAL;
            }
            if (tok_eq_ci(tok2_start, tok2_len, "ip")) {
                const char *p3 = p2;
                if (next_token(&p3, &tok3_start, &tok3_len) &&
                    tok_eq_ci(tok3_start, tok3_len, "routing")) {
                    if (reason_buf && reason_buf_size > 0)
                        snprintf(reason_buf, reason_buf_size, "no ip routing: traffic drop");
                    return CMD_CRITICAL;
                }
            }
        }
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "no (negation): modifies config");
        return CMD_WRITE;
    }

    /* interface <x> disable: verb-anywhere scan (port down) */
    if (tok_eq_ci(tok1_start, tok1_len, "interface")) {
        if (seg_has_token_ci(p, (size_t)((seg + seg_len) - p), "disable")) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "interface disable: port down");
            return CMD_CRITICAL;
        }
    }

    /* --- Write commands --- */
    if (tok_eq_ci(tok1_start, tok1_len, "configure") ||
        tok_eq_ci(tok1_start, tok1_len, "write") ||
        tok_eq_ci(tok1_start, tok1_len, "vlan") ||
        tok_eq_ci(tok1_start, tok1_len, "interface") ||
        tok_eq_ci(tok1_start, tok1_len, "trunk") ||
        tok_eq_ci(tok1_start, tok1_len, "ip") ||
        tok_eq_ci(tok1_start, tok1_len, "hostname") ||
        tok_eq_ci(tok1_start, tok1_len, "snmp-server") ||
        tok_eq_ci(tok1_start, tok1_len, "setmib") ||
        tok_eq_ci(tok1_start, tok1_len, "aaa") ||
        tok_eq_ci(tok1_start, tok1_len, "radius-server") ||
        tok_eq_ci(tok1_start, tok1_len, "tacacs-server") ||
        tok_eq_ci(tok1_start, tok1_len, "spanning-tree") ||
        tok_eq_ci(tok1_start, tok1_len, "password") ||
        tok_eq_ci(tok1_start, tok1_len, "time") ||
        tok_eq_ci(tok1_start, tok1_len, "sntp") ||
        tok_eq_ci(tok1_start, tok1_len, "logging") ||
        tok_eq_ci(tok1_start, tok1_len, "qos") ||
        tok_eq_ci(tok1_start, tok1_len, "lldp") ||
        tok_eq_ci(tok1_start, tok1_len, "stack") ||
        tok_eq_ci(tok1_start, tok1_len, "kill")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "config command: %.*s",
                     (int)tok1_len, tok1_start);
        return CMD_WRITE;
    }

    /* No write/critical rule claimed this ProCurve line: honestly
     * CMD_UNKNOWN rather than a guessed CMD_WRITE (spec section 3). */
    if (reason_buf && reason_buf_size > 0)
        snprintf(reason_buf, reason_buf_size, "unrecognised ProCurve command: %.*s",
                 (int)tok1_len, tok1_start);
    return CMD_UNKNOWN;
}

/* ----- Per-segment HPE Comware 5/7 (H3C) classification ----- */

static CmdSafetyLevel classify_hp_comware_segment(const char *seg, size_t seg_len,
                                                    char *reason_buf, size_t reason_buf_size)
{
    const char *p = seg;
    const char *tok1_start, *tok2_start, *tok3_start;
    size_t tok1_len, tok2_len, tok3_len;

    (void)seg_len;

    if (!next_token(&p, &tok1_start, &tok1_len))
        return CMD_READ;

    /* --- Safe commands: display, ping, tracert, ... --- */
    if (tok_prefix_ci(tok1_start, tok1_len, "display") ||
        tok_eq_ci(tok1_start, tok1_len, "ping") ||
        tok_eq_ci(tok1_start, tok1_len, "tracert") ||
        tok_eq_ci(tok1_start, tok1_len, "dir") ||
        tok_eq_ci(tok1_start, tok1_len, "more") ||
        tok_eq_ci(tok1_start, tok1_len, "quit") ||
        tok_eq_ci(tok1_start, tok1_len, "return") ||
        tok_eq_ci(tok1_start, tok1_len, "terminal") ||
        tok_eq_ci(tok1_start, tok1_len, "screen-length"))
        return CMD_READ;

    /* --- Critical: reboot / schedule reboot --- */
    if (tok_eq_ci(tok1_start, tok1_len, "reboot")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "reboot: device reboot");
        return CMD_CRITICAL;
    }
    if (tok_eq_ci(tok1_start, tok1_len, "schedule")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_eq_ci(tok2_start, tok2_len, "reboot")) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "schedule reboot: delayed device reboot");
            return CMD_CRITICAL;
        }
    }
    /* reset saved-configuration */
    if (tok_eq_ci(tok1_start, tok1_len, "reset")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len)) {
            if (tok_eq_ci(tok2_start, tok2_len, "saved-configuration")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "reset saved-configuration: erases startup config");
                return CMD_CRITICAL;
            }
            /* reset bgp / ospf / ip routing-table / session -> critical
             * (adjacency / session reset) */
            if (tok_eq_ci(tok2_start, tok2_len, "bgp") ||
                tok_eq_ci(tok2_start, tok2_len, "ospf") ||
                tok_eq_ci(tok2_start, tok2_len, "session")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "reset %.*s: resets adjacency/session",
                             (int)tok2_len, tok2_start);
                return CMD_CRITICAL;
            }
            if (tok_eq_ci(tok2_start, tok2_len, "ip")) {
                const char *p3 = p2;
                if (next_token(&p3, &tok3_start, &tok3_len) &&
                    tok_prefix_ci(tok3_start, tok3_len, "routing-table")) {
                    if (reason_buf && reason_buf_size > 0)
                        snprintf(reason_buf, reason_buf_size, "reset ip routing-table");
                    return CMD_CRITICAL;
                }
            }
            /* reset counters / reset logbuffer -> write (spec WRITE list) */
            if (tok_eq_ci(tok2_start, tok2_len, "counters") ||
                tok_eq_ci(tok2_start, tok2_len, "logbuffer")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "reset %.*s",
                             (int)tok2_len, tok2_start);
                return CMD_WRITE;
            }
        }
    }
    /* restore factory-default */
    if (tok_eq_ci(tok1_start, tok1_len, "restore")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_prefix_ci(tok2_start, tok2_len, "factory")) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "restore factory-default: full wipe");
            return CMD_CRITICAL;
        }
    }
    /* delete with /unreserved or a device-fs token; format */
    if (tok_eq_ci(tok1_start, tok1_len, "delete")) {
        const char *scan = p;
        const char *ts;
        size_t tl;
        while (next_token(&scan, &ts, &tl)) {
            if (tok_eq_ci(ts, tl, "/unreserved") || is_device_fs_token(ts, tl)) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "delete: permanent file delete");
                return CMD_CRITICAL;
            }
        }
    }
    if (tok_eq_ci(tok1_start, tok1_len, "format")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "format: filesystem format");
        return CMD_CRITICAL;
    }
    /* boot-loader file; startup saved-configuration */
    if (tok_eq_ci(tok1_start, tok1_len, "boot-loader")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_eq_ci(tok2_start, tok2_len, "file")) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "boot-loader file: next-boot image");
            return CMD_CRITICAL;
        }
    }
    if (tok_eq_ci(tok1_start, tok1_len, "startup")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_eq_ci(tok2_start, tok2_len, "saved-configuration")) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "startup saved-configuration: next-boot config");
            return CMD_CRITICAL;
        }
    }
    /* patch install; install activate/commit */
    if (tok_eq_ci(tok1_start, tok1_len, "patch")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_eq_ci(tok2_start, tok2_len, "install")) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "patch install: image install");
            return CMD_CRITICAL;
        }
    }
    if (tok_eq_ci(tok1_start, tok1_len, "install")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            (tok_eq_ci(tok2_start, tok2_len, "activate") ||
             tok_eq_ci(tok2_start, tok2_len, "commit"))) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "install %.*s: image install",
                         (int)tok2_len, tok2_start);
            return CMD_CRITICAL;
        }
    }
    /* irf member <n> renumber */
    if (tok_eq_ci(tok1_start, tok1_len, "irf")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_eq_ci(tok2_start, tok2_len, "member")) {
            if (seg_has_token_ci(p2, (size_t)((seg + seg_len) - p2), "renumber")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "irf member renumber: reboots the member");
                return CMD_CRITICAL;
            }
        }
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "irf-port: config command");
        return CMD_WRITE;
    }
    /* shutdown: interface down */
    if (tok_eq_ci(tok1_start, tok1_len, "shutdown")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "shutdown: interface down");
        return CMD_CRITICAL;
    }
    /* _cmdline-mode / xtd-cli-mode: escapes to the hidden shell */
    if (tok_eq_ci(tok1_start, tok1_len, "_cmdline-mode") ||
        tok_eq_ci(tok1_start, tok1_len, "xtd-cli-mode")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "%.*s: escapes to the hidden shell",
                     (int)tok1_len, tok1_start);
        return CMD_CRITICAL;
    }

    /* --- undo: negation prefix --- */
    if (tok_eq_ci(tok1_start, tok1_len, "undo")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len)) {
            if (tok_eq_ci(tok2_start, tok2_len, "interface") ||
                tok_eq_ci(tok2_start, tok2_len, "vlan") ||
                tok_eq_ci(tok2_start, tok2_len, "local-user") ||
                tok_eq_ci(tok2_start, tok2_len, "ospf") ||
                tok_eq_ci(tok2_start, tok2_len, "bgp") ||
                tok_eq_ci(tok2_start, tok2_len, "irf") ||
                tok_eq_ci(tok2_start, tok2_len, "stp") ||
                tok_eq_ci(tok2_start, tok2_len, "acl") ||
                tok_eq_ci(tok2_start, tok2_len, "security-policy") ||
                tok_eq_ci(tok2_start, tok2_len, "nat")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "undo %.*s: removes config block",
                             (int)tok2_len, tok2_start);
                return CMD_CRITICAL;
            }
            if (tok_eq_ci(tok2_start, tok2_len, "ip")) {
                const char *p3 = p2;
                if (next_token(&p3, &tok3_start, &tok3_len) &&
                    tok_prefix_ci(tok3_start, tok3_len, "route-static")) {
                    if (reason_buf && reason_buf_size > 0)
                        snprintf(reason_buf, reason_buf_size, "undo ip route-static: removes static route");
                    return CMD_CRITICAL;
                }
            }
        }
        /* undo <anything not listed above> -> write */
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "undo (negation): modifies config");
        return CMD_WRITE;
    }

    /* --- Write commands --- */
    if (tok_eq_ci(tok1_start, tok1_len, "system-view") ||
        tok_eq_ci(tok1_start, tok1_len, "save") ||
        tok_eq_ci(tok1_start, tok1_len, "interface") ||
        tok_eq_ci(tok1_start, tok1_len, "vlan") ||
        tok_eq_ci(tok1_start, tok1_len, "ip") ||
        tok_eq_ci(tok1_start, tok1_len, "acl") ||
        tok_eq_ci(tok1_start, tok1_len, "ospf") ||
        tok_eq_ci(tok1_start, tok1_len, "bgp") ||
        tok_eq_ci(tok1_start, tok1_len, "stp") ||
        tok_eq_ci(tok1_start, tok1_len, "sysname") ||
        tok_eq_ci(tok1_start, tok1_len, "local-user") ||
        tok_eq_ci(tok1_start, tok1_len, "nat") ||
        tok_eq_ci(tok1_start, tok1_len, "security-zone") ||
        tok_eq_ci(tok1_start, tok1_len, "security-policy") ||
        tok_eq_ci(tok1_start, tok1_len, "radius") ||
        tok_eq_ci(tok1_start, tok1_len, "hwtacacs") ||
        tok_eq_ci(tok1_start, tok1_len, "snmp-agent") ||
        tok_eq_ci(tok1_start, tok1_len, "info-center") ||
        tok_eq_ci(tok1_start, tok1_len, "clock") ||
        tok_eq_ci(tok1_start, tok1_len, "ntp-service") ||
        tok_eq_ci(tok1_start, tok1_len, "irf-port") ||
        tok_eq_ci(tok1_start, tok1_len, "qos") ||
        tok_eq_ci(tok1_start, tok1_len, "port") ||
        tok_eq_ci(tok1_start, tok1_len, "lldp") ||
        tok_eq_ci(tok1_start, tok1_len, "poe") ||
        tok_eq_ci(tok1_start, tok1_len, "debugging")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "config command: %.*s",
                     (int)tok1_len, tok1_start);
        return CMD_WRITE;
    }

    /* No write/critical rule claimed this Comware line: honestly
     * CMD_UNKNOWN rather than a guessed CMD_WRITE (spec section 3). */
    if (reason_buf && reason_buf_size > 0)
        snprintf(reason_buf, reason_buf_size, "unrecognised Comware command: %.*s",
                 (int)tok1_len, tok1_start);
    return CMD_UNKNOWN;
}

/* ----- Per-segment Juniper Junos classification ----- */

static CmdSafetyLevel classify_junos_segment(const char *seg, size_t seg_len,
                                               char *reason_buf, size_t reason_buf_size)
{
    const char *p = seg;
    const char *tok1_start, *tok2_start, *tok3_start;
    size_t tok1_len, tok2_len, tok3_len;

    (void)seg_len;

    if (!next_token(&p, &tok1_start, &tok1_len))
        return CMD_READ;

    /* --- Safe commands --- */
    if (tok_prefix_ci(tok1_start, tok1_len, "show") ||
        tok_eq_ci(tok1_start, tok1_len, "ping") ||
        tok_eq_ci(tok1_start, tok1_len, "traceroute") ||
        tok_eq_ci(tok1_start, tok1_len, "help") ||
        tok_eq_ci(tok1_start, tok1_len, "exit") ||
        tok_eq_ci(tok1_start, tok1_len, "quit") ||
        tok_eq_ci(tok1_start, tok1_len, "top") ||
        tok_eq_ci(tok1_start, tok1_len, "up") ||
        tok_eq_ci(tok1_start, tok1_len, "compare"))
        return CMD_READ;

    /* run show / monitor traffic / monitor interface */
    if (tok_eq_ci(tok1_start, tok1_len, "run")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_prefix_ci(tok2_start, tok2_len, "show"))
            return CMD_READ;
    }
    if (tok_eq_ci(tok1_start, tok1_len, "monitor")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            (tok_eq_ci(tok2_start, tok2_len, "traffic") ||
             tok_eq_ci(tok2_start, tok2_len, "interface")))
            return CMD_READ;
    }
    /* file show / file list / file compare (safe); file copy / file
     * archive (write); file delete (critical) */
    if (tok_eq_ci(tok1_start, tok1_len, "file")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len)) {
            if (tok_eq_ci(tok2_start, tok2_len, "show") ||
                tok_eq_ci(tok2_start, tok2_len, "list") ||
                tok_eq_ci(tok2_start, tok2_len, "compare"))
                return CMD_READ;
            if (tok_eq_ci(tok2_start, tok2_len, "delete")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "file delete: file removal");
                return CMD_CRITICAL;
            }
            if (tok_eq_ci(tok2_start, tok2_len, "copy") ||
                tok_eq_ci(tok2_start, tok2_len, "archive")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "file %.*s", (int)tok2_len, tok2_start);
                return CMD_WRITE;
            }
        }
    }
    /* request support information -> safe */
    if (tok_eq_ci(tok1_start, tok1_len, "request")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_eq_ci(tok2_start, tok2_len, "support")) {
            const char *p3 = p2;
            if (next_token(&p3, &tok3_start, &tok3_len) &&
                tok_prefix_ci(tok3_start, tok3_len, "information"))
                return CMD_READ;
        }
        /* request system reboot / halt / power-off / zeroize /
         * software add / partition; request chassis cluster failover.
         * Rescan from the segment start (p2 above may already have
         * advanced past the first token). */
        const char *p2b = p;
        if (next_token(&p2b, &tok2_start, &tok2_len)) {
            if (tok_eq_ci(tok2_start, tok2_len, "system")) {
                const char *p3 = p2b;
                /* "request system" alone has no third word to read */
                int has3 = next_token(&p3, &tok3_start, &tok3_len);
                if (has3 &&
                    (tok_eq_ci(tok3_start, tok3_len, "reboot") ||
                     tok_eq_ci(tok3_start, tok3_len, "halt") ||
                     tok_eq_ci(tok3_start, tok3_len, "power-off") ||
                     tok_eq_ci(tok3_start, tok3_len, "zeroize") ||
                     tok_prefix_ci(tok3_start, tok3_len, "software") ||
                     tok_eq_ci(tok3_start, tok3_len, "partition"))) {
                    if (reason_buf && reason_buf_size > 0)
                        snprintf(reason_buf, reason_buf_size, "request system %.*s",
                                 (int)tok3_len, tok3_start);
                    return CMD_CRITICAL;
                }
                if (has3 && (tok_eq_ci(tok3_start, tok3_len, "snapshot") ||
                             tok_prefix_ci(tok3_start, tok3_len, "license"))) {
                    if (reason_buf && reason_buf_size > 0)
                        snprintf(reason_buf, reason_buf_size, "request system %.*s",
                                 (int)tok3_len, tok3_start);
                    return CMD_WRITE;
                }
            }
            if (tok_eq_ci(tok2_start, tok2_len, "chassis")) {
                const char *p3 = p2b;
                if (next_token(&p3, &tok3_start, &tok3_len) &&
                    tok_eq_ci(tok3_start, tok3_len, "cluster")) {
                    if (seg_has_token_ci(p3, (size_t)((seg + seg_len) - p3), "failover")) {
                        if (reason_buf && reason_buf_size > 0)
                            snprintf(reason_buf, reason_buf_size,
                                     "request chassis cluster failover: HA failover");
                        return CMD_CRITICAL;
                    }
                }
            }
        }
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "request command");
        return CMD_WRITE;
    }
    /* restart routing / restart <daemon> */
    if (tok_eq_ci(tok1_start, tok1_len, "restart")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "restart: daemon restart");
        return CMD_CRITICAL;
    }
    /* clear bgp neighbor / clear ospf neighbor / clear isis adjacency /
     * clear security flow session all / clear system commit; clear
     * interfaces statistics / clear log / clear arp (write, unlisted) */
    if (tok_eq_ci(tok1_start, tok1_len, "clear")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len)) {
            if (tok_eq_ci(tok2_start, tok2_len, "bgp") ||
                tok_eq_ci(tok2_start, tok2_len, "ospf") ||
                tok_eq_ci(tok2_start, tok2_len, "isis")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "clear %.*s: resets adjacency",
                             (int)tok2_len, tok2_start);
                return CMD_CRITICAL;
            }
            if (tok_eq_ci(tok2_start, tok2_len, "security")) {
                if (seg_has_token_ci(p2, (size_t)((seg + seg_len) - p2), "session")) {
                    if (reason_buf && reason_buf_size > 0)
                        snprintf(reason_buf, reason_buf_size, "clear security flow session: drops sessions");
                    return CMD_CRITICAL;
                }
            }
            if (tok_eq_ci(tok2_start, tok2_len, "system")) {
                const char *p3 = p2;
                if (next_token(&p3, &tok3_start, &tok3_len) &&
                    tok_eq_ci(tok3_start, tok3_len, "commit")) {
                    if (reason_buf && reason_buf_size > 0)
                        snprintf(reason_buf, reason_buf_size, "clear system commit");
                    return CMD_CRITICAL;
                }
            }
            if (tok_eq_ci(tok2_start, tok2_len, "interfaces") ||
                tok_eq_ci(tok2_start, tok2_len, "log") ||
                tok_eq_ci(tok2_start, tok2_len, "arp")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "clear %.*s",
                             (int)tok2_len, tok2_start);
                return CMD_WRITE;
            }
        }
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "clear command");
        return CMD_WRITE;
    }
    /* start shell: escapes to the FreeBSD shell */
    if (tok_eq_ci(tok1_start, tok1_len, "start")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_eq_ci(tok2_start, tok2_len, "shell")) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "start shell: escapes to the FreeBSD shell");
            return CMD_CRITICAL;
        }
    }
    /* test policy -> safe */
    if (tok_eq_ci(tok1_start, tok1_len, "test")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_eq_ci(tok2_start, tok2_len, "policy"))
            return CMD_READ;
    }
    /* commit: applies the candidate config (critical); commit check
     * stays safe; commit confirmed is the safer auto-reverting form
     * (write) */
    if (tok_eq_ci(tok1_start, tok1_len, "commit")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len)) {
            if (tok_eq_ci(tok2_start, tok2_len, "check"))
                return CMD_READ;
            if (tok_eq_ci(tok2_start, tok2_len, "confirmed")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "commit confirmed: auto-reverting apply");
                return CMD_WRITE;
            }
            /* commit and-quit / synchronize / force / at -> critical */
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "commit %.*s: applies candidate config",
                         (int)tok2_len, tok2_start);
            return CMD_CRITICAL;
        }
        /* bare commit -> critical */
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "commit: applies candidate config");
        return CMD_CRITICAL;
    }
    /* load override / replace / factory-default -> critical;
     * load merge / set / patch -> write */
    if (tok_eq_ci(tok1_start, tok1_len, "load")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len)) {
            if (tok_eq_ci(tok2_start, tok2_len, "override") ||
                tok_eq_ci(tok2_start, tok2_len, "replace") ||
                tok_prefix_ci(tok2_start, tok2_len, "factory-default")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "load %.*s: replaces the whole config",
                             (int)tok2_len, tok2_start);
                return CMD_CRITICAL;
            }
            if (tok_eq_ci(tok2_start, tok2_len, "merge") ||
                tok_eq_ci(tok2_start, tok2_len, "set") ||
                tok_eq_ci(tok2_start, tok2_len, "patch")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "load %.*s", (int)tok2_len, tok2_start);
                return CMD_WRITE;
            }
        }
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "load command");
        return CMD_WRITE;
    }
    /* delete (config mode -- removes a hierarchy) */
    if (tok_eq_ci(tok1_start, tok1_len, "delete")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "delete: removes a config hierarchy");
        return CMD_CRITICAL;
    }

    /* --- Write commands --- */
    if (tok_eq_ci(tok1_start, tok1_len, "configure") ||
        tok_eq_ci(tok1_start, tok1_len, "edit") ||
        tok_eq_ci(tok1_start, tok1_len, "set") ||
        tok_eq_ci(tok1_start, tok1_len, "deactivate") ||
        tok_eq_ci(tok1_start, tok1_len, "activate") ||
        tok_eq_ci(tok1_start, tok1_len, "rename") ||
        tok_eq_ci(tok1_start, tok1_len, "copy") ||
        tok_eq_ci(tok1_start, tok1_len, "insert") ||
        tok_eq_ci(tok1_start, tok1_len, "annotate") ||
        tok_eq_ci(tok1_start, tok1_len, "replace") ||
        tok_eq_ci(tok1_start, tok1_len, "save") ||
        tok_eq_ci(tok1_start, tok1_len, "rollback") ||
        tok_eq_ci(tok1_start, tok1_len, "op")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "config command: %.*s",
                     (int)tok1_len, tok1_start);
        return CMD_WRITE;
    }

    /* No write/critical rule claimed this Junos line: honestly CMD_UNKNOWN
     * rather than a guessed CMD_WRITE (spec section 3). */
    if (reason_buf && reason_buf_size > 0)
        snprintf(reason_buf, reason_buf_size, "unrecognised Junos command: %.*s",
                 (int)tok1_len, tok1_start);
    return CMD_UNKNOWN;
}

/* ----- Per-segment Fortinet FortiOS classification ----- */

static CmdSafetyLevel classify_fortios_segment(const char *seg, size_t seg_len,
                                                 char *reason_buf, size_t reason_buf_size)
{
    const char *p = seg;
    const char *tok1_start, *tok2_start, *tok3_start;
    size_t tok1_len, tok2_len, tok3_len;

    (void)seg_len;
    (void)tok3_start;
    (void)tok3_len;

    if (!next_token(&p, &tok1_start, &tok1_len))
        return CMD_READ;

    /* --- Safe commands --- */
    if (tok_eq_ci(tok1_start, tok1_len, "get") ||
        tok_eq_ci(tok1_start, tok1_len, "show") ||
        tok_eq_ci(tok1_start, tok1_len, "end") ||
        tok_eq_ci(tok1_start, tok1_len, "next") ||
        tok_eq_ci(tok1_start, tok1_len, "abort") ||
        tok_eq_ci(tok1_start, tok1_len, "exit"))
        return CMD_READ;

    /* execute: mostly safe (ping/traceroute/telnet/ssh/time) or write
     * (backup config / update-now / date <value> / ha manage / cli),
     * with several critical destructive subcommands */
    if (tok_eq_ci(tok1_start, tok1_len, "execute")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len)) {
            if (tok_eq_ci(tok2_start, tok2_len, "ping") ||
                tok_eq_ci(tok2_start, tok2_len, "traceroute") ||
                tok_eq_ci(tok2_start, tok2_len, "telnet") ||
                tok_eq_ci(tok2_start, tok2_len, "ssh") ||
                tok_eq_ci(tok2_start, tok2_len, "time"))
                return CMD_READ;
            if (tok_eq_ci(tok2_start, tok2_len, "factoryreset") ||
                tok_eq_ci(tok2_start, tok2_len, "factoryreset2") ||
                tok_eq_ci(tok2_start, tok2_len, "erase-disk") ||
                tok_eq_ci(tok2_start, tok2_len, "formatlogdisk") ||
                tok_eq_ci(tok2_start, tok2_len, "reboot") ||
                tok_eq_ci(tok2_start, tok2_len, "shutdown") ||
                tok_eq_ci(tok2_start, tok2_len, "disconnect-admin-session")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "execute %.*s",
                             (int)tok2_len, tok2_start);
                return CMD_CRITICAL;
            }
            if (tok_eq_ci(tok2_start, tok2_len, "restore")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size,
                             "execute restore: config/image replacement");
                return CMD_CRITICAL;
            }
            if (tok_eq_ci(tok2_start, tok2_len, "ha")) {
                const char *scan = p2;
                const char *ts;
                size_t tl;
                while (next_token(&scan, &ts, &tl)) {
                    if (tok_eq_ci(ts, tl, "failover") || tok_eq_ci(ts, tl, "synchronize")) {
                        if (reason_buf && reason_buf_size > 0)
                            snprintf(reason_buf, reason_buf_size, "execute ha: HA state change");
                        return CMD_CRITICAL;
                    }
                    if (tok_eq_ci(ts, tl, "manage")) {
                        if (reason_buf && reason_buf_size > 0)
                            snprintf(reason_buf, reason_buf_size, "execute ha manage");
                        return CMD_WRITE;
                    }
                }
            }
            if (tok_eq_ci(tok2_start, tok2_len, "log")) {
                if (seg_has_token_ci(p2, (size_t)((seg + seg_len) - p2), "delete-all")) {
                    if (reason_buf && reason_buf_size > 0)
                        snprintf(reason_buf, reason_buf_size, "execute log delete-all: log destruction");
                    return CMD_CRITICAL;
                }
            }
            if (tok_eq_ci(tok2_start, tok2_len, "router")) {
                if (seg_has_token_ci(p2, (size_t)((seg + seg_len) - p2), "clear")) {
                    if (reason_buf && reason_buf_size > 0)
                        snprintf(reason_buf, reason_buf_size,
                                 "execute router clear: resets routing adjacency");
                    return CMD_CRITICAL;
                }
            }
            if (tok_eq_ci(tok2_start, tok2_len, "backup") ||
                tok_eq_ci(tok2_start, tok2_len, "update-now") ||
                tok_eq_ci(tok2_start, tok2_len, "date") ||
                tok_eq_ci(tok2_start, tok2_len, "cli")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "execute %.*s",
                             (int)tok2_len, tok2_start);
                return CMD_WRITE;
            }
        }
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "execute command");
        return CMD_WRITE;
    }

    /* diagnose: mostly write, several critical/safe subcommands */
    if (tok_eq_ci(tok1_start, tok1_len, "diagnose")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len)) {
            if (tok_eq_ci(tok2_start, tok2_len, "sys")) {
                const char *scan = p2;
                const char *ts;
                size_t tl;
                while (next_token(&scan, &ts, &tl)) {
                    if (tok_eq_ci(ts, tl, "top")) return CMD_READ;
                    if (tok_eq_ci(ts, tl, "kill")) {
                        if (reason_buf && reason_buf_size > 0)
                            snprintf(reason_buf, reason_buf_size, "diagnose sys kill: process kill");
                        return CMD_CRITICAL;
                    }
                    if (tok_eq_ci(ts, tl, "flash")) {
                        if (seg_has_token_ci(scan, (size_t)((seg + seg_len) - scan), "format")) {
                            if (reason_buf && reason_buf_size > 0)
                                snprintf(reason_buf, reason_buf_size, "diagnose sys flash format");
                            return CMD_CRITICAL;
                        }
                    }
                }
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "diagnose sys");
                return CMD_WRITE;
            }
            if (tok_eq_ci(tok2_start, tok2_len, "debug"))
                return CMD_READ;
            if (tok_eq_ci(tok2_start, tok2_len, "sniffer")) {
                if (seg_has_token_ci(p2, (size_t)((seg + seg_len) - p2), "packet"))
                    return CMD_READ;
            }
            if (tok_eq_ci(tok2_start, tok2_len, "hardware")) {
                if (seg_has_token_ci(p2, (size_t)((seg + seg_len) - p2), "test")) {
                    if (reason_buf && reason_buf_size > 0)
                        snprintf(reason_buf, reason_buf_size, "diagnose hardware test");
                    return CMD_CRITICAL;
                }
            }
            if (tok_eq_ci(tok2_start, tok2_len, "vpn")) {
                if (seg_has_token_ci(p2, (size_t)((seg + seg_len) - p2), "down")) {
                    if (reason_buf && reason_buf_size > 0)
                        snprintf(reason_buf, reason_buf_size, "diagnose vpn tunnel down: VPN drop");
                    return CMD_CRITICAL;
                }
            }
        }
        /* diagnose (default) -> write */
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "diagnose command");
        return CMD_WRITE;
    }

    /* purge: deletes every entry in the current table */
    if (tok_eq_ci(tok1_start, tok1_len, "purge")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "purge: deletes every entry in the table");
        return CMD_CRITICAL;
    }
    /* delete: removes an object inside a config table */
    if (tok_eq_ci(tok1_start, tok1_len, "delete")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "delete: removes a config object");
        return CMD_CRITICAL;
    }

    /* --- Write commands --- */
    if (tok_eq_ci(tok1_start, tok1_len, "config") ||
        tok_eq_ci(tok1_start, tok1_len, "edit") ||
        tok_eq_ci(tok1_start, tok1_len, "set") ||
        tok_eq_ci(tok1_start, tok1_len, "unset") ||
        tok_eq_ci(tok1_start, tok1_len, "append") ||
        tok_eq_ci(tok1_start, tok1_len, "clone") ||
        tok_eq_ci(tok1_start, tok1_len, "move") ||
        tok_eq_ci(tok1_start, tok1_len, "rename")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "config command: %.*s",
                     (int)tok1_len, tok1_start);
        return CMD_WRITE;
    }

    /* No write/critical rule claimed this FortiOS line: honestly
     * CMD_UNKNOWN rather than a guessed CMD_WRITE (spec section 3). */
    if (reason_buf && reason_buf_size > 0)
        snprintf(reason_buf, reason_buf_size, "unrecognised FortiOS command: %.*s",
                 (int)tok1_len, tok1_start);
    return CMD_UNKNOWN;
}

/* ----- Per-segment VyOS classification ----- */

static CmdSafetyLevel classify_vyos_segment(const char *seg, size_t seg_len,
                                              char *reason_buf, size_t reason_buf_size)
{
    const char *p = seg;
    const char *tok1_start, *tok2_start, *tok3_start;
    size_t tok1_len, tok2_len, tok3_len;

    (void)seg_len;
    (void)tok3_start;
    (void)tok3_len;

    if (!next_token(&p, &tok1_start, &tok1_len))
        return CMD_READ;

    /* --- Safe commands --- */
    if (tok_prefix_ci(tok1_start, tok1_len, "show") ||
        tok_eq_ci(tok1_start, tok1_len, "compare") ||
        tok_eq_ci(tok1_start, tok1_len, "ping") ||
        tok_eq_ci(tok1_start, tok1_len, "traceroute") ||
        tok_eq_ci(tok1_start, tok1_len, "monitor") ||
        tok_eq_ci(tok1_start, tok1_len, "exit") ||
        tok_eq_ci(tok1_start, tok1_len, "top") ||
        tok_eq_ci(tok1_start, tok1_len, "up") ||
        tok_eq_ci(tok1_start, tok1_len, "commit-check"))
        return CMD_READ;

    /* run show -> safe */
    if (tok_eq_ci(tok1_start, tok1_len, "run")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_prefix_ci(tok2_start, tok2_len, "show"))
            return CMD_READ;
    }

    /* --- Critical standalone --- */
    if (tok_eq_ci(tok1_start, tok1_len, "commit") ||
        tok_eq_ci(tok1_start, tok1_len, "delete") ||
        tok_eq_ci(tok1_start, tok1_len, "load") ||
        tok_eq_ci(tok1_start, tok1_len, "merge") ||
        tok_eq_ci(tok1_start, tok1_len, "reboot") ||
        tok_eq_ci(tok1_start, tok1_len, "poweroff") ||
        tok_eq_ci(tok1_start, tok1_len, "shutdown")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "%.*s: applies/replaces config or halts the system",
                     (int)tok1_len, tok1_start);
        return CMD_CRITICAL;
    }

    /* reset vpn ipsec-peer / reset ip bgp / reset ospf process */
    if (tok_eq_ci(tok1_start, tok1_len, "reset")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len)) {
            if (tok_eq_ci(tok2_start, tok2_len, "vpn") ||
                tok_eq_ci(tok2_start, tok2_len, "ip") ||
                tok_eq_ci(tok2_start, tok2_len, "ospf")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "reset %.*s: resets a session/process",
                             (int)tok2_len, tok2_start);
                return CMD_CRITICAL;
            }
        }
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "reset command");
        return CMD_CRITICAL;
    }

    /* delete system image / set system image default-boot */
    if (tok_eq_ci(tok1_start, tok1_len, "set")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_eq_ci(tok2_start, tok2_len, "system")) {
            if (seg_has_token_ci(p2, (size_t)((seg + seg_len) - p2), "default-boot")) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "set system image default-boot");
                return CMD_CRITICAL;
            }
        }
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "set: config command");
        return CMD_WRITE;
    }

    /* --- Write commands --- */
    if (tok_eq_ci(tok1_start, tok1_len, "configure") ||
        tok_eq_ci(tok1_start, tok1_len, "save") ||
        tok_eq_ci(tok1_start, tok1_len, "discard") ||
        tok_eq_ci(tok1_start, tok1_len, "comment") ||
        tok_eq_ci(tok1_start, tok1_len, "rename") ||
        tok_eq_ci(tok1_start, tok1_len, "copy") ||
        tok_eq_ci(tok1_start, tok1_len, "commit-confirm") ||
        tok_eq_ci(tok1_start, tok1_len, "generate")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "config command: %.*s",
                     (int)tok1_len, tok1_start);
        return CMD_WRITE;
    }
    if (tok_eq_ci(tok1_start, tok1_len, "add")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_eq_ci(tok2_start, tok2_len, "system")) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "add system image");
            return CMD_WRITE;
        }
    }
    if (tok_eq_ci(tok1_start, tok1_len, "clear")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "clear interfaces counters");
        return CMD_WRITE;
    }

    /* No write/critical rule claimed this VyOS line: honestly CMD_UNKNOWN
     * rather than a guessed CMD_WRITE (spec section 3). */
    if (reason_buf && reason_buf_size > 0)
        snprintf(reason_buf, reason_buf_size, "unrecognised VyOS command: %.*s",
                 (int)tok1_len, tok1_start);
    return CMD_UNKNOWN;
}

/* ----- Per-segment MikroTik RouterOS classification -----
 * RouterOS puts the verb last ("/ip firewall filter remove numbers=0"),
 * so this classifier scans every token (helper M4, seg_has_token_ci)
 * rather than only the first. Order matters: CRITICAL first, then
 * WRITE, then SAFE (spec section 15). */

static CmdSafetyLevel classify_mikrotik_segment(const char *seg, size_t seg_len,
                                                  char *reason_buf, size_t reason_buf_size)
{
    static const char *critical_verbs[] = {
        "remove", "reset-configuration", "reset", "reboot", "shutdown",
        "disable", "downgrade", "upgrade", "format-drive", NULL
    };
    static const char *write_verbs[] = {
        "set", "add", "edit", "comment", "move", "enable", "upload",
        "fetch", "import", NULL
    };
    static const char *read_verbs[] = {
        "print", "get", "find", "export", "monitor", "monitor-traffic",
        "info", NULL
    };

    if (seg_len == 0)
        return CMD_READ;

    for (int i = 0; critical_verbs[i]; i++) {
        if (seg_has_token_ci(seg, seg_len, critical_verbs[i])) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "%s: destructive RouterOS verb",
                         critical_verbs[i]);
            return CMD_CRITICAL;
        }
    }
    if (seg_has_token_ci(seg, seg_len, "backup") &&
        seg_has_token_ci(seg, seg_len, "load")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "backup load: restores a backup");
        return CMD_CRITICAL;
    }
    if (seg_has_token_ci(seg, seg_len, "routerboard") &&
        seg_has_token_ci(seg, seg_len, "upgrade")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "routerboard upgrade");
        return CMD_CRITICAL;
    }

    for (int i = 0; write_verbs[i]; i++) {
        if (seg_has_token_ci(seg, seg_len, write_verbs[i])) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "%s: RouterOS write verb",
                         write_verbs[i]);
            return CMD_WRITE;
        }
    }
    if (seg_has_token_ci(seg, seg_len, "backup") &&
        seg_has_token_ci(seg, seg_len, "save")) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "backup save");
        return CMD_WRITE;
    }

    for (int i = 0; read_verbs[i]; i++) {
        if (seg_has_token_ci(seg, seg_len, read_verbs[i]))
            return CMD_READ;
    }

    /* No critical/write/safe verb found anywhere in the segment: honestly
     * CMD_UNKNOWN rather than a guessed CMD_WRITE, as with the other
     * network platforms (spec section 3). */
    if (reason_buf && reason_buf_size > 0)
        snprintf(reason_buf, reason_buf_size, "unrecognised RouterOS command");
    return CMD_UNKNOWN;
}

/* ----- Per-segment CMD_PLATFORM_UNKNOWN classification (spec section 2) -----
 * A session whose platform has not been chosen and whose banner has not
 * resolved it yet. The overlay below claims a short list of first-token
 * verbs that are destructive on some network CLI and are not commands on
 * any Linux system, so claiming them costs a Linux session nothing; a bare
 * "commit" or "delete" typed at a Linux shell is a command-not-found. Three
 * verbs need a second token to disambiguate ("write erase", "request
 * system/restart/shutdown", "execute factoryreset/reboot/restore"); the
 * rest are unconditional on the first token. Anything the overlay does not
 * claim delegates to classify_linux_segment() unchanged, so Linux behaviour
 * is preserved exactly for everything but this list. */

static const char *unknown_critical_verbs[] = {
    "reload", "reboot", "erase", "factory-reset", "restore",
    "factory-default", "commit", "rollback", "delete", "purge", "undo",
    "boot",
    NULL
};

static const char *unknown_write_verbs[] = {
    "no", "shutdown", "configure", "system-view", "set", "config",
    NULL
};

static CmdSafetyLevel classify_unknown_segment(const char *seg, size_t seg_len,
                                                char *reason_buf, size_t reason_buf_size)
{
    const char *p = seg;
    const char *tok1_start, *tok2_start;
    size_t tok1_len, tok2_len;

    if (!next_token(&p, &tok1_start, &tok1_len))
        return classify_linux_segment(seg, seg_len, reason_buf, reason_buf_size);

    /* "write erase" (IOS, ArubaOS) -- only the two-word form is claimed; a
     * bare "write" falls through to Linux. */
    if (tok_eq_ci(tok1_start, tok1_len, "write")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            tok_eq_ci(tok2_start, tok2_len, "erase")) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size,
                         "write erase: destructive on IOS/ArubaOS");
            return CMD_CRITICAL;
        }
        return classify_linux_segment(seg, seg_len, reason_buf, reason_buf_size);
    }

    /* "request system/restart/shutdown" (PAN-OS, Junos) */
    if (tok_eq_ci(tok1_start, tok1_len, "request")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            (tok_eq_ci(tok2_start, tok2_len, "system") ||
             tok_eq_ci(tok2_start, tok2_len, "restart") ||
             tok_eq_ci(tok2_start, tok2_len, "shutdown"))) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size,
                         "request %.*s: destructive on PAN-OS/Junos",
                         (int)tok2_len, tok2_start);
            return CMD_CRITICAL;
        }
        return classify_linux_segment(seg, seg_len, reason_buf, reason_buf_size);
    }

    /* "execute factoryreset/reboot/restore" (FortiOS) */
    if (tok_eq_ci(tok1_start, tok1_len, "execute")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            (tok_eq_ci(tok2_start, tok2_len, "factoryreset") ||
             tok_eq_ci(tok2_start, tok2_len, "reboot") ||
             tok_eq_ci(tok2_start, tok2_len, "restore"))) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size,
                         "execute %.*s: destructive on FortiOS",
                         (int)tok2_len, tok2_start);
            return CMD_CRITICAL;
        }
        return classify_linux_segment(seg, seg_len, reason_buf, reason_buf_size);
    }

    /* "reset saved-configuration" (Comware), "reset bgp|ospf|isis|session"
     * (Comware adjacency resets). A bare "reset" on Linux is the harmless
     * terminfo terminal reset, so only the two-token network forms are
     * claimed here. */
    if (tok_eq_ci(tok1_start, tok1_len, "reset")) {
        const char *p2 = p;
        if (next_token(&p2, &tok2_start, &tok2_len) &&
            (tok_prefix_ci(tok2_start, tok2_len, "saved-config") ||
             tok_eq_ci(tok2_start, tok2_len, "configuration") ||
             tok_eq_ci(tok2_start, tok2_len, "bgp") ||
             tok_eq_ci(tok2_start, tok2_len, "ospf") ||
             tok_eq_ci(tok2_start, tok2_len, "isis") ||
             tok_eq_ci(tok2_start, tok2_len, "session"))) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size,
                         "reset %.*s: destructive on Comware",
                         (int)tok2_len, tok2_start);
            return CMD_CRITICAL;
        }
        return classify_linux_segment(seg, seg_len, reason_buf, reason_buf_size);
    }

    /* "conf t" by any abbreviation (IOS family): enters config mode. "conf"
     * is not a Linux command, so claiming it costs a Linux session nothing.
     * Like the write verbs below, the overlay only raises. */
    if (is_conf_terminal(tok1_start, tok1_len, p)) {
        char linux_reason[128];
        CmdSafetyLevel linux_level;
        linux_reason[0] = 0;
        linux_level = classify_linux_segment(seg, seg_len, linux_reason, sizeof linux_reason);
        if (linux_level > CMD_WRITE) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "%s", linux_reason);
            return linux_level;
        }
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size,
                     "configure terminal: enters config mode on a network CLI");
        return CMD_WRITE;
    }

    /* RouterOS puts its verb last behind a "/path" head ("/system
     * reset-configuration", "/ip firewall filter remove numbers=0"), so the
     * first token alone never identifies it. A Linux absolute-path
     * invocation ("/etc/init.d/nginx stop") shares none of these verbs. */
    if (tok1_len > 0 && tok1_start[0] == '/') {
        static const char *ros_verbs[] = {
            "reset-configuration", "remove", "reboot", "shutdown",
            "format-drive", "downgrade", "disable", NULL
        };
        for (int i = 0; ros_verbs[i]; i++) {
            if (seg_has_token_ci(seg, seg_len, ros_verbs[i])) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size,
                             "%s: destructive RouterOS verb", ros_verbs[i]);
                return CMD_CRITICAL;
            }
        }
    }

    for (int i = 0; unknown_critical_verbs[i]; i++) {
        if (tok_eq_ci(tok1_start, tok1_len, unknown_critical_verbs[i])) {
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size,
                         "%s: destructive on some network CLI",
                         unknown_critical_verbs[i]);
            return CMD_CRITICAL;
        }
    }

    for (int i = 0; unknown_write_verbs[i]; i++) {
        if (tok_eq_ci(tok1_start, tok1_len, unknown_write_verbs[i])) {
            /* Never downgrade. Some of these verbs are worse than WRITE on a
             * real Linux host -- "shutdown" is CRITICAL there -- and an
             * unresolved session must never classify below what the Linux
             * ruleset alone would have said. The overlay may only raise. */
            char linux_reason[128];
            CmdSafetyLevel linux_level;
            linux_reason[0] = 0;
            linux_level = classify_linux_segment(seg, seg_len, linux_reason,
                                                 sizeof linux_reason);
            if (linux_level > CMD_WRITE) {
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "%s", linux_reason);
                return linux_level;
            }
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size,
                         "%s: config-changing verb on every network CLI",
                         unknown_write_verbs[i]);
            return CMD_WRITE;
        }
    }

    return classify_linux_segment(seg, seg_len, reason_buf, reason_buf_size);
}


/* ----- Platform names, labels and the dropdown order ----- */

/* "auto" is deliberately first: it is the default for a new profile and the
 * value every profile in an older config inherits. It is not a device family,
 * so it maps to CMD_PLATFORM_UNKNOWN -- a session that has not resolved what
 * it is talking to. */
typedef struct {
    const char   *name;   /* stable config token */
    const char   *label;  /* UI label */
    CmdPlatform   platform;
} PlatformChoice;

static const PlatformChoice platform_choices[] = {
    { "auto",        "Auto-detect",             CMD_PLATFORM_UNKNOWN },
    { "linux",       "Linux / Unix",            CMD_PLATFORM_LINUX },
    { "cisco-ios",   "Cisco IOS / IOS-XE",      CMD_PLATFORM_CISCO_IOS },
    { "cisco-nxos",  "Cisco NX-OS",             CMD_PLATFORM_CISCO_NXOS },
    { "cisco-asa",   "Cisco ASA",               CMD_PLATFORM_CISCO_ASA },
    { "hp-procurve", "HP ProCurve / ProVision", CMD_PLATFORM_HP_PROCURVE },
    { "hp-comware",  "HPE Comware / H3C",       CMD_PLATFORM_HP_COMWARE },
    { "aruba-cx",    "Aruba OS-CX",             CMD_PLATFORM_ARUBA_CX },
    { "aruba-os",    "ArubaOS (controller)",    CMD_PLATFORM_ARUBA_OS },
    { "panos",       "Palo Alto PAN-OS",        CMD_PLATFORM_PANOS },
    { "junos",       "Juniper Junos",           CMD_PLATFORM_JUNOS },
    { "fortios",     "Fortinet FortiOS",        CMD_PLATFORM_FORTIOS },
    { "vyos",        "VyOS",                    CMD_PLATFORM_VYOS },
    { "routeros",    "MikroTik RouterOS",       CMD_PLATFORM_MIKROTIK }
};

static const int platform_choice_n =
    (int)(sizeof(platform_choices) / sizeof(platform_choices[0]));

CmdPlatform cmd_platform_from_name(const char *name)
{
    if (!name || !name[0]) return CMD_PLATFORM_UNKNOWN;
    for (int i = 0; i < platform_choice_n; i++) {
        const char *n = platform_choices[i].name;
        size_t len = strlen(n);
        if (strlen(name) == len && ci_memcmp(name, n, len) == 0)
            return platform_choices[i].platform;
    }
    return CMD_PLATFORM_UNKNOWN;
}

const char *cmd_platform_name(CmdPlatform platform)
{
    /* Skip row 0 ("auto"): it shares CMD_PLATFORM_UNKNOWN with the unresolved
     * state, and "auto" is what an unresolved session should persist as. */
    if (platform == CMD_PLATFORM_UNKNOWN) return "auto";
    for (int i = 1; i < platform_choice_n; i++) {
        if (platform_choices[i].platform == platform)
            return platform_choices[i].name;
    }
    return "auto";
}

const char *cmd_platform_label(CmdPlatform platform)
{
    if (platform == CMD_PLATFORM_UNKNOWN) return "Auto-detect";
    for (int i = 1; i < platform_choice_n; i++) {
        if (platform_choices[i].platform == platform)
            return platform_choices[i].label;
    }
    return "Auto-detect";
}

int cmd_platform_choice_count(void)
{
    return platform_choice_n;
}

const char *cmd_platform_choice_name(int index)
{
    if (index < 0 || index >= platform_choice_n) return NULL;
    return platform_choices[index].name;
}

const char *cmd_platform_choice_label(int index)
{
    if (index < 0 || index >= platform_choice_n) return NULL;
    return platform_choices[index].label;
}

/* ----- Device-platform shell-metacharacter floor -----
 *
 * On a network-device platform "|" is a display filter, not a shell pipe,
 * so classify_pass() never splits a device segment on it (M1, above) --
 * "show run | include x" reaches the per-platform classifier as one
 * string, and every device classifier's first-token check sees "show" and
 * stops looking. That is correct for the ordinary filter case, but it
 * also means a segment that carries real shell danger past that first
 * token -- "show version || rm -rf /", "show run | sudo bash", "show run
 * > bootflash:evil" -- classifies only as whatever "show" means, which is
 * always at best READ. device_shell_floor() is the safety net under that:
 * a minimum level for the segment, independent of what the platform's own
 * classifier decided, that these dangers can never fall below. It never
 * lowers a level the platform classifier already found (classify_pass()
 * takes the max of the two).
 *
 * Session platform detection can also simply be wrong -- a session
 * labelled as a device may really be a Linux shell -- so what "||"
 * actually runs is read the same way a real Linux shell would read it
 * (classify_linux_segment()), not judged by device syntax.
 *
 * Like scan_redirects(), every scan here reads the segment under both
 * QMODE_POSIX and QMODE_PWSH and takes the worse of the two: which
 * characters are "active" (unquoted, unescaped) depends on which shell
 * ends up interpreting the text, and the classifier does not get to
 * assume the friendlier one. */

/* Display-filter keywords after a device "|", per CLI family. The CLI
 * takes a keyword case-insensitively and abbreviated to any prefix that is
 * unique among its keywords, so on IOS "red", "REDIRECT" and "appe" are
 * redirect and append, and "t" is tee. A word writes (exports the output
 * to the device filesystem, or sends it away) when it is, or abbreviates, a
 * write keyword and is not also a prefix of a read keyword -- such a
 * prefix is ambiguous and the device rejects it. An unrecognised word adds
 * nothing. */
typedef struct {
    const char *const *read;
    const char *const *write;
} FilterWords;

static const char *const filter_write_common[] = {
    "append", "redirect", "save", "tee", NULL
};
static const char *const ios_filter_read[] = {
    "begin", "count", "exclude", "format", "include", "section", NULL
};
static const char *const asa_filter_read[] = {
    "begin", "count", "exclude", "format", "grep", "include", "section", NULL
};
static const char *const nxos_filter_read[] = {
    "begin", "count", "cut", "diff", "egrep", "exclude", "grep", "head", "human",
    "include", "json", "json-pretty", "last", "less", "no-more", "section", "sed",
    "sort", "tr", "uniq", "wc", "xml", NULL
};
static const char *const nxos_filter_write[] = {
    "append", "email", "redirect", "save", "tee", NULL
};
static const char *const junos_filter_read[] = {
    "compare", "count", "display", "except", "find", "hold", "last", "match",
    "no-more", "refresh", "request", "resolve", "trim", NULL
};
static const char *const generic_filter_read[] = {
    "begin", "compare", "count", "cut", "details", "diff", "display", "egrep",
    "except", "exclude", "find", "format", "grep", "head", "hold", "include",
    "json", "last", "less", "match", "more", "no-more", "refresh", "request",
    "resolve", "section", "sort", "trim", "uniq", "wc", "xml", NULL
};

static FilterWords device_filter_words(CmdPlatform platform)
{
    FilterWords fw;
    fw.write = filter_write_common;
    switch (platform) {
    case CMD_PLATFORM_CISCO_IOS:  fw.read = ios_filter_read; break;
    case CMD_PLATFORM_CISCO_ASA:  fw.read = asa_filter_read; break;
    case CMD_PLATFORM_CISCO_NXOS: fw.read = nxos_filter_read; fw.write = nxos_filter_write; break;
    case CMD_PLATFORM_JUNOS:      fw.read = junos_filter_read; break;
    default:                      fw.read = generic_filter_read; break;
    }
    return fw;
}

static int word_prefix_of_any_ci(const char *w, size_t wl, const char *const *list)
{
    for (int i = 0; list[i]; i++)
        if (wl <= strlen(list[i]) && ci_memcmp(w, list[i], wl) == 0) return 1;
    return 0;
}

static int word_in_list_ci(const char *w, size_t wl, const char *const *list)
{
    for (int i = 0; list[i]; i++)
        if (tok_eq_ci(w, wl, list[i])) return 1;
    return 0;
}

static int filter_word_writes(CmdPlatform platform, const char *w, size_t wl)
{
    FilterWords fw = device_filter_words(platform);
    if (wl == 0) return 0;
    if (word_in_list_ci(w, wl, fw.write)) return 1;
    if (word_in_list_ci(w, wl, fw.read)) return 0;
    return word_prefix_of_any_ci(w, wl, fw.write) && !word_prefix_of_any_ci(w, wl, fw.read);
}

/* An output redirect ("show run > bootflash:x", "show run >> flash:y") is
 * a write only on a CLI that has shell-style redirection (NX-OS), only in
 * the command before the first display-filter "|" (after it, '>' is part
 * of a filter pattern: "| include *>i"), and only when a real target word
 * follows the '>' -- a trailing '>' is a display artifact. Built on
 * quote_step() directly rather than reusing scan_redirects(), which treats
 * any '>' as a write -- correct for a real shell, wrong here. */
static CmdSafetyLevel scan_device_redirect_mode(const char *seg, size_t seg_len,
                                                 QuoteMode mode, CmdPlatform platform)
{
    const char *end = seg + seg_len;
    const char *p = seg;
    QuoteScan qs;
    /* NX-OS has genuine shell-style redirection; VyOS's operational mode is
     * bash underneath and HP Comware's CLI also writes a file on a bare
     * '>' before any display filter -- everywhere else (IOS, ASA, Junos,
     * ...) '>' is never special outside a filter pattern. */
    if (platform != CMD_PLATFORM_CISCO_NXOS && platform != CMD_PLATFORM_VYOS &&
        platform != CMD_PLATFORM_HP_COMWARE)
        return CMD_READ;
    quote_scan_init(&qs, mode);

    while (p < end) {
        const char *here = p;
        if (!quote_step(&qs, &p, end)) continue;
        if (*here == '|') break;                    /* display filter from here */
        if (*here != '>') continue;

        const char *r = here + 1;
        if (r < end && *r == '>') r++;             /* ">>" append */
        while (r < end && (*r == ' ' || *r == '\t')) r++;
        if (r >= end) continue;                     /* nothing follows: not a write */
        return CMD_WRITE;
    }
    return CMD_READ;
}

/* One quoting-mode reading of the floor: scans the segment's active
 * characters for "||", a single "|", and an output redirect, and returns
 * the worst level any of them implies. reason_buf/reason_buf_size follow
 * the same "only the first UNKNOWN-or-worse finding gets a reason"
 * convention classify_pass() itself uses -- the caller passes NULL/0 once
 * a reason has already been captured. */
static CmdSafetyLevel device_shell_floor_mode(const char *seg, size_t seg_len,
                                               QuoteMode mode, CmdPlatform platform,
                                               char *reason_buf, size_t reason_buf_size)
{
    CmdSafetyLevel floor = CMD_READ;
    const char *end = seg + seg_len;
    const char *p = seg;
    int in_filter = 0;   /* past the first display-filter "|" */
    QuoteScan qs;
    quote_scan_init(&qs, mode);

    CmdSafetyLevel redir = scan_device_redirect_mode(seg, seg_len, mode, platform);
    if (redir > floor) {
        floor = redir;
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size,
                     "output redirection writes to the device filesystem");
    }

    while (p < end) {
        const char *here = p;
        if (!quote_step(&qs, &p, end)) continue;

        /* A lone '&' backgrounds what precedes it and starts a new shell
         * command with whatever follows it -- device platforms don't split
         * on it at the top level the way Linux and an unresolved platform
         * do (classify_pass() gates that split on platform), so this floor
         * has to catch it itself, the same way it already catches "||":
         * read the way a real Linux shell would read it, never counted for
         * less than UNKNOWN outside a filter pattern (or, inside one, only
         * when the Linux reading is WRITE or worse). Never a redirect's own
         * '&' ("2>&1", "&>file"), never "&&" (already a top-level split on
         * every platform), and never a trailing '&' with nothing after it
         * (plain backgrounding, nothing further to classify). */
        if (*here == '&' && !(here + 1 < end && here[1] == '&') &&
            !(here + 1 < end && here[1] == '>') &&
            !(here > seg && here[-1] == '>')) {
            const char *rem = here + 1;
            while (rem < end && (*rem == ' ' || *rem == '\t')) rem++;
            if (rem >= end) continue;
            CmdSafetyLevel rl = classify_linux_segment(rem, (size_t)(end - rem), NULL, 0);
            if (!in_filter) {
                if (rl < CMD_UNKNOWN) rl = CMD_UNKNOWN;
            } else if (rl < CMD_WRITE) {
                rl = CMD_READ;
            }
            if (rl > floor) {
                floor = rl;
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size,
                             "&: backgrounds and runs a shell command");
            }
            continue;
        }

        if (*here != '|') continue;

        if ((here + 1) < end && here[1] == '|') {
            /* Rule 1: "||" in the command itself is never a display
             * filter. What comes after it runs as a shell command if the
             * first part fails, read the way a real Linux shell would read
             * it, and never counts for less than UNKNOWN. Inside a filter
             * pattern ("| include a||b") it is regex alternation, so there
             * it only raises the floor when the Linux reading of the rest
             * is WRITE or worse. classify_linux_segment() reads only the
             * first command of the remainder, so scanning continues after
             * the "||" (its second '|' skipped, so it is not re-read as a
             * single pipe): a later "| sh" in the remainder still meets
             * rule 2. */
            const char *rem = here + 2;
            CmdSafetyLevel rl = classify_linux_segment(rem, (size_t)(end - rem),
                                                         NULL, 0);
            if (!in_filter) {
                if (rl < CMD_UNKNOWN) rl = CMD_UNKNOWN;
            } else if (rl < CMD_WRITE) {
                rl = CMD_READ;
            }
            if (rl > floor) {
                floor = rl;
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size,
                             "||: runs a shell command when the first part fails");
            }
            p = here + 2;
            continue;
        }

        /* Rule 2: a single active '|', or '|&' (a bash-ism that also
         * redirects stderr into the pipe) -- look at what it feeds. */
        int amp = (here + 1) < end && here[1] == '&';
        in_filter = 1;
        const char *tgt_start = here + (amp ? 2 : 1);
        CmdSafetyLevel pipe_level = scan_pipe_target(tgt_start);
        if (pipe_level > floor) {
            floor = pipe_level;
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size,
                         "pipe target runs a shell or interpreter");
        }
        if (pipe_level < CMD_WRITE) {
            const char *tp = tgt_start;
            const char *ts;
            size_t tl;
            if (next_token(&tp, &ts, &tl) && filter_word_writes(platform, ts, tl)) {
                if (CMD_WRITE > floor) {
                    floor = CMD_WRITE;
                    if (reason_buf && reason_buf_size > 0)
                        snprintf(reason_buf, reason_buf_size,
                                 "pipe to %.*s: writes to the device filesystem",
                                 (int)tl, ts);
                }
            }
        }
        if (amp) p = here + 2;
    }
    return floor;
}

/* The floor applied in classify_pass() to every platform except Linux and
 * Unknown (which already get the full shell reading on their own terms).
 * Reads the segment under both quoting modes and takes the worse. */
static CmdSafetyLevel device_shell_floor(const char *seg, size_t seg_len, CmdPlatform platform,
                                          char *reason_buf, size_t reason_buf_size)
{
    char reason_a[128];
    char reason_b[128];
    reason_a[0] = '\0';
    reason_b[0] = '\0';

    QuoteMode saved = tok_mode;
    tok_mode = QMODE_POSIX;
    CmdSafetyLevel a = device_shell_floor_mode(seg, seg_len, QMODE_POSIX, platform,
                            reason_buf ? reason_a : NULL,
                            reason_buf ? sizeof reason_a : 0);
    tok_mode = QMODE_PWSH;
    CmdSafetyLevel b = device_shell_floor_mode(seg, seg_len, QMODE_PWSH, platform,
                            reason_buf ? reason_b : NULL,
                            reason_buf ? sizeof reason_b : 0);
    tok_mode = saved;

    if (a >= b) {
        if (reason_buf && reason_buf_size > 0 && reason_a[0])
            snprintf(reason_buf, reason_buf_size, "%s", reason_a);
        return a;
    }
    if (reason_buf && reason_buf_size > 0 && reason_b[0])
        snprintf(reason_buf, reason_buf_size, "%s", reason_b);
    return b;
}

/* ----- Top-level command classification ----- */

/* The one classification pass. Returns the worst category across the
 * command's segments and, when mask_out is non-NULL, the set of every
 * category present -- see CMD_MASK_OF in the header for why the set
 * matters to the auto-approve gate. */
static CmdSafetyLevel classify_pass(const char *command, CmdPlatform platform,
                                    QuoteMode mode,
                                    char *reason_buf, size_t reason_buf_size,
                                    unsigned *mask_out)
{
    CmdSafetyLevel worst = CMD_READ;
    unsigned mask = 0;
    const char *p = command;
    const char *cmd_end = command + strlen(command);
    int is_pipe_target = 0;
    int outer_piped = seg_piped_in;
    QuoteScan qs;
    int saved_cmd_rules = sens_cmd_rules;
    int saved_caret = sens_caret_ruleset;
    quote_scan_init(&qs, mode);
    tok_mode = mode;
    /* The command rules of the sensitive-read check belong to the Linux
     * reading of a line: LINUX, and UNKNOWN (auto, local PowerShell, cmd). */
    sens_cmd_rules = (platform == CMD_PLATFORM_LINUX || platform == CMD_PLATFORM_UNKNOWN);
    sens_caret_ruleset = (platform == CMD_PLATFORM_UNKNOWN);

    while (*p) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;

        const char *seg_start = p;
        while (*p) {
            const char *here = p;
            /* Quoted or escaped characters never split; quote_step has
             * already moved p past them. */
            if (!quote_step(&qs, &p, cmd_end)) continue;
            p = here;
            {
                /* M1: every device platform uses | as a display filter,
                 * not a shell pipe -- only Linux splits on it (fixes F2).
                 * So does an unresolved platform, which is Linux plus an
                 * overlay: without the split, everything after the first
                 * '|' went unclassified ("cat x | sh" came out READ). */
                if (*p == '|' && (platform == CMD_PLATFORM_LINUX ||
                                  platform == CMD_PLATFORM_UNKNOWN)) break;
                if (*p == ';') break;
                if (*p == '&' && *(p+1) == '&') break;
                /* A lone '&' -- the background operator, and PowerShell's
                 * call operator, as in "& Remove-Item ..." -- is also a
                 * separator on Linux and an unresolved platform, but
                 * never when it's part of a redirect (">&2",
                 * "&>/dev/null", "2>&1"): those never split. Before this,
                 * next_token() treated a bare '&' as end-of-input, so an
                 * unsplit segment starting with '&' never reached a first
                 * token and classified READ: a call-operator launch of
                 * evil.exe, and a background "cat x" ahead of a
                 * destructive "rm -rf", both did (classifier holes v1.2.9
                 * audit). */
                if (*p == '&' &&
                    (platform == CMD_PLATFORM_LINUX ||
                     platform == CMD_PLATFORM_UNKNOWN) &&
                    *(p + 1) != '>' &&
                    !(p > command && *(p - 1) == '>'))
                    break;
            }
            p++;
        }
        size_t seg_len = (size_t)(p - seg_start);

        CmdSafetyLevel seg_level;

        seg_inner_mask = 0;
        seg_piped_in = outer_piped || is_pipe_target;
        switch (platform) {
        case CMD_PLATFORM_CISCO_IOS:
            seg_level = classify_cisco_ios_segment(seg_start, seg_len,
                            worst == CMD_READ ? reason_buf : NULL,
                            worst == CMD_READ ? reason_buf_size : 0);
            break;
        case CMD_PLATFORM_CISCO_NXOS:
            seg_level = classify_cisco_nxos_segment(seg_start, seg_len,
                            worst == CMD_READ ? reason_buf : NULL,
                            worst == CMD_READ ? reason_buf_size : 0);
            break;
        case CMD_PLATFORM_CISCO_ASA:
            seg_level = classify_cisco_asa_segment(seg_start, seg_len,
                            worst == CMD_READ ? reason_buf : NULL,
                            worst == CMD_READ ? reason_buf_size : 0);
            break;
        case CMD_PLATFORM_ARUBA_CX:
            seg_level = classify_aruba_cx_segment(seg_start, seg_len,
                            worst == CMD_READ ? reason_buf : NULL,
                            worst == CMD_READ ? reason_buf_size : 0);
            break;
        case CMD_PLATFORM_ARUBA_OS:
            seg_level = classify_aruba_os_segment(seg_start, seg_len,
                            worst == CMD_READ ? reason_buf : NULL,
                            worst == CMD_READ ? reason_buf_size : 0);
            break;
        case CMD_PLATFORM_PANOS:
            seg_level = classify_panos_segment(seg_start, seg_len,
                            worst == CMD_READ ? reason_buf : NULL,
                            worst == CMD_READ ? reason_buf_size : 0);
            break;
        case CMD_PLATFORM_HP_PROCURVE:
            seg_level = classify_hp_procurve_segment(seg_start, seg_len,
                            worst == CMD_READ ? reason_buf : NULL,
                            worst == CMD_READ ? reason_buf_size : 0);
            break;
        case CMD_PLATFORM_HP_COMWARE:
            seg_level = classify_hp_comware_segment(seg_start, seg_len,
                            worst == CMD_READ ? reason_buf : NULL,
                            worst == CMD_READ ? reason_buf_size : 0);
            break;
        case CMD_PLATFORM_JUNOS:
            seg_level = classify_junos_segment(seg_start, seg_len,
                            worst == CMD_READ ? reason_buf : NULL,
                            worst == CMD_READ ? reason_buf_size : 0);
            break;
        case CMD_PLATFORM_FORTIOS:
            seg_level = classify_fortios_segment(seg_start, seg_len,
                            worst == CMD_READ ? reason_buf : NULL,
                            worst == CMD_READ ? reason_buf_size : 0);
            break;
        case CMD_PLATFORM_VYOS:
            seg_level = classify_vyos_segment(seg_start, seg_len,
                            worst == CMD_READ ? reason_buf : NULL,
                            worst == CMD_READ ? reason_buf_size : 0);
            break;
        case CMD_PLATFORM_MIKROTIK:
            seg_level = classify_mikrotik_segment(seg_start, seg_len,
                            worst == CMD_READ ? reason_buf : NULL,
                            worst == CMD_READ ? reason_buf_size : 0);
            break;
        case CMD_PLATFORM_UNKNOWN:
            seg_level = classify_unknown_segment(seg_start, seg_len,
                            worst == CMD_READ ? reason_buf : NULL,
                            worst == CMD_READ ? reason_buf_size : 0);
            break;
        case CMD_PLATFORM_LINUX:
        default:
            seg_level = classify_linux_segment(seg_start, seg_len,
                            worst == CMD_READ ? reason_buf : NULL,
                            worst == CMD_READ ? reason_buf_size : 0);
            break;
        }

        /* Device-platform shell-metacharacter floor (see the comment
         * above device_shell_floor()): Linux and an unresolved platform
         * already get the full shell reading above, everything else gets
         * this minimum on top of whatever its own classifier decided.
         * Never lowers seg_level, and only supplies a reason when it is
         * the one raising the level and a reason has not already been
         * captured for this command (the same worst == CMD_READ gate the
         * per-platform calls above use). */
        if (platform != CMD_PLATFORM_LINUX && platform != CMD_PLATFORM_UNKNOWN) {
            char floor_reason[256];
            floor_reason[0] = '\0';
            CmdSafetyLevel floor = device_shell_floor(seg_start, seg_len, platform,
                            worst == CMD_READ ? floor_reason : NULL,
                            worst == CMD_READ ? sizeof floor_reason : 0);
            if (floor > seg_level) {
                seg_level = floor;
                if (worst == CMD_READ && reason_buf && reason_buf_size > 0 &&
                    floor_reason[0])
                    snprintf(reason_buf, reason_buf_size, "%s", floor_reason);
            }
        }

        /* Sensitive paths and variables, under every platform ruleset: this
         * runs for whichever classifier rated the segment, so a device
         * ruleset that returned early cannot hide a credentials read. */
        if (!sens_phrase[0]) sens_scan_text(seg_start, seg_len);

        if (is_pipe_target) {
            CmdSafetyLevel pipe_level = scan_pipe_target(seg_start);
            if (pipe_level > seg_level) seg_level = pipe_level;
        }

        /* What an inner command line (sh -c, eval, watch, xargs) ran adds its
         * whole mask to the segment's. */
        unsigned wrapper_mask = seg_inner_mask;

        {
            char sub_reason[256];
            unsigned sub_mask = 0;
            sub_reason[0] = '\0';
            CmdSafetyLevel sub = seg_substitution_level(seg_start, seg_len, platform,
                                                         &sub_mask, sub_reason,
                                                         sizeof sub_reason);
            tok_mode = mode; /* the inner classification ran its own passes */
            wrapper_mask |= sub_mask;
            if (sub > seg_level) {
                if (worst == CMD_READ && reason_buf && reason_buf_size > 0) {
                    if (sub_reason[0])
                        snprintf(reason_buf, reason_buf_size,
                                 "command substitution: runs a command the rules cannot see (%s)",
                                 sub_reason);
                    else
                        snprintf(reason_buf, reason_buf_size,
                                 "command substitution: runs a command the rules cannot see");
                }
                seg_level = sub;
            }
        }

        if (seg_level > worst) worst = seg_level;
        mask |= CMD_MASK_OF(seg_level) | wrapper_mask;
        /* No early-out on CRITICAL: every remaining segment still has
         * to contribute its bit to the mask. */

        is_pipe_target = (*p == '|' && *(p+1) != '|');
        if (*p == '|' && *(p+1) == '|') p += 2;
        else if (*p == '|' && *(p+1) == '&') p += 2;   /* "|&": stderr+stdout pipe */
        else if (*p == '&' && *(p+1) == '&') p += 2;
        else if (*p) p++;
    }

    sens_cmd_rules = saved_cmd_rules;
    sens_caret_ruleset = saved_caret;
    seg_piped_in = outer_piped;
    if (mask_out) *mask_out = mask ? mask : CMD_MASK_OF(CMD_READ);
    return worst;
}

/* The one classification entry point. Reads the command under the POSIX
 * quoting rules; if the PowerShell reading would activate different
 * metacharacters, or a quote or escape is left open, the command is
 * ambiguous -- see "Quoting model" above -- and the result is the worse of
 * both readings, never better than CMD_UNKNOWN. */
static CmdSafetyLevel classify_core_body(const char *command, CmdPlatform platform,
                                         char *reason_buf, size_t reason_buf_size,
                                         unsigned *mask_out)
{
    if (!command || !command[0]) {
        if (reason_buf && reason_buf_size > 0)
            reason_buf[0] = '\0';
        if (mask_out) *mask_out = CMD_MASK_OF(CMD_READ);
        return CMD_READ;
    }

    QuoteMode saved_mode = tok_mode;
    unsigned mask_a = 0;
    CmdSafetyLevel level_a = classify_pass(command, platform, QMODE_POSIX,
                                           reason_buf, reason_buf_size, &mask_a);
    /* On an unresolved platform the command may reach PowerShell, which
     * also takes the typographic quotes as string delimiters: any of them
     * makes the quoting shell-dependent. When the two readings differ only
     * in where words split (an escaped blank, "My\ File"), both readings
     * are classified and the worse taken, without the UNKNOWN floor: the
     * segments are the same, only a flag could hide in one reading. */
    int typo = (platform == CMD_PLATFORM_UNKNOWN && has_typo_quote(command));
    int metas_agree = !typo && quoting_agrees(command, 0);
    if (metas_agree && quoting_agrees(command, 1)) {
        tok_mode = saved_mode;
        if (mask_out) *mask_out = mask_a;
        return level_a;
    }

    char reason_b[256];
    unsigned mask_b = 0;
    reason_b[0] = '\0';
    CmdSafetyLevel level_b = classify_pass(command, platform, QMODE_PWSH,
                                           reason_b, sizeof reason_b, &mask_b);
    tok_mode = saved_mode;
    CmdSafetyLevel worst = level_a;
    if (level_b > worst) {
        worst = level_b;
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "%s", reason_b);
    }
    if (metas_agree) {
        if (mask_out) *mask_out = mask_a | mask_b;
        return worst;
    }
    if (worst < CMD_UNKNOWN) {
        worst = CMD_UNKNOWN;
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size,
                     "unbalanced or shell-dependent quoting");
    }
    if (mask_out) *mask_out = mask_a | mask_b | CMD_MASK_OF(CMD_UNKNOWN);
    return worst;
}

/* The class reason of a command above READ is never blank and never ends in a
 * bare prefix ("sh -c: "). The rules name their own reasons; this is the net
 * for a path that wrote none, or a prefix with nothing after it. It changes
 * no level. */
static void reason_finalize(const char *command, CmdSafetyLevel level,
                            char *reason_buf, size_t reason_buf_size)
{
    size_t n;
    if (!reason_buf || reason_buf_size == 0) return;
    n = strlen(reason_buf);
    /* Bare means ": " at the end (a prefix with nothing after it). A reason
     * whose last word ends in a colon because the COMMAND does ("bootflash:")
     * is left as it is. */
    if (n >= 2 && reason_buf[n - 1] == ' ' && reason_buf[n - 2] == ':') {
        while (n > 0 && (reason_buf[n - 1] == ' ' || reason_buf[n - 1] == ':')) n--;
        /* "<prefix>: " with nothing after it */
        char tmp[256];
        snprintf(tmp, sizeof tmp, "%.*s", (int)(n < sizeof tmp ? n : sizeof tmp - 1), reason_buf);
        snprintf(reason_buf, reason_buf_size,
                 "%s: the rules found nothing more specific to say", tmp);
        if (n == 0) reason_buf[0] = '\0';
    }
    if (level > CMD_READ && reason_buf[0] == '\0') {
        if (scan_redirects(command, strlen(command)) >= level)
            snprintf(reason_buf, reason_buf_size, "output redirection writes to a file");
        else if (level == CMD_UNKNOWN)
            snprintf(reason_buf, reason_buf_size, "no rule recognises this command line");
        else if (level == CMD_WRITE)
            snprintf(reason_buf, reason_buf_size, "a rule rates this command as changing state");
        else
            snprintf(reason_buf, reason_buf_size,
                     "a rule rates this command as able to cause an outage or data loss");
    }
}

static CmdSafetyLevel classify_core(const char *command, CmdPlatform platform,
                                    char *reason_buf, size_t reason_buf_size,
                                    unsigned *mask_out)
{
    CmdSafetyLevel level;
    if (reason_buf && reason_buf_size > 0) reason_buf[0] = '\0';
    if (sens_core_depth++ == 0) {   /* a top-level call: a fresh work budget */
        sens_work_reset(command ? strlen(command) : 0);
        sens_in_subst = 0;
        sens_line_hands_on = command && sens_line_can_hand_on(command, strlen(command));
    }
    level = classify_core_body(command, platform, reason_buf, reason_buf_size, mask_out);
    if (sens_core_depth == 1 && command) sens_scan_extglob(command, strlen(command));
    sens_core_depth--;
    if (command) reason_finalize(command, level, reason_buf, reason_buf_size);
    return level;
}

CmdSafetyLevel cmd_classify_ex(const char *command, CmdPlatform platform,
                                char *reason_buf, size_t reason_buf_size)
{
    return classify_core(command, platform, reason_buf, reason_buf_size, NULL);
}

CmdSafetyLevel cmd_classify(const char *command, CmdPlatform platform)
{
    return classify_core(command, platform, NULL, 0, NULL);
}

/* The mask entry points all come through here: it resets the sensitive-read
 * phrase, classifies, and rides CMD_MASK_SENSITIVE on top of the class bits
 * when any pass, at any depth, found a sensitive read. `why`, when non-NULL,
 * receives that phrase if it is still empty; `level_out` the worst class. */
static unsigned classify_mask_top(const char *command, CmdPlatform platform,
                                  char *why, char *class_reason, size_t class_cap,
                                  CmdSafetyLevel *level_out)
{
    unsigned mask = CMD_MASK_OF(CMD_READ);
    sens_phrase[0] = '\0';
    sens_net_reset();
    CmdSafetyLevel level = classify_core(command, platform, class_reason, class_cap, &mask);
    if (!sens_phrase[0]) (void)sens_net_phrase_build(sens_phrase, sizeof sens_phrase);
    if (sens_phrase[0]) {
        mask |= CMD_MASK_SENSITIVE;
        if (why && !why[0]) snprintf(why, CMD_REASON_MAX, "%s", sens_phrase);
    }
    if (level_out) *level_out = level;
    return mask;
}

unsigned cmd_classify_mask(const char *command, CmdPlatform platform)
{
    return classify_mask_top(command, platform, NULL, NULL, 0, NULL);
}

/* ----- A session whose resolved platform host output has contradicted -----
 * CMD_PLATFORM_UNKNOWN is not a strictest ruleset: it is never looser than
 * Linux, but it is looser than every device ruleset somewhere (IOS's "copy
 * running-config startup-config" is CRITICAL under IOS and only UNKNOWN
 * under UNKNOWN; Junos's "file delete" CRITICAL against READ). So a
 * contradicted session keeps its resolved platform and is judged under BOTH
 * rulesets, taking the worse of the two -- never looser than either. */

static int session_needs_second_ruleset(CmdPlatform platform, int contradicted)
{
    return contradicted && platform != CMD_PLATFORM_UNKNOWN;
}

CmdSafetyLevel cmd_classify_session(const char *command, CmdPlatform platform,
                                    int contradicted)
{
    CmdSafetyLevel level = cmd_classify(command, platform);
    if (session_needs_second_ruleset(platform, contradicted)) {
        CmdSafetyLevel other = cmd_classify(command, CMD_PLATFORM_UNKNOWN);
        if (other > level) level = other;
    }
    return level;
}

unsigned cmd_classify_mask_session_ex(const char *command, CmdPlatform platform,
                                      int contradicted, char *reason, size_t reason_cap)
{
    char why[CMD_REASON_MAX];
    char cls[256];
    char cls2[256];
    CmdSafetyLevel lvl, lvl2;
    why[0] = '\0';
    cls[0] = '\0';
    cls2[0] = '\0';
    unsigned mask = classify_mask_top(command, platform, why, cls, sizeof cls, &lvl);
    if (session_needs_second_ruleset(platform, contradicted)) {
        mask |= classify_mask_top(command, CMD_PLATFORM_UNKNOWN, why, cls2, sizeof cls2, &lvl2);
        if (lvl2 > lvl) snprintf(cls, sizeof cls, "%s", cls2);
    }
    if (reason && reason_cap > 0)
        snprintf(reason, reason_cap, "%s", (mask & CMD_MASK_SENSITIVE) ? why : cls);
    return mask;
}

unsigned cmd_classify_mask_session(const char *command, CmdPlatform platform,
                                   int contradicted)
{
    return cmd_classify_mask_session_ex(command, platform, contradicted, NULL, 0);
}
