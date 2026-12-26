/* src/ui/ns_check.h -- themed painting for a BS_AUTOCHECKBOX button, and for a
 * BS_AUTORADIOBUTTON shown as a latching key.
 *
 * The control stays a native checkbox (state, BM_GETCHECK, BN_CLICKED, the
 * space bar, tab stops and accessibility are the system's); a window subclass
 * takes over only its painting: a rounded SZ_CHECK square, an accent fill and
 * an anti-aliased check mark when checked, the label in the theme's text
 * colour, hover and a focus ring, all from ns_tokens(). No visual-styles
 * opt-out (ns_control_classic) is needed for these controls. */
#ifndef NUTSHELL_NS_CHECK_H
#define NUTSHELL_NS_CHECK_H

#ifdef _WIN32
#include <windows.h>
#include "icons.h"

/* Subclasses `chk` (a BUTTON with BS_AUTOCHECKBOX). Idempotent; a NULL
 * handle or a failed subclass leaves the native control as it was.
 * Call right after creating the control; give it its font with WM_SETFONT
 * at any time (the label follows WM_GETFONT). */
void ns_check_attach(HWND chk);

/* The same for a BS_AUTORADIOBUTTON that is one key of a switch: a tactile key
 * with `icon` and the label on its face, latched down in the accent colour while
 * it is the chosen one. The window must be ns_key_depth(dpi) taller than the
 * face. The group, the arrow keys and the state stay the system's. */
void ns_check_attach_key(HWND radio, NsIconId icon);

/* Nonzero once `chk` carries the themed painter (the wintests use it). */
int ns_check_is_attached(HWND chk);

#endif
#endif
