#include "test_framework.h"
#include "tab_manager.h"
#include "ns_key.h"
#include "ns_scale.h"
#include <string.h>

/* Convenience wrapper: call tabs_btn_tooltip_at with 96 DPI (no scaling) */
#define tabs_btn_tooltip_at_96(mx, cw) tabs_btn_tooltip_at((mx), (cw), 96, 1)

/* ---- tabmgr_init --------------------------------------------------------- */

int test_tabmgr_init(void)
{
    TEST_BEGIN();
    TabManager m;
    tabmgr_init(&m);
    ASSERT_EQ(tabmgr_count(&m), 0);
    ASSERT_EQ(tabmgr_get_active(&m), -1);
    TEST_END();
}

/* ---- tabmgr_add: first tab becomes active -------------------------------- */

int test_tabmgr_add_first(void)
{
    TEST_BEGIN();
    TabManager m;
    tabmgr_init(&m);
    int idx = tabmgr_add(&m, "Tab 1", (void *)1);
    ASSERT_EQ(idx, 0);
    ASSERT_EQ(tabmgr_count(&m), 1);
    ASSERT_EQ(tabmgr_get_active(&m), 0);
    TEST_END();
}

/* ---- tabmgr_add: multiple tabs each get unique id ----------------------- */

int test_tabmgr_add_multiple(void)
{
    TEST_BEGIN();
    TabManager m;
    tabmgr_init(&m);
    tabmgr_add(&m, "A", (void *)1);
    tabmgr_add(&m, "B", (void *)2);
    tabmgr_add(&m, "C", (void *)3);
    ASSERT_EQ(tabmgr_count(&m), 3);
    int id0 = tabmgr_get_id(&m, 0);
    int id1 = tabmgr_get_id(&m, 1);
    int id2 = tabmgr_get_id(&m, 2);
    ASSERT_TRUE(id0 != id1);
    ASSERT_TRUE(id1 != id2);
    ASSERT_TRUE(id0 != id2);
    TEST_END();
}

/* ---- tabmgr_set_active: switch to tab 1 of 3 ---------------------------- */

int test_tabmgr_switch(void)
{
    TEST_BEGIN();
    TabManager m;
    tabmgr_init(&m);
    void *d0 = (void *)10, *d1 = (void *)20, *d2 = (void *)30;
    tabmgr_add(&m, "A", d0);
    tabmgr_add(&m, "B", d1);
    tabmgr_add(&m, "C", d2);
    tabmgr_set_active(&m, 1);
    ASSERT_EQ(tabmgr_get_active(&m), 1);
    ASSERT_EQ(tabmgr_get_user_data(&m, 1), d1);
    TEST_END();
}

/* ---- tabmgr_remove: close middle tab; remaining data intact ------------- */

int test_tabmgr_remove_middle(void)
{
    TEST_BEGIN();
    TabManager m;
    tabmgr_init(&m);
    void *d0 = (void *)10, *d1 = (void *)20, *d2 = (void *)30;
    tabmgr_add(&m, "A", d0);
    tabmgr_add(&m, "B", d1);
    tabmgr_add(&m, "C", d2);
    tabmgr_remove(&m, 1);
    ASSERT_EQ(tabmgr_count(&m), 2);
    ASSERT_EQ(tabmgr_get_user_data(&m, 0), d0);
    ASSERT_EQ(tabmgr_get_user_data(&m, 1), d2);
    TEST_END();
}

/* ---- tabmgr_remove: close only tab → count 0, active -1 ---------------- */

int test_tabmgr_remove_last_tab(void)
{
    TEST_BEGIN();
    TabManager m;
    tabmgr_init(&m);
    tabmgr_add(&m, "A", (void *)1);
    tabmgr_remove(&m, 0);
    ASSERT_EQ(tabmgr_count(&m), 0);
    ASSERT_EQ(tabmgr_get_active(&m), -1);
    TEST_END();
}

/* ---- tabmgr_set_active: invalid index leaves state unchanged ------------ */

