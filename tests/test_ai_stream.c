/* tests/test_ai_stream.c -- ownership and lifetime of AI conversations,
 * streams and worker jobs (src/core/ai_stream.h, src/core/worker_life.h,
 * ai_conv_take()/ai_conv_copy() in src/core/ai_prompt.h).
 *
 * The worker thread never runs here: each test drives the two sides of the
 * handshake (UI and worker) by hand, in the order a real race could deliver
 * them, so every interleaving is deterministic. */
#include "test_framework.h"
#include "ai_prompt.h"
#include "ai_agentic.h"
#include "ai_conv_guard.h"
#include "ai_stream.h"
#include "worker_life.h"
#include "tool_decision.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* A system prompt larger than AI_MSG_MAX lives in content_overflow -- the
 * shape of the default system prompt that the old shallow ai_conv_move()
 * freed twice. */
static char *big_text(size_t n, char fill)
{
    char *s = malloc(n + 1);
    if (!s) return NULL;
    memset(s, fill, n);
    s[n] = '\0';
    return s;
}

static void build_overflow_conv(AiConversation *c)
{
    ai_conv_init(c, "model-x");
    char *sys = big_text(AI_MSG_MAX + 100, 'S');
    ai_conv_add(c, AI_ROLE_SYSTEM, sys);
    free(sys);
    ai_conv_add(c, AI_ROLE_USER, "hello");
    c->messages[1].attachment = calloc(1, sizeof(AiAttachment));
    c->messages[1].attachment->base64_url = strdup("data:image/png;base64,AAAA");
    ai_conv_add(c, AI_ROLE_ASSISTANT, "hi");
    c->messages[2].tool_calls = calloc(1, sizeof(AiToolCall));
    c->messages[2].n_tool_calls = 1;
    strcpy(c->messages[2].tool_calls[0].name, "web_search");
}

/* ---- ai_conv_take ------------------------------------------------------ */

int test_ai_conv_take_moves_overflow_and_clears_source(void)
{
    TEST_BEGIN();
    AiConversation *src = calloc(1, sizeof(*src));
    AiConversation *dst = calloc(1, sizeof(*dst));
    build_overflow_conv(src);
    ai_conv_init(dst, "other");
    char *ovf = src->messages[0].content_overflow;
    AiAttachment *att = src->messages[1].attachment;
    AiToolCall *tc = src->messages[2].tool_calls;
    ASSERT_NOT_NULL(ovf);

    ai_conv_take(dst, src);

    ASSERT_EQ(dst->msg_count, 3);
    ASSERT_TRUE(dst->messages[0].content_overflow == ovf);
    ASSERT_TRUE(dst->messages[1].attachment == att);
    ASSERT_TRUE(dst->messages[2].tool_calls == tc);
    ASSERT_STR_EQ(dst->model, "other");   /* the destination keeps its model */
    /* The source owns nothing any more, but keeps its model. */
    ASSERT_EQ(src->msg_count, 0);
    ASSERT_NULL(src->messages);
    ASSERT_EQ(src->msg_cap, 0);
    ASSERT_STR_EQ(src->model, "model-x");

    ai_conv_reset(src);   /* would double-free under the old shallow move */
    ai_conv_reset(dst);
    free(src);
    free(dst);
    TEST_END();
}

int test_ai_conv_take_frees_previous_destination(void)
{
    TEST_BEGIN();
    AiConversation *src = calloc(1, sizeof(*src));
    AiConversation *dst = calloc(1, sizeof(*dst));
    ai_conv_init(src, "m");
    ai_conv_add(src, AI_ROLE_USER, "new");
    build_overflow_conv(dst);          /* dst holds heap buffers already */

    ai_conv_take(dst, src);            /* must free them, not leak or keep */

    ASSERT_EQ(dst->msg_count, 1);
    ASSERT_NULL(dst->messages[0].content_overflow);
    ASSERT_STR_EQ(ai_msg_content(&dst->messages[0]), "new");
    /* Slots past msg_count carry no stale owners. */
    ASSERT_NULL(dst->messages[1].attachment);
    ASSERT_NULL(dst->messages[2].tool_calls);
    ai_conv_reset(dst);
    ai_conv_reset(src);
    free(src);
    free(dst);
    TEST_END();
}

/* A take moves the messages but not the model: the model is the panel's
 * setting, so a model chosen while the conversation sat in a session must
 * survive the take back. A destination with no model takes the source's. */
int test_ai_conv_take_keeps_destination_model(void)
{
    TEST_BEGIN();
    AiConversation *src = calloc(1, sizeof(*src));
    AiConversation *dst = calloc(1, sizeof(*dst));
    ai_conv_init(src, "a");
    ai_conv_add(src, AI_ROLE_USER, "hello");
    ai_conv_init(dst, "b");

    ai_conv_take(dst, src);
    ASSERT_STR_EQ(dst->model, "b");
    ASSERT_EQ(dst->msg_count, 1);
    ASSERT_STR_EQ(ai_msg_content(&dst->messages[0]), "hello");
    ASSERT_STR_EQ(src->model, "a");       /* the source keeps its own */
    ASSERT_EQ(src->msg_count, 0);

    /* A destination with an empty model takes the source's. */
    ai_conv_add(src, AI_ROLE_USER, "again");
    ai_conv_reset(dst);
    ai_conv_init(dst, "");
    ai_conv_take(dst, src);
    ASSERT_STR_EQ(dst->model, "a");
    ASSERT_EQ(dst->msg_count, 1);

    ai_conv_reset(src);
    ai_conv_reset(dst);
    free(src);
    free(dst);
    TEST_END();
}

