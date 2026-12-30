#ifndef TEST_FRAMEWORK_H
#define TEST_FRAMEWORK_H

#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "test_watchdog.h"
/* test_fopen_private() below needs POSIX open()/fdopen(). Under -std=c11
 * glibc hides those behind __STRICT_ANSI__, and an implicit declaration
 * truncates the returned FILE* to int -- a segfault at the first write,
 * not a compile error. Fail loudly instead; the Makefile passes this for
 * the native test build. */
#if !defined(_WIN32) && defined(__STRICT_ANSI__) && !defined(_POSIX_C_SOURCE)
#error "tests need -D_POSIX_C_SOURCE=200809L (see TEST_CFLAGS in the Makefile)"
#endif
#include <fcntl.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <io.h>
#endif

/* Scratch directory for tests that write files.  Linux: /tmp.  Windows: the
 * build/ directory (a MinGW binary has no /tmp), relative to the repo root
 * where `make test` runs. */
#ifdef _WIN32
#define TEST_TMP_DIR "build"
#else
#define TEST_TMP_DIR "/tmp"
#endif

/* Per-run scratch path: TEST_TMP_DIR + "/p<pid>_" + name.  Fixed names in the
 * shared temp directory collide when several worktrees or runs test at once;
 * the process id keeps each run's files apart.  The result lives in one of 32
 * rotating buffers, so keep it only while the test runs (not across calls
 * that make 32 more).  Create with test_fopen_private(), remove when done. */
#ifdef _WIN32
#include <process.h>
#define TEST_GETPID() ((long)_getpid())
#else
#include <unistd.h>
#define TEST_GETPID() ((long)getpid())
#endif
static inline const char *test_tmp_path(const char *name)
{
    static char ring[32][320];
    static unsigned next;
    char *b = ring[next++ % 32u];
    (void)snprintf(b, sizeof ring[0], "%s/p%ld_%s", TEST_TMP_DIR, TEST_GETPID(), name);
    return b;
}
/* The file-name prefix test_tmp_path() puts before NAME, for tests that scan
 * the directory for files a function created beside theirs. */
static inline const char *test_tmp_prefix(void)
{
    static char pre[32];
    (void)snprintf(pre, sizeof pre, "p%ld_", TEST_GETPID());
    return pre;
}
#define TEST_TMP(name) test_tmp_path(name)
/* Just the file name (no directory) of TEST_TMP(name). */
#define TEST_TMP_NAME(name) (test_tmp_path(name) + strlen(TEST_TMP_DIR) + 1)

/* Create a scratch file for writing, readable and writable only by its owner.
 * A plain fopen() creates with 0666 masked by the umask, which on a shared
 * machine can leave a world-writable file behind -- and which CodeQL's
 * "file created without restricting permissions" rule flags. Tests that write
 * a config or fixture file should use this instead of fopen(path, "w").
 * Returns NULL on failure, like fopen(). */
static inline FILE *test_fopen_private(const char *path)
{
#ifdef _WIN32
    int fd = _open(path, _O_WRONLY | _O_CREAT | _O_TRUNC, _S_IREAD | _S_IWRITE);
    if (fd < 0) return NULL;
    return _fdopen(fd, "w");
#else
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, S_IRUSR | S_IWUSR);
    if (fd < 0) return NULL;
    return fdopen(fd, "w");
#endif
}

extern int _tf_failed;
extern int _tf_run;
extern int _tf_skipped;

#define TEST_BEGIN() \
    int _tf_local_fail = 0; printf("[RUN ] %s\n", __func__); tf_watch_begin(__func__)

#define TEST_END() \
    do { \
        _tf_run++; \
        if (_tf_local_fail == 0) { \
            printf("[PASS] %s\n", __func__); \
            return 0; \
        } else { \
            printf("[FAIL] %s\n", __func__); \
            _tf_failed++; \
            return 1; \
        } \
    } while(0)

/* A test that cannot run here (a missing capture fixture, a Wine limitation)
 * says so, is counted in the runner's summary, and ends as not failed. Never
 * a silent pass. Use it where TEST_END() would be: it returns from the test. */
#define TEST_SKIP(reason) \
    do { \
        if (_tf_local_fail) { \
            /* a failed assertion is never hidden behind a skip */ \
            printf("  [SKIP] %s: %s (ignored: the test already failed)\n", __func__, (reason)); \
            printf("[FAIL] %s\n", __func__); \
            _tf_run++; \
            _tf_failed++; \
            return 1; \
        } \
        printf("  [SKIP] %s: %s\n", __func__, (reason)); \
        _tf_run++; \
        _tf_skipped++; \
        return 0; \
    } while(0)

/* A partial skip: part of a test cannot run here (a Wine limitation) but the rest does,
 * so the test goes on to its TEST_END(). Printed and counted in the skip total. */
#define TEST_SKIP_PART(reason) \
    do { \
        printf("  [SKIP] %s: %s\n", __func__, (reason)); \
        _tf_skipped++; \
    } while(0)

#define ASSERT_TRUE(cond) if (!(cond)) { printf("  Assertion failed: %s\n", #cond); _tf_local_fail = 1; }
#define ASSERT_FALSE(cond) if (cond) { printf("  Assertion failed: !(%s)\n", #cond); _tf_local_fail = 1; }
#define ASSERT_EQ(a, b) if ((a) != (b)) { printf("  Assertion failed: %s == %s (%lld != %lld)\n", #a, #b, (long long)(uintptr_t)(a), (long long)(uintptr_t)(b)); _tf_local_fail = 1; }
#define ASSERT_STR_EQ(a, b) if (strcmp(a, b) != 0) { printf("  Assertion failed: strcmp(%s, %s) == 0 (\"%s\" != \"%s\")\n", #a, #b, a, b); _tf_local_fail = 1; }
#define ASSERT_NULL(ptr) if ((ptr) != NULL) { printf("  Assertion failed: %s == NULL\n", #ptr); _tf_local_fail = 1; }
#define ASSERT_NOT_NULL(ptr) if ((ptr) == NULL) { printf("  Assertion failed: %s != NULL\n", #ptr); _tf_local_fail = 1; }

#endif