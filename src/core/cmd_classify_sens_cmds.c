/* src/core/cmd_classify_sens_cmds.c -- The command rules of the secret reads
 * (printenv, history, kubectl get secret, a grep for passwords, ...), and the
 * commands that send what they are given to another host. */
#include "cmd_classify_internal.h"
#include "cmd_netrules.h"
#include "cmd_secret_rules.h"
#include <string.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>

/* The segment's command sends what it is given to another host: a set of the
 * SENS_SEND_* bits (sens_send_rule()). */
_Thread_local int sens_sends = 0;

/* ----- Command rules ----- */

#define SENS_ARGS_MAX 256
#define SENS_ARG_LEN 160
#define SENS_MANY CMD_PHRASE_TOO_MANY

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
void sens_peel(const char **base, size_t *bl, const char **args)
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
static int sens_dir_secret(const char *path, int recursive)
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
        if (sens_dir_secret(pos[i], recursive)) { sens_note(SENS_CRED); return; }
}

/* ----- docker inspect --format ----- */

static int docker_word(const char *s, size_t n, const char *const *list)
{
    for (int i = 0; list[i]; i++)
        if (sens_ci_eq(s, n, list[i])) return 1;
    return 0;
}

/* 1 when a Go template cannot print what a container is given to run with: its
 * variables and arguments. Only what is known is let through: a field of the
 * object that holds none, and inside a "range" or "with" over one any field but
 * those; no whole object, "json" or variable that could be one. */
