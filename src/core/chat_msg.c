/* src/core/chat_msg.c */
#include "chat_msg.h"
#include "ai_settings_text.h"
#include "secure_zero.h"
#include "tool_decision.h"
#include "utf8_cut.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CMD_MAX_LEN 1023

void chat_msg_list_init(ChatMsgList *list)
{
    list->head = NULL;
    list->tail = NULL;
    list->count = 0;
    list->next_id = 1;
}

ChatMsgItem *chat_msg_append(ChatMsgList *list, ChatItemType type, const char *text)
{
    ChatMsgItem *item = calloc(1, sizeof(*item));
    if (!item) return NULL;

    item->type = type;
    item->id = list->next_id++;
    item->dirty = 1;
    item->measured_height = 0;

    /* Copy text (treat NULL as empty) */
    const char *src = text ? text : "";
    size_t len = strlen(src);
    item->text = malloc(len + 1);
    if (!item->text) { free(item); return NULL; }
    memcpy(item->text, src, len + 1);
    item->text_len = len;
    text_runs_init(&item->runs);
    text_runs_init(&item->pinned_runs);
    item->painted_height = 0;

    /* Type-specific defaults */
    if (type == CHAT_ITEM_AI_TEXT) {
        item->u.ai.thinking_text = NULL;
        item->u.ai.thinking_mode = THINK_MODE_COLLAPSED;
        item->u.ai.thinking_elapsed = 0.0f;
        item->u.ai.thinking_complete = 0;
        item->u.ai.thinking_scroll_y = 0;
        item->u.ai.thinking_autoscroll = 1;
        item->u.ai.think_cache_len = -1;
    } else if (type == CHAT_ITEM_COMMAND) {
        item->u.cmd.command = NULL;
        item->u.cmd.note = NULL;
        item->u.cmd.callout[0] = '\0';
        item->u.cmd.why[0] = '\0';
        item->u.cmd.safety = CMD_READ;
        item->u.cmd.approved = -1;
        item->u.cmd.blocked = 0;
        item->u.cmd.settled = 0;
        item->u.cmd.batch = 0;
        item->u.cmd.run = CHAT_RUN_NONE;
        item->u.cmd.container_scroll = 0;
        item->u.cmd.tool = 0;
        item->u.cmd.tool_outcome = (int)TOOL_DECISION_NONE;
        item->u.cmd.fold = CHAT_FOLD_NONE;
        item->u.cmd.fold_hidden = 0;
        item->u.cmd.fold_open = 0;
    }

    /* Link into list */
    item->prev = list->tail;
    item->next = NULL;
    if (list->tail)
        list->tail->next = item;
    else
        list->head = item;
    list->tail = item;
    list->count++;

    return item;
}

static void free_item(ChatMsgItem *item)
{
    if (!item) return;
    text_runs_free(&item->runs);
    text_runs_free(&item->pinned_runs);
    /* Zero sensitive content before free (may contain API reasoning, passwords) */
    if (item->text) {
        secure_zero(item->text, item->text_len);
        free(item->text);
    }
    if (item->type == CHAT_ITEM_AI_TEXT && item->u.ai.thinking_text) {
        size_t tlen = strlen(item->u.ai.thinking_text);
        secure_zero(item->u.ai.thinking_text, tlen);
        free(item->u.ai.thinking_text);
    }
    if (item->type == CHAT_ITEM_COMMAND && item->u.cmd.command) {
        size_t clen = strlen(item->u.cmd.command);
        secure_zero(item->u.cmd.command, clen);
        free(item->u.cmd.command);
    }
    if (item->type == CHAT_ITEM_COMMAND && item->u.cmd.note) {
        size_t nlen = strlen(item->u.cmd.note);
        secure_zero(item->u.cmd.note, nlen);
        free(item->u.cmd.note);
    }
    free(item);
}

