/* src/core/cmd_classify_sens_flow.c -- Where a secret goes: to another host by
 * a command that is not the first word of its segment ("$r = irm ...", "f() {
 * curl ...; }", "x) curl ...", "cmd /c curl ..."), or from its file into a
 * variable, which the next command can send without naming a secret.
 *
 * The rules of a segment judge its first command (sens_send_rule() and
 * sens_send_reaches() in cmd_classify_sens_cmds.c), and by what reaches it.
 * This walk looks at every other word in command position and asks less: when
 * the line shows a secret anywhere, a sender there makes it a WRITE, and so does
 * a secret file read into a variable ("read T < .env", "$x = gc .env"). It notes
 * what it finds, classify_mask_top() acts on it, and a line with no secret is
 * never changed by that. Best effort: a command built at run time is not seen.
 *
 * The same walk rates those words (flow_judge()): "( reboot )", "then rm -rf
 * x", "f() { reboot; }", "ssh h reboot" and "bash <<< reboot" are what the
 * command alone would be, secret or no secret. A word that stands there and
 * is not known changes nothing. */
#include "cmd_classify_internal.h"
#include "cmd_secret_rules.h"
#include <string.h>
#include <ctype.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdio.h>

#define FLOW_SEND 1u     /* a sender in command position */
#define FLOW_LOAD 2u     /* a secret file read into a variable */
#define FLOW_READER 4u   /* read, mapfile: takes its input into a variable */
#define FLOW_FED 8u      /* a secret file on the input of some command */

static _Thread_local unsigned flow_found = 0;

/* The words of the segment that its own rules took for a command, and those of
 * them whose whole command line they read ("sh -c", eval, xargs). */
static _Thread_local FlowMarks flow_judged, flow_read;

static _Thread_local size_t flow_bytes = 0;   /* read so far, see flow_settled() */
static _Thread_local size_t flow_rated = 0;   /* bytes rated so far, see flow_judge() */

#define FLOW_NAME COMMAND_NAME
#define FLOW_DEPTH 3        /* quoted command lines inside each other */
#define FLOW_WORDS 256      /* words looked up in one segment; past it, a sender */

void sens_flow_reset(void)
{
    flow_found = 0;
    flow_bytes = 0;
    flow_rated = 0;
}

void sens_flow_segment_begin(void) { flow_judged.n = flow_read.n = 0; }

static void flow_mark(FlowMarks *m, const char *word)
{
    if (m->n < FLOW_JUDGED_MAX) m->at[m->n++] = (uintptr_t)word;
}

/* The segment's rules judge the command whose word starts at `word`. */
void sens_flow_judged(const char *word) { flow_mark(&flow_judged, word); }

/* They classified the command line that the wrapper at `word` runs. */
void sens_flow_line_read(const char *word) { flow_mark(&flow_read, word); }

/* 1 when one of the marks lies in the word. */
static int flow_marked(const FlowMarks *m, const char *ts, size_t tl)
{
    for (int i = 0; i < m->n; i++)
        if (m->at[i] >= (uintptr_t)ts && m->at[i] < (uintptr_t)(ts + tl)) return 1;
    return 0;
}

/* Why a line that shows a secret is a WRITE, or NULL. */
const char *sens_flow_reason(void)
{
    if (flow_found & FLOW_SEND) return SENS_SENDS;
    if ((flow_found & FLOW_LOAD) || (flow_found & (FLOW_READER | FLOW_FED)) == (FLOW_READER | FLOW_FED))
        return SENS_LOADS;
    return NULL;
}

/* The worst that a command further into the segment rates. */
typedef struct {
    CmdSafetyLevel level;
    unsigned mask;
    char *why;
    size_t cap;
} FlowRating;

typedef struct {
    const SensSegment *g;
    FlowRating *r;          /* NULL in a quoted command line, which is rated whole */
    const char *s, *end;    /* the text walked: the segment, or a quoted command line in it */
    int depth;              /* 0 for the segment itself */
    int words;
    int parens;             /* '(' open */
    int started;            /* a word was read */
    int grouped;            /* the segment starts inside a group: what is fed to the
                             * group ("done < .env") reaches it unseen */
    /* what the next word can be */
    int cmd;                /* a command */
    int wrap;               /* behind a wrapper: any word may be the command */
    int may_wrap;           /* behind "docker": "exec" or "run" makes it one */
    int shell;              /* behind a shell: a quoted word is a command line */
    int code;               /* behind python and its like: a quoted word is a program */
    int remote;             /* behind ssh: 1 its options and host, 2 the remote command */
    int lhs;                /* after "$x": "=" makes the next word a command */
    int loop;               /* in a for or an if: do, then and else end the list */
    int cond;               /* cmd's "if": exist F, not, a==b */
    int skip;               /* the next word is a value */
    int opts;               /* after "exec": its options come before the command */
    int stop;               /* the rest was judged through the wrapper it stands behind */
    /* what is rated */
    const char *quiet_to;   /* up to here the text is data: a comment, a here-document */
    int in_cmd;             /* a command word was read, its arguments follow */
    int seek;               /* behind a wrapper the rules do not know: words still to try */
    int values;             /* ... after so many that are its own ("flock FILE") */
    int lines;              /* a quoted word, or a here-string, is a command line not read yet */
    int here_string;        /* the redirection just read is "<<<" */
    int by_cmd;             /* the command names cmd.exe: it reads the line its own way */
} Flow;

static void flow_walk(Flow *f);

/* The word with its quotes and cmd's and PowerShell's escapes taken off, the
 * backslashes too with `bs`, and its folder and ".exe" stripped. */
size_t command_word_name(const char *ts, size_t tl, int bs, char out[COMMAND_NAME])
{
    char buf[256];
    size_t n = 0, bl;
    if (tl >= sizeof buf) { out[0] = '\0'; return 0; }
    for (size_t i = 0; i < tl; i++) {
        if (n == 0 && ts[i] == '@') continue;      /* cmd's "@curl" */
        if (strchr("'\"^`", ts[i]) || (bs && ts[i] == '\\')) continue;
        buf[n++] = ts[i];
    }
    const char *b = strip_path(buf, n, &bl);
    if (bl >= FLOW_NAME) bl = 0;
    memcpy(out, b, bl);
    out[bl] = '\0';
    return bl;
}

/* 1 when the word, with its backslashes read as a path's or as escapes, is one
 * of the list, whatever its case. */
