/* src/core/cmd_classify_args.c -- Checks on the arguments of a Linux command:
 * the flag allow-list scan, sed scripts, curl and find options, the options of
 * the wrappers (env, nice, timeout, ...), and the words that set a variable
 * (assignments, "${NAME:=x}", printf -v). classify_linux_segment() calls
 * them. */
#include "cmd_classify_internal.h"
#include <string.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>

/* ----- Flag-and-argument hardening helpers -----
 * A command that is only READ because it matched an allow-list entry (the
 * subcommand tables above, or linux_read_cmds below) must not stay READ
 * when a flag or argument on the same line writes a file, sends data,
 * changes state or runs another program. These helpers classify individual
 * flags/tokens for that purpose; classify_linux_segment() calls them before
 * any rule that would otherwise return READ for the command in question. */

/* ----- Flag allow-lists -----
 * A command that is READ only because it is allow-listed stays READ only
 * while every flag on the line is one known not to write, upload, delete or
 * run another program. Each such command lists those flags in a FlagSpec;
 * any other flag -- including an abbreviated long option, which getopt_long
 * and git accept ("--o=F" for "--output=F") and an attached short value on
 * a letter that is not listed ("-PX", "-oF") -- makes the segment at least
 * SENSITIVE, or WRITE when it is (or abbreviates) one known to write. */

static int long_in_write_list(const char *name, size_t nlen, const char *const *list)
{
    if (!list || nlen < 3) return 0;          /* "--" plus at least one letter */
    for (int i = 0; list[i]; i++) {
        size_t l = strlen(list[i]);
        if (nlen <= l && memcmp(name, list[i], nlen) == 0) return 1;
    }
    return 0;
}

/* Classifies one argument word against fs. Returns 1 when the word is an
 * operand (not a flag) and 0 when it was a flag (its level folded into
 * *level). A separate value word is consumed from *scan. "--" sets
 * *operands_only. */
int flag_word(const FlagSpec *fs, const char *ts, size_t tl, const char **scan,
                     CmdSafetyLevel *level, int *operands_only)
{
    if (*operands_only) return 1;
    if (tok_has_active_expansion(ts, tl)) {
        if (*level < CMD_SENSITIVE) *level = CMD_SENSITIVE;
    }
    if (tok_is_obscured_flag(ts, tl)) {
        if (*level < CMD_SENSITIVE) *level = CMD_SENSITIVE;
        return 0;
    }
    if (tl < 2 || ts[0] != '-') return 1;     /* operand, or "-" (stdin) */
    if (tl == 2 && ts[1] == '-') { *operands_only = 1; return 0; }

    if (ts[1] == '-') {
        size_t nlen = 0;
        while (nlen < tl && ts[nlen] != '=') nlen++;
        int has_eq = nlen < tl;
        if (fs->longs) {
            for (int i = 0; fs->longs[i].name; i++) {
                const LongOpt *lo = &fs->longs[i];
                if (strlen(lo->name) != nlen || memcmp(ts, lo->name, nlen) != 0) continue;
                if (has_eq && lo->val == LV_NONE) break;          /* value on a no-value flag */
                if (!has_eq && lo->val == LV_REQ && !fs->long_no_separate) {
                    const char *v; size_t vl;
                    (void)next_token(scan, &v, &vl);
                }
                return 0;
            }
        }
        if (long_in_write_list(ts, nlen, fs->long_write)) {
            if (*level < CMD_WRITE) *level = CMD_WRITE;
        } else if (*level < CMD_SENSITIVE) {
            *level = CMD_SENSITIVE;
        }
        return 0;
    }

    for (size_t i = 1; i < tl; i++) {
        char c = ts[i];
        if (fs->short_write && strchr(fs->short_write, c)) {
            if (*level < CMD_WRITE) *level = CMD_WRITE;
            return 0;
        }
        if (fs->short_noval && strchr(fs->short_noval, c)) continue;
        if (fs->short_digits && c >= '0' && c <= '9') continue;
        if (fs->short_optval && strchr(fs->short_optval, c)) return 0;
        if (fs->short_val && strchr(fs->short_val, c)) {
            if (i + 1 == tl) {
                const char *v; size_t vl;
                (void)next_token(scan, &v, &vl);
            }
            return 0;
        }
        if (*level < CMD_SENSITIVE) *level = CMD_SENSITIVE;
        return 0;
    }
    return 0;
}

/* Every word from p to the end of the segment against fs. *operands gets
 * the number of operand words (may be NULL). */
CmdSafetyLevel flag_scan(const FlagSpec *fs, const char *p, int *operands)
{
    CmdSafetyLevel level = CMD_READ;
    int only = 0, n = 0;
    const char *ts;
    size_t tl;
    while (next_token(&p, &ts, &tl)) {
        if (flag_word(fs, ts, tl, &p, &level, &only)) n++;
    }
    if (operands) *operands = n;
    return level;
}

/* ----- sed: -i in any spelling, and a script that writes (w/W command,
 * s///w or s///e) or reads from a file (-f/--file). ----- */

int sed_is_safe_long_flag(const char *tok, size_t len)
{
    static const char *safe[] = {
        "--quiet", "--silent", "--expression", "--regexp-extended",
        "--separate", "--null-data", "--unbuffered", "--posix",
        "--debug", "--sandbox", NULL
    };
    for (int i = 0; safe[i]; i++) {
        size_t slen = strlen(safe[i]);
        if (len == slen && memcmp(tok, safe[i], slen) == 0) return 1;
    }
    return 0;
}

