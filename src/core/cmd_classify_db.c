/* src/core/cmd_classify_db.c -- The database CLIs (mysql, psql, sqlite3,
 * redis-cli, mongosh): what their options and the statement on the line do. */
#include "cmd_classify_internal.h"
#include <string.h>
#include <ctype.h>

/* ----- Database CLIs: an allow-list -----
 *
 * A database CLI is READ only when everything on its line is provably
 * harmless:
 *   (a) every option is on that CLI's allow-list (user, database, port,
 *       output format, quiet and the like: never a host, URL, socket, output
 *       or log file, init command, pager, pipe or script). Short options are
 *       read as clusters ("-sNe", "-Atc"); a long option is matched exactly or
 *       by a unique prefix ("--exec=" is "--execute=");
 *   (b) there is exactly one statement, and its raw span (what the shell
 *       passed, quotes included) holds no backslash, backtick or '|', and no
 *       expansion;
 *   (c) the statement is a plain SELECT/SHOW/DESCRIBE/EXPLAIN whose function
 *       calls are on a short list, or one of a few exact commands (psql
 *       "\d...", "\l", "\conninfo"; sqlite ".tables" and ".schema [name]"; a
 *       read-only redis verb with plain arguments; mongo
 *       db.<name>.find/findOne/count/countDocuments/stats(...)).
 * Anything else is not READ: SENSITIVE for a session that shows no statement
 * (a REPL, an expansion, another host); WRITE for a statement that is not
 * provably read-only, a script file, an output or log option, an option the
 * allow-list does not know, a stdin script or a pipe feeding the CLI;
 * CRITICAL for a feature that runs a program or destroys data. */

#define DB_WORD_MAX 1024

/* Set by classify_pass while it classifies a segment fed by a pipe (and
 * inherited by an inner pass: "echo x | sh -c 'mysql'"). */
_Thread_local int seg_piped_in = 0;

int is_db_cli(const char *tok, size_t len)
{
    return tok_eq_ci(tok, len, "mysql") || tok_eq_ci(tok, len, "mariadb")
        || tok_eq_ci(tok, len, "psql") || tok_eq_ci(tok, len, "mongo")
        || tok_eq_ci(tok, len, "mongosh") || tok_eq_ci(tok, len, "redis-cli")
        || tok_eq_ci(tok, len, "valkey-cli") || tok_eq_ci(tok, len, "sqlite3");
}

typedef enum { DBK_MYSQL, DBK_PSQL, DBK_SQLITE, DBK_REDIS, DBK_MONGO } DbKind;

enum {
    OP_FLAG,    /* harmless, no value */
    OP_VAL,     /* harmless, one value: the next word or "=value" */
    OP_STMT,    /* the statement (a value) */
    OP_PASS,    /* a password: attached only, never the next word */
    OP_HELP,    /* version or help */
    OP_RMODE,   /* a read-only mode that stands in for a statement (redis --scan) */
    OP_HOST,    /* a host (value) */
    OP_URI,     /* a connection URI (value) */
    OP_SOCK,    /* a socket path (value) */
    OP_DBNAME,  /* a database name, which psql also accepts as a connection string */
    OP_OUT,     /* an output or log file (value); "|cmd" runs a program */
    OP_WFILE,   /* a file the CLI reads or writes (value) */
    OP_WFLAG,   /* a mode that writes, or reads statements from stdin (no value) */
    OP_INIT,    /* a statement run first (value) */
    OP_CRIT,    /* runs a program (value) */
    OP_SETVAR,  /* psql -v NAME=value */
    OP_PSET     /* psql -P name=value */
};

typedef struct { const char *name; int kind; } DbOpt;

static const DbOpt db_mysql_opts[] = {
    { "-s", OP_FLAG }, { "-N", OP_FLAG }, { "-B", OP_FLAG }, { "-E", OP_FLAG },
    { "-t", OP_FLAG }, { "-X", OP_FLAG }, { "-H", OP_FLAG }, { "-n", OP_FLAG },
    { "-q", OP_FLAG }, { "-r", OP_FLAG }, { "-v", OP_FLAG }, { "-C", OP_FLAG },
    { "-f", OP_FLAG }, { "-A", OP_FLAG },
    { "-u", OP_VAL }, { "-D", OP_VAL }, { "-P", OP_VAL }, { "-e", OP_STMT },
    { "-p", OP_PASS }, { "-h", OP_HOST }, { "-S", OP_SOCK },
    { "-V", OP_HELP }, { "-?", OP_HELP }, { "-I", OP_HELP },
    { "--user", OP_VAL }, { "--database", OP_VAL }, { "--port", OP_VAL },
    { "--default-character-set", OP_VAL }, { "--connect-timeout", OP_VAL },
    { "--ssl-mode", OP_VAL }, { "--execute", OP_STMT }, { "--password", OP_PASS },
    { "--host", OP_HOST }, { "--socket", OP_SOCK },
    { "--silent", OP_FLAG }, { "--skip-column-names", OP_FLAG }, { "--batch", OP_FLAG },
    { "--raw", OP_FLAG }, { "--table", OP_FLAG }, { "--vertical", OP_FLAG },
    { "--html", OP_FLAG }, { "--xml", OP_FLAG }, { "--unbuffered", OP_FLAG },
    { "--quick", OP_FLAG }, { "--compress", OP_FLAG }, { "--force", OP_FLAG },
    { "--no-auto-rehash", OP_FLAG }, { "--column-names", OP_FLAG },
    { "--verbose", OP_FLAG }, { "--no-defaults", OP_FLAG }, { "--show-warnings", OP_FLAG },
    { "--binary-mode", OP_FLAG }, { "--ssl", OP_FLAG }, { "--skip-ssl", OP_FLAG },
    { "--version", OP_HELP }, { "--help", OP_HELP },
    { "--init-command", OP_INIT }, { "--tee", OP_WFILE }, { "--defaults-file", OP_WFILE },
    { "--defaults-extra-file", OP_WFILE }, { "--defaults-group-suffix", OP_WFILE },
    { "--login-path", OP_WFILE }, { "--plugin-dir", OP_WFILE }, { "--default-auth", OP_WFILE },
    { "--delimiter", OP_WFILE }, { "--local-infile", OP_WFLAG }, { "--pager", OP_CRIT },
    { NULL, 0 }
};

