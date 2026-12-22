/* The send path: the tool registry, the stream's launch, abort and cancel,
 * and the user and continue turns that start a reply. */
#ifdef _WIN32
#include <winsock2.h>   /* Must come before windows.h */
#endif

#include "ai_chat_internal.h"
#include "ai_input_text.h"
#include "ai_conv_guard.h"
#include "ai_send_window.h"
#include "run_command.h"
#include "thread_join.h"

#ifdef _WIN32
#include <stdio.h>

/* The stream threads' handles, UI thread only (see ai_chat_join_streams). */
static ThreadJoinList g_stream_threads;

/* The provider's tools and run_command for this panel's setting "Commands as
 * tool calls" (AiChatData.runcmd_mode, 0 = Automatic). The one place the UI
 * asks; the launch and the thread's rebuild read the answer, not the setting. */
static int ai_chat_provider_tools(const AiChatData *d)
{
    return d ? ai_provider_tools(d->provider, d->runcmd_mode) : 0;
}

static int ai_chat_provider_runcmd(const AiChatData *d)
{
    return d ? ai_provider_runcmd(d->provider, d->runcmd_mode) : 0;
}

/* 1 when the next reply will carry read_debug_log (ai_chat_launch_stream_thread adds
 * it under the same two conditions), so the system prompt may mention it. */
static int debug_tool_active(const AiChatData *d)
{
    return d && dlog_enabled() && ai_chat_provider_tools(d);
}

/* Initialise the tool registry from the configured search/fetch settings. */
void ai_chat_register_tools(AiChatData *d,
                                const char *search_provider,
                                const char *search_url,
                                int max_search_results,
                                int web_fetch_enabled,
                                int settings_tool_enabled)
{
    ai_tools_init(&d->tool_registry);

    if (search_provider && strcmp(search_provider, "none") != 0) {
        snprintf(d->search_ctx.search_provider,
                 sizeof(d->search_ctx.search_provider),
                 "%s", search_provider);
        snprintf(d->search_ctx.search_url,
                 sizeof(d->search_ctx.search_url),
                 "%s", search_url ? search_url : "");
        d->search_ctx.max_search_results =
            max_search_results > 0 ? max_search_results : 7;

        AiToolDef search_tool;
        memset(&search_tool, 0, sizeof(search_tool));
        snprintf(search_tool.name, sizeof(search_tool.name), "web_search");
        snprintf(search_tool.description, sizeof(search_tool.description),
                 "Search the web for current information. Use this when the user "
                 "asks about recent events, current data, or anything that requires "
                 "up-to-date information beyond your training data.");
        snprintf(search_tool.input_schema_json,
                 sizeof(search_tool.input_schema_json),
                 "{\"type\":\"object\","
                 "\"properties\":{\"query\":{\"type\":\"string\","
                 "\"description\":\"The search query\"}},"
                 "\"required\":[\"query\"]}");
        search_tool.safety = WEB_SEARCH_TOOL_SAFETY;   /* asks like web_fetch */
        search_tool.execute = tool_web_search_execute;
        search_tool.tool_data = &d->search_ctx;
        ai_tools_register(&d->tool_registry, &search_tool);
    }

    if (web_fetch_enabled) {
        d->fetch_ctx.timeout_ms = 10000;

        AiToolDef fetch_tool;
        memset(&fetch_tool, 0, sizeof(fetch_tool));
        snprintf(fetch_tool.name, sizeof(fetch_tool.name), "web_fetch");
        snprintf(fetch_tool.description, sizeof(fetch_tool.description),
                 "Fetch the contents of a specific web page URL. Use this to retrieve "
                 "detailed information from a URL found via web search or provided by the user.");
        snprintf(fetch_tool.input_schema_json,
                 sizeof(fetch_tool.input_schema_json),
                 "{\"type\":\"object\","
                 "\"properties\":{\"url\":{\"type\":\"string\","
                 "\"description\":\"The URL to fetch\"}},"
                 "\"required\":[\"url\"]}");
        fetch_tool.safety = WEB_FETCH_TOOL_SAFETY;   /* reaches out to a URL: asks unless Auto-approve is on at Unknown+ */
        fetch_tool.execute = tool_web_fetch_execute;
        fetch_tool.tool_data = &d->fetch_ctx;
        ai_tools_register(&d->tool_registry, &fetch_tool);
    }

    /* THE gate for get_settings and change_settings (spec 6.8): both or
     * neither, and only while the switch is on and the main window has given
     * the panel its host: the pure ai_settings_tools_wanted() decides, and
     * ai_settings_tools_register adds both or none. The panel exists only while
     * the AI assistant is on (ai_gate_on); the host says so too. Every Save comes through
     * ai_chat_update_tools, so switching off or on takes effect for the next
     * request with no restart. */
    d->settings_tool_enabled = settings_tool_enabled ? 1 : 0;
    {
        const int ai_on = d->has_settings_host &&
                          (!d->settings_host.ai_enabled ||
                           d->settings_host.ai_enabled(d->settings_host.ctx));
        (void)ai_settings_tools_sync(&d->tool_registry, &d->settings_snap, ai_on,
                                     d->settings_tool_enabled, d->has_settings_host);
    }

    /* Reset notification flag whenever tools are reconfigured */
    d->tool_support_notified = 0;
    d->tools_gen++;
}