/* Skips a regex body up to (not past) its delimiter d. With brackets set,
 * a bracket expression "[...]" is skipped whole, so a delimiter inside it
 * ("[/]") does not end the regex -- what GNU sed does. Returns NULL when
 * the delimiter never comes. */
static const char *sed_skip_regex(const char *p, char d, int brackets)
{
    while (*p && *p != d) {
        if (*p == '\\' && p[1]) { p += 2; continue; }
        if (brackets && *p == '[') {
            const char *q = p + 1;
            if (*q == '^') q++;
            if (*q == ']') q++;              /* a leading ']' is literal */
            while (*q && *q != ']') {
                if (*q == '[' && (q[1] == ':' || q[1] == '.' || q[1] == '=')) {
                    char k = q[1];
                    q += 2;
                    while (*q && !(*q == k && q[1] == ']')) q++;
                    if (*q) q += 2;
                    continue;
                }
                q++;
            }
            if (!*q) return NULL;
            p = q + 1;
            continue;
        }
        p++;
    }
    return *p ? p : NULL;
}

/* One reading of the script: brackets says whether bracket expressions
 * hide the delimiter. Anything left unparsed -- an address, regex or s/y
 * command that never closes -- is SENSITIVE: a w, W or e may be in it. */
static CmdSafetyLevel sed_script_level_read(const char *s, int brackets)
{
    CmdSafetyLevel level = CMD_READ;
    const char *p = s;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == '\n' || *p == ';') p++;
        if (!*p) break;

        /* Address: line numbers, $, ranges, steps, negation, /re/ and
         * \cREc with optional I/M modifiers. */
        for (;;) {
            if (*p == '/' || (*p == '\\' && p[1])) {
                char d = '/';
                if (*p == '\\') { d = p[1]; p++; }
                p++;
                p = sed_skip_regex(p, d, brackets);
                if (!p) return CMD_SENSITIVE;
                p++;
                while (*p == 'I' || *p == 'M') p++;
                continue;
            }
            if ((*p >= '0' && *p <= '9') || *p == '$' || *p == ',' ||
                *p == '~' || *p == '!' || *p == '+' || *p == ' ' || *p == '\t') {
                p++;
                continue;
            }
            break;
        }
        if (!*p) break;

        char c = *p++;
        if (c == 'w' || c == 'W') return CMD_WRITE;
        if (c == '{' || c == '}') continue;
        if (c == '#') {
            while (*p && *p != '\n') p++;
            continue;
        }
        if (c == 'e') {
            if (level < CMD_SENSITIVE) level = CMD_SENSITIVE;
        } else if (c == 's' || c == 'y') {
            char d = *p;
            if (!d || d == '\n' || d == '\\') return CMD_SENSITIVE;
            p++;
            /* The pattern (brackets apply only to an s regex), then the
             * replacement or y target, which has no bracket syntax. */
            p = sed_skip_regex(p, d, brackets && c == 's');
            if (!p) return CMD_SENSITIVE;
            p = sed_skip_regex(p + 1, d, 0);
            if (!p) return CMD_SENSITIVE;
            p++;
            if (c == 's') {
                while (*p && *p != ';' && *p != '\n' && *p != '}' &&
                       *p != ' ' && *p != '\t') {
                    if (*p == 'w') return CMD_WRITE;
                    if (*p == 'e' && level < CMD_SENSITIVE) level = CMD_SENSITIVE;
                    p++;
                }
            }
            continue;
        }
        while (*p && *p != ';' && *p != '\n') p++;
    }
    return level;
}

/* Level of one sed script (already unquoted): WRITE for a w/W command or
 * an s///w flag, at least SENSITIVE for an e command or an s///e flag. Every
 * command's address is skipped first, so "1w F", "/x/w F" and "$W F" are
 * seen. Parsing errs towards finding a command: anything that is not an s
 * or y command runs to the next ';' or newline, so a w/e hidden after a
 * ';' in text a real sed would treat as an argument still counts.
 *
 * Bracket expressions are read both ways -- as GNU sed does (a delimiter
 * inside "[...]" is literal) and as a plain character scan -- and the
 * worse reading wins, so neither parse can hide a w/W/e from the other. */
CmdSafetyLevel sed_script_level(const char *s)
{
    CmdSafetyLevel a = sed_script_level_read(s, 1);
    CmdSafetyLevel b = sed_script_level_read(s, 0);
    return a > b ? a : b;
}

/* ----- curl: flags that write, send data, or run/leak something, against
 * an explicit known-safe allow-list. ----- */

int curl_value_is_devnull_or_dash(const char *v, size_t vlen)
{
    return v != NULL && (tok_eq(v, vlen, "-") || tok_eq(v, vlen, "/dev/null"));
}

int curl_method_is_safe(const char *v, size_t vlen)
{
    return v != NULL && (tok_eq_ci(v, vlen, "GET") || tok_eq_ci(v, vlen, "HEAD"));
}

/* 1 when a -H value is a header whose purpose is a login credential. */
int curl_header_is_login(const char *v)
{
    static const char *const names[] = {
        "Authorization", "Proxy-Authorization", "X-Api-Key", "Api-Key", "ApiKey",
        "X-Goog-Api-Key", "X-Auth-Token", "X-Auth-Key", "X-Access-Token",
        "X-Vault-Token", "PRIVATE-TOKEN", "JOB-TOKEN", "DEPLOY-TOKEN", NULL
    };
    size_t n = strcspn(v, ":");
    if (v[n] != ':') return 0;
    for (int i = 0; names[i]; i++)
        if (tok_eq_ci(v, n, names[i])) return 1;
    return 0;
}

