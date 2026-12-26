/* admin_shell.c -- see admin_shell.h. */

#include "admin_shell.h"
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int admin_shell_is_helper(int argc, char **argv)
{
    return argc >= 2 && argv && argv[1] && strcmp(argv[1], ADMIN_SHELL_FLAG) == 0;
}

static int id_ok(const char *id)
{
    size_t n = 0;
    for (; id[n]; n++) {
        const char c = id[n];
        if (n >= ADMIN_PIPE_ID_LEN) return 0;
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return 0;
    }
    return n == ADMIN_PIPE_ID_LEN;
}

static int size_ok(long v) { return v >= 1 && v <= 0x7FFF; }

size_t admin_shell_quote_arg(const char *in, char *out, size_t cap)
{
    if (!out || cap == 0u) return 0;
    out[0] = '\0';
    if (!in) return 0;
    size_t pos = 0, slashes = 0;
    /* Every step below writes at most two bytes, and two are kept back for
     * the closing quote and the NUL. */
#define PUT(c) do { if (pos + 2u >= cap) { out[0] = '\0'; return 0; } \
                    out[pos++] = (char)(c); } while (0)
    if (cap < 3u) return 0;
    out[pos++] = '"';
    for (const char *p = in; *p; p++) {
        if (*p == '\\') {
            slashes++;
            PUT('\\');
            continue;
        }
        if (*p == '"') {
            /* The backslashes before a quote are doubled, then the quote is
             * escaped. */
            for (; slashes > 0u; slashes--) PUT('\\');
            PUT('\\');
        }
        slashes = 0;
        PUT(*p);
    }
    for (; slashes > 0u; slashes--) PUT('\\');   /* before the closing quote */
#undef PUT
    out[pos++] = '"';
    out[pos] = '\0';
    return pos;
}

int admin_shell_cmd_is_absolute(const char *cmd)
{
    if (!cmd) return 0;
    if (cmd[0] == '"') cmd++;
    const int letter = (cmd[0] >= 'A' && cmd[0] <= 'Z') || (cmd[0] >= 'a' && cmd[0] <= 'z');
    if (letter && cmd[1] == ':') return cmd[2] == '\\' || cmd[2] == '/';
    return cmd[0] == '\\' && cmd[1] == '\\' && cmd[2] != '\0';
}

int admin_shell_set_command(AdminShellArgs *a, const char *exe, const char *command)
{
    if (!a) return 0;
    a->shell[0] = '\0';
    if (!exe || !command) return 0;
    while (*command == ' ') command++;
    int n = -1;
    if (command[0] == '"') {
        n = snprintf(a->shell, sizeof(a->shell), "%s", command);
    } else {
        const size_t len = strlen(exe);
        if (len > 0u && strncmp(command, exe, len) == 0 &&
            (command[len] == '\0' || command[len] == ' '))
            n = snprintf(a->shell, sizeof(a->shell), "\"%s\"%s", exe, command + len);
    }
    if (n > 0 && (size_t)n < sizeof(a->shell) && admin_shell_cmd_is_absolute(a->shell)) return 1;
    a->shell[0] = '\0';
    return 0;
}

int admin_shell_args_build(const AdminShellArgs *a, char *out, size_t cap)
{
    if (!out || cap == 0u) return 0;
    out[0] = '\0';
    if (!a || !id_ok(a->id) || a->server_pid == 0ul ||
        !size_ok(a->cols) || !size_ok(a->rows) || !admin_shell_cmd_is_absolute(a->shell))
        return 0;
    int n = snprintf(out, cap, ADMIN_SHELL_FLAG " %s %lu %d %d ", a->id,
                     a->server_pid, a->cols, a->rows);
    if (n < 0 || (size_t)n >= cap ||
        admin_shell_quote_arg(a->shell, out + n, cap - (size_t)n) == 0u) {
        out[0] = '\0';
        return 0;
    }
    return 1;
}