static int flow_in(const char *ts, size_t tl, const char *const *list)
{
    char w[FLOW_NAME];
    for (int bs = 0; bs < 2; bs++) {
        size_t n = command_word_name(ts, tl, bs, w);
        for (int i = 0; n && list[i]; i++)
            if (tok_eq_ci(w, n, list[i])) return 1;
        if (!memchr(ts, '\\', tl)) break;
    }
    return 0;
}

static int flow_is(const char *ts, size_t tl, const char *lit)
{
    const char *const one[] = { lit, NULL };
    return flow_in(ts, tl, one);
}

/* 1 when the word names a command that can send; its name goes to w. */
static int flow_sender_word(const char *ts, size_t tl, char w[FLOW_NAME], size_t *wl)
{
    for (int bs = 0; bs < 2; bs++) {
        *wl = command_word_name(ts, tl, bs, w);
        if (*wl && sens_can_send(w, *wl)) return 1;
        if (!memchr(ts, '\\', tl)) break;
    }
    return 0;
}

/* A .NET call that opens a connection, wherever it stands. */
static int flow_dotnet(const char *ts, size_t tl)
{
    static const char *const types[] = {
        "net.webclient", "net.http.", "net.sockets.", "net.webrequest", "net.mail.", NULL
    };
    if (!memchr(ts, '.', tl)) return 0;
    for (int i = 0; types[i]; i++)
        if (sens_has_ci(ts, tl, types[i])) return 1;
    return 0;
}

/* A text the classifier gave up on, nested too deeply: any sender's name in it
 * counts. */
void sens_flow_unread(const char *s, size_t n)
{
    size_t i = 0;
    if ((flow_found & FLOW_SEND) || class_spend(n)) return;
    for (int words = 0; i < n; words++) {
        while (i < n && !isalnum((unsigned char)s[i])) i++;
        size_t at = i;
        while (i < n && (isalnum((unsigned char)s[i]) || strchr("-_.", s[i]))) i++;
        if (i > at && (words >= FLOW_WORDS || sens_can_send(s + at, i - at))) {
            flow_found |= FLOW_SEND;
            return;
        }
    }
}

FlowNotes sens_flow_notes(void)
{
    FlowNotes n = { flow_judged, flow_read, sens_sends, seg_inner_mask };
    return n;
}

void sens_flow_notes_restore(const FlowNotes *n)
{
    flow_judged = n->judged;
    flow_read = n->read;
    sens_sends = n->sends;
    seg_inner_mask = n->mask;
}

void sens_line_notes(LineNotes *n)
{
    n->flow = sens_flow_notes();
    n->found = flow_found;
    n->net_any = sens_net_any;
    n->net_unread = sens_net_unread;
    n->net_stored = sens_net_stored;
    n->unread = class_unread;
    memcpy(n->phrase, sens_phrase, sizeof n->phrase);
}

void sens_line_notes_restore(const LineNotes *n)
{
    sens_flow_notes_restore(&n->flow);
    flow_found = n->found;
    sens_net_any = n->net_any;
    sens_net_unread = n->net_unread;
    sens_net_stored = n->net_stored;
    class_unread = n->unread;
    memcpy(sens_phrase, n->phrase, sizeof n->phrase);
    if (sens_work_out) sens_note(SENS_COMPLEX);       /* the budget is the whole line's */
}

/* A word in command position, or one behind a wrapper: notes it when it sends.
 * ssh and scp count only when they are given the secret, as everywhere: their
 * keys and hosts are not sent. curl with a login credential where one belongs
 * keeps its exception (sens_login_narrow()). */
static void flow_command(Flow *f, const char *ts, size_t tl)
{
    char w[FLOW_NAME];
    size_t wl;
    if (flow_found & FLOW_SEND) return;
    if (++f->words > FLOW_WORDS) { flow_found |= FLOW_SEND; return; }
    if (!flow_sender_word(ts, tl, w, &wl)) return;
    if (f->depth == 0 && !f->grouped) {
        if (flow_marked(&flow_judged, ts, tl)) return;
        /* The segment's own first word, spelt so that its rules know it. */
        if (!f->started) {
            char plain[FLOW_NAME];
            size_t pl;
            if (tl >= sizeof plain) return;
            tok_unquote(ts, tl, plain, sizeof plain);
            const char *b = strip_path(plain, strlen(plain), &pl);
            if (sens_ci_eq(b, pl, w)) return;
        }
    }
    int saved = sens_sends;
    sens_sends = 0;
    sens_send_rule(w, wl, ts + tl);
    int sends = sens_sends;
    if (sends && sens_sends_only_given(sends)) {
        if (!sens_send_reaches(sends, ts, (size_t)(f->end - ts), f->g->piped_secret)) sends = 0;
    } else if (sends && f->depth == 0 && tok_eq_ci(w, wl, "curl")) {
        size_t n = (size_t)(f->end - ts);
        int before = f->g->read_before ||
                     (sens_phrase[0] && sens_text_has_secret(f->s, (size_t)(ts - f->s)));
        sens_login_begin();
        (void)classify_linux_segment(ts, n, NULL, 0);     /* finds the login values */
        int left = sens_login_narrow(sends, f->g->line, ts, n, before);
        if (left != sends && !f->g->piped_secret) sends = 0;
    }
    sens_sends = saved;
    if (sends) flow_found |= FLOW_SEND;
}

/* ----- How the commands further into the line rate ----- */

#define FLOW_RATE_LIMIT (64u * 1024u)  /* bytes rated for one command line */
#define FLOW_STRIDE 64                  /* bytes a search reads between two looks at the budget */
#define FLOW_SEEK 16                    /* words tried behind one unknown wrapper */

/* The rating counts only above SENSITIVE: a construct is that already. */
static void flow_rate(Flow *f, CmdSafetyLevel level, unsigned mask, const char *why)
{
    f->r->mask |= mask & (CMD_MASK_OF(CMD_WRITE) | CMD_MASK_OF(CMD_CRITICAL));
    if (level <= CMD_SENSITIVE) return;
    f->r->mask |= CMD_MASK_OF(level);
    if (level <= f->r->level) return;
    f->r->level = level;
    snprintf(f->r->why, f->r->cap, "%s", why);
}

/* 1 when nothing at s is to be rated. Past the limit the line is a WRITE: one
 * built to have this many commands is not an everyday one. */