void chat_msg_remove(ChatMsgList *list, ChatMsgItem *item)
{
    if (!list || !item) return;
    if (item->prev)
        item->prev->next = item->next;
    else
        list->head = item->next;
    if (item->next)
        item->next->prev = item->prev;
    else
        list->tail = item->prev;
    list->count--;
    free_item(item);
}

void chat_msg_list_clear(ChatMsgList *list)
{
    ChatMsgItem *cur = list->head;
    while (cur) {
        ChatMsgItem *next = cur->next;
        free_item(cur);
        cur = next;
    }
    list->head = NULL;
    list->tail = NULL;
    list->count = 0;
}

int chat_msg_set_text(ChatMsgItem *item, const char *text)
{
    if (!item) return -1;
    const char *src = text ? text : "";
    size_t len = strlen(src);
    char *new_text = malloc(len + 1);
    if (!new_text) return -1;
    memcpy(new_text, src, len + 1);
    if (item->text) {
        memset(item->text, 0, item->text_len);
        free(item->text);
    }
    item->text = new_text;
    item->text_len = len;
    item->dirty = 1;
    return 0;
}

int chat_msg_set_command(ChatMsgItem *item, const char *command,
                         CmdSafetyLevel safety, int blocked)
{
    if (!item || item->type != CHAT_ITEM_COMMAND) return -1;
    if (!command) return -1;
    size_t len = strlen(command);
    if (len > CMD_MAX_LEN) return -1; /* reject, don't truncate */

    char *new_cmd = malloc(len + 1);
    if (!new_cmd) return -1;
    memcpy(new_cmd, command, len + 1);

    if (item->u.cmd.command) {
        size_t old_len = strlen(item->u.cmd.command);
        memset(item->u.cmd.command, 0, old_len);
        free(item->u.cmd.command);
    }
    item->u.cmd.command = new_cmd;
    item->u.cmd.callout[0] = '\0';   /* a reused item keeps no stale call-out */
    item->u.cmd.why[0] = '\0';
    item->u.cmd.safety = safety;
    item->u.cmd.approved = -1;
    item->u.cmd.blocked = blocked;
    item->u.cmd.run = CHAT_RUN_NONE;
    /* Approval card v2: pending, non-held rows start checked (the user
     * unchecks the ones they don't want before "Run N selected"); a held
     * (blocked) row's checkbox paints disabled regardless, so leave it
     * unchecked. */
    item->u.cmd.selected = blocked ? 0 : 1;
    item->dirty = 1;
    return 0;
}

int chat_msg_set_note(ChatMsgItem *item, const char *note)
{
    if (!item || item->type != CHAT_ITEM_COMMAND) return -1;
    char *copy = NULL;
    if (note) {
        size_t len = strlen(note);
        copy = malloc(len + 1);
        if (!copy) return -1;
        memcpy(copy, note, len + 1);
    }
    if (item->u.cmd.note) {
        secure_zero(item->u.cmd.note, strlen(item->u.cmd.note));
        free(item->u.cmd.note);
    }
    item->u.cmd.note = copy;
    return 0;
}

void chat_msg_set_settings(ChatMsgItem *item, int tone, const char *opening)
{
    if (!item || item->type != CHAT_ITEM_COMMAND) return;
    item->u.cmd.settings = 1;
    item->u.cmd.settings_tone = tone;
    utf8_cut_copy(item->u.cmd.settings_opening, sizeof(item->u.cmd.settings_opening),
                  opening, 0);
    item->dirty = 1;
}

void chat_msg_set_undo(ChatMsgItem *item, const char *call_id, int state)
{
    if (!item || item->type != CHAT_ITEM_STATUS) return;
    if (call_id)
        utf8_cut_copy(item->u.status.undo_call_id, sizeof(item->u.status.undo_call_id),
                      call_id, 0);
    item->u.status.undo_state = state;
    item->dirty = 1;
}

