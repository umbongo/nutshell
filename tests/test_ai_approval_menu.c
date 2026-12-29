/* tests/test_ai_approval_menu.c -- the View > AI Approval item list. */
#include "test_framework.h"
#include "ai_approval_menu.h"
#include "cmd_policy.h"
#include <string.h>

int test_ai_approval_menu_gate_off(void) {
    TEST_BEGIN();
    AiApprovalMenuItem it[AI_APPROVAL_MENU_ITEMS];
    ASSERT_EQ(ai_approval_menu_build(0, 1, cmd_policy_default(), it), 0);
    TEST_END();
}

int test_ai_approval_menu_panel_closed(void) {
    TEST_BEGIN();
    AiApprovalMenuItem it[AI_APPROVAL_MENU_ITEMS];
    ASSERT_EQ(ai_approval_menu_build(1, 0, cmd_policy_default(), it), AI_APPROVAL_MENU_ITEMS);
    for (int i = 0; i < AI_APPROVAL_MENU_ITEMS; i++) ASSERT_EQ(it[i].enabled, 0);
    TEST_END();
}

int test_ai_approval_menu_state(void) {
    TEST_BEGIN();
    AiApprovalMenuItem it[AI_APPROVAL_MENU_ITEMS];
    CmdPolicy p = cmd_policy_default();
    cmd_policy_set_allowed(&p, (int)CMD_WRITE);
    cmd_policy_set_auto(&p, 1);
    ASSERT_EQ(ai_approval_menu_build(1, 1, p, it), AI_APPROVAL_MENU_ITEMS);
    ASSERT_STR_EQ(it[0].label, "Read");
    ASSERT_STR_EQ(it[1].label, "Sensitive");
    ASSERT_STR_EQ(it[2].label, "Write");
    ASSERT_STR_EQ(it[3].label, "Critical");
    ASSERT_STR_EQ(it[4].label, "Auto-approve");
    for (int i = 0; i < 4; i++) {
        ASSERT_EQ(it[i].stop, i);
        ASSERT_EQ(it[i].checked, i == 2);
        ASSERT_EQ(it[i].enabled, 1);
    }
    ASSERT_EQ(it[4].stop, -1);
    ASSERT_EQ(it[4].checked, 1);
    TEST_END();
}
