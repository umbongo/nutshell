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

/* Column 1's ink after repainting term. The renderer keeps its display
 * buffer between calls, so this is an incremental paint after the first. */
static int paint_col1(Renderer *r, HDC mem, Terminal *term, const void *bits,
                      int w, int h)
{
    RECT rc = { 0, 0, w, h };
    renderer_draw(r, mem, term, 0, 0, &rc, NULL);
    GdiFlush();
    const unsigned char *px = (const unsigned char *)bits;
    const unsigned char *corner = px + (size_t)(h - 1) * (size_t)w * 4u
                                  + (size_t)(w - 1) * 4u;   /* row 1 is blank */
    COLORREF bg = RGB(corner[2], corner[1], corner[0]);
    return ink_in(px, w * 4, r->charHeight, r->charWidth, 1, 2, bg);
}

/* 2026-12-12 report: U+26A0 is drawn by the fallback font and is wider than a
 * monospace cell; clipped to its own cell it lost its right third. Rendered
 * at the report's DPI-144 size with the next cell blank, ink must reach that
 * cell, well above a baseline painted with an 'x' in its place (the 'A' in
 * column 2 puts a few fringe pixels into column 1 by itself). Later repaints
 * of a coloured symbol must also leave column 1 exactly as it should be: the
 * blink phase hiding the symbol, a coloured 'x' replacing it, and a neighbour
 * that turns into 'B' and back to blank. Wine's fonts differ from Windows:
 * when the primary font has the glyph or the fallback glyph is not wider than
 * a cell, the case is skipped. */
int test_renderer_symbol_overhangs_blank_cell_win(void)
{
    TEST_BEGIN();

    enum { COLS = 10 };
    Renderer r, rb;
    memset(&r, 0, sizeof(r));
    memset(&rb, 0, sizeof(rb));
    renderer_init(&r, "Consolas", 24, 144);
    renderer_init(&rb, "Consolas", 24, 144);
    ASSERT_TRUE(r.charWidth > 0 && r.charHeight > 0);

    Terminal *term = term_init(2, COLS, 0);
    Terminal *tb = term_init(2, COLS, 0);
    ASSERT_NOT_NULL(term);
    ASSERT_NOT_NULL(tb);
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
    if (!term || !tb || !bits) {
        if (bmp) DeleteObject(bmp);
        DeleteDC(mem);
        ReleaseDC(NULL, screen);
        if (term) term_free(term);
        if (tb) term_free(tb);
        renderer_free(&r);
        renderer_free(&rb);
        TEST_END();
    }
    HGDIOBJ old = SelectObject(mem, bmp);
    term->cursor.visible = false;
    tb->cursor.visible = false;

    /* Is the glyph missing from the primary font and wider than a cell in
     * the fallback font? Only then is there anything to overhang. */
    WCHAR sym = 0x26A0;
    WORD gidx = 0;
    SelectObject(mem, r.hFont);
    GetGlyphIndicesW(mem, &sym, 1, &gidx, GGI_MARK_NONEXISTING_GLYPHS);
    SIZE ext = { 0, 0 };
    SelectObject(mem, r.hFallbackFont);
    GetTextExtentPoint32W(mem, &sym, 1, &ext);
    int skip = gidx != 0xFFFF || ext.cx <= r.charWidth;

    /* Baseline: the same row with an 'x' where the symbol goes. */
    term_process(tb, "x\x1b[3GA", strlen("x\x1b[3GA"));
    int base = paint_col1(&rb, mem, tb, bits, w, h);
    printf("  column 1 baseline %d\n", base);
    const int tol = 6, need = 20;   /* fringe noise vs the overhang's ~100 px */

    /* The report's bytes, coloured: U+26A0, CSI 3 G, 'A'. */
    const char *put = "\x1b[1;1H\x1b[93m\xE2\x9A\xA0\x1b[m";
    term_process(term, put, strlen(put));
    term_process(term, "\x1b[3GA", strlen("\x1b[3GA"));
    int c1 = paint_col1(&r, mem, term, bits, w, h);
    printf("  column 1 with the symbol %d\n", c1);
    if (!skip) ASSERT_TRUE(c1 > base + need);   /* the glyph's right part is drawn */

    /* Blink phase hides the symbol: its overhang goes with it. */
    const char *blink = "\x1b[1;1H\x1b[93m\x1b[5m\xE2\x9A\xA0\x1b[m";
    term_process(term, blink, strlen(blink));
    r.blink_hidden = true;
    c1 = paint_col1(&r, mem, term, bits, w, h);
    printf("  column 1 blink-hidden %d\n", c1);
    ASSERT_TRUE(c1 <= base + tol);
    r.blink_hidden = false;

    /* A coloured 'x' replaces the symbol: no ink left behind in column 1. */
    term_process(term, put, strlen(put));
    c1 = paint_col1(&r, mem, term, bits, w, h);
    if (!skip) ASSERT_TRUE(c1 > base + need);   /* the symbol is back */
    const char *xx = "\x1b[1;1H\x1b[93mx\x1b[m";
    term_process(term, xx, strlen(xx));
    c1 = paint_col1(&r, mem, term, bits, w, h);
    printf("  column 1 after a coloured x %d\n", c1);
    ASSERT_TRUE(c1 <= base + tol);

    /* Symbol back; column 1 turns into 'B' and back to blank: the overhang
     * returns. */
    term_process(term, put, strlen(put));
    c1 = paint_col1(&r, mem, term, bits, w, h);
    term_process(term, "\x1b[1;2HB", strlen("\x1b[1;2HB"));
    c1 = paint_col1(&r, mem, term, bits, w, h);
    printf("  column 1 holding B %d\n", c1);
    term_process(term, "\x1b[1;2H ", strlen("\x1b[1;2H "));
    c1 = paint_col1(&r, mem, term, bits, w, h);
    printf("  column 1 blank again %d\n", c1);
    if (!skip) ASSERT_TRUE(c1 > base + need);

    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(NULL, screen);
    term_free(term);
    term_free(tb);
    renderer_free(&r);
    renderer_free(&rb);
    if (skip) TEST_SKIP("this system's fonts give no symbol wider than a cell");
    TEST_END();
}

