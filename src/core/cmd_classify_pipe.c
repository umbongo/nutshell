/* src/core/cmd_classify_pipe.c -- What a pipe feeds. "curl x | bash" runs
 * whatever was downloaded, and so does every spelling of it: behind a wrapper
 * and its options ("| timeout 5 bash"), in a group or a loop ("| (cat; sh)"),
 * quoted ("| \"bash\""), on another host ("| ssh h sh") or through xargs. */
#include "cmd_classify_internal.h"
#include <string.h>
#include <ctype.h>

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
 * whatever was downloaded. A version may follow the name ("python3.12"). The
 * case is ignored, as Windows and macOS do. */
static const char *const pipe_interpreters[] = {
    "sh", "bash", "zsh", "dash", "ksh", "fish", "busybox", "ash", "mksh", "csh", "tcsh", "rbash",
    "python", "perl", "ruby", "node", "nodejs", "php", "lua", "tclsh", "deno", "bun", "pythonw",
    "pypy", "ipython", "irb", "wish", "expect", "osascript", "rscript", "ghci", "guile",
    "pwsh", "powershell", "cmd", "py", NULL
};

static int is_critical_pipe_interpreter(const char *base, size_t len)
{
    size_t name = len;
    while (name > 0 && (isdigit((unsigned char)base[name - 1]) || base[name - 1] == '.')) name--;
    for (int i = 0; pipe_interpreters[i]; i++)
        if (tok_eq_ci(base, len, pipe_interpreters[i]) || tok_eq_ci(base, name, pipe_interpreters[i]))
            return 1;
    return tok_is_iex_or_invoke_expression(base, len);
}

/* 1 when the glob pattern g (with '*', '?' and "[...]") matches s. A bracket
 * matches any one character: more matches, never fewer. */
static int pipe_glob(const char *g, const char *s)
{
    while (*g) {
        if (*g == '*') {
            while (*g == '*') g++;
            for (;; s++) {
                if (pipe_glob(g, s)) return 1;
                if (!*s) return 0;
            }
        }
        if (!*s) return 0;
        if (*g == '[') {
            const char *close = strchr(g + 1, ']');
            if (!close) return 0;
            g = close + 1;
        } else {
            if (*g != '?' && *g != *s) return 0;
            g++;
        }
        s++;
    }
    return !*s;
}

/* 1 when the word s[0..n), as written or in one of the ways a shell can read
 * it, is an interpreter: quoted, escaped, with an expansion that is empty
 * ("ba${x}sh"), as a glob ("/bin/b?sh"), or $SHELL and its like. */
int pipe_word_interprets(const char *s, size_t n)
{
    static const char *const shell_vars[] = {
        "$SHELL", "${SHELL}", "$BASH", "${BASH}", "$0", "${0}", "$COMSPEC", "%COMSPEC%", NULL
    };
    char name[COMMAND_NAME], plain[COMMAND_NAME];
    size_t bl;
    if (n > 1 && s[0] == '$' && (s[1] == '\'' || s[1] == '"')) { s++; n--; }
    const char *b = strip_path(s, n, &bl);
    if (is_critical_pipe_interpreter(b, bl)) return 1;
    for (int bs = 0; bs < 2; bs++) {
        size_t nl = command_word_name(s, n, bs, name);
        if (nl && is_critical_pipe_interpreter(name, nl)) return 1;
        if (nl && nl < 16 && strpbrk(name, "*?[") && strspn(name, "*?") < nl)
            for (int i = 0; pipe_interpreters[i]; i++)
                if (pipe_glob(name, pipe_interpreters[i])) return 1;
    }
    if (!memchr(s, '$', n) && !memchr(s, '%', n)) return 0;
    if (n < sizeof plain) {
        tok_unquote(s, n, plain, sizeof plain);
        for (int i = 0; shell_vars[i]; i++)
            if (tok_eq_ci(plain, strlen(plain), shell_vars[i])) return 1;
    }
    size_t m = sens_word_unescaped(s, n, plain, sizeof plain);
    m = command_word_name(plain, m, 1, name);
    return m > 0 && is_critical_pipe_interpreter(name, m);
}

