#include "ai_approval_menu.h"

int ai_approval_menu_build(int gate_on, int panel_open, CmdPolicy policy,
                           AiApprovalMenuItem out[AI_APPROVAL_MENU_ITEMS])
{
    if (!gate_on || !out) return 0;
    int en = panel_open ? 1 : 0;
    for (int i = 0; i < 4; i++) {
        out[i].stop = i;
        out[i].label = cmd_policy_stop_label(i);
        out[i].checked = policy.allowed == i;
        out[i].enabled = en;
    }
    out[4].stop = -1;
    out[4].label = cmd_policy_auto_label(0);
    out[4].checked = cmd_policy_auto_on(policy) ? 1 : 0;
    out[4].enabled = en;
    return AI_APPROVAL_MENU_ITEMS;
}