/* Column 2's ink after repainting term (the column a symbol in column 1
 * overhangs into). */
static int paint_col2(Renderer *r, HDC mem, Terminal *term, const void *bits,
                      int w, int h)
{
    RECT rc = { 0, 0, w, h };
    renderer_draw(r, mem, term, 0, 0, &rc, NULL);
    GdiFlush();
    const unsigned char *px = (const unsigned char *)bits;
    const unsigned char *corner = px + (size_t)(h - 1) * (size_t)w * 4u
                                  + (size_t)(w - 1) * 4u;
    COLORREF bg = RGB(corner[2], corner[1], corner[0]);
    return ink_in(px, w * 4, r->charHeight, r->charWidth, 2, 3, bg);
}

/* A run that starts at a changed cell repaints the clean cells after it that
 * share its style, the symbol's blank neighbour included; the neighbour's
 * opaque fill erases the overhang. The overhang must be drawn again. Text,
 * symbol and blank share one style; the first column changes. */
static int stale_run_case(const char *setup, const char *change)
{
    enum { COLS = 10 };
    Renderer r, rb;
    memset(&r, 0, sizeof(r));
    memset(&rb, 0, sizeof(rb));
    renderer_init(&r, "Consolas", 24, 144);
    renderer_init(&rb, "Consolas", 24, 144);
    Terminal *term = term_init(2, COLS, 0);
    Terminal *tb = term_init(2, COLS, 0);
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
    int result = 1;   /* 1 pass, 0 fail, -1 skip */
    if (!term || !tb || !bits || r.charWidth <= 0) {
        result = 0;
    } else {
        HGDIOBJ old = SelectObject(mem, bmp);
        term->cursor.visible = false;
        tb->cursor.visible = false;
        WCHAR sym = 0x26A0;
        WORD gidx = 0;
        SelectObject(mem, r.hFont);
        GetGlyphIndicesW(mem, &sym, 1, &gidx, GGI_MARK_NONEXISTING_GLYPHS);
        SIZE ext = { 0, 0 };
        SelectObject(mem, r.hFallbackFont);
        GetTextExtentPoint32W(mem, &sym, 1, &ext);
        if (gidx != 0xFFFF || ext.cx <= r.charWidth) {
            result = -1;
        } else {
            term_process(tb, "ab", 2);   /* baseline: no symbol */
            int base = paint_col2(&rb, mem, tb, bits, w, h);
            term_process(term, setup, strlen(setup));
            int c2 = paint_col2(&r, mem, term, bits, w, h);
            printf("  column 2 baseline %d, with the symbol %d\n", base, c2);
            if (!(c2 > base + 20)) result = 0;
            term_process(term, change, strlen(change));
            c2 = paint_col2(&r, mem, term, bits, w, h);
            printf("  column 2 after the first column changed %d\n", c2);
            if (!(c2 > base + 20)) result = 0;
        }
        SelectObject(mem, old);
    }
    if (bmp) DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(NULL, screen);
    if (term) term_free(term);
    if (tb) term_free(tb);
    renderer_free(&r);
    renderer_free(&rb);
    return result;
}

