/* tests/test_watchdog_selftest.c -- the runner's time limit, tried on a test that hangs: the
 * runner is run again with --watchdog-selftest (tests/runner.c). */
#include "test_framework.h"
#include "test_watchdog.h"
#include "test_watchdog_selftest.h"
#include <stdlib.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/wait.h>
#include <unistd.h>
#endif

const char *tf_runner_path;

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

int test_watchdog_ends_a_hung_test_and_names_it(void)
{
    TEST_BEGIN();
    const char *out = TEST_TMP("watchdog_selftest.txt");
    char cmd[1024];
#ifdef _WIN32
    char self[MAX_PATH];
    ASSERT_TRUE(GetModuleFileNameA(NULL, self, (DWORD)sizeof(self)) != 0u);
    /* cmd /c takes off the outer pair of quotes. */
    snprintf(cmd, sizeof(cmd), "\"\"%s\" --watchdog-selftest > \"%s\" 2>&1\"", self, out);
#else
    ASSERT_NOT_NULL(tf_runner_path);
    snprintf(cmd, sizeof(cmd), "\"%s\" --watchdog-selftest > \"%s\" 2>&1",
             tf_runner_path ? tf_runner_path : "", out);
#endif
    int rc = system(cmd);
#ifndef _WIN32
    rc = WIFEXITED(rc) ? WEXITSTATUS(rc) : -1;
#endif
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
