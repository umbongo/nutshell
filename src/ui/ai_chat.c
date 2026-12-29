#ifdef _WIN32
#include <winsock2.h>   /* Must come before windows.h */
#endif

#include "ai_chat_internal.h"
#include "ai_input_text.h"
#include "ai_conv_guard.h"
#include "ai_header_layout.h"
#include "main_chord_win.h"
#include "dll_record.h"
#include "notice_dlg.h"
#include "voice_win.h"
#include "chat_turn.h"
#include "voice_config.h"
#include "voice_ptt.h"

#ifdef _WIN32
#include <stdio.h>

static const char *AI_CHAT_CLASS = "Nutshell_AIChat";

/* Forward declarations */
static void do_session_switch(AiChatData *d,
                              AiSessionState *new_state,
                              Terminal *term, SessionIo *io,
                              const char *session_notes,
                              const char *system_notes,
                              const char *session_name);

#include "markdown.h"

/* ---- One reply's command batch (spec decisions 5 and 6) ---- */

/* The [EXEC] markers a reply carries, as ai_extract_commands_full() returns
 * them. In a run_command chat (the stream's exec_inert) every one is marked
 * quoted: shown, never run. landed[i] is set when marker i became an entry of
 * the batch; the others are shown as "quoted, not run" rows. */
typedef struct {
    char cmds[16][1024];
    char notes[16][CMD_NOTE_MAX];
    int  quoted[16];
    int  landed[16];
    int  n;
} ReplyMarkers;

/* One CHAT_ITEM_COMMAND row for entry `qi` of `batch`, as WM_AI_RESPONSE
 * builds it live. */
static void reply_batch_append_row(AiChatData *d, const CmdBatch *batch, int qi)
{
    const ApprovalEntry *e = &batch->q.entries[qi];
    ChatMsgItem *item = chat_msg_append(&d->msg_list, CHAT_ITEM_COMMAND, "");
    if (!item) return;
    chat_msg_set_command(item, e->command, e->safety,
                         e->status == APPROVE_BLOCKED);
    chat_msg_set_quoted(item, e->quoted);
    char callout[CMD_CALLOUT_MAX];
    cmd_callout_text(e->safety_mask, e->reason, callout, sizeof(callout));
    chat_msg_set_callout(item, callout);
    chat_msg_set_why(item, e->reason);
    chat_msg_set_batch(item, batch->id);
    chat_msg_set_note(item, e->note);
}

/* Build the one batch of a reply, for the displayed session and a background
 * one alike: the displayed policy is ai_rounds_batch_policy() (with the pause
 * row when the unattended rounds ran out), a background batch is built
 * attended so nothing runs before the user has looked. `runcmd` (NULL for an
 * [EXEC] reply) holds the reply's run_command calls: every SLOT call is queued
 * first, in call order (a refusal leaves its entry -1), then `mk`'s markers
 * (NULL for none) in the entries left. The batch keys to the reply at
 * `reply_msg` (-1: none) with the hash of that stored turn, its calls' ids
 * included. On success `runcmd` belongs to the batch (cmd_batch_release frees
 * it). NULL: the batch was not built and `runcmd` is the caller's still;
 * *no_entry (may be NULL) is set when it was built and removed again because
 * no SLOT call could be queued, left 0 when cmd_batch_add ran out of memory. */
static CmdBatch *reply_batch_build(AiChatData *d, AiSessionState *owner,
                                   int displayed, int reply_msg,
                                   RunCmdReply *runcmd, ReplyMarkers *mk,
                                   int *no_entry)
{
    if (no_entry) *no_entry = 0;
    const AiConversation *conv = ai_chat_owner_conv(d, owner);
    int evicted_id = 0, paused = 0, moved = 0;
    ApprovalQueue defaults;
    chat_approval_init(&defaults);
    if (displayed) {
        /* After AI_AUTO_ROUNDS_MAX unattended rounds this one batch is built
         * attended, so its rows arrive PENDING on an ordinary card. The
         * session's policy and the Auto-approve button are untouched
         * (guard-rails spec section 1). */
        defaults.policy = ai_rounds_batch_policy(owner, d->approval_q.policy);
        paused = ai_rounds_paused(owner, d->approval_q.policy);
        /* Asked for in one connection and answered in the next, or following a
         * batch of an earlier one: the commands were meant for a host, a
         * directory or a user that may be another now, so Auto-approve does not
         * speak for them. (With no connection at all
         * they are approved for none and end as not run.) */
        defaults.conn = active_conn(d);
        moved = defaults.conn != 0 && owner->asked_conn != defaults.conn;
        if (moved) defaults.policy = cmd_policy_attended(defaults.policy);
    } else {
        /* Built while the tab is hidden: Auto-approve forced off, so every
         * row is PENDING or BLOCKED and nothing runs before the user has
         * looked (spec 2026-10-18 section 6). */
        defaults.policy = cmd_policy_attended(owner->policy);
    }
    /* A full set evicts its oldest batch: record it first. A run_command batch
     * is never evicted by the add below: its caller checked cmd_batch_full()
     * first, and a run_command batch is never the oldest to go, since every
     * path that starts a new stream removes it first (spec decision 8). */
    ai_chat_batch_record_oldest_if_full(d, owner);
    CmdBatch *batch = cmd_batch_add(&owner->batches, &defaults,
                                    displayed ? &evicted_id : NULL);
    if (!batch) return NULL;
    ai_chat_voice_busy_changed(d);   /* a card is waiting: the mic button dims */

    /* Record how many conversation messages exist right after this reply --
     * compared against the live count when the batch finishes running to
     * decide whether the continue message needs to name it explicitly
     * (ai_build_continue_text's newer_exchanges). */
    batch->conv_mark = conv->msg_count;
    batch->reply_msg = reply_msg;
    if (reply_msg >= 0) {
        const AiMessage *rm = &conv->messages[reply_msg];
        batch->reply_hash = cmd_run_log_reply_hash(
            ai_msg_content(rm), rm->content_len, rm->tool_calls,
            rm->n_tool_calls);
    }

    const CmdPlatform platform = (CmdPlatform)owner->platform;
    int queued_slots = 0;
    if (runcmd) {
        for (int ci = 0; ci < runcmd->n_calls; ci++) {
            RunCmdCall *c = &runcmd->calls[ci];
            if (c->kind != RUNCMD_KIND_SLOT) continue;
            /* -1 (full, blank, control characters, too long): the call keeps
             * entry -1 and is answered "refused by the approval queue". */
            const int idx = chat_approval_add_session(&batch->q, c->command,
                                platform, owner->platform_contradicted);
            c->entry = idx;
            if (idx < 0) continue;
            chat_approval_set_note(&batch->q, idx, c->note);
            queued_slots++;
        }
        if (queued_slots == 0) {
            /* A card with nothing to run never settles: no batch. */
            cmd_batch_remove(&owner->batches, batch->id);
            if (no_entry) *no_entry = 1;
            return NULL;
        }
    }

    /* Classify and queue every extracted marker in order -- including ones
     * above the policy ceiling, which chat_approval_add marks APPROVE_BLOCKED
     * rather than silently dropping. This keeps item order == queue order
     * always, so index-based execution (APPROVE_SEL etc.) can never run the
     * wrong command, and a batch of nothing but held commands still shows up
     * as a card the user can run after raising the ceiling (see
     * chat_approval_needs_user). */
    for (int ci = 0; mk && ci < mk->n; ci++) {
        const int idx = mk->quoted[ci]
            ? chat_approval_add_quoted(&batch->q, mk->cmds[ci], platform,
                                       owner->platform_contradicted)
            : chat_approval_add_session(&batch->q, mk->cmds[ci], platform,
                                        owner->platform_contradicted);
        mk->landed[ci] = idx >= 0;
        /* The note goes on the index the queue returned, never the loop
         * index: a refused command shifts every later one down. */
        if (idx >= 0) chat_approval_set_note(&batch->q, idx, mk->notes[ci]);
    }

    if (displayed) {
        if (evicted_id > 0) {
            chat_msg_batch_settle(&d->msg_list, evicted_id);
            chat_msg_append(&d->msg_list, CHAT_ITEM_STATUS,
                "[earlier command batch skipped]");
        }
        if (paused) {
            char pause_text[160];
            snprintf(pause_text, sizeof(pause_text),
                "[Auto-approve paused after %d automatic rounds "
                "\xE2\x80\x94 Run the card to go on]",
                AI_AUTO_ROUNDS_MAX);
            chat_msg_append(&d->msg_list, CHAT_ITEM_STATUS, pause_text);
        } else if (moved && cmd_policy_auto_on(d->approval_q.policy)) {
            chat_msg_append(&d->msg_list, CHAT_ITEM_STATUS,
                "[Auto-approve skipped: these commands go back to before the "
                "session was reconnected \xE2\x80\x94 Run the card to go on]");
        }
        for (int qi = 0; qi < batch->q.count; qi++)
            reply_batch_append_row(d, batch, qi);
        /* A call that is on no card line (over the cap, refused by the
         * queue) gets its status row; the rebuild draws the same row from
         * the batch, or from its record once it ended (chat_rebuild.c). */
        for (int ci = 0; runcmd && ci < runcmd->n_calls; ci++) {
            char row[RUNCMD_ROW_TEXT_MAX];
            if (runcmd_unqueued_row(&runcmd->calls[ci], row, sizeof(row)) > 0)
                chat_msg_append(&d->msg_list, CHAT_ITEM_STATUS, row);
        }
    }
    if (runcmd) batch->runcmd = runcmd;
    return batch;
}

/* The markers a run_command chat showed as "quoted, not run" rows and that
 * landed in no batch (mk->landed 0), for the displayed owner's list: the rows
 * themselves (runcmd_quoted_row, the one text the rebuild draws too). */
static void reply_quoted_rows(AiChatData *d, const ReplyMarkers *mk)
{
    for (int ci = 0; ci < mk->n; ci++) {
        if (mk->landed[ci]) continue;
        char qrow[RUNCMD_ROW_TEXT_MAX];
        (void)runcmd_quoted_row(mk->cmds[ci], qrow, sizeof(qrow));
        chat_msg_append(&d->msg_list, CHAT_ITEM_STATUS, qrow);
    }
}

/* Record those same markers in the owner's run log, keyed to the reply at
 * `reply_msg` (-1, or a turn that is gone: nothing), so a rebuild or a
 * background owner's later display shows the rows live showed and splits the
 * reply's text at its first marker. Not stored on an allocation failure; the
 * live rows are unaffected. */
static void reply_record_quoted(AiChatData *d, AiSessionState *owner,
                                int reply_msg, const ReplyMarkers *mk)
{
    if (!owner || reply_msg < 0) return;
    const AiConversation *conv = ai_chat_owner_conv(d, owner);
    if (reply_msg >= conv->msg_count ||
        conv->messages[reply_msg].role != AI_ROLE_ASSISTANT)
        return;
    const char *cmds[CMD_RUN_QUOTED_MAX];
    int n = 0;
    for (int ci = 0; ci < mk->n && n < CMD_RUN_QUOTED_MAX; ci++)
        if (!mk->landed[ci]) cmds[n++] = mk->cmds[ci];
    if (n == 0) return;
    const AiMessage *rm = &conv->messages[reply_msg];
    (void)cmd_run_log_record_quoted(&owner->run_log, reply_msg,
        cmd_run_log_reply_hash(ai_msg_content(rm), rm->content_len,
                               rm->tool_calls, rm->n_tool_calls),
        cmds, n);
}

/* A reply that stopped the stream at run_command calls (took_calls): plan the
 * stored turn's calls, then in order (spec decision 5) answer the reply
 * without a batch or build the one batch. Nothing here starts a request. The
 * calls are read from the stored assistant turn, never from the response's
 * own copy (an id the provider left empty is stored as call_<n>). Returns the
 * batch (the displayed caller settles or dispatches it), or NULL when the
 * reply was answered here or there was nothing open to answer. *turn_msg (may
 * be NULL) is the stored turn's index, -1 when nothing was open. */
static CmdBatch *runcmd_reply_take(AiChatData *d, AiSessionState *owner,
                                   int displayed, ReplyMarkers *mk,
                                   int *turn_msg)
{
    AiConversation *conv = ai_chat_owner_conv(d, owner);
    const AiMessage *turn = ai_conv_open_tool_turn(conv);
    if (turn_msg) *turn_msg = turn ? (int)(turn - conv->messages) : -1;
    if (!turn) return NULL;
    /* B13 stops only at a reply that holds a run_command call. If one did not,
     * nobody could answer its calls: take the turn back out, as every other
     * path that cannot answer does. */
    if (!runcmd_reply_has_call(turn->tool_calls, turn->n_tool_calls)) {
        (void)ai_conv_drop_open_tool_turn(conv);
        return NULL;
    }
    const int reply_msg = (int)(turn - conv->messages);
    /* NULL for out of memory (the guard above says there are calls). */
    RunCmdReply *r = runcmd_plan(turn->tool_calls, turn->n_tool_calls);
    if (!r) {
        ai_chat_runcmd_answer_oom(d, owner);
        return NULL;
    }
    /* None of the answers below relaunches (governing principle). A
     * background owner's batch is built and the tick's session-ended branch
     * catches it later. */
    if (displayed && (!d->active_term || !d->active_io)) {
        ai_chat_runcmd_answer_reply(d, owner, r, RUNCMD_CAUSE_SESSION_GONE);
        return NULL;
    }
    if (cmd_batch_full(&owner->batches)) {
        ai_chat_runcmd_answer_reply(d, owner, r, RUNCMD_CAUSE_SET_FULL);
        return NULL;
    }
    if (r->n_slot == 0) {
        ai_chat_runcmd_answer_reply(d, owner, r, RUNCMD_CAUSE_NO_SLOT);
        return NULL;
    }
    int no_entry = 0;
    CmdBatch *batch = reply_batch_build(d, owner, displayed, reply_msg, r, mk,
                                        &no_entry);
    if (!batch) {
        if (no_entry) {
            ai_chat_runcmd_answer_reply(d, owner, r, RUNCMD_CAUSE_NO_SLOT);
        } else {
            runcmd_reply_free(r);
            ai_chat_runcmd_answer_oom(d, owner);
        }
        return NULL;
    }
    return batch;
}

static const char *undock_tip(int docked)
{
    return docked ? "Undock\nOpen AI Assist in a separate window."
                  : "Dock\nDock AI Assist inside the main window.";
}

/* All that the panel itself draws; the rest are child windows. */
static void panel_paint(AiChatData *d, HDC hdc, const RECT *rc)
{
    FillRect(hdc, rc, d->hBrBgPrimary);
    ai_chat_paint_header(d, hdc);
    ai_chat_paint_status_line(d, hdc);
    ai_chat_paint_sash(d, hdc);
}

