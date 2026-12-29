/* src/core/cmd_classify_sens_dirs.c -- Secret files whose path is put together
 * on the command line: "cat /etc/$(echo shadow)", "cd /etc && cat shadow".
 * The path rules (cmd_classify_sens.c) read a segment as it is written, and
 * neither segment names /etc/shadow. */
#include "cmd_classify_internal.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#define TICK_OPEN '\001'     /* a backtick, by the end it stands for */
#define TICK_CLOSE '\002'
#define DIR_MAX 256

static int is_blank_ch(char c)
{
    return c == ' ' || c == '\t';
}

static int word_in(const char *w, size_t n, const char *const *list)
{
    for (int i = 0; list[i]; i++)
        if (sens_ci_eq(w, n, list[i])) return 1;
    return 0;
}

/* The next blank-separated word of [*p, end), NULL at the end. */
static const char *next_word(const char **p, const char *end, size_t *len)
{
    while (*p < end && is_blank_ch(**p)) (*p)++;
    const char *w = *p;
    while (*p < end && !is_blank_ch(**p)) (*p)++;
    *len = (size_t)(*p - w);
    return *len ? w : NULL;
}

/* Writes what "echo WORDS" or "printf FORMAT WORDS" in [p, end) prints to out,
 * which is no shorter than the text; (size_t)-1 when it is another command. */
static size_t echo_output(const char *p, const char *end, char *out)
{
    static const char *const echo[] = { "echo", "write-output", NULL }, *const printf_w[] = { "printf", NULL };
    size_t n, o = 0;
    while (end > p && (is_blank_ch(end[-1]) || end[-1] == ';')) end--;
    const char *w = next_word(&p, end, &n);
    if (!w) return (size_t)-1;
    int format = word_in(w, n, printf_w);
    if (!format && !word_in(w, n, echo)) return (size_t)-1;
    while ((w = next_word(&p, end, &n)) != NULL && w[0] == '-') {}
    if (!w) return 0;
    if (!format) {
        memmove(out, w, (size_t)(end - w));
        return (size_t)(end - w);
    }
    /* each conversion takes the next word: "printf /%s/%s etc shadow" */
    char text[DIR_MAX];
    if (n >= sizeof text) return (size_t)-1;
    memcpy(text, w, n);
    for (size_t i = 0; i < n; i++) {
        if (text[i] != '%') { out[o++] = text[i]; continue; }
        while (i + 1 < n && !isalpha((unsigned char)text[i + 1])) i++;
        i++;
        size_t al;
        const char *arg = next_word(&p, end, &al);
        if (!arg) continue;
        memmove(out + o, arg, al);
        o += al;
    }
    return o;
}

/* Puts the output of each "$(echo ...)", "`printf ...`" and "${ echo ...; }"
 * in s[0..*n) in its place, the innermost first. 1 when there was one. */
static int fold_echoes(char *s, size_t *n)
{
    int folded = 0;
    for (size_t i = *n; i-- > 0;) {
        size_t body;
        char close;
        if (s[i] == TICK_OPEN) { body = i + 1; close = TICK_CLOSE; }
        else if (s[i] != '$' || i + 1 >= *n) continue;
        else if (s[i + 1] == '(') { body = i + 2; close = ')'; }
        else if (s[i + 1] == '{' && i + 2 < *n && is_blank_ch(s[i + 2])) { body = i + 2; close = '}'; }
        else continue;
        const char *e = memchr(s + body, close, *n - body);
        if (!e || sens_spend((size_t)(e - (s + i)))) continue;
        size_t end = (size_t)(e - s);
        size_t got = echo_output(s + body, e, s + i);
        if (got == (size_t)-1) continue;
        if (sens_spend((*n - end) / 16 + 1)) return folded;
        memmove(s + i + got, s + end + 1, *n - end - 1);
        *n = i + got + (*n - end - 1);
        folded = 1;
    }
    return folded;
}

/* dir[0..*dl) after "cd w". 0 when it is not known. */
static size_t change_dir(char *dir, size_t dl, const char *w, size_t n)
{
    int from_root = w[0] == '/' || w[0] == '~' || w[0] == '$' || w[0] == '%' || (n > 1 && w[1] == ':');
    if (n == 1 && w[0] == '-') return 0;
    if (from_root) dl = 0;
    if (dl + n + 2 > DIR_MAX) return 0;
    if (!from_root) dir[dl++] = '/';
    memcpy(dir + dl, w, n);
    return dl + n;
}

