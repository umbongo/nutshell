/* src/core/cmd_classify_token.c -- Reading a command line into words: tokens,
 * the POSIX and PowerShell quoting models, and the test for an active
 * expansion. tok_mode is the quoting reading every word-level scan uses. */
#include "cmd_classify_internal.h"
#include <string.h>
#include <ctype.h>

/* ----- Token extraction helpers ----- */

static int ci_lower(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

int ci_memcmp(const char *a, const char *b, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        int ca = ci_lower((unsigned char)a[i]);
        int cb = ci_lower((unsigned char)b[i]);
        if (ca != cb) return ca - cb;
    }
    return 0;
}

/* Strips a leading path off a token -- POSIX '/' or Windows '\',
 * whichever appears last, so "/usr/bin/sh" and "C:\Windows\System32\
 * cmd.exe" both resolve to their final component -- and a trailing
 * ".exe", matched case-insensitively so "cmd.exe" and "CMD.EXE" both
 * become "cmd". This lets a Windows interpreter invoked by its full path
 * be recognised as a pipe target the same way as its bare name. */
const char *strip_path(const char *tok, size_t len, size_t *out_len)
{
    const char *base = tok;
    for (size_t i = 0; i < len; i++) {
        if (tok[i] == '/' || tok[i] == '\\') base = tok + i + 1;
    }
    size_t blen = (size_t)((tok + len) - base);
    if (blen >= 4 && ci_memcmp(base + blen - 4, ".exe", 4) == 0)
        blen -= 4;
    *out_len = blen;
    return base;
}

int tok_eq(const char *tok, size_t tlen, const char *lit)
{
    size_t llen = strlen(lit);
    if (tlen != llen) return 0;
    return memcmp(tok, lit, tlen) == 0;
}

int tok_prefix(const char *tok, size_t tlen, const char *prefix)
{
    size_t plen = strlen(prefix);
    if (tlen < plen) return 0;
    return memcmp(tok, prefix, plen) == 0;
}

int tok_eq_ci(const char *tok, size_t tlen, const char *lit)
{
    size_t llen = strlen(lit);
    if (tlen != llen) return 0;
    return ci_memcmp(tok, lit, tlen) == 0;
}

int tok_prefix_ci(const char *tok, size_t tlen, const char *prefix)
{
    size_t plen = strlen(prefix);
    if (tlen < plen) return 0;
    return ci_memcmp(tok, prefix, plen) == 0;
}

int tok_in_list(const char *tok, size_t tlen, const char *const *list)
{
    for (int i = 0; list[i]; i++) {
        if (tok_eq(tok, tlen, list[i])) return 1;
    }
    return 0;
}

int tok_has_prefix(const char *tok, size_t tlen, const char *const *list)
{
    for (int i = 0; list[i]; i++) {
        if (tok_prefix(tok, tlen, list[i])) return 1;
    }
    return 0;
}

/* ----- M4: verb-anywhere token scan -----
 * Case-insensitive search for an exact-match token anywhere in a segment.
 * MikroTik RouterOS puts its verb last ("/ip firewall filter remove
 * numbers=0"), so its classifier scans every token rather than only the
 * first (spec M4). */
int seg_has_token_ci(const char *seg, size_t len, const char *lit)
{
    const char *p = seg;
    const char *end = seg + len;
    const char *ts;
    size_t tl;
    while (p < end && next_token(&p, &ts, &tl)) {
        if (tok_eq_ci(ts, tl, lit)) return 1;
    }
    return 0;
}

/* ----- Quoting model -----
 * A proposed command may reach a POSIX shell or PowerShell, and the two
 * disagree about escapes: a POSIX shell escapes the next character with a
 * backslash (outside single quotes), PowerShell escapes it with a backtick
 * and treats a backslash as an ordinary character. Inside single quotes
 * neither shell escapes anything; only the closing quote ends the span.
 *
 * A metacharacter (| ; & < >) is "active" when it is outside quotes and not
 * escaped. The segment splitter and the redirect scan read the command under
 * both interpretations. Where the two disagree about which characters are
 * active, or where a quote or escape is left open at the end, the command is
 * ambiguous: classify_core() then takes the worse of the two readings and
 * never reports it better than CMD_SENSITIVE. */