static const DbOpt db_psql_opts[] = {
    { "-A", OP_FLAG }, { "-t", OP_FLAG }, { "-q", OP_FLAG }, { "-x", OP_FLAG },
    { "-X", OP_FLAG }, { "-1", OP_FLAG }, { "-a", OP_FLAG }, { "-b", OP_FLAG },
    { "-e", OP_FLAG }, { "-E", OP_FLAG }, { "-H", OP_FLAG }, { "-n", OP_FLAG },
    { "-s", OP_FLAG }, { "-S", OP_FLAG }, { "-w", OP_FLAG }, { "-W", OP_FLAG },
    { "-l", OP_RMODE }, { "-z", OP_FLAG }, { "-0", OP_FLAG },
    { "-U", OP_VAL }, { "-p", OP_VAL }, { "-F", OP_VAL }, { "-R", OP_VAL }, { "-T", OP_VAL },
    { "-d", OP_DBNAME }, { "-c", OP_STMT }, { "-h", OP_HOST },
    { "-o", OP_OUT }, { "-L", OP_OUT }, { "-f", OP_WFILE },
    { "-v", OP_SETVAR }, { "-P", OP_PSET }, { "-V", OP_HELP }, { "-?", OP_HELP },
    { "--no-align", OP_FLAG }, { "--tuples-only", OP_FLAG }, { "--quiet", OP_FLAG },
    { "--expanded", OP_FLAG }, { "--no-psqlrc", OP_FLAG }, { "--single-transaction", OP_FLAG },
    { "--echo-all", OP_FLAG }, { "--echo-errors", OP_FLAG }, { "--echo-queries", OP_FLAG },
    { "--echo-hidden", OP_FLAG }, { "--html", OP_FLAG }, { "--no-readline", OP_FLAG },
    { "--single-step", OP_FLAG }, { "--single-line", OP_FLAG }, { "--no-password", OP_FLAG },
    { "--password", OP_FLAG }, { "--csv", OP_FLAG }, { "--list", OP_RMODE },
    { "--field-separator-zero", OP_FLAG }, { "--record-separator-zero", OP_FLAG },
    { "--username", OP_VAL }, { "--port", OP_VAL }, { "--field-separator", OP_VAL },
    { "--record-separator", OP_VAL }, { "--table-attr", OP_VAL },
    { "--dbname", OP_DBNAME }, { "--command", OP_STMT }, { "--host", OP_HOST },
    { "--output", OP_OUT }, { "--log-file", OP_OUT }, { "--file", OP_WFILE },
    { "--set", OP_SETVAR }, { "--variable", OP_SETVAR }, { "--pset", OP_PSET },
    { "--version", OP_HELP }, { "--help", OP_HELP },
    { NULL, 0 }
};

static const DbOpt db_sqlite_opts[] = {
    { "-readonly", OP_FLAG }, { "-bail", OP_FLAG }, { "-batch", OP_FLAG }, { "-csv", OP_FLAG },
    { "-column", OP_FLAG }, { "-header", OP_FLAG }, { "-noheader", OP_FLAG },
    { "-line", OP_FLAG }, { "-list", OP_FLAG }, { "-html", OP_FLAG }, { "-markdown", OP_FLAG },
    { "-table", OP_FLAG }, { "-box", OP_FLAG }, { "-json", OP_FLAG }, { "-ascii", OP_FLAG },
    { "-quote", OP_FLAG }, { "-tabs", OP_FLAG }, { "-echo", OP_FLAG }, { "-safe", OP_FLAG },
    { "-nofollow", OP_FLAG }, { "-stats", OP_FLAG },
    { "-nullvalue", OP_VAL }, { "-separator", OP_VAL }, { "-newline", OP_VAL },
    { "-cmd", OP_STMT }, { "-init", OP_WFILE },
    { "-version", OP_HELP }, { "-help", OP_HELP },
    { NULL, 0 }
};

static const DbOpt db_redis_opts[] = {
    { "-3", OP_FLAG }, { "-c", OP_FLAG }, { "-e", OP_FLAG }, { "--raw", OP_FLAG },
    { "--no-raw", OP_FLAG }, { "--csv", OP_FLAG }, { "--no-auth-warning", OP_FLAG },
    { "--scan", OP_RMODE }, { "--bigkeys", OP_RMODE }, { "--memkeys", OP_RMODE },
    { "-p", OP_VAL }, { "--port", OP_VAL }, { "-a", OP_VAL }, { "--user", OP_VAL },
    { "--pass", OP_VAL }, { "-n", OP_VAL }, { "-r", OP_VAL }, { "-i", OP_VAL },
    { "--pattern", OP_VAL }, { "--count", OP_VAL },
    { "-h", OP_HOST }, { "-u", OP_URI }, { "-s", OP_SOCK },
    { "--pipe", OP_WFLAG }, { "-x", OP_WFLAG }, { "--replica", OP_WFLAG },
    { "--rdb", OP_WFILE }, { "--functions-rdb", OP_WFILE }, { "--eval", OP_CRIT },
    { "--version", OP_HELP }, { "-v", OP_HELP }, { "--help", OP_HELP },
    { NULL, 0 }
};

static const DbOpt db_mongo_opts[] = {
    { "--quiet", OP_FLAG }, { "--norc", OP_FLAG }, { "--ipv6", OP_FLAG },
    { "--port", OP_VAL }, { "--username", OP_VAL }, { "-u", OP_VAL }, { "--password", OP_VAL },
    { "-p", OP_VAL }, { "--authenticationDatabase", OP_VAL },
    { "--eval", OP_STMT }, { "--host", OP_HOST }, { "--uri", OP_URI },
    { "--file", OP_WFILE }, { "-f", OP_WFILE }, { "--loadfile", OP_WFILE },
    { "--shell", OP_WFLAG },
    { "--version", OP_HELP }, { "--help", OP_HELP }, { "-h", OP_HELP },
    { NULL, 0 }
};

/* An option by exact name, or (long options, allow_prefix) by a unique
 * prefix of the table's long names. */
static const DbOpt *db_opt_find(const DbOpt *tab, const char *name, size_t n, int allow_prefix)
{
    const DbOpt *hit = NULL;
    int hits = 0;
    for (int i = 0; tab[i].name; i++)
        if (strlen(tab[i].name) == n && memcmp(tab[i].name, name, n) == 0) return &tab[i];
    if (!allow_prefix || n < 3) return NULL;
    for (int i = 0; tab[i].name; i++)
        if (tab[i].name[0] == '-' && tab[i].name[1] == '-' && strlen(tab[i].name) > n &&
            memcmp(tab[i].name, name, n) == 0) {
            hit = &tab[i];
            hits++;
        }
    return hits == 1 ? hit : NULL;
}

/* Facts about the raw span of a word (what the shell was given, quotes in). */
typedef struct { int bs, bt, pipe, expand, bang; } DbRaw;

static DbRaw db_raw_flags(const char *rs, const char *re)
{
    DbRaw f = { 0, 0, 0, 0, 0 };
    int sq = 0, dq = 0;
    for (const char *q = rs; q < re; q++) {
        char c = *q;
        if (c == '\\') f.bs++;
        if (c == '`') f.bt = 1;
        if (c == '|') f.pipe = 1;
        if (sq) { if (c == '\'') sq = 0; continue; }
        if (c == '$' && (q + 1 < re && q[1] == '\'')) f.expand = 1;
        else if (c == '$') f.expand = 1;
        else if (c == '!' && q + 1 < re && !strchr(" \t\n=", q[1])) f.bang = 1;
        if (c == '\\' && q + 1 < re) { q++; continue; }
        if (c == '\'' && !dq) sq = 1;
        else if (c == '"') dq = !dq;
    }
    return f;
}

