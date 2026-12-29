/* The owner-drawn menu bar: items, theme background and rebuild. Measuring and
 * drawing an item is in window.c (WM_MEASUREITEM, WM_DRAWITEM). */
#ifdef _WIN32

#include "window_internal.h"
#include "dlog.h"
#include <string.h>
#include "resource.h"
#include "cheatsheet_dlg.h"
#include "shortcuts.h"
#include "ai_gate.h"
#include "ai_approval_menu_win.h"
#include "cmd_policy.h"

HMENU g_hAiApprovalMenu = NULL;   /* View > AI Approval, NULL while the AI is off */
HFONT g_hMenuFont = NULL;

/* Swap the menu bar for a freshly built one (the AI items come and go with
 * the switch) and free the old one. Before WM_CREATE attaches the first bar
 * there is nothing to swap. */
void rebuild_app_menu(HWND hwnd)
{
    HMENU oldMenu = GetMenu(hwnd);
    if (!oldMenu) return;
    SetMenu(hwnd, create_app_menu());
    DestroyMenu(oldMenu);
    DrawMenuBar(hwnd);
}

/* ---- Owner-draw menu for colour-scheme integration ---- */
/* Small pool of MenuItemData — never freed (lives for app lifetime) */
#define MAX_MENU_ITEMS 128
static MenuItemData g_menu_items[MAX_MENU_ITEMS];
static int g_menu_item_count;

static MenuItemData *alloc_menu_item(void)
{
    if (g_menu_item_count >= MAX_MENU_ITEMS) {
        static int warned;
        if (!warned) {
            warned = 1;
            DLOG(DLOG_GENERAL, DLOG_ERROR, 0u, "menu.pool_full",
                 "max=%d", MAX_MENU_ITEMS);
        }
        return NULL;
    }
    /* Slots are reused on every menu rebuild: clear the whole slot so no
     * field (mark, nested) survives from the item that held it before. */
    MenuItemData *mi = &g_menu_items[g_menu_item_count++];
    memset(mi, 0, sizeof(*mi));
    return mi;
}

/* Helper: add an owner-draw item to a menu. The accelerator text is the
 * shortcuts table's (src/core/shortcuts.c), never part of the label, so a
 * menu cannot name a chord the cheat sheet and README do not. */
static void menu_add_item(HMENU menu, UINT id, const char *label)
{
    MenuItemData *mi = alloc_menu_item();
    if (!mi) { AppendMenu(menu, MF_STRING, id, label); return; }
    mi->id   = id;
    mi->hSub = NULL;
    mi->is_separator = 0;
    mi->nested = 0;
    (void)snprintf(mi->text, sizeof(mi->text), "%s", label);
    (void)snprintf(mi->accel, sizeof(mi->accel), "%s",
                   shortcuts_menu_accel((int)id));
    AppendMenu(menu, MF_OWNERDRAW, id, (LPCSTR)mi);
}

/* The data callback for ai_approval_menu_make_ownerdraw(): the same pool and
 * the same drawing as every other menu item, plus the check/radio mark. */
static void *ai_menu_item_data(UINT id, int mark, const char *label, void *ctx)
{
    (void)ctx;
    MenuItemData *mi = alloc_menu_item();
    if (!mi) return NULL;
    mi->id = id;
    mi->hSub = NULL;
    mi->is_separator = (mark == AI_APPROVAL_MARK_NONE);
    mi->nested = 0;
    mi->mark = mark;
    mi->accel[0] = '\0';
    (void)snprintf(mi->text, sizeof(mi->text), "%s", label ? label : "");
    return mi;
}

static void menu_add_separator(HMENU menu)
{
    MenuItemData *mi = alloc_menu_item();
    if (!mi) { AppendMenu(menu, MF_SEPARATOR, 0, NULL); return; }
    mi->id = 0;
    mi->hSub = NULL;
    mi->is_separator = 1;
    mi->nested = 0;
    mi->text[0] = '\0';
    mi->accel[0] = '\0';
    AppendMenu(menu, MF_OWNERDRAW | MF_SEPARATOR, 0, (LPCSTR)mi);
}

static MenuItemData *menu_add_popup(HMENU bar, HMENU sub, const char *label)
{
    MenuItemData *mi = alloc_menu_item();
    if (!mi) { AppendMenu(bar, MF_POPUP, (UINT_PTR)sub, label); return NULL; }
    mi->id   = 0;
    mi->hSub = sub;
    mi->is_separator = 0;
    mi->nested = 0;
    mi->accel[0] = '\0';
    (void)snprintf(mi->text, sizeof(mi->text), "%s", label);
    AppendMenu(bar, MF_OWNERDRAW | MF_POPUP, (UINT_PTR)sub, (LPCSTR)mi);
    return mi;
}

/* A submenu inside a drop-down (Edit > Send Key): measured like an item,
 * with room for the arrow Windows draws, not like a menu-bar title. */
static void menu_add_submenu(HMENU menu, HMENU sub, const char *label)
{
    MenuItemData *mi = menu_add_popup(menu, sub, label);
    if (mi) mi->nested = 1;
}

/* Apply theme background to a menu handle */
static void menu_set_bg(HMENU menu, COLORREF bg)
{
    MENUINFO mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    mi.fMask  = MIM_BACKGROUND;
    mi.hbrBack = CreateSolidBrush(bg);
    SetMenuInfo(menu, &mi);
}

