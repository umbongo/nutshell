/* src/ui/ns_show.h -- put a window on the screen with everything painted.
 *
 * Windows shows the unpainted parts of a window as white, which on a dark
 * theme is a flash. UpdateWindow() leaves out the children of a
 * WS_CLIPCHILDREN window, so they stay white until the message loop reaches
 * their WM_PAINT. */
#ifndef NUTSHELL_NS_SHOW_H
#define NUTSHELL_NS_SHOW_H

#ifdef _WIN32
#include <windows.h>

/* Paints what is waiting to be painted in `hwnd`'s visible children, and in
 * their children, before returning. */
void ns_paint_children(HWND hwnd);

/* Shows the hidden top-level window `hwnd` once it is painted: it is shown
 * cloaked, its children are painted, then the window itself, and only then
 * does it come on the screen. Where Windows can't cloak it, it is shown first
 * and painted straight after. */
void ns_show_painted(HWND hwnd);

#endif
#endif