static int flow_unrated(Flow *f, const char *s, size_t n)
{
    if (!f->r || s < f->quiet_to || n == 0 || class_work_out) return 1;
    flow_rated += n;
    if (flow_rated <= FLOW_RATE_LIMIT) return 0;
    flow_rate(f, CMD_WRITE, 0, "too many commands on one line to rate each");
    return 1;
}

/* The end of the simple command that starts at p. */
static const char *flow_command_end(const char *p, const char *end)
{
    QuoteScan qs;
    int parens = 0, braces = 0;
    quote_scan_init(&qs, tok_mode);
    for (const char *s = p; p < end;) {
        const char *here = p;
        if ((size_t)(p - s) >= FLOW_STRIDE) { s = p; if (class_spend(FLOW_STRIDE / 8)) return p; }
        if (!quote_step(&qs, &p, end)) continue;
        char c = *here;
        const char *op = c == '<' || c == '>' || c == '&' ? redirect_op_end(here, end) : NULL;
        if (op) p = op;                            /* the '|' of ">|" ends nothing */
        else if (c == '(') parens++;
        else if (c == ')' && parens-- == 0) return here;
        else if (c == '{') braces++;
        else if (c == '}' && braces-- == 0) return here;
        else if (parens || braces) continue;
        else if (c == ';' || c == '|' || c == '\n') return here;
        else if (c == '&') return here;
    }
    return end;
}

/* What the simple command at ts rates alone, folded into the segment's. Returns
 * 1 when the rules know the command. */
static int flow_judge(Flow *f, const char *ts, const char *end)
{
    size_t n = (size_t)(end - ts);
    if (flow_unrated(f, ts, n)) return 0;
    char *copy = (char *)malloc(n + 1);
    if (!copy) { flow_rate(f, CMD_CRITICAL, 0, "out of memory"); return 1; }
    memcpy(copy, ts, n);
    copy[n] = '\0';
    char why[256] = "";
    FlowNotes notes = sens_flow_notes();
    flow_judged.n = flow_read.n = 0;
    seg_inner_mask = 0;
    CmdSafetyLevel level = sens_caret_ruleset ? classify_unknown_segment(copy, n, why, sizeof why)
                                              : classify_linux_segment(copy, n, why, sizeof why);
    flow_rate(f, level, seg_inner_mask, why);
    if (flow_read.n) f->lines = 0;
    sens_flow_notes_restore(&notes);
    free(copy);
    return level != CMD_SENSITIVE;
}

/* A word that a shell behind it runs as a command line. */
static void flow_judge_line(Flow *f, const char *ts, size_t tl)
{
    if (flow_unrated(f, ts, tl)) return;
    char *line = (char *)malloc(tl + 1);
    char why[256] = "";
    if (!line) { flow_rate(f, CMD_CRITICAL, 0, "out of memory"); return; }
    tok_unquote(ts, tl, line, tl + 1);
    unsigned inner = seg_inner_mask;
    seg_inner_mask = 0;
    CmdSafetyLevel level = f->by_cmd ? classify_line_for_cmd(line, why, sizeof why)
                                     : classify_quoted_line(line, why, sizeof why);
    flow_rate(f, level, seg_inner_mask, why);
    seg_inner_mask = inner;
    free(line);
}

/* ssh's short options that take a value. */
int ssh_option_takes(const char *ts, size_t tl)
{
    return tl == 2 && strchr("bcDEeFIiJLlmOopQRSWw", ts[1]);
}

/* The command that ssh runs on the other host: the words after the host and
 * the options, which may stand on both sides of it. p is just past "ssh". */
static void flow_judge_remote(Flow *f, const char *p)
{
    const char *end = flow_command_end(p, f->end), *ts;
    size_t tl;
    int host = 0;
    while (next_token_to(&p, end, &ts, &tl)) {
        if (ts[0] == '-' && tl > 1) {
            if (ssh_option_takes(ts, tl) && !next_token_to(&p, end, &ts, &tl)) return;
            continue;
        }
        if (!host) { host = 1; continue; }
        if (flow_unrated(f, ts, (size_t)(end - ts))) return;
        char why[256] = "";
        unsigned inner = seg_inner_mask;
        seg_inner_mask = 0;
        CmdSafetyLevel level = classify_joined_words(ts, end, why, sizeof why);
        flow_rate(f, level, seg_inner_mask, why);
        seg_inner_mask = inner;
        return;
    }
}

/* The brace list "{rm,-rf,x}" in command position runs "rm -rf x". */
static void flow_judge_list(Flow *f, const char *ts, size_t tl)
{
    char *copy = (char *)malloc(tl + 1);
    if (!copy) { flow_rate(f, CMD_CRITICAL, 0, "out of memory"); return; }
    for (size_t i = 0; i < tl; i++) copy[i] = ts[i] == ',' ? ' ' : ts[i];
    copy[tl] = '\0';
    const char *quiet = f->quiet_to;
    f->quiet_to = ts > quiet ? copy : copy + tl + 1;
    (void)flow_judge(f, copy, copy + tl);
    f->quiet_to = quiet;
    free(copy);
}

/* A quoted word that a shell runs as a command line. */
static void flow_line(Flow *f, const char *ts, size_t tl, int only_its_own_secret)
{
    if (f->lines && !only_its_own_secret) flow_judge_line(f, ts, tl);
    if (f->depth >= FLOW_DEPTH) { sens_flow_unread(ts, tl); return; }
    char *copy = (char *)malloc(tl + 1);
    if (!copy) { flow_found |= FLOW_SEND; return; }
    tok_unquote(ts, tl, copy, tl + 1);
    size_t n = strlen(copy);
    if (n && (!only_its_own_secret || (sens_phrase[0] && sens_text_has_secret(copy, n)))) {
        Flow in;
        memset(&in, 0, sizeof in);
        in.g = f->g;
        in.s = copy;
        in.end = copy + n;
        in.depth = f->depth + 1;
        in.words = f->words;
        flow_walk(&in);
        f->words = in.words;
    }
    free(copy);
}

/* The next word may be a command: after a separator, a bracket or a keyword. */
static void flow_new_command(Flow *f)
{
    f->cmd = 1;
    f->wrap = f->may_wrap = f->shell = f->code = f->remote = f->lhs = f->loop = f->cond = f->skip = f->opts = f->stop = 0;
    f->in_cmd = f->seek = f->values = f->lines = f->by_cmd = 0;
}

/* Words the command that follows them runs after, beside shell_grammar_words. */
static const char *const flow_keywords[] = {
    "exec", "command", "begin", "try", "finally", ".", NULL
};