ChatMsgItem *chat_msg_find_undo(const ChatMsgList *list, const char *call_id)
{
    if (!list || !call_id || !call_id[0]) return NULL;
    for (ChatMsgItem *it = list->head; it; it = it->next)
        if (it->type == CHAT_ITEM_STATUS && strcmp(it->u.status.undo_call_id, call_id) == 0)
            return it;
    return NULL;
}

const char *chat_settings_chip_label(int outcome)
{
    switch ((ToolDecision)outcome) {
    case TOOL_DECISION_APPROVED:  return "applied";
    case TOOL_DECISION_PENDING:   return "waiting";
    case TOOL_DECISION_EXPIRED:   return "expired, not applied";
    case TOOL_DECISION_CANCELLED: return "cancelled, not applied";
    default:                      return "not applied";
    }
}

const char *chat_card_deny_label(int settings)
{
    return settings ? "Don't apply" : "Deny all";
}

int chat_card_run_label(int settings, int checked, char *buf, size_t cap)
{
    if (!buf || cap == 0) return 0;
    int w = settings ? snprintf(buf, cap, "Apply")
                     : snprintf(buf, cap, "Run %d selected", checked);
    if (w < 0) { buf[0] = '\0'; return 0; }
    if ((size_t)w >= cap) return (int)(cap - 1);
    return w;
}

void chat_msg_set_callout(ChatMsgItem *item, const char *callout)
{
    if (!item || item->type != CHAT_ITEM_COMMAND) return;
    utf8_cut_copy(item->u.cmd.callout, sizeof(item->u.cmd.callout), callout, 0);
    item->dirty = 1;
}

void chat_msg_set_why(ChatMsgItem *item, const char *why)
{
    if (!item || item->type != CHAT_ITEM_COMMAND) return;
    utf8_cut_copy(item->u.cmd.why, sizeof(item->u.cmd.why), why, 1);
}

void chat_msg_set_batch(ChatMsgItem *item, int batch)
{
    if (!item || item->type != CHAT_ITEM_COMMAND) return;
    item->u.cmd.batch = batch;
}

void chat_msg_set_quoted(ChatMsgItem *item, int quoted)
{
    if (!item || item->type != CHAT_ITEM_COMMAND) return;
    item->u.cmd.quoted = quoted ? 1 : 0;
}

void chat_msg_set_tool(ChatMsgItem *item, int tool)
{
    if (!item || item->type != CHAT_ITEM_COMMAND) return;
    item->u.cmd.tool = tool ? 1 : 0;
    if (tool) item->u.cmd.tool_outcome = (int)TOOL_DECISION_PENDING;
}

void chat_msg_set_tool_outcome(ChatMsgItem *item, int outcome)
{
    if (!item || item->type != CHAT_ITEM_COMMAND) return;
    item->u.cmd.tool_outcome = outcome;
}

void chat_msg_apply_ceiling(ChatMsgItem *it, int prev_allowed, int next_allowed)
{
    if (!it || it->type != CHAT_ITEM_COMMAND || it->u.cmd.tool) return;
    if (next_allowed > prev_allowed) {
        if (it->u.cmd.blocked && !it->u.cmd.quoted &&
            (int)it->u.cmd.safety <= next_allowed) {
            it->u.cmd.blocked = 0;
            it->u.cmd.approved = -1;
            it->u.cmd.selected = 1;  /* no longer held -- starts checked */
        }
    } else if (next_allowed < prev_allowed) {
        if (!it->u.cmd.settled && it->u.cmd.approved == -1 &&
            (int)it->u.cmd.safety > next_allowed) {
            it->u.cmd.blocked = 1;
        }
    }
}

