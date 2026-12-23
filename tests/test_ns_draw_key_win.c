/* tests/test_ns_draw_key_win.c -- Win32 pixel test for the tactile key
 * (ns_draw_key in src/ui/ns_draw.c): paints into a memory DC and samples
 * the rows around the face for the lip and shadow at rest, the sunk face
 * when pressed, and the flat disabled key.  Built only by `make wintest`. */

#ifdef _WIN32

#include <windows.h>
#include <math.h>
#include "test_framework.h"
#include "ns_draw.h"
#include "ns_key.h"
#include "ns_tokens.h"
#include "ns_type.h"
#include "ns_scale.h"
#include "ui_theme.h"
#include "icons.h"

#define BG_CR RGB(1, 2, 3)

static COLORREF px(HDC dc, int x, int y) { return GetPixel(dc, x, y); }

/* WCAG relative luminance of a COLORREF, and the contrast ratio of two. */
static double chan(int v)
{
    double c = (double)v / 255.0;
    return c <= 0.03928 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
}
static double lum(COLORREF c)
{
    return 0.2126 * chan(GetRValue(c)) + 0.7152 * chan(GetGValue(c)) +
           0.0722 * chan(GetBValue(c));
}
static double contrast(COLORREF a, COLORREF b)
{
    double la = lum(a), lb = lum(b);
    if (la < lb) { double t = la; la = lb; lb = t; }
    return (la + 0.05) / (lb + 0.05);
}

/* Drawing into the buffer leaves the target alone until ns_buf_end, which
 * copies the rect and nothing outside it. */
int test_ns_draw_key_win_buffer_is_one_step(void)
{
    TEST_BEGIN();
    HDC screen = GetDC(NULL);
    HDC dc = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateCompatibleBitmap(screen, 60, 40);
    HGDIOBJ old = SelectObject(dc, bmp);
    RECT all = { 0, 0, 60, 40 }, part = { 20, 10, 40, 30 };
    HBRUSH bg = CreateSolidBrush(BG_CR);
    HBRUSH red = CreateSolidBrush(RGB(200, 0, 0));
    FillRect(dc, &all, bg);
    /* Not the font a new DC has. */
    HGDIOBJ old_font = SelectObject(dc, GetStockObject(ANSI_FIXED_FONT));

    NsPaintBuf b;
    HDC mem = ns_buf_begin(&b, dc, &part);
    ASSERT_TRUE(mem != NULL && mem != dc);
    ASSERT_TRUE(GetCurrentObject(mem, OBJ_FONT) == GetStockObject(ANSI_FIXED_FONT));
    FillRect(mem, &part, bg);
    RECT r = { 20, 10, 40, 20 };
    FillRect(mem, &r, red);
    ASSERT_EQ((int)px(dc, 25, 15), (int)BG_CR);    /* not on the target yet */
    ns_buf_end(&b);
    ASSERT_EQ((int)px(dc, 25, 15), (int)RGB(200, 0, 0));
    ASSERT_EQ((int)px(dc, 25, 25), (int)BG_CR);
    ASSERT_EQ((int)px(dc, 19, 15), (int)BG_CR);
    ASSERT_EQ((int)px(dc, 40, 15), (int)BG_CR);
    ns_buf_end(&b);                                /* a second end does nothing */

    /* An empty rect, or one that starts before 0,0: the target itself. */
    RECT none = { 5, 5, 5, 5 }, before = { -4, 0, 10, 10 };
    ASSERT_TRUE(ns_buf_begin(&b, dc, &none) == dc);
    ns_buf_end(&b);
    ASSERT_TRUE(ns_buf_begin(&b, dc, &before) == dc);
    ns_buf_end(&b);
    SelectObject(dc, old_font);

    DeleteObject(red);
    DeleteObject(bg);
    SelectObject(dc, old);
    DeleteObject(bmp);
    DeleteDC(dc);
    ReleaseDC(NULL, screen);
    TEST_END();
}