/* ----- find: the -exec/-execdir/-ok/-okdir sub-command, run through the
 * ordinary Linux classifier recursively. ----- */

static const char *find_takes_value_primaries[] = {
    "-name", "-iname", "-path", "-ipath", "-wholename", "-iwholename",
    "-regex", "-iregex", "-regextype", "-type", "-xtype", "-size", "-perm",
    "-user", "-group", "-uid", "-gid", "-links", "-inum", "-samefile",
    "-newer", "-anewer", "-cnewer", "-mtime", "-mmin", "-atime", "-amin",
    "-ctime", "-cmin", "-used", "-maxdepth", "-mindepth", "-fstype",
    "-lname", "-ilname", "-printf", "-D", NULL
};

static const char *find_novalue_primaries[] = {
    "-empty", "-nouser", "-nogroup", "-daystart", "-depth",
    "-mount", "-xdev", "-noleaf", "-follow", "-readable", "-writable",
    "-executable", "-print", "-print0", "-ls", "-prune", "-quit", "-true",
    "-false", "-not", "-and", "-or", "-a", "-o", "-H", "-L", "-P", NULL
};

int find_primary_is_allowed(const char *tok, size_t len, int *takes_value)
{
    *takes_value = 0;
    if (tok_prefix(tok, len, "-newer")) { *takes_value = 1; return 1; }
    if (tok_prefix(tok, len, "-O")) return 1; /* -O0.. -O3 */
    if (tok_in_list(tok, len, find_takes_value_primaries)) { *takes_value = 1; return 1; }
    if (tok_in_list(tok, len, find_novalue_primaries)) return 1;
    return 0;
}

/* 1 when this flag of sudo (or doas) keeps the next word as its value: "-u
 * root", "-nu root", "--user root"; not "-E", "-uroot", "--user=root" or "--",
 * which the next flag or the command follows directly. */
static int sudo_flag_takes_word(const char *fs, size_t fl, int doas)
{
    static const char *const longs[] = {
        "--user", "--group", "--host", "--prompt", "--chdir", "--close-from", "--chroot",
        "--role", "--type", "--other-user", "--command-timeout", "--auth-type", NULL
    };
    if (fl > 2 && fs[1] == '-') return tok_in_list(fs, fl, longs);
    for (size_t i = 1; i < fl; i++)
        if (strchr(doas ? "uCa" : "ughpCDRTUrt", fs[i])) return i + 1 == fl;
    return 0;
}

/* The start of the command after sudo, su or doas: p is just past that word. */
const char *sudo_skip_flags(const char *p, int doas)
{
    while (*p == ' ' || *p == '\t') p++;
    while (*p == '-') {
        const char *fs = p;
        while (*p && *p != ' ' && *p != '\t') p++;
        size_t fl = (size_t)(p - fs);
        int takes = sudo_flag_takes_word(fs, fl, doas);
        while (*p == ' ' || *p == '\t') p++;
        if (takes) {
            /* a quoted value may hold blanks: -p 'Password: ' */
            const char *q = (*p == '\'' || *p == '"') ? strchr(p + 1, *p) : NULL;
            if (q) p = q;
            while (*p && *p != ' ' && *p != '\t') p++;
            while (*p == ' ' || *p == '\t') p++;
        }
        if (fl == 2 && fs[1] == '-') break;       /* "--" ends sudo's flags */
    }
    return p;
}

/* ----- Wrappers: env/nice/nohup/timeout/command/exec (and cheaply
 * time/stdbuf/ionice/setsid) peel their own options/arguments and hand the
 * rest to classify_linux_segment() recursively. ----- */

int is_wrapper_cmd(const char *tok, size_t len)
{
    /* "exec" is deliberately not a wrapper here: it replaces the current
     * shell process rather than running the command alongside it, so
     * "exec CMD" is at least SENSITIVE, not whatever CMD alone would be
     * (scan_pipe_target() looks through it all the same). */
    static const char *wrappers[] = {
        "env", "nice", "nohup", "timeout", "command",
        "time", "stdbuf", "ionice", "setsid", NULL
    };
    return tok_in_list(tok, len, wrappers);
}

/* env's -S, alone, behind the options without a value ("-vS") or by its long
 * name: where its value starts in the word, or the word's end when the value is
 * the next word. NULL for any other word. */
const char *env_split_value(const char *ts, size_t tl)
{
    const char *eq;
    size_t n = 1;
    if (tl < 2 || ts[0] != '-') return NULL;
    if (ts[1] == '-') {
        eq = memchr(ts, '=', tl);
        n = eq ? (size_t)(eq - ts) : tl;
        if (n < 4 || n > 14 || memcmp(ts, "--split-string", n) != 0) return NULL;
        return eq ? eq + 1 : ts + tl;
    }
    while (n < tl && strchr("iv0", ts[n])) n++;
    return n < tl && ts[n] == 'S' ? ts + n + 1 : NULL;
}

/* Variables an "env NAME=value cmd" may set while the wrapped command keeps
 * its own level. Anything else (LD_PRELOAD, PAGER, LESSOPEN, GIT_*, HOME,
 * PATH, ...) can make a read command load or run another program. */
int env_var_is_benign(const char *name, size_t len)
{
    static const char *vars[] = {
        "LANG", "LANGUAGE", "TZ", "TERM", "COLUMNS", "LINES", "NO_COLOR",
        "CLICOLOR", "CLICOLOR_FORCE", "POSIXLY_CORRECT", "GREP_COLOR",
        "GREP_COLORS", "LS_COLORS", "TIME_STYLE", "QUOTING_STYLE", NULL
    };
    if (tok_in_list(name, len, vars)) return 1;
    if (len > 3 && memcmp(name, "LC_", 3) == 0) return 1;
    return 0;
}

