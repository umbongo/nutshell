/* tests/test_watchdog.c -- see test_watchdog.h. Linked into `make test` and `make wintest`.
 * Windows has no alarm(), so a thread watches there; elsewhere SIGALRM does. */
#include "test_watchdog.h"
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#include <io.h>
#else
#include <signal.h>
#include <time.h>
#include <unistd.h>
#endif

#if defined(__SANITIZE_ADDRESS__)
#define TF_WATCH_SCALE 4u
#else
#define TF_WATCH_SCALE 1u
#endif

static const char *volatile g_name;
static const char *g_slowest_name;
static unsigned long long g_slowest_ms;
static unsigned long long g_began_ms;
static unsigned g_limit_s;
static int g_limit_known;
static FILE *g_report;

static unsigned long long watch_now_ms(void)
{
#ifdef _WIN32
    return GetTickCount64();
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long long)ts.tv_sec * 1000u + (unsigned long long)ts.tv_nsec / 1000000u;
#endif
}

static unsigned watch_limit(void)
{
    if (!g_limit_known) {
        const char *env = getenv("NUTSHELL_TEST_TIMEOUT_S");
        g_limit_s = env && *env ? (unsigned)strtoul(env, NULL, 10)
                                : TF_WATCH_LIMIT_S * TF_WATCH_SCALE;
        g_limit_known = 1;
    }
    return g_limit_s;
}

/* Written with write(), not printf(): the hung test may hold the stream's lock. */
static void watch_put(const char *s)
{
#ifdef _WIN32
    (void)_write(2, s, (unsigned)strlen(s));
#else
    ssize_t n = write(2, s, strlen(s));
    (void)n;
#endif
}

static void watch_expired(const char *name)
{
    watch_put("\n[FAIL] ");
    watch_put(name);
    watch_put("\nwatchdog: the test above ran past its time limit; the run is stopped\n");
}

#ifdef _WIN32

static HANDLE g_thread;
static volatile LONG64 g_deadline_ms;

static DWORD WINAPI watch_thread(LPVOID unused)
{
    (void)unused;
    for (;;) {
        Sleep(200);
        const LONG64 deadline = InterlockedCompareExchange64(&g_deadline_ms, 0, 0);
        if (deadline == 0 || (LONG64)GetTickCount64() < deadline) continue;
        const char *name = g_name;
        watch_expired(name ? name : "(unnamed)");
        if (g_report) {
            fprintf(g_report, "\n[FAIL] %s\nwatchdog: ran past its time limit\n",
                    name ? name : "(unnamed)");
            fflush(g_report);
        }
        TerminateProcess(GetCurrentProcess(), TF_WATCH_EXIT);
    }
    return 0;
}

static void watch_arm(unsigned seconds)
{
    InterlockedExchange64(&g_deadline_ms,
                          seconds ? (LONG64)(GetTickCount64() + seconds * 1000ull) : 0);
    if (seconds && !g_thread) g_thread = CreateThread(NULL, 0, watch_thread, NULL, 0, NULL);
}

#else

static void watch_signal(int sig)
{
    (void)sig;
    watch_expired(g_name ? g_name : "(unnamed)");
    _exit(TF_WATCH_EXIT);
}

static void watch_arm(unsigned seconds)
{
    if (seconds) signal(SIGALRM, watch_signal);
    alarm(seconds);
}

#endif

static void watch_account(void)
{
    if (!g_name) return;
    const unsigned long long ms = watch_now_ms() - g_began_ms;
    if (ms > g_slowest_ms) {
        g_slowest_ms = ms;
        g_slowest_name = g_name;
    }
}

void tf_watch_begin(const char *name)
{
    watch_account();
    g_name = name;
    g_began_ms = watch_now_ms();
    watch_arm(watch_limit());
}

void tf_watch_stop(void)
{
    watch_account();
    g_name = NULL;
    watch_arm(0);
}

void tf_watch_set_limit(unsigned seconds)
{
    g_limit_s = seconds;
    g_limit_known = 1;
}

void tf_watch_set_report(FILE *f) { g_report = f; }

void tf_watch_print_slowest(FILE *f)
{
    watch_account();
    if (g_slowest_name)
        fprintf(f, "Slowest test: %s, %llu.%llu s (time limit %u s)\n", g_slowest_name,
                g_slowest_ms / 1000u, (g_slowest_ms % 1000u) / 100u, watch_limit());
}