/* Programs that run the command among their arguments. Which word that is
 * depends on their options, so any later one counts. */
static const char *const flow_wrappers[] = {
    "sudo", "doas", "su", "runuser", "pkexec", "run0", "env", "nice", "nohup", "timeout", "time",
    "stdbuf", "ionice", "setsid", "chroot", "unshare", "nsenter", "setpriv", "capsh", "firejail",
    "bwrap", "systemd-run", "systemd-inhibit", "script", "unbuffer", "proxychains", "proxychains4",
    "torsocks", "torify", "tsocks", "sshpass", "start", "start-process", "saps", "wsl", "busybox",
    "toybox", "parallel", "xargs", "watch", "caffeinate", "taskset", "chrt", "flock", "strace",
    "ltrace", "numactl", "prlimit", "cgexec", "dbus-run-session", "xvfb-run", "faketime",
    "fakeroot", "tmux", "screen", "sg", "at", "invoke-command", "icm", "start-job", "forfiles",
    "winpty", "runas", "psexec", "conhost", "trap", "eval", "ssh-agent", NULL
};
/* Those of them whose command comes after a word of their own. */
static const char *const flow_valued[] = {
    "timeout", "taskset", "chrt", "flock", "chroot", "sg", "faketime", "repeat", NULL
};
static const char *const flow_containers[] = {
    "docker", "podman", "nerdctl", "kubectl", "oc", "lxc", "incus", "machinectl", "flatpak",
    "snap", "ip", "conda", "poetry", NULL
};
/* Those of them, and the shells, that take a command line in one word. */
static const char *const flow_shells[] = {
    "sh", "bash", "zsh", "dash", "ksh", "mksh", "ash", "fish", "csh", "tcsh", "pwsh",
    "powershell", "cmd", "script", "su", "runuser", "sg", "tmux", "screen", "trap", "flock",
    "watch", "eval", "parallel", "wsl", "forfiles", "psexec", "runas", "invoke-command", "icm",
    "start-process", "saps", NULL
};

/* 0 when the word names no wrapper, else one more than the words of its own that
 * come before the command. */
int command_word_wraps(const char *ts, size_t tl)
{
    return flow_in(ts, tl, flow_wrappers) ? 1 + flow_in(ts, tl, flow_valued) : 0;
}

static const char *const flow_interpreters[] = {
    "python", "python2", "python3", "py", "perl", "ruby", "node", "deno", "bun", "php", "lua",
    "tclsh", NULL
};

/* An assignment at the start of the word ts[0..tl): the index just past its
 * '=', or 0. PowerShell's "$x", "$env:x", "[type]$x" and a shell's NAME. *open
 * is set for a PowerShell name with no '=' in the word. */
static size_t flow_assign(const char *ts, size_t tl, int *open)
{
    size_t d = 0;
    *open = 0;
    if (assign_name_len(ts, tl) > 0) {
        const char *eq = memchr(ts, '=', tl);
        return eq ? (size_t)(eq - ts) + 1 : 0;
    }
    if (ts[0] != '$' && ts[0] != '[') return 0;
    if (ts[0] == '$' && tl > 1 && ts[1] == '(') return 0;
    for (size_t i = 0; i < tl; i++) {
        if (ts[i] == '[' || ts[i] == '{') d++;
        else if ((ts[i] == ']' || ts[i] == '}') && d > 0) d--;
        else if (ts[i] == '=' && d == 0) return i + 1;
    }
    *open = 1;
    return 0;
}

/* ----- A secret file read into a variable ----- */

/* The value of an assignment goes on after the end of the segment: down the
 * pipeline ("$x = '.env' | gc"), in the next command ("$x = & gc .env"), or to
 * the end of an open bracket. */
#define FLOW_VALUE_PIPE 1
#define FLOW_VALUE_NEXT 2
#define FLOW_VALUE_OPEN 3

/* A bound on the bytes read for one command. The same text can be read once per
 * assignment or per pipe; a line built to make that slow is not read to its
 * end, and counts as one that loads a file. */
#define FLOW_READ_LIMIT (8u * 1024u * 1024u)
#define FLOW_NAMES_COST 8u     /* a look for file names costs more than a look for a word */

/* 1 when there is nothing left to find out, or no budget left to do it. */
static int flow_settled(const char *s, const char *end, size_t cost)
{
    if (flow_found & (FLOW_SEND | FLOW_LOAD)) return 1;
    if (s < end) flow_bytes += (size_t)(end - s) * cost;
    if (flow_bytes > FLOW_READ_LIMIT) flow_found |= FLOW_LOAD;
    return (flow_found & FLOW_LOAD) != 0;
}

static int flow_names_file(const char *s, const char *end)
{
    if (s >= end || !sens_phrase[0]) return 0;
    return flow_settled(s, end, FLOW_NAMES_COST) || sens_text_names_file(s, (size_t)(end - s));
}

/* Where the value that starts at s ends: at the end of its line, unless a
 * bracket or an operator carries it over. */
static const char *flow_value_end(const char *s, const char *end)
{
    int open = 0;
    char last = '=';
    for (const char *p = s; p < end; p++) {
        if (*p == '(' || *p == '{') open++;
        else if (*p == ')' || *p == '}') open--;
        else if (*p == '\n' && open <= 0 && !strchr("=|,`\\+", last)) return p;
        if (!strchr(" \t\r\n", *p)) last = *p;
    }
    return end;
}

/* 1 when what is piped into the segment comes from a command that names a
 * secret file. */
static int flow_piped_file(const Flow *f)
{
    if (!f->g->piped || !sens_phrase[0]) return 0;
    if (!f->g->pipeline)       /* piped into the line this one stands in */
        return f->g->piped_secret && (strcmp(sens_phrase, SENS_CRED) == 0 || strcmp(sens_phrase, SENS_HIST) == 0);
    return flow_names_file(f->g->pipeline, f->g->seg);
}

static int flow_has(const char *s, const char *end, const char *lit)
{
    return s < end && sens_has_ci(s, (size_t)(end - s), lit);
}

/* 1 when the text runs a command inside it: "$(", "`", "<(", "${ cmd; }", or
 * the "(" of PowerShell and fish. */
static int flow_runs(const char *s, const char *end)
{
    return s < end && (memchr(s, '(', (size_t)(end - s)) || memchr(s, '`', (size_t)(end - s)) ||
                       flow_has(s, end, "${ ") || flow_has(s, end, "${|"));
}

