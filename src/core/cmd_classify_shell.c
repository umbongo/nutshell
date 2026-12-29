/* src/core/cmd_classify_shell.c -- The shell constructs that make a segment
 * more than its first command: command substitution, output redirection, the
 * target of a pipe, and the wrappers that run a command line of their own (sh
 * -c, eval, watch, xargs, parallel). An inner line goes back through
 * classify_core(). */
#include "cmd_classify_internal.h"
#include <string.h>
#include <stdio.h>

/* Recursion depth of classify_core() through command substitutions and the
 * command-line wrappers (sh -c, eval, watch, xargs). */
static _Thread_local int subst_depth = 0;

/* Set while the inner text of a command substitution is classified: that
 * text is part of the outer segment, whose path and variable scan has
 * already read it, so only the context-dependent UNC scan runs again. */
_Thread_local int sens_in_subst = 0;

/* The classes of the inner command lines a wrapper ran for the segment being
 * classified (sh -c BODY, eval, watch, xargs). classify_pass() clears it
 * before each segment and ORs it into the segment's mask afterwards, so an
 * inner command's whole mask survives the recursion, not only its level. */
_Thread_local unsigned seg_inner_mask = 0;

/* ----- Command substitution -----
 * "$(" (POSIX and PowerShell), a POSIX backtick, bash 5.3's "${ cmd; }" and
 * "${| cmd; }", "<(" / ">(" (and zsh's "=("), and -- on an unresolved
 * platform, where the command may reach PowerShell -- any unquoted "("
 * (PowerShell's "(...)" and "@(...)" run the command inside them as part of
 * an argument; so does fish's). What such a segment runs is not visible to
 * the per-segment rules, so it is never READ; the inner command is also
 * classified in full (up to a small nesting depth) and the segment gets its
 * level if that is worse. */

typedef enum { SUBST_PAREN, SUBST_BACKTICK, SUBST_BRACE } SubstKind;

/* The '}' that ends the "${NAME...}" whose text starts at p, or end. */
static const char *param_close(const char *p, const char *end, QuoteMode mode)
{
    QuoteScan qs;
    int depth = 1;
    quote_scan_init(&qs, mode);
    while (p < end) {
        const char *here = p;
        if (!quote_step(&qs, &p, end)) continue;
        if (*here == '$' && p < end && *p == '{') { depth++; p++; }
        else if (*here == '}' && --depth == 0) return here;
    }
    return end;
}

/* 1 when "${" followed by this character runs a command (bash 5.3). */
static int brace_runs(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '|'; }

/* The '}' that ends a "${ cmd; }" whose command starts at p, or end. Bash
 * takes it for a '}' only where a command may start, and "{" opens a group
 * there; where the two cannot be told apart this ends too late, never too
 * early. */
static const char *brace_close(const char *p, const char *end, QuoteMode mode)
{
    QuoteScan qs;
    int depth = 1;
    char last = ';';                        /* the last character that is no blank */
    quote_scan_init(&qs, mode);
    while (p < end) {
        const char *here = p;
        if (!quote_step(&qs, &p, end)) { last = 'x'; continue; }
        char c = *here;
        if (c == ' ' || c == '\t' || c == '\r') continue;
        if (c == '$' && p < end && *p == '{') {
            if (p + 1 < end && brace_runs(p[1])) { depth++; p += 2; last = ';'; continue; }
            p = param_close(p + 1, end, mode);
            if (p < end) p++;
            c = 'x';
        } else if (c == '{' && (p >= end || brace_runs(*p))) {
            depth++;
            c = ';';
        } else if (c == '}' && strchr(";&\n)}", last) && --depth == 0) {
            return here;
        }
        last = c;
    }
    return end;
}

/* 1 when s[0..n) holds the word lit. */
static int text_has_word(const char *s, size_t n, const char *lit)
{
    size_t l = strlen(lit);
    for (size_t i = 0; i + l <= n; i++)
        if (memcmp(s + i, lit, l) == 0 && (i == 0 || strchr(" \t\n;(", s[i - 1])) &&
            (i + l == n || strchr(" \t\n;)", s[i + l])))
            return 1;
    return 0;
}

/* Classifies the text between open (just after what opens the substitution)
 * and its matching close, read with mode. *resume is set just past the close
 * (or to end), so the caller's scan does not revisit the inner text. */