/* The tab switch (ai_chat.c do_session_switch): the displayed conversation
 * goes into the old session, the new session's comes back into the panel.
 * A model chosen in Settings meanwhile lives in the panel's conversation and
 * must not be reverted by the session's stale one. Likewise the background
 * branch of WM_AI_RESPONSE takes the stream's copy into the session. */
int test_ai_conv_take_background_path_model(void)
{
    TEST_BEGIN();
    AiConversation *panel = calloc(1, sizeof(*panel));
    AiConversation *sess = calloc(1, sizeof(*sess));
    ai_conv_init(sess, "old");
    ai_conv_add(sess, AI_ROLE_USER, "from the session");
    ai_conv_init(panel, "new");           /* chosen in Settings meanwhile */

    ai_conv_take(panel, sess);            /* the switch's take into d->conv */
    ASSERT_STR_EQ(panel->model, "new");
    ASSERT_EQ(panel->msg_count, 1);
    ASSERT_STR_EQ(ai_msg_content(&panel->messages[0]), "from the session");

    /* Save the panel into the old session, then bring another session in:
     * the panel's model still stands. */
    AiConversation *other = calloc(1, sizeof(*other));
    ai_conv_init(other, "older");
    ai_conv_add(other, AI_ROLE_USER, "other tab");
    ai_conv_take(sess, panel);
    ai_conv_take(panel, other);
    ASSERT_STR_EQ(panel->model, "new");
    ASSERT_STR_EQ(ai_msg_content(&panel->messages[0]), "other tab");
    ai_conv_reset(other);
    free(other);
    ai_conv_reset(sess);
    ai_conv_reset(panel);
    free(sess);
    free(panel);
    TEST_END();
}

int test_ai_conv_take_self_and_null_are_noops(void)
{
    TEST_BEGIN();
    AiConversation *c = calloc(1, sizeof(*c));
    build_overflow_conv(c);
    char *ovf = c->messages[0].content_overflow;
    ai_conv_take(c, c);
    ASSERT_EQ(c->msg_count, 3);
    ASSERT_TRUE(c->messages[0].content_overflow == ovf);
    ai_conv_take(NULL, c);
    ai_conv_take(c, NULL);
    ASSERT_EQ(c->msg_count, 3);
    ai_conv_reset(c);
    free(c);
    TEST_END();
}

/* The reported sequence: default settings put the system prompt in an
 * overflow buffer; switching tabs away and back, then sending, freed it
 * twice. Model the panel's working copy, two sessions and the send-time
 * copy handed to the stream, repeating the switch several times. */
int test_ai_conv_take_repeated_switch_then_send(void)
{
    TEST_BEGIN();
    AiConversation *panel = calloc(1, sizeof(*panel));
    AiConversation *sess_a = calloc(1, sizeof(*sess_a));
    AiConversation *sess_b = calloc(1, sizeof(*sess_b));
    AiConversation *stream = calloc(1, sizeof(*stream));
    build_overflow_conv(panel);        /* session A is displayed */
    ai_conv_init(sess_a, "model-x");
    ai_conv_init(sess_b, "model-x");
    ai_conv_add(sess_b, AI_ROLE_USER, "b says hi");

    for (int round = 0; round < 5; round++) {
        /* A -> B */
        ai_conv_take(sess_a, panel);
        ai_conv_take(panel, sess_b);
        /* B -> A */
        ai_conv_take(sess_b, panel);
        ai_conv_take(panel, sess_a);
        /* No buffer is owned twice. */
        ASSERT_NOT_NULL(panel->messages[0].content_overflow);
        ASSERT_EQ(sess_a->msg_count, 0);
        ASSERT_NULL(sess_a->messages);
        ASSERT_EQ(sess_b->msg_count, 1);
    }

    /* Send: the stream gets its own deep copy. */
    ASSERT_EQ(ai_conv_copy(stream, panel), 0);
    ASSERT_TRUE(stream->messages[0].content_overflow !=
                panel->messages[0].content_overflow);
    ASSERT_TRUE(stream->messages[1].attachment != panel->messages[1].attachment);
    ASSERT_TRUE(stream->messages[2].tool_calls != panel->messages[2].tool_calls);
    ASSERT_STR_EQ(ai_msg_content(&stream->messages[0]),
                  ai_msg_content(&panel->messages[0]));
    ASSERT_STR_EQ(stream->messages[1].attachment->base64_url,
                  panel->messages[1].attachment->base64_url);
    ASSERT_STR_EQ(stream->messages[2].tool_calls[0].name, "web_search");

    /* Everything frees independently. */
    ai_conv_reset(stream);
    ai_conv_reset(panel);
    ai_conv_reset(sess_a);
    ai_conv_reset(sess_b);
    free(panel); free(sess_a); free(sess_b); free(stream);
    TEST_END();
}

