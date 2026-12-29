/* The command dispatcher: batch resolution, and the prompt-gated tick that
 * sends approved commands to the active session one at a time, watches for
 * their completion and hands the output back to the model. */
#ifdef _WIN32
#include <winsock2.h>   /* Must come before windows.h */
#endif

#include "ai_chat_internal.h"
#include "ai_conv_guard.h"
#include "term_origin.h"
#include "utf8_cut.h"

#ifdef _WIN32
#include <stdio.h>

/* Resolve which batch a card-action WM_COMMAND targets: lParam is the
 * batch id the card posted (chat_listview.c tags every card action with
 * item->u.cmd.batch), or 0 to mean "the oldest batch still needing the
 * user" -- used by handlers that can't supply a specific id (the
 * integration harness; see docs/superpowers/specs/
 * 2026-09-09-pending-command-batches.md). NULL if there's no active
 * session or no such batch. Every card action comes through here, so this is
 * also where the batch learns the connection its next approval is for: the one
 * attached as the user clicks, not the one the card was made in. */
CmdBatch *ai_chat_resolve_batch(AiChatData *d, LPARAM lParam)
{
    if (!d || !d->active_state) return NULL;
    int id = (int)lParam;
    CmdBatch *batch = id ? cmd_batch_find(&d->active_state->batches, id)
                         : cmd_batch_first_pending(&d->active_state->batches);
    if (batch) batch->q.conn = active_conn(d);
    return batch;
}

AiConversation *ai_chat_owner_conv(AiChatData *d, AiSessionState *owner)
{
    return (owner == d->active_state) ? &d->conv : &owner->conv;
}

int ai_chat_owner_add_note(AiChatData *d, AiSessionState *owner,
                           const char *text)
{
    if (!d || !text) return -1;
    AiConversation *conv = owner ? ai_chat_owner_conv(d, owner) : &d->conv;
    AiNoteQueue *q = owner ? &owner->notes : NULL;
    const int defer = owner &&
        ai_stream_table_find_owner(&d->streams, owner) != NULL;
    const int rc = ai_conv_add_user_note(conv, q, defer, text);
    if (rc < 0)   /* the note's text is never logged */
        DLOG(DLOG_AI, DLOG_WARN, 0, "note.door_failed",
             "rc=%d defer=%d displayed=%d", rc, defer,
             (!owner || owner == d->active_state) ? 1 : 0);
    return rc;
}

/* Record a finished batch in the owner's run log: a command batch's rows, or a
 * tool card's one settled row (keyed by its call id, with the outcome the card
 * ended with: CmdBatch.tool_outcome). An empty queue or an allocation failure
 * records nothing (the log refuses). */
static void batch_record(AiChatData *d, AiSessionState *owner,
                         const CmdBatch *batch, int batch_ending)
{
    if (!d || !owner || !batch) return;
    if (cmd_batch_is_tool(batch)) {
        (void)cmd_run_log_record_tool(&owner->run_log, batch,
                                      batch->tool_outcome);
        return;
    }
    /* The hash is the one the batch took from its reply when it was created
     * (CmdBatch.reply_hash), not read from a conversation now: a tab switch
     * has already moved the working copy away, and Retry may have replaced
     * the reply. */
    (void)cmd_run_log_record(&owner->run_log, batch, batch->reply_hash,
                             batch_ending);
}

void ai_chat_batch_remove_recorded(AiChatData *d, AiSessionState *owner,
                                   CmdBatch *batch, int batch_ending)
{
    if (!d || !owner || !batch) return;
    const int id = batch->id;   /* batch is freed by the remove below */
    batch_record(d, owner, batch, batch_ending);
    cmd_batch_remove(&owner->batches, id);
}

void ai_chat_batch_record_oldest_if_full(AiChatData *d, AiSessionState *owner)
{
    if (!d || !owner || owner->batches.count < CMD_BATCH_MAX) return;
    /* cmd_batch_add() evicts b[0] and frees it. */
    CmdBatch *oldest = owner->batches.b[0];
    batch_record(d, owner, oldest, 1);
    /* The displayed owner's live rows end as the record says: an approved
     * row never sent reads "not run", not "queued", and a running one
     * "unfinished". The caller settles the rows after the add. */
    if (owner == d->active_state && !cmd_batch_is_tool(oldest))
        chat_msg_batch_sync_run(&d->msg_list, oldest->id, &oldest->q, 1);
}

void ai_chat_batch_settle_rows(AiChatData *d, CmdBatch *batch)
{
    if (!d || !batch) return;
    batch->settled = 1;
    chat_msg_batch_settle(&d->msg_list, batch->id);
    ai_chat_voice_busy_changed(d);   /* a card finishing frees the mic button; after `settled`, so the idle check sees it */
}

/* Once every entry in a batch has been decided (chat_approval_all_decided
 * -- PENDING is the only thing that blocks this; BLOCKED counts as
 * decided), render its command items inline (chat_msg_batch_settle) and,
 * if nothing in it is left to run, remove the batch itself. A batch with
 * an approved-but-not-yet-sent entry stays in the set and starts here: this is
 * the one place a decided card starts, whatever decided its last row (Run, one
 * row's yes or no, a lowered ceiling, Auto-approve), so none is left with
 * approved rows nobody starts. ai_chat_dispatch_tick() removes it once
 * execution actually finishes, since its ApprovalQueue is
 * still needed to drive that. Always follows up with a re-layout
 * (chat_listview_invalidate), since WM_PAINT does not recalc_layout on
 * its own. */
void ai_chat_settle_batch_if_done(AiChatData *d, CmdBatch *batch)
{
    if (!d || !batch) return;
    if (!chat_approval_all_decided(&batch->q)) return;

    /* Still runnable: a command approved but not sent, or sent and still
     * running (EXECUTING): the batch must not be removed under the dispatcher. */
    int has_runnable = !cmd_batch_finished(batch);

    /* A tool batch is never removed with its call unanswered (spec decision
     * 20: every removal answers the slot). Run and Deny have already
     * answered by now, so this is a read-back that changes nothing; it only
     * acts for a caller that forgot. chat_approval_next_approved() skips a
     * tool entry, so has_runnable is 0 and no dispatch or continue follows. */
    if (cmd_batch_is_tool(batch))
        (void)ai_chat_tool_slot_answer(d, batch, TOOL_DECISION_NOT_APPROVED);

    /* A run_command batch with nothing left to run ends through the one
     * finish (it settles the rows itself); a Deny all starts no request. */
    if (!has_runnable && d->active_state && batch->runcmd) {
        ai_chat_runcmd_finish(d, d->active_state, batch,
                              runcmd_path_plan(RUNCMD_PATH_DECIDED).cause);
        if (d->hChatList) chat_listview_invalidate(d->hChatList);
        return;
    }

    ai_chat_batch_settle_rows(d, batch);
    if (has_runnable)
        ai_chat_dispatch_start(d, batch->id);
    else if (d->active_state)
        ai_chat_batch_remove_recorded(d, d->active_state, batch, 1);
    if (d->hChatList) chat_listview_invalidate(d->hChatList);
}

/* ---- run_command: answering a reply that has no batch (spec decisions 5, 7, 25) ---- */

/* A status row where the owner is displayed; a background owner has no list
 * to draw into: the row is in its run log (runcmd_store_results), and the
 * rebuild draws it. */
static void owner_status_row(AiChatData *d, const AiSessionState *owner,
                             const char *text)
{
    if (!d || owner != d->active_state) return;
    chat_msg_append(&d->msg_list, CHAT_ITEM_STATUS, text);
    if (d->hChatList) chat_listview_invalidate(d->hChatList);
}

/* Fit `res` (n results, heap) and store them against the owner's open tool
 * turn; age, flush the owner's notes and say what happened: the
 * row for the store's return and `cause_row` (RUNCMD_ROW_NONE: none) when the
 * results are stored. Each row is shown when the owner is displayed and, with
 * the turn kept, recorded in the owner's run log keyed to that reply (R64), so
 * a rebuild or a background owner's later display draws it under its reply.
 * `no_card` is 1 for a reply answered without a card (the record then says the
 * live view drew none of its run_command calls, and the rebuild draws none),
 * 0 for the results of a card's batch.
 * The caller frees `res` and each content. Returns the store's return (0, 1,
 * negative: out of memory). */
static int runcmd_store_results(AiChatData *d, AiSessionState *owner,
                                AiToolResult *res, int n,
                                RunCmdStatusRow cause_row, int cause_n,
                                int no_card)
{
    AiConversation *conv = ai_chat_owner_conv(d, owner);
    const AiMessage *turn = ai_conv_open_tool_turn(conv);
    if (!turn) return -1;
    /* Everything read from the turn is taken now: a negative return frees it,
     * and the append grows (and moves) the message array, so `turn` is not
     * read after the store. */
    const int reply_msg = (int)(turn - conv->messages);
    const AiToolCall *turn_calls = turn->tool_calls;
    const uint32_t reply_hash = cmd_run_log_reply_hash(
        ai_msg_content(turn), turn->content_len, turn->tool_calls,
        turn->n_tool_calls);
    /* The budget uses the panel's current model (the one the next request
     * goes to), never a background owner's conv.model (Part A review item 4). */
    const size_t snap = ai_conv_has_snapshot(conv) ? conv->snapshot_len : 0;
    runcmd_fit(res, n,
               runcmd_request_estimate(conv, d->provider, RUNCMD_TOOLS_ESTIMATE, snap),
               runcmd_budget(AI_BODY_MAX, d->context_limit));
    /* The stored turn's calls, in result order: without them no part is
     * recognised as run_command (framed, aged, exempt from the cap). A negative
     * return frees the turn, so nothing below reads it. */
    const int rc = agentic_add_tool_results(conv, turn_calls, res, n);
    if (rc >= 0) runcmd_age_results(conv);
    (void)ai_conv_flush_notes(conv, &owner->notes);

    char rows[CMD_RUN_STATUS_ROWS][CMD_RUN_STATUS_MAX];
    const char *texts[CMD_RUN_STATUS_ROWS];
    int nt = 0;
    RunCmdStatusRow kinds[2];
    int ks = 0;
    if (rc == 1) kinds[ks++] = RUNCMD_ROW_REDUCED;
    else if (rc < 0) kinds[ks++] = RUNCMD_ROW_STORE_FAILED;
    if (rc >= 0 && cause_row != RUNCMD_ROW_NONE) kinds[ks++] = cause_row;
    for (int k = 0; k < ks; k++) {
        if (runcmd_status_text(kinds[k], cause_n, rows[nt], sizeof(rows[nt])) == 0)
            continue;
        owner_status_row(d, owner, rows[nt]);
        texts[nt] = rows[nt];
        nt++;
    }
    /* With the turn gone (a negative return) there is no reply to key to. */
    if (rc >= 0 && nt > 0)
        (void)cmd_run_log_record_status(&owner->run_log, reply_msg, reply_hash,
                                        texts, nt, no_card);
    return rc;
}