static int docker_template_safe(const char *t)
{
    static const char *const fields[] = {
        "State", "NetworkSettings", "Name", "Id", "Created", "Image", "RestartCount", "Platform", "Driver",
        "Mounts", "LogPath", "HostConfig", "RepoTags", "RepoDigests", "Size", "SizeRw", "SizeRootFs",
        "VirtualSize", "Architecture", "Os", "IPAM", "Scope", "Containers", "Mountpoint", "AppArmorProfile",
        "Internal", "EnableIPv6", "CreatedAt", "Parent", "Digest", NULL
    };
    static const char *const never[] = {
        "Config", "ContainerConfig", "Env", "Args", "Cmd", "Entrypoint", "Labels", "Spec", "PreviousSpec",
        "LogConfig", "Options", "DriverOpts", "Healthcheck", "History", "Annotations", NULL
    };
    static const char *const words[] = {
        "if", "else", "end", "range", "with", "eq", "ne", "lt", "le", "gt", "ge", "and", "or", "not", "len",
        "index", "print", "printf", "println", "lower", "upper", "title", "join", "split", "true", "false",
        "nil", NULL
    };
    /* one entry for each block that is open: 1 where "." is what a "with" or a
     * "range" took. Its argument and its "else" still see the outer one. */
    int inside[16] = { 0 }, blocks = 0, any = 0;
    while (*t) {
        int takes = 0, after_else = 0;
        if (t[0] != '{' || t[1] != '{') { t++; continue; }
        any = 1;
        for (t += 2; t[0] != '}' || t[1] != '}';) {
            if (!*t) return 0;
            if (*t == '"') {
                for (t++; *t != '"'; t++)
                    if (!*t || (*t == '\\' && !*++t)) return 0;
                t++;
            } else if (*t == '.' || *t == '$') {
                int var = *t == '$', depth = 0, second_mounts = 0;     /* they hold a driver's options */
                if (var) {
                    size_t n = strspn(++t, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_");
                    if (n == 0) return 0;                                      /* "$" is the object */
                    t += n;
                }
                const char *first = NULL;
                size_t fl = 0;
                while (*t == '.') {
                    size_t n = 0;
                    t++;
                    while (isalnum((unsigned char)t[n]) || t[n] == '_') n++;
                    if (n == 0 || docker_word(t, n, never)) return 0;          /* "." too */
                    if (depth++ == 0) { first = t; fl = n; }
                    else if (depth == 2 && sens_ci_eq(t, n, "Mounts")) second_mounts = 1;
                    t += n;
                }
                if (var) continue;
                if (sens_ci_eq(first, fl, "HostConfig") && (depth == 1 || second_mounts)) return 0;
                if (!inside[blocks] && !docker_word(first, fl, fields)) return 0;
            } else if (isalpha((unsigned char)*t)) {
                size_t n = 0;
                while (isalnum((unsigned char)t[n])) n++;
                if (!docker_word(t, n, words)) return 0;
                int opens = sens_ci_eq(t, n, "range") || sens_ci_eq(t, n, "with");
                int is_else = sens_ci_eq(t, n, "else");
                if (sens_ci_eq(t, n, "end") || is_else) {
                    if (blocks == 0) return 0;
                    if (is_else) inside[blocks] = inside[blocks - 1];
                    else blocks--;
                    after_else = is_else;
                } else if (opens || sens_ci_eq(t, n, "if")) {
                    if (!after_else) {                         /* "else if" opens none */
                        if (blocks + 1 >= (int)(sizeof inside / sizeof inside[0])) return 0;
                        blocks++;
                        inside[blocks] = inside[blocks - 1];
                    }
                    takes = opens;
                }
                t += n;
            } else if (isdigit((unsigned char)*t) || strchr(" \t,|():=-", *t)) {
                t++;
            } else {
                return 0;
            }
        }
        if (takes) inside[blocks] = 1;
        t += 2;
    }
    return any;
}

/* 1 when "docker inspect" is given a template, and each one is safe. args is
 * what follows the command's name. */
static int docker_format_safe(const char *args)
{
    char w[512];
    const char *p = args, *end = args + strlen(args), *rs, *re;
    int trunc = 0, seen = 0, want = 0;
    while (next_shell_word(&p, end, w, sizeof w, &trunc, &rs, &re)) {
        const char *t = NULL;
        if (want) t = w;
        else if (strcmp(w, "-f") == 0 || strcmp(w, "--format") == 0) { want = 1; continue; }
        else if (strncmp(w, "--format=", 9) == 0) t = w + 9;
        else if (w[0] == '-' && w[1] != '-' && strchr(w, 'f')) t = w[1] == 'f' ? w + 2 : "";
        want = 0;
        if (!t) continue;
        if (trunc) return 0;
        const char *q = memchr(rs, '\'', (size_t)(re - rs));
        /* the shell (or cmd.exe) may change what is not in '...' */
        if (strpbrk(t, "`%^") || (strchr(t, '$') && (!q || re - q < 2 || memchr(rs, '"', (size_t)(q - rs)) ||
                                                     memchr(rs, '$', (size_t)(q - rs)) || re[-1] != '\'' ||
                                                     memchr(q + 1, '\'', (size_t)(re - q - 2)))))
            return 0;
        if (!q && strchr(t, ',') && !memchr(rs, '"', (size_t)(re - rs))) return 0;    /* a brace list */
        if (!docker_template_safe(t)) return 0;
        seen = 1;
    }
    return seen && !want;
}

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

/* The rules for a command word and its arguments; base is the word with its
 * path stripped. Called only where a command is about to be classified (not
 * for device rulesets), before any class rule, and returns nothing: it notes
 * the phrase. Out of line so the recursing caller carries none of its
 * buffers. */
static void sens_command_rules_known(const char *base, size_t bl, const char *args, SensArgs *gp)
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
        if ((sens_arg_eq(&g, sens_nonflag(&g, 0), "inspect") ||
             sens_arg_eq(&g, sens_nonflag(&g, 1), "inspect")) && !docker_format_safe(args))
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

/* The arguments as the words of a rule pattern; w[0] is the command. */
static size_t sens_args_words(const char *base, size_t bl, const SensArgs *g, NetWord *w, size_t cap)
{
    size_t n = 1;
    if (bl > 4 && sens_ci_eq(base + bl - 4, 4, ".exe")) bl -= 4;
    w[0].s = base;
    w[0].len = bl;
    for (int i = 0; i < g->n && n < cap; i++, n++) {
        w[n].s = g->a[i];
        w[n].len = strlen(g->a[i]);
    }
    return n;
}

static void sens_command_table(const char *base, size_t bl, const SensArgs *g)
{
    NetWord w[SENS_ARGS_MAX + 1];
    const char *ph = cmd_secret_command_phrase(w, sens_args_words(base, bl, g, w, SENS_ARGS_MAX + 1));
    if (ph) sens_note(ph);
}

__attribute__((noinline)) void sens_command_rules(const char *base, size_t bl,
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
    int known = env_reader || sens_cmd_known(base, bl);
    if (!known && !cmd_secret_command_known(base, bl)) return;
    SensArgs g;
    sens_args_read(&g, args);
    for (int pass = 0; pass < 2; pass++) {
        if (known) sens_command_rules_known(base, bl, args, &g);
        sens_command_table(base, bl, &g);
        if (g.over || !sens_args_unescape(&g)) break;
    }
    sens_args_free(&g);
}

/* ----- Reading a secret and sending it to another host -----
 * "cat ~/.ssh/id_rsa | nc h 80" is a WRITE, so Auto-approve at Sensitive does not
 * run it. The command rule sees whether a segment's command sends; what it
 * sends is judged by classify_pass(), once the whole segment was read. */
#define SENS_SEND_INPUT 1   /* its standard input */
#define SENS_SEND_TEXT  2   /* what its arguments name or expand to */
#define SENS_SEND_NOW   4   /* a secret among its arguments, seen already */
#define SENS_SEND_PIPE  8   /* its standard input, when that is a pipe */

/* 1 when a command substitution other than a backtick opens at s[0] == '$':
 * "$(", or bash 5.3's "${ " and "${|". */
static int sens_opens_subst(const char *s, size_t n)
{
    return n > 1 && (s[1] == '(' || (s[1] == '{' && n > 2 && strchr(" \t\n|", s[2])));
}

/* 1 when the local shell puts a secret into this text: a substitution, or a
 * secret variable, outside single quotes. */
static int sens_expands_secret(const char *s)
{
    int sq = 0;
    for (; *s; s++) {
        if (*s == '\'') sq = !sq;
        else if (sq) continue;
        else if (*s == '`' || (*s == '$' && sens_opens_subst(s, s[1] ? 3 : 1))) return 1;
        else if (*s == '$' && sens_var_in_word(s, strcspn(s, " \t'"))) return 1;
    }
    return 0;
}

__attribute__((noinline)) void sens_send_rule(const char *base, size_t bl, const char *args)
{
    if (sens_ci_eq(base, bl, "ssh") || sens_ci_eq(base, bl, "sftp")) {
        sens_sends |= SENS_SEND_INPUT | (sens_expands_secret(args) ? SENS_SEND_NOW : 0);
        return;
    }
    /* PuTTY's are given the password as an argument: that is their login. */
    if (sens_ci_eq(base, bl, "plink") || sens_ci_eq(base, bl, "psftp")) {
        sens_sends |= SENS_SEND_INPUT;
        return;
    }
    int scp = sens_ci_eq(base, bl, "scp");
    NetWord w[SENS_ARGS_MAX + 1] = { { base, bl } };
    if (bl > 4 && sens_ci_eq(base + bl - 4, 4, ".exe")) w[0].len -= 4;
    if (!scp && !cmd_secret_sender_known(w[0].s, w[0].len)) return;
    SensArgs g;
    sens_args_read(&g, args);
    if (!scp) {
        if (cmd_secret_sender(w, sens_args_words(base, bl, &g, w, SENS_ARGS_MAX + 1)))
            sens_sends |= SENS_SEND_INPUT | SENS_SEND_TEXT;
        for (int i = 0; i < g.n; i++) {
            NetWord a = { g.a[i], strlen(g.a[i]) };
            const char *gets = cmd_secret_metadata_url(&a);
            if (gets) sens_note(gets);
        }
    } else if (g.n > 0) {
        /* The last word is where it goes: another host ("u@h:", not "C:"),
         * and one of the files, not the key after -i, holds a secret. */
        const char *to = g.a[g.n - 1];
        const char *colon = strchr(to, ':');
        if (colon && colon - to > 1) {
            for (int i = 0; i < g.n - 1; i++) {
                const char *a = g.a[i];
                if (a[0] == '-' && a[1] && strchr("cDFiJloPSX", a[1])) {
                    if (!a[2]) i++;
                    continue;
                }
                size_t l = strlen(a);
                if (sens_opaque_path_phrase(a, l) || sens_var_in_word(a, l))
                    sens_sends |= SENS_SEND_NOW;
            }
        }
    }
    sens_args_free(&g);
}

/* 1 when a command of this name can send (sens_send_rule() knows it). */
int sens_can_send(const char *word, size_t len)
{
    static const char *const others[] = { "ssh", "sftp", "scp", "plink", "psftp", NULL };
    for (int i = 0; others[i]; i++)
        if (sens_ci_eq(word, len, others[i])) return 1;
    return cmd_secret_sender_known(word, len);
}

/* 1 when the command sends its input or named files only: the rest of its
 * arguments say where to, or with which key. */
int sens_sends_only_given(int sends) { return !(sends & SENS_SEND_TEXT); }

/* 1 when the text names a secret, whatever was noted before it. */
int sens_text_has_secret(const char *s, size_t n)
{
    char saved[sizeof sens_phrase];
    int saved_subst = sens_in_subst;
    memcpy(saved, sens_phrase, sizeof saved);
    sens_phrase[0] = '\0';
    sens_in_subst = 0;
    sens_scan_text(s, n);
    int hit = sens_phrase[0] != '\0' || sens_work_out;
    memcpy(sens_phrase, saved, sizeof saved);
    sens_in_subst = saved_subst;
    return hit;
}

/* ----- A login credential given to curl -----
 * "curl -H 'Authorization: Bearer $TOKEN' ..." sends a secret to the server it
 * is for. The maintainer chose SENSITIVE for that rather than WRITE (2026-12-29),
 * for curl alone. The curl rule notes where such values stand in the segment;
 * a secret in any other part of the line still counts. Whatever cannot be
 * followed keeps the WRITE. */
#define SENS_LOGIN_MAX 8
#define SENS_LOGIN_LINE 2048
static _Thread_local struct { uintptr_t s; size_t n; } sens_login[SENS_LOGIN_MAX];
static _Thread_local int sens_login_n = 0;     /* -1: given up */

void sens_login_begin(void) { sens_login_n = 0; }

void sens_login_refuse(void) { sens_login_n = -1; }

/* 1 when s[0..n) holds a '(' or a '`' outside quotes: a substitution whose
 * output the shell splits into words, "<(...)", or PowerShell's "(...)". */
static int sens_open_paren(const char *s, size_t n)
{
    const char *p = s, *end = s + n;
    QuoteScan qs;
    quote_scan_init(&qs, tok_mode);
    while (p < end) {
        const char *here = p;
        if (!quote_step(&qs, &p, end)) continue;
        if (*here == '(' || *here == '`') return 1;
        p = here + 1;
    }
    return 0;
}

/* 1 when s[0..n) is one plain command that prints a token or a password
 * (cmd_secret_prints_one_token). A character with a meaning to a shell other
 * than quotes and a leading '<' makes it 0. */
static int sens_prints_token(const char *s, size_t n)
{
    char buf[256];
    NetWord w[12];
    size_t nw = 0, len = 0;
    int in_word = 0;
    char q = 0;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (q ? c == q : (c == '"' || c == '\'')) { q = q ? 0 : c; continue; }
        int blank = !q && (c == ' ' || c == '\t');
        if (blank) { in_word = 0; continue; }
        int redirect = c == '<' && nw == 0;
        if (!redirect && !isalnum((unsigned char)c) && !strchr("._-/:=@~+ ", c)) return 0;
        if (!in_word) {
            if (nw == sizeof w / sizeof w[0]) return 0;
            w[nw].s = buf + len;
            w[nw++].len = 0;
            in_word = 1;
        }
        if (len == sizeof buf) return 0;
        buf[len++] = c;
        w[nw - 1].len++;
        if (redirect) in_word = 0;
    }
    return !q && nw > 0 && cmd_secret_prints_one_token(w, nw);
}