static LRESULT CALLBACK AiChatWndProc(HWND hwnd, UINT msg,
                                       WPARAM wParam, LPARAM lParam)
{
    AiChatData *d = (AiChatData *)(LONG_PTR)GetWindowLongPtr(hwnd, GWLP_USERDATA);

    switch (msg) {
    case WM_CREATE: {
        LPCREATESTRUCT cs = (LPCREATESTRUCT)lParam;
        AiChatData *nd = (AiChatData *)cs->lpCreateParams;
        SetWindowLongPtr(hwnd, GWLP_USERDATA, (LONG_PTR)nd);
        nd->hwnd = hwnd;

        /* Start GDI+ for clipboard image conversion */
        {
            GdiplusStartupInput gdip_in = {1, NULL, FALSE, FALSE};
            GdiplusStartup(&nd->gdip_token, &gdip_in, NULL);
        }

        /* Get per-monitor DPI for layout scaling */
        nd->dpi = get_window_dpi(hwnd);

        /* All child-control geometry is decided by ai_chat_relayout() (called once
         * at the end of this handler, then again on every WM_SIZE) from
         * ai_panel_layout()'s header/thread/status/composer tiling -- the
         * positions/sizes given to CreateWindow here are placeholders. */
        int btn_h = ns_scale(SZ_CTRL_H, nd->dpi);

        /* New chat / Save / Undock: three square icon buttons in the
         * header, owner-drawn via ai_chat_draw_header_icon_button(). */
        nd->hNewChatBtn = CreateWindow("BUTTON", "",
            WS_VISIBLE | WS_CHILD | BS_OWNERDRAW,
            0, 0, btn_h, btn_h,
            hwnd, (HMENU)IDC_CHAT_NEWCHAT, NULL, NULL);

        nd->thinking_pref = THINK_PREF_AUTO;
        nd->hThinkingBtn = NULL; /* Thinking button removed - now inline in chat */

        nd->hSaveBtn = CreateWindow("BUTTON", "",
            WS_VISIBLE | WS_CHILD | BS_OWNERDRAW,
            0, 0, btn_h, btn_h,
            hwnd, (HMENU)IDC_CHAT_SAVE, NULL, NULL);

        nd->hUndockBtn = CreateWindow("BUTTON", "",
            WS_VISIBLE | WS_CHILD | BS_OWNERDRAW,
            0, 0, btn_h, btn_h,
            hwnd, (HMENU)IDC_CHAT_UNDOCK, NULL, NULL);

        /* Suppress WM_ERASEBKGND on owner-drawn buttons to prevent
         * white flicker during splitter drag / parent resize. */
        SetWindowSubclass(nd->hNewChatBtn,  ai_chat_btn_noerase_subclass, BTN_NOERASE_SUBCLASS_ID, 0);
        SetWindowSubclass(nd->hSaveBtn,     ai_chat_btn_noerase_subclass, BTN_NOERASE_SUBCLASS_ID, 0);
        SetWindowSubclass(nd->hUndockBtn,   ai_chat_btn_noerase_subclass, BTN_NOERASE_SUBCLASS_ID, 0);

        /* Old floating Allow/Deny buttons removed — approval is now
         * handled inline via chat_listview command block buttons.
         * Initialize the approval queue. */
        chat_approval_init(&nd->approval_q);
        chat_activity_init(&nd->activity);
        ns_hover_init(&nd->status_hover);

        /* Chat display: owner-drawn ChatListView replaces RichEdit.
         * In docked mode the initial window may be 1x1, so clamp
         * all dimensions to >=1 — ai_chat_relayout() fixes them on first WM_SIZE. */
        int input_h = ai_chat_input_h(nd); /* placeholder; ai_chat_relayout() sets it */
        int margin = ns_scale(5, nd->dpi);
        int disp_w = 1, disp_h = 1;

        /* Initialize the message list */
        chat_msg_list_init(&nd->msg_list);

        /* Create ChatListView — hDisplay points to same HWND for layout compat */
        nd->hChatList = chat_listview_create(hwnd, 0, 0,
                                              disp_w, disp_h,
                                              &nd->msg_list, nd->theme);
        nd->hDisplay = nd->hChatList;  /* layout code uses hDisplay */
        if (nd->hChatList)
            chat_listview_set_activity(nd->hChatList, &nd->activity);

        /* Custom themed scrollbar for chat display (kept for visual consistency) */
        csb_register(GetModuleHandle(NULL));
        nd->hDisplayScrollbar = csb_create(hwnd,
            0, 0, CSB_WIDTH, disp_h,
            nd->theme, GetModuleHandle(NULL));

        /* Connect custom scrollbar to ChatListView */
        if (nd->hChatList && nd->hDisplayScrollbar)
            chat_listview_set_scrollbar(nd->hChatList, nd->hDisplayScrollbar);

        /* ThinkingBox no longer needed — thinking is inline in ChatListView */
        nd->hThinkingBox = NULL;
        nd->thinking_box_height = 0;
        nd->indicator_line_y = -1;
        nd->last_phase = -1;

        /* Input field: multiline, Enter sends via subclass, Shift+Enter = newline */
        int send_w = ns_scale(SZ_SEND, nd->dpi);
        nd->hInput = CreateWindowW(L"EDIT", L"",
            WS_VISIBLE | WS_CHILD | WS_BORDER | WS_CLIPSIBLINGS |
            ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN,
            margin, 0, 1, input_h,
            hwnd, (HMENU)IDC_CHAT_INPUT, NULL, NULL);
        if (nd->hInput)
            SetWindowSubclass(nd->hInput, ai_chat_input_subclass_proc, 0, 0);

        /* Custom themed scrollbar for input */
        nd->hInputScrollbar = csb_create(hwnd,
            0, 0, CSB_WIDTH, input_h,
            nd->theme, GetModuleHandle(NULL));
        /* It lies over the box's right edge (which clips to its siblings). */
        if (nd->hInputScrollbar)
            SetWindowPos(nd->hInputScrollbar, HWND_TOP, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);

        /* Send button (owner-drawn for theme) */
        nd->hSendBtn = CreateWindow("BUTTON", ">",
            WS_VISIBLE | WS_CHILD | BS_OWNERDRAW,
            0, 0, send_w, input_h,
            hwnd, (HMENU)IDC_CHAT_SEND, NULL, NULL);
        SetWindowSubclass(nd->hSendBtn, ai_chat_btn_noerase_subclass, BTN_NOERASE_SUBCLASS_ID, 0);

        /* Font — buttons/labels use the cached FONT_BODY role (Inter UI
         * font); the chat content font below is independently zoomable
         * (Ctrl+/Ctrl-), so it keeps its own CreateFont calls. */
        nd->ui_font_size = ns_type_font(FONT_BODY)->size_pt;
        int h = -MulDiv(nd->ui_font_size, nd->dpi, 72);
        nd->hFont = ns_font(FONT_BODY, nd->dpi);
        /* Small bold font — Segoe UI renders reliably at small sizes on all
         * Windows versions (hand-tuned hinting), unlike bundled Inter. */
        int sh = -MulDiv(8, nd->dpi, 72);
        nd->hSmallFont = CreateFont(sh, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                                    DEFAULT_CHARSET, OUT_TT_PRECIS,
                                    CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                    DEFAULT_PITCH | FF_SWISS, "Segoe UI");

        if (nd->hFont) {
            /* Chat content uses its own zoomable fonts (separate from
             * the UI font used by buttons/labels). The input textbox
             * shares the chat font so its text scales on Ctrl+/Ctrl-. */
            if (nd->hChatList) {
                nd->hChatFont = CreateFont(h, 0, 0, 0, FW_NORMAL,
                    FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                    OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                    CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS,
                    APP_FONT_UI_FACE);
                nd->hBoldFont = CreateFont(h, 0, 0, 0, FW_BOLD,
                    FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                    OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                    CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS,
                    APP_FONT_UI_FACE);
                nd->hMonoFont = CreateFont(h, 0, 0, 0, FW_NORMAL,
                    FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                    OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                    CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN,
                    nd->ai_font_name[0] ? nd->ai_font_name
                                        : "Consolas");
                chat_listview_set_fonts(nd->hChatList,
                                        nd->hChatFont ? nd->hChatFont : nd->hFont,
                                        nd->hMonoFont, nd->hBoldFont,
                                        nd->hSmallFont);
                chat_listview_set_model(nd->hChatList, nd->conv.model);
            }
            HFONT hInputFont = nd->hChatFont ? nd->hChatFont : nd->hFont;
            SendMessage(nd->hInput, WM_SETFONT, (WPARAM)hInputFont, TRUE);
            /* Measure line height for scrollbar sync */
            HDC hdc_m = GetDC(nd->hInput);
            HGDIOBJ old_m = SelectObject(hdc_m, (HGDIOBJ)hInputFont);
            TEXTMETRIC tm_m;
            GetTextMetrics(hdc_m, &tm_m);
            nd->display_line_h = tm_m.tmHeight + tm_m.tmExternalLeading;
            nd->input_line_h = nd->display_line_h;
            SelectObject(hdc_m, old_m);
            ReleaseDC(nd->hInput, hdc_m);
        }
        /* Apply theme title bar + borders */
        if (nd->theme) {
            themed_apply_title_bar(hwnd, nd->theme);
            themed_apply_borders(hwnd, nd->theme);
        }

        /* Create tooltip control and add tips for all buttons, plus one
         * rect tool per status-line element (four cells, the Auto-approve
         * button, the context meter) -- their text is built on demand in
         * WM_NOTIFY (TTN_GETDISPINFO), so it always reflects current state
         * without us pushing updates. */
        nd->hTooltip = CreateWindowEx(WS_EX_TOPMOST, TOOLTIPS_CLASS, NULL,
            WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
            0, 0, 0, 0, hwnd, NULL, NULL, NULL);
        if (nd->hTooltip) {
            SendMessage(nd->hTooltip, TTM_SETMAXTIPWIDTH, 0,
                        ns_scale(400, nd->dpi));   /* a long status wraps */
            ai_chat_add_tooltip(nd->hTooltip, nd->hNewChatBtn,
                "New chat\nClear the conversation and start fresh.");
            ai_chat_add_tooltip(nd->hTooltip, nd->hSaveBtn,
                "Save chat\nSave the conversation as a text file.");
            if (nd->hUndockBtn)
                ai_chat_add_tooltip(nd->hTooltip, nd->hUndockBtn,
                                    undock_tip(nd->docked));
            ai_chat_add_tooltip(nd->hTooltip, nd->hSendBtn,
                "Send\nSend your message to the AI.\n"
                "Shortcut: press Enter in the input box.");

            /* The status line: one rect tool per element -- four cells,
             * the Auto-approve button and the context meter -- so Windows
             * shows and hides the tip per element on its own (spec
             * 2026-10-18 section 4). Rects are set by ai_chat_status_tools_update()
             * after every ai_chat_relayout; text comes from TTN_GETDISPINFO. */
            for (int t = 0; t < STATUS_TOOL_COUNT; t++) {
                TOOLINFO ti;
                memset(&ti, 0, sizeof(ti));
                ti.cbSize   = sizeof(ti);
                ti.uFlags   = TTF_SUBCLASS;
                ti.hwnd     = hwnd;
                ti.uId      = (UINT_PTR)(STATUS_TOOL_BASE + t);
                ti.lpszText = LPSTR_TEXTCALLBACK;
                SetRectEmpty(&ti.rect);
                SendMessage(nd->hTooltip, TTM_ADDTOOL, 0, (LPARAM)&ti);
            }
        }

        /* Replays any loaded conversation, or leaves msg_list empty for
         * chat_listview to paint the empty/no-key/no-session state
         * (set just below -- active_io isn't known yet at this
         * point, ai_chat_set_session() corrects it right after). */
        ai_chat_rebuild_display(nd);
        ai_chat_update_panel_state(nd);

        ai_chat_update_context_bar(nd);
        ai_chat_relayout(nd);
        SetFocus(nd->hInput);
        return 0;
    }

    case WM_SIZE: {
        if (!d) break;
        ai_chat_relayout(d);
        /* Force repaint of all owner-drawn buttons after layout change.
         * Erase background (TRUE) so newly exposed areas during the
         * slide-out animation get filled with the theme colour. */
        InvalidateRect(hwnd, NULL, TRUE);
        return 0;
    }

    case WM_DPICHANGED:
        if (d) {
            /* The panel's scale changed (the owner moved to another monitor):
             * a floating panel is a top-level window and takes the rectangle
             * Windows suggests; a docked one is sized by the main window. */
            ai_chat_apply_dpi(d, (int)HIWORD(wParam));
            const RECT *sr = (const RECT *)lParam;
            if (sr && !(GetWindowLong(hwnd, GWL_STYLE) & WS_CHILD))
                SetWindowPos(hwnd, NULL, sr->left, sr->top,
                             sr->right - sr->left, sr->bottom - sr->top,
                             SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        break;

    case WM_NCHITTEST: {
        /* When docked, make the left edge transparent to mouse clicks
         * so the parent window can handle splitter dragging. The transparent
         * band must match the parent's right-side splitter pad so every
         * pixel that falls through actually lands inside the parent's
         * hit zone. */
        if (d && d->docked) {
            POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            ScreenToClient(hwnd, &pt);
            if (pt.x < AI_DOCK_SPLITTER_PAD)
                return HTTRANSPARENT;
        }
        break;
    }

    case WM_NOTIFY: {
        /* EN_LINK handling removed — ChatListView handles thinking toggle
         * inline via its own click handling in the list view WndProc. */
        NMHDR *hdr = (NMHDR *)lParam;
        if (d && hdr && hdr->hwndFrom == d->hTooltip &&
            (hdr->code == TTN_GETDISPINFOA || hdr->code == TTN_NEEDTEXTA) &&
            hdr->idFrom >= (UINT_PTR)STATUS_TOOL_BASE &&
            hdr->idFrom < (UINT_PTR)(STATUS_TOOL_BASE + STATUS_TOOL_COUNT)) {
            /* Fetched fresh on every show, so the text always matches the
             * current policy and label set. */
            NMTTDISPINFOA *nm = (NMTTDISPINFOA *)lParam;
            int t = (int)(hdr->idFrom - (UINT_PTR)STATUS_TOOL_BASE);
            AiStatusPaint sp;
            ai_chat_get_status_paint(d, NULL, &sp);
            CmdPolicy pol = d->approval_q.policy;
            int on = cmd_policy_auto_on(pol);
            d->tooltip_buf[0] = '\0';
            if (t < NS_POLICY_STOPS) {
                cmd_policy_cell_tip(t, sp.sl.compact, on,
                                    d->tooltip_buf, sizeof(d->tooltip_buf));
            } else if (t == STATUS_HIT_AUTO) {
                cmd_policy_auto_tip(on, pol.allowed,
                                    d->tooltip_buf, sizeof(d->tooltip_buf));
            } else if (t == STATUS_TOOL_HEADER) {
                /* The header status in full (it may be ellipsised there),
                 * as the ANSI text the tooltip control takes. */
                const char *full = ai_chat_header_text(d, NULL);
                d->tooltip_buf[0] = '\0';
                int wn = full ? MultiByteToWideChar(CP_UTF8, 0, full, -1, NULL, 0) : 0;
                wchar_t *wbuf = wn > 0
                    ? (wchar_t *)malloc((size_t)wn * sizeof(wchar_t)) : NULL;
                if (wbuf && MultiByteToWideChar(CP_UTF8, 0, full, -1, wbuf, wn) > 0)
                    WideCharToMultiByte(CP_ACP, 0, wbuf, -1, d->tooltip_buf,
                                        (int)sizeof(d->tooltip_buf), "?", NULL);
                free(wbuf);
                d->tooltip_buf[sizeof(d->tooltip_buf) - 1] = '\0';
            } else if (t == STATUS_TOOL_METER && sp.has_meter) {
                int actual = d->actual_input_tokens + d->actual_output_tokens;
                int est = (actual > 0) ? 0 : ai_context_estimate_tokens_ex(&d->conv, d->last_snapshot_len);
                ai_format_context_tooltip(d->actual_input_tokens,
                                          d->actual_output_tokens, est,
                                          d->context_limit, d->conv.model,
                                          d->tooltip_buf, sizeof(d->tooltip_buf));
            }
            nm->lpszText = d->tooltip_buf;
            return 0;
        }
        break;
    }

    case WM_MOUSEMOVE: {
        if (d && d->sash_dragging) {
            /* Dragging up grows the box: the new height is the starting
             * height minus how far the cursor has moved down. */
            RECT crc;
            GetClientRect(hwnd, &crc);
            int dy = GET_Y_LPARAM(lParam) - d->sash_drag_start_y;
            int want = ns_scale(d->sash_drag_start_base, d->dpi) - dy;
            int new_h = ai_composer_clamp_h(want, crc.bottom,
                                            d->input_line_h, d->dpi);
            /* No higher than the text needs is no dragged height at all: a
             * click that moves a pixel must not stop the box shrinking. */
            int text_h = ai_composer_h(d->input_lines, 0, crc.bottom,
                                       d->input_line_h, d->dpi);
            int new_base = new_h > text_h ? ai_chat_unscale(new_h, d->dpi) : 0;
            if (new_base != d->input_base_h) {
                d->input_base_h = new_base;
                ai_chat_relayout(d);
                InvalidateRect(hwnd, NULL, TRUE);
                UpdateWindow(hwnd);
            }
            return 0;
        }
        if (d) {
            int mx = GET_X_LPARAM(lParam);
            int my = GET_Y_LPARAM(lParam);
            int hit_id = ai_chat_status_hit(d, mx, my);
            NsHoverChange ch = ns_hover_move(&d->status_hover, hit_id);
            if (ch.changed) {
                RECT old_rc;
                if (ai_chat_status_rect(d, ch.old_id, &old_rc))
                    InvalidateRect(hwnd, &old_rc, FALSE);
                RECT new_rc;
                if (ch.new_id >= 0 && ai_chat_status_rect(d, ch.new_id, &new_rc))
                    InvalidateRect(hwnd, &new_rc, FALSE);
            }
            if (!d->status_hover_tracking) {
                TRACKMOUSEEVENT tme;
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd;
                tme.dwHoverTime = 0;
                if (TrackMouseEvent(&tme)) d->status_hover_tracking = 1;
            }
            if (d->hTooltip) {
                MSG relay = { hwnd, WM_MOUSEMOVE, wParam, lParam, 0, {0, 0} };
                SendMessage(d->hTooltip, TTM_RELAYEVENT, 0, (LPARAM)&relay);
            }
        }
        return 0;
    }

    case WM_MOUSELEAVE:
        if (d) {
            d->status_hover_tracking = 0;
            NsHoverChange ch = ns_hover_leave(&d->status_hover);
            if (ch.changed) {
                RECT old_rc;
                if (ai_chat_status_rect(d, ch.old_id, &old_rc))
                    InvalidateRect(hwnd, &old_rc, FALSE);
            }
        }
        return 0;

    case WM_SETCURSOR:
        if (d && LOWORD(lParam) == HTCLIENT) {
            POINT pt;
            GetCursorPos(&pt);
            ScreenToClient(hwnd, &pt);
            if (d->sash_dragging || ai_chat_sash_hit(d, pt.x, pt.y)) {
                SetCursor(LoadCursor(NULL, IDC_SIZENS));
                return TRUE;
            }
            int hit_id = ai_chat_status_hit(d, pt.x, pt.y);
            SetCursor(LoadCursor(NULL, hit_id >= 0 ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        break;

    case WM_LBUTTONDOWN:
        if (d) {
            int mx = GET_X_LPARAM(lParam);
            int my = GET_Y_LPARAM(lParam);
            if (ai_chat_sash_hit(d, mx, my)) {
                d->sash_dragging = 1;
                d->sash_drag_start_y = my;
                d->sash_drag_start_base =
                    ai_chat_unscale(ai_chat_input_h(d), d->dpi);
                SetCapture(hwnd);
                return 0;
            }
            int hit_id = ai_chat_status_hit(d, mx, my);
            if (hit_id >= 0) {
                /* A painted key draws pressed for as long as the button is
                 * held: ns_hover_press with capture, cleared by
                 * WM_CAPTURECHANGED (WM_LBUTTONUP releases capture, and a
                 * dialog the click opens takes it). The action still fires
                 * on this down. */
                ns_hover_press(&d->status_hover, hit_id);
                SetCapture(hwnd);
                RECT key_rc;
                if (ai_chat_status_rect(d, hit_id, &key_rc))
                    InvalidateRect(hwnd, &key_rc, FALSE);
            }
            if (hit_id >= 0 && hit_id < NS_POLICY_STOPS) {
                PostMessage(hwnd, WM_COMMAND,
                            MAKEWPARAM(IDC_CHAT_POLICY_ALLOW_BASE + hit_id, 0), 0);
                return 0;
            }
            if (hit_id == STATUS_HIT_AUTO) {
                PostMessage(hwnd, WM_COMMAND, MAKEWPARAM(IDC_CHAT_AUTOAPPROVE, 0), 0);
                return 0;
            }
        }
        break;

    case WM_LBUTTONUP:
        if (d && d->sash_dragging) {
            d->sash_dragging = 0;
            ReleaseCapture();
            return 0;
        }
        if (d && d->status_hover.pressed_id >= 0) {
            ReleaseCapture();   /* WM_CAPTURECHANGED clears the held key */
            return 0;
        }
        break;

    case WM_CAPTURECHANGED:
        if (d) {
            d->sash_dragging = 0;
            NsHoverChange rel = ns_hover_release(&d->status_hover);
            RECT key_rc;
            if (rel.changed && ai_chat_status_rect(d, rel.old_id, &key_rc))
                InvalidateRect(hwnd, &key_rc, FALSE);
        }
        break;

    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case IDC_CHAT_SEND:
            if (d && (d->dispatch.active || ACTIVE_BUSY(d))) {
                ai_chat_stop_work(d);
                voice_on_chat_stop();   /* a conversation ends its turn */
            } else if (voice_send_pressed()) {
                /* A dictation recording is running or finishing: voice took the
                 * Send (it ends the recording, then sends once the words are in). */
            } else if (ai_chat_send_user_message_ex(d, 0) == VSS_SENT) {
                voice_on_external_send();   /* R23: a typed send the conversation did not own */
            }
            /* Only while the panel is on screen: a send finishing after the
             * panel was hidden must not pull keyboard focus back into it. */
            if (d && d->hInput && IsWindowVisible(hwnd))
                SetFocus(d->hInput);
            return 0;
        case IDC_CHAT_MIC:
            if (HIWORD(wParam) == BN_CLICKED) {
                voice_mic_clicked();
                if (d && d->hInput && IsWindowVisible(hwnd))
                    SetFocus(d->hInput);
            }
            return 0;
        case IDC_CHAT_SUGGESTION_BASE:
        case IDC_CHAT_SUGGESTION_BASE + 1:
        case IDC_CHAT_SUGGESTION_BASE + 2: {
            /* Empty-state suggestion chip (chat_listview.c): drop its
             * text into the input box and send it via the normal path. */
            if (!d) return 0;
            int i = (int)LOWORD(wParam) - IDC_CHAT_SUGGESTION_BASE;
            int count = 0;
            const char *const *sugg = ai_panel_suggestions(&count);
            if (i >= 0 && i < count) {
                ai_input_set_utf8(d->hInput, sugg[i]);
                if (ai_chat_send_user_message_ex(d, 0) == VSS_SENT)
                    voice_on_external_send();   /* R23: a chip sent while a conversation runs */
                SetFocus(d->hInput);
            }
            return 0;
        }
        case IDC_CHAT_STATE_ACTION: {
            /* Empty-state action button (chat_listview.c): NO_KEY opens
             * Settings on the Provider page, NO_SESSION opens the
             * Session Manager -- both handled by the main window
             * (window.c), so post there rather than act locally. */
            if (!d) return 0;
            HWND main_hwnd = panel_main_window(hwnd);
            if (!main_hwnd || main_hwnd == hwnd) return 0;
            /* Same precedence as ai_chat_update_panel_state(): no transport means
             * NO_SESSION is showing (even if the key is also empty), so
             * check active_io first rather than api_key. */
            if (!d->active_io) {
                PostMessage(main_hwnd, WM_COMMAND,
                           MAKEWPARAM(IDM_FILE_CONNECT, 0), 0);
            } else {
                PostMessage(main_hwnd, WM_COMMAND,
                           MAKEWPARAM(IDM_EDIT_SETTINGS, 0),
                           (LPARAM)SETTINGS_PAGE_AI_PROVIDER);
            }
            return 0;
        }
        case IDC_CHAT_NEWCHAT:
            if (d) {
                /* Cancel any active stream or command dispatch first */
                if (ACTIVE_BUSY(d))
                    ai_chat_cancel_active_stream(d);
                if (d->dispatch.active)
                    ai_chat_dispatch_cancel(d, NULL, 0,
                        runcmd_path_plan(RUNCMD_PATH_NEW_CHAT).cause);
                /* A run_command card nobody ran is still in the set: it ends
                 * with NEW_CHAT (nothing stored, no request) before the set
                 * is freed below, so its rows are recorded and settled and the
                 * finish is the one place a batch leaves. */
                if (d->active_state) {
                    CmdBatch *rc_batch = cmd_batch_runcmd(&d->active_state->batches);
                    if (rc_batch)
                        ai_chat_runcmd_finish(d, d->active_state, rc_batch,
                            runcmd_path_plan(RUNCMD_PATH_NEW_CHAT).cause);
                }

                /* Reset only the ACTIVE session's conversation.
                 * Other sessions' AiSessionState objects are untouched. */
                ai_conv_reset(&d->conv);
                d->conv_gen = ai_chat_next_gen();   /* a voice message recorded before this is dropped */
                voice_on_chat_changed();            /* a live recording ends (posted, not re-entered) */
                if (d->active_state) {
                    ai_conv_reset(&d->active_state->conv);
                    d->active_state->valid = 1;
                    /* Drop every pending batch -- New Chat starts clean,
                     * same as it clears msg_list below. A tool card's call
                     * is answered first (cancelled). */
                    ai_chat_cancel_tool_batches(d, d->active_state);
                    cmd_batch_set_free(&d->active_state->batches);
                    cmd_batch_set_init(&d->active_state->batches);
                    cmd_run_log_free(&d->active_state->run_log);
                    ai_session_settings_undo_free(d->active_state);
                    d->active_state->settings_change_count = 0;
                    memset(&d->active_state->notes, 0,
                           sizeof(d->active_state->notes));   /* queued notes belong to the old chat */
                }
                d->indicator_pos = -1;
                d->pending_request[0] = '\0';
                d->stream_thinking[0] = '\0';
                d->stream_thinking_len = 0;
                d->stream_content[0] = '\0';
                d->stream_content_len = 0;
                d->stream_phase = 0;
                d->actual_input_tokens = 0;
                d->actual_output_tokens = 0;
                d->last_snapshot_len = 0;   /* an empty conversation carries no snapshot */
                KillTimer(hwnd, TIMER_HEARTBEAT);
                chat_activity_reset(&d->activity);
                ai_chat_header_invalidate(d);
                ai_chat_thinking_history_clear(d);
                /* Clear display -- an empty msg_list is painted as the
                 * empty/no-key/no-session state (ai_chat_update_panel_state()). */
                chat_msg_list_clear(&d->msg_list);
                d->stream_ai_item = NULL;
                if (d->hChatList)
                    chat_listview_invalidate(d->hChatList);
                ai_chat_update_panel_state(d);
                /* A message being typed or dictated stays in the box: nobody
                 * sent it. Only a dragged height goes. */
                d->input_base_h = 0;
                ai_chat_input_fit(d);
                SetFocus(d->hInput);
                ai_chat_update_context_bar(d);
            }
            return 0;
        case IDC_CHAT_SAVE:
            if (d) {
                /* Whether the thinking goes in: the setting, or a question
                 * (only when the chat has any thinking). */
                int with_thinking = 0;
                switch (ai_save_thinking_plan(
                            d->save_reasoning,
                            ai_thinking_any(&d->conv, d->thinking_history,
                                            d->thinking_cap))) {
                case AI_SAVE_THINKING_INCLUDE:
                    with_thinking = 1;
                    break;
                case AI_SAVE_THINKING_ASK: {
                    Notice ask;
                    notice_save_thinking_ask(&ask);
                    int ans = notice_dlg_ask(hwnd, &ask, d->theme);
                    if (ans < 0) return 0;   /* Escape or the close box: no save */
                    with_thinking = ans;
                    break;
                }
                default:
                    break;
                }
                /* Build save text from conversation: a heap string of any
                 * length, written whole. */
                size_t n = 0;
                char *save_buf = ai_build_save_text(&d->conv,
                    d->thinking_history, d->thinking_cap, with_thinking, &n);
                if (!save_buf) {
                    (void)notice_dlg_msg(hwnd, NOTICE_MSG_CHAT_SAVE_FAILED,
                                         NULL, d->theme);
                } else {
                    char fname[MAX_PATH] = "ai_chat.txt";
                    OPENFILENAME ofn;
                    memset(&ofn, 0, sizeof(ofn));
                    ofn.lStructSize = sizeof(ofn);
                    ofn.hwndOwner = hwnd;
                    ofn.lpstrFilter = "Text Files (*.txt)\0*.txt\0"
                                      "All Files (*.*)\0*.*\0";
                    ofn.lpstrFile = fname;
                    ofn.nMaxFile = MAX_PATH;
                    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST
                                | OFN_NOCHANGEDIR;
                    ofn.lpstrDefExt = "txt";
                    if (GetSaveFileName(&ofn)) {
                        FILE *f = fopen(fname, "w");
                        if (f) {
                            fwrite(save_buf, 1, n, f);
                            fclose(f);
                        } else {
                            (void)notice_dlg_msg(hwnd, NOTICE_MSG_CHAT_SAVE_FAILED,
                                                 NULL, d->theme);
                        }
                    }
                    free(save_buf);
                }
            }
            return 0;
        case IDC_CHAT_UNDOCK:
            if (d) {
                /* Post (not Send) so the AI window finishes its message
                 * loop before the main window destroys and recreates it. */
                HWND owner = GetParent(hwnd);
                if (!owner) owner = GetWindow(hwnd, GW_OWNER);
                if (owner)
                    PostMessage(owner, WM_COMMAND,
                                MAKEWPARAM(IDM_VIEW_AI_UNDOCK, 0), 0);
            }
            return 0;
        /* ── The policy row ─────────────────────────────────────────
         * Every gesture lands here and goes through ai_chat_request_policy_change(),
         * which asks before Critical runs unattended and is a no-op while
         * that box is up. apply_policy_change() then unblocks or re-blocks
         * pending rows against the new level. */
        case IDC_CHAT_PERMIT:
            if (d) {
                CmdPolicy next = d->approval_q.policy;
                cmd_policy_cycle_allowed(&next);
                ai_chat_request_policy_change(hwnd, d, next);
            }
            return 0;
        case IDC_CHAT_AUTOAPPROVE:
            if (d) {
                CmdPolicy next = d->approval_q.policy;
                cmd_policy_set_auto(&next, !cmd_policy_auto_on(next));
                ai_chat_request_policy_change(hwnd, d, next);
            }
            return 0;
        /* IDC_CHAT_THINKING removed - thinking toggle now inline in chat */

        /* ── Inline command approval from chat_listview ───────────── */
        default: {
            int ctl_id = LOWORD(wParam);

            /* IDC_CHAT_POLICY_ALLOW_BASE + stop -> put the level on that
             * stop; Auto-approve follows it when on (cmd_policy_set_allowed). */
            if (d && ctl_id >= IDC_CHAT_POLICY_ALLOW_BASE &&
                ctl_id < IDC_CHAT_POLICY_ALLOW_BASE + NS_POLICY_STOPS) {
                CmdPolicy next = d->approval_q.policy;
                cmd_policy_set_allowed(&next, ctl_id - IDC_CHAT_POLICY_ALLOW_BASE);
                ai_chat_request_policy_change(hwnd, d, next);
                return 0;
            }
            /* Retired unattended setters: swallowed, no effect. */
            if (ctl_id >= IDC_CHAT_POLICY_RETIRED_BASE &&
                ctl_id <= IDC_CHAT_POLICY_RETIRED_BASE + NS_POLICY_STOPS)
                return 0;

            /* IDC_CMD_APPROVE_BASE + index → approve single command.
             * lParam is the batch id (0 = oldest batch still needing the
             * user); idx is the command's position within that batch. */
            if (d && ctl_id >= IDC_CMD_APPROVE_BASE &&
                ctl_id < IDC_CMD_APPROVE_BASE + APPROVAL_MAX_CMDS) {
                int idx = ctl_id - IDC_CMD_APPROVE_BASE;
                CmdBatch *batch = ai_chat_resolve_batch(d, lParam);
                if (batch && cmd_batch_is_tool(batch)) {
                    /* A tool call's card: answer its slot (before anything
                     * is settled), never touch the command queue logic. */
                    ai_chat_tool_card_answer(d, batch, TOOL_DECISION_APPROVED);
                    SetFocus(d->hInput);
                    return 0;
                }
                if (batch) {
                    chat_approval_approve(&batch->q, idx);

                    /* Sync approval state back to the matching ChatMsgItem */
                    int ci = 0;
                    for (ChatMsgItem *it = d->msg_list.head; it; it = it->next) {
                        if (it->type != CHAT_ITEM_COMMAND || it->u.cmd.settled) continue;
                        if (it->u.cmd.batch != batch->id) continue;
                        if (ci == idx) { it->u.cmd.approved = 1; break; }
                        ci++;
                    }

                    if (d->hChatList) chat_listview_invalidate(d->hChatList);

                    /* Let the dispatcher pick this command up once the
                     * terminal is at a prompt (no-op if already running). */
                    batch->user_acted = 1;
                    ai_chat_dispatch_start(d, batch->id);

                    /* Check if all decided — if so, the card can settle now */
                    ai_chat_settle_batch_if_done(d, batch);
                }
                SetFocus(d->hInput);
                return 0;
            }

            /* IDC_CMD_DENY_BASE + index → deny single command */
            if (d && ctl_id >= IDC_CMD_DENY_BASE &&
                ctl_id < IDC_CMD_DENY_BASE + APPROVAL_MAX_CMDS) {
                int idx = ctl_id - IDC_CMD_DENY_BASE;
                CmdBatch *batch = ai_chat_resolve_batch(d, lParam);
                if (batch && cmd_batch_is_tool(batch)) {
                    /* A tool call's card: answer its slot (before anything
                     * is settled), never touch the command queue logic. */
                    ai_chat_tool_card_answer(d, batch, TOOL_DECISION_NOT_APPROVED);
                    SetFocus(d->hInput);
                    return 0;
                }
                if (batch) {
                    chat_approval_deny(&batch->q, idx);

                    /* Sync denial state back to the matching ChatMsgItem */
                    int ci = 0;
                    for (ChatMsgItem *it = d->msg_list.head; it; it = it->next) {
                        if (it->type != CHAT_ITEM_COMMAND || it->u.cmd.settled) continue;
                        if (it->u.cmd.batch != batch->id) continue;
                        if (ci == idx) { it->u.cmd.approved = 0; break; }
                        ci++;
                    }

                    if (d->hChatList) chat_listview_invalidate(d->hChatList);

                    /* Check if all decided */
                    if (chat_approval_all_decided(&batch->q)) {
                        ai_chat_settle_batch_if_done(d, batch);
                        chat_msg_append(&d->msg_list, CHAT_ITEM_STATUS,
                                        "[some commands denied]");
                        if (d->hChatList)
                            chat_listview_invalidate(d->hChatList);
                    }
                }
                SetFocus(d->hInput);
                return 0;
            }

            /* IDC_CMD_APPROVE_ALL → approve all pending commands in one batch */
            if (d && ctl_id == IDC_CMD_APPROVE_ALL) {
                CmdBatch *batch = ai_chat_resolve_batch(d, lParam);
                if (batch && cmd_batch_is_tool(batch)) {
                    /* A tool call's card: answer its slot (before anything
                     * is settled), never touch the command queue logic. */
                    ai_chat_tool_card_answer(d, batch, TOOL_DECISION_APPROVED);
                    SetFocus(d->hInput);
                    return 0;
                }
                if (batch) {
                    chat_approval_approve_all(&batch->q);

                    /* Sync all to approved in the matching ChatMsgItems */
                    for (ChatMsgItem *it = d->msg_list.head; it; it = it->next) {
                        if (it->type == CHAT_ITEM_COMMAND && !it->u.cmd.settled &&
                            it->u.cmd.batch == batch->id &&
                            it->u.cmd.approved == -1 && !it->u.cmd.blocked)
                            it->u.cmd.approved = 1;
                    }

                    /* Read before the settle, which may free the batch. */
                    batch->user_acted = 1;
                    const int approved_id = batch->id;
                    ai_chat_settle_batch_if_done(d, batch);
                    if (d->hChatList) chat_listview_invalidate(d->hChatList);

                    /* Let the dispatcher send the approved commands one at a
                     * time, only once the terminal is at a prompt. */
                    ai_chat_dispatch_start(d, approved_id);
                }
                SetFocus(d->hInput);
                return 0;
            }

            /* IDC_CMD_APPROVE_SEL → approve only selected (ticked) commands
             * in one batch */
            if (d && ctl_id == IDC_CMD_APPROVE_SEL) {
                CmdBatch *batch = ai_chat_resolve_batch(d, lParam);
                if (batch && cmd_batch_is_tool(batch)) {
                    /* A tool call's card: answer its slot (before anything
                     * is settled), never touch the command queue logic. */
                    ai_chat_tool_card_answer(d, batch, TOOL_DECISION_APPROVED);
                    SetFocus(d->hInput);
                    return 0;
                }
                if (batch) {
                    int ci = 0;
                    int any_approved = 0;
                    for (ChatMsgItem *it = d->msg_list.head; it; it = it->next) {
                        if (it->type != CHAT_ITEM_COMMAND || it->u.cmd.settled) continue;
                        if (it->u.cmd.batch != batch->id) continue;
                        if (it->u.cmd.selected && it->u.cmd.approved == -1
                            && !it->u.cmd.blocked) {
                            it->u.cmd.approved = 1;
                            chat_approval_approve(&batch->q, ci);
                            any_approved = 1;
                        }
                        ci++;
                    }

                    /* Deny unselected pending commands */
                    ci = 0;
                    for (ChatMsgItem *it = d->msg_list.head; it; it = it->next) {
                        if (it->type != CHAT_ITEM_COMMAND || it->u.cmd.settled) continue;
                        if (it->u.cmd.batch != batch->id) continue;
                        if (it->u.cmd.approved == -1 && !it->u.cmd.blocked) {
                            it->u.cmd.approved = 0;
                            chat_approval_deny(&batch->q, ci);
                        }
                        ci++;
                    }

                    if (d->hChatList) chat_listview_invalidate(d->hChatList);

                    if (any_approved) {
                        /* Let the dispatcher send the approved commands one
                         * at a time, only once the terminal is at a prompt. */
                        batch->user_acted = 1;
                        ai_chat_dispatch_start(d, batch->id);
                    } else {
                        chat_msg_append(&d->msg_list, CHAT_ITEM_STATUS,
                                        "[no commands selected]");
                        if (d->hChatList)
                            chat_listview_invalidate(d->hChatList);
                    }
                    ai_chat_settle_batch_if_done(d, batch);
                }
                SetFocus(d->hInput);
                return 0;
            }

            /* IDC_CMD_CANCEL_ALL → deny all pending commands in one batch */
            if (d && ctl_id == IDC_CMD_CANCEL_ALL) {
                CmdBatch *batch = ai_chat_resolve_batch(d, lParam);
                if (batch && cmd_batch_is_tool(batch)) {
                    /* A tool call's card: answer its slot (before anything
                     * is settled), never touch the command queue logic. */
                    ai_chat_tool_card_answer(d, batch, TOOL_DECISION_NOT_APPROVED);
                    SetFocus(d->hInput);
                    return 0;
                }
                if (batch) {
                    int ci = 0;
                    for (ChatMsgItem *it = d->msg_list.head; it; it = it->next) {
                        if (it->type != CHAT_ITEM_COMMAND || it->u.cmd.settled) continue;
                        if (it->u.cmd.batch != batch->id) continue;
                        if (it->u.cmd.approved == -1 && !it->u.cmd.blocked) {
                            it->u.cmd.approved = 0;
                            chat_approval_deny(&batch->q, ci);
                        }
                        ci++;
                    }
                    ai_chat_settle_batch_if_done(d, batch);
                    if (d->hChatList) chat_listview_invalidate(d->hChatList);
                    chat_msg_append(&d->msg_list, CHAT_ITEM_STATUS,
                                    "[all commands cancelled]");
                    if (d->hChatList)
                        chat_listview_invalidate(d->hChatList);
                }
                SetFocus(d->hInput);
                return 0;
            }

            /* IDC_ACTIVITY_RETRY → cancel current request and resend */
            if (d && ctl_id == IDC_ACTIVITY_RETRY) {
                /* Cancel current stream if possible, reset activity. The
                 * abort also flushes the notes queued behind the stream,
                 * so the retried body carries them. */
                ai_chat_abort_session_stream(d, d->active_state);
                KillTimer(hwnd, TIMER_HEARTBEAT);
                chat_activity_reset(&d->activity);
                ai_chat_header_invalidate(d);
                if (d->hChatList) {
                    chat_listview_set_pulse(d->hChatList, 0);
                    chat_listview_invalidate(d->hChatList);
                }

                /* Remove the streaming AI item (incomplete response) */
                if (d->stream_ai_item) {
                    chat_msg_remove(&d->msg_list, d->stream_ai_item);
                    d->stream_ai_item = NULL;
                }
                d->stream_phase = 0;
                d->stream_content[0] = '\0';
                d->stream_content_len = 0;
                d->stream_thinking[0] = '\0';
                d->stream_thinking_len = 0;

                /* What Retry does is runcmd_retry_plan's decision, read after
                 * the abort so it sees the conversation the pop below acts on
                 * (the abort's flush may have added notes at its end). */
                CmdBatch *retry_batch = d->active_state
                    ? cmd_batch_runcmd(&d->active_state->batches) : NULL;
                const RunCmdRetry retry_plan =
                    runcmd_retry_plan(&d->conv, retry_batch != NULL);

                if (retry_plan == RUNCMD_RETRY_CANCEL_BATCH && retry_batch) {
                    /* A run_command batch is waiting or running: it ends with
                     * its results and the cause RETRY, and the finish
                     * relaunches from them. The turn that holds its calls is
                     * never popped. A batch the dispatcher is running goes
                     * through the dispatch cancel (it stops the timer first);
                     * a card nobody has run goes straight to the finish. */
                    const RunCmdCause retry_cause =
                        runcmd_path_plan(RUNCMD_PATH_RETRY).cause;
                    if (d->dispatch.active &&
                        d->dispatch.batch_id == retry_batch->id)
                        ai_chat_dispatch_cancel(d, NULL, 0, retry_cause);
                    else
                        ai_chat_runcmd_finish(d, d->active_state, retry_batch,
                                              retry_cause);
                    /* A RETRY finish starts the next approved batch itself
                     * never (a request follows). When none followed (the door
                     * refused, a failed launch), an approved batch
                     * waiting behind this one must not be stranded; the call
                     * is a no-op while the relaunch's stream is busy. */
                    ai_chat_maybe_start_next_batch(d);
                    /* R23: Retry is a user launch; only when a turn really started (a launch
                     * that failed leaves the conversation where it was). */
                    if (ACTIVE_BUSY(d) || d->dispatch.active)
                        voice_on_external_send();
                    return 0;
                }

                /* Remove the last assistant message from conv if added, and
                 * forget the run records keyed to it: a new reply with the
                 * same text at this index would match them too. */
                if (retry_plan == RUNCMD_RETRY_POP_ASSISTANT &&
                    d->conv.msg_count > 0 &&
                    d->conv.messages[d->conv.msg_count - 1].role == AI_ROLE_ASSISTANT) {
                    if (d->active_state) {
                        /* The records already made, and the live batches
                         * that would make one for this reply later. */
                        (void)cmd_run_log_forget(&d->active_state->run_log,
                                                 d->conv.msg_count - 1);
                        (void)cmd_run_batches_unkey(&d->active_state->batches,
                                                    d->conv.msg_count - 1);
                    }
                    ai_msg_free(&d->conv.messages[--d->conv.msg_count]);
                    ai_conv_snapshot_trim(&d->conv);   /* R40: after every pop */
                }

                /* Re-launch stream */
                ai_chat_start_indicator(d, "retrying");
                if (ai_chat_launch_stream_thread(d, "retry", active_conn(d)))
                    voice_on_external_send();   /* R23: Retry is a user launch (relaunch exit) */
                return 0;
            }

            /* IDC_CHAT_THINKING_MODE -> a click on a Thinking row cycled the
             * display (lParam = the new ThinkPref; the list view already
             * re-laid out). Remember it for Save and hand it to the main
             * window, which owns the config: it stores and saves it. */
            if (d && ctl_id == IDC_CHAT_THINKING_MODE) {
                d->thinking_pref = (int)lParam;
                HWND owner = GetParent(hwnd);
                if (!owner) owner = GetWindow(hwnd, GW_OWNER);
                if (owner)
                    SendMessage(owner, WM_COMMAND,
                                MAKEWPARAM(IDC_CHAT_THINKING_MODE, 0), lParam);
                return 0;
            }

            /* IDC_CHAT_HELD_TICK -> a held command's tickbox was clicked
             * (lParam = its level): pulse that level's key in the strip. */
            if (d && ctl_id == IDC_CHAT_HELD_TICK) {
                ai_chat_policy_pulse(d, (int)lParam);
                return 0;
            }
            /* IDC_CHAT_HELD_VIEW -> the list asks, synchronously, how the
             * strip looks before it words the held tip for q->level. */
            if (d && ctl_id == IDC_CHAT_HELD_VIEW && lParam) {
                ClvHeldQuery *q = (ClvHeldQuery *)lParam;
                ai_chat_policy_held_view(d, q->level, &q->view);
                return 0;
            }
            /* IDC_CHAT_HELD_CLEAR -> the tip is gone: so is the key's halo. */
            if (d && ctl_id == IDC_CHAT_HELD_CLEAR) {
                ai_chat_policy_pulse_stop(d);
                return 0;
            }

            /* IDC_CHAT_READ_ALOUD → the Read aloud button under a finished turn
             * (lParam is the button row's item id; the reader decides). */
            if (d && ctl_id == IDC_CHAT_READ_ALOUD) {
                voice_read_clicked((int)lParam);
                return 0;
            }

            /* IDC_CMD_SETTINGS_UNDO → the Undo button of a "Settings changed" row
             * (lParam is the status row's item id). */
            if (d && ctl_id == IDC_CMD_SETTINGS_UNDO) {
                ai_chat_on_settings_undo(d, (int)lParam);
                return 0;
            }

            /* IDC_CMD_EXPAND_ALL → toggle command list expand/collapse */
            if (d && ctl_id == IDC_CMD_EXPAND_ALL) {
                if (d->hChatList) chat_listview_toggle_cmd_expand(d->hChatList);
                return 0;
            }

            /* IDC_CMD_DETAIL → open the details popup for one command row.
             * lParam is the ChatMsgItem id (the list view posts it rather
             * than opening the popup itself, like every other card action).
             * The popup copies command, note, reason, call-out and safety before it runs its
             * own modal loop, so nothing it shows points into msg_list --
             * a stream chunk or rebuild that fires while it is open can
             * free the items freely. */
            if (d && ctl_id == IDC_CMD_DETAIL) {
                int detail_id = (int)lParam;
                for (ChatMsgItem *it = d->msg_list.head; it; it = it->next) {
                    if (it->id != detail_id || it->type != CHAT_ITEM_COMMAND)
                        continue;
                    const char *dcmd = it->u.cmd.command ? it->u.cmd.command
                                                         : it->text;
                    HWND top = GetAncestor(hwnd, GA_ROOT);
                    const char *dnote = it->u.cmd.note ? it->u.cmd.note : "";
                    /* A settings card's opening line ("This lets the AI do more:")
                     * is kept apart from its details; the popup shows it first. */
                    char *with_open = NULL;
                    if (it->u.cmd.settings && it->u.cmd.settings_opening[0]) {
                        size_t wl = strlen(it->u.cmd.settings_opening) + strlen(dnote) + 2;
                        with_open = (char *)malloc(wl);
                        if (with_open) {
                            snprintf(with_open, wl, "%s\n%s", it->u.cmd.settings_opening, dnote);
                            dnote = with_open;
                        }
                    }
                    cmd_detail_show(top ? top : hwnd, dcmd ? dcmd : "", dnote,
                                    it->u.cmd.why, it->u.cmd.callout,
                                    it->u.cmd.safety, it->u.cmd.tool,
                                    get_window_dpi(hwnd));
                    free(with_open);
                    break;
                }
                return 0;
            }

            /* IDC_CHATLIST_PASTE → right-click paste from chat listview */
            if (d && ctl_id == IDC_CHATLIST_PASTE) {
                if (d->hInput && ai_chat_input_paste_text(d->hInput))
                    SetFocus(d->hInput);
                return 0;
            }
            break;
        }
        case IDC_CHAT_INPUT:
            /* Handle Enter key in input (via EN_CHANGE notification is wrong;
             * we handle it via WM_KEYDOWN subclass or default button).
             * EN_UPDATE comes before the box redraws, so it grows without
             * first showing the text scrolled; EN_CHANGE settles the scroll. */
            if (HIWORD(wParam) == EN_UPDATE || HIWORD(wParam) == EN_CHANGE)
                ai_chat_input_fit(d);
            if (HIWORD(wParam) == EN_CHANGE) voice_on_box_changed();   /* a conversation's draft cue */
            break;
        }
        break;

    case WM_AI_TOOL_MSG: {
        /* Tool call/result notification from background thread.
         * wParam: ChatItemType (CHAT_ITEM_TOOL_CALL or CHAT_ITEM_TOOL_RESULT or CHAT_ITEM_STATUS)
         * lParam: heap AiStreamChunk (stream id + text; we must free) */
        AiStreamChunk *tmsg = (AiStreamChunk *)lParam;
        if (!tmsg) return 0;
        void *tool_owner = NULL;
        int tool_live = d && ai_stream_table_find(&d->streams, tmsg->stream_id,
                                                  &tool_owner) != NULL;
        /* A stale stream's line, or a background session's, is dropped:
         * msg_list is the displayed session's thread. */
        if (tool_live && tool_owner == (void *)d->active_state && tmsg->delta) {
            ChatItemType tool_type = (ChatItemType)(WPARAM)wParam;
            chat_msg_append(&d->msg_list, tool_type, tmsg->delta);
        }
        free(tmsg->delta);
        free(tmsg);
        if (!tool_live || tool_owner != (void *)d->active_state) return 0;
        /* Following the tool call/result into view (if the user hasn't
         * scrolled away) is now automatic: chat_listview_invalidate()
         * recalcs layout, which applies the list's stick-to-bottom state. */
        if (d->hChatList) chat_listview_invalidate(d->hChatList);
        return 0;
    }

    case WM_AI_STREAM: {
        /* Realtime streaming chunk: wParam 0=thinking, 1=content.
         *
         * Coalesce: drain ALL pending WM_AI_STREAM messages from the
         * queue and accumulate them before doing the expensive UI
         * update (remeasure + repaint) once.  This prevents the UI
         * thread from being starved when tokens arrive faster than
         * we can repaint. */
        if (!d) {
            AiStreamChunk *orphan = (AiStreamChunk *)lParam;
            if (orphan) { free(orphan->delta); free(orphan); }
            break;
        }

        int display_dirty = 0;

        /* Process this chunk and all queued WM_AI_STREAM messages */
        WPARAM cur_wp = wParam;
        LPARAM cur_lp = lParam;
        for (;;) {
            AiStreamChunk *chunk = (AiStreamChunk *)cur_lp;
            if (!chunk) goto next_coalesce;
            char *delta = chunk->delta;
            void *chunk_owner = NULL;
            AiStream *chunk_stream = ai_stream_table_find(&d->streams,
                                                          chunk->stream_id,
                                                          &chunk_owner);
            free(chunk);
            if (!delta) goto next_coalesce;

            /* Stale: stopped, retried, or its session is gone. */
            if (!chunk_stream) { free(delta); goto next_coalesce; }
            AiSessionState *src = (AiSessionState *)chunk_owner;

            /* Accumulate to source session buffers */
            if (src) {
                size_t dlen = strlen(delta);
                if (cur_wp == 0) {
                    if (src->stream_thinking &&
                        src->stream_thinking_len + dlen < AI_MSG_MAX - 1) {
                        memcpy(src->stream_thinking + src->stream_thinking_len,
                               delta, dlen);
                        src->stream_thinking_len += dlen;
                        src->stream_thinking[src->stream_thinking_len] = '\0';
                    }
                    if (src->stream_phase == 0)
                        src->stream_phase = 1;
                } else {
                    if (src->stream_content &&
                        src->stream_content_len + dlen < AI_MSG_MAX - 1) {
                        memcpy(src->stream_content + src->stream_content_len,
                               delta, dlen);
                        src->stream_content_len += dlen;
                        src->stream_content[src->stream_content_len] = '\0';
                    }
                    if (src->stream_phase < 2)
                        src->stream_phase = 2;
                }
            }

            /* Accumulate to display buffers if active session */
            if (src == d->active_state) {
                size_t dlen = strlen(delta);
                if (cur_wp == 0) {
                    if (d->stream_thinking_len + dlen < AI_MSG_MAX - 1) {
                        memcpy(d->stream_thinking + d->stream_thinking_len,
                               delta, dlen);
                        d->stream_thinking_len += dlen;
                        d->stream_thinking[d->stream_thinking_len] = '\0';
                    }
                    if (d->stream_phase == 0)
                        d->stream_phase = 1;
                } else {
                    if (d->stream_content_len + dlen < AI_MSG_MAX - 1) {
                        memcpy(d->stream_content + d->stream_content_len,
                               delta, dlen);
                        d->stream_content_len += dlen;
                        d->stream_content[d->stream_content_len] = '\0';
                    }
                }
                display_dirty = 1;
            }

            free(delta);

next_coalesce:;
            /* Peek for more WM_AI_STREAM messages */
            MSG peeked;
            if (PeekMessage(&peeked, hwnd, WM_AI_STREAM, WM_AI_STREAM,
                            PM_REMOVE)) {
                cur_wp = peeked.wParam;
                cur_lp = peeked.lParam;
            } else {
                break;  /* No more queued — proceed to UI update */
            }
        }

        /* Single UI update for all coalesced chunks */
        if (display_dirty) {
            float now = (float)GetTickCount() / 1000.0f;
            if (d->stream_phase == 1) {
                if (d->activity.phase != ACTIVITY_THINKING)
                    chat_activity_set_phase(&d->activity,
                                            ACTIVITY_THINKING, now);
            } else if (d->stream_phase >= 2) {
                if (d->activity.phase != ACTIVITY_RESPONDING)
                    chat_activity_set_phase(&d->activity,
                                            ACTIVITY_RESPONDING, now);
            }
            chat_activity_token(&d->activity, now);

            if (d->stream_ai_item) {
                /* The Thinking row's mode (collapsed, compact, open) is the
                 * list view's: it derives it from the saved pref and from
                 * thinking_complete at every layout, so there is nothing to
                 * open or close here. */
                /* Always update thinking text if we have any -- the box's
                 * own follow-vs-pinned scroll (stick_scroll_on_layout(),
                 * reused from the outer chat list) is settled inside
                 * build_thinking_layout() itself (chat_listview.c) the next
                 * time its geometry is computed, so there is no scroll_y
                 * bookkeeping to do here. */
                if (d->stream_thinking_len > 0) {
                    chat_msg_set_thinking(d->stream_ai_item,
                                          d->stream_thinking);
                }
                /* Always update content text if we have any */
                if (d->stream_content_len > 0) {
                    chat_msg_set_text(d->stream_ai_item,
                                      d->stream_content);
                }
                /* Following the growing reply into view (if the user
                 * hasn't scrolled away) is now automatic: invalidate's
                 * recalc_layout applies the list's stick-to-bottom state
                 * after total_height has already grown, so there's no
                 * stale-margin race the way a per-chunk scroll_to_bottom
                 * had. */
                if (d->hChatList) chat_listview_invalidate(d->hChatList);
            }
        }

        return 0;
    }

    case WM_AI_TOOL_DECIDE:
        /* A stream thread needs the user's say on a tool call. The handler
         * never waits and frees the message on every path, a stale stream
         * included. */
        ai_chat_on_tool_decide(d, (AiToolDecideMsg *)lParam);
        return 0;

    case WM_AI_GET_POLICY:
        return d ? (LRESULT)cmd_policy_status_word(d->approval_q.policy) : 0;

    case WM_AI_RESPONSE: {
        AiResponseMsg *rmsg = (AiResponseMsg *)lParam;
        if (!rmsg) break;
        void *resp_owner = NULL;
        AiStream *resp_stream = d ? ai_stream_table_find(&d->streams,
                                                         rmsg->stream_id,
                                                         &resp_owner) : NULL;
        if (!resp_stream) {
            /* Stale: the reply was stopped or retried, its tab closed, or
             * the panel rebuilt. Nothing of it may touch a session. */
            ai_response_msg_free(rmsg);
            return 0;
        }
        AiSessionState *src = (AiSessionState *)resp_owner;

        /* A reply for a session that isn't displayed: the thread's own
         * conversation (the send-time copy plus any tool turns and, on a
         * normal end, the reply) becomes the session's, so nothing the
         * thread wrote is lost. When the tool loop stopped at its limit or
         * on a failed rebuild it ends on the tool results instead -- the
         * same as before this conversation was the thread's own. */
        /* A run_command reply (calls handed over: spec decision 16) is taken
         * in both branches: the stored tool turn is the reply, and the
         * displayed session's working copy takes it too, since the thread's
         * conversation is the only one that holds it. Every other reply of
         * the displayed session is stored below, as it always was. */
        const int took_calls = wParam == 2 && rmsg->n_calls > 0;
        if (wParam == 2 && (src != d->active_state || took_calls)) {
            AiConversation *oc = ai_chat_owner_conv(d, src);
            ai_conv_take(oc, &resp_stream->conv);
            if (src != d->active_state) {
                src->valid = 1;
                /* A background reply records its measure too (spec 6.2:
                 * the ratio is per conversation, from its last reply). */
                ai_conv_record_input_ratio(oc, rmsg->input_tokens,
                                           rmsg->sent_estimate);
            }
            /* The turn is still open, so the flush queues nothing until the
             * results are stored; notes that cannot be stored stay queued, in
             * order. */
            if (took_calls) (void)ai_conv_flush_notes(oc, &src->notes);
        }
        /* The displayed session's plain reply is stored again below, from the
         * message text, into the working copy; the thread stored it with its
         * reasoning in its own copy (which is not taken), so carry that across
         * before the stream is released (spec decision 23: DeepSeek reads
         * every turn's reasoning). Freed where the reply is added. */
        AiMessage reply_reasoning;
        memset(&reply_reasoning, 0, sizeof(reply_reasoning));
        if (wParam == 2 && src == d->active_state && !took_calls &&
            rmsg->reply_stored && resp_stream->conv.msg_count > 0 &&
            resp_stream->conv.messages[resp_stream->conv.msg_count - 1].role ==
                AI_ROLE_ASSISTANT)
            ai_msg_move_reasoning(
                &reply_reasoning,
                &resp_stream->conv.messages[resp_stream->conv.msg_count - 1]);

        /* A plain reply that changed settings on the way: its settings turns
         * join the shown conversation too, or a tab switch would redraw the
         * chat without the change and its Undo, and the next request would not
         * know of it. Other tools' turns stay out, as always (a debug log would
         * fill the request). With every turn kept, the reply is stored as the
         * thread stored it, so the words between the rounds stay in place. */
        char *last_turn_text = NULL;
        if (wParam == 2 && src && src == d->active_state && !took_calls) {
            int all_kept = 0;
            const AiConversation *rc = &resp_stream->conv;
            if (ai_conv_keep_tool_turns(&d->conv, rc, AIS_TOOL_CHANGE, &all_kept) > 0 &&
                all_kept && rmsg->reply_stored && rc->msg_count > 0)
                last_turn_text = _strdup(ai_msg_content(&rc->messages[rc->msg_count - 1]));
        }

        /* The done/error message is the thread's last: drop our reference. */
        ai_stream_table_finish(&d->streams, rmsg->stream_id);
        resp_stream = NULL;
        /* The session's current stream has ended, so any tool card it left
         * (the thread's EXPIRED post can fail) is stale: answer and drop it
         * now, so no tool batch outlives its stream or is evicted unanswered
         * by cmd_batch_add below. The slot is gone with the stream, so the
         * rows read "cancelled, not run". */
        if (src) ai_chat_cancel_tool_batches(d, src);

        /* Free per-session stream accumulators */
        if (src) {
            free(src->stream_content);
            src->stream_content = NULL;
            src->stream_content_len = 0;
            free(src->stream_thinking);
            src->stream_thinking = NULL;
            src->stream_thinking_len = 0;
            src->stream_phase = 0;
        }

        /* If this response is for a different session than the one displayed,
         * the thread already committed its result to src->conv. Build a real
         * batch in that (background) session's own set -- there's no live
         * msg_list to post cards into while it isn't displayed, but
         * ai_chat_rebuild_display() replays every batch in the set the moment
         * the user switches to it, same as an active-session reply. */
        if (src != d->active_state) {
            /* A taken run_command turn is answered even when the reply's text
             * could not be copied (post_response_ex): its calls must not stay
             * unanswered (spec decision 25). */
            if (wParam == 2 && src && (rmsg->content || took_calls)) {
                /* In a run_command chat the reply's [EXEC] text is not acted
                 * on: its markers become quoted entries of the batch, or
                 * nothing (spec decision 5). */
                const int inert = rmsg->exec_inert;
                ReplyMarkers mk;
                memset(mk.quoted, 0, sizeof(mk.quoted));
                memset(mk.landed, 0, sizeof(mk.landed));
                int rejected = 0, rejected_long = 0;
                mk.n = rmsg->content
                    ? ai_extract_commands_full(rmsg->content, mk.cmds,
                                               mk.notes, mk.quoted, 16,
                                               &rejected, &rejected_long)
                    : 0;
                const int ncmds = mk.n;
                int nquoted = 0;
                for (int qi = 0; qi < ncmds; qi++)
                    if (mk.quoted[qi]) nquoted++;
                if (inert)
                    for (int qi = 0; qi < ncmds; qi++) mk.quoted[qi] = 1;

                int quoted_msg = -1;   /* the reply the quoted rows belong to */
                if (took_calls) {
                    /* The stored tool turn is this reply: plan its calls and
                     * build the one batch, or answer them. Never a request. */
                    (void)runcmd_reply_take(d, src, 0, &mk, &quoted_msg);
                } else {
                    /* The reply is the last message here, before any NOTE
                     * below is added: reply_msg names it, not conv_mark - 1
                     * (the run log's key, cmd_run_log.h). */
                    const AiMessage *last = src->conv.msg_count > 0
                        ? &src->conv.messages[src->conv.msg_count - 1] : NULL;
                    /* The worker's own add may have failed (out of
                     * memory): it says so in reply_stored, and the
                     * rows then match no turn. Its text is not compared
                     * with the posted one, which joins a tool round's
                     * iterations while the conversation holds the last. */
                    const int reply_msg = cmd_run_reply_index(
                        rmsg->reply_stored, src->conv.msg_count,
                        last && last->role == AI_ROLE_ASSISTANT);
                    quoted_msg = reply_msg;
                    if (ncmds > 0 && !inert)
                        (void)reply_batch_build(d, src, 0, reply_msg, NULL,
                                                &mk, NULL);
                }
                /* The markers shown but not run, for the rebuild this tab
                 * will get (no list to draw into while it is hidden). */
                if (inert) reply_record_quoted(d, src, quoted_msg, &mk);
                /* Notes queued while the stream ran follow the reply (spec
                 * decision 19), after the batch above took its reply's
                 * index. A taken run_command turn is still open: no-op. */
                (void)ai_conv_flush_notes(&src->conv, &src->notes);
                if (inert) {
                    /* One note for every marker of a reply with no
                     * run_command call (spec decision 3); a reply with calls
                     * stores none (decision 7). */
                    const int total = ncmds + rejected + rejected_long;
                    char mnote[256];
                    if (!took_calls &&
                        ai_build_runcmd_marker_note(total, mnote,
                                                    sizeof(mnote)) > 0)
                        (void)ai_chat_owner_add_note(d, src, mnote);
                } else {
                    if (rejected_long > 0) {
                        char lnote[256];
                        snprintf(lnote, sizeof(lnote),
                            "NOTE: %d command(s) were NOT run because they are "
                            "longer than the %d-byte limit for a single EXEC "
                            "block. Do not claim they ran. Break the work into "
                            "smaller steps (write a file a few lines at a time) "
                            "and send them again.", rejected_long, 1023);
                        (void)ai_chat_owner_add_note(d, src, lnote);
                    }
                    if (rejected > 0) {
                        char note[256];
                        snprintf(note, sizeof(note),
                            "NOTE: %d EXEC block(s) were rejected because they "
                            "contained control characters (newline, tab, "
                            "escape, etc.) or bidirectional text formatting "
                            "characters. Put exactly one single-line command "
                            "in each EXEC block.", rejected);
                        (void)ai_chat_owner_add_note(d, src, note);
                    }
                    if (nquoted > 0) {
                        char qnote[256];
                        snprintf(qnote, sizeof(qnote),
                            "NOTE: %d [EXEC] marker(s) were inside a code block "
                            "or inline code and were NOT run. Put each marker on "
                            "its own line, outside any code fence.", nquoted);
                        (void)ai_chat_owner_add_note(d, src, qnote);
                    }
                }
            }
            /* A background stream that ended in an error: no reply follows to
             * flush the notes queued while it ran, so they are stored now
             * (no launch follows), as for the displayed owner
             * below. With a tool call open the flush appends nothing, so no
             * note lands between a tool_use and its results. */
            if (wParam != 2 && src)
                (void)ai_conv_flush_notes(&src->conv, &src->notes);
            if (src) {
                src->busy = 0;
                src->activity_phase = (int)ACTIVITY_IDLE;
            }
            ai_response_msg_free(rmsg);
            return 0;
        }

        KillTimer(hwnd, TIMER_THINKING);
        KillTimer(hwnd, TIMER_HEARTBEAT);
        chat_activity_reset(&d->activity);
        ai_chat_header_invalidate(d);
        if (d->hChatList) {
            chat_listview_set_pulse(d->hChatList, 0);
            chat_listview_invalidate(d->hChatList);
        }
        d->indicator_pos = -1;

        if (wParam == 2) {
            /* Streaming complete — finalize AI item and extract commands */
            char *text = rmsg->content;

            /* Store actual token counts when the API provided them */
            if (rmsg->input_tokens > 0)
                d->actual_input_tokens = rmsg->input_tokens;
            if (rmsg->output_tokens > 0)
                d->actual_output_tokens = rmsg->output_tokens;

            /* The thread committed the assistant message to src->conv.
             * Sync d->conv (the working copy) so it includes the response. */
            /* A taken run_command reply is already in d->conv (its stored
             * tool turn, above): adding the text again would put a plain
             * assistant turn after an unanswered call. */
            const int added_here = !took_calls && text &&
                ai_conv_add(&d->conv, AI_ROLE_ASSISTANT,
                            last_turn_text ? last_turn_text : text) == 0;
            free(last_turn_text);
            if (added_here)
                ai_msg_move_reasoning(&d->conv.messages[d->conv.msg_count - 1],
                                      &reply_reasoning);
            ai_msg_free(&reply_reasoning);   /* what was not moved */
            const int reply_stored = took_calls || added_here;
            /* The send marker's measure: what the provider counted against what
             * we estimated for the same request (ai_send_window_advance). */
            ai_conv_record_input_ratio(&d->conv, rmsg->input_tokens,
                                       rmsg->sent_estimate);
            /* The reply's index, taken now: the NOTEs added below make
             * conv_mark - 1 a user turn, and the run log keys a batch to
             * the reply that produced it (cmd_run_log.h). When the reply was
             * not stored (out of memory) the last message is an older turn:
             * -1, so the batch's rows match no turn. */
            const int reply_msg = cmd_run_reply_index(
                reply_stored, d->conv.msg_count,
                d->conv.msg_count > 0 &&
                    d->conv.messages[d->conv.msg_count - 1].role ==
                        AI_ROLE_ASSISTANT);

            /* Save thinking for this assistant message in history: the last
             * message, or after a take the last assistant turn (the tool
             * turn that carries the calls). */
            int think_idx = d->conv.msg_count - 1;
            if (took_calls)
                while (think_idx >= 0 &&
                       d->conv.messages[think_idx].role != AI_ROLE_ASSISTANT)
                    think_idx--;
            if (d->stream_thinking_len > 0 && think_idx >= 0) {
                int idx = think_idx;
                (void)ai_chat_thinking_set(d, idx, d->stream_thinking);
            }
            d->stream_thinking[0] = '\0';
            d->stream_thinking_len = 0;

            /* Extract commands from the full accumulated content */
            /* In a run_command chat (the stream's exec_inert) the reply's
             * [EXEC] text is not acted on: every marker is shown but never
             * run, as a quoted entry of the batch or a "quoted, not run" row
             * (spec decision 5). */
            const int inert = rmsg->exec_inert;
            ReplyMarkers mk;
            memset(mk.quoted, 0, sizeof(mk.quoted));
            memset(mk.landed, 0, sizeof(mk.landed));
            int rejected = 0, rejected_long = 0;
            mk.n = text ? ai_extract_commands_full(text, mk.cmds, mk.notes,
                                                   mk.quoted, 16, &rejected,
                                                   &rejected_long) : 0;
            const int ncmds = mk.n;
            int nquoted = 0;
            for (int qi = 0; qi < ncmds; qi++)
                if (mk.quoted[qi]) nquoted++;
            if (inert)
                for (int qi = 0; qi < ncmds; qi++) mk.quoted[qi] = 1;

            /* Finalize the AI item text.  When commands were found, show
             * only the pre-command portion — the summary/analysis after
             * [/EXEC] is speculative (commands haven't run yet) and will
             * be regenerated by the continue-message flow after execution. */
            if (d->stream_ai_item && text) {
                if (ncmds > 0) {
                    char pre_text[AI_MSG_MAX];
                    ai_response_split(text, pre_text, sizeof(pre_text),
                                      NULL, 0);
                    chat_msg_set_text(d->stream_ai_item, pre_text);
                } else {
                    chat_msg_set_text(d->stream_ai_item, text);
                }
                if (think_idx >= 0 && think_idx < d->thinking_cap &&
                    d->thinking_history[think_idx])
                    chat_msg_set_thinking(d->stream_ai_item,
                        d->thinking_history[think_idx]);
                d->stream_ai_item->u.ai.thinking_complete = 1;
            }
            d->stream_ai_item = NULL;
            d->stream_display_start = -1;
            d->stream_phase = 0;

            /* Notes queued while the stream ran follow the reply (spec
             * decision 19). A taken run_command turn is still open: no-op. */
            (void)ai_conv_flush_notes(&d->conv, &src->notes);

            /* C1: tell both the user and the model when one or more
             * [EXEC] blocks were dropped for containing control
             * characters (a newline is the classic way to smuggle a
             * second, unclassified command past the approval card). */
            /* An EXEC block too long for ApprovalEntry.command used to be
             * truncated mid-argument and run anyway (a printf losing its
             * closing quote left the shell on its continuation prompt).
             * It is skipped now -- no card, no queue entry -- and both the
             * user and the model are told, with the limit, so the model can
             * break the work into smaller steps. */
            if (rejected_long > 0) {
                char status_text[160];
                snprintf(status_text, sizeof(status_text),
                    "[%d command(s) not run: over the %d-byte limit; ask for "
                    "them in smaller steps]", rejected_long, 1023);
                chat_msg_append(&d->msg_list, CHAT_ITEM_STATUS, status_text);
                if (d->hChatList) chat_listview_invalidate(d->hChatList);

                char long_note[256];
                snprintf(long_note, sizeof(long_note),
                    "NOTE: %d command(s) were NOT run because they are longer "
                    "than the %d-byte limit for a single EXEC block. Do not "
                    "claim they ran. Break the work into smaller steps (write "
                    "a file a few lines at a time) and send them again.",
                    rejected_long, 1023);
                if (!inert)
                    (void)ai_chat_owner_add_note(d, src, long_note);
            }

            if (rejected > 0) {
                char status_text[160];
                snprintf(status_text, sizeof(status_text),
                    "[%d command(s) rejected: control characters inside "
                    "an EXEC block]", rejected);
                chat_msg_append(&d->msg_list, CHAT_ITEM_STATUS, status_text);
                if (d->hChatList) chat_listview_invalidate(d->hChatList);

                char rej_note[256];
                snprintf(rej_note, sizeof(rej_note),
                    "NOTE: %d EXEC block(s) were rejected because they "
                    "contained control characters (newline, tab, escape, "
                    "etc.) or bidirectional text formatting characters. "
                    "Put exactly one single-line command in each EXEC "
                    "block.", rejected);
                if (!inert)
                    (void)ai_chat_owner_add_note(d, src, rej_note);
            }

            /* A marker the model wrote inside a code block or inline code
             * is shown on the card as "quoted, not run" and never runs.
             * The model is told too, so it does not claim the command ran
             * and puts its next marker outside the fence. */
            if (nquoted > 0 && !inert) {
                char quote_note[256];
                snprintf(quote_note, sizeof(quote_note),
                    "NOTE: %d [EXEC] marker(s) were inside a code block or "
                    "inline code and were NOT run. Put each marker on its "
                    "own line, outside any code fence.", nquoted);
                (void)ai_chat_owner_add_note(d, src, quote_note);
            }

            /* One note for every marker of a reply with no run_command call
             * (spec decision 3); a reply with calls stores none (decision 7). */
            if (inert && !took_calls) {
                char mnote[256];
                if (ai_build_runcmd_marker_note(ncmds + rejected + rejected_long,
                                                mnote, sizeof(mnote)) > 0)
                    (void)ai_chat_owner_add_note(d, src, mnote);
            }

            /* Pending command batches: earlier cards are never touched by
             * a new reply -- each reply that yields commands gets its own
             * batch and its own card (see docs/superpowers/specs/
             * 2026-09-09-pending-command-batches.md). No settle-all here. */

            CmdBatch *batch = NULL;
            int quoted_msg = reply_msg;   /* the reply the quoted rows belong to */
            if (took_calls) {
                /* The calls are the stored tool turn's, planned and answered
                 * or batched here; nothing starts a request of its own. */
                batch = runcmd_reply_take(d, src, 1, &mk, &quoted_msg);
            } else if (ncmds > 0 && !inert && d->active_state) {
                batch = reply_batch_build(d, d->active_state, 1, reply_msg,
                                          NULL, &mk, NULL);
                if (batch) {
                    /* Tell the AI which commands (if any) were blocked by
                     * the read-only policy -- classified straight from the
                     * queue, which is the single source of truth for
                     * write/critical classification (cmd_classify, via
                     * chat_approval_add). */
                    int nblocked = 0;
                    for (int qi = 0; qi < batch->q.count; qi++)
                        if (batch->q.entries[qi].status == APPROVE_BLOCKED &&
                            !batch->q.entries[qi].quoted)
                            nblocked++;
                    if (nblocked > 0) {
                        char list[1536];
                        size_t lp = 0;
                        list[0] = '\0';
                        for (int qi = 0; qi < batch->q.count; qi++) {
                            if (batch->q.entries[qi].status == APPROVE_BLOCKED &&
                                !batch->q.entries[qi].quoted) {
                                if (!str_append_fmt(list, sizeof(list), &lp,
                                        "  - %s\n", batch->q.entries[qi].command))
                                    break;
                            }
                        }
                        char bmsg[2048];
                        if (ai_build_policy_blocked_note(list, bmsg, sizeof(bmsg)) > 0) {
                            (void)ai_chat_owner_add_note(d, d->active_state,
                                                         bmsg);
                        }
                    }
                }
            }

            /* A marker that landed in no batch (a reply with no run_command
             * call, one answered without a batch, or an entry the queue
             * refused) is a status row, never a card: a quoted-only batch
             * never settles and would fill the set (spec decision 3). */
            if (inert) {
                reply_quoted_rows(d, &mk);
                reply_record_quoted(d, src, quoted_msg, &mk);
            }

            if (batch) {
                if (!chat_approval_needs_user(&batch->q)) {
                    /* Auto-approve already decided all commands --
                     * skip approval UI and execute immediately */
                    int ci2 = 0;
                    ChatMsgItem *it = d->msg_list.head;
                    while (it) {
                        if (it->type == CHAT_ITEM_COMMAND &&
                            !it->u.cmd.settled &&
                            it->u.cmd.batch == batch->id) {
                            if (batch->q.entries[ci2].status == APPROVE_APPROVED)
                                it->u.cmd.approved = 1;
                            ci2++;
                        }
                        it = it->next;
                    }
                    /* Every entry was decided by policy alone -- settle
                     * the batch immediately so its rows show "queued"/
                     * "running"/"ran" instead of sitting on the pending
                     * card's un-settled styling while it runs. */
                    const int settled_id = batch->id;   /* the settle may free it */
                    ai_chat_settle_batch_if_done(d, batch);
                    /* Let the dispatcher send the approved commands one
                     * at a time, only once the terminal is at a prompt. */
                    ai_chat_dispatch_start(d, settled_id);
                } else {
                    /* Leave the card pending and reset its container's
                     * scroll -- it stays interactive for the life of
                     * the session (rule 5). */
                    if (d->hChatList)
                        chat_listview_reset_cmd_expand(d->hChatList);
                    /* A card waits for the user: a conversation announces it
                     * (a run_command batch is a command card too). */
                    ai_chat_voice_card_posted(d, NULL);
                }
                ai_chat_relayout(d);
                /* A reply finishing is not a user action: only move
                 * the caret to the input if the focus is already
                 * somewhere in this panel. Never take it from the
                 * terminal while the user is typing there. */
                {
                    HWND f = GetFocus();
                    if (f && (f == hwnd || IsChild(hwnd, f)))
                        SetFocus(d->hInput);
                }
            }

            /* Following the finished reply/approval card into view (if the
             * user hasn't scrolled away) is now automatic via stick-to-
             * bottom in recalc_layout. */
            if (d->hChatList) chat_listview_invalidate(d->hChatList);

            ai_response_msg_free(rmsg);
            ai_chat_update_context_bar(d);
        } else {
            /* Error */
            char *text = rmsg->content;
            d->stream_phase = 0;
            /* A failed reply stays in the list with whatever reasoning
             * arrived; it counts as finished, or its Thinking row would
             * stay "streaming" (extended under Automatic) for good. */
            if (d->stream_ai_item) {
                d->stream_ai_item->u.ai.thinking_complete = 1;
                d->stream_ai_item->dirty = 1;
            }
            d->stream_ai_item = NULL;
            if (src) src->last_turn_error = 1;   /* a conversation says so, not the stale reply */
            if (text) {
                chat_msg_append(&d->msg_list, CHAT_ITEM_STATUS,
                                text);
                if (d->hChatList) chat_listview_invalidate(d->hChatList);
            }
            ai_response_msg_free(rmsg);
            /* The stream ended in an error, so no reply follows to flush the
             * notes queued while it ran: they go out now, before the next
             * typed message, as they did when they sat in the conversation.
             * No launch follows. The displayed owner's; a
             * background owner's error is flushed in the block above that
             * returns early. A note that does not fit, or an open tool call,
             * keeps them queued. */
            if (src)
                (void)ai_conv_flush_notes(ai_chat_owner_conv(d, src),
                                          &src->notes);
        }

        if (src) src->busy = 0;
        /* Restore Send button from Stop */
        if (d->hSendBtn) {
            SetWindowText(d->hSendBtn, ">");
            InvalidateRect(d->hSendBtn, NULL, TRUE);
        }
        /* This reply is done (whether it was the original request or a
         * batch's continue message) -- if another batch has approved
         * commands still waiting to run, start it now (rule 3's "queued,
         * runs next"). No-op if the dispatcher is already busy or another
         * stream is in flight. */
        if (src == d->active_state) {
            ai_chat_maybe_start_next_batch(d);
            ai_chat_voice_turn_check(d);   /* after the possible relaunch */
        }
        return 0;
    }

    case WM_TIMER:
        if (!d) return 0;
        if (wParam == TIMER_CMD_QUEUE) {
            ai_chat_dispatch_tick(d);
        } else if (wParam == TIMER_MOTION || wParam == TIMER_VOICE_STATUS) {
            ai_chat_voice_timer(d, wParam);
        } else if (wParam == TIMER_STREAM_REAP) {
            /* A reply whose thread ended without its final message getting
             * through (out of memory, or the post failed) would leave its
             * session busy for ever: end it here as if Stop were pressed. */
            void *lost;
            while ((lost = ai_stream_table_lost_owner(&d->streams)) != NULL) {
                if (lost == (void *)d->active_state) {
                    ai_chat_cancel_active_stream_why(d, AI_REPLY_LOST);
                    chat_msg_append(&d->msg_list, CHAT_ITEM_STATUS,
                                    AI_LOST_STATUS_TEXT);
                    if (d->hChatList) chat_listview_invalidate(d->hChatList);
                } else {
                    ai_chat_abort_session_stream(d, (AiSessionState *)lost);
                }
            }
            if (d->streams.count == 0)
                KillTimer(hwnd, TIMER_STREAM_REAP);
        } else if (wParam == TIMER_HEARTBEAT) {
            /* Activity monitor heartbeat: tick health + toggle pulse */
            float now = (float)GetTickCount() / 1000.0f;
            chat_activity_tick(&d->activity, now);
            d->pulse_toggle = !d->pulse_toggle;

            /* Tick thinking elapsed time on the streaming AI item */
            if (d->stream_ai_item && d->stream_phase == 1
                && d->stream_ai_item->u.ai.thinking_text) {
                d->stream_ai_item->u.ai.thinking_elapsed += 1.0f;
                d->stream_ai_item->dirty = 1;
            }

            if (d->hChatList) {
                chat_listview_set_pulse(d->hChatList, d->pulse_toggle);
                InvalidateRect(d->hChatList, NULL, FALSE);
            }
            /* Also repaint header area for the header bar indicator */
            ai_chat_header_invalidate(d);
        } else if (wParam == TIMER_SCROLL_SYNC) {
            /* ChatListView handles its own scroll; only sync input */
            ai_chat_input_sync_scroll(d);
        }
        return 0;

    case WM_VSCROLL:
        if (d && d->hDisplayScrollbar &&
            (HWND)lParam == d->hDisplayScrollbar) {
            /* ChatListView handles its own scroll; forward WM_VSCROLL */
            if (d->hChatList)
                SendMessage(d->hChatList, WM_VSCROLL, wParam, 0);
            return 0;
        }
        if (d && d->hInputScrollbar &&
            (HWND)lParam == d->hInputScrollbar) {
            WORD code = LOWORD(wParam);
            int first = (int)SendMessage(d->hInput,
                            EM_GETFIRSTVISIBLELINE, 0, 0);
            int delta = 0;
            int vis = ai_chat_input_visible(d);
            switch (code) {
            case SB_LINEUP:    delta = -1;   break;
            case SB_LINEDOWN:  delta =  1;   break;
            case SB_PAGEUP:    delta = -vis; break;
            case SB_PAGEDOWN:  delta =  vis; break;
            case SB_THUMBTRACK:
            case SB_THUMBPOSITION:
                delta = edit_scroll_line_delta(
                    csb_get_trackpos(d->hInputScrollbar), first);
                break;
            case SB_TOP:    delta = -first;  break;
            case SB_BOTTOM: delta =  99999;  break;
            }
            if (delta != 0) ai_chat_input_scroll_to(d, first + delta);
            ai_chat_input_sync_scroll(d);
            return 0;
        }
        break;

    case WM_KEYDOWN: {
        /* Ctrl+0 resets the chat zoom; the main window's other chords (tabs,
         * fullscreen, the panel toggle, Mark Issue) go on to it
         * (panel_main_window). The input box and the list send their chords
         * here. */
        const MainChord mc = main_chord_now(wParam);
        if (mc == MCHORD_ZOOM_RESET) {
            if (d) ai_chat_zoom_to(d, zoom_reset_size(1));
            return 0;
        }
        if (main_chord_forwarded_from_panel(mc)) {
            /* Sent as WM_APP_MAIN_CHORD, not as the key: the main window runs
             * the action and nothing else. Swallowed while it is disabled
             * (a modal is up over a floating panel). */
            main_chord_forward(hwnd, mc, lParam);
            return 0;
        }
        if (d && (GetKeyState(VK_CONTROL) & 0x8000)) {
            if (wParam == VK_OEM_PLUS || wParam == (WPARAM)'=') {
                ai_chat_apply_zoom(d, 1);
                return 0;
            }
            if (wParam == VK_OEM_MINUS || wParam == (WPARAM)'-') {
                ai_chat_apply_zoom(d, -1);
                return 0;
            }
        }
        break;
    }

    case WM_MOUSEWHEEL:
        if (d) {
            int zdelta = GET_WHEEL_DELTA_WPARAM(wParam);
            /* Ctrl+Scroll zooms the font */
            if (GetKeyState(VK_CONTROL) & 0x8000) {
                ai_chat_apply_zoom(d, zdelta > 0 ? 1 : -1);
                return 0;
            }
            /* Over the message box's scrollbar the wheel is the box's. */
            POINT wpt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            if (d->hInput && d->hInputScrollbar &&
                WindowFromPoint(wpt) == d->hInputScrollbar)
                return SendMessage(d->hInput, WM_MOUSEWHEEL, wParam, lParam);
            /* Forward wheel to ChatListView if it exists */
            if (d->hChatList)
                return SendMessage(d->hChatList, WM_MOUSEWHEEL,
                                   wParam, lParam);
        }
        break;

    case WM_PAINT:
        if (d && d->theme) {
            /* The header's status and the status line are painted
             * elements (not child windows), so they need repainting on
             * every WM_PAINT regardless of activity; the activity dot +
             * one-word status inside ai_chat_paint_header() is the only piece
             * that's conditional on d->activity.phase. */
            PAINTSTRUCT ps;
            ai_chat_header_sync(d); /* the status tip follows the status */
            HDC target = BeginPaint(hwnd, &ps);
            /* Background and all in one step: an erase first would show. */
            NsPaintBuf buf;
            panel_paint(d, ns_buf_begin(&buf, target, &ps.rcPaint), &ps.rcPaint);
            ns_buf_end(&buf);
            EndPaint(hwnd, &ps);
            return 0;
        }
        break;

    case WM_PRINTCLIENT:   /* WM_PRINT: into the caller's DC */
        if (d && d->theme) {
            RECT all;
            GetClientRect(hwnd, &all);
            panel_paint(d, (HDC)wParam, &all);
            return 0;
        }
        break;

    case WM_ERASEBKGND:
        if (d && d->theme) return 1;   /* WM_PAINT fills the background */
        break;

    case WM_DRAWITEM:
        if (d && d->theme) {
            /* Each key clears its corners before it is drawn: off screen, or
             * a key that repaints often (the microphone's pulse) flickers. */
            DRAWITEMSTRUCT item = *(const DRAWITEMSTRUCT *)lParam;
            LPDRAWITEMSTRUCT dis = &item;
            NsPaintBuf buf;
            item.hDC = ns_buf_begin(&buf, item.hDC, &item.rcItem);
            if ((int)dis->CtlID == IDC_CHAT_SEND) {
                /* Send: an up arrow on a raised key like the panel's others.
                 * Stop: a tactile icon key on the chat's own stop colour
                 * (ns_key_surface_from), the white glyph kept wherever white
                 * reaches 3:1 on the face (NS_KEY_KIND_ICON). The window is
                 * ns_key_depth taller than it is wide, so the face is square;
                 * pressed comes from ODS_SELECTED, hover from the
                 * themed_button subclass. */
                {
                    HDC hdc = dis->hDC;
                    RECT rc = dis->rcItem;
                    wchar_t btn_text[64];
                    GetWindowTextW(dis->hwndItem, btn_text, 64);
                    int is_stop = (btn_text[0] == 0x25A0); /* ■ */
                    /* Choose the face by BUSY state so it stays in sync with
                     * the button label even if the caller forgets to refresh
                     * the text. */
                    int busy = ACTIVE_BUSY(d) || is_stop;
                    const ThemeTokens *tok = ns_tokens();

                    themed_button_track_hover(dis->hwndItem);
                    NsKeyState ks = (dis->itemState & ODS_DISABLED) ? NS_KEY_DISABLED
                        : (dis->itemState & ODS_SELECTED) ? NS_KEY_PRESSED
                        : themed_button_is_hot(dis->hwndItem) ? NS_KEY_HOVER
                                                              : NS_KEY_REST;
                    int focused = ((dis->itemState & ODS_FOCUS) &&
                                   !(dis->itemState & ODS_NOFOCUSRECT)) ? 1 : 0;

                    /* The key is seeded from what is behind it. */
                    HBRUSH hBgBr = CreateSolidBrush(theme_cr(d->theme->bg_primary));
                    FillRect(hdc, &rc, hBgBr);
                    DeleteObject(hBgBr);

                    if (busy) {
                        ThemeSurface surf;
                        ns_key_surface_from(d->theme->chat.stop_btn, tok, &surf);
                        ns_draw_icon_key(hdc, &rc, tok, &surf, NS_KEY_KIND_ICON,
                                         d->theme->bg_primary, ks, focused,
                                         NS_ICON_STOP, rc.right - rc.left, d->dpi);
                    } else {
                        ns_draw_icon_key(hdc, &rc, tok, &tok->raised, NS_KEY_KIND_TEXT,
                                         d->theme->bg_primary, ks, focused,
                                         NS_ICON_ARROW_UP,
                                         ns_scale(SZ_SEND_ICON, d->dpi), d->dpi);
                    }
                }
            } else if ((int)dis->CtlID == IDC_CHAT_MIC) {
                ai_chat_voice_draw_mic(d, dis);
            } else if ((int)dis->CtlID == IDC_CHAT_SAVE) {
                ai_chat_draw_header_icon_button(dis, d->theme, d->dpi, NS_ICON_SAVE);
            } else if ((int)dis->CtlID == IDC_CHAT_UNDOCK) {
                ai_chat_draw_header_icon_button(dis, d->theme, d->dpi,
                    d->docked ? NS_ICON_UNDOCK : NS_ICON_DOCK);
            } else if ((int)dis->CtlID == IDC_CHAT_NEWCHAT) {
                ai_chat_draw_header_icon_button(dis, d->theme, d->dpi, NS_ICON_NEW_CHAT);
            }
            /* Old IDC_CHAT_ALLOW / IDC_CHAT_DENY draw code removed —
             * approval buttons are now inline in chat_listview. The
             * owner-drawn Permit Write / Auto Approve "tab" buttons are
             * gone too -- the one policy control replaced both, painted in
             * the status line (WM_PAINT / ai_chat_status_hit()). */
            ns_buf_end(&buf);
            return TRUE;
        }
        break;

    case WM_CTLCOLOREDIT:
        if (d && d->theme) {
            SetTextColor((HDC)wParam, theme_cr(d->theme->text_main));
            SetBkColor((HDC)wParam, theme_cr(d->theme->bg_secondary));
            return (LRESULT)d->hBrBgSecondary;
        }
        break;

    case WM_CTLCOLORSTATIC:
        if (d && d->theme) {
            SetTextColor((HDC)wParam, theme_cr(d->theme->text_main));
            SetBkColor((HDC)wParam, theme_cr(d->theme->bg_primary));
            return (LRESULT)d->hBrBgPrimary;
        }
        break;

    case WM_DESTROY:
        if (d) {
            /* Abort and orphan every reply in flight -- the active session's
             * and any background tab's -- and put those sessions back to
             * idle: the threads free their own streams, and a panel built
             * later starts with no stale busy flag. (Docking and undocking
             * move the panel, ai_chat_set_docked(), and never come here.)
             *
             * A table entry can have a NULL owner (defensive: nothing
             * today launches a stream with d->active_state NULL, but
             * nothing guarantees it never will). ai_chat_abort_session_stream()
             * no-ops on a NULL state without touching the table at all, so
             * looping on d->streams.count while resolving owner-at-slot-0
             * would spin forever the moment slot 0 held one: remove such
             * an entry directly instead of routing it through
             * ai_chat_abort_session_stream() (there is no session to update
             * anyway). Either branch always shrinks the table by at least
             * one entry, so the loop always terminates. */
            while (d->streams.count > 0) {
                AiSessionState *owner =
                    (AiSessionState *)ai_stream_table_owner_at(&d->streams, 0);
                if (owner)
                    ai_chat_abort_session_stream(d, owner);
                else
                    ai_stream_table_abort_owner(&d->streams, NULL);
            }
            ai_stream_table_abort_all(&d->streams);   /* nothing left; belt and braces */
            if (d->active_state) d->active_state->busy = 0;
            ai_chat_drain_stream_messages(hwnd);

            KillTimer(hwnd, TIMER_SCROLL_SYNC);
            KillTimer(hwnd, TIMER_HEARTBEAT);
            KillTimer(hwnd, TIMER_CMD_QUEUE);
            KillTimer(hwnd, TIMER_STREAM_REAP);
            ai_chat_voice_on_destroy(d);   /* kills TIMER_MOTION and TIMER_VOICE_STATUS */
            /* A command still running when the panel closes ends with its
             * cause, an [EXEC] batch as well as a run_command batch: its rows
             * are recorded in the session's run log, so in a panel built later
             * over the same session none reads "running" for good. Before the
             * save-back take below: a
             * run_command batch stores its results in the working copy. */
            ai_chat_dispatch_cancel(d, NULL, 0,
                runcmd_path_plan(RUNCMD_PATH_PANEL_CLOSED).cause);
            d->dispatch.active = 0;
            /* Save conversation back to session before cleanup */
            if (d->active_state) {
                ai_conv_take(&d->active_state->conv, &d->conv);
                d->active_state->valid = 1;
            }
            ai_conv_reset(&d->conv);   /* no session: nothing may leak */
            ai_chat_thinking_history_clear(d);
            ai_attachment_free(&d->pending_attachment);
            chat_msg_list_clear(&d->msg_list);
            d->stream_ai_item = NULL;
            /* d->hFont comes from the ns_font cache — owned there, not here. */
            if (d->hSmallFont) DeleteObject(d->hSmallFont);
            if (d->hChatFont) DeleteObject(d->hChatFont);
            if (d->hBoldFont) DeleteObject(d->hBoldFont);
            if (d->hMonoFont) DeleteObject(d->hMonoFont);
            if (d->hTooltip) DestroyWindow(d->hTooltip);
            if (d->hBrBgPrimary)   DeleteObject(d->hBrBgPrimary);
            if (d->hBrBgSecondary) DeleteObject(d->hBrBgSecondary);
            GdiplusShutdown(d->gdip_token);
            free(d->ctx_term);
            free(d->ctx_prompt);
            free(d);
            SetWindowLongPtr(hwnd, GWLP_USERDATA, (LONG_PTR)NULL);
        }
        return 0;

    case WM_ACTIVATEAPP:
    case WM_ENABLE:
        /* Losing activation, or a modal dialog disabling the (undocked)
         * panel, ends a push-to-talk recording. */
        if (!wParam) voice_on_deactivate();
        if (msg == WM_ACTIVATEAPP) voice_on_activateapp(wParam != 0);
        /* a conversation pauses or resumes; the resume is posted, as the main window's is, so
         * the code after the dialog runs first */
        if (msg == WM_ENABLE && wParam) PostMessage(hwnd, WM_VOICE_ACTIVATION, 0, 0);
        else voice_on_activation();
        break;

    case WM_VOICE_ACTIVATION:
        voice_on_activation();
        return 0;

    case WM_CLOSE:
        if (d && d->docked) {
            /* Docked: ask parent to close the panel (preserves state) */
            SendMessage(GetParent(hwnd), WM_COMMAND,
                        MAKEWPARAM(IDM_VIEW_AI_CHAT, 0), 0);
            return 0;
        }
        DestroyWindow(hwnd);
        return 0;
    }

    return DefWindowProc(hwnd, msg, wParam, lParam);
}

void ai_chat_init(HINSTANCE hInstance)
{
    /* Load RichEdit control library (still needed for input field).
     * LoadLibraryExW + LOAD_LIBRARY_SEARCH_SYSTEM32 (DLL search-order
     * hardening): search System32 only, never the exe's own directory or
     * the current directory, so a same-named DLL planted in either can't be
     * loaded instead of the real one. */
    dll_record_note("Riched20.dll");
    LoadLibraryExW(L"Riched20.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    dll_record_note("Msftedit.dll");
    LoadLibraryExW(L"Msftedit.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);

    /* Register the ChatListView window class */
    chat_listview_register(hInstance);

    WNDCLASSEX wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize        = sizeof(WNDCLASSEX);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = AiChatWndProc;
    wc.hInstance     = hInstance;
    wc.hCursor       = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = NULL;
    wc.lpszClassName = AI_CHAT_CLASS;
    RegisterClassEx(&wc);
}

/* The window title: "AI Assist - <session name>" (just "AI Assist" with no
 * name). Only the undocked window shows it; set it as Unicode, since the
 * window class is ANSI and a profile name may not be ASCII. */
static void ai_chat_set_window_title(AiChatData *d)
{
    if (!d || !d->hwnd) return;
    char title[300];
    wchar_t wtitle[300];
    ai_window_title(d->session_name, title, sizeof(title));
    if (MultiByteToWideChar(CP_UTF8, 0, title, -1, wtitle, 300) > 0)
        DefWindowProcW(d->hwnd, WM_SETTEXT, 0, (LPARAM)wtitle);
}

HWND ai_chat_show(HWND parent, const char *api_key, const char *provider,
                  const char *custom_url, const char *custom_model,
                  int paste_delay_ms, const char *font_name,
                  const char *ai_font,
                  const char *colour_scheme,
                  const char *session_notes, const char *system_notes,
                  AiSessionState *initial_state,
                  const char *session_name,
                  int docked)
{
    AiChatData *d = (AiChatData *)calloc(1, sizeof(AiChatData));
    if (!d) return NULL;

    d->session_gen = ai_chat_next_gen();   /* never reused in this process: a */
    d->conv_gen = ai_chat_next_gen();      /* redock cannot revive an old binding */
    d->indicator_pos = -1;
    d->policy_pulse_level = -1;
    d->stream_display_start = -1;
    d->forced_state = -1;
    d->paste_delay_ms = paste_delay_ms;
    d->context_lines = AI_CONTEXT_LINES_DEFAULT;
    d->tool_timeout_sec = AI_TOOL_TIMEOUT_SEC_DEFAULT;
    d->tool_auto_rounds = AI_TOOL_ROUNDS_DEFAULT;
    if (font_name && font_name[0])
        strncpy(d->font_name, font_name, sizeof(d->font_name) - 1);
    else
        strncpy(d->font_name, APP_FONT_DEFAULT, sizeof(d->font_name) - 1);
    if (ai_font && ai_font[0])
        strncpy(d->ai_font_name, ai_font, sizeof(d->ai_font_name) - 1);
    else
        strncpy(d->ai_font_name, APP_FONT_AI_DEFAULT, sizeof(d->ai_font_name) - 1);

    /* Theme lookup */
    {
        int idx = ui_theme_find(colour_scheme ? colour_scheme : "");
        d->theme = ui_theme_get(idx);
        d->hBrBgPrimary   = CreateSolidBrush(theme_cr(d->theme->bg_primary));
        d->hBrBgSecondary = CreateSolidBrush(theme_cr(d->theme->bg_secondary));
    }

    if (api_key)
        strncpy(d->api_key, api_key, sizeof(d->api_key) - 1);
    if (provider)
        strncpy(d->provider, provider, sizeof(d->provider) - 1);
    if (custom_url)
        strncpy(d->custom_url, custom_url, sizeof(d->custom_url) - 1);
    if (custom_model)
        strncpy(d->custom_model, custom_model, sizeof(d->custom_model) - 1);

    /* Initialize conversation with user-selected model (if set),
     * otherwise fall back to provider default */
    const char *model = (custom_model && custom_model[0])
                        ? custom_model : ai_provider_model(provider);
    ai_conv_init(&d->conv, model ? model : "deepseek-chat");
    d->context_limit = ai_model_context_limit(model ? model : "deepseek-chat");

    /* Load existing conversation from session state if available */
    d->active_state = initial_state;
    if (initial_state && initial_state->valid) {
        ai_conv_take(&d->conv, &initial_state->conv);
    }

    if (session_notes)
        strncpy(d->session_notes, session_notes, sizeof(d->session_notes) - 1);
    if (system_notes)
        strncpy(d->system_notes, system_notes, sizeof(d->system_notes) - 1);
    if (session_name)
        strncpy(d->session_name, session_name, sizeof(d->session_name) - 1);

    d->docked = docked;

    /* Scale window size for DPI */
    int pdpi = get_window_dpi(parent);

    DWORD style = docked
        ? (WS_CHILD | WS_CLIPCHILDREN)       /* hidden until first resize */
        : (WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN | WS_VISIBLE);

    HWND hwnd = CreateWindowEx(
        0, AI_CHAT_CLASS, "AI Assist",
        style,
        docked ? 0 : CW_USEDEFAULT,
        docked ? 0 : CW_USEDEFAULT,
        docked ? 1 : ns_scale(500, pdpi),
        docked ? 1 : ns_scale(600, pdpi),
        parent, NULL, GetModuleHandle(NULL), d);

    if (!hwnd) {
        /* No panel: the session keeps its conversation. (WM_CREATE never
         * fails, so a NULL here means it never ran and nothing else was
         * set up.) */
        if (initial_state && initial_state->valid)
            ai_conv_take(&initial_state->conv, &d->conv);
        ai_conv_reset(&d->conv);
        free(d);
    } else {
        ai_chat_set_window_title(d);
    }

    return hwnd;
}

void ai_chat_set_session(HWND hwnd, Terminal *term, SessionIo *io)
{
    if (!hwnd) return;
    AiChatData *d = (AiChatData *)(LONG_PTR)GetWindowLongPtr(hwnd, GWLP_USERDATA);
    if (!d) return;
    /* The terminal that was stamped may be about to stop being the active
     * one (a disconnect passes NULL while it still exists): seal it first. */
    if (term != d->active_term) ai_chat_origin_seal(d);
    d->active_term = term;
    d->active_io = io;
    if (io) d->session_end_row_posted = 0;
    d->last_snapshot_len = 0;   /* the old terminal's snapshot is not this one's */
    /* What was approved for the connection that just ended is over. With a batch
     * running the dispatcher's next tick sees the change and ends them all. */
    if (!d->dispatch.active) ai_chat_end_lapsed_batches(d);
    ai_chat_update_panel_state(d);
}

void ai_chat_set_shell_name(HWND hwnd, const char *shell_name)
{
    if (!hwnd) return;
    AiChatData *d = (AiChatData *)(LONG_PTR)GetWindowLongPtr(hwnd, GWLP_USERDATA);
    if (!d) return;
    (void)snprintf(d->shell_name, sizeof(d->shell_name), "%s",
                   shell_name ? shell_name : "");
}

void ai_chat_force_state(HWND hwnd, int state_id)
{
    if (!hwnd || !IsWindow(hwnd)) return;
    AiChatData *d = (AiChatData *)(LONG_PTR)GetWindowLongPtr(hwnd, GWLP_USERDATA);
    if (!d) return;
    d->forced_state = state_id;
    ai_chat_update_panel_state(d);
}

void ai_chat_update_key(HWND hwnd, const char *api_key, const char *provider,
                        const char *custom_url, const char *custom_model)
{
    if (!hwnd) return;
    AiChatData *d = (AiChatData *)(LONG_PTR)GetWindowLongPtr(hwnd, GWLP_USERDATA);
    if (!d) return;

    if (api_key)
        snprintf(d->api_key, sizeof(d->api_key), "%s", api_key);
    if (custom_url)
        snprintf(d->custom_url, sizeof(d->custom_url), "%s", custom_url);
    if (custom_model)
        snprintf(d->custom_model, sizeof(d->custom_model), "%s", custom_model);
    if (provider) {
        snprintf(d->provider, sizeof(d->provider), "%s", provider);
        const char *model = (custom_model && custom_model[0])
                            ? custom_model : ai_provider_model(provider);
        if (model)
            snprintf(d->conv.model, sizeof(d->conv.model), "%s", model);
    }

    /* Update model name on chat listview */
    if (d->hChatList)
        chat_listview_set_model(d->hChatList, d->conv.model);

    ai_chat_update_panel_state(d);
}

void ai_chat_update_tools(HWND hwnd, int settings_tool_enabled)
{
    if (!hwnd || !IsWindow(hwnd)) return;
    AiChatData *d = (AiChatData *)(LONG_PTR)GetWindowLongPtr(hwnd, GWLP_USERDATA);
    if (!d) return;
    ai_chat_register_tools(d, settings_tool_enabled);
}

void ai_chat_set_settings_host(HWND hwnd, const AiSettingsHost *host)
{
    if (!hwnd || !IsWindow(hwnd)) return;
    AiChatData *d = (AiChatData *)(LONG_PTR)GetWindowLongPtr(hwnd, GWLP_USERDATA);
    if (!d) return;
    if (host) {
        d->settings_host = *host;
        d->has_settings_host = 1;
    } else {
        memset(&d->settings_host, 0, sizeof d->settings_host);
        d->has_settings_host = 0;
    }
}

void ai_chat_update_notes(HWND hwnd, const char *session_notes,
                          const char *system_notes)
{
    if (!hwnd || !IsWindow(hwnd)) return;
    AiChatData *d = (AiChatData *)(LONG_PTR)GetWindowLongPtr(hwnd, GWLP_USERDATA);
    if (!d) return;
    if (session_notes)
        strncpy(d->session_notes, session_notes, sizeof(d->session_notes) - 1);
    if (system_notes)
        strncpy(d->system_notes, system_notes, sizeof(d->system_notes) - 1);
}

void ai_chat_refresh_fonts(HWND hwnd)
{
    if (!hwnd || !IsWindow(hwnd)) return;
    AiChatData *d = (AiChatData *)(LONG_PTR)GetWindowLongPtr(hwnd, GWLP_USERDATA);
    if (!d) return;

    /* The main window calls this after its own DPI change: the panel's
     * scale, its layout and its own fonts follow the window's. */
    int wdpi = get_window_dpi(hwnd);
    if (wdpi > 0 && wdpi != d->dpi) {
        ai_chat_apply_dpi(d, wdpi);
        return;
    }

    d->hFont = ns_font(FONT_BODY, d->dpi);
    InvalidateRect(hwnd, NULL, TRUE);
}

void ai_chat_set_theme(HWND hwnd, const char *colour_scheme)
{
    if (!hwnd || !IsWindow(hwnd)) return;
    AiChatData *d = (AiChatData *)(LONG_PTR)GetWindowLongPtr(hwnd, GWLP_USERDATA);
    if (!d) return;

    int idx = ui_theme_find(colour_scheme ? colour_scheme : "");
    d->theme = ui_theme_get(idx);

    /* Recreate cached brushes */
    if (d->hBrBgPrimary)   DeleteObject(d->hBrBgPrimary);
    if (d->hBrBgSecondary) DeleteObject(d->hBrBgSecondary);
    d->hBrBgPrimary   = CreateSolidBrush(theme_cr(d->theme->bg_primary));
    d->hBrBgSecondary = CreateSolidBrush(theme_cr(d->theme->bg_secondary));

    /* Update ChatListView theme */
    if (d->hChatList)
        chat_listview_set_theme(d->hChatList, d->theme);

    /* Update custom scrollbar themes */
    if (d->hDisplayScrollbar)
        csb_set_theme(d->hDisplayScrollbar, d->theme);
    if (d->hInputScrollbar)
        csb_set_theme(d->hInputScrollbar, d->theme);

    /* Update title bar and borders */
    themed_apply_title_bar(hwnd, d->theme);
    themed_apply_borders(hwnd, d->theme);

    /* Force full repaint */
    InvalidateRect(hwnd, NULL, TRUE);
}

void ai_chat_set_thinking_pref(HWND hwnd, int pref)
{
    if (!hwnd || !IsWindow(hwnd)) return;
    AiChatData *d = (AiChatData *)(LONG_PTR)GetWindowLongPtr(hwnd, GWLP_USERDATA);
    if (!d) return;
    d->thinking_pref = pref;
    if (d->hChatList)
        chat_listview_set_thinking_pref(d->hChatList, pref);
}

void ai_chat_set_markdown(HWND hwnd, int enabled)
{
    if (!hwnd || !IsWindow(hwnd)) return;
    AiChatData *d = (AiChatData *)(LONG_PTR)GetWindowLongPtr(hwnd, GWLP_USERDATA);
    if (!d) return;
    if (d->hChatList)
        chat_listview_set_render_markdown(d->hChatList, enabled);
}

/* Seed state->policy from d->policy_default if (and only if) this session's
 * policy has never been set -- a session the user has already moved a marker
 * on (or that was already seeded) keeps its own choice. */
static void ai_chat_seed_policy(AiChatData *d, AiSessionState *state)
{
    ai_session_seed_policy(state, d->policy_default);
}

void ai_chat_set_policy_default(HWND hwnd, CmdPolicy policy)
{
    if (!hwnd || !IsWindow(hwnd)) return;
    AiChatData *d = (AiChatData *)(LONG_PTR)GetWindowLongPtr(hwnd, GWLP_USERDATA);
    if (!d) return;
    cmd_policy_clamp(&policy);
    d->policy_default = policy;
    /* Apply immediately to the active session if it hasn't been seeded yet
     * (e.g. the panel was just created and this is the first call). A
     * session the user has already touched is left alone. */
    if (d->active_state) {
        ai_chat_seed_policy(d, d->active_state);
        d->approval_q.policy = d->active_state->policy;
        ai_chat_invalidate_status_line(d);
    }
}

void ai_chat_set_context_lines(HWND hwnd, int lines)
{
    if (!hwnd || !IsWindow(hwnd)) return;
    AiChatData *d = (AiChatData *)(LONG_PTR)GetWindowLongPtr(hwnd, GWLP_USERDATA);
    if (!d) return;
    d->context_lines = ai_context_clamp_lines(lines);
}

void ai_chat_set_tool_timeout(HWND hwnd, int seconds)
{
    if (!hwnd || !IsWindow(hwnd)) return;
    AiChatData *d = (AiChatData *)(LONG_PTR)GetWindowLongPtr(hwnd, GWLP_USERDATA);
    if (!d) return;
    /* 0 = never expire; tool_decision_timeout_ms() clamps the rest */
    if (seconds != AI_TOOL_TIMEOUT_SEC_NEVER && seconds < AI_TOOL_TIMEOUT_SEC_MIN)
        seconds = AI_TOOL_TIMEOUT_SEC_MIN;
    if (seconds > AI_TOOL_TIMEOUT_SEC_MAX) seconds = AI_TOOL_TIMEOUT_SEC_MAX;
    d->tool_timeout_sec = seconds;
}

void ai_chat_set_tool_rounds(HWND hwnd, int rounds)
{
    if (!hwnd || !IsWindow(hwnd)) return;
    AiChatData *d = (AiChatData *)(LONG_PTR)GetWindowLongPtr(hwnd, GWLP_USERDATA);
    if (!d) return;
    d->tool_auto_rounds = ai_tool_rounds_clamp(rounds);
}

void ai_chat_set_runcmd_mode(HWND hwnd, int mode)
{
    if (!hwnd || !IsWindow(hwnd)) return;
    AiChatData *d = (AiChatData *)(LONG_PTR)GetWindowLongPtr(hwnd, GWLP_USERDATA);
    if (!d) return;
    /* Read at each launch (ai_chat_provider_tools/_runcmd): a batch that is
     * open when this changes finishes as it was built, and the next request
     * uses the new value. */
    d->runcmd_mode = (mode == AI_RUNCMD_ON || mode == AI_RUNCMD_OFF)
                     ? mode : AI_RUNCMD_AUTO;
}

void ai_chat_set_save_reasoning(HWND hwnd, int pref)
{
    if (!hwnd || !IsWindow(hwnd)) return;
    AiChatData *d = (AiChatData *)(LONG_PTR)GetWindowLongPtr(hwnd, GWLP_USERDATA);
    if (!d) return;
    d->save_reasoning = (pref == AI_SAVE_REASONING_YES || pref == AI_SAVE_REASONING_NO)
                            ? pref : AI_SAVE_REASONING_ASK;
}

void ai_chat_set_fullscreen_typing(HWND hwnd, int on)
{
    if (!hwnd || !IsWindow(hwnd)) return;
    AiChatData *d = (AiChatData *)(LONG_PTR)GetWindowLongPtr(hwnd, GWLP_USERDATA);
    if (!d) return;
    d->fullscreen_typing = on ? 1 : 0;
}

/* Internal helper: perform the actual session switch (save/load/rebuild).
 * Safe to call even while busy — each thread targets its own session. */
static void do_session_switch(AiChatData *d,
                              AiSessionState *new_state,
                              Terminal *term, SessionIo *io,
                              const char *session_notes,
                              const char *system_notes,
                              const char *session_name)
{
    /* A Critical confirmation still up from the old session must not apply
     * to this one (ai_chat_request_policy_change()). */
    d->session_gen = ai_chat_next_gen();
    voice_on_chat_changed();   /* a live recording ends (posted, not re-entered) */
    /* Kill command timers -- they belong to the old session. The dispatcher
     * itself is per-panel, not per-session, so switching away just stops it
     * silently (no "[command queue stopped]" -- that's the Stop button's
     * message); ai_chat_dispatch_cancel() marks whatever was left APPROVED in
     * the old session's running batch "not run" on its card, settles and
     * removes just that one batch (so a later ai_chat_dispatch_start() can't
     * resurrect it), and restores the Send button. A run_command batch is
     * answered with its results (TAB_SWITCH), which go into the panel's working
     * copy and read the old terminal: both are still the old session's here,
     * so this comes before the conversation moves. Every other pending batch
     * in the old session stays in its CmdBatchSet untouched --
     * ai_chat_rebuild_display() re-creates their cards when the user switches
     * back (rule 6). */
    KillTimer(d->hwnd, TIMER_CMD_QUEUE);
    ai_chat_dispatch_cancel(d, NULL, 0,
                            runcmd_path_plan(RUNCMD_PATH_TAB_SWITCH).cause);

    /* Save current conversation to old session state. A busy session's
     * thread works on its own copy, so this is safe mid-reply; when the
     * reply lands, WM_AI_RESPONSE replaces it with the thread's copy. */
    if (d->active_state && d->active_state != new_state) {
        ai_conv_take(&d->active_state->conv, &d->conv);
        d->active_state->valid = 1;
    }

    /* Save policy and activity phase to old session */
    if (d->active_state && d->active_state != new_state) {
        d->active_state->policy = d->approval_q.policy;
        d->active_state->policy_seeded = 1;
        d->active_state->activity_phase = (int)d->activity.phase;
    }

    /* Clear thinking history — it belongs to the old session */
    ai_chat_thinking_history_clear(d);

    /* Load new session's conversation */
    if (new_state && new_state != d->active_state) {
        if (new_state->valid) {
            ai_conv_take(&d->conv, &new_state->conv);
        } else {
            ai_conv_reset(&d->conv);   /* frees, keeps the model */
        }
    }

    /* The snapshot length belongs to the session whose request carried it;
     * zero it when the displayed session changes (the meter then falls back
     * to the conversation alone until the next launch). */
    /* The "session ended" row is out per session: a different session
     * (even an ended one, io NULL) is owed its own. */
    const int session_changed = (new_state != d->active_state);
    if (session_changed)
        d->last_snapshot_len = 0;
    d->active_state = new_state;
    d->active_term = term;
    d->active_io = io;
    if (io || session_changed) d->session_end_row_posted = 0;

    /* Update notes */
    if (session_notes)
        strncpy(d->session_notes, session_notes, sizeof(d->session_notes) - 1);
    else
        d->session_notes[0] = '\0';
    if (system_notes)
        strncpy(d->system_notes, system_notes, sizeof(d->system_notes) - 1);
    else
        d->system_notes[0] = '\0';

    /* Remember the session name and put it in the window title (only the
     * undocked window shows one; the header carries no name). */
    if (session_name)
        strncpy(d->session_name, session_name, sizeof(d->session_name) - 1);
    else
        d->session_name[0] = '\0';
    ai_chat_set_window_title(d);

    /* Reset transient UI state */
    d->indicator_pos = -1;
    d->pending_request[0] = '\0';
    d->stream_phase = 0;

    /* Restore policy and activity phase from new session.
     * A session that has never had its policy set (fresh tab) is seeded
     * from the configured default first. */
    if (new_state) {
        ai_chat_seed_policy(d, new_state);
        d->approval_q.policy = new_state->policy;
        chat_activity_set_phase(&d->activity,
                                (ActivityPhase)new_state->activity_phase, 0.0f);
    } else {
        d->approval_q.policy = cmd_policy_default();
        chat_activity_reset(&d->activity);
        ai_chat_header_invalidate(d);
    }

    ai_chat_relayout(d);

    /* ai_chat_rebuild_display() replays the conversation and re-creates a
     * card for every batch still in new_state->batches (rule 6) --
     * ai_build_confirm_text()'s old single-snapshot summary line is gone
     * along with it. */
    ai_chat_rebuild_display(d);
    ai_chat_update_panel_state(d);

    /* The tab may have lost its connection, or got another one, while it was
     * hidden: what was approved for the old one ends here. */
    ai_chat_end_lapsed_batches(d);

    /* Pick up the newly displayed session's queue at once rather than
     * after the user's next prompt. Hidden-tab batches are all pending, so
     * they wait for a click; a batch the user had approved on this tab and
     * that the switch away cancelled was removed by ai_chat_dispatch_cancel(), so
     * only batches still holding approved, unrun rows start here. Showing a
     * tab starts no model request, run_command conversation or not (spec
     * decision 5): the rebuilt view shows the stored rows and any waiting
     * card, and the user continues by Run on the card or a typed message.
     * The TAB_SWITCH finish above relaunches nothing
     * (runcmd_cause_relaunches), and this call only dispatches a command the
     * user already approved. */
    ai_chat_maybe_start_next_batch(d);

    /* If switching to a session that's still streaming,
     * re-append any accumulated content so the user sees progress.
     * Use the per-session stream buffers (populated by WM_AI_STREAM). */
    if (new_state && new_state->busy) {
        /* Copy session stream buffers into display-side buffers */
        d->stream_thinking[0] = '\0';
        d->stream_thinking_len = 0;
        d->stream_content[0] = '\0';
        d->stream_content_len = 0;
        if (new_state->stream_thinking && new_state->stream_thinking_len > 0) {
            size_t tlen = new_state->stream_thinking_len;
            if (tlen >= AI_MSG_MAX) tlen = AI_MSG_MAX - 1;
            memcpy(d->stream_thinking, new_state->stream_thinking, tlen);
            d->stream_thinking_len = tlen;
            d->stream_thinking[tlen] = '\0';
        }
        if (new_state->stream_content && new_state->stream_content_len > 0) {
            size_t clen = new_state->stream_content_len;
            if (clen >= AI_MSG_MAX) clen = AI_MSG_MAX - 1;
            memcpy(d->stream_content, new_state->stream_content, clen);
            d->stream_content_len = clen;
            d->stream_content[clen] = '\0';
        }
        d->stream_phase = new_state->stream_phase;

        /* Create an AI item in the msg_list for the in-progress stream */
        d->stream_ai_item = chat_msg_append(&d->msg_list,
                                             CHAT_ITEM_AI_TEXT,
                                             d->stream_content);
        if (d->stream_ai_item && d->stream_thinking_len > 0)
            chat_msg_set_thinking(d->stream_ai_item,
                                  d->stream_thinking);
    }

    /* Send/Stop follows the displayed session's own stream: Stop must never
     * be offered for another tab's reply, and a busy tab shows it again. */
    if (d->hSendBtn) {
        if (new_state && new_state->busy)
            SetWindowTextW(d->hSendBtn, L"\x25A0"); /* ■ solid square = stop */
        else
            SetWindowText(d->hSendBtn, ">");
        InvalidateRect(d->hSendBtn, NULL, TRUE);
    }

    if (d->hChatList) {
        chat_listview_invalidate(d->hChatList);
        chat_listview_scroll_to_bottom(d->hChatList);
    }
}

void ai_chat_switch_session(HWND hwnd,
                            AiSessionState *new_state,
                            Terminal *term, SessionIo *io,
                            const char *session_notes,
                            const char *system_notes,
                            const char *session_name)
{
    if (!hwnd || !IsWindow(hwnd)) return;
    AiChatData *d = (AiChatData *)(LONG_PTR)GetWindowLongPtr(hwnd, GWLP_USERDATA);
    if (!d) return;

    /* Kill any indicator timer — it belongs to the old session's display */
    if (d->indicator_pos >= 0) {
        KillTimer(hwnd, TIMER_THINKING);
        d->indicator_pos = -1;
    }

    /* Switch immediately — any running thread continues in the background
     * targeting its own session directly. */
    do_session_switch(d, new_state, term, io,
                      session_notes, system_notes, session_name);
}

void ai_chat_notify_session_closed(HWND hwnd, AiSessionState *state)
{
    if (!hwnd || !IsWindow(hwnd) || !state) return;
    AiChatData *d = (AiChatData *)(LONG_PTR)GetWindowLongPtr(hwnd, GWLP_USERDATA);
    if (!d) return;

    /* If the dispatcher is running a batch that belongs to this session
     * (it's the one currently displayed), stop it before the session's
     * batch set is freed out from under it -- otherwise the next
     * TIMER_CMD_QUEUE tick would dereference a batch that's about to be
     * freed below. */
    if (d->active_state == state) {
        /* Stream first: ai_chat_cancel_active_stream() ends by starting the
         * next approved batch, which the dispatch cancel below must then
         * stop before the set is freed. */
        if (state->busy) ai_chat_cancel_active_stream(d);
        KillTimer(d->hwnd, TIMER_CMD_QUEUE);
        ai_chat_dispatch_cancel(d, NULL, 0,
                                runcmd_path_plan(RUNCMD_PATH_SESSION_CLOSED).cause);
    }

    /* Abort and orphan its reply in flight, if any: the thread frees its
     * own stream, and its late messages no longer resolve to this state.
     * Also frees the session's stream buffers and clears busy. */
    ai_chat_abort_session_stream(d, state);

    /* Free every pending batch (the caller frees the AiSessionState itself
     * right after this call returns). */
    cmd_batch_set_free(&state->batches);
    cmd_run_log_free(&state->run_log);
    ai_session_settings_undo_free(state);
    memset(&state->notes, 0, sizeof(state->notes));

    if (d->active_state == state) {
        d->active_state = NULL;
        d->last_snapshot_len = 0;
        d->session_gen = ai_chat_next_gen();   /* a confirmation box still up must not apply */
        voice_on_chat_changed();               /* a live recording ends (posted, not re-entered) */
    }
}

void ai_chat_cancel_tool_batches_for(HWND hwnd, AiSessionState *state)
{
    if (!hwnd || !IsWindow(hwnd) || !state) return;
    AiChatData *d = (AiChatData *)(LONG_PTR)GetWindowLongPtr(hwnd, GWLP_USERDATA);
    if (!d) return;
    ai_chat_cancel_tool_batches(d, state);
}

void ai_chat_apply_demo_extras(HWND hwnd, const char *state,
                               const ApprovalQueue *approval,
                               const ApprovalQueue *approval2)
{
    if (!hwnd || !IsWindow(hwnd)) return;
    AiChatData *d = (AiChatData *)(LONG_PTR)GetWindowLongPtr(hwnd, GWLP_USERDATA);
    if (!d) return;

    /* Attach the canned "thinking" block to the "chat" state's reply
     * (index 2: system, user, assistant; "all" builds chat's turns first,
     * so the index lines up there too) -- thinking text lives outside
     * AiConversation, so ui_demo_build() can't set it and a plain rebuild
     * from d->conv alone would leave it off. Every other state also has an
     * assistant message at index 2, but with unrelated content, so this
     * must not fire for those or the thinking block would show up on the
     * wrong reply. */
    if (state && (strcmp(state, "chat") == 0 || strcmp(state, "all") == 0) &&
        d->conv.msg_count > 2 &&
        d->conv.messages[2].role == AI_ROLE_ASSISTANT) {
        (void)ai_chat_thinking_set(d, 2, ui_demo_thinking_text());
    }
    /* "thinking": same reply, but with the much longer reasoning block --
     * see ui_demo_thinking_text_long()'s comment for why (the 50-line
     * scrollable Thinking box). */
    if (ui_demo_is_thinking_state(state) &&
        d->conv.msg_count > 2 &&
        d->conv.messages[2].role == AI_ROLE_ASSISTANT) {
        (void)ai_chat_thinking_set(d, 2, ui_demo_thinking_text_long());
    }

    /* Pending command batches: build real CmdBatch entries (real, unique
     * ids) in the demo session's own batch set from the canned queues --
     * approval for the state's own batch, approval2 for "batches"'s
     * second one -- instead of touching d->approval_q. ai_chat_rebuild_display()
     * below replays every batch still in the set exactly the way a live
     * session switch does (chat_msg_append_batch_items()), so this reuses
     * the same code path a real reply's cards come from. */
    int any_executing = 0;
    if (d->active_state) {
        ai_chat_cancel_tool_batches(d, d->active_state);
        cmd_batch_set_free(&d->active_state->batches);
        cmd_batch_set_init(&d->active_state->batches);
        cmd_run_log_free(&d->active_state->run_log);
        ai_session_settings_undo_free(d->active_state);
        memset(&d->active_state->notes, 0, sizeof(d->active_state->notes));

        const ApprovalQueue *queues[2] = { approval, approval2 };
        for (int qi = 0; qi < 2; qi++) {
            const ApprovalQueue *src = queues[qi];
            if (!src || src->count == 0) continue;
            CmdBatch *batch = cmd_batch_add(&d->active_state->batches, NULL, NULL);
            if (!batch) continue;
            batch->q = *src;  /* only overwrites q -- batch->id stays */
            /* A stand-in for a live session: the rows are settled inline
             * when the live view would have settled them, i.e. when no card
             * is left to ask the user (the test WM_AI_RESPONSE applies to a
             * new batch). */
            batch->settled = !chat_approval_needs_user(&batch->q);
            for (int i = 0; i < batch->q.count; i++)
                if (batch->q.entries[i].status == APPROVE_EXECUTING)
                    any_executing = 1;
        }
    }

    /* "runlist": one recorded batch under the first reply, which the
     * rebuild below replays as a real session's does. */
    if (d->active_state)
        ui_demo_run_log(state, &d->active_state->run_log, &d->conv);

    /* Rebuilds msg_list from d->conv (now including the thinking block
     * just attached, plus any tool_call/tool_result items) and appends a
     * card for every batch just built above. */
    ai_chat_rebuild_display(d);

    /* "cmddetail": the "approval" state with the details popup already open
     * on its longest command (the demo's long, truncated row), so the
     * gallery can capture the popup without a click. Posted, not called:
     * the popup runs its own modal loop and must not start inside this
     * demo setup. */
    if (state && strcmp(state, "cmddetail") == 0) {
        ChatMsgItem *longest = NULL;
        size_t longest_len = 0;
        for (ChatMsgItem *it = d->msg_list.head; it; it = it->next) {
            if (it->type != CHAT_ITEM_COMMAND || !it->u.cmd.command) continue;
            size_t cl = strlen(it->u.cmd.command);
            if (cl > longest_len) { longest = it; longest_len = cl; }
        }
        if (longest)
            PostMessage(hwnd, WM_COMMAND, MAKEWPARAM(IDC_CMD_DETAIL, 0),
                        (LPARAM)longest->id);
    }

    /* The demo session has no channel (window_demo.c's create_demo_session
     * passes NULL), so ai_chat_update_panel_state() would otherwise read every
     * demo state as AI_STATE_NO_SESSION. "empty", "nokey" and "nosession"
     * are the only states that actually leave msg_list empty (every other
     * state's replayed turns make the forced state moot -- chat_listview
     * only paints it when the list has zero items), so force the matching
     * AiPanelStateId for those three and leave every other state
     * undecided-but-irrelevant. */
    int forced = -1;
    if (state) {
        if (strcmp(state, "empty") == 0) forced = AI_STATE_EMPTY;
        else if (strcmp(state, "nokey") == 0) forced = AI_STATE_NO_KEY;
        else if (strcmp(state, "nosession") == 0) forced = AI_STATE_NO_SESSION;
        /* "voice-recording" and "voice-transcribing" show the "Ask about this
         * session" empty state, so the voice hint under it is on screen next
         * to the mic button. */
        else if (ui_demo_is_voice_input_state(state)) forced = AI_STATE_EMPTY;
    }
    ai_chat_force_state(hwnd, forced);

    /* "voice-recording" and "voice-transcribing": the mic button and its cue
     * in that look, through the same two calls the feature controller makes
     * and nothing else -- no audio thread, no COM, no push-to-talk filter.
     * window_demo.c turned the voice gate's demo override on for these. */
    if (state && (strcmp(state, "voice-recording") == 0 ||
                  strcmp(state, "voice-transcribing") == 0)) {
        ai_chat_voice_attach(hwnd, 1);
        if (strcmp(state, "voice-recording") == 0) {
            const Settings *vs = ui_current_settings();
            char cue[96];
            voice_cue_text(vs ? vs->voice_ptt_mode : VOICE_MODE_TOGGLE,
                           vs ? vs->voice_ptt_key : VOICE_PTT_RIGHT_SHIFT,
                           0, vs ? vs->voice_auto_send : 0, 0, cue, sizeof(cue));
            ai_chat_voice_set_ui(hwnd, AIV_RECORDING, cue);
        } else {
            ai_chat_voice_set_ui(hwnd, AIV_TRANSCRIBING, "Transcribing\xE2\x80\xA6");
        }
    }

    /* "voice-read-aloud": the Read aloud button under both finished replies,
     * the earlier one idle and the later one reading (accent Stop). The view
     * is set directly and the demo itself starts nothing. With Voice saved on in the config the
     * feature is running as in normal use (create_demo_session reaches voice_feature_apply), so
     * a press on a demo button is a real press and starts a real reading. */
    if (state && strcmp(state, "voice-read-aloud") == 0 && d->hChatList) {
        int first_id = -1, later_id = -1;
        chat_turn_refresh(&d->msg_list, 1, 0);
        for (ChatMsgItem *it = d->msg_list.head; it; it = it->next) {
            if (it->type != CHAT_ITEM_AI_TEXT || !it->u.ai.turn_btn) continue;
            if (first_id < 0) first_id = it->id;
            later_id = it->id;
        }
        if (later_id == first_id) later_id = -1;   /* fewer than two buttons: none reads */
        chat_listview_set_read_aloud(d->hChatList, 1, later_id, 0);
    }

    /* The Thinking row's mode in the gallery: "thinking" collapsed,
     * "thinking-compact" compact, "thinking-extended" extended,
     * "thinking-open" open, and "chat" / "all"
     * open (the chat selection crosses the Thinking body, spec 2026-10-18
     * section 6). In memory only: the panel's pref is set here, never the
     * config's, so a demo run saves nothing. Every other state keeps the
     * saved pref. */
    {
        const int demo_pref = ui_demo_thinking_pref(state);
        if (demo_pref >= 0) ai_chat_set_thinking_pref(hwnd, demo_pref);
    }

    /* "header-status" and "all": a long status note in the panel header. */
    {
        const char *note = ui_demo_header_status(state);
        if (note) {
            snprintf(d->context_label, sizeof(d->context_label), "%s", note);
            ai_chat_header_invalidate(d);
        }
    }

    float now = (float)GetTickCount() / 1000.0f;
    if (any_executing) {
        chat_activity_set_phase(&d->activity, ACTIVITY_EXECUTING, now);
        chat_activity_set_exec(&d->activity, 1, 1);
    }

    /* "error"/"all": a plain AiConversation can show the two user turns
     * that led nowhere, but not *why* -- the HTTP-error [Retry] link and
     * "cancelled" note come from ActivityState, so add them here. */
    if (state && (strcmp(state, "error") == 0 || strcmp(state, "all") == 0)) {
        chat_msg_append(&d->msg_list, CHAT_ITEM_STATUS,
            "Error: HTTP 503 Service Unavailable -- the AI provider could "
            "not complete the request.");
        chat_activity_set_phase(&d->activity, ACTIVITY_WAITING, now);
        chat_activity_connection_lost(&d->activity);
        chat_msg_append(&d->msg_list, CHAT_ITEM_STATUS,
                        "Stream cancelled by user.");
    }

    ai_chat_relayout(d);
    if (d->hChatList) {
        /* The integration harness asks the list where words were painted
         * (CLV_MSG_QUERY_WORD) -- under --ui-demo only. */
        chat_listview_enable_query(d->hChatList);
        chat_listview_invalidate(d->hChatList);
        /* ai_chat_rebuild_display() above always leaves the list scrolled to
         * the bottom; ui_demo_scrolls_to_top() (src/core/ui_demo.c) names
         * the states whose canned reply is long enough that this would
         * push the Thinking disclosure off the top of the thread, and
         * pulls it back for those so the gallery review set actually shows
         * the disclosure. See that function's own comment for why
         * "thinking" had to be added to the set on 2026-09-24 (a stale
         * paint, not just a scroll position, was riding on this). */
        if (ui_demo_scrolls_to_top(state))
            chat_listview_scroll_to_top(d->hChatList);
    }

    /* "chat": a character selection from the user bubble, across the
     * Thinking body, into the reply's last line -- the screenshot the
     * maintainer reviews in the four themes (spec 2026-10-18 section 6). */
    if (state && strcmp(state, "chat") == 0 && d->hChatList) {
        ChatMsgItem *u = NULL, *ai = NULL;
        for (ChatMsgItem *it = d->msg_list.head; it; it = it->next) {
            if (!u && it->type == CHAT_ITEM_USER) u = it;
            if (!ai && it->type == CHAT_ITEM_AI_TEXT) ai = it;
        }
        if (u && ai) {
            int uo = 0, ro = 0;
            ui_demo_chat_selection(&uo, &ro);
            ChatSelPos a = { u->id, TR_PART_MAIN, uo };
            ChatSelPos b = { ai->id, TR_PART_MAIN, ro };
            chat_listview_set_selection(d->hChatList, a, b);
        }
    }
}

int ai_chat_copy_selection(HWND hwnd)
{
    if (!hwnd || !IsWindow(hwnd)) return 0;
    AiChatData *d = (AiChatData *)(LONG_PTR)GetWindowLongPtr(hwnd, GWLP_USERDATA);
    if (!d || !d->hChatList) return 0;
    return chat_listview_copy_selection(d->hChatList);
}

void ai_chat_set_docked(HWND hwnd, HWND main_wnd, int docked, const char *ai_font)
{
    if (!hwnd || !IsWindow(hwnd) || !main_wnd) return;
    AiChatData *d = (AiChatData *)(LONG_PTR)GetWindowLongPtr(hwnd, GWLP_USERDATA);
    if (!d) return;
    docked = docked ? 1 : 0;

    /* Windows keeps WS_MINIMIZE through a style change: restore first. */
    if (IsIconic(hwnd)) ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    ShowWindow(hwnd, SW_HIDE);
    if (docked != d->docked) {
        RECT was;
        GetWindowRect(hwnd, &was);
        d->docked = docked;
        const LONG_PTR style = GetWindowLongPtr(hwnd, GWL_STYLE) &
            ~(LONG_PTR)(WS_OVERLAPPEDWINDOW | WS_CHILD | WS_MAXIMIZE | WS_CLIPSIBLINGS);
        if (docked) {
            /* No owner, then a child style, then the parent: SetParent() wants
             * the style to fit the new relation already. */
            SetWindowLongPtr(hwnd, GWLP_HWNDPARENT, 0);
            SetWindowLongPtr(hwnd, GWL_STYLE, style | WS_CHILD);
            SetParent(hwnd, main_wnd);
            /* Out of sight until the main window lays it out. */
            RECT rc;
            GetClientRect(main_wnd, &rc);
            SetWindowPos(hwnd, NULL, rc.right, 0, was.right - was.left,
                         was.bottom - was.top,
                         SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        } else {
            SetParent(hwnd, NULL);
            SetWindowLongPtr(hwnd, GWL_STYLE, style | WS_OVERLAPPEDWINDOW);
            SetWindowLongPtr(hwnd, GWLP_HWNDPARENT, (LONG_PTR)main_wnd);
            /* Where it was docked, whole on that monitor. */
            const int w = ns_scale(500, d->dpi), h = ns_scale(600, d->dpi);
            int x = was.left, y = was.top;
            MONITORINFO mi;
            memset(&mi, 0, sizeof(mi));
            mi.cbSize = sizeof(mi);
            if (GetMonitorInfo(MonitorFromWindow(main_wnd, MONITOR_DEFAULTTONEAREST), &mi)) {
                if (x + w > mi.rcWork.right) x = mi.rcWork.right - w;
                if (y + h > mi.rcWork.bottom) y = mi.rcWork.bottom - h;
                if (x < mi.rcWork.left) x = mi.rcWork.left;
                if (y < mi.rcWork.top) y = mi.rcWork.top;
            }
            SetWindowPos(hwnd, NULL, x, y, w, h,
                         SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
            if (d->theme) {
                themed_apply_title_bar(hwnd, d->theme);
                themed_apply_borders(hwnd, d->theme);
            }
        }
        if (d->hTooltip) {
            /* Owned by the main window in both modes: a child owns nothing. */
            SetWindowLongPtr(d->hTooltip, GWLP_HWNDPARENT, (LONG_PTR)main_wnd);
            TOOLINFO ti;
            memset(&ti, 0, sizeof(ti));
            ti.cbSize   = sizeof(ti);
            ti.uFlags   = TTF_SUBCLASS | TTF_IDISHWND;
            ti.hwnd     = hwnd;
            ti.uId      = (UINT_PTR)d->hUndockBtn;
            ti.lpszText = (LPSTR)(uintptr_t)undock_tip(docked);
            SendMessage(d->hTooltip, TTM_UPDATETIPTEXT, 0, (LPARAM)&ti);
        }
    }

    /* A changed AI font shows from here on (the settings help says so), and
     * the scale follows the monitor the panel is on now. */
    const int dpi = get_window_dpi(hwnd);
    if (ai_font && ai_font[0] && strcmp(ai_font, d->ai_font_name) != 0) {
        snprintf(d->ai_font_name, sizeof(d->ai_font_name), "%s", ai_font);
        ai_chat_apply_dpi(d, dpi);
    } else if (dpi > 0 && dpi != d->dpi) {
        ai_chat_apply_dpi(d, dpi);
    }
    InvalidateRect(hwnd, NULL, TRUE);
    if (d->hUndockBtn) InvalidateRect(d->hUndockBtn, NULL, TRUE);
}

void ai_chat_focus_input(HWND hwnd)
{
    if (!hwnd || !IsWindow(hwnd)) return;
    AiChatData *d = (AiChatData *)(LONG_PTR)GetWindowLongPtr(hwnd, GWLP_USERDATA);
    if (d && d->hInput) SetFocus(d->hInput);
}

void ai_chat_close(HWND hwnd)
{
    if (hwnd && IsWindow(hwnd))
        DestroyWindow(hwnd);
}

int ai_chat_dispatch_running(HWND hwnd)
{
    if (!hwnd || !IsWindow(hwnd)) return 0;
    AiChatData *d = (AiChatData *)(LONG_PTR)GetWindowLongPtr(hwnd, GWLP_USERDATA);
    return d && d->dispatch.active;
}

int ai_chat_get_policy(HWND panel, CmdPolicy *out)
{
    if (!panel || !IsWindow(panel) || !out) return 0;
    AiChatData *d = (AiChatData *)(LONG_PTR)GetWindowLongPtr(panel, GWLP_USERDATA);
    if (!d) return 0;
    *out = d->approval_q.policy;
    return 1;
}

void ai_chat_set_level(HWND panel, int stop)
{
    if (!panel || !IsWindow(panel) || stop < 0 || stop >= NS_POLICY_STOPS) return;
    SendMessage(panel, WM_COMMAND,
                MAKEWPARAM(IDC_CHAT_POLICY_ALLOW_BASE + stop, 0), 0);
}

void ai_chat_toggle_auto(HWND panel)
{
    if (!panel || !IsWindow(panel)) return;
    SendMessage(panel, WM_COMMAND, MAKEWPARAM(IDC_CHAT_AUTOAPPROVE, 0), 0);
}

int ai_chat_has_content(HWND hwnd)
{
    if (!hwnd || !IsWindow(hwnd)) return 0;
    AiChatData *d = (AiChatData *)GetWindowLongPtr(hwnd, GWLP_USERDATA);
    if (!d) return 0;
    /* At least one user or assistant message beyond the system prompt */
    return d->conv.msg_count > 1;
}

const char *ai_chat_focus_role(HWND panel, HWND focus)
{
    if (!panel || !focus || !IsWindow(panel)) return NULL;
    if (focus != panel && !IsChild(panel, focus)) return NULL;
    AiChatData *d = (AiChatData *)GetWindowLongPtr(panel, GWLP_USERDATA);
    if (d && focus == d->hInput) return "ai_input";
    if (d && focus == d->hChatList) return "ai_list";
    return "ai_panel";
}

#endif /* _WIN32 */
