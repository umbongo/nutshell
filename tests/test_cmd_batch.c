/* tests/test_cmd_batch.c */
#include "test_framework.h"
#include "cmd_batch.h"
#include "run_command.h"
#include "ai_settings_decide.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

int test_cmd_batch_set_init_empty(void) {
    TEST_BEGIN();
    CmdBatchSet set;
    cmd_batch_set_init(&set);
    ASSERT_EQ(set.count, 0);
    ASSERT_EQ(set.next_id, 1);
    TEST_END();
}

int test_cmd_batch_add_assigns_sequential_ids(void) {
    TEST_BEGIN();
    CmdBatchSet set;
    cmd_batch_set_init(&set);
    CmdBatch *a = cmd_batch_add(&set, NULL, NULL);
    CmdBatch *b = cmd_batch_add(&set, NULL, NULL);
    CmdBatch *c = cmd_batch_add(&set, NULL, NULL);
    ASSERT_NOT_NULL(a);
    ASSERT_NOT_NULL(b);
    ASSERT_NOT_NULL(c);
    ASSERT_EQ(a->id, 1);
    ASSERT_EQ(b->id, 2);
    ASSERT_EQ(c->id, 3);
    ASSERT_EQ(set.count, 3);
    cmd_batch_set_free(&set);
    TEST_END();
}

int test_cmd_batch_add_inits_queue(void) {
    TEST_BEGIN();
    CmdBatchSet set;
    cmd_batch_set_init(&set);
    CmdBatch *a = cmd_batch_add(&set, NULL, NULL);
    ASSERT_NOT_NULL(a);
    ASSERT_EQ(a->q.count, 0);
    /* NULL defaults leaves the new batch's policy at cmd_policy_default() */
    CmdPolicy def = cmd_policy_default();
    ASSERT_EQ(a->q.policy.allowed, def.allowed);
    ASSERT_EQ(a->q.policy.unattended, def.unattended);
    cmd_batch_set_free(&set);
    TEST_END();
}

int test_cmd_batch_add_copies_defaults(void) {
    TEST_BEGIN();
    CmdBatchSet set;
    cmd_batch_set_init(&set);
    ApprovalQueue defaults;
    chat_approval_init(&defaults);
    /* A non-default policy -- Write with Auto-approve on -- must carry over
     * from the session into a freshly added batch. */
    cmd_policy_set_allowed(&defaults.policy, CMD_WRITE);
    cmd_policy_set_auto(&defaults.policy, 1);
    CmdBatch *a = cmd_batch_add(&set, &defaults, NULL);
    ASSERT_NOT_NULL(a);
    ASSERT_EQ(a->q.policy.allowed, CMD_WRITE);
    ASSERT_EQ(a->q.policy.unattended, CMD_WRITE);

    /* cmd_batch_add() clamps what it copies, so a split default (only a
     * test can make one) arrives with the button off (spec 2026-10-18 s2). */
    cmd_policy_set_unattended(&defaults.policy, CMD_READ);
    CmdBatch *b = cmd_batch_add(&set, &defaults, NULL);
    ASSERT_NOT_NULL(b);
    ASSERT_EQ(b->q.policy.allowed, CMD_WRITE);
    ASSERT_EQ(b->q.policy.unattended, POLICY_NONE);
    cmd_batch_set_free(&set);
    TEST_END();
}

int test_cmd_batch_find_present_and_absent(void) {
    TEST_BEGIN();
    CmdBatchSet set;
    cmd_batch_set_init(&set);
    CmdBatch *a = cmd_batch_add(&set, NULL, NULL);
    CmdBatch *found = cmd_batch_find(&set, a->id);
    ASSERT_TRUE(found == a);
    ASSERT_NULL(cmd_batch_find(&set, 999));
    cmd_batch_set_free(&set);
    TEST_END();
}

