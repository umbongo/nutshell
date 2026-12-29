/* src/core/cmd_classify_linux.c -- One segment under the Linux rules: the first
 * word is read, sudo and the wrappers are peeled, and each command's own rules
 * decide. CMD_PLATFORM_UNKNOWN and the device floor hand segments here too. */
#include "cmd_classify_internal.h"
#include <string.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>

#define SENS_PV_NAME 256

#define PRINTF_OPAQUE_NAME "a variable named through an expansion"
#define PRINTF_N_NAME "the variable printf's %n names"

/* ----- Per-segment Linux classification ----- */

static CmdSafetyLevel classify_linux_segment_raw(const char *seg, size_t seg_len,
                                                  char *reason_buf, size_t reason_buf_size);

/* Nesting of classify_linux_segment() through the wrappers that hand it the
 * rest of the line (env, nice, timeout, sudo, ... and a quoted word after
 * sudo). The text is AI-supplied, so "sudo sudo sudo ..." must not recurse
 * until the stack runs out: past this many levels the segment is SENSITIVE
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

CmdSafetyLevel classify_linux_segment(const char *seg, size_t seg_len,
                                              char *reason_buf, size_t reason_buf_size)
{
    if (seg_nest >= SEG_NEST_LIMIT) {
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "wrappers nested too deeply to classify");
        sens_flow_unread(seg, seg_len);
        return CMD_SENSITIVE;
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
    char form_why[128] = "";
    CmdSafetyLevel form = classify_forms(seg, seg_len, form_why, sizeof form_why);
    if (form > res) {
        res = form;
        if (reason_buf && reason_buf_size > 0) snprintf(reason_buf, reason_buf_size, "%s", form_why);
    }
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

/* kill with signal 9 is critical, plain kill is write.
 * 1 when this word of a kill command asks for it: "-9", "-KILL", "-s
 * KILL", "-n 9", "--signal=9". rest is the text after the word. */
static int kill_flag_is_9(const char *ts, size_t tl, const char *rest)
{
    static const char *const names[] = { "9", "kill", "sigkill" };
    char sig[16];
    size_t from = 1, n = 0;
    if (tl < 2 || ts[0] != '-') return 0;
    if (tok_eq(ts, tl, "-s") || tok_eq(ts, tl, "-n") || tok_eq(ts, tl, "--signal")) {
        if (!next_token(&rest, &ts, &tl)) return 0;
        from = 0;
    } else if (tl > 9 && memcmp(ts, "--signal=", 9) == 0) {
        from = 9;
    } else if (tl > 2 && (ts[1] == 'n' || (ts[1] == 's' && !tok_eq_ci(ts, tl, "-sigkill")))) {
        from = 2;
    }
    for (size_t i = from; i < tl; i++) {
        if (ts[i] == '\'' || ts[i] == '"' || ts[i] == '\\') continue;
        if (n == sizeof sig) return 0;
        sig[n++] = ts[i];
    }
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++)
        if (tok_eq_ci(sig, n, names[i])) return 1;
    return 0;
}

/* 1 when the segment's first word opens a group or belongs to a loop or an if. */
static int sens_opens_group(const char *ts, size_t tl)
{
    static const char *const kw[] = { "then", "do", "else", "elif", "if", "while", "until", NULL };
    return tl > 0 && (ts[0] == '(' || ts[0] == '{' || tok_in_list(ts, tl, kw));
}

/* The rules, command by command. A return here may forget a redirect or sudo:
 * classify_linux_segment_raw() holds their floors for every one of them. */