static CmdSafetyLevel inner_level(const char *open, const char *end, QuoteMode mode,
                                  SubstKind kind, CmdPlatform platform,
                                  const char **resume,
                                  unsigned *mask_out, char *reason, size_t reason_cap)
{
    char buf[1024];
    const char *p = open;
    const char *close = end;
    *resume = end;
    if (kind == SUBST_BACKTICK) {
        while (p < end) {
            if (*p == '\\' && p + 1 < end) { p += 2; continue; }
            if (*p == '`') { close = p; break; }
            p++;
        }
    } else if (kind == SUBST_BRACE) {
        close = brace_close(open, end, mode);
    } else {
        QuoteScan qs;
        int depth = 1;
        quote_scan_init(&qs, mode);
        while (p < end) {
            const char *here = p;
            if (!quote_step(&qs, &p, end)) continue;
            if (*here == '(') depth++;
            else if (*here == ')' && --depth == 0) {
                /* the ')' of a case label: "$(case x in x) cmd;; esac)" */
                size_t sofar = (size_t)(here - open);
                if (text_has_word(open, sofar, "case") && !text_has_word(open, sofar, "esac")) {
                    depth = 1;
                    continue;
                }
                close = here;
                break;
            }
        }
    }
    if (close < end) *resume = close + 1;
    size_t n = (size_t)(close - open);
    if (reason && reason_cap > 0) reason[0] = '\0';
    *mask_out = 0;
    if (n == 0 || n >= sizeof buf || subst_depth >= 4) {
        *mask_out = CMD_MASK_OF(CMD_SENSITIVE);
        sens_flow_unread(open, n);
        return CMD_SENSITIVE;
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
    return lvl < CMD_SENSITIVE ? CMD_SENSITIVE : lvl;
}

/* One substitution found by seg_substitution_level_mode(): classifies its
 * inner command (advancing *resume past it) and folds the level, the mask
 * and, when it is the worst so far, the reason into the caller's totals. */
static void subst_fold(const char *open, const char *end, QuoteMode mode, SubstKind kind,
                       CmdPlatform platform, const char **resume,
                       CmdSafetyLevel *worst, unsigned *mask_out,
                       char *reason, size_t reason_cap)
{
    char inner_reason[256];
    unsigned inner_mask = 0;
    CmdSafetyLevel l = inner_level(open, end, mode, kind, platform, resume,
                                   &inner_mask, inner_reason, sizeof inner_reason);
    *mask_out |= inner_mask;
    if (l > *worst) {
        *worst = l;
        if (reason && reason_cap > 0) snprintf(reason, reason_cap, "%s", inner_reason);
    }
}

/* An expansion that can run what a variable holds: "${x@P}" reads it as a
 * prompt, and zsh's "${(e)x}" expands it again. p is just past the "${". */
static int param_runs_value(const char *p, const char *close)
{
    if (p < close && *p == '(') return 1;
    return close - p > 2 && close[-1] == 'P' && close[-2] == '@';
}

/* 1 when a here-document that the shell expands starts at p ("<<EOF", not
 * "<<'EOF'" nor "<<<"). */
static int opens_heredoc(const char *seg, const char *p, const char *end)
{
    if (end - p < 3 || p[0] != '<' || p[1] != '<' || p[2] == '<' || (p > seg && p[-1] == '<')) return 0;
    p += 2;
    if (*p == '-') p++;
    while (p < end && (*p == ' ' || *p == '\t')) p++;
    for (; p < end && !strchr(" \t\n;|&", *p); p++)
        if (*p == '\'' || *p == '"' || *p == '\\') return 0;
    return 1;
}

/* CMD_READ when the segment has no substitution under mode, else at least
 * CMD_SENSITIVE (the inner command's level when that is worse). *mask_out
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
    int doc = 0;                    /* 1 a here-document comes after this line, 2 inside it */
    int comment = 0;
    const char *param = seg;        /* up to here the text is inside "${...}", where a
                                     * single quote does not stop a substitution */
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
        if (in_sq && (p >= param || c == '\'')) {
            if (c == '\'') in_sq = 0;
            p++;
            continue;
        }
        if (c == '\n' && doc == 1) { doc = 2; in_dq = 0; }
        if (c == esc && !in_sq) { p += (p + 1 < end) ? 2 : 1; continue; }
        if (c == '\'' && !in_dq && doc != 2) { in_sq = 1; p++; continue; }
        if (c == '"' && !in_sq && doc != 2) { in_dq = !in_dq; p++; continue; }
        if (c == '`') { /* POSIX command substitution */
            subst_fold(p + 1, end, mode, SUBST_BACKTICK, platform, &p, &worst, mask_out,
                       reason, reason_cap);
            continue;
        }
        if ((c == '$' || c == '<' || c == '>') && p + 1 < end && p[1] == '(') {
            subst_fold(p + 2, end, mode, SUBST_PAREN, platform, &p, &worst, mask_out,
                       reason, reason_cap);
            continue;
        }
        if (c == '$' && p + 1 < end && p[1] == '{') {
            if (p + 2 >= end || brace_runs(p[2])) {
                const char *open = p + 2 < end ? p + 3 : end;
                subst_fold(open, end, mode, SUBST_BRACE, platform, &p, &worst, mask_out,
                           reason, reason_cap);
                continue;
            }
            const char *close = param_close(p + 2, end, mode);
            if (param_runs_value(p + 2, close)) {
                *mask_out |= CMD_MASK_OF(CMD_SENSITIVE);
                if (worst < CMD_SENSITIVE) worst = CMD_SENSITIVE;
            }
            if (close > param) param = close;
            p += 2;
            continue;
        }
        if (!in_dq && !in_sq && !doc && mode == QMODE_POSIX && opens_heredoc(seg, p, end)) doc = 1;
        /* A word that is a "(...)": PowerShell, and fish. zsh's "=(...)" is
         * a word of its own too; "a=(1 2)" is an array. */
        int word_start = p == seg || p[-1] == ' ' || p[-1] == '\t';
        if (c == '#' && word_start && !in_dq && !in_sq) comment = 1;
        const char *paren = c == '=' && word_start && p + 1 < end && p[1] == '(' ? p + 1 : p;
        if (*paren == '(' && !in_dq && !in_sq &&
            (platform == CMD_PLATFORM_UNKNOWN ? (mode == QMODE_PWSH || paren != p)
             : platform == CMD_PLATFORM_LINUX && word_start && p > seg && !comment)) {
            subst_fold(paren + 1, end, mode, SUBST_PAREN, platform, &p, &worst, mask_out,
                       reason, reason_cap);
            continue;
        }
        p++;
    }
    return worst;
}