/* The end of a "[...]" subscript that starts at ts[k] (the index after its
 * ']'), or k when there is none. */
static size_t assign_skip_subscript(const char *ts, size_t tl, size_t k)
{
    if (k >= tl || ts[k] != '[') return k;
    size_t d = 0;
    for (size_t j = k; j < tl; j++) {
        if (ts[j] == '[') d++;
        else if (ts[j] == ']' && --d == 0) return j + 1;
    }
    return k;
}

/* The one assignment recogniser: the length of NAME when the word is
 * "NAME=...", "NAME+=...", "NAME[i]=..." or "NAME[i]+=...", else 0. */
size_t assign_name_len(const char *ts, size_t tl)
{
    size_t k = 0;
    if (tl > 0 && (isalpha((unsigned char)ts[0]) || ts[0] == '_')) {
        while (k < tl && (isalnum((unsigned char)ts[k]) || ts[k] == '_')) k++;
        size_t e = assign_skip_subscript(ts, tl, k);
        if (e < tl && ts[e] == '=') return k;
        if (e + 1 < tl && ts[e] == '+' && ts[e + 1] == '=') return k;
    }
    return 0;
}

/* 1 when the arithmetic text ts[a..b) assigns: an '=' that is not part of
 * "==", "!=", "<=" or ">=" (it is of "+=", "<<=" and the other compound
 * operators), or "++" / "--". Errs towards an assignment. */
static int arith_assigns(const char *ts, size_t a, size_t b)
{
    for (size_t q = a; q < b; q++) {
        if ((ts[q] == '+' || ts[q] == '-') && q + 1 < b && ts[q + 1] == ts[q]) return 1;
        if (ts[q] != '=') continue;
        if (q + 1 < b && ts[q + 1] == '=') { q++; continue; }      /* "==" */
        if (q > a && (ts[q - 1] == '<' || ts[q - 1] == '>')) {
            if (q > a + 1 && ts[q - 2] == ts[q - 1]) return 1;      /* "<<=", ">>=" */
            continue;                                                /* "<=", ">=" */
        }
        if (q > a && ts[q - 1] == '!') continue;                    /* "!=" */
        return 1;
    }
    return 0;
}

/* The end of the "${...}" whose body starts at ts[k]: the index of its
 * closing '}' (nested braces counted), or tl when it never closes. */
static size_t assign_brace_end(const char *ts, size_t tl, size_t k)
{
    size_t d = 1;
    for (size_t j = k; j < tl; j++) {
        if (ts[j] == '\\') { j++; continue; }
        if (ts[j] == '{') d++;
        else if (ts[j] == '}' && --d == 0) return j;
    }
    return tl;
}

/* The end of the "$[...]" whose body starts at ts[k]: the index of its
 * closing ']' (nested brackets counted), or tl when it never closes. */
static size_t assign_bracket_end(const char *ts, size_t tl, size_t k)
{
    size_t d = 1;
    for (size_t j = k; j < tl; j++) {
        if (ts[j] == '[') d++;
        else if (ts[j] == ']' && --d == 0) return j;
    }
    return tl;
}

#define ASSIGN_ARITH_NAME "a variable inside an arithmetic expansion"
#define ASSIGN_INDIRECT_NAME "a variable named through ${!name}"

/* The expansion that opens at ts[i] ("${" or "$["), read as
 * assign_in_word() describes; NULL when it assigns nothing. */
static const char *assign_at(const char *ts, size_t tl, size_t i, size_t *nl)
{
    if (i + 3 >= tl) return NULL;
    if (ts[i] == '$' && ts[i + 1] == '[') {
        /* "$[NAME=1]", "$[NAME++]": the old arithmetic form */
        if (arith_assigns(ts, i + 2, assign_bracket_end(ts, tl, i + 2))) {
            *nl = sizeof ASSIGN_ARITH_NAME - 1;
            return ASSIGN_ARITH_NAME;
        }
        return NULL;
    }
    if (ts[i] != '$' || ts[i + 1] != '{') return NULL;
    size_t j = i + 2;
    int ind = 0;
    /* "${!NAME...}" indirection, "${#NAME[...]}" a length */
    if (ts[j] == '!' || ts[j] == '#') {
        ind = ts[j] == '!';
        j++;
    }
    size_t e = j;
    if (e < tl && (isalpha((unsigned char)ts[e]) || ts[e] == '_')) {
        while (e < tl && (isalnum((unsigned char)ts[e]) || ts[e] == '_')) e++;
    } else if (e < tl && isdigit((unsigned char)ts[e])) {
        while (e < tl && isdigit((unsigned char)ts[e])) e++;
    } else if (e < tl && ts[e] && strchr("@*#?$!-", ts[e])) {
        e++;
    } else if (j > i + 2) {
        e = j;   /* "${#}", "${!}": the prefix was the parameter */
    } else {
        return NULL;
    }
    int named = isalpha((unsigned char)ts[j]) || ts[j] == '_';
    size_t o = assign_skip_subscript(ts, tl, e);
    if (o < tl && ts[o] == '[') o = tl;    /* a subscript that never closes */
    if (o > e && arith_assigns(ts, e + 1, o)) {
        *nl = sizeof ASSIGN_ARITH_NAME - 1;
        return ASSIGN_ARITH_NAME;
    }
    if ((o + 1 < tl && ts[o] == ':' && ts[o + 1] == '=') || (o < tl && ts[o] == '=')) {
        if (ind) {
            *nl = sizeof ASSIGN_INDIRECT_NAME - 1;
            return ASSIGN_INDIRECT_NAME;
        }
        if (named && !env_var_is_benign(ts + j, e - j)) { *nl = e - j; return ts + j; }
        return NULL;
    }
    if (o + 1 < tl && ts[o] == ':' && !strchr("-+?=", ts[o + 1])) {
        /* an offset and length: arithmetic up to the closing brace */
        if (arith_assigns(ts, o + 1, assign_brace_end(ts, tl, o + 1))) {
            *nl = sizeof ASSIGN_ARITH_NAME - 1;
            return ASSIGN_ARITH_NAME;
        }
    }
    return NULL;
}

