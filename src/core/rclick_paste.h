#ifndef NUTSHELL_RCLICK_PASTE_H
#define NUTSHELL_RCLICK_PASTE_H

/* Settings.rclick_paste: what a right-click in the terminal does. Off pastes
 * nothing, Immediately pastes on the press, and a hold waits until the button
 * has been down for that long. JSON words: "off", "immediate", "hold_250ms",
 * "hold_500ms", "hold_1s". */
enum {
    RCLICK_PASTE_OFF = 0,
    RCLICK_PASTE_NOW = 1,
    RCLICK_PASTE_HOLD_250 = 2,
    RCLICK_PASTE_HOLD_500 = 3,
    RCLICK_PASTE_HOLD_1000 = 4,
    RCLICK_PASTE_COUNT = 5
};

/* Hold time in milliseconds: 0 for Off and Immediately, 250/500/1000 for the
 * holds, 250 for a mode outside the enum. */
int rclick_paste_hold_ms(int mode);

/* One hold in progress. The window arms a one-shot timer on RCLICK_ACT_ARM and
 * pastes when the timer fires and rclick_paste_fire() says so. */
typedef struct {
    int pending;
    int reporting_at_arm; /* a program had the mouse when the hold began */
} RclickPaste;

typedef enum {
    RCLICK_ACT_NONE = 0,
    RCLICK_ACT_PASTE,
    RCLICK_ACT_ARM
} RclickAction;

/* A right press; is_dblclk is 1 for WM_RBUTTONDBLCLK. Off: NONE. Immediately:
 * PASTE, but NONE for the second click of a double-click (two quick clicks
 * paste once). A hold: ARM, double-click or not (a second press arms afresh).
 * Any earlier hold is replaced. */
RclickAction rclick_paste_press(RclickPaste *rp, int mode, int is_dblclk);

/* Records, right after a press that returned ARM, whether mouse reporting was
 * active for the session (Shift ignored). */
void rclick_paste_note_reporting(RclickPaste *rp, int reporting);

/* 1 unless a program took the mouse during the hold: reporting active now but
 * not at arm. Shift released mid-hold does not matter: only reporting does. */
int rclick_paste_should_fire(const RclickPaste *rp, int reporting_now);

/* Release, focus loss, tab switch or window destruction. Safe to repeat. */
void rclick_paste_cancel(RclickPaste *rp);

/* The timer fired: 1 (once) if a hold was pending, else 0, so a timer message
 * already queued when the hold was cancelled pastes nothing. */
int rclick_paste_fire(RclickPaste *rp);

#endif