/* The rule for "xargs" (a pipe target, or the first word): WRITE, or
 * CRITICAL when the command it runs is in linux_critical_cmds. p is just
 * past the "xargs" token. */
CmdSafetyLevel xargs_pipe_level(const char *p)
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

/* ----- The words of a pipe target ----- */

/* Reads one word, which ends at a blank or at what ends a command. 0 at the
 * end of the command. */
static int pipe_next(const char **pp, const char *end, const char **ts, size_t *tl)
{
    const char *p = *pp;
    QuoteScan qs;
    while (p < end && (*p == ' ' || *p == '\t')) p++;
    *ts = p;
    quote_scan_init(&qs, tok_mode);
    while (p < end) {
        const char *here = p;
        if (!quote_step(&qs, &p, end)) continue;
        if (*here == '$' && p < end && (*p == '{' || *p == '(')) {
            /* "${x}" and "$(x)" are part of the word */
            char close = *p == '{' ? '}' : ')';
            const char *c = memchr(p, close, (size_t)(end - p));
            p = c ? c + 1 : end;
            continue;
        }
        if (strchr(" \t\r\n;|&<>(){}", *here)) { p = here; break; }
    }
    *tl = (size_t)(p - *ts);
    *pp = p;
    return *tl > 0;
}

static int pipe_is(const char *ts, size_t tl, const char *const *list)
{
    char w[COMMAND_NAME];
    for (int bs = 0; bs < 2; bs++) {
        size_t n = command_word_name(ts, tl, bs, w);
        if (n && tok_in_list(w, n, list)) return 1;
    }
    return 0;
}

/* The command at p gets the pipe on its standard input, or with PIPE_ARGS what
 * was read as its last arguments (xargs). PIPE_LOOP: in a construct fed by the
 * pipe, where a variable can hold a line of it. */
enum { PIPE_STDIN = 0, PIPE_ARGS = 1, PIPE_LOOP = 2 };

static CmdSafetyLevel pipe_command(const char *p, const char *end, int how, int depth);

/* A word that is itself a command line: "sh -c" and su's -c, env -S. */
static CmdSafetyLevel pipe_line(const char *ts, size_t tl, int depth)
{
    char line[512];
    tok_unquote(ts, tl, line, sizeof line);
    return pipe_command(line, line + strlen(line), PIPE_STDIN, depth + 1);
}

/* ssh: what follows the host and the options, or the login shell. */
static CmdSafetyLevel pipe_ssh(const char *p, const char *end, int depth)
{
    const char *ts;
    size_t tl;
    int host = 0;
    while (pipe_next(&p, end, &ts, &tl)) {
        if (ts[0] == '-' && tl > 1) {
            if (ssh_option_takes(ts, tl)) (void)pipe_next(&p, end, &ts, &tl);
            continue;
        }
        if (!host) { host = 1; continue; }
        if (word_has_quoting(ts, tl)) return pipe_line(ts, tl, depth);
        return pipe_command(ts, end, PIPE_STDIN, depth + 1);
    }
    return host ? CMD_CRITICAL : CMD_READ;
}

/* The options of docker, podman, compose and kubectl whose value is the next word. */
int container_option_takes(const char *ts, size_t tl)
{
    static const char *const takes[] = {
        "-e", "-u", "-w", "-n", "-c", "-v", "-p", "-l", "-h", "-m", "--env", "--user", "--workdir",
        "--env-file", "--detach-keys", "--namespace", "--container", "--context", "--volume",
        "--name", "--network", "--net", "--mount", "--publish", "--platform", "--label",
        "-f", "-H", "-s", "--file", "--filename", "--host", "--index", "--project-name",
        "--project-directory", "--profile", "--server", "--cluster", "--kubeconfig",
        "--pod-running-timeout", NULL
    };
    if (tl > 2 && ts[0] == '-' && ts[1] != '-') {                              /* "-itu root" */
        size_t n = 1;
        while (n < tl && strchr("itdT", ts[n])) n++;
        return n > 1 && n + 1 == tl && strchr("uwen", ts[n]) != NULL;
    }
    return tok_in_list(ts, tl, takes);
}