int chat_msg_set_thinking(ChatMsgItem *item, const char *thinking_text)
{
    if (!item || item->type != CHAT_ITEM_AI_TEXT) return -1;
    const char *src = thinking_text ? thinking_text : "";
    size_t len = strlen(src);
    char *new_text = malloc(len + 1);
    if (!new_text) return -1;
    memcpy(new_text, src, len + 1);

    if (item->u.ai.thinking_text) {
        size_t old_len = strlen(item->u.ai.thinking_text);
        memset(item->u.ai.thinking_text, 0, old_len);
        free(item->u.ai.thinking_text);
    }
    item->u.ai.thinking_text = new_text;
    item->dirty = 1;
    return 0;
}

int chat_msg_count(const ChatMsgList *list)
{
    return list ? list->count : 0;
}

ChatMsgItem *chat_msg_find(const ChatMsgList *list, int id)
{
    for (ChatMsgItem *it = list ? list->head : NULL; it; it = it->next)
        if (it->id == id) return it;
    return NULL;
}

int chat_msg_batch_index(const ChatMsgList *list, const ChatMsgItem *item)
{
    if (!list || !item) return -1;
    if (item->type != CHAT_ITEM_COMMAND || item->u.cmd.settled) return -1;

    int idx = 0;
    for (ChatMsgItem *it = list->head; it; it = it->next) {
        if (it->type != CHAT_ITEM_COMMAND || it->u.cmd.settled) continue;
        if (it->u.cmd.batch != item->u.cmd.batch) continue;
        if (it == item) return idx;
        idx++;
    }
    return -1;
}

ChatMsgItem *chat_msg_batch_first(const ChatMsgList *list, int batch)
{
    if (!list) return NULL;
    for (ChatMsgItem *it = list->head; it; it = it->next) {
        if (it->type == CHAT_ITEM_COMMAND && !it->u.cmd.settled &&
            it->u.cmd.batch == batch)
            return it;
    }
    return NULL;
}

int chat_msg_batch_settle(ChatMsgList *list, int batch)
{
    if (!list) return 0;
    int n = 0;
    for (ChatMsgItem *it = list->head; it; it = it->next) {
        if (it->type == CHAT_ITEM_COMMAND && !it->u.cmd.settled &&
            it->u.cmd.batch == batch) {
            it->u.cmd.settled = 1;
            it->dirty = 1;
            n++;
        }
    }
    return n;
}

const char *chat_cmd_label(int approved, int blocked, int quoted, int run,
                           ChatCmdIntent *intent)
{
    ChatCmdIntent i;
    const char *label;

    if (quoted) {
        label = "quoted, not run";
        i = CHAT_CMD_INTENT_DIM;
    } else if (blocked) {
        label = "held";
        i = CHAT_CMD_INTENT_WARNING;
    } else if (approved == 0) {
        label = "denied";
        i = CHAT_CMD_INTENT_DIM;
    } else if (approved == -1) {
        label = "skipped";
        i = CHAT_CMD_INTENT_DIM;
    } else if (run == CHAT_RUN_RUNNING) {
        label = "running";
        i = CHAT_CMD_INTENT_INFO;
    } else if (run == CHAT_RUN_DONE) {
        label = "ran";
        i = CHAT_CMD_INTENT_SUCCESS;
    } else if (run == CHAT_RUN_ABORTED) {
        label = "not run";
        i = CHAT_CMD_INTENT_WARNING;
    } else if (run == CHAT_RUN_UNFINISHED) {
        label = "unfinished";
        i = CHAT_CMD_INTENT_WARNING;
    } else {
        /* approved == 1, CHAT_RUN_NONE, or any unexpected run value */
        label = "queued";
        i = CHAT_CMD_INTENT_DIM;
    }

    if (intent) *intent = i;
    return label;
}

