/* The AI panel's side of voice input: the mic button (owner-drawn with
 * ns_draw primitives), the pulse, the cue painted in an empty input, the
 * status text and the delivery of a transcript into the box. voice_win.c
 * (the controller) calls the ai_chat_voice_* functions of ai_chat.h. */
#ifdef _WIN32
#include <winsock2.h>   /* Must come before windows.h */
#endif

#include "ai_chat_internal.h"
#include "ai_input_text.h"

#ifdef _WIN32
#include "voice_config.h"
#include "voice_win.h"
#include "chat_turn.h"
#include "secure_zero.h"
#include "main_chord_win.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { ANIM_VOICE_PULSE = 0 };
#define VOICE_PULSE_MS 1000
#define MIC_SUBCLASS_ID 44

unsigned ai_chat_next_gen(void)
{
    static unsigned g;
    if (++g == 0) g = 1;
    return g;
}

static AiChatData *panel_data(HWND panel)
{
    if (!panel || !IsWindow(panel)) return NULL;
    return (AiChatData *)(LONG_PTR)GetWindowLongPtr(panel, GWLP_USERDATA);
}

static int busy_of(const AiChatData *d)
{
    if (ACTIVE_BUSY(d) || d->dispatch_active) return 1;
    if (d->active_state) {
        const CmdBatchSet *bs = &d->active_state->batches;
        for (int i = 0; i < bs->count; i++)
            if (!cmd_batch_finished(bs->b[i])) return 1;
    }
    return 0;
}

int ai_chat_voice_busy(HWND panel)
{
    const AiChatData *d = panel_data(panel);
    return d ? busy_of(d) : 1;
}

void ai_chat_voice_binding(HWND panel, VoiceBinding *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    const AiChatData *d = panel_data(panel);
    if (!d) return;
    out->session = d->active_state;
    out->session_gen = d->session_gen;
    out->conv_gen = d->conv_gen;
}

static wchar_t *utf8_to_wide(const char *u)
{
    int n = MultiByteToWideChar(CP_UTF8, 0, u, -1, NULL, 0);
    if (n <= 0) return NULL;
    wchar_t *w = (wchar_t *)malloc((size_t)n * sizeof(wchar_t));
    if (w && MultiByteToWideChar(CP_UTF8, 0, u, -1, w, n) <= 0) { free(w); return NULL; }
    return w;
}

static void mic_tip_text(char *out, size_t cap)
{
    const Settings *s = ui_current_settings();
    snprintf(out, cap, "Talk to the assistant (%s)",
             voice_ptt_key_label(s ? s->voice_ptt_key : VOICE_PTT_RIGHT_SHIFT));
}

void ai_chat_voice_attach(HWND panel, int on)
{
    AiChatData *d = panel_data(panel);
    if (!d) return;
    char tip[96];
    mic_tip_text(tip, sizeof(tip));
    if (on) {
        if (!d->hMicBtn) {
            d->hMicBtn = CreateWindow("BUTTON", "",
                WS_VISIBLE | WS_CHILD | BS_OWNERDRAW,
                0, 0, 1, 1, panel, (HMENU)IDC_CHAT_MIC, NULL, NULL);
            if (!d->hMicBtn) return;
            ns_hover_init(&d->mic_hover);
            d->mic_hover_tracking = 0;
            SetWindowSubclass(d->hMicBtn, ai_chat_mic_subclass, MIC_SUBCLASS_ID, 0);
            ai_chat_add_tooltip(d->hTooltip, d->hMicBtn, tip);
            ai_chat_relayout(d);
        } else if (d->hTooltip) {
            TOOLINFO ti;
            memset(&ti, 0, sizeof(ti));
            ti.cbSize = sizeof(ti);
            ti.hwnd = panel;
            ti.uId = (UINT_PTR)d->hMicBtn;
            ti.lpszText = tip;
            SendMessage(d->hTooltip, TTM_UPDATETIPTEXT, 0, (LPARAM)&ti);
        }
        ai_chat_update_panel_state(d);   /* the empty state's voice hint */
        return;
    }
    if (!d->hMicBtn) return;
    if (d->hTooltip) {
        TOOLINFO ti;
        memset(&ti, 0, sizeof(ti));
        ti.cbSize = sizeof(ti);
        ti.hwnd = panel;
        ti.uId = (UINT_PTR)d->hMicBtn;
        SendMessage(d->hTooltip, TTM_DELTOOL, 0, (LPARAM)&ti);
    }
    DestroyWindow(d->hMicBtn);
    d->hMicBtn = NULL;
    d->voice_ui = AIV_IDLE;
    d->voice_level = 0.0;
    d->voice_cue[0] = '\0';
    ai_chat_header_invalidate(d);   /* the cue was shown in the header */
    ns_anim_list_remove(&d->anim, ANIM_VOICE_PULSE);   /* drop the pulse */
    if (d->hInput) InvalidateRect(d->hInput, NULL, TRUE);
    ai_chat_relayout(d);
    ai_chat_update_panel_state(d);   /* drops the voice hint */
}