int test_ai_conv_copy_replaces_destination(void)
{
    TEST_BEGIN();
    AiConversation *src = calloc(1, sizeof(*src));
    AiConversation *dst = calloc(1, sizeof(*dst));
    ai_conv_init(src, "m1");
    ai_conv_add(src, AI_ROLE_USER, "only");
    build_overflow_conv(dst);
    ASSERT_EQ(ai_conv_copy(dst, src), 0);
    ASSERT_EQ(dst->msg_count, 1);
    ASSERT_STR_EQ(dst->model, "m1");
    ASSERT_NULL(dst->messages[0].content_overflow);
    ASSERT_NULL(dst->messages[1].attachment);
    ASSERT_EQ(ai_conv_copy(dst, NULL), -1);
    ASSERT_EQ(ai_conv_copy(dst, dst), 0);   /* self-copy is a no-op */
    ASSERT_EQ(dst->msg_count, 1);
    ai_conv_reset(src);
    ai_conv_reset(dst);
    free(src); free(dst);
    TEST_END();
}

/* ---- the shown chat keeps a reply's settings turns ---------------------- */

/* One tool round: the model's words, a call to `name`, its result. */
static void add_round(AiConversation *c, const char *words, const char *name,
                      const char *id, const char *out)
{
    AiToolCall call;
    memset(&call, 0, sizeof(call));
    snprintf(call.id, sizeof(call.id), "%s", id);
    snprintf(call.name, sizeof(call.name), "%s", name);
    snprintf(call.input_json, sizeof(call.input_json), "{}");
    (void)agentic_add_assistant_tool_msg_ex(c, words, "why", "p", "m", &call, 1, NULL);
    AiToolResult res;
    memset(&res, 0, sizeof(res));
    snprintf(res.tool_use_id, sizeof(res.tool_use_id), "%s", id);
    res.content = (char *)(uintptr_t)out;
    res.content_len = strlen(out);
    (void)agentic_add_tool_results(c, &call, &res, 1);
}

/* The shown chat and the stream's copy of it, as they are at the send. */
static void start_reply(AiConversation *shown, AiConversation *reply)
{
    ai_conv_init(shown, "m");
    ai_conv_init(reply, "m");
    (void)ai_conv_add(shown, AI_ROLE_SYSTEM, "sys");
    (void)ai_conv_add(shown, AI_ROLE_USER, "make the font bigger");
    (void)ai_conv_copy(reply, shown);
}

int test_ai_conv_keep_tool_turns_settings_only(void)
{
    TEST_BEGIN();
    AiConversation shown, reply;
    start_reply(&shown, &reply);
    add_round(&reply, "Changing it.", "change_settings", "c1", "applied");
    ASSERT_EQ(ai_conv_add(&reply, AI_ROLE_ASSISTANT, "Done."), 0);

    int all = 0;
    ASSERT_EQ(ai_conv_keep_tool_turns(&shown, &reply, "change_settings", &all), 1);
    ASSERT_EQ(all, 1);
    ASSERT_EQ(shown.msg_count, 4);
    const AiMessage *t = &shown.messages[2];
    ASSERT_EQ(t->n_tool_calls, 1);
    ASSERT_STR_EQ(t->tool_calls[0].id, "c1");
    ASSERT_STR_EQ(ai_msg_content(t), "Changing it.");
    ASSERT_STR_EQ(t->reasoning, "why");
    ASSERT_EQ(shown.messages[3].role, AI_ROLE_TOOL);
    ASSERT_STR_EQ(shown.messages[3].parts[0].content, "applied");
    /* a copy: the stream's conversation is untouched */
    ASSERT_EQ(reply.msg_count, 5);
    ASSERT_TRUE(t->tool_calls != reply.messages[2].tool_calls);
    ASSERT_EQ(ai_conv_add(&shown, AI_ROLE_ASSISTANT, "Done."), 0);
    ASSERT_EQ(ai_conv_tool_pairs_well_formed(&shown), 1);
    ai_conv_reset(&shown);
    ai_conv_reset(&reply);
    TEST_END();
}

int test_ai_conv_keep_tool_turns_drops_web(void)
{
    TEST_BEGIN();
    AiConversation shown, reply;
    start_reply(&shown, &reply);
    add_round(&reply, "Reading.", "web_fetch", "w1", "a long page");
    add_round(&reply, "Changing it.", "change_settings", "c1", "applied");
    ASSERT_EQ(ai_conv_add(&reply, AI_ROLE_ASSISTANT, "Done."), 0);

    int all = 1;
    ASSERT_EQ(ai_conv_keep_tool_turns(&shown, &reply, "change_settings", &all), 1);
    ASSERT_EQ(all, 0);
    ASSERT_EQ(shown.msg_count, 4);
    ASSERT_STR_EQ(shown.messages[2].tool_calls[0].name, "change_settings");
    ASSERT_STR_EQ(ai_msg_content(&shown.messages[2]), "");   /* the caller stores it all */
    ASSERT_EQ((int)shown.messages[2].content_len, 0);
    ASSERT_STR_EQ(shown.messages[3].parts[0].content, "applied");
    ASSERT_EQ(ai_conv_tool_pairs_well_formed(&shown), 1);
    ai_conv_reset(&shown);
    ai_conv_reset(&reply);
    TEST_END();
}