int chat_card_header_text(const char *noun, int n, int held, int quoted,
                          char *buf, size_t cap)
{
    if (!buf || cap == 0) return 0;
    buf[0] = '\0';
    size_t pos = 0;
    int w = snprintf(buf, cap, "%d %s%s", n, noun ? noun : "command",
                     n == 1 ? "" : "s");
    if (w < 0 || (size_t)w >= cap) { buf[0] = '\0'; return 0; }
    pos = (size_t)w;
    if (held > 0) {
        w = snprintf(buf + pos, cap - pos, " \xC2\xB7 %d held", held);
        if (w < 0 || (size_t)w >= cap - pos) { buf[0] = '\0'; return 0; }
        pos += (size_t)w;
    }
    if (quoted > 0) {
        w = snprintf(buf + pos, cap - pos, " \xC2\xB7 %d quoted", quoted);
        if (w < 0 || (size_t)w >= cap - pos) { buf[0] = '\0'; return 0; }
        pos += (size_t)w;
    }
    return (int)pos;
}

int chat_msg_batch_sync_run(ChatMsgList *list, int batch_id,
                            const ApprovalQueue *q, int batch_ending)
{
    if (!list || !q) return 0;

    int n = 0;
    int idx = 0;
    for (ChatMsgItem *it = list->head; it; it = it->next) {
        if (it->type != CHAT_ITEM_COMMAND || it->u.cmd.batch != batch_id)
            continue;

        if (idx >= q->count) {
            idx++;
            continue;
        }

        const ApprovalEntry *e = &q->entries[idx];
        int run;
        switch (e->status) {
        case APPROVE_EXECUTING:
            run = batch_ending ? CHAT_RUN_UNFINISHED : CHAT_RUN_RUNNING;
            break;
        case APPROVE_COMPLETED:
            run = CHAT_RUN_DONE;
            break;
        case APPROVE_APPROVED:
            run = batch_ending ? CHAT_RUN_ABORTED : CHAT_RUN_NONE;
            break;
        default:
            run = CHAT_RUN_NONE;
            break;
        }

        if (it->u.cmd.run != run) {
            it->u.cmd.run = run;
            it->dirty = 1;
        }
        n++;
        idx++;
    }
    return n;
}

/* Count one command row into *out (the rule of chat_cmd_label(), except that
 * a row still on the card has no run state yet: it awaits, or is held). */
static void count_row(ChatBatchCounts *out, const ChatMsgItem *it)
{
    out->n++;
    if (it->u.cmd.settled) out->decided++;

    if (it->u.cmd.quoted)               out->quoted++;
    else if (it->u.cmd.blocked)         out->held++;
    else if (!it->u.cmd.settled)        out->awaiting++;
    else if (it->u.cmd.approved == 0)   out->denied++;
    else if (it->u.cmd.approved == -1)  out->skipped++;
    else if (it->u.cmd.run == CHAT_RUN_RUNNING)    out->running++;
    else if (it->u.cmd.run == CHAT_RUN_DONE)       out->ran++;
    else if (it->u.cmd.run == CHAT_RUN_ABORTED)    out->not_run++;
    else if (it->u.cmd.run == CHAT_RUN_UNFINISHED) out->unfinished++;
    else                                           out->queued++;
}

int chat_msg_batch_counts(const ChatMsgList *list, int batch_id,
                          ChatBatchCounts *out)
{
    if (!out) return 0;
    memset(out, 0, sizeof(*out));
    if (!list) return 0;

    for (const ChatMsgItem *it = list->head; it; it = it->next) {
        if (it->type != CHAT_ITEM_COMMAND || it->u.cmd.batch != batch_id)
            continue;
        count_row(out, it);
    }
    return out->n;
}

int chat_msg_batch_is_folded(const ChatMsgList *list, int batch_id)
{
    if (!list || batch_id == 0) return 0;
    for (const ChatMsgItem *it = list->head; it; it = it->next)
        if (it->type == CHAT_ITEM_COMMAND && !it->u.cmd.tool &&
            it->u.cmd.batch == batch_id && it->u.cmd.fold != CHAT_FOLD_NONE)
            return 1;
    return 0;
}

/* The non-zero parts as "<count> <word>" joined by ", ", appended to buf at
 * *pos in the fixed order. 0 when it does not fit in cap. */
