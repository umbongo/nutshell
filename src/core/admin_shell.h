#ifndef NUTSHELL_ADMIN_SHELL_H
#define NUTSHELL_ADMIN_SHELL_H

/* A local shell run as administrator: the portable half.
 *
 * Windows cannot raise a running process, so Nutshell starts its own exe once
 * more with ShellExecuteEx("runas"): the helper. The helper owns the
 * pseudo-console and the shell; the tab talks to it over one named pipe. This
 * file is what both ends agree on: the helper's command line and the frames
 * on the pipe. Both Win32 ends are in src/ui/admin_pty.c.
 *
 * See docs/superpowers/specs/2026-12-26-admin-local-shell-design.md.
 */

#include <stddef.h>
#include <stdint.h>

/* ---- the helper's command line ------------------------------------------ */

#define ADMIN_SHELL_FLAG     "--admin-shell"
#define ADMIN_PIPE_ID_LEN    ((size_t)32)      /* 128 random bits, lower-case hex */
#define ADMIN_SHELL_CMD_MAX  ((size_t)1024)    /* Profile.shell */
#define ADMIN_PIPE_PREFIX    "\\\\.\\pipe\\nutshell-admin-"

typedef struct {
    char          id[ADMIN_PIPE_ID_LEN + 1];   /* the pipe's name after the prefix */
    unsigned long server_pid;                  /* the Nutshell that asked */
    int           cols, rows;
    char          shell[ADMIN_SHELL_CMD_MAX];  /* the resolved command: a full path first */
} AdminShellArgs;

/* 1 when argv[1] is ADMIN_SHELL_FLAG: this process is the helper. */
int admin_shell_is_helper(int argc, char **argv);

/* 1 when `cmd` starts with a full path ("C:\..." or "\\server\...", quoted or not).
 * The tab finds the shell, so Windows's prompt shows the program that will be
 * raised and the raised process never searches for one. */
int admin_shell_cmd_is_absolute(const char *cmd);

/* Put a resolved command in a->shell with its program in quotes, so the helper
 * cannot split it anywhere else: LocalShellSpec leaves out quotes that Windows
 * would not need. `exe` is the program, `command` the whole line. Returns 1, or
 * 0 (a->shell emptied) when it is not a full path or does not fit. */
int admin_shell_set_command(AdminShellArgs *a, const char *exe, const char *command);

/* The arguments after the exe's own name, quoted so CommandLineToArgvW gives
 * them back exactly. Returns 1, or 0 (out emptied) when an argument is bad or
 * the text does not fit. */
int admin_shell_args_build(const AdminShellArgs *a, char *out, size_t cap);

/* The reverse, from a UTF-8 argv. Strict: anything unexpected returns 0. */
int admin_shell_args_parse(int argc, char **argv, AdminShellArgs *out);

/* One argument quoted by the CommandLineToArgvW rules (always in quotes).
 * Returns the length, or 0 when it does not fit. */
size_t admin_shell_quote_arg(const char *in, char *out, size_t cap);

/* ---- the frames ---------------------------------------------------------- */

/* [type: 1 byte][length: 4 bytes, little endian][length bytes] */
#define ADMIN_FRAME_HEAD ((size_t)5)
#define ADMIN_FRAME_MAX  ((size_t)16384)       /* the largest payload */

typedef enum {
    /* tab to helper */
    ADMIN_FRAME_INPUT  = 1,     /* bytes for the shell */
    ADMIN_FRAME_RESIZE = 2,     /* two 16-bit numbers: columns, rows */
    /* helper to tab */
    ADMIN_FRAME_READY  = 16,    /* empty: the shell is running */
    ADMIN_FRAME_OUTPUT = 17,    /* bytes from the shell */
    ADMIN_FRAME_EXIT   = 18,    /* 32-bit exit code: the shell has ended */
    ADMIN_FRAME_ERROR  = 19     /* UTF-8 text: the shell could not start */
} AdminFrameType;

/* Write a frame's five header bytes. */
void admin_frame_head(unsigned char out[5], AdminFrameType type, size_t len);

void admin_put_u16(unsigned char *p, unsigned v);
void admin_put_u32(unsigned char *p, uint32_t v);
unsigned admin_get_u16(const unsigned char *p);
uint32_t admin_get_u32(const unsigned char *p);

/* Collects frames from a byte stream cut anywhere. Zero it to start. About
 * 16 KB: keep it on the heap. */
typedef struct {
    unsigned char head[5];
    size_t        head_len;
    size_t        want, got;
    int           bad;
    unsigned char body[16384 + 1];             /* + a NUL after the payload */
} AdminFrameDec;

/* Take bytes from *p (advancing *p and *n) until one frame is whole.
 * 1: a frame, its type and payload in *type, *body, *len (valid until the next
 * call; body is NUL terminated). 0: more bytes are needed. -1: the stream is
 * broken (a length over ADMIN_FRAME_MAX or an unknown type), for good. */
int admin_frame_next(AdminFrameDec *d, const unsigned char **p, size_t *n,
                     int *type, const unsigned char **body, size_t *len);

#endif
