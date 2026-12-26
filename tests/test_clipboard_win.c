/* tests/test_clipboard_win.c -- clip_open() waits out another program that
 * has the clipboard for a moment, and gives up on one that keeps it. Built
 * only by `make wintest`. */

#ifdef _WIN32

#include <windows.h>
#include "test_framework.h"
#include "clipboard.h"

/* Another "program": a thread with its own window that opens the clipboard,
 * says so, and lets go after hold_ms or when `release` is set. */
typedef struct {
    HANDLE opened;
    HANDLE release;
    DWORD  hold_ms;
    int    ok;
} Holder;

static DWORD WINAPI holder_thread(LPVOID p)
{
    Holder *h = (Holder *)p;
    HWND w = CreateWindowA("STATIC", "", 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, NULL, NULL);
    h->ok = w && clip_open(w);
    SetEvent(h->opened);
    if (h->ok) {
        WaitForSingleObject(h->release, h->hold_ms);
        CloseClipboard();
    }
    if (w) DestroyWindow(w);
    return 0;
}

static HANDLE hold_clipboard(Holder *h, DWORD hold_ms)
{
    memset(h, 0, sizeof *h);
    h->hold_ms = hold_ms;
    h->opened = CreateEventW(NULL, TRUE, FALSE, NULL);
    h->release = CreateEventW(NULL, TRUE, FALSE, NULL);
    HANDLE t = CreateThread(NULL, 0, holder_thread, h, 0, NULL);
    if (t) WaitForSingleObject(h->opened, 5000);
    return t;
}

static void let_go(Holder *h, HANDLE t)
{
    SetEvent(h->release);
    if (t) {
        WaitForSingleObject(t, INFINITE);
        CloseHandle(t);
    }
    CloseHandle(h->opened);
    CloseHandle(h->release);
}

int test_clipboard_win_open_waits_for_a_brief_holder(void)
{
    TEST_BEGIN();
    HWND w = CreateWindowA("STATIC", "", 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, NULL, NULL);
    ASSERT_NOT_NULL(w);
    Holder h;
    HANDLE t = hold_clipboard(&h, 20);
    ASSERT_NOT_NULL(t);
    ASSERT_TRUE(h.ok);
    ASSERT_EQ(clip_copy_utf8(w, "after the wait", 14), 1);
    let_go(&h, t);
    DestroyWindow(w);
    TEST_END();
}

int test_clipboard_win_open_gives_up_on_a_long_holder(void)
{
    TEST_BEGIN();
    HWND w = CreateWindowA("STATIC", "", 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, NULL, NULL);
    ASSERT_NOT_NULL(w);
    Holder h;
    HANDLE t = hold_clipboard(&h, 10000);
    ASSERT_NOT_NULL(t);
    ASSERT_TRUE(h.ok);
    if (h.ok) {
        const DWORD t0 = GetTickCount();
        const int got = clip_open(w);
        const DWORD took = GetTickCount() - t0;
        ASSERT_EQ(got, 0);
        if (got) CloseClipboard();
        ASSERT_TRUE(took >= 100);       /* it did wait */
        ASSERT_TRUE(took < 5000);       /* and the window is not frozen for long */
    }
    let_go(&h, t);
    DestroyWindow(w);
    TEST_END();
}

#endif /* _WIN32 */