int test_ai_conv_keep_tool_turns_nothing_to_keep(void)
{
    TEST_BEGIN();
    AiConversation shown, reply;
    start_reply(&shown, &reply);
    int all = 1;
    ASSERT_EQ(ai_conv_keep_tool_turns(&shown, &reply, "change_settings", &all), 0);
    ASSERT_EQ(all, 0);
    add_round(&reply, "", "web_fetch", "w1", "page");
    ASSERT_EQ(ai_conv_add(&reply, AI_ROLE_ASSISTANT, "Done."), 0);
    ASSERT_EQ(ai_conv_keep_tool_turns(&shown, &reply, "change_settings", &all), 0);
    ASSERT_EQ(shown.msg_count, 2);
    ASSERT_EQ(ai_conv_keep_tool_turns(NULL, &reply, "change_settings", NULL), 0);
    ASSERT_EQ(ai_conv_keep_tool_turns(&shown, NULL, "change_settings", NULL), 0);
    ASSERT_EQ(ai_conv_keep_tool_turns(&shown, &shown, "change_settings", NULL), 0);
    ai_conv_reset(&shown);
    ai_conv_reset(&reply);
    TEST_END();
}

/* A call nobody answered is not kept, and an earlier round of the shown chat is
 * not kept twice. */
int test_ai_conv_keep_tool_turns_open_turn(void)
{
    TEST_BEGIN();
    AiConversation shown, reply;
    ai_conv_init(&shown, "m");
    ai_conv_init(&reply, "m");
    ASSERT_EQ(ai_conv_add(&shown, AI_ROLE_USER, "q"), 0);
    add_round(&shown, "", "change_settings", "c0", "applied");
    ASSERT_EQ(ai_conv_add(&shown, AI_ROLE_ASSISTANT, "ok"), 0);
    ASSERT_EQ(ai_conv_copy(&reply, &shown), 0);
    AiToolCall call;
    memset(&call, 0, sizeof(call));
    snprintf(call.id, sizeof(call.id), "c1");
    snprintf(call.name, sizeof(call.name), "change_settings");
    ASSERT_EQ(agentic_add_assistant_tool_msg_ex(&reply, "", NULL, NULL, NULL, &call, 1, NULL), 0);
    ASSERT_EQ(ai_conv_keep_tool_turns(&shown, &reply, "change_settings", NULL), 0);
    ASSERT_EQ(shown.msg_count, 4);
    ai_conv_reset(&shown);
    ai_conv_reset(&reply);
    TEST_END();
}

static void *no_alloc(size_t n)
{
    (void)n;
    return NULL;
}

int test_ai_conv_keep_tool_turns_oom(void)
{
    TEST_BEGIN();
    AiConversation shown, reply;
    start_reply(&shown, &reply);
    add_round(&reply, "", "change_settings", "c1", "applied");
    ASSERT_EQ(ai_conv_add(&reply, AI_ROLE_ASSISTANT, "Done."), 0);
    ai_prompt_set_alloc_for_test(no_alloc);
    int all = 1;
    int kept = ai_conv_keep_tool_turns(&shown, &reply, "change_settings", &all);
    ai_prompt_set_alloc_for_test(NULL);
    ASSERT_EQ(kept, 0);
    ASSERT_EQ(all, 0);
    ASSERT_EQ(shown.msg_count, 2);          /* never a call without its result */
    ai_conv_reset(&shown);
    ai_conv_reset(&reply);
    TEST_END();
}

/* ---- worker_life ------------------------------------------------------- */

int test_worker_life_last_release_frees(void)
{
    TEST_BEGIN();
    WorkerLife l;
    worker_life_init(&l);
    ASSERT_EQ(worker_life_refs(&l), 2);
    ASSERT_FALSE(worker_life_cancelled(&l));
    ASSERT_EQ(worker_life_release(&l), 0);   /* worker finishes first */
    ASSERT_EQ(worker_life_release(&l), 1);   /* UI lets go last: it frees */
    TEST_END();
}

int test_worker_life_cancel_is_sticky(void)
{
    TEST_BEGIN();
    WorkerLife l;
    worker_life_init(&l);
    worker_life_cancel(&l);
    worker_life_cancel(&l);
    ASSERT_TRUE(worker_life_cancelled(&l));
    ASSERT_EQ(worker_life_release(&l), 0);   /* UI orphans it */
    ASSERT_TRUE(worker_life_cancelled(&l));
    ASSERT_EQ(worker_life_release(&l), 1);   /* the worker frees it */
    TEST_END();
}

int test_worker_life_ids_unique_nonzero(void)
{
    TEST_BEGIN();
    unsigned a = worker_life_next_id();
    unsigned b = worker_life_next_id();
    unsigned c = worker_life_next_id();
    ASSERT_TRUE(a != 0 && b != 0 && c != 0);
    ASSERT_TRUE(a != b && b != c && a != c);
    TEST_END();
}

/* ---- AiStream + AiStreamTable ------------------------------------------ */

int test_ai_stream_finish_before_close(void)
{
    TEST_BEGIN();
    int live0 = ai_stream_live_count();
    AiStreamTable t;
    ai_stream_table_init(&t);
    int owner_a = 0;
    AiStream *s = ai_stream_new();
    ASSERT_NOT_NULL(s);
    unsigned id = s->id;
    ASSERT_EQ(ai_stream_table_add(&t, s, &owner_a), 0);
    ASSERT_EQ(ai_stream_live_count(), live0 + 1);

    /* Worker posts its done message, then drops its reference. */
    ai_stream_release(s);
    ASSERT_EQ(ai_stream_live_count(), live0 + 1);   /* UI still holds it */

    /* UI handles the done message: the id still resolves to its owner. */
    void *owner = NULL;
    ASSERT_TRUE(ai_stream_table_find(&t, id, &owner) == s);
    ASSERT_TRUE(owner == &owner_a);
    ASSERT_EQ(ai_stream_table_finish(&t, id), 1);
    ASSERT_EQ(ai_stream_live_count(), live0);
    ASSERT_NULL(ai_stream_table_find(&t, id, NULL));

    /* Then the tab closes: nothing left to abort. */
    ASSERT_EQ(ai_stream_table_abort_owner(&t, &owner_a), 0);
    TEST_END();
}

