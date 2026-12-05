/* src/core/utf8_cut.h -- copy a string into a fixed buffer, cut on a UTF-8
 * boundary. The one cut used wherever a class reason is copied. */
#ifndef NUTSHELL_UTF8_CUT_H
#define NUTSHELL_UTF8_CUT_H

#include <stddef.h>

/* Copy `src` (NULL = "") into `dst` of `cap` bytes, always NUL-terminated.
 * When it does not fit it is cut back to a character boundary; with `ellipsis`
 * non-zero the cut text ends in "…" (U+2026, 3 bytes) and the result is still
 * within cap - 1 bytes. cap 0 does nothing. With cap < 4 there is no room for
 * the ellipsis: none is added, whatever `ellipsis` says, and the text is just
 * cut on a boundary. */
void utf8_cut_copy(char *dst, size_t cap, const char *src, int ellipsis);

#endif