/* The phrase of the first relative path that is secret in the directory the
 * line has changed to. */
static const char *relative_phrase(const char *s, size_t n, char *joined)
{
    static const char *const cds[] = { "cd", "chdir", "pushd", "set-location", "sl", "push-location", NULL };
    static const char *const before[] = { "{", "!", "then", "do", "else", "sudo", "builtin", "command", NULL };
    static const char *const dir_opts[] = { "-c", "-d", "--chdir", "--directory", NULL };
    char dir[DIR_MAX];
    size_t dl = 0;
    int start = 1, want = 0;
    for (size_t i = 0; i < n;) {
        char c = s[i];
        if (is_blank_ch(c)) { i++; continue; }
        if (strchr("\n\r;|&()<>", c)) {
            if (c != '<' && c != '>') { start = 1; want = 0; }
            i++;
            continue;
        }
        size_t st = i;
        while (i < n && !is_blank_ch(s[i]) && !strchr("\n\r;|&()<>", s[i])) i++;
        const char *w = s + st;
        size_t wl = i - st;
        if (start && word_in(w, wl, before)) continue;
        if (start) { want = word_in(w, wl, cds); start = 0; continue; }
        const char *eq = memchr(w, '=', wl);
        if (w[0] == '-') {
            if (word_in(w, wl, dir_opts)) want = 2;
            if (!eq) continue;
            if (word_in(w, (size_t)(eq - w), dir_opts)) {
                dl = change_dir(dir, dl, eq + 1, wl - (size_t)(eq + 1 - w));
                continue;
            }
        }
        /* "-C 3" is grep's: a directory is written with a '/' or a '~' */
        if (want == 1 || (want == 2 && (memchr(w, '/', wl) || w[0] == '~'))) {
            dl = change_dir(dir, dl, w, wl);
            want = 0;
            continue;
        }
        want = 0;
        if (eq) { wl -= (size_t)(eq + 1 - w); w = eq + 1; }
        if (!dl || !wl || strchr("/~$%-", w[0])) continue;
        if (sens_spend(dl + wl)) return NULL;       /* the caller marks the line */
        memcpy(joined, dir, dl);
        joined[dl] = '/';
        memcpy(joined + dl + 1, w, wl);
        const char *ph = sens_opaque_path_phrase(joined, dl + 1 + wl);
        if (ph) return ph;
    }
    return NULL;
}

/* Reads a whole command line once per top-level call, after the segments. */
__attribute__((noinline)) void sens_scan_assembled(const char *line, size_t n)
{
    static const char *const cds[] = { "cd", "chdir", "pushd", "location", "sl", "-c", "-d", NULL };
    if (sens_phrase[0]) return;
    int subst = memchr(line, '`', n) || strstr(line, "$(") || strstr(line, "${");
    int moves = 0;
    for (int i = 0; cds[i] && !moves; i++) moves = sens_has_ci(line, n, cds[i]);
    if (!subst && !moves) return;
    char *raw = (char *)malloc(3 * n + DIR_MAX + 4);
    if (!raw) { sens_note(SENS_CRED); return; }
    char *s = raw + n + 1, *joined = s + n + 1;
    const char *ph = NULL;
    memcpy(raw, line, n);
    int open = 0;
    for (size_t i = 0; i < n; i++)
        if (raw[i] == '`') { raw[i] = open ? TICK_CLOSE : TICK_OPEN; open = !open; }
    int windows = memchr(line, '\\', n) != NULL;
    for (int k = 0; k <= windows && !ph; k++) {
        size_t m = sens_normalise(raw, n, s, k, 0, SENS_ANSI);
        int folded = subst && fold_echoes(s, &m);
        for (size_t i = 0; i < m; i++)
            if (s[i] == TICK_OPEN || s[i] == TICK_CLOSE) s[i] = ' ';
        if (folded) ph = sens_scan_reading(s, m);
        if (!ph && moves) ph = relative_phrase(s, m, joined);
    }
    if (!ph && sens_work_out) ph = SENS_COMPLEX;
    if (ph) sens_note(ph);
    free(raw);
}
