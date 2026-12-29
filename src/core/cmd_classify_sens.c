/* src/core/cmd_classify_sens.c -- Secret reads: what the class rules cannot
 * say, that a command shows a secret. This file holds the phrase, the work
 * budget of one classification, and the path and variable rules. The readings
 * of a word are in cmd_classify_sens_expand.c, UNC paths in
 * cmd_classify_sens_unc.c, the command rules in cmd_classify_sens_cmds.c, and
 * where a secret goes (another host, a variable) in cmd_classify_sens_flow.c. */
#include "cmd_classify_internal.h"
#include "cmd_secret_rules.h"
#include <string.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>

/* ----- Secret reads -----
 * A command recognised as reading credentials, secrets, the environment or
 * shell history carries CMD_MASK_SECRETS and is at least SENSITIVE (the floor
 * is classify_mask_top()'s; spec decision 9, as changed on 2026-12-29). Best effort: a read these rules do not name is not flagged.
 *
 * Two kinds of rule, kept apart on purpose:
 *  - Path and variable rules (sens_scan_text) read the raw text of every
 *    segment under EVERY platform ruleset, so a wrongly detected platform, a
 *    device ruleset that rates the line SENSITIVE early, or a contradicted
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

_Thread_local char sens_phrase[CMD_REASON_MAX];

void sens_note(const char *phrase)
{
    if (!sens_phrase[0]) snprintf(sens_phrase, sizeof sens_phrase, "%s", phrase);
}

/* ----- The work budget of one top-level classification -----
 * Brace alternatives, readings, glob components, nested substitutions and the
 * commands of a loop or a group multiply: a hostile line under the 1,024-byte
 * cap once took seconds. The whole classification spends from one budget per
 * top-level call, whatever the number of its passes and spellings:
 *  - the secret-read scans in units of about one character comparison (a
 *    glob-matcher step, a byte copied or examined, a name rule tried). At
 *    SENS_WORK_MAX they stop and the line is marked: the rules could not
 *    finish reading it;
 *  - class_spend(), for each pass, command and walk, in the same units by the
 *    time it takes. It may go on for half as much again. Then what is nested,
 *    before and behind that point, is no longer rated: the line is marked,
 *    always asks and is CRITICAL, as any command in it could be.
 * Everyday commands spend a few thousand units; the busiest of a corpus of
 * 7,300 lines, several commands run together, 92,000. A line that uses up the
 * whole budget takes about 20 ms at -O2, so a batch of hostile commands cannot
 * freeze the window.
 * The limit grows by SENS_WORK_PER_BYTE for each byte of the command: the time
 * stays linear in its length, and a long harmless line (a pasted history
 * entry) is read in full rather than marked. */
#define SENS_WORK_MAX ((size_t)250000)
#define SENS_WORK_PER_BYTE ((size_t)32)
static _Thread_local size_t sens_work = 0;
static _Thread_local size_t sens_work_limit = SENS_WORK_MAX;
_Thread_local int sens_work_out = 0;
_Thread_local int class_work_out = 0;
_Thread_local int class_unread = 0;

/* A fresh budget for a top-level call on a command of `len` bytes. */
void sens_work_reset(size_t len)
{
    sens_work = 0;
    sens_work_out = class_work_out = 0;
    sens_work_limit = len < ((size_t)-1 - SENS_WORK_MAX) / SENS_WORK_PER_BYTE
                          ? SENS_WORK_MAX + len * SENS_WORK_PER_BYTE
                          : (size_t)-1;
}

/* Spends `units`; 1 (and the line marked) once the budget is gone. */
int sens_spend(size_t units)
{
    if (sens_work_out) return 1;
    if (sens_work > sens_work_limit || units > sens_work_limit - sens_work) {
        sens_work_out = 1;
        sens_note(SENS_COMPLEX);
        return 1;
    }
    sens_work += units;
    return 0;
}

/* The same for the rating of a command, which may go on for half as much again. */
int class_spend(size_t units)
{
    if (class_work_out) return 1;
    sens_work += units;
    if (sens_work <= sens_work_limit || sens_work - sens_work_limit <= sens_work_limit / 2) return 0;
    class_work_out = sens_work_out = 1;
    sens_note(SENS_COMPLEX);
    return 1;
}

/* What the last top-level call spent, and the most it could have: for the tests. */
size_t class_work_spent(size_t *limit)
{
    if (limit) *limit = sens_work_limit + sens_work_limit / 2;
    return sens_work;
}