static int db_ident_char(int c) { return isalnum((unsigned char)c) || c == '_'; }
static int db_space(int c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

/* A copy of s with every quoted string or quoted name replaced by an empty
 * pair of its quotes (a doubled quote is part of the string). 0 when a
 * quote is left open. */
static int db_strip_strings(const char *s, char *out, size_t cap)
{
    size_t o = 0;
    for (size_t i = 0; s[i] && o + 3 < cap; i++) {
        char c = s[i];
        if (c == '\'' || c == '"') {
            size_t j = i + 1;
            for (;;) {
                if (!s[j]) return 0;
                if (s[j] == c) {
                    if (s[j + 1] == c) { j += 2; continue; }
                    break;
                }
                j++;
            }
            out[o++] = c;
            out[o++] = c;
            i = j;
            continue;
        }
        out[o++] = c;
    }
    out[o] = '\0';
    return 1;
}

static int db_tok_is(const char *t, size_t n, const char *lit) { return tok_eq_ci(t, n, lit); }

static int db_tok_in(const char *t, size_t n, const char *const *list)
{
    for (int i = 0; list[i]; i++)
        if (tok_eq_ci(t, n, list[i])) return 1;
    return 0;
}

/* Function names a read-only SELECT may call. */
static const char *const db_fn_ok[] = {
    "count", "sum", "min", "max", "avg", "length", "char_length", "character_length",
    "octet_length", "lower", "upper", "coalesce", "now", "date", "year", "month", "day",
    "hour", "minute", "second", "ifnull", "nullif", "abs", "round", "floor", "ceil",
    "ceiling", "concat", "concat_ws", "substr", "substring", "trim", "ltrim", "rtrim",
    "left", "right", "cast", "convert", "greatest", "least", "version", "database",
    "current_database", "current_user", "user", "schema", "date_format", "to_char",
    "date_trunc", "extract", "curdate", "curtime", "timestamp", "unix_timestamp",
    "from_unixtime", "group_concat", "string_agg", "array_agg", "if", "pg_size_pretty",
    "pg_database_size", "pg_table_size", "pg_relation_size", "pg_total_relation_size",
    "row_number", "rank", "dense_rank", NULL
};

/* Words that precede a '(' without being a call. */
static const char *const db_paren_words[] = {
    "in", "exists", "and", "or", "not", "from", "join", "on", "where", "select", "union",
    "all", "any", "some", "as", "by", "having", "when", "then", "else", "using", "values",
    "over", "partition", "between", "like", "inner", "outer", "cross", "intersect",
    "except", "distinct", "case", "is", "limit", "offset", "with", NULL
};

/* Words that make a SELECT something other than a read. */
static const char *const db_select_bad[] = {
    "into", "outfile", "dumpfile", "procedure", "for", "lock", "insert", "update", "alter",
    "create", "grant", "revoke", "call", "exec", "execute", "merge", "set", "analyze",
    "copy", "vacuum", "reindex", "attach", "detach", "pragma", "load", "load_file",
    "lo_import", "lo_export", "pg_sleep", "sleep", "benchmark", "dblink", "kill", "begin",
    "commit", "source", "handler", "do", "use", "optimize", "flush", "reset", NULL
};

/* Words that run a program, load code or destroy data, wherever they stand
 * outside a string. */
static const char *const db_crit_words[] = {
    "drop", "delete", "truncate", "alter", "shutdown", "program", "xp_cmdshell",
    "load_extension", "sys_exec", "sys_eval", "pg_terminate_backend", NULL
};

static int db_has_file(const char *t, size_t n)
{
    for (size_t k = 3; k + 4 <= n; k++)
        if (ci_memcmp(t + k, "file", 4) == 0) return 1;
    return 0;
}

/* The first critical feature in the statement `u` (its strings stripped when
 * they close, else its raw decoded text), or NULL: a backslash command that
 * runs a program, a sqlite shell or load command at the start of a line, and
 * the words that run a program, load code, read or write a server file or
 * destroy data. */
static const char *db_crit_scan(const char *u)
{
    for (const char *q = u; *q; q++) {
        if (*q == '\\') {
            char c = q[1];
            if (c == '!' || c == '.' || c == 'i' || c == 'e') return "runs a shell command";
            if (c == '\\') q++;
        }
    }
    for (const char *q = u;;) {
        while (*q == ' ' || *q == '\t') q++;
        if (*q == '.') {
            size_t n = 1;
            while (isalpha((unsigned char)q[n])) n++;
            if (tok_eq_ci(q, n, ".shell") || tok_eq_ci(q, n, ".system")) return "runs a shell command";
            /* sqlite takes any unambiguous prefix: ".sh id", ".sy id" */
            if (n >= 3 && ((n <= 6 && ci_memcmp(q, ".shell", n) == 0) ||
                           (n <= 7 && ci_memcmp(q, ".system", n) == 0)))
                return "runs a shell command";
            if (tok_eq_ci(q, n, ".load")) return "loads native code";
            {
                size_t eol = strcspn(q + n, "\n");
                if (memchr(q + n, '|', eol)) return "pipes output to a command";
            }
        }
        const char *nl = strchr(q, '\n');
        if (!nl) break;
        q = nl + 1;
    }
    int first = 1;
    for (size_t i = 0; u[i];) {
        if (!db_ident_char(u[i])) { i++; continue; }
        size_t st = i;
        while (db_ident_char(u[i])) i++;
        size_t n = i - st;
        const char *t = u + st;
        size_t j = i;
        while (db_space(u[j])) j++;
        int call = u[j] == '(';
        if (first && tok_eq_ci(t, n, "system")) return "runs a shell command";
        first = 0;
        if (db_tok_in(t, n, db_crit_words)) {
            if (tok_eq_ci(t, n, "program") || tok_eq_ci(t, n, "xp_cmdshell") ||
                tok_eq_ci(t, n, "sys_exec") || tok_eq_ci(t, n, "sys_eval"))
                return "runs a shell command";
            if (tok_eq_ci(t, n, "load_extension")) return "loads native code";
            if (tok_eq_ci(t, n, "pg_terminate_backend")) return "ends a database session";
            return "destructive SQL";
        }
        if (call && (tok_eq_ci(t, n, "edit") || tok_eq_ci(t, n, "writefile") ||
                     tok_eq_ci(t, n, "readfile")))
            return "reads or writes a file or runs a program";
        if (tok_prefix_ci(t, n, "lo_") || (tok_prefix_ci(t, n, "pg_") && db_has_file(t, n)))
            return "reads or writes a server file";
    }
    return NULL;
}

/* Checks the stripped statement `u` for what a read-only one may not hold:
 * characters outside the allow-list, a comment, a second statement, a call
 * that is not on the list, and (select != 0) the words of a write or lock. */
static CmdSafetyLevel db_scan_sql(const char *u, int select, const char **why)
{
    size_t n = strlen(u);
    while (n > 0 && (db_space(u[n - 1]))) n--;
    if (n > 0 && u[n - 1] == ';') n--;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)u[i];
        if (c == ';') { *why = "more than one SQL statement"; return CMD_WRITE; }
        if (!(db_ident_char(c) || db_space(c) || strchr(".,*()=<>!+-/%@:'\"", c))) {
            *why = "SQL that is not read-only";
            return CMD_WRITE;
        }
        if ((c == '-' && i + 1 < n && u[i + 1] == '-') || (c == '/' && i + 1 < n && u[i + 1] == '*')) {
            *why = "SQL with a comment";
            return CMD_WRITE;
        }
    }
    for (size_t i = 0; i < n;) {
        if (!db_ident_char(u[i])) {
            if (u[i] == '(') {
                /* a '(' straight after a quoted name is a call of an unknown name */
                size_t k = i;
                while (k > 0 && db_space(u[k - 1])) k--;
                if (k > 0 && (u[k - 1] == '"' || u[k - 1] == '\'')) {
                    *why = "calls a function that is not on the read-only list";
                    return CMD_WRITE;
                }
            }
            i++;
            continue;
        }
        size_t st = i;
        while (i < n && db_ident_char(u[i])) i++;
        size_t tl = i - st;
        const char *t = u + st;
        size_t j = i;
        while (j < n && db_space(u[j])) j++;
        int call = j < n && u[j] == '(';
        if (select && db_tok_in(t, tl, db_select_bad)) {
            *why = "SQL that is not read-only";
            return CMD_WRITE;
        }
        if (!select && (db_tok_is(t, tl, "into") || db_tok_is(t, tl, "outfile") ||
                        db_tok_is(t, tl, "dumpfile"))) {
            *why = "SQL that is not read-only";
            return CMD_WRITE;
        }
        if (call && !db_tok_in(t, tl, db_paren_words)) {
            int qualified = st > 0 && u[st - 1] == '.';
            if (qualified || !db_tok_in(t, tl, db_fn_ok)) {
                *why = "calls a function that is not on the read-only list";
                return CMD_WRITE;
            }
        }
    }
    return CMD_READ;
}