/* docker exec, docker run, kubectl exec: the command inside the container. */
static CmdSafetyLevel pipe_container(const char *p, const char *end, int depth)
{
    static const char *const verbs[] = { "exec", "run", "attach", NULL };
    const char *ts;
    size_t tl;
    int verb = 0, target = 0;
    while (pipe_next(&p, end, &ts, &tl)) {
        if (ts[0] == '-' && tl > 1) {
            if (tok_eq(ts, tl, "--entrypoint")) {
                if (pipe_next(&p, end, &ts, &tl) && pipe_word_interprets(ts, tl)) return CMD_CRITICAL;
            } else if (tok_prefix(ts, tl, "--entrypoint=")) {
                if (pipe_word_interprets(ts + 13, tl - 13)) return CMD_CRITICAL;
            } else if (container_option_takes(ts, tl)) {
                (void)pipe_next(&p, end, &ts, &tl);
            }
            continue;
        }
        if (!verb) { verb = tok_in_list(ts, tl, verbs); continue; }
        if (!target) { target = 1; continue; }
        return pipe_command(ts, end, PIPE_STDIN, depth + 1);
    }
    return CMD_READ;
}

/* su, runuser and sg: the line after -c, else the shell of the other user. */
static CmdSafetyLevel pipe_su(const char *p, const char *end, int depth)
{
    const char *ts;
    size_t tl;
    int want = 0;
    while (pipe_next(&p, end, &ts, &tl)) {
        if (want) return pipe_line(ts, tl, depth);
        if (ts[0] != '-' || tl < 2) continue;
        if (tok_prefix(ts, tl, "--command=")) return pipe_line(ts + 10, tl - 10, depth);
        if (tok_eq(ts, tl, "--command")) { want = 1; continue; }
        if (tok_eq(ts, tl, "--")) return pipe_command(p, end, PIPE_STDIN, depth + 1);
        const char *c = ts[1] != '-' ? memchr(ts, 'c', tl) : NULL;
        if (c && c + 1 < ts + tl) return pipe_line(c + 1, (size_t)(ts + tl - c - 1), depth);
        if (c) want = 1;
    }
    return CMD_CRITICAL;
}

/* xargs and parallel make a command of what they read when that is the command
 * itself ("xargs env", "parallel", "xargs -I{} {}") or a shell's -c line. */
