/* tests/test_ai_input_text_win.c -- make wintest: the AI message box's text
 * as UTF-8 over a Unicode EDIT (src/ui/ai_input_text.h). */

#ifdef _WIN32

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "test_framework.h"
#include "clipboard.h"
#include "ai_input_text.h"

static HWND make_edit(void)
{
    return CreateWindowW(L"EDIT", L"", WS_POPUP | ES_MULTILINE | ES_AUTOVSCROLL,
                         0, 0, 300, 100, NULL, NULL, GetModuleHandleW(NULL),
                         NULL);
}

/* Привет 你好 👋🏽 and a second line, as UTF-8. */
static const char MIXED[] =
    "\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82 \xE4\xBD\xA0\xE5\xA5\xBD "
    "\xF0\x9F\x91\x8B\xF0\x9F\x8F\xBD\nnext";

int test_ai_input_set_get_roundtrip_win(void)
{
    TEST_BEGIN();
    HWND e = make_edit();
    ASSERT_NOT_NULL(e);
    if (e) {
        ASSERT_EQ(ai_input_set_utf8(e, MIXED), 0);
        char *got = ai_input_get_utf8(e);
        ASSERT_NOT_NULL(got);
        if (got) ASSERT_STR_EQ(got, MIXED);
        free(got);
        /* the control holds CR LF between the lines */
        wchar_t w[64];
        int n = GetWindowTextW(e, w, 64);
        ASSERT_TRUE(n > 4);
        int has_crlf = 0;
        for (int i = 0; i + 1 < n; i++)
            if (w[i] == L'\r' && w[i + 1] == L'\n') has_crlf = 1;
        ASSERT_TRUE(has_crlf);
        /* an existing CR LF is not doubled */
        ASSERT_EQ(ai_input_set_utf8(e, "a\r\nb"), 0);
        got = ai_input_get_utf8(e);
        if (got) ASSERT_STR_EQ(got, "a\nb");
        free(got);
        ASSERT_EQ(ai_input_set_utf8(e, ""), 0);
        got = ai_input_get_utf8(e);
        if (got) ASSERT_STR_EQ(got, "");
        free(got);
        /* replace the selection */
        ai_input_set_utf8(e, "abc");
        SendMessageW(e, EM_SETSEL, 1, 2);
        ASSERT_EQ(ai_input_replace_sel_utf8(e, "\xD0\x96\n"), 0);
        got = ai_input_get_utf8(e);
        if (got) ASSERT_STR_EQ(got, "a\xD0\x96\nc");
        free(got);
        DestroyWindow(e);
    }
    TEST_END();
}

static int put_clip_wide(const wchar_t *text)
{
    size_t bytes = (wcslen(text) + 1) * sizeof(wchar_t);
    HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!hg) return 0;
    void *p = GlobalLock(hg);
    if (!p) { GlobalFree(hg); return 0; }
    memcpy(p, text, bytes);
    GlobalUnlock(hg);
    if (!clip_open(NULL)) { GlobalFree(hg); return 0; }
    EmptyClipboard();
    HANDLE h = SetClipboardData(CF_UNICODETEXT, hg);
    CloseClipboard();
    if (!h) GlobalFree(hg);
    return h != NULL;
}

int test_ai_input_paste_unicode_win(void)
{
    TEST_BEGIN();
    HWND e = make_edit();
    ASSERT_NOT_NULL(e);
    if (e) {
        if (!put_clip_wide(L"\x0416\x65E5")) {
            printf("  [no clipboard here]\n");
        } else {
            ASSERT_EQ(ai_input_paste(e), 0);
            char *got = ai_input_get_utf8(e);
            ASSERT_NOT_NULL(got);
            if (got) ASSERT_STR_EQ(got, "\xD0\x96\xE6\x97\xA5");
            free(got);
            /* bare LF becomes CR LF in the control, reads back as LF */
            ai_input_set_utf8(e, "");
            ASSERT_TRUE(put_clip_wide(L"a\nb\r\nc"));
            ASSERT_EQ(ai_input_paste(e), 0);
            wchar_t w[32];
            int n = GetWindowTextW(e, w, 32);
            ASSERT_EQ(n, 7);                       /* a CRLF b CRLF c */
            got = ai_input_get_utf8(e);
            if (got) ASSERT_STR_EQ(got, "a\nb\nc");
            free(got);
        }
        DestroyWindow(e);
    }
    TEST_END();
}

int test_ai_input_wm_char_wide_pump_win(void)
{
    TEST_BEGIN();
    HWND e = make_edit();
    ASSERT_NOT_NULL(e);
    if (e) {
        PostMessageW(e, WM_CHAR, 0x0416, 0);
        MSG m;
        while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        char *got = ai_input_get_utf8(e);
        ASSERT_NOT_NULL(got);
        if (got) ASSERT_STR_EQ(got, "\xD0\x96");
        free(got);
        DestroyWindow(e);
    }
    TEST_END();
}

#endif /* _WIN32 */