/* A reply that never started: stop the thinking indicator the send path
 * started, and say why in a status line. */
static void launch_failed(AiChatData *d, const char *why)
{
    KillTimer(d->hwnd, TIMER_THINKING);
    d->indicator_pos = -1;
    d->last_snapshot_len = 0;   /* nothing was sent: the meter adds no snapshot */
    chat_msg_append(&d->msg_list, CHAT_ITEM_STATUS, why);
    if (d->hChatList) chat_listview_invalidate(d->hChatList);
    ai_chat_update_context_bar(d);
    ai_chat_voice_turn_check(d);   /* nothing runs now: a conversation may go on */
}

static int ctx_buffers_ensure(AiChatData *d);

/* Build an AiStream from the current AiChatData state -- its own copies of
 * the key, provider, request body, tool registry and conversation -- and
 * launch the background thread on it. Sets active_state->busy = 1. */
int ai_chat_launch_stream_thread(AiChatData *d, const char *src)
{
    if (!d || !d->active_state) return 0;

    /* The buffers the system prompt and the terminal text are built in. */
    if (!ctx_buffers_ensure(d)) {
        launch_failed(d, "[out of memory starting the AI request]");
        return 0;
    }

    AiStream *s = ai_stream_new();
    if (!s) {
        launch_failed(d, "[out of memory starting the AI request]");
        return 0;
    }
    s->post_target = (uintptr_t)d->hwnd;
    snprintf(s->src, sizeof(s->src), "%s", src ? src : "user");
    s->panel_visible = (d->hwnd && IsWindowVisible(d->hwnd)) ? 1 : 0;

    strncpy(s->api_key, d->api_key, sizeof(s->api_key) - 1);
    strncpy(s->provider, d->provider, sizeof(s->provider) - 1);
    strncpy(s->custom_url, d->custom_url, sizeof(s->custom_url) - 1);
    /* The card timeout is fixed for this stream here; the thread never
     * reads the panel's setting. */
    s->tool_timeout_ms = tool_decision_timeout_ms(d->tool_timeout_sec);
    s->tool_auto_rounds = ai_tool_rounds_clamp(d->tool_auto_rounds);
    /* change_settings attempts the earlier streams of this user message made */
    s->settings_change_base = d->active_state ? d->active_state->settings_change_count : 0;
    /* Whether this request offers run_command, and whether it goes through
     * the tools branch: decided once, here, from the setting. */
    const int offers_runcmd = ai_chat_provider_runcmd(d);
    const int provider_tools = ai_chat_provider_tools(d);
    const int use_tools = provider_tools &&
        (d->tool_registry.count > 0 || dlog_enabled() || offers_runcmd);

    /* The registry this request carries: the panel's tools plus run_command
     * when offered. It is the system prompt's tool list too, so the prompt
     * names exactly what the request offers; read_debug_log joins the stream's
     * copy below (the prompt mentions it through its own flag). The registry
     * is ~42 KB: on the heap, not the UI thread's stack. */
    AiToolRegistry *launch_reg = NULL;
    if (use_tools) {
        launch_reg = (AiToolRegistry *)malloc(sizeof(*launch_reg));
        if (!launch_reg) {
            ai_stream_discard(s);
            launch_failed(d, "[out of memory starting the AI request]");
            return 0;
        }
        *launch_reg = d->tool_registry;
        if (offers_runcmd) runcmd_register(launch_reg);
    }

    /* The system prompt is built here and nowhere else (spec 2026-11-05
     * run-command decision 3): send, continue and retry all launch through
     * this function, so they agree. It holds settings and the tools only. A
     * conversation with no system turn (the send path adds an empty one) or
     * no room for the prompt is not sent. */
    {
        char  *sys_prompt     = d->ctx_prompt;
        size_t sys_prompt_cap = d->ctx_prompt_cap;
        ai_build_system_prompt_ex(sys_prompt, sys_prompt_cap,
                                  d->session_notes, d->system_notes,
                                  active_session_kind(d), active_shell_name(d),
                                  debug_tool_active(d), launch_reg);
        if (d->conv.msg_count > 0 &&
            d->conv.messages[0].role == AI_ROLE_SYSTEM &&
            ai_conv_set_system(&d->conv, sys_prompt) != 0) {
            free(launch_reg);
            ai_stream_discard(s);
            launch_failed(d, "[out of memory starting the AI request]");
            return 0;
        }
    }

    /* One terminal snapshot per launch (spec 2026-11-05 decision 2), taken
     * here on the UI thread and frozen onto the conversation (decision 22):
     * the copy below carries it to the stream, whose rebuilds reuse it. A
     * failed allocation sends the request without the block rather than
     * aborting it. Which turn takes it is ai_conv_launch_snapshot()'s rule. */
    {
        size_t n = 0;
        if (d->active_term)
            n = term_extract_last_n(d->active_term, d->context_lines,
                                    d->ctx_term, d->ctx_term_cap);
        ai_conv_launch_snapshot(&d->conv, n > 0 ? d->ctx_term : NULL, n,
                                offers_runcmd);
    }

    /* The send marker (spec 2026-12-05 section 6.2): the one place it moves,
     * before the copy the stream carries, so every UI-launched request agrees.
     * The tools array is measured the way the request serializes it (without
     * read_debug_log, which joins later: a few hundred bytes). */
    {
        size_t tools_len = 0;
        if (use_tools && launch_reg) {
            char *scratch = (char *)malloc(sizeof(s->tools_json));
            if (scratch) {
                scratch[0] = '\0';
                if (strcmp(d->provider, "anthropic") == 0)
                    ai_tools_serialize_anthropic(launch_reg, scratch,
                                                 sizeof(s->tools_json));
                else
                    ai_tools_serialize_openai(launch_reg, scratch,
                                              sizeof(s->tools_json));
                tools_len = strlen(scratch);
                free(scratch);
            }
        }
        AiSendBudget budget;
        budget.context_limit = d->context_limit;
        budget.snapshot_len = ai_conv_has_snapshot(&d->conv) ? d->conv.snapshot_len : 0;
        budget.provider = d->provider;
        budget.tools_json_len = tools_len;
        budget.body_max = AI_BODY_MAX;
        const int from_before = d->conv.sent_from;
        if (ai_send_window_advance(&d->conv, &budget)) {
            DLOG(DLOG_AI, DLOG_INFO, 0, "ai.send_window",
                 "from=%d to=%d tokens=%d limit=%d", from_before,
                 d->conv.sent_from,
                 ai_send_scaled_tokens(&d->conv, budget.snapshot_len),
                 d->context_limit > 0 ? d->context_limit
                                      : AI_CONTEXT_LIMIT_FALLBACK);
            ai_chat_rebuild_display(d);
        }
    }

    if (ai_conv_copy(&s->conv, &d->conv) != 0) {
        free(launch_reg);
        ai_stream_discard(s);
        launch_failed(d, "[out of memory starting the AI request]");
        return 0;
    }
    /* The meter adds the snapshot the request really carries: the copy's (a
     * copy that cannot allocate one carries none, and the launch's body is
     * then built without it, as the rebuild would be). */
    d->last_snapshot_len = ai_conv_has_snapshot(&s->conv) ? s->conv.snapshot_len : 0;

    /* A fresh delimiter for every request body. */
    char delim[AI_DELIM_MAX];
    ai_delim_make(crypto_random_bytes, NULL, delim);
    AiBodyFrame frame;
    frame.delim = delim;
    ai_conv_snapshot_frame(&s->conv, &frame);
    int last_msg = d->conv.msg_count - 1;
    const AiAttachment *att = (last_msg >= 0)
        ? d->conv.messages[last_msg].attachment : NULL;

    /* The builder returns 0 for pairing, overflow and allocation alike, so the
     * pairing is checked first and the row names the cause. */
    if (!ai_conv_tool_pairs_well_formed(&d->conv)) {
        free(launch_reg);
        ai_stream_discard(s);
        launch_failed(d, ai_body_failure_text(&d->conv));
        return 0;
    }

    if (use_tools) {
        /* Snapshot the registry: the thread runs the tools from its own
         * copy, never the panel's (which settings can change, and which
         * dies with the panel). read_debug_log joins it only while debugging
         * is on right now, whatever the panel's own registry holds; its call
         * counter is the stream's copy (one per user message). */
        DebugLogToolContext debug_ctx;
        ai_debug_tool_ctx_init(&debug_ctx);
        int with_debug = ai_debug_tool_register_if_enabled(launch_reg, &debug_ctx);
        /* The settings snapshot is refilled for every reply (the values may
         * have changed since the last): the thread reads its own copy. */
        int settings_tools = d->has_settings_host
            && ai_tools_find(launch_reg, AIS_TOOL_GET) != NULL;
        if (settings_tools && d->settings_host.snapshot)
            d->settings_host.snapshot(&d->settings_snap, d->approval_q.policy,
                                      d->settings_host.ctx);
        ai_stream_copy_tools(s, launch_reg, d->tools_gen,
                             &d->search_ctx, &d->fetch_ctx,
                             with_debug ? &debug_ctx : NULL,
                             settings_tools ? &d->settings_snap : NULL);
        /* The stream's own fetch copy reports each hop as a chat row. */
        s->fetch.on_hop = ai_chat_fetch_on_hop;
        s->fetch.user = s;
        s->has_tools = 1;
        s->run_command = offers_runcmd;
        /* Serialize tool definitions for this provider */
        s->tools_json[0] = '\0';
        if (strcmp(d->provider, "anthropic") == 0)
            ai_tools_serialize_anthropic(&s->tools, s->tools_json,
                                         sizeof(s->tools_json));
        else
            ai_tools_serialize_openai(&s->tools, s->tools_json,
                                      sizeof(s->tools_json));

        s->body_len = ai_build_request_body_frame(&d->conv, att,
                                                  s->tools_json[0] ? s->tools_json : NULL,
                                                  &frame,
                                                  s->body, AI_BODY_MAX,
                                                  1, s->provider);
    } else {
        s->has_tools = 0;
        s->body_len = ai_build_request_body_frame(&d->conv, att, NULL,
                                                  &frame, s->body,
                                                  AI_BODY_MAX, 1,
                                                  s->provider);
    }
    free(launch_reg);

    if (s->body_len == 0) {
        /* pairing, a reply's reasoning too long for DeepSeek, overflow or
         * allocation: the row says which (a static string, read before the
         * discard frees the stream's provider and tools) */
        const char *why = ai_body_failure_text_for(
            &d->conv, s->provider,
            s->has_tools && s->tools_json[0] ? s->tools_json : NULL);
        ai_stream_discard(s);
        launch_failed(d, why);
        return 0;
    }
    {
        char json_err[256] = "";
        if (!json_validate(s->body, s->body_len, json_err, sizeof(json_err))) {
            ai_stream_discard(s);
            launch_failed(d, json_err[0] ? json_err : "JSON build failed");
            return 0;
        }
    }

    /* A retry's old stream may be parked on a tool card: answer it and
     * remove the card before ai_stream_table_add() aborts that stream. */
    ai_chat_cancel_tool_batches(d, d->active_state);

    /* Register it for this session. Any stream the session still had (a
     * retry) is aborted and orphaned here, so its late messages are stale. */
    if (ai_stream_table_add(&d->streams, s, d->active_state) != 0) {
        ai_stream_discard(s);
        launch_failed(d, "[too many AI replies in progress]");
        return 0;
    }
    unsigned stream_id = s->id;

    /* The thread's handle is kept (not closed at launch) so turning the
     * assistant off, or exiting, can wait for it. Finished threads are
     * reaped here, when the next one starts. */
    thread_join_reap(&g_stream_threads);
    HANDLE hThread = (HANDLE)_beginthreadex(NULL, 0, ai_chat_stream_thread_proc, s, 0, NULL);
    if (!hThread) {
        /* No thread: drop its reference for it, then ours. */
        ai_stream_release(s);
        ai_stream_table_finish(&d->streams, stream_id);
        launch_failed(d, "[could not start the AI request thread]");
        return 0;
    }
    thread_join_add(&g_stream_threads, hThread);   /* full list: closed, still safe as an orphan */
    s = NULL;   /* the thread may free it from here on; only the id is ours */
    SetTimer(d->hwnd, TIMER_STREAM_REAP, STREAM_REAP_MS, NULL);

    /* One-time notification when web tools are configured but this provider
     * is not offered them (ai_provider_tools_note decides which note). */
    if (!d->tool_support_notified) {
        const char *note = ai_provider_tools_note_text(
            ai_provider_tools_note(d->provider, d->runcmd_mode,
                                   d->tool_registry.count > 0));
        if (note) {
            d->tool_support_notified = 1;
            chat_msg_append(&d->msg_list, CHAT_ITEM_STATUS, note);
            if (d->hChatList) chat_listview_invalidate(d->hChatList);
        }
    }

    /* Allocate per-session stream accumulators */
    free(d->active_state->stream_content);
    d->active_state->stream_content = (char *)calloc(1, AI_MSG_MAX);
    d->active_state->stream_content_len = 0;
    free(d->active_state->stream_thinking);
    d->active_state->stream_thinking = (char *)calloc(1, AI_MSG_MAX);
    d->active_state->stream_thinking_len = 0;
    d->active_state->stream_phase = 0;

    d->active_state->busy = 1;

    /* Start activity monitor */
    {
        float now = (float)GetTickCount() / 1000.0f;
        chat_activity_set_phase(&d->activity, ACTIVITY_PROCESSING, now);
        d->pulse_toggle = 0;
        SetTimer(d->hwnd, TIMER_HEARTBEAT, HEARTBEAT_MS, NULL);
        if (d->hChatList) {
            chat_listview_set_activity(d->hChatList, &d->activity);
            chat_listview_set_pulse(d->hChatList, 0);
        }
    }

    /* Reset display-side stream buffers */
    d->stream_thinking[0] = '\0';
    d->stream_thinking_len = 0;
    d->stream_content[0] = '\0';
    d->stream_content_len = 0;
    d->stream_phase = 0;
    d->last_phase = 0;

    /* Create a placeholder AI item in the ChatMsgList for streaming */
    d->stream_ai_item = chat_msg_append(&d->msg_list, CHAT_ITEM_AI_TEXT,
                                         "");
    if (d->hChatList) {
        chat_listview_invalidate(d->hChatList);
        chat_listview_scroll_to_bottom(d->hChatList);
    }

    /* Switch Send button to Stop while streaming */
    if (d->hSendBtn) {
        SetWindowTextW(d->hSendBtn, L"\x25A0"); /* ■ solid square = stop */
        InvalidateRect(d->hSendBtn, NULL, TRUE);
    }
    return 1;
}