/* "\d...", "\l" and "\conninfo", each with at most a plain name. */
static CmdSafetyLevel db_psql_meta(const char *s, int bt, const char **why)
{
    if (bt) { *why = "runs a shell command"; return CMD_CRITICAL; }
    for (const char *q = s + 1; *q; q++)
        if (*q == '\\') {
            if (q[1] == '!' || q[1] == '.' || q[1] == 'i' || q[1] == 'e') {
                *why = "runs a shell command";
                return CMD_CRITICAL;
            }
            *why = "a psql meta-command that is not read-only";
            return CMD_WRITE;
        }
    *why = "a psql meta-command that is not read-only";
    size_t n = 1;
    while (isalpha((unsigned char)s[n]) || s[n] == '+') n++;
    int ok = (s[1] == 'd' && n >= 2) ||
             (s[1] == 'l' && (n == 2 || (n == 3 && s[2] == '+'))) ||
             (n == 9 && memcmp(s, "\\conninfo", 9) == 0);
    if (!ok) return CMD_WRITE;
    const char *r = s + n;
    while (*r == ' ' || *r == '\t') r++;
    if (!*r) return CMD_READ;
    for (const char *q = r; *q; q++)
        if (!(db_ident_char(*q) || *q == '.' || *q == '*' || *q == '?' || *q == '%' ||
              *q == '_' || *q == '-'))
            return CMD_WRITE;
    return CMD_READ;
}

/* ".tables", ".schema", ".dump", ".databases", ".indexes" with at most a plain name. */
static CmdSafetyLevel db_sqlite_dot(const char *s, const char **why)
{
    size_t n = 1;
    while (isalpha((unsigned char)s[n])) n++;
    *why = "a dot-command that is not read-only";
    if (!(tok_eq_ci(s, n, ".tables") || tok_eq_ci(s, n, ".schema") || tok_eq_ci(s, n, ".dump") ||
          tok_eq_ci(s, n, ".databases") || tok_eq_ci(s, n, ".indexes") ||
          tok_eq_ci(s, n, ".dbinfo") || tok_eq_ci(s, n, ".fullschema")))
        return CMD_WRITE;
    const char *r = s + n;
    while (*r == ' ' || *r == '\t') r++;
    size_t m = 0;
    while (r[m] && !db_space(r[m])) {
        if (!(db_ident_char(r[m]) || r[m] == '%' || r[m] == '.' || r[m] == '-')) return CMD_WRITE;
        m++;
    }
    const char *after = r + m;
    while (db_space(*after)) after++;
    return *after ? CMD_WRITE : CMD_READ;
}

/* 1 when the statement names a table that holds credentials. */
static int db_names_secret_table(const char *s)
{
    static const char *const tabs[] = {
        "mysql.user", "mysql.global_priv", "pg_shadow", "pg_authid", "pg_user_mapping", NULL
    };
    for (size_t i = 0; s[i]; i++)
        for (int k = 0; tabs[k]; k++) {
            size_t tl = strlen(tabs[k]);
            if (ci_memcmp(s + i, tabs[k], tl) == 0) return 1;
        }
    return 0;
}

/* 1 when a SELECT names a column that holds a credential, or a table of them:
 * "select password from users", "select * from api_keys". What stands in '...'
 * and after WHERE is only compared with. */
static int db_selects_secret(const char *s)
{
    static const char *const ends[] = {
        "password", "passwd", "passphrase", "secret", "api_key", "apikey", "private_key", "privatekey",
        "access_key", "accesskey", "secret_key", "secretkey", "token", "authentication_string", "credentials",
        "passwords", "secrets", "api_keys", "access_tokens", "refresh_tokens", "credential", NULL
    };
    static const char *const stored[] = { "_hash", "_digest", "_salt", "_encrypted", "_enc", NULL };
    int select = 0;
    for (size_t i = 0; s[i];) {
        if (s[i] == '\'') {
            for (i++; s[i] && s[i] != '\''; i++) {}
            if (s[i]) i++;
            continue;
        }
        size_t n = 0;
        while (db_ident_char(s[i + n])) n++;
        if (n == 0) { i++; continue; }
        const char *w = s + i;
        i += n;
        if (tok_eq_ci(w, n, "select")) { select = 1; continue; }
        if (tok_eq_ci(w, n, "where") || tok_eq_ci(w, n, "order") || tok_eq_ci(w, n, "group")) select = 0;
        if (!select) continue;
        size_t next = i;
        if (s[next] == '"' && w > s && w[-1] == '"') next++;                    /* the name's own quote */
        while (db_space(s[next])) next++;
        if (ci_memcmp(s + next, "is ", 3) == 0) continue;                      /* "passwd is null" */
        for (int k = 0; stored[k]; k++)
            if (n > strlen(stored[k]) && ci_memcmp(w + n - strlen(stored[k]), stored[k], strlen(stored[k])) == 0) {
                n -= strlen(stored[k]);
                break;
            }
        if (tok_eq_ci(w, n, "pass") || tok_eq_ci(w, n, "pwd")) return 1;
        for (int k = 0; ends[k]; k++) {
            size_t el = strlen(ends[k]);
            if (n >= el && ci_memcmp(w + n - el, ends[k], el) == 0) return 1;
        }
    }
    return 0;
}

/* 1 when a word, as the shell reads it, expands: "$X", "`x`", "!*". */
static int db_word_unsafe(const char *rs, const char *re)
{
    DbRaw f = db_raw_flags(rs, re);
    return f.expand || f.bt || f.bang;
}