int sens_ci_eq(const char *a, size_t al, const char *lit)
{
    return tok_eq_ci(a, al, lit);
}

int sens_ci_prefix(const char *a, size_t al, const char *lit)
{
    return tok_prefix_ci(a, al, lit);
}

static int sens_ci_suffix(const char *a, size_t al, const char *lit)
{
    size_t ll = strlen(lit);
    return al >= ll && ci_memcmp(a + al - ll, lit, ll) == 0;
}

/* 1 when a variable NAME holds a secret by its spelling: contains SECRET,
 * TOKEN, PASSWORD, PASSWD, PASSPHRASE, PRIVATE, API_KEY, APIKEY or ACCESS_KEY,
 * is PASS or ends in _PASS (DB_PASS, not BYPASS or TESTS_PASS), starts with AWS_,
 * ends in DATABASE_URL (a URL with its password), case-insensitive; or ends
 * in an upper-case _PWD (MYSQL_PWD: a lower-case "orig_pwd" is a directory),
 * except the directory names OLD_PWD, ORIG_PWD, SAVED_PWD, PREV_PWD and
 * LAST_PWD (SAVED_DB_PWD is still a password). */
int sens_name_is_secret(const char *n, size_t len)
{
    static const char *const needles[] = {
        "SECRET", "TOKEN", "PASSWORD", "PASSWD", "PASSPHRASE", "PRIVATE", "API_KEY", "APIKEY", "ACCESS_KEY", NULL
    };
    static const char *const joined[] = {
        "DBPASS", "PGPASS", "SSHPASS", "MYSQLPASS", "ROOTPASS", "USERPASS", "ADMINPASS", NULL
    };
    static const char *const dirs[] = { "OLD", "ORIG", "SAVED", "PREV", "LAST", NULL };
    if (len >= 4 && ci_memcmp(n, "AWS_", 4) == 0) return 1;
    if (sens_ci_suffix(n, len, "DATABASE_URL")) return 1;
    if (len > 4 && memcmp(n + len - 4, "_PWD", 4) == 0 && !tok_in_list(n, len - 4, dirs)) return 1;
    if (tok_eq(n, len, "PASS")) return 1;               /* in capitals only: "$pass" is mostly a counter */
    for (int i = 0; joined[i]; i++)
        if (sens_ci_eq(n, len, joined[i])) return 1;
    if (sens_ci_suffix(n, len, "_PASS") && !sens_ci_suffix(n, len, "TEST_PASS") &&
        !sens_ci_suffix(n, len, "TESTS_PASS") && !sens_ci_suffix(n, len, "NUM_PASS"))
        return 1;
    for (int i = 0; needles[i]; i++) {
        size_t nl = strlen(needles[i]);
        for (size_t j = 0; j + nl <= len; j++)
            if (ci_memcmp(n + j, needles[i], nl) == 0) return 1;
    }
    return 0;
}

/* 1 when a variable NAME holds the path of a secret file: HISTFILE,
 * KUBECONFIG, PGPASSFILE (case-insensitive). Its value is not a secret;
 * the file it names is, so it counts only where a command may read it. */
int sens_name_is_secret_path(const char *n, size_t len)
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

/* Set while sens_text_names_file() looks for a secret file: a variable that
 * holds a secret is not one. */
static _Thread_local int sens_files_only = 0;

/* Set by sens_scan_reading() for the words after one that shows files. */
static _Thread_local int sens_shown = 0;

static int sens_shows_files(const char *w, size_t n)
{
    static const char *const cmds[] = {
        "cat", "head", "tail", "less", "more", "most", "tac", "nl", "strings", "xxd", "od", "hexdump",
        "hd", "base64", "base32", "bat", "batcat", "ccat", "rev", "paste", "fold", "type", "gc",
        "get-content", "zcat", "cut", "sort", "uniq", "diff", "cmp", "awk", "gawk", NULL
    };
    size_t l;
    const char *b = strip_path(w, n, &l);
    for (int i = 0; cmds[i]; i++)
        if (sens_ci_eq(b, l, cmds[i])) return 1;
    return 0;
}

static int sens_var_is_secret(const char *n, size_t len)
{
    if (sens_files_only) return sens_name_is_secret_path(n, len);
    return sens_name_is_secret(n, len) || (!sens_path_names_only && sens_name_is_secret_path(n, len));
}

/* The $VAR, ${VAR...}, %VAR%, $env:VAR and ${env:VAR} forms in one word
 * (spaces and shell operators already split it). */
int sens_var_in_word(const char *t, size_t n)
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

