/* src/core/cmd_classify_fed.c -- What a shell or another interpreter is given
 * to run other than by a pipe: a process substitution ("bash <(curl x)"), a
 * command substitution where a command or a script belongs ("eval $(curl x)",
 * "sh -c \"`curl x`\""), a here-string ("ssh h <<< reboot"), and the command
 * inside a container ("docker exec c rm -rf /"). Text that is downloaded is
 * CRITICAL, as "curl x | bash" is; text that stands in the line rates as the
 * command it is; anything else ("eval $(ssh-agent -s)") keeps its rating.
 *
 * classify_linux_segment() asks for each simple command. Its own recursion and
 * the walk over a construct have taken off the wrappers and the grammar words
 * in front of it by then, all but sudo and the variables it sets. */
#include "cmd_classify_internal.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <ctype.h>

typedef struct { const char *s, *e; } FedWord;

typedef struct {
    CmdSafetyLevel level;
    char *why;
    size_t cap;
    FedWord here;           /* the text of a here-string or a here-document */
    const char *doc;        /* the end of the line that a here-document follows, or NULL */
    FedWord input;          /* the command of "< <(cmd)" */
} Fed;

static void fed_raise(Fed *f, CmdSafetyLevel level, const char *why)
{
    if (level <= f->level) return;
    f->level = level;
    if (f->cap > 0) snprintf(f->why, f->cap, "%s", why[0] ? why : "runs a command given as text");
}

