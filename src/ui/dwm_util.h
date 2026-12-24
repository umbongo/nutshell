#ifndef NUTSHELL_DWM_UTIL_H
#define NUTSHELL_DWM_UTIL_H

#ifdef _WIN32
#include <windows.h>

/* DWMWA_USE_IMMERSIVE_DARK_MODE is attribute 20 (Windows 10 2004+). Defined
 * here rather than pulled from <dwmapi.h> so nothing in this header needs
 * that include -- see ns_dwm_set_dark_mode() below for why. */
#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif

/* DWMWA_CLOAK is attribute 13 (Windows 8+). */
#ifndef DWMWA_CLOAK
#define DWMWA_CLOAK 13
#endif

/* DWMWA_CAPTION_COLOR is attribute 35 (Windows 11), a COLORREF;
 * DWMWA_COLOR_DEFAULT gives the title bar back to Windows. */
#ifndef DWMWA_CAPTION_COLOR
#define DWMWA_CAPTION_COLOR 35
#endif
#ifndef DWMWA_COLOR_DEFAULT
#define DWMWA_COLOR_DEFAULT 0xFFFFFFFFu
#endif

/* Sets DWMWA_USE_IMMERSIVE_DARK_MODE on hwnd. dwmapi.dll is not a KnownDLL
 * (unlike gdi32, user32, shell32, ...), so a static `-ldwmapi` import would
 * be resolved by the loader from the exe's own directory before System32 --
 * DLL search-order hardening resolves DwmSetWindowAttribute at runtime
 * instead, via LoadLibraryExW(..., LOAD_LIBRARY_SEARCH_SYSTEM32), the first
 * time it's needed, and caches the pointer. A no-op, silently, if the DLL or
 * the entry point isn't there (older than Windows 10 2004): the title bar
 * just keeps the system default colour, exactly as before this attribute
 * existed. */
void ns_dwm_set_dark_mode(HWND hwnd, BOOL dark);

/* Colours `hwnd`'s title bar, or resets it with DWMWA_COLOR_DEFAULT. Windows
 * goes on choosing the text and button colours by ns_dwm_set_dark_mode. Before
 * Windows 11 the bar keeps its light or dark colour. */
void ns_dwm_set_title_colour(HWND hwnd, COLORREF colour);

/* Cloaks or uncloaks `hwnd`: a cloaked window is shown, painted and takes the
 * focus as usual, but is not on the screen. Returns 1 when done, 0 when
 * Windows can't (nothing has changed then). */
int ns_dwm_set_cloak(HWND hwnd, BOOL cloaked);

#endif /* _WIN32 */
#endif /* NUTSHELL_DWM_UTIL_H */