CmdSafetyLevel seg_substitution_level(const char *seg, size_t seg_len,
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
CmdSafetyLevel scan_redirects(const char *seg, size_t seg_len)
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
int tok_is_iex_or_invoke_expression(const char *tok, size_t len)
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

CmdSafetyLevel scan_pipe_target(const char *seg)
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

    /* Peel off wrapper commands and their flags/assignments to find the
     * real interpreter: "curl x | sudo -u root bash", "curl x | env sh". */
    while (tok_is_pipe_wrapper(base, base_len)) {
        int doas = tok_eq(base, base_len, "doas");
        if (doas || tok_eq(base, base_len, "sudo")) {
            const char *cmd = sudo_skip_flags(p, doas);
            const char *look = cmd;
            /* "sudo tee ..." writes as root through what looks like an
             * ordinary pipe target. */
            if (next_token(&look, &tok_start, &tok_len) && tok_eq(tok_start, tok_len, "tee"))
                return CMD_CRITICAL;
            /* An interpreter's name counts as an option's value too. */
            while (p < cmd && next_token(&p, &tok_start, &tok_len) && tok_start < cmd) {
                base = strip_path(tok_start, tok_len, &base_len);
                if (is_critical_pipe_interpreter(base, base_len)) return CMD_CRITICAL;
            }
            p = cmd;
        }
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

/* ----- Command-line wrappers: sh -c, eval, watch, xargs, parallel -----
 * Each runs a command line the per-word rules cannot see. The inner line is
 * classified in full by classify_core() under the substitution depth limit,
 * as a POSIX shell reads it (so the platform is Linux whatever the host), and
 * its whole mask is kept in seg_inner_mask for classify_pass() to OR into the
 * segment's mask. */

/* Classifies an inner command line. An empty line or one nested past the
 * depth limit is SENSITIVE. */
static CmdSafetyLevel classify_inner_line_on(const char *line, CmdPlatform platform,
                                             char *reason, size_t cap)
{
    if (reason && cap > 0) reason[0] = '\0';
    if (!line[0] || subst_depth >= 4) {
        seg_inner_mask |= CMD_MASK_OF(CMD_SENSITIVE);
        sens_flow_unread(line, strlen(line));
        if (reason && cap > 0)
            snprintf(reason, cap, line[0] ? "nested too deeply to classify"
                                          : "empty command line");
        return CMD_SENSITIVE;
    }
    QuoteMode saved = tok_mode;
    unsigned saved_mask = seg_inner_mask;
    unsigned inner_mask = 0;
    /* The inner line is a rewritten copy (words unquoted and joined), not
     * text the outer scan has read: it gets the full scan. */
    int saved_in_subst = sens_in_subst;
    subst_depth++;
    sens_in_subst = 0;
    CmdSafetyLevel lvl = classify_core(line, platform, reason, cap, &inner_mask);
    sens_in_subst = saved_in_subst;
    subst_depth--;
    tok_mode = saved;
    seg_inner_mask = saved_mask | inner_mask;
    return lvl;
}

static CmdSafetyLevel classify_inner_line(const char *line, char *reason, size_t cap)
{
    return classify_inner_line_on(line, CMD_PLATFORM_LINUX, reason, cap);
}

/* The same for a line that a shell further into the segment runs ("then ssh h
 * 'reboot'"): read as the segment is, since it may be PowerShell's or cmd's. */
CmdSafetyLevel classify_quoted_line(const char *line, char *reason, size_t cap)
{
    return classify_inner_line_on(line, sens_caret_ruleset ? CMD_PLATFORM_UNKNOWN : CMD_PLATFORM_LINUX,
                                  reason, cap);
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

/* The words from scan to seg_end as one command line, the way ssh hands them to
 * the other host. *trunc is set when they do not all fit. */
CmdSafetyLevel classify_joined_words(const char *scan, const char *seg_end, char *reason, size_t cap)
{
    char line[1024];
    int trunc = 0;
    if (reason && cap > 0) reason[0] = '\0';
    if (!join_words(scan, seg_end, line, sizeof line, 0, &trunc)) return CMD_READ;
    return classify_quoted_line(line, reason, cap);
}

/* su, runuser and sg: the command line after -c, wherever the user's name
 * stands ("su root -c 'reboot'", "su - x -lc ls"). p is just past the name of
 * the command. CMD_READ when there is none. */
CmdSafetyLevel su_command_level(const char *p, const char *seg_end, char *reason, size_t cap)
{
    char w[1024];
    int trunc = 0, want = 0;
    const char *rs, *re;
    CmdSafetyLevel worst = CMD_READ;
    while (next_shell_word(&p, seg_end, w, sizeof w, &trunc, &rs, &re)) {
        const char *line = want ? w : NULL;
        want = 0;
        if (!line && w[0] == '-') {
            static const char *const longs[] = { "--command", "--session-command", NULL };
            size_t nl = strcspn(w, "=");
            if (tok_in_list(w, nl, longs)) {
                if (w[nl]) line = w + nl + 1;
                else want = 1;
            } else if (w[1] != '-') {
                const char *c = strchr(w, 'c');
                if (c && c[1]) line = c + 1;
                else if (c) want = 1;
            }
        }
        if (!line) continue;
        char why[256];
        CmdSafetyLevel l = classify_inner_line(line, why, sizeof why);
        if (trunc && l < CMD_SENSITIVE) l = CMD_SENSITIVE;
        if (l > worst) {
            worst = l;
            if (reason && cap > 0) snprintf(reason, cap, "%s", why);
        }
    }
    return worst;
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
int classify_line_wrapper(const char *base, size_t bl, const char *p,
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
            *lvl = CMD_SENSITIVE;
            snprintf(reason, cap, "%.*s -c without a command line", (int)bl, base);
            return 1;
        }
        *lvl = classify_inner_line(line, inner_reason, sizeof inner_reason);
        if ((trunc || positional) && *lvl < CMD_SENSITIVE) *lvl = CMD_SENSITIVE;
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
            *lvl = CMD_SENSITIVE;
            snprintf(reason, cap, "eval without a command line");
            return 1;
        }
        *lvl = classify_inner_line(line, inner_reason, sizeof inner_reason);
        if (trunc && *lvl < CMD_SENSITIVE) *lvl = CMD_SENSITIVE;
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
                     : CMD_SENSITIVE;
        if (!words) snprintf(reason, cap, "watch without a command");
        else if (trunc || inner_reason[0])
            snprintf(reason, cap, "watch: %s",
                     trunc ? "command line too long to classify" : inner_reason);
        if ((unknown_flag || trunc) && *lvl < CMD_SENSITIVE) *lvl = CMD_SENSITIVE;
        if (unknown_flag && *lvl == CMD_SENSITIVE && (!words || !inner_reason[0]))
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
            if (trunc && wl < CMD_SENSITIVE) wl = CMD_SENSITIVE;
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