/* 1 when s[0..n) has a command substitution that prints anything but one token
 * or one password: a key, a file of passwords, the environment, or a command
 * the rules do not know. */
static int sens_other_subst(const char *s, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '`') return 1;
        if (s[i] != '$' || !sens_opens_subst(s + i, n - i)) continue;
        if (s[i + 1] == '{') return 1;
        const char *in = s + i + 2;
        const char *close = memchr(in, ')', n - i - 2);
        if (!close || !sens_prints_token(in, (size_t)(close - in))) return 1;
        i = (size_t)(close - s);
    }
    return 0;
}

/* 1 when the line gives the variable name[0..nl) a value itself: its bare name
 * stands somewhere ("read T < f", "local T=...", "sv T ..."), or PowerShell's
 * "$T = ..." with anything but a command that prints one token. */
static int sens_line_sets(const char *line, const char *name, size_t nl)
{
    const char *end = line + strlen(line);
    for (const char *p = line; *p; p++) {
        const char *w = p;
        size_t wl = var_name_len(w, end);
        if (wl == 0) continue;
        p = w + wl - 1;
        if (wl != nl || ci_memcmp(w, name, nl) != 0) continue;
        const char *before = w;
        if (before - line >= 4 && ci_memcmp(before - 4, "env:", 4) == 0) before -= 4;
        if (before > line && before[-1] == '{') before--;
        if (before == line || before[-1] != '$') return 1;
        const char *v = w + wl;
        v += *v == '}';
        v += strspn(v, " \t");
        v += *v == '+';
        if (*v != '=' || v[1] == '=') continue;
        v++;
        v += strspn(v, " \t");
        if (!sens_prints_token(v, strcspn(v, ";&|\r\n"))) return 1;
    }
    return 0;
}