/* The first non-benign variable a word assigns: with `plain`, "NAME=" or
 * "NAME+=" (only the command word is read that way); always an embedded
 * "${NAME:=x}" or "${NAME=x}", a subscript allowed ("${NAME[0]:=x}"), and
 * through indirection ("${!NAME:=x}": the variable NAME names). Arithmetic
 * assigns too: an '=', compound '=' or "++" / "--" in a subscript
 * ("${a[N=5]}", "${#a[N++]}"), in an offset or length ("${x:N=1}",
 * "${x:0:N=2}", "${@:N=1}") or in the old "$[...]" form ("$[N++]").
 * Sets *nl; NULL when none. */
const char *assign_in_word(const char *ts, size_t tl, size_t *nl, int plain)
{
    size_t k = plain ? assign_name_len(ts, tl) : 0;
    if (k && !env_var_is_benign(ts, k)) { *nl = k; return ts; }
    for (size_t i = 0; i + 3 < tl; i++) {
        const char *r = assign_at(ts, tl, i, nl);
        if (r) return r;
    }
    return NULL;
}

/* The first variable the segment text t0[0..n) sets inside a "${...}" or
 * "$[...]", read over the raw text rather than word by word: a blank or '<'
 * inside the expansion ("$[ N=5 ]", "${a[N<<=1]}") splits the tokenizer's
 * words but not the shell's. Every "${" and "$[" counts, quoted, escaped or
 * after a '#' alike, as the word scan always had it: eval, trap, "[[ -v",
 * let, read, mapfile -C, compgen -W and a sourced substitution read quoted
 * text again ("eval 'echo ${N:=7}'"), and a quote scan misreads "$$'" (the
 * PID, then a plain quote) or a quote opened in a comment. The text is read
 * twice: as it stands, and with every line continuation taken out (a
 * backslash-newline whose backslash is not itself escaped, inside quotes
 * too, since text read again loses them there: "$\<newline>{a[N=1]}").
 * The name (or a phrase for one the rules cannot name) is copied to
 * name[cap]; 1 when one is found. Allocation failure counts as found. */
#define ASSIGN_UNREAD_NAME "a variable the rules could not read"
int assign_in_text(const char *t0, size_t n, char *name, size_t cap)
{
    size_t nl = 0;
    const char *nm = assign_in_word(t0, n, &nl, 0);
    if (nm) {
        snprintf(name, cap, "%.*s", (int)nl, nm);
        return 1;
    }
    if (!memchr(t0, '\n', n)) return 0;
    char *t = (char *)malloc(n + 1);
    if (!t) {
        snprintf(name, cap, "%s", ASSIGN_UNREAD_NAME);
        return 1;
    }
    size_t m = 0;
    for (size_t i = 0; i < n; i++) {
        if (t0[i] == '\\' && i + 1 < n) {
            if (t0[i + 1] == '\n') { i++; continue; }
            t[m++] = t0[i++];
        }
        t[m++] = t0[i];
    }
    int found = 0;
    nm = assign_in_word(t, m, &nl, 0);
    if (nm) {
        snprintf(name, cap, "%.*s", (int)nl, nm);
        found = 1;
    }
    free(t);
    return found;
}

/* printf's options, read from the raw word ts[0..tl): 1 when an expansion
 * or a brace list could make it "-v" or another option (it opens with '$',
 * a backtick or a brace list, empty quotes skipped, or it opens with '-' and
 * holds one anywhere), or, with `name` (the word after "-v"), when it holds
 * one anywhere. bash drops an empty unquoted expansion ("$Q", "$*", "$@"),
 * so the word after it can still be read as an option. */
int printf_word_opaque(const char *ts, size_t tl, int name)
{
    size_t i = 0;
    int expands = memchr(ts, '$', tl) || memchr(ts, '`', tl);
    /* a brace list or sequence the shell expands ("{-v,NAME}") */
    int brace = memchr(ts, '{', tl) && sens_has_brace_list(ts, tl);
    if (name) return expands || brace;
    while (i + 1 < tl && (ts[i] == '\'' || ts[i] == '"') && ts[i + 1] == ts[i]) i += 2;
    if (i >= tl) return 0;
    if (ts[i] == '$' || ts[i] == '`') return 1;
    if (ts[i] == '"' && i + 1 < tl && (ts[i + 1] == '$' || ts[i + 1] == '`')) return 1;
    if (ts[i] == '{' && brace) return 1;
    if (ts[i] == '-' || (ts[i] == '\\' && i + 1 < tl && ts[i + 1] == '-') ||
        ((ts[i] == '\'' || ts[i] == '"') && i + 1 < tl && ts[i + 1] == '-'))
        return expands || brace;
    return 0;
}

