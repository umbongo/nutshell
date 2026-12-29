/* src/core/cmd_classify.c */
#include "cmd_classify.h"
#include "cmd_classify_internal.h"
#include "cmd_netrules.h"
#include "cmd_secret_rules.h"
#include "xmalloc.h"
#include <string.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>

#define SENS_PV_NAME 256

#define PRINTF_OPAQUE_NAME "a variable named through an expansion"
#define PRINTF_N_NAME "the variable printf's %n names"

/* ----- Per-segment Linux classification ----- */

static _Thread_local int sens_cmd_rules = 0;
_Thread_local int sens_caret_ruleset = 0;   /* the Unknown ruleset: ^ is cmd's escape */

static _Thread_local int sens_core_depth = 0;   /* classify_core() nesting */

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
    if (sens_cmd_rules) {
        const char *sb = tok1_start, *sp = p;
        size_t sbl = tok1_len;
        sens_peel(&sb, &sbl, &sp);
        if (!sens_phrase[0]) sens_command_rules(sb, sbl, sp);
        sens_send_rule(sb, sbl, sp);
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

static CmdSafetyLevel classify_net_segment(const NetRuleset *rules, const char *seg,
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
static __attribute__((noinline)) void sens_config_display(CmdPlatform platform, const char *seg)
{
    NetWord words[32];
    size_t n = 0;
    while (n < sizeof words / sizeof words[0] && next_token(&seg, &words[n].s, &words[n].len)) n++;
    if (cmd_secret_config_display(platform, words, n)) sens_note(SENS_STORE);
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
    int line_sends = sens_sends;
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
        int piped_secret = seg_piped_in && sens_phrase[0];
        sens_sends = 0;
        switch (platform) {
        case CMD_PLATFORM_CISCO_IOS:
            seg_level = classify_net_segment(&netrules_cisco_ios, seg_start,
                            worst == CMD_READ ? reason_buf : NULL,
                            worst == CMD_READ ? reason_buf_size : 0);
            break;
        case CMD_PLATFORM_CISCO_NXOS:
            seg_level = classify_net_segment(&netrules_cisco_nxos, seg_start,
                            worst == CMD_READ ? reason_buf : NULL,
                            worst == CMD_READ ? reason_buf_size : 0);
            break;
        case CMD_PLATFORM_CISCO_ASA:
            seg_level = classify_net_segment(&netrules_cisco_asa, seg_start,
                            worst == CMD_READ ? reason_buf : NULL,
                            worst == CMD_READ ? reason_buf_size : 0);
            break;
        case CMD_PLATFORM_ARUBA_CX:
            seg_level = classify_net_segment(&netrules_aruba_cx, seg_start,
                            worst == CMD_READ ? reason_buf : NULL,
                            worst == CMD_READ ? reason_buf_size : 0);
            break;
        case CMD_PLATFORM_ARUBA_OS:
            seg_level = classify_net_segment(&netrules_aruba_os, seg_start,
                            worst == CMD_READ ? reason_buf : NULL,
                            worst == CMD_READ ? reason_buf_size : 0);
            break;
        case CMD_PLATFORM_PANOS:
            seg_level = classify_net_segment(&netrules_panos, seg_start,
                            worst == CMD_READ ? reason_buf : NULL,
                            worst == CMD_READ ? reason_buf_size : 0);
            break;
        case CMD_PLATFORM_HP_PROCURVE:
            seg_level = classify_net_segment(&netrules_hp_procurve, seg_start,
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
            seg_level = classify_net_segment(&netrules_fortios, seg_start,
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
         * ruleset that returned early cannot hide a credentials read. It
         * runs after a phrase was found too: a UNC path further on still
         * makes the line ask. */
        sens_scan_text(seg_start, seg_len);
        if (!sens_phrase[0]) sens_config_display(platform, seg_start);
        int sends = sens_sends;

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

        if (sends && seg_level < CMD_WRITE &&
            sens_send_reaches(sends, seg_start, seg_len, piped_secret)) {
            seg_level = CMD_WRITE;
            if (worst == CMD_READ && reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "sends a secret to another host");
        }
        /* An outer command may hand its input to this one: "sh -c 'nc h 1'
         * < .env". */
        line_sends |= sends;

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
    sens_sends = line_sends;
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

CmdSafetyLevel classify_core(const char *command, CmdPlatform platform,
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

/* Every entry point comes through here: it resets the sensitive-read phrase,
 * classifies, and, when any pass at any depth found a sensitive read, adds
 * CMD_MASK_SENSITIVE and lifts READ to UNKNOWN in the level and the mask (the
 * whole line's: which segment read the secret is not kept). `why`, when
 * non-NULL, receives the phrase if it is still empty; `level_out` the worst
 * class. */
static unsigned classify_mask_top(const char *command, CmdPlatform platform,
                                  char *why, char *class_reason, size_t class_cap,
                                  CmdSafetyLevel *level_out)
{
    unsigned mask = CMD_MASK_OF(CMD_READ);
    sens_phrase[0] = '\0';
    sens_net_reset();
    CmdSafetyLevel level = classify_core(command, platform, class_reason, class_cap, &mask);
    if (sens_net_any || sens_net_unread || sens_work_out) {
        /* Name the share as well, or a card that asks under Auto-approve
         * would not say why. */
        size_t used = strlen(sens_phrase);
        mask |= CMD_MASK_ASKS;
        if (!used)
            (void)sens_net_phrase_build(sens_phrase, sizeof sens_phrase);
        else if (sens_net_any && used + sizeof "; " SENS_NET_PREFIX <= sizeof sens_phrase)
            memcpy(sens_phrase + used, "; " SENS_NET_PREFIX, sizeof "; " SENS_NET_PREFIX);
    }
    if (sens_phrase[0]) {
        mask |= CMD_MASK_SENSITIVE;
        if (mask & CMD_MASK_OF(CMD_READ))
            mask = (mask & ~CMD_MASK_OF(CMD_READ)) | CMD_MASK_OF(CMD_UNKNOWN);
        if (level < CMD_UNKNOWN) {
            level = CMD_UNKNOWN;
            if (class_reason && class_cap > 0) snprintf(class_reason, class_cap, "%s", sens_phrase);
        }
        if (why && !why[0]) snprintf(why, CMD_REASON_MAX, "%s", sens_phrase);
    }
    if (level_out) *level_out = level;
    return mask;
}

CmdSafetyLevel cmd_classify_ex(const char *command, CmdPlatform platform,
                                char *reason_buf, size_t reason_buf_size)
{
    CmdSafetyLevel level;
    (void)classify_mask_top(command, platform, NULL, reason_buf, reason_buf_size, &level);
    return level;
}

CmdSafetyLevel cmd_classify(const char *command, CmdPlatform platform)
{
    return cmd_classify_ex(command, platform, NULL, 0);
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
        /* one ruleset may know the display, the other call it a read */
        if (mask & CMD_MASK_SENSITIVE) mask &= ~CMD_MASK_OF(CMD_READ);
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