/* A glob-bearing path token ('*', '?', '[' or '{' and a '/') names a secret
 * when it lies under a home directory's dot-entries (~/. $HOME/. /root/.
 * /home/<x>/.) or names .ssh, .aws, .kube, .gnupg or .config/gcloud: so
 * the glob in a dot-entry of the home directory names one, while a
 * release-file glob under /etc and a bare listing of /home do not. */
static int sens_glob_path_secret(const char *t, size_t n)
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
    (void)sens_spend(96);   /* about ninety name rules */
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
        sens_ci_eq(cs, cl, ".git-credentials") || cmd_secret_file(prev, prev_len, cs, cl, last) ||
        (last && (sens_ci_eq(cs, cl, ".env") || sens_ci_prefix(cs, cl, ".env."))) ||
        /* not "/etc/pass*", which is passwd, or pam.d's "common-password" */
        (last && !sens_path_names_only &&
         !(prev && (sens_ci_eq(prev, prev_len, "pam.d") ||
                    (sens_ci_eq(prev, prev_len, "etc") && sens_ci_prefix(cs, cl, "pass")))) &&
         cmd_secret_named(cs, cl, sens_shown)) ||
        (prev && sens_ci_eq(prev, prev_len, ".aws") && sens_ci_eq(cs, cl, "credentials")) ||
        (prev && sens_ci_eq(prev, prev_len, ".kube") && sens_ci_eq(cs, cl, "config")) ||
        (prev && sens_ci_eq(prev, prev_len, "etc") &&
         (sens_ci_eq(cs, cl, "shadow") || sens_ci_eq(cs, cl, "gshadow") ||
          sens_ci_eq(cs, cl, "shadow-") || sens_ci_eq(cs, cl, "gshadow-") ||
          sens_ci_eq(cs, cl, "sudoers") || sens_ci_eq(cs, cl, "sudoers.d"))))
        return SENS_CRED;
    if (sens_ci_eq(cs, cl, ".history") || sens_ci_suffix(cs, cl, "_history") ||
        sens_ci_eq(cs, cl, "ConsoleHost_history.txt") || sens_ci_suffix(cs, cl, ".HistorySavePath"))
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

/* Parent directories whose children are secret by name ("etc/shadow",
 * ".aws/credentials"): a glob parent that can be one of them is tried as it.
 * A glob that does not open with '.', '?' or '[' cannot match a dot-name. */
static const char *const sens_glob_parents[] = { "etc", ".aws", ".kube", ".docker", "gh", "ssh", NULL };

/* The phrase a glob component cs[0..cl) names, NULL when none. A secret
 * name must match it with enough fixed positions (a literal, '?' or a class;
 * '*' fixes nothing): one when the name is secret only because of its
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
     * needs (under a secret parent), two otherwise, and an extension
     * needs two. "*" and a run of them name nothing, at no cost. */
    if (fixed < (parent ? 1u : 2u)) return NULL;
    if (!ext_form) {
        /* "gshadow" after "cat" names a secret in any directory: not for a
         * glob, which would then need as many fixed positions as elsewhere */
        const int shown = sens_shown;
        const char *found = NULL;
        sens_shown = 0;
        for (int g = 0; sens_glob_names[g] && !found; g++) {
            const char *nm = sens_glob_names[g];
            size_t nl = strlen(nm);
            if (!sens_glob_match_toks(t, n, nm, nl)) continue;
            if (sens_work_out) break;
            const char *ph = sens_comp_phrase(nm, nl, prev, prev_len, last, saw_proc);
            if (!ph) continue;
            int by_parent = sens_comp_phrase(nm, nl, NULL, 0, last, 0) == NULL;
            if (fixed >= ((by_parent && parent) ? 1 : elsewhere)) found = ph;
        }
        sens_shown = shown;
        if (sens_work_out) return SENS_COMPLEX;
        if (found) return found;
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

/* The phrase for one path-like token, NULL when it names nothing secret.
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
             * each parent that makes a name secret. */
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
    return sens_glob_path_secret(t, n) ? SENS_CRED : NULL;
}

static int sens_is_word_break(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == ';' || c == '|' ||
           c == '&' || c == '<' || c == '>' || c == '(' || c == ')';
}

/* 1 when the lower- or upper-case text `lit` (lower case) is in s[0..n). */
int sens_has_ci(const char *s, size_t n, const char *lit)
{
    size_t ll = strlen(lit);
    for (size_t i = 0; i + ll <= n; i++)
        if (ci_memcmp(s + i, lit, ll) == 0) return 1;
    return 0;
}