/* Wait-only: every stream's cancel token is fired when the stream is orphaned
 * (ai_stream_orphan), which the panel's close, Stop, New Chat and a tab close
 * all do, so a caller must orphan first (see ai_chat.h). */
int ai_chat_join_streams(DWORD ms)
{
    /* Waits on the handles, pumping this thread's sent messages (a worker
     * blocked in a cross-thread SendMessage to the UI is freed by that).
     * A thread still running afterwards stays safe: its stream is orphaned,
     * it frees itself through WorkerLife and posts nothing. */
    return thread_join_wait(&g_stream_threads, ms);
}

/* Abort and orphan the reply `state` has in flight, and put the session
 * back to idle: its busy flag and its stream accumulators. Touches no
 * panel UI -- see ai_chat_cancel_active_stream() for that. Safe with no stream. */
void ai_chat_abort_session_stream(AiChatData *d, AiSessionState *state)
{
    if (!d || !state) return;
    /* Answer and remove the session's tool cards first, so no stream thread
     * is left waiting on a card that is gone (spec decision 20). Covers
     * Stop, Retry, tab close, the reaper and the WM_DESTROY loop. */
    ai_chat_cancel_tool_batches(d, state);
    ai_stream_table_abort_owner(&d->streams, state);
    state->busy = 0;
    free(state->stream_content);
    state->stream_content = NULL;
    state->stream_content_len = 0;
    free(state->stream_thinking);
    state->stream_thinking = NULL;
    state->stream_thinking_len = 0;
    state->stream_phase = 0;
    state->activity_phase = (int)ACTIVITY_IDLE;
    /* A stopped stream's reply never arrives to flush the notes queued behind
     * it. A note that cannot be stored stays queued; an open tool call keeps
     * them all. */
    (void)ai_conv_flush_notes(ai_chat_owner_conv(d, state), &state->notes);
}