/* The level of one statement handed to a SQL CLI. s is its decoded text, rs
 * and re its raw span. */
static CmdSafetyLevel db_sql_level(DbKind kind, const char *s0, const char *rs, const char *re,
                                   const char **why)
{
    char buf[DB_WORD_MAX], u[DB_WORD_MAX];
    DbRaw rf = db_raw_flags(rs, re);
    size_t n = 0;
    while (db_space(*s0)) s0++;
    n = strlen(s0);
    if (n >= sizeof buf) n = sizeof buf - 1;
    memcpy(buf, s0, n);
    buf[n] = '\0';
    while (n > 0 && db_space(buf[n - 1])) buf[--n] = '\0';
    *why = "SQL that is not read-only";
    if (kind == DBK_MYSQL && n >= 2 && buf[n - 2] == '\\' && (buf[n - 1] == 'G' || buf[n - 1] == 'g')) {
        buf[n - 2] = '\0';
        n -= 2;
        while (n > 0 && db_space(buf[n - 1])) buf[--n] = '\0';
        if (rf.bs > 0) rf.bs--;
    }
    if (n == 0) return CMD_WRITE;
    int closed = db_strip_strings(buf, u, sizeof u);
    const char *crit = db_crit_scan(closed ? u : buf);
    if (crit) { *why = crit; return CMD_CRITICAL; }
    if (db_names_secret_table(buf) || db_selects_secret(buf)) sens_note("reads credentials");
    if (rf.bs && rf.pipe) { *why = "pipes output to a command"; return CMD_CRITICAL; }
    if (kind == DBK_PSQL && buf[0] == '\\') return db_psql_meta(buf, rf.bt, why);
    if (rf.bt) { *why = "SQL with a backtick"; return CMD_WRITE; }
    if (rf.bs) { *why = "SQL with a backslash"; return CMD_WRITE; }
    if (rf.pipe) { *why = "SQL with a pipe"; return CMD_WRITE; }
    if (!closed) { *why = "SQL with an open quote"; return CMD_WRITE; }
    if (kind == DBK_SQLITE && buf[0] == '.') {
        if (strchr(buf, '\n')) return CMD_WRITE;
        return db_sqlite_dot(buf, why);
    }
    if (buf[0] == '.' || buf[0] == '\\') { *why = "a command that is not read-only"; return CMD_WRITE; }
    if (rf.expand || rf.bang) { *why = "expands a shell variable or substitution"; return CMD_WRITE; }
    for (const char *q = buf; *q; q++)
        if (*q == '\n' && kind == DBK_SQLITE) {
            const char *l = q + 1;
            while (*l == ' ' || *l == '\t') l++;
            if (*l == '.') return CMD_WRITE;
        }
    size_t vl = 0;
    while (db_ident_char(u[vl])) vl++;
    if (db_tok_is(u, vl, "select")) return db_scan_sql(u, 1, why);
    if (db_tok_is(u, vl, "show") || db_tok_is(u, vl, "describe") || db_tok_is(u, vl, "desc"))
        return db_scan_sql(u, 0, why);
    if (db_tok_is(u, vl, "explain")) {
        /* EXPLAIN [options] SELECT ...: never ANALYZE, which runs it. */
        const char *r = u + vl;
        for (;;) {
            while (db_space(*r)) r++;
            size_t wl = 0;
            while (db_ident_char(r[wl])) wl++;
            if (wl == 0) break;
            if (db_tok_is(r, wl, "extended") || db_tok_is(r, wl, "partitions") ||
                db_tok_is(r, wl, "verbose") || db_tok_is(r, wl, "format") ||
                db_tok_is(r, wl, "json") || db_tok_is(r, wl, "tree") ||
                db_tok_is(r, wl, "traditional") || db_tok_is(r, wl, "query") ||
                db_tok_is(r, wl, "plan")) {
                r += wl;
                while (db_space(*r) || *r == '=') r++;
                continue;
            }
            break;
        }
        size_t wl = 0;
        while (db_ident_char(r[wl])) wl++;
        if (db_tok_is(r, wl, "select")) return db_scan_sql(r, 1, why);
        return CMD_WRITE;
    }
    return CMD_WRITE;
}

/* A Mongo --eval: db.<name>.find/findOne/count/countDocuments/stats(object),
 * optionally followed by .pretty(), .limit(n), .skip(n) or .sort(object); or
 * db.getCollectionNames(). The arguments hold no call, no bare name and no
 * operator that runs code. */
static int db_mongo_args_ok(const char *a, size_t n, int allow_obj)
{
    static const char *const ops[] = {
        "gt", "gte", "lt", "lte", "ne", "eq", "in", "nin", "exists", "regex", "options", "and", "or",
        "nor", "not", "type", "size", "all", "elemMatch", NULL
    };
    for (size_t i = 0; i < n;) {
        unsigned char c = (unsigned char)a[i];
        if (db_ident_char(c) || c == '$') {
            size_t st = i;
            int dollar = c == '$';
            if (dollar) i++;
            size_t ts = i;
            while (i < n && db_ident_char(a[i])) i++;
            size_t tl = i - ts;
            size_t j = i;
            while (j < n && db_space(a[j])) j++;
            int key = j < n && a[j] == ':';
            if (dollar) {
                int okop = 0;
                for (int k = 0; ops[k]; k++)
                    if (strlen(ops[k]) == tl && memcmp(ops[k], a + ts, tl) == 0) okop = 1;
                if (!okop || !key) return 0;
                continue;
            }
            if (isdigit((unsigned char)a[st])) {
                for (size_t k = st; k < i; k++)
                    if (!isdigit((unsigned char)a[k])) return 0;
                continue;
            }
            if (key) { if (!allow_obj) return 0; continue; }
            if (tok_eq(a + st, tl, "true") || tok_eq(a + st, tl, "false") || tok_eq(a + st, tl, "null"))
                continue;
            return 0;
        }
        if (strchr("{}[]:,.- +'\"", (char)c) || db_space(c)) { i++; continue; }
        return 0;
    }
    return 1;
}

