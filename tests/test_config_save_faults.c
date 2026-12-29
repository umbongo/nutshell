/* A config save that goes wrong: the file the user had is still there, byte for
 * byte, nothing is left beside it, the failure is reported and the next save
 * works.
 *
 * The runner is linked with ld's --wrap for the few C library calls named
 * FAKE_FILE_CALLS in the Makefile, so the save's own stream fails where a test
 * asks for it. Every other file in the program is passed straight through. */
#include "test_framework.h"
#include "config.h"
#include "crypto.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#include <io.h>
#include <windows.h>
#define csf_mkdir(p) _mkdir(p)
#define csf_rmdir(p) _rmdir(p)
#else
#include <fcntl.h>
#include <unistd.h>
#define csf_mkdir(p) mkdir((p), 0700)
#define csf_rmdir(p) rmdir(p)
#endif

typedef enum { FAULT_NONE, FAULT_WRITE, FAULT_FLUSH, FAULT_SYNC, FAULT_CLOSE, FAULT_RENAME } Fault;

static struct {
    int         on;         /* the next stream made from a descriptor is the save's */
    Fault       fault;
    FILE       *f;          /* that stream, until it is closed */
    int         fd;
    int         streams, syncs, closes;
    const char *path;       /* the config being saved */
    long        path_size_at_sync, tmp_size_at_sync;
} csf;

static long file_size(const char *path)
{
    struct stat sb;
    return stat(path, &sb) == 0 ? (long)sb.st_size : -1;
}

/* ---- the wrapped calls ---- */

int   __real_fflush(FILE *f);
int   __real_fclose(FILE *f);
int   __wrap_fflush(FILE *f);
int   __wrap_fclose(FILE *f);
#ifndef _WIN32
FILE *__real_fdopen(int fd, const char *mode);
int   __real_fsync(int fd);
int   __real_rename(const char *from, const char *to);
FILE *__wrap_fdopen(int fd, const char *mode);
int   __wrap_fsync(int fd);
int   __wrap_rename(const char *from, const char *to);
#endif

static FILE *take_stream(int fd, FILE *f)
{
    csf.on = 0;
    csf.fd = fd;
    csf.f = f;
    csf.streams++;
    return f;
}

/* What the sync finds: the whole new file, and the old one still in place. */
static int note_sync(void)
{
    /* Asked of the open file: Windows shows its size by name only later. */
    struct stat sb;
    csf.syncs++;
    csf.path_size_at_sync = file_size(csf.path);
    csf.tmp_size_at_sync = fstat(csf.fd, &sb) == 0 ? (long)sb.st_size : -1;
    return csf.fault == FAULT_SYNC;
}

static int rename_fails(const char *to)
{
    return csf.fault == FAULT_RENAME && csf.path && strcmp(to, csf.path) == 0;
}

int __wrap_fflush(FILE *f)
{
    if (f && f == csf.f && csf.fault == FAULT_FLUSH) { errno = ENOSPC; return EOF; }
    return __real_fflush(f);
}

int __wrap_fclose(FILE *f)
{
    if (!f || f != csf.f) return __real_fclose(f);
    csf.f = NULL;
    csf.closes++;
    const int rc = __real_fclose(f);
    if (csf.fault == FAULT_CLOSE) { errno = ENOSPC; return EOF; }
    return rc;
}

#ifdef _WIN32
/* These are imported from a DLL: the wrapped symbol is the pointer the call goes
 * through. */
extern FILE *(__cdecl *__real___imp__fdopen)(int, const char *);
extern int (__cdecl *__real___imp__commit)(int);
extern BOOL (WINAPI *__real___imp_MoveFileExA)(LPCSTR, LPCSTR, DWORD);

static FILE *__cdecl csf_fdopen(int fd, const char *mode)
{
    /* Every write to a stream opened for reading fails, and closing it does not. */
    if (csf.on)
        return take_stream(fd, __real___imp__fdopen(fd, csf.fault == FAULT_WRITE ? "r" : mode));
    return __real___imp__fdopen(fd, mode);
}

static int __cdecl csf_commit(int fd)
{
    if (csf.f && fd == csf.fd && note_sync()) { errno = ENOSPC; return -1; }
    return __real___imp__commit(fd);
}