int test_tabmgr_switch_invalid(void)
{
    TEST_BEGIN();
    TabManager m;
    tabmgr_init(&m);
    tabmgr_add(&m, "A", (void *)1);
    tabmgr_add(&m, "B", (void *)2);
    tabmgr_add(&m, "C", (void *)3);
    tabmgr_set_active(&m, 0);
    tabmgr_set_active(&m, 99); /* invalid — must be ignored */
    ASSERT_EQ(tabmgr_get_active(&m), 0);
    TEST_END();
}

/* ---- tabmgr_remove: invalid index must not crash, count unchanged ------- */

int test_tabmgr_remove_invalid(void)
{
    TEST_BEGIN();
    TabManager m;
    tabmgr_init(&m);
    tabmgr_add(&m, "A", (void *)1);
    tabmgr_remove(&m, 99);
    ASSERT_EQ(tabmgr_count(&m), 1);
    TEST_END();
}

/* ---- tabmgr_get_active / get_user_data with no tabs --------------------- */

int test_tabmgr_active_no_tabs(void)
{
    TEST_BEGIN();
    TabManager m;
    tabmgr_init(&m);
    ASSERT_EQ(tabmgr_get_active(&m), -1);
    ASSERT_EQ(tabmgr_get_user_data(&m, 0), NULL);
    TEST_END();
}

/* ---- tabmgr_add: 33rd tab at TABS_MAX returns -1 ------------------------ */

int test_tabmgr_max_capacity(void)
{
    TEST_BEGIN();
    TabManager m;
    tabmgr_init(&m);
    for (int i = 0; i < TABS_MAX; i++) {
        int idx = tabmgr_add(&m, "T", NULL);
        ASSERT_EQ(idx, i);
    }
    ASSERT_EQ(tabmgr_count(&m), TABS_MAX);
    int over = tabmgr_add(&m, "Over", NULL);
    ASSERT_EQ(over, -1);
    ASSERT_EQ(tabmgr_count(&m), TABS_MAX);
    TEST_END();
}

/* ---- tabmgr_remove: closing the active tab moves active to previous ----- */

int test_tabmgr_close_active_tab(void)
{
    TEST_BEGIN();
    TabManager m;
    tabmgr_init(&m);
    tabmgr_add(&m, "A", (void *)1);
    tabmgr_add(&m, "B", (void *)2);
    tabmgr_add(&m, "C", (void *)3);
    tabmgr_set_active(&m, 1);
    tabmgr_remove(&m, 1);
    ASSERT_EQ(tabmgr_count(&m), 2);
    ASSERT_EQ(tabmgr_get_active(&m), 0); /* moved to previous */
    TEST_END();
}

/* ---- tabmgr_remove: closing the active tab reports that the survivor ----
 * must be (re)selected.  This is the tabs_open_switch_close scenario in
 * the integration suite: tab A open, tab B opened and active, Ctrl+W
 * closes B.  The tab strip's caller (tabs.c) must fire on_select for A,
 * or window.c's g_active_session stays NULL and the user is stranded
 * with a green dot and a blank pane. */

int test_tabmgr_remove_active_reports_reselect(void)
{
    TEST_BEGIN();
    TabManager m;
    tabmgr_init(&m);
    void *a = (void *)0xA, *b = (void *)0xB;
    tabmgr_add(&m, "A", a);
    tabmgr_add(&m, "B", b);
    tabmgr_set_active(&m, 1);
    ASSERT_EQ(tabmgr_remove(&m, 1), 1);
    ASSERT_EQ(tabmgr_count(&m), 1);
    ASSERT_EQ(tabmgr_get_active(&m), 0);
    ASSERT_EQ(tabmgr_get_user_data(&m, tabmgr_get_active(&m)), a);
    TEST_END();
}

/* ---- tabmgr_remove: closing the active *first* tab selects its successor - */

int test_tabmgr_remove_active_first_selects_next(void)
{
    TEST_BEGIN();
    TabManager m;
    tabmgr_init(&m);
    void *a = (void *)0xA, *b = (void *)0xB;
    tabmgr_add(&m, "A", a);
    tabmgr_add(&m, "B", b);
    tabmgr_set_active(&m, 0);
    ASSERT_EQ(tabmgr_remove(&m, 0), 1);
    ASSERT_EQ(tabmgr_get_active(&m), 0);
    ASSERT_EQ(tabmgr_get_user_data(&m, 0), b);
    TEST_END();
}