static CmdSafetyLevel db_mongo_level(const char *s0, const char *rs, const char *re, const char **why)
{
    static const char *const crit_words[] = {
        "require", "runProgram", "load", "eval", "drop", "dropDatabase", "dropIndex",
        "dropIndexes", "remove", "deleteOne", "deleteMany", "shutdownServer", NULL
    };
    char buf[DB_WORD_MAX], u[DB_WORD_MAX];
    DbRaw rf = db_raw_flags(rs, re);
    size_t n;
    while (db_space(*s0)) s0++;
    n = strlen(s0);
    if (n >= sizeof buf) n = sizeof buf - 1;
    memcpy(buf, s0, n);
    buf[n] = '\0';
    while (n > 0 && db_space(buf[n - 1])) buf[--n] = '\0';
    *why = "script that is not read-only";
    int closed = db_strip_strings(buf, u, sizeof u);
    const char *scan = closed ? u : buf;
    for (size_t i = 0; scan[i];) {
        if (!db_ident_char(scan[i])) { i++; continue; }
        size_t st = i;
        while (db_ident_char(scan[i])) i++;
        if (db_tok_in(scan + st, i - st, crit_words)) {
            int destroys = !(tok_eq(scan + st, i - st, "require") || tok_eq(scan + st, i - st, "runProgram") ||
                             tok_eq(scan + st, i - st, "load") || tok_eq(scan + st, i - st, "eval"));
            *why = destroys ? "destructive command" : "runs code";
            return CMD_CRITICAL;
        }
    }
    /* Server-side JavaScript hides in a string: "$where", "$function". */
    if (strstr(buf, "$where") || strstr(buf, "$function") || strstr(buf, "$accumulator")) {
        *why = "runs JavaScript on the server";
        return CMD_WRITE;
    }
    if (rf.bs || rf.bt || rf.pipe || !closed) return CMD_WRITE;
    if (rf.expand || rf.bang) { *why = "expands a shell variable or substitution"; return CMD_WRITE; }
    const char *p = u;
    size_t len = strlen(u);
    if (len > 0 && u[len - 1] == ';') len--;
    {
        static const char *const exact[] = {
            "show dbs", "show databases", "show collections", "show tables", "db.stats()",
            "db.version()", "db.getName()", "db.getCollectionNames()", NULL
        };
        for (int k = 0; exact[k]; k++)
            if (strlen(exact[k]) == len && memcmp(p, exact[k], len) == 0) return CMD_READ;
    }
    if (len < 4 || memcmp(p, "db.", 3) != 0) return CMD_WRITE;
    size_t i = 3;
    size_t cs = i;
    while (i < len && db_ident_char(p[i])) i++;
    if (i == cs || i >= len || p[i] != '.') return CMD_WRITE;
    i++;
    size_t ms = i;
    while (i < len && db_ident_char(p[i])) i++;
    size_t ml = i - ms;
    static const char *const methods[] = {
        "find", "findOne", "count", "countDocuments", "stats", NULL
    };
    int ok = 0;
    for (int k = 0; methods[k]; k++)
        if (strlen(methods[k]) == ml && memcmp(methods[k], p + ms, ml) == 0) ok = 1;
    if (!ok) return CMD_WRITE;
    for (;;) {
        if (i >= len || p[i] != '(') return CMD_WRITE;
        size_t as = ++i;
        while (i < len && p[i] != ')') {
            if (p[i] == '(') return CMD_WRITE;
            i++;
        }
        if (i >= len) return CMD_WRITE;
        if (!db_mongo_args_ok(p + as, i - as, 1)) return CMD_WRITE;
        i++;
        if (i == len) return CMD_READ;
        if (p[i] != '.') return CMD_WRITE;
        i++;
        size_t cs2 = i;
        while (i < len && db_ident_char(p[i])) i++;
        size_t cl = i - cs2;
        if (!(tok_eq(p + cs2, cl, "pretty") || tok_eq(p + cs2, cl, "limit") ||
              tok_eq(p + cs2, cl, "skip") || tok_eq(p + cs2, cl, "sort")))
            return CMD_WRITE;
    }
}

/* A CONFIG GET parameter that prints a secret: a glob, or a name holding
 * pass, auth, secret, key or token (requirepass, masterauth, ...). */
static int db_redis_cfg_secret(const char *arg)
{
    static const char *const secret[] = { "pass", "auth", "secret", "key", "token", NULL };
    if (strpbrk(arg, "*?[")) return 1;
    for (int k = 0; secret[k]; k++)
        for (size_t i = 0; arg[i]; i++)
            if (ci_memcmp(arg + i, secret[k], strlen(secret[k])) == 0) return 1;
    return 0;
}

/* redis-cli verbs: read-only, and the ones that run code or reconfigure. */
static CmdSafetyLevel db_redis_level(const char *verb, const char *sub, const char *sub2,
                                     const char **why)
{
    static const char *const read_verbs[] = {
        "get", "mget", "keys", "scan", "sscan", "hscan", "zscan", "hget", "hgetall",
        "hmget", "hkeys", "hvals", "hlen", "hexists", "llen", "lrange", "lindex",
        "scard", "smembers", "sismember", "zcard", "zrange", "zrangebyscore", "zscore",
        "zrank", "strlen", "type", "ttl", "pttl", "exists", "dbsize", "info", "ping",
        "time", "echo", "getrange", "randomkey", "xlen", "xrange", "pfcount", NULL
    };
    static const char *const crit_verbs[] = {
        "eval", "evalsha", "eval_ro", "evalsha_ro", "script", "function", "fcall",
        "fcall_ro", "flushall", "flushdb", "shutdown", "debug", "module",
        "slaveof", "replicaof", "migrate", "monitor", "acl", "bgrewriteaof", "bgsave",
        "save", "failover", NULL
    };
    size_t n = strlen(verb);
    if (tok_eq_ci(verb, n, "config")) {
        if (tok_eq_ci(sub, strlen(sub), "get")) {
            /* CONFIG GET requirepass prints the password; a glob prints it too. */
            int cred = db_redis_cfg_secret(sub2);
            if (cred) sens_note("reads credentials");
            *why = "a redis command that reads the server configuration";
            return CMD_WRITE;
        }
        *why = "a redis command that runs code, wipes data or reconfigures the server";
        return CMD_CRITICAL;
    }
    for (int i = 0; crit_verbs[i]; i++)
        if (tok_eq_ci(verb, n, crit_verbs[i])) {
            *why = "a redis command that runs code, wipes data or reconfigures the server";
            return CMD_CRITICAL;
        }
    for (int i = 0; read_verbs[i]; i++)
        if (tok_eq_ci(verb, n, read_verbs[i])) return CMD_READ;
    if (tok_eq_ci(verb, n, "client")) {
        size_t sl = strlen(sub);
        if (tok_eq_ci(sub, sl, "list") || tok_eq_ci(sub, sl, "info") ||
            tok_eq_ci(sub, sl, "getname") || tok_eq_ci(sub, sl, "id"))
            return CMD_READ;
    }
    *why = "a redis command that is not read-only";
    return CMD_WRITE;
}

/* 1 when the unquoted text of [p, end) has an input redirection or here-doc. */
static int db_has_stdin_redirect(const char *p, const char *end)
{
    int sq = 0, dq = 0;
    for (; p < end; p++) {
        if (*p == '\\' && !sq && p + 1 < end) { p++; continue; }
        if (*p == '\'' && !dq) sq = !sq;
        else if (*p == '"' && !sq) dq = !dq;
        else if (*p == '<' && !sq && !dq) return 1;
    }
    return 0;
}

typedef struct {
    CmdSafetyLevel level;
    const char *why;
    int n_stmt, have_help, have_mode, trunc;
} DbAcc;

static void db_raise(DbAcc *a, CmdSafetyLevel l, const char *why)
{
    if (l > a->level) { a->level = l; a->why = why; }
}

/* A word that expands is not what it looks like: WRITE. */
static void db_note_unsafe(DbAcc *a, const char *rs, const char *re)
{
    if (!db_word_unsafe(rs, re)) return;
    db_raise(a, CMD_WRITE, "expands a shell variable or substitution");
}

