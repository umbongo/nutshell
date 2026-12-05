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

/* Item marks handed to the owner-draw data callback. */
#define AI_APPROVAL_MARK_NONE  0   /* a separator */
#define AI_APPROVAL_MARK_RADIO 1   /* one of the four stops: a dot */
#define AI_APPROVAL_MARK_CHECK 2   /* Auto-approve: a tick */

/* Makes the submenu's items owner-drawn, like the menus around it. For each
 * item `make_data(id, mark, label, ctx)` returns the pointer stored as its
 * itemData (the caller's WM_MEASUREITEM/WM_DRAWITEM reads it; NULL leaves
 * that item standard). The check and grey state stay in the item's state, so
 * ai_approval_menu_sync() keeps working and WM_DRAWITEM sees them as
 * ODS_CHECKED / ODS_GRAYED. Returns how many items were converted. */
typedef void *(*AiApprovalDataFn)(UINT id, int mark, const char *label, void *ctx);
int ai_approval_menu_make_ownerdraw(HMENU sub, AiApprovalDataFn make_data, void *ctx);

#endif