void ai_chat_voice_set_ui(HWND panel, AiVoiceUi st, const char *cue_utf8)
{
    AiChatData *d = panel_data(panel);
    if (!d) return;
    const AiVoiceUi was = d->voice_ui;
    d->voice_ui = st;
    if (st != AIV_RECORDING) d->voice_level = 0.0;
    snprintf(d->voice_cue, sizeof(d->voice_cue), "%s",
             (st != AIV_IDLE && cue_utf8) ? cue_utf8 : "");
    if (st == AIV_RECORDING && was != AIV_RECORDING && !ns_reduced_motion()) {   /* a header change keeps the cycle */
        ns_anim_list_add(&d->anim, ANIM_VOICE_PULSE, (unsigned long)GetTickCount(),
                         VOICE_PULSE_MS);
        SetTimer(panel, TIMER_MOTION, MOTION_TICK_MS, NULL);
    }
    if (d->hMicBtn) {
        EnableWindow(d->hMicBtn, st != AIV_TRANSCRIBING);
        InvalidateRect(d->hMicBtn, NULL, FALSE);
    }
    if (d->hInput) InvalidateRect(d->hInput, NULL, TRUE);
    ai_chat_header_invalidate(d);   /* the cue shows in the header too */
}

void ai_chat_voice_set_level(HWND panel, double frac)
{
    AiChatData *d = panel_data(panel);
    if (!d) return;
    if (d->voice_ui != AIV_RECORDING || !(frac >= 0.0)) frac = 0.0;   /* 0 = not following a level */
    else if (frac < 0.001) frac = 0.001;
    if (frac > 1.0) frac = 1.0;
    const double was = d->voice_level;
    d->voice_level = frac;
    /* The pulse timer repaints at its own rate; only a visible change repaints here. */
    if (d->hMicBtn && (frac - was > 0.04 || was - frac > 0.04))
        InvalidateRect(d->hMicBtn, NULL, FALSE);
}

void ai_chat_voice_status(HWND panel, const char *text, int is_error)
{
    AiChatData *d = panel_data(panel);
    if (!d || !text) return;
    if (is_error) {
        chat_msg_append(&d->msg_list, CHAT_ITEM_STATUS, text);
        if (d->hChatList) {
            chat_listview_invalidate(d->hChatList);
            chat_listview_scroll_to_bottom(d->hChatList);
        }
        return;
    }
    snprintf(d->context_label, sizeof(d->context_label), "%s", text);
    snprintf(d->voice_status, sizeof(d->voice_status), "%s", d->context_label);
    ai_chat_header_invalidate(d);
    SetTimer(panel, TIMER_VOICE_STATUS, VOICE_STATUS_MS, NULL);
}

static size_t box_end_pos(HWND edit);

