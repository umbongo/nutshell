/* tests/test_private_file_win.c -- the permissions of log files and folders
 * (src/core/private_file.c, and the Windows logger platform that uses it).
 * Built only by `make wintest`. */

#ifdef _WIN32

#include <windows.h>
#include <aclapi.h>
#include <sddl.h>
#include <errno.h>
#include <string.h>
#include "test_framework.h"
#include "private_file.h"
#include "local_pty.h"
#include "session_log.h"
#include "term.h"
#include "dlog.h"
#include "log_open_error.h"

/* Wine keeps no DACL: there is nothing to look at. */
static int under_wine(void)
{
    HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    return nt && GetProcAddress(nt, "wine_get_version") != NULL;
}

/* A file or folder's DACL as SDDL text, "" on failure. */
static void dacl_text(const char *path, char *out, size_t cap)
{
    PSECURITY_DESCRIPTOR sd = NULL;
    char *text = NULL;
    out[0] = '\0';
    if (GetNamedSecurityInfoA(path, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION,
                              NULL, NULL, NULL, NULL, &sd) != ERROR_SUCCESS)
        return;
    if (ConvertSecurityDescriptorToStringSecurityDescriptorA(
            sd, SDDL_REVISION_1, DACL_SECURITY_INFORMATION, &text, NULL)) {
        (void)snprintf(out, cap, "%s", text);
        LocalFree(text);
    }
    LocalFree(sd);
}

static int is_protected(const char *path)
{
    PSECURITY_DESCRIPTOR sd = NULL;
    SECURITY_DESCRIPTOR_CONTROL control = 0;
    DWORD revision = 0;
    if (GetNamedSecurityInfoA(path, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION,
                              NULL, NULL, NULL, NULL, &sd) != ERROR_SUCCESS)
        return 0;
    if (!GetSecurityDescriptorControl(sd, &control, &revision)) control = 0;
    LocalFree(sd);
    return (control & SE_DACL_PROTECTED) != 0;
}

/* 1 when the DACL is exactly three allow-all entries: this user, SYSTEM and
 * Administrators, each once. */
static int only_the_three(const char *path)
{
    union { TOKEN_USER u; unsigned char b[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE]; } user;
    unsigned char sys[SECURITY_MAX_SID_SIZE], adm[SECURITY_MAX_SID_SIZE];
    DWORD n = sizeof(sys), m = sizeof(adm), got = 0;
    HANDLE tok = NULL;
    PSECURITY_DESCRIPTOR sd = NULL;
    PACL acl = NULL;
    int seen[3] = { 0, 0, 0 };
    int ok = 1;

    if (!CreateWellKnownSid(WinLocalSystemSid, NULL, sys, &n) ||
        !CreateWellKnownSid(WinBuiltinAdministratorsSid, NULL, adm, &m) ||
        !OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok))
        return 0;
    if (!GetTokenInformation(tok, TokenUser, &user, sizeof(user), &got)) ok = 0;
    CloseHandle(tok);
    if (!ok || GetNamedSecurityInfoA(path, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION,
                                     NULL, NULL, &acl, NULL, &sd) != ERROR_SUCCESS)
        return 0;
    if (!acl || acl->AceCount != 3) ok = 0;
    for (DWORD i = 0; ok && i < 3; i++) {
        void *ace = NULL;
        if (!GetAce(acl, i, &ace)) { ok = 0; break; }
        ACCESS_ALLOWED_ACE *a = (ACCESS_ALLOWED_ACE *)ace;
        PSID sid = (PSID)&a->SidStart;
        if (a->Header.AceType != ACCESS_ALLOWED_ACE_TYPE || a->Mask != FILE_ALL_ACCESS) ok = 0;
        else if (EqualSid(sid, user.u.User.Sid)) seen[0]++;
        else if (EqualSid(sid, sys)) seen[1]++;
        else if (EqualSid(sid, adm)) seen[2]++;
    }
    LocalFree(sd);
    return ok && seen[0] == 1 && seen[1] == 1 && seen[2] == 1;
}

static void slurp(const char *path, char *out, size_t cap)
{
    size_t n = 0;
    FILE *f = fopen(path, "rb");
    if (f) {
        n = fread(out, 1u, cap - 1u, f);
        fclose(f);
    }
    out[n] = '\0';
}

static int put(FILE *f, const char *text)
{
    return f && fputs(text, f) >= 0 && fflush(f) == 0;
}

int test_private_file_new_log_is_private(void)
{
    TEST_BEGIN();
    if (under_wine()) TEST_SKIP("Wine keeps no DACL");
    const char *path = TEST_TMP("pf_new.log");
    DeleteFileA(path);
    int unrestricted = -1;
    FILE *f = private_fopen_append(path, &unrestricted);
    ASSERT_NOT_NULL(f);
    if (f) fclose(f);
    ASSERT_EQ(unrestricted, 0);
    ASSERT_TRUE(is_protected(path));
    ASSERT_TRUE(only_the_three(path));
    DeleteFileA(path);
    TEST_END();
}