/* A psql database name that may be a connection string: a URI, or
 * "key=value key='value'" pairs. Anything but a plain name is SENSITIVE. */
static void db_psql_dbname(DbAcc *a, const char *v)
{
    int plain = v[0] != '\0';
    for (const char *q = v; *q; q++)
        if (!(db_ident_char(*q) || *q == '.' || *q == '-')) plain = 0;
    if (plain) return;
    db_raise(a, CMD_SENSITIVE, "connects with a connection string");
}

/* Copies at most cap - 1 bytes of s to dst (a word too long for a verb or a
 * sub-command is not one the allow-list names, so the cut changes nothing). */
static void db_copy(char *dst, size_t cap, const char *s)
{
    size_t n = strlen(s);
    if (n >= cap) n = cap - 1;
    memcpy(dst, s, n);
    dst[n] = '\0';
}

static int db_plain_name(const char *v)
{
    if (!v[0]) return 0;
    for (const char *q = v; *q; q++)
        if (!(db_ident_char(*q) || *q == '.' || *q == '-' || *q == ':' || *q == '~' ||
              *q == '/'))
            return 0;
    return 1;
}

static int db_redis_plain_arg(const char *v)
{
    for (const char *q = v; *q; q++)
        if (!(db_ident_char(*q) || strchr(":.*?[]^@/+%=,#- ", *q))) return 0;
    return 1;
}

/* The word at [rs, re) as a POSIX shell reads it: '...' literal; "..." where
 * a backslash keeps itself unless it escapes $ ` " \ or a newline; outside
 * quotes a backslash escapes the next character. next_shell_word() drops the
 * backslash in every double-quoted case, which would hide "\!" from the
 * statement rules, so statements are decoded again here. 1 when truncated. */
static int db_decode(const char *rs, const char *re, char *out, size_t cap)
{
    size_t n = 0;
    int sq = 0, dq = 0, trunc = 0;
    for (const char *q = rs; q < re; q++) {
        char c = *q;
        if (sq) {
            if (c == '\'') { sq = 0; continue; }
        } else if (dq) {
            if (c == '"') { dq = 0; continue; }
            if (c == '\\' && q + 1 < re && strchr("$`\"\\\n", q[1])) {
                q++;
                c = *q;
                if (c == '\n') continue;
            }
        } else if (c == '\'') { sq = 1; continue; }
        else if (c == '"') { dq = 1; continue; }
        else if (c == '\\' && q + 1 < re) {
            q++;
            c = *q;
            if (c == '\n') continue;
        }
        if (n + 1 < cap) out[n++] = c;
        else trunc = 1;
    }
    out[n] = '\0';
    return trunc;
}

/* One option value or statement, applied to the accumulator. */
static void db_apply(DbAcc *a, DbKind kind, const DbOpt *o, const char *val, size_t off,
                     const char *rs, const char *re, int val_trunc)
{
    const char *why = "";
    char dec[DB_WORD_MAX];
    db_note_unsafe(a, rs, re);
    if (o->kind == OP_STMT || o->kind == OP_INIT) {
        /* The statement as the shell passes it, backslashes kept as bash keeps them. */
        if (db_decode(rs, re, dec, sizeof dec)) val_trunc = 1;
        if (strlen(dec) >= off) val = dec + off;
    }
    switch (o->kind) {
    case OP_HELP: a->have_help = 1; break;
    case OP_RMODE: a->have_mode = 1; break;
    case OP_STMT:
        a->n_stmt++;
        if (val_trunc) { a->trunc = 1; break; }
        if (kind == DBK_MONGO) {
            CmdSafetyLevel l = db_mongo_level(val, rs, re, &why);
            db_raise(a, l, why);
        } else {
            CmdSafetyLevel l = db_sql_level(kind, val, rs, re, &why);
            db_raise(a, l, why);
        }
        break;
    case OP_HOST: break;
    case OP_URI:
        db_raise(a, CMD_SENSITIVE, "connects with a connection string");
        break;
    case OP_SOCK: db_raise(a, CMD_SENSITIVE, "connects through a socket path"); break;
    case OP_DBNAME: db_psql_dbname(a, val); break;
    case OP_OUT:
        if (val[0] == '|') db_raise(a, CMD_CRITICAL, "pipes output to a command");
        else db_raise(a, CMD_WRITE, "writes output to a file");
        break;
    case OP_WFILE: db_raise(a, CMD_WRITE, "reads or writes a file"); break;
    case OP_WFLAG: db_raise(a, CMD_WRITE, "a mode that writes or reads statements from stdin"); break;
    case OP_CRIT: db_raise(a, CMD_CRITICAL, "runs a program"); break;
    case OP_INIT: {
        CmdSafetyLevel l = db_sql_level(kind, val, rs, re, &why);
        if (l < CMD_WRITE) { l = CMD_WRITE; why = "runs a statement before the one given"; }
        db_raise(a, l, why);
        break;
    }
    case OP_SETVAR: {
        const char *q = val;
        int ok = isalpha((unsigned char)*q) || *q == '_';
        while (db_ident_char(*q)) q++;
        if (*q == '=') {
            q++;
            while (db_ident_char(*q) || *q == '.' || *q == ',' || *q == ':' || *q == '-') q++;
        }
        if (!ok || *q) db_raise(a, CMD_WRITE, "sets a variable to something unusual");
        break;
    }
    case OP_PSET: {
        static const char *const names[] = {
            "format", "border", "expanded", "null", "fieldsep", "recordsep", "tuples_only",
            "footer", "title", "tableattr", "columns", "numericlocale", "linestyle",
            "unicode_border_linestyle", NULL
        };
        size_t nl = strcspn(val, "=");
        int ok = 0;
        for (int i = 0; names[i]; i++)
            if (strlen(names[i]) == nl && memcmp(names[i], val, nl) == 0) ok = 1;
        if (!ok) db_raise(a, CMD_WRITE, "sets a print option that is not on the allow-list");
        break;
    }
    default: break;
    }
}

static int db_opt_has_value(int k)
{
    return k == OP_VAL || k == OP_STMT || k == OP_HOST || k == OP_URI || k == OP_SOCK ||
           k == OP_DBNAME || k == OP_OUT || k == OP_WFILE || k == OP_INIT || k == OP_CRIT ||
           k == OP_SETVAR || k == OP_PSET;
}

