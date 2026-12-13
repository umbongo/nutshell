/* src/core/chat_rebuild.c -- the rules of the rebuilt AI display. */
#include "chat_rebuild.h"
#include "ai_agentic.h"
#include "ai_conv_guard.h"
#include "ai_send_window.h"
#include "ai_tool_web_fetch.h"
#include "run_command.h"
#include "tool_decision.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CALL_ROW_MAX 1280    /* "using tool: run_command - " + a 1023-byte command */

/* Copy `src` into out (cap bytes, NUL included), cutting on a UTF-8 boundary.
 * Returns the length written. */
static size_t copy_cut(char *out, size_t cap, const char *src)
{
    size_t n = strlen(src);
    if (n > cap - 1) {
        n = cap - 1;
        while (n > 0 && ((unsigned char)src[n] & 0xC0u) == 0x80u) n--;
    }
    memcpy(out, src, n);
    out[n] = '\0';
    return n;
}

size_t chat_rebuild_call_text(const AiToolCall *call, char *out, size_t cap)
{
    if (!out || cap == 0) return 0;
    out[0] = '\0';
    if (!call) return 0;

    char desc[1100] = "";
    if (strcmp(call->name, "web_fetch") == 0)
        (void)web_fetch_describe(call->input_json, desc,
                                 CHAT_REBUILD_FETCH_DESC_MAX);
    else if (strcmp(call->name, "run_command") == 0)
        (void)runcmd_describe(call->input_json, desc, sizeof(desc));

    char row[CALL_ROW_MAX];
    if (desc[0])
        snprintf(row, sizeof(row), "using tool: %s - %s", call->name, desc);
    else
        snprintf(row, sizeof(row), "using tool: %s", call->name);
    return copy_cut(out, cap, row);
}

int chat_rebuild_is_cut(const char *note, size_t omitted_bytes)
{
    if (omitted_bytes > 0) return 1;
    return note && strstr(note, AI_TOOL_TRUNC_NOTE) != NULL;
}

void chat_rebuild_part_rows(ChatMsgList *list, const char *tool_name,
                            const char *note, const char *content,
                            size_t content_len, size_t omitted_bytes,
                            int covered)
{
    if (!list || covered) return;
    const char *name = tool_name ? tool_name : "";

    if (note && note[0]) {
        char row[AI_TOOL_PART_NOTE_MAX + 1];
        size_t n = copy_cut(row, sizeof(row), note);
        for (size_t k = 0; k < n; k++)
            if (row[k] == '\n' || row[k] == '\r') row[k] = ' ';
        chat_msg_append(list, CHAT_ITEM_STATUS, row);
    }

    if (chat_rebuild_is_cut(note, omitted_bytes)) {
        char warn[256];
        agentic_truncation_warning(name, omitted_bytes, warn, sizeof(warn));
        chat_msg_append(list, CHAT_ITEM_STATUS, warn);
    }

    if (strcmp(name, "run_command") != 0 && content && content_len > 0) {
        char preview[CHAT_REBUILD_PREVIEW_MAX + 1];
        size_t plen = content_len < CHAT_REBUILD_PREVIEW_MAX
                    ? content_len : CHAT_REBUILD_PREVIEW_MAX;
        if (plen < content_len)
            while (plen > 0 && ((unsigned char)content[plen] & 0xC0u) == 0x80u)
                plen--;
        memcpy(preview, content, plen);
        preview[plen] = '\0';
        chat_msg_append(list, CHAT_ITEM_TOOL_RESULT, preview);
    }
}

/* ---- the replay ---- */

/* One answer of a results turn, from a part or from a parts-less message's own
 * fields. */
typedef struct {
    const char *id, *name, *note, *content;
    size_t len, omitted;
} PartView;

static int part_count(const AiMessage *tm)
{
    return tm->parts ? tm->n_parts : 1;
}

static void part_view(const AiMessage *tm, int pi, PartView *v)
{
    if (tm->parts) {
        const AiToolPart *p = &tm->parts[pi];
        v->id = p->tool_call_id;
        v->name = p->tool_name;
        v->note = p->tool_note;
        v->content = p->content;
        v->len = p->content ? p->content_len : 0;
        v->omitted = p->omitted_bytes;
    } else {
        v->id = tm->tool_call_id;
        v->name = tm->tool_name;
        v->note = tm->tool_note;
        v->content = ai_msg_content(tm);
        v->len = tm->content_len;
        v->omitted = 0;
    }
}

