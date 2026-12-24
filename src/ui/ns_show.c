/* src/ui/ns_show.c -- see ns_show.h. */

#ifdef _WIN32

#include "ns_show.h"
#include "dwm_util.h"

static BOOL CALLBACK paint_child(HWND child, LPARAM top)
{
    if (GetParent(child) == (HWND)top && IsWindowVisible(child))
        RedrawWindow(child, NULL, NULL, RDW_UPDATENOW | RDW_ALLCHILDREN);
    return TRUE;
}

void ns_paint_children(HWND hwnd)
{
    if (hwnd) EnumChildWindows(hwnd, paint_child, (LPARAM)hwnd);
}

void ns_show_painted(HWND hwnd)
{
    if (!hwnd) return;
    int cloaked = ns_dwm_set_cloak(hwnd, TRUE);
    ShowWindow(hwnd, SW_SHOW);
    /* The children first: the window's own paint can be the slow one. */
    ns_paint_children(hwnd);
    UpdateWindow(hwnd);
    if (cloaked) (void)ns_dwm_set_cloak(hwnd, FALSE);
}

#endif
