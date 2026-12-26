/* The Win32 half of LocalShellProbe. See local_shell_probe.h. */

#include <windows.h>
#include "local_shell_probe.h"
#include <stdio.h>
#include <string.h>

static int probe_exists(void *ctx, const char *path)
{
    (void)ctx;
    if (!path || !path[0]) return 0;
    DWORD attr = GetFileAttributesA(path);
    return (attr != INVALID_FILE_ATTRIBUTES &&
            !(attr & FILE_ATTRIBUTE_DIRECTORY)) ? 1 : 0;
}

static int probe_env(void *ctx, const char *name, char *out, size_t out_size)
{
    (void)ctx;
    if (!name || !out || out_size == 0u) return 0;
    out[0] = '\0';
    DWORD n = GetEnvironmentVariableA(name, out, (DWORD)out_size);
    if (n == 0u || n >= (DWORD)out_size) { out[0] = '\0'; return 0; }
    return out[0] ? 1 : 0;
}

/* key is "HKLM\\SOFTWARE\\..." -- only HKLM and HKCU are understood, which
 * is all local_shell.c's search asks for. Reads both the 64- and 32-bit
 * views so a 32-bit Git install is still found. */
static int probe_registry_string(void *ctx, const char *key, const char *value,
                                 char *out, size_t out_size)
{
    (void)ctx;
    if (!key || !value || !out || out_size == 0u) return 0;
    out[0] = '\0';

    HKEY root;
    const char *sub;
    if (strncmp(key, "HKLM\\", 5) == 0)      { root = HKEY_LOCAL_MACHINE; sub = key + 5; }
    else if (strncmp(key, "HKCU\\", 5) == 0) { root = HKEY_CURRENT_USER;  sub = key + 5; }
    else return 0;

    static const DWORD views[2] = { KEY_WOW64_64KEY, KEY_WOW64_32KEY };
    for (int i = 0; i < 2; i++) {
        HKEY h;
        if (RegOpenKeyExA(root, sub, 0,
                          KEY_QUERY_VALUE | views[i], &h) != ERROR_SUCCESS)
            continue;
        DWORD type = 0;
        DWORD len = (DWORD)out_size;
        LONG rc = RegQueryValueExA(h, value, NULL, &type,
                                   (LPBYTE)out, &len);
        RegCloseKey(h);
        if (rc == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ)) {
            if (len >= (DWORD)out_size) len = (DWORD)out_size - 1u;
            out[len] = '\0';
            /* RegQueryValueExA counts the NUL; trim any extra. */
            out[out_size - 1u] = '\0';
            if (out[0]) return 1;
        }
        out[0] = '\0';
    }
    return 0;
}

/* M2: GetFullPathNameA collapses "." and "..", doubled separators, and
 * forward slashes to back -- exactly the canonicalisation local_shell.c
 * needs to compare a hand-typed custom executable path against a detected
 * install's own path. `path` reaching here is always already absolute (see
 * local_shell.h's doc comment on this callback), so this never resolves
 * anything against the current directory. */
static int probe_normalize_path(void *ctx, const char *path, char *out, size_t out_size)
{
    (void)ctx;
    if (!path || !path[0] || !out || out_size == 0u) return 0;
    DWORD n = GetFullPathNameA(path, (DWORD)out_size, out, NULL);
    if (n == 0u || n >= (DWORD)out_size) { out[0] = '\0'; return 0; }
    return 1;
}

void local_shell_fill_probe(LocalShellProbe *probe)
{
    memset(probe, 0, sizeof(*probe));
    probe->exists          = probe_exists;
    probe->env             = probe_env;
    probe->registry_string = probe_registry_string;
    probe->normalize_path   = probe_normalize_path;
    probe->ctx             = NULL;
}

int local_shell_prepare(const char *profile_shell, LocalShellSpec *spec,
                        char *err, size_t err_size)
{
    LocalShellProbe probe;
    local_shell_fill_probe(&probe);
    if (local_shell_resolve(profile_shell, &probe, spec) == SHELL_NONE) {
        (void)snprintf(err, err_size, "%s",
                       spec->error[0] ? spec->error : LOCAL_SHELL_NONE_MESSAGE);
        return 0;
    }
    /* Security: a bare custom executable name ("powershell.exe", no path)
     * must never be handed to CreateProcess as-is -- its own search would try
     * the exe's folder and the current directory before System32. Resolve it
     * ourselves first, against System32, the Windows directory and absolute
     * PATH entries only; refuse to launch anything CreateProcess itself would
     * have had to search CWD or the exe's own directory to find (also covers a
     * relative custom path, or an unquoted absolute one whose split point
     * between path and arguments can't be told apart -- see
     * local_shell_resolve_bare()'s own doc comment). spec->error already names
     * which of those it was; fall back to the bare-name wording only on the
     * (unreachable in practice) chance it's empty. */
    if (!local_shell_resolve_bare(spec, &probe)) {
        (void)snprintf(err, err_size, "%s",
                       spec->error[0] ? spec->error :
                       "Could not find the shell executable in System32, "
                       "the Windows directory, or PATH.");
        return 0;
    }
    return 1;
}
