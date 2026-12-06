/* src/ui/voice_combo_utf8.c -- see voice_combo_utf8.h. */
#include "voice_combo_utf8.h"

#include <string.h>

#include "utf8_cut.h"

int voice_combo_add_utf8(HWND cmb, const char *utf8)
{
    wchar_t w[320];
    if (MultiByteToWideChar(CP_UTF8, 0, utf8, -1, w, (int)(sizeof(w) / sizeof(w[0]))) <= 0)
        w[0] = L'\0';
    return (int)SendMessageW(cmb, CB_ADDSTRING, 0, (LPARAM)w);
}

void voice_combo_set_utf8(HWND cmb, const char *utf8)
{
    wchar_t w[1024];
    if (!utf8 || MultiByteToWideChar(CP_UTF8, 0, utf8, -1, w, (int)(sizeof(w) / sizeof(w[0]))) <= 0)
        w[0] = L'\0';
    SetWindowTextW(cmb, w);
}

void voice_combo_text_utf8(HWND cmb, char *out, size_t cap)
{
    if (cap == 0) return;
    out[0] = '\0';
    if (!cmb) return;
    wchar_t w[1024];
    char tmp[4 * 1024 + 4];
    int n = GetWindowTextW(cmb, w, (int)(sizeof(w) / sizeof(w[0])));
    if (n <= 0) return;
    if (WideCharToMultiByte(CP_UTF8, 0, w, -1, tmp, (int)sizeof(tmp), NULL, NULL) <= 0) return;
    utf8_cut_copy(out, cap, tmp, 0);
}