int test_renderer_overhang_survives_run_repaint_win(void)
{
    TEST_BEGIN();
    int a = stale_run_case("\x1b[1;1Ha\xE2\x9A\xA0", "\x1b[1;1Hb");
    ASSERT_TRUE(a != 0);
    int b = stale_run_case("\x1b[1;1H\x1b[93ma\xE2\x9A\xA0 \x1b[m", "\x1b[1;1H\x1b[93mb\x1b[m");
    ASSERT_TRUE(b != 0);
    if (a < 0 && b < 0) TEST_SKIP("this system's fonts give no symbol wider than a cell");
    TEST_END();
}

/* A C1 control (here NEL's 0x85) is stored in the cell but drawn blank; the
 * overhang pass must not draw it with the fallback font. */
int test_renderer_c1_cell_draws_blank_win(void)
{
    TEST_BEGIN();

    enum { COLS = 10 };
    Renderer r, rb;
    memset(&r, 0, sizeof(r));
    memset(&rb, 0, sizeof(rb));
    renderer_init(&r, "Consolas", 24, 144);
    renderer_init(&rb, "Consolas", 24, 144);
    ASSERT_TRUE(r.charWidth > 0 && r.charHeight > 0);

    Terminal *term = term_init(2, COLS, 0);
    Terminal *tb = term_init(2, COLS, 0);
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
    if (!term || !tb || !bits) {
        if (bmp) DeleteObject(bmp);
        DeleteDC(mem);
        ReleaseDC(NULL, screen);
        if (term) term_free(term);
        if (tb) term_free(tb);
        renderer_free(&r);
        renderer_free(&rb);
        TEST_END();
    }
    HGDIOBJ old = SelectObject(mem, bmp);
    term->cursor.visible = false;
    tb->cursor.visible = false;

    term_process(tb, "x\x1b[3GA", strlen("x\x1b[3GA"));
    int base = paint_col1(&rb, mem, tb, bits, w, h);
    term_process(term, "\xC2\x85\x1b[3GA", strlen("\xC2\x85\x1b[3GA"));
    ASSERT_EQ(term->lines[term_screen_to_phys(term, 0)]->cells[0].codepoint, 0x85u);
    int c1 = paint_col1(&r, mem, term, bits, w, h);
    printf("  column 1 baseline %d, with a C1 cell %d\n", base, c1);
    ASSERT_TRUE(c1 <= base + 6);

    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(NULL, screen);
    term_free(term);
    term_free(tb);
    renderer_free(&r);
    renderer_free(&rb);
    TEST_END();
}

/* Draws one line of bytes at the size of the cases above (Consolas 24 at 150%)
 * into out, w * h pixels of 4 bytes; false when GDI gave no bitmap. */
