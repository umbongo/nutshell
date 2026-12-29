/* src/core/cmd_classify_sens_expand.c -- What a shell makes of a word before a
 * command sees it: ANSI-C text, quotes and escapes taken off, brace lists,
 * extglob groups and expansions. The secret-read rules read every form. */
#include "cmd_classify_internal.h"
#include <string.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>

/* Decodes the ANSI-C quoted string $'...' whose '$' is at s[*pi] (s[*pi + 1]
 * is the quote) into out from o, at most up to cap - 1; returns the new
 * length and leaves *pi on the closing quote (or at n - 1). \xHH, \NNN
 * (octal), \n \t \r \a \b \f \v \e and \c (any other character
 * itself, so \\ \' \" ) are read as bash reads them. A NUL is dropped, or with
 * nul_cut ends the string as bash ends it ($'.env\0x' is ".env"); either way
 * sens_ansi_nul is set, so the caller can add the cut reading. Never writes
 * more bytes than it consumes. */
_Thread_local int sens_ansi_nul = 0;   /* a decoded NUL was seen */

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
int sens_plain(const char *tok, size_t len, char *out, size_t cap)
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
size_t sens_normalise(const char *seg, size_t n, char *out, int bs_sep, int bt_remove,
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

/* The command line as the class rules read it best: a line continued with a
 * backslash joined, ANSI-C text ($'rm') and a locale string ($"rm") as plain
 * quoted text, a line break before a closing bracket as ';', and "`a; b`" as
 * "$(a; b)". With `windows` the continuations of PowerShell and cmd count too.
 * NULL when that is the line itself; the caller frees it. */
char *shell_respelled(const char *line, int windows)
{
    size_t n = strlen(line), o = 0;
    if (!strpbrk(line, "\n`") && !strstr(line, "$'") && !strstr(line, "$\"")) return NULL;
    if (n > ((size_t)-1 - 16) / 4) return NULL;
    char *out = (char *)malloc(4 * n + 16), *text = (char *)malloc(n + 1);
    if (!out || !text) { free(out); free(text); return NULL; }
    SensQuote q = { 0, 0, 0, 0 };
    char last = '\n';                              /* the last character that is no blank */
    const char *tick = NULL;                       /* the backtick that ends a command */
    for (size_t i = 0; i < n; i++) {
        char c = line[i];
        int literal = q.sq, step = sens_quote_step(&q, line, n, i);
        size_t brk = i + 1 < n && line[i + 1] == '\r' ? i + 2 : i + 1;
        if (!literal && (c == '\\' || (windows && (c == '`' || c == '^'))) && line[brk] == '\n') {
            if (c == '`') out[o++] = ' ';
            q.esc = 0;
            i = brk;
            continue;
        }
        if (step == 2) continue;
        if (c == '`' && !literal && !q.dq) {
            const char *close = strchr(line + i + 1, '`');
            if (tick == line + i) { out[o++] = last = ')'; tick = NULL; continue; }
            if (!tick && close && strcspn(line + i + 1, ";|&\n") < (size_t)(close - (line + i + 1))) {
                tick = close;
                out[o++] = '$';
                out[o++] = last = '(';
                continue;
            }
        }
        if (step == 1) {
            size_t tn = sens_ansi_c(line, n, &i, text, 0, n + 1);
            out[o++] = '\'';
            for (size_t k = 0; k < tn; k++) {
                if (text[k] == '\'') { memcpy(out + o, "'\\'", 3); o += 3; }
                out[o++] = text[k];
            }
            out[o++] = last = '\'';
            continue;
        }
        if (c == '\n' && !literal) {
            size_t next = i + strspn(line + i, " \t\r\n");
            if (line[next] == ')' || line[next] == '}') c = strchr(";&|({\n", last) ? ' ' : ';';
        }
        if (!strchr(" \t\r", c)) last = c;
        out[o++] = c;
    }
    out[o] = '\0';
    free(text);
    if (strcmp(out, line) != 0) return out;
    free(out);
    return NULL;
}

/* The length of the first line, up to a line break outside quotes and
 * brackets; 0 when there is none. */
size_t shell_first_line(const char *line)
{
    const char *p = line, *end = line + strlen(line);
    QuoteScan qs;
    int open = 0;
    if (!strchr(line, '\n')) return 0;
    quote_scan_init(&qs, QMODE_POSIX);
    while (p < end) {
        const char *here = p;
        if (!quote_step(&qs, &p, end)) continue;
        if (*here == '(' || *here == '{') open++;
        else if ((*here == ')' || *here == '}') && open > 0) open--;
        else if (*here == '\n' && !open && here > line + strspn(line, " \t\r\n")) return (size_t)(here - line);
    }
    return 0;
}

/* ----- Brace expansion: the shell turns "{a,b}" into several words ----- */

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
int sens_brace_expand(const char *w, size_t n, char (*out)[SENS_ALT_LEN], int cap,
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

/* The word with the shell's and cmd's escapes and expansions taken out: ^
 * and ` characters, "" pairs, %NAME% groups, and the variables $NAME,
 * ${...}, $env:NAME and the special parameters $* $@ $1..$9 $! $# $? $$ $-
 * (read as empty). A UNC path written as "\\^\\evil", "\\%X%\\evil" or
 * "$Q\\evil" is one again, and so is "/etc/shadow$*". */
size_t sens_word_unescaped(const char *t, size_t n, char *out, size_t cap)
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

int sens_has_extglob(const char *s, size_t n)
{
    for (size_t i = 0; i + 1 < n; i++)
        if (s[i + 1] == '(' && s[i] && strchr("?*+@!", s[i])) return 1;
    return 0;
}

size_t sens_extglob_reading(char *s, size_t n)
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