int ai_chat_voice_deliver(HWND panel, const char *transcript, int auto_send, int force_send)
{
    int sent = 0;
    AiChatData *d = panel_data(panel);
    if (!d || !d->hInput || !transcript) return 0;
    char *cur = ai_chat_input_text_utf8(d->hInput);
    if (!cur) return 0;
    const size_t cur_len = strlen(cur);
    const size_t cap = cur_len + strlen(transcript) + 4;
    char *out = (char *)malloc(cap);
    if (!out) { secure_zero(cur, cur_len); free(cur); return 0; }

    VoiceDelivery dv = voice_deliver(cur, transcript, auto_send, out, cap);
    /* VD_SEND is the auto-send rule; force_send is the controller's "send now"
     * (the finish rule said so): words in the box, then the box goes. */
    const int send = (dv == VD_SEND) || (force_send && dv != VD_NOTHING);
    const char *busy_note = NULL;
    if (send && busy_of(d)) busy_note = "Assistant is busy: your words are in the box";
    if (dv == VD_NOTHING) {
        ai_chat_voice_status(panel, "Didn't catch that", 0);
    } else if (dv == VD_APPEND) {
        const size_t end = box_end_pos(d->hInput);   /* the control's own units */
        SendMessageW(d->hInput, EM_SETSEL, (WPARAM)end, (LPARAM)end);
        (void)ai_input_replace_sel_utf8(d->hInput, out + cur_len);
    } else {   /* VD_SEND or VD_FILL: the box was empty */
        (void)ai_input_set_utf8(d->hInput, out);
        (void)box_end_pos(d->hInput);   /* caret to the end */
    }
    if (dv != VD_NOTHING) {
        if (send && !busy_note) {
            /* Exactly the suggestion chips' path. */
            ai_chat_send_user_message(d);
            sent = 1;
        } else if (busy_note) {
            ai_chat_voice_status(panel, busy_note, 0);
        }
        SetFocus(d->hInput);
    }
    secure_zero(cur, cur_len);
    free(cur);
    secure_zero(out, cap);
    free(out);
    return sent;
}

/* The end of the text in the control's own units: the caret goes to the end and
 * EM_GETSEL reports it (never GetWindowTextLength, whose count can differ). */
static size_t box_end_pos(HWND edit)
{
    DWORD s = 0, e = 0;
    SendMessageW(edit, EM_SETSEL, (WPARAM)0x7FFFFFFF, (LPARAM)0x7FFFFFFF);
    SendMessageW(edit, EM_GETSEL, (WPARAM)&s, (LPARAM)&e);
    return (size_t)e;
}

size_t ai_chat_voice_live_begin(HWND panel, int *need_sep)
{
    if (need_sep) *need_sep = 0;
    AiChatData *d = panel_data(panel);
    if (!d || !d->hInput) return 0;
    int len = GetWindowTextLengthW(d->hInput);
    if (len <= 0) return 0;
    if (need_sep) {
        wchar_t *w = (wchar_t *)malloc(((size_t)len + 1) * sizeof(wchar_t));
        if (w) {
            int got = GetWindowTextW(d->hInput, w, len + 1);
            if (got > 0) {
                const wchar_t last = w[got - 1];
                *need_sep = !(last == L' ' || last == L'\t' || last == L'\r' || last == L'\n');
            }
            secure_zero(w, ((size_t)len + 1) * sizeof(wchar_t));
            free(w);
        }
    }
    /* Measure by moving the caret to the end, then put the selection back: starting a
     * recording must not visibly change the box (the first update moves the caret to the
     * end, as the spec says). */
    DWORD sel_s = 0, sel_e = 0;
    SendMessageW(d->hInput, EM_GETSEL, (WPARAM)&sel_s, (LPARAM)&sel_e);
    const size_t end = box_end_pos(d->hInput);
    SendMessageW(d->hInput, EM_SETSEL, (WPARAM)sel_s, (LPARAM)sel_e);
    return end;
}

size_t ai_chat_voice_box_chars(HWND panel)
{
    AiChatData *d = panel_data(panel);
    if (!d || !d->hInput) return 0;
    int len = GetWindowTextLengthW(d->hInput);
    return len > 0 ? (size_t)len : 0;
}

int ai_chat_voice_box_has_text(HWND panel)
{
    int has = 0;
    AiChatData *d = panel_data(panel);
    if (!d || !d->hInput) return 0;
    char *cur = ai_chat_input_text_utf8(d->hInput);
    if (!cur) return 0;
    const size_t n = strlen(cur);
    for (size_t i = 0; i < n; i++) {
        const char c = cur[i];
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n') { has = 1; break; }
    }
    secure_zero(cur, n);
    free(cur);
    return has;
}

size_t ai_chat_voice_live_replace(HWND panel, size_t from, const char *text_utf8)
{
    AiChatData *d = panel_data(panel);
    if (!d || !d->hInput || !text_utf8) return 0;
    /* Out of memory leaves the box and its selection untouched. */
    if (ai_input_replace_from_utf8(d->hInput, from, text_utf8) != 0)
        return box_end_pos(d->hInput);
    /* The caret is at the end after the replace; keep the newest words in view. */
    SendMessageW(d->hInput, EM_SCROLLCARET, 0, 0);
    return box_end_pos(d->hInput);
}