static BOOL WINAPI csf_move(LPCSTR from, LPCSTR to, DWORD flags)
{
    if (rename_fails(to)) { SetLastError(ERROR_DISK_FULL); return FALSE; }
    return __real___imp_MoveFileExA(from, to, flags);
}

FILE *(__cdecl *__wrap___imp__fdopen)(int, const char *) = csf_fdopen;
int (__cdecl *__wrap___imp__commit)(int) = csf_commit;
BOOL (WINAPI *__wrap___imp_MoveFileExA)(LPCSTR, LPCSTR, DWORD) = csf_move;
#else
FILE *__wrap_fdopen(int fd, const char *mode)
{
    if (!csf.on) return __real_fdopen(fd, mode);
    if (csf.fault == FAULT_WRITE) {
        const int full = open("/dev/full", O_WRONLY);
        if (full >= 0) { (void)dup2(full, fd); close(full); }
    }
    return take_stream(fd, __real_fdopen(fd, mode));
}

int __wrap_fsync(int fd)
{
    if (csf.f && fd == csf.fd && note_sync()) { errno = ENOSPC; return -1; }
    return __real_fsync(fd);
}

int __wrap_rename(const char *from, const char *to)
{
    if (rename_fails(to)) { errno = ENOSPC; return -1; }
    return __real_rename(from, to);
}
#endif

static int save_with(const Config *cfg, const char *path, Fault fault)
{
    memset(&csf, 0, sizeof csf);
    csf.path = path;
    csf.fault = fault;
    csf.on = 1;
    const int rc = config_save(cfg, path);
    csf.on = 0;
    csf.f = NULL;
    csf.fault = FAULT_NONE;
    return rc;
}

/* ---- the user's file ---- */

typedef struct { char *data; size_t len; } Bytes;

static Bytes read_all(const char *path)
{
    Bytes b = { NULL, 0 };
    FILE *f = fopen(path, "rb");
    if (!f) return b;
    const long size = file_size(path);
    b.data = (char *)malloc((size_t)size + 1u);
    if (b.data) b.len = fread(b.data, 1, (size_t)size, f);
    fclose(f);
    return b;
}

static int same_bytes(const char *path, const Bytes *want)
{
    Bytes now = read_all(path);
    const int same = now.data && want->data && now.len == want->len &&
                     memcmp(now.data, want->data, now.len) == 0;
    free(now.data);
    return same;
}

static int no_tmp(const char *path)
{
    char tmp[600];
    (void)snprintf(tmp, sizeof tmp, "%s.tmp", path);
    return file_size(tmp) < 0;
}

static Config *users_config(int font_size)
{
    Config *cfg = config_new_default();
    cfg->settings.font_size = font_size;
    Profile *p = config_profile_new();
    (void)snprintf(p->name, sizeof p->name, "web");
    (void)snprintf(p->host, sizeof p->host, "web.example.com");
    (void)snprintf(p->password, sizeof p->password, "not-a-real-password");
    vec_push(&cfg->profiles, p);
    return cfg;
}

/* The file at path holds users_config(font_size), its password included. */
static int holds(const char *path, int font_size)
{
    Config *cfg = config_load(path);
    if (!cfg) return 0;
    const Profile *p = vec_size(&cfg->profiles) == 1u
        ? (const Profile *)vec_get(&cfg->profiles, 0) : NULL;
    const int ok = cfg->settings.font_size == font_size && p &&
                   strcmp(p->host, "web.example.com") == 0 &&
                   strcmp(p->password, "not-a-real-password") == 0;
    config_free(cfg);
    return ok;
}

/* ---- the disk ---- */

static int disk_fault_case(Fault fault)
{
    const char *path = TEST_TMP("save_fault.config");
    int ok = 1;
    Config *cfg = users_config(12);
    if (save_with(cfg, path, FAULT_NONE) != 0 || !holds(path, 12)) ok = 0;
    Bytes old = read_all(path);

    cfg->settings.font_size = 14;
    if (save_with(cfg, path, fault) != -1) { printf("  the failed save was reported as done\n"); ok = 0; }
    if (csf.streams != 1 || csf.closes != 1) {
        printf("  %d stream(s) opened, %d closed\n", csf.streams, csf.closes);
        ok = 0;
    }
    if (!same_bytes(path, &old)) { printf("  the user's file changed\n"); ok = 0; }
    if (!no_tmp(path)) { printf("  a temporary file was left\n"); ok = 0; }
    if (!holds(path, 12)) { printf("  the old settings no longer load\n"); ok = 0; }

    /* There is room again. */
    if (save_with(cfg, path, FAULT_NONE) != 0 || !holds(path, 14)) {
        printf("  the next save did not work\n");
        ok = 0;
    }
    if (!no_tmp(path)) ok = 0;
    free(old.data);
    config_free(cfg);
    (void)remove(path);
    return ok;
}

