/* The config file on disk: size-limited reading, backing up a file that will
 * not parse, and the fallback location. */
#include "config_internal.h"
#include "xmalloc.h"
#include "secure_zero.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <dirent.h>
#include <errno.h>
#ifdef _WIN32
#include <windows.h>
#endif

/* ---- File I/O helper ------------------------------------------------------ */

/* M-3: reject config files larger than the size limit, to prevent abuse.
 * M3 (2026-09-24 review): a real config with a large ai_system_notes
 * (AI_NOTES_MAX 2560 bytes) and many profiles can get closer to 1 MB than
 * expected once several are saved with long notes each; raised to 8 MB --
 * still nowhere near what a legitimate config approaches, but with real
 * headroom before a real user's file is mistaken for abuse. */
#define MAX_CONFIG_FILE_SIZE (8L * 1024L * 1024L)

#ifdef _TEST
void (*g_config_wipe_hook)(const char *p, size_t len, int wiped);
#endif

void config_wipe(char *p, size_t len)
{
#ifdef _TEST
    if (g_config_wipe_hook) g_config_wipe_hook(p, len, 0);
#endif
    secure_zero(p, len);
#ifdef _TEST
    if (g_config_wipe_hook) g_config_wipe_hook(p, len, 1);
#endif
}

void config_wipe_free(char *p, size_t len)
{
    if (!p) return;
    config_wipe(p, len);
    free(p);
}

/* Read entire file at path into a heap buffer (null-terminated), and report
 * why in *status when it fails. Caller must free() the returned pointer. */
char *read_file_status(const char *path, ConfigReadStatus *status, size_t *len_out)
{
    if (status) *status = CONFIG_READ_UNREADABLE;
    errno = 0;
    FILE *f = fopen(path, "rb");
    if (!f) {
        /* ENOENT is specifically "not there"; anything else (EACCES, too
         * many open files, a sharing violation surfaced some other way) is
         * "there, but this process couldn't get at it". */
        if (status) *status = (errno == ENOENT) ? CONFIG_READ_MISSING
                                                 : CONFIG_READ_UNREADABLE;
        return NULL;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return NULL;
    }
    long sz = ftell(f);
    if (sz < 0 || sz > MAX_CONFIG_FILE_SIZE) {  /* M-3: size limit */
        fclose(f);
        return NULL;
    }
    rewind(f);

    char *buf = xmalloc((size_t)sz + 1u);
    size_t rd = fread(buf, 1u, (size_t)sz, f);
    fclose(f);
    buf[rd] = '\0';
    *len_out = (size_t)sz + 1u;
    if (status) *status = CONFIG_READ_OK;
    return buf;
}

/* ---- Unparseable-config backup ---------------------------------------- */

#define MAX_BAD_BACKUPS 5

/* Split `path` into its directory (no trailing separator; "." when path
 * has no directory component) and base filename, for building sibling
 * "<base>.bad-*" backup names. */
static void split_dir_base(const char *path, char *dir_out, size_t dir_cap,
                            const char **base_out)
{
    const char *slash  = strrchr(path, '/');
    const char *bslash = strrchr(path, '\\');
    if (bslash && (!slash || bslash > slash)) slash = bslash;
    if (slash) {
        size_t dir_len = (size_t)(slash - path);
        if (dir_len >= dir_cap) dir_len = dir_cap - 1u;
        memcpy(dir_out, path, dir_len);
        dir_out[dir_len] = '\0';
        *base_out = slash + 1;
    } else {
        (void)snprintf(dir_out, dir_cap, ".");
        *base_out = path;
    }
}

/* Keep at most MAX_BAD_BACKUPS "<base>.bad-*" files beside `path`, deleting
 * the rest -- the suffix is a decimal Unix timestamp, so lexicographic
 * order is chronological order. Best-effort: opendir()/remove() failures
 * just leave extra backup files lying around, which is harmless. */
static void config_prune_old_backups(const char *path)
{
    char dir[512];
    const char *base;
    split_dir_base(path, dir, sizeof(dir), &base);

    char prefix[300];
    (void)snprintf(prefix, sizeof(prefix), "%s.bad-", base);
    size_t prefix_len = strlen(prefix);

    /* Pass 1: track the MAX_BAD_BACKUPS newest matching names. */
    char keep[MAX_BAD_BACKUPS][300];
    size_t keep_n = 0u;

    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strncmp(de->d_name, prefix, prefix_len) != 0) continue;
        if (keep_n < MAX_BAD_BACKUPS) {
            (void)snprintf(keep[keep_n], sizeof(keep[keep_n]), "%s", de->d_name);
            keep_n++;
        } else {
            size_t oldest = 0u;
            for (size_t i = 1u; i < keep_n; i++) {
                if (strcmp(keep[i], keep[oldest]) < 0) oldest = i;
            }
            if (strcmp(de->d_name, keep[oldest]) > 0) {
                (void)snprintf(keep[oldest], sizeof(keep[oldest]), "%s", de->d_name);
            }
        }
    }
    closedir(d);

    if (keep_n < MAX_BAD_BACKUPS) return; /* at/under the cap already */

    /* Pass 2: delete every match not in `keep`. */
    d = opendir(dir);
    if (!d) return;
    while ((de = readdir(d)) != NULL) {
        if (strncmp(de->d_name, prefix, prefix_len) != 0) continue;
        int kept = 0;
        for (size_t i = 0u; i < keep_n; i++) {
            if (strcmp(de->d_name, keep[i]) == 0) { kept = 1; break; }
        }
        if (!kept) {
            /* dir[512] + '/' + d_name (up to sizeof(de->d_name), 260 on
             * MinGW) + NUL: size generously so -Wformat-truncation can
             * prove this never truncates. */
            char full[900];
            (void)snprintf(full, sizeof(full), "%s/%s", dir, de->d_name);
            (void)remove(full);
        }
    }
    closedir(d);
}