/* The quoting reading every word-level scan (next_token, next_shell_word)
 * uses. classify_pass() sets it for the duration of one pass, so the
 * per-command flag checks split words exactly the way that pass's segment
 * splitter did. Thread-local: classification may run on more than one
 * thread. */
_Thread_local QuoteMode tok_mode = QMODE_POSIX;

/* PowerShell also accepts the typographic quotes as string delimiters:
 * U+2018..U+201B as single quotes and U+201C..U+201E as double quotes
 * (UTF-8 E2 80 98..9E). Returns 1 for a single, 2 for a double, else 0. */
int pwsh_typo_quote(const char *p, const char *end)
{
    if (end - p >= 3 && (unsigned char)p[0] == 0xE2 && (unsigned char)p[1] == 0x80) {
        unsigned char c = (unsigned char)p[2];
        if (c >= 0x98 && c <= 0x9B) return 1;
        if (c >= 0x9C && c <= 0x9E) return 2;
    }
    return 0;
}

int has_typo_quote(const char *s)
{
    const char *end = s + strlen(s);
    for (const char *p = s; p < end; p++)
        if (pwsh_typo_quote(p, end)) return 1;
    return 0;
}

void quote_scan_init(QuoteScan *qs, QuoteMode mode)
{
    qs->mode = mode;
    qs->in_sq = 0;
    qs->in_dq = 0;
    qs->dangling = 0;
}

static int quote_scan_balanced(const QuoteScan *qs)
{
    return !qs->in_sq && !qs->in_dq && !qs->dangling;
}

/* Consume the character at *pp (and the character it escapes, if it is an
 * escape). Returns 1 when that character is active -- unquoted and not
 * escaped -- else 0. Always advances *pp by one or two, never past end. */
int quote_step(QuoteScan *qs, const char **pp, const char *end)
{
    const char *p = *pp;
    char c = *p;
    char esc = (qs->mode == QMODE_POSIX) ? '\\' : '`';

    *pp = p + 1;
    if (qs->mode == QMODE_PWSH) {
        int tq = pwsh_typo_quote(p, end);
        if (tq) {
            *pp = p + 3;
            if (qs->in_sq) { if (tq == 1) qs->in_sq = 0; return 0; }
            if (qs->in_dq) { if (tq == 2) qs->in_dq = 0; return 0; }
            if (tq == 1) qs->in_sq = 1; else qs->in_dq = 1;
            return 0;
        }
    }
    if (qs->in_sq) {
        if (c == '\'') qs->in_sq = 0;
        return 0;
    }
    if (c == esc) {
        if (p + 1 < end) *pp = p + 2;
        else qs->dangling = 1;
        return 0;
    }
    if (qs->in_dq) {
        if (c == '"') qs->in_dq = 0;
        return 0;
    }
    if (c == '\'') { qs->in_sq = 1; return 0; }
    if (c == '"')  { qs->in_dq = 1; return 0; }
    return 1;
}

int is_shell_meta(char c)
{
    return c == '|' || c == ';' || c == '&' || c == '<' || c == '>';
}

/* Next active metacharacter (and, with blanks set, word-splitting blank) at
 * or after *pp, or NULL at end of input. */
static const char *next_active_sep(QuoteScan *qs, const char **pp, const char *end,
                                   int blanks)
{
    while (*pp < end) {
        const char *here = *pp;
        if (quote_step(qs, pp, end) &&
            (is_shell_meta(*here) || (blanks && (*here == ' ' || *here == '\t'))))
            return here;
    }
    return NULL;
}

/* 1 when the POSIX and PowerShell readings of the command activate exactly
 * the same metacharacters (and, with blanks set, split words at the same
 * blanks), and both close every quote and escape. Blanks matter because the
 * per-command flag checks work word by word: "a\ -o F" is one word to a
 * POSIX shell and two to PowerShell. */