int test_ai_stream_close_before_finish(void)
{
    TEST_BEGIN();
    int live0 = ai_stream_live_count();
    AiStreamTable t;
    ai_stream_table_init(&t);
    int owner_a = 0;
    AiStream *s = ai_stream_new();
    ASSERT_NOT_NULL(s);
    unsigned id = s->id;
    ai_stream_table_add(&t, s, &owner_a);

    /* Tab closes mid-reply: the stream is aborted and orphaned. */
    ASSERT_EQ(ai_stream_table_abort_owner(&t, &owner_a), 1);
    ASSERT_TRUE(ai_stream_aborted(s));      /* worker still holds it */
    ASSERT_EQ(ai_stream_live_count(), live0 + 1);
    ASSERT_NULL(ai_stream_table_find(&t, id, NULL));

    /* Its late done message finds nothing, so it touches no session. */
    ASSERT_EQ(ai_stream_table_finish(&t, id), 0);

    /* Worker notices the abort and drops the last reference itself. */
    ai_stream_release(s);
    ASSERT_EQ(ai_stream_live_count(), live0);
    TEST_END();
}

int test_ai_stream_double_close(void)
{
    TEST_BEGIN();
    int live0 = ai_stream_live_count();
    AiStreamTable t;
    ai_stream_table_init(&t);
    int owner_a = 0;
    AiStream *s = ai_stream_new();
    ai_stream_table_add(&t, s, &owner_a);
    ASSERT_EQ(ai_stream_table_abort_owner(&t, &owner_a), 1);
    ASSERT_EQ(ai_stream_table_abort_owner(&t, &owner_a), 0);
    ASSERT_EQ(ai_stream_table_abort_all(&t), 0);
    ASSERT_EQ(ai_stream_live_count(), live0 + 1);   /* not over-released */
    ai_stream_release(s);
    ASSERT_EQ(ai_stream_live_count(), live0);
    TEST_END();
}

int test_ai_stream_abort_then_late_chunk(void)
{
    TEST_BEGIN();
    AiStreamTable t;
    ai_stream_table_init(&t);
    int owner_a = 0;
    AiStream *s = ai_stream_new();
    unsigned id = s->id;
    ai_stream_table_add(&t, s, &owner_a);
    /* Stop pressed: the UI orphans the stream... */
    ai_stream_table_abort_owner(&t, &owner_a);
    /* ...and a chunk the worker had already posted arrives afterwards. */
    void *owner = &owner_a;
    ASSERT_NULL(ai_stream_table_find(&t, id, &owner));
    ASSERT_NULL(owner);
    ai_stream_release(s);
    TEST_END();
}

int test_ai_stream_stale_generation(void)
{
    TEST_BEGIN();
    int live0 = ai_stream_live_count();
    AiStreamTable t;
    ai_stream_table_init(&t);
    int owner_a = 0;
    AiStream *s1 = ai_stream_new();
    AiStream *s2 = ai_stream_new();
    unsigned id1 = s1->id, id2 = s2->id;
    ASSERT_TRUE(id1 != id2);
    ai_stream_table_add(&t, s1, &owner_a);
    /* Retry / resend in the same session: the new stream replaces the old
     * one, which is aborted and orphaned. */
    ai_stream_table_add(&t, s2, &owner_a);
    ASSERT_TRUE(ai_stream_aborted(s1));
    ASSERT_FALSE(ai_stream_aborted(s2));
    ASSERT_NULL(ai_stream_table_find(&t, id1, NULL));
    ASSERT_TRUE(ai_stream_table_find(&t, id2, NULL) == s2);
    ASSERT_TRUE(ai_stream_table_find_owner(&t, &owner_a) == s2);
    ASSERT_EQ(ai_stream_table_finish(&t, id1), 0);  /* stale done: ignored */
    ai_stream_release(s1);                           /* old worker exits */
    ai_stream_release(s2);
    ASSERT_EQ(ai_stream_table_finish(&t, id2), 1);
    ASSERT_EQ(ai_stream_live_count(), live0);
    TEST_END();
}

int test_ai_stream_abort_is_per_owner(void)
{
    TEST_BEGIN();
    AiStreamTable t;
    ai_stream_table_init(&t);
    int owner_a = 0, owner_b = 0;
    AiStream *a = ai_stream_new();
    AiStream *b = ai_stream_new();
    ai_stream_table_add(&t, a, &owner_a);
    ai_stream_table_add(&t, b, &owner_b);
    /* Stopping tab A's reply leaves tab B's running. */
    ASSERT_EQ(ai_stream_table_abort_owner(&t, &owner_a), 1);
    ASSERT_TRUE(ai_stream_aborted(a));
    ASSERT_FALSE(ai_stream_aborted(b));
    void *owner = NULL;
    ASSERT_TRUE(ai_stream_table_find(&t, b->id, &owner) == b);
    ASSERT_TRUE(owner == &owner_b);
    ai_stream_release(a);
    ai_stream_release(b);
    ai_stream_table_finish(&t, b->id);
    TEST_END();
}

