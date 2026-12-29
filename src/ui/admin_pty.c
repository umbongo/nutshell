/* admin_pty.c -- see admin_pty.h. */

#ifdef _WIN32

#include "admin_pty.h"
#include "admin_shell.h"
#include "dlog.h"
#include "local_pty.h"
#include "local_shell.h"
#include "local_shell_probe.h"
#include "ns_random.h"
#include "pty_ring.h"
#include <objbase.h>
#include <sddl.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PIPE_BUF       65536u
#define START_WAIT_MS  20000u
#define QUEUE_MAX      ((size_t)4 * 1024 * 1024)   /* typed or pasted, not yet sent */
#define EXIT_QUIET_MS  100u   /* no output for this long after the shell ended */

/* ---- one end of the pipe: a read and a write at a time ------------------- */

typedef struct {
    HANDLE         pipe;
    OVERLAPPED     rd, wr;             /* manual-reset events in hEvent */
    int            reading, writing;
    DWORD          wr_len;
    unsigned char  rbuf[ADMIN_FRAME_MAX];
    unsigned char *wbuf;               /* what the pending write sends */
    AdminFrameDec  dec;
} Link;

static int link_init(Link *l)
{
    l->pipe = INVALID_HANDLE_VALUE;
    l->rd.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    l->wr.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    return l->rd.hEvent && l->wr.hEvent;
}

static void link_close(Link *l)
{
    if (l->pipe != INVALID_HANDLE_VALUE) {
        DWORD n = 0;
        /* The kernel may still write into the buffers: cancel, then wait. */
        (void)CancelIoEx(l->pipe, NULL);
        if (l->reading) (void)GetOverlappedResult(l->pipe, &l->rd, &n, TRUE);
        if (l->writing) (void)GetOverlappedResult(l->pipe, &l->wr, &n, TRUE);
        CloseHandle(l->pipe);
        l->pipe = INVALID_HANDLE_VALUE;
    }
    l->reading = l->writing = 0;
    if (l->rd.hEvent) CloseHandle(l->rd.hEvent);
    if (l->wr.hEvent) CloseHandle(l->wr.hEvent);
    l->rd.hEvent = l->wr.hEvent = NULL;
    if (l->wbuf) {
        SecureZeroMemory(l->wbuf, l->wr_len);
        free(l->wbuf);
        l->wbuf = NULL;
    }
    /* What was typed can be a password. */
    SecureZeroMemory(l->rbuf, sizeof(l->rbuf));
    SecureZeroMemory(&l->dec, sizeof(l->dec));
}

/* An overlapped call's own result: started (or already done) or failed. */
static int started(BOOL ok) { return ok || GetLastError() == ERROR_IO_PENDING; }

static int link_read(Link *l)
{
    if (l->reading) return 1;
    l->reading = started(ReadFile(l->pipe, l->rbuf, (DWORD)sizeof(l->rbuf), NULL, &l->rd));
    return l->reading;
}

/* Send `buf` (malloc'ed; the link frees it). Only when nothing is being sent. */
static int link_write(Link *l, unsigned char *buf, size_t len)
{
    l->wbuf = buf;
    l->wr_len = (DWORD)len;
    l->writing = started(WriteFile(l->pipe, buf, l->wr_len, NULL, &l->wr));
    return l->writing;
}

/* Collect a finished read or write: 1 done, 0 still going, -1 the pipe is gone. */
static int link_read_done(Link *l, DWORD *got)
{
    if (!l->reading) return 0;
    if (!GetOverlappedResult(l->pipe, &l->rd, got, FALSE)) {
        if (GetLastError() == ERROR_IO_INCOMPLETE) return 0;
        l->reading = 0;
        return -1;
    }
    l->reading = 0;
    return *got > 0u ? 1 : -1;
}

static int link_write_done(Link *l)
{
    DWORD n = 0;
    if (!l->writing) return 0;
    if (!GetOverlappedResult(l->pipe, &l->wr, &n, FALSE)) {
        if (GetLastError() == ERROR_IO_INCOMPLETE) return 0;
        l->writing = 0;
        return -1;
    }
    l->writing = 0;
    const int whole = n == l->wr_len;
    SecureZeroMemory(l->wbuf, l->wr_len);
    free(l->wbuf);
    l->wbuf = NULL;
    return whole ? 1 : -1;
}

static int link_send(Link *l, AdminFrameType type, const void *data, size_t len)
{
    unsigned char *b = (unsigned char *)malloc(ADMIN_FRAME_HEAD + len);
    if (!b) return 0;
    admin_frame_head(b, type, len);
    if (len > 0u) memcpy(b + ADMIN_FRAME_HEAD, data, len);
    return link_write(l, b, ADMIN_FRAME_HEAD + len);
}

