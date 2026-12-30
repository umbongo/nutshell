/* tests/test_watchdog_selftest.c -- the runner's time limit, tried on a test that hangs: the
 * runner is run again with --watchdog-selftest (tests/runner.c). */
#include "test_framework.h"
#include "test_watchdog.h"
#include "test_watchdog_selftest.h"
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/wait.h>
#include <unistd.h>
#endif

/* The hang: far longer than the 1 s the self-test allows, but not for ever, so that a runner
 * without a watchdog fails this test and does not itself hang. */
static int tf_selftest_hang(void)
{
    TEST_BEGIN();
#ifdef _WIN32
    Sleep(20000);
#else
    sleep(20);
#endif
    TEST_END();
}

int tf_watchdog_selftest_main(void)
{
    tf_watch_set_limit(1u);
    return tf_selftest_hang();
}

/* Runs this program again with --watchdog-selftest, both its outputs in the
 * file `out`; no shell in between. Its exit code, -1 when it could not be run
 * or did not exit by itself. */
#ifdef _WIN32
static int run_again(const char *out)
{
    char self[MAX_PATH];
    DWORD n = GetModuleFileNameA(NULL, self, (DWORD)sizeof(self));
    if (n == 0u || n >= sizeof(self)) return -1;
    SECURITY_ATTRIBUTES sa;
    memset(&sa, 0, sizeof(sa));
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE f = CreateFileA(out, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return -1;
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = f;
    si.hStdError = f;
    char args[] = "runner --watchdog-selftest";
    DWORD code = 0;
    int rc = -1;
    if (CreateProcessA(self, args, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi)) {
        if (WaitForSingleObject(pi.hProcess, INFINITE) == WAIT_OBJECT_0 &&
            GetExitCodeProcess(pi.hProcess, &code)) rc = (int)code;
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    CloseHandle(f);
    return rc;
}
#else
static int run_again(const char *out)
{
    fflush(NULL);               /* or the child writes what is buffered again */
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        int fd = open(out, O_WRONLY | O_CREAT | O_TRUNC, 0600);
        if (fd >= 0 && dup2(fd, 1) == 1 && dup2(fd, 2) == 2)
            execl("/proc/self/exe", "runner", "--watchdog-selftest", (char *)NULL);
        _exit(127);
    }
    int st = 0;
    if (waitpid(pid, &st, 0) != pid) return -1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}
#endif

int test_watchdog_ends_a_hung_test_and_names_it(void)
{
    TEST_BEGIN();
    const char *out = TEST_TMP("watchdog_selftest.txt");
    int rc = run_again(out);
    char text[2048] = "";
    FILE *f = fopen(out, "r");
    ASSERT_NOT_NULL(f);
    if (f) {
        size_t n = fread(text, 1, sizeof(text) - 1, f);
        text[n] = '\0';
        fclose(f);
    }
    ASSERT_EQ(rc, TF_WATCH_EXIT);
    ASSERT_TRUE(strstr(text, "[FAIL] tf_selftest_hang") != NULL);
    ASSERT_TRUE(strstr(text, "watchdog") != NULL);
    remove(out);
    TEST_END();
}