void ai_chat_voice_lock_typing(HWND panel, int on)
{
    AiChatData *d = panel_data(panel);
    if (d) d->voice_typing_locked = on ? 1 : 0;
}

int ai_chat_voice_send_box(HWND panel)
{
    AiChatData *d = panel_data(panel);
    if (!d) return 0;
    if (busy_of(d)) {
        ai_chat_voice_status(panel, "Assistant is busy: your words are in the box", 0);
        return 0;
    }
    ai_chat_send_user_message(d);
    if (d->hInput && IsWindowVisible(panel)) SetFocus(d->hInput);
    return 1;
}

void ai_chat_voice_timer(AiChatData *d, UINT_PTR id)
{
    if (!d) return;
    if (id == TIMER_VOICE_STATUS) {
        KillTimer(d->hwnd, TIMER_VOICE_STATUS);
        /* Only our own text: a busy indicator that replaced it stays. */
        if (d->voice_status[0] && strcmp(d->context_label, d->voice_status) == 0)
            ai_chat_update_context_bar(d);
        d->voice_status[0] = '\0';
        return;
    }
    if (id != TIMER_MOTION) return;
    int active = ns_anim_list_step(&d->anim, (unsigned long)GetTickCount(),
                                   ns_reduced_motion());
    NsAnimStep vs;
    if (d->voice_ui == AIV_RECORDING && !ns_reduced_motion() &&
        !ns_anim_list_get(&d->anim, ANIM_VOICE_PULSE,
                          (unsigned long)GetTickCount(), 0, &vs)) {
        ns_anim_list_add(&d->anim, ANIM_VOICE_PULSE, (unsigned long)GetTickCount(),
                         VOICE_PULSE_MS);   /* the 1 s cycle restarts */
        active = 1;
    }
    if (d->hMicBtn) InvalidateRect(d->hMicBtn, NULL, FALSE);
    ai_chat_policy_pulse_tick(d);
    if (!active) KillTimer(d->hwnd, TIMER_MOTION);
}

void ai_chat_voice_on_destroy(AiChatData *d)
{
    if (!d) return;
    KillTimer(d->hwnd, TIMER_MOTION);
    KillTimer(d->hwnd, TIMER_VOICE_STATUS);
    /* A recording the panel was bound to ends with it (live: the final text may
     * still land, nothing is sent). */
    d->voice_typing_locked = 0;
    if (d->voice_ui != AIV_IDLE) voice_on_deactivate();
    voice_on_panel_closed();   /* a conversation ends with its panel */
}

/* ---- Conversation mode: what the chat tells the controller ---- */

static HWND main_window_of(const AiChatData *d)
{
    return (d && d->hwnd) ? panel_main_window(d->hwnd) : NULL;
}

/* No card waits for the user: an unsettled command batch whose queue still needs a
 * decision (a held-only batch counts: busy_of() sees pending entries only). */
static int card_waiting(const AiChatData *d)
{
    if (!d->active_state) return 0;
    const CmdBatchSet *bs = &d->active_state->batches;
    for (int i = 0; i < bs->count; i++) {
        const CmdBatch *b = bs->b[i];
        if (!cmd_batch_is_tool(b) && !b->settled && chat_approval_needs_user(&b->q))
            return 1;
    }
    return 0;
}

static int idle_of(const AiChatData *d)
{
    return d && d->active_state && !busy_of(d) && !card_waiting(d);
}

/* Post "the chat is idle" to the main window; the controller re-checks with
 * ai_chat_voice_idle() and ignores it when no conversation runs. Never a direct call. */
static void voice_turn_check(AiChatData *d)
{
    if (!idle_of(d)) return;
    HWND main = main_window_of(d);
    if (main) PostMessage(main, WM_VOICE_TURN_IDLE, 0, 0);
}

void ai_chat_voice_turn_check(AiChatData *d)
{
    voice_turn_check(d);
}

void ai_chat_voice_card_posted(AiChatData *d, const char *tool_name)
{
    HWND main = main_window_of(d);
    if (main)
        PostMessage(main, WM_VOICE_CARD, (WPARAM)voice_card_kind(tool_name), 0);
}

