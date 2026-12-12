/* tests/test_origin_margin_win.c -- Win32-only: draws the AI command bar in
 * the terminal margin onto a 32-bpp DIB and checks every pixel. Runs under
 * Wine or on real Windows; excluded from the native build. */

#ifdef _WIN32

#include <windows.h>
#include "test_framework.h"
#include "renderer.h"
#include "origin_bar.h"
#include <string.h>

#define BG  RGB(10, 20, 30)
#define BAR RGB(200, 100, 50)

/* Lay out `runs` (n of them) over `rows` rows of height ch and paint a margin
 * of width w with a bar of width bar_w; return the pixels via the DIB. Checks
 * each pixel against expect(): 0 = bg, 1 = bar. */
typedef struct { int first, last; int starts; } Spec;

static COLORREF px_at(const unsigned char *bits, int w, int x, int y)
{
    const unsigned char *p = bits + ((size_t)y * (size_t)w + (size_t)x) * 4u;
    return RGB(p[2], p[1], p[0]);
}

/* Returns the number of pixels that differ from the expected pattern, or -1
 * when the DIB could not be made. */
static int run_case(int w, int bar_w, int ch, int rows, const Spec *sp, int ns,
                    int inset)
{
    TermOriginRun runs[4];
    for (int i = 0; i < ns; i++) {
        memset(&runs[i], 0, sizeof(runs[i]));
        runs[i].id = (uint16_t)(i + 1);
        runs[i].first_row = sp[i].first;
        runs[i].last_row = sp[i].last;
        runs[i].starts_here = sp[i].starts != 0;
        runs[i].ends_here = true;
    }
    OriginBarSeg segs[16];
    int n = origin_bar_layout(runs, ns, rows, 0, ch, inset, segs, 16);

    int h = rows * ch;
    HDC screen = GetDC(NULL);
    HDC mem = CreateCompatibleDC(screen);
    BITMAPINFO bmi;
    ZeroMemory(&bmi, sizeof(bmi));
    bmi.bmiHeader.biSize        = sizeof(bmi.bmiHeader);
    bmi.bmiHeader.biWidth       = w;
    bmi.bmiHeader.biHeight      = -h;
    bmi.bmiHeader.biPlanes      = 1;
    bmi.bmiHeader.biBitCount    = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void *bits = NULL;
    HBITMAP bmp = CreateDIBSection(mem, &bmi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!bits) {
        if (bmp) DeleteObject(bmp);
        DeleteDC(mem);
        ReleaseDC(NULL, screen);
        return -1;
    }
    HGDIOBJ old = SelectObject(mem, bmp);
    /* Poison, so an unpainted pixel shows. */
    memset(bits, 0x7F, (size_t)w * (size_t)h * 4u);
    renderer_draw_origin_margin(mem, 0, w, bar_w, segs, n, BG, BAR);
    GdiFlush();

    int bad = 0;
    for (int y = 0; y < h; y++) {
        int bar_row = 0;
        for (int i = 0; i < ns; i++) {
            int top = sp[i].first * ch + (sp[i].starts ? inset : 0);
            int bot = (sp[i].last + 1) * ch;
            if (y >= top && y < bot) bar_row = 1;
        }
        for (int x = 0; x < w; x++) {
            COLORREF want = (bar_row && x < bar_w) ? BAR : BG;
            if (px_at((const unsigned char *)bits, w, x, y) != want) bad++;
        }
    }
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(NULL, screen);
    return bad;
}

int test_origin_margin_bar_and_gap_pixels(void)
{
    TEST_BEGIN();
    Spec s[] = { { 1, 2, 1 } };
    ASSERT_EQ(run_case(6, 4, 16, 6, s, 1, 1), 0);
    TEST_END();
}

int test_origin_margin_adjacent_split(void)
{
    TEST_BEGIN();
    Spec s[] = { { 1, 1, 1 }, { 2, 2, 1 } };
    ASSERT_EQ(run_case(6, 4, 16, 6, s, 2, 1), 0);
    TEST_END();
}

int test_origin_margin_192_dpi_same_shape(void)
{
    TEST_BEGIN();
    Spec s[] = { { 1, 2, 1 } };
    ASSERT_EQ(run_case(12, 8, 32, 6, s, 1, 1), 0);
    TEST_END();
}

int test_origin_margin_no_runs_all_bg(void)
{
    TEST_BEGIN();
    ASSERT_EQ(run_case(6, 4, 16, 6, NULL, 0, 1), 0);
    TEST_END();
}

#endif
