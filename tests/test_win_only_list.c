/* Every "_win.c" file under tests/ must be named in the Makefile's WIN_ONLY_TESTS.
 *
 * Those files compile only into the Wine/Windows harness (WIN_TEST_SRCS).
 * One missing from WIN_ONLY_TESTS is picked up by the wildcard of the native
 * test build, which on a Windows host then tries to compile and link it
 * (missed in PR #93 and PR #106). This reads the Makefile and the tests
 * directory and names each file that is on disk and not in the list.
 *
 * Like the README check in test_shortcuts.c, it runs from the repository
 * root; from anywhere else it skips, except under CI (checks.yml sets
 * CI: true), where an unreadable file fails. */
#include "test_framework.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>

#define WOL_MAX_FILES 512
#define WOL_NAME_MAX  128

/* Whole file, as bytes; NULL when it cannot be read. */
static char *wol_read_whole(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long len = ftell(f);
    if (len < 0 || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    char *buf = (char *)malloc((size_t)len + 1u);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1u, (size_t)len, f);
    fclose(f);
    buf[got] = '\0';
    return buf;
}

static int wol_is_space(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

/* Collect the words of the WIN_ONLY_TESTS assignment (continued lines joined
 * by a trailing backslash, LF or CRLF) into names. Returns the count. */
static size_t wol_parse_named(const char *mk, const char *key, char names[][WOL_NAME_MAX], size_t cap)
{
    size_t n = 0u;
    const char *p = mk;
    for (;;) {
        p = strstr(p, key);
        if (!p) return 0u;
        /* the assignment: at a line start, followed by optional blanks and '=' */
        int at_start = (p == mk || p[-1] == '\n');
        const char *q = p + strlen(key);
        while (*q == ' ' || *q == '\t') q++;
        if (at_start && *q == '=') { p = q + 1; break; }
        p += strlen(key);
    }
    for (;;) {
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '\0') break;
        if (*p == '\\' && (p[1] == '\n' || (p[1] == '\r' && p[2] == '\n'))) {
            p += (p[1] == '\r') ? 3 : 2;      /* continuation: go on */
            continue;
        }
        if (*p == '\r' || *p == '\n') break;  /* end of the assignment */
        const char *s = p;
        while (*p && !wol_is_space(*p)) p++;
        size_t len = (size_t)(p - s);
        if (len > 0u && len < WOL_NAME_MAX && n < cap) {
            memcpy(names[n], s, len);
            names[n][len] = '\0';
            n++;
        }
    }
    return n;
}

static size_t wol_parse_list(const char *mk, char names[][WOL_NAME_MAX], size_t cap)
{
    return wol_parse_named(mk, "WIN_ONLY_TESTS", names, cap);
}

static int wol_in_list(char names[][WOL_NAME_MAX], size_t n, const char *path)
{
    for (size_t i = 0u; i < n; i++)
        if (strcmp(names[i], path) == 0) return 1;
    return 0;
}

int test_win_only_list_every_win_file_is_listed(void)
{
    TEST_BEGIN();
    char *mk = wol_read_whole("Makefile");
    DIR *d = opendir("tests");
    if (!mk || !d) {
        const char *ci = getenv("CI");
        if (ci && ci[0]) {
            printf("  Makefile or tests/ not readable from the working directory under CI\n");
            ASSERT_TRUE(0);
        } else {
            printf("  [win_only_list] Makefile or tests/ not readable from cwd -- skipping\n");
        }
        if (d) closedir(d);
        free(mk);
        TEST_END();
    }

    static char names[WOL_MAX_FILES][WOL_NAME_MAX];
    size_t n = wol_parse_list(mk, names, WOL_MAX_FILES);
    free(mk);

    /* the parser itself: a list that parsed to nothing would pass vacuously */
    ASSERT_TRUE(n >= 10u);
    ASSERT_TRUE(wol_in_list(names, n, "tests/win_runner.c"));

    struct dirent *de;
    size_t win_files = 0u;
    while ((de = readdir(d)) != NULL) {
        size_t len = strlen(de->d_name);
        if (len < 7u || strcmp(de->d_name + len - 6u, "_win.c") != 0) continue;
        char path[WOL_NAME_MAX];
        if (snprintf(path, sizeof path, "tests/%s", de->d_name) >= (int)sizeof path) continue;
        win_files++;
        if (!wol_in_list(names, n, path)) {
            printf("  %s is not in WIN_ONLY_TESTS in the Makefile\n", path);
            ASSERT_TRUE(0);
        }
    }
    closedir(d);
    ASSERT_TRUE(win_files > 0u);
    TEST_END();
}

/* A search of the whole desktop in a Win32 test can find, type into and close
 * a dialog of a Nutshell the user has open: own_window() (win_own_window.h)
 * sees only the test's own windows. FindWindowEx is fine under a parent. */
static const char *wol_desktop_search(const char *text)
{
    static const char *const calls[] = {
        "FindWindow(", "FindWindowA(", "FindWindowW(", "EnumWindows(",
        "FindWindowEx(NULL", "FindWindowExA(NULL", "FindWindowExW(NULL",
    };
    static const char control[] = "FindWindowA(DECOY_CLS";   /* own_window's own test */
    for (size_t i = 0u; i < sizeof calls / sizeof calls[0]; i++)
        for (const char *p = text; (p = strstr(p, calls[i])) != NULL; p++)
            if (strncmp(p, control, sizeof control - 1u) != 0) return calls[i];
    return NULL;
}

