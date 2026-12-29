#include "test_framework.h"
#include "cmd_callout.h"
#include "cmd_batch.h"
#include "cmd_run_log.h"
#include "chat_msg.h"
#include <string.h>

int test_cmd_callout_words(void) {
    TEST_BEGIN();
    char b[CMD_CALLOUT_MAX];
    const unsigned s = CMD_MASK_SECRETS, a = CMD_MASK_SECRETS | CMD_MASK_ASKS;
    ASSERT_EQ((int)cmd_callout_text(s, "reads credentials", b, sizeof b), (int)strlen(b));
    ASSERT_STR_EQ(b, "Exposes secrets: reads credentials");
    cmd_callout_text(a, "opens a network share: srv", b, sizeof b);
    ASSERT_STR_EQ(b, "Exposes secrets: your Windows sign-in; opens a network share: srv");
    /* a line that does both exposes both */
    cmd_callout_text(a, "reads credentials; opens a network share", b, sizeof b);
    ASSERT_STR_EQ(b, "Exposes secrets: reads credentials; opens a network share");
    /* nothing was found: the check could not finish */
    cmd_callout_text(a, "too complex to check for secret reads", b, sizeof b);
    ASSERT_STR_EQ(b, "May expose secrets: too complex to check for secret reads");
    cmd_callout_text(s, "too many arguments to check", b, sizeof b);
    ASSERT_STR_EQ(b, "May expose secrets: too many arguments to check");
    /* no mark, no words; a mark always has words */
    ASSERT_EQ((int)cmd_callout_text(1u, "creates or changes files", b, sizeof b), 0);
    ASSERT_STR_EQ(b, "");
    cmd_callout_text(s, NULL, b, sizeof b);
    ASSERT_STR_EQ(b, "Exposes secrets");
    ASSERT_EQ((int)cmd_callout_text(s, "x", NULL, 0), 0);
    /* the longest lead takes a whole phrase */
    char longest[CMD_REASON_MAX];
    memset(longest, 'x', sizeof longest - 1);
    longest[sizeof longest - 1] = '\0';
    memcpy(longest, "opens a network share", 21);
    cmd_callout_text(a, longest, b, sizeof b);
    ASSERT_EQ((int)strlen(b), (int)(strlen("Exposes secrets: your Windows sign-in; ") + strlen(longest)));
    TEST_END();
}

int test_cmd_callout_lead_and_detail(void) {
    TEST_BEGIN();
    ASSERT_EQ((int)cmd_callout_lead_len("Exposes secrets: reads credentials"), 16);
    ASSERT_EQ((int)cmd_callout_lead_len("Exposes secrets"), 15);
    ASSERT_EQ((int)cmd_callout_lead_len(NULL), 0);
    char d[CMD_CALLOUT_DETAIL_MAX];
    cmd_callout_detail("Exposes secrets: reads credentials", d, sizeof d);
    ASSERT_STR_EQ(d, "Exposes secrets: reads credentials.\n"
                     "When it runs, what it prints is sent to your AI provider.");
    ASSERT_EQ((int)cmd_callout_detail("", d, sizeof d), 0);
    ASSERT_STR_EQ(d, "");
    TEST_END();
}

/* The row says it whether the command waits, is held, or was run by
 * Auto-approve, and says it again when the card is rebuilt or replayed. */
int test_cmd_callout_on_every_row_state(void) {
    TEST_BEGIN();
    static const struct { CmdSafetyLevel allowed; int unattended; int st; } k[] = {
        { CMD_READ,    0, APPROVE_BLOCKED },
        { CMD_SENSITIVE, 0, APPROVE_PENDING },
        { CMD_SENSITIVE, 1, APPROVE_APPROVED },
    };
    for (int i = 0; i < 3; i++) {
        CmdBatchSet bs;
        cmd_batch_set_init(&bs);
        CmdBatch *b = cmd_batch_add(&bs, NULL, NULL);
        ASSERT_NOT_NULL(b);
        b->q.policy = cmd_policy_default();
        b->q.policy.allowed = k[i].allowed;
        b->q.policy.unattended = k[i].unattended ? (int)k[i].allowed : POLICY_NONE;
        int e = chat_approval_add_session(&b->q, "cat ~/.ssh/id_rsa", CMD_PLATFORM_LINUX, 0);
        ASSERT_EQ((int)b->q.entries[e].status, k[i].st);
        ChatMsgList l;
        chat_msg_list_init(&l);
        chat_msg_append_batch_items(&l, b);
        ASSERT_STR_EQ(l.head->u.cmd.callout, "Exposes secrets: reads credentials");
        CmdRunRow row;
        cmd_run_row_from_entry(&b->q.entries[e], 0, &row);
        ASSERT_STR_EQ(row.callout, "Exposes secrets: reads credentials");
        chat_msg_list_clear(&l);
        cmd_batch_set_free(&bs);
    }
    TEST_END();
}