/* 1 when the text holds "${NAME=" or "${NAME:=", which sets NAME. */
static int flow_expansion_sets(const char *s, const char *end)
{
    for (; end - s > 3; s++) {
        if (s[0] != '$' || s[1] != '{') continue;
        const char *p = s + 2 + var_name_len(s + 2, end);
        if (p < end && *p == ':') p++;
        if (p < end && *p == '=' && p > s + 2) return 1;
    }
    return 0;
}

/* s[0..end) goes into a variable, or prints what does. */
static void flow_value(const Flow *f, const char *s, const char *end)
{
    int open = 0;
    if (flow_settled(s, end, 1u)) return;
    if (flow_names_file(s, end)) flow_found |= FLOW_LOAD;
    if (f->depth) return;
    for (const char *p = s; p < end; p++) {
        if (*p == '(' || *p == '{') open++;
        else if (*p == ')' || *p == '}') open--;
    }
    if (open > 0) *f->g->loading = FLOW_VALUE_OPEN;
}

/* The same for what the text takes from the pipe ("$x = $_"). */
static void flow_pipe_item(const Flow *f, const char *s, const char *end)
{
    if ((flow_has(s, end, "$_") || flow_has(s, end, "$input") || flow_has(s, end, "$psitem")) &&
        flow_piped_file(f))
        flow_found |= FLOW_LOAD;
}

/* The value PowerShell gives a variable. A string is only a name, and so is
 * what Test-Path or Join-Path print; the key ssh logs in with is not printed. */
static void flow_ps_value(const Flow *f, const char *s, const char *end)
{
    static const char *const namers[] = {
        "test-path", "join-path", "split-path", "resolve-path", "rvpa", "convert-path", "get-item",
        "gi", "get-childitem", "gci", "ls", "dir", "get-acl", "get-filehash", "ssh-keygen", NULL
    };
    static const char *const key_users[] = {
        "ssh", "sftp", "scp", "plink", "kubectl", "oc", "helm", NULL
    };
    const char *from = s;
    if (flow_settled(s, end, 2u)) return;
    end = flow_value_end(s, end);
    int piped_on = f->depth == 0 && end == f->end && *end == '|';
    while (s < end && strchr(" \t(@{", *s)) s++;
    if (s == end) {
        if (f->depth == 0 && *f->g->loading != FLOW_VALUE_OPEN) *f->g->loading = FLOW_VALUE_NEXT;
        return;
    }
    if (piped_on && *f->g->loading != FLOW_VALUE_OPEN) *f->g->loading = FLOW_VALUE_PIPE;
    flow_pipe_item(f, s, end);
    if (!flow_runs(s, end) && !piped_on && (*s == '\'' || *s == '"')) return;
    const char *w = s;
    while (w < end && !strchr(" \t()|;", *w)) w++;
    size_t wl = (size_t)(w - s);
    if (flow_in(s, wl, namers) && !flow_runs(w, end) && !piped_on) return;
    if (flow_in(s, wl, key_users)) {
        /* what is left without the files its options name */
        char *rest = (char *)malloc((size_t)(end - s) + 1);
        size_t o = 0;
        int value = 0;
        if (!rest) { flow_found |= FLOW_LOAD; return; }
        for (const char *p = s; p < end;) {
            const char *t = p;
            while (p < end && !strchr(" \t", *p)) p++;
            size_t n = (size_t)(p - t);
            int opt = tok_eq(t, n, "-i") || tok_eq(t, n, "-F") || tok_eq(t, n, "--kubeconfig");
            if (!value && !tok_prefix(t, n, "--kubeconfig=")) {
                memcpy(rest + o, t, n);
                o += n;
                rest[o++] = ' ';
            }
            value = opt;
            while (p < end && strchr(" \t", *p)) p++;
        }
        flow_value(f, rest, rest + o);
        free(rest);
        return;
    }
    flow_value(f, from, end);
}

/* The commands that put what they read, or are given, into a variable. ts[0..tl)
 * stands in command position and rest is what follows it. */
static void flow_loader(const Flow *f, const char *ts, size_t tl, const char *rest)
{
    static const char *const readers[] = { "read", "mapfile", "readarray", "sysread", NULL };
    static const char *const setters[] = {
        "set", "setenv", "export", "declare", "typeset", "local", "readonly", "let", "eval",
        "set-variable", "new-variable", "sv", "nv", "setx", NULL
    };
    static const char *const takers[] = { "set-variable", "sv", NULL };
    static const char *const item_setters[] = {
        "set-item", "si", "new-item", "ni", "set-content", "sc", NULL
    };
    static const char *const sourcers[] = { "source", ".", "coproc", NULL };
    const char *end = f->end;
    if (flow_settled(rest, rest, 0)) return;
    if (flow_in(ts, tl, readers)) flow_found |= FLOW_READER;
    if (flow_is(ts, tl, "set") && flow_has(rest, end, "/p")) flow_found |= FLOW_READER;
    if (flow_in(ts, tl, setters) && flow_runs(rest, end)) flow_value(f, rest, end);
    if (flow_in(ts, tl, takers) && flow_piped_file(f)) flow_found |= FLOW_LOAD;
    if (flow_in(ts, tl, item_setters) && (flow_has(rest, end, "env:") || flow_has(rest, end, "variable:"))) {
        if (flow_runs(rest, end)) flow_value(f, rest, end);
        if (flow_piped_file(f)) flow_found |= FLOW_LOAD;
    }
    if (tok_in_list(ts, tl, sourcers) && flow_names_file(rest, end)) flow_found |= FLOW_LOAD;
    if (flow_is(ts, tl, "switch") && flow_has(rest, end, "-f") && flow_names_file(rest, end))
        flow_found |= FLOW_LOAD;              /* "switch -File .env { ... $_ }" */
    if (flow_is(ts, tl, "exec")) {            /* "exec 3< .env": read later from it */
        const char *in = memchr(rest, '<', (size_t)(end - rest));
        if (in && flow_names_file(in + 1, end)) flow_found |= FLOW_LOAD;
    }
    if (flow_is(ts, tl, "for") || flow_is(ts, tl, "foreach") || flow_is(ts, tl, "select")) {
        const char *in = rest;
        while (in + 4 <= end && ci_memcmp(in, " in ", 4) != 0) in++;
        if (flow_has(rest, end, "/f ")) flow_value(f, rest, end);         /* cmd reads the file */
        else if (tok_eq_ci(ts, tl, "foreach") && in + 4 <= end) flow_ps_value(f, in + 4, end);
        else if (flow_has(rest, end, "$(") || memchr(rest, '`', (size_t)(end - rest))) flow_value(f, rest, end);
    }
}