int quoting_agrees(const char *command, int blanks)
{
    const char *end = command + strlen(command);
    QuoteScan a, b;
    const char *pa = command, *pb = command;
    quote_scan_init(&a, QMODE_POSIX);
    quote_scan_init(&b, QMODE_PWSH);
    for (;;) {
        const char *ma = next_active_sep(&a, &pa, end, blanks);
        const char *mb = next_active_sep(&b, &pb, end, blanks);
        if (ma != mb) return 0;
        if (!ma) break;
    }
    return quote_scan_balanced(&a) && quote_scan_balanced(&b);
}

/* ----- Word splitting -----
 * next_token() returns the next shell word of a segment as a raw span (the
 * quotes are still in it), reading quotes and escapes with tok_mode: a ';',
 * '|', '&', '<' or '>' inside quotes or escaped is part of the word, so a
 * flag after a quoted separator is still seen. It stops, returning 0, at an
 * active '|', ';' or '&' (the end of the segment). A redirection -- an
 * optional fd number, the operator (<, >, >>, >|, <>, <<, <<<, >&, <&, &>,
 * &>>) and its target word -- is skipped as a whole: it is not an argument
 * of the command, and scan_redirects() judges it separately. */

/* If p starts a redirection operator, returns the first character after the
 * operator; else NULL. The segment splitter steps over an operator with this
 * too, so that both agree on where a command ends. */
const char *redirect_op_end(const char *p, const char *end)
{
    const char *r = p;
    if (r + 1 < end && *r == '&' && r[1] == '>') {
        r += 2;
        if (r < end && *r == '>') r++;
        return r;
    }
    while (r < end && *r >= '0' && *r <= '9') r++;
    if (r >= end || (*r != '<' && *r != '>')) return NULL;
    if (*r == '>') {
        r++;
        if (r < end && (*r == '>' || *r == '&' || *r == '|')) r++;
    } else {
        r++;
        if (r < end && *r == '<') {
            r++;
            if (r < end && (*r == '<' || *r == '-')) r++;
        } else if (r < end && (*r == '&' || *r == '>')) {
            r++;
        }
    }
    return r;
}

/* End of the word starting at p (quote-aware, tok_mode). */
static const char *word_end(const char *p, const char *end)
{
    QuoteScan qs;
    quote_scan_init(&qs, tok_mode);
    while (p < end) {
        const char *here = p;
        char c = *here;
        if (quote_step(&qs, &p, end) &&
            (c == ' ' || c == '\t' || is_shell_meta(c)))
            return here;
    }
    return end;
}

/* The segment being rated. A token read from inside it ends with it, whatever
 * follows in the line. */
static _Thread_local uintptr_t span_from, span_to;

TokSpan tok_span_set(const char *seg, size_t len)
{
    TokSpan was = { span_from, span_to };
    span_from = (uintptr_t)seg;
    span_to = span_from + len;
    return was;
}

void tok_span_restore(TokSpan was)
{
    span_from = was.from;
    span_to = was.to;
}

/* Where the text at p ends: with the segment, or, in a copy a rule made, with
 * the string. */
static const char *tok_limit(const char *p)
{
    uintptr_t at = (uintptr_t)p;
    return at >= span_from && at <= span_to ? p + (span_to - at) : p + strlen(p);
}

int next_token(const char **p, const char **start, size_t *len)
{
    return next_token_to(p, tok_limit(*p), start, len);
}

/* next_token() for a caller that reads a whole line and knows where the
 * string ends, so that its length is not taken again for every word. */
int next_token_to(const char **p, const char *end, const char **start, size_t *len)
{
    const char *q = *p;
    for (;;) {
        while (q < end && (*q == ' ' || *q == '\t')) q++;
        if (q >= end) { *p = q; return 0; }
        const char *r = redirect_op_end(q, end);
        if (r) {
            while (r < end && (*r == ' ' || *r == '\t')) r++;
            q = (r < end && !is_shell_meta(*r)) ? word_end(r, end) : r;
            continue;
        }
        if (*q == '|' || *q == ';' || *q == '&') { *p = q; return 0; }
        break;
    }
    *start = q;
    q = word_end(q, end);
    *p = q;
    *len = (size_t)(q - *start);
    return *len > 0;
}