/* ---- tabmgr_remove: closing a tab *left of* the active one must keep the
 * same tab active (its index shifts down by one) and needs no reselect --- */

int test_tabmgr_remove_before_active_keeps_same_tab(void)
{
    TEST_BEGIN();
    TabManager m;
    tabmgr_init(&m);
    void *a = (void *)0xA, *b = (void *)0xB, *c = (void *)0xC;
    tabmgr_add(&m, "A", a);
    tabmgr_add(&m, "B", b);
    tabmgr_add(&m, "C", c);
    tabmgr_set_active(&m, 1);                 /* B active */
    ASSERT_EQ(tabmgr_remove(&m, 0), 0);       /* close A */
    ASSERT_EQ(tabmgr_count(&m), 2);
    ASSERT_EQ(tabmgr_get_active(&m), 0);      /* B slid to index 0 */
    ASSERT_EQ(tabmgr_get_user_data(&m, tabmgr_get_active(&m)), b);
    TEST_END();
}

/* ---- tabmgr_remove: closing a tab *right of* the active one is a no-op for
 * selection ------------------------------------------------------------- */

int test_tabmgr_remove_after_active_no_reselect(void)
{
    TEST_BEGIN();
    TabManager m;
    tabmgr_init(&m);
    void *a = (void *)0xA, *b = (void *)0xB, *c = (void *)0xC;
    tabmgr_add(&m, "A", a);
    tabmgr_add(&m, "B", b);
    tabmgr_add(&m, "C", c);
    tabmgr_set_active(&m, 0);
    ASSERT_EQ(tabmgr_remove(&m, 2), 0);
    ASSERT_EQ(tabmgr_get_active(&m), 0);
    ASSERT_EQ(tabmgr_get_user_data(&m, 0), a);
    ASSERT_EQ(tabmgr_remove(&m, 1), 0);
    ASSERT_EQ(tabmgr_get_active(&m), 0);
    ASSERT_EQ(tabmgr_get_user_data(&m, 0), a);
    TEST_END();
}

/* ---- tabmgr_remove: nothing to reselect when the last tab or an invalid
 * index goes ------------------------------------------------------------ */

int test_tabmgr_remove_no_survivor_no_reselect(void)
{
    TEST_BEGIN();
    TabManager m;
    tabmgr_init(&m);
    ASSERT_EQ(tabmgr_remove(&m, 0), 0);       /* empty manager */
    tabmgr_add(&m, "A", (void *)1);
    ASSERT_EQ(tabmgr_remove(&m, 5), 0);       /* invalid index */
    ASSERT_EQ(tabmgr_get_active(&m), 0);
    ASSERT_EQ(tabmgr_remove(&m, 0), 0);       /* only tab: no survivor */
    ASSERT_EQ(tabmgr_count(&m), 0);
    ASSERT_EQ(tabmgr_get_active(&m), -1);
    TEST_END();
}

/* ---- New tab after close gets a fresh id (no collision) ----------------- */

int test_tabmgr_reopen_no_id_collision(void)
{
    TEST_BEGIN();
    TabManager m;
    tabmgr_init(&m);
    tabmgr_add(&m, "A", (void *)1);
    tabmgr_add(&m, "B", (void *)2);
    tabmgr_add(&m, "C", (void *)3);
    int old_id = tabmgr_get_id(&m, 1);
    tabmgr_remove(&m, 1);
    /* After remove(1): [A, C] → add D → [A, C, D] */
    tabmgr_add(&m, "D", (void *)4);
    ASSERT_EQ(tabmgr_count(&m), 3);
    int new_id = tabmgr_get_id(&m, 2);
    ASSERT_TRUE(new_id != old_id);
    TEST_END();
}

/* ---- tabmgr_set_status: independent per tab ----------------------------- */

int test_tabmgr_status_independence(void)
{
    TEST_BEGIN();
    TabManager m;
    tabmgr_init(&m);
    tabmgr_add(&m, "A", (void *)1);
    tabmgr_add(&m, "B", (void *)2);
    tabmgr_set_status(&m, 0, TAB_CONNECTED);
    ASSERT_EQ(tabmgr_get_status(&m, 0), TAB_CONNECTED);
    ASSERT_EQ(tabmgr_get_status(&m, 1), TAB_IDLE);
    TEST_END();
}