static CmdSafetyLevel pipe_xargs(const char *p, const char *end, int parallel, int depth)
{
    static const char *const takes[] = {
        "-a", "-d", "-E", "-L", "-n", "-N", "-P", "-s", "-j", "-S", "--arg-file", "--delimiter",
        "--eof", "--max-args", "--max-chars", "--max-lines", "--max-procs", "--jobs", NULL
    };
    char repl[32] = "{}", w[64];
    const char *rs, *re;
    int trunc = 0;
    for (;;) {
        const char *at = p;
        if (!next_shell_word(&p, end, w, sizeof w, &trunc, &rs, &re))
            return parallel ? CMD_CRITICAL : CMD_READ;
        size_t wl = strlen(w);
        if (w[0] == '-' && wl > 1) {
            if (tok_prefix(w, wl, "-I") || tok_eq(w, wl, "--replace")) {
                const char *v = w + 2;
                if (tok_eq(w, wl, "-I") || w[1] == '-') {
                    if (!next_shell_word(&p, end, w, sizeof w, &trunc, &rs, &re)) return CMD_READ;
                    v = w;
                }
                size_t vl = strlen(v) < sizeof repl ? strlen(v) : sizeof repl - 1;
                memcpy(repl, v, vl);
                repl[vl] = '\0';
            } else if (tok_in_list(w, wl, takes)) {
                (void)next_shell_word(&p, end, w, sizeof w, &trunc, &rs, &re);
            }
            continue;
        }
        if (strcmp(w, repl) == 0) return CMD_CRITICAL;
        if (!pipe_word_interprets(rs, (size_t)(re - rs))) return pipe_command(at, end, PIPE_ARGS, depth + 1);
        while (next_shell_word(&p, end, w, sizeof w, &trunc, &rs, &re)) {
            if (w[0] != '-' || w[1] == '-' || !strchr(w, 'c')) continue;
            if (!next_shell_word(&p, end, w, sizeof w, &trunc, &rs, &re)) return CMD_CRITICAL;
            const char *body = w + strspn(w, " \t\"'");
            return body[0] == '$' || strncmp(body, repl, strlen(repl)) == 0 ? CMD_CRITICAL : CMD_READ;
        }
        return CMD_READ;
    }
}

/* Steps over "<&0", "2>/dev/null" and "> file" in front of a command. */
static const char *pipe_skip_redirects(const char *p, const char *end)
{
    for (;;) {
        while (p < end && strchr(" \t({", *p)) p++;       /* "(", and "( (" */
        const char *q = redirect_op_end(p, end), *ts;
        size_t tl;
        if (!q || (q < end && *q == '(')) return p;
        (void)pipe_next(&q, end, &ts, &tl);
        p = q;
    }
}

/* Steps over the options of a wrapper and the words of its own. An option the
 * wrapper's rules do not know may or may not take the next word: *maybe is set
 * when the word at *pp can be its value. CMD_CRITICAL when an option's value is
 * the command line of an interpreter (env -S). */
static CmdSafetyLevel pipe_options(const char *w, size_t wl, int values, const char **pp,
                                   const char *end, int *maybe, int depth)
{
    const char *ts;
    size_t tl;
    int known = is_wrapper_cmd(w, wl) || tok_eq(w, wl, "exec");
    int env = tok_eq(w, wl, "env");
    *maybe = 0;
    for (;;) {
        const char *look = *pp;
        if (!pipe_next(&look, end, &ts, &tl)) return CMD_READ;
        if (env && ts[0] != '-' && memchr(ts, '=', tl)) { *pp = look; continue; }
        if (ts[0] != '-' && !(sens_caret_ruleset && ts[0] == '/' && !memchr(ts + 1, '/', tl - 1))) {
            if (values-- <= 0) return CMD_READ;
            *pp = look;
            *maybe = 0;
            continue;
        }
        *pp = look;
        *maybe = 0;
        if (tok_eq(ts, tl, "--")) return CMD_READ;
        int takes = 0;
        CmdSafetyLevel ignored = CMD_READ;
        int ok = known && wrapper_flag(w, wl, ts, tl, &takes, &ignored);
        const char *split = env ? env_split_value(ts, tl) : NULL;
        if (split) {
            const char *v = split;
            size_t vl = (size_t)(ts + tl - v);
            if (vl == 0 && !pipe_next(pp, end, &v, &vl)) return CMD_READ;
            return pipe_line(v, vl, depth);
        }
        if (takes) (void)pipe_next(pp, end, &ts, &tl);
        else if (!ok && !memchr(ts, '=', tl)) *maybe = 1;
    }
}

