/* src/core/grapheme.h */
#ifndef NUTSHELL_GRAPHEME_H
#define NUTSHELL_GRAPHEME_H

/*
 * Cluster boundaries in UTF-8 text, for the AI panel's selection: a caret
 * or a selection edge never lands inside a combining sequence, an emoji
 * sequence or a flag. Offsets are byte offsets. A cluster is a base code
 * point plus any combining marks (selection_is_combining), U+FE0E/U+FE0F,
 * U+1F3FB..1F3FF (skin tones), U+E0020..E007F (tags) and U+200D with the
 * code point after it; two regional indicators (U+1F1E6..1F1FF) pair; CR LF
 * is one. A byte that is not valid UTF-8 is a cluster of one. Nothing here
 * reads past s[len). Portable, no windows.h.
 */

#include <stddef.h>

/* Start of the cluster after the one that starts at or holds `off`, or len. */
size_t grapheme_next(const char *s, size_t len, size_t off);

/* Start of the cluster before `off`, or 0. */
size_t grapheme_prev(const char *s, size_t len, size_t off);

/* Start of the cluster holding `off` (off itself on a boundary); len for
 * off >= len. */
size_t grapheme_floor(const char *s, size_t len, size_t off);

#endif /* NUTSHELL_GRAPHEME_H */