static void free_results(AiToolResult *res, int n)
{
    if (!res) return;
    for (int i = 0; i < n; i++) free(res[i].content);
    free(res);
}

void ai_chat_runcmd_answer_reply(AiChatData *d, AiSessionState *owner,
                                 RunCmdReply *r, RunCmdCause cause)
{
    if (!r) return;
    if (!d || !owner) { runcmd_reply_free(r); return; }
    const int n = r->n_calls;
    /* 16 + 48 results is far too large for the stack: on the heap. */
    AiToolResult *res = (AiToolResult *)calloc((size_t)(n > 0 ? n : 1), sizeof(*res));
    if (!res || runcmd_build_results(r, NULL, cause, res) != n) {
        free_results(res, n);
        runcmd_reply_free(r);
        /* No answer could be built: fall back to the one that needs no plan,
         * else drop the turn so no call stays unanswered (spec decision 25). */
        ai_chat_runcmd_answer_oom(d, owner);
        return;
    }
    const RunCmdStatusRow row = runcmd_cancel_cause_row(cause, 1);
    /* "N refused" counts every call of the reply: none of them could run. */
    (void)runcmd_store_results(d, owner, res, n, row, n, 1);
    free_results(res, n);
    runcmd_reply_free(r);
}

void ai_chat_runcmd_answer_oom(AiChatData *d, AiSessionState *owner)
{
    if (!d || !owner) return;
    AiConversation *conv = ai_chat_owner_conv(d, owner);
    const AiMessage *turn = ai_conv_open_tool_turn(conv);
    if (!turn) return;
    const int n = turn->n_tool_calls;
    AiToolResult *res = (AiToolResult *)calloc((size_t)n, sizeof(*res));
    if (!res || runcmd_oom_results(turn->tool_calls, n, res) != n) {
        free(res);
        (void)ai_conv_drop_open_tool_turn(conv);
        char row[CMD_RUN_STATUS_MAX];
        if (runcmd_status_text(RUNCMD_ROW_STORE_FAILED, n, row, sizeof(row)) > 0)
            owner_status_row(d, owner, row);
        return;
    }
    (void)runcmd_store_results(d, owner, res, n, RUNCMD_ROW_PLANNER_OOM, n, 1);
    free_results(res, n);
}

/* ---- run_command: the one end of a batch (spec decisions 8, 9 and 10) ---- */

/* Read back the output of the call whose entry is `entry` (once: the capture's
 * own flag makes every later call a no-op). UI thread only: it reads the
 * Terminal. */
static void runcmd_take_entry(AiChatData *d, CmdBatch *batch, int entry)
{
    if (!d || !batch || !batch->runcmd || !d->active_term) return;
    RunCmdCall *call = runcmd_call_for_entry(batch->runcmd, entry);
    if (!call) return;
    (void)runcmd_capture_take(&call->cap, d->active_term, call->command,
                              runcmd_cap_bytes(batch->runcmd->n_slot));
}

void ai_chat_runcmd_finish(AiChatData *d, AiSessionState *owner, CmdBatch *batch,
                           RunCmdCause cause)
{
    if (!d || !owner || !batch) return;
    const int displayed = (owner == d->active_state);
    const int batch_id = batch->id;
    /* Read before the removal below frees the batch. */
    const int user_acted = batch->user_acted;
    const RunCmdReply *r = batch->runcmd;
    int stored = 0;

    if (r && runcmd_cause_captures(cause) && displayed) {
        /* The terminal may be gone (SESSION_ENDED, PANEL_CLOSED): no capture
         * then; the call says "ran; output not captured". Only a displayed
         * owner's terminal is d->active_term. */
        for (int i = 0; i < batch->q.count; i++)
            if (batch->q.entries[i].status == APPROVE_EXECUTING)
                runcmd_take_entry(d, batch, i);
    }

    if (r && runcmd_cause_appends(cause)) {
        const int n = r->n_calls;
        /* 64 results are about 40 KB: on the heap. */
        AiToolResult *res = (AiToolResult *)calloc((size_t)(n > 0 ? n : 1),
                                                   sizeof(*res));
        if (res && runcmd_build_results(r, &batch->q, cause, res) == n) {
            const int rc = runcmd_store_results(d, owner, res, n,
                                                runcmd_cancel_cause_row(cause, 0),
                                                0, 0);
            stored = (rc >= 0);
        } else {
            /* No answer could be built: the one that needs no plan, else the
             * turn is dropped (spec decision 25). Nothing relaunches from it. */
            ai_chat_runcmd_answer_oom(d, owner);
        }
        free_results(res, n);
    }

    if (displayed) {
        chat_msg_batch_sync_run(&d->msg_list, batch_id, &batch->q, 1);
        ai_chat_batch_settle_rows(d, batch);
    }
    ai_chat_batch_remove_recorded(d, owner, batch, 1);   /* frees batch */

    /* A relaunch that fails to launch (out of memory, a refused body, no
     * thread) leaves no request in flight: it takes the same tail as no
     * relaunch, so a batch waiting behind this one is not stranded and the
     * activity line does not keep reading "Executing". */
    int launched = 0;
    if (runcmd_finish_relaunches(cause, displayed, owner->busy, stored))
        launched = ai_chat_send_tool_results(d, !user_acted,
            cause == RUNCMD_CAUSE_RETRY ? active_conn(d) : d->dispatch.conn);
    if (!launched) {
        /* No request follows: the activity line must not keep reading
         * "Executing" for a command that is no longer running. */
        if (displayed && d->activity.phase == ACTIVITY_EXECUTING) {
            chat_activity_reset(&d->activity);
            ai_chat_header_invalidate(d);
            ai_chat_update_context_bar(d);
        }
        /* Nothing launched, so the stream that would have ended in
         * ai_chat_maybe_start_next_batch() never runs: an approved batch
         * waiting behind this one must not be stranded. Only a cause that
         * leaves the session in place asks (a teardown cause never does: the
         * session is being left or freed). Its own guards make it a no-op
         * while a dispatch runs or a stream is busy; a background owner is
         * never started here. */
        if (displayed && runcmd_cause_starts_next(cause))
            ai_chat_maybe_start_next_batch(d);
    }
    if (displayed && d->hChatList) chat_listview_invalidate(d->hChatList);
}

/* ---- Tool cards (trust boundary spec decisions 14, 15, 20, 22) ---- */

/* Answer the decision slot of tool call (stream_id, gen). NONE when the
 * stream is gone. */
static ToolDecision tool_slot_answer_ids(AiChatData *d, unsigned stream_id,
                                         unsigned gen, ToolDecision answer)
{
    if (!d || stream_id == 0) return TOOL_DECISION_NONE;
    AiStream *s = ai_stream_table_find(&d->streams, stream_id, NULL);
    if (!s) return TOOL_DECISION_NONE;
    return tool_decision_answer(&s->decision, gen, answer);
}

ToolDecision ai_chat_tool_slot_answer(AiChatData *d, const CmdBatch *batch,
                                      ToolDecision answer)
{
    if (!batch || !cmd_batch_is_tool(batch)) return TOOL_DECISION_NONE;
    return tool_slot_answer_ids(d, batch->tool_stream_id, batch->tool_gen,
                                answer);
}

/* Label every row of displayed batch `batch_id` from the slot's outcome. */
static void tool_rows_set_outcome(AiChatData *d, int batch_id, ToolDecision res)
{
    for (ChatMsgItem *it = d->msg_list.head; it; it = it->next) {
        if (it->type != CHAT_ITEM_COMMAND || !it->u.cmd.tool ||
            it->u.cmd.batch != batch_id)
            continue;
        chat_msg_set_tool_outcome(it, (int)res);
        it->dirty = 1;
    }
}

/* The displayed session has stopped waiting on a card: the activity line goes
 * back to Processing, but only from Waiting, so a Stop or error that already
 * moved it on is left alone. */
static void tool_wait_over(AiChatData *d)
{
    if (d->activity.phase != ACTIVITY_WAITING) return;
    chat_activity_set_phase(&d->activity, ACTIVITY_PROCESSING,
                            (float)GetTickCount() / 1000.0f);
}

/* ---- change_settings (Task 7; spec 6.6) ------------------------------------ */

void ai_tool_decide_msg_free(AiToolDecideMsg *m)
{
    if (!m) return;
    free(m->settings);
    free(m);
}

/* The panel behind `hwnd`, or NULL when it was destroyed meanwhile (the apply
 * calls back into the panel's own setters, which may rebuild or close it). */