/* CMD_CRITICAL when the command at p runs what it reads. */
static CmdSafetyLevel pipe_command(const char *p, const char *end, int how, int depth)
{
    static const char *const ifs[] = { "if", NULL };
    static const char *const prefixes[] = { "time", "exec", "command", NULL };
    static const char *const sources[] = { "source", ".", NULL };
    static const char *const stdin_names[] = {
        "/dev/stdin", "/dev/fd/0", "/proc/self/fd/0", "-", NULL
    };
    static const char *const containers[] = {
        "docker", "podman", "nerdctl", "kubectl", "oc", "lxc", "incus", NULL
    };
    static const char *const users[] = { "su", "runuser", "sg", NULL };
    static const char *const timers[] = { "at", "batch", NULL };
    static const char *const sudos[] = { "sudo", "doas", NULL };
    const char *ts;
    size_t tl;
    char w[COMMAND_NAME] = "";
    size_t wl = 0;
    int maybe = 0, evals_words = 0;
    const char *from = p;
    if (depth > 8) return CMD_CRITICAL;
    for (int n = 0; n < 32; n++) {
        p = pipe_skip_redirects(p, end);
        if (p < end && *p == '&') p++;                     /* PowerShell's call operator */
        p = pipe_skip_redirects(p, end);
        if (!pipe_next(&p, end, &ts, &tl)) return how == PIPE_ARGS && n > 0 ? CMD_CRITICAL : CMD_READ;
        if (ts > from && ts[-1] == '{' && memchr(ts, ',', tl)) tl = (size_t)((const char *)memchr(ts, ',', tl) - ts);
        if (pipe_word_interprets(ts, tl)) return CMD_CRITICAL;             /* and "{bash,-s}" */
        if (how == PIPE_LOOP && (evals_words ? memchr(ts, '$', tl) != NULL : ts[strspn(ts, "\"")] == '$'))
            return tok_prefix(ts, tl, "$_.") ? CMD_READ    /* "@{e={$_.Length}}" prints a property */
                                             : CMD_CRITICAL;               /* "read l; do $l" */
        if (assign_name_len(ts, tl) > 0 || pipe_is(ts, tl, shell_grammar_words) || pipe_is(ts, tl, ifs)) continue;
        if (tok_in_list(ts, tl, sources)) {
            if (!pipe_next(&p, end, &ts, &tl)) return CMD_READ;
            char f[64];
            tok_unquote(ts, tl, f, sizeof f);
            return tok_in_list(f, strlen(f), stdin_names) ? CMD_CRITICAL : CMD_READ;
        }
        static const char *const evals[] = { "eval", NULL };
        if (pipe_is(ts, tl, evals)) {
            size_t rest = (size_t)(end - p);
            if (memchr(p, '`', rest) || sens_has_ci(p, rest, "$(")) return CMD_CRITICAL;
            evals_words = 1;
            continue;
        }
        if (pipe_is(ts, tl, timers)) return CMD_CRITICAL;
        static const char *const ssh[] = { "ssh", NULL };
        if (pipe_is(ts, tl, ssh)) return pipe_ssh(p, end, depth);
        if (pipe_is(ts, tl, containers)) return pipe_container(p, end, depth);
        static const char *const feeders[] = { "xargs", "parallel", NULL };
        static const char *const feeder_parallel[] = { "parallel", NULL };
        if (pipe_is(ts, tl, feeders)) return pipe_xargs(p, end, pipe_is(ts, tl, feeder_parallel), depth);
        if (pipe_is(ts, tl, users)) return pipe_su(p, end, depth);
        if (pipe_is(ts, tl, sudos)) {
            static const char *const tee[] = { "tee", NULL };
            const char *cmd = sudo_skip_flags(p, tok_eq(ts, tl, "doas")), *look = cmd;
            if (cmd > end) cmd = end;
            /* "sudo tee ..." writes as root through what looks like an
             * ordinary pipe target. */
            if (pipe_next(&look, end, &ts, &tl) && pipe_is(ts, tl, tee)) return CMD_CRITICAL;
            /* An interpreter's name counts as an option's value too, and
             * "sudo -s" is a shell. */
            int shell = 0;
            while (p < cmd && pipe_next(&p, cmd, &ts, &tl)) {
                if (pipe_word_interprets(ts, tl)) return CMD_CRITICAL;
                if (tl > 1 && ts[0] == '-' && ts[1] != '-' && (memchr(ts, 's', tl) || memchr(ts, 'i', tl)))
                    shell = 1;
                if (tok_eq(ts, tl, "--shell") || tok_eq(ts, tl, "--login")) shell = 1;
            }
            p = cmd;
            look = p;
            if (!pipe_next(&look, end, &ts, &tl) && shell) return CMD_CRITICAL;
            continue;
        }
        int wraps = pipe_is(ts, tl, prefixes) ? 1 : command_word_wraps(ts, tl);
        if (!wraps) {
            /* the command, or the value of an option nobody knows */
            if (!maybe || pipe_is(ts, tl, (const char *const *)linux_read_cmds)) return CMD_READ;
            wraps = 1;
        } else {
            wl = command_word_name(ts, tl, tok_mode == QMODE_POSIX, w);
        }
        if (pipe_options(w, wl, wraps - 1, &p, end, &maybe, depth) == CMD_CRITICAL) return CMD_CRITICAL;
    }
    return CMD_CRITICAL;
}