int test_ai_stream_abort_all_on_panel_close(void)
{
    TEST_BEGIN();
    int live0 = ai_stream_live_count();
    AiStreamTable t;
    ai_stream_table_init(&t);
    int owners[3] = {0, 0, 0};
    AiStream *s[3];
    for (int i = 0; i < 3; i++) {
        s[i] = ai_stream_new();
        ai_stream_table_add(&t, s[i], &owners[i]);
    }
    ASSERT_TRUE(ai_stream_table_owner_at(&t, 0) != NULL);
    ASSERT_NULL(ai_stream_table_owner_at(&t, 3));
    ASSERT_EQ(ai_stream_table_abort_all(&t), 3);
    ASSERT_EQ(t.count, 0);
    for (int i = 0; i < 3; i++) ASSERT_TRUE(ai_stream_aborted(s[i]));
    ASSERT_EQ(ai_stream_live_count(), live0 + 3);   /* workers still out */
    for (int i = 0; i < 3; i++) ai_stream_release(s[i]);
    ASSERT_EQ(ai_stream_live_count(), live0);
    TEST_END();
}

/* Hardening: the AI panel's WM_DESTROY drains its table with
 *   while (t.count > 0) {
 *       owner = ai_stream_table_owner_at(&t, 0);
 *       if (owner) ai_chat_abort_session_stream(d, owner);   // ai_chat.c only
 *       else       ai_stream_table_abort_owner(&t, NULL);
 *   }
 * -- exercised here at the table-primitive level, since ai_chat_abort_session_stream()
 * itself lives in src/ui/ai_chat_send.c (Win32-only, not built for native tests).
 * A NULL owner is defensive (nothing today calls ai_stream_table_add()
 * with one), but the primitive it falls back to -- ai_stream_table_abort_owner()
 * matching and removing entries whose owner is exactly NULL -- must work,
 * or that loop spins forever the moment one exists: entries with a real
 * owner are left in place by a NULL-targeted abort (owner comparison is by
 * identity), so the drain always terminates only if this removes the NULL
 * entry every time it's tried. */
int test_ai_stream_table_null_owner_entry_drains(void)
{
    TEST_BEGIN();
    int live0 = ai_stream_live_count();
    AiStreamTable t;
    ai_stream_table_init(&t);
    int owner_a = 0;
    AiStream *with_owner = ai_stream_new();
    AiStream *no_owner   = ai_stream_new();
    ai_stream_table_add(&t, with_owner, &owner_a);
    ai_stream_table_add(&t, no_owner, NULL);
    ASSERT_EQ(t.count, 2);

    /* The exact drain the panel's WM_DESTROY performs -- must terminate. */
    int iterations = 0;
    while (t.count > 0 && iterations < 10) {
        void *owner = ai_stream_table_owner_at(&t, 0);
        if (owner)
            ai_stream_table_abort_owner(&t, owner);
        else
            ai_stream_table_abort_owner(&t, NULL);
        iterations++;
    }

    ASSERT_EQ(t.count, 0);
    ASSERT_TRUE(iterations <= 2);   /* one entry removed per iteration */
    ASSERT_TRUE(ai_stream_aborted(with_owner));
    ASSERT_TRUE(ai_stream_aborted(no_owner));
    ASSERT_EQ(ai_stream_live_count(), live0 + 2);   /* workers still out */
    ai_stream_release(with_owner);
    ai_stream_release(no_owner);
    ASSERT_EQ(ai_stream_live_count(), live0);
    TEST_END();
}

int test_ai_stream_table_full_and_bad_args(void)
{
    TEST_BEGIN();
    AiStreamTable t;
    ai_stream_table_init(&t);
    static int owners[AI_STREAM_TABLE_MAX + 1];
    AiStream *all[AI_STREAM_TABLE_MAX];
    for (int i = 0; i < AI_STREAM_TABLE_MAX; i++) {
        all[i] = ai_stream_new();
        ASSERT_EQ(ai_stream_table_add(&t, all[i], &owners[i]), 0);
    }
    AiStream *extra = ai_stream_new();
    ASSERT_EQ(ai_stream_table_add(&t, extra, &owners[AI_STREAM_TABLE_MAX]), -1);
    ASSERT_FALSE(ai_stream_aborted(extra));   /* refused, not touched */
    ai_stream_discard(extra);
    ASSERT_EQ(ai_stream_table_add(&t, NULL, &owners[0]), -1);
    ASSERT_EQ(ai_stream_table_add(NULL, NULL, NULL), -1);
    ASSERT_NULL(ai_stream_table_find(&t, 0, NULL));
    ASSERT_EQ(ai_stream_table_abort_all(&t), AI_STREAM_TABLE_MAX);
    for (int i = 0; i < AI_STREAM_TABLE_MAX; i++) ai_stream_release(all[i]);
    TEST_END();
}

static int dummy_exec(const char *in, void *data, volatile int *cancel,
                      char **out, size_t *out_len, int *trunc)
{
    (void)in; (void)data; (void)cancel; (void)out; (void)out_len; (void)trunc;
    return 0;
}