static void pipe_name(WCHAR *out, size_t cap, const char *id)
{
    char name[128];
    (void)snprintf(name, sizeof(name), ADMIN_PIPE_PREFIX "%s", id);
    if (MultiByteToWideChar(CP_UTF8, 0, name, -1, out, (int)cap) <= 0) out[0] = L'\0';
}

/* ---- the tab's end ------------------------------------------------------- */

struct AdminPty {
    volatile LONG refs;           /* the tab and the thread */
    volatile LONG state;          /* AdminPtyState */
    unsigned      log_id;
    HWND          owner;
    AdminLaunchFn launch;
    DWORD         wait_ms;
    AdminShellArgs args;

    HANDLE        stop;           /* manual: the tab let go */
    HANDLE        wake;           /* auto: something to send */
    HANDLE        room;           /* auto: poll() took bytes out of the ring */

    CRITICAL_SECTION cs;          /* guards the ring and the queue */
    PtyRing       ring;
    unsigned char *q;             /* whole frames for the helper */
    size_t        q_len, q_cap;
    int           over;           /* nothing more will come: under cs */

    /* Written by the thread before it changes state, read after. */
    char          error[512];
    char          shell_name[32];
    int           lock;

    Link          link;           /* the thread's */
    int           deaf;           /* the thread's: a send failed; read what is left */
};

static volatile LONG g_live_threads;

int admin_pty_live_count(void)
{
    return (int)InterlockedCompareExchange(&g_live_threads, 0, 0);
}

static void release(AdminPty *p)
{
    if (InterlockedDecrement(&p->refs) > 0) return;
    link_close(&p->link);
    if (p->stop) CloseHandle(p->stop);
    if (p->wake) CloseHandle(p->wake);
    if (p->room) CloseHandle(p->room);
    if (p->q) { SecureZeroMemory(p->q, p->q_cap); free(p->q); }
    pty_ring_free(&p->ring);
    DeleteCriticalSection(&p->cs);
    free(p);
}

static int stopped(const AdminPty *p)
{
    return WaitForSingleObject(p->stop, 0) == WAIT_OBJECT_0;
}

/* The shell never started. The first reason stands. */
static void fail(AdminPty *p, const char *text)
{
    if (admin_pty_state(p) != ADMIN_PTY_STARTING) return;
    (void)snprintf(p->error, sizeof(p->error), "%s", text);
    DLOG(DLOG_SHELL, DLOG_WARN, p->log_id, "admin.start_failed", "reason=%s", p->error);
    InterlockedExchange(&p->state, ADMIN_PTY_FAILED);
}

static void fail_code(AdminPty *p, const char *text, DWORD code)
{
    char buf[256];
    (void)snprintf(buf, sizeof(buf), "%s (error %lu).", text, (unsigned long)code);
    fail(p, buf);
}

/* The current user's SID as text, for the pipe's ACL. LocalFree() it. */
static WCHAR *user_sid(void)
{
    HANDLE tok = NULL;
    WCHAR *text = NULL;
    union { TOKEN_USER u; unsigned char b[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE]; } info;
    DWORD n = 0;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return NULL;
    if (!GetTokenInformation(tok, TokenUser, &info, (DWORD)sizeof(info), &n) ||
        !ConvertSidToStringSidW(info.u.User.Sid, &text))
        text = NULL;
    CloseHandle(tok);
    return text;
}

/* The pipe the helper will connect to: this user and Administrators (the
 * prompt can be answered with another account), this PC, one client. */
static HANDLE make_pipe(const char *id)
{
    HANDLE pipe = INVALID_HANDLE_VALUE;
    WCHAR *sid = user_sid();
    if (!sid) return pipe;
    WCHAR sddl[320];
    lstrcpyW(sddl, L"D:P(A;;GA;;;BA)(A;;GA;;;");
    if (lstrlenW(sid) < 200) {
        lstrcatW(sddl, sid);
        lstrcatW(sddl, L")");
        SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, FALSE };
        if (ConvertStringSecurityDescriptorToSecurityDescriptorW(
                sddl, SDDL_REVISION_1, &sa.lpSecurityDescriptor, NULL)) {
            WCHAR name[128];
            pipe_name(name, sizeof(name) / sizeof(name[0]), id);
            pipe = CreateNamedPipeW(name,
                PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
                1, PIPE_BUF, PIPE_BUF, 0, &sa);
            LocalFree(sa.lpSecurityDescriptor);
        }
    }
    LocalFree(sid);
    return pipe;
}