int test_cmd_batch_remove_middle(void) {
    TEST_BEGIN();
    CmdBatchSet set;
    cmd_batch_set_init(&set);
    CmdBatch *a = cmd_batch_add(&set, NULL, NULL);
    CmdBatch *b = cmd_batch_add(&set, NULL, NULL);
    CmdBatch *c = cmd_batch_add(&set, NULL, NULL);
    int b_id = b->id;
    cmd_batch_remove(&set, b_id);
    ASSERT_EQ(set.count, 2);
    ASSERT_NULL(cmd_batch_find(&set, b_id));
    ASSERT_TRUE(cmd_batch_find(&set, a->id) == a);
    ASSERT_TRUE(cmd_batch_find(&set, c->id) == c);
    cmd_batch_set_free(&set);
    TEST_END();
}

int test_cmd_batch_remove_absent_is_noop(void) {
    TEST_BEGIN();
    CmdBatchSet set;
    cmd_batch_set_init(&set);
    cmd_batch_add(&set, NULL, NULL);
    cmd_batch_remove(&set, 999);
    ASSERT_EQ(set.count, 1);
    cmd_batch_set_free(&set);
    TEST_END();
}

/* Adding a 9th batch (CMD_BATCH_MAX == 8) evicts the oldest, reports its
 * id, and every id assigned across the whole sequence stays unique. */
int test_cmd_batch_add_evicts_oldest_when_full(void) {
    TEST_BEGIN();
    CmdBatchSet set;
    cmd_batch_set_init(&set);
    CmdBatch *batches[9];
    int ids[9];
    for (int i = 0; i < 8; i++) {
        batches[i] = cmd_batch_add(&set, NULL, NULL);
        ASSERT_NOT_NULL(batches[i]);
        ids[i] = batches[i]->id;
    }
    ASSERT_EQ(set.count, CMD_BATCH_MAX);

    int evicted_id = -1;
    batches[8] = cmd_batch_add(&set, NULL, &evicted_id);
    ASSERT_NOT_NULL(batches[8]);
    ids[8] = batches[8]->id;

    /* First batch's id was evicted */
    ASSERT_EQ(evicted_id, ids[0]);
    ASSERT_EQ(set.count, CMD_BATCH_MAX);
    ASSERT_NULL(cmd_batch_find(&set, ids[0]));

    /* Every id issued (1..9) is unique */
    for (int i = 0; i < 9; i++)
        for (int j = i + 1; j < 9; j++)
            ASSERT_TRUE(ids[i] != ids[j]);

    /* The oldest surviving batch is now what was batches[1] */
    ASSERT_TRUE(cmd_batch_find(&set, ids[1]) == batches[1]);
    ASSERT_TRUE(set.b[0] == batches[1]);
    ASSERT_TRUE(set.b[CMD_BATCH_MAX - 1] == batches[8]);

    cmd_batch_set_free(&set);
    TEST_END();
}

int test_cmd_batch_add_no_eviction_reports_zero(void) {
    TEST_BEGIN();
    CmdBatchSet set;
    cmd_batch_set_init(&set);
    int evicted_id = -1;
    cmd_batch_add(&set, NULL, &evicted_id);
    ASSERT_EQ(evicted_id, 0);
    cmd_batch_set_free(&set);
    TEST_END();
}

int test_cmd_batch_first_pending_oldest_needing_user(void) {
    TEST_BEGIN();
    CmdBatchSet set;
    cmd_batch_set_init(&set);
    CmdBatch *a = cmd_batch_add(&set, NULL, NULL);
    CmdBatch *b = cmd_batch_add(&set, NULL, NULL);

    /* a fully decided (nothing pending); b still has a pending entry */
    chat_approval_add(&a->q, "echo a", CMD_PLATFORM_LINUX);
    chat_approval_approve(&a->q, 0);
    chat_approval_add(&b->q, "echo b", CMD_PLATFORM_LINUX);

    CmdBatch *pending = cmd_batch_first_pending(&set);
    ASSERT_TRUE(pending == b);

    cmd_batch_set_free(&set);
    TEST_END();
}

