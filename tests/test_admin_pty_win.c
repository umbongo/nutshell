/* tests/test_admin_pty_win.c -- an administrator shell end to end, without the
 * permission prompt: the launch is replaced by one that starts this harness as
 * the helper with ordinary rights. Everything else is the real thing: the
 * pipe, its checks, the pseudo-console, the shell. Built only by
 * `make wintest`. */

#ifdef _WIN32

#include <windows.h>
#include <aclapi.h>
#include "test_framework.h"
#include "admin_pty.h"
#include "admin_shell.h"
#include "local_pty.h"
#include "local_shell.h"
#include "term.h"
#include "term_extract.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* What the next launch does, and what it saw. */
static HANDLE g_helper;          /* a second handle to the helper */
static WCHAR  g_args[4096];
static int    g_stranger;        /* get on the pipe before the helper does */
static int    g_open_pipe;       /* what the stranger found was not locked down */
static int    g_copy;            /* start a copy of the exe instead */
static int    g_wrong_pid;       /* tell the helper another Nutshell asked */
static DWORD  g_refuse;          /* fail with this error */

static void reset_launch(void)
{
    if (g_helper) CloseHandle(g_helper);
    g_helper = NULL;
    g_args[0] = L'\0';
    g_stranger = g_wrong_pid = g_copy = g_open_pipe = 0;
    g_refuse = 0;
}

static DWORD WINAPI stranger_thread(LPVOID param)
{
    HANDLE h = (HANDLE)param;
    Sleep(1500);
    CloseHandle(h);
    return 0;
}

/* Only this user and Administrators may open the pipe, and nobody can stand
 * beside it with a second one of the same name. */
static int pipe_locked_down(HANDLE client, const WCHAR *name)
{
    PACL acl = NULL;
    PSECURITY_DESCRIPTOR sd = NULL;
    int ok = 0;
    if (GetSecurityInfo(client, SE_KERNEL_OBJECT, DACL_SECURITY_INFORMATION, NULL, NULL,
                        &acl, NULL, &sd) == ERROR_SUCCESS && acl && acl->AceCount == 2u) {
        BYTE admins[SECURITY_MAX_SID_SIZE], everyone[SECURITY_MAX_SID_SIZE];
        DWORD n = (DWORD)sizeof(admins), m = (DWORD)sizeof(everyone);
        ACCESS_ALLOWED_ACE *a = NULL, *b = NULL;
        ok = CreateWellKnownSid(WinBuiltinAdministratorsSid, NULL, admins, &n) &&
             CreateWellKnownSid(WinWorldSid, NULL, everyone, &m) &&
             GetAce(acl, 0, (LPVOID *)&a) && GetAce(acl, 1, (LPVOID *)&b) &&
             EqualSid((PSID)&a->SidStart, admins) && !EqualSid((PSID)&b->SidStart, everyone);
    }
    if (sd) LocalFree(sd);
    const HANDLE second = CreateNamedPipeW(name, PIPE_ACCESS_DUPLEX, PIPE_TYPE_BYTE, 2,
                                           512, 512, 0, NULL);
    if (second != INVALID_HANDLE_VALUE) { CloseHandle(second); ok = 0; }
    return ok;
}

static void copy_name(WCHAR *out, size_t cap, const WCHAR *exe)
{
    _snwprintf(out, cap, L"%ls.other.exe", exe);
    out[cap - 1u] = L'\0';
}