static int launch_runas(HWND owner, const WCHAR *exe, const WCHAR *args,
                        HANDLE *process, DWORD *err)
{
    WCHAR sys[MAX_PATH];
    const UINT n = GetSystemDirectoryW(sys, MAX_PATH);
    SHELLEXECUTEINFOW x;
    memset(&x, 0, sizeof(x));
    x.cbSize = sizeof(x);
    x.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    x.hwnd = owner;
    x.lpVerb = L"runas";
    x.lpFile = exe;
    x.lpParameters = args;
    x.lpDirectory = (n > 0u && n < MAX_PATH) ? sys : NULL;
    x.nShow = SW_HIDE;
    const HRESULT com = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const BOOL ok = ShellExecuteExW(&x);
    *err = ok ? 0u : GetLastError();
    if (SUCCEEDED(com)) CoUninitialize();
    *process = ok ? x.hProcess : NULL;
    return ok && x.hProcess;
}

#ifdef NS_ADMIN_SEAM
/* The harness exe only: no prompt can be answered by a test, so
 * NUTSHELL_ADMIN_SEAM=refuse answers No and any other value starts the helper
 * without raising it. */
static int launch_seam(HWND owner, const WCHAR *exe, const WCHAR *args,
                       HANDLE *process, DWORD *err)
{
    const char *how = getenv("NUTSHELL_ADMIN_SEAM");
    if (!how || !how[0]) return launch_runas(owner, exe, args, process, err);
    Sleep(1500);   /* the time a person takes, so the waiting state shows */
    if (strcmp(how, "refuse") == 0) { *err = ERROR_CANCELLED; return 0; }
    const size_t cap = wcslen(exe) + wcslen(args) + 4u;
    WCHAR *cmd = (WCHAR *)malloc(cap * sizeof(WCHAR));
    if (!cmd) { *err = ERROR_OUTOFMEMORY; return 0; }
    cmd[0] = L'"'; cmd[1] = L'\0';
    wcscat(cmd, exe); wcscat(cmd, L"\" "); wcscat(cmd, args);
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    const BOOL ok = CreateProcessW(exe, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi);
    *err = ok ? 0u : GetLastError();
    free(cmd);
    if (!ok) return 0;
    CloseHandle(pi.hThread);
    *process = pi.hProcess;
    return 1;
}
#define LAUNCH_DEFAULT launch_seam
#else
#define LAUNCH_DEFAULT launch_runas
#endif

/* Ask Windows and start the helper. NULL when it did not start. */
static HANDLE start_helper(AdminPty *p)
{
    /* Room for the longest path, and for a shell command that doubles when it
     * is quoted. */
    enum { EXE_MAX = 32768, ARGS_MAX = 2 * 1024 + 256 };
    char args[ARGS_MAX];
    WCHAR wargs[ARGS_MAX];
    HANDLE proc = NULL;
    DWORD err = 0;
    WCHAR *exe = (WCHAR *)malloc(EXE_MAX * sizeof(WCHAR));
    const DWORD n = exe ? GetModuleFileNameW(NULL, exe, EXE_MAX) : 0u;
    if (n == 0u || n >= EXE_MAX || !admin_shell_args_build(&p->args, args, sizeof(args)) ||
        MultiByteToWideChar(CP_UTF8, 0, args, -1, wargs, ARGS_MAX) <= 0) {
        fail(p, "Could not prepare the administrator shell.");
    } else if (!p->launch(p->owner, exe, wargs, &proc, &err)) {
        proc = NULL;
        if (err == ERROR_CANCELLED)
            fail(p, "Permission was not given, so the administrator "
                    "shell was not started.");
        else
            fail_code(p, "Windows could not start the administrator shell", err);
    }
    free(exe);
    return proc;
}