int test_win_only_no_desktop_wide_window_search(void)
{
    TEST_BEGIN();
    ASSERT_NOT_NULL(wol_desktop_search("HWND d = FindWindowA(CLS, NULL);"));
    ASSERT_NOT_NULL(wol_desktop_search("w = FindWindowExA(NULL, w, CLS, NULL)"));
    ASSERT_NULL(wol_desktop_search("FindWindowExA(dlg, NULL, \"EDIT\", NULL)"));

    DIR *d = opendir("tests");
    if (!d) {
        const char *ci = getenv("CI");
        ASSERT_FALSE(ci && ci[0]);
        printf("  [win_only_list] tests/ not readable from cwd -- skipping\n");
        TEST_END();
    }
    struct dirent *de;
    size_t files = 0u;
    while ((de = readdir(d)) != NULL) {
        size_t len = strlen(de->d_name);
        if (len < 3u || strcmp(de->d_name + len - 2u, ".c") != 0) continue;
        if (strcmp(de->d_name, "test_win_only_list.c") == 0) continue;   /* names the calls */
        char path[WOL_NAME_MAX];
        if (snprintf(path, sizeof path, "tests/%s", de->d_name) >= (int)sizeof path) continue;
        char *text = wol_read_whole(path);
        ASSERT_NOT_NULL(text);
        const char *hit = text ? wol_desktop_search(text) : NULL;
        if (hit) {
            printf("  %s calls %s...): use own_window()\n", path, hit);
            ASSERT_TRUE(0);
        }
        free(text);
        files++;
    }
    closedir(d);
    ASSERT_TRUE(files > 0u);
    TEST_END();
}

/* Headers a harness-linked src/ui file includes for types or constants only:
 * the Makefile leaves their .c out of WIN_TEST_SRCS on purpose, and the link
 * would fail if a harness file called them. */
static const char *const wol_type_only[] = {
    "src/core/chat_approval.c",
    "src/core/ai_prompt.c",
    "src/core/app_font.c",
};

static int wol_allowed(const char *c)
{
    for (size_t i = 0u; i < sizeof wol_type_only / sizeof wol_type_only[0]; i++)
        if (strcmp(wol_type_only[i], c) == 0) return 1;
    return 0;
}

/* Does src/<dir>/<base>.c exist? */
static int wol_exists(const char *c)
{
    FILE *f = fopen(c, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
}

/* Every project header a src/ui file in WIN_TEST_SRCS includes whose .c lives
 * in src/core, src/term, src/config or src/crypto must have that .c in
 * WIN_TEST_SRCS too (or be in wol_type_only): the harness links only that
 * list, so a missing one is an undefined reference at the Wine/MinGW link,
 * which nothing else catches before the build. Returns the number missing;
 * *checked counts the src/ui files read. */
static int wol_check_includes(char names[][WOL_NAME_MAX], size_t n, size_t *checked)
{
    static const char *const dirs[] = { "core", "term", "config", "crypto" };
    int missing = 0;
    for (size_t i = 0u; i < n; i++) {
        if (strncmp(names[i], "src/ui/", 7) != 0) continue;
        char *src = wol_read_whole(names[i]);
        if (!src) { printf("  %s (in WIN_TEST_SRCS) not readable\n", names[i]); missing++; continue; }
        (*checked)++;
        const char *p = src;
        while ((p = strstr(p, "#include \"")) != NULL) {
            p += 10;
            const char *e = strchr(p, '"');
            if (!e) break;
            size_t len = (size_t)(e - p);
            if (len < 3u || strncmp(e - 2, ".h", 2) != 0) { p = e; continue; }
            const char *slash = NULL;
            for (const char *q = p; q < e; q++) if (*q == '/') slash = q;
            const char *base = slash ? slash + 1 : p;
            size_t blen = (size_t)(e - base) - 2u;
            for (size_t d = 0u; d < sizeof dirs / sizeof dirs[0]; d++) {
                char c[WOL_NAME_MAX];
                int w = snprintf(c, sizeof c, "src/%s/%.*s.c", dirs[d], (int)blen, base);
                if (w < 0 || (size_t)w >= sizeof c) continue;
                if (!wol_exists(c) || wol_in_list(names, n, c) || wol_allowed(c)) continue;
                printf("  %s includes %.*s, but %s is not in WIN_TEST_SRCS\n",
                       names[i], (int)len, p, c);
                missing++;
            }
            p = e;
        }
        free(src);
    }
    return missing;
}

int test_win_test_srcs_cover_ui_includes(void)
{
    TEST_BEGIN();
    char *mk = wol_read_whole("Makefile");
    if (!mk) {
        const char *ci = getenv("CI");
        if (ci && ci[0]) {
            printf("  Makefile not readable from the working directory under CI\n");
            ASSERT_TRUE(0);
        } else {
            printf("  [win_test_srcs] Makefile not readable from cwd -- skipping\n");
        }
        TEST_END();
    }
    static char names[WOL_MAX_FILES][WOL_NAME_MAX];
    size_t n = wol_parse_named(mk, "WIN_TEST_SRCS", names, WOL_MAX_FILES);
    free(mk);

    /* the parser itself: an empty parse would pass vacuously */
    ASSERT_TRUE(n >= 50u);
    ASSERT_TRUE(wol_in_list(names, n, "tests/win_runner.c"));

    /* the check itself: a list lacking a file chat_listview.c needs must fail */
    {
        static char fake[WOL_MAX_FILES][WOL_NAME_MAX];
        size_t m = 0u;
        for (size_t i = 0u; i < n && m < WOL_MAX_FILES; i++) {
            if (strcmp(names[i], "src/core/chat_turn.c") == 0) continue;
            memcpy(fake[m++], names[i], WOL_NAME_MAX);
        }
        size_t chk = 0u;
        ASSERT_TRUE(wol_check_includes(fake, m, &chk) > 0);
    }

    size_t checked = 0u;
    ASSERT_EQ(wol_check_includes(names, n, &checked), 0);
    ASSERT_TRUE(checked > 10u);
    TEST_END();
}