static AiChatData *panel_reload(HWND hwnd)
{
    if (!hwnd || !IsWindow(hwnd)) return NULL;
    return (AiChatData *)(LONG_PTR)GetWindowLongPtr(hwnd, GWLP_USERDATA);
}

static int policy_same(CmdPolicy a, CmdPolicy b)
{
    cmd_policy_clamp(&a);
    cmd_policy_clamp(&b);
    return a.allowed == b.allowed && a.unattended == b.unattended;
}

/* The debug log line of one change (spec 6.10): keys, tiers and outcomes at
 * Info; the values only at Debug. Never a secret: the allow list holds none. */
static void settings_log(unsigned stream_id, const AiSettingsPlan *plan, int decision, int saved)
{
    char items[256];
    size_t o = 0;
    items[0] = '\0';
    for (int i = 0; i < plan->n && i < AIS_CHANGES_MAX; i++) {
        const AiSettingsPlanItem *it = &plan->items[i];
        if (!it->e || o + 2 >= sizeof(items)) continue;
        int w = snprintf(items + o, sizeof(items) - o, "%s%s:%c:%d", o ? "," : "", it->e->key,
                         "ABCN"[(int)it->tier & 3], (int)it->outcome);
        if (w < 0 || (size_t)w >= sizeof(items) - o) break;
        o += (size_t)w;
    }
    DLOG(DLOG_AI, DLOG_INFO, 0, "ai.settings_change", "stream=%u decision=%d saved=%d items=%s",
         stream_id, decision, saved, items);
    for (int i = 0; i < plan->n && i < AIS_CHANGES_MAX; i++) {
        const AiSettingsPlanItem *it = &plan->items[i];
        if (!it->e) continue;
        char a[96], b[96];
        a[0] = b[0] = '\0';
        (void)ai_settings_value_text(it->e, &it->old_v, a, sizeof a);
        (void)ai_settings_value_text(it->e, &it->new_v, b, sizeof b);
        DLOG(DLOG_AI, DLOG_DEBUG, 0, "ai.settings_change.value", "setting=%s old=%s new=%s",
             it->e->key, a, b);
    }
}

/* The slot was answered first and that answer won (RUN or APPROVED): now apply
 * what is left of `plan`, record Undo, write the result and a fresh snapshot
 * into the stream and only then set the flag its thread waits for. `recheck`
 * is 1 for a card (the values and the context may have moved while it was up).
 * What happened to each item stays on `plan` (its outcome), which the caller reads.
 * host.apply re-enters the panel (apply_settings_now), so nothing of `d` is held
 * across it: the panel is looked up again afterwards. */
static void settings_apply_and_report(AiChatData *d, AiSessionState *owner, unsigned stream_id,
                                      AiSettingsPlan *plan, const char *call_id, int recheck,
                                      int decision)
{
    HWND hwnd = d->hwnd;
    const AiSettingsHost host = d->settings_host;
    char callid[AI_TOOL_ID_MAX];
    snprintf(callid, sizeof callid, "%s", call_id ? call_id : "");

    if (recheck && host.recheck) {
        AiSettingsCtx now;
        const int disp = (owner == d->active_state);
        memset(&now, 0, sizeof now);
        now.live = disp ? d->approval_q.policy : owner->policy;
        now.attended = 1;
        now.displayed = disp;
        now.enabled = d->settings_tool_enabled;
        now.settings_open = host.settings_open ? host.settings_open(host.ctx) : 0;
        now.session_serial = ai_session_serial(owner);
        (void)host.recheck(plan, &now, host.ctx);
    }
    int n_nonlive = 0, has_live = 0;
    for (int i = 0; i < plan->n && i < AIS_CHANGES_MAX; i++) {
        const AiSettingsPlanItem *it = &plan->items[i];
        if (it->outcome != AIS_OUT_PENDING || !it->e) continue;
        if (it->e->live) has_live = 1; else n_nonlive++;
    }
    int saved = 1;
    if (n_nonlive > 0 && host.apply) saved = host.apply(plan, host.ctx);

    d = panel_reload(hwnd);
    if (!d) return;   /* the panel went; the thread sees its abort */
    if (has_live) {
        /* The live session item is the panel's own: the code the status strip uses
         * (the card was the confirmation, so no box). Only for the session the card
         * was built for, and only if its policy is still the one the card showed. */
        const AiSettingsPlanItem *li = NULL;
        for (int i = 0; i < plan->n && i < AIS_CHANGES_MAX; i++)
            if (plan->items[i].outcome == AIS_OUT_PENDING && plan->items[i].e &&
                plan->items[i].e->live) { li = &plan->items[i]; break; }
        if (li && owner == d->active_state && ai_session_serial(owner) == plan->session_serial &&
            policy_same(d->approval_q.policy, li->old_v.p)) {
            ai_chat_apply_policy_change(d, li->new_v.p);
            ai_settings_plan_set_live(plan, 1, NULL);
        } else {
            ai_settings_plan_set_live(plan, 0, "the session changed while the card was up");
        }
    }
    /* The call's record: its applied items (Undo) and the rows that follow its answer,
     * so a rebuilt display shows them again. Only a call with something to keep
     * allocates the log. */
    AiSettingsUndoRec *rec = NULL;
    if (!owner->settings_undo && ai_settings_call_has_rows(plan, !saved))
        owner->settings_undo = (struct AiSettingsUndoLog *)calloc(1, sizeof(AiSettingsUndoLog));
    if (owner->settings_undo)
        rec = ai_settings_call_record(owner->settings_undo, callid, plan, !saved);

    const int displayed = (owner == d->active_state);
    settings_log(stream_id, plan, decision, saved);

    /* The result and the new snapshot go in before the flag. */
    AiStream *stream = ai_stream_table_find(&d->streams, stream_id, NULL);
    if (stream) {
        char note[AI_TOOL_PART_NOTE_MAX];
        (void)ai_settings_result_note(plan, note, sizeof note);
        if (saved)
            snprintf(stream->settings_result, sizeof stream->settings_result, "%s", note);
        else
            snprintf(stream->settings_result, sizeof stream->settings_result,
                     "Applied but not saved: the config file could not be written, so the "
                     "change is lost when Nutshell closes. %s", note);
        if (host.snapshot)
            host.snapshot(&stream->settings_snap,
                          displayed ? d->approval_q.policy : owner->policy, host.ctx);
        ai_stream_settings_done_set(stream);
    }

    if (displayed && rec) {
        /* The same rows a rebuilt display makes from the record: the one with the Undo
         * button (named by the record's serial), then the call's other rows. */
        char row[AIS_ROW_TEXT_MAX], key[48];
        if (rec->n > 0 && ai_settings_undo_rec_text(rec, row, sizeof row) > 0) {
            ChatMsgItem *crow = chat_msg_append(&d->msg_list, CHAT_ITEM_STATUS, row);
            if (crow && ai_settings_undo_key(rec->serial, key, sizeof key) > 0)
                chat_msg_set_undo(crow, key, CHAT_UNDO_SHOWN);
        }
        for (int x = 0; x < 3; x++)
            if (ai_settings_rec_extra_row(rec, x, row, sizeof row) > 0)
                chat_msg_append(&d->msg_list, CHAT_ITEM_STATUS, row);
        if (d->hChatList) chat_listview_invalidate(d->hChatList);
    }
}