/* An option that names the variable a cmdlet's output goes to. */
static int flow_out_variable(const char *ts, size_t tl)
{
    return tok_prefix_ci(ts, tl, "-outv") || tok_eq_ci(ts, tl, "-ov") || tok_prefix_ci(ts, tl, "-ov:") ||
           tok_prefix_ci(ts, tl, "-pipelinev") || tok_eq_ci(ts, tl, "-pv") ||
           tok_prefix_ci(ts, tl, "-pv:") || tok_prefix_ci(ts, tl, "-var");
}

/* What the whole segment says about files and variables, before its words. */
static void flow_segment_files(const Flow *f)
{
    int *loading = f->g->loading;
    if (flow_settled(f->s, f->end, 1u)) return;
    if (*loading == FLOW_VALUE_NEXT || *loading == FLOW_VALUE_OPEN ||
        (*loading == FLOW_VALUE_PIPE && f->g->piped)) {
        if (*loading == FLOW_VALUE_NEXT) *loading = FLOW_VALUE_PIPE;
        flow_value(f, f->s, f->end);
    } else {
        *loading = 0;
    }
    if (flow_expansion_sets(f->s, f->end) && flow_names_file(f->s, f->end)) flow_found |= FLOW_LOAD;
    const char *in = memchr(f->s, '<', (size_t)(f->end - f->s));
    if ((in && flow_names_file(in + 1, f->end)) || flow_piped_file(f)) flow_found |= FLOW_FED;
}

/* The words of ssh before its command: its options and the host. */
static void flow_ssh_word(Flow *f, const char *ts, size_t tl)
{
    if (f->skip) { f->skip = 0; return; }
    if (ts[0] != '-') { f->remote = 2; return; }
    if (ssh_option_takes(ts, tl)) f->skip = 1;
}

/* A word behind a wrapper that the segment's rules do not know: it runs one of
 * the next words, and the first that the rules know is taken for it. */
static void flow_seek(Flow *f, const char *ts, size_t tl)
{
    if (!f->seek || ts[0] == '-') return;
    if (f->values > 0) { f->values--; return; }
    f->seek--;
    if (flow_is(ts, tl, "ssh")) { flow_judge_remote(f, ts + tl); f->seek = 0; }
    else if (flow_judge(f, ts, flow_command_end(ts, f->end))) f->seek = 0;
}

/* The command word ts[0..tl): rates it, unless it is the segment's first, which
 * the rules read (but not in "(ls; reboot)", where they see "reboot)"), and sets
 * what its arguments can be. */
static void flow_take(Flow *f, const char *ts, size_t tl)
{
    f->in_cmd = f->lines = 1;
    f->seek = f->values = 0;
    if (!f->r) return;
    int known = (f->started || (ts + tl < f->end && ts[tl] == ')')) && flow_judge(f, ts, flow_command_end(ts, f->end));
    if (flow_is(ts, tl, "ssh")) flow_judge_remote(f, ts + tl);
    else if (!known && (flow_in(ts, tl, flow_wrappers) || (sens_caret_ruleset && flow_is(ts, tl, "cmd")))) {
        f->seek = FLOW_SEEK;
        f->values = flow_in(ts, tl, flow_valued);
    }
}

/* 1 when a "{", "(" or "!" follows, after `names` words that are none, or any
 * option: "time -p { reboot; }", "coproc NAME { reboot; }". */
static int flow_group_after(const Flow *f, const char *p, int names)
{
    const char *ts;
    size_t tl;
    while (next_token_to(&p, f->end, &ts, &tl)) {
        if (strchr("{(!", ts[0])) return names <= 0;
        if (ts[0] != '-' && names-- <= 0) return 0;
    }
    return 0;
}