/* The "Settings changed" rows of the replay in progress (UI thread only; set
 * by chat_rebuild_replay_settings() for the length of one call). */
static const ChatRebuildSettingsRow *s_srows;
static int s_n_srows;
#define SROWS_MAX 64
static unsigned char s_srow_placed[SROWS_MAX];   /* rows already put under an answer */

static const AiConversation *s_conv;   /* the conversation of that call */

/* How many change_settings answers with id `id` come after part `pi` of `tm`. */
static int later_settings_answers(const AiMessage *tm, int pi, const char *id)
{
    int later = 0;
    if (!s_conv || tm < s_conv->messages || tm >= s_conv->messages + s_conv->msg_count)
        return 0;
    for (int m = (int)(tm - s_conv->messages); m < s_conv->msg_count; m++) {
        const AiMessage *x = &s_conv->messages[m];
        if (x->role != AI_ROLE_TOOL) continue;
        for (int k = (x == tm ? pi + 1 : 0); k < part_count(x); k++) {
            PartView v;
            part_view(x, k, &v);
            if (v.id && v.name && strcmp(v.id, id) == 0 && strcmp(v.name, "change_settings") == 0)
                later++;
        }
    }
    return later;
}

/* Put one settings group's rows (row k and the rest of its group) under the answer, once. */
static void place_group(ChatMsgList *list, int k)
{
    const ChatRebuildSettingsRow *r = &s_srows[k];
    for (int j = k; j < s_n_srows && j < SROWS_MAX; j++) {
        const ChatRebuildSettingsRow *q = &s_srows[j];
        if (s_srow_placed[j] || !q->text) continue;
        if (j != k && (r->group == 0 || q->group != r->group)) continue;
        s_srow_placed[j] = 1;
        ChatMsgItem *row = chat_msg_append(list, CHAT_ITEM_STATUS, q->text);
        if (row && q->undo_state != CHAT_UNDO_NONE)
            chat_msg_set_undo(row, q->key ? q->key : q->call_id, q->undo_state);
    }
}

/* The settings rows that belong under part `pi` of `tm`. Only a change_settings
 * answer takes any. A call id is reused (a model's "call_0"), so the groups of rows
 * with one id go to that id's change_settings answers aligned from the newest: the
 * latest group under the latest answer, an earlier one under the answer before. */
static void place_settings_rows(ChatMsgList *list, const AiMessage *tm, int pi, const PartView *v)
{
    if (!v->name || strcmp(v->name, "change_settings") != 0) return;
    int ng = 0;
    int firsts[SROWS_MAX];
    for (int k = 0; k < s_n_srows && k < SROWS_MAX; k++) {
        const ChatRebuildSettingsRow *r = &s_srows[k];
        if (!r->call_id || !r->text || r->group == 0 || strcmp(r->call_id, v->id) != 0) continue;
        int seen = 0;
        for (int g = 0; g < ng; g++)
            if (s_srows[firsts[g]].group == r->group) { seen = 1; break; }
        if (!seen) firsts[ng++] = k;
    }
    if (ng > 0) {
        const int target = ng - 1 - later_settings_answers(tm, pi, v->id);
        if (target >= 0 && !s_srow_placed[firsts[target]]) place_group(list, firsts[target]);
        return;
    }
    /* Rows of no group: the first one left, each on its own. */
    for (int k = 0; k < s_n_srows && k < SROWS_MAX; k++) {
        const ChatRebuildSettingsRow *r = &s_srows[k];
        if (s_srow_placed[k] || !r->call_id || !r->text || strcmp(r->call_id, v->id) != 0) continue;
        place_group(list, k);
        return;
    }
}

static void emit_part(ChatMsgList *list, const AiMessage *tm, int pi, int covered)
{
    PartView v;
    part_view(tm, pi, &v);
    chat_rebuild_part_rows(list, v.name, v.note, v.content, v.len, v.omitted,
                           covered);
    place_settings_rows(list, tm, pi, &v);
}