/* Free the payloads of stream messages still queued for a panel that is
 * being destroyed; the system would drop them unread once the window is
 * gone. Their streams are already orphaned, so nothing else is owed. */
void ai_chat_drain_stream_messages(HWND hwnd)
{
    MSG m;
    while (PeekMessage(&m, hwnd, WM_AI_RESPONSE, WM_AI_TOOL_MSG, PM_REMOVE)) {
        if (m.message == WM_AI_RESPONSE) {
            AiResponseMsg *r = (AiResponseMsg *)m.lParam;
            ai_response_msg_free(r);
        } else if (m.message == WM_AI_STREAM || m.message == WM_AI_TOOL_MSG) {
            AiStreamChunk *c = (AiStreamChunk *)m.lParam;
            if (c) { free(c->delta); free(c); }
        }
    }
    /* 105 is posted by the stream thread for a tool card request; 104 is
     * sent, never posted. */
    while (PeekMessage(&m, hwnd, WM_AI_TOOL_DECIDE, WM_AI_TOOL_DECIDE, PM_REMOVE))
        ai_tool_decide_msg_free((AiToolDecideMsg *)m.lParam);
}

/* Cancel the active AI stream: signal abort, clear busy, reset UI state.
 * Safe to call even when no stream is active. */
void ai_chat_cancel_active_stream(AiChatData *d)
{
    ai_chat_cancel_active_stream_why(d, AI_REPLY_STOPPED);
}

