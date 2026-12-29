/* Help > About. */
#ifdef _WIN32

#include "window_internal.h"
#include "resource.h"
#include "ns_font.h"
#include "ns_scale.h"
#include "ns_tokens.h"
#include "themed_button.h"
#include "ns_type.h"
#include "about_layout.h"
#include "build_info.h"
#include "dpi_util.h"

/* ---- Custom About dialog with acorn icon ---- */

#define ABOUT_CLASS     "Nutshell_About"
#define ABOUT_TAGLINE   "Windows SSH terminal with built-in AI assistance."
#define ABOUT_COPYRIGHT "Copyright \xC2\xA9 2027 Thomas Sulkiewicz"   /* UTF-8 */

/* The About window's content stack, measured from the type ramp. */
static void about_compute_layout(AboutLayout *out, int dpi)
{
    about_layout_compute(out, dpi, ns_scale(ABOUT_ICON_96, dpi),
                         ns_type_line_px(FONT_HEADING, dpi),
                         ns_type_line_px(FONT_BODY, dpi),
                         ns_type_line_px(FONT_CAPTION, dpi),
                         ns_type_line_px(FONT_CAPTION, dpi));
}

/* Draw one centred text row of the About stack. The row spans the real
 * client width so the text stays centred whatever the window ended up. */
static void about_draw_row(HDC hdc, const AboutRect *row, int client_w,
                           NsFontRole role, unsigned int colour, int dpi,
                           const char *text)
{
    WCHAR wide[BUILD_INFO_DEPS_MAX];
    if (!MultiByteToWideChar(CP_UTF8, 0, text, -1, wide, BUILD_INFO_DEPS_MAX))
        return;
    RECT rc = { 0, row->y, client_w, row->y + row->h };
    HFONT font = ns_font(role, dpi);
    HGDIOBJ old = font ? SelectObject(hdc, (HGDIOBJ)font) : NULL;
    SetTextColor(hdc, theme_cr(colour));
    DrawTextW(hdc, wide, -1, &rc,
              DT_CENTER | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX |
                  DT_END_ELLIPSIS);
    if (old) SelectObject(hdc, old);
}

/* Centre the OK button on the current client width, at the layout's y. */
static void about_place_button(HWND hwnd)
{
    HWND hBtn = GetDlgItem(hwnd, IDOK);
    if (!hBtn) return;
    AboutLayout lay;
    about_compute_layout(&lay, get_window_dpi(hwnd));
    RECT cr;
    GetClientRect(hwnd, &cr);
    MoveWindow(hBtn, (cr.right - lay.button.w) / 2, lay.button.y,
               lay.button.w, lay.button.h, TRUE);
}

/* Size the window so that its client area is exactly the layout at its DPI,
 * keeping it centred where `at` (its current or suggested rectangle) is.
 * AdjustWindowRectEx sizes the caption at the system DPI, so the difference is
 * measured on the window itself. */
