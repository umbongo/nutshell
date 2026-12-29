/* src/core/cmd_classify_winquote.c -- The third reading of a line on an unknown
 * host: cmd.exe's. There only '"' quotes, up to the end of the line, and only
 * '^' escapes. An apostrophe is a letter, so "echo it's done & del x & echo
 * that's all" runs "del x", which a POSIX shell and PowerShell both read as
 * text between two quotes.
 *
 * What the other readings see as separate commands they have rated. This one
 * looks at the commands that only cmd.exe would start, and at what only it
 * would redirect. The text between two proper quotes is a pattern, a filter or
 * a program far more often than an attack ("grep -E 'error|reboot|warn' f",
 * "awk '$3 > 100'"), so there it counts only what looks like a command or a
 * file. An apostrophe inside a word ("it's") is no quote in any shell's idiom:
 * a line with one is taken at its word. */
#include "cmd_classify_internal.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <ctype.h>

#define WQ_LINE 1024

static int wq_blank(char c) { return c == ' ' || c == '\t' || c == '\r'; }

/* 1 when the text has an apostrophe with a letter on both sides, outside an
 * option or a "name='value'". */
static int wq_has_apostrophe(const char *s, const char *end)
{
    int option = 0, value = 0;
    for (const char *p = s; p < end; p++) {
        if (wq_blank(*p) || *p == '\n') { option = value = 0; continue; }
        if (p == s || wq_blank(p[-1]) || p[-1] == '\n') option = *p == '-';
        if (*p == '=') value = 1;
        if (*p == '\'' && !option && !value && p > s && p + 1 < end &&
            isalpha((unsigned char)p[-1]) && isalpha((unsigned char)p[1])) return 1;
    }
    return 0;
}

/* The command that starts at p, as cmd.exe would run it, spelt so that the
 * other readings see the same: carets off, and the characters that quote or
 * expand elsewhere made letters. Returns the end of its text. */
static const char *wq_copy(const char *p, const char *end, char *out, size_t cap)
{
    size_t n = 0;
    int dq = 0;
    while (p < end && (wq_blank(*p) || strchr(",;=(@", *p))) p++;
    for (; p < end && *p != '\n'; p++) {
        char c = *p;
        if (c == '"') dq = !dq;
        else if (!dq && c == '^') {
            if (++p >= end) break;
            c = *p;
            if (strchr("&|<>\"", c)) c = '_';
        } else if (!dq && (c == '&' || c == '|')) break;
        if (strchr("'`$", c)) c = '_';
        else if (!dq && strchr(";()<>", c)) c = ' ';     /* a redirect is judged apart */
        if (n + 1 < cap) out[n++] = c;
    }
    while (n > 0 && wq_blank(out[n - 1])) n--;
    out[n] = '\0';
    return p;
}

/* 1 when the text of a proper pair of quotes looks like a command from here:
 * not the next choice of a pattern ("a|reboot|b"), nor the end of the text,
 * whose quote has become a letter. `amp`: a lone '&' before it; `unknown`: no
 * rule knows it. */
static int wq_like_a_command(const char *text, int amp, int unknown)
{
    static const char *const acts[] = {
        "del", "erase", "rd", "rmdir", "ren", "rename", "move", "copy", "xcopy", "robocopy", "format",
        "reg", "sc", "net", "netsh", "taskkill", "diskpart", "cipher", "icacls", "attrib", "takeown",
        "bcdedit", "vssadmin", "wmic", "schtasks", "start", "call", "cmd", "powershell", "pwsh", "msiexec",
        "mshta", "rundll32", "regsvr32", "certutil", "bitsadmin", "cscript", "wscript", NULL
    };
    size_t n = strcspn(text, " \t");
    int program = 0;
    if (n == 0 || !(isalnum((unsigned char)text[0]) || strchr("\"._\\/%", text[0]))) return 0;
    for (size_t i = 0; i < n; i++) {
        if (strchr("_=[]{}?*+", text[i]) && !strchr(text, '\\')) return 0;
        if (text[i] == '\\' || (text[i] == '.' && i + 3 < n + 1 && isalpha((unsigned char)text[i + 1]))) program = 1;
    }
    if (program || amp) return 1;
    return text[n] != '\0' && (!unknown || tok_in_list(text, n, acts));
}

