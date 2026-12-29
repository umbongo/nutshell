/* src/core/cmd_classify_device.c -- One segment under every platform but Linux:
 * the rule-table platforms (cmd_netrules_<vendor>.c), Comware, Junos, VyOS and
 * RouterOS, the overlay of an unresolved platform, and the floor that keeps
 * shell syntax on a device line from passing as a display filter. */
#include "cmd_classify_internal.h"
#include "cmd_netrules.h"
#include "cmd_secret_rules.h"
#include "xmalloc.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

/* ----- "conf t" on an unresolved platform -----
 * IOS accepts any unambiguous prefix of a keyword, and the shortest its
 * lookalikes cannot share here is "conf" ("con" is "connect"). The IOS table
 * says the same; this copy is for classify_unknown_segment(). tok_abbrev_ci()
 * is true when the token is a prefix of `word` at least `minlen` characters
 * long. */

static int tok_abbrev_ci(const char *tok, size_t tlen, const char *word, size_t minlen)
{
    return tlen >= minlen && tlen <= strlen(word) && ci_memcmp(tok, word, tlen) == 0;
}

/* 1 when a word after p is `lit` or an abbreviation of it of min_len or more. */
static int seg_has_abbrev_ci(const char *p, const char *lit, size_t min_len)
{
    const char *ts;
    size_t tl;
    while (next_token(&p, &ts, &tl))
        if (tok_abbrev_ci(ts, tl, lit, min_len)) return 1;
    return 0;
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

/* ----- Rule-table platforms -----
 * Cisco IOS, NX-OS and ASA, Aruba AOS-CX, ArubaOS and AOS-S (ProCurve),
 * PAN-OS and FortiOS are rule tables (cmd_netrules_<vendor>.c), not code.
 * This splits the segment into words and hands them to the matcher. */

CmdSafetyLevel classify_net_segment(const NetRuleset *rules, const char *seg,
                                           char *reason_buf, size_t reason_buf_size)
{
    NetWord fixed[32];
    NetWord *words = fixed;
    size_t cap = sizeof fixed / sizeof fixed[0];
    size_t n = 0;
    const char *p = seg;
    const char *end = seg + strlen(seg);
    NetWord w;
    const char *secret = NULL;
    CmdSafetyLevel level;

    while (next_token_to(&p, end, &w.s, &w.len)) {
        if (n == cap) {
            NetWord *more = xmalloc(2 * cap * sizeof *more);
            memcpy(more, words, n * sizeof *more);
            if (words != fixed) free(words);
            words = more;
            cap *= 2;
        }
        words[n++] = w;
    }
    level = netrules_classify(rules, words, n, reason_buf, reason_buf_size, &secret);
    if (words != fixed) free(words);
    if (secret) sens_note(secret);
    return level;
}

/* The configuration displays of the platforms without a table. No rule there
 * looks past its first words, so 32 are plenty. */
__attribute__((noinline)) void sens_config_display(CmdPlatform platform, const char *seg)
{
    NetWord words[32];
    size_t n = 0;
    while (n < sizeof words / sizeof words[0] && next_token(&seg, &words[n].s, &words[n].len)) n++;
    if (cmd_secret_config_display(platform, words, n)) sens_note(SENS_STORE);
}

/* ----- Per-segment HPE Comware 5/7 (H3C) classification ----- */

CmdSafetyLevel classify_hp_comware_segment(const char *seg, size_t seg_len,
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
            if (tok_eq_ci(ts, tl, "/unreserved") || netrules_is_fs_word(ts, tl)) {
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
     * CMD_SENSITIVE rather than a guessed CMD_WRITE (spec section 3). */
    if (reason_buf && reason_buf_size > 0)
        snprintf(reason_buf, reason_buf_size, "unrecognised Comware command: %.*s",
                 (int)tok1_len, tok1_start);
    return CMD_SENSITIVE;
}

/* ----- Per-segment Juniper Junos classification ----- */

CmdSafetyLevel classify_junos_segment(const char *seg, size_t seg_len,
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
             tok_eq_ci(tok2_start, tok2_len, "interface"))) {
            if (!seg_has_abbrev_ci(p2, "write-file", 1)) return CMD_READ;
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "monitor traffic write-file: writes a capture file");
            return CMD_WRITE;
        }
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

    /* No write/critical rule claimed this Junos line: honestly CMD_SENSITIVE
     * rather than a guessed CMD_WRITE (spec section 3). */
    if (reason_buf && reason_buf_size > 0)
        snprintf(reason_buf, reason_buf_size, "unrecognised Junos command: %.*s",
                 (int)tok1_len, tok1_start);
    return CMD_SENSITIVE;
}

/* ----- Per-segment VyOS classification ----- */

CmdSafetyLevel classify_vyos_segment(const char *seg, size_t seg_len,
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

    if (tok_eq_ci(tok1_start, tok1_len, "monitor") && seg_has_abbrev_ci(p, "save", 2)) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "monitor traffic save: writes a capture file");
        return CMD_WRITE;
    }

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

    /* No write/critical rule claimed this VyOS line: honestly CMD_SENSITIVE
     * rather than a guessed CMD_WRITE (spec section 3). */
    if (reason_buf && reason_buf_size > 0)
        snprintf(reason_buf, reason_buf_size, "unrecognised VyOS command: %.*s",
                 (int)tok1_len, tok1_start);
    return CMD_SENSITIVE;
}