/* A change_settings request arrived (AI_TOOL_DECIDE_SETTINGS). Frees `m`. */
static void on_settings_decide(AiChatData *d, AiToolDecideMsg *m, AiStream *stream,
                               AiSessionState *owner, int displayed)
{
    /* The attempt is counted whatever happens next (the limit is per user message). */
    owner->settings_change_count++;
    AiSettingsRequest *req = m->settings;
    const AiSettingsHost *host = &d->settings_host;
    if (!d->has_settings_host || !host->plan || !req) {
        if (tool_decision_answer(&stream->decision, m->gen, TOOL_DECISION_RUN) == TOOL_DECISION_RUN) {
            snprintf(stream->settings_result, sizeof stream->settings_result,
                     "Not applied: changing settings is not available here.");
            ai_stream_settings_done_set(stream);
        }
        ai_tool_decide_msg_free(m);
        return;
    }
    const CmdPolicy p = displayed ? d->approval_q.policy : owner->policy;
    const int capped = ai_tool_rounds_attended(owner, m->stream_id, m->loop_iter,
                                               stream->tool_auto_rounds);
    AiSettingsCtx ctx;
    memset(&ctx, 0, sizeof ctx);
    ctx.live = p;
    ctx.attended = !displayed || capped;
    ctx.displayed = displayed;
    ctx.enabled = d->settings_tool_enabled;   /* the stream's registry may be older than the switch */
    ctx.settings_open = host->settings_open ? host->settings_open(host->ctx) : 0;
    ctx.session_serial = ai_session_serial(owner);

    AiSettingsPlan *plan = (AiSettingsPlan *)calloc(1, sizeof(*plan));
    if (!plan) {
        (void)tool_decision_answer(&stream->decision, m->gen, TOOL_DECISION_NOT_APPROVED);
        ai_tool_decide_msg_free(m);
        return;
    }
    const int left = host->plan(req, &ctx, plan, host->ctx);

    if (left <= 0 || !plan->needs_card) {
        /* Nothing to ask: refused whole, nothing left, or every item runs on its own
         * (tier A, or B with nobody to watch). Claim the slot first; only a won
         * claim applies. A tier C item is never here: decide() asks for it whatever
         * the policy says, and the generic Auto-approve gate is not consulted. */
        if (tool_decision_answer(&stream->decision, m->gen, TOOL_DECISION_RUN) == TOOL_DECISION_RUN) {
            /* A tier B item that ran with nobody asked is an unattended round, as on the ASK path. */
            if (displayed)
                for (int i = 0; i < plan->n && i < AIS_CHANGES_MAX; i++)
                    if (plan->items[i].outcome == AIS_OUT_PENDING && plan->items[i].tier == AIS_TIER_B) {
                        ai_tool_rounds_ran_unattended(owner, m->stream_id, m->loop_iter);
                        break;
                    }
            char call_id[AI_TOOL_ID_MAX];
            snprintf(call_id, sizeof call_id, "%s", m->call_id);
            const unsigned sid = m->stream_id;
            ai_tool_decide_msg_free(m);
            m = NULL;
            settings_apply_and_report(d, owner, sid, plan, call_id, 0, (int)TOOL_DECISION_RUN);
        }
        free(plan);
        ai_tool_decide_msg_free(m);
        return;
    }

    /* A card. A tool batch never evicts another card. */
    if (cmd_batch_full(&owner->batches)) {
        (void)tool_decision_answer(&stream->decision, m->gen, TOOL_DECISION_TOO_MANY);
        free(plan);
        ai_tool_decide_msg_free(m);
        return;
    }
    CmdBatch *b = cmd_batch_add(&owner->batches, NULL, NULL);
    if (b) ai_chat_voice_busy_changed(d);
    if (!b) {
        (void)tool_decision_answer(&stream->decision, m->gen, TOOL_DECISION_NOT_APPROVED);
        free(plan);
        ai_tool_decide_msg_free(m);
        return;
    }
    b->tool_stream_id = m->stream_id;
    b->tool_gen = m->gen;
    m->call_id[sizeof(m->call_id) - 1] = '\0';
    snprintf(b->tool_call_id, sizeof(b->tool_call_id), "%s", m->call_id);

    /* One approval row per pending change (the card lays out up to 16 rows),
     * widening ones first (ai_settings_card_items). A row's details are far
     * longer than the approval entry's note: the entry keeps a cut copy, and
     * the chat item gets them whole, made from the plan (so a rebuilt display
     * has them too: the plan, the provider and the session label stay on the
     * batch). */
    char row[sizeof(((ApprovalEntry *)0)->command)];
    char detail[AIS_CARD_DETAIL_MAX + 128];
    char provider[64], label[160];
    provider[0] = label[0] = '\0';
    if (host->provider) host->provider(provider, sizeof provider, host->ctx);
    if (host->session_label) host->session_label(label, sizeof label, host->ctx);
    const char *opening = ai_settings_card_opening(plan);
    int nrows = 0, rows_ok = 1;
    {
        int ord[AIS_CHANGES_MAX];
        nrows = ai_settings_card_items(plan, ord);
        for (int k = 0; k < nrows; k++) {
            (void)ai_settings_card_item_row(plan, k, row, sizeof row);
            (void)ai_settings_card_item_detail(plan, k, provider, label, detail, sizeof detail);
            if (chat_approval_add_tool(&b->q, row, detail, (CmdSafetyLevel)m->safety) < 0) {
                rows_ok = 0;
                break;
            }
        }
    }
    if (!rows_ok || nrows <= 0) {
        (void)tool_decision_answer(&stream->decision, m->gen, TOOL_DECISION_NOT_APPROVED);
        cmd_batch_remove(&owner->batches, b->id);
        free(plan);
        ai_tool_decide_msg_free(m);
        return;
    }
    b->settings_plan = plan;   /* the batch owns it now */
    /* The card's look and opening line live on the batch too: a rebuilt display
     * (tab switch, undock) makes its rows again from it. */
    b->settings_card = 1;
    b->settings_tone = (int)plan->tone;
    snprintf(b->settings_opening, sizeof b->settings_opening, "%s", opening ? opening : "");
    snprintf(b->settings_provider, sizeof b->settings_provider, "%s", provider);
    snprintf(b->settings_session, sizeof b->settings_session, "%s", label);

    if (displayed) {
        chat_msg_append_batch_items(&d->msg_list, b);   /* the rows' details come from the plan */
        chat_activity_set_phase(&d->activity, ACTIVITY_WAITING,
                                (float)GetTickCount() / 1000.0f);
        if (d->hChatList) chat_listview_reset_cmd_expand(d->hChatList);
        ai_chat_relayout(d);
        if (d->hChatList) chat_listview_invalidate(d->hChatList);
        ai_chat_voice_card_posted(d, m->name);
    } else {
        owner->activity_phase = (int)ACTIVITY_WAITING;
    }
    ai_tool_decide_msg_free(m);
}

/* Run (APPROVED) or Deny (NOT_APPROVED) on a tool card. Spec decision 20,
 * "Order of operations": answer the slot FIRST and read the CAS result; the
 * rows are labelled from that result (a click after the thread expired or
 * cancelled the call says so, never "approved"); only then is the entry
 * marked and the batch settled and removed. No dispatch and no continue
 * message: chat_approval_next_approved() skips a tool entry. */
void ai_chat_tool_card_answer(AiChatData *d, CmdBatch *batch, ToolDecision answer)
{
    if (!d || !batch || !d->active_state) return;
    const int run = (answer == TOOL_DECISION_APPROVED);
    const int batch_id = batch->id;

    /* A settings card: the plan is taken off the batch (the settle below frees the
     * batch) and applied after it, once the slot answer has won. */
    AiSettingsPlan *splan = batch->settings_plan;
    batch->settings_plan = NULL;
    char scall[AI_TOOL_ID_MAX];
    snprintf(scall, sizeof scall, "%s", batch->tool_call_id);
    const unsigned sstream = batch->tool_stream_id;
    AiSessionState *sowner = d->active_state;
    HWND shwnd = d->hwnd;

    const ToolDecision res = ai_chat_tool_slot_answer(d, batch, answer);
    batch->tool_outcome = (int)res;
    tool_rows_set_outcome(d, batch_id, res);

    for (int i = 0; i < batch->q.count; i++) {
        if (!batch->q.entries[i].tool) continue;
        if (run) chat_approval_approve(&batch->q, i);
        else     chat_approval_deny(&batch->q, i);
    }
    for (ChatMsgItem *it = d->msg_list.head; it; it = it->next) {
        if (it->type == CHAT_ITEM_COMMAND && it->u.cmd.tool &&
            !it->u.cmd.settled && it->u.cmd.batch == batch_id)
            it->u.cmd.approved = run ? 1 : 0;
    }

    /* A Run the thread actually took is an attended round. */
    if (run && res == TOOL_DECISION_APPROVED)
        ai_tool_rounds_reset(d->active_state);

    ai_chat_settle_batch_if_done(d, batch);   /* frees batch */

    tool_wait_over(d);
    if (splan) {
        /* The answer won: re-check, apply, report. Approve only: a Don't apply
         * has nothing to do (the thread builds its own note). host.apply calls
         * back into the panel, so `d` is looked up again afterwards. */
        if (run && res == TOOL_DECISION_APPROVED) {
            /* The chip of a row says what happened to its change, which only the recheck
             * and the write know: the rows were labelled from the slot's answer above,
             * so relabel each from its item's outcome (row k is item ord[k]). */
            int ord[AIS_CHANGES_MAX];
            const int nord = ai_settings_card_items(splan, ord);
            settings_apply_and_report(d, sowner, sstream, splan, scall, 1,
                                      (int)TOOL_DECISION_APPROVED);
            /* The run log's record of the card (made when it settled) learns each
             * item's result too, so a rebuilt display shows the same chips. */
            int item_out[AIS_CHANGES_MAX];
            for (int k = 0; k < nord; k++)
                item_out[k] = splan->items[ord[k]].outcome == AIS_OUT_APPLIED
                                  ? (int)TOOL_DECISION_APPROVED : (int)TOOL_DECISION_NOT_APPROVED;
            (void)cmd_run_log_set_tool_outcomes(&sowner->run_log, scall, item_out, nord);
            d = panel_reload(shwnd);
            /* Only the displayed session has these rows on screen. */
            if (d && d->active_state == sowner) {
                int k = 0;
                for (ChatMsgItem *it = d->msg_list.head; it && k < nord; it = it->next) {
                    if (it->type != CHAT_ITEM_COMMAND || !it->u.cmd.tool ||
                        it->u.cmd.batch != batch_id)
                        continue;
                    chat_msg_set_tool_outcome(it, item_out[k]);
                    it->dirty = 1;
                    k++;
                }
                if (d->hChatList) chat_listview_invalidate(d->hChatList);
            }
        }
        free(splan);
        d = panel_reload(shwnd);
        if (!d) return;
    }
    ai_chat_maybe_start_next_batch(d);        /* no-op while the stream is busy */
    ai_chat_voice_turn_check(d);              /* a card answer may leave the chat idle */
}

/* WM_AI_TOOL_DECIDE (spec decision 15). Never waits; frees `m` on every
 * path. */
