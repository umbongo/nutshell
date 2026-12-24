#ifdef _WIN32

/* Runtime-resolved DwmSetWindowAttribute. See dwm_util.h. */

#include "dwm_util.h"
#include "dll_record.h"

typedef HRESULT (WINAPI *DwmSetWindowAttributeFn)(HWND, DWORD, LPCVOID, DWORD);

/* Same GetProcAddress -> typed-pointer trick as local_pty.c's ConPTY entry
 * points: a union member, not a cast, satisfies both -Wpedantic (no
 * function-pointer <-> void * cast) and -Wcast-function-type. */
typedef union {
    FARPROC                 raw;
    DwmSetWindowAttributeFn fn;
} DwmProcAddr;

static DwmSetWindowAttributeFn g_dwm_set_attr;
static int                     g_dwm_probed;

/* DwmSetWindowAttribute, found on the first call; 0 when it isn't there or
 * refuses. */
static int set_attr(HWND hwnd, DWORD attr, DWORD value)
{
    if (!hwnd) return 0;

    if (!g_dwm_probed) {
        g_dwm_probed = 1;
        dll_record_note("dwmapi.dll");
        HMODULE h = LoadLibraryExW(L"dwmapi.dll", NULL,
                                   LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (h) {
            DwmProcAddr a;
            a.raw = GetProcAddress(h, "DwmSetWindowAttribute");
            g_dwm_set_attr = a.fn;
        }
    }
    if (!g_dwm_set_attr) return 0;

    return SUCCEEDED(g_dwm_set_attr(hwnd, attr, &value, sizeof(value))) ? 1 : 0;
}

void ns_dwm_set_dark_mode(HWND hwnd, BOOL dark)
{
    (void)set_attr(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, dark ? 1u : 0u);
}

void ns_dwm_set_title_colour(HWND hwnd, COLORREF colour)
{
    (void)set_attr(hwnd, DWMWA_CAPTION_COLOR, colour);
}

int ns_dwm_set_cloak(HWND hwnd, BOOL cloaked)
{
    return set_attr(hwnd, DWMWA_CLOAK, cloaked ? 1u : 0u);
}

#endif /* _WIN32 */