/* Wait until the helper, and nobody else, is on the pipe. */
static int wait_for_helper(AdminPty *p, HANDLE proc, ULONGLONG deadline)
{
    Link *l = &p->link;
    const DWORD want = GetProcessId(proc);
    while (want != 0u) {
        OVERLAPPED *ov = &l->rd;
        DWORD n = 0;
        (void)ResetEvent(ov->hEvent);
        const BOOL now = ConnectNamedPipe(l->pipe, ov);
        const DWORD e = now ? ERROR_SUCCESS : GetLastError();
        if (e == ERROR_IO_PENDING) {
            HANDLE h[3] = { p->stop, ov->hEvent, proc };
            const ULONGLONG t = GetTickCount64();
            const DWORD w = WaitForMultipleObjects(3, h, FALSE,
                                                   t < deadline ? (DWORD)(deadline - t) : 0u);
            if (w != WAIT_OBJECT_0 + 1u) {
                (void)CancelIoEx(l->pipe, ov);
                (void)GetOverlappedResult(l->pipe, ov, &n, TRUE);
                fail(p, w == WAIT_OBJECT_0 + 2u
                            ? "The administrator shell's helper ended before it connected."
                            : "The administrator shell did not start in time.");
                return 0;
            }
            if (!GetOverlappedResult(l->pipe, ov, &n, FALSE)) continue;
        } else if (e != ERROR_SUCCESS && e != ERROR_PIPE_CONNECTED && e != ERROR_NO_DATA) {
            fail_code(p, "The administrator shell could not connect", e);
            return 0;
        }
        ULONG pid = 0;
        if (e != ERROR_NO_DATA && GetNamedPipeClientProcessId(l->pipe, &pid) && pid == want)
            return 1;
        DLOG(DLOG_SHELL, DLOG_WARN, p->log_id, "admin.stranger", "pid=%lu helper=%lu",
             (unsigned long)pid, (unsigned long)want);
        (void)DisconnectNamedPipe(l->pipe);
        if (GetTickCount64() >= deadline || stopped(p)) break;
    }
    fail(p, "The administrator shell did not start.");
    return 0;
}

/* Output for the ring, waiting for room rather than dropping it. */
static int take_output(AdminPty *p, const unsigned char *data, size_t len)
{
    while (len > 0u) {
        EnterCriticalSection(&p->cs);
        size_t room = pty_ring_space(&p->ring);
        if (room > len) room = len;
        const size_t put = room > 0u ? pty_ring_push(&p->ring, data, room) : 0u;
        LeaveCriticalSection(&p->cs);
        data += put;
        len -= put;
        if (len > 0u) {
            HANDLE h[2] = { p->stop, p->room };
            if (WaitForMultipleObjects(2, h, FALSE, INFINITE) != WAIT_OBJECT_0 + 1u) return 0;
        }
    }
    return 1;
}

/* One frame from the helper. 0 ends the connection. */
static int take_frame(AdminPty *p, int type, const unsigned char *body, size_t len)
{
    const int starting = admin_pty_state(p) == ADMIN_PTY_STARTING;
    switch (type) {
    case ADMIN_FRAME_READY:
        if (!starting || len < 1u || len > sizeof(p->shell_name)) return 0;
        p->lock = body[0];
        (void)snprintf(p->shell_name, sizeof(p->shell_name), "%s", (const char *)body + 1);
        DLOG(DLOG_SHELL, DLOG_INFO, p->log_id, "admin.ready", "shell=%s lock=%d",
             p->shell_name[0] ? p->shell_name : "-", p->lock);
        InterlockedExchange(&p->state, ADMIN_PTY_READY);
        return 1;
    case ADMIN_FRAME_ERROR:
        fail(p, len > 0u ? (const char *)body : "The administrator shell did not start.");
        return 0;
    case ADMIN_FRAME_OUTPUT:
        return !starting && take_output(p, body, len);
    case ADMIN_FRAME_EXIT:
        if (len == 4u)
            DLOG(DLOG_SHELL, DLOG_INFO, p->log_id, "shell.exit", "code=%ld",
                 (long)(int32_t)admin_get_u32(body));
        return 0;
    default:
        return 0;                      /* a frame only the tab sends */
    }
}

/* Hand the queue over to the link. After a failed send there is nobody to send
 * to, but what the shell said last may still be in the pipe. */
static void send_queue(AdminPty *p)
{
    if (p->link.writing || p->deaf) return;
    EnterCriticalSection(&p->cs);
    unsigned char *q = p->q;
    const size_t n = p->q_len;
    if (n > 0u) { p->q = NULL; p->q_len = p->q_cap = 0; }
    LeaveCriticalSection(&p->cs);
    if (n > 0u && !link_write(&p->link, q, n)) p->deaf = 1;
}

