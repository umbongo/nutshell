/* The message box: its subclass proc (Enter, Shift+Enter, paste, wheel,
 * zoom), the bitmap and text paste helpers and the scrollbar sync. */
#ifdef _WIN32
#include <winsock2.h>   /* Must come before windows.h */
#endif

#include "ai_chat_internal.h"
#include "ai_input_text.h"
#include "main_chord_win.h"

#ifdef _WIN32
#include <stdio.h>

/* PNG encoder CLSID: {557CF406-1A04-11D3-9A73-0000F81EF32E} */
static const GPCLSID CLSID_PNG = {
    0x557CF406, 0x1A04, 0x11D3,
    {0x9A, 0x73, 0x00, 0x00, 0xF8, 0x1E, 0xF3, 0x2E}
};

/* Convert a clipboard bitmap to a base64-encoded PNG AiAttachment.
 * Returns NULL if the clipboard does not contain a bitmap or on error. */
static AiAttachment *clipboard_to_png_attachment(HWND owner)
{
    if (!IsClipboardFormatAvailable(CF_BITMAP))
        return NULL;
    if (!OpenClipboard(owner))
        return NULL;

    HBITMAP hbm = (HBITMAP)GetClipboardData(CF_BITMAP);
    if (!hbm) { CloseClipboard(); return NULL; }

    BITMAP bm_info;
    GetObject(hbm, sizeof(bm_info), &bm_info);

    GpBitmap *gpbmp = NULL;
    if (GdipCreateBitmapFromHBITMAP(hbm, NULL, &gpbmp) != 0 || !gpbmp) {
        CloseClipboard();
        return NULL;
    }
    CloseClipboard();

    IStream *stm = SHCreateMemStream(NULL, 0);
    if (!stm) {
        GdipDisposeImage((GpImage *)gpbmp);
        return NULL;
    }

    if (GdipSaveImageToStream((GpImage *)gpbmp, stm, &CLSID_PNG, NULL) != 0) {
        stm->lpVtbl->Release(stm);
        GdipDisposeImage((GpImage *)gpbmp);
        return NULL;
    }
    GdipDisposeImage((GpImage *)gpbmp);

    STATSTG stat;
    stm->lpVtbl->Stat(stm, &stat, STATFLAG_NONAME);
    size_t png_len = (size_t)stat.cbSize.QuadPart;

    unsigned char *png_buf = (unsigned char *)malloc(png_len);
    if (!png_buf) { stm->lpVtbl->Release(stm); return NULL; }

    LARGE_INTEGER zero_pos = {{0}};
    stm->lpVtbl->Seek(stm, zero_pos, STREAM_SEEK_SET, NULL);
    ULONG bytes_read = 0;
    stm->lpVtbl->Read(stm, png_buf, (ULONG)png_len, &bytes_read);
    stm->lpVtbl->Release(stm);

    if (bytes_read != (ULONG)png_len) { free(png_buf); return NULL; }

    size_t b64_size = ((png_len + 2) / 3) * 4 + 1;
    char *b64 = (char *)malloc(b64_size);
    if (!b64) { free(png_buf); return NULL; }

    size_t b64_len = base64_encode(png_buf, png_len, b64, b64_size);
    free(png_buf);
    if (b64_len == 0) { free(b64); return NULL; }

    const char *prefix = "data:image/png;base64,";
    size_t prefix_len = strlen(prefix);
    char *url = (char *)malloc(prefix_len + b64_len + 1);
    if (!url) { free(b64); return NULL; }
    memcpy(url, prefix, prefix_len);
    memcpy(url + prefix_len, b64, b64_len + 1);
    free(b64);

    AiAttachment *att = (AiAttachment *)calloc(1, sizeof(*att));
    if (!att) { free(url); return NULL; }
    att->base64_url = url;
    att->width = bm_info.bmWidth;
    att->height = bm_info.bmHeight;
    return att;
}

/* Pastes the clipboard's CF_UNICODETEXT into the (Unicode) message box with
 * every bare LF turned into CRLF, which is the only line end a multiline EDIT
 * breaks on (the transcript copies lines joined with LF). Returns 1 when text
 * was inserted, 0 when there was none (the caller then lets the control
 * paste). The clipboard is opened for the box itself. */
int ai_chat_input_paste_text(HWND hInput)
{
    return hInput && ai_input_paste(hInput) == 0;
}