int test_ai_stream_copy_tools_rebinds_context(void)
{
    TEST_BEGIN();
    AiToolRegistry reg;
    ai_tools_init(&reg);
    WebSearchContext search;
    WebFetchContext fetch;
    memset(&search, 0, sizeof(search));
    memset(&fetch, 0, sizeof(fetch));
    strcpy(search.search_provider, "duckduckgo-api");
    fetch.timeout_ms = 1234;
    AiToolDef def;
    memset(&def, 0, sizeof(def));
    strcpy(def.name, "web_search");
    def.execute = dummy_exec;
    def.tool_data = &search;
    ai_tools_register(&reg, &def);
    strcpy(def.name, "web_fetch");
    def.tool_data = &fetch;
    ai_tools_register(&reg, &def);

    AiStream *s = ai_stream_new();
    ai_stream_copy_tools(s, &reg, 7u, &search, &fetch, NULL, NULL);
    ASSERT_EQ(s->tools.count, 2);
    ASSERT_EQ(s->tools_gen, 7u);
    ASSERT_TRUE(s->tools.tools[0].tool_data == &s->search);
    ASSERT_TRUE(s->tools.tools[1].tool_data == &s->fetch);
    ASSERT_STR_EQ(s->search.search_provider, "duckduckgo-api");
    ASSERT_EQ(s->fetch.timeout_ms, 1234);

    /* A settings change after launch does not reach the running stream. */
    strcpy(search.search_provider, "custom");
    reg.count = 0;
    ASSERT_STR_EQ(s->search.search_provider, "duckduckgo-api");
    ASSERT_EQ(s->tools.count, 2);

    ai_stream_discard(s);
    TEST_END();
}

/* web_fetch is a stream's to run only while Permit Web Fetch is on: never
 * when the registry lacks it, and no longer once it is turned off mid-reply.
 * The other tools are untouched, and so is a stream started later. */
int test_ai_stream_web_fetch_needs_its_setting(void)
{
    TEST_BEGIN();
    AiToolRegistry off, on;
    AiToolDef def;
    memset(&def, 0, sizeof(def));
    def.execute = dummy_exec;
    ai_tools_init(&off);
    strcpy(def.name, "web_search");
    ai_tools_register(&off, &def);
    on = off;
    strcpy(def.name, "web_fetch");
    ai_tools_register(&on, &def);

    AiStream *never = ai_stream_new(), *a = ai_stream_new(), *b = ai_stream_new();
    ASSERT_TRUE(never && a && b);
    ai_stream_copy_tools(never, &off, 1u, NULL, NULL, NULL, NULL);
    ai_stream_copy_tools(a, &on, 2u, NULL, NULL, NULL, NULL);
    ai_stream_copy_tools(b, &on, 2u, NULL, NULL, NULL, NULL);
    ASSERT_EQ(ai_stream_has_tool(never, "web_fetch"), 0);
    ASSERT_EQ(ai_stream_has_tool(never, "web_search"), 1);
    ASSERT_EQ(ai_stream_has_tool(a, "web_fetch"), 1);
    ASSERT_EQ(ai_stream_has_tool(a, "no_such_tool"), 0);
    ASSERT_EQ(ai_stream_has_tool(NULL, "web_fetch"), 0);
    ASSERT_EQ(ai_stream_has_tool(a, NULL), 0);

    AiStreamTable t;
    ai_stream_table_init(&t);
    int o1, o2;
    ASSERT_EQ(ai_stream_table_add(&t, a, &o1), 0);
    ASSERT_EQ(ai_stream_table_add(&t, b, &o2), 0);
    ai_stream_table_revoke_fetch(&t);
    ai_stream_table_revoke_fetch(NULL);
    ASSERT_EQ(ai_stream_has_tool(a, "web_fetch"), 0);     /* every running reply */
    ASSERT_EQ(ai_stream_has_tool(b, "web_fetch"), 0);
    ASSERT_EQ(ai_stream_has_tool(a, "web_search"), 1);    /* nothing else */

    AiStream *later = ai_stream_new();
    ASSERT_NOT_NULL(later);
    ai_stream_copy_tools(later, &on, 3u, NULL, NULL, NULL, NULL);
    ASSERT_EQ(ai_stream_has_tool(later, "web_fetch"), 1);

    ai_stream_release(a);      /* the threads' references */
    ai_stream_release(b);
    ai_stream_table_abort_all(&t);
    ai_stream_discard(later);
    ai_stream_discard(never);
    TEST_END();
}

int test_ai_stream_copy_tools_settings(void)
{
    TEST_BEGIN();
    static AiSettingsSnapshot panel_snap;
    memset(&panel_snap, 0, sizeof panel_snap);
    panel_snap.valid = 1;
    snprintf(panel_snap.provider, sizeof panel_snap.provider, "openai");
    AiToolRegistry reg;
    ai_tools_init(&reg);
    ASSERT_EQ(ai_settings_tools_register(&reg, &panel_snap), 0);

    AiStream *s = ai_stream_new();
    ASSERT_NOT_NULL(s);
    if (s) {
        ASSERT_EQ(ai_stream_settings_done(s), 0);
        ai_stream_copy_tools(s, &reg, 2u, NULL, NULL, NULL, &panel_snap);
        const AiToolDef *g = ai_tools_find(&s->tools, AIS_TOOL_GET);
        ASSERT_NOT_NULL(g);
        ASSERT_TRUE(g && g->tool_data == &s->settings_snap);
        ASSERT_TRUE(s->settings_snap.valid);
        ASSERT_STR_EQ(s->settings_snap.provider, "openai");
        /* A later change in the panel's snapshot does not reach the stream. */
        snprintf(panel_snap.provider, sizeof panel_snap.provider, "custom");
        ASSERT_STR_EQ(s->settings_snap.provider, "openai");
        ASSERT_EQ(ai_stream_settings_done(s), 0);
        ai_stream_settings_done_set(s);
        ASSERT_EQ(ai_stream_settings_done(s), 1);
        ASSERT_EQ(ai_stream_settings_done(NULL), 0);
        ai_stream_discard(s);
    }

    /* NULL leaves the settings tools out of the rebinding: the pointer stays. */
    AiStream *s2 = ai_stream_new();
    ASSERT_NOT_NULL(s2);
    if (s2) {
        ai_stream_copy_tools(s2, &reg, 2u, NULL, NULL, NULL, NULL);
        const AiToolDef *g = ai_tools_find(&s2->tools, AIS_TOOL_GET);
        ASSERT_TRUE(g && g->tool_data == &panel_snap);
        ai_stream_discard(s2);
    }
    TEST_END();
}