int test_config_save_disk_full_while_writing(void)
{
    TEST_BEGIN();
    ASSERT_TRUE(disk_fault_case(FAULT_WRITE));
    TEST_END();
}

int test_config_save_disk_full_on_close(void)
{
    TEST_BEGIN();
    ASSERT_TRUE(disk_fault_case(FAULT_CLOSE));
    TEST_END();
}

/* The very first save fails: no half a file that would load as the settings. */
int test_config_save_first_save_fails_leaves_nothing(void)
{
    TEST_BEGIN();
    const char *path = TEST_TMP("save_first.config");
    (void)remove(path);
    Config *cfg = users_config(12);
    ASSERT_EQ(save_with(cfg, path, FAULT_CLOSE), -1);
    ASSERT_EQ(file_size(path), -1);
    ASSERT_TRUE(no_tmp(path));
    ASSERT_EQ(save_with(cfg, path, FAULT_NONE), 0);
    ASSERT_TRUE(holds(path, 12));
    config_free(cfg);
    (void)remove(path);
    TEST_END();
}

/* The power can go right after a save: the new file is on the disk, whole,
 * before it takes the old one's name. */
int test_config_save_reaches_the_disk_before_the_rename(void)
{
    TEST_BEGIN();
    const char *path = TEST_TMP("save_sync.config");
    Config *cfg = users_config(12);
    ASSERT_EQ(save_with(cfg, path, FAULT_NONE), 0);
    const long old_size = file_size(path);
    (void)snprintf(cfg->settings.ai_system_notes, sizeof cfg->settings.ai_system_notes,
                   "a longer file than before");
    ASSERT_EQ(save_with(cfg, path, FAULT_NONE), 0);
    ASSERT_EQ(csf.syncs, 1);
    ASSERT_EQ(csf.path_size_at_sync, old_size);
    ASSERT_EQ(csf.tmp_size_at_sync, file_size(path));
    ASSERT_TRUE(file_size(path) > old_size);
    config_free(cfg);
    (void)remove(path);

    ASSERT_TRUE(disk_fault_case(FAULT_FLUSH));
    ASSERT_TRUE(disk_fault_case(FAULT_SYNC));
    TEST_END();
}

/* ---- the folder ---- */

int test_config_save_folder_missing(void)
{
    TEST_BEGIN();
    const char *dir = TEST_TMP("save_no_dir");
    const char *path = TEST_TMP("save_no_dir/nutshell.config");
    (void)csf_rmdir(dir);
    Config *cfg = users_config(12);
    ASSERT_EQ(config_save(cfg, path), -1);
    ASSERT_EQ(file_size(dir), -1);
    ASSERT_EQ(csf_mkdir(dir), 0);
    ASSERT_EQ(config_save(cfg, path), 0);
    ASSERT_TRUE(holds(path, 12));
    config_free(cfg);
    (void)remove(path);
    (void)csf_rmdir(dir);
    TEST_END();
}

/* Something that is no file sits where the temporary file goes: refused, and a
 * temporary file a crash left behind is no obstacle. */
int test_config_save_temporary_name_taken(void)
{
    TEST_BEGIN();
    const char *path = TEST_TMP("save_taken.config");
    const char *tmp = TEST_TMP("save_taken.config.tmp");
    Config *cfg = users_config(12);
    ASSERT_EQ(config_save(cfg, path), 0);
    Bytes old = read_all(path);
    cfg->settings.font_size = 14;
    ASSERT_EQ(csf_mkdir(tmp), 0);
    /* Not empty: on Linux remove() takes an empty folder away. */
    const char *inside = TEST_TMP("save_taken.config.tmp/x");
    FILE *f = test_fopen_private(inside);
    ASSERT_NOT_NULL(f);
    if (f) fclose(f);
    ASSERT_EQ(config_save(cfg, path), -1);
    ASSERT_TRUE(same_bytes(path, &old));
    (void)remove(inside);
    (void)csf_rmdir(tmp);

    f = test_fopen_private(tmp);
    ASSERT_NOT_NULL(f);
    if (f) { fputs("half a file, longer than nothing", f); fclose(f); }
    ASSERT_EQ(config_save(cfg, path), 0);
    ASSERT_TRUE(holds(path, 14));
    ASSERT_TRUE(no_tmp(path));
    free(old.data);
    config_free(cfg);
    (void)remove(path);
    TEST_END();
}