void ai_chat_on_tool_decide(AiChatData *d, AiToolDecideMsg *m)
{
    if (!m) return;
    m->row[sizeof(m->row) - 1] = '\0';
    m->detail[sizeof(m->detail) - 1] = '\0';

    void *owner_ptr = NULL;
    AiStream *stream = d ? ai_stream_table_find(&d->streams, m->stream_id,
                                                &owner_ptr) : NULL;
    if (!stream) {
        /* Stale: stopped, retried, tab closed or panel rebuilt. The thread
         * sees its own abort flag. */
        ai_tool_decide_msg_free(m);
        return;
    }
    AiSessionState *owner = (AiSessionState *)owner_ptr;
    if (!owner) {
        (void)tool_decision_answer(&stream->decision, m->gen,
                                   TOOL_DECISION_NOT_APPROVED);
        ai_tool_decide_msg_free(m);
        return;
    }
    const int displayed = (owner == d->active_state);

    if (m->kind == AI_TOOL_DECIDE_EXPIRED) {
        /* The thread gave up on the card: its row reads "not run" and the
         * batch goes. */
        CmdBatch *b = NULL;
        for (int bi = 0; bi < owner->batches.count; bi++) {
            CmdBatch *c = owner->batches.b[bi];
            if (c->tool_stream_id == m->stream_id && c->tool_gen == m->gen) {
                b = c;
                break;
            }
        }
        if (b) {
            b->tool_outcome = (int)TOOL_DECISION_EXPIRED;
            if (displayed) tool_rows_set_outcome(d, b->id, TOOL_DECISION_EXPIRED);
            for (int i = 0; i < b->q.count; i++)
                if (b->q.entries[i].tool) chat_approval_deny(&b->q, i);
            if (displayed) {
                ai_chat_settle_batch_if_done(d, b);   /* frees b */
            } else {
                /* A background owner has no rows: its record is the row. */
                ai_chat_batch_remove_recorded(d, owner, b, 0);
            }
        }
        if (displayed) {
            tool_wait_over(d);
            ai_chat_maybe_start_next_batch(d);
        } else if (owner->activity_phase == (int)ACTIVITY_WAITING) {
            owner->activity_phase = (int)ACTIVITY_PROCESSING;
        }
        ai_tool_decide_msg_free(m);
        return;
    }

    if (m->kind == AI_TOOL_DECIDE_SETTINGS) {
        on_settings_decide(d, m, stream, owner, displayed);   /* frees m */
        return;
    }

    if (m->kind != AI_TOOL_DECIDE_ASK) {
        (void)tool_decision_answer(&stream->decision, m->gen,
                                   TOOL_DECISION_NOT_APPROVED);
        free(m);
        return;
    }

    /* The displayed session's live policy, read now, as WM_AI_RESPONSE does
     * for a new batch; a background session is always attended. */
    const CmdPolicy p = displayed ? d->approval_q.policy : owner->policy;
    /* The round key is recorded for every owner, a background one included
     * (it is attended whatever the count says): a later Run click on that
     * card resets the count, and a second call of the same round must still
     * be judged on the count this round started with (decision 22). */
    const int capped = ai_tool_rounds_attended(owner, m->stream_id,
                                               m->loop_iter,
                                               stream->tool_auto_rounds);
    const int attended = !displayed || capped;

    if (tool_gate_decide(m->safety, p, attended) == TOOL_GATE_RUN) {
        (void)tool_decision_answer(&stream->decision, m->gen,
                                   TOOL_DECISION_RUN);
        /* SAFE tools never count. Only a displayed call can run here (a
         * background owner is always attended); the round was recorded by
         * ai_tool_rounds_attended() above. */
        if (displayed && m->safety != TOOL_SAFE)
            ai_tool_rounds_ran_unattended(owner, m->stream_id, m->loop_iter);
        free(m);
        return;
    }

    /* A tool batch never evicts another card. */
    if (cmd_batch_full(&owner->batches)) {
        (void)tool_decision_answer(&stream->decision, m->gen,
                                   TOOL_DECISION_TOO_MANY);
        free(m);
        return;
    }

    /* ASK. When only the round cap forced it, say so once -- only now that
     * a card will follow. */
    if (displayed && tool_gate_decide(m->safety, p, 0) == TOOL_GATE_RUN &&
        ai_tool_rounds_take_pause_row(owner)) {
        char pause_row[96];
        ai_tool_pause_row(pause_row, sizeof(pause_row), stream->tool_auto_rounds);
        chat_msg_append(&d->msg_list, CHAT_ITEM_STATUS, pause_row);
        if (d->hChatList) chat_listview_invalidate(d->hChatList);
    }
    CmdBatch *b = cmd_batch_add(&owner->batches, NULL, NULL);
    if (b) ai_chat_voice_busy_changed(d);
    if (!b) {
        (void)tool_decision_answer(&stream->decision, m->gen,
                                   TOOL_DECISION_NOT_APPROVED);
        free(m);
        return;
    }
    b->tool_stream_id = m->stream_id;
    b->tool_gen = m->gen;
    m->call_id[sizeof(m->call_id) - 1] = '\0';
    snprintf(b->tool_call_id, sizeof(b->tool_call_id), "%s", m->call_id);
    if (chat_approval_add_tool(&b->q, m->row, m->detail,
                               (CmdSafetyLevel)m->safety) < 0) {
        /* Answer the slot first, then drop the batch (decision 20). */
        (void)tool_decision_answer(&stream->decision, m->gen,
                                   TOOL_DECISION_NOT_APPROVED);
        cmd_batch_remove(&owner->batches, b->id);
        free(m);
        return;
    }

    if (displayed) {
        chat_msg_append_batch_items(&d->msg_list, b);
        chat_activity_set_phase(&d->activity, ACTIVITY_WAITING,
                                (float)GetTickCount() / 1000.0f);
        if (d->hChatList) chat_listview_reset_cmd_expand(d->hChatList);
        ai_chat_relayout(d);
        if (d->hChatList) chat_listview_invalidate(d->hChatList);
        ai_chat_voice_card_posted(d, m->name);   /* a card waits for the user */
    } else {
        /* Restored by the session switch (activity_phase). */
        owner->activity_phase = (int)ACTIVITY_WAITING;
    }
    free(m);
}

/* The sweep (spec decision 20: every batch removal answers). Answer every tool
 * card of `state` CANCELLED, oldest first, then remove it: the slot FIRST, so
 * the stream thread's wait ends before the card it was waiting on is gone.
 * The displayed session's rows are labelled from the CAS result (a card the
 * thread had already expired or taken says so; a stream that is already gone
 * reads "cancelled") and settled; a background session has no rows. A command
 * batch is never touched. The batch array shifts down on every remove, so the
 * index only advances past a batch that stays. */
void ai_chat_cancel_tool_batches(AiChatData *d, AiSessionState *state)
{
    if (!d || !state) return;
    const int displayed = (state == d->active_state);
    int swept = 0;

    int i = 0;
    while (i < state->batches.count) {
        CmdBatch *b = state->batches.b[i];
        if (!cmd_batch_is_tool(b)) { i++; continue; }

        const int batch_id = b->id;
        ToolDecision res = ai_chat_tool_slot_answer(d, b, TOOL_DECISION_CANCELLED);
        if (res == TOOL_DECISION_NONE) res = TOOL_DECISION_CANCELLED;
        b->tool_outcome = (int)res;
        if (displayed) {
            tool_rows_set_outcome(d, batch_id, res);
            ai_chat_batch_settle_rows(d, b);
        }
        ai_chat_batch_remove_recorded(d, state, b, 0);   /* records, frees b */
        swept++;
    }
    if (swept == 0) return;

    /* No card is left to wait on. A caller that goes on to stop or restart
     * the stream sets the phase itself (idle or processing); this keeps the
     * line from reading "Waiting for your decision" for one that does not. */
    if (displayed) {
        tool_wait_over(d);
        if (d->hChatList) chat_listview_invalidate(d->hChatList);
    } else if (state->activity_phase == (int)ACTIVITY_WAITING) {
        state->activity_phase = (int)ACTIVITY_PROCESSING;
    }
}

/* Seal the command-marker origin the dispatcher stamped. Only the terminal
 * that was stamped is sealed, and only while it is still active_term (a
 * pointer that changed is never dereferenced). The seal sets dirty on rows it
 * unmarks and the window's dirty-row poll repaints them, so no invalidate. */
void ai_chat_origin_seal(AiChatData *d)
{
    if (!d) return;
    if (d->origin_term && d->origin_term == d->active_term)
        term_origin_seal(d->active_term);
    d->origin_term = NULL;
}

/* CMD_SEND_OK when the whole command and its Enter were taken; else it did not
 * run and a row says why, but for NO_SESSION: the caller ends the batch with the
 * row of an ended session.
 * line_clear_mode is the step's (cmd_dispatch_step()), decided from the same
 * reading as its own no-prefix safety gate and handed in rather than recomputed
 * here, so the prefix actually written can never disagree with the check that
 * decided it was safe to send at all (dispatch_line_clear.h). */
static CmdSendCheck execute_command(AiChatData *d, const char *cmd,
                             DispatchLineClearMode line_clear_mode,
                             RunCmdCall *call)
{
    if (!d || !cmd || !cmd[0]) return CMD_SEND_REFUSED;
    const CmdSendCheck check = cmd_dispatch_send_check(d->active_io, cmd);
    if (check == CMD_SEND_NO_SESSION) {
        /* A run_command call is answered as not run, not "ran". */
        if (call) call->unsent = RUNCMD_UNSENT_NO_SESSION;
        return check;
    }
    /* Defense in depth: even though ai_extract_commands() and
     * chat_approval_add() already refuse a command containing a raw
     * control byte, a UTF-8-encoded C1 control, or a bidi override/isolate
     * character, refuse to write one to the channel here too -- this is
     * the last point before the bytes reach the remote shell. */
    if (check == CMD_SEND_UNSAFE) {
        chat_msg_append(&d->msg_list, CHAT_ITEM_STATUS,
            "[command rejected: control characters inside an EXEC block]");
        if (d->hChatList) chat_listview_invalidate(d->hChatList);
        if (call) call->unsent = RUNCMD_UNSENT_UNSAFE;
        return check;
    }

    /* A run_command call records where its output starts, just before this
     * command's first write (the prefix below, or the command itself). It
     * writes nothing to the terminal. */
    if (call) runcmd_capture_start(&call->cap, d->active_term);

    /* Command marker: stamp the cursor row now, at the moment the dispatcher
     * itself writes the command (never for a line the user typed). Anything
     * still stamped is sealed first, so no stamp outlives its command. */
    ai_chat_origin_seal(d);
    if (term_origin_stamp(d->active_term, cmd))
        d->origin_term = d->active_term;

    /* Clear any existing text on the line before pasting -- but only for a
     * shell known to treat Ctrl+E (end of line) + Ctrl+U (kill to start of
     * line) as the readline line-editing idiom it is. PSReadLine
     * (PowerShell) and cmd.exe both take those two bytes as literal input
     * instead, which used to land "^E^U" in front of every dispatched
     * command (see dispatch_line_clear.h). cmd_dispatch_step() has already
     * confirmed the line is otherwise empty and quiet since the user's last
     * keystroke when no prefix is about to be sent. The outgoing queue refuses
     * a long write at its cap while it still takes one byte, so a refused
     * command is not followed by a bare Enter. */
    const CmdSendCheck sent = cmd_dispatch_write(d->active_io, cmd, line_clear_mode);
    if (sent == CMD_SEND_OK) return sent;
    if (sent == CMD_SEND_REFUSED) {
        chat_msg_append(&d->msg_list, CHAT_ITEM_STATUS,
                        "[error: the command could not be sent (the session is not accepting input)]");
        if (d->hChatList) chat_listview_invalidate(d->hChatList);
    }
    if (call) call->unsent = sent == CMD_SEND_REFUSED ? RUNCMD_UNSENT_REFUSED
                                                      : RUNCMD_UNSENT_NO_SESSION;
    /* The row does not show the command: the check removes the id. */
    ai_chat_origin_seal(d);
    return sent;
}