/* ---- tabmgr_find: lookup by user_data pointer --------------------------- */

int test_tabmgr_find(void)
{
    TEST_BEGIN();
    TabManager m;
    tabmgr_init(&m);
    void *d0 = (void *)100, *d1 = (void *)200, *d2 = (void *)300;
    tabmgr_add(&m, "A", d0);
    tabmgr_add(&m, "B", d1);
    tabmgr_add(&m, "C", d2);
    ASSERT_EQ(tabmgr_find(&m, d1), 1);
    ASSERT_EQ(tabmgr_find(&m, d2), 2);
    ASSERT_EQ(tabmgr_find(&m, (void *)999), -1);
    TEST_END();
}

/* =========================================================================
 * tabmgr_navigate — positive tests
 * ========================================================================= */

/* Navigate right from first → second. */
int test_tabmgr_navigate_right(void)
{
    TEST_BEGIN();
    TabManager m;
    tabmgr_init(&m);
    tabmgr_add(&m, "A", (void *)1);
    tabmgr_add(&m, "B", (void *)2);
    tabmgr_add(&m, "C", (void *)3);
    tabmgr_set_active(&m, 0);
    ASSERT_EQ(tabmgr_navigate(&m, 1), 1);
    ASSERT_EQ(tabmgr_get_active(&m), 1);
    TEST_END();
}

/* Navigate left from second → first. */
int test_tabmgr_navigate_left(void)
{
    TEST_BEGIN();
    TabManager m;
    tabmgr_init(&m);
    tabmgr_add(&m, "A", (void *)1);
    tabmgr_add(&m, "B", (void *)2);
    tabmgr_add(&m, "C", (void *)3);
    tabmgr_set_active(&m, 1);
    ASSERT_EQ(tabmgr_navigate(&m, -1), 0);
    ASSERT_EQ(tabmgr_get_active(&m), 0);
    TEST_END();
}

/* Wrap right: last → first. */
int test_tabmgr_navigate_wrap_right(void)
{
    TEST_BEGIN();
    TabManager m;
    tabmgr_init(&m);
    tabmgr_add(&m, "A", (void *)1);
    tabmgr_add(&m, "B", (void *)2);
    tabmgr_add(&m, "C", (void *)3);
    tabmgr_set_active(&m, 2);
    ASSERT_EQ(tabmgr_navigate(&m, 1), 0);
    ASSERT_EQ(tabmgr_get_active(&m), 0);
    TEST_END();
}

/* Wrap left: first → last. */
int test_tabmgr_navigate_wrap_left(void)
{
    TEST_BEGIN();
    TabManager m;
    tabmgr_init(&m);
    tabmgr_add(&m, "A", (void *)1);
    tabmgr_add(&m, "B", (void *)2);
    tabmgr_add(&m, "C", (void *)3);
    tabmgr_set_active(&m, 0);
    ASSERT_EQ(tabmgr_navigate(&m, -1), 2);
    ASSERT_EQ(tabmgr_get_active(&m), 2);
    TEST_END();
}

/* Single tab stays put. */
int test_tabmgr_navigate_single_tab(void)
{
    TEST_BEGIN();
    TabManager m;
    tabmgr_init(&m);
    tabmgr_add(&m, "Only", (void *)1);
    ASSERT_EQ(tabmgr_navigate(&m, 1), 0);
    ASSERT_EQ(tabmgr_navigate(&m, -1), 0);
    TEST_END();
}

/* =========================================================================
 * tabmgr_navigate — negative / edge-case tests
 * ========================================================================= */

/* No tabs → returns -1. */
int test_tabmgr_navigate_no_tabs(void)
{
    TEST_BEGIN();
    TabManager m;
    tabmgr_init(&m);
    ASSERT_EQ(tabmgr_navigate(&m, 1), -1);
    ASSERT_EQ(tabmgr_navigate(&m, -1), -1);
    TEST_END();
}