int test_cmd_batch_first_pending_none(void) {
    TEST_BEGIN();
    CmdBatchSet set;
    cmd_batch_set_init(&set);
    CmdBatch *a = cmd_batch_add(&set, NULL, NULL);
    chat_approval_add(&a->q, "echo a", CMD_PLATFORM_LINUX);
    chat_approval_approve(&a->q, 0);
    ASSERT_NULL(cmd_batch_first_pending(&set));
    cmd_batch_set_free(&set);
    TEST_END();
}

int test_cmd_batch_next_runnable_oldest_with_approved(void) {
    TEST_BEGIN();
    CmdBatchSet set;
    cmd_batch_set_init(&set);
    CmdBatch *a = cmd_batch_add(&set, NULL, NULL);
    CmdBatch *b = cmd_batch_add(&set, NULL, NULL);

    /* a has nothing approved yet (still pending); b has an approved entry */
    chat_approval_add(&a->q, "echo a", CMD_PLATFORM_LINUX);
    chat_approval_add(&b->q, "echo b", CMD_PLATFORM_LINUX);
    chat_approval_approve(&b->q, 0);

    CmdBatch *runnable = cmd_batch_next_runnable(&set);
    ASSERT_TRUE(runnable == b);

    /* Once a also has an approved entry, a (older) wins */
    chat_approval_approve(&a->q, 0);
    runnable = cmd_batch_next_runnable(&set);
    ASSERT_TRUE(runnable == a);

    cmd_batch_set_free(&set);
    TEST_END();
}

/* conv_mark defaults to 0 (from cmd_batch_add's calloc) and is a plain
 * settable field the caller records the conversation length into. */
int test_cmd_batch_conv_mark_defaults_zero_and_settable(void) {
    TEST_BEGIN();
    CmdBatchSet set;
    cmd_batch_set_init(&set);
    CmdBatch *a = cmd_batch_add(&set, NULL, NULL);
    ASSERT_NOT_NULL(a);
    ASSERT_EQ(a->conv_mark, 0);
    a->conv_mark = 5;
    ASSERT_EQ(a->conv_mark, 5);
    cmd_batch_set_free(&set);
    TEST_END();
}

int test_cmd_batch_next_runnable_none(void) {
    TEST_BEGIN();
    CmdBatchSet set;
    cmd_batch_set_init(&set);
    CmdBatch *a = cmd_batch_add(&set, NULL, NULL);
    chat_approval_add(&a->q, "echo a", CMD_PLATFORM_LINUX);
    ASSERT_NULL(cmd_batch_next_runnable(&set));
    cmd_batch_set_free(&set);
    TEST_END();
}

/* user_acted defaults to 0 (from cmd_batch_add's calloc) and is a plain
 * settable field the Run/Approve click paths set. */
int test_cmd_batch_add_user_acted_zero(void) {
    TEST_BEGIN();
    CmdBatchSet set;
    cmd_batch_set_init(&set);
    CmdBatch *a = cmd_batch_add(&set, NULL, NULL);
    ASSERT_NOT_NULL(a);
    ASSERT_EQ(a->user_acted, 0);
    a->user_acted = 1;
    ASSERT_EQ(a->user_acted, 1);
    cmd_batch_set_free(&set);
    TEST_END();
}

