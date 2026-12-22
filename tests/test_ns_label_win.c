/* tests/test_ns_label_win.c -- Win32 tests for the disabled-label painter
 * (src/ui/ns_label.c). Built only by `make wintest`. */

#ifdef _WIN32

#include <windows.h>
#include <string.h>
#include "test_framework.h"
#include "ns_label.h"

/* A dark page: the etched copy Windows draws would be lighter than TEXT_CR. */
#define PAGE_CR  0x00121212
#define TEXT_CR  0x00808080

static LRESULT CALLBACK page_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_CTLCOLORSTATIC) {
        SetTextColor((HDC)wp, TEXT_CR);
        SetBkColor((HDC)wp, PAGE_CR);
        SetDCBrushColor((HDC)wp, PAGE_CR);
        return (LRESULT)GetStockObject(DC_BRUSH);
    }
    return DefWindowProcA(h, m, wp, lp);
}

static HWND page_make(void)
{
    WNDCLASSA wc;
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = page_proc;
    wc.hInstance = GetModuleHandle(NULL);
    wc.lpszClassName = "NsLabelTestPage";
    RegisterClassA(&wc);
    return CreateWindowExA(0, "NsLabelTestPage", "", WS_OVERLAPPEDWINDOW, 0, 0,
                           400, 200, NULL, NULL, wc.hInstance, NULL);
}

#define LW 200
#define LH 28

typedef struct { int left, right, brightest; } Ink;

/* Paint `label` into a bitmap: the inked columns and the brightest pixel. */
static Ink ink_of(HWND label)
{
    static COLORREF px[LH][LW];
    Ink k = { LW, -1, 0 };
    HDC screen = GetDC(NULL), mem = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateCompatibleBitmap(screen, LW, LH);
    HGDIOBJ old = SelectObject(mem, bmp);
    SendMessage(label, WM_PRINTCLIENT, (WPARAM)mem, PRF_CLIENT);
    for (int y = 0; y < LH; y++) {
        for (int x = 0; x < LW; x++) {
            px[y][x] = GetPixel(mem, x, y);
            int g = GetGValue(px[y][x]);
            if (g > k.brightest) k.brightest = g;
            if (g > GetGValue(PAGE_CR) + 8) {
                if (x < k.left) k.left = x;
                if (x > k.right) k.right = x;
            }
        }
    }
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(NULL, screen);
    return k;
}

static HWND label_make(HWND page, DWORD style)
{
    return CreateWindowExA(0, "STATIC", "Mode & more:",
                           WS_CHILD | WS_VISIBLE | SS_NOPREFIX | style,
                           10, 10, LW, LH, page, NULL, GetModuleHandle(NULL),
                           NULL);
}

int test_ns_label_win_disabled_is_not_etched(void)
{
    TEST_BEGIN();
    HWND page = page_make();
    ASSERT_NOT_NULL(page);
    static const DWORD styles[] = { SS_LEFT, SS_RIGHT | SS_CENTERIMAGE };
    for (int i = 0; i < 2; i++) {
        HWND l = label_make(page, styles[i]);
        ASSERT_NOT_NULL(l);
        ns_label_attach(l);
        EnableWindow(l, FALSE);
        Ink k = ink_of(l);
        ASSERT_TRUE(k.right > k.left);                       /* text is there */
        ASSERT_TRUE(k.brightest <= GetGValue(TEXT_CR) + 2);  /* no light copy */
        int right = (styles[i] & SS_RIGHT) != 0;
        ASSERT_TRUE(right ? k.right >= LW - 6 : k.left <= 6);
        DestroyWindow(l);
    }
    DestroyWindow(page);
    TEST_END();
}

int test_ns_label_win_leaves_other_statics(void)
{
    TEST_BEGIN();
    HWND page = page_make();
    ASSERT_NOT_NULL(page);
    HWND own = label_make(page, SS_OWNERDRAW);
    HWND txt = label_make(page, SS_LEFT);
    LONG_PTR own_was = GetWindowLongPtr(own, GWLP_WNDPROC);
    LONG_PTR txt_was = GetWindowLongPtr(txt, GWLP_WNDPROC);
    ns_label_attach(NULL);
    ns_label_attach(own);
    ns_label_attach(txt);
    ASSERT_TRUE(GetWindowLongPtr(own, GWLP_WNDPROC) == own_was);
    ASSERT_TRUE(GetWindowLongPtr(txt, GWLP_WNDPROC) != txt_was);
    DestroyWindow(page);
    ASSERT_FALSE(IsWindow(txt));
    TEST_END();
}

#endif /* _WIN32 */
