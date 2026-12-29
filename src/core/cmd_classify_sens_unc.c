/* src/core/cmd_classify_sens_unc.c -- UNC paths (\\host\share, //host/share):
 * finding one in the decoded words of a segment, and naming the hosts. Windows
 * sends the user's NTLM hash to such a host, so the command always asks. */
#include "cmd_classify_internal.h"
#include <string.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>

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

/* The UNC marker: whether it was noted, and the share hosts that came with
 * it, in the order found. Reading over the network is otherwise a read
 * (maintainer, 2026-12-05); a UNC path is not, because Windows sends the
 * user's NTLM hash to the host it names. */
#define SENS_NET_KEEP 4
#define SENS_NET_HOST_MAX 160
static _Thread_local char sens_net_host[SENS_NET_KEEP][SENS_NET_HOST_MAX];
static _Thread_local int sens_net_stored = 0;
_Thread_local int sens_net_any = 0;
_Thread_local int sens_net_unread = 0;   /* a word the UNC rule could not finish reading */

void sens_net_reset(void)
{
    sens_net_stored = 0;
    sens_net_any = 0;
    sens_net_unread = 0;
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
int sens_net_phrase_build(char *out, size_t cap)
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

void sens_scan_unc(const char *seg, size_t n)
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