/* 1 when a word's raw text hides a leading '-' behind a quote or an escape
 * ("'-o'", "\-o", "\"--output\""): a flag the per-command checks would
 * otherwise mistake for an operand. */
int tok_is_obscured_flag(const char *tok, size_t len)
{
    size_t i = 0;
    int quoted = 0;
    while (i < len) {
        char c = tok[i];
        if (c == '\'' || c == '"') { quoted = 1; i++; continue; }
        if (c == '\\' || c == '`') { quoted = 1; i++; break; }
        if ((unsigned char)c == 0xE2 && pwsh_typo_quote(tok + i, tok + len)) {
            quoted = 1; i += 3; continue;
        }
        break;
    }
    return quoted && i < len && tok[i] == '-';
}

/* ----- Active shell expansion detection -----
 * Some allow-listed READ commands are safe only while every argument is
 * literal: an unquoted (or double-quoted, where it still expands) shell
 * expansion can produce a flag or path the per-command checks never see, so
 * a word containing one makes the segment at least SENSITIVE. Checked on the
 * word's raw span, quotes and escapes still in it -- callers that already
 * unquote a word (find, sed) must check the raw span before they do. */

static const char *const expansion_exempt_vars[] = {
    "HOME", "PWD", "USER", "LOGNAME", "HOSTNAME", NULL
};

static int is_exempt_var_name(const char *name, size_t len)
{
    return tok_in_list(name, len, expansion_exempt_vars);
}

/* Length of the shell identifier (letter/underscore then alnum/underscore)
 * starting at p, up to end; 0 when p does not start one. */
size_t var_name_len(const char *p, const char *end)
{
    if (p >= end || !(isalpha((unsigned char)*p) || *p == '_')) return 0;
    size_t n = 1;
    while (p + n < end && (isalnum((unsigned char)p[n]) || p[n] == '_')) n++;
    return n;
}

/* 1 when tok[0..len) contains a shell expansion active under the word's own
 * quoting: brace expansion ("{a,b}" / "{1..3}") and $'...'/$"..." only when
 * fully unquoted (bash never expands either inside single or double
 * quotes); $@ $* $# $? $- $$ $! $0-$9, ${...} and $NAME whenever not inside
 * single quotes (double quotes do not block a variable expansion). A
 * leading '~' is never treated as an expansion here -- tilde expansion is
 * exempt. HOME/PWD/USER/LOGNAME/HOSTNAME are exempt too, bare or spelled
 * "${NAME}". */
int tok_has_active_expansion(const char *tok, size_t len)
{
    int in_sq = 0, in_dq = 0;
    for (size_t i = 0; i < len; i++) {
        char c = tok[i];
        if (in_sq) {
            if (c == '\'') in_sq = 0;
            continue;
        }
        if (c == '\\') { if (i + 1 < len) i++; continue; }
        if (c == '\'') { in_sq = 1; continue; }
        if (c == '"') { in_dq = !in_dq; continue; }
        if (c == '{' && !in_dq) {
            size_t j = i + 1;
            int has_comma = 0, has_range = 0;
            while (j < len && tok[j] != '}') {
                if (tok[j] == ',') has_comma = 1;
                if (tok[j] == '.' && j + 1 < len && tok[j + 1] == '.') has_range = 1;
                j++;
            }
            if (j < len && (has_comma || has_range)) return 1;
            continue;
        }
        if (c != '$') continue;
        size_t j = i + 1;
        if (j >= len) continue;
        if (!in_dq && (tok[j] == '\'' || tok[j] == '"')) return 1;   /* $'...' $"..." */
        if (strchr("@*#?$!-", tok[j])) return 1;
        if (tok[j] >= '0' && tok[j] <= '9') return 1;
        if (tok[j] == '{') {
            size_t k = j + 1;
            size_t nlen = var_name_len(tok + k, tok + len);
            if (nlen > 0 && k + nlen < len && tok[k + nlen] == '}' &&
                is_exempt_var_name(tok + k, nlen)) {
                i = k + nlen;      /* skip past the exempt "${NAME}" */
                continue;
            }
            return 1;
        }
        {
            size_t nlen = var_name_len(tok + j, tok + len);
            if (nlen > 0) {
                if (is_exempt_var_name(tok + j, nlen)) { i = j + nlen - 1; continue; }
                return 1;
            }
        }
    }
    return 0;
}