/* 1 when printf's word ts[0..tl), read where an option may stand, provably
 * expands to one word that is neither "-v" nor "-v" plus a name: printf then
 * reads it as the format, and no option follows. bash takes "-vNAME" only
 * when NAME is an identifier, or one with a subscript ending in ']' ("a\n"
 * is refused: not a valid identifier). So the word is the format when
 *  - it is one word: no unquoted expansion, glob or brace, no "$@" or "[@]"
 *    (they split even inside double quotes), no $"..." (a translation can be
 *    anything), no backtick; and
 *  - its value opens with a known character that is not '-', or the literal
 *    tail after its last expansion holds a character no name has (other
 *    than a leading '-', which "$x-v" makes "-v") and does not end in ']'.
 * Inside "$(...)" and "${...}" only a plain set of characters is accepted
 * (single-quoted text in "$(...)"), so where each ends is never misread;
 * anything else answers 0 and the word stays opaque. ANSI-C text ($'...')
 * counts as literal only without a backslash. Linear in tl. */
int printf_word_is_format(const char *ts, size_t tl)
{
    int first = 0;          /* 0 unknown yet, 1 a literal not '-', -1 otherwise */
    size_t suf = 0;         /* literal characters since the last expansion */
    int suf_bad = 0, exp = 0, dq = 0;
    char last = 0;
#define PWF_EXP() do { exp = 1; if (!first) first = -1; suf = 0; suf_bad = 0; last = 0; } while (0)
#define PWF_LIT(ch) do { char c_ = (ch); if (!first) first = c_ == '-' ? -1 : 1; \
                         if (!(isalnum((unsigned char)c_) || c_ == '_') && (suf > 0 || c_ != '-')) suf_bad = 1; \
                         suf++; last = c_; } while (0)
    for (size_t i = 0; i < tl; i++) {
        char c = ts[i];
        if (!dq) {
            if (c == '\'') {
                size_t j = i + 1;
                while (j < tl && ts[j] != '\'') j++;
                if (j >= tl) return 0;
                for (size_t k = i + 1; k < j; k++) PWF_LIT(ts[k]);
                i = j;
            } else if (c == '"') {
                dq = 1;
            } else if (c == '$' && i + 1 < tl && ts[i + 1] == '\'') {
                /* ANSI-C text: the escapes that make one known character
                 * are read; any other (\x, octal, \c, \u: '-' or a NUL,
                 * which cuts the rest of the string) makes the rest of the
                 * string unknown, as an expansion would */
                static const char from[] = "tnrabfveE\\'\"?";
                static const char to[] = "\t\n\r\a\b\f\v\033\033\\'\"?";
                size_t j = i + 2;
                int unknown = 0;
                for (; j < tl && ts[j] != '\''; j++) {
                    if (ts[j] != '\\') { if (!unknown) PWF_LIT(ts[j]); continue; }
                    if (++j >= tl) return 0;
                    const char *f = ts[j] ? strchr(from, ts[j]) : NULL;
                    if (unknown) continue;
                    if (f) PWF_LIT(to[f - from]);
                    else { unknown = 1; PWF_EXP(); }
                }
                if (j >= tl) return 0;
                i = j;
            } else if (c == '\\') {
                if (i + 1 >= tl) return 0;
                i++;
                if (ts[i] != '\n') PWF_LIT(ts[i]);
            } else if (c == '$' || c == '`' || c == '~' || strchr("*?[{", c)) {
                return 0;
            } else {
                PWF_LIT(c);
            }
            continue;
        }
        /* inside double quotes */
        if (c == '"') { dq = 0; continue; }
        if (c == '`') return 0;
        if (c == '\\') {
            if (i + 1 < tl && strchr("$`\"\\\n", ts[i + 1])) {
                i++;
                if (ts[i] != '\n') PWF_LIT(ts[i]);
            } else {
                PWF_LIT('\\');
            }
            continue;
        }
        if (c != '$' || i + 1 >= tl) { PWF_LIT(c); continue; }
        char d = ts[i + 1];
        if (d == '(') {
            /* "$(cmd args 'text')": plain words, single-quoted text */
            size_t j = i + 2;
            if (j < tl && ts[j] == '(') return 0;
            for (; j < tl && ts[j] != ')'; j++) {
                if (ts[j] == '\'') {
                    j++;
                    while (j < tl && ts[j] != '\'') j++;
                    if (j >= tl) return 0;
                    continue;
                }
                if (!(isalnum((unsigned char)ts[j]) || strchr(" -+%:/._,=", ts[j]))) return 0;
            }
            if (j >= tl) return 0;
            i = j;
            PWF_EXP();
        } else if (d == '{') {
            /* "${name}", "${x:-text}", "${#a[*]}", nested "${...}" and "$name".
             * Never "${!x...}" (indirection), zsh's "${=x}", "${~x}", "${^x}"
             * (they split or glob the value), nor any '=', "++" or "--": an
             * assignment, or arithmetic in a subscript or offset that may
             * assign (assign_in_word() names the ones it can read). */
            size_t j = i + 2;
            int depth = 1;
            if (j < tl && strchr("!=~^", ts[j]) && ts[j]) return 0;
            for (; j < tl; j++) {
                char e = ts[j];
                if (e == '}') { if (--depth == 0) break; continue; }
                if (e == '$' && j + 1 < tl && ts[j + 1] == '{') {
                    depth++;
                    j++;
                    if (j + 1 < tl && ts[j + 1] && strchr("!=~^", ts[j + 1])) return 0;
                    continue;
                }
                if (e == '@' || e == '=') return 0;
                if ((e == '+' || e == '-') && j + 1 < tl && ts[j + 1] == e) return 0;
                if (!(isalnum((unsigned char)e) || strchr("$_:-=+?#%/.,^~*![] ", e))) return 0;
            }
            if (j >= tl) return 0;
            i = j;
            PWF_EXP();
        } else if (d == '@' || d == '[') {
            /* "$@" splits; "$[...]" is arithmetic, which may assign */
            return 0;
        } else if (isalpha((unsigned char)d) || d == '_') {
            size_t j = i + 1;
            while (j + 1 < tl && (isalnum((unsigned char)ts[j + 1]) || ts[j + 1] == '_')) j++;
            i = j;
            PWF_EXP();
        } else if (isdigit((unsigned char)d) || strchr("*#?$!-", d)) {
            i++;
            PWF_EXP();
        } else {
            PWF_LIT('$');
        }
    }