/* 1 when a variable in this login value gets its value on the line. */
static int sens_login_set_here(const char *line, const char *s, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        if (s[i] != '$') continue;
        size_t at = i + 1;
        if (at < n && s[at] == '{') at++;
        if (n - at >= 4 && ci_memcmp(s + at, "env:", 4) == 0) at += 4;
        size_t nl = var_name_len(s + at, s + n);
        if (nl > 0 && sens_line_sets(line, s + at, nl)) return 1;
    }
    return 0;
}

/* s[0..n), as written in the segment, is the value of an option made for a
 * login credential. It is not noted, and so still counts as sent, past the
 * limit, when the shell could make more than one word of it, and when a
 * substitution in it reads something other than one token. */
void sens_login_value(const char *s, size_t n)
{
    if (sens_login_n < 0 || sens_login_n >= SENS_LOGIN_MAX || n == 0) return;
    if (sens_open_paren(s, n) || sens_has_brace_list(s, n) || sens_other_subst(s, n)) return;
    /* a line break would start another header; PowerShell writes it `r`n */
    for (size_t i = 0; i < n; i++)
        if ((unsigned char)s[i] < 0x20 || (s[i] == '`' && tok_mode == QMODE_PWSH) ||
            (s[i] == '$' && i + 1 < n && s[i + 1] == '\'')) return;
    sens_login[sens_login_n].s = (uintptr_t)s;
    sens_login[sens_login_n].n = n;
    sens_login_n++;
}

