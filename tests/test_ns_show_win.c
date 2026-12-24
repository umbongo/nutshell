/* tests/test_ns_show_win.c -- Win32 tests for ns_show_painted()
 * (src/ui/ns_show.c). Built only by `make wintest`. */

#ifdef _WIN32

#include <windows.h>
#include <string.h>
#include "test_framework.h"
#include "ns_show.h"
#include "dwm_util.h"

/* The windows, in the order they were painted: 'p'arent, 'c'hild,
 * 'g'randchild, 'h'idden child. */
static char s_order[16];
static DWORD s_cloaked_in_paint;    /* DWMWA_CLOAKED while 'p' was painted */

typedef HRESULT (WINAPI *DwmGetFn)(HWND, DWORD, PVOID, DWORD);
typedef union { FARPROC raw; DwmGetFn fn; } DwmGetProc;

/* DWMWA_CLOAKED (14) of `h`: not 0 = not on the screen. */
static DWORD cloaked(HWND h)
{
    DWORD v = 0;
    HMODULE m = LoadLibraryExW(L"dwmapi.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    DwmGetProc p;
    p.raw = m ? GetProcAddress(m, "DwmGetWindowAttribute") : NULL;
    if (p.raw) (void)p.fn(h, 14, &v, sizeof(v));
    if (m) FreeLibrary(m);
    return v;
}

static LRESULT CALLBACK show_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        char name[2] = { 0, 0 };
        GetWindowTextA(h, name, 2);
        size_t n = strlen(s_order);
        if (n + 1 < sizeof(s_order)) { s_order[n] = name[0]; s_order[n + 1] = '\0'; }
        if (name[0] == 'p') s_cloaked_in_paint = cloaked(h);
        BeginPaint(h, &ps);
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}

static HWND make(const char *name, DWORD style, HWND parent, int size)
{
    return CreateWindowExA(0, "NsShowTest", name, style, 0, 0, size, size,
                           parent, NULL, GetModuleHandle(NULL), NULL);
}

int test_ns_show_win_paints_children_first(void)
{
    TEST_BEGIN();
    WNDCLASSA wc;
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = show_proc;
    wc.hInstance = GetModuleHandle(NULL);
    wc.lpszClassName = "NsShowTest";
    RegisterClassA(&wc);

    HWND p = make("p", WS_POPUP | WS_CLIPCHILDREN, NULL, 200);
    ASSERT_TRUE(p != NULL);
    HWND c = make("c", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN, p, 100);
    HWND g = make("g", WS_CHILD | WS_VISIBLE, c, 50);
    HWND hid = make("h", WS_CHILD, p, 100);
    ASSERT_TRUE(c != NULL && g != NULL && hid != NULL);

    /* Wine takes the cloak but may not report it: then only the order counts. */
    (void)ns_dwm_set_cloak(p, TRUE);
    int reported = cloaked(p) != 0;
    (void)ns_dwm_set_cloak(p, FALSE);

    s_order[0] = '\0';
    ns_show_painted(p);          /* no message loop has run */
    ASSERT_STR_EQ(s_order, "cgp");
    ASSERT_TRUE(IsWindowVisible(p));
    ASSERT_TRUE(!reported || s_cloaked_in_paint != 0);   /* painted before it is on the screen */
    ASSERT_TRUE(cloaked(p) == 0);
    ASSERT_FALSE(IsWindowVisible(hid));

    ns_show_painted(NULL);       /* nothing to show: no crash */
    ASSERT_STR_EQ(s_order, "cgp");
    DestroyWindow(p);
    TEST_END();
}

#endif /* _WIN32 */