/* The phrase one word names as a path: "--file=~/.netrc", "host:~/.ssh/id_rsa",
 * "if=.env", "@.env": the path is the part after an '=', a ':' or curl's '@'. */
static const char *sens_word_path_phrase(const char *w, size_t n)
{
    size_t a = 0;
    for (size_t k = 0; k <= n; k++) {
        if (k == n || w[k] == '=' || w[k] == ':') {
            const char *ph = sens_path_phrase(w + a, k - a);
            if (ph) return ph;
            a = k + 1;
            if (a < n && w[a] == '@') a++;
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
const char *sens_opaque_path_phrase(const char *w, size_t n)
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

/* The first secrets phrase in one normalised reading, word by word. */
const char *sens_scan_reading(const char *s, size_t n)
{
    size_t i = 0;
    const char *ph = NULL;
    sens_shown = 0;
    while (i < n && !ph) {
        for (; i < n && sens_is_word_break(s[i]); i++) {
            if (s[i] == '<') sens_shown = 1;
            else if (s[i] == ';' || s[i] == '|' || s[i] == '&') sens_shown = 0;
        }
        size_t st = i;
        while (i < n && !sens_is_word_break(s[i])) i++;
        if (i == st) continue;
        if (sens_spend(i - st + 1)) ph = SENS_COMPLEX;
        else if (sens_var_in_word(s + st, i - st)) ph = SENS_VAR;
        else ph = sens_opaque_path_phrase(s + st, i - st);
        if (!sens_shown) sens_shown = sens_shows_files(s + st, i - st);
    }
    sens_shown = 0;
    return ph;
}

/* The extglob reading of a whole command line, once per top-level call: an
 * alternative list ("@(passwd|shadow)") holds a '|', which splits segments.
 * Read as written and, when the line holds ANSI-C or locale quoting, also
 * decoded as sens_scan_text() decodes it ("@($'shadow')", "@(sha$'\x64'ow)"),
 * each decoded reading cut at a NUL too when it held one. */
__attribute__((noinline)) void sens_scan_extglob(const char *s, size_t n)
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

/* Set for the whole top-level line (classify_core() at depth 0) when the
 * line can hand a path one segment names on to another command: then no
 * segment counts as only naming a path. */
_Thread_local int sens_line_hands_on = 0;

/* 1 when the line s[0..n) can hand a path on: "$_" or "${_" (the last word
 * of the command before); history expansion, a '!' outside single quotes
 * followed by a word designator or event ("!$", "!!:1", "!-1", "!echo:1";
 * not "!=", "! cmd", "$!", "${!x}" or a glob's "[!a]"); a pipe anywhere
 * ("|", "|&", not "||"); any '(' (a subshell, a substitution, PowerShell's
 * "(gc $env:X)"); a "{ ...; }" group; bash 5.3's "${ ...; }" and
 * "${| ...; }". Quotes are not looked at for these last ones: more marks,
 * never fewer. */
int sens_line_can_hand_on(const char *s, size_t n)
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

/* 1 when the segment seg[0..n) runs a command that only names a path and
 * never shows a file's content (echo, ls, stat, test, cd, ...), with no
 * substitution, input redirection or pipe that could hand the name to
 * another command. The text after the segment is read up to the next
 * non-blank character: a pipe there ("echo $KUBECONFIG | xargs cat") also
 * rules it out. */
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

/* The first secrets phrase in seg[0..n), in every reading of its quotes and
 * escapes. Leaf function: it never recurses, so its buffer does not count
 * against the classifier's recursion depth. Allocation failure fails closed. */
__attribute__((noinline)) static const char *sens_text_phrase(const char *seg, size_t n)
{
    char stack_buf[512];
    char *buf = stack_buf;
    if (n + 1 > sizeof stack_buf) {
        buf = (char *)malloc(n + 1);
        if (!buf) return SENS_CRED;
    }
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
    if (buf != stack_buf) free(buf);
    return ph;
}

/* Scans one segment's text for secret paths and variables. */
void sens_scan_text(const char *seg, size_t n)
{
    sens_scan_unc(seg, n);
    /* Inside a command substitution the text is a piece of a segment whose
     * readings were scanned already (word for word the same words): read
     * once, not once per nesting level. */
    if (sens_in_subst || sens_phrase[0]) return;
    sens_path_names_only = sens_seg_names_paths_only(seg, n);
    const char *ph = sens_text_phrase(seg, n);
    sens_path_names_only = 0;
    if (ph) sens_note(ph);
}

/* 1 when the text names a secret file. */
int sens_text_names_file(const char *seg, size_t n)
{
    sens_files_only = 1;
    const char *ph = sens_text_phrase(seg, n);
    sens_files_only = 0;
    return ph != NULL;
}

/* ----- Names, sizes and public files -----
 * The path rules go by a name, not by what the command does with it, so "ls
 * ~/.ssh" and "cat ~/.ssh/id_rsa.pub" were marked. The few exact forms below show
 * nothing secret and lose the mark. The line is read as a whole and must be
 * nothing but one of them: plain words, one command, no quote, variable, glob,
 * brace, redirection or line break, no "..", and no option but those named. All
 * else keeps its rating, a harmless line that is written differently included. */

/* The word that starts at *p, and *p moved past it and the blanks after it. */
static const char *harmless_word(const char **p, size_t *n)
{
    const char *w = *p;
    *n = strcspn(w, " \t");
    *p = w + *n + strspn(w + *n, " \t");
    return w;
}

/* Only letters, digits, "/", ".", "_", "-", blanks, and "~" at the start of a
 * word; no ".." component and no "//", which can name a network share. */
static int harmless_text(const char *s)
{
    for (size_t i = 0; s[i]; i++) {
        const char prev = i ? s[i - 1] : ' ';
        const int starts = prev == ' ' || prev == '\t' || prev == '/';
        if (isalnum((unsigned char)s[i]) || strchr("_- \t", s[i])) continue;
        if (s[i] == '~' && (prev == ' ' || prev == '\t')) continue;
        if (s[i] == '/' && prev != '/') continue;
        if (s[i] == '.' && !(starts && s[i + 1] == '.')) continue;
        return 0;
    }
    return 1;
}

/* A public key, known_hosts or a template of a .env file, in a folder that the
 * path rules say nothing about (".ssh" itself aside). */
static int harmless_public_file(const char *w, size_t n)
{
    static const char *const templates[] = { ".env.example", ".env.sample", ".env.template", NULL };
    size_t dir = n;
    while (dir > 0 && w[dir - 1] != '/') dir--;
    const char *name = w + dir;
    const size_t nl = n - dir;
    const int pub = nl > 4 && memcmp(name + nl - 4, ".pub", 4) == 0 && isalnum((unsigned char)name[0]);
    if (!sens_text_phrase(w, dir))
        return tok_in_list(name, nl, templates) || (pub && tok_prefix(name, nl, "id_"));
    if (dir < 5 || memcmp(w + dir - 5, ".ssh/", 5) != 0 || (dir > 5 && w[dir - 6] != '/')) return 0;
    return !sens_text_phrase(w, dir - 5) && (pub || tok_eq(name, nl, "known_hosts"));
}

/* ".env" itself, for its size. */
static int harmless_sized_file(const char *w, size_t n)
{
    if (n < 4 || memcmp(w + n - 4, ".env", 4) != 0) return 0;
    return n == 4 || (w[n - 5] == '/' && !sens_text_phrase(w, n - 4));
}

#define HARMLESS_FILES 16u     /* more names than this are not read */

/* 1 when the whole line is one of the forms that show no secret. */
int sens_line_harmless(const char *line)
{
    size_t n, files = 0;
    /* marked for a path, and not because there was too much to read */
    if (strcmp(sens_phrase, SENS_CRED) != 0 && strcmp(sens_phrase, SENS_HIST) != 0) return 0;
    if (!harmless_text(line)) return 0;
    const char *p = line + strspn(line, " \t");
    const char *cmd = harmless_word(&p, &n);
    const int ls = tok_eq(cmd, n, "ls"), st = tok_eq(cmd, n, "stat");
    const int cat = tok_eq(cmd, n, "cat"), wc = tok_eq(cmd, n, "wc");
    if (!ls && !st && !cat && !wc) return 0;
    if (wc) {
        const char *opt = harmless_word(&p, &n);
        if (!tok_eq(opt, n, "-c")) return 0;
    }
    while (*p) {
        const char *w = harmless_word(&p, &n);
        if (w[0] == '-') {
            if (!ls || files || n < 2 || strspn(w + 1, "1AFSadhlrt") < n - 1) return 0;
            continue;
        }
        if (cat && !harmless_public_file(w, n)) return 0;
        if (wc && !harmless_sized_file(w, n)) return 0;
        if (++files > HARMLESS_FILES) return 0;
    }
    return files > 0;
}
