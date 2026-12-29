/* tests/test_watchdog.h -- a time limit for each test, so that a hang fails the run and names
 * the test instead of stopping `make test` for good. TEST_BEGIN() (test_framework.h) arms it. */
#ifndef NUTSHELL_TEST_WATCHDOG_H
#define NUTSHELL_TEST_WATCHDOG_H

#include <stdio.h>

/* Seconds one test may take, counted from its TEST_BEGIN() to the next one. The slowest test
 * measured takes well under a tenth of this, so a loaded or slow machine does not reach it.
 * The sanitizer build is several times slower and gets four times as long. The environment
 * variable NUTSHELL_TEST_TIMEOUT_S replaces it; 0 switches the watchdog off (for a debugger). */
#define TF_WATCH_LIMIT_S 300u

/* The exit code of a run the watchdog ended. */
#define TF_WATCH_EXIT 124

/* A test starts: NAME must outlive it (__func__ does). */
void tf_watch_begin(const char *name);
/* No test is running: nothing is timed until the next tf_watch_begin(). */
void tf_watch_stop(void);
/* Another limit than the one above, for the watchdog's own test. */
void tf_watch_set_limit(unsigned seconds);
/* Where the watchdog also writes what it found, besides stderr (the ConPTY child's report). */
void tf_watch_set_report(FILE *f);
/* One line naming the slowest test so far, the figure the limit is chosen from. */
void tf_watch_print_slowest(FILE *f);

#endif