/* 1 when a part of `tm` answers one of the n calls of `turn` (by id). */
static int part_has_call(const PartView *v, const AiToolCall *calls, int n)
{
    if (!v->id[0]) return 0;
    for (int c = 0; c < n; c++)
        if (strcmp(calls[c].id, v->id) == 0) return 1;
    return 0;
}

/* The replayed rows of a record: its command rows as settled rows. */
static void append_record_rows(ChatMsgList *list, const CmdRunRecord *rec,
                               int batch_id)
{
    for (int i = 0; i < rec->n; i++) {
        const CmdRunRow *r = &rec->rows[i];
        ChatMsgItem *item = chat_msg_append(list, CHAT_ITEM_COMMAND, "");
        if (!item) continue;
        chat_msg_set_command(item, r->command ? r->command : "", r->safety,
                             r->blocked);
        chat_msg_set_quoted(item, r->quoted);
        chat_msg_set_reason(item, r->reason);
        chat_msg_set_why(item, r->why);
        chat_msg_set_batch(item, batch_id);
        chat_msg_set_note(item, r->note);
        if (r->tool) {
            chat_msg_set_tool(item, 1);
            chat_msg_set_tool_outcome(item, r->tool_outcome);
        }
        if (r->settings)
            chat_msg_set_settings(item, rec->settings_tone, rec->settings_opening);
        item->u.cmd.approved = r->approved;
        item->u.cmd.run = r->run;
        item->u.cmd.settled = 1;
    }
}

/* 1 when a finished tool card's outcome means the call ran (the gate said
 * run, or the user did): live announced "using tool" for it, and only for it. */
static int tool_outcome_ran(int outcome)
{
    return outcome == (int)TOOL_DECISION_RUN ||
           outcome == (int)TOOL_DECISION_APPROVED;
}

/* A reply answered without a card (R64): its status rows. */
static void append_record_status(ChatMsgList *list, const CmdRunRecord *rec)
{
    for (int i = 0; i < rec->n_status && i < CMD_RUN_STATUS_ROWS; i++)
        chat_msg_append(list, CHAT_ITEM_STATUS, rec->status[i]);
}

/* The status rows of a record's calls that are on no card line, as live drew
 * them right under the card. */
static void append_record_after(ChatMsgList *list, const CmdRunRecord *rec)
{
    for (int i = 0; i < rec->n_after; i++)
        if (rec->after_rows && rec->after_rows[i])
            chat_msg_append(list, CHAT_ITEM_STATUS, rec->after_rows[i]);
}

/* The markers a run_command chat showed and did not run, as live drew them
 * after the reply's status rows. */
static void append_record_quoted(ChatMsgList *list, const CmdRunRecord *rec)
{
    char row[RUNCMD_ROW_TEXT_MAX];
    for (int i = 0; i < rec->n_quoted; i++)
        if (rec->quoted && rec->quoted[i] &&
            runcmd_quoted_row(rec->quoted[i], row, sizeof(row)) > 0)
            chat_msg_append(list, CHAT_ITEM_STATUS, row);
}

/* The rows of a live batch's calls that are on no card line. */
static void append_batch_after(ChatMsgList *list, const CmdBatch *b)
{
    if (!b || cmd_batch_is_tool(b) || !b->runcmd || !b->runcmd->calls) return;
    char row[RUNCMD_ROW_TEXT_MAX];
    for (int i = 0; i < b->runcmd->n_calls; i++)
        if (runcmd_unqueued_row(&b->runcmd->calls[i], row, sizeof(row)) > 0)
            chat_msg_append(list, CHAT_ITEM_STATUS, row);
}

/* The message index each record of the run log belongs to: its reply_msg, or,
 * for a record keyed -1, the newest assistant turn whose reply hash equals the
 * record's and that no other batch record claims. Records are taken newest
 * first so the newest record gets the newest turn. NULL when there is no log
 * (or no memory: records then match by reply_msg alone). */
