/* src/core/cmd_batch.c */
#include "cmd_batch.h"
#include "run_command.h"
#include <stdlib.h>
#include <string.h>

void cmd_batch_release(CmdBatch *b)
{
    if (!b) return;
    runcmd_reply_free(b->runcmd);
    free(b->settings_plan);
    free(b);
}

void cmd_batch_set_init(CmdBatchSet *set)
{
    if (!set) return;
    memset(set, 0, sizeof(*set));
    set->next_id = 1;
}

void cmd_batch_set_free(CmdBatchSet *set)
{
    if (!set) return;
    for (int i = 0; i < set->count; i++) {
        cmd_batch_release(set->b[i]);
        set->b[i] = NULL;
    }
    set->count = 0;
}

CmdBatch *cmd_batch_add(CmdBatchSet *set, const ApprovalQueue *defaults,
                        int *evicted_id)
{
    if (evicted_id) *evicted_id = 0;
    if (!set) return NULL;

    CmdBatch *nb = calloc(1, sizeof(*nb));
    if (!nb) return NULL;

    if (set->count >= CMD_BATCH_MAX) {
        CmdBatch *old = set->b[0];
        if (evicted_id) *evicted_id = old->id;
        /* Spec 8: a run_command batch is unreachable here. Its conversation
         * ends on the tool_use, so no reply can add the batch that would push
         * it out; release frees its state all the same. */
        cmd_batch_release(old);
        for (int i = 1; i < set->count; i++)
            set->b[i - 1] = set->b[i];
        set->count--;
    }

    nb->id = set->next_id++;
    nb->reply_msg = -1;
    nb->reply_hash = 0;
    chat_approval_init(&nb->q);
    if (defaults) {
        nb->q.policy = defaults->policy;
        cmd_policy_clamp(&nb->q.policy);
        nb->q.conn = defaults->conn;
    }

    set->b[set->count++] = nb;
    return nb;
}

CmdBatch *cmd_batch_find(CmdBatchSet *set, int id)
{
    if (!set) return NULL;
    for (int i = 0; i < set->count; i++) {
        if (set->b[i] && set->b[i]->id == id)
            return set->b[i];
    }
    return NULL;
}

void cmd_batch_remove(CmdBatchSet *set, int id)
{
    if (!set) return;
    for (int i = 0; i < set->count; i++) {
        if (set->b[i] && set->b[i]->id == id) {
            cmd_batch_release(set->b[i]);
            for (int j = i + 1; j < set->count; j++)
                set->b[j - 1] = set->b[j];
            set->count--;
            set->b[set->count] = NULL;
            return;
        }
    }
}

int cmd_batch_is_tool(const CmdBatch *b)
{
    return b && b->tool_stream_id != 0;
}

int cmd_batch_full(const CmdBatchSet *set)
{
    return !set || set->count >= CMD_BATCH_MAX;
}

CmdBatch *cmd_batch_runcmd(CmdBatchSet *set)
{
    if (!set) return NULL;
    for (int i = 0; i < set->count; i++)
        if (set->b[i] && set->b[i]->runcmd) return set->b[i];
    return NULL;
}

CmdBatch *cmd_batch_first_pending(CmdBatchSet *set)
{
    if (!set) return NULL;
    for (int i = 0; i < set->count; i++) {
        if (set->b[i] && !cmd_batch_is_tool(set->b[i]) &&
            chat_approval_needs_user(&set->b[i]->q))
            return set->b[i];
    }
    return NULL;
}

int cmd_batch_undecided(const CmdBatch *b)
{
    return b && !cmd_batch_is_tool(b) && !b->settled && !chat_approval_all_decided(&b->q);
}

CmdBatch *cmd_batch_next_runnable(CmdBatchSet *set)
{
    if (!set) return NULL;
    for (int i = 0; i < set->count; i++) {
        if (set->b[i] && !cmd_batch_is_tool(set->b[i]) &&
            !cmd_batch_undecided(set->b[i]) &&
            chat_approval_next_approved(&set->b[i]->q) >= 0)
            return set->b[i];
    }
    return NULL;
}

int cmd_batch_lapsed(const CmdBatch *b, uint32_t conn)
{
    if (!b || cmd_batch_is_tool(b)) return 0;
    for (int i = 0; i < b->q.count; i++) {
        const ApprovalEntry *e = &b->q.entries[i];
        if (e->status == APPROVE_APPROVED && !e->tool && e->conn != conn) return 1;
    }
    return 0;
}

CmdBatch *cmd_batch_next_lapsed(CmdBatchSet *set, uint32_t conn, int except_id)
{
    if (!set) return NULL;
    for (int i = 0; i < set->count; i++)
        if (set->b[i] && set->b[i]->id != except_id && cmd_batch_lapsed(set->b[i], conn))
            return set->b[i];
    return NULL;
}

int cmd_batch_finished(const CmdBatch *b)
{
    if (!b) return 0;
    for (int i = 0; i < b->q.count; i++) {
        const ApprovalEntry *e = &b->q.entries[i];
        if (e->status == APPROVE_PENDING) return 0;
        if (e->tool) continue;
        if (e->status == APPROVE_APPROVED || e->status == APPROVE_EXECUTING)
            return 0;
    }
    return 1;
}