/* delta=0 → no change, returns current active. */
int test_tabmgr_navigate_zero_delta(void)
{
    TEST_BEGIN();
    TabManager m;
    tabmgr_init(&m);
    tabmgr_add(&m, "A", (void *)1);
    tabmgr_add(&m, "B", (void *)2);
    tabmgr_set_active(&m, 1);
    ASSERT_EQ(tabmgr_navigate(&m, 0), 1);
    ASSERT_EQ(tabmgr_get_active(&m), 1);
    TEST_END();
}

/* =========================================================================
 * tabs_btn_tooltip_at — button tooltip text for hit-test positions
 * ========================================================================= */

/* [+] button occupies x=[4, 28). Clicking in that range → "Session Manager" */
int test_tabs_btn_tooltip_add(void)
{
    TEST_BEGIN();
    const char *tip = tabs_btn_tooltip_at_96(10, 400);
    ASSERT_NOT_NULL(tip);
    ASSERT_STR_EQ(tip, "Session Manager");
    /* Left edge */
    tip = tabs_btn_tooltip_at_96(4, 400);
    ASSERT_NOT_NULL(tip);
    ASSERT_STR_EQ(tip, "Session Manager");
    TEST_END();
}

/* Right-side buttons: with client_width=400:
 *   aiX=372, rightX=346, leftX=320 */
int test_tabs_btn_tooltip_ai(void)
{
    TEST_BEGIN();
    const char *tip = tabs_btn_tooltip_at_96(380, 400);
    ASSERT_NOT_NULL(tip);
    /* Tooltip is now multiline; check it starts with "AI Assist" */
    ASSERT_EQ(strncmp(tip, "AI Assist", 9), 0);
    TEST_END();
}

int test_tabs_btn_tooltip_prev(void)
{
    TEST_BEGIN();
    const char *tip = tabs_btn_tooltip_at_96(325, 400);
    ASSERT_NOT_NULL(tip);
    ASSERT_STR_EQ(tip, "Previous tab");
    TEST_END();
}

int test_tabs_btn_tooltip_next(void)
{
    TEST_BEGIN();
    const char *tip = tabs_btn_tooltip_at_96(350, 400);
    ASSERT_NOT_NULL(tip);
    ASSERT_STR_EQ(tip, "Next tab");
    TEST_END();
}

/* Position between buttons → NULL */
int test_tabs_btn_tooltip_gap(void)
{
    TEST_BEGIN();
    /* Between [+] and tabs area, but past [+] button */
    const char *tip = tabs_btn_tooltip_at_96(200, 400);
    ASSERT_NULL(tip);
    TEST_END();
}

/* Edge: x just past [+] button → NULL */
int test_tabs_btn_tooltip_past_add(void)
{
    TEST_BEGIN();
    /* BTN_SIZE=24, so [+] goes from 4 to 28. x=29 is past it. */
    const char *tip = tabs_btn_tooltip_at_96(29, 400);
    ASSERT_NULL(tip);
    TEST_END();
}

/* The AI button hidden: no tip over its old slot, and the arrows take it.
 * client_width=400: visible is ai 372, next 346, prev 320; hidden is next
 * 372, prev 346. */
int test_tabs_btn_geometry_hidden_ai_slot_is_reclaimed(void)
{
    TEST_BEGIN();
    TabsBtnGeom v, h;
    tabs_btn_geometry(400, 96, 1, &v);
    tabs_btn_geometry(400, 96, 0, &h);
    ASSERT_EQ(v.ai_x, 372);
    ASSERT_EQ(v.right_x, 346);
    ASSERT_EQ(v.left_x, 320);
    ASSERT_EQ(h.ai_x, -1);
    ASSERT_EQ(h.right_x, 372);
    ASSERT_EQ(h.left_x, 346);
    ASSERT_EQ(h.add_x, v.add_x);
    ASSERT_EQ(h.btn, v.btn);
    /* Scales with DPI like the paint code. */
    tabs_btn_geometry(800, 192, 0, &h);
    ASSERT_EQ(h.btn, 48);
    ASSERT_EQ(h.right_x, 800 - 48 - 8);
    TEST_END();
}