int test_cmd_batch_skips_tool_batches(void) {
    TEST_BEGIN();
    CmdBatchSet set;
    cmd_batch_set_init(&set);
    CmdBatch *t = cmd_batch_add(&set, NULL, NULL);
    CmdBatch *c = cmd_batch_add(&set, NULL, NULL);
    ASSERT_NOT_NULL(t);
    ASSERT_NOT_NULL(c);
    ASSERT_EQ(cmd_batch_is_tool(t), 0);
    t->tool_stream_id = 5;
    t->tool_gen = 2;
    ASSERT_EQ(cmd_batch_is_tool(t), 1);
    ASSERT_EQ(cmd_batch_is_tool(c), 0);
    ASSERT_EQ(cmd_batch_is_tool(NULL), 0);
    ASSERT_EQ(chat_approval_add_tool(&t->q, "doc_fetch: https://a.test/", "u",
                                     CMD_SENSITIVE), 0);
    ASSERT_EQ(chat_approval_add_session(&c->q, "ls -la", CMD_PLATFORM_LINUX, 0), 0);
    c->q.entries[0].status = APPROVE_PENDING;

    /* the tool batch needs the user, but is not the one the harness acts on */
    ASSERT_EQ(chat_approval_needs_user(&t->q), 1);
    ASSERT_TRUE(cmd_batch_first_pending(&set) == c);

    /* an approved tool row is not runnable */
    ASSERT_EQ(chat_approval_approve(&t->q, 0), 0);
    ASSERT_NULL(cmd_batch_next_runnable(&set));
    ASSERT_EQ(chat_approval_approve(&c->q, 0), 0);
    ASSERT_TRUE(cmd_batch_next_runnable(&set) == c);

    /* with only the tool batch left, nothing is pending or runnable */
    cmd_batch_remove(&set, c->id);
    ASSERT_NULL(cmd_batch_first_pending(&set));
    ASSERT_NULL(cmd_batch_next_runnable(&set));
    cmd_batch_set_free(&set);
    TEST_END();
}

int test_cmd_batch_full(void) {
    TEST_BEGIN();
    CmdBatchSet set;
    cmd_batch_set_init(&set);
    ASSERT_EQ(cmd_batch_full(&set), 0);
    for (int i = 0; i < CMD_BATCH_MAX - 1; i++)
        ASSERT_NOT_NULL(cmd_batch_add(&set, NULL, NULL));
    ASSERT_EQ(set.count, CMD_BATCH_MAX - 1);
    ASSERT_EQ(cmd_batch_full(&set), 0);
    ASSERT_NOT_NULL(cmd_batch_add(&set, NULL, NULL));
    ASSERT_EQ(cmd_batch_full(&set), 1);
    ASSERT_EQ(cmd_batch_full(NULL), 1);
    cmd_batch_set_free(&set);
    TEST_END();
}

/* reply_msg is the producing reply's index, set by the caller; a batch that
 * was never given one says so (-1) instead of pointing at message 0. */
int test_cmd_batch_reply_msg_defaults_unset(void) {
    TEST_BEGIN();
    CmdBatchSet set;
    cmd_batch_set_init(&set);
    CmdBatch *b = cmd_batch_add(&set, NULL, NULL);
    ASSERT_NOT_NULL(b);
    ASSERT_EQ(b->reply_msg, -1);
    ASSERT_EQ((int)b->reply_hash, 0);   /* the producing reply's hash: unset */
    b->reply_msg = 6;
    b->reply_hash = 0xDEADBEEFu;
    ASSERT_EQ(cmd_batch_find(&set, b->id)->reply_hash, 0xDEADBEEFu);
    ASSERT_EQ(cmd_batch_find(&set, b->id)->reply_msg, 6);
    cmd_batch_set_free(&set);
    TEST_END();
}

/* ---- cmd_batch_finished: nothing left to ask or to run ---- */

static void put_status(CmdBatch *b, int n, const ApprovalStatus *st)
{
    chat_approval_reset(&b->q);
    for (int i = 0; i < n; i++) {
        b->q.entries[i].status = st[i];
        snprintf(b->q.entries[i].command, sizeof(b->q.entries[i].command),
                 "echo %d", i);
    }
    b->q.count = n;
}