/* The rename fails with the old file in reach (nothing may have taken it away
 * first), or is refused: a read-only file on Windows, a folder in its place
 * everywhere. */
int test_config_save_rename_refused(void)
{
    TEST_BEGIN();
    ASSERT_TRUE(disk_fault_case(FAULT_RENAME));
    const char *path = TEST_TMP("save_rename.config");
    Config *cfg = users_config(12);
#ifdef _WIN32
    ASSERT_EQ(config_save(cfg, path), 0);
    Bytes old = read_all(path);
    ASSERT_TRUE(SetFileAttributesA(path, FILE_ATTRIBUTE_READONLY));
    cfg->settings.font_size = 14;
    ASSERT_EQ(config_save(cfg, path), -1);
    ASSERT_TRUE(same_bytes(path, &old));
    ASSERT_TRUE(no_tmp(path));
    ASSERT_TRUE(SetFileAttributesA(path, FILE_ATTRIBUTE_NORMAL));
    ASSERT_EQ(config_save(cfg, path), 0);
    ASSERT_TRUE(holds(path, 14));
    free(old.data);
    (void)remove(path);
#endif
    cfg->settings.font_size = 16;
    ASSERT_EQ(csf_mkdir(path), 0);
    ASSERT_EQ(config_save(cfg, path), -1);
    ASSERT_TRUE(no_tmp(path));
    ASSERT_EQ(csf_rmdir(path), 0);
    ASSERT_EQ(config_save(cfg, path), 0);
    ASSERT_TRUE(holds(path, 16));
    config_free(cfg);
    (void)remove(path);
    TEST_END();
}

/* ---- a damaged file that cannot be put aside ---- */

/* The only copy of what the user had: it is reported as unreadable, which keeps
 * the caller from saving over it, and not as a damaged file already set aside. */
int test_config_load_backup_refused_keeps_the_file(void)
{
    TEST_BEGIN();
    const char *dir = TEST_TMP("save_backup_dir");
    const char *path = TEST_TMP("save_backup_dir/nutshell.config");
    static const char damaged[] = "{ \"settings\": { \"font_size\": 17, ";
    (void)csf_mkdir(dir);
    FILE *f = test_fopen_private(path);
    ASSERT_NOT_NULL(f);
    if (f) { fputs(damaged, f); fclose(f); }
    Bytes old = read_all(path);
    ConfigLoadReport rep;

    int refused;
#ifdef _WIN32
    /* Another program has it open: it can be read, not renamed. */
    HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    refused = h != INVALID_HANDLE_VALUE;
#else
    int dfd = open(dir, O_RDONLY | O_DIRECTORY);
    refused = geteuid() != 0 && dfd >= 0 && fchmod(dfd, 0500) == 0;
#endif
    if (refused) {
        ASSERT_NULL(config_load_report(path, &rep));
        ASSERT_EQ(rep.status, CONFIG_LOAD_UNREADABLE);
        ASSERT_STR_EQ(rep.bad_path, "");
        ASSERT_TRUE(same_bytes(path, &old));
    } else {
        TEST_SKIP_PART("the rename cannot be refused here (root)");
    }
#ifdef _WIN32
    if (refused) CloseHandle(h);
#else
    if (dfd >= 0) { (void)fchmod(dfd, 0700); close(dfd); }
#endif

    /* Free again: put aside whole, and now a save may follow. */
    ASSERT_NULL(config_load_report(path, &rep));
    ASSERT_EQ(rep.status, CONFIG_LOAD_INVALID);
    ASSERT_TRUE(rep.bad_path[0] != '\0');
    ASSERT_TRUE(same_bytes(rep.bad_path, &old));
    ASSERT_EQ(file_size(path), -1);
    free(old.data);
    (void)remove(rep.bad_path);
    (void)csf_rmdir(dir);
    TEST_END();
}