/* The same, recording why the reply ended (Stop, or a lost stream). */
void ai_chat_cancel_active_stream_why(AiChatData *d, AiReplyEnd why)
{
    if (!d) return;

    /* A reply that was in flight is recorded as stopped below, with the text
     * streamed so far. Taken now: the reset further down clears the buffer. */
    int was_streaming = d->active_state && d->active_state->busy;
    char *partial = NULL;
    if (was_streaming && d->stream_content_len > 0) {
        size_t plen = strlen(d->stream_content);
        partial = (char *)malloc(plen + 1);
        if (partial) memcpy(partial, d->stream_content, plen + 1);
    }

    /* Abort and orphan this session's stream only -- another tab's reply
     * keeps running -- and put the session back to idle. */
    ai_chat_abort_session_stream(d, d->active_state);

    /* Kill timers */
    KillTimer(d->hwnd, TIMER_HEARTBEAT);
    KillTimer(d->hwnd, TIMER_CMD_QUEUE);
    /* The reset below ends the dispatch without ai_chat_dispatch_cancel() seeing
     * it (it returns early once dispatch_active is 0): seal the origin id first,
     * or it stays open (final review of 2026-12-12). */
    ai_chat_origin_seal(d);
    d->dispatch_active = 0;
    ai_chat_voice_busy_changed(d);
    chat_activity_reset(&d->activity);
    ai_chat_header_invalidate(d);
    if (d->hChatList) {
        chat_listview_set_pulse(d->hChatList, 0);
        chat_listview_invalidate(d->hChatList);
    }

    /* The partial reply stays in the chat as a finished AI item (as the
     * stream showed it, never split or read for commands); the caller's
     * "[cancelled]" row follows. With no text there is nothing to keep. */
    if (d->stream_ai_item) {
        if (partial && partial[strspn(partial, " \t\r\n")]) {
            d->stream_ai_item->u.ai.thinking_complete = 1;
            d->stream_ai_item->dirty = 1;
        } else {
            chat_msg_remove(&d->msg_list, d->stream_ai_item);
        }
        d->stream_ai_item = NULL;
        d->stream_display_start = -1;
    }

    /* Reset streaming state */
    d->stream_phase = 0;
    d->stream_content[0] = '\0';
    d->stream_content_len = 0;
    d->stream_thinking[0] = '\0';
    d->stream_thinking_len = 0;

    /* Remove the last assistant message from conv if partially added */
    if (d->conv.msg_count > 0 &&
        d->conv.messages[d->conv.msg_count - 1].role == AI_ROLE_ASSISTANT) {
        ai_msg_free(&d->conv.messages[--d->conv.msg_count]);
        ai_conv_snapshot_trim(&d->conv);   /* R40: after every pop */
    }

    /* The reply was never stored: keep what streamed, so the next message does
     * not follow a user turn directly (a no-op unless the conversation ends on
     * a user turn, so a second Stop adds nothing). */
    if (was_streaming)
        (void)ai_conv_add_ended_reply(&d->conv, partial, partial ? strlen(partial) : 0, why);
    free(partial);

    /* Update UI */
    ai_chat_update_context_bar(d);
    if (d->hChatList) chat_listview_invalidate(d->hChatList);

    /* Restore Send button from Stop */
    if (d->hSendBtn) {
        SetWindowText(d->hSendBtn, ">");
        InvalidateRect(d->hSendBtn, NULL, TRUE);
    }

    /* The stream is over: a batch whose Run was clicked while it was busy
     * stays APPROVED until now (ai_chat_dispatch_start() refuses while
     * busy; spec decision 21), so start it. No-op while a dispatch runs. */
    ai_chat_maybe_start_next_batch(d);
}