static void talk(AdminPty *p, ULONGLONG deadline)
{
    Link *l = &p->link;
    for (;;) {
        send_queue(p);
        if (!link_read(l)) return;
        HANDLE h[4] = { p->stop, p->wake, l->rd.hEvent, l->wr.hEvent };
        DWORD wait = INFINITE;
        if (admin_pty_state(p) == ADMIN_PTY_STARTING) {
            const ULONGLONG t = GetTickCount64();
            wait = t < deadline ? (DWORD)(deadline - t) : 0u;
        }
        const DWORD w = WaitForMultipleObjects(l->writing ? 4u : 3u, h, FALSE, wait);
        if (w == WAIT_OBJECT_0 || w == WAIT_FAILED) return;
        if (w == WAIT_TIMEOUT) {
            fail(p, "The administrator shell did not start in time.");
            return;
        }
        if (link_write_done(l) < 0) p->deaf = 1;
        DWORD got = 0;
        const int r = link_read_done(l, &got);
        if (r < 0) return;
        if (r == 0) continue;
        const unsigned char *at = l->rbuf, *body = NULL;
        size_t left = got, len = 0;
        int type = 0, f;
        while ((f = admin_frame_next(&l->dec, &at, &left, &type, &body, &len)) == 1)
            if (!take_frame(p, type, body, len)) return;
        if (f < 0) {
            DLOG_EV(DLOG_SHELL, DLOG_WARN, p->log_id, "admin.bad_frame");
            return;
        }
    }
}

static DWORD WINAPI admin_thread(LPVOID param)
{
    AdminPty *p = (AdminPty *)param;
    dlog_set_thread_tag("admin");
    HANDLE proc = start_helper(p);
    if (proc && !stopped(p)) {
        const ULONGLONG deadline = GetTickCount64() + p->wait_ms;
        DLOG(DLOG_SHELL, DLOG_INFO, p->log_id, "admin.helper", "pid=%lu",
             (unsigned long)GetProcessId(proc));
        if (wait_for_helper(p, proc, deadline)) {
            talk(p, deadline);
            fail(p, "The administrator shell ended before it started.");
        }
    }
    if (proc) CloseHandle(proc);
    link_close(&p->link);              /* tells the helper, now and not at the last release */
    EnterCriticalSection(&p->cs);
    p->over = 1;
    LeaveCriticalSection(&p->cs);
    release(p);
    InterlockedDecrement(&g_live_threads);
    return 0;
}

AdminPty *admin_pty_start(const AdminPtyOpts *o, char *err, size_t err_size)
{
    if (err_size > 0u) err[0] = '\0';
    const char *shell = o->shell ? o->shell : "";

    /* A shell that is not there is said before Windows asks for anything. */
    LocalShellSpec *spec = (LocalShellSpec *)calloc(1u, sizeof(*spec));
    const int found = spec && local_shell_prepare(shell, spec, err, err_size);
    AdminPty *p = found ? (AdminPty *)calloc(1u, sizeof(*p)) : NULL;
    if (!p) {
        if (err_size > 0u && !err[0])
            (void)snprintf(err, err_size, "Out of memory starting the local shell.");
        free(spec);
        return NULL;
    }
    /* What was found, not the setting: the prompt shows the program itself, and
     * the helper does not search again with more rights. */
    const int fits = admin_shell_set_command(&p->args, spec->exe, spec->command);
    free(spec);
    if (!fits) {
        (void)snprintf(err, err_size, "The shell command is too long to run as administrator.");
        free(p);
        return NULL;
    }
    p->refs = 1;
    p->log_id = o->log_id;
    p->owner = o->owner;
    p->launch = o->launch ? o->launch : LAUNCH_DEFAULT;
    p->wait_ms = o->wait_ms ? o->wait_ms : START_WAIT_MS;
    p->lock = LOCAL_SHELL_LOCK_STRICT;
    InitializeCriticalSection(&p->cs);
    p->stop = CreateEventW(NULL, TRUE, FALSE, NULL);
    p->wake = CreateEventW(NULL, FALSE, FALSE, NULL);
    p->room = CreateEventW(NULL, FALSE, FALSE, NULL);

    p->args.server_pid = GetCurrentProcessId();
    p->args.cols = o->cols < 1 ? 80 : o->cols > 0x7FFF ? 0x7FFF : o->cols;
    p->args.rows = o->rows < 1 ? 24 : o->rows > 0x7FFF ? 0x7FFF : o->rows;
    unsigned char rnd[ADMIN_PIPE_ID_LEN / 2];
    const int have_id = ns_random_bytes(rnd, sizeof(rnd));
    for (size_t i = 0; have_id && i < sizeof(rnd); i++)
        (void)snprintf(p->args.id + 2u * i, 3u, "%02x", (unsigned)rnd[i]);

    HANDLE th = NULL;
    if (link_init(&p->link) && p->stop && p->wake && p->room && have_id &&
        pty_ring_init(&p->ring, 0u) == 0 &&
        (p->link.pipe = make_pipe(p->args.id)) != INVALID_HANDLE_VALUE) {
        p->refs = 2;
        InterlockedIncrement(&g_live_threads);
        th = CreateThread(NULL, 0, admin_thread, p, 0, NULL);
        if (!th) {
            InterlockedDecrement(&g_live_threads);
            p->refs = 1;
        }
    }
    if (!th) {
        (void)snprintf(err, err_size, "Could not prepare the administrator shell (error %lu).",
                       (unsigned long)GetLastError());
        release(p);
        return NULL;
    }
    CloseHandle(th);
    return p;
}