int test_private_file_existing_log_keeps_its_permissions(void)
{
    TEST_BEGIN();
    const char *path = TEST_TMP("pf_old.log");
    DeleteFileA(path);
    FILE *f = fopen(path, "wb");
    ASSERT_TRUE(put(f, "old\n"));
    if (f) fclose(f);
    char before[1024], after[1024], text[64];
    dacl_text(path, before, sizeof(before));
    int unrestricted = -1;
    f = private_fopen_append(path, &unrestricted);
    ASSERT_TRUE(put(f, "new\n"));
    if (f) fclose(f);
    ASSERT_EQ(unrestricted, 0);
    dacl_text(path, after, sizeof(after));
    ASSERT_STR_EQ(before, after);
    slurp(path, text, sizeof(text));
    ASSERT_STR_EQ(text, "old\nnew\n");
    DeleteFileA(path);
    TEST_END();
}

int test_private_file_appends_and_can_be_read_while_open(void)
{
    TEST_BEGIN();
    const char *path = TEST_TMP("pf_append.log");
    char text[64];
    DeleteFileA(path);
    FILE *f = private_fopen_append(path, NULL);
    ASSERT_TRUE(put(f, "a\n"));                 /* binary: no CR added */
    if (f) fclose(f);
    f = private_fopen_append(path, NULL);
    ASSERT_TRUE(put(f, "b\n"));
    slurp(path, text, sizeof(text));            /* a second reader, still open */
    ASSERT_STR_EQ(text, "a\nb\n");
    FILE *g = private_fopen_append(path, NULL); /* and a second writer, as fopen allows */
    ASSERT_TRUE(put(g, "c\n"));
    if (g) fclose(g);
    ASSERT_TRUE(put(f, "d\n"));                 /* each write goes to the end */
    if (f) fclose(f);
    slurp(path, text, sizeof(text));
    ASSERT_STR_EQ(text, "a\nb\nc\nd\n");
    DeleteFileA(path);
    TEST_END();
}

int test_private_file_missing_folder_reads_as_before(void)
{
    TEST_BEGIN();
    const char *path = TEST_TMP("pf_no_such_folder\\x.log");
    errno = 0;
    FILE *plain = fopen(path, "ab");
    int want = errno;
    ASSERT_NULL(plain);
    errno = 0;
    FILE *f = private_fopen_append(path, NULL);
    int got = errno;
    ASSERT_NULL(f);
    ASSERT_EQ(got, ENOENT);
    ASSERT_EQ(got, want);
    char a[768], b[768];
    (void)log_open_error_text(path, want, a, sizeof(a));
    (void)log_open_error_text(path, got, b, sizeof(b));
    ASSERT_STR_EQ(a, b);
    TEST_END();
}

int test_private_file_without_acls_still_logs(void)
{
    TEST_BEGIN();
    const char *path = TEST_TMP("pf_noacl.log");
    char text[64];
    DeleteFileA(path);
    int unrestricted = -1;
    private_file_fail_acl_for_test(1);
    FILE *f = private_fopen_append(path, &unrestricted);
    ASSERT_TRUE(put(f, "x\n"));
    if (f) fclose(f);
    ASSERT_EQ(unrestricted, 1);
    ASSERT_FALSE(is_protected(path));
    /* a file already there is not newly unrestricted */
    f = private_fopen_append(path, &unrestricted);
    ASSERT_NOT_NULL(f);
    if (f) fclose(f);
    ASSERT_EQ(unrestricted, 0);
    private_file_fail_acl_for_test(0);
    slurp(path, text, sizeof(text));
    ASSERT_STR_EQ(text, "x\n");
    DeleteFileA(path);
    TEST_END();
}

int test_private_file_folders(void)
{
    TEST_BEGIN();
    const char *dir = TEST_TMP("pf_dir");
    const char *inside = TEST_TMP("pf_dir\\plain.txt");
    char before[1024], after[1024];
    DeleteFileA(inside);
    RemoveDirectoryA(dir);

    dacl_text(TEST_TMP_DIR, before, sizeof(before));
    ASSERT_FALSE(private_create_dir(TEST_TMP_DIR));
    ASSERT_EQ(GetLastError(), ERROR_ALREADY_EXISTS);
    dacl_text(TEST_TMP_DIR, after, sizeof(after));
    ASSERT_STR_EQ(before, after);

    ASSERT_TRUE(private_create_dir(dir));
    if (under_wine()) TEST_SKIP_PART("Wine keeps no DACL");
    else {
        ASSERT_TRUE(is_protected(dir));
        ASSERT_TRUE(only_the_three(dir));
        FILE *f = fopen(inside, "wb");          /* what is put there inherits */
        ASSERT_TRUE(put(f, "y"));
        if (f) fclose(f);
        ASSERT_TRUE(only_the_three(inside));
    }
    DeleteFileA(inside);
    RemoveDirectoryA(dir);
    TEST_END();
}