static int *claim_records(const AiConversation *conv, const CmdRunLog *rlog)
{
    if (!rlog || rlog->count <= 0) return NULL;
    int *claim = (int *)malloc((size_t)rlog->count * sizeof(int));
    if (!claim) return NULL;
    for (int ri = 0; ri < rlog->count; ri++) claim[ri] = rlog->rec[ri]->reply_msg;
    for (int ri = rlog->count - 1; ri >= 0; ri--) {
        const CmdRunRecord *rec = rlog->rec[ri];
        if (rec->reply_msg >= 0 || rec->turn_hash == 0) continue;
        for (int j = conv->msg_count - 1; j >= 1; j--) {
            const AiMessage *m = &conv->messages[j];
            if (m->role != AI_ROLE_ASSISTANT) continue;
            const AiToolCall *calls = m->tool_calls;
            if (cmd_run_log_reply_hash(ai_msg_content(m), m->content_len, calls,
                                       calls ? m->n_tool_calls : 0)
                != rec->turn_hash)
                continue;
            int taken = 0;
            for (int k = 0; rec->n > 0 && k < rlog->count && !taken; k++)
                if (k != ri && rlog->rec[k]->n > 0 && claim[k] == j &&
                    rlog->rec[k]->turn_hash == rec->turn_hash)
                    taken = 1;
            if (taken) continue;
            claim[ri] = j;
            break;
        }
    }
    return claim;
}

/* 1 when record `ri` belongs to assistant turn `i` whose reply hash is `hash`. */
static int rec_matches(const CmdRunLog *rlog, const int *claim, int ri, int i,
                       uint32_t hash)
{
    const CmdRunRecord *rec = rlog->rec[ri];
    if (!claim) return cmd_run_record_matches_hash(rec, i, 1, hash);
    return claim[ri] == i && rec->turn_hash == hash;
}

/* A live non-tool batch keyed to message `idx` with this hash and a row. */
static int live_batch_matches(const CmdBatch *b, int idx, uint32_t hash)
{
    return b && !cmd_batch_is_tool(b) && b->q.count > 0 &&
           b->reply_msg == idx && b->reply_hash == hash;
}

/* What carries the commands of assistant turn `i`: *has_record, a record of
 * the run log matches it (status-only ones included); *card_rows, a record
 * with command rows or a live batch matches it; *live_card, a live batch does;
 * *no_card, a matching record says the reply was answered without a card.
 * Returns the turn's hash. */
static uint32_t turn_cards(const AiConversation *conv, int i,
                           const CmdRunLog *rlog, const int *claim,
                           const CmdBatchSet *batches,
                           int *has_record, int *card_rows, int *live_card,
                           int *no_card)
{
    const AiMessage *msg = &conv->messages[i];
    const AiToolCall *calls = msg->tool_calls;
    const int n_calls = calls ? msg->n_tool_calls : 0;
    /* A tool turn's hash mixes in its calls' ids, the same function the batch
     * builder keyed the record with. */
    const uint32_t hash = cmd_run_log_reply_hash(
        ai_msg_content(msg), msg->content_len, calls, n_calls);
    *has_record = *card_rows = *live_card = *no_card = 0;
    for (int ri = 0; rlog && ri < rlog->count; ri++) {
        if (!rec_matches(rlog, claim, ri, i, hash)) continue;
        *has_record = 1;
        if (rlog->rec[ri]->n > 0) *card_rows = 1;
        if (rlog->rec[ri]->no_card) *no_card = 1;
    }
    for (int bi = 0; batches && bi < batches->count; bi++)
        if (live_batch_matches(batches->b[bi], i, hash)) *live_card = 1;
    *card_rows = *card_rows || *live_card;
    return hash;
}

/* Mark (earlier[k] = 1) the assistant tool-round turns that precede turn `j`
 * in the same reply: walking back from j - 1 over assistant tool turns and
 * results turns, stopping at anything else (the user's turn, a plain reply). */
static void mark_earlier_rounds(const AiConversation *conv, int j,
                                unsigned char *earlier)
{
    for (int k = j - 1; k >= 1; k--) {
        const AiMessage *m = &conv->messages[k];
        if (m->role == AI_ROLE_ASSISTANT && m->tool_calls && m->n_tool_calls > 0)
            earlier[k] = 1;
        else if (m->role != AI_ROLE_TOOL)
            break;
    }
}