void ai_chat_voice_busy_changed(AiChatData *d)
{
    if (d && d->hMicBtn) InvalidateRect(d->hMicBtn, NULL, FALSE);
    if (d && d->hChatList) chat_listview_set_tail_busy(d->hChatList, busy_of(d));   /* the last turn is open while busy */
    voice_turn_check(d);
}

char *ai_chat_voice_turn_text(HWND panel, int item_id)
{
    const AiChatData *d = panel_data(panel);
    if (!d) return NULL;
    return chat_turn_text(&d->msg_list, item_id, busy_of(d));
}

void ai_chat_voice_read_view(HWND panel, int on, int reading_id, int disabled)
{
    const AiChatData *d = panel_data(panel);
    if (d && d->hChatList) chat_listview_set_read_aloud(d->hChatList, on, reading_id, disabled);
}

VoiceSendStatus ai_chat_voice_send_turn(HWND panel, int voice_turn)
{
    AiChatData *d = panel_data(panel);
    if (!d) return VSS_NO_SESSION;
    return ai_chat_send_user_message_ex(d, voice_turn);
}

unsigned ai_chat_voice_msg_count(HWND panel)
{
    const AiChatData *d = panel_data(panel);
    return d && d->conv.msg_count > 0 ? (unsigned)d->conv.msg_count : 0;
}

int ai_chat_voice_reply(HWND panel, unsigned since, char **text, int *is_error)
{
    if (text) *text = NULL;
    if (is_error) *is_error = 0;
    const AiChatData *d = panel_data(panel);
    if (!d || !text) return 0;
    if (is_error && d->active_state) *is_error = d->active_state->last_turn_error ? 1 : 0;
    for (int i = d->conv.msg_count - 1; i >= 0 && (unsigned)i >= since; i--) {
        if (d->conv.messages[i].role != AI_ROLE_ASSISTANT) continue;
        const char *full = ai_msg_content(&d->conv.messages[i]);
        if (!full) return 0;
        const size_t cap = strlen(full) + 1;
        char *out = (char *)malloc(cap);
        if (!out) return 0;
        out[0] = '\0';
        /* As the chat shows it: only the text before the first live [EXEC]. */
        if (ai_response_split(full, out, cap, NULL, 0) <= 0)
            memcpy(out, full, cap);
        int prose = 0;
        for (const char *p = out; *p; p++)
            if ((unsigned char)*p > ' ') { prose = 1; break; }
        if (!prose) {
            secure_zero(out, cap);
            free(out);
            return 0;
        }
        *text = out;
        return 1;
    }
    return 0;
}

int ai_chat_voice_idle(HWND panel)
{
    return idle_of(panel_data(panel));
}

void ai_chat_voice_cancel_work(HWND panel)
{
    AiChatData *d = panel_data(panel);
    if (!d) return;
    if (d->dispatch_active || ACTIVE_BUSY(d)) ai_chat_stop_work(d);
}

void ai_chat_voice_send_caption(HWND panel, int stop)
{
    AiChatData *d = panel_data(panel);
    if (!d || !d->hSendBtn) return;
    if (!stop && busy_of(d)) return;   /* a working chat keeps its Stop */
    if (stop) SetWindowTextW(d->hSendBtn, L"\x25A0");   /* the same square the launch sets */
    else SetWindowText(d->hSendBtn, ">");
    InvalidateRect(d->hSendBtn, NULL, TRUE);
}

/* ---- The painted pieces ---- */