/* The length of the plain reference to one variable at s[0] == '$' ($NAME,
 * ${NAME}, $env:NAME, ${env:NAME}, $1); 0 for any other expansion. */
static size_t sens_plain_ref(const char *s, size_t n)
{
    size_t brace = n > 1 && s[1] == '{', i = 1 + brace;
    if (n - i >= 4 && ci_memcmp(s + i, "env:", 4) == 0) i += 4;
    size_t nl = var_name_len(s + i, s + n);
    if (nl == 0 && i < n && isdigit((unsigned char)s[i])) nl = 1;
    if (nl == 0) return 0;
    i += nl;
    return brace ? (i < n && s[i] == '}' ? i + 1 : 0) : i;
}

/* 1 when everything the shell puts into this login value is a secret by the
 * rules: secret variables, then at most one substitution, which reads one. */
static int sens_login_all_secret(const char *s, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '`') return 0;
        if (s[i] != '$') continue;
        size_t l = sens_plain_ref(s + i, n - i);
        if (l == 0)
            return i + 1 < n && s[i + 1] == '(' && !memchr(s + i + 1, '$', n - i - 1) &&
                   !memchr(s + i + 1, '`', n - i - 1) && sens_text_has_secret(s + i, n - i);
        if (!sens_var_in_word(s + i, l)) return 0;
        i += l - 1;
    }
    return 1;
}

