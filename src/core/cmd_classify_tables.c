/* src/core/cmd_classify_tables.c -- The Linux rules that are data: the command
 * and subcommand tables, and the flags each READ command may carry. The code
 * that reads them is in cmd_classify_linux.c and cmd_classify_args.c. */
#include "cmd_classify_internal.h"

/* ----- Linux command tables ----- */

const char *linux_critical_cmds[] = {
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

const char *linux_critical_prefixes[] = {
    "mkfs.",   /* mkfs.ext4, mkfs.xfs, etc. */
    NULL
};

const char *linux_write_cmds[] = {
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
const char *pkg_mgr_cmds[] = {
    "apt", "apt-get", "aptitude", "dnf", "yum", "zypper", "pacman", "apk",
    "rpm", "dpkg", "snap", "flatpak", "emerge", "pip", "pip3", "npm", "yarn",
    NULL
};

const char *pkg_mgr_dry_run_flags[] = {
    "--simulate", "--dry-run", "--just-print", "--no-act", "--recon",
    "--assume-no", NULL
};

const SubcmdRule linux_subcmd_rules[] = {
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

const ThreeTokenRule linux_3token_rules[] = {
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
const char *kill_critical_flags[] = { "-9", "-KILL", "-SIGKILL", NULL };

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
const char *linux_read_cmds[] = {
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
const FlagSpec sort_spec = {
    "bdfghiMnRrVcCsumz", "ktST", NULL, "o", 0, sort_longs, sort_long_write, 0
};

static const LongOpt uniq_longs[] = {
    { "--count", LV_NONE }, { "--repeated", LV_NONE }, { "--all-repeated", LV_OPT },
    { "--group", LV_OPT }, { "--ignore-case", LV_NONE }, { "--unique", LV_NONE },
    { "--zero-terminated", LV_NONE }, { "--help", LV_NONE }, { "--version", LV_NONE },
    { "--skip-fields", LV_REQ }, { "--skip-chars", LV_REQ }, { "--check-chars", LV_REQ },
    { NULL, 0 }
};
const FlagSpec uniq_spec = {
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
const FlagSpec less_spec = {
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
const FlagSpec date_spec = {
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
const FlagSpec route_spec = {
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
const FlagSpec git_log_spec = {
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
const FlagSpec git_status_spec = {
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
const FlagSpec git_branch_spec = {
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
const FlagSpec git_rev_parse_spec = {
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
const FlagSpec git_ls_files_spec = {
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
const FlagSpec git_blame_spec = {
    "bcflnpstweh", "LS", "MC", NULL, 0, git_blame_longs, NULL, 0
};

/* Commands whose operands are data (files, patterns, sections) and whose
 * flags are checked against the spec. date, hostname and route have their
 * own operand rules below. */
const ReadCmdSpec read_cmd_specs[] = {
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