AdminPtyState admin_pty_state(AdminPty *p)
{
    return (AdminPtyState)InterlockedCompareExchange(&p->state, 0, 0);
}

const char *admin_pty_error(const AdminPty *p) { return p->error; }
const char *admin_pty_shell_name(const AdminPty *p) { return p->shell_name; }

int admin_pty_platform_lock(const AdminPty *p)
{
    return p->lock == LOCAL_SHELL_LOCK_LINUX ? LOCAL_SHELL_LOCK_LINUX
                                             : LOCAL_SHELL_LOCK_STRICT;
}

static int admin_poll(void *ctx, Terminal *term, FILE *log_file)
{
    AdminPty *p = (AdminPty *)ctx;
    if (!p || !term) return -1;
    char buf[4096];
    size_t total = 0;
    int done = 0;
    for (int loops = 0; loops < 16; loops++) {
        EnterCriticalSection(&p->cs);
        const size_t got = pty_ring_drain(&p->ring, buf, sizeof(buf));
        done = got == 0u && p->over;
        LeaveCriticalSection(&p->cs);
        if (got == 0u) break;
        SetEvent(p->room);
        local_pty_deliver(term, log_file, buf, got);
        total += got;
    }
    if (total > 0u) return 1;
    return done ? -2 : 0;
}

/* Queue one frame for the thread to send. */
static int queue_frame(AdminPty *p, AdminFrameType type, const void *data, size_t len)
{
    int ok = 0;
    EnterCriticalSection(&p->cs);
    const size_t need = p->q_len + ADMIN_FRAME_HEAD + len;
    if (!p->over && need <= QUEUE_MAX) {
        if (need > p->q_cap) {
            size_t cap = p->q_cap ? p->q_cap : 256u;
            while (cap < need) cap *= 2u;
            /* Not realloc: it could leave a typed password behind. */
            unsigned char *q = (unsigned char *)malloc(cap);
            if (q) {
                if (p->q_len > 0u) memcpy(q, p->q, p->q_len);
                if (p->q) { SecureZeroMemory(p->q, p->q_len); free(p->q); }
                p->q = q;
                p->q_cap = cap;
            }
        }
        if (need <= p->q_cap) {
            admin_frame_head(p->q + p->q_len, type, len);
            memcpy(p->q + p->q_len + ADMIN_FRAME_HEAD, data, len);
            p->q_len = need;
            ok = 1;
        }
    }
    LeaveCriticalSection(&p->cs);
    if (ok) SetEvent(p->wake);
    return ok;
}

static int admin_write(void *ctx, const char *data, size_t len)
{
    AdminPty *p = (AdminPty *)ctx;
    if (!p || !data) return -1;
    size_t off = 0;
    while (off < len) {
        const size_t n = len - off > ADMIN_FRAME_MAX ? ADMIN_FRAME_MAX : len - off;
        if (!queue_frame(p, ADMIN_FRAME_INPUT, data + off, n))
            return off > 0u ? (int)off : -1;
        off += n;
    }
    return (int)len;
}

static int admin_dead(void *ctx)
{
    AdminPty *p = (AdminPty *)ctx;
    if (!p) return 1;
    EnterCriticalSection(&p->cs);
    const int over = p->over;
    LeaveCriticalSection(&p->cs);
    return over;
}

static int admin_resize(void *ctx, int cols, int rows)
{
    AdminPty *p = (AdminPty *)ctx;
    if (!p) return -1;
    unsigned char b[4];
    admin_put_u16(b, (unsigned)(cols < 1 ? 1 : cols > 0x7FFF ? 0x7FFF : cols));
    admin_put_u16(b + 2, (unsigned)(rows < 1 ? 1 : rows > 0x7FFF ? 0x7FFF : rows));
    return queue_frame(p, ADMIN_FRAME_RESIZE, b, sizeof(b)) ? 0 : -1;
}