/* True when a file already exists at `path` (any type, readable or not) --
 * used only to pick a free backup name below, so a false negative (a file
 * that exists but this process cannot even stat) just means that name is
 * tried and its own rename fails, same as before this existed. */
static int file_exists_stdio(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (f) { fclose(f); return 1; }
    return 0;
}

/* M4: picks a "<path>.bad-<unix timestamp>[-<n>]" name that does not
 * currently exist, trying suffixes -1, -2, ... when the bare timestamp (or
 * an earlier suffix) is already taken -- e.g. two unparseable loads within
 * the same second. Returns 1 and fills `out`, or 0 if every candidate up to
 * a generous cap is taken (essentially unreachable in practice). */
#define MAX_BAD_BACKUP_ATTEMPTS 100

static int pick_unique_bad_path(const char *path, char *out, size_t out_size)
{
    long ts = (long)time(NULL);
    for (int attempt = 0; attempt < MAX_BAD_BACKUP_ATTEMPTS; attempt++) {
        int n = (attempt == 0)
            ? snprintf(out, out_size, "%s.bad-%ld", path, ts)
            : snprintf(out, out_size, "%s.bad-%ld-%d", path, ts, attempt);
        if (n < 0 || (size_t)n >= out_size) return 0;
        if (!file_exists_stdio(out)) return 1;
    }
    return 0;
}

/* A config file that exists but fails to parse (corrupt, hand-edited
 * badly, truncated by a crash, ...) used to simply vanish the moment the
 * caller fell back to config_new_default() and saved -- config_save()
 * overwrites `path` unconditionally, so the original content was gone for
 * good. Rename it out of the way first, to "<path>.bad-<unix timestamp>"
 * (M4: uniqued with a counter suffix rather than REPLACE_EXISTING, so a
 * second unparseable load in the same second cannot clobber the first
 * backup), so it survives that overwrite; the caller's own message tells
 * the user. Returns 1 on success, 0 when the original is NOT safely
 * preserved (no free name found, or the rename itself failed) -- M4: the
 * caller must treat that the same as "unreadable" (config_load_ex()'s
 * CONFIG_LOAD_UNREADABLE) and not save defaults over it, rather than
 * assuming (as the old, unchecked call did) that the backup always
 * succeeded. */
int config_backup_unparseable_file(const char *path, char *bad_out, size_t bad_cap)
{
    char bad_path[700];
    if (bad_out && bad_cap > 0u) bad_out[0] = '\0';
    if (!pick_unique_bad_path(path, bad_path, sizeof(bad_path))) {
        return 0;
    }
#ifdef _WIN32
    /* No REPLACE_EXISTING: pick_unique_bad_path() already confirmed this
     * exact name is free, so replacing anything here would only ever paper
     * over a TOCTOU race, never a real need. */
    int ok = MoveFileExA(path, bad_path, 0) ? 1 : 0;
#else
    int ok = (rename(path, bad_path) == 0) ? 1 : 0;
#endif
    config_prune_old_backups(path);
    if (ok && bad_out && bad_cap > 0u) {
        (void)snprintf(bad_out, bad_cap, "%s", bad_path);
    }
    return ok;
}

/* L: non-zero when `s` is an absolute Windows path -- a drive letter
 * ("C:\..." or "C:/...") or a UNC prefix ("\\server\..."). %LOCALAPPDATA%
 * is always one of these on a real Windows install; a relative value (a
 * hand-edited or otherwise hostile environment) would make the "absolute,
 * per-user" path this function promises actually resolve against whatever
 * the process's current directory happens to be -- exactly the hazard its
 * own doc comment says building an absolute path here exists to avoid. */
static int is_absolute_windows_path(const char *s)
{
    size_t len = strlen(s);
    if (len >= 3 &&
        ((s[0] >= 'A' && s[0] <= 'Z') || (s[0] >= 'a' && s[0] <= 'z')) &&
        s[1] == ':' && (s[2] == '\\' || s[2] == '/')) {
        return 1;
    }
    if (len >= 2 && s[0] == '\\' && s[1] == '\\') return 1;
    return 0;
}

int config_fallback_path(const char *local_appdata, char *out, size_t out_cap)
{
    if (!local_appdata || local_appdata[0] == '\0' || !out || out_cap == 0u) {
        return 0;
    }
    if (!is_absolute_windows_path(local_appdata)) {
        return 0;
    }
    int n = snprintf(out, out_cap, "%s\\Nutshell\\" CONFIG_FILENAME, local_appdata);
    if (n < 0 || (size_t)n >= out_cap) {
        out[0] = '\0';
        return 0;
    }
    return 1;
}
