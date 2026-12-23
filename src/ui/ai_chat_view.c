/* The panel's view: layout helpers, panel state, busy indicator, display
 * rebuild, header, relayout and zoom. */
#ifdef _WIN32
#include <winsock2.h>   /* Must come before windows.h */
#endif

#include "ai_chat_internal.h"
#include "ai_header_layout.h"
#include "chat_rebuild.h"
#include "voice_config.h"
#include "voice_gate.h"
#include "voice_win.h"
#include "main_chord_win.h"

#ifdef _WIN32
#include <stdio.h>
#include <stdlib.h>

/* Subclass for owner-drawn buttons: suppress WM_ERASEBKGND to prevent
 * white flicker during parent resize.  WM_DRAWITEM already fills the
 * entire button rect, so erasing is redundant. */
LRESULT CALLBACK ai_chat_btn_noerase_subclass(
    HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam,
    UINT_PTR uIdSubclass, DWORD_PTR dwRefData)
{
    (void)dwRefData;
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_KEYDOWN && main_chord_now(wParam) != MCHORD_NONE) {
        /* A focused button hands the main-window chords (and Ctrl+0) to the
         * panel, as the input box and the list do. */
        HWND panel = GetParent(hwnd);
        if (panel) SendMessage(panel, msg, wParam, lParam);
        return 0;
    }
    if (msg == WM_NCDESTROY)
        RemoveWindowSubclass(hwnd, ai_chat_btn_noerase_subclass, uIdSubclass);
    if (msg == WM_SETTEXT) {
        /* The Send button flips to Stop and back as the assistant becomes
         * busy and idle: the mic button's disabled look follows. */
        LRESULT r = DefSubclassProc(hwnd, msg, wParam, lParam);
        HWND panel = GetParent(hwnd);
        AiChatData *pd = panel ? (AiChatData *)(LONG_PTR)GetWindowLongPtr(panel, GWLP_USERDATA)
                               : NULL;
        if (pd && pd->hSendBtn == hwnd) ai_chat_voice_busy_changed(pd);
        return r;
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

/* Convert device pixels back to a 96-DPI base value (inverse of ns_scale,
 * round-half-up). dpi <= 0 is treated as 96. */
int ai_chat_unscale(int px, int dpi)
{
    if (dpi <= 0) dpi = 96;
    return (px * 96 + dpi / 2) / dpi;
}

/* The message box's height in device pixels: as many lines as its text takes
 * (ai_composer_h()), or the height the sash was dragged to if that is more,
 * never over half the panel. The one place it is decided -- used by the layout,
 * paint and hit-testing alike. */
int ai_chat_input_h(const AiChatData *d)
{
    RECT rc = {0, 0, 1, 1};
    if (d->hwnd) GetClientRect(d->hwnd, &rc);
    return ai_composer_h(d->input_lines, ns_scale(d->input_base_h, d->dpi),
                         rc.bottom, d->input_line_h, d->dpi);
}

/* Compute the panel's top-level tiling (header/thread/status/sash/composer)
 * for the current client size -- the one place composer_h is decided, shared
 * by ai_chat_relayout(), WM_PAINT and every status-line hit-test helper below so
 * they never disagree with each other. */
void ai_chat_compute_layout(AiChatData *d, AiPanelLayout *out)
{
    RECT rc = {0, 0, 1, 1};
    if (d->hwnd) GetClientRect(d->hwnd, &rc);
    NsRect panel = { 0, 0, rc.right, rc.bottom };

    int margin = ns_scale(5, d->dpi);
    int input_h = ai_chat_input_h(d);
    int composer_h = input_h + margin;
    ai_panel_layout(panel, d->dpi, composer_h, out);
}

/* Decide and push the empty/no-key/no-session state (ai_panel_states.h)
 * to the chat list view. chat_listview only paints/hit-tests it while
 * the message list actually has zero items, so it is harmless (and
 * cheap) to call this any time the inputs to the decision might have
 * changed: the panel is shown, the session changes, the API key changes,
 * or the conversation is reset. See the spec's "Empty and blocked
 * states (frame C)" section. */
void ai_chat_update_panel_state(AiChatData *d)
{
    if (!d || !d->hChatList) return;

    int state;
    if (d->forced_state >= 0)
        state = d->forced_state;
    else if (!d->active_io)
        state = AI_STATE_NO_SESSION;
    else if (d->api_key[0] == '\0')
        state = AI_STATE_NO_KEY;
    else
        state = AI_STATE_EMPTY;

    chat_listview_set_state(d->hChatList, state, d->context_lines);

    /* The voice hint: one more line under the empty state while voice is on. */
    char hint[160];
    hint[0] = '\0';
    if (state == AI_STATE_EMPTY && voice_gate_on()) {
        const Settings *vs = ui_current_settings();
        (void)ai_panel_voice_hint(vs ? vs->voice_ptt_mode : VOICE_MODE_TOGGLE,
                                  vs ? vs->voice_ptt_key : VOICE_PTT_RIGHT_SHIFT,
                                  vs ? vs->voice_auto_send : 0,
                                  hint, sizeof(hint));
    }
    chat_listview_set_state_hint(d->hChatList, hint);
}

/* Start (or replace) the busy-indicator text shown in place of the status
 * line's context meter numbers while a command/response is in flight (the
 * per-message activity dot + word in the header covers most of the same
 * ground, but callers here have more specific text, e.g. "waiting for
 * output"). */
void ai_chat_start_indicator(AiChatData *d, const char *base)
{
    if (!d) return;
    if (strcmp(base, "thinking") == 0)
        d->context_label[0] = '\0';   /* inline indicator shows timing */
    else
        snprintf(d->context_label, sizeof(d->context_label), "%c%s",
            base[0] >= 'a' && base[0] <= 'z' ? (char)(base[0]-32) : base[0],
            base + 1);
    ai_chat_header_invalidate(d);
}

/* Free all thinking history entries. */
void ai_chat_thinking_history_clear(AiChatData *d)
{
    for (int i = 0; i < d->thinking_cap; i++)
        free(d->thinking_history[i]);
    free(d->thinking_history);
    d->thinking_history = NULL;
    d->thinking_cap = 0;
    d->stream_thinking[0] = '\0';
    d->stream_thinking_len = 0;
}

int ai_chat_thinking_set(AiChatData *d, int idx, const char *text)
{
    if (!d || idx < 0) return -1;
    char *copy = NULL;
    if (text) {
        copy = _strdup(text);
        if (!copy) return -1;
    }
    if (idx >= d->thinking_cap) {
        int cap = d->thinking_cap > 0 ? d->thinking_cap : AI_CONV_INITIAL_CAP;
        while (cap <= idx) cap *= 2;
        char **np = (char **)realloc(d->thinking_history,
                                     (size_t)cap * sizeof(char *));
        if (!np) {
            free(copy);
            return -1;
        }
        for (int i = d->thinking_cap; i < cap; i++) np[i] = NULL;
        d->thinking_history = np;
        d->thinking_cap = cap;
    }
    free(d->thinking_history[idx]);
    d->thinking_history[idx] = copy;
    return 0;
}

/* Rebuild the chat display from the conversation history.
 * Used when switching sessions (and redocking) to replay the loaded
 * conversation. Which rows a stored turn yields is chat_rebuild_replay()'s
 * (src/core/chat_rebuild.c, native tests): the rows of every tool call and
 * its result, the replayed command rows of the session's run log, the live
 * batches' cards. This clears the list, calls it and invalidates the
 * ChatListView. */
void ai_chat_rebuild_display(AiChatData *d)
{
    if (!d) return;

    chat_msg_list_clear(&d->msg_list);
    d->stream_ai_item = NULL;

    /* No welcome placeholder any more -- an empty msg_list here (no real
     * messages replayed) is painted by chat_listview as the empty/no-key/
     * no-session state instead (see ai_chat_update_panel_state()). */
    /* What each settings call put under its tool answer: the "Settings changed" row
     * (the button only while the record is unused), then its refused line, "Not
     * applied" row and "Applied but not saved" row, each call's rows in one group. */
    enum { SROWS_MAX = AIS_UNDO_RECS_MAX * 4 };
    static char srow_text[SROWS_MAX][AIS_ROW_TEXT_MAX];   /* UI thread only */
    static char srow_key[AIS_UNDO_RECS_MAX][48];
    ChatRebuildSettingsRow srows[SROWS_MAX];
    int n_srows = 0;
    if (d->active_state && d->active_state->settings_undo) {
        const AiSettingsUndoLog *ulog = d->active_state->settings_undo;
        for (int i = 0; i < ulog->n && i < AIS_UNDO_RECS_MAX; i++) {
            const AiSettingsUndoRec *rec = &ulog->recs[i];
            (void)ai_settings_undo_key(rec->serial, srow_key[i], sizeof srow_key[i]);
            if (ai_settings_undo_rec_text(rec, srow_text[n_srows], sizeof srow_text[0]) > 0) {
                srows[n_srows].call_id = rec->call_id;
                srows[n_srows].text = srow_text[n_srows];
                srows[n_srows].undo_state = rec->used ? CHAT_UNDO_DONE : CHAT_UNDO_SHOWN;
                srows[n_srows].key = srow_key[i];
                srows[n_srows].group = rec->serial;
                n_srows++;
            }
            for (int x = 0; x < 3 && n_srows < SROWS_MAX; x++) {
                if (ai_settings_rec_extra_row(rec, x, srow_text[n_srows], sizeof srow_text[0]) <= 0)
                    continue;
                srows[n_srows].call_id = rec->call_id;
                srows[n_srows].text = srow_text[n_srows];
                srows[n_srows].undo_state = CHAT_UNDO_NONE;
                srows[n_srows].key = NULL;
                srows[n_srows].group = rec->serial;
                n_srows++;
            }
        }
    }
    chat_rebuild_replay_settings(&d->msg_list, &d->conv, d->thinking_history,
                        d->thinking_cap,
                        d->active_state ? &d->active_state->run_log : NULL,
                        d->active_state ? &d->active_state->batches : NULL,
                        srows, n_srows);

    if (d->hChatList) {
        chat_listview_invalidate(d->hChatList);
        chat_listview_scroll_to_bottom(d->hChatList);
    }
    ai_chat_update_context_bar(d);
}

/* Add a tooltip to a child control */
void ai_chat_add_tooltip(HWND hTooltip, HWND hCtrl, const char *text)
{
    if (!hTooltip || !hCtrl) return;
    TOOLINFO ti;
    memset(&ti, 0, sizeof(ti));
    ti.cbSize   = sizeof(ti);
    ti.uFlags   = TTF_SUBCLASS | TTF_IDISHWND;
    ti.hwnd     = GetParent(hCtrl);
    ti.uId      = (UINT_PTR)hCtrl;
    ti.lpszText = (LPSTR)text;
    SendMessage(hTooltip, TTM_ADDTOOL, 0, (LPARAM)&ti);
}

/* Draw one of the header's square icon buttons (New chat / Save / Undock
 * or Dock) as a tactile key: the raised surface on the header's bg_primary,
 * a built-in vector icon centred on the face -- no label, per the frame-B
 * header design.  The key's lip and shadow are inside the button's rect, so
 * the face is ns_key_depth(dpi) shorter than the window.  These are real child
 * windows: the press comes from ODS_SELECTED, hover from the themed_button
 * subclass rather than ns_hover. */
void ai_chat_draw_header_icon_button(LPDRAWITEMSTRUCT dis,
                                     const ThemeColors *theme, int dpi,
                                     NsIconId icon)
{
    if (!dis || !theme) return;
    HDC hdc = dis->hDC;
    RECT rc = dis->rcItem;
    themed_button_track_hover(dis->hwndItem);
    HBRUSH under = CreateSolidBrush(theme_cr(theme->bg_primary));
    FillRect(hdc, &rc, under);   /* the key is seeded from what is behind it */
    DeleteObject(under);

    NsKeyState state = (dis->itemState & ODS_DISABLED) ? NS_KEY_DISABLED
                     : (dis->itemState & ODS_SELECTED) ? NS_KEY_PRESSED
                     : themed_button_is_hot(dis->hwndItem) ? NS_KEY_HOVER
                                                           : NS_KEY_REST;
    const ThemeTokens *tok = ns_tokens();
    ns_draw_icon_key(hdc, &rc, tok, &tok->raised, NS_KEY_KIND_TEXT,
                     theme->bg_primary, state,
                     ((dis->itemState & ODS_FOCUS) &&
                      !(dis->itemState & ODS_NOFOCUSRECT)) ? 1 : 0,
                     icon, 0, dpi);
}

/* The one-word activity status the header shows; "" while idle. */
static const char *ai_chat_header_word(const AiChatData *d)
{
    switch (d->activity.phase) {
    case ACTIVITY_PROCESSING: return "Processing";
    case ACTIVITY_THINKING:   return "Thinking";
    case ACTIVITY_RESPONDING: return "Responding";
    case ACTIVITY_EXECUTING:  return "Executing";
    case ACTIVITY_WAITING:    return "Waiting";
    default:                  return "";
    }
}

/* What the header's status slot says: a status note (context_label), else
 * the voice cue, else the activity word; NULL when there is none. *is_word
 * is 1 for the activity word (painted in the health colour, the notes in
 * text_dim). UTF-8. */
const char *ai_chat_header_text(const AiChatData *d, int *is_word)
{
    const char *word = ai_chat_header_word(d);
    const char *t = ai_header_status_pick(d->context_label, d->voice_cue, word);
    if (is_word) *is_word = (t != NULL && t == word);
    return t;
}

/* UTF-8 to a wide buffer of `cap` chars; returns the length without the
 * terminating NUL (0 on failure or empty). */
static int ai_chat_header_widen(const char *u, wchar_t *w, int cap)
{
    if (!u || cap < 1) return 0;
    w[0] = L'\0';
    int n = MultiByteToWideChar(CP_UTF8, 0, u, -1, w, cap);
    if (n <= 0) { w[cap - 1] = L'\0'; return 0; }
    return n - 1;
}

#define HEADER_TEXT_MAX 300

/* The activity dot's diameter, px; the width below and the paint both come
 * from it. */
static int ai_chat_header_dot_sz(const AiChatData *d)
{
    return ns_scale(6, d->dpi);
}

/* Width of the activity dot and the gap after it; 0 while idle. */
static int ai_chat_header_dot_w(const AiChatData *d)
{
    if (d->activity.phase == ACTIVITY_IDLE) return 0;
    return ai_chat_header_dot_sz(d) + ns_scale(SP_XS, d->dpi);
}

/* Header geometry, shared by ai_chat_relayout() (the buttons),
 * ai_chat_header_sync() (the status tooltip, as the status comes and goes)
 * and the header paint: measures the status (the activity dot, if any,
 * plus the picked text in FONT_CAPTION), then lets ai_header_layout() place
 * the row so the status starts at the left pad and can never land under the
 * buttons. `hdc` may be NULL (no status is assumed); pass a real one for
 * accurate sizes. */
static void ai_chat_header_layout(AiChatData *d, NsRect header, HDC hdc,
                                  AiHeaderLayout *out)
{
    int pad_sm = ns_scale(SP_SM, d->dpi);
    AiHeaderMeasure m;
    m.header       = header;
    m.pad          = pad_sm;
    m.gap          = pad_sm;
    m.btn_h        = ns_scale(SP_XL, d->dpi);   /* the tab bar keys' square face */
    m.buttons_w    = 3 * m.btn_h + 2 * pad_sm;
    m.status_w     = 0;
    m.min_status_w = 0;

    if (hdc) {
        const char *text = ai_chat_header_text(d, NULL);
        if (text) {
            SIZE sz = {0, 0};
            wchar_t w[HEADER_TEXT_MAX];
            int wl = ai_chat_header_widen(text, w, HEADER_TEXT_MAX);
            HGDIOBJ old = SelectObject(hdc, ns_font(FONT_CAPTION, d->dpi));
            if (wl > 0) GetTextExtentPoint32W(hdc, w, wl, &sz);
            int dot_w = ai_chat_header_dot_w(d);
            m.status_w = dot_w + sz.cx + ns_scale(SP_XS, d->dpi) / 2;
            /* Dropped only below the dot, its gap and about three letters. */
            SIZE three = {0, 0};
            GetTextExtentPoint32W(hdc, L"mmm", 3, &three);
            m.min_status_w = dot_w + three.cx;
            if (m.min_status_w > m.status_w) m.min_status_w = m.status_w;
            if (old) SelectObject(hdc, old);
        }
    }
    ai_header_layout(&m, out);
}

/* Move the header status's tooltip tool onto the status slot (an empty rect
 * while nothing is shown), only when it changed. The text comes from
 * TTN_GETDISPINFO, so it is always the full, unclipped status. */
static void ai_chat_header_tip_update(AiChatData *d, const AiHeaderLayout *hl)
{
    if (!d->hTooltip) return;
    NsRect r = { 0, 0, 0, 0 };
    if (hl->status_shown && hl->status.w > 0) r = hl->status;
    if (r.x == d->header_tip.x && r.y == d->header_tip.y &&
        r.w == d->header_tip.w && r.h == d->header_tip.h)
        return;
    d->header_tip = r;
    TOOLINFO ti;
    memset(&ti, 0, sizeof(ti));
    ti.cbSize = sizeof(ti);
    ti.hwnd   = d->hwnd;
    ti.uId    = (UINT_PTR)(STATUS_TOOL_BASE + STATUS_TOOL_HEADER);
    if (r.w > 0 && r.h > 0) SetRect(&ti.rect, r.x, r.y, r.x + r.w, r.y + r.h);
    else SetRectEmpty(&ti.rect);
    SendMessage(d->hTooltip, TTM_NEWTOOLRECT, 0, (LPARAM)&ti);
}

/* Re-place the status tooltip for the current status. Called before
 * the panel paints: the word (and so its width) changes with the phase,
 * between resizes. */
void ai_chat_header_sync(AiChatData *d)
{
    if (!d || !d->hwnd) return;
    AiPanelLayout l;
    ai_chat_compute_layout(d, &l);
    HDC hdc = GetDC(d->hwnd);
    AiHeaderLayout hl;
    ai_chat_header_layout(d, l.header, hdc, &hl);
    if (hdc) ReleaseDC(d->hwnd, hdc);
    ai_chat_header_tip_update(d, &hl);
}

/* The nutshell on the Send key, loaded at the size it is drawn at and kept
 * until the scale changes. A size the .ico does not hold is scaled down from
 * the next one up. */
HICON ai_chat_send_icon(AiChatData *d)
{
    int px = ns_scale(SZ_SEND_ICON, d->dpi);
    if (d->hSendIcon && d->send_icon_px == px) return d->hSendIcon;
    HICON icon = NULL;
    if (FAILED(LoadIconWithScaleDown(GetModuleHandleW(NULL),
                                     MAKEINTRESOURCEW(IDI_APPICON), px, px, &icon)))
        return d->hSendIcon;
    if (d->hSendIcon) DestroyIcon(d->hSendIcon);
    d->hSendIcon = icon;
    d->send_icon_px = px;
    return icon;
}

/* The message box's width: the row less Send and, with voice on, the mic. */
static int ai_chat_input_w(const AiChatData *d, int composer_w)
{
    int send_w = ns_scale(SZ_SEND, d->dpi);
    int margin = ns_scale(5, d->dpi);
    int w = composer_w - 2 * ns_scale(SP_SM, d->dpi) - send_w - margin;
    if (d->hMicBtn) w -= send_w + margin;
    return w > 1 ? w : 1;
}

/* Reposition all child controls from ai_panel_layout()'s header/thread/
 * status/sash/composer tiling (ai_chat_compute_layout()). Called once at the
 * end of WM_CREATE and again on every WM_SIZE; with `composer_only`, when
 * only the message box's height has changed. */
static void ai_chat_relayout_ex(AiChatData *d, int composer_only)
{
    if (!d || !d->hwnd) return;

    int margin = ns_scale(5, d->dpi);
    int send_w = ns_scale(SZ_SEND, d->dpi);   /* the keys are square */
    /* Send and the microphone are keys: their lip and shadow hang below the
     * input row (into the composer's bottom margin), so the face ends level
     * with the box. */
    int key_depth = ns_key_depth(d->dpi);

    AiPanelLayout l;
    ai_chat_compute_layout(d, &l);

    /* The box's width decides how its text wraps, and so its height: set the
     * width first, count the lines, then lay out. */
    if (d->hInput && !composer_only) {
        int w = ai_chat_input_w(d, l.composer.w);
        RECT wrc;
        GetWindowRect(d->hInput, &wrc);
        if (wrc.right - wrc.left != w) {
            POINT at = { wrc.left, wrc.top };
            ScreenToClient(d->hwnd, &at);
            /* Repainted here: the move below is no change when the height
             * stays, and would leave the border where it was. */
            MoveWindow(d->hInput, at.x, at.y, w, wrc.bottom - wrc.top, TRUE);
        }
        ai_chat_input_format(d);
        d->input_lines = (int)SendMessage(d->hInput, EM_GETLINECOUNT, 0, 0);
        ai_chat_compute_layout(d, &l);
    }
    int input_h = ai_chat_input_h(d);

    /* ---- Header: the status (painted -- see WM_PAINT) from the left,
     * three icon buttons right-aligned; both placed by
     * ai_header_layout(). ---- */
    {
        /* A square face centred in the header, like the tab bar's keys; the
         * lip and shadow hang below it, inside the taller window. */
        int face = ns_scale(SP_XL, d->dpi);
        int btn_h = face + key_depth;
        int pad_sm = ns_scale(SP_SM, d->dpi);
        AiHeaderLayout hl;
        HDC hdc = GetDC(d->hwnd);
        ai_chat_header_layout(d, l.header, hdc, &hl);
        if (hdc) ReleaseDC(d->hwnd, hdc);

        int by = hl.buttons.y;
        int bx = hl.buttons.x + hl.buttons.w - face;
        if (d->hUndockBtn)
            MoveWindow(d->hUndockBtn, bx, by, face, btn_h, TRUE);
        bx -= pad_sm + face;
        if (d->hSaveBtn)
            MoveWindow(d->hSaveBtn, bx, by, face, btn_h, TRUE);
        bx -= pad_sm + face;
        if (d->hNewChatBtn)
            MoveWindow(d->hNewChatBtn, bx, by, face, btn_h, TRUE);
    }

    /* ---- Thread: the chat list fills l.thread. ---- */
    {
        int disp_w = l.thread.w - CSB_WIDTH;
        if (disp_w < 1) disp_w = 1;
        int disp_h = l.thread.h < 1 ? 1 : l.thread.h;
        if (d->hDisplay)
            MoveWindow(d->hDisplay, l.thread.x, l.thread.y, disp_w, disp_h, TRUE);
        if (d->hDisplayScrollbar)
            MoveWindow(d->hDisplayScrollbar, l.thread.x + disp_w, l.thread.y,
                       CSB_WIDTH, disp_h, TRUE);
        if (d->hChatList && !composer_only)
            chat_listview_relayout(d->hChatList);
    }

    /* ---- Composer: the box from the left, the scrollbar inside its right
     * edge, and the square keys at its bottom right. With `composer_only`
     * the caller repaints them, together with the status row. ---- */
    {
        const BOOL redraw = !composer_only;
        int input_y = l.composer.y;
        int inset = ns_scale(SP_SM, d->dpi);   /* the header's and status row's inset */
        int input_x = l.composer.x + inset;
        int input_w = ai_chat_input_w(d, l.composer.w);
        int key_y = input_y + input_h - send_w;
        int send_x = l.composer.x + l.composer.w - send_w - inset;
        if (d->hInput)
            MoveWindow(d->hInput, input_x, input_y, input_w, input_h, redraw);
        if (d->hInputScrollbar)
            MoveWindow(d->hInputScrollbar,
                       input_x + input_w - STROKE_HAIRLINE - CSB_WIDTH,
                       input_y + STROKE_HAIRLINE, CSB_WIDTH,
                       input_h - 2 * STROKE_HAIRLINE, redraw);
        if (d->hSendBtn)
            MoveWindow(d->hSendBtn, send_x, key_y, send_w, send_w + key_depth, redraw);
        if (d->hMicBtn)
            MoveWindow(d->hMicBtn, send_x - margin - send_w, key_y,
                       send_w, send_w + key_depth, redraw);
        ai_chat_input_format(d);
        ai_chat_input_sync_scroll(d);
    }

    ai_chat_status_tools_update(d);
}

void ai_chat_relayout(AiChatData *d)
{
    ai_chat_relayout_ex(d, 0);
}

void ai_chat_relayout_composer(AiChatData *d)
{
    if (!d || !d->hwnd || !d->hInput) return;
    AiPanelLayout l;
    RECT was, dirty;
    GetWindowRect(d->hInput, &was);
    POINT at = { was.left, was.top };
    ScreenToClient(d->hwnd, &at);

    ai_chat_relayout_ex(d, 1);

    /* Repaint now, not at the next WM_PAINT: until then the box would cover
     * the status row's old place. The conversation goes first, with whatever
     * it gained from a shrinking box: it is the slow one, and must not come
     * between the status row and the box. */
    ai_chat_compute_layout(d, &l);
    int old_status_y = at.y - (l.composer.y - l.status.y);
    GetClientRect(d->hwnd, &dirty);
    if (old_status_y < l.status.y) {
        RECT gained = { 0, old_status_y, dirty.right, l.status.y };
        RedrawWindow(d->hwnd, &gained, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN);
    }
    if (d->hDisplay)
        RedrawWindow(d->hDisplay, NULL, NULL, RDW_ALLCHILDREN | RDW_UPDATENOW);
    dirty.top = l.status.y;
    RedrawWindow(d->hwnd, &dirty, NULL,
                 RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN |
                 RDW_UPDATENOW);
}

RECT ai_chat_to_RECT(NsRect r)
{
    RECT rc = { r.x, r.y, r.x + r.w, r.y + r.h };
    return rc;
}

/* Ask for a repaint of the header row without erasing it (the paint fills
 * the status strip itself). Call it when the header's status changes (the
 * activity word, a status note, the voice cue) or goes away with no
 * heartbeat left to repaint it. */
void ai_chat_header_invalidate(AiChatData *d)
{
    if (!d || !d->hwnd) return;
    AiPanelLayout l;
    ai_chat_compute_layout(d, &l);
    RECT rc = ai_chat_to_RECT(l.header);
    InvalidateRect(d->hwnd, &rc, FALSE);
    /* The status text changed: an open tip re-asks for it. Sent only on a
     * change, not on every heartbeat (FNV-1a of the picked text; 0 = none). */
    if (d->hTooltip) {
        const char *t = ai_chat_header_text(d, NULL);
        unsigned h = 0;
        if (t) {
            h = 2166136261u;
            for (const unsigned char *p = (const unsigned char *)t; *p; p++)
                h = (h ^ *p) * 16777619u;
            if (h == 0) h = 1;
        }
        if (h != d->header_tip_hash) {
            d->header_tip_hash = h;
            SendMessage(d->hTooltip, TTM_UPDATE, 0, 0);
        }
    }
}

/* Paint the header's status: while a session is active the activity dot,
 * then the status text (a note in text_dim, or the activity word in its
 * health colour), from the left pad. Every rect comes from
 * ai_header_layout(): the slot is left out when the row has no room for
 * it. */
void ai_chat_paint_header(AiChatData *d, HDC hdc)
{
    const ThemeTokens *tok = ns_tokens();
    AiPanelLayout l;
    ai_chat_compute_layout(d, &l);

    AiHeaderLayout hl;
    ai_chat_header_layout(d, l.header, hdc, &hl);

    /* The header is not erased on a repaint (the heartbeat invalidates it
     * with bErase FALSE, so as not to flicker the buttons), so the strip
     * the status can occupy -- from the left edge to the buttons -- is
     * filled with the panel background here first. It is also what clears
     * the status when it goes away. The fill stops at the rule along the
     * header's bottom, so the rule does not flicker either. */
    {
        int x0 = l.header.x;
        int x1 = hl.buttons.x;
        if (x1 > x0 && hl.status.h > 0) {
            RECT strip = { x0, hl.status.y, x1, l.header_rule.y };
            FillRect(hdc, &strip, d->hBrBgPrimary);
        }
        ns_draw_separator(hdc, l.header_rule.x,
                          l.header_rule.x + l.header_rule.w,
                          l.header_rule.y, theme_cr(tok->border));
    }

    int is_word = 0;
    const char *text = ai_chat_header_text(d, &is_word);
    if (!text || !hl.status_shown) return;

    HGDIOBJ old_f = SelectObject(hdc, ns_font(FONT_CAPTION, d->dpi));
    int dot_w = ai_chat_header_dot_w(d);
    COLORREF text_clr = theme_cr(tok->text_dim);

    if (dot_w > 0) {
        int dot_sz = ai_chat_header_dot_sz(d);
        int dot_x = hl.status.x;
        int dot_y = hl.status.y + (hl.status.h - dot_sz) / 2;

        COLORREF dot_clr;
        switch (d->activity.health) {
        case HEALTH_YELLOW:
            dot_clr = RGB(((d->theme->chat.indicator_yellow) >> 16) & 0xFF,
                          ((d->theme->chat.indicator_yellow) >> 8) & 0xFF,
                          (d->theme->chat.indicator_yellow) & 0xFF);
            break;
        case HEALTH_RED:
            dot_clr = RGB(((d->theme->chat.indicator_red) >> 16) & 0xFF,
                          ((d->theme->chat.indicator_red) >> 8) & 0xFF,
                          (d->theme->chat.indicator_red) & 0xFF);
            break;
        default:
            dot_clr = RGB(((d->theme->chat.indicator_green) >> 16) & 0xFF,
                          ((d->theme->chat.indicator_green) >> 8) & 0xFF,
                          (d->theme->chat.indicator_green) & 0xFF);
            break;
        }

        /* Only the dot pulses; the activity word keeps the steady colour so
         * its contrast on bg_primary does not dip with the phase. */
        if (is_word) text_clr = dot_clr;
        if (d->pulse_toggle && !ns_reduced_motion()) {
            COLORREF bg_c = RGB(((d->theme->bg_primary) >> 16) & 0xFF,
                                ((d->theme->bg_primary) >> 8) & 0xFF,
                                (d->theme->bg_primary) & 0xFF);
            dot_clr = RGB((GetRValue(dot_clr) + GetRValue(bg_c)) / 2,
                          (GetGValue(dot_clr) + GetGValue(bg_c)) / 2,
                          (GetBValue(dot_clr) + GetBValue(bg_c)) / 2);
        }

        HBRUSH hDotBr = CreateSolidBrush(dot_clr);
        HPEN hDotPn = CreatePen(PS_SOLID, 1, dot_clr);
        HGDIOBJ ob = SelectObject(hdc, hDotBr);
        HGDIOBJ op = SelectObject(hdc, hDotPn);
        Ellipse(hdc, dot_x, dot_y, dot_x + dot_sz, dot_y + dot_sz);
        SelectObject(hdc, op);
        SelectObject(hdc, ob);
        DeleteObject(hDotPn);
        DeleteObject(hDotBr);
    }

    wchar_t w[HEADER_TEXT_MAX];
    if (ai_chat_header_widen(text, w, HEADER_TEXT_MAX) > 0) {
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, text_clr);
        RECT wrc;
        wrc.left   = hl.status.x + dot_w;
        wrc.top    = hl.status.y;
        wrc.right  = hl.status.x + hl.status.w;
        wrc.bottom = hl.status.y + hl.status.h;
        DrawTextW(hdc, w, -1, &wrc,
                  DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
    }
    if (old_f) SelectObject(hdc, old_f);
}

/* Zoom the AI chat content fonts. Resizes the chat ListView fonts
 * (user messages + AI responses) and the user input textbox font.
 * Buttons keep the UI font; the context bar keeps the small font. */
void ai_chat_apply_zoom(AiChatData *d, int delta)
{
    if (!d) return;
    ai_chat_zoom_to(d, app_font_zoom(d->ui_font_size, delta));
}

/* As ai_chat_apply_zoom, to an absolute size (Ctrl+0 resets to the default). */
void ai_chat_zoom_to(AiChatData *d, int new_size)
{
    if (!d) return;
    if (new_size == d->ui_font_size)
        return;
    d->ui_font_size = new_size;

    if (!d->hChatList)
        return;

    int h = -MulDiv(new_size, d->dpi, 72);

    if (d->hChatFont) DeleteObject(d->hChatFont);
    if (d->hBoldFont) DeleteObject(d->hBoldFont);
    if (d->hMonoFont) DeleteObject(d->hMonoFont);

    d->hChatFont = CreateFont(h, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                              DEFAULT_CHARSET, OUT_TT_PRECIS,
                              CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                              DEFAULT_PITCH | FF_SWISS, APP_FONT_UI_FACE);
    d->hBoldFont = CreateFont(h, 0, 0, 0, FW_BOLD,
        FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS,
        APP_FONT_UI_FACE);
    d->hMonoFont = CreateFont(h, 0, 0, 0, FW_NORMAL,
        FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN,
        d->ai_font_name[0] ? d->ai_font_name : "Consolas");

    chat_listview_set_fonts(d->hChatList, d->hChatFont,
                            d->hMonoFont, d->hBoldFont,
                            d->hSmallFont);
    chat_listview_relayout(d->hChatList);

    /* Apply the same zoomable font to the user input textbox so its text
     * scales with the chat. Buttons, labels and the context bar continue
     * to use the fixed UI font (d->hFont). */
    if (d->hInput && d->hChatFont) {
        SendMessage(d->hInput, WM_SETFONT, (WPARAM)d->hChatFont, TRUE);
        HDC hdc_m = GetDC(d->hInput);
        if (hdc_m) {
            HGDIOBJ old_m = SelectObject(hdc_m, (HGDIOBJ)d->hChatFont);
            TEXTMETRIC tm_m;
            GetTextMetrics(hdc_m, &tm_m);
            d->input_line_h = tm_m.tmHeight + tm_m.tmExternalLeading;
            SelectObject(hdc_m, old_m);
            ReleaseDC(d->hInput, hdc_m);
        }
        ai_chat_relayout(d);   /* the box is as tall as its lines */
        InvalidateRect(d->hwnd, NULL, TRUE);
    }
}

/* The panel moved to a monitor with another scale (WM_DPICHANGED, or the main
 * window telling it so): take the new DPI, re-fetch the cached UI fonts, and
 * rebuild the fonts the panel owns -- the small bold font and the three
 * zoomable chat fonts -- from the same point sizes, so the user's zoom level
 * is kept. The old handles are deleted once nothing uses them. Then lay out
 * again: paint, hit-testing and the tooltip rects all read d->dpi. */
void ai_chat_apply_dpi(AiChatData *d, int dpi)
{
    if (!d) return;
    if (dpi <= 0) dpi = 96;
    d->dpi = dpi;

    if (d->hTooltip)
        SendMessage(d->hTooltip, TTM_SETMAXTIPWIDTH, 0, ns_scale(400, dpi));
    d->hFont = ns_font(FONT_BODY, dpi);

    HFONT old_small = d->hSmallFont;
    d->hSmallFont = CreateFont(app_font_px_height(8, dpi), 0, 0, 0, FW_BOLD,
                               FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                               OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                               CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS,
                               "Segoe UI");

    HFONT old_chat = d->hChatFont, old_bold = d->hBoldFont, old_mono = d->hMonoFont;
    if (d->hChatList) {
        chat_listview_set_dpi(d->hChatList, (UINT)dpi);
        int h = app_font_px_height(d->ui_font_size, dpi);
        d->hChatFont = CreateFont(h, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                  DEFAULT_CHARSET, OUT_TT_PRECIS,
                                  CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                  DEFAULT_PITCH | FF_SWISS, APP_FONT_UI_FACE);
        d->hBoldFont = CreateFont(h, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                                  DEFAULT_CHARSET, OUT_TT_PRECIS,
                                  CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                  DEFAULT_PITCH | FF_SWISS, APP_FONT_UI_FACE);
        d->hMonoFont = CreateFont(h, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                  DEFAULT_CHARSET, OUT_TT_PRECIS,
                                  CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                  FIXED_PITCH | FF_MODERN,
                                  d->ai_font_name[0] ? d->ai_font_name : "Consolas");
        chat_listview_set_fonts(d->hChatList,
                                d->hChatFont ? d->hChatFont : d->hFont,
                                d->hMonoFont, d->hBoldFont, d->hSmallFont);
        chat_listview_relayout(d->hChatList);
    }

    /* The input box follows the chat font (as at creation and in zoom). */
    HFONT in_font = d->hChatFont ? d->hChatFont : d->hFont;
    if (d->hInput && in_font) {
        SendMessage(d->hInput, WM_SETFONT, (WPARAM)in_font, TRUE);
        HDC hdc_m = GetDC(d->hInput);
        if (hdc_m) {
            HGDIOBJ old_m = SelectObject(hdc_m, (HGDIOBJ)in_font);
            TEXTMETRIC tm_m;
            GetTextMetrics(hdc_m, &tm_m);
            d->display_line_h = tm_m.tmHeight + tm_m.tmExternalLeading;
            d->input_line_h = d->display_line_h;
            SelectObject(hdc_m, old_m);
            ReleaseDC(d->hInput, hdc_m);
        }
    }

    /* Nothing refers to the old handles any more. */
    if (old_small && old_small != d->hSmallFont) DeleteObject(old_small);
    if (old_chat && old_chat != d->hChatFont) DeleteObject(old_chat);
    if (old_bold && old_bold != d->hBoldFont) DeleteObject(old_bold);
    if (old_mono && old_mono != d->hMonoFont) DeleteObject(old_mono);

    ai_chat_relayout(d);
    if (d->hwnd) InvalidateRect(d->hwnd, NULL, TRUE);
}

#endif /* _WIN32 */
