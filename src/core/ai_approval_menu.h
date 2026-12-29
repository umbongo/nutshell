#ifndef NUTSHELL_AI_APPROVAL_MENU_H
#define NUTSHELL_AI_APPROVAL_MENU_H

/* The items of View > AI Approval: the four stops of the approval level
 * (Read, Sensitive, Write, Critical) and the Auto-approve switch. Pure: the
 * Win32 menu is made from this list by src/ui/ai_approval_menu_win.c. */

#include "cmd_policy.h"

#define AI_APPROVAL_MENU_ITEMS 5

typedef struct {
    int stop;            /* 0..3 a stop; -1 = Auto-approve */
    const char *label;
    int checked;
    int enabled;
} AiApprovalMenuItem;

/* Fills `out` and returns AI_APPROVAL_MENU_ITEMS, or 0 (out untouched) when
 * `gate_on` is 0: with the AI assistant off there is no submenu. A stop is
 * checked when policy.allowed == stop, Auto-approve when it is on. Every item
 * is enabled only when the AI panel is open (`panel_open`). */
int ai_approval_menu_build(int gate_on, int panel_open, CmdPolicy policy,
                           AiApprovalMenuItem out[AI_APPROVAL_MENU_ITEMS]);

#endif