void admin_pty_close(void *ctx)
{
    AdminPty *p = (AdminPty *)ctx;
    if (!p) return;
    DLOG_EV(DLOG_SHELL, DLOG_INFO, p->log_id, "admin.close");
    SetEvent(p->stop);
    release(p);
}

SessionIo session_io_admin(AdminPty *p)
{
    SessionIo io;
    memset(&io, 0, sizeof(io));
    io.kind = SESSION_LOCAL;
    if (!p) return io;
    io.poll   = admin_poll;
    io.write  = admin_write;
    io.dead   = admin_dead;
    io.resize = admin_resize;
    io.close  = admin_pty_close;
    io.ctx    = p;
    io.conn   = session_io_next_conn();
    return io;
}

int admin_is_elevated(void)
{
    HANDLE tok = NULL;
    TOKEN_ELEVATION e = { 0 };
    DWORD n = 0;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return 0;
    const BOOL ok = GetTokenInformation(tok, TokenElevation, &e, (DWORD)sizeof(e), &n);
    CloseHandle(tok);
    return ok && e.TokenIsElevated;
}

/* ---- the helper ----------------------------------------------------------- */

/* The exe file a process runs, as a Win32 path. */
static int image_path(HANDLE proc, WCHAR *out, DWORD cap)
{
    DWORD n = cap;
    return QueryFullProcessImageNameW(proc, 0, out, &n) && n > 0u;
}

/* The Nutshell that asked, for its exe's path. When the prompt was answered with
 * another account that process belongs to someone else, and only the debug
 * privilege opens it: on for this one call. */
static HANDLE open_asker(DWORD pid)
{
    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (proc || GetLastError() != ERROR_ACCESS_DENIED) return proc;
    HANDLE tok = NULL;
    TOKEN_PRIVILEGES on, was;
    DWORD n = (DWORD)sizeof(was);
    memset(&on, 0, sizeof(on));
    memset(&was, 0, sizeof(was));
    on.PrivilegeCount = 1;
    on.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY | TOKEN_ADJUST_PRIVILEGES, &tok))
        return NULL;
    if (LookupPrivilegeValueW(NULL, L"SeDebugPrivilege", &on.Privileges[0].Luid) &&
        AdjustTokenPrivileges(tok, FALSE, &on, (DWORD)sizeof(was), &was, &n)) {
        proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        (void)AdjustTokenPrivileges(tok, FALSE, &was, 0, NULL, NULL);
    }
    CloseHandle(tok);
    return proc;
}

/* The pipe's other end is the Nutshell that asked: the process on our command
 * line, running this same exe. */
static int server_is_us(HANDLE pipe, unsigned long want)
{
    enum { CAP = 32768 };
    ULONG pid = 0;
    if (!GetNamedPipeServerProcessId(pipe, &pid) || pid != want) return 0;
    HANDLE proc = open_asker(pid);
    if (!proc) return 0;
    WCHAR *a = (WCHAR *)malloc(2u * CAP * sizeof(WCHAR));
    const int same = a && image_path(proc, a, CAP) &&
                     image_path(GetCurrentProcess(), a + CAP, CAP) &&
                     CompareStringOrdinal(a, -1, a + CAP, -1, TRUE) == CSTR_EQUAL;
    free(a);
    CloseHandle(proc);
    return same;
}

static HANDLE connect_to_tab(const AdminShellArgs *a)
{
    WCHAR name[128];
    pipe_name(name, sizeof(name) / sizeof(name[0]), a->id);
    const ULONGLONG deadline = GetTickCount64() + START_WAIT_MS;
    for (;;) {
        /* Identification: the other end may see who we are, not act as us. */
        HANDLE pipe = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING,
                                  FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT |
                                      SECURITY_IDENTIFICATION, NULL);
        if (pipe != INVALID_HANDLE_VALUE) {
            if (server_is_us(pipe, a->server_pid)) return pipe;
            CloseHandle(pipe);
            return INVALID_HANDLE_VALUE;
        }
        /* Busy: someone else is on it, and the tab is about to send them off. */
        if (GetLastError() != ERROR_PIPE_BUSY || GetTickCount64() >= deadline)
            return INVALID_HANDLE_VALUE;
        (void)WaitNamedPipeW(name, 500u);
        Sleep(20);
    }
}

/* Wait for the pending write. 0 when the pipe is gone. */
static int flush_write(Link *l)
{
    if (!l->writing) return 1;
    (void)WaitForSingleObject(l->wr.hEvent, INFINITE);
    return link_write_done(l) > 0;
}