/* The debug and issue logs: the two write sites and the folder they make. */
int test_private_file_debug_log_platform(void)
{
    TEST_BEGIN();
    const DlogPlatform *p = dlog_platform_system();
    const char *top = TEST_TMP("pf_dl");
    const char *dir = TEST_TMP("pf_dl\\logs");
    const char *log = TEST_TMP("pf_dl\\logs\\nutshell-a.log");
    const char *issue = TEST_TMP("pf_dl\\logs\\nutshell-a.issue1.log");
    char text[64];
    DeleteFileA(log);
    DeleteFileA(issue);
    RemoveDirectoryA(dir);
    RemoveDirectoryA(top);

    ASSERT_EQ(p->mkdir_p(dir), 0);
    ASSERT_EQ(p->mkdir_p(dir), 0);
    void *h = NULL;
    unsigned long long size = 0;
    ASSERT_EQ(p->file_open(log, &h, &size), 0);
    if (h) {
        ASSERT_EQ(p->file_write(h, "one", 3), 0);
        ASSERT_EQ(p->file_read(log, 0, text, sizeof(text)), 3);   /* the AI's query reads it */
        p->file_close(h);
    }
    ASSERT_EQ(p->file_write_all(issue, "two", 3), 0);
    if (under_wine()) TEST_SKIP_PART("Wine keeps no DACL");
    else {
        ASSERT_FALSE(is_protected(top));        /* only the log folder itself */
        ASSERT_TRUE(only_the_three(dir));
        ASSERT_TRUE(is_protected(dir));
        ASSERT_TRUE(is_protected(log));
        ASSERT_TRUE(only_the_three(log));
        ASSERT_TRUE(is_protected(issue));
        ASSERT_TRUE(only_the_three(issue));
    }
    ASSERT_EQ(p->remove_file(log), 0);          /* retention */
    ASSERT_EQ(p->remove_file(issue), 0);
    RemoveDirectoryA(dir);
    RemoveDirectoryA(top);
    TEST_END();
}

/* A share reached with another account: the server does not know the user the
 * permissions name, so a new file or folder would be shut to its maker. */
int test_private_file_on_a_server_that_does_not_know_the_user(void)
{
    TEST_BEGIN();
    if (under_wine()) TEST_SKIP("Wine keeps no DACL");
    const char *path = TEST_TMP("pf_foreign.log");
    char text[64];
    for (int mode = 1; mode <= 2; mode++) {     /* found out before, and by the file itself */
        DeleteFileA(path);
        private_file_foreign_user_for_test(mode);
        int unrestricted = -1;
        FILE *f = private_fopen_append(path, &unrestricted);
        private_file_foreign_user_for_test(0);
        ASSERT_TRUE(put(f, "a\n"));
        if (f) fclose(f);
        ASSERT_EQ(unrestricted, 1);
        ASSERT_FALSE(is_protected(path));
        f = private_fopen_append(path, &unrestricted);    /* the next run */
        ASSERT_TRUE(put(f, "b\n"));
        if (f) fclose(f);
        slurp(path, text, sizeof(text));
        ASSERT_STR_EQ(text, "a\nb\n");
    }
    DeleteFileA(path);
    TEST_END();
}

/* A file that was there is neither deleted nor changed when it cannot be opened. */
int test_private_file_refused_log_is_left_alone(void)
{
    TEST_BEGIN();
    const char *path = TEST_TMP("pf_refused.log");
    char text[64];
    DeleteFileA(path);
    FILE *f = fopen(path, "wb");
    ASSERT_TRUE(put(f, "old"));
    if (f) fclose(f);
    ASSERT_TRUE(SetFileAttributesA(path, FILE_ATTRIBUTE_READONLY));
    for (int mode = 1; mode <= 2; mode++) {
        private_file_foreign_user_for_test(mode);
        int unrestricted = -1;
        f = private_fopen_append(path, &unrestricted);
        const int err = errno;
        private_file_foreign_user_for_test(0);
        ASSERT_NULL(f);
        if (f) fclose(f);
        ASSERT_EQ(err, EACCES);
        ASSERT_EQ(unrestricted, 0);
    }
    slurp(path, text, sizeof(text));
    ASSERT_STR_EQ(text, "old");
    ASSERT_TRUE(SetFileAttributesA(path, FILE_ATTRIBUTE_NORMAL));
    DeleteFileA(path);
    TEST_END();
}