static void about_fit(HWND hwnd, const RECT *at)
{
    AboutLayout lay;
    about_compute_layout(&lay, get_window_dpi(hwnd));
    RECT cr, outer;
    GetClientRect(hwnd, &cr);
    GetWindowRect(hwnd, &outer);
    int w = lay.client_w + (int)((outer.right - outer.left) - cr.right);
    int h = lay.client_h + (int)((outer.bottom - outer.top) - cr.bottom);
    int x = (int)at->left + ((int)(at->right - at->left) - w) / 2;
    SetWindowPos(hwnd, NULL, x, at->top, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}

static LRESULT CALLBACK AboutDlgProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CREATE: {
            int dpi = get_window_dpi(hwnd);
            /* Themed owner-draw button; WM_SIZE does the placing. */
            HWND hBtn = CreateWindowA("BUTTON", "OK",
                          WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                          0, 0, 10, 10, hwnd, (HMENU)IDOK, g_hInst, NULL);
            if (hBtn) {
                HFONT font = ns_font(FONT_BODY, dpi);
                if (font)
                    SendMessage(hBtn, WM_SETFONT, (WPARAM)font, TRUE);
            }
            about_place_button(hwnd);
            if (g_theme)
                themed_apply_title_bar(hwnd, g_theme);
            return 0;
        }
        case WM_SIZE:
            about_place_button(hwnd);
            return 0;
        case WM_DPICHANGED: {
            /* Moved to a monitor with another scale. */
            const RECT *sug = (const RECT *)lParam;
            HWND hBtn = GetDlgItem(hwnd, IDOK);
            HFONT font = ns_font(FONT_BODY, (int)HIWORD(wParam));
            if (hBtn && font)
                SendMessage(hBtn, WM_SETFONT, (WPARAM)font, TRUE);
            /* Onto the new monitor first, so the frame is measured at its
             * scale. */
            SetWindowPos(hwnd, NULL, sug->left, sug->top,
                         sug->right - sug->left, sug->bottom - sug->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            about_fit(hwnd, sug);
            about_place_button(hwnd);
            InvalidateRect(hwnd, NULL, TRUE);
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc;
            GetClientRect(hwnd, &rc);
            int dpi = get_window_dpi(hwnd);
            const ThemeTokens *tk = ns_tokens();
            AboutLayout lay;
            about_compute_layout(&lay, dpi);

            /* Background */
            HBRUSH bgBrush = CreateSolidBrush(theme_cr(tk->bg_primary.base));
            FillRect(hdc, &rc, bgBrush);
            DeleteObject(bgBrush);

            /* Acorn icon, centred at the top */
            HICON hIcon = (HICON)LoadImage(g_hInst, MAKEINTRESOURCE(IDI_APPICON),
                                           IMAGE_ICON, lay.icon.w, lay.icon.h,
                                           LR_DEFAULTCOLOR);
            if (hIcon) {
                DrawIconEx(hdc, (rc.right - lay.icon.w) / 2, lay.icon.y,
                           hIcon, lay.icon.w, lay.icon.h, 0, NULL, DI_NORMAL);
                DestroyIcon(hIcon);
            }

            /* Title, tagline, copyright, dependency versions */
            char deps_text[BUILD_INFO_DEPS_MAX];
            (void)build_info_deps(deps_text, sizeof(deps_text));
            SetBkMode(hdc, TRANSPARENT);
            about_draw_row(hdc, &lay.title, rc.right, FONT_HEADING,
                           tk->text_main, dpi, "Nutshell v" APP_VERSION);
            about_draw_row(hdc, &lay.tagline, rc.right, FONT_BODY,
                           tk->text_main, dpi, ABOUT_TAGLINE);
            about_draw_row(hdc, &lay.copyright, rc.right, FONT_CAPTION,
                           tk->text_dim, dpi, ABOUT_COPYRIGHT);
            about_draw_row(hdc, &lay.deps, rc.right, FONT_CAPTION,
                           tk->text_dim, dpi, deps_text);

            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_DRAWITEM: {
            LPDRAWITEMSTRUCT dis = (LPDRAWITEMSTRUCT)lParam;
            if (g_theme && dis && (int)dis->CtlID == IDOK) {
                draw_themed_button(dis, g_theme, 1);
                return TRUE;
            }
            return DefWindowProc(hwnd, msg, wParam, lParam);
        }
        case WM_COMMAND:
            if (LOWORD(wParam) == IDOK || LOWORD(wParam) == IDCANCEL)
                DestroyWindow(hwnd);
            return 0;
        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE || wParam == VK_RETURN)
                DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            EnableWindow(GetParent(hwnd), TRUE);
            SetForegroundWindow(GetParent(hwnd));
            return 0;
        default:
            return DefWindowProc(hwnd, msg, wParam, lParam);
    }
    return 0;
}

void show_about_dialog(HWND parent) {
    static int registered = 0;
    if (!registered) {
        WNDCLASSEXA wc = {0};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = AboutDlgProc;
        wc.hInstance = g_hInst;
        wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        wc.lpszClassName = ABOUT_CLASS;
        RegisterClassExA(&wc);
        registered = 1;
    }

    /* Size the window from its content, not a magic constant. */
    int dpi = get_window_dpi(parent);
    AboutLayout lay;
    about_compute_layout(&lay, dpi);

    const DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU;
    RECT wr = { 0, 0, lay.client_w, lay.client_h };
    AdjustWindowRectEx(&wr, style, FALSE, WS_EX_DLGMODALFRAME);
    int dlgW = wr.right - wr.left;
    int dlgH = wr.bottom - wr.top;

    RECT parentRc;
    GetWindowRect(parent, &parentRc);
    int x = parentRc.left + (parentRc.right - parentRc.left - dlgW) / 2;
    int y = parentRc.top + (parentRc.bottom - parentRc.top - dlgH) / 2;

    HWND dlg = CreateWindowExA(
        WS_EX_DLGMODALFRAME, ABOUT_CLASS, "About Nutshell",
        style | WS_VISIBLE,
        x, y, dlgW, dlgH,
        parent, NULL, g_hInst, NULL);
    if (!dlg) return;

    /* Trim to the computed layout (see about_fit). */
    RECT at = { x, y, x + dlgW, y + dlgH };
    about_fit(dlg, &at);

    EnableWindow(parent, FALSE);

    /* Focus the OK button now the popup is shown and activated -- doing it
     * in WM_CREATE would be undone by the activation that follows. */
    {
        HWND hBtn = GetDlgItem(dlg, IDOK);
        if (hBtn) SetFocus(hBtn);
    }

    MSG m;
    while (IsWindow(dlg) && GetMessageW(&m, NULL, 0, 0) > 0) {
        /* Enter/Escape close the dialog wherever the focus is: once the OK
         * button has focus the key goes to the button, not here, and
         * IsDialogMessage's default-button handling never reaches an
         * owner-draw button. */
        if (m.message == WM_KEYDOWN &&
            (m.wParam == VK_ESCAPE || m.wParam == VK_RETURN) &&
            (m.hwnd == dlg || IsChild(dlg, m.hwnd))) {
            DestroyWindow(dlg);
            continue;
        }
        if (!IsDialogMessageW(dlg, &m)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    }
}

#endif /* _WIN32 */