static int fed_blank(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

/* ----- Words that keep their substitutions whole ----- */

static const char *fed_past_quote(const char *p, const char *end);

/* p is just past a '('; returns just past its ')', or end. */
static const char *fed_past_paren(const char *p, const char *end)
{
    int depth = 1;
    while (p < end) {
        char c = *p++;
        if (c == '\'') {
            const char *q = memchr(p, '\'', (size_t)(end - p));
            p = q ? q + 1 : end;
        } else if (c == '"') {
            p = fed_past_quote(p, end);
        } else if (c == '\\' && p < end) {
            p++;
        } else if (c == '(') {
            depth++;
        } else if (c == ')' && --depth == 0) {
            return p;
        }
    }
    return end;
}

/* p is just past a '"'; returns just past the one that closes it, or end. */
static const char *fed_past_quote(const char *p, const char *end)
{
    while (p < end) {
        char c = *p++;
        if (c == '"') return p;
        if (c == '\\' && p < end) p++;
        else if (c == '$' && p < end && *p == '(') {
            /* "$(" in "$(": no deeper than the text allows */
            int depth = 0;
            for (; p < end; p++) {
                if (*p == '(') depth++;
                else if (*p == ')' && --depth == 0) { p++; break; }
            }
        }
    }
    return end;
}

static const char *fed_word_end(const char *p, const char *end)
{
    while (p < end) {
        char c = *p;
        if (c == '\'') {
            const char *q = memchr(p + 1, '\'', (size_t)(end - p - 1));
            p = q ? q + 1 : end;
        } else if (c == '"') {
            p = fed_past_quote(p + 1, end);
        } else if (c == '\\') {
            p += p + 1 < end ? 2 : 1;
        } else if (c == '`' && tok_mode == QMODE_PWSH) {
            p += p + 1 < end ? 2 : 1;
        } else if (c == '`') {
            const char *q = memchr(p + 1, '`', (size_t)(end - p - 1));
            p = q ? q + 1 : end;
        } else if (c == '(') {
            p = fed_past_paren(p + 1, end);
        } else if (strchr("<>", c) && p + 1 < end && p[1] == '(') {
            p++;
        } else if (fed_blank(c) || is_shell_meta(c)) {
            return p;
        } else {
            p++;
        }
    }
    return end;
}

/* The next word of the simple command; redirects are passed over, and noted
 * when they give it something to read. */
static int fed_next(Fed *f, const char **pp, const char *end, FedWord *w)
{
    const char *p = *pp;
    for (;;) {
        if (f && f->doc && end > f->doc) end = f->doc;
        while (p < end && fed_blank(*p)) p++;
        if (p >= end) { *pp = p; return 0; }
        const char *op = redirect_op_end(p, end);
        if (!op || *op == '(') break;
        int here = op - p == 3 && memcmp(p, "<<<", 3) == 0, input = op - p == 1 && *p == '<';
        int doc = op - p > 1 && p[0] == '<' && p[1] == '<' && !here;
        p = op;
        while (p < end && fed_blank(*p)) p++;
        const char *e = fed_word_end(p, end);
        if (f && here) { f->here.s = p; f->here.e = e; }
        if (f && input && e - p > 2 && p[1] == '(' && strchr("<=", *p)) { f->input.s = p; f->input.e = e; }
        const char *line = f && doc && !f->doc ? memchr(e, '\n', (size_t)(end - e)) : NULL;
        if (line) { f->doc = line; f->here.s = line + 1; f->here.e = end; }
        if (e == p) { *pp = p; return 0; }
        p = e;
    }
    w->s = p;
    w->e = p = fed_word_end(p, end);
    *pp = p;
    return w->e > w->s;
}

static size_t fed_len(FedWord w) { return (size_t)(w.e - w.s); }

static int fed_in(FedWord w, const char *const *list)
{
    char name[COMMAND_NAME];
    size_t n = command_word_name(w.s, fed_len(w), tok_mode == QMODE_POSIX, name);
    return n > 0 && tok_in_list(name, n, list);
}

/* The command in "$(cmd)", "`cmd`", "<(cmd)" or "=(cmd)" that the word starts
 * with, in double quotes or not. */
static int fed_command(FedWord w, FedWord *cmd)
{
    const char *p = w.s;
    while (p < w.e && *p == '"') p++;
    if (p < w.e && *p == '`' && tok_mode == QMODE_POSIX) {
        const char *q = memchr(p + 1, '`', (size_t)(w.e - p - 1));
        cmd->s = p + 1;
        cmd->e = q ? q : w.e;
        return cmd->e > cmd->s;
    }
    if (w.e - p < 3 || !strchr("$<=", *p) || p[1] != '(') return 0;
    cmd->s = p + 2;
    cmd->e = fed_past_paren(p + 2, w.e);
    if (cmd->e > cmd->s && cmd->e[-1] == ')') cmd->e--;
    return cmd->e > cmd->s;
}

/* ----- What the text is ----- */

/* 1 when a command in s..e fetches from another host. The first word of each
 * simple command counts, behind wrappers, options and variables. */
static int fed_downloads(const char *s, const char *e)
{
    static const char *const names[] = {
        "curl", "wget", "wget2", "curlie", "aria2c", "axel", "lynx", "links", "elinks", "w3m", "http",
        "https", "xh", "xhs", "fetch", "iwr", "irm", "invoke-webrequest", "invoke-restmethod", "nc", "ncat",
        "netcat", "socat", NULL
    };
    static const char *const behind[] = {
        "sudo", "doas", "env", "nice", "nohup", "timeout", "command", "time", "stdbuf", "ionice", "setsid",
        "exec", "if", NULL
    };
    int first = 1;
    if (sens_has_ci(s, (size_t)(e - s), "downloadstring") || sens_has_ci(s, (size_t)(e - s), "net.webclient"))
        return 1;
    while (s < e) {
        while (s < e && strchr(" \t\r\n;|&(){}`\"'$<>=", *s)) {
            if (strchr("\n;|&(`{", *s)) first = 1;
            s++;
        }
        const char *w = s;
        while (s < e && !strchr(" \t\r\n;|&(){}`\"'$<>=", *s)) s++;
        size_t n = (size_t)(s - w);
        if (n == 0 || !first) continue;
        char name[COMMAND_NAME];
        size_t nl = command_word_name(w, n, tok_mode == QMODE_POSIX, name);
        if (nl == 0) continue;
        for (int i = 0; names[i]; i++)
            if (tok_eq_ci(name, nl, names[i])) return 1;
        if (s < e && *s == '=') continue;                                      /* A=b */
        first = w[0] == '-' || isdigit((unsigned char)w[0]) || tok_in_list(name, nl, behind) ||
                tok_in_list(name, nl, shell_grammar_words);
    }
    return 0;
}

static void fed_rate(Fed *f, const char *line)
{
    char why[256] = "";
    if (!line[0] || f->level == CMD_CRITICAL) return;
    CmdSafetyLevel level = classify_quoted_line(line, why, sizeof why);
    if (level > CMD_SENSITIVE) fed_raise(f, level, why);
}

/* The text is run as a shell reads it. */
static void fed_line(Fed *f, FedWord text)
{
    char *line = (char *)malloc(fed_len(text) + 1);
    if (!line) { fed_raise(f, CMD_CRITICAL, "out of memory"); return; }
    if (f->doc && text.s == f->doc + 1) {                     /* no quotes around it */
        memcpy(line, text.s, fed_len(text));
        line[fed_len(text)] = '\0';
    } else {
        tok_unquote(text.s, fed_len(text), line, fed_len(text) + 1);
    }
    fed_rate(f, line);
    /* and line by line: the rules see a line break as part of a word */
    for (char *s = strchr(line, '\n') ? line : NULL, *nl; s; s = nl ? nl + 1 : NULL) {
        nl = strchr(s, '\n');
        if (nl) *nl = '\0';
        fed_rate(f, s);
    }
    free(line);
}

/* What the command prints is run: a download, or the words of an echo. */
static void fed_output(Fed *f, FedWord cmd, int by_shell)
{
    static const char *const prints[] = { "echo", "printf", NULL };
    if (fed_downloads(cmd.s, cmd.e)) {
        fed_raise(f, CMD_CRITICAL, "runs what it downloads");
        return;
    }
    const char *p = cmd.s;
    FedWord w;
    if (!by_shell || !fed_next(NULL, &p, cmd.e, &w) || !fed_in(w, prints)) return;
    const char *rest = p;
    while (fed_next(NULL, &p, cmd.e, &w) && (w.s[0] == '-' || sens_has_ci(w.s, fed_len(w), "%"))) rest = p;
    char why[256] = "";
    CmdSafetyLevel level = classify_joined_words(rest, cmd.e, why, sizeof why);
    if (level > CMD_SENSITIVE) fed_raise(f, level, why);
}

/* ----- The commands that run it ----- */

static const char *const fed_stdin_names[] = {
    "/dev/stdin", "/dev/fd/0", "/proc/self/fd/0", "-", NULL
};

/* The command reads its script from its standard input. */
static void fed_reads(Fed *f, int by_shell)
{
    FedWord cmd;
    if (f->here.s) {
        if (fed_command(f->here, &cmd)) fed_output(f, cmd, by_shell);
        if (by_shell) fed_line(f, f->here);
    }
    if (f->input.s && fed_command(f->input, &cmd)) fed_output(f, cmd, by_shell);
}

static int fed_is_stdin(FedWord w)
{
    char name[32];
    if (fed_len(w) >= sizeof name) return 0;
    tok_unquote(w.s, fed_len(w), name, sizeof name);
    return tok_in_list(name, strlen(name), fed_stdin_names);
}

static int fed_is_shell(FedWord w)
{
    static const char *const shells[] = {
        "sh", "bash", "zsh", "dash", "ksh", "ash", "mksh", "rbash", "fish", "busybox", "csh", "tcsh", NULL
    };
    return fed_in(w, shells) || w.s[0] == '$';
}

/* An interpreter: the text of -c or its like, a script file, or its input. */
static void fed_interpreter(Fed *f, const char *p, const char *end, int by_shell)
{
    static const char *const scripts[] = {
        "-e", "-E", "-r", "--eval", "-command", "--command", "/c", "/k", "--rcfile", "--init-file", NULL
    };
    static const char *const valued[] = { "-o", "-O", "+o", "+O", "-W", "-X", NULL };
    FedWord w, cmd;
    int script = 0, more = 0;
    while (!more && fed_next(f, &p, end, &w)) {
        size_t n = fed_len(w);
        if (!script && n > 1 && (w.s[0] == '-' || w.s[0] == '+' || w.s[0] == '/') && !fed_is_stdin(w)) {
            const char *eq = memchr(w.s, '=', n);
            if (eq && w.s[1] == '-') {                                         /* --rcfile=<(cmd) */
                FedWord v = { eq + 1, w.e };
                if (v.e > v.s && fed_command(v, &cmd)) fed_output(f, cmd, by_shell);
                continue;
            }
            int is = 0;
            for (int i = 0; scripts[i]; i++) is |= tok_eq_ci(w.s, n, scripts[i]);
            if (w.s[0] == '-' && w.s[1] != '-' && (memchr(w.s, 'c', n) || memchr(w.s, 'C', n)) && n < 6) is = 1;
            if (is) script = 1;
            else if (by_shell && w.s[0] == '-' && w.s[1] != '-' && memchr(w.s, 's', n)) more = 1;
            else if (tok_in_list(w.s, n, valued)) (void)fed_next(f, &p, end, &w);
            else if (w.s[0] == '/' && !sens_caret_ruleset) return;            /* a script file */
            continue;
        }
        if (fed_command(w, &cmd)) { fed_output(f, cmd, by_shell); return; }
        if (sens_caret_ruleset && w.s[0] == '(' && fed_downloads(w.s, w.e)) {
            fed_raise(f, CMD_CRITICAL, "runs what it downloads");             /* powershell -c (irm x) */
            return;
        }
        if (!fed_is_stdin(w)) return;                 /* a script file; what follows is data */
        more = 1;
        break;
    }
    if (script) return;
    if (more) while (fed_next(f, &p, end, &w)) {}
    fed_reads(f, by_shell);
}

/* The words after the options, the verb and the name of a container are a
 * command in it. Returns where it starts, or NULL. */
static const char *fed_in_container(const char *p, const char *end)
{
    int verb = 0, target = 0;
    FedWord w;
    for (;;) {
        const char *at = p;
        if (!fed_next(NULL, &p, end, &w)) return NULL;
        if (w.s[0] == '-' && fed_len(w) > 1) {
            if (tok_eq(w.s, fed_len(w), "--")) { if (verb && target) return p; continue; }
            if (container_option_takes(w.s, fed_len(w))) (void)fed_next(NULL, &p, end, &w);
            continue;
        }
        if (!verb) {
            if (tok_eq(w.s, fed_len(w), "exec") || tok_eq(w.s, fed_len(w), "rsh")) verb = 1;
            else if (!tok_eq(w.s, fed_len(w), "compose") && !tok_eq(w.s, fed_len(w), "container")) return NULL;
        } else if (!target) {
            target = 1;
        } else {
            return at;
        }
    }
}

static void fed_simple(Fed *f, const char *p, const char *end, int depth);

/* ssh, "su" and "sudo -s" without a command start a shell, which reads one. */
static void fed_ssh(Fed *f, const char *p, const char *end, int depth)
{
    FedWord w;
    int host = 0;
    for (;;) {
        const char *at = p;
        if (!fed_next(f, &p, end, &w)) break;
        if (w.s[0] == '-' && fed_len(w) > 1) {
            if (ssh_option_takes(w.s, fed_len(w))) (void)fed_next(f, &p, end, &w);
            continue;
        }
        if (host) { fed_simple(f, at, end, depth + 1); return; }
        host = 1;
    }
    if (host) fed_reads(f, 1);
}

/* "(...)[$(cmd)]" in a text that bash evaluates as arithmetic runs cmd. */
static void fed_subscripts(Fed *f, const char *p, const char *end)
{
    FedWord w;
    while (fed_next(NULL, &p, end, &w)) {
        size_t n = fed_len(w);
        if (!memchr(w.s, '\'', n) || !memchr(w.s, '[', n)) continue;
        if (!sens_has_ci(w.s, n, "$(") && !memchr(w.s, '`', n)) continue;
        char *line = (char *)malloc(n + 8);
        if (!line) { fed_raise(f, CMD_CRITICAL, "out of memory"); return; }
        memcpy(line, "echo ", 5);
        tok_unquote(w.s, n, line + 5, n + 1);
        fed_rate(f, line);
        free(line);
    }
}

/* The first word as the shell makes it: "r{eboo,}t" is "reboot rt" and
 * "rm${IFS}-rf${IFS}/" is "rm -rf /". Rates the line it becomes. */
static void fed_made(Fed *f, FedWord w, const char *end)
{
    const char *open = NULL, *comma = NULL, *close = NULL;
    int ifs = sens_has_ci(w.s, fed_len(w), "$IFS") || sens_has_ci(w.s, fed_len(w), "${IFS");
    for (const char *p = w.s; p < w.e; p++) {
        if (strchr("'\"\\(", *p)) { open = NULL; break; }
        if (*p == '{' && (p == w.s || p[-1] != '$')) { open = p; comma = close = NULL; }
        else if (*p == ',' && open && !comma) comma = p;
        else if (*p == '}' && open && comma) { close = p; break; }
    }
    if (!ifs && !(open && close)) return;
    if (ifs && !(tok_mode == QMODE_POSIX)) return;
    size_t cap = (size_t)(end - w.s) * 2 + 8, n = 0;
    if (cap > 2048) return;
    char *line = (char *)malloc(cap);
    if (!line) { fed_raise(f, CMD_CRITICAL, "out of memory"); return; }
    if (ifs) {
        for (const char *p = w.s; p < end; p++) {
            if (*p == '$' && end - p >= 4 && memcmp(p, "$IFS", 4) == 0) {
                p += 3;
                line[n++] = ' ';
            } else if (*p == '$' && end - p >= 6 && memcmp(p, "${IFS", 5) == 0) {
                const char *q = memchr(p, '}', (size_t)(end - p));
                line[n++] = ' ';
                p = q ? q : end - 1;
            } else {
                line[n++] = *p;
            }
        }
    } else {
        /* the first two words of the list, which are the command and its first
         * argument; the text after the group stays with the last */
        size_t head = (size_t)(open - w.s), tail = (size_t)(w.e - close - 1);
        const char *a = open + 1;
        for (int k = 0; k < 8 && a <= close; k++) {
            const char *b = a;
            while (b < close && *b != ',') b++;
            if (n + head + (size_t)(b - a) + tail + (size_t)(end - w.e) + 3 > cap) break;
            if (n) line[n++] = ' ';
            memcpy(line + n, w.s, head);
            n += head;
            memcpy(line + n, a, (size_t)(b - a));
            n += (size_t)(b - a);
            memcpy(line + n, close + 1, tail);
            n += tail;
            a = b + 1;
        }
        memcpy(line + n, w.e, (size_t)(end - w.e));
        n += (size_t)(end - w.e);
    }
    line[n] = '\0';
    fed_rate(f, line);
    free(line);
}

/* "alias NAME=TEXT". The everyday "alias rm='rm -i'" only makes a command ask,
 * and "alias dc='docker compose'" hides nothing while "dc" is a name that asks
 * itself. */
static void fed_alias(Fed *f, FedWord name, FedWord text)
{
    static const char *const asking[] = { "rm -i", "rm -I", "rm -iv", "rm -vi", "cp -i", "mv -i", "ln -i", "cp -iv", "mv -iv", NULL };
    char body[256] = "", word[64];
    size_t n = fed_len(name);
    if (fed_len(text) < sizeof body) tok_unquote(text.s, fed_len(text), body, sizeof body);
    if (n == 2 && tok_in_list(body, strlen(body), asking) && memcmp(body, name.s, 2) == 0) return;
    if (body[0] && n < sizeof word && f->level < CMD_CRITICAL) {
        CmdSafetyLevel runs = classify_quoted_line(body, NULL, 0);
        memcpy(word, name.s, n);
        word[n] = '\0';
        if (runs < CMD_CRITICAL && classify_quoted_line(word, NULL, 0) >= CMD_SENSITIVE) return;
    }
    fed_line(f, text);
}

static void fed_simple(Fed *f, const char *p, const char *end, int depth)
{
    static const char *const sudos[] = { "sudo", "doas", NULL };
    static const char *const users[] = { "su", "runuser", NULL };
    static const char *const sources[] = { "source", ".", NULL };
    static const char *const ssh[] = { "ssh", NULL };
    static const char *const evaluates[] = {
        "[[", "[", "test", "unset", "let", "declare", "typeset", "local", "read", "wait", NULL
    };
    static const char *const maps[] = { "mapfile", "readarray", NULL };
    static const char *const containers[] = { "docker", "podman", "nerdctl", "kubectl", "oc", "docker-compose", NULL };
    FedWord w, cmd;
    if (depth > 4) return;
    for (int n = 0; n < 32; n++) {
        if (!fed_next(f, &p, end, &w)) return;
        if (fed_command(w, &cmd)) {                          /* "$(cmd)" is the command */
            if (*w.s != '<' && *w.s != '=') fed_output(f, cmd, 1);
            return;
        }
        if (assign_name_len(w.s, fed_len(w)) > 0 || fed_in(w, shell_grammar_words)) continue;
        if (!fed_in(w, sudos)) break;
        const char *flags = p, *word;
        size_t tl;
        int shell = 0;
        p = sudo_skip_flags(p, tok_eq(w.s, fed_len(w), "doas"));
        if (p > end) return;
        while (next_token_to(&flags, p, &word, &tl))
            if (word[0] == '-' && tl > 1 &&
                (word[1] != '-' ? strcspn(word, "si") < tl : tok_eq(word, tl, "--shell") || tok_eq(word, tl, "--login")))
                shell = 1;
        const char *look = p;
        if (shell && !fed_next(f, &look, end, &w)) { fed_reads(f, 1); return; }
    }
    fed_made(f, w, end);
    if (fed_in(w, sources)) {
        if (!fed_next(f, &p, end, &w)) return;
        if (fed_command(w, &cmd)) fed_output(f, cmd, 1);
        else if (fed_is_stdin(w)) {
            while (fed_next(f, &p, end, &w)) {}
            fed_reads(f, 1);
        }
    } else if (fed_in(w, ssh)) {
        fed_ssh(f, p, end, depth);
    } else if (fed_in(w, users)) {
        int line = 0;
        while (fed_next(f, &p, end, &w)) line |= w.s[0] == '-' && memchr(w.s, 'c', fed_len(w)) != NULL;
        if (!line) fed_reads(f, 1);
    } else if (fed_in(w, containers)) {
        const char *in = fed_in_container(p, end);
        if (!in) return;
        char *line = (char *)malloc((size_t)(end - in) + 1);
        if (!line) { fed_raise(f, CMD_CRITICAL, "out of memory"); return; }
        memcpy(line, in, (size_t)(end - in));
        line[end - in] = '\0';
        fed_rate(f, line);
        free(line);
    } else if (fed_in(w, evaluates)) {
        fed_subscripts(f, p, end);
    } else if (fed_in(w, maps)) {
        while (fed_next(f, &p, end, &w)) {                    /* -C CMD runs it for each few lines */
            if (w.s[0] != '-' || !memchr(w.s, 'C', fed_len(w))) continue;
            const char *c = memchr(w.s, 'C', fed_len(w));
            FedWord v = { c + 1, w.e };
            if (v.s == v.e && !fed_next(f, &p, end, &v)) return;
            fed_line(f, v);
        }
    } else if (tok_eq(w.s, fed_len(w), "alias")) {
        while (fed_next(f, &p, end, &w)) {                    /* the same as "ls() { ...; }" */
            const char *eq = memchr(w.s, '=', fed_len(w));
            FedWord v = { eq ? eq + 1 : w.e, w.e };
            if (v.e > v.s) fed_alias(f, (FedWord){ w.s, eq }, v);
        }
    } else if (pipe_word_interprets(w.s, fed_len(w))) {
        fed_interpreter(f, p, end, fed_is_shell(w));
    }
}

CmdSafetyLevel fed_segment_level(const char *seg, size_t n, char *why, size_t cap)
{
    FlowNotes notes = sens_flow_notes();        /* only what raises the level counts */
    Fed f;
    memset(&f, 0, sizeof f);
    f.level = CMD_READ;
    f.why = why;
    f.cap = cap;
    if (cap > 0) why[0] = '\0';
    if (class_spend(160 + 2 * n)) return CMD_READ;                     /* the line is CRITICAL */
    /* PowerShell: "& ([scriptblock]::Create((irm x)))" */
    if (sens_has_ci(seg, n, "scriptblock]::create") && fed_downloads(seg, seg + n))
        fed_raise(&f, CMD_CRITICAL, "runs what it downloads");
    fed_simple(&f, seg, seg + n, 0);
    sens_flow_notes_restore(&notes);
    return f.level;
}

/* The end of the segment seg..end, or, when that lies inside a "<(a; b)", past
 * its ')': the splitter ends a segment at a ';' there. */
const char *fed_segment_end(const char *seg, const char *end, const char *line_end)
{
    const char *p = seg;
    FedWord w;
    if (end >= line_end || !memchr(seg, '(', (size_t)(end - seg))) return end;
    if (class_spend((size_t)(line_end - seg))) return end;
    while (p < end && fed_next(NULL, &p, line_end, &w)) {}
    return p > end ? p : end;
}