int test_ns_draw_key_win_lip_pressed_and_disabled(void)
{
    TEST_BEGIN();
    ThemeTokens *tk = (ThemeTokens *)ns_tokens();
    ui_theme_resolve(ui_theme_get(0), tk);

    ASSERT_TRUE(ns_icons_init());            /* GDI+ for the painter */

    HDC screen = GetDC(NULL);
    HDC dc = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateCompatibleBitmap(screen, 160, 60);
    HGDIOBJ old = SelectObject(dc, bmp);
    RECT all = { 0, 0, 160, 60 };
    HBRUSH bg = CreateSolidBrush(BG_CR);

    const int dpi = 96;
    const int lip = ns_scale(SZ_KEY_LIP, dpi);
    const int depth = ns_key_depth(dpi);
    RECT key = { 20, 10, 120, 40 };          /* 100 x 30 including the depth */
    const int mx = 70;                       /* mid column: clear of the corners */
    const int face_h = (key.bottom - key.top) - depth;
    ASSERT_TRUE(lip > 0 && depth > lip);

    /* Rest: the face fills the top rows, and the lip and shadow rows below
     * it differ from the background. */
    FillRect(dc, &all, bg);
    ns_draw_key(dc, &key, tk, &tk->raised, NS_KEY_KIND_TEXT, tk->bg_primary.base,
                NS_KEY_REST, 0, NULL, NULL, dpi);
    ASSERT_TRUE(px(dc, mx, key.top) != BG_CR);                       /* face (top row) */
    ASSERT_TRUE(px(dc, mx, key.top + face_h - 1) != BG_CR);          /* face (last row) */
    ASSERT_TRUE(px(dc, mx, key.top + face_h) != BG_CR);              /* lip */
    ASSERT_TRUE(px(dc, mx, key.top + face_h + lip) != BG_CR);        /* shadow */
    ASSERT_TRUE(px(dc, mx, key.top + face_h) != px(dc, mx, key.top + face_h - 1));
    /* The gradient runs top (lighter) to bottom at rest; the top row of the
     * face is the highlight, so sample one row in. */
    ASSERT_TRUE(lum(px(dc, mx, key.top + 2)) > lum(px(dc, mx, key.top + face_h - 2)));
    /* Nothing is painted outside the rect. */
    ASSERT_EQ((int)px(dc, mx, key.top - 1), (int)BG_CR);
    ASSERT_EQ((int)px(dc, mx, key.bottom), (int)BG_CR);
    ASSERT_EQ((int)px(dc, key.left - 1, key.top + face_h / 2), (int)BG_CR);
    ASSERT_EQ((int)px(dc, key.right, key.top + face_h / 2), (int)BG_CR);

    /* Pressed: the top lip rows are background, the face starts one lip
     * lower, and the shadow row at the bottom is background again. */
    FillRect(dc, &all, bg);
    ns_draw_key(dc, &key, tk, &tk->raised, NS_KEY_KIND_TEXT, tk->bg_primary.base,
                NS_KEY_PRESSED, 0, NULL, NULL, dpi);
    for (int y = key.top; y < key.top + lip; y++)
        ASSERT_EQ((int)px(dc, mx, y), (int)BG_CR);
    ASSERT_TRUE(px(dc, mx, key.top + lip) != BG_CR);
    /* ...and the gradient is turned over: darker at the top. */
    ASSERT_TRUE(lum(px(dc, mx, key.top + lip + 2)) <
                lum(px(dc, mx, key.top + lip + face_h - 2)));
    ASSERT_TRUE(px(dc, mx, key.bottom - 1 - (depth - lip)) != BG_CR);
    ASSERT_EQ((int)px(dc, mx, key.bottom - 1), (int)BG_CR);

    /* Disabled: a flat face of the same height as at rest, nothing below. */
    FillRect(dc, &all, bg);
    ns_draw_key(dc, &key, tk, &tk->accent, NS_KEY_KIND_TEXT, tk->bg_primary.base,
                NS_KEY_DISABLED, 0, NULL, NULL, dpi);
    ASSERT_TRUE(px(dc, mx, key.top + face_h / 2) != BG_CR);
    ASSERT_EQ((int)px(dc, mx, key.top + face_h), (int)BG_CR);      /* first row below the face */
    ASSERT_EQ((int)px(dc, mx, key.top + face_h + 1), (int)BG_CR);

    /* A focused accent key: tokens->focus is the accent, so the ring must
     * come from the fallback and still stand 3:1 off the face. */
    FillRect(dc, &all, bg);
    ns_draw_key(dc, &key, tk, &tk->accent, NS_KEY_KIND_TEXT, tk->bg_primary.base,
                NS_KEY_REST, 1, NULL, NULL, dpi);
    {
        COLORREF ring = px(dc, mx, key.top);
        COLORREF inside = px(dc, mx, key.top + STROKE_RULE + 2);
        COLORREF below = px(dc, mx, key.top + face_h - 1 - STROKE_RULE - 2);
        ASSERT_TRUE(contrast(ring, inside) >= 3.0);
        ASSERT_TRUE(contrast(ring, below) >= 3.0);
        ASSERT_TRUE(px(dc, mx, key.top + face_h - 1) == ring);       /* the ring is on the bottom edge too */
    }

    /* The ns_draw_button wrapper draws the same key. */
    FillRect(dc, &all, bg);
    ns_draw_button(dc, &key, &tk->raised, NS_BTN_REST, 0, NULL, NULL, dpi);
    ASSERT_TRUE(px(dc, mx, key.top + face_h) != BG_CR);

    /* A pill key: the lip and shadow are the face's own rounded rect shifted
     * down, so the face's top corners show nothing of them -- every pixel
     * outside the top corner arcs is still background. */
    FillRect(dc, &all, bg);
    {
        const int r = ns_type_pill(face_h);
        ns_draw_key_r(dc, &key, tk, &tk->raised, NS_KEY_KIND_TEXT, tk->bg_primary.base,
                      NS_KEY_REST, 0, NULL, NULL, dpi, r);
        int stray = 0;
        for (int y = key.top; y < key.top + r; y++)
            for (int x = key.left; x < key.left + r; x++) {
                double d = hypot(x + 0.5 - (key.left + r), y + 0.5 - (key.top + r));
                if (d > r + 0.75 && px(dc, x, y) != BG_CR) stray++;
                if (d > r + 0.75 && px(dc, key.right - 1 - (x - key.left), y) != BG_CR) stray++;
            }
        ASSERT_EQ(stray, 0);
    }

    SelectObject(dc, old);
    DeleteObject(bmp);
    DeleteObject(bg);
    DeleteDC(dc);
    ReleaseDC(NULL, screen);
    ns_icons_shutdown();
    TEST_END();
}

#endif
