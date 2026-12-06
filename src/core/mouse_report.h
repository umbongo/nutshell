/* src/core/mouse_report.h -- xterm mouse reporting: modes, routing, encoding.
 *
 * Pure: no Win32, no terminal state. The parser feeds DECSET/DECRST mode
 * numbers to mouse_modes_set(); the window builds a MouseEvent per mouse
 * message and asks mouse_route() where it goes, then mouse_report_event()
 * for the bytes to send to the host (docs/superpowers/specs/
 * 2026-12-04-mouse-reporting-design.md, sections 6.1-6.4). */
#ifndef NUTSHELL_MOUSE_REPORT_H
#define NUTSHELL_MOUSE_REPORT_H

#include <stdbool.h>
#include <stddef.h>

typedef enum { MOUSE_TRACK_NONE, MOUSE_TRACK_X10, MOUSE_TRACK_NORMAL,
               MOUSE_TRACK_BUTTON, MOUSE_TRACK_ANY } MouseTracking;
typedef struct { MouseTracking tracking; bool sgr, utf8, urxvt, alt_scroll; } MouseModes;

typedef enum { MOUSE_EV_PRESS, MOUSE_EV_RELEASE, MOUSE_EV_MOTION, MOUSE_EV_WHEEL } MouseEvKind;
/* button: PRESS/RELEASE 0 left, 1 middle, 2 right; WHEEL 0 up, 1 down, 2 left, 3 right;
 * MOTION ignored (the tracker supplies the held button). row/col are 0-based, already clamped. */
typedef struct { MouseEvKind kind; int button; bool ctrl, alt; int row, col; } MouseEvent;

typedef struct { unsigned buttons_down; int last_row, last_col; bool have_last; } MouseTracker;
typedef enum { MOUSE_ROUTE_LOCAL, MOUSE_ROUTE_REPORT, MOUSE_ROUTE_ARROWS } MouseRoute;

#define MOUSE_REPORT_MAX 96   /* room for three releases */

/* NONE, no encodings, alt_scroll as the setting "Mouse wheel in full-screen
 * programs" says (true = arrow keys); a host's ?1007h/l still overrides it. */
void   mouse_modes_reset(MouseModes *m, bool alt_scroll_default);
/* True if mode is one of 9, 1000, 1001, 1002, 1003, 1005, 1006, 1007, 1015. */
bool   mouse_modes_set(MouseModes *m, int mode, bool set);
/* Reporting is on: a tracking mode is set and the view is the live screen. */
bool   mouse_reporting(const MouseModes *m, bool live_view);
MouseRoute mouse_route(const MouseModes *m, const MouseTracker *t, const MouseEvent *ev,
                       bool shift, bool alt_screen, bool live_view);
/* Bytes for one event, or 0 when nothing is to be sent. Updates the tracker. */
size_t mouse_report_event(MouseTracker *t, const MouseModes *m, const MouseEvent *ev,
                          char *out, size_t cap);
/* One release per held button, lowest first, then clears them. */
size_t mouse_report_release_all(MouseTracker *t, const MouseModes *m, char *out, size_t cap);
void   mouse_tracker_forget(MouseTracker *t);

#endif