static int append_count_parts(const ChatBatchCounts *c, char *buf, size_t cap,
                              size_t *pos)
{
    const struct { int count; const char *word; } parts[] = {
        { c->ran,        "ran" },
        { c->running,    "running" },
        { c->unfinished, "unfinished" },
        { c->queued,     "queued" },
        { c->awaiting,   "awaiting approval" },
        { c->held,       "held" },
        { c->not_run,    "not run" },
        { c->denied,     "denied" },
        { c->skipped,    "skipped" },
        { c->quoted,     "quoted" },
    };
    int first = 1;
    for (size_t i = 0; i < sizeof(parts) / sizeof(parts[0]); i++) {
        if (parts[i].count <= 0) continue;
        int w = snprintf(buf + *pos, cap - *pos, "%s%d %s", first ? "" : ", ",
                         parts[i].count, parts[i].word);
        if (w < 0 || (size_t)w >= cap - *pos) return 0;
        *pos += (size_t)w;
        first = 0;
    }
    return 1;
}

int chat_batch_summary_text(const ChatBatchCounts *c, char *buf, size_t cap)
{
    if (!buf || cap == 0) return 0;
    buf[0] = '\0';
    if (!c || c->n < 2 || c->decided < 1) return 0;

    int w = snprintf(buf, cap, "%d commands: ", c->n);
    if (w < 0 || (size_t)w >= cap) { buf[0] = '\0'; return 0; }
    size_t pos = (size_t)w;
    if (!append_count_parts(c, buf, cap, &pos)) { buf[0] = '\0'; return 0; }
    return (int)pos;
}

int chat_batch_is_final(const ChatBatchCounts *c)
{
    if (!c) return 0;
    return c->n >= 1 && c->decided == c->n && c->running == 0 &&
           c->queued == 0 && c->awaiting == 0;
}

int chat_batch_fold_text(const ChatBatchCounts *c, char *label, size_t lcap,
                         char *summary, size_t scap, int *warn)
{
    if (label && lcap > 0) label[0] = '\0';
    if (summary && scap > 0) summary[0] = '\0';
    if (warn) *warn = 0;
    if (!label || lcap == 0 || !summary || scap == 0) return 0;
    if (!chat_batch_is_final(c)) return 0;

    int w = snprintf(label, lcap, c->n == 1 ? "%d command" : "%d commands",
                     c->n);
    if (w < 0 || (size_t)w >= lcap) { label[0] = '\0'; return 0; }
    w = snprintf(summary, scap, "\xC2\xB7 ");
    if (w < 0 || (size_t)w >= scap) {
        label[0] = '\0'; summary[0] = '\0';
        return 0;
    }
    size_t pos = (size_t)w;
    if (!append_count_parts(c, summary, scap, &pos)) {
        label[0] = '\0'; summary[0] = '\0';
        return 0;
    }
    if (warn) *warn = (c->unfinished > 0 || c->not_run > 0 || c->held > 0);
    return 1;
}

/* A row that can be part of a fold group: a settled command row that is not
 * a tool call, of a real batch. */
static int fold_candidate(const ChatMsgItem *it)
{
    return it && it->type == CHAT_ITEM_COMMAND && it->u.cmd.settled &&
           !it->u.cmd.tool && it->u.cmd.batch != 0;
}

/* Whether `a` is a decided row of the same batch as the decided row `b`. */
static int same_group(const ChatMsgItem *a, const ChatMsgItem *b)
{
    return fold_candidate(a) && a->u.cmd.batch == b->u.cmd.batch;
}

/* One batch's members, gathered by the first pass of chat_msg_fold_refresh(). */
typedef struct {
    int batch;                  /* 0 = slot unused */
    const ChatMsgItem *head;    /* the first fold candidate */
    int run;                    /* fold candidates of the batch */
    int changed;                /* a member's fold state changed */
    ChatBatchCounts c;          /* every command row of the batch */
} FoldSlot;