/* Subclass proc for the multiline input: Enter sends, Shift+Enter inserts newline */
LRESULT CALLBACK ai_chat_input_subclass_proc(HWND hwnd, UINT msg,
                                           WPARAM wParam, LPARAM lParam,
                                           UINT_PTR uIdSubclass,
                                           DWORD_PTR dwRefData)
{
    {
        /* A live dictation recording is writing into this box: typing, paste,
         * cut, clear, undo and Delete/Backspace are swallowed until it ends. */
        HWND lp = GetParent(hwnd);
        const AiChatData *ld = lp ? (const AiChatData *)(LONG_PTR)GetWindowLongPtr(lp, GWLP_USERDATA)
                                  : NULL;
        if (ld && ld->voice_typing_locked && voice_typing_swallows(msg, (uintptr_t)wParam))
            return 0;
    }
    if (msg == WM_KEYDOWN || msg == WM_CHAR) {
        session_mark_user_active();
    }
    if (msg == WM_PAINT) {
        /* The default paint first, then the voice cue over an empty box. */
        LRESULT r = DefSubclassProc(hwnd, msg, wParam, lParam);
        HWND panel = GetParent(hwnd);
        AiChatData *pd = panel
            ? (AiChatData *)(LONG_PTR)GetWindowLongPtr(panel, GWLP_USERDATA) : NULL;
        if (pd && pd->voice_cue[0]) ai_chat_voice_paint_cue(pd, hwnd);
        return r;
    }
    if (msg == WM_PASTE) {
        HWND parent = GetParent(hwnd);
        AiChatData *pd = parent
            ? (AiChatData *)GetWindowLongPtr(parent, GWLP_USERDATA) : NULL;
        if (pd && IsClipboardFormatAvailable(CF_BITMAP)) {
            AiAttachment *att = clipboard_to_png_attachment(parent);
            if (att) {
                ai_attachment_free(&pd->pending_attachment);
                pd->pending_attachment = att;
                ai_input_replace_sel_utf8(hwnd, "[Image attached] ");
                return 0;
            }
        }
        /* Text: LF -> CRLF so pasted lines stay lines. Our own insert
         * replaces the control's, so it must not run a second time. */
        if (ai_chat_input_paste_text(hwnd)) return 0;
        /* Fall through to the control's own paste */
    }
    if (msg == WM_KEYDOWN && wParam == VK_RETURN) {
        int shift = GetKeyState(VK_SHIFT) & 0x8000;
        AiInputAction action = ai_input_key_action(1, shift ? 1 : 0);
        if (action == AI_INPUT_SEND) {
            /* Trigger the send button */
            HWND parent = GetParent(hwnd);
            PostMessage(parent, WM_COMMAND,
                        MAKEWPARAM(IDC_CHAT_SEND, BN_CLICKED), 0);
            return 0; /* eat the Enter key */
        }
        /* AI_INPUT_NEWLINE: fall through to default (inserts newline) */
    }
    if (msg == WM_KEYDOWN && main_chord_now(wParam) != MCHORD_NONE) {
        /* A main-window chord: Ctrl+0 resets the chat zoom (the panel, as for
         * Ctrl+= and Ctrl+-); the others reach the main window through the
         * panel. The character the key-down queued (Ctrl+Tab's tab) is
         * dropped first, so it never lands in the box. */
        HWND parent = GetParent(hwnd);
        const ULONG_PTR scan = ((ULONG_PTR)lParam >> 16) & 0x1FFu;
        MSG qm;
        while (PeekMessageW(&qm, hwnd, WM_CHAR, WM_DEADCHAR, PM_NOREMOVE) &&
               (((ULONG_PTR)qm.lParam >> 16) & 0x1FFu) == scan) {
            (void)PeekMessageW(&qm, hwnd, WM_CHAR, WM_DEADCHAR, PM_REMOVE);
        }
        if (parent) SendMessage(parent, msg, wParam, lParam);
        return 0;
    }
    if (msg == WM_KEYDOWN && (GetKeyState(VK_CONTROL) & 0x8000)) {
        if (wParam == VK_OEM_PLUS  || wParam == (WPARAM)'='
         || wParam == VK_OEM_MINUS || wParam == (WPARAM)'-') {
            HWND parent = GetParent(hwnd);
            if (parent) SendMessage(parent, msg, wParam, lParam);
            return 0;
        }
    }
    if (msg == WM_MOUSEWHEEL) {
        int zdelta = GET_WHEEL_DELTA_WPARAM(wParam);
        /* Ctrl+Wheel: forward to parent so ai_chat_apply_zoom runs */
        if (GetKeyState(VK_CONTROL) & 0x8000) {
            HWND parent = GetParent(hwnd);
            if (parent) SendMessage(parent, msg, wParam, lParam);
            return 0;
        }
        /* Whether WM_MOUSEWHEEL targets the window under the cursor or the
         * window with keyboard focus is a per-machine setting
         * (HKCU\Control Panel\Desktop\MouseWheelRouting: 2 = under cursor,
         * the Windows 10/11 default; 0/1 = focus window). On the
         * maintainer's box it's 2, so this handler mostly only ever sees a
         * wheel message when the cursor really is over the input -- this
         * check is defence for the 0/1 case (and for any other host where
         * it differs), not the fix for the reported bug (that turned out
         * to be the box's own hit-test in ai_panel_layout.c -- see
         * thinking_wheel_over_box()/thinking_wheel_should_chain()). Route
         * an under-cursor wheel to whatever one of our own windows is
         * actually under it (same pattern settings.c uses for its
         * multiline notes field, generalised with WindowFromPoint instead
         * of a single hard-coded control): if that's this input box,
         * handle it below; if it's some other child of ours (typically
         * the chat list), hand it there directly; if the mouse is over
         * neither, hand off to the panel, whose own WM_MOUSEWHEEL default
         * forwards to the chat list anyway. GetWindowThreadProcessId scopes
         * this to our own thread's windows so a wheel over some unrelated
         * window (routed here only under setting 0/1, where it follows
         * focus regardless of the cursor) doesn't get redirected into it. */
        POINT wpt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        HWND hit = WindowFromPoint(wpt);
        {
            /* The box's scrollbar lies over its right edge: part of the box. */
            HWND wp = GetParent(hwnd);
            const AiChatData *wd = wp
                ? (const AiChatData *)(LONG_PTR)GetWindowLongPtr(wp, GWLP_USERDATA) : NULL;
            if (wd && hit && hit == wd->hInputScrollbar) hit = hwnd;
        }
        if (hit && hit != hwnd &&
            GetWindowThreadProcessId(hit, NULL) == GetCurrentThreadId()) {
            return SendMessage(hit, msg, wParam, lParam);
        }
        if (!hit || hit != hwnd) {
            HWND panel = GetParent(hwnd);
            if (panel) return SendMessage(panel, msg, wParam, lParam);
            return 0;
        }
        int scroll = edit_scroll_wheel_delta(zdelta, WHEEL_DELTA, 3);
        HWND parent = GetParent(hwnd);
        if (parent) {
            AiChatData *d = (AiChatData *)GetWindowLongPtr(parent,
                                                           GWLP_USERDATA);
            if (d) {
                int first = (int)SendMessage(hwnd, EM_GETFIRSTVISIBLELINE, 0, 0);
                ai_chat_input_scroll_to(d, first + scroll);
                ai_chat_input_sync_scroll(d);
            }
        }
        return 0;
    }
    if (msg == WM_SETTEXT || msg == WM_KEYDOWN || msg == WM_LBUTTONUP) {
        /* Setting the text sends no EN_CHANGE (a multiline EDIT), so the box
         * is fitted here; a key or a drag can have scrolled it. */
        LRESULT r = DefSubclassProc(hwnd, msg, wParam, lParam);
        HWND panel = GetParent(hwnd);
        AiChatData *pd = panel
            ? (AiChatData *)(LONG_PTR)GetWindowLongPtr(panel, GWLP_USERDATA) : NULL;
        if (msg == WM_SETTEXT) ai_chat_input_fit(pd);
        else ai_chat_input_sync_scroll(pd);
        return r;
    }
    if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(hwnd, ai_chat_input_subclass_proc, uIdSubclass);
    }
    (void)dwRefData;
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

