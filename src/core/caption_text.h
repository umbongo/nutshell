#ifndef NUTSHELL_CAPTION_TEXT_H
#define NUTSHELL_CAPTION_TEXT_H

#include <stddef.h>

/* The main window's caption shows the program's own title (OSC 0/2) after a
 * fixed prefix. */
#define CAPTION_PREFIX "Nutshell - "

/* Writes the caption for a terminal title into out (NUL-terminated whenever
 * cap > 0) and returns the bytes written, without the NUL.
 *
 * title_utf8 is host-controlled text. It is cleaned first: C0, DEL, C1 and the
 * bidi marks and overrides (U+061C, U+200E, U+200F, U+202A-U+202E,
 * U+2066-U+2069) and the separators U+2028 and U+2029 are dropped, invalid UTF-8 becomes U+FFFD, and leading and trailing ASCII spaces
 * go. An empty result (also NULL or "") gives app_title instead. Otherwise the
 * caption is CAPTION_PREFIX plus the cleaned title. Either is cut to cap - 1
 * bytes at a whole code point. */
size_t caption_format(const char *title_utf8, const char *app_title,
                      char *out, size_t cap);

#endif /* NUTSHELL_CAPTION_TEXT_H */