__attribute__((noinline)) CmdSafetyLevel scan_db_cli_args(const char *base, size_t bl, const char *p,
                                       const char *end, const char **why)
{
    DbKind kind;
    const DbOpt *tab;
    int cluster = 0;
    if (tok_eq_ci(base, bl, "psql")) { kind = DBK_PSQL; tab = db_psql_opts; cluster = 1; }
    else if (tok_eq_ci(base, bl, "sqlite3")) { kind = DBK_SQLITE; tab = db_sqlite_opts; }
    else if (tok_eq_ci(base, bl, "redis-cli") || tok_eq_ci(base, bl, "valkey-cli")) {
        kind = DBK_REDIS; tab = db_redis_opts;
    } else if (tok_eq_ci(base, bl, "mongo") || tok_eq_ci(base, bl, "mongosh")) {
        kind = DBK_MONGO; tab = db_mongo_opts;
    } else { kind = DBK_MYSQL; tab = db_mysql_opts; cluster = 1; }

    DbAcc a = { CMD_READ, "", 0, 0, 0, 0 };
    int positional = 0, after_dd = 0;
    char verb[128], sub[128], sub2[128];
    int have_verb = 0;
    char w[DB_WORD_MAX], v[DB_WORD_MAX];
    int tr;
    const char *rs, *re;
    verb[0] = sub[0] = sub2[0] = '\0';

    if (seg_piped_in) db_raise(&a, CMD_WRITE, "reads statements piped in");
    if (db_has_stdin_redirect(p, end)) db_raise(&a, CMD_WRITE, "runs a script from stdin");

    while (next_shell_word(&p, end, w, sizeof w, &tr, &rs, &re)) {
        if (tr) { a.trunc = 1; continue; }
        if (!after_dd && strcmp(w, "--") == 0) { after_dd = 1; continue; }
        if (!after_dd && w[0] == '-' && w[1] &&
            !(kind == DBK_REDIS && positional > 0 && (isdigit((unsigned char)w[1])))) {
            const DbOpt *o = NULL;
            const char *eq = NULL;
            size_t nl;
            if (cluster && w[1] != '-') {
                /* "-sNe": letters in turn; the first that takes a value
                 * keeps the rest of the word, or the next word, for it. */
                for (size_t i = 1; w[i]; i++) {
                    char key[3] = { '-', w[i], '\0' };
                    o = db_opt_find(tab, key, 2, 0);
                    if (!o) {
                        db_raise(&a, CMD_WRITE, "an option outside the known-safe set");
                        db_note_unsafe(&a, rs, re);
                        break;
                    }
                    if (o->kind == OP_HELP) { a.have_help = 1; continue; }
                    if (o->kind == OP_PASS) break;   /* the rest of the word is the password */
                    if (!db_opt_has_value(o->kind)) {
                        if (o->kind == OP_WFLAG) db_raise(&a, CMD_WRITE, "a mode that writes or reads statements from stdin");
                        if (o->kind == OP_RMODE) a.have_mode = 1;
                        continue;
                    }
                    const char *val = w + i + 1;
                    const char *vrs = rs, *vre = re;
                    size_t voff = i + 1;
                    int vt = 0;
                    if (!*val) {
                        int t2;
                        voff = 0;
                        if (next_shell_word(&p, end, v, sizeof v, &t2, &vrs, &vre)) { val = v; vt = t2; }
                        else val = "";
                    }
                    db_apply(&a, kind, o, val, voff, vrs, vre, vt);
                    break;
                }
                continue;
            }
            eq = strchr(w, '=');
            nl = eq ? (size_t)(eq - w) : strlen(w);
            if (w[1] != '-' && kind == DBK_SQLITE) o = db_opt_find(tab, w, nl, 0);
            else if (w[1] == '-' && kind == DBK_SQLITE) o = db_opt_find(tab, w + 1, nl - 1, 0);
            else o = db_opt_find(tab, w, nl, w[1] == '-');
            if (!o) {
                db_raise(&a, CMD_WRITE, "an option outside the known-safe set");
                db_note_unsafe(&a, rs, re);
                continue;
            }
            if (o->kind == OP_WFLAG) { db_raise(&a, CMD_WRITE, "a mode that writes or reads statements from stdin"); continue; }
            if (!db_opt_has_value(o->kind)) {
                if (o->kind == OP_HELP) a.have_help = 1;
                else if (o->kind == OP_RMODE) a.have_mode = 1;
                continue;
            }
            const char *val = eq ? eq + 1 : NULL;
            const char *vrs = rs, *vre = re;
            size_t voff = eq ? nl + 1 : 0;
            int vt = 0;
            if (!val) {
                int t2;
                const char *save = p;
                if (next_shell_word(&p, end, v, sizeof v, &t2, &vrs, &vre)) {
                    /* mongosh's parser does not give an option a value that
                     * starts with '-': "--username --host=x" sets two options. */
                    if (kind == DBK_MONGO && v[0] == '-' && v[1]) { p = save; val = ""; vrs = vre = rs; }
                    else { val = v; vt = t2; }
                }
                else val = "";
            }
            db_apply(&a, kind, o, val, voff, vrs, vre, vt);
            continue;
        }
        /* A positional word. */
        positional++;
        db_note_unsafe(&a, rs, re);
        switch (kind) {
        case DBK_MYSQL:
            if (!db_plain_name(w)) db_raise(&a, CMD_SENSITIVE, "a database name that is not plain");
            break;
        case DBK_PSQL:
            if (positional == 1) db_psql_dbname(&a, w);
            else if (!db_plain_name(w)) db_raise(&a, CMD_SENSITIVE, "a user name that is not plain");
            break;
        case DBK_SQLITE:
            if (positional == 1) {
                if (!db_plain_name(w) && strcmp(w, ":memory:") != 0)
                    db_raise(&a, CMD_SENSITIVE, "a database file name that is not plain");
            } else {
                DbOpt stmt = { "(statement)", OP_STMT };
                db_apply(&a, kind, &stmt, w, 0, rs, re, 0);
            }
            break;
        case DBK_REDIS:
            if (positional == 1) { db_copy(verb, sizeof verb, w); have_verb = 1; }
            else {
                if (positional == 2) db_copy(sub, sizeof sub, w);
                if (positional == 3) db_copy(sub2, sizeof sub2, w);
                if (positional >= 4 && tok_eq_ci(verb, strlen(verb), "config") &&
                    tok_eq_ci(sub, strlen(sub), "get") && db_redis_cfg_secret(w))
                    sens_note("reads credentials");
                if (!db_redis_plain_arg(w)) db_raise(&a, CMD_SENSITIVE, "an argument that is not plain");
            }
            break;
        case DBK_MONGO: {
            size_t wl = strlen(w);
            if (positional > 1 || (wl > 3 && strcmp(w + wl - 3, ".js") == 0))
                db_raise(&a, CMD_WRITE, "runs a script file");   /* every word after the first */
            else if (!db_plain_name(w) || strchr(w, '/') || strchr(w, ':') || strchr(w, '.')) {
                db_raise(&a, CMD_SENSITIVE, "connects to another host");
            }
            break;
        }
        }
    }
    if (kind == DBK_REDIS && have_verb) {
        const char *rw = "";
        CmdSafetyLevel l = db_redis_level(verb, sub, sub2, &rw);
        a.n_stmt++;
        db_raise(&a, l, rw);
    }
    if (a.trunc) db_raise(&a, CMD_WRITE, "arguments too long to check");
    if (a.n_stmt > 1)
        db_raise(&a, CMD_WRITE, kind == DBK_MONGO ? "more than one script" : "more than one SQL statement");
    if (a.n_stmt == 0 && !a.have_help && !a.have_mode)
        db_raise(&a, CMD_SENSITIVE, "opens a session or reads statements from stdin");
    *why = a.why;
    return a.level;
}