int test_cmd_batch_finished_rule(void) {
    TEST_BEGIN();
    CmdBatchSet set;
    cmd_batch_set_init(&set);
    CmdBatch *b = cmd_batch_add(&set, NULL, NULL);
    ASSERT_NOT_NULL(b);

    /* All decided and idle: completed, denied and held rows only. */
    ApprovalStatus idle[] = { APPROVE_COMPLETED, APPROVE_DENIED,
                              APPROVE_BLOCKED };
    put_status(b, 3, idle);
    ASSERT_EQ(cmd_batch_finished(b), 1);

    /* One EXECUTING: still in flight, whatever else is decided. This is the
     * last pending row denied while another command runs. */
    ApprovalStatus exec[] = { APPROVE_EXECUTING, APPROVE_DENIED };
    put_status(b, 2, exec);
    ASSERT_EQ(cmd_batch_finished(b), 0);

    /* One APPROVED, not yet sent. */
    ApprovalStatus appr[] = { APPROVE_COMPLETED, APPROVE_APPROVED };
    put_status(b, 2, appr);
    ASSERT_EQ(cmd_batch_finished(b), 0);

    /* All denied. */
    ApprovalStatus denied[] = { APPROVE_DENIED, APPROVE_DENIED };
    put_status(b, 2, denied);
    ASSERT_EQ(cmd_batch_finished(b), 1);

    /* A PENDING row still needs the user. */
    ApprovalStatus pend[] = { APPROVE_DENIED, APPROVE_PENDING };
    put_status(b, 2, pend);
    ASSERT_EQ(cmd_batch_finished(b), 0);

    /* An empty queue has nothing left to run; NULL is not a finished batch. */
    put_status(b, 0, NULL);
    ASSERT_EQ(cmd_batch_finished(b), 1);
    ASSERT_EQ(cmd_batch_finished(NULL), 0);

    /* A tool call's row is decided by its click and never dispatched:
     * APPROVED there does not keep the batch alive (it matches
     * chat_approval_next_approved, which skips tool rows). */
    put_status(b, 1, appr + 1);
    b->q.entries[0].tool = 1;
    ASSERT_EQ(cmd_batch_finished(b), 1);
    b->q.entries[0].status = APPROVE_PENDING;
    ASSERT_EQ(cmd_batch_finished(b), 0);

    cmd_batch_set_free(&set);
    TEST_END();
}

/* CmdBatch.settled says the live view has settled the batch's rows (a rebuild
 * reads it): a new batch starts unsettled, whether or not the add evicted an
 * older, settled one, and the flag stays with its own batch. */
int test_cmd_batch_settled_flag_lifecycle(void) {
    TEST_BEGIN();
    CmdBatchSet set;
    cmd_batch_set_init(&set);
    CmdBatch *first = cmd_batch_add(&set, NULL, NULL);
    ASSERT_NOT_NULL(first);
    ASSERT_EQ(first->settled, 0);

    first->settled = 1;
    CmdBatch *second = cmd_batch_add(&set, NULL, NULL);
    ASSERT_NOT_NULL(second);
    ASSERT_EQ(second->settled, 0);
    ASSERT_EQ(cmd_batch_find(&set, first->id)->settled, 1);

    /* Fill the set with settled batches; the add that evicts the oldest
     * still hands back an unsettled batch. */
    for (int i = 0; i < CMD_BATCH_MAX; i++) {
        int evicted = 0;
        CmdBatch *b = cmd_batch_add(&set, NULL, &evicted);
        ASSERT_NOT_NULL(b);
        ASSERT_EQ(b->settled, 0);
        b->settled = 1;
    }
    ASSERT_EQ(set.count, CMD_BATCH_MAX);
    int evicted = 0;
    CmdBatch *b = cmd_batch_add(&set, NULL, &evicted);
    ASSERT_NOT_NULL(b);
    ASSERT_TRUE(evicted > 0);
    ASSERT_EQ(b->settled, 0);
    ASSERT_EQ(set.b[0]->settled, 1);   /* the survivors keep theirs */
    cmd_batch_set_free(&set);
    TEST_END();
}

/* ---- run_command's per-batch state (spec decision 6) ---- */