/* A plain decimal number, nothing before or after it. */
static int parse_num(const char *s, unsigned long max, unsigned long *out)
{
    if (!s || s[0] < '0' || s[0] > '9') return 0;
    char *end = NULL;
    errno = 0;
    const unsigned long v = strtoul(s, &end, 10);
    if (errno != 0 || !end || *end != '\0' || v == 0ul || v > max) return 0;
    *out = v;
    return 1;
}

int admin_shell_args_parse(int argc, char **argv, AdminShellArgs *out)
{
    if (!out) return 0;
    memset(out, 0, sizeof(*out));
    if (argc != 7 || !admin_shell_is_helper(argc, argv)) return 0;
    for (int i = 2; i < argc; i++)
        if (!argv[i]) return 0;
    unsigned long pid = 0, cols = 0, rows = 0;
    if (!id_ok(argv[2]) || !parse_num(argv[3], 0xFFFFFFFFul, &pid) ||
        !parse_num(argv[4], 0x7FFFul, &cols) ||
        !parse_num(argv[5], 0x7FFFul, &rows) ||
        strlen(argv[6]) >= sizeof(out->shell) || !admin_shell_cmd_is_absolute(argv[6]))
        return 0;
    (void)snprintf(out->id, sizeof(out->id), "%s", argv[2]);
    (void)snprintf(out->shell, sizeof(out->shell), "%s", argv[6]);
    out->server_pid = pid;
    out->cols = (int)cols;
    out->rows = (int)rows;
    return 1;
}

/* ---- frames -------------------------------------------------------------- */

void admin_put_u16(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)(v & 0xFFu);
    p[1] = (unsigned char)((v >> 8) & 0xFFu);
}

void admin_put_u32(unsigned char *p, uint32_t v)
{
    for (int i = 0; i < 4; i++) p[i] = (unsigned char)((v >> (8 * i)) & 0xFFu);
}

unsigned admin_get_u16(const unsigned char *p)
{
    return (unsigned)p[0] | ((unsigned)p[1] << 8);
}

uint32_t admin_get_u32(const unsigned char *p)
{
    uint32_t v = 0;
    for (int i = 0; i < 4; i++) v |= (uint32_t)p[i] << (8 * i);
    return v;
}

void admin_frame_head(unsigned char out[5], AdminFrameType type, size_t len)
{
    out[0] = (unsigned char)type;
    admin_put_u32(out + 1, (uint32_t)len);
}

static int type_ok(int t)
{
    switch (t) {
    case ADMIN_FRAME_INPUT: case ADMIN_FRAME_RESIZE: case ADMIN_FRAME_READY:
    case ADMIN_FRAME_OUTPUT: case ADMIN_FRAME_EXIT: case ADMIN_FRAME_ERROR:
        return 1;
    default:
        return 0;
    }
}

int admin_frame_next(AdminFrameDec *d, const unsigned char **p, size_t *n,
                     int *type, const unsigned char **body, size_t *len)
{
    if (!d || !p || !n || d->bad) return -1;
    while (d->head_len < ADMIN_FRAME_HEAD) {
        if (*n == 0u) return 0;
        d->head[d->head_len++] = *(*p)++;
        (*n)--;
        if (d->head_len == ADMIN_FRAME_HEAD) {
            const uint32_t want = admin_get_u32(d->head + 1);
            if (!type_ok(d->head[0]) || want > ADMIN_FRAME_MAX) {
                d->bad = 1;
                return -1;
            }
            d->want = want;
            d->got = 0;
        }
    }
    size_t take = d->want - d->got;
    if (take > *n) take = *n;
    if (take > 0u) {
        memcpy(d->body + d->got, *p, take);
        d->got += take;
        *p += take;
        *n -= take;
    }
    if (d->got < d->want) return 0;
    d->body[d->got] = '\0';
    d->head_len = 0;                 /* the next call starts a new frame */
    *type = d->head[0];
    *body = d->body;
    *len = d->got;
    return 1;
}