/* Grow the context scratch buffers to fit the configured line budget.
 * Buffers only ever grow, so a shrinking setting keeps the larger block.
 * On allocation failure the previous (smaller) buffer stays usable; only a
 * first-call failure leaves a NULL, which callers must tolerate.
 * Returns non-zero when both buffers are usable. */
static int ctx_buffers_ensure(AiChatData *d)
{
    int cols = (d->active_term && d->active_term->cols > 0)
               ? d->active_term->cols : 80;
    size_t need_term   = ai_context_buf_size(d->context_lines, cols);
    size_t need_prompt = need_term + AI_MSG_MAX;

    if (d->ctx_term_cap < need_term) {
        char *nb = (char *)realloc(d->ctx_term, need_term);
        if (nb) { d->ctx_term = nb; d->ctx_term_cap = need_term; }
    }
    if (d->ctx_prompt_cap < need_prompt) {
        char *nb = (char *)realloc(d->ctx_prompt, need_prompt);
        if (nb) { d->ctx_prompt = nb; d->ctx_prompt_cap = need_prompt; }
    }

    /* Last resort on a failed first allocation: take whatever we can get. */
    if (!d->ctx_term) {
        d->ctx_term = (char *)malloc((size_t)AI_MSG_MAX);
        if (d->ctx_term) d->ctx_term_cap = (size_t)AI_MSG_MAX;
    }
    if (!d->ctx_prompt) {
        d->ctx_prompt = (char *)malloc((size_t)AI_MSG_MAX);
        if (d->ctx_prompt) d->ctx_prompt_cap = (size_t)AI_MSG_MAX;
    }

    return (d->ctx_term && d->ctx_prompt) ? 1 : 0;
}

