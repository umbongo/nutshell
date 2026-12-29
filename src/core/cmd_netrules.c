/* src/core/cmd_netrules.c -- the matcher for the network-device rule tables.
 * The pattern language and the rule that wins are described in the header. */
#include "cmd_netrules.h"
#include <stdint.h>
#include <string.h>

#define NO_WORD SIZE_MAX

/* ----- Words ----- */

static int nr_lower(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

static int nr_eq(const char *a, const char *b, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (nr_lower((unsigned char)a[i]) != nr_lower((unsigned char)b[i])) return 0;
    return 1;
}

static int nr_starts(const char *s, size_t len, const char *prefix, size_t plen)
{
    return len >= plen && nr_eq(s, prefix, plen);
}

/* A pattern word: `any*`, or a word whose capitals mark its shortest accepted
 * abbreviation (everything up to its last capital). */
static int word_matches(const char *pat, size_t plen, const NetWord *w)
{
    size_t min = plen;
    if (plen > 0 && pat[plen - 1] == '*')
        return nr_starts(w->s, w->len, pat, plen - 1);
    for (size_t i = plen; i > 0; i--) {
        if (pat[i - 1] >= 'A' && pat[i - 1] <= 'Z') { min = i; break; }
    }
    return w->len >= min && w->len <= plen && nr_eq(w->s, pat, w->len);
}

/* ----- Word classes ----- */

int netrules_is_fs_word(const char *s, size_t len)
{
    static const char *const fs[] = {
        "flash:", "bootflash:", "disk0:", "disk1:", "slot0:", "slot1:",
        "nvram:", "harddisk:", "usb0:", "usb1:", "system:", "cf:", "unix:",
        "sup-bootflash:", "volatile:", "logflash:",
        NULL
    };
    for (int i = 0; fs[i]; i++)
        if (nr_starts(s, len, fs[i], strlen(fs[i]))) return 1;
    return 0;
}

/* "tftp" alone, or "tftp:" and anything after it. */
static int is_url_word(const NetWord *w)
{
    static const char *const schemes[] = {
        "tftp", "ftp", "sftp", "scp", "rcp", "http", "https", NULL
    };
    for (int i = 0; schemes[i]; i++) {
        size_t n = strlen(schemes[i]);
        if (nr_starts(w->s, w->len, schemes[i], n) && (w->len == n || w->s[n] == ':'))
            return 1;
    }
    return 0;
}

/* Every name of the running or the startup configuration. */
static int is_config_word(const NetWord *w)
{
    static const char *const names[] = {
        "RUNning-config", "STArtup-config", "system:RUNning-config",
        "nvram:STArtup-config", "flash:config.text", NULL
    };
    for (int i = 0; names[i]; i++)
        if (word_matches(names[i], strlen(names[i]), w)) return 1;
    return 0;
}

/* A configuration by one of its names, on any file system ("disk0:/x.cfg",
 * "bootflash:startup-config"), or any ".cfg" file. */
static int is_cfg_file_word(const NetWord *w)
{
    NetWord leaf = *w;
    if (is_config_word(w)) return 1;
    if (w->len >= 4 && nr_eq(w->s + w->len - 4, ".cfg", 4)) return 1;
    for (size_t i = 0; i < w->len; i++) {
        if (w->s[i] == ':' || w->s[i] == '/') {
            leaf.s = w->s + i + 1;
            leaf.len = w->len - i - 1;
        }
    }
    return is_config_word(&leaf) || (leaf.len == 11 && nr_eq(leaf.s, "config.text", 11)) ||
           nr_starts(leaf.s, leaf.len, "private-config", 14);
}

static int is_elem(const char *e, size_t n, const char *lit)
{
    return n == strlen(lit) && memcmp(e, lit, n) == 0;
}

/* One word element without its '$': a word, a class or a {a|b} choice. */
static int elem_matches(const char *e, size_t n, const NetWord *w)
{
    if (n >= 2 && e[0] == '{') {
        const char *a = e + 1;
        const char *end = e + n - 1;
        while (a <= end) {
            const char *b = a;
            while (b < end && *b != '|') b++;
            if (elem_matches(a, (size_t)(b - a), w)) return 1;
            a = b + 1;
        }
        return 0;
    }
    if (is_elem(e, n, "@fs"))  return netrules_is_fs_word(w->s, w->len);
    if (is_elem(e, n, "@url")) return is_url_word(w);
    if (is_elem(e, n, "@cfg")) return is_cfg_file_word(w);
    return word_matches(e, n, w);
}

static int dest_matches(const char *e, size_t n, const NetWord *w)
{
    if (is_elem(e, n, "config")) return is_config_word(w);
    if (is_elem(e, n, "url"))    return is_url_word(w);
    return elem_matches(e, n, w);
}

/* The destination's index: the last word that is not a trailing option. The
 * first word is the verb and never an option. n > 0. */
static size_t dest_index(const NetWord *w, size_t n)
{
    for (;;) {
        if (n >= 3 && w[n - 2].len == 3 && nr_eq(w[n - 2].s, "vrf", 3)) n -= 2;
        else if (n >= 2 && w[n - 1].len > 0 && w[n - 1].s[0] == '/') n--;
        else return n - 1;
    }
}

/* ----- Patterns ----- */

typedef struct {
    size_t named;   /* word elements other than "*" */
    size_t elems;   /* word elements of any kind */
    size_t gap;     /* index of the first word matched after a "...", or NO_WORD */
    size_t rest;    /* index of the first word the final "..." took, or NO_WORD */
} NetMatch;

/* The element at *p; *p moves to the next one. Returns 0 at the end. */
static int next_elem(const char **p, const char **e, size_t *n)
{
    const char *s = *p;
    if (!*s) return 0;
    *e = s;
    while (*s && *s != ' ') s++;
    *n = (size_t)(s - *e);
    *p = *s ? s + 1 : s;
    return 1;
}

/* Matches as a file glob does: on a mismatch the latest "..." takes one more
 * word and the rest is tried again, so each "..." takes as few words as it
 * can and the time is bounded by words times elements. The destination a '$'
 * element needs is worked out once, for the same reason. */
static int pattern_match(const char *pattern, const NetWord *w, size_t n, NetMatch *m)
{
    const char *p = pattern;
    const char *after_first = NULL;   /* just past the first "..." */
    const char *after = NULL;         /* just past the latest one */
    size_t taken = 0;                 /* where the latest "..." stops */
    size_t dest = NO_WORD;
    size_t i = 0;
    const char *e;
    size_t len;

    m->named = m->elems = 0;
    m->gap = m->rest = NO_WORD;

    for (;;) {
        if (!next_elem(&p, &e, &len)) {
            if (i == n) break;
        } else if (is_elem(e, len, "...")) {
            if (!*p) { m->rest = i; break; }
            after = p;
            taken = i;
            if (!after_first) after_first = p;
            if (after == after_first) m->gap = taken;
            continue;
        } else if (i < n && e[0] == '$') {
            if (dest == NO_WORD) dest = dest_index(w, n);
            if (i == dest && dest_matches(e + 1, len - 1, &w[i])) {
                i = n;
                continue;
            }
        } else if (i < n && elem_matches(e, len, &w[i])) {
            i++;
            continue;
        }
        if (!after || taken >= n) return 0;
        i = ++taken;
        p = after;
        if (after == after_first) m->gap = taken;
    }

    p = pattern;
    while (next_elem(&p, &e, &len)) {
        if (is_elem(e, len, "...")) continue;
        m->elems++;
        if (!is_elem(e, len, "*")) m->named++;
    }
    return 1;
}

int netrules_match(const char *pattern, const NetWord *words, size_t n)
{
    NetMatch m;
    return pattern_match(pattern, words, n, &m);
}

/* ----- The rule that wins ----- */

static int rule_match(const NetRule *r, const NetWord *w, size_t n, NetMatch *m)
{
    if (!pattern_match(r->pattern, w, n, m)) return 0;
    /* An inner command needs a word, and a carrier in front of it. */
    if (r->flags & (NR_INNER | NR_INNER_FLOOR_W))
        return m->rest != NO_WORD && m->rest > 0 && m->rest < n;
    return 1;
}

static int more_specific(const NetRule *a, const NetMatch *ma,
                         const NetRule *b, const NetMatch *mb)
{
    if (ma->named != mb->named) return ma->named > mb->named;
    if (ma->elems != mb->elems) return ma->elems > mb->elems;
    return a->level > b->level;
}

static const NetRule *best_rule(const NetRule *rules, const NetWord *w, size_t n,
                                NetMatch *out)
{
    const NetRule *best = NULL;
    size_t first = NO_WORD;
    NetMatch m;

    for (const NetRule *r = rules; r->pattern; r++) {
        if ((r->flags & NR_FIRST) && rule_match(r, w, n, &m) && m.gap < first)
            first = m.gap;
    }
    for (const NetRule *r = rules; r->pattern; r++) {
        if (!rule_match(r, w, n, &m)) continue;
        if ((r->flags & NR_FIRST) && m.gap > first) continue;
        if (!best || more_specific(r, &m, best, out)) {
            best = r;
            *out = m;
        }
    }
    return best;
}

/* ----- Judging a line ----- */

typedef struct {
    CmdSafetyLevel level;
    const char *reason;    /* template, or NULL */
    const NetWord *w;      /* the words the template's {1} counts from */
    size_t n;
    size_t gap;
    const char *secret;   /* the reason of the first NR_SENSITIVE rule */
} Verdict;

static Verdict judge(const NetRuleset *rs, const NetWord *w, size_t n)
{
    Verdict v = { CMD_UNKNOWN, NULL, w, n, NO_WORD, NULL };
    Verdict floor = { CMD_READ, NULL, w, n, NO_WORD, NULL };
    int inner = 0;

    /* A loop, not a recursion, so a long "do do do ..." line cannot deepen
     * the stack. Each turn drops at least one word. */
    for (;;) {
        const NetRule *r = NULL;
        const NetRuleset *t = rs;
        NetMatch m = { 0, 0, NO_WORD, NO_WORD };
        for (;;) {
            r = best_rule(t->rules, w, n, &m);
            if (r || !t->parent) break;
            t = t->parent;
        }
        v.w = w;
        v.n = n;
        if (!r) {
            v.reason = t->unknown_reason;
            break;
        }
        if ((r->flags & NR_SENSITIVE) && !v.secret) v.secret = r->reason;
        if (!(r->flags & (NR_INNER | NR_INNER_FLOOR_W))) {
            v.level = (CmdSafetyLevel)r->level;
            v.reason = r->reason;
            v.gap = m.gap;
            break;
        }
        if ((r->flags & NR_INNER_FLOOR_W) && floor.level < CMD_WRITE) {
            floor.level = CMD_WRITE;
            floor.reason = r->reason;
            floor.w = w;
            floor.n = n;
            floor.gap = m.gap;
        }
        inner = 1;
        w += m.rest;
        n -= m.rest;
    }

    if (inner && rs->parent) {
        Verdict p = judge(rs->parent, w, n);
        if (!p.secret) p.secret = v.secret;
        if (v.level > p.level) v.secret = p.secret;
        else v = p;
    }
    if (floor.level > v.level) {
        floor.secret = v.secret;
        return floor;
    }
    return v;
}

static void put(char *buf, size_t cap, size_t *o, const char *s, size_t n)
{
    size_t room = cap - 1 - *o;
    if (n > room) n = room;
    memcpy(buf + *o, s, n);
    *o += n;
}

/* The reason template with its placeholders filled in, cut to the buffer. */
static void write_reason(const Verdict *v, char *buf, size_t cap)
{
    size_t o = 0;
    for (const char *t = v->reason; *t; t++) {
        if (t[0] == '{' && (t[1] == '+' || (t[1] >= '1' && t[1] <= '9')) && t[2] == '}') {
            size_t k = t[1] == '+' ? v->gap : (size_t)(t[1] - '1');
            if (k < v->n) put(buf, cap, &o, v->w[k].s, v->w[k].len);
            t += 2;
        } else {
            put(buf, cap, &o, t, 1);
        }
    }
    buf[o] = '\0';
}

CmdSafetyLevel netrules_classify(const NetRuleset *rs, const NetWord *words, size_t n,
                                 char *reason, size_t reason_size, const char **secret)
{
    if (secret) *secret = NULL;
    if (n == 0) return CMD_READ;
    Verdict v = judge(rs, words, n);
    if (secret) *secret = v.secret;
    if (v.reason && reason && reason_size > 0) write_reason(&v, reason, reason_size);
    return v.level;
}

/* ----- Checking a pattern ----- */

/* A plain word, "*", "word*" or a class: no nesting, '*' only at the end, no
 * capitals beside a '*' (a prefix has no abbreviation), and a letter or a
 * digit somewhere ("...." is a mistyped "..."). */
static int simple_ok(const char *e, size_t n)
{
    int caps = 0;
    int alnum = 0;
    if (n == 0) return 0;
    if (is_elem(e, n, "*")) return 1;
    if (e[0] == '@') return is_elem(e, n, "@fs") || is_elem(e, n, "@url") || is_elem(e, n, "@cfg");
    for (size_t i = 0; i < n; i++) {
        char c = e[i];
        if (c >= 'A' && c <= 'Z') caps = alnum = 1;
        else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) alnum = 1;
        else if (c == '*') { if (i + 1 != n || caps) return 0; }
        else if (c != '-' && c != '_' && c != ':' && c != '.' && c != '/' && c != '=') return 0;
    }
    return alnum;
}

static int word_elem_ok(const char *e, size_t n)
{
    if (n < 2 || e[0] != '{') return simple_ok(e, n);
    if (e[n - 1] != '}') return 0;
    const char *a = e + 1;
    const char *end = e + n - 1;
    while (a <= end) {
        const char *b = a;
        while (b < end && *b != '|') b++;
        if (!simple_ok(a, (size_t)(b - a))) return 0;
        a = b + 1;
    }
    return 1;
}

int netrules_pattern_ok(const char *pattern)
{
    const char *p = pattern;
    const char *e;
    size_t n;
    int gap = 0;
    if (!*pattern || pattern[strlen(pattern) - 1] == ' ') return 0;
    while (next_elem(&p, &e, &n)) {
        if (is_elem(e, n, "...")) {
            if (gap) return 0;
            gap = 1;
            continue;
        }
        gap = 0;
        if (n > 0 && e[0] == '$') {
            if (*p || !word_elem_ok(e + 1, n - 1)) return 0;
        } else if (!word_elem_ok(e, n)) {
            return 0;
        }
    }
    return 1;
}