int test_tabs_btn_tooltip_ai_hidden_has_no_tip(void)
{
    TEST_BEGIN();
    for (int mx = 0; mx <= 400; mx++) {
        const char *tip = tabs_btn_tooltip_at(mx, 400, 96, 0);
        if (tip) ASSERT_TRUE(strncmp(tip, "AI Assist", 9) != 0);
    }
    /* And visible still has it. */
    ASSERT_NOT_NULL(tabs_btn_tooltip_at(380, 400, 96, 1));
    TEST_END();
}

int test_tabs_btn_tooltip_ai_hidden_neighbours_shift(void)
{
    TEST_BEGIN();
    const char *tip = tabs_btn_tooltip_at(380, 400, 96, 0);
    ASSERT_NOT_NULL(tip);
    ASSERT_STR_EQ(tip, "Next tab");
    tip = tabs_btn_tooltip_at(355, 400, 96, 0);
    ASSERT_NOT_NULL(tip);
    ASSERT_STR_EQ(tip, "Previous tab");
    /* Where "Previous tab" used to be is empty now. */
    ASSERT_NULL(tabs_btn_tooltip_at(325, 400, 96, 0));
    ASSERT_STR_EQ(tabs_btn_tooltip_at(10, 400, 96, 0), "Session Manager");
    TEST_END();
}

/* =========================================================================
 * Status dot click — action depends on tab status
 * ========================================================================= */

/* Connected tab: status click should report TAB_CONNECTED */
int test_tabmgr_status_click_connected(void)
{
    TEST_BEGIN();
    TabManager m;
    tabmgr_init(&m);
    tabmgr_add(&m, "Server", (void *)1);
    tabmgr_set_status(&m, 0, TAB_CONNECTED);
    /* Simulate what the click handler does: read status to decide action */
    TabStatus s = tabmgr_get_status(&m, 0);
    ASSERT_EQ(s, TAB_CONNECTED);
    TEST_END();
}

/* Disconnected tab: status click should report TAB_DISCONNECTED */
int test_tabmgr_status_click_disconnected(void)
{
    TEST_BEGIN();
    TabManager m;
    tabmgr_init(&m);
    tabmgr_add(&m, "Server", (void *)1);
    tabmgr_set_status(&m, 0, TAB_DISCONNECTED);
    TabStatus s = tabmgr_get_status(&m, 0);
    ASSERT_EQ(s, TAB_DISCONNECTED);
    TEST_END();
}

/* Connecting tab: status click should report TAB_CONNECTING (no action) */
int test_tabmgr_status_click_connecting(void)
{
    TEST_BEGIN();
    TabManager m;
    tabmgr_init(&m);
    tabmgr_add(&m, "Server", (void *)1);
    tabmgr_set_status(&m, 0, TAB_CONNECTING);
    TabStatus s = tabmgr_get_status(&m, 0);
    ASSERT_EQ(s, TAB_CONNECTING);
    TEST_END();
}

/* Idle tab: status click should report TAB_IDLE (no action) */
int test_tabmgr_status_click_idle(void)
{
    TEST_BEGIN();
    TabManager m;
    tabmgr_init(&m);
    tabmgr_add(&m, "Server", (void *)1);
    TabStatus s = tabmgr_get_status(&m, 0);
    ASSERT_EQ(s, TAB_IDLE);
    TEST_END();
}

/* Status click on correct tab among multiple */
int test_tabmgr_status_click_correct_tab(void)
{
    TEST_BEGIN();
    TabManager m;
    tabmgr_init(&m);
    tabmgr_add(&m, "A", (void *)1);
    tabmgr_add(&m, "B", (void *)2);
    tabmgr_add(&m, "C", (void *)3);
    tabmgr_set_status(&m, 0, TAB_CONNECTED);
    tabmgr_set_status(&m, 1, TAB_DISCONNECTED);
    tabmgr_set_status(&m, 2, TAB_CONNECTING);
    /* Each tab has independent status */
    ASSERT_EQ(tabmgr_get_status(&m, 0), TAB_CONNECTED);
    ASSERT_EQ(tabmgr_get_status(&m, 1), TAB_DISCONNECTED);
    ASSERT_EQ(tabmgr_get_status(&m, 2), TAB_CONNECTING);
    TEST_END();
}