/* A reply with `n` command calls whose captures own heap text. */
static struct RunCmdReply *make_runcmd_reply(int n)
{
    AiToolCall *c = calloc((size_t)n, sizeof(*c));
    if (!c) return NULL;
    for (int i = 0; i < n; i++) {
        snprintf(c[i].id, sizeof(c[i].id), "id%d", i);
        snprintf(c[i].name, sizeof(c[i].name), "%s", RUNCMD_TOOL_NAME);
        snprintf(c[i].input_json, sizeof(c[i].input_json), "{\"command\":\"echo %d\"}", i);
    }
    RunCmdReply *r = runcmd_plan(c, n);
    free(c);
    if (!r) return NULL;
    for (int i = 0; i < r->n_calls; i++) {
        r->calls[i].cap.head = malloc(8);
        r->calls[i].cap.tail = malloc(8);
        if (r->calls[i].cap.head) memcpy(r->calls[i].cap.head, "head", 5);
        if (r->calls[i].cap.tail) memcpy(r->calls[i].cap.tail, "tail", 5);
        r->calls[i].cap.head_len = 4;
        r->calls[i].cap.tail_len = 4;
    }
    return r;
}

int test_cmd_batch_release_frees_runcmd(void)
{
    TEST_BEGIN();
    CmdBatchSet set;
    cmd_batch_set_init(&set);

    /* removed */
    CmdBatch *a = cmd_batch_add(&set, NULL, NULL);
    ASSERT_NOT_NULL(a);
    a->runcmd = make_runcmd_reply(2);
    ASSERT_NOT_NULL(a->runcmd);
    int aid = a->id;
    cmd_batch_remove(&set, aid);
    ASSERT_EQ(set.count, 0);

    /* freed by set_free */
    CmdBatch *b = cmd_batch_add(&set, NULL, NULL);
    ASSERT_NOT_NULL(b);
    b->runcmd = make_runcmd_reply(3);
    ASSERT_NOT_NULL(b->runcmd);
    cmd_batch_set_free(&set);
    ASSERT_EQ(set.count, 0);

    /* evicted by the 9th add, id reported */
    cmd_batch_set_init(&set);
    CmdBatch *first = cmd_batch_add(&set, NULL, NULL);
    ASSERT_NOT_NULL(first);
    first->runcmd = make_runcmd_reply(1);
    ASSERT_NOT_NULL(first->runcmd);
    int first_id = first->id;
    for (int i = 1; i < CMD_BATCH_MAX; i++)
        ASSERT_NOT_NULL(cmd_batch_add(&set, NULL, NULL));
    int evicted = 0;
    CmdBatch *ninth = cmd_batch_add(&set, NULL, &evicted);
    ASSERT_NOT_NULL(ninth);
    ASSERT_EQ(evicted, first_id);
    ASSERT_EQ(set.count, CMD_BATCH_MAX);
    ASSERT_NULL(cmd_batch_find(&set, first_id));
    cmd_batch_set_free(&set);

    /* direct release; NULL-safe; a batch with no runcmd */
    CmdBatch *d = calloc(1, sizeof(*d));
    ASSERT_NOT_NULL(d);
    d->runcmd = make_runcmd_reply(2);
    ASSERT_NOT_NULL(d->runcmd);
    cmd_batch_release(d);
    cmd_batch_release(NULL);
    d = calloc(1, sizeof(*d));
    ASSERT_NOT_NULL(d);
    cmd_batch_release(d);
    TEST_END();
}

int test_cmd_batch_runcmd_finds(void)
{
    TEST_BEGIN();
    CmdBatchSet set;
    cmd_batch_set_init(&set);
    ASSERT_NULL(cmd_batch_runcmd(NULL));
    ASSERT_NULL(cmd_batch_runcmd(&set));
    CmdBatch *a = cmd_batch_add(&set, NULL, NULL);
    CmdBatch *b = cmd_batch_add(&set, NULL, NULL);
    ASSERT_NOT_NULL(a);
    ASSERT_NOT_NULL(b);
    ASSERT_NULL(a->runcmd);
    ASSERT_NULL(cmd_batch_runcmd(&set));
    b->runcmd = make_runcmd_reply(1);
    ASSERT_NOT_NULL(b->runcmd);
    ASSERT_TRUE(cmd_batch_runcmd(&set) == b);
    cmd_batch_set_free(&set);
    TEST_END();
}