int ai_chat_input_visible(const AiChatData *d)
{
    if (!d || !d->hInput) return 1;
    RECT wrc;
    GetWindowRect(d->hInput, &wrc);
    return ai_composer_visible_lines(wrc.bottom - wrc.top, d->input_line_h, d->dpi);
}

/* Bring line `first` to the top of the box, as far as the text allows. */
void ai_chat_input_scroll_to(AiChatData *d, int first)
{
    if (!d || !d->hInput) return;
    int total = (int)SendMessage(d->hInput, EM_GETLINECOUNT, 0, 0);
    int cur = (int)SendMessage(d->hInput, EM_GETFIRSTVISIBLELINE, 0, 0);
    int to = ai_composer_first_line(first, total, ai_chat_input_visible(d));
    if (to != cur) SendMessage(d->hInput, EM_LINESCROLL, 0, (LPARAM)(to - cur));
}

/* Drop any blank lines the box shows past its text, then match the scrollbar
 * to it. The scrollbar is shown only while the text overflows; its own style
 * bit is read, not IsWindowVisible(), which is 0 under a hidden panel. */
void ai_chat_input_sync_scroll(AiChatData *d)
{
    if (!d || !d->hInput || !d->hInputScrollbar) return;
    ai_chat_input_scroll_to(d, (int)SendMessage(d->hInput, EM_GETFIRSTVISIBLELINE, 0, 0));

    int total = (int)SendMessage(d->hInput, EM_GETLINECOUNT, 0, 0);
    int first = (int)SendMessage(d->hInput, EM_GETFIRSTVISIBLELINE, 0, 0);
    int vis = ai_chat_input_visible(d);
    csb_set_range(d->hInputScrollbar, 0, total > 1 ? total - 1 : 0, vis);
    csb_set_pos(d->hInputScrollbar, first);

    int needed = total > vis;
    int shown = (GetWindowLongPtr(d->hInputScrollbar, GWL_STYLE) & WS_VISIBLE) != 0;
    if (needed != shown)
        ShowWindow(d->hInputScrollbar, needed ? SW_SHOWNA : SW_HIDE);
}

