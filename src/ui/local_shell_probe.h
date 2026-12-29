#ifndef NUTSHELL_LOCAL_SHELL_PROBE_H
#define NUTSHELL_LOCAL_SHELL_PROBE_H

/* The Win32 half of LocalShellProbe -- the real API calls
 * (GetFileAttributesA, GetEnvironmentVariableA, RegQueryValueExA,
 * GetFullPathNameA) that local_shell_resolve(), local_shell_resolve_bare()
 * and local_shell_list_available() (all in src/core/local_shell.c, portable
 * and tested against a fake table) are allowed to ask the machine. Shared by
 * admin_pty.c and window_session.c (starting a session) and session_manager.c (the profile editor's
 * "Automatic" dropdown), so the two can never drift apart.
 */

#include "local_shell.h"

/* Fills probe with the real callbacks. */
void local_shell_fill_probe(LocalShellProbe *probe);

/* Everything between a profile's shell setting ("" = automatic) and a spec
 * local_pty_open() takes: resolve it, then turn a bare or relative custom
 * executable into one absolute path. Returns 1, or 0 with a sentence for the
 * user in err. */
int local_shell_prepare(const char *profile_shell, LocalShellSpec *spec,
                        char *err, size_t err_size);

#endif /* NUTSHELL_LOCAL_SHELL_PROBE_H */