int test_ai_stream_release_frees_conversation(void)
{
    TEST_BEGIN();
    int live0 = ai_stream_live_count();
    AiStream *s = ai_stream_new();
    build_overflow_conv(&s->conv);
    strcpy(s->api_key, "secret");
    ai_stream_orphan(s);          /* UI side */
    ASSERT_EQ(ai_stream_live_count(), live0 + 1);
    ai_stream_release(s);         /* worker side: frees conv buffers too */
    ASSERT_EQ(ai_stream_live_count(), live0);
    ai_stream_release(NULL);
    ai_stream_orphan(NULL);
    ai_stream_discard(NULL);
    TEST_END();
}

/* A thread whose final message never reached the panel (allocation or
 * PostMessage failure) must not leave its session busy for ever: the panel
 * finds it through ai_stream_table_lost_owner(). */
int test_ai_stream_lost_final_message_is_found(void)
{
    TEST_BEGIN();
    AiStreamTable t;
    ai_stream_table_init(&t);
    int owner_a = 0, owner_b = 0, owner_c = 0;
    AiStream *a = ai_stream_new();   /* still running */
    AiStream *b = ai_stream_new();   /* finished, final message posted */
    AiStream *c = ai_stream_new();   /* finished, final message lost */
    ai_stream_table_add(&t, a, &owner_a);
    ai_stream_table_add(&t, b, &owner_b);
    ai_stream_table_add(&t, c, &owner_c);
    ASSERT_NULL(ai_stream_table_lost_owner(&t));

    ai_stream_note_delivered(b);
    ai_stream_mark_finished(b);
    ai_stream_release(b);
    ASSERT_NULL(ai_stream_table_lost_owner(&t));   /* its message is coming */

    ai_stream_mark_finished(c);
    ai_stream_release(c);
    ASSERT_TRUE(ai_stream_table_lost_owner(&t) == &owner_c);
    ASSERT_EQ(ai_stream_table_abort_owner(&t, &owner_c), 1);
    ASSERT_NULL(ai_stream_table_lost_owner(&t));

    ai_stream_table_finish(&t, b->id);
    ai_stream_release(a);
    ai_stream_table_abort_all(&t);
    ai_stream_mark_finished(NULL);
    ai_stream_note_delivered(NULL);
    ASSERT_NULL(ai_stream_table_lost_owner(NULL));
    TEST_END();
}

int test_ai_stream_new_tool_rounds_default(void)
{
    TEST_BEGIN();
    /* A stream that was never given a cap uses the default of 3 rounds. */
    AiStream *s = ai_stream_new();
    ASSERT_NOT_NULL(s);
    if (s) {
        ASSERT_EQ(s->tool_auto_rounds, 3);
        ai_stream_discard(s);
    }
    TEST_END();
}

int test_ai_stream_new_tool_timeout_default(void)
{
    TEST_BEGIN();
    /* A stream that was never given a timeout waits the 60 s default, never 0. */
    AiStream *s = ai_stream_new();
    ASSERT_NOT_NULL(s);
    if (s) {
        ASSERT_EQ((int)s->tool_timeout_ms, 60000);
        ai_stream_discard(s);
    }
    TEST_END();
}

int test_ai_stream_new_slot_idle(void)
{
    TEST_BEGIN();
    AiStream *s = ai_stream_new();
    ASSERT_NOT_NULL(s);
    if (s) {
        ASSERT_EQ((int)tool_decision_poll(&s->decision, 0, 0, 0, 60000), (int)TOOL_DECISION_NONE);
        unsigned g = tool_decision_publish(&s->decision);
        ASSERT_TRUE(g != 0);
        ASSERT_EQ((int)tool_decision_poll(&s->decision, g, 0, 0, 60000), (int)TOOL_DECISION_PENDING);
        ai_stream_discard(s);
    }
    TEST_END();
}

int test_ai_stream_settings_done_clear(void)
{
    TEST_BEGIN();
    AiStream *s = ai_stream_new();
    ASSERT_NOT_NULL(s);
    if (s) {
        /* two change_settings calls in one stream: the second starts clear */
        ai_stream_settings_done_set(s);
        ASSERT_EQ(ai_stream_settings_done(s), 1);
        ai_stream_settings_done_clear(s);
        ASSERT_EQ(ai_stream_settings_done(s), 0);
        ai_stream_settings_done_set(s);
        ASSERT_EQ(ai_stream_settings_done(s), 1);
        ai_stream_settings_done_clear(NULL);
        ai_stream_discard(s);
    }
    TEST_END();
}