/* Set the box's text area: the padding above the first line, whole lines
 * below it, and room at the right for the scrollbar whether or not it shows,
 * so that its coming and going never re-wraps the text. The control forgets
 * this on a resize and a font change. */
void ai_chat_input_format(AiChatData *d)
{
    if (!d || !d->hInput) return;
    RECT crc;
    GetClientRect(d->hInput, &crc);
    int lh = d->input_line_h > 0 ? d->input_line_h : ns_scale(16, d->dpi);
    RECT want;
    want.left = ns_scale(SP_SM, d->dpi);
    want.top = ai_composer_pad_y(lh, d->dpi);
    want.right = crc.right - CSB_WIDTH;
    want.bottom = want.top + ai_chat_input_visible(d) * lh;
    if (want.right <= want.left) want.right = want.left + 1;

    RECT have = {0, 0, 0, 0};
    SendMessage(d->hInput, EM_GETRECT, 0, (LPARAM)&have);
    if (EqualRect(&have, &want)) return;
    /* EM_SETRECT insets what it is given by this much when the control has
     * WS_BORDER; EM_GETRECT returns the result. */
    int inset = GetSystemMetrics(SM_CXBORDER) + 1;
    InflateRect(&want, inset, inset);
    SendMessage(d->hInput, EM_SETRECT, 0, (LPARAM)&want);
}

/* The box's text changed: make the box as tall as it needs, up to
 * AI_COMPOSER_MAX_LINES, then settle its scroll position. */
void ai_chat_input_fit(AiChatData *d)
{
    if (!d || !d->hInput || !d->hInputScrollbar || d->input_fitting) return;
    d->input_fitting = 1;
    d->input_lines = (int)SendMessage(d->hInput, EM_GETLINECOUNT, 0, 0);
    RECT wrc;
    GetWindowRect(d->hInput, &wrc);
    if (wrc.bottom - wrc.top != ai_chat_input_h(d))
        ai_chat_relayout_composer(d);
    else
        ai_chat_input_sync_scroll(d);
    d->input_fitting = 0;
}

static AiChatData *panel_data(HWND hwnd)
{
    if (!hwnd || !IsWindow(hwnd)) return NULL;
    return (AiChatData *)(LONG_PTR)GetWindowLongPtr(hwnd, GWLP_USERDATA);
}

void ai_chat_take_draft(HWND hwnd, AiChatDraft *out)
{
    memset(out, 0, sizeof(*out));
    AiChatData *d = panel_data(hwnd);
    if (!d || !d->hInput) return;
    int len = GetWindowTextLengthW(d->hInput);
    if (len > 0) {
        out->text = (WCHAR *)calloc((size_t)len + 1, sizeof(WCHAR));
        if (!out->text) return;
        GetWindowTextW(d->hInput, out->text, len + 1);
        SendMessageW(d->hInput, EM_GETSEL, (WPARAM)&out->sel_start,
                     (LPARAM)&out->sel_end);
    }
    out->attachment = d->pending_attachment;
    d->pending_attachment = NULL;
}

void ai_chat_show_caret(HWND hwnd)
{
    AiChatData *d = panel_data(hwnd);
    if (!d || !d->hInput) return;
    SendMessageW(d->hInput, EM_SCROLLCARET, 0, 0);
    ai_chat_input_sync_scroll(d);
}

void ai_chat_put_draft(HWND hwnd, AiChatDraft *draft)
{
    AiChatData *d = panel_data(hwnd);
    if (d && d->hInput && draft->text) {
        SetWindowTextW(d->hInput, draft->text);
        SendMessageW(d->hInput, EM_SETSEL, (WPARAM)draft->sel_start,
                     (LPARAM)draft->sel_end);
        ai_chat_show_caret(hwnd);
    }
    if (d && draft->attachment) {
        ai_attachment_free(&d->pending_attachment);
        d->pending_attachment = draft->attachment;
        draft->attachment = NULL;
    }
    ai_attachment_free(&draft->attachment);
    if (draft->text) {
        secure_zero(draft->text, wcslen(draft->text) * sizeof(WCHAR));
        free(draft->text);
    }
    memset(draft, 0, sizeof(*draft));
}

#endif /* _WIN32 */