/* Start the command dispatcher on one specific batch: sends every command
 * in its queue with status APPROVE_APPROVED, in order, one at a time,
 * only once active_term is sitting at a shell prompt (see
 * term_at_prompt()). Does not send anything itself -- the TIMER_CMD_QUEUE
 * tick (ai_chat_dispatch_tick(), driven from AiChatWndProc's WM_TIMER) does the
 * actual sending. Safe to call repeatedly (e.g. from a different batch's
 * Run while this one is already running): a no-op while any dispatch is
 * active, while the batch's card still has an undecided row or when it has
 * nothing approved -- another card's Run while the dispatcher is
 * busy just leaves its commands APPROVED, and cmd_batch_next_runnable()
 * picks the batch up once the current one finishes (see
 * ai_chat_maybe_start_next_batch()). */
void ai_chat_dispatch_start(AiChatData *d, int batch_id)
{
    /* Never while the session's stream is busy (spec decision 21): no batch
     * finishes during a stream, so no continue message is ever produced
     * while busy. An approved row stays APPROVED, and
     * ai_chat_maybe_start_next_batch() picks it up when the stream ends. */
    if (!d || !d->active_state) return;

    CmdBatch *batch = cmd_batch_find(&d->active_state->batches, batch_id);
    if (!cmd_dispatch_start(&d->dispatch, batch, ACTIVE_BUSY(d), d->active_term,
                            d->active_io, GetTickCount64()))
        return;
    ai_chat_voice_busy_changed(d);

    {
        int windows_prompt = term_cursor_row_is_windows_prompt(d->active_term);
        char line[176];
        snprintf(line, sizeof(line),
            "dispatch_start: batch=%d kind=%s shell=%s mode=%s",
            batch->id,
            session_kind_name(active_session_kind(d)),
            active_shell_name(d) ? active_shell_name(d) : "(none)",
            dispatch_line_clear_mode(active_session_kind(d), active_shell_name(d),
                                      windows_prompt)
                == DISPATCH_LINE_CLEAR_READLINE ? "READLINE" : "NONE");
        DLOG(DLOG_AI, DLOG_INFO, 0, "dispatch.start", "msg=%s", line);
    }

    SetTimer(d->hwnd, TIMER_CMD_QUEUE, CMD_QUEUE_POLL_MS, NULL);

    /* Send button shows Stop while the dispatcher is running, same as
     * while an AI stream is in flight. */
    if (d->hSendBtn) {
        SetWindowTextW(d->hSendBtn, L"\x25A0");
        InvalidateRect(d->hSendBtn, NULL, TRUE);
    }
}

/* What an [EXEC] batch did, for the model (ai_build_continue_text()). The
 * per-command list can overflow the buffer on a batch with many or long
 * commands: then the opening sentence alone, so that a continue message is
 * still sent and ai_chat_maybe_start_next_batch() still gets its turn once it
 * completes. `session_ended`: the connection it was approved for is gone, and
 * the text says so. 1 when there is a text. */
static int batch_outcome_text(const AiChatData *d, const CmdBatch *batch,
                              int session_ended, char *buf, size_t cap)
{
    static const char ended[] =
        "\n\nThe terminal session these commands were for has ended. If a "
        "terminal is attached now, it is a new connection: the host, the "
        "directory or the user may be another, so check that before you go on.";
    if (session_ended) {
        if (cap <= sizeof(ended)) return 0;
        cap -= sizeof(ended);
    }
    const int newer_exchanges = (d->conv.msg_count > batch->conv_mark) ? 1 : 0;
    char first_cmd[1024] = "";
    if (batch->q.count > 0)
        snprintf(first_cmd, sizeof(first_cmd), "%s", batch->q.entries[0].command);
    size_t len = ai_build_continue_text(newer_exchanges, first_cmd, &batch->q, buf, cap);
    if (len == 0)
        len = ai_build_continue_text(newer_exchanges, first_cmd, NULL, buf, cap);
    if (len == 0) return 0;
    if (session_ended) memcpy(buf + len, ended, sizeof(ended));
    return 1;
}

/* The one row an ended session gets: a later auto-approved batch dispatched
 * into the same ended session cancels without another. With a new session
 * attached already the row was the old one's, and the new one is still owed
 * its own. */
static void session_end_row(AiChatData *d)
{
    if (d->session_end_row_posted) return;
    if (!active_conn(d)) d->session_end_row_posted = 1;
    chat_msg_append(&d->msg_list, CHAT_ITEM_STATUS,
                    "[session ended -- remaining commands cancelled]");
    if (d->hChatList) chat_listview_invalidate(d->hChatList);
}

/* End the lapsed batches of the displayed session but `running_id` (0: none).
 * Their rows read "not run", and the model reads the same with its next
 * request: a run_command batch's calls are answered, an [EXEC] batch leaves a
 * note. Returns how many ended. */
static int end_lapsed(AiChatData *d, int running_id)
{
    AiSessionState *st = d->active_state;
    int ended = 0;
    CmdBatch *batch;
    while (st && (batch = cmd_batch_next_lapsed(&st->batches, active_conn(d),
                                                running_id)) != NULL) {
        ended++;
        DLOG(DLOG_AI, DLOG_INFO, 0, "dispatch.lapsed", "batch=%d conn=%lu",
             batch->id, (unsigned long)active_conn(d));
        if (batch->runcmd) {
            ai_chat_runcmd_finish(d, st, batch,
                                  runcmd_path_plan(RUNCMD_PATH_SESSION_ENDED).cause);
            continue;
        }
        char text[4096] = "";
        if (batch_outcome_text(d, batch, 1, text, sizeof(text)))
            (void)ai_chat_owner_add_note(d, st, text);
        chat_msg_batch_sync_run(&d->msg_list, batch->id, &batch->q, 1);
        ai_chat_batch_settle_rows(d, batch);
        ai_chat_batch_remove_recorded(d, st, batch, 1);
    }
    if (ended && d->hChatList) chat_listview_invalidate(d->hChatList);
    return ended;
}

void ai_chat_end_lapsed_batches(AiChatData *d)
{
    if (!d) return;
    if (end_lapsed(d, d->dispatch.active ? d->dispatch.batch_id : 0))
        session_end_row(d);
}

/* If nothing is currently dispatching or streaming, start the oldest
 * batch that has an approved-but-unsent command (rule 3: a batch whose
 * Run was clicked while another was dispatching "is queued and runs
 * next"). Called once a stream finishes (the reply itself, or a batch's
 * continue message) so a queued batch picks up right away instead of
 * waiting for another user action. */
void ai_chat_maybe_start_next_batch(AiChatData *d)
{
    if (!d || !d->active_state || d->dispatch.active || ACTIVE_BUSY(d)) return;
    ai_chat_end_lapsed_batches(d);
    CmdBatch *nb = cmd_batch_next_runnable(&d->active_state->batches);
    if (nb) ai_chat_dispatch_start(d, nb->id);
}

/* Stop the dispatcher: kill the timer, mark the running batch's cards with
 * what actually happened to them, settle and remove just that batch's card,
 * and restore the Send button. Other pending batches are untouched -- "Stop
 * cancels the running batch only" (rule 3). When status_msg is non-NULL it
 * is appended as a status line (the Stop button path); a session switch or
 * panel close cancels silently (NULL). A no-op when the dispatcher isn't
 * running.
 *
 * Nothing is force-denied any more (2026-09-23 dispatch-states spec,
 * section 2): a command the dispatcher never sent stays APPROVE_APPROVED in
 * the queue and chat_msg_batch_sync_run(..., batch_ending = 1) paints it
 * "not run", which is the honest label -- the user denied nothing. The
 * batch is removed from the set on the next line, so a later
 * ai_chat_dispatch_start() cannot resurrect it either way.
 *
 * `notify` marks the two paths the user can see the end of -- the Stop
 * button and the session ending mid-batch. Those additionally (a) send
 * Ctrl+C when the terminal is sitting at a continuation prompt, so the
 * shell discards the half-finished line and gives the user a prompt back
 * (never to another connection than the batch ran in), and (b) tell the model
 * what ran and what did not, instead of leaving it to assume every command it
 * proposed was executed (section 3).
 *
 * A run_command batch never reaches the [EXEC] continue text: it ends through
 * ai_chat_runcmd_finish() with `cause` (the caller's runcmd_path_plan cause),
 * after the status row and the Send button, so a relaunch (the timeout's) sees
 * the panel at rest. The finish answers the model with the results, not with
 * notify's text; notify still sends the Ctrl+C. */