static CmdSafetyLevel classify_linux_segment_rules(const char *seg, size_t seg_len,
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
        p = sudo_skip_flags(p, tok_eq(base1, base1_len, "doas"));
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

    /* Secret-read command rules: the command word is final here (sudo
     * peeled, wrappers still to recurse into). LINUX and UNKNOWN only. */
    if (sens_cmd_rules) {
        const char *sb = tok1_start, *sp = p;
        size_t sbl = tok1_len;
        sens_peel(&sb, &sbl, &sp);
        if (!sens_phrase[0]) sens_command_rules(sb, sbl, sp);
        sens_send_rule(sb, sbl, sp);
        /* In a group or a loop the rest of the line can feed it ("done <
         * .env"): sens_flow_segment() judges it there. */
        if (sbl && !sens_opens_group(tok1_start, tok1_len)) sens_flow_judged(sb);
    }

    /* "NAME=value cmd" and "exec cmd": the command that follows is judged,
     * and the line is never lower than SENSITIVE (a variable can change what a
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
            if (inner > CMD_SENSITIVE) {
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
            sens_flow_line_read(base1);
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
     * least SENSITIVE, time -o/-a and ionice -p/-P/-u are WRITE -- and the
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
                if (wlvl < CMD_SENSITIVE) wlvl = CMD_SENSITIVE;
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
                    if (fl < CMD_SENSITIVE) fl = CMD_SENSITIVE;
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
                    if (wlvl < CMD_SENSITIVE) wlvl = CMD_SENSITIVE;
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
         * else via the final CMD_SENSITIVE fallback). */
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
            if (kill_flag_is_9(ts, tl, scan)) {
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
     * data-source code, so it is SENSITIVE rather than READ. Checked ahead
     * of linux_subcmd_rules, whose "terraform plan" row says READ. */
    if (tok_eq(base1, base1_len, "terraform")) {
        const char *p2 = p;
        const char *sub_s; size_t sub_l;
        if (next_token(&p2, &sub_s, &sub_l) && tok_eq(sub_s, sub_l, "plan")) {
            CmdSafetyLevel level = CMD_SENSITIVE;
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
     * name a local file ("@F", or a -b value without "=") are WRITE. The
     * values that hold a login credential are handed to sens_login_value();
     * an option this scan cannot follow gives that up. */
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
        sens_login_begin();
        while (next_token(&scan, &ts, &tl)) {
            if (tok_is_obscured_flag(ts, tl)) {
                sens_login_refuse();
                if (level < CMD_SENSITIVE) level = CMD_SENSITIVE;
                continue;
            }
            if (tok_has_active_expansion(ts, tl)) {
                if (level < CMD_SENSITIVE) level = CMD_SENSITIVE;
            }
            if (tl < 2 || ts[0] != '-') continue;      /* URL or other operand */
            if (ts[1] == '-') {
                size_t nlen = 0;
                while (nlen < tl && ts[nlen] != '=') nlen++;
                int has_eq = nlen < tl;
                char name[64];
                if (nlen >= sizeof name) {
                    sens_login_refuse();
                    if (level < CMD_SENSITIVE) level = CMD_SENSITIVE;
                    continue;
                }
                memcpy(name, ts, nlen);
                name[nlen] = '\0';
                int wants = tok_in_list(name, nlen, safe_val) ||
                            tok_eq(name, nlen, "--output") || tok_eq(name, nlen, "--dump-header") ||
                            tok_eq(name, nlen, "--request") || tok_eq(name, nlen, "--config") ||
                            tok_eq(name, nlen, "--header") || tok_eq(name, nlen, "--cookie") ||
                            tok_eq(name, nlen, "--write-out");
                val[0] = '\0';
                const char *v = ts + nlen + 1;          /* the value as written */
                size_t vl = has_eq ? tl - nlen - 1 : 0;
                if (wants && (has_eq || next_token(&scan, &v, &vl)))
                    tok_unquote(v, vl, val, sizeof val);
                size_t vlen = strlen(val);
                if (tok_in_list(name, nlen, safe_noval) && !has_eq) continue;
                if (tok_in_list(name, nlen, safe_val)) {
                    if (tok_eq(name, nlen, "--user")) sens_login_value(v, vl);
                    continue;
                }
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
                    else if (curl_header_is_login(val)) sens_login_value(v, vl);
                } else if (tok_eq(name, nlen, "--cookie")) {
                    if (val[0] == '@' || !strchr(val, '=')) level = CMD_WRITE;
                } else if (tok_eq(name, nlen, "--write-out")) {
                    if (strstr(val, "%output{")) { level = CMD_WRITE; other_io = 1; }
                    else if (val[0] == '@') {
                        other_io = 1;
                        if (level < CMD_SENSITIVE) level = CMD_SENSITIVE;
                    }
                } else if (tok_eq(name, nlen, "--oauth2-bearer")) {
                    /* Its value is read again as an operand: no other rule
                     * is to change with this one. */
                    const char *peek = scan;
                    if (has_eq || (next_token(&peek, &v, &vl) && v[0] != '-'))
                        sens_login_value(v, vl);
                    if (level < CMD_SENSITIVE) level = CMD_SENSITIVE;
                } else {
                    /* --config, --next and everything not listed */
                    sens_login_refuse();
                    if (tok_eq(name, nlen, "--config") || tok_eq(name, nlen, "--next"))
                        other_io = 1;
                    if (level < CMD_SENSITIVE) level = CMD_SENSITIVE;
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
                    sens_login_refuse();
                    if (c == ':') other_io = 1;                 /* -: is --next */
                    if (level < CMD_SENSITIVE) level = CMD_SENSITIVE;
                    break;
                }
                /* A value-taking letter: the rest of the word, or the next
                 * word. */
                val[0] = '\0';
                const char *v = ts + i + 1;
                size_t vl = tl - i - 1;
                if (vl > 0 || next_token(&scan, &v, &vl)) tok_unquote(v, vl, val, sizeof val);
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
                    else if (curl_header_is_login(val)) sens_login_value(v, vl);
                    break;
                case 'u':
                    sens_login_value(v, vl);
                    break;
                case 'b':
                    if (val[0] == '@' || !strchr(val, '=')) level = CMD_WRITE;
                    break;
                case 'w':
                    if (strstr(val, "%output{")) { level = CMD_WRITE; other_io = 1; }
                    else if (val[0] == '@') {
                        other_io = 1;
                        if (level < CMD_SENSITIVE) level = CMD_SENSITIVE;
                    }
                    break;
                case 'K':
                    sens_login_refuse();
                    other_io = 1;
                    if (level < CMD_SENSITIVE) level = CMD_SENSITIVE;
                    break;
                default:        /* A e m x E r C U: values that stay local */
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
     * another program, config or tree: SENSITIVE), then the subcommand. Only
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
                if (level < CMD_SENSITIVE) level = CMD_SENSITIVE;
                continue;
            }
            if (ts[0] != '-') { sub_s = ts; sub_l = tl; break; }
            if (tok_eq(ts, tl, "-C")) {
                const char *v; size_t vl;
                (void)next_token(&scan, &v, &vl);
                continue;
            }
            if (tok_in_list(ts, tl, git_safe_globals)) continue;
            if (level < CMD_SENSITIVE) level = CMD_SENSITIVE;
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
     * SENSITIVE. */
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
                if (level < CMD_SENSITIVE) level = CMD_SENSITIVE;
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
                if (level < CMD_SENSITIVE) level = CMD_SENSITIVE;
                continue;
            }
            if (ip_globals[found].unknown && level < CMD_SENSITIVE) level = CMD_SENSITIVE;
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
         * iproute2) makes ip exit with an error: SENSITIVE, not a verb rule. */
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
                if (level < CMD_SENSITIVE) level = CMD_SENSITIVE;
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
        if (level == CMD_SENSITIVE && reason_buf && reason_buf_size > 0)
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
            if (trunc && level < CMD_SENSITIVE) level = CMD_SENSITIVE;
            if (!operands_only && tok_has_active_expansion(rs, (size_t)(re - rs))) {
                if (level < CMD_SENSITIVE) level = CMD_SENSITIVE;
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
                    wlv = CMD_SENSITIVE;
                    script_seen = 1;
                    if (tok_eq(w, wl, "--file")) expect_value = 1;
                } else if (tok_eq(w, wl, "--line-length")) {
                    expect_value = 1;
                } else if (!tok_prefix(w, wl, "--line-length=") &&
                           !sed_is_safe_long_flag(w, wl)) {
                    wlv = CMD_SENSITIVE;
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
                        wlv = CMD_SENSITIVE;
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
                    wlv = CMD_SENSITIVE;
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
        /* Not a read command in any form -- at least SENSITIVE, WRITE if
         * "-i" (in-place edit, any spelling incl. combined "-pie", "-0pi")
         * appears anywhere in a short flag cluster. */
        CmdSafetyLevel level = CMD_SENSITIVE;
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
                return redir;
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
                if (level < CMD_SENSITIVE) level = CMD_SENSITIVE;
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
                    if (level < CMD_SENSITIVE) level = CMD_SENSITIVE;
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
                    if (sub < CMD_SENSITIVE) sub = CMD_SENSITIVE;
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
            if (level < CMD_SENSITIVE) level = CMD_SENSITIVE;
        }
        if (has_sudo && level < CMD_WRITE) level = CMD_WRITE;
        if (reason_buf && reason_buf_size > 0 && level > CMD_READ)
            snprintf(reason_buf, reason_buf_size,
                     "find: primary outside the known-safe set, or -exec/-fprint*");
        return level > redir ? level : redir;
    }

    /* sort: -o/--output (and any abbreviation of it) writes a file;
     * --compress-program and every other unlisted flag are SENSITIVE. */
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

    /* history: bare or "history N" lists. -p only expands (SENSITIVE); every
     * other option (-c -w -d -a -r -n -s, however combined) changes the
     * history list or file. */
    if (tok_eq(base1, base1_len, "history")) {
        const char *scan = p;
        const char *ts;
        size_t tl;
        CmdSafetyLevel level = CMD_READ;
        while (next_token(&scan, &ts, &tl)) {
            if (tok_is_obscured_flag(ts, tl)) {
                if (level < CMD_SENSITIVE) level = CMD_SENSITIVE;
            } else if (tok_eq(ts, tl, "-p")) {
                if (level < CMD_SENSITIVE) level = CMD_SENSITIVE;
            } else if (ts[0] == '-') {
                level = CMD_WRITE;
            } else {
                size_t k = 0;
                while (k < tl && isdigit((unsigned char)ts[k])) k++;
                if (k != tl && level < CMD_SENSITIVE) level = CMD_SENSITIVE;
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
     * is SENSITIVE. */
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
            if (!ok && level < CMD_SENSITIVE) level = CMD_SENSITIVE;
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
     * or linux_read_cmds below; anything else is honestly CMD_SENSITIVE,
     * combined with whatever scan_redirects already found -- a redirect
     * still raises SENSITIVE to WRITE ("frobnicate > /etc/passwd" is WRITE,
     * not SENSITIVE, because the redirect itself writes regardless of
     * whether "frobnicate" is recognised). */
    if (tok_in_list(base1, base1_len, linux_read_cmds))
        return redir;

    {
        CmdSafetyLevel level = CMD_SENSITIVE;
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

/* One segment, its first word as written. What its rules decided is never
 * below an output redirect, nor below WRITE behind sudo, su or doas. */
static CmdSafetyLevel classify_linux_segment_raw(const char *seg, size_t seg_len,
                                                  char *reason_buf, size_t reason_buf_size)
{
    CmdSafetyLevel level = classify_linux_segment_rules(seg, seg_len, reason_buf, reason_buf_size);
    if (level == CMD_CRITICAL) return level;
    const char *p = seg, *ts;
    size_t tl, bl;
    if (next_token(&p, &ts, &tl)) {
        static const char *const again[] = { "sudo", "su", "doas", NULL };
        const char *base = strip_path(ts, tl, &bl);
        if (tok_eq(base, bl, "su")) {
            char why[256];
            CmdSafetyLevel ran = su_command_level(p, seg + seg_len, why, sizeof why);
            if (ran > CMD_WRITE) {
                if (reason_buf && reason_buf_size > 0) snprintf(reason_buf, reason_buf_size, "%s", why);
                return ran;
            }
        }
        if (tok_in_list(base, bl, again)) {
            p = sudo_skip_flags(p, tok_eq(base, bl, "doas"));
            if (level < CMD_WRITE && reason_buf && reason_buf_size > 0) {
                const char *look = p;
                if (next_token(&look, &ts, &tl))
                    snprintf(reason_buf, reason_buf_size, "sudo escalation of %.*s", (int)tl, ts);
            }
            /* "sudo su - x -c 'reboot'", "sudo sudo reboot" */
            const char *next = p;
            if (next_token(&next, &ts, &tl) && ts < seg + seg_len) {
                base = strip_path(ts, tl, &bl);
                if (tok_in_list(base, bl, again)) {
                    char why[256];
                    CmdSafetyLevel ran = classify_linux_segment(ts, (size_t)(seg + seg_len - ts),
                                                                why, sizeof why);
                    if (ran > CMD_WRITE) {
                        if (reason_buf && reason_buf_size > 0)
                            snprintf(reason_buf, reason_buf_size, "%s", why);
                        return ran;
                    }
                }
            }
            return CMD_WRITE;
        }
    }
    if (level >= CMD_WRITE) return level;
    CmdSafetyLevel redir = scan_redirects(seg, seg_len);
    return level > redir ? level : redir;
}
