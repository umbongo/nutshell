#ifndef NUTSHELL_ADMIN_PTY_H
#define NUTSHELL_ADMIN_PTY_H

#ifdef _WIN32

/* A local shell run as administrator: the Win32 half, both ends of it.
 *
 * The tab's end (AdminPty) starts this same exe raised and talks to it over a
 * named pipe; the helper's end (admin_helper_run) owns the pseudo-console. The
 * frames and the helper's command line are in src/core/admin_shell.c.
 *
 * See docs/superpowers/specs/2026-12-26-admin-local-shell-design.md.
 */

#include <windows.h>
#include "session_io.h"
#include <stddef.h>

typedef struct AdminPty AdminPty;

/* Starts `exe` with `args` raised, without a window. Runs on a thread of its
 * own and may block for as long as Windows asks for permission. Returns 1 with
 * the new process in *process (the caller closes it), or 0 with GetLastError()'s
 * value in *err. A test gives its own, which does not raise. */
typedef int (*AdminLaunchFn)(HWND owner, const WCHAR *exe, const WCHAR *args,
                             HANDLE *process, DWORD *err);

typedef struct {
    HWND          owner;       /* the window the permission prompt belongs to */
    const char   *shell;       /* Profile.shell; "" = automatic */
    int           cols, rows;
    unsigned      log_id;
    AdminLaunchFn launch;      /* NULL: ShellExecuteEx("runas") */
    DWORD         wait_ms;     /* permission given to shell running; 0 = 20 s */
} AdminPtyOpts;

typedef enum {
    ADMIN_PTY_STARTING = 0,    /* asking, or the helper is starting */
    ADMIN_PTY_READY,           /* the shell runs (and later: has ended) */
    ADMIN_PTY_FAILED           /* it never started: admin_pty_error() says why */
} AdminPtyState;

/* Begin. Returns at once; follow admin_pty_state(). NULL when the shell cannot
 * be found or a resource is missing, with a sentence for the user in err:
 * Windows has not asked for anything then. */
AdminPty *admin_pty_start(const AdminPtyOpts *o, char *err, size_t err_size);

AdminPtyState admin_pty_state(AdminPty *p);

/* A sentence for the user. Valid once FAILED, until admin_pty_close(). */
const char *admin_pty_error(const AdminPty *p);

/* What the helper started, once READY: local_shell_spec_name()'s text and the
 * LocalShellPlatformLock (anything unknown reads as the strict one). */
const char *admin_pty_shell_name(const AdminPty *p);
int         admin_pty_platform_lock(const AdminPty *p);

/* The transport, kind SESSION_LOCAL. Publish it once READY; its close() is
 * admin_pty_close(). poll() returns -2 when the shell or the helper has ended
 * and everything it wrote was shown. */
SessionIo session_io_admin(AdminPty *p);

/* Let go, in any state. Never waits: the helper closes the shell when the pipe
 * goes, and a prompt still on the screen leads to nothing. */
void admin_pty_close(void *ctx);

/* Threads still running, for the exit: one can be waiting for the prompt. */
int admin_pty_live_count(void);

/* 1 when this process already has administrator rights. */
int admin_is_elevated(void);

/* The helper: the whole life of `nutshell.exe --admin-shell ...`, called when
 * admin_shell_is_helper() says so. Returns the process's exit code. */
int admin_helper_run(int argc, char **argv);

#endif /* _WIN32 */
#endif /* NUTSHELL_ADMIN_PTY_H */
