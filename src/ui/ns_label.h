/* src/ui/ns_label.h -- themed painting for a disabled text STATIC.
 *
 * Windows draws a disabled static's text etched: grey with a white copy one
 * pixel down and right, which on a dark theme is brighter than live text. A
 * window subclass takes over the painting while the control is disabled and
 * draws the text once, in the colours its parent gives in WM_CTLCOLORSTATIC,
 * as Windows does for an enabled one. The enabled control is untouched. */
#ifndef NUTSHELL_NS_LABEL_H
#define NUTSHELL_NS_LABEL_H

#ifdef _WIN32
#include <windows.h>

/* Subclasses `label` (a STATIC with SS_LEFT, SS_CENTER or SS_RIGHT text;
 * SS_CENTERIMAGE and SS_NOPREFIX are honoured). Any other static, or a NULL
 * handle, is left as it was. */
void ns_label_attach(HWND label);

#endif
#endif