static int launch_plain(HWND owner, const WCHAR *exe, const WCHAR *args,
                        HANDLE *process, DWORD *err)
{
    (void)owner;
    if (g_refuse) { *err = g_refuse; return 0; }
    wcsncpy(g_args, args, 4095u);
    WCHAR cmd[8192];
    WCHAR id[64] = L"", rest[4096] = L"";
    unsigned long pid = 0;
    if (swscanf(args, L"--admin-shell %63ls %lu %4095l[^\n]", id, &pid, rest) != 3) {
        *err = ERROR_INVALID_PARAMETER;
        return 0;
    }
    if (g_stranger) {
        WCHAR name[128];
        _snwprintf(name, 128, L"\\\\.\\pipe\\nutshell-admin-%ls", id);
        HANDLE h = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (h == INVALID_HANDLE_VALUE) { *err = GetLastError(); return 0; }
        g_open_pipe = !pipe_locked_down(h, name);
        {
            HANDLE t = CreateThread(NULL, 0, stranger_thread, h, 0, NULL);
            if (t) CloseHandle(t);
        }
    }
    WCHAR other[1024];
    if (g_copy) {
        copy_name(other, 1024u, exe);
        if (!CopyFileW(exe, other, FALSE)) { *err = GetLastError(); return 0; }
        exe = other;
    }
    if (g_wrong_pid) pid = 4ul;    /* the System process */
    _snwprintf(cmd, 8192, L"\"%ls\" --admin-shell %ls %lu %ls", exe, id, pid, rest);
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    if (!CreateProcessW(exe, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        *err = GetLastError();
        return 0;
    }
    CloseHandle(pi.hThread);
    (void)DuplicateHandle(GetCurrentProcess(), pi.hProcess, GetCurrentProcess(), &g_helper,
                          0, FALSE, DUPLICATE_SAME_ACCESS);
    *process = pi.hProcess;
    return 1;
}

static AdminPty *start(const char *shell, char *err, size_t cap)
{
    const AdminPtyOpts o = { .shell = shell, .cols = 100, .rows = 30, .launch = launch_plain };
    return admin_pty_start(&o, err, cap);
}

/* Wait for a state other than STARTING. */
static AdminPtyState settle(AdminPty *p, DWORD ms)
{
    const DWORD t0 = GetTickCount();
    while (admin_pty_state(p) == ADMIN_PTY_STARTING && GetTickCount() - t0 < ms) Sleep(10);
    return admin_pty_state(p);
}

/* Poll until the screen holds `want` (NULL: until the end). 1 on success. */
static int poll_until(SessionIo *io, Terminal *term, const char *want, DWORD ms)
{
    static char screen[65536];
    const DWORD t0 = GetTickCount();
    while (GetTickCount() - t0 < ms) {
        const int rc = io->poll(io->ctx, term, NULL);
        if (want) {
            screen[0] = '\0';
            (void)term_extract_last_n(term, 200, screen, sizeof(screen));
            if (strstr(screen, want)) return 1;
        }
        if (rc == -2) return want == NULL;
        if (rc == 0) Sleep(10);
    }
    printf("  screen when the wait ended:\n%s\n", screen);
    return 0;
}

static int say(SessionIo *io, const char *text)
{
    return io->write(io->ctx, text, strlen(text)) == (int)strlen(text);
}

int test_admin_pty_win_runs_a_shell(void)
{
    TEST_BEGIN();
    reset_launch();
    char err[512];
    AdminPty *p = start("C:\\Windows\\System32\\cmd.exe", err, sizeof(err));
    ASSERT_NOT_NULL(p);
    if (!p) { printf("  %s\n", err); TEST_END(); }
    ASSERT_EQ((int)settle(p, 15000u), (int)ADMIN_PTY_READY);
    /* The prompt's details show what will run. */
    ASSERT_TRUE(wcsstr(g_args, L"C:\\Windows\\System32\\cmd.exe\\\"") != NULL);
    if (admin_pty_state(p) == ADMIN_PTY_READY) {
        Terminal *term = term_init(30, 100, 500);
        SessionIo io = session_io_admin(p);
        ASSERT_EQ((int)io.kind, (int)SESSION_LOCAL);
        ASSERT_TRUE(local_pty_from_io(&io) == NULL);
        ASSERT_EQ(admin_pty_platform_lock(p), (int)LOCAL_SHELL_LOCK_STRICT);
        ASSERT_STR_EQ(admin_pty_shell_name(p), "cmd");
        /* The answer is not in what is typed. */
        ASSERT_TRUE(say(&io, "set /a 6*7+1000\r"));
        ASSERT_TRUE(poll_until(&io, term, "1042", 10000u));
        /* A new size reaches the console. */
        ASSERT_EQ(io.resize(io.ctx, 77, 21), 0);
        ASSERT_EQ(session_io_live_conn(&io), io.conn);
        ASSERT_TRUE(say(&io, "cls & mode con\r"));
        ASSERT_TRUE(poll_until(&io, term, "77", 10000u));
        /* More than one frame, and more than the pipe holds, arrives whole. */
        ASSERT_TRUE(say(&io, "cls & (for /l %i in (1,1,6000) do @echo line %i of a long listing) & echo do^ne\r"));
        ASSERT_TRUE(poll_until(&io, term, "line 6000 of a long listing", 60000u));
        ASSERT_TRUE(poll_until(&io, term, "done", 10000u));
        /* The shell ends: what it said last is shown, then the end. */
        ASSERT_TRUE(say(&io, "cls & echo good^bye & exit 5\r"));
        ASSERT_TRUE(poll_until(&io, term, "goodbye", 10000u));
        ASSERT_TRUE(poll_until(&io, term, NULL, 10000u));
        ASSERT_EQ(io.write(io.ctx, "x", 1u), -1);
        ASSERT_EQ(session_io_live_conn(&io), 0u);
        ASSERT_EQ((int)WaitForSingleObject(g_helper, 5000u), (int)WAIT_OBJECT_0);
        term_free(term);
    } else {
        printf("  %s\n", admin_pty_error(p));
    }
    admin_pty_close(p);
    reset_launch();
    TEST_END();
}

/* The helper clears an inherited "ignore Ctrl+C" for its shell, as an ordinary
 * local shell's Nutshell does. */
int test_admin_pty_win_ctrl_c_works_when_inherited_ignored(void)
{
    TEST_BEGIN();
    reset_launch();
    char err[512];
    ASSERT_TRUE(SetConsoleCtrlHandler(NULL, TRUE));
    AdminPty *p = start("C:\\Windows\\System32\\cmd.exe /q", err, sizeof(err));
    const int state = p ? (int)settle(p, 15000u) : -1;
    (void)SetConsoleCtrlHandler(NULL, FALSE);
    ASSERT_EQ(state, (int)ADMIN_PTY_READY);
    if (state == (int)ADMIN_PTY_READY) {
        Terminal *term = term_init(30, 100, 500);
        SessionIo io = session_io_admin(p);
        /* Neither sum is in what is typed. */
        ASSERT_TRUE(say(&io, "set /a 2000+1 & ping -n 30 127.0.0.1 >nul\r"));
        ASSERT_TRUE(poll_until(&io, term, "2001", 10000u));
        Sleep(1000);
        ASSERT_TRUE(say(&io, "\x03"));
        Sleep(500);
        ASSERT_TRUE(say(&io, "set /a 6*7+1000\r"));
        ASSERT_TRUE(poll_until(&io, term, "1042", 8000u));
        term_free(term);
    }
    if (p) admin_pty_close(p);
    reset_launch();
    TEST_END();
}

int test_admin_pty_win_close_ends_the_helper(void)
{
    TEST_BEGIN();
    reset_launch();
    char err[512];
    AdminPty *p = start("C:\\Windows\\System32\\cmd.exe", err, sizeof(err));
    ASSERT_NOT_NULL(p);
    if (!p) { TEST_END(); }
    ASSERT_EQ((int)settle(p, 15000u), (int)ADMIN_PTY_READY);
    const DWORD t0 = GetTickCount();
    admin_pty_close(p);
    ASSERT_TRUE(GetTickCount() - t0 < 200u);      /* the UI thread calls it */
    ASSERT_NOT_NULL(g_helper);
    ASSERT_EQ((int)WaitForSingleObject(g_helper, 5000u), (int)WAIT_OBJECT_0);
    for (int i = 0; i < 200 && admin_pty_live_count() > 0; i++) Sleep(10);
    ASSERT_EQ(admin_pty_live_count(), 0);
    reset_launch();
    TEST_END();
}

int test_admin_pty_win_refused(void)
{
    TEST_BEGIN();
    reset_launch();
    char err[512];
    g_refuse = ERROR_CANCELLED;
    AdminPty *p = start("", err, sizeof(err));
    ASSERT_NOT_NULL(p);
    if (!p) { TEST_END(); }
    ASSERT_EQ((int)settle(p, 5000u), (int)ADMIN_PTY_FAILED);
    ASSERT_STR_EQ(admin_pty_error(p), "Permission was not given, so the "
                                      "administrator shell was not started.");
    admin_pty_close(p);
    g_refuse = ERROR_ACCESS_DENIED;
    p = start("", err, sizeof(err));
    ASSERT_NOT_NULL(p);
    if (!p) { TEST_END(); }
    ASSERT_EQ((int)settle(p, 5000u), (int)ADMIN_PTY_FAILED);
    ASSERT_STR_EQ(admin_pty_error(p),
                  "Windows could not start the administrator shell (error 5).");
    admin_pty_close(p);
    reset_launch();
    TEST_END();
}

/* A shell that is not there is said at once: no launch, so no prompt. */
int test_admin_pty_win_bad_shell_before_the_prompt(void)
{
    TEST_BEGIN();
    reset_launch();
    char err[512];
    AdminPty *p = start("no-such-shell-here.exe", err, sizeof(err));
    ASSERT_NULL(p);
    ASSERT_TRUE(err[0] != '\0');
    ASSERT_EQ((int)g_args[0], 0);
    if (p) admin_pty_close(p);
    TEST_END();
}

/* Someone else on the pipe first is sent off, and the helper still gets on. */
int test_admin_pty_win_stranger_is_sent_off(void)
{
    TEST_BEGIN();
    reset_launch();
    char err[512];
    g_stranger = 1;
    AdminPty *p = start("C:\\Windows\\System32\\cmd.exe", err, sizeof(err));
    ASSERT_NOT_NULL(p);
    if (!p) { TEST_END(); }
    ASSERT_EQ((int)settle(p, 15000u), (int)ADMIN_PTY_READY);
    ASSERT_EQ(g_open_pipe, 0);
    if (admin_pty_state(p) == ADMIN_PTY_FAILED) printf("  %s\n", admin_pty_error(p));
    admin_pty_close(p);
    if (g_helper) (void)WaitForSingleObject(g_helper, 5000u);
    reset_launch();
    TEST_END();
}

/* The helper talks only to the Nutshell on its command line. */
int test_admin_pty_win_helper_checks_the_tab(void)
{
    TEST_BEGIN();
    reset_launch();
    char err[512];
    g_wrong_pid = 1;
    AdminPty *p = start("C:\\Windows\\System32\\cmd.exe", err, sizeof(err));
    ASSERT_NOT_NULL(p);
    if (!p) { TEST_END(); }
    ASSERT_EQ((int)settle(p, 10000u), (int)ADMIN_PTY_FAILED);
    DWORD code = 0;
    ASSERT_EQ((int)WaitForSingleObject(g_helper, 5000u), (int)WAIT_OBJECT_0);
    ASSERT_TRUE(GetExitCodeProcess(g_helper, &code) && code == 1u);
    admin_pty_close(p);
    reset_launch();
    TEST_END();
}

/* ... and only when it is the same exe. */
int test_admin_pty_win_helper_refuses_another_exe(void)
{
    TEST_BEGIN();
    reset_launch();
    char err[512];
    g_copy = 1;
    AdminPty *p = start("C:\\Windows\\System32\\cmd.exe", err, sizeof(err));
    ASSERT_NOT_NULL(p);
    if (!p) { TEST_END(); }
    ASSERT_EQ((int)settle(p, 10000u), (int)ADMIN_PTY_FAILED);
    DWORD code = 0;
    ASSERT_NOT_NULL(g_helper);
    ASSERT_EQ((int)WaitForSingleObject(g_helper, 5000u), (int)WAIT_OBJECT_0);
    ASSERT_TRUE(GetExitCodeProcess(g_helper, &code) && code == 1u);
    admin_pty_close(p);
    WCHAR exe[900], other[1024];
    if (GetModuleFileNameW(NULL, exe, 900u) < 900u) {
        copy_name(other, 1024u, exe);
        (void)DeleteFileW(other);
    }
    reset_launch();
    TEST_END();
}

/* Automatic, and a bare name: the command line has the program's full path. */
int test_admin_pty_win_passes_the_full_path(void)
{
    TEST_BEGIN();
    const char *shells[] = { "", "cmd.exe /k rem x" };
    for (int i = 0; i < 2; i++) {
        reset_launch();
        char err[512];
        AdminPty *p = start(shells[i], err, sizeof(err));
        ASSERT_NOT_NULL(p);
        if (!p) { TEST_END(); }
        ASSERT_EQ((int)settle(p, 15000u), (int)ADMIN_PTY_READY);
        ASSERT_TRUE(wcsstr(g_args, L":\\") != NULL);
        ASSERT_TRUE(admin_pty_shell_name(p)[0] != '\0');
        if (i == 1) {
            ASSERT_TRUE(wcsstr(g_args, L"/k rem x") != NULL);
            ASSERT_STR_EQ(admin_pty_shell_name(p), "cmd");
        }
        admin_pty_close(p);
        if (g_helper) (void)WaitForSingleObject(g_helper, 5000u);
    }
    reset_launch();
    TEST_END();
}

/* Run `count` numbered lines and `exit` with nobody polling at first, then poll to the
 * end. Returns how many of the lines came, in order. */
static int lines_through(int count, int type_after_exit)
{
    char err[512], cmd[200];
    int seen = 0;
    reset_launch();
    AdminPty *p = start("C:\\Windows\\System32\\cmd.exe /q", err, sizeof(err));
    if (!p) return -1;
    FILE *log = tmpfile();
    if (log && settle(p, 15000u) == ADMIN_PTY_READY) {
        Terminal *term = term_init(30, 100, 500);
        SessionIo io = session_io_admin(p);
        (void)snprintf(cmd, sizeof(cmd),
                       "(for /l %%i in (1,1,%d) do @echo row %%i of many end) & exit\r", count);
        (void)say(&io, cmd);
        if (type_after_exit) {
            /* The rest fits in the pipe, so the helper is gone before it is read. */
            if (WaitForSingleObject(g_helper, 10000u) != WAIT_OBJECT_0) seen = -2;
            (void)say(&io, "x");
        } else {
            Sleep(1500);
        }
        const DWORD t0 = GetTickCount();
        while (GetTickCount() - t0 < 40000u) {
            const int rc = io.poll(io.ctx, term, log);
            if (rc == -2) break;
            if (rc == 0) Sleep(5);
        }
        rewind(log);
        char line[512];
        while (seen >= 0 && fgets(line, sizeof(line), log)) {
            const char *at = strstr(line, "row ");
            int n = 0;
            if (at && sscanf(at, "row %d of many end", &n) == 1 && n == seen + 1) seen = n;
        }
        term_free(term);
    }
    if (log) fclose(log);
    admin_pty_close(p);
    reset_launch();
    return seen;
}

/* A shell faster than the window waits for it; nothing is dropped. */
int test_admin_pty_win_keeps_every_line(void)
{
    TEST_BEGIN();
    ASSERT_EQ(lines_through(15000, 0), 15000);
    TEST_END();
}

/* A key pressed as the shell ends does not cost its last lines. */
int test_admin_pty_win_typing_at_the_end_keeps_the_tail(void)
{
    TEST_BEGIN();
    /* About 100 KB, 81 bytes a row: more than the tab takes in unread (64 KB, and 16
     * in hand), less than that and the pipe's 64 KB. */
    ASSERT_EQ(lines_through(1250, 1), 1250);
    TEST_END();
}

#endif
