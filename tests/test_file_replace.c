#include "test_framework.h"
#include "config.h"
#include "file_replace.h"
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#endif

#define FR_TMP TEST_TMP("nutshell_file_replace.tmp")
#define FR_DST TEST_TMP("nutshell_file_replace.txt")
#define FR_CFG TEST_TMP("nutshell_file_replace.config")
#define FR_CFG_TMP TEST_TMP("nutshell_file_replace.config.tmp")

static void fr_put(const char *path, const char *text)
{
    FILE *f = test_fopen_private(path);
    if (f) { fputs(text, f); fclose(f); }
}

/* 1 when path holds exactly text; 0 otherwise, a missing file included. */
static int fr_is(const char *path, const char *text)
{
    char buf[64] = "";
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    const size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    return n == strlen(text) && memcmp(buf, text, n) == 0;
}

static int fr_exists(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (f) fclose(f);
    return f != NULL;
}

int test_file_replace_replaces_and_creates(void)
{
    TEST_BEGIN();
    fr_put(FR_TMP, "new");
    fr_put(FR_DST, "old");
    ASSERT_EQ(file_replace(FR_TMP, FR_DST), 0);
    ASSERT_TRUE(fr_is(FR_DST, "new"));
    ASSERT_TRUE(!fr_exists(FR_TMP));

    (void)remove(FR_DST);
    fr_put(FR_TMP, "first");
    ASSERT_EQ(file_replace(FR_TMP, FR_DST), 0);
    ASSERT_TRUE(fr_is(FR_DST, "first"));

    /* No temp file: refused, and the real one stays. */
    ASSERT_EQ(file_replace(FR_TMP, FR_DST), -1);
    ASSERT_TRUE(fr_is(FR_DST, "first"));
    (void)remove(FR_DST);
    TEST_END();
}

#ifdef _WIN32
/* Opens path as a scanner does, readable by others but not replaceable. */
static HANDLE fr_hold(const char *path)
{
    return CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL,
                       OPEN_EXISTING, 0, NULL);
}

static DWORD WINAPI fr_let_go(LPVOID held)
{
    Sleep(40);
    CloseHandle((HANDLE)held);
    return 0;
}

/* Runs file_replace() while `held` is open for the first 40 ms of it; -2 when
 * the test itself could not set that up. */
static int fr_replace_while_held(const char *held)
{
    HANDLE h = fr_hold(held);
    if (h == INVALID_HANDLE_VALUE) return -2;
    HANDLE t = CreateThread(NULL, 0, fr_let_go, h, 0, NULL);
    if (!t) { CloseHandle(h); return -2; }
    const int rc = file_replace(FR_TMP, FR_DST);
    WaitForSingleObject(t, INFINITE);
    CloseHandle(t);
    return rc;
}
#endif

/* Another program has the real file, or the temp file, open for a moment. */
int test_file_replace_waits_for_a_held_file(void)
{
    TEST_BEGIN();
#ifdef _WIN32
    const char *const held[] = { FR_DST, FR_TMP };
    for (int i = 0; i < 2; i++) {
        fr_put(FR_TMP, "new");
        fr_put(FR_DST, "old");
        ASSERT_EQ(fr_replace_while_held(held[i]), 0);
        ASSERT_TRUE(fr_is(FR_DST, "new"));
        ASSERT_TRUE(!fr_exists(FR_TMP));
    }
    (void)remove(FR_TMP);
    (void)remove(FR_DST);
#endif
    TEST_END();
}

/* Held for good: gives up, and leaves both files as they were. */
int test_file_replace_gives_up_on_a_file_held_for_good(void)
{
    TEST_BEGIN();
#ifdef _WIN32
    fr_put(FR_TMP, "new");
    fr_put(FR_DST, "old");
    HANDLE h = fr_hold(FR_DST);
    ASSERT_TRUE(h != INVALID_HANDLE_VALUE);
    ASSERT_EQ(file_replace(FR_TMP, FR_DST), -1);
    CloseHandle(h);
    ASSERT_TRUE(fr_is(FR_DST, "old"));
    ASSERT_TRUE(fr_is(FR_TMP, "new"));
    (void)remove(FR_TMP);
    (void)remove(FR_DST);
#endif
    TEST_END();
}

/* A read-only file will not become writable by waiting: no half second lost. */
int test_file_replace_does_not_wait_for_a_read_only_file(void)
{
    TEST_BEGIN();
#ifdef _WIN32
    fr_put(FR_TMP, "new");
    fr_put(FR_DST, "old");
    ASSERT_TRUE(SetFileAttributesA(FR_DST, FILE_ATTRIBUTE_READONLY));
    const ULONGLONG start = GetTickCount64();
    ASSERT_EQ(file_replace(FR_TMP, FR_DST), -1);
    ASSERT_TRUE(GetTickCount64() - start < 200u);
    ASSERT_TRUE(fr_is(FR_DST, "old"));
    (void)SetFileAttributesA(FR_DST, FILE_ATTRIBUTE_NORMAL);
    (void)remove(FR_TMP);
    (void)remove(FR_DST);
#endif
    TEST_END();
}

#ifdef _WIN32
/* As fr_let_go(), but the 40 ms start once the save has made its temp file,
 * so the first rename is refused however long the save took to get there. */
static DWORD WINAPI fr_let_go_after_tmp(LPVOID held)
{
    for (int i = 0; i < 1000 && !fr_exists(FR_CFG_TMP); i++) Sleep(1);
    return fr_let_go(held);
}
#endif

/* The save the user sees: a setting changed while the config is held. */
int test_config_save_waits_for_a_held_config(void)
{
    TEST_BEGIN();
#ifdef _WIN32
    Config *cfg = config_new_default();
    fr_put(FR_CFG, "old");
    HANDLE h = fr_hold(FR_CFG);
    ASSERT_TRUE(h != INVALID_HANDLE_VALUE);
    (void)remove(FR_CFG_TMP);
    HANDLE t = CreateThread(NULL, 0, fr_let_go_after_tmp, h, 0, NULL);
    ASSERT_NOT_NULL(t);
    ASSERT_EQ(config_save(cfg, FR_CFG), 0);
    if (t) { WaitForSingleObject(t, INFINITE); CloseHandle(t); }
    ASSERT_TRUE(!fr_is(FR_CFG, "old"));
    ASSERT_TRUE(!fr_exists(FR_CFG_TMP));
    config_free(cfg);
    (void)remove(FR_CFG);
#endif
    TEST_END();
}