#undef PWF_EXP
#undef PWF_LIT
    if (dq) return 0;
    if (first == 1) return 1;
    return exp && suf > 0 && suf_bad && last != ']';
}

/* 0 when printf's format word ts[0..tl) provably holds no "%n", which stores
 * the count of characters written into the variable its argument names
 * (bash: "printf '%n' NAME"); else 1. A "%n" counts with flags, a width, a
 * precision or a length between ("%5n", "%*n", "%ln"); "%%" is a literal
 * '%'. The word is read with its quoting; any part the shell makes (a
 * variable, a substitution, $"...", a glob, a brace list, an ANSI-C escape
 * that names a character by number or control) is not provably free of one.
 * printf's own escapes ("\045") never start a conversion. Linear in tl. */
int printf_format_may_set(const char *ts, size_t tl)
{
    int dq = 0;
    int pct = 0;   /* 0 text, 1 just after '%', 2 inside a conversion's flags */
    int brace = 0; /* an unquoted '{': a brace list may make another word */
#define PFN(ch) do { char c_ = (ch); \
                     if (pct && c_ == 'n') return 1; \
                     if (c_ == '%') pct = pct == 1 ? 0 : 1; \
                     else if (pct && c_ && strchr("-+ #0'123456789*.hlLqjzt", c_)) pct = 2; \
                     else pct = 0; } while (0)
    for (size_t i = 0; i < tl; i++) {
        char c = ts[i];
        if (dq) {
            if (c == '"') { dq = 0; continue; }
            if (c == '$' || c == '`') return 1;
            if (c == '\\' && i + 1 < tl && strchr("$`\"\\\n", ts[i + 1])) {
                i++;
                if (ts[i] != '\n') PFN(ts[i]);
                continue;
            }
            PFN(c);
            continue;
        }
        if (c == '\'') {
            size_t j = i + 1;
            while (j < tl && ts[j] != '\'') j++;
            if (j >= tl) return 1;
            for (size_t k = i + 1; k < j; k++) PFN(ts[k]);
            i = j;
        } else if (c == '"') {
            dq = 1;
        } else if (c == '$' && i + 1 < tl && ts[i + 1] == '\'') {
            static const char from[] = "tnrabfveE\\'\"?";
            static const char to[] = "\t\n\r\a\b\f\v\033\033\\'\"?";
            size_t j = i + 2;
            for (; j < tl && ts[j] != '\''; j++) {
                if (ts[j] != '\\') { PFN(ts[j]); continue; }
                if (++j >= tl) return 1;
                const char *f = ts[j] ? strchr(from, ts[j]) : NULL;
                if (!f) return 1;
                PFN(to[f - from]);
            }
            if (j >= tl) return 1;
            i = j;
        } else if (c == '\\') {
            if (i + 1 >= tl) return 1;
            i++;
            if (ts[i] != '\n') PFN(ts[i]);
        } else if (c == '$' || c == '`' || strchr("*?[", c)) {
            return 1;
        } else {
            if (c == '{') brace = 1;
            PFN(c);
        }
    }
#undef PFN
    return dq || (brace && sens_has_brace_list(ts, tl));
}

/* The word ts[0..tl) with every line continuation (a backslash before a
 * newline, outside single quotes) removed, in out (out_cap bytes); returns
 * its length. Without one, out is not written and tl is returned. A word
 * longer than out_cap - 1 returns (size_t)-1. */
size_t strip_line_continuations(const char *ts, size_t tl, char *out, size_t out_cap)
{
    int any = 0;
    for (size_t i = 0; i + 1 < tl && !any; i++)
        if (ts[i] == '\\' && ts[i + 1] == '\n') any = 1;
    if (!any) return tl;
    if (tl >= out_cap) return (size_t)-1;
    size_t o = 0;
    int sq = 0, dq = 0;
    for (size_t i = 0; i < tl; i++) {
        char c = ts[i];
        if (sq) {
            if (c == '\'') sq = 0;
        } else if (c == '\'' && !dq) {
            sq = 1;
        } else if (c == '"') {
            dq = !dq;
        } else if (c == '\\' && i + 1 < tl) {
            if (ts[i + 1] == '\n') { i++; continue; }
            out[o++] = c;
            c = ts[++i];
        }
        out[o++] = c;
    }
    out[o] = '\0';
    return o;
}

/* "-x" (value in the next word: *takes = 1) or "-xVALUE" (attached). */
static int short_opt(const char *ts, size_t tl, char c, int *takes)
{
    if (tl < 2 || ts[0] != '-' || ts[1] != c) return 0;
    *takes = (tl == 2);
    return 1;
}

/* "--name" (value in the next word when want_value: *takes = 1) or
 * "--name=VALUE". */
static int long_opt(const char *ts, size_t tl, const char *name, int want_value, int *takes)
{
    size_t n = strlen(name);
    if (tl == n && memcmp(ts, name, n) == 0) { *takes = want_value; return 1; }
    if (want_value && tl > n && memcmp(ts, name, n) == 0 && ts[n] == '=') {
        *takes = 0;
        return 1;
    }
    return 0;
}