/* 1 when the line without its login values can still carry a secret: any
 * substitution, any variable when one may have been read elsewhere on the
 * line, or a secret by name. */
static int sens_login_rest_sends(const char *s, size_t n, int read_elsewhere)
{
    if (memchr(s, '`', n) || sens_open_paren(s, n)) return 1;
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '$' && (read_elsewhere || sens_plain_ref(s + i, n - i) == 0)) return 1;
        if (s[i] == '%' && read_elsewhere) {     /* cmd's %NAME% */
            size_t l = var_name_len(s + i + 1, s + n);
            if (l > 0 && i + 1 + l < n && s[i + 1 + l] == '%') return 1;
        }
    }
    return sens_text_has_secret(s, n);
}

/* What is left of `sends` once the login values curl was given are taken out
 * of the segment: only a pipe into it when nothing else there can carry a
 * secret, else `sends` as it was. read_before: an earlier part of the line may
 * have put a secret into a variable; `line` is the whole of it, the outer one
 * for a substitution. The segment is followed by the rest of the line ("done <
 * .env" feeds a loop). */
__attribute__((noinline)) int sens_login_narrow(int sends, const char *line, const char *seg, size_t n,
                                                int read_before)
{
    char rest[SENS_LOGIN_LINE];
    if (!(sends & SENS_SEND_TEXT) || (sends & SENS_SEND_NOW) || sens_login_n <= 0) return sends;
    if (n >= sizeof rest) return sends;
    const char *after = seg + n;
    int elsewhere = read_before || strstr(after, "<(") || sens_text_has_secret(after, strlen(after));
    memcpy(rest, seg, n);
    rest[n] = '\0';
    for (int i = 0; i < sens_login_n; i++) {
        /* past the end when it was noted in a rewritten copy of the segment */
        size_t at = (size_t)(sens_login[i].s - (uintptr_t)seg);
        if (at >= n || sens_login[i].n > n - at) return sends;
        if (read_before && !sens_login_all_secret(seg + at, sens_login[i].n)) return sends;
        if (elsewhere && sens_login_set_here(line, seg + at, sens_login[i].n)) return sends;
        memset(rest + at, 'x', sens_login[i].n);
    }
    if (sens_login_rest_sends(rest, n, elsewhere)) return sends;
    return (sends & ~(SENS_SEND_TEXT | SENS_SEND_INPUT)) | SENS_SEND_PIPE;
}

/* 1 when a segment whose command sends (`sends`) is given a secret: by a pipe
 * from one that read it (`piped`), by "<", or in its own words. */
int sens_send_reaches(int sends, const char *seg, size_t n, int piped)
{
    if (sends & SENS_SEND_NOW) return 1;
    if (!sens_phrase[0]) return 0;
    if ((sends & SENS_SEND_PIPE) && piped) return 1;
    if (sends & SENS_SEND_INPUT) {
        const char *in = memchr(seg, '<', n);
        if (piped || (in && sens_text_has_secret(in + 1, n - (size_t)(in + 1 - seg)))) return 1;
    }
    /* A variable or a substitution can hold what an earlier command read. */
    return (sends & SENS_SEND_TEXT) &&
           (memchr(seg, '$', n) || memchr(seg, '`', n) || sens_text_has_secret(seg, n));
}