/* ----- Per-segment MikroTik RouterOS classification -----
 * RouterOS puts the verb last ("/ip firewall filter remove numbers=0"),
 * so this classifier scans every token (helper M4, seg_has_token_ci)
 * rather than only the first. Order matters: CRITICAL first, then
 * WRITE, then SAFE (spec section 15). */

CmdSafetyLevel classify_mikrotik_segment(const char *seg, size_t seg_len,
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

    /* No RouterOS line starts with one of these: a Linux shell runs it, and
     * a read verb further on ("sudo cat info") says nothing about it. */
    static const char *const shell_words[] = {
        "sudo", "su", "doas", "env", "exec", "command", "nohup", "nice", "ionice",
        "timeout", "setsid", "stdbuf", "time", NULL
    };
    const char *first = seg, *ts = NULL;
    size_t tl = 0;
    int shell_line = next_token(&first, &ts, &tl) &&
                     (tok_in_list(ts, tl, shell_words) || assign_name_len(ts, tl) > 0);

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

    /* "export file=x" and "print file=x" write to a file */
    for (const char *scan = seg; next_token(&scan, &ts, &tl);) {
        if (!tok_prefix_ci(ts, tl, "file=")) continue;
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "file=: writes to a file on the router");
        return CMD_WRITE;
    }

    for (int i = 0; read_verbs[i] && !shell_line; i++) {
        if (seg_has_token_ci(seg, seg_len, read_verbs[i]))
            return CMD_READ;
    }

    /* No critical/write/safe verb found anywhere in the segment: honestly
     * CMD_SENSITIVE rather than a guessed CMD_WRITE, as with the other
     * network platforms (spec section 3). */
    if (reason_buf && reason_buf_size > 0)
        snprintf(reason_buf, reason_buf_size, "unrecognised RouterOS command");
    return CMD_SENSITIVE;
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

CmdSafetyLevel classify_unknown_segment(const char *seg, size_t seg_len,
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
    "begin", "count", "cut", "diff", "egrep", "end", "exclude", "grep", "head", "human",
    "include", "json", "json-pretty", "last", "less", "no-more", "section", "sed",
    "sort", "tr", "uniq", "wc", "xml", "xmlin", "xmlout", NULL
};
/* sscp copies the output to another host */
static const char *const nxos_filter_write[] = {
    "append", "email", "redirect", "save", "sscp", "tee", NULL
};
/* The NX-OS filters that are Linux programs with all their options. grep and
 * egrep are too, but no option of theirs does more than read, and a '>' in
 * their pattern is no redirection. */
static const char *const nxos_programs[] = {
    "awk", "cut", "diff", "head", "less", "sed", "sort", "tr", "uniq", "wc", NULL
};
/* Not the names of programs: VyOS runs those with bash. The last line is not
 * VyOS's either, but bash has nothing to run for it. */
