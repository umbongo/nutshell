#ifndef NUTSHELL_TEST_WATCHDOG_SELFTEST_H
#define NUTSHELL_TEST_WATCHDOG_SELFTEST_H

/* argv[0] of the runner, set by its main(). */
extern const char *tf_runner_path;

/* `test_runner --watchdog-selftest`: runs a test that hangs under a 1 s limit. */
int tf_watchdog_selftest_main(void);
int test_watchdog_ends_a_hung_test_and_names_it(void);

#endif