/* Input and resizes from the tab. 0 when the pipe is gone or says nonsense. */
static int helper_input(Link *l, LocalPty *pty)
{
    DWORD got = 0;
    const int r = link_read_done(l, &got);
    if (r <= 0) return r == 0;
    const unsigned char *at = l->rbuf, *body = NULL;
    size_t left = got, len = 0;
    int type = 0, f;
    while ((f = admin_frame_next(&l->dec, &at, &left, &type, &body, &len)) == 1) {
        if (type == ADMIN_FRAME_INPUT)
            (void)local_pty_write(pty, (const char *)body, len);
        else if (type == ADMIN_FRAME_RESIZE && len == 4u)
            (void)local_pty_resize(pty, (int)admin_get_u16(body), (int)admin_get_u16(body + 2));
        else
            return 0;
    }
    return f == 0 && link_read(l);
}

/* Pass bytes both ways until the shell ends or the tab goes. */
static void helper_loop(Link *l, LocalPty *pty)
{
    HANDLE data = CreateEventW(NULL, FALSE, TRUE, NULL);   /* set: look once at once */
    char *buf = (char *)malloc(ADMIN_FRAME_MAX);
    const HANDLE shell = (HANDLE)local_pty_process(pty);
    int ended = 0, eof = 0;
    if (data && buf && link_read(l)) {
        local_pty_set_data_event(pty, data);
        for (;;) {
            int moved = 0;
            if (!l->writing && !eof) {
                const int n = local_pty_read(pty, buf, ADMIN_FRAME_MAX);
                if (n == -2) eof = 1;
                else if (n > 0) {
                    if (!link_send(l, ADMIN_FRAME_OUTPUT, buf, (size_t)n)) break;
                    moved = 1;
                }
            }
            HANDLE h[4];
            DWORD c = 0;
            h[c++] = l->rd.hEvent;
            if (l->writing) h[c++] = l->wr.hEvent;
            else if (!eof) h[c++] = data;
            if (!ended) h[c++] = shell;
            /* The pseudo-console never says that the shell is gone, so once it
             * is, the end is a short silence. */
            const DWORD w = WaitForMultipleObjects(c, h, FALSE,
                                                   ended && !l->writing ? EXIT_QUIET_MS : INFINITE);
            if (w == WAIT_FAILED) break;
            if (w == WAIT_TIMEOUT || (ended && eof && !l->writing && !moved)) {
                unsigned char code[4];
                admin_put_u32(code, (uint32_t)local_pty_exit_code(pty));
                if (link_send(l, ADMIN_FRAME_EXIT, code, sizeof(code))) (void)flush_write(l);
                break;
            }
            if (!ended && WaitForSingleObject(shell, 0) == WAIT_OBJECT_0) ended = 1;
            if (l->writing && link_write_done(l) < 0) break;
            if (!helper_input(l, pty)) break;
        }
        local_pty_set_data_event(pty, NULL);
    }
    free(buf);
    if (data) CloseHandle(data);
}

int admin_helper_run(int argc, char **argv)
{
    int rc = 1;
    AdminShellArgs *a = (AdminShellArgs *)calloc(1u, sizeof(*a));
    LocalShellSpec *spec = (LocalShellSpec *)calloc(1u, sizeof(*spec));
    Link *l = (Link *)calloc(1u, sizeof(*l));
    if (a && spec && l && link_init(l) && admin_shell_args_parse(argc, argv, a) &&
        (l->pipe = connect_to_tab(a)) != INVALID_HANDLE_VALUE) {
        char err[512];
        err[0] = '\0';
        LocalPty *pty = NULL;
        if (local_shell_prepare(a->shell, spec, err, sizeof(err)))
            pty = local_pty_open(spec, a->cols, a->rows, err, sizeof(err));
        if (!pty) {
            if (link_send(l, ADMIN_FRAME_ERROR, err, strlen(err))) (void)flush_write(l);
        } else {
            unsigned char ready[32];
            const char *name = local_shell_spec_name(spec);
            memset(ready, 0, sizeof(ready));
            ready[0] = (unsigned char)local_shell_platform_lock(spec);
            (void)snprintf((char *)ready + 1, sizeof(ready) - 1u, "%s", name ? name : "");
            if (link_send(l, ADMIN_FRAME_READY, ready, 1u + strlen((char *)ready + 1)) &&
                flush_write(l)) {
                helper_loop(l, pty);
                rc = 0;
            }
            link_close(l);             /* the tab first: closing the shell takes a moment */
            local_pty_close(pty);
        }
    }
    if (l) { link_close(l); free(l); }
    free(spec);
    free(a);
    return rc;
}

#endif /* _WIN32 */
