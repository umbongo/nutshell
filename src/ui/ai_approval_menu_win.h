#ifndef NUTSHELL_AI_APPROVAL_MENU_WIN_H
#define NUTSHELL_AI_APPROVAL_MENU_WIN_H

/* The Win32 half of View > AI Approval: a popup menu made from the items of
 * src/core/ai_approval_menu.h. Command ids are IDM_VIEW_AI_LEVEL_BASE + stop
 * for the four stops (a radio group) and IDM_VIEW_AI_AUTO for Auto-approve
 * (a check). */

#include <windows.h>
#include "ai_approval_menu.h"

/* NULL when n is 0 (the AI assistant is off: no submenu). The caller owns the
 * menu (it is destroyed with the bar it is attached to). */
HMENU ai_approval_menu_create(const AiApprovalMenuItem *items, int n);

/* Brings an existing menu from ai_approval_menu_create() in line with `items`
 * (checks, greying). NULL-safe; ignores n values below 1. */
void ai_approval_menu_sync(HMENU sub, const AiApprovalMenuItem *items, int n);

#endif