void ai_chat_dispatch_cancel(AiChatData *d, const char *status_msg, int notify,
                             RunCmdCause cause)
{
    if (!d || !d->dispatch.active) return;
    const int batch_id = d->dispatch.batch_id;

    const int same_conn = active_conn(d) != 0 && active_conn(d) == d->dispatch.conn;

    /* Before the batch is removed and before any caller changes the terminal. */
    ai_chat_origin_seal(d);
    KillTimer(d->hwnd, TIMER_CMD_QUEUE);
    cmd_dispatch_stop(&d->dispatch);
    ai_chat_voice_busy_changed(d);

    char continue_text[4096] = "";
    int have_continue = 0;
    int unattended = 1;
    CmdBatch *runcmd_batch = NULL;   /* ended by the finish, below */

    CmdBatch *batch = d->active_state
        ? cmd_batch_find(&d->active_state->batches, batch_id)
        : NULL;
    if (batch && batch->runcmd) {
        runcmd_batch = batch;
    } else if (batch) {
        /* Read before ai_chat_batch_remove_recorded() below frees the batch. */
        unattended = !batch->user_acted;
        chat_msg_batch_sync_run(&d->msg_list, batch->id, &batch->q, 1);

        if (notify)
            have_continue = batch_outcome_text(d, batch, !same_conn, continue_text,
                                               sizeof(continue_text));

        ai_chat_batch_settle_rows(d, batch);
        ai_chat_batch_remove_recorded(d, d->active_state, batch, 1);
        if (d->hChatList) chat_listview_invalidate(d->hChatList);
    }

    /* Stop at a continuation prompt: the shell is holding an unfinished
     * line (an unclosed quote, a half-typed here-doc). Ctrl+C throws it
     * away so the next thing the user types isn't swallowed by it. At a
     * primary prompt nothing is sent, as before. */
    if (notify && same_conn)
        cmd_dispatch_drop_unfinished_line(d->active_io, d->active_term,
                                          d->fullscreen_typing);

    if (status_msg) {
        chat_msg_append(&d->msg_list, CHAT_ITEM_STATUS, status_msg);
        if (d->hChatList) chat_listview_invalidate(d->hChatList);
    }

    if (d->hSendBtn) {
        SetWindowText(d->hSendBtn, ">");
        InvalidateRect(d->hSendBtn, NULL, TRUE);
    }

    if (runcmd_batch)
        ai_chat_runcmd_finish(d, d->active_state, runcmd_batch, cause);
    else if (have_continue &&
             ai_chat_send_continue_message(d, continue_text, unattended,
                                           d->dispatch.conn) < 0 &&
             !d->dispatch.active && d->activity.phase == ACTIVITY_EXECUTING) {
        /* A cancel's continue that cannot launch leaves no request in
         * flight: the line must not keep reading "Executing". */
        chat_activity_reset(&d->activity);
        ai_chat_header_invalidate(d);
        ai_chat_update_context_bar(d);
    }
}

/* Diagnostic only, for dispatch_log_stall_if_due() below -- never used by
 * term_at_prompt()/term_at_unambiguous_prompt() etc. themselves. Mirrors
 * term_cursor_row_text()'s guards (src/term/buffer.c, private to that
 * file) in the same order, so buf holding text vs. a reason lines up
 * exactly with whether that function would have produced a row -- but
 * explains a failure instead of returning 0 silently, and represents the
 * row's raw content instead of that function's lossy ASCII-only copy
 * (every non-ASCII codepoint becomes '?' there, and a real space cell is
 * indistinguishable from a blank one). buf always ends up NUL-terminated
 * within buf_size: on success, the row's text up to the cursor with
 * control bytes and codepoints above ASCII written as \xNN and a blank
 * cell as a literal space (so trailing spaces stay visible); on failure,
 * the reason, including -- for the one case worth pinpointing -- the
 * column and codepoint of the non-blank cell found after the cursor.
 * Returns 1/0 matching term_cursor_row_text()'s own return. */
static int describe_cursor_row(const Terminal *term, char *buf, size_t buf_size,
                               int allow_alt)
{
    if (!buf || buf_size == 0) return 0;
    buf[0] = '\0';

    if (!term) { snprintf(buf, buf_size, "no terminal"); return 0; }
    if (term->alt_screen_active && !allow_alt) {
        snprintf(buf, buf_size, "alt screen active");
        return 0;
    }
    if (term->cursor.row < 0 || term->cursor.row >= term->rows) {
        snprintf(buf, buf_size, "cursor row %d out of range [0,%d)",
                 term->cursor.row, term->rows);
        return 0;
    }
    if (term->cursor.col < 0) {
        snprintf(buf, buf_size, "cursor col %d < 0", term->cursor.col);
        return 0;
    }

    /* term_screen_to_phys() (term.h) -- the exact mapping
     * term_cursor_row_text() itself uses -- not a hand-rolled copy. This
     * diagnostic's own former copy added a `logical < lines_count` check
     * that production's term_cursor_row_text() no longer has (see
     * term_screen_to_phys()'s comment): that extra check is what made
     * this very function log "logical row 7 out of range [0,1)" for the
     * regression report that led here -- the diagnostic was reproducing
     * the bug it was added to diagnose, not just describing it. */
    int physical = term_screen_to_phys(term, term->cursor.row);
    if (physical < 0 || physical >= term->lines_capacity) {
        snprintf(buf, buf_size, "physical row %d out of range [0,%d)",
                 physical, term->lines_capacity);
        return 0;
    }
    TermRow *row = term->lines[physical];
    if (!row) { snprintf(buf, buf_size, "row slot empty"); return 0; }

    int col = term->cursor.col;
    if (col > term->cols) col = term->cols;

    for (int c = col; c < row->len && c < term->cols; c++) {
        uint32_t cp = row->cells[c].codepoint;
        if (cp != 0 && cp != ' ') {
            snprintf(buf, buf_size,
                     "non-blank cell after cursor: column %d, U+%04X",
                     c, (unsigned)cp);
            return 0;
        }
    }

    size_t pos = 0;
    for (int i = 0; i < col && pos + 5 < buf_size; i++) {
        uint32_t cp = row->cells[i].codepoint;
        if (cp == TERM_CELL_CONT) continue;     /* one entry per wide character */
        if (row->wide_pad && i == term->cols - 1) continue;   /* the pad is not text */
        if (cp == 0) cp = ' ';
        if (cp >= 0x20 && cp < 0x7F) {
            buf[pos++] = (char)cp;
        } else {
            int n = snprintf(buf + pos, buf_size - pos, "\\x%02X",
                              cp <= 0xFFu ? (unsigned)cp : 0xFFu);
            if (n < 0) break;
            pos += (size_t)n;
        }
    }
    buf[pos < buf_size ? pos : buf_size - 1] = '\0';
    return 1;
}

/* Diagnostic only, added for a 2026-09-25 regression report: a maintainer's
 * single-command PowerShell batch ran to completion in the terminal but
 * the AI panel never settled -- card stuck "running" forever, no status
 * line, so nothing in the product's own UI said why. A live reproduction
 * against a real ConPTY-hosted PowerShell could not reproduce it (see the
 * wintest case below), which points at something particular to the
 * reporter's own machine/session -- this exists to capture that, without
 * asking for a debugger attach. Logs at ai WARN (the debug log folder,
 * always on -- see init_app_log(), src/main.c) every field the settle
 * gate (`!await_echo && quiet && term_at_prompt(term)`,
 * cmd_dispatch_step()) and the no-prefix safety checks actually read,
 * but only once a batch has gone >3 s without sending a command or
 * settling (d->dispatch.last_progress_tick), and at most once every 2 s
 * after that (d->dispatch.last_diag_log_tick) -- cheap in the case that
 * matters (nothing happening) and silent otherwise. Never logs command
 * text beyond the cursor row (which may hold whatever the user typed
 * there -- acceptable for a local diagnostic log -- but never the AI
 * conversation). */
static void dispatch_log_stall_if_due(AiChatData *d, CmdBatch *batch)
{
    if (!d || !batch) return;

    DWORD now = GetTickCount();
    if (now - d->dispatch.last_progress_tick <= 3000u) return;
    if (d->dispatch.last_diag_log_tick != 0 &&
        now - d->dispatch.last_diag_log_tick < 2000u) return;
    d->dispatch.last_diag_log_tick = now;

    Terminal *term = d->active_term;

    int next_idx = chat_approval_next_approved(&batch->q);
    unsigned long seq = term ? term->write_seq : 0;
    int quiet = (int)((now - d->dispatch.last_change_tick) >= CMD_DISPATCH_QUIET_MS);
    int at_prompt = term_at_prompt_ex(term, d->fullscreen_typing);
    int unambiguous = term_at_unambiguous_prompt_ex(term, d->fullscreen_typing);
    int continuation = term_at_continuation_prompt_ex(term, d->fullscreen_typing);
    int windows_prompt = term_cursor_row_is_windows_prompt(term);

    DispatchLineClearMode mode = dispatch_line_clear_mode(
        active_session_kind(d), active_shell_name(d), windows_prompt);

    char keystroke_desc[24] = "none";
    if (d->active_io && d->active_io->last_input_tick)
        snprintf(keystroke_desc, sizeof(keystroke_desc), "%lu",
                 (unsigned long)(now - *d->active_io->last_input_tick));

    char row_desc[220];
    int row_ok = describe_cursor_row(term, row_desc, sizeof(row_desc),
                                    d->fullscreen_typing);

    char idx_desc[16];
    if (next_idx >= 0)
        snprintf(idx_desc, sizeof(idx_desc), "%d", next_idx);
    else
        snprintf(idx_desc, sizeof(idx_desc), "settle");

    /* Plain state as fields; the cursor-row text (what the user may have
     * typed there) goes through DLOG_CONTENT, so it is written only when
     * "Include terminal content" is on. row_ok says whether row_desc is the
     * row or the reason there is none. */
    DLOG(DLOG_AI, DLOG_WARN, 0, "dispatch.stall",
         "batch=%d next=%s sent=%d await_echo=%d quiet=%d quiet_ms=%lu "
         "write_seq=%lu dispatch_seq=%lu at_prompt=%d unambiguous=%d "
         "continuation=%d windows_prompt=%d mode=%s keystroke_ms=%s "
         "alt_screen=%d fullscreen_typing=%d row=%d col=%d rows=%d cols=%d "
         "row_ok=%d",
         batch->id, idx_desc, d->dispatch.sent_count, d->dispatch.await_echo,
         quiet, (unsigned long)(now - d->dispatch.last_change_tick),
         seq, d->dispatch.seq, at_prompt, unambiguous, continuation,
         windows_prompt,
         mode == DISPATCH_LINE_CLEAR_READLINE ? "READLINE" : "NONE",
         keystroke_desc,
         term ? (int)term->alt_screen_active : -1, d->fullscreen_typing,
         term ? term->cursor.row : -1, term ? term->cursor.col : -1,
         term ? term->rows : -1, term ? term->cols : -1,
         row_ok);
    DLOG_CONTENT(DLOG_AI, DLOG_WARN, 0, "dispatch.stall.row", "text",
                 row_desc, strlen(row_desc));
}