char *ai_chat_input_text_utf8(HWND hInput)
{
    return ai_input_get_utf8(hInput);
}

/* Send the input box as a user turn. voice_turn 1 (conversation mode) leaves the
 * Auto-approve round count alone (ai_rounds_on_send); a typed send resets it. The
 * return says what happened, for the conversation glue; the chat behaves as it
 * always did (a refused send keeps the text in the box, a launch failure has added
 * the message and cleared the box). */
VoiceSendStatus ai_chat_send_user_message_ex(AiChatData *d, int voice_turn)
{
    /* Pending command batches: a card never blocks the input (rule 1) --
     * only a streaming reply or an active dispatcher does, same as the
     * IDC_CHAT_SEND handler's Send/Stop toggle already enforces for the
     * primary UI path. */
    if (!d || !d->active_state) return VSS_NO_SESSION;
    if (d->active_state->busy || d->dispatch_active) return VSS_BUSY;

    char *input = ai_input_get_utf8(d->hInput);
    if (!input) return VSS_EMPTY;
    /* The text as read: the prefix strip below shortens the string, but the
     * bytes past the new end still hold the original, so the wipes cover
     * this length. */
    const size_t input_len = strlen(input);

    /* Strip any "[Image attached] " prefixes inserted by clipboard paste */
    {
        const char *img_prefix = "[Image attached] ";
        size_t pfx_len = strlen(img_prefix);
        char *text_start = input;
        while (strstr(text_start, img_prefix) == text_start)
            text_start += pfx_len;
        if (text_start != input)
            memmove(input, text_start, strlen(text_start) + 1);
    }

    if (input[0] == '\0') {
        secure_zero(input, input_len);
        free(input);
        return VSS_EMPTY;
    }

    /* An open run_command batch (a card nobody ran) ends with this message:
     * its finish stores the results turn first. */
    CmdBatch *runcmd_batch = cmd_batch_runcmd(&d->active_state->batches);
    const int ends_runcmd_batch = (runcmd_batch != NULL);   /* the finish frees it */

    /* The user is talking again: the unattended-round count starts over
     * (guard-rails spec 2026-11-04 section 1). */
    ai_rounds_on_send(d->active_state, voice_turn);
    d->active_state->last_turn_error = 0;
    ai_tool_rounds_reset(d->active_state);   /* ... and so are the tool rounds */
    d->active_state->settings_change_count = 0;   /* ... and the change_settings attempts */

    /* An open run_command batch ends with this message (spec decision 8): its
     * results go in first, then the typed turn. The finish settles the card
     * above the typed message. It relaunches nothing: the typed message does. */
    if (ends_runcmd_batch)
        ai_chat_runcmd_finish(d, d->active_state, runcmd_batch,
                              runcmd_path_plan(RUNCMD_PATH_TYPED).cause);

    /* The system prompt is built at launch (ai_chat_launch_stream_thread, the
     * one place, spec 2026-11-05 run-command decision 3); here the
     * conversation only needs a system turn to put it in. A turn that cannot
     * be stored (out of memory) is not sent: the text stays in the box, no
     * image is attached and nothing launches. */
    if ((d->conv.msg_count == 0 &&
         ai_conv_add(&d->conv, AI_ROLE_SYSTEM, "") != 0) ||
        ai_conv_add(&d->conv, AI_ROLE_USER, input) != 0) {
        chat_msg_append(&d->msg_list, CHAT_ITEM_STATUS,
                        "[out of memory starting the AI request]");
        if (d->hChatList) chat_listview_invalidate(d->hChatList);
        if (ends_runcmd_batch)
            ai_chat_maybe_start_next_batch(d);
        secure_zero(input, input_len);
        free(input);
        return VSS_LAUNCH_FAILED;
    }
    d->input_base_h = 0;   /* the next message starts with a one-line box */
    ai_input_set_utf8(d->hInput, "");

    /* Display user message in ChatListView */
    chat_msg_append(&d->msg_list, CHAT_ITEM_USER, input);
    if (d->hChatList) {
        chat_listview_invalidate(d->hChatList);
        chat_listview_scroll_to_bottom(d->hChatList);
    }

    /* Attach pending image to the user message just added */
    if (d->pending_attachment) {
        int last = d->conv.msg_count - 1;
        if (last >= 0 && d->conv.messages[last].role == AI_ROLE_USER) {
            d->conv.messages[last].attachment =
                ai_attachment_dup(d->pending_attachment);
        }
    }


    ai_chat_update_context_bar(d);

    d->stream_display_start = -1;
    ai_chat_start_indicator(d, "thinking");

    const int launched = ai_chat_launch_stream_thread(d, "user");

    /* The finish above starts no next batch (a request was to follow). When
     * the launch failed, an approved batch waiting behind the one that ended
     * must not be stranded; a no-op while the stream is busy. */
    if (ends_runcmd_batch)
        ai_chat_maybe_start_next_batch(d);

    /* Clear pending attachment after thread is launched */
    ai_attachment_free(&d->pending_attachment);

    secure_zero(input, input_len);
    free(input);
    return launched ? VSS_SENT : VSS_LAUNCH_FAILED;
}