int test_cmd_batch_release_frees_settings_plan(void) {
    TEST_BEGIN();
    CmdBatchSet set;
    cmd_batch_set_init(&set);
    CmdBatch *a = cmd_batch_add(&set, NULL, NULL);
    ASSERT_NOT_NULL(a);
    if (a) {
        ASSERT_NULL(a->settings_plan);
        a->settings_plan = (struct AiSettingsPlan *)calloc(1, sizeof(AiSettingsPlan));
        ASSERT_NOT_NULL(a->settings_plan);
    }
    cmd_batch_remove(&set, a ? a->id : 0);   /* frees the plan (SAN=1 sees a leak) */
    CmdBatch *b = cmd_batch_add(&set, NULL, NULL);
    if (b) b->settings_plan = (struct AiSettingsPlan *)calloc(1, sizeof(AiSettingsPlan));
    cmd_batch_set_free(&set);
    TEST_END();
}

/* An approval is for one connection: a batch that still has one for another has
 * lapsed. What only waits for the user, or is done, has not. */
int test_cmd_batch_lapsed(void) {
    TEST_BEGIN();
    CmdBatchSet set;
    cmd_batch_set_init(&set);
    ApprovalQueue defaults;
    chat_approval_init(&defaults);
    defaults.conn = 7;
    CmdBatch *a = cmd_batch_add(&set, &defaults, NULL);
    CmdBatch *b = cmd_batch_add(&set, &defaults, NULL);
    CmdBatch *t = cmd_batch_add(&set, &defaults, NULL);
    ASSERT_TRUE(a && b && t);
    ASSERT_EQ(a->q.conn, 7u);
    for (int i = 0; i < 3; i++) {
        ASSERT_EQ(chat_approval_add(&a->q, "ls", CMD_PLATFORM_LINUX), i);
        ASSERT_EQ(chat_approval_add(&b->q, "ls", CMD_PLATFORM_LINUX), i);
    }
    ASSERT_EQ(cmd_batch_lapsed(a, 8), 0);            /* nothing approved */
    ASSERT_EQ(chat_approval_approve(&a->q, 1), 0);
    ASSERT_EQ(a->q.entries[1].conn, 7u);
    ASSERT_EQ(a->q.entries[0].conn, 0u);
    ASSERT_EQ(cmd_batch_lapsed(a, 7), 0);
    ASSERT_EQ(cmd_batch_lapsed(a, 8), 1);
    ASSERT_EQ(cmd_batch_lapsed(a, 0), 1);            /* no connection at all */
    a->q.conn = 8;                                   /* one more, in the next connection */
    ASSERT_EQ(chat_approval_approve(&a->q, 2), 0);
    ASSERT_EQ(cmd_batch_lapsed(a, 8), 1);            /* the first yes was not for it */
    chat_approval_set_executing(&a->q, 1);           /* sent: no longer to be held back */
    ASSERT_EQ(cmd_batch_lapsed(a, 8), 0);

    b->q.conn = 0;                                   /* approved with none attached */
    ASSERT_EQ(chat_approval_approve_all(&b->q), 3);
    ASSERT_EQ(cmd_batch_lapsed(b, 0), 0);
    ASSERT_EQ(cmd_batch_lapsed(b, 8), 1);

    t->tool_stream_id = 5;                           /* a tool card is decided by its click */
    ASSERT_TRUE(chat_approval_add_tool(&t->q, "tool", "", CMD_READ) >= 0);
    ASSERT_EQ(chat_approval_approve_all(&t->q), 1);
    ASSERT_EQ(cmd_batch_lapsed(t, 8), 0);
    ASSERT_EQ(cmd_batch_lapsed(NULL, 8), 0);

    ASSERT_TRUE(cmd_batch_next_lapsed(&set, 8, 0) == b);
    ASSERT_TRUE(cmd_batch_next_lapsed(&set, 9, 0) == a);
    ASSERT_TRUE(cmd_batch_next_lapsed(&set, 9, a->id) == b);
    ASSERT_NULL(cmd_batch_next_lapsed(&set, 8, b->id));
    ASSERT_NULL(cmd_batch_next_lapsed(NULL, 8, 0));
    cmd_batch_set_free(&set);
    TEST_END();
}