/* A batch has ended: no more ticks, and the dispatcher is at rest. */
static void dispatch_rest(AiChatData *d)
{
    KillTimer(d->hwnd, TIMER_CMD_QUEUE);
    cmd_dispatch_stop(&d->dispatch);
    ai_chat_voice_busy_changed(d);
}

static void dispatch_send_button_rest(AiChatData *d)
{
    if (!d->hSendBtn) return;
    SetWindowText(d->hSendBtn, ">");
    InvalidateRect(d->hSendBtn, NULL, TRUE);
}

/* The running batch's connection is gone: it ends, and with it the cards
 * approved behind it. */
static void dispatch_session_ended(AiChatData *d)
{
    session_end_row(d);
    /* Those first: what they leave for the model goes out with the request that
     * tells of the running one. */
    (void)end_lapsed(d, d->dispatch.batch_id);
    /* notify: the model is told which commands ran and which did not,
     * rather than being left to assume the whole batch executed. */
    ai_chat_dispatch_cancel(d, NULL, 1,
                            runcmd_path_plan(RUNCMD_PATH_SESSION_ENDED).cause);
    /* A new connection may be up already, and a card approved in it was waiting
     * for this batch. A run_command batch sends no request here, so no reply's
     * end would start that card. A no-op when a request did go out. */
    if (active_conn(d)) ai_chat_maybe_start_next_batch(d);
}

/* TIMER_CMD_QUEUE tick: advance the dispatcher (on d->dispatch.batch_id)
 * by at most one command. cmd_dispatch_step() (src/core/cmd_dispatch.h)
 * decides; this does what it says. See
 * docs/superpowers/specs/2026-09-07-command-dispatch-and-
 * auto-approve-levels.md, section A. */
void ai_chat_dispatch_tick(AiChatData *d)
{
    if (!d || !d->dispatch.active) return;

    CmdBatch *batch = d->active_state
        ? cmd_batch_find(&d->active_state->batches, d->dispatch.batch_id)
        : NULL;
    if (d->active_term && d->active_io) dispatch_log_stall_if_due(d, batch);

    CmdDispatchEnv env;
    env.term = d->active_term;
    env.io = d->active_io;
    env.shell_name = active_shell_name(d);
    env.fullscreen_typing = d->fullscreen_typing;
    env.now_ms = GetTickCount64();
    CmdDispatchStep step;
    cmd_dispatch_step(&d->dispatch, batch, &env, &step);

    /* The transport can vanish mid-batch (window_ai.c clears active_io before
     * closing it at EOF) or be another connection's by now, and the batch must
     * be abandoned visibly rather than waiting for a prompt that cannot come,
     * or typed where nobody approved it. */
    if (step.action == CMD_DISPATCH_SESSION_ENDED) {
        dispatch_session_ended(d);
        return;
    }

    if (step.action == CMD_DISPATCH_BATCH_GONE || !batch) {
        /* The batch vanished from under the dispatcher (e.g. the session
         * it belonged to was switched away from and its dispatch was
         * cancelled, but this stale tick still fired) -- stop cleanly. */
        ai_chat_origin_seal(d);
        dispatch_rest(d);
        dispatch_send_button_rest(d);
        return;
    }

    if (step.completed >= 0) {
        ai_chat_origin_seal(d);
        /* The finished call's output, read at the prompt (a no-op after
         * the first tick that sees it, the capture's own flag). */
        runcmd_take_entry(d, batch, step.completed);
        if (step.action != CMD_DISPATCH_SETTLED) {
            chat_msg_batch_sync_run(&d->msg_list, batch->id, &batch->q, 0);
            if (d->hChatList) chat_listview_invalidate(d->hChatList);
        }
    }

    if (step.action == CMD_DISPATCH_GIVE_UP) {
        ai_chat_dispatch_cancel(d, step.status, 1,
                                runcmd_path_plan(RUNCMD_PATH_TIMEOUT).cause);
        return;
    }

    if (step.status) {
        chat_msg_append(&d->msg_list, CHAT_ITEM_STATUS, step.status);
        if (d->hChatList) chat_listview_invalidate(d->hChatList);
    }

    if (step.action == CMD_DISPATCH_SEND) {
        const int idx = step.idx;
        /* The cards follow the queue: the one just finished turns "ran",
         * this one turns "running", the rest stay "queued". */
        chat_msg_batch_sync_run(&d->msg_list, batch->id, &batch->q, 0);
        if (d->hChatList) chat_listview_invalidate(d->hChatList);
        RunCmdCall *rcall = batch->runcmd
            ? runcmd_call_for_entry(batch->runcmd, idx) : NULL;
        const CmdSendCheck sent = execute_command(d, batch->q.entries[idx].command,
                                                  step.line_clear, rcall);
        if (sent != CMD_SEND_OK) {
            /* It did not run, and what follows it may depend on it: the batch
             * ends here, with this command and the rest reported as not run.
             * When the write found the connection lost (the step still saw it:
             * the window hears of it on its next poll) that is an ended session.
             * Else the session is there and the assistant goes on from the
             * results as after any other failure. */
            cmd_dispatch_not_sent(batch, idx);
            if (sent == CMD_SEND_NO_SESSION) {
                dispatch_session_ended(d);
                return;
            }
            ai_chat_dispatch_cancel(d, NULL, 1,
                                    runcmd_path_plan(RUNCMD_PATH_NOT_SENT).cause);
            return;
        }
        cmd_dispatch_sent(&d->dispatch, idx, GetTickCount64());

        float now = (float)GetTickCount() / 1000.0f;
        chat_activity_set_phase(&d->activity, ACTIVITY_EXECUTING, now);
        chat_activity_set_exec(&d->activity, d->dispatch.sent_count, step.total);

        char prog[80];
        snprintf(prog, sizeof(prog), "running %d/%d \xC2\xB7 waiting for prompt",
                 d->dispatch.sent_count, step.total);
        ai_chat_start_indicator(d, prog);
    } else if (step.action == CMD_DISPATCH_SETTLED) {
        /* Nothing left to send in this batch -- settle it, remove it, and
         * tell the AI which batch just ran (rule 4) before letting it
         * continue. */
        {
            char line[96];
            snprintf(line, sizeof(line), "settled batch %d after %lu ms",
                     batch->id,
                     (unsigned long)(GetTickCount() - d->dispatch.start_tick));
            DLOG(DLOG_AI, DLOG_INFO, 0, "dispatch.settled", "msg=%s", line);
        }

        if (batch->runcmd) {
            /* The tick's end of a run_command batch: the results answer the
             * model, never the [EXEC] continue text. The finish settles,
             * records, removes, and starts the next request (SETTLED). */
            dispatch_rest(d);
            dispatch_send_button_rest(d);
            ai_chat_runcmd_finish(d, d->active_state, batch,
                                  runcmd_path_plan(RUNCMD_PATH_TICK_END).cause);
            return;
        }

        int batch_id = batch->id;
        /* Read before ai_chat_batch_remove_recorded() below frees the batch. */
        int unattended = !batch->user_acted;

        /* Final card states, and the per-command outcome list for the
         * model -- both read the queue, which cmd_batch_remove() is about
         * to free. batch_ending = 1: nothing should still be APPROVED here
         * (next_approved just said so), but anything that were would be
         * "not run", never "queued". */
        chat_msg_batch_sync_run(&d->msg_list, batch_id, &batch->q, 1);

        char continue_text[4096] = "";
        int have_continue = batch_outcome_text(d, batch, 0, continue_text,
                                               sizeof(continue_text));

        dispatch_rest(d);

        ai_chat_batch_settle_rows(d, batch);
        ai_chat_batch_remove_recorded(d, d->active_state, batch, 1);
        if (d->hChatList) chat_listview_invalidate(d->hChatList);

        dispatch_send_button_rest(d);

        /* The batch is settled (removed and recorded) above. A continue that
         * cannot launch leaves no request in flight: the activity line must
         * not keep reading "Executing" (the next waiting batch was started
         * by the failed send itself). */
        if (have_continue &&
            ai_chat_send_continue_message(d, continue_text, unattended,
                                          d->dispatch.conn) < 0 &&
            !d->dispatch.active && d->activity.phase == ACTIVITY_EXECUTING) {
            chat_activity_reset(&d->activity);
            ai_chat_header_invalidate(d);
            ai_chat_update_context_bar(d);
        }
    }
}

#endif /* _WIN32 */