/* 1 when ">" is followed by a name that can be a file's. */
static int wq_like_a_file(const char *p, const char *end)
{
    int named = 0;
    while (p < end && (*p == '>' || wq_blank(*p))) p++;
    const char *s = p;
    for (; p < end && !wq_blank(*p) && *p != '\n' && *p != '&' && *p != '|'; p++) {
        if (strchr("'<>()[]{}$,;*?=", *p)) return 0;
        if (strchr("\\/:", *p) || (*p == '.' && p + 1 < end && isalpha((unsigned char)p[1]))) named = 1;
    }
    return p > s && named;
}

static int wq_nul(const char *p, const char *end)
{
    while (p < end && (*p == '>' || wq_blank(*p))) p++;
    return (end - p >= 3 && tok_prefix_ci(p, 3, "nul") && (p + 3 == end || strchr(" \t\r\n&|)", p[3]))) ||
           (end - p >= 2 && *p == '&' && isdigit((unsigned char)p[1]));
}

CmdSafetyLevel classify_cmd_exe(const char *line, unsigned *mask, char *why, size_t cap)
{
    const char *end = line + strlen(line), *p = line;
    const char *ends[2];
    QuoteScan other[2];
    CmdSafetyLevel worst = CMD_READ;
    int active[2] = { 1, 1 }, dq = 0;
    *mask = 0;
    if (cap > 0) why[0] = '\0';
    if (!strpbrk(line, "'^`\\") || !strpbrk(line, "&|>\n") || class_spend((size_t)(end - line))) return CMD_READ;
    int prose = wq_has_apostrophe(line, end);
    char *text = (char *)malloc(WQ_LINE);
    if (!text) return CMD_SENSITIVE;
    quote_scan_init(&other[0], QMODE_POSIX);
    quote_scan_init(&other[1], QMODE_PWSH);
    ends[0] = ends[1] = line;
    for (; p < end; p++) {
        /* what the character at p is to the other two */
        for (int m = 0; m < 2; m++) {
            active[m] = 0;
            if (ends[m] > p) continue;
            active[m] = quote_step(&other[m], &ends[m], end);
        }
        char c = *p;
        if (c == '"') { dq = !dq; continue; }
        if (c == '\n') dq = 0;
        if (dq) continue;
        if (c == '^') {                     /* the escaped character is passed over */
            if (p + 1 < end) {
                p++;
                for (int m = 0; m < 2; m++)
                    if (ends[m] <= p) (void)quote_step(&other[m], &ends[m], end);
            }
            continue;
        }
        if (active[0] || active[1] || !strchr("&|>\n", c)) continue;
        if (c == '>') {
            if (wq_nul(p, end) || !(prose || wq_like_a_file(p, end))) continue;
            *mask |= CMD_MASK_OF(CMD_WRITE);
            if (worst < CMD_WRITE) {
                worst = CMD_WRITE;
                snprintf(why, cap, "cmd.exe reads the apostrophes as text: it writes to a file");
            }
            continue;
        }
        if (p + 1 < end && (p[1] == '&' || p[1] == '|')) continue;       /* the second one counts */
        int amp = c == '&' && !(p > line && p[-1] == '&');
        (void)wq_copy(p + 1, end, text, WQ_LINE);
        if (!text[0] || (!prose && !wq_like_a_command(text, amp, 0))) continue;
        char inner[256] = "";
        unsigned saved = seg_inner_mask;
        seg_inner_mask = 0;
        CmdSafetyLevel level = classify_cmd_line(text, inner, sizeof inner);
        unsigned ran = seg_inner_mask;
        seg_inner_mask = saved;
        if (level == CMD_SENSITIVE && !prose && !wq_like_a_command(text, amp, 1)) continue;
        *mask |= ran;
        if (level <= worst) continue;
        worst = level;
        snprintf(why, cap, "cmd.exe reads the apostrophes as text: %s", inner);
    }
    free(text);
    return worst;
}
