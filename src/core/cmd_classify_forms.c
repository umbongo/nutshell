/* src/core/cmd_classify_forms.c -- Forms of a reading command that write or
 * run something, beyond the flags in the tables: the script blocks PowerShell
 * runs for an argument, and sort's "/o" on Windows. classify_linux_segment()
 * takes the worse of its own level and the one found here. */
#include "cmd_classify_internal.h"
#include <stdio.h>
#include <string.h>
#include <ctype.h>

static CmdSafetyLevel form_says(CmdSafetyLevel level, const char *text, char *why, size_t cap)
{
    if (why && cap > 0) snprintf(why, cap, "%s", text);
    return level;
}

static int form_is(const char *w, size_t n, const char *const *list)
{
    for (int i = 0; list[i]; i++)
        if (tok_eq_ci(w, n, list[i])) return 1;
    return 0;
}

/* ----- Script blocks ----- */

/* 1 when the text of a "{...}" is data to every shell: "{a,b}" and "{1..3}"
 * (PowerShell cannot parse the first and runs nothing for the second), "{}",
 * "{0}", a Go template's "{{.Name}}" and a JSON path's "{.items[*].x}". */
static int block_is_inert(const char *s, size_t n)
{
    int comma = 0, range = 0, digits = 1;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (strchr(" \t\r\n;|&()<>$'\"`", c)) return 0;
        if (c == ',') comma = 1;
        if (c == '.' && i + 1 < n && s[i + 1] == '.') range = 1;
        if (!isdigit(c)) digits = 0;
    }
    return digits || comma || range || s[0] == '{' ||
           (n > 1 && s[0] == '.' && (isalpha((unsigned char)s[1]) || s[1] == '['));
}

/* 1 when an argument has a script block. A command that PowerShell does not
 * have itself gets the block as text, so there a single word in braces ("find
 * -name {x}") is no block; two words and more never are such text. */
static int has_script_block(const char *p, const char *end, int cmdlet)
{
    QuoteScan qs;
    const char *start = p;
    quote_scan_init(&qs, tok_mode);
    while (p < end) {
        const char *here = p;
        if (!quote_step(&qs, &p, end) || *here != '{') continue;
        char before = here > start ? here[-1] : ' ';
        if (before == '$') continue;                                 /* "${x}" */
        int depth = 1, blank = 0;
        const char *q = p;
        for (; q < end; q++) {
            if (*q == '{') depth++;
            if (*q == '}' && --depth == 0) break;
            if (*q == ' ' || *q == '\t' || *q == ';' || *q == '|') blank = 1;
        }
        size_t n = (size_t)(q - p);
        /* one word in "@{u}" and in curl's "%{http_code}" is no command either */
        if (!block_is_inert(p, n) && (blank || (cmdlet && before != '@' && before != '%'))) return 1;
        p = q < end ? q + 1 : end;
    }
    return 0;
}

/* ----- The forms ----- */

/* sort.exe writes its result to the file after "/o", "/ou" ... "/output". */
static int sort_writes(const char *p, const char *end)
{
    char w[64];
    const char *rs, *re;
    int trunc = 0;
    while (next_shell_word(&p, end, w, sizeof w, &trunc, &rs, &re)) {
        size_t n = 0;
        for (size_t i = 0; w[i]; i++)
            if (w[i] != '^' && w[i] != '"') w[n++] = w[i];
        w[n] = '\0';
        if (n < 2 || w[0] != '/') continue;
        size_t l = 1;
        while (isalpha((unsigned char)w[l])) l++;
        if ((!w[l] || w[l] == ':') && l > 1 && l <= 7 && ci_memcmp(w + 1, "output", l - 1) == 0) return 1;
    }
    return 0;
}

/* The least that the segment rates for what its arguments say. */
CmdSafetyLevel classify_forms(const char *seg, size_t seg_len, char *why, size_t cap)
{
    /* names PowerShell has for commands of its own */
    static const char *const cmdlets[] = {
        "cat", "compare", "curl", "diff", "dir", "echo", "h", "history", "kill", "ls", "man", "more",
        "mount", "ps", "pwd", "sleep", "sort", "tee", "type", "wget", "write", NULL
    };
    static const char *const sort[] = { "sort", NULL };
    const char *p = seg, *end = seg + seg_len;
    const char *ts;
    size_t tl;
    char name[COMMAND_NAME];
    if (!next_token_to(&p, end, &ts, &tl)) return CMD_READ;
    size_t n = command_word_name(ts, tl, tok_mode == QMODE_POSIX, name);
    if (!n) return CMD_READ;

    if (sens_caret_ruleset) {                      /* the host may run PowerShell or cmd */
        if (form_is(name, n, sort) && sort_writes(p, end))
            return form_says(CMD_WRITE, "sort /o: writes to a file", why, cap);
        if (has_script_block(p, end, form_is(name, n, cmdlets)))
            return form_says(CMD_SENSITIVE, "script block: runs a command the rules cannot see", why, cap);
    }
    return CMD_READ;
}
