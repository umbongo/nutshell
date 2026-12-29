/* src/core/cmd_classify_winquote.c -- The third reading of a line on an unknown
 * host: cmd.exe's. There only '"' quotes, up to the end of the line, and only
 * '^' escapes. An apostrophe is a letter, so "echo it's done & del x & echo
 * that's all" runs "del x", which a POSIX shell and PowerShell both read as
 * text between two quotes.
 *
 * What the other readings see as separate commands they have rated. This one
 * looks at the commands that only cmd.exe would start, and at what only it
 * would redirect. The text between a proper pair of quotes is a pattern, a
 * filter or a message far more often than an attack ("grep -E 'error|reboot
 * now|warn' f", "awk '$3 > 100'"), so there it counts only what looks like a
 * command or a file, and asks (SENSITIVE) at the most. An apostrophe inside a
 * word ("it's") is no quote in any shell's idiom: what follows is taken at its
 * word. Only the line itself is read like this, and one given to "cmd /c": a
 * text for bash or ssh does not reach cmd.exe. */
#include "cmd_classify_internal.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <ctype.h>

#define WQ_LINE 1024

static int wq_blank(char c) { return c == ' ' || c == '\t' || c == '\r'; }

/* How the other two readings, a POSIX shell's and PowerShell's, see the line. */
typedef struct {
    const char *line, *end;
    QuoteScan quotes[2];
    const char *next[2];    /* where each reads on */
    int active;             /* the character is one to either */
    int in_word[2];         /* the quote that is open is an apostrophe inside a word */
    int option, value;      /* the word is an option, or a "name=value" */
} WqOther;

static void wq_other_init(WqOther *o, const char *line, const char *end)
{
    memset(o, 0, sizeof *o);
    o->line = o->next[0] = o->next[1] = line;
    o->end = end;
    quote_scan_init(&o->quotes[0], QMODE_POSIX);
    quote_scan_init(&o->quotes[1], QMODE_PWSH);
}

/* Reads the character at p, the next one of the line. */
static void wq_other_step(WqOther *o, const char *p)
{
    int starts = p == o->line || wq_blank(p[-1]) || p[-1] == '\n';
    if (starts) { o->option = *p == '-'; o->value = 0; }
    if (*p == '=') o->value = 1;
    int in_word = *p == '\'' && !o->option && !o->value && !starts && p + 1 < o->end &&
                  isalpha((unsigned char)p[-1]) && isalpha((unsigned char)p[1]);
    o->active = 0;
    for (int m = 0; m < 2; m++) {
        if (o->next[m] > p) continue;
        int was = o->quotes[m].in_sq;
        o->active |= quote_step(&o->quotes[m], &o->next[m], o->end);
        if (!was) o->in_word[m] = in_word;
    }
}

/* 1 when an apostrophe inside a word opened the quotes that p stands in. */
static int wq_other_prose(const WqOther *o)
{
    return (o->quotes[0].in_sq && o->in_word[0]) || (o->quotes[1].in_sq && o->in_word[1]);
}

/* 1 when the choice of a pattern starts at text ("error|reboot now|warn"), not
 * a command with an option of cmd.exe's ("x|del /q y"). */
static int wq_is_choice(const char *text)
{
    for (const char *s = strstr(text, " /"); s; s = strstr(s + 1, " /"))
        if (isalpha((unsigned char)s[2]) && (s[3] == '\0' || s[3] == ':' || wq_blank(s[3]))) return 0;
    return 1;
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
    const char *last_quote = strrchr(line, '\'');
    CmdSafetyLevel worst = CMD_READ;
    WqOther other;
    int dq = 0;
    *mask = 0;
    if (cap > 0) why[0] = '\0';
    if (!strpbrk(line, "'^`\\") || !strpbrk(line, "&|>\n") || class_spend((size_t)(end - line))) return CMD_READ;
    char *text = (char *)malloc(WQ_LINE);
    if (!text) return CMD_SENSITIVE;
    wq_other_init(&other, line, end);
    for (; p < end; p++) {
        wq_other_step(&other, p);
        char c = *p;
        if (c == '"') { dq = !dq; continue; }
        if (c == '\n') dq = 0;
        if (dq) continue;
        if (c == '^') {                     /* the escaped character is passed over */
            if (p + 1 < end) wq_other_step(&other, ++p);
            continue;
        }
        if (other.active || !strchr("&|>\n", c)) continue;
        int prose = wq_other_prose(&other);
        int pair = !prose && other.quotes[0].in_sq && other.quotes[1].in_sq && p < last_quote;
        if (c == '>') {
            if (wq_nul(p, end) || !(prose || wq_like_a_file(p, end))) continue;
            CmdSafetyLevel level = pair ? CMD_SENSITIVE : CMD_WRITE;
            *mask |= CMD_MASK_OF(level);
            if (worst < level) {
                worst = level;
                snprintf(why, cap, "cmd.exe reads the apostrophes as text: it writes to a file");
            }
            continue;
        }
        if (p + 1 < end && (p[1] == '&' || p[1] == '|')) continue;       /* the second one counts */
        int amp = c == '&' && !(p > line && p[-1] == '&');
        (void)wq_copy(p + 1, end, text, WQ_LINE);
        if (!text[0] || (!prose && !wq_like_a_command(text, amp, 0))) continue;
        if (pair && c == '|' && !wq_blank(p[-1]) && !wq_blank(p[1]) && wq_is_choice(text)) continue;
        char inner[256] = "";
        unsigned saved = seg_inner_mask;
        LineNotes notes;
        if (pair) sens_line_notes(&notes);
        seg_inner_mask = 0;
        CmdSafetyLevel level = classify_cmd_line(text, inner, sizeof inner);
        unsigned ran = seg_inner_mask;
        seg_inner_mask = saved;
        int reads = 0;                      /* a secret, or a network share */
        if (pair) {
            reads = (sens_phrase[0] && !notes.phrase[0]) || (sens_net_any && !notes.net_any);
            if (reads && level < CMD_SENSITIVE) level = CMD_SENSITIVE;
            sens_line_notes_restore(&notes);
        }
        if (level == CMD_SENSITIVE && !prose && !reads && !wq_like_a_command(text, amp, 1)) continue;
        if (pair && level > CMD_SENSITIVE) level = CMD_SENSITIVE;
        *mask |= pair ? CMD_MASK_OF(level) : ran;
        if (level <= worst) continue;
        worst = level;
        snprintf(why, cap, "cmd.exe reads the apostrophes as text: %s", inner);
    }
    free(text);
    return worst;
}
