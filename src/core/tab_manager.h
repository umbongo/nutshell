#ifndef NUTSHELL_TAB_MANAGER_H
#define NUTSHELL_TAB_MANAGER_H

/* Pure, portable tab-manager logic (no Win32 dependency).
 * Provides the data model behind the Win32 tab-strip widget in tabs.c,
 * and is the layer exercised by the native-Linux unit tests. */

#include <stddef.h>
#include "ns_layout.h"   /* NsRect */

#define TABS_MAX 32

typedef enum {
    TAB_IDLE = 0,
    TAB_CONNECTING,
    TAB_CONNECTED,
    TAB_DISCONNECTED
} TabStatus;

typedef struct {
    char               title[64];
    void              *user_data;
    TabStatus          status;
    int                id;            /* monotonically increasing unique id */
    /* Connection info used by tooltips */
    char               username[64];
    char               host[128];
    unsigned long long connect_ms;    /* millisecond timestamp at connect; 0 = not set */
    int                logging;       /* 1 = session logging active */
    int                admin;         /* 1 = a local shell run as administrator (the shield) */
    size_t             stalled_bytes; /* queued bytes the server is not accepting; 0 = not stalled */
    unsigned long      unanswered_ms; /* ms the server has not answered input (warning shown); 0 = not shown */
} TabEntry;

typedef struct {
    TabEntry tabs[TABS_MAX];
    int      count;
    int      active_index;  /* -1 when no tabs */
    int      next_id;       /* next id to assign */
} TabManager;

void      tabmgr_init        (TabManager *m);
/* Returns new tab index, or -1 if at capacity (TABS_MAX). */
int       tabmgr_add         (TabManager *m, const char *title, void *user_data);
/* Remove the tab at index.  active_index keeps pointing at the same tab when
 * a different one is closed (it shifts down when a tab to its left goes).
 * Returns 1 when the closed tab *was* the active one and another tab has
 * taken its place — the caller must then treat that survivor as newly
 * selected (the Win32 strip fires on_select so window.c reattaches its
 * active session).  Returns 0 otherwise: a non-active tab was closed, no tab
 * remains, or index was invalid. */
int       tabmgr_remove      (TabManager *m, int index);
void      tabmgr_set_active  (TabManager *m, int index);
int       tabmgr_get_active  (const TabManager *m);
void     *tabmgr_get_user_data(const TabManager *m, int index);
void      tabmgr_set_status  (TabManager *m, int index, TabStatus status);
TabStatus tabmgr_get_status  (const TabManager *m, int index);
/* Stall warning: queued bytes the server has not accepted (0 clears). Any
 * status other than TAB_CONNECTED clears it. A bad index is ignored. */
void      tabmgr_set_stalled (TabManager *m, int index, size_t queued);
size_t    tabmgr_get_stalled (const TabManager *m, int index);
/* The unanswered-input warning (src/core/input_stall.h): the ms the server has
 * stayed silent, 0 = not shown. */
void      tabmgr_set_unanswered(TabManager *m, int index, unsigned long silent_ms);
unsigned long tabmgr_get_unanswered(const TabManager *m, int index);
/* 1 when the tab shows its warning dot: connected, and either the write stall
 * or the unanswered-input warning is on. */
int       tabmgr_warning     (const TabManager *m, int index);
int       tabmgr_count       (const TabManager *m);
int       tabmgr_get_id      (const TabManager *m, int index);
/* Find by user_data pointer; returns index or -1. */
int       tabmgr_find        (const TabManager *m, const void *user_data);
/* Navigate to the next/prev tab.  delta = -1 (left) or +1 (right).
 * Wraps around.  Returns new active_index, or -1 if no tabs. */
int       tabmgr_navigate     (TabManager *m, int delta);
/* Store connection info (username, host, connect timestamp) in a tab entry. */
void      tabmgr_set_connect_info(TabManager *m, int index,
                                   const char *username, const char *host,
                                   unsigned long long connect_ms);
void      tabmgr_set_logging   (TabManager *m, int index, int logging);
int       tabmgr_get_logging   (const TabManager *m, int index);
/* The administrator shield: what the tab is, whatever its status. */
void      tabmgr_set_admin     (TabManager *m, int index, int admin);
int       tabmgr_get_admin     (const TabManager *m, int index);

/* Where the tab strip's fixed buttons sit, in client x, at `dpi`. The one
 * geometry that layout, hit-testing, hover, paint, click and the tooltip all
 * read. add_x is the [+] button; left_x and right_x the arrows; ai_x the AI
 * button, or -1 when ai_visible is 0, in which case its slot is reclaimed
 * and the arrows sit one slot further right. */
typedef struct {
    int btn;        /* the face's width and height */
    int btn_h;      /* the key's rect height: btn + ns_key_depth (lip and shadow) */
    int add_x, left_x, right_x, ai_x;
    int ai_visible;
} TabsBtnGeom;
void tabs_btn_geometry(int client_width, int dpi, int ai_visible,
                       TabsBtnGeom *out);

/* Base (96 DPI) size of a tab's status light and the gap around it; the
 * logging key sits right of the light, so core and the painter share these. */
#define INDICATOR_W_BASE   12
#define INDICATOR_GAP_BASE 4

/* The "L" logging key of the tab whose left edge is tab_x, in a strip whose
 * tabs are tab_h tall from tab_y. Its face is the status light's size and sits
 * right of the light; the lip and shadow hang below the face, so the rect is
 * the face plus ns_key_depth, lifted by half of that: the lip and shadow clear
 * the active tab's accent bar along the tab's bottom edge. The one geometry
 * for paint, hover, click and repaint rects. */
void tabs_log_key_rect(int dpi, int tab_x, int tab_y, int tab_h, NsRect *out);

/* Return tooltip label for the tab-strip button at pixel position mx,
 * given total client width, DPI and whether the AI button is shown.
 * Returns NULL if mx is not over a (visible) button. */
const char *tabs_btn_tooltip_at(int mx, int client_width, int dpi,
                                int ai_visible);

#endif