static int entries_in(const char *pattern)
{
    WIN32_FIND_DATAA fd;
    int n = 0;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do n++; while (FindNextFileA(h, &fd));
    FindClose(h);
    return n;
}

/* The same for a folder made there, and for the debug and issue logs. */
int test_private_file_folder_on_such_a_server_is_usable(void)
{
    TEST_BEGIN();
    if (under_wine()) TEST_SKIP("Wine keeps no DACL");
    const DlogPlatform *p = dlog_platform_system();
    const char *dir = TEST_TMP("pf_fdir");
    const char *log = TEST_TMP("pf_fdir\\nutshell-a.log");
    const char *issue = TEST_TMP("pf_fdir\\nutshell-a.issue1.log");
    char text[64];
    DeleteFileA(log);
    DeleteFileA(issue);
    RemoveDirectoryA(dir);

    private_file_foreign_user_for_test(1);
    ASSERT_EQ(p->mkdir_p(dir), 0);
    void *h = NULL;
    unsigned long long size = 0;
    ASSERT_EQ(p->file_open(log, &h, &size), 0);
    if (h) {
        ASSERT_EQ(p->file_write(h, "one", 3), 0);
        ASSERT_EQ(p->file_read(log, 0, text, sizeof(text)), 3);
        p->file_close(h);
    }
    h = NULL;
    ASSERT_EQ(p->file_open(log, &h, &size), 0);          /* opened again: appended to */
    ASSERT_EQ((int)size, 3);
    if (h) p->file_close(h);
    ASSERT_EQ(p->file_write_all(issue, "two", 3), 0);
    ASSERT_EQ(p->file_read(issue, 0, text, sizeof(text)), 3);
    private_file_foreign_user_for_test(0);
    ASSERT_FALSE(is_protected(dir));
    ASSERT_EQ(entries_in(TEST_TMP("pf_fdir\\*")), 4);     /* ".", "..", the two: no trial file left */
    ASSERT_EQ(entries_in(TEST_TMP("*.nutshell-trial")), 0);
    DeleteFileA(log);

    DeleteFileA(issue);
    RemoveDirectoryA(dir);
    TEST_END();
}

#endif /* _WIN32 */

/* A session log that really cannot be written: another handle locks the file,
 * the failure a write meets on the real file system. The output goes in by the
 * local shell's poll path. */
int test_session_log_locked_file_fails_and_is_due_once(void)
{
    TEST_BEGIN();
    char dir[MAX_PATH], path[MAX_PATH + 64];
    ASSERT_TRUE(GetTempPathA(sizeof(dir), dir) > 0u);
    (void)snprintf(path, sizeof(path), "%snutshell_locked_log_%lu.log", dir,
                   (unsigned long)GetCurrentProcessId());
    (void)DeleteFileA(path);
    int unrestricted = 0;
    FILE *f = private_fopen_append(path, &unrestricted);
    ASSERT_NOT_NULL(f);
    Terminal *t = term_init(24, 80, 100);
    ASSERT_NOT_NULL(t);

    local_pty_deliver(t, f, "before\r\n", 8);
    ASSERT_FALSE(session_log_failed(&t->log));

    HANDLE h = CreateFileA(path, GENERIC_READ | GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    ASSERT_TRUE(h != INVALID_HANDLE_VALUE);
    OVERLAPPED ov;
    memset(&ov, 0, sizeof(ov));
    ASSERT_TRUE(LockFileEx(h, LOCKFILE_EXCLUSIVE_LOCK, 0, MAXDWORD, MAXDWORD, &ov));

    int shown = 0;
    for (int poll = 0; poll < 5; poll++) {
        local_pty_deliver(t, f, "lost\r\n", 6);
        if (session_log_notice_due(&t->log)) {
            session_log_notice_told(&t->log);
            shown++;
        }
    }
    ASSERT_TRUE(session_log_failed(&t->log));
    ASSERT_EQ(shown, 1);
    ASSERT_TRUE(session_log_errno(&t->log) != 0);

    /* Space comes back: logging goes on, and no second notice. */
    ASSERT_TRUE(UnlockFileEx(h, 0, MAXDWORD, MAXDWORD, &ov));
    CloseHandle(h);
    clearerr(f);
    local_pty_deliver(t, f, "after\r\n", 7);
    ASSERT_FALSE(session_log_notice_due(&t->log));
    fclose(f);
    char got[256];
    FILE *r = fopen(path, "rb");
    ASSERT_NOT_NULL(r);
    size_t n = fread(got, 1u, sizeof(got) - 1u, r);
    fclose(r);
    got[n] = '\0';
    ASSERT_TRUE(strstr(got, "before") != NULL);
    ASSERT_TRUE(strstr(got, "after") != NULL);
    term_free(t);
    (void)DeleteFileA(path);
    TEST_END();
}