void ai_chat_voice_paint_cue(AiChatData *d, HWND edit)
{
    if (!d || !d->voice_cue[0] || GetWindowTextLengthW(edit) > 0) return;
    wchar_t *w = utf8_to_wide(d->voice_cue);
    if (!w) return;
    HDC hdc = GetDC(edit);
    if (hdc) {
        RECT rc = {0, 0, 0, 0};
        SendMessage(edit, EM_GETRECT, 0, (LPARAM)&rc);
        HFONT f = (HFONT)SendMessage(edit, WM_GETFONT, 0, 0);
        HGDIOBJ old = f ? SelectObject(hdc, f) : NULL;
        int old_bk = SetBkMode(hdc, TRANSPARENT);
        COLORREF old_fg = SetTextColor(hdc, theme_cr(ns_tokens()->text_dim));
        /* Wrapped when the box is tall enough for all of it, else one line
         * that ends in an ellipsis: never cut mid-letter. */
        RECT need = rc;
        DrawTextW(hdc, w, -1, &need, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
        const UINT fit = (need.bottom <= rc.bottom && need.right <= rc.right)
                       ? DT_WORDBREAK : DT_SINGLELINE | DT_END_ELLIPSIS;
        DrawTextW(hdc, w, -1, &rc, DT_LEFT | DT_TOP | DT_NOPREFIX | fit);
        SetTextColor(hdc, old_fg);
        SetBkMode(hdc, old_bk);
        if (old) SelectObject(hdc, old);
        ReleaseDC(edit, hdc);
    }
    free(w);
}

/* A microphone outline: a capsule, the arc under it, a stem and a foot, built
 * from the ns_draw primitives at the button's centre. */
static void draw_mic_glyph(HDC hdc, const RECT *rc, COLORREF col, int dpi)
{
    const float cx = (float)(rc->left + rc->right) / 2.0f;
    const float cy = (float)(rc->top + rc->bottom) / 2.0f;
    const float u = (float)ns_scale(1, dpi);
    const int stroke = STROKE_RULE;

    RECT cap = { (int)(cx - 4.0f * u), (int)(cy - 9.0f * u),
                 (int)(cx + 4.0f * u), (int)(cy + 3.0f * u) };
    ns_draw_round_stroke(hdc, &cap, (int)(4.0f * u), col, stroke);

    /* The U under the capsule: the lower half of a circle. */
    float arc[2 * 13];
    const float r = 7.5f * u;
    const float acy = cy - 1.0f * u;
    for (int i = 0; i < 13; i++) {
        float a = 3.14159265f * (float)i / 12.0f;
        arc[2 * i]     = cx + r * cosf(a);
        arc[2 * i + 1] = acy + r * sinf(a);
    }
    ns_draw_polyline(hdc, arc, 13, col, stroke);

    float stem[4] = { cx, acy + r, cx, cy + 10.0f * u };
    ns_draw_polyline(hdc, stem, 2, col, stroke);
    float foot[4] = { cx - 4.0f * u, cy + 10.0f * u, cx + 4.0f * u, cy + 10.0f * u };
    ns_draw_polyline(hdc, foot, 2, col, stroke);
}

static void draw_dots(HDC hdc, const RECT *rc, COLORREF col, int dpi)
{
    const int d = ns_scale(SP_XS, dpi);
    const int gap = ns_scale(SP_XS, dpi);
    const int total = 3 * d + 2 * gap;
    int x = (rc->left + rc->right - total) / 2;
    const int y = (rc->top + rc->bottom - d) / 2;
    for (int i = 0; i < 3; i++) {
        RECT dot = { x, y, x + d, y + d };
        ns_draw_round_fill(hdc, &dot, d / 2, col, 255);
        x += d + gap;
    }
}

/* The microphone as a tactile icon key (spec section 1): a raised key on the
 * input row's background, its glyph drawn on the face.  While recording the
 * key is a danger key whose face pulses with the voice; pressed is
 * ODS_SELECTED, hover is the ns_hover mic_hover.  The window is
 * ns_key_depth taller than the input (see ai_chat_relayout), so the face
 * keeps the input's height. */
void ai_chat_voice_draw_mic(AiChatData *d, LPDRAWITEMSTRUCT dis)
{
    if (!d || !dis) return;
    const ThemeTokens *tok = ns_tokens();
    HDC hdc = dis->hDC;
    RECT rc = dis->rcItem;
    const int pressed = (dis->itemState & ODS_SELECTED) != 0;
    const int busy = busy_of(d);
    const int hot = ns_hover_state_for(&d->mic_hover, 0) == 1;

    HBRUSH bg = CreateSolidBrush(theme_cr(tok->bg_primary.base));
    FillRect(hdc, &rc, bg);   /* the key is seeded from what is behind it */
    DeleteObject(bg);

    ThemeSurface surf = tok->raised;
    COLORREF glyph;
    if (d->voice_ui == AIV_RECORDING) {
        float alpha = 1.0f;
        if (!ns_reduced_motion()) {
            NsAnimStep st = { 1.0, 0 };
            float t = 1.0f;
            if (ns_anim_list_get(&d->anim, ANIM_VOICE_PULSE, (unsigned long)GetTickCount(), 0, &st))
                t = (float)st.t;
            /* The swing is fixed for dictation; in a conversation it follows the voice. */
            const float swing = d->voice_level > 0.0 ? 0.20f + 0.35f * (float)d->voice_level : 0.55f;
            alpha = (1.0f - swing) + swing * (t < 0.5f ? t * 2.0f : (1.0f - t) * 2.0f);
            if (alpha < 0.0f) alpha = 0.0f;
            if (alpha > 1.0f) alpha = 1.0f;
        }
        COLORREF pulse = rgb_alpha(theme_cr(tok->danger.base),
                                   theme_cr(tok->bg_secondary.base), alpha);
        unsigned int face = ((unsigned int)GetRValue(pulse) << 16) |
                            ((unsigned int)GetGValue(pulse) << 8) |
                             (unsigned int)GetBValue(pulse);
        ns_key_surface_with_label(face, tok->danger.label, tok, &surf);
        glyph = theme_cr(tok->danger.label);
    } else {
        glyph = theme_cr(busy ? tok->text_disabled : tok->raised.label);
    }

    /* A disabled key is flat (spec section 1); the transcribing dots still
     * draw on it. */
    const int disabled = (dis->itemState & ODS_DISABLED) != 0;
    const NsKeyState ks = disabled ? NS_KEY_DISABLED
                        : pressed ? NS_KEY_PRESSED : hot ? NS_KEY_HOVER : NS_KEY_REST;
    ns_draw_key(hdc, &rc, tok, &surf, NS_KEY_KIND_TEXT, tok->bg_primary.base, ks,
                ((dis->itemState & ODS_FOCUS) &&
                 !(dis->itemState & ODS_NOFOCUSRECT)) ? 1 : 0,
                NULL, NULL, d->dpi);
    if (disabled) glyph = theme_cr(tok->text_disabled);

    /* The glyph on the face, which sits one lip lower while pressed. */
    NsRect local = { 0, 0, rc.right - rc.left, rc.bottom - rc.top };
    NsKeyGeom geo;
    ns_key_geom(local, d->dpi, ks, &geo);
    RECT face_rc = { rc.left + geo.face.x, rc.top + geo.face.y,
                     rc.left + geo.face.x + geo.face.w,
                     rc.top + geo.face.y + geo.face.h };
    if (d->voice_ui == AIV_TRANSCRIBING)
        draw_dots(hdc, &face_rc, theme_cr(tok->text_dim), d->dpi);
    else
        draw_mic_glyph(hdc, &face_rc, glyph, d->dpi);
}

/* Hover and the click's focus: ns_hover tracks the one hit id (0) so only
 * this button repaints when it changes. */
LRESULT CALLBACK ai_chat_mic_subclass(HWND hwnd, UINT msg, WPARAM wParam,
                                      LPARAM lParam, UINT_PTR uIdSubclass,
                                      DWORD_PTR dwRefData)
{
    (void)dwRefData;
    HWND panel = GetParent(hwnd);
    AiChatData *d = panel ? (AiChatData *)(LONG_PTR)GetWindowLongPtr(panel, GWLP_USERDATA)
                          : NULL;
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;
    case WM_KEYDOWN:
        /* The main-window chords (and Ctrl+0) go to the panel, as from the
         * input box, the list and the other buttons. */
        if (main_chord_now(wParam) != MCHORD_NONE) {
            if (panel) SendMessage(panel, msg, wParam, lParam);
            return 0;
        }
        break;
    case WM_MOUSEMOVE:
        if (d) {
            if (!d->mic_hover_tracking) {
                TRACKMOUSEEVENT te = { sizeof(te), TME_LEAVE, hwnd, 0 };
                if (TrackMouseEvent(&te)) d->mic_hover_tracking = 1;
            }
            if (ns_hover_move(&d->mic_hover, 0).changed) InvalidateRect(hwnd, NULL, FALSE);
        }
        break;
    case WM_MOUSELEAVE:
        if (d) {
            d->mic_hover_tracking = 0;
            if (ns_hover_leave(&d->mic_hover).changed) InvalidateRect(hwnd, NULL, FALSE);
        }
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, ai_chat_mic_subclass, uIdSubclass);
        break;
    default:
        break;
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

#endif /* _WIN32 */