void chat_rebuild_replay(ChatMsgList *list, const AiConversation *conv,
                         char *const *thinking, int n_thinking,
                         const CmdRunLog *rlog, const CmdBatchSet *batches)
{
    chat_rebuild_replay_settings(list, conv, thinking, n_thinking, rlog, batches, NULL, 0);
}

void chat_rebuild_replay_settings(ChatMsgList *list, const AiConversation *conv,
                                  char *const *thinking, int n_thinking,
                                  const CmdRunLog *rlog, const CmdBatchSet *batches,
                                  const ChatRebuildSettingsRow *rows, int n_rows)
{
    if (!list || !conv) return;
    s_srows = rows;
    s_n_srows = rows ? n_rows : 0;
    if (s_n_srows > SROWS_MAX) s_n_srows = SROWS_MAX;
    s_conv = conv;
    memset(s_srow_placed, 0, sizeof s_srow_placed);

    /* A reply that went through tool rounds is stored as a turn per round,
     * and its record or batch is keyed to the last turn: the rounds before a
     * turn that carries commands are split at the marker too. */
    int *claim = claim_records(conv, rlog);
    unsigned char *earlier = conv->msg_count > 0
        ? (unsigned char *)calloc((size_t)conv->msg_count, 1) : NULL;
    for (int j = 2; earlier && j < conv->msg_count; j++) {
        if (conv->messages[j].role != AI_ROLE_ASSISTANT) continue;
        if (ai_msg_stop_status(&conv->messages[j])) continue;   /* no cards */
        int hr, cr, lc, nc;
        (void)turn_cards(conv, j, rlog, claim, batches, &hr, &cr, &lc, &nc);
        if (hr || lc) mark_earlier_rounds(conv, j, earlier);
    }

    /* When the earlier[] calloc above failed, earlier is NULL and the marker
     * pass is skipped silently (cosmetic, out of memory only). */
    const int sent_start = ai_conv_sent_start(conv);
    for (int i = 1; i < conv->msg_count; i++) {
        const AiMessage *msg = &conv->messages[i];

        /* the send marker: one divider before the first message that is sent */
        if (i == sent_start && sent_start > 1)
            chat_msg_append(list, CHAT_ITEM_STATUS, AI_SEND_DIVIDER_TEXT);

        if (msg->role == AI_ROLE_USER) {
            /* A Nutshell continue note draws no row, as live adds none. */
            if (msg->nutshell_note) continue;
            chat_msg_append(list, CHAT_ITEM_USER, ai_msg_content(msg));
            continue;
        }

        if (msg->role == AI_ROLE_TOOL) {
            /* A results turn no assistant turn above claimed. */
            for (int pi = 0; pi < part_count(msg); pi++)
                emit_part(list, msg, pi, 0);
            continue;
        }

        if (msg->role != AI_ROLE_ASSISTANT) continue;   /* a mid-conversation system message */

        /* A reply the user stopped: its partial text as the stream showed it
         * (never split at an [EXEC] marker, never matched to a card or a run
         * record), then the status row Stop shows; with no text, the status
         * row alone. */
        const char *stop_status = ai_msg_stop_status(msg);
        if (stop_status) {
            if (ai_msg_stop_has_text(msg))
                chat_msg_append(list, CHAT_ITEM_AI_TEXT, ai_msg_content(msg));
            chat_msg_append(list, CHAT_ITEM_STATUS, stop_status);
            continue;
        }

        const char *content = ai_msg_content(msg);
        const AiToolCall *calls = msg->tool_calls;
        const int n_calls = calls ? msg->n_tool_calls : 0;
        /* What carries this reply's commands: records of the displayed
         * session's run log, and live batches (a card still up). */
        int has_record, card_rows, live_card, no_card;
        const uint32_t turn_hash = turn_cards(conv, i, rlog, claim, batches,
                                              &has_record, &card_rows,
                                              &live_card, &no_card);

        /* The results turn answering this one, when it is the next message. */
        const AiMessage *tm = (i + 1 < conv->msg_count &&
                               conv->messages[i + 1].role == AI_ROLE_TOOL)
                            ? &conv->messages[i + 1] : NULL;

        /* Each call's row, then the result that answers it. A run_command
         * call with a command is drawn by its card instead (once), or, when
         * the card showed no line for it, by its status row (the record's or
         * the live batch's). A reply answered without a card drew none of its
         * run_command calls live (no_card): neither does the rebuild. */
        for (int ci = 0; ci < n_calls; ci++) {
            const AiToolCall *call = &calls[ci];
            const int is_runcmd = strcmp(call->name, "run_command") == 0;
            int covered = is_runcmd &&
                          ((card_rows &&
                            runcmd_describe(call->input_json, NULL, 0)) ||
                           no_card);
            /* A tool card the user (or the clock) settled: its settled row
             * where live drew the card. Live announced "using tool" and showed
             * the result only for a call that ran, so a refused, expired or
             * cancelled one draws neither. */
            const int tri = is_runcmd ? -1
                          : cmd_run_log_find_tool(rlog, call->id);
            if (tri >= 0) {
                append_record_rows(list, rlog->rec[tri], -(tri + 1));
                if (!tool_outcome_ran(rlog->rec[tri]->call_outcome))
                    covered = 1;
            }
            if (!covered) {
                char row[CALL_ROW_MAX];
                chat_rebuild_call_text(call, row, sizeof(row));
                chat_msg_append(list, CHAT_ITEM_TOOL_CALL, row);
            }
            for (int pi = 0; tm && pi < part_count(tm); pi++) {
                PartView v;
                part_view(tm, pi, &v);
                if (v.id[0] && strcmp(v.id, call->id) == 0) {
                    emit_part(list, tm, pi, covered);
                    break;
                }
            }
        }
        /* Answers that match none of the calls. */
        for (int pi = 0; tm && pi < part_count(tm); pi++) {
            PartView v;
            part_view(tm, pi, &v);
            if (!part_has_call(&v, calls, n_calls))
                emit_part(list, tm, pi, 0);
        }

        /* The reply's text. With a card or a record it is only what the model
         * wrote before its first command, as live. */
        const int split_text = has_record || live_card ||
                               (earlier && earlier[i]);
        char pre_text[AI_MSG_MAX];
        const char *shown = content;
        if (split_text && content &&
            ai_response_split(content, pre_text, sizeof(pre_text), NULL, 0) > 0)
            shown = pre_text;
        const int has_thinking = thinking && i < n_thinking &&
                                 thinking[i] && thinking[i][0];
        if (shown && (shown[0] != '\0' || (split_text && has_thinking))) {
            ChatMsgItem *item = chat_msg_append(list, CHAT_ITEM_AI_TEXT, shown);
            if (item && has_thinking) {
                chat_msg_set_thinking(item, thinking[i]);
                item->u.ai.thinking_complete = 1;
            }
        }

        /* Recorded command rows, each followed by the rows of the calls its
         * card did not show, then the status rows, which live come after the
         * results, then the quoted markers no card took (live, after the
         * status row of a reply answered without a card). */
        for (int ri = 0; rlog && ri < rlog->count; ri++)
            if (rec_matches(rlog, claim, ri, i, turn_hash)) {
                append_record_rows(list, rlog->rec[ri], -(ri + 1));
                append_record_after(list, rlog->rec[ri]);
            }
        for (int ri = 0; rlog && ri < rlog->count; ri++)
            if (rec_matches(rlog, claim, ri, i, turn_hash))
                append_record_status(list, rlog->rec[ri]);
        for (int ri = 0; rlog && ri < rlog->count; ri++)
            if (rec_matches(rlog, claim, ri, i, turn_hash))
                append_record_quoted(list, rlog->rec[ri]);

        if (tm) i++;   /* the results turn is drawn */
    }

    /* Pending command batches: one card per batch still in the set, oldest
     * first -- the interleaving with earlier turns is not reconstructed (see
     * docs/superpowers/specs/2026-09-09-pending-command-batches.md, "Session
     * switch"). */
    for (int bi = 0; batches && bi < batches->count; bi++) {
        chat_msg_append_batch_items(list, batches->b[bi]);
        append_batch_after(list, batches->b[bi]);
    }
    free(earlier);
    free(claim);
    s_srows = NULL;
    s_n_srows = 0;
}
