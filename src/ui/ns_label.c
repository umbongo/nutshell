/* src/ui/ns_label.c -- see ns_label.h. */

#ifdef _WIN32

#include <windows.h>
#include <commctrl.h>
#include "ns_label.h"

#define NS_LABEL_SUBCLASS_ID 0x4C42u
#define NS_LABEL_TEXT_MAX    1024

static void paint(HWND hwnd, HDC dc)
{
    RECT rc = {0, 0, 0, 0};
    GetClientRect(hwnd, &rc);
    HFONT font = (HFONT)SendMessage(hwnd, WM_GETFONT, 0, 0);
    HGDIOBJ old = font ? SelectObject(dc, font) : NULL;

    HBRUSH bg = (HBRUSH)SendMessage(GetParent(hwnd), WM_CTLCOLORSTATIC,
                                    (WPARAM)dc, (LPARAM)hwnd);
    if (bg) FillRect(dc, &rc, bg);

    WCHAR text[NS_LABEL_TEXT_MAX];
    int n = GetWindowTextW(hwnd, text, NS_LABEL_TEXT_MAX);
    if (n > 0) {
        LONG_PTR st = GetWindowLongPtr(hwnd, GWL_STYLE);
        UINT fmt = DT_EXPANDTABS;
        if ((st & SS_TYPEMASK) == SS_RIGHT)  fmt |= DT_RIGHT;
        if ((st & SS_TYPEMASK) == SS_CENTER) fmt |= DT_CENTER;
        fmt |= (st & SS_CENTERIMAGE) ? (DT_SINGLELINE | DT_VCENTER)
                                     : DT_WORDBREAK;
        if (st & SS_NOPREFIX) fmt |= DT_NOPREFIX;
        SetBkMode(dc, TRANSPARENT);
        DrawTextW(dc, text, n, &rc, fmt);
    }
    if (old) SelectObject(dc, old);
}

static LRESULT CALLBACK label_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                   UINT_PTR id, DWORD_PTR ref)
{
    (void)ref;
    if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(hwnd, label_proc, id);
        return DefSubclassProc(hwnd, msg, wp, lp);
    }
    if (IsWindowEnabled(hwnd)) return DefSubclassProc(hwnd, msg, wp, lp);

    switch (msg) {
    case WM_ERASEBKGND:
        return 1;                      /* paint() covers the whole client */
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        if (hdc) paint(hwnd, hdc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_PRINTCLIENT:
        if (wp) paint(hwnd, (HDC)wp);
        return 0;
    case WM_ENABLE: case WM_SETTEXT: case WM_SETFONT: {
        /* The static paints itself for these, etched: overdraw it now. */
        LRESULT r = DefSubclassProc(hwnd, msg, wp, lp);
        RedrawWindow(hwnd, NULL, NULL, RDW_INVALIDATE | RDW_UPDATENOW);
        return r;
    }
    default:
        break;
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

void ns_label_attach(HWND label)
{
    if (!label) return;
    LONG_PTR type = GetWindowLongPtr(label, GWL_STYLE) & SS_TYPEMASK;
    if (type != SS_LEFT && type != SS_CENTER && type != SS_RIGHT) return;
    (void)SetWindowSubclass(label, label_proc, NS_LABEL_SUBCLASS_ID, 0);
}

#endif /* _WIN32 */