static void flow_word(Flow *f, const char *ts, size_t tl)
{
    static const char *const ends_list[] = { "do", "then", "else", NULL };
    static const char *const runs[] = {
        "-exec", "-execdir", "-ok", "-okdir", "--exec", "--exec-batch", NULL
    };
    int quoted = memchr(ts, '\'', tl) || memchr(ts, '"', tl) || memchr(ts, '\\', tl);
    if (f->stop || class_spend(80 + tl)) return;
    if (f->remote == 1) { flow_ssh_word(f, ts, tl); return; }
    if (f->skip) { f->skip = 0; return; }
    if (sens_caret_ruleset && flow_is(ts, tl, "cmd")) f->by_cmd = 1;

    if (f->lhs) {                                   /* "$x" was read: "= cmd", "+=cmd", ", $y" */
        size_t e = 0;
        while (e < tl && e < 3 && strchr("+-*/%?", ts[e])) e++;
        f->lhs = 0;
        if (e < tl && ts[e] == '=' && !(e + 1 < tl && ts[e + 1] == '=')) {
            f->cmd = 1;
            flow_ps_value(f, ts + e + 1, f->end);
            if (e + 1 < tl) flow_word(f, ts + e + 1, tl - e - 1);
            return;
        }
        if (ts[0] == ',' || ts[0] == '$') f->lhs = 1;
        return;
    }
    /* Behind a wrapper the segment's rules read, they know which word it runs. */
    if (f->wrap && ts[0] != '-' && f->depth == 0 && flow_marked(&flow_judged, ts, tl)) f->cmd = 1;
    if (!f->cmd) {
        if (flow_out_variable(ts, tl) && (flow_names_file(f->s, f->end) || flow_piped_file(f)))
            flow_found |= FLOW_LOAD;
        if (f->loop && flow_in(ts, tl, ends_list)) { flow_new_command(f); return; }
        if (tok_in_list(ts, tl, runs)) { flow_new_command(f); return; }
        if (f->may_wrap && (flow_is(ts, tl, "exec") || flow_is(ts, tl, "run"))) { f->wrap = 1; return; }
        if (f->remote == 2) {
            char w[FLOW_NAME];
            size_t wl;
            if (quoted) flow_line(f, ts, tl, 1);
            else if (flow_sender_word(ts, tl, w, &wl) && sens_phrase[0] &&
                     sens_text_has_secret(ts, (size_t)(f->end - ts)))
                flow_found |= FLOW_SEND;
            return;
        }
        if (f->shell && quoted) {
            const char *eq = ts[0] == '-' ? memchr(ts, '=', tl) : NULL;
            if (eq) flow_line(f, eq + 1, tl - (size_t)(eq + 1 - ts), 0);    /* --command="..." */
            flow_line(f, ts, tl, 0);
        }
        if (f->code && quoted) sens_flow_unread(ts, tl);
        flow_seek(f, ts, tl);
        if (f->wrap) {
            if (flow_in(ts, tl, flow_interpreters)) f->code = 1;
            if (flow_in(ts, tl, flow_shells)) f->shell = 1;
            flow_command(f, ts, tl);
        }
        return;
    }

    if (f->cond) {                                  /* cmd: if [/i] [not] exist F cmd */
        static const char *const tests[] = { "exist", "defined", "errorlevel", "cmdextversion", NULL };
        if (tok_eq_ci(ts, tl, "/i") || tok_eq_ci(ts, tl, "not")) return;
        f->cond = 0;
        if (flow_in(ts, tl, tests)) { f->skip = 1; return; }
        if (tl > 2 && sens_has_ci(ts, tl, "==")) return;
    }
    if (tok_eq(ts, tl, "[") || tok_eq(ts, tl, "[[")) { f->cmd = 0; return; }
    int open;
    size_t eq = flow_assign(ts, tl, &open);
    if (open) { f->cmd = 0; f->lhs = 1; return; }
    if (eq && (ts[0] == '$' || ts[0] == '[')) flow_ps_value(f, ts + eq, f->end);
    else if (eq && flow_runs(ts + eq, eq < tl ? ts + tl : f->end))
        flow_value(f, ts + eq, eq < tl ? ts + tl : f->end);
    if (eq) {
        /* "$r=irm ...", "[string]$r=(irm ...)"; "C=curl" names the sender that
         * "$C" runs. The command after "C=x" is still to come. */
        if (eq < tl) {
            int ps = ts[0] == '$' || ts[0] == '[';
            f->started = 1;
            if (ps) flow_word(f, ts + eq, tl - eq);
            else flow_command(f, ts + eq, tl - eq);
        }
        return;
    }
    if (flow_is(ts, tl, "if")) { f->cond = 1; f->loop = 1; return; }
    if (f->opts && ts[0] == '-') {                  /* "exec -a NAME cmd" */
        if (ts[tl - 1] == 'a') f->skip = 1;
        return;
    }
    f->opts = flow_is(ts, tl, "exec");
    flow_loader(f, ts, tl, ts + tl);
    if (flow_in(ts, tl, shell_grammar_words) || flow_in(ts, tl, flow_keywords)) {
        if (flow_is(ts, tl, "coproc") && flow_group_after(f, ts + tl, 1)) f->skip = 1;
        return;
    }
    if (flow_is(ts, tl, "time") && flow_group_after(f, ts + tl, 0)) { f->opts = 1; return; }
    if (tok_eq(ts, tl, "function")) { f->skip = 1; return; }
    f->cmd = 0;
    if (flow_is(ts, tl, "for") || flow_is(ts, tl, "foreach") || flow_is(ts, tl, "select")) {
        f->loop = 1;
        return;
    }
    f->wrap = f->shell = 0;
    flow_take(f, ts, tl);
    if (f->depth == 0 && !f->grouped && flow_marked(&flow_read, ts, tl)) { f->stop = 1; return; }
    if (flow_in(ts, tl, flow_shells)) f->shell = f->wrap = 1;
    if (flow_in(ts, tl, flow_wrappers)) f->wrap = 1;
    if (flow_in(ts, tl, flow_containers)) f->may_wrap = 1;
    if (flow_in(ts, tl, flow_interpreters)) f->code = 1;
    if (flow_is(ts, tl, "ssh")) f->remote = 1;
    flow_command(f, ts, tl);
}

/* The end of the text opened just before p by '(' or '{', or `end`. */
static const char *flow_close(const char *p, const char *end, char open, char close)
{
    QuoteScan qs;
    int depth = 1;
    quote_scan_init(&qs, tok_mode);
    while (p < end) {
        const char *here = p;
        if (!quote_step(&qs, &p, end)) continue;
        if (*here == open) depth++;
        else if (*here == close && --depth == 0) return p;
    }
    return end;
}

static void flow_group(Flow *f, int by)
{
    if (f->depth == 0 && *f->g->open_groups + by >= 0) *f->g->open_groups += by;
}

/* The segment's first word: "then" and "do" open a group, "fi" and "done"
 * close it. */
static void flow_group_word(Flow *f, const char *ts, size_t tl)
{
    if (tok_eq(ts, tl, "then") || tok_eq(ts, tl, "do")) flow_group(f, 1);
    else if (tok_eq(ts, tl, "fi") || tok_eq(ts, tl, "done")) flow_group(f, -1);
}

/* The end of the here-document that starts after the newline at p: the line
 * that is the word ts[0..tl) without its quotes. */
static const char *flow_doc_end(const char *p, const char *end, const char *ts, size_t tl)
{
    char word[FLOW_NAME];
    if (tl >= sizeof word) return end;
    tok_unquote(ts, tl, word, sizeof word);
    size_t n = strlen(word);
    while (p < end) {
        const char *line = p;
        const char *nl = (const char *)memchr(p, '\n', (size_t)(end - p));
        const char *stop = nl ? nl : end;
        while (line < stop && *line == '\t') line++;
        if ((size_t)(stop - line) == n && memcmp(line, word, n) == 0) return stop;
        p = nl ? nl + 1 : end;
    }
    return end;
}

/* Reads the words of f->s. A command substitution is part of its word: what it
 * runs is classified as a line of its own, and walked then. */