static FoldSlot *fold_slot(FoldSlot *tab, size_t mask, int batch)
{
    size_t h = (size_t)((unsigned)batch * 2654435761u) & mask;
    while (tab[h].batch != 0 && tab[h].batch != batch) h = (h + 1) & mask;
    return &tab[h];
}

int chat_msg_fold_refresh(ChatMsgList *list)
{
    if (!list) return 0;

    /* Pass 1: collect each batch's members once, so the whole refresh is
     * linear in the rows however many batches there are. */
    size_t ncmd = 0;
    int stale = 0;      /* a command row still carries a fold state */
    for (ChatMsgItem *it = list->head; it; it = it->next) {
        if (it->type != CHAT_ITEM_COMMAND) continue;
        /* Cleared here, before the allocation below can fail: a flag left
         * from the last refresh must not outlive this call. */
        it->u.cmd.fold_changed = 0;
        if (it->u.cmd.batch != 0) ncmd++;
        if (it->u.cmd.fold != CHAT_FOLD_NONE || it->u.cmd.fold_hidden ||
            it->u.cmd.panel)
            stale = 1;
    }
    /* No batch and nothing to unfold: the common case allocates nothing. */
    if (ncmd == 0 && !stale) return 0;
    size_t cap = 8;
    while (cap < ncmd * 2) cap <<= 1;
    FoldSlot *tab = calloc(cap, sizeof(*tab));
    if (!tab) return 0;
    for (const ChatMsgItem *it = list->head; it; it = it->next) {
        if (it->type != CHAT_ITEM_COMMAND || it->u.cmd.batch == 0) continue;
        FoldSlot *sl = fold_slot(tab, cap - 1, it->u.cmd.batch);
        sl->batch = it->u.cmd.batch;
        count_row(&sl->c, it);
        if (fold_candidate(it)) {
            if (!sl->head) sl->head = it;
            sl->run++;
        }
    }

    /* Pass 2: set every command row's fold state. Every row of the batch
     * must be a candidate of this group: otherwise rows of it sit elsewhere
     * (a tool row, or one not yet settled) and the counts would not describe
     * the group. Other rows between the members do not matter. */
    int changed = 0;
    const ChatMsgItem *prev = NULL;
    for (ChatMsgItem *it = list->head; it; prev = it, it = it->next) {
        if (it->type != CHAT_ITEM_COMMAND) continue;
        it->u.cmd.fold_changed = 0;
        int f = CHAT_FOLD_NONE, h = 0, p = 0;
        FoldSlot *sl = NULL;
        if (fold_candidate(it)) {
            sl = fold_slot(tab, cap - 1, it->u.cmd.batch);
            if (chat_batch_is_final(&sl->c) && sl->c.n == sl->run) {
                if (sl->head == it)
                    f = it->u.cmd.fold_open ? CHAT_FOLD_OPEN
                                            : CHAT_FOLD_CLOSED;
                else
                    h = !sl->head->u.cmd.fold_open;
            } else if (!chat_batch_is_final(&sl->c)) {
                p = CHAT_PANEL_IN;
                if (!same_group(prev, it)) p |= CHAT_PANEL_FIRST;
                if (!same_group(it->next, it)) p |= CHAT_PANEL_LAST;
            }
        }
        const int panel_changed = it->u.cmd.panel != p;
        if (panel_changed) {
            it->u.cmd.panel = p;
            it->dirty = 1;
        }
        if (it->u.cmd.fold != f || it->u.cmd.fold_hidden != h) {
            it->u.cmd.fold = f;
            it->u.cmd.fold_hidden = h;
            it->u.cmd.fold_changed = 1;
            changed++;
            if (sl) sl->changed = 1;
            else it->dirty = 1;
        } else if (panel_changed) {
            changed++;
        }
    }

    /* A change anywhere in a group changes its rows' heights (head and
     * hidden rows) and where the summary line sits (the last row), so the
     * layout remeasures all of them -- and only them. */
    for (ChatMsgItem *it = list->head; it; it = it->next)
        if (it->type == CHAT_ITEM_COMMAND && fold_candidate(it) &&
            fold_slot(tab, cap - 1, it->u.cmd.batch)->changed)
            it->dirty = 1;
    free(tab);
    return changed;
}

