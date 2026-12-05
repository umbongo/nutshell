/* tests/test_ai_approval_menu_win.c -- Win32 tests for View > AI Approval
 * (src/ui/ai_approval_menu_win.c). Built only by `make wintest`. */

#ifdef _WIN32

#include <windows.h>
#include <string.h>
#include "test_framework.h"
#include "ai_approval_menu_win.h"
#include "resource.h"
#include "cmd_policy.h"

static UINT state_of(HMENU m, UINT id, UINT *type)
{
    MENUITEMINFOA mi;
    ZeroMemory(&mi, sizeof(mi));
    mi.cbSize = sizeof(mi);
    mi.fMask = MIIM_STATE | MIIM_FTYPE;
    if (!GetMenuItemInfoA(m, id, FALSE, &mi)) return 0xFFFFFFFFu;
    if (type) *type = mi.fType;
    return mi.fState;
}

int test_ai_approval_menu_absent_win(void) {
    TEST_BEGIN();
    AiApprovalMenuItem it[AI_APPROVAL_MENU_ITEMS];
    int n = ai_approval_menu_build(0, 1, cmd_policy_default(), it);
    ASSERT_EQ(n, 0);
    ASSERT_NULL(ai_approval_menu_create(it, n));
    TEST_END();
}

int test_ai_approval_menu_greyed_win(void) {
    TEST_BEGIN();
    AiApprovalMenuItem it[AI_APPROVAL_MENU_ITEMS];
    int n = ai_approval_menu_build(1, 0, cmd_policy_default(), it);
    HMENU m = ai_approval_menu_create(it, n);
    ASSERT_NOT_NULL(m);
    ASSERT_EQ(GetMenuItemCount(m), AI_APPROVAL_MENU_ITEMS + 1); /* + separator */
    for (int i = 0; i < 4; i++)
        ASSERT_TRUE((state_of(m, (UINT)(IDM_VIEW_AI_LEVEL_BASE + i), NULL) & MFS_GRAYED) != 0);
    ASSERT_TRUE((state_of(m, IDM_VIEW_AI_AUTO, NULL) & MFS_GRAYED) != 0);
    DestroyMenu(m);
    TEST_END();
}

int test_ai_approval_menu_radio_win(void) {
    TEST_BEGIN();
    AiApprovalMenuItem it[AI_APPROVAL_MENU_ITEMS];
    CmdPolicy p = cmd_policy_default();
    cmd_policy_set_allowed(&p, (int)CMD_WRITE);
    cmd_policy_set_auto(&p, 1);
    int n = ai_approval_menu_build(1, 1, p, it);
    HMENU m = ai_approval_menu_create(it, n);
    ASSERT_NOT_NULL(m);
    for (int i = 0; i < 4; i++) {
        UINT type = 0;
        UINT st = state_of(m, (UINT)(IDM_VIEW_AI_LEVEL_BASE + i), &type);
        ASSERT_TRUE((type & MFT_RADIOCHECK) != 0);
        ASSERT_EQ((st & MFS_CHECKED) != 0, i == 2);
        ASSERT_EQ((st & MFS_GRAYED) != 0, 0);
    }
    UINT auto_type = 0;
    UINT ast = state_of(m, IDM_VIEW_AI_AUTO, &auto_type);
    ASSERT_TRUE((ast & MFS_CHECKED) != 0);
    ASSERT_TRUE((auto_type & MFT_RADIOCHECK) == 0);

    p = cmd_policy_default();
    cmd_policy_set_allowed(&p, (int)CMD_READ);
    n = ai_approval_menu_build(1, 1, p, it);
    ai_approval_menu_sync(m, it, n);
    for (int i = 0; i < 4; i++)
        ASSERT_EQ((state_of(m, (UINT)(IDM_VIEW_AI_LEVEL_BASE + i), NULL) & MFS_CHECKED) != 0, i == 0);
    ASSERT_TRUE((state_of(m, IDM_VIEW_AI_AUTO, NULL) & MFS_CHECKED) == 0);
    DestroyMenu(m);
    TEST_END();
}

#endif /* _WIN32 */