/* ---- tabmgr_set_stalled -------------------------------------------------- */

int test_tabmgr_stalled_cleared_by_status(void)
{
    TEST_BEGIN();
    TabManager m;
    tabmgr_init(&m);
    tabmgr_add(&m, "A", NULL);
    tabmgr_set_status(&m, 0, TAB_CONNECTED);
    tabmgr_set_stalled(&m, 0, 5000);
    ASSERT_EQ(tabmgr_get_stalled(&m, 0), (size_t)5000);
    tabmgr_set_stalled(&m, 99, 7);          /* bad index ignored */
    ASSERT_EQ(tabmgr_get_stalled(&m, 99), (size_t)0);
    ASSERT_EQ(tabmgr_get_stalled(&m, 0), (size_t)5000);
    tabmgr_set_status(&m, 0, TAB_DISCONNECTED);
    ASSERT_EQ(tabmgr_get_stalled(&m, 0), (size_t)0);
    TEST_END();
}

/* ---- tabmgr_set_unanswered ----------------------------------------------- */

int test_tabmgr_unanswered_flag_and_status(void)
{
    TEST_BEGIN();
    TabManager m;
    tabmgr_init(&m);
    tabmgr_add(&m, "A", NULL);
    tabmgr_set_status(&m, 0, TAB_CONNECTED);
    ASSERT_EQ(tabmgr_get_unanswered(&m, 0), (unsigned long)0);
    tabmgr_set_unanswered(&m, 0, 6000);
    ASSERT_EQ(tabmgr_get_unanswered(&m, 0), 6000UL);
    tabmgr_set_unanswered(&m, 99, 7000);        /* bad index ignored */
    ASSERT_EQ(tabmgr_get_unanswered(&m, 0), 6000UL);   /* index 0 unchanged */
    ASSERT_EQ(tabmgr_get_unanswered(&m, 99), (unsigned long)0);
    tabmgr_set_unanswered(&m, 0, 0);
    ASSERT_EQ(tabmgr_get_unanswered(&m, 0), (unsigned long)0);
    tabmgr_set_unanswered(&m, 0, 6000);
    tabmgr_set_status(&m, 0, TAB_DISCONNECTED);
    ASSERT_EQ(tabmgr_get_unanswered(&m, 0), (unsigned long)0);
    TEST_END();
}

int test_tabmgr_add_reused_slot_is_clean(void)
{
    TEST_BEGIN();
    TabManager m;
    tabmgr_init(&m);
    tabmgr_add(&m, "A", NULL);
    tabmgr_set_status(&m, 0, TAB_CONNECTED);
    tabmgr_set_unanswered(&m, 0, 6000);
    tabmgr_set_stalled(&m, 0, 4096);
    ASSERT_EQ(tabmgr_get_unanswered(&m, 0), 6000UL);
    ASSERT_EQ(tabmgr_get_stalled(&m, 0), (size_t)4096);
    tabmgr_remove(&m, 0);
    tabmgr_add(&m, "B", NULL);
    ASSERT_EQ(tabmgr_get_unanswered(&m, 0), 0UL);
    ASSERT_EQ(tabmgr_get_stalled(&m, 0), (size_t)0);
    TEST_END();
}

int test_tabmgr_warning_for_either_cause(void)
{
    TEST_BEGIN();
    TabManager m;
    tabmgr_init(&m);
    tabmgr_add(&m, "A", NULL);
    ASSERT_EQ(tabmgr_warning(&m, 0), 0);
    tabmgr_set_status(&m, 0, TAB_CONNECTED);
    ASSERT_EQ(tabmgr_warning(&m, 0), 0);
    tabmgr_set_stalled(&m, 0, 100);
    ASSERT_EQ(tabmgr_warning(&m, 0), 1);
    tabmgr_set_stalled(&m, 0, 0);
    tabmgr_set_unanswered(&m, 0, 6000);
    ASSERT_EQ(tabmgr_warning(&m, 0), 1);
    tabmgr_set_stalled(&m, 0, 100);          /* both on */
    ASSERT_EQ(tabmgr_warning(&m, 0), 1);
    ASSERT_EQ(tabmgr_warning(&m, 5), 0);
    ASSERT_EQ(tabmgr_warning(&m, -1), 0);
    TEST_END();
}