void ai_chat_send_user_message(AiChatData *d)
{
    (void)ai_chat_send_user_message_ex(d, 0);
}

/* The Stop branch of the Send/Stop button: cancel a running dispatch (a stop by
 * hand is an attended round) or the streaming reply. The caller adds
 * voice_on_chat_stop() when a person pressed the button. */
void ai_chat_stop_work(AiChatData *d)
{
    if (!d) return;
    if (d->dispatch_active) {
        /* Stopping a batch by hand is an attended round. Marked
         * before the cancel so its continue message resets the
         * unattended-round count; reset directly as well, since a
         * cancel that sends no continue message would not. */
        if (d->active_state) {
            CmdBatch *running = cmd_batch_find(
                &d->active_state->batches, d->dispatch_batch_id);
            if (running) running->user_acted = 1;
        }
        ai_chat_dispatch_cancel(d, "[command queue stopped]", 1,
                                runcmd_path_plan(RUNCMD_PATH_STOP).cause);
        ai_rounds_user_message(d->active_state);
        if (d->hChatList)
            chat_listview_scroll_to_bottom(d->hChatList);
    } else if (ACTIVE_BUSY(d)) {
        ai_chat_cancel_active_stream(d);
        chat_msg_append(&d->msg_list, CHAT_ITEM_STATUS,
            "[cancelled]");
        if (d->hChatList) {
            chat_listview_invalidate(d->hChatList);
            chat_listview_scroll_to_bottom(d->hChatList);
        }
    }
    ai_chat_voice_turn_check(d);
}

/* Send a follow-up user turn after a batch finishes running and launch a
 * fresh stream for it. msg_text is the continue message body (built by
 * the caller via ai_build_continue_text() -- rule 4). `unattended` is 1 when
 * the batch that just finished ran without the user acting on it by hand
 * (CmdBatch.user_acted == 0): it counts towards the Auto-approve round cap,
 * while an attended batch resets the count (ai_rounds_continue()).
 * Returns 0 when a stream was launched (or the text was queued to ride the
 * relaunch of an open run_command turn), -1 when nothing launched. */
int ai_chat_send_continue_message(AiChatData *d, const char *msg_text,
                                  int unattended)
{
    if (!d || !d->active_state || d->active_state->busy) return -1;
    if (!msg_text || !msg_text[0]) return -1;

    /* Through the door like every Nutshell USER turn. Queued behind an open
     * run_command turn (1): nothing launches, the text rides the relaunch.
     * Failed (-1): nothing launches either, a request without its text would end on the assistant's turn. */
    const int note_rc = ai_chat_owner_add_note(d, d->active_state, msg_text);
    if (note_rc != 0) {
        if (note_rc < 0) {
            chat_msg_append(&d->msg_list, CHAT_ITEM_STATUS,
                "[the command results could not be stored: Nutshell ran out "
                "of memory]");
            if (d->hChatList) chat_listview_invalidate(d->hChatList);
        }
        /* Nothing launched, so the stream that would have ended in
         * ai_chat_maybe_start_next_batch() never runs: an approved batch
         * waiting behind this one must not be stranded. No-op while a
         * dispatch runs or a stream is busy. */
        ai_chat_maybe_start_next_batch(d);
        return note_rc < 0 ? -1 : 0;   /* 1: the text rides the relaunch */
    }

    ai_rounds_continue(d->active_state, unattended);

    ai_chat_start_indicator(d, "continuing");

    if (ai_chat_launch_stream_thread(d, "continue")) return 0;
    /* The launch failed (it said so in a status row): no stream will end in
     * ai_chat_maybe_start_next_batch(), so an approved batch waiting behind
     * this one starts here, not never. */
    ai_chat_maybe_start_next_batch(d);
    return -1;
}

int ai_chat_send_tool_results(AiChatData *d, int unattended)
{
    if (!d || !d->active_state || d->active_state->busy) return 0;

    ai_rounds_continue(d->active_state, unattended);

    /* Notes the finish could not store ahead of the results (R47): a note
     * that cannot be stored stays queued. */
    (void)ai_conv_flush_notes(&d->conv, &d->active_state->notes);

    ai_chat_start_indicator(d, "continuing");

    ai_chat_launch_stream_thread(d, "continue");
    /* The launch sets busy only when a stream really started; a failure has
     * said so in a status row (launch_failed). */
    return d->active_state->busy ? 1 : 0;
}

#endif /* _WIN32 */