int chat_msg_fold_toggle(ChatMsgItem *head)
{
    if (!head || head->type != CHAT_ITEM_COMMAND ||
        head->u.cmd.fold == CHAT_FOLD_NONE)
        return 0;
    head->u.cmd.fold_open = !head->u.cmd.fold_open;
    return head->u.cmd.fold_open;
}

size_t utf8_cut_at(char *buf, size_t max)
{
    if (!buf || max == 0) return 0;
    size_t len = strlen(buf);
    if (len <= max - 1) return len;
    size_t cut = max - 1;
    /* buf[cut] is the first byte that does not fit; while it is a UTF-8
     * continuation byte the character it belongs to straddles the limit. */
    while (cut > 0 && ((unsigned char)buf[cut] & 0xC0) == 0x80) cut--;
    buf[cut] = '\0';
    return cut;
}

void chat_msg_append_batch_items(ChatMsgList *list, const CmdBatch *batch)
{
    if (!list || !batch) return;
    const int settled = batch->settled;
    for (int i = 0; i < batch->q.count; i++) {
        const ApprovalEntry *e = &batch->q.entries[i];
        ChatMsgItem *item = chat_msg_append(list, CHAT_ITEM_COMMAND, "");
        if (!item) continue;
        chat_msg_set_command(item, e->command, e->safety,
                             e->status == APPROVE_BLOCKED);
        chat_msg_set_quoted(item, e->quoted);
        char callout[CMD_CALLOUT_MAX];
        cmd_callout_text(e->safety_mask, e->reason, callout, sizeof(callout));
        chat_msg_set_callout(item, callout);
        chat_msg_set_why(item, e->reason);
        chat_msg_set_batch(item, batch->id);
        chat_msg_set_note(item, e->note);
        /* A settings card's row k: its details whole, made again from the
         * plan (the entry holds only a copy cut to CMD_NOTE_MAX). */
        if (e->tool && batch->settings_card && batch->settings_plan) {
            char detail[AIS_CARD_DETAIL_MAX + 128];
            if (ai_settings_card_item_detail(batch->settings_plan, i, batch->settings_provider,
                                             batch->settings_session, detail, sizeof detail) > 0)
                chat_msg_set_note(item, detail);
        }
        /* A tool call's row (outcome PENDING until its slot is answered). */
        if (e->tool) chat_msg_set_tool(item, 1);
        /* A change_settings card keeps its look and its opening line. */
        if (e->tool && batch->settings_card)
            chat_msg_set_settings(item, batch->settings_tone, batch->settings_opening);
        /* Approved/denied as the click left them (APPROVED, EXECUTING and
         * COMPLETED read approved, DENIED denied), whether or not the card
         * is still up. */
        switch (e->status) {
        case APPROVE_APPROVED:
        case APPROVE_EXECUTING:
        case APPROVE_COMPLETED:
            item->u.cmd.approved = 1;
            break;
        case APPROVE_DENIED:
            item->u.cmd.approved = 0;
            break;
        case APPROVE_PENDING:
        case APPROVE_BLOCKED:
        default:
            break;
        }
        item->u.cmd.settled = settled;
    }

    /* Run state comes from the same queue, so a rebuilt display (session
     * switch, --ui-demo=executing) shows "running"/"ran" exactly where the
     * live panel does instead of falling back to "queued". The batch is
     * alive here by definition -- a rebuild only ever replays batches still
     * in the set -- hence batch_ending = 0. */
    chat_msg_batch_sync_run(list, batch->id, &batch->q, 0);
}