/* The buttons are keys: their rect is the face plus the lip and shadow, and
 * the face stays the old square. */
int test_tabs_btn_geometry_includes_key_depth(void)
{
    TEST_BEGIN();
    TabsBtnGeom g;
    tabs_btn_geometry(400, 96, 1, &g);
    ASSERT_EQ(g.btn, 24);
    ASSERT_EQ(g.btn_h, 24 + 3);
    tabs_btn_geometry(800, 192, 1, &g);
    ASSERT_EQ(g.btn, 48);
    ASSERT_EQ(g.btn_h, 48 + 6);
    tabs_btn_geometry(800, 144, 0, &g);
    ASSERT_EQ(g.btn_h, g.btn + ns_key_depth(144));   /* lip and shadow each scaled */
    ASSERT_TRUE(g.btn_h > g.btn);
    TEST_END();
}

/* The "L" logging key: its face is the status light's height (tab_h less 10,
 * scaled), the lip and shadow hang below it, and the whole key sits inside
 * the tab clear of the active tab's accent bar along the bottom edge. */
int test_tabs_log_key_rect_face_matches_light_and_clears_accent(void)
{
    TEST_BEGIN();
    static const int dpis[3] = { 96, 144, 192 };
    for (int k = 0; k < 3; k++) {
        int dpi = dpis[k];
        int tab_y = ns_scale(6, dpi);
        int tab_h = ns_scale(30, dpi);
        int tab_x = 40;
        NsRect r;
        tabs_log_key_rect(dpi, tab_x, tab_y, tab_h, &r);
        int ind_h = tab_h - ns_scale(10, dpi);
        int depth = ns_key_depth(dpi);
        ASSERT_EQ(r.h, ind_h + depth);              /* face + lip + shadow */
        ASSERT_EQ(r.w, ns_scale(12, dpi));
        ASSERT_EQ(r.x, tab_x + 2 * ns_scale(4, dpi) + ns_scale(12, dpi));
        NsKeyGeom geo;
        ns_key_geom(r, dpi, NS_KEY_REST, &geo);
        ASSERT_EQ(geo.face.h, ind_h);               /* the light's height */
        ASSERT_TRUE(r.y > tab_y);
        ASSERT_TRUE(r.y + r.h <= tab_y + tab_h - ns_scale(3, dpi));   /* clear of the accent bar */
    }
    tabs_log_key_rect(96, 0, 0, 30, NULL);          /* NULL out is safe */
    TEST_END();
}

/* ---- tabmgr_set_admin ----------------------------------------------------- */

int test_tabmgr_admin_flag(void)
{
    TEST_BEGIN();
    TabManager m;
    tabmgr_init(&m);
    tabmgr_add(&m, "A", NULL);
    tabmgr_add(&m, "B", NULL);
    ASSERT_EQ(tabmgr_get_admin(&m, 0), 0);
    tabmgr_set_admin(&m, 1, 5);
    ASSERT_EQ(tabmgr_get_admin(&m, 0), 0);
    ASSERT_EQ(tabmgr_get_admin(&m, 1), 1);
    /* It is what the tab is, not a state of the connection. */
    tabmgr_set_status(&m, 1, TAB_CONNECTED);
    tabmgr_set_status(&m, 1, TAB_DISCONNECTED);
    ASSERT_EQ(tabmgr_get_admin(&m, 1), 1);
    tabmgr_remove(&m, 0);
    ASSERT_EQ(tabmgr_get_admin(&m, 0), 1);      /* follows its tab */
    tabmgr_remove(&m, 0);
    tabmgr_add(&m, "C", NULL);
    ASSERT_EQ(tabmgr_get_admin(&m, 0), 0);      /* a new tab starts without */
    tabmgr_set_admin(&m, 99, 1);
    ASSERT_EQ(tabmgr_get_admin(&m, 99), 0);
    ASSERT_EQ(tabmgr_get_admin(&m, -1), 0);
    TEST_END();
}
