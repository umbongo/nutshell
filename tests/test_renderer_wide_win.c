/* tests/test_renderer_wide_win.c -- Win32-only: draws a wide character
 * followed by an ASCII one through the real renderer onto a memory DC and
 * checks which columns carry ink. Runs under Wine or on real Windows;
 * excluded from the native build. */

#ifdef _WIN32

#include <windows.h>
#include "test_framework.h"
#include "renderer.h"
#include "term.h"
#include <string.h>

/* Count the pixels of columns [from, to) (rows 0..h-1) that differ from bg. */
static int ink_in(const unsigned char *bits, int stride, int h, int cw,
                  int from, int to, COLORREF bg)
{
    int n = 0;
    for (int y = 0; y < h; y++) {
        for (int x = from * cw; x < to * cw; x++) {
            const unsigned char *p = bits + (size_t)y * (size_t)stride
                                     + (size_t)x * 4u;
            if (p[0] != GetBValue(bg) || p[1] != GetGValue(bg) ||
                p[2] != GetRValue(bg))
                n++;
        }
    }
    return n;
}

int test_renderer_pair_draws_one_glyph_win(void)
{
    TEST_BEGIN();

    enum { COLS = 10 };
    Renderer r;
    memset(&r, 0, sizeof(r));
    renderer_init(&r, "Consolas", 16, 96);
    ASSERT_TRUE(r.charWidth > 0 && r.charHeight > 0);

    Terminal *term = term_init(2, COLS, 0);
    ASSERT_NOT_NULL(term);
    if (!term) {
        renderer_free(&r);
        TEST_END();
    }
    term->cursor.visible = false;
    /* U+4E2D (two columns), then 'a' in column 2. */
    term_process(term, "\xE4\xB8\xAD" "a", 4);

    int w = r.charWidth * COLS, h = r.charHeight * 2;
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
    ASSERT_NOT_NULL(bits);
    if (!bits) {
        if (bmp) DeleteObject(bmp);
        DeleteDC(mem);
        ReleaseDC(NULL, screen);
        term_free(term);
        renderer_free(&r);
        TEST_END();
    }
    HGDIOBJ old = SelectObject(mem, bmp);

    RECT rc = { 0, 0, w, h };
    renderer_draw(&r, mem, term, 0, 0, &rc, NULL);
    GdiFlush();

    /* The background is the bottom-right pixel (row 1 is blank). */
    const unsigned char *px = (const unsigned char *)bits;
    const unsigned char *corner = px + (size_t)(h - 1) * (size_t)w * 4u
                                  + (size_t)(w - 1) * 4u;
    COLORREF bg = RGB(corner[2], corner[1], corner[0]);
    int stride = w * 4;
    int wide = ink_in(px, stride, r.charHeight, r.charWidth, 0, 2, bg);
    int col1 = ink_in(px, stride, r.charHeight, r.charWidth, 1, 2, bg);
    int a    = ink_in(px, stride, r.charHeight, r.charWidth, 2, 3, bg);
    int past = ink_in(px, stride, r.charHeight, r.charWidth, 3, COLS, bg);
    ASSERT_TRUE(wide > 0);   /* the pair's glyph, in columns 0 and 1 */
    ASSERT_TRUE(col1 > 0);   /* the pair's right half is not clipped away */
    ASSERT_TRUE(a > 0);      /* 'a' lands in column 2 */
    ASSERT_EQ(past, 0);      /* nothing spills right of it */

    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(NULL, screen);
    term_free(term);
    renderer_free(&r);
    TEST_END();
}

#endif
