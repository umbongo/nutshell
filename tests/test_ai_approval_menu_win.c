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

static int g_made;
static void *fake_data(UINT id, int mark, const char *label, void *ctx)
{
    (void)id; (void)label; (void)ctx;
    g_made++;
    static int marks[8];
    marks[g_made % 8] = mark;
    return &marks[g_made % 8];
}

int test_ai_approval_menu_ownerdraw_win(void) {
    TEST_BEGIN();
    AiApprovalMenuItem it[AI_APPROVAL_MENU_ITEMS];
    CmdPolicy p = cmd_policy_default();
    cmd_policy_set_allowed(&p, (int)CMD_WRITE);
    cmd_policy_set_auto(&p, 1);
    int n = ai_approval_menu_build(1, 1, p, it);
    HMENU m = ai_approval_menu_create(it, n);
    ASSERT_NOT_NULL(m);
    g_made = 0;
    ASSERT_EQ(ai_approval_menu_make_ownerdraw(m, fake_data, NULL),
              AI_APPROVAL_MENU_ITEMS + 1);
    for (int i = 0; i < 4; i++) {
        UINT type = 0;
        UINT st = state_of(m, (UINT)(IDM_VIEW_AI_LEVEL_BASE + i), &type);
        ASSERT_TRUE((type & MFT_OWNERDRAW) != 0);
        ASSERT_TRUE((type & MFT_RADIOCHECK) != 0);   /* the dot survives */
        ASSERT_EQ((st & MFS_CHECKED) != 0, i == 2);
    }
    /* a second call finds the radio type and passes the same marks again */
    g_made = 0;
    ASSERT_EQ(ai_approval_menu_make_ownerdraw(m, fake_data, NULL),
              AI_APPROVAL_MENU_ITEMS + 1);
    for (int i = 0; i < 4; i++) {
        UINT type = 0;
        state_of(m, (UINT)(IDM_VIEW_AI_LEVEL_BASE + i), &type);
        ASSERT_TRUE((type & MFT_RADIOCHECK) != 0);
    }
    UINT at = 0;
    UINT ast = state_of(m, IDM_VIEW_AI_AUTO, &at);
    ASSERT_TRUE((at & MFT_OWNERDRAW) != 0);
    ASSERT_TRUE((ast & MFS_CHECKED) != 0);
    /* the separator is owner-drawn too, and a sync still moves the checks */
    MENUITEMINFOA mi;
    ZeroMemory(&mi, sizeof(mi));
    mi.cbSize = sizeof(mi);
    mi.fMask = MIIM_FTYPE | MIIM_DATA;
    ASSERT_TRUE(GetMenuItemInfoA(m, 4, TRUE, &mi));
    ASSERT_TRUE((mi.fType & MFT_SEPARATOR) != 0);
    ASSERT_TRUE((mi.fType & MFT_OWNERDRAW) != 0);
    ASSERT_TRUE(mi.dwItemData != 0);
    p = cmd_policy_default();
    cmd_policy_set_allowed(&p, (int)CMD_READ);
    n = ai_approval_menu_build(1, 0, p, it);
    ai_approval_menu_sync(m, it, n);
    UINT st0 = state_of(m, IDM_VIEW_AI_LEVEL_BASE, NULL);
    ASSERT_TRUE((st0 & MFS_CHECKED) != 0);
    ASSERT_TRUE((st0 & MFS_GRAYED) != 0);
    ASSERT_EQ(ai_approval_menu_make_ownerdraw(NULL, fake_data, NULL), 0);
    DestroyMenu(m);
    TEST_END();
}

#endif /* _WIN32 */