/* Reads the next shell word at *pp, up to end, with POSIX quoting: '...'
 * is literal, "..." and a bare backslash escape the next character. Stops
 * at unquoted whitespace or an unquoted | ; & < >. Writes the unquoted text
 * to out (NUL-terminated; *truncated set when it did not fit) and the raw
 * span to raw_start and raw_end. Returns 0 when no word remains. Unlike
 * next_token(), an escaped or quoted ';' (find's "\;" terminator) is part
 * of a word, so a scan does not stop there. */
int next_shell_word(const char **pp, const char *end,
                           char *out, size_t out_size, int *truncated,
                           const char **raw_start, const char **raw_end)
{
    const char *p = *pp;
    size_t n = 0;
    int in_sq = 0, in_dq = 0;
    int pwsh = (tok_mode == QMODE_PWSH);
    char esc = pwsh ? '`' : '\\';

    *truncated = 0;
    for (;;) {
        while (p < end && (*p == ' ' || *p == '\t')) p++;
        if (p >= end) { *pp = p; return 0; }
        const char *r = redirect_op_end(p, end);
        if (!r) break;
        while (r < end && (*r == ' ' || *r == '\t')) r++;
        p = (r < end && !is_shell_meta(*r)) ? word_end(r, end) : r;
    }
    if (*p == '|' || *p == ';' || *p == '&') {
        *pp = p;
        return 0;
    }
    *raw_start = p;
    while (p < end) {
        char c = *p;
        int tq = pwsh ? pwsh_typo_quote(p, end) : 0;
        if (in_sq) {
            if (tq == 1) { p += 3; in_sq = 0; continue; }
            p++;
            if (c == '\'') { in_sq = 0; continue; }
        } else if (in_dq) {
            if (tq == 2) { p += 3; in_dq = 0; continue; }
            p++;
            if (c == '"') { in_dq = 0; continue; }
            if (c == esc && p < end) c = *p++;
        } else {
            if (c == ' ' || c == '\t' || c == '|' || c == ';' || c == '&' ||
                c == '<' || c == '>')
                break;
            if (tq) { p += 3; if (tq == 1) in_sq = 1; else in_dq = 1; continue; }
            p++;
            if (c == '\'') { in_sq = 1; continue; }
            if (c == '"')  { in_dq = 1; continue; }
            if (c == esc && p < end) c = *p++;
        }
        if (n + 1 < out_size) out[n++] = c;
        else *truncated = 1;
    }
    out[n] = '\0';
    *raw_end = p;
    *pp = p;
    return 1;
}

/* The raw word ts[0..tl) with its quotes and escapes removed (tok_mode). */
void tok_unquote(const char *ts, size_t tl, char *out, size_t out_size)
{
    const char *pp = ts;
    const char *rs, *re;
    int trunc = 0;
    out[0] = '\0';
    (void)next_shell_word(&pp, ts + tl, out, out_size, &trunc, &rs, &re);
}

/* 1 when a word's raw text has a quote or an escape in it. */
int word_has_quoting(const char *ts, size_t tl)
{
    for (size_t i = 0; i < tl; i++) {
        char c = ts[i];
        if (c == '\'' || c == '"' || c == '\\' || c == '`' ||
            (unsigned char)c == 0xE2)
            return 1;
    }
    return 0;
}

/* 1 when an unquoted word can be written back into a command line without
 * changing how it splits or what it means. */
int word_is_plain(const char *w)
{
    if (!w[0]) return 0;
    for (const char *c = w; *c; c++) {
        if (strchr(" \t\r\n|;&<>()$`'\"=", *c)) return 0;
        if (*c == '\\' && tok_mode == QMODE_POSIX) return 0;
    }
    return 1;
}