/* Auto-approve approves for the connection of the moment; a new entry in a used
 * slot starts without one. */
int test_approval_is_for_the_queues_connection(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    cmd_policy_set_auto(&q.policy, 1);
    q.conn = 3;
    ASSERT_EQ(chat_approval_add(&q, "ls", CMD_PLATFORM_LINUX), 0);
    ASSERT_EQ(q.entries[0].status, APPROVE_APPROVED);
    ASSERT_EQ(q.entries[0].conn, 3u);
    q.count = 0;                                     /* the slot keeps its old bytes */
    cmd_policy_set_auto(&q.policy, 0);
    ASSERT_EQ(chat_approval_add(&q, "ls", CMD_PLATFORM_LINUX), 0);
    ASSERT_EQ(q.entries[0].status, APPROVE_PENDING);
    ASSERT_EQ(q.entries[0].conn, 0u);
    chat_approval_reset(&q);
    ASSERT_EQ(q.conn, 3u);
    TEST_END();
}

/* A card with an undecided row starts nothing, its approved row included; the
 * next card is not held up by it. Once settled it runs, even when a raised
 * ceiling has turned a held row of it into one that waits. */
int test_cmd_batch_undecided_card_is_not_runnable(void) {
    TEST_BEGIN();
    CmdBatchSet set;
    cmd_batch_set_init(&set);
    CmdBatch *a = cmd_batch_add(&set, NULL, NULL);
    CmdBatch *b = cmd_batch_add(&set, NULL, NULL);
    ASSERT_TRUE(a && b);
    ASSERT_EQ(cmd_batch_undecided(a), 0);            /* an empty queue asks nothing */
    for (int i = 0; i < 2; i++)
        ASSERT_EQ(chat_approval_add(&a->q, "uptime", CMD_PLATFORM_LINUX), i);
    ASSERT_EQ(cmd_batch_undecided(a), 1);
    ASSERT_EQ(chat_approval_approve(&a->q, 0), 0);
    ASSERT_EQ(cmd_batch_undecided(a), 1);
    ASSERT_NULL(cmd_batch_next_runnable(&set));
    ASSERT_EQ(chat_approval_add(&b->q, "uptime", CMD_PLATFORM_LINUX), 0);
    ASSERT_EQ(chat_approval_approve(&b->q, 0), 0);
    ASSERT_TRUE(cmd_batch_next_runnable(&set) == b);

    ASSERT_EQ(chat_approval_deny(&a->q, 1), 0);      /* the last row is decided */
    ASSERT_EQ(cmd_batch_undecided(a), 0);
    ASSERT_TRUE(cmd_batch_next_runnable(&set) == a);

    a->q.entries[1].status = APPROVE_BLOCKED;
    ASSERT_TRUE(cmd_batch_next_runnable(&set) == a);
    a->settled = 1;
    ASSERT_EQ(chat_approval_unblock_all(&a->q), 1);
    ASSERT_EQ((int)a->q.entries[1].status, (int)APPROVE_PENDING);
    ASSERT_EQ(cmd_batch_undecided(a), 0);
    ASSERT_TRUE(cmd_batch_next_runnable(&set) == a);

    CmdBatch *t = cmd_batch_add(&set, NULL, NULL);
    t->tool_stream_id = 5;
    ASSERT_TRUE(chat_approval_add_tool(&t->q, "tool", "", CMD_READ) >= 0);
    ASSERT_EQ(cmd_batch_undecided(t), 0);
    ASSERT_EQ(cmd_batch_undecided(NULL), 0);
    cmd_batch_set_free(&set);
    TEST_END();
}