/* Convert 0xRRGGBB to COLORREF */
COLORREF menu_tc(unsigned int rgb)
{
    return RGB((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
}

/* Build the application menu bar */
HMENU create_app_menu(void)
{
    g_menu_item_count = 0;

    HMENU hMenu = CreateMenu();
    HMENU hFile = CreatePopupMenu();
    menu_add_item(hFile, IDM_FILE_NEW_SESSION, "New Session");
    menu_add_item(hFile, IDM_FILE_CLOSE_TAB, "Close Tab");
    menu_add_separator(hFile);
    menu_add_item(hFile, IDM_FILE_CONNECT, "Session Manager...");
    menu_add_item(hFile, IDM_FILE_DISCONNECT, "Disconnect");
    menu_add_separator(hFile);
    menu_add_item(hFile, IDM_FILE_LOG_START, "Start Logging");
    menu_add_item(hFile, IDM_FILE_LOG_STOP, "Stop Logging");
    menu_add_separator(hFile);
    if (ai_gate_on()) {
        menu_add_item(hFile, IDM_FILE_SAVE_AI, "Save AI Chat...");
        menu_add_separator(hFile);
    }
    menu_add_item(hFile, IDM_FILE_EXIT, "Exit");
    menu_add_popup(hMenu, hFile, "File");

    HMENU hEdit = CreatePopupMenu();
    menu_add_item(hEdit, IDM_EDIT_COPY, "Copy");
    menu_add_item(hEdit, IDM_EDIT_PASTE, "Paste");
    menu_add_item(hEdit, IDM_EDIT_SELECT_ALL, "Select All");
    /* Send Key: the keys Nutshell or Windows keep for themselves, and
     * the function row a compact keyboard lacks (special-keys spec,
     * section 4A). */
    HMENU hSendKey = CreatePopupMenu();
    for (int f = 0; f < 12; f++) {
        char label[8];
        (void)snprintf(label, sizeof(label), "F%d", f + 1);
        menu_add_item(hSendKey, (UINT)(IDM_SENDKEY_F1 + f), label);
    }
    menu_add_separator(hSendKey);
    menu_add_item(hSendKey, IDM_SENDKEY_PGUP, "Page Up");
    menu_add_item(hSendKey, IDM_SENDKEY_PGDN, "Page Down");
    menu_add_separator(hSendKey);
    menu_add_item(hSendKey, IDM_SENDKEY_CTRL_V, "Ctrl+V");
    menu_add_item(hSendKey, IDM_SENDKEY_SHIFT_INSERT, "Shift+Insert");
    menu_add_item(hSendKey, IDM_SENDKEY_CTRL_EQUALS, "Ctrl+=");
    menu_add_item(hSendKey, IDM_SENDKEY_CTRL_MINUS, "Ctrl+-");
    menu_add_separator(hSendKey);
    menu_add_item(hSendKey, IDM_SENDKEY_RAW_NEXT, "Send Next Key Raw");
    menu_add_item(hSendKey, IDM_SENDKEY_ALT_NEXT, "Send Next Key with Alt");
    menu_add_submenu(hEdit, hSendKey, "Send Key");
    menu_add_item(hEdit, IDM_EDIT_RESET_MODES, "Reset Terminal Modes");
    menu_add_separator(hEdit);
    menu_add_item(hEdit, IDM_EDIT_SETTINGS, "Settings...");
    menu_add_popup(hMenu, hEdit, "Edit");

    HMENU hView = CreatePopupMenu();
    if (ai_gate_on()) {
        menu_add_item(hView, IDM_VIEW_AI_CHAT, "AI Assist");
        menu_add_item(hView, IDM_VIEW_AI_UNDOCK, "Undock AI Assist");
        AiApprovalMenuItem ai_items[AI_APPROVAL_MENU_ITEMS];
        int ai_n = ai_approval_menu_build(1, 0, cmd_policy_default(), ai_items);
        g_hAiApprovalMenu = ai_approval_menu_create(ai_items, ai_n);
        if (g_hAiApprovalMenu)
            ai_approval_menu_make_ownerdraw(g_hAiApprovalMenu,
                                            ai_menu_item_data, NULL);
        if (g_hAiApprovalMenu)
            menu_add_submenu(hView, g_hAiApprovalMenu, "AI Approval");
    } else {
        g_hAiApprovalMenu = NULL;
    }
    menu_add_item(hView, IDM_VIEW_FULLSCREEN, "Fullscreen");
    menu_add_popup(hMenu, hView, "View");

    HMENU hHelp = CreatePopupMenu();
    menu_add_item(hHelp, IDM_HELP_SHORTCUTS, "Keyboard Shortcuts...");
    menu_add_item(hHelp, IDM_HELP_GUIDE, "User Guide");
    menu_add_separator(hHelp);
    menu_add_item(hHelp, IDM_HELP_MARK_ISSUE, "Mark Issue");
    menu_add_item(hHelp, IDM_HELP_LOG_FOLDER, "Open Debug Log Folder");
    menu_add_separator(hHelp);
    menu_add_item(hHelp, IDM_ABOUT, "About");
    menu_add_popup(hMenu, hHelp, "Help");

    /* Apply theme background to all menus */
    if (g_theme) {
        COLORREF bg = menu_tc(g_theme->bg_secondary);
        menu_set_bg(hMenu, bg);
        menu_set_bg(hFile, bg);
        menu_set_bg(hEdit, bg);
        menu_set_bg(hSendKey, bg);
        menu_set_bg(hView, bg);
        if (g_hAiApprovalMenu) menu_set_bg(g_hAiApprovalMenu, bg);
        menu_set_bg(hHelp, bg);
    }

    return hMenu;
}

/* Help > Keyboard Shortcuts (and --ui-demo=shortcuts): the modal sheet,
 * owned by the main window, with the floating AI panel disabled too. */
void show_shortcuts(HWND hwnd)
{
    HWND floating = (!g_ai_docked && g_hwndAiChat && IsWindow(g_hwndAiChat))
                        ? g_hwndAiChat : NULL;
    cheatsheet_show(hwnd, floating, g_theme);
}

#endif /* _WIN32 */