/* 1 when the segment opens a construct whose later commands read the pipe too:
 * "| (cat; bash)", "| while read x; do sh; done". */
int pipe_opens_construct(const char *seg, const char *end)
{
    static const char *const opens[] = { "while", "until", "for", "if", "case", "select", NULL };
    const char *ts;
    size_t tl;
    while (seg < end && (*seg == ' ' || *seg == '\t')) seg++;
    if (seg < end && (*seg == '(' || *seg == '{')) return 1;
    return pipe_next(&seg, end, &ts, &tl) && tok_in_list(ts, tl, opens);
}

/* What the command that a pipe feeds adds to the level of its segment;
 * construct: it stands in a loop or a group that the pipe feeds. */
CmdSafetyLevel scan_pipe_target(const char *seg, const char *end, int construct)
{
    (void)class_spend(160 + (size_t)(end - seg) / 4);   /* "| bash" counts even when it runs out */
    const char *before = seg - 1;                  /* the pipe is before seg: this stops */
    while (*before == ' ' || *before == '\t') before--;
    /* "curl x |" and the shell on the next line, a comment between them */
    for (const char *s = seg; s < end && strchr(" \t\r\n#", *s); s++) {
        if (*s == '#' && !(s = memchr(s, '\n', (size_t)(end - s)))) break;
        if (*s == '\n') seg = s + 1;
    }
    CmdSafetyLevel level = pipe_command(seg, end, construct ? PIPE_LOOP : PIPE_STDIN, 0);
    /* a call operator on a name that is computed: "| & ('i' + 'ex')" */
    const char *c = seg;
    while (c < end && (*c == ' ' || *c == '\t')) c++;
    int calls = c < end && (*c == '&' || *c == '.');
    if (calls) for (c++; c < end && (*c == ' ' || *c == '\t'); c++) {}
    else calls = *before == '&' && before[-1] != '&';  /* it ended the segment before */
    if (sens_caret_ruleset && calls && c < end && (*c == '(' || *c == '$')) level = CMD_CRITICAL;
    /* PowerShell: "| % { powershell -c $_ }" */
    const char *block = memchr(seg, '{', (size_t)(end - seg));
    if (level == CMD_READ && block) {
        size_t n = (size_t)(end - block);
        if (sens_has_ci(block, n, "$_") || sens_has_ci(block, n, "$input"))
            level = pipe_command(block + 1, end, PIPE_STDIN, 0);
    }
    if (level == CMD_READ) {
        const char *p = seg, *ts;
        size_t tl;
        static const char *const feeders[] = { "xargs", NULL };
        if (pipe_next(&p, end, &ts, &tl) && pipe_is(ts, tl, feeders)) return xargs_pipe_level(p);
    }
    return level;
}