/* One option word of a wrapper command (env, nice, nohup, timeout,
 * command, exec, time, stdbuf, ionice, setsid). Returns 1 when it is one of
 * the wrapper's own known options; *takes is set when its value is the next
 * word and *lvl raised for an option that writes. */
int wrapper_flag(const char *w, size_t wl, const char *ts, size_t tl,
                        int *takes, CmdSafetyLevel *lvl)
{
    *takes = 0;
    if (tok_eq(w, wl, "env")) {
        if (tok_eq(ts, tl, "-") || tok_eq(ts, tl, "-i") ||
            tok_eq(ts, tl, "--ignore-environment") || tok_eq(ts, tl, "-0") ||
            tok_eq(ts, tl, "--null") || tok_eq(ts, tl, "-v") || tok_eq(ts, tl, "--debug"))
            return 1;
        return short_opt(ts, tl, 'u', takes) || long_opt(ts, tl, "--unset", 1, takes) ||
               short_opt(ts, tl, 'C', takes) || long_opt(ts, tl, "--chdir", 1, takes) ||
               short_opt(ts, tl, 'S', takes) || long_opt(ts, tl, "--split-string", 1, takes);
    }
    if (tok_eq(w, wl, "nice")) {
        if (tl >= 2 && ts[0] == '-') {
            size_t k = 1;
            while (k < tl && isdigit((unsigned char)ts[k])) k++;
            if (k == tl) return 1;                       /* -10 */
        }
        return short_opt(ts, tl, 'n', takes) || long_opt(ts, tl, "--adjustment", 1, takes);
    }
    if (tok_eq(w, wl, "timeout")) {
        if (tok_eq(ts, tl, "--preserve-status") || tok_eq(ts, tl, "--foreground") ||
            tok_eq(ts, tl, "-v") || tok_eq(ts, tl, "--verbose") ||
            tok_eq(ts, tl, "-p") || tok_eq(ts, tl, "-f"))
            return 1;
        return short_opt(ts, tl, 's', takes) || long_opt(ts, tl, "--signal", 1, takes) ||
               short_opt(ts, tl, 'k', takes) || long_opt(ts, tl, "--kill-after", 1, takes);
    }
    if (tok_eq(w, wl, "command"))
        return tok_eq(ts, tl, "-p");
    if (tok_eq(w, wl, "exec")) {
        if (tok_eq(ts, tl, "-c") || tok_eq(ts, tl, "-l") || tok_eq(ts, tl, "-cl") ||
            tok_eq(ts, tl, "-lc"))
            return 1;
        if (tok_eq(ts, tl, "-a")) { *takes = 1; return 1; }
        return 0;
    }
    if (tok_eq(w, wl, "time")) {
        static const char *const time_write[] = { "--output", "--append", NULL };
        size_t nlen = 0;
        if (tok_eq(ts, tl, "-p") || tok_eq(ts, tl, "--portability") ||
            tok_eq(ts, tl, "-v") || tok_eq(ts, tl, "--verbose") ||
            tok_eq(ts, tl, "-q") || tok_eq(ts, tl, "--quiet"))
            return 1;
        if (short_opt(ts, tl, 'f', takes) || long_opt(ts, tl, "--format", 1, takes))
            return 1;
        if (short_opt(ts, tl, 'o', takes) || long_opt(ts, tl, "--output", 1, takes) ||
            tok_eq(ts, tl, "-a") || tok_eq(ts, tl, "--append")) {
            *lvl = CMD_WRITE;
            return 1;
        }
        while (nlen < tl && ts[nlen] != '=') nlen++;
        if (tl > 2 && ts[1] == '-' && long_in_write_list(ts, nlen, time_write)) {
            *lvl = CMD_WRITE;          /* an abbreviation of --output / --append */
            *takes = (nlen == tl);
            return 1;
        }
        return 0;
    }
    if (tok_eq(w, wl, "stdbuf"))
        return short_opt(ts, tl, 'i', takes) || short_opt(ts, tl, 'o', takes) ||
               short_opt(ts, tl, 'e', takes) || long_opt(ts, tl, "--input", 1, takes) ||
               long_opt(ts, tl, "--output", 1, takes) || long_opt(ts, tl, "--error", 1, takes);
    if (tok_eq(w, wl, "ionice")) {
        if (tok_eq(ts, tl, "-t") || tok_eq(ts, tl, "--ignore")) return 1;
        if (short_opt(ts, tl, 'c', takes) || long_opt(ts, tl, "--class", 1, takes) ||
            short_opt(ts, tl, 'n', takes) || long_opt(ts, tl, "--classdata", 1, takes))
            return 1;
        /* Changes the I/O priority of processes already running. */
        if (short_opt(ts, tl, 'p', takes) || long_opt(ts, tl, "--pid", 1, takes) ||
            short_opt(ts, tl, 'P', takes) || long_opt(ts, tl, "--pgid", 1, takes) ||
            short_opt(ts, tl, 'u', takes) || long_opt(ts, tl, "--uid", 1, takes)) {
            *lvl = CMD_WRITE;
            return 1;
        }
        return 0;
    }
    if (tok_eq(w, wl, "setsid"))
        return tok_eq(ts, tl, "-c") || tok_eq(ts, tl, "--ctty") || tok_eq(ts, tl, "-f") ||
               tok_eq(ts, tl, "--fork") || tok_eq(ts, tl, "-w") || tok_eq(ts, tl, "--wait");
    return 0;   /* nohup: no options of its own */
}
