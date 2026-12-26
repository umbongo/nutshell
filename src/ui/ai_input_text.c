/* src/ui/ai_input_text.c -- the AI message box's text as UTF-8 and UTF-16
 * (ai_input_text.h). */
#include "ai_input_text.h"
#include "clipboard.h"
#include "secure_zero.h"
#include "text_lines.h"
#include <stdlib.h>
#include <string.h>

/* UTF-8 to a heap UTF-16 string with every bare LF turned into CR LF. */
static wchar_t *utf8_to_edit_wide(const char *utf8)
{
    size_t need = text_lf_to_crlf(utf8, NULL, 0);
    char *crlf = (char *)malloc(need + 1);
    if (!crlf) return NULL;
    text_lf_to_crlf(utf8, crlf, need + 1);
    int n = MultiByteToWideChar(CP_UTF8, 0, crlf, -1, NULL, 0);
    wchar_t *w = n > 0 ? (wchar_t *)malloc((size_t)n * sizeof(wchar_t)) : NULL;
    if (w && MultiByteToWideChar(CP_UTF8, 0, crlf, -1, w, n) <= 0) {
        free(w);
        w = NULL;
    }
    secure_zero(crlf, need + 1);
    free(crlf);
    return w;
}

static void wipe_free_wide(wchar_t *w)
{
    if (!w) return;
    secure_zero(w, (wcslen(w) + 1) * sizeof(wchar_t));
    free(w);
}

char *ai_input_get_utf8(HWND edit)
{
    int wlen = GetWindowTextLengthW(edit);
    if (wlen < 0) wlen = 0;
    size_t wbytes = ((size_t)wlen + 1) * sizeof(wchar_t);
    wchar_t *w = (wchar_t *)malloc(wbytes);
    if (!w) return NULL;
    int got = GetWindowTextW(edit, w, wlen + 1);
    if (got < 0) got = 0;
    if (got > wlen) got = wlen;
    w[got] = L'\0';
    int need = WideCharToMultiByte(CP_UTF8, 0, w, got + 1, NULL, 0, NULL, NULL);
    char *u = need > 0 ? (char *)malloc((size_t)need) : NULL;
    if (u && WideCharToMultiByte(CP_UTF8, 0, w, got + 1, u, need,
                                 NULL, NULL) <= 0)
        u[0] = '\0';
    secure_zero(w, wbytes);
    free(w);
    if (u) text_crlf_to_lf(u);
    return u;
}

int ai_input_set_utf8(HWND edit, const char *utf8)
{
    if (!edit) return -1;
    wchar_t *w = utf8_to_edit_wide(utf8 ? utf8 : "");
    if (!w) return -1;
    BOOL ok = SetWindowTextW(edit, w);
    wipe_free_wide(w);
    return ok ? 0 : -1;
}

int ai_input_replace_sel_utf8_ex(HWND edit, const char *utf8, int can_undo)
{
    if (!edit || !utf8) return -1;
    wchar_t *w = utf8_to_edit_wide(utf8);
    if (!w) return -1;
    SendMessageW(edit, EM_REPLACESEL, can_undo ? TRUE : FALSE, (LPARAM)w);
    wipe_free_wide(w);
    return 0;
}

int ai_input_replace_from_utf8(HWND edit, size_t from, const char *utf8)
{
    if (!edit || !utf8) return -1;
    wchar_t *w = utf8_to_edit_wide(utf8);
    if (!w) return -1;
    SendMessageW(edit, EM_SETSEL, (WPARAM)from, (LPARAM)-1);
    SendMessageW(edit, EM_REPLACESEL, FALSE, (LPARAM)w);
    wipe_free_wide(w);
    return 0;
}

int ai_input_replace_sel_utf8(HWND edit, const char *utf8)
{
    return ai_input_replace_sel_utf8_ex(edit, utf8, 1);
}

/* The clipboard text with every bare LF as CR LF, heap; NULL when there is
 * no text or memory runs out. */
static wchar_t *clip_text_for_edit(HWND owner)
{
    wchar_t *out = NULL;
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT)) return NULL;
    if (!clip_open(owner)) return NULL;
    HGLOBAL hg = GetClipboardData(CF_UNICODETEXT);
    const wchar_t *src = hg ? (const wchar_t *)GlobalLock(hg) : NULL;
    if (src) {
        /* Bounded by the block, whether or not it ends in a NUL. */
        const size_t cap = GlobalSize(hg) / sizeof(wchar_t);
        size_t n = 0, extra = 0;
        for (; n < cap && src[n]; n++)
            if (src[n] == L'\n' && (n == 0 || src[n - 1] != L'\r')) extra++;
        out = (wchar_t *)malloc((n + extra + 1) * sizeof(wchar_t));
        if (out) {
            size_t k = 0;
            for (size_t i = 0; i < n; i++) {
                if (src[i] == L'\n' && (i == 0 || src[i - 1] != L'\r'))
                    out[k++] = L'\r';
                out[k++] = src[i];
            }
            out[k] = L'\0';
        }
        GlobalUnlock(hg);
    }
    CloseClipboard();
    return out;
}

int ai_input_paste(HWND edit)
{
    if (!edit) return -1;
    wchar_t *w = clip_text_for_edit(edit);
    if (!w) return -1;
    SendMessageW(edit, EM_REPLACESEL, TRUE, (LPARAM)w);
    wipe_free_wide(w);
    return 0;
}
