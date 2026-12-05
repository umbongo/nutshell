#ifndef NUTSHELL_SETTINGS_TAB_H
#define NUTSHELL_SETTINGS_TAB_H

/*
 * settings_tab -- the Tab order of the Settings dialog, as portable
 * (Win32-free) logic. The dialog describes each control that could take
 * focus (its group, where it sits, whether it is enabled and shown); this
 * module says which ones Tab visits and in what order:
 *   - the category list first, then the controls of the open page, then the
 *     OK and Cancel buttons;
 *   - within the page, top to bottom, left to right (a label column before
 *     its control follows from x);
 *   - disabled and hidden controls are skipped;
 *   - ties keep creation order.
 */

enum {
    STAB_GROUP_NAV = 0,     /* the category list      */
    STAB_GROUP_PAGE = 1,    /* the open page's controls */
    STAB_GROUP_BUTTONS = 2  /* OK / Cancel            */
};

typedef struct {
    int group;     /* STAB_GROUP_*                               */
    int x, y;      /* top-left, in one common coordinate space   */
    int enabled;   /* non-zero = can take focus                  */
    int visible;   /* non-zero = shown                           */
} SettingsTabItem;

/* Write the indexes of the items Tab visits, in order, to out[] (room for n)
 * and return how many. 0 for NULL or empty input. */
int settings_tab_order(const SettingsTabItem *items, int n, int *out);

/* The item after (dir > 0) or before (dir < 0) `current` in order[0..count),
 * wrapping at the ends. A `current` that is not in the order enters at the
 * first (dir > 0) or last (dir < 0) item. -1 when the order is empty. */
int settings_tab_step(const int *order, int count, int current, int dir);

/* What Enter and Escape do in the Settings dialog, by what has focus. */
typedef enum {
    SKEY_FOCUS_OTHER = 0,    /* a single-line edit, a check box, the list... */
    SKEY_FOCUS_MULTILINE,    /* a multiline edit: Enter is a new line        */
    SKEY_FOCUS_DROPPED_COMBO,/* an open drop-down: it uses both keys itself  */
    SKEY_FOCUS_PUSH_BUTTON   /* a push button: Enter belongs to the button   */
} SettingsKeyFocus;

typedef enum { SKEY_NONE = 0, SKEY_OK, SKEY_CANCEL, SKEY_CLICK_FOCUSED } SettingsKeyAction;

/* vk is VK_RETURN (0x0D) or VK_ESCAPE (0x1B); anything else is SKEY_NONE.
 * Enter is OK unless focus is a multiline edit (SKEY_NONE), an open drop-down
 * (SKEY_NONE) or a push button (SKEY_CLICK_FOCUSED: the caller sends it
 * BM_CLICK); Escape is Cancel unless a drop-down is open. */
SettingsKeyAction settings_key_action(unsigned vk, SettingsKeyFocus focus);

#endif
