/* View > AI Approval: the Win32 menu for the pure item list in
 * src/core/ai_approval_menu.c. */

#include <windows.h>
#include "ai_approval_menu_win.h"
#include "resource.h"

static UINT item_id(const AiApprovalMenuItem *it)
{
    return it->stop < 0 ? (UINT)IDM_VIEW_AI_AUTO
                        : (UINT)(IDM_VIEW_AI_LEVEL_BASE + it->stop);
}

static void item_apply(HMENU sub, const AiApprovalMenuItem *it)
{
    MENUITEMINFOA mi;
    ZeroMemory(&mi, sizeof(mi));
    mi.cbSize = sizeof(mi);
    mi.fMask = MIIM_STATE;
    mi.fState = (UINT)((it->checked ? MFS_CHECKED : MFS_UNCHECKED)
                       | (it->enabled ? MFS_ENABLED : MFS_GRAYED));
    SetMenuItemInfoA(sub, item_id(it), FALSE, &mi);
}

HMENU ai_approval_menu_create(const AiApprovalMenuItem *items, int n)
{
    if (!items || n <= 0) return NULL;
    HMENU sub = CreatePopupMenu();
    if (!sub) return NULL;
    for (int i = 0; i < n; i++) {
        if (items[i].stop < 0)
            AppendMenuA(sub, MF_SEPARATOR, 0, NULL);
        AppendMenuA(sub, MF_STRING, item_id(&items[i]), items[i].label);
        if (items[i].stop >= 0) {
            /* A stop is one of a group of four: a dot, not a tick. */
            MENUITEMINFOA mi;
            ZeroMemory(&mi, sizeof(mi));
            mi.cbSize = sizeof(mi);
            mi.fMask = MIIM_FTYPE;
            mi.fType = MFT_STRING | MFT_RADIOCHECK;
            SetMenuItemInfoA(sub, item_id(&items[i]), FALSE, &mi);
        }
    }
    ai_approval_menu_sync(sub, items, n);
    return sub;
}

void ai_approval_menu_sync(HMENU sub, const AiApprovalMenuItem *items, int n)
{
    if (!sub || !items) return;
    for (int i = 0; i < n; i++) item_apply(sub, &items[i]);
}
