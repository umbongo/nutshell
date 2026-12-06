/* src/ui/voice_combo_utf8.h -- the Voice page's list combos are wide windows that hold UTF-8
 * config values: one set, add and read, so a name outside the ANSI code page round-trips. */
#ifndef NUTSHELL_VOICE_COMBO_UTF8_H
#define NUTSHELL_VOICE_COMBO_UTF8_H

#include <windows.h>
#include <stddef.h>

/* Adds a UTF-8 name as wide text; returns the item index (CB_ERR on failure). */
int voice_combo_add_utf8(HWND cmb, const char *utf8);
/* Sets the combo's text from UTF-8 (NULL = ""). */
void voice_combo_set_utf8(HWND cmb, const char *utf8);
/* The combo's text as UTF-8 in out[cap]. A text that does not fit is cut on a character
 * boundary, never dropped. cap 0 does nothing. */
void voice_combo_text_utf8(HWND cmb, char *out, size_t cap);

#endif