static void flow_walk(Flow *f)
{
    const char *p = f->s, *w = NULL;
    QuoteScan qs;
    int file = 0;                       /* the next word is a redirection's file */
    int doc = 0;                        /* 1 it names the end of a here-document */
    const char *doc_word = NULL;
    size_t doc_len = 0;
    if (class_spend(80 + (size_t)(f->end - f->s))) return;
    quote_scan_init(&qs, tok_mode);
    flow_new_command(f);
    for (;;) {
        const char *here = p;
        char c = p < f->end ? *p : '\n';
        if (p < f->end && !quote_step(&qs, &p, f->end)) {
            if (!w) w = here;
            continue;
        }
        char prev = here > f->s ? here[-1] : ' ';
        int w_label = w && f->cmd;
        if (c == '(' && strchr("$<>", prev)) {
            if (!w) w = here;
            p = flow_close(p, f->end, '(', ')');
            if (p == f->end && p[-1] != ')') flow_group(f, 1);     /* "$(ls; reboot)": it goes on */
            continue;
        }
        if (c == '{' && prev == '$') {
            p = flow_close(p, f->end, '{', '}');
            if (p == f->end && p[-1] != '}') flow_group(f, 1);
            continue;
        }
        if (c == '`' && here < f->end && memchr(p, '`', (size_t)(f->end - p))) {
            if (!w) w = here;
            p = (const char *)memchr(p, '`', (size_t)(f->end - p)) + 1;
            continue;
        }
        if (c == '{' && w && prev != '@') {             /* "a{b,c}", not "else{" */
            const char *close = flow_close(p, f->end, '{', '}');
            size_t n = (size_t)(close - p);
            if (memchr(p, ',', n) && !memchr(p, ' ', n)) { p = close; continue; }
        }
        if (c == '{' && !w && prev != '@' && f->r) {
            /* "{a,b}" and "{1..3}" are lists, and outside PowerShell a
             * brace among the arguments of a command opens nothing. */
            const char *close = flow_close(p, f->end, '{', '}');
            size_t n = (size_t)(close - p);
            int list = !memchr(p, ' ', n) && !memchr(p, '=', n) && !memchr(p, '(', n) &&
                       (memchr(p, ',', n) || flow_has(p, close, ".."));
            if (list && f->cmd) flow_judge_list(f, p, n - (close > p && close[-1] == '}'));
            if (list || (f->in_cmd && !sens_caret_ruleset))
                if (close > f->quiet_to) f->quiet_to = close;
        }
        if (c == '(' && f->in_cmd && f->r && !sens_caret_ruleset) {
            /* an array or a pattern in a POSIX shell: "a=(kill x)", "!(kill)" */
            const char *close = flow_close(p, f->end, '(', ')');
            if (close > f->quiet_to) f->quiet_to = close;
        }
        if (c == '#' && !w && !f->depth) {
            const char *nl = (const char *)memchr(p, '\n', (size_t)(f->end - p));
            if (!nl) nl = f->end;
            if (nl > f->quiet_to) f->quiet_to = nl;
        }
        if (!strchr(" \t\r\n(){};|&<>", c)) {
            if (!w) w = here;
            continue;
        }
        if (w) {
            size_t n = (size_t)(here - w);
            const char *brace = f->cmd && w > f->s && w[-1] == '{' ? memchr(w, ',', n) : NULL;
            const char *next = here;
            int digits = c == '<' || c == '>';
            for (size_t i = 0; digits && i < n; i++) digits = isdigit((unsigned char)w[i]) != 0;
            while (next < f->end && (*next == ' ' || *next == '\t')) next++;
            if (flow_dotnet(w, n)) flow_found |= FLOW_SEND;
            if (sens_has_ci(w, n, "setenvironmentvariable")) {
                flow_value(f, w, f->end);
                flow_pipe_item(f, w, f->end);
            }
            if (!f->started && f->depth == 0) flow_group_word(f, w, n);
            if (digits) {
                /* "2>": the redirection's own number */
            } else if (file) {
                file = 0;
                if (doc) { doc = 0; doc_word = w; doc_len = n; }
                if (f->here_string && f->shell) flow_judge_line(f, w, n);
                f->here_string = 0;
                if (f->shell && memchr(w, ' ', n)) {                         /* sh <<< "..." */
                    f->lines = 0;
                    flow_line(f, w, n, 0);
                }
            } else if (f->cmd && ((c == ')' && f->parens == 0 && !f->grouped) ||     /* a case label */
                                  (c == '(' && p < f->end && *p == ')') ||          /* "name()" */
                                  (next < f->end && *next == '=' && w[0] != '$' && w[0] != '[' &&
                                   !memchr(w, '=', n)))) {                           /* a key */
                f->cmd = 0;
            } else {
                flow_word(f, w, brace ? (size_t)(brace - w) : n);
            }
            f->started = 1;
            w = NULL;
        }
        if (here >= f->end) break;
        switch (c) {
        case ' ': case '\t':
            break;
        case '<': case '>':
            while (p < f->end && strchr("<>&|", *p)) p++;
            file = 1;
            doc = p - here == 2 && c == '<' && p[-1] == '<';
            f->here_string = p - here == 3 && c == '<' && p[-1] == '<';
            if (doc && p < f->end && *p == '-') p++;
            break;
        case '&':
            if (p < f->end && *p == '>') break;             /* "&>" */
            file = 0;
            f->started = 1;
            flow_new_command(f);
            break;
        case '{':
            f->started = 1;
            flow_group(f, 1);
            flow_new_command(f);
            if (prev == '@') f->cmd = 0;
            break;
        default:
            if (c == '(') {
                f->parens++;
                flow_group(f, 1);
            } else if (c == '}') {
                flow_group(f, -1);
            } else if (c == ')' && f->parens > 0) {
                f->parens--;
                flow_group(f, -1);
            } else if (c == ')' && !w_label) {
                flow_group(f, -1);          /* closes one of an earlier segment */
            }
            if (c == '\n' && doc_word) {
                /* what a shell reads there is commands, anything else data */
                const char *stop = f->shell ? p : flow_doc_end(p, f->end, doc_word, doc_len);
                if (stop > f->quiet_to) f->quiet_to = stop;
                doc_word = NULL;
            }
            file = 0;
            f->started = 1;
            flow_new_command(f);
            break;
        }
    }
}

/* Walks one segment, after its own rules have judged it. Returns the worst that
 * a command further into it rates, or CMD_READ, with the levels above SENSITIVE
 * in *mask and the reason in why. */
__attribute__((noinline)) CmdSafetyLevel sens_flow_segment(const SensSegment *g, unsigned *mask,
                                                           char *why, size_t cap)
{
    FlowRating r = { CMD_READ, 0, why, cap };
    Flow f;
    memset(&f, 0, sizeof f);
    f.r = &r;
    f.quiet_to = g->seg;
    why[0] = '\0';
    f.g = g;
    f.s = g->seg;
    f.end = g->seg + g->n;
    f.grouped = *g->open_groups > 0;
    flow_segment_files(&f);
    flow_walk(&f);
    *mask = r.mask;
    return r.level;
}
