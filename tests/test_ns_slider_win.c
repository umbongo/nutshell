/* tests/test_ns_slider_win.c -- Win32 tests for the themed slider
 * (src/ui/ns_slider.c). Built only by `make wintest`. */

#ifdef _WIN32

#include <windows.h>
#include <commctrl.h>
#include "test_framework.h"
#include "ns_slider.h"

static int g_changed;
static int g_last_id;

static LRESULT CALLBACK count_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_COMMAND && HIWORD(w) == NSS_CHANGED) {
        g_changed++;
        g_last_id = LOWORD(w);
        return 0;
    }
    return DefWindowProcA(h, m, w, l);
}

static HWND make_parent(void)
{
    static int registered;
    HINSTANCE inst = GetModuleHandle(NULL);
    if (!registered) {
        WNDCLASSA wc;
        ZeroMemory(&wc, sizeof wc);
        wc.lpfnWndProc = count_proc;
        wc.hInstance = inst;
        wc.lpszClassName = "NsSliderTestParent";
        RegisterClassA(&wc);
        registered = 1;
    }
    g_changed = 0;
    g_last_id = 0;
    return CreateWindowExA(0, "NsSliderTestParent", "p", WS_OVERLAPPEDWINDOW,
                           0, 0, 400, 200, NULL, NULL, inst, NULL);
}

/* Screen readers read the slider as a trackbar: the class answer, the value
 * and the range, and a change made through them. */
int test_ns_slider_win_reads_as_trackbar(void)
{
    TEST_BEGIN();
    HWND top = make_parent();
    ASSERT_TRUE(top != NULL);
    HWND sl = ns_slider_create(top, 4242, -12, 30, 5);
    ASSERT_TRUE(sl != NULL);
    ASSERT_EQ((int)SendMessage(sl, WM_GETOBJECT, 0,
                               (LPARAM)(LONG)0xFFFFFFF4), 65536 + 18);
    ASSERT_EQ((int)SendMessage(sl, TBM_GETPOS, 0, 0), 5);
    ASSERT_EQ((int)SendMessage(sl, TBM_GETRANGEMIN, 0, 0), -12);
    ASSERT_EQ((int)SendMessage(sl, TBM_GETRANGEMAX, 0, 0), 30);
    ASSERT_EQ((int)SendMessage(sl, TBM_GETLINESIZE, 0, 0), 1);
    ASSERT_EQ((int)SendMessage(sl, TBM_GETPAGESIZE, 0, 0), 6);

    /* The thumb and the track: inside the control, the thumb at the value. */
    MoveWindow(sl, 10, 10, 300, 24, FALSE);
    RECT th = {-1, -1, -1, -1}, tr = {-1, -1, -1, -1};
    SendMessage(sl, TBM_GETCHANNELRECT, 0, (LPARAM)&tr);
    SendMessage(sl, TBM_GETTHUMBRECT, 0, (LPARAM)&th);
    ASSERT_TRUE(tr.left >= 0 && tr.left < tr.right && tr.right <= 300);
    ASSERT_TRUE(tr.top >= 0 && tr.top < tr.bottom && tr.bottom <= 24);
    ASSERT_TRUE(th.left > tr.left && th.right < tr.right);
    ns_slider_set(sl, -12);
    SendMessage(sl, TBM_GETTHUMBRECT, 0, (LPARAM)&th);
    ASSERT_EQ((int)(th.left + th.right) / 2, (int)tr.left);
    ns_slider_set(sl, 5);

    SendMessage(sl, TBM_SETPOS, TRUE, 9);
    ASSERT_EQ(ns_slider_get(sl), 9);
    ASSERT_EQ(g_changed, 1);
    SendMessage(sl, TBM_SETPOS, TRUE, 99);
    ASSERT_EQ(ns_slider_get(sl), 30);

    EnableWindow(sl, FALSE);
    SendMessage(sl, TBM_SETPOS, TRUE, 0);
    ASSERT_EQ(ns_slider_get(sl), 30);
    DestroyWindow(top);
    TEST_END();
}

int test_ns_slider_win_keys_and_notify(void)
{
    TEST_BEGIN();
    HWND top = make_parent();
    ASSERT_TRUE(top != NULL);
    HWND sl = ns_slider_create(top, 4242, -12, 30, 0);
    ASSERT_TRUE(sl != NULL);
    MoveWindow(sl, 10, 10, 300, 24, TRUE);
    ASSERT_EQ(ns_slider_get(sl), 0);

    PostMessage(sl, WM_KEYDOWN, VK_RIGHT, 0);
    PostMessage(sl, WM_KEYDOWN, VK_RIGHT, 0);
    MSG m;
    while (PeekMessage(&m, NULL, 0, 0, PM_REMOVE)) DispatchMessage(&m);
    ASSERT_EQ(ns_slider_get(sl), 2);
    ASSERT_EQ(g_changed, 2);
    ASSERT_EQ(g_last_id, 4242);

    PostMessage(sl, WM_KEYDOWN, VK_END, 0);
    while (PeekMessage(&m, NULL, 0, 0, PM_REMOVE)) DispatchMessage(&m);
    ASSERT_EQ(ns_slider_get(sl), 30);
    ASSERT_EQ(g_changed, 3);

    /* No change at the end: no notification. */
    SendMessage(sl, WM_KEYDOWN, VK_END, 0);
    ASSERT_EQ(g_changed, 3);

    /* Programmatic set is silent and clamped. */
    ns_slider_set(sl, -99);
    ASSERT_EQ(ns_slider_get(sl), -12);
    ASSERT_EQ(g_changed, 3);

    /* A click/drag moves it: 300 px wide, track runs between the thumb radii. */
    SendMessage(sl, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(290, 10));
    ASSERT_TRUE(ns_slider_get(sl) > 25);
    ASSERT_EQ(g_changed, 4);
    SendMessage(sl, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(-50, 10));
    ASSERT_EQ(ns_slider_get(sl), -12);
    SendMessage(sl, WM_LBUTTONUP, 0, MAKELPARAM(-50, 10));

    /* Disabled: keys and clicks are ignored. */
    ns_slider_set(sl, 5);
    EnableWindow(sl, FALSE);
    int before = g_changed;
    SendMessage(sl, WM_KEYDOWN, VK_RIGHT, 0);
    SendMessage(sl, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(290, 10));
    ASSERT_EQ(ns_slider_get(sl), 5);
    ASSERT_EQ(g_changed, before);

    ASSERT_EQ(ns_slider_get(NULL), 0);
    DestroyWindow(top);
    TEST_END();
}

#endif /* _WIN32 */