enum { LINE_COLS = 10, LINE_MAX_W = 400, LINE_MAX_H = 120 };
typedef struct { unsigned char px[LINE_MAX_W * LINE_MAX_H * 4]; int w, h, cw; } LineShot;

static bool draw_line(const char *bytes, LineShot *out)
{
    Renderer r;
    memset(&r, 0, sizeof(r));
    renderer_init(&r, "Consolas", 24, 144);
    Terminal *term = term_init(2, LINE_COLS, 0);
    int w = r.charWidth * LINE_COLS, h = r.charHeight * 2;
    HDC mem = CreateCompatibleDC(NULL);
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
    bool ok = term && bits && w > 0 && w <= LINE_MAX_W && h <= LINE_MAX_H;
    if (ok) {
        HGDIOBJ old = SelectObject(mem, bmp);
        term->cursor.visible = false;
        term_process(term, bytes, strlen(bytes));
        RECT rc = { 0, 0, w, h };
        renderer_draw(&r, mem, term, 0, 0, &rc, NULL);
        GdiFlush();
        memcpy(out->px, bits, (size_t)w * (size_t)h * 4u);
        out->w = w; out->h = h; out->cw = r.charWidth;
        SelectObject(mem, old);
    }
    if (bmp) DeleteObject(bmp);
    DeleteDC(mem);
    if (term) term_free(term);
    renderer_free(&r);
    return ok;
}

/* The pixels of columns [from, to) that differ between two shots, and twice
 * the middle of their horizontal extent. */
static int shot_diff(const LineShot *a, const LineShot *b, int from, int to, int *mid2)
{
    int n = 0, lo = a->w, hi = -1;
    for (int y = 0; y < a->h; y++) {
        for (int x = from * a->cw; x < to * a->cw; x++) {
            size_t i = ((size_t)y * (size_t)a->w + (size_t)x) * 4u;
            if (memcmp(a->px + i, b->px + i, 3) == 0) continue;
            n++;
            if (x < lo) lo = x;
            if (x > hi) hi = x;
        }
    }
    if (mid2) *mid2 = lo + hi;
    return n;
}

/* A character the primary font lacks was first drawn with the font GDI links
 * to it, and only its own cells were drawn over: a slice of that wider glyph
 * stayed in the next cell of the same run. A next cell of another colour is
 * another run and never had the slice. */
int test_renderer_no_linked_glyph_slice_win(void)
{
    TEST_BEGIN();
    static LineShot one, two;
    /* symbol, blank; and an emoji pair, blank */
    ASSERT_TRUE(draw_line("\xE2\x9A\xA0 ", &one));
    ASSERT_TRUE(draw_line("\xE2\x9A\xA0\x1b[93m ", &two));
    ASSERT_EQ(shot_diff(&one, &two, 0, LINE_COLS, NULL), 0);
    ASSERT_TRUE(draw_line("\xF0\x9F\x98\x80 ", &one));
    ASSERT_TRUE(draw_line("\xF0\x9F\x98\x80\x1b[93m ", &two));
    ASSERT_EQ(shot_diff(&one, &two, 0, LINE_COLS, NULL), 0);
    TEST_END();
}

/* U+0301 on U+53E3 lies over the middle of the pair, not of its right half,
 * and stays inside the pair. */
int test_renderer_mark_over_whole_pair_win(void)
{
    TEST_BEGIN();
    static LineShot plain, marked;
    int mid2 = 0;
    ASSERT_TRUE(draw_line("\xE5\x8F\xA3|", &plain));
    ASSERT_TRUE(draw_line("\xE5\x8F\xA3\xCC\x81|", &marked));
    ASSERT_TRUE(shot_diff(&plain, &marked, 0, 2, &mid2) > 0);
    printf("  mark's middle at %d/2 px, cell %d px\n", mid2, plain.cw);
    ASSERT_TRUE(mid2 > plain.cw && 2 * mid2 < 5 * plain.cw);   /* 0.5 to 1.25 cells */
    ASSERT_EQ(shot_diff(&plain, &marked, 2, LINE_COLS, NULL), 0);
    TEST_END();
}

#endif