static const char *const vyos_filter_read[] = {
    "commands", "count", "json", "match", "more", "no-match", "no-more", "strip-private",
    "begin", "display", "except", "exclude", "hold", "include", "refresh", "resolve", "section", "trim", NULL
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
    case CMD_PLATFORM_VYOS:       fw.read = vyos_filter_read; break;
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

/* 1 when the '|' just before p belongs to the pattern of a display filter, as in
 * "| include ^interface|shutdown": it has no blank before it, and the pipe
 * before it leads to a filter that takes one. */
static int nxos_pipe_in_pattern(const char *seg, const char *p)
{
    static const struct { const char *name; size_t least; } takes[] = {
        { "include", 1 }, { "begin", 1 }, { "exclude", 3 }, { "section", 3 }, { "grep", 4 }, { "egrep", 2 }
    };
    while (p - seg > 1 && p[-1] == '|' && p[-2] != ' ' && p[-2] != '\t') {
        const char *end = p - 1, *ts;
        size_t tl;
        for (p = end; p > seg && p[-1] != '|'; p--) {}
        if (p == seg) return 0;                              /* the command itself */
        const char *look = p;
        if (!next_token_to(&look, end, &ts, &tl)) return 0;
        for (size_t i = 0; i < sizeof takes / sizeof takes[0]; i++)
            if (tok_abbrev_ci(ts, tl, takes[i].name, takes[i].least)) return 1;
    }
    return 0;
}

/* The program a pipe feeds on NX-OS and VyOS, by the Linux rules: "| sort -o
 * /bootflash/x" writes and "| awk '...'" can run anything. A display filter is
 * Read, and vsh takes commands of the device itself. */
static CmdSafetyLevel device_pipe_program(CmdPlatform platform, const char *seg, const char *p,
                                          const char *end, char *why, size_t cap)
{
    if (platform != CMD_PLATFORM_CISCO_NXOS && platform != CMD_PLATFORM_VYOS) return CMD_READ;
    const char *ts, *look = p;
    size_t tl;
    if (!next_token_to(&look, end, &ts, &tl)) return CMD_READ;
    char name[COMMAND_NAME];
    size_t n = command_word_name(ts, tl, tok_mode == QMODE_POSIX, name);
    int nxos = platform == CMD_PLATFORM_CISCO_NXOS;
    int vsh = n > 0 && (tok_abbrev_ci(name, n, "vsh", 1) || tok_prefix_ci(name, n, "vsh"));
    if (nxos && command_word_wraps(ts, tl)) {         /* "| nice -n 5 vsh -c reload" */
        const char *q = look, *a;
        size_t al;
        char arg[COMMAND_NAME];
        while (!vsh && next_token_to(&q, end, &a, &al))
            vsh = tok_eq_ci(arg, command_word_name(a, al, tok_mode == QMODE_POSIX, arg), "vsh");
    }
    if (nxos && vsh) {
        snprintf(why, cap, "pipe to vsh: runs commands on the device");
        return CMD_CRITICAL;
    }
    if (tok_eq_ci(name, n, "grep") || tok_eq_ci(name, n, "egrep")) return CMD_READ;
    if (word_in_list_ci(name, n, nxos ? nxos_filter_write : filter_write_common)) return CMD_READ;

    /* where the program's arguments end */
    QuoteScan qs;
    quote_scan_init(&qs, tok_mode);
    const char *stop = look;
    while (stop < end) {
        const char *here = stop;
        if (quote_step(&qs, &stop, end) && *here == '|') { stop = here; break; }
    }
    const char *full = NULL;
    if (nxos) {
        for (int i = 0; nxos_programs[i] && !full; i++)
            if (tok_abbrev_ci(name, n, nxos_programs[i], 1)) full = nxos_programs[i];
        if (!full || !tok_eq_ci(name, n, full)) {
            /* a filter, or a short form that could be one */
            static const char *const filters[] = {
                "begin", "count", "end", "exclude", "human", "include", "json", "json-pretty", "last",
                "no-more", "section", "xml", "xmlin", "xmlout", "append", "email", "redirect", "save",
                /* other vendors', an error there */
                "compare", "details", "display", "except", "find", "format", "hold", "match", "more",
                "refresh", "request", "resolve", "trim", NULL
            };
            if (word_prefix_of_any_ci(name, n, filters)) return CMD_READ;
            if (!full && nxos_pipe_in_pattern(seg, p)) return CMD_READ;
        }
    } else if (n > 2 && word_prefix_of_any_ci(name, n, vyos_filter_read)) {
        return CMD_READ;
    }
    size_t rest = (size_t)(stop - look), fl = full ? strlen(full) : 0;
    char *line = xmalloc(fl + (size_t)(stop - ts) + 1);
    if (full) {
        memcpy(line, full, fl);
        memcpy(line + fl, look, rest);
    } else {
        rest = (size_t)(stop - ts);
        memcpy(line, ts, rest);
    }
    line[fl + rest] = '\0';
    CmdSafetyLevel level = classify_linux_segment(line, fl + rest, why, cap);
    free(line);
    return level;
}

/* An output redirect ("show run > bootflash:x", "show run >> flash:y") is
 * a write only on a CLI that has shell-style redirection (NX-OS), and only
 * when it is not part of a filter pattern: after the first display-filter
 * "|" a '>' inside a word belongs to the pattern ("| include *>i"), one that
 * starts a word does not ("| include x > bootflash:y"). VyOS is bash, which
 * has no such patterns. It is a write only when a real target word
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
    int in_filter = 0;
    quote_scan_init(&qs, mode);

    while (p < end) {
        const char *here = p;
        if (!quote_step(&qs, &p, end)) continue;
        if (*here == '|') in_filter = 1;            /* display filter from here */
        if (*here != '>') continue;
        if (in_filter && platform != CMD_PLATFORM_VYOS && here[-1] != ' ' && here[-1] != '\t')
            continue;                               /* part of the pattern */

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
 * the same "only the first SENSITIVE-or-worse finding gets a reason"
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
         * less than SENSITIVE outside a filter pattern (or, inside one, only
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
                if (rl < CMD_SENSITIVE) rl = CMD_SENSITIVE;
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
             * it, and never counts for less than SENSITIVE. Inside a filter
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
                if (rl < CMD_SENSITIVE) rl = CMD_SENSITIVE;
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
        CmdSafetyLevel pipe_level = scan_pipe_target(tgt_start, end, 0);
        if (pipe_level > floor) {
            floor = pipe_level;
            if (reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size,
                         "pipe target runs a shell or interpreter");
        }
        if (pipe_level < CMD_CRITICAL) {
            char why[256] = "";
            CmdSafetyLevel program = device_pipe_program(platform, seg, tgt_start, end, why, sizeof why);
            if (program > floor) {
                floor = program;
                if (reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "%s", why[0] ? why : "pipe to a program");
            }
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
CmdSafetyLevel device_shell_floor(const char *seg, size_t seg_len, CmdPlatform platform,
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
